// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Ratchet & Clank: Up Your Arsenal, the US disc.

#include "GamePanels/RatchetClank3Frame.h"
#include "GamePanels/RatchetFrame.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <numbers>
#include <utility>

namespace GamePanels
{
	namespace
	{
		/// Where every level has its map: how many squares there are and their size, where the runs of each square end, the
		/// runs, and at the end a bit for each pixel that is still to be explored. The game counts from behind the first two
		/// words.
		constexpr u32 MAP = 0x1fa5340, MAP_START = MAP + 8;
		constexpr u32 MAP_SIZE = 512, SQUARES = 256, SQUARE_SIZE = 32;
		constexpr u32 UNEXPLORED_BYTES = MAP_SIZE * MAP_SIZE / 8;

		/// From a place in the world to a pixel of the map: east * u + u0, north * v + v0.
		struct Scale
		{
			float u = 0, u0 = 0, v = 0, v0 = 0;
		};

		struct Level
		{
			s32 number;
			u32 map; // the game's description of the map, which follows the number of the part the player is in
			u32 display; // a pointer to the game's own display
			u32 shift = 0; // how much higher than in most levels the words from 0x1d64f4 to 0x1d6694 are
			Scale parts[3] = {}; // of the map, as PartOf numbers them; none in a level without a map
		};

		/// Each level is a program of its own, so some of the game's variables are somewhere else in each. The levels that
		/// are not here are played without Ratchet, or cannot be entered.
		///
		/// A row is checked before it is used. `map` has to lead to five words that only a map's description has: the start
		/// of the map twice, the places of two pictures 4 KiB apart, and a 1. Without a map the first four are 0. `shift` has
		/// to lead to the item table and to the words that say the level is being played (ReadRatchetClank3), and `display` to
		/// something that looks like the display in all its parts (RatchetClank3Switches).
		constexpr Level LEVELS[] = {
			{1, 0x1f4020, 0x1e0358, 0, {{1.5128f, -226.0f, -1.5521f, 642.1f}, {1.5393f, -238.6f, -1.5432f, 717.1f}}},
			{2, 0x1f1660, 0x1decd8, 0, {{1.1753f, -417.7f, -1.1283f, 745.3f}, {1.5008f, 90.2f, -1.5586f, 748.4f}}},
			{3, 0x1f2820, 0x1dfcd8, 0,
				{{3.0928f, -1527.1f, -5.3435f, 2049.4f}, {1.8902f, -583.8f, -1.8632f, 511.4f}, {1.6343f, 122.3f, -1.6286f, 649.6f}}},
			{4, 0x1f2ba0, 0x1e00d8, 0,
				{{2.2058f, -681.2f, -2.1947f, 919.5f}, {1.5906f, -302.5f, -1.5619f, 504.4f}, {1.2677f, -203.6f, -1.2092f, 1122.1f}}},
			{5, 0x1f3ce0, 0x1dfed8, 0, {{1.3385f, -176.2f, -1.3711f, 672.3f}}},
			{6, 0x1f19e0, 0x1df058, 0, {{1.5473f, 139.0f, -1.7519f, 675.1f}}},
			{7, 0x1f21a0, 0x1df6d8, 0,
				{{1.8901f, -713.9f, -1.8842f, 946.9f}, {1.8462f, 132.3f, -1.9898f, 714.7f}, {1.8929f, -481.9f, -1.9129f, 1723.1f}}},
			{8, 0x1f2020, 0x1df4d8, 0, {{1.0968f, -151.0f, -1.0984f, 572.9f}}},
			{9, 0x1f2fa0, 0x1e03d8, 0,
				{{1.0406f, -49.1f, -.94468f, 1260.4f}, {.54049f, 119.3f, -.48579f, 226.8f}, {1.0167f, -496.6f, -.99683f, 855.4f}}},
			{10, 0x1f2120, 0x1df5d8, 0, {{1.9511f, -190.0f, -1.8797f, 665.1f}, {1.7756f, 44.7f, -1.956f, 609.7f}}},
			{11, 0x1f1a60, 0x1df0d8},
			{12, 0x1f3d60, 0x1e0058, 0x50, {{-1.7967f, 651.3f, 1.7565f, -212.0f}}},
			{13, 0x1f24a0, 0x1df8d8, 0, {{1.6292f, -308.8f, -1.7035f, 772.8f}}},
			{14, 0x1f2e60, 0x1df9d8, 0, {{1.6111f, -123.2f, -1.6173f, 879.0f}}},
			{16, 0x1f35e0, 0x1e0418, 0, {{2.1244f, -590.8f, -2.1205f, 1118.8f}}},
			{17, 0x1f1c60, 0x1df358, 0, {{1.885f, -623.9f, -1.9015f, 1186.5f}}},
			{18, 0x1f40a0, 0x1e03d8, 0x50, {{.79184f, -86.9f, -.74848f, 431.5f}}},
			{19, 0x1f23e0, 0x1df9d8, 0x40, {{1.2373f, -230.0f, -1.2243f, 616.5f}, {1.3925f, -161.2f, -1.2533f, 353.1f}}},
			{20, 0x1f3160, 0x1e0558, 0, {{1.0804f, 4.9f, -1.0947f, 614.5f}}},
			{21, 0x1f1a60, 0x1df0d8, 0, {{1.3602f, -112.0f, -1.3929f, 977.8f}, {1.8519f, -950.4f, -1.8004f, 1027.4f}}},
			{22, 0x1f2de0, 0x1e0058, 0, {{2.1038f, -298.5f, -2.1111f, 1013.1f}}},
			{24, 0x1f24e0, 0x1df7d8},
			{26, 0x1f3e20, 0x1e0158, 0x50, {{1.7939f, -1098.3f, -1.7632f, 853.1f}}},
			{28, 0x1f1820, 0x1def58, 0, {{.75429f, -146.8f, -.76343f, 594.4f}}},
			{29, 0x1f3ae0, 0x1dfdd8, 0x50, {{1.6817f, -293.6f, -1.6445f, 852.9f}}},
		};

		bool HasMap(const Level& level) { return level.parts[0].u != 0; }

		/// The level that is loaded, or null when it has no row or its row does not fit the program in memory.
		const Level* FindLevel(const Memory& m)
		{
			const s32 number = m.Read<s32>(0x1d545c);
			const Level* level = std::find_if(std::begin(LEVELS), std::end(LEVELS), [&](const Level& l) { return l.number == number; });
			if (level == std::end(LEVELS) || m.Read(level->map + 0x10) != 1)
				return nullptr;
			const u32 start = HasMap(*level) ? MAP_START : 0;
			const u32 shapes = m.Read(level->map + 8), unexplored = m.Read(level->map + 12);
			if (m.Read(level->map) != start || m.Read(level->map + 4) != start)
				return nullptr;
			if (!start)
				return shapes || unexplored ? nullptr : level;
			constexpr u32 most = 0x10000; // for a map; the largest takes less than half of it
			return shapes > MAP_START + SQUARES * 2 && shapes < MAP_START + most && unexplored == shapes + 0x1000 ? level : nullptr;
		}

		/// Which of a level's maps that lie side by side in one picture the player is on, by the game's own rules.
		int PartOf(s32 level, float east, float north, float height, s32 area)
		{
			switch (level)
			{
				case 1:
					return east <= 300;
				case 2:
					return east >= 116.91f && east <= 276.94f && north >= 155.16f && north <= 331.38f;
				case 3:
					return east > 452 ? 0 : east > 261 ? 1 : 2;
				case 4:
					return std::clamp(area, 0, 2);
				case 7:
					return height < 130 ? 1 : north > 600 ? 2 : 0;
				case 9:
					return area == 1 || area == 2 ? area : 0;
				case 10:
				case 19:
					return area > 0;
				case 21:
					return east > 525;
				default:
					return 0;
			}
		}

		/// Fills in where the player is on the map, which way he looks there, and how much of it he has yet to see.
		bool ReadMap(const Memory& m, const Level& level, Frame& f)
		{
			RatchetClank3Frame panel{f};
			const float east = m.Read<float>(0x1a4c60), north = m.Read<float>(0x1a4c64), height = m.Read<float>(0x1a4c68);
			const float turn = m.Read<float>(0x1a4c78); // counter-clockwise from east
			if (!(std::abs(east) < 10000 && std::abs(north) < 10000 && std::abs(height) < 10000 && std::abs(turn) < 10))
				return false;
			panel.unexplored() = -1;
			if (!HasMap(level))
				return true;

			const Scale& to = level.parts[PartOf(level.number, east, north, height, m.Read<s32>(level.map - 0x60))];
			// In mid-air he can be beside the map. Then he stays at its edge.
			constexpr float half = MAP_SIZE / 2;
			panel.east() = std::lround((std::clamp(east * to.u + to.u0, 0.0f, float(MAP_SIZE)) - half) * 100);
			panel.north() = std::lround((half - std::clamp(north * to.v + to.v0, 0.0f, float(MAP_SIZE))) * 100);
			// One map has south at the top.
			const s32 up = to.u > 0 ? 90 : 270;
			panel.facing() = ((up - static_cast<s32>(std::lround(turn * 180 / std::numbers::pi_v<float>))) % 360 + 360) % 360;

			const u32 unexplored = m.Read(level.map + 12);
			s32 count = 0;
			for (u32 i = 0; i < UNEXPLORED_BYTES; i += 8)
				count += std::popcount(m.Read<u64>(unexplored + i));
			panel.unexplored() = count;
			return true;
		}

		/// The game's table of everything the player can own. Each version of a weapon is an item of its own.
		struct Items
		{
			static constexpr s32 COUNT = 198;
			const Memory& m;
			u32 table;

			u32 At(s32 item) const { return table + item * 0xf0; }
			s32 Version(s32 item) const { return m.Read<u8>(At(item) + 1) + 1; }
			s32 Next(s32 item) const { return m.Read<s16>(At(item) + 0x46); }
			s32 Previous(s32 item) const { return m.Read<s16>(At(item) + 0x48); }
			s32 ExperienceForNext(s32 item) const { return m.Read<s32>(At(item) + 0x68); } // 0 for the last
			s32 MostRounds(s32 item) const { return m.Read<u16>(At(item) + 0x8a); } // 0 for a weapon that needs none
			bool IsWeapon(s32 item) const { return item > 0 && item < COUNT && m.Read<u8>(At(item)) == 1; }
		};

		/// The weapons the player owns, in the order of the game's own menu.
		void ReadWeapons(const Memory& m, const Items& items, Frame& f)
		{
			RatchetClank3Frame panel{f};
			constexpr u8 menu[] = {39, 119, 47, 127, 55, 135, 71, 87, 111, 63, 103, 79, 95, 143, 151, 21, 17, 22, 19, 16};
			static_assert(std::size(menu) <= RatchetFrame::GUNS);
			const u32 held = m.Read(0x1a5e08);
			panel.held() = held < u32(Items::COUNT) ? held : 0;
			panel.selected() = -1;
			for (const u8 weapon : menu)
			{
				if (m.Read<u8>(0x142ca0 + weapon) != 1)
					continue;
				const s32 item = m.Read<u8>(0x1425c0 + weapon);
				const s32 version = items.Version(item), left = m.Read<s32>(0x1427f0 + weapon * 4), most = items.MostRounds(item);
				if (!items.IsWeapon(item) || version > 8 || most > 999 || left < 0 || (most && left > most))
					continue;
				// Experience counts on from version to version.
				const s32 next = items.ExperienceForNext(item);
				const s32 before = version > 1 ? items.ExperienceForNext(items.Previous(item)) : 0;
				const s32 gained = (m.Read<s32>(0x142de0 + weapon * 4) >> 5) - before;
				const s32 percent = next > before ? static_cast<s32>(std::clamp<s64>(s64(gained) * 100 / (next - before), 0, 100)) : 100;
				if (weapon == held)
					panel.selected() = panel.weapons();
				const u32 index = panel.weapons()++;
				RatchetFrame guns{f};
				guns.setLeft(index, most ? left : 0);
				guns.setMost(index, most);
				guns.setNumber(index, weapon);
				guns.setVersion(index, version);
				guns.setProgress(index, percent);
			}
		}

		bool ReadRatchetClank3(const Memory& m, Frame& f)
		{
			RatchetClank3Frame panel{f};
			const Level* level = FindLevel(m);
			if (!level)
				return false;
			const u32 shift = level->shift;
			// The level has to be loaded, and the game must not be leaving it.
			if (m.Read(0x1d4b48) != 5 || m.Read(0x1d4b4c) != 0 || m.Read(0x1d6674 + shift) != 0)
				return false;
			// What the game is doing now, what it changes to, and what comes after: 0 is play and 4 the quick select, which
			// stops the game but not its gauges. A film and every menu have other numbers.
			const s32 now = m.Read<s32>(0x1d668c + shift);
			if ((now != 0 && now != 4) || m.Read<s32>(0x1d6690 + shift) != -2 || m.Read<s32>(0x1d6694 + shift) != now)
				return false;
			// Clank and Qwark have gauges of their own, and so has a vehicle. In the last state Ratchet is not in the scene.
			constexpr u32 in_vehicle = 0x31, away = 0x74;
			const u32 state = m.Read(0x1a71a4);
			if (m.Read<u8>(0x1a71c4) != 0 || state == in_vehicle || state == away)
				return false;

			panel.health() = m.Read<s32>(0x1a7430);
			panel.capacity() = m.Read<s32>(0x142668);
			panel.money() = m.Read<s32>(0x142660);
			if (panel.health() <= 0 || panel.health() > panel.capacity() || panel.capacity() > 999 || panel.money() < 0)
				return false;
			// What it takes to the next level of health is not set at the last one.
			const s32 next = m.Read<s32>(0x1a7494), before = m.Read<s32>(0x1a7498);
			if (before >= 0 && next > before)
			{
				panel.experienceCap() = next - before;
				panel.experience() = std::clamp((m.Read<s32>(0x142694) >> 5) - before, 0, panel.experienceCap());
			}

			// The table comes after two headers of 64 bytes, and the pointer leads to the one in use. Two versions of the
			// first weapon have to point to each other.
			const u32 table = m.Object(0x1d64f4 + shift), second = m.Read(0x1d55e8);
			if (!table || second > 1)
				return false;
			const Items items{m, table + (second ? 0x40 : 0x80)};
			if (!items.IsWeapon(39) || items.Next(39) != 40 || items.Previous(40) != 39)
				return false;
			ReadWeapons(m, items, f);

			panel.scene() = level->number;
			return ReadMap(m, *level, f);
		}

		/// The game's display is made of groups, and it can cut a group to a rectangle, which it never does to these three. A
		/// rectangle below the screen takes the whole group away, also when it wants to come up.
		std::vector<Switch> RatchetClank3Switches(const Memory& m)
		{
			constexpr struct
			{
				Item item;
				u32 slot, elements;
			} gauges[] = {{Item::Money, 5, 7}, {Item::Weapon, 6, 11}, {Item::Health, 7, 11}};
			constexpr u32 HALF = std::bit_cast<u32>(0.5f), ONE = std::bit_cast<u32>(1.0f), BELOW = std::bit_cast<u32>(2.0f);
			const auto are = [&m](u32 address, std::initializer_list<u32> words) {
				return std::ranges::all_of(words, [&](u32 word) { return m.Read(std::exchange(address, address + 4)) == word; });
			};

			const Level* level = FindLevel(m);
			const u32 display = level ? m.Object(level->display) : 0;
			if (!display || !are(display, {0, 0, ONE, ONE}))
				return {};
			std::vector<Switch> switches;
			u32 kind = 0; // the same word in all three
			for (const auto& gauge : gauges)
			{
				const u32 group = m.Object(display + 0x50 + 4 * gauge.slot), elements = group + 100;
				if (!group || m.Read(group + 0x2c) != elements || m.Read(group) != 1 || (kind && m.Read(group + 8) != kind) ||
					(m.Read(group + 0xc) & ~1u) != 0x1e0c || m.Read(group + 0x10) != HALF || !are(group + 0x18, {ONE, ONE}) ||
					m.Read(elements + 0x48) != gauge.elements || !are(elements + 0x50, {0, 0, ONE, ONE}))
					return {};
				kind = m.Read(group + 8);
				// The middle of the rectangle, from the top of the screen, and whether the group is cut to it.
				const u32 middle = m.Read(group + 0x14), cut = m.Read(elements + 0x4c);
				const bool off = middle == BELOW && cut == 1;
				if (!off && (middle != HALF || cut != 0))
					return {};
				switches.push_back({Bit(gauge.item), group + 0x14, ~0u, BELOW, HALF, off, group + 0x2c});
				switches.push_back({Bit(gauge.item), elements + 0x4c, ~0u, 1, 0, off, group + 0x2c});
			}
			return switches;
		}

		bool GatherMap(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			const Level* level = FindLevel(m);
			if (!level || !HasMap(*level))
				return false;
			const u32 end = m.Read(level->map + 12) + UNEXPLORED_BYTES;
			if (end > memory.size())
				return false;
			data.assign(memory.begin() + MAP, memory.begin() + end);
			return true;
		}

		/// Makes a picture of what GatherMap has copied. False when it does not hold together.
		bool UnpackMap(Bytes bytes, std::vector<u32>& image)
		{
			constexpr u32 ends = 8, runs = ends + SQUARES * 2; // FindLevel has made sure that there is more than this
			const std::span<const u8> packed = bytes.first(bytes.size() - UNEXPLORED_BYTES);
			const std::span<const u8> unexplored = bytes.last(UNEXPLORED_BYTES);
			if (Word(packed.data()) != SQUARES || Word(packed.data() + 4) != SQUARE_SIZE)
				return false;
			u32 from = runs;
			for (u32 square = 0; square < SQUARES; square++)
			{
				const u32 until = MAP_START - MAP + (packed[ends + square * 2] | packed[ends + square * 2 + 1] << 8);
				if (until < from || until > packed.size())
					return false;
				// A run has 12 bits: which piece of the ground it is, 0 for none, and its length, 0 for 256. The number of
				// the piece is of no use here.
				u32 filled = 0;
				for (u32 run = 0; run < (until - from) * 2 / 3; run++)
				{
					const u32 at = from + run * 3 / 2;
					const u32 bits = (packed[at] | packed[at + 1] << 8) >> (run & 1 ? 4 : 0);
					const u32 piece = bits & 15, length = (bits >> 4 & 255) ? (bits >> 4 & 255) : 256;
					if (filled + length > SQUARE_SIZE * SQUARE_SIZE)
						return false;
					for (const u32 end = filled + length; filled < end; filled++)
					{
						const u32 pixel = (square / 16 * SQUARE_SIZE + filled / SQUARE_SIZE) * MAP_SIZE +
										  square % 16 * SQUARE_SIZE + filled % SQUARE_SIZE;
						const bool seen = !(unexplored[pixel / 8] >> pixel % 8 & 1);
						image[pixel] = !piece ? 0 : seen ? 0xffffffff : 0xff808080;
					}
				}
				if (filled != SQUARE_SIZE * SQUARE_SIZE)
					return false;
				from = until;
			}
			return true;
		}

		/// The ground is white where the player has been and grey where he has not, for the page to colour.
		bool DrawMap(Bytes data, const Publish& publish)
		{
			std::vector<u32> image(MAP_SIZE * MAP_SIZE);
			return UnpackMap(data, image) && publish("area", MAP_SIZE, MAP_SIZE, -1, image);
		}

		constexpr Drawing AREA = {GatherMap, DrawMap};

		/// Whether anything is in what was copied. While the game loads, its memory is empty.
		bool IsThere(const Buffer& data)
		{
			return std::ranges::any_of(data, [](u8 byte) { return byte != 0; });
		}

		/// One of the game's two fonts: a record for each character, and the picture with 4 bits for each pixel. They are the same in all levels.
		struct Font
		{
			const char* name;
			u32 records, pixels, crc;
		};
		constexpr Font FONTS[] = {{"wide", 0x143e44, 0x145ed0, 0x6f1c0e2d}, {"narrow", 0x14a244, 0x14c2d0, 0x8e5d1e32}};
		constexpr int FONT_WIDTH = 256, FONT_HEIGHT = 96; // more follows, which is no letters
		constexpr u32 CHARACTERS = 184, RECORD_BYTES = CHARACTERS * 8, FONT_BYTES = RECORD_BYTES + FONT_WIDTH * FONT_HEIGHT / 2;

		/// What the characters from 129 on are in Unicode. 0 is none.
		constexpr u32 FIRST_ACCENTED = 129;
		constexpr u16 ACCENTED[] = {0xa1, 0xa9, 0xaa, 0xab, 0xae, 0xb0, 0xba, 0xbb, 0xbf, 0xc0, 0xc1, 0xc2, 0xc4, 0xc7, 0xc8, 0xc9, 0xca, 0xcc,
			0xcd, 0xce, 0xcf, 0xd1, 0xd3, 0xd4, 0xd6, 0xd9, 0xda, 0xdb, 0xdc, 0xdf, 0xe0, 0xe1, 0xe2, 0xe4, 0xe7, 0, 0xe8, 0xe9, 0xea, 0xeb, 0xec,
			0xed, 0xee, 0xef, 0xf1, 0xf2, 0xf3, 0xf4, 0xf6, 0xf9, 0xfa, 0xfb, 0xfc, 0x152, 0x153};
		static_assert(std::size(ACCENTED) == CHARACTERS - FIRST_ACCENTED);

		bool GatherFonts(Bytes memory, Buffer& data)
		{
			data.clear();
			for (const Font& font : FONTS)
			{
				data.insert(data.end(), &memory[font.records], &memory[font.records + RECORD_BYTES]);
				data.insert(data.end(), &memory[font.pixels], &memory[font.pixels + FONT_BYTES - RECORD_BYTES]);
			}
			return IsThere(data);
		}

		bool DrawFonts(Bytes data, const Publish& publish)
		{
			for (const Font& font : FONTS)
			{
				const Bytes part = data.first(FONT_BYTES), pixels = part.subspan(RECORD_BYTES);
				data = data.subspan(FONT_BYTES);
				if (Checksum(part) != font.crc)
					return false;
				std::vector<Letter> letters;
				for (u32 i = ' '; i < CHARACTERS; i++)
				{
					// Its place in the picture, what it is moved to the left and down in eighths of a pixel, and its size.
					const u8* const record = &part[i * 8];
					const u32 size = record[6] | record[7] << 8;
					const float width = size >> 7 & 63, height = (size & 127) / 2.0f, back = (record[3] - 8) / 8.0f;
					const u32 character = i < FIRST_ACCENTED ? i : ACCENTED[i - FIRST_ACCENTED];
					if (i == ' ')
						letters.push_back({' ', 0, 0, 0, 0, 0, 0, width});
					else if (i < 127 || (i >= FIRST_ACCENTED && character))
						letters.push_back({float(character), float(record[2]), float(record[4]), width, height, -back, s8(record[5]) / 8.0f, width - back});
				}
				std::vector<u32> image(FONT_WIDTH * FONT_HEIGHT);
				for (size_t i = 0; i < image.size(); i++)
					image[i] = (pixels[i / 2] >> (i & 1 ? 4 : 0) & 15) * 0x11000000u | 0xffffff;
				if (!PublishLetters(publish, font.name, FONT_WIDTH, FONT_HEIGHT, image, letters))
					return false;
			}
			return true;
		}

		constexpr Drawing LETTERS = {GatherFonts, DrawFonts};

		/// A corner of one of the plates that the game's gauges lie on. The game draws a plate at any length: its corners belong to one of its
		/// two ends, and count from there. A plate of one length has only the first end.
		struct Corner
		{
			float plate, end, x, y;
		};

		/// The plates are flat shapes in a library, which is the same in all levels: that of the nanotech gauge, the weapon's and the bolts', and
		/// for each what it is filled with and then its lines.
		constexpr u32 SHAPES = 0x1fbf090, PLATES[] = {0x8d, 0x8c, 0x20, 0x1f, 0x24, 0x23};
		constexpr u32 PLATES_CRC = 0xd64b14f1;

		/// Copies for each plate how many corners and pieces it has, the four corners of each piece, and the corners.
		bool GatherPlates(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			const u32 count = std::min(m.Read(SHAPES + 0x18), 1000u);
			data.clear();
			for (const u32 plate : PLATES)
			{
				u32 shape = 0; // the library has the number and the place of each
				for (u32 i = 0; i < count && !shape; i++)
					shape = m.Read(SHAPES + 0x1c + i * 8) == plate ? m.Object(SHAPES + 0x20 + i * 8) : 0;
				const u32 corners = m.Read<u16>(shape), pieces = m.Read<u16>(shape + 2);
				const u32 places = m.Object(shape + 0x10), lists = m.Object(shape + 0x14);
				if (corners > 200 || pieces > 100) // so many have room behind any object
					return false;
				data.insert(data.end(), &memory[shape], &memory[shape] + 4);
				data.insert(data.end(), &memory[lists] + 4, &memory[lists] + 4 + pieces * 4);
				data.insert(data.end(), &memory[places], &memory[places] + corners * 4);
			}
			return IsThere(data);
		}

		bool DrawPlates(Bytes data, const Publish& publish)
		{
			if (Checksum(data) != PLATES_CRC)
				return false;
			std::vector<Corner> corners;
			for (u32 plate = 0; plate < std::size(PLATES); plate++)
			{
				const u32 count = data[0] | data[1] << 8, listed = (data[2] | data[3] << 8) * 4;
				const Bytes list = data.subspan(4, listed), places = data.subspan(4 + listed, count * 4);
				data = data.subspan(4 + listed + count * 4);
				for (const u8 i : list)
				{
					// 14 bits upwards and 14 to the right, and above them the end.
					const s32 corner = Word(&places[i * 4]);
					corners.push_back({float(plate), u32(corner) >> 28 == 2 ? 1.0f : 0.0f, float(corner << 18 >> 18), float(-(corner << 4 >> 18))});
				}
			}
			return PublishNumbers(publish, "plates", corners);
		}

		constexpr Drawing GAUGE_PLATES = {GatherPlates, DrawPlates};

		/// The large digits of the nanotech gauge and the bolt. Their pictures lie one behind the other, and so do their palettes.
		constexpr u32 SIGN_PIXELS = 0x1f8a740, SIGN_PALETTES = 0x1f5eb40, SIGNS_CRC = 0xbf2497e8;
		constexpr u32 SIGNS = 11, SIGN_SIZE = 32, SIGN_BYTES = SIGN_SIZE * SIGN_SIZE;

		bool GatherSigns(Bytes memory, Buffer& data)
		{
			data.assign(&memory[SIGN_PIXELS], &memory[SIGN_PIXELS + SIGNS * SIGN_BYTES]);
			data.insert(data.end(), &memory[SIGN_PALETTES], &memory[SIGN_PALETTES + SIGNS * SIGN_BYTES]);
			return IsThere(data);
		}

		/// The digits come side by side in one picture, which is a font for the page.
		bool DrawSigns(Bytes data, const Publish& publish)
		{
			if (Checksum(data) != SIGNS_CRC)
				return false;
			constexpr u32 digits = SIGNS - 1, wide = digits * SIGN_SIZE;
			std::vector<u32> sheet(wide * SIGN_SIZE);
			for (u32 i = 0; i < SIGNS; i++)
			{
				const auto sign = [&](const char* name, int width, int height, int level, const std::vector<u32>& pixels) {
					if (i == digits)
						return publish(name, width, height, level, pixels);
					for (u32 p = 0; p < SIGN_BYTES; p++)
						sheet[p / SIGN_SIZE * wide + i * SIGN_SIZE + p % SIGN_SIZE] = pixels[p];
					return true;
				};
				const Texture texture = {"bolt", SIGN_SIZE, SIGN_SIZE, 8, Layout::Linear, 0, 0};
				if (!Decode(texture, data.subspan(i * SIGN_BYTES, SIGN_BYTES), data.subspan((SIGNS + i) * SIGN_BYTES, SIGN_BYTES), sign))
					return false;
			}
			return publish("digits", wide, SIGN_SIZE, -1, sheet);
		}

		constexpr Drawing GAUGE_SIGNS = {GatherSigns, DrawSigns};

		constexpr Texture Icon(const char* name, u32 pixels, u32 palette, u32 pixel_crc, u32 palette_crc, Layout layout = Layout::Linear)
		{
			return {name, 32, 32, 8, layout, pixels, palette, pixel_crc, palette_crc};
		}

		// The map comes first: the page asks for that part again. Then come the weapons by their numbers, of which an open menu puts something
		// else over the ones in GS memory, and what the game's gauges are made of.
		constexpr Texture RATCHET_CLANK_3_TEXTURES[] = {
			{"area", 0, 0, 4, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &AREA},
			Icon("39", 0x1a5400, 0x1f5bf40, 0x79f48d1f, 0x629fb653, Layout::High),
			Icon("119", 0x1f88f40, 0x1f5d340, 0x9899b0e3, 0x454b9a73),
			Icon("47", 0x1a4400, 0x1f5b340, 0x599b806b, 0x1c89d863, Layout::High),
			Icon("127", 0x1f87740, 0x1f5b740, 0x91a3719b, 0x7263919d),
			Icon("55", 0x1f87340, 0x1f5af40, 0xc07209c5, 0xa358eff4),
			Icon("135", 0x1f8a340, 0x1f5e740, 0xde59455f, 0xed35ca35),
			Icon("71", 0x1f89f40, 0x1f5e340, 0x16c5cd53, 0xf06141bf),
			Icon("87", 0x1f87f40, 0x1f5c340, 0xc14ff911, 0xdb79872e),
			Icon("111", 0x1f88b40, 0x1f5cf40, 0xf0fd51b4, 0x3bfc7283),
			Icon("63", 0x1f88340, 0x1f5c740, 0xbe619057, 0xf7ce32d2),
			Icon("103", 0x1f86f40, 0x1f5ab40, 0x90f7caf5, 0x7d998aea),
			Icon("79", 0x1f88740, 0x1f5cb40, 0xceb95cc0, 0x15d51651),
			Icon("95", 0x1f87b40, 0x1f5bb40, 0xa138cb93, 0xb683feb5),
			Icon("143", 0x1f89740, 0x1f5db40, 0xcb18bbb0, 0x893f1680),
			Icon("151", 0x1f94f40, 0x1f69340, 0x0b2bdecb, 0x0a4aba09),
			Icon("21", 0x1f94b40, 0x1f68f40, 0x5ec8b4f3, 0x6d4076c5),
			Icon("17", 0x1b6800, 0x1f6ef40, 0x1146046b, 0x1175bfc4, Layout::High),
			Icon("22", 0x1a9400, 0x1f69740, 0x3f87f002, 0xe64cc482, Layout::High),
			Icon("19", 0x1f94740, 0x1f68b40, 0x4be9fbea, 0x066fe964),
			Icon("16", 0x1f89340, 0x1f5d740, 0xf92c9cd6, 0x01247a88),
			{"letters", 0, 0, 4, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &LETTERS},
			{"plates", 0, 0, 4, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &GAUGE_PLATES},
			{"signs", 0, 0, 4, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &GAUGE_SIGNS},
		};
	} // namespace

	constexpr Panel RatchetClank3Panel = {
		.read = ReadRatchetClank3,
		.memory = RATCHET_CLANK_3_TEXTURES,
		.switches = RatchetClank3Switches,
	};
} // namespace GamePanels
