// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2025 lsfg-vk
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Ported from Eden (eden-emu PR #4263), src/video_core/renderer_vulkan/present/frame_gen.h.
// The GPU path follows Eden's warm-up, flow-scale and pacing logic. Switching the optional
// Hexagon mode rebuilds the chain so pending DSP transfers never outlive their images.
//
//  * Eden's methods take a `Frame*` out of PresentManager's pool. PCSX2 has no such pool, so the
//    fields they read (image, storage view, extent, index) arrive as explicit parameters instead.
//  * Eden records through a `Scheduler`. We hold GSDeviceVK and record into its current command
//    buffer directly.
//  * Eden's debug image dump — `DumpDebugImages` plus the WritePortablePixmap / WriteGrayscalePgm
//    / WriteRaw / WriteColorPpm writers and the `dumped` flag — is not carried over. It needs
//    <filesystem>, which the GS backend does not pull in, and a buffer readback the compat shim
//    does not implement.
//
// See FrameGenTypes.h and LsfgVkCompat.h.

#pragma once

#include <optional>

#include "FrameGenPacer.h"
#include "FrameGenTypes.h"
#include "Lsfg4Chain.h"
#include "LsfgChain.h"
#include "LsfgShaders.h"
#include "LsfgVkCompat.h"

namespace Vulkan {

class FrameGen {
public:
    explicit FrameGen(MemoryAllocator& memory_allocator, GSDeviceVK* device);
    ~FrameGen();

    /// Feeds the frame about to be presented into the chain.
    ///
    /// ★ The caller supplies [cmdbuf]. It is NOT taken from GSDeviceVK::GetCurrentCommandBuffer():
    /// frame generation runs from the present hook, which fires AFTER the frame's command buffer
    /// has been submitted, so that buffer is either in flight or already belongs to the next
    /// frame. Recording into it is undefined, and the visible symptom would be interpolation
    /// running a frame late rather than anything that looks like an error. GSLsfg owns its own
    /// one-shot buffers and passes them in, which is also how Eden's scheduler supplies one.
    ///
    /// `image` / `storage_view` / `extent` describe that presented image; `guest_extent` is the
    /// size the game was actually rendered at, upscale included — the flow-scale heuristic
    /// compares the two. Must be called outside a render pass.
    void Process(const Device& device, vk::CommandBuffer cmdbuf, VkImage image,
                 VkImageView storage_view, VkExtent2D extent, VkFormat format,
                 VkExtent2D guest_extent);

#ifdef ARMSX2_HAS_HEXAGON
    bool NeedsMotion() const { return use_npu; }
    void FinishMotion(VkCommandBuffer cmd, VkImage real);
#endif

    [[nodiscard]] size_t WantedGenerations(size_t capacity);

    [[nodiscard]] size_t GeneratedFrameCount() const;

    /// Whether a shader or device check turned generation off for the session, and why.
    [[nodiscard]] bool IsUnavailable() const { return unavailable; }
    /// The half-precision shader family is the one running (see LsfgShaders::IsFp16).
    [[nodiscard]] bool UsingFp16() const { return shaders && shaders->IsFp16(); }
    [[nodiscard]] const char* UnavailableReason() const;

    /// Writes interpolated frame `generation` into `image`. Only valid while
    /// GeneratedFrameCount() is non-zero, and for `generation` below it.
    ///
    /// `target` is the caller's frame slot, below LSFG_MAX_TARGETS. Every slot has descriptor sets of
    /// its own for each generation, which are written when it brings another image than last time. So
    /// a slot keeps its images, and comes again only when the GPU is done with it.
    void GenerateInto(const Device& device, vk::CommandBuffer cmdbuf, VkImage image,
                      VkImageView storage_view, size_t generation, u32 target);

private:
    void Rebuild(const Device& device, VkExtent2D extent, VkFormat format, f32 flow_scale,
                 bool lsfg4, bool lsfg4_light);
    [[nodiscard]] bool Built() const {
        return chain.has_value() || chain4.has_value();
    }
    void Release();
    void WaitForIdle();

    MemoryAllocator& memory_allocator;
    GSDeviceVK* gs_device;

    std::optional<LsfgShaders> shaders;
    std::optional<LsfgChain> chain;
    /// LSFG 4, when the setting asks for it and the shaders are there. Only one chain exists.
    std::optional<Lsfg4Chain> chain4;
    bool built_lsfg4{};
    bool built_lsfg4_light{};
    bool warned_no_lsfg4{};
    FrameGenPacer pacer;
    FrameGenPlan plan{};
    VkExtent2D peak_guest_extent{};
    VkExtent2D built_extent{};
    VkFormat built_format{VK_FORMAT_UNDEFINED};
    f32 built_flow_scale{};
    u64 frame_count{};
    u64 last_count{};
    size_t last_generations{};
    u32 warm_streak{};
    bool generated{};
    bool use_npu{};
    int npu_mode{};
    bool unavailable{};
};

} // namespace Vulkan
