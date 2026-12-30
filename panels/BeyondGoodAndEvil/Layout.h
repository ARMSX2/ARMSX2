// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// What Points begins with in Beyond Good & Evil: whom the player moves, by the game's own numbers, who is with them, or -1, the
	/// half hearts that one has and can have, the pearls, how many floors the map has, how many kinds of animals she has
	/// photographed, and the first of her things.
	inline constexpr u32 HILLYS_PLAYED = 0, HILLYS_FRIEND = 1, HILLYS_FRIEND_HEALTH = 2, HILLYS_FRIEND_CAPACITY = 3;
	inline constexpr u32 HILLYS_PEARLS = 4, HILLYS_FLOORS = 5, HILLYS_ANIMALS = 6, HILLYS_THINGS = 7;
	inline constexpr u32 HILLYS_MOST_THINGS = 40;
}
