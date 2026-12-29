// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GS/Renderers/Vulkan/VKLoader.h"
#include "common/Pcsx2Defs.h"

#include <string>

class VKSwapChain;

/// LSFG — Lossless Scaling frame generation, driven from our own Vulkan present path.
///
/// The interpolation (FrameGen/, ported from Eden) is compute passes on the renderer's own VkDevice.
/// PresentWithGeneration records them after the frame's own commands and presents the interpolated
/// frames through the same swap chain, ahead of the real one.
///
/// NOTHING PROPRIETARY IS BUNDLED. The interpolation shaders are read at runtime out of the
/// user's own legitimately purchased Lossless.dll, which they supply through the Storage Access
/// Framework exactly as they supply a PS2 BIOS. Absent that file the feature stays off.
///
/// Every entry point is a no-op when ARMSX2_HAS_LSFG is undefined (every build but the Android
/// ones), so call sites need no #ifdef of their own.
namespace GSLsfg
{
	/// Why frame generation is unavailable, for the UI to explain rather than just grey a row out.
	/// Ordered by how early it is decided; the first failing reason is the one reported.
	enum class Unavailable : u8
	{
		Available = 0,   ///< usable right now
		NotCompiledIn,   ///< not an Android build
		NotVulkan,       ///< the game that runs is on another renderer
		GpuUnsupported,  ///< needs Adreno 7xx or newer, a 6xx on Turnip, or a Mali on malisx2
		NoDll,           ///< the user has not supplied Lossless.dll
		DllUnreadable,   ///< supplied, but not a PE we can read shaders out of
		InitFailed,      ///< the device lacks something, or the DLL has no usable shaders
		DeviceLost,      ///< the GPU was lost while it ran on this GPU and driver (NoteDeviceLost)
	};

	/// Why the feature cannot run, evaluated in the order above, except that DeviceLost is checked
	/// right after GpuUnsupported (it is last so the ordinals the settings screen mirrors stay put).
	/// Safe to call at any time and from any thread; it reads the API of the open device and a cached
	/// capability verdict rather than touching Vulkan.
	Unavailable GetUnavailableReason();

	/// True only when GetUnavailableReason() == Available.
	bool IsAvailable();

	/// One line for the performance overlay, and the only place frame generation ever admits it
	/// is not running. EMPTY ONLY when the user has not enabled it — every other state says
	/// something, because the alternative is the setting being on, no line appearing, and no way
	/// to tell whether it is working, broken, or unsupported on this device.
	///
	/// "LSFG: unavailable" / "failed" / "no shaders" / "starting" / "LSFG: 118.80".
	std::string GetStatusText();

	/// Frame generation is switched on and not working: unavailable, failed, no shaders, or no
	/// display image to spare. The overlay shows its line for this even when the rest of the
	/// overlay is off.
	bool StatusIsProblem();

	/// Record what the Vulkan device that just came up can do. Called once from GSDeviceVK::Create so
	/// the frontend can answer "is this supported" without a device, and so the verdict survives
	/// into the settings screen after the game stops. `gpu_supported` is true for an Adreno 7xx or
	/// newer, an Adreno 6xx on Turnip, and a Mali on malisx2. `device_id` names the GPU and the
	/// driver build; NoteDeviceLost keeps its verdict against it.
	void NoteRendererCapability(bool gpu_supported, std::string device_id);

	/// The GPU was lost while frame generation ran on it. Its compute passes are the likeliest
	/// cause, so it stays off on this device id from now on, also after the app restarts: the id is
	/// written to the cache folder. Another GPU or driver build gets a fresh try. Call before the
	/// device is reopened.
	void NoteDeviceLost();

	/// The user switched frame generation back on: forget NoteDeviceLost's verdict, in memory and
	/// on disk, so the next device tries again. Works with no device, from the settings screen.
	void ForgetDeviceLost();

	/// True when NoteDeviceLost was called for the device id last given to NoteRendererCapability,
	/// in this run or an earlier one.
	bool LostDeviceOnThisGpu();

	/// Absolute path to the user-supplied Lossless.dll, or empty when unset. The frontend copies
	/// the SAF pick into app storage first — the PE is read with ordinary file IO, so a
	/// content:// URI will not do.
	void SetDllPath(std::string path);
	std::string GetDllPath();

	/// Drop the cached structural verdict so the next GetUnavailableReason() re-reads the file.
	/// The importer rewrites the same path on every import, so a path change cannot be the
	/// trigger; the present path must not pay for a re-read it never needs.
	void InvalidateDllVerdict();

	/// Cheap structural check that a file is a PE ARMSX2 could read shaders out of, so the UI can
	/// reject a wrong pick at import time instead of failing later inside a frame. Does not
	/// validate that it IS Lossless Scaling — only that it is a readable PE image.
	bool LooksLikeLosslessDll(const std::string& path);

	/// Whether the DLL at [path] has LSFG 4, which came with Lossless Scaling 3.3. Reads the whole
	/// file, so the settings screen asks once per import, off the main thread. False when frame
	/// generation is not compiled in.
	bool DllHasLsfg4(const std::string& path);

	/// Reads and translates every shader in the DLL at [path], as an import check. Returns the
	/// shader count (0 when the file has no usable shaders), with bit 16 set when LSFG 4 is among
	/// them. Slow; never on the main thread. 0 when frame generation is not compiled in.
	u32 InspectDll(const std::string& path);

	/// Whether a new swap chain should be built for frame generation: FIFO, with its extra images.
	/// Only when it is switched on AND can run, so a GPU it is unavailable on keeps the user's
	/// present mode. Needs NoteRendererCapability for this device to have run.
	bool SwapChainWanted();

	/// Whether a swap chain has to be rebuilt, with frame generation on (`generate`) or off. On, it
	/// needs a present mode that queues (FIFO or FIFO_RELAXED: MAILBOX and IMMEDIATE replace each
	/// generated frame with the real one presented after it) and an image it can acquire on top of
	/// the one being presented. A chain built while frame generation was off can lack both. A chain
	/// built for it that still has no spare image is not rebuilt, because the driver has given all
	/// it will. Off, a chain built for frame generation goes back to the user's present mode.
	///
	/// GSDeviceVK does the rebuild at the start of a present, before it acquires an image. It is
	/// not Initialize's job: see there.
	bool SwapChainNeedsRebuild(
		bool generate, VkPresentModeKHR present_mode, u32 extra_acquirable_images, bool sized_for_frame_generation);

	/// Bring the interpolator up against this swapchain. Idempotent: a second call with the same
	/// swapchain geometry and multiplier is free, and a changed one tears down and rebuilds.
	/// Returns false and leaves the feature disabled on any error — a failure here must never
	/// take the renderer down with it.
	///
	/// It never rebuilds the swap chain, and returns false while SwapChainNeedsRebuild says the
	/// chain needs it.
	bool Initialize(VKSwapChain* swap_chain, u32 multiplier);

	/// Release everything. Safe to call when never initialised. MUST be called before the
	/// swapchain it was initialised against is destroyed.
	void Shutdown();

	/// True while a successful Initialize() is in effect.
	bool IsActive();

	/// Active, and not leaving the generated pictures out for a while because the GPU was behind with them.
	bool IsGenerating();

	/// The GPU was still at the last picture and its generated ones when the next picture was ready to be presented.
	/// When that happens again within a few pictures, generation rests: a generated picture must not make the game's own
	/// ones late. It rests for longer each time it falls behind again soon after.
	void NoteGpuBehind();
	/// The GS thread has to wait for them in the middle of the next picture. A game that reads back waits there for the GPU
	/// anyway, so it counts as the above only when the game runs below full speed.
	void NoteWait();

	/// A present that PresentWithGeneration is not called for, and whether it shows a new picture.
	void NotePlainPresent(bool new_picture);

	/// Present `multiplier - 1` interpolated frames followed by the real one, in place of the
	/// caller's own present, and acquire the next image.
	///
	/// All of them come from one submission, and Android's present waits for the GPU to finish the present before it. So
	/// only the first is made here. The others are held, and the caller makes them with PresentHeld once the GPU is done,
	/// or before its next present at the latest. Each has its time on the screen either way.
	///
	/// `render_finished` is the semaphore the frame's rendering signals; it is consumed here, so
	/// the caller must NOT also wait on it. The swapchain's current image index is read at entry
	/// and used for the final, real present.
	///
	/// Only for a picture the game has just drawn, not for a pause-menu repaint of the previous
	/// one, a blank the GS produced nothing for, a boot screen before any output exists, or a field
	/// that shows the last picture again. Interpolating those invents motion the game never drew, or
	/// none at all, and it costs the same GPU time as a real one.
	///
	/// Returns false if generation could not run this frame, in which case NOTHING was presented
	/// or consumed and the caller must fall through to its ordinary present path.
	bool PresentWithGeneration(VkQueue present_queue, VKSwapChain* swap_chain, VkSemaphore render_finished);

	/// Presents of the last PresentWithGeneration are held.
	bool IsPresentHeld();
	/// Whether the GPU has finished the pictures of the held presents, or does within wait_ns.
	bool IsHeldPresentDone(u64 wait_ns);
	/// Makes the held presents, and acquires the next image.
	void PresentHeld();
	/// For a present that takes the place of the held real picture, with the image that one is in: the semaphore to wait for
	/// before drawing into it, and then the present's time on the screen (0 for none). ReplaceHeldPresent makes the held
	/// presents of generated pictures, which come first.
	const VkSemaphore* GetHeldSemaphorePtr();
	VkPresentTimeGOOGLE ReplaceHeldPresent();

	/// The game's own frame, before it was scaled to the screen, and how the present drew it.
	struct GameFrame
	{
		VkImage image = VK_NULL_HANDLE; ///< in TRANSFER_SRC_OPTIMAL (the caller transitions it)
		s32 src[4] = {};                ///< the visible area in it: left, top, right, bottom
		float draw[4] = {};             ///< where the present drew it, in swap chain pixels
		bool linear = false;            ///< the present's filter: bilinear, else nearest
		/// The RetroArch shader chain ran on [image] before the present. Each generated frame then
		/// goes through the chain too, at [shade_size], and [shade_src] of the result is drawn to
		/// [draw]: the generated frames get their scanlines and masks drawn fresh, as the real one
		/// did, instead of interpolated.
		bool shade = false;
		u32 shade_size[2] = {};
		/// The size the chain reads its input at. Below 100% Shader Resolution the real frame is
		/// shrunk to this before the chain; a generated frame must be too. Presets size their passes
		/// from the input, so a different size each call makes them rebuild those passes and treat
		/// the frame as a resolution switch (koko-aio blanks the picture for it).
		u32 shade_in_size[2] = {};
		float shade_src[4] = {}; ///< left, top, right, bottom, in the chain's output
		/// The size the game drew at, for the automatic motion detail, when [image] is not the game's
		/// own (the finished screen, taken before the overlay); zero when it is.
		u32 guest[2] = {};
	};

	/// Frame generation on the game's own image rather than the finished screen: copies [frame]
	/// into frame generation's input, shrunk to fit the screen but never grown, and
	/// PresentWithGeneration then puts each generated frame on screen with the same scaled blit
	/// the real frame got. Record into [cmd], the frame's own command buffer: read from frame
	/// generation's later submission, the copy would not be ordered against the GS drawing into the
	/// texture again next frame. Pass null [frame] when the present is more than that one blit;
	/// PresentWithGeneration then works on the finished screen.
	/// Call AFTER Initialize/Shutdown for the frame, which may replace the image it copies into.
	void CaptureGameFrame(VkCommandBuffer cmd, const GameFrame* frame);
} // namespace GSLsfg
