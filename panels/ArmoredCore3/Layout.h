// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// In Armored Core 3 Points holds this many values for each of Weapons weapons instead: the rounds it has left (high
	/// half) and at most (low half, 0 for one that needs none), its Mount, and the game's word for its kind, 16 characters
	/// padded with spaces, four to a value with the first lowest.
	inline constexpr u32 WEAPON_SIZE = 6;

	/// After the weapons comes the radar, in thousandths of its range from the player's machine. First there are RADAR_BORDERS
	/// values for the two borders of the mission's area, the inner one first: how far to the east of him its sides are, and how
	/// far to the north, each value with the side of the game's first corner in the high half. RADAR_FAR stands for all
	/// that is as far or farther. Then there are Nearby marks, a value each: how far it is to the right of him (from bit 21)
	/// and ahead of him (from bit 10), both signed numbers of 11 bits, its RadarMark (from bit 8), and how much lower than
	/// he it is, a signed number of 8 bits, where RADAR_LOWEST stands for the height at which its colour stops changing.
	/// Facing is in tenths of a degree there.
	inline constexpr u32 RADAR_BORDERS = 4;
	inline constexpr s32 RADAR_FAR = 30000;
	inline constexpr s32 RADAR_LOWEST = 127;

	/// What a mark on the radar of Armored Core 3 stands for, in the game's own numbers.
	enum class RadarMark : u32
	{
		Foe,
		Missile,
		Friend,
	};

	/// Where an armored core carries a weapon, in the game's own numbers.
	enum class Mount : s32
	{
		RightArm,
		LeftBack,
		RightBack,
		Inside,
		BothBacks,
		LeftArm,
		BothArms,
	};
}
