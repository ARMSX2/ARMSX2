// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// In Black Points holds up to BLACK_WEAPONS weapons first, Weapons of them, in the order he carries them. Each has
	/// BLACK_WEAPON_SIZE values: the rounds in it (high half) and at most, the rounds he carries for it (high half) and a bit
	/// for each thing it has, and its name. Then come texts of the game, in the player's language, and counts, from these
	/// places on. The texts are in UTF-8, four bytes to a value with the first lowest and zeros after the last.
	inline constexpr u32 BLACK_WEAPONS = 2;
	inline constexpr u32 BLACK_WEAPON_SIZE = 7;
	inline constexpr u32 BLACK_FIRE_MODE = BLACK_WEAPONS * BLACK_WEAPON_SIZE; // of the weapon in hand, when it has several
	inline constexpr u32 BLACK_ROUNDS = BLACK_FIRE_MODE + 7; // what the rounds in it are called
	inline constexpr u32 BLACK_OBJECTIVE = BLACK_ROUNDS + 6; // the primary objective he is at, or that there is none
	inline constexpr u32 BLACK_LEVEL = BLACK_OBJECTIVE + 16;
	inline constexpr u32 BLACK_DIFFICULTY = BLACK_LEVEL + 8;
	inline constexpr u32 BLACK_COUNTS = BLACK_DIFFICULTY + 6; // of each kind of secondary objective: achieved (high half) and all
	inline constexpr u32 BLACK_KINDS = 5; // destruction, blackmail, intel, recon and armament
	/// How much of the primary objective is done (high half) and all of it, 0 where it has no parts, or -1 without an objective.
	inline constexpr u32 BLACK_PARTS = BLACK_COUNTS + BLACK_KINDS;
	inline constexpr u32 BLACK_SWITCHES = 1; // whether it can fire in several ways
	inline constexpr u32 BLACK_HAS_SUPPRESSOR = 2;
	inline constexpr u32 BLACK_SUPPRESSED = 4;
	inline constexpr u32 BLACK_KIND_SHIFT = 8; // from this bit on, the kind of weapon, whose picture is "weapon" and that number
	inline constexpr s32 BLACK_MOST_PACKS = 3; // that he can carry
}
