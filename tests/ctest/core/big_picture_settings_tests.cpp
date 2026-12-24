// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Big Picture's settings rows (ImGui/FullscreenUI_Settings.cpp) in a real ImGui context with no renderer: a test
// presses a row, picks an answer in the dialog it opens, and looks at what the settings hold afterwards.

#include <gtest/gtest.h>

#include "Achievements.h"
#include "CDVD/CDVDcommon.h"
#include "Catalog/CoverAutoDownload.h"
#include "Catalog/DriverPacks.h"
#include "Catalog/Fetch.h"
#include "Config.h"
#include "GS/GS.h"
#include "GS/Renderers/Common/GSDevice.h"
#include "GS/Renderers/Common/GSTexture.h"
#include "GameList.h"
#include "Host.h"
#include "INISettingsInterface.h"
#include "ImGui/FullscreenUI_Internal.h"
#include "ImGui/ImGuiFullscreen.h"
#include "Patch.h"
#include "StubHostTasks.h"
#include "VMManager.h"
#include "storage_out.h"

#include "common/FileSystem.h"
#include "common/Path.h"
#include "common/ScopedGuard.h"

#include "IconsFontAwesome.h"
#include "IconsPromptFont.h"
#include "imgui.h"
#include "imgui_internal.h"

#include "fmt/format.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <functional>
#include <future>
#include <memory>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

#ifndef _WIN32
#include <sys/stat.h>
#endif

using namespace std::chrono_literals;
using namespace FullscreenUI;

namespace
{
	using Page = std::function<void()>;

	class BigPictureSettings : public ::testing::Test
	{
	protected:
		void SetUp() override
		{
			m_context = ImGui::CreateContext();
			ImGuiIO& io = ImGui::GetIO();
			io.IniFilename = nullptr;
			io.DisplaySize = ImVec2(1280.0f, 8000.0f); // room for every row of the longest page
			io.DeltaTime = 1.0f / 60.0f;
			io.BackendFlags |= ImGuiBackendFlags_HasGamepad | ImGuiBackendFlags_RendererHasTextures;

			ImFont* font = io.Fonts->AddFontDefault();
			ImGuiFullscreen::g_standard_font = {font, 14.0f};
			g_medium_font = {font, 14.0f};
			g_large_font = {font, 22.0f};
			ImGuiFullscreen::SetTheme("Dark");
			ImGuiFullscreen::UpdateLayoutScale();

			m_dir = Path::Combine(testing::TempDir(),
				std::string("big_picture_settings_") + testing::UnitTest::GetInstance()->current_test_info()->name());
			std::error_code ec;
			std::filesystem::remove_all(m_dir, ec);
			ASSERT_TRUE(FileSystem::CreateDirectoryPath(m_dir.c_str(), true));
			// The file selector returns real paths, and the temporary folder is behind a symbolic link on macOS.
			m_dir = Path::RealPath(m_dir);
			m_old_data_root = std::exchange(EmuFolders::DataRoot, m_dir);
			m_old_game_settings = std::exchange(EmuFolders::GameSettings, m_dir);
			m_old_working_directory = FileSystem::GetWorkingDirectory();
			ASSERT_TRUE(FileSystem::SetWorkingDirectory(m_dir.c_str())); // where the file selector opens

			Base().Clear();
			s_settings_changed = false;
		}

		void TearDown() override
		{
			ImGuiFullscreen::Shutdown(true);
			ImGuiFullscreen::ClearToast();
			ImGui::DestroyContext(m_context);
			ImGuiFullscreen::g_standard_font = {};
			g_medium_font = {};
			g_large_font = {};

			s_game_settings_interface.reset();
			s_game_settings_entry.reset();
			s_game_settings_serial.clear();
			s_game_settings_crc = 0;
			s_game_settings_changed = false;
			s_settings_changed = false;
			s_current_main_window = MainWindowType::None;
			StubHost::TakeCpuThreadTasks();
			StubHost::ClearTranslations();
			Base().Clear();

			FileSystem::SetWorkingDirectory(m_old_working_directory.c_str());
			EmuFolders::DataRoot = m_old_data_root;
			EmuFolders::GameSettings = m_old_game_settings;
			std::error_code ec;
			std::filesystem::remove_all(m_dir, ec);
		}

		static SettingsInterface& Base() { return StubHost::BaseSettings(); }

		// One frame of Big Picture: `page`, drawn with the settings lock held as DrawSettingsWindow holds it, then the
		// open dialog, drawn without.
		static void Frame(const Page& page = {})
		{
			ImGui::NewFrame();
			ImGuiFullscreen::BeginLayout();
			if (page)
			{
				ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
				ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
				ImGui::Begin("page", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove);
				auto lock = Host::GetSettingsLock();
				page();
				lock.unlock();
				ImGui::End();
			}
			ImGuiFullscreen::EndLayout();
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
		}

		static ImGuiWindow* PageWindow() { return ImGui::FindWindowByName("page"); }

		static void PressId(const Page& page, ImGuiID id)
		{
			ImGui::ActivateItemByID(id);
			Frame(page);
			Frame(page);
		}

		// Presses the row of `page` with this title, icon included.
		static void Press(const Page& page, const char* title)
		{
			Frame(page);
			PressId(page, PageWindow()->GetID(title));
		}

		// The same for a row drawn inside ImGui::PushID(scope).
		static void Press(const Page& page, int scope, const char* title)
		{
			Frame(page);
			PressId(page, IdIn(scope, title));
		}

		static ImGuiID IdIn(int scope, const char* title) { return ImHashStr(title, 0, PageWindow()->GetID(scope)); }

		// The rows of `page` that can be pressed, from the top down, as the mouse finds them.
		static std::vector<ImGuiID> Rows(const Page& page)
		{
			std::vector<ImGuiID> rows;
			ImGuiIO& io = ImGui::GetIO();
			for (float y = 8.0f; y < io.DisplaySize.y; y += 16.0f)
			{
				io.AddMousePosEvent(io.DisplaySize.x * 0.5f, y);
				Frame(page);
				const ImGuiID id = ImGui::GetCurrentContext()->HoveredId;
				if (id != 0 && (rows.empty() || rows.back() != id))
					rows.push_back(id);
			}
			io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
			Frame(page);
			return rows;
		}

		static ImGuiWindow* DialogWindow()
		{
			const auto& popups = ImGui::GetCurrentContext()->OpenPopupStack;
			return popups.empty() ? nullptr : popups.back().Window;
		}

		// Asks for this answer of the open dialog. The next frame takes it.
		static void Choose(const char* answer)
		{
			Frame();
			Frame();
			ASSERT_NE(DialogWindow(), nullptr) << "no dialog to answer " << answer;
			ImGui::ActivateItemByID(DialogWindow()->GetID(answer));
		}

		static void Pick(const char* answer)
		{
			Choose(answer);
			Frame();
		}

		// What the open dialog says, as one line.
		static std::string DialogText()
		{
			Frame();
			ImGuiContext& context = *ImGui::GetCurrentContext();
			Frame([&context] {
				ImGui::LogToBuffer();
				context.LogWindow = nullptr; // or it ends with the page
			});
			std::string text = context.LogBuffer.c_str();
			ImGui::LogFinish();
			std::replace(text.begin(), text.end(), '\n', ' ');
			return text;
		}

		// Draws the next frame while another thread has the settings, and says whether the dialog waited for them.
		static bool TheDialogWaitsForTheSettings()
		{
			std::unique_lock settings = Host::GetSettingsLock();
			std::future<void> frame = std::async(std::launch::async, [] { Frame(); });
			const bool waited = (frame.wait_for(100ms) == std::future_status::timeout);
			settings.unlock();
			frame.get();
			return waited;
		}

		static bool SettingsWereChanged() { return s_settings_changed.exchange(false); }

		// Runs what a press posted for the CPU thread, and says whether that sent something on to the thread that draws.
		static bool RunTheHostsTaskAndSeeAMessage()
		{
			std::vector<StubHost::CpuThreadTask> tasks = StubHost::TakeCpuThreadTasks();
			EXPECT_EQ(tasks.size(), 1u);
			// From a thread that is not the CPU thread, the call for the GS thread is posted, where it can be seen.
			VMManager::Internal::SetCPUThreadForTests(true);
			for (StubHost::CpuThreadTask& task : tasks)
				std::async(std::launch::async, task.function).get();
			VMManager::Internal::SetCPUThreadForTests(false);
			return StubHost::TakeCpuThreadTasks().size() == 1;
		}

		static bool AMessageIsShown()
		{
			std::this_thread::sleep_for(100ms); // it fades in
			Frame();
			return !ImGui::GetForegroundDrawList()->VtxBuffer.empty();
		}

		std::string m_dir;

	private:
		ImGuiContext* m_context = nullptr;
		std::string m_old_data_root, m_old_game_settings, m_old_working_directory;
	};

	std::vector<std::pair<std::string, std::string>> Devices()
	{
		return {{"mic0", "First Microphone"}, {"mic1", "Second Microphone"}};
	}

	constexpr const char* kNames[] = {"One", "Two"};
	constexpr const char* kValues[] = {"one", "two"};
	constexpr float kFloats[] = {1.0f, 2.0f};
} // namespace

// ------------------------------------------------------------------ a dialog outlives the frame that opened it

// A USB device's rows are drawn with a section and a key made for that frame.
TEST_F(BigPictureSettings, AChoiceIsSavedUnderTheNameTheRowHadWhenItWasPressed)
{
	struct Widget
	{
		const char* what;
		const char* answer;
		const char* saved;
		std::function<void(const char* section, const char* key)> draw;
	};
	const Widget widgets[] = {
		{"int list", "Two", "1",
			[](const char* section, const char* key) {
				DrawIntListSetting(&Base(), "Row", nullptr, section, key, 0, kNames, std::size(kNames), true);
			}},
		{"string list", "Two", "two",
			[](const char* section, const char* key) {
				DrawStringListSetting(&Base(), "Row", nullptr, section, key, "one", kNames, kValues, std::size(kNames), true);
			}},
		{"device list", "Second Microphone", "mic1",
			[](const char* section, const char* key) { DrawStringListSetting(&Base(), "Row", nullptr, section, key, "", &Devices); }},
		{"float list", "Two", "2.000000",
			[](const char* section, const char* key) {
				DrawFloatListSetting(&Base(), "Row", nullptr, section, key, 1.0f, kNames, kFloats, std::size(kNames), true);
			}},
	};

	for (const Widget& widget : widgets)
	{
		SCOPED_TRACE(widget.what);
		Base().Clear();
		char section[] = "USB1";
		char key[] = "headset_input_device_name";
		Press([&] { widget.draw(section, key); }, "Row");
		std::memset(section, 'x', std::strlen(section));
		std::memset(key, 'x', std::strlen(key));
		Pick(widget.answer);

		EXPECT_EQ(Base().GetStringValue("USB1", "headset_input_device_name"), widget.saved);
		EXPECT_FALSE(Base().ContainsValue("xxxx", "xxxxxxxxxxxxxxxxxxxxxxxxx"));
		EXPECT_TRUE(SettingsWereChanged());
	}
}

TEST_F(BigPictureSettings, AnAddressIsSavedUnderTheNameTheRowHadWhenItWasPressed)
{
	char section[] = "DEV9/Eth";
	char key[] = "PS2IP";
	Press([&] { DrawIPAddressSetting(&Base(), "Row", nullptr, section, key, "192.168.1.7"); }, "Row");
	std::memset(section, 'x', std::strlen(section));
	std::memset(key, 'x', std::strlen(key));
	Frame();
	Frame();

	ImGui::GetIO().AddKeyAnalogEvent(ImGuiKey_GamepadStart, true, 1.0f); // OK
	EXPECT_TRUE(TheDialogWaitsForTheSettings());
	EXPECT_EQ(Base().GetStringValue("DEV9/Eth", "PS2IP"), "192.168.1.7");
	EXPECT_TRUE(SettingsWereChanged());
}

// ------------------------------------------------------------------ names in the settings file are not translated

TEST_F(BigPictureSettings, TheTextureFolderIsSavedWhereItIsReadInEveryLanguage)
{
	StubHost::SetTranslation("FullscreenUI", "Folders", "Ordner");
	// A hardware renderer without a list of adapters to ask for on this system.
	Base().SetIntValue("EmuCore/GS", "Renderer", static_cast<int>(GSRendererType::DX12));

	Press([] { DrawGraphicsSettingsPage(&Base(), false); }, ICON_FA_FOLDER_OPEN " Search Directory");
	Pick(ICON_FA_FOLDER_PLUS " <Use This Directory>");

	EXPECT_TRUE(Base().ContainsValue("Folders", "Textures"));
	EXPECT_FALSE(Base().ContainsValue("Ordner", "Textures"));
}

TEST_F(BigPictureSettings, APadSettingIsSavedWhereItIsReadInEveryLanguage)
{
	StubHost::SetTranslation("Pad", "InvertL", "Links umkehren");

	Press(&DrawControllerSettingsPage, 0, ICON_FA_GEAR " Invert Left Stick");
	Pick("Invert Left/Right");

	EXPECT_EQ(Base().GetStringValue("Pad1", "InvertL"), "1");
	EXPECT_FALSE(Base().ContainsValue("Pad1", "Links umkehren"));
}

// ------------------------------------------------------------------ macros

TEST_F(BigPictureSettings, AMacrosButtonsCanBePickedInEveryLanguage)
{
	StubHost::SetTranslation("Pad", "D-Pad Up", "Steuerkreuz hoch"); // saved as Up
	Base().SetStringValue("Pad1", "Macro1Binds", "Circle");

	const Page page = &DrawControllerSettingsPage;
	Press(page, 0, ICON_PF_EMPTY_KEYCAP " Macro Button 1");
	const std::vector<ImGuiID> rows = Rows(page);
	const auto heading = std::find(rows.begin(), rows.end(), IdIn(0, ICON_PF_EMPTY_KEYCAP " Macro Button 1"));
	ASSERT_LT(heading + 2, rows.end());
	PressId(page, heading[2]); // under the heading: Trigger, then Buttons

	Pick(ICON_FA_SQUARE " Steuerkreuz hoch");
	EXPECT_EQ(Base().GetStringValue("Pad1", "Macro1Binds"), "Circle & Up");
	Pick(ICON_FA_SQUARE_CHECK " Circle");
	EXPECT_EQ(Base().GetStringValue("Pad1", "Macro1Binds"), "Up");
	Pick(ICON_FA_SQUARE_CHECK " Steuerkreuz hoch");
	EXPECT_FALSE(Base().ContainsValue("Pad1", "Macro1Binds"));

	Press(page, 0, ICON_PF_EMPTY_KEYCAP " Macro Button 1"); // the page remembers which are unfolded
}

TEST_F(BigPictureSettings, AMacroMadeForAnotherPadTypeCanBeShown)
{
	Base().SetStringValue("Pad1", "Type", "Guitar");
	Base().SetStringValue("Pad1", "Macro2Binds", "Cross & Up"); // a guitar has no Cross

	const Page page = &DrawControllerSettingsPage;
	Press(page, 0, ICON_PF_EMPTY_KEYCAP " Macro Button 2");
	Press(page, 0, ICON_PF_EMPTY_KEYCAP " Macro Button 2");
	EXPECT_EQ(Base().GetStringValue("Pad1", "Macro2Binds"), "Cross & Up");
}

// ------------------------------------------------------------------ dialogs that change the settings

// The host does it, on the thread that reads the controllers, and saves and applies the result.
TEST_F(BigPictureSettings, TheHostResetsTheSettings)
{
	StubHost::resets_settings = true;
	const ScopedGuard restore = [] { StubHost::resets_settings = false; };
	const float default_scale = Pcsx2Config::GSOptions().UpscaleMultiplier;

	for (const bool controllers : {false, true})
	{
		SCOPED_TRACE(controllers);
		Base().SetStringValue("Pad1", "Cross", "Keyboard/Q");
		Base().SetStringValue("Hotkeys", "OpenPauseMenu", "Keyboard/Q");
		Base().SetFloatValue("EmuCore/GS", "upscale_multiplier", 4.0f);
		controllers ? ResetControllerSettings() : DoResetSettings();
		Pick(ICON_FA_CHECK " Yes");
		EXPECT_TRUE(RunTheHostsTaskAndSeeAMessage());

		EXPECT_EQ(Base().GetStringValue("Pad1", "Cross") != "Keyboard/Q", controllers);
		EXPECT_EQ(Base().GetStringValue("Hotkeys", "OpenPauseMenu") != "Keyboard/Q", controllers);
		EXPECT_EQ(Base().GetFloatValue("EmuCore/GS", "upscale_multiplier", 0.0f), controllers ? 4.0f : default_scale);
	}
}

// The default bindings are keys of a keyboard. The SDL frontend has none: it keeps the player's hotkeys, and maps the first
// controller it knows or keeps the buttons.
TEST_F(BigPictureSettings, TheQuestionBeforeAControllerResetSaysWhatIsLost)
{
	const ScopedGuard restore = [] { StubHost::has_keyboard = false; };
	for (const bool keyboard : {false, true})
	{
		SCOPED_TRACE(keyboard);
		StubHost::has_keyboard = keyboard;
		ResetControllerSettings();
		const std::string text = DialogText();
		EXPECT_NE(text.find("All shared bindings and configuration will be lost"), std::string::npos) << text;
		EXPECT_EQ(text.find("your hotkeys and input profiles will remain") != std::string::npos, !keyboard) << text;
		EXPECT_EQ(text.find("controller with a known layout is mapped to port 1") != std::string::npos, !keyboard) << text;
		EXPECT_EQ(text.find("If there is none, every controller port keeps its type and buttons") != std::string::npos, !keyboard) << text;
		EXPECT_EQ(text.find("your input profiles will remain") != std::string::npos, keyboard) << text;
		Pick(ICON_FA_XMARK " No");
		EXPECT_TRUE(StubHost::TakeCpuThreadTasks().empty());
	}
}

TEST_F(BigPictureSettings, NoMessageSaysThatAHostThatRefusesHasResetTheSettings)
{
	for (const bool controllers : {false, true})
	{
		SCOPED_TRACE(controllers);
		controllers ? ResetControllerSettings() : DoResetSettings();
		Pick(ICON_FA_CHECK " Yes");
		EXPECT_FALSE(AMessageIsShown());
		EXPECT_FALSE(RunTheHostsTaskAndSeeAMessage());
		ImGuiFullscreen::ClearToast();
	}
}

TEST_F(BigPictureSettings, AnAchievementSoundIsPickedAndPutBackUnderTheSettingsLock)
{
	const std::string sound = Path::Combine(m_dir, "ding.wav");
	ASSERT_TRUE(FileSystem::WriteBinaryFile(sound.c_str(), "RIFF", 4));
	const Page page = &DrawAchievementsSettingsPage;

	Press(page, ICON_FA_MUSIC " Notification Sound");
	Pick(ICON_FA_FILE " Select File");
	Choose(ICON_FA_FILE " ding.wav");
	EXPECT_TRUE(TheDialogWaitsForTheSettings());
	EXPECT_EQ(Base().GetStringValue("Achievements", "InfoSoundName"), sound);
	EXPECT_TRUE(SettingsWereChanged());

	Press(page, ICON_FA_MUSIC " Notification Sound");
	Choose(ICON_FA_ROTATE_RIGHT " Reset to Default");
	EXPECT_TRUE(TheDialogWaitsForTheSettings());
	EXPECT_FALSE(Base().ContainsValue("Achievements", "InfoSoundName"));
	EXPECT_TRUE(SettingsWereChanged());
}

// ------------------------------------------------------------------ rows show and switch what the emulator uses

TEST_F(BigPictureSettings, TheVuOverflowHackCanBeSwitched)
{
	const Page page = &DrawGameFixesSettingsPage;
	Press(page, ICON_FA_WAVE_SQUARE " VU Overflow Hack");
	EXPECT_TRUE(Base().GetBoolValue("EmuCore/Gamefixes", "VUOverflowHack", false));
	Press(page, ICON_FA_WAVE_SQUARE " VU Overflow Hack");
	EXPECT_FALSE(Base().GetBoolValue("EmuCore/Gamefixes", "VUOverflowHack", true));
}

TEST_F(BigPictureSettings, TheOutputLatencyIsOfferedOnlyWhereItIsUsed)
{
	const Page page = &DrawAudioSettingsPage;
	Base().SetBoolValue("SPU2/Output", "OutputLatencyMinimal", true);
	Press(page, ICON_FA_STOPWATCH_20 " Output Latency");
	EXPECT_EQ(DialogWindow(), nullptr) << "the row is there although the latency is not used";

	Base().SetBoolValue("SPU2/Output", "OutputLatencyMinimal", false);
	Press(page, ICON_FA_STOPWATCH_20 " Output Latency");
	EXPECT_NE(DialogWindow(), nullptr);
}

TEST_F(BigPictureSettings, ANumberBoxStartsFromADefaultThatIsNotWhole)
{
	const Page page = [] { DrawFloatSpinBoxSetting(&Base(), "Row", "", "Test", "Scale", 1.33f, 0.01f, 2.0f, 0.01f, 100.0f, "%.0f%%"); };
	Press(page, "Row");
	PressId(page, DialogWindow()->GetID(ICON_FA_CHEVRON_UP));
	EXPECT_FLOAT_EQ(Base().GetFloatValue("Test", "Scale", 0.0f), 1.34f);
}

TEST_F(BigPictureSettings, TheTextureStatusRowStartsFromTheEmulatorsDefault)
{
	Press(&DrawOSDSettingsPage, ICON_FA_IMAGES " Show Texture Replacement Status");
	EXPECT_EQ(Base().GetBoolValue("EmuCore/GS", "OsdShowTextureReplacements", false),
		!Pcsx2Config::GSOptions().OsdShowTextureReplacements)
		<< "the first press has to change what the player sees";
}

// Rows with one ImGui ID share their focus and the pop-up they open.
TEST_F(BigPictureSettings, EveryAchievementsRowHasItsOwnId)
{
	Base().SetBoolValue("Achievements", "Enabled", true); // the rest of the page is greyed out without it
	std::vector<ImGuiID> rows = Rows(&DrawAchievementsSettingsPage);
	EXPECT_GT(rows.size(), 10u);
	std::sort(rows.begin(), rows.end());
	EXPECT_EQ(std::adjacent_find(rows.begin(), rows.end()), rows.end());
}

// ------------------------------------------------------------------ the file of a game's own settings

TEST_F(BigPictureSettings, AGamesOldSettingsFileIsTheOneThatIsEdited)
{
	const std::string named = VMManager::GetGameSettingsPath("SLUS-99901", 0x1234abcd);
	const std::string old = VMManager::GetGameSettingsPath({}, 0x1234abcd);
	ASSERT_TRUE(FileSystem::WriteStringToFile(old.c_str(), "[EmuCore]\nEnableCheats = true\n"));

	SwitchToGameSettings("SLUS-99901", 0x1234abcd);
	EXPECT_EQ(s_game_settings_interface->GetFileName(), old);
	EXPECT_TRUE(s_game_settings_interface->GetBoolValue("EmuCore", "EnableCheats", false));

	// With both, the game reads the one with its serial.
	ASSERT_TRUE(FileSystem::WriteStringToFile(named.c_str(), "[EmuCore]\nEnableCheats = false\n"));
	SwitchToGameSettings("SLUS-99901", 0x1234abcd);
	EXPECT_EQ(s_game_settings_interface->GetFileName(), named);

	// With neither, a new one gets the serial. No game has CRC 0, so nor is 00000000.ini any game's file.
	SwitchToGameSettings("SLUS-99902", 0x1234abce);
	EXPECT_EQ(s_game_settings_interface->GetFileName(), VMManager::GetGameSettingsPath("SLUS-99902", 0x1234abce));
	ASSERT_TRUE(FileSystem::WriteStringToFile(VMManager::GetGameSettingsPath({}, 0).c_str(), "[EmuCore]\nEnableCheats = true\n"));
	SwitchToGameSettings("NM00001", 0);
	EXPECT_EQ(s_game_settings_interface->GetFileName(), VMManager::GetGameSettingsPath("NM00001", 0));
}

// The VU1 and IOP thread rows read a key each that older versions did not have. Those wrote true or false to another.
TEST_F(BigPictureSettings, AGamesOldThreadSettingsAreShownInTheirRows)
{
	const std::string path = VMManager::GetGameSettingsPath("SLUS-99901", 0x1234abcd);
	ASSERT_TRUE(FileSystem::WriteStringToFile(path.c_str(),
		"[EmuCore]\nEnableCheats = true\n[EmuCore/Speedhacks]\nvuThread = false\niopThread = true\n"));
	SwitchToGameSettings("SLUS-99901", 0x1234abcd);

	constexpr const char* section = "EmuCore/Speedhacks";
	const auto expect = [](const SettingsInterface& si, const char* where) {
		EXPECT_EQ(si.GetIntValue(section, "VU1ThreadChoice", -1), static_cast<int>(ThreadSetting::Off)) << where;
		EXPECT_EQ(si.GetIntValue(section, "IOPThreadChoice", -1), static_cast<int>(ThreadSetting::On)) << where;
		EXPECT_FALSE(si.ContainsValue(section, "vuThread")) << where;
		EXPECT_TRUE(si.GetBoolValue("EmuCore", "EnableCheats", false)) << where;
	};
	const auto expect_file = [&](const char* where) {
		INISettingsInterface file(path);
		ASSERT_TRUE(file.Load());
		expect(file, where);
	};
	expect(*s_game_settings_interface, "on the pages");
	expect_file("in the file");

	// A change of another setting takes none of it back.
	s_game_settings_interface->SetBoolValue("EmuCore", "EnableWideScreenPatches", true);
	SaveGameSettings();
	expect(*s_game_settings_interface, "on the pages after a change");
	expect_file("in the file after a change");
}

// Each renderer has its own adapters, and the highest resolution on offer is the chosen adapter's.
TEST_F(BigPictureSettings, TheGraphicsPageListsTheAdaptersOfTheChosenRenderer)
{
	const auto names = [](const std::vector<GSAdapterInfo>& adapters) {
		std::vector<std::string> ret;
		for (const GSAdapterInfo& adapter : adapters)
			ret.push_back(adapter.name);
		return ret;
	};
	GSRendererType chosen = GSRendererType::VK;
	std::vector<std::string> expected = names(GSGetAdapterInfo(chosen));
	if (expected.empty())
	{
		chosen = GSRendererType::OGL;
		expected = names(GSGetAdapterInfo(chosen));
	}
	if (expected.empty())
		GTEST_SKIP() << "neither Vulkan nor OpenGL here";

	const GSRendererType old_renderer = std::exchange(GSConfig.Renderer, GSRendererType::SW); // the one that runs
	const ScopedGuard restore = [old_renderer] { GSConfig.Renderer = old_renderer; };
	Base().SetIntValue("EmuCore/GS", "Renderer", static_cast<int>(chosen));
	const Page page = [] { DrawGraphicsSettingsPage(GetEditingSettingsInterface(), false); };
	for (const char* when : {"at first", "opened again"})
	{
		SwitchToSettings();
		Frame(page);
		EXPECT_EQ(names(s_graphics_adapter_list_cache), expected) << when;
	}

	// The settings of a game open without those of the emulator.
	const auto fonts = std::tuple(ImGuiFullscreen::g_standard_font, g_medium_font, g_large_font);
	FullscreenUI::Shutdown(true);
	std::tie(ImGuiFullscreen::g_standard_font, g_medium_font, g_large_font) = fonts;
	SwitchToGameSettings("SLUS-99901", 0x1234abcd);
	Frame(page);
	EXPECT_EQ(names(s_graphics_adapter_list_cache), expected) << "after Big Picture was closed";
}

// Auto-tune, the thread placement and Qt's volume control write the same file while the page is open.
class BigPictureOpenGameSettings : public BigPictureSettings
{
protected:
	static constexpr const char* SERIAL = "SLUS-99901";
	static constexpr u32 CRC = 0x1234abcd;
	static constexpr const char* OVERFLOW_HACK = ICON_FA_WAVE_SQUARE " VU Overflow Hack";

	void SetUp() override
	{
		BigPictureSettings::SetUp();
		m_file = VMManager::GetGameSettingsPath(SERIAL, CRC);
		ASSERT_TRUE(FileSystem::WriteStringToFile(m_file.c_str(),
			"[EmuCore]\nEnableCheats = true\n[EmuCore/GS]\nupscale_multiplier = 3\n[Patches]\nEnable = 60 FPS\nEnable = Widescreen\n"));
		SwitchToGameSettings(SERIAL, CRC);
	}

	void SomeoneElse(const std::function<void(INISettingsInterface&)>& edit)
	{
		INISettingsInterface file(m_file);
		ASSERT_TRUE(file.Load());
		edit(file);
		ASSERT_TRUE(file.Save());
	}

	void AutoTuneStores()
	{
		SomeoneElse([](INISettingsInterface& file) {
			file.SetFloatValue("EmuCore/GS", "upscale_multiplier", 2.0f);
			file.SetStringValue("AutoTune", "Change.0", "resolution");
		});
	}

	void ExpectWhatAutoTuneStored() const
	{
		INISettingsInterface file(m_file);
		ASSERT_TRUE(file.Load());
		EXPECT_EQ(file.GetFloatValue("EmuCore/GS", "upscale_multiplier", 0.0f), 2.0f);
		EXPECT_EQ(file.GetStringValue("AutoTune", "Change.0"), "resolution");
	}

	static void TakeOutEverySetting()
	{
		s_game_settings_interface->DeleteValue("EmuCore", "EnableCheats");
		s_game_settings_interface->DeleteValue("EmuCore/GS", "upscale_multiplier");
		s_game_settings_interface->DeleteValue("Patches", "Enable");
		SetSettingsChanged(s_game_settings_interface.get());
	}

	// The data folder is the card, and the settings of the games are in a folder on it, as they are for the player.
	void UseAFolderOnACard()
	{
		EmuFolders::GameSettings = Path::Combine(EmuFolders::DataRoot, "gamesettings");
		ASSERT_TRUE(FileSystem::CreateDirectoryPath(EmuFolders::GameSettings.c_str(), false));
		m_file = VMManager::GetGameSettingsPath(SERIAL, CRC);
	}

	// What happens at the end of a frame in which a row was pressed.
	static void EndOfFrame()
	{
		ASSERT_TRUE(s_game_settings_changed.exchange(false));
		SaveGameSettings();
	}

	std::string m_file;
};

TEST_F(BigPictureOpenGameSettings, AChangeKeepsWhatAutoTuneStoredMeanwhile)
{
	AutoTuneStores();
	Press(&DrawGameFixesSettingsPage, OVERFLOW_HACK);
	EndOfFrame();

	ExpectWhatAutoTuneStored();
	INISettingsInterface file(m_file);
	ASSERT_TRUE(file.Load());
	EXPECT_TRUE(file.ContainsValue("EmuCore/Gamefixes", "VUOverflowHack"));
	EXPECT_TRUE(file.GetBoolValue("EmuCore", "EnableCheats", false));
	EXPECT_EQ(file.GetStringList("Patches", "Enable"), (std::vector<std::string>{"60 FPS", "Widescreen"}));

	// The page goes on from what the file holds, also for the changes after this one.
	EXPECT_EQ(s_game_settings_interface->GetFloatValue("EmuCore/GS", "upscale_multiplier", 0.0f), 2.0f);
	SomeoneElse([](INISettingsInterface& other) { other.DeleteValue("AutoTune", "Change.0"); });
	Press(&DrawGameFixesSettingsPage, OVERFLOW_HACK);
	EndOfFrame();
	ASSERT_TRUE(file.Reload());
	EXPECT_FALSE(file.ContainsValue("AutoTune", "Change.0"));
	EXPECT_EQ(file.GetFloatValue("EmuCore/GS", "upscale_multiplier", 0.0f), 2.0f);
}

TEST_F(BigPictureOpenGameSettings, WhatThePlayerChoseWinsOverWhatAutoTuneStored)
{
	AutoTuneStores();
	s_game_settings_interface->SetFloatValue("EmuCore/GS", "upscale_multiplier", 4.0f);
	s_game_settings_interface->DeleteValue("EmuCore", "EnableCheats");
	s_game_settings_interface->RemoveFromStringList("Patches", "Enable", "60 FPS");
	SetSettingsChanged(s_game_settings_interface.get());
	EndOfFrame();

	INISettingsInterface file(m_file);
	ASSERT_TRUE(file.Load());
	EXPECT_EQ(file.GetFloatValue("EmuCore/GS", "upscale_multiplier", 0.0f), 4.0f);
	EXPECT_FALSE(file.ContainsValue("EmuCore", "EnableCheats"));
	EXPECT_EQ(file.GetStringList("Patches", "Enable"), std::vector<std::string>{"Widescreen"});
	EXPECT_EQ(file.GetStringValue("AutoTune", "Change.0"), "resolution");
}

TEST_F(BigPictureOpenGameSettings, TakingOutTheLastSettingKeepsWhatAutoTuneStoredMeanwhile)
{
	AutoTuneStores();
	TakeOutEverySetting();
	EndOfFrame();

	INISettingsInterface file(m_file);
	ASSERT_TRUE(file.Load());
	EXPECT_EQ(file.GetStringValue("AutoTune", "Change.0"), "resolution");
	EXPECT_FALSE(file.ContainsValue("EmuCore", "EnableCheats"));
}

TEST_F(BigPictureOpenGameSettings, ClosingThePageWritesNothing)
{
	TakeOutEverySetting();
	EndOfFrame();
	ASSERT_FALSE(FileSystem::FileExists(m_file.c_str())) << "no setting is left, so the file goes";

	ASSERT_TRUE(FileSystem::WriteStringToFile(m_file.c_str(), "[EmuCore]\n"));
	AutoTuneStores();
	SwitchToSettings();
	ExpectWhatAutoTuneStored();
}

TEST_F(BigPictureOpenGameSettings, ClearingTheSettingsTakesOutWhatAutoTuneStoredMeanwhile)
{
	AutoTuneStores();
	DoClearGameSettings();
	EndOfFrame();
	INISettingsInterface file(m_file);
	file.Load();
	EXPECT_FALSE(file.ContainsValue("EmuCore/GS", "upscale_multiplier"));
	EXPECT_FALSE(file.ContainsValue("AutoTune", "Change.0"));
}

TEST_F(BigPictureOpenGameSettings, CopyingTheGlobalSettingsReplacesWhatAutoTuneStoredMeanwhile)
{
	VMManager::SetDefaultSettings(Base(), false, true, false, false, false);
	Base().SetFloatValue("EmuCore/GS", "upscale_multiplier", 3.0f); // what the page read, too
	AutoTuneStores();
	DoCopyGameSettings();
	EndOfFrame();
	INISettingsInterface file(m_file);
	ASSERT_TRUE(file.Load());
	EXPECT_EQ(file.GetFloatValue("EmuCore/GS", "upscale_multiplier", 0.0f), 3.0f);
}

// Qt's volume control deletes the file when the volume was the last setting in it.
TEST_F(BigPictureOpenGameSettings, SettingsOfAFileThatWasDeletedDoNotComeBack)
{
	ASSERT_TRUE(FileSystem::DeleteFilePath(m_file.c_str()));
	Press(&DrawGameFixesSettingsPage, OVERFLOW_HACK);
	EndOfFrame();

	INISettingsInterface file(m_file);
	ASSERT_TRUE(file.Load());
	EXPECT_TRUE(file.ContainsValue("EmuCore/Gamefixes", "VUOverflowHack"));
	EXPECT_FALSE(file.ContainsValue("EmuCore", "EnableCheats"));
}

TEST_F(BigPictureOpenGameSettings, AFileThatCannotBeReadIsNotReplaced)
{
	std::filesystem::permissions(m_file, std::filesystem::perms::none);
	if (FileSystem::ReadFileToString(m_file.c_str()).has_value())
		GTEST_SKIP() << "this user may read every file";

	Press(&DrawGameFixesSettingsPage, OVERFLOW_HACK);
	EndOfFrame();
	std::filesystem::permissions(m_file, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write);
	INISettingsInterface file(m_file);
	ASSERT_TRUE(file.Load());
	EXPECT_FALSE(file.ContainsValue("EmuCore/Gamefixes", "VUOverflowHack"));

	// The change is still on the page, and the next one saves both.
	s_game_settings_interface->SetBoolValue("EmuCore", "EnableCheats", false);
	SetSettingsChanged(s_game_settings_interface.get());
	EndOfFrame();
	ASSERT_TRUE(file.Reload());
	EXPECT_TRUE(file.ContainsValue("EmuCore/Gamefixes", "VUOverflowHack"));
	EXPECT_FALSE(file.GetBoolValue("EmuCore", "EnableCheats", true));
}

TEST_F(BigPictureOpenGameSettings, ACardThatIsTakenOutAndPutBackLosesNothing)
{
	const std::string content = FileSystem::ReadFileToString(m_file.c_str()).value();
	UseAFolderOnACard();
	for (const StorageOut how : TakenOut::Ways())
	{
		for (const bool open_meanwhile : {false, true})
		{
			SCOPED_TRACE(testing::Message() << StorageOutName(how) << (open_meanwhile ? ", opened meanwhile" : ""));
			ASSERT_TRUE(FileSystem::WriteStringToFile(m_file.c_str(), content));
			SwitchToGameSettings(SERIAL, CRC);
			{
				TakenOut out(EmuFolders::DataRoot, how);
				if (open_meanwhile)
					SwitchToGameSettings(SERIAL, CRC);
				Press(&DrawGameFixesSettingsPage, OVERFLOW_HACK);
				EndOfFrame();
				EXPECT_FALSE(out.SomethingWasMade());

				// These would take out settings that nobody has seen.
				DoClearGameSettings();
				DoCopyGameSettings();
				EXPECT_FALSE(s_game_settings_changed);
			}
			EXPECT_EQ(FileSystem::ReadFileToString(m_file.c_str()), content);

			s_game_settings_interface->SetBoolValue("EmuCore", "EnableWideScreenPatches", true);
			SetSettingsChanged(s_game_settings_interface.get());
			EndOfFrame();
			INISettingsInterface file(m_file);
			ASSERT_TRUE(file.Load());
			EXPECT_TRUE(file.GetBoolValue("EmuCore", "EnableWideScreenPatches", false));
			EXPECT_TRUE(file.ContainsValue("EmuCore/Gamefixes", "VUOverflowHack")) << "still on the page from before";
			EXPECT_TRUE(file.GetBoolValue("EmuCore", "EnableCheats", false));
			EXPECT_EQ(file.GetFloatValue("EmuCore/GS", "upscale_multiplier", 0.0f), 3.0f);
			EXPECT_EQ(file.GetStringList("Patches", "Enable"), (std::vector<std::string>{"60 FPS", "Widescreen"}));
			EXPECT_TRUE(s_game_settings_interface->GetBoolValue("EmuCore", "EnableCheats", false)) << "the page shows them again";
		}
	}
}

// The file has the name of older versions, which cannot be found while the card is out. A new file would hide it.
TEST_F(BigPictureOpenGameSettings, SettingsOfTheOldNameAreFoundAgainWhenTheCardIsBack)
{
	UseAFolderOnACard();
	const std::string old_file = VMManager::GetGameSettingsPath({}, CRC);
	ASSERT_TRUE(FileSystem::WriteStringToFile(old_file.c_str(), "[EmuCore]\nEnableCheats = true\n"));
	{
		TakenOut out(EmuFolders::DataRoot, StorageOut::Nothing);
		SwitchToGameSettings(SERIAL, CRC);
	}
	Press(&DrawGameFixesSettingsPage, OVERFLOW_HACK);
	EndOfFrame();
	EXPECT_FALSE(FileSystem::FileExists(m_file.c_str()));
	INISettingsInterface file(old_file);
	ASSERT_TRUE(file.Load());
	EXPECT_TRUE(file.ContainsValue("EmuCore/Gamefixes", "VUOverflowHack"));
	EXPECT_TRUE(file.GetBoolValue("EmuCore", "EnableCheats", false));
}

// ------------------------------------------------------------------ rows that hold a number

// Every kind of row that holds a number. Each goes from 0 to 10 in steps of 1, and its built-in default is 5.
class BigPictureNumbers : public BigPictureOpenGameSettings
{
protected:
	struct Row
	{
		const char* key;
		void (*draw)(SettingsInterface* bsi);
		const char* typed_seven; // none for a slider
		int scope; // which number it is in a window that holds several, or -1

		bool IsSlider() const { return !typed_seven; }
	};

	static constexpr Row ROWS[] = {
		{"IntSlider", [](SettingsInterface* bsi) { DrawIntRangeSetting(bsi, "Row", "", "Test", "IntSlider", 5, 0, 10); }, nullptr, -1},
		{"FloatSlider",
			[](SettingsInterface* bsi) {
				DrawFloatRangeSetting(bsi, "Row", "", "Test", "FloatSlider", 5.0f, 0.0f, 10.0f, "%.0f", 10.0f);
			},
			nullptr, -1},
		{"IntBox", [](SettingsInterface* bsi) { DrawIntSpinBoxSetting(bsi, "Row", "", "Test", "IntBox", 5, 0, 10, 1); }, "7", -1},
		{"FloatBox",
			[](SettingsInterface* bsi) {
				DrawFloatSpinBoxSetting(bsi, "Row", "", "Test", "FloatBox", 5.0f, 0.0f, 10.0f, 1.0f, 10.0f, "%.0f%%");
			},
			"70", -1},
		{"Top",
			[](SettingsInterface* bsi) {
				DrawIntRectSetting(bsi, "Row", "", "Test", "Left", 5, "Top", 5, "Right", 5, "Bottom", 5, 0, 10, 1);
			},
			"7", 1},
	};

	static SettingsInterface& Game() { return *s_game_settings_interface; }

	static float Stored(const SettingsInterface& settings, const Row& row)
	{
		return settings.GetFloatValue("Test", row.key, -1.0f);
	}

	static Page PageOf(SettingsInterface& settings, const Row& row)
	{
		return [&settings, &row] { row.draw(&settings); };
	}

	// Presses something in the window that the row has opened.
	static void PressInWindow(const Page& page, const Row& row, const char* id)
	{
		ASSERT_NE(DialogWindow(), nullptr);
		const ImGuiID seed = (row.scope < 0) ? DialogWindow()->ID : DialogWindow()->GetID(row.scope);
		PressId(page, ImHashStr(id, 0, seed));
	}

	static void PressOk(const Page& page)
	{
		ASSERT_NE(DialogWindow(), nullptr);
		EXPECT_EQ(DialogWindow()->ScrollMax.y, 0.0f) << "the window is too small for its lines";
		PressId(page, DialogWindow()->GetID("OK"));
		EXPECT_EQ(DialogWindow(), nullptr);
	}

	// Clicks the slider in the middle, which is where 5 is.
	static void ClickTheMiddle(const Page& page)
	{
		Frame(page);
		ASSERT_NE(DialogWindow(), nullptr);
		ImGuiIO& io = ImGui::GetIO();
		const ImRect area = DialogWindow()->WorkRect;
		io.AddMousePosEvent(area.GetCenter().x, area.Min.y + 8.0f);
		Frame(page);
		for (const bool down : {true, false})
		{
			io.AddMouseButtonEvent(ImGuiMouseButton_Left, down);
			Frame(page);
			Frame(page);
		}
		io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
		Frame(page);
	}

	static void Type(const Page& page, const Row& row, const char* text)
	{
		PressInWindow(page, row, ICON_FA_KEYBOARD);
		PressInWindow(page, row, "##value");
		ImGui::GetIO().AddInputCharactersUTF8(text);
		Frame(page);
		Frame(page);
	}
};

TEST_F(BigPictureNumbers, ARowOfTheGlobalSettingsStoresEveryNumberThatIsPicked)
{
	for (const Row& row : ROWS)
	{
		SCOPED_TRACE(row.key);
		const Page page = PageOf(Base(), row);
		Base().SetIntValue("Test", row.key, 3);
		Press(page, "Row");
		if (row.IsSlider())
		{
			ClickTheMiddle(page);
			EXPECT_EQ(Stored(Base(), row), 5.0f);
		}
		else
		{
			PressInWindow(page, row, ICON_FA_CHEVRON_UP);
			EXPECT_EQ(Stored(Base(), row), 4.0f);
			for (const float value : {3.0f, 2.0f, 1.0f, 0.0f, 0.0f})
			{
				PressInWindow(page, row, ICON_FA_CHEVRON_DOWN);
				EXPECT_EQ(Stored(Base(), row), value);
			}
			PressInWindow(page, row, ICON_FA_TRASH);
			EXPECT_EQ(Stored(Base(), row), 5.0f) << "the built-in default";
			Type(page, row, row.typed_seven);
			EXPECT_EQ(Stored(Base(), row), 7.0f);
			PressOk(page);
			Press(page, "Row"); // opens with the arrows again
			PressInWindow(page, row, ICON_FA_CHEVRON_UP);
			EXPECT_EQ(Stored(Base(), row), 8.0f);
		}
		EXPECT_TRUE(SettingsWereChanged());
		PressOk(page);
	}
}

TEST_F(BigPictureNumbers, AMacroGetsTheFrequencyThatIsPicked)
{
	SwitchToSettings();
	const Page page = &DrawControllerSettingsPage;
	Press(page, 0, ICON_PF_EMPTY_KEYCAP " Macro Button 1");
	const std::vector<ImGuiID> rows = Rows(page);
	const auto heading = std::find(rows.begin(), rows.end(), IdIn(0, ICON_PF_EMPTY_KEYCAP " Macro Button 1"));
	ASSERT_LT(heading + 4, rows.end());
	PressId(page, heading[4]); // under the heading: Trigger, Buttons, Press To Toggle, then Frequency
	ClickTheMiddle(page);
	EXPECT_EQ(Base().GetIntValue("Pad1", "Macro1Frequency", 0), 30);
	PressOk(page);

	Press(page, 0, ICON_PF_EMPTY_KEYCAP " Macro Button 1"); // the page remembers which are unfolded
}

TEST_F(BigPictureNumbers, AGameKeepsTheNumberThatIsPickedAlsoWhenItIsTheBuiltInDefault)
{
	for (const Row& row : ROWS)
	{
		SCOPED_TRACE(row.key);
		const Page page = PageOf(Game(), row);
		Base().SetIntValue("Test", row.key, 3);
		Game().SetIntValue("Test", row.key, 4);
		Press(page, "Row");
		if (row.IsSlider())
			ClickTheMiddle(page);
		else
			PressInWindow(page, row, ICON_FA_CHEVRON_UP);
		EXPECT_EQ(Stored(Game(), row), 5.0f);
		EXPECT_EQ(Stored(Base(), row), 3.0f);
		PressOk(page);
		EndOfFrame();

		INISettingsInterface file(m_file);
		ASSERT_TRUE(file.Load());
		EXPECT_EQ(Stored(file, row), 5.0f);
	}
}

TEST_F(BigPictureNumbers, AGameWithoutANumberOfItsOwnStartsFromTheGlobalOne)
{
	for (const Row& row : ROWS)
	{
		SCOPED_TRACE(row.key);
		const Page page = PageOf(Game(), row);
		Base().SetIntValue("Test", row.key, 3);
		Press(page, "Row");
		if (row.IsSlider())
		{
			// The slider was not at the built-in default before, so a click there is a change.
			ClickTheMiddle(page);
			EXPECT_EQ(Stored(Game(), row), 5.0f);
		}
		else
		{
			PressInWindow(page, row, ICON_FA_CHEVRON_UP);
			EXPECT_EQ(Stored(Game(), row), 4.0f);
		}
		PressOk(page);
	}
}

// Or the number would change with the global one.
TEST_F(BigPictureNumbers, AGameKeepsTheNumberThatIsPickedAlsoWhenItIsTheGlobalOne)
{
	for (const Row& row : ROWS)
	{
		SCOPED_TRACE(row.key);
		const Page page = PageOf(Game(), row);
		const int global = row.IsSlider() ? 5 : 7;
		Base().SetIntValue("Test", row.key, global);
		Press(page, "Row");
		if (row.IsSlider())
		{
			ClickTheMiddle(page);
		}
		else
		{
			PressInWindow(page, row, ICON_FA_KEYBOARD);
			PressInWindow(page, row, "##value");
			for (const bool down : {true, false})
			{
				ImGui::GetIO().AddKeyEvent(ImGuiKey_Backspace, down);
				Frame(page);
			}
			EXPECT_FALSE(Game().ContainsValue("Test", row.key)) << "an empty box holds no number";
			ImGui::GetIO().AddInputCharactersUTF8(row.typed_seven);
			Frame(page);
			Frame(page);
		}
		EXPECT_EQ(Stored(Game(), row), static_cast<float>(global));
		EXPECT_FALSE(SettingsWereChanged()) << "the global one";
		PressOk(page);
		EndOfFrame();
	}
}

// Confirm takes hold of a slider and lets go of it again. Cancel lets go of it too.
TEST_F(BigPictureNumbers, AControllerPicksTheNumberOfASliderWithConfirm)
{
	ImGuiContext& g = *ImGui::GetCurrentContext(); // ImGuiKey_NavGamepadCancel looks there
	g.IO.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
	for (const Row& row : ROWS)
	{
		if (!row.IsSlider())
			continue;
		for (const bool confirm : {false, true})
		{
			SCOPED_TRACE(fmt::format("{} {}", row.key, confirm));
			const Page page = PageOf(Game(), row);
			Base().SetIntValue("Test", row.key, 3);
			Press(page, "Row");
			PressInWindow(page, row, "##value");
			ASSERT_NE(ImGui::GetActiveID(), 0u);
			EXPECT_FALSE(Game().ContainsValue("Test", row.key));
			if (confirm)
			{
				PressInWindow(page, row, "##value");
			}
			else
			{
				for (const bool down : {true, false})
				{
					g.IO.AddKeyEvent(ImGuiKey_NavGamepadCancel, down);
					Frame(page);
				}
			}
			ASSERT_EQ(ImGui::GetActiveID(), 0u);
			EXPECT_EQ(Stored(Game(), row), confirm ? 3.0f : -1.0f);
			PressOk(page);
		}
	}
}

TEST_F(BigPictureNumbers, AGameCanGoBackToTheGlobalNumber)
{
	for (const Row& row : ROWS)
	{
		SCOPED_TRACE(row.key);
		const Page page = PageOf(Game(), row);
		Base().SetIntValue("Test", row.key, 3);
		for (const int own : {5, 7})
		{
			Game().SetIntValue("Test", row.key, own);
			Press(page, "Row");
			PressInWindow(page, row, row.IsSlider() ? "Use Global Setting" : ICON_FA_TRASH);
			EXPECT_FALSE(Game().ContainsValue("Test", row.key)) << own;
			EXPECT_TRUE(s_game_settings_changed.exchange(false)) << own;
			if (row.IsSlider())
			{
				EXPECT_EQ(DialogWindow(), nullptr);
				continue;
			}
			PressInWindow(page, row, ICON_FA_CHEVRON_UP);
			EXPECT_EQ(Stored(Game(), row), 4.0f) << own;
			PressOk(page);
		}
		EXPECT_EQ(Stored(Base(), row), 3.0f);
	}
}

TEST_F(BigPictureNumbers, LookingAtANumberOfAGameStoresNothing)
{
	for (const Row& row : ROWS)
	for (const int own : {-1, 5, 7})
	{
		SCOPED_TRACE(fmt::format("{} {}", row.key, own));
		const Page page = PageOf(Game(), row);
		Base().SetIntValue("Test", row.key, 3);
		if (own >= 0)
			Game().SetIntValue("Test", row.key, own);
		Press(page, "Row");
		if (!row.IsSlider())
			PressInWindow(page, row, ICON_FA_KEYBOARD);
		else if (own < 0)
			PressInWindow(page, row, "Use Global Setting"); // it does already
		Frame(page);
		PressOk(page);
		EXPECT_EQ(Stored(Game(), row), static_cast<float>(own));
		EXPECT_FALSE(s_game_settings_changed);
	}
}

// ------------------------------------------------------------------ the disc of an ELF

class BigPictureDiscPath : public BigPictureSettings
{
protected:
	void SetUp() override
	{
		BigPictureSettings::SetUp();
		m_elf = Path::Combine(m_dir, "Homebrew.elf");
		ASSERT_TRUE(FileSystem::WriteBinaryFile(m_elf.c_str(), "ELF", 3));
	}

	// Opens the settings of an ELF, picks a disc for it while something else reads one, and checks that it is saved.
	void PickADisc()
	{
		const std::string disc = Path::Combine(m_dir, "Disc.iso");
		ASSERT_TRUE(FileSystem::WriteBinaryFile(disc.c_str(), "ISO", 3));
		SwitchToGameSettings({}, 0x1234abcd);
		s_game_settings_entry = std::make_unique<GameList::Entry>();
		s_game_settings_entry->type = GameList::EntryType::ELF;
		s_game_settings_entry->path = m_elf;

		ASSERT_TRUE(FileSystem::WriteStringToFile(VMManager::GetGameSettingsPath({}, 0x1234abcd).c_str(), "[EmuCore]\nEnableCheats = true\n"));

		// What a running game or a scan does.
		std::promise<void> busy, done;
		std::thread reader([&busy, wait = done.get_future()] {
			const bool locked = cdvdLock();
			busy.set_value();
			wait.wait();
			if (locked)
				cdvdUnlock();
		});
		busy.get_future().wait();

		Press(&DrawSummarySettingsPage, ICON_FA_COMPACT_DISC " Disc Path");
		Pick(ICON_FA_FILE " Disc.iso");
		done.set_value();
		reader.join();

		INISettingsInterface saved(VMManager::GetGameSettingsPath({}, 0x1234abcd));
		ASSERT_TRUE(saved.Load());
		EXPECT_EQ(saved.GetStringValue("EmuCore", "DiscPath"), disc);
		EXPECT_TRUE(saved.GetBoolValue("EmuCore", "EnableCheats", false)) << "written while the page was open";
	}

	std::string m_elf;
};

TEST_F(BigPictureDiscPath, ItIsSavedWhileTheDiscReaderIsBusyAndAMessageSaysTheListIsBehind)
{
	PickADisc();
	EXPECT_TRUE(AMessageIsShown());
}

// No scan lists these again, so nothing promises the serial after the next one.
TEST_F(BigPictureDiscPath, NoMessageForAFileThatIsGone)
{
	ASSERT_TRUE(FileSystem::DeleteFilePath(m_elf.c_str()));
	PickADisc();
	EXPECT_FALSE(AMessageIsShown());
}

TEST_F(BigPictureDiscPath, NoMessageForAFileInAnExcludedFolder)
{
	Base().SetStringList("GameList", "ExcludedPaths", {m_dir});
	PickADisc();
	EXPECT_FALSE(AMessageIsShown());
}

// ------------------------------------------------------------------ the driver pack in use

#ifdef __linux__
// A Mali-G720 needs malisx2 0.8.0. The page names the release, and offers a restart for one that would be used.
TEST_F(BigPictureSettings, ADriverPackThatIsTooOldForTheGpuSaysWhichReleaseIsNeeded)
{
	if (std::getenv("VK_DRIVER_FILES") || std::getenv("VK_ICD_FILENAMES"))
		GTEST_SKIP() << "a launcher has set the driver";

	const auto write = [this](const std::string& name, const std::string& text) {
		const std::string path = Path::Combine(m_dir, name);
		ASSERT_TRUE(FileSystem::CreateDirectoryPath(std::string(Path::GetDirectory(path)).c_str(), true));
		ASSERT_TRUE(FileSystem::WriteStringToFile(path.c_str(), text));
	};
	write("dev/mali0", "");
	write("sys/class/misc/mali0/device/gpuinfo", "Mali-G720 7 cores r0p0 0xC870\n");
	for (const std::string version : {"0.7.3", "0.8.0"})
	{
		write("drivers/malisx2-" + version + "/icd.json", "{}");
		write("drivers/malisx2-" + version + "/lib.so", "");
		write("drivers/malisx2-" + version + "/meta.json",
			fmt::format(R"({{"name":"malisx2 {0}","buildTag":"{0}","manifest":"icd.json","library":"lib.so","gpu":"mali-kbase"}})", version));
	}

	const Page page = [] { DrawDriversSettingsPage(&Base()); };
	const auto offers_a_restart = [&page](const char* selected) {
		Base().SetStringValue(DriverPacks::SETTING_SECTION, DriverPacks::SETTING_KEY, selected);
		Frame(page);
		const std::vector<ImGuiID> rows = Rows(page);
		return std::find(rows.begin(), rows.end(), PageWindow()->GetID(ICON_FA_ARROWS_ROTATE " Restart Now")) != rows.end();
	};
	Base().SetStringValue(DriverPacks::SETTING_SECTION, DriverPacks::SETTING_KEY, "malisx2-0.7.3");
	DriverPacks::ApplyEnvironment(DriverPacks::DriversDirectory(), "malisx2-0.7.3", Path::Combine(m_dir, "sys"), Path::Combine(m_dir, "dev"));
	EXPECT_FALSE(offers_a_restart("malisx2-0.7.3"));
	EXPECT_TRUE(offers_a_restart("malisx2-0.8.0"));
	EXPECT_FALSE(offers_a_restart("")) << "the system driver is in use already";

	Base().SetStringValue(DriverPacks::SETTING_SECTION, DriverPacks::SETTING_KEY, "malisx2-0.7.3");
	Press(page, ICON_FA_MICROCHIP " Driver In Use");
	EXPECT_NE(DialogText().find("malisx2 0.8.0 or later"), std::string::npos) << DialogText();

	DriverPacks::ApplyEnvironment(DriverPacks::DriversDirectory(), "");
	ShutdownDriversPage();
}
#endif

// ------------------------------------------------------------------ the file selector

TEST_F(BigPictureSettings, TheFileSelectorListsAGameWhateverTheCaseOfItsName)
{
	for (const char* name : {"GAME.ISO", "Disc.Chd", "other.iso", "README.TXT"})
		ASSERT_TRUE(FileSystem::WriteBinaryFile(Path::Combine(m_dir, name).c_str(), "x", 1));

	for (const char* name : {"GAME.ISO", "Disc.Chd", "other.iso"})
	{
		std::string picked;
		ImGuiFullscreen::OpenFileSelector("Start File", false, [&picked](const std::string& path) { picked = path; ImGuiFullscreen::CloseFileSelector(); },
			{"*.iso", "*.chd"}, m_dir);
		Pick(fmt::format(ICON_FA_FILE " {}", name).c_str());
		EXPECT_EQ(picked, Path::Combine(m_dir, name));
		ImGuiFullscreen::CloseFileSelector();
	}
}

// ------------------------------------------------------------------ the save states of a game

TEST_F(BigPictureSettings, TheLoadListSaysWhichStatesAreBackups)
{
	const std::string old_savestates = std::exchange(EmuFolders::Savestates, m_dir);
	for (const bool backup : {false, true})
		ASSERT_TRUE(FileSystem::WriteBinaryFile(VMManager::GetSaveStateFileName("SLUS-99901", 0x1234abcd, 3, backup).c_str(), "x", 1));

	s_save_state_selector_loading = true;
	EXPECT_EQ(PopulateSaveStateListEntries("Game", "SLUS-99901", 0x1234abcd), 2u);
	for (const SaveStateListEntry& entry : s_save_state_selector_slots)
	{
		EXPECT_EQ(entry.slot, 3);
		EXPECT_EQ(entry.backup, entry.path.ends_with(".backup")) << entry.path;
	}

	s_save_state_selector_loading = false;
	ClearSaveStateEntryList();
	EmuFolders::Savestates = old_savestates;
}

// A running program file without a disc goes by its file name, and so do its states.
TEST_F(BigPictureSettings, TheStatesOfAProgramFileAreFound)
{
	const std::string old_savestates = std::exchange(EmuFolders::Savestates, m_dir);
	const std::string elf = Path::Combine(m_dir, "Homebrew.elf");
	ASSERT_TRUE(FileSystem::WriteStringToFile(elf.c_str(), std::string(256, '\1') + "abcd"));
	GameList::Entry entry;
	ASSERT_TRUE(GameList::PopulateEntryFromPath(elf, &entry));
	ASSERT_EQ(entry.type, GameList::EntryType::ELF);
	EXPECT_FALSE(OpenLoadStateSelectorForGameResume(&entry));

	const std::string state = VMManager::GetSaveStateFileName("Homebrew", entry.crc, -1);
	ASSERT_TRUE(FileSystem::WriteBinaryFile(state.c_str(), "x", 1));
	EXPECT_EQ(VMManager::GetSaveStateFileName(elf.c_str(), -1), state);
	EXPECT_TRUE(OpenLoadStateSelectorForGameResume(&entry));

	// With a disc it runs under the disc's serial. A disc whose serial is not known has no states.
	entry.serial = "SLUS-99901";
	EXPECT_EQ(entry.GetSaveStateSerial(), "SLUS-99901");
	entry.type = GameList::EntryType::PS2Disc;
	entry.serial.clear();
	EXPECT_EQ(entry.GetSaveStateSerial(), "");

	CloseSaveStateSelector();
	EmuFolders::Savestates = old_savestates;
}

// ------------------------------------------------------------------ automatic covers

TEST_F(BigPictureSettings, CoversAreLookedForOnceWhenTheHostHasScannedTheGameList)
{
	PollAutoCovers();
	EXPECT_EQ(StubHost::TakeCpuThreadTasks().size(), 0u);

	OnGameListRefreshed();
	PollAutoCovers();
	EXPECT_EQ(StubHost::TakeCpuThreadTasks().size(), 1u);
	PollAutoCovers();
	EXPECT_EQ(StubHost::TakeCpuThreadTasks().size(), 0u);
}

TEST_F(BigPictureSettings, CoversAreLookedForWhenTheirDownloadIsSwitchedOn)
{
	const Page page = [] { DrawAutoCoverSettings(&Base()); };
	Base().SetBoolValue(Catalog::AutoCovers::SETTINGS_SECTION, Catalog::AutoCovers::KEY_AUTO_DOWNLOAD, false);

	Press(page, ICON_FA_CLOUD_ARROW_DOWN " Download Covers Automatically");
	EXPECT_TRUE(Catalog::AutoCovers::IsEnabled(Base()));
	StubHost::TakeCpuThreadTasks();
	PollAutoCovers();
	EXPECT_EQ(StubHost::TakeCpuThreadTasks().size(), 1u);

	Press(page, ICON_FA_CLOUD_ARROW_DOWN " Download Covers Automatically");
	EXPECT_FALSE(Catalog::AutoCovers::IsEnabled(Base()));
	StubHost::TakeCpuThreadTasks();
	PollAutoCovers();
	EXPECT_EQ(StubHost::TakeCpuThreadTasks().size(), 0u);
}

// The host thread that starts games is the one that starts the download, so a game may have started before it gets to it.
TEST_F(BigPictureSettings, CoversWaitForTheEndOfAGameThatStartedMeanwhile)
{
	Base().SetBoolValue(Catalog::AutoCovers::SETTINGS_SECTION, Catalog::AutoCovers::KEY_AUTO_DOWNLOAD, false); // no network
	s_initialized = true;
	ScopedGuard restore = [] {
		s_initialized = false;
		VMManager::Internal::SetStateForTests(VMState::Shutdown);
	};

	OnGameListRefreshed();
	PollAutoCovers();
	std::vector<StubHost::CpuThreadTask> tasks = StubHost::TakeCpuThreadTasks();
	ASSERT_EQ(tasks.size(), 1u);
	VMManager::Internal::SetStateForTests(VMState::Running);
	tasks[0].function();

	for (const VMState state : {VMState::Running, VMState::Paused, VMState::Stopping, VMState::Initializing})
	{
		VMManager::Internal::SetStateForTests(state);
		PollAutoCovers();
		EXPECT_EQ(StubHost::TakeCpuThreadTasks().size(), 0u) << "state " << static_cast<int>(state);
	}

	VMManager::Internal::SetStateForTests(VMState::Shutdown);
	PollAutoCovers();
	tasks = StubHost::TakeCpuThreadTasks();
	ASSERT_EQ(tasks.size(), 1u) << "the covers were looked for while the game ran";
	tasks[0].function();
	PollAutoCovers();
	EXPECT_EQ(StubHost::TakeCpuThreadTasks().size(), 0u);
}

TEST_F(BigPictureSettings, CoversWaitForBigPictureWhenItClosedMeanwhile)
{
	OnGameListRefreshed();
	PollAutoCovers();
	std::vector<StubHost::CpuThreadTask> tasks = StubHost::TakeCpuThreadTasks();
	ASSERT_EQ(tasks.size(), 1u);
	ASSERT_FALSE(IsInitialized());
	tasks[0].function();

	PollAutoCovers();
	EXPECT_EQ(StubHost::TakeCpuThreadTasks().size(), 1u);
}

namespace
{
	// Says that it has no cover, but not before it is told to answer.
	class WaitingServer final : public Catalog::Fetcher
	{
	public:
		Catalog::FetchResponse Get(const std::string& url, size_t max_body_bytes, const Catalog::FetchOptions& options) override
		{
			while (!answer && !options.cancel.IsCancelled())
				std::this_thread::sleep_for(1ms);
			Catalog::FetchResponse response;
			response.result = options.cancel.IsCancelled() ? Catalog::FetchResult::Cancelled : Catalog::FetchResult::Ok;
			response.status = 404;
			return response;
		}
		Catalog::FetchResponse GetToFile(const std::string& url, const std::string& path, const Catalog::FetchOptions& options) override { return {}; }
		Catalog::FetchResponse Post(const std::string& url, std::string_view body, std::string_view content_type, const Catalog::FetchOptions& options) override { return {}; }

		std::atomic_bool answer{false};
	};
} // namespace

// Covers for one game. Qt and Big Picture share the one cover download, and each stops only its own when it closes.
class BigPictureCoverRun : public BigPictureSettings
{
protected:
	void SetUp() override
	{
		BigPictureSettings::SetUp();
		m_game = Path::Combine(m_dir, "Tekken 4.acgame");
		ASSERT_TRUE(FileSystem::WriteStringToFile(m_game.c_str(), "[game]\nname=Tekken 4\ngameid=NM00004\n"));
		for (std::string* folder : {&EmuFolders::Cache, &EmuFolders::Settings, &EmuFolders::Covers})
			m_old_folders.push_back(std::exchange(*folder, m_dir));
		m_misses = Path::Combine(m_dir, "covers/misses.json");
		ASSERT_TRUE(FileSystem::CreateDirectoryPath(Path::Combine(m_dir, "covers").c_str(), true));

		Base().SetStringList("GameList", "Paths", {m_dir});
		GameList::Refresh(true);
		ASSERT_EQ(GameList::GetEntryCount(), 1u);
		s_initialized = true;
		VMManager::Internal::SetCPUThreadForTests(true); // so that what the run has for the thread that draws is posted
	}

	void TearDown() override
	{
		ShutdownAutoCovers();
		Catalog::AutoCovers::Shutdown();
		VMManager::Internal::SetCPUThreadForTests(false);
		s_initialized = false;
		Base().SetStringList("GameList", "Paths", {});
		GameList::Refresh(true);
		for (std::string* folder : {&EmuFolders::Covers, &EmuFolders::Settings, &EmuFolders::Cache})
		{
			*folder = m_old_folders.back();
			m_old_folders.pop_back();
		}
		BigPictureSettings::TearDown();
	}

	// What Big Picture does after a scan of the game list.
	static void StartFromBigPicture()
	{
		OnGameListRefreshed();
		PollAutoCovers();
		std::vector<StubHost::CpuThreadTask> tasks = StubHost::TakeCpuThreadTasks();
		ASSERT_EQ(tasks.size(), 1u);
		tasks[0].function();
	}

	void ExpectThatClosingBigPictureLeavesARunOfQts()
	{
		WaitingServer server;
		std::promise<Catalog::CoverJobSummary> finished;
		Catalog::AutoCovers::Callbacks qt;
		qt.on_finished = [&finished](const Catalog::CoverJobSummary& summary) { finished.set_value(summary); };
		ASSERT_TRUE(Catalog::AutoCovers::StartRedownload({m_game}, std::move(qt), &server));

		ShutdownAutoCovers();
		server.answer = true;
		const Catalog::CoverJobSummary summary = finished.get_future().get();
		EXPECT_EQ(summary.end, Catalog::CoverJobEnd::Completed);
		EXPECT_EQ(summary.missed, 1u);
	}

	std::string m_game, m_misses;

private:
	std::vector<std::string> m_old_folders;
};

TEST_F(BigPictureCoverRun, ClosingBigPictureLeavesARunThatQtStartedAfterItsOwn)
{
	// The server asked for a pause a moment ago, so a run ends at once and asks for nothing.
	ASSERT_TRUE(FileSystem::WriteStringToFile(m_misses.c_str(), fmt::format("{{\"backoffUntil\": {}}}", std::time(nullptr) + 600)));
	StartFromBigPicture();
	while (Catalog::AutoCovers::IsRunning())
		std::this_thread::sleep_for(1ms);
	ASSERT_EQ(StubHost::TakeCpuThreadTasks().size(), 1u) << "the run ended, and the thread that draws has yet to hear of it";
	ASSERT_TRUE(FileSystem::DeleteFilePath(m_misses.c_str()));

	ExpectThatClosingBigPictureLeavesARunOfQts();
}

TEST_F(BigPictureCoverRun, ClosingBigPictureLeavesARunThatQtStartedWhenItsOwnHadNothingToDo)
{
	const std::string cover = Path::Combine(m_dir, "Tekken 4.jpg");
	ASSERT_TRUE(FileSystem::WriteBinaryFile(cover.c_str(), "x", 1));
	StartFromBigPicture();
	ASSERT_FALSE(Catalog::AutoCovers::IsRunning());
	ASSERT_TRUE(FileSystem::DeleteFilePath(cover.c_str()));

	ExpectThatClosingBigPictureLeavesARunOfQts();
}

#ifndef _WIN32
TEST_F(BigPictureCoverRun, ClosingBigPictureStopsItsOwnRunAndWaitsForIt)
{
	// The run waits as it reads this file, until somebody opens it for writing.
	ASSERT_EQ(mkfifo(m_misses.c_str(), 0600), 0);
	StartFromBigPicture();
	ASSERT_TRUE(Catalog::AutoCovers::IsRunning());

	std::future<void> closed = std::async(std::launch::async, [] { ShutdownAutoCovers(); });
	EXPECT_EQ(closed.wait_for(100ms), std::future_status::timeout);

	Catalog::AutoCovers::Cancel(); // whatever closing did, the network is not asked
	std::fclose(std::fopen(m_misses.c_str(), "wb"));
	closed.get();
	EXPECT_FALSE(Catalog::AutoCovers::IsRunning());

	// The rest is looked for when Big Picture is back.
	StubHost::TakeCpuThreadTasks();
	PollAutoCovers();
	EXPECT_EQ(StubHost::TakeCpuThreadTasks().size(), 1u);
}
#endif
