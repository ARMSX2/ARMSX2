// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// A Vulkan driver that draws nothing, for tests of GSDeviceVK. It replaces every entry point the device loads,
// answers the capability queries from a FakeVulkan::Gpu, refuses a vkCreateDevice that asks for a feature the Gpu
// does not have, as the specification requires, and keeps what each draw was recorded with. Memory is host memory
// and every submission is finished at once, unless a test has the GPU fall behind. A device opened on a window presents
// to a swap chain. The Vulkan loader library has to be there, because VKLoader opens it, but no driver behind it is
// called.

#pragma once

#include "GS/GS.h"
#include "GS/Renderers/Vulkan/GSDeviceVK.h"
#include "StubHostTasks.h"

#include "common/Error.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdlib>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <vector>

namespace FakeVulkan
{
	struct Gpu
	{
		std::string name;
		u32 vendor_id = 0;
		VkDriverId driver_id = VkDriverId(0);
		std::string driver_info;
		std::set<std::string> extensions;
		/// Members of the extension feature structs, by name, that the driver answers VK_TRUE to.
		std::set<std::string> features;
		/// Feature structs the driver does not know and leaves as the caller filled them.
		std::set<VkStructureType> unknown_structs;
		/// Functions of listed extensions the driver does not have.
		std::set<std::string> missing_functions;
		/// It has vkCmdDrawRunARMSX2, the run entry of our own drivers.
		bool run_entry = false;
		/// It times the GPU: each timestamp is a microsecond after the one before it.
		bool timestamps = false;
		/// The fewest images a swap chain of its window can have.
		u32 min_images = 2;
	};

	struct CommandBuffer
	{
		std::optional<VkViewport> viewport;
		std::optional<VkRect2D> scissor;
		/// What binding 0 holds: pushed, or in the set bound last.
		VkDescriptorImageInfo texture = {};
		VkDescriptorSet set = VK_NULL_HANDLE;
		VkPipeline pipeline = VK_NULL_HANDLE;
		/// The aspects vkCmdSetAttachmentFeedbackLoopEnableEXT set last. Binding a pipeline without that dynamic state
		/// leaves them, as our Turnip does on the Adreno 6xx.
		VkImageAspectFlags loop = 0;
		bool loop_changed = false; ///< since the last draw
		bool loop_set = false; ///< since the last pipeline was bound
		/// A draw in this render pass found a loop that had changed, which is when Turnip stops tiling the pass.
		bool untiled = false;
		bool in_pass = false;
		u32 indexed_draws = 0;
	};

	struct Draw
	{
		u32 vertices;
		CommandBuffer state;
	};

	/// A draw with an index buffer: a call of its own, or one group of a call of the run entry.
	struct IndexedDraw
	{
		u32 first_index;
		u32 indices;
		u32 run; ///< which call of the run entry it came in, from 1; 0 for a call of its own
		CommandBuffer state;
	};

	/// What vkCmdDrawRunARMSX2 takes, as the drivers declare it.
	struct Run
	{
		struct State
		{
			VkPipeline pipeline;
			u32 tex_mask;
			u32 reserved;
		};
		struct Group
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
		struct Texture
		{
			VkImageView view;
			VkSampler sampler;
		};
		u32 size;
		u32 abi;
		u32 group_count;
		u32 reserved;
		VkPipelineLayout layout;
		VkDescriptorSet set0;
		const State* states;
		const Group* groups;
		const Texture* textures;
	};

	/// One vkQueuePresentKHR.
	struct Present
	{
		u32 image;
		std::optional<VkPresentTimeGOOGLE> time;
	};

	struct State
	{
		Gpu gpu;
		/// What the one vkCreateDevice asked for.
		std::set<std::string> enabled_extensions;
		std::set<std::string> enabled_features;
		VkResult create_device_result = VK_NOT_READY;

		/// Descriptor set layouts with this many bindings get no set, and how often one was asked for.
		std::optional<u32> refused_layout_bindings;
		u32 refusals = 0;

		std::unordered_map<VkCommandBuffer, CommandBuffer> command_buffers;
		std::vector<Draw> draws;
		std::vector<IndexedDraw> indexed_draws;
		u32 runs = 0; ///< calls of the run entry
		/// The pipelines that have the feedback loop as dynamic state, how often it was set, and the draws it was set for
		/// with another pipeline bound, which the specification forbids.
		std::set<VkPipeline> loop_pipelines;
		u32 loop_sets = 0;
		u32 loop_sets_forbidden = 0;
		u32 submits = 0;
		u32 indexed_draws_submitted = 0; ///< those with a call of their own, in the command buffers submitted
		/// The command buffers submitted since they or their pool were reset, and how often one of them was begun again.
		std::set<VkCommandBuffer> submitted_buffers;
		std::unordered_map<VkCommandBuffer, VkCommandPool> command_pools;
		u32 begun_after_submit = 0;
		u32 copies_in_pass = 0; ///< vkCmdCopyBufferToImage inside a render pass, which the specification forbids
		u32 copies = 0; ///< and all of them
		std::map<VkCommandBuffer, u32> vertex_binds; ///< calls of vkCmdBindVertexBuffers

		/// While this is off, a submission is unfinished until something waits for it or for a later one.
		bool gpu_finishes = true;
		std::vector<VkFence> unfinished; ///< the fences of those submissions, oldest first
		std::set<VkFence> unsignalled; ///< fences nothing signals before the next submission or acquire that gets them
		u32 timeouts = 0; ///< waits for such a fence
		std::function<void()> on_submit; ///< called at each submission
		/// What the next call of each answers, once.
		VkResult next_begin = VK_SUCCESS;
		VkResult next_end = VK_SUCCESS;
		VkResult next_submit = VK_SUCCESS;

		/// Semaphores that were signalled and not waited for, and how often one of them was signalled again.
		std::set<VkSemaphore> signalled;
		u32 signalled_twice = 0;

		/// The descriptor sets each command buffer binds, and those of the last submission with each fence. A set may
		/// not be written while a submission that binds it is unfinished.
		std::unordered_map<VkCommandBuffer, std::set<VkDescriptorSet>> bound_sets;
		std::unordered_map<VkFence, std::set<VkDescriptorSet>> submitted_sets;
		u32 writes_in_use = 0;

		/// How many sets each descriptor pool can still give, of how many. No set is given beyond that.
		std::unordered_map<VkDescriptorPool, std::pair<u32, u32>> pools;
		u32 pools_made = 0;
		/// The pool each set is from, until the pool is reset, and how often a set was bound after that.
		std::unordered_map<VkDescriptorSet, VkDescriptorPool> set_pools;
		u32 freed_sets_bound = 0;

		/// The window's surface and its swap chain.
		VkSurfaceTransformFlagBitsKHR surface_transform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
		std::vector<VkImage> swap_chain_images;
		u32 swap_chains = 0; ///< how many were made
		VkPresentModeKHR present_mode = VK_PRESENT_MODE_MAX_ENUM_KHR; ///< of the one made last
		u32 acquires = 0;
		std::set<u32> held_images; ///< acquired and not presented
		std::optional<u32> free_images; ///< how many more the window gives to acquires with a fence, when it has few
		/// The next image that is acquired with a fence stays busy: nothing signals that fence.
		bool late_image = false;
		std::set<VkFence> late_fences;
		u32 late_fences_reused = 0; ///< acquires that got a fence an earlier one may still signal
		std::vector<Present> presents;
		VkResult present_result = VK_SUCCESS; ///< what every present answers
		std::function<void()> on_present; ///< called at each present

		/// The screen's refresh period, and how often it was asked for.
		u64 refresh_ns = 16'666'667;
		u32 refresh_reads = 0;

		/// The timestamp of each query written since its last reset, and 0 for one that is reset and not written.
		std::map<std::pair<VkQueryPool, u32>, u64> queries;
		u64 last_timestamp = 0;
		u32 command_query_resets = 0; ///< calls of vkCmdResetQueryPool
		u32 host_query_resets = 0; ///< calls of vkResetQueryPoolEXT
		u32 unreset_timestamps = 0; ///< timestamps written into a query that was not reset for them

		std::unordered_map<VkSampler, VkSamplerCreateInfo> samplers;
		std::unordered_map<VkBuffer, VkDeviceSize> buffers;
		std::unordered_map<VkDescriptorSetLayout, u32> layout_bindings;
		std::unordered_map<VkDescriptorSet, VkDescriptorImageInfo> set_textures;
		uintptr_t last_handle = 0x1000;
	};
	inline State state;

	template <typename T>
	T NewHandle()
	{
		return reinterpret_cast<T>(state.last_handle += 0x10);
	}

	/// Calls fn(name, member) for each feature the renderer uses in the chain's structs.
	template <typename Fn>
	void VisitFeatures(void* chain, const Fn& fn)
	{
#define FEATURE(member) fn(#member, s->member)
#define STRUCT(type, id, ...) \
	case id: \
	{ \
		type* const s = reinterpret_cast<type*>(base); \
		__VA_ARGS__; \
		break; \
	}
		for (VkBaseOutStructure* base = static_cast<VkBaseOutStructure*>(chain); base; base = base->pNext)
		{
			if (state.gpu.unknown_structs.contains(base->sType))
				continue;
			switch (base->sType)
			{
				STRUCT(VkPhysicalDeviceProvokingVertexFeaturesEXT,
					VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROVOKING_VERTEX_FEATURES_EXT, FEATURE(provokingVertexLast))
				STRUCT(VkPhysicalDeviceLineRasterizationFeaturesEXT,
					VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_LINE_RASTERIZATION_FEATURES_EXT, FEATURE(bresenhamLines))
				STRUCT(VkPhysicalDeviceRasterizationOrderAttachmentAccessFeaturesEXT,
					VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RASTERIZATION_ORDER_ATTACHMENT_ACCESS_FEATURES_EXT,
					FEATURE(rasterizationOrderColorAttachmentAccess), FEATURE(rasterizationOrderDepthAttachmentAccess))
				STRUCT(VkPhysicalDeviceAttachmentFeedbackLoopLayoutFeaturesEXT,
					VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ATTACHMENT_FEEDBACK_LOOP_LAYOUT_FEATURES_EXT,
					FEATURE(attachmentFeedbackLoopLayout))
				STRUCT(VkPhysicalDeviceAttachmentFeedbackLoopDynamicStateFeaturesEXT,
					VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ATTACHMENT_FEEDBACK_LOOP_DYNAMIC_STATE_FEATURES_EXT,
					FEATURE(attachmentFeedbackLoopDynamicState))
				STRUCT(VkPhysicalDeviceSwapchainMaintenance1FeaturesKHR,
					VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SWAPCHAIN_MAINTENANCE_1_FEATURES_KHR, FEATURE(swapchainMaintenance1))
				STRUCT(VkPhysicalDeviceFragmentShaderInterlockFeaturesEXT,
					VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADER_INTERLOCK_FEATURES_EXT,
					FEATURE(fragmentShaderPixelInterlock))
				STRUCT(VkPhysicalDeviceVulkanMemoryModelFeatures,
					VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_MEMORY_MODEL_FEATURES, FEATURE(vulkanMemoryModel))
				STRUCT(VkPhysicalDeviceRobustness2FeaturesEXT, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_EXT,
					FEATURE(nullDescriptor))
				STRUCT(VkPhysicalDeviceShaderFloat16Int8FeaturesKHR,
					VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES_KHR, FEATURE(shaderFloat16))
				STRUCT(VkPhysicalDeviceFaultFeaturesEXT, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FAULT_FEATURES_EXT,
					FEATURE(deviceFault))
				STRUCT(VkPhysicalDeviceImageCompressionControlFeaturesEXT,
					VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_COMPRESSION_CONTROL_FEATURES_EXT, FEATURE(imageCompressionControl))
				STRUCT(VkPhysicalDeviceDescriptorIndexingFeaturesEXT,
					VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES_EXT,
					FEATURE(shaderSampledImageArrayNonUniformIndexing), FEATURE(runtimeDescriptorArray),
					FEATURE(descriptorBindingPartiallyBound))
				STRUCT(VkPhysicalDeviceHostQueryResetFeaturesEXT,
					VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_HOST_QUERY_RESET_FEATURES_EXT, FEATURE(hostQueryReset))
				default:
					break;
			}
		}
#undef STRUCT
#undef FEATURE
	}

	/// An entry point nothing here cares about: succeeds, and hands back a new handle where one is asked for
	/// (vkCreate*, vkAllocateMemory and vkGetDeviceQueue all return theirs through a fourth parameter).
	template <typename Fn>
	struct Stub;
	template <typename R, typename... Args>
	struct Stub<R(VKAPI_PTR*)(Args...)>
	{
		template <typename T>
		static void GiveHandle(T out)
		{
			using Handle = std::remove_pointer_t<T>;
			if constexpr (std::is_pointer_v<Handle> && !std::is_const_v<Handle> &&
						  std::is_class_v<std::remove_pointer_t<Handle>>)
				*out = NewHandle<Handle>();
		}

		static VKAPI_ATTR R VKAPI_CALL Call([[maybe_unused]] Args... args)
		{
			if constexpr (sizeof...(Args) == 4)
				GiveHandle(std::get<3>(std::tie(args...)));
			if constexpr (!std::is_void_v<R>)
				return R{};
		}
	};

	inline PFN_vkVoidFunction Find(const char* name);

	/// What a draw does with the feedback loop its command buffer has set.
	inline void UseLoop(CommandBuffer& cb)
	{
		state.loop_sets_forbidden += cb.loop_set && !state.loop_pipelines.contains(cb.pipeline);
		cb.untiled |= cb.loop_changed && cb.loop != 0;
		cb.loop_changed = false;
	}

	inline void ResetQueries(VkQueryPool pool, u32 first, u32 count)
	{
		for (u32 i = 0; i < count; i++)
			state.queries[{pool, first + i}] = 0;
	}

	/// The GPU finishes its submissions in order.
	inline void FinishSubmission(VkFence fence)
	{
		if (const auto it = std::find(state.unfinished.begin(), state.unfinished.end(), fence); it != state.unfinished.end())
			state.unfinished.erase(state.unfinished.begin(), it + 1);
	}

	inline bool IsInUse(VkDescriptorSet set)
	{
		return std::any_of(state.unfinished.begin(), state.unfinished.end(),
			[set](VkFence fence) { return state.submitted_sets[fence].contains(set); });
	}

	/// Answers a Vulkan call that lists `items`: their number, and the items where there is room for them.
	template <typename T>
	VkResult GiveList(const std::vector<T>& items, u32* count, T* out)
	{
		*count = static_cast<u32>(items.size());
		if (out)
			std::copy(items.begin(), items.end(), out);
		return VK_SUCCESS;
	}

	inline VKAPI_ATTR VkResult VKAPI_CALL GiveTimeDomains(VkPhysicalDevice, u32* count, VkTimeDomainKHR* out)
	{
		static constexpr VkTimeDomainKHR domains[] = {VK_TIME_DOMAIN_DEVICE_KHR, VK_TIME_DOMAIN_CLOCK_MONOTONIC_KHR,
			VK_TIME_DOMAIN_CLOCK_MONOTONIC_RAW_KHR, VK_TIME_DOMAIN_QUERY_PERFORMANCE_COUNTER_KHR};
		*count = static_cast<u32>(std::size(domains));
		if (out)
			std::copy(std::begin(domains), std::end(domains), out);
		return VK_SUCCESS;
	}

	/// The entry points that answer something or keep something.
	inline const std::unordered_map<std::string_view, PFN_vkVoidFunction>& Overrides()
	{
#define ENTRY(name, ...) {#name, reinterpret_cast<PFN_vkVoidFunction>(static_cast<PFN_##name>(__VA_ARGS__))}
		static const std::unordered_map<std::string_view, PFN_vkVoidFunction> table = {
			ENTRY(vkGetInstanceProcAddr, [](VkInstance, const char* name) { return Find(name); }),
			ENTRY(vkGetDeviceProcAddr, [](VkDevice, const char* name) { return Find(name); }),
			ENTRY(vkCreateInstance,
				[](const VkInstanceCreateInfo*, const VkAllocationCallbacks*, VkInstance* out) {
					*out = NewHandle<VkInstance>();
					return VK_SUCCESS;
				}),
			ENTRY(vkEnumerateInstanceExtensionProperties,
				[](const char*, u32* count, VkExtensionProperties* props) {
					return GiveList<VkExtensionProperties>(
						{{VK_EXT_DEBUG_UTILS_EXTENSION_NAME, 1}, {VK_KHR_SURFACE_EXTENSION_NAME, 1}, {"VK_KHR_wayland_surface", 1}},
						count, props);
				}),
			ENTRY(vkEnumeratePhysicalDevices,
				[](VkInstance, u32* count, VkPhysicalDevice* devices) {
					*count = 1;
					if (devices)
						*devices = NewHandle<VkPhysicalDevice>();
					return VK_SUCCESS;
				}),
			ENTRY(vkEnumerateDeviceExtensionProperties,
				[](VkPhysicalDevice, const char*, u32* count, VkExtensionProperties* props) {
					*count = static_cast<u32>(state.gpu.extensions.size());
					if (props)
					{
						for (const std::string& name : state.gpu.extensions)
						{
							*props = {};
							name.copy(props->extensionName, sizeof(props->extensionName) - 1);
							props++;
						}
					}
					return VK_SUCCESS;
				}),
			ENTRY(vkGetPhysicalDeviceProperties,
				[](VkPhysicalDevice, VkPhysicalDeviceProperties* props) {
					*props = {};
					props->apiVersion = VK_API_VERSION_1_1;
					props->vendorID = state.gpu.vendor_id;
					props->deviceType = VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU;
					state.gpu.name.copy(props->deviceName, sizeof(props->deviceName) - 1);
					props->limits.maxImageDimension2D = 16384;
					props->limits.maxFramebufferWidth = 16384;
					props->limits.maxFramebufferHeight = 16384;
					props->limits.maxMemoryAllocationCount = 4096;
					props->limits.bufferImageGranularity = 1;
					props->limits.nonCoherentAtomSize = 64;
					props->limits.timestampComputeAndGraphics = state.gpu.timestamps;
					props->limits.timestampPeriod = state.gpu.timestamps ? 1.0f : 0.0f;
				}),
			ENTRY(vkGetPhysicalDeviceProperties2,
				[](VkPhysicalDevice device, VkPhysicalDeviceProperties2* props) {
					vkGetPhysicalDeviceProperties(device, &props->properties);
					for (VkBaseOutStructure* base = static_cast<VkBaseOutStructure*>(props->pNext); base; base = base->pNext)
					{
						if (base->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES)
						{
							auto* driver = reinterpret_cast<VkPhysicalDeviceDriverProperties*>(base);
							driver->driverID = state.gpu.driver_id;
							state.gpu.driver_info.copy(driver->driverInfo, sizeof(driver->driverInfo) - 1);
						}
						else if (base->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PUSH_DESCRIPTOR_PROPERTIES_KHR)
						{
							reinterpret_cast<VkPhysicalDevicePushDescriptorPropertiesKHR*>(base)->maxPushDescriptors = 32;
						}
					}
				}),
			ENTRY(vkGetPhysicalDeviceFeatures2,
				[](VkPhysicalDevice, VkPhysicalDeviceFeatures2* features) {
					VisitFeatures(features->pNext, [](const char* name, VkBool32& member) {
						member = state.gpu.features.contains(name) ? VK_TRUE : VK_FALSE;
					});
				}),
			ENTRY(vkGetPhysicalDeviceFeatures,
				[](VkPhysicalDevice, VkPhysicalDeviceFeatures* features) {
					*features = {};
					features->dualSrcBlend = VK_TRUE;
				}),
			ENTRY(vkGetPhysicalDeviceQueueFamilyProperties,
				[](VkPhysicalDevice, u32* count, VkQueueFamilyProperties* props) {
					*count = 1;
					if (props)
						*props = {VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT | VK_QUEUE_TRANSFER_BIT, 1,
							state.gpu.timestamps ? 64u : 0u, {1, 1, 1}};
				}),
			ENTRY(vkGetPhysicalDeviceMemoryProperties,
				[](VkPhysicalDevice, VkPhysicalDeviceMemoryProperties* props) {
					*props = {};
					props->memoryHeapCount = 1;
					props->memoryHeaps[0] = {VkDeviceSize(4) << 30, VK_MEMORY_HEAP_DEVICE_LOCAL_BIT};
					props->memoryTypeCount = 1;
					props->memoryTypes[0] = {VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
												 VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
						0};
				}),
			ENTRY(vkGetPhysicalDeviceFormatProperties,
				[](VkPhysicalDevice, VkFormat, VkFormatProperties* props) {
					*props = {~0u, ~0u, ~0u};
				}),
			ENTRY(vkGetPhysicalDeviceCalibrateableTimeDomainsKHR, GiveTimeDomains),
			ENTRY(vkGetPhysicalDeviceCalibrateableTimeDomainsEXT, GiveTimeDomains),
			ENTRY(vkCreateDevice,
				[](VkPhysicalDevice, const VkDeviceCreateInfo* ci, const VkAllocationCallbacks*, VkDevice* out) {
					for (u32 i = 0; i < ci->enabledExtensionCount; i++)
						state.enabled_extensions.insert(ci->ppEnabledExtensionNames[i]);
					state.create_device_result = VK_SUCCESS;
					VisitFeatures(const_cast<void*>(ci->pNext), [](const char* name, VkBool32& member) {
						if (!member)
							return;
						state.enabled_features.insert(name);
						if (!state.gpu.features.contains(name))
							state.create_device_result = VK_ERROR_FEATURE_NOT_PRESENT;
					});
					for (const std::string& name : state.enabled_extensions)
					{
						if (!state.gpu.extensions.contains(name))
							state.create_device_result = VK_ERROR_EXTENSION_NOT_PRESENT;
					}
					if (state.create_device_result == VK_SUCCESS)
						*out = NewHandle<VkDevice>();
					return state.create_device_result;
				}),
			ENTRY(vkAllocateMemory,
				[](VkDevice, const VkMemoryAllocateInfo* ai, const VkAllocationCallbacks*, VkDeviceMemory* out) {
					*out = reinterpret_cast<VkDeviceMemory>(std::calloc(1, ai->allocationSize));
					return VK_SUCCESS;
				}),
			ENTRY(vkFreeMemory,
				[](VkDevice, VkDeviceMemory memory, const VkAllocationCallbacks*) {
					std::free(reinterpret_cast<void*>(memory));
				}),
			ENTRY(vkMapMemory,
				[](VkDevice, VkDeviceMemory memory, VkDeviceSize offset, VkDeviceSize, VkMemoryMapFlags, void** out) {
					*out = reinterpret_cast<u8*>(memory) + offset;
					return VK_SUCCESS;
				}),
			ENTRY(vkCreateBuffer,
				[](VkDevice, const VkBufferCreateInfo* ci, const VkAllocationCallbacks*, VkBuffer* out) {
					*out = NewHandle<VkBuffer>();
					state.buffers[*out] = ci->size;
					return VK_SUCCESS;
				}),
			ENTRY(vkGetBufferMemoryRequirements,
				[](VkDevice, VkBuffer buffer, VkMemoryRequirements* out) { *out = {state.buffers.at(buffer), 256, 1}; }),
			ENTRY(vkGetBufferMemoryRequirements2,
				[](VkDevice, const VkBufferMemoryRequirementsInfo2* info, VkMemoryRequirements2* out) {
					out->memoryRequirements = {state.buffers.at(info->buffer), 256, 1};
				}),
			// Images have no texels anywhere: a page each keeps the allocator content.
			ENTRY(vkGetImageMemoryRequirements,
				[](VkDevice, VkImage, VkMemoryRequirements* out) { *out = {4096, 4096, 1}; }),
			ENTRY(vkGetImageMemoryRequirements2,
				[](VkDevice, const VkImageMemoryRequirementsInfo2*, VkMemoryRequirements2* out) {
					out->memoryRequirements = {4096, 4096, 1};
				}),
			ENTRY(vkGetPipelineCacheData,
				[](VkDevice, VkPipelineCache, size_t* size, void*) {
					*size = 0;
					return VK_SUCCESS;
				}),
			ENTRY(vkCreateGraphicsPipelines,
				[](VkDevice, VkPipelineCache, u32 count, const VkGraphicsPipelineCreateInfo* infos,
					const VkAllocationCallbacks*, VkPipeline* out) {
					for (u32 i = 0; i < count; i++)
					{
						out[i] = NewHandle<VkPipeline>();
						const VkPipelineDynamicStateCreateInfo* const dynamic = infos[i].pDynamicState;
						const std::span states(dynamic ? dynamic->pDynamicStates : nullptr, dynamic ? dynamic->dynamicStateCount : 0);
						if (std::ranges::find(states, VK_DYNAMIC_STATE_ATTACHMENT_FEEDBACK_LOOP_ENABLE_EXT) != states.end())
							state.loop_pipelines.insert(out[i]);
					}
					return VK_SUCCESS;
				}),
			ENTRY(vkCreateComputePipelines,
				[](VkDevice, VkPipelineCache, u32 count, const VkComputePipelineCreateInfo*, const VkAllocationCallbacks*,
					VkPipeline* out) {
					for (u32 i = 0; i < count; i++)
						out[i] = NewHandle<VkPipeline>();
					return VK_SUCCESS;
				}),
			ENTRY(vkCreateSampler,
				[](VkDevice, const VkSamplerCreateInfo* ci, const VkAllocationCallbacks*, VkSampler* out) {
					*out = NewHandle<VkSampler>();
					state.samplers[*out] = *ci;
					return VK_SUCCESS;
				}),
			ENTRY(vkDestroySampler,
				[](VkDevice, VkSampler sampler, const VkAllocationCallbacks*) { state.samplers.erase(sampler); }),
			ENTRY(vkCreateDescriptorSetLayout,
				[](VkDevice, const VkDescriptorSetLayoutCreateInfo* ci, const VkAllocationCallbacks*,
					VkDescriptorSetLayout* out) {
					*out = NewHandle<VkDescriptorSetLayout>();
					state.layout_bindings[*out] = ci->bindingCount;
					return VK_SUCCESS;
				}),
			ENTRY(vkCreateDescriptorPool,
				[](VkDevice, const VkDescriptorPoolCreateInfo* ci, const VkAllocationCallbacks*, VkDescriptorPool* out) {
					*out = NewHandle<VkDescriptorPool>();
					state.pools[*out] = {ci->maxSets, ci->maxSets};
					state.pools_made++;
					return VK_SUCCESS;
				}),
			ENTRY(vkResetDescriptorPool,
				[](VkDevice, VkDescriptorPool pool, VkDescriptorPoolResetFlags) {
					state.pools.at(pool).first = state.pools.at(pool).second;
					std::erase_if(state.set_pools, [pool](const auto& set) { return set.second == pool; });
					return VK_SUCCESS;
				}),
			ENTRY(vkFreeDescriptorSets,
				[](VkDevice, VkDescriptorPool pool, u32 count, const VkDescriptorSet*) {
					state.pools.at(pool).first += count;
					return VK_SUCCESS;
				}),
			ENTRY(vkAllocateDescriptorSets,
				[](VkDevice, const VkDescriptorSetAllocateInfo* ai, VkDescriptorSet* out) {
					if (state.refused_layout_bindings == state.layout_bindings.at(ai->pSetLayouts[0]))
					{
						state.refusals++;
						return VK_ERROR_OUT_OF_HOST_MEMORY;
					}
					u32& room = state.pools.at(ai->descriptorPool).first;
					if (room < ai->descriptorSetCount)
						return VK_ERROR_OUT_OF_POOL_MEMORY;
					room -= ai->descriptorSetCount;
					for (u32 i = 0; i < ai->descriptorSetCount; i++)
						state.set_pools[out[i] = NewHandle<VkDescriptorSet>()] = ai->descriptorPool;
					return VK_SUCCESS;
				}),
			ENTRY(vkUpdateDescriptorSets,
				[](VkDevice, u32 count, const VkWriteDescriptorSet* writes, u32, const VkCopyDescriptorSet*) {
					for (u32 i = 0; i < count; i++)
					{
						state.writes_in_use += IsInUse(writes[i].dstSet);
						if (writes[i].dstBinding == 0 && writes[i].pImageInfo)
							state.set_textures[writes[i].dstSet] = *writes[i].pImageInfo;
					}
				}),
			ENTRY(vkAllocateCommandBuffers,
				[](VkDevice, const VkCommandBufferAllocateInfo* ai, VkCommandBuffer* out) {
					for (u32 i = 0; i < ai->commandBufferCount; i++)
					{
						out[i] = NewHandle<VkCommandBuffer>();
						state.command_pools[out[i]] = ai->commandPool;
					}
					return VK_SUCCESS;
				}),
			ENTRY(vkCreateCommandPool,
				[](VkDevice, const VkCommandPoolCreateInfo*, const VkAllocationCallbacks*, VkCommandPool* out) {
					*out = NewHandle<VkCommandPool>();
					return VK_SUCCESS;
				}),
			ENTRY(vkResetCommandPool,
				[](VkDevice, VkCommandPool pool, VkCommandPoolResetFlags) {
					std::erase_if(state.submitted_buffers, [pool](VkCommandBuffer cmd) { return state.command_pools[cmd] == pool; });
					return VK_SUCCESS;
				}),
			ENTRY(vkResetCommandBuffer,
				[](VkCommandBuffer cmd, VkCommandBufferResetFlags) {
					state.submitted_buffers.erase(cmd);
					return VK_SUCCESS;
				}),
			ENTRY(vkBeginCommandBuffer,
				[](VkCommandBuffer cmd, const VkCommandBufferBeginInfo*) {
					state.begun_after_submit += state.submitted_buffers.contains(cmd);
					state.command_buffers[cmd] = {};
					state.bound_sets[cmd].clear();
					return std::exchange(state.next_begin, VK_SUCCESS);
				}),
			ENTRY(vkCmdEndRenderPass, [](VkCommandBuffer cmd) { state.command_buffers[cmd].in_pass = false; }),
			ENTRY(vkCmdCopyBufferToImage,
				[](VkCommandBuffer cmd, VkBuffer, VkImage, VkImageLayout, u32, const VkBufferImageCopy*) {
					state.copies++;
					state.copies_in_pass += state.command_buffers[cmd].in_pass;
				}),
			ENTRY(vkCmdBindVertexBuffers,
				[](VkCommandBuffer cmd, u32, u32, const VkBuffer*, const VkDeviceSize*) { state.vertex_binds[cmd]++; }),
			ENTRY(vkEndCommandBuffer, [](VkCommandBuffer) { return std::exchange(state.next_end, VK_SUCCESS); }),
			ENTRY(vkCmdSetViewport,
				[](VkCommandBuffer cmd, u32, u32, const VkViewport* viewport) {
					state.command_buffers[cmd].viewport = *viewport;
				}),
			ENTRY(vkCmdSetScissor,
				[](VkCommandBuffer cmd, u32, u32, const VkRect2D* scissor) { state.command_buffers[cmd].scissor = *scissor; }),
			ENTRY(vkCmdBindPipeline,
				[](VkCommandBuffer cmd, VkPipelineBindPoint, VkPipeline pipeline) {
					state.command_buffers[cmd].pipeline = pipeline;
					state.command_buffers[cmd].loop_set = false;
				}),
			ENTRY(vkCmdBeginRenderPass,
				[](VkCommandBuffer cmd, const VkRenderPassBeginInfo*, VkSubpassContents) {
					state.command_buffers[cmd].untiled = false;
					state.command_buffers[cmd].in_pass = true;
				}),
			ENTRY(vkCmdSetAttachmentFeedbackLoopEnableEXT,
				[](VkCommandBuffer cmd, VkImageAspectFlags aspects) {
					CommandBuffer& cb = state.command_buffers[cmd];
					cb.loop_changed |= cb.loop != aspects;
					cb.loop = aspects;
					cb.loop_set = true;
					state.loop_sets++;
				}),
			ENTRY(vkCmdPushDescriptorSetKHR,
				[](VkCommandBuffer cmd, VkPipelineBindPoint, VkPipelineLayout, u32, u32 count,
					const VkWriteDescriptorSet* writes) {
					for (u32 i = 0; i < count; i++)
					{
						if (writes[i].dstBinding == 0 && writes[i].pImageInfo)
							state.command_buffers[cmd].texture = *writes[i].pImageInfo;
					}
				}),
			ENTRY(vkCmdBindDescriptorSets,
				[](VkCommandBuffer cmd, VkPipelineBindPoint, VkPipelineLayout, u32, u32 count, const VkDescriptorSet* sets,
					u32, const u32*) {
					CommandBuffer& cb = state.command_buffers[cmd];
					cb.set = sets[count - 1];
					state.bound_sets[cmd].insert(sets, sets + count);
					state.freed_sets_bound += std::count_if(sets, sets + count,
						[](VkDescriptorSet set) { return !state.set_pools.contains(set); });
					if (const auto it = state.set_textures.find(cb.set); it != state.set_textures.end())
						cb.texture = it->second;
				}),
			ENTRY(vkCmdDraw,
				[](VkCommandBuffer cmd, u32 vertices, u32, u32, u32) {
					UseLoop(state.command_buffers[cmd]);
					state.draws.push_back({vertices, state.command_buffers[cmd]});
				}),
			ENTRY(vkCmdDrawIndexed,
				[](VkCommandBuffer cmd, u32 indices, u32, u32 first_index, s32, u32) {
					UseLoop(state.command_buffers[cmd]);
					state.command_buffers[cmd].indexed_draws++;
					state.indexed_draws.push_back({first_index, indices, 0, state.command_buffers[cmd]});
				}),
			ENTRY(vkCmdResetQueryPool,
				[](VkCommandBuffer, VkQueryPool pool, u32 first, u32 count) {
					state.command_query_resets++;
					ResetQueries(pool, first, count);
				}),
			ENTRY(vkResetQueryPoolEXT,
				[](VkDevice, VkQueryPool pool, u32 first, u32 count) {
					state.host_query_resets++;
					ResetQueries(pool, first, count);
				}),
			ENTRY(vkCmdWriteTimestamp,
				[](VkCommandBuffer, VkPipelineStageFlagBits, VkQueryPool pool, u32 query) {
					const auto it = state.queries.find({pool, query});
					if (it == state.queries.end() || it->second != 0)
						state.unreset_timestamps++;
					state.queries[{pool, query}] = state.last_timestamp += 1000;
				}),
			ENTRY(vkGetQueryPoolResults,
				[](VkDevice, VkQueryPool pool, u32 first, u32 count, size_t, void* out, VkDeviceSize stride,
					VkQueryResultFlags) {
					for (u32 i = 0; i < count; i++)
					{
						const auto it = state.queries.find({pool, first + i});
						if (it == state.queries.end() || it->second == 0)
							return VK_NOT_READY;
						*reinterpret_cast<u64*>(static_cast<u8*>(out) + i * stride) = it->second;
					}
					return VK_SUCCESS;
				}),
			ENTRY(vkQueueSubmit,
				[](VkQueue, u32 count, const VkSubmitInfo* infos, VkFence fence) {
					state.submits++;
					if (const VkResult result = std::exchange(state.next_submit, VK_SUCCESS); result != VK_SUCCESS)
						return result;
					std::set<VkDescriptorSet> sets;
					for (const VkSubmitInfo& info : std::span(infos, count))
					{
						for (const VkSemaphore semaphore : std::span(info.pWaitSemaphores, info.waitSemaphoreCount))
							state.signalled.erase(semaphore);
						for (const VkSemaphore semaphore : std::span(info.pSignalSemaphores, info.signalSemaphoreCount))
							state.signalled_twice += !state.signalled.insert(semaphore).second;
						for (const VkCommandBuffer cmd : std::span(info.pCommandBuffers, info.commandBufferCount))
						{
							sets.insert(state.bound_sets[cmd].begin(), state.bound_sets[cmd].end());
							state.indexed_draws_submitted += state.command_buffers[cmd].indexed_draws;
							state.submitted_buffers.insert(cmd);
						}
					}
					if (fence != VK_NULL_HANDLE)
					{
						state.unsignalled.erase(fence);
						state.submitted_sets[fence] = std::move(sets);
						if (!state.gpu_finishes)
							state.unfinished.push_back(fence);
					}
					if (state.on_submit)
						state.on_submit();
					return VK_SUCCESS;
				}),
			ENTRY(vkCreateFence,
				[](VkDevice, const VkFenceCreateInfo* ci, const VkAllocationCallbacks*, VkFence* out) {
					*out = NewHandle<VkFence>();
					if (!(ci->flags & VK_FENCE_CREATE_SIGNALED_BIT))
						state.unsignalled.insert(*out);
					return VK_SUCCESS;
				}),
			ENTRY(vkResetFences,
				[](VkDevice, u32 count, const VkFence* fences) {
					state.unsignalled.insert(fences, fences + count);
					return VK_SUCCESS;
				}),
			ENTRY(vkGetFenceStatus,
				[](VkDevice, VkFence fence) {
					const auto it = std::find(state.unfinished.begin(), state.unfinished.end(), fence);
					return it == state.unfinished.end() && !state.unsignalled.contains(fence) ? VK_SUCCESS : VK_NOT_READY;
				}),
			ENTRY(vkWaitForFences,
				[](VkDevice, u32 count, const VkFence* fences, VkBool32, u64) {
					for (u32 i = 0; i < count; i++)
					{
						if (state.unsignalled.contains(fences[i]))
						{
							state.timeouts++;
							return VK_TIMEOUT;
						}
						FinishSubmission(fences[i]);
					}
					return VK_SUCCESS;
				}),
			ENTRY(vkDeviceWaitIdle,
				[](VkDevice) {
					state.unfinished.clear();
					return VK_SUCCESS;
				}),
			ENTRY(vkGetPhysicalDeviceSurfaceSupportKHR,
				[](VkPhysicalDevice, u32, VkSurfaceKHR, VkBool32* supported) {
					*supported = VK_TRUE;
					return VK_SUCCESS;
				}),
			ENTRY(vkGetPhysicalDeviceSurfaceFormatsKHR,
				[](VkPhysicalDevice, VkSurfaceKHR, u32* count, VkSurfaceFormatKHR* formats) {
					return GiveList<VkSurfaceFormatKHR>(
						{{VK_FORMAT_R8G8B8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR}}, count, formats);
				}),
			// As on Android: a present either queues or replaces the one that waits.
			ENTRY(vkGetPhysicalDeviceSurfacePresentModesKHR,
				[](VkPhysicalDevice, VkSurfaceKHR, u32* count, VkPresentModeKHR* modes) {
					return GiveList<VkPresentModeKHR>(
						{VK_PRESENT_MODE_FIFO_KHR, VK_PRESENT_MODE_MAILBOX_KHR}, count, modes);
				}),
			ENTRY(vkGetPhysicalDeviceSurfaceCapabilitiesKHR,
				[](VkPhysicalDevice, VkSurfaceKHR, VkSurfaceCapabilitiesKHR* caps) {
					*caps = {};
					caps->minImageCount = state.gpu.min_images;
					caps->currentExtent = {640, 480};
					caps->minImageExtent = {1, 1};
					caps->maxImageExtent = {16384, 16384};
					caps->maxImageArrayLayers = 1;
					caps->supportedTransforms = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR | VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR;
					caps->currentTransform = state.surface_transform;
					caps->supportedCompositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
					caps->supportedUsageFlags = ~0u;
					return VK_SUCCESS;
				}),
			ENTRY(vkCreateSwapchainKHR,
				[](VkDevice, const VkSwapchainCreateInfoKHR* ci, const VkAllocationCallbacks*, VkSwapchainKHR* out) {
					*out = NewHandle<VkSwapchainKHR>();
					state.swap_chains++;
					state.present_mode = ci->presentMode;
					state.swap_chain_images.resize(ci->minImageCount);
					for (VkImage& image : state.swap_chain_images)
						image = NewHandle<VkImage>();
					state.held_images.clear();
					return VK_SUCCESS;
				}),
			ENTRY(vkGetSwapchainImagesKHR,
				[](VkDevice, VkSwapchainKHR, u32* count, VkImage* images) {
					return GiveList(state.swap_chain_images, count, images);
				}),
			ENTRY(vkAcquireNextImageKHR,
				[](VkDevice, VkSwapchainKHR, u64, VkSemaphore semaphore, VkFence fence, u32* image) {
					const u32 images = static_cast<u32>(state.swap_chain_images.size());
					if (state.held_images.size() == images || (fence != VK_NULL_HANDLE && state.free_images == 0u))
						return VK_TIMEOUT;
					if (fence != VK_NULL_HANDLE && state.free_images)
						--*state.free_images;
					*image = state.acquires++ % images;
					while (!state.held_images.insert(*image).second)
						*image = (*image + 1) % images;
					if (semaphore != VK_NULL_HANDLE)
						state.signalled_twice += !state.signalled.insert(semaphore).second;
					if (fence != VK_NULL_HANDLE)
					{
						state.late_fences_reused += state.late_fences.contains(fence);
						if (std::exchange(state.late_image, false))
							state.late_fences.insert(fence);
						else
							state.unsignalled.erase(fence);
					}
					return VK_SUCCESS;
				}),
			ENTRY(vkQueuePresentKHR,
				[](VkQueue, const VkPresentInfoKHR* info) {
					Present present = {info->pImageIndices[0], std::nullopt};
					state.held_images.erase(present.image);
					for (const VkSemaphore semaphore : std::span(info->pWaitSemaphores, info->waitSemaphoreCount))
						state.signalled.erase(semaphore);
					if (const auto* times = static_cast<const VkPresentTimesInfoGOOGLE*>(info->pNext))
						present.time = times->pTimes[0];
					state.presents.push_back(present);
					if (state.on_present)
						state.on_present();
					return state.present_result;
				}),
			ENTRY(vkGetRefreshCycleDurationGOOGLE,
				[](VkDevice, VkSwapchainKHR, VkRefreshCycleDurationGOOGLE* out) {
					state.refresh_reads++;
					out->refreshDuration = state.refresh_ns;
					return VK_SUCCESS;
				}),
			ENTRY(vkGetPastPresentationTimingGOOGLE,
				[](VkDevice, VkSwapchainKHR, u32* count, VkPastPresentationTimingGOOGLE*) {
					*count = 0;
					return VK_SUCCESS;
				}),
		};
#undef ENTRY
		return table;
	}

	/// The run entry: each group's binds and its draw, in order. The last group's pipeline and scissor stay bound, and
	/// nothing is known of the texture set after it.
	inline VKAPI_ATTR void VKAPI_CALL DrawRun(VkCommandBuffer cmd, const Run* run)
	{
		ASSERT_EQ(run->size, sizeof(Run));
		CommandBuffer& cb = state.command_buffers[cmd];
		state.runs++;
		for (u32 i = 0; i < run->group_count; i++)
		{
			const Run::Group& g = run->groups[i];
			const Run::State& s = run->states[g.state];
			cb.pipeline = s.pipeline;
			cb.loop_set = false;
			cb.scissor = g.scissor;
			cb.texture = {};
			if (s.tex_mask & 1)
			{
				const Run::Texture& t = run->textures[g.tex_first];
				cb.texture = {t.sampler, t.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
			}
			UseLoop(cb);
			state.indexed_draws.push_back({g.first_index, g.index_count, state.runs, cb});
		}
		cb.texture = {};
	}

	inline PFN_vkVoidFunction Find(const char* name)
	{
		if (state.gpu.missing_functions.contains(name))
			return nullptr;
		if (state.gpu.run_entry && std::string_view(name) == "vkCmdDrawRunARMSX2")
			return reinterpret_cast<PFN_vkVoidFunction>(&DrawRun);
		if (const auto it = Overrides().find(name); it != Overrides().end())
			return it->second;

		static const std::unordered_map<std::string_view, PFN_vkVoidFunction> stubs = {
#define VULKAN_MODULE_ENTRY_POINT(name, required) \
	{#name, reinterpret_cast<PFN_vkVoidFunction>(&Stub<PFN_##name>::Call)},
#define VULKAN_INSTANCE_ENTRY_POINT(name, required) VULKAN_MODULE_ENTRY_POINT(name, required)
#define VULKAN_DEVICE_ENTRY_POINT(name, required) VULKAN_MODULE_ENTRY_POINT(name, required)
#include "GS/Renderers/Vulkan/VKEntryPoints.inl"
#undef VULKAN_DEVICE_ENTRY_POINT
#undef VULKAN_INSTANCE_ENTRY_POINT
#undef VULKAN_MODULE_ENTRY_POINT
		};
		const auto it = stubs.find(name);
		return it != stubs.end() ? it->second : nullptr;
	}

	/// Opens a GSDeviceVK on this driver as g_gs_device, with no window unless it is given one, and closes it after
	/// the test. The tests are skipped where there is no Vulkan loader library.
	class DeviceTest : public ::testing::Test
	{
	protected:
		void SetUp() override
		{
			Error error;
			if (!Vulkan::LoadVulkanLibrary(&error))
				GTEST_SKIP() << error.GetDescription();
			Vulkan::UnloadVulkanLibrary();
		}

		/// Sets m_opened. Compiling the renderer's own shaders is nearly all of the time this takes. With `resources`
		/// empty the device finds no shader source and gives up before that, after its features are settled.
		void Open(Gpu gpu, const char* resources = ARMSX2_SOURCE_RESOURCES, const WindowInfo& window = {})
		{
			ASSERT_FALSE(g_gs_device);
			ASSERT_TRUE(Vulkan::LoadVulkanLibrary(nullptr));
			state = {};
			state.gpu = std::move(gpu);
#define VULKAN_MODULE_ENTRY_POINT(name, required) name = reinterpret_cast<PFN_##name>(Find(#name));
#include "GS/Renderers/Vulkan/VKEntryPoints.inl"
#undef VULKAN_MODULE_ENTRY_POINT

			StubHost::render_window = window;
			EmuFolders::Resources = resources;
			GSConfig.DisableShaderCache = true;
			g_gs_device = std::make_unique<GSDeviceVK>();
			m_opened = g_gs_device->Create(GSVSyncMode::Disabled, false);
			StubHost::TakeErrorReports();
		}

		void TearDown() override
		{
			if (g_gs_device)
			{
				g_gs_device->Destroy();
				g_gs_device.reset();
			}
			StubHost::render_window.reset();
			EmuFolders::Resources = m_resources;
			GSConfig.DisableShaderCache = m_disable_shader_cache;
		}

		bool m_opened = false;

	private:
		const std::string m_resources = EmuFolders::Resources;
		const bool m_disable_shader_cache = GSConfig.DisableShaderCache;
	};
} // namespace FakeVulkan
