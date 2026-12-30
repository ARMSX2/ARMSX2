// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// Who is played in Sly 3.
	enum class SlyThief : s32
	{
		Sly,
		Bentley,
		Murray,
		Guru,
		PandaKing,
	};

	/// In Sly 3 Points holds Nearby marks instead, at most this many, two values each: the place in the game's own unit (east
	/// high, north low), and its SlyMark. From SLY_JOB on it holds the name of the job he is on, or nothing. Then come Goals lines
	/// of SLY_LINE_SIZE values: what he has to do now, or without a job the names of the ones he can start, in the order of
	/// their marks. From SLY_GADGETS on it holds the names of the gadgets on L1, L2 and R2. All texts are in ASCII, four characters
	/// to a value with the first lowest, up to a 0 or to the end.
	inline constexpr u32 SLY_MARK_COUNT = 6;
	inline constexpr u32 SLY_JOB = 2 * SLY_MARK_COUNT;
	inline constexpr u32 SLY_JOB_SIZE = 6;
	inline constexpr u32 SLY_LINES = SLY_JOB + SLY_JOB_SIZE;
	inline constexpr u32 SLY_LINE_SIZE = 9;
	inline constexpr u32 SLY_LINE_COUNT = 3;
	inline constexpr u32 SLY_GADGETS = SLY_LINES + SLY_LINE_COUNT * SLY_LINE_SIZE;
	inline constexpr u32 SLY_GADGET_SIZE = 6;

	/// What a waypoint of Sly 3 stands for.
	enum class SlyMark : u32
	{
		Safehouse,
		Job, // where one begins
		Goal, // where the job goes on
	};
}
