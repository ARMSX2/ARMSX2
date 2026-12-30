// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GS/GSHostOverlay.h"

#include "GS/GS.h"
#include "GS/Renderers/Common/GSDevice.h"
#include "GS/Renderers/Common/GSTexture.h"
#include "ImGui/FullscreenUI.h"
#include "ImGui/ImGuiFullscreen.h"
#include "ImGui/ImGuiManager.h"
#include "MTGS.h"

#ifdef ENABLE_VULKAN
#include "GS/Renderers/Vulkan/GSDeviceVK.h"
#include "GS/Renderers/Vulkan/GSTextureVK.h"
#endif

#include "common/Console.h"
#include "common/HeapArray.h"

#include "imgui.h"

#include <cstring>

namespace GSHostOverlay
{
	std::atomic<u32> Detail::s_flags{0};
	bool Detail::s_in_frame = false;

	/// One present is not always enough to get a picture onto the screen (see MTGS::UpdateDisplayWindow), so
	/// a request asks for a few.
	static constexpr u32 PRESENTS_PER_REQUEST = 3;
	static std::atomic<u32> s_idle_presents{0};

	static std::atomic<void (*)()> s_pause_menu_handler{nullptr};

	static std::atomic<u64> s_frames{0};
	static std::atomic<u64> s_client_calls{0};

	// Everything below belongs to the GS thread.
	static Client* s_client = nullptr;
	static GSTexture* s_texture = nullptr;
	/// The texture holds a picture.
	static bool s_has_picture = false;
	/// CreateGPU succeeded on this device.
	static bool s_gpu_ready = false;
	/// The client cannot use this device, so its picture is drawn in memory until the next one.
	static bool s_gpu_failed = false;
	static bool s_device_lost = false;
	/// DrawSoftware's picture. Kept, because the client only fills it when something changed.
	static DynamicHeapArray<u8, 64> s_pixels;
	static u32 s_pixels_width = 0;
	static u32 s_pixels_height = 0;

	static void ReleaseTexture(bool device_lost);
	static bool DrawVulkan(const GSVector2i& size);
	static bool DrawInMemory(const GSVector2i& size);
} // namespace GSHostOverlay

void GSHostOverlay::Register(Client* client)
{
	s_client = client;
	Detail::s_flags.fetch_or(Detail::REGISTERED, std::memory_order_release);
	MTGS::SetRunIdle(true);
	RequestPresent();
}

void GSHostOverlay::Unregister()
{
	Detail::s_flags.store(0, std::memory_order_release);
	RequestPresent();
}

void GSHostOverlay::SetVisible(bool visible, bool opaque)
{
	constexpr u32 mask = Detail::VISIBLE | Detail::OPAQUE;
	const u32 bits = (visible ? Detail::VISIBLE : 0) | (opaque ? Detail::OPAQUE : 0);
	u32 flags = Detail::s_flags.load(std::memory_order_relaxed);
	do
	{
		if (!(flags & Detail::REGISTERED) || (flags & mask) == bits)
			return;
	} while (!Detail::s_flags.compare_exchange_weak(flags, (flags & ~mask) | bits, std::memory_order_acq_rel));
	RequestPresent();
}

void GSHostOverlay::SetPauseMenuHandler(void (*handler)())
{
	s_pause_menu_handler.store(handler, std::memory_order_release);
}

bool GSHostOverlay::OpenPauseMenu()
{
	void (*const handler)() = s_pause_menu_handler.load(std::memory_order_acquire);
	if (!handler)
		return false;

	handler();
	return true;
}

void GSHostOverlay::RequestPresent()
{
	s_idle_presents.store(PRESENTS_PER_REQUEST, std::memory_order_release);
	MTGS::WakeForIdlePresent();
}

void GSHostOverlay::NoteWork()
{
	s_idle_presents.store(PRESENTS_PER_REQUEST, std::memory_order_release);
}

bool GSHostOverlay::TakeIdlePresent()
{
	u32 left = s_idle_presents.load(std::memory_order_acquire);
	while (left != 0)
	{
		if (s_idle_presents.compare_exchange_weak(left, left - 1, std::memory_order_acq_rel))
			return true;
	}

	// The core's own windows and messages animate. Messages are not drawn under an opaque overlay.
	return IsOpaque() ? (FullscreenUI::HasActiveWindow() || ImGuiFullscreen::HasActiveNotifications()) :
						ImGuiManager::HasPresentableOverlayContent();
}

GSHostOverlay::Counters GSHostOverlay::GetCounters()
{
	return {s_frames.load(std::memory_order_relaxed), s_client_calls.load(std::memory_order_relaxed)};
}

bool GSHostOverlay::IsOverlayTexture(u64 id)
{
	return id == reinterpret_cast<uintptr_t>(s_texture->GetNativeHandle());
}

void GSHostOverlay::ReleaseTexture(bool device_lost)
{
	if (s_gpu_ready)
	{
		// The client waits for its work on the graphics queue, which nothing else may be using then.
		GSDrainBackQueue();
		s_client_calls.fetch_add(1, std::memory_order_relaxed);
		s_client->DestroyGPU(device_lost);
		s_gpu_ready = false;
	}

	g_gs_device->Recycle(std::exchange(s_texture, nullptr));
	s_has_picture = false;
	Detail::s_in_frame = false;
}

void GSHostOverlay::DeviceLost()
{
	s_device_lost = true;
}

void GSHostOverlay::DeviceClosing()
{
	if (s_texture || s_gpu_ready)
		ReleaseTexture(s_device_lost);
	s_device_lost = false;
	s_gpu_failed = false;

	// The next device starts with an empty screen.
	NoteWork();
}

void GSHostOverlay::BeginFrame()
{
	Detail::s_in_frame = false;

	const GSVector2i size = g_gs_device->GetPresentationSize();
	if (size.x <= 0 || size.y <= 0)
		return;

	if (s_texture && s_texture->GetSize() != size)
		ReleaseTexture(false);

	Detail::s_in_frame = (g_gs_device->GetRenderAPI() == RenderAPI::Vulkan && !s_gpu_failed) ? DrawVulkan(size) : DrawInMemory(size);
}

#ifdef ENABLE_VULKAN
// Skia selects secondary command buffers for Arm GPUs. malisx2 only executes
// primary buffers and Skiko exposes no option for this. Use Skia's generic
// path for this context only, leaving driver detection in the GS untouched.
static void VKAPI_CALL OverlayProperties(VkPhysicalDevice device, VkPhysicalDeviceProperties* properties)
{
	vkGetPhysicalDeviceProperties(device, properties);
	properties->vendorID = 0;
}

static void VKAPI_CALL OverlayProperties2(VkPhysicalDevice device, VkPhysicalDeviceProperties2* properties)
{
	vkGetPhysicalDeviceProperties2(device, properties);
	properties->properties.vendorID = 0;
}

static PFN_vkVoidFunction VKAPI_CALL MaliSX2OverlayProc(VkInstance instance, const char* name)
{
	const auto proc = vkGetInstanceProcAddr(instance, name);
	if (proc && std::strcmp(name, "vkGetPhysicalDeviceProperties") == 0)
		return reinterpret_cast<PFN_vkVoidFunction>(OverlayProperties);
	if (proc && (std::strcmp(name, "vkGetPhysicalDeviceProperties2") == 0 ||
					std::strcmp(name, "vkGetPhysicalDeviceProperties2KHR") == 0))
		return reinterpret_cast<PFN_vkVoidFunction>(OverlayProperties2);
	return proc;
}
#endif

bool GSHostOverlay::DrawVulkan(const GSVector2i& size)
{
#ifdef ENABLE_VULKAN
	GSDeviceVK* const dev = GSDeviceVK::GetInstance();

	if (!s_gpu_ready)
	{
		const VulkanDevice device = {
			reinterpret_cast<uintptr_t>(dev->GetVulkanInstance()),
			reinterpret_cast<uintptr_t>(dev->GetPhysicalDevice()),
			reinterpret_cast<uintptr_t>(dev->GetDevice()),
			reinterpret_cast<uintptr_t>(dev->GetGraphicsQueue()),
			dev->GetGraphicsQueueFamilyIndex(),
			reinterpret_cast<uintptr_t>(dev->IsDeviceMaliSX2() ? MaliSX2OverlayProc : vkGetInstanceProcAddr),
			reinterpret_cast<uintptr_t>(vkGetDeviceProcAddr),
			// What the instance was created for, whatever the device offers beyond it.
			VK_API_VERSION_1_1,
		};
		s_client_calls.fetch_add(1, std::memory_order_relaxed);
		if (!s_client->CreateGPU(device))
		{
			Console.Error("GS: the host overlay cannot use this Vulkan device, drawing it on the CPU.");
			s_gpu_failed = true;
			return DrawInMemory(size);
		}
		s_gpu_ready = true;
		s_pixels.deallocate();
		s_pixels_width = 0;
		s_pixels_height = 0;
	}

	if (!s_texture)
	{
		s_texture = dev->CreateRenderTarget(size, GSTexture::Format::Color, false, false);
		if (!s_texture)
			return false;
#ifdef PCSX2_DEVBUILD
		s_texture->SetDebugName("Host overlay");
#endif
		s_texture->SetState(GSTexture::State::Dirty);
		s_has_picture = false;
	}

	// The client submits by itself, ahead of the command buffer being recorded here. So the image has to be
	// in the right layout on the queue already, not just in this command buffer. AfterPresentPass sees to
	// that, except for a new image and after a present that was given up.
	GSTextureVK* const tex = static_cast<GSTextureVK*>(s_texture);
	if (tex->GetLayout() != GSTextureVK::Layout::ColorAttachment)
	{
		dev->EndRenderPass();
		tex->TransitionToLayout(GSTextureVK::Layout::ColorAttachment);
		dev->ExecuteCommandBuffer(false);
	}

	// Not told about the image's other usages: with an input attachment the client could end in another layout.
	constexpr VkImageUsageFlags usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
										VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
	s_client_calls.fetch_add(1, std::memory_order_relaxed);
	const DrawResult result = s_client->DrawGPU(reinterpret_cast<u64>(tex->GetImage()), static_cast<u32>(tex->GetVkFormat()),
		usage, static_cast<u32>(size.x), static_cast<u32>(size.y));
	if (result == DrawResult::Failed)
	{
		// The client may already have consumed the new recording. Repaint it
		// into a fresh upload texture even if there is no further input.
		Console.Error("GS: the host overlay could not draw on Vulkan, drawing it on the CPU.");
		ReleaseTexture(false);
		s_gpu_failed = true;
		return DrawInMemory(size);
	}
	s_has_picture |= (result == DrawResult::Drawn);
	if (!s_has_picture)
		return false;

	dev->EndRenderPass();
	tex->TransitionToLayout(GSTextureVK::Layout::ShaderReadOnly);
	return true;
#else
	return false;
#endif
}

bool GSHostOverlay::DrawInMemory(const GSVector2i& size)
{
	const u32 width = static_cast<u32>(size.x);
	const u32 height = static_cast<u32>(size.y);
	const u32 stride = width * sizeof(u32);
	if (s_pixels_width != width || s_pixels_height != height)
	{
		s_pixels.resize(static_cast<size_t>(stride) * height);
		s_pixels.fill(0);
		s_pixels_width = width;
		s_pixels_height = height;
	}

	s_client_calls.fetch_add(1, std::memory_order_relaxed);
	const bool drawn = s_client->DrawSoftware(s_pixels.data(), width, height, stride);

	const bool new_texture = !s_texture;
	if (new_texture)
	{
		s_texture = g_gs_device->CreateTexture(size, 1, GSTexture::Format::Color);
		if (!s_texture)
			return false;
#ifdef PCSX2_DEVBUILD
		s_texture->SetDebugName("Host overlay");
#endif
	}

	if (drawn || new_texture)
		s_has_picture = s_texture->Update(GSVector4i::loadh(size), s_pixels.data(), stride);

#ifdef ENABLE_VULKAN
	if (g_gs_device->GetRenderAPI() == RenderAPI::Vulkan)
	{
		GSDeviceVK::GetInstance()->EndRenderPass();
		static_cast<GSTextureVK*>(s_texture)->TransitionToLayout(GSTextureVK::Layout::ShaderReadOnly);
	}
#endif
	return s_has_picture;
}

void GSHostOverlay::CancelFrame()
{
	Detail::s_in_frame = false;
}

void GSHostOverlay::DrawToImGui()
{
	const GSVector2i size = s_texture->GetSize();
	ImGui::GetBackgroundDrawList()->AddImage(reinterpret_cast<ImTextureID>(s_texture->GetNativeHandle()),
		ImVec2(0.0f, 0.0f), ImVec2(static_cast<float>(size.x), static_cast<float>(size.y)));
}

void GSHostOverlay::AfterPresentPass()
{
#ifdef ENABLE_VULKAN
	if (s_gpu_ready)
		static_cast<GSTextureVK*>(s_texture)->TransitionToLayout(GSTextureVK::Layout::ColorAttachment);
#endif
}

void GSHostOverlay::EndFrame()
{
	Detail::s_in_frame = false;
	s_frames.fetch_add(1, std::memory_order_relaxed);
	s_client_calls.fetch_add(1, std::memory_order_relaxed);
	s_client->OnPresented();
}
