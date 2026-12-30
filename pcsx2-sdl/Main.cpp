// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// pcsx2-sdl — SDL3 frontend for kmsdrm-only handhelds.
//
// Boots a game from a CLI ISO path, or wires PCSX2's existing FullscreenUI
// (ImGui) for in-game settings, game-picker, and configuration. With no ISO
// supplied (and the "UI"/"StartBigPictureMode" flag set, which is on by
// default for this frontend), comes up directly into the FullscreenUI
// game-picker.
//
// Display surface is normally acquired via Vulkan VK_KHR_display, so no
// Wayland/X11 compositor is needed — the Vulkan renderer enumerates monitors
// itself and this frontend only reports the requested resolution back through
// WindowInfo.
//
// When the frontend is instead launched inside a Wayland session (a compositor
// owns the display, so VK_KHR_display can't take it — desktop, phone, or a
// gamescope-style embedded compositor), we detect WAYLAND_DISPLAY at
// window-build time, spin up an SDL3 SDL_WINDOW_VULKAN window, and hand its
// wl_display / wl_surface to the Vulkan backend as a WindowInfo::Type::Wayland
// surface. This path is compiled only when WAYLAND_API is enabled.
//
// Audio + input come from SDL3 via the existing SDLAudioStream / SDLInputSource
// modules in the core (already linked, already non-Qt).

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <SDL3/SDL.h>

#ifdef __linux__
#include <drm/drm.h>
#include <drm/drm_mode.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>
#endif

#include "IconsFontAwesome.h"
#include "fmt/format.h"

#include "common/Assertions.h"
#include "common/Console.h"
#include "common/CrashHandler.h"
#include "common/Error.h"
#include "common/FileSystem.h"
#include "common/Path.h"
#include "common/ProgressCallback.h"
#include "common/StringUtil.h"
#include "common/Threading.h"

#include "Session.h"
#include "pcsx2/SIO/Pad/FirstPad.h"

#include "pcsx2/PrecompiledHeader.h"

#include "pcsx2/Achievements.h"
#include "pcsx2/Arcade/ArcadeInput.h"
#include "pcsx2/CDVD/CDVDcommon.h"
#include "pcsx2/Catalog/DriverPacks.h"
#include "pcsx2/GS.h"
#include "pcsx2/GS/Renderers/Common/GSHeadlessPresent.h"
#include "pcsx2/GameList.h"
#include "pcsx2/Host.h"
#include "pcsx2/IopThread/OwnerAsserts.h"
#include "pcsx2/INISettingsInterface.h"
#include "pcsx2/ImGui/FullscreenUI.h"
#include "pcsx2/ImGui/ImGuiFullscreen.h"
#include "pcsx2/ImGui/ImGuiManager.h"
#include "pcsx2/Input/InputManager.h"
#include "pcsx2/MTGS.h"
#include "pcsx2/PerformanceMetrics.h"
#include "pcsx2/SIO/Pad/Pad.h"
#include "pcsx2/SIO/Sio.h"
#include "pcsx2/VMManager.h"
#ifdef ENABLE_OPENGL
#include "pcsx2/GS/Renderers/OpenGL/GLContext.h"
#endif

#ifdef ENABLE_KOTLIN_UI
#include "KotlinBridge.h"
#include "GamePanelWindow.h"
#include "KotlinUI.h"
#include "platforms/android/app/src/main/cpp/game_panels.h"
#endif

#include "svnrev.h"

namespace Pcsx2SDL
{
	static bool InitializeConfig();
	static bool ParseCommandLineArgs(int argc, char* argv[], VMBootParameters& params);
	static void InstallSignalHandler();
	static std::optional<WindowInfo> BuildWindowInfo();
	static void CPUThreadMain(VMBootParameters initial_params, bool start_in_fsui, std::atomic<int>* ret);
	static void DrainCPUThreadQueue();
	static void ShutdownVM();
	static bool OpenBigPicture();
	static bool OpenResumePrompt(const VMBootParameters& params, std::string& resume_state);
	static void StopGameListRefreshThread();
} // namespace Pcsx2SDL

// Settings persistence (INI on disk).
static std::unique_ptr<INISettingsInterface> s_base_settings;
static std::unique_ptr<INISettingsInterface> s_secrets_settings;

// Shutdown signal from SIGTERM/SIGINT or VM exit.
static std::atomic<bool> s_shutdown_requested{false};

// Whether the game that is stopping leaves a resume state.
static SDLFrontend::StopRequest s_stop_request;

// How a stop waits for a game that writes its memory card. CPU thread.
static SDLFrontend::CardWait s_card_wait;

// An unattended exit cannot wait for the player to resume a paused write.
static std::atomic<bool> s_exit_while_paused{false};

// A confirmed menu close has already dismissed the controls for resuming a paused write.
struct PendingStop
{
	bool save_state;
	bool wait_for_resume;
};
static std::optional<PendingStop> s_pending_stop;

// Display mode requested via --fullscreen-mode (0 = let the renderer pick the
// display's preferred mode).
static u32 s_requested_width = 0;
static u32 s_requested_height = 0;

// --headless WxH: no display and no SDL video. The GS gets a Surfaceless window of this size and
// presents into an offscreen texture (GSHeadlessPresent.h); PINE's UIScreenshot reads it back.
static bool s_headless = false;
static u32 s_headless_width = 0;
static u32 s_headless_height = 0;

// -bigpicture: with no ISO, start in Big Picture even if UI/StartBigPictureMode was turned off.
static bool s_force_bigpicture = false;

// Wayland fallback window. Created lazily by BuildWindowInfo() the first time a
// render window is requested, but only when running under a Wayland compositor
// (WAYLAND_DISPLAY set) — on a bare kmsdrm handheld this stays null and the
// VK_KHR_display (VulkanDirect) path is used instead. Owned by this frontend;
// destroyed in main() after the CPU thread joins.
#if defined(WAYLAND_API)
static SDL_Window* s_wayland_window = nullptr;
static bool s_wayland_probed = false;
#endif

// Pending CPU-thread callbacks queued by Host::RunOnCPUThread (FullscreenUI
// uses this to schedule work back from the GS thread, e.g. "user picked an
// ISO from the game list, please VMManager::Initialize it on the CPU thread").
// Drained by Host::PumpMessagesOnCPUThread which the VM polls every vsync;
// also drained on a 16ms tick by the idle loop while no VM is running.
static std::mutex s_cpu_queue_lock;
static std::deque<std::function<void()>> s_cpu_queue;
static std::condition_variable s_cpu_queue_cv;
// Set once the CPU thread is up; used to detect "RunOnCPUThread(block=true)"
// being called from the CPU thread itself (which would self-deadlock).
static std::atomic<std::thread::id> s_cpu_thread_id{};
#ifdef ENABLE_KOTLIN_UI
// Set when the CPU thread takes no more work: RunOnCPUThread then runs it in the caller, so that no Java thread
// waits for ever. Guarded by s_cpu_queue_lock.
static bool s_cpu_queue_closed = false;
#endif

// Background game-list scanner. The CPU thread starts one at launch, and Big
// Picture's refresh buttons start more from the GS thread through
// Host::RefreshGameListAsync.
//
// GameList::Refresh holds the CDVD lock for the whole scan, and
// VMManager::Initialize waits only a few seconds for that lock before it
// fails, so no scan may be running when a game boots. Initialize calls
// Host::CancelGameListRefresh first: that sets s_gamelist_cancel, which the
// scan polls between files, and waits for the thread to end. It also blocks
// new scans until Host::OnVMDestroyed, because the VM holds the lock from then
// on.
//
// RefreshGameListAsync never waits for the scan thread. Big Picture calls it
// with the GameList lock held and the scan thread needs that lock to add
// entries, so a wait there would deadlock. A request made during a scan
// cancels it, and the scan thread runs the new one when it has ended.
static std::mutex s_gamelist_lock; // guards everything below except s_gamelist_cancel
static std::condition_variable s_gamelist_idle_cv;
static std::thread s_gamelist_thread;
static bool s_gamelist_scanning = false; // the scan thread has not finished
static bool s_gamelist_rescan = false; // a request arrived during the scan
static bool s_gamelist_rescan_invalidate = false;
static bool s_gamelist_blocked = false; // a game is booting or running, or we are exiting
static bool s_gamelist_rescan_after_vm = false; // a scan was cut short, refused while blocked, or left for a failed boot
static std::atomic<bool> s_gamelist_cancel{false};

//////////////////////////////////////////////////////////////////////////
// Settings + lifecycle
//////////////////////////////////////////////////////////////////////////

bool Pcsx2SDL::InitializeConfig()
{
	EmuFolders::SetAppRoot();
	if (!EmuFolders::SetResourcesDirectory() || !EmuFolders::SetDataDirectory(nullptr))
		return false;

	CrashHandler::SetWriteDirectory(EmuFolders::DataRoot);

	const char* hw_check_error = nullptr;
	if (!VMManager::PerformEarlyHardwareChecks(&hw_check_error))
	{
		Console.ErrorFmt("Early hardware check failed: {}", hw_check_error ? hw_check_error : "unknown");
		return false;
	}

	// Load Roboto for OSD / FullscreenUI (font is bundled in resources).
	{
		const std::string roboto_path =
			EmuFolders::GetOverridableResourcePath("fonts" FS_OSPATH_SEPARATOR_STR "Roboto-Regular.ttf");
		const auto roboto_data = FileSystem::MapBinaryFileForRead(roboto_path.c_str());
		if (roboto_data.empty())
		{
			Console.ErrorFmt("Failed to load font file '{}'.", roboto_path);
			return false;
		}

		std::vector<ImGuiManager::FontInfo> fonts;
		ImGuiManager::FontInfo fi{};
		fi.data = roboto_data;
		fi.exclude_ranges = {};
		fi.face_name = nullptr;
		fi.is_emoji_font = false;
		fonts.push_back(fi);
		ImGuiManager::SetFonts(std::move(fonts));
	}

	// Open / create the persistent INI at $XDG_CONFIG_HOME/PCSX2/PCSX2.ini.
	const std::string ini_path = Path::Combine(EmuFolders::Settings, "PCSX2.ini");
	const bool ini_exists = FileSystem::FileExists(ini_path.c_str());
	Console.WriteLnFmt("Loading config from {}.", ini_path);

	s_base_settings = std::make_unique<INISettingsInterface>(ini_path);
	Host::Internal::SetBaseSettingsLayer(s_base_settings.get());

	if (!ini_exists || !s_base_settings->Load() || !VMManager::Internal::CheckSettingsVersion())
	{
		Console.WriteLnFmt("Initialising fresh config at {}.", ini_path);
		VMManager::SetDefaultSettings(*s_base_settings, true, true, true, true, true);
		Pad::FirstPad::SettingsMade(*s_base_settings);
	}

	// A file from before a default changed is moved to the new default once; the Save below writes it. A file just
	// made by SetDefaultSettings() is already marked.
	VMManager::Internal::MigrateSettings(*s_base_settings);

	// Secrets layer (achievements credentials etc). Created on first run;
	// failure to create is non-fatal — just log and continue.
	const std::string secrets_path = Path::Combine(EmuFolders::Settings, "secrets.ini");
	s_secrets_settings = std::make_unique<INISettingsInterface>(secrets_path);
	Host::Internal::SetSecretsSettingsLayer(s_secrets_settings.get());
	s_secrets_settings->Load();

	{
		auto lock = Host::GetSettingsLock();
		SDLFrontend::ApplyFrontendSettings(*s_base_settings);
	}

	// Persist any first-run defaults so the user can hand-edit
	// the INI between sessions.
	Error save_error;
	if (!s_base_settings->Save(&save_error))
		Console.ErrorFmt("Failed to save config: {}", save_error.GetDescription());

	VMManager::Internal::LoadStartupSettings();
	return true;
}

bool Pcsx2SDL::ParseCommandLineArgs(int argc, char* argv[], VMBootParameters& params)
{
	for (int i = 1; i < argc; i++)
	{
#define ARG(s) (!std::strcmp(argv[i], s))
#define ARG_PARAM(s) (!std::strcmp(argv[i], s) && (i + 1) < argc)

		if (ARG_PARAM("--fullscreen-mode"))
		{
			const char* mode = argv[++i];
			const char* x_pos = std::strchr(mode, 'x');
			if (!x_pos)
			{
				std::fprintf(stderr, "Invalid --fullscreen-mode '%s', expected WxH (e.g. 1280x720).\n", mode);
				return false;
			}
			s_requested_width = StringUtil::FromChars<u32>(std::string_view(mode, x_pos - mode)).value_or(0);
			s_requested_height = StringUtil::FromChars<u32>(x_pos + 1).value_or(0);
			if (s_requested_width == 0 || s_requested_height == 0)
			{
				std::fprintf(stderr, "Invalid --fullscreen-mode '%s'.\n", mode);
				return false;
			}
			continue;
		}
		if (ARG_PARAM("--headless"))
		{
			const char* mode = argv[++i];
			const char* x_pos = std::strchr(mode, 'x');
			s_headless_width = x_pos ? StringUtil::FromChars<u32>(std::string_view(mode, x_pos - mode)).value_or(0) : 0;
			s_headless_height = x_pos ? StringUtil::FromChars<u32>(x_pos + 1).value_or(0) : 0;
			if (s_headless_width < 64 || s_headless_height < 64 || s_headless_width > 8192 || s_headless_height > 8192)
			{
				std::fprintf(stderr, "Invalid --headless '%s', expected WxH between 64x64 and 8192x8192 (e.g. 1280x720).\n", mode);
				return false;
			}
			s_headless = true;
			continue;
		}
		if (ARG("-bigpicture"))
		{
			s_force_bigpicture = true;
			continue;
		}
		if (ARG("--bios-only"))
		{
			params.source_type = CDVD_SourceType::NoDisc;
			continue;
		}
		if (ARG_PARAM("--state-from-file"))
		{
			params.save_state = argv[++i];
			continue;
		}
		if (ARG("--no-fast-boot"))
		{
			params.fast_boot = false;
			continue;
		}
		if (argv[i][0] == '-')
		{
			// Of the Qt frontend's flags only -bigpicture is taken (no -fullscreen, -nogui, -batch
			// or -fastboot): fullscreen is always on, and with no ISO it starts in Big Picture.
			std::fprintf(stderr, "Unknown argument: '%s'\nRun with --help for the accepted options.\n", argv[i]);
			return false;
		}

		// Positional: ISO path.
		if (!params.filename.empty())
		{
			std::fprintf(stderr, "Multiple ISO paths supplied; expected exactly one.\n");
			return false;
		}
		params.filename = argv[i];

#undef ARG
#undef ARG_PARAM
	}

	// Empty positional + no --bios-only is allowed: the frontend boots into
	// FullscreenUI's game-picker if "UI/StartBigPictureMode" is set
	// (the default for this frontend; see Host::SetDefaultUISettings).
	// The decision happens in main() after settings are loaded.

	if (!params.fullscreen.has_value())
		params.fullscreen = true;

	return true;
}

static void HandleSignal(int)
{
	// The CPU thread handles the request at the next input poll or idle wakeup.
	static_assert(std::atomic<bool>::is_always_lock_free);
	s_exit_while_paused.store(true, std::memory_order_release);
	s_shutdown_requested.store(true, std::memory_order_release);
}

void Pcsx2SDL::InstallSignalHandler()
{
	std::signal(SIGTERM, &HandleSignal);
	std::signal(SIGINT, &HandleSignal);
	std::signal(SIGHUP, &HandleSignal);
}

#ifdef __linux__
// The turn a connected connector's "panel orientation" property asks for, in WindowInfo::surface_rotation's
// units (clockwise quarter turns of the picture). 0 when the property is absent or "Normal". nullopt when the
// connector is not connected.
static std::optional<u8> ReadConnectorPanelRotation(int fd, u32 connector_id)
{
	// A non-zero mode count keeps the kernel from probing the connector again.
	drm_mode_modeinfo mode = {};
	drm_mode_get_connector conn = {};
	conn.connector_id = connector_id;
	conn.modes_ptr = reinterpret_cast<uintptr_t>(&mode);
	conn.count_modes = 1;
	constexpr u32 DRM_MODE_CONNECTED = 1;
	if (ioctl(fd, DRM_IOCTL_MODE_GETCONNECTOR, &conn) != 0 || conn.connection != DRM_MODE_CONNECTED)
		return std::nullopt;

	drm_mode_obj_get_properties props = {};
	props.obj_id = connector_id;
	props.obj_type = DRM_MODE_OBJECT_CONNECTOR;
	if (ioctl(fd, DRM_IOCTL_MODE_OBJ_GETPROPERTIES, &props) != 0)
		return 0;
	std::vector<u32> ids(props.count_props);
	std::vector<u64> values(props.count_props);
	props.props_ptr = reinterpret_cast<uintptr_t>(ids.data());
	props.prop_values_ptr = reinterpret_cast<uintptr_t>(values.data());
	if (ioctl(fd, DRM_IOCTL_MODE_OBJ_GETPROPERTIES, &props) != 0)
		return 0;

	for (size_t i = 0; i < std::min<size_t>(ids.size(), props.count_props); i++)
	{
		drm_mode_get_property prop = {};
		prop.prop_id = ids[i];
		if (ioctl(fd, DRM_IOCTL_MODE_GETPROPERTY, &prop) != 0 || std::strcmp(prop.name, "panel orientation") != 0)
			continue;

		std::vector<drm_mode_property_enum> enums(prop.count_enum_blobs);
		prop.enum_blob_ptr = reinterpret_cast<uintptr_t>(enums.data());
		prop.count_values = 0;
		if (ioctl(fd, DRM_IOCTL_MODE_GETPROPERTY, &prop) != 0)
			return 0;

		// The names are the interface (drm_connector.c). "Left Side Up": the panel's left edge is at the top of
		// the case, so the picture turns a quarter counter-clockwise on it.
		for (size_t e = 0; e < std::min<size_t>(enums.size(), prop.count_enum_blobs); e++)
		{
			if (enums[e].value != values[i])
				continue;
			const std::string_view name(enums[e].name);
			Console.WriteLnFmt("DRM: connector {} panel orientation is \"{}\".", connector_id, name);
			if (name == "Right Side Up")
				return 1;
			if (name == "Upside Down")
				return 2;
			if (name == "Left Side Up")
				return 3;
			return 0;
		}
		return 0;
	}
	return 0;
}

// How the display panel is mounted, read from the first connected DRM connector: the display Mesa's
// VK_KHR_display lists first, which is the one the renderer picks. The kernel takes the orientation from
// the device tree or its quirk table. A handheld with a portrait panel in a landscape case, such as the
// Retroid Pocket Flip 2, reports one; with nothing to turn the picture for us on bare KMS, the renderer
// pre-rotates it.
static u8 ReadDRMPanelRotation()
{
	for (int card = 0; card < 16; card++)
	{
		const std::string path = fmt::format("/dev/dri/card{}", card);
		const int fd = open(path.c_str(), O_RDWR | O_CLOEXEC);
		if (fd < 0)
			continue;

		std::optional<u8> rotation;
		drm_mode_card_res res = {};
		if (ioctl(fd, DRM_IOCTL_MODE_GETRESOURCES, &res) == 0 && res.count_connectors > 0)
		{
			std::vector<u32> connectors(res.count_connectors);
			res = {};
			res.connector_id_ptr = reinterpret_cast<uintptr_t>(connectors.data());
			res.count_connectors = static_cast<u32>(connectors.size());
			if (ioctl(fd, DRM_IOCTL_MODE_GETRESOURCES, &res) == 0)
			{
				for (size_t i = 0; i < std::min<size_t>(connectors.size(), res.count_connectors) && !rotation; i++)
					rotation = ReadConnectorPanelRotation(fd, connectors[i]);
			}
		}
		close(fd);

		if (rotation.has_value())
			return rotation.value();
	}
	return 0;
}
#endif

#if defined(WAYLAND_API)
// True when a Wayland compositor is present. On a bare kmsdrm handheld there is
// no WAYLAND_DISPLAY and VK_KHR_display (VulkanDirect) is the correct path, so
// we must not create an SDL window there (doing so would also fight the ICD for
// the DRM master).
static bool WaylandSessionPresent()
{
	const char* wl = std::getenv("WAYLAND_DISPLAY");
	return wl && *wl;
}

// Bring up an SDL3 Vulkan window on the Wayland compositor and populate `wi`
// with its wl_display / wl_surface. Returns false (and leaves s_wayland_window
// null) if anything fails, so the caller falls back to VulkanDirect.
static bool BuildWaylandWindowInfo(WindowInfo& wi)
{
	if (!s_wayland_probed)
	{
		s_wayland_probed = true;

		// Prefer the Wayland video driver explicitly; if SDL comes up on
		// something else (e.g. Xwayland via x11), the handles below won't match
		// Type::Wayland, so we bail and let VulkanDirect take over.
		SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "wayland");
		if (!SDL_InitSubSystem(SDL_INIT_VIDEO))
		{
			Console.WarningFmt("Wayland fallback: SDL_INIT_VIDEO failed ({}); using VK_KHR_display.",
				SDL_GetError());
			return false;
		}

		const char* driver = SDL_GetCurrentVideoDriver();
		if (!driver || std::strcmp(driver, "wayland") != 0)
		{
			Console.WarningFmt("Wayland fallback: SDL video driver is '{}', not wayland; using VK_KHR_display.",
				driver ? driver : "<none>");
			SDL_QuitSubSystem(SDL_INIT_VIDEO);
			return false;
		}

		// Fullscreen borderless — the compositor sizes us to the output. A
		// requested mode only seeds the initial (windowed) size; fullscreen
		// overrides it.
		const int win_w = s_requested_width != 0 ? static_cast<int>(s_requested_width) : 1280;
		const int win_h = s_requested_height != 0 ? static_cast<int>(s_requested_height) : 720;
		s_wayland_window = SDL_CreateWindow("ARMSX2", win_w, win_h,
			SDL_WINDOW_VULKAN | SDL_WINDOW_FULLSCREEN);
		if (!s_wayland_window)
		{
			Console.WarningFmt("Wayland fallback: SDL_CreateWindow failed ({}); using VK_KHR_display.",
				SDL_GetError());
			SDL_QuitSubSystem(SDL_INIT_VIDEO);
			return false;
		}
	}

	if (!s_wayland_window)
		return false;

	const SDL_PropertiesID props = SDL_GetWindowProperties(s_wayland_window);
	void* wl_display = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER, nullptr);
	void* wl_surface = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, nullptr);
	if (!wl_display || !wl_surface)
	{
		Console.Warning("Wayland fallback: SDL window exposed no wl_display/wl_surface; using VK_KHR_display.");
		return false;
	}

	int px_w = 0, px_h = 0;
	SDL_GetWindowSizeInPixels(s_wayland_window, &px_w, &px_h);
#ifdef ENABLE_KOTLIN_UI
	GamePanelWindow::Watch(s_wayland_window);
#endif

	wi.type = WindowInfo::Type::Wayland;
	wi.display_connection = wl_display;
	wi.window_handle = wl_surface;
	wi.surface_handle = nullptr;
	wi.surface_width = px_w > 0 ? static_cast<u32>(px_w) : s_requested_width;
	wi.surface_height = px_h > 0 ? static_cast<u32>(px_h) : s_requested_height;
	wi.surface_scale = SDL_GetWindowPixelDensity(s_wayland_window);
	if (wi.surface_scale <= 0.0f)
		wi.surface_scale = 1.0f;
	return true;
}
#endif

std::optional<WindowInfo> Pcsx2SDL::BuildWindowInfo()
{
	if (s_headless)
	{
		// Surfaceless: the GS draws every present into an offscreen texture of this size instead
		// of a swapchain image, so there is no SDL video, compositor or DRM master. The refresh
		// rate only paces the no-game idle present.
		WindowInfo wi;
		wi.type = WindowInfo::Type::Surfaceless;
		wi.surface_width = s_headless_width;
		wi.surface_height = s_headless_height;
		wi.surface_scale = 1.0f;
		wi.surface_refresh_rate = GSHeadless::kFrameRate;
		return wi;
	}

#if defined(WAYLAND_API)
	if (WaylandSessionPresent())
	{
		WindowInfo wl_wi;
		if (BuildWaylandWindowInfo(wl_wi))
			return wl_wi;
		// Fell through: no usable Wayland surface — try VK_KHR_display below.
	}
#endif

	WindowInfo wi;
	wi.type = WindowInfo::Type::VulkanDirect;
	wi.surface_width = s_requested_width;
	wi.surface_height = s_requested_height;
	wi.surface_scale = 1.0f;
	wi.display_connection = nullptr;
	wi.window_handle = nullptr;
	wi.surface_handle = nullptr;
#ifdef __linux__
	wi.surface_rotation = ReadDRMPanelRotation();
#endif
	return wi;
}

//////////////////////////////////////////////////////////////////////////
// Host:: callbacks
//////////////////////////////////////////////////////////////////////////

void Host::CommitBaseSettingChanges()
{
	if (!s_base_settings)
		return;
	auto lock = Host::GetSettingsLock();
	Error err;
	const bool saved = s_base_settings->Save(&err);
	const bool unread = s_base_settings->IsFileUnread(); // since the start, the only time that it is read
	lock.unlock();
	if (saved)
	{
		Host::RemoveKeyedOSDMessage("SettingsNotSaved");
		return;
	}
	Console.ErrorFmt("Failed to save settings: {}", err.GetDescription());
	std::string message =
		unread ? TRANSLATE_STR("SDLHost", "The settings file could not be read when ARMSX2 started, so the default settings are in "
										  "use.\nThe file stays as it is, and what you change now is lost when ARMSX2 is closed.") :
				 // The settings are all in memory.
				 fmt::format(TRANSLATE_FS("SDLHost", "The global settings could not be saved: {}\nThey stay as you set them until ARMSX2 "
													 "is closed, and are saved with the next change that can be saved."),
					 err.GetDescription());
	Host::AddIconOSDMessage("SettingsNotSaved", ICON_FA_TRIANGLE_EXCLAMATION, message, Host::OSD_WARNING_DURATION);

	// Big Picture draws toasts over its open windows, but no messages.
	if (MTGS::IsOpen())
	{
		MTGS::RunOnGSThread([message = std::move(message)]() mutable {
			if (FullscreenUI::HasActiveWindow())
				ImGuiFullscreen::ShowToast(ICON_FA_TRIANGLE_EXCLAMATION, std::move(message), Host::OSD_WARNING_DURATION);
		});
	}
}

void Host::LoadSettings(SettingsInterface& si, std::unique_lock<std::mutex>& lock)
{
	// No host-specific settings layer to merge in — everything lives in the
	// base INI.
}

void Host::CheckForSettingsChanges(const Pcsx2Config& old_config)
{
}

// The buttons of the first connected controller whose layout SDL knows, as Big Picture's Automatic Mapping finds them. Empty
// without one. CPU thread, which reads the controllers.
static InputManager::GenericInputBindingMapping MapFirstController()
{
	for (const auto& [device, name] : InputManager::EnumerateDevices())
	{
		if (!device.starts_with("SDL-"))
			continue; // the keyboard and the mouse are listed too, though this frontend has neither
		if (InputManager::GenericInputBindingMapping mapping = InputManager::GetGenericBindingMapping(device); !mapping.empty())
			return mapping;
	}
	return {};
}

bool Host::RequestResetSettings(bool folders, bool core, bool controllers, bool hotkeys, bool ui)
{
	const InputManager::GenericInputBindingMapping controller =
		controllers ? MapFirstController() : InputManager::GenericInputBindingMapping();
	{
		auto lock = Host::GetSettingsLock();
		SDLFrontend::ResetSettings(*s_base_settings, folders, core, controllers, hotkeys, ui, controller);
	}
	Host::CommitBaseSettingChanges();

	Host::RunOnCPUThread([folders]() {
		VMManager::ApplySettings();
		if (folders)
			VMManager::Internal::UpdateEmuFolders();
	});
	return true;
}

void Host::SetDefaultUISettings(SettingsInterface& si)
{
	// Handheld defaults — start straight into FullscreenUI when no game is
	// loaded, hide pointer (no mouse), confirm via cross/A button.
	si.SetBoolValue("UI", "StartBigPictureMode", true);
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

#ifdef ENABLE_KOTLIN_UI
	KotlinBridge::OnErrorReported(title, message);
#endif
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

std::optional<WindowInfo> Host::GetTopLevelWindowInfo()
{
	return Pcsx2SDL::BuildWindowInfo();
}

void Host::OnInputDeviceConnected(const std::string_view identifier, const std::string_view device_name)
{
	INFO_LOG("Input device connected: {} ({})", identifier, device_name);
#ifdef ENABLE_KOTLIN_UI
	KotlinUI::OnDeviceConnected(identifier, device_name);
#endif

	Pad::FirstPad::TryMap(*s_base_settings, identifier);
}

void Host::OnInputDeviceDisconnected(const InputBindingKey key, const std::string_view identifier)
{
	INFO_LOG("Input device disconnected: {}", identifier);
#ifdef ENABLE_KOTLIN_UI
	KotlinUI::OnDeviceDisconnected(identifier);
#endif
}

#ifndef ENABLE_KOTLIN_UI
void Host::SetMouseMode(bool relative_mode, bool hide_cursor)
{
}
#endif

void Host::SetMouseLock(bool state)
{
}

std::optional<WindowInfo> Host::AcquireRenderWindow(bool recreate_window)
{
	return Pcsx2SDL::BuildWindowInfo();
}

void Host::ReleaseRenderWindow()
{
}

void Host::BeginPresentFrame()
{
}

void Host::RequestResizeHostDisplay(s32 width, s32 height)
{
	// VK_KHR_display provides a fixed mode for the lifetime of the surface;
	// resize requests from the core are advisory only.
}

void Host::OnVMStarting()
{
#ifdef ENABLE_KOTLIN_UI
	KotlinBridge::OnVMStarting();
#endif
}

void Host::OnVMStarted()
{
#ifdef ENABLE_KOTLIN_UI
	KotlinBridge::OnVMStarted();
#endif
}

void Host::OnVMDestroyed()
{
	// The CDVD lock is free again. Redo a scan that the game start cut short, or do the one that OpenResumePrompt() left,
	// so Big Picture does not come back to a partial or empty list.
	bool rescan;
	{
		std::lock_guard<std::mutex> lock(s_gamelist_lock);
		s_gamelist_blocked = false;
		rescan = std::exchange(s_gamelist_rescan_after_vm, false);
	}

	if (rescan && !s_shutdown_requested.load(std::memory_order_acquire))
		Host::RefreshGameListAsync(false);

#ifdef ENABLE_KOTLIN_UI
	KotlinBridge::OnVMDestroyed();
#endif
}

void Host::OnVMPaused()
{
#ifdef ENABLE_KOTLIN_UI
	KotlinUI::OnVMPaused();
#endif
}

void Host::OnVMResumed()
{
#ifdef ENABLE_KOTLIN_UI
	KotlinUI::OnVMResumed();
#endif
}

void Host::OnGameChanged(const std::string& title, const std::string& elf_override, const std::string& disc_path,
	const std::string& disc_serial, u32 disc_crc, u32 current_crc)
{
	if (!title.empty())
		INFO_LOG("Game changed: {} (serial {}, CRC {:08X})", title, disc_serial, current_crc);

#ifdef ENABLE_KOTLIN_UI
	KotlinUI::OnGameChanged(title, elf_override, disc_path, disc_serial, disc_crc, current_crc);
#endif
}

void Host::OnPerformanceMetricsUpdated()
{
}

void Host::OnSaveStateLoading(const std::string_view filename)
{
#ifdef ENABLE_KOTLIN_UI
	GamePanelHost::OnStateLoading();
#endif
}

void Host::OnSaveStateLoaded(const std::string_view filename, bool was_successful)
{
#ifdef ENABLE_KOTLIN_UI
	GamePanelHost::OnStateLoaded();
	if (was_successful)
		KotlinUI::OnStateLoaded();
#endif
}

void Host::OnSaveStateSaving(const std::string_view filename)
{
#ifdef ENABLE_KOTLIN_UI
	GamePanelHost::OnStateSaving();
#endif
}

void Host::OnSaveStateSaved(const std::string_view filename)
{
}

void Pcsx2SDL::DrainCPUThreadQueue()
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

// Whether a stop by a signal or a hotkey, asked for now or before, waits for the game to finish its save. CPU thread.
static bool StopWaitsForMemoryCard()
{
	using State = SDLFrontend::CardWait::State;
	const State before = s_card_wait.GetState();
	const VMState vm_state = VMManager::GetState();
	const bool wait_for_resume = (!s_pending_stop || s_pending_stop->wait_for_resume) &&
		!s_exit_while_paused.load(std::memory_order_acquire);
	const State state = s_card_wait.Update(MemcardBusy::IsWriting(), vm_state == VMState::Running, wait_for_resume,
		SDLFrontend::CardWait::Clock::now());
	if (state == State::Saving && vm_state == VMState::Paused)
		VMManager::SetPaused(false);
	if (state != before && state != State::None)
		MTGS::RunOnGSThread([state]() { SDLFrontend::ShowCardWait(state); });
	return state != State::None;
}

void Host::PumpMessagesOnCPUThread()
{
	const bool stop = s_pending_stop.has_value() || s_shutdown_requested.load(std::memory_order_acquire);
	if (stop && VMManager::HasValidVM() && !StopWaitsForMemoryCard())
	{
		if (s_pending_stop)
			s_stop_request.Ask(s_pending_stop->save_state);
		VMManager::SetState(VMState::Stopping);
	}

	Pcsx2SDL::DrainCPUThreadQueue();
#ifdef ENABLE_KOTLIN_UI
	GamePanelHost::Update();
	KotlinUI::Input::PollWindow();
	KotlinUI::PollInput();
#endif
}

void Host::RunOnCPUThread(std::function<void()> function, bool block)
{
	BLOCKING_HOST_CALL_ASSERT(block);
	if (block)
	{
		// Inline if already on the CPU thread to avoid self-deadlock.
		if (s_cpu_thread_id.load(std::memory_order_acquire) == std::this_thread::get_id())
		{
			function();
			return;
		}

		std::mutex done_lock;
		std::condition_variable done_cv;
		bool done = false;
		auto wrapped = [&function, &done_lock, &done_cv, &done]() {
			function();
			std::lock_guard<std::mutex> lk(done_lock);
			done = true;
			done_cv.notify_all();
		};
		{
			std::unique_lock<std::mutex> lock(s_cpu_queue_lock);
#ifdef ENABLE_KOTLIN_UI
			if (s_cpu_queue_closed)
			{
				lock.unlock();
				function();
				return;
			}
#endif
			s_cpu_queue.emplace_back(std::move(wrapped));
		}
		s_cpu_queue_cv.notify_all();
		std::unique_lock<std::mutex> lk(done_lock);
		done_cv.wait(lk, [&done]() { return done; });
		return;
	}

	{
		std::unique_lock<std::mutex> lock(s_cpu_queue_lock);
#ifdef ENABLE_KOTLIN_UI
		if (s_cpu_queue_closed)
		{
			lock.unlock();
			function();
			return;
		}
#endif
		s_cpu_queue.emplace_back(std::move(function));
	}
	s_cpu_queue_cv.notify_all();
}

namespace
{
	// GameList::Refresh and FileSystem::FindFiles poll IsCancelled(). Nothing reads the progress.
	class GameListScanProgress final : public BaseProgressCallback
	{
	public:
		bool IsCancelled() const override { return s_gamelist_cancel.load(std::memory_order_acquire); }

		void SetTitle(const char* title) override {}

		void DisplayError(const char* message) override { Console.Error("%s", message); }
		void DisplayWarning(const char* message) override { Console.Warning("%s", message); }
		void DisplayInformation(const char* message) override { Console.WriteLn("%s", message); }
		void DisplayDebugMessage(const char* message) override { DevCon.WriteLn("%s", message); }

		void ModalError(const char* message) override { Console.Error("%s", message); }
		bool ModalConfirmation(const char* message) override
		{
			Console.WriteLn("%s", message);
			return false;
		}
		void ModalInformation(const char* message) override { Console.WriteLn("%s", message); }
	};
} // namespace

static void GameListScanThreadMain(bool invalidate_cache)
{
	Threading::SetNameOfCurrentThread("GameList Refresh");

	GameListScanProgress progress;
	for (;;)
	{
		GameList::Refresh(invalidate_cache, false, &progress);

		std::lock_guard<std::mutex> lock(s_gamelist_lock);
		if (!s_gamelist_rescan)
		{
			if (!s_gamelist_cancel.load(std::memory_order_acquire))
				FullscreenUI::OnGameListRefreshed();
			s_gamelist_scanning = false;
			s_gamelist_idle_cv.notify_all();
			return;
		}

		invalidate_cache = s_gamelist_rescan_invalidate;
		s_gamelist_rescan = false;
		s_gamelist_rescan_invalidate = false;
		s_gamelist_cancel.store(false, std::memory_order_release);
	}
}

// Cancels the running scan, drops any queued one, and waits for the thread to end. That takes as long as the scan
// needs to finish the file it is on. Scans stay blocked afterwards: the caller is a game boot (the VM then holds the
// CDVD lock until Host::OnVMDestroyed) or the frontend exiting.
void Pcsx2SDL::StopGameListRefreshThread()
{
	std::unique_lock<std::mutex> lock(s_gamelist_lock);

	s_gamelist_blocked = true;
	s_gamelist_rescan = false;
	s_gamelist_rescan_invalidate = false;
	if (s_gamelist_scanning)
	{
		// The list is left partial: Host::OnVMDestroyed redoes the scan, which is incremental through the cache.
		s_gamelist_rescan_after_vm = true;
		s_gamelist_cancel.store(true, std::memory_order_release);
	}

	s_gamelist_idle_cv.wait(lock, []() { return !s_gamelist_scanning; });
	if (s_gamelist_thread.joinable())
		s_gamelist_thread.join();
}

#ifdef ENABLE_KOTLIN_UI
bool KotlinBridge::UsesExternalLauncher()
{
	return true;
}

void KotlinBridge::RequestGameShutdown(bool save_state)
{
	if (VMManager::HasValidVM())
		s_pending_stop = PendingStop{save_state, false};
}

void Host::RunOnGSThread(std::function<void()> function)
{
	RunOnCPUThread([fn = std::move(function)]() {
		if (MTGS::IsOpen())
			MTGS::RunOnGSThread(std::move(fn));
	});
}
#endif

void Host::RefreshGameListAsync(bool invalidate_cache)
{
	std::lock_guard<std::mutex> lock(s_gamelist_lock);

	if (s_gamelist_blocked)
	{
		// The scan would fail on the CDVD lock. Do it when the VM is gone.
		s_gamelist_rescan_after_vm = true;
		return;
	}

	if (s_gamelist_scanning)
	{
		s_gamelist_rescan = true;
		s_gamelist_rescan_invalidate |= invalidate_cache;
		s_gamelist_cancel.store(true, std::memory_order_release);
		return;
	}

	// The previous scan thread has finished, or is about to return without taking the lock again.
	if (s_gamelist_thread.joinable())
		s_gamelist_thread.join();

	s_gamelist_cancel.store(false, std::memory_order_release);
	s_gamelist_scanning = true;
	s_gamelist_thread = std::thread(GameListScanThreadMain, invalidate_cache);
}

void Host::CancelGameListRefresh()
{
	Pcsx2SDL::StopGameListRefreshThread();
}

bool Host::IsFullscreen()
{
	return true;
}

void Host::SetFullscreen(bool enabled)
{
	// No-op: VK_KHR_display is always fullscreen; there's no compositor to
	// host a windowed mode.
}

void Host::RequestExitApplication(bool allow_confirm)
{
	// PumpMessagesOnCPUThread() stops the game.
	if (!allow_confirm)
		s_exit_while_paused.store(true, std::memory_order_release);
	s_shutdown_requested.store(true, std::memory_order_release);
}

void Host::RequestExitBigPicture()
{
	// FullscreenUI exit — shut down the application.
	Host::RequestExitApplication(false);
}

void Host::RequestVMShutdown(bool allow_confirm, bool allow_save_state, bool default_save_state)
{
	if (!VMManager::HasValidVM())
		return;

	const bool save_state = allow_save_state && default_save_state;
	// Only the hotkey allows a question. The other callers have asked it themselves (Big Picture) or want none.
	if (allow_confirm && StopWaitsForMemoryCard())
	{
		s_pending_stop = PendingStop{save_state, true};
		return;
	}

	s_stop_request.Ask(save_state);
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
	return false;
}

bool Host::InNoGUIMode()
{
	return false;
}

bool Host::ShouldPreferHostFileSelector()
{
	return false;
}

void Host::OpenHostFileSelectorAsync(std::string_view title, bool select_directory, FileSelectorCallback callback,
	FileSelectorFilters filters, std::string_view initial_directory)
{
	// No native file picker on a kmsdrm-only handheld. FullscreenUI's own
	// game list / file browser handles this path.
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

#ifndef ENABLE_KOTLIN_UI
std::optional<u32> InputManager::ConvertHostKeyboardStringToCode(const std::string_view str)
{
	return std::nullopt;
}

std::optional<std::string> InputManager::ConvertHostKeyboardCodeToString(u32 code)
{
	return std::nullopt;
}
#endif

const char* InputManager::ConvertHostKeyboardCodeToIcon(u32 code)
{
	return nullptr;
}

BEGIN_HOTKEY_LIST(g_host_hotkeys)
#ifdef ENABLE_KOTLIN_UI
DEFINE_HOTKEY("SaveStateAndExit", "System", "Save State & Exit", [](s32 pressed) {
	if (!pressed && VMManager::HasValidVM())
	{
		if (KotlinUI::IsAvailable() && (!KotlinUI::HasRun() || KotlinUI::IsStarted()))
			KotlinUI::SaveStateAndExit();
		else
			Host::RequestVMShutdown(true, true, true);
	}
})
#endif
END_HOTKEY_LIST()

//////////////////////////////////////////////////////////////////////////
// CPU thread + main
//////////////////////////////////////////////////////////////////////////

void Pcsx2SDL::ShutdownVM()
{
	// When the program ends with the game, the display closes with it too. Big Picture would go back to its main menu,
	// where nothing reads the pad any more.
	const bool program_ends = s_shutdown_requested.load(std::memory_order_acquire);
	if (program_ends)
		MTGS::SetRunIdle(false);

	s_pending_stop.reset();
	s_card_wait = {};
	MTGS::RunOnGSThread([]() { SDLFrontend::ShowCardWait(SDLFrontend::CardWait::State::None); });
	const bool has_game = VMManager::GetDiscCRC() != 0 || ArcadeInput::IsActive(); // an arcade game has no CRC
	VMManager::Shutdown(s_stop_request.Take(EmuConfig.SaveStateOnShutdown, has_game));

	if (program_ends)
		MTGS::WaitForClose();

	// The resume state is written on a thread of its own. Input is read on this thread, so waiting here keeps the player
	// from picking the game again before Big Picture can find the state.
	VMManager::WaitForSaveStateFlush();
}

// Opens the display with Big Picture on it, with no game running.
bool Pcsx2SDL::OpenBigPicture()
{
	ImGuiManager::InitializeFullscreenUI();
	if (!MTGS::WaitForOpen())
		return false;

	MTGS::SetRunIdle(true);
	return true;
}

// Kotlin answers the pending command-line boot. Big Picture queues its own boot.
// Returns false when there is nothing to ask or no way to, and the caller boots the disc.
bool Pcsx2SDL::OpenResumePrompt(const VMBootParameters& params, std::string& resume_state)
{
	std::string serial;
	u32 crc = 0;
	// Without a display nobody could see the question or answer it.
	if (s_headless || !SDLFrontend::AsksToResume(params) ||
		!GameList::GetSerialAndCRCForFilename(params.filename.c_str(), &serial, &crc) ||
		!VMManager::HasSaveStateInSlot(serial.c_str(), crc, -1))
	{
		return false;
	}

#ifdef ENABLE_KOTLIN_UI
	if (KotlinUI::IsAvailable() && !KotlinUI::HasRun() && MTGS::WaitForOpen())
	{
		resume_state = VMManager::GetSaveStateFileName(serial.c_str(), crc, -1);
		KotlinUI::Start(true, resume_state);
		return true;
	}
#endif
	if (!OpenBigPicture())
		return false;
	bool opened = false;
	MTGS::RunOnGSThread(
		[&]() { opened = FullscreenUI::OpenResumePrompt(params.filename, serial, crc, params.fast_boot); });
	MTGS::WaitGS(false);

	// A scan now would hold up the game. Big Picture stays open without one when the game does not boot, so
	// Host::OnVMDestroyed() starts it then. It starts none when the program ends with the game.
	if (opened)
	{
		std::lock_guard<std::mutex> lock(s_gamelist_lock);
		s_gamelist_rescan_after_vm = true;
	}
	return opened;
}

void Pcsx2SDL::CPUThreadMain(VMBootParameters initial_params, bool start_in_fsui, std::atomic<int>* ret)
{
	ret->store(EXIT_FAILURE);
	s_cpu_thread_id.store(std::this_thread::get_id(), std::memory_order_release);

	if (!VMManager::Internal::CPUThreadInitialize(/*enable_fast_forward_graphics=*/!s_headless))
	{
		Console.Error("CPU thread init failed.");
		VMManager::Internal::CPUThreadShutdown();
		return;
	}

	VMManager::ApplySettings();

#ifdef ENABLE_KOTLIN_UI
	const bool use_kotlin_ui = KotlinUI::IsAvailable();
	if (use_kotlin_ui)
	{
		KotlinUI::InstallHooks(false);
		KotlinUI::Input::InstallWindow();
	}
#else
	constexpr bool use_kotlin_ui = false;
#endif

	// SDL doesn't enumerate already-connected gamepads at init time — the
	// initial SDL_EVENT_GAMEPAD_ADDED events sit in SDL's queue until
	// something calls SDL_PollEvent. Drain them now and rebind, so any
	// SDL2-style A/B/X/Y face-button bindings get migrated to SDL3 positional
	// names (FaceSouth/East/West/North) before use. Qt sidesteps this via its
	// background-poll QTimer; the SDL frontend must drain explicitly here.
	InputManager::ReloadDevices();
	VMManager::ReloadInputBindings(true);

	// Bring up the GS thread + display surface before booting anything when
	// starting straight into FullscreenUI. With a VM-on-startup path the
	// VMManager::Initialize call below will open MTGS itself; with the
	// bootless FSUI path it must be opened manually so the game-picker is
	// visible before the user selects a game.
	if (start_in_fsui)
	{
		if (!(use_kotlin_ui ? MTGS::WaitForOpen() : OpenBigPicture()))
		{
			Console.Error("Failed to open MTGS for FullscreenUI startup.");
			VMManager::Internal::CPUThreadShutdown();
			return;
		}
#ifdef ENABLE_KOTLIN_UI
		if (use_kotlin_ui)
			KotlinUI::Start(true);
#endif

		// Scan once at startup, as the Qt frontend does: without it the game picker opens on an empty list until
		// the user asks for a refresh. Incremental (the cache is kept), on the background thread.
		Host::RefreshGameListAsync(false);
	}

	// The "initial" boot is the ISO/state passed on the CLI. When launching
	// straight into FullscreenUI instead, this stays empty and the user picks
	// a game from the game-list page (which queues a VMManager::Initialize
	// call back via Host::RunOnCPUThread). The answer to the resume prompt boots the same way.
	std::optional<VMBootParameters> pending_boot;
	std::string resume_state;
	if (!start_in_fsui && !OpenResumePrompt(initial_params, resume_state))
		pending_boot = std::move(initial_params);

	bool clean_shutdown = true;

	// Main CPU thread state-machine loop. Exits on shutdown_requested, once the game has stopped.
	while (!s_shutdown_requested.load(std::memory_order_acquire) || VMManager::HasValidVM())
	{
		// Stop the game if that was asked for, and drain RunOnCPUThread
		// callbacks. Execute does this too, but it is not running in the
		// no-VM idle state or while the game is paused.
		Host::PumpMessagesOnCPUThread();

		const VMState state = VMManager::GetState();
		switch (state)
		{
			case VMState::Initializing:
				// Transient — just spin until VMManager moves on.
				continue;

			case VMState::Running:
				VMManager::Execute();
				continue;

			case VMState::Stopping:
				// A command-line game ends the session unless the player opened the Kotlin library.
				if (!start_in_fsui
#ifdef ENABLE_KOTLIN_UI
					&& !KotlinUI::IsStarted()
#endif
				)
					s_shutdown_requested.store(true, std::memory_order_release);
				Pcsx2SDL::ShutdownVM();
#ifdef ENABLE_KOTLIN_UI
				// A game from the command line opened the GS and closed it again. The library needs it.
				if (KotlinUI::IsStarted() && !s_shutdown_requested.load(std::memory_order_acquire) && !MTGS::IsOpen() &&
					!MTGS::WaitForOpen())
				{
					Console.Error("Failed to open MTGS for the library.");
					s_shutdown_requested.store(true, std::memory_order_release);
				}
				KotlinBridge::OnVMEnded();
#endif
				continue;

			case VMState::Paused:
			case VMState::Shutdown:
			{
#ifdef ENABLE_KOTLIN_UI
				bool loading_resume = false;
				if (!resume_state.empty())
				{
					if (!KotlinUI::IsStarted())
					{
						// The native image failed to start. Let Big Picture ask instead.
						resume_state.clear();
						if (!OpenResumePrompt(initial_params, resume_state))
							pending_boot = std::move(initial_params);
					}
					else if (const auto load = KotlinUI::TakeResumeAnswer())
					{
						loading_resume = *load;
						if (*load)
							initial_params.save_state = resume_state;
						resume_state.clear();
						pending_boot = std::move(initial_params);
					}
				}
#endif
				// If a CLI-supplied boot is pending, kick it now.
				if (pending_boot.has_value())
				{
					VMBootParameters bp = std::move(pending_boot.value());
					pending_boot.reset();
					Error boot_error;
					const VMBootResult br = VMManager::Initialize(bp, &boot_error);
					if (br != VMBootResult::StartupSuccess)
					{
#ifdef ENABLE_KOTLIN_UI
						// Only an interactive resume can return to the prompt. Explicit state files
						// still report boot failure to their caller.
						if (loading_resume && KotlinUI::IsStarted() && !s_shutdown_requested.load(std::memory_order_acquire) &&
							VMManager::GetState() == VMState::Shutdown && (MTGS::IsOpen() || MTGS::WaitForOpen()))
						{
							Console.ErrorFmt("Could not resume: {}", boot_error.GetDescription());
							initial_params = std::move(bp);
							resume_state = std::exchange(initial_params.save_state, {});
							KotlinUI::ResumeFailed();
							continue;
						}
#endif
						Console.ErrorFmt("VMManager::Initialize failed (result {}).",
							static_cast<int>(br));
						clean_shutdown = false;
						s_shutdown_requested.store(true, std::memory_order_release);
						break;
					}
					VMManager::SetState(VMState::Running);
#ifdef ENABLE_KOTLIN_UI
					KotlinBridge::OnCommandLineBoot();
					if (KotlinUI::IsStarted())
						KotlinUI::AdoptGame();
#endif
					continue;
				}

				// Paused or in Big Picture: pump input so the gamepad can drive the menus.
				// Qt does this from a background QTimer; here it has to run
				// inline. Do it *outside* s_cpu_queue_lock — FSUI menu
				// callbacks can call Host::RunOnCPUThread, which takes the
				// same lock.
				VMManager::IdlePollUpdate();
#ifdef ENABLE_KOTLIN_UI
				KotlinUI::Input::PollWindow();
				KotlinUI::PollInput();
#endif

				// Then wait for either a queued RunOnCPUThread (which might
				// Initialize a new VM) or a state change. Bounded timeout so
				// the shutdown flag is rechecked promptly.
				std::unique_lock<std::mutex> lock(s_cpu_queue_lock);
				s_cpu_queue_cv.wait_for(lock, std::chrono::milliseconds(16),
					[]() { return !s_cpu_queue.empty(); });
				continue;
			}

			default:
				continue;
		}
	}

	// Tear down in reverse order of setup. MTGS is still open here when Big
	// Picture was up with no game running.
	// An exit request can leave the loop before its Stopping case runs.
	if (VMManager::HasValidVM() || VMManager::GetState() == VMState::Stopping)
		Pcsx2SDL::ShutdownVM();
	if (MTGS::IsOpen())
	{
		MTGS::SetRunIdle(false);
		MTGS::WaitForClose();
	}

	Pcsx2SDL::StopGameListRefreshThread();

#ifdef ENABLE_KOTLIN_UI
	KotlinBridge::OnVMEnded();
	{
		std::lock_guard<std::mutex> lock(s_cpu_queue_lock);
		s_cpu_queue_closed = true;
	}
	Pcsx2SDL::DrainCPUThreadQueue();
	GamePanelWindow::Shutdown();
	KotlinUI::Stop();
#endif

	VMManager::Internal::CPUThreadShutdown();
	s_cpu_thread_id.store(std::thread::id{}, std::memory_order_release);
	ret->store(clean_shutdown ? EXIT_SUCCESS : EXIT_FAILURE);
}

int main(int argc, char* argv[])
{
	// Short-circuit --help/--version before any heavyweight init so they
	// work even on a system where the resources dir hasn't been laid down.
	for (int i = 1; i < argc; i++)
	{
		if (!std::strcmp(argv[i], "--help") || !std::strcmp(argv[i], "-h"))
		{
			std::fprintf(stderr, "PCSX2 SDL frontend %s\n", GIT_REV);
			std::fprintf(stderr, "Usage: %s [options] <iso-path>\n\n", argv[0]);
			std::fprintf(stderr, "  --fullscreen-mode WxH    Request a specific display mode\n");
			std::fprintf(stderr, "                           (default: monitor's preferred mode)\n");
			std::fprintf(stderr, "  --headless WxH           No display: render to an offscreen WxH image (for PINE UIScreenshot)\n");
			std::fprintf(stderr, "  -bigpicture              Start in Big Picture when no disc is given\n");
			std::fprintf(stderr, "  --bios-only              Boot the BIOS without loading a disc\n");
			std::fprintf(stderr, "  --state-from-file PATH   Resume from a save state file, with the disc of its game\n");
			std::fprintf(stderr, "  --no-fast-boot           Skip fast boot (run full BIOS animation)\n");
			std::fprintf(stderr, "  -h, --help               Show this help and exit\n");
			std::fprintf(stderr, "  --version                Show version and exit\n");
			return EXIT_SUCCESS;
		}
		if (!std::strcmp(argv[i], "--version"))
		{
			std::fprintf(stderr, "PCSX2 SDL frontend %s\n", GIT_REV);
			return EXIT_SUCCESS;
		}
	}

	// Before the settings are loaded, which also writes them: a mistyped option changes nothing.
	VMBootParameters params;
	if (!Pcsx2SDL::ParseCommandLineArgs(argc, argv, params))
		return EXIT_FAILURE;

	CrashHandler::Install();
	Log::SetConsoleOutputLevel(LOGLEVEL_INFO);

	if (!Pcsx2SDL::InitializeConfig())
	{
		Console.Error("Failed to initialize config.");
		return EXIT_FAILURE;
	}

	// Selected GPU driver pack (Linux): must be in the environment before anything loads libvulkan.
	DriverPacks::ApplyEnvironment();

	const SDLFrontend::StartMode start = SDLFrontend::ChooseStart(
		params, s_force_bigpicture || Host::GetBaseBoolSettingValue("UI", "StartBigPictureMode", true));
	if (start == SDLFrontend::StartMode::StateWithoutDisc)
	{
		std::fprintf(stderr, "--state-from-file needs the disc of its game too: add the ISO path, "
							 "or --bios-only for a state of the BIOS.\n");
		return EXIT_FAILURE;
	}
	if (start == SDLFrontend::StartMode::Nothing)
	{
		std::fprintf(stderr, "No ISO path supplied. Use --bios-only to boot the BIOS, "
							 "or set UI/StartBigPictureMode=true in PCSX2.ini for the game-picker.\n");
		return EXIT_FAILURE;
	}
	const bool start_in_fsui = (start == SDLFrontend::StartMode::BigPicture);

	if (s_headless)
	{
		GSHeadless::SetEnabled(true);
#ifdef ENABLE_OPENGL
		// An EGL context with no window, for the OpenGL renderer. Only hosts that ask for it.
		GLContext::AllowHeadless = true;
#endif
	}

	Pcsx2SDL::InstallSignalHandler();
	SysMemory::ReserveMemory();

	std::atomic<int> thread_ret{EXIT_FAILURE};
	std::thread cpu_thread([&]() {
		Pcsx2SDL::CPUThreadMain(std::move(params), start_in_fsui, &thread_ret);
	});

#ifdef ENABLE_KOTLIN_UI
	if (start_in_fsui)
		KotlinUI::PrefetchLibrary();
#endif

	// VK_KHR_display has no host event loop; SDL3 input pumping happens
	// inside InputManager on the CPU thread; signals are async. The main
	// thread just waits for shutdown.
	cpu_thread.join();

#if defined(WAYLAND_API)
	// Tear down the Wayland fallback window, if one was created. Done after the
	// CPU/GS threads are gone so nothing is still presenting to the surface.
	if (s_wayland_window)
	{
		SDL_DestroyWindow(s_wayland_window);
		s_wayland_window = nullptr;
		SDL_QuitSubSystem(SDL_INIT_VIDEO);
	}
#endif

#ifdef ENABLE_KOTLIN_UI
	if (KotlinUI::HasRun())
	{
		// Java's threads are still there, so nothing they might use can be destroyed. The settings are saved
		// here, which their destructors would have done.
		for (INISettingsInterface* const settings : {s_base_settings.get(), s_secrets_settings.get()})
		{
			if (settings && settings->IsDirty())
				settings->Save();
		}
		std::fflush(nullptr);
		std::_Exit(thread_ret.load());
	}
#endif

	return thread_ret.load();
}
