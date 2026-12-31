// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GamePanels/JakAndDaxterFrame.h"
#include "GamePanels/Panel.h"

#include <bit>

namespace GamePanels
{
	namespace
	{
		// The menu looks up both area and objective names in the same sorted table.
		bool Caption(const Memory& m, u32 key, s32* out, u32 limit)
		{
			const u32 table = m.Object(0x14e41c);
			u32 first = 0, end = m.Read(table);
			if (!table || m.Read(table - 4) != 0x611a64 || end > 4096)
				return false;
			while (first < end)
			{
				const u32 index = (first + end) / 2;
				const u32 entry = table + 4 + 8 * index;
				const u32 id = m.Read(entry);
				if (id < key)
					first = index + 1;
				else if (id > key)
					end = index;
				else
				{
					const u32 string = m.Object(entry + 4);
					const u32 length = m.Read(string);
					if (!string || m.Read(string - 4) != 0x161e84 || !length || length > limit)
						return false;
					for (u32 i = 0; i < length; i++)
					{
						u8 c = m.Read<u8>(string + 4 + i);
						if (c == 0x12)
							c = '\'';
						if (!(c >= 'A' && c <= 'Z') && !(c >= '0' && c <= '9') && c != ' ' && c != '-' && c != '\'')
							return false;
						out[i / 4] |= s32(u32(c) << (8 * (i % 4)));
					}
					return true;
				}
			}
			return false;
		}

		// One record per task. The first byte is the last stage closed, not the next stage.
		// Each crossing has a separate introduction and clearance. Keep the total alone in between.
		s32 NextGate(const Memory& m, u32 records)
		{
			const auto stage = [&](u32 task) { return m.Read<u8>(records + task * 16); };
			if (stage(102) < 6)
				return stage(109) == 7 ? 20 : 0;
			if (stage(103) < 6)
				return stage(103) >= 3 ? 45 : 0;
			return stage(105) >= 3 && stage(108) < 6 ? 72 : 0;
		}

		bool ReadJak(const Memory& m, Frame& f)
		{
			const u32 target = m.Object(0x14fa24), info = m.Object(0x14a1fc), kernel = m.Object(0x144dfc);
			if (m.Read(0x14a0cc) != 0x1432d4 || m.Read(0x14d5b4) != 0x149e04 || // game, no progress menu
				!kernel || m.Read(kernel - 4) != 0x167074 || (m.Read(kernel) & 0x800) || // movie
				!target || m.Read(target - 4) != 0x66c2a4 || m.Read(target + 0xb4) != info ||
				!info || m.Read(info - 4) != 0x642f74 || m.Read(info) != 0x149234)
				return false;

			// Use Jak's current level, not the checkpoint or the last area viewed in the menu.
			// Some contiguous maps count towards one area. The last three are the intro, demo and title.
			const u32 level = m.Object(target + 0x1d8);
			const u32 description = m.Object(level + 0x34);
			const u32 index = m.Read(description + 12);
			const u32 remap = m.Object(0x14353c), areas = m.Object(0x144a04), counts = m.Object(0x148bdc);
			if (!level || m.Read(level - 4) != 0x2ae464 || !description || m.Read(description - 4) != 0x2ae5f4 ||
				m.Read(level) != m.Read(description) || !remap || m.Read(remap) != 23 || index < 1 || index > 21 ||
				!areas || m.Read(areas) != 16 || !counts || m.Read(counts) != 16)
				return false;
			const u32 area = m.Read(remap + 12 + (index - 1) * 4);
			if (area >= 16 || m.Read<u8>(info + 0x70 + area) != 1)
				return false;
			const u32 list = m.Object(areas + 12 + area * 4);
			const u32 tasks = m.Read(list + 8), fly = m.Read(list + 12);
			const u32 perms = m.Object(info + 0x64);
			if (!list || m.Read(list - 4) != 0x67bf04 || tasks < 2 || tasks > 8 || fly >= tasks ||
				!perms || m.Read(perms - 4) != 0x678574 || m.Read(perms) != 116)
				return false;

			JakAndDaxterFrame data{f};
			const float balance = m.Read<float>(info + 0x10), collected = m.Read<float>(info + 0x14);
			const float flies = m.Read<float>(info + 0x58), cells = m.Read<float>(info + 0x5c);
			const u32 orbs = m.Read<u8>(info + 0x18 + area), limit = m.Read(counts + 4 + area * 8);
			if (!(balance >= 0 && balance <= collected && collected <= 2000 && flies >= 0 && flies <= 112 && cells >= 0 && cells <= 101) ||
				!limit || limit > 200 || orbs > limit || !Caption(m, m.Read(list), data.area(), 32))
				return false;
			data.balance() = std::lround(balance);
			data.totalCells() = std::lround(cells);
			data.totalOrbs() = std::lround(collected);
			data.totalFlies() = std::lround(flies);
			data.orbs() = orbs;
			data.orbLimit() = limit;
			data.cellLimit() = tasks;
			data.gate() = NextGate(m, perms + 12);

			// The Fly task stores a bit per cage. Keep room for it until all seven are open.
			u32 captions[3]{};
			for (u32 i = 0; i < tasks; i++)
			{
				const u32 entry = m.Object(list + 16 + i * 4);
				const u32 task = m.Read(entry);
				if (!entry || m.Read(entry - 4) != 0x67bec4 || task < 2 || task >= 116)
					return false;
				const u32 record = perms + 12 + task * 16;
				const u32 status = m.Read(record + 8);
				const u8 stage = m.Read<u8>(record);
				if (status >> 24 != task || stage > 7)
					return false;
				if (status & 0x100)
					data.cells()++;
				if (i == fly)
					data.flies() = std::popcount(m.Read(record) & 0x7f00);
				else if (!(status & 0x100) && stage >= 2 && stage < 7 && data.goals() < 3)
				{
					// Unknown tasks and those still awaiting a hint have no visible caption.
					if (task == 19 && !(m.Read(perms + 12 + 2 * 16 + 8) & 0x100))
						continue; // The cannon needs the blue vents.
					const u32 key = m.Read(entry + (stage >= 5 ? 12 : stage >= 3 ? 8 : 4));
					// Repeated trades and tethers can share a caption.
					if (key != captions[0] && key != captions[1])
						captions[data.goals()++] = key;
				}
			}
			if (data.flies() < 7 && data.goals() == 3)
				data.goals()--;
			for (s32 i = 0; i < data.goals(); i++)
			{
				if (!Caption(m, captions[i], data.objective(i), 48))
					return false;
			}
			return true;
		}

		std::vector<Switch> HideCollectibles(const Memory& m)
		{
			// Only the three draw methods, never tally or update. The two 3D models have
			// their own positions. The Fly is a particle spawned by its draw method.
			constexpr u32 nothing = 0x161f24;
			if (m.Read(0x149f2c) != nothing || m.Read(nothing) != 0x03e00008 || m.Read(nothing + 4) != 0 ||
				m.Read(0x8d41f4) != 0x14c404 || m.Read(0x8d4274) != 0x14bd2c || m.Read(0x8d42f4) != 0x14903c ||
				m.Read(0x8d2cd0) != 0x67bbf4 || m.Read(0x8d2020) != 0x67bbf4)
				return {};
			constexpr Switch words[] = {
				{Bit(Item::Money), 0x8d4240, ~0u, nothing, 0x8cffac, false, 0x8d41f4},
				{Bit(Item::Money), 0x8d2cdc, ~0u, 1024, 399, false, 0x8d2cd0},
				{Bit(Item::Goal), 0x8d42c0, ~0u, nothing, 0x8cf764, false, 0x8d4274},
				{Bit(Item::Goal), 0x8d202c, ~0u, 1024, 256, false, 0x8d2020},
				{Bit(Item::Score), 0x8d4340, ~0u, nothing, 0x8cec94, false, 0x8d42f4},
			};
			return FixedSwitches(m, words);
		}

		constexpr Texture pictures[] = {
			{"letters", 256, 256, 4, Layout::HighHalf, 0x398000, 0x214000, 0x6e305a06, 0xca18cba8},
			// The beach palm has a 16-bit palette. For a silhouette the Fly's 32-bit palette
			// gives its transparent index a distinct colour, which the page keys out.
			{"palm", 32, 32, 8, Layout::Local, 0x222b00, 0x264b00, 0x5b1d8157, 0x2362d8ee},
			{"fly", 64, 64, 8, Layout::Local, 0x25c200, 0x264b00, 0x3c8d60ac, 0x2362d8ee},
			{"orb", 16, 16, 8, Layout::Local, 0x21fd00, 0x228500, 0x7a6ba99f, 0x57ae4a80},
			{"cell", 64, 64, 8, Layout::Local, 0x252e00, 0x265f00, 0x419d405e, 0x796e34b6},
			{"orbit", 16, 16, 8, Layout::Local, 0x252d00, 0x266300, 0x74b06e1c, 0x39781cf5},
		};
	} // namespace

	const Panel JakAndDaxterPanel = {
		.read = ReadJak,
		.memory = pictures,
		.switches = HideCollectibles,
	};
} // namespace GamePanels
