// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Dark Cloud 2, US disc. Underground Channel, equipped items and the shared bag.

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

		// The HUD rounds up after ignoring floating point residue near whole numbers.
		s32 DisplayValue(float value)
		{
			const s32 whole = static_cast<s32>(value);
			return whole + (value - whole >= 0.00005f);
		}

		void Equipment(const Memory& m, DarkCloud2Frame data, u32 character)
		{
			data.setDefense(m.Read<u16>(character + 0xa));
			const u32 active = m.Read(0x1e9f6ec);
			data.setActive(active < 3 ? static_cast<s32>(active) : -1);
			for (u32 i = 0; i < 5; i++)
			{
				const u32 slot = character + 0x2c + i * 0x6c;
				const u32 kind = m.Read<u16>(slot);
				const u32 number = m.Read<u16>(slot + 2);
				const u8 category = m.Read<u8>(slot + 4);
				if (!kind || !number)
					continue;
				const u32 row = ItemRow(m, number, category);
				if (!row)
					continue;
				const u32 tile = m.Read<u16>(row + 6);
				const u32 sheet = m.Read<u8>(row + 0x20);
				if (tile >= 192 || sheet > 1)
					continue;
				if (i < 3)
				{
					const u32 count = Quantity(m, slot, kind, number, category);
					if (!count || count > m.Read<u16>(row + 30))
						continue;
					data.setQuantity(i, count);
				}
				else
				{
					if (kind != 3)
						continue;
					const u32 weapon = i - 3;
					const float maximum = m.Read<float>(slot + 0x10);
					const float health = m.Read<float>(slot + 0x14);
					if (!(maximum >= 1 && maximum <= 65535 && health >= 0 && health <= maximum))
						continue;
					data.setWhpMax(weapon, static_cast<s32>(maximum));
					data.setWhp(weapon, DisplayValue(health));
					const float level = m.Read<float>(slot + 0x18);
					const float earned = m.Read<float>(slot + 0x1c);
					if (level >= 1 && level <= 65535 && earned >= 0 && earned <= level)
					{
						const float ratio = static_cast<float>(DisplayValue(earned)) / static_cast<s32>(level);
						data.setAbs(weapon, std::lround(1000.f * std::min(1.f, ratio)));
					}
				}
				data.setIcon(i, 1 + tile + 192 * sheet);
			}
		}

		bool CopyLabel(const Memory& m, u32 address, s32* dest, size_t size)
		{
			if (!address || address + size > m.bytes.size())
				return false;
			const auto* start = m.bytes.data() + address;
			const auto* end = std::find(start, start + size, 0);
			if (end == start || end == start + size ||
				!std::all_of(start, end, [](u8 c) { return c >= 32 && c < 127; }))
				return false;
			std::memcpy(dest, start, end - start);
			return true;
		}

		void Goals(const Memory& m, DarkCloud2Frame data, u32 node, u32 floor)
		{
			if (floor > 8 || m.Read(0x1e1ddc4) != 0 || !m.Text(DUNGEON + 0x24, "d01f01"))
				return;
			// The area string is byte-aligned.
			const u32 area = m.Read(0x1f0de48);
			if (area == 0x1f0f179)
				CopyLabel(m, area, data.area(), 24);
			if (m.Read(node + 0x2c) != 1)
				return;
			data.setTimeLimit(m.Read(node + 0x30) / 60);
			const u8 type = m.Read<u8>(node + 0x3a);
			const u32 rule = m.Read(node + 0x3c);
			if (type >= 1 && type <= 4 && rule <= 6)
				data.setChallenge(rule + 1);
			else if (type == 5)
				data.setChallenge(8);
			data.setSpheda(m.Read<u8>(node + 0x35) == 1 && (m.Read(0x1e01834) & (1u << 29)));
			data.setMedals(m.Read<u16>(0x1e1de00 + 0x14 * floor + 0xe));
		}

		void ReadFloor(const Memory& m, DarkCloud2Frame data)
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
				if (CopyLabel(m, m.Object(node + 0x24), data.title(), 40))
				{
					data.setFloorNumber(floor);
					Goals(m, data, node, floor);
				}
				return;
			}
		}

		bool OnFloor(const Memory& m)
		{
			// Map records survive the return to town.
			const u32 player = m.Object(0x3772c8);
			return m.Object(0x3772a0) == DUNGEON && !m.Read<u16>(DUNGEON + 0x46) && !m.Read(DUNGEON + 0x58) &&
				!(m.Read(DUNGEON + 8) & 0x100) && player && m.Read(player) == 0x3756f0 &&
				m.Object(MAP) && m.Read(MAP + 0x134) == 0x33aa80;
		}

		void ReadMap(const Memory& m, DarkCloud2Frame data)
		{
			if (!OnFloor(m))
				return;

			const u32 player = m.Object(0x3772c8);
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
			ReadFloor(m, data);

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

		bool FindLeather(Bytes bytes, Texture& t)
		{
			// The workshop and dungeon keep the menu in different texture packs.
			const Memory m{bytes};
			const u32 base = m.Read(0x1b74910) == 0x324d4954 ? 0x1b74910 : 0x5a91e0;
			if (m.Read(base) != 0x324d4954)
				return false;
			t.pixels = base + 0x40;
			t.palette = base + 0x30040;
			return true;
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

			DarkCloud2Frame data{f};
			ReadMap(m, data);
			const u32 fighter = data.across() ? m.Read<u16>(0x1e9b130) : 0;
			if (fighter < 2)
			{
				const u32 character = 0x1e229f8 + fighter * 0x38c;
				const float maximum = m.Read<float>(character);
				const float health = m.Read<float>(character + 4);
				if (!(maximum >= 1 && maximum <= 999 && health >= 0 && health <= maximum))
					return false;
				data.setHealth(DisplayValue(health));
				data.setMaximum(static_cast<s32>(maximum));
				if (data.across())
				{
					data.setFighter(fighter);
					Equipment(m, data, character);
				}
			}
			else
				data.setFighter(-1);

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

		std::vector<Switch> DungeonDisplay(const Memory& m)
		{
			if (m.Read(0x1d02dc) != 0x8c420014 || m.Read(0x1bc61c) != 0x0c04d104)
				return {};
			const u32 keep = OnFloor(m) && !m.Read(0x1ece624) && !m.Read(0x1ece62c) ? 0 : Bit(Item::Other);
			const u16 fighter = m.Read<u16>(0x1e9b130);
			const bool human = fighter < 2 && m.Object(0x377290) == BAG && m.Read<u16>(BAG + 0x44d96) == fighter;
			const u32 gear = Bit(Item::Health) | Bit(Item::Weapon) | keep | (human ? 0 : Bit(Item::Other));
			const Switch draws[] = {
				// Take the normal map-off path. Leave Select and the separate map menu alone.
				{Bit(Item::Map) | keep, 0x1d02e0, ~0u, 0x10000059, 0x10400059},
				// The sprites, icons, selection ring and count. Keep the ring animation,
				// status effects and low-health warnings that the same routine updates.
				{gear, 0x1bc680, ~0u, 0, 0x0c079f7c},
				{gear, 0x1bc6a0, ~0u, 0, 0x0c079f7c},
				{gear, 0x1bc6c0, ~0u, 0, 0x0c079f7c},
				{gear, 0x1bc714, ~0u, 0, 0x0c079fa8},
				{gear, 0x1bc750, ~0u, 0, 0x0c079fa8},
				{gear, 0x1bc78c, ~0u, 0, 0x0c079fa8},
				{gear, 0x1bc84c, ~0u, 0, 0x0c06efe0},
				{gear, 0x1bc8b0, ~0u, 0, 0x0c06eeb8},
				// Skip the complete drawing packets for HP and both weapons.
				{gear, 0x1bcb90, ~0u, 0x10000278, 0x0c04d104},
			};
			return FixedSwitches(m, draws);
		}

		constexpr Texture MENU[] = {
			{"leather", 768, 512, 4, Layout::Linear, 0, 0, 0x82ec51d9, 0x12e0e1a2, 0, FindLeather},
			{"floor", 256, 192, 8, Layout::Upload, 0, 0, 0xe0d09af2, 0, 0, FindSheet},
			{"frame", 384, 256, 8, Layout::Upload, 0, 0, 0xd371fd29, 0, 0, FindSheet},
			// The first three rows hold the English menu alphabet. The other font pages share its palette.
			{"type", 512, 96, 4, Layout::HighTop, 0x1a0000, 0x1f40180, 0xfcb388d7, 0x3e7fb1a9},
			{"items", 256, 768, 8, Layout::Linear, 0x1afccc0, 0x1b2ccc0, 0x1c74124c, 0x5c0ca0de},
			{"weapons", 256, 768, 8, Layout::Linear, 0x1b2d100, 0x1b5d100, 0x1d4cbc4a, 0xfa0678d8},
			{"menu", 256, 256, 8, Layout::Upload, 0x1ba49d0, 0x1bb49d0, 0x7eca2231},
			{"medals", 256, 256, 8, Layout::Upload, 0x1cdbd20, 0x1cebd20, 0xca639c11},
		};
	} // namespace

	constexpr Panel DarkCloud2Panel = {.read = ReadDarkCloud2, .memory = MENU, .switches = DungeonDisplay};
} // namespace GamePanels
