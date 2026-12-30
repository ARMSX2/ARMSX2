// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// In Battlefield 2: Modern Combat Points holds what he carries first, Weapons of them: the number of its picture, the rounds in
	/// it and the rounds he has for it.
	inline constexpr u32 COMBAT_WEAPONS = 0, COMBAT_WEAPON_MOST = 5;
	inline constexpr u32 COMBAT_PICTURES = 64; // of weapons
	inline constexpr u32 COMBAT_ROUNDS_SHIFT = 6, COMBAT_NO_ROUNDS = 0x3ff; // for one that needs none
	inline constexpr u32 COMBAT_SPARE_SHIFT = 16, COMBAT_NO_SPARE = 0x3fff;

	/// Then come Nearby marks, COMBAT_MARK_SIZE values each: the place like East (high half) and North, and what it is. That is a
	/// CombatMark, how much it has faded, up to 15, and for a vehicle its type, whose it is and the way it faces, like Facing, or the
	/// colour of an arrow, 4 bits each for red, green and blue. A mark beyond the radar's reach is on its edge.
	inline constexpr u32 COMBAT_MARKS = COMBAT_WEAPONS + COMBAT_WEAPON_MOST, COMBAT_MARK_SIZE = 2;
	inline constexpr u32 COMBAT_MARK_MOST = (POINT_COUNT - COMBAT_MARKS) / COMBAT_MARK_SIZE;
	inline constexpr u32 COMBAT_TYPE_SHIFT = 3, COMBAT_TYPES = 15, COMBAT_FIXED_GUN = 13;
	inline constexpr u32 COMBAT_BEYOND = 0x80;
	inline constexpr u32 COMBAT_FADE_SHIFT = 8;
	inline constexpr u32 COMBAT_SIDE_SHIFT = 12;
	inline constexpr u32 COMBAT_FACING_SHIFT = 16;
	inline constexpr u32 COMBAT_COLOUR_SHIFT = 16;
	enum CombatMark : u32
	{
		COMBAT_SOLDIER = 1,
		COMBAT_VEHICLE,
		COMBAT_ARROW, // a goal
		COMBAT_BLIP,
		COMBAT_GATE, // of a race, whose type is what comes next: the first two are an outer one and the next one of these
	};
	enum CombatSide : u32
	{
		COMBAT_FRIENDS,
		COMBAT_FOES,
		COMBAT_NOBODYS,
		COMBAT_CHOSEN, // one that the game points out
	};

	/// The game's gauge of how the battle goes: a ring, whose part for his own side is in percent, and six wedges, of which some are
	/// lit. The rest of the ring is that of the foes, or nobody's. TimeLeft is what it counts down in some missions, or 0.
	enum CombatEffort : u32
	{
		COMBAT_EFFORT_RING = 1,
		COMBAT_EFFORT_FOES = 2,
		COMBAT_EFFORT_WEDGES = 4,
		COMBAT_WEDGE_SHIFT = 4,
		COMBAT_RING_SHIFT = 8,
	};

	inline constexpr u32 COMBAT_SEATS = 8;
	inline constexpr u32 COMBAT_GOALS = 15, COMBAT_LINE = 64; // characters of a line
}
