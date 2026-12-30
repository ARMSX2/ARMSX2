// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// FlatOut 2, in Event. The game's own numbers.
	enum class FlatOutEvent : s32
	{
		Race = 0,
		Stunt = 2, // the driver flies through the windscreen
		Derby = 3,
	};
	/// Nitrous is in thousandths, LapTime is the clock of the event, and Scene stands for the map of the course, or is 0. TimeLeft is what a derby leaves the player for the
	/// next hit, in milliseconds. A stunt has its number in Aim, the angle of the throw in Dial, the round in Lap and Laps, and in Score what it
	/// has brought: hundredths where the game writes them, or points. Points has this for each of the Cars, with the first one in front.
	enum FlatOutDriver : u32
	{
		FLATOUT_NAMED, // four characters to a value, the first one lowest
		FLATOUT_NAME = 4,
		FLATOUT_STANDS = FLATOUT_NAMED + FLATOUT_NAME, // where the car is on the map, across (high half) and down, in 65535ths
		FLATOUT_LOOKS, // the driver's colour, and in the lowest byte what is left of the car, in percent
		FLATOUT_BEFORE = FLATOUT_STANDS, // in a stunt: like Score for the two rounds before this one, or -1
		FLATOUT_LAST,
		FLATOUT_IS, // the bits below, from bit 8 on the driver's number and from bit 12 on that of the face
		FLATOUT_DRIVER_SIZE,
	};
	inline constexpr u32 FLATOUT_DRIVERS = 8;
	static_assert(FLATOUT_DRIVERS * FLATOUT_DRIVER_SIZE <= POINT_COUNT);
	inline constexpr s32 FLATOUT_OWN = 1, FLATOUT_OUT = 2, FLATOUT_FINISHED = 4;
	inline constexpr s32 FLATOUT_SEEN = 8; // the game shows how the car is now
}
