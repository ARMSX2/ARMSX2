// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// Points of True Crime has MARKER_SIZE values for each of Nearby marks: the place on the map, with the way to the right in the upper half,
	/// and the number of the mark's picture. After them are his task and the name of his weapon, in ASCII, four characters to
	/// a value with the first lowest.
	inline constexpr u32 TRUE_CRIME_PRECINCTS = 20;
	inline constexpr u32 TRUE_CRIME_MARKS = 20, TRUE_CRIME_TASK = TRUE_CRIME_MARKS * MARKER_SIZE, TRUE_CRIME_TASK_SIZE = 16;
	inline constexpr u32 TRUE_CRIME_WEAPON = TRUE_CRIME_TASK + TRUE_CRIME_TASK_SIZE, TRUE_CRIME_WEAPON_SIZE = 5;
	static_assert(TRUE_CRIME_WEAPON + TRUE_CRIME_WEAPON_SIZE <= POINT_COUNT);
}
