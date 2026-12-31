// IOSRuntime.h — shared declarations for the split iOS runtime translation units.

#pragma once

#include <UIKit/UIKit.h>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>

#include "pcsx2/INISettingsInterface.h"

#include "GamepadCapture.h"
#include "GamepadLayouts.h"
#include "GamepadTrigger.h"

// Forward declarations to keep this header light.
struct SDL_Window;

// CPUThreadTask is defined here so HostImpls.mm can std::make_shared it and access
// its members.
struct CPUThreadTask
{
    unsigned long long id = 0;
    std::function<void()> function;
    std::mutex mutex;
    std::condition_variable cv;
    bool complete = false;
    bool started = false;
    bool cancelled = false;
};

@class ARMSX2GameView;

// ---------------------------------------------------------------------------
// Host::g_sdl_window
// ---------------------------------------------------------------------------
namespace Host {
    extern SDL_Window* g_sdl_window;
}

// ---------------------------------------------------------------------------
// Settings interface pointers
// ---------------------------------------------------------------------------
extern INISettingsInterface* s_settings_interface;
extern INISettingsInterface* s_secrets_settings_interface;

// ---------------------------------------------------------------------------
// Game render view (CAMetalLayer-backed ARMSX2GameView)
// ---------------------------------------------------------------------------
extern ARMSX2GameView* g_gameRenderView;

// ---------------------------------------------------------------------------
// VM thread / boot coordination
// ---------------------------------------------------------------------------
extern std::atomic<bool> s_vmThreadActive;          // true while VM is executing
extern std::atomic<bool> s_requestVMBoot;           // signal VM thread to boot
extern std::atomic<bool> s_requestVMStop;           // signal VM to stop from UI
extern std::atomic<bool> s_vmPauseWanted;           // what the UI last asked for, also before the VM can pause
extern std::mutex s_vmMutex;
extern std::condition_variable s_vmCV;
extern bool s_vmThreadCreated;                       // guarded by s_vmMutex
extern std::mutex s_discReadMutex;                   // held while a library image is read

// ---------------------------------------------------------------------------
// CPU task queue
// ---------------------------------------------------------------------------
extern std::thread::id s_cpuThreadId;
extern std::atomic<unsigned long long> s_cpuTaskNextId;
extern std::mutex s_cpuTaskMutex;
extern std::deque<std::shared_ptr<CPUThreadTask>> s_cpuTasks;

// Drains the CPU task queue.
void ARMSX2DrainCPUThreadTasks();
// Marks every queued task done without running it.
void ARMSX2DiscardCPUThreadTasks();
void ARMSX2SetHapticFeedbackEnabled(bool enabled);

extern "C" void ARMSX2_PostRetroAchievementsStateChanged(void);
// Posts a RetroAchievements toast to the SwiftUI layer. `duration` is the on-screen
// time in seconds (<= 0 falls back to the SwiftUI default). Safe to call from any thread.
extern "C" void ARMSX2_PostRetroAchievementsNotification(const char* title, const char* message,
    const char* badgePath, float duration);
extern "C" void ARMSX2_PostRetroAchievementsIndicatorsChanged(void);
// Main thread. Holds a background task while unlocks still go out, so closing the app right after one keeps it.
extern "C" void ARMSX2_FlushRetroAchievementsInBackground(void);
extern "C" void ARMSX2_PostRuntimeMenuStateChanged(void);
// Recomputes the active presentation cap from the layered global/per-game
// settings. Call on the CPU thread after a game-settings layer changes.
extern "C" void ARMSX2_ApplyEffectivePresentFPSCap(void);
// Snapshots the upscaling hacks the running game ended up with, after the masks and
// the GameDB have had their say. CPU thread only, since it reads EmuConfig.
extern "C" void ARMSX2_CaptureGraphicsHackState(void);
extern "C" void ARMSX2_SetSDLFullscreen(bool enabled);
void ARMSX2_SetOverlayLanguage(NSBundle* texts);
extern "C" bool ARMSX2_IsSDLFullscreen();
extern "C" void ARMSX2_iOSCopyDeviceStats(int* outBatteryPercent, int* outThermalState,
                                          double* outRamGB, bool* outLowPower);
extern "C" void ARMSX2_PrepareGameRenderViewForCurrentRenderer(const char* reason);
extern "C" void ARMSX2_iOSTestGamepadRumble(void);
extern "C" bool ARMSX2_IsIdleVMPrewarmResolved(void);

// ---------------------------------------------------------------------------
// View-controller refs, unretained because UIKit and SwiftUI own the controllers
// ---------------------------------------------------------------------------
extern UIViewController* __unsafe_unretained s_menuVC;
extern UIViewController* __unsafe_unretained s_rootVC;
extern UIViewController* __unsafe_unretained s_sdlRootVC;

// ---------------------------------------------------------------------------
// Gamepad / haptics subsystem
// ARMSX2_MAX_IOS_GAMEPADS is a header constant so every TU sees the same array bound.
// ---------------------------------------------------------------------------
inline constexpr unsigned int ARMSX2_MAX_IOS_GAMEPADS = 4;
struct SDL_Gamepad;
extern SDL_Gamepad* s_gamepads[ARMSX2_MAX_IOS_GAMEPADS];

extern bool g_touchPadState[64];
extern GamepadCapture s_gamepadCapture;
extern GamepadLayouts s_gamepadLayouts;

// Gamepad helpers.
void ARMSX2RefreshIOSGamepads();
unsigned int ARMSX2PadSlotForGamepadIndex(unsigned int gamepad_index);
void ARMSX2ApplyPendingGamepadRumble(unsigned int gamepad_index);
void ARMSX2PollGamepadCapture(struct SDL_Gamepad* gamepad);
struct PadBase;
struct PadMacroInput;
void ARMSX2ApplyIOSGamepadInput(unsigned int gamepad_index, struct SDL_Gamepad* gamepad,
                                PadBase* pad, bool preserve_touch);
// Around the gamepads: the first lets go of what the last poll held, the second presses the new input and records the pad.
PadMacroInput ARMSX2PollPadMacros(PadBase* pad);
void ARMSX2PressPadMacros(PadBase* pad, const PadMacroInput& input);
void ARMSX2StopPadMacros();
// After the gamepads, which let go of every button nothing else holds.
void ARMSX2ApplyKeyboard(PadBase* pad);
bool ARMSX2KeyOrMacroHolds(u32 ps2_button);
void ARMSX2InstallNativeGamepadDpadObserversOnMain();
void ARMSX2ConfigureControllerMacroInput(u32 input_mask, u32 modifier_mask);
void ARMSX2ConsumeControllerMacroInput(u32 input_mask);

// ---------------------------------------------------------------------------
// Launch / settings helpers
// ---------------------------------------------------------------------------
inline constexpr bool ARMSX2IOSRetroAchievementsHardcoreAvailable = true;
class SettingsInterface;
void ARMSX2EnsureIOSSpeedhackDefaults(SettingsInterface* si);
bool ARMSX2RepairIOSARM64JITSettings(SettingsInterface* si, const char* reason);
// Clears the blend deinterlace that older builds stamped into per-game files. Runs once.
void ARMSX2MigratePerGameDeinterlaceBlend(SettingsInterface* si);
// Null is no longer offered, so a game saved with it would boot to a black screen for good.
void ARMSX2ReplacePerGameNullRenderer();
#ifndef ARMSX2_APP_STORE
void ARMSX2MigrateJITScriptProtocolForIOS(SettingsInterface* si, const char* reason);
#endif
void ARMSX2IOSSanitizeFolderSettings(SettingsInterface* si, const std::string& dataRoot,
                                     const char* reason);
void ARMSX2IOSApplyRetroAchievementsOverlayDefaults(SettingsInterface* si, const char* reason);
void ARMSX2ApplyIOSOsdPresetFromConfig(const char* reason);
void ARMSX2UpdateVU1Web();
float ARMSX2SanitizedNominalScalar(float scalar);
void ARMSX2SanitizeFrameLimiterConfig(const char* reason);
void ARMSX2IOSLogMemoryCardConfig(const char* reason);
struct ARMSX2BootSettings
{
    bool fast_boot;
    std::string bios;
};
ARMSX2BootSettings ARMSX2ResolveBootSettingsForISO(const std::string& isoPath);
// Successful game boot only, on the CPU thread before its first Execute().
void ARMSX2IOSCompleteGameBoot(const std::string& game, bool loadLastSaveState);
// The state that boot loads in place of the last one; empty for none.
void ARMSX2SetBootSaveState(std::string path);
void ARMSX2ConfigureImGuiFonts(const char* reason);
void ARMSX2SessionDiagnosticsStart();
void ARMSX2SessionDiagnosticsGame(const std::string& title, const std::string& elf_override, const std::string& disc_path, const std::string& serial, unsigned int disc_crc, unsigned int current_crc);
void ARMSX2SessionDiagnosticsStop();
#ifndef ARMSX2_APP_STORE
void ARMSX2ApplyJITScriptProtocol(const char* reason);
#endif
void ARMSX2ApplyIOSMultitapConfig(const char* reason);
void ARMSX2DisableRetroAchievementsHardcoreForIOS(SettingsInterface* si, const char* reason);
