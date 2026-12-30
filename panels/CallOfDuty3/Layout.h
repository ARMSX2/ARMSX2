// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// In Call of Duty 3 Points holds the Nearby marks of the compass, DUTY_MARK_SIZE values each: how far to the right (high half)
	/// and how far down from its middle, in sixteenths of the game's units, of which the compass is 110 wide; and what it is. That is a
	/// DutyMark, how solid it is and for a goal how solid the ring around it is, up to 15, and how far it is turned clockwise, or for
	/// the ring how wide it is in percent. The goals come first.
	inline constexpr u32 DUTY_MARK_SIZE = 2, DUTY_MARK_MOST = POINT_COUNT / DUTY_MARK_SIZE;
	inline constexpr u32 DUTY_SOLID_SHIFT = 4, DUTY_RING_SHIFT = 8, DUTY_TURNED_SHIFT = 16;
	enum DutyMark : u32
	{
		DUTY_FRIEND,
		DUTY_FOE,
		DUTY_FRIEND_TANK,
		DUTY_FOE_TANK,
		DUTY_GOAL,
		DUTY_GOAL_ABOVE,
		DUTY_GOAL_BELOW,
		DUTY_RING, // only the number of its picture
	};
	inline constexpr u32 DUTY_MAP = 1 << 16;
	inline constexpr u32 DUTY_GOALS = 12, DUTY_LINE = 96; // characters of a line

	/// How it stands with a goal, two bits for each in PrimaryDone, the first lowest.
	enum DutyGoal : u32
	{
		DUTY_NOW = 1,
		DUTY_DONE,
		DUTY_FAILED,
	};
}
