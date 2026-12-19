// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <cmath>
#include <cstring>
#include <span>

#include "LosslessDll.h"
#include "Lsfg4Chain.h"
#include "LsfgShaders.h"
#include "LsfgUtil.h"
#include "LsfgVkCompat.h"

#include "common/Console.h"

namespace Vulkan {

namespace {

// Layout of the constant buffer the shaders declare: 32 bytes.
struct Lsfg4Constants {
    std::array<u32, 2> input_offset;
    u32 advanced_color_kind;
    u32 hdr_support;
    f32 resolution_inv_scale;
    f32 timestamp;
    std::array<u32, 2> padding;
};
static_assert(sizeof(Lsfg4Constants) == 32);

constexpr VkFormat FORMAT_RGBA8 = VK_FORMAT_R8G8B8A8_UNORM;
constexpr VkFormat FORMAT_RG16F = VK_FORMAT_R16G16_SFLOAT;
constexpr VkFormat FORMAT_R16F = VK_FORMAT_R16_SFLOAT;
constexpr VkFormat FORMAT_R8 = VK_FORMAT_R8_UNORM;

/// Pyramid images allocated no matter how many levels are used: the first pass always writes 7,
/// and the second writes 3 more.
constexpr u32 MIP_IMAGES = 10;
constexpr u32 MAX_LEVELS = 10;
/// Levels that get the second flow estimate ("B" below).
constexpr u32 B_LEVELS = 3;

[[nodiscard]] u32 DivCeil(u32 value, u32 divisor) {
    return (value + divisor - 1) / divisor;
}

[[nodiscard]] u32 ShiftCeil(u32 value, u32 shift) {
    return std::max(1u, static_cast<u32>(std::ceil(static_cast<double>(value) /
                                                    std::ldexp(1.0, static_cast<int>(shift)))));
}

void ComputeBarrier(vk::CommandBuffer cmdbuf) {
    const VkMemoryBarrier barrier{
        .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
        .pNext = nullptr,
        .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
    };
    cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                           VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0,
                           std::span<const VkMemoryBarrier>{&barrier, 1}, {}, {});
}

VkImageMemoryBarrier TargetBarrier(VkImage image, VkAccessFlags src_access,
                                   VkAccessFlags dst_access, VkImageLayout old_layout) {
    return VkImageMemoryBarrier{
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .pNext = nullptr,
        .srcAccessMask = src_access,
        .dstAccessMask = dst_access,
        .oldLayout = old_layout,
        .newLayout = VK_IMAGE_LAYOUT_GENERAL,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = image,
        .subresourceRange{
            .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
            .baseMipLevel = 0,
            .levelCount = 1,
            .baseArrayLayer = 0,
            .layerCount = 1,
        },
    };
}

vk::Buffer MakeConstants(MemoryAllocator& allocator, f32 flow_scale, bool hdr, f32 timestamp) {
    vk::Buffer buffer = CreateWrappedBuffer(allocator, sizeof(Lsfg4Constants), MemoryUsage::Upload);
    const Lsfg4Constants constants{
        .input_offset = {0, 0},
        .advanced_color_kind = 0,
        .hdr_support = hdr ? 1u : 0u,
        .resolution_inv_scale = 1.0f / flow_scale,
        .timestamp = timestamp,
        .padding = {0, 0},
    };
    const std::span<u8> mapped = buffer.Mapped();
    std::memcpy(mapped.data(), &constants, sizeof(constants));
    buffer.Flush();
    return buffer;
}

} // Anonymous namespace

Lsfg4Chain::Lsfg4Chain(const Device& device_, MemoryAllocator& memory_allocator_,
                       const LsfgShaders& shaders_, VkExtent2D extent_, VkFormat format,
                       f32 flow_scale_, bool light)
    : device{&device_}, memory_allocator{&memory_allocator_}, shaders{&shaders_},
      extent{extent_}, flow_scale{flow_scale_} {
    using L = PassLayout;
    // What each translated shader declares, in binding order: constants, samplers, SRVs, UAVs.
    layouts = {
        {401, L{true, false, true, 1, 8}},   {402, L{false, false, true, 1, 3}},
        {403, L{false, true, true, 4, 2}},   {404, L{true, true, true, 13, 1}},
        {405, L{false, true, true, 9, 3}},   {406, L{false, true, false, 3, 4}},
        {407, L{false, true, false, 4, 4}},  {408, L{false, true, false, 4, 4}},
        {409, L{false, true, false, 4, 4}},  {410, L{false, true, true, 5, 1}},
        {411, L{false, true, true, 9, 4}},   {412, L{false, true, false, 4, 4}},
        {413, L{false, true, false, 4, 4}},  {414, L{false, true, false, 4, 4}},
        {415, L{false, true, true, 5, 1}},   {416, L{false, true, false, 1, 2}},
        {417, L{false, true, false, 2, 2}},  {418, L{false, true, false, 4, 2}},
        {419, L{false, true, false, 2, 4}},  {420, L{false, true, false, 6, 4}},
        {421, L{false, true, false, 4, 4}},  {422, L{false, true, true, 10, 2}},
        {423, L{false, true, false, 2, 2}},  {424, L{false, true, false, 2, 2}},
        {425, L{false, true, false, 2, 2}},  {426, L{false, true, true, 4, 2}},
        {427, L{false, true, false, 4, 2}},  {428, L{false, true, false, 3, 2}},
        {429, L{false, true, false, 2, 2}},  {430, L{false, true, false, 2, 2}},
        {431, L{false, true, false, 2, 2}},  {432, L{false, false, true, 4, 4}},
    };

    hdr = format == VK_FORMAT_R16G16B16A16_SFLOAT;
    const VkFormat frame_format = hdr ? VK_FORMAT_R16G16B16A16_SFLOAT : FORMAT_RGBA8;

    flow = VkExtent2D{
        .width = std::max(1u, static_cast<u32>(std::floor(static_cast<f32>(extent.width) * flow_scale))),
        .height = std::max(1u, static_cast<u32>(std::floor(static_cast<f32>(extent.height) * flow_scale))),
    };

    // As many levels as keep the smaller side of the coarsest one at two pixels or more.
    const u32 smaller = std::min(flow.width, flow.height);
    levels = MAX_LEVELS;
    while (levels > 1 && ShiftCeil(smaller, levels + 1) < 2) {
        --levels;
    }
    // Performance: drop the coarsest level. It is a few pixels across, so it costs its ~37
    // passes' fixed overhead and adds little.
    if (light && levels > 2) {
        --levels;
    }

    descriptor_pool = CreateWrappedDescriptorPool(
        device_, 16384, 1024,
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, VK_DESCRIPTOR_TYPE_SAMPLER,
         VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE});

    owned_border = CreateLsfgSampler(device_, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER,
                                     VK_COMPARE_OP_NEVER, false);
    owned_clamp = CreateLsfgSampler(device_, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                                    VK_COMPARE_OP_NEVER, false);
    sampler_border = *owned_border;
    sampler_clamp = *owned_clamp;

    shared_constants = MakeConstants(memory_allocator_, flow_scale, hdr, 0.0f);
    for (size_t slot = 0; slot < LSFG_GENERATION_SLOTS; ++slot) {
        slot_constants[slot] =
            MakeConstants(memory_allocator_, flow_scale, hdr, LsfgSlotTimestamp(slot));
    }

    // ── images ───────────────────────────────────────────────────────────────────────────────
    // The presented frame normally arrives in the history's own format. Then it is copied
    // straight into this frame's history slot, and the first pass, which copies the frame into
    // history AND builds the motion pyramid, only has to do the pyramid: it runs over the tiles
    // the (much smaller) motion image covers instead of the whole screen, and its copy stores go
    // to a 1x1 sink. The pyramid comes out the same, since every tile computes its part from its
    // own pixels alone and no motion-image pixel comes from a tile past the motion image's edge.
    // At 1080p with motion at 40% that is about a sixth of the tiles, and no second full-screen copy.
    direct_capture = format == frame_format;
    if (direct_capture) {
        sink = NewImage(VkExtent2D{1, 1}, frame_format);
    } else {
        input = NewImage(extent, format);
    }
    for (auto& frame : frames) {
        frame = NewImage(extent, frame_format);
    }
    zero_sampled = NewImage(FlowSize(2), FORMAT_RGBA8);
    zero_storage = NewImage(FlowSize(2), FORMAT_RGBA8);

    std::array<LsfgImage*, MIP_IMAGES> mip{};
    for (u32 l = 0; l < MIP_IMAGES; ++l) {
        mip[l] = NewImage(FlowSize(l), FORMAT_RGBA8);
    }

    // feat[parity][level][4]: each frame's features, kept for the next frame.
    std::array<std::vector<std::array<LsfgImage*, 4>>, 2> feat;
    for (auto& history : feat) {
        history.resize(levels);
        for (u32 l = 0; l < levels; ++l) {
            for (auto& image : history[l]) {
                image = NewImage(FlowSize(l + 2), FORMAT_RGBA8);
            }
        }
    }

    // uip[parity][2]: the finest feature level, kept for UI detection.
    std::array<std::array<LsfgImage*, 2>, 2> uip{};
    for (auto& pair : uip) {
        for (auto& image : pair) {
            image = NewImage(FlowSize(1), FORMAT_RGBA8);
        }
    }

    // Scratch, level s at 1/2^(s+1): intermediate activations, reused by every network.
    std::vector<std::array<LsfgImage*, 8>> scr(levels + 2);
    for (u32 s = 0; s < levels + 2; ++s) {
        for (u32 k = 0; k < 8; ++k) {
            scr[s][k] = NewImage(FlowSize(s + 1), FORMAT_RGBA8);
        }
    }

    // Flow outputs, forward (f) and backward (b), per level at 1/2^(l+2).
    std::vector<LsfgImage*> af(levels), ab(levels), c1f(levels), c1b(levels), c2f(levels),
        c2b(levels);
    std::array<LsfgImage*, B_LEVELS> bf{}, bb{};
    for (u32 l = 0; l < levels; ++l) {
        af[l] = NewImage(FlowSize(l + 2), FORMAT_RG16F);
        ab[l] = NewImage(FlowSize(l + 2), FORMAT_RG16F);
    }
    for (u32 l = 0; l < B_LEVELS; ++l) {
        bf[l] = NewImage(FlowSize(l + 2), FORMAT_RG16F);
        bb[l] = NewImage(FlowSize(l + 2), FORMAT_RG16F);
    }
    for (u32 l = 0; l < levels; ++l) {
        c1f[l] = NewImage(FlowSize(l + 2), FORMAT_R16F);
        c1b[l] = NewImage(FlowSize(l + 2), FORMAT_R16F);
        c2f[l] = NewImage(FlowSize(l + 2), FORMAT_R16F);
        c2b[l] = NewImage(FlowSize(l + 2), FORMAT_R16F);
    }
    LsfgImage* const d1 = NewImage(FlowScaled(0.25f), FORMAT_R16F);
    LsfgImage* const d2 = NewImage(FlowScaled(0.25f), FORMAT_R16F);
    LsfgImage* const ui_mask = NewImage(FlowScaled(0.5f), FORMAT_R8);
    LsfgImage* const ui_state = NewImage(FlowScaled(0.5f), FORMAT_R16F);

    // ── dispatch sizes ───────────────────────────────────────────────────────────────────────
    // Square 8x8 groups over a level, and the 8x4 groups the flow networks use.
    const auto sq = [&](u32 shift) {
        const VkExtent2D size = FlowSize(shift);
        return std::pair{DivCeil(size.width, 8), DivCeil(size.height, 8)};
    };
    const auto wide = [&](u32 shift) {
        const VkExtent2D size = FlowSize(shift);
        return std::pair{DivCeil(size.width, 8), DivCeil(size.height, 4)};
    };
    const auto scaled_sq = [&](f32 factor) {
        const VkExtent2D size = FlowScaled(factor);
        return std::pair{DivCeil(size.width, 8), DivCeil(size.height, 8)};
    };

    using Images = std::vector<const LsfgImage*>;
    const auto cat = [](std::initializer_list<Images> parts) {
        Images out;
        for (const auto& part : parts) {
            out.insert(out.end(), part.begin(), part.end());
        }
        return out;
    };
    const auto s4 = [&](u32 s, u32 k) {
        return Images{scr[s][k], scr[s][k + 1], scr[s][k + 2], scr[s][k + 3]};
    };
    const auto s2 = [&](u32 s, u32 k) { return Images{scr[s][k], scr[s][k + 1]}; };
    const auto f4 = [&](u32 parity, u32 level) {
        const auto& f = feat[parity][level];
        return Images{f[0], f[1], f[2], f[3]};
    };
    const auto u2 = [&](u32 parity) { return Images{uip[parity][0], uip[parity][1]}; };

    // ── prep: frame copy and pyramid ─────────────────────────────────────────────────────────
    if (direct_capture) {
        AddStep(401, DivCeil(flow.width, 64), DivCeil(flow.height, 64), [&](u32 cur) {
            return StepImages{{frames[cur]}, {sink, mip[0], mip[1], mip[2], mip[3], mip[4], mip[5], mip[6]}};
        });
    } else {
        AddStep(401, DivCeil(extent.width, 64), DivCeil(extent.height, 64), [&](u32 cur) {
            return StepImages{{input}, {frames[cur], mip[0], mip[1], mip[2], mip[3], mip[4], mip[5], mip[6]}};
        });
    }
    if (levels > 7) {
        AddStep(402, DivCeil(flow.width, 512), DivCeil(flow.height, 512), [&](u32) {
            return StepImages{{mip[6]}, {mip[7], mip[8], mip[9]}};
        });
    }

    // ── features, coarse to fine ─────────────────────────────────────────────────────────────
    for (u32 n = 0; n < levels; ++n) {
        const u32 i = levels - 1 - n;
        const auto [x1, y1] = sq(i + 1);
        const auto [x2, y2] = sq(i + 2);
        AddStep(416, x1, y1, [&, i](u32) { return StepImages{{mip[i]}, s2(i, 0)}; });
        AddStep(417, x1, y1, [&, i](u32) { return StepImages{s2(i, 0), s2(i, 2)}; });
        AddStep(418, x1, y1, [&, i](u32 cur) {
            return StepImages{s4(i, 0), i == 0 ? u2(cur) : s2(i, 4)};
        });
        AddStep(419, x2, y2, [&, i](u32 cur) {
            return StepImages{i == 0 ? u2(cur) : s2(i, 4), s4(i + 1, 0)};
        });
        AddStep(420, x2, y2, [&, i](u32 cur) {
            return StepImages{cat({i == 0 ? u2(cur) : s2(i, 4), s4(i + 1, 0)}), s4(i + 1, 4)};
        });
        AddStep(421, x2, y2, [&, i](u32 cur) { return StepImages{s4(i + 1, 4), f4(cur, i)}; });
    }

    // ── UI detection ─────────────────────────────────────────────────────────────────────────
    {
        const auto [hx, hy] = scaled_sq(0.5f);
        const auto [qx, qy] = scaled_sq(0.25f);
        AddStep(427, hx, hy, [&](u32 cur) {
            return StepImages{cat({u2(cur ^ 1), u2(cur)}), s2(0, 0)};
        });
        AddStep(428, qx, qy, [&](u32) { return StepImages{cat({s2(0, 0), {ui_state}}), s2(1, 2)}; });
        AddStep(429, qx, qy, [&](u32) { return StepImages{s2(1, 2), s2(1, 0)}; });
        AddStep(430, qx, qy, [&](u32) { return StepImages{s2(1, 0), s2(1, 2)}; });
        AddStep(431, hx, hy, [&](u32) { return StepImages{s2(1, 2), {ui_mask, ui_state}}; });
    }

    // ── flow, coarse to fine, both directions ────────────────────────────────────────────────
    // Forward reads (previous, current) and writes the *f outputs; backward swaps them.
    for (u32 n = 0; n < levels; ++n) {
        const u32 i = levels - 1 - n;
        const bool coarser = i + 1 < levels;
        const auto [ax, ay] = wide(i + 2);
        const auto [bx, by] = wide(i + 3);

        for (u32 dir = 0; dir < 2; ++dir) {
            const auto& a_out = dir == 0 ? af : ab;
            // X then Y features: forward = previous, current.
            const auto xy = [&, i, dir](u32 cur) {
                const u32 x = dir == 0 ? (cur ^ 1) : cur;
                return cat({f4(x, i), f4(x ^ 1, i)});
            };
            const LsfgImage* const a_coarse = coarser ? a_out[i + 1] : nullptr;
            AddStep(405, ax, ay, [&, i, xy, a_coarse](u32 cur) {
                return StepImages{cat({xy(cur), {a_coarse}}), Images{scr[i + 1][0], scr[i + 1][1], scr[i + 1][2]}};
            });
            AddStep(406, bx, by, [&, i](u32) {
                return StepImages{Images{scr[i + 1][0], scr[i + 1][1], scr[i + 1][2]}, s4(i + 2, 0)};
            });
            AddStep(407, bx, by, [&, i](u32) { return StepImages{s4(i + 2, 0), s4(i + 2, 4)}; });
            AddStep(408, bx, by, [&, i](u32) { return StepImages{s4(i + 2, 4), s4(i + 2, 0)}; });
            AddStep(409, bx, by, [&, i](u32) { return StepImages{s4(i + 2, 0), s4(i + 2, 4)}; });
            AddStep(432, ax, ay, [&, i](u32) { return StepImages{s4(i + 2, 4), s4(i + 1, 0)}; });
            AddStep(410, ax, ay, [&, i, a_coarse](u32) {
                return StepImages{cat({s4(i + 1, 0), {a_coarse}}), {a_out[i]}};
            });
        }

        if (i < B_LEVELS) {
            for (u32 dir = 0; dir < 2; ++dir) {
                const auto& b_out = dir == 0 ? bf : bb;
                const auto xy = [&, i, dir](u32 cur) {
                    const u32 x = dir == 0 ? (cur ^ 1) : cur;
                    return cat({f4(x, i), f4(x ^ 1, i)});
                };
                const LsfgImage* const b_coarse = i + 1 < B_LEVELS ? b_out[i + 1] : nullptr;
                AddStep(411, ax, ay, [&, i, xy, b_coarse](u32 cur) {
                    return StepImages{cat({xy(cur), {b_coarse}}), s4(i + 1, 0)};
                });
                AddStep(412, bx, by, [&, i](u32) { return StepImages{s4(i + 1, 0), s4(i + 2, 0)}; });
                AddStep(413, bx, by, [&, i](u32) { return StepImages{s4(i + 2, 0), s4(i + 2, 4)}; });
                AddStep(414, bx, by, [&, i](u32) { return StepImages{s4(i + 2, 4), s4(i + 2, 0)}; });
                AddStep(432, ax, ay, [&, i](u32) { return StepImages{s4(i + 2, 0), s4(i + 1, 0)}; });
                AddStep(415, ax, ay, [&, i, b_coarse](u32) {
                    return StepImages{cat({s4(i + 1, 0), {b_coarse}}), {b_out[i]}};
                });
            }
        }

        for (u32 dir = 0; dir < 2; ++dir) {
            const auto& a_out = dir == 0 ? af : ab;
            const auto& b_out = dir == 0 ? bf : bb;
            const auto& c1_out = dir == 0 ? c1f : c1b;
            const auto& c2_out = dir == 0 ? c2f : c2b;
            const auto xy = [&, i, dir](u32 cur) {
                const u32 x = dir == 0 ? (cur ^ 1) : cur;
                return cat({f4(x, i), f4(x ^ 1, i)});
            };
            const LsfgImage* const b_here = i < B_LEVELS ? b_out[i] : nullptr;
            const LsfgImage* const c1_coarse = coarser ? c1_out[i + 1] : nullptr;
            const LsfgImage* const c2_coarse = coarser ? c2_out[i + 1] : nullptr;
            AddStep(422, ax, ay, [&, i, xy, b_here](u32 cur) {
                return StepImages{cat({xy(cur), {a_out[i], b_here}}), s2(i + 1, 0)};
            });
            AddStep(423, bx, by, [&, i](u32) { return StepImages{s2(i + 1, 0), s2(i + 2, 0)}; });
            AddStep(424, bx, by, [&, i](u32) { return StepImages{s2(i + 2, 0), s2(i + 2, 2)}; });
            AddStep(425, bx, by, [&, i](u32) { return StepImages{s2(i + 2, 2), s2(i + 2, 0)}; });
            AddStep(432, ax, ay, [&, i](u32) {
                return StepImages{Images{scr[i + 2][0], scr[i + 2][1], nullptr, nullptr},
                                  Images{scr[i + 1][0], scr[i + 1][1], nullptr, nullptr}};
            });
            AddStep(426, ax, ay, [&, i, c1_coarse, c2_coarse](u32) {
                return StepImages{cat({s2(i + 1, 0), {c1_coarse, c2_coarse}}),
                                  {c1_out[i], c2_out[i]}};
            });
        }
    }

    AddStep(403, DivCeil(extent.width, 64), DivCeil(extent.height, 64), [&](u32) {
        return StepImages{{bf[0], bb[0], c2f[0], c2b[0]}, {d1, d2}};
    });

    generate_inputs = {af[0], ab[0], bf[0], bb[0], c1f[0], c1b[0], c2f[0], c2b[0], d1, d2, ui_mask};

    Console.WriteLn("LSFG: LSFG 4 built: %u levels, %u passes per frame, motion at %ux%u, frame copied %s",
                     levels, static_cast<u32>(steps.size()), flow.width, flow.height,
                     direct_capture ? "straight into history" : "through the first pass");
}

VkExtent2D Lsfg4Chain::FlowSize(u32 shift) const {
    return VkExtent2D{ShiftCeil(flow.width, shift), ShiftCeil(flow.height, shift)};
}

VkExtent2D Lsfg4Chain::FlowScaled(f32 factor) const {
    return VkExtent2D{
        std::max(1u, static_cast<u32>(std::ceil(static_cast<f32>(flow.width) * factor))),
        std::max(1u, static_cast<u32>(std::ceil(static_cast<f32>(flow.height) * factor))),
    };
}

LsfgImage* Lsfg4Chain::NewImage(VkExtent2D size, VkFormat format) {
    return &images.emplace_back(*device, *memory_allocator, size, format);
}

const LsfgPass& Lsfg4Chain::Pass(u32 id) {
    if (const auto hit = passes.find(id); hit != passes.end()) {
        return hit->second;
    }
    const PassLayout& layout = layouts.at(id);
    const u32 samplers = (layout.sampler0 ? 1u : 0u) + (layout.sampler1 ? 1u : 0u);
    return passes
        .emplace(id, LsfgPass(*device, *shaders, id,
                              {{layout.uniform ? 1u : 0u, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER},
                               {samplers, VK_DESCRIPTOR_TYPE_SAMPLER},
                               {layout.sampled, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE},
                               {layout.storage, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE}}))
        .first->second;
}

std::array<VkDescriptorSet, 2> Lsfg4Chain::AllocateSets(const LsfgPass& pass) {
    const std::array<VkDescriptorSetLayout, 2> set_layouts{pass.SetLayout(), pass.SetLayout()};
    vk::DescriptorSets& sets = owned_sets.emplace_back(
        CreateWrappedDescriptorSets(descriptor_pool, set_layouts));
    if (sets.size() != 2) {
        return {};
    }
    return {sets[0], sets[1]};
}

void Lsfg4Chain::WriteSet(VkDescriptorSet set, const PassLayout& layout, VkBuffer buffer,
                          const StepImages& bound, u32 id) {
    if (bound.sampled.size() != layout.sampled || bound.storage.size() != layout.storage) {
        Console.Error("LSFG: LSFG 4 pass %u: %u/%u images where the shader declares %u/%u", id,
                        static_cast<u32>(bound.sampled.size()), static_cast<u32>(bound.storage.size()),
                        layout.sampled, layout.storage);
    }
    LsfgDescriptorWriter writer(set);
    if (layout.uniform) {
        writer.AddUniformBuffer(buffer, sizeof(Lsfg4Constants));
    }
    if (layout.sampler0) {
        writer.AddSampler(sampler_border);
    }
    if (layout.sampler1) {
        writer.AddSampler(sampler_clamp);
    }
    for (u32 n = 0; n < layout.sampled; ++n) {
        const LsfgImage* image = n < bound.sampled.size() ? bound.sampled[n] : nullptr;
        writer.AddSampledImage(image ? *image : *zero_sampled);
    }
    for (u32 n = 0; n < layout.storage; ++n) {
        const LsfgImage* image = n < bound.storage.size() ? bound.storage[n] : nullptr;
        writer.AddStorageImage(image ? *image : *zero_storage);
    }
    writer.Build(*device);
}

template <typename Bind>
void Lsfg4Chain::AddStep(u32 id, u32 groups_x, u32 groups_y, Bind&& bind) {
    const LsfgPass& pass = Pass(id);
    // The counts here are for the group size the shader was written with. Where the module was
    // built with a wider group, cover at least the same invocations with the wider one; the
    // extra ones fall outside every image the pass writes, and those stores are dropped.
    const LsfgShaders::GroupSize group = shaders->Group(id);
    if (group.built.width != 0 && group.built.height != 0 && group.written.width != 0 &&
        group.written.height != 0) {
        groups_x = DivCeil(groups_x * group.written.width, group.built.width);
        groups_y = DivCeil(groups_y * group.written.height, group.built.height);
    }
    Step step{
        .pass = &pass,
        .sets = AllocateSets(pass),
        .groups_x = std::max(1u, groups_x),
        .groups_y = std::max(1u, groups_y),
    };
    const PassLayout& layout = layouts.at(id);
    for (u32 parity = 0; parity < 2; ++parity) {
        if (step.sets[parity] != VK_NULL_HANDLE) {
            WriteSet(step.sets[parity], layout, *shared_constants, bind(parity), id);
        }
    }
    steps.push_back(step);
}

void Lsfg4Chain::Initialize(vk::CommandBuffer cmdbuf, u64 frame_count) {
    // Already holds this frame, copied in before the passes run.
    const LsfgImage* const captured = &Input(frame_count);
    // Every image starts as zeros: the first frames read history that was never written, and the
    // zero images stand in for slots D3D11 would leave unbound.
    std::vector<VkImageMemoryBarrier> to_general;
    to_general.reserve(images.size());
    for (LsfgImage& image : images) {
        if (&image == input || &image == captured) {
            continue;
        }
        to_general.push_back(TargetBarrier(image.Handle(), 0, VK_ACCESS_TRANSFER_WRITE_BIT,
                                           VK_IMAGE_LAYOUT_UNDEFINED));
        image.SetLayout(VK_IMAGE_LAYOUT_GENERAL);
    }
    cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
                           {}, {}, to_general);

    const VkClearColorValue zero{};
    const std::array ranges{VkImageSubresourceRange{
        .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
        .baseMipLevel = 0,
        .levelCount = 1,
        .baseArrayLayer = 0,
        .layerCount = 1,
    }};
    for (LsfgImage& image : images) {
        if (&image != input && &image != captured) {
            cmdbuf.ClearColorImage(image.Handle(), VK_IMAGE_LAYOUT_GENERAL, zero, ranges);
        }
    }

    const VkMemoryBarrier cleared{
        .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
        .pNext = nullptr,
        .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
    };
    cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0,
                           std::span<const VkMemoryBarrier>{&cleared, 1}, {}, {});
    initialized = true;
}

void Lsfg4Chain::DispatchShared(vk::CommandBuffer cmdbuf, u64 frame_count) {
    if (!initialized) {
        Initialize(cmdbuf, frame_count);
    }
    const u32 parity = static_cast<u32>(frame_count & 1);
    const LsfgPass* bound = nullptr;
    for (const Step& step : steps) {
        if (step.sets[parity] == VK_NULL_HANDLE) {
            continue;
        }
        if (step.pass != bound) {
            step.pass->BindPipeline(cmdbuf);
            bound = step.pass;
        }
        step.pass->BindSet(cmdbuf, step.sets[parity]);
        cmdbuf.Dispatch(step.groups_x, step.groups_y, 1);
        ComputeBarrier(cmdbuf);
    }
}

void Lsfg4Chain::SetTarget(const Device& device_, size_t generation_count, size_t generation,
                           u32 target, VkImageView view) {
    const size_t slot = LsfgGenerationSlot(generation_count, generation);
    Target& entry = generation_targets[slot][target];
    if (entry.view == view) {
        return;
    }
    entry.view = view;
    const LsfgPass& pass = Pass(404);
    if (entry.sets[0] == VK_NULL_HANDLE) {
        entry.sets = AllocateSets(pass);
    }
    const PassLayout& layout = layouts.at(404);
    for (u32 parity = 0; parity < 2; ++parity) {
        if (entry.sets[parity] == VK_NULL_HANDLE) {
            continue;
        }
        LsfgDescriptorWriter writer(entry.sets[parity]);
        writer.AddUniformBuffer(*slot_constants[slot], sizeof(Lsfg4Constants))
            .AddSampler(sampler_border)
            .AddSampler(sampler_clamp)
            .AddSampledImage(*frames[parity ^ 1])
            .AddSampledImage(*frames[parity]);
        for (const LsfgImage* image : generate_inputs) {
            writer.AddSampledImage(*image);
        }
        writer.AddStorageView(view);
        writer.Build(device_);
        (void)layout;
    }
}

void Lsfg4Chain::DispatchGeneration(vk::CommandBuffer cmdbuf, u64 frame_count,
                                    size_t generation_count, size_t generation, u32 target,
                                    VkImage image, VkExtent2D target_extent) {
    const size_t slot = LsfgGenerationSlot(generation_count, generation);
    const Target& entry = generation_targets[slot][target];
    const u32 parity = static_cast<u32>(frame_count & 1);
    if (entry.sets[parity] == VK_NULL_HANDLE) {
        return;
    }

    const std::array before{TargetBarrier(image, 0, VK_ACCESS_SHADER_WRITE_BIT,
                                          VK_IMAGE_LAYOUT_UNDEFINED)};
    cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                           VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, {}, {}, before);

    const LsfgPass& pass = passes.at(404);
    pass.Bind(cmdbuf, entry.sets[parity]);
    cmdbuf.Dispatch(DivCeil(target_extent.width, 16), DivCeil(target_extent.height, 16), 1);

    const std::array after{TargetBarrier(
        image, VK_ACCESS_SHADER_WRITE_BIT,
        VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT,
        VK_IMAGE_LAYOUT_GENERAL)};
    cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                           VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                               VK_PIPELINE_STAGE_TRANSFER_BIT,
                           0, {}, {}, after);
}

} // namespace Vulkan
