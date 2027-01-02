// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "GS/Renderers/Vulkan/GSLsfg.h"

#include "Config.h"
#include "GS/GS.h"
#include "GS/PanelSync.h"
#include "PerformanceMetrics.h"
#include "VMManager.h"

#include "common/Console.h"
#include "common/FileSystem.h"
#include "common/Path.h"
#include "common/Timer.h"

#include "fmt/format.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <mutex>
#include <optional>

#ifdef ARMSX2_HAS_LSFG
#include "GS/Renderers/Vulkan/GSDeviceVK.h"
#include "GS/Renderers/Vulkan/GSTextureVK.h"
#include "GS/Renderers/Vulkan/VKSwapChain.h"

#include "imgui.h"

#include "GS/Renderers/Vulkan/FrameGen/FrameGen.h"
#include "GS/Renderers/Vulkan/FrameGen/LsfgNpu.h"
#include "GS/Renderers/Vulkan/FrameGen/LosslessDll.h"
#include "GS/Renderers/Vulkan/FrameGen/LsfgVkCompat.h"

#include "common/Timer.h"

#include <algorithm>
#include <array>
#include <bit>
#include <optional>
#include <utility>
#include <vector>
#endif

namespace GSLsfg
{
	namespace
	{
		// Guards s_dll_path, s_dll_checked and s_dll_ok: SetDllPath() runs on the UI and the GS
		// thread, and GetUnavailableReason() reads from both.
		std::mutex s_dll_mutex;
		std::string s_dll_path;

		// Written once from the GS thread at device creation, read from the UI thread whenever
		// the settings screen asks why the row is greyed out. Atomic rather than mutex'd because
		// the UI only needs a recent value, never a synchronised one.
		std::atomic<bool> s_caps_known{false};
		std::atomic<bool> s_gpu_supported{false};

		// Sticky for the device: a device that failed to initialise once will fail the same way
		// every frame, and retrying inside the present path would turn one bad init into a
		// per-frame stall. A new device (another driver, a restarted renderer) clears it in
		// NoteRendererCapability.
		std::atomic<bool> s_init_failed{false};

		// The structural PE check reads the file, and GetUnavailableReason() runs once per frame
		// from EndPresent while the feature is on — so without this the GS thread did an
		// fopen/fread/fseek/fread/fclose on the present path every single frame. Cleared by
		// SetDllPath() on a path change, and by InvalidateDllVerdict() when the file itself was
		// rewritten under an unchanged path.
		bool s_dll_checked = false;
		bool s_dll_ok = false;

		// What the overlay reports. Written from the GS thread in the present path, read from
		// whichever thread draws the OSD, so both are atomic rather than mutex'd — a recent
		// value is all a status line needs.
		//
		// s_no_shaders separates "your DLL has no usable shader family" from every other way
		// initialisation can fail. Both are InitFailed to the settings screen, but they are
		// different problems: one is fixed by updating Lossless Scaling, the other is not.
		std::atomic<float> s_display_fps{0.0f};
		/// Set when the swap chain cannot spare an image for generated frames. Distinct from
		/// "failed": everything initialised, there is simply nowhere to put a generated frame.
		std::atomic<bool> s_no_headroom{false};
		/// Generated pictures are left out for now (NoteGpuBehind).
		std::atomic<bool> s_resting{false};
		std::atomic<bool> s_no_shaders{false};
		std::atomic<bool> s_fp16_active{false};
		/// Frame generation's own GPU time per frame, ms, averaged over a second; 0 when unmeasured.
		std::atomic<float> s_gpu_ms{0.0f};
		// Shown after "no shaders" on the overlay; set with s_no_shaders.
		std::mutex s_failure_mutex;
		std::string s_failure_reason;

		// The GPU and driver build from the last NoteRendererCapability, GS thread only, and whether
		// NoteDeviceLost was called for it in this run or an earlier one. The settings screen reads
		// the flag too.
		std::string s_device_id;
		std::atomic<bool> s_lost_device{false};

		// Holds the device id of the last GPU lost while frame generation ran. One line: a phone has
		// one GPU, and a new driver build gets a new id and so a fresh try.
		std::string LostDeviceFilePath() { return Path::Combine(EmuFolders::Cache, "lsfg_lost_device.txt"); }
	} // namespace

	void NoteRendererCapability(bool gpu_supported, std::string device_id)
	{
		s_gpu_supported.store(gpu_supported, std::memory_order_relaxed);
		// A new device gets a fresh attempt: the last failure may have been the old driver's.
		s_init_failed.store(false, std::memory_order_relaxed);
		s_no_shaders.store(false, std::memory_order_relaxed);
		{
			std::unique_lock failure_lock(s_failure_mutex);
			s_failure_reason.clear();
		}
		// A verdict reached in this run holds for the same device even if it could not be written.
		const bool lost_in_this_run = s_lost_device.load(std::memory_order_relaxed) && device_id == s_device_id;
		const std::optional<std::string> lost_on =
			device_id.empty() ? std::nullopt : FileSystem::ReadFileToString(LostDeviceFilePath().c_str());
		s_lost_device.store(lost_in_this_run || (lost_on.has_value() && *lost_on == device_id), std::memory_order_relaxed);
		s_device_id = std::move(device_id);
		s_caps_known.store(true, std::memory_order_release);
	}

	void NoteDeviceLost()
	{
		s_lost_device.store(true, std::memory_order_relaxed);
		Console.Error("LSFG: the GPU was lost while frame generation ran; it stays off on \"%s\".", s_device_id.c_str());
		const std::string path = LostDeviceFilePath();
		if (!s_device_id.empty() && !FileSystem::WriteStringToFile(path.c_str(), s_device_id))
			Console.Error("LSFG: could not write %s; frame generation will be tried again next start.", path.c_str());
	}

	void ForgetDeviceLost()
	{
		s_lost_device.store(false, std::memory_order_relaxed);
		FileSystem::DeleteFilePath(LostDeviceFilePath().c_str());
	}

	bool SwapChainWanted()
	{
		if (!GSConfig.LsfgEnabled)
			return false;
		SetDllPath(GSConfig.LsfgDllPath);
		return IsAvailable();
	}

	bool LostDeviceOnThisGpu() { return s_lost_device.load(std::memory_order_relaxed); }

	void SetDllPath(std::string path)
	{
		std::unique_lock lock(s_dll_mutex);
		if (s_dll_path == path)
			return;
		s_dll_path = std::move(path);
		s_dll_checked = false;
		// A new DLL deserves a fresh attempt; the previous failure may have been this file.
		s_init_failed.store(false, std::memory_order_relaxed);
		s_no_shaders.store(false, std::memory_order_relaxed);
		std::unique_lock failure_lock(s_failure_mutex);
		s_failure_reason.clear();
	}

	void InvalidateDllVerdict()
	{
		std::unique_lock lock(s_dll_mutex);
		s_dll_checked = false;
	}

	// By value: a reference would outlive the lock.
	std::string GetDllPath()
	{
		std::unique_lock lock(s_dll_mutex);
		return s_dll_path;
	}

	bool LooksLikeLosslessDll(const std::string& path)
	{
		// Structural only: "MZ" at 0 and a PE signature where the DOS header points. The point
		// is to reject an obviously-wrong pick at import time — a .txt, a truncated download,
		// the wrong DLL — not to authenticate Lossless Scaling. A file that passes this and is
		// still not the real thing fails later with a missing-shader error, which is the
		// message the user needs anyway.
		auto fp = FileSystem::OpenManagedCFile(path.c_str(), "rb");
		if (!fp)
			return false;

		u8 dos[0x40] = {};
		if (std::fread(dos, sizeof(dos), 1, fp.get()) != 1 || dos[0] != 'M' || dos[1] != 'Z')
			return false;

		// e_lfanew at 0x3C is the offset of the PE header.
		const u32 pe_off = static_cast<u32>(dos[0x3C]) | (static_cast<u32>(dos[0x3D]) << 8) |
		                   (static_cast<u32>(dos[0x3E]) << 16) | (static_cast<u32>(dos[0x3F]) << 24);
		if (pe_off < sizeof(dos) || pe_off > (64u * 1024u * 1024u))
			return false;

		if (FileSystem::FSeek64(fp.get(), static_cast<s64>(pe_off), SEEK_SET) != 0)
			return false;
		u8 sig[4] = {};
		if (std::fread(sig, sizeof(sig), 1, fp.get()) != 1)
			return false;
		return sig[0] == 'P' && sig[1] == 'E' && sig[2] == 0 && sig[3] == 0;
	}

	Unavailable GetUnavailableReason()
	{
#ifndef ARMSX2_HAS_LSFG
		return Unavailable::NotCompiledIn;
#else
		// The passes are Vulkan compute, so a game on another renderer has none. With no game running it
		// is not known which renderer the next one gets.
		const RenderAPI running = GSGetCurrentRenderAPI();
		if (running != RenderAPI::None && running != RenderAPI::Vulkan)
			return Unavailable::NotVulkan;

		// Before any Vulkan device has come up there is nothing to ask, so the GPU gates are
		// skipped rather than guessed. Reporting GpuUnsupported from a cold start would tell a
		// perfectly capable device it is not supported, purely because no game had booted yet.
		if (s_caps_known.load(std::memory_order_acquire))
		{
			// Adreno 7xx or newer, a 6xx on Turnip, or a Mali on malisx2; GSDeviceVK decides.
			if (!s_gpu_supported.load(std::memory_order_relaxed))
				return Unavailable::GpuUnsupported;
			if (LostDeviceOnThisGpu())
				return Unavailable::DeviceLost;
		}

		{
			std::unique_lock lock(s_dll_mutex);
			if (s_dll_path.empty())
				return Unavailable::NoDll;
			if (!s_dll_checked)
			{
				s_dll_ok = LooksLikeLosslessDll(s_dll_path);
				s_dll_checked = true;
			}
			if (!s_dll_ok)
				return Unavailable::DllUnreadable;
		}
		if (s_init_failed.load(std::memory_order_relaxed))
			return Unavailable::InitFailed;
		return Unavailable::Available;
#endif
	}

	bool IsAvailable() { return GetUnavailableReason() == Unavailable::Available; }

	std::string GetStatusText()
	{
		// Nothing at all when the user has not asked for frame generation — an overlay line for a
		// feature nobody switched on is just clutter. Every OTHER state says something, including
		// the ones where nothing is wrong yet, because "on but silent" is indistinguishable from
		// "on and broken" and that is precisely the failure this exists to prevent.
		if (!GSConfig.LsfgEnabled)
			return {};

		switch (GetUnavailableReason())
		{
			case Unavailable::Available:
				break;
			case Unavailable::InitFailed:
				// Split out because the two have different fixes: "no shaders" means update
				// Lossless Scaling, "failed" means this device or driver refused.
				if (s_no_shaders.load(std::memory_order_relaxed))
				{
					std::unique_lock lock(s_failure_mutex);
					return s_failure_reason.empty() ? "LSFG: no shaders" : fmt::format("LSFG: no shaders ({})", s_failure_reason);
				}
				return "LSFG: failed";
			case Unavailable::DeviceLost:
				return "LSFG: off, it made the GPU fail";
			default:
				return "LSFG: unavailable";
		}

		if (s_no_headroom.load(std::memory_order_relaxed))
			return "LSFG: no display headroom";

		// Available but no window has closed yet: bring-up, or the first second of a session.
		const float fps = s_display_fps.load(std::memory_order_relaxed);
		if (fps <= 0.0f)
			return "LSFG: starting";
		// e.g. "LSFG: 60.00 fp16 · 1.23 ms"; fp16 and the GPU time appear only when known.
		std::string text = fmt::format("LSFG: {:.2f}", fps);
		if (s_fp16_active.load(std::memory_order_relaxed))
			text += " fp16";
#ifdef ARMSX2_HAS_HEXAGON
		if (const auto npu = LsfgNpu::Overlay(); !npu.empty())
			text += npu;
		else
#endif
		if (const float gpu_ms = s_gpu_ms.load(std::memory_order_relaxed); gpu_ms > 0.0f)
			text += fmt::format(" \u00b7 {:.2f} ms", gpu_ms);
		if (s_resting.load(std::memory_order_relaxed))
			text += " (GPU busy)";
		return text;
	}

	bool StatusIsProblem()
	{
		return GSConfig.LsfgEnabled &&
			   (GetUnavailableReason() != Unavailable::Available || s_no_headroom.load(std::memory_order_relaxed));
	}

	bool SwapChainNeedsRebuild(
		bool generate, VkPresentModeKHR present_mode, u32 extra_acquirable_images, bool sized_for_frame_generation)
	{
		if (!generate)
			return sized_for_frame_generation;
		// FIFO_RELAXED is what SelectPresentMode picks for the FIFO that frame generation forces,
		// where the surface has it. It queues like FIFO, so generated frames are displayed, and a
		// rebuild would only pick it again.
		const bool queues = (present_mode == VK_PRESENT_MODE_FIFO_KHR || present_mode == VK_PRESENT_MODE_FIFO_RELAXED_KHR);
		return !queues || (extra_acquirable_images == 0 && !sized_for_frame_generation);
	}
} // namespace GSLsfg

#ifndef ARMSX2_HAS_LSFG

// A build without the passes of FrameGen/. The state queries above still work (and always answer
// NotCompiledIn), so only the parts that would need the passes are stubbed.
namespace GSLsfg
{
	bool Initialize(VKSwapChain*, u32) { return false; }
	void Shutdown() {}
	bool IsActive() { return false; }
	bool IsGenerating() { return false; }
	void NoteGpuBehind() {}
	void NoteWait() {}
	void NotePlainPresent(bool) {}
	bool PresentWithGeneration(VkQueue, VKSwapChain*, VkSemaphore) { return false; }
	bool IsPresentHeld() { return false; }
	bool IsHeldPresentDone(u64) { return true; }
	void PresentHeld() {}
	const VkSemaphore* GetHeldSemaphorePtr() { return nullptr; }
	VkPresentTimeGOOGLE ReplaceHeldPresent() { return {}; }
	void CaptureGameFrame(VkCommandBuffer, const GameFrame*) {}
	bool DllHasLsfg4(const std::string&) { return false; }
	u32 InspectDll(const std::string&) { return 0; }
} // namespace GSLsfg

#else

namespace GSLsfg
{
#ifdef ARMSX2_LSFG_TEST_CLOCK
	extern u64 test_time_ns;
#endif
	namespace
	{
		// --- state ----------------------------------------------------------------------------
		// Frame generation runs as ordinary compute on the emulator's OWN device (ported from Eden, PR
		// #4263), so semaphores order its commands against the GS's, and no frame has to idle the device.
		std::optional<Vulkan::Device> s_device;
		std::optional<Vulkan::MemoryAllocator> s_allocator;
		std::optional<Vulkan::FrameGen> s_frame_gen;

		bool s_active = false;
		bool s_restart = false; ///< the next Initialize starts afresh, whatever has changed
		u32 s_multiplier = 1;
		u8 s_flow_scale_percent = 100;
		bool s_fp16_requested = false;
		VkExtent2D s_extent = {};
		/// The size of the capture and generation images: the swap chain's, or a square of its longer
		/// side when the present turns a quarter, so the game's landscape frame fits a portrait image.
		VkExtent2D s_image_extent = {};
		VkFormat s_format = VK_FORMAT_UNDEFINED;
		VkDevice s_vk_device = VK_NULL_HANDLE;

		/// Interpolated frames are generated into images WE own, then copied into the acquired
		/// swap chain image.
		///
		/// ★ The obvious shortcut — dispatch straight into the swap chain image through a storage
		/// view — is what crashed Turnip inside vkQueueSubmit, while the stock Qualcomm driver
		/// tolerated it. A WSI image is not an ordinary image: on Adreno it is typically
		/// UBWC-compressed, and a driver can advertise STORAGE_IMAGE on the format while its
		/// swap chain images cannot actually serve as storage targets. Recording succeeded and
		/// the fault only appeared when the driver walked the command stream at submit.
		///
		/// Eden doesn't do that either: it generates into its own frame pool and blits. This does the
		/// same, which costs one image copy per generated frame and asks nothing unusual of the WSI.
		struct GenImage
		{
			Vulkan::vk::Image image;
			VkImageView view = VK_NULL_HANDLE;
		};
		std::vector<GenImage> s_gen_images;

		/// The game's own frame (CaptureGameFrame) is copied into s_capture. It is screen-sized so it
		/// is never replaced when the game's resolution changes; the copy uses its top-left
		/// s_capture_extent, which follows the biggest frame seen so a game switching resolution
		/// doesn't rebuild the passes each time. A smaller frame is stretched to it and the present
		/// stretches it back. s_captured says this frame's copy is recorded, with s_draw_rect and
		/// s_draw_linear giving how the present drew the frame, for PresentWithGeneration to repeat.
		GenImage s_capture;
		VkExtent2D s_capture_extent = {};
		VkExtent2D s_peak_game = {};
		bool s_captured = false;
		/// The size the game drew the captured frame at, for the automatic motion detail.
		VkExtent2D s_capture_guest = {};
		/// The capture is the game's frame under a turned present: generated frames are drawn turned.
		bool s_capture_turned = false;
		bool s_full_screen_capture = false;
		float s_draw_rect[4] = {};
		bool s_draw_linear = false;
		/// The captured frame is the one the RetroArch shader chain ran on (GameFrame::shade): each
		/// generated frame goes through the chain at s_shade_extent, and s_shade_src of the result is
		/// what lands on s_draw_rect.
		bool s_shade = false;
		VkExtent2D s_shade_extent = {};
		VkExtent2D s_shade_in_extent = {};
		float s_shade_src[4] = {};

		/// Per-frame resources, ring-buffered.
		///
		/// ★ A SINGLE command buffer here is undefined behaviour, and it is what crashed the
		/// driver at vkQueueSubmit on the first frame that actually generated. Resetting a
		/// command buffer while it is still executing, and resubmitting one that is still
		/// pending, are both illegal — as is signalling a binary semaphore that the previous
		/// present has not consumed yet.
		///
		/// So there is one slot per swap chain image, each with its own fence, and a slot is not
		/// touched until its fence says the GPU is finished with it.
		struct FrameSlot
		{
			VkCommandBuffer cmd = VK_NULL_HANDLE;
			VkFence fence = VK_NULL_HANDLE;
			/// ★ A FENCE, not a semaphore, for the extra acquires.
			///
			/// Waiting on an acquire semaphore inside our submit is the one thing that
			/// distinguishes a generating frame (waits=2) from a working one (waits=1), and it is
			/// where Turnip segfaults — after the storage-view theory was disproved by generating
			/// into our own images and copying, which changed nothing. Acquiring with a fence and
			/// blocking on it before the submit removes that wait, at the cost of a short CPU
			/// stall per generated frame. Each is made when it is first needed.
			std::array<VkFence, VideoCore::FrameGen::MAX_GENERATIONS> acquire_fences = {};
			std::array<VkSemaphore, VideoCore::FrameGen::MAX_GENERATIONS + 1> done_sems = {};
			bool submitted = false; ///< the last submit took the fence, so it can be waited for
			bool timed = false; ///< its timestamps were written by the last submit, to be read
			/// This frame's ImGui overlay, copied for drawing onto its generated frames: the GS
			/// reclaims its own copy when ITS frame is done, which can be before this slot is.
			Vulkan::vk::Buffer overlay_vertices;
			Vulkan::vk::Buffer overlay_indices;
			VkDeviceSize overlay_vertex_bytes = 0;
			VkDeviceSize overlay_index_bytes = 0;
			/// Descriptor sets for the overlay's textures and for DrawTurned, when the device does not push
			/// them. Reset once the GPU is done with the slot's last frame.
			VkDescriptorPool overlay_pool = VK_NULL_HANDLE;
			/// A generated frame on a turned present: the part shown, copied here to be drawn turned
			/// (DrawTurned), and the quad it is drawn with.
			Vulkan::vk::Image turn_src;
			VkExtent2D turn_extent = {};
			VkImageView turn_view = VK_NULL_HANDLE;
			VkImage turn_view_image = VK_NULL_HANDLE;
			Vulkan::vk::Buffer turn_vertices;
			VkDeviceSize turn_vertex_bytes = 0;
			/// The shader chain's input and output for this slot's generated frames, each exactly
			/// its size: librashader samples the whole image, so the generated frame (in the top-left
			/// of a screen-sized image) is copied out first. Remade when a size changes, which is
			/// safe for the same reason the generation images are per slot.
			Vulkan::vk::Image shade_in;
			Vulkan::vk::Image shade_out;
			VkExtent2D shade_in_extent = {};
			VkExtent2D shade_out_extent = {};
		};
		std::vector<FrameSlot> s_slots;
		VkCommandPool s_cmd_pool = VK_NULL_HANDLE;
		/// The GS's non-clearing render pass for swap chain images, which its ImGui pipeline and the
		/// images' framebuffers were made with. Used to draw the overlay onto generated frames. The GS owns it.
		VkRenderPass s_overlay_pass = VK_NULL_HANDLE;
		/// One ImGui draw of this frame's overlay, prepared once (PrepareOverlay) and recorded onto
		/// each generated frame (DrawOverlay).
		struct OverlayDraw
		{
			VkRect2D scissor;
			VkImageView view; ///< pushed, when the device pushes descriptors
			VkImageLayout layout;
			VkDescriptorSet set; ///< bound, when it doesn't
			u32 index_count;
			u32 first_index;
			s32 vertex_offset;
		};
		std::vector<OverlayDraw> s_overlay_draws;
		/// Descriptor sets per slot for the overlay's textures, one per texture change between draws.
		/// The OSD is one font texture; running out only makes that frame use the finished screen.
		constexpr u32 kOverlaySets = 256;
		/// What frame generation last ran on, for the log: the game's image, or the finished screen.
		VkExtent2D s_last_run_extent = {};
		bool s_last_run_game = false;
		/// LSFG's own GPU time: a timestamp at each end of a frame's command buffer, read back once
		/// the slot's fence has signalled so it never waits on the GPU. Averaged over the display-rate
		/// window.
		VkQueryPool s_query_pool = VK_NULL_HANDLE;
		double s_ns_per_tick = 0.0;
		u64 s_tick_mask = 0;
		double s_gpu_ns_sum = 0.0;
		u32 s_gpu_samples = 0;
		u32 s_gpu_log_windows = 0;

		u64 s_frame_index = 0;

		/// The presents of the last submission, in the order they are made. The last one is the real picture's. Those from
		/// `next` on are held until `fence` says the GPU has finished them all.
		struct Presents
		{
			VkQueue queue = VK_NULL_HANDLE;
			VKSwapChain* swap_chain = nullptr;
			VkFence fence = VK_NULL_HANDLE;
			std::array<VkSemaphore, VideoCore::FrameGen::MAX_GENERATIONS + 1> semaphores = {};
			std::array<u32, VideoCore::FrameGen::MAX_GENERATIONS + 1> images = {};
			std::array<u64, VideoCore::FrameGen::MAX_GENERATIONS + 1> times = {};
			bool timed = false;
			u32 count = 0;
			u32 next = 0;
		};
		Presents s_presents;

		// When the GPU is behind (NoteGpuBehind). The interpolator needs three pictures in a row before it makes the
		// next one, so a single generated picture cannot be left out: generation stops for a number of pictures.
		constexpr u32 BEHIND_WINDOW = 0xFF; ///< the last eight pictures
		constexpr int BEHIND_LIMIT = 3; ///< this many make it rest; one hitch makes two, as the picture after it comes early
		constexpr u32 SHORTEST_REST = 30, LONGEST_REST = 960;
		constexpr u32 KEPT_UP = 240; ///< after this many pictures, the next rest is a short one again
		bool s_gpu_behind = false; ///< for the picture that is presented next
		bool s_waited = false;
		struct GameCadence
		{
			u64 last_field = 0;
			u64 last_unblocked_interval = 0;
			u64 plain_fields = 0;
			u32 plain_pictures = 0;
			u64 fields_per_picture = 0;
			u32 probe_left = 0;
		};
		GameCadence s_cadence;
		u32 s_behind = 0; ///< one bit for each picture, the last one lowest
		u32 s_pictures = 0; ///< since it last rested
		u32 s_rest = 0; ///< how long it last rested
		u32 s_rest_left = 0;
		u32 s_applied_target_rate = 0;

		// Pacing. Under FIFO the generated frames and the real one go out on consecutive refreshes,
		// so where the panel refreshes more than twice per game frame (a 30 fps game on a 120 Hz
		// panel) they showed for one refresh and three. Each present now carries a desired display
		// time on an even grid: the real frames one game frame apart, the generated ones evenly
		// between. SurfaceFlinger holds a buffer until its time.
		//
		// The grid sits `lead` after the frame is handed over. It has to cover LSFG's GPU work and
		// the compositor's own delay, or every time is already gone when the buffer is looked at
		// and the frames go out back to back as before. Both differ by device and by game, so lead
		// is learned from the display's report of past frames, judged over a window of them so a
		// single hitch moves nothing: many frames shown more than a refresh late raise it by a
		// refresh; otherwise it comes down by the time most frames sat finished before the
		// compositor took them (presentMargin), keeping half a refresh in hand.
		u64 s_pace_last_ns = 0;        // when the previous real frame was handed over
		double s_pace_period_ns = 0.0; // smoothed time between real frames; 0 = not paced
		u64 s_pace_real_ns = 0;        // desired display time given to the previous real frame
		u32 s_pace_id = 0;             // presentID of the last timed present
		u64 s_pace_refresh_ns = 0;     // the panel's refresh period, 0 to read it at the next frame
		u32 s_pace_display_changes = 0; // PanelSync::display_changes when it was read
		u64 s_pace_lead_ns = 0;
		u64 s_check_refresh_ns = 0;
		static constexpr u32 kPaceWindow = 120;
		u64 s_pace_margin[kPaceWindow];    // presentMargin of the window's frames
		u32 s_pace_window_n = 0, s_pace_window_late = 0;
		u32 s_pace_late = 0, s_pace_seen = 0; // for the log line
		u64 s_pace_log_ns = 0, s_pace_log_margin = 0;

		u64 MonotonicNs()
		{
#ifdef ARMSX2_LSFG_TEST_CLOCK
			if (test_time_ns)
				return test_time_ns;
#endif
			// The clock desiredPresentTime is in.
			timespec ts;
			clock_gettime(CLOCK_MONOTONIC, &ts);
			return static_cast<u64>(ts.tv_sec) * 1000000000ull + static_cast<u64>(ts.tv_nsec);
		}

		void ResetPacing()
		{
			s_pace_last_ns = 0;
			s_pace_period_ns = 0.0;
			s_pace_real_ns = 0;
			s_pace_refresh_ns = 0;
			s_check_refresh_ns = 0;
			s_pace_lead_ns = 0;
			s_pace_window_n = s_pace_window_late = 0;
			s_pace_late = s_pace_seen = 0;
			s_pace_log_ns = s_pace_log_margin = 0;
		}

		/// Reads back when earlier timed presents reached the screen and moves lead to match.
		void LearnLead(VkSwapchainKHR swap_chain, u64 now, u64 max_lead)
		{
			s_pace_lead_ns = std::min(s_pace_lead_ns, max_lead);
			VkPastPresentationTimingGOOGLE past[16];
			u32 count = static_cast<u32>(std::size(past));
			const VkResult res = vkGetPastPresentationTimingGOOGLE(s_vk_device, swap_chain, &count, past);
			if (res != VK_SUCCESS && res != VK_INCOMPLETE)
				return;
			for (u32 i = 0; i < count; i++)
			{
				const VkPastPresentationTimingGOOGLE& t = past[i];
				if (t.desiredPresentTime == 0 || t.actualPresentTime == 0)
					continue;
				s_pace_seen++;
				// Shown on the first refresh at or after its time is on time.
				const s64 late = static_cast<s64>(t.actualPresentTime - t.desiredPresentTime);
				if (late > static_cast<s64>(s_pace_refresh_ns + 1'000'000))
				{
					s_pace_late++;
					s_pace_window_late++;
				}
				s_pace_margin[s_pace_window_n++] = t.presentMargin;
				if (s_pace_window_n < kPaceWindow)
					continue;

				// One window: a tenth of the frames, the ones with least to spare, set the margin.
				std::sort(s_pace_margin, s_pace_margin + kPaceWindow);
				const u64 margin = s_pace_margin[kPaceWindow / 10];
				s_pace_log_margin = margin;
				if (s_pace_window_late > kPaceWindow / 50)
					s_pace_lead_ns += s_pace_refresh_ns;
				else if (margin > s_pace_refresh_ns / 2)
					s_pace_lead_ns -= std::min<u64>(margin - s_pace_refresh_ns / 2, std::min<u64>(s_pace_lead_ns, 4'000'000));
				else if (margin == 0)
					s_pace_lead_ns -= std::min<u64>(s_pace_lead_ns, 500'000); // no margin reported: walk down until late
				s_pace_lead_ns = std::clamp(s_pace_lead_ns, s_pace_refresh_ns, max_lead);
				s_pace_window_n = s_pace_window_late = 0;
			}
			if (now - s_pace_log_ns >= 10'000'000'000ull)
			{
				if (s_pace_log_ns != 0)
					Console.WriteLn("LSFG pacing: lead %.1f ms, margin %.1f ms, refresh %.2f ms, %u of %u frames late.",
						s_pace_lead_ns / 1e6, s_pace_log_margin / 1e6, s_pace_refresh_ns / 1e6, s_pace_late, s_pace_seen);
				s_pace_log_ns = now;
				s_pace_late = s_pace_seen = 0;
			}
		}

		// Allow 3% jitter around the measured refresh period.
		bool GameFillsDisplay()
		{
			return s_pace_period_ns > 0.0 && s_pace_period_ns <= 1.03 * s_pace_refresh_ns;
		}

		/// Desired display times for this frame's `count` presents, the last being the real frame.
		/// False when the frame should go out as soon as it can.
		bool PaceFrame(const VKSwapChain& chain, u32 count, u64* times)
		{
			const u64 now = MonotonicNs();
			const VkSwapchainKHR swap_chain = chain.GetSwapChain();
			// The screen went to another rate: its period is read again, and pacing starts anew with it.
			const u32 display_changes = PanelSync::display_changes.load(std::memory_order_relaxed);
			if (std::exchange(s_pace_display_changes, display_changes) != display_changes)
				ResetPacing();
			// Some Android mode changes arrive before the swapchain reports the
			// new period. Recheck once a second in case that callback was early.
			if (now >= s_check_refresh_ns)
			{
				VkRefreshCycleDurationGOOGLE refresh = {};
				if (vkGetRefreshCycleDurationGOOGLE(s_vk_device, swap_chain, &refresh) == VK_SUCCESS &&
					refresh.refreshDuration != 0 && (s_pace_refresh_ns == 0 ||
						refresh.refreshDuration > s_pace_refresh_ns + 500'000 || refresh.refreshDuration + 500'000 < s_pace_refresh_ns))
				{
					ResetPacing();
					s_pace_refresh_ns = refresh.refreshDuration;
					s_pace_lead_ns = 3 * s_pace_refresh_ns;
				}
				s_check_refresh_ns = now + 1'000'000'000;
			}
			if (!s_pace_refresh_ns)
				return false;

			const u64 interval = s_pace_last_ns ? now - s_pace_last_ns : 0;
			s_pace_last_ns = now;
			if (interval < 4'000'000 || interval > 100'000'000)
			{
				s_pace_period_ns = 0.0;
				s_pace_real_ns = 0;
				return false;
			}
			s_pace_period_ns = s_pace_period_ns > 0.0 ?
				s_pace_period_ns + (static_cast<double>(interval) - s_pace_period_ns) / 8.0 :
				static_cast<double>(interval);

			const double step = s_pace_period_ns / count;
			// The last generated image is two slots before the next submission.
			// Allow one refresh for scanout and one slot per unused image. A
			// longer lead can hold up the next group in the FIFO.
			const u32 unused = chain.GetExtraAcquirableImages() + 1 - count;
			const double refresh = static_cast<double>(s_pace_refresh_ns);
			// At the panel rate single pictures still need regular timestamps.
			// Leave one refresh for rendering and one for scanout.
			const double room = count == 1 && GameFillsDisplay() ? 2 * refresh : (unused + 2) * step + refresh;
			const u64 max_lead = std::max(s_pace_refresh_ns, static_cast<u64>(std::min(room, 100'000'000.0)));
			LearnLead(swap_chain, now, max_lead);

			const double aim = static_cast<double>(now + s_pace_lead_ns);
			double first = static_cast<double>(s_pace_real_ns) + step;
			if (first < static_cast<double>(now))
				first = aim;
			else
				first += (aim - first) / 16.0;
			// A short interval or a change in count can put the new aim before
			// the real picture already queued. Close the gap over several slots.
			first = std::max(static_cast<double>(s_pace_real_ns) + step / 2, std::min(first, static_cast<double>(now + max_lead)));
			for (u32 i = 0; i < count; i++)
				times[i] = static_cast<u64>(first + step * i);
			s_pace_real_ns = times[count - 1];
			return true;
		}

		// The one-second display-rate window. Reset with everything else in Shutdown so a stale
		// number cannot outlive the session it came from.
		u64 s_fps_window_start = 0;
		u32 s_fps_real = 0;
		u32 s_fps_generated = 0;

		/// Book frames as they reach the presentation engine and republish the rate once a
		/// second. Called on the declined paths too, with nothing generated: a real frame still
		/// went out, and a counter that stops updating whenever generation is skipped would sit
		/// on its last value through an entire pause menu.
		void NoteFramesDisplayed(u32 real, u32 generated)
		{
			s_fps_real += real;
			s_fps_generated += generated;

			const u64 now = Common::Timer::GetCurrentValue();
			if (s_fps_window_start == 0)
			{
				s_fps_window_start = now;
				return;
			}
			const double secs = Common::Timer::ConvertValueToSeconds(now - s_fps_window_start);
			if (secs < 1.0)
				return;

			s_display_fps.store(static_cast<float>((s_fps_real + s_fps_generated) / secs), std::memory_order_relaxed);
			const float gpu_ms = s_gpu_samples ? static_cast<float>(s_gpu_ns_sum / s_gpu_samples / 1e6) : 0.0f;
			s_gpu_ms.store(gpu_ms, std::memory_order_relaxed);
			s_gpu_ns_sum = 0.0;
			s_gpu_samples = 0;
			// In the log every ten seconds, so a session can be measured without the overlay.
			if (gpu_ms > 0.0f && ++s_gpu_log_windows >= 10)
			{
				s_gpu_log_windows = 0;
				Console.WriteLn("LSFG GPU: %.2f ms per frame (%ux%u %s%s).", gpu_ms, s_last_run_extent.width,
					s_last_run_extent.height, s_last_run_game ? "game image" : "screen",
					s_fp16_active.load(std::memory_order_relaxed) ? ", fp16" : "");
			}
			s_fps_window_start = now;
			s_fps_real = 0;
			s_fps_generated = 0;
		}

		/// A plain layout transition on a whole colour image.
		///
		/// The ported passes handle their own barriers, but they speak Eden's convention where a
		/// presentable image lives in GENERAL. PCSX2's swap chain images are in PRESENT_SRC_KHR
		/// when we get them and must be back in it to be presented, so these bracket the calls.
		void TransitionImage(VkCommandBuffer cmd, VkImage image, VkImageLayout from, VkImageLayout to,
			VkAccessFlags src_access, VkAccessFlags dst_access)
		{
			VkImageMemoryBarrier barrier = {};
			barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
			barrier.srcAccessMask = src_access;
			barrier.dstAccessMask = dst_access;
			barrier.oldLayout = from;
			barrier.newLayout = to;
			barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			barrier.image = image;
			barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
			vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
				0, 0, nullptr, 0, nullptr, 1, &barrier);
		}

		/// Room for this frame's overlay in one of a slot's buffers, grown in steps so a busier
		/// overlay doesn't allocate every frame. Only called once the slot's fence has signalled, so
		/// a buffer it replaces is no longer read.
		bool ReserveOverlayBuffer(Vulkan::vk::Buffer& buffer, VkDeviceSize& capacity, VkDeviceSize needed,
			VkBufferUsageFlags usage)
		{
			if (buffer && capacity >= needed)
				return true;
			VkDeviceSize size = 64 * 1024;
			while (size < needed)
				size *= 2;
			VkBufferCreateInfo ci = {};
			ci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
			ci.size = size;
			ci.usage = usage;
			ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
			buffer = s_allocator->CreateBuffer(ci, Vulkan::MemoryUsage::Upload);
			capacity = (buffer && buffer.Mapped().data()) ? size : 0;
			return capacity != 0;
		}

		/// Prepares this frame's ImGui overlay to be drawn on each generated frame, since the game image
		/// they are made from has none. The draw data stays valid until the next ImGuiManager::NewFrame,
		/// which comes after this present, but it is copied into the slot's own buffers because the GS
		/// reclaims its stream buffers when ITS frame is done, which can be before this slot is.
		/// False when there is something to draw and it can't be; frame generation then works on the
		/// finished screen, where the GS drew the overlay itself.
		bool PrepareOverlay(FrameSlot& slot)
		{
			s_overlay_draws.clear();
			if (!ImGui::GetCurrentContext())
				return true;
			const ImDrawData* const data = ImGui::GetDrawData();
			if (!data || !data->Valid || data->CmdLists.Size == 0 || data->TotalIdxCount <= 0)
				return true;
			if (s_overlay_pass == VK_NULL_HANDLE)
				return false;

			static_assert(sizeof(ImDrawIdx) == sizeof(u16));
			if (!ReserveOverlayBuffer(slot.overlay_vertices, slot.overlay_vertex_bytes,
					sizeof(ImDrawVert) * static_cast<VkDeviceSize>(data->TotalVtxCount), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT) ||
				!ReserveOverlayBuffer(slot.overlay_indices, slot.overlay_index_bytes,
					sizeof(ImDrawIdx) * static_cast<VkDeviceSize>(data->TotalIdxCount), VK_BUFFER_USAGE_INDEX_BUFFER_BIT))
			{
				return false;
			}

			GSDeviceVK* const dev = GSDeviceVK::GetInstance();
			const bool push = dev->UsesPushDescriptors();

			float probe_x, probe_y;
			const bool rotated = dev->OverlayPixelToSwapChain(0.0f, 0.0f, probe_x, probe_y);
			u8* const vertices = slot.overlay_vertices.Mapped().data();
			u8* const indices = slot.overlay_indices.Mapped().data();
			u32 vertex_base = 0;
			u32 index_base = 0;
			// Like RenderImGui, a draw without a texture keeps the one before it.
			VkImageView view = VK_NULL_HANDLE;
			VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
			VkDescriptorSet set = VK_NULL_HANDLE;
			for (int n = 0; n < data->CmdLists.Size; n++)
			{
				const ImDrawList* const list = data->CmdLists[n];
				ImDrawVert* const out = reinterpret_cast<ImDrawVert*>(vertices + vertex_base * sizeof(ImDrawVert));
				std::memcpy(out, list->VtxBuffer.Data, sizeof(ImDrawVert) * static_cast<size_t>(list->VtxBuffer.Size));
				// Turned as RenderImGui turns it on a rotated present, so the copy lands where the
				// overlay of the real frame did.
				if (rotated)
				{
					for (int i = 0; i < list->VtxBuffer.Size; i++)
						dev->OverlayPixelToSwapChain(list->VtxBuffer[i].pos.x, list->VtxBuffer[i].pos.y, out[i].pos.x, out[i].pos.y);
				}
				std::memcpy(indices + index_base * sizeof(ImDrawIdx), list->IdxBuffer.Data,
					sizeof(ImDrawIdx) * static_cast<size_t>(list->IdxBuffer.Size));

				for (int cmd_i = 0; cmd_i < list->CmdBuffer.Size; cmd_i++)
				{
					const ImDrawCmd* const pcmd = &list->CmdBuffer[cmd_i];
					if (pcmd->UserCallback)
						continue;

					GSVector4 clip = GSVector4::load<false>(&pcmd->ClipRect);
					if ((clip.zwzw() <= clip.xyxy()).mask() != 0)
						continue;
					if (rotated)
					{
						// The four corners turned, and their bounds: a quarter turn keeps the rect axis-aligned.
						float cx[4], cy[4];
						dev->OverlayPixelToSwapChain(clip.x, clip.y, cx[0], cy[0]);
						dev->OverlayPixelToSwapChain(clip.z, clip.y, cx[1], cy[1]);
						dev->OverlayPixelToSwapChain(clip.x, clip.w, cx[2], cy[2]);
						dev->OverlayPixelToSwapChain(clip.z, clip.w, cx[3], cy[3]);
						clip = GSVector4(std::min({cx[0], cx[1], cx[2], cx[3]}), std::min({cy[0], cy[1], cy[2], cy[3]}),
							std::max({cx[0], cx[1], cx[2], cx[3]}), std::max({cy[0], cy[1], cy[2], cy[3]}));
					}

					if (const GSTextureVK* const tex = reinterpret_cast<const GSTextureVK*>(pcmd->GetTexID()))
					{
						if (tex->GetView() != view)
						{
							view = tex->GetView();
							layout = tex->GetVkLayout();
							if (!push)
							{
								const VkDescriptorSetLayout ds_layout = dev->GetUtilityDescriptorSetLayout();
								const VkDescriptorSetAllocateInfo ai = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
									nullptr, slot.overlay_pool, 1, &ds_layout};
								if (vkAllocateDescriptorSets(s_vk_device, &ai, &set) != VK_SUCCESS)
								{
									s_overlay_draws.clear();
									return false;
								}
								const VkDescriptorImageInfo info = {dev->GetLinearSampler(), view, layout};
								const VkWriteDescriptorSet write = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, 0, 0,
									1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &info, nullptr, nullptr};
								vkUpdateDescriptorSets(s_vk_device, 1, &write, 0, nullptr);
							}
						}
					}
					if (view == VK_NULL_HANDLE)
						continue;

					const GSVector4i scissor = GSVector4i(clip).max_i32(GSVector4i::zero());
					OverlayDraw& draw = s_overlay_draws.emplace_back();
					draw.scissor = {{scissor.left, scissor.top},
						{static_cast<u32>(scissor.width()), static_cast<u32>(scissor.height())}};
					draw.view = view;
					draw.layout = layout;
					draw.set = set;
					draw.index_count = pcmd->ElemCount;
					draw.first_index = index_base + pcmd->IdxOffset;
					draw.vertex_offset = static_cast<s32>(vertex_base + pcmd->VtxOffset);
				}

				vertex_base += static_cast<u32>(list->VtxBuffer.Size);
				index_base += static_cast<u32>(list->IdxBuffer.Size);
			}
			slot.overlay_vertices.Flush();
			slot.overlay_indices.Flush();
			return true;
		}

		/// Draws the prepared overlay into `framebuffer`'s swap chain image, which must be in
		/// COLOR_ATTACHMENT_OPTIMAL and is left there. Uses the state RenderImGui draws in: a
		/// full-screen viewport, a scissor per draw, the linear sampler.
		void DrawOverlay(VkCommandBuffer cmd, VkFramebuffer framebuffer, const FrameSlot& slot)
		{
			GSDeviceVK* const dev = GSDeviceVK::GetInstance();
			const VkRenderPassBeginInfo rp = {VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, nullptr, s_overlay_pass,
				framebuffer, {{0, 0}, s_extent}, 0, nullptr};
			vkCmdBeginRenderPass(cmd, &rp, VK_SUBPASS_CONTENTS_INLINE);

			const VkViewport viewport = {0.0f, 0.0f, static_cast<float>(s_extent.width),
				static_cast<float>(s_extent.height), 0.0f, 1.0f};
			vkCmdSetViewport(cmd, 0, 1, &viewport);
			// Dynamic in the ImGui pipeline, so they have to be set, though its blend never reads them.
			const float blend_constants[4] = {};
			vkCmdSetBlendConstants(cmd, blend_constants);
			vkCmdSetLineWidth(cmd, 1.0f);

			const VkPipelineLayout layout = dev->GetUtilityPipelineLayout();
			vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, dev->GetImGuiPipeline());
			const float uniforms[4] = {2.0f / static_cast<float>(s_extent.width),
				2.0f / static_cast<float>(s_extent.height), -1.0f, -1.0f};
			vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
				sizeof(uniforms), uniforms);
			const VkBuffer vertex_buffer = *slot.overlay_vertices;
			const VkDeviceSize vertex_offset = 0;
			vkCmdBindVertexBuffers(cmd, 0, 1, &vertex_buffer, &vertex_offset);
			vkCmdBindIndexBuffer(cmd, *slot.overlay_indices, 0, VK_INDEX_TYPE_UINT16);

			const bool push = dev->UsesPushDescriptors();
			VkImageView bound = VK_NULL_HANDLE;
			for (const OverlayDraw& draw : s_overlay_draws)
			{
				vkCmdSetScissor(cmd, 0, 1, &draw.scissor);
				if (draw.view != bound)
				{
					if (push)
					{
						const VkDescriptorImageInfo info = {dev->GetLinearSampler(), draw.view, draw.layout};
						const VkWriteDescriptorSet write = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE,
							0, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &info, nullptr, nullptr};
						vkCmdPushDescriptorSetKHR(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &write);
					}
					else
					{
						vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &draw.set, 0, nullptr);
					}
					bound = draw.view;
				}
				vkCmdDrawIndexed(cmd, draw.index_count, 1, draw.first_index, draw.vertex_offset, 0);
			}

			vkCmdEndRenderPass(cmd);
		}

		bool EnsureShadeImage(Vulkan::vk::Image& image, VkExtent2D& have, VkExtent2D want, VkImageUsageFlags usage);

		/// Draws [rect] of [src] (in TRANSFER_SRC_OPTIMAL) onto [dst], the acquired swap chain image (in
		/// TRANSFER_DST_OPTIMAL, and left there), turned and placed as the present turned and placed the
		/// real frame. A blit cannot turn a picture a quarter, so this goes through the present's own copy
		/// pipeline, sampling a copy of the part shown. False when it cannot be drawn.
		bool DrawTurned(FrameSlot& slot, VkImage src, const s32 rect[4], VkImage dst, VkFramebuffer framebuffer)
		{
			GSDeviceVK* const dev = GSDeviceVK::GetInstance();
			const VkPipeline pipeline = dev->GetPresentCopyPipeline();
			if (pipeline == VK_NULL_HANDLE || framebuffer == VK_NULL_HANDLE || s_overlay_pass == VK_NULL_HANDLE)
				return false;
			const VkExtent2D part = {static_cast<u32>(std::max(0, rect[2] - rect[0])), static_cast<u32>(std::max(0, rect[3] - rect[1]))};
			if (part.width == 0 || part.height == 0)
				return false;

			if (!EnsureShadeImage(slot.turn_src, slot.turn_extent, part,
					VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT))
				return false;
			if (slot.turn_view_image != *slot.turn_src)
			{
				// The slot's fence was waited on before this frame's recording, so the old view is idle.
				if (slot.turn_view != VK_NULL_HANDLE)
					vkDestroyImageView(s_vk_device, slot.turn_view, nullptr);
				slot.turn_view = VK_NULL_HANDLE;
				slot.turn_view_image = VK_NULL_HANDLE;
				VkImageViewCreateInfo vci = {};
				vci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
				vci.image = *slot.turn_src;
				vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
				vci.format = s_format;
				vci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
				if (vkCreateImageView(s_vk_device, &vci, nullptr, &slot.turn_view) != VK_SUCCESS)
					return false;
				slot.turn_view_image = *slot.turn_src;
			}

			float ndc[8];
			dev->PresentQuadNDC(s_draw_rect, ndc);
			const GSVertexPT1 quad[4] = {
				{GSVector4(ndc[0], ndc[1], 0.5f, 1.0f), GSVector2(0.0f, 0.0f)},
				{GSVector4(ndc[2], ndc[3], 0.5f, 1.0f), GSVector2(1.0f, 0.0f)},
				{GSVector4(ndc[4], ndc[5], 0.5f, 1.0f), GSVector2(0.0f, 1.0f)},
				{GSVector4(ndc[6], ndc[7], 0.5f, 1.0f), GSVector2(1.0f, 1.0f)},
			};
			if (!ReserveOverlayBuffer(slot.turn_vertices, slot.turn_vertex_bytes, sizeof(quad), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT))
				return false;
			std::memcpy(slot.turn_vertices.Mapped().data(), quad, sizeof(quad));
			slot.turn_vertices.Flush();

			VkDescriptorSet set = VK_NULL_HANDLE;
			const bool push = dev->UsesPushDescriptors();
			const VkSampler sampler = s_draw_linear ? dev->GetLinearSampler() : dev->GetPointSampler();
			const VkDescriptorImageInfo info = {sampler, slot.turn_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
			if (!push)
			{
				const VkDescriptorSetLayout ds_layout = dev->GetUtilityDescriptorSetLayout();
				const VkDescriptorSetAllocateInfo ai = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr,
					slot.overlay_pool, 1, &ds_layout};
				if (vkAllocateDescriptorSets(s_vk_device, &ai, &set) != VK_SUCCESS)
					return false;
				const VkWriteDescriptorSet write = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, 0, 0, 1,
					VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &info, nullptr, nullptr};
				vkUpdateDescriptorSets(s_vk_device, 1, &write, 0, nullptr);
			}

			// The part shown, copied out as it is (no turn), to be sampled.
			TransitionImage(slot.cmd, *slot.turn_src, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0,
				VK_ACCESS_TRANSFER_WRITE_BIT);
			VkImageCopy region = {};
			region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
			region.srcOffset = {rect[0], rect[1], 0};
			region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
			region.extent = {part.width, part.height, 1};
			vkCmdCopyImage(slot.cmd, src, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, *slot.turn_src,
				VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
			TransitionImage(slot.cmd, *slot.turn_src, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
				VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);

			// Black where the frame doesn't reach, then the frame.
			const VkClearColorValue black = {};
			const VkImageSubresourceRange range = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
			vkCmdClearColorImage(slot.cmd, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &range);
			TransitionImage(slot.cmd, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
				VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);

			const VkRenderPassBeginInfo rp = {VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, nullptr, s_overlay_pass,
				framebuffer, {{0, 0}, s_extent}, 0, nullptr};
			vkCmdBeginRenderPass(slot.cmd, &rp, VK_SUBPASS_CONTENTS_INLINE);
			const VkViewport viewport = {0.0f, 0.0f, static_cast<float>(s_extent.width),
				static_cast<float>(s_extent.height), 0.0f, 1.0f};
			vkCmdSetViewport(slot.cmd, 0, 1, &viewport);
			const VkRect2D scissor = {{0, 0}, s_extent};
			vkCmdSetScissor(slot.cmd, 0, 1, &scissor);
			const float blend_constants[4] = {};
			vkCmdSetBlendConstants(slot.cmd, blend_constants);
			vkCmdSetLineWidth(slot.cmd, 1.0f);

			const VkPipelineLayout layout = dev->GetUtilityPipelineLayout();
			vkCmdBindPipeline(slot.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
			DisplayConstantBuffer cb;
			cb.SetSource(GSVector4(0.0f, 0.0f, 1.0f, 1.0f), GSVector2i(static_cast<int>(part.width), static_cast<int>(part.height)));
			cb.SetTarget(GSVector4(s_draw_rect[0], s_draw_rect[1], s_draw_rect[2], s_draw_rect[3]), g_gs_device->GetPresentationSize());
			vkCmdPushConstants(slot.cmd, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(cb), &cb);
			if (push)
			{
				const VkWriteDescriptorSet write = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 0, 0, 1,
					VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &info, nullptr, nullptr};
				vkCmdPushDescriptorSetKHR(slot.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &write);
			}
			else
			{
				vkCmdBindDescriptorSets(slot.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &set, 0, nullptr);
			}
			const VkBuffer vertex_buffer = *slot.turn_vertices;
			const VkDeviceSize vertex_offset = 0;
			vkCmdBindVertexBuffers(slot.cmd, 0, 1, &vertex_buffer, &vertex_offset);
			vkCmdDraw(slot.cmd, 4, 1, 0, 0);
			vkCmdEndRenderPass(slot.cmd);

			// Back to where the caller expects it, for the overlay or the present.
			TransitionImage(slot.cmd, dst, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
				VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
			return true;
		}

		void DestroyResources()
		{
			if (s_vk_device == VK_NULL_HANDLE)
				return;

			for (GenImage& g : s_gen_images)
			{
				if (g.view != VK_NULL_HANDLE)
					vkDestroyImageView(s_vk_device, g.view, nullptr);
				g.image = Vulkan::vk::Image(); // releases the VMA allocation
			}
			s_gen_images.clear();
			s_capture.image = Vulkan::vk::Image();
			s_capture_extent = {};
			s_captured = false;
			s_shade = false;

			for (FrameSlot& slot : s_slots)
			{
				if (slot.overlay_pool != VK_NULL_HANDLE)
					vkDestroyDescriptorPool(s_vk_device, slot.overlay_pool, nullptr);
				if (slot.turn_view != VK_NULL_HANDLE)
					vkDestroyImageView(s_vk_device, slot.turn_view, nullptr);
				for (VkFence f : slot.acquire_fences)
				{
					if (f != VK_NULL_HANDLE)
						vkDestroyFence(s_vk_device, f, nullptr);
				}
				for (VkSemaphore sem : slot.done_sems)
				{
					if (sem != VK_NULL_HANDLE)
						vkDestroySemaphore(s_vk_device, sem, nullptr);
				}
				if (slot.fence != VK_NULL_HANDLE)
					vkDestroyFence(s_vk_device, slot.fence, nullptr);
			}
			s_slots.clear();
			s_overlay_pass = VK_NULL_HANDLE;
			s_overlay_draws.clear();

			if (s_query_pool != VK_NULL_HANDLE)
			{
				vkDestroyQueryPool(s_vk_device, s_query_pool, nullptr);
				s_query_pool = VK_NULL_HANDLE;
			}
			s_gpu_ns_sum = 0.0;
			s_gpu_samples = 0;
			s_gpu_ms.store(0.0f, std::memory_order_relaxed);

			if (s_cmd_pool != VK_NULL_HANDLE)
			{
				// Frees every command buffer allocated from it.
				vkDestroyCommandPool(s_vk_device, s_cmd_pool, nullptr);
				s_cmd_pool = VK_NULL_HANDLE;
			}
		}

		bool CreateResources(GSDeviceVK* dev, VKSwapChain* swap_chain)
		{
			const VkCommandPoolCreateInfo pool_ci = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr,
				VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, dev->GetGraphicsQueueFamilyIndex()};
			if (vkCreateCommandPool(s_vk_device, &pool_ci, nullptr, &s_cmd_pool) != VK_SUCCESS)
				return false;

			// One slot per swap chain image: that is the depth at which the presentation engine
			// can already be holding work, so it is the depth at which reuse becomes safe. The passes have
			// descriptor sets for LSFG_MAX_TARGETS slots: a window that needs four images, and three more at x4.
			const u32 count = std::min<u32>(swap_chain->GetImageCount(), Vulkan::LSFG_MAX_TARGETS);
			s_slots.resize(count);

			VkSemaphoreCreateInfo sem_ci = {};
			sem_ci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
			VkFenceCreateInfo fence_ci = {};
			fence_ci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
			for (FrameSlot& slot : s_slots)
			{
				const VkCommandBufferAllocateInfo cmd_ai = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
					nullptr, s_cmd_pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
				if (vkAllocateCommandBuffers(s_vk_device, &cmd_ai, &slot.cmd) != VK_SUCCESS)
					return false;
				// Created UNSIGNALLED, with `submitted` false — the first use must not wait on a
				// fence that has never been submitted, which would block forever.
				if (vkCreateFence(s_vk_device, &fence_ci, nullptr, &slot.fence) != VK_SUCCESS)
					return false;
				for (VkSemaphore& sem : slot.done_sems)
				{
					if (vkCreateSemaphore(s_vk_device, &sem_ci, nullptr, &sem) != VK_SUCCESS)
						return false;
				}
			}

			// One generation image per slot, per interpolated frame. Per-SLOT is what makes reuse
			// safe: the fence ring already proves slot N's command buffer has finished before
			// slot N is touched again, and these are only ever referenced by that slot's buffer.
			const u32 per_frame = std::max<u32>(s_multiplier, 2u) - 1u;
			s_gen_images.resize(static_cast<size_t>(count) * per_frame);
			for (GenImage& g : s_gen_images)
			{
				VkImageCreateInfo ici = {};
				ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
				ici.imageType = VK_IMAGE_TYPE_2D;
				ici.format = s_format;
				ici.extent = {s_image_extent.width, s_image_extent.height, 1};
				ici.mipLevels = 1;
				ici.arrayLayers = 1;
				ici.samples = VK_SAMPLE_COUNT_1_BIT;
				ici.tiling = VK_IMAGE_TILING_OPTIMAL;
				// STORAGE to be dispatched into, TRANSFER_SRC to be copied out of. Ordinary
				// device-local images, which is the entire point — nothing here is a WSI image.
				ici.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
					VK_IMAGE_USAGE_TRANSFER_DST_BIT; // Tier 2 uploads the completed frame.
				ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
				ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

				g.image = s_allocator->CreateImage(ici);
				if (!g.image)
					return false;

				VkImageViewCreateInfo vci = {};
				vci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
				vci.image = *g.image;
				vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
				vci.format = s_format;
				vci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
				if (vkCreateImageView(s_vk_device, &vci, nullptr, &g.view) != VK_SUCCESS)
					return false;
			}

			// The game frame is copied into this (CaptureGameFrame). Not fatal: without it frame
			// generation works on the finished screen.
			{
				VkImageCreateInfo ici = {};
				ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
				ici.imageType = VK_IMAGE_TYPE_2D;
				ici.format = s_format;
				ici.extent = {s_image_extent.width, s_image_extent.height, 1};
				ici.mipLevels = 1;
				ici.arrayLayers = 1;
				ici.samples = VK_SAMPLE_COUNT_1_BIT;
				ici.tiling = VK_IMAGE_TILING_OPTIMAL;
				ici.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
				ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
				ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
				s_capture.image = s_allocator->CreateImage(ici);
				if (!s_capture.image)
					Console.Warning("LSFG: no image for the game frame; generating from the finished screen.");
			}

			// The overlay is drawn with the GS's ImGui pipeline in the GS's own pass for swap chain
			// images (the same key GSTextureVK::GetFramebuffer builds with). Not fatal either: without
			// it, generation works on the finished screen while the overlay is up.
			s_overlay_pass = dev->GetImGuiPipeline() != VK_NULL_HANDLE ?
								 dev->GetRenderPass(s_format, VK_FORMAT_UNDEFINED, VK_ATTACHMENT_LOAD_OP_LOAD,
									 VK_ATTACHMENT_STORE_OP_STORE) :
								 VK_NULL_HANDLE;
			if (s_overlay_pass != VK_NULL_HANDLE && !dev->UsesPushDescriptors())
			{
				const VkDescriptorPoolSize size = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kOverlaySets};
				const VkDescriptorPoolCreateInfo pool_ci = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, 0,
					kOverlaySets, 1, &size};
				for (FrameSlot& slot : s_slots)
				{
					if (vkCreateDescriptorPool(s_vk_device, &pool_ci, nullptr, &slot.overlay_pool) != VK_SUCCESS)
					{
						s_overlay_pass = VK_NULL_HANDLE;
						break;
					}
				}
			}
			if (s_overlay_pass == VK_NULL_HANDLE)
				Console.Warning("LSFG: can't draw the overlay on generated frames; the finished screen is used while it is up.");

			// Two timestamps per slot for frame generation's GPU time, if the graphics queue supports
			// them (the same test GSDeviceVK makes for its GPU timing). Without them the overlay
			// shows no time.
			const VkPhysicalDeviceLimits& limits = dev->GetDeviceProperties().limits;
			u32 family_count = 0;
			vkGetPhysicalDeviceQueueFamilyProperties(dev->GetPhysicalDevice(), &family_count, nullptr);
			std::vector<VkQueueFamilyProperties> families(family_count);
			vkGetPhysicalDeviceQueueFamilyProperties(dev->GetPhysicalDevice(), &family_count, families.data());
			const u32 family = dev->GetGraphicsQueueFamilyIndex();
			const u32 valid_bits = family < family_count ? families[family].timestampValidBits : 0;
			if (limits.timestampComputeAndGraphics && limits.timestampPeriod > 0.0f && valid_bits > 0)
			{
				const VkQueryPoolCreateInfo query_ci = {VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, nullptr, 0,
					VK_QUERY_TYPE_TIMESTAMP, 2 * count, 0};
				if (vkCreateQueryPool(s_vk_device, &query_ci, nullptr, &s_query_pool) == VK_SUCCESS)
				{
					s_ns_per_tick = limits.timestampPeriod;
					s_tick_mask = valid_bits >= 64 ? ~0ull : ((1ull << valid_bits) - 1);
				}
			}

			return true;
		}
	} // namespace

	bool IsActive() { return s_active; }
	bool IsGenerating() { return s_active && s_rest_left == 0; }
	static float FullSpeed()
	{
		return VMManager::GetTargetSpeed() * VMManager::GetFollowedRate() * 100.0f;
	}

	void NoteGpuBehind()
	{
		// Check here. Presenting the held picture and acquiring its replacement
		// can block before StartsToRest sees this result. A later poll can still
		// mark the same picture late.
		const float speed = FullSpeed();
		if (speed > 0.0f && PerformanceMetrics::GetSpeed() >= speed * 0.97f && s_pace_period_ns > 0.0)
		{
			const double age = static_cast<double>(MonotonicNs() - s_pace_last_ns);
			// Leave the same half-refresh margin as the display pacer.
			if (age + static_cast<double>(s_pace_refresh_ns) / 2 < s_pace_period_ns)
				return;
		}
		s_gpu_behind = true;
	}

	void NoteWait()
	{
		s_waited |= s_presents.count > 1;
		if (PerformanceMetrics::GetSpeed() < FullSpeed() * 0.97f)
			s_gpu_behind = true;
	}

	// A game can skip pictures to keep running at full speed. Count guest
	// fields between its pictures, including those seen during a rest.
	static void NotePictureInterval(bool generated, bool waited)
	{
		GameCadence& c = s_cadence;
		const u64 field = PerformanceMetrics::GetFrameNumber();
		if (field < c.last_field)
			c = {};
		const u64 last = std::exchange(c.last_field, field);
		if (!last || field == last)
			return;
		const u64 fields = field - last;
		if (!waited)
			c.last_unblocked_interval = fields;
		else if (c.last_unblocked_interval && fields > c.last_unblocked_interval)
			s_gpu_behind = true;

		// Adaptive warmup can take longer than the probe. Measure the game
		// until interpolation actually starts, even across a target change.
		if (!generated)
		{
			c.plain_fields += fields;
			c.plain_pictures++;
			return;
		}
		if (c.plain_pictures >= std::bit_width(BEHIND_WINDOW))
		{
			c.fields_per_picture = (c.plain_fields + c.plain_pictures / 2) / c.plain_pictures;
			c.probe_left = SHORTEST_REST;
		}
		c.plain_fields = c.plain_pictures = 0;
		// The slower game can give the GPU time to finish before every poll.
		if (c.probe_left)
		{
			c.probe_left--;
			if (fields > c.fields_per_picture)
				s_gpu_behind = true;
		}
	}

	void NotePlainPresent(bool new_picture)
	{
		if (!s_active)
			return;
		if (new_picture && s_rest_left != 0)
		{
			NotePictureInterval(false, false);
			if (--s_rest_left == 0)
				s_resting.store(false, std::memory_order_relaxed);
		}
		NoteFramesDisplayed(1, 0);
	}

	static void ResetGpuBackoff()
	{
		s_gpu_behind = false;
		s_waited = false;
		s_behind = s_pictures = s_rest = s_rest_left = 0;
		s_resting.store(false, std::memory_order_relaxed);
	}

	static void UpdatePacingTarget()
	{
		const u32 target = GSConfig.LsfgTargetRate;
		if (target == s_applied_target_rate)
			return;

		// The target can change while generation is suspended. Check it before
		// IsGenerating() gates the next picture. Keep the display clock, held
		// presents and Vulkan synchronization intact.
		s_applied_target_rate = target;
		ResetGpuBackoff();
	}

	void Shutdown()
	{
		if (!s_active && s_cmd_pool == VK_NULL_HANDLE && !s_frame_gen)
			return;

		// The window has their images until they are presented, and their semaphores go below.
		PresentHeld();

		// Everything below is destroyed immediately rather than through PCSX2's deferred path, so
		// the device has to be idle first. FrameGen's destructor idles as well; this covers our
		// own command buffer and semaphores, which it knows nothing about.
		if (s_vk_device != VK_NULL_HANDLE)
			vkDeviceWaitIdle(s_vk_device);

		s_frame_gen.reset();
		s_allocator.reset();
		s_device.reset();
		DestroyResources();

		s_active = false;
		s_restart = false;
		s_multiplier = 1;
		s_fp16_requested = false;
		s_fp16_active.store(false, std::memory_order_relaxed);
		s_flow_scale_percent = 100;
		s_extent = {};
		s_format = VK_FORMAT_UNDEFINED;
		s_frame_index = 0;
		s_vk_device = VK_NULL_HANDLE;
		s_peak_game = {};
		s_captured = false;
		s_presents = {};
		s_cadence = {};
		ResetGpuBackoff();

		s_display_fps.store(0.0f, std::memory_order_relaxed);
		s_fps_window_start = 0;
		s_fps_real = 0;
		s_fps_generated = 0;
		ResetPacing();
	}

	bool Initialize(VKSwapChain* swap_chain, u32 multiplier)
	{
		if (!swap_chain || !g_gs_device || !IsAvailable())
			return false;

		GSDeviceVK* dev = GSDeviceVK::GetInstance();
		if (!dev)
			return false;

		multiplier = std::clamp<u32>(multiplier, 2, 4);
		const u8 flow_scale_percent = std::clamp<u8>(GSConfig.LsfgFlowScale, 25, 100);
		// The swap chain IMAGE size: generated frames are copied into the images, which a 90/270
		// pre-rotation creates with the window's axes swapped.
		const VkExtent2D extent = {swap_chain->GetImageWidth(), swap_chain->GetImageHeight()};
		const VkFormat format = swap_chain->GetTextureFormat();

		if (s_active && !s_restart && extent.width == s_extent.width && extent.height == s_extent.height &&
			format == s_format && multiplier == s_multiplier &&
			GSConfig.LsfgFp16 == s_fp16_requested && flow_scale_percent == s_flow_scale_percent)
		{
			UpdatePacingTarget();
			return true;
		}

		Shutdown();

		// The swap chain must already suit frame generation. GSDeviceVK rebuilds it for that at the
		// start of a present, before it acquires an image (see SwapChainNeedsRebuild). Initialize
		// used to do the rebuild itself, called from EndPresent between recording the present and
		// submitting it: that destroyed the swap chain images, views and semaphores the recording
		// command buffer still used, which crashed the Qualcomm driver in vkEndCommandBuffer and
		// Turnip in its queue submit.
		if (SwapChainNeedsRebuild(true, swap_chain->GetPresentMode(), swap_chain->GetExtraAcquirableImages(),
				swap_chain->IsSizedForFrameGeneration()))
		{
			return false;
		}

		// Built for frame generation, and the driver still gave no image to spare. Checked before
		// anything is allocated, since every frame asks again; logged once.
		if (swap_chain->GetExtraAcquirableImages() == 0)
		{
			if (!s_no_headroom.exchange(true, std::memory_order_relaxed))
				Console.Error("LSFG: the display cannot spare an image for generated frames.");
			return false;
		}

		s_vk_device = dev->GetDevice();
		s_extent = extent;
		{
			const DisplayRotation turn = g_gs_device->GetPresentRotation();
			const bool quarter = turn == DisplayRotation::Rot90 || turn == DisplayRotation::Rot270;
			const u32 side = std::max(extent.width, extent.height);
			s_image_extent = quarter ? VkExtent2D{side, side} : extent;
		}
		s_format = format;
		s_multiplier = multiplier;
		s_flow_scale_percent = flow_scale_percent;
		s_fp16_requested = GSConfig.LsfgFp16;

		// ★ ORDER MATTERS, and getting it wrong here is not a compile error.
		//
		// CreateResources allocates the generation images through s_allocator, so the allocator
		// and the device adapter must exist BEFORE it runs. They used to be constructed after it,
		// which dereferenced an empty std::optional and took the GS thread down during boot —
		// long before frame generation would ever have produced a frame, so it looked like an
		// entirely different bug from the one it followed.
		s_device.emplace(dev);

		// Both features are required by the interpolation shaders and neither is core in Vulkan
		// 1.1, so GSDeviceVK requests them as extensions. It also clears the flag when a driver
		// advertises one without really supporting it, which is why these are asked of the DEVICE
		// rather than of vkGetPhysicalDeviceFeatures2 — see the note in LsfgVkCompat.cpp.
		//
		// Checked before anything is allocated: there is no point building a chain for a device
		// that cannot run the shaders.
		if (!s_device->IsVulkanMemoryModelSupported() || !s_device->HasNullDescriptor())
		{
			Console.Warning("LSFG: device lacks the Vulkan memory model or nullDescriptor — "
							"frame generation unavailable.");
			s_device.reset();
			s_init_failed.store(true, std::memory_order_relaxed);
			s_vk_device = VK_NULL_HANDLE;
			return false;
		}

		s_allocator.emplace(dev->GetAllocator());

		if (!CreateResources(dev, swap_chain))
		{
			Console.Error("LSFG: failed to create frame-generation resources.");
			DestroyResources();
			s_allocator.reset();
			s_device.reset();
			s_init_failed.store(true, std::memory_order_relaxed);
			s_vk_device = VK_NULL_HANDLE;
			return false;
		}

		s_frame_gen.emplace(*s_allocator, dev);

		s_frame_index = 0;
		s_active = true;
		s_applied_target_rate = GSConfig.LsfgTargetRate;
		s_init_failed.store(false, std::memory_order_relaxed);
		s_no_headroom.store(false, std::memory_order_relaxed);

		Console.WriteLn("LSFG: frame generation active (%ux, %ux%u).", multiplier, extent.width, extent.height);
		return true;
	}

	namespace
	{
		/// [image] at exactly [want], remade when it is another size. Only called once the slot's
		/// fence has signalled, so an image it replaces is no longer used.
		bool EnsureShadeImage(Vulkan::vk::Image& image, VkExtent2D& have, VkExtent2D want, VkImageUsageFlags usage)
		{
			if (image && have.width == want.width && have.height == want.height)
				return true;
			image = Vulkan::vk::Image();
			have = {};
			VkImageCreateInfo ici = {};
			ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
			ici.imageType = VK_IMAGE_TYPE_2D;
			ici.format = s_format;
			ici.extent = {want.width, want.height, 1};
			ici.mipLevels = 1;
			ici.arrayLayers = 1;
			ici.samples = VK_SAMPLE_COUNT_1_BIT;
			ici.tiling = VK_IMAGE_TILING_OPTIMAL;
			ici.usage = usage;
			ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
			ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
			image = s_allocator->CreateImage(ici);
			if (!image)
				return false;
			have = want;
			return true;
		}
	} // namespace

	bool DllHasLsfg4(const std::string& path)
	{
		return !path.empty() && VideoCore::FrameGen::DllHasLsfg4(path);
	}

	u32 InspectDll(const std::string& path)
	{
		if (path.empty())
			return 0;
		const VideoCore::FrameGen::DllContents c = VideoCore::FrameGen::InspectDll(path);
		if (c.status != VideoCore::FrameGen::LosslessStatus::Ok || c.shaders == 0)
		{
			Console.Warning("LSFG: '%s' has no usable shaders (status %d).", path.c_str(), static_cast<int>(c.status));
			return 0;
		}
		Console.WriteLn("LSFG: imported %u shaders%s.", c.shaders, c.lsfg4 ? ", LSFG 4 included" : "");
		return std::min<u32>(c.shaders, 0xFFFFu) | (c.lsfg4 ? 0x10000u : 0u);
	}

	void CaptureGameFrame(VkCommandBuffer cmd, const GameFrame* frame)
	{
		s_captured = false;
		if (!frame || !frame->image || !s_active || !s_capture.image || s_extent.width == 0 || s_extent.height == 0)
			return;
		const s32 game_w = frame->src[2] - frame->src[0];
		const s32 game_h = frame->src[3] - frame->src[1];
		if (game_w <= 0 || game_h <= 0)
			return;

		// The biggest frame seen, shrunk to fit the screen: past the screen's size there is nothing
		// to gain, and following the biggest rather than the current frame avoids rebuilding the
		// passes whenever the game switches resolution.
		// The finished screen (taken before the overlay) is copied as it is. The game's own frame is
		// fitted to the screen as the player sees it: turned a quarter, that is the swap chain's
		// axes swapped, and the frame is turned onto the screen when generated frames are drawn.
		const bool screen = frame->guest[0] != 0;
		const DisplayRotation turn = g_gs_device->GetPresentRotation();
		const bool quarter = turn == DisplayRotation::Rot90 || turn == DisplayRotation::Rot270;
		VkExtent2D extent;
		if (screen)
		{
			extent = {std::min<u32>(game_w, s_image_extent.width), std::min<u32>(game_h, s_image_extent.height)};
		}
		else
		{
			s_peak_game.width = std::max(s_peak_game.width, static_cast<u32>(game_w));
			s_peak_game.height = std::max(s_peak_game.height, static_cast<u32>(game_h));
			const float view_w = static_cast<float>(quarter ? s_extent.height : s_extent.width);
			const float view_h = static_cast<float>(quarter ? s_extent.width : s_extent.height);
			const float fit = std::min({1.0f, view_w / static_cast<float>(s_peak_game.width),
				view_h / static_cast<float>(s_peak_game.height),
				static_cast<float>(s_image_extent.width) / static_cast<float>(s_peak_game.width),
				static_cast<float>(s_image_extent.height) / static_cast<float>(s_peak_game.height)});
			extent = {std::max(1u, static_cast<u32>(static_cast<float>(s_peak_game.width) * fit)),
				std::max(1u, static_cast<u32>(static_cast<float>(s_peak_game.height) * fit))};
		}

		// The last reader of this image was frame generation, in an earlier submission. A barrier's
		// first scope covers everything earlier in submission order, which orders this write after
		// that read. The old contents are not wanted.
		TransitionImage(cmd, *s_capture.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0,
			VK_ACCESS_TRANSFER_WRITE_BIT);
		VkImageBlit blit = {};
		blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
		blit.srcOffsets[0] = {frame->src[0], frame->src[1], 0};
		blit.srcOffsets[1] = {frame->src[2], frame->src[3], 1};
		blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
		blit.dstOffsets[0] = {0, 0, 0};
		blit.dstOffsets[1] = {static_cast<s32>(extent.width), static_cast<s32>(extent.height), 1};
		// A straight copy stays exact; only a frame that has to be scaled is filtered.
		const bool same_size = extent.width == static_cast<u32>(game_w) && extent.height == static_cast<u32>(game_h);
		vkCmdBlitImage(cmd, frame->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, *s_capture.image,
			VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, same_size ? VK_FILTER_NEAREST : VK_FILTER_LINEAR);
		// GENERAL, which frame generation's copy at the start of its passes expects.
		TransitionImage(cmd, *s_capture.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL,
			VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);

		s_capture_extent = extent;
		s_full_screen_capture = screen;
		s_capture_turned = !screen && turn != DisplayRotation::Rot0;
		s_capture_guest = (frame->guest[0] && frame->guest[1]) ? VkExtent2D{frame->guest[0], frame->guest[1]} : extent;
		std::copy(std::begin(frame->draw), std::end(frame->draw), s_draw_rect);
		s_draw_linear = frame->linear;
		s_shade = frame->shade && frame->shade_size[0] > 0 && frame->shade_size[1] > 0;
		s_shade_extent = {frame->shade_size[0], frame->shade_size[1]};
		s_shade_in_extent = {frame->shade_in_size[0], frame->shade_in_size[1]};
		s_shade = s_shade && s_shade_in_extent.width > 0 && s_shade_in_extent.height > 0;
		std::copy(std::begin(frame->shade_src), std::end(frame->shade_src), s_shade_src);
		s_captured = true;
	}

	bool IsPresentHeld() { return s_presents.next != s_presents.count; }

	bool IsHeldPresentDone(u64 wait_ns)
	{
		// On a lost device nothing is worth waiting for.
		if (wait_ns == 0)
			return vkGetFenceStatus(s_vk_device, s_presents.fence) != VK_NOT_READY;
		return vkWaitForFences(s_vk_device, 1, &s_presents.fence, VK_TRUE, wait_ns) != VK_TIMEOUT;
	}

	const VkSemaphore* GetHeldSemaphorePtr() { return &s_presents.semaphores[s_presents.count - 1]; }

	static VkPresentTimeGOOGLE NextPresentTime()
	{
		if (!s_presents.timed)
			return {};
		return {++s_pace_id, s_presents.times[s_presents.next]};
	}

	/// The next generated picture, or the real one if it is the last.
	static void PresentNext()
	{
		Presents& p = s_presents;
		const VkPresentTimeGOOGLE present_time = NextPresentTime();
		const VkPresentTimesInfoGOOGLE present_times = {VK_STRUCTURE_TYPE_PRESENT_TIMES_INFO_GOOGLE, nullptr, 1, &present_time};
		const VkPresentInfoKHR present = {VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, p.timed ? &present_times : nullptr, 1,
			&p.semaphores[p.next], 1, p.swap_chain->GetSwapChainPtr(), &p.images[p.next], nullptr};
		p.next++;
		if (IsPresentHeld())
		{
			// ★ VK_SUBOPTIMAL_KHR IS A SUCCESS CODE — the frame WAS presented. Treating it as
			// failure broke nothing visible and made the overlay lie: the generated frame reached
			// the screen, we stopped counting, and the display rate read exactly the real rate
			// forever. Suboptimal is routine on Android (rotation, insets, a driver preferring a
			// different transform), so it fired every frame.
			//
			// After a failure the others are presented all the same: that is what takes their images back
			// and waits for their semaphores.
			const VkResult res = vkQueuePresentKHR(p.queue, &present);
			if (res == VK_SUCCESS || res == VK_SUBOPTIMAL_KHR)
				NoteFramesDisplayed(0, 1);
			return;
		}

		// The real frame goes out last, after whatever generated frames made it. If one failed,
		// the real frame keeps its time: the grid stays even and the slot simply shows longer.
		const bool presented = GSDeviceVK::GetInstance()->QueuePresent(p.swap_chain, present);
		NoteFramesDisplayed(1, 0);
		if (presented)
			p.swap_chain->AcquireNextImage();
	}

	void PresentHeld()
	{
		while (IsPresentHeld())
			PresentNext();
	}

	VkPresentTimeGOOGLE ReplaceHeldPresent()
	{
		while (s_presents.next + 1 < s_presents.count)
			PresentNext();
		const VkPresentTimeGOOGLE present_time = NextPresentTime();
		s_presents.next++;
		return present_time;
	}

	/// Whether the generated pictures are left out from here on, because the GPU is behind.
	static bool StartsToRest()
	{
		NotePictureInterval(s_pictures && s_presents.count > 1, std::exchange(s_waited, false));
		s_behind = (s_behind << 1) | (std::exchange(s_gpu_behind, false) ? 1u : 0u);
		s_pictures++;
		if (std::popcount(s_behind & BEHIND_WINDOW) < BEHIND_LIMIT)
			return false;
		s_rest = s_rest_left = s_pictures < KEPT_UP ? std::clamp(s_rest * 2, SHORTEST_REST, LONGEST_REST) : SHORTEST_REST;
		Console.WriteLn("LSFG: GPU busy, suspending generation for %u pictures (%.1f fps, %.1f%% speed).",
			s_rest, PerformanceMetrics::GetInternalFPS(), PerformanceMetrics::GetSpeed());
		s_behind = s_pictures = 0;
		s_resting.store(true, std::memory_order_relaxed);
		// It has not seen the pictures in between when it goes on, so it must not make one from the last it saw.
		(void)s_frame_gen->WantedGenerations(0);
		return true;
	}

	bool PresentWithGeneration(VkQueue present_queue, VKSwapChain* swap_chain, VkSemaphore render_finished)
	{
		// Consumed on every call, generating or not, so a copy from a declined frame is never read
		// as a later frame's.
		const bool captured = std::exchange(s_captured, false);

		if (!s_active || !swap_chain || !s_frame_gen)
			return false;

		if (StartsToRest())
		{
#ifdef ARMSX2_HAS_HEXAGON
			LsfgNpu::Discontinuity();
#endif
			NoteFramesDisplayed(1, 0);
			return false;
		}

		// A resize between Initialize and here would have us reading mismatched extents. Decline
		// the frame; the caller presents normally and the next Initialize picks up the new size.
		if (swap_chain->GetImageWidth() != s_extent.width || swap_chain->GetImageHeight() != s_extent.height)
		{
			NoteFramesDisplayed(1, 0);
			return false;
		}

		const u32 real_index = swap_chain->GetCurrentImageIndex();
		if (s_gen_images.empty())
		{
			NoteFramesDisplayed(1, 0);
			return false;
		}
		const VkImage real_image = swap_chain->GetImage(real_index);

		// 1. Record the chain work for this frame, then ask how many frames to interpolate.
		//    WantedGenerations drives the PACER, which is the whole reason a game bouncing
		//    between 60 and 30fps does not judder here: the count varies to hold the presented
		//    rate steady rather than blindly multiplying whatever arrived.
		// ★ Take this frame's slot and WAIT for the GPU to be done with it before touching
		// anything in it. Without this, the reset below hits a command buffer that may still be
		// executing and the submit below resubmits one that is still pending — both undefined,
		// and both were reliably fatal on the first frame that recorded a real dispatch chain.
		const u32 slot_index = static_cast<u32>(s_frame_index % s_slots.size());
		FrameSlot& slot = s_slots[slot_index];
		if (slot.submitted)
		{
			// Bounded rather than UINT64_MAX: a lost surface must not wedge the GS thread. If it
			// does expire, decline the frame — the caller still presents normally.
			static constexpr u64 kSlotTimeoutNs = 200ull * 1000 * 1000;
			if (vkWaitForFences(s_vk_device, 1, &slot.fence, VK_TRUE, kSlotTimeoutNs) != VK_SUCCESS)
			{
				NoteFramesDisplayed(1, 0);
				return false;
			}
		}
		if (slot.overlay_pool != VK_NULL_HANDLE)
			vkResetDescriptorPool(s_vk_device, slot.overlay_pool, 0);
		if (slot.timed)
		{
			u64 ticks[2] = {};
			if (vkGetQueryPoolResults(s_vk_device, s_query_pool, slot_index * 2, 2, sizeof(ticks), ticks,
					sizeof(u64), VK_QUERY_RESULT_64_BIT) == VK_SUCCESS)
			{
				s_gpu_ns_sum += static_cast<double>((ticks[1] - ticks[0]) & s_tick_mask) * s_ns_per_tick;
				s_gpu_samples++;
			}
			slot.timed = false;
		}

		const bool game_res = captured && PrepareOverlay(slot);
		// Without its images, the generated frames go out unshaded rather than not at all.
		const VkImageUsageFlags shade_usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
			VK_IMAGE_USAGE_TRANSFER_DST_BIT;
		const bool shade = game_res && s_shade &&
			EnsureShadeImage(slot.shade_in, slot.shade_in_extent, s_shade_in_extent, shade_usage) &&
			EnsureShadeImage(slot.shade_out, slot.shade_out_extent, s_shade_extent,
				shade_usage | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);

		const VkCommandBufferBeginInfo begin = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr,
			VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
		vkResetCommandBuffer(slot.cmd, 0);
		if (vkBeginCommandBuffer(slot.cmd, &begin) != VK_SUCCESS)
			return false;
		if (s_query_pool != VK_NULL_HANDLE)
		{
			vkCmdResetQueryPool(slot.cmd, s_query_pool, slot_index * 2, 2);
			vkCmdWriteTimestamp(slot.cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, s_query_pool, slot_index * 2);
		}

		const Vulkan::vk::CommandBuffer cmdbuf{slot.cmd};
		if (game_res)
		{
			// The render-finished wait covers only colour-attachment output; this barrier extends it
			// to the copy frame generation begins with and makes the captured frame visible to it.
			TransitionImage(slot.cmd, *s_capture.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
				VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
			s_frame_gen->Process(*s_device, cmdbuf, *s_capture.image, s_gen_images[0].view, s_capture_extent,
				s_format, s_capture_guest);
			s_last_run_extent = s_capture_extent;
		}
		else
		{
			// The ported passes expect a presentable image in GENERAL; PCSX2 hands it over in
			// PRESENT_SRC_KHR and needs it back that way.
			TransitionImage(slot.cmd, real_image, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_IMAGE_LAYOUT_GENERAL,
				VK_ACCESS_MEMORY_READ_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_SHADER_READ_BIT);

			// Process only null-checks the view (Eden uses it as a capability probe) — the presented
			// frame is COPIED into the chain, never written through a view. Hand it one of ours.
			//
			// The last argument must be the size the game was drawn at, not the screen's: the automatic
			// flow scale compares it with the screen so the optical flow runs at about the detail the
			// frame has. The frame just presented is the GS device's current.
			VkExtent2D guest_extent = s_extent;
			if (const GSTexture* const current = g_gs_device->GetCurrent())
				guest_extent = {static_cast<u32>(current->GetWidth()), static_cast<u32>(current->GetHeight())};
			s_frame_gen->Process(*s_device, cmdbuf, real_image, s_gen_images[0].view, s_extent, s_format,
				guest_extent);
			s_last_run_extent = s_extent;
		}
#ifdef ARMSX2_HAS_HEXAGON
		// Both NPU modes need a CPU-visible boundary before GenerateInto. The game
		// submission and prefix use the same graphics queue. The image barriers
		// above order the copy. Leave render_finished for the final submission
		// (or regular present on failure), and return the real image to PRESENT
		// before a prefix can execute. No extra swapchain image acquired yet.
		const bool split = s_frame_gen->NeedsMotion();
		if (split)
		{
			if (!game_res)
				TransitionImage(slot.cmd, real_image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
					VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_MEMORY_READ_BIT);
			auto abandon = [] {
				s_restart = true;
				NoteFramesDisplayed(1, 0);
				return false;
			};
			if (vkEndCommandBuffer(slot.cmd) != VK_SUCCESS ||
				vkResetFences(s_vk_device, 1, &slot.fence) != VK_SUCCESS)
				return abandon();
			VkSubmitInfo pre{VK_STRUCTURE_TYPE_SUBMIT_INFO};
			pre.commandBufferCount = 1;
			pre.pCommandBuffers = &slot.cmd;
			slot.submitted = vkQueueSubmit(GSDeviceVK::GetInstance()->GetGraphicsQueue(), 1, &pre, slot.fence) == VK_SUCCESS;
			if (!slot.submitted ||
				vkWaitForFences(s_vk_device, 1, &slot.fence, VK_TRUE, 200000000ULL) != VK_SUCCESS ||
				vkResetCommandBuffer(slot.cmd, 0) != VK_SUCCESS ||
				vkBeginCommandBuffer(slot.cmd, &begin) != VK_SUCCESS)
				return abandon();
			// A full, pre-rotated screen is also in swapchain coordinates.
			// That capture excludes the overlay, so draw it on the delayed real
			// image as well as on the generated image.
			const bool screen = game_res && s_full_screen_capture && !shade &&
				s_capture_extent.width == s_extent.width && s_capture_extent.height == s_extent.height;
			const auto fb = screen && !s_overlay_draws.empty() && LsfgNpu::RequestedMode() >= 3 ?
				swap_chain->GetTexture(real_index)->GetFramebuffer(false) : VK_NULL_HANDLE;
			const bool delayable = !game_res || (screen && (s_overlay_draws.empty() || fb));
			s_frame_gen->FinishMotion(slot.cmd, delayable ? real_image : VK_NULL_HANDLE);
			if (fb && LsfgNpu::DelayedReal())
			{
				TransitionImage(slot.cmd, real_image, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
					VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT,
					VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
				DrawOverlay(slot.cmd, fb, slot);
				TransitionImage(slot.cmd, real_image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
					VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_MEMORY_READ_BIT);
			}
		}
#else
		constexpr bool split = false;
#endif
		s_last_run_game = game_res;
		s_fp16_active.store(s_frame_gen->UsingFp16(), std::memory_order_relaxed);

		// Frame generation turned itself off: its shaders could not be loaded or built. Say why, once,
		// on the overlay and in the log, and let the settings screen report it as a failure.
		if (s_frame_gen->IsUnavailable() && !s_no_shaders.load(std::memory_order_relaxed))
		{
			const char* why = s_frame_gen->UnavailableReason();
			Console.Error("LSFG: frame generation turned off: %s.", why);
			{
				std::unique_lock lock(s_failure_mutex);
				s_failure_reason = why;
			}
			s_no_shaders.store(true, std::memory_order_relaxed);
			s_init_failed.store(true, std::memory_order_relaxed);
		}

		// ★ The budget is what Vulkan allows us to HOLD, not the image count. Using
		// GetImageCount() - 1 here is what crashed the driver: with min=3 and 3 images the real
		// budget is zero, and acquiring anyway is undefined behaviour rather than a failed call.
		const size_t acquire_budget = swap_chain->GetExtraAcquirableImages();
		const size_t per_frame_images = std::max<u32>(s_multiplier, 2u) - 1u;
		static constexpr u64 kGeneratedAcquireTimeoutNs = 50ull * 1000 * 1000;
		// Even a fixed multiplier cannot add a visible picture when the game fills the display.
		const size_t wanted = s_frame_gen->WantedGenerations(
			GameFillsDisplay() ? 0 : std::min<size_t>(s_multiplier - 1u, acquire_budget));
		const size_t available = s_frame_gen->GeneratedFrameCount();
		const size_t generations = std::min(wanted, available);

		// 2. Acquire a swap chain image per generated frame and record its generation pass. The
		//    acquires happen BEFORE the single submit below because that submit has to wait on
		//    every acquire semaphore at once.
		u32 acquired_index[VideoCore::FrameGen::MAX_GENERATIONS] = {};
		size_t acquired = 0;
		for (size_t i = 0; i < generations && i < acquire_budget && i < VideoCore::FrameGen::MAX_GENERATIONS; i++)
		{
			VkFence& image_ready = slot.acquire_fences[i];
			const VkFenceCreateInfo fence_ci = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, nullptr, 0};
			if (image_ready == VK_NULL_HANDLE && vkCreateFence(s_vk_device, &fence_ci, nullptr, &image_ready) != VK_SUCCESS)
			{
				image_ready = VK_NULL_HANDLE;
				break;
			}

			// ★ Bounded, but NOT zero. A zero timeout looks right — an interpolated frame is a
			// bonus, so why stall for one — and it silently disables the entire feature: under
			// FIFO the presentation engine hands an image back at a vblank, so at steady state
			// nothing is EVER free instantly, every acquire returns VK_NOT_READY, and every
			// generated frame is dropped. Observed exactly that on an Adreno 740. Waiting for a
			// display slot IS the mechanism: presenting two frames per rendered frame means
			// waiting for the second slot.
			u32 image_index = 0;
			const VkResult acq = vkAcquireNextImageKHR(s_vk_device, swap_chain->GetSwapChain(),
				kGeneratedAcquireTimeoutNs, VK_NULL_HANDLE, image_ready, &image_index);
			if (acq != VK_SUCCESS && acq != VK_SUBOPTIMAL_KHR)
				break; // nothing free, out of date, or lost — still present the real frame
			if (image_index >= swap_chain->GetImageCount())
				break;

			// Block until the image is genuinely ours before recording anything that touches it.
			// This is what the semaphore wait in the submit used to do.
			if (vkWaitForFences(s_vk_device, 1, &image_ready, VK_TRUE, kGeneratedAcquireTimeoutNs) != VK_SUCCESS)
			{
				// The image is given up. It may still signal this fence, so the next one gets a new fence.
				vkDestroyFence(s_vk_device, image_ready, nullptr);
				image_ready = VK_NULL_HANDLE;
				GSDeviceVK::GetInstance()->RequestSwapChainRebuild();
				break;
			}
			vkResetFences(s_vk_device, 1, &image_ready);

			GenImage& gen = s_gen_images[slot_index * per_frame_images + i];
			// Generate into OUR image, not the swap chain's — see the note on s_gen_images.
			s_frame_gen->GenerateInto(*s_device, cmdbuf, *gen.image, gen.view, i, slot_index);
			// The pass leaves our image in GENERAL. Copy it into the acquired swap chain image,
			// then hand that back to the presentation engine.
			VkImage dst = swap_chain->GetImage(image_index);
			TransitionImage(slot.cmd, *gen.image, VK_IMAGE_LAYOUT_GENERAL,
				VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
			TransitionImage(slot.cmd, dst, VK_IMAGE_LAYOUT_UNDEFINED,
				VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT);

			// The shader chain, on the generated frame as on the real one (#1191). The images are
			// reused for each generated frame of the slot; the barriers wait for all earlier work.
			bool shaded = false;
			if (shade)
			{
				TransitionImage(slot.cmd, *slot.shade_in, VK_IMAGE_LAYOUT_UNDEFINED,
					VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT);
				// At the size the real frame went into the chain (smaller below 100% Shader Resolution),
				// shrunk the way GSDevice::ApplyShaderChain shrinks it: bilinear.
				const bool same_size = s_shade_in_extent.width == s_capture_extent.width &&
					s_shade_in_extent.height == s_capture_extent.height;
				if (same_size)
				{
					VkImageCopy region = {};
					region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
					region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
					region.extent = {s_capture_extent.width, s_capture_extent.height, 1};
					vkCmdCopyImage(slot.cmd, *gen.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, *slot.shade_in,
						VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
				}
				else
				{
					VkImageBlit blit = {};
					blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
					blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
					blit.srcOffsets[1] = {static_cast<s32>(s_capture_extent.width), static_cast<s32>(s_capture_extent.height), 1};
					blit.dstOffsets[1] = {static_cast<s32>(s_shade_in_extent.width), static_cast<s32>(s_shade_in_extent.height), 1};
					vkCmdBlitImage(slot.cmd, *gen.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, *slot.shade_in,
						VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);
				}
				TransitionImage(slot.cmd, *slot.shade_in, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
					VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
				TransitionImage(slot.cmd, *slot.shade_out, VK_IMAGE_LAYOUT_UNDEFINED,
					VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, 0, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
				shaded = GSDeviceVK::GetInstance()->ShadeGeneratedFrame(slot.cmd, *slot.shade_in, s_format,
					s_shade_in_extent.width, s_shade_in_extent.height, *slot.shade_out, s_format,
					s_shade_extent.width, s_shade_extent.height);
				TransitionImage(slot.cmd, *slot.shade_out, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
					VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
			}

			bool turned = false;
			if (game_res && s_capture_turned)
			{
				// A turned present: drawn turned, as the real frame was.
				const s32 rect[4] = {
					shaded ? static_cast<s32>(std::lround(s_shade_src[0])) : 0,
					shaded ? static_cast<s32>(std::lround(s_shade_src[1])) : 0,
					shaded ? static_cast<s32>(std::lround(s_shade_src[2])) : static_cast<s32>(s_capture_extent.width),
					shaded ? static_cast<s32>(std::lround(s_shade_src[3])) : static_cast<s32>(s_capture_extent.height),
				};
				s32 clamped[4] = {rect[0], rect[1], rect[2], rect[3]};
				const VkExtent2D lim = shaded ? s_shade_extent : s_capture_extent;
				clamped[0] = std::clamp<s32>(clamped[0], 0, static_cast<s32>(lim.width));
				clamped[2] = std::clamp<s32>(clamped[2], 0, static_cast<s32>(lim.width));
				clamped[1] = std::clamp<s32>(clamped[1], 0, static_cast<s32>(lim.height));
				clamped[3] = std::clamp<s32>(clamped[3], 0, static_cast<s32>(lim.height));
				turned = DrawTurned(slot, shaded ? *slot.shade_out : *gen.image, clamped, dst,
					swap_chain->GetTexture(image_index)->GetFramebuffer(false));
			}
			if (turned)
			{
				// Already on screen, drawn turned above.
			}
			else if (game_res)
			{
				// Generated at the game's size: blit it into the rectangle the real frame went to, on
				// black where the frame doesn't reach (the acquired image holds whatever it last showed).
				const auto edge = [](float v, u32 limit) {
					return static_cast<s32>(std::clamp<long>(std::lround(v), 0, static_cast<long>(limit)));
				};
				const s32 x0 = edge(s_draw_rect[0], s_extent.width), y0 = edge(s_draw_rect[1], s_extent.height);
				const s32 x1 = edge(s_draw_rect[2], s_extent.width), y1 = edge(s_draw_rect[3], s_extent.height);
				if (x0 > 0 || y0 > 0 || x1 < static_cast<s32>(s_extent.width) || y1 < static_cast<s32>(s_extent.height))
				{
					const VkClearColorValue black = {};
					const VkImageSubresourceRange range = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
					vkCmdClearColorImage(slot.cmd, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &range);
					TransitionImage(slot.cmd, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
						VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
				}
				if (x1 > x0 && y1 > y0)
				{
					VkImageBlit blit = {};
					blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
					blit.srcOffsets[1] = {static_cast<s32>(s_capture_extent.width), static_cast<s32>(s_capture_extent.height), 1};
					if (shaded)
					{
						// The part of the chain's output the present showed of the real frame.
						blit.srcOffsets[0] = {edge(s_shade_src[0], s_shade_extent.width), edge(s_shade_src[1], s_shade_extent.height), 0};
						blit.srcOffsets[1] = {edge(s_shade_src[2], s_shade_extent.width), edge(s_shade_src[3], s_shade_extent.height), 1};
					}
					blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
					blit.dstOffsets[0] = {x0, y0, 0};
					blit.dstOffsets[1] = {x1, y1, 1};
					vkCmdBlitImage(slot.cmd, shaded ? *slot.shade_out : *gen.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst,
						VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, s_draw_linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST);
				}
			}
			else
			{
				VkImageCopy region = {};
				region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
				region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
				region.extent = {s_extent.width, s_extent.height, 1};
				vkCmdCopyImage(slot.cmd, *gen.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst,
					VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
			}

			const VkFramebuffer overlay_fb = (game_res && !s_overlay_draws.empty()) ?
												 swap_chain->GetTexture(image_index)->GetFramebuffer(false) :
												 VK_NULL_HANDLE;
			if (overlay_fb != VK_NULL_HANDLE)
			{
				TransitionImage(slot.cmd, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
					VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT,
					VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
				DrawOverlay(slot.cmd, overlay_fb, slot);
				TransitionImage(slot.cmd, dst, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
					VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_MEMORY_READ_BIT);
			}
			else
			{
				TransitionImage(slot.cmd, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
					VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_MEMORY_READ_BIT);
			}

			acquired_index[acquired++] = image_index;
		}

		// The split path already restored this image in its first submission.
		if (!game_res && !split)
		{
			TransitionImage(slot.cmd, real_image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
				VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_MEMORY_READ_BIT);
		}

		if (s_query_pool != VK_NULL_HANDLE)
			vkCmdWriteTimestamp(slot.cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, s_query_pool, slot_index * 2 + 1);

		// For when the commands above do not run. The passes count on theirs having run, so they are made again,
		// and the images go back to the window with their swap chain. Both happen at the next present.
		const auto commands_lost = [acquired] {
			s_restart = true;
			if (acquired != 0)
				GSDeviceVK::GetInstance()->RequestSwapChainRebuild();
			return false;
		};
		if (vkEndCommandBuffer(slot.cmd) != VK_SUCCESS)
			return commands_lost();

		// 3. Final submit. It waits on the caller's render-finished semaphore plus every acquire,
		//    and signals one semaphore per present that follows — see the note by s_cmd_pool for
		//    why this is not a submit per frame.
		VkSemaphore wait_sems[1 + VideoCore::FrameGen::MAX_GENERATIONS] = {};
		VkPipelineStageFlags wait_stages[1 + VideoCore::FrameGen::MAX_GENERATIONS] = {};
		u32 wait_count = 0;
		wait_sems[wait_count] = render_finished;
		wait_stages[wait_count++] = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;

		const u32 signal_count = static_cast<u32>(acquired) + 1u;
		VkSubmitInfo submit = {};
		submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
		submit.waitSemaphoreCount = wait_count;
		submit.pWaitSemaphores = wait_sems;
		submit.pWaitDstStageMask = wait_stages;
		submit.commandBufferCount = 1;
		submit.pCommandBuffers = &slot.cmd;
		submit.signalSemaphoreCount = signal_count;
		submit.pSignalSemaphores = slot.done_sems.data();

		// The fence is what lets this slot be reused safely N frames from now. It is reset only here: a frame
		// that gave up before this leaves the slot as it was.
		vkResetFences(s_vk_device, 1, &slot.fence);
		const VkResult submitted = vkQueueSubmit(GSDeviceVK::GetInstance()->GetGraphicsQueue(), 1, &submit, slot.fence);
		slot.submitted = submitted == VK_SUCCESS;
		// Nothing to mend on a lost device. GSRenderer opens another one, and it blames frame generation for the
		// loss (NoteDeviceLost) only if that is still active.
		if (submitted == VK_ERROR_DEVICE_LOST)
			return false;
		if (!slot.submitted)
			return commands_lost();
		slot.timed = s_query_pool != VK_NULL_HANDLE;

		s_frame_index++;

		// 4. Generated frames first — they sit between the previous real frame and this one, so
		//    they display first. Presents issued on one queue are processed in call order, which
		//    is what puts them on screen in that order without a semaphore between them.
		Presents& p = s_presents;
		p.queue = present_queue;
		p.swap_chain = swap_chain;
		p.fence = slot.fence;
		p.semaphores = slot.done_sems;
		std::copy_n(acquired_index, acquired, p.images.begin());
		p.images[acquired] = real_index;
		p.count = signal_count;
		p.next = 0;
		p.timed = GSDeviceVK::GetInstance()->GetOptionalExtensions().vk_google_display_timing &&
			vkGetRefreshCycleDurationGOOGLE && vkGetPastPresentationTimingGOOGLE &&
			PaceFrame(*swap_chain, signal_count, p.times.data());
		PresentNext();
		return true;
	}
} // namespace GSLsfg

#endif // ARMSX2_HAS_LSFG
