// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// In Resident Evil 4 Points holds a value for each of Weapons items in the case instead: the item's number in the game
	/// in the lowest bits, then its count (for a weapon the rounds in it, or CASE_COUNT_MAX when it never runs out), the
	/// column and the row of its upper left square, and its turn: quarters clockwise, and from 4 on with left and right
	/// changed before that. Selected is the one in hand. East and North are in the game's own unit there, about a
	/// millimetre, from the origin of the room.
	inline constexpr u32 CASE_COUNT = 8, CASE_LEFT = 18, CASE_TOP = 22, CASE_TURN = 25;
	inline constexpr u32 CASE_COUNT_MAX = 1023;

	/// How many pixels a square of the case is wide in the pictures of its items.
	inline constexpr int CASE_SQUARE = 64;
}
