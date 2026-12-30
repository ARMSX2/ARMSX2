// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// What Points holds in Spider-Man, the game of the first film. Shares are in thousandths.
	inline constexpr u32 SPIDER_2002_CELLS = 24, SPIDER_2002_FOES = 3;
	enum Spider2002Value : u32
	{
		SPIDER_2002_PARTS, // what the game shows now, a Spider2002Part each
		SPIDER_2002_HEALTH,
		SPIDER_2002_FLASH, // how far the health has turned yellow, when little is left
		SPIDER_2002_WEB,
		SPIDER_2002_ANGLE, // the goal from where the camera looks, in tenths of a degree clockwise, or -1
		SPIDER_2002_CELL, // of the altimeter, from the top: his own and the goal's
		SPIDER_2002_GOAL_CELL,
		SPIDER_2002_TIME, // in tenths of a second
		SPIDER_2002_TIME_COLOUR,
		SPIDER_2002_COUNT, // of what the sign shows, or -1
		SPIDER_2002_CHASE, // how close he is to the one he is after, or -1
		SPIDER_2002_KEYS, // the letters from bit 0, and those he has from bit 4
		SPIDER_2002_FOES_FIRST, // a Spider2002FoeValue each, for foes and for those he looks after
	};

	enum Spider2002Part : s32
	{
		SPIDER_2002_HAS_HERO = 1, // with health and web
		SPIDER_2002_IS_DARK = 2, // he is hidden in the shade
		SPIDER_2002_HAS_COMPASS = 4,
		SPIDER_2002_IS_THERE = 8, // the compass glows
		SPIDER_2002_HAS_ALTIMETER = 0x10,
		SPIDER_2002_HAS_CLOCK = 0x20,
		SPIDER_2002_HAS_COUNT = 0x40,
	};

	enum Spider2002FoeValue : u32
	{
		SPIDER_2002_FOE_LOOK, // 0, or a Spider2002FoeLook each
		SPIDER_2002_FOE_HEALTH,
		SPIDER_2002_FOE_EXTRA, // what he has besides, such as his glider
		SPIDER_2002_FOE_VALUES,
	};

	enum Spider2002FoeLook : s32
	{
		SPIDER_2002_FOE_SHOWN = 1,
		SPIDER_2002_FOE_LEFT = 2, // on Spider-Man's side
		SPIDER_2002_FOE_SHIELD = 4, // half of the bar is SPIDER_2002_FOE_EXTRA
	};
}
