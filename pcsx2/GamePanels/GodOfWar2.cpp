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

		/// The game's display is a film, which it loads with each part of the world. An entry of the film places a picture and
		/// gives it a colour, both by number.
		std::vector<Switch> GodOfWar2Switches(const Memory& m)
		{
			constexpr u32 no_colour = 925; // the number of one that is all 0
			constexpr u32 far_away = 5379; // the number of a place that is off the screen
			const u32 screen = m.Object(0x3bf004);
			const u32 film = m.Object(screen + 0xc) - 4;
			if (!screen || m.Read(screen + 8) != 0xc113941f || m.Read(film + 4) != 0x1b || m.Read(film + 0x3c) != 0x57c ||
				m.Read(film + 0x40) != 0x115 || m.Read(film + 0x4c) != 0x22c || m.Read(film + 0x54) != 0x1dd ||
				m.Read<u64>(m.Object(film + 0x2c) + no_colour * 8) != 0)
				return {};
			const auto colour = [film](u32 items, u32 entry) {
				return Switch{items, film + entry + 4, 0xffff0000, no_colour << 16, 0};
			};
			// Later in the story the blade around the two bars has a third one, which the panel does not have.
			const bool third_bar = m.Read(0x335834) & 0x400;
			const u32 blade = Bit(Item::Health) | Bit(Item::Magic) | (third_bar ? Bit(Item::Other) : 0);
			const Switch words[] = {
				colour(Bit(Item::Health), 0x13d00), // the ground of the bar
				colour(Bit(Item::Health), 0x13d0c),
				colour(Bit(Item::Health), 0x13d3c), // two glints
				colour(Bit(Item::Health), 0x13d48),
				colour(Bit(Item::Magic), 0x13ce8), // the ground of the bar
				colour(Bit(Item::Magic), 0x13cf4),
				colour(blade, 0x13cd0),
				colour(Bit(Item::Money), 0xeb70),
				colour(Bit(Item::Rage), 0x3a5d4),
				// The flames around the full meter take no colour. They follow a picture that has a place.
				{Bit(Item::Rage), film + 0x15f48, 0xffff, far_away, 0},
			};
			return FixedSwitches(m, words);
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

	constexpr Panel GOD_OF_WAR_2_PANEL = {
		.read = ReadGodOfWar2,
		.memory = GOD_OF_WAR_2_TEXTURES,
		.pictures = GOD_OF_WAR_2_PICTURES,
		.switches = GodOfWar2Switches,
	};
} // namespace GamePanels
