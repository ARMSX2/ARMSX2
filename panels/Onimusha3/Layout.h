// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// In Onimusha 3 Points holds two bits for each room of the map first, in the order of the game's numbers for them: 0 for one that the
	/// map does not show, 1 for one that he has not been in, 2 for one that he has, and 3 where he is. Then it has the weapons of all heroes in
	/// the game's order, 0 for one that this hero does not have, else bit 0, how far it has got from bit 1 on, and the magic in it from bit 4
	/// on. After them there is how many arrows of each kind he has, and grenades as the last kind. At last there are the things that he
	/// carries: the game's number (high half) and how many.
	inline constexpr u32 SAMURAI_STATES = 0, SAMURAI_ROOMS = 16, SAMURAI_ARM = 1, SAMURAI_ARMS = 21;
	inline constexpr u32 SAMURAI_SHOT = SAMURAI_ARM + SAMURAI_ARMS, SAMURAI_GRENADES = 6;
	inline constexpr u32 SAMURAI_THING = SAMURAI_SHOT + SAMURAI_GRENADES, SAMURAI_THINGS = 36;
	inline constexpr s32 SAMURAI_SOULS = 5; // as many purple ones change him
	inline constexpr s32 SAMURAI_NO_MAP = 16, SAMURAI_HERO_SHIFT = 8; // in Scene
	static_assert(SAMURAI_THING + SAMURAI_THINGS <= POINT_COUNT);
}
