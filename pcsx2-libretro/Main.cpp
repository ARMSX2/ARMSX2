// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// pcsx2-libretro — libretro core frontend (armsx2_libretro).
//
// Milestone 1 scaffold: the core builds as a shared library, exposes the
// libretro v1 API, and boots the VM headlessly (GS renderer forced to Null,
// no host display surface). retro_run() presents a placeholder XRGB8888
// framebuffer while the emulated machine free-runs on a dedicated CPU
// thread — the same CPU-thread state machine the SDL frontend uses.
//
// Next milestones (mirrors the proven lrps2-libretro architecture):
//  M2: Vulkan HW render via retro_hw_render_context_negotiation_interface
//      (vkCreateInstance/Device wrapped so GSDeviceVK's own init receives the
//      frontend-negotiated instance/device), frame handoff via set_image.
//  M3: retro_run frame pacing (block until MTGS presents exactly one frame),
//      audio batching, libretro input -> Pad, core options -> settings.
//  M4: save states over retro_serialize, disk control, memcard-per-content.

#include <algorithm>
#include <atomic>
#include <cmath>
#include <chrono>
#include <condition_variable>
#include <cstdarg>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <vector>

#include "libretro.h"

// libretro_vulkan.h pulls in vulkan.h, which only declares a platform's surface
// types when that platform's VK_USE_PLATFORM_* macro is already defined. The
// header guard then locks the result in, so whichever of the two headers lands
// first decides what the whole translation unit gets: include libretro_vulkan.h
// first and the Metal, Xlib and Wayland sections are skipped for good, and
// VKEntryPoints.inl loses PFN_vkCreateMetalSurfaceEXT / the Xlib and Wayland
// entry points with it. VKLoader.h is the header that sets all five platform
// macros (and cleans up the Xlib ones afterwards), so it has to come first.
#ifdef ENABLE_VULKAN
#include "pcsx2/GS/Renderers/Vulkan/VKLoader.h"
#include "libretro_vulkan.h"
#endif

#include "fmt/format.h"

#include "common/Assertions.h"
#include "common/Console.h"
#include "common/CrashHandler.h"
#include "common/Error.h"
#include "common/FileSystem.h"
#include "common/MemorySettingsInterface.h"
#include "common/Path.h"
#include "common/ProgressCallback.h"
#include "common/SmallString.h"
#include "common/StringUtil.h"
#include "common/Threading.h"
#include "common/HostVFS.h"

#include "pcsx2/PrecompiledHeader.h"

#include "pcsx2/Achievements.h"
#include "pcsx2/CDVD/CDVDcommon.h"
#include "pcsx2/GS.h"
#include "pcsx2/GS/Renderers/Common/LibretroHandoff.h"
#ifdef ENABLE_VULKAN
#include "pcsx2/GS/Renderers/Vulkan/GSDeviceVK.h"
#include "pcsx2/GS/Renderers/Vulkan/VKLibretro.h"
#endif
#ifdef ENABLE_OPENGL
#include "pcsx2/GS/Renderers/OpenGL/GLLibretro.h"
#endif
#include "pcsx2/GameList.h"
#include "pcsx2/Host.h"
#include "pcsx2/IopThread/OwnerAsserts.h"
#include "pcsx2/INISettingsInterface.h"
#include "pcsx2/ImGui/FullscreenUI.h"
#include "pcsx2/ImGui/ImGuiFullscreen.h"
#include "pcsx2/ImGui/ImGuiManager.h"
#include "pcsx2/Input/InputManager.h"
#include "pcsx2/MTGS.h"
#include "pcsx2/MTVU.h"
#include "pcsx2/PerformanceMetrics.h"
#include "pcsx2/SaveState.h"
#include "pcsx2/Memory.h"
#include "pcsx2/SIO/Pad/Pad.h"
#include "pcsx2/SIO/Pad/PadBase.h"
#include "pcsx2/SIO/Pad/PadDualshock2.h"
#include "pcsx2/SPU2/spu2.h"
#include "pcsx2/USB/usb-eyetoy/cam-libretro.h"
#include "pcsx2/Host/AudioStream.h"
#include "pcsx2/VMManager.h"

#include "svnrev.h"

//////////////////////////////////////////////////////////////////////////
// libretro callbacks + core state
//////////////////////////////////////////////////////////////////////////

static retro_environment_t environ_cb;
static retro_video_refresh_t video_cb;
static retro_audio_sample_t audio_sample_cb;
static retro_audio_sample_batch_t audio_batch_cb;
static retro_input_poll_t input_poll_cb;
static retro_input_state_t input_state_cb;
static retro_log_printf_t log_cb;
static retro_set_rumble_state_t rumble_cb;

// Libretro ports in pcee2's order: 1A, 1B-1D (tap in port 1), 2A, 2B-2D (tap in port 2).
static constexpr u8 kNoPort = 0xFF;
static unsigned s_multitap = 0; // bit 0: port 1, bit 1: port 2
static u8 s_lr_pad[Pad::NUM_CONTROLLER_PORTS]; // libretro port -> pad
static unsigned s_lr_count = 0;
static std::atomic<u8> s_pad_lr[Pad::NUM_CONTROLLER_PORTS];

static void BuildPadMap()
{
	unsigned n = 0;
	s_lr_pad[n++] = 0; // 1A
	if (s_multitap & 1)
	{
		s_lr_pad[n++] = 2; // 1B
		s_lr_pad[n++] = 3; // 1C
		s_lr_pad[n++] = 4; // 1D
	}
	s_lr_pad[n++] = 1; // 2A
	if (s_multitap & 2)
	{
		s_lr_pad[n++] = 5; // 2B
		s_lr_pad[n++] = 6; // 2C
		s_lr_pad[n++] = 7; // 2D
	}
	s_lr_count = n;
	for (unsigned i = n; i < Pad::NUM_CONTROLLER_PORTS; i++)
		s_lr_pad[i] = kNoPort;
	for (unsigned i = 0; i < Pad::NUM_CONTROLLER_PORTS; i++)
		s_pad_lr[i].store(kNoPort, std::memory_order_relaxed);
	for (unsigned l = 0; l < n; l++)
		s_pad_lr[s_lr_pad[l]].store(static_cast<u8>(l), std::memory_order_relaxed);
}

namespace LibretroCore
{
	static bool InitializeConfig();
	static void CPUThreadMain(VMBootParameters initial_params);
	static void DrainCPUThreadQueue();
	static void WaitForGLContext();
	static bool IsGLContextLost();

	// Placeholder frame while there is no real presentation path (M2).
	static constexpr u32 kFrameWidth = 640;
	static constexpr u32 kFrameHeight = 448;
	static std::vector<u32> s_frame_buffer;

	static std::string s_content_path;
	static std::thread s_cpu_thread;
	static std::atomic<bool> s_vm_thread_running{false};
	// Why the CPU thread ended by itself, for the player. Empty when the game ended without a fault. Written by the CPU
	// thread before it clears s_vm_thread_running.
	static std::string s_end_reason;
	static bool s_end_reported = false;

	// M2 Vulkan HW-render state. The CPU thread parks the initial boot until
	// the frontend has (a) negotiated the shared VkDevice (create_device,
	// which opens MTGS/GSDeviceVK from the frontend thread) and (b) fired
	// context_reset (making the retro_hw_render_interface_vulkan available).
	static bool s_hw_render_vulkan = false;
	// The GL alternative to it. No device negotiation to wait on here - the
	// frontend makes a context current and fires context_reset - but the boot
	// has to park on that reset all the same, since GSDeviceOGL cannot open
	// before there is a context to open against.
	static bool s_hw_render_gl = false;
	enum class CPUThreadStart
	{
		Pending,
		Ready,
		Failed,
	};
	static std::atomic<CPUThreadStart> s_cpu_thread_start{CPUThreadStart::Pending};
	static std::atomic<bool> s_context_ready{false};
	// The CPU thread is in WaitForGLContext() with the GS closed. Under s_cpu_queue_lock, as the changes of
	// s_context_ready are with GL.
	static bool s_waits_for_gl_context = false;
} // namespace LibretroCore

// Settings persistence (INI under the frontend's system directory).
static std::unique_ptr<INISettingsInterface> s_base_settings;
static std::unique_ptr<INISettingsInterface> s_secrets_settings;

static std::atomic<bool> s_shutdown_requested{false};

// Pending CPU-thread callbacks queued by Host::RunOnCPUThread (same
// mechanism as the SDL frontend; drained by Host::PumpMessagesOnCPUThread
// every vsync).
static std::mutex s_cpu_queue_lock;
static std::deque<std::function<void()>> s_cpu_queue;
static std::condition_variable s_cpu_queue_cv;
static std::atomic<std::thread::id> s_cpu_thread_id{};

static void FallbackLog(enum retro_log_level level, const char* fmt, ...)
{
	va_list va;
	va_start(va, fmt);
	std::vfprintf(stderr, fmt, va);
	va_end(va);
}

//////////////////////////////////////////////////////////////////////////
// Settings + lifecycle
//////////////////////////////////////////////////////////////////////////

bool LibretroCore::InitializeConfig()
{
	// Everything (resources, bios, memcards, cache, ini) lives under
	// <retro system dir>/pcsx2 so the core is self-contained and shares BIOS
	// files with other PS2 cores' conventions.
	const char* system_base = nullptr;
	if (!environ_cb(RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY, &system_base) || !system_base)
	{
		log_cb(RETRO_LOG_ERROR, "No system directory from frontend.\n");
		return false;
	}

	EmuFolders::AppRoot = Path::Combine(system_base, "pcsx2");
	EmuFolders::Resources = Path::Combine(EmuFolders::AppRoot, "resources");
	EmuFolders::DataRoot = EmuFolders::AppRoot;
	// Normally derived inside SetDataDirectory(), which the libretro path
	// bypasses (the frontend dictates the root) -- set it explicitly or the
	// INI lands in the process cwd.
	EmuFolders::Settings = Path::Combine(EmuFolders::DataRoot, "inis");
	FileSystem::EnsureDirectoryExists(EmuFolders::DataRoot.c_str(), false);
	FileSystem::EnsureDirectoryExists(EmuFolders::Settings.c_str(), false);

	CrashHandler::SetWriteDirectory(EmuFolders::DataRoot);

	const char* hw_check_error = nullptr;
	if (!VMManager::PerformEarlyHardwareChecks(&hw_check_error))
	{
		log_cb(RETRO_LOG_ERROR, "Early hardware check failed: %s\n",
			hw_check_error ? hw_check_error : "unknown");
		return false;
	}

	// OSD / ImGui font (required by ImGuiManager even when nothing draws).
	{
		const std::string roboto_path =
			EmuFolders::GetOverridableResourcePath("fonts" FS_OSPATH_SEPARATOR_STR "Roboto-Regular.ttf");
		const auto roboto_data = FileSystem::MapBinaryFileForRead(roboto_path.c_str());
		if (!roboto_data.empty())
		{
			std::vector<ImGuiManager::FontInfo> fonts;
			ImGuiManager::FontInfo fi{};
			fi.data = roboto_data;
			fonts.push_back(fi);
			ImGuiManager::SetFonts(std::move(fonts));
		}
		else
		{
			log_cb(RETRO_LOG_WARN, "Missing font resource '%s' (OSD disabled).\n", roboto_path.c_str());
		}
	}

	const std::string ini_path = Path::Combine(EmuFolders::Settings, "armsx2-libretro.ini");
	const bool ini_exists = FileSystem::FileExists(ini_path.c_str());

	s_base_settings = std::make_unique<INISettingsInterface>(ini_path);
	Host::Internal::SetBaseSettingsLayer(s_base_settings.get());

	if (!ini_exists || !s_base_settings->Load() || !VMManager::Internal::CheckSettingsVersion())
		VMManager::SetDefaultSettings(*s_base_settings, true, true, true, true, true);

	const std::string secrets_path = Path::Combine(EmuFolders::Settings, "secrets.ini");
	s_secrets_settings = std::make_unique<INISettingsInterface>(secrets_path);
	Host::Internal::SetSecretsSettingsLayer(s_secrets_settings.get());
	s_secrets_settings->Load();

	// Libretro-core overrides: the shared-context Vulkan renderer, and SDL
	// input/audio replaced by the libretro paths.
	{
		auto lock = Host::GetSettingsLock();
		s_base_settings->SetIntValue("EmuCore/GS", "Renderer",
			static_cast<int>(GSRendererType::VK));
		s_base_settings->SetBoolValue("InputSources", "SDL", false);
		// Audio goes out through retro_run pulling the stream ring; the Null
		// backend keeps SPU2 mixing into the ring with no device thread.
		s_base_settings->SetStringValue("SPU2/Output", "Backend", "Null");
		// Pad::LoadConfig keeps tap slots disconnected while the tap is off.
		for (u32 i = 0; i < Pad::NUM_CONTROLLER_PORTS; i++)
			s_base_settings->SetStringValue(Pad::GetConfigSection(i).c_str(), "Type", "DualShock2");
	}

	Error save_error;
	if (!s_base_settings->Save(&save_error))
		Console.ErrorFmt("Failed to save config: {}", save_error.GetDescription());

	VMManager::Internal::LoadStartupSettings();
	return true;
}

//////////////////////////////////////////////////////////////////////////
// Host:: callbacks (adapted from pcsx2-sdl; libretro has no windowing,
// no clipboard, no native file picker)
//////////////////////////////////////////////////////////////////////////

void Host::CommitBaseSettingChanges()
{
	auto lock = Host::GetSettingsLock();
	if (!s_base_settings)
		return;
	Error err;
	if (!s_base_settings->Save(&err))
		Console.ErrorFmt("Failed to save settings: {}", err.GetDescription());
}

void Host::LoadSettings(SettingsInterface& si, std::unique_lock<std::mutex>& lock)
{
}

void Host::CheckForSettingsChanges(const Pcsx2Config& old_config)
{
}

bool Host::RequestResetSettings(bool folders, bool core, bool controllers, bool hotkeys, bool ui)
{
	return false;
}

void Host::SetDefaultUISettings(SettingsInterface& si)
{
	si.SetBoolValue("UI", "StartBigPictureMode", false);
}

bool Host::LocaleCircleConfirm()
{
	return false;
}

std::unique_ptr<ProgressCallback> Host::CreateHostProgressCallback()
{
	return ProgressCallback::CreateNullProgressCallback();
}

void Host::ReportInfoAsync(const std::string_view title, const std::string_view message)
{
	if (!title.empty() && !message.empty())
		INFO_LOG("{}: {}", title, message);
	else if (!message.empty())
		INFO_LOG("{}", message);
}

void Host::ReportErrorAsync(const std::string_view title, const std::string_view message)
{
	if (!title.empty() && !message.empty())
		ERROR_LOG("{}: {}", title, message);
	else if (!message.empty())
		ERROR_LOG("{}", message);
}

void Host::OpenURL(const std::string_view url)
{
}

bool Host::CopyTextToClipboard(const std::string_view text)
{
	return false;
}

std::string Host::GetTextFromClipboard()
{
	return std::string();
}

void Host::BeginTextInput()
{
}

void Host::EndTextInput()
{
}

static std::optional<WindowInfo> BuildLibretroWindowInfo()
{
	// M1: no surface at all — the Null renderer is the only allowed provider.
	// M2 will return a WindowInfo describing the negotiated Vulkan context.
	WindowInfo wi;
	wi.type = WindowInfo::Type::Surfaceless;
	wi.surface_width = LibretroCore::kFrameWidth;
	wi.surface_height = LibretroCore::kFrameHeight;
	wi.surface_scale = 1.0f;
	return wi;
}

std::optional<WindowInfo> Host::GetTopLevelWindowInfo()
{
	return BuildLibretroWindowInfo();
}

void Host::OnInputDeviceConnected(const std::string_view identifier, const std::string_view device_name)
{
}

void Host::OnInputDeviceDisconnected(const InputBindingKey key, const std::string_view identifier)
{
}

void Host::SetMouseMode(bool relative_mode, bool hide_cursor)
{
}

void Host::SetMouseLock(bool state)
{
}

void Host::SetPadVibration(u32 pad_index, float large_or_single_motor_intensity, float small_motor_intensity)
{
	if (!rumble_cb || pad_index >= Pad::NUM_CONTROLLER_PORTS)
		return;
	const u8 lr_port = s_pad_lr[pad_index].load(std::memory_order_relaxed);
	if (lr_port == kNoPort)
		return;

	// Deduped because the pad re-sends its vibration state on every poll the game
	// makes, not only when it changes, and set_rumble_state reaches the frontend's
	// input driver. InputManager cannot do this for us: its own dedup lives in the
	// per-motor bindings, and the core has none of those.
	static float s_last[Pad::NUM_CONTROLLER_PORTS][2] = {};
	if (s_last[pad_index][0] == large_or_single_motor_intensity &&
		s_last[pad_index][1] == small_motor_intensity)
	{
		return;
	}

	s_last[pad_index][0] = large_or_single_motor_intensity;
	s_last[pad_index][1] = small_motor_intensity;

	// Clamped rather than trusted: the scale is the full u16 range, so a stray
	// intensity above 1 would wrap to a near-zero strength instead of saturating.
	const auto to_strength = [](float intensity) -> u16 {
		return static_cast<u16>(std::clamp(intensity, 0.0f, 1.0f) * 65535.0f + 0.5f);
	};

	// STRONG is the large (low-frequency) motor, WEAK the small one - the same
	// order this function takes them in.
	rumble_cb(lr_port, RETRO_RUMBLE_STRONG, to_strength(large_or_single_motor_intensity));
	rumble_cb(lr_port, RETRO_RUMBLE_WEAK, to_strength(small_motor_intensity));
}

std::optional<WindowInfo> Host::AcquireRenderWindow(bool recreate_window)
{
	return BuildLibretroWindowInfo();
}

void Host::ReleaseRenderWindow()
{
}

void Host::BeginPresentFrame()
{
}

void Host::RequestResizeHostDisplay(s32 width, s32 height)
{
}

void Host::OnVMStarting()
{
}

void Host::OnVMStarted()
{
}

void Host::OnVMDestroyed()
{
}

void Host::OnVMPaused()
{
}

void Host::OnVMResumed()
{
}

void Host::OnGameChanged(const std::string& title, const std::string& elf_override, const std::string& disc_path,
	const std::string& disc_serial, u32 disc_crc, u32 current_crc)
{
	if (!title.empty())
		INFO_LOG("Game changed: {} (serial {}, CRC {:08X})", title, disc_serial, current_crc);
}

void Host::OnPerformanceMetricsUpdated()
{
}

void Host::OnSaveStateLoading(const std::string_view filename)
{
}

void Host::OnSaveStateLoaded(const std::string_view filename, bool was_successful)
{
}

void Host::OnSaveStateSaving(const std::string_view filename)
{
}

void Host::OnSaveStateSaved(const std::string_view filename)
{
}

void LibretroCore::DrainCPUThreadQueue()
{
	for (;;)
	{
		std::function<void()> fn;
		{
			std::lock_guard<std::mutex> lock(s_cpu_queue_lock);
			if (s_cpu_queue.empty())
				return;
			fn = std::move(s_cpu_queue.front());
			s_cpu_queue.pop_front();
		}
		fn();
	}
}

void Host::PumpMessagesOnCPUThread()
{
	if (s_shutdown_requested.load(std::memory_order_acquire) && VMManager::HasValidVM())
		VMManager::SetState(VMState::Stopping);
	else if (LibretroCore::IsGLContextLost() && VMManager::GetState() == VMState::Running)
		VMManager::SetState(VMState::Paused); // back to CPUThreadMain, which closes the GS

	LibretroCore::DrainCPUThreadQueue();
}

void Host::RunOnCPUThread(std::function<void()> function, bool block)
{
	BLOCKING_HOST_CALL_ASSERT(block);
	if (block)
	{
		if (s_cpu_thread_id.load(std::memory_order_acquire) == std::this_thread::get_id())
		{
			function();
			return;
		}

		auto task = std::make_shared<std::packaged_task<void()>>(std::move(function));
		const std::future<void> done = task->get_future();
		{
			std::lock_guard<std::mutex> lock(s_cpu_queue_lock);
			if (!LibretroCore::s_vm_thread_running.load(std::memory_order_acquire))
				return;
			s_cpu_queue.emplace_back([task = std::move(task)]() { (*task)(); });
		}
		s_cpu_queue_cv.notify_all();
		// Over too when the CPU thread ends and drops what is still queued.
		done.wait();
		return;
	}

	{
		std::lock_guard<std::mutex> lock(s_cpu_queue_lock);
		s_cpu_queue.emplace_back(std::move(function));
	}
	s_cpu_queue_cv.notify_all();
}

void Host::RunOnGSThread(std::function<void()> function)
{
	MTGS::RunOnGSThread(std::move(function));
}

void Host::RefreshGameListAsync(bool invalidate_cache)
{
	// The frontend owns the game list.
}

void Host::CancelGameListRefresh()
{
}

bool Host::IsFullscreen()
{
	return true;
}

void Host::SetFullscreen(bool enabled)
{
}

void Host::RequestExitApplication(bool allow_confirm)
{
	s_shutdown_requested.store(true, std::memory_order_release);
	if (VMManager::HasValidVM())
		VMManager::SetState(VMState::Stopping);
}

void Host::RequestExitBigPicture()
{
}

void Host::RequestVMShutdown(bool allow_confirm, bool allow_save_state, bool default_save_state)
{
	VMManager::SetState(VMState::Stopping);
}

void Host::OnAchievementsLoginSuccess(const char* username, u32 points, u32 sc_points, u32 unread_messages)
{
}

void Host::OnAchievementsLoginRequested(Achievements::LoginRequestReason reason)
{
}

void Host::OnAchievementsHardcoreModeChanged(bool enabled)
{
}

bool Host::HasNativeAchievementNotifications() { return false; }
void Host::OnAchievementNotification(const char*, float, const char*, const char*, const char*) {}
void Host::OnAchievementIndicatorsChanged() {}

void Host::OnAchievementsRefreshed()
{
}

void Host::OnCoverDownloaderOpenRequested()
{
}

void Host::OnCreateMemoryCardOpenRequested()
{
}

bool Host::InBatchMode()
{
	return true;
}

bool Host::InNoGUIMode()
{
	return true;
}

bool Host::ShouldPreferHostFileSelector()
{
	return false;
}

void Host::OpenHostFileSelectorAsync(std::string_view title, bool select_directory, FileSelectorCallback callback,
	FileSelectorFilters filters, std::string_view initial_directory)
{
	callback(std::string());
}

int Host::LocaleSensitiveCompare(std::string_view lhs, std::string_view rhs)
{
	const int res = std::strncmp(lhs.data(), rhs.data(), std::min(lhs.size(), rhs.size()));
	if (res != 0)
		return res;
	return lhs.size() > rhs.size() ? 1 : (lhs.size() < rhs.size() ? -1 : 0);
}

s32 Host::Internal::GetTranslatedStringImpl(
	const std::string_view context, const std::string_view msg, char* tbuf, size_t tbuf_space)
{
	if (msg.size() > tbuf_space)
		return -1;
	if (msg.empty())
		return 0;

	std::memcpy(tbuf, msg.data(), msg.size());
	return static_cast<s32>(msg.size());
}

std::string Host::TranslatePluralToString(const char* context, const char* msg, const char* disambiguation, int count)
{
	return Host::Internal::FormatPluralString(msg, count);
}

std::optional<u32> InputManager::ConvertHostKeyboardStringToCode(const std::string_view str)
{
	return std::nullopt;
}

std::optional<std::string> InputManager::ConvertHostKeyboardCodeToString(u32 code)
{
	return std::nullopt;
}

const char* InputManager::ConvertHostKeyboardCodeToIcon(u32 code)
{
	return nullptr;
}

BEGIN_HOTKEY_LIST(g_host_hotkeys)
END_HOTKEY_LIST()

//////////////////////////////////////////////////////////////////////////
// CPU thread
//////////////////////////////////////////////////////////////////////////

bool LibretroCore::IsGLContextLost()
{
	return s_hw_render_gl && !s_context_ready.load(std::memory_order_acquire);
}

// The GS draws in a context that shares the frontend's, so it can only be open while the frontend has one. When the
// frontend takes its context away, to unload the game or to rebuild its video, this closes the GS and keeps its state,
// and the game waits here for the next context. A game that has not booted yet waits here for the first one.
void LibretroCore::WaitForGLContext()
{
	const bool was_open = MTGS::IsOpen();
	std::vector<u8> gs_state;
	freezeData fd = {};
	MTGS::FreezeData freeze = {&fd, 0};
	if (was_open)
	{
		if (VMManager::GetState() == VMState::Running)
			VMManager::SetState(VMState::Paused);
		if (THREAD_VU1)
			vu1Thread.WaitVU();

		MTGS::Freeze(FreezeAction::Size, freeze);
		gs_state.resize(fd.size);
		fd.data = gs_state.data();
		MTGS::Freeze(FreezeAction::Save, freeze);
		MTGS::WaitForClose();
	}

	{
		std::unique_lock<std::mutex> lock(s_cpu_queue_lock);
		s_waits_for_gl_context = true;
		s_cpu_queue_cv.notify_all();
		// What is queued meanwhile stays queued: a save state needs the GS.
		while (IsGLContextLost() && !s_shutdown_requested.load(std::memory_order_acquire))
			s_cpu_queue_cv.wait_for(lock, std::chrono::milliseconds(100));
		s_waits_for_gl_context = false;
	}

	if (!was_open || s_shutdown_requested.load(std::memory_order_acquire))
		return;

	if (!MTGS::WaitForOpen())
	{
		s_end_reason = "The GS could not open on the frontend's new GL context.";
		Console.Error(s_end_reason);
		s_shutdown_requested.store(true, std::memory_order_release);
		return;
	}
	MTGS::Freeze(FreezeAction::Load, freeze);
	if (VMManager::GetState() == VMState::Paused)
		VMManager::SetState(VMState::Running);
}

void LibretroCore::CPUThreadMain(VMBootParameters initial_params)
{
	Threading::SetNameOfCurrentThread("CPU Thread");
	s_cpu_thread_id.store(std::this_thread::get_id(), std::memory_order_release);
	s_vm_thread_running.store(true, std::memory_order_release);

	if (!VMManager::Internal::CPUThreadInitialize())
	{
		Console.Error("CPU thread init failed.");
		VMManager::Internal::CPUThreadShutdown();
		s_cpu_thread_id.store(std::thread::id{}, std::memory_order_release);
		s_vm_thread_running.store(false, std::memory_order_release);
		s_cpu_thread_start.store(CPUThreadStart::Failed, std::memory_order_release);
		return;
	}

	VMManager::ApplySettings();
	s_cpu_thread_start.store(CPUThreadStart::Ready, std::memory_order_release);

	// With Vulkan HW render the boot has to wait for the frontend's context
	// negotiation + context_reset; booting earlier would open MTGS before
	// VKLibretro::Init holds the shared instance. With GL it waits too, in the
	// loop below.
	while (s_hw_render_vulkan && !s_context_ready.load(std::memory_order_acquire) &&
			!s_shutdown_requested.load(std::memory_order_acquire))
		std::this_thread::sleep_for(std::chrono::milliseconds(1));

	std::fprintf(stderr, "[libretro] CPU thread: entering VM state machine (boot file: %s)\n",
		initial_params.filename.c_str());

	std::optional<VMBootParameters> pending_boot = std::move(initial_params);

	while (!s_shutdown_requested.load(std::memory_order_acquire))
	{
		DrainCPUThreadQueue();
		if (IsGLContextLost())
		{
			WaitForGLContext();
			continue;
		}

		const VMState state = VMManager::GetState();
		switch (state)
		{
			case VMState::Initializing:
				continue;

			case VMState::Running:
				VMManager::Execute();
				continue;

			case VMState::Stopping:
				VMManager::Shutdown(false);
				continue;

			case VMState::Paused:
			case VMState::Shutdown:
			{
				if (pending_boot.has_value())
				{
					VMBootParameters bp = std::move(pending_boot.value());
					pending_boot.reset();
					std::fprintf(stderr, "[libretro] CPU thread: VMManager::Initialize...\n");
					// With the error in hand the log says which file could not be
					// opened; without it a failed boot is a bare result code.
					Error boot_error;
					const VMBootResult br = VMManager::Initialize(bp, &boot_error);
					std::fprintf(stderr, "[libretro] CPU thread: Initialize -> %d\n", (int)br);
					if (br != VMBootResult::StartupSuccess)
					{
						Console.ErrorFmt("VMManager::Initialize failed (result {}): {}",
							static_cast<int>(br), boot_error.GetDescription());
						s_end_reason = boot_error.GetDescription();
						s_shutdown_requested.store(true, std::memory_order_release);
						break;
					}
					VMManager::SetState(VMState::Running);
					continue;
				}

				if (state == VMState::Shutdown)
				{
					// Game exited on its own; nothing more to run.
					s_shutdown_requested.store(true, std::memory_order_release);
					break;
				}

				std::unique_lock<std::mutex> lock(s_cpu_queue_lock);
				s_cpu_queue_cv.wait_for(lock, std::chrono::milliseconds(16),
					[]() { return !s_cpu_queue.empty(); });
				continue;
			}

			default:
				continue;
		}
	}

	// A VM caught in Stopping (retro_unload_game sets it as the loop above exits) still has to be shut down,
	// or the threads it owns outlive the core.
	if (VMManager::HasValidVM() || VMManager::GetState() == VMState::Stopping)
		VMManager::Shutdown(false);
	if (MTGS::IsOpen())
	{
		MTGS::SetRunIdle(false);
		MTGS::WaitForClose();
	}

	VMManager::Internal::CPUThreadShutdown();
	s_cpu_thread_id.store(std::thread::id{}, std::memory_order_release);
	{
		std::lock_guard<std::mutex> lock(s_cpu_queue_lock);
		s_vm_thread_running.store(false, std::memory_order_release);
		s_cpu_queue.clear();
	}
	s_cpu_queue_cv.notify_all();
}

//////////////////////////////////////////////////////////////////////////
// Disk control (M4): multi-disc via .m3u playlists. Disc swaps go through
// VMManager::ChangeDisc on the CPU thread.
//////////////////////////////////////////////////////////////////////////

static std::vector<std::string> s_disk_images;
static unsigned s_disk_index = 0;
static bool s_disk_ejected = false;

static bool RETRO_CALLCONV DiskSetEjectState(bool ejected)
{
	if (ejected == s_disk_ejected)
		return true;
	s_disk_ejected = ejected;
	if (!ejected && s_disk_index < s_disk_images.size() && VMManager::HasValidVM())
	{
		const std::string path = s_disk_images[s_disk_index];
		Host::RunOnCPUThread([path]() { VMManager::ChangeDisc(CDVD_SourceType::Iso, path); }, false);
	}
	return true;
}

static bool RETRO_CALLCONV DiskGetEjectState(void)
{
	return s_disk_ejected;
}

static unsigned RETRO_CALLCONV DiskGetImageIndex(void)
{
	return s_disk_index;
}

static bool RETRO_CALLCONV DiskSetImageIndex(unsigned index)
{
	if (index >= s_disk_images.size())
		return false;
	s_disk_index = index;
	return true;
}

static unsigned RETRO_CALLCONV DiskGetNumImages(void)
{
	return static_cast<unsigned>(s_disk_images.size());
}

static bool RETRO_CALLCONV DiskReplaceImageIndex(unsigned index, const struct retro_game_info* info)
{
	if (index >= s_disk_images.size())
		return false;
	if (info && info->path)
	{
		s_disk_images[index] = info->path;
		return true;
	}

	// The images behind the removed one move down, and the selected one with them.
	s_disk_images.erase(s_disk_images.begin() + index);
	if (index < s_disk_index)
		s_disk_index--;
	return true;
}

static bool RETRO_CALLCONV DiskAddImageIndex(void)
{
	s_disk_images.emplace_back();
	return true;
}

static bool RETRO_CALLCONV DiskGetImagePath(unsigned index, char* path, size_t len)
{
	if (index >= s_disk_images.size())
		return false;
	StringUtil::Strlcpy(path, s_disk_images[index], len);
	return true;
}

static bool RETRO_CALLCONV DiskGetImageLabel(unsigned index, char* label, size_t len)
{
	if (index >= s_disk_images.size())
		return false;
	StringUtil::Strlcpy(label, Path::GetFileTitle(s_disk_images[index]), len);
	return true;
}

static void RegisterDiskControl(void)
{
	static const struct retro_disk_control_ext_callback cb = {
		DiskSetEjectState, DiskGetEjectState,
		DiskGetImageIndex, DiskSetImageIndex,
		DiskGetNumImages, DiskReplaceImageIndex, DiskAddImageIndex,
		nullptr, // set_initial_image
		DiskGetImagePath, DiskGetImageLabel,
	};
	environ_cb(RETRO_ENVIRONMENT_SET_DISK_CONTROL_EXT_INTERFACE, (void*)&cb);
}

// Join a playlist entry to the directory the playlist came from.
//
// Not Path::Combine(): it collapses repeated separators, which turns the "//"
// of a frontend URI - "saf://content:..." on Android - into a single slash and
// leaves a path nothing can open. Nor is Path::IsAbsolute() any help there,
// since such a path does not start with a separator. Anything with a scheme is
// therefore joined by hand, and everything else keeps the old behaviour.
static std::string JoinPlaylistEntry(const std::string& base, const std::string& entry)
{
	const std::string::size_type scheme = base.find("://");
	if (scheme == std::string::npos || scheme == 0)
		return Path::Combine(base, entry);

	std::string ret = base;
	if (!ret.empty() && ret.back() != '/')
		ret.push_back('/');
	ret.append(entry);
	return ret;
}

// Parse an .m3u playlist into s_disk_images; returns the first disc path.
static std::string LoadM3UPlaylist(const std::string& m3u_path)
{
	s_disk_images.clear();
	const std::string base = std::string(Path::GetDirectory(m3u_path));

	const auto data = FileSystem::ReadFileToString(m3u_path.c_str());
	if (!data.has_value())
		return {};

	for (std::string_view line_v : StringUtil::SplitString(data.value(), '\n', true))
	{
		std::string line(StringUtil::StripWhitespace(line_v));
		if (line.empty() || line[0] == '#')
			continue;
		if (!Path::IsAbsolute(line))
			line = JoinPlaylistEntry(base, line);
		s_disk_images.push_back(std::move(line));
	}

	return s_disk_images.empty() ? std::string() : s_disk_images.front();
}

//////////////////////////////////////////////////////////////////////////
// Core options (M4). Applied at load and re-applied on change notifications
// from the frontend; ApplySettings runs on the CPU thread. Registered as
// core options v2 (categorised), with the flat retro_variable list kept as
// the fallback for frontends that only speak the legacy API.
//////////////////////////////////////////////////////////////////////////

static struct retro_core_option_v2_category kOptionCategories[] = {
	{"video", "Video", "Rendering, scaling and display options."},
	{"performance", "Performance", "Speed hacks trading accuracy for framerate."},
	{"system", "System", "Boot behaviour."},
	{"input", "Input", "Controller ports and the Multitap."},
	{nullptr, nullptr, nullptr},
};

static struct retro_core_option_v2_definition kOptionDefinitions[] = {
	// Only the renderers this build has. USE_VULKAN and USE_OPENGL are both
	// build options, and offering an API the core was not built with is a
	// setting that can only end in a black screen.
	{"armsx2_renderer", "GS Renderer (restart)", "GS Renderer (restart)",
		"Vulkan renders the GS on the GPU. OpenGL does the same through the frontend's GL context, for devices with no usable Vulkan driver. Software renders on the CPU and presents through the same shared context.",
		nullptr, "video",
#if defined(ENABLE_VULKAN) && defined(ENABLE_OPENGL)
		{{"Vulkan", nullptr}, {"OpenGL", nullptr}, {"Software", nullptr}, {nullptr, nullptr}}, "Vulkan"},
#elif defined(ENABLE_VULKAN)
		{{"Vulkan", nullptr}, {"Software", nullptr}, {nullptr, nullptr}}, "Vulkan"},
#elif defined(ENABLE_OPENGL)
		{{"OpenGL", nullptr}, {"Software", nullptr}, {nullptr, nullptr}}, "OpenGL"},
#else
		{{"Software", nullptr}, {nullptr, nullptr}}, "Software"},
#endif
	{"armsx2_upscale", "Internal Resolution", "Internal Resolution",
		"Renders the PS2 output at a multiple of native resolution. The output canvas follows this size.",
		nullptr, "video",
		{{"1x", "1x (native)"}, {"2x", nullptr}, {"3x", nullptr}, {"4x", nullptr}, {nullptr, nullptr}}, "1x"},
	{"armsx2_aspect_ratio", "Aspect Ratio", "Aspect Ratio",
		"Display aspect ratio. 16:9 is intended for games with widescreen patches or native widescreen modes.",
		nullptr, "video",
		{{"Auto 4:3/3:2", "Auto (4:3 / 3:2 progressive)"}, {"4:3", nullptr}, {"16:9", nullptr},
			{"Stretch", nullptr}, {nullptr, nullptr}}, "Auto 4:3/3:2"},
	{"armsx2_deinterlacing", "Deinterlacing", "Deinterlacing",
		"How interlaced (480i/576i) output is turned into a full frame. Automatic picks per game; "
		"Bob is fast, Adaptive is highest quality; Off shows the raw field.",
		nullptr, "video",
		{{"Automatic", nullptr}, {"Off", nullptr}, {"Weave TFF", nullptr}, {"Weave BFF", nullptr},
			{"Bob TFF", nullptr}, {"Bob BFF", nullptr}, {"Blend TFF", nullptr}, {"Blend BFF", nullptr},
			{"Adaptive TFF", nullptr}, {"Adaptive BFF", nullptr}, {nullptr, nullptr}}, "Automatic"},
	{"armsx2_pcrtc_antiblur", "PCRTC Anti-Blur", "PCRTC Anti-Blur",
		"Some games blend each line with the one below it, to reduce flicker on a TV. Anti-Blur removes "
		"that blend for a sharper picture. Disabled shows the picture as the PS2 did.",
		nullptr, "video",
		{{"enabled", nullptr}, {"disabled", nullptr}, {nullptr, nullptr}}, "enabled"},
	{"armsx2_no_interlacing_patches", "No-Interlacing Patches (restart)", "No-Interlacing Patches (restart)",
		"Patches supported games to render progressive instead of interlaced — sharper than any deinterlacer.",
		nullptr, "video",
		{{"disabled", nullptr}, {"enabled", nullptr}, {nullptr, nullptr}}, "disabled"},
	{"armsx2_widescreen_patches", "Widescreen Patches (restart)", "Widescreen Patches (restart)",
		"Patches supported games to render 16:9. Set Aspect Ratio to 16:9 alongside this.",
		nullptr, "video",
		{{"disabled", nullptr}, {"enabled", nullptr}, {nullptr, nullptr}}, "disabled"},
	{"armsx2_blending_accuracy", "Blending Accuracy", "Blending Accuracy",
		"How accurately PS2 framebuffer blending is emulated on the GPU. Lower levels are faster; "
		"raise it only for games with visible blending artifacts.",
		nullptr, "video",
		{{"Minimum", nullptr}, {"Basic", nullptr}, {"Medium", nullptr}, {"High", nullptr},
			{"Full", nullptr}, {"Maximum", nullptr}, {nullptr, nullptr}}, "Basic"},
	{"armsx2_dithering", "Dithering", "Dithering",
		"Unscaled replicates PS2 dithering; Off can reduce banding artifacts at higher internal resolutions.",
		nullptr, "video",
		{{"Unscaled", nullptr}, {"Off", nullptr}, {"Scaled", nullptr}, {nullptr, nullptr}}, "Unscaled"},
	{"armsx2_trilinear_filtering", "Trilinear Filtering", "Trilinear Filtering",
		nullptr, nullptr, "video",
		{{"Automatic", nullptr}, {"Off", nullptr}, {"Trilinear (PS2)", nullptr},
			{"Trilinear (Forced)", nullptr}, {nullptr, nullptr}}, "Automatic"},
	{"armsx2_mipmapping", "Hardware Mipmapping", "Hardware Mipmapping",
		nullptr, nullptr, "video",
		{{"enabled", nullptr}, {"disabled", nullptr}, {nullptr, nullptr}}, "enabled"},
	{"armsx2_fxaa", "FXAA", "FXAA",
		"Cheap post-process anti-aliasing.", nullptr, "video",
		{{"disabled", nullptr}, {"enabled", nullptr}, {nullptr, nullptr}}, "disabled"},
	{"armsx2_texture_filtering", "Texture Filtering", "Texture Filtering",
		"Bilinear (PS2) filters as the game requests. Forced filters everything, which smooths textures "
		"but can blur 2D elements; the sprite-excluding variant protects UI sprites.",
		nullptr, "video",
		{{"Nearest", nullptr}, {"Bilinear (Forced)", nullptr}, {"Bilinear (PS2)", nullptr},
			{"Bilinear (Forced excluding sprites)", nullptr}, {nullptr, nullptr}}, "Bilinear (PS2)"},
	{"armsx2_anisotropic_filtering", "Anisotropic Filtering", "Anisotropic Filtering",
		"Sharpens textures viewed at an angle. Cheap on the GPU, but can cause artifacts in games that "
		"rely on point sampling.",
		nullptr, "video",
		{{"0", "disabled"}, {"2", "2x"}, {"4", "4x"}, {"8", "8x"}, {"16", "16x"}, {nullptr, nullptr}}, "0"},
	{"armsx2_sw_threads", "Software Renderer Threads", "Software Renderer Threads",
		"Worker threads for the Software renderer (in addition to the GS thread). No effect on Vulkan.",
		nullptr, "video",
		{{"0", nullptr}, {"1", nullptr}, {"2", nullptr}, {"3", nullptr}, {"4", nullptr},
			{nullptr, nullptr}}, "2"},
	{"armsx2_show_fps", "Show FPS", "Show FPS",
		"Draws the internal framerate on screen.",
		nullptr, "video",
		{{"disabled", nullptr}, {"enabled", nullptr}, {nullptr, nullptr}}, "disabled"},
	{"armsx2_ee_cycle_rate", "EE Cycle Rate", "EE Cycle Rate",
		"Underclocks or overclocks the emulated Emotion Engine. Below 100% speeds up emulation but can "
		"cause stutter or breakage; above 100% can smooth out games with internal slowdown.",
		nullptr, "performance",
		{{"50%", nullptr}, {"60%", nullptr}, {"75%", nullptr}, {"100%", "100% (default)"},
			{"130%", nullptr}, {"180%", nullptr}, {"300%", nullptr}, {nullptr, nullptr}}, "100%"},
	{"armsx2_ee_cycle_skip", "EE Cycle Skip", "EE Cycle Skip",
		"Makes the emulated EE skip cycles. Helps games with obvious VU-driven slowdown; "
		"can cause false FPS readings and breakage.",
		nullptr, "performance",
		{{"disabled", nullptr}, {"mild", nullptr}, {"moderate", nullptr}, {"maximum", nullptr},
			{nullptr, nullptr}}, "disabled"},
	{"armsx2_hw_download_mode", "Hardware Download Mode", "Hardware Download Mode",
		"How GS-to-EE readbacks are handled. Accurate is correct but expensive on mobile GPUs; "
		"Disable Readbacks skips the data copy, Unsynchronized doesn't wait for the GPU, Disabled "
		"ignores the transfer entirely. Anything but Accurate can break effects that read the framebuffer.",
		nullptr, "performance",
		{{"Accurate", nullptr}, {"Disable Readbacks", nullptr}, {"Unsynchronized", nullptr},
			{"Disabled", nullptr}, {nullptr, nullptr}}, "Accurate"},
	{"armsx2_vu1_thread", "VU1 Thread", "VU1 Thread",
		"Runs VU1, the PS2's vector unit, on its own thread. Auto lets the emulator choose for each game; the game "
		"database's setting for a game beats On or Off.",
		nullptr, "performance",
		{{"auto", "Auto"}, {"on", "On"}, {"off", "Off"}, {nullptr, nullptr}}, "auto"},
	{"armsx2_instant_vu1", "Instant VU1", "Instant VU1",
		"Runs VU1 programs to completion instantly instead of interleaving with the EE. "
		"Fast and safe for most games.",
		nullptr, "performance",
		{{"enabled", nullptr}, {"disabled", nullptr}, {nullptr, nullptr}}, "enabled"},
	{"armsx2_bios", "BIOS (restart)", "BIOS (restart)",
		"Which BIOS image from <system>/pcsx2/bios to boot. Auto picks the first valid image.",
		nullptr, "system",
		{{"auto", "Auto (first valid image)"}, {nullptr, nullptr}}, "auto"},
	{"armsx2_fast_boot", "Fast Boot", "Fast Boot",
		"Skips the BIOS boot animation.",
		nullptr, "system",
		{{"enabled", nullptr}, {"disabled", nullptr}, {nullptr, nullptr}}, "enabled"},
	{"armsx2_cheats", "Enable Cheats", "Enable Cheats",
		"Loads .pnach cheat files from <system>/pcsx2/cheats for the running game.",
		nullptr, "system",
		{{"disabled", nullptr}, {"enabled", nullptr}, {nullptr, nullptr}}, "disabled"},
	{"armsx2_multitap", "Multitap (restart)", "Multitap (restart)",
		"Connects a Multitap to a controller port. Ports are ordered 1A, 1B-1D, 2A, 2B-2D.",
		nullptr, "input",
		{{"disabled", nullptr}, {"port1", "Port 1"}, {"port2", "Port 2"}, {"both", "Ports 1 and 2"},
			{nullptr, nullptr}}, "disabled"},
	// What is plugged into each of the console's two front USB sockets. The
	// EyeToy's picture comes from the frontend's camera interface
	// (RETRO_ENVIRONMENT_GET_CAMERA_INTERFACE); its microphone opens nothing.
	{"armsx2_usb1", "USB Port 1", "USB Port 1",
		"The device in the console's first front USB socket. An EyeToy films what the frontend's camera hands the core.",
		nullptr, "input",
		{{"none", "Nothing"}, {"eyetoy", "EyeToy"}, {nullptr, nullptr}}, "none"},
	{"armsx2_usb2", "USB Port 2", "USB Port 2",
		"The device in the console's second front USB socket. An EyeToy films what the frontend's camera hands the core.",
		nullptr, "input",
		{{"none", "Nothing"}, {"eyetoy", "EyeToy"}, {nullptr, nullptr}}, "none"},
	{nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, {{nullptr, nullptr}}, nullptr},
};

static struct retro_core_options_v2 kOptionsV2 = {kOptionCategories, kOptionDefinitions};

// Legacy fallback: first value doubles as the default. Non-const so the
// BIOS entry can be pointed at the scanned list.
static struct retro_variable kCoreVariables[] = {
#if defined(ENABLE_VULKAN) && defined(ENABLE_OPENGL)
	{"armsx2_renderer", "GS renderer (restart); Vulkan|OpenGL|Software"},
#elif defined(ENABLE_VULKAN)
	{"armsx2_renderer", "GS renderer (restart); Vulkan|Software"},
#elif defined(ENABLE_OPENGL)
	{"armsx2_renderer", "GS renderer (restart); OpenGL|Software"},
#else
	{"armsx2_renderer", "GS renderer (restart); Software"},
#endif
	{"armsx2_upscale", "Internal resolution; 1x|2x|3x|4x"},
	{"armsx2_aspect_ratio", "Aspect ratio; Auto 4:3/3:2|4:3|16:9|Stretch"},
	{"armsx2_deinterlacing", "Deinterlacing; Automatic|Off|Weave TFF|Weave BFF|Bob TFF|Bob BFF|Blend TFF|Blend BFF|Adaptive TFF|Adaptive BFF"},
	{"armsx2_pcrtc_antiblur", "PCRTC anti-blur; enabled|disabled"},
	{"armsx2_no_interlacing_patches", "No-interlacing patches (restart); disabled|enabled"},
	{"armsx2_widescreen_patches", "Widescreen patches (restart); disabled|enabled"},
	{"armsx2_blending_accuracy", "Blending accuracy; Basic|Minimum|Medium|High|Full|Maximum"},
	{"armsx2_dithering", "Dithering; Unscaled|Off|Scaled"},
	{"armsx2_trilinear_filtering", "Trilinear filtering; Automatic|Off|Trilinear (PS2)|Trilinear (Forced)"},
	{"armsx2_mipmapping", "Hardware mipmapping; enabled|disabled"},
	{"armsx2_fxaa", "FXAA; disabled|enabled"},
	{"armsx2_texture_filtering", "Texture filtering; Bilinear (PS2)|Nearest|Bilinear (Forced)|Bilinear (Forced excluding sprites)"},
	{"armsx2_anisotropic_filtering", "Anisotropic filtering; 0|2|4|8|16"},
	{"armsx2_sw_threads", "Software renderer threads; 2|0|1|3|4"},
	{"armsx2_show_fps", "Show FPS on screen; disabled|enabled"},
	{"armsx2_ee_cycle_rate", "EE cycle rate; 100%|50%|60%|75%|130%|180%|300%"},
	{"armsx2_ee_cycle_skip", "EE cycle skip; disabled|mild|moderate|maximum"},
	{"armsx2_hw_download_mode", "Hardware download mode; Accurate|Disable Readbacks|Unsynchronized|Disabled"},
	{"armsx2_vu1_thread", "VU1 thread; auto|on|off"},
	{"armsx2_instant_vu1", "Instant VU1; enabled|disabled"},
	{"armsx2_bios", "BIOS (restart); auto"},
	{"armsx2_fast_boot", "Fast boot; enabled|disabled"},
	{"armsx2_cheats", "Enable cheats; disabled|enabled"},
	{"armsx2_multitap", "Multitap (restart); disabled|port1|port2|both"},
	{"armsx2_usb1", "USB port 1; none|eyetoy"},
	{"armsx2_usb2", "USB port 2; none|eyetoy"},
	{nullptr, nullptr},
};

// BIOS images found under <system>/pcsx2/bios, scanned when the frontend
// registers the options. The vector owns the value strings; the option
// tables point into it.
static std::vector<std::string> s_bios_images;
static std::string s_bios_legacy_values;

static void PopulateBiosOptions(retro_environment_t cb)
{
	if (!s_bios_images.empty())
		return;

	const char* system_dir = nullptr;
	if (!cb(RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY, &system_dir) || !system_dir)
		return;

	FileSystem::FindResultsArray files;
	FileSystem::FindFiles(Path::Combine(system_dir, "pcsx2/bios").c_str(), "*",
		FILESYSTEM_FIND_FILES | FILESYSTEM_FIND_HIDDEN_FILES, &files);
	for (const FILESYSTEM_FIND_DATA& fd : files)
	{
		if (!StringUtil::EndsWithNoCase(fd.FileName, ".bin"))
			continue;
		s_bios_images.push_back(std::string(Path::GetFileName(fd.FileName)));
	}
	std::sort(s_bios_images.begin(), s_bios_images.end());

	retro_core_option_v2_definition* bios_def = nullptr;
	for (retro_core_option_v2_definition& def : kOptionDefinitions)
	{
		if (def.key && !std::strcmp(def.key, "armsx2_bios"))
		{
			bios_def = &def;
			break;
		}
	}
	if (!bios_def)
		return;

	s_bios_legacy_values = "BIOS (restart); auto";
	// values[0] is "auto", the last slot stays the terminator.
	const size_t max_values = std::size(bios_def->values) - 2;
	for (size_t i = 0; i < s_bios_images.size() && i < max_values; i++)
	{
		bios_def->values[i + 1] = {s_bios_images[i].c_str(), nullptr};
		s_bios_legacy_values += '|';
		s_bios_legacy_values += s_bios_images[i];
	}

	for (retro_variable& var : kCoreVariables)
	{
		if (var.key && !std::strcmp(var.key, "armsx2_bios"))
		{
			var.value = s_bios_legacy_values.c_str();
			break;
		}
	}
}

//////////////////////////////////////////////////////////////////////////
// The frontend's camera, for the EyeToy (cam-libretro.cpp)
//////////////////////////////////////////////////////////////////////////

static retro_camera_callback s_camera{};
static bool s_eyetoy_configured = false;
static bool s_camera_requested = false;
static bool s_camera_offered = false;
static bool s_camera_running = false;

static void RETRO_CALLCONV OnCameraFrame(const uint32_t* buffer, unsigned width, unsigned height, size_t pitch)
{
	usb_eyetoy::libretro_camera::PushFrame(buffer, width, height, pitch);
}

// Asked once, as the game loads only when an EyeToy is configured:
// libretro.h wants the interface asked for in retro_load_game. Nothing is
// started until a game opens an EyeToy's camera.
static void RequestCamera()
{
	if (s_camera_requested)
		return;
	s_camera_requested = true;
	s_camera = {};
	s_camera.caps = UINT64_C(1) << RETRO_CAMERA_BUFFER_RAW_FRAMEBUFFER;
	s_camera.width = usb_eyetoy::libretro_camera::kRequestWidth;
	s_camera.height = usb_eyetoy::libretro_camera::kRequestHeight;
	s_camera.frame_raw_framebuffer = OnCameraFrame;
	s_camera_offered = environ_cb(RETRO_ENVIRONMENT_GET_CAMERA_INTERFACE, &s_camera) && s_camera.start && s_camera.stop;
	s_camera_running = false;
	if (s_camera_offered)
		log_cb(RETRO_LOG_INFO, "[USB] frontend camera offered\n");
	else
		log_cb(RETRO_LOG_WARN, "[USB] frontend camera not offered: an EyeToy will show a black picture\n");
}

// From retro_run, the only place libretro.h lets a core start or stop the
// camera: follows whether a game has an EyeToy's camera open.
static void SyncCamera()
{
	if (!s_camera_offered)
		return;
	const bool want = usb_eyetoy::libretro_camera::Wanted();
	if (want == s_camera_running)
		return;
	if (want)
	{
		s_camera_running = s_camera.start();
		log_cb(s_camera_running ? RETRO_LOG_INFO : RETRO_LOG_WARN, "[USB] frontend camera %s\n",
			s_camera_running ? "started" : "refused to start");
		if (!s_camera_running)
			s_camera_offered = false; // asked once a run, not every frame
	}
	else
	{
		s_camera.stop();
		s_camera_running = false;
		log_cb(RETRO_LOG_INFO, "[USB] frontend camera stopped (%llu frames taken of %llu)\n",
			static_cast<unsigned long long>(usb_eyetoy::libretro_camera::FramesTaken()),
			static_cast<unsigned long long>(usb_eyetoy::libretro_camera::FramesPushed()));
	}
}

static void ReleaseCamera()
{
	if (s_camera_running && s_camera.stop)
		s_camera.stop();
	s_camera_running = false;
	s_camera_offered = false;
	s_camera_requested = false;
	s_eyetoy_configured = false;
	s_camera = {};
	usb_eyetoy::libretro_camera::Reset();
}

static void ApplyCoreOptions(bool startup)
{
	if (!s_base_settings)
		return;

	struct retro_variable var;
	{
		auto lock = Host::GetSettingsLock();

		var = {"armsx2_renderer", nullptr};
		if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value && startup)
		{
			// Renderer swaps need the whole context negotiation to rerun;
			// only honour this at startup.
			if (!std::strcmp(var.value, "Software"))
				s_base_settings->SetIntValue("EmuCore/GS", "Renderer", static_cast<int>(GSRendererType::SW));
#ifdef ENABLE_OPENGL
			else if (!std::strcmp(var.value, "OpenGL"))
				s_base_settings->SetIntValue("EmuCore/GS", "Renderer", static_cast<int>(GSRendererType::OGL));
#endif
#ifdef ENABLE_VULKAN
			else if (!std::strcmp(var.value, "Vulkan"))
				s_base_settings->SetIntValue("EmuCore/GS", "Renderer", static_cast<int>(GSRendererType::VK));
#endif
			// Anything else - including a config that still says Vulkan for a
			// core built without it - is left alone, and the context request
			// below settles it against what the frontend actually has.
		}

		var = {"armsx2_upscale", nullptr};
		if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
			s_base_settings->SetFloatValue("EmuCore/GS", "upscale_multiplier",
				static_cast<float>(std::clamp(atoi(var.value), 1, 4)));

		var = {"armsx2_fast_boot", nullptr};
		if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
			s_base_settings->SetBoolValue("EmuCore", "EnableFastBoot", !std::strcmp(var.value, "enabled"));

		var = {"armsx2_widescreen_patches", nullptr};
		if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
			s_base_settings->SetBoolValue("EmuCore", "EnableWideScreenPatches", !std::strcmp(var.value, "enabled"));

		var = {"armsx2_show_fps", nullptr};
		if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
			s_base_settings->SetBoolValue("EmuCore/GS", "OsdShowFPS", !std::strcmp(var.value, "enabled"));

		var = {"armsx2_aspect_ratio", nullptr};
		if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
		{
			// Option values match Pcsx2Config::GSOptions::AspectRatioNames.
			s_base_settings->SetStringValue("EmuCore/GS", "AspectRatio", var.value);
		}

		var = {"armsx2_deinterlacing", nullptr};
		if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
		{
			// Indices match the GSInterlaceMode enum.
			static constexpr const char* kModes[] = {"Automatic", "Off", "Weave TFF", "Weave BFF",
				"Bob TFF", "Bob BFF", "Blend TFF", "Blend BFF", "Adaptive TFF", "Adaptive BFF"};
			for (size_t i = 0; i < std::size(kModes); i++)
			{
				if (!std::strcmp(var.value, kModes[i]))
				{
					s_base_settings->SetIntValue("EmuCore/GS", "deinterlace_mode", static_cast<int>(i));
					break;
				}
			}
		}

		var = {"armsx2_pcrtc_antiblur", nullptr};
		if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
			s_base_settings->SetBoolValue("EmuCore/GS", "pcrtc_antiblur", std::strcmp(var.value, "disabled") != 0);

		var = {"armsx2_no_interlacing_patches", nullptr};
		if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
			s_base_settings->SetBoolValue("EmuCore", "EnableNoInterlacingPatches", !std::strcmp(var.value, "enabled"));

		var = {"armsx2_blending_accuracy", nullptr};
		if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
		{
			// Indices match the AccBlendLevel enum.
			static constexpr const char* kLevels[] = {"Minimum", "Basic", "Medium", "High", "Full", "Maximum"};
			for (size_t i = 0; i < std::size(kLevels); i++)
			{
				if (!std::strcmp(var.value, kLevels[i]))
				{
					s_base_settings->SetIntValue("EmuCore/GS", "accurate_blending_unit", static_cast<int>(i));
					break;
				}
			}
		}

		var = {"armsx2_dithering", nullptr};
		if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
		{
			// Values match the Dithering config field: 0=Off, 1=Scaled, 2=Unscaled.
			static constexpr std::pair<const char*, int> kDither[] = {{"Off", 0}, {"Scaled", 1}, {"Unscaled", 2}};
			for (const auto& [name, value] : kDither)
			{
				if (!std::strcmp(var.value, name))
				{
					s_base_settings->SetIntValue("EmuCore/GS", "dithering_ps2", value);
					break;
				}
			}
		}

		var = {"armsx2_trilinear_filtering", nullptr};
		if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
		{
			// Values match the TriFiltering enum (Automatic=-1).
			static constexpr std::pair<const char*, int> kTri[] = {
				{"Automatic", -1}, {"Off", 0}, {"Trilinear (PS2)", 1}, {"Trilinear (Forced)", 2}};
			for (const auto& [name, value] : kTri)
			{
				if (!std::strcmp(var.value, name))
				{
					s_base_settings->SetIntValue("EmuCore/GS", "TriFilter", value);
					break;
				}
			}
		}

		var = {"armsx2_mipmapping", nullptr};
		if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
			s_base_settings->SetBoolValue("EmuCore/GS", "hw_mipmap", !std::strcmp(var.value, "enabled"));

		var = {"armsx2_fxaa", nullptr};
		if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
			s_base_settings->SetBoolValue("EmuCore/GS", "fxaa", !std::strcmp(var.value, "enabled"));

		var = {"armsx2_ee_cycle_rate", nullptr};
		if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
		{
			static constexpr std::pair<const char*, int> kRates[] = {{"50%", -3}, {"60%", -2}, {"75%", -1},
				{"100%", 0}, {"130%", 1}, {"180%", 2}, {"300%", 3}};
			for (const auto& [name, value] : kRates)
			{
				if (!std::strcmp(var.value, name))
				{
					s_base_settings->SetIntValue("EmuCore/Speedhacks", "EECycleRate", value);
					break;
				}
			}
		}

		var = {"armsx2_ee_cycle_skip", nullptr};
		if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
		{
			static constexpr const char* kSkips[] = {"disabled", "mild", "moderate", "maximum"};
			for (size_t i = 0; i < std::size(kSkips); i++)
			{
				if (!std::strcmp(var.value, kSkips[i]))
				{
					s_base_settings->SetIntValue("EmuCore/Speedhacks", "EECycleSkip", static_cast<int>(i));
					break;
				}
			}
		}

		var = {"armsx2_texture_filtering", nullptr};
		if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
		{
			// Indices match the BiFiltering enum.
			static constexpr const char* kFilters[] = {"Nearest", "Bilinear (Forced)", "Bilinear (PS2)",
				"Bilinear (Forced excluding sprites)"};
			for (size_t i = 0; i < std::size(kFilters); i++)
			{
				if (!std::strcmp(var.value, kFilters[i]))
				{
					s_base_settings->SetIntValue("EmuCore/GS", "filter", static_cast<int>(i));
					break;
				}
			}
		}

		var = {"armsx2_anisotropic_filtering", nullptr};
		if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
			s_base_settings->SetIntValue("EmuCore/GS", "MaxAnisotropy", std::clamp(atoi(var.value), 0, 16));

		var = {"armsx2_sw_threads", nullptr};
		if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
			s_base_settings->SetIntValue("EmuCore/GS", "extrathreads", std::clamp(atoi(var.value), 0, 4));

		var = {"armsx2_hw_download_mode", nullptr};
		if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
		{
			// Explicit values: EnabledForceFull (1) is deliberately not exposed.
			static constexpr std::pair<const char*, GSHardwareDownloadMode> kModes[] = {
				{"Accurate", GSHardwareDownloadMode::Enabled},
				{"Disable Readbacks", GSHardwareDownloadMode::NoReadbacks},
				{"Unsynchronized", GSHardwareDownloadMode::Unsynchronized},
				{"Disabled", GSHardwareDownloadMode::Disabled}};
			for (const auto& [name, value] : kModes)
			{
				if (!std::strcmp(var.value, name))
				{
					s_base_settings->SetIntValue("EmuCore/GS", "HWDownloadMode", static_cast<int>(value));
					break;
				}
			}
		}

		var = {"armsx2_vu1_thread", nullptr};
		if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
		{
			const ThreadSetting choice = !std::strcmp(var.value, "on") ? ThreadSetting::On :
			                             !std::strcmp(var.value, "off") ? ThreadSetting::Off : ThreadSetting::Auto;
			s_base_settings->SetIntValue("EmuCore/Speedhacks", "VU1ThreadChoice", static_cast<int>(choice));
		}

		var = {"armsx2_instant_vu1", nullptr};
		if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
			s_base_settings->SetBoolValue("EmuCore/Speedhacks", "vu1Instant", !std::strcmp(var.value, "enabled"));

		var = {"armsx2_bios", nullptr};
		if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
		{
			// Empty setting = FindBiosImage() picks the first valid image.
			s_base_settings->SetStringValue("Filenames", "BIOS",
				std::strcmp(var.value, "auto") ? var.value : "");
		}

		var = {"armsx2_cheats", nullptr};
		if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
			s_base_settings->SetBoolValue("EmuCore", "EnableCheats", !std::strcmp(var.value, "enabled"));

		// A multitap change rebuilds the pads on the CPU thread while
		// retro_run writes to them, so it is only honoured at startup.
		var = {"armsx2_multitap", nullptr};
		if (startup)
		{
			unsigned multitap = 0;
			if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
			{
				if (!std::strcmp(var.value, "port1"))
					multitap = 1;
				else if (!std::strcmp(var.value, "port2"))
					multitap = 2;
				else if (!std::strcmp(var.value, "both"))
					multitap = 3;
			}
			s_base_settings->SetBoolValue("Pad", "MultitapPort1", (multitap & 1) != 0);
			s_base_settings->SetBoolValue("Pad", "MultitapPort2", (multitap & 2) != 0);
			s_multitap = multitap;
			BuildPadMap();
			log_cb(RETRO_LOG_INFO, "[PAD] multitap %s: %u libretro ports\n",
				multitap == 0 ? "off" : multitap == 1 ? "in port 1" : multitap == 2 ? "in port 2" : "in ports 1 and 2",
				s_lr_count);
		}

		// The front USB sockets. PCSX2 keeps a port's device as [USBn] Type;
		// "webcam" subtype 0 is the Sony EyeToy. ApplySettings hot-plugs a change
		// (USB::CheckForConfigChanges), so a socket filled mid-game reaches it.
		bool any_eyetoy = false;
		for (unsigned port = 0; port < 2; port++)
		{
			char key[16];
			std::snprintf(key, sizeof(key), "armsx2_usb%u", port + 1);
			var = {key, nullptr};
			const bool eyetoy = environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value && !std::strcmp(var.value, "eyetoy");
			any_eyetoy |= eyetoy;
			const std::string section = fmt::format("USB{}", port + 1);
			const std::string was = s_base_settings->GetStringValue(section.c_str(), "Type", "None");
			const char* type = eyetoy ? "webcam" : "None";
			s_base_settings->SetStringValue(section.c_str(), "Type", type);
			if (eyetoy)
				s_base_settings->SetUIntValue(section.c_str(), "webcam_subtype", 0u);
			if (eyetoy || was != type)
				log_cb(RETRO_LOG_INFO, "[USB] port %u: %s\n", port + 1, eyetoy ? "EyeToy" : "nothing");
		}
		s_eyetoy_configured = any_eyetoy;
		if (!startup && s_eyetoy_configured && !s_camera_requested)
			log_cb(RETRO_LOG_WARN, "[USB] an EyeToy was added after load; restart the game for the frontend camera\n");
	}

	if (startup)
		VMManager::Internal::LoadStartupSettings();
	else
		Host::RunOnCPUThread([]() { VMManager::ApplySettings(); }, false);
}

//////////////////////////////////////////////////////////////////////////
// Vulkan context negotiation (M2) — the lrps2 pattern: create_device runs on
// the frontend thread, stashes the shared instance/GPU + frontend
// requirements into VKLibretro::Init, then opens MTGS. GSDeviceVK (on the GS
// thread) adopts the instance, and its vkCreateDevice call is intercepted by
// the VKLibretro wraps, which capture the resulting VkDevice for the context
// reply below.
//////////////////////////////////////////////////////////////////////////
#ifdef ENABLE_VULKAN
static const VkApplicationInfo* GetVulkanApplicationInfo(void)
{
	static VkApplicationInfo app_info{VK_STRUCTURE_TYPE_APPLICATION_INFO};
	app_info.pApplicationName = "ARMSX2";
	app_info.applicationVersion = VK_MAKE_VERSION(2, 0, 0);
	app_info.pEngineName = "ARMSX2";
	app_info.engineVersion = VK_MAKE_VERSION(2, 0, 0);
	app_info.apiVersion = VK_API_VERSION_1_1;
	return &app_info;
}

static bool CreateVulkanDevice(retro_vulkan_context* context, VkInstance instance, VkPhysicalDevice gpu,
	VkSurfaceKHR surface, PFN_vkGetInstanceProcAddr get_instance_proc_addr, const char** required_device_extensions,
	unsigned num_required_device_extensions, const char** required_device_layers,
	unsigned num_required_device_layers, const VkPhysicalDeviceFeatures* required_features)
{
	VKLibretro::Init.instance = instance;
	VKLibretro::Init.gpu = gpu;
	VKLibretro::Init.get_instance_proc_addr = get_instance_proc_addr;
	VKLibretro::Init.required_device_extensions = required_device_extensions;
	VKLibretro::Init.num_required_device_extensions = num_required_device_extensions;
	VKLibretro::Init.required_device_layers = required_device_layers;
	VKLibretro::Init.num_required_device_layers = num_required_device_layers;
	VKLibretro::Init.required_features = required_features;

	// Bring up the GS thread now: GSDeviceVK adopts Init.instance/gpu and the
	// wrapped vkCreateDevice fills Init.device with the shared device.
	if (!MTGS::IsOpen() && !MTGS::WaitForOpen())
	{
		log_cb(RETRO_LOG_ERROR, "MTGS::WaitForOpen failed during Vulkan negotiation.\n");
		return false;
	}

	GSDeviceVK* dev = GSDeviceVK::GetInstance();
	if (!dev || VKLibretro::Init.device == VK_NULL_HANDLE)
	{
		log_cb(RETRO_LOG_ERROR, "GS device missing after negotiation open.\n");
		return false;
	}

	context->gpu = dev->GetPhysicalDevice();
	context->device = VKLibretro::Init.device;
	context->queue = dev->GetGraphicsQueue();
	context->queue_family_index = dev->GetGraphicsQueueFamilyIndex();
	context->presentation_queue = context->queue;
	context->presentation_queue_family_index = context->queue_family_index;
	return true;
}
#endif

//////////////////////////////////////////////////////////////////////////
// Frame pacing. The frontend calls retro_run at the game's frame rate, and each
// call takes one vsync of the game (LibretroHandoff.h), so the frontend's clock
// is the only one and the emulator's frame limiter stands aside.
//////////////////////////////////////////////////////////////////////////

// The rate the frontend runs at, as far as the core knows: what
// retro_get_system_av_info said, or the last change the frontend accepted.
static constexpr float kInitialFrameRate = 59.94f;
static float s_frontend_fps = kInitialFrameRate;
// The last rate announced, accepted or not.
static float s_announced_fps = kInitialFrameRate;

// The limiter goes on keeping time when nothing waits for retro_run, and for a
// frontend that will not change its rate: it would run a PAL game at 60 Hz.
static void UpdateFrameLimiter()
{
	bool pacing = false;
#ifdef ENABLE_VULKAN
	pacing |= VKLibretro::IsPacing();
#endif
#ifdef ENABLE_OPENGL
	pacing |= GLLibretro::IsPacing();
#endif
	const float fps = VMManager::HasValidVM() ? VMManager::GetFrameRate() : s_frontend_fps;
	VMManager::SetPacedByFrontend(pacing && std::abs(fps - s_frontend_fps) <= 0.25f);
}

// On once the frontend's context is ready, for the renderer that uses it. Off
// whenever retro_run is not going to be called, or the GS thread stays parked in
// the handoff and anything that waits for it deadlocks.
static void SetFramePacing(bool enabled)
{
	enabled &= LibretroCore::s_context_ready.load(std::memory_order_acquire);
#ifdef ENABLE_VULKAN
	VKLibretro::SetPacing(enabled && LibretroCore::s_hw_render_vulkan);
#endif
#ifdef ENABLE_OPENGL
	GLLibretro::SetPacing(enabled && GLLibretro::Active);
#endif
	UpdateFrameLimiter();
}

// The GL half of the same story, and it is not the same story at all, because
// a GL context belongs to one thread while a Vulkan device belongs to none.
// The frontend's context is current on the thread that calls retro_run; the GS
// renders on its own thread, where nothing is current - which is why the GL
// path used to draw nothing at all while the audio played on (ARMSX2 #705).
//
// What the two threads can share is an object space. context_reset runs on the
// frontend's thread with its context current, which is the only moment the core
// can see that context at all - libretro has no GL equivalent of
// retro_hw_render_interface_vulkan - so that is where it is captured. The GS
// thread then builds a context that shares its objects (GLLibretro), renders as
// usual into a texture, and retro_run blits that texture into the frontend's
// framebuffer from the thread that owns it.
//
// None of it exists where the GL renderer is not built: USE_OPENGL is not even
// offered on Apple, where the GS is Metal and Vulkan.
#ifdef ENABLE_OPENGL
static struct retro_hw_render_callback s_gl_hw_render = {};
// The FBO retro_run reads the GS thread's texture through. An FBO is not a
// shared object, so it belongs to the frontend's context and is made on the
// frontend's thread.
static GLuint s_gl_present_fbo = 0;

static void OnGLContextReset(void)
{
	// Runs on: the frontend's video thread, with its context current.
	Error error;
	if (!GLLibretro::CaptureFrontendContext(&error))
	{
		// Nothing to share from, so there is nothing for the GS thread to draw
		// on. Say why - this is the one place that knows - and let the load
		// continue: GSDeviceOGL will fail to open and the core falls back to
		// the null renderer, which is a black screen with a reason in the log
		// rather than a black screen without one.
		log_cb(RETRO_LOG_ERROR, "Failed to capture the frontend's GL context: %s\n",
			error.GetDescription().c_str());
		GLLibretro::Active = false;
	}
	else
	{
		GLLibretro::Active = true;
	}

	s_gl_present_fbo = 0;
	{
		std::lock_guard<std::mutex> lock(s_cpu_queue_lock);
		LibretroCore::s_context_ready.store(true, std::memory_order_release);
	}
	s_cpu_queue_cv.notify_all();
	SetFramePacing(true);
}

static void OnGLContextDestroy(void)
{
	// Runs on: the frontend's video thread, before the frontend destroys its
	// context, while the game keeps going. Stop the handoff first so the GS
	// thread cannot park waiting for a retro_run that is not coming, then have
	// the CPU thread close the GS.
	//
	// That has to be over before this returns: the GS thread's context shares
	// an EGL display with the frontend's, and the frontend ends by terminating
	// it - after which every handle the GS thread holds points into freed
	// driver state.
	SetFramePacing(false);
	{
		std::unique_lock<std::mutex> lock(s_cpu_queue_lock);
		LibretroCore::s_context_ready.store(false, std::memory_order_release);
		s_cpu_queue_cv.notify_all();
		s_cpu_queue_cv.wait(lock, []() {
			return LibretroCore::s_waits_for_gl_context ||
				!LibretroCore::s_vm_thread_running.load(std::memory_order_acquire);
		});
	}

	// A picture nobody took has no texture any more, and its fence goes with
	// the context.
	GLLibretro::Frame frame;
	GLLibretro::TakeFrame(&frame, std::chrono::milliseconds(0));

	// The FBO went with the context; a new one gets made against whatever
	// context_reset hands over next.
	s_gl_present_fbo = 0;
	GLLibretro::ReleaseFrontendContext();
}
#endif // ENABLE_OPENGL

static void OnContextReset(void)
{
	retro_hw_render_interface* iface = nullptr;
	if (!environ_cb(RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE, &iface) || !iface ||
		iface->interface_type != RETRO_HW_RENDER_INTERFACE_VULKAN)
	{
		log_cb(RETRO_LOG_ERROR, "Failed to get Vulkan HW render interface.\n");
		return;
	}
#ifdef ENABLE_VULKAN
	VKLibretro::SetHWRenderInterface(iface);
#endif
	LibretroCore::s_context_ready.store(true, std::memory_order_release);
	SetFramePacing(true);
}

static void OnContextDestroy(void)
{
	SetFramePacing(false);
	LibretroCore::s_context_ready.store(false, std::memory_order_release);
#ifdef ENABLE_VULKAN
	VKLibretro::SetHWRenderInterface(nullptr);
#endif
}

//////////////////////////////////////////////////////////////////////////
// libretro API
//////////////////////////////////////////////////////////////////////////

RETRO_API unsigned retro_api_version(void)
{
	return RETRO_API_VERSION;
}

// Hand the frontend's file system to common/FileSystem. Without it the core
// can only open paths the OS understands, which on Android leaves out
// everything reached through the Storage Access Framework (content:// URIs)
// and everything on a network share - which is to say most of a user's games.
//
// The interface itself, so the trampolines below can reach it: HostVFS::Ops
// is typed in terms of void* handles, because common/ does not get to know
// what libretro is, and casting the frontend's function pointers to that shape
// would be undefined - the truncate one differs in return type, not just in
// pointer types, and the compiler says so. Small forwarders instead.
static retro_vfs_interface* s_vfs = nullptr;

static void InstallFrontendVFS(retro_environment_t cb)
{
	// Descending, because the contract is all-or-nothing: "if the core asks
	// for a newer VFS API version than the frontend supports, the frontend
	// must return false". Asking only for 3 - where stat(), mkdir() and the
	// directory iterator live - would mean a pre-v3 frontend hands back
	// nothing at all rather than the file half, and the Android storage
	// support this exists for is exactly what runs on those.
	unsigned version = 0;
	for (const unsigned wanted : {3u, 2u, 1u})
	{
		retro_vfs_interface_info info = {wanted, nullptr};
		if (cb(RETRO_ENVIRONMENT_GET_VFS_INTERFACE, &info) && info.iface)
		{
			// What the frontend accepted, not what it claims to have. The loop
			// above exists precisely because required_interface_version cannot
			// be relied on to tell us; taking the larger of the two would wire
			// up members on the strength of the same field, and only differs
			// for a frontend that refuses 3 while reporting 3 - which is one
			// contradicting itself, in the direction that crashes.
			version = wanted;
			s_vfs = info.iface;
			break;
		}
	}

	if (!s_vfs)
		return;

	HostVFS::Ops ops = {};
	ops.open = [](const char* path, unsigned mode, unsigned hints) -> void* {
		return s_vfs->open(path, mode, hints);
	};
	ops.close = [](void* handle) { return s_vfs->close(static_cast<retro_vfs_file_handle*>(handle)); };
	ops.size = [](void* handle) -> s64 { return s_vfs->size(static_cast<retro_vfs_file_handle*>(handle)); };
	ops.tell = [](void* handle) -> s64 { return s_vfs->tell(static_cast<retro_vfs_file_handle*>(handle)); };
	ops.seek = [](void* handle, s64 offset, int whence) -> s64 {
		return s_vfs->seek(static_cast<retro_vfs_file_handle*>(handle), offset, whence);
	};
	ops.read = [](void* handle, void* buffer, u64 length) -> s64 {
		return s_vfs->read(static_cast<retro_vfs_file_handle*>(handle), buffer, length);
	};
	ops.write = [](void* handle, const void* buffer, u64 length) -> s64 {
		return s_vfs->write(static_cast<retro_vfs_file_handle*>(handle), buffer, length);
	};
	ops.remove = s_vfs->remove;
	ops.rename = s_vfs->rename;

	// flush() and truncate() are deliberately not wired up: nothing in the
	// tree asks for either through this path.

	if (version >= 3)
	{
		ops.stat = s_vfs->stat;
		ops.mkdir = s_vfs->mkdir;
		ops.opendir = [](const char* dir, bool include_hidden) -> void* {
			return s_vfs->opendir(dir, include_hidden);
		};
		ops.readdir = [](void* handle) { return s_vfs->readdir(static_cast<retro_vfs_dir_handle*>(handle)); };
		ops.dirent_get_name = [](void* handle) {
			return s_vfs->dirent_get_name(static_cast<retro_vfs_dir_handle*>(handle));
		};
		ops.dirent_is_dir = [](void* handle) { return s_vfs->dirent_is_dir(static_cast<retro_vfs_dir_handle*>(handle)); };
		ops.closedir = [](void* handle) { return s_vfs->closedir(static_cast<retro_vfs_dir_handle*>(handle)); };
	}

	HostVFS::Install(ops);

	if (log_cb)
	{
		log_cb(RETRO_LOG_INFO, "Using the frontend's VFS (interface version %u)%s\n", version,
			(version >= 3) ? "" : " - files only, the OS answers for directories and stat()");
	}
}

RETRO_API void retro_set_environment(retro_environment_t cb)
{
	environ_cb = cb;

	struct retro_log_callback log_iface;
	if (cb(RETRO_ENVIRONMENT_GET_LOG_INTERFACE, &log_iface))
		log_cb = log_iface.log;
	else
		log_cb = FallbackLog;

	bool support_no_game = false;
	cb(RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME, &support_no_game);

	InstallFrontendVFS(cb);

	// The core binds no motors of its own - it turns the SDL input source off and
	// takes pads from the frontend - so this is the only route to a vibrator. A
	// frontend that answers still need not have a pad that can rumble; the call
	// just returns false per port in that case, which is not worth reporting.
	struct retro_rumble_interface rumble_iface = {};
	if (cb(RETRO_ENVIRONMENT_GET_RUMBLE_INTERFACE, &rumble_iface))
		rumble_cb = rumble_iface.set_rumble_state;

	PopulateBiosOptions(cb);

	unsigned options_version = 0;
	if (cb(RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION, &options_version) && options_version >= 2)
		cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2, &kOptionsV2);
	else
		cb(RETRO_ENVIRONMENT_SET_VARIABLES, (void*)kCoreVariables);
}

RETRO_API void retro_set_video_refresh(retro_video_refresh_t cb)
{
	video_cb = cb;
}

RETRO_API void retro_set_audio_sample(retro_audio_sample_t cb)
{
	audio_sample_cb = cb;
}

RETRO_API void retro_set_audio_sample_batch(retro_audio_sample_batch_t cb)
{
	audio_batch_cb = cb;
}

RETRO_API void retro_set_input_poll(retro_input_poll_t cb)
{
	input_poll_cb = cb;
}

RETRO_API void retro_set_input_state(retro_input_state_t cb)
{
	input_state_cb = cb;
}

RETRO_API void retro_init(void)
{
	Log::SetConsoleOutputLevel(LOGLEVEL_INFO);
	// Send warnings and errors to the frontend too: that is the only log an end
	// user has. Without this, an emulator-side failure - a shader the GS could
	// not read, a BIOS it did not like - reaches the console sink only, which
	// is a terminal nobody has open, or logcat on Android. The RetroArch log
	// then shows the symptom with no cause: "MTGS::WaitForOpen failed".
	//
	// INFO rather than WARNING, because a core's console sink reaches nobody:
	// the lines that say what the GS device did on its way up - which context
	// was captured, which version was created, which renderer opened - are all
	// Console.WriteLn, and without them a black screen is reported with a log
	// that has nothing in it at all. The frontend decides what it prints:
	// RetroArch shows RETRO_LOG_INFO only at verbose, so this is off by
	// default where it matters and there to be turned on where it does not.
	Log::SetHostOutputLevel(LOGLEVEL_INFO, [](LOGLEVEL level, ConsoleColors, std::string_view message) {
		if (!log_cb)
			return;

		const retro_log_level retro_level = (level <= LOGLEVEL_ERROR) ? RETRO_LOG_ERROR
			: (level == LOGLEVEL_WARNING)                             ? RETRO_LOG_WARN
																	  : RETRO_LOG_INFO;
		log_cb(retro_level, "%.*s\n", static_cast<int>(message.size()), message.data());
	});
	LibretroCore::s_frame_buffer.assign(
		LibretroCore::kFrameWidth * LibretroCore::kFrameHeight, 0);
}

RETRO_API void retro_deinit(void)
{
	// A frontend that never called retro_unload_game (or is unloading the core right after) would leave the
	// CPU thread running into dlclose, where destroying a joinable std::thread aborts the whole app. Finish the
	// shutdown here instead.
	if (LibretroCore::s_cpu_thread.joinable())
		retro_unload_game();

	LibretroCore::s_frame_buffer.clear();
	LibretroCore::s_frame_buffer.shrink_to_fit();
}

RETRO_API void retro_get_system_info(struct retro_system_info* info)
{
	std::memset(info, 0, sizeof(*info));
	info->library_name = "ARMSX2";
	info->library_version = GIT_REV;
	info->valid_extensions = "elf|iso|ciso|chd|cso|zso|bin|mdf|nrg|dump|gz|img|irx|m3u";
	info->need_fullpath = true;
	info->block_extract = true;
}

// The size of the last picture handed to the frontend; 0 until there is one. The GS sizes its canvas to the picture,
// already at its aspect ratio (GSRenderer::ShowField), so it changes with the game's video mode and internal resolution.
static u32 s_picture_width = 0;
static u32 s_picture_height = 0;

static retro_game_geometry GetGeometry()
{
	const bool known = (s_picture_width != 0);
	retro_game_geometry geometry = {};
	geometry.base_width = known ? s_picture_width : LibretroCore::kFrameWidth;
	geometry.base_height = known ? s_picture_height : LibretroCore::kFrameHeight;
	geometry.max_width = LIBRETRO_MAX_CANVAS_WIDTH;
	geometry.max_height = LIBRETRO_MAX_CANVAS_HEIGHT;
	geometry.aspect_ratio =
		known ? static_cast<float>(s_picture_width) / static_cast<float>(s_picture_height) : 4.0f / 3.0f;
	return geometry;
}

// Hands over the picture that waits in the frontend's context, or repeats the last one. A repeat has the size of the
// picture it repeats: RetroArch computes its integer scaling from the size it gets here, not from the geometry.
static void ShowPicture(u32 width, u32 height)
{
	if (width != s_picture_width || height != s_picture_height)
	{
		s_picture_width = width;
		s_picture_height = height;
		retro_game_geometry geometry = GetGeometry();
		environ_cb(RETRO_ENVIRONMENT_SET_GEOMETRY, &geometry);
	}
	video_cb(RETRO_HW_FRAME_BUFFER_VALID, width, height, 0);
}

static void RepeatPicture()
{
	const retro_game_geometry geometry = GetGeometry();
	video_cb(nullptr, geometry.base_width, geometry.base_height, 0);
}

RETRO_API void retro_get_system_av_info(struct retro_system_av_info* info)
{
	std::memset(info, 0, sizeof(*info));
	info->geometry = GetGeometry();
	info->timing.fps = kInitialFrameRate;
	info->timing.sample_rate = 48000.0;
}

RETRO_API void retro_set_controller_port_device(unsigned port, unsigned device)
{
}

RETRO_API void retro_reset(void)
{
	Host::RunOnCPUThread([]() {
		if (VMManager::HasValidVM())
			VMManager::Reset();
	});
}

RETRO_API bool retro_load_game(const struct retro_game_info* game)
{
	// The frontend asks for the rate again with each game.
	s_frontend_fps = s_announced_fps = kInitialFrameRate;

	int format = RETRO_PIXEL_FORMAT_XRGB8888;
	if (!environ_cb(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &format))
	{
		log_cb(RETRO_LOG_ERROR, "XRGB8888 not supported by frontend.\n");
		return false;
	}

	CrashHandler::Install();

	if (!LibretroCore::InitializeConfig())
	{
		log_cb(RETRO_LOG_ERROR, "Failed to initialize config.\n");
		return false;
	}

	ApplyCoreOptions(true);
	if (s_eyetoy_configured)
		RequestCamera();

	VMBootParameters params;
	if (game && game->path)
	{
		LibretroCore::s_content_path = game->path;
		if (StringUtil::EndsWithNoCase(LibretroCore::s_content_path, ".m3u"))
		{
			const std::string first = LoadM3UPlaylist(LibretroCore::s_content_path);
			if (first.empty())
			{
				log_cb(RETRO_LOG_ERROR, "Empty or unreadable m3u playlist.\n");
				// The frontend does not unload a game that did not load.
				retro_unload_game();
				return false;
			}
			params.filename = first;
		}
		else
		{
			s_disk_images = {LibretroCore::s_content_path};
			params.filename = LibretroCore::s_content_path;
		}
		s_disk_index = 0;
		s_disk_ejected = false;
		RegisterDiskControl();
	}
	else
	{
		params.source_type = CDVD_SourceType::NoDisc;
	}
	// fast_boot stays unset: a value here would override the armsx2_fast_boot option.

	s_shutdown_requested.store(false, std::memory_order_release);
	LibretroCore::s_end_reason.clear();
	LibretroCore::s_end_reported = false;

	// Which hardware context to ask for.
	//
	// Neither API is guaranteed to be there. A frontend can be built without
	// Vulkan - RetroArch on webOS is, and answers "Requesting Vulkan context,
	// but RetroArch is not compiled against Vulkan" - and this core can be
	// built without one too, since USE_VULKAN and USE_OPENGL are both options.
	// Asking for one API and giving up when it is refused is how a GL-only
	// frontend ends up on Null GS: a black screen with a pause icon and no
	// error that names the cause.
	//
	// So the answer is a list rather than one request: what the renderer option
	// asked for, then whatever other hardware API this build actually has. The
	// software renderer needs a context too - it presents through the same one
	// - so it takes the same list and keeps its own renderer setting.
	enum class HwApi
	{
		GL,
		Vulkan,
	};

	const int renderer_setting = s_base_settings->GetIntValue("EmuCore/GS", "Renderer",
		static_cast<int>(GSRendererType::Auto));
	[[maybe_unused]] const bool asked_for_gl = (renderer_setting == static_cast<int>(GSRendererType::OGL));

	// On Auto, ask the frontend what it would rather give. A frontend built
	// without Vulkan, or running on a driver it cannot use, answers GL - and
	// then trying Vulkan first only spends a refused request before the list
	// below gets to GL anyway. Where the frontend does not answer, the order
	// stays what it was: Vulkan first, because it is the path this core is
	// furthest along with.
	[[maybe_unused]] bool prefers_gl = false;
	if (renderer_setting == static_cast<int>(GSRendererType::Auto))
	{
		unsigned preferred = RETRO_HW_CONTEXT_NONE;
		if (environ_cb(RETRO_ENVIRONMENT_GET_PREFERRED_HW_RENDER, &preferred))
		{
			prefers_gl = (preferred == RETRO_HW_CONTEXT_OPENGL || preferred == RETRO_HW_CONTEXT_OPENGL_CORE ||
						  preferred == RETRO_HW_CONTEXT_OPENGLES2 || preferred == RETRO_HW_CONTEXT_OPENGLES3 ||
						  preferred == RETRO_HW_CONTEXT_OPENGLES_VERSION);
			log_cb(RETRO_LOG_INFO, "The frontend would rather give a %s context.\n",
				prefers_gl ? "GL" : (preferred == RETRO_HW_CONTEXT_VULKAN ? "Vulkan" : "different"));
		}
	}

	HwApi candidates[2];
	size_t candidate_count = 0;
#ifdef ENABLE_OPENGL
	if (asked_for_gl || prefers_gl)
		candidates[candidate_count++] = HwApi::GL;
#endif
#ifdef ENABLE_VULKAN
	candidates[candidate_count++] = HwApi::Vulkan;
#endif
#ifdef ENABLE_OPENGL
	if (!(asked_for_gl || prefers_gl))
		candidates[candidate_count++] = HwApi::GL;
#endif

	LibretroCore::s_hw_render_gl = false;
	LibretroCore::s_hw_render_vulkan = false;

#ifdef ENABLE_OPENGL
	const auto request_gl = [&]() -> bool {
		s_gl_hw_render = {};
		// The version handed to SET_HW_RENDER is what the frontend asks the
		// driver for, not a floor it may exceed - RetroArch passes it straight
		// through to the context creation call. Asking for the minimum gets
		// exactly the minimum, and everything above it is then missing: on a
		// core profile a driver is not even required to advertise the
		// extensions that were promoted into core, so the capability checks
		// come back empty as well. That is a blank screen with no error worth
		// the name.
		//
		// So ask high and step down. The first one the frontend accepts is the
		// one we get.
		struct GLRequest
		{
			unsigned type;
			unsigned major;
			unsigned minor;
		};
#if defined(__ANDROID__) || defined(USE_GLES)
		// RETRO_HW_CONTEXT_OPENGLES3 is ES 3.0 by definition and ignores the
		// minor entirely - libretro.h says so in as many words. ES 3.1 and
		// above have to go through RETRO_HW_CONTEXT_OPENGLES_VERSION, and
		// GSDeviceOGL wants 3.1 for compute and 3.2 for geometry shaders, so
		// asking the old way could only ever produce a 3.0 context that cannot
		// run the renderer.
		static constexpr GLRequest kRequests[] = {
			{RETRO_HW_CONTEXT_OPENGLES_VERSION, 3, 2},
			{RETRO_HW_CONTEXT_OPENGLES_VERSION, 3, 1},
			{RETRO_HW_CONTEXT_OPENGLES3, 3, 0},
		};
#else
		// GSDeviceOGL needs 3.3 at the very least and uses the 4.3 and 4.5
		// paths when the driver has them - which it only can if the context is
		// one of those in the first place.
		static constexpr GLRequest kRequests[] = {
			{RETRO_HW_CONTEXT_OPENGL_CORE, 4, 6},
			{RETRO_HW_CONTEXT_OPENGL_CORE, 4, 5},
			{RETRO_HW_CONTEXT_OPENGL_CORE, 4, 4},
			{RETRO_HW_CONTEXT_OPENGL_CORE, 4, 3},
			{RETRO_HW_CONTEXT_OPENGL_CORE, 3, 3},
		};
#endif
		s_gl_hw_render.context_reset = OnGLContextReset;
		s_gl_hw_render.context_destroy = OnGLContextDestroy;
		s_gl_hw_render.depth = false;
		s_gl_hw_render.bottom_left_origin = true;
		// Deliberately false, and it matters more than it looks: asking the
		// frontend to preserve the context makes it skip context_destroy when
		// it rebuilds its video driver anyway, and context_destroy is the only
		// notice that arrives while the context is still usable. Without it the
		// GS thread's context can never be let go of, and the picture is stuck
		// until the content is reloaded.
		s_gl_hw_render.cache_context = false;

		// The GS runs on its own thread, so the frontend has to create the
		// context in a way that lets a second thread use it. Without this the
		// GL calls MTGS makes would land on a context that is current
		// somewhere else.
		bool shared_context = true;
		if (!environ_cb(RETRO_ENVIRONMENT_SET_HW_SHARED_CONTEXT, &shared_context))
			log_cb(RETRO_LOG_WARN, "Frontend has no shared GL context; the GS thread may not be able to draw.\n");

		for (const GLRequest& request : kRequests)
		{
			s_gl_hw_render.context_type = static_cast<retro_hw_context_type>(request.type);
			s_gl_hw_render.version_major = request.major;
			s_gl_hw_render.version_minor = request.minor;
			if (environ_cb(RETRO_ENVIRONMENT_SET_HW_RENDER, &s_gl_hw_render))
			{
				log_cb(RETRO_LOG_INFO, "Asked the frontend for a %s %u.%u context.\n",
					request.type == RETRO_HW_CONTEXT_OPENGL_CORE ? "GL core" : "GLES",
					request.major, request.minor);
				LibretroCore::s_hw_render_gl = true;
				return true;
			}
		}

		log_cb(RETRO_LOG_INFO, "Frontend refused every GL context this core can use.\n");
		return false;
	};
#endif // ENABLE_OPENGL
#ifdef ENABLE_VULKAN
	const auto request_vulkan = [&]() -> bool {
		// Load the library first. A frontend that has Vulkan is no use if this
		// machine has no driver to load, and finding that out after the context
		// was accepted would leave nothing to fall back to.
		Error vk_error;
		if (!Vulkan::IsVulkanLibraryLoaded() && !Vulkan::LoadVulkanLibrary(&vk_error))
		{
			log_cb(RETRO_LOG_INFO, "No Vulkan library: %s\n", vk_error.GetDescription().c_str());
			return false;
		}
		static struct retro_hw_render_callback hw_render = {};
		hw_render.context_type = RETRO_HW_CONTEXT_VULKAN;
		hw_render.version_major = 1;
		hw_render.version_minor = 1;
		hw_render.context_reset = OnContextReset;
		hw_render.context_destroy = OnContextDestroy;
		hw_render.cache_context = true;
		if (!environ_cb(RETRO_ENVIRONMENT_SET_HW_RENDER, &hw_render))
		{
			log_cb(RETRO_LOG_INFO, "Frontend refused a Vulkan context.\n");
			return false;
		}

		// The negotiation interface must be registered inside retro_load_game;
		// the frontend invokes it while creating its Vulkan context, after this
		// returns.
		static const struct retro_hw_render_context_negotiation_interface_vulkan neg_iface = {
			RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_VULKAN,
			RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_VULKAN_VERSION,
			GetVulkanApplicationInfo,
			CreateVulkanDevice,
			nullptr, // destroy_device
		};
		environ_cb(RETRO_ENVIRONMENT_SET_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE, (void*)&neg_iface);

		VKLibretro::InstallWraps();
		VKLibretro::Active = true;
		LibretroCore::s_hw_render_vulkan = true;
		return true;
	};
#endif // ENABLE_VULKAN

	bool have_context = false;
	for (size_t i = 0; i < candidate_count && !have_context; ++i)
	{
		switch (candidates[i])
		{
#ifdef ENABLE_OPENGL
		case HwApi::GL:
			have_context = request_gl();
			break;
#endif
#ifdef ENABLE_VULKAN
		case HwApi::Vulkan:
			have_context = request_vulkan();
			break;
#endif
		default:
			break;
		}
	}

	// The renderer setting has to name the API that was actually granted, or
	// the GS would open a device for one and draw into the other's context.
	// Software keeps its own setting: it draws on the CPU and only presents
	// through whichever context this ended up with.
	const bool software = (renderer_setting == static_cast<int>(GSRendererType::SW));
	GSRendererType granted = GSRendererType::Null;
	if (have_context)
	{
		if (LibretroCore::s_hw_render_gl)
			granted = GSRendererType::OGL;
		else
			granted = GSRendererType::VK;
	}
	else
	{
		log_cb(RETRO_LOG_ERROR,
			"No hardware context this core can use; falling back to Null GS. Nothing will be drawn.\n");
	}

	if (!software && granted != static_cast<GSRendererType>(renderer_setting))
	{
		if (have_context)
		{
			log_cb(RETRO_LOG_WARN, "Renderer was set to %s, but the frontend gave a %s context; using that instead.\n",
				renderer_setting == static_cast<int>(GSRendererType::OGL) ? "OpenGL" : "Vulkan",
				granted == GSRendererType::OGL ? "GL" : "Vulkan");
		}
		auto lock = Host::GetSettingsLock();
		s_base_settings->SetIntValue("EmuCore/GS", "Renderer", static_cast<int>(granted));
		VMManager::Internal::LoadStartupSettings();
	}
	else if (software && !have_context)
	{
		auto lock = Host::GetSettingsLock();
		s_base_settings->SetIntValue("EmuCore/GS", "Renderer", static_cast<int>(GSRendererType::Null));
		VMManager::Internal::LoadStartupSettings();
	}

	SysMemory::ReserveMemory();

	LibretroCore::s_cpu_thread = std::thread([params = std::move(params)]() mutable {
		LibretroCore::CPUThreadMain(std::move(params));
	});

	// The negotiation callback (frontend thread, after we return) opens MTGS;
	// global state it depends on comes from CPUThreadInitialize — wait for it.
	LibretroCore::CPUThreadStart start;
	while ((start = LibretroCore::s_cpu_thread_start.load(std::memory_order_acquire)) == LibretroCore::CPUThreadStart::Pending)
		std::this_thread::sleep_for(std::chrono::milliseconds(1));

	if (start == LibretroCore::CPUThreadStart::Failed)
	{
		// The frontend does not unload a game that did not load.
		retro_unload_game();
		return false;
	}
	return true;
}

RETRO_API bool retro_load_game_special(unsigned game_type, const struct retro_game_info* info, size_t num_info)
{
	return false;
}

RETRO_API void retro_unload_game(void)
{
	// The frontend replays the last set_image indefinitely (menu background,
	// duped frames) — retract it and wait for the GPU before the VM teardown
	// below destroys the textures it points at.
#ifdef ENABLE_VULKAN
	if (auto* vulkan = static_cast<retro_hw_render_interface_vulkan*>(VKLibretro::GetHWRenderInterface()))
	{
		vulkan->set_image(vulkan->handle, nullptr, 0, nullptr, vulkan->queue_index);
		vulkan->wait_sync_index(vulkan->handle);
	}
#endif
	SetFramePacing(false);
	s_shutdown_requested.store(true, std::memory_order_release);
	if (VMManager::HasValidVM())
		VMManager::SetState(VMState::Stopping);
	s_cpu_queue_cv.notify_all();
	if (LibretroCore::s_cpu_thread.joinable())
		LibretroCore::s_cpu_thread.join();
	ReleaseCamera();

	{
		// The next game registers settings of its own. The per-game layer left with the VM.
		const auto lock = Host::GetSettingsLock();
		Host::Internal::SetBaseSettingsLayer(nullptr);
		Host::Internal::SetSecretsSettingsLayer(nullptr);
		s_base_settings.reset();
		s_secrets_settings.reset();
	}
	LibretroCore::s_content_path.clear();
	s_picture_width = s_picture_height = 0;
	s_disk_images.clear();
	s_disk_index = 0;
	s_disk_ejected = false;
#ifdef ENABLE_VULKAN
	VKLibretro::Shutdown();
	VKLibretro::Active = false;
#endif
#ifdef ENABLE_OPENGL
	GLLibretro::Shutdown();
	GLLibretro::Active = false;
#endif
	LibretroCore::s_context_ready.store(false, std::memory_order_release);
	LibretroCore::s_cpu_thread_start.store(LibretroCore::CPUThreadStart::Pending, std::memory_order_release);
}

// The CPU thread ends by itself when the game cannot start or go on, and when the console is switched off. The frontend
// would show the last picture for ever, so it is asked, once, to end the game.
static void ReportEndOfGame()
{
	if (LibretroCore::s_end_reported || LibretroCore::s_vm_thread_running.load(std::memory_order_acquire))
		return;

	LibretroCore::s_end_reported = true;
	if (!LibretroCore::s_end_reason.empty())
	{
		// The first line says what is wrong. Those after it are about the menus of the desktop app.
		const std::string reason = LibretroCore::s_end_reason.substr(0, LibretroCore::s_end_reason.find('\n'));
		retro_message message = {reason.c_str(), 600};
		environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE, &message);
	}
	environ_cb(RETRO_ENVIRONMENT_SHUTDOWN, nullptr);
}

RETRO_API void retro_run(void)
{
	input_poll_cb();
	ReportEndOfGame();

	bool options_updated = false;
	if (environ_cb(RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE, &options_updated) && options_updated)
		ApplyCoreOptions(false);
	SyncCamera();

	// M3 input: forward the libretro joypads straight into the DualShock2
	// bind slots (bypasses InputManager entirely).
	if (VMManager::HasValidVM())
	{
		for (unsigned port = 0; port < s_lr_count; port++)
		{
			PadBase* pad = Pad::GetPad(s_lr_pad[port]);
			if (!pad || pad->GetType() != Pad::ControllerType::DualShock2)
				continue;
			static constexpr struct
			{
				unsigned retro;
				u32 ds2;
			} bmap[] = {
				{RETRO_DEVICE_ID_JOYPAD_UP, PadDualshock2::Inputs::PAD_UP},
				{RETRO_DEVICE_ID_JOYPAD_RIGHT, PadDualshock2::Inputs::PAD_RIGHT},
				{RETRO_DEVICE_ID_JOYPAD_DOWN, PadDualshock2::Inputs::PAD_DOWN},
				{RETRO_DEVICE_ID_JOYPAD_LEFT, PadDualshock2::Inputs::PAD_LEFT},
				{RETRO_DEVICE_ID_JOYPAD_X, PadDualshock2::Inputs::PAD_TRIANGLE},
				{RETRO_DEVICE_ID_JOYPAD_A, PadDualshock2::Inputs::PAD_CIRCLE},
				{RETRO_DEVICE_ID_JOYPAD_B, PadDualshock2::Inputs::PAD_CROSS},
				{RETRO_DEVICE_ID_JOYPAD_Y, PadDualshock2::Inputs::PAD_SQUARE},
				{RETRO_DEVICE_ID_JOYPAD_SELECT, PadDualshock2::Inputs::PAD_SELECT},
				{RETRO_DEVICE_ID_JOYPAD_START, PadDualshock2::Inputs::PAD_START},
				{RETRO_DEVICE_ID_JOYPAD_L, PadDualshock2::Inputs::PAD_L1},
				{RETRO_DEVICE_ID_JOYPAD_L2, PadDualshock2::Inputs::PAD_L2},
				{RETRO_DEVICE_ID_JOYPAD_R, PadDualshock2::Inputs::PAD_R1},
				{RETRO_DEVICE_ID_JOYPAD_R2, PadDualshock2::Inputs::PAD_R2},
				{RETRO_DEVICE_ID_JOYPAD_L3, PadDualshock2::Inputs::PAD_L3},
				{RETRO_DEVICE_ID_JOYPAD_R3, PadDualshock2::Inputs::PAD_R3},
			};
			for (const auto& m : bmap)
				pad->Set(m.ds2, input_state_cb(port, RETRO_DEVICE_JOYPAD, 0, m.retro) ? 1.0f : 0.0f);

			// Analog sticks: split each axis into the two directional slots.
			const auto axis = [](s16 v, bool positive) {
				const float f = std::clamp(static_cast<float>(v) / 32767.0f, -1.0f, 1.0f);
				return positive ? std::max(f, 0.0f) : std::max(-f, 0.0f);
			};
			const s16 lx = input_state_cb(port, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_X);
			const s16 ly = input_state_cb(port, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_Y);
			const s16 rx = input_state_cb(port, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT, RETRO_DEVICE_ID_ANALOG_X);
			const s16 ry = input_state_cb(port, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT, RETRO_DEVICE_ID_ANALOG_Y);
			pad->Set(PadDualshock2::Inputs::PAD_L_RIGHT, axis(lx, true));
			pad->Set(PadDualshock2::Inputs::PAD_L_LEFT, axis(lx, false));
			pad->Set(PadDualshock2::Inputs::PAD_L_DOWN, axis(ly, true));
			pad->Set(PadDualshock2::Inputs::PAD_L_UP, axis(ly, false));
			pad->Set(PadDualshock2::Inputs::PAD_R_RIGHT, axis(rx, true));
			pad->Set(PadDualshock2::Inputs::PAD_R_LEFT, axis(rx, false));
			pad->Set(PadDualshock2::Inputs::PAD_R_DOWN, axis(ry, true));
			pad->Set(PadDualshock2::Inputs::PAD_R_UP, axis(ry, false));
		}
	}

	// How long a call waits for the game's next vsync. Longer than a frame of a
	// game below full speed, short enough that the frontend's menu still answers
	// while the game loads or compiles shaders.
	const auto vsync_wait = std::chrono::milliseconds(VMManager::GetState() == VMState::Running ? 100 : 0);

#ifdef ENABLE_VULKAN
	if (LibretroCore::s_hw_render_vulkan)
	{
		// M2: consume the newest GS frame (if any) and hand it to the
		// frontend. The retro_vulkan_image storage must outlive this call --
		// the frontend keeps the pointer for cached-frame replays.
		VKLibretro::Frame frame;
		auto* vulkan = static_cast<retro_hw_render_interface_vulkan*>(VKLibretro::GetHWRenderInterface());
		if (VKLibretro::TakeFrame(&frame, vsync_wait) && vulkan)
		{
			static retro_vulkan_image vkimage;
			vkimage = {};
			vkimage.image_view = frame.view;
			vkimage.image_layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
			vkimage.create_info = {
				VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, nullptr, 0,
				frame.image, VK_IMAGE_VIEW_TYPE_2D, frame.format,
				{VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY,
					VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY},
				{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
			vulkan->set_image(vulkan->handle, &vkimage, 0, nullptr, vulkan->queue_index);
			ShowPicture(frame.width, frame.height);
		}
		else
		{
			RepeatPicture();
		}
	}
	else
#endif
	if (LibretroCore::s_hw_render_gl)
	{
#ifdef ENABLE_OPENGL
		// This thread has the frontend's context current and the GS thread's
		// context shares its objects, so the texture the GS just published can
		// be read straight into the frontend's framebuffer.
		GLLibretro::Frame frame;
		if (s_gl_hw_render.get_current_framebuffer && GLLibretro::TakeFrame(&frame, vsync_wait))
		{
			// Sharing objects does not share ordering: the fence is what says
			// the GS thread's rendering has actually landed rather than just
			// been queued. Waiting on the server side costs this thread
			// nothing - the blit below is what ends up waiting.
			if (frame.fence)
			{
				glWaitSync(frame.fence, 0, GL_TIMEOUT_IGNORED);
				glDeleteSync(frame.fence);
			}

			if (s_gl_present_fbo == 0)
				glGenFramebuffers(1, &s_gl_present_fbo);

			const GLuint target_fbo = static_cast<GLuint>(s_gl_hw_render.get_current_framebuffer());
			glBindFramebuffer(GL_READ_FRAMEBUFFER, s_gl_present_fbo);
			glFramebufferTexture2D(
				GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, frame.texture, 0);
			glReadBuffer(GL_COLOR_ATTACHMENT0);
			glBindFramebuffer(GL_DRAW_FRAMEBUFFER, target_fbo);

			// A blit is masked by both of these, and this context is shared
			// with the GS thread's - whatever either side last set is still
			// set, so say what this one needs rather than assuming.
			glDisable(GL_SCISSOR_TEST);
			glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
			glBlitFramebuffer(0, 0, frame.width, frame.height, 0, 0, frame.width, frame.height,
				GL_COLOR_BUFFER_BIT, GL_NEAREST);

			// bottom_left_origin is set, so the frontend reads the lower-left
			// frame.width x frame.height of its framebuffer - which is exactly
			// where a GL blit to (0,0) lands.
			glBindFramebuffer(GL_READ_FRAMEBUFFER, target_fbo);
			ShowPicture(frame.width, frame.height);
		}
		else
		{
			// Nothing new - still booting, or a duplicate frame.
			RepeatPicture();
		}
#endif
	}
	else
	{
		// Null-GS fallback: placeholder software frame.
		video_cb(LibretroCore::s_frame_buffer.data(), LibretroCore::kFrameWidth,
			LibretroCore::kFrameHeight, LibretroCore::kFrameWidth * sizeof(u32));
	}

	// PAL/NTSC: retro_get_system_av_info runs before the VM boots, so the
	// initial reply assumes NTSC. Once the VM reports a different vertical
	// frequency (PAL 50Hz, progressive modes), update the frontend.
	if (VMManager::HasValidVM())
	{
		const float fps = VMManager::GetFrameRate();
		if (fps > 1.0f && std::abs(fps - s_announced_fps) > 0.25f)
		{
			s_announced_fps = fps;
			struct retro_system_av_info av;
			retro_get_system_av_info(&av);
			av.timing.fps = fps;
			if (environ_cb(RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO, &av))
				s_frontend_fps = fps;
		}
	}
	UpdateFrameLimiter();

	// M3 audio: drain whatever SPU2 mixed since the last retro_run out of the
	// (null-backend) stream ring and hand it to the frontend.
	if (AudioStream* stream = SPU2::GetOutputStream())
	{
		static AudioStream::SampleType fbuf[2048 * 2];
		static s16 abuf[2048 * 2];
		u32 frames;
		while ((frames = stream->PullFrames(fbuf, 2048)) > 0)
		{
			for (u32 i = 0; i < frames * 2; i++)
				abuf[i] = static_cast<s16>(std::clamp(fbuf[i], -1.0f, 1.0f) * 32767.0f);
			const s16* p = abuf;
			while (frames > 0)
			{
				const size_t sent = audio_batch_cb(p, frames);
				p += sent * 2;
				frames -= static_cast<u32>(sent);
				if (!sent)
					break;
			}
		}
	}
}

// Fixed upper bound: SaveState_DownloadState uses a 64 MiB working buffer;
// zstd-compressed zip output is far below that. libretro requires a stable
// size, so report the bound plus slack for headers/screenshot.
static constexpr size_t kSerializeSize = 68 * 1024 * 1024;

RETRO_API size_t retro_serialize_size(void)
{
	return VMManager::HasValidVM() ? kSerializeSize : 0;
}

RETRO_API bool retro_serialize(void* data, size_t size)
{
	if (!VMManager::HasValidVM() || LibretroCore::IsGLContextLost())
		return false;

	// The state freeze needs the GS thread to respond.
	SetFramePacing(false);

	std::vector<u8> buffer;
	bool ok = false;
	Host::RunOnCPUThread([&buffer, &ok]() {
		if (!VMManager::HasValidVM())
			return;
		Error error;
		ok = VMManager::SaveStateToBuffer(&buffer, &error);
		if (!ok)
			Console.ErrorFmt("retro_serialize failed: {}", error.GetDescription());
	}, true);

	SetFramePacing(true);

	if (!ok || sizeof(u64) + buffer.size() > size)
	{
		if (ok)
			log_cb(RETRO_LOG_ERROR, "State (8+%zu bytes) exceeds serialize buffer (%zu).\n", buffer.size(), size);
		return false;
	}

	// Leading u64 length, then the zip. The buffer libretro hands back to
	// retro_unserialize is the full fixed-size block, so the real length has
	// to travel inside it.
	const u64 zip_len = buffer.size();
	std::memcpy(data, &zip_len, sizeof(zip_len));
	std::memcpy(static_cast<u8*>(data) + sizeof(zip_len), buffer.data(), buffer.size());
	return true;
}

RETRO_API bool retro_unserialize(const void* data, size_t size)
{
	if (!VMManager::HasValidVM() || LibretroCore::IsGLContextLost() || size < sizeof(u64))
		return false;

	u64 zip_size;
	std::memcpy(&zip_size, data, sizeof(u64));
	if (zip_size == 0 || zip_size > size - sizeof(u64))
		return false;

	SetFramePacing(false);

	bool ok = false;
	const std::span<const u8> state(static_cast<const u8*>(data) + sizeof(u64), static_cast<size_t>(zip_size));
	Host::RunOnCPUThread([state, &ok]() {
		if (!VMManager::HasValidVM())
			return;
		Error error;
		ok = VMManager::LoadStateFromBuffer(state, &error);
		if (!ok)
			Console.ErrorFmt("retro_unserialize failed: {}", error.GetDescription());
	}, true);

	SetFramePacing(true);

	return ok;
}

RETRO_API void retro_cheat_reset(void)
{
}

RETRO_API void retro_cheat_set(unsigned index, bool enabled, const char* code)
{
}

RETRO_API unsigned retro_get_region(void)
{
	return RETRO_REGION_NTSC;
}

RETRO_API void* retro_get_memory_data(unsigned id)
{
	return nullptr;
}

RETRO_API size_t retro_get_memory_size(unsigned id)
{
	return 0;
}
