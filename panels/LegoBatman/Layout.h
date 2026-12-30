// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// In LEGO Batman Members is how many of the two heroes are there, and Points has LEGO_BATMAN_VALUES for each of them and then what
	/// both have together.
	enum LegoBatmanHero : u32
	{
		LEGO_BATMAN_THERE,
		LEGO_BATMAN_PICTURE, // the number of his picture, or -1 when he has none
		LEGO_BATMAN_PLAYED, // whether someone plays him; the game has the other one paler and without hearts
		LEGO_BATMAN_VEHICLE, // whether he is in one, which makes the hearts silver
		LEGO_BATMAN_HEARTS,
		LEGO_BATMAN_FULL_HEARTS,
		LEGO_BATMAN_STUDS, // or -1
		LEGO_BATMAN_STUD, // the kind of stud next to their number: silver, gold, blue, or purple
		LEGO_BATMAN_VALUES,

		/// After those of the two: by how much the extras that are on multiply their studs, or 1.
		LEGO_BATMAN_FACTOR = 2 * LEGO_BATMAN_VALUES,
	};
	inline constexpr s32 LEGO_BATMAN_MOST_HEARTS = 12;
}
