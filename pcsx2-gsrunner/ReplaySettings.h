// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include <string>

class SettingsInterface;

/// The settings a replay runs with. The runner's own choices go over the app's defaults first and the command line goes
/// over both, so a flag or -set can change any of them.
struct ReplaySettings
{
	/// Log to the terminal. PCSX2_NOCONSOLE=1 turns it off.
	bool console = true;
	/// -vsync: present in FIFO mode.
	bool vsync = false;

	/// The runner's own choices. Before the command line is read.
	void BeforeCommandLine(SettingsInterface& si) const;

	/// -ini: takes the [EmuCore/GS] keys of a settings file, except the runner's own choices. The file is usually a
	/// player's: it says how to draw, not how a replay presents and captures.
	static void LoadFile(SettingsInterface& si, const SettingsInterface& file);

	/// -logfile: sends the log to a file, and turns the timestamps off in the settings so that two logs can be compared.
	static void LogToFile(SettingsInterface& si, std::string path);

	/// What a flag decides over everything else. After the whole command line is read.
	void AfterCommandLine(SettingsInterface& si) const;

	/// Whether the replay starts without the frame limiter, given the finished settings: always, unless vsync is on.
	static bool StartUnlimited(const SettingsInterface& si);
};
