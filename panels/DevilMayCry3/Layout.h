// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// In Devil May Cry 3 Points holds the two weapons for melee and the two guns he has with him: the weapon's number in the
	/// game in the lowest bits, its level and whether it is the one in hand, or -1 for none. Then come DEVIL_ITEMS counts: of
	/// large and small vital stars, devil stars, holy water and yellow orbs. From DEVIL_MOVES on it has a value for
	/// each of Moves and then for each of StyleMoves: the number of the move's description in the game, and which of the
	/// game's pictures has its name, and in which row.
	inline constexpr u32 DEVIL_ARMS = 4, DEVIL_ITEMS = 5, DEVIL_MOVES = DEVIL_ARMS + DEVIL_ITEMS;
	inline constexpr u32 DEVIL_ARM_LEVEL = 8, DEVIL_IN_HAND = 1 << 16;
	inline constexpr u32 DEVIL_SHEET = 16, DEVIL_CELL = 24;
	/// In the Special Edition one can play as Vergil. His weapons are these for melee and the swords he throws, all with him at once, and his
	/// moves have the numbers of others of Dante, so this much is added to them.
	inline constexpr u32 DEVIL_VERGILS_ARMS = 10, DEVIL_VERGILS_NUMBERS = 1000;

	/// What the player does with a button in Devil May Cry 3, in the order of Controls.
	enum class DevilControl : u32
	{
		Melee,
		Style,
		Jump,
		Gun,
		LockOn,
		DevilTrigger,
		OtherGun,
		OtherMelee,
	};
}
