// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// Where one is in Digital Devil Saga 2. Not every place has a map.
	enum Dds2Place : s32
	{
		DDS2_PLACE = 1,
		DDS2_DUNGEON,
		DDS2_FIGHT,
	};

	/// Points starts with the party of Digital Devil Saga 2, DDS2_MEMBER_SIZE values for each of Members.
	enum Dds2Member : u32
	{
		DDS2_HEALTH, // left (high half) and at most
		DDS2_MAGIC, // the same for MP
		DDS2_STATES, // the game's bits of what is the matter, then who it is (from bit DDS2_WHO_SHIFT, 1 is Serph) and the level (from DDS2_LEVEL_SHIFT)
		DDS2_MISSING, // karma to the next level, or 0
		DDS2_MANTRA, // the number of the mantra that is being learned, or 0
		DDS2_ATMA, // the points that it has so far
		DDS2_MEMBER_SIZE,
	};
	inline constexpr u32 DDS2_PARTY = 5;
	inline constexpr u32 DDS2_WHO_SHIFT = 16, DDS2_LEVEL_SHIFT = 20;
	inline constexpr s32 DDS2_FIGHTS = 1 << 28; // with the states: one of the three who fight
	inline constexpr u32 DDS2_ORDER_SHIFT = 29; // and while it is the player's turn, when it is his: 1 is now, 3 is the last, 0 is not known
	inline constexpr u32 DDS2_TURN_ICONS = 8;
	inline constexpr s32 DDS2_ENEMIES_TURN = 1 << 16; // with TurnIcons: they are the enemies'
	/// Then the names of the area and of the part of it, in ASCII, four characters to a value with the first one lowest.
	inline constexpr u32 DDS2_AREA_AT = DDS2_PARTY * DDS2_MEMBER_SIZE, DDS2_AREA_SIZE = 6;
	inline constexpr u32 DDS2_NAME_AT = DDS2_AREA_AT + DDS2_AREA_SIZE, DDS2_NAME_SIZE = 7;
	/// Then, in a fight, the skills of the one whose turn it is: the number, what it takes (from bit 16) and DDS2_TAKES_HEALTH.
	inline constexpr u32 DDS2_SKILLS_AT = DDS2_NAME_AT + DDS2_NAME_SIZE, DDS2_SKILLS = 8;
	inline constexpr s32 DDS2_TAKES_HEALTH = 1 << 30;
}
