// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// In Onimusha: Dawn of Dreams Points begins with the parts of the map that they have been to: 32 rows, each with a bit for each of its 32
	/// parts. Then it has six numbers for each hero, first for the one that one plays: health, magic and power, each with the most there can be
	/// in the high half; the level, from bit 8 on that of the weapon and from bit 16 on its element; the place on the map; and the experience
	/// that is missing for the next level. The place is 0 when there is none, or 1, the direction from bit 1 on, clockwise from the upper edge,
	/// and the place on the map's picture in quarters of its dots, across from bit 10 on and down from bit 21 on. After them there are the
	/// things that can be used up, two in each number: which it is, and from bit 8 on how many.
	inline constexpr u32 DAWN_ROWS = 32, DAWN_HERO = 32, DAWN_HEROES = 2, DAWN_HERO_SIZE = 6, DAWN_THING = DAWN_HERO + DAWN_HEROES * DAWN_HERO_SIZE, DAWN_THINGS = 40;
	inline constexpr s32 DAWN_NO_MAP = 63, DAWN_WHO_SHIFT = 6, DAWN_WHO_BITS = 9, DAWN_NOBODY = 5; // in Scene
	inline constexpr s32 DAWN_ORDERS = 4;
	inline constexpr u32 DAWN_ORDER_NAMES = 0x1000; // the numbers of the orders among the names, as the things have theirs
	static_assert(DAWN_THING + DAWN_THINGS / 2 <= POINT_COUNT);
}
