// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// In Devil May Cry Points holds how many he has of the DANTE_ITEMS, which are vital stars, devil stars, untouchables, holy water,
	/// yellow orbs and fragments of a blue orb, then the goal's place on the map in its units and its floor, or DANTE_NO_GOAL, the
	/// flags of the doors that can be locked, 32 to a value with the highest bit first, and up to DANTE_KEYS_MOST other things in
	/// his bag, with the game's group in the second byte and the number in the first. 0 ends that list.
	inline constexpr u32 DANTE_ITEMS = 6, DANTE_GOAL = DANTE_ITEMS, DANTE_LOCKS = DANTE_GOAL + 3, DANTE_LOCK_WORDS = 2;
	inline constexpr u32 DANTE_KEYS = DANTE_LOCKS + DANTE_LOCK_WORDS, DANTE_KEYS_MOST = 16;
	inline constexpr s32 DANTE_NO_GOAL = -100;
	inline constexpr u32 DANTE_STAGE_SHIFT = 8, DANTE_MISSION_SHIFT = 16; // of the part of the game and of the mission in Scene
	inline constexpr u32 DANTE_OTHER_OUTLINE = 8; // a bit of the part: a room of the garden has another outline then
}
