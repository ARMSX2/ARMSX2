// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/Snowblind.h"

namespace GamePanels
{
	/// In Dark Alliance Points holds the spells first, ALLIANCE_SPELLS_EACH to a value: the number of its cell in the picture "skills",
	/// from 1, or 0. The first part has a list of them, and the second one those on the four buttons: triangle, square, circle and
	/// cross. The picture "words" has a row more, for the name of the spell that he casts.
	inline constexpr u32 ALLIANCE_SPELLS_EACH = 4;
	inline constexpr u32 ALLIANCE_SPELL_BITS = 8;
	inline constexpr u32 ALLIANCE_SPELL_LINE = SNOW_LINES;

	/// The marks on its map. All but the first three are arrows to a side of it.
	enum class DarkAllianceMark : u32
	{
		Crystal, // where he can save
		Up,
		Down,
		North,
		South,
		West,
		East,
	};
}
