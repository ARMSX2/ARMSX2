// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// What the SDL frontend decides about a start, a stop and its settings.

#include <gtest/gtest.h>

#include "pcsx2-sdl/Session.h"

#include "CDVD/CDVDcommon.h"
#include "Config.h"
#include "SIO/Pad/Pad.h"
#include "SIO/Sio.h"
#include "VMManager.h"

#include "common/MemorySettingsInterface.h"
#include "common/ScopedGuard.h"

#include <chrono>
#include <string>

using namespace std::chrono_literals;
using SDLFrontend::StartMode;
using State = SDLFrontend::CardWait::State;

TEST(SDLSession, ADiscOrTheBiosOnTheCommandLineBoots)
{
	VMBootParameters disc;
	disc.filename = "game.chd";
	EXPECT_EQ(SDLFrontend::ChooseStart(disc, true), StartMode::Boot);
	EXPECT_EQ(SDLFrontend::ChooseStart(disc, false), StartMode::Boot);

	VMBootParameters bios;
	bios.source_type = CDVD_SourceType::NoDisc;
	EXPECT_EQ(SDLFrontend::ChooseStart(bios, true), StartMode::Boot);
}

TEST(SDLSession, NothingToBootOpensBigPictureUnlessItIsOff)
{
	EXPECT_EQ(SDLFrontend::ChooseStart(VMBootParameters(), true), StartMode::BigPicture);
	EXPECT_EQ(SDLFrontend::ChooseStart(VMBootParameters(), false), StartMode::Nothing);
}

// Big Picture's "Exit And Save State", with EmuCore/SaveStateOnShutdown off as it is by default.
TEST(SDLSession, AStopThatAsksForAStateSavesOne)
{
	SDLFrontend::StopRequest stop;
	stop.Ask(true);
	EXPECT_TRUE(stop.Take(false, true));
}

// "Exit Without Saving", or a game that turns the console off.
TEST(SDLSession, AStopThatAsksForNoStateSavesNoneEvenWithTheSettingOn)
{
	SDLFrontend::StopRequest stop;
	stop.Ask(false);
	EXPECT_FALSE(stop.Take(true, true));
}

// SIGTERM, which is how a firmware closes the emulator, and the Quit Application hotkey.
TEST(SDLSession, QuittingTheProgramFollowsTheSetting)
{
	SDLFrontend::StopRequest stop;
	EXPECT_TRUE(stop.Take(true, true));
	EXPECT_FALSE(stop.Take(false, true));
}

TEST(SDLSession, TheFirstAnswerCountsAndLastsForOneStop)
{
	SDLFrontend::StopRequest stop;
	stop.Ask(true);
	stop.Ask(false);
	EXPECT_TRUE(stop.Take(false, true));
	EXPECT_FALSE(stop.Take(false, true));

	stop.Ask(false);
	EXPECT_FALSE(stop.Take(true, true));
	EXPECT_TRUE(stop.Take(true, true));
}

// Nothing offers the state of a start of the BIOS.
TEST(SDLSession, WithoutAGameNoStateIsSaved)
{
	SDLFrontend::StopRequest stop;
	EXPECT_FALSE(stop.Take(true, false));
	stop.Ask(true);
	EXPECT_FALSE(stop.Take(true, false));
	EXPECT_FALSE(stop.Take(false, true)) << "the answer was for the stop before";
}

TEST(SDLSession, AStopWaitsForTheMemoryCard)
{
	const SDLFrontend::CardWait::Clock::time_point start = SDLFrontend::CardWait::Clock::now();
	SDLFrontend::CardWait wait;
	EXPECT_EQ(wait.Update(false, true, true, start), State::None);

	EXPECT_EQ(wait.Update(true, true, true, start), State::Saving);
	EXPECT_EQ(wait.GetState(), State::Saving);
	EXPECT_EQ(wait.Update(true, true, true, start + 5s), State::Saving);
	EXPECT_EQ(wait.Update(false, true, true, start + 6s), State::None);
	EXPECT_EQ(wait.GetState(), State::None);
}

TEST(SDLSession, AStopDoesNotWaitForever)
{
	const SDLFrontend::CardWait::Clock::time_point start = SDLFrontend::CardWait::Clock::now();
	SDLFrontend::CardWait wait;
	EXPECT_EQ(wait.Update(true, true, true, start), State::Saving);
	EXPECT_EQ(wait.Update(true, true, true, start + SDLFrontend::CardWait::LIMIT), State::None);
}

// The player opens the pause menu after the Shut Down hotkey. The game cannot finish its save until the menu is closed.
TEST(SDLSession, APauseInTheMiddleOfASaveHoldsTheStopUntilTheGameIsResumed)
{
	const SDLFrontend::CardWait::Clock::time_point start = SDLFrontend::CardWait::Clock::now();
	SDLFrontend::CardWait wait;
	EXPECT_EQ(wait.Update(true, true, true, start), State::Saving);
	EXPECT_EQ(wait.Update(true, false, true, start + 1s), State::Paused);
	EXPECT_EQ(wait.GetState(), State::Paused);
	EXPECT_EQ(wait.Update(true, false, true, start + 1h), State::Paused);

	// The time in the menu does not count against the save.
	EXPECT_EQ(wait.Update(true, true, true, start + 1h), State::Saving);
	EXPECT_EQ(wait.Update(true, true, true, start + 1h + 5s), State::Saving);
	EXPECT_EQ(wait.Update(false, true, true, start + 1h + 6s), State::None);
}

TEST(SDLSession, AGameThatIsResumedIsNotWaitedForForever)
{
	const SDLFrontend::CardWait::Clock::time_point start = SDLFrontend::CardWait::Clock::now();
	SDLFrontend::CardWait wait;
	EXPECT_EQ(wait.Update(true, true, true, start), State::Saving);
	EXPECT_EQ(wait.Update(true, false, true, start + 1s), State::Paused);
	EXPECT_EQ(wait.Update(true, true, true, start + 2s), State::Saving);
	EXPECT_EQ(wait.Update(true, true, true, start + 2s + SDLFrontend::CardWait::LIMIT), State::None);
}

// A reset or another state from the pause menu ends the save.
TEST(SDLSession, APausedGameThatNoLongerSavesIsStopped)
{
	const SDLFrontend::CardWait::Clock::time_point start = SDLFrontend::CardWait::Clock::now();
	SDLFrontend::CardWait wait;
	EXPECT_EQ(wait.Update(true, true, true, start), State::Saving);
	EXPECT_EQ(wait.Update(true, false, true, start + 1s), State::Paused);
	EXPECT_EQ(wait.Update(false, false, true, start + 2s), State::None);
}

TEST(SDLSession, ASignalStopsAGameThatWasPausedInTheMiddleOfItsSave)
{
	const SDLFrontend::CardWait::Clock::time_point start = SDLFrontend::CardWait::Clock::now();
	SDLFrontend::CardWait wait;
	EXPECT_EQ(wait.Update(true, true, true, start), State::Saving);
	EXPECT_EQ(wait.Update(true, false, true, start + 1s), State::Paused);
	EXPECT_EQ(wait.Update(true, false, false, start + 2s), State::None);
}

// A signal from the system. A paused game does not get on with its save.
TEST(SDLSession, AStopThatDoesNotWaitForAResumeEndsAPausedGame)
{
	const SDLFrontend::CardWait::Clock::time_point start = SDLFrontend::CardWait::Clock::now();
	SDLFrontend::CardWait wait;
	EXPECT_EQ(wait.Update(true, false, false, start), State::None);
	EXPECT_EQ(wait.Update(true, true, false, start), State::Saving);
	EXPECT_EQ(wait.Update(true, false, false, start + 1s), State::None);
}

// The firmware ends the program by force after a few seconds, and the resume state is written after the wait.
TEST(SDLSession, ASaveThatIsOverDoesNotHoldBackTheStop)
{
	const ScopedGuard clear = [] { MemcardBusy::ClearBusy(); };
	const auto frames_until_stop = [] {
		SDLFrontend::CardWait wait;
		u32 frames = 0;
		while (wait.Update(MemcardBusy::IsWriting(), true, true, SDLFrontend::CardWait::Clock::time_point{}) != State::None && frames < 1000)
		{
			MemcardBusy::Decrement();
			frames++;
		}
		return frames;
	};

	MemcardBusy::ClearBusy();
	EXPECT_EQ(frames_until_stop(), 0u);

	// Right after a write another one may follow.
	MemcardBusy::SetBusy();
	EXPECT_EQ(frames_until_stop(), 60u);

	// The card counts as busy for longer, but the save is over.
	EXPECT_TRUE(MemcardBusy::IsBusy());
	EXPECT_EQ(frames_until_stop(), 0u);

	MemcardBusy::SetBusy();
	EXPECT_TRUE(MemcardBusy::IsWriting());
}

// A firmware starts a game with its disc path. The state that "Exit And Save State" left is offered on the next start.
TEST(SDLSession, OnlyADiscStartedWithoutAStateAsksToResume)
{
	VMBootParameters params;
	EXPECT_FALSE(SDLFrontend::AsksToResume(params));

	params.filename = "game.chd";
	EXPECT_TRUE(SDLFrontend::AsksToResume(params));

	params.save_state = "chosen.p2s";
	EXPECT_FALSE(SDLFrontend::AsksToResume(params));

	params.save_state.clear();
	params.source_type = CDVD_SourceType::NoDisc;
	EXPECT_FALSE(SDLFrontend::AsksToResume(params));
}

// Big Picture's Reset Settings asks for the core group.
TEST(SDLSession, ResettingTheSettingsRestoresTheDefaults)
{
	MemorySettingsInterface si;
	VMManager::SetDefaultSettings(si, true, true, true, true, true);
	const float default_scale = si.GetFloatValue("EmuCore/GS", "upscale_multiplier", -1.0f);
	ASSERT_NE(default_scale, 4.0f);
	si.SetFloatValue("EmuCore/GS", "upscale_multiplier", 4.0f);

	SDLFrontend::ResetSettings(si, false, true, false, false, false);
	EXPECT_EQ(si.GetFloatValue("EmuCore/GS", "upscale_multiplier", -1.0f), default_scale);
}

TEST(SDLSession, AResetLeavesTheGroupsThatWereNotAskedFor)
{
	MemorySettingsInterface si;
	VMManager::SetDefaultSettings(si, true, true, true, true, true);
	si.SetStringValue("Pad1", "Cross", "SDL-0/FaceEast");
	si.SetStringValue("Hotkeys", "OpenPauseMenu", "SDL-0/Guide");
	si.SetBoolValue("UI", "StartBigPictureMode", false);
	si.SetStringValue("Folders", "Savestates", "/roms/states");

	SDLFrontend::ResetSettings(si, false, true, false, false, false);
	EXPECT_EQ(si.GetStringValue("Pad1", "Cross", ""), "SDL-0/FaceEast");
	EXPECT_EQ(si.GetStringValue("Hotkeys", "OpenPauseMenu", ""), "SDL-0/Guide");
	EXPECT_FALSE(si.GetBoolValue("UI", "StartBigPictureMode", true));
	EXPECT_EQ(si.GetStringValue("Folders", "Savestates", ""), "/roms/states");
}

// EmuCore/GS FullscreenMode is a display mode such as "1280x720@60", or empty for the display's own.
TEST(SDLSession, AFreshConfigurationNamesNoDisplayMode)
{
	MemorySettingsInterface si;
	VMManager::SetDefaultSettings(si, true, true, true, true, true);
	SDLFrontend::ApplyFrontendSettings(si);
	EXPECT_EQ(si.GetStringValue("EmuCore/GS", "FullscreenMode", ""), "");
}

// Pads reach the game and the menus only through SDL here.
TEST(SDLSession, SdlInputIsAlwaysOn)
{
	MemorySettingsInterface si;
	si.SetBoolValue("InputSources", "SDL", false);
	SDLFrontend::ApplyFrontendSettings(si);
	EXPECT_TRUE(si.GetBoolValue("InputSources", "SDL", false));
}

TEST(SDLSession, AResetOfTheControllersKeepsSdlInput)
{
	MemorySettingsInterface si;
	si.SetBoolValue("InputSources", "SDL", false);
	SDLFrontend::ResetSettings(si, false, false, true, false, false);
	EXPECT_TRUE(si.GetBoolValue("InputSources", "SDL", false));
}

namespace
{
	// What InputManager::GetGenericBindingMapping("SDL-0") starts with for a pad that SDL knows.
	const InputManager::GenericInputBindingMapping kPad = {
		{GenericInputBinding::Cross, "SDL-0/FaceSouth"}, {GenericInputBinding::Start, "SDL-0/Start"}};

	// A handheld as its firmware sets it up.
	void SetUpHandheld(SettingsInterface& si)
	{
		VMManager::SetDefaultSettings(si, true, true, true, true, true);
		si.SetStringValue("Pad1", "Cross", "SDL-0/JoyButton1");
		si.SetStringValue("Pad1", "Macro1", "SDL-0/Back");
		si.SetFloatValue("Pad1", "Deadzone", 0.5f);
		si.SetStringValue("Hotkeys", "OpenPauseMenu", "SDL-0/Guide");
	}
} // namespace

// The default buttons are keys, and there is no keyboard here.
TEST(SDLSession, AfterAResetOfTheControllersThePadPlaysTheGame)
{
	MemorySettingsInterface si;
	SetUpHandheld(si);
	SDLFrontend::ResetSettings(si, false, false, true, true, false, kPad);
	EXPECT_EQ(si.GetStringValue("Pad1", "Cross", ""), "SDL-0/FaceSouth");
	EXPECT_EQ(si.GetStringValue("Pad1", "Start", ""), "SDL-0/Start");
	EXPECT_FALSE(si.ContainsValue("Pad1", "Macro1"));
	EXPECT_NE(si.GetFloatValue("Pad1", "Deadzone", 0.5f), 0.5f);
}

// SDL does not know the layout of every controller, or none is connected.
TEST(SDLSession, WithoutAKnownControllerAResetKeepsTheButtons)
{
	MemorySettingsInterface si;
	SetUpHandheld(si);
	SDLFrontend::ResetSettings(si, false, false, true, true, false);
	EXPECT_EQ(si.GetStringValue("Pad1", "Cross", ""), "SDL-0/JoyButton1");
	EXPECT_EQ(si.GetStringValue("Pad1", "Macro1", ""), "SDL-0/Back");
	EXPECT_NE(si.GetFloatValue("Pad1", "Deadzone", 0.5f), 0.5f);
}

// Without its button nothing opens the pause menu, where a game is left.
TEST(SDLSession, AResetOfTheControllersKeepsTheHotkeys)
{
	for (const auto& controller : {kPad, InputManager::GenericInputBindingMapping()})
	{
		MemorySettingsInterface si;
		SetUpHandheld(si);
		SDLFrontend::ResetSettings(si, false, false, true, true, false, controller);
		EXPECT_EQ(si.GetStringValue("Hotkeys", "OpenPauseMenu", ""), "SDL-0/Guide");
	}
}

// The first start without a settings file. A controller that is there already is reported as connected too.
TEST(SDLSession, OnNewSettingsTheFirstControllerPlaysTheGame)
{
	MemorySettingsInterface si;
	VMManager::SetDefaultSettings(si, true, true, true, true, true);
	SDLFrontend::FirstPad pad;
	pad.SettingsMade();
	EXPECT_TRUE(pad.ControllerConnected(si, kPad));
	EXPECT_EQ(si.GetStringValue("Pad1", "Cross", ""), "SDL-0/FaceSouth");
	EXPECT_EQ(si.GetStringValue("Pad1", "Start", ""), "SDL-0/Start");
	EXPECT_FALSE(si.ContainsValue("Pad1", "Circle")) << "a key";

	// The next one is for the player to map, also after the buttons were cleared.
	const InputManager::GenericInputBindingMapping next = {{GenericInputBinding::Cross, "SDL-1/FaceSouth"}};
	EXPECT_FALSE(pad.ControllerConnected(si, next));
	EXPECT_EQ(si.GetStringValue("Pad1", "Cross", ""), "SDL-0/FaceSouth");
	Pad::ClearPortBindings(si, 0);
	EXPECT_FALSE(pad.ControllerConnected(si, next));
	EXPECT_FALSE(si.ContainsValue("Pad1", "Cross"));
}

// SDL calls a device without a known layout a joystick. It may be connected before the controller.
TEST(SDLSession, AControllerOfUnknownLayoutLeavesNewSettingsToTheNextOne)
{
	MemorySettingsInterface si;
	VMManager::SetDefaultSettings(si, true, true, true, true, true);
	const std::string key = si.GetStringValue("Pad1", "Cross", "");
	SDLFrontend::FirstPad pad;
	pad.SettingsMade();
	EXPECT_FALSE(pad.ControllerConnected(si, {}));
	EXPECT_EQ(si.GetStringValue("Pad1", "Cross", ""), key);

	EXPECT_TRUE(pad.ControllerConnected(si, kPad));
	EXPECT_EQ(si.GetStringValue("Pad1", "Cross", ""), "SDL-0/FaceSouth");
}

// A firmware or the player wrote the file, also one that still has the default keys.
TEST(SDLSession, AControllerLeavesTheSettingsOfAFileAlone)
{
	MemorySettingsInterface si;
	VMManager::SetDefaultSettings(si, true, true, true, true, true);
	const std::string key = si.GetStringValue("Pad1", "Cross", "");
	SDLFrontend::FirstPad pad;
	EXPECT_FALSE(pad.ControllerConnected(si, kPad));
	EXPECT_EQ(si.GetStringValue("Pad1", "Cross", ""), key);

	SetUpHandheld(si);
	EXPECT_FALSE(pad.ControllerConnected(si, kPad));
	EXPECT_EQ(si.GetStringValue("Pad1", "Cross", ""), "SDL-0/JoyButton1");
}

// A script can bind buttons over PINE before any controller is there.
TEST(SDLSession, AControllerLeavesButtonsAloneThatWereBoundBeforeIt)
{
	MemorySettingsInterface si;
	VMManager::SetDefaultSettings(si, true, true, true, true, true);
	const std::string key = si.GetStringValue("Pad1", "Cross", "");
	SDLFrontend::FirstPad pad;
	pad.SettingsMade();
	si.SetStringValue("Pad1", "Triangle", "SDL-0/JoyButton3 & SDL-0/Back");
	EXPECT_FALSE(pad.ControllerConnected(si, kPad));
	EXPECT_EQ(si.GetStringValue("Pad1", "Triangle", ""), "SDL-0/JoyButton3 & SDL-0/Back");
	EXPECT_EQ(si.GetStringValue("Pad1", "Cross", ""), key);
}

// A state holds no disc, so it cannot start a game alone. Opening Big Picture would drop the state without a word.
TEST(SDLSession, AStateFileWithoutADiscStartsNothing)
{
	VMBootParameters params;
	params.save_state = "resume.p2s";
	EXPECT_NE(SDLFrontend::ChooseStart(params, true), StartMode::BigPicture);
	EXPECT_NE(SDLFrontend::ChooseStart(params, true), StartMode::Boot);

	params.filename = "game.chd";
	EXPECT_EQ(SDLFrontend::ChooseStart(params, true), StartMode::Boot);
	params.filename.clear();
	params.source_type = CDVD_SourceType::NoDisc;
	EXPECT_EQ(SDLFrontend::ChooseStart(params, true), StartMode::Boot);
}
