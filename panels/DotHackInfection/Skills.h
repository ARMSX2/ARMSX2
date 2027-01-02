// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/Panel.h"
#include "GamePanels/DotHackInfectionFrame.h"

#include <cstring>

namespace GamePanels::DotHack
{
	// US skillTbl help is a sequence of printable lines followed by an
	// empty line. Skip the level/type header. Never display a partial effect.
	inline u32 SkillHelp(const Memory& m, u32 address, u8* text)
	{
		if (address < 0x6b22f0 || address > 0x6b85a0 || address + 97 > m.bytes.size())
			return 0;
		u32 n = 0;
		bool header = m.Read<u8>(address) == 'L' && m.Read<u8>(address + 1) == 'v' &&
			m.Read<u8>(address + 2) == '.';
		for (u32 i = 0; i < 96; i++)
		{
			const u8 ch = m.Read<u8>(address + i);
			if (!ch)
			{
				if (!m.Read<u8>(address + i + 1))
					return n;
				if (n)
					text[n++] = ' ';
				header = false;
			}
			else if (ch < ' ' || ch > '~')
				return 0;
			else if (!header)
				text[n++] = ch;
		}
		return 0;
	}

	// Keep the shared frame the same size. First use unused scalar fields
	// on either side of Scene, then the space AFTER the last equipped skill.
	// A length per index preserves gaps and lets short entries fit later on.
	inline void ReadHelp(const Memory& m, DotHackInfectionFrame panel)
	{
		const u32 count = panel.skillCount();
		if (!count || count > 20)
			return;
		constexpr u32 first = (Field::Scene - Field::Vehicle) * 4;
		constexpr u32 second = (Field::InFight - Field::Miles) * 4;
		static_assert(Field::Scene + 1 == Field::Miles && first + second == 252);
		u8 packed[first + second + 20 * 24]{};
		const u32 capacity = first + second + (20 - count) * 24;
		u32 used = count;
		for (u32 i = 0; i < count; ++i)
		{
			u8 text[96];
			const u32 id = static_cast<u32>(panel.skillId(i));
			if (id < 6 || id >= 304)
				continue;
			const u32 row = 0x61f4a0 + id * 0x38;
			const u32 n = SkillHelp(m, m.Read(row + 0x34), text);
			if (!n || used + n > capacity)
				continue;
			packed[i] = static_cast<u8>(n);
			std::memcpy(packed + used, text, n);
			used += n;
		}
		std::memcpy(&panel.words[Field::Vehicle], packed, first);
		std::memcpy(&panel.words[Field::Miles], packed + first, second);
		if (used > first + second)
			std::memcpy(&panel.words[Crowd + 256 + 6 * count], packed + first + second,
				used - first - second);
	}
} // namespace GamePanels::DotHack
