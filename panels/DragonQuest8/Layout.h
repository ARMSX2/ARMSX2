// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// In Dragon Quest VIII Points holds this many values for each of Members characters: the name, up to MEMBER_NAME
	/// characters in ASCII, four to a value with the first lowest; the health left (high half) and at most (low half); the
	/// same of magic; the experience that the next level takes, or 0 at the last; and the level (the lowest 8 bits), the
	/// steps of tension from 0 to 4 (from bit 8) and a bit for each Ailment (from bit 16).
	inline constexpr u32 MEMBER_SIZE = 7;
	inline constexpr u32 MEMBER_NAME = 12;

	/// From FOES_AT on it holds this many values for each of Foes kinds of enemies in a fight: the name, up to FOE_NAME
	/// characters, and how many there are. Outside a fight it holds the name of the place there, up to PLACE_NAME
	/// characters. East, North and Height are in tenths of the game's unit.
	inline constexpr u32 FOES_AT = 4 * MEMBER_SIZE;
	inline constexpr u32 FOE_SIZE = 7;
	inline constexpr u32 FOE_NAME = 24;
	inline constexpr u32 MOST_FOES = 4;
	inline constexpr u32 PLACE_NAME = 52;

	/// What can be wrong with a character of Dragon Quest VIII.
	enum class Ailment : u32
	{
		Paralysed,
		Asleep,
		Confused,
		Envenomated,
		Poisoned,
		Dazzled,
		Fizzled,
		Cursed,
	};
}
