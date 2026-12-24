// ARMSX2Bridge+Input.mm — pad, sticks, macros, rumble and button mapping
// SPDX-License-Identifier: GPL-3.0+

#import "ARMSX2BridgeInternal.h"
#import <GameController/GameController.h>
#import <MetalKit/MetalKit.h>

// Xcode names the generated Swift bridge header after the Swift module.
#import "ARMSX2iOS-Swift.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <iterator>
#include <mutex>
#include <vector>

#include "SIO/Pad/Pad.h"
#include "SIO/Pad/PadDualshock2.h"
#include "VMManager.h"

#include "IOSRuntime.h"
#include "PadMacroPlayer.h"

static const u32 s_padButtonMap[] = {
    PadDualshock2::Inputs::PAD_UP,       // Up
    PadDualshock2::Inputs::PAD_DOWN,     // Down
    PadDualshock2::Inputs::PAD_LEFT,     // Left
    PadDualshock2::Inputs::PAD_RIGHT,    // Right
    PadDualshock2::Inputs::PAD_CROSS,    // Cross
    PadDualshock2::Inputs::PAD_CIRCLE,   // Circle
    PadDualshock2::Inputs::PAD_SQUARE,   // Square
    PadDualshock2::Inputs::PAD_TRIANGLE, // Triangle
    PadDualshock2::Inputs::PAD_L1,       // L1
    PadDualshock2::Inputs::PAD_R1,       // R1
    PadDualshock2::Inputs::PAD_L2,       // L2
    PadDualshock2::Inputs::PAD_R2,       // R2
    PadDualshock2::Inputs::PAD_START,    // Start
    PadDualshock2::Inputs::PAD_SELECT,   // Select
    PadDualshock2::Inputs::PAD_L3,       // L3
    PadDualshock2::Inputs::PAD_R3,       // R3
    PadDualshock2::Inputs::PAD_PRESSURE, // Pressure
};

static std::mutex s_padMacroLock;
static PadMacroPlayer s_padMacros;
static PadMacroRecorder s_padRecorder;
static std::atomic<bool> s_padMacrosPlaying{false};
static std::atomic<bool> s_padRecording{false};
// CPU thread
static u32 s_padMacroButtons = 0;
static u32 s_padMacroSticks = PadMacroInput::CENTRED;
static u32 s_playerSticks = PadMacroInput::CENTRED;

static u32 ARMSX2PadSticks(PadBase* pad)
{
    const auto [lx, ly] = pad->GetRawLeftAnalog();
    const auto [rx, ry] = pad->GetRawRightAnalog();
    return lx | (ly << 8) | (rx << 16) | (static_cast<u32>(ry) << 24);
}

static void ARMSX2SetPadSticks(PadBase* pad, u32 sticks)
{
    pad->SetRawAnalogs({static_cast<u8>(sticks), static_cast<u8>(sticks >> 8)},
        {static_cast<u8>(sticks >> 16), static_cast<u8>(sticks >> 24)});
}

static double ARMSX2PadPollMS()
{
    return 1000.0 / std::clamp(VMManager::GetFrameRate(), 1.0f, 240.0f);
}

void ARMSX2StopPadMacros()
{
    std::lock_guard lock(s_padMacroLock);
    s_padMacros.StopAll();
}

PadMacroInput ARMSX2PollPadMacros(PadBase* pad)
{
    PadMacroInput input;
    if (s_padMacrosPlaying.load(std::memory_order_relaxed)) {
        std::lock_guard lock(s_padMacroLock);
        if (ARMSX2RetroAchievementsHardcoreActive())
            s_padMacros.StopAll();
        else if (VMManager::GetState() == VMState::Running)
            input = s_padMacros.Poll(ARMSX2PadPollMS());
        s_padMacrosPlaying.store(s_padMacros.IsPlaying(), std::memory_order_relaxed);
    }
    for (u32 i = 0; i < 16; i++) {
        if (s_padMacroButtons & ~input.buttons & (1u << i))
            pad->Set(s_padButtonMap[i], g_touchPadState[s_padButtonMap[i]] ? 1.0f : 0.0f);
    }
    s_padMacroButtons = input.buttons;
    if (s_padMacroSticks != PadMacroInput::CENTRED)
        ARMSX2SetPadSticks(pad, PadMacroInput::GiveBack(ARMSX2PadSticks(pad), s_padMacroSticks, s_playerSticks));
    s_padMacroSticks = PadMacroInput::CENTRED;
    return input;
}

void ARMSX2PressPadMacros(PadBase* pad, const PadMacroInput& input)
{
    for (u32 i = 0; i < 16; i++) {
        if (input.buttons & (1u << i))
            pad->Set(s_padButtonMap[i], 1.0f);
    }
    if (input.sticks != PadMacroInput::CENTRED) {
        s_playerSticks = ARMSX2PadSticks(pad);
        PadMacroInput sticks{0, s_playerSticks};
        sticks.Add(input);
        s_padMacroSticks = sticks.sticks;
        ARMSX2SetPadSticks(pad, sticks.sticks);
    }
    if (s_padRecording.load(std::memory_order_relaxed) && VMManager::GetState() == VMState::Running) {
        PadMacroInput played{0, ARMSX2PadSticks(pad)};
        for (u32 i = 0; i < 16; i++) {
            if (pad->GetRawInput(s_padButtonMap[i]))
                played.buttons |= 1u << i;
        }
        std::lock_guard lock(s_padMacroLock);
        if (!s_padRecorder.Add(played, ARMSX2PadPollMS()))
            s_padRecording.store(false, std::memory_order_relaxed);
    }
}

// The desktop's default keys, see GetKeyboardGenericBindingMapping. A scancode is the key's USB HID usage.
static constexpr struct { SDL_Scancode key; u32 input; } s_keyboardMap[] = {
    {SDL_SCANCODE_UP, PadDualshock2::Inputs::PAD_UP},
    {SDL_SCANCODE_DOWN, PadDualshock2::Inputs::PAD_DOWN},
    {SDL_SCANCODE_LEFT, PadDualshock2::Inputs::PAD_LEFT},
    {SDL_SCANCODE_RIGHT, PadDualshock2::Inputs::PAD_RIGHT},
    {SDL_SCANCODE_W, PadDualshock2::Inputs::PAD_L_UP},
    {SDL_SCANCODE_S, PadDualshock2::Inputs::PAD_L_DOWN},
    {SDL_SCANCODE_A, PadDualshock2::Inputs::PAD_L_LEFT},
    {SDL_SCANCODE_D, PadDualshock2::Inputs::PAD_L_RIGHT},
    {SDL_SCANCODE_T, PadDualshock2::Inputs::PAD_R_UP},
    {SDL_SCANCODE_G, PadDualshock2::Inputs::PAD_R_DOWN},
    {SDL_SCANCODE_F, PadDualshock2::Inputs::PAD_R_LEFT},
    {SDL_SCANCODE_H, PadDualshock2::Inputs::PAD_R_RIGHT},
    {SDL_SCANCODE_I, PadDualshock2::Inputs::PAD_TRIANGLE},
    {SDL_SCANCODE_J, PadDualshock2::Inputs::PAD_SQUARE},
    {SDL_SCANCODE_K, PadDualshock2::Inputs::PAD_CROSS},
    {SDL_SCANCODE_L, PadDualshock2::Inputs::PAD_CIRCLE},
    {SDL_SCANCODE_Q, PadDualshock2::Inputs::PAD_L1},
    {SDL_SCANCODE_1, PadDualshock2::Inputs::PAD_L2},
    {SDL_SCANCODE_2, PadDualshock2::Inputs::PAD_L3},
    {SDL_SCANCODE_E, PadDualshock2::Inputs::PAD_R1},
    {SDL_SCANCODE_3, PadDualshock2::Inputs::PAD_R2},
    {SDL_SCANCODE_4, PadDualshock2::Inputs::PAD_R3},
    {SDL_SCANCODE_RETURN, PadDualshock2::Inputs::PAD_START},
    {SDL_SCANCODE_BACKSPACE, PadDualshock2::Inputs::PAD_SELECT},
};
static std::atomic<u32> s_keyboardHeld{0};
static std::atomic<u32> s_keyboardTapped{0}; // so a key let go before the next poll still counts

bool ARMSX2KeyOrMacroHolds(u32 ps2_button)
{
    const u32 held = s_keyboardHeld.load(std::memory_order_relaxed);
    for (u32 i = 0; i < std::size(s_keyboardMap); i++) {
        if (s_keyboardMap[i].input == ps2_button && (held & (1u << i)))
            return true;
    }
    for (u32 i = 0; i < 16; i++) {
        if (s_padButtonMap[i] == ps2_button && (s_padMacroButtons & (1u << i)))
            return true;
    }
    return false;
}

void ARMSX2ApplyKeyboard(PadBase* pad)
{
    static u32 pressed = 0;
    const u32 held = s_keyboardHeld.load(std::memory_order_relaxed) | s_keyboardTapped.exchange(0, std::memory_order_relaxed);
    for (u32 i = 0; i < std::size(s_keyboardMap); i++) {
        const u32 input = s_keyboardMap[i].input;
        if (held & (1u << i))
            pad->Set(input, 1.0f);
        else if ((pressed & (1u << i)) && !g_touchPadState[input])
            pad->Set(input, 0.0f);
    }
    pressed = held;
}

@implementation ARMSX2Bridge (Input)

+ (BOOL)setKeyboardKey:(NSInteger)key down:(BOOL)down {
    for (u32 i = 0; i < std::size(s_keyboardMap); i++) {
        if (s_keyboardMap[i].key != key) continue;
        if (down) {
            s_keyboardHeld.fetch_or(1u << i, std::memory_order_relaxed);
            s_keyboardTapped.fetch_or(1u << i, std::memory_order_relaxed);
        } else
            s_keyboardHeld.fetch_and(~(1u << i), std::memory_order_relaxed);
        return YES;
    }
    return NO;
}

+ (void)releaseKeyboardKeys {
    s_keyboardHeld.store(0, std::memory_order_relaxed);
    s_keyboardTapped.store(0, std::memory_order_relaxed);
}

+ (BOOL)startPadMacro:(NSString *)name phases:(const ARMSX2PadMacroPhase *)phases count:(NSUInteger)count repeats:(NSUInteger)repeats {
    if (!VMManager::HasValidVM() || ARMSX2RetroAchievementsHardcoreActive()) return NO;
    std::vector<PadMacroPlayer::Phase> steps;
    for (NSUInteger i = 0; i < count; i++)
        steps.push_back({{phases[i].buttons, phases[i].sticks}, phases[i].minMS, phases[i].maxMS});
    std::lock_guard lock(s_padMacroLock);
    s_padMacros.Start(name.UTF8String, std::move(steps), static_cast<u32>(repeats));
    s_padMacrosPlaying.store(true, std::memory_order_relaxed);
    return YES;
}

+ (void)stopPadMacro:(NSString *)name {
    std::lock_guard lock(s_padMacroLock);
    s_padMacros.Stop(name.UTF8String);
}

+ (double)padMacroTime:(NSString *)name {
    std::lock_guard lock(s_padMacroLock);
    return s_padMacros.Elapsed(name.UTF8String);
}

+ (void)startPadRecordingWithLimit:(double)milliseconds steps:(NSUInteger)steps {
    std::lock_guard lock(s_padMacroLock);
    s_padRecorder.Start(milliseconds, steps);
    s_padRecording.store(true, std::memory_order_relaxed);
}

+ (double)padRecordingTime {
    std::lock_guard lock(s_padMacroLock);
    return s_padRecording.load(std::memory_order_relaxed) ? s_padRecorder.Elapsed() : -1;
}

+ (NSData *)stopPadRecording {
    std::lock_guard lock(s_padMacroLock);
    s_padRecording.store(false, std::memory_order_relaxed);
    NSMutableData* phases = [NSMutableData data];
    for (const PadMacroPlayer::Phase& phase : s_padRecorder.Phases()) {
        const ARMSX2PadMacroPhase copy{phase.input.buttons, phase.input.sticks, phase.min_ms, phase.max_ms};
        [phases appendBytes:&copy length:sizeof(copy)];
    }
    return phases;
}

+ (void)setPadButton:(ARMSX2PadButton)button pressed:(BOOL)pressed {
    if ((int)button >= (int)std::size(s_padButtonMap)) return;
    const u32 idx = s_padButtonMap[(int)button];
    // Update touch state so PumpMessagesOnCPUThread doesn't override. A button can come up after the game has ended.
    if (idx < 64) g_touchPadState[idx] = pressed;

    auto* pad = static_cast<PadDualshock2*>(Pad::GetPad(0, 0));
    if (!pad) return;
    if (idx != PadDualshock2::Inputs::PAD_PRESSURE || (pad->GetRawInput(idx) != 0) != pressed)
        pad->Set(idx, pressed ? 1.0f : 0.0f);
}

+ (void)setLeftStickX:(float)x Y:(float)y {
    auto* pad = static_cast<PadDualshock2*>(Pad::GetPad(0, 0));
    if (!pad) return;
    // Convert axis (-1..+1) to individual direction values (0..1)
    const float right = x > 0 ? x : 0.0f;
    const float left = x < 0 ? -x : 0.0f;
    const float down = y > 0 ? y : 0.0f;
    const float up = y < 0 ? -y : 0.0f;
    pad->Set(PadDualshock2::Inputs::PAD_L_RIGHT, right);
    pad->Set(PadDualshock2::Inputs::PAD_L_LEFT, left);
    pad->Set(PadDualshock2::Inputs::PAD_L_DOWN, down);
    pad->Set(PadDualshock2::Inputs::PAD_L_UP, up);
    g_touchPadState[PadDualshock2::Inputs::PAD_L_RIGHT] = right > 0.01f;
    g_touchPadState[PadDualshock2::Inputs::PAD_L_LEFT] = left > 0.01f;
    g_touchPadState[PadDualshock2::Inputs::PAD_L_DOWN] = down > 0.01f;
    g_touchPadState[PadDualshock2::Inputs::PAD_L_UP] = up > 0.01f;
}

+ (void)setRightStickX:(float)x Y:(float)y {
    auto* pad = static_cast<PadDualshock2*>(Pad::GetPad(0, 0));
    if (!pad) return;
    const float right = x > 0 ? x : 0.0f;
    const float left = x < 0 ? -x : 0.0f;
    const float down = y > 0 ? y : 0.0f;
    const float up = y < 0 ? -y : 0.0f;
    pad->Set(PadDualshock2::Inputs::PAD_R_RIGHT, right);
    pad->Set(PadDualshock2::Inputs::PAD_R_LEFT, left);
    pad->Set(PadDualshock2::Inputs::PAD_R_DOWN, down);
    pad->Set(PadDualshock2::Inputs::PAD_R_UP, up);
    g_touchPadState[PadDualshock2::Inputs::PAD_R_RIGHT] = right > 0.01f;
    g_touchPadState[PadDualshock2::Inputs::PAD_R_LEFT] = left > 0.01f;
    g_touchPadState[PadDualshock2::Inputs::PAD_R_DOWN] = down > 0.01f;
    g_touchPadState[PadDualshock2::Inputs::PAD_R_UP] = up > 0.01f;
}

+ (void)configureControllerMacroInputMask:(uint32_t)inputMask
                             modifierMask:(uint32_t)modifierMask {
    ARMSX2ConfigureControllerMacroInput(inputMask, modifierMask);
}

+ (void)consumeControllerMacroInputMask:(uint32_t)inputMask {
    ARMSX2ConsumeControllerMacroInput(inputMask);
}

+ (void)triggerDeviceHapticLarge:(NSUInteger)large small:(NSUInteger)small {
    if (VMManager::IsEmulationOnlyMode())
        return;

    // GameEventHaptics is @MainActor-isolated; dispatch to the main queue.
    dispatch_async(dispatch_get_main_queue(), ^{
        [SwiftUIHost triggerDeviceHapticWithLarge:large small:small];
    });
}

+ (void)testControllerRumble {
    ARMSX2_iOSTestGamepadRumble();
}

+ (void)setRuntimeHapticFeedback:(BOOL)enabled {
    ARMSX2SetHapticFeedbackEnabled(enabled);
}

// Gamepad button mapping
+ (NSArray<NSString *> *)connectedGamepads {
    NSMutableArray<NSString*>* names = [NSMutableArray array];
    NSString* used = GCController.current.vendorName ?: GCController.current.productCategory;
    int count = 0;
    SDL_JoystickID* ids = SDL_GetGamepads(&count);
    for (int i = 0; ids && i < count; i++) {
        NSString* name = @(SDL_GetGamepadNameForID(ids[i]) ?: "");
        if (![names containsObject:name]) [names insertObject:name atIndex:[name isEqualToString:used] ? 0 : names.count];
    }
    SDL_free(ids);
    return names;
}

static NSString* s_captureController; // main thread

+ (void)startButtonCaptureForController:(NSString *)controller {
    s_captureController = [controller copy];
    s_gamepadCapture.Start();
}

+ (void)stopButtonCapture {
    s_gamepadCapture.Stop();
}

// Poll SDL gamepads from main thread (for settings screen when VM is not running)
+ (void)pollGamepadForCapture {
    if (!s_gamepadCapture.IsActive()) return;
    // SDL_PumpEvents required for GCController input to be processed
    SDL_PumpEvents();
    SDL_UpdateGamepads();
    // Open until they disconnect: the last close turns the player light off.
    static std::vector<SDL_Gamepad*> s_opened;
    std::erase_if(s_opened, [](SDL_Gamepad* gamepad) {
        const bool gone = !SDL_GamepadConnected(gamepad);
        if (gone) SDL_CloseGamepad(gamepad);
        return gone;
    });
    int count = 0;
    SDL_JoystickID* ids = SDL_GetGamepads(&count);
    for (int i = 0; ids && i < count; i++) {
        if (![s_captureController isEqualToString:@(SDL_GetGamepadNameForID(ids[i]) ?: "")]) continue;
        const auto opened = std::find_if(s_opened.begin(), s_opened.end(),
            [&](SDL_Gamepad* gamepad) { return SDL_GetGamepadID(gamepad) == ids[i]; });
        SDL_Gamepad* gamepad = opened != s_opened.end() ? *opened : SDL_OpenGamepad(ids[i]);
        if (!gamepad) continue;
        if (opened == s_opened.end()) {
            s_opened.push_back(gamepad);
            SDL_UpdateGamepads();
        }
        s_gamepadCapture.Listen(ids[i]);
        ARMSX2PollGamepadCapture(gamepad);
    }
    SDL_free(ids);
}

+ (int)capturedButton {
    return s_gamepadCapture.Take();
}

static void ARMSX2SaveGamepadLayout(const std::string& key, const GamepadLayout& layout) {
    s_gamepadLayouts.Set(key, layout);
    if (ARMSX2HasBaseSettings()) {
        Host::SetBaseStringSettingValue("ARMSX2iOS/GamepadLayouts", key.c_str(), GamepadLayouts::Text(layout).c_str());
        Host::CommitBaseSettingChanges();
    }
}

+ (void)setButtonMapping:(int)ps2Index toSDLButton:(int)sdlButton forController:(NSString *)controller {
    if (ps2Index < 0 || ps2Index >= ARMSX2_GAMEPAD_MAPPING_COUNT) return;
    const std::string key = GamepadLayouts::Key(controller.UTF8String);
    GamepadLayout layout = s_gamepadLayouts.Get(key);
    layout[ps2Index] = sdlButton;
    ARMSX2SaveGamepadLayout(key, layout);
}

+ (int)getButtonMapping:(int)ps2Index forController:(NSString *)controller {
    if (ps2Index < 0 || ps2Index >= ARMSX2_GAMEPAD_MAPPING_COUNT) return -1;
    return s_gamepadLayouts.Get(GamepadLayouts::Key(controller.UTF8String))[ps2Index];
}

+ (void)resetButtonMappingForController:(NSString *)controller {
    ARMSX2SaveGamepadLayout(GamepadLayouts::Key(controller.UTF8String), s_gamepadLayouts.Defaults());
}

+ (void)resetButtonMappings {
    s_gamepadLayouts.Reset();
    if (ARMSX2HasBaseSettings()) {
        ARMSX2EditBaseSettings([](SettingsInterface& si) {
            si.RemoveSection("ARMSX2iOS/GamepadMapping");
            si.RemoveSection("ARMSX2iOS/GamepadLayouts");
        });
        Host::CommitBaseSettingChanges();
    }
}

@end
