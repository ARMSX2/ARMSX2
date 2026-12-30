// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GS/DriverReport/GSDriverReportClassify.h"
#include "GS/GSCacheFile.h"
#include "GS/GSCompileQueue.h"
#include "GS/Renderers/Common/GSDevice.h"
#include "GS/Renderers/Common/GSRawBindCache.h"
#include "GS/Renderers/Common/GSShortRunTextures.h"
#include "GS/Renderers/Common/GSStreamRingMemoryPolicy.h"
#include "GS/GSVector.h"
#include "GS/Renderers/Vulkan/GSRunEmitterVK.h"
#include "GS/Renderers/Vulkan/GSTextureVK.h"
#include "GS/Renderers/Vulkan/VKLoader.h"
#include "GS/Renderers/Vulkan/VKStreamBuffer.h"

#include "common/HashCombine.h"
#include "common/ReadbackSpinManager.h"

#ifdef __ANDROID__
#include "GS/GSRemotePlay.h"
#include "GS/PanelClock.h"
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

class VKSwapChain;
struct GSSelfReadRoadDecision;
namespace Vulkan
{
	class GraphicsPipelineBuilder;
	class DescriptorSetUpdateBuilder;
}

class GSDeviceVK final : public GSDevice
{
	// The row emitter records into this device's command buffers and marks its cached state dirty (GSRunEmitterVK.h).
	friend class GSRunEmitterVK;

public:
	enum : u32
	{
		DEFAULT_COMMAND_BUFFERS = 3,
		NUM_COMMAND_BUFFERS = 6,
	};

	// Grow once. Shrinking the physical ring again could strand live fences.
	struct CommandRing
	{
		template <typename Allocate>
		void Expand(Allocate allocate)
		{
			if (m_attempted)
				return;
			m_attempted = true;
			if (allocate())
				m_size = NUM_COMMAND_BUFFERS;
		}

		u32 Next(u32 index) const { return index + 1 == m_size ? 0 : index + 1; }

		u64 ReuseAfter(u64 next, u64 slot, bool pacing) const
		{
			if (!pacing && next > DEFAULT_COMMAND_BUFFERS)
				return std::max(slot, next - DEFAULT_COMMAND_BUFFERS);
			return slot;
		}

	private:
		u32 m_size = DEFAULT_COMMAND_BUFFERS;
		bool m_attempted = false;
	};

	struct OptionalExtensions
	{
		bool vk_ext_provoking_vertex : 1;
		bool vk_ext_memory_budget : 1;
		bool vk_calibrated_timestamps : 1;
		bool vk_calibrated_timestamps_is_khr : 1;
		bool vk_ext_rasterization_order_attachment_access : 1;
		bool vk_ext_roaa_depth : 1; ///< ROAA depth sub-feature (rasterizationOrderDepthAttachmentAccess); optional, often absent when color ROAA is present.
		bool vk_ext_full_screen_exclusive : 1;
		bool vk_ext_line_rasterization : 1;
		bool vk_swapchain_maintenance1 : 1;
		bool vk_swapchain_maintenance1_is_khr : 1;
		bool vk_khr_push_descriptor : 1;
		bool vk_khr_driver_properties : 1;
		bool vk_ext_attachment_feedback_loop_layout : 1;
		/// VK_EXT_attachment_feedback_loop_dynamic_state — the per-draw spelling of the
		/// feedback-loop declaration, and Turnip's default one since 2026-09-22. Requested on
		/// Adreno wherever the feedback-loop LAYOUT extension is also there, because off that road
		/// there is nothing to declare; `-loop-create-flag` suppresses the request. See
		/// GSDynamicFeedbackLoopPolicy.h.
		bool vk_ext_attachment_feedback_loop_dynamic_state : 1;
		bool vk_ext_fragment_shader_interlock : 1;
		/// Both are required by the LSFG frame-generation shaders and by NOTHING else in the
		/// renderer. They are requested anyway whenever the driver really has them, because the
		/// alternative is recreating the device when frame generation is switched on.
		bool vk_khr_vulkan_memory_model : 1;   ///< shaders declare the Vulkan memory model
		bool vk_ext_robustness2_null_descriptor : 1; ///< nullDescriptor only; not the robust-access bits
		/// shaderFloat16, for LSFG's half-precision shaders. Unlike the two above it is asked for
		/// only while GSConfig.LsfgFp16 is on, so nobody else's device changes.
		bool vk_khr_shader_float16_int8 : 1;
		bool vk_ext_device_fault : 1;
		/// VK_EXT_image_compression_control: an image can be created without framebuffer
		/// compression. Requested on Adreno only; used by the Adreno 613's destination-alpha loop to
		/// leave uncompressed the targets that loop reads (GSTextureVK::MakeUncompressed).
		bool vk_ext_image_compression_control : 1;
		/// VK_ANDROID_external_memory_android_hardware_buffer with VK_EXT_queue_family_foreign:
		/// remote play's frames go to the video encoder as shared buffers (GSRemotePlay.h).
		bool vk_android_external_memory_ahb : 1;
		/// VK_GOOGLE_display_timing, which Android's loader offers on every driver: LSFG gives each
		/// of its presents a desired display time so the frames are evenly spaced (GSLsfg.cpp).
		bool vk_google_display_timing : 1;
		/// VK_EXT_descriptor_indexing with non-uniform sampled-image indexing, runtime arrays and partially bound
		/// bindings: the run program (GSRunEmitterVK) samples each merged row's own texture from one array. Requested
		/// wherever the driver has all three features.
		bool vk_ext_descriptor_indexing : 1;
		/// VK_EXT_host_query_reset: the GPU timer resets its queries from the CPU (StartGPUTiming).
		bool vk_ext_host_query_reset : 1;
	};

	/// The extensions a window needs: VK_KHR_surface and the platform's surface extension on the
	/// instance, VK_KHR_swapchain on the device. Decided from the window system the window presents
	/// to (WindowInfo::GetPresentType), not from whether it has a surface right now, so a device
	/// opened while the surface is gone can still present when it returns. Empty, with type
	/// Surfaceless, for a run that never presents and for a window system this build has no Vulkan
	/// support for.
	struct WindowSystemExtensions
	{
		WindowInfo::Type type = WindowInfo::Type::Surfaceless;
		std::vector<const char*> instance;
		std::vector<const char*> device;
	};

	// Global state accessors
	__fi VkInstance GetVulkanInstance() const { return m_instance; }
	__fi VkPhysicalDevice GetPhysicalDevice() const { return m_physical_device; }
	__fi VkDevice GetDevice() const { return m_device; }
	__fi VkQueue GetGraphicsQueue() const { return m_graphics_queue; }
	__fi VmaAllocator GetAllocator() const { return m_allocator; }
	VmaAllocator GetUploadGrowthAllocator();
	__fi u32 GetGraphicsQueueFamilyIndex() const { return m_graphics_queue_family_index; }
	__fi u32 GetPresentQueueFamilyIndex() const { return m_present_queue_family_index; }
	__fi const VkPhysicalDeviceProperties& GetDeviceProperties() const { return m_device_properties; }
	__fi const VkPhysicalDeviceDriverPropertiesKHR& GetDeviceDriverProperties() const { return m_device_driver_properties; }
	__fi const OptionalExtensions& GetOptionalExtensions() const { return m_optional_extensions; }
	__fi const VulkanDeviceRules& GetDeviceRules() const { return m_device_rules; }

	/// Which memory the six stream rings are allocated from, decided once in CheckFeatures from the
	/// device's memory-type table and the driver database. VKStreamBuffer::Create reads it; nothing
	/// else should, and nothing may change it after the rings exist.
	__fi const GSStreamRingMemoryDecision& GetStreamRingMemory() const { return m_stream_ring_memory; }

	// Which spelling the in-pass self-read uses: the attachment-feedback-loop layout with an
	// ordinary sampler, or a subpass input attachment with subpassLoad. The two are mutually
	// exclusive everywhere in this backend -- image usage bit, shader variant, descriptor type and
	// render-pass input reference all branch on this one answer -- and it is fixed for the life of
	// the device.
	//
	// The negated rasterization-order term is a PREFERENCE, not a correctness gate: where a device
	// advertises that extension its subpassLoad is ordered in tile memory, which is the cheap road,
	// so take it. (The helper used to carry the comment "the interaction is unclear", which was
	// inherited hedging with no measurement behind it.) The preference is right on Mali, vacuous on
	// desktop -- which does not advertise the extension and so already takes the layout road, with
	// the pipeline create flag and everything else it implies -- and wrong on Adreno under Turnip,
	// where the in-tile read is the broken one.
	//
	// m_force_feedback_loop_layout is how the declared-loop road overrides the preference
	// on that one part. It is false unless the self-read road declares a feedback loop -- the
	// experiment key, or a driver the database recognises as one that orders declared loops -- so
	// the expression is unchanged on every device that is neither; see GSSelfReadRoadPolicy.h. It
	// is written once in CheckFeatures, which runs before the first image, descriptor layout or
	// render pass exists, and never again -- none of those can be changed afterwards.
	__fi bool UseFeedbackLoopLayout() const
	{
		return m_optional_extensions.vk_ext_attachment_feedback_loop_layout &&
		       (m_force_feedback_loop_layout ||
		        !m_optional_extensions.vk_ext_rasterization_order_attachment_access);
	}

	// Whether the TFX render-target and depth bindings are INPUT_ATTACHMENT descriptors. The shader
	// reads them with subpassLoad whenever the layout spelling is off, so the descriptor type has to
	// match. Adreno alone keeps a sampled-image descriptor: it flickers with input-attachment
	// descriptors (EmuCoreX 30b09c8). Used by the set layout and by every write, which must agree.
	__fi bool UseInputAttachmentDescriptors() const
	{
		return m_features.texture_barrier && !UseFeedbackLoopLayout() && !IsDeviceAdreno();
	}

	// Helpers for getting constants
	__fi u32 GetBufferCopyOffsetAlignment() const
	{
		return static_cast<u32>(m_device_properties.limits.optimalBufferCopyOffsetAlignment);
	}
	__fi u32 GetBufferCopyRowPitchAlignment() const
	{
		return static_cast<u32>(m_device_properties.limits.optimalBufferCopyRowPitchAlignment);
	}

	// Vendor checks by Vulkan vendor ID. They work before the driver properties are known, which
	// SelectDeviceExtensions needs. Rules that also key on the driver or the device name are in
	// m_device_rules.
	__fi bool IsDeviceNVIDIA() const { return (m_device_properties.vendorID == GpuVendorID::NVIDIA); }
	__fi bool IsDeviceAMD() const { return (m_device_properties.vendorID == GpuVendorID::AMD); }
	__fi bool IsDeviceIntel() const { return (m_device_properties.vendorID == GpuVendorID::Intel); }
	/// The Raspberry Pi's VideoCore under Mesa's V3DV, reached via the Linux arm64 build.
	__fi bool IsDeviceBroadcom() const { return (m_device_properties.vendorID == GpuVendorID::Broadcom); }
	__fi bool IsDeviceMali() const { return (m_device_properties.vendorID == GpuVendorID::ARM); }
	__fi bool IsDeviceAdreno() const { return (m_device_properties.vendorID == GpuVendorID::Qualcomm); }

	// Adreno-5xx / pre-0x801EA000 driver bug: colorWriteMask is ignored while a depth
	// test is active (PPSSPP #10421). Cached in CheckFeatures, consumed in CreateTFXPipeline.
	bool m_broken_colormask_with_depth = false;

	// Declare the feedback loop per draw with vkCmdSetAttachmentFeedbackLoopEnableEXT instead of
	// with the pipeline create flag, so a driver that programs its coherent primitive mode from
	// the declaration applies it to the draws that read rather than to every pipeline in the
	// latched pass. ⚠️ TRUE on an ordinary Turnip run since 2026-09-22: the create flag costs
	// 2.8x on wrc3@1x there and it is what the flagless path was taking. Every driver but Turnip
	// and Honeykrisp keeps the create flag. Decided by
	// GSDynamicFeedbackLoopPolicy.h, written once in CheckFeatures before the first pipeline
	// exists -- a pipeline's dynamic-state list cannot be changed afterwards -- and read in
	// CreateTFXPipeline and per draw in DoRenderHW.
	bool m_declare_loop_per_draw = false;
	// The aspects the last vkCmdSetAttachmentFeedbackLoopEnableEXT set. None between render passes.
	VkImageAspectFlags m_declared_loop = 0;

	// Take the attachment-feedback-loop spelling even on a device that advertises
	// rasterization-order attachment access. Decided by GSSelfReadRoadPolicy.h, written once in
	// CheckFeatures before any image or render pass exists, and read by UseFeedbackLoopLayout()
	// above. Two things set it: the driver database recognising a driver build measured to order
	// declared loops, and gsrunner's -declare-feedback-loop, which is experiment scaffolding
	// and still outranks the database where it is set.
	bool m_force_feedback_loop_layout = false;

	__fi bool IsDevicePowerVR() const { return (m_device_properties.vendorID == GpuVendorID::Imagination); }
	/// Samsung Xclipse (Exynos, AMD RDNA2).
	__fi bool IsDeviceXclipse() const { return (m_device_properties.vendorID == GpuVendorID::Samsung); }

	/// Returns true if the driver is malisx2, our Vulkan driver for Mali. It reports Arm's vendorID
	/// and driverID, so neither can be used here; driverInfo is what tells it apart.
	__fi bool IsDeviceMaliSX2() const { return GSDriverReport::IsMaliSX2Driver(m_device_driver_properties.driverInfo); }

	/// Returns true if running on an Apple GPU, under either MoltenVK or Asahi's Honeykrisp.
	/// Unlike the checks above this gates on driverID, because Apple silicon does not report
	/// Apple's vendorID on every driver — Honeykrisp reports Mesa's 0x10005, so a vendorID
	/// check would silently miss it.
	__fi bool IsDeviceAppleGPU() const
	{
		return (m_device_driver_properties.driverID == VK_DRIVER_ID_MOLTENVK ||
				m_device_driver_properties.driverID == VK_DRIVER_ID_MESA_HONEYKRISP);
	}

	// Creates a simple render pass.
	VkRenderPass GetRenderPass(VkFormat color_format, VkFormat depth_format,
		VkAttachmentLoadOp color_load_op = VK_ATTACHMENT_LOAD_OP_LOAD,
		VkAttachmentStoreOp color_store_op = VK_ATTACHMENT_STORE_OP_STORE,
		VkAttachmentLoadOp depth_load_op = VK_ATTACHMENT_LOAD_OP_LOAD,
		VkAttachmentStoreOp depth_store_op = VK_ATTACHMENT_STORE_OP_STORE,
		VkAttachmentLoadOp stencil_load_op = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
		VkAttachmentStoreOp stencil_store_op = VK_ATTACHMENT_STORE_OP_DONT_CARE, bool color_feedback_loop = false,
		bool depth_sampling = false);

	// Gets a non-clearing version of the specified render pass. Slow, don't call in hot path.
	VkRenderPass GetRenderPassForRestarting(VkRenderPass pass);

	// These command buffers are allocated per-frame. They are valid until the command buffer
	// is submitted, after that you should call these functions again.
	// Records the draws waiting for the driver's run entry first, so that whatever the caller records next lands
	// after them.
	__fi VkCommandBuffer GetCurrentCommandBuffer()
	{
		if (!m_run_groups.empty() || m_run_group_open)
			FlushRun();
		return m_current_command_buffer;
	}
	__fi VKStreamBuffer& GetTextureUploadBuffer() { return m_texture_stream_buffer; }
	VkCommandBuffer GetCurrentInitCommandBuffer();

	/// Allocates a descriptor set from the pool reserved for the current frame.
	VkDescriptorSet AllocatePersistentDescriptorSet(VkDescriptorSetLayout set_layout);

	/// Allocates a descriptor set from the current frame's pool chain, growing the chain if every
	/// existing link is full. Returns VK_NULL_HANDLE only when the device cannot give us another
	/// pool, or when the layout is one no pool of this shape can serve.
	VkDescriptorSet AllocateDescriptorSetFromFramePool(VkDescriptorSetLayout set_layout);

	/// Frees a descriptor set allocated from the global pool.
	void FreePersistentDescriptorSet(VkDescriptorSet set);

	// Fence "counters" are used to track which commands have been completed by the GPU.
	// If the last completed fence counter is greater or equal to N, it means that the work
	// associated counter N has been completed by the GPU. The value of N to associate with
	// commands can be retrieved by calling GetCurrentFenceCounter().
	u64 GetCompletedFenceCounter() const { return m_completed_fence_counter; }

	// Polls the submitted command buffers' fences without blocking and retires every one that has
	// signalled, advancing GetCompletedFenceCounter().
	void ScanForCommandBufferCompletion();

	// The value GetCompletedFenceCounter() reaches once the command buffer being recorded has been
	// submitted and the GPU has finished it.
	u64 GetCurrentFenceCounter() const { return m_frame_resources[m_current_frame].fence_counter; }

	// Schedule a vulkan resource for destruction later on. This will occur when the command buffer
	// is next re-used, and the GPU has finished working with the specified resource.
	void DeferBufferDestruction(VkBuffer object, VmaAllocation allocation, VmaAllocator allocator = VK_NULL_HANDLE);
	void DeferFramebufferDestruction(VkFramebuffer object);
	void DeferImageDestruction(VkImage object, VmaAllocation allocation);
	void DeferImageViewDestruction(VkImageView object);

	// Wait for a fence to be completed.
	// Also invokes callbacks for completion.
	void WaitForFenceCounter(u64 fence_counter);

	void WaitForGPUIdle();

	/// The present of a frame's own image, and what follows from the driver's answer: a swap chain that is out of date,
	/// or whose surface has turned, is made again at the next present, and a lost surface is recreated there. False when
	/// the image was not presented; the next one must not be acquired from this swap chain then.
	bool QueuePresent(VKSwapChain* swap_chain, const VkPresentInfoKHR& present_info);

	/// Has the swap chain made again at the next present. That is how the window gets back an image that was acquired
	/// and will not be presented.
	void RequestSwapChainRebuild() { m_resize_requested = true; }

	void RecordPresentAhead(GSTexture* const (&shown)[3]) override;
	void PresentHeld(u64 wait_ns) override;
	bool IsInPendingCommands(const GSTexture* tex) const override;

	void EndPacingChain() override;
	bool HasPendingPacingChain() const override { return m_chain_pending && !m_last_submit_failed; }
	void SubmitPacingChain() override;
	void ResetPacing() override;

	/// Whether the GPU is the slow part: at least 5 of the last 8 presents of a new picture found the submission of the
	/// picture before them unfinished. One bit a picture, the newest lowest, set for unfinished.
	static constexpr bool IsGPUBehind(u32 unfinished_presents) { return std::popcount(unfinished_presents & 0xFFu) >= 5; }

	/// What one present does about the GPU being behind: whether it counts in the history IsGPUBehind reads, that history
	/// after it, and whether the GS thread waits for the picture before. A present of the same picture again neither counts
	/// nor waits: it follows its picture at once and finds it unfinished while the GPU is well inside the picture's own
	/// time. `found_behind`: a pacing-chain wait completed the picture before, which counts as unfinished but needs no wait.
	struct PresentJudgement
	{
		bool counts;
		bool waits;
		u32 unfinished_presents;
	};
	static constexpr PresentJudgement JudgePresent(u32 unfinished_presents, bool new_picture, bool unfinished, bool found_behind)
	{
		if (!new_picture)
			return {false, false, unfinished_presents};
		const u32 history = (unfinished_presents << 1) | ((unfinished || found_behind) ? 1u : 0u);
		return {true, unfinished && IsGPUBehind(history), history};
	}

	// A stream ring replaced its buffer (VKStreamBuffer::Grow). Rebinds whatever refers to it by
	// handle, from the command buffer being recorded on.
	void OnStreamRingReplaced(const VKStreamBuffer& ring);

private:
	// Helper method to create a Vulkan instance.
	static VkInstance CreateVulkanInstance(const WindowInfo& wi, OptionalExtensions* oe, bool enable_debug_utils,
		bool enable_validation_layer);

	// Enable/disable debug message runtime.
	bool EnableDebugUtils();
	void DisableDebugUtils();

	void SubmitCommandBuffer(VKSwapChain* present_swap_chain);
	/// The present of an image whose commands have just been submitted, `ahead` of the command buffer being recorded or as
	/// part of it.
	void PresentSubmitted(VKSwapChain* present_swap_chain, bool ahead);

	/// Back to the pending commands from those that RecordPresentAhead began. These stay open and are not submitted.
	void StopRecordingAhead();
	/// Whether the field to be presented is the first of a picture (see WaitForPresentBefore).
	bool ShowsNewPicture() const;
	/// For a new picture, when all of its draws are there: tells frame generation if the GPU is still at the last one. Before
	/// the merge, because a shader chain submits, and that makes a held present wait.
	void NoteGpuBehind();
	/// The end of a field recorded ahead: keeps its present for PresentHeld.
	void HoldPresent();
	/// For a field recorded ahead that turns out not to be presented.
	void LeaveOutPresentAhead();
	/// Submits what was recorded ahead, for a present if there is a swap chain. It has no fence of its own: that of the
	/// command buffer being recorded, submitted later, says that this is finished too.
	bool SubmitAhead(VKSwapChain* present_swap_chain);
	/// Before the pending commands are submitted: what was recorded ahead of them goes, and a present that is held. The
	/// driver tells the window that a picture is finished with a submission of its own, which waits for all before it.
	void FinishRecordingAhead();

	/// Between a frame's submit and its present: while the GPU is behind, waits until it has finished the submission of the
	/// picture before. In mailbox mode, frames queued for display faster than the GPU finishes them replace each other, and
	/// the replaced ones are never seen. The wait also leaves one frame waiting at the GPU instead of two, so the next one is
	/// begun later and shows newer input. Android 14 and 16 wait for the same frame inside vkQueuePresentKHR, once the new
	/// one is queued; Android 13 does not. A present that shows no new picture neither waits nor counts.
	/// Returns whether the present counts as one of a new picture.
	bool WaitForPresentBefore(bool new_picture, u64 picture);
	/// Waits for the submission that covers this fence counter, which must not be the command buffer being recorded.
	void WaitForSubmission(u64 fence_counter);
	/// The command buffer whose fence covers this fence counter.
	u32 FindSubmission(u64 fence_counter) const;

	void MoveToNextCommandBuffer();

	enum class WaitType
	{
		None,
		Sleep,
		Spin,
	};

	static WaitType GetWaitType(bool wait, bool spin);
	void ExecuteCommandBuffer(WaitType wait_for_completion);

	// Allocates a temporary CPU staging buffer, fires the callback with it to populate, then copies to a GPU buffer.
	bool AllocatePreinitializedGPUBuffer(u32 size, VkBuffer* gpu_buffer, VmaAllocation* gpu_allocation,
		VkBufferUsageFlags gpu_usage, const std::function<void(void*)>& fill_callback);
	
	// Helper function for uploading indices.
	void UploadIndices(VKStreamBuffer& buffer, const void* index, size_t count);

	union RenderPassCacheKey
	{
		struct
		{
			u32 color_format : 8;
			u32 depth_format : 8;
			u32 color_load_op : 2;
			u32 color_store_op : 1;
			u32 depth_load_op : 2;
			u32 depth_store_op : 1;
			u32 stencil_load_op : 2;
			u32 stencil_store_op : 1;
			u32 color_feedback_loop : 1;
			u32 depth_sampling : 1;
		};

		u32 key;
	};

	using ExtensionList = std::vector<const char*>;
	static bool SelectInstanceExtensions(ExtensionList* extension_list, const WindowInfo& wi, OptionalExtensions* oe,
		bool enable_debug_utils);
	bool SelectDeviceExtensions(ExtensionList* extension_list);
	void SelectDeviceFeatures();
	bool CreateDevice(VkSurfaceKHR surface);
	void ProcessDeviceExtensions();
	void ResolveDeviceIdentity(u32 max_push_descriptors);

	bool CreateAllocator(VmaAllocator* allocator);
	bool CreateCommandBuffers(bool expand = false);
	u64 ReuseAfter(u32 index) const;
	bool CreateGlobalDescriptorPool();
	/// One link of a frame's descriptor-pool chain. See AllocateDescriptorSetFromFramePool.
	VkDescriptorPool CreateFrameDescriptorPool();

	VkRenderPass CreateCachedRenderPass(RenderPassCacheKey key);

	/// Arm's driver mishandles depth/stencil attachments whose two aspects have different load ops.
	/// PanVK and malisx2 take the ops as asked.
	bool MatchesDepthStencilLoadOps() const;

	/// An aspect that asked for CLEAR while the other asked for LOAD: both LOAD, and it gets cleared when the
	/// pass begins.
	struct LateDepthStencilClear
	{
		VkImageAspectFlags aspects;
		u32 attachment;
	};

	void CommandBufferCompleted(u32 index);
	void ActivateCommandBuffer(u32 index);
	void WaitForCommandBufferCompletion(u32 index);

	/// VK_EXT_device_fault post-mortem: on VK_ERROR_DEVICE_LOST, logs the driver's
	/// structured fault records (addresses, kinds, vendor codes) before the exit.
	void ReportDeviceFault();

	bool InitSpinResources();
	void DestroySpinResources();
	void WaitForSpinCompletion(u32 index);
	void SpinCommandCompleted(u32 index);
	void SubmitSpinCommand(u32 index, u32 cycles);
	void CalibrateSpinTimestamp();
	u64 GetCPUTimestamp();

	enum class QueryState
	{
		None,
		Querying,
		Ready,
	};

	struct FrameResources
	{
		// [0] - Init (upload) command buffer, [1] - draw command buffer, [2] - a present submitted ahead of [1]
		// (RecordPresentAhead), [3] - takes the place of [0] once that was submitted with [2]
		VkCommandPool command_pool = VK_NULL_HANDLE;
		std::array<VkCommandBuffer, 4> command_buffers{};
		// Per-frame descriptor pools, reset wholesale each time the frame is reused. A CHAIN, not
		// one pool: allocation walks it and appends another link when the current one is full, so
		// the frame's capacity is whatever the frame turns out to need. See
		// AllocateDescriptorSetFromFramePool. Created lazily, so a device that never allocates
		// from it -- every device on the push-descriptor path, i.e. everything but Mali -- never
		// has one.
		std::vector<VkDescriptorPool> descriptor_pools;
		// Which link allocations are coming from, and how many sets it has served since it was
		// reset. The count decides when the link is full -- drivers are not reliable about saying
		// so -- and it also separates "full" from "no link of this shape can ever serve that
		// layout": a request an EMPTY link refuses is unservable, and growing for it would append
		// pools forever.
		u32 descriptor_pool_cursor = 0;
		u32 descriptor_pool_cursor_sets = 0;
		VkFence fence = VK_NULL_HANDLE;
		u64 fence_counter = 0;
		// Draws the buffer was submitted with, for the readback kick's price (DrawsUnfinished).
		u32 draws = 0;
		s32 spin_id = -1;
		u32 submit_timestamp = 0;
		bool init_buffer_used = false;
		bool ahead_used = false; ///< command_buffers[2] was submitted
		bool ahead_timed = false; ///< command_buffers[2] writes its two timestamps
		bool needs_fence_wait = false;
		QueryState timestamp_query_state = QueryState::None;
		QueryState pipeline_statistics_query = QueryState::None;

		std::vector<std::function<void()>> cleanup_resources;
	};

	struct SpinResources
	{
		VkCommandPool command_pool = VK_NULL_HANDLE;
		VkCommandBuffer command_buffer = VK_NULL_HANDLE;
		VkSemaphore semaphore = VK_NULL_HANDLE;
		VkFence fence = VK_NULL_HANDLE;
		u32 cycles = 0;
		bool in_progress = false;
	};

	VkInstance m_instance = VK_NULL_HANDLE;
	VkPhysicalDevice m_physical_device = VK_NULL_HANDLE;
	VkDevice m_device = VK_NULL_HANDLE;
	VmaAllocator m_allocator = VK_NULL_HANDLE;
	VmaAllocator m_upload_growth_allocator = VK_NULL_HANDLE;

	VkCommandBuffer m_current_command_buffer = VK_NULL_HANDLE;

	VkDescriptorPool m_global_descriptor_pool = VK_NULL_HANDLE;

	// A layout an EMPTY frame descriptor pool refused: the pool shape reserves no descriptors of
	// some type it declares, so growing the chain for it would never help. Warned once.
	bool m_frame_pool_layout_refused_warned = false;

	// Cleared in ProcessDeviceExtensions when VK_KHR_push_descriptor is missing, takes too few
	// descriptors or is not to be trusted (VulkanDeviceRules::avoid_push_descriptors); texture binding
	// then uses per-frame descriptor sets.
	bool m_use_push_descriptors = true;

	// The resolved GPU and driver profile, and the device rules keyed on the device's identity.
	// Both are resolved in ProcessDeviceExtensions, as soon as the driver properties are known.
	GpuProfileSelection m_gpu_profile;
	VulkanDeviceRules m_device_rules;

	GSStreamRingMemoryDecision m_stream_ring_memory;

	// The window support the instance and device were created with, from the window at creation.
	// Type Surfaceless if the device cannot present.
	WindowSystemExtensions m_window_system;

	VkQueue m_graphics_queue = VK_NULL_HANDLE;
	VkQueue m_present_queue = VK_NULL_HANDLE;
	u32 m_graphics_queue_family_index = 0;
	u32 m_present_queue_family_index = 0;

	ReadbackSpinManager m_spin_manager;
	VkQueue m_spin_queue = VK_NULL_HANDLE;
	VkDescriptorSetLayout m_spin_descriptor_set_layout = VK_NULL_HANDLE;
	VkPipelineLayout m_spin_pipeline_layout = VK_NULL_HANDLE;
	VkPipeline m_spin_pipeline = VK_NULL_HANDLE;
	VkBuffer m_spin_buffer = VK_NULL_HANDLE;
	VmaAllocation m_spin_buffer_allocation = VK_NULL_HANDLE;
	VkDescriptorSet m_spin_descriptor_set = VK_NULL_HANDLE;
	std::array<SpinResources, NUM_COMMAND_BUFFERS> m_spin_resources;
#ifdef _WIN32
	double m_queryperfcounter_to_ns = 0;
#endif
	double m_spin_timestamp_scale = 0;
	double m_spin_timestamp_offset = 0;
	u32 m_spin_queue_family_index = 0;
	u32 m_command_buffer_render_passes = 0;
	u32 m_spin_timer = 0;
	bool m_spinning_supported = false;
	bool m_spin_queue_is_graphics_queue = false;
	bool m_spin_buffer_initialized = false;

	VkQueryPool m_timestamp_query_pool = VK_NULL_HANDLE;
	float m_accumulated_gpu_time = 0.0f;
	bool m_gpu_timing_enabled = false;
	bool m_gpu_timing_supported = false;

	VkQueryPool m_pipeline_statistics_query_pool = VK_NULL_HANDLE;
	GPUPipelineStatistics m_accumulated_gpu_pipeline_statistics{};
	bool m_gpu_pipeline_statistics_enabled = false;
	bool m_gpu_pipeline_statistics_supported = false;
	bool m_wants_new_timestamp_calibration = false;
	VkTimeDomainKHR m_calibrated_timestamp_type = VK_TIME_DOMAIN_DEVICE_KHR;
	// vkGetCalibratedTimestampsKHR or vkGetCalibratedTimestampsEXT, whichever extension is enabled.
	PFN_vkGetCalibratedTimestampsKHR m_get_calibrated_timestamps = nullptr;

	CommandRing m_command_ring;
	u64 m_chain_counter = 0;
	u64 m_chain_draws = 0;
	u32 m_chain_counted = 0;
	bool m_chain_pending = false;
	bool m_chain_found_behind = false;

	std::array<FrameResources, NUM_COMMAND_BUFFERS> m_frame_resources;
	u64 m_next_fence_counter = 1;
	u64 m_completed_fence_counter = 0;
	u32 m_current_frame = 0;

	// For WaitForPresentBefore: the last submission that presented a new picture, and what IsGPUBehind reads.
	u64 m_last_present_fence_counter = 0;
	u32 m_unfinished_presents = 0;

	/// The submission with the last draws of the picture that the field being presented shows, and of the one held.
	static constexpr u64 NOT_SUBMITTED = ~0ull;
	u64 m_shown_picture = NOT_SUBMITTED;
	u64 m_held_picture = 0;
	bool m_held_new_picture = false;
	/// The present that is held is of a field, whose commands wait too. It may take the place of a picture that frame
	/// generation holds (GSLsfg::IsPresentHeld), which is with the GPU already.
	bool m_field_held = false;
	/// Frame generation makes pictures for the present that is being built.
	bool m_present_generates = false;
	u64 m_next_held_look = 0;
	/// The submission that the last present waits for on the GPU.
	u64 m_presented_fence_counter = 0;
	/// The submission with the draws that were pending when a field of an earlier picture was presented, until the next field.
	/// And whether the GPU was still at them by then, for the last eight such fields, one bit each.
	u64 m_draws_with_field = 0;
	u8 m_draws_with_field_unfinished = 0;
	/// What a field recorded ahead reads and what it is merged into, until StopRecordingAhead.
	std::array<GSTexture*, 4> m_shown_ahead = {};

	bool m_last_submit_failed = false;

	std::map<u32, VkRenderPass> m_render_pass_cache;
	// Keyed by the pass handle, which is unique to the ops the pass was asked for.
	std::unordered_map<VkRenderPass, LateDepthStencilClear> m_late_depth_stencil_clears;

	VkDebugUtilsMessengerEXT m_debug_messenger_callback = VK_NULL_HANDLE;

	VkPhysicalDeviceFeatures m_device_features = {};
	VkPhysicalDeviceProperties m_device_properties = {};
	VkPhysicalDeviceDriverPropertiesKHR m_device_driver_properties = {};
	OptionalExtensions m_optional_extensions = {};
	bool m_colorclip_fallback_to_hdr = false;

	// For the driver report written beside a GS dump: what the device was created with and the
	// self-read road CheckFeatures chose. Recorded only; nothing reads them to decide anything.
	std::vector<std::string> m_enabled_device_extensions;
	std::vector<std::string> m_missing_device_extensions;
	std::string m_report_self_read_road;
	bool m_report_declare_depth_loop = false;

	u32 m_max_framebuffer_width = 0;
	u32 m_max_framebuffer_height = 0;
public:
	// TFX pipeline key layout: begin. cmake/GSKeyLayoutId.cmake hashes what lies between these markers to name
	// the recorded key lists (GSDeviceVK::SetGameIdentity): a change here means old keys describe other pipelines.
	enum FeedbackLoopFlag : u8
	{
		FeedbackLoopFlag_None = 0,
		FeedbackLoopFlag_ReadAndWriteRT = 1,
		FeedbackLoopFlag_ReadDepth = 2,
		FeedbackLoopFlag_ReadAndWriteDepth = 4,
	};

	enum class ResourceType
	{
		SRV, // Shader resource view (read only)
		UAV, // Unordered access (read/write)
	};

	static constexpr GSTextureVK::Layout GetResourceLayout(ResourceType type)
	{
		switch (type)
		{
			default:
				pxFailRel("Impossible.");
			case ResourceType::SRV:
				return GSTextureVK::Layout::ShaderReadOnly;
			case ResourceType::UAV:
				return GSTextureVK::Layout::ReadWriteImage;
		}
	}

	struct alignas(8) PipelineSelector
	{
		GSHWDrawConfig::PSSelector ps;

		union
		{
			struct
			{
				u32 topology : 2;
				u32 rt : 1;
				u32 ds : 1;
				u32 line_width : 1;
				u32 feedback_loop_flags : 3;
				u32 raster_order : 1;
				// GSHWDrawConfig::stencil_counter: 0 off, 1 INCR_WRAP, 2 DECR_WRAP where the depth test passes.
				u32 stencil_counter : 2;
			};

			u32 key;
		};

		GSHWDrawConfig::BlendState bs;
		GSHWDrawConfig::VSSelector vs;
		GSHWDrawConfig::DepthStencilSelector dss;
		GSHWDrawConfig::ColorMaskSelector cms;

		__fi bool operator==(const PipelineSelector& p) const { return BitEqual(*this, p); }
		__fi bool operator!=(const PipelineSelector& p) const { return !BitEqual(*this, p); }

		__fi PipelineSelector() { std::memset(this, 0, sizeof(*this)); }

		__fi bool IsRTFeedbackLoop() const { return ((feedback_loop_flags & FeedbackLoopFlag_ReadAndWriteRT) != 0); }
		__fi bool IsDepthFeedbackLoop() const { return ((feedback_loop_flags & FeedbackLoopFlag_ReadAndWriteDepth) != 0); }
		__fi bool IsTestingAndSamplingDepth() const { return ((feedback_loop_flags & (FeedbackLoopFlag_ReadDepth | FeedbackLoopFlag_ReadAndWriteDepth)) != 0); }
	};
	static_assert(sizeof(PipelineSelector) == 32, "Pipeline selector is 32 bytes");
	// TFX pipeline key layout: end.

	/// Whether a key read back from a recorded list may be built. Keys come from a list written under
	/// this key layout and each record passed its checksum, so these always hold. They are checked
	/// anyway, since a bad key would be compiled on a worker thread: every field that indexes a table
	/// or names an enum, and every bit a real key leaves zero.
	static bool IsLoadableTFXKey(const PipelineSelector& p);

	/// Depth with stencil where stencil_on_request keeps depth and stencil apart: a render pass of its own, so a
	/// pipeline of its own. The key's bit above stencil_counter, which no other device sets; it is named here rather
	/// than in the key layout above so that their recorded key lists keep their names.
	static constexpr u32 TFX_KEY_DS_STENCIL = 1u << 11;
	/// The depth slot of GetTFXRenderPass: 0 none, 1 depth, 2 depth with stencil.
	static __fi u32 DepthSlot(const PipelineSelector& p) { return p.ds ? (1u + ((p.key & TFX_KEY_DS_STENCIL) ? 1u : 0u)) : 0u; }
	static __fi void SetDepthStencilSlot(PipelineSelector& p, bool stencil)
	{
		p.key = (p.key & ~TFX_KEY_DS_STENCIL) | (stencil ? TFX_KEY_DS_STENCIL : 0u);
	}

	struct PipelineSelectorHash
	{
		std::size_t operator()(const PipelineSelector& e) const noexcept
		{
			std::size_t hash = 0;
			HashCombine(hash, e.vs.key, e.ps.key_hi, e.ps.key_lo, e.dss.key, e.cms.key, e.bs.key, e.key);
			return hash;
		}
	};

	enum : u32
	{
		NUM_TFX_DYNAMIC_OFFSETS = 2,
		NUM_UTILITY_SAMPLERS = 1,
		CONVERT_PUSH_CONSTANTS_SIZE = 96,

		NUM_CAS_PIPELINES = 2,
		NUM_FSR1_PIPELINES = 2, // [0] RCAS, [1] EASU
	};
	enum TFX_DESCRIPTOR_SET : u32
	{
		TFX_DESCRIPTOR_SET_UBO,
		TFX_DESCRIPTOR_SET_TEXTURES,

		NUM_TFX_DESCRIPTOR_SETS,
	};
	enum TFX_TEXTURES : u32
	{
		TFX_TEXTURE_TEXTURE = 0,
		TFX_TEXTURE_PALETTE,
		TFX_TEXTURE_RT,
		TFX_TEXTURE_PRIMID,
		TFX_TEXTURE_DEPTH,
		TFX_TEXTURE_RT_ROV,
		TFX_TEXTURE_DEPTH_ROV,

		NUM_TFX_TEXTURES
	};

private:
	std::unique_ptr<VKSwapChain> m_swap_chain;
	// The vsync mode last asked for, before frame generation forces FIFO.
	GSVSyncMode m_requested_vsync_mode = GSVSyncMode::Disabled;
	bool m_resize_requested = false;
#ifdef __ANDROID__
	// The ID of the last present, and the phase loop that reads the compositor's reports of them: its swap chain is
	// null while Panel Sync is off.
	u32 m_present_id = 0;
	VkSwapchainKHR m_phase_chain = VK_NULL_HANDLE;
	PanelSync::PhaseLoop m_phase_loop;
	void ResetPhaseLoop(VkSwapchainKHR chain);
	void FollowPresentation(VKSwapChain* swap_chain, u32 id, bool new_picture);
#endif
	bool m_is_presenting = false;

	VkDescriptorSetLayout m_utility_ds_layout = VK_NULL_HANDLE;
	VkPipelineLayout m_utility_pipeline_layout = VK_NULL_HANDLE;
	// Cached last-set utility push constants, replayed after a command-buffer rollover restart
	// (present or render pass) so mobile Vulkan drivers don't draw with stale coordinates.
	std::array<u8, CONVERT_PUSH_CONSTANTS_SIZE> m_utility_push_constants{};
	u32 m_utility_push_constants_size = 0;

	VkDescriptorSetLayout m_tfx_ubo_ds_layout = VK_NULL_HANDLE;
	VkDescriptorSetLayout m_tfx_texture_ds_layout = VK_NULL_HANDLE;
	VkPipelineLayout m_tfx_pipeline_layout = VK_NULL_HANDLE;

	VKStreamBuffer m_vertex_stream_buffer;
	VKStreamBuffer m_index_stream_buffer;
	VKStreamBuffer m_expand_index_stream_buffer;
	VKStreamBuffer m_vertex_uniform_stream_buffer;
	VKStreamBuffer m_fragment_uniform_stream_buffer;
	VKStreamBuffer m_texture_stream_buffer;
	VkBuffer m_expand_index_buffer = VK_NULL_HANDLE;
	VmaAllocation m_expand_index_buffer_allocation = VK_NULL_HANDLE;

	VkSampler m_point_sampler = VK_NULL_HANDLE;
	VkSampler m_linear_sampler = VK_NULL_HANDLE;

	std::unordered_map<u32, VkSampler> m_samplers;

	std::vector<VkPipeline> m_convert;
	VkPipeline m_depth_without_base[2] = {}; // into depth, and into depth with stencil; made when first needed
	std::vector<VkPipeline> m_convert_s8; // depth-output converts into depth with stencil, under stencil_on_request
	std::array<VkPipeline, static_cast<int>(PresentShader::Count)> m_present{};
	std::array<VkPipeline, 2> m_merge{};
	std::array<VkPipeline, NUM_INTERLACE_SHADERS> m_interlace{};
	VkPipeline m_colclip_setup_pipelines[3][2] = {}; // [depth slot][feedback_loop]
	VkPipeline m_colclip_finish_pipelines[3][2] = {}; // [depth slot][feedback_loop]

	// The stencil counter's resolve (DrawStencilCounter): reads a copy of the target and the stencil
	// aspect, so it has its own two-texture layout. One pipeline per RGB write mask, made on first use.
	VkDescriptorSetLayout m_stencil_counter_ds_layout = VK_NULL_HANDLE;
	VkPipelineLayout m_stencil_counter_pipeline_layout = VK_NULL_HANDLE;
	std::array<VkPipeline, 8> m_stencil_counter_resolve_pipelines = {};
	VkRenderPass m_primid_image_setup_render_passes[2][2] = {}; // [depth][clear]
	VkPipeline m_primid_image_setup_pipelines[2][4] = {}; // [depth][datm]
	VkPipeline m_fxaa_pipeline = {};
	VkPipeline m_shadeboost_pipeline = {};

	VkPipeline GetConvertPipeline(ShaderConvertSelector shader) const
	{
		return m_convert[shader.Index()];
	}

	VkPipeline GetConvertPipeline(ShaderConvert shader) const
	{
		return m_convert[ShaderConvertSelector(shader).Index()];
	}

	/// The convert pipeline for drawing into dTex: depth with stencil takes its own render pass.
	VkPipeline GetConvertPipelineFor(ShaderConvertSelector shader, const GSTextureVK* dTex) const
	{
		if (shader.DepthOutput() && !shader.DATMConvertShader() && DepthSlot(dTex) == 2)
			return m_convert_s8[shader.Index()];
		return m_convert[shader.Index()];
	}

	/// Guards m_tfx_vertex_shaders and m_tfx_fragment_shaders, which precompile workers fill too.
	std::mutex m_tfx_shader_mutex;
	std::unordered_map<u32, VkShaderModule> m_tfx_vertex_shaders;
	std::unordered_map<GSHWDrawConfig::PSSelector, VkShaderModule, GSHWDrawConfig::PSSelectorHash>
		m_tfx_fragment_shaders;
	/// GS thread only. A precompiled pipeline moves in here when it is first drawn with.
	std::unordered_map<PipelineSelector, VkPipeline, PipelineSelectorHash> m_tfx_pipelines;
	// The last lookup: consecutive draws often use the same pipeline, and a match skips the hash and bucket walk.
	PipelineSelector m_last_tfx_selector = {};
	VkPipeline m_last_tfx_pipeline = VK_NULL_HANDLE;

	/// The device's shader and pipeline builders, started with the device and stopped before anything a
	/// job reads is destroyed. Anything that can build a pipeline off the GS thread submits to it.
	GSCompileQueue m_compile_queue;

	// Pipeline precompile. Each game's TFX pipeline keys are recorded in a pack in the game's cache
	// directory as they are first created; when that game starts again, the compile queue builds the
	// recorded pipelines in first-use order, ahead of the draws that need them. The pipelines are
	// the ones the GS thread would have built -- same key, same CreateTFXPipeline -- so this moves
	// work off the GS thread without changing what is drawn.
	struct TFXPrecompileJob
	{
		GSCompileQueue::Ticket ticket;
		/// Written by whichever thread runs the job, read after the queue says it ran.
		std::shared_ptr<VkPipeline> pipeline;
	};
	/// GS thread only.
	std::unordered_map<PipelineSelector, TFXPrecompileJob, PipelineSelectorHash> m_precompile_jobs;
	/// The game's key list (each key with the last session that drew with it), held in RAM and written
	/// by the shader cache's background writer, and this session's number in it. Swapped on the GS
	/// thread only, with no draw in flight.
	std::shared_ptr<GSCacheFile::Pack> m_tfx_key_pack;
	u32 m_tfx_key_session = 0;

	void SetGameIdentity(const std::string& serial, u32 crc) override;
	void PrepareShaderCacheClear() override;
	/// Drops the precompile jobs no worker has started, waits for the ones a worker has, and destroys
	/// every pipeline built but not drawn with. GS thread only.
	void StopPipelinePrecompile();
	/// The result of a precompile job for p: built here if no worker had started it, else waited for.
	/// nullopt if there is no job or the build failed (the caller builds p itself then).
	std::optional<VkPipeline> TakePrecompiledTFXPipeline(const PipelineSelector& p);
	void RecordTFXPipelineKey(const PipelineSelector& p);
	/// What decides which pipeline a key describes on this device, besides the key layout. A key list
	/// written under a different value is set aside, so a key is never built on a device configuration
	/// it was not recorded on.
	std::string GetTFXPipelineKeyFingerprint() const;

	VkRenderPass m_utility_color_render_pass_load = VK_NULL_HANDLE;
	VkRenderPass m_utility_color_render_pass_clear = VK_NULL_HANDLE;
	VkRenderPass m_utility_color_render_pass_discard = VK_NULL_HANDLE;
	VkRenderPass m_utility_depth_render_pass_load = VK_NULL_HANDLE;
	VkRenderPass m_utility_depth_render_pass_clear = VK_NULL_HANDLE;
	VkRenderPass m_utility_depth_render_pass_discard = VK_NULL_HANDLE;
	VkRenderPass m_utility_depth_s8_render_pass_load = VK_NULL_HANDLE; // depth with stencil, under stencil_on_request
	VkRenderPass m_utility_depth_s8_render_pass_clear = VK_NULL_HANDLE;
	VkRenderPass m_utility_depth_s8_render_pass_discard = VK_NULL_HANDLE;
	u32 m_depth_stencil_gifts = 0; // GiveDepthStencil calls since m_depth_stencil_gift_frame
	u32 m_depth_stencil_gift_frame = 0;
	VkRenderPass m_date_setup_render_pass = VK_NULL_HANDLE;
	VkRenderPass m_swap_chain_render_pass = VK_NULL_HANDLE;

	VkRenderPass m_tfx_render_pass[2][3][2][3][2][2][3][3] = {}; // [rt][depth slot][colclip][date][fbl][dsp][rt_op][ds_op]

	VkDescriptorSetLayout m_cas_ds_layout = VK_NULL_HANDLE;
	VkPipelineLayout m_cas_pipeline_layout = VK_NULL_HANDLE;
	std::array<VkPipeline, NUM_CAS_PIPELINES> m_cas_pipelines = {};
	VkDescriptorSetLayout m_fsr1_ds_layout = VK_NULL_HANDLE;
	VkPipelineLayout m_fsr1_pipeline_layout = VK_NULL_HANDLE;
	std::array<VkPipeline, NUM_FSR1_PIPELINES> m_fsr1_pipelines = {};
	VkDescriptorSetLayout m_sgsr_ds_layout = VK_NULL_HANDLE;
	VkPipelineLayout m_sgsr_pipeline_layout = VK_NULL_HANDLE;
	/// One per variant: plain and edge-direction. Still one pass each.
	std::array<VkPipeline, NUM_SGSR_PIPELINES> m_sgsr_pipelines = {};
	VkPipeline m_imgui_pipeline = VK_NULL_HANDLE;
#ifdef ENABLE_KOTLIN_UI
	/// For the host overlay (GSHostOverlay). Made the first time it is drawn.
	VkPipeline m_imgui_premultiplied_pipeline = VK_NULL_HANDLE;
#endif

	GSHWDrawConfig::VSConstantBuffer m_vs_cb_cache;
	GSHWDrawConfig::PSConstantBuffer m_ps_cb_cache;
	GSHWDrawConfig::VSPushConstants m_vs_pc_cache;

	std::string m_tfx_source;

	GSTexture* CreateSurface(GSTexture::Usage usage, int width, int height, int levels, GSTexture::Format format) override;

	void DoMerge(GSTexture* sTex[3], GSVector4* sRect, GSTexture* dTex, GSVector4* dRect, const MergeTopBand* top_band, const GSRegPMODE& PMODE,
		const GSRegEXTBUF& EXTBUF, u32 c, const Filter filter) final;
	void DoInterlace(GSTexture* sTex, const GSVector4& sRect, GSTexture* dTex, const GSVector4& dRect,
		ShaderInterlace shader, Filter filter, const InterlaceConstantBuffer& cb) final;
	void DoShadeBoost(GSTexture* sTex, GSTexture* dTex, const float params[4]) final;
	void DoFXAA(GSTexture* sTex, GSTexture* dTex) final;
	bool DoApplyShaderChain(GSTexture* sTex, GSTexture* dTex) override;

public:
	/// Runs the loaded shader chain on a frame generation produced, recorded into [cmd] (frame
	/// generation's own command buffer, not the device's). [in] is in SHADER_READ_ONLY_OPTIMAL and
	/// [out] in COLOR_ATTACHMENT_OPTIMAL, where the chain leaves it. False when no chain is loaded,
	/// or it failed: the caller shows the frame unshaded.
	/// Where a pixel of the ImGui overlay lands on the swap chain image, turned as RenderImGui turns
	/// it under a rotated present. Returns false, writing nothing, when the present is not turned.
	bool OverlayPixelToSwapChain(float lx, float ly, float& px, float& py) const;

	/// The present's copy pipeline, for frame generation's draw of a generated frame on a rotated present.
	VkPipeline GetPresentCopyPipeline() const { return m_present[static_cast<int>(PresentShader::COPY)]; }

	/// The present's quad for [draw] (presentation pixels): its corners top-left, top-right, bottom-left,
	/// bottom-right in swap chain NDC, turned as DrawStretchRect turns the real frame's. False when the
	/// present is not turned.
	bool PresentQuadNDC(const float draw[4], float ndc[8]) const;

	bool ShadeGeneratedFrame(VkCommandBuffer cmd, VkImage in, VkFormat in_format, u32 in_w, u32 in_h,
		VkImage out, VkFormat out_format, u32 out_w, u32 out_h);

private:

	/// librashader filter chain state. The handle is void* rather than
	/// libra_vk_filter_chain_t so this header doesn't need librashader.h — that header
	/// only exists when the Rust toolchain built the lib (ARMSX2_HAS_LIBRASHADER).
	/// The chain is rebuilt only when the preset path changes: creating it compiles the
	/// whole slang chain, while the per-frame call is just command recording.
	void* m_shader_chain = nullptr;
	std::string m_shader_chain_preset;
	bool m_shader_chain_failed = false;
	size_t m_shader_frame_count = 0;
	/// Last parameter-override generation pushed into m_shader_chain. Zeroed whenever the
	/// chain is (re)created, because a new chain starts at the preset's initial values and
	/// has to be re-fed regardless of whether the store changed.
	u64 m_shader_param_generation = 0;
	void DestroyShaderChain();
	void ReleaseShaderChain() override { DestroyShaderChain(); }
	void ApplyShaderChainParams();

	bool DoCAS(
		GSTexture* sTex, GSTexture* dTex, bool sharpen_only, const std::array<u32, NUM_CAS_CONSTANTS>& constants) final;

	bool DoFSR1EASU(GSTexture* sTex, GSTexture* dTex, const std::array<u32, NUM_FSR1_CONSTANTS>& constants) final;
	bool DoFSR1RCAS(GSTexture* sTex, GSTexture* dTex, const std::array<u32, NUM_FSR1_CONSTANTS>& constants) final;
	bool DoSGSR(GSTexture* sTex, GSTexture* dTex, const std::array<u32, NUM_SGSR_CONSTANTS>& constants,
		bool edge_direction) final;
	/// Shared body of the two above: same layout, same push range, different pipeline and
	/// different input-side synchronisation.
	bool DoFSR1Pass(
		GSTexture* sTex, GSTexture* dTex, bool easu_pass, const std::array<u32, NUM_FSR1_CONSTANTS>& constants);

	VkSampler GetSampler(GSHWDrawConfig::SamplerSelector ss);

	VkShaderModule GetTFXVertexShader(GSHWDrawConfig::VSSelector sel);
	VkShaderModule GetTFXFragmentShader(const GSHWDrawConfig::PSSelector& sel);
	VkPipeline CreateTFXPipeline(const PipelineSelector& p);
	VkPipeline GetTFXPipeline(const PipelineSelector& p);

	VkShaderModule GetUtilityVertexShader(const std::string& source, const char* replace_main);
	VkShaderModule GetUtilityFragmentShader(const std::string& source, const char* replace_main);

	bool CreateDeviceAndSwapChain();

	/// Fills m_features and the device-constant state beside it. Runs once, after the device
	/// exists and before any image, render pass or pipeline. The pieces below run in this order;
	/// each reads only what an earlier one has made final.
	bool CheckFeatures();
	/// Publishes the GPU and driver profile to the device.
	void PublishGPUProfile();
	void NoteFrameGenerationCapability();
	/// Framebuffer fetch, texture barriers and the declared-loop spelling: the self-read road.
	GSSelfReadRoadDecision ResolveSelfReadRoad();
	/// Feature bits that depend on the device alone, plus the road bits already set.
	void ResolveFeatureTable();
	/// The fast stencil shadow and the feedback-loop carry's device facts.
	void ResolveFeedbackConsumers(const GSSelfReadRoadDecision& road);
	/// Depth sampling and depth feedback. Returns whether the depth loop is declared.
	bool ResolveDepthFeedback(const GSSelfReadRoadDecision& road);
	void ResolveStreamRingMemory();
	void LogResolvedFeatures(const GSSelfReadRoadDecision& road, bool declare_depth_loop);
	/// Format support, texture size limits and ROV. False if a required format is missing.
	bool CheckFormatSupport();
	bool CreateNullTexture();
	bool CreateBuffers();

	/// Cleans every stream ring's outstanding writes out of the CPU's caches. Called from
	/// SubmitCommandBuffer immediately before vkQueueSubmit, which is the last point before the
	/// GPU can read any of them, and the only point that needs it.
	void FlushStreamRingWrites();
	bool CreatePipelineLayouts();
	bool CreateRenderPasses();

	bool CompileConvertPipelines();
	bool CompilePresentPipelines();
	bool CompileInterlacePipelines();
	bool CompileMergePipelines();
	bool CompilePostProcessingPipelines();
	bool CompileCASPipelines();
	bool CompileFSR1Pipelines();
	bool CompileSGSRPipeline();

	VkPipeline CompileImGuiPipeline(VkBlendFactor src_factor, VkBlendFactor dst_alpha_factor);
	void RenderImGui();
	void RenderBlankFrame();

	/// Brings frame generation up or down to match the settings, rebuilding the swap chain first when
	/// it does not suit frame generation, or, with frame generation off, when it was built for it.
	/// Called from DoBeginPresent before the acquire, and nowhere a recorded command buffer uses the
	/// swap chain.
	void UpdateFrameGeneration();
	bool RebuildSwapChainForFrameGeneration(bool generate);

	void DestroyResources();

protected:
	using GSDevice::DoStretchRect; // Suppress overloaded virtual function warning
	virtual void DoStretchRect(GSTexture* sTex, const GSVector4& sRect, GSTexture* dTex, const GSVector4& dRect,
		ShaderConvertSelector shader, Filter filter) override;
public:
	GSDeviceVK();
	~GSDeviceVK() override;

	__fi static GSDeviceVK* GetInstance() { return static_cast<GSDeviceVK*>(g_gs_device.get()); }

	// Returns a list of Vulkan-compatible GPUs.
	using GPUList = std::vector<std::pair<VkPhysicalDevice, GSAdapterInfo>>;
	static GPUList EnumerateGPUs();
	static GPUList EnumerateGPUs(VkInstance instance);
	static std::vector<GSAdapterInfo> GetAdapterInfo();

	/// Returns true if Vulkan is suitable as a default for the devices in the system.
	static bool IsSuitableDefaultRenderer();

	/// The window support a window needs. See WindowSystemExtensions.
	static WindowSystemExtensions GetWindowSystemExtensions(const WindowInfo& wi);

	/// ds is a depth slot (DepthSlot): 0 none, 1 depth, 2 depth with stencil where stencil_on_request splits them.
	__fi VkRenderPass GetTFXRenderPass(bool rt, u32 ds, bool colclip, bool stencil, bool fbl, bool dsp,
		VkAttachmentLoadOp rt_op, VkAttachmentLoadOp ds_op) const
	{
		return m_tfx_render_pass[rt][ds][colclip][stencil][fbl][dsp][rt_op][ds_op];
	}

	/// Whether a depth buffer takes depth slot 2 (TFX_KEY_DS_STENCIL). Only stencil_on_request makes one, so
	/// everywhere else pipelines and passes are keyed as before.
	__fi bool IsStencilSlot(const GSTexture* ds) const
	{
		return m_features.stencil_on_request && static_cast<const GSTextureVK*>(ds)->HasStencilAspect();
	}
	__fi u32 DepthSlot(const GSTexture* ds) const { return ds ? (IsStencilSlot(ds) ? 2 : 1) : 0; }
	__fi VkSampler GetPointSampler() const { return m_point_sampler; }
	__fi VkSampler GetLinearSampler() const { return m_linear_sampler; }

	/// What frame generation needs to draw the ImGui overlay onto its generated frames the way
	/// RenderImGui draws it onto the real one.
	__fi VkPipeline GetImGuiPipeline() const { return m_imgui_pipeline; }
	__fi VkPipelineLayout GetUtilityPipelineLayout() const { return m_utility_pipeline_layout; }
	__fi VkDescriptorSetLayout GetUtilityDescriptorSetLayout() const { return m_utility_ds_layout; }
	__fi bool UsesPushDescriptors() const { return m_use_push_descriptors; }

	RenderAPI GetRenderAPI() const override;
	bool HasSurface() const override;
	void GiveDepthStencil(GSTexture* ds) override;
	void DoCopyDepthWithoutBase(GSTexture* sTex, GSTexture* dTex, u32 base) override;

	bool Create(GSVSyncMode vsync_mode, bool allow_present_throttle) override;
	void Destroy() override;

	bool UpdateWindow() override;
	void ResizeWindow(u32 new_window_width, u32 new_window_height, float new_window_scale) override;
	bool SupportsExclusiveFullscreen() const override;
	void DestroySurface() override;
	DisplayRotation GetSurfacePreRotation() const override;
	std::string GetDriverInfo() const override;
	void CollectDriverReport(GSDriverReport::BackendReport& out) const override;

	void SetVSyncMode(GSVSyncMode mode, bool allow_present_throttle) override;

	PresentResult DoBeginPresent(bool frame_skip) override;
	void EndPresent() override;
	bool IsPresenting() const;

	bool SetGPUTimingEnabled(bool enabled) override;
	void StartGPUTiming(u32 index);
	void EndGPUTiming(u32 index);
	void ReadGPUTiming(u32 index);
	float GetAndResetAccumulatedGPUTime() override;

	bool SetGPUPipelineStatisticsEnabled(bool enabled) override;
	GPUPipelineStatistics GetAndResetAccumulatedGPUPipelineStatistics() override;

	void EnableExtendedStats(bool enabled) override;
	std::vector<std::string> GetExtendedStats() const override;

	void PushDebugGroup(const char* fmt, ...) override;
	void PopDebugGroup() override;
	void PushDrawLabel(const std::string_view label) override;
	void PopDrawLabel() override;
	void InsertDebugMessage(DebugMessageCategory category, const char* fmt, ...) override;

	// Helpers and utility draws.
	void DrawPrimitive();
	void DrawIndexedPrimitive();
	void DrawIndexedPrimitive(int offset, int count);
	void DrawIndexedPrimitiveVSExpand(int offset, int count, bool vs_indexing, int vs_indexing_expansion);

	// Main GS primitive draws.
	void Draw(const GSHWDrawConfig& config);
	void Draw(const GSHWDrawConfig& config, int offset, int count);

	std::unique_ptr<GSDownloadTexture> CreateDownloadTexture(u32 width, u32 height, GSTexture::Format format) override;

	void DoCopyRect(GSTexture* sTex, GSTexture* dTex, const GSVector4i& r, u32 destX, u32 destY) override;

	void PresentRect(GSTexture* sTex, const GSVector4& sRect, const GSVector4& dRect,
		PresentShader shader, Filter filter) override;
	void DoDrawMultiStretchRects(
		const MultiStretchRect* rects, u32 num_rects, GSTexture* dTex, ShaderConvertSelector shader) override;
	void DoMultiStretchRects(const MultiStretchRect* rects, u32 num_rects, GSTextureVK* dTex, ShaderConvertSelector shader);

	void BeginRenderPassForStretchRect(
		GSTextureVK* dTex, const GSVector4i& dtex_rc, const GSVector4i& dst_rc, bool allow_discard = true);
	void DoStretchRect(GSTextureVK* sTex, const GSVector4& sRect, GSTextureVK* dTex, const GSVector4& dRect,
		VkPipeline pipeline, Filter filter, bool allow_discard);
	void DrawStretchRect(const GSVector4& sRect, const GSVector4& dRect, const GSVector2i& ds);

	void BlitRect(GSTexture* sTex, const GSVector4i& sRect, u32 sLevel, GSTexture* dTex, const GSVector4i& dRect,
		u32 dLevel, Filter filter);

	void DoUpdateCLUTTexture(
		GSTexture* sTex, float sScale, u32 offsetX, u32 offsetY, GSTexture* dTex, u32 dOffset, u32 dSize) override;
	void DoConvertToIndexedTexture(GSTexture* sTex, float sScale, u32 offsetX, u32 offsetY, u32 SBW, u32 SPSM,
		GSTexture* dTex, u32 DBW, u32 DPSM) override;
	void DoFilteredDownsampleTexture(GSTexture* sTex, GSTexture* dTex, u32 downsample_factor, const GSVector2i& clamp_min, const GSVector4& dRect) override;

	void SetupDATE(GSTexture* rt, GSTexture* ds, SetDATM datm, const GSVector4i& bbox);
	/// Draws a GSHWDrawConfig::stencil_counter draw: the count into the stencil, then the resolve into the
	/// target. Returns false, having changed nothing, when it cannot (a temporary could not be made),
	/// and the caller draws the config on the colour-clip road it was built for.
	bool DrawStencilCounter(GSHWDrawConfig& config);
	VkPipeline GetStencilCounterResolvePipeline(u32 rgb_mask);
	/// The resolve pipeline's fixed state: everything but its layout, render pass and shaders.
	static void SetStencilCounterResolveState(Vulkan::GraphicsPipelineBuilder& gpb, u32 rgb_mask);
	/// Declares dynamic the state ApplyBaseState sets only when its value changes: viewport, scissor, blend constants
	/// and line width. Every pipeline the device binds takes all of them dynamic. A pipeline that holds one static
	/// overwrites it when bound, and the next draw that wants the value the device last set draws with the pipeline's.
	static void AddCachedDynamicState(Vulkan::GraphicsPipelineBuilder& gpb);
	/// The vertex buffer of GSVertex and its fields, at locations 0 to 6 (tfx.glsl and tfx_runs.glsl).
	static void AddVertexLayout(Vulkan::GraphicsPipelineBuilder& gpb);
	/// The depth test and depth write a draw's selector asks for.
	static void SetDepthTest(Vulkan::GraphicsPipelineBuilder& gpb, GSHWDrawConfig::DepthStencilSelector dss);
	/// What a pipeline drawn in a pass with a feedback loop declared states about it: the colour loop (`rt_loop`), a
	/// depth loop sampled in the pass (`depth_loop`), and rasterization order where the draw asks for it. Every pipeline
	/// bound in such a pass takes it, whether its draw reads the target or not.
	void AddFeedbackLoopState(Vulkan::GraphicsPipelineBuilder& gpb, bool rt_loop, bool depth_loop, bool raster_order) const;
	GSTextureVK* SetupPrimitiveTrackingDATE(GSHWDrawConfig& config);

	void IASetVertexBuffer(const void* vertex, size_t stride, size_t count, size_t align_multiplier = 1);
	void IASetIndexBuffer(const void* index, size_t count);
	void VSSetIndexBuffer(const void* index, size_t count);

	void PSSetROVs(GSTexture* rt, GSTexture* ds, bool write_rt, bool write_ds);
	void PSSetShaderResource(int i, GSTexture* sr, bool check_state, ResourceType type = ResourceType::SRV);
	void PSSetSampler(GSHWDrawConfig::SamplerSelector sel);

	void OMSetRenderTargets(GSTexture* rt, GSTexture* ds, const GSVector4i& scissor,
		FeedbackLoopFlag feedback_loop = FeedbackLoopFlag_None, const GSVector2i& viewport_size = {});

	void SetVSConstantBuffer(const GSHWDrawConfig::VSConstantBuffer& cb);
	void SetPSConstantBuffer(const GSHWDrawConfig::PSConstantBuffer& cb);
	void SetVSPushConstants(u32 base_vertex, u32 base_index = 0, bool force_update = false);
	bool BindDrawPipeline(const PipelineSelector& p);

	void DoRenderHW(GSHWDrawConfig& config) override;
	/// A draw of a known state (GSDrawRow.h), drawn now. A plain draw into the open pass's own targets, with nothing
	/// pending on them or on its textures, takes DoRenderHW's plain path with the entry's pipeline remembered; any other
	/// draw goes through RenderHW.
	void DoDrawRow(GSHWDrawConfig& config, GSRowDeviceCache& cache) override;
	// The row emitter's backend (GSRunEmitterVK.h).
	bool RowsJoin(GSHWDrawConfig& config, GSRowDeviceCache& cache) override;
	void RowsRecordOpen() override;
	bool RowsHoldTwin(GSHWDrawConfig& config, GSRowDeviceCache& cache) override;
	bool RowsMayGoAhead(const GSHWDrawConfig& config) override;
	void RowsEmit() override;
	void RowsDrop() override;
	bool RowsOpen() const override;
	void RowsOtherDraw() override;
	/// Whether the run program can draw this plain row, and its classification.
	bool RowFitsRunProgram(const GSHWDrawConfig& config, GSRunsPolicy::Draw& d);
	/// RowIsPlain, asked once a row while the pass and the command buffer stay the same.
	bool RowIsPlainOnce(const GSHWDrawConfig& config, GSTextureVK*& draw_rt, GSTextureVK*& draw_ds, bool& keep_rt, bool& keep_ds);
	struct PlainMemo
	{
		u64 row = ~0ull, fence = 0, pass = 0;
		const GSHWDrawConfig* config = nullptr;
		GSTextureVK* rt = nullptr;
		GSTextureVK* ds = nullptr;
		bool plain = false, keep_rt = false, keep_ds = false;
	};
	PlainMemo m_plain_memo;
	/// What the held twins recorded so far in this batch have bound (GSRunEmitterVK::RecordAll resets it).
	GSRawBindCache m_raw_binds;
	/// The last held twin's constants and texture set, which the next one in the same command buffer may share.
	struct HeldShare
	{
		u64 fence = ~0ull;
		GSHWDrawConfig::VSConstantBuffer vs;
		GSHWDrawConfig::PSConstantBuffer ps;
		u32 ubo[2] = {};
		VkDescriptorSet set1 = VK_NULL_HANDLE;
		const GSTexture* tex = nullptr;
		const GSTexture* pal = nullptr;
		VkSampler sampler = VK_NULL_HANDLE;
	};
	HeldShare m_held_share;
	/// A plain row's pipeline selector and pipeline (from the entry's cache when its selector matches).
	VkPipeline RowPipeline(GSHWDrawConfig& config, GSRowDeviceCache& cache, PipelineSelector& pipe, bool keep_rt, bool keep_ds);
	/// The sampler a textured row samples with (the last one looked up is kept).
	VkSampler RowSampler(const GSHWDrawConfig& config);
	/// A plain row drawn, or taken by the emitter: a draw waiting for the next submit, for the in-pass kick, and one that
	/// ends the shared DATE stencil copy where it writes alpha.
	__fi void NoteRowDrawn(const GSHWDrawConfig& config)
	{
		m_draws_since_submit++;
		m_frame_draws++;
		if (m_date_copy.valid && config.colormask.wa)
			m_date_copy.valid = false;
	}
	/// Writes a plain twin as a held classic draw: vertices, indices and constants into the rings now, the pipeline and
	/// textures into its record. False: not held (and nothing of it is kept).
	bool WriteHeldClassic(GSHWDrawConfig& config, GSRowDeviceCache& cache, GSTextureVK* draw_rt, GSTextureVK* draw_ds,
		bool keep_rt, bool keep_ds);
	/// Records a held classic draw with raw calls.
	void RecordHeldClassic(const GSRunEmitterVK::HeldClassic& h);
	/// After draws recorded with raw calls: the classic path binds all of its state again for its next draw. The
	/// pipeline it chose (m_current_pipeline) is left alone: a recording from inside ApplyTFXState comes after
	/// SetPipeline chose it, and the dirty flag makes the apply bind it again.
	void DirtyAfterRawDraws();
	/// Adds the writes of every TFX texture slot named in `flags` to `dsub`, for set `ds` (VK_NULL_HANDLE when pushed).
	void AddTFXTextureWrites(Vulkan::DescriptorSetUpdateBuilder& dsub, VkDescriptorSet ds,
		const std::array<GSTextureVK*, NUM_TFX_TEXTURES>& textures, VkSampler sampler, u32 flags) const;
	/// What DrawRow keeps in an entry's GSRowDeviceCache: the selector its pipeline was looked up for.
	struct RowCache
	{
		PipelineSelector sel;
		VkPipeline pipeline;
		u32 gen; ///< s_row_cache_gen when filled; pipelines of an older generation were destroyed
		u32 pad;
	};
	static_assert(sizeof(RowCache) <= sizeof(GSRowDeviceCache));
	/// Whether DrawRow's plain path holds for this draw, and the targets it then draws into.
	bool RowIsPlain(const GSHWDrawConfig& config, GSTextureVK*& draw_rt, GSTextureVK*& draw_ds, bool& keep_rt, bool& keep_ds);
	/// Whether DoRenderHW's in-pass kick is due for a draw now (it depends on the GPU's progress).
	bool RowKickDue();
	void UpdateHWPipelineSelector(GSHWDrawConfig& config, PipelineSelector& pipe);
	void UploadHWDrawVerticesAndIndices(GSHWDrawConfig& config);
	VkImageMemoryBarrier GetColorBufferFeedbackBarrier(GSTextureVK* rt) const;
	VkImageMemoryBarrier GetDepthStencilBufferFeedbackBarrier(GSTextureVK* ds) const;
	VkDependencyFlags GetFeedbackBarrierDependencyFlags() const;
	void SendHWDraw(const GSHWDrawConfig& config, GSTextureVK* draw_rt, GSTextureVK* draw_ds,
		bool one_barrier, bool full_barrier);

	/// The per-draw half of the dynamic feedback-loop spelling. Declares this draw's loop (or its
	/// absence) with vkCmdSetAttachmentFeedbackLoopEnableEXT. A no-op
	/// unless m_declare_loop_per_draw. Must be called for every draw, AFTER the pipeline bind and
	/// before the draw: the value of the draw before stays set otherwise. See
	/// GSDynamicFeedbackLoopPolicy.h.
	void DeclareDrawFeedbackLoop(const GSHWDrawConfig& config, const PipelineSelector& pipe);
	/// Writes `aspects` as the bound pipeline's feedback loop (the per-draw spelling only), after its bind.
	void DeclareFeedbackLoop(VkImageAspectFlags aspects);

	//////////////////////////////////////////////////////////////////////////
	// Vulkan State
	//////////////////////////////////////////////////////////////////////////

public:
	VkFormat LookupNativeFormat(GSTexture::Format format) const;

	/// Ends any render pass, executes the command buffer, and invalidates cached state.
	void ExecuteCommandBuffer(bool wait_for_completion);
	void ExecuteCommandBuffer(bool wait_for_completion, const char* reason, ...);
	/// Executes the command buffer and begins the open render pass again on the same targets. reason: logged, unless
	/// nullptr.
	void ExecuteCommandBufferAndRestartRenderPass(bool wait_for_completion, const char* reason);
	void ExecuteCommandBufferAndRestartPresent(bool wait_for_completion, const char* reason, ...);
	void ExecuteCommandBufferForReadback();

	/// Set dirty flags on everything to force re-bind at next draw time.
	void InvalidateCachedState();

	/// Binds all dirty state to the command buffer.
	bool ApplyUtilityState(bool already_execed = false);
	bool ApplyTFXState(bool already_execed = false);

	void SetIndexBuffer(VkBuffer buffer);
	void SetBlendConstants(u8 color);
	void SetLineWidth(float width);

	void SetUtilityTexture(GSTexture* tex, VkSampler sampler);
	void SetUtilityPushConstants(const void* data, u32 size);
	void UnbindTexture(GSTextureVK* tex);

	// Ends a render pass if we're currently in one.
	// When Bind() is next called, the pass will be restarted.
	// Calling this function is allowed even if a pass has not begun.
	bool InRenderPass();
	/// The frame's tile load-and-store bill, one pass at a time (GSPerfMon::RenderPassAreaPixels).
	void CountRenderPassArea(const GSVector4i& rect);
	void BeginRenderPass(VkRenderPass rp, const GSVector4i& rect);
	void BeginClearRenderPass(VkRenderPass rp, const GSVector4i& rect, const VkClearValue* cv, u32 cv_count);
	void BeginClearRenderPass(VkRenderPass rp, const GSVector4i& rect, u32 clear_color);
	void BeginClearRenderPass(VkRenderPass rp, const GSVector4i& rect, float depth, u8 stencil);
	void EndRenderPass();

	void SetViewport(const VkViewport& viewport);
	void SetScissor(const GSVector4i& scissor);
	void SetPipeline(VkPipeline pipeline);

private:
	enum DIRTY_FLAG : u32
	{
		DIRTY_FLAG_TFX_TEXTURE_0 = (1 << 0), // 0, 1, 2, 3, 4, 5, 6
		DIRTY_FLAG_TFX_UBO = (1 << 7),
		DIRTY_FLAG_UTILITY_TEXTURE = (1 << 8),
		DIRTY_FLAG_BLEND_CONSTANTS = (1 << 9),
		DIRTY_FLAG_LINE_WIDTH = (1 << 10),
		DIRTY_FLAG_INDEX_BUFFER = (1 << 11),
		DIRTY_FLAG_VIEWPORT = (1 << 12),
		DIRTY_FLAG_SCISSOR = (1 << 13),
		DIRTY_FLAG_PIPELINE = (1 << 14),
		DIRTY_FLAG_VS_CONSTANT_BUFFER = (1 << 15),
		DIRTY_FLAG_PS_CONSTANT_BUFFER = (1 << 16),
		DIRTY_FLAG_VS_PUSH_CONSTANTS = (1 << 17),

		DIRTY_FLAG_TFX_TEXTURE_TEX = (DIRTY_FLAG_TFX_TEXTURE_0 << 0),
		DIRTY_FLAG_TFX_TEXTURE_PALETTE = (DIRTY_FLAG_TFX_TEXTURE_0 << 1),
		DIRTY_FLAG_TFX_TEXTURE_RT = (DIRTY_FLAG_TFX_TEXTURE_0 << 2),
		DIRTY_FLAG_TFX_TEXTURE_PRIMID = (DIRTY_FLAG_TFX_TEXTURE_0 << 3),
		DIRTY_FLAG_TFX_TEXTURE_DEPTH = (DIRTY_FLAG_TFX_TEXTURE_0 << 4),
		DIRTY_FLAG_TFX_TEXTURE_RT_ROV = (DIRTY_FLAG_TFX_TEXTURE_0 << 5),
		DIRTY_FLAG_TFX_TEXTURE_DEPTH_ROV = (DIRTY_FLAG_TFX_TEXTURE_0 << 6),

		DIRTY_FLAG_TFX_TEXTURES = DIRTY_FLAG_TFX_TEXTURE_TEX | DIRTY_FLAG_TFX_TEXTURE_PALETTE |
		                          DIRTY_FLAG_TFX_TEXTURE_RT | DIRTY_FLAG_TFX_TEXTURE_PRIMID |
		                          DIRTY_FLAG_TFX_TEXTURE_DEPTH | DIRTY_FLAG_TFX_TEXTURE_RT_ROV |
		                          DIRTY_FLAG_TFX_TEXTURE_DEPTH_ROV,

		DIRTY_BASE_STATE = DIRTY_FLAG_INDEX_BUFFER | DIRTY_FLAG_PIPELINE | DIRTY_FLAG_VIEWPORT | DIRTY_FLAG_SCISSOR |
		                   DIRTY_FLAG_BLEND_CONSTANTS | DIRTY_FLAG_LINE_WIDTH,
		DIRTY_TFX_STATE = DIRTY_BASE_STATE | DIRTY_FLAG_TFX_TEXTURES,
		DIRTY_UTILITY_STATE = DIRTY_BASE_STATE | DIRTY_FLAG_UTILITY_TEXTURE,
		DIRTY_CONSTANT_BUFFER_STATE = DIRTY_FLAG_VS_CONSTANT_BUFFER | DIRTY_FLAG_PS_CONSTANT_BUFFER | DIRTY_FLAG_VS_PUSH_CONSTANTS,
		ALL_DIRTY_STATE = DIRTY_BASE_STATE | DIRTY_TFX_STATE | DIRTY_UTILITY_STATE | DIRTY_CONSTANT_BUFFER_STATE,
	};

	enum class PipelineLayout
	{
		Undefined,
		TFX,
		Utility
	};

	void InitializeState();
	bool CreatePersistentDescriptorSets();
	VkDescriptorSet CreateTFXUBODescriptorSet();

	void SetInitialState(VkCommandBuffer cmdbuf);
	void ApplyBaseState(u32 flags, VkCommandBuffer cmdbuf);

	// Which bindings/state has to be updated before the next draw.
	u32 m_dirty_flags = 0;
	FeedbackLoopFlag m_current_framebuffer_feedback_loop = FeedbackLoopFlag_None;
	bool m_warned_slow_spin = false;

	VkBuffer m_index_buffer = VK_NULL_HANDLE;

	// malisx2's own entry point (Bifrost v7, Mali-G52/G76, since malisx2 0.3.2): the index range of the
	// next indexed draw. Without it, v7 reads every indexed draw's indices back on the CPU, from the
	// write-combined stream buffer, for its vertex range. Null on every other driver and architecture.
	using PFN_vkCmdSetIndexRangeMALISX2 = void(VKAPI_PTR*)(
		VkCommandBuffer commandBuffer, uint32_t firstIndex, uint32_t indexCount, uint32_t minIndex, uint32_t maxIndex);
	PFN_vkCmdSetIndexRangeMALISX2 m_cmd_set_index_range = nullptr;

	// The run entry of armsx2-turnip and malisx2 (v9 and later): a run of TFX draws recorded in one call, defined
	// as the ordinary binds and the indexed draw for each group in order. The layouts must match the drivers'
	// (Turnip: tu_run, tu_run_group, tu_run_state, tu_run_texture; malisx2: mali_draw_run and its parts). Null on
	// every other driver. Draws wait in m_run_groups from ApplyTFXState to the next use of the command buffer
	// (GetCurrentCommandBuffer), and go to the driver in one call there.
	struct DrawRunState
	{
		VkPipeline pipeline;
		u32 tex_mask;
		u32 reserved;
	};
	struct DrawRunTexture
	{
		VkImageView view;
		VkSampler sampler;
	};
	struct DrawRunGroup
	{
		u32 state;
		u32 tex_first;
		u32 first_index;
		u32 index_count;
		s32 vertex_offset;
		u32 dyn_offset[2];
		float blend_constant;
		VkRect2D scissor;
	};
	struct DrawRun
	{
		u32 size;
		u32 abi;
		u32 group_count;
		u32 reserved;
		VkPipelineLayout layout;
		VkDescriptorSet set0;
		const DrawRunState* states;
		const DrawRunGroup* groups;
		const DrawRunTexture* textures;
	};
	static constexpr u32 DRAW_RUN_ABI = 1;
	static constexpr u32 DRAW_RUN_MAX_GROUPS = 1024;
	// A run of fewer groups takes the ordinary calls: the entry's call, its catch-up of the state set since the last
	// draw and the state it marks for sending again when it returns cost more than one or two groups save (measured
	// on the Adreno 613).
	static constexpr u32 DRAW_RUN_MIN_GROUPS = 3;
	using PFN_vkCmdDrawRunARMSX2 = void(VKAPI_PTR*)(VkCommandBuffer commandBuffer, const DrawRun* run);
	PFN_vkCmdDrawRunARMSX2 m_cmd_draw_run = nullptr;

	VkDescriptorSet m_run_set0 = VK_NULL_HANDLE; ///< the constants set of the waiting groups
	std::vector<DrawRunState> m_run_states;
	std::vector<DrawRunGroup> m_run_groups;
	std::vector<DrawRunTexture> m_run_textures;
	std::vector<GSTextureVK*> m_run_texture_objs; ///< parallel to m_run_textures
	std::vector<u32> m_run_group_flags; ///< per group, the ordinary state it owes; ~0u for one the ordinary calls cannot take
	// The next ApplyTFXState's draw may join the run, and the set-1 bindings its pipeline's shaders read. Both
	// follow from the pipeline selector; set by NoteRunPipeline, consumed by ApplyTFXState.
	bool m_run_want = false;
	u32 m_run_want_mask = 0;
	// ApplyTFXState took the state of a draw for the run; DrawIndexedPrimitive completes the group. The flags
	// are what that state owes the ordinary calls if the group is given up before its draw.
	bool m_run_group_open = false;
	u32 m_run_open_mask = 0;
	u32 m_run_open_flags = 0;

	/// Whether a draw of this pipeline can be a group of the driver's run, and the set-1 bindings its shaders read.
	bool RunGroupFits(const PipelineSelector& p, u32& mask) const;
	void NoteRunPipeline(const PipelineSelector& p);
	/// Appends one group to the waiting run, drawn from the bound index and vertex buffers. `textures` is indexed by
	/// binding; only the bindings in `mask` are read. A group with another constants set starts a run of its own.
	void AppendRunGroup(VkPipeline pipeline, u32 mask, GSTextureVK* const* textures, VkSampler sampler,
		VkDescriptorSet set0, const u32* dyn_offsets, u32 first_index, u32 index_count, s32 vertex_offset,
		u8 blend_constant, const GSVector4i& scissor, u32 ordinary_flags);
	void EmitRunGroupOrdinary(u32 i, VkCommandBuffer cmdbuf, GSShortRunTextures& textures_owed);
	void FlushRun();
	void EmitTFXState(u32 flags, VkCommandBuffer cmdbuf);

	// The smallest and largest index in m_index, when m_index_range_valid: the same range malisx2's
	// read-back finds, taken from the indices while they are still in cached memory.
	u16 m_index_min = 0;
	u16 m_index_max = 0;
	bool m_index_range_valid = false;

	GSTextureVK* m_current_render_target = nullptr;
	GSTextureVK* m_current_depth_target = nullptr;
	VkFramebuffer m_current_framebuffer = VK_NULL_HANDLE;
	VkRenderPass m_current_render_pass = VK_NULL_HANDLE;
	GSVector4i m_current_render_pass_area = GSVector4i::zero();

	// TFX passes are opened over their draws instead of the whole target where the driver pays for render-pass area.
	bool m_narrow_render_area = false;
	u32 m_render_area_growths = 0;
	VkExtent2D m_render_area_granularity = {};
	/// The area a pass opened over a draw takes: drawarea with a margin, inside the target.
	static GSVector4i NarrowRenderArea(const GSVector4i& drawarea, const GSVector2i& size);
	GSVector4i AlignRenderArea(VkRenderPass rp, const GSVector4i& area, const GSVector2i& size);
	bool IsDevicePanVKBifrost() const;
	/// Whether the device's name is name, alone or followed by a space.
	bool IsDeviceNamed(const char* name) const;

	// Mid-frame submission for readback-prone frames: when a game synchronously reads
	// GS memory back (local->host TRXDIR), the readback fence-waits on everything
	// recorded before it. Submitting accumulated work at render-pass boundaries lets
	// the GPU execute concurrently with GS-thread recording, so that wait finds the
	// work already complete (OutRun 2006 SD865: 3 sun-occlusion readbacks/frame cost
	// ~8ms/frame stalled without this).
	//
	// Two independent quantities, counted in different units on purpose:
	//   - the cadence, in render passes since the last submit, is how often we offer to
	//     kick. Uniform across a frame, so no part of a frame is favoured.
	//   - the arming window, in FRAMES since the last readback, is whether we bother at
	//     all. Its only job is "a game that never reads back sees zero change", so it has
	//     to decay in the unit the caller thinks in. It used to count render passes, which
	//     made one fixed budget mean wildly different things per title: 128 passes is
	//     ~3 frames of OutRun 2006 but only ~3/4 of a Rogue Galaxy frame, so RG had the
	//     kick switch itself off partway through every frame at nobody's request.
	// ~0u = no readback seen yet, window shut.
	u32 m_render_passes_since_submit = 0;

	/// Render passes ended so far; a stencil copy belongs to the pass it was built in.
	u64 m_render_pass_serial = 0;

	/// The row emitter's Vulkan backend (GSRunEmitterVK.h), with the run program where the device has its features.
	std::unique_ptr<GSRunEmitterVK> m_emitter;
	u64 m_row_sampler_key = ~0ull;
	VkSampler m_row_sampler = VK_NULL_HANDLE;
	/// A run program's source: the shared header with the non-uniform indexing extension, the stage, then defines.
	std::string RunsShaderSource(bool vertex, const std::string& defines, const std::string& source) const;

	/// GSAlphaBitLogicOp: the destination-alpha stencil copy that DATE draws with
	/// GSHWDrawConfig::date_copy share, while it stays true. Valid only inside the pass it was
	/// built in, for these targets and this DATM.
	struct DateCopy
	{
		bool valid = false;
		const GSTexture* rt = nullptr;
		const GSTexture* ds = nullptr;
		SetDATM datm = SetDATM::DATM0;
		u64 pass_serial = 0;
	};
	DateCopy m_date_copy;
	/// The copy of a render target kept for a run of draws on the copy road (GSRunSnapshot.h).
	/// Live only inside the pass `pass_serial` names.
	struct RunSnapshot
	{
		GSTextureVK* tex = nullptr;
		const GSTextureVK* rt = nullptr;
		GSVector4i area = GSVector4i::zero();
		u64 pass_serial = 0;
		/// Alpha bits of the target written since the copy.
		u8 stale = 0;
	};
	RunSnapshot m_run_snapshot;
	void DropRunSnapshot();
	/// The next DeclareDrawFeedbackLoop declares the colour loop although the draw does not read (see
	/// the shared DATE copy's setup in DoRenderHW).
	bool m_declare_rt_loop_without_read = false;
	bool DateCopyLive(const GSHWDrawConfig& config);
	u32 m_readback_frame = ~0u;
	/// The frames after a readback in which a draw may kick (see DoRenderHW).
	static constexpr u32 READBACK_WINDOW_FRAMES = 3;
	__fi bool NearReadback() const
	{
		return m_readback_frame != ~0u && (m_frame - m_readback_frame) <= READBACK_WINDOW_FRAMES;
	}
	// The kick's spacing, in unsubmitted render passes (see DoRenderHW).
	static constexpr u32 READBACK_KICK_PASSES = 8;
	// Draws recorded since the last submit, and the count at which the in-pass kick next ends the pass to submit them
	// (see DoRenderHW): the spacing, set at each submit, or later once the fence gate has refused a kick.
	u32 m_draws_since_submit = 0;
	u32 m_next_in_pass_kick_offer = READBACK_KICK_DRAWS;
	// The in-pass kick's spacing (ReadbackKickSpacing), set at each present that follows draws, and what it is priced
	// from: this frame's draws and their moving average over frames that drew, the moving average of one kick's time on
	// the GS thread, and moving sums over readbacks of the wait owed to unfinished draws and of those draws, in 1/256
	// draws (NoteReadbackWait).
	u32 m_readback_kick_draws = READBACK_KICK_DRAWS;
	u32 m_frame_draws = 0;
	u32 m_frame_draws_avg = 0;
	u64 m_kick_ns = 0;
	u64 m_readback_wait_ns = 0;
	u64 m_readback_wait_draws = 0;

public:
	/// Draws in submitted command buffers the GPU has not finished, up to the one fence_counter names.
	u32 DrawsUnfinished(u64 fence_counter);
	/// A readback's blocking time on the GS thread (submit and fence wait, GetCPUTicks units), with the draws that were
	/// unfinished when it began: recorded and unsubmitted, or submitted and still on the GPU.
	void NoteReadbackWait(u32 unfinished_draws, u64 ticks);

	static constexpr u32 READBACK_KICK_DRAWS = 64;
	/// No in-pass kick: the spacing that a frame's draws never reach.
	static constexpr u32 READBACK_KICK_NONE = ~0u;
	/// The readback kick's in-pass spacing (see DoRenderHW) for a frame of frame_draws draws, from one kick's time on the
	/// GS thread (kick_ns, 0 before the first kick) and the readback wait owed to unfinished draws (wait_ns) per draw
	/// (wait_draws_256, in 1/256 draws). Kicking every N draws costs the frame (D / N) * k and leaves the read about N * w
	/// to wait for, a sum that is least at N = sqrt(D * k / w). Before a kick has been timed, an eighth of the frame. No
	/// in-pass kick (READBACK_KICK_NONE) where no readback wait is owed to draws or the best spacing is the whole frame;
	/// otherwise no closer than READBACK_KICK_DRAWS.
	static u32 ReadbackKickSpacing(u32 frame_draws, u64 kick_ns, u64 wait_ns, u64 wait_draws_256);

private:

	GSVector4i m_scissor = GSVector4i::zero();
	VkViewport m_viewport = {0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 1.0f};
	float m_current_line_width = 1.0f;
	u8 m_blend_constant_color = 0;

	std::array<GSTextureVK*, NUM_TFX_TEXTURES> m_tfx_textures{};
	VkSampler m_tfx_sampler = VK_NULL_HANDLE;
	u32 m_tfx_sampler_sel = 0;
	VkDescriptorSet m_tfx_ubo_descriptor_set = VK_NULL_HANDLE;
	VkDescriptorSet m_tfx_texture_descriptor_set = VK_NULL_HANDLE;
	std::array<u32, NUM_TFX_DYNAMIC_OFFSETS> m_tfx_dynamic_offsets{};

	const GSTextureVK* m_utility_texture = nullptr;
	VkSampler m_utility_sampler = VK_NULL_HANDLE;

	PipelineLayout m_current_pipeline_layout = PipelineLayout::Undefined;
	VkPipeline m_current_pipeline = VK_NULL_HANDLE;

	std::unique_ptr<GSTextureVK> m_null_texture;
	VkFramebuffer m_null_framebuffer;

	// current pipeline selector - we save this in the struct to avoid re-zeroing it every draw
	PipelineSelector m_pipeline_selector = {};

#ifdef __ANDROID__
	// Remote play (GSRemotePlay.h). GS thread only, apart from what the ring publishes.
public:
	void RemotePlayVSync(GSTexture* src, const GSVector4& src_uv, const GSVector4& area) override;

private:
	/// A slot's shared buffer, imported as an image the GPU copies the frame into.
	struct RemotePlayHardware
	{
		AHardwareBuffer* buffer = nullptr;
		VkImage image = VK_NULL_HANDLE;
		VkDeviceMemory memory = VK_NULL_HANDLE;
		u32 width = 0;
		u32 height = 0;
	};

	/// A slot's readback buffer, with its own memory so it can be made visible to the CPU alone.
	struct RemotePlayReadback
	{
		VkBuffer buffer = VK_NULL_HANDLE;
		VmaAllocation allocation = VK_NULL_HANDLE;
		VkDeviceMemory memory = VK_NULL_HANDLE;
		const u8* data = nullptr;
		u32 size = 0;
		bool coherent = true;
	};

	bool RemotePlayCreateHardware(RemotePlayHardware& hardware, u32 width, u32 height);
	/// Destroyed now when the GPU is idle, otherwise once the frames that used it are done.
	void RemotePlayDiscard(RemotePlayHardware& hardware, bool device_idle);
	bool RemotePlayCreateReadback(RemotePlayReadback& readback, u32 size);
	void RemotePlayDiscard(RemotePlayReadback& readback, bool device_idle);
	void RemotePlayRelease(bool device_idle);
	static void RemotePlayPrepareRead(void* context, u32 index);

	GSRemotePlay::Ring m_rp_ring;
	std::array<RemotePlayHardware, 4> m_rp_hardware{};
	std::array<RemotePlayReadback, 4> m_rp_readback{};

	/// The stream's frame, drawn from the game's at the stream's size; each slot gets a copy.
	std::unique_ptr<GSTextureVK> m_rp_frame;

	/// One u32 per slot, which the GPU sets to the slot's sequence number once its frame is in.
	VkBuffer m_rp_marker_buffer = VK_NULL_HANDLE;
	VmaAllocation m_rp_marker_allocation = VK_NULL_HANDLE;

	u32 m_rp_seq = 0;
	bool m_rp_published = false;
	bool m_rp_hardware_failed = false;
#endif
};
