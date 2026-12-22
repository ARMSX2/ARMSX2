// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The settings pcsx2-gsrunner replays a dump with: its own choices over the app's defaults, and the command line over
// both. Read back through Pcsx2Config, so a key the emulator does not know counts as not set.

#include <gtest/gtest.h>

#include "pcsx2-gsrunner/ReplaySettings.h"

#include "Config.h"
#include "VMManager.h"

#include "common/Console.h"
#include "common/FileSystem.h"
#include "common/MemorySettingsInterface.h"
#include "common/Path.h"
#include "common/SettingsWrapper.h"

#include <functional>
#include <string>

namespace
{
	using CommandLine = std::function<void(MemorySettingsInterface&)>;

	struct Replay
	{
		MemorySettingsInterface si;
		Pcsx2Config config;
		bool unlimited = false;
	};

	/// Lays the settings down in the order the runner does. `command_line` stands in for the flags, which write
	/// straight into the settings.
	void Configure(Replay& replay, const CommandLine& command_line = {}, bool vsync = false)
	{
		VMManager::SetDefaultSettings(replay.si, false, true, false, false, false);

		ReplaySettings settings;
		settings.BeforeCommandLine(replay.si);
		if (command_line)
			command_line(replay.si);
		settings.vsync = vsync;
		settings.AfterCommandLine(replay.si);
		replay.unlimited = ReplaySettings::StartUnlimited(replay.si);

		SettingsLoadWrapper wrapper(replay.si);
		replay.config.LoadSave(wrapper);
	}
} // namespace

TEST(GSRunnerSettings, ReplayRunsWithoutTheFrameLimiter)
{
	Replay replay;
	Configure(replay);
	EXPECT_TRUE(replay.unlimited);
	EXPECT_FALSE(replay.config.GS.VsyncEnable);
}

TEST(GSRunnerSettings, ReplayOpensNoAudioDevice)
{
	Replay replay;
	Configure(replay);
	EXPECT_EQ(replay.config.SPU2.Backend, AudioBackend::Null);
}

TEST(GSRunnerSettings, SetOnTheCommandLineWinsOverTheRunnersOwnChoice)
{
	Replay replay;
	Configure(replay, [](MemorySettingsInterface& si) {
		si.SetStringValue("EmuCore/GS", "VsyncEnable", "true");
		si.SetStringValue("EmuCore/GS", "OsdShowGSStats", "false");
		si.SetStringValue("EmuCore/GS", "ScreenshotQuality", "50");
		si.SetStringValue("MemoryCards", "Slot1_Enable", "true");
		si.SetStringValue("SPU2/Output", "Backend", "SDL");
		si.SetStringValue("Logging", "EnableTimestamps", "false");
	});
	EXPECT_TRUE(replay.config.GS.VsyncEnable);
	EXPECT_FALSE(replay.config.GS.OsdShowGSStats);
	EXPECT_TRUE(replay.config.GS.OsdShowFPS);
	EXPECT_EQ(replay.config.GS.ScreenshotQuality, 50);
	EXPECT_TRUE(replay.config.Mcd[0].Enabled);
	EXPECT_FALSE(replay.config.Mcd[1].Enabled);
	EXPECT_EQ(replay.config.SPU2.Backend, AudioBackend::SDL);
	EXPECT_FALSE(replay.si.GetBoolValue("Logging", "EnableTimestamps", true));
}

TEST(GSRunnerSettings, VsyncPresentsInFifoAndKeepsTheFrameLimiter)
{
	Replay flag;
	Configure(flag, {}, true);
	EXPECT_FALSE(flag.unlimited);
	EXPECT_TRUE(flag.config.GS.VsyncEnable);
	EXPECT_TRUE(flag.config.GS.DisableMailboxPresentation);

	Replay set;
	Configure(set, [](MemorySettingsInterface& si) { si.SetStringValue("EmuCore/GS", "VsyncEnable", "true"); });
	EXPECT_FALSE(set.unlimited);
}

// An -ini file is usually a player's own. It says how to draw, not how the runner presents, captures or logs.
TEST(GSRunnerSettings, SettingsFileLeavesTheRunnersOwnChoices)
{
	MemorySettingsInterface file;
	file.SetBoolValue("EmuCore/GS", "VsyncEnable", true);
	file.SetBoolValue("EmuCore/GS", "OsdShowGSStats", false);
	file.SetIntValue("EmuCore/GS", "ScreenshotQuality", 90);
	file.SetBoolValue("EmuCore/GS", "PrecompilePipelines", true);
	file.SetFloatValue("EmuCore/GS", "upscale_multiplier", 3.0f);
	file.SetBoolValue("Logging", "EnableVerbose", false);

	Replay replay;
	Configure(replay, [&file](MemorySettingsInterface& si) { ReplaySettings::LoadFile(si, file); });
	EXPECT_FALSE(replay.config.GS.VsyncEnable);
	EXPECT_TRUE(replay.config.GS.OsdShowGSStats);
	EXPECT_EQ(replay.config.GS.ScreenshotQuality, 10);
	EXPECT_TRUE(replay.config.GS.PrecompilePipelines);
	EXPECT_EQ(replay.config.GS.UpscaleMultiplier, 3.0f);
	EXPECT_TRUE(replay.si.GetBoolValue("Logging", "EnableVerbose", false));
}

// Two logs are compared line by line, and the lines written while the command line is still being read, before any
// setting is applied, are part of them.
TEST(GSRunnerSettings, LogFileHasNoTimestampsFromItsFirstLine)
{
	const std::string path = Path::Combine(::testing::TempDir(), "gsrunner_settings_log.txt");
	const bool timestamps = Log::AreTimestampsEnabled();
	Log::SetTimestampsEnabled(true);

	Replay replay;
	Configure(replay, [&path](MemorySettingsInterface& si) {
		ReplaySettings::LogToFile(si, path);
		Console.WriteLn("the next argument");
	});

	VMManager::Internal::SetFileLogPath({}); // closes the file
	Log::SetTimestampsEnabled(timestamps);
	EXPECT_EQ(FileSystem::ReadFileToString(path.c_str()).value_or(""), "the next argument\n");
	EXPECT_FALSE(replay.si.GetBoolValue("Logging", "EnableTimestamps", true));
	FileSystem::DeleteFilePath(path.c_str());
}
