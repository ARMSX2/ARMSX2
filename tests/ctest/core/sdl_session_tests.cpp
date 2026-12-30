// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// What the SDL frontend decides about a start, a stop and its settings.

#include <gtest/gtest.h>

#include "pcsx2-sdl/Session.h"

#include "Achievements.h"
#include "CDVD/CDVDcommon.h"
#include "Config.h"
#include "GS/GS.h"
#include "GS/Renderers/Common/GSTexture.h"
#include "GameList.h"
#include "Host.h"
#include "INISettingsInterface.h"
#include "ImGui/FullscreenUI_Internal.h"
#include "ImGui/ImGuiFullscreen.h"
#include "ImGui/ImGuiManager.h"
#include "Input/SDLInputSource.h"
#include "LayeredSettingsInterface.h"
#include "MTGS.h"
#include "SIO/Memcard/CardWriteDeadline.h"
#include "SIO/Pad/FirstPad.h"
#include "SIO/Pad/Pad.h"
#include "SIO/Pad/PadDualshock2.h"
#include "SIO/Sio.h"
#include "StubHostTasks.h"
#include "USB/usb-pad/usb-pad-sdl-ff.h"
#include "VMManager.h"

#include "common/FileSystem.h"
#include "common/MemorySettingsInterface.h"
#include "common/Path.h"
#include "common/ScopedGuard.h"

#include "imgui.h"
#include "imgui_internal.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <chrono>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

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

// Pause first and Shut Down then is no different.
TEST(SDLSession, AStopOfAGameThatIsPausedInTheMiddleOfASaveWaitsForItToo)
{
	const SDLFrontend::CardWait::Clock::time_point start = SDLFrontend::CardWait::Clock::now();
	SDLFrontend::CardWait wait;
	EXPECT_EQ(wait.Update(true, false, true, start), State::Paused);
	EXPECT_EQ(wait.Update(true, false, true, start + 1h), State::Paused);
	EXPECT_EQ(wait.Update(true, true, true, start + 1h), State::Saving);
	EXPECT_EQ(wait.Update(true, true, true, start + 1h + 5s), State::Saving);
	EXPECT_EQ(wait.Update(false, true, true, start + 1h + 6s), State::None);

	// A game that is paused at any other time closes at once.
	EXPECT_EQ(SDLFrontend::CardWait().Update(false, false, true, start), State::None);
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

TEST(SDLSession, ASignalResumesASaveThatWasWaitingForThePlayer)
{
	const SDLFrontend::CardWait::Clock::time_point start = SDLFrontend::CardWait::Clock::now();
	SDLFrontend::CardWait wait;
	EXPECT_EQ(wait.Update(true, true, true, start), State::Saving);
	EXPECT_EQ(wait.Update(true, false, true, start + 1s), State::Paused);
	EXPECT_EQ(wait.Update(true, false, false, start + 2s), State::Saving);
	EXPECT_EQ(wait.Update(true, true, false, start + 3s), State::Saving);
	EXPECT_EQ(wait.Update(false, true, false, start + 4s), State::None);
}

TEST(CardWriteDeadline, StopWhenWriteFinishesOrFifteenSecondsElapse)
{
	const CardWriteDeadline::Clock::time_point start{};
	const CardWriteDeadline deadline(start);
	EXPECT_FALSE(deadline.Waiting(false, start));
	EXPECT_TRUE(deadline.Waiting(true, start + 14999ms));
	EXPECT_FALSE(deadline.Waiting(true, start + 15s));
	EXPECT_FALSE(deadline.Waiting(true, start + 1h));
}

TEST(SDLSession, AnUnattendedStopResumesOnlyForWritesAndKeepsItsDeadline)
{
	const SDLFrontend::CardWait::Clock::time_point start = SDLFrontend::CardWait::Clock::now();
	SDLFrontend::CardWait wait;
	EXPECT_EQ(wait.Update(false, false, false, start), State::None);
	EXPECT_EQ(wait.Update(true, false, false, start), State::Saving);
	EXPECT_EQ(wait.Update(true, true, false, start + 1s), State::Saving);
	EXPECT_EQ(wait.Update(true, false, false, start + 2s), State::Saving);
	EXPECT_EQ(wait.Update(true, false, false, start + SDLFrontend::CardWait::LIMIT), State::None);
}

namespace
{
	// What the player sees of the wait: the message over the game, and the toast of Big Picture in a real ImGui context with
	// no renderer.
	class SDLCardWaitMessage : public ::testing::Test
	{
	protected:
		void SetUp() override
		{
			m_context = ImGui::CreateContext();
			ImGuiIO& io = ImGui::GetIO();
			io.IniFilename = nullptr;
			io.DisplaySize = ImVec2(1280.0f, 720.0f);
			io.DeltaTime = 1.0f / 60.0f;
			io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
			ImFont* const font = io.Fonts->AddFontDefault();
			ImGuiFullscreen::g_standard_font = {font, 14.0f};
			ImGuiFullscreen::g_medium_font = {font, 14.0f};
			ImGuiFullscreen::g_large_font = {font, 22.0f};
			ImGuiFullscreen::SetTheme("Dark");
			ImGuiFullscreen::UpdateLayoutScale();
			FullscreenUI::s_initialized = true;

			s_message.clear();
			ImGuiManager::SetOSDMessageHook([](std::string_view, std::string_view text, float duration) {
				s_message = text;
				s_duration = duration;
			});
		}

		void TearDown() override
		{
			SDLFrontend::ShowCardWait(State::None);
			ImGuiManager::SetOSDMessageHook(nullptr);
			MTGS::SetRunIdle(false);
			FullscreenUI::s_current_main_window = FullscreenUI::MainWindowType::None;
			FullscreenUI::s_initialized = false;
			ImGuiFullscreen::Shutdown(true);
			ImGuiFullscreen::ClearToast();
			ImGui::DestroyContext(m_context);
			ImGuiFullscreen::g_standard_font = {};
			ImGuiFullscreen::g_medium_font = {};
			ImGuiFullscreen::g_large_font = {};
		}

		static void OpenPauseMenu() { FullscreenUI::s_current_main_window = FullscreenUI::MainWindowType::PauseMenu; }
		static void ClosePauseMenu() { FullscreenUI::s_current_main_window = FullscreenUI::MainWindowType::None; }

		// Draws a frame of Big Picture without its windows. Only a toast draws in front of them.
		static bool ToastIsDrawn()
		{
			std::this_thread::sleep_for(20ms); // it fades in
			ImGui::NewFrame();
			ImGuiFullscreen::BeginLayout();
			ImGuiFullscreen::EndLayout();
			const bool drawn = !ImGui::GetForegroundDrawList()->VtxBuffer.empty();
			ImGui::EndFrame();
			ImGuiFullscreen::ResetCloseMenuIfNeeded();

			// There is no renderer to upload the font to; say it has been.
			for (ImTextureData* texture : ImGui::GetPlatformIO().Textures)
			{
				if (texture->Status == ImTextureStatus_WantCreate || texture->Status == ImTextureStatus_WantUpdates)
				{
					texture->SetTexID(static_cast<ImTextureID>(1));
					texture->SetStatus(ImTextureStatus_OK);
				}
			}
			return drawn;
		}

		// Whether the GS thread goes on presenting while the game is paused. It then drops requests for a single frame, which
		// another thread's would be handed to the CPU thread otherwise.
		static bool PausedGameIsPresented()
		{
			StubHost::TakeCpuThreadTasks();
			VMManager::Internal::SetCPUThreadForTests(true);
			std::thread([]() { MTGS::PresentCurrentFrame(); }).join();
			VMManager::Internal::SetCPUThreadForTests(false);
			return StubHost::TakeCpuThreadTasks().empty();
		}

		static bool MessageHas(std::string_view text) { return s_message.find(text) != std::string::npos; }

		static inline std::string s_message;
		static inline float s_duration = 0.0f;

	private:
		ImGuiContext* m_context = nullptr;
	};
} // namespace

// Big Picture draws no messages over its windows, only toasts.
TEST_F(SDLCardWaitMessage, IsAToastWhileTheMenuIsOpen)
{
	ASSERT_FALSE(ToastIsDrawn());
	OpenPauseMenu();
	SDLFrontend::ShowCardWait(State::Paused);
	EXPECT_TRUE(ToastIsDrawn());
}

// With "Pause On Menu" off the game runs on behind the menu.
TEST_F(SDLCardWaitMessage, IsAToastWhileTheGameRunsBehindTheMenu)
{
	OpenPauseMenu();
	SDLFrontend::ShowCardWait(State::Saving);
	EXPECT_TRUE(ToastIsDrawn());
}

TEST_F(SDLCardWaitMessage, IsNoToastOverTheGame)
{
	SDLFrontend::ShowCardWait(State::Saving);
	EXPECT_TRUE(MessageHas("It closes when that is done.")) << s_message;
	EXPECT_FALSE(ToastIsDrawn());

	SDLFrontend::ShowCardWait(State::Paused);
	EXPECT_TRUE(MessageHas("paused")) << s_message;
	EXPECT_FALSE(ToastIsDrawn());
}

// The stop waits for the player for as long as he takes.
TEST_F(SDLCardWaitMessage, SaysWhatToDoUntilTheGameIsResumed)
{
	SDLFrontend::ShowCardWait(State::Paused);
	EXPECT_TRUE(MessageHas("Resume it")) << s_message;
	EXPECT_GE(s_duration, 3600.0f);

	SDLFrontend::ShowCardWait(State::Saving);
	EXPECT_LT(s_duration, 60.0f);
}

// The toast would stay for seconds, over the game and then over the main menu.
TEST_F(SDLCardWaitMessage, TheToastGoesWhenTheGameIsResumed)
{
	OpenPauseMenu();
	SDLFrontend::ShowCardWait(State::Paused);
	ASSERT_TRUE(ToastIsDrawn());

	ClosePauseMenu();
	SDLFrontend::ShowCardWait(State::Saving);
	EXPECT_FALSE(ToastIsDrawn());
	EXPECT_TRUE(MessageHas("It closes when that is done.")) << s_message;
}

// "Exit Without Saving" in the menu, or the save is done.
TEST_F(SDLCardWaitMessage, NothingIsLeftOfItWhenTheGameCloses)
{
	OpenPauseMenu();
	SDLFrontend::ShowCardWait(State::Paused);
	ASSERT_TRUE(ToastIsDrawn());

	SDLFrontend::ShowCardWait(State::None);
	EXPECT_FALSE(ToastIsDrawn());
	EXPECT_EQ(s_message, "");
}

TEST_F(SDLCardWaitMessage, OtherToastsStayWhenAGameCloses)
{
	ImGuiFullscreen::ShowToast("Another", "toast");
	SDLFrontend::ShowCardWait(State::None);
	EXPECT_TRUE(ToastIsDrawn());
}

// A game started from the command line, with Big Picture never opened: the last picture would stay as it is.
TEST_F(SDLCardWaitMessage, IsDrawnWhileTheGameIsPaused)
{
	ASSERT_FALSE(PausedGameIsPresented());
	SDLFrontend::ShowCardWait(State::Paused);
	EXPECT_TRUE(PausedGameIsPresented());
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

// Two sticks that SDL does not know. The buttons of a port belong to its type, and by default only the first port has one.
TEST(SDLSession, WithoutAKnownControllerAResetKeepsTheButtonsOfEveryPort)
{
	MemorySettingsInterface si;
	SetUpHandheld(si);
	si.SetStringValue("Pad1", "Type", "Guitar");
	si.SetStringValue("Pad1", "Green", "SDL-0/JoyButton2");
	si.SetStringValue("Pad2", "Type", "DualShock2");
	si.SetStringValue("Pad2", "Cross", "SDL-1/JoyButton1");
	si.SetStringValue("Pad2", "Macro1", "SDL-1/JoyButton5");
	si.SetFloatValue("Pad2", "Deadzone", 0.5f);

	SDLFrontend::ResetSettings(si, false, false, true, true, false);
	EXPECT_EQ(si.GetStringValue("Pad1", "Type", ""), "Guitar");
	EXPECT_EQ(si.GetStringValue("Pad1", "Green", ""), "SDL-0/JoyButton2");
	EXPECT_EQ(si.GetStringValue("Pad2", "Type", ""), "DualShock2");
	EXPECT_EQ(si.GetStringValue("Pad2", "Cross", ""), "SDL-1/JoyButton1");
	EXPECT_EQ(si.GetStringValue("Pad2", "Macro1", ""), "SDL-1/JoyButton5");
	EXPECT_NE(si.GetFloatValue("Pad2", "Deadzone", 0.0f), 0.5f);

	// A known one plays on the first port, and the others are empty.
	SDLFrontend::ResetSettings(si, false, false, true, true, false, kPad);
	EXPECT_EQ(si.GetStringValue("Pad1", "Type", ""), "DualShock2");
	EXPECT_EQ(si.GetStringValue("Pad1", "Cross", ""), "SDL-0/FaceSouth");
	EXPECT_EQ(si.GetStringValue("Pad2", "Type", ""), "None");
	EXPECT_FALSE(si.ContainsValue("Pad2", "Cross"));
}

// Their lists of buttons have places without a name.
TEST(SDLSession, AResetKeepsTheButtonsOfANeGconAndAJogcon)
{
	const std::pair<const char*, const char*> pads[] = {{"NeGcon", "TwistLeft"}, {"Jogcon", "DialLeft"}};
	for (const auto& [type, button] : pads)
	{
		SCOPED_TRACE(type);
		INISettingsInterface si{std::string()};
		SetUpHandheld(si);
		si.SetStringValue("Pad2", "Type", type);
		si.SetStringValue("Pad2", button, "SDL-1/JoyButton1");
		SDLFrontend::ResetSettings(si, false, false, true, true, false);
		EXPECT_EQ(si.GetStringValue("Pad2", "Type", ""), type);
		EXPECT_EQ(si.GetStringValue("Pad2", button, ""), "SDL-1/JoyButton1");
	}
}

// The stick of a DualShock 2 is scaled up. The whammy bar, the twist and the dial of the others are not.
TEST(SDLSession, WithoutAKnownControllerAResetGivesEveryPortTheDefaultsOfItsType)
{
	for (const char* type : {"Guitar", "NeGcon", "Jogcon", "DualShock2"})
	{
		SCOPED_TRACE(type);
		MemorySettingsInterface si;
		SetUpHandheld(si);
		for (const char* pad : {"Pad1", "Pad2"})
		{
			si.SetStringValue(pad, "Type", type);
			si.SetFloatValue(pad, "AxisScale", 0.5f);
			si.SetFloatValue(pad, "Deadzone", 0.5f);
		}

		SDLFrontend::ResetSettings(si, false, false, true, true, false);
		for (const char* pad : {"Pad1", "Pad2"})
		{
			SCOPED_TRACE(pad);
			EXPECT_EQ(si.GetStringValue(pad, "Type", ""), type);
			// As Pad::LoadConfig() reads them.
			EXPECT_EQ(si.GetFloatValue(pad, "AxisScale", Pad::DEFAULT_STICK_SCALE), std::string_view(type) == "DualShock2" ? 1.33f : 1.0f);
			EXPECT_EQ(si.GetFloatValue(pad, "Deadzone", Pad::DEFAULT_STICK_DEADZONE), 0.0f);
		}
	}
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

namespace
{
	using Strings = std::vector<std::string>;

	// The buttons of a pad that SDL knows, as far as the pause menu needs them.
	const InputManager::GenericInputBindingMapping kPadWithGuide = {{GenericInputBinding::Cross, "SDL-0/FaceSouth"},
		{GenericInputBinding::Triangle, "SDL-0/FaceNorth"}, {GenericInputBinding::Select, "SDL-0/Back"},
		{GenericInputBinding::System, "SDL-0/Guide"}};

	const std::string kGuideAndTriangle = "SDL-0/Guide & SDL-0/FaceNorth";
	const std::string kSelectAndTriangle = "SDL-0/Back & SDL-0/FaceNorth";

	InputManager::GenericInputBindingMapping Without(InputManager::GenericInputBindingMapping pad, GenericInputBinding button)
	{
		std::erase_if(pad, [button](const auto& binding) { return binding.first == button; });
		return pad;
	}

	bool OpensThePauseMenu(const SettingsInterface& si, const std::string& buttons)
	{
		const Strings bound = si.GetStringList("Hotkeys", "OpenPauseMenu");
		return std::find(bound.begin(), bound.end(), buttons) != bound.end();
	}
} // namespace

// The default button for the pause menu, where a game is left, is a key.
TEST(SDLSession, OnNewSettingsTheFirstControllerOpensThePauseMenu)
{
	MemorySettingsInterface si;
	VMManager::SetDefaultSettings(si, true, true, true, true, true);
	Pad::FirstPad pad;
	pad.SettingsMade(si);
	ASSERT_TRUE(pad.ControllerConnected(si, kPadWithGuide));
	EXPECT_TRUE(OpensThePauseMenu(si, kGuideAndTriangle));
	EXPECT_TRUE(OpensThePauseMenu(si, kSelectAndTriangle));
	EXPECT_EQ(si.GetStringValue("Pad1", "Triangle", ""), "SDL-0/FaceNorth");
	EXPECT_EQ(si.GetStringValue("Pad1", "Select", ""), "SDL-0/Back");
	EXPECT_FALSE(si.ContainsValue("Pad1", "Analog")) << "Guide alone does nothing";
}

TEST(SDLSession, AfterAResetOfTheControllersThePadOpensThePauseMenu)
{
	INISettingsInterface si{std::string()}; // it keeps the order
	SetUpHandheld(si);
	si.SetStringValue("Pad1", "Analog", "SDL-0/Guide");
	si.SetStringValue("Hotkeys", "HoldTurbo", "SDL-0/RightShoulder");
	for (int resets = 0; resets < 2; resets++)
	{
		SDLFrontend::ResetSettings(si, false, false, true, true, false, kPadWithGuide);
		EXPECT_EQ(si.GetStringList("Hotkeys", "OpenPauseMenu"), (Strings{kGuideAndTriangle, kSelectAndTriangle, "SDL-0/Guide"}))
			<< "the player's own button stays";
		EXPECT_EQ(si.GetStringValue("Hotkeys", "HoldTurbo", ""), "SDL-0/RightShoulder");
		EXPECT_FALSE(si.ContainsValue("Pad1", "Analog"));
	}
}

TEST(SDLSession, ThePauseMenuGetsOnlyButtonsThatTheControllerHas)
{
	for (const GenericInputBinding missing : {GenericInputBinding::System, GenericInputBinding::Select, GenericInputBinding::Triangle})
	{
		SCOPED_TRACE(static_cast<int>(missing));
		INISettingsInterface si{std::string()};
		SetUpHandheld(si);
		SDLFrontend::ResetSettings(si, false, false, true, true, false, Without(kPadWithGuide, missing));
		Strings expected;
		if (missing == GenericInputBinding::Select)
			expected.push_back(kGuideAndTriangle);
		if (missing == GenericInputBinding::System)
			expected.push_back(kSelectAndTriangle);
		expected.push_back("SDL-0/Guide"); // the player's own
		EXPECT_EQ(si.GetStringList("Hotkeys", "OpenPauseMenu"), expected);
	}
}

// One press would do both.
TEST(SDLSession, ThePauseMenuLeavesACombinationToTheHotkeyThatHasIt)
{
	for (const char* taken : {"SDL-0/Guide & SDL-0/FaceNorth", "SDL-0/FaceNorth & SDL-0/Guide"})
	{
		SCOPED_TRACE(taken);
		INISettingsInterface si{std::string()};
		SetUpHandheld(si);
		si.SetStringList("Hotkeys", "LoadStateFromSlot", {"Keyboard/F3", taken});
		si.SetStringValue("Hotkeys", "HoldTurbo", "SDL-0/Back & SDL-0/FaceNorth & SDL-0/RightShoulder"); // another one
		SDLFrontend::ResetSettings(si, false, false, true, true, false, kPadWithGuide);
		EXPECT_EQ(si.GetStringList("Hotkeys", "OpenPauseMenu"), (Strings{kSelectAndTriangle, "SDL-0/Guide"}));
		EXPECT_EQ(si.GetStringList("Hotkeys", "LoadStateFromSlot").size(), 2u);
	}
}

#ifdef PCSX2_RECOMPILER_TESTS
namespace
{
	// A game runs, and a controller that SDL makes up has just been given to new settings. Its buttons go the whole way: SDL,
	// the bindings, the emulated pad, and the pause menu on the real GS thread with the null renderer.
	class SDLControllerInAGame : public ::testing::Test
	{
	protected:
		void SetUp() override
		{
			m_renderer = std::exchange(EmuConfig.GS.Renderer, GSRendererType::Null);
			m_synchronous = EmuConfig.GS.SynchronousMTGS;
			EmuConfig.GS.SynchronousMTGS = false;
			m_resources = std::exchange(EmuFolders::Resources, std::string(ARMSX2_SOURCE_RESOURCES));
			m_pad_type = std::exchange(EmuConfig.Pad.Ports[0].Type, Pad::ControllerType::DualShock2);

			Base().Clear();
			VMManager::SetDefaultSettings(Base(), true, true, true, true, true);
			SDLFrontend::ApplyFrontendSettings(Base());
			m_settings.SetLayer(LayeredSettingsInterface::LAYER_BASE, &Base());
			std::mutex mutex;
			std::unique_lock lock(mutex);
			InputManager::ReloadSources(Base(), lock);
			if (!SDL_WasInit(SDL_INIT_GAMEPAD))
				GTEST_SKIP() << "SDL has no controllers here: " << SDL_GetError();

			SDL_VirtualJoystickDesc desc;
			SDL_INIT_INTERFACE(&desc);
			desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
			desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
			desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
			desc.name = "Made Up Controller";
			Describe(desc);
			m_id = SDL_AttachVirtualJoystick(&desc);
			if (m_id == 0)
				GTEST_SKIP() << "SDL makes up no controllers here: " << SDL_GetError();
			InputManager::PollSources();
			for (int axis = SDL_GAMEPAD_AXIS_LEFT_TRIGGER; axis < desc.naxes; axis++) // the triggers, and buttons that feel pressure
				SDL_SetJoystickVirtualAxis(SDL_GetJoystickFromID(m_id), axis, SDL_JOYSTICK_AXIS_MIN); // let go
			InputManager::PollSources();
			for (const auto& [device, name] : InputManager::EnumerateDevices())
			{
				if (name.find(desc.name) != std::string::npos)
				{
					m_device = device;
					m_device_title = device + ": " + name;
				}
			}

			Pad::FirstPad pad;
			pad.SettingsMade(Base());
			ASSERT_TRUE(pad.ControllerConnected(Base(), InputManager::GetGenericBindingMapping(m_device)));

			ASSERT_TRUE(MTGS::WaitForOpen());
			StubHost::TakeCpuThreadTasks();
			VMManager::Internal::SetCPUThreadForTests(true);
			VMManager::Internal::SetStateForTests(VMState::Running);
			Pad::LoadConfig(m_settings);
			InputManager::ReloadBindings(m_settings, m_settings, m_settings, false, false);
			m_analog = Pad::GetPad(0)->IsAnalogLightEnabled();
		}

		void TearDown() override
		{
			VMManager::Internal::SetStateForTests(VMState::Shutdown);
			if (MTGS::IsOpen())
				MTGS::WaitForClose();
			MTGS::ShutdownThread();
			MTGS::SetRunIdle(false); // Big Picture turns it on
			VMManager::Internal::SetCPUThreadForTests(false);
			StubHost::TakeCpuThreadTasks();

			if (m_id != 0)
				SDL_DetachVirtualJoystick(m_id);
			MemorySettingsInterface empty;
			LayeredSettingsInterface none;
			none.SetLayer(LayeredSettingsInterface::LAYER_BASE, &empty);
			InputManager::ReloadBindings(none, none, none, false, false);
			InputManager::CloseSources();
			Pad::Shutdown();
			Base().Clear();

			EmuConfig.Pad.Ports[0].Type = m_pad_type;
			EmuFolders::Resources = m_resources;
			EmuConfig.GS.SynchronousMTGS = m_synchronous;
			EmuConfig.GS.Renderer = m_renderer;
		}

		virtual void Describe(SDL_VirtualJoystickDesc& desc) {}

		static SettingsInterface& Base() { return StubHost::BaseSettings(); }

		void Push(SDL_GamepadButton button, bool down)
		{
			ASSERT_TRUE(SDL_SetJoystickVirtualButton(SDL_GetJoystickFromID(m_id), button, down)) << SDL_GetError();
			if (button == SDL_GAMEPAD_BUTTON_GUIDE && !down)
				std::this_thread::sleep_for(300ms); // SDL holds this back until 250 ms after the press
			InputManager::PollSources();
			MTGS::WaitGS(false);
		}

		// Runs `function` on the GS thread, which draws the menus.
		template <typename T>
		static auto OnGSThread(T function)
		{
			decltype(function()) result = {};
			MTGS::RunOnGSThread([&]() { result = function(); });
			MTGS::WaitGS(false);
			return result;
		}

		static bool MenuIsOpen()
		{
			return OnGSThread([]() { return FullscreenUI::s_current_main_window == FullscreenUI::MainWindowType::PauseMenu; });
		}

		static void CloseMenu()
		{
			OnGSThread([]() { return FullscreenUI::s_current_main_window = FullscreenUI::MainWindowType::None; });
		}

		static bool TheGameSees(PadDualshock2::Inputs button) { return Pad::GetPad(0)->GetEffectiveInput(button) != 0.0f; }

		// The numbers of the buttons that are down, for the game and for the menus.
		static std::vector<u32> HeldInTheGame()
		{
			std::vector<u32> held;
			for (u32 button = 0; button < PadDualshock2::Inputs::LENGTH; button++)
			{
				if (!PadDualshock2::IsAnalogKey(button) && Pad::GetPad(0)->GetEffectiveInput(button) != 0.0f)
					held.push_back(button);
			}
			return held;
		}

		static std::vector<int> HeldInTheMenu()
		{
			return OnGSThread([]() {
				for (int frame = 0; frame < 5; frame++) // one change of a button is taken in at each
				{
					ImGui::EndFrame();
					ImGuiManager::NewFrame();
				}
				std::vector<int> held;
				for (int key = ImGuiKey_GamepadStart; key <= ImGuiKey_GamepadRStickDown; key++)
				{
					if (ImGui::IsKeyDown(static_cast<ImGuiKey>(key)))
						held.push_back(key);
				}
				return held;
			});
		}

		bool AnalogModeWasSwitched() const { return Pad::GetPad(0)->IsAnalogLightEnabled() != m_analog; }

		void CheckMotorBindings(const std::vector<std::string>& expected)
		{
			std::vector<std::string> available;
			for (const auto key : InputManager::EnumerateMotors())
			{
				auto name = InputManager::ConvertInputBindingKeyToString(InputBindingInfo::Type::Motor, key);
				if (name.starts_with(m_device + "/"))
					available.push_back(std::move(name));
			}
			EXPECT_EQ(available, expected);

			std::vector<std::string> mapped;
			for (const auto& [button, name] : InputManager::GetGenericBindingMapping(m_device))
			{
				if (button == GenericInputBinding::LargeMotor || button == GenericInputBinding::SmallMotor)
					mapped.push_back(name);
			}
			std::sort(mapped.begin(), mapped.end());
			EXPECT_EQ(mapped, expected);
		}

		static void RunCpuThreadTasks()
		{
			for (const StubHost::CpuThreadTask& task : StubHost::TakeCpuThreadTasks())
				task.function();
			MTGS::WaitGS(false);
		}

		// Big Picture's Automatic Mapping of the first pad to this controller.
		void MapInBigPicture()
		{
			FullscreenUI::StartAutomaticBinding(0);
			RunCpuThreadTasks(); // it lists the devices and opens the dialog
			OnGSThread([this]() {
				for (int frame = 0; frame < 4; frame++)
				{
					const auto& popups = ImGui::GetCurrentContext()->OpenPopupStack;
					if (frame == 2 && !popups.empty() && popups.back().Window)
						ImGui::ActivateItemByID(popups.back().Window->GetID(m_device_title.c_str()));
					ImGui::EndFrame();
					ImGuiManager::NewFrame();
					ImGuiFullscreen::BeginLayout();
					ImGuiFullscreen::EndLayout();
				}
				return true;
			});
			RunCpuThreadTasks(); // it maps the pad
		}

		std::string m_device;
		SDL_JoystickID m_id = 0;

	private:
		std::string m_device_title;
		LayeredSettingsInterface m_settings;
		bool m_analog = false;
		GSRendererType m_renderer;
		bool m_synchronous;
		std::string m_resources;
		Pad::ControllerType m_pad_type;
	};

	// The pad gets its Triangle as an axis, which says how hard it is pressed. It is a button too.
	class SDLDualShock3InAGame : public SDLControllerInAGame
	{
	protected:
		void Describe(SDL_VirtualJoystickDesc& desc) override
		{
			desc.vendor_id = 0x054c;
			desc.product_id = 0x0268;
			desc.naxes = 16;
			desc.nbuttons = 11;
		}

		void SqueezeTriangle(s16 pressure)
		{
			ASSERT_TRUE(SDL_SetJoystickVirtualAxis(SDL_GetJoystickFromID(m_id), 9, pressure)) << SDL_GetError();
			Push(SDL_GAMEPAD_BUTTON_NORTH, pressure != SDL_JOYSTICK_AXIS_MIN);
		}
	};
} // namespace

TEST_F(SDLDualShock3InAGame, LettingGoOfTriangleOpensThePauseMenu)
{
	ASSERT_EQ(Base().GetStringValue("Pad1", "Triangle", ""), m_device + "/FullJoyAxis9") << "it is not taken for a DualShock 3";
	for (const SDL_GamepadButton with : {SDL_GAMEPAD_BUTTON_GUIDE, SDL_GAMEPAD_BUTTON_BACK})
	{
		SCOPED_TRACE(SDL_GetGamepadStringForButton(with));
		Push(with, true);
		for (const s16 pressure : {-10000, 20000, SDL_JOYSTICK_AXIS_MAX})
			SqueezeTriangle(pressure);
		EXPECT_TRUE(TheGameSees(PadDualshock2::Inputs::PAD_TRIANGLE));
		for (const s16 pressure : {20000, -10000, SDL_JOYSTICK_AXIS_MIN}) // a finger does not leave it at once
			SqueezeTriangle(pressure);
		EXPECT_TRUE(MenuIsOpen());
		CloseMenu();
		Push(with, false);
		EXPECT_FALSE(MenuIsOpen()) << "it opened again for the second button";
	}
}

class SDLGamepadWithRumble : public SDLControllerInAGame
{
protected:
	void Describe(SDL_VirtualJoystickDesc& desc) override
	{
		desc.userdata = this;
		desc.Rumble = [](void* data, Uint16 large, Uint16 small) {
			auto* pad = static_cast<SDLGamepadWithRumble*>(data);
			pad->m_large = large;
			pad->m_small = small;
			return true;
		};
	}

	Uint16 m_large = 0;
	Uint16 m_small = 0;
};

TEST_F(SDLGamepadWithRumble, TestPulseUsesOnlySelectedMotorAndStops)
{
	auto* source = static_cast<SDLInputSource*>(InputManager::GetInputSourceInterface(InputSourceType::SDL));
	ASSERT_NE(source, nullptr);
	EXPECT_FALSE(source->TestRumble("", ""));
	ASSERT_TRUE(source->TestRumble(m_device + "/SmallMotor", ""));
	EXPECT_EQ(m_large, 0);
	EXPECT_GT(m_small, 0);
	SDL_Delay(550);
	InputManager::PollSources();
	EXPECT_EQ(m_small, 0);
}

TEST_F(SDLGamepadWithRumble, ListsAndMapsBothMotors)
{
	CheckMotorBindings({m_device + "/LargeMotor", m_device + "/SmallMotor"});
}

TEST_F(SDLControllerInAGame, DoesNotListOrMapMissingMotors)
{
	CheckMotorBindings({});
}

TEST_F(SDLGamepadWithRumble, NativeRumbleDoesNotStartHapticDiscovery)
{
	int count = 0;
	SDL_free(SDL_GetJoysticks(&count));
	if (count != 1)
		GTEST_SKIP() << "Other controllers can require haptic discovery";
	EXPECT_EQ(SDL_WasInit(SDL_INIT_HAPTIC), 0u);
	// A wheel can still request effects on the same controller.
	EXPECT_FALSE(usb_pad::SDLFFDevice::Create(m_device));
	EXPECT_NE(SDL_WasInit(SDL_INIT_HAPTIC), 0u);
}

TEST_F(SDLControllerInAGame, HotplugWithoutNativeRumbleTriesHaptics)
{
	EXPECT_NE(SDL_WasInit(SDL_INIT_HAPTIC), 0u);
}

TEST_F(SDLControllerInAGame, PressureSensitiveButtonRequiresTheEntireChord)
{
	LayeredSettingsInterface settings;
	settings.SetLayer(LayeredSettingsInterface::LAYER_BASE, &Base());
	Base().SetStringList("Pad1", "Cross", {"Pointer-0/Button3 & Pointer-0/Button4"});
	InputManager::ReloadBindings(settings, settings, settings, false, false);
	const auto first = InputManager::MakePointerButtonKey(0, 3);
	const auto second = InputManager::MakePointerButtonKey(0, 4);
	const auto cross = PadDualshock2::Inputs::PAD_CROSS;
	InputManager::InvokeEvents(second, 0.5f);
	EXPECT_FALSE(TheGameSees(cross));
	InputManager::InvokeEvents(first, 1.0f);
	EXPECT_TRUE(TheGameSees(cross));
	EXPECT_LT(Pad::GetPad(0)->GetRawInput(cross), 200);
	InputManager::InvokeEvents(second, 0.0f);
	EXPECT_FALSE(TheGameSees(cross));
	InputManager::InvokeEvents(second, 1.0f);
	EXPECT_TRUE(TheGameSees(cross));
	InputManager::ClearBindStateFromSource(first);
	EXPECT_FALSE(TheGameSees(cross));
	InputManager::InvokeEvents(first, 1.0f);
	EXPECT_FALSE(TheGameSees(cross));
	InputManager::InvokeEvents(first, 0.0f);
}

TEST_F(SDLControllerInAGame, PauseShortcutLeavesTheAnalogModeOfAnOlderProfileAlone)
{
	LayeredSettingsInterface settings;
	settings.SetLayer(LayeredSettingsInterface::LAYER_BASE, &Base());
	Base().SetStringList("Pad1", "Analog", {m_device + "/Guide", m_device + "/LeftStick"});
	InputManager::ReloadBindings(settings, settings, settings, false, false);

	for (const bool guide_first : {true, false})
	{
		const auto first = guide_first ? SDL_GAMEPAD_BUTTON_GUIDE : SDL_GAMEPAD_BUTTON_NORTH;
		const auto second = guide_first ? SDL_GAMEPAD_BUTTON_NORTH : SDL_GAMEPAD_BUTTON_GUIDE;
		Push(first, true);
		Push(second, true);
		EXPECT_FALSE(AnalogModeWasSwitched());
		Push(first, false);
		EXPECT_TRUE(MenuIsOpen());
		CloseMenu();
		Push(second, false);
		EXPECT_FALSE(AnalogModeWasSwitched());
	}

	Push(SDL_GAMEPAD_BUTTON_GUIDE, true);
	EXPECT_FALSE(AnalogModeWasSwitched());
	const auto guide = InputManager::ParseInputBindingKey(m_device + "/Guide");
	ASSERT_TRUE(guide);
	InputManager::ClearBindStateFromSource(*guide);
	Push(SDL_GAMEPAD_BUTTON_GUIDE, false);
	EXPECT_FALSE(AnalogModeWasSwitched()) << "clearing input is not a tap";
	Push(SDL_GAMEPAD_BUTTON_GUIDE, true);
	InputManager::OnInputDeviceDisconnected(*guide, m_device);
	Push(SDL_GAMEPAD_BUTTON_GUIDE, false);
	EXPECT_FALSE(AnalogModeWasSwitched()) << "ignore a late release after disconnect";
	Push(SDL_GAMEPAD_BUTTON_GUIDE, true);
	Push(SDL_GAMEPAD_BUTTON_GUIDE, false);
	EXPECT_TRUE(AnalogModeWasSwitched());
	Push(SDL_GAMEPAD_BUTTON_LEFT_STICK, true);
	EXPECT_FALSE(AnalogModeWasSwitched()) << "an independent binding still toggles immediately";
	Push(SDL_GAMEPAD_BUTTON_LEFT_STICK, false);
}

TEST_F(SDLControllerInAGame, GuideOrSelectWithTriangleOpensThePauseMenuOnce)
{
	for (const SDL_GamepadButton with : {SDL_GAMEPAD_BUTTON_GUIDE, SDL_GAMEPAD_BUTTON_BACK})
	{
		for (const bool triangle_first : {true, false})
		{
			SCOPED_TRACE(testing::Message() << SDL_GetGamepadStringForButton(with) << ", released first: " << !triangle_first);
			Push(with, true);
			Push(SDL_GAMEPAD_BUTTON_NORTH, true);
			EXPECT_TRUE(TheGameSees(PadDualshock2::Inputs::PAD_TRIANGLE)) << "the game sees the buttons too";
			EXPECT_EQ(TheGameSees(PadDualshock2::Inputs::PAD_SELECT), with == SDL_GAMEPAD_BUTTON_BACK);

			Push(triangle_first ? SDL_GAMEPAD_BUTTON_NORTH : with, false);
			EXPECT_TRUE(MenuIsOpen());
			CloseMenu();
			Push(triangle_first ? with : SDL_GAMEPAD_BUTTON_NORTH, false);
			EXPECT_FALSE(MenuIsOpen()) << "it opened again for the second button";
			EXPECT_EQ(HeldInTheGame(), std::vector<u32>());
			EXPECT_EQ(HeldInTheMenu(), std::vector<int>());
			EXPECT_FALSE(AnalogModeWasSwitched());
		}
	}
}

// The second button is let go when the menu is already there, and the player tries the buttons again in it.
TEST_F(SDLControllerInAGame, NothingStaysHeldWhileThePauseMenuIsOpen)
{
	for (const SDL_GamepadButton with : {SDL_GAMEPAD_BUTTON_GUIDE, SDL_GAMEPAD_BUTTON_BACK})
	{
		SCOPED_TRACE(SDL_GetGamepadStringForButton(with));
		for (int presses = 0; presses < 2; presses++)
		{
			Push(with, true);
			Push(SDL_GAMEPAD_BUTTON_NORTH, true);
			Push(SDL_GAMEPAD_BUTTON_NORTH, false);
			ASSERT_TRUE(MenuIsOpen());
			Push(with, false);
			EXPECT_TRUE(MenuIsOpen());
			EXPECT_EQ(HeldInTheGame(), std::vector<u32>());
			EXPECT_EQ(HeldInTheMenu(), std::vector<int>());
			EXPECT_FALSE(AnalogModeWasSwitched());
		}
		CloseMenu();
	}
}

TEST_F(SDLControllerInAGame, AutomaticMappingInBigPictureKeepsThePauseMenuInReach)
{
	const ScopedGuard restore = [] { StubHost::has_keyboard = false; };
	for (const bool keyboard : {false, true})
	{
		SCOPED_TRACE(keyboard);
		StubHost::has_keyboard = keyboard;
		VMManager::SetDefaultSettings(Base(), false, false, true, true, false);
		MapInBigPicture();
		EXPECT_EQ(Base().GetStringValue("Pad1", "Cross", ""), m_device + "/FaceSouth");
		EXPECT_EQ(OpensThePauseMenu(Base(), m_device + "/Guide & " + m_device + "/FaceNorth"), !keyboard);
		EXPECT_EQ(OpensThePauseMenu(Base(), m_device + "/Back & " + m_device + "/FaceNorth"), !keyboard);
		EXPECT_EQ(Base().ContainsValue("Pad1", "Analog"), keyboard);
		EXPECT_TRUE(OpensThePauseMenu(Base(), "Keyboard/Escape"));
	}
}

TEST_F(SDLControllerInAGame, GuideAloneAndTriangleAloneOpenNothing)
{
	for (const SDL_GamepadButton button : {SDL_GAMEPAD_BUTTON_GUIDE, SDL_GAMEPAD_BUTTON_BACK, SDL_GAMEPAD_BUTTON_NORTH})
	{
		SCOPED_TRACE(SDL_GetGamepadStringForButton(button));
		Push(button, true);
		Push(button, false);
		EXPECT_FALSE(MenuIsOpen());
		EXPECT_FALSE(AnalogModeWasSwitched());
	}
}
#endif

// The first start without a settings file. A controller that is there already is reported as connected too.
TEST(SDLSession, OnNewSettingsTheFirstControllerPlaysTheGame)
{
	MemorySettingsInterface si;
	VMManager::SetDefaultSettings(si, true, true, true, true, true);
	Pad::FirstPad pad;
	pad.SettingsMade(si);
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

namespace
{
	// The settings file from one start of the program to the next.
	class SDLFirstPadFile : public ::testing::Test
	{
	protected:
		void SetUp() override
		{
			m_path = Path::Combine(testing::TempDir(),
				std::string("sdl_first_pad_") + testing::UnitTest::GetInstance()->current_test_info()->name() + ".ini");
			INISettingsInterface si(m_path);
			VMManager::SetDefaultSettings(si, true, true, true, true, true);
			Pad::FirstPad pad;
			pad.SettingsMade(si);
			ASSERT_TRUE(si.Save());
		}

		void TearDown() override { FileSystem::DeleteFilePath(m_path.c_str()); }

		// A start that finds the file. `use` stands for what happens in it, and the program saves it.
		template <typename T>
		void Start(T use)
		{
			INISettingsInterface si(m_path);
			ASSERT_TRUE(si.Load());
			Pad::FirstPad pad;
			use(si, pad);
			ASSERT_TRUE(si.Save());
		}

		std::string m_path;
	};
} // namespace

// The wireless pad was asleep, or the program ended before it looked for one.
TEST_F(SDLFirstPadFile, TheFirstControllerIsMappedOnALaterStartToo)
{
	Start([](SettingsInterface& si, Pad::FirstPad& pad) { EXPECT_FALSE(pad.ControllerConnected(si, {})); });
	Start([](SettingsInterface& si, Pad::FirstPad& pad) {
		EXPECT_TRUE(pad.ControllerConnected(si, kPadWithGuide));
		EXPECT_EQ(si.GetStringValue("Pad1", "Cross", ""), "SDL-0/FaceSouth");
		EXPECT_TRUE(OpensThePauseMenu(si, kSelectAndTriangle));
	});
	// From then on the pad is the player's.
	Start([](SettingsInterface& si, Pad::FirstPad& pad) {
		EXPECT_FALSE(pad.ControllerConnected(si, kPadWithGuide));
		Pad::SetDefaultControllerConfig(si);
	});
	Start([](SettingsInterface& si, Pad::FirstPad& pad) {
		EXPECT_FALSE(pad.ControllerConnected(si, kPadWithGuide));
		EXPECT_NE(si.GetStringValue("Pad1", "Cross", ""), "SDL-0/FaceSouth");
	});
}

// By the player in Big Picture or Qt, by a script, or by hand.
TEST_F(SDLFirstPadFile, AFirstPadThatSomebodyHasSetUpIsLeftAlone)
{
	const std::pair<const char*, void (*)(SettingsInterface&)> changes[] = {
		{"another key", [](SettingsInterface& si) { si.SetStringValue("Pad1", "Cross", "Keyboard/Z"); }},
		{"a second key", [](SettingsInterface& si) { si.AddToStringList("Pad1", "Cross", "Keyboard/Z"); }},
		{"a joystick", [](SettingsInterface& si) { si.SetStringValue("Pad1", "Triangle", "SDL-0/JoyButton3 & SDL-0/Back"); }},
		{"one button cleared", [](SettingsInterface& si) { si.DeleteValue("Pad1", "Cross"); }},
		{"all buttons cleared", [](SettingsInterface& si) { Pad::ClearPortBindings(si, 0); }},
		{"a macro", [](SettingsInterface& si) { si.SetStringValue("Pad1", "Macro1", "SDL-0/Back"); }},
		{"another pad", [](SettingsInterface& si) { si.SetStringValue("Pad1", "Type", "Guitar"); }},
	};
	for (const auto& [what, change] : changes)
	{
		SCOPED_TRACE(what);
		TearDown();
		SetUp();
		Start([&](SettingsInterface& si, Pad::FirstPad&) { change(si); });
		Start([](SettingsInterface& si, Pad::FirstPad& pad) {
			const auto before = si.GetKeyValueList("Pad1");
			EXPECT_FALSE(pad.ControllerConnected(si, kPadWithGuide));
			EXPECT_EQ(si.GetKeyValueList("Pad1"), before);
			EXPECT_FALSE(OpensThePauseMenu(si, kSelectAndTriangle));
		});
	}
}

// They say nothing about the buttons.
TEST_F(SDLFirstPadFile, OtherSettingsOfTheFirstPadStay)
{
	Start([](SettingsInterface& si, Pad::FirstPad&) { si.SetFloatValue("Pad1", "Deadzone", 0.5f); });
	Start([](SettingsInterface& si, Pad::FirstPad& pad) {
		EXPECT_TRUE(pad.ControllerConnected(si, kPadWithGuide));
		EXPECT_EQ(si.GetFloatValue("Pad1", "Deadzone", 0.0f), 0.5f);
	});
}

// Nothing was mapped, and the buttons are still the default ones.
TEST_F(SDLFirstPadFile, AResetWithoutAControllerGoesOnWaitingForOne)
{
	Start([](SettingsInterface& si, Pad::FirstPad&) { SDLFrontend::ResetSettings(si, false, true, true, true, true); });
	Start([](SettingsInterface& si, Pad::FirstPad& pad) {
		EXPECT_TRUE(pad.ControllerConnected(si, kPadWithGuide));
		EXPECT_EQ(si.GetStringValue("Pad1", "Cross", ""), "SDL-0/FaceSouth");
	});
}

// SDL calls a device without a known layout a joystick. It may be connected before the controller.
TEST(SDLSession, AControllerOfUnknownLayoutLeavesNewSettingsToTheNextOne)
{
	MemorySettingsInterface si;
	VMManager::SetDefaultSettings(si, true, true, true, true, true);
	const std::string key = si.GetStringValue("Pad1", "Cross", "");
	Pad::FirstPad pad;
	pad.SettingsMade(si);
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
	Pad::FirstPad pad;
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
	Pad::FirstPad pad;
	pad.SettingsMade(si);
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
