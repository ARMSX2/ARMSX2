// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Shin Megami Tensei: Nocturne, US disc.

#include "GamePanels/NocturneFrame.h"
#include "GamePanels/Panel.h"
#include "Analyze.h"
#include "Font.h"

#include <bit>

namespace GamePanels
{
	namespace
	{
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

		bool Member(const Memory& m, NocturneFrame data, u32 party, u32 slot, u32 hud)
		{
			const u32 member = party + 0xa54 + slot * 0xec;
			const u32 hp = m.Read<u16>(member + 6), max_hp = m.Read<u16>(member + 8);
			const u32 mp = m.Read<u16>(member + 10), max_mp = m.Read<u16>(member + 12);
			if (hud)
			{
				if (!Amount(m, hud + 8, hp, max_hp) || !Amount(m, hud + 12, mp, max_mp))
					return false;
			}
			else if ((m.Read<u8>(member) & 3) != 3 || !max_hp || max_hp > 999 || hp > max_hp ||
				!max_mp || max_mp > 999 || mp > max_mp)
				return false;

			const u32 row = data.members();
			data.setMembers(row + 1);
			data.setHealth(row, hp);
			data.setMaxHealth(row, max_hp);
			data.setMagic(row, mp);
			data.setMaxMagic(row, max_mp);
			if (slot)
				DemonName(m, data, row, m.Read<u16>(member + 4));
			else
			{
				const u32 level = m.Read<u16>(member + 20);
				if (level && level <= 255)
					data.setHeroLevel(level);
				data.setStat(0, m.Read<u8>(member + 22));
				for (u32 i = 1; i < 5; i++)
					data.setStat(i, m.Read<u8>(member + 23 + i));
			}
			// The lowest set bit wins when two effects share the icon position.
			const u32 flags = m.Read<u16>(member + 14) & 0xfff;
			if (flags)
				data.setCondition(row, 12 - std::countr_zero(flags));
			if (hud && !data.analyzed())
			{
				const u32 count = m.Read<u16>(member + 0x38);
				for (u32 i = 0; count <= NocturneFrame::SKILLS && i < count; i++)
				{
					const u32 id = m.Read<u16>(member + 0x3a + 2 * i);
					const u32 name = id && id < 512 ? m.Object(0x3e83f0 + id * 4) : 0;
					if (name)
						PanelLabel(m, name, 16, data.learned(row * NocturneFrame::SKILLS + i));
				}
			}
			if (hud && m.Read(hud) == 1)
				data.setSelected(row);
			return true;
		}

		bool ReadNocturne(const Memory& m, Frame& f)
		{
			const u32 party = m.Object(0x54ea20);
			if (!party)
				return false;
			NocturneFrame data{f};
			data.setSelected(-1);
			const u32 phase = m.Read<u8>(party + 0xa41);
			if ((m.Read<u8>(party + 0xa40) & 1) && phase < 16)
				data.setMoon(phase + 1);
			if (!m.Read(0x55116c))
			{
				if (!ReadMap(m, data) || !Member(m, data, party, 0, 0))
					return false;
				// The field roster includes stock demons. Only summoned members join the hero.
				const u32 count = m.Read<u8>(party + 0x1924);
				u32 seen = 1;
				for (u32 i = 0; count <= 16 && i < count && data.members() < NocturneFrame::PARTY; i++)
				{
					const u32 slot = m.Read<u8>(party + 0x1914 + i);
					if (slot >= 4 && slot < 16 && !(seen & (1u << slot)) && Member(m, data, party, slot, 0))
						seen |= 1u << slot;
				}
				return true;
			}

			const u32 battle = Task(m, 0x3fa);
			if (!battle)
				return false;
			Analyze(m, data, battle);
			if (!m.Read<u8>(0x55123d) && !data.analyzed())
				return false;
			const u32 actors = m.Object(battle), order = m.Object(battle + 0x10);
			if (!actors || !order)
				return false;

			Turns(m, data);
			u32 seen = 0, active = 0;
			for (u32 i = 0; i < NocturneFrame::PARTY; i++)
			{
				// Each screen row names a fighter, whose battle record names a roster slot.
				const u32 actor = actors + i * 0xf0;
				if ((m.Read(actor + 0x78) & 0x41) != 0x41)
					continue;
				active++;
				const u32 fighter = m.Read<u16>(actor + 0x90);
				if (fighter >= NocturneFrame::PARTY)
					continue;
				const u32 slot = m.Read<u16>(order + fighter * 0x80 + 4);
				if (slot >= 16 || (seen & (1u << slot)) || (i == 0 ? slot != 0 : slot < 4))
					continue;
				if (Member(m, data, party, slot, 0x5753a0 + i * 0x18))
					seen |= 1u << slot;
			}
			data.setComplete(active == static_cast<u32>(data.members()));
			return (seen & 1) != 0 || data.analyzed();
		}

		std::vector<Switch> Display(const Memory& m)
		{
			Frame f{};
			const bool valid = ReadNocturne(m, f);
			const NocturneView data{f};
			const bool field = valid && data.field() && data.player() && !m.Read(0x54ee60);
			const bool battle = valid && !data.field() && data.members() && !data.analyzed();
			const auto item = [](Item what, bool visible) { return Bit(what) | (visible ? 0 : Bit(Item::Other)); };
			const u32 clock = item(Item::Clock, (field || battle) && data.moon());
			const u32 map = item(Item::Map, field && m.Read(0x2fbf84) % 100 > 10 && m.Read(0x2fbfec) == ~0u && *data.floor());
			const u32 compass = item(Item::Compass, field && data.radar() && !(m.Read(0x2fc110) & 0x1d));
			const u32 party = item(Item::Party, battle && data.complete());
			const u32 turns = item(Item::Turns, battle && data.side());
			const Switch draws[] = {
				// Follow the moon's hidden branch. Slide the location and compass to their hidden positions.
				{clock, 0x1e9bd4, ~0u, 0x10000401, 0x10400401},
				{map, 0x14a590, ~0u, 0x24130140, 0x44130800},
				{compass, 0x14cdb4, ~0u, 0x2413006e, 0x44130800},
				// Party rows, including empty slots. The command menu has its own draws.
				{party, 0x282694, ~0u, 0, 0x0c09eac4},
				{party, 0x2826ac, ~0u, 0, 0x0c09ea90},
				{party, 0x282750, ~0u, 0, 0x0c09e6a2},
				{party, 0x282784, ~0u, 0, 0x0c09e6a2},
				// Skip just the sprite submissions. Their callers advance the Press Turn animations.
				{turns, 0x27c52c, ~0u, 0, 0x0c09e6a2},
				{turns, 0x27c584, ~0u, 0, 0x0c09e6a2},
				{turns, 0x27c628, ~0u, 0, 0x0c09e6a2},
				{turns, 0x27c684, ~0u, 0, 0x0c09e6a2},
				{turns, 0x27c870, ~0u, 0, 0x0c09e74c},
				{turns, 0x27c8d4, ~0u, 0, 0x0c09e74c},
				{turns, 0x27c96c, ~0u, 0, 0x0c09e74c},
				{turns, 0x27ca68, ~0u, 0, 0x0c09e6a2},
				{turns, 0x27cac4, ~0u, 0, 0x0c09e6a2},
				{turns, 0x27cb6c, ~0u, 0, 0x0c09e6a2},
				{turns, 0x27cbd4, ~0u, 0, 0x0c09e6a2},
				{turns, 0x27cd0c, ~0u, 0, 0x0c09e7c4},
				{turns, 0x27cd64, ~0u, 0, 0x0c09e7c4},
				{turns, 0x27ce2c, ~0u, 0, 0x0c09e7c4},
				{turns, 0x27ce90, ~0u, 0, 0x0c09e7c4},
				{turns, 0x27d0d8, ~0u, 0, 0x0c09e6a2},
				{turns, 0x27d13c, ~0u, 0, 0x0c09e6a2},
				{turns, 0x27d17c, ~0u, 0, 0x0c09e7c4},
				{turns, 0x27d1bc, ~0u, 0, 0x0c09e7c4},
				{turns, 0x27d2c8, ~0u, 0, 0x0c09e7c4},
				{turns, 0x27d2fc, ~0u, 0, 0x0c09e7c4},
				{turns, 0x27d5b4, ~0u, 0, 0x0c09e6a2},
				{turns, 0x27d610, ~0u, 0, 0x0c09e6a2},
				{turns, 0x27d6b0, ~0u, 0, 0x0c09e7c4},
				{turns, 0x27d6e4, ~0u, 0, 0x0c09e7c4},
				{turns, 0x27d734, ~0u, 0, 0x0c09e7c4},
				{turns, 0x27d76c, ~0u, 0, 0x0c09e7c4},
			};
			return FixedSwitches(m, draws);
		}

		constexpr Texture TEXTURES[] = {
			{"meters", 256, 128, 8, Layout::Local, 0x380100, 0x388100, 0x448bc356, 0x50a0a42e},
			{"icons", 256, 128, 8, Layout::Local, 0x36f900, 0x377900, 0x42bdf258, 0xc1b35968},
			{"turn", 256, 128, 8, Layout::Local, 0x367500, 0x36f500, 0xd6f28043, 0xfbc8e150},
			NocturneFont::LETTERS,
			NocturneFont::DIGITS,
			{"phase", 128, 64, 4, Layout::Local, 0x3a1200, 0x3a2200, 0xee71b153, 0xb63448c3},
			{"full", 128, 64, 8, Layout::Local, 0x39ee00, 0x3a0e00, 0x9b04cab4, 0x642bcf21},
			{"half", 128, 64, 8, Layout::Local, 0x39ca00, 0x39ea00, 0x494e8f02, 0x9b91c071},
			{"orbit", 128, 64, 8, Layout::Local, 0x3a4700, 0x3a6700, 0xa73918b5, 0x0df1a109},
		};
	} // namespace

	constexpr Panel NocturnePanel = {.read = ReadNocturne, .memory = TEXTURES, .switches = Display};
} // namespace GamePanels
