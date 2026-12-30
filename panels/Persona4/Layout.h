// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// Where the hero of Persona 4 is.
	enum P4Place : s32
	{
		P4_TOWN = 1,
		P4_DUNGEON,
		P4_FIGHT,
	};

	/// Set in Day on a Sunday and on a holiday.
	inline constexpr s32 P4_HOLIDAY = 1 << 9;

	/// In Persona 4 Points starts with this for each of Members.
	enum P4Member : u32
	{
		P4_HEALTH, // left (high half) and at most
		P4_SPIRIT, // the same for SP
		P4_STATES, // a bit for each P4State, who it is (from bit P4_WHO_SHIFT, 1 is the hero) and the level (from P4_LEVEL_SHIFT)
		P4_MEMBER_SIZE,
	};
	inline constexpr u32 P4_PARTY = 4;
	inline constexpr u32 P4_WHO_SHIFT = 21, P4_LEVEL_SHIFT = 25;

	/// What can be the matter with somebody in a fight, by the game's own bits.
	enum class P4State : u32
	{
		Dizzy,
		Rage,
		Fear,
		Silence,
		Panic,
		Poison,
		Exhaustion,
		Enervation,
		Down = 20,
	};

	/// The skills of the persona that the hero has now, two to a value with the first in the lower half, 0 for none.
	inline constexpr u32 P4_SKILLS_AT = P4_PARTY * P4_MEMBER_SIZE;
	inline constexpr u32 P4_SKILLS = 8;

	/// Then the personas that he carries, in his order: the number, the level (from bit 9) and P4_IN_USE, or 0.
	inline constexpr u32 P4_STOCK_AT = P4_SKILLS_AT + P4_SKILLS / 2;
	inline constexpr u32 P4_STOCK = 12;
	inline constexpr s32 P4_IN_USE = 1 << 16;

	/// Then the name of the place, in ASCII, four characters to a value with the first lowest, up to a 0 or to the end.
	inline constexpr u32 P4_PLACE_AT = P4_STOCK_AT + P4_STOCK;
	inline constexpr u32 P4_PLACE_SIZE = 7;

	/// The rest goes by where he is. In a dungeon it starts with a bit for each cell of the floor's map that he has seen, two rows to
	/// a value with the upper one in the lower half and the left end in the lowest bit. Then come the chests on it and the shadows,
	/// two to a value, 0 for none. A place is 1 + the row and the column, both counted in parts of a cell.
	inline constexpr u32 P4_REST = P4_PLACE_AT + P4_PLACE_SIZE;
	inline constexpr u32 P4_COLUMNS = 16, P4_ROWS = 24;
	inline constexpr u32 P4_CELL_PARTS = 13;
	inline constexpr u32 P4_EXPLORED_AT = P4_REST;
	inline constexpr u32 P4_CHESTS_AT = P4_EXPLORED_AT + P4_ROWS / 2;
	inline constexpr u32 P4_CHESTS = 8;
	inline constexpr u32 P4_SHADOWS_AT = P4_CHESTS_AT + P4_CHESTS / 2;
	inline constexpr u32 P4_SHADOWS = 15;
	/// And at last, in one value, other people whom he can talk to there.
	inline constexpr u32 P4_PEOPLE_AT = P4_SHADOWS_AT + (P4_SHADOWS + 1) / 2;
	inline constexpr u32 P4_PEOPLE = 2;

	/// The numbers in the picture "cells" of its map have a bit for each side on which a cell goes on (up, left, down, right), from
	/// bit 4 on the same for its doors, but only down and right, from bit 8 on a P4Slant, and this for the stairs that he has come by.
	inline constexpr u32 P4_ENTRANCE = 1 << 11;

	/// Where a piece of the map of two by two cells goes at a slant.
	enum class P4Slant : u32
	{
		LeftDown = 1, // from the upper left cell to the right side of the lower right one
		LeftUp, // from the lower left cell to the right side of the upper right one
		UpRight, // from the top of the upper left cell to the bottom of the lower right one
		UpLeft, // from the top of the upper right cell to the bottom of the lower left one
	};

	/// In a fight it holds Nearby enemies, three values each: the number of the kind with the level (from bit 9), which is 0 where the
	/// game keeps it a secret, a P4Affinity for each element, three bits each, and the bits of each P4State.
	inline constexpr u32 P4_FOES_AT = P4_REST;
	inline constexpr u32 P4_FOES = 8;
	inline constexpr u32 P4_FOE_SIZE = 3;
	inline constexpr u32 P4_ELEMENTS = 7;

	enum class P4Affinity : u32
	{
		Usual,
		Weak,
		Strong,
		Null,
		Repel,
		Drain,
		Unknown,
	};

	/// Elsewhere it starts with the ranks of the hero's virtues, four bits each. Then come the social links, two to a value: the
	/// number of the arcana, the rank (from bit 5), and P4_REVERSED or P4_BROKEN.
	inline constexpr u32 P4_VIRTUES_AT = P4_REST;
	inline constexpr u32 P4_VIRTUES = 5;
	inline constexpr s32 P4_MOST_VIRTUE = 5;
	inline constexpr u32 P4_LINKS_AT = P4_VIRTUES_AT + 1;
	inline constexpr u32 P4_LINKS = 21;
	inline constexpr s32 P4_REVERSED = 1 << 9, P4_BROKEN = 1 << 10;
}
