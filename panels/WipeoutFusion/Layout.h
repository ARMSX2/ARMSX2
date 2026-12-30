// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// The kinds of races of WipEout Fusion that differ in their gauges, in the game's own numbers.
	enum class WipeoutEvent : s32
	{
		Arcade = 1,
		TimeTrial = 2,
		Challenge = 3,
		League = 4,
		Zone = 9,
	};

	/// What it takes to win a challenge of WipEout Fusion.
	enum class WipeoutAim : s32
	{
		None,
		Place, // at least this place
		LapTime, // a lap in this time
		Ships, // this many ships destroyed
		Win, // before the only rival
		Laps, // this many laps, in a race without a last one
		Time, // done within this time, and LapTime is that of the challenge
	};

	/// In WipEout Fusion Points holds these for each of Nearby ships, the player's first, and from WIPEOUT_LAPS on the times of the first
	/// laps, or NO_TIME for one that is not over. The game has no places for more, but the time of the last lap is in LastLap.
	enum WipeoutShip : u32
	{
		WIPEOUT_EAST, // in tenths of the game's unit, about a decimetre
		WIPEOUT_NORTH,
		WIPEOUT_WHO, // the place in the race in the lowest 8 bits, the pilot in the next, and WIPEOUT_OUT
		WIPEOUT_SHIP_SIZE,
	};
	inline constexpr s32 WIPEOUT_OUT = 1 << 16; // it was wrecked
	inline constexpr u32 WIPEOUT_LAPS = 48, WIPEOUT_MOST_LAPS = 3;

	/// The picture "shapes" has the flat shapes of the game's display, a row for each corner: the number of the shape, that of the piece, and
	/// the place across and down. The gauges for speed and shield are WIPEOUT_GAUGE lines across, each with its two ends. The icon of a
	/// weapon has the number WIPEOUT_ICONS and up, and each of its pieces is a polygon.
	inline constexpr u32 WIPEOUT_GAUGE = 101;
	inline constexpr int WIPEOUT_SPEED_SHAPE = 0, WIPEOUT_SHIELD_SHAPE = 1, WIPEOUT_ICONS = 2;
}
