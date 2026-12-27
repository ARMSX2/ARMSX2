// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The first God of War, the US disc.

#include "GamePanels/Panel.h"

#include <algorithm>
#include <cmath>

namespace GamePanels
{
	namespace
	{
		/// What the player can put red orbs into. A bit of ITEMS says whether he has it.
		struct Relic
		{
			u32 item; // or 0 for what he always has
			u32 level; // the address of a byte, 0 for the first level
			u32 spent; // the address of a half word, the orbs in it since the last level
			u16 costs[4]; // of the next level, by the level now, or 0 at the last
		};

		constexpr u32 ITEMS = 0x302d42, BLADES_LEVEL = 0x302d3d;
		constexpr u32 TRIDENT = 0x100;

		// In the order of the game's power-up menu. The game has the costs only as texts in the script of that menu, and not at
		// the same places on all discs with this program.
		constexpr Relic RELICS[RELIC_COUNT] = {
			{0, BLADES_LEVEL, 0x302d34, {1500, 2250, 3750, 9000}}, // Blades of Chaos
			{0x04, 0x302d38, 0x302d2a, {1650, 4500}}, // Poseidon's Rage
			{0x08, 0x302d39, 0x302d2c, {3000, 7500}}, // Medusa's Gaze
			{0x10, 0x302d3a, 0x302d2e, {750, 3500}}, // Zeus' Fury
			{0x40, 0x302d3c, 0x302d32, {3750, 10000}}, // Blade of Artemis
			{0x20, 0x302d3b, 0x302d30, {4500, 10000}}, // Army of Hades
		};
		constexpr s32 BLADES = 0, BLADE_OF_ARTEMIS = 4;

		// The game's numbers for the magic in hand are 0 for none and 3 to 6, here by their places in RELICS.
		constexpr s32 SPELLS[] = {-1, -1, -1, 1, 2, 3, 5};

		bool ReadGodOfWar(const Memory& m, Frame& f)
		{
			// 11 is play. The title, the power-up menu, the menu after death and saving have other numbers.
			if (m.Read(0x29e560) != 11)
				return false;
			// While a film plays. The numbers before 11 are for one that loads, and the game goes on behind it.
			if (m.Read(0x29c838) == 11)
				return false;

			const u32 display = m.Object(0x29cb94), player = m.Object(0x29cd58);
			const u32 body = player ? m.Object(player) : 0;
			if (!display || !body)
				return false;
			const float health = m.Read<float>(body + 0x178), capacity = m.Read<float>(body + 0x17c);
			if (!(health > 0 && health <= capacity && capacity <= 1000))
				return false;

			// Level 0 is for a player who has no magic yet.
			const u32 magic_level = m.Read<u8>(0x302d37), blades = m.Read<u8>(BLADES_LEVEL);
			if (magic_level > 5 || blades > 5)
				return false;
			const float magic = m.Read<float>(0x302d1c), magic_cap = m.Read<float>(0x3028f4 + magic_level * 4);
			if (!(magic >= 0 && magic <= magic_cap && magic_cap <= 1000))
				return false;

			const u32 items = m.Read<u16>(ITEMS), spell = m.Read<u8>(0x302d3e);
			if (spell >= std::size(SPELLS))
				return false;

			// Never 0 while he is alive.
			f[Health] = std::max<s32>(std::lround(health), 1);
			f[Capacity] = std::lround(capacity);
			f[Magic] = magic_level ? std::lround(magic) : -1;
			f[MagicCap] = std::lround(magic_cap);
			f[Money] = m.Read<u16>(0x302d28);
			f[Eyes] = m.Read<u8>(0x302d3f);
			f[Feathers] = m.Read<u8>(0x302d40);
			f[Keys] = m.Read<u8>(0x302d41);
			f[Trident] = (items & TRIDENT) != 0;

			// The level of the blades says whether the player has the rage.
			const float rage = m.Read<float>(0x302d20);
			f[Rage] = m.Read(0x302974 + blades * 80) && rage >= 0 && rage <= 100 ? std::lround(rage) : -1;

			// In the last fight he has none of these.
			f[Selected] = f[Spell] = -1;
			if (m.Read(display + 0x1b8) != 0)
				return true;
			f[Weapons] = RELIC_COUNT;
			f[Selected] = (m.Read(player + 0xc) & 0x20) ? BLADE_OF_ARTEMIS : BLADES;
			for (u32 i = 0; i < RELIC_COUNT; i++)
			{
				const Relic& relic = RELICS[i];
				s32* values = &f[Points + i * RELIC_SIZE];
				if (relic.item && !(items & relic.item))
					continue;
				const u32 level = m.Read<u8>(relic.level);
				const s32 cost = level < std::size(relic.costs) ? relic.costs[level] : 0;
				values[0] = level + 1;
				values[1] = std::max<s32>(cost - m.Read<u16>(relic.spent), 0);
				values[2] = cost;
			}
			if (const s32 at = SPELLS[spell]; at >= 0 && f[Points + at * RELIC_SIZE])
				f[Spell] = at;
			return true;
		}

		/// The game's display is a film of small pictures. An entry of the film has the number of a picture's place, and above it
		/// the number of a colour that the picture is multiplied with. There are discs with the same program and another film,
		/// which has something else at these places.
		std::vector<Switch> GodOfWarSwitches(const Memory& m)
		{
			constexpr u32 no_colour = 22; // the number of one that lets nothing through
			const u32 screen = m.Object(0x29cc6c), film = m.Object(screen + 0x18) + 0xc, colours = m.Object(film + 0x54);
			if (m.Read(screen) != 0xc0de1111 || m.Read(film) != 0x21 || m.Read(film + 4) != 0x1e000004 || m.Read(film + 8) != 0x25803200 ||
				m.Read(film + 0xc) != 0x3a8 || m.Read<u64>(colours + no_colour * 8) != 0x0000010001000100)
				return {};
			constexpr u32 meter = 0x194c, helmet = 0x194f; // their places
			const Switch entries[] = {
				// The blade with both bars, the magic in hand and the orbs.
				{Bit(Item::Health) | Bit(Item::Magic) | Bit(Item::Money), film + 0x3e9bc, ~0u, no_colour << 16 | meter, meter},
				{Bit(Item::Rage), film + 0x3e9f8, ~0u, no_colour << 16 | helmet, helmet},
			};
			return FixedSwitches(m, entries);
		}

		// The game reuses the palettes' places in GS memory, so the originals are read from main memory. The pictures of the
		// gauges stay in GS memory all the time, and those of the menus in main memory.
		constexpr Texture GOD_OF_WAR_TEXTURES[] = {
			{"meter", 256, 96, 8, Layout::High, 0x262800, 0x6a7820, 0xced02c13, 0x73493b9e},
			{"eye", 64, 64, 8, Layout::High, 0x23e000, 0x6a27c0, 0x75e8b91c, 0x9fa54815},
			{"feather", 128, 64, 8, Layout::High, 0x242000, 0x6a3720, 0x394bfb20, 0x09f38e87},
			{"poseidon", 32, 32, 8, Layout::High, 0x25b000, 0x6a4870, 0x776ba75f, 0xa841b0d4},
			{"medusa", 32, 32, 8, Layout::High, 0x25c000, 0x6a4cc0, 0xa741e749, 0xc58bacfc},
			{"zeus", 32, 32, 8, Layout::High, 0x25d000, 0x6a5110, 0x8ef0e853, 0x841f1339},
			{"hades", 32, 32, 8, Layout::High, 0x25e000, 0x6a5560, 0x0a5f1c6e, 0x39e0c07d},
			{"chaos", 32, 32, 8, Layout::Linear, 0x1f67e50, 0x6b4820, 0xcf4eacd8, 0xa17c9638},
			{"artemis", 32, 32, 8, Layout::Linear, 0x1f67a30, 0x6b4c70, 0x6fd065c9, 0x8b0c14a9},
			{"trident", 32, 32, 8, Layout::Linear, 0x1f6c6d0, 0x6b36e0, 0xb5354ea0, 0xa5a05174},
			{"muse", 32, 32, 8, Layout::Linear, 0x1f6c2b0, 0x6b3b30, 0xcae88edd, 0x9dd4ca56},
		};

		// The panel's background, a wall and a carved panel of one of the game's levels.
		constexpr DiscPicture GOD_OF_WAR_PICTURES[] = {
			{{1303558, 0x1800, 0x0517763d}, {"stone", 128, 64, 4, Layout::Linear, 728, 4888}},
			{{1303467, 0x1800, 0xebd8002f}, {"frieze", 128, 64, 4, Layout::Linear, 1912, 6072}},
		};
	} // namespace

	constexpr Panel GOD_OF_WAR_PANEL = {
		.read = ReadGodOfWar,
		.memory = GOD_OF_WAR_TEXTURES,
		.pictures = GOD_OF_WAR_PICTURES,
		.switches = GodOfWarSwitches,
	};
} // namespace GamePanels
