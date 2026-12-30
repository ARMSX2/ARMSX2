// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// In God Hand Points holds the numbers of the player's own moves instead, -1 where there is none: up to HAND_CHAIN that
	/// follow each other on square, and then one for each of triangle, cross, and back with square, triangle and cross. The
	/// picture "moves" has their names. From HAND_WHEEL on come the HAND_WHEEL_SIZE places of the wheel, with the number of
	/// the move in the lowest 8 bits and the orbs it takes above them.
	inline constexpr u32 HAND_CHAIN = 6;
	inline constexpr u32 HAND_LISTS = 6;
	inline constexpr u32 HAND_WHEEL = HAND_CHAIN + HAND_LISTS - 1;
	inline constexpr u32 HAND_WHEEL_SIZE = 10;
	inline constexpr u32 HAND_LEVELS = 4;
	inline constexpr u32 HAND_NAME = 24; // the characters of a name in ASCII, with a 0 after the last

	/// From HAND_MARKS on come the Nearby marks of the radar, a value each: how far it is to the right of him (from bit 21) and
	/// ahead of him (from bit 10), both signed numbers of 11 bits in thousandths of the radar's radius, how strongly
	/// the game draws it (from bit 4, at most 63: weaker for one much higher up or lower down than he) and the game's number for
	/// its picture, or HAND_RIM or HAND_GOAL_RIM for one that is farther away than the radar goes, where only its direction counts.
	inline constexpr u32 HAND_MARKS = HAND_WHEEL + HAND_WHEEL_SIZE;
	inline constexpr u32 HAND_MOST_MARKS = POINT_COUNT - HAND_MARKS;
	inline constexpr u32 HAND_RIM = 8, HAND_GOAL_RIM = 9;
}
