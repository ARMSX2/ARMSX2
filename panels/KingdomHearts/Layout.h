// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// In Kingdom Hearts Points holds the name of the room first, in ASCII, four characters to a value with the first lowest. Then
	/// comes what the shortcuts on the triangle, the square and the cross cast, a row of the picture "names" each, or 0, with
	/// HEARTS_READY while there is enough magic for it.
	inline constexpr u32 HEARTS_PLACE = 0, HEARTS_PLACE_SIZE = 6;
	inline constexpr u32 HEARTS_SHORTCUTS_AT = HEARTS_PLACE + HEARTS_PLACE_SIZE, HEARTS_SHORTCUTS = 3;
	inline constexpr s32 HEARTS_READY = 0x10000;
	inline constexpr s32 HEARTS_DANGER = 0x1000; // so little health that the game's gauge turns red

	/// After them come HEARTS_MEMBER_SIZE values for each of the party, whose places have a bit in Members. An item is a row of
	/// the picture "names", HEARTS_FIRST_ITEM rows after its number, which is 0 for an empty place.
	inline constexpr u32 HEARTS_MEMBERS = HEARTS_SHORTCUTS_AT + HEARTS_SHORTCUTS;
	inline constexpr u32 HEARTS_PARTY = 3;
	inline constexpr u32 HEARTS_SLOTS = 8;
	inline constexpr s32 HEARTS_MOST = 255; // points of health or magic
	inline constexpr u32 HEARTS_FIRST_ITEM = 30;
	inline constexpr u32 HEARTS_NAMES = HEARTS_FIRST_ITEM + 256;
	enum HeartsMember : u32
	{
		HEARTS_HEALTH, // what is left in the high half, and at most
		HEARTS_MAGIC,
		HEARTS_WHO, // the number of the person, 0 for the one who is played, from bit 8 which portrait shows, HEARTS_DANGER, from bit 16 the level
		HEARTS_CHARGE, // how much of the next point of magic has come back, in degrees of the gauge
		HEARTS_NEXT, // the experience to the next level
		HEARTS_POWER, // strength in the high half, and defence
		HEARTS_WEAPON, // an item, from bit 8 how many places there are for accessories, and from bit 16 for items
		HEARTS_WORN, // the accessories, four to a value
		HEARTS_ITEMS = HEARTS_WORN + HEARTS_SLOTS / 4,
		HEARTS_MEMBER_SIZE = HEARTS_ITEMS + HEARTS_SLOTS / 4,
	};

	/// Then how many marks of each trinity the party has used, with how many there are in the low half, or 0 for one that they
	/// have not learned. Secrets counts the puppies.
	inline constexpr u32 HEARTS_TRINITIES_AT = HEARTS_MEMBERS + HEARTS_PARTY * HEARTS_MEMBER_SIZE;
	inline constexpr u32 HEARTS_TRINITIES = 5;
}
