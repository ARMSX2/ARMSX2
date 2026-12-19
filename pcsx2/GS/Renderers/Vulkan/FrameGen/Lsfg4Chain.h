// SPDX-License-Identifier: GPL-2.0-or-later
//
// LSFG 4 (Lossless Scaling 3.3 and later), run on our own device next to the LSFG 3.1 chain.
//
// The shaders are the user's, translated from their Lossless.dll on import; this file is only the
// wiring: which images each pass reads and writes, in what order, at what size. Same interface as
// LsfgChain so FrameGen can drive either.
//
// Shape, per real frame (DispatchShared):
//   401/402  copy the frame and build a 10-level pyramid
//   416-421  features per level, coarse to fine, kept for one frame of history
//   427-431  UI detection (a mask of what did not move)
//   per level, coarse to fine: three flow estimates (A, B for the 3 finest levels, C), each run
//            in both directions between the previous and the current frame's features
//   403      final occlusion terms
// and per generated frame (DispatchGeneration) only 404, which warps the two real frames.
// That split is why LSFG 4 is cheaper than 3.1 from the second generated frame on: 3.1 re-runs
// most of its network for every generated frame.

#pragma once

#include <array>
#include <deque>
#include <map>
#include <vector>

#include "FrameGenTypes.h"
#include "LsfgCommon.h"

namespace Vulkan {

class Device;
class LsfgShaders;

class Lsfg4Chain {
public:
    Lsfg4Chain(const Device& device, MemoryAllocator& memory_allocator, const LsfgShaders& shaders,
               VkExtent2D extent, VkFormat format, f32 flow_scale, bool light = false);
    Lsfg4Chain(const Lsfg4Chain&) = delete;
    Lsfg4Chain& operator=(const Lsfg4Chain&) = delete;

    /// Where FrameGen copies the presented frame. Read by the first pass of the same frame.
    /// When the presented format is the history's own, that is this frame's history slot itself.
    [[nodiscard]] LsfgImage& Input(u64 frame_count) {
        return direct_capture ? *frames[frame_count & 1] : *input;
    }

    void DispatchShared(vk::CommandBuffer cmdbuf, u64 frame_count);

    void SetTarget(const Device& device, size_t generation_count, size_t generation, u32 target,
                   VkImageView view);

    void DispatchGeneration(vk::CommandBuffer cmdbuf, u64 frame_count, size_t generation_count,
                            size_t generation, u32 target, VkImage image, VkExtent2D extent);

    [[nodiscard]] u32 Levels() const {
        return levels;
    }

private:
    /// What a pass binds, in the order the translated shader declares it.
    struct PassLayout {
        bool uniform;
        bool sampler0; ///< linear, transparent-black border
        bool sampler1; ///< linear, clamp to edge
        u32 sampled;
        u32 storage;
    };

    /// One dispatch. Two descriptor sets: even and odd frames swap the history images.
    struct Step {
        const LsfgPass* pass{};
        std::array<VkDescriptorSet, 2> sets{};
        u32 groups_x{};
        u32 groups_y{};
    };

    /// Images a step uses for one frame parity. nullptr = bind the zero image, which is what an
    /// unbound slot reads as in D3D11.
    struct StepImages {
        std::vector<const LsfgImage*> sampled;
        std::vector<const LsfgImage*> storage;
    };

    struct Target {
        VkImageView view{VK_NULL_HANDLE};
        std::array<VkDescriptorSet, 2> sets{};
    };

    LsfgImage* NewImage(VkExtent2D extent, VkFormat format);
    const LsfgPass& Pass(u32 id);
    template <typename Bind>
    void AddStep(u32 id, u32 groups_x, u32 groups_y, Bind&& bind);
    std::array<VkDescriptorSet, 2> AllocateSets(const LsfgPass& pass);
    void WriteSet(VkDescriptorSet set, const PassLayout& layout, VkBuffer buffer,
                  const StepImages& images, u32 id);
    void Initialize(vk::CommandBuffer cmdbuf, u64 frame_count);

    [[nodiscard]] VkExtent2D FlowSize(u32 shift) const;
    [[nodiscard]] VkExtent2D FlowScaled(f32 factor) const;

    const Device* device{};
    MemoryAllocator* memory_allocator{};
    const LsfgShaders* shaders{};

    VkExtent2D extent{};
    VkExtent2D flow{};
    u32 levels{};
    f32 flow_scale{1.0f};
    bool hdr{};
    bool initialized{};

    vk::DescriptorPool descriptor_pool;
    std::vector<vk::DescriptorSets> owned_sets;
    std::map<u32, LsfgPass> passes;
    std::map<u32, PassLayout> layouts;
    vk::Sampler owned_border;
    vk::Sampler owned_clamp;
    VkSampler sampler_border{};
    VkSampler sampler_clamp{};
    vk::Buffer shared_constants;
    std::array<vk::Buffer, LSFG_GENERATION_SLOTS> slot_constants;

    std::deque<LsfgImage> images;
    LsfgImage* input{};
    /// The presented frame is copied straight into frames[] (see Input), so the first pass only
    /// builds the motion pyramid. Its copy stores go to `sink` and are dropped.
    bool direct_capture{};
    LsfgImage* sink{};
    std::array<LsfgImage*, 2> frames{};
    LsfgImage* zero_sampled{};
    LsfgImage* zero_storage{};

    std::vector<Step> steps;

    /// 404's inputs other than the two frames, fixed for the chain's lifetime.
    std::vector<const LsfgImage*> generate_inputs;
    std::array<std::array<Target, LSFG_MAX_TARGETS>, LSFG_GENERATION_SLOTS> generation_targets{};
};

} // namespace Vulkan
