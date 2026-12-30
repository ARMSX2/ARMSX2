// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// In Downhill Domination Points holds these instead.
	enum DownhillValue : u32
	{
		DOWNHILL_SPEED, // in the units on the bicycle computer
		DOWNHILL_SECONDS,
		DOWNHILL_SCORE,
		DOWNHILL_HEALTH, // in thousandths, like the next one
		DOWNHILL_BOOST,
		DOWNHILL_WEAPON, // his fist, his foot, his hip, a stick, or a bottle; -1 in a kind of race that has none on the screen
		DOWNHILL_BOTTLES,
		DOWNHILL_PLACE,
		DOWNHILL_RIDERS,
		DOWNHILL_DESCENTS, // for each rider, the player first: how much of the way down is behind him, in thousandths, or -1
		DOWNHILL_NAME = DOWNHILL_DESCENTS + 10, // three words of Latin-1 for the weapon in the European edition
	};
	inline constexpr u32 DOWNHILL_WEAPONS = 5;
}
