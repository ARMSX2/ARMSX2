// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Ultraman Fighting Evolution Rebirth, the Japanese disc.

#include "GamePanels/UltramanFrame.h"
#include "GamePanels/Panel.h"

namespace GamePanels
{
	namespace
	{
		constexpr u32 FIGHTERS = 0x31417c;
		constexpr u32 FIGHT = FIGHTERS + 0xbc4;

		// The controller owns the cockpit. Its draw loop uses slots 2, 3 and 4 of six.
		u32 Cockpit(const Memory& m)
		{
			const u32 fight = m.Object(FIGHT);
			if (!fight || m.Read(fight) != 0x357c80 || m.Read(fight + 0x23ec) != FIGHTERS ||
				m.Read(fight + 0xf0) != 16 || m.Read(fight + 0xb4) != 0x14 || m.Read<u8>(fight + 0xcd))
				return 0;

			// Mode 5 omits the cockpit, 6 and 8 skip its drawing, and 7 shows only special moves and commands.
			const u32 mode = m.Read(fight + 0x18);
			if (mode >= 5 || (!mode && m.Read<u8>(0x3054c2)))
				return 0;

			const u32 cockpit = m.Object(fight + 0x1afc);
			if (!cockpit || m.Read(cockpit) != 0x3581e0 || m.Read(cockpit + 0x10) != fight + 0x1adc ||
				m.Read<u8>(cockpit + 0x30) != 1 || m.Read(cockpit + 0x38) != fight)
				return 0;
			for (u32 slot = 0; slot < 3; slot++)
			{
				const u32 part = m.Object(cockpit + 0x5c + slot * 4);
				constexpr u32 tables[] = {0x3582d0, 0x358210, 0x358310};
				if (!part || m.Read(part) != tables[slot] || m.Read(part + 8) != fight ||
					(slot != 2 && m.Read<u8>(part + 0xc) != 1))
					return 0;
			}
			return cockpit;
		}

		// The game builds each name from up to four pieces of its sheet. Keep their positions and widths.
		bool Name(const Memory& m, u32 who, UltramanFrame panel, u32 side)
		{
			if (who >= 29)
				return false;
			for (u32 i = 0; i < 4; i++)
			{
				const u32 index = m.Read(0x32c920 + who * 16 + i * 4);
				if (index == ~0u)
					return i != 0;
				if (index >= 27)
					return false;
				const u32 rect = 0x32c698 + 24 * index;
				const u32 x = m.Read(rect), y = m.Read(rect + 4), width = m.Read(rect + 8);
				if (!width || width > 96 || x > 256 - width || y > 112 || m.Read(rect + 12) != 16)
					return false;
				if (side)
				{
					panel.setRightX(i, x);
					panel.setRightY(i, y);
					panel.setRightWidth(i, width);
				}
				else
				{
					panel.setLeftX(i, x);
					panel.setLeftY(i, y);
					panel.setLeftWidth(i, width);
				}
			}
			return true;
		}

		bool ReadUltraman(const Memory& m, Frame& f)
		{
			UltramanFrame panel{f};
			const u32 cockpit = Cockpit(m);
			if (!cockpit)
				return false;
			const u32 fight = m.Object(FIGHT), gauge = m.Object(cockpit + 0x5c), clock = m.Object(cockpit + 0x64);
			const u32 seconds = m.Read(fight + 0x1ba4), phase = m.Read(gauge + 0x10);
			if (seconds > 180 || m.Read(fight + 0x1ba0) / 30 != seconds || phase < 1 || phase > 4)
				return false;
			panel.timeLeft() = seconds;
			panel.phase() = phase;
			panel.timerSheet() = seconds >= 60 ? 3 : (m.Read<u8>(clock + 0xc) ? 2 : 4);

			for (u32 side = 0; side < 2; side++)
			{
				const u32 player = m.Object(FIGHTERS + 4 * side);
				if (!player || m.Read(player) != side || !Name(m, m.Read(player + 8), panel, side))
					return false;
				// The gauge can hold the previous life value. Each colour spans 512 units.
				const u32 row = gauge + 4 * side;
				const u32 life = m.Read<u8>(player + 0x7ce) ? m.Read(row + 0x40) : m.Read(player + 0x8e4);
				const float trail = m.Read<float>(row + 0x18);
				const u32 wing = m.Read(row + 0x48);
				const float blend = m.Read<float>(row + 0x20);
				if (life > 1536 || !(trail >= 0 && trail <= 1536) || wing < 1 || wing > 3 || !(blend >= 0 && blend <= 1))
					return false;
				(side ? panel.foeHealth() : panel.health()) = life;
				panel.trail(side) = static_cast<s32>(trail);
				panel.wing(side) = wing;
				panel.blend(side) = static_cast<s32>(blend * 127);
				panel.setFlash(side, m.Read<u8>(gauge + 0x50 + side) != 0);
				panel.setGlow(side, m.Read<u8>(gauge + 0x52 + side) != 0);
			}
			return true;
		}

		std::vector<Switch> UltramanSwitches(const Memory& m)
		{
			// Removing these draws or shrinking their quads changes the blurred background.
			// Pass zero for sprite opacity and keep the geometry and transfers intact.
			const u32 keep = Cockpit(m) ? 0 : Bit(Item::Other);
			const u32 bars = Bit(Item::Health) | keep;
			constexpr u32 clear = 0xafa00058; // sw zero, 0x58(sp)
			const Switch words[] = {
				{bars, 0x248338, ~0u, clear, 0xafb50058}, // names
				{bars, 0x24843c, ~0u, clear, 0xafb40058},
				{bars, 0x24a0b0, ~0u, clear, 0xafae0058}, // backing, frame and shade
				{bars, 0x24a374, ~0u, clear, 0xafac0058},
				{bars, 0x24a4c0, ~0u, clear, 0xafad0058},
				{bars, 0x24a5e8, ~0u, clear, 0xafad0058}, // life and lit tips
				{bars, 0x24a67c, ~0u, clear, 0xafad0058},
				{bars, 0x24a754, ~0u, clear, 0xafaf0058},
				{bars, 0x24a810, ~0u, clear, 0xafa20058},
				{Bit(Item::Clock) | keep, 0x24abb8, ~0u, clear, 0xafb20058},
			};
			return FixedSwitches(m, words);
		}

		// The two transfer lists point to the first palette and to the pixels. Skip the headers on each transfer.
		template <u32 Slot, u32 Palette>
		bool FindSheet(Bytes memory, Texture& t)
		{
			const Memory m{memory};
			const u32 cockpit = Cockpit(m);
			if (!cockpit)
				return false;
			const u32 part = m.Object(cockpit + Slot);
			const u32 sheet = m.Object(part + 4);
			if (!sheet)
				return false;
			const u32 palettes = m.Object(sheet + 0x40), pixels = m.Object(sheet + 0x48);
			if (!palettes || !pixels)
				return false;
			t.pixels = pixels + 0x70;
			t.palette = palettes + 0x70 + Palette * (0x70 + (4u << t.depth));
			return true;
		}

		constexpr Texture SHEETS[] = {
			{"life", 256, 256, 8, Layout::Linear, 0, 0, 0x5218fcf5, 0x614a6d81, 0, FindSheet<0x5c, 1>},
			{"red", 256, 256, 8, Layout::Linear, 0, 0, 0x5218fcf5, 0x6eb624e6, 0, FindSheet<0x5c, 2>},
			{"damage", 256, 256, 8, Layout::Linear, 0, 0, 0x5218fcf5, 0x0d1e6e5b, 0, FindSheet<0x5c, 3>},
			{"blue", 256, 256, 8, Layout::Linear, 0, 0, 0x5218fcf5, 0x1a7f5422, 0, FindSheet<0x5c, 4>},
			{"flash", 256, 256, 8, Layout::Linear, 0, 0, 0x5218fcf5, 0x9249f705, 0, FindSheet<0x5c, 5>},
			{"names", 256, 128, 4, Layout::Linear, 0, 0, 0x3982af0e, 0x4947c596, 0, FindSheet<0x60, 1>},
			{"clock", 256, 256, 4, Layout::Linear, 0, 0, 0x77e5138b, 0x100d9a44, 0, FindSheet<0x64, 3>},
			{"warning", 256, 256, 4, Layout::Linear, 0, 0, 0x77e5138b, 0x5f58d817, 0, FindSheet<0x64, 2>},
			{"urgent", 256, 256, 4, Layout::Linear, 0, 0, 0x77e5138b, 0x580c81eb, 0, FindSheet<0x64, 4>},
		};
	} // namespace

	constexpr Panel UltramanPanel = {.read = ReadUltraman, .memory = SHEETS, .switches = UltramanSwitches};
} // namespace GamePanels
