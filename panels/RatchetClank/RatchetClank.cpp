// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Ratchet & Clank, the US disc.

#include "GamePanels/RatchetClankFrame.h"
#include "GamePanels/RatchetFrame.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <bit>
#include <numbers>

namespace GamePanels
{
	namespace
	{
		/// Every level is a program of its own. What the player has is at the same place in all of them, and the game's tables
		/// are this much higher than in the first level.
		constexpr u32 SHIFTS[] = {0, 0x480, 0x600, 0x100, 0x180, 0x480, 0x780, 0x80, 0x800, 0x180, 0x480, 0xa00, 0x480, 0x300, 0x700, 0x600,
			0x480, 0x900, 0xa00};
		constexpr s32 STATION = 6; // the level whose map has a second part

		// The tables, in the first level.
		constexpr u32 DISPLAY = 0x17dc50, CATALOGUE = 0x17e4d8, SCALES = 0x182a70, MAP = 0x1841f0, ITEMS = 0x1c40b0;

		// A map: how many squares there are and their size, where the runs of each square end, and the runs. The game's pointers
		// lead behind the first two words. A bit for each pixel that is still to be explored is somewhere else.
		constexpr u32 MAP_SIZE = 512, SQUARES = 256, SQUARE_SIZE = 32;
		constexpr u32 UNEXPLORED_BYTES = MAP_SIZE * MAP_SIZE / 8, MOST_MAP_BYTES = 0x4000;

		constexpr u32 HEALTH = 0x1415f8, BOLTS = 0x15ed98;
		constexpr u32 ROUNDS = 0x13d428, OWNED = 0x13d4c0; // by item
		constexpr s32 BOMB_GLOVE = 10;

		struct Level
		{
			s32 number;
			u32 shift;
			u32 map, unexplored;
		};

		/// The level in memory. False while it is being loaded, or when its tables are not where they should be.
		bool FindLevel(const Memory& m, Level& level)
		{
			level.number = m.Read<s32>(0x15ed84);
			if (level.number < 0 || level.number >= s32(std::size(SHIFTS)))
				return false;
			level.shift = SHIFTS[level.number];
			const u32 map = m.Object(MAP + level.shift);
			level.map = map - 8;
			level.unexplored = m.Object(MAP + level.shift + 12);
			return map && m.Read(MAP + level.shift + 4) == map && m.Read(level.map) == SQUARES && m.Read(level.map + 4) == SQUARE_SIZE &&
				   level.unexplored && level.unexplored + UNEXPLORED_BYTES <= m.bytes.size() &&
				   m.Read<u16>(ITEMS + level.shift + BOMB_GLOVE * 24 + 14) == 40;
		}

		/// Fills in where the player is on the map, which way he looks there, and how much of it he has yet to see.
		bool ReadMap(const Memory& m, const Level& level, Frame& f)
		{
			RatchetClankFrame panel{f};
			const float east = m.Read<float>(0x13f3d0), north = m.Read<float>(0x13f3d4);
			const float turn = m.Read<float>(0x13f3e8); // counter-clockwise from east
			const u32 scale = SCALES + level.shift + level.number * 16;
			const float u0 = m.Read<float>(scale), u = m.Read<float>(scale + 4), v0 = m.Read<float>(scale + 8), v = m.Read<float>(scale + 12);
			if (!(std::abs(east) < 10000 && std::abs(north) < 10000 && std::abs(turn) < 10 && u > 0 && u < 10 && v < 0 && v > -10 &&
					std::abs(u0) < 10000 && std::abs(v0) < 10000))
				return false;

			// The game turns the station's second part by a quarter, and has the numbers for it in its program.
			const bool turned = level.number == STATION && m.Read(0x15fdf8) != 0;
			const float x = turned ? north * v + 1053 : east * u + u0;
			const float y = turned ? 740 - east * u : north * v + v0;
			// In mid-air he can be beside the map. Then he stays at its edge.
			constexpr float half = MAP_SIZE / 2;
			panel.east() = std::lround((std::clamp(x, 0.0f, float(MAP_SIZE)) - half) * 100);
			panel.north() = std::lround((half - std::clamp(y, 0.0f, float(MAP_SIZE))) * 100);
			panel.facing() = (((turned ? 0 : 90) - static_cast<s32>(std::lround(turn * 180 / std::numbers::pi_v<float>))) % 360 + 360) % 360;

			s32 count = 0;
			for (u32 i = 0; i < UNEXPLORED_BYTES; i += 8)
				count += std::popcount(m.Read<u64>(level.unexplored + i));
			panel.unexplored() = count;
			return true;
		}

		/// The weapons the player owns, in the order of the game's own menu.
		void ReadWeapons(const Memory& m, const Level& level, Frame& f)
		{
			RatchetClankFrame panel{f};
			constexpr u8 menu[] = {10, 16, 15, 20, 17, 14, 9, 11, 18, 13, 25, 24, 19, 21, 23};
			static_assert(std::size(menu) <= RatchetFrame::GUNS);
			for (const u8 weapon : menu)
			{
				if (m.Read<u8>(OWNED + weapon) != 1)
					continue;
				const s32 left = m.Read<s32>(ROUNDS + weapon * 4), most = m.Read<u16>(ITEMS + level.shift + weapon * 24 + 14);
				if (most > 999 || left < 0 || (most && left > most))
					continue;
				if (weapon == panel.held())
					panel.selected() = panel.weapons();
				const u32 index = panel.weapons()++;
				RatchetFrame guns{f};
				guns.setLeft(index, most ? left : 0);
				guns.setMost(index, most);
				guns.setNumber(index, weapon);
			}
		}

		bool ReadRatchetClank(const Memory& m, Frame& f)
		{
			RatchetClankFrame panel{f};
			// 0 is play, with the quick select in it. Films and every menu, the game's map too, have other numbers. The next word
			// says that the game is leaving the level.
			Level level;
			if (m.Read(0x15f5c4) != 0 || m.Read(0x15f5d8) != 0 || !FindLevel(m, level))
				return false;
			// Clank on his own has a health of his own and no weapons. The game shows no health for anyone else, nor in one state.
			const u32 who = m.Read<u8>(0x1413f4);
			if (who > 1 || m.Read(0x1413d4) == 0x32)
				return false;

			panel.health() = m.Read<s32>(HEALTH);
			panel.capacity() = m.Read<s32>(who ? HEALTH + 4 : 0x15eda0);
			panel.money() = m.Read<s32>(BOLTS);
			if (panel.health() <= 0 || panel.health() > panel.capacity() || panel.capacity() > 8 || panel.money() < 0 || panel.money() > 9999999)
				return false;
			panel.selected() = -1;
			if (!who)
			{
				// It stays the same while he swings the wrench.
				const u32 held = m.Read(0x141660);
				panel.held() = held < 40 ? held : 0;
				ReadWeapons(m, level, f);
			}
			panel.scene() = level.number;
			return ReadMap(m, level, f);
		}

		/// The game's display has slots for its gauges, which nothing but their numbers moves: one that is this far to the right is
		/// not on the screen. The first slot is for the rounds, but only while its gauge is a weapon's. With another gauge in it a
		/// slot has one that no page draws.
		std::vector<Switch> RatchetClankSwitches(const Memory& m)
		{
			constexpr struct
			{
				Item item;
				u32 value, x, y;
			} slots[] = {{Item::Weapon, 0, 20, 15}, {Item::Health, HEALTH, 256, 32}, {Item::Money, BOLTS, 492, 15}};
			constexpr u32 AWAY = 1024, NONE = 0xffff;

			Level level;
			if (!FindLevel(m, level))
				return {};
			std::vector<Switch> switches;
			for (u32 i = 0; i < std::size(slots); i++)
			{
				const u32 slot = DISPLAY + level.shift + i * 0x90, x = m.Read(slot + 0x50);
				if ((x != slots[i].x && x != AWAY) || m.Read(slot + 0x54) != slots[i].y)
					return {};
				const u32 gauge = m.Read(slot + 0x20), value = m.Read(slot + 0x2c);
				const bool rounds = value > ROUNDS && value < OWNED && gauge == 0xea60 + (value - ROUNDS) / 4;
				const bool other = gauge != NONE && (slots[i].value ? value != slots[i].value : !rounds);
				switches.push_back({Bit(slots[i].item) | (other ? Bit(Item::Other) : 0), slot + 0x50, ~0u, AWAY, slots[i].x, true, slot + 0x54});
			}
			return switches;
		}

		bool GatherMap(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			Level level;
			if (!FindLevel(m, level) || level.map + MOST_MAP_BYTES > memory.size())
				return false;
			data.assign(memory.begin() + level.map, memory.begin() + level.map + MOST_MAP_BYTES);
			data.insert(data.end(), memory.begin() + level.unexplored, memory.begin() + level.unexplored + UNEXPLORED_BYTES);
			return true;
		}

		/// Makes a picture of what GatherMap has copied. False when it does not hold together.
		bool UnpackMap(Bytes bytes, std::vector<u32>& image)
		{
			constexpr u32 ends = 8, runs = ends + SQUARES * 2;
			const Bytes packed = bytes.first(MOST_MAP_BYTES), unexplored = bytes.last(UNEXPLORED_BYTES);
			u32 from = runs;
			for (u32 square = 0; square < SQUARES; square++)
			{
				const u32 until = ends + (packed[ends + square * 2] | packed[ends + square * 2 + 1] << 8);
				if (until < from || until >= packed.size())
					return false;
				// A run has 12 bits: which piece of the ground it is, 0 for none, and its length, 0 for 256. The number of
				// the piece is of no use here.
				u32 filled = 0;
				for (u32 run = 0; run < (until - from) * 2 / 3; run++)
				{
					const u32 at = from + run * 3 / 2;
					const u32 bits = (packed[at] | packed[at + 1] << 8) >> (run & 1 ? 4 : 0);
					const u32 length = (bits >> 4 & 255) ? (bits >> 4 & 255) : 256;
					if (filled + length > SQUARE_SIZE * SQUARE_SIZE)
						return false;
					for (const u32 end = filled + length; filled < end; filled++)
					{
						const u32 pixel = (square / 16 * SQUARE_SIZE + filled / SQUARE_SIZE) * MAP_SIZE + square % 16 * SQUARE_SIZE +
										  filled % SQUARE_SIZE;
						const bool seen = !(unexplored[pixel / 8] >> pixel % 8 & 1);
						image[pixel] = !(bits & 15) ? 0 : seen ? 0xffffffff : 0xff808080;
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

		constexpr u32 PICTURE_BYTES = 32 * 32, PALETTE_BYTES = 256 * 4;

		/// Fills in where one of the interface's pictures is, by the game's catalogue: which group of pictures it is in, and its
		/// number there. The game keeps some of them in main memory. The others it sends to the GS, where a level or a menu can
		/// have them somewhere else, and has something else where they were.
		bool FindPicture(Bytes memory, Texture& t, u32 group, u32 number)
		{
			const Memory m{memory};
			Level level;
			if (!FindLevel(m, level))
				return false;
			const u32 catalogue = CATALOGUE + level.shift;
			const u32 groups = m.Object(catalogue + 0x1c), pictures = m.Object(catalogue + 0x20);
			const u32 images = m.Object(catalogue + 0x24), palettes = m.Object(catalogue + 0x28);
			if (!groups || !pictures || !images || !palettes)
				return false;
			for (u32 i = 0; i < 100 && m.Read<u16>(groups + i * 8) != 0xffff; i++)
			{
				if (m.Read<u16>(groups + i * 8) != group)
					continue;
				if (number >= m.Read<u16>(groups + i * 8 + 2))
					return false;
				const u32 picture = pictures + (m.Read<u16>(groups + i * 8 + 4) + number) * 4;
				const u32 image = images + m.Read<u16>(picture + 2) * 8, palette = palettes + m.Read<u16>(picture) * 8;
				if (m.Read<u16>(image + 6) != 0x0505) // both sides as powers of 2
					return false;
				const u32 block = m.Read<u16>(image + 4);
				t.layout = block ? Layout::High : Layout::Linear;
				t.pixels = block ? block * 256 : m.Read(image) & 0x7fffffff;
				t.palette = m.Read(palette) & 0x7fffffff;
				return true;
			}
			return false;
		}

		template <u32 GROUP, u32 NUMBER>
		bool Find(Bytes memory, Texture& texture)
		{
			return FindPicture(memory, texture, GROUP, NUMBER);
		}

		template <u32 GROUP, u32 NUMBER>
		constexpr Texture Picture(const char* name, u32 pixel_crc, u32 palette_crc)
		{
			return {name, 32, 32, 8, Layout::Linear, 0, 0, pixel_crc, palette_crc, 0, Find<GROUP, NUMBER>};
		}

		/// The canister that the game shows beside a weapon's rounds.
		template <u32 WEAPON>
		constexpr Texture Rounds(const char* name, u32 pixel_crc)
		{
			return Picture<0xea60 + WEAPON, 3>(name, pixel_crc, 0xa7c4cd9d);
		}

		/// The icons of what he can hold, by their numbers, lit as in the quick select. These never leave main memory.
		constexpr struct
		{
			const char* name;
			u32 item, crc;
		} ICONS[] = {
			{"9", 9, 0x06e8cdf4}, {"10", 10, 0xecb3f7ec}, {"11", 11, 0x164bdaa7}, {"12", 12, 0x2eefd01b}, {"13", 13, 0xf93b0a17},
			{"14", 14, 0xa33950e3}, {"15", 15, 0xec9be72e}, {"16", 16, 0x3fb8b80d}, {"17", 17, 0x074cfac4}, {"18", 18, 0x3cff7750},
			{"19", 19, 0x0d5bb36d}, {"20", 20, 0x9a1ca94a}, {"21", 21, 0x3749937c}, {"22", 22, 0x5d9d3495}, {"23", 23, 0x04d3eb10},
			{"24", 24, 0x5933383b}, {"25", 25, 0x8f463e61}, {"26", 26, 0xcf533997}, {"27", 27, 0xe44782a2}, {"31", 31, 0x42974304},
			{"32", 32, 0x3b631e4a},
		};
		constexpr u32 ICON_PALETTE = 0x1857c86b;

		bool GatherIcons(Bytes memory, Buffer& data)
		{
			data.clear();
			for (const auto& icon : ICONS)
			{
				Texture t{icon.name, 32, 32, 8, Layout::Linear, 0, 0};
				if (!FindPicture(memory, t, 0xea60 + icon.item, 1) || t.layout != Layout::Linear || t.pixels.address + PICTURE_BYTES > memory.size() ||
					t.palette.address + PALETTE_BYTES > memory.size())
					return false;
				const Bytes pixels = memory.subspan(t.pixels.address, PICTURE_BYTES), palette = memory.subspan(t.palette.address, PALETTE_BYTES);
				data.insert(data.end(), pixels.begin(), pixels.end());
				data.insert(data.end(), palette.begin(), palette.end());
			}
			return true;
		}

		bool DrawIcons(Bytes data, const Publish& publish)
		{
			for (const auto& icon : ICONS)
			{
				const Bytes pixels = data.first(PICTURE_BYTES), palette = data.subspan(PICTURE_BYTES, PALETTE_BYTES);
				data = data.subspan(PICTURE_BYTES + PALETTE_BYTES);
				const Texture t{icon.name, 32, 32, 8, Layout::Linear, 0, 0};
				if (Checksum(pixels) != icon.crc || Checksum(palette) != ICON_PALETTE || !Decode(t, pixels, palette, publish, -1))
					return false;
			}
			return true;
		}

		constexpr Drawing ITEM_ICONS = {GatherIcons, DrawIcons};

		// The map comes first: the page asks for that part again.
		constexpr Texture RATCHET_CLANK_TEXTURES[] = {
			{"area", 0, 0, 4, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &AREA},
			{"icons", 0, 0, 4, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &ITEM_ICONS},
			Picture<0x7536, 0>("full", 0x92326d4f, 0xd65c2e3f),
			Picture<0x7536, 30>("empty", 0xa002e77b, 0xd65c2e3f),
			Picture<0x754f, 9>("bolt", 0x70fe7673, 0x3e34f8ec),
			Rounds<10>("rounds10", 0xaec442f1),
			Rounds<11>("rounds11", 0x76053b3e),
			Rounds<13>("rounds13", 0xb95cf6df),
			Rounds<15>("rounds15", 0xdbd55784),
			Rounds<16>("rounds16", 0xc55ff33b),
			Rounds<17>("rounds17", 0x6b0b820e),
			Rounds<19>("rounds19", 0x921069fa),
			Rounds<20>("rounds20", 0xbe90480a),
			Rounds<23>("rounds23", 0x72078d7f),
			Rounds<24>("rounds24", 0x1bbdba14),
			Rounds<25>("rounds25", 0x091921da),
		};
	} // namespace

	constexpr Panel RatchetClankPanel = {
		.read = ReadRatchetClank,
		.memory = RATCHET_CLANK_TEXTURES,
		.switches = RatchetClankSwitches,
	};
} // namespace GamePanels
