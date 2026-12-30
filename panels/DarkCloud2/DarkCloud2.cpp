// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Dark Cloud 2, US disc. Max's health and the shared item bag.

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
			constexpr size_t room = CROWD_COUNT * sizeof(s32);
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
		};
	} // namespace

	constexpr Panel DarkCloud2Panel = {.read = ReadDarkCloud2, .memory = MENU};
} // namespace GamePanels
