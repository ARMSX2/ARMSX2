// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The emulator's side of the gauges on the second screen (com.armsx2.gamepanel): which game's panel is up, a sample
// of its values when the app asks for one, and its pictures. Everything declared here is called on the emulator thread.

#pragma once

#include "common/Pcsx2Defs.h"

#include <string_view>

namespace GamePanelHost
{
	/// A program has started. A game has a panel only while its disc's own program runs.
	void OnGameChanged(std::string_view elf_override, std::string_view disc_serial, u32 disc_crc, u32 current_crc);

	/// A state is about to be loaded: what was read or requested before belongs to another moment of the game.
	void OnStateLoading();
	void OnStateLoaded();

	/// A state is about to be saved. Puts back what the panel has taken off the game's own display, so that the state
	/// is the same as without the panel. The next Update takes it off again.
	void OnStateSaving();

	void OnVMDestroyed();

	/// Takes a sample if the app has asked for one, at most every 50 ms, and keeps the game's own display in line with
	/// what the panel replaces.
	void Update();
}
