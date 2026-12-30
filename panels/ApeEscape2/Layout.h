// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// What Points holds in Ape Escape 2.
	inline constexpr u32 APE_ESCAPE_BUTTONS = 4, APE_ESCAPE_GADGET_KINDS = 12, APE_ESCAPE_COOKIES = 5, APE_ESCAPE_FACES = 15;
	enum ApeEscapeValue : u32
	{
		APE_ESCAPE_HAS_COOKIES, // not in the training
		APE_ESCAPE_COOKIES_WHOLE,
		APE_ESCAPE_COOKIE_BROKEN, // whether the next one is there as well, but broken
		APE_ESCAPE_GADGET, // by the triangle, the circle, the cross and the square: from 1 on, or 0 for none
		APE_ESCAPE_HAND = APE_ESCAPE_GADGET + APE_ESCAPE_BUTTONS, // the button whose gadget is in hand
		APE_ESCAPE_JACKET, // which of the two jackets stands for his lives
		APE_ESCAPE_LIVES,
		APE_ESCAPE_COINS,
		APE_ESCAPE_LEFT, // the monkeys to catch, or 0 in a place without any
		APE_ESCAPE_FACE, // whose faces they have, from the game's own list
	};
}
