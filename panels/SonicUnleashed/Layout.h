// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// What Points holds in Sonic Unleashed. Shares are in thousandths, times in thousandths of a second and turns in tenths of a
	/// degree, clockwise. East and North are where he is on the picture "floor", from its middle to the right and down, and MapSide is
	/// how far that goes from there to each side, all in hundredths of the map's unit. Turned is how far the game turns it, also in
	/// tenths of a degree.
	enum UnleashedValue : u32
	{
		UNLEASHED_PARTS, // what the game shows now, an UnleashedPart each
		UNLEASHED_TIME, // what is left in a mission, otherwise what has passed
		UNLEASHED_TARGET_TIME,
		UNLEASHED_MEDAL, // the one for that time: 0 to 2 for S, A and B, and 3 when they are gone
		UNLEASHED_LIFE_COUNT,
		UNLEASHED_COUNT, // what a mission has him gather, and how much he needs
		UNLEASHED_GOAL,
		UNLEASHED_RINGS,
		UNLEASHED_CELLS, // the parts of the boost gauge
		UNLEASHED_ENERGY,
		UNLEASHED_VITAL, // the Werehog's health
		UNLEASHED_RAGE, // the gauge below it
		UNLEASHED_SUNS,
		UNLEASHED_MOONS,
		UNLEASHED_RING_TURN,
		UNLEASHED_ARROW_TURN,
	};

	enum UnleashedPart : s32
	{
		UNLEASHED_CLOCK = 1,
		UNLEASHED_TARGET = 2,
		UNLEASHED_LIVES = 4,
		UNLEASHED_MISSION = 8,
		UNLEASHED_BOOST = 0x10, // with the rings
		UNLEASHED_HEALTH = 0x20,
		UNLEASHED_MEDALS = 0x40,
		UNLEASHED_MAP = 0x80,
		UNLEASHED_HURRY = 0x100, // the clock runs down and is red
	};
}
