// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/Panel.h"
#include "GamePanels/DotHackInfectionFrame.h"

#include <cstring>

namespace GamePanels::DotHack
{
	// ccCheckTarget (US 0x519920) also accepts allies and objects. Require
	// membership in the enemy chain and a complete list ending at cmndEneLast.
	inline bool ListedEnemy(const Memory& m, u32 target)
	{
		const u32 last = m.Object(0x378c54);
		u32 link = 0x378c50;
		bool found = false;
		for (u32 i = 0; i < 16; i++)
		{
			const u32 node = m.Object(link);
			if (!node)
				return false;
			found |= node == target;
			link = node + 0xbc;
			if (node == last)
				return found && !m.Read(link);
		}
		return false;
	}

	// US ccMenuCtrl::Disp draws a previous or dummy target while it fades.
	// Only publish a settled cursor matching cmndTarget during active combat.
	inline void ReadTarget(const Memory& m, DotHackInfectionFrame panel, u32 game)
	{
		static_assert(Field::Ailments + DotHackInfectionFrame::TARGET_WORDS == Field::BagCap);
		constexpr u32 bytes = DotHackInfectionFrame::TARGET_WORDS * sizeof(s32);
		auto* label = &panel.words[Field::Ailments];
		panel.targetHp() = panel.targetMax() = 0;
		std::memset(label, 0, bytes);
		if (!panel.inFight() || (panel.area() != 1 && panel.area() != 2) || m.bytes.size() < MEMORY_SIZE)
			return;

		const u32 menu = m.Object(0x378c88), wm = m.Object(0x378a7c);
		if (!game || game != m.Object(0x3789cc) || m.Read(game) != 5 || m.Read(game + 0x58) != 1 ||
			!wm || m.Read<s32>(wm + 8) != panel.area() || m.Read<s32>(game + 0x14) != panel.area() ||
			m.Read(0x378c74) || !menu || m.Read<s16>(menu + 6) != -1 || m.Read<s16>(menu + 8) != -1 ||
			m.Read<s16>(menu + 0x0a) || m.Read<s16>(menu + 0x14) != -1 || m.Read<s16>(menu + 0xfe) ||
			m.Read<s16>(menu + 0x102) || m.Read<s16>(menu + 0x26) || m.Read(menu + 0x3c) != 128)
			return;

		const u32 target = m.Object(0x378c64);
		if (!target || m.Read(menu + 0x54) != target || !ListedEnemy(m, target) || m.Read<s16>(target + 8))
			return;

		// Match the active overlay's two HP loads and its 10000 threshold.
		// At or above that threshold the game deliberately obscures the digits.
		if (m.Read(0x51f9d8) != 0x86a40070 || m.Read(0x51f9dc) != 0x86a30074 ||
			m.Read(0x51fb90) != 0x28412710)
			return;
		const s32 hp = m.Read<s16>(target + 0x70), maximum = m.Read<s16>(target + 0x74);
		if (hp <= 0 || maximum < hp || maximum >= 10000)
			return;

		// ccGetEnemyParam, enemyTbl (303 records). Keep only ordinary enemies,
		// excluding corrupted names, special encounters and transformed actors.
		const u32 base = m.Object(target);
		if (!base)
			return;
		const u32 id = m.Read<u16>(base + 0x0c);
		if (id >= 303 || base != 0x5f1e70 + id * 0x1c0 || m.Read(base + 8) != 0x20)
			return;
		const u32 name = m.Read(base);
		if ((name & 7) || name < 0x6aec50 || name > 0x6b0aa8)
			return;
		u32 n = 0;
		while (n < bytes && m.bytes[name + n])
		{
			if (m.bytes[name + n] < ' ' || m.bytes[name + n] > '~')
				return;
			n++;
		}
		if (!n || n == bytes || m.bytes[name] == ' ')
			return;
		std::memcpy(label, m.bytes.data() + name, n);
		panel.targetHp() = hp;
		panel.targetMax() = maximum;
	}
} // namespace GamePanels::DotHack
