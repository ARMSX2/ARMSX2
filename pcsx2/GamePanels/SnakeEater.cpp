// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Metal Gear Solid 3: Snake Eater, the US disc.

#include "GamePanels/Panel.h"

namespace GamePanels
{
	namespace
	{
		constexpr std::string_view LIFE_GAUGE = "NewPlayerGauges", CAMOUFLAGE_GAUGE = "NewCamoufGauge";

		/// The object that draws a gauge, or 0 where the game has none. The game keeps its running objects in a ring, each with
		/// a pointer to the next at 0x10 and one to its name at 0x38. The ring starts and ends at a node in the part of the
		/// program that never leaves memory. The code of the gauges themselves is loaded with each area, at a different address.
		u32 FindGauge(const Memory& m, std::string_view name)
		{
			constexpr u32 ring = 0x213810;
			constexpr int longest = 256; // 17 objects is the most seen
			u32 object = m.Object(ring + 0x10);
			for (int i = 0; i < longest && object && object != ring; i++)
			{
				if (m.Text(m.Read(object + 0x38), name))
					return object;
				object = m.Object(object + 0x10);
			}
			return 0;
		}

		bool ReadSnakeEater(const Memory& m, Frame& f)
		{
			const u32 p = m.Object(0x1d5b38);
			if (!p || !m.Object(0x1d74a0) || !m.Read(0x1d7444))
				return false;
			f[Health] = m.Read<s16>(p + 0x684);
			f[Capacity] = m.Read<s16>(p + 0x686);
			f[Stamina] = m.Read<s16>(p + 0xa4a);
			f[StaminaCap] = m.Read<s16>(p + 0xa4c);
			if (f[Health] < 0 || f[Capacity] <= 0 || f[Health] > f[Capacity] || f[Stamina] < 0 ||
				f[StaminaCap] <= 0 || f[Stamina] > f[StaminaCap])
				return false;
			f[Uniform] = m.Read<s8>(p + 0x67e);
			f[Face] = m.Read<s8>(p + 0x67f);
			// -101 when the game shows no index: an area without the gauge, the gauge switched off (0x44), a radio call or
			// the survival viewer (the status bit the gauge tests before it draws).
			const u32 gauge = FindGauge(m, CAMOUFLAGE_GAUGE);
			const bool covered = (m.Read(0x24ec90) | m.Read(0x24ec94)) & 8;
			const bool shown = gauge && !m.Read(gauge + 0x44) && !covered;
			const s32 tenths = m.Read<s32>(0x1d7448);
			f[Camo] = shown && tenths >= -1000 && tenths <= 1000 ? tenths / 10 : -101;
			return true;
		}

		/// Each gauge has a layout with a list of elements. One of them holds all the others that the gauge shows.
		std::vector<Switch> SnakeEaterSwitches(const Memory& m)
		{
			struct Gauge
			{
				std::string_view name;
				u32 element, items;
			};
			constexpr Gauge gauges[] = {{LIFE_GAUGE, 0x07c79c, Bit(Item::Health) | Bit(Item::Stamina)},
				{CAMOUFLAGE_GAUGE, 0x1b3a31, Bit(Item::Camouflage)}};
			// An element that is to be seen again has to be laid out anew as well. The game has this bit for all elements but never
			// changes it on these two: it moves them away, or leaves out the whole gauge, as in films and radio calls. So it can
			// always be put back.
			constexpr u32 visible = 0x400000, changed = 0x800000;

			std::vector<Switch> switches;
			for (const Gauge& gauge : gauges)
			{
				const u32 object = FindGauge(m, gauge.name);
				const u32 layout = object ? m.Object(object + 0x40) : 0;
				const u32 list = layout ? m.Object(layout + 0x48) : 0;
				const u32 count = list ? m.Read(layout + 0x3c) : 0;
				for (u32 i = 0; i < count && count <= 256; i++)
				{
					const u32 element = m.Object(list + i * 8);
					if (!element || (m.Read(element + 0xc) & 0xffffff) != gauge.element)
						continue;
					switches.push_back({
						.items = gauge.items,
						.address = element + 0x10,
						.bits = visible,
						.hidden = 0,
						.shown = visible | changed,
						.proof = element + 0xc,
					});
					break;
				}
			}
			return switches;
		}

		// The sheet of the game's gauges is always in main memory. Its copy in GS memory loses parts to other pictures.
		constexpr Texture SNAKE_EATER_TEXTURES[] = {
			{"type", 512, 128, 4, Layout::Pages, 0x7e8480, 0x7fc480, 0xf3db8eb2, 0xb1c836d2},
		};
	} // namespace

	constexpr Panel SNAKE_EATER_PANEL = {.read = ReadSnakeEater, .memory = SNAKE_EATER_TEXTURES, .switches = SnakeEaterSwitches};
} // namespace GamePanels
