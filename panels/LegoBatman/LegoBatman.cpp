// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// LEGO Batman, the US disc.

#include "panels/LegoBatman/Layout.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <string>

namespace GamePanels
{
	namespace
	{
		// ---- The game's own display ----

		/// The heroes of the two players. The one that nobody plays goes along with the other one.
		constexpr u32 HEROES = 0x4b3770;

		/// Of a hero. The numbers of his health are bytes, and PLAYED is a bit of the byte STATE.
		constexpr u32 STATE = 0x204, PLAYED = 0x80, STUDS = 0xba0, SUIT = 0x115c, RIDES = 0x1170, OWN_FACE = 0x1431, FACE = 0x15c8,
					  MOST_HEALTH = 0x15de, HEALTH = 0x15df;

		/// Whether the game counts health in halves of a heart.
		constexpr u32 HALVES = 0x4b37a8;

		/// The level's own values, where two objects say what it shows.
		constexpr u32 LEVEL = 0x4bf7b8, AREA = 0x12c, AREA_FLAGS = 0x64, SHOWS_DISPLAY = 2, MODE = 0x130, MODE_FLAGS = 0x7c, WITHOUT_STUDS = 0x140;

		/// How far the display has come in from above, and what else has to be 0 while it is the usual one.
		constexpr u32 SLIDE = 0x512048, OTHERWISE[] = {0x58a774, 0x579874, 0x4b21a4, 0x584e60, 0x4afaac, 0x4b3620};

		/// The extras that are on, each of which multiplies the studs. The game writes by how much below those of who is played.
		constexpr u32 EXTRAS = 0x4b1728, EXTRAS_ON = 0x10;
		constexpr struct
		{
			u8 bit;
			s32 factor;
		} FACTORS[] = {{0x04, 2}, {0x08, 4}, {0x10, 6}, {0x20, 8}, {0x40, 10}};

		/// The loop over the two heroes passes by one that is not there. Now it passes by both.
		constexpr Switch SWITCHES[] = {{Bit(Item::Health), 0x1dc83c, ~0u, 0x50000229, 0x52400229}};

		std::vector<Switch> LegoBatmanSwitches(const Memory& m) { return FixedSwitches(m, SWITCHES); }

		// ---- One reading ----

		/// The numbers of the heroes, and which of the pictures each one has. The game draws 192 as 206.
		constexpr struct
		{
			u8 hero, picture;
		} FACES[] = {
			{0, 0}, {1, 1}, {2, 12}, {4, 2}, {5, 95}, {7, 3}, {8, 102}, {9, 20}, {10, 100}, {11, 4}, {12, 7}, {13, 33}, {14, 21},
			{15, 17}, {16, 48}, {17, 23}, {18, 99}, {19, 34}, {20, 32}, {21, 25}, {22, 22}, {24, 14}, {25, 13}, {26, 46}, {27, 18},
			{28, 15}, {29, 16}, {30, 19}, {31, 31}, {33, 47}, {41, 24}, {43, 55}, {44, 43}, {45, 53}, {46, 54}, {48, 97}, {49, 96},
			{50, 49}, {51, 6}, {52, 5}, {53, 6}, {54, 45}, {55, 35}, {56, 38}, {57, 52}, {58, 51}, {59, 40}, {60, 41}, {61, 42},
			{63, 26}, {64, 44}, {65, 98}, {66, 67}, {67, 26}, {68, 50}, {69, 56}, {70, 56}, {71, 66}, {72, 39}, {73, 34}, {74, 0},
			{76, 0}, {83, 70}, {84, 70}, {100, 72}, {129, 57}, {130, 58}, {131, 60}, {132, 36}, {158, 71}, {186, 63}, {189, 59},
			{192, 62}, {193, 64}, {194, 64}, {196, 61}, {198, 82}, {202, 101}, {203, 103}, {204, 73}, {205, 69}, {206, 62},
			{208, 65}, {209, 76}, {210, 86}, {214, 79}, {215, 78}, {216, 70}, {220, 80}, {221, 81}, {222, 74}, {223, 15},
			{224, 77},
		};

		/// The suits, and the pictures of the four who wear them.
		constexpr u32 SUITS = 0x4a1d08, SUIT_SIZE = 0x50;
		constexpr struct
		{
			u8 picture, first, suits[5];
		} WEARERS[] = {{0, 0, {0, 10, 9, 8, 11}}, {12, 0, {12, 107, 106, 105, 108}}, {1, 5, {1, 29, 30, 28, 27}}, {23, 5, {23, 111, 112, 110, 109}}};

		s32 PictureOf(const Memory& m, u32 hero, u32 vehicle)
		{
			const u32 of = vehicle && !(m.Read<u8>(hero + OWN_FACE) & 8) ? vehicle : hero;
			const auto face = std::ranges::find(FACES, m.Read<s16>(of + FACE), [](const auto& f) { return s16(f.hero); });
			if (face == std::end(FACES))
				return -1;
			const u32 suit = m.Read(hero + SUIT) - SUITS;
			for (const auto& wearer : WEARERS)
			{
				const u32 number = suit / SUIT_SIZE - wearer.first;
				if (wearer.picture == face->picture && suit % SUIT_SIZE == 0 && number < std::size(wearer.suits))
					return wearer.suits[number];
			}
			return face->picture;
		}

		/// The kinds of studs, by the picture the game has next to their number at the moment, which turns.
		s32 StudOf(s32 picture)
		{
			constexpr s32 FIRST[] = {150, 158, 166, 184};
			const auto kind = std::ranges::find_if(FIRST, [&](s32 first) { return picture >= first && picture < first + 8; });
			return kind == std::end(FIRST) ? 0 : kind - FIRST;
		}

		void ReadHero(const Memory& m, u32 hero, s32* out)
		{
			const u32 vehicle = m.Object(hero + RIDES), studs = m.Object(hero + STUDS);
			const bool played = m.Read<u8>(hero + STATE) & PLAYED;
			out[LEGO_BATMAN_PICTURE] = PictureOf(m, hero, vehicle);
			out[LEGO_BATMAN_PLAYED] = played;
			out[LEGO_BATMAN_STUDS] = studs ? std::min(m.Read(studs), 999999999u) : -1;
			out[LEGO_BATMAN_STUD] = studs ? StudOf(m.Read<s16>(studs + 8)) : 0;
			out[LEGO_BATMAN_VEHICLE] = vehicle != 0;
			if (!played)
				return;
			s32 most = m.Read<u8>(hero + MOST_HEALTH), now = m.Read<s8>(hero + HEALTH);
			if (!most)
				most = now = 1;
			else if (m.Read(HALVES) && !vehicle)
			{
				most = (most + 1) / 2;
				now = (now + 1) / 2;
			}
			out[LEGO_BATMAN_HEARTS] = std::min<s32>(most, LEGO_BATMAN_MOST_HEARTS);
			out[LEGO_BATMAN_FULL_HEARTS] = std::clamp(now, 0, out[LEGO_BATMAN_HEARTS]);
		}

		bool ReadLegoBatman(const Memory& m, Frame& f)
		{
			const u32 level = m.Object(LEVEL), area = level ? m.Object(level + AREA) : 0, mode = level ? m.Object(level + MODE) : 0;
			if (!area || !(m.Read(area + AREA_FLAGS) & SHOWS_DISPLAY) || (mode && m.Read(mode + MODE_FLAGS) & WITHOUT_STUDS) || !(m.Read<float>(SLIDE) > 0) ||
				std::ranges::any_of(OTHERWISE, [&](u32 at) { return m.Read(at) != 0; }))
				return false;
			for (u32 i = 0; i < 2; i++)
			{
				const u32 hero = m.Object(HEROES + i * 4);
				f[Points + i * LEGO_BATMAN_VALUES + LEGO_BATMAN_PICTURE] = -1;
				if (!hero)
					continue;
				f[Members]++;
				f[Points + i * LEGO_BATMAN_VALUES + LEGO_BATMAN_THERE] = 1;
				ReadHero(m, hero, &f[Points + i * LEGO_BATMAN_VALUES]);
			}
			const u32 extras = m.Object(EXTRAS), on = extras ? m.Read(extras + EXTRAS_ON) : 0;
			f[Points + LEGO_BATMAN_FACTOR] = 1;
			for (const auto& [bit, factor] : FACTORS)
				f[Points + LEGO_BATMAN_FACTOR] *= on & bit ? factor : 1;
			return f[Members] > 0;
		}

		// ---- The disc ----

		constexpr u32 SECTOR = 2048;

		/// Where in GAME.DAT the pictures are: the first ones of the things that lie around, all of the heroes, and the letters.
		constexpr u32 THINGS_FILE = 552909, HEROES_FILE = 553575, LETTERS_FILE = 567585;

		/// A picture has its colours before it, each of the two behind the commands that send it to the GS.
		constexpr u32 PICTURES = 116, FIRST_COLORS = 0x11a0, PICTURE = 0x1580, PIXELS_AFTER = 0x4c0, SIDE = 64;

		Buffer Load(const SectorReader& read, const DiscFile& file, u32 sector, u32 size)
		{
			Buffer data((size + SECTOR - 1) / SECTOR * SECTOR);
			if (file.size / SECTOR < sector + data.size() / SECTOR || !read(file.sector + sector, data))
				return {};
			return data;
		}

		/// A colour of the GS, whose alpha goes up to 128. In a palette of 256 the second and the third eight of each 32 are the other
		/// way round.
		u32 ColorOf(const u8* colors, u32 index, bool all = true)
		{
			const u32 color = Word(colors + (all ? (index & ~0x18) | (index & 8) << 1 | (index & 16) >> 1 : index) * 4);
			return std::min(color >> 24, 127u) * 255 / 127 << 24 | (color & 0xff) << 16 | (color & 0xff00) | (color >> 16 & 0xff);
		}

		bool PublishHeroes(const SectorReader& read, const DiscFile& file, const Publish& publish)
		{
			const Buffer data = Load(read, file, HEROES_FILE, FIRST_COLORS + PICTURES * PICTURE);
			if (data.empty() || std::memcmp(&data[0], "NU20", 4))
				return false;
			for (u32 i = 0; i < PICTURES; i++)
			{
				const u8* colors = &data[FIRST_COLORS + i * PICTURE];
				std::vector<u32> pixels(SIDE * SIDE);
				for (u32 p = 0; p < pixels.size(); p++)
					pixels[p] = ColorOf(colors, colors[PIXELS_AFTER + p]);
				if (!publish(("hero" + std::to_string(i)).c_str(), SIDE, SIDE, -1, pixels))
					return false;
			}
			return true;
		}

		/// Pictures of 16 colours, with a byte for each two pixels, the left one in its low half.
		constexpr struct
		{
			const char* name;
			u32 colors;
			u16 side;
			bool shape = false; // whether only the dark parts of it are wanted
		} THINGS[] = {
			{"ring0", 0xaa0, 64},
			{"ring1", 0x14a0, 64},
			{"heart", 0x2120, 16},
			{"silverheart", 0x6620, 16},
			{"bat", 0x7020, 128, true},
			{"stud0", 0x1f4a0, 32},
			{"stud1", 0x174a0, 32},
			{"stud2", 0x278a0, 32},
			{"stud3", 0x2f8a0, 32},
		};

		bool PublishThings(const SectorReader& read, const DiscFile& file, const Publish& publish)
		{
			constexpr u32 PIXELS = 0x140;
			const Buffer data = Load(read, file, THINGS_FILE, 0x2fbe0);
			if (data.empty() || std::memcmp(&data[0], "NU20", 4))
				return false;
			for (const auto& thing : THINGS)
			{
				const u8* colors = &data[thing.colors];
				std::vector<u32> pixels(thing.side * thing.side);
				for (u32 p = 0; p < pixels.size(); p++)
				{
					const u32 color = ColorOf(colors, colors[PIXELS + p / 2] >> (p % 2 * 4) & 15, false);
					pixels[p] = thing.shape ? (0xff - (color >> 16 & 0xff)) << 24 | 0xffffff : color;
				}
				if (!publish(thing.name, thing.side, thing.side, -1, pixels))
					return false;
			}
			return true;
		}

		/// The digits and the comma, side by side, in the colour in which the game has its numbers.
		bool PublishDigits(const SectorReader& read, const DiscFile& file, const Publish& publish)
		{
			constexpr u32 COLORS = 0xca0, PIXELS = 0x1160, WIDTH = 512, CELL = 28, HEIGHT = 48;
			constexpr struct
			{
				u16 x, y;
			} CHARACTERS[] = {{0, 240}, {31, 240}, {61, 240}, {92, 240}, {124, 240}, {155, 240}, {187, 240}, {217, 240}, {248, 240}, {280, 240}, {13, 288}};
			constexpr u32 COMMA = 10, COMMA_WIDTH = 14, INK = 27;
			const Buffer data = Load(read, file, LETTERS_FILE, PIXELS + WIDTH * WIDTH);
			if (data.empty() || Word(&data[0]) != 0x41160)
				return false;
			std::vector<u32> pixels(std::size(CHARACTERS) * CELL * HEIGHT);
			for (u32 i = 0; i < std::size(CHARACTERS); i++)
			{
				for (u32 y = 0; y < HEIGHT; y++)
				{
					for (u32 x = 0; x < (i == COMMA ? COMMA_WIDTH : INK); x++)
					{
						const u32 color = ColorOf(&data[COLORS], data[PIXELS + (CHARACTERS[i].y + y) * WIDTH + CHARACTERS[i].x + x]);
						pixels[(y * std::size(CHARACTERS) + i) * CELL + x] = (color & 0xffff0000) | (color >> 8 & 0xff) * 3 / 4 << 8;
					}
				}
			}
			return publish("digits", std::size(CHARACTERS) * CELL, HEIGHT, -1, pixels);
		}

		bool PublishLegoBatman(const SectorReader& read, s32, const Publish& publish)
		{
			const DiscFile file = FindFile(read, "GAME.DAT");
			// In the order in which they are on the disc.
			return PublishThings(read, file, publish) && PublishHeroes(read, file, publish) && PublishDigits(read, file, publish);
		}
	} // namespace

	constexpr Panel LegoBatmanPanel = {
		.read = ReadLegoBatman,
		.disc = PublishLegoBatman,
		.switches = LegoBatmanSwitches,
	};
} // namespace GamePanels
