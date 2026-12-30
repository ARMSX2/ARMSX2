// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The first God of War, the US disc and the European one. They are two programs with the same code and their values at other addresses.

#include "GamePanels/GodOfWarFrame.h"
#include "panels/GodOfWar/Layout.h"
#include "GamePanels/GodOfWarLevel.h"

#include <algorithm>
#include <cmath>

namespace GamePanels
{
	namespace
	{
		/// Where a program has its values and its pictures.
		struct Program
		{
			u32 state, film; // what the game does at the moment, and how far a film is
			u32 display, player; // the pointers to what the display shows and to the player
			u32 saved; // what a saved game holds of the player
			u32 screen; // the pointer to the display's film
			u32 entries; // where the entries of the display itself are in that film, or 0 for a disc with a film for each language
			u32 pictures; // where the pictures start in GS memory
			u32 meter_colours, colours; // the palettes of the blade and of the other pictures there
			u32 menu, menu_colours; // the pictures of the menus, and their palettes
		};

		constexpr Program US = {
			.state = 0x29e560, .film = 0x29c838, .display = 0x29cb94, .player = 0x29cd58, .saved = 0x302cc0, .screen = 0x29cc6c, .entries = 0x3e570,
			.pictures = 0x23e000, .meter_colours = 0x6a7820, .colours = 0x6a27c0, .menu = 0x1f67a30, .menu_colours = 0x6b36e0,
		};
		constexpr Program EUROPE = {
			.state = 0x29f3a8, .film = 0x29d478, .display = 0x29d974, .player = 0x29db9c, .saved = 0x304d40, .screen = 0x29da74, .entries = 0,
			.pictures = 0x26e000, .meter_colours = 0x6766a0, .colours = 0x1f94ab0, .menu = 0x1f59270, .menu_colours = 0x682120,
		};

		/// What the player can put red orbs into. A bit of what he owns says whether he has it.
		struct Relic
		{
			u32 item; // or 0 for what he always has
			u32 level; // where a byte of what is saved has it, 0 for the first level
			u32 spent; // where a half word there has the orbs in it since the last level
			u16 costs[4]; // of the next level, by the level now, or 0 at the last
		};

		constexpr u32 TRIDENT = 0x100;

		// In the order of the game's power-up menu. The game has the costs only as texts in the script of that menu, and not at
		// the same places on all discs with this program.
		constexpr Relic RELICS[RELIC_COUNT] = {
			{0, 0x7d, 0x74, {1500, 2250, 3750, 9000}}, // Blades of Chaos
			{0x04, 0x78, 0x6a, {1650, 4500}}, // Poseidon's Rage
			{0x08, 0x79, 0x6c, {3000, 7500}}, // Medusa's Gaze
			{0x10, 0x7a, 0x6e, {750, 3500}}, // Zeus' Fury
			{0x40, 0x7c, 0x72, {3750, 10000}}, // Blade of Artemis
			{0x20, 0x7b, 0x70, {4500, 10000}}, // Army of Hades
		};
		constexpr s32 BLADES = 0, BLADE_OF_ARTEMIS = 4;

		// The game's numbers for the magic in hand are 0 for none and 3 to 6, here by their places in RELICS.
		constexpr s32 SPELLS[] = {-1, -1, -1, 1, 2, 3, 5};

		template <const Program& P>
		bool ReadGodOfWar(const Memory& m, Frame& f)
		{
			GodOfWarFrame panel{f};
			// 11 is play. The title, the power-up menu, the menu after death and saving have other numbers.
			if (m.Read(P.state) != 11)
				return false;
			// While a film plays. The numbers before 11 are for one that loads, and the game goes on behind it.
			if (m.Read(P.film) == 11)
				return false;

			const u32 display = m.Object(P.display), player = m.Object(P.player);
			const u32 body = player ? m.Object(player) : 0;
			if (!display || !body)
				return false;
			const float health = m.Read<float>(body + 0x178), capacity = m.Read<float>(body + 0x17c);
			if (!(health > 0 && health <= capacity && capacity <= 1000))
				return false;

			// Level 0 is for a player who has no magic yet.
			const u32 magic_level = m.Read<u8>(P.saved + 0x77), blades = m.Read<u8>(P.saved + 0x7d);
			if (magic_level > 5 || blades > 5)
				return false;
			// Tables with a row for each level stand before what is saved.
			const float magic = m.Read<float>(P.saved + 0x5c), magic_cap = m.Read<float>(P.saved - 0x3cc + magic_level * 4);
			if (!(magic >= 0 && magic <= magic_cap && magic_cap <= 1000))
				return false;

			const u32 items = m.Read<u16>(P.saved + 0x82), spell = m.Read<u8>(P.saved + 0x7e);
			if (spell >= std::size(SPELLS))
				return false;

			// Never 0 while he is alive.
			panel.health() = std::max<s32>(std::lround(health), 1);
			panel.capacity() = std::lround(capacity);
			panel.magic() = magic_level ? std::lround(magic) : -1;
			panel.magicCap() = std::lround(magic_cap);
			panel.money() = m.Read<u16>(P.saved + 0x68);
			panel.eyes() = m.Read<u8>(P.saved + 0x7f);
			panel.feathers() = m.Read<u8>(P.saved + 0x80);
			panel.keys() = m.Read<u8>(P.saved + 0x81);
			panel.trident() = (items & TRIDENT) != 0;

			// The level of the blades says whether the player has the rage.
			const float rage = m.Read<float>(P.saved + 0x60);
			panel.rage() = m.Read(P.saved - 0x34c + blades * 80) && rage >= 0 && rage <= 100 ? std::lround(rage) : -1;

			// In the last fight he has none of these.
			panel.selected() = panel.spell() = -1;
			if (m.Read(display + 0x1b8) != 0)
				return true;
			panel.weapons() = RELIC_COUNT;
			panel.selected() = (m.Read(player + 0xc) & 0x20) ? BLADE_OF_ARTEMIS : BLADES;
			for (u32 i = 0; i < RELIC_COUNT; i++)
			{
				const Relic& relic = RELICS[i];
				if (relic.item && !(items & relic.item))
					continue;
				const u32 level = m.Read<u8>(P.saved + relic.level);
				const s32 cost = level < std::size(relic.costs) ? relic.costs[level] : 0;
				panel.relicLevel(i) = level + 1;
				panel.missing(i) = std::max<s32>(cost - m.Read<u16>(P.saved + relic.spent), 0);
				panel.cost(i) = cost;
			}
			if (const s32 at = SPELLS[spell]; at >= 0 && panel.relicLevel(at))
				panel.spell() = at;
			return true;
		}

		/// The game's display is a film of small pictures. An entry of the film has the number of a picture's place, and above it
		/// the number of a colour that the picture is multiplied with. The European disc has a film for each language, with texts of
		/// another length before the entries, but the two that count are at the same places among them. Each has a name.
		template <const Program& P>
		std::vector<Switch> GodOfWarSwitches(const Memory& m)
		{
			constexpr u32 no_colour = 22; // the number of one that lets nothing through
			const u32 screen = m.Object(P.screen), film = m.Object(screen + 0x18) + 0xc, colours = m.Object(film + 0x54);
			const u32 entries = m.Object(film + 0x44), names = m.Object(film + 0x5c);
			// There are altered US discs with the same program and another film. Theirs is left alone.
			if (m.Read(screen) != 0xc0de1111 || m.Read(film) != 0x21 || m.Read(film + 4) != 0x1e000004 || m.Read(film + 8) != 0x25803200 ||
				(P.entries && entries != film + P.entries) || m.Read<u64>(colours + no_colour * 8) != 0x0000010001000100)
				return {};
			const u32 meter = entries + 0x44c, helmet = entries + 0x488;
			if (!m.Text(names + m.Read<u16>(meter + 4), "MainMeter") || !m.Text(names + m.Read<u16>(helmet + 4), "CoolMeter"))
				return {};
			const auto entry = [&m](u32 items, u32 at) {
				const u32 place = m.Read<u16>(at);
				return Switch{items, at, ~0u, no_colour << 16 | place, place};
			};
			const Switch words[] = {
				// The blade with both bars, the magic in hand and the orbs.
				entry(Bit(Item::Health) | Bit(Item::Magic) | Bit(Item::Money), meter),
				entry(Bit(Item::Rage), helmet),
			};
			return FixedSwitches(m, words);
		}

		// The game reuses the palettes' places in GS memory, so the originals are read from main memory. The pictures of the
		// gauges stay in GS memory all the time, and those of the menus in main memory.
		template <const Program& P>
		constexpr Texture GOD_OF_WAR_TEXTURES[] = {
			{"meter", 256, 96, 8, Layout::High, P.pictures + 0x24800, P.meter_colours, 0xced02c13, 0x73493b9e},
			{"eye", 64, 64, 8, Layout::High, P.pictures, P.colours, 0x75e8b91c, 0x9fa54815},
			{"feather", 128, 64, 8, Layout::High, P.pictures + 0x4000, P.colours + 0xf60, 0x394bfb20, 0x09f38e87},
			{"poseidon", 32, 32, 8, Layout::High, P.pictures + 0x1d000, P.colours + 0x20b0, 0x776ba75f, 0xa841b0d4},
			{"medusa", 32, 32, 8, Layout::High, P.pictures + 0x1e000, P.colours + 0x2500, 0xa741e749, 0xc58bacfc},
			{"zeus", 32, 32, 8, Layout::High, P.pictures + 0x1f000, P.colours + 0x2950, 0x8ef0e853, 0x841f1339},
			{"hades", 32, 32, 8, Layout::High, P.pictures + 0x20000, P.colours + 0x2da0, 0x0a5f1c6e, 0x39e0c07d},
			{"chaos", 32, 32, 8, Layout::Linear, P.menu + 0x420, P.menu_colours + 0x1140, 0xcf4eacd8, 0xa17c9638},
			{"artemis", 32, 32, 8, Layout::Linear, P.menu, P.menu_colours + 0x1590, 0x6fd065c9, 0x8b0c14a9},
			{"trident", 32, 32, 8, Layout::Linear, P.menu + 0x4ca0, P.menu_colours, 0xb5354ea0, 0xa5a05174},
			{"muse", 32, 32, 8, Layout::Linear, P.menu + 0x4880, P.menu_colours + 0x450, 0xcae88edd, 0x9dd4ca56},
		};

		/// The panel's background, a wall and a carved panel of one of the game's levels.
		bool GodOfWarPictures(const SectorReader& read, s32, const Publish& publish)
		{
			constexpr GodOfWarLevel::Picture pictures[] = {
				{"stone", "GFX_stnBlock03a", 0xca767037, 0x29311b67},
				{"frieze", "GFX_decorCurly", 0x1dc4e223, 0xb71f388e},
			};
			// For each file its name, size and place.
			constexpr u32 place = 20;
			const GodOfWarLevel::Files files = GodOfWarLevel::ReadFiles(read);
			const u32 level = GodOfWarLevel::Find(files.list, "ATHN03A.WAD");
			return GodOfWarLevel::PublishPictures(read, files.start + Memory{files.list}.Read(level + place), pictures, publish);
		}

		template <const Program& P>
		constexpr Panel PANEL = {
			.read = ReadGodOfWar<P>,
			.memory = GOD_OF_WAR_TEXTURES<P>,
			.disc = GodOfWarPictures,
			.switches = GodOfWarSwitches<P>,
		};
	} // namespace

	constexpr Panel GodOfWarPanel = PANEL<US>;
	constexpr Panel GodOfWarEuropePanel = PANEL<EUROPE>;
} // namespace GamePanels
