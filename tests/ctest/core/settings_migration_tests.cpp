// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// VMManager::Internal::MigrateSettings: an existing settings file written before a default changed is moved once, each
// move with a mark of its own.
//   - A lag of 24576 (the old default) becomes the one-frame default.
//   - The on/off keys vuThread, iopThread and GSBackThreadMode, which the three-way choices replaced, are dropped: a
//     value nobody chose must not leave a thread forced, so all three start at Auto.
// A file made by SetDefaultSettings is already marked, and whatever the user chooses after a move stays.
//
// VMManager::Internal::MigrateGameSettings: a game's own file has the old on/off keys turned into the three-way
// choices, since there a key is the player's choice, except where auto-tune's record says it wrote the value.
//
// In its own file because VMManager.h brings in the Host namespace, which iop_thread_mode_tests.cpp's device helper of
// the same name would collide with.

#include <gtest/gtest.h>

#include "Config.h"
#include "IopThread/IopThreadMode.h"
#include "VMManager.h"

#include "common/MemorySettingsInterface.h"
#include "common/SettingsWrapper.h"

#include "fmt/format.h"

namespace
{
	Pcsx2Config::SpeedhackOptions LoadHacks(MemorySettingsInterface& si)
	{
		Pcsx2Config::SpeedhackOptions hacks;
		SettingsLoadWrapper wrap(si);
		hacks.LoadSave(wrap);
		return hacks;
	}

	constexpr const char* kSpeed = "EmuCore/Speedhacks";
	constexpr const char* kLagMark = "IopThreadLagMigrated";
	constexpr const char* kChoicesMark = "ThreadChoicesMigrated";

	// A settings file made while the lag default was 24576 and the threads were on/off keys: SetDefaultSettings wrote
	// every key, so the thread keys are in it too.
	void WriteOldFile(MemorySettingsInterface& si, int lag = 24576, bool iop_thread = false, bool mtvu = true)
	{
		si.SetUIntValue("UI", "SettingsVersion", 1);
		si.SetBoolValue(kSpeed, "iopThread", iop_thread);
		si.SetIntValue(kSpeed, "iopThreadLag", lag);
		si.SetBoolValue(kSpeed, "vuThread", mtvu);
		si.SetIntValue("EmuCore/GS", "GSBackThreadMode", 1);
	}

	bool Migrate(MemorySettingsInterface& si)
	{
		return VMManager::Internal::MigrateSettings(si);
	}
} // namespace

// ---------------------------------------------------------------- the lag

TEST(IopThreadSettingsMigration, AnOldFileGetsTheOneFrameLag)
{
	MemorySettingsInterface si;
	WriteOldFile(si);

	EXPECT_TRUE(Migrate(si)) << "it changed the file, so the caller saves it";

	EXPECT_EQ(si.GetIntValue(kSpeed, "iopThreadLag", 0), IopThread::kDefaultSettingLag);
	EXPECT_EQ(LoadHacks(si).iopThreadLag, 4915200);
}

TEST(IopThreadSettingsMigration, ItRunsOnceAndALagPickedAfterwardsStays)
{
	MemorySettingsInterface si;
	WriteOldFile(si);
	ASSERT_TRUE(Migrate(si));

	// The user picks 24576 on purpose.
	si.SetIntValue(kSpeed, "iopThreadLag", 24576);

	EXPECT_FALSE(Migrate(si)) << "it changed nothing the second time";
	EXPECT_EQ(si.GetIntValue(kSpeed, "iopThreadLag", 0), 24576);
}

TEST(IopThreadSettingsMigration, AnyOtherLagTheUserPickedIsUntouched)
{
	// 6144 is the first default there was, and the Android picker offers it; 4915200 is the new default already.
	for (const int lag : {4096, 6144, 12288, 24575, 24577, 196608, 4915200, 9000000})
	{
		MemorySettingsInterface si;
		WriteOldFile(si, lag);
		Migrate(si);
		EXPECT_EQ(si.GetIntValue(kSpeed, "iopThreadLag", 0), lag) << lag;
	}
}

TEST(IopThreadSettingsMigration, KeysTheFileDoesNotHaveAreNotCreated)
{
	// A file that never named the lag loads it as the new default, so there is nothing to move. The file is still
	// marked, so it counts as done.
	MemorySettingsInterface si;
	si.SetUIntValue("UI", "SettingsVersion", 1);
	EXPECT_TRUE(Migrate(si));
	EXPECT_FALSE(si.ContainsValue(kSpeed, "iopThreadLag"));
	EXPECT_FALSE(si.ContainsValue(kSpeed, "IOPThreadChoice"));
	EXPECT_FALSE(Migrate(si));

	const Pcsx2Config::SpeedhackOptions hacks = LoadHacks(si);
	EXPECT_EQ(hacks.IOPThreadChoice, ThreadSetting::Auto);
	EXPECT_EQ(hacks.iopThreadLag, IopThread::kDefaultSettingLag);
}

TEST(IopThreadSettingsMigration, OtherKeysAreNotTouched)
{
	MemorySettingsInterface si;
	WriteOldFile(si);
	si.SetBoolValue(kSpeed, "iopThreadLockstep", false);
	si.SetIntValue(kSpeed, "EECycleRate", 2);
	Migrate(si);
	EXPECT_FALSE(si.GetBoolValue(kSpeed, "iopThreadLockstep", true));
	EXPECT_EQ(si.GetIntValue(kSpeed, "EECycleRate", 0), 2);
}

TEST(IopThreadSettingsMigration, AFileMadeByTheDefaultsIsAlreadyDone)
{
	MemorySettingsInterface si;
	VMManager::SetDefaultSettings(si, false, true, false, false, false);

	// The current defaults, written to the file, and both marks. The thread choices are Auto, and the old keys are not
	// written at all.
	EXPECT_EQ(si.GetIntValue(kSpeed, "iopThreadLag", 0), IopThread::kDefaultSettingLag);
	EXPECT_TRUE(si.GetBoolValue("UI", kLagMark, false));
	EXPECT_TRUE(si.GetBoolValue("UI", kChoicesMark, false));
	EXPECT_EQ(si.GetIntValue(kSpeed, "VU1ThreadChoice", -1), static_cast<int>(ThreadSetting::Auto));
	EXPECT_EQ(si.GetIntValue(kSpeed, "IOPThreadChoice", -1), static_cast<int>(ThreadSetting::Auto));
	EXPECT_EQ(si.GetIntValue("EmuCore/GS", "GSSplitChoice", -1), static_cast<int>(ThreadSetting::Auto));
	EXPECT_FALSE(si.ContainsValue(kSpeed, "vuThread"));
	EXPECT_FALSE(si.ContainsValue(kSpeed, "iopThread"));
	EXPECT_FALSE(si.ContainsValue("EmuCore/GS", "GSBackThreadMode"));

	EXPECT_FALSE(Migrate(si));

	// So a user who then picks 24576, or forces a thread, is not moved at the next start.
	si.SetIntValue(kSpeed, "iopThreadLag", 24576);
	si.SetIntValue(kSpeed, "IOPThreadChoice", static_cast<int>(ThreadSetting::Off));
	EXPECT_FALSE(Migrate(si));
	EXPECT_EQ(si.GetIntValue(kSpeed, "iopThreadLag", 0), 24576);
	EXPECT_EQ(si.GetIntValue(kSpeed, "IOPThreadChoice", 0), static_cast<int>(ThreadSetting::Off));
}

TEST(IopThreadSettingsMigration, DefaultingOnlyTheControllersDoesNotMarkTheFile)
{
	// The controller settings window defaults the pads and hotkeys of an existing file, and nothing else
	// (ControllerSettingsWindow.cpp). That says nothing about the core settings, so an old file that has not been moved
	// yet must still be moved afterwards, in both ways.
	MemorySettingsInterface si;
	WriteOldFile(si);
	VMManager::SetDefaultSettings(si, false, false, true, true, false);
	EXPECT_FALSE(si.ContainsValue("UI", kLagMark));
	EXPECT_FALSE(si.ContainsValue("UI", kChoicesMark));
	EXPECT_TRUE(Migrate(si));
	EXPECT_EQ(si.GetIntValue(kSpeed, "iopThreadLag", 0), IopThread::kDefaultSettingLag);
	EXPECT_FALSE(si.ContainsValue(kSpeed, "iopThread"));
}

// ---------------------------------------------------------------- the thread choices

TEST(ThreadChoicesMigration, TheOldOnOffKeysAreDroppedAndEveryThreadIsAuto)
{
	for (const bool before : {false, true})
	{
		MemorySettingsInterface si;
		WriteOldFile(si, 24576, before, before);
		si.SetBoolValue("UI", "IopThreadNarrowTierMigrated", true);
		EXPECT_TRUE(Migrate(si));

		EXPECT_FALSE(si.ContainsValue(kSpeed, "vuThread"));
		EXPECT_FALSE(si.ContainsValue(kSpeed, "iopThread"));
		EXPECT_FALSE(si.ContainsValue("EmuCore/GS", "GSBackThreadMode"));
		EXPECT_FALSE(si.ContainsValue("UI", "IopThreadNarrowTierMigrated"));
		EXPECT_TRUE(si.GetBoolValue("UI", kChoicesMark, false));

		const Pcsx2Config::SpeedhackOptions hacks = LoadHacks(si);
		EXPECT_EQ(hacks.VU1ThreadChoice, ThreadSetting::Auto) << "a saved " << before << " is not carried over";
		EXPECT_EQ(hacks.IOPThreadChoice, ThreadSetting::Auto) << "a saved " << before << " is not carried over";
	}
}

TEST(ThreadChoicesMigration, ItRunsOnceAndAChoiceMadeAfterwardsStays)
{
	MemorySettingsInterface si;
	WriteOldFile(si);
	ASSERT_TRUE(Migrate(si));

	si.SetIntValue(kSpeed, "VU1ThreadChoice", static_cast<int>(ThreadSetting::Off));
	si.SetIntValue("EmuCore/GS", "GSSplitChoice", static_cast<int>(ThreadSetting::On));
	EXPECT_FALSE(Migrate(si)) << "it changed nothing the second time";
	EXPECT_EQ(si.GetIntValue(kSpeed, "VU1ThreadChoice", 0), static_cast<int>(ThreadSetting::Off));
	EXPECT_EQ(si.GetIntValue("EmuCore/GS", "GSSplitChoice", 0), static_cast<int>(ThreadSetting::On));
}

TEST(ThreadChoicesMigration, TheTwoMovesAreIndependent)
{
	// A file that had the lag moved (an earlier build) and not the choices: only the choices move runs.
	MemorySettingsInterface lag_done;
	WriteOldFile(lag_done, 24576, true);
	lag_done.SetBoolValue("UI", kLagMark, true);
	EXPECT_TRUE(Migrate(lag_done));
	EXPECT_EQ(lag_done.GetIntValue(kSpeed, "iopThreadLag", 0), 24576) << "its lag mark was set, so the lag is a choice now";
	EXPECT_FALSE(lag_done.ContainsValue(kSpeed, "iopThread"));

	// The other way round: the choices mark set, the lag mark not.
	MemorySettingsInterface choices_done;
	WriteOldFile(choices_done, 24576, true);
	choices_done.SetBoolValue("UI", kChoicesMark, true);
	EXPECT_TRUE(Migrate(choices_done));
	EXPECT_EQ(choices_done.GetIntValue(kSpeed, "iopThreadLag", 0), IopThread::kDefaultSettingLag);
	EXPECT_TRUE(choices_done.ContainsValue(kSpeed, "iopThread")) << "its choices mark was set";
}

// ---------------------------------------------------------------- a game's own file

namespace
{
	ThreadSetting ChoiceIn(const MemorySettingsInterface& si, const char* section, const char* key)
	{
		return static_cast<ThreadSetting>(si.GetIntValue(section, key, -1));
	}

	// An auto-tune Change line as builds with the on/off keys wrote it: lever|section|key|original|new|gain.
	void WriteAutoTuneChange(MemorySettingsInterface& si, int index, const char* line)
	{
		si.SetStringValue("AutoTune", fmt::format("Change.{}", index).c_str(), line);
	}
} // namespace

// A game's file holds a key only where the player set it for that game, so an old on/off key there is the player's
// choice and becomes On or Off.
TEST(GameThreadChoicesMigration, ThePlayersOldOnOrOffBecomesOnOrOff)
{
	for (const bool on : {false, true})
	{
		MemorySettingsInterface si;
		si.SetBoolValue(kSpeed, "vuThread", on);
		si.SetBoolValue(kSpeed, "iopThread", on);
		si.SetIntValue("EmuCore/GS", "GSBackThreadMode", on ? 3 : 0);
		EXPECT_TRUE(VMManager::Internal::MigrateGameSettings(si));

		const ThreadSetting want = on ? ThreadSetting::On : ThreadSetting::Off;
		EXPECT_EQ(ChoiceIn(si, kSpeed, "VU1ThreadChoice"), want);
		EXPECT_EQ(ChoiceIn(si, kSpeed, "IOPThreadChoice"), want);
		EXPECT_EQ(ChoiceIn(si, "EmuCore/GS", "GSSplitChoice"), want) << "GSBackThreadMode: 0 off, any other value on";
		EXPECT_FALSE(si.ContainsValue(kSpeed, "vuThread"));
		EXPECT_FALSE(si.ContainsValue(kSpeed, "iopThread"));
		EXPECT_FALSE(si.ContainsValue("EmuCore/GS", "GSBackThreadMode"));
	}
}

TEST(GameThreadChoicesMigration, AKeyTheFileDoesNotHaveIsNotCreated)
{
	MemorySettingsInterface si;
	si.SetBoolValue(kSpeed, "vuThread", false);
	si.SetIntValue(kSpeed, "EECycleRate", 1);
	EXPECT_TRUE(VMManager::Internal::MigrateGameSettings(si));
	EXPECT_EQ(ChoiceIn(si, kSpeed, "VU1ThreadChoice"), ThreadSetting::Off);
	EXPECT_FALSE(si.ContainsValue(kSpeed, "IOPThreadChoice"));
	EXPECT_FALSE(si.ContainsValue("EmuCore/GS", "GSSplitChoice"));
	EXPECT_EQ(si.GetIntValue(kSpeed, "EECycleRate", 0), 1);

	MemorySettingsInterface untouched;
	untouched.SetIntValue(kSpeed, "VU1ThreadChoice", static_cast<int>(ThreadSetting::On));
	EXPECT_FALSE(VMManager::Internal::MigrateGameSettings(untouched)) << "nothing old in it";
	EXPECT_EQ(ChoiceIn(untouched, kSpeed, "VU1ThreadChoice"), ThreadSetting::On);
}

TEST(GameThreadChoicesMigration, AChoiceAlreadyInTheFileStays)
{
	MemorySettingsInterface si;
	si.SetBoolValue(kSpeed, "vuThread", false);
	si.SetIntValue(kSpeed, "VU1ThreadChoice", static_cast<int>(ThreadSetting::Auto));
	EXPECT_TRUE(VMManager::Internal::MigrateGameSettings(si));
	EXPECT_EQ(ChoiceIn(si, kSpeed, "VU1ThreadChoice"), ThreadSetting::Auto);
	EXPECT_FALSE(si.ContainsValue(kSpeed, "vuThread"));
}

// Auto-tune wrote iopThread and GSBackThreadMode into a game's file. A value its record says it wrote is not the
// player's: the key goes, and what the player had before auto-tune comes back.
TEST(GameThreadChoicesMigration, AValueAutoTuneWroteIsNotThePlayers)
{
	MemorySettingsInterface si;
	si.SetBoolValue(kSpeed, "iopThread", true);
	si.SetIntValue("EmuCore/GS", "GSBackThreadMode", 1);
	WriteAutoTuneChange(si, 0, "iop-thread|EmuCore/Speedhacks|iopThread|~|true|0.1200");
	WriteAutoTuneChange(si, 1, "gs-back-thread|EmuCore/GS|GSBackThreadMode|=0|1|0.0700");
	EXPECT_TRUE(VMManager::Internal::MigrateGameSettings(si));

	EXPECT_FALSE(si.ContainsValue(kSpeed, "IOPThreadChoice")) << "the file had no key before auto-tune";
	EXPECT_EQ(ChoiceIn(si, "EmuCore/GS", "GSSplitChoice"), ThreadSetting::Off) << "the player's 0 before auto-tune";
	EXPECT_FALSE(si.ContainsValue(kSpeed, "iopThread"));
	EXPECT_FALSE(si.ContainsValue("EmuCore/GS", "GSBackThreadMode"));
}

TEST(GameThreadChoicesMigration, AValueThePlayerChangedAfterAutoTuneIsThePlayers)
{
	MemorySettingsInterface si;
	si.SetBoolValue(kSpeed, "iopThread", false);
	WriteAutoTuneChange(si, 0, "iop-thread|EmuCore/Speedhacks|iopThread|~|true|0.1200");
	EXPECT_TRUE(VMManager::Internal::MigrateGameSettings(si));
	EXPECT_EQ(ChoiceIn(si, kSpeed, "IOPThreadChoice"), ThreadSetting::Off);
}

#ifndef _WIN32
#include "INISettingsInterface.h"
#include "common/FileSystem.h"
#include <cstdlib>
#include <filesystem>

TEST(GameIniEdit, OnlyMissingFilesStartEmpty)
{
	char pattern[] = "/tmp/armsx2-ini-XXXXXX";
	ASSERT_NE(mkdtemp(pattern), nullptr);
	const std::string path = std::string(pattern) + "/game.ini";
	{
		INISettingsInterface ini(path);
		ASSERT_TRUE(ini.LoadForEdit());
		ini.SetStringValue("Patches", "Enable", "Wide");
		ASSERT_TRUE(ini.Save());
	}
	{
		INISettingsInterface ini(path);
		ASSERT_TRUE(ini.LoadForEdit());
		EXPECT_TRUE(ini.ContainsValue("Patches", "Enable"));
		ini.ClearSection("Patches");
		// An abandoned edit must not commit in the destructor.
	}
	INISettingsInterface check(path);
	ASSERT_TRUE(check.Load());
	EXPECT_TRUE(check.ContainsValue("Patches", "Enable"));

	const std::string damaged = "[Patches]\nEnable = Wide\n[broken\n";
	ASSERT_TRUE(FileSystem::WriteStringToFile(path.c_str(), damaged));
	EXPECT_FALSE(INISettingsInterface(path).LoadForEdit());
	EXPECT_EQ(FileSystem::ReadFileToString(path.c_str()), damaged);
	std::filesystem::remove(path);
	std::filesystem::create_symlink("missing", path);
	EXPECT_FALSE(INISettingsInterface(path).LoadForEdit());
	std::filesystem::remove(path);
	std::filesystem::create_directory(path);
	EXPECT_FALSE(INISettingsInterface(path).LoadForEdit());
	std::filesystem::remove_all(pattern);
}
#endif
