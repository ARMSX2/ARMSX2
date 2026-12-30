// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Xenosaga Episode III, US first disc. The field party in menu order.

#include "GamePanels/Panel.h"
#include "GamePanels/Xenosaga3Frame.h"

#include <algorithm>
#include <bit>

namespace GamePanels
{
	namespace
	{
		constexpr u32 PARTY = 0x3e6b80;
		constexpr u32 TABLES = 0x4cc8c0;
		constexpr u32 SKILLS = 0x4de36c;
		constexpr u32 ACCESSORIES = 0x4dfe74;
		constexpr u32 EXPERIENCE = 0x4e8490;

		struct Limits
		{
			u32 health;
			u32 ether;

			bool Apply(const Memory& m, u32 skill)
			{
				if (!skill)
					return true;
				if (skill > 120)
					return false;

				const u32 effect = SKILLS + (skill - 1) * 20;
				if (m.Read<u16>(effect + 8) != 1)
					return true;
				const u32 mask = m.Read<u16>(effect + 10);
				const u32 amount = m.Read(effect + 12);
				if ((mask & 0x300) && amount > 10000)
					return false;
				if (mask & 0x100)
					health = std::min(health + amount, 9999u);
				if (mask & 0x200)
					ether = std::min(ether + amount, 999u);
				return true;
			}

			// Each of the three accessories carries up to four effects. Learned passive skills
			// use the same table, selected by a bit for each skill from 1 through 119.
			bool IncludeBonuses(const Memory& m, u32 character, u32 growth)
			{
				for (u32 i = 0; i < 3; i++)
				{
					const u32 item = m.Read<u16>(character + 0x52 + 2 * i);
					if (!item)
						continue;
					if (item > 128)
						return false;
					for (u32 j = 0; j < 4; j++)
					{
						if (!Apply(m, m.Read<u8>(ACCESSORIES + 20 * (item - 1) + 16 + j)))
							return false;
					}
				}
				for (u32 i = 0; i < 15; i++)
				{
					u32 bits = m.Read<u8>(growth + 0x38 + i);
					if (i == 14)
						bits &= 0x7f;
					for (; bits; bits &= bits - 1)
					{
						if (!Apply(m, 8 * i + std::countr_zero(bits) + 1))
							return false;
					}
				}
				return true;
			}
		};

		bool ReadName(const Memory& m, Xenosaga3Frame data, u32 index, u32 id)
		{
			u32 address = 0x4cccf0;
			for (u32 n = 1; n <= id; n++)
			{
				for (u32 j = 0; ; j++)
				{
					if (address >= 0x4ccd2b)
						return false;
					const u8 c = m.Read<u8>(address++);
					if (!c && j)
						break;
					if (j >= Xenosaga3Frame::LETTERS || c < 32 || c > 126)
						return false;
					if (n == id)
						data.setLetter(index, j, c);
				}
			}
			return true;
		}

		bool ReadMember(const Memory& m, Xenosaga3Frame data, u32 index, u32 id)
		{
			const u32 character = 0x4cac00 + (id - 1) * 0xe8;
			const u32 growth = 0x4cbc50 + (id - 1) * 0x58;
			if (m.Read<u16>(character + 0x3e) != id || !ReadName(m, data, index, id))
				return false;

			const u32 level = m.Read<u8>(character + 0x14);
			const u32 health = m.Read(character + 0x38);
			const u32 ether = m.Read<u16>(character + 0x3c);
			Limits most{m.Read(character), m.Read<u16>(character + 4)};
			if (!level || level > 99 || !most.health || most.health > 9999 || most.ether > 999 ||
				!most.IncludeBonuses(m, character, growth) || health > most.health || ether > most.ether)
				return false;

			data.setHealth(index, health);
			data.setMaxHealth(index, most.health);
			data.setEther(index, ether);
			data.setMaxEther(index, most.ether);
			data.setLevel(index, level);
			const u32 slot = m.Read<u8>(0x538e00 + id);
			if (m.Read<u8>(0x538e00) == 0xff && slot < Xenosaga3Frame::PARTY)
				data.setPortrait(index, slot + 1);
			const u32 span = m.Read(EXPERIENCE + 4 * (level - 1));
			const u32 remaining = m.Read(growth + 4);
			if (level < 99 && span && span <= 100000 && remaining <= span)
				data.setProgress(index, (span - remaining) * 1000 / span);
			return true;
		}

		bool ReadXenosaga3(const Memory& m, Frame& f)
		{
			// The field overlay's character lookup, the human roster and its tables.
			if (m.Read(0xa98314) != 0x2442ac00 || m.Read<u8>(PARTY + 0x26) ||
				m.Read(TABLES + 0x38) != SKILLS - TABLES || m.Read(TABLES + 0x3c) != ACCESSORIES - TABLES ||
				m.Read(TABLES + 0x60) != EXPERIENCE - TABLES)
				return false;
			const u32 members = m.Read<u8>(PARTY);
			const u32 leader = m.Read<u8>(PARTY + 1);
			const u32 attackers = std::min<u32>(members, Xenosaga3Frame::ATTACKERS);
			if (members > Xenosaga3Frame::PARTY || leader >= attackers || m.Read<u16>(0x3e47b4) != attackers)
				return false;

			Xenosaga3Frame data{f};
			data.setMembers(members);
			data.setLeader(leader);
			u32 seen = 0;
			for (u32 i = 0; i < members; i++)
			{
				const u32 id = m.Read<u8>(PARTY + 2 + i);
				if (!id || id > Xenosaga3Frame::PARTY || (seen & (1u << id)) ||
					(i < attackers && m.Read<u16>(0x3e47b6 + i * 2) != id) || !ReadMember(m, data, i, id))
					return false;
				seen |= 1u << id;
			}
			return true;
		}

		// Four portraits per GS page, with a different palette for each pair.
		constexpr Texture FACES[] = {
			{"faces0", 128, 64, 8, Layout::Local, 0x384000, 0x3b4800, 0x4f2a5311, 0x37460aa7},
			{"faces1", 128, 64, 8, Layout::Local, 0x384000, 0x3b4c00, 0x4f2a5311, 0xece0c5c0},
			{"faces2", 128, 64, 8, Layout::Local, 0x386000, 0x3b5800, 0x1ef3cf41, 0x7bf9482f},
			{"faces3", 128, 64, 8, Layout::Local, 0x386000, 0x3b5c00, 0x1ef3cf41, 0x0f2ed9ae},
			{"faces4", 128, 64, 8, Layout::Local, 0x394000, 0x3b6800, 0x6ac3d803, 0x9e4fe24d},
		};
	} // namespace

	constexpr Panel Xenosaga3Panel = {.read = ReadXenosaga3, .memory = FACES};
} // namespace GamePanels
