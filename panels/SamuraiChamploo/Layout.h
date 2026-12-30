// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// The values of Samurai Champloo, in Points.
	inline constexpr u32 CHAMPLOO_MOST_STEPS = 32, CHAMPLOO_MOST_FOES = 12;
	enum ChamplooValue : u32
	{
		CHAMPLOO_HERO, // Jin, Mugen or Worso
		CHAMPLOO_HEALTH, // in thousandths, like the next two
		CHAMPLOO_WEAPON,
		CHAMPLOO_TENSION,
		CHAMPLOO_GOLD,
		CHAMPLOO_COINS,
		CHAMPLOO_TRICK,
		CHAMPLOO_SECONDS,
		CHAMPLOO_MAP, // 1 where the game has a map
		CHAMPLOO_ACROSS, // his place on it, in sixteenths of a pixel
		CHAMPLOO_DOWN,
		CHAMPLOO_ANGLE, // in degrees: 0 is down the map, and 90 to the right
		CHAMPLOO_STEPS, // of the combo window
		/// Each has its button (3 bits), the number of the step before it or 0 (6), how far it is to the right of the first (9) and
		/// below it (9), and whether he does it now.
		CHAMPLOO_STEP,
		/// Nearby of them: from him to the right in the upper half, and down in the lower one, in sixteenths of a pixel of the map.
		CHAMPLOO_FOES = CHAMPLOO_STEP + CHAMPLOO_MOST_STEPS,
	};
	enum ChamplooButton : s32
	{
		CHAMPLOO_START,
		CHAMPLOO_SQUARE,
		CHAMPLOO_TRIANGLE,
		CHAMPLOO_CIRCLE,
		CHAMPLOO_CROSS,
	};
	static_assert(CHAMPLOO_FOES + CHAMPLOO_MOST_FOES <= POINT_COUNT);
}
