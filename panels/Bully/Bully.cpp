// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Bully, US disc.

#include "GamePanels/BullyFrame.h"
#include "GamePanels/Panel.h"

namespace GamePanels
{
	namespace
	{
		constexpr u32 HUD = 0x622940;
		constexpr u32 EVENTS = 0x729fb0;

		// The clock gives priority to the second event if both are running.
		bool EventAllowsClock(const Memory& m)
		{
			for (u32 event : {EVENTS + 0x598, EVENTS + 0x4bc})
			{
				const u32 index = m.Read(event), state = m.Read(event + 8);
				if (index == ~0u || state == 0 || state == 1 || state == 11)
					continue;
				const u32 table = m.Object(EVENTS + 0x4b8);
				return table && index < m.Read(EVENTS + 0x734) && index < 4096 && m.Read(table + 76 * index + 0x28) != 5;
			}
			return true;
		}

		u32 ClockOf(const Memory& m)
		{
			const u32 clock = m.Object(HUD + 6 * 4);
			return clock && m.Read(clock) == 0x5d9690 ? clock : 0;
		}

		bool ReadBully(const Memory& m, Frame& f)
		{
			BullyFrame panel{f};
			const u32 player = m.Object(0x6c8520), clock = ClockOf(m);
			if (!player || m.Read(player) != 0x5d35f0 || !clock || m.Read<u8>(0x5e4c4c) || m.Read<u8>(0x5e6fd4) ||
				m.Read<u8>(0x5e4eb0) || m.Read<u8>(clock + 0x15) || !EventAllowsClock(m))
				return false;
			for (u32 i : {10, 41})
			{
				const u32 display = m.Object(HUD + i * 4);
				if (!display || m.Read<u8>(display + 8))
					return false;
			}

			const float health = m.Read<float>(player + 0x1a08), capacity = m.Read<float>(player + 0x19f4);
			if (!(health > 0 && capacity >= 1 && capacity <= 1000 && health <= 2 * capacity))
				return false;
			panel.health() = static_cast<s32>(std::ceil(health));
			panel.capacity() = static_cast<s32>(std::ceil(capacity));
			panel.money() = m.Read<s32>(player + 0x19f0); // cents
			panel.hour() = m.Read<u8>(0x5e4eb8);
			panel.minute() = m.Read<u8>(0x5e4ebc);
			const u32 rules = m.Object(0x5e63b0);
			const u32 trouble = m.Read(player + 0x1a90), limit = m.Read(rules + 0x38);
			if (!rules || !limit || limit > 10000 || trouble > limit)
				return false;
			panel.heat() = 1000 * trouble / limit;
			return panel.money() >= 0 && panel.hour() < 24 && panel.minute() < 60;
		}

		std::vector<Switch> BullySwitches(const Memory& m)
		{
			const u32 clock = ClockOf(m);
			if (!clock)
				return {};
			// Keep the width. The clock still updates and the radar keeps its own health and trouble arcs.
			const Switch words[] = {
				{Bit(Item::Clock), clock + 0x20, ~0u, 0x44800000, 0x41b00000, true, clock},
				{Bit(Item::Clock), clock + 0x28, ~0u, 0x44900000, 0x43160000, true, clock},
			};
			return FixedSwitches(m, words);
		}

		template <u32 address>
		bool IconOf(Bytes bytes, Texture& t)
		{
			const Memory m{bytes};
			const u32 icon = m.Object(address), raster = m.Object(icon);
			if (!icon || !m.Text(icon + 16, t.name) || !raster || m.Read<s32>(raster + 12) != t.width ||
				m.Read<s32>(raster + 16) != t.height || m.Read(raster + 20) != 4 || m.Read(raster + 32) != 0x45000004)
				return false;
			const u32 pixels = m.Object(raster + 4), palette = m.Object(raster + 8);
			t.pixels = pixels;
			t.palette = palette;
			return pixels && palette;
		}

		constexpr Texture PICTURES[] = {
			{"HUD_clock", 128, 128, 4, Layout::Upload, 0, 0, 0x08079dab, 0, 0, IconOf<0x622b68>},
			{"HUD_circleoutline", 128, 128, 4, Layout::Upload, 0, 0, 0x62a45e89, 0, 0, IconOf<0x622b64>},
			{"coin_penny", 32, 32, 4, Layout::Upload, 0, 0, 0xe392545a, 0, 0, IconOf<0x622af8>},
			{"Icon_Health", 32, 32, 4, Layout::Upload, 0, 0, 0x4a028021, 0, 0, IconOf<0x622b74>},
			{"Icon_Punish", 32, 32, 4, Layout::Upload, 0, 0, 0xcee8838a, 0, 0, IconOf<0x622b78>},
		};
	} // namespace

	constexpr Panel BullyPanel = {.read = ReadBully, .memory = PICTURES, .switches = BullySwitches};
} // namespace GamePanels
