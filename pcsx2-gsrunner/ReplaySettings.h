// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

class SettingsInterface;

/// The settings a replay runs with, laid over the app's defaults in the order of these functions.
struct ReplaySettings
{
	/// Log to the terminal. PCSX2_NOCONSOLE=1 turns it off.
	bool console = true;
	/// -vsync: present in FIFO mode.
	bool vsync = false;

	/// Before the command line is read.
	void BeforeCommandLine(SettingsInterface& si) const;

	/// -ini: takes the [EmuCore/GS] keys of a settings file.
	static void LoadFile(SettingsInterface& si, const SettingsInterface& file);

	/// After the whole command line is read.
	void AfterCommandLine(SettingsInterface& si) const;

	/// Whether the replay starts without the frame limiter, given the finished settings.
	static bool StartUnlimited(const SettingsInterface& si);
};
