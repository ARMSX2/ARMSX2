// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/AtlusFont.h"

namespace GamePanels::NocturneFont
{
	inline constexpr AtlusFont::Font TEXT{"type", 0x56ba4c, 0x35f0, 0x381b3603, 0xb6c, 0x167c, 0, 95, 24, true};
	inline constexpr AtlusFont::Font BATTLE{"digits", 0x56ba94, 0x1221, 0xe54b1e6d, 0x740, 0xc94, '/' - ' ', 11, 24, true};

	inline constexpr Texture LETTERS = AtlusFont::TEXTURE<TEXT>;
	inline constexpr Texture DIGITS = AtlusFont::TEXTURE<BATTLE>;
} // namespace GamePanels::NocturneFont
