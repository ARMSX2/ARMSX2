// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// The values of Drakengard, in Points.
	enum DrakengardValue : u32
	{
		DRAKENGARD_HERO, // his place, like that of the soldiers in Crowd, or -1
		DRAKENGARD_SECONDS, // that are left, or -1
		DRAKENGARD_HEALTH,
		DRAKENGARD_MOST_HEALTH,
		DRAKENGARD_MAGIC,
		DRAKENGARD_MOST_MAGIC,
		DRAKENGARD_CHAIN, // or 0 while the game does not show it
		DRAKENGARD_KILLS,
		DRAKENGARD_LEVEL,
		DRAKENGARD_EXPERIENCE, // on the way to the next level, in thousandths
		DRAKENGARD_WEAPON_LEVEL, // from 1 to 4, or 0 without a weapon
		DRAKENGARD_WEAPON_KILLS,
		DRAKENGARD_WEAPON_NEEDS, // kills for its next level, or 0 on the last
		DRAKENGARD_WEAPON_NAME,
	};
	inline constexpr u32 DRAKENGARD_NAME_SIZE = 6;
}
