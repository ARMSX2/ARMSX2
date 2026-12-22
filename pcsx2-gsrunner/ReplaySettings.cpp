// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "ReplaySettings.h"

#include "pcsx2/Config.h"
#include "pcsx2/SIO/Pad/Pad.h"
#include "pcsx2/VMManager.h"

#include "common/Console.h"
#include "common/MemorySettingsInterface.h"

#include "fmt/format.h"

#include <utility>

// The runner's own choices among the [EmuCore/GS] keys an -ini file can hold.
static void SetOwnGSKeys(SettingsInterface& si)
{
	si.SetBoolValue("EmuCore/GS", "VsyncEnable", false);

	// Force screenshot quality settings to something more performant, overriding any defaults good for users.
	si.SetIntValue("EmuCore/GS", "ScreenshotFormat", static_cast<int>(GSScreenshotFormat::PNG));
	si.SetIntValue("EmuCore/GS", "ScreenshotQuality", 10);

	// and show some stats :)
	si.SetBoolValue("EmuCore/GS", "OsdShowFPS", true);
	si.SetBoolValue("EmuCore/GS", "OsdShowResolution", true);
	si.SetBoolValue("EmuCore/GS", "OsdShowGSStats", true);
}

void ReplaySettings::BeforeCommandLine(SettingsInterface& si) const
{
	SetOwnGSKeys(si);

	// The app's default is on; a measurement must not have worker threads compiling beside the run
	// unless it asks for them. -precompile-pipelines, -set and -ini can turn it back on.
	si.SetBoolValue("EmuCore/GS", "PrecompilePipelines", false);

	// ensure all input sources are disabled, we're not using them
	si.SetBoolValue("InputSources", "SDL", false);
	si.SetBoolValue("InputSources", "XInput", false);

	// we don't need any sound output, nor the audio device and its thread
	si.SetStringValue("SPU2/Output", "Backend", "Null");

	// none of the bindings are going to resolve to anything
	Pad::ClearPortBindings(si, 0);
	si.ClearSection("Hotkeys");

	// force logging
	si.SetBoolValue("Logging", "EnableSystemConsole", console);
	si.SetBoolValue("Logging", "EnableTimestamps", true);
	si.SetBoolValue("Logging", "EnableVerbose", true);

	// remove memory cards, so we don't have sharing violations
	for (u32 i = 0; i < 2; i++)
	{
		si.SetBoolValue("MemoryCards", fmt::format("Slot{}_Enable", i + 1).c_str(), false);
		si.SetStringValue("MemoryCards", fmt::format("Slot{}_Filename", i + 1).c_str(), "");
	}
}

void ReplaySettings::LoadFile(SettingsInterface& si, const SettingsInterface& file)
{
	MemorySettingsInterface own;
	SetOwnGSKeys(own);

	for (const auto& [key, value] : file.GetKeyValueList("EmuCore/GS"))
	{
		if (!own.ContainsValue("EmuCore/GS", key.c_str()))
			si.SetStringValue("EmuCore/GS", key.c_str(), value.c_str());
	}
}

void ReplaySettings::LogToFile(SettingsInterface& si, std::string path)
{
	// The settings are applied when the VM starts, and lines are written before that.
	Log::SetTimestampsEnabled(false);
	VMManager::Internal::SetFileLogPath(std::move(path));
	si.SetBoolValue("Logging", "EnableFileLogging", true);
	si.SetBoolValue("Logging", "EnableTimestamps", false);
}

void ReplaySettings::AfterCommandLine(SettingsInterface& si) const
{
	if (!vsync)
		return;

	// DisableMailboxPresentation too: GetEffectiveVSyncMode() returns Mailbox when VsyncEnable=true unless this is set.
	si.SetBoolValue("EmuCore/GS", "VsyncEnable", true);
	si.SetBoolValue("EmuCore/GS", "DisableMailboxPresentation", true);
}

bool ReplaySettings::StartUnlimited(const SettingsInterface& si)
{
	return !si.GetBoolValue("EmuCore/GS", "VsyncEnable", false);
}
