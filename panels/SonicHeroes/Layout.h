// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// What Points holds in Sonic Heroes. Shares are in thousandths. The heroes are in the order speed, power, flight.
	enum HeroesValue : u32
	{
		HEROES_SCORE,
		HEROES_TIME, // in hundredths of a second
		HEROES_RINGS,
		HEROES_BLAST, // what the gauge does now, a HeroesBlast
		HEROES_CHARGE, // how much of it is full
		HEROES_LEADER, // the hero in front
		HEROES_LEVEL, // of each of the three, up to 3
		HEROES_BLOCKED = HEROES_LEVEL + 3, // a bit for each hero that cannot take the lead now
		HEROES_FLIGHT, // what is left of the flight, or -1 without its meter
	};

	enum HeroesBlast : s32
	{
		HEROES_CHARGING,
		HEROES_READY,
		HEROES_BURNING,
	};
}
