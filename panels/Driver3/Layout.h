// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// What Driv3r has on its own display.
	enum DriverDisplay : s32
	{
		DRIVER_HEALTH = 1,
		DRIVER_FELONY = 2,
		DRIVER_DAMAGE = 4,
		DRIVER_CLOCK = 8,
		DRIVER_MAP = 16,
	};

	/// The gauge that a mission of Driv3r can have beside the player's own.
	enum class DriverMeter : s32
	{
		None,
		Health, // of somebody else
		Damage, // of another car
		Level, // green at 0 and red at 1000
		Middle, // green in the middle and red at both ends
	};

	/// Points of Driv3r has MARKER_SIZE values for each of Nearby marks: the place on the map in decimetres (east high, north low),
	/// and a DriverMark (from bit 16) with the way it looks, in degrees clockwise from north. At its
	/// end are the names below the gauges in the middle, in ASCII, four characters to a value with the first lowest.
	enum class DriverMark : u32
	{
		Goal,
		Police,
		Chasing, // the police, while they are after him
	};
	inline constexpr u32 DRIVER_MARKS = 16;
	inline constexpr u32 DRIVER_METERS = 2, DRIVER_NAME_SIZE = 6, DRIVER_NAMES_AT = POINT_COUNT - DRIVER_METERS * DRIVER_NAME_SIZE;
}
