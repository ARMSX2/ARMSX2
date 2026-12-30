// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// In Dirge of Cerberus Points holds DIRGE_GUN_SIZE values for each gun first. After his own three there is one that he only
	/// has for a while, like that of a turret, and it is empty unless Selected says that it is in his hands. An item is the number
	/// of its row in the picture "items", from 1, or 0 for none. The first two values have the items in the gun's slots, three each
	/// of 10 bits with the first low: the frame, the barrel, the scope, the option, the accessory and the ammunition. Then there
	/// are the rounds in the gun (high, or -1 when nobody counts them) and how many it holds (low), and what is left for it (high,
	/// or -1 when that never ends) with the form of its barrel (from bit 4) and of its frame (from bit 0) on the game's display.
	inline constexpr u32 DIRGE_OWN_GUNS = 3;
	inline constexpr u32 DIRGE_GUNS = DIRGE_OWN_GUNS + 1;
	inline constexpr u32 DIRGE_GUN_SIZE = 4;
	inline constexpr u32 DIRGE_SLOTS = 6;

	/// Then come Nearby marks of the map: what kind the game has them as (from bit 28), and the place (east from bit 14, north from
	/// bit 0, signed numbers of 14 bits) in the unit of East and North.
	inline constexpr u32 DIRGE_MARKS_AT = DIRGE_GUNS * DIRGE_GUN_SIZE;
	inline constexpr u32 DIRGE_MARKS = 8;

	/// Tasks things that the game counts, a value each: the number of its row in the picture "tasks" (from bit 24), how many there
	/// are (from bit 12) and how many there can be (from bit 0).
	inline constexpr u32 DIRGE_TASKS_AT = DIRGE_MARKS_AT + DIRGE_MARKS;
	inline constexpr u32 DIRGE_TASKS = 4;

	/// The rest is BagRows rows of the bag: how many he has (high), whether the thing is fitted to a gun, and the item.
	inline constexpr u32 DIRGE_ROWS_AT = DIRGE_TASKS_AT + DIRGE_TASKS;
	inline constexpr u32 DIRGE_ROWS = POINT_COUNT - DIRGE_ROWS_AT;
	inline constexpr s32 DIRGE_FITTED = 0x8000;

	/// The number of a map is made of the area's and of its own there, which is less than this.
	inline constexpr s32 DIRGE_MAPS = 16;
}
