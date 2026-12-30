// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// What Points holds in Sonic Riders: Zero Gravity. Shares are in thousandths.
	inline constexpr u32 RIDERS_GEAR_PARTS = 3, RIDERS_RACERS = 8, RIDERS_CHARACTERS = 18;
	inline constexpr s32 RIDERS_HEAD_FROM = 1000;
	enum RidersValue : u32
	{
		RIDERS_PARTS, // what the game shows now, a RidersPart each
		RIDERS_TIME, // in hundredths of a second
		RIDERS_SPEED,
		RIDERS_GRAVITY, // the gauge, and where it still goes down from
		RIDERS_GRAVITY_BEFORE,
		RIDERS_RINGS,
		RIDERS_MOST_RINGS,
		RIDERS_PLACE, // from 1, or 0 without one
		RIDERS_LAP,
		RIDERS_LAPS, // 0 where the game shows none
		RIDERS_GEAR, // the parts: the number of its picture from 1, and one of the looks below
		RIDERS_HEADS = RIDERS_GEAR + RIDERS_GEAR_PARTS, // who from 1 (from bit 24), and where on the picture "course" in tenths of
		// its pixels, across (from bit 12) and down, both RIDERS_HEAD_FROM more
	};

	enum RidersPart : s32
	{
		RIDERS_HAS_SPEED = 1,
		RIDERS_HAS_MAP = 2,
	};

	enum RidersLook : u32
	{
		RIDERS_READY = 0x100, // he has the rings for it
		RIDERS_USED = 0x200,
	};
}
