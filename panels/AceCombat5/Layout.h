// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// In Ace Combat 5 Points holds this first: the name of the special weapon, up to 8 characters in ASCII, four to a value with
	/// the first lowest; how far each pylon of the chosen weapon is loaded, in percent, or SKY_NO_PYLON, a byte for each of up
	/// to four, the first lowest; and the border of the mission's area, how far to the east of the radar's middle its sides
	/// are (the western one high) and how far to the north (the southern one high).
	inline constexpr u32 SKY_NAME = 0, SKY_NAME_SIZE = 2;
	inline constexpr u32 SKY_PYLONS = SKY_NAME + SKY_NAME_SIZE;
	inline constexpr u32 SKY_NO_PYLON = 0xff;
	inline constexpr u32 SKY_BORDER = SKY_PYLONS + 1;

	/// Then there are Nearby marks, a value each: how far it is to the right of the middle (from bit 21) and above it (from bit
	/// 10), both signed numbers of 11 bits, its SkyMark (from bit 7), its direction in 16ths of a turn clockwise from up (from
	/// bit 3; for a Frame and for one that is Beyond, its SkyMark), and a bit each for what stands on the ground, for the chosen target and for a target of
	/// the mission. These places and those of the border are in tenths of a pixel of the game's own radar. The player is in the
	/// middle and faces up, but the held map has north up, and MapEast and MapNorth in the middle.
	/// After the marks there are Rings values, a circle each: its middle in the same bits as that of a mark, and its radius (from
	/// bit 0, without a sign), all three in whole pixels. On the radar the game has another scale for them than for the marks:
	/// there Reach is SKY_RINGS of these long, and to the side it squeezes them until that many reach its edge.
	inline constexpr u32 SKY_MARKS = SKY_BORDER + 2;
	inline constexpr s32 SKY_GROUND = 4, SKY_CHOSEN = 2, SKY_GOAL = 1;

	/// The game's radar in these tenths: what Reach is long, how far it shows to each side, ahead and behind, and then half a
	/// side of its map.
	inline constexpr s32 SKY_REACH = 760, SKY_SIDE = 520, SKY_AHEAD = 800, SKY_BEHIND = 480, SKY_MAP = 870, SKY_RINGS = 640;

	/// A border that is as far or farther.
	inline constexpr s32 SKY_FAR = 30000;

	enum class SkyMark : u32
	{
		Foe,
		HurtFoe,
		BrokenFoe, // with hardly anything left
		Friend,
		Wingman, // or somebody who takes no side
		Frame, // around a machine that the game wants to be seen, or around a place to keep to
		Missile,
		Beyond, // on the rim, for a foe farther away
	};

	enum class WingOrder : s32
	{
		None,
		Attack,
		Cover,
		Disperse,
		SpecialWeapons = 4, // may be used, on top of the others
	};

	/// The game has a bit for each of its messages, and these are the warnings among them.
	enum SkyWarning : s32
	{
		SKY_MISSILE = 1,
		SKY_WARNING = 1 << 1,
		SKY_CAUTION = 1 << 2,
		SKY_STALL = 1 << 16,
		SKY_PULL_UP = 1 << 20,
	};
}
