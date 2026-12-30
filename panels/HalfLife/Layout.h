// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// In Half-Life Weapons has a bit for each weapon he carries, by the game's number for it, from 1 to HALF_LIFE_WEAPONS - 1, and
	/// Selected is the number of the one in his hand, or 0. Points holds the rounds of the other kind the one in his hand fires, or
	/// -1, then for each weapon the rounds in it (high half, -1 when it is not loaded) and those he has for it (low half, -1 when it
	/// takes none), and from HALF_LIFE_WEAPONS on the most of the latter.
	inline constexpr u32 HALF_LIFE_WEAPONS = 16;
}
