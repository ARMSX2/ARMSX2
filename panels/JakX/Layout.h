// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// Jak X. Event is a JakXEvent. Health, Boost and DarkEco are in thousandths of the game's bars. Held is the weapon on the left one of
	/// the game's round displays and Equipped the one on the right, as the numbers of their pictures with JAKX_YELLOW or JAKX_RED, or 0. They
	/// have Clip and Reserve rounds, or -1 where the game counts none. Laps is 0 where it does not say how many. LapTime is the game's clock.
	/// Aim is a JakXAim, with the number in AimCount. For the first two Medal is the next one that the game names, from bronze 0 on, and
	/// for the others the colour of that player, as in JAKX_WHO. Of two teams Score is what the player's own has, and Medal its colour.
	/// Scene stands for the course and for those who drive on it, with 0x80 for a road, or is 0 without a map, and MapSide is how many metres
	/// 1024 pixels of its picture are. Points has JAKX_CAR_SIZE values for each of the Nearby cars, the first in the race first. In an event
	/// where the game lists nobody it is only the player.
	enum class JakXEvent : s32
	{
		Race = 1, // and then in the game's own order
		DeathRace,
		Freeze, // the clock stands still for a while with each blue box
		TimeTrial,
		DeathMatch,
		Hunt,
		Collect,
		CaptureTheFlag,
		Reversi,
		TeamDeathMatch,
		Football,
		Artifact,
		KingOfTheHill,
		RushHour,
		Assassin,
		Training,
		MoreTraining,
		Boss,
	};
	enum JakXAim : s32
	{
		JAKX_POINTS = 1, // the next medal takes these points
		JAKX_SECONDS, // or a time below this
		JAKX_LEADER, // the points of the first
		JAKX_SECOND, // or of the second, when the player is the first
		JAKX_TEAMS, // of two teams the points of the other one
	};
	enum JakXCar : u32
	{
		JAKX_PLACE, // on the picture of the course, in JAKX_PIXEL of its pixels, to the right (high) and down, or -1 where the game has none
		JAKX_WHO, // the place in the race (bits 0 to 4), the driver from 1 (5 to 9), JAKX_OWN, JAKX_OUT, the number of the colour that the
				  // game has for this player on its map (12 to 15) and which way the car looks, like Facing (from 16)
		JAKX_SCORE,
		JAKX_NAME_AT, // in ASCII, four characters to a value with the first lowest
		JAKX_CAR_SIZE = 6,
	};
	inline constexpr u32 JAKX_CARS = 6, JAKX_NAME = JAKX_CAR_SIZE - JAKX_NAME_AT;
	inline constexpr s32 JAKX_PIXEL = 16;
	inline constexpr s32 JAKX_OWN = 1 << 10, JAKX_OUT = 1 << 11; // the player, and one whose car is destroyed
	inline constexpr u32 JAKX_WEAPONS = 30;
	inline constexpr s32 JAKX_YELLOW = 0x100, JAKX_RED = 0x200; // the colour of the eco that the weapon came with

	/// Then there are Others more marks of the game's map: which one, in the game's own numbers (from bit 24 on), and the pixel, to the
	/// right (from bit 12 on) and down. A car, 1 to 7, has the way it looks in sixteenths of a turn (from bit 28 on).
	inline constexpr u32 JAKX_MARKS = JAKX_CARS * JAKX_CAR_SIZE, JAKX_MARK_COUNT = POINT_COUNT - JAKX_MARKS;

	/// More bits of Shown, after those of RaceDisplay.
	inline constexpr s32 JAKX_SHOWS_RACERS = 128, JAKX_SHOWS_SCORES = 256, JAKX_LAST_SECONDS = 512, JAKX_SHOWS_BONUS = 1024;
}
