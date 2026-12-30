// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// In Spider-Man 3 Points holds Nearby markers like those of a city, but at most this many. From WAYMARK_DISTANCES on it
	/// holds the metres to each as the game shows them, and from WAYMARK_TEXT on what the player has to do, in ASCII, four
	/// characters to a value with the first lowest, up to a 0 or to the end.
	inline constexpr u32 WAYMARK_COUNT = 15;
	inline constexpr u32 WAYMARK_DISTANCES = 30;
	inline constexpr u32 WAYMARK_TEXT = 45;
	inline constexpr u32 WAYMARK_TEXT_SIZE = POINT_COUNT - WAYMARK_TEXT;
}
