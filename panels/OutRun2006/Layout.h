// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// OutRun 2006. Event is the game's own number for the kind of drive, of which these are the ones that differ. TimeLeft is in seconds and
	/// LapTime the time since the start. Turbo says whether he is in the slipstream of another car. Score and Orbs, which are the hearts, are -1
	/// where they do not count. Scene stands for the road of the stage, or is 0. Room is the stage's number in the course, Lap which one it is on the way
	/// and Laps how many stages the course has. DialEnd is the highest of the car's gears, and Pilot which of the three passengers he has, or -1. Against a rival Aim says what about: his place, the points or the hearts, and AimCount is what the rival has of these. There Covered and Foe are how far he and the one to beat are on the whole way, in thousandths, or else -1.
	inline constexpr s32 OUTRUN_SCORE = 1, OUTRUN_HEARTS = 2, OUTRUN_MISSION = 5, OUTRUN_RACE = 6, OUTRUN_TRIAL = 7;
	inline constexpr s32 OUTRUN_FOR_PLACE = 1, OUTRUN_FOR_POINTS = 2, OUTRUN_FOR_HEARTS = 3; // or 0 for something else
	/// Points has each stage of the course: the number of its name, from bit 5 on how many stages lie before it, from 9 on its place beside the others,
	/// from 13 and 17 on the numbers of the two that follow on the left and on the right, and in bit 21 whether he has been there. After them it has the
	/// places of the cars on the road, the player's first and then the ones near him, across (high half) and down in 65535ths of the map, or -1, and then the hearts of each
	/// stage on the way, which can be less than 0, or its time in a time trial, or OUTRUN_UNKNOWN.
	inline constexpr u32 OUTRUN_COURSE = 0, OUTRUN_STAGES = 15, OUTRUN_CARS = OUTRUN_STAGES, OUTRUN_CARS_SHOWN = 6;
	inline constexpr u32 OUTRUN_WON = OUTRUN_CARS + OUTRUN_CARS_SHOWN, OUTRUN_WAY = 5;
	inline constexpr s32 OUTRUN_UNKNOWN = -1000000;
	inline constexpr u32 OUTRUN_NAMES = 30, OUTRUN_NOTHING = 15; // no name, and no stage
}
