// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/Panel.h"
#include "GamePanels/DotHackInfectionFrame.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace GamePanels::DotHack
{
	namespace MapDetail
	{
		// US SLUS-20267 only. Field and dungeon layouts are documented in
		// https://github.com/Toyz/piney_apples/blob/main/docs/engine/map.md
		// and tools/test_{map_rs,dungeon_rt}.py in that repository.
		using Raster = std::array<u8, 64 * 64>;
		struct Explored
		{
			// Identical horizontal spans on consecutive lines form a single
			// rectangle. Store x:y:width-1:height-1:tile in 8:8:7:7:2 bits.
			std::array<u32, 256> rects{};
			std::array<int, 200> last{};
			int count = 0;

			void Add(int x, int y, int width, int tile)
			{
				if (count > 256)
					return;
				if (last[x] > 0)
				{
					u32& prev = rects[last[x] - 1];
					const int h = ((prev >> 23) & 127) + 1;
					if (int(prev >> 30) == tile && int((prev >> 16) & 127) + 1 == width &&
						int((prev >> 8) & 255) + h == y && h < 128)
					{
						prev += 1u << 23;
						return;
					}
				}
				if (++count > 256)
					return; // A fragmented floor falls back to the complete 64-square map.
				last[x] = count;
				rects[count - 1] = x | (y << 8) | ((width - 1) << 16) | (u32(tile) << 30);
			}
		};

		// Object() alone does not establish that a large map fits. Check the
		// complete readable prefix before adding any offsets to guest pointers.
		inline bool Fits(const Memory& m, u32 base, u32 size)
		{
			return base >= 0x100000 && (base & 3) == 0 && base <= MEMORY_SIZE &&
				size <= MEMORY_SIZE - base && base <= m.bytes.size() && size <= m.bytes.size() - base;
		}

		// Both maps are stored x-major, with increasing x toward the left.
		// Project source-cell centers and keep a stair over a door over a floor.
		template <int Side>
		inline void Plot(Raster& cells, int x, int y, u8 value)
		{
			const int col = 63 - ((2 * x + 1) * 32 / Side);
			const int row = (2 * y + 1) * 32 / Side;
			u8& dest = cells[row * 64 + col];
			dest = std::max(dest, value);
		}

		inline bool HasEntrance(s32 event)
		{
			return event >= 0 && event != 28 && !(event >= 39 && event <= 42) &&
				!(event >= 53 && event <= 57) && !(event >= 78 && event <= 82) &&
				!(event >= 109 && event <= 113);
		}

		inline s32 Coordinate(float position, float extent)
		{
			return static_cast<s32>(std::lround(position * 999.0f / extent));
		}

		inline u32 Marker(u32 x, u32 y)
		{
			return x < 80 && y < 80 ? (x + 1) | ((y + 1) << 8) : 0;
		}

		// DrawCircleOnMiniMap only marks portals once WORLD::ShowMap has run.
		// Wait for a complete list and omit circles already opened, even mid-fade.
		inline void Portals(const Memory& m, DotHackInfectionFrame panel, u32 world, u32 entries)
		{
			if (m.Read(world + 0x6170) != 1)
				return;
			const u32 count = m.Read(entries + 0x1c);
			if (!count || count > 16)
				return;
			u32 next = m.Read(entries + 0x20);
			u32 packed[8]{};
			u32 shown = 0;
			for (u32 i = 0; i < count; i++)
			{
				if (!Fits(m, next, 0x1c8))
					return;
				const u32 cell = Marker(m.Read(next + 0x138), m.Read(next + 0x13c));
				if (!cell)
					return;
				if (!(m.Read<u8>(next + 0xe0) & 0x20))
				{
					packed[shown / 2] |= cell << (16 * (shown % 2));
					shown++;
				}
				next = m.Read(next + 0x1c4);
			}
			if (next) // Longer than indicated or cyclic.
				return;
			for (u32 i = 0; i < 8; i++)
				panel.portal(i) = static_cast<s32>(packed[i]);
		}

		// The active fountain (gimmick 20) must agree with fobj2[water].
		// Only check the list head to avoid walking unrelated field objects.
		inline void Spring(const Memory& m, DotHackInfectionFrame panel, u32 world, u32 entries)
		{
			const u32 water = m.Read(world + 0x30), count = m.Read(world + 0x18);
			const u32 gimmicks = m.Read(entries + 0x28);
			if (!water || water >= count || count > 200 || !gimmicks || gimmicks > 256)
				return;
			const u32 fountain = m.Object(entries + 0x2c);
			const u32 lake = m.Object(world + 0x5090 + water * 4);
			if (!Fits(m, fountain, 0x128) || !Fits(m, lake, 16) ||
				m.Read(fountain + 0x124) != 20 || m.Read(lake) != 7)
				return;
			const u32 x = m.Read(lake + 8), y = m.Read(lake + 12);
			const u32 cell = Marker(x, y);
			if (cell && m.Read<float>(fountain + 0x40) == x * 600.0f && m.Read<float>(fountain + 0x44) == y * 600.0f)
				panel.spring() = static_cast<s32>(cell);
		}

		inline bool Field(const Memory& m, u32 wm, Raster& cells, s32& gate_x, s32& gate_y)
		{
			const u32 world = m.Object(wm + 0x434);
			if (!Fits(m, world, 0x616c))
				return false;
			const u32 type = m.Read(world + 0x10);
			if (type > 10 || type == 4) // The lake has dungeons only.
				return false;
			const u32 field = m.Object(world + 0x6168);
			if (!Fits(m, field, 0xaf02c + 80 * 80 * 4))
				return false;

			// The lowlands have 0..63 units of noise. Split the hills into
			// two additional shades. Markers are read separately.
			bool populated = false;
			for (int x = 0; x < 80; ++x)
			{
				for (int y = 0; y < 80; ++y)
				{
					const float h = m.Read<float>(field + 0xaf02c + 4 * (80 * x + y));
					if (!(h >= 0 && h <= 2500)) // Conservative upper bound of the height ray.
						return false;
					populated |= h > 0;
					Plot<80>(cells, x, y, h < 64 ? 1 : h < 384 ? 2 : 3);
				}
			}
			if (!populated)
				return false;

			const u32 x = m.Read(world + 0x53d8);
			const u32 y = m.Read(world + 0x53e4);
			if (x < 80 && y < 80 && HasEntrance(m.Read<s32>(wm + 0x120)))
			{
				gate_x = Coordinate(static_cast<float>(80 - x), 80);
				gate_y = Coordinate(static_cast<float>(y), 80);
			}
			return true;
		}

		inline bool ReadExplored(std::span<const u8> explored, Explored& exact, Raster* cells)
		{
			if (explored.size() < 0x10000)
				return false;
			for (int y = 0; y < 200; ++y)
			{
				int start = 0, kind = 0;
				for (int col = 0; col <= 200; ++col)
				{
					const int x = 199 - col;
					const int tile = x < 0 ? 0 : explored[x * 256 + y];
					if (tile > 4)
						return false;
					const int value = tile == 4 ? 1 : tile;
					if (kind != value || col - start == 128)
					{
						if (kind)
							exact.Add(start, y, col - start, kind);
						start = col;
						kind = value;
					}
					if (value && cells)
						Plot<200>(*cells, x, y, value);
				}
			}
			return exact.count != 0;
		}

		inline bool Dungeon(const Memory& m, u32 wm, u32 game, Raster& cells, s32& floor, Explored& exact, Explored& previous)
		{
			const u32 code = m.Read(game + 0x28);
			if (code >= 3 || m.Read<s32>(wm + 0x160) != -1) // No map in a special room.
				return false;
			const u32 dungeon = m.Object(wm + 0x438 + 4 * code);
			if (!Fits(m, dungeon, 8))
				return false;
			const u32 level = m.Read(dungeon + 4);
			if (level >= 10 || level != m.Read(game + 0x2c))
				return false;

			// smallmap is the game's explored layer, unlike the full realmap.
			// The spare rows and columns of each 256-square grid are unused.
			const u32 offset = 0x33538 + level * 0x10000;
			if (!Fits(m, dungeon, offset + 0x10000))
				return false;
			if (!ReadExplored(m.bytes.subspan(dungeon + offset, 0x10000), exact, &cells))
				return false;
			floor = static_cast<s32>(level);
			// Only the immediately preceding explored layer. No pointer cache,
			// hidden terrain, additional rooms or markers from another floor.
			if (level && exact.count < 256 &&
				(!ReadExplored(m.bytes.subspan(dungeon + offset - 0x10000, 0x10000), previous, nullptr) ||
					exact.count + previous.count > 256))
				previous.count = 0;
			return true;
		}
	} // namespace MapDetail

	inline void ReadMap(const Memory& m, DotHackInfectionFrame panel, u32 game, u32 player, s32 area)
	{
		panel.gateX() = -1;
		panel.gateY() = -1;
		// Root towns have one continuous 140x256 parchment. Keep the native
		// horizontal scale and project the camera's original scrolling offset
		// back onto the full sheet. Unknown towns keep the message instead.
		if (!area && (panel.server() == 1 || panel.server() == 2) && MapDetail::Fits(m, player, 0x6c))
		{
			const bool mac = panel.server() == 1;
			const float tx = 68 + m.Read<float>(player + 0x40) * (mac ? 0.0155f : 0.0128f);
			const float ty = (mac ? 132 : 114) - m.Read<float>(player + 0x44) * (mac ? 0.016f : 0.012921f);
			const float angle = m.Read<float>(player + 0x68);
			if (tx >= 0 && tx < 140 && ty >= 0 && ty < 256 && std::isfinite(angle) &&
				std::abs(angle) <= 2 * std::numbers::pi_v<float>)
			{
				panel.playerX() = MapDetail::Coordinate(tx, 140);
				panel.playerY() = MapDetail::Coordinate(ty, 256);
				panel.heading() = (static_cast<s32>(std::lround(-angle * 180 / std::numbers::pi_v<float>)) + 360) % 360;
			}
			return;
		}
		if ((area != 1 && area != 2) || !MapDetail::Fits(m, game, 0x30) ||
			!MapDetail::Fits(m, player, 0x6c) || m.Read<s32>(game + 0x14) != area)
			return;
		const u32 wm = m.Object(0x00378a7c);
		if (!MapDetail::Fits(m, wm, 0x444) || m.Read<s32>(wm + 8) != area)
			return;
		const float extent = area == 1 ? 48000.0f : 60000.0f;
		const float x = m.Read<float>(player + 0x40);
		const float y = m.Read<float>(player + 0x44);
		if (!(x >= 0 && x <= extent && y >= 0 && y <= extent))
			return;

		MapDetail::Raster cells{};
		MapDetail::Explored exact{}, previous{};
		s32 floor = 0, gate_x = -1, gate_y = -1;
		if (area == 1 ? !MapDetail::Field(m, wm, cells, gate_x, gate_y) :
						!MapDetail::Dungeon(m, wm, game, cells, floor, exact, previous))
			return;

		// Publish only a complete raster. No partially decoded map survives
		// a bad value late in the scan, and the party frame stays usable.
		panel.mapKind() = area;
		panel.floorIndex() = floor;
		panel.gateX() = gate_x;
		panel.gateY() = gate_y;
		if (area == 1)
		{
			const u32 entries = m.Object(0x00378ba8), world = m.Object(wm + 0x434);
			// Field() already checked the world pointer and terrain ID.
			panel.fieldType() = m.Read<s32>(world + 0x10);
			if (MapDetail::Fits(m, entries, 0x30) && MapDetail::Fits(m, world, 0x6174))
			{
				MapDetail::Spring(m, panel, world, entries);
				MapDetail::Portals(m, panel, world, entries);
			}
		}
		panel.playerX() = MapDetail::Coordinate(extent - x, extent);
		panel.playerY() = MapDetail::Coordinate(y, extent);
		const float heading = m.Read<float>(player + 0x68);
		if (std::isfinite(heading) && std::abs(heading) <= 2 * std::numbers::pi_v<float>)
		{
			const s32 angle = static_cast<s32>(std::lround(-heading * 180 / std::numbers::pi_v<float>));
			panel.heading() = (angle + 360) % 360;
		}
		if (exact.count > 0 && exact.count <= 256)
		{
			panel.rectCount() = exact.count;
			for (int i = 0; i < exact.count; ++i)
				panel.roomRect(i) = static_cast<s32>(exact.rects[i]);
			static_assert(Field::Criticals + DotHackInfectionFrame::MARKERS == Field::StuntmanNeeded);
			panel.previousCount() = previous.count;
			for (int i = 0; i < previous.count; ++i)
				panel.roomRect(exact.count + i) = static_cast<s32>(previous.rects[i]);
		}
		else
			for (int i = 0; i < 64 * 64; ++i)
				panel.setCell(i, cells[i]);
	}
} // namespace GamePanels::DotHack
