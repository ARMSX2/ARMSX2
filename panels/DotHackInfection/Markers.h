// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "panels/DotHackInfection/Map.h"

#include <array>
#include <cmath>

namespace GamePanels::DotHack
{
	// US DUNGEON::DrawMap. Room flags and entity layout from Toyz/piney_apples,
	// docs/engine/map.md, tools/test_{map_rs,dungeon_rt,battle_spawn_rs}.py.
	// Repeat the game's room test even when a nearby tile is already visible.
	inline void ReadMarkers(const Memory& m, DotHackInfectionFrame panel, u32 game)
	{
		static_assert(Accuracy == 200 && Criticals == 201 && Criticals + DotHackInfectionFrame::MARKERS <= Points);
		panel.markerCount() = 0;
		using MapDetail::Fits;
		if (panel.mapKind() != 2 || !Fits(m, game, 0x30) || m.Read(game + 0x14) != 2)
			return;
		const u32 wm = m.Object(0x00378a7c);
		const u32 code = m.Read(game + 0x28), floor = m.Read(game + 0x2c);
		if (!Fits(m, wm, 0x444) || m.Read(wm + 8) != 2 || m.Read<s32>(wm + 0x160) != -1 ||
			code >= 3 || floor >= 10 || panel.floorIndex() != static_cast<s32>(floor))
			return;
		const u32 dg = m.Object(wm + 0x438 + 4 * code);
		if (!Fits(m, dg, 0xd3588) || m.Read(dg + 4) != floor || m.Read(dg + 0x10) > 9)
			return;

		const auto seen = [&](u32 room) {
			return room < 15 && m.Read<u8>(dg + 0x306d0 + 45 * floor + 3 * room + 2) == 1;
		};
		// Criticals and the next 63 unused per-game words. Coordinates are
		// mirrored here and share the same 0..999 scale as the player's arrow.
		std::array<s32, DotHackInfectionFrame::MARKERS> marks{};
		u32 count = 0;
		const auto mark = [&](u32 kind, u32 pos) {
			const float x = m.Read<float>(pos), y = m.Read<float>(pos + 4);
			if (count == marks.size() || !(x >= 0 && x < 60000 && y >= 0 && y < 60000) || (x == 0 && y == 0))
				return;
			const u32 col = static_cast<u32>(std::lround((60000 - x) * 999 / 60000));
			const u32 row = static_cast<u32>(std::lround(y * 999 / 60000));
			marks[count++] = static_cast<s32>(col | (row << 10) | (kind << 20));
		};

		// UpRoom and DownRoom refer to the two startpos arrays. Lake maps
		// omit the upward marker, and room 15 means there is no staircase.
		for (u32 side = 0; side < 2; ++side)
		{
			if ((side || m.Read(dg + 0x10) < 8) && seen(m.Read(dg + 0xd3538 + 40 * side + 4 * floor)))
				mark(1 + side, dg + 0x30590 + 0xa0 * side + 16 * floor);
		}

		const u32 entries = m.Object(0x00378ba8);
		const auto list = [&](u32 offset, bool portals) {
			const u32 total = m.Read(entries + offset);
			if (total > 256)
				return false;
			u32 node = m.Read(entries + offset + 4), prev = 0;
			for (u32 i = 0; i < total; ++i)
			{
				if (!Fits(m, node, 0x1d8) || m.Read(node + 0x1c0) != prev)
					return false;
				if (m.Read(node + 0x130) == floor && seen(m.Read(node + 0x134)))
				{
					const u32 id = m.Read(node + 0x124);
					if (portals)
					{
						if (!(m.Read<u8>(node + 0xe0) & 0x20))
							mark(3, node + 0x100);
					}
					// ccGimBox::actNum leaves zero during opening or removal.
					// Rows 0/1 are treasure, 2..5 are breakable containers.
					else if (id <= 5 && m.Read(node + 0x1d4) == 0)
						mark(id < 2 ? 4 : 5, node + 0x100);
					else if ((id == 17 || (id >= 38 && id <= 44)) && m.Read(node + 0x150))
						mark(5, node + 0x100);
				}
				prev = node;
				node = m.Read(node + 0x1c4);
			}
			return node == 0 && prev == m.Read(entries + offset + 8);
		};
		// ccEntryCtrl starts with area, area number, floor, then current room.
		// The room changes as the player walks and does not identify the dungeon.
		if (Fits(m, entries, 0x34) && m.Read(entries) == 2 &&
			m.Read(entries + 4) == code && m.Read(entries + 8) == floor)
		{
			// Never keep a partial list from a transition. Stairs are independent.
			const u32 stairs = count;
			if (!list(0x1c, true) || !list(0x28, false))
				count = stairs;
		}
		for (u32 i = 0; i < count; ++i)
			panel.words[Criticals + i] = marks[i];
		panel.markerCount() = static_cast<s32>(count);
	}
} // namespace GamePanels::DotHack
