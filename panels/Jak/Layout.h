// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// In Jak II and Jak 3 Points holds the four kinds of ammunition first, red, yellow, blue and dark: the rounds he has (high
	/// half) and at most. From JAK_TEXT on come the open missions, a line for each, in Latin-1, four characters to a value
	/// with the first lowest, up to a 0 or to the end. From JAK_MARKS on there are two values for each of Nearby marks of the
	/// game's maps: its place from the middle of the map, in sixteenths of its pixels (right high, down low), and its colour
	/// (the upper 24 bits), JAK_MARK_BEYOND and the number of the sign, six to a row. With JAK_MARK_CONE it is a guard
	/// with his field of view instead: the upper 12 bits are the colour, the 9 from bit 8 on the way he looks, like Facing, and the
	/// lower 7 how far, in pixels of the map.
	inline constexpr u32 JAK_TEXT = 4, JAK_TEXT_SIZE = 24;
	inline constexpr u32 JAK_MARKS = JAK_TEXT + JAK_TEXT_SIZE;
	inline constexpr u32 JAK_MARK_COUNT = (POINT_COUNT - JAK_MARKS) / 2;
	inline constexpr u32 JAK_MARK_CONE = 0x80;
	inline constexpr u32 JAK_MARK_BEYOND = 0x40; // it is farther away than the small map reaches, in this direction
}
