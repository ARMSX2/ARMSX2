// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// In Devil May Cry 2 Points holds how many there are of each thing, by the game's own numbers, then which heart is in each place
	/// of the amulet, from 1, or 0, how far the four guns and the four swords have got, and two bits for each part of the map, which are
	/// 2 where one is, 1 where one has been, or 0.
	inline constexpr u32 HUNTER_THINGS = 48, HUNTER_HEART = HUNTER_THINGS, HUNTER_HEARTS = 3, HUNTER_LEVEL = HUNTER_HEART + HUNTER_HEARTS;
	inline constexpr u32 HUNTER_LEVELS = 8, HUNTER_AREA = HUNTER_LEVEL + HUNTER_LEVELS, HUNTER_AREAS = 10;
	inline constexpr u32 HUNTER_PERSON_SHIFT = 8, HUNTER_SWORDS_SHIFT = 12; // in Scene
}
