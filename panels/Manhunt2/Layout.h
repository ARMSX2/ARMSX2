// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// What Points holds in Manhunt 2.
	enum ManhuntValue : u32
	{
		MANHUNT_SHOWS_BAR,
		MANHUNT_SHOWS_RADAR,
		MANHUNT_HEALTH, // in thousandths
		MANHUNT_LOOK, // of the bar: 1 while he is hunted and 2 while he is hidden
		MANHUNT_SLOT, // from 1 on, where the weapon in his hand belongs, or 0 without one
		MANHUNT_HAS_ROUNDS,
		MANHUNT_LOADED,
		MANHUNT_SPARE,
	};

	/// What Crowd holds there, two numbers for each mark on the radar: its place in ten thousandths of the radius from the middle,
	/// and from the lowest bits on 4 bits of shape, 5 of colour, 8 of light, and the degrees it is turned by. A noise has the tenths
	/// of a metre to its edge there instead.
	inline constexpr u32 MANHUNT_MARK_SIZE = 2, MANHUNT_COLOURS = 26;
	enum ManhuntShape : u32
	{
		MANHUNT_ARROW,
		MANHUNT_ABOVE,
		MANHUNT_BELOW,
		MANHUNT_DOT,
		MANHUNT_SMALL_DOT,
		MANHUNT_SQUARE,
		MANHUNT_SMALL_SQUARE,
		MANHUNT_SKULL,
		MANHUNT_COPTER,
		MANHUNT_NOISE,
	};
}
