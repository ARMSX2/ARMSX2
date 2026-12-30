// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// In Crash Twinsanity Points holds these instead. The game has everything after the head in its pause menu.
	enum TwinsanityValue : u32
	{
		TWIN_WUMPA, // or -1 where the game has no counters
		TWIN_LIVES, // or -1
		TWIN_HEAD, // who is played: Crash, Cortex, Coco, Nina, the evil Crash, the Mechabandicoot, or TWIN_HEADS for none of them
		TWIN_TITLE, // the number of the picture of the place's title
		TWIN_CRYSTALS,
		TWIN_GEMS, // a bit for each gem found in this place: blue, clear, green, purple, red, yellow
		TWIN_PERCENT,
	};
	inline constexpr s32 TWIN_HEADS = 6;
}
