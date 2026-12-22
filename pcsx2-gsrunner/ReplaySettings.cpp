// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "ReplaySettings.h"

#include "pcsx2/Config.h"
#include "pcsx2/SIO/Pad/Pad.h"

#include "common/SettingsInterface.h"

#include "fmt/format.h"

void ReplaySettings::BeforeCommandLine(SettingsInterface& si) const
{
	// The app's default is on; a measurement must not have worker threads compiling beside the run
	// unless it asks for them. -precompile-pipelines, -set and -ini can turn it back on.
	si.SetBoolValue("EmuCore/GS", "PrecompilePipelines", false);
}

void ReplaySettings::LoadFile(SettingsInterface& si, const SettingsInterface& file)
{
	for (const auto& [key, value] : file.GetKeyValueList("EmuCore/GS"))
		si.SetStringValue("EmuCore/GS", key.c_str(), value.c_str());
}

void ReplaySettings::AfterCommandLine(SettingsInterface& si) const
{
	// complete as quickly as possible
	si.SetBoolValue("EmuCore/GS", "FrameLimitEnable", vsync);
	si.SetIntValue("EmuCore/GS", "VsyncEnable", vsync);
	// -vsync needs DisableMailboxPresentation too: GetEffectiveVSyncMode() returns
	// Mailbox when VsyncEnable=true unless this is set.
	if (vsync)
		si.SetBoolValue("EmuCore/GS", "DisableMailboxPresentation", true);

	// Force screenshot quality settings to something more performant, overriding any defaults good for users.
	si.SetIntValue("EmuCore/GS", "ScreenshotFormat", static_cast<int>(GSScreenshotFormat::PNG));
	si.SetIntValue("EmuCore/GS", "ScreenshotQuality", 10);

	// ensure all input sources are disabled, we're not using them
	si.SetBoolValue("InputSources", "SDL", false);
	si.SetBoolValue("InputSources", "XInput", false);

	// we don't need any sound output
	si.SetStringValue("SPU2/Output", "OutputModule", "nullout");

	// none of the bindings are going to resolve to anything
	Pad::ClearPortBindings(si, 0);
	si.ClearSection("Hotkeys");

	// force logging
	si.SetBoolValue("Logging", "EnableSystemConsole", console);
	si.SetBoolValue("Logging", "EnableTimestamps", true);
	si.SetBoolValue("Logging", "EnableVerbose", true);

	// and show some stats :)
	si.SetBoolValue("EmuCore/GS", "OsdShowFPS", true);
	si.SetBoolValue("EmuCore/GS", "OsdShowResolution", true);
	si.SetBoolValue("EmuCore/GS", "OsdShowGSStats", true);

	// remove memory cards, so we don't have sharing violations
	for (u32 i = 0; i < 2; i++)
	{
		si.SetBoolValue("MemoryCards", fmt::format("Slot{}_Enable", i + 1).c_str(), false);
		si.SetStringValue("MemoryCards", fmt::format("Slot{}_Filename", i + 1).c_str(), "");
	}
}

bool ReplaySettings::StartUnlimited(const SettingsInterface& si)
{
	return false;
}
