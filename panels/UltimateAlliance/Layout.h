// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// In Marvel: Ultimate Alliance Points holds ALLIANCE_HERO_SIZE values for each of the ALLIANCE_TEAM places of the team, by the
	/// direction of the directional buttons that chooses it: up, right, left and down. The order is AllianceHero, and a place
	/// without a hero has the level 0. From ALLIANCE_POWERS on there is a value for each of the four powers on the buttons of the
	/// one the first player leads (Selected): bits of AlliancePower, or 0. Then come Goals goals, each with how much of it is done
	/// (from bit 8) and of how much, or 0, and GOAL_EXTRA for one that need not be met. From ALLIANCE_MARKS on there is a value for
	/// each of Nearby marks of the game's map: an AllianceMark (from bit 28) and its place, east (from bit 14) and north, both
	/// signed and in ALLIANCE_STEP of the game's unit. East and North are the player's place in the game's own unit. Unexplored
	/// changes with the explored part of the map and with the goals.
	inline constexpr u32 ALLIANCE_TEAM = 4;

	enum AllianceHero : u32
	{
		ALLIANCE_LEVEL, // the lowest 8 bits, and above them the points that the hero can still spend on powers
		ALLIANCE_HEALTH, // with the most in the lower half
		ALLIANCE_ENERGY,
		ALLIANCE_TO_NEXT, // the experience that is missing for the next level, or 0 at the last
		ALLIANCE_PROGRESS, // how much of this level's there is, in thousandths
		ALLIANCE_GAUGES, // the momentum in percent (the lowest 8 bits), a gauge of the hero's own in percent (the next 8), and bits of AllianceState
		ALLIANCE_COLOUR, // of the hero's own gauge, 0xRRGGBB, or 0 without one
		ALLIANCE_HERO_SIZE,
	};

	enum AllianceState : u32
	{
		ALLIANCE_DOWN = 1 << 16,
		ALLIANCE_LED = 1 << 17, // times 1, 2, 4 or 8 for the player who leads the hero
	};

	enum AlliancePower : u32
	{
		POWER_THERE = 1,
		POWER_READY = 2, // there is enough energy for it, or enough momentum
		POWER_COST = 256, // times the energy that it takes
	};

	inline constexpr u32 ALLIANCE_POWERS = ALLIANCE_TEAM * ALLIANCE_HERO_SIZE;
	inline constexpr u32 ALLIANCE_POWER_COUNT = 4;
	inline constexpr u32 ALLIANCE_GOALS = ALLIANCE_POWERS + ALLIANCE_POWER_COUNT;
	inline constexpr u32 ALLIANCE_GOAL_COUNT = 8;
	inline constexpr u32 GOAL_EXTRA = 0x10000;
	inline constexpr u32 ALLIANCE_MARKS = ALLIANCE_GOALS + ALLIANCE_GOAL_COUNT;
	inline constexpr u32 ALLIANCE_MARK_COUNT = POINT_COUNT - ALLIANCE_MARKS;
	inline constexpr s32 ALLIANCE_STEP = 4;

	/// What the game's map marks. Of the first two it shows at the rim where they are, however far away.
	enum class AllianceMark : u32
	{
		Goal,
		Person, // who has something to say or to ask for
		Door,
		Shield, // a place to save and to change the team
		Case,
	};

	/// The texts are pictures that stand for numbers, with a row of characters in Latin-1 for each. "heroes" has the name of each
	/// of the team, "powers" the names of its powers, four for each hero, and "goals" the place's name and then two rows for each
	/// goal, its title and what there is to do. "mapat" has where the upper left corner of the picture "map" is, in the game's own
	/// unit, how much of it is one pixel, and how many pixels it has across and down.
	inline constexpr u32 ALLIANCE_NAME = 32;
	inline constexpr u32 ALLIANCE_LINE = 164;
}
