// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "Achievements.h"
#include "Arcade/AcGameFile.h"
#include "Autosave.h"
#include "BuildVersion.h"
#include "CDVD/CDVD.h"
#include "CDVD/IsoReader.h"
#include "Counters.h"
#include "DEV9/DEV9.h"
#include "DebugTools/DebugInterface.h"
#include "DebugTools/SymbolImporter.h"
#include "Elfheader.h"
#include "EECycleRate.h"
#include "EECycleRateSampler.h"
#include "EeFpuModel.h"
#include "FastForwardResolution.h"
#include "FW.h"
#include "GS.h"
#include "GSPace.h"
#include "GS/Renderers/Common/GSBackThreadPolicy.h"
#include "GS/Renderers/HW/GSTextureReplacements.h"
#include "AutoTune/AutoTuneApplier.h"
#include "GSDumpReplayer.h"
#include "GameDatabase.h"
#include "GameList.h"
#include "Host.h"
#include "INISettingsInterface.h"
#include "ImGui/FullscreenUI.h"
#include "ImGui/ImGuiOverlays.h"
#include "Input/InputManager.h"
#include "IopBios.h"
#include "IopThread/IopPlacement.h"
#include "IopThread/IopThreadVm.h"
#include "MTGS.h"
#include "MTVU.h"
#include "PINE.h"
#include "DebugTools/PineEntry.h"
#include "DebugTools/PineCheckpoint.h"
#include "DebugTools/PineMachine.h"
#include "DebugTools/PineSession.h"
#include "DebugTools/PineStep.h"
#include "Patch.h"
#include "PerformanceMetrics.h"
#include "PerGameOverrides.h"
#include "Placement/HostView.h"
#include "Placement/PlacementApplier.h"
#include "Placement/PlacementRuntime.h"
#include "Placement/ThreadObserver.h"
#include "Placement/WaitPolicy.h"
#include "R3000A.h"
#include "R5900.h"
#include "Recording/InputRecording.h"
#include "Recording/InputRecordingControls.h"
#include "SIO/Memcard/MemoryCardFile.h"
#include "SIO/Pad/Pad.h"
#include "SIO/Pad/PadScript.h"
#include "SIO/Sio.h"
#include "SIO/Sio0.h"
#include "SIO/Sio2.h"
#include "SPU2/spu2.h"
#include "SupportURLs.h"
#include "USB/USB.h"
#include "Vif_Dynarec.h"
#include "VMManager.h"
#include "VuCachedInterp.h"
#include "ps2/BiosTools.h"
#include "DEV9/ACATA.h"
#include "DEV9/ACATAPI.h"
#include "DEV9/ACCORE.h"
#include "DEV9/ACCardReader.h"
#include "DEV9/ACJV.h"
#include "DEV9/ACMnFlash.h"
#include "DEV9/ACRAM.h"
#include "DEV9/ACSRAM.h"
#include "DEV9/ACUART.h"

#include "common/ARCADE.h"
#include "common/Console.h"
#include "common/Error.h"
#include "common/FileSystem.h"
#include "common/FPControl.h"
#include "common/HostSys.h"
#include "common/Perf.h"
#include "common/ScopedGuard.h"
#include "common/SettingsWrapper.h"
#include "common/SmallString.h"
#include "common/SpinTime.h"
#include "common/StringUtil.h"
#include "common/SHA256.h"
#include "common/Threading.h"
#include "common/Timer.h"
#include "common/emitter/x86emitter.h"

#include "IconsFontAwesome.h"
#include "IconsPromptFont.h"
#include "cpuinfo.h"
#include "discord_rpc.h"
#include "fmt/format.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <condition_variable>
#include <list>
#include <mutex>
#include <sstream>
#include <thread>
#include <common/RedtapeWilCom.h>

#if defined(__linux__)
// Performance-core selection: std::popcount/max_element for the mask, and plain POSIX I/O
// for the sysfs capacity nodes (they report st_size == 0, so buffered reads come back empty).
#include <algorithm>
#include <bit>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <fcntl.h>
#include <sys/prctl.h>
#include <unistd.h>
#endif

#include "GS/PanelClock.h"
#include "GS/PanelRecord.h"
#include "GS/PanelSync.h"
#include "GS/PanelWorkClock.h"
#ifdef __ANDROID__
#include <android/api-level.h>
#include <android/choreographer.h>
#include <android/looper.h>
#include <chrono>
#include <dlfcn.h>
#endif
#ifdef _WIN32
#include "common/RedtapeWindows.h"
#include <objbase.h>
#include <timeapi.h>
#include <powrprof.h>
#include <wil/com.h>
#include <dxgi.h>
#endif

#ifdef __APPLE__
#include <TargetConditionals.h>
#include "common/Darwin/DarwinMisc.h"
#endif

#if defined(__APPLE__) && TARGET_OS_IPHONE
extern "C" void ARMSX2_PostEmulationOnlyStartupReady(void);
#endif

namespace VMManager
{
	static void SetDefaultLoggingSettings(SettingsInterface& si);
	static void UpdateLoggingSettings(SettingsInterface& si);

	static void LogCPUCapabilities();
	static void InitializeCPUProviders();
	static void ShutdownCPUProviders();
	static void UpdateCPUImplementations();
	static void ClampRuntimeConfigToAvailableCPUProviders();

	static void ApplyGameFixes();
	static bool UpdateGameSettingsLayer();
	static void CheckForConfigChanges(const Pcsx2Config& old_config);
	static void CheckForCPUConfigChanges(const Pcsx2Config& old_config);
	static void CheckForGSConfigChanges(const Pcsx2Config& old_config);
	static void CheckForEmulationSpeedConfigChanges(const Pcsx2Config& old_config);
	static void CheckForPatchConfigChanges(const Pcsx2Config& old_config);
	static void CheckForDEV9ConfigChanges(const Pcsx2Config& old_config);
	static void CheckForMemoryCardConfigChanges(const Pcsx2Config& old_config);
	static void CheckForMiscConfigChanges(const Pcsx2Config& old_config);
	static void EnforceAchievementsChallengeModeSettings();
	static void LogUnsafeSettingsToConsole(const std::string& messages);
	static void WarnAboutUnsafeSettings();

	static bool AutoDetectSource(const std::string& filename, Error* error = nullptr);
	static bool OpenArcadeGame(const VMBootParameters& boot_params, Error* error);
	static void CloseArcadeGame();
	static void ApplyArcadeSessionSettings(SettingsInterface& si);
	static u32 GetCRCForPatches();
	static void UpdateDiscDetails(bool booting);
	static std::string GetMemcardFilters();
	static void ClearDiscDetails();
	static void HandleELFChange(bool verbose_patches_if_changed);
	static void UpdateELFInfo(std::string elf_path);
	static void ClearELFInfo();
	static void ReportGameChangeToHost();
	static bool HasBootedELF();
	static bool HasValidOrInitializingVM();
	static void PrecacheCDVDFile();

	static std::string GetCurrentSaveStateFileName(s32 slot, bool backup = false);
	static bool DoLoadState(const char* filename, Error* error = nullptr);
	static void DoSaveState(const char* filename, s32 slot_for_message, bool zip_on_thread, bool backup_old_state, std::function<void(const std::string&)> error_callback);
	static void ZipSaveState(std::unique_ptr<ArchiveEntryList> elist,
		std::unique_ptr<SaveStateScreenshotData> screenshot, const char* filename,
		s32 slot_for_message, bool backup_old_state, std::function<void(const std::string&)> error_callback);
	static void ZipSaveStateInTurn(std::unique_ptr<ArchiveEntryList> elist,
		std::unique_ptr<SaveStateScreenshotData> screenshot, std::list<std::string>::iterator save,
		s32 slot_for_message, bool backup_old_state, std::function<void(const std::string&)> error_callback);

	static void LoadSettings();
	static void LoadCoreSettings(SettingsInterface& si);
	static void ApplyCoreSettings();
	static void LoadInputBindings(SettingsInterface& si, std::unique_lock<std::mutex>& lock);
	static bool HasAnyBindingsForPad(const SettingsInterface& si, u32 port);
	static void WarnAboutUnconfiguredController();
	static void UpdateInhibitScreensaver(bool allow);
	static void AccumulateSessionPlaytime();
	static void ResetResumeTimestamp();
	static void SaveSessionTime(const std::string& prev_serial);

	static float GetTargetSpeedForLimiterMode(LimiterModeType mode);
	static void UpdateLimiterGraphics(bool speed_changed);
	static void ResetFrameLimiter();

	static void SetTimerResolutionIncreased(bool enabled);
	static void SetHardwareDependentDefaultSettings(SettingsInterface& si);
	static void EnsureCPUInfoInitialized();

	static void InitializeDiscordPresence();
	static void ShutdownDiscordPresence();
	static void PollDiscordPresence();
} // namespace VMManager

static constexpr u32 SETTINGS_VERSION = 1;

static std::unique_ptr<INISettingsInterface> s_game_settings_interface;
static std::unique_ptr<INISettingsInterface> s_input_settings_interface;

static bool s_log_block_system_console = false;
static bool s_log_force_file_log = false;

static std::atomic<VMState> s_state{VMState::Shutdown};
static std::atomic_bool s_emulation_only_mode{false};
static std::atomic<u32> s_emulation_only_release_flags{VMManager::EMULATION_ONLY_RELEASE_ALL};
static std::atomic_bool s_boot_patches_applied{false};
static std::atomic_bool s_texture_replacement_startup_complete{false};
static std::atomic_bool s_emulation_only_startup_notification_posted{false};
static bool s_cpu_implementation_changed = false;
static bool s_cpu_providers_initialized = false;
static Threading::ThreadHandle s_vm_thread_handle;

namespace
{
	// Only the CPU thread touches this queue, including when it pumps host events at vsync.
	bool s_inside_execution = false;
	std::atomic<void (*)()> s_interrupt_execution{nullptr};
	std::atomic_bool s_boundary_requested{false};
	std::vector<std::function<void()>> s_after_execution;
}

static bool ArePatchesDisabledByEmulationOnlyMode()
{
	return s_emulation_only_mode.load(std::memory_order_acquire) &&
		(s_emulation_only_release_flags.load(std::memory_order_acquire) & VMManager::EMULATION_ONLY_RELEASE_PATCHES) != 0;
}

// The file names of the saves that are being packed and written, oldest first. A save leaves the list once its file is
// there or it has failed.
static std::list<std::string> s_pending_saves;
static std::mutex s_pending_saves_mutex;
static std::condition_variable s_pending_save_finished;
#ifdef PCSX2_RECOMPILER_TESTS
static bool s_hold_saves_for_tests = false;
#endif

static std::recursive_mutex s_info_mutex;
static std::string s_disc_serial;
static std::string s_disc_elf;
static std::string s_disc_version;
static std::string s_title;
static std::string s_title_en_search;
static std::string s_title_en_replace;
static std::string s_cur_region;
static u32 s_disc_crc;
static u32 s_current_crc;
static u32 s_elf_entry_point = 0xFFFFFFFFu;
static std::string s_elf_path;
static std::string s_elf_digest;
static std::pair<u32, u32> s_elf_text_range;
static bool s_elf_executed = false;
static std::string s_elf_override;
static std::string s_no_disc_serial;
static u32 s_no_disc_crc;
static std::string s_game_settings_override;

// Namco System 246/256 arcade boards (PCSX2x6, see common/ARCADE.h): what the running arcade game's .acgame
// set up, for OpenArcadeGame() and the settings reloads of its session.
std::atomic<bool> Arcade::s_session{false};
std::string ArcadeiLinkID;
static std::string s_arcade_gameid;
static std::string s_arcade_title;
static std::string s_arcade_dongle; // memory card file in slot 1: the game's security dongle
static std::string s_arcade_card;   // memory card file in slot 2, empty for none
static std::string s_arcade_data_directory; // where the game's SRAM is; its flash image goes beside it
static std::string s_arcade_bios;   // the BIOS (in the BIOS folder) the game runs on, empty to search at boot
static std::string s_input_profile_name;
static u32 s_frame_advance_count = 0;
static bool s_fast_boot_requested = false;
static bool s_gs_open_on_initialize = false;

static LimiterModeType s_limiter_mode = LimiterModeType::Nominal;
// The limiter mode the audio volume was last chosen for.
static LimiterModeType s_volume_limiter_mode = LimiterModeType::Nominal;
static bool s_enable_fast_forward_graphics = false;
static bool s_fast_forward_graphics = false;
static bool s_fast_forward_requested = false;
static FastForwardResolution s_fast_forward_resolution;
static u64 s_fast_forward_last_field = 0;

static void ResetFastForwardResolution()
{
	s_fast_forward_resolution = {};
	s_fast_forward_last_field = 0;
}

static void RestartFastForwardResolution()
{
	const bool restore = s_fast_forward_resolution.Native();
	ResetFastForwardResolution();
	if (restore && MTGS::IsOpen())
		MTGS::ApplySettings();
}

static s64 s_limiter_ticks_per_frame = 0;
static u64 s_limiter_frame_start = 0;
// Processing time of the fields, for Dynamic Pacing's processor-late vote. CPU thread.
static PanelSync::WorkClock s_work_clock;
static float s_target_speed = 0.0f;
static bool s_target_speed_can_sync_to_host = false;
static bool s_target_speed_synced_to_host = false;
static bool s_use_vsync_for_timing = false;
static std::atomic_bool s_paced_by_frontend{false};

// Used to track play time. We use a monotonic timer here, in case of clock changes.
static u64 s_session_resume_timestamp = 0;
static u64 s_session_accumulated_playtime = 0;

static bool s_screensaver_inhibited = false;

static bool s_discord_presence_active = false;
static time_t s_discord_presence_time_epoch;
static const char* s_discord_presence_app_id = "1458595419499139094";
static const char* s_discord_presence_large_image_key = "4k-pcsx2";
static const char* s_discord_presence_large_image_text = "PCSX2 PS2 Emulator";

// Making GSDumpReplayer.h dependent on R5900.h is a no-no, since the GS uses it.
extern R5900cpu GSDumpReplayerCpu;

bool VMManager::PerformEarlyHardwareChecks(const char** error)
{
#define COMMON_DOWNLOAD_MESSAGE "ARMSX2 builds can be downloaded from https://armsx2.net/"

#if defined(ARCH_X86)
	// On Windows, this gets called as a global object constructor, before any of our objects are constructed.
	// So, we have to put it on the stack instead.
	cpuinfo_initialize();

	if (!cpuinfo_has_x86_sse4_1())
	{
		*error =
			"PCSX2 requires the Streaming SIMD 4.1 Extensions instruction set, which your CPU does not support.\n\n"
			"SSE4.1 is now a minimum requirement for PCSX2. You should either upgrade your CPU, or use an older build "
			"such as 1.6.0.\n\n" COMMON_DOWNLOAD_MESSAGE;
		return false;
	}

#if _M_SSE >= 0x0501
	if (!cpuinfo_has_x86_avx2())
	{
		*error = "This build of PCSX2 requires the Advanced Vector Extensions 2 instruction set, which your CPU does "
				 "not support.\n\n"
				 "You should download and run the SSE4.1 build of PCSX2 instead, or upgrade to a CPU that supports "
				 "AVX2 to use this build.\n\n" COMMON_DOWNLOAD_MESSAGE;
		return false;
	}
#endif
#elif defined(ARCH_ARM64)
	// Check page size. If it doesn't match, it is a fatal error.
	const size_t runtime_host_page_size = HostSys::GetRuntimePageSize();
	if (__pagesize != runtime_host_page_size)
	{
		*error = "Page size mismatch. This build cannot run on your system.\n\n" COMMON_DOWNLOAD_MESSAGE;
		return false;
	}
#endif

#undef COMMON_DOWNLOAD_MESSAGE
	return true;
}

VMState VMManager::GetState()
{
	return s_state.load(std::memory_order_acquire);
}

#ifdef PCSX2_RECOMPILER_TESTS
void VMManager::Internal::SetLimiterForTests(LimiterModeType mode, float speed, bool enable_fast_forward_graphics)
{
	s_limiter_mode = mode;
	s_target_speed = speed;
	s_enable_fast_forward_graphics = enable_fast_forward_graphics;
	s_fast_forward_requested = true;
	UpdateLimiterGraphics(false);
	s_limiter_ticks_per_frame = static_cast<s64>(GetTickFrequency() / 60);
	s_limiter_frame_start = 1;
}

void VMManager::Internal::SetStateForTests(VMState state)
{
	s_state.store(state, std::memory_order_release);
}

void VMManager::Internal::SetDiscSerialForTests(std::string serial)
{
	s_disc_serial = std::move(serial);
}
#endif

void VMManager::AccumulateSessionPlaytime()
{
	s_session_accumulated_playtime += static_cast<u64>(Common::Timer::GetCurrentValue()) - s_session_resume_timestamp;
}

void VMManager::ResetResumeTimestamp()
{
	s_session_resume_timestamp = static_cast<u64>(Common::Timer::GetCurrentValue());
}

#ifdef __ANDROID__
namespace PanelSync
{
	using Callback = void (*)(std::int64_t, void*);
	struct Choreographer
	{
		AChoreographer* (*instance)() = nullptr;
		void (*post)(AChoreographer*, Callback, void*) = nullptr;
		void (*subscribe)(AChoreographer*, Callback, void*) = nullptr;
		void (*unsubscribe)(AChoreographer*, Callback, void*) = nullptr;

		static Choreographer Load()
		{
			if (android_get_device_api_level() < 30)
				return {};
			void* lib = dlopen("libandroid.so", RTLD_NOW | RTLD_LOCAL);
			if (!lib)
				return {};

			Choreographer api;
			api.instance = reinterpret_cast<decltype(instance)>(dlsym(lib, "AChoreographer_getInstance"));
			api.post = reinterpret_cast<decltype(post)>(dlsym(lib, "AChoreographer_postFrameCallback64"));
			api.subscribe = reinterpret_cast<decltype(subscribe)>(dlsym(lib, "AChoreographer_registerRefreshRateCallback"));
			api.unsubscribe = reinterpret_cast<decltype(unsubscribe)>(dlsym(lib, "AChoreographer_unregisterRefreshRateCallback"));
			if (!api.instance || !api.post || !api.subscribe || !api.unsubscribe)
			{
				dlclose(lib);
				return {};
			}
			// Keep the library loaded for the lifetime of posted callbacks.
			return api;
		}
	};

	struct Beat
	{
		AChoreographer* owner = nullptr;
		std::uintptr_t generation = 0;
		// The vblank's work, ns, for the next field's verdict.
		s64 mode = 0, stamp = 0, vblank = 0;
		// Whether the last field's deadline was moved.
		bool followed = false;
		PanelRate rate;
		PanelClock clock;
		Achieved achieved;
		ModeRequest request;
	};

	static thread_local Beat beat;
	static const Choreographer& Api()
	{
		static const Choreographer api = Choreographer::Load();
		return api;
	}

	// Frame posts cannot be cancelled. A late callback carries a number,
	// never a reference to the VM or to a retired registration.
	static bool Live(void* token)
	{
		return beat.owner && beat.generation == reinterpret_cast<std::uintptr_t>(token);
	}

	static void Tick(std::int64_t stamp, void* token)
	{
		if (!Live(token))
			return;
		beat.stamp = stamp;
		Api().post(beat.owner, Tick, token);
	}

	static void Refresh(std::int64_t mode, void* token)
	{
		if (!Live(token) || beat.mode == mode)
			return;
		beat.mode = mode;
		record.mode.store(mode, std::memory_order_relaxed);
		beat.stamp = 0;
	}

	// A stop of the lock. `forget` for a VM reset or shutdown, or a new display or renderer: the back-off after leaves
	// goes too; a speed toggle or a setting keeps it. `judged`: the screen went to another rate and the verdict stays.
	static void Stop(bool forget, bool judged = false)
	{
		if (forget)
			beat.rate = {};
		else if (!judged)
			beat.rate.stop();
		beat.achieved = {};
		beat.vblank = 0;
		beat.followed = false;
		followed_rate.store(1.0f, std::memory_order_relaxed);
		following.store(Follow::No, std::memory_order_relaxed);
		if (beat.owner)
		{
			AChoreographer* owner = beat.owner;
			beat.owner = nullptr;
			Api().unsubscribe(owner, Refresh, reinterpret_cast<void*>(beat.generation));
			beat.clock = {};
			s_work_clock.reset();
			beat.mode = beat.stamp = 0;
		}
	}
}
#endif

#if defined(__ANDROID__) || defined(PCSX2_RECOMPILER_TESTS)
namespace PanelSync
{
	Reason Eligible()
	{
		const auto& gs = EmuConfig.GS;
		if (VMManager::GetState() != VMState::Running)
			return Reason::NotRunning;
		if (s_limiter_mode != LimiterModeType::Nominal)
			return Reason::LimiterMode;
		if (s_target_speed != 1.0f)
			return Reason::TargetSpeed;
		if (!EmuConfig.GS.PanelSync)
			return Reason::Disabled;
		if (s_target_speed_synced_to_host)
			return Reason::SyncedToHost;
		if (VMManager::IsUsingVSyncForTiming())
			return Reason::VSyncTiming;
		if (!(gs.VsyncQueueSize > 0))
			return Reason::NoQueue;
		if (const Reason chain = Chain(record.present_mode.load(std::memory_order_relaxed), GSIsHardwareRenderer()); chain != Reason::None)
			return chain;
		if (GSGetManualFrameSkip())
			return Reason::FrameSkip;
		if (GSGetMaxPresentInterval())
			return Reason::FrameCap;
		if (!PanelClock::Matches(display_rate.load(std::memory_order_acquire), VMManager::GetFrameRate()))
			return Reason::Mismatch;
		return Reason::None;
	}
}
#endif

#ifdef __ANDROID__
namespace PanelSync
{
	// Only the screen's rate keeps the lock out: it would follow with the screen at the game's.
	static bool AtOtherRate(Reason reason)
	{
		return reason == Reason::Mismatch && PanelClock::Matches(VMManager::GetFrameRate(), VMManager::GetFrameRate());
	}

	// The app's request for the screen's mode, once a field. A pause or a speed toggle leaves it as it is.
	static void Ask(Reason reason)
	{
		if (reason != Reason::NotRunning && reason != Reason::LimiterMode && reason != Reason::TargetSpeed)
			wants_mode.store(beat.request.field(beat.rate, reason == Reason::None || AtOtherRate(reason)), std::memory_order_relaxed);
	}

	// A presentation or display that is not the one the back-off was learnt on.
	static bool Forgets(Reason reason)
	{
		return reason == Reason::Renderer || reason == Reason::Mismatch;
	}

	static s64 Now()
	{
		return std::chrono::duration_cast<std::chrono::nanoseconds>(
			std::chrono::steady_clock::now().time_since_epoch()).count();
	}

	// What the problem report last heard from the frame limiter. CPU thread only.
	struct Shown
	{
		Reason reason = Reason::Count;
		float display = -1.0f, guest = -1.0f;
	};
	static Shown shown;

	// Record whether the frame limiter may follow the panel when that, or the display or game rate,
	// changes. Called on every throttle; it only compares unless something changed.
	static void Note(Reason reason)
	{
		const float display = display_rate.load(std::memory_order_acquire);
		const float guest = VMManager::GetFrameRate();
		if (reason == Reason::None && !beat.rate.following())
			reason = beat.rate.why;
		else if (reason == Reason::None && beat.mode &&
				 !PanelClock::Compatible(beat.mode, std::llround(s_limiter_ticks_per_frame * 1e9 / GetTickFrequency())))
			reason = Reason::Incompatible;
		if (reason == shown.reason && display == shown.display && guest == shown.guest)
			return;
		shown = {reason, display, guest};
		guest_rate.store(guest, std::memory_order_relaxed);
		Record::Change change;
		change.kind = Record::Kind::Limiter;
		change.event = reason == Reason::None;
		change.reason = reason;
		change.display = display;
		change.guest = guest;
		record.Note(change, Now());
	}

	// After a pause or a limiter reset: fresh timing, the same verdict and rate. A state load is a new scene too.
	static void Restart(bool scene = false)
	{
		beat.rate.retrain(scene);
		beat.achieved.restart();
		beat.clock = {};
		s_work_clock.reset();
		beat.stamp = beat.vblank = 0;
		beat.followed = false;
		following.store(Follow::No, std::memory_order_relaxed);
	}

	// At both of the limiter's waits, with the work since the last one; the vsync start's moves the field's deadline.
	// With the screen at another rate it only judges the game against the entry bar.
	static s64 Adjust(bool vsync_start, s64 segment, bool eligible)
	{
		const double ns = 1e9 / GetTickFrequency();
		// A field's work is the vblank before its vsync start and the part up to it.
		if (!vsync_start)
		{
			beat.vblank = std::llround(segment * ns);
			return 0;
		}
		const s64 work = beat.vblank > 0 && segment > 0 ? beat.vblank + std::llround(segment * ns) : 0;
		beat.vblank = 0;
		const s64 field = std::llround(s_limiter_ticks_per_frame * ns);
		PanelSync::GsCost gs;
		gs.cost = PerformanceMetrics::GetGSFieldCost(&gs.window);
		if (!eligible)
		{
			beat.rate.track(work, gs, 0, false, field, field);
			return 0;
		}

		const auto& api = Api();
		if (!beat.owner)
		{
			if (!api.instance || !ALooper_prepare(ALOOPER_PREPARE_ALLOW_NON_CALLBACKS) || !(beat.owner = api.instance()))
				return 0;
			void* token = reinterpret_cast<void*>(++beat.generation);
			api.subscribe(beat.owner, Refresh, token);
			api.post(beat.owner, Tick, token);
		}

		ALooper_pollOnce(0, nullptr, nullptr, nullptr);
		const s64 now = std::chrono::duration_cast<std::chrono::nanoseconds>(
			std::chrono::steady_clock::now().time_since_epoch()).count();
		const s64 sample = GetCPUTicks();
		const s64 deadline = static_cast<s64>(s_limiter_frame_start) + s_limiter_ticks_per_frame * 9 / 10;
		const s64 target = now + std::llround((deadline - sample) * ns);
		beat.clock.offset = phase_offset.load(std::memory_order_relaxed);
		const s64 shift = beat.clock.step(beat.mode, now, beat.stamp, target, field);
		record.Restarted(beat.clock.restarted);
		if (beat.clock.measured)
			record.period.store(beat.clock.measured, std::memory_order_relaxed);
		const s64 ticks = std::llround(shift / ns);
		const s64 applied = std::llround(ticks * ns);
		const bool in = beat.rate.track(work, gs, now - target - applied, beat.clock.restarted == Restart::Late, beat.clock.measured, field);
		const bool followed = in && beat.clock.commit(applied);
		const bool was = std::exchange(beat.followed, followed);
		following.store(!followed ? Follow::No : beat.clock.settled && now <= target + applied + field / 4 ? Follow::Yes : Follow::Moving,
			std::memory_order_relaxed);
		if (beat.achieved.field(in, std::max(now, target + (followed ? applied : 0)), beat.clock.measured, field, work >= 2 * field))
			followed_rate.store(beat.achieved.ratio, std::memory_order_relaxed);
		if (!followed)
		{
			// Fresh lateness for Dynamic Pacing while the clock trains, and once when the lock leaves.
			if (in || was)
				s_work_clock.reset();
			return 0;
		}
		s_limiter_frame_start += ticks;
		return ticks;
	}
}
#endif

void VMManager::SetState(VMState state, bool keep_taps)
{
	// Some state transitions aren't valid.
	const VMState old_state = s_state.load(std::memory_order_acquire);
	pxAssert(state != VMState::Initializing && state != VMState::Shutdown);
#ifdef __ANDROID__
	// A pause keeps the followed rate and phase; the resume restarts the timing through ResetFrameLimiter().
	if (state != VMState::Running && state != VMState::Paused)
		PanelSync::Stop(true);
#endif
	SetTimerResolutionIncreased(state == VMState::Running);
	s_state.store(state, std::memory_order_release);

	if (state != VMState::Stopping && (state == VMState::Paused || old_state == VMState::Paused))
	{
		const bool paused = (state == VMState::Paused);
		if (paused)
		{
			Internal::CancelTurboHold();
			// The IOP stays held for the whole pause, so the debugger and the settings see a still IOP.
			IopThread::OnVmPaused(true);
			if (THREAD_VU1)
				vu1Thread.WaitVU();
			MTGS::WaitGS(false);
			InputManager::PauseVibration();
		}
		else
		{
			PerformanceMetrics::Reset();
			ResetFrameLimiter();
			s_fast_forward_last_field = 0;
			if (!s_fast_forward_resolution.Native() && s_fast_forward_resolution.Sampling())
				ResetFastForwardResolution();
			// What the player tapped while paused was not for the game.
			if (!keep_taps)
				Pad::ForgetUnreadPresses();
			AutoTune::OnResumed();
		}

		// The window in progress spans a stretch of wall time the guest was not running for.
		EECycleRateSampler::OnPauseChanged(paused);

		SPU2::SetOutputPaused(paused);
#ifdef ENABLE_PINE_DEBUGGER
		PineDebug::OnPauseChanged(paused);
#endif
		if (!paused)
			IopThread::OnVmPaused(false);
		Achievements::OnVMPaused(paused);

		UpdateInhibitScreensaver(!paused && EmuConfig.InhibitScreensaver);

		if (paused)
		{
			Host::OnVMPaused();
			AccumulateSessionPlaytime();
		}
		else
		{
			FullscreenUI::OnVMResumed();
			Host::OnVMResumed();
			ResetResumeTimestamp();
		}
	}
	else if (state == VMState::Stopping && old_state == VMState::Running)
	{
		// If stopping, break execution as soon as possible.
		Cpu->ExitExecution();
	}
}

bool VMManager::HasValidVM()
{
	const VMState state = s_state.load(std::memory_order_acquire);
	return (state == VMState::Running || state == VMState::Paused);
}

bool VMManager::HasValidOrInitializingVM()
{
	const VMState state = s_state.load(std::memory_order_acquire);
	return (state >= VMState::Initializing && state <= VMState::Paused);
}

std::string VMManager::GetArcadeGameDataDirectory()
{
	std::unique_lock lock(s_info_mutex);
	return s_arcade_data_directory;
}

std::string VMManager::GetDiscPath()
{
	std::unique_lock lock(s_info_mutex);
	return CDVDsys_GetFile(CDVDsys_GetSourceType());
}

std::string VMManager::GetDiscSerial()
{
	std::unique_lock lock(s_info_mutex);
	return s_disc_serial;
}

std::string VMManager::GetDiscELF()
{
	std::unique_lock lock(s_info_mutex);
	return s_disc_elf;
}

std::string VMManager::GetTitle(bool prefer_en)
{
	std::unique_lock lock(s_info_mutex);
	std::string out = s_title;
	if (prefer_en && !s_title_en_search.empty())
	{
		size_t pos = out.find(s_title_en_search);
		if (pos != out.npos)
			out.replace(pos, s_title_en_search.size(), s_title_en_replace);
	}
	return out;
}

u32 VMManager::GetDiscCRC()
{
	std::unique_lock lock(s_info_mutex);
	return s_disc_crc;
}

std::string VMManager::GetDiscVersion()
{
	std::unique_lock lock(s_info_mutex);
	return s_disc_version;
}

u32 VMManager::GetCurrentCRC()
{
	return s_current_crc;
}

const std::string& VMManager::GetCurrentELFDigest()
{
	return s_elf_digest;
}

const std::string& VMManager::GetCurrentELF()
{
	return s_elf_path;
}

// Identity of the CPU thread, for IsOnCPUThread(). The CPU thread owns EmuConfig and is the
// sole producer into the MTGS ring, so a good deal of core state may only be touched from it;
// this backs the dev asserts that catch a frontend calling in from its UI thread instead of
// marshalling via Host::RunOnCPUThread().
static std::atomic<std::thread::id> s_cpu_thread_id{};

bool VMManager::Internal::IsOnCPUThread()
{
	const std::thread::id owner = s_cpu_thread_id.load(std::memory_order_acquire);

	// Permissive before CPUThreadInitialize() and after CPUThreadShutdown(): during startup and
	// teardown there is no CPU thread to marshal onto, and the frontends legitimately drive core
	// setup inline (e.g. VMManager::ApplySettings before the first Initialize). Test harnesses
	// which never register a CPU thread at all are covered by the same allowance.
	if (owner == std::thread::id())
		return true;

	return owner == std::this_thread::get_id();
}

#ifdef PCSX2_RECOMPILER_TESTS
void VMManager::Internal::SetCPUThreadForTests(bool registered)
{
	s_cpu_thread_id.store(registered ? std::this_thread::get_id() : std::thread::id(), std::memory_order_release);
}

void VMManager::Internal::HoldSavesForTests(bool hold)
{
	std::unique_lock lock(s_pending_saves_mutex);
	s_hold_saves_for_tests = hold;
	s_pending_save_finished.notify_all();
}
#endif

// EnableVUAot in the global settings (the base layer, whatever a game's settings say).
static bool GetGlobalVuAot()
{
	return Host::GetBaseBoolSettingValue("EmuCore/CPU/Recompiler", "EnableVUAot", Pcsx2Config::RecompilerOptions().EnableVUAot);
}

bool VMManager::Internal::CPUThreadInitialize(bool enable_fast_forward_graphics)
{
#ifdef __linux__
	// Only the interactive apps opt in. Runners also use Unlimited to measure a specific scale.
	s_enable_fast_forward_graphics = enable_fast_forward_graphics;
#endif
	Threading::SetNameOfCurrentThread("CPU Thread");
	s_cpu_thread_id.store(std::this_thread::get_id(), std::memory_order_release);
	PerformanceMetrics::SetCPUThread(Threading::ThreadHandle::GetForCallingThread());
	ThreadObserver::RegisterCallingThread(ThreadObserver::Role::EE);

	// On Win32, we have a bunch of things which use COM (e.g. SDL, XAudio2, etc).
	// We need to initialize COM first, before anything else does, because otherwise they might
	// initialize it in single-threaded/apartment mode, which can't be changed to multithreaded.
#ifdef _WIN32
	HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
	if (FAILED(hr))
	{
		Host::ReportErrorAsync("Error", fmt::format("CoInitializeEx() failed: {:08X}", hr));
		return false;
	}
#endif

	// Use the default rounding mode, just in case it differs on some platform.
	FPControlRegister::SetCurrent(FPControlRegister::GetDefault());

	if (!cpuinfo_initialize())
		Console.Error("cpuinfo_initialize() failed.");

#ifdef _M_X86
	x86Emitter::use_avx = g_cpu.vectorISA >= ProcessorFeatures::VectorISA::AVX;
#endif

	LogCPUCapabilities();

	if (!SysMemory::Allocate())
	{
		Host::ReportErrorAsync("Error", "Failed to allocate VM memory.");
		return false;
	}

	InitializeCPUProviders();

	USBinit();

	// We want settings loaded so we choose the correct renderer for big picture mode.
	// This also sorts out input sources.
	LoadSettings();
	vuAotNoteGlobalSetting(GetGlobalVuAot());
	Console.WriteLn(
		"@@CPU_BACKEND@@ code_generation=%d ee_rec=%d iop_rec=%d vu0_rec=%d vu1_rec=%d fastmem=%d mtvu=%d",
		SysMemory::HasCodeMemory() ? 1 : 0,
		EmuConfig.Cpu.Recompiler.EnableEE ? 1 : 0,
		EmuConfig.Cpu.Recompiler.EnableIOP ? 1 : 0,
		EmuConfig.Cpu.Recompiler.EnableVU0 ? 1 : 0,
		EmuConfig.Cpu.Recompiler.EnableVU1 ? 1 : 0,
		EmuConfig.Cpu.Recompiler.EnableFastmem ? 1 : 0,
		EmuConfig.Speedhacks.vuThread ? 1 : 0);

	if (EmuConfig.Achievements.Enabled && !Achievements::IsActive())
		Achievements::Initialize();

	ReloadPINE();

	if (EmuConfig.EnableDiscordPresence)
		InitializeDiscordPresence();

	// Check for advanced settings status and warn the user if its enabled
	if (Host::GetBaseBoolSettingValue("UI", "ShowAdvancedSettings", false))
		Console.Warning("Settings: Advanced Settings are enabled; only proceed if you know what you're doing! No support will be provided if you have the option enabled.");

	return true;
}

void VMManager::Internal::CPUThreadShutdown()
{
	ShutdownDiscordPresence();

	// The setting is off until the settings are loaded again. Achievements::Shutdown() ends hardcore mode, and the
	// ReloadPINE() that follows, at once or after this function, would open the server with nobody left to close it.
	EmuConfig.EnablePINE = false;
	PINEServer::Deinitialize();

	Achievements::Shutdown(false);

	InputManager::CloseSources();
	WaitForSaveStateFlush();

	PerformanceMetrics::SetCPUThread(Threading::ThreadHandle());
	ThreadObserver::UnregisterCallingThread(ThreadObserver::Role::EE);
	PerformanceMetrics::AdpfShutdown(); // ADPF: close the hint session on VM shutdown (Android)

	// On Android this runs at the end of every game, not once at app exit as on desktop, and the
	// settings screen lists the USB devices from this registry between games. Emptying it here left
	// that list with nothing but "Not Connected" after the first game until the app restarted (#752).
	// The registry only holds device factories, filled once at app start (native-lib's initialize);
	// a game's own devices are closed by USBclose().
#if !defined(__ANDROID__)
	USBshutdown();
#endif

	MTGS::ShutdownThread();
	GSJoinSnapshotThreads();

	ShutdownCPUProviders();

	SysMemory::Release();

#ifdef _WIN32
	CoUninitialize();
#endif

#if !defined(__ANDROID__) && !(defined(__APPLE__) && TARGET_OS_IPHONE)
	// On Android and iOS the app lives on after this. It calls FlushPendingRequests() before it ends or sleeps.
	Achievements::WaitForSubmissions(10.0f);
#endif

	// Ensure emulog gets flushed.
	Log::SetFileOutputLevel(LOGLEVEL_NONE, std::string());

	R5900SymbolImporter.ShutdownWorkerThread();

	// Last: everything above still runs as the CPU thread and may hit an IsOnCPUThread() assert.
	s_cpu_thread_id.store(std::thread::id(), std::memory_order_release);
}

void VMManager::Internal::SetFileLogPath(std::string path)
{
	s_log_force_file_log = Log::SetFileOutputLevel(LOGLEVEL_DEBUG, std::move(path));
}

void VMManager::Internal::SetBlockSystemConsole(bool block)
{
	s_log_block_system_console = block;
}

void VMManager::UpdateLoggingSettings(SettingsInterface& si)
{
#ifdef _DEBUG
	constexpr LOGLEVEL level = LOGLEVEL_DEBUG;
#else
	const LOGLEVEL level = (IsDevBuild || si.GetBoolValue("Logging", "EnableVerbose", false)) ? LOGLEVEL_DEV : LOGLEVEL_INFO;
#endif

	const bool system_console_enabled = !s_log_block_system_console && si.GetBoolValue("Logging", "EnableSystemConsole", false);
	const bool log_window_enabled = !s_log_block_system_console && si.GetBoolValue("Logging", "EnableLogWindow", false);
	const bool file_logging_enabled = s_log_force_file_log || si.GetBoolValue("Logging", "EnableFileLogging", true);

	if (system_console_enabled != Log::IsConsoleOutputEnabled())
		Log::SetConsoleOutputLevel(system_console_enabled ? level : LOGLEVEL_NONE);

		// Debug console only exists on Windows.
#ifdef _WIN32
	const bool debug_console_enabled = IsDebuggerPresent() && si.GetBoolValue("Logging", "EnableDebugConsole", false);
	Log::SetDebugOutputLevel(debug_console_enabled ? level : LOGLEVEL_NONE);
#else
	constexpr bool debug_console_enabled = false;
#endif

	const bool timestamps_enabled = si.GetBoolValue("Logging", "EnableTimestamps", true);
	Log::SetTimestampsEnabled(timestamps_enabled);

	const bool any_logging_sinks = system_console_enabled || log_window_enabled || file_logging_enabled || debug_console_enabled;

	const bool ee_console_enabled = any_logging_sinks && si.GetBoolValue("Logging", "EnableEEConsole", false);
	ConsoleLogging.eeConsole.Enabled = ee_console_enabled;

	ConsoleLogging.iopConsole.Enabled = any_logging_sinks && si.GetBoolValue("Logging", "EnableIOPConsole", false);
	TraceLogging.IOP.R3000A.Enabled = true;
	TraceLogging.IOP.COP2.Enabled = true;
	TraceLogging.IOP.Memory.Enabled = true;
	TraceLogging.SIF.Enabled = true;

	// Input Recording Logs
	ConsoleLogging.recordingConsole.Enabled = any_logging_sinks && si.GetBoolValue("Logging", "EnableInputRecordingLogs", true);
	ConsoleLogging.controlInfo.Enabled = any_logging_sinks && si.GetBoolValue("Logging", "EnableControllerLogs", false);

	// Sync the trace settings with the config.
	EmuConfig.Trace.SyncToConfig();
	// Set the output level if file logging or trace logs have changed.
	if (file_logging_enabled != Log::IsFileOutputEnabled() || (EmuConfig.Trace.Enabled && Log::GetMaxLevel() < LOGLEVEL_TRACE))
	{
		std::string path = Path::Combine(EmuFolders::Logs, "emulog.txt");
		Log::SetFileOutputLevel(file_logging_enabled ? EmuConfig.Trace.Enabled ? LOGLEVEL_TRACE : level : LOGLEVEL_NONE, std::move(path));
	}
}

void VMManager::SetDefaultLoggingSettings(SettingsInterface& si)
{
	si.SetBoolValue("Logging", "EnableSystemConsole", false);
	si.SetBoolValue("Logging", "EnableFileLogging", true);
	si.SetBoolValue("Logging", "EnableTimestamps", true);
	si.SetBoolValue("Logging", "EnableEESIOInput", false);
	si.SetBoolValue("Logging", "EnableVerbose", false);
	si.SetBoolValue("Logging", "EnableEEConsole", false);
	si.SetBoolValue("Logging", "EnableIOPConsole", false);
	si.SetBoolValue("Logging", "EnableInputRecordingLogs", true);
	si.SetBoolValue("Logging", "EnableControllerLogs", false);

	EmuConfig.Trace.Enabled = false;
	EmuConfig.Trace.EE.bitset = 0;
	EmuConfig.Trace.IOP.bitset = 0;
	EmuConfig.Trace.MISC.bitset = 0;
}

bool VMManager::Internal::CheckSettingsVersion()
{
	SettingsInterface* bsi = Host::Internal::GetBaseSettingsLayer();

	uint settings_version;
	return (bsi->GetUIntValue("UI", "SettingsVersion", &settings_version) && settings_version == SETTINGS_VERSION);
}

// A settings file marks itself with this key in [UI] once the lag default has been dealt with: SetDefaultSettings sets it
// in a new file, and MigrateSettings sets it after moving an old one.
static constexpr const char* IOP_THREAD_LAG_MIGRATED_KEY = "IopThreadLagMigrated";

// What iopThreadLag defaulted to before it became one frame (IopThread::kDefaultSettingLag). A file made then holds this
// exact value, so it is a stored default and not a choice. Kept as a number of its own: IopThread::kDefaultLag, which
// has the same value, is the tight bound the lag rules use, and has to be free to move without moving this.
static constexpr int IOP_THREAD_LAG_OLD_DEFAULT = 24576;

// The same for the three thread choices (VU1ThreadChoice, IOPThreadChoice, GSSplitChoice), which replaced the on/off
// keys vuThread, iopThread and GSBackThreadMode. Those keys are dropped: most files hold the value a default wrote, not
// one the player chose, and nobody is to stay forced by it. IopThreadNarrowTierMigrated marked a move of iopThread.
static constexpr const char* THREAD_CHOICES_MIGRATED_KEY = "ThreadChoicesMigrated";

bool VMManager::Internal::MigrateSettings(SettingsInterface& bsi)
{
	bool changed = false;

	if (!bsi.GetBoolValue("UI", IOP_THREAD_LAG_MIGRATED_KEY, false))
	{
		bsi.SetBoolValue("UI", IOP_THREAD_LAG_MIGRATED_KEY, true);
		changed = true;

		int lag = 0;
		if (bsi.GetIntValue("EmuCore/Speedhacks", "iopThreadLag", &lag) && lag == IOP_THREAD_LAG_OLD_DEFAULT)
			bsi.SetIntValue("EmuCore/Speedhacks", "iopThreadLag", IopThread::kDefaultSettingLag);
	}

	if (!bsi.GetBoolValue("UI", THREAD_CHOICES_MIGRATED_KEY, false))
	{
		bsi.SetBoolValue("UI", THREAD_CHOICES_MIGRATED_KEY, true);
		changed = true;

		bsi.DeleteValue("EmuCore/Speedhacks", "vuThread");
		bsi.DeleteValue("EmuCore/Speedhacks", "iopThread");
		bsi.DeleteValue("EmuCore/GS", "GSBackThreadMode");
		bsi.DeleteValue("UI", "IopThreadNarrowTierMigrated");
	}

	return changed;
}

bool VMManager::Internal::MigrateGameSettings(SettingsInterface& gsi)
{
	// vuThread and iopThread were true or false; GSBackThreadMode was a number, 0 for off and any other for on.
	struct OldKey
	{
		const char* section;
		const char* key;
		const char* choice;
		bool number;
	};
	static constexpr OldKey old_keys[] = {
		{"EmuCore/Speedhacks", "vuThread", "VU1ThreadChoice", false},
		{"EmuCore/Speedhacks", "iopThread", "IOPThreadChoice", false},
		{"EmuCore/GS", "GSBackThreadMode", "GSSplitChoice", true},
	};

	bool changed = false;
	for (const OldKey& k : old_keys)
	{
		std::string text;
		if (!gsi.GetStringValue(k.section, k.key, &text))
			continue;
		gsi.DeleteValue(k.section, k.key);
		changed = true;
		if (gsi.ContainsValue(k.section, k.choice))
			continue;

		const auto on_off = [&k](std::string_view t) -> std::optional<bool> {
			if (t.empty())
				return std::nullopt;
			if (!k.number)
				return StringUtil::FromChars<bool>(t);
			const std::optional<int> mode = StringUtil::FromChars<int>(t);
			return mode ? std::optional<bool>(*mode != 0) : std::nullopt;
		};
		std::optional<bool> on = on_off(text);

		// An auto-tune Change line (lever|section|key|original|new|gain) whose new value is what the file holds says
		// auto-tune wrote it. The original, =<text> or ~ for no key, is what the player had.
		for (const auto& [name, line] : gsi.GetKeyValueList("AutoTune"))
		{
			const std::vector<std::string_view> f = StringUtil::SplitString(line, '|', false);
			if (!name.starts_with("Change.") || f.size() != 6 || f[1] != k.section || f[2] != k.key || on_off(f[4]) != on)
				continue;
			on = f[3].starts_with('=') ? on_off(f[3].substr(1)) : std::nullopt;
			break;
		}

		if (on)
			gsi.SetIntValue(k.section, k.choice, static_cast<int>(*on ? ThreadSetting::On : ThreadSetting::Off));
	}
	return changed;
}

void VMManager::Internal::LoadStartupSettings()
{
	SettingsInterface* bsi = Host::Internal::GetBaseSettingsLayer();
	EmuFolders::LoadConfig(*bsi);
	EmuFolders::EnsureFoldersExist();

	// Redirect perf jitdump (Linux ProfileWithPerfJitDump builds) out of /tmp
	// into the cache dir; the dump can be hundreds of MB and tmpfs /tmp on
	// embedded targets fills up. No-op on non-jitdump builds.
	Perf::SetJitDumpDir(EmuFolders::Cache);

	// We need to create the console window early, otherwise it appears behind the main window.
	UpdateLoggingSettings(*bsi);

#ifdef ENABLE_RAINTEGRATION
	// RAIntegration switch must happen before the UI is created.
	if (Host::GetBaseBoolSettingValue("Achievements", "UseRAIntegration", false))
		Achievements::SwitchToRAIntegration();
#endif
}

void VMManager::SetDefaultSettings(
	SettingsInterface& si, bool folders, bool core, bool controllers, bool hotkeys, bool ui)
{
	FPControlRegisterBackup fpcr_backup(FPControlRegister::GetDefault());

	if (si.GetUIntValue("UI", "SettingsVersion", 0u) != SETTINGS_VERSION)
		si.SetUIntValue("UI", "SettingsVersion", SETTINGS_VERSION);

	if (folders)
		EmuFolders::SetDefaults(si);
	if (core)
	{
		Pcsx2Config temp_config;
		SettingsSaveWrapper ssw(si);
		temp_config.LoadSave(ssw);

		// The defaults just written are the current ones, so nothing in this file needs MigrateSettings. The
		// host-dependent ones follow just below (SetHardwareDependentDefaultSettings).
		si.SetBoolValue("UI", IOP_THREAD_LAG_MIGRATED_KEY, true);
		si.SetBoolValue("UI", THREAD_CHOICES_MIGRATED_KEY, true);

		// Settings not part of the Pcsx2Config struct.
		si.SetBoolValue("EmuCore", "EnableFastBoot", true);

		SetHardwareDependentDefaultSettings(si);
		SetDefaultLoggingSettings(si);
	}
	if (controllers)
	{
		Pad::SetDefaultControllerConfig(si);
		USB::SetDefaultConfiguration(&si);
	}
	if (hotkeys)
		Pad::SetDefaultHotkeyConfig(si);
	if (ui)
		Host::SetDefaultUISettings(si);
}

void VMManager::LoadSettings()
{
	// Switch the rounding mode back to the system default for loading settings.
	// We might have a different mode, because this can be called during setting updates while a VM is active,
	// and the rounding mode has an impact on the conversion of floating-point values to/from strings.
	FPControlRegisterBackup fpcr_backup(FPControlRegister::GetDefault());

	std::unique_lock<std::mutex> lock = Host::GetSettingsLock();
	SettingsInterface* si = Host::GetSettingsInterface();
	LoadCoreSettings(*si);
	Pad::LoadConfig(*si);
	Host::LoadSettings(*si, lock);
	InputManager::ReloadSources(*si, lock);
	LoadInputBindings(*si, lock);
	UpdateLoggingSettings(*si);

	// Apply runtime perf-dump gate from Profiler config (no-op on
	// non-USE_PERF_JITDUMP builds).
	Perf::SetJitDumpEnabled(EmuConfig.Profiler.EnablePerfDump);

	if (HasValidOrInitializingVM())
	{
		WarnAboutUnsafeSettings();
		ApplyGameFixes();
		// After the database: the IOP thread, the GS split and the VU1 thread as the thread placement decides them.
		Placement::ResolveStructure(EmuConfig);

		// After the database, because a database cycle rate can change the answer. Logged once
		// per apply; the governor resolves this itself every window without logging.
		EECycleRate::LogResolvedEligibility();
	}
}

void VMManager::ReloadInputSources()
{
	FPControlRegisterBackup fpcr_backup(FPControlRegister::GetDefault());
	std::unique_lock<std::mutex> lock = Host::GetSettingsLock();
	SettingsInterface* si = Host::GetSettingsInterface();
	InputManager::ReloadSources(*si, lock);

	// skip loading bindings if we're not running, since it'll get done on startup anyway
	if (HasValidVM())
		LoadInputBindings(*si, lock);
}

void VMManager::ReloadInputBindings(bool force)
{
	// skip loading bindings if we're not running, since it'll get done on startup anyway
	if (!force && !HasValidVM())
		return;

	FPControlRegisterBackup fpcr_backup(FPControlRegister::GetDefault());
	std::unique_lock<std::mutex> lock = Host::GetSettingsLock();
	SettingsInterface* si = Host::GetSettingsInterface();
	LoadInputBindings(*si, lock);
}

// Caller holds the settings lock. A saved trial has the same key as a manual
// setting. Its Change record identifies who put the current value there.
static bool GovernorClaim(bool pacing)
{
	const auto key = AutoTune::KeyForLever(AutoTuneLever::EeGovernor);
	const SettingsInterface* game = Host::Internal::GetGameSettingsLayer();
	const SettingsInterface* trial = Host::Internal::GetAutoTuneSettingsLayer();
	if (!pacing)
		return (game && game->ContainsValue(key.section, key.key)) || (trial && trial->ContainsValue(key.section, key.key));

	if (!game || !game->GetBoolValue(key.section, key.key, false))
		return false;
	for (const AutoTune::Change& change : AutoTune::ReadChanges(*game))
	{
		if (change.lever == AutoTuneLever::EeGovernor && change.section == key.section && change.key == key.key &&
			AutoTune::SameValue(change.value, "true"))
			return false;
	}
	return true;
}

void VMManager::LoadCoreSettings(SettingsInterface& si)
{
	SettingsLoadWrapper slw(si);
	EmuConfig.LoadSave(slw);
	if (!HasValidVM() || EmuConfig.TextureDumpingChoice == EmuConfig.GS.DumpReplaceableTextures)
		EmuConfig.TextureDumpingChoice.reset();
	else if (EmuConfig.TextureDumpingChoice.has_value())
		EmuConfig.GS.DumpReplaceableTextures = *EmuConfig.TextureDumpingChoice;
	UpdateCurrentAspectRatio();
#if defined(__ANDROID__)
	// Both full settings loads and ELF changes resolve the two INI layers here.
	FileMcd_ValidateSlots(EmuConfig, EmuFolders::MemoryCards, s_disc_serial);

	// Android chooses presentation automatically. Ignore old VSync choices in
	// both the base and game layers, including legacy CRC-only game files.
	EmuConfig.GS.VsyncEnable = false;
	// Panel Sync replaces it there; it retimed the game to the host refresh.
	EmuConfig.EmulationSpeed.SyncToHostRefreshRate = false;
#endif

	// A game file's UserHackOverrides replaces the base mask outright, and the
	// player's global claims still stand here.
	if (SettingsInterface* base = Host::Internal::GetBaseSettingsLayer(); base && base != &si)
		EmuConfig.GS.UserHackOverrides |= static_cast<u32>(base->GetIntValue("EmuCore/GS", "UserHackOverrides", 0));

	// A hack key sitting in the per-game file is a claim on that hack, whether or not
	// a frontend also wrote the mask — only iOS does. This is what makes MaskUserHacks()
	// below spare it, so the value survives long enough for the database to be told to
	// leave it alone.
	//
	// A per-game EECycleRate equal to the global one still pins the rate.
	// The governor claim depends on the pacing decision in ApplyGameFixes.
	EmuConfig.PerGameClaimsEECycleRate = false;
	if (const SettingsInterface* game_layer = Host::Internal::GetGameSettingsLayer())
	{
		const PerGameOverrides overrides = ComputePerGameOverrides(*game_layer);
		ApplyGSHardwareClaims(EmuConfig.GS, si, overrides);
		EmuConfig.PerGameClaimsEECycleRate = overrides.Has(SpeedHack::EECycleRate);
	}

	Patch::ApplyPatchSettingOverrides();

	// Achievements hardcore mode disallows setting some configuration options.
	EnforceAchievementsChallengeModeSettings();

	// Remove any user-specified hacks in the config (we don't want stale/conflicting values when it's globally disabled).
#if defined(__ANDROID__)
	EmuConfig.GS.MaskUserHacks(true, si.GetBoolValue("EmuCore/GS", "AndroidIndividualHardwareFixes", false));
#else
	EmuConfig.GS.MaskUserHacks();
#endif
	EmuConfig.GS.MaskUpscalingHacks();

	// DEBUG (ARM64): the microVU1-vs-interpreter shadow differential needs VU1 to run
	// synchronously on the CPU thread, so force MTVU off when MVU_DIFF is set.
	static const bool s_mvu_diff_env = (std::getenv("MVU_DIFF") != nullptr);
	if (s_mvu_diff_env)
		EmuConfig.Speedhacks.VU1ThreadChoice = ThreadSetting::Off;

	// The 4 GB fastmem reservation can fail outright on a low VA device, and the
	// INI still says fastmem is on, so every reload from here turns it back on
	// against a base that was never mapped. The flag is sticky for the life of
	// the process. It belongs here rather than at the call sites: it used to be
	// re-applied by hand after each load, and the ELF change path was missed.
	if (vtlb_FastmemAreaUnavailable() && EmuConfig.Cpu.Recompiler.EnableFastmem)
	{
		EmuConfig.Cpu.Recompiler.EnableFastmem = false;

		static bool s_warned_fastmem_reload = false;
		if (!s_warned_fastmem_reload)
		{
			s_warned_fastmem_reload = true;
			Console.Warning("Fastmem re-disabled after settings reload (area allocation previously failed)");
		}
	}

	ClampRuntimeConfigToAvailableCPUProviders();

	if (Arcade::IsActive())
		ApplyArcadeSessionSettings(si);
#ifdef ENABLE_PINE_DEBUGGER
	PineDebug::Entry::Internal::ApplySettings();
#endif
}

// What an arcade board is, laid over the player's settings for as long as its game runs. Nothing is
// written back: the player's own BIOS, memory cards and multitap are all there again for the next game.
void VMManager::ApplyArcadeSessionSettings(SettingsInterface& si)
{
	// The board's own BIOS: the one OpenArcadeGame() found the game runs on (FindArcadeBiosFor), else the one
	// the player picked; empty = the best COH-H dump in the BIOS folder (LoadBIOS).
	EmuConfig.BaseFilenames.Bios = !s_arcade_bios.empty() ? s_arcade_bios : si.GetStringValue("Filenames", "ArcadeBIOS", "");

	// mc0: holds the game's security dongle, mc1: a second card only a few games read (Soul Calibur
	// II's Conquest card), or nothing.
	EmuConfig.Mcd[0].Enabled = true;
	EmuConfig.Mcd[0].Type = MemoryCardType::File;
	EmuConfig.Mcd[0].Filename = s_arcade_dongle;
	EmuConfig.Mcd[1].Enabled = !s_arcade_card.empty();
	EmuConfig.Mcd[1].Type = MemoryCardType::File;
	EmuConfig.Mcd[1].Filename = s_arcade_card;

	// A multitap would move the dongle away from the port the board reads it on.
	EmuConfig.Pad.MultitapPort0_Enabled = false;
	EmuConfig.Pad.MultitapPort1_Enabled = false;

	// The boards have more RAM than a console (a System 256 game needs 64MB EE and 4MB IOP), so every
	// arcade game runs with the 128MB/8MB map.
	EmuConfig.Cpu.ExtraMemory = true;
}

void VMManager::LoadInputBindings(SettingsInterface& si, std::unique_lock<std::mutex>& lock)
{
	// Hotkeys use the base configuration, except if the custom hotkeys option is enabled.
	if (SettingsInterface* isi = Host::Internal::GetInputSettingsLayer())
	{
		const bool use_profile_hotkeys = isi->GetBoolValue("Pad", "UseProfileHotkeyBindings", false);
		if (use_profile_hotkeys)
		{
			InputManager::ReloadBindings(si, *isi, *isi, true, true);
		}
		else
		{
			// Temporarily disable the input profile layer, so it doesn't take precedence.
			Host::Internal::SetInputSettingsLayer(nullptr, lock);
			InputManager::ReloadBindings(si, *isi, si, true, false);
			Host::Internal::SetInputSettingsLayer(s_input_settings_interface.get(), lock);
		}
	}
	else
	{
		InputManager::ReloadBindings(si, si, si, false, false);
	}
}

bool VMManager::HasAnyBindingsForPad(const SettingsInterface& si, u32 port)
{
	if (port >= Pad::NUM_CONTROLLER_PORTS)
		return false;

	const std::string section = Pad::GetConfigSection(port);
	const Pad::ControllerInfo* info = Pad::GetConfigControllerType(si, section.c_str(), port);
	if (!info || info->type == Pad::ControllerType::NotConnected)
		return false;

	for (const InputBindingInfo& binding : info->bindings)
	{
		if (!si.GetStringList(section.c_str(), binding.name).empty())
			return true;
	}

	return false;
}

void VMManager::WarnAboutUnconfiguredController()
{
	std::unique_lock<std::mutex> lock = Host::GetSettingsLock();
	SettingsInterface* si = Host::GetSettingsInterface();
	if (!si || HasAnyBindingsForPad(*si, 0))
		return;

	// Android and iOS inject pad state directly through the platform bridge,
	// bypassing InputManager bindings, so this warning is always a false
	// positive on mobile. Desktop platforms keep it.
#if !defined(__ANDROID__) && !(defined(__APPLE__) && TARGET_OS_IPHONE)
	Host::AddIconOSDMessage("ControllerNotConfigured", ICON_FA_GAMEPAD,
		TRANSLATE_STR("VMManager", "Controller 1 has no input bindings configured."), Host::OSD_WARNING_DURATION);
#endif
}

// Caller holds the settings lock.
static bool ResolveGamePacing()
{
	return GameDatabase::ResolveDynamicPacing(
		GameDatabase::findGame(s_disc_serial), Host::Internal::GetGameSettingsLayer(), EmuConfig.EnableGameFixes);
}

void VMManager::ApplyGameFixes()
{
	// Cleared here rather than where it is set, because the setter only runs when a
	// database entry exists. Every path out of this function has to leave the flag
	// saying what THIS apply found, including the paths that find nothing.
	EmuConfig.GameDBSetEECycleRate = false;

	// Pacing starts at reset, before the ELF and the regular database pass. Only a game's own
	// settings can override its default, so keep this key out of the global LoadSave path.
	EmuConfig.Speedhacks.DynamicPacing = ResolveGamePacing();
	EmuConfig.PerGameClaimsDynamicEECycleRate = GovernorClaim(EmuConfig.Speedhacks.DynamicPacing);

	// An arcade game's own ELF comes off its dongle, after the boot program, so HasBootedELF() can stay
	// false for the whole game. Its database entry is known from the gameid from the start, so it applies
	// from the start too, under what the BIOS case below adds (PCSX2x6).
	if (Arcade::IsActive())
	{
		if (const GameDatabaseSchema::GameEntry* game = GameDatabase::findGame(s_disc_serial))
		{
			PerGameOverrides overrides;
			if (const SettingsInterface* game_layer = Host::Internal::GetGameSettingsLayer())
				overrides = ComputePerGameOverrides(*game_layer);

			game->applyGameFixes(EmuConfig, EmuConfig.EnableGameFixes, overrides);
			game->applyGSHardwareFixes(EmuConfig.GS, overrides);
		}
	}

	if (!HasBootedELF() && !GSDumpReplayer::IsReplayingDump())
	{
		// Instant DMA needs to be on for this BIOS (font rendering is broken without it, possible cache issues).
		EmuConfig.Gamefixes.InstantDMAHack = true;

		// Disable user's manual hardware fixes, it might be problematic.
		// LoadCoreSettings() already masked with the flag still set, so clearing it here
		// isn't enough on its own — the hacks it was meant to strip are still in EmuConfig.
		// Claims don't get a say either: whether a hack is safe on the BIOS has nothing to
		// do with whether the player asked for it.
		EmuConfig.GS.ManualUserHacks = false;
		EmuConfig.GS.MaskUserHacks(false);
		EmuConfig.GS.MaskUpscalingHacks();
		return;
	}

	const GameDatabaseSchema::GameEntry* game = GameDatabase::findGame(s_disc_serial);
	if (!game)
		return;

	// What the player set for this game specifically, which the database does not get
	// to overwrite. Read from the game layer alone — the layered stack cannot tell a
	// per-game choice from a global one, and only the per-game one outranks the
	// database. The settings lock is held by both callers of this function.
	PerGameOverrides overrides;
	if (const SettingsInterface* game_layer = Host::Internal::GetGameSettingsLayer())
		overrides = ComputePerGameOverrides(*game_layer);

	game->applyGameFixes(EmuConfig, EmuConfig.EnableGameFixes, overrides);
	game->applyGSHardwareFixes(EmuConfig.GS, overrides);

	// Re-remove upscaling fixes, make sure they don't apply at native res.
	// We do this in LoadCoreSettings(), but game fixes get applied afterwards because of the unsafe warning.
	EmuConfig.GS.MaskUpscalingHacks();
}

void VMManager::ApplySettings()
{
	// Must run on the CPU thread. This move-constructs and then reconstructs the whole global
	// EmuConfig — every std::string in it is freed and reallocated, and there is a window where
	// EmuConfig is moved-from — and CheckForCPUConfigChanges() below goes on to call
	// ClearCPUExecutionCaches(), i.e. it resets the recompiler code caches. That function
	// documents that it expects to be re-entered from inside the running CPU ("we're still
	// executing the cpu when this function is called"), which is only true on the CPU thread.
	// Called from a UI thread instead, it frees the JIT code buffer under an executing JIT.
	//
	// Note the WaitVU/WaitGS below is a *drain*, not a park: it does not stop the EE, so it is no
	// substitute for being on the right thread.
	pxAssertMsg(Internal::IsOnCPUThread(),
		"VMManager::ApplySettings() off the CPU thread — marshal via Host::RunOnCPUThread()");

	Console.WriteLn("Applying settings...");

	// A settings change can reset the recompilers and start or stop the IOP thread.
	IopThread::VmHold iop_hold;

	// If we're running, ensure the threads are synced.
	if (GetState() == VMState::Running)
	{
		if (THREAD_VU1)
			vu1Thread.WaitVU();
		MTGS::WaitGS(false);
	}

	// Reset to a clean Pcsx2Config. Otherwise things which are optional (e.g. gamefixes)
	// do not use the correct default values when loading.
	Pcsx2Config old_config(std::move(EmuConfig));
	EmuConfig = Pcsx2Config();
	EmuConfig.CopyRuntimeConfig(old_config);
	LoadSettings();
	CheckForConfigChanges(old_config);
	if (s_emulation_only_mode.load(std::memory_order_acquire))
		ReleaseNonEssentialRuntimeResources(s_emulation_only_release_flags.load(std::memory_order_acquire));
	AutoTune::OnSettingsApplied();
	Placement::OnSettingsApplied();
}

void VMManager::ApplyCoreSettings()
{
	// Lightweight version of above, called when ELF changes. This should not get called without an active VM.
	pxAssertRel(HasValidOrInitializingVM(), "Reloading core settings requires a valid VM.");
	Console.WriteLn("Applying core settings...");

	IopThread::VmHold iop_hold;

	// If we're running, ensure the threads are synced.
	if (GetState() == VMState::Running)
	{
		if (THREAD_VU1)
			vu1Thread.WaitVU();
		MTGS::WaitGS(false);
	}

	// Reset to a clean Pcsx2Config. Otherwise things which are optional (e.g. gamefixes)
	// do not use the correct default values when loading.
	Pcsx2Config old_config(std::move(EmuConfig));
	EmuConfig = Pcsx2Config();
	EmuConfig.CopyRuntimeConfig(old_config);

	{
		FPControlRegisterBackup fpcr_backup(FPControlRegister::GetDefault());
		std::unique_lock<std::mutex> lock = Host::GetSettingsLock();
		LoadCoreSettings(*Host::GetSettingsInterface());
		WarnAboutUnsafeSettings();
		ApplyGameFixes();
		Placement::ResolveStructure(EmuConfig);
		EECycleRate::LogResolvedEligibility();
	}

	CheckForConfigChanges(old_config);
	if (s_emulation_only_mode.load(std::memory_order_acquire))
		ReleaseNonEssentialRuntimeResources(s_emulation_only_release_flags.load(std::memory_order_acquire));
	AutoTune::OnSettingsApplied();
	Placement::OnSettingsApplied();
}

// Outside the settings lock. Cancelling a trial restores the previous layer
// value, so the switch read before cancellation can no longer be used.
static void CancelPacedGovernorTrial()
{
	if (!AutoTune::CancelGovernorTrial())
		return;
	auto lock = Host::GetSettingsLock();
	const auto key = AutoTune::KeyForLever(AutoTuneLever::EeGovernor);
	EmuConfig.Speedhacks.DynamicEECycleRate = Host::GetSettingsInterface()->GetBoolValue(key.section, key.key, false);
}

void VMManager::ApplyDynamicPacing()
{
	pxAssert(Internal::IsOnCPUThread());
	if (!HasValidVM())
		return;

	bool enabled, claim;
	{
		auto lock = Host::GetSettingsLock();
		enabled = ResolveGamePacing();
		claim = GovernorClaim(enabled);
	}
	const bool pacing_changed = enabled != EmuConfig.Speedhacks.DynamicPacing;
	if (!pacing_changed && claim == EmuConfig.PerGameClaimsDynamicEECycleRate)
		return;

	IopThread::VmHold iop_hold;
	if (THREAD_VU1)
		vu1Thread.WaitVU();
	if (MTGS::IsOpen())
		MTGS::WaitGS(false);
	EmuConfig.Speedhacks.DynamicPacing = enabled;
	EmuConfig.PerGameClaimsDynamicEECycleRate = claim;
	if (enabled)
		CancelPacedGovernorTrial();
	EECycleRateSampler::OnLifecycleReset("dynamic pacing");
	if (pacing_changed)
		GSPace::OnSettingsChanged();
}

bool VMManager::ToggleTextureDumping()
{
	pxAssert(Internal::IsOnCPUThread());
	if (!HasValidVM())
		return false;

	const bool dumping = !EmuConfig.GS.DumpReplaceableTextures;
	EmuConfig.GS.DumpReplaceableTextures = dumping;
	// A second press is back at the stored choice.
	EmuConfig.TextureDumpingChoice = EmuConfig.TextureDumpingChoice.has_value() ? std::nullopt : std::optional<bool>(dumping);
	if (MTGS::IsOpen())
		MTGS::ApplySettings();
	return dumping;
}

bool VMManager::ReloadGameSettings()
{
	if (!UpdateGameSettingsLayer())
		return false;

	// Patches must come first, because they can affect aspect ratio/interlacing.
	Patch::UpdateActivePatches(true, false, true, HasValidVM());
	ApplySettings();
	return true;
}

std::string VMManager::GetGameSettingsPath(const std::string_view game_serial, u32 game_crc)
{
	// Game settings override via -gamecfg command line flag
	if (!s_game_settings_override.empty())
		return s_game_settings_override;

	std::string sanitized_serial(Path::SanitizeFileName(game_serial));

	return game_serial.empty() ?
	           Path::Combine(EmuFolders::GameSettings, fmt::format("{:08X}.ini", game_crc)) :
	           Path::Combine(EmuFolders::GameSettings, fmt::format("{}_{:08X}.ini", sanitized_serial, game_crc));
}

std::string VMManager::FindGameSettingsPath(const std::string_view game_serial, u32 game_crc)
{
	std::string path(GetGameSettingsPath(game_serial, game_crc));
	// Every arcade game has CRC 0, so 00000000.ini is not the file of any one game.
	if (game_crc != 0 && !FileSystem::FileExists(path.c_str()))
	{
		std::string legacy(GetGameSettingsPath({}, game_crc));
		if (FileSystem::FileExists(legacy.c_str()))
			return legacy;
	}
	return path;
}

std::string VMManager::GetDiscOverrideFromGameSettings(const std::string& elf_path)
{
	std::string iso_path;
	ElfObject elfo;
	if (!elfo.OpenFile(elf_path, false, nullptr))
		return iso_path;

	const u32 crc = elfo.GetCRC();
	if (crc != 0)
	{
		INISettingsInterface si(GetGameSettingsPath(std::string_view(), crc));
		if (si.Load())
		{
			iso_path = si.GetStringValue("EmuCore", "DiscPath");
			if (!iso_path.empty())
				Console.WriteLn(fmt::format("Disc override for ELF at '{}' is '{}'", elf_path, iso_path));
		}
	}

	return iso_path;
}

std::string VMManager::GetInputProfilePath(const std::string_view name)
{
	return Path::Combine(EmuFolders::InputProfiles, fmt::format("{}.ini", name));
}

std::string VMManager::GetDebuggerSettingsFilePath(const std::string_view game_serial, u32 game_crc)
{
	std::string path;
	if (!game_serial.empty() && game_crc != 0)
	{
		auto lock = Host::GetSettingsLock();
		return Path::Combine(EmuFolders::DebuggerSettings, fmt::format("{}_{:08X}.json", game_serial, game_crc));
	}
	return path;
}

std::string VMManager::GetDebuggerSettingsFilePathForCurrentGame()
{
	return GetDebuggerSettingsFilePath(s_disc_serial, s_current_crc);
}

void VMManager::Internal::UpdateEmuFolders()
{
	const std::string old_cheats_directory(EmuFolders::Cheats);
	const std::string old_patches_directory(EmuFolders::Patches);
	const std::string old_memcards_directory(EmuFolders::MemoryCards);
	const std::string old_textures_directory(EmuFolders::Textures);
	const std::string old_game_settings_directory(EmuFolders::GameSettings);
	const std::string old_input_profiles_directory(EmuFolders::InputProfiles);

	auto lock = Host::GetSettingsLock();
	EmuFolders::LoadConfig(*Host::Internal::GetBaseSettingsLayer());

	// These folders were made at the start. When one is gone, and no other was chosen for it, its card was taken out. A new
	// one in its place would pass for the one on the card, with nothing in it.
	const auto gone = [](const std::string& folder) { return !folder.empty() && !FileSystem::DirectoryExists(folder.c_str()); };
	if (!gone(EmuFolders::Settings) &&
		!(EmuFolders::GameSettings == old_game_settings_directory && gone(EmuFolders::GameSettings)) &&
		!(EmuFolders::InputProfiles == old_input_profiles_directory && gone(EmuFolders::InputProfiles)))
	{
		EmuFolders::EnsureFoldersExist();
	}

	if (VMManager::HasValidVM())
	{
		if ((EmuFolders::Cheats != old_cheats_directory || EmuFolders::Patches != old_patches_directory) &&
			!ArePatchesDisabledByEmulationOnlyMode())
			Patch::ReloadPatches(s_disc_serial, GetCRCForPatches(), true, false, true, true);

		if (EmuFolders::MemoryCards != old_memcards_directory)
		{
			AutoEject::SetAll();

			if (!GSDumpReplayer::IsReplayingDump())
				FileMcd_Reopen(GetMemcardFilters());
		}

		if (EmuFolders::Textures != old_textures_directory)
		{
			MTGS::RunOnGSThread(&GSTextureReplacements::ReloadPack);
		}
	}
}

void VMManager::RequestDisplaySize(float scale /*= 0.0f*/)
{
	int iwidth, iheight;
	GSgetInternalResolution(&iwidth, &iheight);
	if (iwidth <= 0 || iheight <= 0)
		return;

	// scale x not y for aspect ratio
	float x_scale;
	switch (GSConfig.AspectRatio)
	{
		case AspectRatioType::RAuto4_3_3_2:
			if (EmuConfig.CurrentCustomAspectRatio > 0.f)
				x_scale = EmuConfig.CurrentCustomAspectRatio / (static_cast<float>(iwidth) / static_cast<float>(iheight));
			else if (GSgetDisplayMode() == GSVideoMode::SDTV_480P)
				x_scale = (3.0f / 2.0f) / (static_cast<float>(iwidth) / static_cast<float>(iheight));
			else
				x_scale = (4.0f / 3.0f) / (static_cast<float>(iwidth) / static_cast<float>(iheight));
			break;
		case AspectRatioType::R4_3:
			x_scale = (4.0f / 3.0f) / (static_cast<float>(iwidth) / static_cast<float>(iheight));
			break;
		case AspectRatioType::R16_9:
			x_scale = (16.0f / 9.0f) / (static_cast<float>(iwidth) / static_cast<float>(iheight));
			break;
		case AspectRatioType::R10_7:
			x_scale = (10.0f / 7.0f) / (static_cast<float>(iwidth) / static_cast<float>(iheight));
			break;
		// These two were missing, so requesting a display size under an ultrawide ratio fell
		// through to the Stretch case and asked for an unscaled (4:3-shaped) window.
		case AspectRatioType::R21_9:
			x_scale = (21.0f / 9.0f) / (static_cast<float>(iwidth) / static_cast<float>(iheight));
			break;
		case AspectRatioType::R20_9:
			x_scale = (20.0f / 9.0f) / (static_cast<float>(iwidth) / static_cast<float>(iheight));
			break;
		case AspectRatioType::R19_5_9:
			x_scale = (19.5f / 9.0f) / (static_cast<float>(iwidth) / static_cast<float>(iheight));
			break;
		case AspectRatioType::Custom:
			x_scale = std::clamp(GSConfig.CustomAspectRatio, 0.5f, 5.0f) / (static_cast<float>(iwidth) / static_cast<float>(iheight));
			break;
		case AspectRatioType::Stretch:
		default:
			x_scale = 1.0f;
			break;
	}

	float width = static_cast<float>(iwidth) * x_scale;
	float height = static_cast<float>(iheight);

	if (scale != 0.0f)
	{
		// unapply the upscaling, then apply the scale
		scale = (1.0f / GSConfig.UpscaleMultiplier) * scale;
		width *= scale;
		height *= scale;
	}

	iwidth = std::max(static_cast<int>(std::lroundf(width)), 1);
	iheight = std::max(static_cast<int>(std::lroundf(height)), 1);

	Host::RequestResizeHostDisplay(iwidth, iheight);
}

std::string VMManager::GetSerialForGameSettings()
{
	// If we're running an ELF, we don't want to use the serial for any ISO override
	// for game settings, since the game settings is where we define the override.
	// An arcade game boots through an ELF too, but is its gameid (PCSX2x6).
	std::unique_lock lock(s_info_mutex);
	return (s_elf_override.empty() || Arcade::IsActive()) ? std::string(s_disc_serial) : std::string();
}

#if defined(__ANDROID__)
// Set by the Android frontend. Its per-game settings live in the app's own store, and the file
// read below is a copy it writes -- which it cannot even name until the disc CRC is known, and
// that is here. Called with the name just before the read, so the file the database consults
// for what the player claimed already says what they chose, from the very first boot.
void (*g_android_before_game_settings_load)(const std::string& serial, const std::string& path) = nullptr;
#endif

// A running game keeps the settings it has while their file cannot be read, as when its card was taken out. Without them
// it would go on with the global ones in the middle of play. Settings of another file are not kept.
static std::unique_ptr<INISettingsInterface> KeepSettingsOf(
	const std::string_view filename, std::unique_ptr<INISettingsInterface>& in_use)
{
	return (in_use && in_use->GetFileName() == filename) ? std::move(in_use) : nullptr;
}

bool VMManager::UpdateGameSettingsLayer()
{
	std::unique_ptr<INISettingsInterface> new_interface;
	// An arcade game's settings are its gameid's, with CRC 0 (PCSX2x6).
	if (s_disc_crc != 0 || (Arcade::IsActive() && !s_disc_serial.empty()))
	{
		const std::string serial = GetSerialForGameSettings();
#if defined(__ANDROID__)
		if (g_android_before_game_settings_load)
			g_android_before_game_settings_load(serial, GetGameSettingsPath(serial, s_disc_crc));
#endif
		std::string filename(FindGameSettingsPath(serial, s_disc_crc));
		if (!FileSystem::FileIsAbsent(filename.c_str()))
		{
			Console.WriteLn("Loading game settings from '%s'...", filename.c_str());
			new_interface = std::make_unique<INISettingsInterface>(filename);
#ifdef __ANDROID__
			const bool editable = new_interface->LoadForEdit();
#else
			const bool editable = false;
#endif
			if (!editable && !new_interface->Load())
			{
				Console.Error("Failed to read game settings ini '%s'", filename.c_str());
				new_interface = KeepSettingsOf(filename, s_game_settings_interface);
				// The file of the old name is not found while nothing can be found.
				if (!new_interface && s_disc_crc != 0)
					new_interface = KeepSettingsOf(GetGameSettingsPath({}, s_disc_crc), s_game_settings_interface);
				if (new_interface || FileSystem::FileExists(filename.c_str()))
				{
					Host::AddIconOSDMessage("GameSettingsUnread", ICON_FA_TRIANGLE_EXCLAMATION,
						new_interface ? TRANSLATE_SV("VMManager", "The settings of this game cannot be read. It keeps the ones it has.") :
										TRANSLATE_SV("VMManager", "The settings of this game cannot be read. It runs with the global settings."),
						Host::OSD_WARNING_DURATION);
				}
			}
#ifdef __ANDROID__
			else if (!editable)
			{
				Console.WarningFmt("Skipping migration of unreadable settings {}", new_interface->GetFileName());
			}
#endif
			else if (Internal::MigrateGameSettings(*new_interface) && !new_interface->Save())
			{
				Console.Error("Failed to save game settings ini '%s'", new_interface->GetFileName().c_str());
			}
		}
		else
		{
			DevCon.WriteLn("No game settings found (tried '%s')", filename.c_str());
		}
	}

	std::string input_profile_name;
	if (new_interface)
		new_interface->GetStringValue("EmuCore", "InputProfileName", &input_profile_name);

	if (!s_game_settings_interface && !new_interface && s_input_profile_name == input_profile_name)
		return false;

	auto lock = Host::GetSettingsLock();
	Host::Internal::SetGameSettingsLayer(new_interface.get(), lock);
	s_game_settings_interface = std::move(new_interface);

	std::unique_ptr<INISettingsInterface> input_interface;
	if (!input_profile_name.empty())
	{
		const std::string filename(GetInputProfilePath(input_profile_name));
		if (!FileSystem::FileIsAbsent(filename.c_str()))
		{
			Console.WriteLn("Loading input profile from '%s'...", filename.c_str());
			input_interface = std::make_unique<INISettingsInterface>(filename);
			if (!input_interface->Load())
			{
				Console.Error("Failed to read input profile ini '%s'", filename.c_str());
				input_interface = KeepSettingsOf(filename, s_input_settings_interface);
				if (!input_interface)
					input_profile_name = {};
			}
		}
		else
		{
			DevCon.WriteLn("No game settings found (tried '%s')", filename.c_str());
			input_profile_name = {};
		}
	}

	Host::Internal::SetInputSettingsLayer(input_interface.get(), lock);
	s_input_settings_interface = std::move(input_interface);
	s_input_profile_name = std::move(input_profile_name);
	return true;
}

bool VMManager::ReloadGameSettingsLayer()
{
	return UpdateGameSettingsLayer();
}

/// The saves a folder memory card shows.
std::string VMManager::GetMemcardFilters()
{
	std::unique_lock lock(s_info_mutex);
	// The empty part after the slash matches every folder, so the PS2's own menu lists all saves.
	if (s_disc_serial == BiosSerial && s_current_crc == 0)
		return "/";

	const GameDatabaseSchema::GameEntry* game = GameDatabase::findGame(s_disc_serial);
	std::string filters = game ? game->memcardFiltersAsString() : std::string();
	return filters.empty() ? s_disc_serial : filters;
}

void VMManager::UpdateDiscDetails(bool booting)
{
	{
		// Only need to protect writes with the mutex.
		std::unique_lock lock(s_info_mutex);
		const std::string old_serial = std::move(s_disc_serial);
		const u32 old_crc = s_disc_crc;
		bool serial_is_valid = false;
		std::string title;

		if (GSDumpReplayer::IsReplayingDump())
		{
			s_disc_serial = GSDumpReplayer::GetDumpSerial();
			s_disc_crc = GSDumpReplayer::GetDumpCRC();
			s_disc_elf = {};
			s_disc_version = {};
			s_cur_region = "NTSC";
			serial_is_valid = !s_disc_serial.empty();
		}
		else if (Arcade::IsActive())
		{
			// An arcade game is its .acgame's gameid, with CRC 0 for whatever its media is: patches, game
			// settings and the database all key off the gameid alone (PCSX2x6). A CD game's disc sits in
			// the drive too, but has no SYSTEM.CNF a console would boot.
			s_disc_serial = s_arcade_gameid;
			s_disc_elf = {};
			s_disc_version = {};
			s_disc_crc = 0;
			s_cur_region = "NTSC";
			serial_is_valid = true;
		}
		else if (CDVDsys_GetSourceType() != CDVD_SourceType::NoDisc)
		{
			cdvdGetDiscInfo(&s_disc_serial, &s_disc_elf, &s_disc_version, &s_cur_region, &s_disc_crc, nullptr);
			serial_is_valid = !s_disc_serial.empty();
		}
		else if (!s_elf_override.empty())
		{
			s_disc_serial = Path::GetFileTitle(s_elf_override);
			s_disc_version = {};
			s_disc_crc = 0; // set below
			s_cur_region = "NTSC";
		}
		else if (!s_no_disc_serial.empty())
		{
			// No disc, but the caller names the game (VMBootParameters::no_disc_serial).
			s_disc_serial = s_no_disc_serial;
			s_disc_elf = {};
			s_disc_version = {};
			s_disc_crc = s_no_disc_crc;
			s_cur_region = (BiosZone == "Europe") ? "PAL" : "NTSC";
			serial_is_valid = true;
		}
		else
		{
			s_disc_serial = BiosSerial;
			s_disc_version = {};
			s_disc_crc = 0;
			s_cur_region = (BiosZone == "Europe") ? "PAL" : "NTSC";
			title = fmt::format(TRANSLATE_FS("VMManager", "PS2 BIOS ({})"), BiosZone);
		}

		// If we're booting an ELF, use its CRC, not the disc (if any). An arcade game's boot program
		// is not the game.
		if (!s_elf_override.empty() && !Arcade::IsActive())
			s_disc_crc = cdvdGetElfCRC(s_elf_override);

		if (!booting && s_disc_serial == old_serial && s_disc_crc == old_crc)
		{
			Console.WriteLn("Skipping disc details update, no change.");
			return;
		}

		SaveSessionTime(old_serial);
		vuAotSetTitle(s_disc_serial, s_disc_crc);

		s_title_en_search.clear();
		s_title_en_replace.clear();
		bool title_is_custom = false;
		std::string custom_title = GameList::GetCustomTitleForPath(CDVDsys_GetFile(CDVDsys_GetSourceType()), &title_is_custom);
		if (serial_is_valid)
		{
			if (const GameDatabaseSchema::GameEntry* game = GameDatabase::findGame(s_disc_serial))
			{
				// A title the player gave is shown as it is, as in the list.
				if (!game->name_en.empty() && !title_is_custom)
				{
					s_title_en_search = game->name;
					s_title_en_replace = game->name_en;
				}

				std::string game_title = custom_title.empty() ? game->name : std::move(custom_title);

				// Append the ELF override if we're using it with a disc. An arcade game's .acgame may
				// name the game itself.
				if (Arcade::IsActive())
				{
					title = s_arcade_title.empty() ? std::move(game_title) : s_arcade_title;
				}
				else if (!s_elf_override.empty())
				{
					title = fmt::format(
						"{} [{}]", game_title, Path::GetFileTitle(s_elf_override));
				}
				else
				{
					title = std::move(game_title);
				}
			}
			else
			{
				Console.Warning(fmt::format("Serial '{}' not found in GameDB.", s_disc_serial));
			}
		}

		if (title.empty() && Arcade::IsActive())
			title = s_arcade_title;

		if (title.empty())
		{
			title = std::move(custom_title);
		}

		if (title.empty())
		{
			if (!s_disc_serial.empty())
				title = fmt::format("{} [?]", s_disc_serial);
			else if (!s_disc_elf.empty())
				title = fmt::format("{} [?]", Path::GetFileName(IsoReader::RemoveVersionIdentifierFromPath(s_disc_elf)));
			else
				title = TRANSLATE_STR("VMManager", "Unknown Game");
		}

		s_title = std::move(title);
	}

	Console.WriteLn(Color_StrongGreen,
		fmt::format("Disc changed to {}.", Path::GetDisplayFileName(CDVDsys_GetFile(CDVDsys_GetSourceType()))));
	Console.WriteLn(Color_StrongGreen, fmt::format("  Name: {}", s_title));
	Console.WriteLn(Color_StrongGreen, fmt::format("  Serial: {}", s_disc_serial));
	Console.WriteLn(Color_StrongGreen, fmt::format("  Version: {}", s_disc_version));
	Console.WriteLn(Color_StrongGreen, fmt::format("  CRC: {:08X}", s_disc_crc));

	// A trial of the previous game must not reach the settings that are about to be applied.
	AutoTune::OnGameChanged();
	UpdateGameSettingsLayer();
	ApplySettings();

	// Patches are game-dependent, thus should get applied after game settings ia loaded.
	if (!ArePatchesDisabledByEmulationOnlyMode())
	{
		Patch::ReloadPatches(s_disc_serial, HasBootedELF() ? GetCRCForPatches() : 0, true, true, false, false);
	}

	ReportGameChangeToHost();
	if (MTGS::IsOpen())
		MTGS::GameChanged();

	if (!GSDumpReplayer::IsReplayingDump())
	{
		Achievements::GameChanged(s_disc_crc, s_current_crc);
		ReloadPINE();
		UpdateDiscordPresence(s_state.load(std::memory_order_relaxed) == VMState::Initializing);
		FileMcd_Reopen(GetMemcardFilters());
	}
}

void VMManager::ClearDiscDetails()
{
	std::unique_lock lock(s_info_mutex);
	s_disc_crc = 0;
	s_title = {};
	s_disc_version = {};
	s_disc_elf = {};
	s_disc_serial = {};
}

void VMManager::HandleELFChange(bool verbose_patches_if_changed)
{
	// Classic chicken and egg problem here. We don't want to update the running game
	// until the game entry point actually runs, because that can update settings, which
	// can flush the JIT, etc. But we need to apply patches for games where the entry
	// point is in the patch (e.g. WRC 4). So. Gross, but the only way to handle it really.
	const u32 crc_to_report = HasBootedELF() ? s_current_crc : 0;

	ReportGameChangeToHost();
	Achievements::GameChanged(s_disc_crc, crc_to_report);

	Console.WriteLn(Color_StrongOrange, fmt::format("ELF changed, active CRC {:08X} ({})", crc_to_report, s_elf_path));
	if (!ArePatchesDisabledByEmulationOnlyMode())
		Patch::ReloadPatches(s_disc_serial, HasBootedELF() ? GetCRCForPatches() : 0, false, false, false, verbose_patches_if_changed);
	ApplyCoreSettings();
}

void VMManager::UpdateELFInfo(std::string elf_path)
{
	s_elf_digest.clear();
	// The checkpoint runner uses only the executable inspected on the mounted disc.
	// Never resolve guest paths on the host or import adjacent symbol files.
	if (const auto* exe = PineDebug::Checkpoint::Internal::ApprovedExecutable())
	{
		if (elf_path != exe->path || GetDiscCRC() != exe->crc || GetDiscELF() != exe->path)
		{
			ClearELFInfo();
			return;
		}
		s_current_crc = exe->crc;
		s_elf_entry_point = exe->entry;
		s_elf_text_range = exe->text;
		s_elf_path = exe->path;
		s_elf_digest = exe->digest;
		R5900SymbolImporter.Reset();
		return;
	}

	Error error;
	ElfObject elfo;
	if (elf_path.empty() || !cdvdLoadElf(&elfo, elf_path, false, &error))
	{
		if (!elf_path.empty())
			Console.Error(fmt::format("Failed to read ELF being loaded: {}: {}", elf_path, error.GetDescription()));

		// A savestate loaded with no disc (VMBootParameters::no_disc_serial) names an ELF that cannot be
		// read, but vmFreeze() has already restored its CRC. Keep the path and the CRC so the game counts
		// as booted and its GameDB fixes and patches apply.
		if (!elf_path.empty() && !s_no_disc_serial.empty())
		{
			s_elf_path = std::move(elf_path);
			return;
		}

		s_elf_path = {};
		s_elf_text_range = {};
		s_elf_entry_point = 0xFFFFFFFFu;
		s_current_crc = 0;
		return;
	}

	elfo.LoadHeaders();
	s_current_crc = elfo.GetCRC();
	s_elf_entry_point = elfo.GetEntryPoint();
	s_elf_text_range = elfo.GetTextRange();
	s_elf_path = std::move(elf_path);

#ifdef ENABLE_PINE_DEBUGGER
	if (EmuConfig.EnablePINE || PineDebug::Entry::Internal::IsRunner())
		s_elf_digest = SHA256Digest::HashHex(elfo.GetData().data(), elfo.GetData().size());
#endif
	R5900SymbolImporter.OnElfChanged(elfo.ReleaseData(), s_elf_path);
}

void VMManager::ClearELFInfo()
{
	s_elf_digest.clear();
	s_current_crc = 0;
	s_elf_executed = false;
	s_elf_text_range = {};
	s_elf_path = {};
	s_elf_entry_point = 0xFFFFFFFFu;
}

void VMManager::ReportGameChangeToHost()
{
	const std::string& disc_path = CDVDsys_GetFile(CDVDsys_GetSourceType());
	const u32 crc_to_report = HasBootedELF() ? s_current_crc : 0;
	const bool prefer_english = Host::GetBaseBoolSettingValue("UI", "PreferEnglishGameList", false);
	const std::string game_title = GetTitle(prefer_english);
	FullscreenUI::GameChanged(disc_path, s_disc_serial, game_title, s_disc_crc, crc_to_report);
	Host::OnGameChanged(game_title, s_elf_override, disc_path, s_disc_serial, s_disc_crc, crc_to_report);
}

bool VMManager::HasBootedELF()
{
	return s_current_crc != 0 && s_elf_executed;
}

u32 VMManager::GetCRCForPatches()
{
	// An arcade game's patches are its gameid's alone, whatever ELF runs (PCSX2x6).
	return Arcade::IsActive() ? 0 : s_current_crc;
}

// Keep the operation that failed when adding the translated boot message. Android can then
// offer to restore access without guessing from the display name or the wording of the error.
static Error::Type FileAccessFailure(int code)
{
	return (code == EACCES || code == EPERM) ? Error::Type::PermissionDenied : Error::Type::FileUnavailable;
}

static void SetMissingGameError(Error* error, const std::string& filename)
{
	const Error::Type type = FileAccessFailure(errno);
	Error::SetString(error, fmt::format(TRANSLATE_FS("VMManager", "Requested filename '{}' does not exist."), filename), type);
}

bool VMManager::AutoDetectSource(const std::string& filename, Error* error)
{
	if (!filename.empty())
	{
		if (!FileSystem::FileExists(filename.c_str()))
		{
			SetMissingGameError(error, filename);
			return false;
		}

		if (IsGSDumpFileName(filename))
		{
			CDVDsys_ChangeSource(CDVD_SourceType::NoDisc);
			return GSDumpReplayer::Initialize(filename.c_str(), error);
		}
		else if (IsElfFileName(filename))
		{
			// alternative way of booting an elf, change the elf override, and (optionally) use the disc
			// specified in the game settings.
			std::string disc_path = GetDiscOverrideFromGameSettings(filename);
			if (!disc_path.empty())
			{
				CDVDsys_SetFile(CDVD_SourceType::Iso, std::move(disc_path));
				CDVDsys_ChangeSource(CDVD_SourceType::Iso);
			}
			else
			{
				CDVDsys_ChangeSource(CDVD_SourceType::NoDisc);
			}

			s_elf_override = filename;
			return true;
		}
		else
		{
			// TODO: Maybe we should check if it's a valid iso here...
			CDVDsys_SetFile(CDVD_SourceType::Iso, filename);
			CDVDsys_ChangeSource(CDVD_SourceType::Iso);
			return true;
		}
	}
	else
	{
		// make sure we're not fast booting when we have no filename
		CDVDsys_ChangeSource(CDVD_SourceType::NoDisc);
		return true;
	}
}

// The board as a freshly started emulator has it: no interrupt or DMA pending, nothing half transferred
// in the drive, its registers zero, JVS off until the game starts it. Applied at a game's start and at
// every reset of it. The board's RAM and SRAM, which a reset keeps, are left alone.
static void ResetArcadeBoard()
{
	ACCORE::Reset();
	ACATA::Reset();
	ACJV::enabled = false;
}

// Namco System 246/256 (PCSX2x6). An .acgame is an INI naming what the board needs; only the gameid is
// mandatory, everything else has a default (PCSX2x6's game config documentation):
//   [game] name, gameid (NM and five digits), platform (246, 256 or super256, else the game database's)
//   [data] subdir (the gameid; where elf, mediasrc and sram are, "" for next to the .acgame),
//          elf (boot.elf), mediasrc (GAMEID.chd), media (CD, DVD or HDD, else the database's),
//          dongle (GAMEID.ps2, in the memory cards folder), card (none), sram (sram.bin),
//          256Region (ASIA4, ASIA5 or JAPAN), jvsmode, args
// A host whose game folders are not plain paths (Android's documents) finds the ELF, the media and the
// SRAM itself and passes them in boot_params.arcade_*. Everything set up here is taken down by
// CloseArcadeGame(), on a failed boot too (Initialize's close_state).
bool VMManager::OpenArcadeGame(const VMBootParameters& boot_params, Error* error)
{
	const std::string& filename = boot_params.filename;
	if (!FileSystem::FileExists(filename.c_str()))
	{
		Error::SetStringFmt(error, TRANSLATE_FS("VMManager", "Requested filename '{}' does not exist."), filename);
		return false;
	}

	INISettingsInterface ini(filename);
	if (!ini.Load())
	{
		Error::SetStringFmt(error, TRANSLATE_FS("VMManager", "Cannot read the arcade game file '{}'."), filename);
		return false;
	}

	const std::string gameid = ini.GetStringValue("game", "gameid", "");
	if (!Arcade::IsGameId(gameid))
	{
		Error::SetStringFmt(error,
			TRANSLATE_FS("VMManager", "'{}' is not an arcade game ID. It is NM followed by five digits, as in NM00004."),
			gameid);
		return false;
	}

	// Names the core writes under (dongle, card, SRAM) must stay in their folders; Arcade::ReadAcGameInfo() makes
	// the same check for the game list.
	if (const std::string unsafe = Arcade::CheckWrittenNames(ini, boot_params.arcade_sram.empty()); !unsafe.empty())
	{
		Error::SetString(error, unsafe);
		return false;
	}

	const GameDatabaseSchema::GameEntry* const db = GameDatabase::findGame(gameid);

	std::string platform = StringUtil::toLower(ini.GetStringValue("game", "platform", ""));
	if (platform.empty() && db)
	{
		if (db->region == "System256")
			platform = "256";
		else if (db->region == "System SUPER256")
			platform = "super256";
	}
	u32 clock;
	if (platform.empty() || platform == "246")
		clock = PS2CLK_DEFAULT;
	else if (platform == "256")
		clock = PS2CLK_S256;
	else if (platform == "super256")
		clock = PS2CLK_SS256;
	else
	{
		Error::SetStringFmt(error,
			TRANSLATE_FS("VMManager", "Unknown arcade platform '{}'. It is 246, 256 or super256."), platform);
		return false;
	}

	std::string media_name = StringUtil::toUpper(ini.GetStringValue("data", "media", ""));
	if (media_name.empty() && db)
		media_name = StringUtil::toUpper(db->arcade.media);
	const ACMEDIATYPE media_type = ACMEDIATYPE_FROM_STRING(media_name);
	if (media_type == ACMEDIATYPE::ACUNK)
	{
		Error::SetStringFmt(error,
			TRANSLATE_FS("VMManager", "Unknown arcade media type '{}'. It is CD, DVD or HDD."), media_name);
		return false;
	}

	const std::string region = StringUtil::toUpper(ini.GetStringValue("data", "256Region", ""));
	if (!region.empty() && region != "ASIA4" && region != "ASIA5" && region != "JAPAN")
	{
		Error::SetStringFmt(error,
			TRANSLATE_FS("VMManager", "Unknown System 256 region '{}'. It is ASIA4, ASIA5 or JAPAN."), region);
		return false;
	}

	// JVS input board: from the gameid, unless the .acgame forces one.
	const std::string jvsmode = StringUtil::toLower(ini.GetStringValue("data", "jvsmode", ""));
	JVS_MODE mode;
	if (jvsmode.empty())
		mode = ACJV::ResolveModeFromGameId(gameid);
	else if (jvsmode == "lightgun")
		mode = JVS_MODE::LIGHTGUN;
	else if (jvsmode == "fighting")
		mode = JVS_MODE::FIGHTING;
	else if (jvsmode == "drum")
		mode = JVS_MODE::DRUM;
	else if (jvsmode == "racing")
		mode = JVS_MODE::DRIVE;
	else if (jvsmode == "standard")
		mode = JVS_MODE::STANDARD;
	else if (jvsmode == "twinstick")
		mode = JVS_MODE::TWINSTICK;
	else if (jvsmode == "touch" || jvsmode == "touchscreen")
		mode = JVS_MODE::TOUCH;
	else
	{
		// A jvsmode= this build doesn't know keeps the game's own I/O board (from PCSX2x6, Keropon).
		Console.Warning("ACGAME: unknown jvsmode '%s', using the gameid's mode", jvsmode.c_str());
		mode = ACJV::ResolveModeFromGameId(gameid);
	}

	std::string basedir(Path::GetDirectory(filename));
	const std::string subdir = ini.GetStringValue("data", "subdir", gameid.c_str());
	if (!subdir.empty())
		basedir = Path::Combine(basedir, subdir);
	const auto locate = [&ini, &basedir](const std::string& found, const char* key, const std::string& default_name) {
		if (!found.empty())
			return found;
		std::string name = ini.GetStringValue("data", key, default_name.c_str());
		if (name.empty())
			name = default_name;
		return Path::IsAbsolute(name) ? name : Path::Combine(basedir, name);
	};
	const std::string elf = locate(boot_params.arcade_elf, "elf", "boot.elf");
	const std::string media = locate(boot_params.arcade_media, "mediasrc", gameid + ".chd");
	const std::string sram = locate(boot_params.arcade_sram, "sram", "sram.bin");
	if (!FileSystem::FileExists(elf.c_str()))
	{
		Error::SetStringFmt(error, TRANSLATE_FS("VMManager", "The arcade game's boot program '{}' is missing."), elf);
		return false;
	}
	if (!FileSystem::FileExists(media.c_str()))
	{
		Error::SetStringFmt(error, TRANSLATE_FS("VMManager", "The arcade game's media image '{}' is missing."), media);
		return false;
	}

	// The memory cards. Missing ones would otherwise be made, blank, by the memory card code, and a blank
	// dongle boots nothing.
	std::string dongle = ini.GetStringValue("data", "dongle", "");
	if (dongle.empty())
		dongle = gameid + ".ps2";
	std::string card = ini.GetStringValue("data", "card", "");
	// Soul Calibur II is the one game that reads a card of its own in slot 2, its Conquest card, and
	// its opponents' AI goes wrong without one. An .acgame that names no card gets the one named after
	// the game in the memory cards folder, when there is one. It is a raw card, its spare bytes the
	// game's own checksums, so never a .bin (converted as a card without ECC). Every other game keeps
	// slot 2 empty unless its .acgame names a card.
	if (card.empty() && gameid == "NM00007" &&
		FileSystem::FileExists(Path::Combine(EmuFolders::MemoryCards, "NM00007.conquestcard").c_str()))
	{
		card = "NM00007.conquestcard";
	}
	if (!FileSystem::FileExists(Path::Combine(EmuFolders::MemoryCards, dongle).c_str()))
	{
		Error::SetStringFmt(error,
			TRANSLATE_FS("VMManager", "The arcade game's security dongle '{}' is not in the memory cards folder."), dongle);
		return false;
	}
	if (!card.empty() && !FileSystem::FileExists(Path::Combine(EmuFolders::MemoryCards, card).c_str()))
	{
		Error::SetStringFmt(error,
			TRANSLATE_FS("VMManager", "The arcade game's memory card '{}' is not in the memory cards folder."), card);
		return false;
	}

	// The board's BIOS (FindArcadeBiosFor): every arcade BIOS in the BIOS folder is in use, the System 256 one
	// for every game and the System 246 one for a game that refuses it (Battle Gear 3), so none is picked.
	std::string picked;
	{
		auto lock = Host::GetSettingsLock();
		picked = Host::GetSettingsInterface()->GetStringValue("Filenames", "ArcadeBIOS", "");
	}
	std::string needs;
	std::string bios = FindArcadeBiosFor(gameid, picked, &needs);
	if (bios.empty() && !needs.empty())
	{
		Error::SetStringFmt(error,
			TRANSLATE_FS("VMManager", "This game does not run on the arcade BIOS in the BIOS folder. It needs the {} BIOS."), needs);
		return false;
	}

	// From here on the board exists, for this boot and every reset of it. It starts as a freshly started
	// emulator would have it, whatever the last arcade game left behind.
	ResetArcadeBoard();
	Arcade::s_session = true;
	s_arcade_gameid = gameid;
	s_arcade_title = ini.GetStringValue("game", "name", "");
	s_arcade_dongle = std::move(dongle);
	s_arcade_card = std::move(card);
	s_arcade_bios = std::move(bios);
	ArcadeiLinkID = region;
	PS2CLK = clock;

	if (!ACRAM::Allocate())
	{
		Error::SetString(error, TRANSLATE_STR("VMManager", "Not enough memory for the arcade board's RAM."));
		return false;
	}

	ACJV::SetGameId(gameid);
	ACJV::SetMode(mode);
	{
		auto lock = Host::GetSettingsLock();
		ACJV::LoadConfig(*Host::GetSettingsInterface());
		// The BIOS and the memory cards are read before the game's settings are, so the board's go in now.
		ApplyArcadeSessionSettings(*Host::GetSettingsInterface());
	}

	ACATA::SetImage(media, media_type);
	// What the game writes to a hard drive that is a CHD is kept beside its SRAM (ChdWrites).
	ACATA::SetWritesFile(Path::Combine(Path::GetDirectory(sram), "hdd-writes.bin"));
	if (ACATA::TH::IO_OpenImage() != 0)
	{
		if (!ACATA::TH::open_error.empty())
			Error::SetString(error, ACATA::TH::open_error);
		else
			Error::SetStringFmt(error, TRANSLATE_FS("VMManager", "Cannot open the arcade game's media image '{}'."), media);
		return false;
	}

	// The board has no disc drive of its own (PCSX2x6); a CD game's disc is in the console's drive as well.
	if (media_type == ACMEDIATYPE::ACCD)
	{
		CDVDsys_SetFile(CDVD_SourceType::Iso, media);
		CDVDsys_ChangeSource(CDVD_SourceType::Iso);
	}
	else
	{
		CDVDsys_ChangeSource(CDVD_SourceType::NoDisc);
	}

	s_elf_override = elf;
	EmuConfig.CurrentGameArgs = ini.GetStringValue("data", "args", "");
	ACSRAM::filepath = sram;
	// Tekken 5's board flash (only those games have one), beside the SRAM.
	ACMnFlash::filepath = Path::Combine(Path::GetDirectory(sram), "mnflash.bin");
	{
		std::unique_lock lock(s_info_mutex);
		s_arcade_data_directory = std::string(Path::GetDirectory(sram));
	}

	Console.WriteLn(Color_StrongGreen, fmt::format("Arcade game {} ({}): platform {}, media {}, JVS mode {}{}",
		gameid, s_arcade_title, platform.empty() ? "246" : platform, media_name, static_cast<int>(mode),
		region.empty() ? std::string() : fmt::format(", System 256 region {}", region)));
	Console.WriteLn(Color_StrongGreen, fmt::format("  elf: {}", elf));
	Console.WriteLn(Color_StrongGreen, fmt::format("  media: {}", media));
	Console.WriteLn(Color_StrongGreen, fmt::format("  dongle: {}{}", s_arcade_dongle,
		s_arcade_card.empty() ? std::string() : fmt::format(", card: {}", s_arcade_card)));
	Console.WriteLn(Color_StrongGreen, fmt::format("  sram: {}", sram));
	Console.WriteLn(Color_StrongGreen, fmt::format("  bios: {}", s_arcade_bios.empty() ? std::string("(searched at boot)") : s_arcade_bios));
	return true;
}

// Takes the board down again: everything OpenArcadeGame() set up, in a boot that failed half way too. Only
// does anything after an arcade session, so a console game's boot and shutdown pass straight through.
void VMManager::CloseArcadeGame()
{
	if (!Arcade::IsActive())
		return;

	ACATA::TH::IO_CloseImage();
	ACATAPI::Reset(); // the next game gets a fresh MODE SENSE page
	ACRAM::Release();
	ACSRAM::filepath = {};
	ACMnFlash::filepath = {};
	ACUART::SetupGameHandler({}); // unplug the card reader (closes an external reader pipe)
	{
		std::unique_lock lock(s_info_mutex);
		s_arcade_data_directory = {};
	}
	ArcadeiLinkID = {};
	PS2CLK = PS2CLK_DEFAULT;
	PSXCLK = 36864000;
	EmuConfig.CurrentGameArgs = {};
	s_arcade_gameid = {};
	s_arcade_title = {};
	s_arcade_dongle = {};
	s_arcade_card = {};
	s_arcade_bios = {};
	Arcade::s_session = false;
}

bool VMManager::IsArcadeGameFileName(const std::string_view path)
{
	return StringUtil::EndsWithNoCase(path, ".acgame");
}

void VMManager::PrecacheCDVDFile()
{
	Error error;
	std::unique_ptr<ProgressCallback> progress = Host::CreateHostProgressCallback();
	if (!DoCDVDprecache(progress.get(), &error))
	{
		if (progress->IsCancelled())
		{
			Host::AddIconOSDMessage("PrecacheCDVDFile", ICON_FA_COMPACT_DISC,
				TRANSLATE_STR("VMManager", "CDVD precaching was cancelled."),
				Host::OSD_WARNING_DURATION);
		}
		else
		{
			Host::AddIconOSDMessage("PrecacheCDVDFile", ICON_FA_TRIANGLE_EXCLAMATION,
				fmt::format(TRANSLATE_FS("VMManager", "CDVD precaching failed: {}"), error.GetDescription()),
				Host::OSD_ERROR_DURATION);
		}
	}
}

void VMManager::InitializeAsync(
	const VMBootParameters& boot_params,
	VMBootHardcoreDisableCallback hardcore_disable_callback,
	VMBootDoneCallback done_callback)
{
	Error error;
	VMBootResult result = VMManager::Initialize(boot_params, &error);

	if (result == VMBootResult::PromptDisableHardcoreMode)
	{
		std::string reason;
		if (DebugInterface::getPauseOnEntry())
			reason = TRANSLATE_STR("VMManager", "Boot and Debug");
		else
			reason = TRANSLATE_STR("VMManager", "Resuming state");

		hardcore_disable_callback(reason,
			[boot_params, done_callback = std::move(done_callback)]() {
				VMBootParameters new_boot_params = std::move(boot_params);
				new_boot_params.disable_achievements_hardcore_mode = true;

				Error error;
				VMBootResult result = VMManager::Initialize(new_boot_params, &error);
				done_callback(result, error);
			});

		return;
	}

	done_callback(result, error);
}

VMBootResult VMManager::Initialize(const VMBootParameters& boot_params, Error* error)
{
	const Common::Timer init_timer;
	if (s_state.load(std::memory_order_acquire) != VMState::Shutdown)
	{
		Error::SetString(error, TRANSLATE_STR("VMManager", "The virtual machine is already running."));
		return VMBootResult::StartupFailure;
	}

	s_emulation_only_mode.store(false, std::memory_order_release);
	s_emulation_only_release_flags.store(EMULATION_ONLY_RELEASE_ALL, std::memory_order_release);
	s_boot_patches_applied.store(false, std::memory_order_release);
	s_texture_replacement_startup_complete.store(false, std::memory_order_release);
	s_emulation_only_startup_notification_posted.store(false, std::memory_order_release);

	// cancel any game list scanning, we need to use CDVD!
	// TODO: we can get rid of this once, we make CDVD not use globals...
	// (or make it thread-local, but that seems silly.)
	Host::CancelGameListRefresh();

	PineDebug::Invalidate();
	s_state.store(VMState::Initializing, std::memory_order_release);
	s_vm_thread_handle = Threading::ThreadHandle::GetForCallingThread();
	Host::OnVMStarting();
	VMManager::Internal::ResetVMHotkeyState();
	s_limiter_mode = LimiterModeType::Nominal;

	ScopedGuard close_state = [] {
		CloseArcadeGame();

		if (GSDumpReplayer::IsReplayingDump())
			GSDumpReplayer::Shutdown();

		s_elf_override = {};
		s_no_disc_serial = {};
		s_no_disc_crc = 0;
		s_game_settings_override = {};
		ClearELFInfo();
		ClearDiscDetails();

		Achievements::GameChanged(0, 0);
		FullscreenUI::GameChanged(s_title, std::string(), s_disc_serial, 0, 0);
		UpdateDiscordPresence(true);
		Host::OnGameChanged(s_title, std::string(), std::string(), s_disc_serial, 0, 0);

		UpdateGameSettingsLayer();
		s_state.store(VMState::Shutdown, std::memory_order_release);
		UpdateLimiterGraphics(false);
		IopThread::StopThread();
		Host::OnVMDestroyed();
		ApplySettings();
	};

	std::string state_to_load;

	s_elf_override = boot_params.elf_override;
	s_no_disc_serial = boot_params.no_disc_serial;
	s_no_disc_crc = boot_params.no_disc_crc;
	if (!boot_params.save_state.empty())
		state_to_load = boot_params.save_state;

	// if we're loading an indexed save state, we need to get the serial/crc from the disc.
	if (boot_params.state_index.has_value())
	{
		if (boot_params.filename.empty())
		{
			Error::SetString(error,
				TRANSLATE_STR("VMManager", "Cannot load an indexed save state without a boot filename."));
			return VMBootResult::StartupFailure;
		}

		state_to_load = GetSaveStateFileName(boot_params.filename.c_str(), boot_params.state_index.value());
		if (state_to_load.empty())
		{
			Error::SetString(error,
				TRANSLATE_STR("VMManager", "Could not resolve path for indexed save state load."));
			return VMBootResult::StartupFailure;
		}
	}

	// Another image may be being read in the background, for the achievements of the library for instance.
	if (!cdvdLock(error, CDVD_LOCK_WAIT))
		return VMBootResult::StartupFailure;

	ScopedGuard unlock_cdvd = &cdvdUnlock;

	// resolve source type
	if (boot_params.source_type.has_value())
	{
		if (boot_params.source_type.value() == CDVD_SourceType::Iso &&
			!FileSystem::FileExists(boot_params.filename.c_str()))
		{
			SetMissingGameError(error, boot_params.filename);
			return VMBootResult::StartupFailure;
		}

		// Use specified source type.
		CDVDsys_SetFile(boot_params.source_type.value(), boot_params.filename);
		CDVDsys_ChangeSource(boot_params.source_type.value());
	}
	else if (IsArcadeGameFileName(boot_params.filename) || !boot_params.arcade_elf.empty())
	{
		// A Namco System 246/256 game: the board comes up with it. A host that found the game's files
		// says so even when the .acgame's URI does not carry its name (a document with an opaque ID).
		if (!OpenArcadeGame(boot_params, error))
			return VMBootResult::StartupFailure;
	}
	else
	{
		// Automatic type detection of boot parameter based on filename.
		if (!AutoDetectSource(boot_params.filename, error))
			return VMBootResult::StartupFailure;
	}

	ScopedGuard close_cdvd_files(&CDVDsys_ClearFiles);

	// Playing GS dumps don't need a BIOS.
	if (!GSDumpReplayer::IsReplayingDump())
	{
		Console.WriteLn("Loading BIOS...");
		std::string bios_path;
		const BIOSLoadResult bios_result = LoadBIOS(&bios_path);
		if (bios_result == BIOSLoadResult::Unreadable)
		{
			Error::SetStringFmt(error, TRANSLATE_FS("VMManager", "The BIOS file '{}' could not be read."),
				Path::GetFileName(bios_path));
			return VMBootResult::BIOSNotUsable;
		}
		if (bios_result == BIOSLoadResult::NotABIOS)
		{
			Error::SetStringFmt(error, TRANSLATE_FS("VMManager", "The BIOS file '{}' is not a PlayStation 2 BIOS image, or it is damaged."),
				Path::GetFileName(bios_path));
			return VMBootResult::BIOSNotUsable;
		}
		if (bios_result == BIOSLoadResult::PS1BIOS)
		{
			Error::SetStringFmt(error, TRANSLATE_FS("VMManager", "The BIOS file '{}' is a PlayStation 1 BIOS. PS1 BIOS files don't work for the PlayStation 2: use a BIOS dumped from a PlayStation 2."),
				Path::GetFileName(bios_path));
			return VMBootResult::BIOSNotUsable;
		}
		if (bios_result == BIOSLoadResult::NotFound)
		{
			if (Arcade::IsActive())
			{
				Error::SetString(error, TRANSLATE_STR("VMManager",
					"Arcade games need the BIOS of a Namco System 246 or 256 board (a COH-H BIOS) in the BIOS folder."));
				return VMBootResult::BIOSNotFound;
			}
			Error::SetStringFmt(error,
				TRANSLATE_FS("VMManager",
					"PCSX2 requires a PlayStation 2 BIOS in order to run.\n\n"
					"For legal reasons, you will need to obtain this BIOS from a PlayStation 2 unit which you own.\n\n"
					"For step-by-step help with this process, please consult the setup guide at {}.\n\n"
					"PCSX2 will be able to run once you've placed your BIOS image inside the folder named \"bios\" within the data directory "
					"(Tools Menu -> Open Data Directory)."),
				PCSX2_DOCUMENTATION_BIOS_URL_SHORTENED);
			return VMBootResult::BIOSNotFound;
		}

		// Must happen after BIOS load, depends on BIOS version.
		cdvdLoadNVRAM();

		// The arcade board's settings memory (its test menu's settings), kept per game.
		if (Arcade::IsActive())
			ACSRAM::ReadFile();
	}

	Error cdvd_error;
	Console.WriteLn("Opening CDVD...");
	if (!DoCDVDopen(&cdvd_error))
	{
		Error::Type type = cdvd_error.GetType();
		if (type == Error::Type::Errno)
			type = FileAccessFailure(cdvd_error.GetErrno());
		else if (type == Error::Type::User || type == Error::Type::None)
			type = Error::Type::ReadFailed;
		Error::SetString(error, fmt::format(TRANSLATE_FS("VMManager", "Failed to open CDVD '{}': {}."),
			Path::GetDisplayFileName(CDVDsys_GetFile(CDVDsys_GetSourceType())),
			cdvd_error.GetDescription()), type);
		return VMBootResult::StartupFailure;
	}
	ScopedGuard close_cdvd(&DoCDVDclose);

	if (!boot_params.game_config.empty())
	{
		if (!StringUtil::compareNoCase(Path::GetExtension(boot_params.game_config), "ini"))
		{
			Error::SetStringFmt(error,
				TRANSLATE_FS("VMManager", "Requested game config '{}' is not an INI file."), boot_params.game_config);
			return VMBootResult::StartupFailure;
		}
		else if (!FileSystem::FileExists(boot_params.game_config.c_str()))
		{
			Error::SetStringFmt(error,
				TRANSLATE_FS("VMManager", "Requested game config '{}' does not exist."), boot_params.game_config);
			return VMBootResult::StartupFailure;
		}
		s_game_settings_override = boot_params.game_config;
	}

	// Figure out which game we're running! This also loads game settings.
	UpdateDiscDetails(true);

	ScopedGuard close_memcards(&FileMcd_EmuClose);

	// Read fast boot setting late so it can be overridden per-game.
	// ELFs must be fast booted, and GS dumps are never fast booted.
	s_fast_boot_requested =
		(boot_params.fast_boot.value_or(static_cast<bool>(EmuConfig.EnableFastBoot)) || !s_elf_override.empty()) &&
		(CDVDsys_GetSourceType() != CDVD_SourceType::NoDisc || !s_elf_override.empty()) &&
		!GSDumpReplayer::IsReplayingDump();

	if (!s_elf_override.empty())
	{
		if (!FileSystem::FileExists(s_elf_override.c_str()))
		{
			Error::SetStringFmt(error,
				TRANSLATE_FS("VMManager", "Requested boot ELF '{}' does not exist."), s_elf_override);
			return VMBootResult::StartupFailure;
		}

		Hle_SetHostRoot(s_elf_override.c_str());
	}
	else if (CDVDsys_GetSourceType() == CDVD_SourceType::Iso)
	{
		Hle_SetHostRoot(CDVDsys_GetFile(CDVDsys_GetSourceType()).c_str());
	}
	else
	{
		Hle_ClearHostRoot();
	}

	// Check for resuming and 'Boot and Debug' with hardcore mode.
	// Why do we need the boot param? Because we need some way of telling BootSystem() that
	// the user allowed HC mode to be disabled, because otherwise we'll ResetHardcoreMode()
	// and send ourselves into an infinite loop.
	if (boot_params.disable_achievements_hardcore_mode || GSDumpReplayer::IsReplayingDump())
		Achievements::DisableHardcoreMode();
	else
		Achievements::ResetHardcoreMode(true);

	if (Achievements::IsHardcoreModeActive() && (!state_to_load.empty() || DebugInterface::getPauseOnEntry()))
		return VMBootResult::PromptDisableHardcoreMode;

	s_fast_forward_requested = boot_params.start_turbo.value_or(false);
	if (boot_params.start_unlimited.value_or(false))
		s_limiter_mode = LimiterModeType::Unlimited;
	else if (boot_params.start_turbo.value_or(false))
		s_limiter_mode = LimiterModeType::Turbo;
	else
		s_limiter_mode = LimiterModeType::Nominal;

	s_target_speed = GetTargetSpeedForLimiterMode(s_limiter_mode);
	s_use_vsync_for_timing = false;
	UpdateLimiterGraphics(false);

	s_cpu_implementation_changed = false;
	// The IOP thread mode is chosen before the recompilers are reset: the EE JIT's dispatcher is
	// generated for it. The thread itself starts once the devices are open.
	IopThread::ChooseMode();
	UpdateCPUImplementations();
	if (Cpu == &intCpu || CpuVU0 == &CpuIntVU0 || CpuVU1 == &CpuIntVU1)
		EeFpuModel::Kept::StartFill();
	mmap_ResetBlockTracking();
	memSetExtraMemMode(EmuConfig.Cpu.ExtraMemory);
	vuAotResetStickyTripwire();
	EECycleRate::SyncToConfigured();
	EECycleRateSampler::OnVMStart();
	Internal::ClearCPUExecutionCaches();
	Internal::ApplyEEThreadFPCR();
	memBindConditionalHandlers();
	SysMemory::Reset();
	cpuReset();

	Console.WriteLn("Opening GS...");
	s_gs_open_on_initialize = MTGS::IsOpen();
	if (!s_gs_open_on_initialize && !MTGS::WaitForOpen())
	{
		// we assume GS is going to report its own error
		Error::SetString(error, TRANSLATE_STR("VMManager", "Failed to initialize GS."));
		return VMBootResult::StartupFailure;
	}

	ScopedGuard close_gs = []() {
		if (!s_gs_open_on_initialize)
			MTGS::WaitForClose();
	};

	Console.WriteLn("Opening SPU2...");
	if (!SPU2::Open())
	{
		Error::SetString(error, TRANSLATE_STR("VMManager", "Failed to initialize SPU2."));
		return VMBootResult::StartupFailure;
	}
	ScopedGuard close_spu2(&SPU2::Close);


	Console.WriteLn("Initializing Pad...");
	if (!Pad::Initialize())
	{
		Error::SetString(error, TRANSLATE_STR("VMManager", "Failed to initialize PAD."));
		return VMBootResult::StartupFailure;
	}
	WarnAboutUnconfiguredController();
	ScopedGuard close_pad = &Pad::Shutdown;

	Console.WriteLn("Initializing SIO2...");
	if (!g_Sio2.Initialize())
	{
		Error::SetString(error, TRANSLATE_STR("VMManager", "Failed to initialize SIO2."));
		return VMBootResult::StartupFailure;
	}
	ScopedGuard close_sio2 = []() {
		g_Sio2.Shutdown();
	};

	Console.WriteLn("Initializing SIO0...");
	if (!g_Sio0.Initialize())
	{
		Error::SetString(error, TRANSLATE_STR("VMManager", "Failed to initialize SIO0."));
		return VMBootResult::StartupFailure;
	}
	ScopedGuard close_sio0 = []() {
		g_Sio0.Shutdown();
	};

	Console.WriteLn("Opening DEV9...");
	if (DEV9init() != 0 || DEV9open() != 0)
	{
		Error::SetString(error, TRANSLATE_STR("VMManager", "Failed to initialize DEV9."));
		return VMBootResult::StartupFailure;
	}
	ScopedGuard close_dev9 = []() {
		DEV9close();
		DEV9shutdown();
	};

	Console.WriteLn("Opening USB...");
	if (!USBopen())
	{
		Error::SetString(error, TRANSLATE_STR("VMManager", "Failed to initialize USB."));
		return VMBootResult::StartupFailure;
	}
	ScopedGuard close_usb = []() { USBclose(); };

	Console.WriteLn("Opening FW...");
	if (FWopen() != 0)
	{
		Error::SetString(error, TRANSLATE_STR("VMManager", "Failed to initialize FW."));
		return VMBootResult::StartupFailure;
	}
	ScopedGuard close_fw = []() { FWclose(); };

	// Don't close when we return
	close_fw.Cancel();
	close_usb.Cancel();
	close_dev9.Cancel();
	close_pad.Cancel();
	close_sio2.Cancel();
	close_sio0.Cancel();
	close_spu2.Cancel();
	close_gs.Cancel();
	close_memcards.Cancel();
	close_cdvd.Cancel();
	close_cdvd_files.Cancel();
	unlock_cdvd.Cancel();
	close_state.Cancel();

	if (EmuConfig.CdvdPrecache)
		PrecacheCDVDFile();

	// The devices are open and the CPU state is reset: the IOP thread, if the mode has one, takes its
	// clocks from it.
	IopThread::SyncThread();

	hwReset();
	GSPace::OnBoot();

	Console.WriteLn("VM subsystems initialized in %.2f ms", init_timer.GetTimeMilliseconds());
	s_state.store(VMState::Paused, std::memory_order_release);
	// A paused VM holds the IOP for as long as it stays paused (SetState does the same when it enters Paused). This
	// store bypasses SetState, and the first resume goes through SetState, which calls SPU2::SetOutputPaused(false)
	// and touches the audio stream the IOP thread started above writes.
	IopThread::OnVmPaused(true);
	Host::OnVMStarted();
	FullscreenUI::OnVMStarted();
	UpdateInhibitScreensaver(EmuConfig.InhibitScreensaver);

	// A BIOS-only boot has no game ELF or replacement-texture map to signal the
	// normal readiness barriers. Its optional-resource teardown may begin once
	// all VM subsystems above have finished initializing.
	if (boot_params.filename.empty())
	{
		NotifyBootPatchesApplied();
		NotifyTextureReplacementStartupComplete();
	}

	Placement::Activate();

	// do we want to load state?
	if (!GSDumpReplayer::IsReplayingDump() && !state_to_load.empty())
	{
		if (!DoLoadState(state_to_load.c_str(), error))
		{
			Shutdown(false);
			return VMBootResult::StartupFailure;
		}
	}

	PerformanceMetrics::Clear();
#ifdef __ANDROID__
	PanelSync::record.Reset(PanelSync::Now());
#endif
	AutoTune::OnVMStarted();
	ThreadObserver::Start();
	Placement::OnVMStarted();
	return VMBootResult::StartupSuccess;
}

#if defined(__linux__)
static void RestoreLimiterTimerSlack();
#endif

void VMManager::Shutdown(bool save_resume_state)
{
	const bool discard = PineDebug::Dirty();
	if (discard)
		save_resume_state = false;
	PineDebug::Invalidate();
#ifdef __ANDROID__
	PanelSync::Stop(true);
	PanelSync::shown = {};
	PanelSync::beat.request = {};
	PanelSync::wants_mode.store(false, std::memory_order_relaxed);
#endif
	// we'll probably already be stopping (this is how Qt calls shutdown),
	// but just in case, so any of the stuff we call here knows we don't have a valid VM.
	s_state.store(VMState::Stopping, std::memory_order_release);

	// Empties and removes auto-tune's trial layer before anything below applies settings.
	AutoTune::OnVMShutdown();
	Placement::OnVMShutdown();
	ThreadObserver::Stop();
	Placement::Deactivate();
#if defined(__linux__)
	RestoreLimiterTimerSlack();
#endif

	PerformanceMetrics::LogSessionSummary();
	EECycleRateSampler::OnVMShutdown();

	SetTimerResolutionIncreased(false);
	EeFpuModel::Kept::StopFill();

	// Everything below touches the devices the IOP owns; the thread is gone before any of them close.
	IopThread::VmHold iop_hold;

	// sync everything. The GS is closed already when a libretro frontend took its GL context away first.
	if (THREAD_VU1)
		vu1Thread.WaitVU();
	if (MTGS::IsOpen())
		MTGS::WaitGS();

	if (!GSDumpReplayer::IsReplayingDump() && save_resume_state)
	{
		std::string resume_file_name(GetCurrentSaveStateFileName(-1));
		if (!resume_file_name.empty())
		{
			DoSaveState(resume_file_name.c_str(), -1, true, false, [](const std::string& error) {
				Host::AddIconOSDMessage("SaveResumeState", ICON_FA_TRIANGLE_EXCLAMATION,
					fmt::format(TRANSLATE_FS("VMManager", "Failed to save resume state: {}"), error), Host::OSD_QUICK_DURATION);
			});
		}
	}

	GSPace::OnShutdown();
	Autosave::OnShutdown(discard);

	// end input recording before clearing state
	if (g_InputRecording.isActive())
		g_InputRecording.stop();
	PadScript::OnShutdown();

	SaveSessionTime(s_disc_serial);
	s_elf_override = {};
	s_no_disc_serial = {};
	s_no_disc_crc = 0;
	s_game_settings_override = {};
	ClearELFInfo();
	CDVDsys_ClearFiles();

	{
		std::unique_lock lock(s_info_mutex);
		ClearDiscDetails();
	}

	Achievements::GameChanged(0, 0);
	FullscreenUI::GameChanged(s_title, std::string(), s_disc_serial, 0, 0);
	UpdateDiscordPresence(true);
	Host::OnGameChanged(s_title, std::string(), std::string(), s_disc_serial, 0, 0);

	s_fast_boot_requested = false;

	UpdateGameSettingsLayer();

	FPControlRegister::SetCurrent(FPControlRegister::GetDefault());

	IopThread::StopThread();
	Patch::UnloadPatches();
	R3000A::ioman::reset();
	vtlb_Shutdown();
	USBclose();
	SPU2::Close();
	Pad::Shutdown();
	g_Sio2.Shutdown();
	g_Sio0.Shutdown();
	MemcardBusy::ClearBusy();
	DEV9close();
	DoCDVDclose();
	FWclose();
	FileMcd_EmuClose();

	// The fullscreen UI keeps the GS open, so close the selector before the reset.
	if (s_gs_open_on_initialize)
	{
		MTGS::RunOnGSThread(&SaveStateSelectorUI::DestroyTextures);
		MTGS::WaitGS(false);
		MTGS::ResetGS(true);
		MTGS::GameChanged();
	}
	else
	{
		MTGS::WaitForClose();
	}

	DEV9shutdown();

	if (GSDumpReplayer::IsReplayingDump())
		GSDumpReplayer::Shutdown();
	else if (!discard)
		cdvdSaveNVRAM();

	if (Arcade::IsActive())
		ACSRAM::WriteFile();
	CloseArcadeGame();

	cdvdUnlock();

	s_state.store(VMState::Shutdown, std::memory_order_release);
	FullscreenUI::OnVMDestroyed();
	SaveStateSelectorUI::Clear();
	UpdateInhibitScreensaver(false);
	Host::OnVMDestroyed();

	StopFMV();

	// clear out any potentially-incorrect settings from the last game
	LoadSettings();
	UpdateLimiterGraphics(false);
	// (the global setting may have been changed while the game ran: that is not a change made with no VM)
	vuAotNoteGlobalSetting(GetGlobalVuAot());
}

bool VMManager::RequestReset()
{
	if (MemcardBusy::IsBusy())
	{
		Host::AddIconOSDMessage("RequestReset", ICON_FA_TRIANGLE_EXCLAMATION,
			TRANSLATE_STR("VMManager",
				"The memory card is busy, so the reset operation has been cancelled to prevent data loss."),
			Host::OSD_WARNING_DURATION);
		return false;
	}

	VMManager::Reset();

	return true;
}

void VMManager::Reset()
{
#ifdef __ANDROID__
	PanelSync::Stop(true);
#endif
	pxAssert(HasValidVM());

	// Inside Execute() this is called from the event test, at vsync, which is in the middle of
	// event handling. Resetting everything there breaks some games (e.g. TC:NYC). So tell the
	// CPU to leave its execution, and reset once it has. A stop asked for meanwhile wins.
	if (s_inside_execution)
	{
		// The machine a broken state left does not need the reset any more once another state has loaded in full.
		s_after_execution.push_back([for_broken_state = SaveState_IsPartlyLoaded()]() {
			if (HasValidVM() && (!for_broken_state || SaveState_IsPartlyLoaded()))
				Reset();
		});
		Cpu->ExitExecution();
		return;
	}

	if (PineDebug::Dirty())
	{
		Host::RequestVMShutdown(false, false, false);
		return;
	}

	if (!Achievements::ConfirmSystemReset())
		return;

	PineDebug::Invalidate();

	// Re-enforce hardcode mode constraints if we're now enabling it.
	if (!GSDumpReplayer::IsReplayingDump() && Achievements::ResetHardcoreMode(false))
		ApplySettings();

	IopThread::VmHold iop_hold;

	vu1Thread.WaitVU();
	vu1Thread.Reset();
	MTGS::WaitGS();
	StopFMV();

	const bool elf_was_changed = (s_current_crc != 0);
	ClearELFInfo();
	if (elf_was_changed)
		HandleELFChange(false);

	Achievements::ResetClient();

	mmap_ResetBlockTracking();
	memSetExtraMemMode(EmuConfig.Cpu.ExtraMemory);
	vuAotResetStickyTripwire();
	// The reset puts the IOP back in PS2 mode, so a VM that a PS1 game demoted to Off gets its IOP
	// thread back. The mode is chosen before the recompilers are reset, which generates the EE
	// dispatcher for it.
	IopThread::ChooseModeForReset();
	EECycleRate::SyncToConfigured();
	EECycleRateSampler::OnLifecycleReset("VM reset");
	Internal::ClearCPUExecutionCaches();
	memBindConditionalHandlers();
	SysMemory::Reset();
	cpuReset();
	IopThread::SyncThread();
	IopThread::ResyncClocks();
	Placement::PublishSettings();
	hwReset();
	if (Arcade::IsActive())
		ResetArcadeBoard();

	if (g_InputRecording.isActive())
	{
		g_InputRecording.handleReset();
		MTGS::PresentCurrentFrame();
	}

	ResetFrameLimiter();
	RestartFastForwardResolution();
	GSPace::OnBoot();
	AutoTune::OnSceneChanged();
	Placement::OnSceneChanged();
}

bool SaveStateBase::vmFreeze()
{
	const u32 prev_crc = s_current_crc;
	const std::string prev_elf = s_elf_path;
	const bool prev_elf_executed = s_elf_executed;
	Freeze(s_current_crc);
	FreezeString(s_elf_path);
	Freeze(s_elf_executed);

	// We have to test all the variables here, because we could be loading a state created during ELF load, after the ELF has loaded.
	if (IsLoading())
	{
		const auto* exe = PineDebug::Checkpoint::Internal::ApprovedExecutable();
		if (exe && (!IsOkay() || s_elf_path != exe->path || s_current_crc != exe->crc || !s_elf_executed ||
			VMManager::GetDiscELF() != exe->path || VMManager::GetDiscCRC() != exe->crc || !PineDebug::IsolatedStorage()))
			return false;

		if (s_current_crc != prev_crc)
			s_elf_digest.clear();

		// Might need new ELF info.
		if (exe || s_elf_path != prev_elf)
		{
			if (s_elf_path.empty())
			{
				// Shouldn't have executed a non-existant ELF.. unless you load state created from a deleted ELF override I guess.
				if (s_elf_executed)
					Console.Error("Somehow executed a non-existant ELF");
				VMManager::ClearELFInfo();
			}
			else
			{
				VMManager::UpdateELFInfo(std::move(s_elf_path));
			}
		}

		if (s_current_crc != prev_crc || s_elf_path != prev_elf || s_elf_executed != prev_elf_executed)
			VMManager::HandleELFChange(true);
	}

	return IsOkay();
}

std::string VMManager::GetSaveStateFileName(const char* game_serial, u32 game_crc, s32 slot, bool backup)
{
	std::string filename;
	if (std::strlen(game_serial) > 0)
	{
		if (slot == SAVESTATE_SLOT_AUTOSAVE)
			filename = fmt::format("{} ({:08X}).autosave.p2s", game_serial, game_crc);
		else if (slot < 0)
			filename = fmt::format("{} ({:08X}).resume.p2s", game_serial, game_crc);
		else if (backup)
			filename = fmt::format("{} ({:08X}).{:02d}.p2s.backup", game_serial, game_crc, slot);
		else
			filename = fmt::format("{} ({:08X}).{:02d}.p2s", game_serial, game_crc, slot);

		filename = Path::Combine(EmuFolders::Savestates, filename);
	}

	return filename;
}

std::string VMManager::GetSaveStateFileName(const char* filename, s32 slot, bool backup)
{
	pxAssertRel(!HasValidVM(), "Should not have a VM when calling the non-gamelist GetSaveStateFileName()");

	std::string ret;
	std::string serial;
	u32 crc;
	if (GameList::GetSerialAndCRCForFilename(filename, &serial, &crc))
		ret = GetSaveStateFileName(serial.c_str(), crc, slot, backup);

	return ret;
}

bool VMManager::HasSaveStateInSlot(const char* game_serial, u32 game_crc, s32 slot)
{
	const std::string filename(GetSaveStateFileName(game_serial, game_crc, slot));
	if (filename.empty())
		return false;

	std::unique_lock lock(s_pending_saves_mutex);
	return std::find(s_pending_saves.begin(), s_pending_saves.end(), filename) != s_pending_saves.end() ||
		   FileSystem::FileExists(filename.c_str());
}

std::string VMManager::GetCurrentSaveStateFileName(s32 slot, bool backup)
{
	std::unique_lock lock(s_info_mutex);
	return GetSaveStateFileName(s_disc_serial.c_str(), s_disc_crc, slot, backup);
}

static void FinishStateLoad(const char* filename)
{
	Host::OnSaveStateLoaded(filename, true);
	GSPace::OnStateLoaded();
	RestartFastForwardResolution();
	// A state taken in the game skips the entry point, which normally reports this.
	if (s_elf_executed)
		VMManager::NotifyBootPatchesApplied();
	PadScript::OnStateLoaded();
	if (g_InputRecording.isActive())
	{
		g_InputRecording.handleLoadingSavestate();
		MTGS::PresentCurrentFrame();
	}

	AutoTune::OnSceneChanged();
	Placement::OnSceneChanged();

	// A state load replaces the guest wholesale, so every window of evidence about the one
	// that was running describes a scene that is gone.
	EECycleRateSampler::OnLifecycleReset("save-state load");
}

#ifdef ENABLE_PINE_DEBUGGER
bool PineDebug::Checkpoint::Reload(Error* error)
{
	const auto bytes = Internal::Bytes();
	if (bytes.empty() || VMManager::GetState() != VMState::Paused || !IsolatedStorage() ||
		Achievements::IsHardcoreModeActive() || GSDumpReplayer::IsReplayingDump() ||
		MemcardBusy::IsBusy() || g_InputRecording.isActive())
	{
		Error::SetString(error, "Checkpoint loading requires a paused, isolated runner.");
		return false;
	}

	// The debugger owns the epoch transition and discards the VM on failure.
	constexpr const char* label = "<checkpoint>";
	Host::OnSaveStateLoading(label);
	if (!SaveState_UnzipFromBuffer(bytes.data(), bytes.size(), error))
		return false;
	if (!IsolatedStorage() || !VMManager::Internal::HasBootedELF())
	{
		Error::SetString(error, "Checkpoint loading changed storage or executable identity.");
		return false;
	}
	FinishStateLoad(label);
	MemcardBusy::CheckSaveStateDependency();
	return true;
}
#endif

// Whether a state may be loaded now. If so, what refers to the machine as it is now ends here.
static bool BeginStateLoad(const char* filename, Error* error)
{
	if (!PineDebug::Checkpoint::Input().empty())
	{
		Error::SetString(error, "Only the registered checkpoint can be loaded.");
		return false;
	}
	if (GSDumpReplayer::IsReplayingDump())
	{
		Error::SetString(error, TRANSLATE_STR("VMManager", "Cannot load state while replaying a GS dump."));
		return false;
	}

#ifdef __ANDROID__
	PanelSync::Restart(true);
#endif
	if (PineDebug::Dirty())
	{
		Error::SetStringView(error, "Close the edited debugger session before loading a state.");
		return false;
	}
	PineDebug::Invalidate();
	Host::OnSaveStateLoading(filename);
	return true;
}

bool VMManager::DoLoadState(const char* filename, Error* error)
{
	if (!BeginStateLoad(filename, error))
		return false;

	// The file may still be being written.
	WaitForSaveStateFlush();
	if (!SaveState_UnzipFromDisk(filename, error))
		return false;

	FinishStateLoad(filename);
	MemcardBusy::CheckSaveStateDependency();
	return true;
}

// The machine as it is now, for a save state.
static std::unique_ptr<ArchiveEntryList> DownloadState(const char* filename, Error* error)
{
	if (GSDumpReplayer::IsReplayingDump())
	{
		Error::SetString(error, TRANSLATE_STR("VMManager", "Cannot save state while replaying a GS dump."));
		return nullptr;
	}
	if (PineDebug::Dirty())
	{
		Error::SetStringView(error, "Cannot save an edited debugger session.");
		return nullptr;
	}

	IopThread::VmHold iop_hold;
	Host::OnSaveStateSaving(filename);
	return SaveState_DownloadState(error);
}

void VMManager::DoSaveState(const char* filename, s32 slot_for_message, bool zip_on_thread, bool backup_old_state, std::function<void(const std::string&)> error_callback)
{
	Error error;
	std::unique_ptr<ArchiveEntryList> elist = DownloadState(filename, &error);
	if (!elist)
	{
		error_callback(error.GetDescription());
		return;
	}

	std::unique_ptr<SaveStateScreenshotData> screenshot = SaveState_SaveScreenshot();

	std::unique_lock lock(s_pending_saves_mutex);
	const auto save = s_pending_saves.emplace(s_pending_saves.end(), filename);
	lock.unlock();

	if (zip_on_thread)
	{
		std::thread(&VMManager::ZipSaveStateInTurn, std::move(elist), std::move(screenshot), save, slot_for_message,
			backup_old_state, std::move(error_callback))
			.detach();
	}
	else
	{
		ZipSaveStateInTurn(std::move(elist), std::move(screenshot), save, slot_for_message, backup_old_state,
			std::move(error_callback));
	}

	Host::OnSaveStateSaved(filename);
	MemcardBusy::CheckSaveStateDependency();
	return;
}

// Android labels files 00 through 09 as slots 1 through 10. Keep the file index for OSD keys.
static constexpr s32 DisplaySaveSlot(s32 slot)
{
#ifdef __ANDROID__
	return slot >= 0 && slot < VMManager::NUM_SAVE_STATE_SLOTS ? slot + 1 : slot;
#else
	return slot;
#endif
}

#ifdef __ANDROID__
static_assert(DisplaySaveSlot(0) == 1 && DisplaySaveSlot(9) == 10);
static_assert(DisplaySaveSlot(VMManager::SAVESTATE_SLOT_AUTOSAVE) == VMManager::SAVESTATE_SLOT_AUTOSAVE);
#endif

// Moves a complete state from [written] to [filename]. The state that was there becomes the .backup, in place of an older
// one. If the program ends between the two moves, that state is the .backup and there is none at [filename].
static bool ReplaceStateKeepingBackup(const std::string& written, const char* filename, Error* error)
{
	const std::string backup(fmt::format("{}.backup", filename));
	const bool replaces = FileSystem::FileExists(filename);
	if (replaces)
	{
		Console.WriteLn(fmt::format("Creating save state backup {}...", backup));
		if (!FileSystem::RenamePath(filename, backup.c_str()))
		{
			Error::SetString(error, fmt::format(TRANSLATE_FS("VMManager", "Cannot back up old save state '{}'."), Path::GetFileName(filename)));
			return false;
		}
	}
	if (FileSystem::RenamePath(written.c_str(), filename, error))
		return true;

	if (replaces)
		FileSystem::RenamePath(backup.c_str(), filename);
	return false;
}

void VMManager::ZipSaveState(std::unique_ptr<ArchiveEntryList> elist,
	std::unique_ptr<SaveStateScreenshotData> screenshot, const char* filename,
	s32 slot_for_message, bool backup_old_state, std::function<void(const std::string&)> error_callback)
{
	Common::Timer timer;

	// The older state stays in its place until this one is complete. Without a backup, libzip does it that way by itself.
	const std::string written = backup_old_state ? fmt::format("{}.new", filename) : std::string(filename);
	Error error;
	bool saved = SaveState_ZipToDisk(std::move(elist), std::move(screenshot), written.c_str(), &error);
	if (saved && backup_old_state && !ReplaceStateKeepingBackup(written, filename, &error))
	{
		FileSystem::DeleteFilePath(written.c_str());
		saved = false;
	}
	if (!saved)
	{
		// The player knows the state by the name it was to have.
		error_callback(StringUtil::ReplaceAll(error.GetDescription(), written, filename));
		return;
	}

	if (slot_for_message >= 0 && VMManager::HasValidVM())
	{
		Host::AddIconOSDMessage(fmt::format("SaveStateSlot{}", slot_for_message), ICON_FA_FLOPPY_DISK,
			fmt::format(TRANSLATE_FS("VMManager", "Saved state to slot {}."), DisplaySaveSlot(slot_for_message)),
			Host::OSD_QUICK_DURATION);
	}
	else if (slot_for_message < 0)
	{
		// Autosave / resume slots (negative, e.g. SAVESTATE_SLOT_AUTOSAVE = -2)
		// get no "Saved to slot N" toast, but SaveStateToSlot posted a keyed
		// "Saving state to slot N..." progress message under this same key. The
		// completion callback only fires on error, so on success that keyed
		// message is never cleared — it lingers for its full 60s duration AND
		// survives VM shutdown, so it reappears stuck in the corner the next time
		// you boot a game (the "Save State And Exit then it's stuck saving on the
		// next boot" symptom). Clear it explicitly here.
		Host::RemoveKeyedOSDMessage(fmt::format("SaveStateSlot{}", slot_for_message));
	}

	DevCon.WriteLn("Zipping save state to '%s' took %.2f ms", filename, timer.GetTimeMilliseconds());
}

void VMManager::ZipSaveStateInTurn(std::unique_ptr<ArchiveEntryList> elist,
	std::unique_ptr<SaveStateScreenshotData> screenshot, std::list<std::string>::iterator save,
	s32 slot_for_message, bool backup_old_state, std::function<void(const std::string&)> error_callback)
{
	std::unique_lock lock(s_pending_saves_mutex);
	// Older saves to the same file go first. Otherwise one that takes longer to pack would replace this one.
	s_pending_save_finished.wait(lock, [save]() { return std::find(s_pending_saves.begin(), save, *save) == save; });
#ifdef PCSX2_RECOMPILER_TESTS
	s_pending_save_finished.wait(lock, []() { return !s_hold_saves_for_tests; });
#endif
	lock.unlock();

	ZipSaveState(
		std::move(elist), std::move(screenshot), save->c_str(), slot_for_message, backup_old_state, std::move(error_callback));

	lock.lock();
	s_pending_saves.erase(save);
	s_pending_save_finished.notify_all();
}

void VMManager::WaitForSaveStateFlush()
{
	std::unique_lock lock(s_pending_saves_mutex);
	s_pending_save_finished.wait(lock, []() { return s_pending_saves.empty(); });
}

u32 VMManager::DeleteSaveStates(const char* game_serial, u32 game_crc, bool also_backups /* = true */)
{
	WaitForSaveStateFlush();

	u32 deleted = 0;
	for (s32 i = -1; i <= NUM_SAVE_STATE_SLOTS; i++)
	{
		std::string filename(GetSaveStateFileName(game_serial, game_crc, i));
		if (FileSystem::FileExists(filename.c_str()) && FileSystem::DeleteFilePath(filename.c_str()))
			deleted++;

		// A complete state that the program had no time to move into the slot.
		const std::string written = filename + ".new";
		if (FileSystem::FileExists(written.c_str()) && FileSystem::DeleteFilePath(written.c_str()))
			deleted++;

		if (also_backups)
		{
			filename += ".backup";
			if (FileSystem::FileExists(filename.c_str()) && FileSystem::DeleteFilePath(filename.c_str()))
				deleted++;
		}
	}

	return deleted;
}

static bool CanLoadState(Error* error)
{
	if (Achievements::IsHardcoreModeActive())
	{
		Error::SetString(error,
			TRANSLATE_STR("VMManager", "Cannot load state while RetroAchievements Hardcore Mode is active."));
		return false;
	}

	if (MemcardBusy::IsBusy())
	{
		Error::SetString(error,
			TRANSLATE_STR("VMManager", "The memory card is busy, so the state load operation has been cancelled to prevent data loss."));
		return false;
	}

	return true;
}

bool VMManager::LoadState(const char* filename, Error* error)
{
	return CanLoadState(error) && DoLoadState(filename, error);
}

bool VMManager::LoadStateFromSlot(s32 slot, bool backup, Error* error)
{
	// A slot that is being written has no file yet, or the one from before.
	WaitForSaveStateFlush();

	const std::string filename = GetCurrentSaveStateFileName(slot, backup);
	if (filename.empty() || !FileSystem::FileExists(filename.c_str()))
	{
		Error::SetString(error, TRANSLATE_STR("VMManager", "The save slot is empty."));
		return false;
	}

	if (!LoadState(filename.c_str(), error))
		return false;

#ifdef __ANDROID__
	if (slot < 0)
		return true;
#endif

	if (backup)
	{
		Host::AddIconOSDMessage("LoadStateFromSlot", ICON_FA_FOLDER_OPEN,
			fmt::format(TRANSLATE_FS("VMManager", "Loaded state from backup slot {}."), DisplaySaveSlot(slot)),
			Host::OSD_QUICK_DURATION);
	}
	else
	{
		Host::AddIconOSDMessage("LoadStateFromSlot", ICON_FA_FOLDER_OPEN,
			fmt::format(TRANSLATE_FS("VMManager", "Loaded state from slot {}."), DisplaySaveSlot(slot)),
			Host::OSD_QUICK_DURATION);
	}

	return true;
}

void VMManager::SaveState(
	const char* filename, bool zip_on_thread, bool backup_old_state, std::function<void(const std::string&)> error_callback)
{
	if (MemcardBusy::IsBusy())
	{
		error_callback(TRANSLATE_STR("VMManager",
			"The memory card is busy, so the state save operation has been cancelled to prevent data loss."));
		return;
	}

	DoSaveState(filename, -1, zip_on_thread, backup_old_state, std::move(error_callback));
}

void VMManager::SaveStateToSlot(s32 slot, bool zip_on_thread, std::function<void(const std::string&)> error_callback)
{
	const std::string filename(GetCurrentSaveStateFileName(slot));
	if (filename.empty())
	{
		error_callback(TRANSLATE_STR("VMManager", "Cannot generate filename for save state."));
		return;
	}

	if (MemcardBusy::IsBusy())
	{
		error_callback(TRANSLATE_STR("VMManager",
			"The memory card is busy, so the state save operation has been cancelled to prevent data loss."));
		return;
	}

#ifdef __ANDROID__
	if (slot >= 0)
#endif
	{
		Host::AddIconOSDMessage(fmt::format("SaveStateSlot{}", slot), ICON_FA_FLOPPY_DISK,
			fmt::format(TRANSLATE_FS("VMManager", "Saving state to slot {}..."), DisplaySaveSlot(slot)), 60.0f);
	}

	auto callback = [error_callback = std::move(error_callback), slot](const std::string& error) {
		Host::RemoveKeyedOSDMessage(fmt::format("SaveStateSlot{}", slot));
		error_callback(error);
	};

	return DoSaveState(
		filename.c_str(), slot, zip_on_thread, EmuConfig.BackupSavestate, std::move(callback));
}

bool VMManager::SaveStateToBuffer(std::vector<u8>* state, Error* error)
{
	if (MemcardBusy::IsBusy())
	{
		Error::SetString(error, TRANSLATE_STR("VMManager",
			"The memory card is busy, so the state save operation has been cancelled to prevent data loss."));
		return false;
	}

	std::unique_ptr<ArchiveEntryList> elist = DownloadState("<memory>", error);
	return elist && SaveState_ZipToBuffer(std::move(elist), SaveState_SaveScreenshot(), state, error);
}

bool VMManager::LoadStateFromBuffer(std::span<const u8> state, Error* error)
{
	constexpr const char* label = "<memory>";
	if (!CanLoadState(error) || !BeginStateLoad(label, error) || !SaveState_UnzipFromBuffer(state.data(), state.size(), error))
		return false;

	FinishStateLoad(label);
	return true;
}

LimiterModeType VMManager::GetLimiterMode()
{
	return s_limiter_mode;
}

void VMManager::SetLimiterMode(LimiterModeType type, bool fast_forward_requested)
{
	// A new explicit selection supersedes a held hotkey, even when the mode is unchanged.
	Internal::ResetVMHotkeyState();
	s_fast_forward_requested = fast_forward_requested;
	s_limiter_mode = type;
	UpdateTargetSpeed();
}

float VMManager::GetTargetSpeed()
{
	return s_target_speed;
}

float VMManager::GetTargetSpeedForLimiterMode(LimiterModeType mode)
{
	if (EmuConfig.EnableFastBootFastForward && VMManager::Internal::IsFastBootInProgress())
		return 0.0f;

	switch (mode)
	{
		case LimiterModeType::Nominal:
			return EmuConfig.EmulationSpeed.NominalScalar;

		case LimiterModeType::Slomo:
			return EmuConfig.EmulationSpeed.SlomoScalar;

		case LimiterModeType::Turbo:
			return EmuConfig.EmulationSpeed.TurboScalar;

		case LimiterModeType::Unlimited:
			return 0.0f;

		default:
			ASSUME(false);
	}
}

void VMManager::UpdateTargetSpeed()
{
	// Captured before anything below is recomputed: most calls here (fullscreen toggle, vsync
	// settings apply, ELF executed, FrameRateChanged) leave the deadline unchanged. The cycle-rate
	// governor treats a moved deadline as a lifecycle reset, which costs it its chosen rate and a
	// full warm-up.
	const s64 old_limiter_ticks_per_frame = s_limiter_ticks_per_frame;
	const float old_target_speed = s_target_speed;
	const bool old_use_vsync_for_timing = s_use_vsync_for_timing;

	const float frame_rate = GetFrameRate();
	float target_speed = GetTargetSpeedForLimiterMode(s_limiter_mode);

	s_target_speed_can_sync_to_host = false;
	s_target_speed_synced_to_host = false;
	s_use_vsync_for_timing = false;

	if (EmuConfig.EmulationSpeed.SyncToHostRefreshRate)
	{
		// TODO: This is accessing GS thread state.. I _think_ it should be okay, but I still hate it.
		// We can at least avoid the query in the first place if we're not using sync to host.
		if (const std::optional<float> host_refresh_rate = GSGetHostRefreshRate(); host_refresh_rate.has_value())
		{
			const float host_to_guest_ratio = host_refresh_rate.value() / frame_rate;

			s_target_speed_can_sync_to_host = (host_to_guest_ratio >= 0.95f && host_to_guest_ratio <= 1.05f);
			s_target_speed_synced_to_host = (s_target_speed_can_sync_to_host && target_speed == 1.0f);
			target_speed = s_target_speed_synced_to_host ? host_to_guest_ratio : target_speed;
			s_use_vsync_for_timing = (s_target_speed_synced_to_host && !EmuConfig.GS.SkipDuplicateFrames && EmuConfig.GS.VsyncEnable &&
									  EmuConfig.EmulationSpeed.UseVSyncForTiming);

			Console.WriteLn("Refresh rate: Host=%fhz Guest=%fhz Ratio=%f - %s %s",
				host_refresh_rate.value(), frame_rate, host_to_guest_ratio,
				s_target_speed_can_sync_to_host ? "can sync" : "can't sync",
				s_use_vsync_for_timing ? "and using vsync for pacing" : "and using sleep for pacing");
		}
		else
		{
			ERROR_LOG("Failed to query host refresh rate.");
		}
	}

	const float target_frame_rate = frame_rate * target_speed;

	s_limiter_ticks_per_frame =
		static_cast<s64>(static_cast<double>(GetTickFrequency()) / static_cast<double>(std::max(frame_rate * target_speed, 1.0f)));

	DevCon.WriteLn(fmt::format("Frame rate: {}, target speed: {}, target frame rate: {}, ticks per frame: {}", frame_rate, target_speed,
		target_frame_rate, s_limiter_ticks_per_frame));

#ifdef __ANDROID__
	if (const PanelSync::Reason reason = PanelSync::Eligible();
		old_target_speed != target_speed || (reason != PanelSync::Reason::None && !PanelSync::AtOtherRate(reason)))
		PanelSync::Stop(PanelSync::Forgets(reason));
	else if (old_limiter_ticks_per_frame != s_limiter_ticks_per_frame)
		PanelSync::Restart();
#endif
	const bool volume_slot_changed = SPU2::UsesStandardVolume(s_volume_limiter_mode, old_target_speed) !=
									 SPU2::UsesStandardVolume(s_limiter_mode, target_speed);
	s_volume_limiter_mode = s_limiter_mode;
	if (s_target_speed != target_speed)
	{
		s_target_speed = target_speed;

		{
			// Empties the audio buffer and changes its rate and volume from the producer's side, which is the
			// IOP thread's. Reached from the event test (a frame rate change), so a hold that never sleeps.
			IopThread::VmHold iop_hold(IopThread::HoldKind::Emulation);
			SPU2::OnTargetSpeedChanged();
		}
		ResetFrameLimiter();
	}
	else if (volume_slot_changed)
	{
		// A mode change at the same speed (Turbo at the speed limit, slow motion at 100%) still moves
		// the volume between its two slots; left alone, a mute or stream rebuild would save the
		// volume into the wrong one.
		IopThread::VmHold iop_hold(IopThread::HoldKind::Emulation);
		SPU2::OnVolumeSlotChanged();
	}

	// Only when the deadline actually moved or stopped existing: whatever the governor inferred
	// from the old one no longer holds. If the limiter has gone unlimited or host-vsync paced,
	// Throttle() will not close another window, so this is also the only chance to hand back a
	// rate it had lowered.
	if (s_limiter_ticks_per_frame != old_limiter_ticks_per_frame || s_target_speed != old_target_speed ||
		s_use_vsync_for_timing != old_use_vsync_for_timing)
	{
		EECycleRateSampler::OnLifecycleReset("the frame limiter changed");
	}
	if (HasValidVM() && GSPace::Active())
		GSPace::OnSettingsChanged();

	// Let pacing finish its old completion signals before queuing a possible swapchain change.
	UpdateLimiterGraphics(old_target_speed != s_target_speed);
}

float VMManager::GetFollowedRate()
{
	return PanelSync::followed_rate.load(std::memory_order_relaxed);
}

bool VMManager::IsTargetSpeedAdjustedToHost()
{
	return s_target_speed_synced_to_host;
}

bool VMManager::IsUsingVSyncForTiming()
{
	return s_use_vsync_for_timing || s_paced_by_frontend.load(std::memory_order_relaxed);
}

void VMManager::SetPacedByFrontend(bool paced)
{
	s_paced_by_frontend.store(paced, std::memory_order_relaxed);
}

float VMManager::GetFrameRate()
{
	return GetVerticalFrequency();
}

void VMManager::ResetFrameLimiter()
{
#ifdef __ANDROID__
	PanelSync::Restart();
#else
	s_work_clock.reset();
#endif
	s_limiter_frame_start = GetCPUTicks();
}

#if defined(__linux__)
// The EE thread's timer slack from before its frame limiter last slept to the deadline; 0 when the
// limiter has not changed it.
static thread_local unsigned long t_limiter_saved_slack = 0;

// The limiter's timer slack goes back when it spins again, and when the VM shuts down while it sleeps: the CPU thread
// outlives the VM, and the threads it creates meanwhile would inherit 1 us.
static void RestoreLimiterTimerSlack()
{
	if (t_limiter_saved_slack != 0) [[unlikely]]
	{
		prctl(PR_SET_TIMERSLACK, t_limiter_saved_slack, 0UL, 0UL, 0UL);
		t_limiter_saved_slack = 0;
	}
}
#endif

s64 VMManager::Internal::GetLimiterTicksPerFrame()
{
	return s_limiter_ticks_per_frame;
}

u64 VMManager::Internal::GetLimiterFrameStart()
{
	return s_limiter_frame_start;
}

void VMManager::Internal::Throttle(bool vsync_start)
{
	// The limiter's deadline means nothing across a change of who keeps time, and neither does what the
	// cycle rate governor made of it.
	static bool s_was_paced_by_frontend = false;
	const bool paced_by_frontend = s_paced_by_frontend.load(std::memory_order_relaxed);
	if (paced_by_frontend != s_was_paced_by_frontend)
	{
		s_was_paced_by_frontend = paced_by_frontend;
		ResetFrameLimiter();
		EECycleRateSampler::OnLifecycleReset("the frontend took over or gave back the frame pacing");
		if (GSPace::Active())
			GSPace::OnSettingsChanged();
	}

#ifdef __ANDROID__
	const PanelSync::Reason panel_block = PanelSync::Eligible();
	const bool panel_eligible = panel_block == PanelSync::Reason::None;
	const bool panel_judged = panel_eligible || PanelSync::AtOtherRate(panel_block);
	if (!panel_eligible && PanelSync::beat.owner)
		PanelSync::Stop(!panel_judged && PanelSync::Forgets(panel_block), panel_judged);
	PanelSync::Note(panel_block);
	if (vsync_start)
		PanelSync::Ask(panel_block);
#endif
	if (s_target_speed == 0.0f || s_use_vsync_for_timing || paced_by_frontend)
	{
		// Not frame-limiting this frame (unlimited / host-vsync pacing): invalidate the frame-work
		// period so no wall-time-with-wait duration is measured.
		PerformanceMetrics::OnFrameWorkPaused();
		EECycleRateSampler::OnFrameNotThrottled();
		return;
	}

	const u64 iEnd = GetCPUTicks();

	// Close the active-work segment that just ended (before the limiter sleep below), then re-open
	// one after the sleep. A frame's work is the two segments, one per wait; `frame_end` marks the
	// vsync-end wait that completes it. The ScopedGuard fires on every exit past here, including
	// the missed-frame early return.
	const u64 segment_ticks = PerformanceMetrics::OnFrameWorkSegmentComplete(iEnd, !vsync_start);
	ScopedGuard begin_next_frame_work([]() { PerformanceMetrics::OnFrameWorkBegin(); });

#ifdef __ANDROID__
	const s64 panel_shift = panel_judged ? PanelSync::Adjust(vsync_start, static_cast<s64>(segment_ticks), panel_eligible) : 0;
#else
	constexpr s64 panel_shift = 0;
#endif
	const u64 uExpectedEnd =
		s_limiter_frame_start +
		(vsync_start ? (s_limiter_ticks_per_frame * 0.9) : s_limiter_ticks_per_frame); // Compute when we would expect this frame to end, assuming everything goes perfectly perfect.
	const s64 sDeltaTime = iEnd - uExpectedEnd; // The diff between when we stopped and when we expected to.

	// The frame's segment boundary for the dynamic EE cycle-rate governor and auto-tune's tally.
	// It sits before the sleep so the governor's "active" time excludes the wait for the deadline,
	// and before the missed-frame return because an overrun frame is the one both most need to see.
	//
	// This is the only place a frame is judged late (Late or worse for the governor, Overran for
	// auto-tune). The verdict comes from the vsync-end wait against the full-frame deadline. The
	// vsync-start wait's deadline is 0.9 of that and says nothing about the frame, except when it
	// overran by a whole frame: the missed-frame branch below moves the frame start forward, and
	// the vsync-end verdict would then be taken against the moved deadline.
	EECycleRateLateness lateness = EECycleRateLateness::OnTime;
	if (sDeltaTime >= s_limiter_ticks_per_frame)
		lateness = EECycleRateLateness::Overran;
	else if (!vsync_start && sDeltaTime >= 0)
		lateness = EECycleRateLateness::Late;
	EECycleRateSampler::OnSegmentThrottled(segment_ticks, static_cast<u64>(s_limiter_ticks_per_frame), !vsync_start, lateness);

	// Sample both segments even when dynamic pacing is off. Only its processor-late vote
	// uses work time: a wait at the vsync start's 90% deadline is not processor time, even
	// when the vblank's work then runs past the field's end. Sleeping, missed fields and
	// lag repayment use the real deadline.
	const s64 work_delta = s_work_clock.sample(vsync_start, segment_ticks, s_limiter_ticks_per_frame, sDeltaTime, panel_shift);
	if (GSPace::PacingOn() &&
		GSPace::OnThrottle(vsync_start, sDeltaTime, work_delta, s_limiter_ticks_per_frame, uExpectedEnd, &s_limiter_frame_start))
		return;

	// If frame ran too long...
	if (sDeltaTime >= s_limiter_ticks_per_frame)
	{
		// ... Fudge the next frame start over a bit. Prevents fast forward zoomies.
		s_limiter_frame_start += (sDeltaTime / s_limiter_ticks_per_frame) * s_limiter_ticks_per_frame;
		return;
	}

	// Conversion of delta from CPU ticks to milliseconds; a tick's time value is
	// host-defined, so this has to divide by GetTickFrequency() rather than scale by a constant.
	const s32 msec = static_cast<s32>((sDeltaTime * -1000) / static_cast<s64>(GetTickFrequency()));

	const bool asleep = !Placement::WaitSpins(Placement::WaitGroup::FrameLimiter);
	if (asleep)
	{
		// Sleep to the deadline, and the spin below finds it passed. At a thread's default timer
		// slack (50 us) a sleep of 2 to 14 ms wakes 55 us late at the median on the M2; at 1 us it
		// wakes 5 us late (99th percentile 19 us). The lateness does not add up over frames: the
		// next frame starts at uExpectedEnd, not at the wake-up. The slack goes back when the
		// limiter spins again.
#if defined(__linux__)
		if (t_limiter_saved_slack == 0)
		{
			t_limiter_saved_slack = static_cast<unsigned long>(prctl(PR_GET_TIMERSLACK, 0UL, 0UL, 0UL, 0UL));
			prctl(PR_SET_TIMERSLACK, 1000UL, 0UL, 0UL, 0UL);
		}
#endif
		Threading::SleepUntil(uExpectedEnd);
	}
	else
	{
#if defined(__linux__)
		RestoreLimiterTimerSlack();
#endif
		// If any integer value of milliseconds exists, sleep it off.
		// Prior comments suggested that 1-2 ms sleeps were inaccurate on some OSes;
		// further testing suggests instead that this was utter bullshit.
		if (msec > 1)
		{
			Threading::Sleep(msec - 1);
		}
		if (Placement::LimiterSpinsAlone(iEnd, uExpectedEnd, msec))
			Placement::NoteCaught(Placement::WaitGroup::FrameLimiter);
	}

	// Conversion to milliseconds loses some precision; after sleeping off whole milliseconds,
	// spin the thread without sleeping until we finally reach our expected end time. Hint the
	// spin with the calibrated pause bursts (pause on x86, isb on AArch64) instead of hammering
	// the counter bare - the hint keeps the co-resident cores' throughput and cuts power.
	// The spin is timed by the loop's own clock reads, less any stretch the thread was preempted.
	const u64 spin_begin = GetCPUTicks();
	Threading::SpinTimer spin(spin_begin);
	// A sleep to the deadline ran again this late; the spin's first clock read says when.
	if (asleep)
		Placement::NoteOversleep(Placement::WaitGroup::FrameLimiter, Placement::LimiterOversleep(iEnd, uExpectedEnd, spin_begin));
	u64 spin_now = spin_begin;
	while (spin_now < uExpectedEnd)
	{
		ShortSpin();
		spin_now = GetCPUTicks();
		spin.Check(spin_now);
	}
	{
		Placement::SpinIn group(Placement::WaitGroup::FrameLimiter);
		Threading::AddSpinTime(spin.End());
	}

	if (!vsync_start)
	{
		// Finally, set our next frame start to when this one ends
		s_limiter_frame_start = uExpectedEnd;
	}
}

bool VMManager::Internal::IsFrameAdvancing()
{
	return s_frame_advance_count > 0;
}

#ifdef __ANDROID__
void VMManager::SetAndroidFrameCap(u32 fps)
{
	const u64 interval = (fps && fps < GetFrameRate() - 0.5f) ? GetTickFrequency() / fps : 0;
	GSSetMaxPresentFps(fps, interval);
}
#endif

void VMManager::Internal::FrameRateChanged()
{
	RestartFastForwardResolution();
#ifdef __ANDROID__
	// A saved cap can become effective or ineffective when the game changes video mode.
	SetAndroidFrameCap(GSGetMaxPresentFps());
#endif
	UpdateTargetSpeed();
}

void VMManager::FrameAdvance(u32 num_frames /*= 1*/)
{
	if (!HasValidVM())
		return;

	if (Achievements::IsHardcoreModeActive())
	{
		Host::AddIconOSDMessage("FrameAdvanceHardcoreBlocked", ICON_FA_TRIANGLE_EXCLAMATION,
			TRANSLATE_SV("VMManager", "Cannot frame advance while RetroAchievements Hardcore Mode is active."),
			Host::OSD_WARNING_DURATION);
		return;
	}

	EECycleRateSampler::OnLifecycleReset("frame advance");
	s_frame_advance_count = num_frames;
	SetState(VMState::Running);
}

bool VMManager::IsFrameAdvancing()
{
	return s_frame_advance_count > 0;
}

bool VMManager::ChangeDisc(CDVD_SourceType source, std::string path)
{
	if (PineDebug::Dirty())
		return false;
	PineDebug::Invalidate();

	// Reopens the disc backend and writes the CDVD tray state, which the IOP's CDVD code reads.
	IopThread::VmHold iop_hold;

	const CDVD_SourceType old_type = CDVDsys_GetSourceType();
	const std::string old_path(CDVDsys_GetFile(old_type));

	CDVDsys_ChangeSource(source);
	if (!path.empty())
		CDVDsys_SetFile(source, path);

	Error error;
	const bool result = DoCDVDopen(&error);
	if (result)
	{
		if (source == CDVD_SourceType::NoDisc)
		{
			if (old_path.empty())
				Host::AddIconOSDMessage("ChangeDisc", ICON_FA_COMPACT_DISC, TRANSLATE_SV("VMManager", "No disc to remove."),
					Host::OSD_INFO_DURATION);
			else
			{
				Host::AddIconOSDMessage("ChangeDisc", ICON_FA_COMPACT_DISC, TRANSLATE_SV("VMManager", "Disc removed."),
					Host::OSD_INFO_DURATION);
				Console.WriteLnFmt("Removed disc: '{}'", old_path);
			}
		}
		else
		{
			Host::AddIconOSDMessage("ChangeDisc", ICON_FA_COMPACT_DISC,
				fmt::format(TRANSLATE_FS("VMManager", "Disc changed to '{}'."),
					Path::GetDisplayFileName(CDVDsys_GetFile(CDVDsys_GetSourceType()))),
				Host::OSD_INFO_DURATION);
		}
	}
	else
	{
		Host::AddIconOSDMessage("ChangeDisc", ICON_FA_COMPACT_DISC,
			fmt::format(
				TRANSLATE_FS("VMManager", "Failed to open new disc image '{}'. Reverting to old image.\nError was: {}"),
				Path::GetDisplayFileName(path), error.GetDescription()),
			Host::OSD_ERROR_DURATION);
		CDVDsys_ChangeSource(old_type);
		if (!old_path.empty())
			CDVDsys_SetFile(old_type, std::move(old_path));
		if (!DoCDVDopen(&error))
		{
			Host::AddIconOSDMessage("ChangeDisc", ICON_FA_COMPACT_DISC,
				fmt::format(TRANSLATE_FS("VMManager", "Failed to switch back to old disc image. Removing disc.\nError was: {}"),
					error.GetDescription()),
				Host::OSD_CRITICAL_ERROR_DURATION);
			CDVDsys_ChangeSource(CDVD_SourceType::NoDisc);
			DoCDVDopen(nullptr);
		}
	}
	cdvd.Tray.cdvdActionSeconds = 1;
	cdvd.Tray.trayState = CDVD_DISC_OPEN;
	UpdateDiscDetails(false);
	return result;
}

bool VMManager::SetELFOverride(std::string path)
{
	if (!HasValidVM() || (!path.empty() && !FileSystem::FileExists(path.c_str())))
		return false;

	s_elf_override = std::move(path);
	UpdateDiscDetails(false);

	s_fast_boot_requested = !s_elf_override.empty() || EmuConfig.EnableFastBoot;
	if (s_elf_override.empty())
		Hle_ClearHostRoot();
	else
		Hle_SetHostRoot(s_elf_override.c_str());

	Reset();
	return true;
}

bool VMManager::ChangeGSDump(const std::string& path)
{
	if (!HasValidVM() || !GSDumpReplayer::IsReplayingDump() || !IsGSDumpFileName(path))
		return false;

	if (!GSDumpReplayer::ChangeDump(path.c_str()))
		return false;

	UpdateDiscDetails(false);
	return true;
}

bool VMManager::IsElfFileName(const std::string_view path)
{
	return StringUtil::EndsWithNoCase(path, ".elf");
}

bool VMManager::IsBlockDumpFileName(const std::string_view path)
{
	return StringUtil::EndsWithNoCase(path, ".dump");
}

bool VMManager::IsGSDumpFileName(const std::string_view path)
{
	return (StringUtil::EndsWithNoCase(path, ".gs") || StringUtil::EndsWithNoCase(path, ".gs.xz") ||
			StringUtil::EndsWithNoCase(path, ".gs.zst"));
}

bool VMManager::IsSaveStateFileName(const std::string_view path)
{
	return StringUtil::EndsWithNoCase(path, ".p2s");
}

bool VMManager::IsDiscFileName(const std::string_view path)
{
#ifndef __ANDROID__
	if (StringUtil::EndsWithNoCase(path, ".cue"))
		return true;
#endif
	static const char* extensions[] = {".iso", ".bin", ".img", ".mdf", ".gz", ".cso", ".zso", ".chd"};

	for (const char* test_extension : extensions)
	{
		if (StringUtil::EndsWithNoCase(path, test_extension))
			return true;
	}

	return false;
}

bool VMManager::IsLoadableFileName(const std::string_view path)
{
	return IsDiscFileName(path) || IsElfFileName(path) || IsArcadeGameFileName(path) || IsGSDumpFileName(path) ||
	       IsBlockDumpFileName(path);
}

#ifdef _WIN32
inline void LogUserPowerPlan()
{
	wil::unique_any<GUID*, decltype(&::LocalFree), ::LocalFree> pPwrGUID;
	DWORD ret = PowerGetActiveScheme(NULL, pPwrGUID.put());
	if (ret != ERROR_SUCCESS)
		return;

	UCHAR aBuffer[2048];
	DWORD aBufferSize = sizeof(aBuffer);
	ret = PowerReadFriendlyName(NULL, pPwrGUID.get(), &NO_SUBGROUP_GUID, NULL, aBuffer, &aBufferSize);
	std::string friendlyName(StringUtil::WideStringToUTF8String((wchar_t*)aBuffer));
	if (ret != ERROR_SUCCESS)
		return;

	DWORD acMax = 0, acMin = 0, dcMax = 0, dcMin = 0;

	if (PowerReadACValueIndex(NULL, pPwrGUID.get(), &GUID_PROCESSOR_SETTINGS_SUBGROUP, &GUID_PROCESSOR_THROTTLE_MAXIMUM, &acMax) ||
		PowerReadACValueIndex(NULL, pPwrGUID.get(), &GUID_PROCESSOR_SETTINGS_SUBGROUP, &GUID_PROCESSOR_THROTTLE_MINIMUM, &acMin) ||
		PowerReadDCValueIndex(NULL, pPwrGUID.get(), &GUID_PROCESSOR_SETTINGS_SUBGROUP, &GUID_PROCESSOR_THROTTLE_MAXIMUM, &dcMax) ||
		PowerReadDCValueIndex(NULL, pPwrGUID.get(), &GUID_PROCESSOR_SETTINGS_SUBGROUP, &GUID_PROCESSOR_THROTTLE_MINIMUM, &dcMin))
		return;

	Console.WriteLnFmt(
		"  Power Profile    = '{}'\n"
		"  Power States (min/max)\n"
		"    AC             = {}% / {}%\n"
		"    Battery        = {}% / {}%\n",
		friendlyName.c_str(), acMin, acMax, dcMin, dcMax);
}
#endif

#if defined(_WIN32)
void LogGPUCapabilities()
{
	Console.WriteLn(Color_StrongBlack, "Graphics Adapters Detected:");
#if defined(_WIN32)
	wil::com_ptr_nothrow<IDXGIFactory1> pFactory;
	if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(pFactory.put()))))
		return;

	UINT i = 0;
	wil::com_ptr_nothrow<IDXGIAdapter> pAdapter;
	while (pFactory->EnumAdapters(i, pAdapter.put()) != DXGI_ERROR_NOT_FOUND)
	{
		DXGI_ADAPTER_DESC desc;
		LARGE_INTEGER umdver;
		if (SUCCEEDED(pAdapter->GetDesc(&desc)) && SUCCEEDED(pAdapter->CheckInterfaceSupport(__uuidof(IDXGIDevice), &umdver)))
		{
			Console.WriteLnFmt(
				"  GPU              = {}\n"
				"  Driver Version   = {}.{}.{}.{}\n",
				StringUtil::WideStringToUTF8String(desc.Description),
				umdver.QuadPart >> 48,
				(umdver.QuadPart >> 32) & 0xFFFF,
				(umdver.QuadPart >> 16) & 0xFFFF,
				umdver.QuadPart & 0xFFFF);

			i++;
		}
		else
		{
			break;
		}
	}
#else
	// Credits to neofetch for the following (modified) script
	std::string gpu_script = R"gpu_script(
	lspci -mm |
	awk -F '\"|\" \"|\\(' \
	'/"Display|"3D|"VGA/ {
		a[$0] = $1 "" $3 " " ($(NF-1) ~ /^$|^Device [[:xdigit:]]+$/ ? $4 : $(NF-1))
	}
	END { for (i in a) {
	if (!seen[a[i]]++) {
		sub("^[^ ]+ ", "", a[i]);
		print a[i]
	}
	}}'
	)gpu_script";

	FILE* f = popen(gpu_script.c_str(), "r");
	if (f)
	{
		char buffer[1024];
		while (fgets(buffer, sizeof(buffer), f))
		{
			std::string card(buffer);
			std::string version = "Unknown\n";
			if (card.find("NVIDIA") != std::string::npos)
			{
				// Assumes that all NVIDIA cards use the same driver
				FILE* fnsmi = popen("nvidia-smi --query-gpu=driver_version --format=csv,noheader", "r");
				if (fnsmi)
				{
					if (fgets(buffer, sizeof(buffer), fnsmi))
					{
						version = std::string(buffer);
					}
					pclose(fnsmi);
				}
			}
			else
			{
				// Assuming non-NVIDIA cards are using the mesa driver
				FILE* fglxinfo = popen("glxinfo | sed -n 's/OpenGL version string:/OGL/p'", "r");
				if (fglxinfo)
				{
					if (fgets(buffer, sizeof(buffer), fglxinfo))
					{
						version = std::string(buffer);

						// This path is taken if the card was Intel or AMD
						// If glxinfo is reporting NVIDIA, then it's likely that this is a multi-gpu system
						// and that this version doesn't apply to this AMD / Intel device
						// Alternatively we could use vulkaninfo, which allows us to select the device
						// But I was unable to get that to work on my system
						// So for now, we cannot get the iGPU version on NVIDIA dGPU systems
						if (version.find("NVIDIA") != std::string::npos)
						{
							version = "Unknown (OpenGL default is NVIDIA)\n";
						}
					}
					pclose(fglxinfo);
				}
			}
			Console.WriteLnFmt(
				"  GPU              = {}"
				"  Driver  Version  = {}",
				card, version);
		}
		pclose(f);
	}
#endif
}
#endif

void VMManager::LogCPUCapabilities()
{
	Console.WriteLn(Color_StrongGreen, "PCSX2 %s", BuildVersion::GitRev);
	Console.WriteLnFmt("Savestate version: 0x{:x}\n", g_SaveVersion);
	Console.WriteLn();

	Console.WriteLn(Color_StrongBlack, "Host Machine Init:");

	Console.WriteLnFmt(
		"  Operating System = {}\n"
		"  Available RAM    = {} MB ({:.2f} GB)\n"
		"  Physical RAM     = {} MB ({:.2f} GB)\n",
		GetOSVersionString(),
		GetAvailablePhysicalMemory() / _1mb,
		static_cast<double>(GetAvailablePhysicalMemory()) / static_cast<double>(_1gb),
		GetPhysicalMemory() / _1mb,
		static_cast<double>(GetPhysicalMemory()) / static_cast<double>(_1gb));

	const CPUInfo& cpuinfo = GetCPUInfo();
	Console.WriteLnFmt("  Processor        = {}", cpuinfo.name);
	Console.WriteLnFmt("  Core Count       = {} cores", cpuinfo.num_big_cores + cpuinfo.num_small_cores);
	Console.WriteLnFmt("  Thread Count     = {} threads", cpuinfo.num_threads);
	Console.WriteLnFmt("  Cluster Count    = {} clusters", cpuinfo.num_clusters);
#ifdef _WIN32
	LogUserPowerPlan();
#endif

#ifdef ARCH_X86
	std::string extensions;
	if (g_cpu.vectorISA >= ProcessorFeatures::VectorISA::AVX)
		extensions += "AVX ";
	if (g_cpu.vectorISA >= ProcessorFeatures::VectorISA::AVX2)
		extensions += "AVX2 ";
	if (g_cpu.vectorISA >= ProcessorFeatures::VectorISA::AVX512F)
		extensions += "AVX512F ";
#elif defined(ARCH_ARM64)
	// This arm used to sit nested *inside* the ARCH_X86 block, so it never
	// compiled and the whole "CPU Extensions Detected" section never printed
	// on ARM. NEON on its own says nothing — it is architectural on AArch64 —
	// so report what actually varies across our targets: LSE (absent on the
	// ARMv8.0 handhelds) and SVE (SPU2 selects its SVE2 path at compile time,
	// making a mismatch here the first thing to check on a SIGILL report).
	// cpuinfo_initialize() has already run unconditionally in
	// CPUThreadInitialize, immediately before this function is called.
	std::string extensions;
	if (cpuinfo_has_arm_neon())
		extensions += "NEON ";
	if (cpuinfo_has_arm_atomics())
		extensions += "LSE ";
	if (cpuinfo_has_arm_crc32())
		extensions += "CRC32 ";
	if (cpuinfo_has_arm_sve())
		extensions += "SVE ";
	if (cpuinfo_has_arm_sve2())
		extensions += "SVE2 ";
#endif

	StringUtil::StripWhitespace(&extensions);

	Console.WriteLn(Color_StrongBlack, "CPU Extensions Detected:");
	Console.WriteLnFmt("  {}", extensions);
	Console.WriteLn();

#ifdef ARCH_ARM64
	// Padding to a larger line than the CPU's only costs a few bytes. Padding to a
	// smaller one lets two threads' data share a line, which is worth a warning.
	const size_t runtime_cache_line_size = HostSys::GetRuntimeCacheLineSize();
	if (__cachelinesize < runtime_cache_line_size)
	{
		WARNING_LOG(
			"Cache line size mismatch. This build was compiled with {} byte lines, but the system has {} byte lines.",
			__cachelinesize, runtime_cache_line_size);
	}
#endif

#if defined(_WIN32)
	LogGPUCapabilities();
#endif
}


void VMManager::InitializeCPUProviders()
{
	pxAssert(!s_cpu_providers_initialized);
	vu1Thread.Open();
	if (!SysMemory::HasCodeMemory())
	{
		Console.Warning("Executable code memory is unavailable; skipping recompiler provider initialization");
		return;
	}

	recCpu.Reserve();
	psxRec.Reserve();

	CpuMicroVU0.Reserve();
	CpuMicroVU1.Reserve();

#if defined(_M_X86)
	VifUnpackSSE_Init();
#endif
	s_cpu_providers_initialized = true;
}

void VMManager::ShutdownCPUProviders()
{
	if (s_cpu_providers_initialized)
	{
		if (newVifDynaRec)
		{
			dVifRelease(1);
			dVifRelease(0);
		}

		CpuMicroVU1.Shutdown();
		CpuMicroVU0.Shutdown();

		psxRec.Shutdown();
		recCpu.Shutdown();

		s_cpu_providers_initialized = false;
	}

	vu1Thread.Close();
}

void VMManager::UpdateCPUImplementations()
{
	if (GSDumpReplayer::IsReplayingDump())
	{
		Cpu = &GSDumpReplayerCpu;
		psxCpu = &psxInt;
		CpuVU0 = &CpuIntVU0;
		CpuVU1 = &CpuIntVU1;
		return;
	}

	if (!SysMemory::HasCodeMemory())
	{
		Cpu = &intCpu;
		psxCpu = &psxInt;
		CpuVU0 = &CpuIntVU0;
		CpuVU1 = &CpuIntVU1;
		return;
	}

	VuCachedInterp::SettleVu0();
	Cpu = CHECK_EEREC ? &recCpu : &intCpu;
	psxCpu = CHECK_IOPREC ? &psxRec : &psxInt;

	CpuVU0 = EmuConfig.Cpu.Recompiler.EnableVU0 ? static_cast<BaseVUmicroCPU*>(&CpuMicroVU0) : static_cast<BaseVUmicroCPU*>(&CpuIntVU0);
	CpuVU1 = EmuConfig.Cpu.Recompiler.EnableVU1 ? static_cast<BaseVUmicroCPU*>(&CpuMicroVU1) : static_cast<BaseVUmicroCPU*>(&CpuIntVU1);
}

void VMManager::Internal::ClearCPUExecutionCaches()
{
	// Resets the IOP's code cache with the rest, so the IOP must be held or not running.
	IopThread::AssertHeldOrStopped();

	Cpu->Reset();
	psxCpu->Reset();

	if (s_cpu_providers_initialized)
	{
		// mVU's VU0 needs to be properly initialized for macro mode even if it's not used for micro mode!
		if (CHECK_EEREC && !EmuConfig.Cpu.Recompiler.EnableVU0)
			CpuMicroVU0.Reset();

		if constexpr (newVifDynaRec)
		{
			dVifReset(0);
			dVifReset(1);
		}
	}

	CpuVU0->Reset();
	CpuVU1->Reset();
}

void VMManager::ClampRuntimeConfigToAvailableCPUProviders()
{
	// LoadCoreSettings also runs during app startup, before CPUThreadInitialize
	// establishes the VM memory capability. Do not interpret that unallocated
	// state as an interpreter-only session.
	if (!SysMemory::IsAllocated() || SysMemory::HasCodeMemory())
		return;

	const bool was_using_recompiler =
		EmuConfig.Cpu.Recompiler.EnableEE ||
		EmuConfig.Cpu.Recompiler.EnableIOP ||
		EmuConfig.Cpu.Recompiler.EnableVU0 ||
		EmuConfig.Cpu.Recompiler.EnableVU1 ||
		EmuConfig.Cpu.Recompiler.EnableFastmem;

	EmuConfig.Cpu.Recompiler.EnableEE = false;
	EmuConfig.Cpu.Recompiler.EnableIOP = false;
	EmuConfig.Cpu.Recompiler.EnableVU0 = false;
	EmuConfig.Cpu.Recompiler.EnableVU1 = false;
	EmuConfig.Cpu.Recompiler.EnableFastmem = false;

	if (was_using_recompiler)
	{
		Console.Warning(
			"Executable code memory is unavailable; using EE, IOP, VU0, and VU1 interpreters with fastmem disabled (MTVU remains available)");
	}
}

void VMManager::RunAtExecutionBoundary(std::function<void()> task)
{
	Host::RunOnCPUThread([task = std::move(task)]() mutable {
		if (!s_inside_execution)
		{
			task();
			return;
		}

		s_after_execution.push_back(std::move(task));
		Cpu->ExitExecution();
	});
	// An EE that no longer reaches vsync cannot pump the callback itself.
	s_boundary_requested.store(true);
	if (const auto interrupt = s_interrupt_execution.load())
		interrupt();
}

void VMManager::Execute()
{
	// Check for interpreter<->recompiler switches.
	if (std::exchange(s_cpu_implementation_changed, false))
	{
		// We need to switch the cpus out, and reset the new ones if so.
		IopThread::VmHold iop_hold;
		UpdateCPUImplementations();
		Internal::ClearCPUExecutionCaches();
		Internal::ApplyEEThreadFPCR();
		vtlb_ResetFastmem();
	}

	s_inside_execution = true;
	s_interrupt_execution.store(Cpu->ExitExecution);
	// A post between the last host pump and publishing the interrupt must also get a turn.
	if (!s_boundary_requested.exchange(false))
	{
#ifdef ENABLE_PINE_DEBUGGER
		// Finish the suspended cooperative slice before any EE instruction or IOP interrupt.
		if (PineStep::Continuing(BREAKPOINT_IOP))
			EEsCycle = psxCpu->ExecuteBlock(EEsCycle);
		else
#endif
			Cpu->Execute();
	}
	s_interrupt_execution.store(nullptr, std::memory_order_release);
	s_inside_execution = false;
#ifdef ENABLE_PINE_DEBUGGER
	PineDebug::OnExecutionExit();
#endif
	if (!s_after_execution.empty())
	{
		auto tasks = std::move(s_after_execution);
		s_after_execution.clear();
		for (auto& task : tasks)
			task();
	}
}

void VMManager::IdlePollUpdate()
{
	Achievements::IdleUpdate();

	PollDiscordPresence();

	InputManager::PollSources();
}

void VMManager::SetPaused(bool paused, bool keep_taps)
{
	if (!HasValidVM())
		return;

	Console.WriteLn(paused ? "(VMManager) Pausing..." : "(VMManager) Resuming...");
	SetState(paused ? VMState::Paused : VMState::Running, keep_taps);
}

void VMManager::UpdateLimiterGraphics(bool speed_changed)
{
	// Automatic fast boot can also have a zero target. Only an explicit fast mode changes graphics.
	const bool fast = s_enable_fast_forward_graphics && HasValidOrInitializingVM() &&
		(s_limiter_mode == LimiterModeType::Unlimited ||
			(s_limiter_mode == LimiterModeType::Turbo && EmuConfig.EmulationSpeed.TurboScalar > 1.0f));
	const bool changed = fast != s_fast_forward_graphics;
	const bool was_native = s_fast_forward_resolution.Native();
	if (changed || speed_changed || !s_fast_forward_requested)
		ResetFastForwardResolution();
	s_fast_forward_graphics = fast;
	if (!MTGS::IsOpen())
		return;

	// Presentation mode selection must see the new frame generation setting.
	const bool change_scale = EmuConfig.GS.FastForwardResolution == FastForwardResolutionMode::Native &&
		EmuConfig.GS.UpscaleMultiplier != 1.0f;
	if ((changed && (change_scale || EmuConfig.GS.LsfgEnabled)) || was_native != s_fast_forward_resolution.Native())
		MTGS::ApplySettings();
	if (changed || (speed_changed && !fast))
		MTGS::UpdateVSyncMode();
}

Pcsx2Config::GSOptions VMManager::GetEffectiveGSOptions()
{
	Pcsx2Config::GSOptions options = EmuConfig.GS;
	if (s_fast_forward_graphics)
	{
		// Keep the game's geometry fixes. Changing them purges cached targets
		// that the game may still need for the next picture.
		if (options.FastForwardResolution == FastForwardResolutionMode::Native ||
			(options.FastForwardResolution == FastForwardResolutionMode::Auto && s_fast_forward_resolution.Native()))
			options.UpscaleMultiplier = 1.0f;
		options.LsfgEnabled = false;
	}
	return options;
}

GSVSyncMode VMManager::GetEffectiveVSyncMode()
{
	// Vsync off => always disabled.
	if (s_fast_forward_graphics || !EmuConfig.GS.VsyncEnable)
		return GSVSyncMode::Disabled;

	// If there's no VM, or we're using vsync for timing, then we always use double-buffered (blocking).
	// Try to keep the same present mode whether we're running or not, since it'll avoid flicker.
	const VMState state = GetState();
	const bool valid_vm = (state != VMState::Shutdown && state != VMState::Stopping);
	if (s_target_speed_can_sync_to_host || (!valid_vm && EmuConfig.EmulationSpeed.SyncToHostRefreshRate) ||
		EmuConfig.GS.DisableMailboxPresentation)
	{
		return GSVSyncMode::FIFO;
	}

	// For PAL games, we always want to triple buffer, because otherwise we'll be tearing.
	// Or for when we aren't using sync-to-host-refresh, to avoid dropping frames.
	// Allow present skipping when running outside of normal speed, if mailbox isn't supported.
	return GSVSyncMode::Mailbox;
}

bool VMManager::ShouldAllowPresentThrottle()
{
	const VMState state = GetState();
	const bool valid_vm = (state != VMState::Shutdown && state != VMState::Stopping);
	return (!valid_vm || (!s_target_speed_synced_to_host && s_target_speed != 1.0f));
}

bool VMManager::Internal::WasFastBooted()
{
	return s_fast_boot_requested;
}

bool VMManager::Internal::IsFastBootInProgress()
{
	return s_fast_boot_requested && !HasBootedELF();
}

std::string VMManager::Internal::GetCurrentRegion()
{
	return s_cur_region;
}

void VMManager::Internal::DisableFastBoot()
{
	if (!s_fast_boot_requested)
		return;

	s_fast_boot_requested = false;

	// Stop fast forwarding boot if enabled.
	if (EmuConfig.EnableFastBootFastForward && !s_elf_executed)
		UpdateTargetSpeed();
}

void VMManager::Internal::ApplyEEThreadFPCR()
{
	FPControlRegister fpcr = EmuConfig.Cpu.FPUFPCR;
	if (!CHECK_EEREC)
	{
		// The interpreters do the PS2's rounding in software and need the host to chop and to flush denormals.
		fpcr.SetRoundMode(FPRoundMode::ChopZero);
		fpcr = fpcr.SetFlushToZero(true);
		fpcr = fpcr.SetDenormalsAreZero(true);
	}
	FPControlRegister::SetCurrent(fpcr);
}

bool VMManager::Internal::HasBootedELF()
{
	return VMManager::HasBootedELF();
}

u32 VMManager::Internal::GetCurrentELFEntryPoint()
{
	return s_elf_entry_point;
}

const std::string& VMManager::Internal::GetELFOverride()
{
	return s_elf_override;
}

VMState VMManager::Internal::GetStateForEventTest()
{
	// Relaxed: the caller adds the acquire as a fence where it relies on the value (_cpuEventTest_Shared).
	return s_state.load(std::memory_order_relaxed);
}

bool VMManager::Internal::IsExecutionInterrupted()
{
	return s_state.load(std::memory_order_relaxed) != VMState::Running || s_cpu_implementation_changed;
}

void VMManager::Internal::ELFLoadingOnCPUThread(std::string elf_path)
{
	const bool was_running_bios = (s_current_crc == 0);

	UpdateELFInfo(std::move(elf_path));
	Console.WriteLn(Color_StrongBlue, fmt::format("ELF Loading: {}, Game CRC = {:08X}, EntryPoint = 0x{:08X}",
										  s_elf_path, s_current_crc, s_elf_entry_point));
	s_elf_executed = false;

	// Remove patches, if we're changing games, we don't want to be applying the patch for the old game while it's loading.
	if (!was_running_bios)
	{
		if (!ArePatchesDisabledByEmulationOnlyMode())
			Patch::ReloadPatches(s_disc_serial, 0, false, false, false, true);
		ApplyCoreSettings();
	}
}

void VMManager::Internal::EntryPointCompilingOnCPUThread()
{
	if (s_elf_executed)
		return;

	// Runs inside the EE JIT's compile of the entry point block, with the IOP thread alive. It applies the
	// game's settings, writes the boot patches (IOP patch lines write IOP RAM) and resets the recompilers,
	// the IOP's included, so the IOP is held for all of it.
	IopThread::VmHold iop_hold;

	const bool reset_speed_limiter = (EmuConfig.EnableFastBootFastForward && IsFastBootInProgress());

	Console.WriteLn(
		Color_StrongGreen, fmt::format("ELF {} with entry point at 0x{:08X} is executing.", s_elf_path, s_elf_entry_point));
	s_elf_executed = true;
	AutoTune::OnSceneChanged();
	Placement::OnSceneChanged();

	if (reset_speed_limiter)
	{
		UpdateTargetSpeed();
		PerformanceMetrics::Reset();
	}

	HandleELFChange(true);

#ifdef ENABLE_PINE_DEBUGGER
	const auto before = PineDebug::Entry::Internal::EntryWord();
#endif
	Patch::ApplyBootPatches();
#ifdef ENABLE_PINE_DEBUGGER
	std::optional<PineDebug::Entry::BootWords> boot;
	if (before)
	{
		if (const auto after = PineDebug::Entry::Internal::EntryWord())
			boot = PineDebug::Entry::BootWords{s_elf_entry_point, *before, *after};
	}
#endif
	NotifyBootPatchesApplied();

	// If the config changes at this point, it's a reset, so the game doesn't currently know about the memcard
	// so there's no need to leave the eject running.
	FileMcd_CancelEject();

	// Toss all the recs, we're going to be executing new code.
	mmap_ResetBlockTracking();
	ClearCPUExecutionCaches();

	R5900SymbolImporter.OnElfLoadedInMemory();

#ifdef ENABLE_PINE_DEBUGGER
	if (PineDebug::Entry::Internal::OnEntryCompiling(boot))
	{
		s_frame_advance_count = 0; // Cancel the runner's boot timeout before resuming from entry.
		// The BIOS has finished reading the one file allowed through host:.
		// Revoke that exception before letting guest code run.
		s_elf_override.clear();
	}
#endif

}

static void UpdateFastForwardResolution()
{
	if (!s_fast_forward_requested || EmuConfig.GS.FastForwardResolution != FastForwardResolutionMode::Auto ||
		EmuConfig.GS.UpscaleMultiplier <= 1.0f || !s_fast_forward_resolution.Sampling())
		return;

	const u64 now = GetCPUTicks();
	const u64 last = std::exchange(s_fast_forward_last_field, now);
	if (!last)
		return;

	const double elapsed = static_cast<double>(now - last) / GetTickFrequency();
	const double goal = FastForwardResolution::Goal(EmuConfig.EmulationSpeed.NominalScalar, s_target_speed);
	const bool was_native = s_fast_forward_resolution.Native();
	s_fast_forward_resolution.OnField(elapsed, 1.0 / VMManager::GetFrameRate(), goal);
	if (was_native != s_fast_forward_resolution.Native() && MTGS::IsOpen())
		MTGS::ApplySettings();
}

void VMManager::Internal::VSyncOnCPUThread()
{
	if (s_fast_forward_graphics)
		UpdateFastForwardResolution();

	Pad::UpdateMacroButtons();

	Patch::ApplyVsyncPatches();

	// Frame advance must be done *before* pumping messages, because otherwise
	// we'll immediately reduce the counter we just set.
#ifdef ENABLE_PINE_DEBUGGER
	PineDebug::OnVSync();
#endif
	if (s_frame_advance_count > 0)
	{
		s_frame_advance_count--;
		if (s_frame_advance_count == 0)
		{
			// auto pause at the end of frame advance
			SetState(VMState::Paused);
		}
	}

	Achievements::FrameUpdate();

	PollDiscordPresence();

	AutoTune::OnVSync();
	Placement::OnVSync();

#if defined(__linux__)
	// A syscall the system's seccomp filter refused returned ENOSYS to its caller (see PageFaultHandler::Install).
	for (int nr; (nr = PageFaultHandler::TakeRefusedSyscall()) >= 0;)
		Console.Warning("Host: seccomp refused syscall %d; it returned ENOSYS.", nr);
#endif
}

void VMManager::Internal::PollInputOnCPUThread()
{
	Host::PumpMessagesOnCPUThread();
	InputManager::PollSources();
	Autosave::OnPollInput();

	if (EmuConfig.EnableRecordingTools)
	{
		// This code is called _before_ Counter's vsync end, and _after_ vsync start
		if (g_InputRecording.isActive())
		{
			// Process any outstanding recording actions (ie. toggle mode, stop the recording, etc)
			g_InputRecording.processRecordQueue();
			g_InputRecording.getControls().processControlQueue();
			// Increment our internal frame counter, used to keep track of when we hit the end, etc.
			g_InputRecording.incFrameCounter();
			g_InputRecording.handleExceededFrameCounter();
		}
		// At this point, the PAD data has been read from the user for the current frame
		// so we can either read from it, or overwrite it!
		g_InputRecording.handleControllerDataUpdate();
	}
}

bool VMManager::CpuChangeResetsCodeCaches(const Pcsx2Config& old_config, const Pcsx2Config& new_config)
{
	// No recompiled code depends on whether the IOP thread runs: the EE's event test calls the instance for the mode
	// in effect (g_eventTestShared). Nor on whether the EE governor may act: the code is built from the effective rate
	// and its window (EECycleRate::GetFloor, GetConfigured), and the governor moves the effective rate in the running
	// code itself (EECycleRate::ApplyEffective).
	Pcsx2Config::SpeedhackOptions speedhacks = new_config.Speedhacks;
	speedhacks.iopThread = old_config.Speedhacks.iopThread;
	speedhacks.DynamicEECycleRate = old_config.Speedhacks.DynamicEECycleRate;
	speedhacks.DynamicPacing = old_config.Speedhacks.DynamicPacing;
	return !(new_config.Cpu == old_config.Cpu && new_config.Gamefixes == old_config.Gamefixes && speedhacks == old_config.Speedhacks &&
			 new_config.Profiler == old_config.Profiler);
}

void VMManager::CheckForCPUConfigChanges(const Pcsx2Config& old_config)
{
	const bool governor_changed = EmuConfig.Speedhacks.DynamicEECycleRate != old_config.Speedhacks.DynamicEECycleRate ||
		EmuConfig.Speedhacks.DynamicPacing != old_config.Speedhacks.DynamicPacing ||
		EmuConfig.PerGameClaimsDynamicEECycleRate != old_config.PerGameClaimsDynamicEECycleRate;
	if (!governor_changed && EmuConfig.Cpu == old_config.Cpu && EmuConfig.Gamefixes == old_config.Gamefixes &&
		EmuConfig.Speedhacks == old_config.Speedhacks && EmuConfig.Profiler == old_config.Profiler)
	{
		return;
	}

	if (!CpuChangeResetsCodeCaches(old_config, EmuConfig))
	{
		// The IOP thread on or off: it starts or stops, and the code, the governor's rate and the rest stay.
		if (EmuConfig.Speedhacks.iopThread != old_config.Speedhacks.iopThread)
		{
			Console.WriteLn("Updating the IOP thread...");
			IopThread::OnCpuConfigChanged();
		}
		// The governor on or off: the player's rate back (patched in place, as the governor's own steps are) and the
		// governor started afresh on the new setting. The code stays.
		if (governor_changed)
		{
			Console.WriteLn("Updating the EE cycle-rate governor...");
			EECycleRateSampler::OnLifecycleReset("settings apply");
		}
		return;
	}

	Console.WriteLn("Updating CPU configuration...");

	// The VU1 thread only starts programs, so when it is switched on the EE thread runs the one VU1 is in to its end. That
	// is done with the old settings, which VU1's code and the cache file that new code goes to are for, and before
	// ClearCPUExecutionCaches(), which drops both and VU1's place in the program.
	const bool was_mtvu = old_config.Speedhacks.vuThread;
	if (!was_mtvu && THREAD_VU1)
	{
		const auto cpu = std::exchange(EmuConfig.Cpu, old_config.Cpu);
		const auto speedhacks = std::exchange(EmuConfig.Speedhacks, old_config.Speedhacks);
		const auto gamefixes = std::exchange(EmuConfig.Gamefixes, old_config.Gamefixes);
		vu1Finish(false);
		EmuConfig.Cpu = cpu;
		EmuConfig.Speedhacks = speedhacks;
		EmuConfig.Gamefixes = gamefixes;
	}

	Internal::ApplyEEThreadFPCR();

	// Before the code cache is thrown away below, so no emitted code and the
	// file it works on can disagree about what a slot holds.
	eeFprSyncSlotFormat();

	// The IOP thread mode may have changed with the rest.
	IopThread::OnCpuConfigChanged();

	// Before ClearCPUExecutionCaches() too: the VU1 thread may still be in the code that goes there.
	vif1MtvuChanged(was_mtvu);

	// The VU program cache toggle (EnableVUProgramCache, and EnableVUAot, which
	// turns the cache on) is picked up by the mVUreset that ClearCPUExecutionCaches
	// triggers below — recording and the disk cache are re-synced there from the
	// live config, so no explicit sync is needed here.
	// A settings apply resolves the configured selector afresh; the governor's
	// transient choice does not survive it, and the caches are going anyway.
	EECycleRate::SyncToConfigured();
	EECycleRateSampler::OnLifecycleReset("settings apply");
	Internal::ClearCPUExecutionCaches();
	memBindConditionalHandlers();

	// The reset above has closed the disk cache if nothing asks for it any more and stopped its threads;
	// what vu-aot saved is deleted now that nothing uses it.
	vuAotSettingChanged(old_config.Cpu.Recompiler.EnableVUAot, EmuConfig.Cpu.Recompiler.EnableVUAot,
		EmuConfig.Cpu.Recompiler.EnableVUProgramCache);

	if (EmuConfig.Cpu.Recompiler.EnableFastmem != old_config.Cpu.Recompiler.EnableFastmem)
		vtlb_ResetFastmem();

	// did we toggle recompilers?
	if (EmuConfig.Cpu.CpusChanged(old_config.Cpu))
	{
		// This has to be done asynchronously, since we're still executing the
		// cpu when this function is called. Break the execution as soon as
		// possible and reset next time we're called.
		s_cpu_implementation_changed = true;
	}
}

void VMManager::CheckForGSConfigChanges(const Pcsx2Config& old_config)
{
	if (EmuConfig.GS == old_config.GS)
		return;

	if (EmuConfig.GS.FastForwardResolution != old_config.GS.FastForwardResolution ||
		EmuConfig.GS.UpscaleMultiplier != old_config.GS.UpscaleMultiplier || EmuConfig.GS.Renderer != old_config.GS.Renderer)
		ResetFastForwardResolution();

#ifdef __ANDROID__
	if (EmuConfig.GS.LsfgEnabled != old_config.GS.LsfgEnabled ||
		EmuConfig.GS.VsyncQueueSize != old_config.GS.VsyncQueueSize ||
		EmuConfig.GS.Renderer != old_config.GS.Renderer)
		PanelSync::Stop(EmuConfig.GS.Renderer != old_config.GS.Renderer);
#endif
	Console.WriteLn("Updating GS configuration...");

	// We could just check whichever NTSC or PAL is appropriate for our current mode,
	// but people _really_ shouldn't be screwing with framerate, so whatever.
	if (EmuConfig.GS.FramerateNTSC != old_config.GS.FramerateNTSC ||
		EmuConfig.GS.FrameratePAL != old_config.GS.FrameratePAL)
	{
		UpdateVSyncRate();
		UpdateTargetSpeed();
	}
	else if (EmuConfig.GS.VsyncEnable != old_config.GS.VsyncEnable ||
			 EmuConfig.GS.DisableMailboxPresentation != old_config.GS.DisableMailboxPresentation)
	{
		// Still need to update target speed, because of sync-to-host-refresh.
		UpdateTargetSpeed();
		MTGS::UpdateVSyncMode();
	}

	MTGS::ApplySettings();
}

void VMManager::CheckForEmulationSpeedConfigChanges(const Pcsx2Config& old_config)
{
	if (EmuConfig.EmulationSpeed == old_config.EmulationSpeed)
		return;

	Console.WriteLn("Updating emulation speed configuration");
	if (EmuConfig.EmulationSpeed.NominalScalar != old_config.EmulationSpeed.NominalScalar)
		RestartFastForwardResolution();
	UpdateTargetSpeed();
}

void VMManager::CheckForPatchConfigChanges(const Pcsx2Config& old_config)
{
	if (EmuConfig.EnableCheats == old_config.EnableCheats &&
		EmuConfig.EnableWideScreenPatches == old_config.EnableWideScreenPatches &&
		EmuConfig.EnableNoInterlacingPatches == old_config.EnableNoInterlacingPatches &&
		EmuConfig.EnablePatches == old_config.EnablePatches)
	{
		return;
	}

	Patch::UpdateActivePatches(true, false, true, HasValidVM());

	// This is a bit messy, because the patch config update happens after the settings are loaded,
	// if we disable widescreen patches, we have to reload the original settings again.
	if (Patch::ReloadPatchAffectingOptions())
		MTGS::ApplySettings();
}

void VMManager::CheckForDEV9ConfigChanges(const Pcsx2Config& old_config)
{
	if (EmuConfig.DEV9 == old_config.DEV9)
		return;

	DEV9CheckChanges(old_config);
}

void VMManager::CheckForMemoryCardConfigChanges(const Pcsx2Config& old_config)
{
	bool changed = false;

	for (size_t i = 0; i < std::size(EmuConfig.Mcd); i++)
	{
		if (EmuConfig.Mcd[i].Enabled != old_config.Mcd[i].Enabled ||
			EmuConfig.Mcd[i].Filename != old_config.Mcd[i].Filename)
		{
			changed = true;
			break;
		}
	}

	if (!changed)
		return;

	Console.WriteLn("Updating memory card configuration");

	// force card eject when files change
	for (u32 port = 0; port < 2; port++)
	{
		for (u32 slot = 0; slot < 4; slot++)
		{
			const uint index = FileMcd_ConvertToSlot(port, slot);
			if (EmuConfig.Mcd[index].Enabled != old_config.Mcd[index].Enabled ||
				EmuConfig.Mcd[index].Filename != old_config.Mcd[index].Filename)
			{
				Console.WriteLn("Ejecting memory card %u (port %u slot %u) due to source change", index, port, slot);
				AutoEject::Set(port, slot);
			}
		}
	}
	// force reindexing, mc folder code is janky
	if (!GSDumpReplayer::IsReplayingDump())
		FileMcd_Reopen(GetMemcardFilters());
}

void VMManager::CheckForMiscConfigChanges(const Pcsx2Config& old_config)
{
	if (EmuConfig.EnableFastBootFastForward && !old_config.EnableFastBootFastForward &&
		VMManager::Internal::IsFastBootInProgress())
	{
		UpdateTargetSpeed();
	}

	if (EmuConfig.InhibitScreensaver != old_config.InhibitScreensaver)
		UpdateInhibitScreensaver(EmuConfig.InhibitScreensaver && VMManager::GetState() == VMState::Running);

	if (EmuConfig.EnableDiscordPresence != old_config.EnableDiscordPresence)
	{
		if (EmuConfig.EnableDiscordPresence)
			InitializeDiscordPresence();
		else
			ShutdownDiscordPresence();
	}

	// PINE is the same shape of thing as the Discord integration above -- an optional external
	// service whose entire lifecycle is one bool plus a port -- but it was never wired to the
	// settings path. ReloadPINE() had exactly two callers, CPUThreadInitialize() and
	// UpdateDiscDetails(), so a toggle only took effect at the next app start or game change.
	// On a handheld that reads as a broken switch: the UI says enabled, nothing is listening,
	// and there is no separate window to restart into to discover otherwise.
	//
	// Called unconditionally rather than gated on old_config, because ReloadPINE() compares the
	// request against the LIVE server -- is one initialized, and on which slot -- which is
	// strictly stronger than a config diff. It early-returns when they already agree, and it
	// recovers a server that lost an earlier bind (the port still in TIME_WAIT from a previous
	// run is the usual way that happens) instead of trusting a config value that never changed.
	ReloadPINE();

	// MTVU is one of the structural choices the plan is made under, and the IOP thread may have started or stopped
	// (CheckForCPUConfigChanges ran first). A plan that has not changed is applied again but not logged again.
	Placement::PublishSettings();
}

void VMManager::CheckForConfigChanges(const Pcsx2Config& old_config)
{
	PineDebug::CheckPolicy();
#if defined(__ANDROID__) || (defined(__APPLE__) && TARGET_OS_IPHONE)
	// The live Turbo multiplier comes from the slider or a shortcut. Neither a settings
	// reload nor an ELF change should replace it with the INI default.
	if (HasValidVM() && s_limiter_mode == LimiterModeType::Turbo)
		EmuConfig.EmulationSpeed.TurboScalar = old_config.EmulationSpeed.TurboScalar;
#endif
#if defined(__APPLE__) && TARGET_OS_IPHONE
	// GSreopen would recreate the Metal device under the running game, so a
	// renderer, AA1 or back thread change brought in by a reload waits for the next boot.
	// So does another memory card: a game keeps the card table it has read.
	if (MTGS::IsOpen())
	{
		std::copy(std::begin(old_config.Mcd), std::end(old_config.Mcd), std::begin(EmuConfig.Mcd));
		EmuConfig.GS.Renderer = old_config.GS.Renderer;
		EmuConfig.GS.HWAA1 = old_config.GS.HWAA1;
		EmuConfig.GS.BackThread = old_config.GS.BackThread;
	}
#endif

	if (HasValidVM())
	{
		if (EmuConfig.Speedhacks.DynamicPacing)
			CancelPacedGovernorTrial();
		CheckForCPUConfigChanges(old_config);
		CheckForEmulationSpeedConfigChanges(old_config);
		if (EmuConfig.Speedhacks.DynamicPacing != old_config.Speedhacks.DynamicPacing)
		{
			// Running settings changes already drained VU1. A paused VM may
			// have queued more work since the pause.
			if (GetState() != VMState::Running && THREAD_VU1)
				vu1Thread.WaitVU();
			GSPace::OnSettingsChanged();
		}
		CheckForPatchConfigChanges(old_config);
		SPU2::CheckForConfigChanges(old_config);
		CheckForDEV9ConfigChanges(old_config);
		if (Arcade::IsActive())
			ACCardReader::CheckForConfigChanges(old_config);
		CheckForMemoryCardConfigChanges(old_config);
		USB::CheckForConfigChanges(old_config);
	}
	else if (GetState() == VMState::Shutdown)
	{
		// The desktop settings window and Big Picture apply settings with no VM too. Nothing is running to
		// reset, but turning vu-aot off still clears what it saved. The test is a change of the global
		// setting since it was last seen with no VM, not old_config against the new one: after a failed
		// boot old_config holds the game's settings layered over the global ones, and leaving a game must
		// never clear the cache, which is shared between games.
		vuAotNoVmSettingsApplied(GetGlobalVuAot(), EmuConfig.Cpu.Recompiler.EnableVUProgramCache);
	}

	// For the big picture UI, we still need to update GS settings, since it's running,
	// and we don't update its config when we start the VM.
	if (HasValidVM() || MTGS::IsOpen())
		CheckForGSConfigChanges(old_config);

	if (EmuConfig.Achievements != old_config.Achievements)
		Achievements::UpdateSettings(old_config.Achievements);

	FullscreenUI::CheckForConfigChanges(old_config);

	CheckForMiscConfigChanges(old_config);

	Host::CheckForSettingsChanges(old_config);
}

void VMManager::ReloadPatches(bool reload_files, bool reload_enabled_list, bool verbose, bool verbose_if_changed)
{
	if (!HasValidVM() || ArePatchesDisabledByEmulationOnlyMode())
		return;

	Patch::ReloadPatches(s_disc_serial, HasBootedELF() ? GetCRCForPatches() : 0, reload_files, reload_enabled_list, verbose, verbose_if_changed);

	// Might change widescreen mode.
	if (Patch::ReloadPatchAffectingOptions())
	{
		ApplyCoreSettings();
		// The patch's deinterlace mode was in EmuConfig before that, so it saw no change to send to the GS thread.
		MTGS::ApplySettings();
	}
}

bool VMManager::IsEmulationOnlyMode()
{
	return s_emulation_only_mode.load(std::memory_order_acquire);
}

static void TryPostEmulationOnlyStartupReady()
{
	if (!s_boot_patches_applied.load(std::memory_order_acquire) ||
		!s_texture_replacement_startup_complete.load(std::memory_order_acquire))
	{
		return;
	}

	bool expected = false;
	if (!s_emulation_only_startup_notification_posted.compare_exchange_strong(
			expected, true, std::memory_order_acq_rel, std::memory_order_acquire))
	{
		return;
	}

#if defined(__APPLE__) && TARGET_OS_IPHONE
	ARMSX2_PostEmulationOnlyStartupReady();
#endif
}

void VMManager::NotifyBootPatchesApplied()
{
	s_boot_patches_applied.store(true, std::memory_order_release);
	TryPostEmulationOnlyStartupReady();
}

void VMManager::NotifyTextureReplacementStartupComplete()
{
	s_texture_replacement_startup_complete.store(true, std::memory_order_release);
	TryPostEmulationOnlyStartupReady();
}

void VMManager::ReleaseNonEssentialRuntimeResources(u32 release_flags)
{
	if (!HasValidVM())
		return;

	release_flags &= EMULATION_ONLY_RELEASE_ALL;
	s_emulation_only_release_flags.store(release_flags, std::memory_order_release);
	s_emulation_only_mode.store(true, std::memory_order_release);

	// These are runtime copies. Persistent user settings are intentionally unchanged and
	// LoadSettings() restores them for the next VM session.
	if (release_flags & EMULATION_ONLY_RELEASE_PINE)
		EmuConfig.EnablePINE = false;
	if (release_flags & EMULATION_ONLY_RELEASE_DISCORD_PRESENCE)
		EmuConfig.EnableDiscordPresence = false;
	if (release_flags & EMULATION_ONLY_RELEASE_ACHIEVEMENTS)
		EmuConfig.Achievements.Enabled = false;
	if (release_flags & EMULATION_ONLY_RELEASE_PATCHES)
	{
		EmuConfig.EnablePatches = false;
		EmuConfig.EnableCheats = false;
		EmuConfig.EnableWideScreenPatches = false;
		EmuConfig.EnableNoInterlacingPatches = false;
	}

	if (release_flags & EMULATION_ONLY_RELEASE_PINE)
		PINEServer::Deinitialize();
	if (release_flags & EMULATION_ONLY_RELEASE_DISCORD_PRESENCE)
		ShutdownDiscordPresence();
	if (release_flags & EMULATION_ONLY_RELEASE_ACHIEVEMENTS)
		Achievements::Shutdown(false);

	if ((release_flags & EMULATION_ONLY_RELEASE_INPUT_RECORDING) && g_InputRecording.isActive())
		g_InputRecording.stop();

	if (release_flags & EMULATION_ONLY_RELEASE_PATCHES)
		Patch::UnloadPatches();

	if (release_flags & EMULATION_ONLY_RELEASE_OSD)
	{
		Host::ClearOSDMessages();

		// Disable every live OSD feed without persisting the user's selected preset.
		GSConfig.OsdMessagesPos = OsdOverlayPos::None;
		GSConfig.OsdPerformancePos = OsdOverlayPos::None;
		GSConfig.OsdShowSpeed = false;
		GSConfig.OsdShowFPS = false;
		GSConfig.OsdShowVPS = false;
		GSConfig.OsdShowResolution = false;
		GSConfig.OsdShowGSStats = false;
		GSConfig.OsdShowCPU = false;
		GSConfig.OsdShowGPU = false;
		GSConfig.OsdShowGPUDebug = false;
		GSConfig.OsdShowGPUStats = false;
		GSConfig.OsdShowIndicators = false;
		GSConfig.OsdShowFrameTimes = false;
		GSConfig.OsdShowHardwareInfo = false;
		GSConfig.OsdShowVersion = false;
		GSConfig.OsdShowSettings = false;
		GSConfig.OsdshowPatches = false;
		GSConfig.OsdShowInputs = false;
		GSConfig.OsdShowInputRec = false;
		GSConfig.OsdShowTextureReplacements = false;
	}

	Console.WriteLn("Emulation-only mode: released optional runtime services and overlays.");
}

void VMManager::EnforceAchievementsChallengeModeSettings()
{
	if (!Achievements::IsHardcoreModeActive())
	{
		return;
	}

	PineDebug::RevokeForPolicy();
	static constexpr auto ClampSpeed = [](float& rate) {
		if (rate > 0.0f && rate < 1.0f)
			rate = 1.0f;
	};

	// Can't use slow motion.
	ClampSpeed(EmuConfig.EmulationSpeed.NominalScalar);
	ClampSpeed(EmuConfig.EmulationSpeed.TurboScalar);
	ClampSpeed(EmuConfig.EmulationSpeed.SlomoScalar);

	// Can't use cheats.
	if (EmuConfig.EnableCheats)
	{
		Host::AddIconOSDMessage("ChallengeDisableCheats", ICON_FA_TRIANGLE_EXCLAMATION,
			TRANSLATE_SV("VMManager", "Cheats have been disabled due to RetroAchievements Hardcore Mode."),
			Host::OSD_WARNING_DURATION);
		EmuConfig.EnableCheats = false;
	}

	// Input recording/playback is probably an issue.
	EmuConfig.EnableRecordingTools = false;

	// Framerates should be at default.
	EmuConfig.GS.FramerateNTSC = Pcsx2Config::GSOptions::DEFAULT_FRAME_RATE_NTSC;
	EmuConfig.GS.FrameratePAL = Pcsx2Config::GSOptions::DEFAULT_FRAME_RATE_PAL;

	// You can overclock, but not underclock (since that might slow down the game and make it easier).
	EmuConfig.Speedhacks.ClampForHardcoreMode();
}

void VMManager::LogUnsafeSettingsToConsole(const std::string& messages)
{
	// a not-great way of getting rid of the icons for the console message
	std::string console_messages(messages);
	for (;;)
	{
		const std::string::size_type pos = console_messages.find("\xef");
		if (pos != std::string::npos)
		{
			console_messages.erase(pos, pos + 3);
			console_messages.insert(pos, "[Unsafe Settings]");
		}
		else
		{
			break;
		}
	}
	Console.Warning(console_messages);
}

void VMManager::WarnAboutUnsafeSettings()
{
	if (!EmuConfig.WarnAboutUnsafeSettings)
		return;

	// Auto-tune applies settings six to nine times in a convergence; a toast for each would bury its own message.
	if (AutoTune::IsApplyingSettings())
		return;

	std::string messages;
	auto append = [&messages](const char* icon, const std::string_view msg) {
		messages += icon;
		messages += ' ';
		messages += msg;
		messages += '\n';
	};

	if (EmuConfig.Speedhacks.fastCDVD)
		append(ICON_FA_COMPACT_DISC, TRANSLATE_SV("VMManager", "Fast CDVD is enabled, this may break games."));
	if (EmuConfig.Speedhacks.EECycleRate != 0 || EmuConfig.Speedhacks.EECycleSkip != 0)
	{
		append(ICON_FA_GAUGE_SIMPLE_HIGH,
			TRANSLATE_SV("VMManager", "Cycle rate/skip is not at default, this may crash or make games run too slow."));
	}

	const bool is_sw_renderer = EmuConfig.GS.Renderer == GSRendererType::SW;
	if (!is_sw_renderer)
	{
		// HW renderer settings.
		if (EmuConfig.GS.UpscaleMultiplier < 1.0f)
		{
			append(ICON_FA_TV,
				TRANSLATE_SV("VMManager", "Upscale multiplier is below native, this will break rendering."));
		}
		if (EmuConfig.GS.TriFilter != TriFiltering::Automatic)
		{
			append(ICON_FA_PAGER,
				TRANSLATE_SV("VMManager", "Trilinear filtering is not set to automatic. This may break rendering in some games."));
		}
		if (EmuConfig.GS.AccurateBlendingUnit <= AccBlendLevel::Minimum)
		{
			append(ICON_FA_PAINTBRUSH,
				TRANSLATE_SV("VMManager", "Blending Accuracy is below Basic, this may break effects in some games."));
		}
		// NOT a relational comparison: Asynchronous (5) was appended after Disabled (4), so the
		// enum is no longer ordered by accuracy and `> EnabledForceFull` wrongly flags Async while
		// the ordering trap is exactly what the rest of the port was rewritten to avoid.
		if (!IsHardwareDownloadReadbackEnabled(EmuConfig.GS.HWDownloadMode))
		{
			append(ICON_FA_DOWNLOAD,
				TRANSLATE_SV("VMManager", "Hardware Download Mode is not set to Accurate, this may break rendering in some games."));
		}
		if (EmuConfig.GS.GPUPaletteConversion)
		{
			append(ICON_FA_CIRCLE_EXCLAMATION,
				TRANSLATE_SV("VMManager", "GPU Palette Conversion is enabled, this may reduce performance."));
		}
		if (EmuConfig.GS.TexturePreloading != TexturePreloadingLevel::Full)
		{
			append(ICON_FA_CIRCLE_EXCLAMATION,
				TRANSLATE_SV("VMManager", "Texture Preloading is not Full, this may reduce performance."));
		}
		if (EmuConfig.GS.UserHacks_EstimateTextureRegion)
		{
			append(ICON_FA_CIRCLE_EXCLAMATION,
				TRANSLATE_SV("VMManager", "Estimate texture region is enabled, this may reduce performance."));
		}
		if (EmuConfig.GS.UserHacks_DrawBuffering)
		{
			append(ICON_FA_CIRCLE_EXCLAMATION,
				TRANSLATE_SV("VMManager", "Draw Buffering is enabled, this may result in graphical errors."));
		}
		if (EmuConfig.GS.UserHacks_RewriteLargeSTCoords)
		{
			append(ICON_FA_CIRCLE_EXCLAMATION,
				TRANSLATE_SV("VMManager", "Rewrite large ST is enabled, this may reduce performance."));
		}
		if (EmuConfig.GS.DumpReplaceableTextures)
		{
			append(ICON_FA_CIRCLE_EXCLAMATION,
				TRANSLATE_SV("VMManager", "Texture dumping is enabled, this will continually dump textures to disk."));
		}
		if (!EmuConfig.GS.HWMipmap)
		{
			append(ICON_FA_IMAGES,
				TRANSLATE_SV("VMManager", "Mipmapping is disabled. This may break rendering in some games."));
		}
		if (EmuConfig.GS.HWAccurateAlphaTest)
		{
			append(ICON_FA_IMAGES,
				TRANSLATE_SV("VMManager", "Accurate Alpha Test is enabled, this may reduce performance."));
		}
		if (EmuConfig.GS.HWAA1)
		{
			append(ICON_FA_CIRCLE_EXCLAMATION,
				TRANSLATE_SV("VMManager", "AA1 is enabled, this may severely degrade performance."));
		}
		if (EmuConfig.GS.DepthFeedbackMode != GSDepthFeedbackMode::Auto)
		{
			append(ICON_FA_IMAGES,
				TRANSLATE_SV("VMManager", "Overriding default depth feedback mode, this may break rendering in some games."));
		}
		if (EmuConfig.GS.UseDebugDevice)
		{
			append(ICON_FA_BUG,
				TRANSLATE_SV("VMManager", "Debug device is enabled. This will massively reduce performance."));
		}
		if (EmuConfig.GS.Dithering == 3)
		{
			append(ICON_FA_TV,
				TRANSLATE_SV("VMManager", "Dithering is set to Force 32 bit. This will break rendering in some games."));
		}
		if (EmuConfig.GS.Dithering == 0)
		{
			append(ICON_FA_TV,
				TRANSLATE_SV("VMManager", "Dithering is disabled. This will cause color banding in some games."));
		}
		if (EmuConfig.GS.IntegerScaling)
		{
			append(ICON_FA_TV,
				TRANSLATE_SV("VMManager", "Integer scaling is enabled. This may shrink the image."));
		}
#if !(defined(__APPLE__) && TARGET_OS_IPHONE)
		// iOS always renders with Metal; "Automatic" is not a meaningful choice
		// there, so this desktop-only warning is a false positive and is omitted.
		static bool render_change_warn = false;
		if (EmuConfig.GS.Renderer != GSRendererType::Auto && EmuConfig.GS.Renderer != GSRendererType::SW && !render_change_warn)
		{
			// show messagesbox
			render_change_warn = true;

			append(ICON_FA_CIRCLE_EXCLAMATION,
				TRANSLATE_SV("VMManager", "Graphics API is not set to Automatic. This may cause performance problems and graphical issues."));
		}
#endif
	}
	if (EmuConfig.GS.DumpGSData)
	{
		const std::string& dir = is_sw_renderer ? EmuConfig.GS.SWDumpDirectory : EmuConfig.GS.HWDumpDirectory;
		append(ICON_FA_LAYER_GROUP, fmt::format(TRANSLATE_FS("VMManager", "Dumping draw data to {}."), dir));
	}
	if (EmuConfig.GS.TextureFiltering != BiFiltering::PS2)
	{
		append(ICON_FA_FILTER,
			TRANSLATE_SV("VMManager",
				"Texture filtering is not set to Bilinear (PS2). This will break rendering in some games."));
	}
	if (EmuConfig.Cpu.FPUFPCR.GetRoundMode() != FPRoundMode::ChopZero)
	{
		append(ICON_PF_MICROCHIP,
			TRANSLATE_SV("VMManager", "EE FPU Round Mode is not set to default, this may break some games."));
	}
	if (!EmuConfig.Cpu.Recompiler.fpuOverflow || EmuConfig.Cpu.Recompiler.fpuExtraOverflow ||
		EmuConfig.Cpu.Recompiler.fpuFullMode)
	{
		append(ICON_PF_MICROCHIP,
			TRANSLATE_SV("VMManager", "EE FPU Clamp Mode is not set to default, this may break some games."));
	}
	if (EmuConfig.Cpu.VU0FPCR.GetRoundMode() != FPRoundMode::ChopZero)
	{
		append(ICON_PF_MICROCHIP,
			TRANSLATE_SV("VMManager", "VU0 Round Mode is not set to default, this may break some games."));
	}
	if (EmuConfig.Cpu.VU1FPCR.GetRoundMode() != FPRoundMode::ChopZero)
	{
		append(ICON_PF_MICROCHIP,
			TRANSLATE_SV("VMManager", "VU1 Round Mode is not set to default, this may break some games."));
	}
	if (!EmuConfig.Cpu.Recompiler.vu0Overflow || EmuConfig.Cpu.Recompiler.vu0ExtraOverflow ||
		EmuConfig.Cpu.Recompiler.vu0SignOverflow || EmuConfig.Cpu.Recompiler.vu0ExactMode ||
		!EmuConfig.Cpu.Recompiler.vu1Overflow || EmuConfig.Cpu.Recompiler.vu1ExtraOverflow ||
		EmuConfig.Cpu.Recompiler.vu1SignOverflow || EmuConfig.Cpu.Recompiler.vu1ExactMode)
	{
		append(ICON_PF_MICROCHIP,
			TRANSLATE_SV("VMManager", "VU Clamp Mode is not set to default, this may break some games."));
	}
	// An arcade board runs with Extended RAM because it has it (ApplyArcadeSessionSettings).
	if (EmuConfig.Cpu.ExtraMemory && !Arcade::IsActive())
	{
		append(ICON_PF_MICROCHIP,
			TRANSLATE_SV("VMManager", "Extended RAM is enabled. Compatibility with some games may be affected."));
	}
	if (!EmuConfig.EnableGameFixes)
	{
		append(ICON_FA_GAMEPAD,
			TRANSLATE_SV("VMManager", "Game Fixes are not enabled. Compatibility with some games may be affected."));
	}
	if (!EmuConfig.EnablePatches)
	{
		append(ICON_FA_GAMEPAD,
			TRANSLATE_SV(
				"VMManager", "Compatibility Patches are not enabled. Compatibility with some games may be affected."));
	}
	if (EmuConfig.GS.FramerateNTSC != Pcsx2Config::GSOptions::DEFAULT_FRAME_RATE_NTSC)
		append(ICON_FA_TV, TRANSLATE_SV("VMManager", "Frame rate for NTSC is not default. This may break some games."));
	if (EmuConfig.GS.FrameratePAL != Pcsx2Config::GSOptions::DEFAULT_FRAME_RATE_PAL)
		append(ICON_FA_TV, TRANSLATE_SV("VMManager", "Frame rate for PAL is not default. This may break some games."));

	if (!messages.empty())
	{
		if (messages.back() == '\n')
			messages.pop_back();

		LogUnsafeSettingsToConsole(messages);
		Host::AddKeyedOSDMessage("unsafe_settings_warning", std::move(messages), Host::OSD_WARNING_DURATION);
	}
	else
	{
		Host::RemoveKeyedOSDMessage("unsafe_settings_warning");
	}

	messages.clear();
#ifdef __APPLE__
	const bool warn_no_recompiler = !DarwinMisc::appStoreBuild;
#else
	constexpr bool warn_no_recompiler = true;
#endif
	if (warn_no_recompiler && !EmuConfig.Cpu.Recompiler.EnableEE)
	{
		append(ICON_FA_CIRCLE_EXCLAMATION,
			TRANSLATE_SV("VMManager", "EE Recompiler is not enabled, this will significantly reduce performance."));
	}
	if (warn_no_recompiler && !EmuConfig.Cpu.Recompiler.EnableVU0)
	{
		append(ICON_FA_CIRCLE_EXCLAMATION,
			TRANSLATE_SV("VMManager", "VU0 Recompiler is not enabled, this will significantly reduce performance."));
	}
	if (warn_no_recompiler && !EmuConfig.Cpu.Recompiler.EnableVU1)
	{
		append(ICON_FA_CIRCLE_EXCLAMATION,
			TRANSLATE_SV("VMManager", "VU1 Recompiler is not enabled, this will significantly reduce performance."));
	}
	if (warn_no_recompiler && !EmuConfig.Cpu.Recompiler.EnableIOP)
	{
		append(ICON_FA_CIRCLE_EXCLAMATION,
			TRANSLATE_SV("VMManager", "IOP Recompiler is not enabled, this will significantly reduce performance."));
	}
	if (EmuConfig.Cpu.Recompiler.EnableEECache)
	{
		append(ICON_FA_CIRCLE_EXCLAMATION,
			TRANSLATE_SV("VMManager", "EE Cache is enabled, this will significantly reduce performance."));
	}
	if (!EmuConfig.Speedhacks.WaitLoop)
	{
		append(ICON_FA_CIRCLE_EXCLAMATION,
			TRANSLATE_SV("VMManager", "EE Wait Loop Detection is not enabled, this may reduce performance."));
	}
	if (!EmuConfig.Speedhacks.IntcStat)
	{
		append(ICON_FA_CIRCLE_EXCLAMATION,
			TRANSLATE_SV("VMManager", "INTC Spin Detection is not enabled, this may reduce performance."));
	}
	if (warn_no_recompiler && !EmuConfig.Cpu.Recompiler.EnableFastmem)
		append(ICON_FA_CIRCLE_EXCLAMATION, TRANSLATE_SV("VMManager", "Fastmem is not enabled, this will reduce performance."));
	if (!EmuConfig.Speedhacks.vu1Instant)
	{
		append(ICON_FA_CIRCLE_EXCLAMATION,
			TRANSLATE_SV("VMManager", "Instant VU1 is disabled, this may reduce performance."));
	}
	if (!EmuConfig.Speedhacks.vuFlagHack)
	{
		append(ICON_FA_CIRCLE_EXCLAMATION,
			TRANSLATE_SV("VMManager", "mVU Flag Hack is not enabled, this may reduce performance."));
	}

	if (!messages.empty())
	{
		if (messages.back() == '\n')
			messages.pop_back();

		LogUnsafeSettingsToConsole(messages);
		Host::AddKeyedOSDMessage("performance_settings_warning", std::move(messages), Host::OSD_WARNING_DURATION);
	}
	else
	{
		Host::RemoveKeyedOSDMessage("performance_settings_warning");
	}
}

void VMManager::UpdateInhibitScreensaver(bool inhibit)
{
	if (s_screensaver_inhibited == inhibit)
		return;

	if (Common::InhibitScreensaver(inhibit))
		s_screensaver_inhibited = inhibit;
	else if (inhibit)
		Console.Warning("Failed to inhibit screen saver.");
}

void VMManager::SaveSessionTime(const std::string& prev_serial)
{
	// A debugger runner or dump replay must not change the player's history.
	if (PineDebug::Entry::Internal::IsRunner() || GSDumpReplayer::IsReplayingDump())
		return;

	if (!prev_serial.empty())
	{
		// round up to seconds
		const std::time_t etime =
			static_cast<std::time_t>(std::round(Common::Timer::ConvertValueToSeconds(std::exchange(s_session_accumulated_playtime, 0))));
		const std::time_t wtime = std::time(nullptr);
		GameList::AddPlayedTimeForSerial(prev_serial, wtime, etime);
	}
}

u64 VMManager::GetSessionPlayedTime()
{
	u64 played = s_session_accumulated_playtime;
	// The stretch since the last resume is only added on pause.
	if (s_state.load(std::memory_order_acquire) == VMState::Running)
		played += static_cast<u64>(Common::Timer::GetCurrentValue()) - s_session_resume_timestamp;
	return static_cast<u64>(std::round(Common::Timer::ConvertValueToSeconds(played)));
}

#ifdef _WIN32

#include "common/RedtapeWindows.h"

static bool s_timer_resolution_increased = false;

void VMManager::SetTimerResolutionIncreased(bool enabled)
{
	if (s_timer_resolution_increased == enabled)
		return;

	if (enabled)
	{
		s_timer_resolution_increased = (timeBeginPeriod(1) == TIMERR_NOERROR);
	}
	else if (s_timer_resolution_increased)
	{
		timeEndPeriod(1);
		s_timer_resolution_increased = false;
	}
}

#else

void VMManager::SetTimerResolutionIncreased(bool enabled)
{
}

#endif

static std::once_flag s_processor_list_initialized;

#if defined(__linux__)

// The performance tier (IopThread::PerformanceMask) of the capacities the thread placement reads.
static u64 GetPerformanceCoresMask()
{
	const std::vector<u32> capacity = Placement::ReadCpuCapacities();
	std::vector<IopThread::CpuCapacity> cpus;
	cpus.reserve(capacity.size());
	for (u32 cpu = 0; cpu < capacity.size(); cpu++)
		cpus.push_back({cpu, capacity[cpu], true});
	return IopThread::PerformanceMask(cpus);
}

#endif

#if defined(__linux__) || defined(_WIN32)

static void InitializeProcessorList()
{
	if (!cpuinfo_initialize())
	{
		ERROR_LOG("cpuinfo_initialize() failed");
		return;
	}

	INFO_LOG("Processor count: {} cores, {} processors, {} clusters",
		cpuinfo_get_cores_count(), cpuinfo_get_processors_count(), cpuinfo_get_clusters_count());
}

void VMManager::SetHardwareDependentDefaultSettings(SettingsInterface& si)
{
	VMManager::EnsureCPUInfoInitialized();

	const u32 core_count = cpuinfo_get_cores_count();
	if (core_count == 0)
	{
		Console.Error("Invalid CPU count returned");
		return;
	}

	Console.WriteLn(fmt::format("CPU cores count: {}", core_count));

	const int extra_threads = (core_count > 3) ? 3 : 2;
	Console.WriteLn(fmt::format("  Setting Extra Software Rendering Threads to {}.", extra_threads));
	si.SetIntValue("EmuCore/GS", "extrathreads", extra_threads);
}

bool VMManager::Internal::VU1ThreadDefaultForHost()
{
	VMManager::EnsureCPUInfoInitialized();
	return cpuinfo_get_cores_count() >= 3;
}

#elif defined(__APPLE__)

static u32 s_big_cores;
static u32 s_small_cores;

static void InitializeProcessorList()
{
	s_big_cores = 0;
	s_small_cores = 0;
	std::vector<DarwinMisc::CPUClass> classes = DarwinMisc::GetCPUClasses();
	for (size_t i = 0; i < classes.size(); i++)
	{
		const DarwinMisc::CPUClass& cls = classes[i];
		const bool is_big = i == 0 || i < classes.size() - 1; // Assume only one group is small
		DevCon.WriteLn("(VMManager) Found %u physical cores and %u logical cores in perf level %u (%s), assuming %s",
			cls.num_physical, cls.num_logical, i, cls.name.c_str(), is_big ? "big" : "small");
		(is_big ? s_big_cores : s_small_cores) += cls.num_physical;
	}
}

void VMManager::SetHardwareDependentDefaultSettings(SettingsInterface& si)
{
}

bool VMManager::Internal::VU1ThreadDefaultForHost()
{
	VMManager::EnsureCPUInfoInitialized();
	// Every core counts, as on Linux: an iPhone's two big and four small cores start the thread on.
	return s_big_cores + s_small_cores >= 3;
}

#else

static void InitializeProcessorList()
{
	DevCon.WriteLn("(VMManager) InitializeCPUInfo() not implemented.");
}

void VMManager::SetHardwareDependentDefaultSettings(SettingsInterface& si)
{
}

bool VMManager::Internal::VU1ThreadDefaultForHost()
{
	return true;
}

#endif

u64 VMManager::Internal::GetPerformanceCoreMask()
{
#if defined(__linux__)
	return GetPerformanceCoresMask(); // callable before the VM exists: the settings defaults and migration ask it
#else
	return 0; // no capacity source: the cores cannot be told apart, so Threaded is not offered
#endif
}

u32 VMManager::Internal::GetPerformanceCoreCount()
{
	return static_cast<u32>(std::popcount(GetPerformanceCoreMask()));
}

void VMManager::EnsureCPUInfoInitialized()
{
	std::call_once(s_processor_list_initialized, InitializeProcessorList);
}

std::string VMManager::Internal::GetThreadPlacementDebug()
{
	const auto describe = [](const char* name, const Threading::ThreadHandle& h) {
		const int cpu = h.GetCurrentCpu();
		const u64 mask = h.GetAffinity();
		return fmt::format("{}=c{}/m{:x}", name, cpu, mask);
	};

	std::string out = describe("EE", s_vm_thread_handle);
	out += ' ';
	out += describe("VU", vu1Thread.GetThreadHandle());
	out += ' ';
	out += describe("GS", MTGS::GetThreadHandle());
	out += ' ';
	out += IopThread::g_thread.IsRunning() ? describe("IOP", IopThread::g_thread.GetThreadHandle()) : std::string("IOP=off");

#if defined(__linux__) || defined(_WIN32)
	if (cpuinfo_initialize())
	{
		const u32 clusters = cpuinfo_get_clusters_count();
		out += " |";
		for (u32 i = 0; i < clusters; i++)
		{
			const cpuinfo_cluster* cl = cpuinfo_get_cluster(i);
			if (!cl)
				continue;
			// cpuinfo frequency is in Hz; show MHz (0 = cpuinfo couldn't read sysfs cpufreq).
			out += fmt::format(" {}x{}MHz", cl->processor_count, static_cast<u32>(cl->frequency / 1000000));
		}
	}
#endif

	return out;
}

void VMManager::ReloadPINE()
{
	// Hardcore mode closes the server and leaves the setting alone, so the server is back as soon as the mode ends.
	const bool enabled = EmuConfig.EnablePINE && !Achievements::IsHardcoreModeActive();
	const bool needs_reinit = (enabled != PINEServer::IsInitialized() ||
							   PINEServer::GetSlot() != EmuConfig.PINESlot);
	if (!needs_reinit)
		return;

	PINEServer::Deinitialize();

	if (enabled)
		PINEServer::Initialize(EmuConfig.PINESlot);
}

void VMManager::InitializeDiscordPresence()
{
	if (s_discord_presence_active)
		return;

	DiscordEventHandlers handlers = {};
	Discord_Initialize(s_discord_presence_app_id, &handlers, 0, nullptr);
	s_discord_presence_active = true;

	UpdateDiscordPresence(true);
}

void VMManager::ShutdownDiscordPresence()
{
	if (!s_discord_presence_active)
		return;

	Discord_ClearPresence();
	Discord_RunCallbacks();
	Discord_Shutdown();
	s_discord_presence_active = false;
}

void VMManager::UpdateDiscordPresence(bool update_session_time)
{
	if (!s_discord_presence_active)
		return;

	if (update_session_time)
		s_discord_presence_time_epoch = std::time(nullptr);

	std::string rp_title;
	const bool prefer_english = Host::GetBaseBoolSettingValue("UI", "PreferEnglishGameList", false);
	if (!s_title.empty())
		rp_title = GetTitle(prefer_english);

	// https://discord.com/developers/docs/rich-presence/how-to#updating-presence-update-presence-payload-fields
	DiscordRichPresence rp = {};
	rp.largeImageKey = s_discord_presence_large_image_key;
	rp.largeImageText = s_discord_presence_large_image_text;
	rp.startTimestamp = s_discord_presence_time_epoch;

	if (rp_title.empty())
		rp.details = TRANSLATE("VMManager", "No Game Running");
	else
		rp.details = rp_title.c_str();

	std::string state_string;

	auto lock = Achievements::GetLock();

	if (Achievements::HasActiveGame() && Achievements::HasAchievementsOrLeaderboards())
	{
		if (const std::string& icon_url = Achievements::GetGameIconURL(); !icon_url.empty())
		{
			rp.largeImageKey = icon_url.c_str();
			rp.largeImageText = s_title.c_str();
		}

		if (Achievements::HasRichPresence())
			rp.state = (state_string = StringUtil::Ellipsise(Achievements::GetRichPresenceString(), 128)).c_str();
	}

	Discord_UpdatePresence(&rp);
	Discord_RunCallbacks();
}

void VMManager::PollDiscordPresence()
{
	if (!s_discord_presence_active)
		return;

	Discord_RunCallbacks();
}

bool VMManager::WriteBytesToEESIORXFIFO(const std::span<const u8> data)
{
	if(ee_sio_rx_fifo.size() + data.size() > 1024)
	{
		Console.Warning("EE RX FIFO is full, not appending more bytes.");
		return false;
	}

	ee_sio_rx_fifo.insert(ee_sio_rx_fifo.end(), data.begin(), data.end());
	return true;
}
