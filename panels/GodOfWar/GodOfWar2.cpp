// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// God of War II, the US disc and the European one. They are two programs with the same code and their values at other addresses.

#include "GamePanels/GodOfWarFrame.h"
#include "GamePanels/GodOfWarLevel.h"

#include <cmath>

namespace GamePanels
{
	namespace
	{
		/// Where a program has its values, and in what its display differs from that of the other one.
		struct Program
		{
			u32 shown, player; // the pointers to what the display shows and to the player
			u32 values; // health, magic and the orbs, as the display has them
			u32 saved; // what a saved game holds of the player
			u32 screen; // the pointer to the list of the game's screens
			std::string_view languages; // the letters that the display's name can end in, one for each language
			u32 elements, labels, sprites; // how many the display has
			u32 colours; // where the table of its colours is
			u32 deeper; // how much farther on the pictures lie that are inside of others
			u32 rage; // where the picture of the rage is
			u32 no_colour; // the number of a colour that is all 0
			u32 far_away; // the number of a place that is off the screen
			u32 pictures; // where the pictures start in GS memory
			Place meter, eye; // their palettes in main memory
		};

		constexpr Program US = {
			.shown = 0x2d85e4, .player = 0x2d8734, .values = 0x2d8748, .saved = 0x335834, .screen = 0x3bf004, .languages = "A",
			.elements = 0x57c, .labels = 0x22c, .sprites = 0x1dd, .colours = 0x592a8, .deeper = 0, .rage = 0x3a5d4,
			.no_colour = 925, .far_away = 5379, .pictures = 0x1a9c00, .meter = {0x459a70, 0xd30}, .eye = {0x459b30, 0xd0},
		};
		// French, German, Italian, Russian, Spanish and English.
		constexpr Program EUROPE = {
			.shown = 0x2d7f74, .player = 0x2d80c4, .values = 0x2d80d8, .saved = 0x335234, .screen = 0x3c0b44, .languages = "FGIRSU",
			.elements = 0x57d, .labels = 0x230, .sprites = 0x1db, .colours = 0x5770c, .deeper = 0x14, .rage = 0x3a0ac,
			.no_colour = 895, .far_away = 5096, .pictures = 0xd1c00, .meter = 0x718db0, .eye = 0x71ce60,
		};

		template <const Program& P>
		bool ReadGodOfWar2(const Memory& m, Frame& f)
		{
			GodOfWarFrame panel{f};
			const float health = m.Read<float>(P.values), capacity = m.Read<float>(P.values + 4);
			const float magic = m.Read<float>(P.values + 8), magic_cap = m.Read<float>(P.values + 12);
			const u32 orbs = m.Read(P.values + 24);
			// The display never goes below 1. The player's own health does, and then the game is over.
			const float own = m.Read<float>(m.Object(P.player) - 0x388);
			if (!m.Object(P.shown) || !(own > 0) ||
				!(capacity > 0 && capacity <= 10000 && health >= 0 && health <= capacity) ||
				!(magic_cap >= 0 && magic_cap <= 10000 && magic >= 0 && magic <= magic_cap) || orbs > 99999999)
				return false;
			panel.health() = std::lround(health);
			panel.capacity() = std::lround(capacity);
			panel.magic() = std::lround(magic);
			panel.magicCap() = std::lround(magic_cap);
			panel.money() = orbs;
			panel.eyes() = m.Read<u8>(P.saved + 0x42);
			panel.feathers() = m.Read<u8>(P.saved + 0x43);
			// -1 until the story gives the player the rage meter.
			const float rage = m.Read<float>(P.saved + 0x14);
			panel.rage() = (m.Read(P.saved) & 0x200) && rage >= 0 && rage <= 100 ? std::lround(rage) : -1;
			return true;
		}

		/// The game's display is a film, which it loads with each part of the world. An entry of the film places a picture and
		/// gives it a colour, both by number.
		template <const Program& P>
		std::vector<Switch> GodOfWar2Switches(const Memory& m)
		{
			// The highest bit of such a pointer is a mark of the game's own. The letter in the name's checksum is the language.
			const u32 screen = m.Read(P.screen) & 0x7fffffff, letter = m.Read(screen + 8) - 0xc11393de;
			const u32 film = m.Object(screen + 0xc) - 4;
			if (letter > 'Z' || P.languages.find(static_cast<char>(letter)) == P.languages.npos || m.Read(film + 4) != 0x1b ||
				m.Read(film + 0x2c) != film + P.colours || m.Read(film + 0x3c) != P.elements || m.Read(film + 0x40) != 0x115 ||
				m.Read(film + 0x4c) != P.labels || m.Read(film + 0x54) != P.sprites || m.Read<u64>(film + P.colours + P.no_colour * 8) != 0)
				return {};
			const auto colour = [film](u32 items, u32 entry) {
				return Switch{items, film + entry + 4, 0xffff0000, P.no_colour << 16, 0};
			};
			// Later in the story the blade around the two bars has a third one, which the panel does not have.
			const bool third_bar = m.Read(P.saved) & 0x400;
			const u32 blade = Bit(Item::Health) | Bit(Item::Magic) | (third_bar ? Bit(Item::Other) : 0);
			const Switch words[] = {
				colour(Bit(Item::Health), P.deeper + 0x13d00), // the ground of the bar
				colour(Bit(Item::Health), P.deeper + 0x13d0c),
				colour(Bit(Item::Health), P.deeper + 0x13d3c), // two glints
				colour(Bit(Item::Health), P.deeper + 0x13d48),
				colour(Bit(Item::Magic), P.deeper + 0x13ce8), // the ground of the bar
				colour(Bit(Item::Magic), P.deeper + 0x13cf4),
				colour(blade, P.deeper + 0x13cd0),
				colour(Bit(Item::Money), P.deeper + 0xeb70),
				colour(Bit(Item::Rage), P.rage),
				// The flames around the full meter take no colour. They follow a picture that has a place.
				{Bit(Item::Rage), film + P.deeper + 0x15f48, 0xffff, P.far_away, 0},
			};
			return FixedSwitches(m, words);
		}

		// The game reuses the palettes' places in GS memory, so the originals are read from main memory.
		template <const Program& P>
		constexpr Texture GOD_OF_WAR_2_TEXTURES[] = {
			{"meter", 256, 96, 8, Layout::High, P.pictures, P.meter, 0x03b79865, 0x71fb102f},
			{"eye", 64, 64, 8, Layout::High, P.pictures + 0x26600, P.eye, 0x38f298af, 0x9c4143e0},
		};

		/// The panel's background, a wall and a border of one of the game's levels. In memory only while that level is.
		bool GodOfWar2Pictures(const SectorReader& read, s32, const Publish& publish)
		{
			constexpr GodOfWarLevel::Picture pictures[] = {
				{"stone", "GFX_rockPlain03", 0x03ca3b8a, 0x9896f4fa},
				{"frieze", "GFX_templeTrimA128", 0xb81b2a7c, 0x6585e41d},
			};
			// How many files there are; then for each its name, size, how often it is there and the number of the first of its places;
			// then all places.
			constexpr u32 number = 32, size = 36;
			const GodOfWarLevel::Files files = GodOfWarLevel::ReadFiles(read);
			const Memory list{files.list};
			const u32 level = GodOfWarLevel::Find(files.list, "ISLE06.WAD");
			const u32 place = 4 + list.Read(0) * size + list.Read(level + number) * 4;
			return GodOfWarLevel::PublishPictures(read, files.start + list.Read(place), pictures, publish);
		}

		template <const Program& P>
		constexpr Panel PANEL = {
			.read = ReadGodOfWar2<P>,
			.memory = GOD_OF_WAR_2_TEXTURES<P>,
			.disc = GodOfWar2Pictures,
			.switches = GodOfWar2Switches<P>,
		};
	} // namespace

	constexpr Panel GodOfWar2Panel = PANEL<US>;
	constexpr Panel GodOfWar2EuropePanel = PANEL<EUROPE>;
} // namespace GamePanels
