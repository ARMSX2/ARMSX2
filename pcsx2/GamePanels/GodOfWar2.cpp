// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// God of War II, the US disc.

#include "GamePanels/Panel.h"

#include <cmath>

namespace GamePanels
{
	namespace
	{
		bool ReadGodOfWar2(const Memory& m, Frame& f)
		{
			const float health = m.Read<float>(0x2d8748), capacity = m.Read<float>(0x2d874c);
			const float magic = m.Read<float>(0x2d8750), magic_cap = m.Read<float>(0x2d8754);
			const u32 orbs = m.Read(0x2d8760);
			// The display never goes below 1. The player's own health does, and then the game is over.
			const u32 display = m.Object(0x2d8734);
			const float own = display ? m.Read<float>(display - 0x388) : 0;
			if (!m.Object(0x2d85e4) || !(own > 0) ||
				!(capacity > 0 && capacity <= 10000 && health >= 0 && health <= capacity) ||
				!(magic_cap >= 0 && magic_cap <= 10000 && magic >= 0 && magic <= magic_cap) || orbs > 99999999)
				return false;
			f[Health] = std::lround(health);
			f[Capacity] = std::lround(capacity);
			f[Magic] = std::lround(magic);
			f[MagicCap] = std::lround(magic_cap);
			f[Money] = orbs;
			f[Eyes] = m.Read<u8>(0x335876);
			f[Feathers] = m.Read<u8>(0x335877);
			// -1 until the story gives the player the rage meter.
			const float rage = m.Read<float>(0x335848);
			f[Rage] = (m.Read(0x335834) & 0x200) && rage >= 0 && rage <= 100 ? std::lround(rage) : -1;
			return true;
		}

		// The game reuses the palettes' places in GS memory, so the originals are read from main memory.
		constexpr Texture GOD_OF_WAR_2_TEXTURES[] = {
			{"meter", 256, 96, 8, Layout::High, 0x1a9c00, {0x459a70, 0xd30}, 0x03b79865, 0x71fb102f},
			{"eye", 64, 64, 8, Layout::High, 0x1d0200, {0x459b30, 0xd0}, 0x38f298af, 0x9c4143e0},
		};

		// The panel's background, a wall and a border of one of the game's levels. In memory only while that level is.
		constexpr DiscPicture GOD_OF_WAR_2_PICTURES[] = {
			{{967172, 0x1800, 0x81fd1160}, {"stone", 128, 64, 4, Layout::Linear, 424, 4584}},
			{{967019, 0x1800, 0x6722d0a0}, {"frieze", 128, 64, 4, Layout::Linear, 296, 4456}},
		};
	} // namespace

	constexpr Panel GOD_OF_WAR_2_PANEL = {ReadGodOfWar2, GOD_OF_WAR_2_TEXTURES, GOD_OF_WAR_2_PICTURES};
} // namespace GamePanels
