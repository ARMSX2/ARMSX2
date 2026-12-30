// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "Map.h"

namespace GamePanels
{
	namespace
	{
		// The Analyze page has a separate visibility bit for each part of the card.
		// A masked entry shows question marks even when all the numbers are valid.
		void AnalyzeStats(const Memory& m, NocturneFrame data, u32 foe, u32 type, u32 hidden)
		{
			data.setAnalyzed(true);
			const u32 level = m.Read<u16>(foe + 20);
			if (!(hidden & 1))
				data.setLevel(level > 99 ? 99 : level);

			const u32 hp = m.Read<u16>(foe + 6), max_hp = m.Read<u16>(foe + 8);
			const u32 mp = m.Read<u16>(foe + 10), max_mp = m.Read<u16>(foe + 12);
			if (!(hidden & 8) && hp <= max_hp && max_hp)
			{
				data.setFoeHp(hp > 999 ? 999 : hp);
				data.setFoeMaxHp(max_hp > 999 ? 999 : max_hp);
			}
			if (!(hidden & 16) && mp <= max_mp && max_mp)
			{
				data.setFoeMp(mp > 999 ? 999 : mp);
				data.setFoeMaxMp(max_mp > 999 ? 999 : max_mp);
			}

			if (!(hidden & 32))
			{
				const u32 affinity = m.Read<u16>(type + 14);
				const u32 description = affinity < 384 ? m.Object(0x3e7a70 + affinity * 4) : 0;
				if (description)
					PanelLabel(m, description, 64, data.affinity());
			}
			if (!(hidden & 64))
			{
				for (u32 i = 0; i < NocturneFrame::SKILLS; i++)
				{
					const u32 id = m.Read<u16>(type + 22 + 2 * i);
					if (!id || id >= 512)
						break;
					const u32 name = m.Object(0x3e83f0 + id * 4);
					if (!name || !PanelLabel(m, name, 16, data.skill(i)))
						break;
					data.setSkills(i + 1);
				}
			}
		}

		void Analyze(const Memory& m, NocturneFrame data, u32 battle)
		{
			const u32 actors = m.Object(battle), order = m.Object(battle + 16), foes = m.Object(battle + 8);
			if (!actors || !order || !foes)
				return;

			// The target pointer is set before Analyze opens and remains while it closes.
			const u32 state = m.Read(0x551220), tick = m.Read(0x551224);
			const u32 target = m.Object(0x55122c);
			u32 banner = 0;
			if (state)
			{
				if (!target || !(state == 3 || (state == 2 && tick >= 13 && tick <= 14) || (state == 4 && tick < 8)))
					return;
			}
			else
			{
				// Several battle tasks have ID 3F9. Only the help task draws the target banner.
				const u32 task = TaskNode(m, 0x3f9, 0x289630);
				banner = task ? m.Object(task + 0x38) : 0;
				if (!banner || m.Read(banner) || !m.Object(banner + 8))
					return;
			}

			for (u32 i = 4; i < 14; i++)
			{
				const u32 actor = actors + 0xf0 * i;
				if ((m.Read(actor + 0x78) & 0x41) != 0x41 || (banner && !(m.Read(actor + 0x80) & 8)))
					continue;
				const u32 fighter = m.Read<u16>(actor + 0x90);
				if (fighter < 4 || fighter >= 14)
					continue;
				const u32 entry = order + 0x80 * fighter;
				const u32 slot = m.Read<u16>(entry + 4);
				if ((m.Read<u16>(entry) & 3) != 3 || slot >= 10)
					continue;
				const u32 foe = foes + slot * 0xec;
				if ((!banner && foe != target) || (m.Read(foe) & 4))
					continue;
				const u32 kind = m.Read<u16>(foe + 4);
				if (!kind || kind >= 384)
					continue;
				const u32 type = 0x3497c0 + kind * 60;
				const u32 race = m.Read<u8>(type + 4);
				const u32 name = m.Object(0x3e7328 + kind * 4);
				const u32 family = race < 64 ? m.Object(0x3e7930 + race * 4) : 0;
				if (banner && (name != m.Object(banner + 8) || family != m.Object(banner + 4)))
					continue;

				const u32 hidden = banner ? 0 : m.Read<u8>(0x3dc9b8 + kind);
				if (name && !(hidden & 4))
					PanelLabel(m, name, 16, data.foe());
				if (family && !(hidden & 2))
					PanelLabel(m, family, 8, data.race());
				if (!banner)
					AnalyzeStats(m, data, foe, type, hidden);
				return;
			}
		}
	} // namespace
} // namespace GamePanels
