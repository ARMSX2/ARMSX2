// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Crash Bandicoot: The Wrath of Cortex, the two US programs.

#include "GamePanels/WrathOfCortexFrame.h"
#include "GamePanels/Panel.h"

namespace GamePanels
{
	namespace
	{
		struct Program
		{
			u32 player, playing, movie, loading, menu, paused, scene;
			u32 level, current, levels, titles;
			u32 counters, boxes, progress;
			u32 draw[3], skip[3];
		};

		constexpr Program US{
			0x63f580, 0x63f708, 0x63e628, 0x63e72c, 0x641844, 0x63f70c, 0x5a43de,
			0x63f7b0, 0x63f7a4, 0x5993e8, 0x5e0680, 0x640c58, 0x63fed4, 0x59d518,
			{0x236564, 0x23669c, 0x236848}, {0x1060004c, 0x10a00069, 0x10600081}};
		constexpr Program REVISED{
			0x647660, 0x6477e8, 0x646710, 0x646814, 0x6499ac, 0x6477ec, 0x5adc2e,
			0x647888, 0x64787c, 0x5a2db8, 0x5e9de8, 0x648d20, 0x647f8c, 0x5a6d78,
			{0x23c0f4, 0x23c218, 0x23c394}, {0x10600047, 0x10a0005d, 0x1060007d}};

		template <const Program& p>
		bool ReadCortex(const Memory& m, Frame& f)
		{
			WrathOfCortexFrame panel{f};
			const u32 level = m.Read(p.level), here = m.Object(p.current);
			if (level >= 35 || here != p.levels + level * 84 || !m.Object(p.player) || !m.Read(p.playing) ||
				m.Read(p.movie) || m.Read(p.loading) || m.Read(p.paused) || m.Read<s32>(p.menu) != -1 || m.Read<s8>(p.scene) != -1)
				return false;

			// Each counter has a target and a number for display. The next four bytes time its slide on and off the screen.
			const u32 fruit = m.Read<u16>(p.counters + 2), lives = m.Read<u16>(p.counters + 18);
			if (fruit > 100 || lives > 99)
				return false;
			panel.progress() = m.Read<u8>(p.progress + 0x3ff);
			panel.crystals() = m.Read<u8>(p.progress + 0x400);
			if (panel.progress() > 106 || panel.crystals() > 25)
				return false;
			panel.score() = fruit;
			panel.lives() = lives;
			const u32 flags = m.Read<u16>(here + 0x24);
			if (!(flags & 1))
				return false;
			if (!(flags & 2) && m.Read<s8>(here + 0x23) != -1)
			{
				const u32 broken = m.Read<u16>(p.counters + 10), total = m.Read(p.boxes);
				if (broken > total || total > 999)
					return false;
				panel.primaryDone() = broken;
				panel.targets() = total;
			}

			// The first of the six titles is English. The names are short, zero-terminated strings.
			const u32 name = m.Object(p.titles + level * 24);
			if (!name)
				return false;
			for (u32 i = 0; i < 32; i++)
			{
				const u8 c = m.Read<u8>(name + i);
				if (!c)
					return i != 0;
				if (c < ' ' || c > '~')
					return false;
				panel.levelName()[i / 4] |= c << ((i % 4) * 8);
			}
			return false;
		}

		template <const Program& p>
		std::vector<Switch> CounterSwitches(const Memory& m)
		{
			// Take the three branches for counters that have slid out of view. Their timers continue to run.
			Switch words[3];
			for (u32 i = 0; i < 3; i++)
				words[i] = {Bit(Item::Score), p.draw[i], ~0u, 0x10000000 | (p.skip[i] & 0xffff), p.skip[i]};
			return FixedSwitches(m, words);
		}
	} // namespace

	constexpr Panel WrathOfCortexPanel = {.read = ReadCortex<US>, .memory = {}, .switches = CounterSwitches<US>};
	constexpr Panel WrathOfCortexRevisedPanel = {.read = ReadCortex<REVISED>, .memory = {}, .switches = CounterSwitches<REVISED>};
} // namespace GamePanels
