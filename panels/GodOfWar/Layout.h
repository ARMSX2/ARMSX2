// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// In the first God of War Points holds this many values for each of Weapons relics instead, in the order of the game's
	/// power-up menu: the level (the first is 1, and 0 stands for one the player does not have), the red orbs still missing
	/// for the next one, and what that costs altogether (both 0 at the last level).
	inline constexpr u32 RELIC_SIZE = 3;
	inline constexpr u32 RELIC_COUNT = 6;
}
