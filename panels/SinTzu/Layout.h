// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// In Batman: Rise of Sin Tzu Members is how many of the two players' gauges show, and Points has TZU_GOAL_VALUES for each of
	/// two goals, then the time left, and from TZU_PLAYERS on TZU_PLAYER_VALUES for each player.
	enum TzuGoal : u32
	{
		TZU_GOAL_ICON, // a bomb, a civilian, an enemy, or -1
		TZU_GOAL_DONE, // or -1 without numbers
		TZU_GOAL_ALL,
		TZU_GOAL_VALUES,
	};
	inline constexpr u32 TZU_SECONDS = 2 * TZU_GOAL_VALUES, TZU_PLAYERS = TZU_SECONDS + 1; // the seconds are -1 without a clock
	enum TzuPlayer : u32
	{
		TZU_THERE,
		TZU_SIGN, // Batman's, Nightwing's, Robin's, Batgirl's, or -1
		TZU_HEALTH, // in thousandths
		TZU_POWER, // in percent
		TZU_NUMBER, // the one at the end of the upper bar
		TZU_GADGET, // which one is in hand: a batarang, an electric one, one that is both electric and bounces, one that bounces, the
		// grapple, a flash pellet, a smoke pellet, or -1
		TZU_PLAYER_VALUES,
	};
}
