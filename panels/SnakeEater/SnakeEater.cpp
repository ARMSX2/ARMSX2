// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Metal Gear Solid 3: Snake Eater and Subsistence.

#include "GamePanels/SnakeEaterFrame.h"
#include "GamePanels/Panel.h"

namespace GamePanels
{
	namespace
	{
		// The original US program runs the camouflage gauge in the next ring after the life gauge.
		struct Program
		{
			u32 player, gauges, active, status, ring, camouflage_ring;
			u32 clothes, life, stamina; // offsets in the player
		};
		constexpr Program SUBSISTENCE = {0x1d5b38, 0x1d74a0, 0x1d7444, 0x24ec90, 0x213810, 0x213810, 0x67e, 0x684, 0xa4a};
		constexpr Program US = {0x1d30a8, 0x1d4a20, 0x1d49c4, 0x23cc10, 0x210bf0, 0x210c80, 0x646, 0x64c, 0xa12};
		constexpr Program EUROPE = {0x1d4c08, 0x1d6560, 0x1d6504, 0x2407d0, 0x214770, 0x214770, 0x67e, 0x684, 0xa4a};

		constexpr std::string_view LIFE_GAUGE = "NewPlayerGauges", CAMOUFLAGE_GAUGE = "NewCamoufGauge";

		/// The object that draws a gauge, or 0 where the game has none. The game keeps its running objects in a ring, each with
		/// a pointer to the next at 0x10 and one to its name at 0x38. The ring starts and ends at a node in the part of the
		/// program that never leaves memory. The code of the gauges themselves is loaded with each area, at a different address.
		u32 FindGauge(const Memory& m, u32 ring, std::string_view name)
		{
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

		template <const Program& P>
		bool ReadSnakeEater(const Memory& m, Frame& f)
		{
			SnakeEaterFrame panel{f};
			const u32 player = m.Object(P.player);
			if (!player || !m.Object(P.gauges) || !m.Read(P.active))
				return false;
			panel.health() = m.Read<s16>(player + P.life);
			panel.capacity() = m.Read<s16>(player + P.life + 2);
			panel.stamina() = m.Read<s16>(player + P.stamina);
			panel.staminaCap() = m.Read<s16>(player + P.stamina + 2);
			if (panel.health() < 0 || panel.capacity() <= 0 || panel.health() > panel.capacity() || panel.stamina() < 0 ||
				panel.staminaCap() <= 0 || panel.stamina() > panel.staminaCap())
				return false;
			panel.uniform() = m.Read<s8>(player + P.clothes);
			panel.face() = m.Read<s8>(player + P.clothes + 1);
			// -101 when the game shows no index: an area without the gauge, the gauge switched off (0x44), a radio call or
			// the survival viewer (the status bit the gauge tests before it draws).
			const u32 gauge = FindGauge(m, P.camouflage_ring, CAMOUFLAGE_GAUGE);
			const bool covered = (m.Read(P.status) | m.Read(P.status + 4)) & 8;
			const bool shown = gauge && !m.Read(gauge + 0x44) && !covered;
			const s32 tenths = m.Read<s32>(P.active + 4);
			panel.camo() = shown && tenths >= -1000 && tenths <= 1000 ? tenths / 10 : -101;
			return true;
		}

		/// Each gauge has a layout with a list of elements. One of them holds all the others that the gauge shows.
		template <const Program& P>
		std::vector<Switch> SnakeEaterSwitches(const Memory& m)
		{
			struct Gauge
			{
				std::string_view name;
				u32 ring, element, items;
			};
			constexpr Gauge gauges[] = {{LIFE_GAUGE, P.ring, 0x07c79c, Bit(Item::Health) | Bit(Item::Stamina)},
				{CAMOUFLAGE_GAUGE, P.camouflage_ring, 0x1b3a31, Bit(Item::Camouflage)}};
			// An element that is to be seen again has to be laid out anew as well. The game has this bit for all elements but never
			// changes it on these two: it moves them away, or leaves out the whole gauge, as in films and radio calls. So it can
			// always be put back.
			constexpr u32 visible = 0x400000, changed = 0x800000;

			std::vector<Switch> switches;
			for (const Gauge& gauge : gauges)
			{
				const u32 object = FindGauge(m, gauge.ring, gauge.name);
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
		constexpr Texture SUBSISTENCE_TEXTURES[] = {
			{"type", 512, 128, 4, Layout::Pages, 0x7e8480, 0x7fc480, 0xf3db8eb2, 0xb1c836d2},
		};
		constexpr Texture US_TEXTURES[] = {
			{"type", 512, 128, 4, Layout::Pages, 0x7cca80, 0x7dea80, 0xd0f57fd0, 0x6f003f96},
		};
		constexpr Texture EUROPE_TEXTURES[] = {
			{"type", 512, 128, 4, Layout::Pages, 0x7caa00, 0x7dca00, 0x8c7b7f8a, 0x57bc0d2c},
		};

		template <const Program& P>
		constexpr Panel ForProgram(std::span<const Texture> textures)
		{
			return {.read = ReadSnakeEater<P>, .memory = textures, .switches = SnakeEaterSwitches<P>};
		}
	} // namespace

	constexpr Panel SnakeEaterPanel = ForProgram<SUBSISTENCE>(SUBSISTENCE_TEXTURES);
	constexpr Panel SnakeEaterOriginalPanel = ForProgram<US>(US_TEXTURES);
	constexpr Panel SnakeEaterEuropePanel = ForProgram<EUROPE>(EUROPE_TEXTURES);
} // namespace GamePanels
