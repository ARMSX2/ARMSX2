// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Settings files on a card that is taken out while the emulator runs. The file is then not there, but nobody has deleted
// it: what it holds must neither count as "nothing is set" nor be written over when the card is back.

#ifndef _WIN32 // LoadForEdit(), and permissions as the tests take them away

#include "storage_out.h"

#include "AutoTune/AutoTuneStore.h"
#include "INISettingsInterface.h"

#include "common/Error.h"
#include "common/FileSystem.h"
#include "common/Path.h"

#include <gtest/gtest.h>

#include <cstdlib>
#include <memory>

namespace
{
	class SettingsOnACard : public testing::TestWithParam<StorageOut>
	{
	protected:
		void SetUp() override
		{
			m_card = Path::Combine(testing::TempDir(), "settings_on_a_card");
			std::error_code ec;
			std::filesystem::remove_all(m_card, ec);
			std::filesystem::create_directories(m_card + "/gamesettings");
			m_path = m_card + "/gamesettings/game.ini";
		}
		void TearDown() override
		{
			std::error_code ec;
			std::filesystem::remove_all(m_card, ec);
		}

		// The game's file, with two settings.
		void MakeFile()
		{
			INISettingsInterface file(m_path);
			file.SetIntValue("Test", "First", 1);
			file.SetIntValue("Test", "Second", 2);
			ASSERT_TRUE(file.Save());
		}

		std::unique_ptr<INISettingsInterface> OpenWindow(bool readable)
		{
			auto window = std::make_unique<INISettingsInterface>(m_path);
			EXPECT_EQ(window->Reload(), readable);
			return window;
		}

		// What a settings window does when the player changes something. True when it was saved.
		static bool Change(INISettingsInterface& window, const char* key, int value)
		{
			window.SetIntValue("Test", key, value);
			AutoTune::NoteManualEdit(window, "Test", key, false);
			Error error;
			const bool saved = window.SaveOrDelete(&error);
			EXPECT_NE(saved, error.IsValid()) << "what the player is told";
			return saved;
		}

		int Stored(const char* key) const
		{
			INISettingsInterface file(m_path);
			file.Load();
			return file.GetIntValue("Test", key, 0);
		}

		std::string m_card;
		std::string m_path;
	};
} // namespace

INSTANTIATE_TEST_SUITE_P(, SettingsOnACard, testing::ValuesIn(TakenOut::Ways()));

TEST_P(SettingsOnACard, AnOpenWindowKeepsWhatIsSetAndSavesAgainWhenTheCardIsBack)
{
	MakeFile();
	const auto window = OpenWindow(true);
	{
		TakenOut out(m_card, GetParam());
		EXPECT_FALSE(window->Reload());
		EXPECT_EQ(window->GetIntValue("Test", "Second", 0), 2);
		EXPECT_FALSE(Change(*window, "First", 10));
		EXPECT_FALSE(out.SomethingWasMade());
	}
	EXPECT_EQ(Stored("First"), 1);
	EXPECT_TRUE(Change(*window, "Third", 3));
	EXPECT_EQ(Stored("Second"), 2);
	EXPECT_EQ(Stored("Third"), 3);
}

TEST_P(SettingsOnACard, AWindowOpenedMeanwhileDoesNotReplaceTheFile)
{
	MakeFile();
	std::unique_ptr<INISettingsInterface> window;
	{
		TakenOut out(m_card, GetParam());
		window = OpenWindow(false);
		EXPECT_FALSE(Change(*window, "First", 10));
		EXPECT_FALSE(window->Save()) << "also without a look at the file first";
	}
	EXPECT_FALSE(window->Save()) << "it still has not seen the file";
	EXPECT_EQ(Stored("Second"), 2);
	EXPECT_TRUE(Change(*window, "Third", 3));
	EXPECT_EQ(Stored("First"), 1);
	EXPECT_EQ(Stored("Second"), 2);
	EXPECT_EQ(Stored("Third"), 3);
}

// The game's file can have an older name, which the window did not find while the card was out. A new file would hide it.
TEST_P(SettingsOnACard, AWindowOpenedMeanwhileMakesNoFile)
{
	std::unique_ptr<INISettingsInterface> window;
	{
		TakenOut out(m_card, GetParam());
		window = OpenWindow(false);
	}
	EXPECT_FALSE(Change(*window, "First", 10));
	EXPECT_FALSE(FileSystem::FileExists(m_path.c_str()));
	EXPECT_TRUE(Change(*OpenWindow(true), "First", 10)) << "opened again";
	EXPECT_EQ(Stored("First"), 10);
}

TEST_P(SettingsOnACard, AGameWithoutSettingsGetsItsFileWhenTheCardIsBack)
{
	const auto window = OpenWindow(true);
	{
		TakenOut out(m_card, GetParam());
		EXPECT_FALSE(Change(*window, "First", 10));
		EXPECT_FALSE(out.SomethingWasMade());
	}
	EXPECT_TRUE(Change(*window, "Second", 2));
	EXPECT_EQ(Stored("Second"), 2);
}

TEST_P(SettingsOnACard, TakingOutTheLastSettingSaysThatTheFileIsStillThere)
{
	MakeFile();
	const auto window = OpenWindow(true);
	{
		TakenOut out(m_card, GetParam());
		window->ClearSection("Test");
		Error error;
		EXPECT_FALSE(window->SaveOrDelete(&error));
		EXPECT_TRUE(error.IsValid()) << "what the player is told";
	}
	EXPECT_EQ(Stored("First"), 1);
}

TEST_P(SettingsOnACard, OneThatLoadsBeforeItSavesDoesNotReplaceTheFile)
{
	MakeFile();
	INISettingsInterface loaded(m_path);
	INISettingsInterface edited(m_path);
	{
		TakenOut out(m_card, GetParam());
		EXPECT_FALSE(loaded.Load());
		EXPECT_FALSE(edited.LoadForEdit());
	}
	for (INISettingsInterface* settings : {&loaded, &edited})
	{
		settings->SetIntValue("Test", "Third", 3);
		EXPECT_FALSE(settings->Save());
	}
	EXPECT_EQ(Stored("First"), 1);
	EXPECT_EQ(Stored("Third"), 0);

	EXPECT_TRUE(edited.LoadForEdit());
	edited.SetIntValue("Test", "Third", 3);
	EXPECT_TRUE(edited.Save());
	EXPECT_EQ(Stored("First"), 1);
	EXPECT_EQ(Stored("Third"), 3);
}

// A link in place of the file, to a card that is out.
TEST_P(SettingsOnACard, ALinkToAFileOnTheCardIsNotReplaced)
{
	MakeFile();
	const std::string link = Path::Combine(testing::TempDir(), "settings_on_a_card.ini");
	std::error_code ec;
	std::filesystem::remove(link, ec);
	std::filesystem::create_symlink(m_path, link);
	{
		TakenOut out(m_card, GetParam());
		INISettingsInterface settings(link);
		EXPECT_FALSE(settings.Reload());
		settings.SetIntValue("Test", "First", 10);
		EXPECT_FALSE(settings.Save());
	}
	EXPECT_EQ(Stored("First"), 1);
	std::filesystem::remove(link, ec);
}

// The player is asked first, as when the emulator starts with global settings that it cannot read.
TEST(SettingsThatCannotBeRead, AreReplacedOnceTheOwnerHasClearedThem)
{
	const std::string path = Path::Combine(testing::TempDir(), "unreadable_settings.ini");
	ASSERT_TRUE(FileSystem::WriteStringToFile(path.c_str(), "[Test]\nFirst = 1\n"));
	std::filesystem::permissions(path, std::filesystem::perms::none);
	if (FileSystem::ReadFileToString(path.c_str()).has_value())
		GTEST_SKIP() << "this user may read every file";

	INISettingsInterface settings(path);
	EXPECT_FALSE(settings.Load());
	EXPECT_TRUE(settings.IsFileUnread());
	settings.SetIntValue("Test", "Second", 2);
	EXPECT_FALSE(settings.Save());
	settings.Clear();
	settings.SetIntValue("Test", "Second", 2);
	EXPECT_TRUE(settings.Save());

	INISettingsInterface file(path);
	EXPECT_TRUE(file.Load());
	EXPECT_FALSE(file.IsFileUnread());
	EXPECT_FALSE(file.ContainsValue("Test", "First"));
	EXPECT_EQ(file.GetIntValue("Test", "Second", 0), 2);
	FileSystem::DeleteFilePath(path.c_str());
}

// The global settings, as in the programs: made before what is in the core, and destroyed after it when the program ends.
static std::unique_ptr<INISettingsInterface> s_global_settings;

// What could not be saved is tried once more then. The translations are gone.
TEST_P(SettingsOnACard, TheProgramEndsCleanlyWithGlobalSettingsThatCouldNotBeSaved)
{
	MakeFile();
	s_global_settings = std::make_unique<INISettingsInterface>(m_path);
	EXPECT_TRUE(s_global_settings->Load());
	s_global_settings->SetIntValue("Test", "First", 10);
	{
		TakenOut out(m_card, GetParam());
		EXPECT_EXIT(
			{
				Error error;
				std::exit((s_global_settings->Save(&error) || !error.IsValid()) ? 1 : 0);
			},
			testing::ExitedWithCode(0), "");
		s_global_settings.reset();
	}
	EXPECT_EQ(Stored("First"), 1);
}

#endif // !_WIN32
