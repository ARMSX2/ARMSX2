// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	// In Rogue Galaxy Points holds the party, the name of the place and the marks on the game's map instead. East and North
	// are there in fractions of the map's cells, from its middle, and Selected is the one the player controls, as in ROGUE_WHO.

	/// What Points holds for each of the party, one after the other.
	enum RogueMember : u32
	{
		ROGUE_WHO, // from 1 in the game's own order of its characters, or 0 when nobody is there
		ROGUE_LEVEL,
		ROGUE_HEALTH,
		ROGUE_HEALTH_CAP,
		ROGUE_ABILITY, // the points that abilities cost
		ROGUE_ABILITY_CAP,
		ROGUE_EXPERIENCE, // since the last level
		ROGUE_NEEDED, // from the last level to the next
		ROGUE_ACTION, // up to ROGUE_FULL_ACTION
		ROGUE_MEMBER_SIZE,
	};
	inline constexpr u32 ROGUE_PARTY = 3;
	inline constexpr s32 ROGUE_FULL_ACTION = 1000;
	inline constexpr s32 ROGUE_MOST_LEVEL = 99;

	/// The place's name, four characters to a value with the first lowest and zeros after the last.
	inline constexpr u32 ROGUE_NAME = ROGUE_PARTY * ROGUE_MEMBER_SIZE;
	inline constexpr u32 ROGUE_NAME_SIZE = 10;

	/// Nearby marks, a value each: the RogueMark in the four highest bits, then two signed numbers of 14 bits, how far it is
	/// to the east and to the north of the map's middle. A cell of the map has ROGUE_CELL of these.
	inline constexpr u32 ROGUE_MARKS = ROGUE_NAME + ROGUE_NAME_SIZE;
	inline constexpr s32 ROGUE_CELL = 50;

	enum class RogueMark : u32
	{
		Goal,
		Transporter,
		NewTransporter, // one that was not used yet
		Door,
	};
}
