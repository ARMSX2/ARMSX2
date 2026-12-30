// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// In Shaolin Monks Points holds these for each of the players, the first one's first.
	enum MonksFighter : u32
	{
		MONKS_WHO, // 0 Liu Kang, 1 Kung Lao, 2 Sub-Zero, 3 Scorpion
		MONKS_HAS, // the level of each kind of special move, from 0, 4 bits each, and from MONKS_COMBO_BIT on a bit for each combo
		MONKS_FOUND, // a bit for each fatality
		MONKS_ENERGY, // of 100
		MONKS_RAGE, // for fatalities: MONKS_FULL_PART for each part that is full
		MONKS_RAGE_PARTS, // how many parts he can fill, at most MONKS_PARTS
		MONKS_EXPERIENCE, // what he can spend on moves
		MONKS_BEST_COMBO,
		MONKS_ON_MAP, // whether he has a place on the map. It is in hundredths of the map's pixels from its centre
		MONKS_EAST,
		MONKS_NORTH,
		MONKS_FACING, // degrees clockwise from the map's top
		MONKS_FIGHTER_SIZE,
	};
	inline constexpr u32 MONKS_FIGHTERS = 2, MONKS_SPECIALS = 4, MONKS_COMBO_BIT = 16;
	inline constexpr s32 MONKS_FULL_PART = 400;
	inline constexpr u32 MONKS_PARTS = 3;

	/// From MONKS_MARKS on come the Nearby icons of the game's map, a value each: the kind of the icon, one of
	/// MONKS_MARK_KINDS in the game's order, in the highest four bits, and then its place as above, two signed numbers of 14 bits.
	inline constexpr u32 MONKS_MARKS = MONKS_FIGHTERS * MONKS_FIGHTER_SIZE;
	inline constexpr u32 MONKS_MOST_MARKS = 32, MONKS_MARK_KINDS = 4;

	enum class MonksKind : u32
	{
		Special,
		Combo,
		Fatality,
	};

	/// The picture "moves" has a row for each move of every character. Its name and the buttons are the texts of the game's menu,
	/// where the game has some characters for the pictures of buttons.
	struct MonksMove
	{
		/// From the lowest bit on, 4 bits each: MONKS_WHO, the MonksKind, which kind of special move, and its level from 0, or the
		/// bit of the combo or the fatality. In the upper half what it costs.
		u32 what;
		char name[24];
		char buttons[36];
	};
}
