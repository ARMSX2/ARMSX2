// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Pcsx2Types.h"

#include <atomic>

/// A full-window picture drawn by the frontend and shown over the game, under the OSD. The Linux
/// SDL program draws the Kotlin UI with it (ENABLE_KOTLIN_UI); no other build has it.
///
/// The GS owns the image. Once a frame, before the present pass, it hands the image to the client,
/// which draws into it if it has something new. The present pass then draws it through ImGui's
/// background list, which also gives it the present rotation of a portrait panel.
///
/// With the overlay hidden, a present tests the flags below and does nothing else.
namespace GSHostOverlay
{
	/// Vulkan handles as integers, the form the client passes on to Java.
	struct VulkanDevice
	{
		u64 instance;
		u64 physical_device;
		u64 device;
		u64 queue;
		u32 queue_family;
		u64 get_instance_proc_addr;
		u64 get_device_proc_addr;
		u32 api_version;
	};

	enum class DrawResult
	{
		Failed,
		Unchanged,
		Drawn,
	};

	/// Implemented by the frontend. GS thread only.
	class Client
	{
	public:
		virtual ~Client() = default;

		/// The device is open and the overlay is about to be drawn on it for the first time.
		virtual bool CreateGPU(const VulkanDevice& device) = 0;

		/// Draws into `image` and submits to the graphics queue, if there is anything new or the image is
		/// not the one of the last call. The image is in COLOR_ATTACHMENT_OPTIMAL before and after. The
		/// picture has premultiplied alpha.
		virtual DrawResult DrawGPU(u64 image, u32 vk_format, u32 vk_usage, u32 width, u32 height) = 0;

		/// The image is about to be destroyed, and possibly the device. CreateGPU comes again before the next
		/// draw. `device_lost`: waiting for the GPU would not end.
		virtual void DestroyGPU(bool device_lost) = 0;

		/// The same picture into memory, premultiplied RGBA8, for renderers without Vulkan. False: nothing new.
		virtual bool DrawSoftware(u8* pixels, u32 width, u32 height, u32 stride) = 0;

		/// A frame with the overlay in it has been presented.
		virtual void OnPresented() = 0;
	};

#ifdef ENABLE_KOTLIN_UI
	namespace Detail
	{
		constexpr u32 VISIBLE = 1u << 0;
		constexpr u32 OPAQUE = 1u << 1;
		constexpr u32 REGISTERED = 1u << 2;
		extern std::atomic<u32> s_flags;
		/// The present under way shows the overlay. GS thread.
		extern bool s_in_frame;
	} // namespace Detail

	/// Installs the client. The object has to stay for the life of the process. Any thread.
	void Register(Client* client);

	/// Hides the overlay for good and hands the program back to Big Picture. Any thread.
	void Unregister();

	inline bool IsRegistered() { return (Detail::s_flags.load(std::memory_order_acquire) & Detail::REGISTERED) != 0; }
	inline bool IsVisible() { return (Detail::s_flags.load(std::memory_order_acquire) & Detail::VISIBLE) != 0; }

	/// Visible with nothing of the game showing through it.
	inline bool IsOpaque()
	{
		constexpr u32 both = Detail::VISIBLE | Detail::OPAQUE;
		return (Detail::s_flags.load(std::memory_order_acquire) & both) == both;
	}

	/// GS thread: the present under way shows the overlay.
	inline bool InFrame() { return Detail::s_in_frame; }

	/// Any thread.
	void SetVisible(bool visible, bool opaque);

	/// The frontend's own pause menu, opened in place of Big Picture's. It can be set before Register(), for
	/// a frontend that only starts its UI when the menu is asked for.
	void SetPauseMenuHandler(void (*handler)());

	/// False without a handler. Any thread.
	bool OpenPauseMenu();

	/// The screen no longer shows what it should: presents again if no game is running. A running game
	/// presents by itself. Any thread.
	void RequestPresent();

	/// GS thread, no game running: it was woken. What it was woken for may change the picture, so there is
	/// something to present afterwards.
	void NoteWork();

	/// GS thread, no game running: whether there is anything to present. Counts the presents asked for.
	bool TakeIdlePresent();

	/// GS thread, before GSDevice::BeginPresent. Draws the picture and leaves it ready for the present pass.
	void BeginFrame();

	/// GS thread: there will be no present pass for this frame.
	void CancelFrame();

	// The next three are for a present that is InFrame().

	/// GS thread, in the present pass, before anything else goes into ImGui's background list.
	void DrawToImGui();

	/// Vulkan's EndPresent, after the present pass and before the submit: gives the image back the layout
	/// the client left it in.
	void AfterPresentPass();

	/// GS thread, after EndPresent.
	void EndFrame();

	/// GS thread, before the device is destroyed.
	void DeviceClosing();

	/// GS thread. The device is lost: DeviceClosing must not wait for it.
	void DeviceLost();

	/// In a present that is InFrame(): whether `id` is the overlay's picture, which needs a premultiplied blend.
	bool IsOverlayTexture(u64 id);

	struct Counters
	{
		/// Frames presented with the overlay in them.
		u64 frames;
		/// Calls made to the client.
		u64 client_calls;
	};
	/// Any thread. Neither moves while the overlay is hidden.
	Counters GetCounters();
#else
	constexpr bool IsRegistered() { return false; }
	constexpr bool IsVisible() { return false; }
	constexpr bool IsOpaque() { return false; }
	constexpr bool InFrame() { return false; }
	constexpr bool OpenPauseMenu() { return false; }
	constexpr void RequestPresent() {}
	constexpr void NoteWork() {}
	constexpr bool TakeIdlePresent() { return false; }
	constexpr void BeginFrame() {}
	constexpr void CancelFrame() {}
	constexpr void DrawToImGui() {}
	constexpr void AfterPresentPass() {}
	constexpr void EndFrame() {}
	constexpr void DeviceClosing() {}
	constexpr void DeviceLost() {}
	constexpr bool IsOverlayTexture(u64) { return false; }
#endif
} // namespace GSHostOverlay
