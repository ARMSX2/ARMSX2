// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// What Points holds in Batman Begins. Shares are in thousandths, and -1 while the game does not show the bar.
	inline constexpr u32 BEGINS_NAME_SIZE = 8;
	enum BeginsValue : u32
	{
		BEGINS_HEALTH, // the segments of the bat that are full, of seven
		BEGINS_PART, // the one after them: 0 is dark, 1 red, 2 orange and 3 yellow
		BEGINS_HURT, // the red glow around it
		BEGINS_FOE, // 1 while there is one, for the next four and the name
		BEGINS_WEAPON, // from 1: fists, pistol, knife, bat, sword and crowbar
		BEGINS_HEART,
		BEGINS_HEART_COLOUR, // ARGB
		BEGINS_FOE_HEALTH,
		BEGINS_REPUTATION,
		BEGINS_FEAR,
		BEGINS_FEAR_COLOUR, // red, orange or yellow
		BEGINS_WEAKNESS,
		BEGINS_NAME, // four letters to a value, the first lowest, with a 0 after the last
	};
}
