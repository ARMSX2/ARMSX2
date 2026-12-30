// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// Whose poster a scene of Stuntman has.
	enum class StuntmanPoster : u8
	{
		None,
		London,
		Egypt,
		Switzerland,
		Bangkok,
		Monaco,
		Louisiana,
		Show1,
		Show2,
		Show3,
		Show4,
		Show5,
		DrivingGames,
		Constructor,
	};

	/// What a driving game of Stuntman counts, by the game's own numbers.
	enum class StuntmanTest : s32
	{
		Tokens = 1,
		Gates,
		Laps,
	};

	enum StuntmanDisplay : s32
	{
		STUNTMAN_CLOCK = 1,
		STUNTMAN_COUNTDOWN = 2,
		STUNTMAN_DAMAGE = 4,
	};

	/// A stunt has its share of the scene in percent in the lowest 7 bits, then one more than the number of its sign, or 0 while the
	/// game has not shown that, and what has become of it.
	inline constexpr u32 STUNTMAN_STUNTS = 24, STUNTMAN_ICONS = 27, STUNTMAN_ICON_SHIFT = 8;
	inline constexpr u32 STUNTMAN_MIRRORED = 1 << 16, STUNTMAN_UPRIGHT = 1 << 17;
	inline constexpr u32 STUNTMAN_ACTIVE = 1 << 18, STUNTMAN_DONE = 2 << 18, STUNTMAN_MISSED = 3 << 18;
	inline constexpr u32 STUNTMAN_NAME_AT = 32, STUNTMAN_NAME_SIZE = 8; // up to 31 letters, four to a value with the first lowest
	inline constexpr std::string_view STUNTMAN_LETTERS = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.,:-'!/%&";
}
