// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Shin Megami Tensei: Nocturne, US disc.

#include "GamePanels/NocturneFrame.h"
#include "GamePanels/Panel.h"

namespace GamePanels
{
	namespace
	{
		// The party display outlives the battle. Look up its live task as the game does.
		u32 Battle(const Memory& m)
		{
			for (u32 list : {0x54e850u, 0x54e868u, 0x54e85cu})
			{
				u32 task = m.Object(list);
				for (int i = 0; task && i < 64; i++)
				{
					if (m.Read(task + 0x20) == 0x3fa)
						return m.Object(task + 0x38);
					task = m.Object(task + 0x3c);
				}
			}
			return 0;
		}

		// The displayed count lags the battle while an icon breaks or the sides change.
		void Turns(const Memory& m, NocturneFrame data)
		{
			const u32 side = m.Read(0x55118c);
			const u32 full = m.Read(0x551fe4), total = m.Read(0x551fe8);
			if (!m.Read<u8>(0x5511ab) || (side != 0 && side != 8) || full > total || total > NocturneFrame::ICONS)
				return;
			data.setSide(side ? NocturneFrame::ENEMY : NocturneFrame::PLAYER);
			data.setFull(full);
			data.setFlashing(total - full);
		}

		void DemonName(const Memory& m, NocturneFrame data, u32 row, u32 kind)
		{
			if (!kind || kind >= 255)
				return;
			const u32 name = m.Object(0x3e7328 + kind * 4);
			if (!name)
				return;
			u32 length = 0;
			while (length <= NocturneFrame::LETTERS)
			{
				const u8 c = m.Read<u8>(name + length);
				if (!c)
					break;
				if (c < 32 || c > 126)
					return;
				length++;
			}
			if (length <= NocturneFrame::LETTERS)
			{
				for (u32 i = 0; i < length; i++)
					data.setLetter(row, i, m.Read<u8>(name + i));
			}
		}

		// Each gauge keeps the old amount for up to eight ticks to show the loss.
		bool Amount(const Memory& m, u32 hud, u32 now, u32 maximum)
		{
			const u32 previous = m.Read(hud), delay = m.Read(hud + 8);
			return maximum && maximum <= 999 && now <= maximum && previous <= maximum &&
				(previous == now || (delay && delay <= 8 && previous > now));
		}

		bool ReadNocturne(const Memory& m, Frame& f)
		{
			if (!m.Read(0x55116c) || !m.Read<u8>(0x55123d))
				return false;
			const u32 battle = Battle(m), party = m.Object(0x54ea20);
			if (!battle || !party)
				return false;
			const u32 actors = m.Object(battle), order = m.Object(battle + 0x10);
			if (!actors || !order)
				return false;

			NocturneFrame data{f};
			data.setSelected(-1);
			Turns(m, data);
			u32 seen = 0;
			for (u32 i = 0; i < NocturneFrame::PARTY; i++)
			{
				// Each screen row names a fighter, whose battle record names a roster slot.
				const u32 actor = actors + i * 0xf0;
				if ((m.Read(actor + 0x78) & 0x41) != 0x41)
					continue;
				const u32 fighter = m.Read<u16>(actor + 0x90);
				if (fighter >= NocturneFrame::PARTY)
					continue;
				const u32 slot = m.Read<u16>(order + fighter * 0x80 + 4);
				if (slot >= 16 || (seen & (1u << slot)) || (i == 0 ? slot != 0 : slot < 4))
					continue;
				const u32 member = party + 0xa54 + slot * 0xec;
				const u32 hp = m.Read<u16>(member + 6), max_hp = m.Read<u16>(member + 8);
				const u32 mp = m.Read<u16>(member + 10), max_mp = m.Read<u16>(member + 12);
				const u32 hud = 0x5753a0 + i * 0x18;
				if (!Amount(m, hud + 8, hp, max_hp) || !Amount(m, hud + 12, mp, max_mp))
					continue;

				seen |= 1u << slot;
				const u32 row = data.members();
				data.setMembers(row + 1);
				data.setHealth(row, hp);
				data.setMaxHealth(row, max_hp);
				data.setMagic(row, mp);
				data.setMaxMagic(row, max_mp);
				if (slot)
					DemonName(m, data, row, m.Read<u16>(member + 4));
				if (m.Read(hud) == 1)
					data.setSelected(row);
			}
			return (seen & 1) != 0;
		}

		constexpr Texture TEXTURES[] = {
			{"meters", 256, 128, 8, Layout::Local, 0x380100, 0x388100, 0x448bc356, 0x50a0a42e},
			{"icons", 256, 128, 8, Layout::Local, 0x36f900, 0x377900, 0x42bdf258, 0xc1b35968},
			{"turn", 256, 128, 8, Layout::Local, 0x367500, 0x36f500, 0xd6f28043, 0xfbc8e150},
		};
	} // namespace

	constexpr Panel NocturnePanel = {.read = ReadNocturne, .memory = TEXTURES};
} // namespace GamePanels
