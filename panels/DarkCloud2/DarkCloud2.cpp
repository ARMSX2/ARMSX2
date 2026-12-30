// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Dark Cloud 2, US disc. Underground Channel map, Max's health and the shared item bag.

#include "GamePanels/DarkCloud2Frame.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <cstring>

namespace GamePanels
{
	namespace
	{
		constexpr u32 BAG = 0x1e1eab0;
		constexpr u32 ITEMS = 0x1e695a0;
		constexpr u32 MEDAL_HOLDER = 311;

		// The game's item numbers have gaps. The index gives the catalogue row.
		u32 ItemRow(const Memory& m, u32 number, u8 category)
		{
			if (number > 428)
				return 0;
			const u32 index = m.Read<u16>(0x1e71b70 + 2 * number);
			if (index >= 423)
				return 0;
			const u32 row = ITEMS + 44 * index;
			return m.Read<u16>(row + 2) == number && m.Read<u8>(row) == category ? row : 0;
		}

		std::string_view ItemName(const Memory& m, u32 row)
		{
			const u32 p = m.Object(row + 40);
			if (p >= 0x1e71f70 && p <= 0x1e73d50 && p + 22 <= m.bytes.size())
			{
				for (u32 i = 0; i <= 21; i++)
				{
					const u8 c = m.bytes[p + i];
					if (!c && i)
						return {reinterpret_cast<const char*>(m.bytes.data() + p), i};
					if (c < 32 || c > 126)
						break;
				}
			}
			return "?";
		}

		// The item menu substitutes the number of medals for the number of holders.
		u32 Quantity(const Memory& m, u32 slot, u32 kind, u32 number, u8 category)
		{
			if (number == MEDAL_HOLDER)
				return m.Read<u16>(BAG + 0x44da0);
			if (kind == 1 || kind == 4)
				return m.Read<u16>(slot + 0x10);
			if (kind == 2 && category != 0x11 && category != 0x22)
				return m.Read<u16>(slot + 0x4a);
			return 1;
		}

		constexpr u32 MAP = 0x1ea04c0;
		constexpr u32 DUNGEON = 0x1ddb1f0;

		void FloorName(const Memory& m, DarkCloud2Frame data)
		{
			const u32 floor = m.Read(0x1e1ddc8);
			const u32 rows = m.Object(DUNGEON + 0x18);
			const u32 count = m.Read(DUNGEON + 0x1c);
			if (!rows || count > 256 || !floor || floor > 99)
				return;
			for (u32 i = 0; i < count; i++)
			{
				const u32 node = rows + i * 0x70;
				if (m.Read<u16>(node) != 1 || m.Read<u8>(node + 0x28) != floor)
					continue;
				const u32 name = m.Object(node + 0x24);
				if (!name || name + 40 > m.bytes.size())
					return;
				const auto* start = m.bytes.data() + name;
				const auto* end = std::find(start, start + 40, 0);
				if (end != start && end < start + 40 &&
					std::all_of(start, end, [](u8 c) { return c >= 32 && c < 127; }))
				{
					std::memcpy(data.title(), start, end - start);
					data.setFloorNumber(floor);
				}
				return;
			}
		}

		void ReadMap(const Memory& m, DarkCloud2Frame data)
		{
			// Map records survive the return to town. Check the controller, player and
			// tile set before using them. The upper screen's Select setting is independent.
			const u32 player = m.Object(0x3772c8);
			if (m.Object(0x3772a0) != DUNGEON || m.Read<u16>(DUNGEON + 0x46) || m.Read(DUNGEON + 0x58) ||
				(m.Read(DUNGEON + 8) & 0x100) || !player || m.Read(player) != 0x3756f0 ||
				!m.Object(MAP) || m.Read(MAP + 0x134) != 0x33aa80)
				return;

			const u32 pieces = m.Object(MAP + 4);
			const u32 count = m.Read(MAP + 8);
			const u32 grid = m.Object(MAP + 0x130);
			const u32 width = m.Read<u16>(MAP + 0x138);
			const u32 height = m.Read<u16>(MAP + 0x13a);
			const float dx = m.Read<float>(MAP + 0x13c);
			const float dz = m.Read<float>(MAP + 0x140);
			if (!grid || !pieces || !count || count > 400 || !width || !height || width > 20 || height > 20 ||
				!(dx >= 1 && dx <= 4096 && dz >= 1 && dz <= 4096))
				return;
			const auto within = [=](float x, float z) {
				return x >= 0 && x < width - 0.5f && z >= 0 && z < height - 0.5f;
			};
			const float x = m.Read<float>(player + 0x10) / dx;
			const float z = m.Read<float>(player + 0x18) / dz;
			const float yaw = m.Read<float>(player + 0x24);
			if (!within(x, z) || !(std::abs(yaw) <= 6.29f))
				return;

			// The floor map reveals the layout. The detector reveals markers separately.
			const u32 flags = m.Read(DUNGEON + 0x64);
			bool any = false;
			for (u32 i = 0; i < width * height; i++)
			{
				const u32 cell = grid + 28 * i;
				const bool seen = m.Read<u16>(cell + 12) != 0;
				if ((!seen && !(flags & 1)) || (m.Read<u16>(cell + 6) & 1))
					continue;
				const u32 piece = m.Object(cell + 16);
				if (piece < pieces || piece >= pieces + count * 0x310 || (piece - pieces) % 0x310 ||
					m.Read(piece) != 0x3754d0 || !m.Read<u8>(piece + 0x70))
					continue;
				const u32 tile = m.Read(piece + 0x1dc);
				if (tile >= 192)
					continue;
				data.setTile(i, tile + 1);
				data.setRevealed(i, seen);
				any = true;
			}
			if (!any)
				return;
			data.setScene(1);
			data.setAcross(width);
			data.setDown(height);
			data.setPlayerX(std::lround(x * 128));
			data.setPlayerZ(std::lround(z * 128));
			data.setHeading(std::lround(yaw * 180 / std::numbers::pi_v<float>));
			FloorName(m, data);

			const auto mark = [&](u32 pos, int kind) {
				const float mx = m.Read<float>(pos) / dx;
				const float mz = m.Read<float>(pos + 8) / dz;
				if (!within(mx, mz))
					return;
				const u32 index = static_cast<u32>(mx + 0.5f) + width * static_cast<u32>(mz + 0.5f);
				if (!(flags & 2) && !m.Read<u16>(grid + 28 * index + 12))
					return;
				const u32 n = data.marks();
				data.setKind(n, kind);
				data.setMarkX(n, std::lround(mx * 128));
				data.setMarkZ(n, std::lround(mz * 128));
				data.setMarks(n + 1);
			};
			const u32 enemies = m.Object(0x3772a8);
			const u32 boxes = m.Object(0x3772c4);
			for (u32 i = 0; i < 24; i++)
			{
				const u32 enemy = enemies ? m.Object(enemies + 0x484 + 4 * i) : 0;
				if (enemy && m.Read<u16>(enemy + 0x68a) == 2 && m.Read<u16>(enemy + 0x730) != 1 &&
					((flags & 2) || m.Read<float>(enemy + 0x12f4) <= m.Read<float>(enemy + 0x12fc)))
					mark(enemy + 0x10, 0);
				if (boxes && m.Read<u8>(boxes + i * 0x70 + 0x64) == 1)
					mark(boxes + i * 0x70 + 0x20, 1);
			}
			for (u32 i = 0; i < 3; i++)
				if (m.Read(0x1ea4b50 + 4 * i))
					mark(0x1ea4b20 + 16 * i, 2);
			if (m.Read(0x1ea5820))
				mark(0x1ea51d0, 3);
		}

		bool FindSheet(Bytes bytes, Texture& t)
		{
			const Memory m{bytes};
			const bool map = t.width == 256;
			const u32 sheet = m.Object(map ? MAP + 12 : 0x37736c);
			if (!sheet || !m.Text(sheet + 8, map ? "minimap1" : "frame") ||
				m.Read<u16>(sheet + 2) != t.width || m.Read<u16>(sheet + 4) != t.height || m.Read<u16>(sheet + 6) != 8)
				return false;
			const u32 pixels = m.Object(sheet + 0x50);
			const u32 palette = m.Object(sheet + 0x60);
			if (!pixels || !palette)
				return false;
			t.pixels = pixels;
			t.palette = palette;
			return true;
		}

		bool ReadDarkCloud2(const Memory& m, Frame& f)
		{
			// A running event can leave a complete bag and menu cursor in memory.
			if (m.Read(0x1ece624) || m.Read(0x1ece62c) || m.Read(0x37799c) != BAG ||
				m.Read(0x1e69574) != ITEMS || m.Read(0x376fe4) != BAG - 0x1d2a0)
				return false;

			const float maximum = m.Read<float>(0x1e229f8);
			const float health = m.Read<float>(0x1e229fc);
			if (!(maximum >= 1 && maximum <= 999 && health >= 0 && health <= maximum))
				return false;

			DarkCloud2Frame data{f};
			data.setHealth(static_cast<s32>(health));
			data.setMaximum(static_cast<s32>(maximum));
			// Story flag 254 unlocks one more row. The storage after it is outside the item menu.
			const u32 rows = (m.Read(BAG - 0x1d2a0 + 0x1c) & (1u << 30)) ? 24 : 23;
			data.setRows(rows);
			const u32 menu = m.Object(0x3779e8);
			const u32 cursor = m.Read<u16>(0x377a7c);
			const u32 slots = rows * DarkCloud2Frame::COLUMNS;
			const bool in_bag = m.Read(0x3779bc) && menu && m.Read(menu + 0xa0) == BAG && m.Read(menu + 0x54) == 2;
			data.setCursor(in_bag && cursor < slots ? static_cast<s32>(cursor) : -1);

			std::array<std::string_view, DarkCloud2Frame::SLOTS> names;
			u32 used = 0;
			size_t bytes = 0;
			for (u32 i = 0; i < slots; i++)
			{
				const u32 slot = BAG + i * 0x6c;
				const u32 kind = m.Read<u16>(slot);
				const u32 number = m.Read<u16>(slot + 2);
				if (!kind || !number)
					continue;
				const u8 category = m.Read<u8>(slot + 4);
				const u32 row = ItemRow(m, number, category);
				if (!row)
					return false;
				const u32 count = Quantity(m, slot, kind, number, category);
				if ((!count && number != MEDAL_HOLDER) || count > 2000 || count > m.Read<u16>(row + 30))
					return false;
				if (number == MEDAL_HOLDER)
					data.setHolder(i + 1);
				data.setLow(i, (count + 1) & 255);
				data.setHigh(i, (count + 1) >> 8);
				names[used] = ItemName(m, row);
				bytes += names[used++].size() + 1;
			}
			if (!used)
				return false;

			// Shorten long names only if the full list would exceed the frame.
			ReadMap(m, data);
			const size_t room = (data.across() ? DarkCloud2Frame::NAME_WORDS : CROWD_COUNT) * sizeof(s32);
			const size_t limit = bytes > room ? room / used - 1 : 21;
			char* text = reinterpret_cast<char*>(f.data() + Crowd);
			size_t length = 0;
			for (u32 i = 0; i < used; i++)
			{
				if (i)
					text[length++] = '\n';
				const size_t n = std::min(limit, names[i].size());
				std::memcpy(text + length, names[i].data(), n);
				length += n;
				if (n < names[i].size())
					text[length - 1] = '.';
			}
			data.setNameWords(static_cast<s32>((length + 3) / 4));
			return true;
		}

		constexpr Texture MENU[] = {
			{"leather", 768, 512, 4, Layout::Linear, 0x5a9220, 0x5d9220, 0x82ec51d9, 0x12e0e1a2},
			{"floor", 256, 192, 8, Layout::Upload, 0, 0, 0xe0d09af2, 0, 0, FindSheet},
			{"frame", 384, 256, 8, Layout::Upload, 0, 0, 0xd371fd29, 0, 0, FindSheet},
		};
	} // namespace

	constexpr Panel DarkCloud2Panel = {.read = ReadDarkCloud2, .memory = MENU};
} // namespace GamePanels
