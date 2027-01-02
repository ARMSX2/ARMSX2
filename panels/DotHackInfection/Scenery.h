// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/Panel.h"
#include "GamePanels/DotHackInfectionFrame.h"

#include <algorithm>
#include <array>

namespace GamePanels::DotHack
{
	// WORLD::DrawKeyObjectOnMiniMap (0x5a1b60) and DrawSubObjectOnMiniMap
	// (0x5a1ff0). Only the close field view draws these two scenery passes.
	inline void ReadScenery(const Memory& m, DotHackInfectionFrame panel)
	{
		if (panel.mapKind() != 1)
			return; // Dungeons own the same words.
		static_assert(Criticals + DotHackInfectionFrame::MARKERS == StuntmanNeeded);
		panel.markerCount() = 0;
		std::fill_n(&panel.words[Criticals], DotHackInfectionFrame::MARKERS, 0);
		const u32 wm = m.Object(0x378a7c);
		const u32 world = m.Object(wm + 0x434);
		if (m.bytes.size() < MEMORY_SIZE || !wm || m.Read(wm + 8) != 1 ||
			!world || world > MEMORY_SIZE - 0x6174)
			return;
		const u32 field = m.Read(world + 0x10), total = m.Read(world + 0x18);
		if (field > 10 || field == 4 || panel.fieldType() != static_cast<s32>(field) ||
			total > 200 || panel.playerX() < 0 || panel.playerX() >= 1000 ||
			panel.playerY() < 0 || panel.playerY() >= 1000)
			return;

		const auto origin = [](s32 pos) { return std::clamp((pos * 320 + 500) / 1000 - 80, 0, 160); };
		const s32 x0 = origin(panel.playerX()), y0 = origin(panel.playerY());
		std::array<s32, DotHackInfectionFrame::MARKERS> marks{};
		u32 count = 0;
		const auto add = [&](u32 slot, u32 first) {
			const u32 object = m.Object(slot);
			if (!object)
				return false;
			const u32 kind = m.Read(object);
			if (kind != first && kind != first + 1)
				return true; // e.g. the staircase or spring, handled separately
			const s32 mx = m.Read<s32>(object + 8), my = m.Read<s32>(object + 12);
			if (mx < 0 || my < 0 || mx >= 80 || my >= 80)
				return false;
			const s32 x = 4 * (79 - mx) - x0, y = 4 * my - y0;
			if (x <= -9 || y <= -9 || x >= 169 || y >= 169)
				return true;

			// Table lengths are FOBJECT_TABLE.num, not the padded atlas sizes.
			constexpr u32 tables[] = {0x6574c0, 0x657580, 0x6575e0, 0x657640};
			constexpr u32 limits[] = {2, 9, 6, 5};
			const u32 group = kind - 1, index = m.Read(object + 4);
			const u32 rows = m.Read(tables[group] + field * 8 + 4);
			const u32 icons = m.Object(0x658680 + group * 0x30 + field * 4);
			if (index >= rows || rows > limits[group] || icons < 0x6576e0 ||
				(icons & 15) || icons > 0x658680 - rows * 24)
				return false;
			const u32 icon = icons + index * 24;
			const u32 u = m.Read(icon), v = m.Read(icon + 4);
			const bool top = !v && u >= 96 && u <= 240 && u % 12 == 0;
			const bool bottom = v == 12 && ((u >= 114 && u <= 168 && (u - 114) % 18 == 0) ||
				(field == 1 && (u == 228 || u == 240)));
			if (!top && !bottom)
				return false;
			// The type 0 and 1 atlases use different sizes on the same UV row.
			const u32 size = v ? (u >= 228 ? 12 : 18) : (!field && (u == 132 || u == 144) ? 18 : 12);
			if (m.Read(icon + 8) != size || m.Read(icon + 12) != size ||
				m.Read(icon + 16) != size / 2 || m.Read(icon + 20) != size / 2)
				return false;
			const s32 half = static_cast<s32>(size / 2);
			if (x <= -half || y <= -half || x >= 160 + half || y >= 160 + half)
				return true;
			if (count == marks.size())
				return false;
			marks[count++] = static_cast<s32>(u32(mx) | (u32(my) << 8) | (u << 16) | (v << 24));
			return true;
		};
		for (u32 i = 0; i < total; i++)
			if (!add(world + 0x5090 + i * 4, 1))
				return;
		for (u32 i = 0; i < 40 * 40; i++)
		{
			const u32 slot = world + 0x1e90 + i * 4;
			if (m.Read(slot) && !add(slot, 3))
				return;
		}
		for (u32 i = 0; i < count; i++)
			panel.words[Criticals + i] = marks[i];
		panel.markerCount() = static_cast<s32>(count);
	}
} // namespace GamePanels::DotHack
