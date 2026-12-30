// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// What Scarface has on its own display. It takes some of it away in missions and in buildings, and all of it in films.
	enum ScarfaceDisplay : s32
	{
		SHOWS_MAP = 1,
		SHOWS_HEALTH = 2,
		SHOWS_BALLS = 4,
		SHOWS_WEAPON = 8,
		SHOWS_CASH = 16,
		SHOWS_BANK = 32,
		SHOWS_DRUGS = 64,
		SHOWS_COPS = 128,
		SHOWS_GANGS = 256,
	};

	/// Scarface's map has Circles circles, which are at the end of Points and leave the rest of it to the markers. Each has its
	/// place and its radius in decimetres. They are areas that he has to get out of or must not enter.
	inline constexpr u32 CIRCLE_SIZE = 2;
	inline constexpr u32 CIRCLE_COUNT = 12;
	/// In place of a colour: whether what a marker of Scarface stands for is on a higher or on a lower level.
	inline constexpr s32 MARKER_ABOVE = 0x100, MARKER_BELOW = 0x200;
}
