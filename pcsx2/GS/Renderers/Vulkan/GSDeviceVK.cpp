// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "GS/GS.h"
#include "GS/GSCacheFile.h"
#include "GS/GSCompileStats.h"
#include "GS/GSShaderCompileIndicator.h"
#include "GS/GSGL.h"
#include "GS/GSPerfMon.h"
#include "GS/GSUtil.h"
#include "GS/Renderers/Vulkan/GSDeviceVK.h"
#include "GSPace.h"
#include "GS/Renderers/Vulkan/GSLsfg.h"
#include "GS/Renderers/Vulkan/VKBuilders.h"
#include "GS/Renderers/Vulkan/VKCalibratedTimestamps.h"
#include "GS/Renderers/Vulkan/VKShaderCache.h"
#include "GS/Renderers/Vulkan/VKSwapChain.h"
#include "GS/PanelRecord.h"
#include "GS/Renderers/Vulkan/VKLibretro.h"
#include "GS/GSHostOverlay.h"
#include "GS/Renderers/Common/GSHeadlessPresent.h"

// Libretro presentation backbuffers: the frontend samples the published
// VkImageView asynchronously (including cached-frame replays long after the
// present), so it must never point at a pooled texture that GSDeviceVK can
// recycle. Frames are copied into this small ring of dedicated textures that
// live until device teardown.
namespace
{
	constexpr int kLibretroBackbuffers = 3;
	std::unique_ptr<GSTextureVK> s_libretro_bb[kLibretroBackbuffers];
	int s_libretro_bb_idx = 0;
	// Monotonic count of libretro presents; used to age out retired backbuffers.
	u64 s_libretro_present_count = 0;
	// A backbuffer displaced by a resolution change: the frontend may still be
	// replaying its image for a few frames (cached/duped frames up to its
	// swapchain depth), so it can't be freed immediately -- but leaving it here
	// forever leaks a full-resolution render target on every interlace<->
	// progressive switch (frequent in FMV-heavy games). Each is tagged with the
	// present count at retirement and reclaimed once enough presents have gone
	// by that the frontend can no longer reference it.
	struct RetiredBackbuffer { std::unique_ptr<GSTextureVK> tex; u64 retired_at; };
	std::vector<RetiredBackbuffer> s_libretro_bb_retired;
	// Comfortably beyond any libretro frontend's swapchain depth (2-3).
	constexpr u64 kLibretroRetireFrames = 6;
} // namespace
#include "GS/Renderers/Common/GSDevice.h"
#include "GS/Renderers/Common/GSAlphaBitLogicOp.h"
#include "GS/Renderers/Common/GSFastStencilShadow.h"
#include "GS/Renderers/Common/GSDynamicFeedbackLoopPolicy.h"
#include "GS/Renderers/Common/GSFramebufferFetchPolicy.h"
#include "GS/Renderers/Common/GSMeasurementOverrides.h"
#include "GS/Renderers/Common/GSSelfReadRoadPolicy.h"
#include "GS/Renderers/Common/GSRunSnapshot.h"
#include "GS/DriverReport/GSDriverReport.h"
#include "GS/DriverReport/GSDriverReportActive.h"
#include "GS/DriverReport/GSDriverReportClassify.h"
#include "GS/DriverReport/GSDriverReportProfile.h"
#include "GS/DriverReport/GSDriverReportVulkan.h"
#include "GS/Renderers/Common/GSStreamRingMemoryPolicy.h"

#include "BuildVersion.h"
#include "Config.h"
#include "Host.h"
#include "ShaderCacheVersion.h"
#include "ImGui/ImGuiManager.h"

#include "common/Console.h"
#include "common/BitUtils.h"
#include "common/Error.h"
#include "common/FileSystem.h"
#include "common/HostSys.h"
#include "common/SpinTime.h"
#include "common/ModuleMap.h"
#include "common/Path.h"
#include "common/ScopedGuard.h"
#include "common/Threading.h"
#include "common/Timer.h"

#include "imgui.h"

#ifdef ARMSX2_HAS_LIBRASHADER
// librashader only declares its Vulkan entry points when the consumer opts in, and it
// needs the Vulkan types already in scope — GSDeviceVK.h pulls those in above. Defined
// by CMake only when the Rust toolchain actually produced the library.
#define LIBRA_RUNTIME_VULKAN
#include "librashader.h"
#endif

#include <bit>
#include <cmath>
#include <chrono>
#include <limits>
#include <mutex>
#include <optional>
#include <sstream>
#include <utility>

#ifdef __ANDROID__
#include <android/hardware_buffer.h>
#endif

// Tweakables
enum : u32
{
	// Halved from the original 32/16/8/8/64 MiB sizing on the ring-size sweep
	// (two-device corpus run, MQ65 + SD865): zero stream-ring waits and
	// byte-identical frames at this size on both devices. At this size the
	// vertex ring holds about seven stuntman frames; a further halving
	// (quarter of original) starts waiting on the texture ring on
	// flatout2/bgda2.
	VERTEX_BUFFER_SIZE = 16 * 1024 * 1024,
	INDEX_BUFFER_SIZE = 8 * 1024 * 1024,
	VERTEX_UNIFORM_BUFFER_SIZE = 4 * 1024 * 1024,
	FRAGMENT_UNIFORM_BUFFER_SIZE = 4 * 1024 * 1024,
	TEXTURE_BUFFER_SIZE = 32 * 1024 * 1024,

	// The vertex ring starts at VERTEX_BUFFER_SIZE and doubles, up to this, only when a frame's
	// vertices would otherwise make the GS thread wait for the GPU (GSStreamRingGrowth.h). A title
	// whose frames fit never pays for more.
	VERTEX_BUFFER_MAX_SIZE = 64 * 1024 * 1024,

	// The texture upload ring grows the same way. A title that streams textures every frame
	// otherwise blocks on the GPU once a frame when the 32 MiB ring comes round, and CPU and GPU
	// stop overlapping.
	TEXTURE_BUFFER_MAX_SIZE = 128 * 1024 * 1024,

	// The smallest start gsrunner's -vertex-ring-kib may choose.
	VERTEX_BUFFER_MIN_START_SIZE = 64 * 1024,
};

static constexpr u32 CountDoublings(u32 from, u32 to)
{
	u32 n = 0;
	for (; from < to; from *= 2)
		n++;
	return n;
}

// How many persistent TFX UBO sets can be alive at once: the current one plus one retiring per
// vertex-ring growth, since each growth rebinds the ring by handle. Sized for the smallest start,
// though the shipped 16 -> 32 -> 64 MiB is only two growths.
static constexpr u32 MAX_TFX_UBO_DESCRIPTOR_SETS =
	1 + CountDoublings(VERTEX_BUFFER_MIN_START_SIZE, VERTEX_BUFFER_MAX_SIZE);


#ifdef ENABLE_OGL_DEBUG
static u32 s_debug_scope_depth = 0;
#endif

static bool IsDATEModePrimIDInit(u32 flag)
{
	return flag == 1 || flag == 2;
}

static VkAttachmentLoadOp GetLoadOpForTexture(GSTextureVK* tex)
{
	if (!tex)
		return VK_ATTACHMENT_LOAD_OP_DONT_CARE;

	// clang-format off
	switch (tex->GetState())
	{
	case GSTextureVK::State::Cleared:       tex->SetState(GSTexture::State::Dirty); return VK_ATTACHMENT_LOAD_OP_CLEAR;
	case GSTextureVK::State::Invalidated:   tex->SetState(GSTexture::State::Dirty); return VK_ATTACHMENT_LOAD_OP_DONT_CARE;
	case GSTextureVK::State::Dirty:         return VK_ATTACHMENT_LOAD_OP_LOAD;
	default:                                return VK_ATTACHMENT_LOAD_OP_LOAD;
	}
	// clang-format on
}

static constexpr VkClearValue s_present_clear_color = {{{0.0f, 0.0f, 0.0f, 1.0f}}};

// We need to synchronize instance creation because of adapter enumeration from the UI thread.
static std::mutex s_instance_mutex;

static std::vector<std::string> s_enabled_instance_extensions;

GSDeviceVK::GSDeviceVK()
{
#ifdef ENABLE_OGL_DEBUG
	s_debug_scope_depth = 0;
#endif

	std::memset(&m_pipeline_selector, 0, sizeof(m_pipeline_selector));
}

GSDeviceVK::~GSDeviceVK() = default;

VkInstance GSDeviceVK::CreateVulkanInstance(const WindowInfo& wi, OptionalExtensions* oe, bool enable_debug_utils,
	bool enable_validation_layer)
{
	ExtensionList enabled_extensions;
	if (!SelectInstanceExtensions(&enabled_extensions, wi, oe, enable_debug_utils))
		return VK_NULL_HANDLE;

	VkApplicationInfo app_info = {};
	app_info.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
	app_info.pNext = nullptr;
	app_info.pApplicationName = "PCSX2";
	app_info.applicationVersion = VK_MAKE_VERSION(
		BuildVersion::GitTagHi, BuildVersion::GitTagMid, BuildVersion::GitTagLo);
	app_info.pEngineName = "PCSX2";
	app_info.engineVersion = VK_MAKE_VERSION(
		BuildVersion::GitTagHi, BuildVersion::GitTagMid, BuildVersion::GitTagLo);
	app_info.apiVersion = VK_API_VERSION_1_1;

	VkInstanceCreateInfo instance_create_info = {};
	instance_create_info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
	instance_create_info.pNext = nullptr;
	instance_create_info.flags = 0;
	instance_create_info.pApplicationInfo = &app_info;
	instance_create_info.enabledExtensionCount = static_cast<uint32_t>(enabled_extensions.size());
	instance_create_info.ppEnabledExtensionNames = enabled_extensions.data();
	instance_create_info.enabledLayerCount = 0;
	instance_create_info.ppEnabledLayerNames = nullptr;

	// Enable debug layer on debug builds
	if (enable_validation_layer)
	{
		static const char* layer_names[] = {"VK_LAYER_KHRONOS_validation"};
		instance_create_info.enabledLayerCount = 1;
		instance_create_info.ppEnabledLayerNames = layer_names;
	}

	VkInstance instance;
	VkResult res = vkCreateInstance(&instance_create_info, nullptr, &instance);
	if (res != VK_SUCCESS)
	{
		LOG_VULKAN_ERROR(res, "vkCreateInstance failed: ");
		return nullptr;
	}
	// The loader has opened the driver by now; the crash post-mortem can name it.
	ModuleMap::Refresh();

	s_enabled_instance_extensions.assign(enabled_extensions.begin(), enabled_extensions.end());
	return instance;
}

bool GSDeviceVK::SelectInstanceExtensions(ExtensionList* extension_list, const WindowInfo& wi, OptionalExtensions* oe,
	bool enable_debug_utils)
{
	u32 extension_count = 0;
	VkResult res = vkEnumerateInstanceExtensionProperties(nullptr, &extension_count, nullptr);
	if (res != VK_SUCCESS)
	{
		LOG_VULKAN_ERROR(res, "vkEnumerateInstanceExtensionProperties failed: ");
		return false;
	}

	if (extension_count == 0)
	{
		Console.Error("VK: No extensions supported by instance.");
		return false;
	}

	std::vector<VkExtensionProperties> available_extension_list(extension_count);
	res = vkEnumerateInstanceExtensionProperties(nullptr, &extension_count, available_extension_list.data());
	pxAssert(res == VK_SUCCESS);

	auto SupportsExtension = [&available_extension_list, extension_list](const char* name, bool required) {
		if (std::find_if(available_extension_list.begin(), available_extension_list.end(),
				[name](const VkExtensionProperties& properties) { return !strcmp(name, properties.extensionName); }) !=
			available_extension_list.end())
		{
			DevCon.WriteLn("VK: Enabling extension: %s", name);
			extension_list->push_back(name);
			return true;
		}

		if (required)
			Console.Error("VK: Missing required extension %s.", name);

		return false;
	};

	const WindowSystemExtensions wsi = GetWindowSystemExtensions(wi);
	for (const char* name : wsi.instance)
	{
		if (!SupportsExtension(name, true))
			return false;
	}

	// VK_KHR_get_display_properties2 is optional but lets us read HDR / extended
	// display info on ICDs that support it.
	if (wsi.type == WindowInfo::Type::VulkanDirect)
		SupportsExtension(VK_KHR_GET_DISPLAY_PROPERTIES_2_EXTENSION_NAME, false);

	// VK_EXT_debug_utils
	if (enable_debug_utils && !SupportsExtension(VK_EXT_DEBUG_UTILS_EXTENSION_NAME, false))
		Console.Warning("VK: Debug report requested, but extension is not available.");

	if (wsi.type != WindowInfo::Type::Surfaceless)
	{
		// Exclusive fullscreen uses this extension, which requires VK_KHR_surface.
		SupportsExtension(VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME, false);
		oe->vk_swapchain_maintenance1 = true;
		// VK_EXT_swapchain_maintenance1 requires VK_EXT_surface_maintenance1.
		// VK_KHR_swapchain_maintenance1 might require VK_KHR_surface_maintenance1 (It does on Nvidia).
		// If either VK_KHR_surface_maintenance1 is supported, or VK_EXT_swapchain_maintenance1 is unsupported, don't try VK_EXT_swapchain_maintenance1.
		oe->vk_swapchain_maintenance1_is_khr = SupportsExtension(VK_KHR_SURFACE_MAINTENANCE_1_EXTENSION_NAME, false) ||
			!SupportsExtension(VK_EXT_SURFACE_MAINTENANCE_1_EXTENSION_NAME, false);
	}
	else
		oe->vk_swapchain_maintenance1 = false;

	return true;
}

GSDeviceVK::WindowSystemExtensions GSDeviceVK::GetWindowSystemExtensions(const WindowInfo& wi)
{
	WindowSystemExtensions exts;
	const WindowInfo::Type type = wi.GetPresentType();
	const char* platform_extension;
	switch (type)
	{
#if defined(VK_USE_PLATFORM_WIN32_KHR)
		case WindowInfo::Type::Win32: platform_extension = VK_KHR_WIN32_SURFACE_EXTENSION_NAME; break;
#endif
#if defined(VK_USE_PLATFORM_XLIB_KHR)
		case WindowInfo::Type::X11: platform_extension = VK_KHR_XLIB_SURFACE_EXTENSION_NAME; break;
#endif
#if defined(VK_USE_PLATFORM_WAYLAND_KHR)
		case WindowInfo::Type::Wayland: platform_extension = VK_KHR_WAYLAND_SURFACE_EXTENSION_NAME; break;
#endif
#if defined(VK_USE_PLATFORM_METAL_EXT)
		case WindowInfo::Type::MacOS: platform_extension = VK_EXT_METAL_SURFACE_EXTENSION_NAME; break;
#endif
#if defined(VK_USE_PLATFORM_ANDROID_KHR)
		case WindowInfo::Type::Android: platform_extension = VK_KHR_ANDROID_SURFACE_EXTENSION_NAME; break;
#endif
		// VK_KHR_display direct-to-monitor surface (kmsdrm handhelds).
		case WindowInfo::Type::VulkanDirect: platform_extension = VK_KHR_DISPLAY_EXTENSION_NAME; break;
		default: return exts;
	}

	exts.type = type;
	exts.instance = {VK_KHR_SURFACE_EXTENSION_NAME, platform_extension};
	exts.device = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
	return exts;
}

GSDeviceVK::GPUList GSDeviceVK::EnumerateGPUs(VkInstance instance)
{
	GPUList gpus;

	u32 gpu_count = 0;
	VkResult res = vkEnumeratePhysicalDevices(instance, &gpu_count, nullptr);
	if ((res != VK_SUCCESS && res != VK_INCOMPLETE) || gpu_count == 0)
	{
		LOG_VULKAN_ERROR(res, "vkEnumeratePhysicalDevices (1) failed: ");
		return gpus;
	}

	std::vector<VkPhysicalDevice> physical_devices(gpu_count);
	res = vkEnumeratePhysicalDevices(instance, &gpu_count, physical_devices.data());
	if (res == VK_INCOMPLETE)
	{
		Console.Warning("VK: First vkEnumeratePhysicalDevices() call returned %zu devices, but second returned %u",
			physical_devices.size(), gpu_count);
	}
	else if (res != VK_SUCCESS)
	{
		LOG_VULKAN_ERROR(res, "vkEnumeratePhysicalDevices (2) failed: ");
		return gpus;
	}

	// Maybe we lost a GPU?
	if (gpu_count < physical_devices.size())
		physical_devices.resize(gpu_count);

	gpus.reserve(physical_devices.size());
	for (VkPhysicalDevice device : physical_devices)
	{
		VkPhysicalDeviceProperties props = {};
		vkGetPhysicalDeviceProperties(device, &props);

		// Skip GPUs which don't support Vulkan 1.1, since we won't be able to create a device with them anyway.
		if (VK_API_VERSION_VARIANT(props.apiVersion) == 0 && VK_API_VERSION_MAJOR(props.apiVersion) <= 1 &&
			VK_API_VERSION_MINOR(props.apiVersion) < 1)
		{
			Console.Warning(fmt::format("VK: Ignoring GPU '{}' because it only claims support for Vulkan {}.{}.{}",
				props.deviceName, VK_API_VERSION_MAJOR(props.apiVersion), VK_API_VERSION_MINOR(props.apiVersion),
				VK_API_VERSION_PATCH(props.apiVersion)));
			continue;
		}

		GSAdapterInfo ai;
		ai.name = props.deviceName;
		ai.max_texture_size = std::min(props.limits.maxFramebufferWidth, props.limits.maxImageDimension2D);
		ai.max_upscale_multiplier = GSGetMaxUpscaleMultiplier(ai.max_texture_size);

		// handle duplicate adapter names
		if (std::any_of(
				gpus.begin(), gpus.end(), [&ai](const auto& other) { return (ai.name == other.second.name); }))
		{
			std::string original_adapter_name = std::move(ai.name);

			u32 current_extra = 2;
			do
			{
				ai.name = fmt::format("{} ({})", original_adapter_name, current_extra);
				current_extra++;
			} while (std::any_of(
				gpus.begin(), gpus.end(), [&ai](const auto& other) { return (ai.name == other.second.name); }));
		}

		gpus.emplace_back(device, std::move(ai));
	}

	return gpus;
}

GSDeviceVK::GPUList GSDeviceVK::EnumerateGPUs()
{
	std::unique_lock lock(s_instance_mutex);

	// Device shouldn't be torn down since we have the lock.
	GPUList gpus;
	if (g_gs_device && Vulkan::IsVulkanLibraryLoaded())
	{
		gpus = EnumerateGPUs(GSDeviceVK::GetInstance()->GetVulkanInstance());
	}
	else
	{
		// The library may already be loaded by the host (libretro preloads it
		// for the context negotiation) — use it, and don't unload it after.
		const bool library_was_loaded = Vulkan::IsVulkanLibraryLoaded();
		if (library_was_loaded || Vulkan::LoadVulkanLibrary(nullptr))
		{
			OptionalExtensions oe = {};
			const VkInstance instance = CreateVulkanInstance(WindowInfo(), &oe, false, false);
			if (instance != VK_NULL_HANDLE)
			{
				if (Vulkan::LoadVulkanInstanceFunctions(instance, WindowInfo::Type::Surfaceless))
					gpus = EnumerateGPUs(instance);

				vkDestroyInstance(instance, nullptr);
			}

			if (!library_was_loaded)
				Vulkan::UnloadVulkanLibrary();
		}
	}

	return gpus;
}

bool GSDeviceVK::SelectDeviceExtensions(ExtensionList* extension_list)
{
	u32 extension_count = 0;
	VkResult res = vkEnumerateDeviceExtensionProperties(m_physical_device, nullptr, &extension_count, nullptr);
	if (res != VK_SUCCESS)
	{
		LOG_VULKAN_ERROR(res, "vkEnumerateDeviceExtensionProperties failed: ");
		return false;
	}

	if (extension_count == 0)
	{
		Console.Error("VK: No extensions supported by device.");
		return false;
	}

	std::vector<VkExtensionProperties> available_extension_list(extension_count);
	res = vkEnumerateDeviceExtensionProperties(
		m_physical_device, nullptr, &extension_count, available_extension_list.data());
	pxAssert(res == VK_SUCCESS);

	m_missing_device_extensions.clear();
	auto SupportsExtension = [this, &available_extension_list, extension_list](const char* name, bool required) {
		if (std::find_if(available_extension_list.begin(), available_extension_list.end(),
				[name](const VkExtensionProperties& properties) { return !strcmp(name, properties.extensionName); }) !=
			available_extension_list.end())
		{
			if (std::none_of(extension_list->begin(), extension_list->end(),
					[name](const char* existing_name) { return (std::strcmp(existing_name, name) == 0); }))
			{
				DevCon.WriteLn("VK: Enabling extension: %s", name);
				extension_list->push_back(name);
			}

			return true;
		}

		if (required)
			Console.Error("VK: Missing required extension %s.", name);

		if (std::find(m_missing_device_extensions.begin(), m_missing_device_extensions.end(), name) ==
			m_missing_device_extensions.end())
			m_missing_device_extensions.emplace_back(name);
		return false;
	};

	// Window support follows the window system, whether or not a surface exists yet.
	for (const char* name : m_window_system.device)
	{
		if (!SupportsExtension(name, true))
			return false;
	}

	// Optional: some Mali drivers (Mali-G52's) do not have it. ProcessDeviceExtensions decides whether to
	// use it (m_use_push_descriptors) or to bind textures through descriptor sets.
	m_optional_extensions.vk_khr_push_descriptor = SupportsExtension(VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME, false);
	m_optional_extensions.vk_ext_provoking_vertex = SupportsExtension(VK_EXT_PROVOKING_VERTEX_EXTENSION_NAME, false);
	m_optional_extensions.vk_ext_memory_budget = SupportsExtension(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME, false);
	const Vulkan::CalibratedTimestampsName calibrated_timestamps = Vulkan::PickCalibratedTimestampsName(
		[&SupportsExtension](const char* name) { return SupportsExtension(name, false); });
	m_optional_extensions.vk_calibrated_timestamps =
		(calibrated_timestamps != Vulkan::CalibratedTimestampsName::Unsupported);
	m_optional_extensions.vk_calibrated_timestamps_is_khr =
		(calibrated_timestamps == Vulkan::CalibratedTimestampsName::KHR);
	// ROAA is DUAL-NAMED: ARM shipped VK_ARM_rasterization_order_attachment_access (Mali
	// driver r36p0), and the promoted VK_EXT_ alias only landed at r40p0. The structs/enums
	// are identical (alias), so accept EITHER — otherwise Mali on r36-r39 blobs (a big chunk
	// of mid-tier, incl. Tensor G2/G3 on old blobs) exposes only the ARM name and gets
	// silently demoted to the per-primitive-barrier slideshow. SupportsExtension enables
	// whichever name it finds (EXT preferred via short-circuit). Matches upstream 5da4b7e.
	m_optional_extensions.vk_ext_rasterization_order_attachment_access =
		SupportsExtension(VK_EXT_RASTERIZATION_ORDER_ATTACHMENT_ACCESS_EXTENSION_NAME, false) ||
		SupportsExtension(VK_ARM_RASTERIZATION_ORDER_ATTACHMENT_ACCESS_EXTENSION_NAME, false);
	// VK_EXT_attachment_feedback_loop_layout: enabled wherever the driver advertises it, and the
	// feature bit is checked in CreateDevice. A driver that fails under it is excluded by driver
	// version (see the r44p1 rule), not by vendor.
	m_optional_extensions.vk_ext_attachment_feedback_loop_layout =
		SupportsExtension(VK_EXT_ATTACHMENT_FEEDBACK_LOOP_LAYOUT_EXTENSION_NAME, false);
	// VK_EXT_attachment_feedback_loop_dynamic_state: the per-draw spelling of the feedback-loop
	// declaration, the DEFAULT spelling on Turnip wherever the layout road above is live -- there
	// the create-flag spelling puts the driver's serialising primitive mode on every pipeline in a
	// latched pass and costs 2.8x on wrc3@1x. See GSDynamicFeedbackLoopPolicy.h. Requested on
	// Adreno only: every other driver keeps the create flag it always had, so the device it
	// creates is the one it created before. `-loop-create-flag` keeps the old device reachable
	// for measuring the fallback. Whether it is USED is decided in CheckFeatures, which is where
	// the road is known.
	m_optional_extensions.vk_ext_attachment_feedback_loop_dynamic_state =
		m_optional_extensions.vk_ext_attachment_feedback_loop_layout && IsDeviceAdreno() &&
		!g_gs_measurement_overrides.loop_create_flag &&
		SupportsExtension(VK_EXT_ATTACHMENT_FEEDBACK_LOOP_DYNAMIC_STATE_EXTENSION_NAME, false);
	m_optional_extensions.vk_ext_line_rasterization = SupportsExtension(VK_EXT_LINE_RASTERIZATION_EXTENSION_NAME, false);
	m_optional_extensions.vk_khr_driver_properties = SupportsExtension(VK_KHR_DRIVER_PROPERTIES_EXTENSION_NAME, false);
	// VK_EXT_device_fault: post-mortem for VK_ERROR_DEVICE_LOST. The ~1-in-60 SD865
	// device loss in the opening frames exits carrying nothing but the error code
	// today; where the driver offers this (Turnip does), the loss is followed by
	// vkGetDeviceFaultInfoEXT and the fault's addresses and reasons go to the log,
	// so the next occurrence arrives with its own diagnosis instead of a rate.
	m_optional_extensions.vk_ext_device_fault = SupportsExtension(VK_EXT_DEVICE_FAULT_EXTENSION_NAME, false);
	// VK_EXT_image_compression_control: on Turnip a draw that reads its own colour target in a
	// declared feedback loop on the Adreno 613 reads stale data while the target is UBWC-compressed,
	// so the destination-alpha loop recreates each target it reads without compression
	// (GSTextureVK::MakeUncompressed). Requested on Adreno only, so no other device changes.
	m_optional_extensions.vk_ext_image_compression_control =
		IsDeviceAdreno() && SupportsExtension(VK_EXT_IMAGE_COMPRESSION_CONTROL_EXTENSION_NAME, false);
	// VK_EXT_descriptor_indexing: the run program's per-row textures (GSRunEmitterVK.h). Its features are probed in
	// CreateDevice; without them the run program stays off and the extension is enabled but unused.
	m_optional_extensions.vk_ext_descriptor_indexing = SupportsExtension(VK_EXT_DESCRIPTOR_INDEXING_EXTENSION_NAME, false);
	m_optional_extensions.vk_ext_host_query_reset = SupportsExtension(VK_EXT_HOST_QUERY_RESET_EXTENSION_NAME, false);

	if (m_optional_extensions.vk_swapchain_maintenance1)
	{
		const bool khr_swapchain_maintenance1 = SupportsExtension(VK_KHR_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME, false);
		// vk_swapchain_maintenance1_is_khr will be set if we havn't enabled VK_EXT_surface_maintenance1
		// This will happen if either the VK_EXT_surface_maintenance1 was unsupported, or we instead found the KHR version.
		// As the EXT version depends on the surface maintenance1 extension, we need to check that aswell.
		m_optional_extensions.vk_swapchain_maintenance1 = khr_swapchain_maintenance1 ? khr_swapchain_maintenance1 :
			(!m_optional_extensions.vk_swapchain_maintenance1_is_khr && SupportsExtension(VK_EXT_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME, false));

		m_optional_extensions.vk_swapchain_maintenance1_is_khr = khr_swapchain_maintenance1;
	}

#ifdef _WIN32
	m_optional_extensions.vk_ext_full_screen_exclusive =
		m_window_system.type != WindowInfo::Type::Surfaceless &&
		SupportsExtension(VK_EXT_FULL_SCREEN_EXCLUSIVE_EXTENSION_NAME, false);
#endif

	m_optional_extensions.vk_ext_fragment_shader_interlock = SupportsExtension(VK_EXT_FRAGMENT_SHADER_INTERLOCK_EXTENSION_NAME, false);
	// LSFG frame generation only. PCSX2 targets Vulkan 1.1, where neither is core — the memory
	// model is 1.2 and nullDescriptor never became core at all — so both come in as extensions.
	m_optional_extensions.vk_khr_vulkan_memory_model = SupportsExtension(VK_KHR_VULKAN_MEMORY_MODEL_EXTENSION_NAME, false);
	m_optional_extensions.vk_ext_robustness2_null_descriptor = SupportsExtension(VK_EXT_ROBUSTNESS_2_EXTENSION_NAME, false);
	// LSFG's half-precision shaders, only while that option is on (the rest of the renderer has no
	// fp16), so it takes effect from the next device, which is the next game.
	m_optional_extensions.vk_khr_shader_float16_int8 =
		GSConfig.LsfgFp16 && SupportsExtension(VK_KHR_SHADER_FLOAT16_INT8_EXTENSION_NAME, false);

#ifdef __ANDROID__
	// Remote play hands its frames to the video encoder as AHardwareBuffers, so they never pass
	// through the CPU; without these extensions frames are read back instead. The foreign queue
	// family is what lets the encoder's GL take a frame over.
	// Both or neither: SupportsExtension enables what it finds, so asking for the two in a row
	// would enable the foreign queue family alone on a driver that lists it without the buffer one.
	const auto listed = [&available_extension_list](const char* name) {
		return std::any_of(available_extension_list.begin(), available_extension_list.end(),
			[name](const VkExtensionProperties& properties) { return !std::strcmp(name, properties.extensionName); });
	};
	m_optional_extensions.vk_android_external_memory_ahb =
		listed(VK_EXT_QUEUE_FAMILY_FOREIGN_EXTENSION_NAME) &&
		listed(VK_ANDROID_EXTERNAL_MEMORY_ANDROID_HARDWARE_BUFFER_EXTENSION_NAME) &&
		SupportsExtension(VK_EXT_QUEUE_FAMILY_FOREIGN_EXTENSION_NAME, false) &&
		SupportsExtension(VK_ANDROID_EXTERNAL_MEMORY_ANDROID_HARDWARE_BUFFER_EXTENSION_NAME, false);
	m_optional_extensions.vk_google_display_timing = SupportsExtension(VK_GOOGLE_DISPLAY_TIMING_EXTENSION_NAME, false);
#endif

	return true;
}

void GSDeviceVK::SelectDeviceFeatures()
{
	VkPhysicalDeviceFeatures available_features;
	vkGetPhysicalDeviceFeatures(m_physical_device, &available_features);

	// Enable the features we use.
	m_device_features.dualSrcBlend = available_features.dualSrcBlend;
	m_device_features.largePoints = available_features.largePoints;
	m_device_features.wideLines = available_features.wideLines;
	// Line-rule pipelines clamp depth (CreateTFXPipeline).
	m_device_features.depthClamp = available_features.depthClamp;
	m_device_features.fragmentStoresAndAtomics = available_features.fragmentStoresAndAtomics;
	m_device_features.textureCompressionBC = available_features.textureCompressionBC;
	// Enabled at logical-device creation, not merely queried: sampling an ASTC image
	// without the feature bit enabled is a validation error and undefined behaviour on
	// some drivers. SelectDeviceFeatures() runs before vkCreateDevice().
	m_device_features.textureCompressionASTC_LDR = available_features.textureCompressionASTC_LDR;
	m_device_features.geometryShader = available_features.geometryShader;
	m_device_features.pipelineStatisticsQuery = available_features.pipelineStatisticsQuery;
	// Pipelines with logicOpEnable need the feature enabled at device creation (GSAlphaBitLogicOp.h).
	m_device_features.logicOp = available_features.logicOp;
}

bool GSDeviceVK::CreateDevice(VkSurfaceKHR surface)
{
	u32 queue_family_count;
	vkGetPhysicalDeviceQueueFamilyProperties(m_physical_device, &queue_family_count, nullptr);
	if (queue_family_count == 0)
	{
		Console.Error("No queue families found on specified vulkan physical device.");
		return false;
	}

	std::vector<VkQueueFamilyProperties> queue_family_properties(queue_family_count);
	vkGetPhysicalDeviceQueueFamilyProperties(m_physical_device, &queue_family_count, queue_family_properties.data());
	DevCon.WriteLn("%u vulkan queue families", queue_family_count);

	// Find graphics and present queues.
	m_graphics_queue_family_index = queue_family_count;
	m_present_queue_family_index = queue_family_count;
	m_spin_queue_family_index = queue_family_count;
	u32 spin_queue_index = 0;
	for (uint32_t i = 0; i < queue_family_count; i++)
	{
		VkBool32 graphics_supported = queue_family_properties[i].queueFlags & VK_QUEUE_GRAPHICS_BIT;
		if (graphics_supported)
		{
			m_graphics_queue_family_index = i;
			// Quit now, no need for a present queue.
			if (!surface)
			{
				break;
			}
		}

		if (surface)
		{
			VkBool32 present_supported;
			VkResult res = vkGetPhysicalDeviceSurfaceSupportKHR(m_physical_device, i, surface, &present_supported);
			if (res != VK_SUCCESS)
			{
				LOG_VULKAN_ERROR(res, "vkGetPhysicalDeviceSurfaceSupportKHR failed: ");
				return false;
			}

			if (present_supported)
			{
				m_present_queue_family_index = i;
			}

			// Prefer one queue family index that does both graphics and present.
			if (graphics_supported && present_supported)
			{
				break;
			}
		}
	}
	// A device that presents but has no surface yet to ask presents from the graphics queue. On
	// Android every queue family can present, as the spec requires. VKSwapChain checks the queue
	// against the surface when one arrives.
	if (!surface && m_window_system.type != WindowInfo::Type::Surfaceless)
		m_present_queue_family_index = m_graphics_queue_family_index;
	for (uint32_t i = 0; i < queue_family_count; i++)
	{
		// Pick a queue for spinning
		if (!(queue_family_properties[i].queueFlags & VK_QUEUE_COMPUTE_BIT))
			continue; // We need compute
		if (queue_family_properties[i].timestampValidBits == 0)
			continue; // We need timing
		const bool queue_is_used = i == m_graphics_queue_family_index || i == m_present_queue_family_index;
		if (queue_is_used && m_spin_queue_family_index != queue_family_count)
			continue; // Found a non-graphics queue to use
		spin_queue_index = 0;
		m_spin_queue_family_index = i;
		if (queue_is_used && queue_family_properties[i].queueCount > 1)
			spin_queue_index = 1;
		if (!(queue_family_properties[i].queueFlags & VK_QUEUE_GRAPHICS_BIT))
			break; // Async compute queue, definitely pick this one
	}
	if (m_graphics_queue_family_index == queue_family_count)
	{
		Console.Error("VK: Failed to find an acceptable graphics queue.");
		return false;
	}
	if (surface != VK_NULL_HANDLE && m_present_queue_family_index == queue_family_count)
	{
		Console.Error("VK: Failed to find an acceptable present queue.");
		return false;
	}

	VkDeviceCreateInfo device_info = {};
	device_info.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
	device_info.pNext = nullptr;
	device_info.flags = 0;
	device_info.queueCreateInfoCount = 0;

	static constexpr float queue_priorities[] = {1.0f, 0.0f}; // Low priority for the spin queue
	std::array<VkDeviceQueueCreateInfo, 3> queue_infos;
	VkDeviceQueueCreateInfo& graphics_queue_info = queue_infos[device_info.queueCreateInfoCount++];
	graphics_queue_info.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
	graphics_queue_info.pNext = nullptr;
	graphics_queue_info.flags = 0;
	graphics_queue_info.queueFamilyIndex = m_graphics_queue_family_index;
	graphics_queue_info.queueCount = 1;
	graphics_queue_info.pQueuePriorities = queue_priorities;

	if (surface != VK_NULL_HANDLE && m_graphics_queue_family_index != m_present_queue_family_index)
	{
		VkDeviceQueueCreateInfo& present_queue_info = queue_infos[device_info.queueCreateInfoCount++];
		present_queue_info.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
		present_queue_info.pNext = nullptr;
		present_queue_info.flags = 0;
		present_queue_info.queueFamilyIndex = m_present_queue_family_index;
		present_queue_info.queueCount = 1;
		present_queue_info.pQueuePriorities = queue_priorities;
	}

	if (m_spin_queue_family_index == m_graphics_queue_family_index)
	{
		if (spin_queue_index != 0)
			graphics_queue_info.queueCount = 2;
	}
	else if (m_spin_queue_family_index == m_present_queue_family_index)
	{
		if (spin_queue_index != 0)
			queue_infos[1].queueCount = 2; // present queue
	}
	else if (m_spin_queue_family_index != queue_family_count)
	{
		VkDeviceQueueCreateInfo& spin_queue_info = queue_infos[device_info.queueCreateInfoCount++];
		spin_queue_info.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
		spin_queue_info.pNext = nullptr;
		spin_queue_info.flags = 0;
		spin_queue_info.queueFamilyIndex = m_spin_queue_family_index;
		spin_queue_info.queueCount = 1;
		spin_queue_info.pQueuePriorities = queue_priorities + 1;
	}

	device_info.pQueueCreateInfos = queue_infos.data();

	ExtensionList enabled_extensions;
	if (!SelectDeviceExtensions(&enabled_extensions))
		return false;
	m_enabled_device_extensions.assign(enabled_extensions.begin(), enabled_extensions.end());

	device_info.enabledExtensionCount = static_cast<uint32_t>(enabled_extensions.size());
	device_info.ppEnabledExtensionNames = enabled_extensions.data();

	SelectDeviceFeatures();
	device_info.pEnabledFeatures = &m_device_features;

	// provoking vertex
	VkPhysicalDeviceProvokingVertexFeaturesEXT provoking_vertex_feature = {
		VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROVOKING_VERTEX_FEATURES_EXT};
	VkPhysicalDeviceRasterizationOrderAttachmentAccessFeaturesEXT rasterization_order_access_feature = {
		VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RASTERIZATION_ORDER_ATTACHMENT_ACCESS_FEATURES_EXT};
	VkPhysicalDeviceLineRasterizationFeaturesEXT line_rasterization_feature = {
		VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_LINE_RASTERIZATION_FEATURES_EXT};
	VkPhysicalDeviceAttachmentFeedbackLoopLayoutFeaturesEXT attachment_feedback_loop_feature = {
		VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ATTACHMENT_FEEDBACK_LOOP_LAYOUT_FEATURES_EXT};
	VkPhysicalDeviceAttachmentFeedbackLoopDynamicStateFeaturesEXT attachment_feedback_loop_dynamic_feature = {
		VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ATTACHMENT_FEEDBACK_LOOP_DYNAMIC_STATE_FEATURES_EXT};
	// VK_EXT_swapchain_maintenance1 types/enums are aliases of VK_KHR_swapchain_maintenance1 types/enums.
	VkPhysicalDeviceSwapchainMaintenance1FeaturesKHR swapchain_maintenance1_feature = {
		VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SWAPCHAIN_MAINTENANCE_1_FEATURES_KHR};
	VkPhysicalDeviceFragmentShaderInterlockFeaturesEXT fragment_shader_interlock_ext_feature = {
		VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADER_INTERLOCK_FEATURES_EXT};
	VkPhysicalDeviceVulkanMemoryModelFeatures vulkan_memory_model_feature = {
		VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_MEMORY_MODEL_FEATURES};
	VkPhysicalDeviceRobustness2FeaturesEXT robustness2_feature = {
		VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_EXT};
	VkPhysicalDeviceShaderFloat16Int8FeaturesKHR float16_int8_feature = {
		VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES_KHR};
	VkPhysicalDeviceFaultFeaturesEXT device_fault_feature = {
		VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FAULT_FEATURES_EXT};
	VkPhysicalDeviceImageCompressionControlFeaturesEXT image_compression_control_feature = {
		VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_COMPRESSION_CONTROL_FEATURES_EXT};
	VkPhysicalDeviceDescriptorIndexingFeaturesEXT descriptor_indexing_feature = {
		VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES_EXT};
	VkPhysicalDeviceHostQueryResetFeaturesEXT host_query_reset_feature = {
		VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_HOST_QUERY_RESET_FEATURES_EXT};

	// An advertised EXTENSION does not guarantee its FEATURE bit, and asking for a feature the
	// driver does not have fails vkCreateDevice outright with VK_ERROR_FEATURE_NOT_PRESENT —
	// killing Vulkan entirely instead of quietly doing without one optional nicety. PowerVR
	// BXM-8-256 does exactly this: it exposes the extensions below, reports at least one of their
	// features as false, and the renderer then refuses to start at all with "Failed to create
	// render device".
	//
	// So probe every feature we are about to request, and drop the ones that are not really there.
	// This is the only check: a feature requested below needs its struct here. The structs start
	// zeroed because Adreno's proprietary driver lists VK_EXT_swapchain_maintenance1 but does not know
	// its feature struct ("Unknown struct with type 0x3b9efc38" in logcat) and never writes it.
	{
		VkPhysicalDeviceProvokingVertexFeaturesEXT probe_pv = {
			VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROVOKING_VERTEX_FEATURES_EXT};
		VkPhysicalDeviceLineRasterizationFeaturesEXT probe_line = {
			VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_LINE_RASTERIZATION_FEATURES_EXT};
		VkPhysicalDeviceRasterizationOrderAttachmentAccessFeaturesEXT probe_roaa = {
			VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RASTERIZATION_ORDER_ATTACHMENT_ACCESS_FEATURES_EXT};
		VkPhysicalDeviceAttachmentFeedbackLoopLayoutFeaturesEXT probe_afl = {
			VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ATTACHMENT_FEEDBACK_LOOP_LAYOUT_FEATURES_EXT};
		VkPhysicalDeviceAttachmentFeedbackLoopDynamicStateFeaturesEXT probe_afl_dynamic = {
			VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ATTACHMENT_FEEDBACK_LOOP_DYNAMIC_STATE_FEATURES_EXT};
		VkPhysicalDeviceSwapchainMaintenance1FeaturesKHR probe_sm1 = {
			VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SWAPCHAIN_MAINTENANCE_1_FEATURES_KHR};
		VkPhysicalDeviceFragmentShaderInterlockFeaturesEXT probe_fsi = {
			VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADER_INTERLOCK_FEATURES_EXT};
		VkPhysicalDeviceVulkanMemoryModelFeatures probe_vmm = {
			VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_MEMORY_MODEL_FEATURES};
		VkPhysicalDeviceRobustness2FeaturesEXT probe_r2 = {
			VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_EXT};
		VkPhysicalDeviceShaderFloat16Int8FeaturesKHR probe_f16 = {
			VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES_KHR};
		VkPhysicalDeviceFaultFeaturesEXT probe_fault = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FAULT_FEATURES_EXT};
		VkPhysicalDeviceImageCompressionControlFeaturesEXT probe_icc = {
			VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_COMPRESSION_CONTROL_FEATURES_EXT};
		VkPhysicalDeviceDescriptorIndexingFeaturesEXT probe_di = {
			VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES_EXT};
		VkPhysicalDeviceHostQueryResetFeaturesEXT probe_hqr = {
			VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_HOST_QUERY_RESET_FEATURES_EXT};

		// Only chain what we would actually enable: querying a struct whose extension is absent is
		// not something the spec promises anything about.
		VkPhysicalDeviceFeatures2 probe = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
		if (m_optional_extensions.vk_ext_provoking_vertex)
			Vulkan::AddPointerToChain(&probe, &probe_pv);
		if (m_optional_extensions.vk_ext_line_rasterization)
			Vulkan::AddPointerToChain(&probe, &probe_line);
		if (m_optional_extensions.vk_ext_rasterization_order_attachment_access)
			Vulkan::AddPointerToChain(&probe, &probe_roaa);
		if (m_optional_extensions.vk_ext_attachment_feedback_loop_layout)
			Vulkan::AddPointerToChain(&probe, &probe_afl);
		if (m_optional_extensions.vk_ext_attachment_feedback_loop_dynamic_state)
			Vulkan::AddPointerToChain(&probe, &probe_afl_dynamic);
		if (m_optional_extensions.vk_swapchain_maintenance1)
			Vulkan::AddPointerToChain(&probe, &probe_sm1);
		if (m_optional_extensions.vk_ext_fragment_shader_interlock)
			Vulkan::AddPointerToChain(&probe, &probe_fsi);
		if (m_optional_extensions.vk_khr_vulkan_memory_model)
			Vulkan::AddPointerToChain(&probe, &probe_vmm);
		if (m_optional_extensions.vk_ext_robustness2_null_descriptor)
			Vulkan::AddPointerToChain(&probe, &probe_r2);
		if (m_optional_extensions.vk_khr_shader_float16_int8)
			Vulkan::AddPointerToChain(&probe, &probe_f16);
		if (m_optional_extensions.vk_ext_device_fault)
			Vulkan::AddPointerToChain(&probe, &probe_fault);
		if (m_optional_extensions.vk_ext_image_compression_control)
			Vulkan::AddPointerToChain(&probe, &probe_icc);
		if (m_optional_extensions.vk_ext_descriptor_indexing)
			Vulkan::AddPointerToChain(&probe, &probe_di);
		if (m_optional_extensions.vk_ext_host_query_reset)
			Vulkan::AddPointerToChain(&probe, &probe_hqr);
		vkGetPhysicalDeviceFeatures2(m_physical_device, &probe);

		// Returns the flag rather than taking it by reference: m_optional_extensions members are
		// bit-fields, which cannot bind to bool&.
		const auto keep = [](const char* name, bool advertised, bool supported) -> bool {
			if (advertised && !supported)
			{
				// Logged, because "Vulkan works but this one thing is off" is a very different
				// bug report from "Vulkan does not start", and the next person needs to know
				// which feature the driver advertised without supporting.
				Console.Warning(fmt::format(
					"VK: {} advertised but its feature is unsupported — not requesting it.", name));
				return false;
			}
			return advertised;
		};
		m_optional_extensions.vk_ext_provoking_vertex = keep("VK_EXT_provoking_vertex",
			m_optional_extensions.vk_ext_provoking_vertex, probe_pv.provokingVertexLast == VK_TRUE);
		m_optional_extensions.vk_ext_line_rasterization = keep("VK_EXT_line_rasterization",
			m_optional_extensions.vk_ext_line_rasterization, probe_line.bresenhamLines == VK_TRUE);
		m_optional_extensions.vk_ext_rasterization_order_attachment_access =
			keep("VK_EXT_rasterization_order_attachment_access",
				m_optional_extensions.vk_ext_rasterization_order_attachment_access,
				probe_roaa.rasterizationOrderColorAttachmentAccess == VK_TRUE);
		m_optional_extensions.vk_ext_attachment_feedback_loop_layout =
			keep("VK_EXT_attachment_feedback_loop_layout",
				m_optional_extensions.vk_ext_attachment_feedback_loop_layout,
				probe_afl.attachmentFeedbackLoopLayout == VK_TRUE);
		m_optional_extensions.vk_ext_attachment_feedback_loop_dynamic_state =
			keep("VK_EXT_attachment_feedback_loop_dynamic_state",
				m_optional_extensions.vk_ext_attachment_feedback_loop_dynamic_state,
				probe_afl_dynamic.attachmentFeedbackLoopDynamicState == VK_TRUE);
		// The per-draw declaration has nothing to declare without the layout.
		m_optional_extensions.vk_ext_attachment_feedback_loop_dynamic_state &=
			m_optional_extensions.vk_ext_attachment_feedback_loop_layout;
		m_optional_extensions.vk_swapchain_maintenance1 = keep("VK_EXT_swapchain_maintenance1",
			m_optional_extensions.vk_swapchain_maintenance1, probe_sm1.swapchainMaintenance1 == VK_TRUE);
		m_optional_extensions.vk_ext_fragment_shader_interlock = keep("VK_EXT_fragment_shader_interlock",
			m_optional_extensions.vk_ext_fragment_shader_interlock,
			probe_fsi.fragmentShaderPixelInterlock == VK_TRUE);
		m_optional_extensions.vk_khr_vulkan_memory_model = keep("VK_KHR_vulkan_memory_model",
			m_optional_extensions.vk_khr_vulkan_memory_model, probe_vmm.vulkanMemoryModel == VK_TRUE);
		// The FEATURE we want is nullDescriptor specifically. VK_EXT_robustness2 also carries
		// robustBufferAccess2/robustImageAccess2, which cost performance and which nothing here
		// needs — they are deliberately left VK_FALSE below.
		m_optional_extensions.vk_ext_robustness2_null_descriptor = keep("VK_EXT_robustness2 (nullDescriptor)",
			m_optional_extensions.vk_ext_robustness2_null_descriptor, probe_r2.nullDescriptor == VK_TRUE);
		m_optional_extensions.vk_ext_device_fault = keep("VK_EXT_device_fault",
			m_optional_extensions.vk_ext_device_fault, probe_fault.deviceFault == VK_TRUE);
		m_optional_extensions.vk_ext_image_compression_control = keep("VK_EXT_image_compression_control",
			m_optional_extensions.vk_ext_image_compression_control, probe_icc.imageCompressionControl == VK_TRUE);
		m_optional_extensions.vk_khr_shader_float16_int8 = keep("VK_KHR_shader_float16_int8 (shaderFloat16)",
			m_optional_extensions.vk_khr_shader_float16_int8, probe_f16.shaderFloat16 == VK_TRUE);
		m_optional_extensions.vk_ext_descriptor_indexing = keep("VK_EXT_descriptor_indexing (run program features)",
			m_optional_extensions.vk_ext_descriptor_indexing,
			probe_di.shaderSampledImageArrayNonUniformIndexing == VK_TRUE && probe_di.runtimeDescriptorArray == VK_TRUE &&
				probe_di.descriptorBindingPartiallyBound == VK_TRUE);
		m_optional_extensions.vk_ext_host_query_reset = keep("VK_EXT_host_query_reset",
			m_optional_extensions.vk_ext_host_query_reset, probe_hqr.hostQueryReset == VK_TRUE);

		// Depth ROAA is an optional sub-feature: a driver can offer the extension and colour
		// access yet not depth.
		m_optional_extensions.vk_ext_roaa_depth =
			m_optional_extensions.vk_ext_rasterization_order_attachment_access &&
			probe_roaa.rasterizationOrderDepthAttachmentAccess == VK_TRUE;
	}

	if (m_optional_extensions.vk_ext_provoking_vertex)
	{
		provoking_vertex_feature.provokingVertexLast = VK_TRUE;
		Vulkan::AddPointerToChain(&device_info, &provoking_vertex_feature);
	}
	if (m_optional_extensions.vk_ext_line_rasterization)
	{
		line_rasterization_feature.bresenhamLines = VK_TRUE;
		Vulkan::AddPointerToChain(&device_info, &line_rasterization_feature);
	}
	if (m_optional_extensions.vk_ext_rasterization_order_attachment_access)
	{
		rasterization_order_access_feature.rasterizationOrderColorAttachmentAccess = VK_TRUE;
		if (m_optional_extensions.vk_ext_roaa_depth)
			rasterization_order_access_feature.rasterizationOrderDepthAttachmentAccess = VK_TRUE;
		Vulkan::AddPointerToChain(&device_info, &rasterization_order_access_feature);
	}
	if (m_optional_extensions.vk_ext_attachment_feedback_loop_layout)
	{
		attachment_feedback_loop_feature.attachmentFeedbackLoopLayout = VK_TRUE;
		Vulkan::AddPointerToChain(&device_info, &attachment_feedback_loop_feature);
	}
	if (m_optional_extensions.vk_ext_attachment_feedback_loop_dynamic_state)
	{
		attachment_feedback_loop_dynamic_feature.attachmentFeedbackLoopDynamicState = VK_TRUE;
		Vulkan::AddPointerToChain(&device_info, &attachment_feedback_loop_dynamic_feature);
	}
	if (m_optional_extensions.vk_swapchain_maintenance1)
	{
		swapchain_maintenance1_feature.swapchainMaintenance1 = VK_TRUE;
		Vulkan::AddPointerToChain(&device_info, &swapchain_maintenance1_feature);
	}
	if (m_optional_extensions.vk_ext_fragment_shader_interlock)
	{
		fragment_shader_interlock_ext_feature.fragmentShaderPixelInterlock = VK_TRUE;
		Vulkan::AddPointerToChain(&device_info, &fragment_shader_interlock_ext_feature);
	}
	if (m_optional_extensions.vk_khr_vulkan_memory_model)
	{
		vulkan_memory_model_feature.vulkanMemoryModel = VK_TRUE;
		Vulkan::AddPointerToChain(&device_info, &vulkan_memory_model_feature);
	}
	if (m_optional_extensions.vk_ext_robustness2_null_descriptor)
	{
		// nullDescriptor ONLY — see the note by the probe above.
		robustness2_feature.nullDescriptor = VK_TRUE;
		Vulkan::AddPointerToChain(&device_info, &robustness2_feature);
	}
	if (m_optional_extensions.vk_ext_device_fault)
	{
		device_fault_feature.deviceFault = VK_TRUE;
		Vulkan::AddPointerToChain(&device_info, &device_fault_feature);
	}
	if (m_optional_extensions.vk_ext_image_compression_control)
	{
		image_compression_control_feature.imageCompressionControl = VK_TRUE;
		Vulkan::AddPointerToChain(&device_info, &image_compression_control_feature);
	}
	if (m_optional_extensions.vk_khr_shader_float16_int8)
	{
		// shaderFloat16 only; shaderInt8 is nothing we use.
		float16_int8_feature.shaderFloat16 = VK_TRUE;
		Vulkan::AddPointerToChain(&device_info, &float16_int8_feature);
	}
	if (m_optional_extensions.vk_ext_descriptor_indexing)
	{
		descriptor_indexing_feature.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;
		descriptor_indexing_feature.runtimeDescriptorArray = VK_TRUE;
		descriptor_indexing_feature.descriptorBindingPartiallyBound = VK_TRUE;
		Vulkan::AddPointerToChain(&device_info, &descriptor_indexing_feature);
	}
	if (m_optional_extensions.vk_ext_host_query_reset)
	{
		host_query_reset_feature.hostQueryReset = VK_TRUE;
		Vulkan::AddPointerToChain(&device_info, &host_query_reset_feature);
	}

	VkResult res = vkCreateDevice(m_physical_device, &device_info, nullptr, &m_device);
	if (res != VK_SUCCESS)
	{
		LOG_VULKAN_ERROR(res, "vkCreateDevice failed: ");
		return false;
	}
	// And whatever the driver loads for a device.
	ModuleMap::Refresh();

	// With the device created, we can fill the remaining entry points.
	if (!Vulkan::LoadVulkanDeviceFunctions(m_device, !m_window_system.device.empty()))
		return false;
	if (!vkResetQueryPoolEXT)
		m_optional_extensions.vk_ext_host_query_reset = false;

	// Grab the graphics and present queues.
	vkGetDeviceQueue(m_device, m_graphics_queue_family_index, 0, &m_graphics_queue);
	if (m_window_system.type != WindowInfo::Type::Surfaceless)
		vkGetDeviceQueue(m_device, m_present_queue_family_index, 0, &m_present_queue);
	m_spinning_supported = m_spin_queue_family_index != queue_family_count &&
	                       queue_family_properties[m_graphics_queue_family_index].timestampValidBits > 0 &&
	                       m_device_properties.limits.timestampPeriod > 0;
	m_spin_queue_is_graphics_queue =
		m_spin_queue_family_index == m_graphics_queue_family_index && spin_queue_index == 0;

	m_gpu_timing_supported = (m_device_properties.limits.timestampComputeAndGraphics != 0 &&
							  queue_family_properties[m_graphics_queue_family_index].timestampValidBits > 0 &&
							  m_device_properties.limits.timestampPeriod > 0);
	DevCon.WriteLn("GPU timing is %s (TS=%u TS valid bits=%u, TS period=%f)",
		m_gpu_timing_supported ? "supported" : "not supported",
		static_cast<u32>(m_device_properties.limits.timestampComputeAndGraphics),
		queue_family_properties[m_graphics_queue_family_index].timestampValidBits,
		m_device_properties.limits.timestampPeriod);

	m_gpu_pipeline_statistics_supported = (m_device_features.pipelineStatisticsQuery != 0);
	DevCon.WriteLn("GPU pipeline statistics is %s", m_gpu_pipeline_statistics_supported ? "supported" : "not supported");

	ProcessDeviceExtensions();

#if defined(__ANDROID__)
	// Without GPU time the statistic reads nothing, and the auto-tuner judges the GPU by what waits for it.
	if (m_device_rules.broken_timestamp_queries)
	{
		Console.WriteLn("Mali-G615: GPU timing is off with this driver.");
		m_gpu_timing_supported = false;
	}
#endif
	if (m_device_rules.skip_readback_spin)
		m_spinning_supported = false;

	if (m_spinning_supported)
	{
		vkGetDeviceQueue(m_device, m_spin_queue_family_index, spin_queue_index, &m_spin_queue);

		m_spin_timestamp_scale = m_device_properties.limits.timestampPeriod;
		if (m_optional_extensions.vk_calibrated_timestamps)
		{
#ifdef _WIN32
			LARGE_INTEGER Freq;
			QueryPerformanceFrequency(&Freq);
			m_queryperfcounter_to_ns = 1000000000.0 / static_cast<double>(Freq.QuadPart);
#endif
			CalibrateSpinTimestamp();
		}
	}

	return true;
}

void GSDeviceVK::ProcessDeviceExtensions()
{
	VkPhysicalDeviceProperties2 properties2 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};

	if (m_optional_extensions.vk_khr_driver_properties)
	{
		m_device_driver_properties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES;
		Vulkan::AddPointerToChain(&properties2, &m_device_driver_properties);
	}

	VkPhysicalDevicePushDescriptorPropertiesKHR push_descriptor_properties = {
		VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PUSH_DESCRIPTOR_PROPERTIES_KHR};
	if (m_optional_extensions.vk_khr_push_descriptor)
		Vulkan::AddPointerToChain(&properties2, &push_descriptor_properties);

	// query
	vkGetPhysicalDeviceProperties2(m_physical_device, &properties2);
	// The properties struct is chained only when the extension is enabled; without it the device has
	// no push descriptors to count.
	ResolveDeviceIdentity(
		m_optional_extensions.vk_khr_push_descriptor ? push_descriptor_properties.maxPushDescriptors : 0);

	// Mali r44p1 loses the device under an in-pass self-read. This alone does not avoid it: the
	// driver-bug database also puts r44p1 on the render-target copy road.
	// Imagination's driver and V3DV: the self-read goes through a subpass input attachment instead of the
	// feedback-loop layout, so it stays in tile memory (see VulkanDeviceRules).
	if (m_device_rules.avoid_feedback_loop_layout)
	{
		if (m_device_rules.ordered_input_attachment_read)
			Console.WriteLn("%s: not using the attachment-feedback-loop layout; the in-pass self-read uses a "
							"subpass input attachment.", IsDevicePowerVR() ? "PowerVR" : "V3DV");
		else
			Console.WriteLn("Mali r44p1: disabling attachment-feedback-loop blend path (DEVICE_LOST workaround).");
		m_optional_extensions.vk_ext_attachment_feedback_loop_layout = false;
		m_optional_extensions.vk_ext_attachment_feedback_loop_dynamic_state = false;
	}

	// The rule resolver exempts malisx2 from the Mali avoid at the descriptor count checked below.
	static_assert(NUM_TFX_TEXTURES == VULKAN_PUSH_DESCRIPTORS_REQUIRED);

	// Decide whether to bind textures via VK_KHR_push_descriptor. It's optional
	// now — when it's absent (some Mali, e.g. Mali-G52), unusable, or known-buggy
	// we fall back to per-frame allocated descriptor sets so Vulkan still runs.
	m_use_push_descriptors = m_optional_extensions.vk_khr_push_descriptor;
	if (m_use_push_descriptors && push_descriptor_properties.maxPushDescriptors < NUM_TFX_TEXTURES)
	{
		Console.Warning("VK: maxPushDescriptors (%u) below required (%u) - using descriptor-set fallback.",
			push_descriptor_properties.maxPushDescriptors, NUM_TFX_TEXTURES);
		m_use_push_descriptors = false;
	}
	// Arm's Mali blob crashes in vkCmdPushDescriptorSetKHR even where it advertises the extension, and
	// an Adreno driver other than Qualcomm's or Turnip is untested with it. PanVK and malisx2 aren't the
	// blob and are exempt.
	if (m_use_push_descriptors && m_device_rules.avoid_push_descriptors)
		m_use_push_descriptors = false;
	if (!m_use_push_descriptors)
		Console.Warning("VK: Using non-push-descriptor texture binding fallback.");

	// Qualcomm's Adreno driver selects the wrong provoking vertex, so GSRendererHW's software
	// provoking-vertex-first path runs instead. Turnip keeps the extension.
	if (m_optional_extensions.vk_ext_provoking_vertex && m_device_rules.broken_provoking_vertex)
		m_optional_extensions.vk_ext_provoking_vertex = false;

	// gsrunner -no-provoking-vertex: the same outcome on a device that has the extension.
	if (m_optional_extensions.vk_ext_provoking_vertex && g_gs_measurement_overrides.no_provoking_vertex)
		m_optional_extensions.vk_ext_provoking_vertex = false;

	// Calibrated timestamps: the entry points of whichever name was enabled, the device time domain,
	// and a host time domain GetCPUTimestamp reads.
	const bool calibrated_is_khr = m_optional_extensions.vk_calibrated_timestamps_is_khr;
	const PFN_vkGetPhysicalDeviceCalibrateableTimeDomainsKHR get_time_domains = calibrated_is_khr ?
		vkGetPhysicalDeviceCalibrateableTimeDomainsKHR : vkGetPhysicalDeviceCalibrateableTimeDomainsEXT;
	m_get_calibrated_timestamps = calibrated_is_khr ? vkGetCalibratedTimestampsKHR : vkGetCalibratedTimestampsEXT;
	if (m_optional_extensions.vk_calibrated_timestamps && (!get_time_domains || !m_get_calibrated_timestamps))
	{
		Console.Warning("VK: VK_%s_calibrated_timestamps is enabled but its entry points did not load.",
			calibrated_is_khr ? "KHR" : "EXT");
		m_optional_extensions.vk_calibrated_timestamps = false;
	}
	if (m_optional_extensions.vk_calibrated_timestamps)
	{
		u32 count = 0;
		get_time_domains(m_physical_device, &count, nullptr);
		std::unique_ptr<VkTimeDomainKHR[]> time_domains = std::make_unique<VkTimeDomainKHR[]>(count);
		get_time_domains(m_physical_device, &count, time_domains.get());
		const VkTimeDomainKHR* begin = &time_domains[0];
		const VkTimeDomainKHR* end = &time_domains[count];
		if (std::find(begin, end, VK_TIME_DOMAIN_DEVICE_KHR) == end)
			m_optional_extensions.vk_calibrated_timestamps = false;
		VkTimeDomainKHR preferred_types[] = {
#ifdef _WIN32
			VK_TIME_DOMAIN_QUERY_PERFORMANCE_COUNTER_KHR,
#else
#ifdef CLOCK_MONOTONIC_RAW
			VK_TIME_DOMAIN_CLOCK_MONOTONIC_RAW_KHR,
#endif
			VK_TIME_DOMAIN_CLOCK_MONOTONIC_KHR,
#endif
		};
		m_calibrated_timestamp_type = VK_TIME_DOMAIN_DEVICE_KHR;
		for (VkTimeDomainKHR type : preferred_types)
		{
			if (std::find(begin, end, type) != end)
			{
				m_calibrated_timestamp_type = type;
				break;
			}
		}
		if (m_calibrated_timestamp_type == VK_TIME_DOMAIN_DEVICE_KHR)
			m_optional_extensions.vk_calibrated_timestamps = false;
	}

	Console.WriteLn(
		"VK_EXT_provoking_vertex is %s", m_optional_extensions.vk_ext_provoking_vertex ? "supported" : "NOT supported");
	Console.WriteLn(
		"VK_EXT_memory_budget is %s", m_optional_extensions.vk_ext_memory_budget ? "supported" : "NOT supported");
	Console.WriteLn("VK_%s_calibrated_timestamps is %s",
		m_optional_extensions.vk_calibrated_timestamps_is_khr ? "KHR" : "EXT",
		m_optional_extensions.vk_calibrated_timestamps ? "supported" : "NOT supported");
	Console.WriteLn("VK_EXT_rasterization_order_attachment_access is %s",
		m_optional_extensions.vk_ext_rasterization_order_attachment_access ? "supported" : "NOT supported");
	Console.WriteLn("VK_%s_swapchain_maintenance1 is %s",
		m_optional_extensions.vk_swapchain_maintenance1_is_khr ? "KHR" : "EXT",
		m_optional_extensions.vk_swapchain_maintenance1 ? "supported" : "NOT supported");
	Console.WriteLn("VK_EXT_full_screen_exclusive is %s",
		m_optional_extensions.vk_ext_full_screen_exclusive ? "supported" : "NOT supported");
	Console.WriteLn("VK_KHR_driver_properties is %s",
		m_optional_extensions.vk_khr_driver_properties ? "supported" : "NOT supported");
	Console.WriteLn("VK_EXT_attachment_feedback_loop_layout is %s",
		m_optional_extensions.vk_ext_attachment_feedback_loop_layout ? "supported" : "NOT supported");
	Console.WriteLn("VK_EXT_fragment_shader_interlock is %s",
		m_optional_extensions.vk_ext_fragment_shader_interlock ? "supported" : "NOT supported");
}

void GSDeviceVK::ResolveDeviceIdentity(u32 max_push_descriptors)
{
	// The driver context feeds the driver-bug database, ported from sashkinbro/EmuCoreX with his
	// approval. Needs m_device_driver_properties, so it runs as soon as ProcessDeviceExtensions has them.
	// Resolved on every platform: the driver-bug database is keyed on the driver, and Turnip on an
	// ARM Linux handheld is the same driver as Turnip on a phone. Resolution is pure data;
	// PublishGPUProfile hands it to the device, and the rules act only where they are queried.
	MobileDriverContext driver_context;
	driver_context.api = MobileGpuApi::Vulkan;
	driver_context.vendor_id = m_device_properties.vendorID;
	driver_context.device_id = m_device_properties.deviceID;
	driver_context.driver_version = m_device_properties.driverVersion;
	driver_context.api_version = m_device_properties.apiVersion;
	driver_context.max_draw_indirect_count = m_device_properties.limits.maxDrawIndirectCount;
	// The extension with its colour feature (CreateDevice's probe). Rows written for Arm's blob read
	// this to decide whether to leave a malisx2 build alone.
	driver_context.roaa_color_access = m_optional_extensions.vk_ext_rasterization_order_attachment_access;
	driver_context.max_push_descriptors = max_push_descriptors;
	driver_context.host_query_reset = m_optional_extensions.vk_ext_host_query_reset;
	if (m_optional_extensions.vk_khr_driver_properties)
	{
		driver_context.driver_id = static_cast<u32>(m_device_driver_properties.driverID);
		driver_context.driver_name = m_device_driver_properties.driverName;
		driver_context.driver_info = m_device_driver_properties.driverInfo;
	}
	m_gpu_profile = GpuProfileDetector::Resolve(
		GSConfig.AndroidGpuProfileOverride, std::string_view(), m_device_properties.deviceName,
		driver_context);
	m_device_rules =
		GpuProfileDetector::ResolveVulkanDeviceRules(m_gpu_profile, driver_context, m_device_properties.deviceName);
}

VmaAllocator GSDeviceVK::GetUploadGrowthAllocator()
{
	// Only the GS thread calls this. The worker can allocate the next ring while the GS
	// thread flushes or retires the previous one, so keep VMA locking on for this allocator.
	if (!m_upload_growth_allocator)
		CreateAllocator(&m_upload_growth_allocator);
	return m_upload_growth_allocator;
}

bool GSDeviceVK::CreateAllocator(VmaAllocator* allocator)
{
	VmaAllocatorCreateInfo ci = {};
	ci.vulkanApiVersion = VK_API_VERSION_1_1;
	if (allocator == &m_allocator)
		ci.flags = VMA_ALLOCATOR_CREATE_EXTERNALLY_SYNCHRONIZED_BIT;
	ci.physicalDevice = m_physical_device;
	ci.device = m_device;
	ci.instance = m_instance;

	if (m_optional_extensions.vk_ext_memory_budget)
		ci.flags |= VMA_ALLOCATOR_CREATE_EXT_MEMORY_BUDGET_BIT;

	// The GS thread waits while the driver takes a block, because the kernel clears it first: 0.3 ms a megabyte on an
	// Adreno 613. VMA's own size is 256 MB, a stop of five fields; 32 MB take less than one. What is larger than half a
	// block gets memory of its own.
	ci.preferredLargeHeapBlockSize = 32 * 1024 * 1024;

	// Limit usage of the DEVICE_LOCAL upload heap when we're using a debug device.
	// On NVIDIA drivers, it results in frequently running out of device memory when trying to
	// play back captures in RenderDoc, making life very painful. Re-BAR GPUs should be fine.
	constexpr VkDeviceSize UPLOAD_HEAP_SIZE_THRESHOLD = 512 * 1024 * 1024;
	constexpr VkMemoryPropertyFlags UPLOAD_HEAP_PROPERTIES =
		VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
	std::array<VkDeviceSize, VK_MAX_MEMORY_HEAPS> heap_size_limits;
	if (GSConfig.UseDebugDevice)
	{
		VkPhysicalDeviceMemoryProperties memory_properties;
		vkGetPhysicalDeviceMemoryProperties(m_physical_device, &memory_properties);

		bool has_upload_heap = false;
		heap_size_limits.fill(VK_WHOLE_SIZE);
		for (u32 i = 0; i < memory_properties.memoryTypeCount; i++)
		{
			// Look for any memory types which are upload-like.
			const VkMemoryType& type = memory_properties.memoryTypes[i];
			if ((type.propertyFlags & UPLOAD_HEAP_PROPERTIES) != UPLOAD_HEAP_PROPERTIES)
				continue;

			const VkMemoryHeap& heap = memory_properties.memoryHeaps[type.heapIndex];
			if (heap.size >= UPLOAD_HEAP_SIZE_THRESHOLD)
				continue;

			if (heap_size_limits[type.heapIndex] == VK_WHOLE_SIZE)
			{
				Console.Warning("VK: Disabling allocation from upload heap #%u (%.2f MB) due to debug device.",
					type.heapIndex, static_cast<float>(heap.size) / 1048576.0f);
				heap_size_limits[type.heapIndex] = 0;
				has_upload_heap = true;
			}
		}

		if (has_upload_heap)
			ci.pHeapSizeLimit = heap_size_limits.data();
	}

	VkResult res = vmaCreateAllocator(&ci, allocator);
	if (res != VK_SUCCESS)
	{
		LOG_VULKAN_ERROR(res, "vmaCreateAllocator failed: ");
		return false;
	}

	return true;
}

bool GSDeviceVK::CreateCommandBuffers(bool expand)
{
	VkResult res;
	const u32 end = expand ? NUM_COMMAND_BUFFERS : DEFAULT_COMMAND_BUFFERS;
	for (u32 frame_index = expand ? DEFAULT_COMMAND_BUFFERS : 0; frame_index < end; ++frame_index)
	{
		FrameResources& resources = m_frame_resources[frame_index];

		VkCommandPoolCreateInfo pool_info = {
			VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, 0, m_graphics_queue_family_index};
		res = vkCreateCommandPool(m_device, &pool_info, nullptr, &resources.command_pool);
		if (res != VK_SUCCESS)
		{
			resources.command_pool = VK_NULL_HANDLE;
			LOG_VULKAN_ERROR(res, "vkCreateCommandPool failed: ");
			return false;
		}
		Vulkan::SetObjectName(m_device, resources.command_pool, "Frame Command Pool %u", frame_index);

		VkCommandBufferAllocateInfo buffer_info = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr,
			resources.command_pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY,
			static_cast<u32>(resources.command_buffers.size())};

		res = vkAllocateCommandBuffers(m_device, &buffer_info, resources.command_buffers.data());
		if (res != VK_SUCCESS)
		{
			LOG_VULKAN_ERROR(res, "vkAllocateCommandBuffers failed: ");
			return false;
		}
		for (u32 i = 0; i < resources.command_buffers.size(); i++)
		{
			Vulkan::SetObjectName(m_device, resources.command_buffers[i], "Frame %u %sCommand Buffer", frame_index,
				(i == 0 || i == 3) ? "Init" : (i == 2) ? "Present " : "");
		}

		VkFenceCreateInfo fence_info = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, nullptr, VK_FENCE_CREATE_SIGNALED_BIT};

		res = vkCreateFence(m_device, &fence_info, nullptr, &resources.fence);
		if (res != VK_SUCCESS)
		{
			resources.fence = VK_NULL_HANDLE;
			LOG_VULKAN_ERROR(res, "vkCreateFence failed: ");
			return false;
		}
		Vulkan::SetObjectName(m_device, resources.fence, "Frame Fence %u", frame_index);

		// The frame's descriptor pools are NOT created here. They are a chain grown on demand by
		// AllocateDescriptorSetFromFramePool, so a device that never allocates from it never has
		// one, and a device that needs a thousand sets gets a thousand sets.
	}

	if (!expand)
		ActivateCommandBuffer(0);
	return true;
}

bool GSDeviceVK::CreateGlobalDescriptorPool()
{
	// The TFX UBO set holds two dynamic uniform buffers and up to two storage buffers, and up to
	// MAX_TFX_UBO_DESCRIPTOR_SETS of it coexist while the vertex ring grows; the extra storage
	// buffer is the spin set's.
	static constexpr const VkDescriptorPoolSize pool_sizes[] = {
		{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 2 * MAX_TFX_UBO_DESCRIPTOR_SETS},
		{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2 * MAX_TFX_UBO_DESCRIPTOR_SETS + 1},
	};

	VkDescriptorPoolCreateInfo pool_create_info = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr,
		VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT,
		1024, // TODO: tweak this
		static_cast<u32>(std::size(pool_sizes)), pool_sizes};

	VkResult res = vkCreateDescriptorPool(m_device, &pool_create_info, nullptr, &m_global_descriptor_pool);
	if (res != VK_SUCCESS)
	{
		LOG_VULKAN_ERROR(res, "vkCreateDescriptorPool failed: ");
		return false;
	}
	Vulkan::SetObjectName(m_device, m_global_descriptor_pool, "Global Descriptor Pool");

	if (m_gpu_timing_supported)
	{
		const VkQueryPoolCreateInfo query_create_info = {
			VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, nullptr, 0, VK_QUERY_TYPE_TIMESTAMP, NUM_COMMAND_BUFFERS * 6, 0};
		res = vkCreateQueryPool(m_device, &query_create_info, nullptr, &m_timestamp_query_pool);
		if (res != VK_SUCCESS)
		{
			LOG_VULKAN_ERROR(res, "vkCreateQueryPool failed: ");
			m_gpu_timing_supported = false;
			return false;
		}
	}

	if (m_gpu_pipeline_statistics_supported)
	{
		const VkQueryPoolCreateInfo query_create_info = {
			VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, nullptr, 0, VK_QUERY_TYPE_PIPELINE_STATISTICS, NUM_COMMAND_BUFFERS,
			VK_QUERY_PIPELINE_STATISTIC_VERTEX_SHADER_INVOCATIONS_BIT | VK_QUERY_PIPELINE_STATISTIC_FRAGMENT_SHADER_INVOCATIONS_BIT};
		res = vkCreateQueryPool(m_device, &query_create_info, nullptr, &m_pipeline_statistics_query_pool);
		if (res != VK_SUCCESS)
		{
			LOG_VULKAN_ERROR(res, "vkCreateQueryPool failed: ");
			m_gpu_pipeline_statistics_supported = false;
			return false;
		}
	}

	return true;
}

VkRenderPass GSDeviceVK::GetRenderPass(VkFormat color_format, VkFormat depth_format, VkAttachmentLoadOp color_load_op,
	VkAttachmentStoreOp color_store_op, VkAttachmentLoadOp depth_load_op, VkAttachmentStoreOp depth_store_op,
	VkAttachmentLoadOp stencil_load_op, VkAttachmentStoreOp stencil_store_op, bool color_feedback_loop,
	bool depth_sampling)
{
	RenderPassCacheKey key = {};
	key.color_format = color_format;
	key.depth_format = depth_format;
	key.color_load_op = color_load_op;
	key.color_store_op = color_store_op;
	key.depth_load_op = depth_load_op;
	key.depth_store_op = depth_store_op;
	key.stencil_load_op = stencil_load_op;
	key.stencil_store_op = stencil_store_op;
	key.color_feedback_loop = color_feedback_loop;
	key.depth_sampling = depth_sampling;

	auto it = m_render_pass_cache.find(key.key);
	if (it != m_render_pass_cache.end())
		return it->second;

	return CreateCachedRenderPass(key);
}

GSVector4i GSDeviceVK::NarrowRenderArea(const GSVector4i& drawarea, const GSVector2i& size)
{
	// drawarea gets a two-pixel margin: its edges can land a device pixel short, and it leaves out the vertex shader's
	// offset.
	static constexpr int MARGIN = 2;
	return (drawarea + GSVector4i(-MARGIN, -MARGIN, MARGIN, MARGIN)).rintersect(GSVector4i::loadh(size));
}

GSVector4i GSDeviceVK::AlignRenderArea(VkRenderPass rp, const GSVector4i& area, const GSVector2i& size)
{
	// The granularity is the tile size on every driver, so it is asked once. An unaligned area is only slower.
	if (m_render_area_granularity.width == 0)
	{
		vkGetRenderAreaGranularity(m_device, rp, &m_render_area_granularity);
		m_render_area_granularity.width = std::max(m_render_area_granularity.width, 1u);
		m_render_area_granularity.height = std::max(m_render_area_granularity.height, 1u);
	}
	const s32 gw = static_cast<s32>(m_render_area_granularity.width);
	const s32 gh = static_cast<s32>(m_render_area_granularity.height);
	const GSVector4i aligned((area.left / gw) * gw, (area.top / gh) * gh, ((area.right + gw - 1) / gw) * gw,
		((area.bottom + gh - 1) / gh) * gh);
	return aligned.rintersect(GSVector4i::loadh(size));
}

bool GSDeviceVK::IsDeviceNamed(const char* name) const
{
	// Mesa names a Mali "Mali-" and its short name, then a space and more: "Mali-G31" must not match the G310.
	const size_t len = std::strlen(name);
	const char* device = m_device_properties.deviceName;
	return std::strncmp(device, name, len) == 0 && (device[len] == '\0' || device[len] == ' ');
}

bool GSDeviceVK::IsDevicePanVKBifrost() const
{
	if (g_gs_measurement_overrides.panvk_bifrost)
		return true;
	if (m_device_driver_properties.driverID != VK_DRIVER_ID_MESA_PANVK)
		return false;
	static constexpr const char* bifrost[] = {"Mali-G31", "Mali-G51", "Mali-G52", "Mali-G71", "Mali-G72", "Mali-G76"};
	for (const char* name : bifrost)
	{
		if (IsDeviceNamed(name))
			return true;
	}
	return false;
}

VkRenderPass GSDeviceVK::GetRenderPassForRestarting(VkRenderPass pass)
{
	for (const auto& it : m_render_pass_cache)
	{
		if (it.second != pass)
			continue;

		// The restarted pass continues the one that was open, so it loads what that pass drew. A
		// DONT_CARE kept from the first opening (an invalidated target) throws it away instead: on a
		// tiler the pass then starts from undefined tile memory and stores it over everything drawn
		// before the restart.
		RenderPassCacheKey modified_key;
		modified_key.key = it.first;
		modified_key.color_load_op = VK_ATTACHMENT_LOAD_OP_LOAD;
		modified_key.depth_load_op = VK_ATTACHMENT_LOAD_OP_LOAD;
		modified_key.stencil_load_op = VK_ATTACHMENT_LOAD_OP_LOAD;

		if (modified_key.key == it.first)
			return pass;

		auto fit = m_render_pass_cache.find(modified_key.key);
		if (fit != m_render_pass_cache.end())
			return fit->second;

		return CreateCachedRenderPass(modified_key);
	}

	return pass;
}

VkCommandBuffer GSDeviceVK::GetCurrentInitCommandBuffer()
{
	FrameResources& res = m_frame_resources[m_current_frame];
	VkCommandBuffer buf = res.command_buffers[0];
	if (res.init_buffer_used)
		return buf;

	VkCommandBufferBeginInfo bi{
		VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
	vkBeginCommandBuffer(buf, &bi);
	res.init_buffer_used = true;
	return buf;
}

VkDescriptorSet GSDeviceVK::AllocatePersistentDescriptorSet(VkDescriptorSetLayout set_layout)
{
	VkDescriptorSetAllocateInfo allocate_info = {
		VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, m_global_descriptor_pool, 1, &set_layout};

	VkDescriptorSet descriptor_set;
	VkResult res = vkAllocateDescriptorSets(m_device, &allocate_info, &descriptor_set);
	if (res != VK_SUCCESS)
		return VK_NULL_HANDLE;

	return descriptor_set;
}

void GSDeviceVK::FreePersistentDescriptorSet(VkDescriptorSet set)
{
	vkFreeDescriptorSets(m_device, m_global_descriptor_pool, 1, &set);
}

// One link of a frame's descriptor-pool chain. The size is deliberately a slice of a frame rather
// than a frame's worst case: the chain grows on demand, so this constant decides how many links a
// heavy frame ends up holding, never whether that frame renders. It is small enough that ordinary
// frames grow the chain, and that is the point -- a growth path that only runs on hardware nobody
// renders on locally is a path nobody has tested. Raising it is a memory/allocation trade, never a
// correctness fix.
static constexpr u32 FRAME_DESCRIPTOR_POOL_CHUNK_SETS = 256;

VkDescriptorPool GSDeviceVK::CreateFrameDescriptorPool()
{
	// Per-set budgets: the largest single set of each type that a layout allocated from this pool
	// declares, so an EMPTY link can serve one set of ANY of them. Five layouts reach this pool,
	// all on the non-push-descriptor path -- utility, TFX texture, CAS, FSR1, SGSR -- and the
	// per-set maxima across them are:
	//
	//   COMBINED_IMAGE_SAMPLER  1  utility (NUM_UTILITY_SAMPLERS), TFX TEXTURE, FSR1, SGSR
	//   SAMPLED_IMAGE           4  TFX: PALETTE + PRIMID + RT + DEPTH, when the feedback descriptor
	//                              type is SAMPLED_IMAGE
	//   INPUT_ATTACHMENT        2  TFX: RT + DEPTH, when that type is INPUT_ATTACHMENT, see
	//                              UseInputAttachmentDescriptors()
	//   STORAGE_IMAGE           2  TFX: RT_ROV + DEPTH_ROV
	//
	// The two feedback rows are mutually exclusive per device and both are reserved anyway: which
	// one applies is decided at layout-build time, and a link that reserved only the other one would
	// refuse every TFX set on that device rather than merely waste a few descriptors.
	const u32 sets = FRAME_DESCRIPTOR_POOL_CHUNK_SETS;
	const VkDescriptorPoolSize pool_sizes[] = {
		{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, sets * 1},
		{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, sets * 4},
		{VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, sets * 2},
		{VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, sets * 2},
	};
	const VkDescriptorPoolCreateInfo pool_info = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, 0, sets,
		static_cast<u32>(std::size(pool_sizes)), pool_sizes};

	VkDescriptorPool pool = VK_NULL_HANDLE;
	const VkResult res = vkCreateDescriptorPool(m_device, &pool_info, nullptr, &pool);
	if (res != VK_SUCCESS)
	{
		LOG_VULKAN_ERROR(res, "vkCreateDescriptorPool (frame) failed: ");
		return VK_NULL_HANDLE;
	}
	return pool;
}

VkDescriptorSet GSDeviceVK::AllocateDescriptorSetFromFramePool(VkDescriptorSetLayout set_layout)
{
	FrameResources& resources = m_frame_resources[m_current_frame];

	// Walk the frame's chain, appending a link when every existing one is full. A fixed pool makes
	// the frame's set count a cliff -- and a cliff whose height is device-dependent, because what
	// allocates from here is every texture set on the non-push path and nothing at all on the push
	// one. So the frame gets as many links as it turns out to need; they live for the device's
	// lifetime and are reset, not freed, when the frame is recycled, so the cost is paid once by
	// the first heavy frame.
	for (;;)
	{
		// A link is full once it has served the sets it was created for -- our count, not the
		// driver's answer. A driver may serve past its pool's maxSets and one we test on does,
		// handing out thousands of sets from a pool created for one; waiting to be refused would
		// leave this path dead on every device we can run here and live only on the ones we ship to.
		if (resources.descriptor_pool_cursor < resources.descriptor_pools.size() &&
			resources.descriptor_pool_cursor_sets >= FRAME_DESCRIPTOR_POOL_CHUNK_SETS)
		{
			resources.descriptor_pool_cursor++;
			resources.descriptor_pool_cursor_sets = 0;
		}

		if (resources.descriptor_pool_cursor >= resources.descriptor_pools.size())
		{
			const VkDescriptorPool pool = CreateFrameDescriptorPool();
			if (pool == VK_NULL_HANDLE)
				return VK_NULL_HANDLE;

			resources.descriptor_pools.push_back(pool);
			resources.descriptor_pool_cursor_sets = 0;
			Vulkan::SetObjectName(m_device, pool, "Frame Descriptor Pool %u.%u", m_current_frame,
				static_cast<u32>(resources.descriptor_pools.size() - 1));
			// At powers of two only. A heavy frame can need several thousand sets, and one line
			// per link buries the log in a dozen identical messages per frame slot on the first
			// lap. The doubling points still show the ceiling the chain settles at.
			const u32 links = static_cast<u32>(resources.descriptor_pools.size());
			if ((links & (links - 1)) == 0)
			{
				Console.WriteLn("VK: frame %u descriptor pool chain grew to %u pools of %u sets.", m_current_frame,
					links, FRAME_DESCRIPTOR_POOL_CHUNK_SETS);
			}
		}

		const VkDescriptorSetAllocateInfo allocate_info = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr,
			resources.descriptor_pools[resources.descriptor_pool_cursor], 1, &set_layout};

		VkDescriptorSet descriptor_set;
		const VkResult res = vkAllocateDescriptorSets(m_device, &allocate_info, &descriptor_set);
		if (res == VK_SUCCESS)
		{
			resources.descriptor_pool_cursor_sets++;
			return descriptor_set;
		}

		if (res != VK_ERROR_OUT_OF_POOL_MEMORY && res != VK_ERROR_FRAGMENTED_POOL)
		{
			// Out of host or device memory. Nothing to grow into; the caller's loud road (flush,
			// restart the render pass, re-apply state, and fail for real the second time) is the
			// honest answer.
			LOG_VULKAN_ERROR(res, "vkAllocateDescriptorSets (frame) failed: ");
			return VK_NULL_HANDLE;
		}

		if (resources.descriptor_pool_cursor_sets == 0)
		{
			// A link that has served nothing since it was reset just refused this layout, so no
			// link of this shape ever will -- growing for it would append pools forever. The pool
			// shape in CreateFrameDescriptorPool is missing a descriptor type the layout declares.
			if (!m_frame_pool_layout_refused_warned)
			{
				m_frame_pool_layout_refused_warned = true;
				Console.Error("VK: an empty frame descriptor pool cannot serve a descriptor set layout -- the pool "
							  "reserves no descriptors of some type the layout declares.");
			}
			return VK_NULL_HANDLE;
		}

		resources.descriptor_pool_cursor++;
		resources.descriptor_pool_cursor_sets = 0;
	}
}

void GSDeviceVK::WaitForFenceCounter(u64 fence_counter)
{
	if (m_completed_fence_counter >= fence_counter)
		return;

	// The GS thread is about to block on the GPU out of turn -- the ring's own recycle wait in
	// ActivateCommandBuffer is not one of these. One per frame serializes the pipeline, which is
	// why the count matters and the magnitude does not.
	g_perfmon.Put(GSPerfMon::GpuBlockingWaits, 1);
	WaitForSubmission(fence_counter);
}

u32 GSDeviceVK::FindSubmission(u64 fence_counter) const
{
	// Find the first command buffer which covers this counter value.
	u32 index = m_command_ring.Next(m_current_frame);
	while (index != m_current_frame)
	{
		if (m_frame_resources[index].fence_counter >= fence_counter)
			break;

		index = m_command_ring.Next(index);
	}

	pxAssert(index != m_current_frame);
	return index;
}

void GSDeviceVK::WaitForSubmission(u64 fence_counter)
{
	WaitForCommandBufferCompletion(FindSubmission(fence_counter));
}

void GSDeviceVK::WaitForGPUIdle()
{
	FinishRecordingAhead();
	PresentHeld(FOREVER);
	g_perfmon.Put(GSPerfMon::GpuBlockingWaits, 1);
	vkDeviceWaitIdle(m_device);
}

float GSDeviceVK::GetAndResetAccumulatedGPUTime()
{
	const float time = m_accumulated_gpu_time;
	m_accumulated_gpu_time = 0.0f;
	return time;
}

bool GSDeviceVK::SetGPUTimingEnabled(bool enabled)
{
	m_gpu_timing_enabled = enabled && m_gpu_timing_supported;
	return (enabled == m_gpu_timing_enabled);
}

GPUPipelineStatistics GSDeviceVK::GetAndResetAccumulatedGPUPipelineStatistics()
{
	GPUPipelineStatistics stats = m_accumulated_gpu_pipeline_statistics;
	m_accumulated_gpu_pipeline_statistics = {};
	return stats;
}

bool GSDeviceVK::SetGPUPipelineStatisticsEnabled(bool enabled)
{
	m_gpu_pipeline_statistics_enabled = enabled && m_gpu_pipeline_statistics_supported;
	return (enabled == m_gpu_pipeline_statistics_enabled);
}

void GSDeviceVK::EnableExtendedStats(bool enabled)
{
	VKSwapChain::SetPresentStatsEnabled(enabled);
}

std::vector<std::string> GSDeviceVK::GetExtendedStats() const
{
	std::vector<std::string> lines;
	if (m_swap_chain)
	{
		const WindowInfo& wi = m_swap_chain->GetWindowInfo();
		const char* wsi_name = "?";
		switch (wi.type)
		{
			case WindowInfo::Type::Surfaceless: wsi_name = "Surfaceless"; break;
			case WindowInfo::Type::Win32:       wsi_name = "Win32"; break;
			case WindowInfo::Type::X11:         wsi_name = "X11"; break;
			case WindowInfo::Type::Wayland:     wsi_name = "Wayland"; break;
			case WindowInfo::Type::MacOS:       wsi_name = "MacOS"; break;
			case WindowInfo::Type::VulkanDirect: wsi_name = "VulkanDirect"; break;
		}
		const char* present_name = "?";
		switch (m_swap_chain->GetPresentMode())
		{
			case VK_PRESENT_MODE_IMMEDIATE_KHR:    present_name = "IMMEDIATE"; break;
			case VK_PRESENT_MODE_MAILBOX_KHR:      present_name = "MAILBOX"; break;
			case VK_PRESENT_MODE_FIFO_KHR:         present_name = "FIFO"; break;
			case VK_PRESENT_MODE_FIFO_RELAXED_KHR: present_name = "FIFO_RELAXED"; break;
			default: break;
		}
		lines.push_back(fmt::format(
			"Swapchain: {}x{} (scale {:.2f}) fmt={} present={} images={} wsi={}",
			m_swap_chain->GetWidth(), m_swap_chain->GetHeight(), wi.surface_scale,
			static_cast<unsigned>(m_swap_chain->GetTextureFormat()),
			present_name, m_swap_chain->GetImageCount(), wsi_name));
	}

	const VKSwapChain::PresentStats ps = VKSwapChain::GetPresentStats();
	const double acquire_avg_ms = ps.acquire_count ? (ps.acquire_total_ms / ps.acquire_count) : 0.0;
	const double present_avg_ms = ps.present_count ? (ps.present_total_ms / ps.present_count) : 0.0;
	lines.push_back(fmt::format(
		"vkAcquireNextImage: avg {:.3f} ms, max {:.3f} ms, n={}", acquire_avg_ms, ps.acquire_max_ms, ps.acquire_count));
	lines.push_back(fmt::format(
		"vkQueuePresent:     avg {:.3f} ms, max {:.3f} ms, n={}", present_avg_ms, ps.present_max_ms, ps.present_count));
	lines.push_back(fmt::format(
		"Suboptimal: {}, OutOfDate: {}", ps.suboptimal_count, ps.out_of_date_count));
	return lines;
}

void GSDeviceVK::StartGPUTiming(u32 index)
{
	if (m_gpu_timing_enabled || m_spin_timer)
	{
		FrameResources& resources = m_frame_resources[index];
		// From the CPU where the driver can. The reset in the command buffer is a barrier against all work before it, so
		// on a tiled GPU the vertex work of this submit can wait for the pixels of the last one. The GPU has finished
		// with these two queries and their times were read: ActivateCommandBuffer waits for that before it gets here.
		if (m_optional_extensions.vk_ext_host_query_reset)
			vkResetQueryPoolEXT(m_device, m_timestamp_query_pool, index * 2, 2);
		else
			vkCmdResetQueryPool(resources.command_buffers[1], m_timestamp_query_pool, index * 2, 2);
		vkCmdWriteTimestamp(
			resources.command_buffers[1], VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, m_timestamp_query_pool, index * 2);
		resources.timestamp_query_state = QueryState::Querying;
	}
}

void GSDeviceVK::EndGPUTiming(u32 index)
{
	FrameResources& resources = m_frame_resources[index];

	const bool wants_timestamp = m_gpu_timing_enabled || m_spin_timer;

	if (wants_timestamp && resources.timestamp_query_state == QueryState::Querying)
	{
		vkCmdWriteTimestamp(GetCurrentCommandBuffer(), VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, m_timestamp_query_pool,
			m_current_frame * 2 + 1);
		resources.timestamp_query_state = QueryState::Ready;
	}
}

/// The first of the two timestamps around a present submitted ahead of a command buffer's draws. The queries before these
/// are the command buffers' own and the spins'.
static constexpr u32 AheadTimestampQuery(u32 index)
{
	return (GSDeviceVK::NUM_COMMAND_BUFFERS * 2 + index) * 2;
}

void GSDeviceVK::ReadGPUTiming(u32 index)
{
	FrameResources& resources = m_frame_resources[index];

	if (std::exchange(resources.ahead_timed, false) && m_gpu_timing_enabled)
	{
		std::array<u64, 2> timestamps;
		const VkResult res = vkGetQueryPoolResults(m_device, m_timestamp_query_pool, AheadTimestampQuery(index), 2,
			sizeof(timestamps), timestamps.data(), sizeof(u64), VK_QUERY_RESULT_64_BIT);
		if (res == VK_SUCCESS)
			m_accumulated_gpu_time += (timestamps[1] - timestamps[0]) * m_device_properties.limits.timestampPeriod / 1000000.0;
		else
			LOG_VULKAN_ERROR(res, "vkGetQueryPoolResults failed: ");
	}

	const bool wants_timestamps = m_gpu_timing_enabled || resources.spin_id >= 0;

	if (wants_timestamps && resources.timestamp_query_state == QueryState::Ready)
	{
		std::array<u64, 2> timestamps;
		const VkResult res =
			vkGetQueryPoolResults(m_device, m_timestamp_query_pool, index * 2, static_cast<u32>(timestamps.size()),
				sizeof(u64) * timestamps.size(), timestamps.data(), sizeof(u64), VK_QUERY_RESULT_64_BIT);
		if (res == VK_SUCCESS)
		{
			// if we didn't write the timestamp at the start of the cmdbuffer (just enabled timing), the first TS will be zero
			if (timestamps[0] > 0 && m_gpu_timing_enabled)
			{
				const double ns_diff =
					(timestamps[1] - timestamps[0]) * static_cast<double>(m_device_properties.limits.timestampPeriod);
				m_accumulated_gpu_time += ns_diff / 1000000.0;
			}
			if (resources.spin_id >= 0)
			{
				if (m_optional_extensions.vk_calibrated_timestamps && timestamps[1] > 0)
				{
					const u64 end = timestamps[1] * m_spin_timestamp_scale + m_spin_timestamp_offset;
					m_spin_manager.DrawCompleted(resources.spin_id, resources.submit_timestamp, end);
				}
				else if (!m_optional_extensions.vk_calibrated_timestamps && timestamps[0] > 0)
				{
					const u64 begin = timestamps[0] * m_spin_timestamp_scale;
					const u64 end = timestamps[1] * m_spin_timestamp_scale;
					m_spin_manager.DrawCompleted(resources.spin_id, begin, end);
				}
			}
		}
		else
		{
			LOG_VULKAN_ERROR(res, "vkGetQueryPoolResults failed: ");
		}

		resources.timestamp_query_state = QueryState::None;
	}
}

void GSDeviceVK::ScanForCommandBufferCompletion()
{
	for (u32 check_index = m_command_ring.Next(m_current_frame); check_index != m_current_frame;
	     check_index = m_command_ring.Next(check_index))
	{
		FrameResources& resources = m_frame_resources[check_index];
		if (resources.fence_counter <= m_completed_fence_counter)
			continue; // Already completed
		if (vkGetFenceStatus(m_device, resources.fence) != VK_SUCCESS)
			break; // Fence not signaled, later fences won't be either
		CommandBufferCompleted(check_index);
		m_completed_fence_counter = resources.fence_counter;
	}
	for (SpinResources& resources : m_spin_resources)
	{
		if (!resources.in_progress)
			continue;
		if (vkGetFenceStatus(m_device, resources.fence) != VK_SUCCESS)
			continue;
		SpinCommandCompleted(&resources - &m_spin_resources[0]);
	}
}

// VK_EXT_device_fault post-mortem, called on VK_ERROR_DEVICE_LOST before the
// deliberate exit: the structured fault records — page fault addresses, their
// kind, vendor fault codes — are the difference between "the driver died,
// ~1-in-60" and a diagnosis. The vendor binary blob is deliberately not pulled
// (it can be megabytes and needs vendor tooling to read); the structured
// records are what a human acts on.
void GSDeviceVK::ReportDeviceFault()
{
	if (!m_optional_extensions.vk_ext_device_fault || !vkGetDeviceFaultInfoEXT)
		return;

	VkDeviceFaultCountsEXT counts = {VK_STRUCTURE_TYPE_DEVICE_FAULT_COUNTS_EXT};
	if (vkGetDeviceFaultInfoEXT(m_device, &counts, nullptr) != VK_SUCCESS)
	{
		Console.Error("VK: device fault info counts query failed.");
		return;
	}

	std::vector<VkDeviceFaultAddressInfoEXT> addresses(counts.addressInfoCount);
	std::vector<VkDeviceFaultVendorInfoEXT> vendors(counts.vendorInfoCount);
	counts.vendorBinarySize = 0;
	VkDeviceFaultInfoEXT info = {VK_STRUCTURE_TYPE_DEVICE_FAULT_INFO_EXT};
	info.pAddressInfos = addresses.empty() ? nullptr : addresses.data();
	info.pVendorInfos = vendors.empty() ? nullptr : vendors.data();
	if (vkGetDeviceFaultInfoEXT(m_device, &counts, &info) < VK_SUCCESS)
	{
		Console.Error("VK: device fault info query failed.");
		return;
	}

	Console.Error("VK: DEVICE LOST — driver fault report: \"%s\" (%u address record(s), %u vendor record(s))",
		info.description, counts.addressInfoCount, counts.vendorInfoCount);
	static constexpr const char* kAddressTypes[] = {"none", "read-invalid", "write-invalid", "execute-invalid",
		"instruction-pointer-unknown", "instruction-pointer-invalid", "instruction-pointer-fault"};
	for (u32 i = 0; i < counts.addressInfoCount; i++)
	{
		const VkDeviceFaultAddressInfoEXT& a = addresses[i];
		const u32 type = static_cast<u32>(a.addressType);
		Console.Error("VK:   address fault %u: %s at 0x%016llx (precision 0x%llx)", i,
			(type < std::size(kAddressTypes)) ? kAddressTypes[type] : "unknown-type",
			static_cast<unsigned long long>(a.reportedAddress), static_cast<unsigned long long>(a.addressPrecision));
	}
	for (u32 i = 0; i < counts.vendorInfoCount; i++)
	{
		const VkDeviceFaultVendorInfoEXT& v = vendors[i];
		Console.Error("VK:   vendor fault %u: \"%s\" code 0x%llx data 0x%llx", i, v.description,
			static_cast<unsigned long long>(v.vendorFaultCode), static_cast<unsigned long long>(v.vendorFaultData));
	}
}

void GSDeviceVK::WaitForCommandBufferCompletion(u32 index)
{
	// Wait for this command buffer to be completed.
	const VkResult res = vkWaitForFences(m_device, 1, &m_frame_resources[index].fence, VK_TRUE, UINT64_MAX);
	if (res != VK_SUCCESS)
	{
		LOG_VULKAN_ERROR(res, "vkWaitForFences failed: ");
		if (res == VK_ERROR_DEVICE_LOST)
			ReportDeviceFault();
		m_last_submit_failed = true;
		return;
	}

	// Clean up any resources for command buffers between the last known completed buffer and this
	// now-completed command buffer. If we use >2 buffers, this may be more than one buffer.
	const u64 now_completed_counter = m_frame_resources[index].fence_counter;
	u32 cleanup_index = m_command_ring.Next(m_current_frame);
	while (cleanup_index != m_current_frame)
	{
		FrameResources& resources = m_frame_resources[cleanup_index];
		if (resources.fence_counter > now_completed_counter)
			break;

		if (resources.fence_counter > m_completed_fence_counter)
			CommandBufferCompleted(cleanup_index);

		cleanup_index = m_command_ring.Next(cleanup_index);
	}

	m_completed_fence_counter = now_completed_counter;
}

void GSDeviceVK::SubmitCommandBuffer(VKSwapChain* present_swap_chain)
{
	// Every submit ends the pass first, and every pass end records the rows pending: their ring data belongs to this
	// command buffer.
	pxAssertMsg(!m_emitter || !m_emitter->AnyPending(), "Rows are pending at a submit");
	FlushRun();
	// A present while frame generation holds one is of a field that was drawn over it (PresentSubmitted).
	if (!present_swap_chain || !GSLsfg::IsPresentHeld())
		FinishRecordingAhead();
	FrameResources& resources = m_frame_resources[m_current_frame];
	resources.draws = m_draws_since_submit;
	if (GSPace::ChainSubmitEnabled())
	{
		m_chain_draws += m_draws_since_submit - m_chain_counted;
		m_chain_counted = 0;
		m_chain_pending = false;
	}
	m_render_passes_since_submit = 0;
	m_draws_since_submit = 0;
	m_next_in_pass_kick_offer = m_readback_kick_draws;

	// End the current command buffer.
	VkResult res;
	if (resources.init_buffer_used)
	{
		res = vkEndCommandBuffer(resources.command_buffers[0]);
		if (res != VK_SUCCESS)
		{
			LOG_VULKAN_ERROR(res, "vkEndCommandBuffer failed: ");
			pxFailRel("Failed to end command buffer");
		}
	}

	EndGPUTiming(m_current_frame);

	if (resources.pipeline_statistics_query == QueryState::Querying)
	{
		// Didn't end query in DoBeginPresent() so end it here.
		resources.pipeline_statistics_query = QueryState::Ready;
		vkCmdEndQuery(GetCurrentCommandBuffer(), m_pipeline_statistics_query_pool, m_current_frame);
	}

	res = vkEndCommandBuffer(resources.command_buffers[1]);
	if (res != VK_SUCCESS)
	{
		LOG_VULKAN_ERROR(res, "vkEndCommandBuffer failed: ");
		pxFailRel("Failed to end command buffer");
	}

	// This command buffer now has commands, so can't be re-used without waiting.
	resources.needs_fence_wait = true;

	u32 spin_cycles = 0;
	const bool spin_enabled = m_spin_timer;
	if (spin_enabled)
	{
		ScanForCommandBufferCompletion();
		auto draw = m_spin_manager.DrawSubmitted(m_command_buffer_render_passes);
		u32 constant_offset =
			400000 * m_spin_manager.SpinsPerUnitTime(); // 400us, just to be safe since going over gets really bad
		if (m_optional_extensions.vk_calibrated_timestamps)
			constant_offset /=
				2; // Safety factor isn't as important here, going over just hurts this one submission a bit
		u32 minimum_spin = 200000 * m_spin_manager.SpinsPerUnitTime();
		u32 maximum_spin = std::max<u32>(1024, 16000000 * m_spin_manager.SpinsPerUnitTime()); // 16ms
		if (draw.recommended_spin > minimum_spin + constant_offset)
			spin_cycles = std::min(draw.recommended_spin - constant_offset, maximum_spin);
		resources.spin_id = draw.id;
	}
	else
	{
		resources.spin_id = -1;
	}
	m_command_buffer_render_passes = 0;

	if (present_swap_chain != VK_NULL_HANDLE && m_spinning_supported)
	{
		m_spin_manager.NextFrame();
		if (m_spin_timer)
			m_spin_timer--;
		// Calibrate a max of once per frame
		m_wants_new_timestamp_calibration = m_optional_extensions.vk_calibrated_timestamps;
	}

	if (spin_cycles != 0)
		WaitForSpinCompletion(m_current_frame);

	if (spin_enabled && m_optional_extensions.vk_calibrated_timestamps)
		resources.submit_timestamp = GetCPUTimestamp();

	// The spin semaphore exists only when the spin runs on a queue of its own. On the graphics
	// queue, submission order and the barrier at the top of the spin command buffer order the
	// spin after this work, and there is no semaphore to signal.
	const bool signal_spin = spin_cycles != 0 && !m_spin_queue_is_graphics_queue;

	uint32_t wait_bits = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
	VkSemaphore semas[2];
	VkSubmitInfo submit_info = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
	submit_info.commandBufferCount = resources.init_buffer_used ? 2u : 1u;
	submit_info.pCommandBuffers =
		resources.init_buffer_used ? resources.command_buffers.data() : &resources.command_buffers[1];

	if (present_swap_chain)
	{
		submit_info.pWaitSemaphores =
			GSLsfg::IsPresentHeld() ? GSLsfg::GetHeldSemaphorePtr() : present_swap_chain->GetImageAvailableSemaphorePtr();
		submit_info.waitSemaphoreCount = 1;
		submit_info.pWaitDstStageMask = &wait_bits;

		if (signal_spin)
		{
			semas[0] = present_swap_chain->GetRenderingFinishedSemaphore();
			semas[1] = m_spin_resources[m_current_frame].semaphore;
			submit_info.signalSemaphoreCount = 2;
			submit_info.pSignalSemaphores = semas;
		}
		else
		{
			submit_info.pSignalSemaphores = present_swap_chain->GetRenderingFinishedSemaphorePtr();
			submit_info.signalSemaphoreCount = 1;
		}
	}
	else if (signal_spin)
	{
		submit_info.signalSemaphoreCount = 1;
		submit_info.pSignalSemaphores = &m_spin_resources[m_current_frame].semaphore;
	}

	// The last point at which the CPU's writes into the stream rings can still be made visible
	// to the GPU: nothing recorded into a command buffer executes until it is submitted, so every
	// draw, copy and descriptor read of a ring in this submission reads memory that is cleaned
	// here first. On a coherent ring -- every device with a cached coherent type, and every device
	// on the write-combined road -- each of these calls returns on a compare.
	FlushStreamRingWrites();

	res = vkQueueSubmit(m_graphics_queue, 1, &submit_info, resources.fence);
	if (res != VK_SUCCESS)
	{
		LOG_VULKAN_ERROR(res, "vkQueueSubmit failed: ");
		if (res == VK_ERROR_DEVICE_LOST)
			ReportDeviceFault();
		m_last_submit_failed = true;
		return;
	}

	if (spin_cycles != 0)
		SubmitSpinCommand(m_current_frame, spin_cycles);

	if (present_swap_chain)
		PresentSubmitted(present_swap_chain, false);
}

void GSDeviceVK::PresentSubmitted(VKSwapChain* present_swap_chain, bool ahead)
{
	// Consumed here rather than only reset in BeginPresent: RenderBlankFrame() presents
	// without going through BeginPresent at all, so a flag left set by the last real frame
	// would tell frame generation that a cleared image was fresh game output.
	const bool generates = !ahead && std::exchange(m_present_generates, false);
	const bool has_new_picture = std::exchange(ahead ? m_held_new_picture : m_present_has_new_picture, false);
	const u64 submission = GetCurrentFenceCounter() - (ahead ? 1 : 0);
	const u64 picture =
		std::min(ahead ? std::exchange(m_held_picture, 0) : std::exchange(m_shown_picture, NOT_SUBMITTED), submission);

	// Ahead of every way to present: guest pacing reads what this keeps (EndPacingChain).
	const bool counts = WaitForPresentBefore(has_new_picture, picture);
	// The GPU finishes what was submitted ahead with the submission before it, but for the merge and the blit.
	m_presented_fence_counter = submission;
	if (m_last_submit_failed)
		return;

	// Frame generation replaces this present entirely: it consumes the rendering-finished
	// semaphore for its own copy, then presents the interpolated frames and the real one in
	// order. It returns false without consuming anything if it cannot run this frame, which
	// is the ordinary path on every build and device without it.
	if (generates)
	{
		if (GSLsfg::PresentWithGeneration(
				m_present_queue, present_swap_chain, present_swap_chain->GetRenderingFinishedSemaphore()))
		{
			m_present_held.store(GSLsfg::IsPresentHeld(), std::memory_order_release);
			return;
		}
	}
	else
	{
		GSLsfg::NotePlainPresent(counts);
	}

	// With Panel Sync on, every present of its own carries an ID and no desired time (a desired time halves the render rate
	// of some compositors): the compositor's report of each one steers the panel lock's phase. Off, a present is
	// as it was before there was a lock.
	VkPresentTimeGOOGLE present_time = {};
	const VkPresentTimesInfoGOOGLE present_times = {VK_STRUCTURE_TYPE_PRESENT_TIMES_INFO_GOOGLE, nullptr, 1, &present_time};
	// The field was drawn over a picture that frame generation held, and is shown when that one was to be.
	if (GSLsfg::IsPresentHeld())
	{
		present_time = GSLsfg::ReplaceHeldPresent();
		m_present_held.store(false, std::memory_order_release);
	}
	const bool scheduled = present_time.desiredPresentTime != 0;
#ifdef __ANDROID__
	const bool timed = GSConfig.PanelSync && m_optional_extensions.vk_google_display_timing && vkGetPastPresentationTimingGOOGLE;
	if (timed)
		present_time.presentID = ++m_present_id;
#else
	constexpr bool timed = false;
#endif
	const VkPresentInfoKHR present_info = {VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, timed || scheduled ? &present_times : nullptr, 1,
		present_swap_chain->GetRenderingFinishedSemaphorePtr(), 1, present_swap_chain->GetSwapChainPtr(),
		present_swap_chain->GetCurrentImageIndexPtr(), nullptr};

	if (!QueuePresent(present_swap_chain, present_info))
		return;

#ifdef __ANDROID__
	if (timed)
		FollowPresentation(present_swap_chain, present_time.presentID, has_new_picture);
	else if (m_phase_chain != VK_NULL_HANDLE)
		ResetPhaseLoop(VK_NULL_HANDLE);
#endif

	// Grab the next image as soon as possible, that way we spend less time blocked on the next
	// submission. Don't care if it fails, we'll deal with that at the presentation call site.
	// Credit to dxvk for the idea.
	present_swap_chain->AcquireNextImage();
}

bool GSDeviceVK::IsInPendingCommands(const GSTexture* tex) const
{
	return static_cast<const GSTextureVK*>(tex)->GetUseFenceCounter() == GetCurrentFenceCounter();
}

void GSDeviceVK::RecordPresentAhead(GSTexture* const (&shown)[3])
{
	// A present of a picture that went to the GPU with an earlier one, such as the second field of a game that draws every
	// second field, needs nothing of the GPU but its merge and its blit, after that picture. Made at once it would keep the
	// GS thread, which could record the next picture meanwhile, until the GPU has finished this one: Android's present
	// waits for the present before it, and anywhere a few such submissions use up the command buffers. The GS thread and
	// the GPU would take turns. So the field is recorded on its own here, and submitted and presented once the GPU is there.
	//
	// It is also kept from the draws of the next picture that are pending, when the GPU is slow with those. Submitted with
	// them it is finished only when they are, and the present of their picture then waits for most of that picture.
	FlushDeferredDraws();
	if (m_recording_ahead || m_last_submit_failed || !m_swap_chain)
		return;

	// Not submitted yet if the field was left out after all.
	if (const u64 draws = std::exchange(m_draws_with_field, 0); draws != 0 && draws != GetCurrentFenceCounter())
	{
		ScanForCommandBufferCompletion();
		m_draws_with_field_unfinished = (m_draws_with_field_unfinished << 1) | (draws > m_completed_fence_counter ? 1 : 0);
	}

	// The merge's target is in the pending commands after a field that was merged and not presented.
	bool pending = GSDevice::m_merge && IsInPendingCommands(GSDevice::m_merge);
	u64 picture = 0;
	for (const GSTexture* tex : shown)
	{
		if (!tex)
			continue;
		// Nothing marks the upload of a plain texture.
		if (!tex->IsRenderTarget())
			return;
		pending |= IsInPendingCommands(tex);
		picture = std::max(picture, static_cast<const GSTextureVK*>(tex)->GetWriteFenceCounter());
	}
	m_shown_picture = picture;
	NoteGpuBehind();
	// A new picture gets generated ones, and is not presented without them.
	if (pending || (GSLsfg::IsGenerating() && ShowsNewPicture()))
		return;
	if (m_resize_requested && IsPresentHeld())
	{
		PresentHeld(FOREVER);
		return;
	}

	FrameResources& resources = m_frame_resources[m_current_frame];
	const bool held = m_field_held;
	if (!held)
	{
		// A shader chain counts its frames, not submissions, and one that is held could run several in one (DoApplyShaderChain).
		if (resources.ahead_used || resources.pipeline_statistics_query == QueryState::Querying || GSConfig.ShaderChainEnabled)
			return;
		// Where frame generation still holds the picture that this field shows, the field takes its place.
		m_next_held_look = 0;
		PresentHeld(0);
		ScanForCommandBufferCompletion();
		if (!IsPresentHeld() && m_presented_fence_counter <= m_completed_fence_counter)
		{
			if (m_draws_since_submit == 0)
				return;
			m_draws_with_field = GetCurrentFenceCounter();
			if (m_draws_with_field_unfinished == 0)
				return;
		}
	}

	EndRenderPass();
	const VkCommandBuffer cmdbuf = resources.command_buffers[2];
	if (!held)
	{
		const VkCommandBufferBeginInfo begin_info = {
			VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
		const VkResult res = vkBeginCommandBuffer(cmdbuf, &begin_info);
		if (res != VK_SUCCESS)
		{
			LOG_VULKAN_ERROR(res, "vkBeginCommandBuffer failed: ");
			return;
		}
		// Its time on the GPU is not between the timestamps of the pending draws, which run after it.
		resources.ahead_timed = resources.timestamp_query_state == QueryState::Querying;
		if (resources.ahead_timed)
		{
			const u32 query = AheadTimestampQuery(m_current_frame);
			if (m_optional_extensions.vk_ext_host_query_reset)
				vkResetQueryPoolEXT(m_device, m_timestamp_query_pool, query, 2);
			else
				vkCmdResetQueryPool(cmdbuf, m_timestamp_query_pool, query, 2);
			vkCmdWriteTimestamp(cmdbuf, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, m_timestamp_query_pool, query);
		}
	}
	// After a held present it goes into the same commands and the same image: by the time the GPU gets there, the window
	// would only have dropped the earlier one.
	m_recording_ahead = true;
	std::copy(std::begin(shown), std::end(shown), m_shown_ahead.begin());
	m_current_command_buffer = cmdbuf;
	InvalidateCachedState();
	SetInitialState(m_current_command_buffer);
}

bool GSDeviceVK::ShowsNewPicture() const
{
	return std::min(m_shown_picture, GetCurrentFenceCounter()) > m_last_present_fence_counter;
}

void GSDeviceVK::NoteGpuBehind()
{
	if (GSLsfg::IsPresentHeld() && ShowsNewPicture() && !GSLsfg::IsHeldPresentDone(0))
		GSLsfg::NoteGpuBehind();
}

void GSDeviceVK::StopRecordingAhead()
{
	// The pending commands have not used these, and what they do with them now runs after what was recorded here.
	m_shown_ahead[3] = GSDevice::m_merge;
	for (GSTexture*& tex : m_shown_ahead)
	{
		if (GSTexture* const shown = std::exchange(tex, nullptr))
			static_cast<GSTextureVK*>(shown)->SetUseFenceCounter(0);
	}
	m_recording_ahead = false;
	m_current_command_buffer = m_frame_resources[m_current_frame].command_buffers[1];
	InvalidateCachedState();
	// A stream ring that grew meanwhile bound its new buffer in the other commands only.
	SetInitialState(m_current_command_buffer);
}

void GSDeviceVK::HoldPresent()
{
	StopRecordingAhead();
	m_held_new_picture |= std::exchange(m_present_has_new_picture, false);
	m_held_picture = std::max(m_held_picture, std::exchange(m_shown_picture, NOT_SUBMITTED));
	m_field_held = true;
	m_present_held.store(true, std::memory_order_release);
}

bool GSDeviceVK::SubmitAhead(VKSwapChain* present_swap_chain)
{
	FrameResources& resources = m_frame_resources[m_current_frame];
	resources.ahead_used = true;
	if (resources.ahead_timed)
	{
		vkCmdWriteTimestamp(resources.command_buffers[2], VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, m_timestamp_query_pool,
			AheadTimestampQuery(m_current_frame) + 1);
	}

	// The uploads go with it: some may be its own, and the pending draws come after them either way.
	const bool uploads = std::exchange(resources.init_buffer_used, false);
	const std::array<VkCommandBuffer, 2> buffers = {resources.command_buffers[0], resources.command_buffers[2]};
	if (uploads)
		std::swap(resources.command_buffers[0], resources.command_buffers[3]);
	for (u32 i = uploads ? 0 : 1; i < buffers.size(); i++)
	{
		const VkResult res = vkEndCommandBuffer(buffers[i]);
		if (res != VK_SUCCESS)
		{
			LOG_VULKAN_ERROR(res, "vkEndCommandBuffer failed: ");
			pxFailRel("Failed to end command buffer");
		}
	}

	const VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
	VkSubmitInfo submit_info = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
	submit_info.commandBufferCount = uploads ? 2u : 1u;
	submit_info.pCommandBuffers = &buffers[uploads ? 0 : 1];
	if (present_swap_chain)
	{
		submit_info.waitSemaphoreCount = 1;
		submit_info.pWaitSemaphores =
			GSLsfg::IsPresentHeld() ? GSLsfg::GetHeldSemaphorePtr() : present_swap_chain->GetImageAvailableSemaphorePtr();
		submit_info.pWaitDstStageMask = &wait_stage;
		submit_info.signalSemaphoreCount = 1;
		submit_info.pSignalSemaphores = present_swap_chain->GetRenderingFinishedSemaphorePtr();
	}

	FlushStreamRingWrites();
	const VkResult res = vkQueueSubmit(m_graphics_queue, 1, &submit_info, VK_NULL_HANDLE);
	if (res != VK_SUCCESS)
	{
		LOG_VULKAN_ERROR(res, "vkQueueSubmit failed: ");
		if (res == VK_ERROR_DEVICE_LOST)
			ReportDeviceFault();
		m_last_submit_failed = true;
	}
	return res == VK_SUCCESS;
}

void GSDeviceVK::FinishRecordingAhead()
{
	if (m_recording_ahead)
	{
		// In the middle of the field: the rest of it goes on in the next command buffer, and is presented from there.
		StopRecordingAhead();
		m_held_new_picture = false;
		m_held_picture = 0;
		m_field_held = false;
		m_present_held.store(GSLsfg::IsPresentHeld(), std::memory_order_release);
		SubmitAhead(nullptr);
	}
	else if (!m_is_presenting)
	{
		PresentHeld(FOREVER);
	}
}

void GSDeviceVK::PresentHeld(u64 wait_ns)
{
	if (!IsPresentHeld() || m_recording_ahead)
		return;

	const u64 before = m_presented_fence_counter;
	if (wait_ns == 0)
	{
		const u64 now = GetCPUTicks();
		if (now < m_next_held_look)
			return;
		m_next_held_look = now + GetTickFrequency() / 4000;
	}
	ScanForCommandBufferCompletion();
	if (GSLsfg::IsPresentHeld())
	{
		if (!GSLsfg::IsHeldPresentDone(wait_ns == FOREVER ? 0 : wait_ns))
		{
			if (wait_ns != FOREVER)
				return;
			GSLsfg::NoteWait();
		}
	}
	else if (wait_ns != FOREVER && before > m_completed_fence_counter)
	{
		if (wait_ns == 0)
			return;
		const VkResult res = vkWaitForFences(m_device, 1, &m_frame_resources[FindSubmission(before)].fence, VK_TRUE, wait_ns);
		if (res == VK_TIMEOUT)
			return;
		ScanForCommandBufferCompletion();
	}

	m_present_held.store(false, std::memory_order_release);
	if (!std::exchange(m_field_held, false))
	{
		GSLsfg::PresentHeld();
		return;
	}
	if (!SubmitAhead(m_swap_chain.get()))
		return;
	PresentSubmitted(m_swap_chain.get(), true);

	// The GPU has nothing else left. The draws from before the field ended their pass there.
	if (wait_ns != FOREVER && m_draws_since_submit != 0 && !InRenderPass() && !m_last_submit_failed)
		ExecuteCommandBuffer(false);
}

bool GSDeviceVK::QueuePresent(VKSwapChain* swap_chain, const VkPresentInfoKHR& present_info)
{
	swap_chain->ResetImageAcquireResult();

	const bool stats = VKSwapChain::IsPresentStatsEnabled();
	const Common::Timer::Value t_present_start = stats ? Common::Timer::GetCurrentValue() : 0;
	const VkResult res = vkQueuePresentKHR(m_present_queue, &present_info);
	if (stats)
	{
		const double present_elapsed_ms =
			Common::Timer::ConvertValueToMilliseconds(Common::Timer::GetCurrentValue() - t_present_start);
		VKSwapChain::NotePresent(present_elapsed_ms, res);
	}
	if (res != VK_SUCCESS && res != VK_SUBOPTIMAL_KHR)
	{
#ifdef __ANDROID__
		// Keep surface loss ahead of an optional rebuild on the next frame.
		if (res == VK_ERROR_SURFACE_LOST_KHR)
			swap_chain->MarkSurfaceLost();
#endif
		// VK_ERROR_OUT_OF_DATE_KHR is not fatal, just means we need to recreate our swap chain.
		if (res == VK_ERROR_OUT_OF_DATE_KHR)
			// Defer until next frame, otherwise resizing would invalidate swapchain before next present.
			m_resize_requested = true;
		else
			LOG_VULKAN_ERROR(res, "vkQueuePresentKHR failed: ");

		return false;
	}

	// The surface turned (device rotated, window moved to a display mounted the other way):
	// rebuild with the new pre-rotation next frame. Other SUBOPTIMALs keep the swap chain.
	if (res == VK_SUBOPTIMAL_KHR && swap_chain->HasSurfaceRotationChanged())
		m_resize_requested = true;
	return true;
}

#ifdef __ANDROID__
void GSDeviceVK::ResetPhaseLoop(VkSwapchainKHR chain)
{
	m_phase_chain = chain;
	m_phase_loop = {};
	PanelSync::phase_offset.store(0, std::memory_order_relaxed);
	PanelSync::record.margin.store(0, std::memory_order_relaxed);
	PanelSync::record.shown.store(0, std::memory_order_relaxed);
	PanelSync::record.held.store(false, std::memory_order_relaxed);
}

void GSDeviceVK::FollowPresentation(VKSwapChain* swap_chain, u32 id, bool new_picture)
{
	// A new swap chain starts the phase again from the vsync; over a stop of the lock with the same chain, the
	// offset stays (the loop drops it when the display's period changes).
	if (const VkSwapchainKHR chain = swap_chain->GetSwapChain(); chain != m_phase_chain)
		ResetPhaseLoop(chain);
	const PanelSync::Follow follow = PanelSync::following.load(std::memory_order_relaxed);
	m_phase_loop.present(id, new_picture, follow, static_cast<u64>(Common::Timer::GetCurrentValue()),
		PanelSync::display_changes.load(std::memory_order_relaxed));
	if (follow == PanelSync::Follow::No)
	{
		PanelSync::record.held.store(false, std::memory_order_relaxed);
		return;
	}

	// The compositor reports a present a few refreshes after showing it; VK_INCOMPLETE keeps the rest for
	// the next present.
	VkPastPresentationTimingGOOGLE past[8];
	u32 count = static_cast<u32>(std::size(past));
	if (vkGetPastPresentationTimingGOOGLE(m_device, swap_chain->GetSwapChain(), &count, past) < 0)
		return;
	const s64 period = PanelSync::record.period.load(std::memory_order_relaxed);
	for (u32 i = 0; i < count; i++)
	{
		if (m_phase_loop.record(past[i].presentID,
				PanelSync::ShownMargin(static_cast<s64>(past[i].presentMargin), past[i].actualPresentTime, past[i].earliestPresentTime), period,
				past[i].actualPresentTime))
			PanelSync::phase_offset.store(m_phase_loop.offset, std::memory_order_relaxed);
	}
	PanelSync::record.margin.store(m_phase_loop.judged, std::memory_order_relaxed);
	PanelSync::record.shown.store(m_phase_loop.to_screen, std::memory_order_relaxed);
	PanelSync::record.held.store(m_phase_loop.held, std::memory_order_relaxed);
}
#endif

bool GSDeviceVK::WaitForPresentBefore(bool new_picture, u64 picture)
{
	// A picture counts once, when it is presented with its draws or first after them. A game that draws every second field
	// presents it again right away, or the other of its two buffers, with nothing drawn since: such a present always finds
	// the picture unfinished. Counted, it would make a GPU that finishes each picture within the game's two fields look
	// behind, and the GS thread would wait for every picture before it draws the next one, taking turns with the GPU.
	const bool counts = new_picture && picture > m_last_present_fence_counter;
	bool unfinished = false;
	bool found_behind = false;
	if (counts)
	{
		ScanForCommandBufferCompletion();
		unfinished = m_last_present_fence_counter > m_completed_fence_counter;
		// An earlier chain wait can have completed the previous present.
		found_behind = std::exchange(m_chain_found_behind, false);
	}
	const PresentJudgement judgement = JudgePresent(m_unfinished_presents, counts, unfinished, found_behind);
	if (!judgement.counts)
		return false;

	m_unfinished_presents = judgement.unfinished_presents;
	const u64 before = std::exchange(m_last_present_fence_counter, picture);
	// Not a GSPerfMon::GpuBlockingWaits, like the ring's wait in ActivateCommandBuffer, which it comes ahead of: the GPU
	// keeps the frame just submitted to work on.
	if (judgement.waits)
		WaitForSubmission(before);
	return true;
}

void GSDeviceVK::CommandBufferCompleted(u32 index)
{
	FrameResources& resources = m_frame_resources[index];

	for (auto& it : resources.cleanup_resources)
		it();
	resources.cleanup_resources.clear();

	ReadGPUTiming(index);
}

void GSDeviceVK::EndPacingChain()
{
	if (m_last_submit_failed)
		return;

	FlushDeferredDraws();
	const u64 draws = m_chain_draws + (m_draws_since_submit - m_chain_counted);
	if (m_last_submit_failed || !draws || draws * 8 < m_frame_draws_avg)
		return;

	m_command_ring.Expand([this]() {
		if (CreateCommandBuffers(true))
			return true;

		// None of the new slots has recorded commands or allocated descriptors yet.
		for (u32 i = DEFAULT_COMMAND_BUFFERS; i < NUM_COMMAND_BUFFERS; ++i)
		{
			FrameResources& resources = m_frame_resources[i];
			if (resources.fence)
				vkDestroyFence(m_device, resources.fence, nullptr);
			if (resources.command_pool)
				vkDestroyCommandPool(m_device, resources.command_pool, nullptr);
			resources = {};
		}
		Console.Warning("Vulkan: keeping the original command buffer count");
		return false;
	});

	ScanForCommandBufferCompletion();
	const u64 before = m_chain_counter;
	m_chain_counter = m_draws_since_submit ? GetCurrentFenceCounter() : GetCurrentFenceCounter() - 1;

	// A pass can span several marks. Exclude the draws up to this mark
	// when the pass eventually submits.
	m_chain_draws = 0;
	m_chain_counted = m_draws_since_submit;
	m_chain_pending = m_draws_since_submit != 0;
	if (before <= m_completed_fence_counter || !IsGPUBehind(m_unfinished_presents))
		return;

	if (m_last_present_fence_counter < m_chain_counter && m_last_present_fence_counter > m_completed_fence_counter)
		m_chain_found_behind = true;
	if (m_chain_pending)
		ExecuteCommandBuffer(false);
	if (!m_last_submit_failed)
		WaitForFenceCounter(before);
}

void GSDeviceVK::SubmitPacingChain()
{
	FlushDeferredDraws();
	if (HasPendingPacingChain() && !IsPresentHeld())
		ExecuteCommandBuffer(false);
}

void GSDeviceVK::ResetPacing()
{
	m_chain_counter = 0;
	m_chain_draws = 0;
	m_chain_counted = 0;
	m_chain_pending = false;
	m_chain_found_behind = false;
}

void GSDeviceVK::MoveToNextCommandBuffer()
{
	ActivateCommandBuffer(m_command_ring.Next(m_current_frame));
	InvalidateCachedState();
	SetInitialState(m_current_command_buffer);
}

u64 GSDeviceVK::ReuseAfter(u32 index) const
{
	return m_command_ring.ReuseAfter(m_next_fence_counter, m_frame_resources[index].fence_counter, GSPace::ChainSubmitEnabled());
}

void GSDeviceVK::ActivateCommandBuffer(u32 index)
{
	FrameResources& resources = m_frame_resources[index];

	// Wait for the GPU to finish with all resources for this command buffer. This one is the ring
	// coming round -- the pipeline is full -- not a stall anybody asked for, so it is deliberately
	// outside GSPerfMon::GpuBlockingWaits.
	const u64 wait = ReuseAfter(index);
	if (wait > m_completed_fence_counter)
	{
		if (wait == resources.fence_counter)
			WaitForCommandBufferCompletion(index);
		else
			WaitForSubmission(wait);
	}

	// Reset fence to unsignaled before starting.
	VkResult res = vkResetFences(m_device, 1, &resources.fence);
	if (res != VK_SUCCESS)
		LOG_VULKAN_ERROR(res, "vkResetFences failed: ");

	// Reset command pools to beginning since we can re-use the memory now
	res = vkResetCommandPool(m_device, resources.command_pool, 0);
	if (res != VK_SUCCESS)
		LOG_VULKAN_ERROR(res, "vkResetCommandPool failed: ");

	// The GPU is done with this frame, so recycle its descriptor sets wholesale: reset every link
	// of the chain and allocate from the first again. Cheaper than per-set frees, matches the
	// command-pool lifecycle, and keeps the links the frame grew -- a heavy frame pays for its
	// chain once rather than on every pass through.
	for (const VkDescriptorPool pool : resources.descriptor_pools)
	{
		res = vkResetDescriptorPool(m_device, pool, 0);
		if (res != VK_SUCCESS)
			LOG_VULKAN_ERROR(res, "vkResetDescriptorPool failed: ");
	}
	resources.descriptor_pool_cursor = 0;
	resources.descriptor_pool_cursor_sets = 0;

	// Enable commands to be recorded to the two buffers again.
	VkCommandBufferBeginInfo begin_info = {
		VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
	res = vkBeginCommandBuffer(resources.command_buffers[1], &begin_info);
	if (res != VK_SUCCESS)
		LOG_VULKAN_ERROR(res, "vkBeginCommandBuffer failed: ");

	StartGPUTiming(index);

	if (resources.pipeline_statistics_query == QueryState::Ready)
	{
		// Collect the pipeline statistics from the last time this cmdbuffer was used.
		resources.pipeline_statistics_query = QueryState::None;
		GPUPipelineStatistics stats{};
		VkResult ps_res =
			vkGetQueryPoolResults(m_device, m_pipeline_statistics_query_pool, index, 1,
				sizeof(stats), &stats, sizeof(u64), VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT);
		if (ps_res == VK_SUCCESS)
		{
			m_accumulated_gpu_pipeline_statistics.vs_invocations += stats.vs_invocations;
			m_accumulated_gpu_pipeline_statistics.ps_invocations += stats.ps_invocations;
		}
		else
		{
			LOG_VULKAN_ERROR(ps_res, "vkGetQueryPoolResults failed: ");
		}
	}

	if (m_gpu_pipeline_statistics_enabled)
	{
		pxAssert(resources.pipeline_statistics_query == QueryState::None);
		resources.pipeline_statistics_query = QueryState::Querying;
		vkCmdResetQueryPool(resources.command_buffers[1], m_pipeline_statistics_query_pool, index, 1);
		vkCmdBeginQuery(resources.command_buffers[1], m_pipeline_statistics_query_pool, index, 0);
	}

	resources.fence_counter = m_next_fence_counter++;
	resources.init_buffer_used = false;
	resources.ahead_used = false;

	m_current_frame = index;
	m_current_command_buffer = resources.command_buffers[1];
}

void GSDeviceVK::ExecuteCommandBuffer(WaitType wait_for_completion)
{
	if (m_last_submit_failed)
		return;

	const u32 current_frame = m_current_frame;
	SubmitCommandBuffer(nullptr);
	MoveToNextCommandBuffer();

	if (wait_for_completion != WaitType::None)
	{
		// Submit-and-wait: the GS thread is blocking out of turn, same population as
		// WaitForFenceCounter's.
		g_perfmon.Put(GSPerfMon::GpuBlockingWaits, 1);

		// Calibrate while we wait
		if (m_wants_new_timestamp_calibration)
			CalibrateSpinTimestamp();
		if (wait_for_completion == WaitType::Spin &&
			vkGetFenceStatus(m_device, m_frame_resources[current_frame].fence) == VK_NOT_READY)
		{
			Threading::SpinTimer spin;
			do
			{
				ShortSpin();
				spin.Check();
			} while (vkGetFenceStatus(m_device, m_frame_resources[current_frame].fence) == VK_NOT_READY);
			Threading::AddSpinTime(spin.End());
		}
		WaitForCommandBufferCompletion(current_frame);
	}

	// Push constants need to be refreshed each command buffer.
	m_dirty_flags |= DIRTY_FLAG_VS_PUSH_CONSTANTS;
}

void GSDeviceVK::DeferBufferDestruction(VkBuffer object, VmaAllocation allocation, VmaAllocator allocator)
{
	FrameResources& resources = m_frame_resources[m_current_frame];
	if (!allocator)
		allocator = m_allocator;
	resources.cleanup_resources.push_back([allocator, object, allocation]() {
		vmaDestroyBuffer(allocator, object, allocation);
	});
}

void GSDeviceVK::DeferFramebufferDestruction(VkFramebuffer object)
{
	FrameResources& resources = m_frame_resources[m_current_frame];
	resources.cleanup_resources.push_back([this, object]() { vkDestroyFramebuffer(m_device, object, nullptr); });
}

void GSDeviceVK::DeferImageDestruction(VkImage object, VmaAllocation allocation)
{
	FrameResources& resources = m_frame_resources[m_current_frame];
	resources.cleanup_resources.push_back(
		[this, object, allocation]() { vmaDestroyImage(m_allocator, object, allocation); });
}

void GSDeviceVK::DeferImageViewDestruction(VkImageView object)
{
	FrameResources& resources = m_frame_resources[m_current_frame];
	resources.cleanup_resources.push_back([this, object]() { vkDestroyImageView(m_device, object, nullptr); });
}

VKAPI_ATTR VkBool32 VKAPI_CALL DebugMessengerCallback(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
	VkDebugUtilsMessageTypeFlagsEXT messageType, const VkDebugUtilsMessengerCallbackDataEXT* pCallbackData,
	void* pUserData)
{
	if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT)
	{
		Console.Error("VK: debug report: (%s) %s",
			pCallbackData->pMessageIdName ? pCallbackData->pMessageIdName : "", pCallbackData->pMessage);
	}
	else if (severity & (VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT))
	{
		Console.Warning("VK: debug report: (%s) %s",
			pCallbackData->pMessageIdName ? pCallbackData->pMessageIdName : "", pCallbackData->pMessage);
	}
	else if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT)
	{
		Console.WriteLn("VK: debug report: (%s) %s",
			pCallbackData->pMessageIdName ? pCallbackData->pMessageIdName : "", pCallbackData->pMessage);
	}
	else
	{
		DevCon.WriteLn("VK: debug report: (%s) %s",
			pCallbackData->pMessageIdName ? pCallbackData->pMessageIdName : "", pCallbackData->pMessage);
	}

	return VK_FALSE;
}

bool GSDeviceVK::EnableDebugUtils()
{
	// Already enabled?
	if (m_debug_messenger_callback != VK_NULL_HANDLE)
		return true;

	// Check for presence of the functions before calling
	if (!vkCreateDebugUtilsMessengerEXT || !vkDestroyDebugUtilsMessengerEXT || !vkSubmitDebugUtilsMessageEXT)
	{
		return false;
	}

	VkDebugUtilsMessengerCreateInfoEXT messenger_info = {VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT,
		nullptr, 0,
		VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
			VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT,
		VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT |
			VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT,
		DebugMessengerCallback, nullptr};

	const VkResult res =
		vkCreateDebugUtilsMessengerEXT(m_instance, &messenger_info, nullptr, &m_debug_messenger_callback);
	if (res != VK_SUCCESS)
	{
		LOG_VULKAN_ERROR(res, "vkCreateDebugUtilsMessengerEXT failed: ");
		return false;
	}

	return true;
}

void GSDeviceVK::DisableDebugUtils()
{
	if (m_debug_messenger_callback != VK_NULL_HANDLE)
	{
		vkDestroyDebugUtilsMessengerEXT(m_instance, m_debug_messenger_callback, nullptr);
		m_debug_messenger_callback = VK_NULL_HANDLE;
	}
}

bool GSDeviceVK::MatchesDepthStencilLoadOps() const
{
	return IsDeviceMali() && m_device_driver_properties.driverID != VK_DRIVER_ID_MESA_PANVK && !IsDeviceMaliSX2();
}

VkRenderPass GSDeviceVK::CreateCachedRenderPass(RenderPassCacheKey requested)
{
	// The pass is cached under the ops asked for; `key` is what the driver is given.
	RenderPassCacheKey key = requested;
	LateDepthStencilClear late_clear = {};
	const VkFormat depth_format = static_cast<VkFormat>(key.depth_format);
	const bool has_stencil = (depth_format == VK_FORMAT_D32_SFLOAT_S8_UINT ||
	                          depth_format == VK_FORMAT_D24_UNORM_S8_UINT || depth_format == VK_FORMAT_D16_UNORM_S8_UINT);
	if (!has_stencil && key.depth_load_op != key.stencil_load_op && MatchesDepthStencilLoadOps())
	{
		// No stencil aspect, so the ops mean nothing, but keep handing Arm's driver matching ones as it always got.
		key.stencil_load_op = key.depth_load_op;
		key.stencil_store_op = key.depth_store_op;
	}
	else if (has_stencil && key.depth_load_op != key.stencil_load_op && MatchesDepthStencilLoadOps())
	{
		// An unread aspect takes the other's op. CLEAR + LOAD becomes LOAD for both, with the clear done in the pass.
		if (key.depth_load_op == VK_ATTACHMENT_LOAD_OP_DONT_CARE)
			key.depth_load_op = key.stencil_load_op;
		else if (key.stencil_load_op == VK_ATTACHMENT_LOAD_OP_DONT_CARE)
			key.stencil_load_op = key.depth_load_op;
		else
		{
			late_clear.aspects = (key.depth_load_op == VK_ATTACHMENT_LOAD_OP_CLEAR) ? VK_IMAGE_ASPECT_DEPTH_BIT :
			                                                                          VK_IMAGE_ASPECT_STENCIL_BIT;
			late_clear.attachment = (key.color_format != VK_FORMAT_UNDEFINED) ? 1u : 0u;
			key.depth_load_op = VK_ATTACHMENT_LOAD_OP_LOAD;
			key.stencil_load_op = VK_ATTACHMENT_LOAD_OP_LOAD;
		}
		// Either aspect's contents may be wanted later, so a store asked for one is kept for both.
		if (key.depth_store_op == VK_ATTACHMENT_STORE_OP_STORE || key.stencil_store_op == VK_ATTACHMENT_STORE_OP_STORE)
		{
			key.depth_store_op = VK_ATTACHMENT_STORE_OP_STORE;
			key.stencil_store_op = VK_ATTACHMENT_STORE_OP_STORE;
		}
	}

	VkAttachmentReference color_reference;
	VkAttachmentReference* color_reference_ptr = nullptr;
	VkAttachmentReference depth_reference;
	VkAttachmentReference* depth_reference_ptr = nullptr;
	std::array<VkAttachmentReference, 2> input_reference;
	u32 num_subpass_inputs = 0;
	// The framebuffer-local self-dependency is what makes a pipeline barrier inside the pass legal.
	// The rasterization-order road issues none and needs none. The in-tile read WITHOUT the extension
	// (PowerVR, VulkanDeviceRules::ordered_input_attachment_read) keeps it anyway. Nothing on that
	// road is expected to issue an in-pass barrier (offset reads are copied, and the depth feedback
	// loop stays off without rasterization-order depth access), so this is a no-cost guard that keeps
	// any barrier that does reach SendHWDraw valid rather than undefined.
	// V3DV needs it: a draw that reads its own depth keeps its barriers there.
	const bool self_dependency = !m_features.framebuffer_fetch ||
	                             !m_optional_extensions.vk_ext_rasterization_order_attachment_access;
	std::array<VkSubpassDependency, 3> subpass_dependency;
	u32 num_subpass_dependencies = 0;
	std::array<VkAttachmentDescription, 2> attachments;
	u32 num_attachments = 0;
	if (key.color_format != VK_FORMAT_UNDEFINED)
	{
		const VkImageLayout layout =
			key.color_feedback_loop ? (UseFeedbackLoopLayout() ? VK_IMAGE_LAYOUT_ATTACHMENT_FEEDBACK_LOOP_OPTIMAL_EXT :
																 VK_IMAGE_LAYOUT_GENERAL) :
									  VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
		attachments[num_attachments] = {0, static_cast<VkFormat>(key.color_format), VK_SAMPLE_COUNT_1_BIT,
			static_cast<VkAttachmentLoadOp>(key.color_load_op), static_cast<VkAttachmentStoreOp>(key.color_store_op),
			VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE, layout, layout};
		color_reference.attachment = num_attachments;
		color_reference.layout = layout;
		color_reference_ptr = &color_reference;

		if (key.color_feedback_loop)
		{
			if (!UseFeedbackLoopLayout())
			{
				input_reference[num_subpass_inputs].attachment = num_attachments;
				input_reference[num_subpass_inputs].layout = layout;
				num_subpass_inputs++;
			}

			if (self_dependency)
			{
				// don't need the framebuffer-local dependency when we have rasterization order attachment access
				subpass_dependency[num_subpass_dependencies].srcSubpass = 0;
				subpass_dependency[num_subpass_dependencies].dstSubpass = 0;
				subpass_dependency[num_subpass_dependencies].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
				subpass_dependency[num_subpass_dependencies].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
				subpass_dependency[num_subpass_dependencies].srcAccessMask =
					VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
				subpass_dependency[num_subpass_dependencies].dstAccessMask =
					UseFeedbackLoopLayout() ? VK_ACCESS_SHADER_READ_BIT : VK_ACCESS_INPUT_ATTACHMENT_READ_BIT;
				subpass_dependency[num_subpass_dependencies].dependencyFlags =
					UseFeedbackLoopLayout() ? (VK_DEPENDENCY_BY_REGION_BIT | VK_DEPENDENCY_FEEDBACK_LOOP_BIT_EXT) :
											  VK_DEPENDENCY_BY_REGION_BIT;
				num_subpass_dependencies++;
			}
		}

		num_attachments++;
	}
	if (key.depth_format != VK_FORMAT_UNDEFINED)
	{
		const VkImageLayout layout =
			key.depth_sampling ?
				((m_features.depth_feedback && UseFeedbackLoopLayout()) ?
					VK_IMAGE_LAYOUT_ATTACHMENT_FEEDBACK_LOOP_OPTIMAL_EXT :
					VK_IMAGE_LAYOUT_GENERAL) :
				VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
		attachments[num_attachments] = {0, static_cast<VkFormat>(key.depth_format), VK_SAMPLE_COUNT_1_BIT,
			static_cast<VkAttachmentLoadOp>(key.depth_load_op), static_cast<VkAttachmentStoreOp>(key.depth_store_op),
			static_cast<VkAttachmentLoadOp>(key.stencil_load_op),
			static_cast<VkAttachmentStoreOp>(key.stencil_store_op), layout, layout};
		depth_reference.attachment = num_attachments;
		depth_reference.layout = layout;
		depth_reference_ptr = &depth_reference;

		if (key.depth_sampling)
		{
			if (!UseFeedbackLoopLayout())
			{
				input_reference[num_subpass_inputs].attachment = num_attachments;
				input_reference[num_subpass_inputs].layout = layout;
				num_subpass_inputs++;
			}

			if (self_dependency)
			{
				// don't need the framebuffer-local dependency when we have rasterization order attachment access
				subpass_dependency[num_subpass_dependencies].srcSubpass = 0;
				subpass_dependency[num_subpass_dependencies].dstSubpass = 0;
				subpass_dependency[num_subpass_dependencies].srcStageMask =
					VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
				subpass_dependency[num_subpass_dependencies].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
				subpass_dependency[num_subpass_dependencies].srcAccessMask =
					VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
				subpass_dependency[num_subpass_dependencies].dstAccessMask =
					UseFeedbackLoopLayout() ? VK_ACCESS_SHADER_READ_BIT : VK_ACCESS_INPUT_ATTACHMENT_READ_BIT;
				subpass_dependency[num_subpass_dependencies].dependencyFlags =
					UseFeedbackLoopLayout() ? (VK_DEPENDENCY_BY_REGION_BIT | VK_DEPENDENCY_FEEDBACK_LOOP_BIT_EXT) :
											  VK_DEPENDENCY_BY_REGION_BIT;
				num_subpass_dependencies++;
			}
		}

		num_attachments++;
	}

	// The incoming edge. A render pass that declares no dependency from VK_SUBPASS_EXTERNAL gets an
	// implicit one, and the implicit one's FIRST synchronization scope is srcStageMask =
	// TOP_OF_PIPE, srcAccessMask = 0 -- it performs no availability operation, so nothing recorded
	// before the pass is ordered ahead of the pass's attachment accesses.
	//
	// Almost everywhere that costs nothing, because the backend moves an attachment's LAYOUT before
	// it binds it and the transition barrier carries the real scopes. It costs where the layout does
	// NOT move: GSTextureVK::TransitionToLayout returns early when the layout is unchanged, so two
	// render passes in a row that use the same image as the same kind of attachment emit no barrier
	// of any kind, and the second pass's LOAD races the first pass's stores. That can happen when a
	// pass ends for something other than a change of target and the next one opens on the same target.
	//
	// So declare what the implicit dependency only pretends to be: its destination scope unchanged,
	// with a first scope that actually names the framebuffer-space stages the earlier pass wrote in.
	// BY_REGION keeps it framebuffer-LOCAL, which is the point on a tiler -- the ordering wanted is
	// per-tile (one pass writes pixel (x,y) and the next loads pixel (x,y)), so an implementation is
	// still free to keep the attachment resident in tile memory across the two passes instead of
	// storing and reloading it. A blanket barrier between passes forbids exactly that.
	//
	// The outgoing (subpass -> EXTERNAL) direction is deliberately not declared: every consumer of
	// an attachment outside a render pass -- a compute sample, a transfer copy, a fragment sample --
	// reaches the image through a layout transition, and those carry their own scopes.
	if (num_attachments > 0)
	{
		VkSubpassDependency& dep = subpass_dependency[num_subpass_dependencies++];
		dep = {};
		dep.srcSubpass = VK_SUBPASS_EXTERNAL;
		dep.dstSubpass = 0;
		if (color_reference_ptr)
		{
			dep.srcStageMask |= VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
			dep.dstStageMask |= VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
			dep.srcAccessMask |= VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
			dep.dstAccessMask |= VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
		}
		if (depth_reference_ptr)
		{
			constexpr VkPipelineStageFlags ds_stages =
				VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
			dep.srcStageMask |= ds_stages;
			dep.dstStageMask |= ds_stages;
			dep.srcAccessMask |=
				VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
			dep.dstAccessMask |=
				VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
		}
		// subpassLoad reads the fragment's own coordinate, so this stays framebuffer-local too.
		if (num_subpass_inputs > 0)
		{
			dep.dstStageMask |= VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
			dep.dstAccessMask |= VK_ACCESS_INPUT_ATTACHMENT_READ_BIT;
		}
		// The other road to the same read. With VK_EXT_attachment_feedback_loop_layout the
		// attachment is not a subpass input at all -- num_subpass_inputs is zero and the shader
		// SAMPLES the attachment, which is VK_ACCESS_SHADER_READ in the fragment stage, not
		// INPUT_ATTACHMENT_READ. So it needs naming separately, and the two are mutually
		// exclusive by construction (the input reference above is only built when
		// UseFeedbackLoopLayout() is false).
		//
		// The layout transition does not cover it. Both passes use the same image in the same
		// FEEDBACK_LOOP_OPTIMAL layout, and TransitionToLayout returns early when the layout is
		// unchanged, so two consecutive feedback passes on the same target -- any pass end that
		// is not a target switch: a texture upload, a copy, DATE, colclip -- emit no barrier at
		// all between the first pass's colour writes and the second pass's sampler reads of the
		// same pixels. The framebuffer-local self-dependency built above only orders a pass
		// against itself.
		if (key.color_feedback_loop && UseFeedbackLoopLayout())
		{
			dep.dstStageMask |= VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
			dep.dstAccessMask |= VK_ACCESS_SHADER_READ_BIT;
		}
		dep.dependencyFlags = VK_DEPENDENCY_BY_REGION_BIT;
	}

	// The flag says that the subpass may hold pipelines created with the rasterization-order blend flag
	// (AddFeedbackLoopState). The in-tile read binds such pipelines, and never uses the feedback loop
	// layout. A declared loop uses that layout even where the extension is present, and binds them only on
	// a driver that orders overlapping primitives on request. On any other driver no pipeline in a declared
	// loop carries the blend flag, so the subpass does not declare it.
	VkSubpassDescriptionFlags subpass_flags =
		(key.color_feedback_loop && m_optional_extensions.vk_ext_rasterization_order_attachment_access &&
			(!UseFeedbackLoopLayout() || m_features.declared_loop_overlap_needs_raster_order)) ?
			VK_SUBPASS_DESCRIPTION_RASTERIZATION_ORDER_ATTACHMENT_COLOR_ACCESS_BIT_EXT :
			0;
	// Mobile ordered depth feedback: on the framebuffer_fetch path the depth self-dependency above
	// is skipped, so declare ordered depth access here to make the in-tile subpassLoad of depth
	// coherent (mirror of the colour flag). Gated on depth_feedback (HWROV) so it never fires when
	// the toggle is off; the pipeline built for this pass sets the matching depth-stencil flag.
	if (key.depth_sampling && m_features.depth_feedback && m_features.framebuffer_fetch &&
		m_optional_extensions.vk_ext_roaa_depth)
		subpass_flags |= VK_SUBPASS_DESCRIPTION_RASTERIZATION_ORDER_ATTACHMENT_DEPTH_ACCESS_BIT_EXT;
	const VkSubpassDescription subpass = {subpass_flags, VK_PIPELINE_BIND_POINT_GRAPHICS, num_subpass_inputs,
		num_subpass_inputs ? input_reference.data() : nullptr, color_reference_ptr ? 1u : 0u,
		color_reference_ptr ? color_reference_ptr : nullptr, nullptr, depth_reference_ptr, 0, nullptr};
	const VkRenderPassCreateInfo pass_info = {VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, nullptr, 0u, num_attachments,
		attachments.data(), 1u, &subpass, num_subpass_dependencies, num_subpass_dependencies ? subpass_dependency.data() : nullptr};

	VkRenderPass pass;
	const VkResult res = vkCreateRenderPass(m_device, &pass_info, nullptr, &pass);
	if (res != VK_SUCCESS)
	{
		LOG_VULKAN_ERROR(res, "vkCreateRenderPass failed: ");
		return VK_NULL_HANDLE;
	}

	m_render_pass_cache.emplace(requested.key, pass);
	if (late_clear.aspects != 0)
		m_late_depth_stencil_clears.emplace(pass, late_clear);
	return pass;
}

static constexpr std::string_view SPIN_SHADER = R"(
#version 460 core

layout(std430, set=0, binding=0) buffer SpinBuffer { uint spin[]; };
layout(push_constant) uniform constants { uint cycles; };
layout(local_size_x = 1, local_size_y = 1, local_size_z = 1) in;

void main()
{
	uint value = spin[0];
	// The compiler doesn't know, but spin[0] == 0, so this loop won't actually go anywhere
	for (uint i = 0; i < cycles; i++)
		value = spin[value];
	// Store the result back to the buffer so the compiler can't optimize it away
	spin[0] = value;
}
)";

bool GSDeviceVK::InitSpinResources()
{
	if (!m_spinning_supported)
		return true;

	// TODO: Move to safe destroy functions, use scoped guard.

	VkResult res;
#define CHECKED_CREATE(create_fn, create_struct, output_struct) \
	do \
	{ \
		if ((res = create_fn(m_device, create_struct, nullptr, output_struct)) != VK_SUCCESS) \
		{ \
			LOG_VULKAN_ERROR(res, #create_fn " failed: "); \
			return false; \
		} \
	} while (0)

	VkDescriptorSetLayoutBinding set_layout_binding = {};
	set_layout_binding.binding = 0;
	set_layout_binding.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
	set_layout_binding.descriptorCount = 1;
	set_layout_binding.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
	VkDescriptorSetLayoutCreateInfo desc_set_layout_create = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
	desc_set_layout_create.bindingCount = 1;
	desc_set_layout_create.pBindings = &set_layout_binding;
	CHECKED_CREATE(vkCreateDescriptorSetLayout, &desc_set_layout_create, &m_spin_descriptor_set_layout);

	const VkPushConstantRange push_constant_range = {VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(u32)};
	VkPipelineLayoutCreateInfo pl_layout_create = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
	pl_layout_create.setLayoutCount = 1;
	pl_layout_create.pSetLayouts = &m_spin_descriptor_set_layout;
	pl_layout_create.pushConstantRangeCount = 1;
	pl_layout_create.pPushConstantRanges = &push_constant_range;
	CHECKED_CREATE(vkCreatePipelineLayout, &pl_layout_create, &m_spin_pipeline_layout);

	VkShaderModule shader_module = g_vulkan_shader_cache->GetComputeShader(SPIN_SHADER);
	if (shader_module == VK_NULL_HANDLE)
		return false;

	Vulkan::SetObjectName(m_device, shader_module, "Spin Shader");

	VkComputePipelineCreateInfo pl_create = {VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
	pl_create.layout = m_spin_pipeline_layout;
	pl_create.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
	pl_create.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
	pl_create.stage.pName = "main";
	pl_create.stage.module = shader_module;
	res = vkCreateComputePipelines(m_device, VK_NULL_HANDLE, 1, &pl_create, nullptr, &m_spin_pipeline);
	vkDestroyShaderModule(m_device, shader_module, nullptr);
	if (res != VK_SUCCESS)
	{
		LOG_VULKAN_ERROR(res, "vkCreateComputePipelines failed: ");
		return false;
	}
	Vulkan::SetObjectName(m_device, m_spin_pipeline, "Spin Pipeline");

	VmaAllocationCreateInfo buf_vma_create = {};
	buf_vma_create.usage = VMA_MEMORY_USAGE_GPU_ONLY;
	VkBufferCreateInfo buf_create = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
	buf_create.size = 4;
	buf_create.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
	if ((res = vmaCreateBuffer(m_allocator, &buf_create, &buf_vma_create, &m_spin_buffer, &m_spin_buffer_allocation,
			 nullptr)) != VK_SUCCESS)
	{
		LOG_VULKAN_ERROR(res, "vmaCreateBuffer failed: ");
		return false;
	}
	Vulkan::SetObjectName(m_device, m_spin_buffer, "Spin Buffer");

	VkDescriptorSetAllocateInfo desc_set_allocate = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
	desc_set_allocate.descriptorPool = m_global_descriptor_pool;
	desc_set_allocate.descriptorSetCount = 1;
	desc_set_allocate.pSetLayouts = &m_spin_descriptor_set_layout;
	if ((res = vkAllocateDescriptorSets(m_device, &desc_set_allocate, &m_spin_descriptor_set)) != VK_SUCCESS)
	{
		LOG_VULKAN_ERROR(res, "vkAllocateDescriptorSets failed: ");
		return false;
	}
	const VkDescriptorBufferInfo desc_buffer_info = {m_spin_buffer, 0, VK_WHOLE_SIZE};
	VkWriteDescriptorSet desc_set_write = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
	desc_set_write.dstSet = m_spin_descriptor_set;
	desc_set_write.dstBinding = 0;
	desc_set_write.descriptorCount = 1;
	desc_set_write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
	desc_set_write.pBufferInfo = &desc_buffer_info;
	vkUpdateDescriptorSets(m_device, 1, &desc_set_write, 0, nullptr);

	for (SpinResources& resources : m_spin_resources)
	{
		u32 index = &resources - &m_spin_resources[0];
		VkCommandPoolCreateInfo pool_info = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
		pool_info.queueFamilyIndex = m_spin_queue_family_index;
		CHECKED_CREATE(vkCreateCommandPool, &pool_info, &resources.command_pool);
		Vulkan::SetObjectName(m_device, resources.command_pool, "Spin Command Pool %u", index);

		VkCommandBufferAllocateInfo buffer_info = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
		buffer_info.commandPool = resources.command_pool;
		buffer_info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
		buffer_info.commandBufferCount = 1;
		res = vkAllocateCommandBuffers(m_device, &buffer_info, &resources.command_buffer);
		if (res != VK_SUCCESS)
		{
			LOG_VULKAN_ERROR(res, "vkAllocateCommandBuffers failed: ");
			return false;
		}
		Vulkan::SetObjectName(m_device, resources.command_buffer, "Spin Command Buffer %u", index);

		VkFenceCreateInfo fence_info = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
		fence_info.flags = VK_FENCE_CREATE_SIGNALED_BIT;
		CHECKED_CREATE(vkCreateFence, &fence_info, &resources.fence);
		Vulkan::SetObjectName(m_device, resources.fence, "Spin Fence %u", index);

		if (!m_spin_queue_is_graphics_queue)
		{
			VkSemaphoreCreateInfo sem_info = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
			CHECKED_CREATE(vkCreateSemaphore, &sem_info, &resources.semaphore);
			Vulkan::SetObjectName(m_device, resources.semaphore, "Draw to Spin Semaphore %u", index);
		}
	}

#undef CHECKED_CREATE
	return true;
}

void GSDeviceVK::DestroySpinResources()
{
#define CHECKED_DESTROY(destructor, obj) \
	do \
	{ \
		if (obj != VK_NULL_HANDLE) \
		{ \
			destructor(m_device, obj, nullptr); \
			obj = VK_NULL_HANDLE; \
		} \
	} while (0)

	if (m_spin_buffer)
	{
		vmaDestroyBuffer(m_allocator, m_spin_buffer, m_spin_buffer_allocation);
		m_spin_buffer = VK_NULL_HANDLE;
		m_spin_buffer_allocation = VK_NULL_HANDLE;
	}
	CHECKED_DESTROY(vkDestroyPipeline, m_spin_pipeline);
	CHECKED_DESTROY(vkDestroyPipelineLayout, m_spin_pipeline_layout);
	CHECKED_DESTROY(vkDestroyDescriptorSetLayout, m_spin_descriptor_set_layout);
	if (m_spin_descriptor_set != VK_NULL_HANDLE)
	{
		vkFreeDescriptorSets(m_device, m_global_descriptor_pool, 1, &m_spin_descriptor_set);
		m_spin_descriptor_set = VK_NULL_HANDLE;
	}
	for (SpinResources& resources : m_spin_resources)
	{
		CHECKED_DESTROY(vkDestroySemaphore, resources.semaphore);
		CHECKED_DESTROY(vkDestroyFence, resources.fence);
		if (resources.command_buffer != VK_NULL_HANDLE)
		{
			vkFreeCommandBuffers(m_device, resources.command_pool, 1, &resources.command_buffer);
			resources.command_buffer = VK_NULL_HANDLE;
		}
		CHECKED_DESTROY(vkDestroyCommandPool, resources.command_pool);
	}
#undef CHECKED_DESTROY
}

void GSDeviceVK::WaitForSpinCompletion(u32 index)
{
	SpinResources& resources = m_spin_resources[index];
	if (!resources.in_progress)
		return;

	const VkResult res = vkWaitForFences(m_device, 1, &resources.fence, VK_TRUE, UINT64_MAX);
	if (res != VK_SUCCESS)
	{
		LOG_VULKAN_ERROR(res, "vkWaitForFences failed: ");
		if (res == VK_ERROR_DEVICE_LOST)
			ReportDeviceFault();
		m_last_submit_failed = true;
		return;
	}
	SpinCommandCompleted(index);
}

void GSDeviceVK::SpinCommandCompleted(u32 index)
{
	SpinResources& resources = m_spin_resources[index];
	resources.in_progress = false;
	const u32 timestamp_base = (index + NUM_COMMAND_BUFFERS) * 2;
	std::array<u64, 2> timestamps;
	const VkResult res =
		vkGetQueryPoolResults(m_device, m_timestamp_query_pool, timestamp_base, static_cast<u32>(timestamps.size()),
			sizeof(timestamps), timestamps.data(), sizeof(u64), VK_QUERY_RESULT_64_BIT);
	if (res == VK_SUCCESS)
	{
		u64 begin, end;
		if (m_optional_extensions.vk_calibrated_timestamps)
		{
			begin = timestamps[0] * m_spin_timestamp_scale + m_spin_timestamp_offset;
			end = timestamps[1] * m_spin_timestamp_scale + m_spin_timestamp_offset;
		}
		else
		{
			begin = timestamps[0] * m_spin_timestamp_scale;
			end = timestamps[1] * m_spin_timestamp_scale;
		}
		m_spin_manager.SpinCompleted(resources.cycles, begin, end);
	}
	else
	{
		LOG_VULKAN_ERROR(res, "vkGetQueryPoolResults failed: ");
	}
}

void GSDeviceVK::SubmitSpinCommand(u32 index, u32 cycles)
{
	SpinResources& resources = m_spin_resources[index];
	VkResult res;

	// Reset fence to unsignaled before starting.
	if ((res = vkResetFences(m_device, 1, &resources.fence)) != VK_SUCCESS)
		LOG_VULKAN_ERROR(res, "vkResetFences failed: ");

	// Reset command pools to beginning since we can re-use the memory now
	if ((res = vkResetCommandPool(m_device, resources.command_pool, 0)) != VK_SUCCESS)
		LOG_VULKAN_ERROR(res, "vkResetCommandPool failed: ");

	// Enable commands to be recorded to the two buffers again.
	VkCommandBufferBeginInfo begin_info = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
	begin_info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
	if ((res = vkBeginCommandBuffer(resources.command_buffer, &begin_info)) != VK_SUCCESS)
		LOG_VULKAN_ERROR(res, "vkBeginCommandBuffer failed: ");

	if (!m_spin_buffer_initialized)
	{
		m_spin_buffer_initialized = true;
		vkCmdFillBuffer(resources.command_buffer, m_spin_buffer, 0, VK_WHOLE_SIZE, 0);
		VkBufferMemoryBarrier barrier = {VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
		barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
		barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
		barrier.srcQueueFamilyIndex = m_spin_queue_family_index;
		barrier.dstQueueFamilyIndex = m_spin_queue_family_index;
		barrier.buffer = m_spin_buffer;
		barrier.offset = 0;
		barrier.size = VK_WHOLE_SIZE;
		vkCmdPipelineBarrier(resources.command_buffer, VK_PIPELINE_STAGE_TRANSFER_BIT,
			VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, nullptr, 1, &barrier, 0, nullptr);
	}

	if (m_spin_queue_is_graphics_queue)
		vkCmdPipelineBarrier(resources.command_buffer, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
			VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 0, nullptr);

	const u32 timestamp_base = (index + NUM_COMMAND_BUFFERS) * 2;
	vkCmdResetQueryPool(resources.command_buffer, m_timestamp_query_pool, timestamp_base, 2);
	vkCmdWriteTimestamp(
		resources.command_buffer, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, m_timestamp_query_pool, timestamp_base);
	vkCmdPushConstants(
		resources.command_buffer, m_spin_pipeline_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(u32), &cycles);
	vkCmdBindPipeline(resources.command_buffer, VK_PIPELINE_BIND_POINT_COMPUTE, m_spin_pipeline);
	vkCmdBindDescriptorSets(resources.command_buffer, VK_PIPELINE_BIND_POINT_COMPUTE, m_spin_pipeline_layout, 0, 1,
		&m_spin_descriptor_set, 0, nullptr);
	vkCmdDispatch(resources.command_buffer, 1, 1, 1);
	vkCmdWriteTimestamp(
		resources.command_buffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, m_timestamp_query_pool, timestamp_base + 1);

	if ((res = vkEndCommandBuffer(resources.command_buffer)) != VK_SUCCESS)
		LOG_VULKAN_ERROR(res, "vkEndCommandBuffer failed: ");

	VkSubmitInfo submit_info = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
	submit_info.commandBufferCount = 1;
	submit_info.pCommandBuffers = &resources.command_buffer;
	VkPipelineStageFlags sema_waits[] = {VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT};
	if (!m_spin_queue_is_graphics_queue)
	{
		submit_info.waitSemaphoreCount = 1;
		submit_info.pWaitSemaphores = &resources.semaphore;
		submit_info.pWaitDstStageMask = sema_waits;
	}
	vkQueueSubmit(m_spin_queue, 1, &submit_info, resources.fence);
	resources.in_progress = true;
	resources.cycles = cycles;
}

void GSDeviceVK::CalibrateSpinTimestamp()
{
	if (!m_optional_extensions.vk_calibrated_timestamps)
		return;
	VkCalibratedTimestampInfoKHR infos[2] = {
		{VK_STRUCTURE_TYPE_CALIBRATED_TIMESTAMP_INFO_KHR, nullptr, VK_TIME_DOMAIN_DEVICE_KHR},
		{VK_STRUCTURE_TYPE_CALIBRATED_TIMESTAMP_INFO_KHR, nullptr, m_calibrated_timestamp_type},
	};
	u64 timestamps[2];
	u64 maxDeviation;
	constexpr u64 MAX_MAX_DEVIATION = 100000; // 100us
	for (int i = 0; i < 4; i++) // 4 tries to get under MAX_MAX_DEVIATION
	{
		const VkResult res = m_get_calibrated_timestamps(m_device, std::size(infos), infos, timestamps, &maxDeviation);
		if (res != VK_SUCCESS)
		{
			LOG_VULKAN_ERROR(res, "vkGetCalibratedTimestamps failed: ");
			return;
		}
		if (maxDeviation < MAX_MAX_DEVIATION)
			break;
	}
	if (maxDeviation >= MAX_MAX_DEVIATION)
		Console.Warning("vkGetCalibratedTimestamps returned high max deviation of %lluus", maxDeviation / 1000);
	const double gpu_time = timestamps[0] * m_spin_timestamp_scale;
#ifdef _WIN32
	const double cpu_time = timestamps[1] * m_queryperfcounter_to_ns;
#else
	const double cpu_time = timestamps[1];
#endif
	m_spin_timestamp_offset = cpu_time - gpu_time;
}

u64 GSDeviceVK::GetCPUTimestamp()
{
#ifdef _WIN32
	LARGE_INTEGER value = {};
	QueryPerformanceCounter(&value);
	return static_cast<u64>(static_cast<double>(value.QuadPart) * m_queryperfcounter_to_ns);
#else
#ifdef CLOCK_MONOTONIC_RAW
	const bool use_raw = m_calibrated_timestamp_type == VK_TIME_DOMAIN_CLOCK_MONOTONIC_RAW_KHR;
	const clockid_t clock = use_raw ? CLOCK_MONOTONIC_RAW : CLOCK_MONOTONIC;
#else
	const clockid_t clock = CLOCK_MONOTONIC;
#endif
	timespec ts = {};
	clock_gettime(clock, &ts);
	return static_cast<u64>(ts.tv_sec) * 1000000000 + ts.tv_nsec;
#endif
}

bool GSDeviceVK::AllocatePreinitializedGPUBuffer(u32 size, VkBuffer* gpu_buffer, VmaAllocation* gpu_allocation,
	VkBufferUsageFlags gpu_usage, const std::function<void(void*)>& fill_callback)
{
	// Try to place the fixed index buffer in GPU local memory.
	// Use the staging buffer to copy into it.

	const VkBufferCreateInfo cpu_bci = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, nullptr, 0, size,
		VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VK_SHARING_MODE_EXCLUSIVE};
	const VmaAllocationCreateInfo cpu_aci = {VMA_ALLOCATION_CREATE_MAPPED_BIT, VMA_MEMORY_USAGE_CPU_ONLY, 0, 0};
	VkBuffer cpu_buffer;
	VmaAllocation cpu_allocation;
	VmaAllocationInfo cpu_ai;
	VkResult res = vmaCreateBuffer(m_allocator, &cpu_bci, &cpu_aci, &cpu_buffer, &cpu_allocation, &cpu_ai);
	if (res != VK_SUCCESS)
	{
		LOG_VULKAN_ERROR(res, "vmaCreateBuffer() for CPU expand buffer failed: ");
		return false;
	}

	const VkBufferCreateInfo gpu_bci = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, nullptr, 0, size,
		VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, VK_SHARING_MODE_EXCLUSIVE};
	const VmaAllocationCreateInfo gpu_aci = {0, VMA_MEMORY_USAGE_GPU_ONLY, 0, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT};
	VmaAllocationInfo ai;
	res = vmaCreateBuffer(m_allocator, &gpu_bci, &gpu_aci, gpu_buffer, gpu_allocation, &ai);
	if (res != VK_SUCCESS)
	{
		LOG_VULKAN_ERROR(res, "vmaCreateBuffer() for expand buffer failed: ");
		vmaDestroyBuffer(m_allocator, cpu_buffer, cpu_allocation);
		return false;
	}

	const VkBufferCopy buf_copy = {0u, 0u, size};
	fill_callback(cpu_ai.pMappedData);
	vmaFlushAllocation(m_allocator, cpu_allocation, 0, size);
	const VkCommandBuffer cmdbuf = GetCurrentInitCommandBuffer();
	vkCmdCopyBuffer(cmdbuf, cpu_buffer, *gpu_buffer, 1, &buf_copy);

	// The init buffer is submitted ahead of the draw buffer in the same vkQueueSubmit, which orders
	// nothing on its own: the first draw that binds this index buffer could read it before the copy
	// lands. Synchronization validation reports it on the first frame.
	const VkBufferMemoryBarrier barrier = {VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER, nullptr,
		VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_INDEX_READ_BIT, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED,
		*gpu_buffer, 0, size};
	vkCmdPipelineBarrier(cmdbuf, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_VERTEX_INPUT_BIT, 0, 0, nullptr,
		1, &barrier, 0, nullptr);
	DeferBufferDestruction(cpu_buffer, cpu_allocation);
	return true;
}


std::vector<GSAdapterInfo> GSDeviceVK::GetAdapterInfo()
{
	GPUList gpus = EnumerateGPUs();
	std::vector<GSAdapterInfo> ret;
	ret.reserve(gpus.size());
	for (auto& [physical_device, ai] : gpus)
		ret.push_back(std::move(ai));
	return ret;
}

bool GSDeviceVK::IsSuitableDefaultRenderer()
{
	GPUList gpus = EnumerateGPUs();
	if (gpus.empty())
	{
		// No adapters, not gonna be able to use VK.
		return false;
	}

	// Check the first GPU, should be enough.
	const std::string& name = gpus.front().second.name;
	INFO_LOG("Using Vulkan GPU '{}' for automatic renderer check.", name);

	// Any software rendering (LLVMpipe, SwiftShader).
	if (StringUtil::StartsWithNoCase(name, "llvmpipe") || StringUtil::StartsWithNoCase(name, "SwiftShader"))
	{
		Console.WriteLn(Color_StrongOrange, "Not using Vulkan for software renderer.");
		return false;
	}

	// For Intel, OpenGL usually ends up faster on Linux, because of fbfetch.
	// Plus, the Ivy Bridge and Haswell drivers are incomplete.
	if (StringUtil::StartsWithNoCase(name, "Intel"))
	{
		Console.WriteLn(Color_StrongOrange, "Not using Vulkan for Intel GPU.");
		return false;
	}

	Console.WriteLn(Color_StrongGreen, "Allowing Vulkan as default renderer.");
	return true;
}

RenderAPI GSDeviceVK::GetRenderAPI() const
{
	return RenderAPI::Vulkan;
}

bool GSDeviceVK::HasSurface() const
{
	return static_cast<bool>(m_swap_chain);
}

bool GSDeviceVK::Create(GSVSyncMode vsync_mode, bool allow_present_throttle)
{
	m_requested_vsync_mode = vsync_mode;
	if (!GSDevice::Create(vsync_mode, allow_present_throttle))
		return false;

	if (!CreateDeviceAndSwapChain())
		return false;

	if (!CheckFeatures())
	{
		Host::ReportErrorAsync("GS", TRANSLATE_SV("GSDeviceVK", "Your GPU does not support the required Vulkan features."));
		return false;
	}

	if (!CreateNullTexture())
	{
		Host::ReportErrorAsync("GS", "Failed to create dummy texture");
		return false;
	}

	if ((m_null_framebuffer = GSTextureVK::CreateNullFramebuffer(m_max_framebuffer_width, m_max_framebuffer_height)) == VK_NULL_HANDLE)
	{
		Host::ReportErrorAsync("GS", "Failed to create dummy framebuffer");
		return false;
	}

	{
		std::optional<std::string> shader = ReadShaderSource("shaders/vulkan/tfx.glsl");
		if (!shader.has_value())
		{
			Host::ReportErrorAsync("GS", "Failed to read shaders/vulkan/tfx.glsl.");
			return false;
		}

		m_tfx_source = std::move(*shader);
	}

	if (!CreatePipelineLayouts())
	{
		Host::ReportErrorAsync("GS", "Failed to create pipeline layouts");
		return false;
	}

	if (!CreateRenderPasses())
	{
		Host::ReportErrorAsync("GS", "Failed to create render passes");
		return false;
	}

	// Everything a pipeline build reads (features, layouts, render passes, the TFX source) exists now.
	m_compile_queue.Start(GSCompileQueue::GetDefaultWorkerCount(), "GS compile");
	m_compile_queue.Submit(GSCompileQueue::Priority::Idle, []() { VKShaderCache::WarmShaderCompiler(); });

	if (!CreateBuffers())
		return false;

	if (!CompileConvertPipelines() || !CompilePresentPipelines() || !CompileInterlacePipelines() ||
		!CompileMergePipelines() || !CompilePostProcessingPipelines() || !InitSpinResources())
	{
		Host::ReportErrorAsync("GS", "Failed to compile utility pipelines");
		return false;
	}

	if (!CreatePersistentDescriptorSets())
	{
		Host::ReportErrorAsync("GS", "Failed to create persistent descriptor sets");
		return false;
	}

	// CAS uses a compute pipeline; some Android drivers (older Adreno ES compilers — see the
	// Adreno-650 CAS crash) reject it. Don't fail device init over it — disable CAS and carry on,
	// mirroring how the GL backend gates CAS to desktop only.
	if (!CompileCASPipelines())
	{
		Console.Warning("VK: CAS pipeline compilation failed - disabling CAS sharpening.");
		m_features.cas_sharpening = false;
	}

	// Same non-fatal treatment as CAS above, and for the same reason: FSR1 is two more compute
	// pipelines, so a driver that chokes on CAS's will likely choke on these too. Leaving
	// Features().fsr1 false makes GSRenderer fall back to the plain bilinear present.
	if (!CompileSGSRPipeline())
	{
		Console.Warning("VK: SGSR pipeline compilation failed - disabling SGSR upscaling.");
		m_features.sgsr = false;
	}

	if (!CompileFSR1Pipelines())
	{
		Console.Warning("VK: FSR1 pipeline compilation failed - disabling FSR1 upscaling.");
		m_features.fsr1 = false;
	}

	m_imgui_pipeline = CompileImGuiPipeline(VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ZERO);
	if (!m_imgui_pipeline)
		return false;

	// Rows are recorded through the emitter (GSRowEmitter.h): twins wait for later bases, with or without the run
	// program to merge rows.
	m_emitter = std::make_unique<GSRunEmitterVK>(this);
	m_rows_defer = true;

	InitializeState();
#ifdef __ANDROID__
	GSRemotePlay::g_renderer_captures.store(true, std::memory_order_release);
#endif
	return true;
}

void GSDeviceVK::Destroy()
{
#ifdef __ANDROID__
	GSRemotePlay::g_renderer_captures.store(false, std::memory_order_release);
#endif

	// Free the libretro backbuffers while the device is still alive; the
	// frontend stopped sampling at context_destroy.
	if (VKLibretro::Active || GSHeadless::IsEnabled())
	{
		WaitForGPUIdle();
		for (std::unique_ptr<GSTextureVK>& bb : s_libretro_bb)
			bb.reset();
		s_libretro_bb_retired.clear();
		s_libretro_bb_idx = 0;
		s_libretro_present_count = 0;
	}

	DropRunSnapshot();

	std::unique_lock lock(s_instance_mutex);

	GSDriverReport::ClearActiveVulkanDriver();

	GSDevice::Destroy();

	// Free the filter chain before the device goes away — it owns Vulkan objects created
	// against m_device, so tearing the device down first would leak/UB them.
	DestroyShaderChain();

	// Same reasoning for frame generation, whose passes and images are m_device's too; its Shutdown
	// idles the device before releasing anything. A field that is held may be drawn over a picture that it holds.
	PresentHeld(FOREVER);
	GSLsfg::Shutdown();

	EndRenderPass();
	if (GetCurrentCommandBuffer() != VK_NULL_HANDLE)
	{
		ExecuteCommandBuffer(false);
		WaitForGPUIdle();
	}

#ifdef __ANDROID__
	// The GPU is idle, so remote play's buffers can go at once, ahead of the allocator.
	if (m_device != VK_NULL_HANDLE)
		RemotePlayRelease(true);
#endif

	m_swap_chain.reset();

	if (m_device != VK_NULL_HANDLE)
	{
		DestroySpinResources();
		DestroyResources();
	}

	VKShaderCache::Destroy();

	// The negotiated device belongs to the libretro frontend (it made the
	// vkCreateDevice call) and it destroys it after context_destroy —
	// destroying it here would leave the frontend tearing down a dead device.
	if (m_device != VK_NULL_HANDLE)
		if (!(VKLibretro::Active && VKLibretro::Init.device == m_device))
			vkDestroyDevice(m_device, nullptr);

	if (m_debug_messenger_callback != VK_NULL_HANDLE)
		DisableDebugUtils();

	if (m_instance != VK_NULL_HANDLE)
		if (!(VKLibretro::Active && VKLibretro::Init.instance == m_instance))
			vkDestroyInstance(m_instance, nullptr);

	Vulkan::UnloadVulkanLibrary();
}

bool GSDeviceVK::UpdateWindow()
{
	DestroySurface();

	if (!AcquireWindow(false))
		return false;

	if (m_window_info.type == WindowInfo::Type::Surfaceless)
		return true;

	// The instance and device were made for one window system; without it the surface functions
	// are not loaded.
	if (m_window_info.type != m_window_system.type)
	{
		Console.Error("VK: The device was created without support for this window's type (%d), not presenting.",
			static_cast<int>(m_window_info.type));
		return false;
	}

	// submit what has been recorded, and let the GPU finish it before there is a new swap chain
	ExecuteCommandBuffer(false);
	WaitForGPUIdle();

	VkSurfaceKHR surface = VKSwapChain::CreateVulkanSurface(m_instance, m_physical_device, &m_window_info);
	if (surface == VK_NULL_HANDLE)
	{
		Console.Error("VK: Failed to create new surface for swap chain");
		return false;
	}

	VkPresentModeKHR present_mode;
	if (!VKSwapChain::SelectPresentMode(surface, &m_vsync_mode, &present_mode))
	{
		Console.Error("VK: Failed to create swap chain");
		VKSwapChain::DestroyVulkanSurface(m_instance, &m_window_info, surface);
		return false;
	}

	// Create() owns the surface now and already destroyed it on failure, so don't destroy it again.
	if (!(m_swap_chain = VKSwapChain::Create(m_window_info, surface, present_mode,
			  Pcsx2Config::GSOptions::TriStateToOptionalBoolean(GSConfig.ExclusiveFullscreenControl))))
	{
		Console.Error("VK: Failed to create swap chain");
		return false;
	}

	m_window_info = m_swap_chain->GetWindowInfo();
	RenderBlankFrame();
	InvalidateCachedState();
	SetInitialState(m_current_command_buffer);
	return true;
}

void GSDeviceVK::ResizeWindow(u32 new_window_width, u32 new_window_height, float new_window_scale)
{
	m_resize_requested = false;

	if (!m_swap_chain)
	{
		// Surfaceless (libretro): the "window" is the backbuffer rendered for
		// the frontend, so just adopt the new size — DoBeginPresent recreates
		// the backbuffer to match on the next frame.
		m_window_info.surface_width = new_window_width;
		m_window_info.surface_height = new_window_height;
		m_window_info.surface_scale = new_window_scale;
		return;
	}

	if (m_swap_chain->GetWidth() == new_window_width && m_swap_chain->GetHeight() == new_window_height)
	{
		// skip unnecessary resizes
		m_window_info.surface_scale = new_window_scale;
		return;
	}

	// make sure previous frames are presented
	WaitForGPUIdle();

	if (!m_swap_chain->ResizeSwapChain(new_window_width, new_window_height, new_window_scale))
	{
		// AcquireNextImage() will fail, and we'll recreate the surface.
		Console.Error("VK: Failed to resize swap chain. Next present will fail.");
		return;
	}

	m_window_info = m_swap_chain->GetWindowInfo();
}

bool GSDeviceVK::SupportsExclusiveFullscreen() const
{
	return false;
}

DisplayRotation GSDeviceVK::GetSurfacePreRotation() const
{
	return m_swap_chain ? m_swap_chain->GetPreRotation() : DisplayRotation::Rot0;
}

void GSDeviceVK::DestroySurface()
{
	WaitForGPUIdle();
	m_swap_chain.reset();
}

std::string GSDeviceVK::GetDriverInfo() const
{
	std::string ret;
	const u32 api_version = m_device_properties.apiVersion;
	const u32 driver_version = m_device_properties.driverVersion;
	if (m_optional_extensions.vk_khr_driver_properties)
	{
		const VkPhysicalDeviceDriverProperties& props = m_device_driver_properties;
		ret = StringUtil::StdStringFromFormat(
			"Driver %u.%u.%u\nVulkan %u.%u.%u\nConformance Version %u.%u.%u.%u\n%s\n%s\n%s",
			VK_VERSION_MAJOR(driver_version), VK_VERSION_MINOR(driver_version), VK_VERSION_PATCH(driver_version),
			VK_API_VERSION_MAJOR(api_version), VK_API_VERSION_MINOR(api_version), VK_API_VERSION_PATCH(api_version),
			props.conformanceVersion.major, props.conformanceVersion.minor, props.conformanceVersion.subminor,
			props.conformanceVersion.patch, props.driverInfo, props.driverName, m_device_properties.deviceName);
	}
	else
	{
		ret = StringUtil::StdStringFromFormat("Driver %u.%u.%u\nVulkan %u.%u.%u\n%s", VK_VERSION_MAJOR(driver_version),
			VK_VERSION_MINOR(driver_version), VK_VERSION_PATCH(driver_version), VK_API_VERSION_MAJOR(api_version),
			VK_API_VERSION_MINOR(api_version), VK_API_VERSION_PATCH(api_version), m_device_properties.deviceName);
	}

	return ret;
}

void GSDeviceVK::SetVSyncMode(GSVSyncMode mode, bool allow_present_throttle)
{
	m_allow_present_throttle = allow_present_throttle;
	m_requested_vsync_mode = mode;
	if (!m_swap_chain)
	{
		// For when it is re-created.
		m_vsync_mode = mode;
		return;
	}

	VkPresentModeKHR present_mode;
	if (!VKSwapChain::SelectPresentMode(m_swap_chain->GetSurface(), &mode, &present_mode))
	{
		ERROR_LOG("Ignoring vsync mode change.");
		return;
	}

	// Actually changed? If using a fallback, it might not have.
	if (m_vsync_mode == mode && m_swap_chain->GetPresentMode() == present_mode)
		return;

	m_vsync_mode = mode;

	// This swap chain should not be used by the current buffer, thus safe to destroy.
	WaitForGPUIdle();
	if (!m_swap_chain->SetPresentMode(present_mode))
	{
		pxFailRel("Failed to update swap chain present mode.");
		m_swap_chain.reset();
	}
}

void GSDeviceVK::UpdateFrameGeneration()
{
	// Bring frame generation up or down to match the settings, once per presented frame. Both calls
	// are cheap no-ops in the steady state; the work happens only when the toggle, the multiplier, or
	// the swapchain geometry actually changed. The path goes in first because availability is partly
	// a question about that file.
	GSLsfg::SetDllPath(GSConfig.LsfgDllPath);
	const bool generate = GSConfig.LsfgEnabled && GSLsfg::IsAvailable();
	if (!generate && GSLsfg::IsActive())
		GSLsfg::Shutdown();

	if (GSLsfg::SwapChainNeedsRebuild(generate, m_swap_chain->GetPresentMode(), m_swap_chain->GetExtraAcquirableImages(),
			m_swap_chain->IsSizedForFrameGeneration()) &&
		!RebuildSwapChainForFrameGeneration(generate))
	{
		return;
	}

	if (generate)
		GSLsfg::Initialize(m_swap_chain.get(), GSConfig.LsfgMultiplier);
}

bool GSDeviceVK::RebuildSwapChainForFrameGeneration(bool generate)
{
	// The swap chain asks for frame generation's extra images, and SelectPresentMode forces FIFO,
	// only when GSLsfg::SwapChainWanted() as the chain is built. Turned on later (the pause menu, a
	// per-game setting) the chain is MAILBOX when vsync is off, where the real frame replaces each
	// generated one, and may have no image to spare, where no generation runs. Either way it reports
	// "active" and displays only real frames.
	//
	// This runs from DoBeginPresent before the acquire, where no command buffer uses the swap chain:
	// the one recording holds only this frame's GS work, and the wait below covers earlier ones.
	// It used to run inside GSLsfg::Initialize, called from EndPresent after the present was
	// recorded, which crashed the drivers (see Initialize).
	//
	// Turned off, the chain it was built for goes back to the mode the user asked for.
	Console.WriteLn(generate ? "LSFG: swap chain has no spare images or is not FIFO; rebuilding it." :
							   "LSFG: off; rebuilding the swap chain for the vsync mode asked for.");

	// m_vsync_mode keeps the mode SelectPresentMode resolved to, as SetVSyncMode does, so a later
	// vsync change compares against the mode in use.
	GSVSyncMode mode = generate ? m_vsync_mode : m_requested_vsync_mode;
	VkPresentModeKHR present_mode;
	if (!VKSwapChain::SelectPresentMode(m_swap_chain->GetSurface(), &mode, &present_mode))
	{
		// Every surface supports FIFO.
		mode = GSVSyncMode::FIFO;
		present_mode = VK_PRESENT_MODE_FIFO_KHR;
	}
	m_vsync_mode = mode;

	// The image acquired early at the end of the last present is released with the old chain, as
	// on a resize.
	WaitForGPUIdle();
	if (!m_swap_chain->RebuildSwapChain(present_mode))
	{
		// AcquireNextImage() will fail, and we'll recreate the surface.
		Console.Error("LSFG: failed to rebuild the swap chain. Next present will fail.");
		return false;
	}

	m_window_info = m_swap_chain->GetWindowInfo();
	Console.WriteLn("LSFG: swap chain rebuilt with %u images, %u to spare.", m_swap_chain->GetImageCount(),
		m_swap_chain->GetExtraAcquirableImages());
	return true;
}

GSDevice::PresentResult GSDeviceVK::DoBeginPresent(bool frame_skip)
{
	EndRenderPass();
	// The readback kick's spacing for the next frame is priced from the frames so far (see DoRenderHW). A present with
	// no draws (an idle vsync) keeps it.
	if (m_frame_draws)
	{
		m_frame_draws_avg = m_frame_draws_avg ? static_cast<u32>((u64{m_frame_draws_avg} * 3 + m_frame_draws) / 4) : m_frame_draws;
		m_readback_kick_draws = ReadbackKickSpacing(m_frame_draws_avg, m_kick_ns, m_readback_wait_ns, m_readback_wait_draws);
	}
	m_frame_draws = 0;

	// Check if the device was lost.
	if (m_last_submit_failed)
	{
		if (m_recording_ahead)
			StopRecordingAhead();
		return PresentResult::DeviceLost;
	}

	// Once a frame, on every road out of here (presented, skipped, surfaceless), not once a command buffer. VMA only
	// stores the index, but with the memory budget extension it also fetches the budget from the driver, which on
	// Turnip reads /proc/meminfo. Between frames VMA fetches the budget by itself once 30 allocation operations have
	// passed since the last fetch.
	vmaSetCurrentFrameIndex(m_allocator, static_cast<u32>(m_next_fence_counter));

	if (frame_skip)
	{
		// Its merge still goes ahead of the pending draws, with the present that is held if there is one.
		LeaveOutPresentAhead();
		if (VKLibretro::Active)
			VKLibretro::SkipFrame();
		return PresentResult::FrameSkipped;
	}

	// If we're running surfaceless, kick the command buffer so we don't run out of descriptors.
	if (!m_swap_chain)
	{
		// Libretro: run a REAL present targeting a dedicated backbuffer, so
		// the whole normal path (PresentRect aspect-correct draw, TV shaders,
		// FullscreenUI, ImGui OSD in EndPresent) works unchanged; EndPresent
		// then hands the finished image to the frontend. The backbuffers are
		// owned outside the texture pool because the frontend keeps sampling
		// the published view for cached-frame replays.
		// Headless (GSHeadless) takes the same path with no frontend: the backbuffer is read back.
		if (VKLibretro::Active || GSHeadless::IsEnabled())
		{
			// Reclaim backbuffers retired long enough ago that the frontend's
			// replay window has moved past them (see kLibretroRetireFrames).
			const u64 now = ++s_libretro_present_count;
			std::erase_if(s_libretro_bb_retired, [now](const RetiredBackbuffer& r) {
				return now - r.retired_at >= kLibretroRetireFrames;
			});

			const GSVector2i pres = GetPresentationSize();
			std::unique_ptr<GSTextureVK>& bb = s_libretro_bb[s_libretro_bb_idx];
			if (!bb || bb->GetWidth() != pres.x || bb->GetHeight() != pres.y)
			{
				// The frontend may still replay the displaced image for a few
				// frames -- retire (freed later above), don't destroy now.
				if (bb)
					s_libretro_bb_retired.push_back({std::move(bb), now});
				bb = GSTextureVK::Create(GSTexture::RenderTarget, GSTexture::Format::Color,
					pres.x, pres.y, 1);
			}
			if (bb)
			{
				VkCommandBuffer cmdbuffer = GetCurrentCommandBuffer();
				if (m_current)
					static_cast<GSTextureVK*>(m_current)->TransitionToLayout(GSTextureVK::Layout::ShaderReadOnly);
				bb->TransitionToLayout(cmdbuffer, GSTextureVK::Layout::ColorAttachment);

				const VkFramebuffer fb = bb->GetFramebuffer(false);
				if (fb != VK_NULL_HANDLE)
				{
					const VkRenderPassBeginInfo rp = {VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, nullptr,
						GetRenderPass(bb->GetVkFormat(), VK_FORMAT_UNDEFINED, VK_ATTACHMENT_LOAD_OP_CLEAR,
							VK_ATTACHMENT_STORE_OP_STORE),
						fb, {{0, 0}, {static_cast<u32>(bb->GetWidth()), static_cast<u32>(bb->GetHeight())}},
						1u, &s_present_clear_color};
					vkCmdBeginRenderPass(cmdbuffer, &rp, VK_SUBPASS_CONTENTS_INLINE);

					const VkViewport vp{0.0f, 0.0f, static_cast<float>(bb->GetWidth()),
						static_cast<float>(bb->GetHeight()), 0.0f, 1.0f};
					const VkRect2D scissor{
						{0, 0}, {static_cast<u32>(bb->GetWidth()), static_cast<u32>(bb->GetHeight())}};
					vkCmdSetViewport(cmdbuffer, 0, 1, &vp);
					vkCmdSetScissor(cmdbuffer, 0, 1, &scissor);
					m_is_presenting = true;
					return PresentResult::OK;
				}
			}
		}

		ExecuteCommandBuffer(false);
		return PresentResult::FrameSkipped;
	}

	// End the pipeline statistics for this cmdbuffer before postprocessing.
	FrameResources& resources = m_frame_resources[m_current_frame];
	if (resources.pipeline_statistics_query == QueryState::Querying)
	{
		resources.pipeline_statistics_query = QueryState::Ready;
		vkCmdEndQuery(GetCurrentCommandBuffer(), m_pipeline_statistics_query_pool, m_current_frame);
	}

	// A held present has the window's image, and goes ahead of this one. Where a present waits for the one before it, this is
	// where the GS thread waits while the GPU is the slow part, with all of the next picture recorded.
	if (!m_recording_ahead)
	{
		if (IsPresentHeld())
		{
			// This picture will find that one finished then.
			ScanForCommandBufferCompletion();
			m_chain_found_behind |= m_presented_fence_counter > m_completed_fence_counter;
			NoteGpuBehind();
		}
		PresentHeld(FOREVER);
		if (m_last_submit_failed)
			return PresentResult::DeviceLost;
	}

	// Before anything below records a use of the swap chain: this may rebuild it. Not under a field that goes into the
	// image of a picture frame generation holds: the next picture does it.
	if (!GSLsfg::IsPresentHeld())
		UpdateFrameGeneration();

	// SUBOPTIMAL is a success: the image is acquired and presentable. Adreno returns it when the
	// compositor changes state (the touch overlay redrawing), and rebuilding the swap chain for it
	// blanks the window, so it is rebuilt only when the surface's rotation changed (the swap chain
	// is pre-rotated to it; see VKSwapChain::GetPreRotation). Real size changes arrive as a host
	// resize, an Android surface change, or OUT_OF_DATE.
	VkResult res = m_resize_requested ? VK_ERROR_OUT_OF_DATE_KHR : m_swap_chain->AcquireNextImage();
	if (res == VK_SUBOPTIMAL_KHR && m_swap_chain->HasSurfaceRotationChanged())
		m_resize_requested = true;
	if (res != VK_SUCCESS && res != VK_SUBOPTIMAL_KHR)
	{
		m_swap_chain->ReleaseCurrentImage();

		if (res == VK_ERROR_OUT_OF_DATE_KHR)
		{
			ResizeWindow(0, 0, m_window_info.surface_scale);
			ImGuiManager::WindowResized();
			res = m_swap_chain->AcquireNextImage();
		}
		else if (res == VK_ERROR_SURFACE_LOST_KHR)
		{
			Console.Warning("VK: Surface lost, attempting to recreate");
			// Android: the surface dies when the activity is backgrounded or the
			// SurfaceView is torn down, and the handle cached in m_window_info is
			// stale — vkCreateAndroidSurfaceKHR on it crashes inside the loader.
			// Re-acquire the window first; if we're surfaceless now, drop the
			// swapchain and skip frames until the next surfaceChanged posts an
			// UpdateWindow with the new surface.
			if (!AcquireWindow(false) || m_window_info.type == WindowInfo::Type::Surfaceless)
			{
				Console.WriteLn("VK: Window is gone, dropping swap chain until it returns");
				DestroySurface();
				ExecuteCommandBuffer(false);
				return PresentResult::FrameSkipped;
			}
			if (!m_swap_chain->RecreateSurface(m_window_info))
			{
				Console.Error("VK: Failed to recreate surface after loss");
				// Do NOT keep the half-dead swap chain and retry the inline recreate:
				// after a surface loss the native window can still be held by the old
				// surface (stock Qualcomm Adreno returns NATIVE_WINDOW_IN_USE from
				// vkCreateSwapchainKHR on the same ANativeWindow), so RecreateSurface
				// fails again every frame and the game relaunch stays black forever
				// (#380 / #374; Turnip tolerates it and recovers, stock Adreno does
				// not). Drop the swap chain entirely so the next onNativeSurfaceChanged
				// -> MTGS::UpdateDisplayWindow -> UpdateWindow rebuilds from the genuinely
				// fresh surface instead of hammering the in-use one.
				DestroySurface();
				ExecuteCommandBuffer(false);
				return PresentResult::FrameSkipped;
			}

			res = m_swap_chain->AcquireNextImage();
		}
		else
			LOG_VULKAN_ERROR(res, "vkAcquireNextImageKHR() failed: ");

		// This can happen when multiple resize events happen in quick succession.
		// In this case, just wait until the next frame to try again.
		if (res != VK_SUCCESS && res != VK_SUBOPTIMAL_KHR)
		{
			// Still submit the command buffer, otherwise we'll end up with several frames waiting.
			ExecuteCommandBuffer(false);
			return PresentResult::FrameSkipped;
		}
	}

	VkCommandBuffer cmdbuffer = GetCurrentCommandBuffer();

	// Swap chain images start in undefined
	GSTextureVK* swap_chain_texture = m_swap_chain->GetCurrentTexture();
	swap_chain_texture->OverrideImageLayout(GSTextureVK::Layout::Undefined);
	swap_chain_texture->TransitionToLayout(cmdbuffer, GSTextureVK::Layout::ColorAttachment);

	// Present render pass gets started out here, so we can't transition source textures in DoStretchRect
	// Make sure they're ready now
	if (m_current)
		static_cast<GSTextureVK*>(m_current)->TransitionToLayout(GSTextureVK::Layout::ShaderReadOnly);

	const VkFramebuffer fb = swap_chain_texture->GetFramebuffer(false);
	if (fb == VK_NULL_HANDLE)
	{
		LeaveOutPresentAhead();
		return GSDevice::PresentResult::FrameSkipped;
	}

	const VkRenderPassBeginInfo rp = {VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, nullptr,
		GetRenderPass(swap_chain_texture->GetVkFormat(), VK_FORMAT_UNDEFINED, VK_ATTACHMENT_LOAD_OP_CLEAR,
			VK_ATTACHMENT_STORE_OP_STORE),
		fb,
		{{0, 0}, {static_cast<u32>(swap_chain_texture->GetWidth()), static_cast<u32>(swap_chain_texture->GetHeight())}},
		1u, &s_present_clear_color};
	vkCmdBeginRenderPass(GetCurrentCommandBuffer(), &rp, VK_SUBPASS_CONTENTS_INLINE);

	const VkViewport vp{0.0f, 0.0f, static_cast<float>(swap_chain_texture->GetWidth()),
		static_cast<float>(swap_chain_texture->GetHeight()), 0.0f, 1.0f};
	const VkRect2D scissor{
		{0, 0}, {static_cast<u32>(swap_chain_texture->GetWidth()), static_cast<u32>(swap_chain_texture->GetHeight())}};
	vkCmdSetViewport(GetCurrentCommandBuffer(), 0, 1, &vp);
	vkCmdSetScissor(GetCurrentCommandBuffer(), 0, 1, &scissor);
	m_is_presenting = true;
	return PresentResult::OK;
}

void GSDeviceVK::EndPresent()
{
	// Frame generation on a present that is more than the plain blit (on a pre-rotated screen, every
	// present): the finished screen is copied for it HERE, before the overlay goes on, and the overlay
	// is drawn afresh onto each generated frame, as on the plain path. Copied after, the overlay was
	// interpolated along with the game and smeared.
	//
	// Only for a picture that was not presented before (see WaitForPresentBefore): between a picture and itself there is
	// nothing to generate.
	bool screen_captured = false;
	m_present_generates = GSLsfg::IsGenerating() && m_swap_chain && !m_recording_ahead && m_present_has_new_frame &&
		m_present_has_new_picture && ShowsNewPicture();
	if (m_present_generates && !m_present_geometry.plain && GetCurrent())
	{
		VkCommandBuffer cmd = GetCurrentCommandBuffer();
		vkCmdEndRenderPass(cmd);
		GSTextureVK* const screen = m_swap_chain->GetCurrentTexture();
		screen->TransitionToLayout(cmd, GSTextureVK::Layout::TransferSrc);
		GSLsfg::GameFrame frame;
		frame.image = screen->GetImage();
		frame.src[2] = screen->GetWidth();
		frame.src[3] = screen->GetHeight();
		frame.draw[2] = static_cast<float>(screen->GetWidth());
		frame.draw[3] = static_cast<float>(screen->GetHeight());
		frame.guest[0] = static_cast<u32>(GetCurrent()->GetWidth());
		frame.guest[1] = static_cast<u32>(GetCurrent()->GetHeight());
		GSLsfg::CaptureGameFrame(cmd, &frame);
		screen->TransitionToLayout(cmd, GSTextureVK::Layout::ColorAttachment);

		const VkRenderPassBeginInfo rp = {VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, nullptr,
			GetRenderPass(screen->GetVkFormat(), VK_FORMAT_UNDEFINED, VK_ATTACHMENT_LOAD_OP_LOAD,
				VK_ATTACHMENT_STORE_OP_STORE),
			screen->GetFramebuffer(false),
			{{0, 0}, {static_cast<u32>(screen->GetWidth()), static_cast<u32>(screen->GetHeight())}}, 0u, nullptr};
		vkCmdBeginRenderPass(cmd, &rp, VK_SUBPASS_CONTENTS_INLINE);
		const VkViewport vp{0.0f, 0.0f, static_cast<float>(screen->GetWidth()),
			static_cast<float>(screen->GetHeight()), 0.0f, 1.0f};
		vkCmdSetViewport(cmd, 0, 1, &vp);
		screen_captured = true;
	}

	RenderImGui();

	VkCommandBuffer cmdbuffer = GetCurrentCommandBuffer();
	vkCmdEndRenderPass(cmdbuffer);
	m_is_presenting = false;
	if (GSHostOverlay::InFrame())
		GSHostOverlay::AfterPresentPass();

	if ((VKLibretro::Active || GSHeadless::IsEnabled()) && !m_swap_chain)
	{
		// Libretro: finish the backbuffer, submit without any swapchain
		// semantics, and hand the image to the frontend.
		GSTextureVK* bb = s_libretro_bb[s_libretro_bb_idx].get();
		bb->TransitionToLayout(cmdbuffer, GSTextureVK::Layout::ShaderReadOnly);
		g_perfmon.Put(GSPerfMon::RenderPasses, 1);

		SubmitCommandBuffer(static_cast<VKSwapChain*>(nullptr));
		MoveToNextCommandBuffer();

		if (!VKLibretro::Active)
		{
			GSHeadless::NotePresented(bb);
			return;
		}

		VKLibretro::Frame frame;
		frame.image = bb->GetImage();
		frame.view = bb->GetView();
		frame.format = bb->GetVkFormat();
		frame.width = static_cast<u32>(bb->GetWidth());
		frame.height = static_cast<u32>(bb->GetHeight());
		s_libretro_bb_idx = (s_libretro_bb_idx + 1) % kLibretroBackbuffers;
		VKLibretro::PublishFrame(frame);
		return;
	}

	m_swap_chain->GetCurrentTexture()->TransitionToLayout(cmdbuffer, GSTextureVK::Layout::PresentSrc);
	g_perfmon.Put(GSPerfMon::RenderPasses, 1);

	// Frame generation takes the game's own image instead of the finished screen when the present
	// was only the plain scaled blit, which it can repeat for each generated frame (the ImGui overlay
	// is drawn onto those afresh). This runs after this frame's Initialize/Shutdown (UpdateFrameGeneration,
	// in DoBeginPresent), which may replace the image copied into, and in this frame's command buffer,
	// where the game texture's layout is tracked.
	if (m_present_generates && !screen_captured)
	{
		GSTextureVK* const current = static_cast<GSTextureVK*>(GetCurrent());
		if (m_present_geometry.plain && current)
		{
			GSLsfg::GameFrame frame;
			const GSVector4i& src = m_present_geometry.src_rect;
			const GSVector4& draw = m_present_geometry.draw_rect;
			const ShaderChainSource& chain = GetShaderChainSource();
			if (chain.tex && chain.out_size.x > 0 && chain.out_size.y > 0)
			{
				// The shader chain drew this frame (#1191). Generate from the frame it shaded, all
				// of it, as the chain took all of it, and have each generated frame shaded the same
				// way; the present's rect then maps from the shaded frame into the chain's output.
				GSTextureVK* const unshaded = static_cast<GSTextureVK*>(chain.tex);
				unshaded->TransitionToLayout(cmdbuffer, GSTextureVK::Layout::TransferSrc);
				frame.image = unshaded->GetImage();
				frame.src[2] = unshaded->GetWidth();
				frame.src[3] = unshaded->GetHeight();
				frame.shade = true;
				frame.shade_size[0] = static_cast<u32>(chain.out_size.x);
				frame.shade_size[1] = static_cast<u32>(chain.out_size.y);
				frame.shade_in_size[0] = static_cast<u32>(chain.in_size.x > 0 ? chain.in_size.x : frame.src[2]);
				frame.shade_in_size[1] = static_cast<u32>(chain.in_size.y > 0 ? chain.in_size.y : frame.src[3]);
				const float sx = static_cast<float>(chain.out_size.x) / static_cast<float>(current->GetWidth());
				const float sy = static_cast<float>(chain.out_size.y) / static_cast<float>(current->GetHeight());
				frame.shade_src[0] = static_cast<float>(src.x) * sx;
				frame.shade_src[1] = static_cast<float>(src.y) * sy;
				frame.shade_src[2] = static_cast<float>(src.z) * sx;
				frame.shade_src[3] = static_cast<float>(src.w) * sy;
			}
			else
			{
				current->TransitionToLayout(cmdbuffer, GSTextureVK::Layout::TransferSrc);
				frame.image = current->GetImage();
				frame.src[0] = src.x;
				frame.src[1] = src.y;
				frame.src[2] = src.z;
				frame.src[3] = src.w;
			}
			frame.draw[0] = draw.x;
			frame.draw[1] = draw.y;
			frame.draw[2] = draw.z;
			frame.draw[3] = draw.w;
			frame.linear = m_present_geometry.linear;
			GSLsfg::CaptureGameFrame(cmdbuffer, &frame);
		}
		else
		{
			GSLsfg::CaptureGameFrame(cmdbuffer, nullptr);
		}
	}

	if (m_recording_ahead)
	{
		HoldPresent();
		m_next_held_look = 0;
		PresentHeld(0);
		return;
	}
	SubmitCommandBuffer(m_swap_chain.get());
	MoveToNextCommandBuffer();
	m_next_held_look = 0;
	PresentHeld(0);
}

void GSDeviceVK::LeaveOutPresentAhead()
{
	if (!m_recording_ahead)
		return;
	if (m_field_held)
		StopRecordingAhead();
	else
		FinishRecordingAhead();
}

bool GSDeviceVK::IsPresenting() const
{
	return m_is_presenting;
}

#ifdef ENABLE_OGL_DEBUG
static std::array<float, 3> Palette(float phase, const std::array<float, 3>& a, const std::array<float, 3>& b,
	const std::array<float, 3>& c, const std::array<float, 3>& d)
{
	std::array<float, 3> result;
	result[0] = a[0] + b[0] * std::cos(6.28318f * (c[0] * phase + d[0]));
	result[1] = a[1] + b[1] * std::cos(6.28318f * (c[1] * phase + d[1]));
	result[2] = a[2] + b[2] * std::cos(6.28318f * (c[2] * phase + d[2]));
	return result;
}
#endif

void GSDeviceVK::PushDebugGroup(const char* fmt, ...)
{
#ifdef ENABLE_OGL_DEBUG
	if (!vkCmdBeginDebugUtilsLabelEXT || !GSConfig.UseDebugDevice)
		return;

	std::va_list ap;
	va_start(ap, fmt);
	const std::string buf(StringUtil::StdStringFromFormatV(fmt, ap));
	va_end(ap);

	const std::array<float, 3> color = Palette(
		++s_debug_scope_depth, {0.5f, 0.5f, 0.5f}, {0.5f, 0.5f, 0.5f}, {1.0f, 1.0f, 0.5f}, {0.8f, 0.90f, 0.30f});

	const VkDebugUtilsLabelEXT label = {
		VK_STRUCTURE_TYPE_DEBUG_UTILS_LABEL_EXT,
		nullptr,
		buf.c_str(),
		{color[0], color[1], color[2], 1.0f},
	};
	vkCmdBeginDebugUtilsLabelEXT(GetCurrentCommandBuffer(), &label);
#endif
}

void GSDeviceVK::PushDrawLabel(const std::string_view label)
{
	// Compiled into every build; see the base-class comment. Requires only the
	// debug-utils entry points, which are present whenever the loader exposes the
	// extension -- notably without the validation layer UseDebugDevice would install.
	if (!vkCmdBeginDebugUtilsLabelEXT || !GSConfig.DebugLabels)
		return;

	const std::string buf(label);
	const VkDebugUtilsLabelEXT vk_label = {
		VK_STRUCTURE_TYPE_DEBUG_UTILS_LABEL_EXT,
		nullptr,
		buf.c_str(),
		{0.6f, 0.8f, 1.0f, 1.0f},
	};
	vkCmdBeginDebugUtilsLabelEXT(GetCurrentCommandBuffer(), &vk_label);
}

void GSDeviceVK::PopDrawLabel()
{
	if (!vkCmdEndDebugUtilsLabelEXT || !GSConfig.DebugLabels)
		return;

	vkCmdEndDebugUtilsLabelEXT(GetCurrentCommandBuffer());
}

void GSDeviceVK::PopDebugGroup()
{
#ifdef ENABLE_OGL_DEBUG
	if (!vkCmdEndDebugUtilsLabelEXT || !GSConfig.UseDebugDevice)
		return;

	s_debug_scope_depth = (s_debug_scope_depth == 0) ? 0 : (s_debug_scope_depth - 1u);

	vkCmdEndDebugUtilsLabelEXT(GetCurrentCommandBuffer());
#endif
}

void GSDeviceVK::InsertDebugMessage(DebugMessageCategory category, const char* fmt, ...)
{
#ifdef ENABLE_OGL_DEBUG
	if (!vkCmdInsertDebugUtilsLabelEXT || !GSConfig.UseDebugDevice)
		return;

	std::va_list ap;
	va_start(ap, fmt);
	const std::string buf(StringUtil::StdStringFromFormatV(fmt, ap));
	va_end(ap);

	if (buf.empty())
		return;

	static constexpr float colors[][3] = {
		{0.1f, 0.1f, 0.0f}, // Cache
		{0.1f, 0.1f, 0.0f}, // Reg
		{0.5f, 0.0f, 0.5f}, // Debug
		{0.0f, 0.5f, 0.5f}, // Message
		{0.0f, 0.2f, 0.0f} // Performance
	};

	const VkDebugUtilsLabelEXT label = {VK_STRUCTURE_TYPE_DEBUG_UTILS_LABEL_EXT, nullptr, buf.c_str(),
		{colors[static_cast<int>(category)][0], colors[static_cast<int>(category)][1],
			colors[static_cast<int>(category)][2], 1.0f}};
	vkCmdInsertDebugUtilsLabelEXT(GetCurrentCommandBuffer(), &label);
#endif
}

bool GSDeviceVK::CreateDeviceAndSwapChain()
{
	std::unique_lock lock(s_instance_mutex);
	// The debug-utils instance extension is what makes vkCmdBeginDebugUtilsLabelEXT
	// resolvable, so per-draw labels need it. The validation layer stays tied to
	// UseDebugDevice alone -- that is the part that makes a capture useless for timing.
	bool enable_debug_utils = GSConfig.UseDebugDevice || GSConfig.DebugLabels;
	bool enable_validation_layer = GSConfig.UseDebugDevice;

	Error error;
	// The libretro frontend loads the library (and installs the negotiation
	// wraps) before GS opens; loading twice trips the loader's assert.
	if (!Vulkan::IsVulkanLibraryLoaded() && !Vulkan::LoadVulkanLibrary(&error))
	{
		Error::AddPrefix(&error, "Failed to load Vulkan library. Does your GPU and/or driver support Vulkan?\nThe error was:\n");
		Host::ReportErrorAsync("Error", error.GetDescription());
		return false;
	}

	if (!AcquireWindow(true))
		return false;
	m_window_system = GetWindowSystemExtensions(m_window_info);

	// Libretro context sharing: the VkInstance comes from the frontend's
	// negotiation interface. Function loading still goes through the wrapped
	// vkGetInstanceProcAddr so vkCreateDevice/vkQueueSubmit get intercepted.
	if (VKLibretro::Active && VKLibretro::Init.instance != VK_NULL_HANDLE)
		m_instance = VKLibretro::Init.instance;
	else
		m_instance = CreateVulkanInstance(m_window_info, &m_optional_extensions, enable_debug_utils, enable_validation_layer);

	if (m_instance == VK_NULL_HANDLE && (enable_debug_utils || enable_validation_layer))
	{
		enable_debug_utils = false;
		enable_validation_layer = false;
		m_instance = CreateVulkanInstance(m_window_info, &m_optional_extensions, enable_debug_utils, enable_validation_layer);
		if (m_instance != VK_NULL_HANDLE)
			ERROR_LOG("VK: validation/debug layers requested but are unavailable. Creating non-debug device.");
	}

	if (m_instance == VK_NULL_HANDLE)
	{
		Host::ReportErrorAsync("Error", "Failed to create Vulkan instance. Does your GPU and/or driver support Vulkan?");
		return false;
	}

	if (!Vulkan::LoadVulkanInstanceFunctions(m_instance, m_window_system.type))
	{
		ERROR_LOG("Failed to load Vulkan instance functions");
		return false;
	}

	GPUList gpus = EnumerateGPUs(m_instance);
	if (gpus.empty())
	{
		Host::ReportErrorAsync("Error", "No physical devices found. Does your GPU and/or driver support Vulkan?");
		return false;
	}

	if (VKLibretro::Active && VKLibretro::Init.gpu != VK_NULL_HANDLE)
	{
		// Frontend picked the physical device during negotiation.
		m_physical_device = VKLibretro::Init.gpu;
		vkGetPhysicalDeviceProperties(m_physical_device, &m_device_properties);
		m_name = m_device_properties.deviceName;
	}
	else
	{
	const bool is_default_gpu = GSConfig.Adapter == GetDefaultAdapter();
	if (!(GSConfig.Adapter.empty() || is_default_gpu))
	{
		u32 gpu_index = 0;
		for (; gpu_index < static_cast<u32>(gpus.size()); gpu_index++)
		{
			DEV_LOG("GPU {}: {}", gpu_index, gpus[gpu_index].second.name);
			if (gpus[gpu_index].second.name == GSConfig.Adapter)
			{
				m_physical_device = gpus[gpu_index].first;
				break;
			}
		}

		if (gpu_index == static_cast<u32>(gpus.size()))
		{
			WARNING_LOG("Requested GPU '{}' not found, using first ({})", GSConfig.Adapter, gpus[0].second.name);
			m_physical_device = gpus[0].first;
		}
	}
	else
	{
		INFO_LOG("{} GPU requested, using first ({})", is_default_gpu ? "Default" : "No", gpus[0].second.name);
		m_physical_device = gpus[0].first;
	}

	// Read device physical memory properties, we need it for allocating buffers
	vkGetPhysicalDeviceProperties(m_physical_device, &m_device_properties);

	// Stores the GPU name
	m_name = m_device_properties.deviceName;
	} // !VKLibretro gpu adoption

	// We need this to be at least 32 byte aligned for AVX2 stores.
	m_device_properties.limits.minUniformBufferOffsetAlignment =
		std::max(m_device_properties.limits.minUniformBufferOffsetAlignment, static_cast<VkDeviceSize>(32));
	m_device_properties.limits.minTexelBufferOffsetAlignment =
		std::max(m_device_properties.limits.minTexelBufferOffsetAlignment, static_cast<VkDeviceSize>(32));
	m_device_properties.limits.optimalBufferCopyOffsetAlignment =
		std::max(m_device_properties.limits.optimalBufferCopyOffsetAlignment, static_cast<VkDeviceSize>(32));
	m_device_properties.limits.optimalBufferCopyRowPitchAlignment = std::bit_ceil(
		std::max(m_device_properties.limits.optimalBufferCopyRowPitchAlignment, static_cast<VkDeviceSize>(32)));
	m_device_properties.limits.bufferImageGranularity =
		std::max(m_device_properties.limits.bufferImageGranularity, static_cast<VkDeviceSize>(32));

	// Only the messenger, which is a debug-device concern. Draw labels need the
	// extension enabled above, not this.
	if (GSConfig.UseDebugDevice)
		EnableDebugUtils();

	VkSurfaceKHR surface = VK_NULL_HANDLE;
	ScopedGuard surface_cleanup = [this, &surface]() {
		if (surface != VK_NULL_HANDLE)
			vkDestroySurfaceKHR(m_instance, surface, nullptr);
	};
	if (m_window_info.type != WindowInfo::Type::Surfaceless)
	{
		surface = VKSwapChain::CreateVulkanSurface(m_instance, m_physical_device, &m_window_info);
		if (surface == VK_NULL_HANDLE)
			return false;
	}

	// Attempt to create the device.
	if (!CreateDevice(surface))
		return false;
	NoteFrameGenerationCapability();

	// And critical resources.
	if (!CreateAllocator(&m_allocator) || !CreateGlobalDescriptorPool() || !CreateCommandBuffers())
		return false;

	VKShaderCache::Create();

	if (surface != VK_NULL_HANDLE)
	{
		VkPresentModeKHR present_mode;
		if (!VKSwapChain::SelectPresentMode(surface, &m_vsync_mode, &present_mode))
		{
			ERROR_LOG("Failed to create swap chain");
			return false;
		}

		// Create() owns the surface now and already destroyed it on failure.
		if (!(m_swap_chain = VKSwapChain::Create(m_window_info, std::exchange(surface, VK_NULL_HANDLE), present_mode,
				  Pcsx2Config::GSOptions::TriStateToOptionalBoolean(GSConfig.ExclusiveFullscreenControl))))
		{
			ERROR_LOG("Failed to create swap chain");
			return false;
		}

		// NOTE: This is assigned afterwards, because some platforms can modify the window info (e.g. Metal).
		m_window_info = m_swap_chain->GetWindowInfo();
	}

	surface_cleanup.Cancel();

	// Render a frame as soon as possible to clear out whatever was previously being displayed.
	if (m_window_info.type != WindowInfo::Type::Surfaceless)
		RenderBlankFrame();

	return true;
}

bool GSDeviceVK::CheckFeatures()
{
	PublishGPUProfile();

	m_cmd_set_index_range = IsDeviceMaliSX2() ?
		reinterpret_cast<PFN_vkCmdSetIndexRangeMALISX2>(vkGetDeviceProcAddr(m_device, "vkCmdSetIndexRangeMALISX2")) :
		nullptr;
	if (IsDeviceMaliSX2())
		Console.WriteLn("VK: malisx2 index ranges from the application: %s", m_cmd_set_index_range ? "yes" : "no");
	m_index_range_valid = false;

	m_cmd_draw_run = reinterpret_cast<PFN_vkCmdDrawRunARMSX2>(vkGetDeviceProcAddr(m_device, "vkCmdDrawRunARMSX2"));
	Console.WriteLn("VK: driver run entry (vkCmdDrawRunARMSX2): %s", m_cmd_draw_run ? "yes" : "no");

	const GSSelfReadRoadDecision road = ResolveSelfReadRoad();
	ResolveFeatureTable();
	ResolveFeedbackConsumers(road);
	const bool declare_depth_loop = ResolveDepthFeedback(road);
	ResolveStreamRingMemory();
	LogResolvedFeatures(road, declare_depth_loop);
	m_report_self_read_road = GSSelfReadRoadName(road);
	m_report_declare_depth_loop = declare_depth_loop;
	return CheckFormatSupport();
}

// Tell frame generation whether this GPU and driver may run it: Adreno 7xx or newer, a 6xx on
// Turnip, or a Mali on malisx2. Done here rather than asked for on demand so the settings
// screen can still say WHY the row is unavailable after the game stops and the device is gone.
// Either way Initialize() still checks the features the shaders need, which is what turns
// away a malisx2 arch without nullDescriptor. Called as soon as the device exists, before the
// first swap chain, which asks GSLsfg whether to build for frame generation.
void GSDeviceVK::NoteFrameGenerationCapability()
{
#if defined(__ANDROID__)
	const GpuProfileSelection& mobile_profile = m_gpu_profile;
	bool gpu_supported = IsDeviceMaliSX2();
	switch (mobile_profile.gpu.architecture)
	{
		// Adreno 6xx only under Turnip, which is where frame generation already runs on these
		// GPUs (Winlator, GameHub). Nothing shows the Qualcomm driver on 6xx doing it (#626).
		case MobileGpuArchitecture::Adreno6xx:
			gpu_supported = mobile_profile.driver.driver == MobileGpuDriver::MesaTurnip;
			break;
		case MobileGpuArchitecture::Adreno7xx:
		case MobileGpuArchitecture::Adreno8xx:
		// Adreno X (X1-85 and up) postdates 7xx and carries the same feature set.
		case MobileGpuArchitecture::AdrenoX:
			gpu_supported = true;
			break;
		default: break;
	}
	GSLsfg::NoteRendererCapability(gpu_supported,
		fmt::format("{} {}", m_device_properties.deviceName, m_device_driver_properties.driverInfo));
#endif
}

void GSDeviceVK::PublishGPUProfile()
{
	// The runtime profile does not raise blending accuracy on Mali: without dualSrcBlend, GSRendererHW
	// blends only the SRC1 draws in the shader (dual_source_blend, below).

	// The mobile-specific consequences stay Android-only: off Android the GL detector classifies
	// every non-Mali GPU as Adreno, so the runtime profile would be a wrong answer there, and the
	// GS tuning and GPU identity have only Android consumers.
	const GpuProfileSelection& mobile_profile = m_gpu_profile;
	SetMobileDriverProfile(mobile_profile.driver);
#if defined(__ANDROID__)
	// Remote play's buffer handoff, turned off for a driver whose profile says so. The profile is
	// only known now, after the device was created with the extensions, so it is their use that
	// goes: frames are read back instead.
	if (m_optional_extensions.vk_android_external_memory_ahb &&
		GetMobileDriverProfile().UsesWorkaround(DriverWorkaround::ReadBackRemotePlayFrames))
	{
		Console.WriteLn("VK: remote play reads frames back on this driver (driver profile).");
		m_optional_extensions.vk_android_external_memory_ahb = false;
	}
	// So that IsMaliGPUProfile() and IsAdrenoGPUProfile() answer for the Vulkan device too.
	SetRuntimeGPUProfile(mobile_profile.runtime_profile);
	// Per-model pool sizes and ages, which drive GSDevice's pool sizing. From sashkinbro/EmuCoreX.
	SetMobileGPUIdentity(mobile_profile.gpu);
	SetMobileGSTuning(mobile_profile.gs_tuning);

#endif
	Console.WriteLn("VK: GPU profile override='%s' resolved='%s' driver='%s' version=%u.%u.%u "
					"raw=%08x rules=%u bugs=%016llx workarounds=%016llx.",
		GpuProfileDetector::OverrideToConfigString(mobile_profile.override_mode),
		GpuProfileDetector::RuntimeProfileToString(mobile_profile.runtime_profile),
		GpuProfileDetector::DriverToString(mobile_profile.driver.driver),
		static_cast<unsigned>(mobile_profile.driver.version.major),
		static_cast<unsigned>(mobile_profile.driver.version.minor),
		static_cast<unsigned>(mobile_profile.driver.version.patch),
		static_cast<unsigned>(mobile_profile.driver.version.raw),
		static_cast<unsigned>(mobile_profile.driver.matched_rule_count),
		static_cast<unsigned long long>(mobile_profile.driver.bugs),
		static_cast<unsigned long long>(mobile_profile.driver.workarounds));
	Console.WriteLn("VK: GPU profile rules matched: %s",
		GpuProfileDetector::DescribeMatchedRules(mobile_profile.driver).c_str());
	Console.WriteLn("VK: GPU profile bugs: %s", GpuProfileDetector::DescribeBugs(mobile_profile.driver.bugs).c_str());
	Console.WriteLn("VK: GPU profile workarounds: %s",
		GpuProfileDetector::DescribeWorkarounds(mobile_profile.driver.workarounds).c_str());
	Console.WriteLn("VK: device rules: %s", GpuProfileDetector::DescribeDeviceRules(m_device_rules).c_str());
	if (IsDeviceMaliSX2())
	{
		Console.WriteLn("VK: driver is malisx2 (driverInfo \"%s\")", m_device_driver_properties.driverInfo);
	}
	else if (IsDeviceMali())
	{
		// The Android app tells a Mali user on this to get malisx2, for the GPUs it offers it for.
		Console.WriteLn("VK: %s is a Mali GPU not running malisx2 (driverName \"%s\", driverInfo \"%s\")",
			m_device_properties.deviceName, m_device_driver_properties.driverName,
			m_device_driver_properties.driverInfo);
	}
	GSDriverReport::NoteActiveVulkanDriver(static_cast<u32>(m_device_driver_properties.driverID), m_device_driver_properties.driverInfo);
	DevCon.WriteLn("VK: GPU profile hints: %s", mobile_profile.hints.c_str());
}

GSSelfReadRoadDecision GSDeviceVK::ResolveSelfReadRoad()
{
	// A forced Xclipse profile (Android settings) counts as an Xclipse device.
	bool force_xclipse_profile = false;
#if defined(__ANDROID__)
	force_xclipse_profile = (m_gpu_profile.override_mode == GpuProfileOverride::Xclipse) ||
		(m_gpu_profile.runtime_profile == RuntimeGpuProfile::Xclipse);
#endif

	// UseRenderTargetCopyForFeedback: on these drivers an in-pass render-target self-read returns the
	// content from the start of the pass, stale across earlier draws and across earlier primitives of
	// the same draw, in both in-pass shapes (subpassLoad and the feedback-loop layout sampler). Only a
	// separate copy of the target reads correctly. It affects every draw that reads the target,
	// including destination-alpha tests and write masks, not only draws that sample it.
	//
	// ⚠️ Breaking the pass instead of copying is exact but slower: on Turnip the copy road keeps the
	// untiled sysmem mode these passes run fastest in, and every in-pass alternative leaves it. One copy
	// cannot serve several draws either, because each feedback draw reads what the previous one wrote.
	//
	// OverrideTextureBarriers = 1 still reaches the in-pass read.
	const bool rt_self_read_is_broken =
		GetMobileDriverProfile().UsesWorkaround(DriverWorkaround::UseRenderTargetCopyForFeedback);

	// framebuffer_fetch: the ordered in-tile read of the destination (rasterization-order attachment
	// access). It lets DetermineBarriers drop the per-primitive barriers, and turns ROV off.
	//   Mali: on wherever the extension is. Mali forces software blending, and without fetch its only
	//     destination read is a barrier per primitive.
	//   Adreno: on wherever the extension is, on every OS, except the parts the database denies and
	//     the Adreno 8xx Qualcomm driver.
	//   V3DV: on where the device rules say its input-attachment read is ordered.
	//   Other vendors: trusted on Android builds only.
	const bool is_mali_vk = IsDeviceMali();
	const bool is_adreno = IsDeviceAdreno();
	// Moot on Adreno today: the copy workaround turns barriers off, and fetch needs them. A driver that
	// loses the bug gets the fast road back with no change here.
	// Xclipse has no working rasterization-order fetch.
	const bool is_xclipse_vk = IsDeviceXclipse() || force_xclipse_profile;
	// Parts that return zero or stale destination colour through rasterization-order access are denied
	// by the driver-bug database (vk-mediatek-mali-roaa-destination-read,
	// vk-arm-g57-roaa-destination-read), which also holds the MT6897 exemption.
	//
	// ForceMaliFramebufferFetch (off by default) lifts that deny on Mali only, so a user can test
	// whether their driver really has the defect; where the deny is wrong it costs a barrier per
	// primitive on every software-blended draw. It never lifts the Xclipse gate, and the policy function
	// keeps it Mali-only so it cannot put an Adreno part the database denies on the in-tile road.
	const bool roaa_destination_read_is_broken =
		GetMobileDriverProfile().HasBug(DriverBug::BrokenRoaaDestinationRead);
	// Adreno is listed as a vendor, not only Turnip, so the Qualcomm driver keeps fetch by default and
	// DisableFramebufferFetch still turns it off. On Android the vendor terms are a deny list: any GPU
	// with the extension takes fetch unless the database, Xclipse or the Adreno 8xx gate says otherwise.
	// Add a vendor that returns stale reads beside Xclipse rather than narrowing this to an allow list.
	//
	// The Qualcomm driver on Adreno 8xx returns stale rasterization-order reads above Basic blending;
	// Turnip on the same parts does not. A hard gate, like Xclipse.
	const bool is_adreno8xx_proprietary = m_device_rules.adreno8xx_proprietary;
	// Every term above, in one place, in GSFramebufferFetchPolicy.h beside the OpenGL decision. The
	// facts are collected here; which of them wins is pinned there and in gs_vertex_tests.
	GSVulkanFramebufferFetchInputs fetch_inputs;
	fetch_inputs.roaa_available = m_optional_extensions.vk_ext_rasterization_order_attachment_access;
	fetch_inputs.user_disabled = GSConfig.DisableFramebufferFetch;
	fetch_inputs.is_mali = is_mali_vk;
	fetch_inputs.is_adreno = is_adreno;
	fetch_inputs.is_broadcom = IsDeviceBroadcom();
	fetch_inputs.is_xclipse = is_xclipse_vk;
	fetch_inputs.is_adreno8xx_proprietary = is_adreno8xx_proprietary;
	fetch_inputs.broken_destination_read = roaa_destination_read_is_broken;
	fetch_inputs.force_mali_fetch_key = GSConfig.ForceMaliFramebufferFetch;
#ifdef __ANDROID__
	fetch_inputs.any_vendor_trusted = true;
#endif
	// PowerVR on Imagination's driver and V3DV order a single-sample subpassLoad in tile memory without the
	// extension (VulkanDeviceRules::ordered_input_attachment_read). Only where the layout extension
	// is off, so the read is spelled subpassLoad: the ordering says nothing about a sampler read.
	fetch_inputs.ordered_without_roaa = m_device_rules.ordered_input_attachment_read &&
	                                    !m_optional_extensions.vk_ext_attachment_feedback_loop_layout;
	const GSVulkanFramebufferFetchDecision fetch_decision = DecideVulkanFramebufferFetch(fetch_inputs);
	if (fetch_decision.force_key_ignored)
	{
		// Said once, because the banner below cannot say it: a setting that changed nothing looks
		// exactly like a setting that was never read.
		Console.WriteLn("VK: ForceMaliFramebufferFetch ignored — '%s' (vendor=0x%04X) is not Mali, and the "
						"key only lifts the Mali destination-read deny. Framebuffer fetch is unchanged.",
			m_device_properties.deviceName, m_device_properties.vendorID);
	}
	// Which self-read road this device takes, and what that implies for barriers, the in-tile read, the
	// layout spelling and primitive ordering. See GSSelfReadRoadPolicy.h.
	GSSelfReadRoadInputs road_inputs;
	road_inputs.in_tile_read_available = fetch_decision.enabled;
	road_inputs.layout_road_available = m_optional_extensions.vk_ext_attachment_feedback_loop_layout;
	road_inputs.roaa_available = m_optional_extensions.vk_ext_rasterization_order_attachment_access;
	road_inputs.rt_self_read_is_broken = rt_self_read_is_broken;
	// A driverInfo tag saying this build orders overlapping self-reads inside a declared loop. It puts
	// a user of our Turnip builds on the declared road with no setting touched.
	// Where the driver orders overlapping primitives only on request, the request is a pipeline flag
	// from VK_EXT_rasterization_order_attachment_access; without it the ordering cannot be asked for.
	const bool order_on_request = GetMobileDriverProfile().declared_loop_orders_overlap_on_request;
	road_inputs.driver_orders_declared_loop = GetMobileDriverProfile().orders_declared_feedback_loop &&
		(!order_on_request || m_optional_extensions.vk_ext_rasterization_order_attachment_access);
	// The database saying this part belongs on the declared loop with our own barriers kept: Turnip on
	// Adreno 730 and up, the 725, the 722 and every 8xx part, where the copy road renders wrong or costs
	// passes.
	road_inputs.driver_prefers_declared_loop_with_barriers =
		GetMobileDriverProfile().prefers_declared_loop_with_barriers;
	// Turnip on the Adreno 613: the copy road, with the destination-alpha draws alone in a declared loop.
	road_inputs.driver_prefers_destination_alpha_loop =
		GetMobileDriverProfile().prefers_declared_loop_for_destination_alpha;
	road_inputs.override_texture_barriers = GSConfig.OverrideTextureBarriers;
	// Harness-only (gsrunner -declare-feedback-loop); Off on every other run.
	road_inputs.arm = static_cast<u8>(g_gs_measurement_overrides.self_read_arm);
	const GSSelfReadRoadDecision road = DecideSelfReadRoad(road_inputs);

	// Before anything that can create an image, a descriptor layout or a render pass, because each
	// of those bakes the spelling in permanently.
	m_force_feedback_loop_layout = road.force_feedback_loop_layout;

	// Which spelling the loop is declared in: per draw (the default on Turnip and Honeykrisp) or
	// with the pipeline create flag (every other driver, as before). Resolved here for the same
	// reason as the line above -- a pipeline's dynamic-state list is fixed at creation, so this
	// has to be final before the first one exists.
	const GSDynamicFeedbackLoopInputs dynamic_loop_inputs = {
		.spelling = g_gs_measurement_overrides.LoopSpelling(),
		.layout_road_live = UseFeedbackLoopLayout(),
		.dynamic_state_available = m_optional_extensions.vk_ext_attachment_feedback_loop_dynamic_state,
		.device_measured = m_device_rules.self_read_costs_measured};
	m_declare_loop_per_draw = GSDeclaresLoopPerDraw(dynamic_loop_inputs);
	if (GSLoopSpellingFallsBackToCreateFlag(dynamic_loop_inputs))
	{
		// The loop is declared, but in the spelling that costs on Turnip. Say so.
		Console.Warning("VK: no VK_EXT_attachment_feedback_loop_dynamic_state here, so the feedback "
						"loop is declared with the PIPELINE CREATE FLAG rather than per draw. "
						"Measured on Turnip only: that spelling costs up to 2.8x on a self-read-heavy "
						"title (wrc3@1x, SD865).");
	}

	// With the copy workaround in effect, texture barriers are off: GSRendererHW reads the destination
	// from a copy of the target, and the in-tile read goes with the barriers. tfx.glsl picks the read
	// from DISABLE_TEXTURE_BARRIER or HAS_FEEDBACK_LOOP_LAYOUT; turning framebuffer_fetch off alone would
	// leave subpassLoad in place, which is just as broken.
	//
	// The workaround applies on auto only (OverrideTextureBarriers = -1). The declared-loop driver facts
	// are auto answers too, and outrank the copy on the parts the database names: the workaround was
	// measured on the tiled in-pass read, and Turnip does not tile a declared loop.
	m_features.framebuffer_fetch = road.in_tile_read;
	m_features.texture_barrier = road.texture_barrier;
	m_features.declared_feedback_loop_orders_overlap = road.orders_overlapping_prims;
	// Copy road, with the destination-alpha draws alone reading in the pass (Turnip on the Adreno 613).
	m_features.destination_alpha_loop = road.destination_alpha_loop;
	// Our generation-2 Turnip on Adreno 7xx: the driver orders the draw against earlier ones with a
	// wait for idle, and orders overlapping primitives within it only on request.
	const bool declared_ordered = road.orders_overlapping_prims && !road.in_tile_read && order_on_request;
	m_features.declared_loop_overlap_needs_raster_order = declared_ordered;
	m_features.ordered_read_costs_per_draw = declared_ordered;
	// Turnip and Honeykrisp, where a per-draw barrier costs about what a copy does. Read only by
	// GSCopyRoadBlendingPolicy.h; every other driver treats the barrier as cheap.
	m_features.barrier_read_costs_per_draw = m_device_rules.self_read_costs_measured;
	if (rt_self_read_is_broken && GSConfig.OverrideTextureBarriers < 0 && !m_features.texture_barrier)
	{
		Console.WriteLn("VK: driver has an unreliable in-pass render-target self-read — forcing the "
						"RT-copy blend path.");
	}
	if (road.arm_unavailable)
	{
		// A silently inert arm is a device measurement that runs base twice and calls it an A/B.
		Console.Error("VK: -declare-feedback-loop %u was requested and CANNOT be applied "
					  "(VK_EXT_attachment_feedback_loop_layout %s, OverrideTextureBarriers=%d). "
					  "This build is running the device's own self-read road.",
			static_cast<unsigned>(g_gs_measurement_overrides.self_read_arm),
			m_optional_extensions.vk_ext_attachment_feedback_loop_layout ? "present" : "ABSENT",
			static_cast<int>(GSConfig.OverrideTextureBarriers));
	}

	return road;
}

void GSDeviceVK::ResolveFeatureTable()
{
	m_features.multidraw_fb_copy = false;
	m_features.broken_point_sampler = false;
	m_features.sub_texel_precision_bits = static_cast<u8>(std::min<u32>(m_device_properties.limits.subTexelPrecisionBits, 16));

	// geometryShader is needed because gl_PrimitiveID is part of the Geometry SPIR-V Execution Model.
	// Bifrost has no geometry shaders, so gsrunner -panvk-bifrost takes primitive-ID DATE away too.
	m_features.primitive_id = m_device_features.geometryShader && !g_gs_measurement_overrides.panvk_bifrost;

	m_features.provoking_vertex_last = m_optional_extensions.vk_ext_provoking_vertex;
	m_features.vs_expand = !GSConfig.DisableVertexShaderExpand;
	m_narrow_render_area = IsDevicePanVKBifrost();
	m_features.sprite_edge_clamp = true;
	m_features.sprite_ramp = true;
	// The line rule's vertex program reads its quads from the vertex buffer as a storage buffer, as
	// the expansions do, and its pipelines clamp depth (CreateTFXPipeline).
	m_features.line_rule = m_features.vs_expand && m_device_features.depthClamp;

	if (!m_features.texture_barrier)
		Console.Warning("VK: Texture buffers are disabled. This may break some graphical effects.");

	// Test for D32S8 support.
	{
		VkFormatProperties props = {};
		vkGetPhysicalDeviceFormatProperties(m_physical_device, VK_FORMAT_D32_SFLOAT_S8_UINT, &props);
		m_features.stencil_buffer =
			((props.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) != 0);
	}

	// Fbfetch is useless if we don't have barriers enabled. DecideSelfReadRoad already folds this
	// in -- the in-tile read IS the in-pass read, so it cannot outlive the bit that permits one --
	// and this is here to catch a future edit to that function that forgets it.
	pxAssert(!m_features.framebuffer_fetch || m_features.texture_barrier);
	// The in-tile read without the rasterization-order extension is only ordered as subpassLoad.
	pxAssert(!m_features.framebuffer_fetch || m_optional_extensions.vk_ext_rasterization_order_attachment_access ||
			 !UseFeedbackLoopLayout());

	// Which spelling of the in-pass self-read this backend uses, published so GSRendererHW can tell
	// the two apart without knowing about Vulkan extensions. The layout road samples the attachment
	// through an ordinary sampler in ATTACHMENT_FEEDBACK_LOOP_OPTIMAL; the fetch road reads it in
	// tile memory through subpassLoad. The two are never on together: the layout is used where the
	// rasterization-order extension is absent, or where the self-read road forces it
	// (m_force_feedback_loop_layout), and that road has fetch off. The renderer is told anyway
	// rather than being left to rely on that.
	m_features.feedback_loop_layout = UseFeedbackLoopLayout();

	// Vulkan's framebuffer fetch is rasterization-order attachment access, which orders overlapping
	// fragments within a draw, so a full barrier would add only pass breaks. Derived after the last
	// write to framebuffer_fetch so the two bits cannot disagree.
	//
	// ⚠️ Ordering is not visibility. On Turnip a tiled in-pass self-read does not see unresolved tile
	// writes even with rasterization-order access. Adreno never reaches here with fetch enabled.
	m_features.framebuffer_fetch_orders_overlap = m_features.framebuffer_fetch;

	// Without dualSrcBlend (common on Mali), GSRendererHW blends the SRC1 draws in the shader.
	// Ported from sashkinbro/EmuCoreX.
	// gsrunner -no-dual-source reports the feature absent to the renderer while the device keeps it
	// enabled, which is what a driver without it looks like from GSRendererHW's side.
	m_features.dual_source_blend = m_device_features.dualSrcBlend && !g_gs_measurement_overrides.no_dual_source;

	// A driver that ignores the blend constant cannot be asked for a constant-colour blend factor at
	// all, so a fixed (AFIX) factor travels through the second fragment output instead. Read from the
	// driver-bug database rather than tested for: the defect is conditional on run history, so no
	// start-up probe would see it. A harness reaching this road on a machine whose driver is fine
	// does it through GpuProfileDetector::SetForcedBugs, which is already folded into the profile
	// by the time this reads it.
	m_features.broken_blend_constant = GetMobileDriverProfile().HasBug(DriverBug::BrokenBlendConstant);

	m_features.native_counter_draws = true;
	m_features.depth_base = true;

	// Use D32F depth instead of D32S8 when we have framebuffer fetch. PanVK on Bifrost has none, so gsrunner
	// -panvk-bifrost keeps the stencil buffer where the device has D32S8.
	m_features.stencil_buffer &= !m_features.framebuffer_fetch || g_gs_measurement_overrides.panvk_bifrost;

	// Turnip before Mesa 26.2 hangs on EARLY_Z_LATE_Z with a D32S8 attachment and a discarding shader,
	// which is SetupDATE's stencil pre-pass (rule vk-turnip-d32s8-early-z-late-z-hang). Without a stencil
	// buffer depth is plain D32_SFLOAT, and DATE falls back to primitive-ID tracking, then Full, then Off.
	if (UsesMobileDriverWorkaround(DriverWorkaround::DisableStencilBuffer) ||
		g_gs_measurement_overrides.disable_stencil_buffer)
		m_features.stencil_buffer = false;

	// PanVK on Bifrost compresses D32F depth but not D32F_S8, and a game's depth rarely needs stencil,
	// so depth carries stencil only when it is made for a stencil draw. The Mali-G31 has no AFBC, so
	// there it would pay for the swaps and gain nothing.
	m_features.stencil_on_request = IsDevicePanVKBifrost() && m_features.stencil_buffer &&
		!IsDeviceNamed("Mali-G31");
	if (m_features.stencil_on_request)
		Console.WriteLn("VK: Depth carries stencil only where a draw uses it.");

	// The same GPUs would rather copy the target for a DATE draw without depth than build its stencil
	// in a temporary depth buffer.
	m_features.date_reads_without_depth = IsDevicePanVKBifrost();

	// The colour-wrap counter in the stencil unit (GSStencilCounter.h) needs the stencil buffer and a
	// stencil aspect it can sample for the resolve. Wherever the stencil buffer is on, its exactness
	// is the stencil unit's wrapping arithmetic, so there is no per-driver rule.
	{
		VkFormatProperties props = {};
		vkGetPhysicalDeviceFormatProperties(m_physical_device, VK_FORMAT_D32_SFLOAT_S8_UINT, &props);
		m_features.stencil_counter =
			m_features.stencil_buffer && (props.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) != 0;
	}

	// Mali-G57 drivers can return stale FastMAD history; GSRenderer::Merge then weaves and blends.
	// Ported from sashkinbro/EmuCoreX.
	m_features.broken_mad_deinterlace = m_device_rules.broken_mad_deinterlace;

	// Adreno 5xx and old Qualcomm drivers ignore colorWriteMask while a depth test is active (PPSSPP
	// #10421). CreateTFXPipeline emulates the one case blending can express: RGB fully masked, alpha
	// independent.
	m_broken_colormask_with_depth = m_device_rules.broken_colormask_with_depth;
	if (m_broken_colormask_with_depth)
		Console.WriteLn("VK: Adreno colorWriteMask-with-depthtest workaround active (deviceID=0x%08X driver=0x%08X)",
			m_device_properties.deviceID, m_device_properties.driverVersion);

	// Declaring gl_FragDepth for PS2 Z quantization makes the pipeline DepthReplacing, which turns early
	// depth off on a tiler, so Mali skips it. Apple GPUs skip it for correctness: depth written from the
	// shader does not bit-match the fixed-function depth a later pass tests against, and a GEQUAL retest
	// of the same geometry drops pixels along shared edges.
	m_features.no_ps2_z_quantization = IsDeviceMali() || IsDeviceAppleGPU();

	const VkPhysicalDeviceLimits& limits = m_device_properties.limits;
	// whether we can do point/line expand depends on the range of the device
	const float f_upscale = static_cast<float>(GSConfig.UpscaleMultiplier);
	m_features.point_expand = (m_device_features.largePoints && limits.pointSizeRange[0] <= f_upscale &&
							   limits.pointSizeRange[1] >= f_upscale);
	m_features.line_expand =
		(m_device_features.wideLines && limits.lineWidthRange[0] <= f_upscale && limits.lineWidthRange[1] >= f_upscale);
}

void GSDeviceVK::ResolveFeedbackConsumers(const GSSelfReadRoadDecision& road)
{
	// The alpha stencil counter through the blend unit (GSFastStencilShadow.h). It keys on the road, not
	// on texture_barrier: declaring the feedback loop turns texture_barrier on, and the counter is most
	// of what keeps the declared road cheap. loop_declared rather than arm_applied, because a driver
	// fact reaches the same road without the experiment key.
	m_features.fast_stencil_shadow = GSFastStencilShadow::DeviceQualifies(
		{.api = GetRenderAPI(),
			.dual_source_blend = m_features.dual_source_blend,
			.road = road.road,
			.loop_declared = road.loop_declared,
			// The barrier road's counter was timed on the M2 only; desktop Vulkan on the same road
			// keeps the answer it had before the road existed.
			.barrier_road_measured = m_device_rules.barrier_road_measured});

	// Alpha bit 7 through a logic op (GSAlphaBitLogicOp.h), where the read it replaces waits for the
	// GPU to drain. gsrunner -alpha-bit-logic-op forces the road question to yes, so a desktop GPU on
	// its own road can check the pictures against the read.
	m_features.alpha_bit_logic_op = GSAlphaBitLogicOp::DeviceQualifies(m_device_features.logicOp != 0,
		m_features.ordered_read_costs_per_draw || g_gs_measurement_overrides.alpha_bit_logic_op,
		m_broken_colormask_with_depth);

	// The device half of the feedback-loop carry (GSDrawRoad.h). Every input is final here; the
	// renderer adds the per-draw terms.
	GSFeedbackLoopCarryInputs carry;
	carry.device_always_carries = IsDeviceBroadcom();
	// PowerVR on its in-tile road (VulkanDeviceRules::ordered_input_attachment_read) is the same
	// shape as Mali's: a pass declared self-reading by a draw that never reads is the same pass with
	// one unused input attachment. Without the carry every switch between a destination-reading draw
	// and a plain one ends the pass: 588 passes for ~1150 draws in NFS Underground at Full blending
	// on a Pixel 11 Pro, against 151 at Basic, each one a tile store and reload at the upscaled size.
	carry.device_is_measured_vendor = IsDeviceMali() || m_device_rules.ordered_input_attachment_read;
	carry.device_is_layout_road_vendor = IsDeviceAdreno();
	// texture_barrier is what makes SendHWDraw issue the reader's feedback barrier at all. With it
	// off there is no ordering, so the layout road carries nothing. Consulted only on the layout
	// road; framebuffer_fetch is itself masked by texture_barrier.
	carry.barriers_order_reads = m_features.texture_barrier;
	carry.device_is_barrier_road_vendor = m_device_rules.barrier_road_measured;
	carry.framebuffer_fetch = m_features.framebuffer_fetch;
	carry.feedback_loop_layout = UseFeedbackLoopLayout();
	m_features.feedback_carry = GSFeedbackCarryForDevice(carry);
}

bool GSDeviceVK::ResolveDepthFeedback(const GSSelfReadRoadDecision& road)
{
	// Testing and sampling the same depth buffer rides the texture barrier. Adreno hangs the tiler
	// sampling the live depth buffer while it is also the attachment, so tex == ds takes a copy there.
	m_features.test_and_sample_depth = m_features.texture_barrier && !IsDeviceAdreno();

	// The depth probe (gsrunner -declare-depth-feedback-loop). No in-pass depth read has been run on
	// Adreno; the exclusion above is for a hang. The probe asks whether a declared loop, which Turnip
	// never tiles, avoids it. ⚠️ It may lock up the device.
	//
	// On any declared colour loop, from the key or from a driver fact, the depth read stays off unless
	// the probe asks for it: turning barriers on for colour must not enable an unmeasured depth road.
	const bool declare_depth_loop = road.loop_declared && g_gs_measurement_overrides.declare_depth_loop;
	if (declare_depth_loop)
		m_features.test_and_sample_depth = true;
	else if (road.loop_declared)
	{
		// Barriers are on for the colour loop; that alone must not enable the depth road.
		m_features.test_and_sample_depth = false;
	}
	if (g_gs_measurement_overrides.declare_depth_loop && !road.loop_declared)
	{
		Console.Error("VK: -declare-depth-feedback-loop needs a declared colour feedback loop, and this "
					  "device is not on that road. The depth probe is NOT running.");
	}

	// Android: depth feedback reads the depth buffer in the pass (a depth input attachment) instead of
	// copying it to a colour target, opt-in through HWROV. It needs an ordered in-pass depth read:
	// rasterization-order depth access on the fetch road, or the pass self-dependency on the barrier
	// road. HWROV off keeps the copy. Read at device creation, so it applies on game restart.
#if defined(__ANDROID__)
	const bool depth_feedback_ordered =
		m_features.framebuffer_fetch ? m_optional_extensions.vk_ext_roaa_depth : m_features.texture_barrier;
	m_features.depth_feedback = GSConfig.HWROV && m_features.feedback_loops() && depth_feedback_ordered;
	Console.WriteLn("Mobile depth feedback (ROV): %s [HWROV=%s fbfetch=%s roaa_depth=%s texbarrier=%s]",
		m_features.depth_feedback ? "ENABLED" : "disabled", GSConfig.HWROV ? "on" : "off",
		m_features.framebuffer_fetch ? "yes" : "no", m_optional_extensions.vk_ext_roaa_depth ? "yes" : "no",
		m_features.texture_barrier ? "yes" : "no");
#else
	m_features.depth_feedback = m_features.feedback_loops();
#endif
	// On a declared loop, depth_feedback would follow texture_barrier on by itself; it is on only when
	// the depth probe asks for it.
	if (road.loop_declared)
		m_features.depth_feedback = declare_depth_loop;
	m_features.aa1 = GSConfig.HWAA1 && m_features.vs_expand && m_features.feedback_loops();

	return declare_depth_loop;
}

void GSDeviceVK::ResolveStreamRingMemory()
{
	// The rings are allocated once at device creation, so their memory type is chosen here and never
	// revisited. GSStreamRingMemoryPolicy.h has the reasoning. With no driver rule the answer is the
	// write-combined type VMA would pick.
	VkPhysicalDeviceMemoryProperties memory_properties = {};
	vkGetPhysicalDeviceMemoryProperties(m_physical_device, &memory_properties);

	// The policy mirrors the Vulkan property bits so it stays backend-neutral and testable.
	// If Vulkan ever renumbers them this is where it breaks, loudly, at compile time.
	static_assert(GS_MEMORY_PROPERTY_DEVICE_LOCAL == VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
	static_assert(GS_MEMORY_PROPERTY_HOST_VISIBLE == VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT);
	static_assert(GS_MEMORY_PROPERTY_HOST_COHERENT == VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
	static_assert(GS_MEMORY_PROPERTY_HOST_CACHED == VK_MEMORY_PROPERTY_HOST_CACHED_BIT);

	u32 type_flags[VK_MAX_MEMORY_TYPES] = {};
	for (u32 i = 0; i < memory_properties.memoryTypeCount; i++)
		type_flags[i] = static_cast<u32>(memory_properties.memoryTypes[i].propertyFlags);

	GSStreamRingMemoryInputs inputs;
	inputs.type_flags = type_flags;
	inputs.type_count = memory_properties.memoryTypeCount;
	inputs.prefer_cached_over_write_combined =
		UsesMobileDriverWorkaround(DriverWorkaround::PreferCachedStreamRingMemory) ||
		g_gs_measurement_overrides.stream_rings_cached;
	m_stream_ring_memory = GSDecideStreamRingMemory(inputs);
}

void GSDeviceVK::LogResolvedFeatures(const GSSelfReadRoadDecision& road, bool declare_depth_loop)
{
	// One line naming the GPU, the driver and the blend road it resolved to, so a field report says
	// which path the device is on. ROAA=yes with fbfetch=NO means the per-primitive barrier path.
	Console.WriteLn("VK: GPU '%s' vendor=0x%04X driver='%s' (%s) | ROAA=%s fbfetch=%s texbarrier=%s "
					"inpAttFB=%s dualSrc=%s blendConst=%s fastShadow=%s testSampleDepth=%s madFallback=%s pushdesc=%s "
					"streamRings=%s(type %u)",
		m_device_properties.deviceName,
		m_device_properties.vendorID,
		m_device_driver_properties.driverName,
		m_device_driver_properties.driverInfo,
		m_optional_extensions.vk_ext_rasterization_order_attachment_access ? "yes" : "NO",
		m_features.framebuffer_fetch ? "yes(in-tile)" : "NO(barrier-fallback)",
		m_features.texture_barrier ? "on" : "off",
		// Barriers on and no feedback-loop layout: the shader reads the target with subpassLoad, through
		// an input-attachment descriptor on every GPU but Adreno (UseInputAttachmentDescriptors). The path
		// sashkinbro's stale-tile descriptor fix targets.
		(m_features.texture_barrier && !UseFeedbackLoopLayout()) ? "yes" : "NO",
		m_features.dual_source_blend ? "yes" : "NO(sw-blend-fallback)",
		m_features.broken_blend_constant ? "BROKEN(afix-via-src1)" : "ok",
		m_features.fast_stencil_shadow ? "yes(blend)" : "NO(rt-read)",
		m_features.test_and_sample_depth ? "on" : "off",
		m_features.broken_mad_deinterlace ? "weave+blend(G57)" : "motion-adaptive",
		m_use_push_descriptors ? "on" : "off",
		GSStreamRingMemoryRoadName(m_stream_ring_memory.road), m_stream_ring_memory.type_index);

	// The self-read road and what selected it (the road name carries the experiment key or the driver
	// fact), and on the declared road which Vulkan declarations are made. After the banner because
	// depth_feedback is final only now.
	Console.WriteLn("VK: self-read road = %s [texbarrier=%s intile=%s layout=%s ordersOverlap=%s]",
		GSSelfReadRoadName(road), m_features.texture_barrier ? "on" : "off",
		m_features.framebuffer_fetch ? "on" : "off", UseFeedbackLoopLayout() ? "on" : "off",
		m_features.declared_feedback_loop_orders_overlap ? "claimed" : "no");
	if (m_features.destination_alpha_loop)
	{
		Console.WriteLn("VK: destination-alpha loop targets: %s",
			m_optional_extensions.vk_ext_image_compression_control ?
				"recreated without compression the first time the loop reads them" :
				"COMPRESSED (no VK_EXT_image_compression_control; the loop's reads can race the compression)");
	}
	// Printed whenever a driver claims the fix, including when the part disqualifies it, so a user who
	// installed the driver pack can see the tag was read.
	if (const u32 fix_generation = GetMobileDriverProfile().declared_loop_fix_generation;
		fix_generation != 0)
	{
		Console.WriteLn("VK: driver claims feedback-loop fix generation %u (driverInfo '%s'); "
						"declared-loop ordering %s.",
			fix_generation, m_device_driver_properties.driverInfo,
			GetMobileDriverProfile().orders_declared_feedback_loop ?
				"TRUSTED" :
				"NOT trusted on this part -- generation 1 covers Turnip on Adreno 6xx gen2 and later "
				"(621, 623, 640, 643, 644, 650, 660, 663, 680, 690), "
				"generation 2 adds Adreno 730 and up and the 725");
	}
	// Printed whenever the profile carries the rule, in effect or not.
	if (GetMobileDriverProfile().prefers_declared_loop_with_barriers)
	{
		const bool in_effect = road.selected_by_driver_fact && road.road == GSSelfReadRoad::InPassBarrier;
		Console.WriteLn("VK: driver rule: Turnip a7xx/a8xx -- declared feedback loop with the per-draw "
						"barriers KEPT; %s.",
			in_effect ? "in effect" : "NOT in effect, overridden here");
	}
	if (UseFeedbackLoopLayout() && m_features.texture_barrier)
	{
		Console.WriteLn("VK: declares COLOR_ATTACHMENT_FEEDBACK_LOOP %s + "
						"ATTACHMENT_FEEDBACK_LOOP_OPTIMAL layout + pass-to-pass sampler ordering; "
						"depth loop %s (test_and_sample_depth=%s depth_feedback=%s).",
			m_declare_loop_per_draw ? "per draw" : "pipeline create flag",
			declare_depth_loop ? "DECLARED" : "not declared",
			m_features.test_and_sample_depth ? "on" : "off", m_features.depth_feedback ? "on" : "off");
	}

	// The gsrunner flags that move a road for an A/B. Printed only when one is set, so a device
	// measurement's log says which arm it is while an ordinary run says nothing.
	if (g_gs_measurement_overrides.Any())
	{
		Console.WriteLn("VK: measurement overrides: loop-spelling=%s(%s; %s) declare-arm=%u depth-loop=%s "
						"stencil-buffer=%s alpha-bit-logic-op=%s provoking-vertex=%s dual-source=%s",
			g_gs_measurement_overrides.loop_create_flag ? "pipeline create flag" : "dynamic per draw",
			g_gs_measurement_overrides.loop_create_flag ? "forced" : "default",
			m_declare_loop_per_draw ? "applied" : "pipeline create flag in effect",
			static_cast<unsigned>(g_gs_measurement_overrides.self_read_arm),
			g_gs_measurement_overrides.declare_depth_loop ? "DECLARED" : "off",
			g_gs_measurement_overrides.disable_stencil_buffer ? "FORCED OFF" : "device",
			g_gs_measurement_overrides.alpha_bit_logic_op ? (m_features.alpha_bit_logic_op ? "FORCED ON" : "FORCED but no logicOp") : "device",
			g_gs_measurement_overrides.no_provoking_vertex ? "FORCED OFF" : "device",
			g_gs_measurement_overrides.no_dual_source ? "FORCED OFF" : "device");
	}
	if (m_features.alpha_bit_logic_op)
		Console.WriteLn("VK: alpha bit 7 marks through a logic op (no target read).");

	DevCon.WriteLn("Optional features:%s%s%s%s%s%s", m_features.primitive_id ? " primitive_id" : "",
		m_features.texture_barrier ? " texture_barrier" : "", m_features.framebuffer_fetch ? " framebuffer_fetch" : "",
		m_features.provoking_vertex_last ? " provoking_vertex_last" : "", m_features.vs_expand ? " vs_expand" : "",
		m_features.no_ps2_z_quantization ? " no_ps2_z_quantization" : "");

	DevCon.WriteLn("Using %s for point expansion and %s for line expansion.",
		m_features.point_expand ? "hardware" : "vertex expanding",
		m_features.line_expand ? "hardware" : "vertex expanding");
}

bool GSDeviceVK::CheckFormatSupport()
{
	bool has_rov_storage_flags = true;

	// Check texture format support before we try to create them.
	for (u32 fmt = static_cast<u32>(GSTexture::Format::Color); fmt < static_cast<u32>(GSTexture::Format::PrimID); fmt++)
	{
		const VkFormat vkfmt = LookupNativeFormat(static_cast<GSTexture::Format>(fmt));
		VkFormatFeatureFlags bits = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;

		if (static_cast<GSTexture::Format>(fmt) == GSTexture::Format::DepthStencil)
			bits |= VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT;
		else
			bits |= VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT;

		VkFormatProperties props = {};
		vkGetPhysicalDeviceFormatProperties(m_physical_device, vkfmt, &props);
		if ((props.optimalTilingFeatures & bits) != bits)
		{
			// ColorClip (R16G16B16A16_UNORM) may not be supported as a render target on some GPUs
			// (e.g. Broadcom V3D). Fall back to ColorHDR (R16G16B16A16_SFLOAT) which provides
			// equivalent precision for color clamping emulation.
			if (static_cast<GSTexture::Format>(fmt) == GSTexture::Format::ColorClip)
			{
				Console.Warning("VK: ColorClip format (R16G16B16A16_UNORM) not supported as render target, falling back to ColorHDR (R16G16B16A16_SFLOAT).");
				m_colorclip_fallback_to_hdr = true;
				continue;
			}

			Host::ReportFormattedErrorAsync("VK: Renderer Unavailable",
				"Required format %u is missing bits, you may need to update your driver. (vk:%u, has:0x%x, needs:0x%x)",
				fmt, static_cast<unsigned>(vkfmt), props.optimalTilingFeatures, bits);
			return false;
		}

		if (GSTexture::IsShaderWriteFormat(static_cast<GSTexture::Format>(fmt)))
			has_rov_storage_flags &= ((props.optimalTilingFeatures & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT) != 0);
	}

	m_features.dxt_textures = m_device_features.textureCompressionBC;
	m_features.bptc_textures = m_device_features.textureCompressionBC;

	// ASTC LDR: the device feature must be enabled (SelectDeviceFeatures) AND every
	// footprint the loader accepts must be sampleable with optimal tiling. All-or-nothing,
	// because the loader is format-agnostic once a pack is installed.
	m_features.astc_textures = false;
	if (m_device_features.textureCompressionASTC_LDR)
	{
		static constexpr std::array<VkFormat, 14> s_astc_formats = {{
			VK_FORMAT_ASTC_4x4_UNORM_BLOCK, VK_FORMAT_ASTC_5x4_UNORM_BLOCK, VK_FORMAT_ASTC_5x5_UNORM_BLOCK,
			VK_FORMAT_ASTC_6x5_UNORM_BLOCK, VK_FORMAT_ASTC_6x6_UNORM_BLOCK, VK_FORMAT_ASTC_8x5_UNORM_BLOCK,
			VK_FORMAT_ASTC_8x6_UNORM_BLOCK, VK_FORMAT_ASTC_8x8_UNORM_BLOCK, VK_FORMAT_ASTC_10x5_UNORM_BLOCK,
			VK_FORMAT_ASTC_10x6_UNORM_BLOCK, VK_FORMAT_ASTC_10x8_UNORM_BLOCK, VK_FORMAT_ASTC_10x10_UNORM_BLOCK,
			VK_FORMAT_ASTC_12x10_UNORM_BLOCK, VK_FORMAT_ASTC_12x12_UNORM_BLOCK,
		}};

		bool all_ok = true;
		for (const VkFormat fmt : s_astc_formats)
		{
			VkFormatProperties props = {};
			vkGetPhysicalDeviceFormatProperties(m_physical_device, fmt, &props);
			if (!(props.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) ||
				!(props.optimalTilingFeatures & VK_FORMAT_FEATURE_TRANSFER_DST_BIT))
			{
				all_ok = false;
				break;
			}
		}
		m_features.astc_textures = all_ok;
	}

	DevCon.WriteLn("Vulkan: ASTC LDR texture replacements %s.",
		m_features.astc_textures ? "active" : "not supported by this device/driver");

	// The "no stencil buffer or texture barrier" warning is deliberately NOT shown on Android.
	// UseRenderTargetCopyForFeedback turns texture barriers off by design on the mobile drivers
	// this ships to (see the feedback notes above), so the condition is the NORMAL configuration
	// here rather than a fault — every affected user got a scary "this will break some graphical
	// effects" toast on every boot about a path we chose on purpose. It stays on desktop, where it
	// really does indicate a deficient driver.
#ifndef __ANDROID__
	if (!m_features.texture_barrier && !m_features.stencil_buffer)
	{
		Host::AddKeyedOSDMessage("GSDeviceVK_NoTextureBarrierOrStencilBuffer",
			TRANSLATE_STR("GS",
				"Stencil buffers and texture barriers are both unavailable, this will break some graphical effects."),
			Host::OSD_WARNING_DURATION);
	}
#endif

	m_max_texture_size = m_device_properties.limits.maxImageDimension2D;
	m_max_framebuffer_width = m_device_properties.limits.maxFramebufferWidth;
	m_max_framebuffer_height = m_device_properties.limits.maxFramebufferHeight;

#if defined(_WIN32)
	// ROV (fragment_shader_interlock) is only correct on immediate-mode desktop GPUs.
	// Gate it on a positive vendor allowlist rather than blocklisting known-bad tilers:
	// tilers order fragments per-tile, so pixel_interlock_ordered is either wrong or hangs
	// (Adreno/turnip A6xx hangcheck, PowerVR, Apple, Broadcom). WoA Adreno fails this for free.
	const bool rov_vendor_ok = IsDeviceNVIDIA() || IsDeviceAMD() || IsDeviceIntel();
	m_features.rov = m_optional_extensions.vk_ext_fragment_shader_interlock &&
	                 m_device_features.fragmentStoresAndAtomics &&
	                 has_rov_storage_flags &&
	                 !m_features.framebuffer_fetch &&
	                 rov_vendor_ok;
#else
	// Android and Linux (handheld/mobile targets) are tilers — ROV is never correct here.
	m_features.rov = false;
#endif

	return true;
}

void GSDeviceVK::DrawPrimitive()
{
	g_perfmon.Put(GSPerfMon::DrawCalls, 1);
	vkCmdDraw(GetCurrentCommandBuffer(), m_vertex.count, 1, m_vertex.start, 0);
}

void GSDeviceVK::DrawIndexedPrimitive()
{
	DrawIndexedPrimitive(0, m_index.count);
}

void GSDeviceVK::DrawIndexedPrimitive(int offset, int count)
{
	pxAssert(offset + count <= (int)m_index.count);
	g_perfmon.Put(GSPerfMon::DrawCalls, 1);
	if (m_run_group_open)
	{
		// The state ApplyTFXState took for the run, and this draw: one group.
		m_run_group_open = false;
		AppendRunGroup(m_current_pipeline, m_run_open_mask, m_tfx_textures.data(), m_tfx_sampler, m_tfx_ubo_descriptor_set,
			m_tfx_dynamic_offsets.data(), m_index.start + offset, static_cast<u32>(count), static_cast<s32>(m_vertex.start),
			m_blend_constant_color, m_scissor, m_run_open_flags);
		return;
	}
	const VkCommandBuffer cmdbuf = GetCurrentCommandBuffer();
	// Only a draw of all of m_index: a part of it could use fewer vertices than the whole range, and
	// is left to the driver's read-back as before. The index buffer is bound by now (ApplyTFXState /
	// ApplyUtilityState), which is what the driver matches the range to.
	if (m_cmd_set_index_range && m_index_range_valid && offset == 0 && count == static_cast<int>(m_index.count))
		m_cmd_set_index_range(cmdbuf, m_index.start, static_cast<u32>(count), m_index_min, m_index_max);
	vkCmdDrawIndexed(cmdbuf, count, 1, m_index.start + offset, m_vertex.start, 0);
}

void GSDeviceVK::DrawIndexedPrimitiveVSExpand(int offset, int count, bool vs_indexing, int vs_indexing_expansion)
{
	pxAssert(offset + count <= (int)m_index.count);

	g_perfmon.Put(GSPerfMon::DrawCalls, 1);
	if (vs_indexing)
	{
		SetVSPushConstants(m_vertex.start, m_index.start + offset);
		vkCmdDraw(GetCurrentCommandBuffer(), count * vs_indexing_expansion, 1, 0, 0);
	}
	else
	{
		SetVSPushConstants(m_vertex.start);
		vkCmdDrawIndexed(GetCurrentCommandBuffer(), count, 1, m_index.start + offset, 0, 0);
	}
}

void GSDeviceVK::Draw(const GSHWDrawConfig& config, int offset, int count)
{
	if (config.vs.expand != GSHWDrawConfig::VSExpand::None)
	{
		const bool vs_indexing = config.vs.UseVSExpandIndexBuffer();
		const u32 vs_indexing_expansion = GetExpansionFactor(config.vs.expand);
		DrawIndexedPrimitiveVSExpand(offset, count, vs_indexing, vs_indexing_expansion);
	}
	else
	{
		DrawIndexedPrimitive(offset, count);
	}
}

void GSDeviceVK::Draw(const GSHWDrawConfig& config)
{
	Draw(config, 0, m_index.count);
}

VkFormat GSDeviceVK::LookupNativeFormat(GSTexture::Format format) const
{
	static constexpr std::array<VkFormat, static_cast<int>(GSTexture::Format::Last) + 1> s_format_mapping = {{
		VK_FORMAT_UNDEFINED, // Invalid
		VK_FORMAT_R8G8B8A8_UNORM, // Color
		VK_FORMAT_A2B10G10R10_UNORM_PACK32, // ColorHQ
		VK_FORMAT_R16G16B16A16_SFLOAT, // ColorHDR
		VK_FORMAT_R16G16B16A16_UNORM, // ColorClip
		VK_FORMAT_D32_SFLOAT_S8_UINT, // DepthStencil
		VK_FORMAT_R32_SFLOAT, // DepthColor
		VK_FORMAT_R8_UNORM, // UNorm8
		VK_FORMAT_R16_UINT, // UInt16
		VK_FORMAT_R32_UINT, // UInt32
		VK_FORMAT_R32_SFLOAT, // PrimID
		VK_FORMAT_BC1_RGBA_UNORM_BLOCK, // BC1
		VK_FORMAT_BC2_UNORM_BLOCK, // BC2
		VK_FORMAT_BC3_UNORM_BLOCK, // BC3
		VK_FORMAT_BC7_UNORM_BLOCK, // BC7
		VK_FORMAT_ASTC_4x4_UNORM_BLOCK, // ASTC4x4
		VK_FORMAT_ASTC_5x4_UNORM_BLOCK, // ASTC5x4
		VK_FORMAT_ASTC_5x5_UNORM_BLOCK, // ASTC5x5
		VK_FORMAT_ASTC_6x5_UNORM_BLOCK, // ASTC6x5
		VK_FORMAT_ASTC_6x6_UNORM_BLOCK, // ASTC6x6
		VK_FORMAT_ASTC_8x5_UNORM_BLOCK, // ASTC8x5
		VK_FORMAT_ASTC_8x6_UNORM_BLOCK, // ASTC8x6
		VK_FORMAT_ASTC_8x8_UNORM_BLOCK, // ASTC8x8
		VK_FORMAT_ASTC_10x5_UNORM_BLOCK, // ASTC10x5
		VK_FORMAT_ASTC_10x6_UNORM_BLOCK, // ASTC10x6
		VK_FORMAT_ASTC_10x8_UNORM_BLOCK, // ASTC10x8
		VK_FORMAT_ASTC_10x10_UNORM_BLOCK, // ASTC10x10
		VK_FORMAT_ASTC_12x10_UNORM_BLOCK, // ASTC12x10
		VK_FORMAT_ASTC_12x12_UNORM_BLOCK, // ASTC12x12
	}};

	if (format == GSTexture::Format::ColorClip && m_colorclip_fallback_to_hdr)
		return VK_FORMAT_R16G16B16A16_SFLOAT;

	return (format != GSTexture::Format::DepthStencil || (m_features.stencil_buffer && !m_features.stencil_on_request)) ?
		s_format_mapping[static_cast<int>(format)] :
		VK_FORMAT_D32_SFLOAT;
}

GSTexture* GSDeviceVK::CreateSurface(GSTexture::Usage usage, int width, int height, int levels, GSTexture::Format format)
{
	std::unique_ptr<GSTexture> tex = GSTextureVK::Create(usage, format, width, height, levels);
	if (!tex)
	{
		// We're probably out of vram, try flushing the command buffer to release pending textures.
		PurgePool();
		ExecuteCommandBufferAndRestartRenderPass(
			true, "Couldn't allocate texture.");
		tex = GSTextureVK::Create(usage, format, width, height, levels);
	}

	return tex.release();
}

std::unique_ptr<GSDownloadTexture> GSDeviceVK::CreateDownloadTexture(u32 width, u32 height, GSTexture::Format format)
{
	return GSDownloadTextureVK::Create(width, height, format);
}

void GSDeviceVK::DoCopyRect(GSTexture* sTex, GSTexture* dTex, const GSVector4i& r, u32 destX, u32 destY)
{
	// Empty rect, abort copy.
	if (r.rempty())
	{
		GL_INS("VK: DoCopyRect rect empty.");
		return;
	}

	GSTextureVK* const sTexVK = static_cast<GSTextureVK*>(sTex);
	GSTextureVK* const dTexVK = static_cast<GSTextureVK*>(dTex);
	const GSVector4i dst_rect(0, 0, dTexVK->GetWidth(), dTexVK->GetHeight());
	const bool full_draw_copy = dst_rect.eq(r);

	// Source is cleared, if destination is a render target, we can carry the clear forward.
	if (sTexVK->GetState() == GSTexture::State::Cleared)
	{
		if (dTexVK->IsRenderTargetOrDepthStencil())
		{
			if (ProcessClearsBeforeCopy(sTex, dTex, full_draw_copy))
				return;

			// Do an attachment clear.
			const bool depth = dTexVK->IsDepthStencil();
			OMSetRenderTargets(depth ? nullptr : dTexVK, depth ? dTexVK : nullptr, dst_rect);
			BeginRenderPassForStretchRect(
				dTexVK, dst_rect, GSVector4i(destX, destY, destX + r.width(), destY + r.height()));

			// so use an attachment clear. VkClearValue is a union, so only the aspect we are
			// actually clearing may be written -- filling both destroys the colour's red and
			// green with the depth and the stencil.
			VkClearAttachment ca;
			ca.aspectMask = depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
			ca.colorAttachment = 0;
			if (depth)
			{
				ca.clearValue.depthStencil.depth = sTexVK->GetClearDepth();
				ca.clearValue.depthStencil.stencil = 0;
			}
			else
			{
				GSVector4::store<false>(ca.clearValue.color.float32, sTexVK->GetClearForFormat());
			}

			// The clear rect is in framebuffer coordinates and the framebuffer is the whole
			// destination, so it has to carry the copy's destination offset.
			const VkClearRect cr = {{{static_cast<s32>(destX), static_cast<s32>(destY)},
										{static_cast<u32>(r.width()), static_cast<u32>(r.height())}},
				0u, 1u};
			if (m_emitter)
				m_emitter->RecordOpen();
			vkCmdClearAttachments(GetCurrentCommandBuffer(), 1, &ca, 1, &cr);
			m_date_copy.valid = false; // see OMSetRenderTargets
			m_run_snapshot.stale = 0xFF;

			return;
		}

		// commit the clear to the source first, then do normal copy
		sTexVK->CommitClear();
	}

	g_perfmon.Put(GSPerfMon::TextureCopies, 1);

	// if the destination has been cleared, and we're not overwriting the whole thing, commit the clear first
	// (the area outside of where we're copying to)
	if (dTexVK->GetState() == GSTexture::State::Cleared && !full_draw_copy)
		dTexVK->CommitClear();

	// Depth with and without stencil (stencil_on_request keeps both kinds) cannot be copied as images: Vulkan copies
	// depth only between equal formats. Draw the depth across instead.
	if (sTexVK->GetVkFormat() != dTexVK->GetVkFormat() && sTexVK->IsDepthStencil() && dTexVK->IsDepthStencil()) [[unlikely]]
	{
		DoStretchRect(sTex, GSVector4(r) / GSVector4(sTexVK->GetSize()).xyxy(), dTex,
			GSVector4(GSVector4i(destX, destY, destX + r.width(), destY + r.height())),
			ShaderConvertSelector(ShaderConvert::DEPTH_COPY, 0xf, true), Nearest);
		return;
	}

	// *now* we can do a normal image copy.
	const VkImageAspectFlags src_aspect =
		(sTexVK->IsDepthStencil()) ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
	const VkImageAspectFlags dst_aspect =
		(dTexVK->IsDepthStencil()) ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
	const VkImageCopy ic = {{src_aspect, 0u, 0u, 1u}, {r.left, r.top, 0u}, {dst_aspect, 0u, 0u, 1u},
		{static_cast<s32>(destX), static_cast<s32>(destY), 0u},
		{static_cast<u32>(r.width()), static_cast<u32>(r.height()), 1u}};

	EndRenderPass();

	sTexVK->SetUseFenceCounter(GetCurrentFenceCounter());
	dTexVK->SetWriteFenceCounter(GetCurrentFenceCounter());
	sTexVK->TransitionToLayout(
		(dTexVK == sTexVK) ? GSTextureVK::Layout::TransferSelf : GSTextureVK::Layout::TransferSrc);
	dTexVK->TransitionToLayout(
		(dTexVK == sTexVK) ? GSTextureVK::Layout::TransferSelf : GSTextureVK::Layout::TransferDst);

	vkCmdCopyImage(GetCurrentCommandBuffer(), sTexVK->GetImage(), sTexVK->GetVkLayout(), dTexVK->GetImage(),
		dTexVK->GetVkLayout(), 1, &ic);

	dTexVK->SetState(GSTexture::State::Dirty);
}

void GSDeviceVK::GiveDepthStencil(GSTexture* ds)
{
	// Copy the depth into a spare that has stencil, then trade images: every holder of ds keeps it.
	GSTextureVK* const tex = static_cast<GSTextureVK*>(ds);
	if (!m_features.stencil_on_request || tex->HasStencilAspect())
		return;
	// The draws held back that use ds are recorded first: the copy below has to see what they write. The rows pending in
	// the open pass were decided against the image ds has now, and may sample it.
	FlushDeferredDrawsFor(ds);
	EndRenderPass();
	GSTextureVK* const spare = static_cast<GSTextureVK*>(CreateDepthStencil(tex->GetSize(), false, true, true));
	if (!spare)
		return;

	switch (tex->GetState())
	{
		case GSTexture::State::Cleared:
			ClearDepth(spare, tex->GetClearDepth());
			break;
		case GSTexture::State::Dirty:
			DoStretchRect(tex, GSVector4(0, 0, 1, 1), spare, GSVector4(spare->GetRect()),
				ShaderConvertSelector(ShaderConvert::DEPTH_COPY, 0xf, true), Nearest);
			break;
		default:
			InvalidateRenderTarget(spare);
			break;
	}

	tex->SwapStencilImage(spare);
	Recycle(spare);

	// A game that makes its depth anew each frame asks again each frame. Past 8 swaps within 60 frames, new depth is
	// made with stencil for the next 600 frames, and then without it again: a game that still asks swaps its way back
	// in, and one that stopped, or a game started since, has its depth compressed again.
	if (m_frame - m_depth_stencil_gift_frame > 60)
	{
		m_depth_stencil_gift_frame = m_frame;
		m_depth_stencil_gifts = 0;
	}
	if (++m_depth_stencil_gifts > 8)
		m_depth_stencil_until = m_frame + 600;
}

void GSDeviceVK::DoStretchRect(GSTexture* sTex, const GSVector4& sRect, GSTexture* dTex, const GSVector4& dRect,
	ShaderConvertSelector shader, Filter filter)
{
	pxAssert(dTex);
	filter = shader.SupportsBilinear() ? Nearest : filter; // Don't allow HW bilinear if SW bilinear is needed.
	const bool allow_discard = (shader.Mask() == 0xf);
	// SW bilinear reads the source's size from the push constants (see SAMPLE_RGBA_DEPTH_BILN in convert.glsl).
	if (shader.Biln())
	{
		const GSVector2i source_size = sTex->GetSize();
		SetUtilityPushConstants(&source_size, sizeof(source_size));
	}
	DoStretchRect(static_cast<GSTextureVK*>(sTex), sRect, static_cast<GSTextureVK*>(dTex), dRect,
		GetConvertPipelineFor(shader, static_cast<GSTextureVK*>(dTex)), filter, allow_discard);
}

void GSDeviceVK::PresentRect(GSTexture* sTex, const GSVector4& sRect, const GSVector4& dRect,
	PresentShader shader, Filter filter)
{
	DisplayConstantBuffer cb;
	cb.SetSource(sRect, sTex->GetSize());
	cb.SetTarget(dRect, GetPresentationSize());
	SetUtilityPushConstants(&cb, sizeof(cb));

	DoStretchRect(static_cast<GSTextureVK*>(sTex), sRect, nullptr, dRect, m_present[static_cast<int>(shader)], filter,
		true);
}

void GSDeviceVK::DoDrawMultiStretchRects(
	const MultiStretchRect* rects, u32 num_rects, GSTexture* dTex, ShaderConvertSelector shader)
{
	GSTexture* last_tex = rects[0].src;
	Filter last_filter = rects[0].filter;
	u8 last_wmask = rects[0].wmask.wrgba;

	u32 first = 0;
	u32 count = 1;

	// Make sure all textures are in shader read only layout, so we don't need to break
	// the render pass to transition.
	for (u32 i = 0; i < num_rects; i++)
	{
		GSTextureVK* const stex = static_cast<GSTextureVK*>(rects[i].src);
		stex->CommitClear();
		if (stex->GetLayout() != GSTextureVK::Layout::ShaderReadOnly)
		{
			EndRenderPass();
			stex->TransitionToLayout(GSTextureVK::Layout::ShaderReadOnly);
		}
	}

	for (u32 i = 1; i < num_rects; i++)
	{
		if (rects[i].src == last_tex && rects[i].filter == last_filter && rects[i].wmask.wrgba == last_wmask)
		{
			count++;
			continue;
		}

		DoMultiStretchRects(rects + first, count, static_cast<GSTextureVK*>(dTex), shader);
		last_tex = rects[i].src;
		last_filter = rects[i].filter;
		last_wmask = rects[i].wmask.wrgba;
		first += count;
		count = 1;
	}

	DoMultiStretchRects(rects + first, count, static_cast<GSTextureVK*>(dTex), shader);
}

void GSDeviceVK::DoMultiStretchRects(
	const MultiStretchRect* rects, u32 num_rects, GSTextureVK* dTex, ShaderConvertSelector shader)
{
	g_perfmon.Put(GSPerfMon::TextureCopies, 1);
	
	// Set up vertices first.
	const u32 vertex_reserve_size = num_rects * 4 * sizeof(GSVertexPT1);
	const u32 index_reserve_size = num_rects * 6 * sizeof(u16);
	if (!m_vertex_stream_buffer.ReserveMemory(vertex_reserve_size, sizeof(GSVertexPT1)) ||
		!m_index_stream_buffer.ReserveMemory(index_reserve_size, sizeof(u16)))
	{
		ExecuteCommandBufferAndRestartRenderPass(false, "Uploading bytes to vertex buffer");
		if (!m_vertex_stream_buffer.ReserveMemory(vertex_reserve_size, sizeof(GSVertexPT1)) ||
			!m_index_stream_buffer.ReserveMemory(index_reserve_size, sizeof(u16)))
		{
			pxFailRel("Failed to reserve space for vertices or indices");
		}
	}

	// Pain in the arse because the primitive topology for the pipelines is all triangle strips.
	// Don't use primitive restart here, it ends up slower on some drivers.
	const GSVector2 ds(static_cast<float>(dTex->GetWidth()), static_cast<float>(dTex->GetHeight()));
	GSVertexPT1* verts = reinterpret_cast<GSVertexPT1*>(m_vertex_stream_buffer.GetCurrentHostPointer());
	u16* idx = reinterpret_cast<u16*>(m_index_stream_buffer.GetCurrentHostPointer());
	u32 icount = 0;
	u32 vcount = 0;
	for (u32 i = 0; i < num_rects; i++)
	{
		const GSVector4& sRect = rects[i].src_rect;
		const GSVector4& dRect = rects[i].dst_rect;

		const float inv_x = 2.0f / ds.x;
		const float inv_y = 2.0f / ds.y;

		const float left = dRect.x * inv_x - 1.0f;
		const float right = dRect.z * inv_x - 1.0f;
		const float top = 1.0f - dRect.y * inv_y;
		const float bottom = 1.0f - dRect.w * inv_y;

		const u32 vstart = vcount;
		verts[vcount++] = {GSVector4(left, top, 0.5f, 1.0f), GSVector2(sRect.x, sRect.y)};
		verts[vcount++] = {GSVector4(right, top, 0.5f, 1.0f), GSVector2(sRect.z, sRect.y)};
		verts[vcount++] = {GSVector4(left, bottom, 0.5f, 1.0f), GSVector2(sRect.x, sRect.w)};
		verts[vcount++] = {GSVector4(right, bottom, 0.5f, 1.0f), GSVector2(sRect.z, sRect.w)};

		if (i > 0)
			idx[icount++] = vstart;

		idx[icount++] = vstart;
		idx[icount++] = vstart + 1;
		idx[icount++] = vstart + 2;
		idx[icount++] = vstart + 3;
		idx[icount++] = vstart + 3;
	};

	m_vertex.start = m_vertex_stream_buffer.GetCurrentOffset() / sizeof(GSVertexPT1);
	m_vertex.count = vcount;
	m_index.start = m_index_stream_buffer.GetCurrentOffset() / sizeof(u16);
	m_index.count = icount;
	// Four vertices a rect from 0, each one indexed.
	m_index_min = 0;
	m_index_max = static_cast<u16>(vcount - 1);
	m_index_range_valid = (vcount > 0);
	m_vertex_stream_buffer.CommitMemory(vcount * sizeof(GSVertexPT1));
	m_index_stream_buffer.CommitMemory(icount * sizeof(u16));
	SetIndexBuffer(m_index_stream_buffer.GetBuffer());

	// Even though we're batching, a cmdbuffer submit could've messed this up.
	const GSVector4i rc(dTex->GetRect());
	OMSetRenderTargets(dTex->IsRenderTarget() ? dTex : nullptr, dTex->IsDepthStencil() ? dTex : nullptr, rc);
	// A pass opened over its draws (m_narrow_render_area) holds the rects only if it covers the target.
	if (m_narrow_render_area && InRenderPass() && !m_current_render_pass_area.rcontains(rc))
		EndRenderPass();
	if (!InRenderPass())
		BeginRenderPassForStretchRect(dTex, rc, rc, false);
	SetUtilityTexture(rects[0].src, rects[0].filter == Biln ? m_linear_sampler : m_point_sampler);
	// SW bilinear reads the source's size from the push constants (see SAMPLE_RGBA_DEPTH_BILN in convert.glsl).
	if (shader.Biln())
	{
		const GSVector2i source_size = rects[0].src->GetSize();
		SetUtilityPushConstants(&source_size, sizeof(source_size));
	}

	SetPipeline(GetConvertPipelineFor(shader.SetMask(rects[0].wmask.wrgba), dTex));

	if (ApplyUtilityState())
		DrawIndexedPrimitive();
}

void GSDeviceVK::BeginRenderPassForStretchRect(
	GSTextureVK* dTex, const GSVector4i& dtex_rc, const GSVector4i& dst_rc, bool allow_discard)
{
	pxAssert(dst_rc.x >= 0 && dst_rc.y >= 0 && dst_rc.z <= dTex->GetWidth() && dst_rc.w <= dTex->GetHeight());

	const VkAttachmentLoadOp load_op =
		(allow_discard && dst_rc.eq(dtex_rc)) ? VK_ATTACHMENT_LOAD_OP_DONT_CARE : GetLoadOpForTexture(dTex);
	dTex->SetState(GSTexture::State::Dirty);

	if (dTex->IsDepthStencil())
	{
		const bool s8 = (DepthSlot(dTex) == 2);
		if (load_op == VK_ATTACHMENT_LOAD_OP_CLEAR)
			BeginClearRenderPass(s8 ? m_utility_depth_s8_render_pass_clear : m_utility_depth_render_pass_clear, dtex_rc,
				dTex->GetClearDepth(), 0);
		else if (load_op == VK_ATTACHMENT_LOAD_OP_DONT_CARE)
			BeginRenderPass(s8 ? m_utility_depth_s8_render_pass_discard : m_utility_depth_render_pass_discard, dtex_rc);
		else
			BeginRenderPass(s8 ? m_utility_depth_s8_render_pass_load : m_utility_depth_render_pass_load, dtex_rc);
	}
	else if (dTex->GetFormat() == GSTexture::Format::Color)
	{
		if (load_op == VK_ATTACHMENT_LOAD_OP_CLEAR)
			BeginClearRenderPass(m_utility_color_render_pass_clear, dtex_rc, dTex->GetClearColor());
		else
			BeginRenderPass((load_op == VK_ATTACHMENT_LOAD_OP_DONT_CARE) ? m_utility_color_render_pass_discard :
			                                                               m_utility_color_render_pass_load, dtex_rc);
	}
	else
	{
		// integer formats, etc
		const VkRenderPass rp = GetRenderPass(dTex->GetVkFormat(), VK_FORMAT_UNDEFINED, load_op,
			VK_ATTACHMENT_STORE_OP_STORE, VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE);
		if (load_op == VK_ATTACHMENT_LOAD_OP_CLEAR)
		{
			BeginClearRenderPass(rp, dtex_rc, dTex->GetClearColor());
		}
		else
		{
			BeginRenderPass(rp, dtex_rc);
		}
	}
}

void GSDeviceVK::DoStretchRect(GSTextureVK* sTex, const GSVector4& sRect, GSTextureVK* dTex, const GSVector4& dRect,
	VkPipeline pipeline, Filter filter, bool allow_discard)
{
	if (sTex->GetLayout() != GSTextureVK::Layout::ShaderReadOnly)
	{
		// can't transition in a render pass
		EndRenderPass();
		sTex->TransitionToLayout(GSTextureVK::Layout::ShaderReadOnly);
	}

	SetUtilityTexture(sTex, filter == Biln ? m_linear_sampler : m_point_sampler);
	SetPipeline(pipeline);

	const bool is_present = (!dTex);
	const bool depth = (dTex && dTex->IsDepthStencil());
	const GSVector2i size(is_present ? GetPresentationSize() : dTex->GetSize());
	const GSVector4i dtex_rc(0, 0, size.x, size.y);
	const GSVector4i dst_rc(GSVector4i(dRect).rintersect(dtex_rc));

	// switch rts (which might not end the render pass), so check the bounds
	if (!is_present)
	{
		OMSetRenderTargets(depth ? nullptr : dTex, depth ? dTex : nullptr, dst_rc);
		if (InRenderPass() && dTex->GetState() == GSTexture::State::Cleared)
			EndRenderPass();
		// A pass opened over its draws (m_narrow_render_area) holds the stretch only if it covers it.
		if (m_narrow_render_area && InRenderPass() &&
			!m_current_render_pass_area.rcontains(GSVector4i(static_cast<int>(std::floor(dRect.x)),
				static_cast<int>(std::floor(dRect.y)), static_cast<int>(std::ceil(dRect.z)),
				static_cast<int>(std::ceil(dRect.w))).rintersect(dtex_rc)))
		{
			EndRenderPass();
		}
	}
	else
	{
		// this is for presenting, we don't want to screw with the viewport/scissor set by display
		m_dirty_flags &= ~(DIRTY_FLAG_VIEWPORT | DIRTY_FLAG_SCISSOR);
	}

	if (!is_present && !InRenderPass())
		BeginRenderPassForStretchRect(dTex, dtex_rc, dst_rc, allow_discard);

	DrawStretchRect(sRect, dRect, size);
}

// Rotate a logical-NDC point (x, y) into physical-NDC by `rotation`, the present rotation
// (the user's DisplayRotation plus the swap chain pre-rotation, GSDevice::GetPresentRotation).
// Used by the present pass to map a quad laid out for the logical window onto the swap chain
// image.
//   Rot0:   (x,  y)
//   Rot90:  (y, -x)   (image rotates 90° CW on the panel)
//   Rot180: (-x,-y)
//   Rot270: (-y, x)   (image rotates 90° CCW on the panel)
static void RotateNDCForPresent(DisplayRotation rotation, float& x, float& y)
{
	switch (rotation)
	{
		case DisplayRotation::Rot90:
		{
			const float nx = y;
			const float ny = -x;
			x = nx;
			y = ny;
			break;
		}
		case DisplayRotation::Rot180:
			x = -x;
			y = -y;
			break;
		case DisplayRotation::Rot270:
		{
			const float nx = -y;
			const float ny = x;
			x = nx;
			y = ny;
			break;
		}
		case DisplayRotation::Rot0:
		default:
			break;
	}
}

void GSDeviceVK::DrawStretchRect(const GSVector4& sRect, const GSVector4& dRect, const GSVector2i& ds)
{
	g_perfmon.Put(GSPerfMon::TextureCopies, 1);

	// ia
	const float inv_x = 2.0f / ds.x;
	const float inv_y = 2.0f / ds.y;

	float left = dRect.x * inv_x - 1.0f;
	float right = dRect.z * inv_x - 1.0f;
	float top = 1.0f - dRect.y * inv_y;
	float bottom = 1.0f - dRect.w * inv_y;

	// Present pass: map logical-NDC (computed against the rotated window) onto
	// the unrotated physical swapchain viewport. Non-present passes pass the
	// real dst-texture size in `ds` and must not rotate.
	const DisplayRotation rotation = m_is_presenting ? GetPresentRotation() : DisplayRotation::Rot0;
	if (rotation != DisplayRotation::Rot0)
	{
		float tlx = left, tly = top;
		float trx = right, try_ = top;
		float blx = left, bly = bottom;
		float brx = right, bry = bottom;
		RotateNDCForPresent(rotation, tlx, tly);
		RotateNDCForPresent(rotation, trx, try_);
		RotateNDCForPresent(rotation, blx, bly);
		RotateNDCForPresent(rotation, brx, bry);

		const GSVertexPT1 vertices[] = {
			{GSVector4(tlx, tly, 0.5f, 1.0f), GSVector2(sRect.x, sRect.y)},
			{GSVector4(trx, try_, 0.5f, 1.0f), GSVector2(sRect.z, sRect.y)},
			{GSVector4(blx, bly, 0.5f, 1.0f), GSVector2(sRect.x, sRect.w)},
			{GSVector4(brx, bry, 0.5f, 1.0f), GSVector2(sRect.z, sRect.w)},
		};
		IASetVertexBuffer(vertices, sizeof(vertices[0]), std::size(vertices));
	}
	else
	{
		const GSVertexPT1 vertices[] = {
			{GSVector4(left, top, 0.5f, 1.0f), GSVector2(sRect.x, sRect.y)},
			{GSVector4(right, top, 0.5f, 1.0f), GSVector2(sRect.z, sRect.y)},
			{GSVector4(left, bottom, 0.5f, 1.0f), GSVector2(sRect.x, sRect.w)},
			{GSVector4(right, bottom, 0.5f, 1.0f), GSVector2(sRect.z, sRect.w)},
		};
		IASetVertexBuffer(vertices, sizeof(vertices[0]), std::size(vertices));
	}

	if (ApplyUtilityState())
		DrawPrimitive();
}

void GSDeviceVK::BlitRect(GSTexture* sTex, const GSVector4i& sRect, u32 sLevel, GSTexture* dTex,
	const GSVector4i& dRect, u32 dLevel, Filter filter)
{
	GSTextureVK* sTexVK = static_cast<GSTextureVK*>(sTex);
	GSTextureVK* dTexVK = static_cast<GSTextureVK*>(dTex);

	EndRenderPass();

	sTexVK->TransitionToLayout(GSTextureVK::Layout::TransferSrc);
	dTexVK->TransitionToLayout(GSTextureVK::Layout::TransferDst);

	// ensure we don't leave this bound later on
	if (m_tfx_textures[0] == sTexVK)
		PSSetShaderResource(0, nullptr, false);

	pxAssert(sTexVK->IsDepthStencil() == dTexVK->IsDepthStencil());
	const VkImageAspectFlags aspect =
		sTexVK->IsDepthStencil() ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
	const VkImageBlit ib{{aspect, sLevel, 0u, 1u}, {{sRect.left, sRect.top, 0}, {sRect.right, sRect.bottom, 1}},
		{aspect, dLevel, 0u, 1u}, {{dRect.left, dRect.top, 0}, {dRect.right, dRect.bottom, 1}}};

	vkCmdBlitImage(GetCurrentCommandBuffer(), sTexVK->GetImage(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
		dTexVK->GetImage(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &ib,
		filter == Biln ? VK_FILTER_LINEAR : VK_FILTER_NEAREST);
}

void GSDeviceVK::DoUpdateCLUTTexture(
	GSTexture* sTex, float sScale, u32 offsetX, u32 offsetY, GSTexture* dTex, u32 dOffset, u32 dSize)
{
	// Super annoying, but apparently NVIDIA doesn't like floats/ints packed together in the same vec4?
	struct alignas(16) Uniforms
	{
		u32 offsetX, offsetY, dOffset, pad1;
		float scale;
		float pad2[3];
	};

	const Uniforms uniforms = {offsetX, offsetY, dOffset, 0, sScale, {}};
	SetUtilityPushConstants(&uniforms, sizeof(uniforms));

	const GSVector4 dRect(0, 0, dSize, 1);
	const ShaderConvert shader = (dSize == 16) ? ShaderConvert::CLUT_4 : ShaderConvert::CLUT_8;
	DoStretchRect(static_cast<GSTextureVK*>(sTex), GSVector4::zero(), static_cast<GSTextureVK*>(dTex), dRect,
		GetConvertPipeline(shader), Nearest, true);
}

void GSDeviceVK::DoConvertToIndexedTexture(
	GSTexture* sTex, float sScale, u32 offsetX, u32 offsetY, u32 SBW, u32 SPSM, GSTexture* dTex, u32 DBW, u32 DPSM)
{
	struct alignas(16) Uniforms
	{
		u32 SBW;
		u32 DBW;
		u32 PSM;
		u32 pad1[1];
		float ScaleFactor;
		float pad2[3];
	};

	const Uniforms uniforms = {SBW, DBW, SPSM, {}, sScale, {}};
	SetUtilityPushConstants(&uniforms, sizeof(uniforms));

	const ShaderConvert shader = ((SPSM & 0xE) == 0) ? ShaderConvert::RGBA_TO_8I : ShaderConvert::RGB5A1_TO_8I;
	const GSVector4 dRect(0, 0, dTex->GetWidth(), dTex->GetHeight());
	DoStretchRect(static_cast<GSTextureVK*>(sTex), GSVector4::zero(), static_cast<GSTextureVK*>(dTex), dRect,
		GetConvertPipeline(shader), Nearest, true);
}

void GSDeviceVK::DoFilteredDownsampleTexture(GSTexture* sTex, GSTexture* dTex, u32 downsample_factor, const GSVector2i& clamp_min, const GSVector4& dRect)
{
	struct alignas(16) Uniforms
	{
		GSVector2i clamp_min;
		int downsample_factor;
		int pad0;
		float weight;
		float step_multiplier;
		float pad1[2];
	};

	const Uniforms uniforms = {
		clamp_min, static_cast<int>(downsample_factor), 0, static_cast<float>(downsample_factor * downsample_factor), (GSConfig.UserHacks_NativeScaling > GSNativeScaling::Aggressive) ? 2.0f : 1.0f};
	SetUtilityPushConstants(&uniforms, sizeof(uniforms));

	const ShaderConvert shader = ShaderConvert::DOWNSAMPLE_COPY;
	//const GSVector4 dRect = GSVector4(dTex->GetRect());
	DoStretchRect(static_cast<GSTextureVK*>(sTex), GSVector4::zero(), static_cast<GSTextureVK*>(dTex), dRect,
		GetConvertPipeline(shader), Nearest, true);
}

void GSDeviceVK::DoMerge(GSTexture* sTex[3], GSVector4* sRect, GSTexture* dTex, GSVector4* dRect,
	const MergeTopBand* top_band, const GSRegPMODE& PMODE, const GSRegEXTBUF& EXTBUF, u32 c, const Filter filter)
{
	GL_PUSH("DoMerge");

	const GSVector4 full_r(0.0f, 0.0f, 1.0f, 1.0f);
	const u32 yuv_constants[4] = {EXTBUF.EMODA, EXTBUF.EMODC};
	const GSVector4 bg_color = GSVector4::unorm8(c);
	const bool feedback_write_2 = PMODE.EN2 && sTex[2] != nullptr && EXTBUF.FBIN == 1;
	const bool feedback_write_1 = PMODE.EN1 && sTex[2] != nullptr && EXTBUF.FBIN == 0;
	const bool feedback_write_2_but_blend_bg = feedback_write_2 && PMODE.SLBG == 1;
	const VkSampler& sampler = filter == Biln ? m_linear_sampler : m_point_sampler;
	// Merge the 2 source textures (sTex[0],sTex[1]). Final results go to dTex. Feedback write will go to sTex[2].
	// If either 2nd output is disabled or SLBG is 1, a background color will be used.
	// Note: background color is also used when outside of the unit rectangle area
	EndRenderPass();

	// transition everything before starting the new render pass
	const bool has_input_0 = (sTex[0] &&
		(sTex[0]->GetState() == GSTexture::State::Dirty || (sTex[0]->GetState() == GSTexture::State::Cleared || sTex[0]->GetClearColor() != 0)));
	const bool has_input_1 = (PMODE.SLBG == 0 || feedback_write_2_but_blend_bg) && sTex[1] &&
		(sTex[1]->GetState() == GSTexture::State::Dirty || (sTex[1]->GetState() == GSTexture::State::Cleared || sTex[1]->GetClearColor() != 0));
	if (has_input_0)
	{
		static_cast<GSTextureVK*>(sTex[0])->CommitClear();
		static_cast<GSTextureVK*>(sTex[0])->TransitionToLayout(GSTextureVK::Layout::ShaderReadOnly);
	}
	if (has_input_1)
	{
		static_cast<GSTextureVK*>(sTex[1])->CommitClear();
		static_cast<GSTextureVK*>(sTex[1])->TransitionToLayout(GSTextureVK::Layout::ShaderReadOnly);
	}
	static_cast<GSTextureVK*>(dTex)->TransitionToLayout(GSTextureVK::Layout::ColorAttachment);

	const GSVector2i dsize(dTex->GetSize());
	const GSVector4i darea(0, 0, dsize.x, dsize.y);
	bool dcleared = false;
	if (sTex[1] && (PMODE.SLBG == 0 || feedback_write_2_but_blend_bg))
	{
		// 2nd output is enabled and selected. Copy it to destination so we can blend it with 1st output
		// Note: value outside of dRect must contains the background color (c)
		if (sTex[1]->GetState() == GSTexture::State::Dirty)
		{
			static_cast<GSTextureVK*>(sTex[1])->TransitionToLayout(GSTextureVK::Layout::ShaderReadOnly);
			OMSetRenderTargets(dTex, nullptr, darea);
			SetUtilityTexture(sTex[1], sampler);
			BeginClearRenderPass(m_utility_color_render_pass_clear, darea, c);
			SetPipeline(GetConvertPipeline(ShaderConvert::COPY));
			DrawStretchRect(sRect[1], PMODE.SLBG ? dRect[2] : dRect[1], dsize);
			if (top_band[1].enabled)
				DrawStretchRect(top_band[1].src, top_band[1].dst, dsize);
			dTex->SetState(GSTexture::State::Dirty);
			dcleared = true;
		}
	}

	// Upload constant to select YUV algo
	const GSVector2i fbsize(sTex[2] ? sTex[2]->GetSize() : GSVector2i(0, 0));
	const GSVector4i fbarea(0, 0, fbsize.x, fbsize.y);
	if (feedback_write_2)
	{
		EndRenderPass();
		OMSetRenderTargets(sTex[2], nullptr, fbarea);
		if (dcleared)
			SetUtilityTexture(dTex, sampler);
		// sTex[2] can be sTex[0], in which case it might be cleared (e.g. Xenosaga).
		BeginRenderPassForStretchRect(static_cast<GSTextureVK*>(sTex[2]), fbarea, GSVector4i(dRect[2]));
		if (dcleared)
		{
			SetPipeline(GetConvertPipeline(ShaderConvert::YUV));
			SetUtilityPushConstants(yuv_constants, sizeof(yuv_constants));
			DrawStretchRect(full_r, dRect[2], fbsize);
		}
		EndRenderPass();

		if (sTex[0] == sTex[2])
		{
			// need a barrier here because of the render pass
			static_cast<GSTextureVK*>(sTex[2])->TransitionToLayout(GSTextureVK::Layout::ShaderReadOnly);
		}
	}

	// Restore background color to process the normal merge
	if (feedback_write_2_but_blend_bg || !dcleared)
	{
		EndRenderPass();
		OMSetRenderTargets(dTex, nullptr, darea);
		BeginClearRenderPass(m_utility_color_render_pass_clear, darea, c);
		dTex->SetState(GSTexture::State::Dirty);
	}
	else if (!InRenderPass())
	{
		OMSetRenderTargets(dTex, nullptr, darea);
		BeginRenderPass(m_utility_color_render_pass_load, darea);
	}

	if (sTex[0] && sTex[0]->GetState() == GSTexture::State::Dirty)
	{
		// 1st output is enabled. It must be blended
		SetUtilityTexture(sTex[0], sampler);
		SetPipeline(m_merge[PMODE.MMOD]);
		SetUtilityPushConstants(&bg_color, sizeof(bg_color));
		DrawStretchRect(sRect[0], dRect[0], dTex->GetSize());
		if (top_band[0].enabled)
			DrawStretchRect(top_band[0].src, top_band[0].dst, dTex->GetSize());
	}

	if (feedback_write_1)
	{
		EndRenderPass();
		SetPipeline(GetConvertPipeline(ShaderConvert::YUV));
		SetUtilityTexture(dTex, sampler);
		SetUtilityPushConstants(yuv_constants, sizeof(yuv_constants));
		OMSetRenderTargets(sTex[2], nullptr, fbarea);
		BeginRenderPass(m_utility_color_render_pass_load, fbarea);
		DrawStretchRect(full_r, dRect[2], dsize);
	}

	EndRenderPass();

	// this texture is going to get used as an input, so make sure we don't read undefined data
	static_cast<GSTextureVK*>(dTex)->CommitClear();
	static_cast<GSTextureVK*>(dTex)->TransitionToLayout(GSTextureVK::Layout::ShaderReadOnly);
}

void GSDeviceVK::DoInterlace(GSTexture* sTex, const GSVector4& sRect, GSTexture* dTex, const GSVector4& dRect,
	ShaderInterlace shader, Filter filter, const InterlaceConstantBuffer& cb)
{
	static_cast<GSTextureVK*>(dTex)->TransitionToLayout(GSTextureVK::Layout::ColorAttachment);

	const GSVector4i rc = GSVector4i(dRect);
	const GSVector4i dtex_rc = dTex->GetRect();
	const GSVector4i clamped_rc = rc.rintersect(dtex_rc);
	EndRenderPass();
	OMSetRenderTargets(dTex, nullptr, clamped_rc);
	SetUtilityTexture(sTex, filter == Biln ? m_linear_sampler : m_point_sampler);
	BeginRenderPassForStretchRect(static_cast<GSTextureVK*>(dTex), dTex->GetRect(), clamped_rc, false);
	SetPipeline(m_interlace[static_cast<int>(shader)]);
	SetUtilityPushConstants(&cb, sizeof(cb));
	DrawStretchRect(sRect, dRect, dTex->GetSize());
	EndRenderPass();

	static_cast<GSTextureVK*>(dTex)->TransitionToLayout(GSTextureVK::Layout::ShaderReadOnly);
}

void GSDeviceVK::DoShadeBoost(GSTexture* sTex, GSTexture* dTex, const float params[4])
{
	const GSVector4 sRect = GSVector4(0.0f, 0.0f, 1.0f, 1.0f);
	const GSVector4i dRect = dTex->GetRect();
	EndRenderPass();
	OMSetRenderTargets(dTex, nullptr, dRect);
	SetUtilityTexture(sTex, m_point_sampler);
	BeginRenderPass(m_utility_color_render_pass_discard, dRect);
	dTex->SetState(GSTexture::State::Dirty);
	SetPipeline(m_shadeboost_pipeline);
	SetUtilityPushConstants(params, sizeof(float) * 4);
	DrawStretchRect(sRect, GSVector4(dRect), dTex->GetSize());
	EndRenderPass();

	static_cast<GSTextureVK*>(dTex)->TransitionToLayout(GSTextureVK::Layout::ShaderReadOnly);
}

void GSDeviceVK::DoFXAA(GSTexture* sTex, GSTexture* dTex)
{
	const GSVector4 sRect = GSVector4(0.0f, 0.0f, 1.0f, 1.0f);
	const GSVector4i dRect = dTex->GetRect();
	EndRenderPass();
	OMSetRenderTargets(dTex, nullptr, dRect);
	SetUtilityTexture(sTex, m_linear_sampler);
	BeginRenderPass(m_utility_color_render_pass_discard, dRect);
	dTex->SetState(GSTexture::State::Dirty);
	// fxaa.fx reads the source's size from the push constants rather than with textureSize().
	const GSVector2 source_size(static_cast<float>(sTex->GetWidth()), static_cast<float>(sTex->GetHeight()));
	SetUtilityPushConstants(&source_size, sizeof(source_size));
	SetPipeline(m_fxaa_pipeline);
	DrawStretchRect(sRect, GSVector4(dRect), dTex->GetSize());
	EndRenderPass();

	static_cast<GSTextureVK*>(dTex)->TransitionToLayout(GSTextureVK::Layout::ShaderReadOnly);
}

#ifdef ARMSX2_HAS_LIBRASHADER

static void ReportShaderChainError(const char* what, libra_error_t err)
{
	char* msg = nullptr;
	if (libra_error_write(err, &msg) == 0 && msg)
	{
		Console.Error("(GS) librashader %s failed: %s", what, msg);
		libra_error_free_string(&msg);
	}
	else
	{
		Console.Error("(GS) librashader %s failed (errno %d)", what, static_cast<int>(libra_error_errno(err)));
	}
	libra_error_free(&err);
}

#endif

void GSDeviceVK::DestroyShaderChain()
{
#ifdef ARMSX2_HAS_LIBRASHADER
	if (m_shader_chain)
	{
		// The frames submitted last may still be running, and they use the chain's pipelines and images.
		WaitForGPUIdle();
		libra_vk_filter_chain_t chain = static_cast<libra_vk_filter_chain_t>(m_shader_chain);
		libra_vk_filter_chain_free(&chain);
		m_shader_chain = nullptr;
	}
#endif
	m_shader_chain_preset.clear();
	m_shader_chain_failed = false;
	m_shader_frame_count = 0;
	m_shader_param_generation = 0;
}

void GSDeviceVK::ApplyShaderChainParams()
{
#ifdef ARMSX2_HAS_LIBRASHADER
	// Per-frame fast path: one atomic load. The lock and the copy only happen on the
	// frames where the user actually moved something.
	const u64 generation = GetShaderChainParamGeneration();
	if (generation == m_shader_param_generation)
		return;

	std::vector<std::pair<std::string, float>> params;
	if (GetShaderChainParams(m_shader_chain_preset, &params))
	{
		libra_vk_filter_chain_t chain = static_cast<libra_vk_filter_chain_t>(m_shader_chain);
		for (const auto& [name, value] : params)
		{
			// A preset can be swapped under a stale override set, so an unknown parameter
			// name is a routine miss, not a fault: report nothing and keep going, since
			// the remaining names are still valid.
			if (libra_error_t err = libra_vk_filter_chain_set_param(&chain, name.c_str(), value))
				libra_error_free(&err);
		}
	}

	// Set even when the store held another preset's values or none at all — otherwise this
	// re-runs the lookup on every frame for as long as the generation stays ahead.
	m_shader_param_generation = generation;
#endif
}

bool GSDeviceVK::DoApplyShaderChain(GSTexture* sTex, GSTexture* dTex)
{
#ifndef ARMSX2_HAS_LIBRASHADER
	return false;
#else
	// A preset that fails to compile must not be retried every frame — that would run a
	// full slang compile 60x/sec. Latch the failure until the user picks another preset.
	if (m_shader_chain_failed && m_shader_chain_preset == GSConfig.ShaderChainPreset)
		return false;

	if (!m_shader_chain || m_shader_chain_preset != GSConfig.ShaderChainPreset)
	{
		DestroyShaderChain();
		m_shader_chain_preset = GSConfig.ShaderChainPreset;

		libra_shader_preset_t preset = nullptr;
		if (libra_error_t err = libra_preset_create(m_shader_chain_preset.c_str(), &preset))
		{
			ReportShaderChainError("preset load", err);
			m_shader_chain_failed = true;
			return false;
		}

		libra_device_vk_t vk = {};
		vk.physical_device = m_physical_device;
		vk.instance = m_instance;
		vk.device = m_device;
		vk.queue = m_graphics_queue;
		// librashader resolves Vulkan through this loader rather than linking it, which
		// is why it transparently rides a user's custom Turnip ICD.
		vk.entry = vkGetInstanceProcAddr;

		// create() invalidates `preset` unconditionally ("the shader preset is
		// immediately invalidated"), so it must NOT be freed afterwards on either path.
		// librashader frees what a frame() call recorded frames_in_flight calls later. Frame
		// generation also runs the chain once per generated frame, up to three more calls per
		// vsync, some in one command buffer, so the default of three would free objects a pending
		// command buffer still uses. Sixteen covers four calls a vsync over four vsyncs in flight.
		filter_chain_vk_opt_t opt = {};
		opt.version = LIBRASHADER_CURRENT_VERSION;
		opt.frames_in_flight = 16;
		libra_vk_filter_chain_t chain = nullptr;
		if (libra_error_t err = libra_vk_filter_chain_create(&preset, vk, &opt, &chain))
		{
			ReportShaderChainError("chain create", err);
			m_shader_chain_failed = true;
			return false;
		}

		m_shader_chain = chain;
		m_shader_frame_count = 0;
		// The new chain sits at the preset's initial values, so whatever we last pushed is
		// gone with the old one — force ApplyShaderChainParams to feed it again.
		m_shader_param_generation = 0;
		Console.WriteLn("(GS) librashader: loaded preset '%s'", m_shader_chain_preset.c_str());
	}

	// GS thread, chain alive, before the frame call — the only place a set_param is safe.
	ApplyShaderChainParams();

	GSTextureVK* const src = static_cast<GSTextureVK*>(sTex);
	GSTextureVK* const dst = static_cast<GSTextureVK*>(dTex);

	// The chain records its own render passes, so it must not run inside one of ours.
	EndRenderPass();

	// librashader's contract: source in SHADER_READ_ONLY_OPTIMAL, target in
	// COLOR_ATTACHMENT_OPTIMAL.
	src->TransitionToLayout(GSTextureVK::Layout::ShaderReadOnly);
	dst->TransitionToLayout(GSTextureVK::Layout::ColorAttachment);

	const libra_image_vk_t in = {src->GetImage(), src->GetVkFormat(),
		static_cast<uint32_t>(src->GetWidth()), static_cast<uint32_t>(src->GetHeight())};
	const libra_image_vk_t out = {dst->GetImage(), dst->GetVkFormat(),
		static_cast<uint32_t>(dst->GetWidth()), static_cast<uint32_t>(dst->GetHeight())};
	const libra_viewport_t vp = {0.0f, 0.0f,
		static_cast<uint32_t>(dst->GetWidth()), static_cast<uint32_t>(dst->GetHeight())};

	// Every librashader entry point takes the chain handle by address, not by value.
	libra_vk_filter_chain_t chain = static_cast<libra_vk_filter_chain_t>(m_shader_chain);
	if (libra_error_t err = libra_vk_filter_chain_frame(&chain, GetCurrentCommandBuffer(),
			m_shader_frame_count, in, out, &vp, nullptr, nullptr))
	{
		ReportShaderChainError("frame", err);
		m_shader_chain_failed = true;
		return false;
	}
	m_shader_frame_count++;

	// The chain left the target in COLOR_ATTACHMENT_OPTIMAL behind the tracker's back, so
	// resync it WITHOUT emitting a barrier (Override), then transition for real to the
	// ShaderReadOnly that DoFXAA/DoShadeBoost also leave behind and the presenter expects.
	// Skipping the Override would make the next barrier start from a stale layout.
	dst->OverrideImageLayout(GSTextureVK::Layout::ColorAttachment);
	dst->TransitionToLayout(GSTextureVK::Layout::ShaderReadOnly);
	dst->SetState(GSTexture::State::Dirty);

	// Submit after every chain frame. librashader destroys the objects a frame() call made (VkImageView,
	// VkFramebuffer, descriptor sets) frames_in_flight calls later. It counts calls, not submits, so by then
	// the command buffer the call was recorded into has to be submitted and done.
	//
	// The present does not see to that. GSRenderer::VSync calls Merge() -- and therefore the chain -- before
	// it decides whether to present, and a skipped present (SkipDuplicateFrames, the FIFO present throttle,
	// frame skip) returns early from DoBeginPresent and submits nothing. The throttle can skip any number of
	// presents in a row, so no frames_in_flight is deep enough by itself: librashader would destroy views
	// still bound to the command buffer being recorded (VUID-vkDestroyImageView-imageView-01026), and the
	// Adreno driver crashes on that buffer at submit.
	//
	// The GL backend needs none of this: it executes immediately and has no recorded buffer to go stale.
	ExecuteCommandBuffer(false);
	return true;
#endif
}

bool GSDeviceVK::ShadeGeneratedFrame(VkCommandBuffer cmd, VkImage in, VkFormat in_format, u32 in_w, u32 in_h,
	VkImage out, VkFormat out_format, u32 out_w, u32 out_h)
{
#ifndef ARMSX2_HAS_LIBRASHADER
	return false;
#else
	// Only the chain the real frame just ran through: loading or switching a preset is
	// DoApplyShaderChain's job, on the GS's own frame.
	if (!m_shader_chain || m_shader_chain_failed || m_shader_chain_preset != GSConfig.ShaderChainPreset)
		return false;

	const libra_image_vk_t src = {in, in_format, in_w, in_h};
	const libra_image_vk_t dst = {out, out_format, out_w, out_h};
	const libra_viewport_t vp = {0.0f, 0.0f, out_w, out_h};
	libra_vk_filter_chain_t chain = static_cast<libra_vk_filter_chain_t>(m_shader_chain);
	if (libra_error_t err = libra_vk_filter_chain_frame(&chain, cmd, m_shader_frame_count, src, dst, &vp, nullptr, nullptr))
	{
		// Once: this runs for every generated frame, and the real frames keep their shading.
		static bool reported = false;
		if (!std::exchange(reported, true))
			ReportShaderChainError("generated frame", err);
		else
			libra_error_free(&err);
		return false;
	}
	m_shader_frame_count++;
	return true;
#endif
}

void GSDeviceVK::IASetVertexBuffer(const void* vertex, size_t stride, size_t count, size_t align_multiplier)
{
	const u32 size = static_cast<u32>(stride) * static_cast<u32>(count);
	// ReserveMemory sets aside size + alignment, and alignment is at least one vertex here, so the slot
	// just past the draw's last vertex is inside the ring. The line-expansion vertex shader reads it
	// (tfx.glsl, vid_other); keep that slack if this reservation changes.
	if (!m_vertex_stream_buffer.ReserveMemory(size, static_cast<u32>(stride) * align_multiplier))
	{
		// While presenting, the swap-chain pass isn't tracked by m_current_render_pass, so the ordinary
		// render-pass restart would leave the command buffer with an open present pass. From EmuCoreX.
		if (m_is_presenting)
			ExecuteCommandBufferAndRestartPresent(false, "Uploading bytes to vertex buffer");
		else
			ExecuteCommandBufferAndRestartRenderPass(false, "Uploading bytes to vertex buffer");
		if (!m_vertex_stream_buffer.ReserveMemory(size, static_cast<u32>(stride) * align_multiplier))
			pxFailRel("Failed to reserve space for vertices");
	}

	m_vertex.start = m_vertex_stream_buffer.GetCurrentOffset() / stride;
	m_vertex.count = count;

	// storent, not memcpy. On ARM64 this is __builtin_nontemporal_store lowering to STNP -- a
	// non-temporal PAIR store in 8-byte halves, twelve instructions per 64 bytes where an ordinary
	// copy uses two ldp/stp pairs -- which looked like the reason writing 800 KiB of vertices costs
	// a third of the MQ65's GS thread. It is not: swapping it for memcpy moved nothing on any title
	// on either device, base or cached (rung T1, 2026-09-03). The memory type was the whole story.
	GSVector4i::storent(m_vertex_stream_buffer.GetCurrentHostPointer(), vertex, count * stride);
	m_vertex_stream_buffer.CommitMemory(size);
}

void GSDeviceVK::UploadIndices(VKStreamBuffer& buffer, const void* index, size_t count)
{
	const u32 size = sizeof(u16) * static_cast<u32>(count);
	if (!buffer.ReserveMemory(size, sizeof(u16)))
	{
		if (m_is_presenting)
			ExecuteCommandBufferAndRestartPresent(false, "Uploading bytes to index buffer");
		else
			ExecuteCommandBufferAndRestartRenderPass(false, "Uploading bytes to index buffer");
		if (!buffer.ReserveMemory(size, sizeof(u16)))
			pxFailRel("Failed to reserve space for indices");
	}

	m_index.start = buffer.GetCurrentOffset() / sizeof(u16);
	m_index.count = count;

	std::memcpy(buffer.GetCurrentHostPointer(), index, size);
	buffer.CommitMemory(size);
}

/// The smallest and largest of `count` indices, at least one: what vkCmdSetIndexRangeMALISX2 is told about a draw.
static __fi void FindIndexRange(const u16* indices, size_t count, u16& out_min, u16& out_max)
{
	u16 lo = indices[0], hi = indices[0];
	for (size_t i = 1; i < count; i++)
	{
		lo = std::min(lo, indices[i]);
		hi = std::max(hi, indices[i]);
	}
	out_min = lo;
	out_max = hi;
}

void GSDeviceVK::IASetIndexBuffer(const void* index, size_t count)
{
	UploadIndices(m_index_stream_buffer, index, count);

	m_index_range_valid = false;
	if (m_cmd_set_index_range && count > 0)
	{
		FindIndexRange(static_cast<const u16*>(index), count, m_index_min, m_index_max);
		m_index_range_valid = true;
	}

	SetIndexBuffer(m_index_stream_buffer.GetBuffer());
}

void GSDeviceVK::VSSetIndexBuffer(const void* index, size_t count)
{
	UploadIndices(m_expand_index_stream_buffer, index, count);
	m_index_range_valid = false;
}

void GSDeviceVK::OMSetRenderTargets(
	GSTexture* rt, GSTexture* ds, const GSVector4i& scissor, FeedbackLoopFlag feedback_loop,
	const GSVector2i& viewport_size)
{
	GSTextureVK* vkRt = static_cast<GSTextureVK*>(rt);
	GSTextureVK* vkDs = static_cast<GSTextureVK*>(ds);

	if (m_current_render_target != vkRt || m_current_depth_target != vkDs ||
		m_current_framebuffer_feedback_loop != feedback_loop ||
		m_current_framebuffer == VK_NULL_HANDLE)
	{
		// framebuffer change or feedback loop enabled/disabled
		EndRenderPass();

		if (vkRt)
			vkRt->SetWriteFenceCounter(GetCurrentFenceCounter());
		if (vkDs)
			vkDs->SetWriteFenceCounter(GetCurrentFenceCounter());

		if (vkRt)
		{
			m_current_framebuffer =
				vkRt->GetLinkedFramebuffer(vkDs,
					(feedback_loop & FeedbackLoopFlag_ReadAndWriteRT) != 0,
					(feedback_loop & (FeedbackLoopFlag_ReadAndWriteDepth | FeedbackLoopFlag_ReadDepth)) != 0);
		}
		else if (vkDs)
		{
			pxAssert(!(feedback_loop & FeedbackLoopFlag_ReadAndWriteRT));
			m_current_framebuffer = vkDs->GetLinkedFramebuffer(
				nullptr, false, (feedback_loop & (FeedbackLoopFlag_ReadAndWriteDepth | FeedbackLoopFlag_ReadDepth)) != 0);
		}
		else
		{
			m_current_framebuffer = m_null_framebuffer;
		}
	}
	else if (InRenderPass())
	{
		// Framebuffer unchanged, but check for clears
		// Use an attachment clear to wipe it out without restarting the render pass
		//
		// Unless the open pass's render area is narrower than the attachment: a
		// vkCmdClearAttachments rect has to lie inside the render area, so a whole-attachment
		// clear issued into a narrower pass would stop at the pass's edge and leave the rest of
		// the target holding stale pixels. A colclip resolve pass and a stretch-rect pass can both
		// open narrower than their attachment today, so this is reachable now, not hypothetical.
		// End the pass instead and leave the Cleared state alone, which puts the clear on the next
		// pass's load op -- exactly what happens when this is reached outside a pass.

		// Whichever way a pending clear or discard of the target is settled below, the kept copy of
		// the target predates it.
		if (vkRt && vkRt->GetState() != GSTexture::State::Dirty)
			m_run_snapshot.stale = 0xFF;

		const bool clear_pending = (vkRt && vkRt->GetState() == GSTexture::State::Cleared) ||
								   (vkDs && vkDs->GetState() == GSTexture::State::Cleared);
		if (clear_pending &&
			!m_current_render_pass_area.rcontains(GSVector4i::loadh(vkRt ? vkRt->GetSize() : vkDs->GetSize())))
		{
			EndRenderPass();
		}
		else if (IsDeviceNVIDIA())
		{
			// Using vkCmdClearAttachments() within a render pass on NVIDIA seems to cause dependency issues
			// between draws that are testing depth which precede it. The result is flickering where Z tests
			// should be failing. Breaking/restarting the render pass isn't enough to work around the bug,
			// it needs an explicit pipeline barrier.
			if (vkRt && vkRt->GetState() != GSTexture::State::Dirty)
			{
				if (vkRt->GetState() == GSTexture::State::Cleared)
				{
					EndRenderPass();
					vkRt->TransitionSubresourcesToLayout(GetCurrentCommandBuffer(), 0, 1,
						vkRt->GetLayout(), vkRt->GetLayout());
				}
				else
				{
					// Invalidated -> Dirty.
					vkRt->SetState(GSTexture::State::Dirty);
				}
			}
			if (vkDs && vkDs->GetState() != GSTexture::State::Dirty)
			{
				if (vkDs->GetState() == GSTexture::State::Cleared)
				{
					EndRenderPass();
					vkDs->TransitionSubresourcesToLayout(GetCurrentCommandBuffer(), 0, 1,
						vkDs->GetLayout(), vkDs->GetLayout());
				}
				else
				{
					// Invalidated -> Dirty.
					vkDs->SetState(GSTexture::State::Dirty);
				}
			}
		}
		else
		{
			std::array<VkClearAttachment, 2> cas;
			u32 num_ca = 0;
			if (vkRt && vkRt->GetState() != GSTexture::State::Dirty)
			{
				if (vkRt->GetState() == GSTexture::State::Cleared)
				{
					VkClearAttachment& ca = cas[num_ca++];
					ca.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
					ca.colorAttachment = 0;
					GSVector4::store<false>(ca.clearValue.color.float32, vkRt->GetClearForFormat());
				}

				vkRt->SetState(GSTexture::State::Dirty);
			}
			if (vkDs && vkDs->GetState() != GSTexture::State::Dirty)
			{
				if (vkDs->GetState() == GSTexture::State::Cleared)
				{
					VkClearAttachment& ca = cas[num_ca++];
					ca.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
					ca.colorAttachment = 1;
					ca.clearValue.depthStencil = {vkDs->GetClearDepth()};
				}

				vkDs->SetState(GSTexture::State::Dirty);
			}

			if (num_ca > 0)
			{
				const GSVector2i size = vkRt ? vkRt->GetSize() : vkDs->GetSize();
				const VkClearRect cr = {{{0, 0}, {static_cast<u32>(size.x), static_cast<u32>(size.y)}}, 0u, 1u};
				if (m_emitter)
					m_emitter->RecordOpen();
				vkCmdClearAttachments(GetCurrentCommandBuffer(), num_ca, cas.data(), 1, &cr);
				// A clear inside the pass rewrites alpha the shared DATE stencil copy describes.
				m_date_copy.valid = false;
			}
		}
	}

	m_current_render_target = vkRt;
	m_current_depth_target = vkDs;
	m_current_framebuffer_feedback_loop = feedback_loop;

	if (!InRenderPass())
	{
		if (vkRt)
		{
			if (feedback_loop & FeedbackLoopFlag_ReadAndWriteRT)
			{
				// NVIDIA drivers appear to return random garbage when sampling the RT via a feedback loop, if the load op for
				// the render pass is CLEAR. Using vkCmdClearAttachments() doesn't work, so we have to clear the image instead.
				// Adreno/turnip has the same garbage-on-CLEAR feedback read.
				if (vkRt->GetState() == GSTexture::State::Cleared && (IsDeviceNVIDIA() || IsDeviceAdreno()))
					vkRt->CommitClear();
				// Adreno/turnip: a feedback-read RT with a DONT_CARE load op (Invalidated state) reads undefined
				// tile memory. Mark it Dirty so the load op becomes LOAD and the read sees real content.
				else if (vkRt->GetState() == GSTexture::State::Invalidated && IsDeviceAdreno())
					vkRt->SetState(GSTexture::State::Dirty);

				if (vkRt->GetLayout() != GSTextureVK::Layout::FeedbackLoop)
				{
					// need to update descriptors to reflect the new layout
					m_dirty_flags |= (DIRTY_FLAG_TFX_TEXTURE_0 << TFX_TEXTURE_RT);
					if (m_tfx_textures[TFX_TEXTURE_TEXTURE] == vkRt)
						m_dirty_flags |= DIRTY_FLAG_TFX_TEXTURE_0 << TFX_TEXTURE_TEXTURE;
					vkRt->TransitionToLayout(GSTextureVK::Layout::FeedbackLoop);
				}
			}
			else
			{
				vkRt->TransitionToLayout(GSTextureVK::Layout::ColorAttachment);
			}
		}
		if (vkDs)
		{
			// need to update descriptors to reflect the new layout
			if (feedback_loop & FeedbackLoopFlag_ReadAndWriteDepth)
			{
				// NVIDIA drivers appear to return random garbage when sampling the RT via a feedback loop, if the load op for
				// the render pass is CLEAR. Using vkCmdClearAttachments() doesn't work, so we have to clear the image instead.
				// Note: DS feedback loop was added later - we will assume that the same issue is relevant.
				// Adreno/turnip has the same garbage-on-CLEAR feedback read.
				if (vkDs->GetState() == GSTexture::State::Cleared && (IsDeviceNVIDIA() || IsDeviceAdreno()))
					vkDs->CommitClear();

				if (vkDs->GetLayout() != GSTextureVK::Layout::FeedbackLoop)
				{
					m_dirty_flags |= (DIRTY_FLAG_TFX_TEXTURE_0 << TFX_TEXTURE_DEPTH);
					if (m_tfx_textures[TFX_TEXTURE_TEXTURE] == vkDs)
						m_dirty_flags |= DIRTY_FLAG_TFX_TEXTURE_0 << TFX_TEXTURE_TEXTURE;
					vkDs->TransitionToLayout(GSTextureVK::Layout::FeedbackLoop);
				}
			}
			else if (feedback_loop & FeedbackLoopFlag_ReadDepth)
			{
				const GSTextureVK::Layout layout = m_features.depth_feedback ?
					GSTextureVK::Layout::FeedbackLoop : GSTextureVK::Layout::General;
				if (vkDs->GetLayout() != layout)
				{
					m_dirty_flags |= (DIRTY_FLAG_TFX_TEXTURE_0 << TFX_TEXTURE_TEXTURE);
					if (m_tfx_textures[TFX_TEXTURE_TEXTURE] == vkDs)
						m_dirty_flags |= DIRTY_FLAG_TFX_TEXTURE_0 << TFX_TEXTURE_TEXTURE;
					vkDs->TransitionToLayout(layout);
				}
			}
			else
			{
				vkDs->TransitionToLayout(GSTextureVK::Layout::DepthStencilAttachment);
			}
		}
	}

	// This is used to set/initialize the framebuffer for tfx rendering.
	const GSVector2i size = (vkRt ? vkRt->GetSize() : (vkDs ? vkDs->GetSize() : viewport_size));
	const VkViewport vp{0.0f, 0.0f, static_cast<float>(size.x), static_cast<float>(size.y), 0.0f, 1.0f};

	SetViewport(vp);
	SetScissor(scissor);
}

VkSampler GSDeviceVK::GetSampler(GSHWDrawConfig::SamplerSelector ss)
{
	const auto it = m_samplers.find(ss.key);
	if (it != m_samplers.end())
		return it->second;

	// See https://www.khronos.org/registry/vulkan/specs/1.2-extensions/man/html/VkSamplerCreateInfo.html#_description
	// for the reasoning behind 0.25f here.
	const VkSamplerCreateInfo ci = {
		VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, nullptr, 0,
		ss.IsMagFilterLinear() ? VK_FILTER_LINEAR : VK_FILTER_NEAREST, // min
		ss.IsMinFilterLinear() ? VK_FILTER_LINEAR : VK_FILTER_NEAREST, // mag
		ss.IsMipFilterLinear() ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST, // mip
		static_cast<VkSamplerAddressMode>(
			ss.tau ? VK_SAMPLER_ADDRESS_MODE_REPEAT : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE), // u
		static_cast<VkSamplerAddressMode>(
			ss.tav ? VK_SAMPLER_ADDRESS_MODE_REPEAT : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE), // v
		VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, // w
		0.0f, // lod bias
		VK_FALSE, // anisotropy enable
		1.0f, // anisotropy
		VK_FALSE, // compare enable
		VK_COMPARE_OP_ALWAYS, // compare op
		0.0f, // min lod
		(ss.lodclamp || !ss.UseMipmapFiltering()) ? 0.25f : VK_LOD_CLAMP_NONE, // max lod
		VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK, // border
		VK_FALSE // unnormalized coordinates
	};
	VkSampler sampler = VK_NULL_HANDLE;
	VkResult res = vkCreateSampler(m_device, &ci, nullptr, &sampler);
	if (res != VK_SUCCESS)
		LOG_VULKAN_ERROR(res, "vkCreateSampler() failed: ");

	m_samplers.emplace(ss.key, sampler);
	return sampler;
}

static void AddMacro(std::stringstream& ss, const char* name, int value)
{
	ss << "#define " << name << " " << value << "\n";
}

static void AddShaderHeader(std::stringstream& ss, bool nonuniform = false)
{
	const GSDeviceVK* dev = GSDeviceVK::GetInstance();
	const GSDevice::FeatureSupport features = dev->Features();

	ss << "#version 460 core\n";
	ss << "#extension GL_EXT_samplerless_texture_functions : require\n";
	if (nonuniform)
		ss << "#extension GL_EXT_nonuniform_qualifier : require\n";

	// Mali driver-bug shader gate (currently the EQUAL_WZ_CORRUPTS_DEPTH z-nudge in
	// tfx.glsl). 1 only on Mali; the guarded code compiles out on every other GPU.
	ss << "#define GPU_PROFILE_MALI " << (dev->IsDeviceMali() ? 1 : 0) << "\n";

	if (!features.texture_barrier)
		ss << "#define DISABLE_TEXTURE_BARRIER 1\n";
	if (features.texture_barrier && dev->UseFeedbackLoopLayout())
		ss << "#define HAS_FEEDBACK_LOOP_LAYOUT 1\n";
	if (features.rov)
	{
		ss << "#extension GL_ARB_fragment_shader_interlock : require\n";
		ss << "#extension GL_ARB_shader_image_load_store : require\n";
	}

	// Shader-compiler workarounds from the driver-bug database (ported from EmuCoreX/sashkinbro
	// with his approval). Both default to 0, so the generated SPIR-V is unchanged on any driver
	// the database has no rule for. Emitted after the #extension directives above because GLSL
	// wants those before any real code, and the wrapper bodies below are real code.
	AddMacro(ss, "DRIVER_SCALARIZE_VECTOR_BITWISE_AND",
		dev->UsesMobileDriverWorkaround(DriverWorkaround::ScalarizeVectorBitwiseAnd) ? 1 : 0);
	AddMacro(ss, "DRIVER_REWRITE_UNIFORM_INDEXING",
		dev->UsesMobileDriverWorkaround(DriverWorkaround::RewriteUniformIndexing) ? 1 : 0);
	AddMacro(ss, "DRIVER_NO_IMAGE_QUERY",
		dev->UsesMobileDriverWorkaround(DriverWorkaround::PassTextureSizeInUniform) ? 1 : 0);
	// When no workaround is active these MUST expand to the bare operator, not to a function that
	// happens to return it. Overloads cost an OpFunctionCall in the SPIR-V at every call site --
	// including inside the texture loop in tfx.glsl and the region-clamp path -- and Qualcomm's
	// SPIR-V compiler segfaults building a TFX pipeline from that shape (LEGO Batman, Adreno 740,
	// driver 512.676.53: SIGSEGV inside CreateQGLCProgram, chained to SIGABRT on the GS thread).
	// OpenGL is unaffected because it hands GLSL straight to the driver and never goes through
	// SPIR-V, which is why the same build renders that game fine on the GL renderer.
	//
	// This also makes good on what the wrappers were introduced promising -- that a driver the
	// database has no rule for gets unchanged SPIR-V. It did not hold: the function wrapper was
	// emitted unconditionally, so EVERY driver got new shader structure to please the two that
	// needed it.
	ss << R"(
#if DRIVER_SCALARIZE_VECTOR_BITWISE_AND
uvec2 gpu_bitwise_and(uvec2 a, uvec2 b)
{
	return uvec2(a.x & b.x, a.y & b.y);
}

uvec3 gpu_bitwise_and(uvec3 a, uvec3 b)
{
	return uvec3(a.x & b.x, a.y & b.y, a.z & b.z);
}

uvec4 gpu_bitwise_and(uvec4 a, uvec4 b)
{
	return uvec4(a.x & b.x, a.y & b.y, a.z & b.z, a.w & b.w);
}

ivec3 gpu_bitwise_and(ivec3 a, ivec3 b)
{
	return ivec3(a.x & b.x, a.y & b.y, a.z & b.z);
}
#else
#define gpu_bitwise_and(a, b) ((a) & (b))
#endif

#if DRIVER_REWRITE_UNIFORM_INDEXING
float gpu_matrix_element(mat4 value, int column, int row)
{
	vec4 selected_column;
	if (column == 0)
		selected_column = value[0];
	else if (column == 1)
		selected_column = value[1];
	else if (column == 2)
		selected_column = value[2];
	else
		selected_column = value[3];

	if (row == 0)
		return selected_column[0];
	if (row == 1)
		return selected_column[1];
	if (row == 2)
		return selected_column[2];
	return selected_column[3];
}
#else
#define gpu_matrix_element(value, column, row) ((value)[(column)][(row)])
#endif
)";
}

static void AddShaderStageMacro(std::stringstream& ss, bool vs, bool gs, bool fs)
{
	if (vs)
		ss << "#define VERTEX_SHADER 1\n";
	else if (gs)
		ss << "#define GEOMETRY_SHADER 1\n";
	else if (fs)
		ss << "#define FRAGMENT_SHADER 1\n";
}

std::string GSDeviceVK::RunsShaderSource(bool vertex, const std::string& defines, const std::string& source) const
{
	std::stringstream ss;
	AddShaderHeader(ss, true);
	AddShaderStageMacro(ss, vertex, false, !vertex);
	ss << defines;
	ss << source;
	return ss.str();
}

static void AddUtilityVertexAttributes(Vulkan::GraphicsPipelineBuilder& gpb)
{
	gpb.AddVertexBuffer(0, sizeof(GSVertexPT1));
	gpb.AddVertexAttribute(0, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 0);
	gpb.AddVertexAttribute(1, 0, VK_FORMAT_R32G32_SFLOAT, 16);
	gpb.SetPrimitiveTopology(VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP);
}

static void SetPipelineProvokingVertex(const GSDevice::FeatureSupport& features, Vulkan::GraphicsPipelineBuilder& gpb)
{
	// We enable provoking vertex here anyway, in case it doesn't support multiple modes in the same pass.
	// Normally we wouldn't enable it on the present/swap chain, but apparently the rule is it applies to the last
	// pipeline bound before the render pass begun, and in this case, we can't bind null.
	if (features.provoking_vertex_last)
		gpb.SetProvokingVertex(VK_PROVOKING_VERTEX_MODE_LAST_VERTEX_EXT);
}

VkShaderModule GSDeviceVK::GetUtilityVertexShader(const std::string& source, const char* replace_main = nullptr)
{
	std::stringstream ss;
	AddShaderHeader(ss);
	AddShaderStageMacro(ss, true, false, false);
	if (replace_main)
		ss << "#define " << replace_main << " main\n";
	ss << source;

	return g_vulkan_shader_cache->GetVertexShader(ss.str());
}

VkShaderModule GSDeviceVK::GetUtilityFragmentShader(const std::string& source, const char* replace_main = nullptr)
{
	std::stringstream ss;
	AddShaderHeader(ss);
	AddShaderStageMacro(ss, false, false, true);
	if (replace_main)
		ss << "#define " << replace_main << " main\n";
	ss << source;

	return g_vulkan_shader_cache->GetFragmentShader(ss.str());
}

bool GSDeviceVK::CreateNullTexture()
{
	m_null_texture = GSTextureVK::Create(GSTexture::ShaderWriteTarget, GSTexture::Format::Color, 1, 1, 1);
	if (!m_null_texture)
		return false;

	const VkCommandBuffer cmdbuf = GetCurrentCommandBuffer();
	const VkImageSubresourceRange srr{VK_IMAGE_ASPECT_COLOR_BIT, 0u, 1u, 0u, 1u};
	const VkClearColorValue ccv{};
	m_null_texture->TransitionToLayout(cmdbuf, GSTextureVK::Layout::ClearDst);
	vkCmdClearColorImage(cmdbuf, m_null_texture->GetImage(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &ccv, 1, &srr);
	m_null_texture->TransitionToLayout(cmdbuf, GSTextureVK::Layout::General);
	Vulkan::SetObjectName(m_device, m_null_texture->GetImage(), "Null texture");
	Vulkan::SetObjectName(m_device, m_null_texture->GetView(), "Null texture view");

	return true;
}

void GSDeviceVK::FlushStreamRingWrites()
{
	// Every ring that exists, not just the ones this submission is known to have touched: a ring
	// that was not written has nothing pending and costs a compare. The registry holds every ring
	// from its creation to its destruction, the run program's included, which a hand-written list
	// of the device's six left out.
	VKStreamBuffer::FlushAllPendingWrites();
}

bool GSDeviceVK::CreateBuffers()
{
	// With vertex expansion the whole ring is bound as one storage buffer, so it cannot outgrow
	// the device's storage-buffer range.
	u32 vertex_size = VERTEX_BUFFER_SIZE;
	u32 vertex_max_size = VERTEX_BUFFER_MAX_SIZE;
	if (g_gs_measurement_overrides.vertex_ring_start_kib != 0)
		vertex_size = std::clamp<u32>(g_gs_measurement_overrides.vertex_ring_start_kib,
						  VERTEX_BUFFER_MIN_START_SIZE / 1024, VERTEX_BUFFER_MAX_SIZE / 1024) * 1024;
	if (g_gs_measurement_overrides.vertex_ring_no_growth)
		vertex_max_size = vertex_size;
	if (m_features.vs_expand)
	{
		vertex_max_size = static_cast<u32>(std::min<u64>(vertex_max_size, m_device_properties.limits.maxStorageBufferRange));
		vertex_max_size = std::max<u32>(vertex_max_size, vertex_size);
	}
	if (g_gs_measurement_overrides.vertex_ring_start_kib != 0 || g_gs_measurement_overrides.vertex_ring_no_growth)
		Console.WriteLn("VK: measurement overrides: vertex ring %u KiB, growth to %u KiB", vertex_size / 1024, vertex_max_size / 1024);

	if (!m_vertex_stream_buffer.Create(
			VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | (m_features.vs_expand ? VK_BUFFER_USAGE_STORAGE_BUFFER_BIT : 0),
			vertex_size, "vertex", vertex_max_size))
	{
		Host::ReportErrorAsync("GS", "Failed to allocate vertex buffer");
		return false;
	}

	if (!m_index_stream_buffer.Create(VK_BUFFER_USAGE_INDEX_BUFFER_BIT, INDEX_BUFFER_SIZE, "index"))
	{
		Host::ReportErrorAsync("GS", "Failed to allocate index buffer");
		return false;
	}

	if (!m_expand_index_stream_buffer.Create(
			VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, m_features.aa1 ? INDEX_BUFFER_SIZE : 4, "expand-index"))
	{
		Host::ReportErrorAsync("GS", "Failed to allocate expansion index buffer (VS resource)");
		return false;
	}

	if (!m_vertex_uniform_stream_buffer.Create(
			VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, VERTEX_UNIFORM_BUFFER_SIZE, "vs-uniform"))
	{
		Host::ReportErrorAsync("GS", "Failed to allocate vertex uniform buffer");
		return false;
	}

	if (!m_fragment_uniform_stream_buffer.Create(
			VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, FRAGMENT_UNIFORM_BUFFER_SIZE, "fs-uniform"))
	{
		Host::ReportErrorAsync("GS", "Failed to allocate fragment uniform buffer");
		return false;
	}

	const u32 texture_max_size =
		g_gs_measurement_overrides.texture_ring_no_growth ? TEXTURE_BUFFER_SIZE : TEXTURE_BUFFER_MAX_SIZE;
	if (!m_texture_stream_buffer.Create(VK_BUFFER_USAGE_TRANSFER_SRC_BIT, TEXTURE_BUFFER_SIZE, "texture", texture_max_size))
	{
		Host::ReportErrorAsync("GS", "Failed to allocate texture upload buffer");
		return false;
	}

	if (!AllocatePreinitializedGPUBuffer(EXPAND_BUFFER_SIZE, &m_expand_index_buffer, &m_expand_index_buffer_allocation,
			VK_BUFFER_USAGE_INDEX_BUFFER_BIT, &GSDevice::GenerateExpansionIndexBuffer))
	{
		Host::ReportErrorAsync("GS", "Failed to allocate expansion index buffer");
		return false;
	}

	SetIndexBuffer(m_index_stream_buffer.GetBuffer());
	return true;
}

bool GSDeviceVK::CreatePipelineLayouts()
{
	VkDevice dev = m_device;
	Vulkan::DescriptorSetLayoutBuilder dslb;
	Vulkan::PipelineLayoutBuilder plb;

	//////////////////////////////////////////////////////////////////////////
	// Convert Pipeline Layout
	//////////////////////////////////////////////////////////////////////////

	if (m_use_push_descriptors)
		dslb.SetPushFlag();
	dslb.AddBinding(0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, NUM_UTILITY_SAMPLERS, VK_SHADER_STAGE_FRAGMENT_BIT);
	if ((m_utility_ds_layout = dslb.Create(dev)) == VK_NULL_HANDLE)
		return false;
	Vulkan::SetObjectName(dev, m_utility_ds_layout, "Convert descriptor layout");

	plb.AddPushConstants(VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, CONVERT_PUSH_CONSTANTS_SIZE);
	plb.AddDescriptorSet(m_utility_ds_layout);
	if ((m_utility_pipeline_layout = plb.Create(dev)) == VK_NULL_HANDLE)
		return false;
	Vulkan::SetObjectName(dev, m_utility_pipeline_layout, "Convert pipeline layout");

	// Stencil counter resolve: the copy of the target and the stencil aspect.
	if (m_use_push_descriptors)
		dslb.SetPushFlag();
	dslb.AddBinding(0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT);
	dslb.AddBinding(1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT);
	if ((m_stencil_counter_ds_layout = dslb.Create(dev)) == VK_NULL_HANDLE)
		return false;
	Vulkan::SetObjectName(dev, m_stencil_counter_ds_layout, "Stencil counter descriptor layout");
	plb.AddPushConstants(VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(u32) * 4);
	plb.AddDescriptorSet(m_stencil_counter_ds_layout);
	if ((m_stencil_counter_pipeline_layout = plb.Create(dev)) == VK_NULL_HANDLE)
		return false;
	Vulkan::SetObjectName(dev, m_stencil_counter_pipeline_layout, "Stencil counter pipeline layout");

	//////////////////////////////////////////////////////////////////////////
	// Draw/TFX Pipeline Layout
	//////////////////////////////////////////////////////////////////////////
	dslb.AddBinding(
		0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_GEOMETRY_BIT);
	dslb.AddBinding(1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1, VK_SHADER_STAGE_FRAGMENT_BIT);
	if (m_features.vs_expand)
	{
		dslb.AddBinding(2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT);
		plb.AddPushConstants(VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(GSHWDrawConfig::VSPushConstants));
	}
	if (m_features.aa1)
		dslb.AddBinding(3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT);
	if ((m_tfx_ubo_ds_layout = dslb.Create(dev)) == VK_NULL_HANDLE)
		return false;
	Vulkan::SetObjectName(dev, m_tfx_ubo_ds_layout, "TFX UBO descriptor layout");

	if (m_use_push_descriptors)
		dslb.SetPushFlag();
	dslb.AddBinding(TFX_TEXTURE_TEXTURE, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT);
	dslb.AddBinding(TFX_TEXTURE_PALETTE, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT);
	// The subpass feedback path reads Cd/Zd with subpassLoad, from input-attachment descriptors. Adreno
	// mishandles those here and produces alternating stale destination colour (flicker) in
	// accurate-blending draws, so it gets a sampled-image descriptor; its subpassLoad still reads the
	// render-pass input attachment (sashkinbro/EmuCoreX 30b09c8). The writes in ApplyTFXState use the
	// same condition.
	const VkDescriptorType feedback_descriptor_type =
		UseInputAttachmentDescriptors() ? VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT : VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
	dslb.AddBinding(TFX_TEXTURE_RT, feedback_descriptor_type, 1, VK_SHADER_STAGE_FRAGMENT_BIT);
	dslb.AddBinding(TFX_TEXTURE_PRIMID, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT);
	dslb.AddBinding(TFX_TEXTURE_DEPTH, feedback_descriptor_type, 1, VK_SHADER_STAGE_FRAGMENT_BIT);
	dslb.AddBinding(TFX_TEXTURE_RT_ROV, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT);
	dslb.AddBinding(TFX_TEXTURE_DEPTH_ROV, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT);
	if ((m_tfx_texture_ds_layout = dslb.Create(dev)) == VK_NULL_HANDLE)
		return false;
	Vulkan::SetObjectName(dev, m_tfx_texture_ds_layout, "TFX texture descriptor layout");

	plb.AddDescriptorSet(m_tfx_ubo_ds_layout);
	plb.AddDescriptorSet(m_tfx_texture_ds_layout);
	if ((m_tfx_pipeline_layout = plb.Create(dev)) == VK_NULL_HANDLE)
		return false;
	Vulkan::SetObjectName(dev, m_tfx_pipeline_layout, "TFX pipeline layout");
	return true;
}

bool GSDeviceVK::CreateRenderPasses()
{
#define GET(dest, rt, depth, fbl, dsp, opa, opb, opc) \
	do \
	{ \
		dest = GetRenderPass( \
			(rt), (depth), ((rt) != VK_FORMAT_UNDEFINED) ? (opa) : VK_ATTACHMENT_LOAD_OP_DONT_CARE, /* color load */ \
			((rt) != VK_FORMAT_UNDEFINED) ? VK_ATTACHMENT_STORE_OP_STORE : \
											VK_ATTACHMENT_STORE_OP_DONT_CARE, /* color store */ \
			((depth) != VK_FORMAT_UNDEFINED) ? (opb) : VK_ATTACHMENT_LOAD_OP_DONT_CARE, /* depth load */ \
			((depth) != VK_FORMAT_UNDEFINED) ? VK_ATTACHMENT_STORE_OP_STORE : \
											   VK_ATTACHMENT_STORE_OP_DONT_CARE, /* depth store */ \
			((depth) != VK_FORMAT_UNDEFINED) ? (opc) : VK_ATTACHMENT_LOAD_OP_DONT_CARE, /* stencil load */ \
			VK_ATTACHMENT_STORE_OP_DONT_CARE, /* stencil store */ \
			(fbl), /* feedback loop */ \
			(dsp) /* depth sampling */ \
		); \
		if (dest == VK_NULL_HANDLE) \
			return false; \
	} while (0)

	const VkFormat rt_format = LookupNativeFormat(GSTexture::Format::Color);
	const VkFormat colclip_rt_format = LookupNativeFormat(GSTexture::Format::ColorClip);
	const VkFormat depth_format = LookupNativeFormat(GSTexture::Format::DepthStencil);
	const VkFormat s8_format = m_features.stencil_on_request ? VK_FORMAT_D32_SFLOAT_S8_UINT : depth_format;

	for (u32 rt = 0; rt < 2; rt++)
	{
		for (u32 ds = 0; ds < 3; ds++)
		{
			for (u32 colclip = 0; colclip < 2; colclip++)
			{
				for (u32 stencil = 0; stencil < 2; stencil++)
				{
					for (u32 fbl = 0; fbl < 2; fbl++)
					{
						for (u32 dsp = 0; dsp < 2; dsp++)
						{
							for (u32 opa = VK_ATTACHMENT_LOAD_OP_LOAD; opa <= VK_ATTACHMENT_LOAD_OP_DONT_CARE; opa++)
							{
								for (u32 opb = VK_ATTACHMENT_LOAD_OP_LOAD; opb <= VK_ATTACHMENT_LOAD_OP_DONT_CARE; opb++)
								{
									const VkFormat rp_rt_format =
										(rt != 0) ? ((colclip != 0) ? colclip_rt_format : rt_format) : VK_FORMAT_UNDEFINED;
									const VkFormat rp_depth_format =
										(ds == 0) ? VK_FORMAT_UNDEFINED : (ds == 2) ? s8_format : depth_format;
									const VkAttachmentLoadOp opc = (!stencil || !m_features.stencil_buffer) ?
									                                   VK_ATTACHMENT_LOAD_OP_DONT_CARE :
									                                   VK_ATTACHMENT_LOAD_OP_LOAD;
									GET(m_tfx_render_pass[rt][ds][colclip][stencil][fbl][dsp][opa][opb], rp_rt_format,
										rp_depth_format, (fbl != 0), (dsp != 0), static_cast<VkAttachmentLoadOp>(opa),
										static_cast<VkAttachmentLoadOp>(opb), static_cast<VkAttachmentLoadOp>(opc));
								}
							}
						}
					}
				}
			}
		}
	}

	GET(m_utility_color_render_pass_load, rt_format, VK_FORMAT_UNDEFINED, false, false, VK_ATTACHMENT_LOAD_OP_LOAD,
		VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_LOAD_OP_DONT_CARE);
	GET(m_utility_color_render_pass_clear, rt_format, VK_FORMAT_UNDEFINED, false, false, VK_ATTACHMENT_LOAD_OP_CLEAR,
		VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_LOAD_OP_DONT_CARE);
	GET(m_utility_color_render_pass_discard, rt_format, VK_FORMAT_UNDEFINED, false, false,
		VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_LOAD_OP_DONT_CARE);
	GET(m_utility_depth_render_pass_load, VK_FORMAT_UNDEFINED, depth_format, false, false,
		VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_LOAD_OP_LOAD, VK_ATTACHMENT_LOAD_OP_DONT_CARE);
	GET(m_utility_depth_render_pass_clear, VK_FORMAT_UNDEFINED, depth_format, false, false,
		VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_LOAD_OP_DONT_CARE);
	GET(m_utility_depth_render_pass_discard, VK_FORMAT_UNDEFINED, depth_format, false, false,
		VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_LOAD_OP_DONT_CARE);
	GET(m_utility_depth_s8_render_pass_load, VK_FORMAT_UNDEFINED, s8_format, false, false,
		VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_LOAD_OP_LOAD, VK_ATTACHMENT_LOAD_OP_DONT_CARE);
	GET(m_utility_depth_s8_render_pass_clear, VK_FORMAT_UNDEFINED, s8_format, false, false,
		VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_LOAD_OP_DONT_CARE);
	GET(m_utility_depth_s8_render_pass_discard, VK_FORMAT_UNDEFINED, s8_format, false, false,
		VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_LOAD_OP_DONT_CARE);

	// Stencil DATE only runs on depth that has stencil.
	m_date_setup_render_pass = GetRenderPass(VK_FORMAT_UNDEFINED, s8_format, VK_ATTACHMENT_LOAD_OP_LOAD,
		VK_ATTACHMENT_STORE_OP_STORE, VK_ATTACHMENT_LOAD_OP_LOAD, VK_ATTACHMENT_STORE_OP_STORE,
		m_features.stencil_buffer ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_DONT_CARE,
		m_features.stencil_buffer ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE);
	if (m_date_setup_render_pass == VK_NULL_HANDLE)
		return false;

#undef GET

	return true;
}

bool GSDeviceVK::CompileConvertPipelines()
{
	const std::optional<std::string> source = ReadShaderSource("shaders/vulkan/convert.glsl");
	if (!source)
	{
		Host::ReportErrorAsync("GS", "Failed to read shaders/vulkan/convert.glsl.");
		return false;
	}

	VkShaderModule vs = GetUtilityVertexShader(*source);
	if (vs == VK_NULL_HANDLE)
		return false;
	ScopedGuard vs_guard([this, &vs]() { vkDestroyShaderModule(m_device, vs, nullptr); });

	Vulkan::GraphicsPipelineBuilder gpb;
	SetPipelineProvokingVertex(m_features, gpb);
	AddUtilityVertexAttributes(gpb);
	gpb.SetPipelineLayout(m_utility_pipeline_layout);
	AddCachedDynamicState(gpb);
	gpb.SetNoCullRasterizationState();
	gpb.SetNoBlendingState();
	gpb.SetVertexShader(vs);

	m_convert.resize(ShaderConvertSelector::NUM_TOTAL_SHADERS);
	m_convert_s8.resize(ShaderConvertSelector::NUM_TOTAL_SHADERS);
	for (u32 i = 0; i < ShaderConvertSelector::NUM_TOTAL_SHADERS; i++)
	{
		const ShaderConvertSelector shader = ShaderConvertSelector::Get(i);

		VkRenderPass rp;
		if (shader.DATMConvertShader())
		{
			rp = m_date_setup_render_pass;
		}
		else if (shader.DepthOutput())
		{
			rp = GetRenderPass(
				LookupNativeFormat(GSTexture::Format::Invalid),
				LookupNativeFormat(GSTexture::Format::DepthStencil),
				VK_ATTACHMENT_LOAD_OP_DONT_CARE);
		}
		else
		{
			rp = GetRenderPass(
				LookupNativeFormat(shader.OutputFormat()),
				LookupNativeFormat(GSTexture::Format::Invalid),
				VK_ATTACHMENT_LOAD_OP_DONT_CARE);
		}

		if (!rp)
			return false;

		gpb.SetRenderPass(rp, 0);

		if (shader.DATMConvertShader())
		{
			const VkStencilOpState sos = {
				VK_STENCIL_OP_KEEP, VK_STENCIL_OP_REPLACE, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_ALWAYS, 1u, 1u, 1u};
			gpb.SetDepthState(false, false, VK_COMPARE_OP_ALWAYS);
			gpb.SetStencilState(true, sos, sos);
		}
		else
		{
			gpb.SetDepthState(shader.DepthOutput(), shader.DepthOutput(), VK_COMPARE_OP_ALWAYS);
			gpb.SetNoStencilState();
		}

		gpb.SetColorWriteMask(0, shader.Mask());

		std::string macro;
		macro += fmt::format("#define PRIMID_MAX {}\n", GSShader::PRIMID_MAX);
		macro += fmt::format("#define PRIMID_MIN {}\n", GSShader::PRIMID_MIN);
		macro += fmt::format("#define HAS_BILN {}\n", static_cast<int>(shader.Biln()));
		macro += fmt::format("#define HAS_STENCIL_OUTPUT {}\n", static_cast<int>(shader.StencilOutput()));
		macro += fmt::format("#define HAS_INTEGER_OUTPUT {}\n", static_cast<int>(shader.IntegerOutputBpp() != 0));
		macro += fmt::format("#define HAS_DEPTH_OUTPUT {}\n", static_cast<int>(shader.DepthOutput()));
		macro += fmt::format("#define HAS_FLOAT32_INPUT {}\n", static_cast<int>(shader.Float32Input()));
		macro += fmt::format("#define HAS_FLOAT32_OUTPUT {}\n", static_cast<int>(shader.Float32Output()));

		std::string shader_with_header = macro + *source;

		VkShaderModule ps = GetUtilityFragmentShader(shader_with_header, shader.EntryPoint());
		if (ps == VK_NULL_HANDLE)
			return false;

		ScopedGuard ps_guard([this, &ps]() { vkDestroyShaderModule(m_device, ps, nullptr); });
		gpb.SetFragmentShader(ps);

		VkPipeline pipe = gpb.Create(m_device, g_vulkan_shader_cache->GetPipelineCache(true), false);
					
		if (!pipe)
			return false;

		m_convert[i] = pipe;

		Vulkan::SetObjectName(m_device, pipe, "Convert pipeline (%s, mask=%x, depth=%d, biln=%d)",
			shader.Name(), shader.Mask(), static_cast<int>(shader.DepthOutput()),
			static_cast<int>(shader.Biln()));

		if (m_features.stencil_on_request && shader.DepthOutput() && !shader.DATMConvertShader())
		{
			gpb.SetRenderPass(m_utility_depth_s8_render_pass_load, 0);
			m_convert_s8[i] = gpb.Create(m_device, g_vulkan_shader_cache->GetPipelineCache(true), false);
			if (!m_convert_s8[i])
				return false;
		}

		if (shader.Shader() == ShaderConvert::COLCLIP_INIT || shader.Shader() == ShaderConvert::COLCLIP_RESOLVE)
		{
			const bool is_setup = shader.Shader() == ShaderConvert::COLCLIP_INIT;
			VkPipeline(&arr)[3][2] = *(is_setup ? &m_colclip_setup_pipelines : &m_colclip_finish_pipelines);
			for (u32 ds = 0; ds < (m_features.stencil_on_request ? 3u : 2u); ds++)
			{
				for (u32 fbl = 0; fbl < 2; fbl++)
				{
					pxAssert(!arr[ds][fbl]);

					gpb.SetRenderPass(GetTFXRenderPass(true, ds, is_setup, false, fbl != 0, false,
						VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_LOAD_OP_DONT_CARE),
						0);
					// The feedback-loop (fbl) render pass carries the RASTERIZATION_ORDER_ATTACHMENT subpass flag
					// when framebuffer fetch is available; the pipeline bound in it must declare the matching
					// color-blend rasterization-order flag or the coherent self-read is undefined. Set (overwrite,
					// not OR, so fbl=0 stays unflagged). Without the extension (PowerVR's ordered
					// input-attachment read) neither the subpass nor the pipeline may carry it.
					gpb.SetBlendFlags((fbl != 0 && m_features.framebuffer_fetch &&
										  m_optional_extensions.vk_ext_rasterization_order_attachment_access)
							? VK_PIPELINE_COLOR_BLEND_STATE_CREATE_RASTERIZATION_ORDER_ATTACHMENT_ACCESS_BIT_EXT
							: 0);
					arr[ds][fbl] = gpb.Create(m_device, g_vulkan_shader_cache->GetPipelineCache(true), false);
					if (!arr[ds][fbl])
						return false;

					Vulkan::SetObjectName(m_device, arr[ds][fbl], "ColorClip %s/copy pipeline (ds=%u, fbl=%u)",
						is_setup ? "setup" : "finish", i, ds, fbl);
				}
			}
			// gpb is reused for subsequent convert shaders; clear the rasterization-order flag we set above so it
			// does not leak onto non-feedback convert pipelines (invalid on a non-RASTER_ORDER render pass).
			gpb.SetBlendFlags(0);
		}
	}

	// date image setup
	for (u32 ds = 0; ds < 2; ds++)
	{
		for (u32 clear = 0; clear < 2; clear++)
		{
			m_primid_image_setup_render_passes[ds][clear] = GetRenderPass(LookupNativeFormat(GSTexture::Format::PrimID),
				ds ? LookupNativeFormat(GSTexture::Format::DepthStencil) : VK_FORMAT_UNDEFINED,
				VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_STORE,
				ds ? (clear ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD) :
					 VK_ATTACHMENT_LOAD_OP_DONT_CARE,
				ds ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE);
		}
	}

	for (u32 datm = 0; datm < 4; datm++)
	{
		std::string macro;
		macro += fmt::format("#define PRIMID_MAX {}\n", GSShader::PRIMID_MAX);
		macro += fmt::format("#define PRIMID_MIN {}\n", GSShader::PRIMID_MIN);

		const std::string source_with_header = macro + *source;

		const std::string entry_point(StringUtil::StdStringFromFormat("ps_primid_image_init_%d", datm));
		VkShaderModule ps = GetUtilityFragmentShader(source_with_header, entry_point.c_str());
		if (ps == VK_NULL_HANDLE)
			return false;

		ScopedGuard ps_guard([this, &ps]() { vkDestroyShaderModule(m_device, ps, nullptr); });
		gpb.SetPipelineLayout(m_utility_pipeline_layout);
		gpb.SetFragmentShader(ps);
		gpb.SetNoDepthTestState();
		gpb.SetNoStencilState();
		gpb.ClearBlendAttachments();
		gpb.SetBlendAttachment(0, false, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ZERO, VK_BLEND_OP_ADD,
			VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_ZERO, VK_BLEND_OP_ADD, VK_COLOR_COMPONENT_R_BIT);

		for (u32 ds = 0; ds < 2; ds++)
		{
			gpb.SetRenderPass(m_primid_image_setup_render_passes[ds][0], 0);
			m_primid_image_setup_pipelines[ds][datm] =
				gpb.Create(m_device, g_vulkan_shader_cache->GetPipelineCache(true), false);
			if (!m_primid_image_setup_pipelines[ds][datm])
				return false;

			Vulkan::SetObjectName(m_device, m_primid_image_setup_pipelines[ds][datm],
				"DATE image clear pipeline (ds=%u, datm=%u)", ds, (datm == 1 || datm == 3));
		}
	}

	return true;
}

bool GSDeviceVK::CompilePresentPipelines()
{
	// we may not have a swap chain if running in headless mode.
	m_swap_chain_render_pass =
		GetRenderPass(m_swap_chain ? m_swap_chain->GetTextureFormat() : VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_UNDEFINED);
	if (m_swap_chain_render_pass == VK_NULL_HANDLE)
		return false;

	const std::optional<std::string> shader = ReadShaderSource("shaders/vulkan/present.glsl");
	if (!shader)
	{
		Host::ReportErrorAsync("GS", "Failed to read shaders/vulkan/present.glsl.");
		return false;
	}

	VkShaderModule vs = GetUtilityVertexShader(*shader);
	if (vs == VK_NULL_HANDLE)
		return false;
	ScopedGuard vs_guard([this, &vs]() { vkDestroyShaderModule(m_device, vs, nullptr); });

	Vulkan::GraphicsPipelineBuilder gpb;
	SetPipelineProvokingVertex(m_features, gpb);
	AddUtilityVertexAttributes(gpb);
	gpb.SetPipelineLayout(m_utility_pipeline_layout);
	AddCachedDynamicState(gpb);
	gpb.SetNoCullRasterizationState();
	gpb.SetNoBlendingState();
	gpb.SetVertexShader(vs);
	gpb.SetDepthState(false, false, VK_COMPARE_OP_ALWAYS);
	gpb.SetNoStencilState();
	gpb.SetRenderPass(m_swap_chain_render_pass, 0);

	for (PresentShader i = PresentShader::COPY; i < PresentShader::Count; i = static_cast<PresentShader>(static_cast<int>(i) + 1))
	{
		const int index = static_cast<int>(i);

		VkShaderModule ps = GetUtilityFragmentShader(*shader, ShaderEntryPoint(i));
		if (ps == VK_NULL_HANDLE)
			return false;

		ScopedGuard ps_guard([this, &ps]() { vkDestroyShaderModule(m_device, ps, nullptr); });
		gpb.SetFragmentShader(ps);

		m_present[index] = gpb.Create(m_device, g_vulkan_shader_cache->GetPipelineCache(true), false);
		if (!m_present[index])
			return false;

		Vulkan::SetObjectName(m_device, m_present[index], "Present pipeline %d", i);
	}

	return true;
}


void GSDeviceVK::DoCopyDepthWithoutBase(GSTexture* sTex, GSTexture* dTex, u32 base)
{
	const bool s8 = (DepthSlot(dTex) == 2);
	VkPipeline& pipe = m_depth_without_base[s8];
	if (pipe == VK_NULL_HANDLE)
	{
		const std::optional<std::string> source = ReadShaderSource("shaders/vulkan/convert.glsl");
		VkShaderModule vs = source ? GetUtilityVertexShader(*source, nullptr) : VK_NULL_HANDLE;
		VkShaderModule ps = source ? GetUtilityFragmentShader(
			"#define PRIMID_MAX 0\n#define PRIMID_MIN 0\n#define HAS_BILN 0\n#define HAS_STENCIL_OUTPUT 0\n"
			"#define HAS_INTEGER_OUTPUT 0\n#define HAS_DEPTH_OUTPUT 1\n#define HAS_FLOAT32_INPUT 1\n"
			"#define HAS_FLOAT32_OUTPUT 1\n" + *source, "ps_depth_without_base") : VK_NULL_HANDLE;
		if (vs != VK_NULL_HANDLE && ps != VK_NULL_HANDLE)
		{
			Vulkan::GraphicsPipelineBuilder gpb;
			SetPipelineProvokingVertex(m_features, gpb);
			AddUtilityVertexAttributes(gpb);
			gpb.SetPipelineLayout(m_utility_pipeline_layout);
			AddCachedDynamicState(gpb);
			gpb.SetNoCullRasterizationState();
			gpb.SetNoBlendingState();
			gpb.SetNoStencilState();
			gpb.SetDepthState(true, true, VK_COMPARE_OP_ALWAYS);
			gpb.SetVertexShader(vs);
			gpb.SetFragmentShader(ps);
			gpb.SetRenderPass(s8 ? m_utility_depth_s8_render_pass_load : m_utility_depth_render_pass_load, 0);
			pipe = gpb.Create(m_device, g_vulkan_shader_cache->GetPipelineCache(true), false);
		}
		if (vs != VK_NULL_HANDLE)
			vkDestroyShaderModule(m_device, vs, nullptr);
		if (ps != VK_NULL_HANDLE)
			vkDestroyShaderModule(m_device, ps, nullptr);
		if (pipe == VK_NULL_HANDLE)
		{
			ERROR_LOG("VK: no pipeline to copy a depth buffer without its base");
			return;
		}
		Vulkan::SetObjectName(m_device, pipe, "Depth without base pipeline (s8=%d)", static_cast<int>(s8));
	}

	GL_INS("VK: copying a depth buffer without its base %08X", base);
	EndRenderPass();
	const float offset = static_cast<float>(base) * 0x1p-32f;
	SetUtilityPushConstants(&offset, sizeof(offset));
	DoStretchRect(static_cast<GSTextureVK*>(sTex), GSVector4(0, 0, 1, 1), static_cast<GSTextureVK*>(dTex),
		GSVector4(dTex->GetRect()), pipe, Nearest, true);
}

bool GSDeviceVK::CompileInterlacePipelines()
{
	const std::optional<std::string> shader = ReadShaderSource("shaders/vulkan/interlace.glsl");
	if (!shader)
	{
		Host::ReportErrorAsync("GS", "Failed to read shaders/vulkan/interlace.glsl.");
		return false;
	}

	VkRenderPass rp =
		GetRenderPass(LookupNativeFormat(GSTexture::Format::Color), VK_FORMAT_UNDEFINED, VK_ATTACHMENT_LOAD_OP_LOAD);
	if (!rp)
		return false;

	VkShaderModule vs = GetUtilityVertexShader(*shader);
	if (vs == VK_NULL_HANDLE)
		return false;
	ScopedGuard vs_guard([this, &vs]() { vkDestroyShaderModule(m_device, vs, nullptr); });

	Vulkan::GraphicsPipelineBuilder gpb;
	SetPipelineProvokingVertex(m_features, gpb);
	AddUtilityVertexAttributes(gpb);
	gpb.SetPipelineLayout(m_utility_pipeline_layout);
	AddCachedDynamicState(gpb);
	gpb.SetNoCullRasterizationState();
	gpb.SetNoDepthTestState();
	gpb.SetNoBlendingState();
	gpb.SetRenderPass(rp, 0);
	gpb.SetVertexShader(vs);

	for (int i = 0; i < static_cast<int>(m_interlace.size()); i++)
	{
		VkShaderModule ps = GetUtilityFragmentShader(*shader, StringUtil::StdStringFromFormat("ps_main%d", i).c_str());
		if (ps == VK_NULL_HANDLE)
			return false;

		gpb.SetFragmentShader(ps);

		m_interlace[i] = gpb.Create(m_device, g_vulkan_shader_cache->GetPipelineCache(true), false);
		vkDestroyShaderModule(m_device, ps, nullptr);
		if (!m_interlace[i])
			return false;

		Vulkan::SetObjectName(m_device, m_interlace[i], "Interlace pipeline %d", i);
	}

	return true;
}

bool GSDeviceVK::CompileMergePipelines()
{
	const std::optional<std::string> shader = ReadShaderSource("shaders/vulkan/merge.glsl");
	if (!shader)
	{
		Host::ReportErrorAsync("GS", "Failed to read shaders/vulkan/merge.glsl.");
		return false;
	}

	VkRenderPass rp =
		GetRenderPass(LookupNativeFormat(GSTexture::Format::Color), VK_FORMAT_UNDEFINED, VK_ATTACHMENT_LOAD_OP_LOAD);
	if (!rp)
		return false;

	VkShaderModule vs = GetUtilityVertexShader(*shader);
	if (vs == VK_NULL_HANDLE)
		return false;
	ScopedGuard vs_guard([this, &vs]() { vkDestroyShaderModule(m_device, vs, nullptr); });

	Vulkan::GraphicsPipelineBuilder gpb;
	SetPipelineProvokingVertex(m_features, gpb);
	AddUtilityVertexAttributes(gpb);
	gpb.SetPipelineLayout(m_utility_pipeline_layout);
	AddCachedDynamicState(gpb);
	gpb.SetNoCullRasterizationState();
	gpb.SetNoDepthTestState();
	gpb.SetRenderPass(rp, 0);
	gpb.SetVertexShader(vs);

	for (int i = 0; i < static_cast<int>(m_merge.size()); i++)
	{
		VkShaderModule ps = GetUtilityFragmentShader(*shader, StringUtil::StdStringFromFormat("ps_main%d", i).c_str());
		if (ps == VK_NULL_HANDLE)
			return false;

		gpb.SetFragmentShader(ps);
		gpb.SetBlendAttachment(0, true, VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, VK_BLEND_OP_ADD,
			VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ZERO, VK_BLEND_OP_ADD);

		m_merge[i] = gpb.Create(m_device, g_vulkan_shader_cache->GetPipelineCache(true), false);
		vkDestroyShaderModule(m_device, ps, nullptr);
		if (!m_merge[i])
			return false;

		Vulkan::SetObjectName(m_device, m_merge[i], "Merge pipeline %d", i);
	}

	return true;
}

bool GSDeviceVK::CompilePostProcessingPipelines()
{
	VkRenderPass rp =
		GetRenderPass(LookupNativeFormat(GSTexture::Format::Color), VK_FORMAT_UNDEFINED, VK_ATTACHMENT_LOAD_OP_LOAD);
	if (!rp)
		return false;

	Vulkan::GraphicsPipelineBuilder gpb;
	SetPipelineProvokingVertex(m_features, gpb);
	AddUtilityVertexAttributes(gpb);
	gpb.SetPipelineLayout(m_utility_pipeline_layout);
	AddCachedDynamicState(gpb);
	gpb.SetNoCullRasterizationState();
	gpb.SetNoDepthTestState();
	gpb.SetNoBlendingState();
	gpb.SetRenderPass(rp, 0);

	{
		const std::optional<std::string> vshader = ReadShaderSource("shaders/vulkan/convert.glsl");
		if (!vshader)
		{
			Host::ReportErrorAsync("GS", "Failed to read shaders/vulkan/convert.glsl.");
			return false;
		}

		const std::optional<std::string> pshader = ReadShaderSource("shaders/common/fxaa.fx");
		if (!pshader)
		{
			Host::ReportErrorAsync("GS", "Failed to read shaders/common/fxaa.fx.");
			return false;
		}

		const std::string psource = "#define FXAA_GLSL_VK 1\n" + *pshader;

		VkShaderModule vs = GetUtilityVertexShader(*vshader);
		if (vs == VK_NULL_HANDLE)
			return false;
		ScopedGuard vs_guard([this, &vs]() { vkDestroyShaderModule(m_device, vs, nullptr); });
		VkShaderModule ps = GetUtilityFragmentShader(psource, "ps_main");
		if (ps == VK_NULL_HANDLE)
			return false;
		ScopedGuard ps_guard([this, &ps]() { vkDestroyShaderModule(m_device, ps, nullptr); });
		gpb.SetVertexShader(vs);
		gpb.SetFragmentShader(ps);

		m_fxaa_pipeline = gpb.Create(m_device, g_vulkan_shader_cache->GetPipelineCache(true), false);
		if (!m_fxaa_pipeline)
			return false;

		Vulkan::SetObjectName(m_device, m_fxaa_pipeline, "FXAA pipeline");
	}

	{
		const std::optional<std::string> shader = ReadShaderSource("shaders/vulkan/shadeboost.glsl");
		if (!shader)
		{
			Host::ReportErrorAsync("GS", "Failed to read shaders/vulkan/shadeboost.glsl.");
			return false;
		}

		VkShaderModule vs = GetUtilityVertexShader(*shader);
		ScopedGuard vs_guard([this, &vs]() { vkDestroyShaderModule(m_device, vs, nullptr); });
		if (vs == VK_NULL_HANDLE)
			return false;

		VkShaderModule ps = GetUtilityFragmentShader(*shader);
		ScopedGuard ps_guard([this, &ps]() { vkDestroyShaderModule(m_device, ps, nullptr); });
		if (ps == VK_NULL_HANDLE)
			return false;

		gpb.SetVertexShader(vs);
		gpb.SetFragmentShader(ps);

		m_shadeboost_pipeline = gpb.Create(m_device, g_vulkan_shader_cache->GetPipelineCache(true), false);
		if (!m_shadeboost_pipeline)
			return false;

		Vulkan::SetObjectName(m_device, m_shadeboost_pipeline, "Shadeboost pipeline");
	}

	return true;
}

bool GSDeviceVK::CompileCASPipelines()
{
	VkDevice dev = m_device;
	Vulkan::DescriptorSetLayoutBuilder dslb;
	Vulkan::PipelineLayoutBuilder plb;

	if (m_use_push_descriptors)
		dslb.SetPushFlag();
	dslb.AddBinding(0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT);
	dslb.AddBinding(1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT);
	if ((m_cas_ds_layout = dslb.Create(dev)) == VK_NULL_HANDLE)
		return false;
	Vulkan::SetObjectName(dev, m_cas_ds_layout, "CAS descriptor layout");

	plb.AddPushConstants(VK_SHADER_STAGE_COMPUTE_BIT, 0, NUM_CAS_CONSTANTS * sizeof(u32));
	plb.AddDescriptorSet(m_cas_ds_layout);
	if ((m_cas_pipeline_layout = plb.Create(dev)) == VK_NULL_HANDLE)
		return false;
	Vulkan::SetObjectName(dev, m_cas_pipeline_layout, "CAS pipeline layout");

	// we use specialization constants to avoid compiling it twice
	std::optional<std::string> cas_source = ReadShaderSource("shaders/vulkan/cas.glsl");
	if (!cas_source.has_value() || !GetCASShaderSource(&cas_source.value()))
		return false;

	VkShaderModule mod = g_vulkan_shader_cache->GetComputeShader(cas_source->c_str());
	ScopedGuard mod_guard = [this, &mod]() { vkDestroyShaderModule(m_device, mod, nullptr); };
	if (mod == VK_NULL_HANDLE)
		return false;

	for (u8 sharpen_only = 0; sharpen_only < 2; sharpen_only++)
	{
		Vulkan::ComputePipelineBuilder cpb;
		cpb.SetPipelineLayout(m_cas_pipeline_layout);
		cpb.SetShader(mod, "main");
		cpb.SetSpecializationBool(0, sharpen_only != 0);
		m_cas_pipelines[sharpen_only] = cpb.Create(dev, g_vulkan_shader_cache->GetPipelineCache(true), false);
		if (!m_cas_pipelines[sharpen_only])
			return false;
	}

	m_features.cas_sharpening = true;
	return true;
}

bool GSDeviceVK::CompileFSR1Pipelines()
{
	VkDevice dev = m_device;
	Vulkan::DescriptorSetLayoutBuilder dslb;
	Vulkan::PipelineLayoutBuilder plb;

	if (m_use_push_descriptors)
		dslb.SetPushFlag();
	// Combined image sampler, not SAMPLED_IMAGE as CAS uses: EASU reads through textureGather,
	// which needs a sampler bound to the image.
	dslb.AddBinding(0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT);
	dslb.AddBinding(1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT);
	if ((m_fsr1_ds_layout = dslb.Create(dev)) == VK_NULL_HANDLE)
		return false;
	Vulkan::SetObjectName(dev, m_fsr1_ds_layout, "FSR1 descriptor layout");

	plb.AddPushConstants(VK_SHADER_STAGE_COMPUTE_BIT, 0, NUM_FSR1_CONSTANTS * sizeof(u32));
	plb.AddDescriptorSet(m_fsr1_ds_layout);
	if ((m_fsr1_pipeline_layout = plb.Create(dev)) == VK_NULL_HANDLE)
		return false;
	Vulkan::SetObjectName(dev, m_fsr1_pipeline_layout, "FSR1 pipeline layout");

	// Two modules from two differently-#define'd copies of the same file, where CAS gets away
	// with one module and a specialization constant: FSR_EASU_F/FSR_RCAS_F decide which function
	// bodies ffx_fsr1.h emits, so a specialization constant would leave both calls unresolved.
	for (u8 easu_pass = 0; easu_pass < NUM_FSR1_PIPELINES; easu_pass++)
	{
		std::optional<std::string> fsr1_source = ReadShaderSource("shaders/vulkan/fsr1.glsl");
		if (!fsr1_source.has_value() || !GetFSR1ShaderSource(&fsr1_source.value(), easu_pass != 0))
			return false;

		VkShaderModule mod = g_vulkan_shader_cache->GetComputeShader(fsr1_source->c_str());
		if (mod == VK_NULL_HANDLE)
			return false;
		ScopedGuard mod_guard = [this, &mod]() { vkDestroyShaderModule(m_device, mod, nullptr); };

		Vulkan::ComputePipelineBuilder cpb;
		cpb.SetPipelineLayout(m_fsr1_pipeline_layout);
		cpb.SetShader(mod, "main");
		m_fsr1_pipelines[easu_pass] = cpb.Create(dev, g_vulkan_shader_cache->GetPipelineCache(true), false);
		if (!m_fsr1_pipelines[easu_pass])
			return false;
	}

	m_features.fsr1 = true;
	return true;
}

bool GSDeviceVK::CompileSGSRPipeline()
{
	VkDevice dev = m_device;
	Vulkan::DescriptorSetLayoutBuilder dslb;
	Vulkan::PipelineLayoutBuilder plb;

	if (m_use_push_descriptors)
		dslb.SetPushFlag();
	// Combined image sampler for the same reason FSR1 needs one: SGSR reads through
	// textureGather, which has to have a sampler bound to the image.
	dslb.AddBinding(0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT);
	dslb.AddBinding(1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT);
	if ((m_sgsr_ds_layout = dslb.Create(dev)) == VK_NULL_HANDLE)
		return false;
	Vulkan::SetObjectName(dev, m_sgsr_ds_layout, "SGSR descriptor layout");

	plb.AddPushConstants(VK_SHADER_STAGE_COMPUTE_BIT, 0, NUM_SGSR_CONSTANTS * sizeof(u32));
	plb.AddDescriptorSet(m_sgsr_ds_layout);
	if ((m_sgsr_pipeline_layout = plb.Create(dev)) == VK_NULL_HANDLE)
		return false;
	Vulkan::SetObjectName(dev, m_sgsr_pipeline_layout, "SGSR pipeline layout");

	// Two modules from two differently-#define'd copies of one file, the same shape FSR1 uses:
	// the variant decides which filter body the preprocessor emits at all, so it cannot be a
	// specialization constant.
	for (u8 edge = 0; edge < NUM_SGSR_PIPELINES; edge++)
	{
		std::optional<std::string> sgsr_source = ReadShaderSource("shaders/vulkan/sgsr.glsl");
		if (!sgsr_source.has_value())
			return false;
		sgsr_source->insert(0, edge ? "#version 460 core\n#define SGSR_EDGE_DIRECTION 1\n"
									: "#version 460 core\n#define SGSR_EDGE_DIRECTION 0\n");

		VkShaderModule mod = g_vulkan_shader_cache->GetComputeShader(sgsr_source->c_str());
		if (mod == VK_NULL_HANDLE)
			return false;
		ScopedGuard mod_guard = [this, &mod]() { vkDestroyShaderModule(m_device, mod, nullptr); };

		Vulkan::ComputePipelineBuilder cpb;
		cpb.SetPipelineLayout(m_sgsr_pipeline_layout);
		cpb.SetShader(mod, "main");
		m_sgsr_pipelines[edge] = cpb.Create(dev, g_vulkan_shader_cache->GetPipelineCache(true), false);
		if (!m_sgsr_pipelines[edge])
			return false;
	}

	m_features.sgsr = true;
	return true;
}

VkPipeline GSDeviceVK::CompileImGuiPipeline(VkBlendFactor src_factor, VkBlendFactor dst_alpha_factor)
{
	const std::optional<std::string> glsl = ReadShaderSource("shaders/vulkan/imgui.glsl");
	if (!glsl.has_value())
	{
		Console.Error("VK: Failed to read imgui.glsl");
		return VK_NULL_HANDLE;
	}

	VkShaderModule vs = GetUtilityVertexShader(glsl.value(), "vs_main");
	if (vs == VK_NULL_HANDLE)
	{
		Console.Error("VK: Failed to compile ImGui vertex shader");
		return VK_NULL_HANDLE;
	}
	ScopedGuard vs_guard([this, &vs]() { vkDestroyShaderModule(m_device, vs, nullptr); });

	VkShaderModule ps = GetUtilityFragmentShader(glsl.value(), "ps_main");
	if (ps == VK_NULL_HANDLE)
	{
		Console.Error("VK: Failed to compile ImGui pixel shader");
		return VK_NULL_HANDLE;
	}
	ScopedGuard ps_guard([this, &ps]() { vkDestroyShaderModule(m_device, ps, nullptr); });

	Vulkan::GraphicsPipelineBuilder gpb;
	SetPipelineProvokingVertex(m_features, gpb);
	gpb.SetPipelineLayout(m_utility_pipeline_layout);
	gpb.SetRenderPass(m_swap_chain_render_pass, 0);
	gpb.AddVertexBuffer(0, sizeof(ImDrawVert), VK_VERTEX_INPUT_RATE_VERTEX);
	gpb.AddVertexAttribute(0, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(ImDrawVert, pos));
	gpb.AddVertexAttribute(1, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(ImDrawVert, uv));
	gpb.AddVertexAttribute(2, 0, VK_FORMAT_R8G8B8A8_UNORM, offsetof(ImDrawVert, col));
	gpb.SetPrimitiveTopology(VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);
	gpb.SetVertexShader(vs);
	gpb.SetFragmentShader(ps);
	gpb.SetNoCullRasterizationState();
	gpb.SetNoDepthTestState();
	gpb.SetBlendAttachment(0, true, src_factor, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, VK_BLEND_OP_ADD,
		VK_BLEND_FACTOR_ONE, dst_alpha_factor, VK_BLEND_OP_ADD);
	AddCachedDynamicState(gpb);

	const VkPipeline pipeline = gpb.Create(m_device, g_vulkan_shader_cache->GetPipelineCache(), false);
	if (!pipeline)
	{
		Console.Error("VK: Failed to compile ImGui pipeline");
		return VK_NULL_HANDLE;
	}

	Vulkan::SetObjectName(m_device, pipeline, "ImGui pipeline");
	return pipeline;
}

bool GSDeviceVK::PresentQuadNDC(const float draw[4], float ndc[8]) const
{
	// DrawStretchRect's present quad.
	const GSVector2i ds = GetPresentationSize();
	const float inv_x = 2.0f / static_cast<float>(ds.x);
	const float inv_y = 2.0f / static_cast<float>(ds.y);
	const float left = draw[0] * inv_x - 1.0f, right = draw[2] * inv_x - 1.0f;
	const float top = 1.0f - draw[1] * inv_y, bottom = 1.0f - draw[3] * inv_y;
	const float corners[8] = {left, top, right, top, left, bottom, right, bottom};
	const DisplayRotation rotation = GetPresentRotation();
	for (int i = 0; i < 4; i++)
	{
		ndc[i * 2] = corners[i * 2];
		ndc[i * 2 + 1] = corners[i * 2 + 1];
		RotateNDCForPresent(rotation, ndc[i * 2], ndc[i * 2 + 1]);
	}
	return rotation != DisplayRotation::Rot0;
}

bool GSDeviceVK::OverlayPixelToSwapChain(float lx, float ly, float& px, float& py) const
{
	// RenderImGui's rotate_pixel, for frame generation's copy of the overlay.
	const DisplayRotation rotation = GetPresentRotation();
	if (rotation == DisplayRotation::Rot0)
		return false;
	const float phys_w = static_cast<float>(m_swap_chain ? m_swap_chain->GetImageWidth() : m_window_info.surface_width);
	const float phys_h = static_cast<float>(m_swap_chain ? m_swap_chain->GetImageHeight() : m_window_info.surface_height);
	const GSVector2i pres = GetPresentationSize();
	float x = lx - static_cast<float>(pres.x) * 0.5f;
	float y = static_cast<float>(pres.y) * 0.5f - ly;
	RotateNDCForPresent(rotation, x, y);
	px = x + phys_w * 0.5f;
	py = phys_h * 0.5f - y;
	return true;
}

void GSDeviceVK::RenderImGui()
{
	ImGui::Render();
	const ImDrawData* draw_data = ImGui::GetDrawData();
	if (draw_data->CmdLists.Size == 0)
		return;

	// The present that was held before this one used them in the same command buffer. New glyphs go in ahead of both: the
	// present's pass is open.
	for (ImTextureData* const im_tex : ImGui::GetPlatformIO().Textures)
	{
		if (im_tex->Status == ImTextureStatus_WantUpdates && im_tex->BackendUserData)
			static_cast<GSTextureVK*>(static_cast<GSTexture*>(im_tex->BackendUserData))->SetUseFenceCounter(0);
	}
	UpdateImGuiTextures();

	// ImGui's vertex Position and ClipRect both come in *logical* pixel coords
	// (against io.DisplaySize, which we set to the rotated presentation size).
	// uScale/uTranslate map pixel coords directly to NDC. Rotation transforms
	// logical pixels into the physical pixel space of the swapchain viewport,
	// so uScale must always be in physical units (not logical) for both the
	// rotated and unrotated paths. Physical is the swap chain image, whose axes
	// are swapped from the window's under a 90/270 pre-rotation.
	const float phys_w = static_cast<float>(m_swap_chain ? m_swap_chain->GetImageWidth() : m_window_info.surface_width);
	const float phys_h = static_cast<float>(m_swap_chain ? m_swap_chain->GetImageHeight() : m_window_info.surface_height);
	const GSVector4 uniforms(2.0f / phys_w, 2.0f / phys_h, -1.0f, -1.0f);

	SetUtilityPushConstants(&uniforms, sizeof(uniforms));
	SetPipeline(m_imgui_pipeline);

	if (m_utility_sampler != m_linear_sampler)
	{
		m_utility_sampler = m_linear_sampler;
		m_dirty_flags |= DIRTY_FLAG_UTILITY_TEXTURE;
	}

	// this is for presenting, we don't want to screw with the viewport/scissor set by display
	m_dirty_flags &= ~(DIRTY_FLAG_VIEWPORT | DIRTY_FLAG_SCISSOR);

	// Logical/physical coords differ for Rot90/Rot270; the rotation transform
	// maps a logical pixel (lx, ly) on a (lw, lh) logical surface to a
	// physical pixel on the (phys_w, phys_h) swapchain. Rotation is around
	// the geometric centre of each surface.
	const DisplayRotation rotation = GetPresentRotation();
	const bool rotate = (rotation != DisplayRotation::Rot0);
	const GSVector2i pres = GetPresentationSize();
	const float lw = static_cast<float>(pres.x);
	const float lh = static_cast<float>(pres.y);
	// The turn is RotateNDCForPresent's, the one the game image gets. That works in y-up
	// coordinates (the present vertex shader flips y) and ImGui's pixels are y-down, so y is
	// flipped around it; applying the same formula to y-down pixels turns the overlay the other
	// way, 180 degrees off the game at Rot90/Rot270.
	const auto rotate_pixel = [&](float lx, float ly, float& px, float& py) {
		float x = lx - lw * 0.5f;
		float y = lh * 0.5f - ly;
		RotateNDCForPresent(rotation, x, y);
		px = x + phys_w * 0.5f;
		py = phys_h * 0.5f - y;
	};

	for (int n = 0; n < draw_data->CmdLists.Size; n++)
	{
		const ImDrawList* cmd_list = draw_data->CmdLists[n];

		u32 vertex_offset;
		{
			const u32 size = sizeof(ImDrawVert) * static_cast<u32>(cmd_list->VtxBuffer.Size);
			if (!m_vertex_stream_buffer.ReserveMemory(size, sizeof(ImDrawVert)))
			{
				Console.Warning("VK: Skipping ImGui draw because of no vertex buffer space");
				return;
			}

			vertex_offset = m_vertex_stream_buffer.GetCurrentOffset() / sizeof(ImDrawVert);
			if (!rotate)
			{
				std::memcpy(m_vertex_stream_buffer.GetCurrentHostPointer(),
					cmd_list->VtxBuffer.Data, size);
			}
			else
			{
				ImDrawVert* dst = reinterpret_cast<ImDrawVert*>(
					m_vertex_stream_buffer.GetCurrentHostPointer());
				const ImDrawVert* src = cmd_list->VtxBuffer.Data;
				for (int i = 0; i < cmd_list->VtxBuffer.Size; i++)
				{
					dst[i] = src[i];
					rotate_pixel(src[i].pos.x, src[i].pos.y, dst[i].pos.x, dst[i].pos.y);
				}
			}
			m_vertex_stream_buffer.CommitMemory(size);
		}

		static_assert(sizeof(ImDrawIdx) == sizeof(u16));
		IASetIndexBuffer(cmd_list->IdxBuffer.Data, cmd_list->IdxBuffer.Size);

		for (int cmd_i = 0; cmd_i < cmd_list->CmdBuffer.Size; cmd_i++)
		{
			const ImDrawCmd* pcmd = &cmd_list->CmdBuffer[cmd_i];
			pxAssert(!pcmd->UserCallback);

			GSVector4 clip = GSVector4::load<false>(&pcmd->ClipRect);
			if ((clip.zwzw() <= clip.xyxy()).mask() != 0)
				continue;

			if (rotate)
			{
				// Rotate the four corners of the logical clip rect into
				// physical space, then take their axis-aligned bounding box.
				// (90/270 rotations preserve axis-alignment.)
				float x0 = clip.x, y0 = clip.y, x1 = clip.z, y1 = clip.w;
				float c0x, c0y, c1x, c1y, c2x, c2y, c3x, c3y;
				rotate_pixel(x0, y0, c0x, c0y);
				rotate_pixel(x1, y0, c1x, c1y);
				rotate_pixel(x0, y1, c2x, c2y);
				rotate_pixel(x1, y1, c3x, c3y);
				const float xmin = std::min(std::min(c0x, c1x), std::min(c2x, c3x));
				const float xmax = std::max(std::max(c0x, c1x), std::max(c2x, c3x));
				const float ymin = std::min(std::min(c0y, c1y), std::min(c2y, c3y));
				const float ymax = std::max(std::max(c0y, c1y), std::max(c2y, c3y));
				clip = GSVector4(xmin, ymin, xmax, ymax);
			}

			SetScissor(GSVector4i(clip).max_i32(GSVector4i::zero()));

			// Since we don't have the GSTexture...
			GSTextureVK* tex = reinterpret_cast<GSTextureVK*>(pcmd->GetTexID());
			if (tex)
				SetUtilityTexture(tex, m_linear_sampler);

#ifdef ENABLE_KOTLIN_UI
			if (GSHostOverlay::InFrame())
			{
				const bool premultiplied = GSHostOverlay::IsOverlayTexture(pcmd->GetTexID());
				if (premultiplied && !m_imgui_premultiplied_pipeline)
					m_imgui_premultiplied_pipeline = CompileImGuiPipeline(VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA);
				SetPipeline((premultiplied && m_imgui_premultiplied_pipeline) ? m_imgui_premultiplied_pipeline : m_imgui_pipeline);
			}
#endif

			if (ApplyUtilityState())
			{
				vkCmdDrawIndexed(GetCurrentCommandBuffer(), pcmd->ElemCount, 1, m_index.start + pcmd->IdxOffset,
					vertex_offset + pcmd->VtxOffset, 0);
			}
		}

		g_perfmon.Put(GSPerfMon::DrawCalls, cmd_list->CmdBuffer.Size);
	}
}

void GSDeviceVK::RenderBlankFrame()
{
	VkResult res = m_swap_chain->AcquireNextImage();
	if (res != VK_SUCCESS && res != VK_SUBOPTIMAL_KHR)
	{
		Console.Error("VK: Failed to acquire image for blank frame present");
		return;
	}

	VkCommandBuffer cmdbuffer = GetCurrentCommandBuffer();
	GSTextureVK* sctex = m_swap_chain->GetCurrentTexture();
	sctex->TransitionToLayout(cmdbuffer, GSTextureVK::Layout::TransferDst);

	constexpr VkImageSubresourceRange srr = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
	vkCmdClearColorImage(
		cmdbuffer, sctex->GetImage(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &s_present_clear_color.color, 1, &srr);

	m_swap_chain->GetCurrentTexture()->TransitionToLayout(cmdbuffer, GSTextureVK::Layout::PresentSrc);
	SubmitCommandBuffer(m_swap_chain.get());
	ActivateCommandBuffer(m_command_ring.Next(m_current_frame));
}

bool GSDeviceVK::DoCAS(
	GSTexture* sTex, GSTexture* dTex, bool sharpen_only, const std::array<u32, NUM_CAS_CONSTANTS>& constants)
{
	g_perfmon.Put(GSPerfMon::TextureCopies, 1);

	EndRenderPass();

	GSTextureVK* const sTexVK = static_cast<GSTextureVK*>(sTex);
	GSTextureVK* const dTexVK = static_cast<GSTextureVK*>(dTex);
	VkCommandBuffer cmdbuf = GetCurrentCommandBuffer();

	// The sharpen reads the source from the COMPUTE stage, so it needs a compute-scoped transition:
	// ShaderReadOnly orders the fragment stage on both sides, and the pass that rendered this source
	// is a colour-attachment write the dispatch would not be waiting on. Same VkImage layout, so the
	// descriptor written below is unaffected. DoFSR1 and DoSGSR have the identical shape and use
	// the identical layout for the identical reason.
	sTexVK->TransitionToLayout(cmdbuf, GSTextureVK::Layout::ComputeReadOnly);
	dTexVK->TransitionToLayout(cmdbuf, GSTextureVK::Layout::ComputeReadWriteImage);

	// only happening once a frame, so the update isn't a huge deal.
	Vulkan::DescriptorSetUpdateBuilder dsub;
	if (m_use_push_descriptors)
	{
		dsub.AddImageDescriptorWrite(VK_NULL_HANDLE, 0, sTexVK->GetView(), sTexVK->GetVkLayout());
		dsub.AddStorageImageDescriptorWrite(VK_NULL_HANDLE, 1, dTexVK->GetView(), dTexVK->GetVkLayout());
		dsub.PushUpdate(cmdbuf, VK_PIPELINE_BIND_POINT_COMPUTE, m_cas_pipeline_layout, 0, false);
	}
	else
	{
		VkDescriptorSet ds = AllocateDescriptorSetFromFramePool(m_cas_ds_layout);
		if (ds == VK_NULL_HANDLE) [[unlikely]]
			return false; // single alloc per frame after EndRenderPass — exhaustion implausible; skip the sharpen pass
		dsub.AddImageDescriptorWrite(ds, 0, sTexVK->GetView(), sTexVK->GetVkLayout());
		dsub.AddStorageImageDescriptorWrite(ds, 1, dTexVK->GetView(), dTexVK->GetVkLayout());
		dsub.Update(m_device);
		vkCmdBindDescriptorSets(cmdbuf, VK_PIPELINE_BIND_POINT_COMPUTE, m_cas_pipeline_layout, 0, 1, &ds, 0, nullptr);
	}

	// the actual meat and potatoes! only four commands.
	static const int threadGroupWorkRegionDim = 16;
	const int dispatchX = (dTex->GetWidth() + (threadGroupWorkRegionDim - 1)) / threadGroupWorkRegionDim;
	const int dispatchY = (dTex->GetHeight() + (threadGroupWorkRegionDim - 1)) / threadGroupWorkRegionDim;

	vkCmdPushConstants(cmdbuf, m_cas_pipeline_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, NUM_CAS_CONSTANTS * sizeof(u32),
		constants.data());
	vkCmdBindPipeline(cmdbuf, VK_PIPELINE_BIND_POINT_COMPUTE, m_cas_pipelines[static_cast<u8>(sharpen_only)]);
	vkCmdDispatch(cmdbuf, dispatchX, dispatchY, 1);

	dTexVK->TransitionToLayout(GSTextureVK::Layout::ShaderReadOnly);

	// all done!
	return true;
}

bool GSDeviceVK::DoFSR1EASU(GSTexture* sTex, GSTexture* dTex, const std::array<u32, NUM_FSR1_CONSTANTS>& constants)
{
	return DoFSR1Pass(sTex, dTex, true, constants);
}

bool GSDeviceVK::DoFSR1RCAS(GSTexture* sTex, GSTexture* dTex, const std::array<u32, NUM_FSR1_CONSTANTS>& constants)
{
	return DoFSR1Pass(sTex, dTex, false, constants);
}

bool GSDeviceVK::DoFSR1Pass(
	GSTexture* sTex, GSTexture* dTex, bool easu_pass, const std::array<u32, NUM_FSR1_CONSTANTS>& constants)
{
	g_perfmon.Put(GSPerfMon::TextureCopies, 1);

	EndRenderPass();

	GSTextureVK* const sTexVK = static_cast<GSTextureVK*>(sTex);
	GSTextureVK* const dTexVK = static_cast<GSTextureVK*>(dTex);
	VkCommandBuffer cmdbuf = GetCurrentCommandBuffer();

	// The EASU intermediate is handed to RCAS in compute and so never leaves GENERAL, which
	// defeats both of the backend's usual tools: Layout::ShaderReadOnly's barrier targets
	// VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT and would not make compute stores visible to a
	// compute read, and TransitionToLayout() early-outs when the layout already matches, so
	// re-requesting ComputeReadWriteImage emits nothing at all. Anything already in GENERAL
	// therefore needs its compute<->compute dependency stated by hand.
	const auto compute_barrier = [cmdbuf](GSTextureVK* tex, VkAccessFlags src_access, VkAccessFlags dst_access) {
		const VkImageMemoryBarrier barrier = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr, src_access, dst_access,
			VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED,
			tex->GetImage(), {VK_IMAGE_ASPECT_COLOR_BIT, 0u, 1u, 0u, 1u}};
		vkCmdPipelineBarrier(cmdbuf, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0,
			nullptr, 0, nullptr, 1, &barrier);
	};

	if (sTexVK->GetLayout() == GSTextureVK::Layout::ComputeReadWriteImage)
	{
		// RCAS reading EASU's output. Without this it reads undefined data.
		compute_barrier(sTexVK, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
	}
	else
	{
		// EASU's input is the merged display texture, arriving from a colour-attachment write
		// exactly as CAS's does, and read from the compute stage exactly as CAS's is. So the
		// transition has to be compute-scoped: ShaderReadOnly puts the fragment stage on both
		// sides of the barrier and orders this dispatch against nothing.
		sTexVK->TransitionToLayout(cmdbuf, GSTextureVK::Layout::ComputeReadOnly);
	}

	if (dTexVK->GetLayout() == GSTextureVK::Layout::ComputeReadWriteImage)
	{
		// Every frame after the first: the intermediate was left in GENERAL for RCAS to read, so
		// this is what orders EASU's writes against the previous frame's RCAS reads of it.
		compute_barrier(dTexVK, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_WRITE_BIT);
	}
	else
	{
		dTexVK->TransitionToLayout(cmdbuf, GSTextureVK::Layout::ComputeReadWriteImage);
	}

	// EASU gathers with normalised coordinates, so it needs the linear/clamp-to-edge sampler;
	// RCAS only texelFetches and ignores the sampler entirely.
	const VkSampler sampler = easu_pass ? m_linear_sampler : m_point_sampler;

	// only happening once a frame, so the update isn't a huge deal.
	Vulkan::DescriptorSetUpdateBuilder dsub;
	if (m_use_push_descriptors)
	{
		dsub.AddCombinedImageSamplerDescriptorWrite(VK_NULL_HANDLE, 0, sTexVK->GetView(), sampler, sTexVK->GetVkLayout());
		dsub.AddStorageImageDescriptorWrite(VK_NULL_HANDLE, 1, dTexVK->GetView(), dTexVK->GetVkLayout());
		dsub.PushUpdate(cmdbuf, VK_PIPELINE_BIND_POINT_COMPUTE, m_fsr1_pipeline_layout, 0, false);
	}
	else
	{
		VkDescriptorSet ds = AllocateDescriptorSetFromFramePool(m_fsr1_ds_layout);
		if (ds == VK_NULL_HANDLE) [[unlikely]]
			return false; // two allocs per frame after EndRenderPass - exhaustion implausible; skip the pass
		dsub.AddCombinedImageSamplerDescriptorWrite(ds, 0, sTexVK->GetView(), sampler, sTexVK->GetVkLayout());
		dsub.AddStorageImageDescriptorWrite(ds, 1, dTexVK->GetView(), dTexVK->GetVkLayout());
		dsub.Update(m_device);
		vkCmdBindDescriptorSets(cmdbuf, VK_PIPELINE_BIND_POINT_COMPUTE, m_fsr1_pipeline_layout, 0, 1, &ds, 0, nullptr);
	}

	static const int threadGroupWorkRegionDim = 16;
	const int dispatchX = (dTex->GetWidth() + (threadGroupWorkRegionDim - 1)) / threadGroupWorkRegionDim;
	const int dispatchY = (dTex->GetHeight() + (threadGroupWorkRegionDim - 1)) / threadGroupWorkRegionDim;

	// Full 80 bytes for both passes. RCAS only reads Const0, but the shared block puts `Sample`
	// at byte 64 either way, and it is read unconditionally - a 32-byte push leaves it undefined
	// and the shader squares the image.
	vkCmdPushConstants(cmdbuf, m_fsr1_pipeline_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0,
		NUM_FSR1_CONSTANTS * sizeof(u32), constants.data());
	vkCmdBindPipeline(cmdbuf, VK_PIPELINE_BIND_POINT_COMPUTE, m_fsr1_pipelines[static_cast<u8>(easu_pass)]);
	vkCmdDispatch(cmdbuf, dispatchX, dispatchY, 1);

	// The EASU target goes straight into RCAS in compute, so leave it in GENERAL and let the
	// barrier at the top of the next pass order the two dispatches. Only RCAS's output is handed
	// to the present pass, which samples it from the fragment stage.
	if (!easu_pass)
		dTexVK->TransitionToLayout(GSTextureVK::Layout::ShaderReadOnly);

	return true;
}

bool GSDeviceVK::DoSGSR(GSTexture* sTex, GSTexture* dTex, const std::array<u32, NUM_SGSR_CONSTANTS>& constants,
	bool edge_direction)
{
	g_perfmon.Put(GSPerfMon::TextureCopies, 1);

	EndRenderPass();

	GSTextureVK* const sTexVK = static_cast<GSTextureVK*>(sTex);
	GSTextureVK* const dTexVK = static_cast<GSTextureVK*>(dTex);
	VkCommandBuffer cmdbuf = GetCurrentCommandBuffer();

	// Input arrives from a colour-attachment write, exactly as FSR1's EASU input does, and the
	// dispatch below reads it from the compute stage, so the transition has to be compute-scoped.
	// There is no compute->compute case here because SGSR has no intermediate.
	sTexVK->TransitionToLayout(cmdbuf, GSTextureVK::Layout::ComputeReadOnly);

	if (dTexVK->GetLayout() == GSTextureVK::Layout::ComputeReadWriteImage)
	{
		// Every frame after the first: order this dispatch's writes against the previous frame's
		// reads of the same texture by the present pass. TransitionToLayout early-outs when the
		// layout already matches, so a same-layout dependency has to be stated by hand.
		const VkImageMemoryBarrier barrier = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr,
			VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_WRITE_BIT,
			VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED,
			dTexVK->GetImage(), {VK_IMAGE_ASPECT_COLOR_BIT, 0u, 1u, 0u, 1u}};
		vkCmdPipelineBarrier(cmdbuf, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
			0, 0, nullptr, 0, nullptr, 1, &barrier);
	}
	else
	{
		dTexVK->TransitionToLayout(cmdbuf, GSTextureVK::Layout::ComputeReadWriteImage);
	}

	// Normalised coordinates and gathers, so linear/clamp-to-edge, like EASU.
	const VkSampler sampler = m_linear_sampler;

	Vulkan::DescriptorSetUpdateBuilder dsub;
	if (m_use_push_descriptors)
	{
		dsub.AddCombinedImageSamplerDescriptorWrite(VK_NULL_HANDLE, 0, sTexVK->GetView(), sampler, sTexVK->GetVkLayout());
		dsub.AddStorageImageDescriptorWrite(VK_NULL_HANDLE, 1, dTexVK->GetView(), dTexVK->GetVkLayout());
		dsub.PushUpdate(cmdbuf, VK_PIPELINE_BIND_POINT_COMPUTE, m_sgsr_pipeline_layout, 0, false);
	}
	else
	{
		VkDescriptorSet ds = AllocateDescriptorSetFromFramePool(m_sgsr_ds_layout);
		if (ds == VK_NULL_HANDLE) [[unlikely]]
			return false;
		dsub.AddCombinedImageSamplerDescriptorWrite(ds, 0, sTexVK->GetView(), sampler, sTexVK->GetVkLayout());
		dsub.AddStorageImageDescriptorWrite(ds, 1, dTexVK->GetView(), dTexVK->GetVkLayout());
		dsub.Update(m_device);
		vkCmdBindDescriptorSets(cmdbuf, VK_PIPELINE_BIND_POINT_COMPUTE, m_sgsr_pipeline_layout, 0, 1, &ds, 0, nullptr);
	}

	// 8x8 local size, one pixel per invocation — not FSR1's 16, which comes from its 64 threads
	// each writing four pixels.
	static const int threadGroupWorkRegionDim = 8;
	const int dispatchX = (dTex->GetWidth() + (threadGroupWorkRegionDim - 1)) / threadGroupWorkRegionDim;
	const int dispatchY = (dTex->GetHeight() + (threadGroupWorkRegionDim - 1)) / threadGroupWorkRegionDim;

	vkCmdPushConstants(cmdbuf, m_sgsr_pipeline_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0,
		NUM_SGSR_CONSTANTS * sizeof(u32), constants.data());
	vkCmdBindPipeline(cmdbuf, VK_PIPELINE_BIND_POINT_COMPUTE, m_sgsr_pipelines[edge_direction ? 1 : 0]);
	vkCmdDispatch(cmdbuf, dispatchX, dispatchY, 1);

	// Handed straight to the present pass, which samples it from the fragment stage.
	dTexVK->TransitionToLayout(GSTextureVK::Layout::ShaderReadOnly);

	return true;
}

// Generation of the TFX pipelines: raised whenever they are destroyed, so that an entry's remembered pipeline from an
// earlier device or an earlier set of pipelines is never bound. A zeroed cache (generation 0) never matches.
static u32 s_row_cache_gen = 1;

void GSDeviceVK::DestroyResources()
{
	s_row_cache_gen++;
	// Before anything a worker reads is destroyed.
	StopPipelinePrecompile();
	m_compile_queue.Stop();

	if (m_emitter)
		m_emitter->Drop();
	m_rows_defer = false;
	m_emitter.reset();

	if (m_tfx_ubo_descriptor_set != VK_NULL_HANDLE)
		FreePersistentDescriptorSet(m_tfx_ubo_descriptor_set);

	m_last_tfx_pipeline = VK_NULL_HANDLE;
	for (auto& it : m_tfx_pipelines)
		vkDestroyPipeline(m_device, it.second, nullptr);
	for (auto& it : m_tfx_fragment_shaders)
		vkDestroyShaderModule(m_device, it.second, nullptr);
	for (auto& it : m_tfx_vertex_shaders)
		vkDestroyShaderModule(m_device, it.second, nullptr);
	for (VkPipeline it : m_interlace)
	{
		if (it != VK_NULL_HANDLE)
			vkDestroyPipeline(m_device, it, nullptr);
	}
	for (VkPipeline it : m_merge)
	{
		if (it != VK_NULL_HANDLE)
			vkDestroyPipeline(m_device, it, nullptr);
	}
	for (VkPipeline it : m_present)
	{
		if (it != VK_NULL_HANDLE)
			vkDestroyPipeline(m_device, it, nullptr);
	}
	for (const auto& pipe : m_convert)
	{
		if (pipe != VK_NULL_HANDLE)
			vkDestroyPipeline(m_device, pipe, nullptr);
	}
	for (const auto& pipe : m_convert_s8)
	{
		if (pipe != VK_NULL_HANDLE)
			vkDestroyPipeline(m_device, pipe, nullptr);
	}
	for (const VkPipeline pipe : m_depth_without_base)
	{
		if (pipe != VK_NULL_HANDLE)
			vkDestroyPipeline(m_device, pipe, nullptr);
	}
	for (u32 ds = 0; ds < 3; ds++)
	{
		for (u32 fbl = 0; fbl < 2; fbl++)
		{
			if (m_colclip_setup_pipelines[ds][fbl] != VK_NULL_HANDLE)
				vkDestroyPipeline(m_device, m_colclip_setup_pipelines[ds][fbl], nullptr);
			if (m_colclip_finish_pipelines[ds][fbl] != VK_NULL_HANDLE)
				vkDestroyPipeline(m_device, m_colclip_finish_pipelines[ds][fbl], nullptr);
		}
	}
	for (u32 ds = 0; ds < 2; ds++)
	{
		for (u32 datm = 0; datm < 4; datm++)
		{
			if (m_primid_image_setup_pipelines[ds][datm] != VK_NULL_HANDLE)
				vkDestroyPipeline(m_device, m_primid_image_setup_pipelines[ds][datm], nullptr);
		}
	}
	if (m_fxaa_pipeline != VK_NULL_HANDLE)
		vkDestroyPipeline(m_device, m_fxaa_pipeline, nullptr);
	if (m_shadeboost_pipeline != VK_NULL_HANDLE)
		vkDestroyPipeline(m_device, m_shadeboost_pipeline, nullptr);

	for (VkPipeline it : m_cas_pipelines)
	{
		if (it != VK_NULL_HANDLE)
			vkDestroyPipeline(m_device, it, nullptr);
	}
	if (m_cas_pipeline_layout != VK_NULL_HANDLE)
		vkDestroyPipelineLayout(m_device, m_cas_pipeline_layout, nullptr);
	if (m_cas_ds_layout != VK_NULL_HANDLE)
		vkDestroyDescriptorSetLayout(m_device, m_cas_ds_layout, nullptr);

	for (VkPipeline it : m_fsr1_pipelines)
	{
		if (it != VK_NULL_HANDLE)
			vkDestroyPipeline(m_device, it, nullptr);
	}
	if (m_fsr1_pipeline_layout != VK_NULL_HANDLE)
		vkDestroyPipelineLayout(m_device, m_fsr1_pipeline_layout, nullptr);
	if (m_fsr1_ds_layout != VK_NULL_HANDLE)
		vkDestroyDescriptorSetLayout(m_device, m_fsr1_ds_layout, nullptr);

	for (VkPipeline it : m_sgsr_pipelines)
	{
		if (it != VK_NULL_HANDLE)
			vkDestroyPipeline(m_device, it, nullptr);
	}
	if (m_sgsr_pipeline_layout != VK_NULL_HANDLE)
		vkDestroyPipelineLayout(m_device, m_sgsr_pipeline_layout, nullptr);
	if (m_sgsr_ds_layout != VK_NULL_HANDLE)
		vkDestroyDescriptorSetLayout(m_device, m_sgsr_ds_layout, nullptr);

	if (m_imgui_pipeline != VK_NULL_HANDLE)
		vkDestroyPipeline(m_device, m_imgui_pipeline, nullptr);
#ifdef ENABLE_KOTLIN_UI
	if (m_imgui_premultiplied_pipeline != VK_NULL_HANDLE)
		vkDestroyPipeline(m_device, m_imgui_premultiplied_pipeline, nullptr);
#endif

	for (const auto& it : m_samplers)
	{
		if (it.second != VK_NULL_HANDLE)
			vkDestroySampler(m_device, it.second, nullptr);
	}
	m_samplers.clear();

	m_texture_stream_buffer.Destroy(false);
	m_fragment_uniform_stream_buffer.Destroy(false);
	m_vertex_uniform_stream_buffer.Destroy(false);
	m_index_stream_buffer.Destroy(false);
	m_vertex_stream_buffer.Destroy(false);
	m_expand_index_stream_buffer.Destroy(false);
	if (m_expand_index_buffer != VK_NULL_HANDLE)
		vmaDestroyBuffer(m_allocator, m_expand_index_buffer, m_expand_index_buffer_allocation);

	if (m_tfx_pipeline_layout != VK_NULL_HANDLE)
		vkDestroyPipelineLayout(m_device, m_tfx_pipeline_layout, nullptr);
	if (m_tfx_texture_ds_layout != VK_NULL_HANDLE)
		vkDestroyDescriptorSetLayout(m_device, m_tfx_texture_ds_layout, nullptr);
	if (m_tfx_ubo_ds_layout != VK_NULL_HANDLE)
		vkDestroyDescriptorSetLayout(m_device, m_tfx_ubo_ds_layout, nullptr);
	if (m_utility_pipeline_layout != VK_NULL_HANDLE)
		vkDestroyPipelineLayout(m_device, m_utility_pipeline_layout, nullptr);
	if (m_utility_ds_layout != VK_NULL_HANDLE)
		vkDestroyDescriptorSetLayout(m_device, m_utility_ds_layout, nullptr);
	for (VkPipeline& pipeline : m_stencil_counter_resolve_pipelines)
	{
		if (pipeline != VK_NULL_HANDLE)
			vkDestroyPipeline(m_device, pipeline, nullptr);
		pipeline = VK_NULL_HANDLE;
	}
	if (m_stencil_counter_pipeline_layout != VK_NULL_HANDLE)
		vkDestroyPipelineLayout(m_device, m_stencil_counter_pipeline_layout, nullptr);
	if (m_stencil_counter_ds_layout != VK_NULL_HANDLE)
		vkDestroyDescriptorSetLayout(m_device, m_stencil_counter_ds_layout, nullptr);

	if (m_null_framebuffer != VK_NULL_HANDLE)
	{
		vkDestroyFramebuffer(m_device, m_null_framebuffer, nullptr);
	}

	if (m_null_texture)
	{
		m_null_texture->Destroy(false);
		m_null_texture.reset();
	}

	for (FrameResources& resources : m_frame_resources)
	{
		for (auto& it : resources.cleanup_resources)
			it();
		resources.cleanup_resources.clear();

		if (resources.fence != VK_NULL_HANDLE)
			vkDestroyFence(m_device, resources.fence, nullptr);
		if (resources.command_buffers[0] != VK_NULL_HANDLE)
		{
			vkFreeCommandBuffers(m_device, resources.command_pool, static_cast<u32>(resources.command_buffers.size()),
				resources.command_buffers.data());
		}
		if (resources.command_pool != VK_NULL_HANDLE)
			vkDestroyCommandPool(m_device, resources.command_pool, nullptr);
		for (const VkDescriptorPool pool : resources.descriptor_pools)
			vkDestroyDescriptorPool(m_device, pool, nullptr);
		resources.descriptor_pools.clear();
	}

	if (m_timestamp_query_pool != VK_NULL_HANDLE)
		vkDestroyQueryPool(m_device, m_timestamp_query_pool, nullptr);

	if (m_pipeline_statistics_query_pool != VK_NULL_HANDLE)
		vkDestroyQueryPool(m_device, m_pipeline_statistics_query_pool, nullptr);

	if (m_global_descriptor_pool != VK_NULL_HANDLE)
		vkDestroyDescriptorPool(m_device, m_global_descriptor_pool, nullptr);

	for (auto& it : m_render_pass_cache)
		vkDestroyRenderPass(m_device, it.second, nullptr);
	m_render_pass_cache.clear();
	m_late_depth_stencil_clears.clear();

	if (m_upload_growth_allocator != VK_NULL_HANDLE)
		vmaDestroyAllocator(m_upload_growth_allocator);
	if (m_allocator != VK_NULL_HANDLE)
		vmaDestroyAllocator(m_allocator);
}

VkShaderModule GSDeviceVK::GetTFXVertexShader(GSHWDrawConfig::VSSelector sel)
{
	// Precompile workers call this too. The lock covers the map only; two threads that miss on the
	// same key both compile it and the loser's module is dropped.
	{
		std::unique_lock lock(m_tfx_shader_mutex);
		const auto it = m_tfx_vertex_shaders.find(sel.key);
		if (it != m_tfx_vertex_shaders.end())
			return it->second;
	}

	GSCompileStats::Add(GSCompileStats::ShaderSources, 1);
	std::optional<GSCompileStats::ScopedTimer> source_timer(std::in_place, GSCompileStats::ShaderSourceNs);
	std::stringstream ss;
	AddShaderHeader(ss);
	AddShaderStageMacro(ss, true, false, false);
	AddMacro(ss, "VS_TME", sel.tme);
	AddMacro(ss, "VS_FST", sel.fst);
	AddMacro(ss, "VS_IIP", sel.iip);
	AddMacro(ss, "VS_POINT_SIZE", sel.point_size);
	AddMacro(ss, "VS_EXPAND", static_cast<int>(sel.expand));
	AddMacro(ss, "VS_SPRITE_EDGE_CLAMP", sel.sprite_edge_clamp);
	AddMacro(ss, "VS_SPRITE_RAMP", sel.sprite_ramp);
	ss << m_tfx_source;
	std::string source = ss.str();
	source_timer.reset();

	VkShaderModule mod = g_vulkan_shader_cache->GetVertexShader(source);
	if (mod)
		Vulkan::SetObjectName(m_device, mod, "TFX Vertex %08X", sel.key);

	std::unique_lock lock(m_tfx_shader_mutex);
	const auto [it, inserted] = m_tfx_vertex_shaders.emplace(sel.key, mod);
	if (!inserted && mod != VK_NULL_HANDLE)
		vkDestroyShaderModule(m_device, mod, nullptr);
	return it->second;
}

VkShaderModule GSDeviceVK::GetTFXFragmentShader(const GSHWDrawConfig::PSSelector& sel)
{
	// Same locking as GetTFXVertexShader.
	{
		std::unique_lock lock(m_tfx_shader_mutex);
		const auto it = m_tfx_fragment_shaders.find(sel);
		if (it != m_tfx_fragment_shaders.end())
			return it->second;
	}

	GSCompileStats::Add(GSCompileStats::ShaderSources, 1);
	std::optional<GSCompileStats::ScopedTimer> source_timer(std::in_place, GSCompileStats::ShaderSourceNs);
	std::stringstream ss;
	AddShaderHeader(ss);
	AddShaderStageMacro(ss, false, false, true);
	AddMacro(ss, "PS_FST", sel.fst);
	AddMacro(ss, "PS_WMS", sel.wms);
	AddMacro(ss, "PS_WMT", sel.wmt);
	AddMacro(ss, "PS_ADJS", sel.adjs);
	AddMacro(ss, "PS_ADJT", sel.adjt);
	AddMacro(ss, "PS_AEM_FMT", sel.aem_fmt);
	AddMacro(ss, "PS_PAL_FMT", sel.pal_fmt);
	AddMacro(ss, "PS_DST_FMT", sel.dst_fmt);
	AddMacro(ss, "PS_DEPTH_FMT", sel.depth_fmt);
	AddMacro(ss, "PS_DEPTH_AT_PIXEL", sel.depth_at_pixel);
	AddMacro(ss, "PS_CHANNEL_FETCH", sel.channel);
	AddMacro(ss, "PS_URBAN_CHAOS_HLE", sel.urban_chaos_hle);
	AddMacro(ss, "PS_TALES_OF_ABYSS_HLE", sel.tales_of_abyss_hle);
	AddMacro(ss, "PS_AEM", sel.aem);
	AddMacro(ss, "PS_TFX", sel.tfx);
	AddMacro(ss, "PS_TCC", sel.tcc);
	AddMacro(ss, "PS_ATST", static_cast<u32>(sel.atst));
	AddMacro(ss, "PS_AFAIL", static_cast<u32>(sel.afail));
	AddMacro(ss, "PS_FOG", sel.fog);
	AddMacro(ss, "PS_BLEND_HW", sel.blend_hw);
	AddMacro(ss, "PS_A_MASKED", sel.a_masked);
	AddMacro(ss, "PS_FBA", sel.fba);
	AddMacro(ss, "PS_LTF", sel.ltf);
	AddMacro(ss, "PS_AUTOMATIC_LOD", sel.automatic_lod);
	AddMacro(ss, "PS_MANUAL_LOD", sel.manual_lod);
	AddMacro(ss, "PS_COLCLIP", sel.colclip);
	AddMacro(ss, "PS_DATE", sel.date);
	AddMacro(ss, "PS_TCOFFSETHACK", sel.tcoffsethack);
	AddMacro(ss, "PS_REGION_RECT", sel.region_rect);
	AddMacro(ss, "PS_NATIVE_TEXEL_GRID", sel.native_texel_grid);
	AddMacro(ss, "PS_SPRITE_EDGE_CLAMP", sel.sprite_edge_clamp);
	AddMacro(ss, "PS_SPRITE_RAMP", sel.sprite_ramp);
	AddMacro(ss, "PS_LINE_RULE", sel.line_rule);
	AddMacro(ss, "PS_BLEND_A", sel.blend_a);
	AddMacro(ss, "PS_BLEND_B", sel.blend_b);
	AddMacro(ss, "PS_BLEND_C", sel.blend_c);
	AddMacro(ss, "PS_BLEND_D", sel.blend_d);
	AddMacro(ss, "PS_BLEND_MIX", sel.blend_mix);
	AddMacro(ss, "PS_ROUND_INV", sel.round_inv);
	AddMacro(ss, "PS_FIXED_ONE_A", sel.fixed_one_a);
	AddMacro(ss, "PS_IIP", sel.iip);
	AddMacro(ss, "PS_SHUFFLE", sel.shuffle);
	AddMacro(ss, "PS_SHUFFLE_SAME", sel.shuffle_same);
	AddMacro(ss, "PS_PROCESS_BA", sel.process_ba);
	AddMacro(ss, "PS_PROCESS_RG", sel.process_rg);
	AddMacro(ss, "PS_SHUFFLE_ACROSS", sel.shuffle_across);
	AddMacro(ss, "PS_READ16_SRC", sel.real16src);
	AddMacro(ss, "PS_WRITE_RG", sel.write_rg);
	AddMacro(ss, "PS_FBMASK", sel.fbmask);
	AddMacro(ss, "PS_QUANTIZE_COLOR", sel.quantize_color);
	AddMacro(ss, "PS_SUBSTITUTE_ALPHA", sel.substitute_alpha);
	AddMacro(ss, "PS_COLCLIP_HW", sel.colclip_hw);
	AddMacro(ss, "PS_RTA_CORRECTION", sel.rta_correction);
	AddMacro(ss, "PS_RTA_SRC_CORRECTION", sel.rta_source_correction);
	AddMacro(ss, "PS_REPLACEMENT_ALPHA_SNAP", sel.replacement_alpha_snap);
	AddMacro(ss, "PS_DITHER", sel.dither);
	AddMacro(ss, "PS_DITHER_ADJUST", sel.dither_adjust);
	AddMacro(ss, "PS_ZCLAMP", sel.zclamp);
	AddMacro(ss, "PS_ZFLOOR", sel.zfloor);
	AddMacro(ss, "PS_PABE", sel.pabe);
	AddMacro(ss, "PS_SCANMSK", sel.scanmsk);
	AddMacro(ss, "PS_TEX_IS_FB", sel.tex_is_fb);
	AddMacro(ss, "PS_NO_COLOR", sel.no_color);
	AddMacro(ss, "PS_NO_COLOR1", sel.no_color1);
	AddMacro(ss, "PS_BLEND_FACTOR_IN_ALPHA", sel.blend_factor_in_alpha);
	AddMacro(ss, "PS_AF_IN_SRC1", sel.af_in_src1);
	AddMacro(ss, "PS_STENCIL_COUNTER", sel.stencil_counter);
	AddMacro(ss, "PS_ZTST", sel.ztst);
	AddMacro(ss, "PS_AA1", static_cast<u32>(sel.aa1));
	AddMacro(ss, "PS_ABE", sel.abe);
	AddMacro(ss, "PS_ANISOTROPIC_FILTERING", sel.sw_aniso);
	AddMacro(ss, "PS_ROV_COLOR", sel.rov_color);
	AddMacro(ss, "PS_ROV_DEPTH", static_cast<u32>(sel.rov_depth));
	ss << m_tfx_source;
	std::string source = ss.str();
	source_timer.reset();

	VkShaderModule mod = g_vulkan_shader_cache->GetFragmentShader(source);
	if (mod)
		Vulkan::SetObjectName(m_device, mod, "TFX Fragment %016" PRIX64 "_%016" PRIX64, sel.key_hi, sel.key_lo);

	std::unique_lock lock(m_tfx_shader_mutex);
	const auto [it, inserted] = m_tfx_fragment_shaders.emplace(sel, mod);
	if (!inserted && mod != VK_NULL_HANDLE)
		vkDestroyShaderModule(m_device, mod, nullptr);
	return it->second;
}

VkPipeline GSDeviceVK::CreateTFXPipeline(const PipelineSelector& p)
{
	static constexpr std::array<VkPrimitiveTopology, 3> topology_lookup = {{
		VK_PRIMITIVE_TOPOLOGY_POINT_LIST, // Point
		VK_PRIMITIVE_TOPOLOGY_LINE_LIST, // Line
		VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, // Triangle
	}};

	GSHWDrawConfig::BlendState pbs{p.bs};
	GSHWDrawConfig::PSSelector pps{p.ps};
	if (!p.bs.IsEffective(p.cms))
	{
		// disable blending when colours are masked
		pbs = {};
		pps.no_color1 = true;
	}

	VkShaderModule vs = GetTFXVertexShader(p.vs);
	VkShaderModule fs = GetTFXFragmentShader(pps);
	if (vs == VK_NULL_HANDLE || fs == VK_NULL_HANDLE)
		return VK_NULL_HANDLE;

	Vulkan::GraphicsPipelineBuilder gpb;
	SetPipelineProvokingVertex(m_features, gpb);

	// Common state
	gpb.SetPipelineLayout(m_tfx_pipeline_layout);
	if (IsDATEModePrimIDInit(p.ps.date))
	{
		// DATE image prepass
		pxAssert(DepthSlot(p) < 2); // primitive-ID DATE never runs on depth made for stencil
		gpb.SetRenderPass(m_primid_image_setup_render_passes[p.ds][0], 0);
	}
	else
	{
		gpb.SetRenderPass(
			GetTFXRenderPass(p.rt, DepthSlot(p), p.ps.colclip_hw, p.dss.date,
				p.IsRTFeedbackLoop(), p.IsTestingAndSamplingDepth(),
				p.rt ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_DONT_CARE,
				p.ds ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_DONT_CARE),
			0);
	}

	AddFeedbackLoopState(gpb, p.IsRTFeedbackLoop(), p.IsTestingAndSamplingDepth(), p.raster_order);

	gpb.SetPrimitiveTopology(topology_lookup[p.topology]);
	gpb.SetRasterizationState(VK_POLYGON_MODE_FILL, VK_CULL_MODE_NONE, VK_FRONT_FACE_CLOCKWISE);
	// A line-rule quad carries the line's depth unclamped to its edges, which can lie past the
	// line's ends and outside the depth range. Clipping there could cut a lit end pixel; the clamp
	// leaves every pixel inside the line where interpolation puts it.
	if (p.vs.expand == GSHWDrawConfig::VSExpand::LineRule)
		gpb.SetDepthClamp(true);
	if (m_optional_extensions.vk_ext_line_rasterization &&
		p.topology == static_cast<u8>(GSHWDrawConfig::Topology::Line))
	{
		gpb.SetLineRasterizationMode(VK_LINE_RASTERIZATION_MODE_BRESENHAM_EXT);
	}
	AddCachedDynamicState(gpb);

	// Shaders
	gpb.SetVertexShader(vs);
	gpb.SetFragmentShader(fs);

	// IA
	if (p.vs.expand == GSHWDrawConfig::VSExpand::None)
		AddVertexLayout(gpb);

	// DepthStencil
	SetDepthTest(gpb, p.dss);
	if (p.dss.date)
	{
		const VkStencilOpState sos{VK_STENCIL_OP_KEEP, p.dss.date_one ? VK_STENCIL_OP_ZERO : VK_STENCIL_OP_KEEP,
			VK_STENCIL_OP_KEEP, VK_COMPARE_OP_EQUAL, 1u, 1u, 1u};
		gpb.SetStencilState(true, sos, sos);
	}
	else if (p.stencil_counter)
	{
		// GSStencilCounter.h: the count of the primitives that pass the depth test, wrapping both ways.
		const VkStencilOp op =
			(p.stencil_counter == 1) ? VK_STENCIL_OP_INCREMENT_AND_WRAP : VK_STENCIL_OP_DECREMENT_AND_WRAP;
		const VkStencilOpState sos{VK_STENCIL_OP_KEEP, op, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_ALWAYS, 0xFFu, 0xFFu, 0u};
		gpb.SetStencilState(true, sos, sos);
	}
	else if (p.dss.alpha_bit_stencil)
	{
		// GSAlphaBitLogicOp: a mark keeps the shared DATE copy true by writing it where the depth test
		// passes, which is exactly where its logic op writes the bit.
		const VkStencilOpState sos{VK_STENCIL_OP_KEEP, VK_STENCIL_OP_REPLACE, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_ALWAYS,
			1u, 1u, (p.dss.alpha_bit_stencil == 2) ? 1u : 0u};
		gpb.SetStencilState(true, sos, sos);
	}

	// Blending
	if (IsDATEModePrimIDInit(p.ps.date))
	{
		// image DATE prepass
		gpb.SetBlendAttachment(0, true, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ZERO, VK_BLEND_OP_MIN, VK_BLEND_FACTOR_ONE,
			VK_BLEND_FACTOR_ZERO, VK_BLEND_OP_ADD, VK_COLOR_COMPONENT_R_BIT);
	}
	else if (p.cms.logic_op != GSAlphaBitLogicOp::Off)
	{
		// GSAlphaBitLogicOp: blending off, alpha written alone, and the logic op combines the
		// shader's 0x80 with the stored alpha.
		gpb.SetBlendAttachment(0, false, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ZERO, VK_BLEND_OP_ADD,
			VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ZERO, VK_BLEND_OP_ADD, p.cms.wrgba);
		gpb.SetLogicOp(true, (p.cms.logic_op == GSAlphaBitLogicOp::SetBit) ? VK_LOGIC_OP_OR : VK_LOGIC_OP_AND_INVERTED);
	}
	else if (pbs.enable)
	{
		// clang-format off
		static constexpr std::array<VkBlendFactor, 16> vk_blend_factors = { {
			VK_BLEND_FACTOR_SRC_COLOR, VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR, VK_BLEND_FACTOR_DST_COLOR, VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR,
			VK_BLEND_FACTOR_SRC1_COLOR, VK_BLEND_FACTOR_ONE_MINUS_SRC1_COLOR, VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
			VK_BLEND_FACTOR_DST_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA, VK_BLEND_FACTOR_SRC1_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA,
			VK_BLEND_FACTOR_CONSTANT_COLOR, VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ZERO
		}};
		static constexpr std::array<VkBlendOp, 3> vk_blend_ops = {{
				VK_BLEND_OP_ADD, VK_BLEND_OP_SUBTRACT, VK_BLEND_OP_REVERSE_SUBTRACT
		}};
		// clang-format on

		gpb.SetBlendAttachment(0, true, vk_blend_factors[pbs.src_factor], vk_blend_factors[pbs.dst_factor],
			vk_blend_ops[pbs.op], vk_blend_factors[pbs.src_factor_alpha], vk_blend_factors[pbs.dst_factor_alpha],
			VK_BLEND_OP_ADD, p.cms.wrgba);
	}
	else if (m_broken_colormask_with_depth && (p.cms.wrgba & 0x7u) == 0 &&
			 (p.dss.ztst != ZTST_ALWAYS || p.dss.zwe))
	{
		// Adreno colorWriteMask-with-depthtest bug (PPSSPP #10421): with a depth test
		// active the pipeline write mask is ignored, so a masked-RGB draw (FBMASK RGB=off)
		// would wrongly write colour. Only alpha can differ here (RGB is fully masked),
		// which Vulkan blend CAN express: open the write mask so the broken HW mask can't
		// misfire, keep old RGB via (src=ZERO,dst=ONE), gate alpha on wa. Arbitrary
		// per-channel RGB masks are not emulable this way (would corrupt), so they fall
		// through to the normal path below.
		const bool write_alpha = (p.cms.wrgba & 0x8u) != 0;
		gpb.SetBlendAttachment(0, true,
			VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_ONE, VK_BLEND_OP_ADD,
			write_alpha ? VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_ZERO,
			write_alpha ? VK_BLEND_FACTOR_ZERO : VK_BLEND_FACTOR_ONE,
			VK_BLEND_OP_ADD, 0xFu);
	}
	else
	{
		gpb.SetBlendAttachment(0, false, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ZERO, VK_BLEND_OP_ADD,
			VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ZERO, VK_BLEND_OP_ADD, p.cms.wrgba);
	}

	// Marked dirty after the create, not before: a precompile worker's create can straddle a flush
	// on the GS thread, and a flag set before it would be cleared by that flush and the new entry
	// never written.
	VkPipeline pipeline = gpb.Create(m_device, g_vulkan_shader_cache->GetPipelineCache(false));
	g_vulkan_shader_cache->GetPipelineCache(true);
	if (pipeline)
	{
		Vulkan::SetObjectName(
			m_device, pipeline, "TFX Pipeline %08X/%016" PRIX64 "_%016" PRIX64, p.vs.key, p.ps.key_hi, p.ps.key_lo);
	}

	return pipeline;
}

VkPipeline GSDeviceVK::GetTFXPipeline(const PipelineSelector& p)
{
	if (m_last_tfx_pipeline != VK_NULL_HANDLE && p == m_last_tfx_selector)
		return m_last_tfx_pipeline;

	// A line-rule quad covers the line's whole box; only the pixel program's rule keeps it to the
	// line's pixels.
	pxAssertMsg(p.vs.expand != GSHWDrawConfig::VSExpand::LineRule || p.ps.line_rule,
		"LineRule quads bound without the pixel program's line rule");

	const auto it = m_tfx_pipelines.find(p);
	if (it != m_tfx_pipelines.end())
	{
		m_last_tfx_selector = p;
		m_last_tfx_pipeline = it->second;
		return it->second;
	}

	// A cache miss compiles SYNCHRONOUSLY on the GS thread, freezing the picture for as long as the
	// driver takes. Normally invisible (a few ms, spread out), but fast-forward runs through content
	// at 4x+ and hits a burst of new variants at once — which is the other half of "turn fast-forward
	// off and it hangs for a few seconds". Timed so the stall is measurable instead of inferred;
	// only slow compiles are logged, so this costs nothing in the common case.
	GSCompileStats::Add(GSCompileStats::TFXPipelineMisses, 1);
	const GSCompileStats::ScopedTimer stall_timer(GSCompileStats::GSThreadStallNs);

	if (!m_precompile_jobs.empty())
	{
		if (const std::optional<VkPipeline> precompiled = TakePrecompiledTFXPipeline(p))
		{
			m_tfx_pipelines.emplace(p, *precompiled);
			RecordTFXPipelineKey(p);
			return *precompiled;
		}
	}

	const Common::Timer::Value tfx_compile_start = Common::Timer::GetCurrentValue();
	VkPipeline pipeline = CreateTFXPipeline(p);
	const double tfx_compile_ms =
		Common::Timer::ConvertValueToMilliseconds(Common::Timer::GetCurrentValue() - tfx_compile_start);
	if (tfx_compile_ms >= 20.0)
		Console.Warning("@@ANDROID_TFXCOMPILE@@ %.1f ms for one pipeline", tfx_compile_ms);
	m_tfx_pipelines.emplace(p, pipeline);
	if (pipeline != VK_NULL_HANDLE)
		RecordTFXPipelineKey(p);

	// The pipeline cache reaches the disk from the shader cache's background writer, about once a
	// minute while it changes: never from here.
	return pipeline;
}

namespace
{
	/// The key list's entries: a pipeline key with the last session that drew with it (a u32), and
	/// the number of the latest session (under an empty key).
	static constexpr u16 KEY_TYPE_PIPELINE = 1;
	static constexpr u16 KEY_TYPE_SESSION = 2;

	/// Keys drawn with in this many of the game's most recent sessions are built ahead of use; older
	/// ones stay in the list but cost no memory. A key not drawn with in KEEP_SESSIONS is dropped.
	static constexpr u32 PRECOMPILE_SESSIONS = 4;
	static constexpr u32 KEEP_SESSIONS = 32;

	/// Pipelines built ahead of use, in the order the game first used them.
	static size_t GetMaxPrecompiledTFXPipelines()
	{
		static constexpr u64 GB = 1024ull * 1024 * 1024;
		return (GetPhysicalMemory() >= 6 * GB) ? 2048 : 768;
	}

} // namespace

bool GSDeviceVK::IsLoadableTFXKey(const PipelineSelector& p)
{
	// The bytes after the last member are padding, zero in every selector a draw builds.
	static constexpr size_t USED_BYTES = sizeof(GSHWDrawConfig::PSSelector) + sizeof(u32) +
										 sizeof(GSHWDrawConfig::BlendState) + sizeof(GSHWDrawConfig::VSSelector) +
										 sizeof(GSHWDrawConfig::DepthStencilSelector) +
										 sizeof(GSHWDrawConfig::ColorMaskSelector);
	static_assert(USED_BYTES < sizeof(PipelineSelector));
	u8 tail[sizeof(PipelineSelector) - USED_BYTES];
	std::memcpy(tail, reinterpret_cast<const u8*>(&p) + USED_BYTES, sizeof(tail));
	if (std::any_of(std::begin(tail), std::end(tail), [](u8 b) { return b != 0; }))
		return false;

	// The flag word holds topology (2 bits), rt, ds, line_width, feedback_loop_flags (3), raster_order,
	// stencil_counter (2) and TFX_KEY_DS_STENCIL: twelve bits, and stencil_counter goes to 2. The vertex selector uses
	// nine bits.
	return p.topology <= static_cast<u32>(GSHWDrawConfig::Topology::Triangle) && (p.key >> 12) == 0 &&
		   p.stencil_counter <= 2 && (p.vs.key >> 9) == 0 && p.bs.op <= GSDevice::OP_REV_SUBTRACT &&
		   p.vs.expand <= GSHWDrawConfig::VSExpand::LineRule && p.dss._free == 0 &&
		   p.cms._free == 0 && p.ps.atst <= GSShader::PS_ATST::NOTEQUAL && p.ps.afail <= GSShader::PS_AFAIL::RGB_ONLY_SW_Z &&
		   p.ps.rov_depth <= GSShader::PS_ROV_DEPTH::READ_ONLY &&
		   p.ps.blend_hw <= static_cast<u32>(HWBlendType::INV_SRC_DST_BLEND_HALF);
}

std::string GSDeviceVK::GetTFXPipelineKeyFingerprint() const
{
	// The driver version is left out on purpose: an update keeps the key list. So is the shader
	// source: a key names a draw state, and when the shaders change the list is what lets the new ones
	// be built ahead of the draws. Anything that changes which pipeline a key describes on this device
	// -- features, workaround rules, attachment formats, the shader header -- is in.
	std::stringstream ss;
	ss << m_device_properties.vendorID << ' ' << m_device_properties.deviceID << ' '
	   << static_cast<u32>(m_device_driver_properties.driverID) << ' '
	   << sizeof(PipelineSelector) << ' ' << m_features.framebuffer_fetch << m_features.depth_feedback
	   << m_features.provoking_vertex_last << m_features.texture_barrier << m_features.rov
	   << m_features.primitive_id << m_features.vs_expand << m_optional_extensions.vk_ext_line_rasterization
	   << m_optional_extensions.vk_ext_roaa_depth << UseFeedbackLoopLayout() << m_declare_loop_per_draw
	   << m_broken_colormask_with_depth << ' ';
	for (const GSTexture::Format fmt : {GSTexture::Format::Color, GSTexture::Format::ColorHQ,
			 GSTexture::Format::ColorHDR, GSTexture::Format::ColorClip, GSTexture::Format::DepthStencil,
			 GSTexture::Format::PrimID})
	{
		ss << static_cast<u32>(LookupNativeFormat(fmt)) << ' ';
	}
	AddShaderHeader(ss);
	return ss.str();
}

void GSDeviceVK::SetGameIdentity(const std::string& serial, u32 crc)
{
	StopPipelinePrecompile();

	if (!g_vulkan_shader_cache)
		return;
	g_vulkan_shader_cache->SetGame(serial, crc);
	if (!GSConfig.PrecompilePipelines || GSConfig.DisableShaderCache || serial.empty())
		return;

	// What a key means is defined by the selector layout (GSCacheFile::GetTfxKeyLayoutId, a hash of the
	// selector definitions alone): a list written under another layout could name pipelines no draw of
	// this build produces, or ones that do not compile. The rest of the build is not in: a key names a
	// draw state, so a list survives the builds that change how its pipelines are made, and after one
	// that changed the shaders, the list is what builds the new ones on worker threads at the game's
	// next start instead of on the GS thread at each first draw. It was the whole build identity, which
	// changes with any GS source, so every app update lost every game's list. The device configuration
	// is in the file name as well, so a switch of driver family or of a covered setting keeps both
	// lists; the driver version is not, so a driver update keeps the list too.
	const std::string fingerprint = GetTFXPipelineKeyFingerprint();
	const std::string& layout_id = GSCacheFile::GetTfxKeyLayoutId();
	GSCacheFile::Stamp stamp;
	stamp.Add("key_layout", layout_id);
	stamp.Add("device", fingerprint);
	const std::string stem = fmt::format("vk_keys{}_{}_{}", GSConfig.UseDebugDevice ? "_debug" : "",
		GSCacheFile::ShortName(GSCacheFile::Hash128(fingerprint.data(), fingerprint.size())),
		GSCacheFile::ShortName(GSCacheFile::Hash128(layout_id.data(), layout_id.size())));
	m_tfx_key_pack = g_vulkan_shader_cache->OpenGamePack(serial, crc, "vk_keys", stem, GSCacheFile::KIND_VK_PIPELINE_KEYS, stamp);
	if (!m_tfx_key_pack)
		return;

	u32 session = 1;
	if (std::vector<u8> value; m_tfx_key_pack->Get(KEY_TYPE_SESSION, nullptr, 0, &value) && value.size() == sizeof(u32))
	{
		std::memcpy(&session, value.data(), sizeof(session));
		session++;
	}
	m_tfx_key_session = session;
	m_tfx_key_pack->Put(KEY_TYPE_SESSION, nullptr, 0, &session, sizeof(session));

	// What the last sessions recorded, in the order the game first drew with them. What has gone
	// stale is dropped from the list.
	struct RecordedKey
	{
		PipelineSelector key;
		u32 last_session;
	};
	std::vector<RecordedKey> records;
	std::vector<PipelineSelector> stale;
	m_tfx_key_pack->ForEach(KEY_TYPE_PIPELINE, [&](const u8* key, u32 key_size, const std::vector<u8>& value, u32) {
		if (key_size != sizeof(PipelineSelector) || value.size() != sizeof(u32))
			return;
		RecordedKey rec;
		std::memcpy(&rec.key, key, sizeof(rec.key));
		std::memcpy(&rec.last_session, value.data(), sizeof(rec.last_session));
		if (rec.last_session >= session || session - rec.last_session > KEEP_SESSIONS || !IsLoadableTFXKey(rec.key))
			stale.push_back(rec.key);
		else
			records.push_back(rec);
	});
	for (const PipelineSelector& key : stale)
		m_tfx_key_pack->Erase(KEY_TYPE_PIPELINE, &key, sizeof(key));

	const size_t max_jobs = GetMaxPrecompiledTFXPipelines();
	for (const RecordedKey& rec : records)
	{
		if (m_precompile_jobs.size() >= max_jobs)
			break;
		if (session - rec.last_session > PRECOMPILE_SESSIONS || m_tfx_pipelines.find(rec.key) != m_tfx_pipelines.end())
			continue;
		TFXPrecompileJob job;
		job.pipeline = std::make_shared<VkPipeline>(VK_NULL_HANDLE);
		job.ticket = m_compile_queue.Submit(GSCompileQueue::Priority::Ahead,
			[this, key = rec.key, out = job.pipeline]() {
				*out = CreateTFXPipeline(key);
				if (GSShaderCompileIndicator::t_background)
					GSCompileStats::Add(GSCompileStats::PrecompileBuilt, 1);
			});
		m_precompile_jobs.emplace(rec.key, std::move(job));
	}

	if (!m_precompile_jobs.empty())
	{
		INFO_LOG("Vulkan: building {} of {} recorded pipelines for {} (session {}) on the compile queue",
			m_precompile_jobs.size(), records.size(), serial, session);
	}
}

void GSDeviceVK::PrepareShaderCacheClear()
{
	// Joins the workers and closes the key list; recording resumes at the next game change.
	StopPipelinePrecompile();
	// The driver's cache would otherwise be written back, cleared files and all, at the next flush.
	if (g_vulkan_shader_cache)
		g_vulkan_shader_cache->ResetPipelineCache();
}

std::optional<VkPipeline> GSDeviceVK::TakePrecompiledTFXPipeline(const PipelineSelector& p)
{
	const auto it = m_precompile_jobs.find(p);
	if (it == m_precompile_jobs.end())
		return std::nullopt;

	// Built here if no worker had started it: no slower than waiting behind the queue for one.
	const Common::Timer::Value wait_start = Common::Timer::GetCurrentValue();
	const u64 waited_ns = m_compile_queue.Finish(it->second.ticket);
	if (waited_ns > 0)
	{
		GSShaderCompileIndicator::OnCompileDone(waited_ns, wait_start);
		GSCompileStats::Add(GSCompileStats::PrecompileWaits, 1);
		GSCompileStats::Add(GSCompileStats::PrecompileWaitNs, waited_ns);
	}
	const VkPipeline pipeline = *it->second.pipeline;
	m_precompile_jobs.erase(it);

	// A worker's failure may be one the GS thread would not have had (memory pressure from several
	// compiles at once), so it gets its own attempt rather than a permanent null for the session.
	if (pipeline == VK_NULL_HANDLE)
		return std::nullopt;
	return pipeline;
}

void GSDeviceVK::StopPipelinePrecompile()
{
	// A job no worker has started never runs; one a worker has is waited for.
	for (const auto& [key, job] : m_precompile_jobs)
	{
		if (!m_compile_queue.Cancel(job.ticket))
			m_compile_queue.Finish(job.ticket);
	}

	// Built and not drawn with this session. Never bound, so no command buffer holds them and they
	// can go now rather than occupy driver memory until the device closes.
	for (const auto& [key, job] : m_precompile_jobs)
	{
		if (*job.pipeline != VK_NULL_HANDLE)
			vkDestroyPipeline(m_device, *job.pipeline, nullptr);
	}
	m_precompile_jobs.clear();

	// Written once more by the cache's writer, then let go.
	if (m_tfx_key_pack && g_vulkan_shader_cache)
		g_vulkan_shader_cache->ReleasePack(std::move(m_tfx_key_pack));
	m_tfx_key_pack.reset();
}

void GSDeviceVK::RecordTFXPipelineKey(const PipelineSelector& p)
{
	// RAM only; the pack leaves an entry that already holds this session alone. The key is stored
	// byte for byte, padding included: the maps compare selectors with memcmp, and a key read back
	// with other padding would never match a draw.
	if (m_tfx_key_pack)
		m_tfx_key_pack->Put(KEY_TYPE_PIPELINE, &p, sizeof(p), &m_tfx_key_session, sizeof(m_tfx_key_session));
}

bool GSDeviceVK::BindDrawPipeline(const PipelineSelector& p)
{
	VkPipeline pipeline = GetTFXPipeline(p);
	if (pipeline == VK_NULL_HANDLE)
		return false;

	SetPipeline(pipeline);
	NoteRunPipeline(p);

	if (!ApplyTFXState())
		return false;

	return true;
}

// Whether the next TFX draw can join the driver's run, from its pipeline selector: no vertex expansion (those
// draws take push constants), no storage-image slots, and the sampled slots the fragment shader declares
// (tfx.glsl: Texture and Palette under NEEDS_TEX, RtSampler and DepthSampler under the feedback conditions,
// PrimMinTexture under PS_DATE). The driver writes each slot as the texture set layout declares it, so on Mali
// the feedback reads go to the run as input attachments.
bool GSDeviceVK::RunGroupFits(const PipelineSelector& p, u32& mask) const
{
	if (!m_cmd_draw_run || !m_use_push_descriptors ||
		p.vs.expand != GSHWDrawConfig::VSExpand::None || p.ps.HasColorROV() || p.ps.HasDepthROV())
		return false;
	// A draw that declares its feedback loop after its pipeline bind (DeclareDrawFeedbackLoop) records that call
	// between its state and its draw, which would give the group back to the ordinary calls after it was built.
	if (m_declare_loop_per_draw && (p.IsRTFeedbackLoop() || p.IsTestingAndSamplingDepth()))
		return false;
	mask = 0;
	if (p.ps.tfx != 4)
		mask |= (1u << TFX_TEXTURE_TEXTURE) | (1u << TFX_TEXTURE_PALETTE);
	if (p.ps.IsFeedbackLoopRT() || p.IsRTFeedbackLoop())
		mask |= (1u << TFX_TEXTURE_RT);
	if (p.ps.date > 0)
		mask |= (1u << TFX_TEXTURE_PRIMID);
	if (p.ps.IsFeedbackLoopDepth() || p.IsTestingAndSamplingDepth())
		mask |= (1u << TFX_TEXTURE_DEPTH);
	return true;
}

void GSDeviceVK::NoteRunPipeline(const PipelineSelector& p)
{
	m_run_want = RunGroupFits(p, m_run_want_mask);
}

void GSDeviceVK::AppendRunGroup(VkPipeline pipeline, u32 mask, GSTextureVK* const* textures, VkSampler sampler,
	VkDescriptorSet set0, const u32* dyn_offsets, u32 first_index, u32 index_count, s32 vertex_offset, u8 blend_constant,
	const GSVector4i& scissor, u32 ordinary_flags)
{
	if (!m_run_groups.empty() && set0 != m_run_set0)
		FlushRun();
	m_run_set0 = set0;
	u32 state = static_cast<u32>(m_run_states.size());
	for (u32 i = state, seen = 0; i > 0 && seen < 8; i--, seen++)
	{
		if (m_run_states[i - 1].pipeline == pipeline && m_run_states[i - 1].tex_mask == mask)
		{
			state = i - 1;
			break;
		}
	}
	if (state == m_run_states.size())
		m_run_states.push_back({pipeline, mask, 0});

	DrawRunGroup& g = m_run_groups.emplace_back();
	g.state = state;
	g.tex_first = static_cast<u32>(m_run_textures.size());
	for (u32 bits = mask; bits != 0; bits &= bits - 1)
	{
		const u32 b = static_cast<u32>(std::countr_zero(bits));
		m_run_textures.push_back({textures[b]->GetView(), b == TFX_TEXTURE_TEXTURE ? sampler : VK_NULL_HANDLE});
		m_run_texture_objs.push_back(textures[b]);
	}
	m_run_group_flags.push_back(ordinary_flags);
	g.first_index = first_index;
	g.index_count = index_count;
	g.vertex_offset = vertex_offset;
	g.dyn_offset[0] = dyn_offsets[0];
	g.dyn_offset[1] = dyn_offsets[1];
	g.blend_constant = static_cast<float>(blend_constant) / 128.0f;
	g.scissor = {{scissor.x, scissor.y}, {static_cast<u32>(scissor.width()), static_cast<u32>(scissor.height())}};
	if (m_run_groups.size() >= DRAW_RUN_MAX_GROUPS)
		FlushRun();
}

// One group written by ApplyTFXState, through the ordinary calls it owed when its state was taken. It pushes the
// texture bindings `textures_owed` gives it (GSShortRunTextures.h).
void GSDeviceVK::EmitRunGroupOrdinary(u32 i, VkCommandBuffer cmdbuf, GSShortRunTextures& textures_owed)
{
	const DrawRunGroup& g = m_run_groups[i];
	const DrawRunState& s = m_run_states[g.state];
	const u32 flags = m_run_group_flags[i];
	if (flags & DIRTY_FLAG_TFX_UBO)
	{
		vkCmdBindDescriptorSets(cmdbuf, VK_PIPELINE_BIND_POINT_GRAPHICS, m_tfx_pipeline_layout, 0, 1, &m_run_set0,
			NUM_TFX_DYNAMIC_OFFSETS, g.dyn_offset);
	}
	const u32 push = textures_owed.Push(flags & DIRTY_FLAG_TFX_TEXTURES, s.tex_mask);
	if (push)
	{
		// Only the pushed bindings are read; the group's textures are in binding order, one for each bit of tex_mask.
		std::array<GSTextureVK*, NUM_TFX_TEXTURES> textures{};
		VkSampler sampler = VK_NULL_HANDLE;
		for (u32 bits = push; bits != 0; bits &= bits - 1)
		{
			const u32 b = static_cast<u32>(std::countr_zero(bits));
			const u32 k = g.tex_first + static_cast<u32>(std::popcount(s.tex_mask & ((1u << b) - 1)));
			textures[b] = m_run_texture_objs[k];
			if (b == TFX_TEXTURE_TEXTURE)
				sampler = m_run_textures[k].sampler;
		}
		Vulkan::DescriptorSetUpdateBuilder dsub;
		AddTFXTextureWrites(dsub, VK_NULL_HANDLE, textures, sampler, push);
		dsub.PushUpdate(cmdbuf, VK_PIPELINE_BIND_POINT_GRAPHICS, m_tfx_pipeline_layout, TFX_DESCRIPTOR_SET_TEXTURES);
	}
	if (flags & DIRTY_FLAG_PIPELINE)
		vkCmdBindPipeline(cmdbuf, VK_PIPELINE_BIND_POINT_GRAPHICS, s.pipeline);
	if (flags & DIRTY_FLAG_SCISSOR)
		vkCmdSetScissor(cmdbuf, 0, 1, &g.scissor);
	if (flags & DIRTY_FLAG_BLEND_CONSTANTS)
	{
		const GSVector4 col(g.blend_constant);
		vkCmdSetBlendConstants(cmdbuf, col.v);
	}
	vkCmdDrawIndexed(cmdbuf, g.index_count, 1, g.first_index, g.vertex_offset, 0);
}

// The binding numbers and texture flags GSShortRunTextures and its tests use are these.
static_assert(GSShortRunTextures::TEXTURE == GSDeviceVK::TFX_TEXTURE_TEXTURE &&
			  GSShortRunTextures::PALETTE == GSDeviceVK::TFX_TEXTURE_PALETTE &&
			  GSShortRunTextures::RT == GSDeviceVK::TFX_TEXTURE_RT &&
			  GSShortRunTextures::PRIMID == GSDeviceVK::TFX_TEXTURE_PRIMID &&
			  GSShortRunTextures::DEPTH == GSDeviceVK::TFX_TEXTURE_DEPTH &&
			  GSShortRunTextures::RT_ROV == GSDeviceVK::TFX_TEXTURE_RT_ROV &&
			  GSShortRunTextures::DEPTH_ROV == GSDeviceVK::TFX_TEXTURE_DEPTH_ROV &&
			  GSShortRunTextures::BINDINGS == GSDeviceVK::NUM_TFX_TEXTURES);

// Records the waiting groups: a run of one or two groups with the ordinary calls, a longer one through the driver's
// run entry. A group whose draw has not come yet (something used the command buffer between ApplyTFXState and the
// draw) gives its state to the ordinary calls instead.
//
// This usually runs inside the next draw's ApplyTFXState, after that draw has read its flags. So when it returns, set 1
// holds m_tfx_textures and m_tfx_sampler for every binding whose flag is clear, without the next draw's help: what the
// groups left unknown is pushed here (GSShortRunTextures.h).
void GSDeviceVK::FlushRun()
{
	static_assert(DIRTY_FLAG_TFX_TEXTURE_0 == 1u && DIRTY_FLAG_TFX_TEXTURES == GSShortRunTextures::ALL);
	const VkCommandBuffer cmdbuf = m_current_command_buffer;
	u32 pushed = 0;
	if (!m_run_groups.empty())
	{
		// Only a push-descriptor device takes groups (RunGroupFits).
		pxAssert(m_use_push_descriptors);
		if (m_run_groups.size() < DRAW_RUN_MIN_GROUPS &&
			std::find(m_run_group_flags.begin(), m_run_group_flags.end(), ~0u) == m_run_group_flags.end())
		{
			GSShortRunTextures owed;
			for (u32 i = 0; i < m_run_groups.size(); i++)
				EmitRunGroupOrdinary(i, cmdbuf, owed);
			pushed = owed.Finish();
		}
		else
		{
			DrawRun run;
			run.size = sizeof(run);
			run.abi = DRAW_RUN_ABI;
			run.group_count = static_cast<u32>(m_run_groups.size());
			run.reserved = 0;
			run.layout = m_tfx_pipeline_layout;
			run.set0 = m_run_set0;
			run.states = m_run_states.data();
			run.groups = m_run_groups.data();
			run.textures = m_run_textures.data();
			m_cmd_draw_run(cmdbuf, &run);
			// The entry leaves the last group's pipeline, scissor, blend constants and set 0 bound, which is what this
			// device's cached state and the held twins' bind record already say. Set 1 is unknown.
			pushed = GSShortRunTextures::AfterEntry();
		}
		m_run_states.clear();
		m_run_groups.clear();
		m_run_textures.clear();
		m_run_texture_objs.clear();
		m_run_group_flags.clear();
		m_raw_binds.Forget(GSRawBindCache::TEXTURES);
		if (pushed)
		{
			Vulkan::DescriptorSetUpdateBuilder dsub;
			AddTFXTextureWrites(dsub, VK_NULL_HANDLE, m_tfx_textures, m_tfx_sampler, pushed);
			dsub.PushUpdate(cmdbuf, VK_PIPELINE_BIND_POINT_GRAPHICS, m_tfx_pipeline_layout, TFX_DESCRIPTOR_SET_TEXTURES);
		}
	}
	if (m_run_group_open)
	{
		m_run_group_open = false;
		EmitTFXState(m_run_open_flags & ~pushed, cmdbuf);
	}
}

void GSDeviceVK::InitializeState()
{
	m_current_framebuffer = VK_NULL_HANDLE;
	m_current_render_pass = VK_NULL_HANDLE;

	for (u32 i = 0; i < NUM_TFX_TEXTURES; i++)
		m_tfx_textures[i] = m_null_texture.get();

	m_utility_texture = m_null_texture.get();

	m_point_sampler = GetSampler(GSHWDrawConfig::SamplerSelector::Point());
	if (m_point_sampler)
		Vulkan::SetObjectName(m_device, m_point_sampler, "Point sampler");
	m_linear_sampler = GetSampler(GSHWDrawConfig::SamplerSelector::Linear());
	if (m_linear_sampler)
		Vulkan::SetObjectName(m_device, m_linear_sampler, "Linear sampler");

	m_tfx_sampler_sel = GSHWDrawConfig::SamplerSelector::Point().key;
	m_tfx_sampler = m_point_sampler;

	InvalidateCachedState();
	SetInitialState(m_current_command_buffer);
}

bool GSDeviceVK::CreatePersistentDescriptorSets()
{
	m_tfx_ubo_descriptor_set = CreateTFXUBODescriptorSet();
	return (m_tfx_ubo_descriptor_set != VK_NULL_HANDLE);
}

VkDescriptorSet GSDeviceVK::CreateTFXUBODescriptorSet()
{
	const VkDevice dev = m_device;
	Vulkan::DescriptorSetUpdateBuilder dsub;

	const VkDescriptorSet set = AllocatePersistentDescriptorSet(m_tfx_ubo_ds_layout);
	if (set == VK_NULL_HANDLE)
		return VK_NULL_HANDLE;
	dsub.AddBufferDescriptorWrite(set, 0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,
		m_vertex_uniform_stream_buffer.GetBuffer(), 0, sizeof(GSHWDrawConfig::VSConstantBuffer));
	dsub.AddBufferDescriptorWrite(set, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,
		m_fragment_uniform_stream_buffer.GetBuffer(), 0, sizeof(GSHWDrawConfig::PSConstantBuffer));
	if (m_features.vs_expand)
	{
		dsub.AddBufferDescriptorWrite(set, 2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
			m_vertex_stream_buffer.GetBuffer(), 0, m_vertex_stream_buffer.GetCurrentSize());
	}
	if (m_features.aa1)
	{
		dsub.AddBufferDescriptorWrite(set, 3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
			m_expand_index_stream_buffer.GetBuffer(), 0, INDEX_BUFFER_SIZE);
	}
	dsub.Update(dev);
	Vulkan::SetObjectName(dev, set, "Persistent TFX UBO set");
	return set;
}

void GSDeviceVK::OnStreamRingReplaced(const VKStreamBuffer& ring)
{
	// Each texture upload names the ring's buffer when it is recorded and nothing binds it, so a
	// grown texture ring needs nothing redone. Only the vertex ring is bound.
	if (&ring == &m_texture_stream_buffer)
		return;
	pxAssert(&ring == &m_vertex_stream_buffer);

	// Draws already recorded keep the old buffer, which retires with this command buffer. Later
	// draws, in this command buffer and every one after it, bind the new one. The groups waiting for
	// the driver's run entry draw from the vertex buffer bound when they are recorded, and their
	// vertex offsets are in the old buffer, so they are recorded first, with the old buffer bound.
	SetInitialState(GetCurrentCommandBuffer());

	if (m_features.vs_expand)
	{
		// The persistent set is in use by recorded and in-flight command buffers, so it cannot be
		// rewritten in place: build a new one and free the old one when this command buffer retires.
		const VkDescriptorSet old_set = m_tfx_ubo_descriptor_set;
		m_tfx_ubo_descriptor_set = CreateTFXUBODescriptorSet();
		if (m_tfx_ubo_descriptor_set == VK_NULL_HANDLE)
			pxFailRel("Failed to allocate the TFX UBO descriptor set for the grown vertex ring");
		m_frame_resources[m_current_frame].cleanup_resources.push_back(
			[this, old_set]() { FreePersistentDescriptorSet(old_set); });
		m_dirty_flags |= DIRTY_FLAG_TFX_UBO;
	}
}

GSDeviceVK::WaitType GSDeviceVK::GetWaitType(bool wait, bool spin)
{
	if (!wait)
		return WaitType::None;
	if (spin)
		return WaitType::Spin;
	else
		return WaitType::Sleep;
}

void GSDeviceVK::ExecuteCommandBuffer(bool wait_for_completion)
{
	EndRenderPass();
	ExecuteCommandBuffer(GetWaitType(wait_for_completion, GSConfig.HWSpinCPUForReadbacks));
}

void GSDeviceVK::ExecuteCommandBuffer(bool wait_for_completion, const char* reason, ...)
{
	std::va_list ap;
	va_start(ap, reason);
	const std::string reason_str(StringUtil::StdStringFromFormatV(reason, ap));
	va_end(ap);

	Console.Warning("VK: Executing command buffer due to '%s'", reason_str.c_str());
	ExecuteCommandBuffer(wait_for_completion);
}

void GSDeviceVK::ExecuteCommandBufferAndRestartRenderPass(bool wait_for_completion, const char* reason)
{
	if (reason)
		Console.Warning("VK: Executing command buffer due to '%s'", reason);

	const VkRenderPass render_pass = m_current_render_pass;
	const GSVector4i render_pass_area = m_current_render_pass_area;
	const GSVector4i scissor = m_scissor;
	GSTexture* const current_rt = m_current_render_target;
	GSTexture* const current_ds = m_current_depth_target;
	const FeedbackLoopFlag current_feedback_loop = m_current_framebuffer_feedback_loop;
	// Callers restart in the middle of a draw whose textures are already bound, then re-apply its
	// state. Moving to the next command buffer resets every texture slot to the null texture, which
	// would draw the rest of that draw untextured, so carry the bindings across. They stay valid:
	// a texture unbinds itself when destroyed.
	const std::array<GSTextureVK*, NUM_TFX_TEXTURES> tfx_textures = m_tfx_textures;
	const GSTextureVK* const utility_texture = m_utility_texture;

	EndRenderPass();
	ExecuteCommandBuffer(GetWaitType(wait_for_completion, GSConfig.HWSpinCPUForReadbacks));

	m_tfx_textures = tfx_textures;
	m_utility_texture = utility_texture;
	for (GSTextureVK* const tex : tfx_textures)
		tex->SetUseFenceCounter(GetCurrentFenceCounter());
	const_cast<GSTextureVK*>(utility_texture)->SetUseFenceCounter(GetCurrentFenceCounter());

	if (render_pass != VK_NULL_HANDLE)
	{
		// rebind framebuffer
		OMSetRenderTargets(current_rt, current_ds, scissor, current_feedback_loop);

		// restart render pass
		BeginRenderPass(GetRenderPassForRestarting(render_pass), render_pass_area);
	}

	// Push constants are command-buffer state. Utility draws often upload them before reserving their
	// vertices, so a stream-buffer rollover can happen after the upload — restore the cached block so
	// strict mobile drivers don't draw post-process/interlace with stale coordinates. From EmuCoreX.
	if (m_utility_push_constants_size > 0)
	{
		vkCmdPushConstants(GetCurrentCommandBuffer(), m_utility_pipeline_layout,
			VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
			m_utility_push_constants_size, m_utility_push_constants.data());
	}
}

void GSDeviceVK::ExecuteCommandBufferAndRestartPresent(bool wait_for_completion, const char* reason, ...)
{
	std::va_list ap;
	va_start(ap, reason);
	const std::string reason_str(StringUtil::StdStringFromFormatV(reason, ap));
	va_end(ap);

	Console.Warning("VK: Executing command buffer due to '%s'", reason_str.c_str());

	pxAssert(m_is_presenting);
	// A draw interrupted here has bound its texture, and moving to the next command buffer resets it, as in
	// ExecuteCommandBufferAndRestartRenderPass.
	const GSTextureVK* const utility_texture = m_utility_texture;
	vkCmdEndRenderPass(GetCurrentCommandBuffer());
	ExecuteCommandBuffer(wait_for_completion);
	m_utility_texture = utility_texture;
	const_cast<GSTextureVK*>(utility_texture)->SetUseFenceCounter(GetCurrentFenceCounter());

	GSTextureVK* swap_chain_texture =
		m_swap_chain ? m_swap_chain->GetCurrentTexture() : s_libretro_bb[s_libretro_bb_idx].get();

	const VkFramebuffer fb = swap_chain_texture->GetFramebuffer(false);
	pxAssert(fb);

	const VkRenderPassBeginInfo rp = {VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, nullptr,
		GetRenderPass(swap_chain_texture->GetVkFormat(), VK_FORMAT_UNDEFINED, VK_ATTACHMENT_LOAD_OP_LOAD,
			VK_ATTACHMENT_STORE_OP_STORE),
		fb,
		{{0, 0}, {static_cast<u32>(swap_chain_texture->GetWidth()), static_cast<u32>(swap_chain_texture->GetHeight())}},
		0u, nullptr};
	vkCmdBeginRenderPass(GetCurrentCommandBuffer(), &rp, VK_SUBPASS_CONTENTS_INLINE);

	// Dynamic viewport/scissor and push-constant state do not survive a command-buffer submission.
	// DoBeginPresent() normally emits them; this rare restart path must do the same, or strict mobile
	// Vulkan drivers present with undefined viewport/coordinates. Ported from sashkinbro/EmuCoreX.
	// They are recorded now, because DoStretchRect and RenderImGui clear the two dirty flags and count on
	// it, and through the cache, so that the interrupted draw does not put the game's viewport back.
	SetViewport({0.0f, 0.0f, static_cast<float>(swap_chain_texture->GetWidth()),
		static_cast<float>(swap_chain_texture->GetHeight()), 0.0f, 1.0f});
	SetScissor(GSVector4i::loadh(swap_chain_texture->GetSize()));
	constexpr u32 present_flags = DIRTY_FLAG_VIEWPORT | DIRTY_FLAG_SCISSOR;
	ApplyBaseState(present_flags, GetCurrentCommandBuffer());
	m_dirty_flags &= ~present_flags;

	if (m_utility_push_constants_size > 0)
	{
		vkCmdPushConstants(GetCurrentCommandBuffer(), m_utility_pipeline_layout,
			VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
			m_utility_push_constants_size, m_utility_push_constants.data());
	}
}

u32 GSDeviceVK::ReadbackKickSpacing(u32 frame_draws, u64 kick_ns, u64 wait_ns, u64 wait_draws_256)
{
	if (kick_ns == 0)
		return std::max(READBACK_KICK_DRAWS, frame_draws / 8);
	if (wait_ns == 0)
		return READBACK_KICK_NONE;
	const double best = std::sqrt(static_cast<double>(frame_draws) * static_cast<double>(kick_ns) *
								  static_cast<double>(wait_draws_256) / (256.0 * static_cast<double>(wait_ns)));
	if (best >= static_cast<double>(frame_draws))
		return READBACK_KICK_NONE;
	return std::max(READBACK_KICK_DRAWS, static_cast<u32>(best));
}

u32 GSDeviceVK::DrawsUnfinished(u64 fence_counter)
{
	ScanForCommandBufferCompletion();
	u32 draws = 0;
	for (u32 i = 0; i < NUM_COMMAND_BUFFERS; i++)
	{
		const FrameResources& resources = m_frame_resources[i];
		if (i != m_current_frame && resources.fence_counter > m_completed_fence_counter && resources.fence_counter <= fence_counter)
			draws += resources.draws;
	}
	return draws;
}

void GSDeviceVK::NoteReadbackWait(u32 unfinished_draws, u64 ticks)
{
	// The wait is owed to the draws only where at least half a kick's worth were unfinished. With fewer, the read waits
	// for its own work (its copies and conversions, the submit, the fence's round trip), which no kick moves ahead of it:
	// it adds its draws and not its wait, so a wait that kicks cannot shorten does not buy kicks. Half, not a whole kick's
	// worth: The Punisher's 253-draw frame, kicked every 64 draws, leaves 61 for the vsync, and on the RG 55G1 the next
	// frame's read waits for them (2.0 ms with the kicks, 4.1 ms without). Moving sums, an eighth to the newest read;
	// draws in 1/256 so that a few draws a read do not round away.
	const u64 ns = unfinished_draws >= READBACK_KICK_DRAWS / 2 ? ticks * 1000000000ull / GetTickFrequency() : 0;
	m_readback_wait_ns = m_readback_wait_ns - m_readback_wait_ns / 8 + ns;
	m_readback_wait_draws = m_readback_wait_draws - m_readback_wait_draws / 8 + u64{unfinished_draws} * 256;
}

void GSDeviceVK::ExecuteCommandBufferForReadback()
{
	m_readback_frame = m_frame;
	const u32 unfinished_draws = m_draws_since_submit + DrawsUnfinished(GetCurrentFenceCounter());
	const u64 wait_start = GetCPUTicks();
	ExecuteCommandBuffer(true);
	NoteReadbackWait(unfinished_draws, GetCPUTicks() - wait_start);
	if (m_spinning_supported && GSConfig.HWSpinGPUForReadbacks)
	{
		m_spin_timer = 30;
		m_spin_manager.ReadbackRequested();

		if (!m_optional_extensions.vk_calibrated_timestamps && !m_warned_slow_spin)
		{
			m_warned_slow_spin = true;
			Host::AddKeyedOSDMessage("GSDeviceVK_NoCalibratedTimestamps",
				TRANSLATE_STR("GS", "Spin GPU During Readbacks is enabled, but calibrated timestamps are unavailable.  "
									"This might be really slow."),
				Host::OSD_WARNING_DURATION);
		}
	}
}

void GSDeviceVK::InvalidateCachedState()
{
	FlushRun();
	m_dirty_flags = ALL_DIRTY_STATE;
	for (u32 i = 0; i < NUM_TFX_TEXTURES; i++)
		m_tfx_textures[i] = m_null_texture.get();
	m_utility_texture = m_null_texture.get();
	m_current_framebuffer = VK_NULL_HANDLE;
	m_current_render_target = nullptr;
	m_current_depth_target = nullptr;
	m_current_framebuffer_feedback_loop = FeedbackLoopFlag_None;

	m_current_pipeline_layout = PipelineLayout::Undefined;
	m_tfx_texture_descriptor_set = VK_NULL_HANDLE;
}

void GSDeviceVK::SetIndexBuffer(VkBuffer buffer)
{
	if (m_index_buffer == buffer)
		return;

	m_index_buffer = buffer;
	m_dirty_flags |= DIRTY_FLAG_INDEX_BUFFER;
}

void GSDeviceVK::SetBlendConstants(u8 color)
{
	if (m_blend_constant_color == color)
		return;

	m_blend_constant_color = color;
	m_dirty_flags |= DIRTY_FLAG_BLEND_CONSTANTS;
}

void GSDeviceVK::SetLineWidth(float width)
{
	if (m_current_line_width == width)
		return;

	m_current_line_width = width;
	m_dirty_flags |= DIRTY_FLAG_LINE_WIDTH;
}

void GSDeviceVK::PSSetROVs(GSTexture* rt, GSTexture* ds, bool write_rt, bool write_ds)
{
	GSTextureVK* vkRt = static_cast<GSTextureVK*>(rt);
	GSTextureVK* vkDs = static_cast<GSTextureVK*>(ds);
	GSTextureVK* oldVkRt = m_tfx_textures[TFX_TEXTURE_RT_ROV] != m_null_texture.get() ?
	                       m_tfx_textures[TFX_TEXTURE_RT_ROV] : nullptr;
	GSTextureVK* oldVkDs = m_tfx_textures[TFX_TEXTURE_DEPTH_ROV] != m_null_texture.get() ?
	                       m_tfx_textures[TFX_TEXTURE_DEPTH_ROV] : nullptr;

	if (!(vkRt || vkDs || oldVkRt || oldVkDs))
		return;

	pxAssert(!(vkRt || vkDs) || m_features.rov);

	if (vkRt)
	{
		PSSetShaderResource(TFX_TEXTURE_RT_ROV, vkRt, true, ResourceType::UAV);

		// Unbind conflicting RT texture
		PSSetShaderResource(TFX_TEXTURE_RT, nullptr, false);

		// Unbind conflicting source texture
		if (m_tfx_textures[TFX_TEXTURE_TEXTURE] == vkRt)
		{
			PSSetShaderResource(TFX_TEXTURE_TEXTURE, nullptr, false);
		}

		if (write_rt)
		{
			vkRt->SetState(GSTexture::State::Dirty);
		}
	}
	else
	{
		// Unbind to avoid conflicts with OM targets.
		PSSetShaderResource(TFX_TEXTURE_RT_ROV, nullptr, false);
	}

	if (vkDs)
	{
		PSSetShaderResource(TFX_TEXTURE_DEPTH_ROV, vkDs, true, ResourceType::UAV);

		// Unbind conflicting depth texture
		PSSetShaderResource(TFX_TEXTURE_DEPTH, nullptr, false);

		// Unbind conflicting source texture
		if (m_tfx_textures[TFX_TEXTURE_TEXTURE] == vkDs)
		{
			PSSetShaderResource(TFX_TEXTURE_TEXTURE, nullptr, false);
		}

		if (write_ds)
		{
			vkDs->SetState(GSTexture::State::Dirty);
		}
	}
	else
	{
		// Unbind to avoid conflicts with OM targets.
		PSSetShaderResource(TFX_TEXTURE_DEPTH_ROV, nullptr, false);
	}

	if (IsDeviceNVIDIA() && InRenderPass())
	{
		// Nvidia doesn't like switching ROV targets mid-render pass, doing so causes flickering or missing geometry.
		// End the render pass to avoid such issues.
		if (vkRt != oldVkRt || vkDs != oldVkDs)
		{
			GL_INS("VK: Ending render pass due to UAV switch");
			EndRenderPass();
		}
	}

	if (GSConfig.HWROVBarriersVK)
	{
		// This is to fix issues with some systems that seem to require barriers even with FSI.
		// Adds a barriers to the UAVs before every draw. Can result in a large performance hit.
		if ((vkRt || vkDs) && InRenderPass())
		{
			GL_INS("Ending render pass due to UAV barrier");
			EndRenderPass();
		}
		for (GSTextureVK* tex : std::array{ vkRt, vkDs })
		{
			if (tex)
			{
				if (InRenderPass())
				{
					GL_INS("Ending render pass due to UAV barrier");
					EndRenderPass();
				}
				// The subresources version does the barrier even when the before/after layout
				// are the same since we want a memory barrier here, not just a layout change.
				tex->TransitionSubresourcesToLayout(GetCurrentCommandBuffer(), 0, 1, tex->GetLayout(), tex->GetLayout());
			}
		}
	}
}

void GSDeviceVK::PSSetShaderResource(int i, GSTexture* sr, bool check_state, ResourceType type)
{
	GSTextureVK* vkTex = static_cast<GSTextureVK*>(sr);
	bool update_layout = false;
	if (vkTex)
	{
		if (check_state)
		{
			const GSTextureVK::Layout layout = GetResourceLayout(type);

			vkTex->CommitClear();

			if (vkTex->GetLayout() != layout)
			{
				update_layout = true;
				if (InRenderPass())
				{
					GL_INS("Ending render pass due to resource transition");
					EndRenderPass();
				}
				vkTex->TransitionToLayout(layout);
			}
		}
		vkTex->SetUseFenceCounter(GetCurrentFenceCounter());
	}
	else
	{
		vkTex = m_null_texture.get();
	}

	if (m_tfx_textures[i] == vkTex && !update_layout)
		return;

	m_tfx_textures[i] = vkTex;
	m_dirty_flags |= (DIRTY_FLAG_TFX_TEXTURE_0 << i);
}

void GSDeviceVK::PSSetSampler(GSHWDrawConfig::SamplerSelector sel)
{
	if (m_tfx_sampler_sel == sel.key)
		return;

	m_tfx_sampler_sel = sel.key;
	m_tfx_sampler = GetSampler(sel);
	m_dirty_flags |= DIRTY_FLAG_TFX_TEXTURE_0;
}

void GSDeviceVK::SetUtilityTexture(GSTexture* tex, VkSampler sampler)
{
	GSTextureVK* vkTex = static_cast<GSTextureVK*>(tex);
	if (vkTex)
	{
		vkTex->CommitClear();
		vkTex->TransitionToLayout(GSTextureVK::Layout::ShaderReadOnly);
		vkTex->SetUseFenceCounter(GetCurrentFenceCounter());
	}
	else
	{
		vkTex = m_null_texture.get();
	}

	if (m_utility_texture == vkTex && m_utility_sampler == sampler)
		return;

	m_utility_texture = vkTex;
	m_utility_sampler = sampler;
	m_dirty_flags |= DIRTY_FLAG_UTILITY_TEXTURE;
}

void GSDeviceVK::SetUtilityPushConstants(const void* data, u32 size)
{
	if (m_emitter)
		m_emitter->RecordOpen();
	// Cache so a mid-utility-draw command-buffer rollover can replay these. Ported from sashkinbro/EmuCoreX.
	pxAssert(size <= m_utility_push_constants.size());
	std::memcpy(m_utility_push_constants.data(), data, size);
	m_utility_push_constants_size = size;
	vkCmdPushConstants(GetCurrentCommandBuffer(), m_utility_pipeline_layout,
		VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, size, data);
}

void GSDeviceVK::UnbindTexture(GSTextureVK* tex)
{
	// The groups waiting for the driver's run entry keep the textures they sample, and the ordinary
	// calls read those objects when the groups are recorded.
	if (!m_run_groups.empty() || m_run_group_open)
		FlushRun();
	for (u32 i = 0; i < NUM_TFX_TEXTURES; i++)
	{
		if (m_tfx_textures[i] == tex)
		{
			m_tfx_textures[i] = m_null_texture.get();
			m_dirty_flags |= (DIRTY_FLAG_TFX_TEXTURE_0 << i);
		}
	}
	if (m_utility_texture == tex)
	{
		m_utility_texture = m_null_texture.get();
		m_dirty_flags |= DIRTY_FLAG_UTILITY_TEXTURE;
	}
	if (m_current_render_target == tex || m_current_depth_target == tex)
	{
		EndRenderPass();
		m_current_framebuffer = VK_NULL_HANDLE;
		m_current_render_target = nullptr;
		m_current_depth_target = nullptr;
	}
}

bool GSDeviceVK::InRenderPass()
{
	return m_current_render_pass != VK_NULL_HANDLE;
}

void GSDeviceVK::BeginRenderPass(VkRenderPass rp, const GSVector4i& rect)
{
	if (m_current_render_pass != VK_NULL_HANDLE)
		EndRenderPass();

	m_current_render_pass = rp;
	m_current_render_pass_area = rect;
	CountRenderPassArea(rect);

	const VkRenderPassBeginInfo begin_info = {VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, nullptr, m_current_render_pass,
		m_current_framebuffer, {{rect.x, rect.y}, {static_cast<u32>(rect.width()), static_cast<u32>(rect.height())}}, 0,
		nullptr};

	m_command_buffer_render_passes++;
	vkCmdBeginRenderPass(GetCurrentCommandBuffer(), &begin_info, VK_SUBPASS_CONTENTS_INLINE);
}

void GSDeviceVK::CountRenderPassArea(const GSVector4i& rect)
{
	// Counted where the area is handed to vkCmdBeginRenderPass, which is the only site that cannot
	// disagree with what was submitted -- a pass that clamps its area and a counter that predicts the
	// clamp would be two derivations of one number, and the reason to have this at all is that the
	// pass-structure census had to be assembled by hand.
	g_perfmon.Put(GSPerfMon::RenderPassAreaPixels,
		static_cast<double>(rect.width()) * static_cast<double>(rect.height()));
}

void GSDeviceVK::BeginClearRenderPass(VkRenderPass rp, const GSVector4i& rect, const VkClearValue* cv, u32 cv_count)
{
	if (m_current_render_pass != VK_NULL_HANDLE)
		EndRenderPass();

	m_current_render_pass = rp;
	m_current_render_pass_area = rect;
	CountRenderPassArea(rect);

	const VkRect2D area = {{rect.x, rect.y}, {static_cast<u32>(rect.width()), static_cast<u32>(rect.height())}};
	const VkRenderPassBeginInfo begin_info = {VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, nullptr, m_current_render_pass,
		m_current_framebuffer, area, cv_count, cv};

	vkCmdBeginRenderPass(GetCurrentCommandBuffer(), &begin_info, VK_SUBPASS_CONTENTS_INLINE);

	// The aspect this pass was created to LOAD in place of the CLEAR it asked for.
	if (!m_late_depth_stencil_clears.empty())
	{
		const auto late = m_late_depth_stencil_clears.find(rp);
		if (late != m_late_depth_stencil_clears.end() && late->second.attachment < cv_count)
		{
			const VkClearAttachment clear = {late->second.aspects, 0, cv[late->second.attachment]};
			const VkClearRect clear_rect = {area, 0, 1};
			vkCmdClearAttachments(GetCurrentCommandBuffer(), 1, &clear, 1, &clear_rect);
		}
	}
}

void GSDeviceVK::BeginClearRenderPass(VkRenderPass rp, const GSVector4i& rect, u32 clear_color)
{
	alignas(16) VkClearValue cv;
	GSVector4::store<true>((void*)cv.color.float32, GSVector4::unorm8(clear_color));
	BeginClearRenderPass(rp, rect, &cv, 1);
}

void GSDeviceVK::BeginClearRenderPass(VkRenderPass rp, const GSVector4i& rect, float depth, u8 stencil)
{
	VkClearValue cv;
	cv.depthStencil.depth = depth;
	cv.depthStencil.stencil = stencil;
	BeginClearRenderPass(rp, rect, &cv, 1);
}

void GSDeviceVK::EndRenderPass()
{
	if (m_current_render_pass == VK_NULL_HANDLE)
		return;

	// Every row pending was decided for this pass: it is recorded in it, and the base is forgotten (GSRowEmitter.h).
	FlushDeferredRows();

	m_current_render_pass = VK_NULL_HANDLE;
	g_perfmon.Put(GSPerfMon::RenderPasses, 1);
	m_render_passes_since_submit++;
	m_render_pass_serial++;

	// A loop the last draw declared would stay declared for the draws of the passes after this one, whose pipelines need
	// not have the dynamic state (GSDynamicFeedbackLoopPolicy.h). The pipeline that declared it is still bound here.
	if (m_declared_loop != 0)
		DeclareFeedbackLoop(0);
	vkCmdEndRenderPass(GetCurrentCommandBuffer());
}

void GSDeviceVK::SetViewport(const VkViewport& viewport)
{
	if (std::memcmp(&viewport, &m_viewport, sizeof(VkViewport)) == 0)
		return;

	std::memcpy(&m_viewport, &viewport, sizeof(VkViewport));
	m_dirty_flags |= DIRTY_FLAG_VIEWPORT;
}

void GSDeviceVK::SetScissor(const GSVector4i& scissor)
{
	if (m_scissor.eq(scissor))
		return;

	m_scissor = scissor;
	m_dirty_flags |= DIRTY_FLAG_SCISSOR;
}

void GSDeviceVK::SetPipeline(VkPipeline pipeline)
{
	if (m_current_pipeline == pipeline)
		return;

	m_current_pipeline = pipeline;
	m_dirty_flags |= DIRTY_FLAG_PIPELINE;
}

void GSDeviceVK::SetInitialState(VkCommandBuffer cmdbuf)
{
	VkBuffer buffer = *m_vertex_stream_buffer.GetBufferPtr();
	if (buffer != VK_NULL_HANDLE)
	{
		constexpr VkDeviceSize buffer_offset = 0;
		vkCmdBindVertexBuffers(cmdbuf, 0, 1, &buffer, &buffer_offset);
	}
}

__ri void GSDeviceVK::ApplyBaseState(u32 flags, VkCommandBuffer cmdbuf)
{
	if (flags & DIRTY_FLAG_INDEX_BUFFER)
		vkCmdBindIndexBuffer(cmdbuf, m_index_buffer, 0, VK_INDEX_TYPE_UINT16);

	if (flags & DIRTY_FLAG_PIPELINE)
	{
		// Counted here, at the emitted bind, rather than in SetPipeline: SetPipeline
		// dedupes same-pipeline requests, and the cost being tracked is the command
		// actually reaching the driver.
		g_perfmon.Put(GSPerfMon::PipelineSwitches, 1);
		vkCmdBindPipeline(cmdbuf, VK_PIPELINE_BIND_POINT_GRAPHICS, m_current_pipeline);
	}

	if (flags & DIRTY_FLAG_VIEWPORT)
		vkCmdSetViewport(cmdbuf, 0, 1, &m_viewport);

	if (flags & DIRTY_FLAG_SCISSOR)
	{
		const VkRect2D vscissor{
			{m_scissor.x, m_scissor.y}, {static_cast<u32>(m_scissor.width()), static_cast<u32>(m_scissor.height())}};
		vkCmdSetScissor(cmdbuf, 0, 1, &vscissor);
	}

	if (flags & DIRTY_FLAG_BLEND_CONSTANTS)
	{
		const GSVector4 col(static_cast<float>(m_blend_constant_color) / 128.0f);
		vkCmdSetBlendConstants(cmdbuf, col.v);
	}

	if (flags & DIRTY_FLAG_LINE_WIDTH)
		vkCmdSetLineWidth(cmdbuf, m_current_line_width);
}

void GSDeviceVK::AddTFXTextureWrites(Vulkan::DescriptorSetUpdateBuilder& dsub, VkDescriptorSet ds,
	const std::array<GSTextureVK*, NUM_TFX_TEXTURES>& textures, VkSampler sampler, u32 flags) const
{
	if (flags & DIRTY_FLAG_TFX_TEXTURE_TEX)
	{
		dsub.AddCombinedImageSamplerDescriptorWrite(ds, TFX_TEXTURE_TEXTURE,
			textures[TFX_TEXTURE_TEXTURE]->GetView(), sampler,
			textures[TFX_TEXTURE_TEXTURE]->GetVkLayout());
	}
	if (flags & DIRTY_FLAG_TFX_TEXTURE_PALETTE)
	{
		dsub.AddImageDescriptorWrite(ds, TFX_TEXTURE_PALETTE,
			textures[TFX_TEXTURE_PALETTE]->GetView(), textures[TFX_TEXTURE_PALETTE]->GetVkLayout());
	}
	if (flags & DIRTY_FLAG_TFX_TEXTURE_RT)
	{
		if (UseInputAttachmentDescriptors())
		{
			dsub.AddInputAttachmentDescriptorWrite(
				ds, TFX_TEXTURE_RT, textures[TFX_TEXTURE_RT]->GetView(), VK_IMAGE_LAYOUT_GENERAL);
		}
		else
		{
			dsub.AddImageDescriptorWrite(ds, TFX_TEXTURE_RT, textures[TFX_TEXTURE_RT]->GetView(),
				textures[TFX_TEXTURE_RT]->GetVkLayout());
		}
	}
	if (flags & DIRTY_FLAG_TFX_TEXTURE_PRIMID)
	{
		dsub.AddImageDescriptorWrite(ds, TFX_TEXTURE_PRIMID,
			textures[TFX_TEXTURE_PRIMID]->GetView(), textures[TFX_TEXTURE_PRIMID]->GetVkLayout());
	}
	if (flags & DIRTY_FLAG_TFX_TEXTURE_DEPTH)
	{
		if (UseInputAttachmentDescriptors())
		{
			dsub.AddInputAttachmentDescriptorWrite(
				ds, TFX_TEXTURE_DEPTH, textures[TFX_TEXTURE_DEPTH]->GetView(), VK_IMAGE_LAYOUT_GENERAL);
		}
		else
		{
			dsub.AddImageDescriptorWrite(ds, TFX_TEXTURE_DEPTH, textures[TFX_TEXTURE_DEPTH]->GetView(),
				textures[TFX_TEXTURE_DEPTH]->GetVkLayout());
		}
	}
	if (flags & DIRTY_FLAG_TFX_TEXTURE_RT_ROV)
	{
		dsub.AddImageDescriptorWrite(ds, TFX_TEXTURE_RT_ROV, textures[TFX_TEXTURE_RT_ROV]->GetView(),
			textures[TFX_TEXTURE_RT_ROV]->GetVkLayout(), true);
	}
	if (flags & DIRTY_FLAG_TFX_TEXTURE_DEPTH_ROV)
	{
		dsub.AddImageDescriptorWrite(ds, TFX_TEXTURE_DEPTH_ROV, textures[TFX_TEXTURE_DEPTH_ROV]->GetView(),
			textures[TFX_TEXTURE_DEPTH_ROV]->GetVkLayout(), true);
	}
}

bool GSDeviceVK::ApplyTFXState(bool already_execed)
{
	if (m_emitter)
		m_emitter->RecordOpen();
	// A draw for the driver's run carries its whole state in its group, so it is taken even with nothing dirty.
	const bool run = std::exchange(m_run_want, false) && m_current_line_width == 1.0f;
	if (!run && m_current_pipeline_layout == PipelineLayout::TFX && m_dirty_flags == 0)
		return true;

	u32 flags = m_dirty_flags;
	m_dirty_flags &= ~(DIRTY_TFX_STATE | DIRTY_CONSTANT_BUFFER_STATE | DIRTY_FLAG_TFX_UBO);

	// do cbuffer first, because it's the most likely to cause an exec
	if (flags & DIRTY_FLAG_VS_CONSTANT_BUFFER)
	{
		if (!m_vertex_uniform_stream_buffer.ReserveMemory(
			sizeof(m_vs_cb_cache), static_cast<u32>(m_device_properties.limits.minUniformBufferOffsetAlignment)))
		{
			if (already_execed)
			{
				Console.Error("VK: Failed to reserve vertex uniform space");
				return false;
			}

			ExecuteCommandBufferAndRestartRenderPass(false, "Ran out of vertex uniform space");
			return ApplyTFXState(true);
		}

		std::memcpy(m_vertex_uniform_stream_buffer.GetCurrentHostPointer(), &m_vs_cb_cache, sizeof(m_vs_cb_cache));
		m_tfx_dynamic_offsets[0] = m_vertex_uniform_stream_buffer.GetCurrentOffset();
		m_vertex_uniform_stream_buffer.CommitMemory(sizeof(m_vs_cb_cache));
		flags |= DIRTY_FLAG_TFX_UBO;
	}

	if (flags & DIRTY_FLAG_PS_CONSTANT_BUFFER)
	{
		if (!m_fragment_uniform_stream_buffer.ReserveMemory(
				sizeof(m_ps_cb_cache), static_cast<u32>(m_device_properties.limits.minUniformBufferOffsetAlignment)))
		{
			if (already_execed)
			{
				Console.Error("VK: Failed to reserve pixel uniform space");
				return false;
			}

			ExecuteCommandBufferAndRestartRenderPass(false, "Ran out of pixel uniform space");
			return ApplyTFXState(true);
		}

		std::memcpy(m_fragment_uniform_stream_buffer.GetCurrentHostPointer(), &m_ps_cb_cache, sizeof(m_ps_cb_cache));
		m_tfx_dynamic_offsets[1] = m_fragment_uniform_stream_buffer.GetCurrentOffset();
		m_fragment_uniform_stream_buffer.CommitMemory(sizeof(m_ps_cb_cache));
		flags |= DIRTY_FLAG_TFX_UBO;
	}

	if (m_current_pipeline_layout != PipelineLayout::TFX)
	{
		m_current_pipeline_layout = PipelineLayout::TFX;
		flags |= DIRTY_FLAG_TFX_UBO | DIRTY_FLAG_TFX_TEXTURES | DIRTY_FLAG_VS_PUSH_CONSTANTS;

		// Clear out the RT/DS binding if feedback loop isn't on, because it'll be in the wrong state and make
		// the validation layer cranky. Not a big deal since we need to write it anyway.
		std::array<TFX_TEXTURES, 2> texture_types = { TFX_TEXTURE_RT, TFX_TEXTURE_DEPTH };
		for (u32 texture_type : texture_types)
		{
			const GSTextureVK::Layout tex_layout = m_tfx_textures[texture_type]->GetLayout();
			if (tex_layout != GSTextureVK::Layout::FeedbackLoop && tex_layout != GSTextureVK::Layout::ShaderReadOnly)
				m_tfx_textures[texture_type] = m_null_texture.get();
		}
	}

	if (run)
	{
		// The index buffer, viewport and line width still go through their own calls (which first record the groups
		// before this one); everything else is the group's, completed by the draw. Push constants are for vertex
		// expansion, which a run's pipeline never uses: they stay owed to the next ordinary draw.
		const u32 ordinary = flags & (DIRTY_FLAG_INDEX_BUFFER | DIRTY_FLAG_VIEWPORT | DIRTY_FLAG_LINE_WIDTH);
		m_dirty_flags &= ~ordinary;
		if (ordinary)
			ApplyBaseState(ordinary, GetCurrentCommandBuffer());
		m_dirty_flags |= flags & DIRTY_FLAG_VS_PUSH_CONSTANTS;
		if (flags & DIRTY_FLAG_PIPELINE)
			g_perfmon.Put(GSPerfMon::PipelineSwitches, 1);
		m_run_open_flags = flags & ~(ordinary | DIRTY_FLAG_VS_PUSH_CONSTANTS);
		m_run_open_mask = m_run_want_mask;
		m_run_group_open = true;
		return true;
	}

	const VkCommandBuffer cmdbuf = GetCurrentCommandBuffer();
	if ((flags & DIRTY_FLAG_TFX_TEXTURES) && !m_use_push_descriptors)
	{
		const VkDescriptorSet ds = AllocateDescriptorSetFromFramePool(m_tfx_texture_ds_layout);
		if (ds == VK_NULL_HANDLE) [[unlikely]]
		{
			if (already_execed)
			{
				Console.Error("VK: Failed to allocate TFX texture descriptor set");
				return false;
			}

			// Frame descriptor pool exhausted — flush to reset it, then restart
			// the render pass and re-apply all state on the fresh command buffer.
			ExecuteCommandBufferAndRestartRenderPass(false, "Out of TFX texture descriptors");
			return ApplyTFXState(true);
		}
		m_tfx_texture_descriptor_set = ds;
	}

	EmitTFXState(flags, cmdbuf);
	return true;
}

// The ordinary Vulkan calls for the TFX state named by `flags`. Without push descriptors the caller has put a
// fresh texture set in m_tfx_texture_descriptor_set when a texture flag is set.
void GSDeviceVK::EmitTFXState(u32 flags, VkCommandBuffer cmdbuf)
{
	Vulkan::DescriptorSetUpdateBuilder dsub;
	if (flags & DIRTY_FLAG_TFX_UBO)
	{
		// Still need to bind the UBO descriptor set.
		vkCmdBindDescriptorSets(cmdbuf, VK_PIPELINE_BIND_POINT_GRAPHICS, m_tfx_pipeline_layout, 0, 1,
			&m_tfx_ubo_descriptor_set, NUM_TFX_DYNAMIC_OFFSETS, m_tfx_dynamic_offsets.data());
	}

	if (m_features.vs_expand && (flags & DIRTY_FLAG_VS_PUSH_CONSTANTS))
		SetVSPushConstants(m_vs_pc_cache.base_vertex, m_vs_pc_cache.base_index, true);

	if (flags & DIRTY_FLAG_TFX_TEXTURES)
	{
		VkDescriptorSet ds = VK_NULL_HANDLE;
		// Non-push path allocates a fresh (empty) descriptor set, so every binding the
		// shader may read must be written — not just the dirty ones (push descriptors
		// persist the rest in command-buffer state; allocated sets do not). Force all
		// texture sub-flags on; all m_tfx_textures[] slots are always valid (null slots
		// hold m_null_texture), so this is safe.
		if (!m_use_push_descriptors)
		{
			flags |= DIRTY_FLAG_TFX_TEXTURES;
			ds = m_tfx_texture_descriptor_set;
		}

		AddTFXTextureWrites(dsub, ds, m_tfx_textures, m_tfx_sampler, flags);

		if (m_use_push_descriptors)
		{
			dsub.PushUpdate(cmdbuf, VK_PIPELINE_BIND_POINT_GRAPHICS, m_tfx_pipeline_layout, TFX_DESCRIPTOR_SET_TEXTURES);
		}
		else
		{
			dsub.Update(m_device);
			vkCmdBindDescriptorSets(cmdbuf, VK_PIPELINE_BIND_POINT_GRAPHICS, m_tfx_pipeline_layout,
				TFX_DESCRIPTOR_SET_TEXTURES, 1, &ds, 0, nullptr);
		}
	}

	ApplyBaseState(flags, cmdbuf);
}

bool GSDeviceVK::ApplyUtilityState(bool already_execed)
{
	if (m_emitter)
		m_emitter->RecordOpen();
	// A utility draw into the open pass (a stretch onto the target it is already bound to) writes
	// the target the kept copy describes.
	if (m_run_snapshot.tex && m_current_render_target == m_run_snapshot.rt)
		m_run_snapshot.stale = 0xFF;
	if (m_current_pipeline_layout == PipelineLayout::Utility && m_dirty_flags == 0)
		return true;

	const VkCommandBuffer cmdbuf = GetCurrentCommandBuffer();
	u32 flags = m_dirty_flags;
	m_dirty_flags &= ~DIRTY_UTILITY_STATE;

	if (m_current_pipeline_layout != PipelineLayout::Utility || flags & DIRTY_FLAG_UTILITY_TEXTURE)
	{
		m_current_pipeline_layout = PipelineLayout::Utility;

		Vulkan::DescriptorSetUpdateBuilder dsub;
		if (m_use_push_descriptors)
		{
			dsub.AddCombinedImageSamplerDescriptorWrite(
				VK_NULL_HANDLE, 0, m_utility_texture->GetView(), m_utility_sampler, m_utility_texture->GetVkLayout());
			dsub.PushUpdate(cmdbuf, VK_PIPELINE_BIND_POINT_GRAPHICS, m_utility_pipeline_layout, 0, false);
		}
		else
		{
			VkDescriptorSet ds = AllocateDescriptorSetFromFramePool(m_utility_ds_layout);
			if (ds == VK_NULL_HANDLE) [[unlikely]]
			{
				if (already_execed)
				{
					Console.Error("VK: Failed to allocate utility descriptor set");
					return false;
				}

				// Frame descriptor pool exhausted — flush to reset it, then restart
				// the render pass and re-apply all state on the fresh command buffer.
				ExecuteCommandBufferAndRestartRenderPass(false, "Out of utility descriptors");
				return ApplyUtilityState(true);
			}
			dsub.AddCombinedImageSamplerDescriptorWrite(
				ds, 0, m_utility_texture->GetView(), m_utility_sampler, m_utility_texture->GetVkLayout());
			dsub.Update(m_device);
			vkCmdBindDescriptorSets(cmdbuf, VK_PIPELINE_BIND_POINT_GRAPHICS, m_utility_pipeline_layout, 0, 1, &ds, 0, nullptr);
		}
	}


	ApplyBaseState(flags, cmdbuf);
	return true;
}

void GSDeviceVK::SetVSConstantBuffer(const GSHWDrawConfig::VSConstantBuffer& cb)
{
	if (m_vs_cb_cache.Update(cb))
		m_dirty_flags |= DIRTY_FLAG_VS_CONSTANT_BUFFER;
}

void GSDeviceVK::SetPSConstantBuffer(const GSHWDrawConfig::PSConstantBuffer& cb)
{
	if (m_ps_cb_cache.Update(cb))
		m_dirty_flags |= DIRTY_FLAG_PS_CONSTANT_BUFFER;
}

void GSDeviceVK::SetVSPushConstants(u32 base_vertex, u32 base_index, bool force_update)
{
	if (m_emitter)
		m_emitter->RecordOpen();
	GSHWDrawConfig::VSPushConstants pc;
	pc.base_vertex = base_vertex;
	pc.base_index = base_index;

	if (m_vs_pc_cache.Update(pc) || force_update)
	{
		vkCmdPushConstants(GetCurrentCommandBuffer(), m_tfx_pipeline_layout,
			VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(pc), &pc);
	}
}

void GSDeviceVK::AddCachedDynamicState(Vulkan::GraphicsPipelineBuilder& gpb)
{
	gpb.SetDynamicViewportAndScissorState();
	gpb.AddDynamicState(VK_DYNAMIC_STATE_BLEND_CONSTANTS);
	gpb.AddDynamicState(VK_DYNAMIC_STATE_LINE_WIDTH);
}

void GSDeviceVK::AddVertexLayout(Vulkan::GraphicsPipelineBuilder& gpb)
{
	gpb.AddVertexBuffer(0, sizeof(GSVertex));
	gpb.AddVertexAttribute(0, 0, VK_FORMAT_R32G32_SFLOAT, 0); // ST
	gpb.AddVertexAttribute(1, 0, VK_FORMAT_R8G8B8A8_UINT, 8); // RGBA
	gpb.AddVertexAttribute(2, 0, VK_FORMAT_R32_SFLOAT, 12); // Q
	gpb.AddVertexAttribute(3, 0, VK_FORMAT_R16G16_UINT, 16); // XY
	gpb.AddVertexAttribute(4, 0, VK_FORMAT_R32_UINT, 20); // Z
	gpb.AddVertexAttribute(5, 0, VK_FORMAT_R16G16_UINT, 24); // UV
	gpb.AddVertexAttribute(6, 0, VK_FORMAT_R8G8B8A8_UNORM, 28); // FOG
}

void GSDeviceVK::SetDepthTest(Vulkan::GraphicsPipelineBuilder& gpb, GSHWDrawConfig::DepthStencilSelector dss)
{
	static constexpr VkCompareOp ztst[] = {
		VK_COMPARE_OP_NEVER, VK_COMPARE_OP_ALWAYS, VK_COMPARE_OP_GREATER_OR_EQUAL, VK_COMPARE_OP_GREATER};
	gpb.SetDepthState((dss.ztst != ZTST_ALWAYS || dss.zwe), dss.zwe, ztst[dss.ztst]);
}

void GSDeviceVK::AddFeedbackLoopState(Vulkan::GraphicsPipelineBuilder& gpb, bool rt_loop, bool depth_loop,
	bool raster_order) const
{
	// Declare the feedback loops on the PIPELINE, not just on the image layout and render pass.
	//
	// Attachments go into VK_IMAGE_LAYOUT_ATTACHMENT_FEEDBACK_LOOP_OPTIMAL_EXT (see
	// UseFeedbackLoopLayout()), and the spec requires the matching declaration on any pipeline used
	// while its attachments are in that layout. Omitting it is undefined behaviour rather than a
	// missing optimisation — and strict mobile drivers (Adreno) are exactly where undefined shows up
	// as intermittently stale attachment reads.
	// Ported from sashkinbro/EmuCoreX ("Fix Vulkan attachment feedback pipelines").
	if (UseFeedbackLoopLayout())
	{
		// The same declaration, spelled per draw -- the default spelling since 2026-09-22. The dynamic
		// state goes on exactly the pipelines the create flag would have gone on, so the
		// population declared is the population declared before and only WHEN it is stated
		// changes; that is why the two are byte-identical. The two spellings
		// are mutually exclusive by more than taste: the Vulkan runtime filters the create flags
		// out of a pipeline that declares the state dynamic. See GSDynamicFeedbackLoopPolicy.h.
		if (m_declare_loop_per_draw)
		{
			if (rt_loop || depth_loop)
				gpb.AddDynamicState(VK_DYNAMIC_STATE_ATTACHMENT_FEEDBACK_LOOP_ENABLE_EXT);
		}
		else
		{
			if (rt_loop)
				gpb.AddPipelineFlags(VK_PIPELINE_CREATE_COLOR_ATTACHMENT_FEEDBACK_LOOP_BIT_EXT);
			if (depth_loop)
				gpb.AddPipelineFlags(VK_PIPELINE_CREATE_DEPTH_STENCIL_ATTACHMENT_FEEDBACK_LOOP_BIT_EXT);
		}
	}

	// Tests have shown that it's faster to just enable rast order on the entire pass, rather than alternating
	// between turning it on and off for different draws, and adding the required barrier between non-rast-order
	// and rast-order draws.
	// The flag exists only with the extension. PowerVR's in-tile read without it
	// (VulkanDeviceRules::ordered_input_attachment_read) is ordered by the hardware, not by a flag,
	// and the render pass declares no rasterization-order subpass flag for it either.
	if (m_features.framebuffer_fetch && rt_loop && m_optional_extensions.vk_ext_rasterization_order_attachment_access)
		gpb.AddBlendFlags(VK_PIPELINE_COLOR_BLEND_STATE_CREATE_RASTERIZATION_ORDER_ATTACHMENT_ACCESS_BIT_EXT);
	// The declared-loop road on a driver that orders overlapping primitives only on request: only
	// the draws the renderer marked get it, because the per-overlap wait is what costs.
	else if (raster_order && m_features.declared_loop_overlap_needs_raster_order && rt_loop)
		gpb.AddBlendFlags(VK_PIPELINE_COLOR_BLEND_STATE_CREATE_RASTERIZATION_ORDER_ATTACHMENT_ACCESS_BIT_EXT);

	// Mobile ordered depth feedback: the render pass declares ordered depth access (its subpass flag,
	// CreateCachedRenderPass) whenever depth is sampled on the fbfetch path with the toggle on — the
	// pipeline bound in that pass must carry the matching depth-stencil rasterization-order flag or it
	// is invalid. Condition mirrors the subpass flag exactly (key.depth_sampling == depth_loop).
	if (m_features.depth_feedback && m_features.framebuffer_fetch && depth_loop && m_optional_extensions.vk_ext_roaa_depth)
		gpb.AddDepthStencilFlags(VK_PIPELINE_DEPTH_STENCIL_STATE_CREATE_RASTERIZATION_ORDER_ATTACHMENT_DEPTH_ACCESS_BIT_EXT);
}

void GSDeviceVK::SetStencilCounterResolveState(Vulkan::GraphicsPipelineBuilder& gpb, u32 rgb_mask)
{
	gpb.SetPrimitiveTopology(VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);
	gpb.SetNoCullRasterizationState();
	gpb.SetNoDepthTestState();
	gpb.SetNoStencilState();
	gpb.SetNoBlendingState();
	gpb.SetColorWriteMask(0, rgb_mask);
	AddCachedDynamicState(gpb);
}

VkPipeline GSDeviceVK::GetStencilCounterResolvePipeline(u32 rgb_mask)
{
	pxAssert(rgb_mask != 0 && rgb_mask < m_stencil_counter_resolve_pipelines.size());
	VkPipeline& pipeline = m_stencil_counter_resolve_pipelines[rgb_mask];
	if (pipeline != VK_NULL_HANDLE)
		return pipeline;

	const std::optional<std::string> source = ReadShaderSource("shaders/vulkan/stencil_counter.glsl");
	if (!source)
	{
		Console.Error("VK: Failed to read shaders/vulkan/stencil_counter.glsl.");
		return VK_NULL_HANDLE;
	}
	VkShaderModule vs = GetUtilityVertexShader(*source);
	VkShaderModule fs = (vs != VK_NULL_HANDLE) ? GetUtilityFragmentShader(*source) : VK_NULL_HANDLE;
	if (vs != VK_NULL_HANDLE && fs != VK_NULL_HANDLE)
	{
		Vulkan::GraphicsPipelineBuilder gpb;
		SetPipelineProvokingVertex(m_features, gpb);
		gpb.SetPipelineLayout(m_stencil_counter_pipeline_layout);
		gpb.SetRenderPass(m_utility_color_render_pass_load, 0);
		SetStencilCounterResolveState(gpb, rgb_mask);
		gpb.SetVertexShader(vs);
		gpb.SetFragmentShader(fs);
		pipeline = gpb.Create(m_device, g_vulkan_shader_cache->GetPipelineCache(true), false);
		if (pipeline != VK_NULL_HANDLE)
			Vulkan::SetObjectName(m_device, pipeline, "Stencil counter resolve (mask=%x)", rgb_mask);
	}
	if (fs != VK_NULL_HANDLE)
		vkDestroyShaderModule(m_device, fs, nullptr);
	if (vs != VK_NULL_HANDLE)
		vkDestroyShaderModule(m_device, vs, nullptr);
	return pipeline;
}

bool GSDeviceVK::DrawStencilCounter(GSHWDrawConfig& config)
{
	// GSStencilCounter.h. Three steps, each in its own pass: a copy of the target's draw area, which
	// is the Cd the count is added to; the draw itself, counting into a stencil cleared over the draw
	// area, with colour writes limited to alpha; and the resolve, (Cd + step * count) mod 256 into the
	// RGB channels the draw writes. The draw is the renderer's own pipeline with the colour-clip copy,
	// the blend and RGB taken out and the stencil op put in, so its coverage and depth test are the
	// colour road's.
	GSTextureVK* const rt = static_cast<GSTextureVK*>(config.rt);
	if (!rt || rt->GetFormat() != GSTexture::Format::Color || config.ps.HasColorROV() || config.ps.HasDepthROV())
		return false;

	const u32 rgb_mask = config.colormask.wrgba & 7u;
	const bool writes_alpha = config.colormask.wa;
	const GSVector2i rtsize = rt->GetSize();
	const GSVector4i area = config.drawarea;
	if (rgb_mask == 0 || area.rempty() || GetStencilCounterResolvePipeline(rgb_mask) == VK_NULL_HANDLE)
		return false;

	// Temporaries first, so that failing to make one leaves the colour road with nothing changed.
	GSTextureVK* ds = static_cast<GSTextureVK*>(config.ds);
	if (ds && !ds->HasStencilAspect())
		return false;
	GSTextureVK* const temp_ds = ds ? nullptr : static_cast<GSTextureVK*>(CreateDepthStencil(rtsize, false, true, true));
	if (!ds && !temp_ds)
		return false;
	if (temp_ds)
		ds = temp_ds;
	if (area.z > ds->GetWidth() || area.w > ds->GetHeight())
	{
		if (temp_ds)
			Recycle(temp_ds);
		return false;
	}
	GSTextureVK* const cd = static_cast<GSTextureVK*>(CreateTexture(rtsize.x, rtsize.y, 1, GSTexture::Format::Color, true));
	if (!cd || ds->GetStencilView() == VK_NULL_HANDLE)
	{
		if (cd)
			Recycle(cd);
		if (temp_ds)
			Recycle(temp_ds);
		return false;
	}

	GL_PUSH("Stencil counter: %u+ %u- step %02x%02x%02x {%d,%d %dx%d}", config.stencil_counter.minus_start / 3,
		(config.nindices - config.stencil_counter.minus_start) / 3, config.stencil_counter.step[0],
		config.stencil_counter.step[1], config.stencil_counter.step[2], area.left, area.top, area.width(), area.height());

	// The stencil is about to hold the count, not a destination-alpha copy.
	m_date_copy.valid = false;
	EndRenderPass();

	// A clear still pending on either target lands now: the copy reads the target, and the counter
	// pass covers the draw area only.
	const VkCommandBuffer setup_cmdbuf = GetCurrentCommandBuffer();
	if (rt->GetState() == GSTexture::State::Cleared)
		rt->CommitClear(setup_cmdbuf);
	rt->SetState(GSTexture::State::Dirty);
	if (!temp_ds)
	{
		if (ds->GetState() == GSTexture::State::Cleared)
			ds->CommitClear(setup_cmdbuf);
		ds->SetState(GSTexture::State::Dirty);
	}

	DoCopyRect(rt, cd, area, area.left, area.top);

	// The count. The pipeline is the draw's own: same vertex shader, pixel shader (which cannot discard;
	// SetupStencilCounterDraw saw to that) and depth test.
	SetVSConstantBuffer(config.cb_vs);
	SetPSConstantBuffer(config.cb_ps);
	PSSetShaderResource(TFX_TEXTURE_TEXTURE, nullptr, false);
	PSSetShaderResource(TFX_TEXTURE_PALETTE, nullptr, false);
	PSSetShaderResource(TFX_TEXTURE_RT, nullptr, false);
	PSSetShaderResource(TFX_TEXTURE_DEPTH, nullptr, false);
	PipelineSelector& pipe = m_pipeline_selector;
	UpdateHWPipelineSelector(config, pipe);
	pipe.ps.colclip_hw = 0;
	pipe.ps.no_color = !writes_alpha;
	pipe.ps.no_color1 = 1;
	pipe.bs = {};
	pipe.cms.key = 0;
	pipe.cms.wa = writes_alpha;
	pipe.rt = writes_alpha;
	pipe.ds = true;
	SetDepthStencilSlot(pipe, IsStencilSlot(ds));
	pipe.dss.zwe = 0;
	pipe.dss.date = 0;
	pipe.dss.date_one = 0;
	pipe.dss.alpha_bit_stencil = 0;
	pipe.feedback_loop_flags = FeedbackLoopFlag_None;
	pipe.raster_order = 0;

	UploadHWDrawVerticesAndIndices(config);
	OMSetRenderTargets(writes_alpha ? rt : nullptr, ds, config.scissor, FeedbackLoopFlag_None);
	// The vertex constants place the draw in the target's coordinates, which a depth-only framebuffer
	// would size from the depth buffer.
	SetViewport({0.0f, 0.0f, static_cast<float>(rtsize.x), static_cast<float>(rtsize.y), 0.0f, 1.0f});

	// Stencil load and store ops equal to depth's: Mali wants them equal (GetRenderPass). The stencil is
	// cleared over the draw area inside the pass, so a pass restarted mid-draw loads what it had.
	const VkAttachmentLoadOp ds_load = temp_ds ? VK_ATTACHMENT_LOAD_OP_DONT_CARE : VK_ATTACHMENT_LOAD_OP_LOAD;
	const VkRenderPass count_rp = GetRenderPass(writes_alpha ? rt->GetVkFormat() : VK_FORMAT_UNDEFINED,
		ds->GetVkFormat(), writes_alpha ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_DONT_CARE,
		writes_alpha ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE, ds_load,
		VK_ATTACHMENT_STORE_OP_STORE, ds_load, VK_ATTACHMENT_STORE_OP_STORE);
	BeginRenderPass(count_rp, area);
	{
		const VkClearAttachment ca = {VK_IMAGE_ASPECT_STENCIL_BIT, 0u, {.depthStencil = {0.0f, 0u}}};
		const VkClearRect rc = {{{area.left, area.top}, {static_cast<u32>(area.width()), static_cast<u32>(area.height())}},
			0u, 1u};
		if (m_emitter)
			m_emitter->RecordOpen();
		vkCmdClearAttachments(GetCurrentCommandBuffer(), 1, &ca, 1, &rc);
	}

	const u32 minus_start = config.stencil_counter.minus_start;
	pipe.stencil_counter = 1;
	if (minus_start > 0 && BindDrawPipeline(pipe))
		Draw(config, 0, static_cast<int>(minus_start));
	pipe.stencil_counter = 2;
	if (minus_start < config.nindices && BindDrawPipeline(pipe))
		Draw(config, static_cast<int>(minus_start), static_cast<int>(config.nindices - minus_start));
	pipe.stencil_counter = 0;
	EndRenderPass();

	// The resolve: one full-area triangle, (Cd + step * count) mod 256 per written RGB channel.
	ds->TransitionToLayout(GSTextureVK::Layout::ShaderReadOnly);
	cd->TransitionToLayout(GSTextureVK::Layout::ShaderReadOnly);
	ds->SetUseFenceCounter(GetCurrentFenceCounter());
	cd->SetUseFenceCounter(GetCurrentFenceCounter());
	OMSetRenderTargets(rt, nullptr, area);
	BeginRenderPass(m_utility_color_render_pass_load, area);

	VkCommandBuffer cmdbuf = GetCurrentCommandBuffer();
	Vulkan::DescriptorSetUpdateBuilder dsub;
	bool textures_bound = true;
	if (m_use_push_descriptors)
	{
		dsub.AddCombinedImageSamplerDescriptorWrite(VK_NULL_HANDLE, 0, cd->GetView(), m_point_sampler, cd->GetVkLayout());
		dsub.AddCombinedImageSamplerDescriptorWrite(
			VK_NULL_HANDLE, 1, ds->GetStencilView(), m_point_sampler, ds->GetVkLayout());
		dsub.PushUpdate(cmdbuf, VK_PIPELINE_BIND_POINT_GRAPHICS, m_stencil_counter_pipeline_layout, 0, false);
	}
	else
	{
		VkDescriptorSet set = AllocateDescriptorSetFromFramePool(m_stencil_counter_ds_layout);
		if (set == VK_NULL_HANDLE)
		{
			ExecuteCommandBufferAndRestartRenderPass(false, "Out of stencil counter descriptors");
			cmdbuf = GetCurrentCommandBuffer();
			set = AllocateDescriptorSetFromFramePool(m_stencil_counter_ds_layout);
		}
		if (set == VK_NULL_HANDLE)
		{
			// The resolve is left out, and the target keeps its RGB without this draw's count.
			Console.Error("VK: Failed to allocate the stencil counter resolve's descriptor set");
			textures_bound = false;
		}
		else
		{
			dsub.AddCombinedImageSamplerDescriptorWrite(set, 0, cd->GetView(), m_point_sampler, cd->GetVkLayout());
			dsub.AddCombinedImageSamplerDescriptorWrite(set, 1, ds->GetStencilView(), m_point_sampler, ds->GetVkLayout());
			dsub.Update(m_device);
			vkCmdBindDescriptorSets(
				cmdbuf, VK_PIPELINE_BIND_POINT_GRAPHICS, m_stencil_counter_pipeline_layout, 0, 1, &set, 0, nullptr);
		}
	}

	if (textures_bound)
	{
		const VkViewport viewport = {0.0f, 0.0f, static_cast<float>(rtsize.x), static_cast<float>(rtsize.y), 0.0f, 1.0f};
		const VkRect2D scissor = {{area.left, area.top}, {static_cast<u32>(area.width()), static_cast<u32>(area.height())}};
		const u32 step[4] = {config.stencil_counter.step[0], config.stencil_counter.step[1], config.stencil_counter.step[2], 0};
		vkCmdBindPipeline(cmdbuf, VK_PIPELINE_BIND_POINT_GRAPHICS, GetStencilCounterResolvePipeline(rgb_mask));
		vkCmdSetViewport(cmdbuf, 0, 1, &viewport);
		vkCmdSetScissor(cmdbuf, 0, 1, &scissor);
		vkCmdPushConstants(cmdbuf, m_stencil_counter_pipeline_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(step), step);
		g_perfmon.Put(GSPerfMon::DrawCalls, 1);
		vkCmdDraw(cmdbuf, 3, 1, 0, 0);
	}

	// Everything bound above went around the state cache, so the next draw binds its own again.
	m_current_pipeline_layout = PipelineLayout::Undefined;
	m_dirty_flags |= DIRTY_FLAG_PIPELINE | DIRTY_FLAG_VIEWPORT | DIRTY_FLAG_SCISSOR;

	Recycle(cd);
	if (temp_ds)
		Recycle(temp_ds);

	config.colclip_mode = GSHWDrawConfig::ColClipMode::NoModify;
	GL_POP();
	return true;
}

void GSDeviceVK::SetupDATE(GSTexture* rt, GSTexture* ds, SetDATM datm, const GSVector4i& bbox)
{
	g_perfmon.Put(GSPerfMon::TextureCopies, 1);

	GL_PUSH("SetupDATE {%d,%d} %dx%d", bbox.left, bbox.top, bbox.width(), bbox.height());

	const GSVector2i size(ds->GetSize());
	const GSVector4 src = GSVector4(bbox) / GSVector4(size).xyxy();
	const GSVector4 dst = src * 2.0f - 1.0f;
	const GSVertexPT1 vertices[] = {
		{GSVector4(dst.x, -dst.y, 0.5f, 1.0f), GSVector2(src.x, src.y)},
		{GSVector4(dst.z, -dst.y, 0.5f, 1.0f), GSVector2(src.z, src.y)},
		{GSVector4(dst.x, -dst.w, 0.5f, 1.0f), GSVector2(src.x, src.w)},
		{GSVector4(dst.z, -dst.w, 0.5f, 1.0f), GSVector2(src.z, src.w)},
	};

	// sfex3 (after the capcom logo), vf4 (first menu fading in), ffxii shadows, rumble roses shadows, persona4 shadows
	EndRenderPass();
	SetUtilityTexture(rt, m_point_sampler);
	OMSetRenderTargets(nullptr, ds, bbox);
	IASetVertexBuffer(vertices, sizeof(vertices[0]), 4);
	SetPipeline(GetConvertPipeline(SetDATMShader(datm)));
	BeginClearRenderPass(m_date_setup_render_pass, bbox, 0.0f, 0);
	if (ApplyUtilityState())
		DrawPrimitive();

	EndRenderPass();
}

GSTextureVK* GSDeviceVK::SetupPrimitiveTrackingDATE(GSHWDrawConfig& config)
{
	g_perfmon.Put(GSPerfMon::TextureCopies, 1);

	// How this is done:
	// - can't put a barrier for the image in the middle of the normal render pass, so that's out
	// - so, instead of just filling the int texture with INT_MAX, we sample the RT and use -1 for failing values
	// - then, instead of sampling the RT with DATE=1/2, we just do a min() without it, the -1 gets preserved
	// - then, the DATE=3 draw is done as normal
	GL_INS("Setup DATE Primitive ID Image for {%d,%d}-{%d,%d}", config.drawarea.left, config.drawarea.top,
		config.drawarea.right, config.drawarea.bottom);

	const GSVector2i rtsize(config.rt->GetSize());
	GSTextureVK* image =
		static_cast<GSTextureVK*>(CreateRenderTarget(rtsize.x, rtsize.y, GSTexture::Format::PrimID, false));
	if (!image)
		return nullptr;

	EndRenderPass();

	// setup the fill quad to prefill with existing alpha values
	SetUtilityTexture(config.rt, m_point_sampler);
	OMSetRenderTargets(image, config.ds, config.drawarea);

	// if the depth target has been cleared, we need to preserve that clear
	const VkAttachmentLoadOp ds_load_op = GetLoadOpForTexture(static_cast<GSTextureVK*>(config.ds));
	const u32 ds = (config.ds ? 1 : 0);

	if (ds_load_op == VK_ATTACHMENT_LOAD_OP_CLEAR)
	{
		VkClearValue cv[2] = {};
		cv[1].depthStencil.depth = static_cast<GSTextureVK*>(config.ds)->GetClearDepth();
		cv[1].depthStencil.stencil = 1;
		BeginClearRenderPass(m_primid_image_setup_render_passes[ds][1], GSVector4i::loadh(rtsize), cv, 2);
	}
	else
	{
		BeginRenderPass(m_primid_image_setup_render_passes[ds][0], config.drawarea);
	}

	// draw the quad to prefill the image
	const GSVector4 src = GSVector4(config.drawarea) / GSVector4(rtsize).xyxy();
	const GSVector4 dst = src * 2.0f - 1.0f;
	const GSVertexPT1 vertices[] = {
		{GSVector4(dst.x, -dst.y, 0.5f, 1.0f), GSVector2(src.x, src.y)},
		{GSVector4(dst.z, -dst.y, 0.5f, 1.0f), GSVector2(src.z, src.y)},
		{GSVector4(dst.x, -dst.w, 0.5f, 1.0f), GSVector2(src.x, src.w)},
		{GSVector4(dst.z, -dst.w, 0.5f, 1.0f), GSVector2(src.z, src.w)},
	};
	const VkPipeline pipeline = m_primid_image_setup_pipelines[ds][static_cast<u8>(config.datm)];
	SetPipeline(pipeline);
	IASetVertexBuffer(vertices, sizeof(vertices[0]), std::size(vertices));
	if (ApplyUtilityState())
		DrawPrimitive();

	// image is now filled with either -1 or INT_MAX, so now we can do the prepass
	UploadHWDrawVerticesAndIndices(config);

	// primid texture will get re-bound, so clear it since we're using push descriptors
	PSSetShaderResource(3, m_null_texture.get(), false);

	// cut down the configuration for the prepass, we don't need blending or any feedback loop
	PipelineSelector& pipe = m_pipeline_selector;
	UpdateHWPipelineSelector(config, pipe);
	pipe.dss.zwe = false;
	pipe.cms.wrgba = 0;
	pipe.bs = {};
	pipe.feedback_loop_flags = FeedbackLoopFlag_None;
	pipe.rt = true;
	pipe.ps.blend_a = pipe.ps.blend_b = pipe.ps.blend_c = pipe.ps.blend_d = false;
	pipe.ps.no_color = false;
	pipe.ps.no_color1 = true;
	if (BindDrawPipeline(pipe))
		Draw(config);

	// image is initialized/prepass is done, so finish up and get ready to do the "real" draw
	EndRenderPass();

	// .. by setting it to DATE=3
	config.ps.date = 3;
	config.alpha_second_pass.ps.date = 3;

	// and bind the image to the primitive sampler
	image->TransitionToLayout(GSTextureVK::Layout::ShaderReadOnly);
	PSSetShaderResource(3, image, false);
	return image;
}

void GSDeviceVK::DropRunSnapshot()
{
	if (m_run_snapshot.tex)
		Recycle(m_run_snapshot.tex);
	m_run_snapshot = {};
}

bool GSDeviceVK::DateCopyLive(const GSHWDrawConfig& config)
{
	return m_date_copy.valid && InRenderPass() && m_date_copy.pass_serial == m_render_pass_serial &&
	       m_date_copy.rt == config.rt && m_date_copy.ds == config.ds;
}

void GSDeviceVK::DoRenderHW(GSHWDrawConfig& config)
{
	if (IsPresentHeld()) [[unlikely]]
		PresentHeld(0);

	// What the draw writes makes those bits of the kept target copy stale (GSRunSnapshot.h). The draw's own decision
	// reads the set as it stood before.
	const u8 snapshot_stale = m_run_snapshot.stale;
	if (m_run_snapshot.tex)
		m_run_snapshot.stale |= GSRunSnapshot::DrawWrites(config);

	// Mid-frame kick (see m_render_passes_since_submit in the header): while a
	// readback-prone frame is recording, submit the work recorded so far once enough of it has
	// piled up, so the GPU executes it while the GS thread records the rest instead of starting
	// only when the readback fence-waits on it. Draw entry is the safe spot: nothing is staged
	// yet, and every binding below re-applies via dirty flags.
	//
	// A kick happens only at a render-pass boundary: with no pass open, or when the draw shares
	// neither target with the open pass and so ends it anyway (the keep-the-pass test further
	// down). Ending a pass the draw would have continued costs a tile store on a tiler, so a draw
	// that keeps either target never kicks. A colour-clip target in progress or an ROV draw
	// changes which image the draw binds, so neither is predicted and both wait for the next
	// boundary. Most passes end at a target switch rather than with no pass open, so without
	// that boundary many readback frames never kick before their readback at all.
	//
	// A kick needs READBACK_KICK_PASSES unsubmitted passes, the open one included. Every submit sleeps
	// in the driver on Android's Adreno drivers, and the governor answers the sleeps by lowering
	// the GS thread's clock, so kicking at every boundary costs more there than the earlier
	// start saves.
	//
	// Frames count as readback-prone for READBACK_WINDOW_FRAMES after a synchronous readback,
	// so a game that never reads back sees zero change.
	//
	// Do not read the threshold as a submit budget. It sets how often we *offer* to kick;
	// what we get is decided by the fence gate below, and that gate binds by a wide margin.
	// With three command buffers only two submissions can be in flight, so a third kick
	// needs the first to have retired. Measured on Rogue Galaxy (M2/Honeykrisp, 60 frames,
	// ~116 RPs/frame): the arithmetic "RPs-per-frame / threshold" predicts ~14 kicks/frame
	// and the real number is 2, because ~3300 of ~3400 offers find the next command buffer
	// still executing. So raising the threshold buys far less than it looks like it should.
	// Sweeping it 8->16 measured -2% total GPU stall on Rogue Galaxy and +12% on OutRun 2006.
	//
	// Many readbacks come at the end of one long pass -- the frame buffer's, hundreds of draws
	// long (SOCOM II probes it after 807 draws in 4 passes, Metal Gear Solid 3 reads after an
	// 826-draw pass, The Punisher after a 235-draw one) -- so a pass boundary never comes and the
	// whole pass waits for the readback's submit. In a readback-prone frame the kick also ends a
	// pass once the draws since the last submit reach the in-pass spacing, so the GPU starts on them
	// while the GS thread records the rest. Ending a pass changes no pixel: the next draw begins a
	// new one that loads the targets. It costs a store and a load of the pass's attachments on a
	// tiler, which is why it waits for that many draws rather than kicking at every one.
	//
	// The device prices the spacing for itself (ReadbackKickSpacing, set at each present; each submit
	// sets the next offer to it). Kicking every N of a frame's D draws costs the GS thread about
	// (D / N) * k, k being what a kick has cost it, and leaves a read about N * w to wait for, w being
	// the readback wait owed to each draw still unfinished on the GPU when the read began
	// (NoteReadbackWait); the sum is least at N = sqrt(D * k / w). A kick costs the GS thread 0.05
	// to 0.16 ms on the RG 476H, RG 55G1 and SD865 and about 0.4 ms on the Retroid Pocket Duo, so the
	// Duo kicks less often. A read that waits for its own work, with fewer than half a kick's worth
	// of draws unfinished, prices no kick: The Punisher reads at the start of a frame and waits about
	// 1 ms on the Duo whether the frame before kicked or not. The wait per draw does not shrink as
	// kicks are added; the time budget this replaced compared kicks with the whole wait, which they
	// shrink, and stopped kicking after about 28 a frame on The Getaway (RG 476H).
	// While a present is held the GPU has work, and a submit would have to make that present first.
	const bool near_readback = NearReadback() && !IsPresentHeld();
	const bool no_pass_state = !config.ps.HasColorROV() && !config.ps.HasDepthROV() && !g_gs_device->GetColorClipTexture();
	const bool at_pass_boundary = !InRenderPass() ||
		(no_pass_state && !(config.rt && config.rt == m_current_render_target) && !(config.ds && config.ds == m_current_depth_target));
	if (at_pass_boundary && HasPendingPacingChain() && !IsPresentHeld()) [[unlikely]]
	{
		EndRenderPass();
		ExecuteCommandBuffer(WaitType::None);
	}
	const u32 unsubmitted_passes = m_render_passes_since_submit + (InRenderPass() ? 1u : 0u);
	const bool kick_at_boundary = at_pass_boundary && unsubmitted_passes >= READBACK_KICK_PASSES;
	// After the gate refuses an in-pass kick, the next offer waits a few draws: offering at every draw
	// would ask the driver for two fence states per draw while the GPU is behind.
	const bool kick_in_pass = no_pass_state && m_draws_since_submit >= m_next_in_pass_kick_offer;
	if (near_readback && (kick_at_boundary || kick_in_pass))
	{
		// The kick must never block: submitting cycles to the next command buffer, and
		// ActivateCommandBuffer fence-waits if that buffer's previous submission is still
		// executing — a hidden GPU-sync worse than the backlog the kick drains. Only kick
		// when the next buffer is verifiably complete; otherwise keep recording and retry
		// at the next boundary.
		ScanForCommandBufferCompletion();
		const u32 next_buffer = m_command_ring.Next(m_current_frame);
		if (ReuseAfter(next_buffer) <= m_completed_fence_counter)
		{
			const u64 kick_start = GetCPUTicks();
			if (at_pass_boundary)
			{
				// Submitting does not close an open pass, and this one ends at this draw anyway.
				EndRenderPass();
				ExecuteCommandBuffer(WaitType::None);
			}
			else
			{
				// The draw continues the open pass, so the pass is begun again on the same targets after the submit: the
				// draws after this one find the pass they would have found without the kick. Whether the kick fires
				// depends on the GPU's progress (the fence gate), and the row emitter's decisions read the pass
				// (RowIsPlain), so it must not change it.
				ExecuteCommandBufferAndRestartRenderPass(false, nullptr);
			}
			const u64 kick_ns = (GetCPUTicks() - kick_start) * 1000000000ull / GetTickFrequency();
			m_kick_ns = m_kick_ns ? (m_kick_ns * 7 + kick_ns) / 8 : kick_ns;
		}
		else if (kick_in_pass)
		{
			m_next_in_pass_kick_offer = m_draws_since_submit + 32;
		}
	}

	m_draws_since_submit++;
	m_frame_draws++;

	// The shared destination-alpha stencil copy (GSAlphaBitLogicOp.h) survives only draws that keep
	// it true: DATE draws sharing it, and logic-op marks, which write it where they write the bit.
	// Any other draw that writes alpha drops it. A draw on other targets ends the pass, which drops
	// it too (DateCopyLive).
	if (m_date_copy.valid && config.date_copy == GSAlphaBitLogicOp::NoDateCopy &&
		config.colormask.logic_op == GSAlphaBitLogicOp::Off &&
		(config.colormask.wa || (config.alpha_second_pass.enable && config.alpha_second_pass.colormask.wa)))
	{
		m_date_copy.valid = false;
	}

	if (config.stencil_counter.enable && DrawStencilCounter(config))
		return;

	// The kept copy serves the pass it was taken for, on that pass's target. Every write to the
	// target from outside this function ends the pass, marks the copy stale, or is still pending
	// on the texture (GSRunSnapshot::Live).
	const bool snapshot_pass_open = m_run_snapshot.tex && InRenderPass() &&
	                                m_run_snapshot.pass_serial == m_render_pass_serial &&
	                                m_run_snapshot.rt == m_current_render_target;
	const bool snapshot_live = GSRunSnapshot::Live(m_run_snapshot.tex != nullptr, snapshot_pass_open,
		snapshot_pass_open && m_current_render_target->GetState() == GSTexture::State::Dirty,
		g_gs_device->GetColorClipTexture() != nullptr);
	if (m_run_snapshot.tex && !snapshot_live)
		DropRunSnapshot();

	const GSVector2i rtsize(config.rt ? config.rt->GetSize() : config.ds->GetSize());
	GSTextureVK* draw_rt = config.ps.HasColorROV() ? nullptr : static_cast<GSTextureVK*>(config.rt);
	GSTextureVK* draw_ds = config.ps.HasDepthROV() ? nullptr : static_cast<GSTextureVK*>(config.ds);
	GSTextureVK* draw_rt_rov = config.ps.HasColorROV() ? static_cast<GSTextureVK*>(config.rt) : nullptr;
	GSTextureVK* draw_ds_rov = config.ps.HasDepthROV() ? static_cast<GSTextureVK*>(config.ds) : nullptr;
	GSTextureVK* draw_rt_clone = nullptr;
	GSTextureVK* colclip_rt = static_cast<GSTextureVK*>(g_gs_device->GetColorClipTexture());

	// A counter draw the renderer asked to have drawn at native resolution (GSHWDrawConfig::colclip_native_scale):
	// the colclip target, and a point-sampled copy of the depth buffer it tests against, are made at the target's
	// size divided by its scale, and the resolve stretches the result back with point sampling. Only a fresh
	// convert-and-resolve draw qualifies, since an existing colclip target already has the full size.
	const bool native = config.colclip_native_scale > 1.0f && config.ps.colclip_hw && !colclip_rt &&
	                    config.colclip_mode == GSHWDrawConfig::ColClipMode::ConvertAndResolve && config.rt &&
	                    config.rt->GetState() == GSTexture::State::Dirty;
	const float native_div = native ? config.colclip_native_scale : 1.0f;
	const GSVector2i draw_size = native ?
		GSVector2i(static_cast<int>(std::ceil(rtsize.x / native_div)), static_cast<int>(std::ceil(rtsize.y / native_div))) :
		rtsize;
	const auto to_draw_size = [native, native_div](const GSVector4i& r) {
		if (!native)
			return r;
		return GSVector4i(static_cast<int>(std::floor(r.x / native_div)), static_cast<int>(std::floor(r.y / native_div)),
			static_cast<int>(std::ceil(r.z / native_div)), static_cast<int>(std::ceil(r.w / native_div)));
	};
	GSTextureVK* const full_ds = draw_ds;
	GSTextureVK* native_ds = nullptr;

	// stream buffer in first, in case we need to exec
	SetVSConstantBuffer(config.cb_vs);
	SetPSConstantBuffer(config.cb_ps);

	// bind textures before checking the render pass, in case we need to transition them
	if (config.tex)
	{
		PSSetShaderResource(TFX_TEXTURE_TEXTURE, config.tex, config.tex != config.rt && config.tex != config.ds);
		PSSetSampler(config.sampler);
	}
	if (config.pal)
		PSSetShaderResource(TFX_TEXTURE_PALETTE, config.pal, true);

	if (config.blend.constant_enable)
		SetBlendConstants(config.blend.constant);

	if (config.topology == GSHWDrawConfig::Topology::Line)
		SetLineWidth(config.line_expand ? config.cb_ps.ScaleFactor.z : 1.0f);

	// Primitive ID tracking DATE setup.
	// Needs to be done before
	GSTextureVK* date_image = nullptr;
	if (config.destination_alpha == GSHWDrawConfig::DestinationAlphaMode::PrimIDTracking)
	{
		// If we have a colclip in progress, we need to use the colclip texture, but we can't check this later as there's a chicken/egg problem with the pipe setup.
		GSTexture* backup_rt = config.rt;

		if (colclip_rt)
			config.rt = colclip_rt;

		date_image = SetupPrimitiveTrackingDATE(config);
		if (!date_image)
		{
			Console.Warning("VK: Failed to allocate DATE image, aborting draw.");
			return;
		}

		config.rt = backup_rt;
	}

	// figure out the pipeline
	PipelineSelector& pipe = m_pipeline_selector;
	UpdateHWPipelineSelector(config, pipe);

	// now blit the colclip texture back to the original target
	if (colclip_rt)
	{
		if (config.colclip_mode == GSHWDrawConfig::ColClipMode::EarlyResolve)
		{
			GL_PUSH("Blit ColorClip back to RT");

			EndRenderPass();
			colclip_rt->TransitionToLayout(GSTextureVK::Layout::ShaderReadOnly);

			draw_rt = static_cast<GSTextureVK*>(config.rt);
			OMSetRenderTargets(draw_rt, draw_ds, GSVector4i::loadh(rtsize), static_cast<FeedbackLoopFlag>(pipe.feedback_loop_flags));

			// if this target was cleared and never drawn to, perform the clear as part of the resolve here.
			if (draw_rt->GetState() == GSTexture::State::Cleared)
			{
				alignas(16) VkClearValue cvs[2];
				u32 cv_count = 0;
				GSVector4::store<true>(&cvs[cv_count++].color, draw_rt->GetClearForFormat());
				if (draw_ds)
					cvs[cv_count++].depthStencil = {draw_ds->GetClearDepth(), 1};

				BeginClearRenderPass(GetTFXRenderPass(true, DepthSlot(pipe), false, false, pipe.IsRTFeedbackLoop(),
										 pipe.IsTestingAndSamplingDepth(), VK_ATTACHMENT_LOAD_OP_CLEAR,
										 pipe.ds ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_DONT_CARE),
					draw_rt->GetRect(), cvs, cv_count);
				draw_rt->SetState(GSTexture::State::Dirty);
			}
			else
			{
				BeginRenderPass(GetTFXRenderPass(true, DepthSlot(pipe), false, false, pipe.IsRTFeedbackLoop(),
									pipe.IsTestingAndSamplingDepth(), VK_ATTACHMENT_LOAD_OP_LOAD,
									pipe.ds ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_DONT_CARE),
					draw_rt->GetRect());
			}

			const GSVector4 drawareaf = GSVector4(config.colclip_update_area);
			const GSVector4 sRect(drawareaf / GSVector4(rtsize).xyxy());
			SetPipeline(m_colclip_finish_pipelines[DepthSlot(pipe)][pipe.IsRTFeedbackLoop()]);
			SetUtilityTexture(colclip_rt, m_point_sampler);
			DrawStretchRect(sRect, drawareaf, rtsize);

			Recycle(colclip_rt);
			g_gs_device->SetColorClipTexture(nullptr);

			colclip_rt = nullptr;
			draw_rt = config.ps.HasColorROV() ? nullptr : static_cast<GSTextureVK*>(config.rt);
		}
		else
		{
			pipe.ps.colclip_hw = 1;
			draw_rt = colclip_rt;
		}
	}

	// Destination Alpha Setup
	const bool need_barrier = config.require_one_barrier || (config.require_full_barrier && m_features.texture_barrier);
	switch (config.destination_alpha)
	{
		case GSHWDrawConfig::DestinationAlphaMode::Off: // No setup
		case GSHWDrawConfig::DestinationAlphaMode::Full: // No setup
		case GSHWDrawConfig::DestinationAlphaMode::PrimIDTracking: // Setup is done below
			break;
		case GSHWDrawConfig::DestinationAlphaMode::StencilOne: // setup is done below
		{
			// we only need to do the setup here if we don't have barriers, in which case do full DATE.
			if (!need_barrier)
			{
				SetupDATE(draw_rt, config.ds, config.datm, config.drawarea);
				config.destination_alpha = GSHWDrawConfig::DestinationAlphaMode::Stencil;
			}
		}
		break;

		case GSHWDrawConfig::DestinationAlphaMode::Stencil:
			if (config.date_copy == GSAlphaBitLogicOp::NoDateCopy)
			{
				SetupDATE(draw_rt, config.ds, config.datm, config.drawarea);
			}
			else if (!DateCopyLive(config) || m_date_copy.datm != config.datm)
			{
				// Built over the whole target, since the draws that share it can land anywhere.
				m_date_copy.valid = false;
				SetupDATE(draw_rt, config.ds, config.datm, GSVector4i::loadh(rtsize));
				// The pass this opens holds the run that used to read the target, and Turnip never tiles
				// a pass holding a declared feedback loop. Without a read left in it the driver's
				// autotuner may tile it, which is slower here. Declaring the loop on this one draw keeps
				// the pass untiled, for one wait per run.
				if (draw_rt && UseFeedbackLoopLayout())
				{
					pipe.feedback_loop_flags |= FeedbackLoopFlag_ReadAndWriteRT;
					m_declare_rt_loop_without_read = true;
				}
			}
			break;
	}

	// Switch to colclip target for colclip hw rendering
	if (pipe.ps.colclip_hw)
	{
		if (!colclip_rt)
		{
			config.colclip_update_area = config.drawarea;
			EndRenderPass();
			colclip_rt = static_cast<GSTextureVK*>(CreateFeedbackTarget(draw_size.x, draw_size.y, GSTexture::Format::ColorClip, false));
			if (!colclip_rt)
			{
				Console.Warning("VK: Failed to allocate ColorClip render target, aborting draw.");

				if (date_image)
					Recycle(date_image);

				GL_POP();
				return;
			}
			g_gs_device->SetColorClipTexture(static_cast<GSTexture*>(colclip_rt));

			// propagate clear value through if the colclip render is the first
			if (draw_rt->GetState() == GSTexture::State::Cleared)
			{
				colclip_rt->SetState(GSTexture::State::Cleared);
				colclip_rt->SetClearColor(draw_rt->GetClearColor());

				// If depth is cleared, we need to commit it, because we're only going to draw to the active part of the FB.
				if (draw_ds && draw_ds->GetState() == GSTexture::State::Cleared && !config.drawarea.eq(GSVector4i::loadh(rtsize)))
					draw_ds->CommitClear(GetCurrentCommandBuffer());
			}
			else if (draw_rt->GetState() == GSTexture::State::Dirty)
			{
				GL_PUSH_("ColorClip Render Target Setup");
				draw_rt->TransitionToLayout(GSTextureVK::Layout::ShaderReadOnly);
			}

			// we're not drawing to the RT, so we can use it as a source
			if (config.require_one_barrier && !m_features.texture_barrier)
				PSSetShaderResource(2, draw_rt, true);
		}
		draw_rt = colclip_rt;
	}

	// clear texture binding when it's bound to RT or DS.
	if (!config.tex && ((config.rt && static_cast<GSTextureVK*>(config.rt) == m_tfx_textures[0]) ||
						   (config.ds && static_cast<GSTextureVK*>(config.ds) == m_tfx_textures[0])))
	{
		PSSetShaderResource(0, nullptr, false);
	}

	if (native && full_ds)
	{
		// DoStretchRect, not StretchRect: the latter flushes deferred draws, and this is one of them.
		// The depth-output flag is what makes the copy write depth at all.
		EndRenderPass();
		native_ds = static_cast<GSTextureVK*>(CreateDepthStencil(draw_size, false, true, full_ds->HasStencilAspect()));
		if (!native_ds)
		{
			Console.Warning("VK: Failed to allocate native-resolution depth buffer, aborting draw.");
			Recycle(colclip_rt);
			g_gs_device->SetColorClipTexture(nullptr);
			GL_POP();
			return;
		}
		DoStretchRect(static_cast<GSTexture*>(full_ds), GSVector4(0, 0, 1, 1), static_cast<GSTexture*>(native_ds),
			GSVector4(GSVector4i::loadh(draw_size)), ShaderConvertSelector(ShaderConvert::DEPTH_COPY, 0xf, true), Nearest);
		draw_ds = native_ds;
	}

	// render pass restart optimizations
	if (colclip_rt && (config.colclip_mode == GSHWDrawConfig::ColClipMode::ConvertAndResolve || config.colclip_mode == GSHWDrawConfig::ColClipMode::ConvertOnly))
	{
		// colclip hw requires blitting.
		EndRenderPass();
	}
	else if (InRenderPass() &&
		((draw_rt && m_current_render_target == draw_rt) ||
		(draw_ds && m_current_depth_target == draw_ds)))
	{
		// avoid restarting the render pass just to switch from rt+depth to rt and vice versa
		// keep the depth even if doing colclip hw draws, because the next draw will probably re-enable depth.
		if (!(draw_rt || draw_rt_rov) && m_current_render_target && config.tex != m_current_render_target &&
			draw_ds && m_current_render_target->GetSize() == draw_ds->GetSize())
		{
			draw_rt = m_current_render_target;
			m_pipeline_selector.rt = true;
		}
		else if (!(draw_ds || draw_ds_rov) && m_current_depth_target && config.tex != m_current_depth_target &&
			draw_rt && m_current_depth_target->GetSize() == draw_rt->GetSize())
		{
			draw_ds = m_current_depth_target;
			m_pipeline_selector.ds = true;
			SetDepthStencilSlot(m_pipeline_selector, IsStencilSlot(draw_ds));
		}

		// Keep the open pass's feedback bits across a run of draws on the same target, as the
		// renderer decided (GSDrawRoad.h). Per target: a draw that keeps the RT but swaps the depth
		// buffer must not inherit the old depth feedback layout.
		if (config.road.carry_rt && draw_rt && m_current_render_target == draw_rt)
			pipe.feedback_loop_flags |= m_current_framebuffer_feedback_loop & FeedbackLoopFlag_ReadAndWriteRT;
		if (config.road.carry_depth && draw_ds && m_current_depth_target == draw_ds)
		{
			pipe.feedback_loop_flags |= (m_current_framebuffer_feedback_loop &
				(FeedbackLoopFlag_ReadAndWriteDepth | FeedbackLoopFlag_ReadDepth));
		}
	}

	if (draw_rt && config.road.clone_rt)
	{
		// Requires a copy of the RT: the kept one where it still holds what this draw reads
		// (GSRunSnapshot.h), else a new one.
		const GSRunSnapshot::Reads reads = colclip_rt ? GSRunSnapshot::Reads() : GSRunSnapshot::DrawReads(config);
		const bool live = snapshot_live && m_run_snapshot.rt == draw_rt;
		const bool covered = live && m_run_snapshot.area.rintersect(config.drawarea).eq(config.drawarea);
		const GSRunSnapshot::Copy copy = GSRunSnapshot::Decide(live, snapshot_stale, covered, reads);
		if (copy == GSRunSnapshot::Copy::Reuse)
		{
			draw_rt_clone = m_run_snapshot.tex;
			PSSetShaderResource(2, draw_rt_clone, true);
		}
		else if (copy != GSRunSnapshot::Copy::Private)
		{
			if (m_run_snapshot.tex && (m_run_snapshot.tex->GetSize() != rtsize || m_run_snapshot.tex->GetFormat() != draw_rt->GetFormat()))
				DropRunSnapshot();
			if (!m_run_snapshot.tex)
				m_run_snapshot.tex = static_cast<GSTextureVK*>(CreateTexture(rtsize.x, rtsize.y, 1, draw_rt->GetFormat(), true));
			draw_rt_clone = m_run_snapshot.tex;
			if (draw_rt_clone)
			{
				const GSVector4i area = (copy == GSRunSnapshot::Copy::Target) ? GSVector4i::loadh(rtsize) : config.drawarea;
				GL_PUSH("VK: Copy RT to kept texture {%d,%d %dx%d}", area.left, area.top, area.width(), area.height());
				EndRenderPass();
				DoCopyRect(draw_rt, draw_rt_clone, area, area.left, area.top);
				m_run_snapshot.rt = draw_rt;
				m_run_snapshot.area = area;
				m_run_snapshot.stale = GSRunSnapshot::DrawWrites(config);
				PSSetShaderResource(2, draw_rt_clone, true);
			}
			else
				Console.Warning("VK: Failed to allocate temp texture for RT copy.");
		}
		else if ((draw_rt_clone = static_cast<GSTextureVK*>(CreateTexture(rtsize.x, rtsize.y, 1, draw_rt->GetFormat(), true))))
		{
			GL_PUSH("VK: Copy RT to temp texture {%d,%d %dx%d}",
				config.drawarea.left, config.drawarea.top,
				config.drawarea.width(), config.drawarea.height());
			EndRenderPass();
			if (config.tex_hazard)
			{
				const GSVector4i union_rect = config.drawarea.runion(config.samplearea);
				const u32 size_union = union_rect.width() * union_rect.height();
				const u32 size_indiv = config.drawarea.width() * config.drawarea.height() +
				                       config.samplearea.width() * config.samplearea.height();

				// Do an individual copy if the union is larger than the sum of individual areas. Only
				// when they are disjoint: two copies into the same texels with no barrier between them
				// are a write-after-write hazard, even though both write the same bytes.
				if (size_union > size_indiv && config.drawarea.rintersect(config.samplearea).rempty())
				{
					const GSVector4i snapped_drawarea = ProcessCopyArea(GSVector4i(0, 0, rtsize.x, rtsize.y), config.drawarea);
					const GSVector4i snapped_samplearea = ProcessCopyArea(GSVector4i(0, 0, rtsize.x, rtsize.y), config.samplearea);
					DoCopyRect(draw_rt, draw_rt_clone, snapped_drawarea, snapped_drawarea.left, snapped_drawarea.top);
					DoCopyRect(draw_rt, draw_rt_clone, snapped_samplearea, snapped_samplearea.left, snapped_samplearea.top);
				}
				else
				{
					DoCopyRect(draw_rt, draw_rt_clone, union_rect, union_rect.left, union_rect.top);
				}
			}
			else
			{
				DoCopyRect(draw_rt, draw_rt_clone, config.drawarea, config.drawarea.left, config.drawarea.top);
			}

			if (config.require_one_barrier)
				PSSetShaderResource(2, draw_rt_clone, true);
			if (config.tex_hazard == GSHWDrawConfig::TEX_HAZARD_RT)
				PSSetShaderResource(0, draw_rt_clone, true);
		}
		else
			Console.Warning("VK: Failed to allocate temp texture for RT copy.");
	}

	// The destination-alpha loop (Turnip on the Adreno 613) reads the target in the pass. While the
	// target is UBWC-compressed that read races the compression: replays of the same frames differ
	// from run to run, and stop differing with compression off. Only targets the loop reads pay for
	// that, once: the target is moved to an uncompressed image the first time, contents copied.
	if (m_features.destination_alpha_loop && m_optional_extensions.vk_ext_image_compression_control &&
		pipe.IsRTFeedbackLoop() && draw_rt && !draw_rt->IsUncompressed() && config.IsFeedbackLoopRT(pipe.ps))
	{
		if (draw_rt->MakeUncompressed())
			Console.WriteLn("VK: destination-alpha loop: %dx%d target recreated without compression",
				draw_rt->GetWidth(), draw_rt->GetHeight());
		else
			Console.Warning("VK: destination-alpha loop: could not recreate a %dx%d target without compression",
				draw_rt->GetWidth(), draw_rt->GetHeight());
	}

	if (pipe.IsRTFeedbackLoop() && draw_rt)
	{
		pxAssertMsg(m_features.texture_barrier || m_features.destination_alpha_loop, "Texture barriers enabled");
		PSSetShaderResource(TFX_TEXTURE_RT, draw_rt, false);

		if (m_tfx_textures[TFX_TEXTURE_RT_ROV] == draw_rt)
		{
			// Unbind to avoid conflicts.
			PSSetShaderResource(TFX_TEXTURE_RT_ROV, nullptr, false);
			m_dirty_flags |= static_cast<u32>(DIRTY_FLAG_TFX_TEXTURE_RT_ROV);
		}
	}
	else if (!draw_rt_clone)
	{
		// Unbind to avoid conflicts with framebuffer
		PSSetShaderResource(TFX_TEXTURE_RT, nullptr, false);
	}
	
	if (pipe.IsDepthFeedbackLoop() && draw_ds)
	{
		pxAssertMsg(m_features.texture_barrier, "Texture barriers enabled");
		PSSetShaderResource(TFX_TEXTURE_DEPTH, draw_ds, false);

		if (m_tfx_textures[TFX_TEXTURE_DEPTH_ROV] == draw_ds)
		{
			// Unbind to avoid conflicts.
			PSSetShaderResource(TFX_TEXTURE_DEPTH_ROV, nullptr, false);
			m_dirty_flags |= static_cast<u32>(DIRTY_FLAG_TFX_TEXTURE_DEPTH_ROV);
		}
	}
	else
	{
		// Unbind to avoid conflicts with framebuffer
		PSSetShaderResource(TFX_TEXTURE_DEPTH, nullptr, false);
	}
	
	PSSetROVs(draw_rt_rov, draw_ds_rov, config.ps.HasColorOutput(), config.ps.HasDepthROVWrite());

	OMSetRenderTargets(draw_rt, draw_ds, to_draw_size(config.scissor), static_cast<FeedbackLoopFlag>(pipe.feedback_loop_flags), draw_size);

	// A pass opened over its draws cannot hold one that reaches outside it, and an open pass cannot be widened, so such a
	// draw ends it and the pass reopens over the union of the two, or over the whole target the second time.
	static constexpr u32 MAX_RENDER_AREA_GROWTHS = 1;
	GSVector4i narrow_area, grown_area;
	if (m_narrow_render_area) [[unlikely]]
	{
		narrow_area = NarrowRenderArea(to_draw_size(config.drawarea), draw_size);
		grown_area = GSVector4i::zero();
		if (InRenderPass() && !m_current_render_pass_area.rcontains(narrow_area))
		{
			grown_area = (m_render_area_growths < MAX_RENDER_AREA_GROWTHS) ? m_current_render_pass_area.runion(narrow_area) :
			                                                                  GSVector4i::loadh(draw_size);
			m_render_area_growths++;
			EndRenderPass();
		}
	}

	// Begin render pass if new target or out of the area.
	if (!InRenderPass())
	{
		VkAttachmentLoadOp rt_op = GetLoadOpForTexture(draw_rt);
		VkAttachmentLoadOp ds_op = GetLoadOpForTexture(draw_ds);
		// A feedback-loop draw reads the attachment via subpassLoad; a DONT_CARE load op leaves it
		// uninitialized, so the coherent read returns undefined (tile) memory. Force LOAD so the read
		// sees real content - you cannot coherently read what you did not load.
		if (pipe.IsRTFeedbackLoop() && rt_op == VK_ATTACHMENT_LOAD_OP_DONT_CARE)
			rt_op = VK_ATTACHMENT_LOAD_OP_LOAD;
		if (pipe.IsDepthFeedbackLoop() && ds_op == VK_ATTACHMENT_LOAD_OP_DONT_CARE)
			ds_op = VK_ATTACHMENT_LOAD_OP_LOAD;
		// A stencil-one temporary is cleared over the draw in the pass and read by no later pass, so on the
		// GPUs that would rather not build one it is neither loaded nor stored, and the pass may narrow.
		const bool scratch_ds = m_features.date_reads_without_depth && config.ds_scratch && draw_ds == config.ds &&
			config.destination_alpha == GSHWDrawConfig::DestinationAlphaMode::StencilOne;
		if (scratch_ds)
			ds_op = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
		const VkRenderPass rp = scratch_ds ?
			GetRenderPass(draw_rt ? draw_rt->GetVkFormat() : VK_FORMAT_UNDEFINED, draw_ds->GetVkFormat(),
				draw_rt ? rt_op : VK_ATTACHMENT_LOAD_OP_DONT_CARE,
				draw_rt ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE, VK_ATTACHMENT_LOAD_OP_DONT_CARE,
				VK_ATTACHMENT_STORE_OP_DONT_CARE, VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE,
				pipe.IsRTFeedbackLoop(), pipe.IsTestingAndSamplingDepth()) :
			GetTFXRenderPass(pipe.rt, DepthSlot(pipe), pipe.ps.colclip_hw,
				config.destination_alpha == GSHWDrawConfig::DestinationAlphaMode::Stencil, pipe.IsRTFeedbackLoop(),
				pipe.IsTestingAndSamplingDepth(), rt_op, ds_op);
		const bool is_clearing_rt = (rt_op == VK_ATTACHMENT_LOAD_OP_CLEAR || ds_op == VK_ATTACHMENT_LOAD_OP_CLEAR);

		// Only draw to the active area of the colclip hw target. Except when depth is cleared, we need to use the full
		// buffer size, otherwise it'll only clear the draw part of the depth buffer.
		//
		// A TFX pass is opened at the full render target except where the driver pays for render-pass area
		// (m_narrow_render_area). Turnip, Honeykrisp and Arm's Mali driver charge roughly 12-34 microseconds per
		// PASS and nothing for area, so the extra passes a narrow area forces made them slower (commit f9b5395855).
		// PanVK on Bifrost loads and stores every tile of the area, and there the narrow pass wins.
		GSVector4i render_area = (pipe.ps.colclip_hw && (config.colclip_mode == GSHWDrawConfig::ColClipMode::ConvertAndResolve) && ds_op != VK_ATTACHMENT_LOAD_OP_CLEAR)
		                             ? to_draw_size(config.drawarea)
		                             : GSVector4i::loadh(draw_size);

		// Over its draws instead, except for a clearing pass (the clear is the load op), colclip (its blit covers the
		// target) and a DONT_CARE load (narrowing would change which pixels are undefined).
		if (m_narrow_render_area)
		{
			if (!is_clearing_rt && !pipe.ps.colclip_hw && (!draw_rt || rt_op == VK_ATTACHMENT_LOAD_OP_LOAD) &&
				(!draw_ds || ds_op == VK_ATTACHMENT_LOAD_OP_LOAD || scratch_ds))
			{
				const GSVector4i want = grown_area.rempty() ? narrow_area : grown_area;
				if (!want.rempty())
					render_area = AlignRenderArea(rp, want, draw_size);
			}
			if (grown_area.rempty())
				m_render_area_growths = 0;
		}

		if (is_clearing_rt)
		{
			// when we're clearing, we set the draw area to the whole fb, otherwise part of it will be undefined
			alignas(16) VkClearValue cvs[2];
			u32 cv_count = 0;
			if (draw_rt)
			{
				GSVector4 clear_color = draw_rt->GetClearForFormat();
				if (pipe.ps.colclip_hw)
				{
					// Denormalize clear color for hw colclip.
					clear_color *= GSVector4::cxpr(255.0f / 65535.0f, 255.0f / 65535.0f, 255.0f / 65535.0f, 1.0f);
				}
				GSVector4::store<true>(&cvs[cv_count++].color, clear_color);
			}
			if (draw_ds)
				cvs[cv_count++].depthStencil = {draw_ds->GetClearDepth(), 0};

			BeginClearRenderPass(rp, render_area, cvs, cv_count);
		}
		else
		{
			BeginRenderPass(rp, render_area);
		}
	}

	// Nothing may render outside the render area. drawarea already bounds the geometry, so this only turns a wrong
	// bound into a clip.
	if (m_narrow_render_area)
		SetScissor(to_draw_size(config.scissor).rintersect(m_current_render_pass_area));

	// The kept target copy follows the target into the pass this draw opened. Nothing wrote the
	// target between the pass it was live in and this one: only this function ran, and its setup
	// draws write depth, stencil and scratch images.
	if (m_run_snapshot.tex && m_run_snapshot.rt == m_current_render_target && !colclip_rt &&
		(snapshot_live || draw_rt_clone == m_run_snapshot.tex))
	{
		m_run_snapshot.pass_serial = m_render_pass_serial;
	}

	// The pass the shared copy lives in is open now: this draw built the copy or found it live.
	if (config.date_copy != GSAlphaBitLogicOp::NoDateCopy && config.destination_alpha == GSHWDrawConfig::DestinationAlphaMode::Stencil)
		m_date_copy = {true, config.rt, config.ds, config.datm, m_render_pass_serial};

	// Guard on the stencil aspect: depth without one (Adreno, forced D32F, stencil_on_request) has none to clear.
	if (config.destination_alpha == GSHWDrawConfig::DestinationAlphaMode::StencilOne && config.ds &&
		static_cast<GSTextureVK*>(config.ds)->HasStencilAspect())
	{
		m_date_copy.valid = false;
		const VkClearAttachment ca = {VK_IMAGE_ASPECT_STENCIL_BIT, 0u, {.depthStencil = {0.0f, 1u}}};
		const VkClearRect rc = {{{config.drawarea.left, config.drawarea.top},
									{static_cast<u32>(config.drawarea.width()), static_cast<u32>(config.drawarea.height())}},
			0u, 1u};
		if (m_emitter)
			m_emitter->RecordOpen();
		vkCmdClearAttachments(GetCurrentCommandBuffer(), 1, &ca, 1, &rc);
	}

	// rt -> colclip hw blit if enabled
	if (colclip_rt && (config.colclip_mode == GSHWDrawConfig::ColClipMode::ConvertOnly || config.colclip_mode == GSHWDrawConfig::ColClipMode::ConvertAndResolve) && config.rt->GetState() == GSTexture::State::Dirty)
	{
		OMSetRenderTargets(draw_rt, draw_ds, GSVector4i::loadh(draw_size), static_cast<FeedbackLoopFlag>(pipe.feedback_loop_flags), draw_size);
		SetUtilityTexture(static_cast<GSTextureVK*>(config.rt), m_point_sampler);
		SetPipeline(m_colclip_setup_pipelines[DepthSlot(pipe)][pipe.IsRTFeedbackLoop()]);

		const GSVector4 drawareaf = GSVector4((config.colclip_mode == GSHWDrawConfig::ColClipMode::ConvertOnly) ? GSVector4i::loadh(rtsize) : config.drawarea);
		const GSVector4 sRect(drawareaf / GSVector4(rtsize).xyxy());
		DrawStretchRect(sRect, native ? GSVector4(to_draw_size(config.drawarea)) : drawareaf, draw_size);

		GL_POP();
		OMSetRenderTargets(draw_rt, draw_ds, to_draw_size(config.scissor), static_cast<FeedbackLoopFlag>(pipe.feedback_loop_flags), draw_size);
	}

	// VB/IB upload, if we did DATE setup and it's not colclip hw this has already been done
	if (!date_image || colclip_rt)
		UploadHWDrawVerticesAndIndices(config);

	// now we can do the actual draw
	if (config.colormask.logic_op != GSAlphaBitLogicOp::Off)
	{
		// An alpha-bit mark (GSAlphaBitLogicOp.h): one run, or two in submission order when its
		// primitives set the bit and then clear it (or the reverse), one op each. Nothing reads the
		// target. Where a shared DATE stencil copy is live, each run writes it where it writes the bit.
		pxAssert(!config.require_one_barrier && !config.require_full_barrier && config.logic_op_split < m_index.count);
		const bool keep_copy = DateCopyLive(config) && pipe.ds &&
			(m_date_copy.datm == SetDATM::DATM0 || m_date_copy.datm == SetDATM::DATM1);
		if (!keep_copy)
			m_date_copy.valid = false;
		const bool datm = m_date_copy.datm == SetDATM::DATM1;
		const u32 split = config.logic_op_split ? config.logic_op_split : m_index.count;
		pipe.dss.alpha_bit_stencil = keep_copy ? GSAlphaBitLogicOp::StencilWriteFor(config.colormask.logic_op, datm) : 0;
		if (BindDrawPipeline(pipe))
		{
			DeclareDrawFeedbackLoop(config, pipe);
			Draw(config, 0, split);
		}
		if (split < m_index.count)
		{
			pipe.cms.logic_op = GSAlphaBitLogicOp::OtherOp(config.colormask.logic_op);
			pipe.dss.alpha_bit_stencil = keep_copy ? GSAlphaBitLogicOp::StencilWriteFor(pipe.cms.logic_op, datm) : 0;
			if (BindDrawPipeline(pipe))
			{
				DeclareDrawFeedbackLoop(config, pipe);
				Draw(config, split, m_index.count - split);
			}
		}
	}
	else if (BindDrawPipeline(pipe))
	{
		DeclareDrawFeedbackLoop(config, pipe);
		SendHWDraw(config, pipe.IsRTFeedbackLoop() ? draw_rt : nullptr, pipe.IsDepthFeedbackLoop() ? draw_ds : nullptr,
			config.require_one_barrier, config.require_full_barrier);
	}

	// blend second pass
	if (config.blend_multi_pass.enable)
	{
		if (config.blend_multi_pass.blend.constant_enable)
			SetBlendConstants(config.blend_multi_pass.blend.constant);

		pipe.bs = config.blend_multi_pass.blend;
		config.blend_multi_pass.ApplyTo(pipe.ps);
		if (BindDrawPipeline(pipe))
		{
			DeclareDrawFeedbackLoop(config, pipe);
			// TODO: This probably should have barriers, in case we want to use it conditionally.
			Draw(config);
		}
	}

	// and the alpha pass
	if (config.alpha_second_pass.enable)
	{
		// cbuffer will definitely be dirty if aref changes, no need to check it
		if (config.cb_ps.FogColor_AREF.a != config.alpha_second_pass.ps_aref)
		{
			config.cb_ps.FogColor_AREF.a = config.alpha_second_pass.ps_aref;
			SetPSConstantBuffer(config.cb_ps);
		}

		pipe.ps = config.alpha_second_pass.ps;
		pipe.cms = config.alpha_second_pass.colormask;
		pipe.dss = config.alpha_second_pass.depth;
		pipe.bs = config.blend;
		if (BindDrawPipeline(pipe))
		{
			DeclareDrawFeedbackLoop(config, pipe);
			SendHWDraw(config, pipe.IsRTFeedbackLoop() ? draw_rt : nullptr, pipe.IsDepthFeedbackLoop() ? draw_ds : nullptr,
				config.alpha_second_pass.require_one_barrier, config.alpha_second_pass.require_full_barrier);
		}
	}

	if (draw_rt_clone && draw_rt_clone != m_run_snapshot.tex)
		Recycle(draw_rt_clone);

	if (date_image)
		Recycle(date_image);

	if (native_ds)
	{
		EndRenderPass();
		draw_ds = full_ds;
		Recycle(native_ds);
	}

	// now blit the colclip texture back to the original target. The source rectangle is normalised, so a
	// native-resolution colclip target needs nothing different here.
	if (colclip_rt)
	{
		config.colclip_update_area = config.colclip_update_area.runion(config.drawarea);

		if ((config.colclip_mode == GSHWDrawConfig::ColClipMode::ResolveOnly || config.colclip_mode == GSHWDrawConfig::ColClipMode::ConvertAndResolve))
		{
			GL_PUSH("Blit ColorClip back to RT");

			EndRenderPass();

			colclip_rt->TransitionToLayout(GSTextureVK::Layout::ShaderReadOnly);

			draw_rt = static_cast<GSTextureVK*>(config.rt);
			OMSetRenderTargets(draw_rt, draw_ds, (config.colclip_mode == GSHWDrawConfig::ColClipMode::ResolveOnly) ? GSVector4i::loadh(rtsize) : config.scissor, static_cast<FeedbackLoopFlag>(pipe.feedback_loop_flags));

			// if this target was cleared and never drawn to, perform the clear as part of the resolve here.
			if (draw_rt->GetState() == GSTexture::State::Cleared)
			{
				alignas(16) VkClearValue cvs[2];
				u32 cv_count = 0;
				GSVector4::store<true>(&cvs[cv_count++].color, draw_rt->GetClearForFormat());
				if (draw_ds)
					cvs[cv_count++].depthStencil = {draw_ds->GetClearDepth(), 1};

				BeginClearRenderPass(GetTFXRenderPass(true, DepthSlot(pipe), false, false, pipe.IsRTFeedbackLoop(),
										 pipe.IsTestingAndSamplingDepth(), VK_ATTACHMENT_LOAD_OP_CLEAR,
										 pipe.ds ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_DONT_CARE),
					draw_rt->GetRect(), cvs, cv_count);
				draw_rt->SetState(GSTexture::State::Dirty);
			}
			else
			{
				BeginRenderPass(GetTFXRenderPass(true, DepthSlot(pipe), false, false, pipe.IsRTFeedbackLoop(),
									pipe.IsTestingAndSamplingDepth(), VK_ATTACHMENT_LOAD_OP_LOAD,
									pipe.ds ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_DONT_CARE),
					draw_rt->GetRect());
			}

			const GSVector4 drawareaf = GSVector4(config.colclip_update_area);
			const GSVector4 sRect(drawareaf / GSVector4(rtsize).xyxy());
			SetPipeline(m_colclip_finish_pipelines[DepthSlot(pipe)][pipe.IsRTFeedbackLoop()]);
			SetUtilityTexture(colclip_rt, m_point_sampler);
			DrawStretchRect(sRect, drawareaf, rtsize);

			Recycle(colclip_rt);
			g_gs_device->SetColorClipTexture(nullptr);
		}
	}

	config.colclip_mode = GSHWDrawConfig::ColClipMode::NoModify;
}

bool GSDeviceVK::RowIsPlain(const GSHWDrawConfig& config, GSTextureVK*& draw_rt, GSTextureVK*& draw_ds, bool& keep_rt,
	bool& keep_ds)
{
	// Nothing set up around the draw: no depth-as-colour sequence, no colour clip target, no kept target copy. Whether
	// the in-pass kick is due is asked apart (RowKickDue): it depends on the GPU's progress, and what the row emitter
	// decides from this answer must not.
	if (IsDSInRTActive() || !InRenderPass() || GetColorClipTexture() || m_run_snapshot.tex)
		return false;
	// A plain draw: one pass of one pipeline, nothing read from the targets.
	if (GSRunsPolicy::NeedsMoreThanADraw(config) || config.IsFeedbackLoopRT(config.ps) || config.IsFeedbackLoopDepth(config.ps))
		return false;
	// The open pass's own targets, as DoRenderHW keeps them: a draw without one of the two keeps the pass's.
	draw_rt = static_cast<GSTextureVK*>(config.rt);
	draw_ds = static_cast<GSTextureVK*>(config.ds);
	keep_rt = keep_ds = false;
	if (!((draw_rt && m_current_render_target == draw_rt) || (draw_ds && m_current_depth_target == draw_ds)))
		return false;
	if (!draw_rt && m_current_render_target && config.tex != m_current_render_target && draw_ds &&
		m_current_render_target->GetSize() == draw_ds->GetSize())
	{
		draw_rt = m_current_render_target;
		keep_rt = true;
	}
	else if (!draw_ds && m_current_depth_target && config.tex != m_current_depth_target && draw_rt &&
			 m_current_depth_target->GetSize() == draw_rt->GetSize())
	{
		draw_ds = m_current_depth_target;
		keep_ds = true;
	}
	if (draw_rt != m_current_render_target || draw_ds != m_current_depth_target ||
		(draw_rt && draw_rt->GetState() != GSTexture::State::Dirty) || (draw_ds && draw_ds->GetState() != GSTexture::State::Dirty))
		return false;
	// A pass opened over its draws holds only the rows inside it, as DoRenderHW keeps only such draws in it: nothing may
	// render outside a pass's area. The others take the full path, which opens a wider pass.
	if (m_narrow_render_area &&
		!m_current_render_pass_area.rcontains(NarrowRenderArea(config.drawarea, (draw_rt ? draw_rt : draw_ds)->GetSize())))
		return false;
	// The open pass's feedback bits, kept on the draw where its road carries them (the draw reads nothing itself).
	// Anything else would end the pass.
	u32 loop = FeedbackLoopFlag_None;
	if (config.road.carry_rt && draw_rt)
		loop |= m_current_framebuffer_feedback_loop & FeedbackLoopFlag_ReadAndWriteRT;
	if (config.road.carry_depth && draw_ds)
		loop |= m_current_framebuffer_feedback_loop & (FeedbackLoopFlag_ReadAndWriteDepth | FeedbackLoopFlag_ReadDepth);
	if (loop != m_current_framebuffer_feedback_loop)
		return false;
	// Textures ready to sample without a clear or a transition, which would end the pass; none bound for ROV.
	const auto ready = [](const GSTexture* t) {
		const GSTextureVK* vt = static_cast<const GSTextureVK*>(t);
		return vt->GetState() == GSTexture::State::Dirty && vt->GetLayout() == GSTextureVK::Layout::ShaderReadOnly;
	};
	const auto bound = [this](const GSTextureVK* t) { return t && t != m_null_texture.get(); };
	if ((config.tex && (config.tex == config.rt || config.tex == config.ds || !ready(config.tex))) || (config.pal && !ready(config.pal)) ||
		bound(m_tfx_textures[TFX_TEXTURE_RT_ROV]) || bound(m_tfx_textures[TFX_TEXTURE_DEPTH_ROV]))
		return false;
	return true;
}

bool GSDeviceVK::RowKickDue()
{
	// In a readback-prone frame DoRenderHW may end the pass to submit (its in-pass kick). A draw the open pass keeps
	// is never at a pass boundary, so only the in-pass offer can fire: the full path takes the draws where it would.
	return NearReadback() && !IsPresentHeld() && m_draws_since_submit >= m_next_in_pass_kick_offer;
}

bool GSDeviceVK::RowIsPlainOnce(const GSHWDrawConfig& config, GSTextureVK*& draw_rt, GSTextureVK*& draw_ds, bool& keep_rt,
	bool& keep_ds)
{
	// One row asks up to three times (may it go ahead, may it join, draw it now). Nothing between the questions changes
	// the answer unless the pass ends or the command buffer is submitted.
	PlainMemo& m = m_plain_memo;
	const u64 fence = GetCurrentFenceCounter();
	if (m.row != m_rows_serial || m.config != &config || m.fence != fence || m.pass != m_render_pass_serial || !InRenderPass())
	{
		m.plain = RowIsPlain(config, m.rt, m.ds, m.keep_rt, m.keep_ds);
		m.row = m_rows_serial;
		m.config = &config;
		m.fence = fence;
		m.pass = m_render_pass_serial;
	}
	draw_rt = m.rt;
	draw_ds = m.ds;
	keep_rt = m.keep_rt;
	keep_ds = m.keep_ds;
	return m.plain;
}

VkPipeline GSDeviceVK::RowPipeline(GSHWDrawConfig& config, GSRowDeviceCache& cache_bytes, PipelineSelector& pipe,
	bool keep_rt, bool keep_ds)
{
	UpdateHWPipelineSelector(config, pipe);
	if (keep_rt)
		pipe.rt = true;
	if (keep_ds)
	{
		pipe.ds = true;
		SetDepthStencilSlot(pipe, IsStencilSlot(m_current_depth_target));
	}
	// The pass's carried feedback bits (RowIsPlain checked they are exactly the pass's).
	pipe.feedback_loop_flags |= m_current_framebuffer_feedback_loop;
	// The entry's pipeline, remembered with the selector it was looked up for: the selector can still differ between
	// draws of one entry (the blend carry, the targets kept), and then it is looked up again.
	RowCache& cache = reinterpret_cast<RowCache&>(cache_bytes);
	if (cache.gen == s_row_cache_gen && cache.sel == pipe)
		return cache.pipeline;
	const VkPipeline pipeline = GetTFXPipeline(pipe);
	if (pipeline != VK_NULL_HANDLE)
	{
		cache.sel = pipe;
		cache.pipeline = pipeline;
		cache.gen = s_row_cache_gen;
	}
	return pipeline;
}

void GSDeviceVK::DoDrawRow(GSHWDrawConfig& config, GSRowDeviceCache& cache)
{
	GSTextureVK* draw_rt;
	GSTextureVK* draw_ds;
	bool keep_rt, keep_ds;
	if (!RowIsPlainOnce(config, draw_rt, draw_ds, keep_rt, keep_ds))
	{
		RenderHW(config);
		return;
	}
	// The in-pass kick, where it is due and nothing the emitter holds would be split by it: the full path takes the
	// row to kick there. Its own draw as a row; the streaks are left as they are, since whether a kick is due depends
	// on the GPU's progress (the fence gate) and no grouping may (rows deferred by the emitter skip the kick, as the
	// run machine's runs did, and leave it to a later row).
	if ((!m_emitter || !m_emitter->AnyPending()) && RowKickDue())
	{
		DoRenderHW(config);
		return;
	}

	// DoRenderHW's plain path, in its order.
	NoteRowDrawn(config);

	const GSVector2i rtsize(config.rt ? config.rt->GetSize() : config.ds->GetSize());
	SetVSConstantBuffer(config.cb_vs);
	SetPSConstantBuffer(config.cb_ps);
	if (config.tex)
	{
		PSSetShaderResource(TFX_TEXTURE_TEXTURE, config.tex, true);
		PSSetSampler(config.sampler);
	}
	if (config.pal)
		PSSetShaderResource(TFX_TEXTURE_PALETTE, config.pal, true);
	if (config.blend.constant_enable)
		SetBlendConstants(config.blend.constant);
	if (config.topology == GSHWDrawConfig::Topology::Line)
		SetLineWidth(config.line_expand ? config.cb_ps.ScaleFactor.z : 1.0f);

	if (!config.tex && ((config.rt && static_cast<GSTextureVK*>(config.rt) == m_tfx_textures[0]) ||
						   (config.ds && static_cast<GSTextureVK*>(config.ds) == m_tfx_textures[0])))
	{
		PSSetShaderResource(0, nullptr, false);
	}
	PipelineSelector& pipe = m_pipeline_selector;
	const VkPipeline pipeline = RowPipeline(config, cache, pipe, keep_rt, keep_ds);
	if (pipe.IsRTFeedbackLoop())
		PSSetShaderResource(TFX_TEXTURE_RT, draw_rt, false);
	else
		PSSetShaderResource(TFX_TEXTURE_RT, nullptr, false);
	if (pipe.IsDepthFeedbackLoop())
		PSSetShaderResource(TFX_TEXTURE_DEPTH, draw_ds, false);
	else
		PSSetShaderResource(TFX_TEXTURE_DEPTH, nullptr, false);
	PSSetROVs(nullptr, nullptr, config.ps.HasColorOutput(), config.ps.HasDepthROVWrite());
	OMSetRenderTargets(draw_rt, draw_ds, config.scissor, static_cast<FeedbackLoopFlag>(pipe.feedback_loop_flags), rtsize);
	pxAssert(InRenderPass());

	UploadHWDrawVerticesAndIndices(config);
	if (pipeline != VK_NULL_HANDLE)
	{
		SetPipeline(pipeline);
		NoteRunPipeline(pipe);
		if (ApplyTFXState())
		{
			DeclareDrawFeedbackLoop(config, pipe);
			SendHWDraw(config, pipe.IsRTFeedbackLoop() ? draw_rt : nullptr, pipe.IsDepthFeedbackLoop() ? draw_ds : nullptr,
				false, false);
		}
	}

	config.colclip_mode = GSHWDrawConfig::ColClipMode::NoModify;
}

bool GSDeviceVK::RowFitsRunProgram(const GSHWDrawConfig& config, GSRunsPolicy::Draw& d)
{
	// The run program draws in the open pass, with the pipeline its feedback loop asks for where it has one (the row
	// reads neither target: RowIsPlain); a row without a depth buffer draws with the pass's, which its depth state
	// neither tests nor writes.
	if (GSRunsPolicy::OutsidePS(config.ps) || GSRunsPolicy::OutsideVS(config.vs))
		return false;
	pxAssert(!GSRunsPolicy::NeedsMoreThanADraw(config) && !GetColorClipTexture());
	GSRunsPolicy::TextureFacts tex;
	if (config.tex)
	{
		tex.present = true;
		tex.is_target = config.tex->IsRenderTargetOrDepthStencil();
		tex.rgba8 = config.tex->GetFormat() == GSTexture::Format::Color;
	}
	d = GSRunsPolicy::Classify(config, tex);
	return d.why == GSRunsPolicy::Refusal::None;
}

VkSampler GSDeviceVK::RowSampler(const GSHWDrawConfig& config)
{
	if (config.ps.tfx == 4)
		return VK_NULL_HANDLE;
	if (config.sampler.key != m_row_sampler_key)
	{
		m_row_sampler_key = config.sampler.key;
		m_row_sampler = GetSampler(config.sampler);
	}
	return m_row_sampler;
}

bool GSDeviceVK::RowsJoin(GSHWDrawConfig& config, GSRowDeviceCache&)
{
	if (!m_emitter || !m_emitter->HasRunProgram())
		return false;
	GSTextureVK* draw_rt;
	GSTextureVK* draw_ds;
	bool keep_rt, keep_ds;
	if (!RowIsPlainOnce(config, draw_rt, draw_ds, keep_rt, keep_ds))
	{
		m_emitter->Break(GSRunEmitterVK::BASES);
		return false;
	}
	if (m_emitter->JoinGroup(GSRunEmitterVK::BASES, config) != GSRunEmitterVK::Join::Joined)
		return false;
	NoteRowDrawn(config);
	return true;
}

void GSDeviceVK::RowsRecordOpen()
{
	if (m_emitter)
		m_emitter->RecordOpen();
}

bool GSDeviceVK::RowsHoldTwin(GSHWDrawConfig& config, GSRowDeviceCache& cache)
{
	if (!m_emitter)
		return false;
	GSTextureVK* draw_rt;
	GSTextureVK* draw_ds;
	bool keep_rt, keep_ds;
	if (!RowIsPlainOnce(config, draw_rt, draw_ds, keep_rt, keep_ds))
		return false;
	if (m_emitter->HasRunProgram())
	{
		switch (m_emitter->JoinGroup(GSRunEmitterVK::TWINS, config))
		{
			case GSRunEmitterVK::Join::Joined:
				NoteRowDrawn(config);
				return true;
			case GSRunEmitterVK::Join::Submitted:
				return false;
			case GSRunEmitterVK::Join::Classic:
				break;
		}
	}
	if (!WriteHeldClassic(config, cache, draw_rt, draw_ds, keep_rt, keep_ds))
		return false;
	NoteRowDrawn(config);
	return true;
}

bool GSDeviceVK::RowsMayGoAhead(const GSHWDrawConfig& config)
{
	GSTextureVK* draw_rt;
	GSTextureVK* draw_ds;
	bool keep_rt, keep_ds;
	return RowIsPlainOnce(config, draw_rt, draw_ds, keep_rt, keep_ds);
}

void GSDeviceVK::RowsEmit()
{
	if (m_emitter)
		m_emitter->RecordAll();
}

void GSDeviceVK::RowsDrop()
{
	if (m_emitter)
		m_emitter->Drop();
}

bool GSDeviceVK::RowsOpen() const
{
	return m_emitter && m_emitter->AnyPending();
}

void GSDeviceVK::RowsOtherDraw()
{
	if (m_emitter)
		m_emitter->BreakAll();
}

bool GSDeviceVK::WriteHeldClassic(GSHWDrawConfig& config, GSRowDeviceCache& cache, GSTextureVK* draw_rt,
	GSTextureVK* draw_ds, bool keep_rt, bool keep_ds)
{
	// Triangles, or sprites the vertex program expands from the fixed index buffer, in a pass with no feedback loop:
	// the record then needs no loop declaration, no line width and no storage-buffer indices.
	const bool fixed_expand = config.vs.expand == GSHWDrawConfig::VSExpand::Sprite;
	if (config.topology != GSHWDrawConfig::Topology::Triangle ||
		!(config.vs.expand == GSHWDrawConfig::VSExpand::None || fixed_expand) ||
		m_current_framebuffer_feedback_loop != FeedbackLoopFlag_None)
		return false;
	PipelineSelector pipe;
	const VkPipeline pipeline = RowPipeline(config, cache, pipe, keep_rt, keep_ds);
	if (pipeline == VK_NULL_HANDLE || pipe.feedback_loop_flags != FeedbackLoopFlag_None)
		return false;

	// Everything is reserved before anything is written: a ring that cannot take the draw is a submit, which records
	// everything pending first, and the twin is then drawn now by the caller.
	// A twin whose constants or textures equal the last held twin's in this command buffer shares them: its record
	// names the same offsets and set, so recording it binds nothing new (GSRawBindCache.h).
	const u32 ubo_align = static_cast<u32>(m_device_properties.limits.minUniformBufferOffsetAlignment);
	const u32 vsize = config.nverts * sizeof(GSVertex);
	const u32 isize = fixed_expand ? 0u : config.nindices * sizeof(u16);
	HeldShare& hs = m_held_share;
	const u64 fence = GetCurrentFenceCounter();
	const bool same_cb = hs.fence == fence && std::memcmp(&hs.vs, &config.cb_vs, sizeof(config.cb_vs)) == 0 &&
	                     std::memcmp(&hs.ps, &config.cb_ps, sizeof(config.cb_ps)) == 0;
	if (!m_vertex_stream_buffer.ReserveMemory(vsize, sizeof(GSVertex) * GetVertexAlignment(config.vs.expand)) ||
		(isize && !m_index_stream_buffer.ReserveMemory(isize, sizeof(u16))) ||
		(!same_cb && (!m_vertex_uniform_stream_buffer.ReserveMemory(sizeof(config.cb_vs), ubo_align) ||
						 !m_fragment_uniform_stream_buffer.ReserveMemory(sizeof(config.cb_ps), ubo_align))))
	{
		ExecuteCommandBufferAndRestartRenderPass(false, "a held twin's rings");
		return false;
	}
	VkDescriptorSet set1 = VK_NULL_HANDLE;
	VkSampler sampler = config.tex ? RowSampler(config) : VK_NULL_HANDLE;
	if (!m_use_push_descriptors && hs.fence == fence && hs.set1 != VK_NULL_HANDLE && hs.tex == config.tex &&
		hs.pal == config.pal && hs.sampler == sampler)
	{
		set1 = hs.set1;
	}
	else if (!m_use_push_descriptors)
	{
		set1 = AllocateDescriptorSetFromFramePool(m_tfx_texture_ds_layout);
		if (set1 == VK_NULL_HANDLE)
			return false;
		std::array<GSTextureVK*, NUM_TFX_TEXTURES> textures;
		textures.fill(m_null_texture.get());
		if (config.tex)
			textures[TFX_TEXTURE_TEXTURE] = static_cast<GSTextureVK*>(config.tex);
		if (config.pal)
			textures[TFX_TEXTURE_PALETTE] = static_cast<GSTextureVK*>(config.pal);
		Vulkan::DescriptorSetUpdateBuilder dsub;
		AddTFXTextureWrites(dsub, set1, textures, sampler ? sampler : m_point_sampler, DIRTY_FLAG_TFX_TEXTURES);
		dsub.Update(m_device);
	}

	GSRunEmitterVK::HeldClassic* h = m_emitter->AddHeldClassic();
	if (!h)
		return false;
	h->pipeline = pipeline;
	h->ubo_set = m_tfx_ubo_descriptor_set;
	h->vbuf = m_vertex_stream_buffer.GetBuffer();
	h->vstart = m_vertex_stream_buffer.GetCurrentOffset() / sizeof(GSVertex);
	GSVector4i::storent(m_vertex_stream_buffer.GetCurrentHostPointer(), config.verts, vsize);
	m_vertex_stream_buffer.CommitMemory(vsize);
	h->fixed_expand = fixed_expand;
	h->run = !fixed_expand && RunGroupFits(pipe, h->run_mask);
	h->icount = config.nindices;
	if (fixed_expand)
	{
		h->istart = 0;
	}
	else
	{
		h->istart = m_index_stream_buffer.GetCurrentOffset() / sizeof(u16);
		std::memcpy(m_index_stream_buffer.GetCurrentHostPointer(), config.indices, isize);
		m_index_stream_buffer.CommitMemory(isize);
	}
	h->index_range = m_cmd_set_index_range && !fixed_expand && config.nindices > 0;
	if (h->index_range)
		FindIndexRange(config.indices, config.nindices, h->index_min, h->index_max);
	if (same_cb)
	{
		h->ubo[0] = hs.ubo[0];
		h->ubo[1] = hs.ubo[1];
	}
	else
	{
		h->ubo[0] = m_vertex_uniform_stream_buffer.GetCurrentOffset();
		std::memcpy(m_vertex_uniform_stream_buffer.GetCurrentHostPointer(), &config.cb_vs, sizeof(config.cb_vs));
		m_vertex_uniform_stream_buffer.CommitMemory(sizeof(config.cb_vs));
		h->ubo[1] = m_fragment_uniform_stream_buffer.GetCurrentOffset();
		std::memcpy(m_fragment_uniform_stream_buffer.GetCurrentHostPointer(), &config.cb_ps, sizeof(config.cb_ps));
		m_fragment_uniform_stream_buffer.CommitMemory(sizeof(config.cb_ps));
		if (hs.fence != fence)
			hs.set1 = VK_NULL_HANDLE;
		hs.fence = fence;
		hs.vs = config.cb_vs;
		hs.ps = config.cb_ps;
		hs.ubo[0] = h->ubo[0];
		hs.ubo[1] = h->ubo[1];
	}
	if (set1 != VK_NULL_HANDLE && set1 != hs.set1 && hs.fence == fence)
	{
		hs.set1 = set1;
		hs.tex = config.tex;
		hs.pal = config.pal;
		hs.sampler = sampler;
	}
	h->tex = static_cast<GSTextureVK*>(config.tex);
	h->sampler = sampler ? sampler : m_point_sampler;
	h->pal = static_cast<GSTextureVK*>(config.pal);
	h->set1 = set1;
	h->scissor = config.scissor;
	const GSVector2i size = draw_rt ? draw_rt->GetSize() : draw_ds->GetSize();
	h->viewport = {0.0f, 0.0f, static_cast<float>(size.x), static_cast<float>(size.y), 0.0f, 1.0f};
	h->blend_constant = config.blend.constant_enable;
	h->blend_constant_color = config.blend.constant;
	h->pass_rt = m_current_render_target;
	h->pass_ds = m_current_depth_target;
	if (h->tex)
		h->tex->SetUseFenceCounter(fence);
	if (h->pal)
		h->pal->SetUseFenceCounter(fence);
	return true;
}

void GSDeviceVK::RecordHeldClassic(const GSRunEmitterVK::HeldClassic& h)
{
	// The pass the draw was decided in is open: every pass end records what is pending first.
	pxAssertMsg(InRenderPass() && m_current_render_target == h.pass_rt && m_current_depth_target == h.pass_ds &&
					m_current_framebuffer_feedback_loop == FeedbackLoopFlag_None,
		"A held draw is recorded outside the pass it was decided in");
	// Held twins are recorded back to back: bind only what differs from the twin before (GSRawBindCache.h).
	GSRawBindCache::State st;
	st.pipeline = reinterpret_cast<uptr>(h.pipeline);
	st.constants_set = reinterpret_cast<uptr>(h.ubo_set);
	st.constants[0] = h.ubo[0];
	st.constants[1] = h.ubo[1];
	st.textures[0] = reinterpret_cast<uptr>(h.tex);
	st.textures[1] = reinterpret_cast<uptr>(h.sampler);
	st.textures[2] = reinterpret_cast<uptr>(h.pal);
	st.textures[3] = reinterpret_cast<uptr>(h.set1);
	st.viewport[0] = static_cast<s32>(h.viewport.width);
	st.viewport[1] = static_cast<s32>(h.viewport.height);
	std::memcpy(st.scissor, &h.scissor, sizeof(st.scissor));
	st.blend = h.blend_constant ? (0x100u | h.blend_constant_color) : 0u;
	const VkBuffer ibuf = h.fixed_expand ? m_expand_index_buffer : m_index_stream_buffer.GetBuffer();
	st.index_buffer = reinterpret_cast<uptr>(ibuf);
	if (h.run && !h.index_range && h.vbuf == m_vertex_stream_buffer.GetBuffer() && m_current_line_width == 1.0f)
	{
		// A group of the driver's run. The viewport and the index buffer are not a group's: their own calls record
		// the groups before it first.
		const u32 need = m_raw_binds.Needed(st);
		if (need & (GSRawBindCache::VIEWPORT | GSRawBindCache::INDEX))
		{
			const VkCommandBuffer cmd = GetCurrentCommandBuffer();
			if (need & GSRawBindCache::VIEWPORT)
				vkCmdSetViewport(cmd, 0, 1, &h.viewport);
			if (need & GSRawBindCache::INDEX)
				vkCmdBindIndexBuffer(cmd, ibuf, 0, VK_INDEX_TYPE_UINT16);
		}
		if (need & GSRawBindCache::PIPELINE)
			g_perfmon.Put(GSPerfMon::PipelineSwitches, 1);
		g_perfmon.Put(GSPerfMon::DrawCalls, 1);
		std::array<GSTextureVK*, NUM_TFX_TEXTURES> textures;
		textures.fill(m_null_texture.get());
		if (h.tex)
			textures[TFX_TEXTURE_TEXTURE] = h.tex;
		if (h.pal)
			textures[TFX_TEXTURE_PALETTE] = h.pal;
		AppendRunGroup(h.pipeline, h.run_mask, textures.data(), h.sampler, h.ubo_set, h.ubo, h.istart,
			h.icount, static_cast<s32>(h.vstart), h.blend_constant ? h.blend_constant_color : 0, h.scissor, ~0u);
		// A group always sets the blend constant: one the draw does not use is not what the record says is bound.
		if (!h.blend_constant)
			m_raw_binds.Forget(GSRawBindCache::BLEND);
		DirtyAfterRawDraws();
		return;
	}
	// Taking the command buffer records the groups waiting for the run entry, so a twin that is a group returns before
	// it: twins held together share a run. Asked before Needed, because set 1 is unknown after a run.
	const VkCommandBuffer cmd = GetCurrentCommandBuffer();
	const u32 need = m_raw_binds.Needed(st);
	if (need & GSRawBindCache::PIPELINE)
	{
		g_perfmon.Put(GSPerfMon::PipelineSwitches, 1);
		vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, h.pipeline);
	}
	if (need & GSRawBindCache::CONSTANTS)
	{
		vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_tfx_pipeline_layout, TFX_DESCRIPTOR_SET_UBO, 1,
			&h.ubo_set, NUM_TFX_DYNAMIC_OFFSETS, h.ubo);
	}
	if ((need & GSRawBindCache::TEXTURES) && m_use_push_descriptors)
	{
		std::array<GSTextureVK*, NUM_TFX_TEXTURES> textures;
		textures.fill(m_null_texture.get());
		if (h.tex)
			textures[TFX_TEXTURE_TEXTURE] = h.tex;
		if (h.pal)
			textures[TFX_TEXTURE_PALETTE] = h.pal;
		Vulkan::DescriptorSetUpdateBuilder dsub;
		AddTFXTextureWrites(dsub, VK_NULL_HANDLE, textures, h.sampler, DIRTY_FLAG_TFX_TEXTURES);
		dsub.PushUpdate(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_tfx_pipeline_layout, TFX_DESCRIPTOR_SET_TEXTURES);
	}
	else if (need & GSRawBindCache::TEXTURES)
	{
		vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_tfx_pipeline_layout, TFX_DESCRIPTOR_SET_TEXTURES,
			1, &h.set1, 0, nullptr);
	}
	if (h.fixed_expand)
	{
		GSHWDrawConfig::VSPushConstants pc;
		pc.base_vertex = h.vstart;
		pc.base_index = 0;
		vkCmdPushConstants(cmd, m_tfx_pipeline_layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(pc), &pc);
	}
	if (need & GSRawBindCache::VIEWPORT)
		vkCmdSetViewport(cmd, 0, 1, &h.viewport);
	if (need & GSRawBindCache::SCISSOR)
	{
		const VkRect2D scissor = {{h.scissor.x, h.scissor.y}, {static_cast<u32>(h.scissor.width()), static_cast<u32>(h.scissor.height())}};
		vkCmdSetScissor(cmd, 0, 1, &scissor);
	}
	if (need & GSRawBindCache::BLEND)
	{
		const GSVector4 col(static_cast<float>(h.blend_constant_color) / 128.0f);
		vkCmdSetBlendConstants(cmd, col.v);
	}
	if (need & GSRawBindCache::INDEX)
		vkCmdBindIndexBuffer(cmd, ibuf, 0, VK_INDEX_TYPE_UINT16);
	const bool other_vbuf = h.vbuf != m_vertex_stream_buffer.GetBuffer();
	if (other_vbuf)
	{
		const VkDeviceSize zero = 0;
		vkCmdBindVertexBuffers(cmd, 0, 1, &h.vbuf, &zero);
	}
	g_perfmon.Put(GSPerfMon::DrawCalls, 1);
	if (h.index_range)
		m_cmd_set_index_range(cmd, h.istart, h.icount, h.index_min, h.index_max);
	vkCmdDrawIndexed(cmd, h.icount, 1, h.istart, h.fixed_expand ? 0 : static_cast<s32>(h.vstart), 0);
	if (other_vbuf)
		SetInitialState(cmd);
	DirtyAfterRawDraws();
}

void GSDeviceVK::DirtyAfterRawDraws()
{
	m_current_pipeline_layout = PipelineLayout::Undefined;
	m_dirty_flags |= DIRTY_FLAG_PIPELINE | DIRTY_FLAG_TFX_UBO | DIRTY_FLAG_TFX_TEXTURES | DIRTY_FLAG_VS_PUSH_CONSTANTS |
	                 DIRTY_FLAG_VIEWPORT | DIRTY_FLAG_SCISSOR | DIRTY_FLAG_INDEX_BUFFER | DIRTY_FLAG_BLEND_CONSTANTS;
}

void GSDeviceVK::UpdateHWPipelineSelector(GSHWDrawConfig& config, PipelineSelector& pipe)
{
	pipe.vs.key = config.vs.key;
	pipe.ps.key_hi = config.ps.key_hi;
	pipe.ps.key_lo = config.ps.key_lo;
	pipe.dss.key = config.ps.HasDepthROV() ? GSHWDrawConfig::DepthStencilSelector::NoDepth().key : config.depth.key;
	pipe.bs.key = config.ps.HasColorROV() ? GSHWDrawConfig::BlendState().key : config.blend.key;
	pipe.bs.constant = 0; // don't dupe states with different alpha values
	pipe.cms.key = config.ps.HasColorROV() ? GSHWDrawConfig::ColorMaskSelector().key : config.colormask.key;
	pipe.topology = static_cast<u32>(config.topology);
	pipe.rt = config.rt != nullptr && !config.ps.HasColorROV();
	pipe.ds = config.ds != nullptr && !config.ps.HasDepthROV();
	SetDepthStencilSlot(pipe, m_features.stencil_on_request && pipe.ds && static_cast<GSTextureVK*>(config.ds)->HasStencilAspect());
	pipe.line_width = config.line_expand;
	// Set from the read, not from the barrier request: the ordered roads drop a reader's barriers
	// and the read is still in the pass.
	pipe.feedback_loop_flags = FeedbackLoopFlag_None;
	if (config.road.rt_loop)
		pipe.feedback_loop_flags |= FeedbackLoopFlag_ReadAndWriteRT;
	if (config.road.depth_loop)
		pipe.feedback_loop_flags |= FeedbackLoopFlag_ReadAndWriteDepth;
	else if (config.road.depth_read)
		pipe.feedback_loop_flags |= FeedbackLoopFlag_ReadDepth;
	pipe.raster_order = config.raster_order && config.road.rt_loop;
	pipe.stencil_counter = 0;

	// enable point size in the vertex shader if we're rendering points regardless of upscaling.
	pipe.vs.point_size |= (config.topology == GSHWDrawConfig::Topology::Point);
}

void GSDeviceVK::UploadHWDrawVerticesAndIndices(GSHWDrawConfig& config)
{
	IASetVertexBuffer(config.verts, sizeof(GSVertex), config.nverts, GetVertexAlignment(config.vs.expand));

	if (config.vs.UseFixedExpandIndexBuffer())
	{
		m_index.start = 0;
		m_index.count = config.nindices;
		m_index_range_valid = false;
		SetIndexBuffer(m_expand_index_buffer);
	}
	else if (config.vs.UseVSExpandIndexBuffer())
	{
		VSSetIndexBuffer(config.indices, config.nindices);
		SetVSConstantBuffer(config.cb_vs);
	}
	else
	{
		IASetIndexBuffer(config.indices, config.nindices);
	}
}

VkImageMemoryBarrier GSDeviceVK::GetColorBufferFeedbackBarrier(GSTextureVK* rt) const
{
	const VkImageLayout layout =
		UseFeedbackLoopLayout() ? VK_IMAGE_LAYOUT_ATTACHMENT_FEEDBACK_LOOP_OPTIMAL_EXT : VK_IMAGE_LAYOUT_GENERAL;
	const VkAccessFlags dst_access =
		UseFeedbackLoopLayout() ? VK_ACCESS_SHADER_READ_BIT : VK_ACCESS_INPUT_ATTACHMENT_READ_BIT;
	return {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr,
		VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, dst_access, layout, layout,
		VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, rt->GetImage(), {VK_IMAGE_ASPECT_COLOR_BIT, 0u, 1u, 0u, 1u}};
}

VkImageMemoryBarrier GSDeviceVK::GetDepthStencilBufferFeedbackBarrier(GSTextureVK* ds) const
{
	const VkImageLayout layout =
		UseFeedbackLoopLayout() ? VK_IMAGE_LAYOUT_ATTACHMENT_FEEDBACK_LOOP_OPTIMAL_EXT : VK_IMAGE_LAYOUT_GENERAL;
	const VkAccessFlags dst_access =
		UseFeedbackLoopLayout() ? VK_ACCESS_SHADER_READ_BIT : VK_ACCESS_INPUT_ATTACHMENT_READ_BIT;
	return {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr,
		VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, dst_access, layout, layout,
		VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, ds->GetImage(),
		{static_cast<VkImageAspectFlags>(ds->HasStencilAspect() ? (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT) :
		                                                          VK_IMAGE_ASPECT_DEPTH_BIT),
			0u, 1u, 0u, 1u}};
}

VkDependencyFlags GSDeviceVK::GetFeedbackBarrierDependencyFlags() const
{
	return UseFeedbackLoopLayout() ? (VK_DEPENDENCY_BY_REGION_BIT | VK_DEPENDENCY_FEEDBACK_LOOP_BIT_EXT) :
	                                 VK_DEPENDENCY_BY_REGION_BIT;
}

void GSDeviceVK::DeclareDrawFeedbackLoop(const GSHWDrawConfig& config, const PipelineSelector& pipe)
{
	const bool rt_loop_without_read = std::exchange(m_declare_rt_loop_without_read, false);
	if (!m_declare_loop_per_draw)
		return;

	// ⚠️ Only the pipelines that would have carried the create flag declare the state dynamic, and
	// only they may be SET: calling a dynamic-state setter for state the bound pipeline specified
	// statically is itself illegal (VUID-vkCmdDraw*-None-08608, which the Khronos layer raises on
	// every ordinary draw if this early-out is missing). A pipeline without the dynamic state has
	// no loop to declare: its own value is "none". Turnip on the Adreno 6xx keeps the value set last
	// instead, and that is "none" too: EndRenderPass sees to it, and a pass with a declared loop
	// holds no such pipeline after its first reader.
	if (!pipe.IsRTFeedbackLoop() && !pipe.IsTestingAndSamplingDepth())
		return;

	// The colour aspect is narrowed to the draws that actually read the target. That is the whole
	// point: the flag word on the pipeline selector is carried across the non-readers that follow
	// a reader, so asking it alone would declare the loop for every draw in the latched pass,
	// which is what the pipeline create flag already does. The depth aspect is a straight mirror
	// of the create flag it replaces -- nothing in the per-draw work declares a depth loop.
	VkImageAspectFlags aspects = 0;
	if (pipe.IsRTFeedbackLoop() && (config.IsFeedbackLoopRT(pipe.ps) || rt_loop_without_read))
		aspects |= VK_IMAGE_ASPECT_COLOR_BIT;
	if (pipe.IsTestingAndSamplingDepth())
		aspects |= VK_IMAGE_ASPECT_DEPTH_BIT;
	DeclareFeedbackLoop(aspects);
}

void GSDeviceVK::DeclareFeedbackLoop(VkImageAspectFlags aspects)
{
	// ⚠️ Issued after the pipeline bind, every draw, deliberately: the value stays until it is set
	// again, and a draw that reads nothing must not have the one of a reader before it.
	// VK_IMAGE_ASPECT_NONE is the legal way to say "no loop".
	vkCmdSetAttachmentFeedbackLoopEnableEXT(GetCurrentCommandBuffer(), aspects);
	m_declared_loop = aspects;
}

void GSDeviceVK::SendHWDraw(const GSHWDrawConfig& config, GSTextureVK* draw_rt, GSTextureVK* draw_ds,
	bool one_barrier, bool full_barrier)
{
	// Without texture barriers only the destination-alpha loop reads in the pass, and the callers pass
	// a target only for a draw whose pipeline declares that loop.
	if (!m_features.texture_barrier && !(m_features.destination_alpha_loop && (draw_rt || draw_ds))) [[unlikely]]
	{
		Draw(config);
		return;
	}

#ifdef PCSX2_DEVBUILD
	if ((one_barrier || full_barrier) && !(config.IsFeedbackLoopRT(m_pipeline_selector.ps) || config.IsFeedbackLoopDepth(m_pipeline_selector.ps))) [[unlikely]]
		Console.Warning("VK: Possible unnecessary barrier detected.");
#endif
	VkDependencyFlags barrier_flags = GetFeedbackBarrierDependencyFlags();

	std::array<VkImageMemoryBarrier, 2> barriers;
	u32 n_barriers = 0;
	if (full_barrier || one_barrier)
	{
		if (draw_rt)
		{
			barriers[0] = GetColorBufferFeedbackBarrier(draw_rt);
			n_barriers++;
		}
		if (draw_ds)
		{
			barriers[1] = GetDepthStencilBufferFeedbackBarrier(draw_ds);
			n_barriers++;
		}
	}

	const auto IssueBarriers = [&]() {
		if (draw_rt)
		{
			vkCmdPipelineBarrier(GetCurrentCommandBuffer(),
				VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
				VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, barrier_flags, 0, nullptr, 0, nullptr, 1, &barriers[0]);
		}
		if (draw_ds)
		{
			vkCmdPipelineBarrier(GetCurrentCommandBuffer(),
				VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
				VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, barrier_flags, 0, nullptr, 0, nullptr, 1, &barriers[1]);
		}
	};

	if (full_barrier)
	{
		pxAssert(config.drawlist && !config.drawlist->empty());

		const u32 indices_per_prim = config.indices_per_prim;
		const u32 draw_list_size = static_cast<u32>(config.drawlist->size());

		GL_PUSH("Split the draw");
		g_perfmon.Put(GSPerfMon::Barriers, n_barriers * static_cast<u32>(draw_list_size));

		for (u32 n = 0, p = 0; n < draw_list_size; n++)
		{
			IssueBarriers();

			const u32 count = config.drawlist->at(n) * indices_per_prim;
			Draw(config, p, count);
			p += count;
		}

		return;
	}

	if (one_barrier)
	{
		g_perfmon.Put(GSPerfMon::Barriers, n_barriers);
		IssueBarriers();
	}

	Draw(config);

	if (config.ps.HasColorROV() || config.ps.HasDepthROV())
		g_perfmon.Put(GSPerfMon::DrawCallsROV, 1);
}

void GSDeviceVK::CollectDriverReport(GSDriverReport::BackendReport& out) const
{
	using namespace GSDriverReport;

	// The base object is replaced below by one carrying the whole resolver result.
	GSDevice::CollectDriverReport(out);

	out.has_served_facts = true;
	out.vendor_id = m_device_properties.vendorID;
	out.device_name = m_device_properties.deviceName;
	if (m_optional_extensions.vk_khr_driver_properties)
	{
		out.driver_id = static_cast<u32>(m_device_driver_properties.driverID);
		out.driver_name = m_device_driver_properties.driverName;
		out.driver_info = m_device_driver_properties.driverInfo;
	}

	VulkanLiveFacts live;
	live.enabled_instance_extensions = s_enabled_instance_extensions;
	live.enabled_device_extensions = m_enabled_device_extensions;
	live.missing_device_extensions = m_missing_device_extensions;
	live.instance_api_version = VK_API_VERSION_1_1;
	{
		JsonWriter vw;
		WriteVulkanInstance(vw, out.steps, "vulkan", m_instance, m_physical_device, &live, nullptr);
		out.vulkan_json = vw.TakeString();
	}

	JsonWriter w;
	w.BeginObject();
	w.KeyString("device_name", m_name);
	w.KeyUInt("max_texture_size", m_max_texture_size);
	w.KeyString("self_read_road", m_report_self_read_road);

	w.Key("roads");
	w.BeginObject();
	w.KeyBool("texture_barrier", m_features.texture_barrier);
	w.KeyBool("framebuffer_fetch_in_tile", m_features.framebuffer_fetch);
	w.KeyBool("feedback_loop_layout", UseFeedbackLoopLayout());
	w.KeyBool("declared_loop_orders_overlap", m_features.declared_feedback_loop_orders_overlap);
	w.KeyString("feedback_loop_declaration", m_declare_loop_per_draw ? "dynamic per draw" : "pipeline create flag");
	w.KeyBool("depth_loop_declared", m_report_declare_depth_loop);
	w.KeyBool("depth_feedback", m_features.depth_feedback);
	w.KeyBool("push_descriptors", m_use_push_descriptors);
	w.KeyString("stream_rings", GSStreamRingMemoryRoadName(m_stream_ring_memory.road));
	w.KeyUInt("stream_ring_memory_type", m_stream_ring_memory.type_index);
	w.KeyBool("gpu_timing_supported", m_gpu_timing_supported);
	w.KeyBool("present_spinning_supported", m_spinning_supported);
	w.KeyBool("measurement_overrides_set", g_gs_measurement_overrides.Any());
	w.EndObject();

	w.Key("features");
	WriteFeatureSupport(w, m_features);

	w.Key("profile");
	{
		ServedDriverFacts facts;
		facts.vendor_id = out.vendor_id;
		facts.driver_id = out.driver_id;
		facts.driver_name = out.driver_name;
		facts.driver_info = out.driver_info;
		facts.device_name = out.device_name;
		WriteGpuProfile(w, m_gpu_profile, &m_device_rules, ClassifyServedDriver(facts).answered);
	}

	w.Key("optional_extensions");
	w.BeginObject();
#define OPT(name) w.KeyBool(#name, m_optional_extensions.name)
	OPT(vk_ext_provoking_vertex);
	OPT(vk_ext_memory_budget);
	OPT(vk_calibrated_timestamps);
	OPT(vk_ext_rasterization_order_attachment_access);
	OPT(vk_ext_roaa_depth);
	OPT(vk_ext_full_screen_exclusive);
	OPT(vk_ext_line_rasterization);
	OPT(vk_swapchain_maintenance1);
	OPT(vk_swapchain_maintenance1_is_khr);
	OPT(vk_khr_push_descriptor);
	OPT(vk_khr_driver_properties);
	OPT(vk_ext_attachment_feedback_loop_layout);
	OPT(vk_ext_attachment_feedback_loop_dynamic_state);
	OPT(vk_ext_fragment_shader_interlock);
	OPT(vk_khr_vulkan_memory_model);
	OPT(vk_ext_robustness2_null_descriptor);
	OPT(vk_ext_device_fault);
	OPT(vk_ext_image_compression_control);
	OPT(vk_ext_host_query_reset);
#undef OPT
	w.EndObject();

	w.Key("enabled_core_features");
	WriteVulkanCoreFeatures(w, m_device_features);

	w.EndObject();
	out.backend_json = w.TakeString();
}

#ifdef __ANDROID__

// Remote play's frames (GS/GSRemotePlay.h). Every presented frame is drawn at the stream's size and
// copied into a free slot, recorded into the frame's own command buffer ahead of the present, which
// submits it with everything else. The app's video thread picks it up once the GPU marks it done.

void GSDeviceVK::RemotePlayVSync(GSTexture* src, const GSVector4& src_uv, const GSVector4& area)
{
	const u32 max_size = GSRemotePlay::g_max_size.load(std::memory_order_acquire);
	if (max_size == 0)
	{
		if (m_rp_published || m_rp_frame || m_rp_marker_buffer != VK_NULL_HANDLE)
			RemotePlayRelease(false);
		return;
	}

	GSRemotePlay::g_frames.fetch_add(1, std::memory_order_relaxed);

	// A slot the app's side has finished with. When the GPU or the app still holds all of them, this
	// frame is dropped rather than waited for.
	GSRemotePlay::Ring& ring = m_rp_ring;
	u32 index = 0;
	while (index < ring.slots.size() &&
		   ring.slots[index].state.load(std::memory_order_acquire) != GSRemotePlay::SlotFree)
	{
		index++;
	}
	if (index == ring.slots.size())
	{
		GSRemotePlay::g_skipped.fetch_add(1, std::memory_order_relaxed);
		return;
	}
	GSRemotePlay::Slot& slot = ring.slots[index];

	// Every frame is the stream's full size, whatever size the game's is. Games switch sizes between
	// menus, videos and play, and a stream that followed them would restart the encoder here and the
	// decoder on the friend's device at each switch: a hitch every time. NV12 wants the width a
	// multiple of 4 and the height even.
	const u32 width = std::max(4u, (max_size >> 16) & ~3u);
	const u32 height = std::max(2u, (max_size & 0xffffu) & ~1u);

	if (!m_rp_frame || static_cast<u32>(m_rp_frame->GetWidth()) != width ||
		static_cast<u32>(m_rp_frame->GetHeight()) != height)
	{
		m_rp_frame = GSTextureVK::Create(GSTexture::Usage::RenderTarget, GSTexture::Format::Color, width, height, 1);
		if (!m_rp_frame)
		{
			GSRemotePlay::g_skipped.fetch_add(1, std::memory_order_relaxed);
			return;
		}
	}

	// The slot's storage. A free slot is nobody's, so it can be replaced here, and a frame of either
	// kind can go into any slot.
	RemotePlayHardware& hardware = m_rp_hardware[index];
	RemotePlayReadback& readback = m_rp_readback[index];
	bool use_hardware = GSRemotePlay::g_hardware.load(std::memory_order_acquire) && !m_rp_hardware_failed &&
						m_optional_extensions.vk_android_external_memory_ahb &&
						vkGetAndroidHardwareBufferPropertiesANDROID != nullptr;

	if (use_hardware && (!hardware.buffer || hardware.width != width || hardware.height != height))
	{
		RemotePlayHardware created;
		const bool ok = RemotePlayCreateHardware(created, width, height);
		{
			// The app takes its own reference to a slot's buffer under the lock.
			std::lock_guard lock(GSRemotePlay::g_mutex);
			RemotePlayDiscard(hardware, false);
			if (ok)
				hardware = created;
			slot.hardware_buffer = ok ? hardware.buffer : nullptr;
			slot.generation = ok ? GSRemotePlay::g_generation.fetch_add(1, std::memory_order_relaxed) + 1 : 0;
		}
		if (!ok)
		{
			// Frames go through the CPU from here on, for as long as this device lives.
			m_rp_hardware_failed = true;
			use_hardware = false;
			Console.Warning("VK: Remote play: no shared frame buffers on this device, reading frames back instead.");
		}
	}

	const u32 rgba_size = width * height * 4;
	if (!use_hardware && (!readback.buffer || readback.size < rgba_size))
	{
		RemotePlayDiscard(readback, false);
		if (!RemotePlayCreateReadback(readback, rgba_size))
		{
			GSRemotePlay::g_skipped.fetch_add(1, std::memory_order_relaxed);
			return;
		}
		slot.data = readback.data;
	}

	// One u32 per slot, cleared once and kept mapped, so checking a slot costs a memory read.
	if (m_rp_marker_buffer == VK_NULL_HANDLE)
	{
		const VkBufferCreateInfo bci = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, nullptr, 0,
			sizeof(u32) * ring.slots.size(), VK_BUFFER_USAGE_TRANSFER_DST_BIT, VK_SHARING_MODE_EXCLUSIVE, 0, nullptr};
		VmaAllocationCreateInfo aci = {};
		aci.usage = VMA_MEMORY_USAGE_GPU_TO_CPU;
		aci.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT;
		aci.requiredFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
		VmaAllocationInfo ai = {};
		if (vmaCreateBuffer(m_allocator, &bci, &aci, &m_rp_marker_buffer, &m_rp_marker_allocation, &ai) != VK_SUCCESS ||
			!ai.pMappedData)
		{
			if (m_rp_marker_buffer != VK_NULL_HANDLE)
				vmaDestroyBuffer(m_allocator, m_rp_marker_buffer, m_rp_marker_allocation);
			m_rp_marker_buffer = VK_NULL_HANDLE;
			m_rp_marker_allocation = VK_NULL_HANDLE;
			GSRemotePlay::g_skipped.fetch_add(1, std::memory_order_relaxed);
			return;
		}
		std::memset(ai.pMappedData, 0, sizeof(u32) * ring.slots.size());
		ring.markers = static_cast<const volatile u32*>(ai.pMappedData);
	}

	if (!m_rp_published)
	{
		std::lock_guard lock(GSRemotePlay::g_mutex);
		ring.prepare_read = &GSDeviceVK::RemotePlayPrepareRead;
		ring.context = this;
		GSRemotePlay::g_ring = &ring;
		m_rp_published = true;
	}

	// The picture where it goes, black around it. The clear also gives every pixel full alpha, which
	// the draw then leaves alone: the game's own alpha means nothing on a screen.
	ClearRenderTarget(m_rp_frame.get(), 0xFF000000u);
	if (src)
	{
		const float fw = static_cast<float>(width);
		const float fh = static_cast<float>(height);
		const GSVector4 dst(area.x * fw, area.y * fh, (area.x + area.z) * fw, (area.y + area.w) * fh);
		StretchRect(src, src_uv, m_rp_frame.get(), dst, ShaderConvertSelector(ShaderConvert::COPY, 0x7), Biln);
	}
	else
	{
		m_rp_frame->CommitClear();
	}
	EndRenderPass();

	const VkCommandBuffer cmd = GetCurrentCommandBuffer();
	m_rp_frame->TransitionToLayout(GSTextureVK::Layout::TransferSrc);
	m_rp_frame->SetUseFenceCounter(GetCurrentFenceCounter());

	if (use_hardware)
	{
		const VkImageSubresourceRange range = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};

		// Whatever the encoder last read from it is discarded, so no ownership transfer back is needed.
		VkImageMemoryBarrier acquire = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
		acquire.srcAccessMask = 0;
		acquire.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
		acquire.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
		acquire.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
		acquire.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		acquire.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		acquire.image = hardware.image;
		acquire.subresourceRange = range;
		vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0,
			nullptr, 1, &acquire);

		const VkImageCopy copy = {{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
			{0, 0, 0}, {width, height, 1}};
		vkCmdCopyImage(cmd, m_rp_frame->GetImage(), m_rp_frame->GetVkLayout(), hardware.image,
			VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);

		// Handed to the encoder's side (GL, on the same GPU): released to the foreign queue family.
		// The second scope is TRANSFER, not BOTTOM_OF_PIPE, so the marker write below waits for the
		// release and its layout change, and a landed marker means GL may read.
		VkImageMemoryBarrier release = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
		release.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
		release.dstAccessMask = 0;
		release.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
		release.newLayout = VK_IMAGE_LAYOUT_GENERAL;
		release.srcQueueFamilyIndex = m_graphics_queue_family_index;
		release.dstQueueFamilyIndex = VK_QUEUE_FAMILY_FOREIGN_EXT;
		release.image = hardware.image;
		release.subresourceRange = range;
		vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0,
			nullptr, 1, &release);
	}
	else
	{
		const VkBufferImageCopy region = {0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {width, height, 1}};
		vkCmdCopyImageToBuffer(cmd, m_rp_frame->GetImage(), m_rp_frame->GetVkLayout(), readback.buffer, 1, &region);

		// The frame goes out to the host, and the marker write waits for it, so a marker that shows
		// this slot's number means its frame is in.
		const VkBufferMemoryBarrier out = {VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER, nullptr, VK_ACCESS_TRANSFER_WRITE_BIT,
			VK_ACCESS_HOST_READ_BIT, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, readback.buffer, 0, rgba_size};
		vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
			VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_HOST_BIT, 0, 0, nullptr, 1, &out, 0, nullptr);
	}

	// 0 is what a cleared marker reads.
	if (++m_rp_seq == 0)
		++m_rp_seq;

	vkCmdFillBuffer(cmd, m_rp_marker_buffer, index * sizeof(u32), sizeof(u32), m_rp_seq);
	const VkBufferMemoryBarrier marker = {VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER, nullptr, VK_ACCESS_TRANSFER_WRITE_BIT,
		VK_ACCESS_HOST_READ_BIT, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, m_rp_marker_buffer,
		index * sizeof(u32), sizeof(u32)};
	vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 0, nullptr, 1, &marker, 0,
		nullptr);

	slot.seq = m_rp_seq;
	slot.width = width;
	slot.height = height;
	slot.hardware = use_hardware;
	slot.recorded_ns = static_cast<u64>(std::chrono::duration_cast<std::chrono::nanoseconds>(
		std::chrono::steady_clock::now().time_since_epoch()).count());
	slot.state.store(GSRemotePlay::SlotRecorded, std::memory_order_release);

	// Wakes the app's thread, which then waits the few ms until the GPU has the frame done.
	GSRemotePlay::NotifyRecorded();
}

// An AHardwareBuffer the GPU can copy a frame into and the encoder's GL can read, imported as an
// image with its own dedicated memory. False, with nothing left allocated, when any step fails.
bool GSDeviceVK::RemotePlayCreateHardware(RemotePlayHardware& hardware, u32 width, u32 height)
{
	AHardwareBuffer_Desc desc = {};
	desc.width = width;
	desc.height = height;
	desc.layers = 1;
	desc.format = AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM;
	// CPU_READ_RARELY although the CPU never reads it: it keeps gralloc from picking a compressed GPU
	// layout. The writer can be Turnip while the reader is the system GLES driver, and a plain linear
	// buffer is the one layout both are sure to agree on.
	desc.usage = AHARDWAREBUFFER_USAGE_GPU_COLOR_OUTPUT | AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE |
				 AHARDWAREBUFFER_USAGE_CPU_READ_RARELY;
	if (AHardwareBuffer_allocate(&desc, &hardware.buffer) != 0 || !hardware.buffer)
	{
		hardware.buffer = nullptr;
		return false;
	}

	VkAndroidHardwareBufferFormatPropertiesANDROID format_properties = {
		VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_FORMAT_PROPERTIES_ANDROID};
	VkAndroidHardwareBufferPropertiesANDROID properties = {
		VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_PROPERTIES_ANDROID, &format_properties};
	if (vkGetAndroidHardwareBufferPropertiesANDROID(m_device, hardware.buffer, &properties) != VK_SUCCESS ||
		properties.memoryTypeBits == 0 || format_properties.format != VK_FORMAT_R8G8B8A8_UNORM)
	{
		RemotePlayDiscard(hardware, true);
		return false;
	}

	VkExternalMemoryImageCreateInfo external = {VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO};
	external.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_ANDROID_HARDWARE_BUFFER_BIT_ANDROID;

	VkImageCreateInfo ici = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, &external};
	ici.imageType = VK_IMAGE_TYPE_2D;
	ici.format = VK_FORMAT_R8G8B8A8_UNORM;
	ici.extent = {width, height, 1};
	ici.mipLevels = 1;
	ici.arrayLayers = 1;
	ici.samples = VK_SAMPLE_COUNT_1_BIT;
	ici.tiling = VK_IMAGE_TILING_OPTIMAL;
	ici.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
	ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
	ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	if (vkCreateImage(m_device, &ici, nullptr, &hardware.image) != VK_SUCCESS)
	{
		hardware.image = VK_NULL_HANDLE;
		RemotePlayDiscard(hardware, true);
		return false;
	}

	VkImportAndroidHardwareBufferInfoANDROID import = {VK_STRUCTURE_TYPE_IMPORT_ANDROID_HARDWARE_BUFFER_INFO_ANDROID};
	import.buffer = hardware.buffer;
	VkMemoryDedicatedAllocateInfo dedicated = {VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO, &import};
	dedicated.image = hardware.image;
	VkMemoryAllocateInfo mai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, &dedicated};
	mai.allocationSize = properties.allocationSize;
	mai.memoryTypeIndex = static_cast<u32>(std::countr_zero(properties.memoryTypeBits));
	if (vkAllocateMemory(m_device, &mai, nullptr, &hardware.memory) != VK_SUCCESS)
	{
		hardware.memory = VK_NULL_HANDLE;
		RemotePlayDiscard(hardware, true);
		return false;
	}

	if (vkBindImageMemory(m_device, hardware.image, hardware.memory, 0) != VK_SUCCESS)
	{
		RemotePlayDiscard(hardware, true);
		return false;
	}

	hardware.width = width;
	hardware.height = height;
	return true;
}

// The buffer itself lives on for as long as the encoder's GL still holds an image of it.
void GSDeviceVK::RemotePlayDiscard(RemotePlayHardware& hardware, bool device_idle)
{
	const RemotePlayHardware gone = hardware;
	hardware = {};
	if (!gone.buffer && gone.image == VK_NULL_HANDLE && gone.memory == VK_NULL_HANDLE)
		return;

	const auto destroy = [device = m_device, gone]() {
		if (gone.image != VK_NULL_HANDLE)
			vkDestroyImage(device, gone.image, nullptr);
		if (gone.memory != VK_NULL_HANDLE)
			vkFreeMemory(device, gone.memory, nullptr);
		if (gone.buffer)
			AHardwareBuffer_release(gone.buffer);
	};
	if (device_idle)
		destroy();
	else
		m_frame_resources[m_current_frame].cleanup_resources.push_back(destroy);
}

// A readback slot's buffer, mapped for as long as it exists. Its own memory, so making it visible to
// the CPU (RemotePlayPrepareRead) touches nothing else's.
bool GSDeviceVK::RemotePlayCreateReadback(RemotePlayReadback& readback, u32 size)
{
	const VkBufferCreateInfo bci = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, nullptr, 0, size,
		VK_BUFFER_USAGE_TRANSFER_DST_BIT, VK_SHARING_MODE_EXCLUSIVE, 0, nullptr};
	VmaAllocationCreateInfo aci = {};
	aci.usage = VMA_MEMORY_USAGE_GPU_TO_CPU;
	aci.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT | VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT;
	// As GSDownloadTextureVK chooses, for the same reason: cached reads are far faster, except on the
	// Mali drivers its profile says otherwise for.
	const bool prefer_coherent = IsDeviceMali() && GetMobileDriverProfile().UsesWorkaround(DriverWorkaround::PreferCoherentReadback);
	aci.preferredFlags = prefer_coherent ? VK_MEMORY_PROPERTY_HOST_COHERENT_BIT : VK_MEMORY_PROPERTY_HOST_CACHED_BIT;

	VmaAllocationInfo ai = {};
	if (vmaCreateBuffer(m_allocator, &bci, &aci, &readback.buffer, &readback.allocation, &ai) != VK_SUCCESS ||
		!ai.pMappedData)
	{
		if (readback.buffer != VK_NULL_HANDLE)
			vmaDestroyBuffer(m_allocator, readback.buffer, readback.allocation);
		readback = {};
		return false;
	}

	VkMemoryPropertyFlags flags = 0;
	vmaGetMemoryTypeProperties(m_allocator, ai.memoryType, &flags);
	readback.memory = ai.deviceMemory;
	readback.data = static_cast<const u8*>(ai.pMappedData);
	readback.size = size;
	readback.coherent = (flags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0;
	return true;
}

void GSDeviceVK::RemotePlayDiscard(RemotePlayReadback& readback, bool device_idle)
{
	if (readback.buffer != VK_NULL_HANDLE)
	{
		if (device_idle)
			vmaDestroyBuffer(m_allocator, readback.buffer, readback.allocation);
		else
			DeferBufferDestruction(readback.buffer, readback.allocation);
	}
	readback = {};
}

// The app's video thread, under GSRemotePlay::g_mutex, before it reads a readback slot. The slot's
// buffer cannot go meanwhile: the GS thread replaces buffers only in free slots, and withdraws the
// ring under the same lock before it lets them go.
void GSDeviceVK::RemotePlayPrepareRead(void* context, u32 index)
{
	GSDeviceVK* const device = static_cast<GSDeviceVK*>(context);
	const RemotePlayReadback& readback = device->m_rp_readback[index];
	if (readback.coherent || readback.memory == VK_NULL_HANDLE)
		return;

	const VkMappedMemoryRange range = {VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE, nullptr, readback.memory, 0, VK_WHOLE_SIZE};
	vkInvalidateMappedMemoryRanges(device->m_device, 1, &range);
}

// Everything remote play allocated goes once it stops, or with the device. device_idle: the GPU has
// nothing in flight, so it all goes at once; otherwise once the frames that used it are done. A frame
// the encoder still holds needs no waiting: its buffer outlives the image for as long as GL has it.
void GSDeviceVK::RemotePlayRelease(bool device_idle)
{
	GSRemotePlay::Ring& ring = m_rp_ring;
	{
		// The app's side reads slots under this lock, so once the ring is withdrawn nothing reads it.
		std::lock_guard lock(GSRemotePlay::g_mutex);
		if (GSRemotePlay::g_ring == &ring)
			GSRemotePlay::g_ring = nullptr;

		for (GSRemotePlay::Slot& slot : ring.slots)
		{
			slot.state.store(GSRemotePlay::SlotFree, std::memory_order_relaxed);
			slot.data = nullptr;
			slot.hardware_buffer = nullptr;
			slot.generation = 0;
			slot.hardware = false;
		}
		ring.markers = nullptr;
	}
	m_rp_published = false;

	for (u32 i = 0; i < ring.slots.size(); i++)
	{
		RemotePlayDiscard(m_rp_hardware[i], device_idle);
		RemotePlayDiscard(m_rp_readback[i], device_idle);
	}

	if (m_rp_marker_buffer != VK_NULL_HANDLE)
	{
		if (device_idle)
			vmaDestroyBuffer(m_allocator, m_rp_marker_buffer, m_rp_marker_allocation);
		else
			DeferBufferDestruction(m_rp_marker_buffer, m_rp_marker_allocation);
		m_rp_marker_buffer = VK_NULL_HANDLE;
		m_rp_marker_allocation = VK_NULL_HANDLE;
	}

	m_rp_frame.reset();
}

#endif // __ANDROID__
