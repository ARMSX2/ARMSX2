// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// In Sly Cooper Points holds a value for each of the THIEF_LEVELS levels of THIEF_WORLDS worlds first, bits of ThiefLevel.
	/// Then comes one for each world, bits of ThiefWorld and how many keys (from bit 8), pages out of vaults (from bit 16) and
	/// sprints (from bit 24) he has there. At the end is what the level counts of its own, such as time that is left or how many
	/// chickens are caught: for each of the THIEF_EXTRAS a sign, the number and of how many, or 0. The sign is the letter that the game
	/// has its icon under, or THIEF_CLOCK with the time in tenths of a second, or THIEF_BOSS with what he has left of a life in
	/// percent and how many lives after that, or THIEF_HEALTH with the parts of a bar that are left, or 0 for none. Money is -1 in a level without coins.
	inline constexpr u32 THIEF_WORLDS = 5;
	inline constexpr u32 THIEF_LEVELS = 9;
	inline constexpr u32 THIEF_WORLDS_AT = THIEF_WORLDS * THIEF_LEVELS;
	inline constexpr s32 THIEF_HIDEOUT = THIEF_WORLDS + 1;
	inline constexpr int THIEF_MOVES = 7;
	inline constexpr u32 THIEF_EXTRAS_AT = THIEF_WORLDS_AT + THIEF_WORLDS;
	inline constexpr u32 THIEF_EXTRAS = 4;
	inline constexpr u32 THIEF_EXTRA_SIZE = 3;
	inline constexpr s32 THIEF_CLOCK = 'T';
	inline constexpr s32 THIEF_BOSS = 'z';
	inline constexpr s32 THIEF_HEALTH = 's';
	inline constexpr s32 THIEF_BOSS_LIVES = 4; // at most, each with a face of its own
	static_assert(THIEF_EXTRAS_AT + THIEF_EXTRAS * THIEF_EXTRA_SIZE <= POINT_COUNT);

	enum ThiefLevel : u32
	{
		THIEF_VISITED = 1, // the first four as the game has them
		THIEF_KEY = 2,
		THIEF_VAULT = 4,
		THIEF_SPRINT = 8,
		THIEF_HAS = 16, // times one of the three before: the level has one to get
		THIEF_OPEN = 256, // the game has it on its map
		THIEF_BEST = 0x10000, // times the best time of the sprint, in tenths of a second
	};

	enum ThiefWorld : u32
	{
		THIEF_KNOWN = 1, // he has been there
		THIEF_GATE = 2, // the second part of its middle level is open
	};

	/// The picture "names" has THIEF_NAME characters in ASCII for each of the worlds, then for each of the levels, and at the end for
	/// Paris and the hideout, with a 0 after the last character, and "places1" and so on a row for each part of the world's map: the
	/// levels in their order, the second part of the middle one, and the van. Each has the part's place in thousandths of the map
	/// (left, top, right, bottom) and the point where the game marks it.
	inline constexpr u32 THIEF_NAME = 24;
	inline constexpr u32 THIEF_PARTS = THIEF_LEVELS + 2;
}
