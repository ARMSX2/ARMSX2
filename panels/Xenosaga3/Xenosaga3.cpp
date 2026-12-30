// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Xenosaga Episode III, US first disc. Field party and human battles.

#include "GamePanels/Panel.h"
#include "GamePanels/Xenosaga3Frame.h"

#include <algorithm>
#include <bit>
#include <cstring>

namespace GamePanels
{
	namespace
	{
		constexpr u32 PARTY = 0x3e6b80;
		constexpr u32 TABLES = 0x4cc8c0;
		constexpr u32 SKILLS = 0x4de36c;
		constexpr u32 ACCESSORIES = 0x4dfe74;
		constexpr u32 EXPERIENCE = 0x4e8490;
		constexpr u32 UNITS = 0xac51f0;
		constexpr u32 ENEMIES = 0x4ccd60;

		struct Limits
		{
			u32 health;
			u32 ether;
			u32 discounts = 0;

			bool Apply(const Memory& m, u32 skill)
			{
				if (!skill)
					return true;
				if (skill > 120)
					return false;

				const u32 effect = SKILLS + (skill - 1) * 20;
				const u32 type = m.Read<u16>(effect + 8);
				const u32 mask = m.Read<u16>(effect + 10);
				if (type == 10)
					discounts |= mask;
				if (type != 1)
					return true;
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

		// Action names are offsets from the start of each table. A malformed or
		// unexpected entry should leave out only that action.
		u32 Action(const Memory& m, u32 table, u32 entry, u32 first_name, u32 end, s32* name)
		{
			const u32 address = table + m.Read<u16>(entry);
			const u32 cost = m.Read<u8>(entry + 0x12);
			if (!cost || cost > 127 || address < first_name || address >= end || end > m.bytes.size())
				return 0;
			for (u32 i = 0; i <= 20 && address + i < end; i++)
			{
				const u8 c = m.Read<u8>(address + i);
				if (!c && i)
				{
					std::memcpy(name, m.bytes.data() + address, i);
					return cost;
				}
				if (c < 32 || c > 126)
					break;
			}
			return 0;
		}

		void ReadActions(const Memory& m, Xenosaga3Frame data, u32 id, u32 growth, u32 discounts)
		{
			constexpr u32 spells = 0x4d7a2c, specials = 0x4db728;
			// Prefer the basic HP heal, then the basic Break heal if learned instead.
			const u32 learned = m.Read<u16>(growth + 0x22);
			if (m.Read(TABLES + 0x20) == spells - TABLES && (learned & 0x201))
			{
				const u32 entry = spells + ((learned & 1) ? 0 : 9 * 32);
				const u32 cost = Action(m, spells, entry, spells + 88 * 32, 0x4d94b0, data.healing());
				if (cost)
					data.setEtherCost((discounts & 2) ? 1 : (discounts & 1) ? cost / 2 : cost);
			}
			if (m.Read(TABLES + 0x28) != specials - TABLES)
				return;
			// Special attacks are listed by ID, regardless of the order they were learned in.
			const u32 mask = m.Read<u16>(0xab7aae + 2 * id);
			u32 first = 55;
			for (u32 j = 0; j < 4; j++)
			{
				const u32 move = m.Read<u16>(growth + 0x48 + j * 2);
				if (move && move < first && (m.Read<u16>(specials + 40 * (move - 1) + 0x24) & mask))
					first = move;
			}
			if (first <= 54)
			{
				const u32 entry = specials + 40 * (first - 1);
				const u32 cost = Action(m, specials, entry, specials + 54 * 40, 0x4dc6e8, data.special());
				if (cost)
				{
					data.setBoostCost(cost);
					data.setElement(m.Read<u8>(entry + 12));
				}
			}
		}

		bool ReadMember(const Memory& m, Xenosaga3Frame data, u32 index, u32 id)
		{
			const u32 character = 0x4cac00 + (id - 1) * 0xe8;
			const u32 growth = 0x4cbc50 + (id - 1) * 0x58;
			if (m.Read<u16>(character + 0x3e) != id || !ReadName(m, data, index, id))
				return false;

			const u32 level = m.Read<u8>(character + 0x14);
			u32 stats = character;
			Limits most{m.Read(character), m.Read<u16>(character + 4)};
			if (!most.IncludeBonuses(m, character, growth))
				return false;
			bool actions = index == static_cast<u32>(data.leader());
			if (data.inFight())
			{
				// Battle uses private copies with equipment bonuses already applied.
				const u32 unit = m.Object(UNITS + 4 * index);
				if (!unit || !(stats = m.Object(unit + 0x2b0)) || m.Read<u16>(stats + 0x3e) != id)
					return false;
				most.health = m.Read(stats);
				most.ether = m.Read<u16>(stats + 4);
				const u32 strain = m.Read<u16>(stats + 0x80);
				const u32 breaking = m.Read<u16>(stats + 0xe);
				if (breaking && breaking <= 9999 && strain <= breaking)
				{
					data.setStrain(index, strain);
					data.setBreaking(index, breaking);
				}
				actions = unit == m.Object(0xabccf4);
				if (actions)
					data.setActor(index + 1);
			}
			const u32 health = m.Read(stats + 0x38);
			const u32 ether = m.Read<u16>(stats + 0x3c);
			if (!level || level > 99 || !most.health || most.health > 9999 || most.ether > 999 ||
				health > most.health || ether > most.ether)
				return false;

			if (actions)
				ReadActions(m, data, id, growth, most.discounts);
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

		u32 EnemyIcon(const Memory& m, u32 id)
		{
			if (id < 18 || id >= 187 || m.Read(TABLES + 12) != ENEMIES - TABLES)
				return 0;
			const u32 kind = m.Read<u16>(ENEMIES + 56 * (id - 18) + 0x1a) & 3;
			constexpr u8 icons[] = {4, 6, 5, 0};
			return icons[kind];
		}

		void ReadTarget(const Memory& m, Xenosaga3Frame data)
		{
			// Use the game's target window only in its full data mode. Its contents persist
			// after the cursor disappears. Never send the enemy's numerical stats.
			if (!(m.Read(0x5c21b0) & 0x1000) || m.Read(0x5c5940) != 1 || m.Read<u8>(0x5c5970) != 3)
				return;
			const u32 target = m.Object(0xabccfc);
			const u32 record = target ? m.Object(target + 0x2b0) : 0;
			const u32 id = m.Read(0x5c4db4);
			const u32 icon = EnemyIcon(m, id);
			if (!record || !icon || m.Read<u16>(record + 0x3e) != id)
				return;
			const u32 name = m.Read(0x5c4c98);
			if (name < 0x4cf418 || name >= 0x4cfa8c ||
				name != ENEMIES + m.Read<u16>(ENEMIES + 56 * (id - 18) + 0x16))
				return;
			u32 length = 0;
			for (; length < 32 && name + length < 0x4cfa8c; length++)
			{
				const u8 c = m.Read<u8>(name + length);
				if (!c)
					break;
				if (c < 32 || c > 126)
					return;
			}
			const u32 hp = m.Read(0x5c4db8), max_hp = m.Read(0x5c4dbc);
			const u32 bl = m.Read(0x5c4dc8), max_bl = m.Read(0x5c4dcc);
			if (!length || !max_hp || max_hp > 9999999 || hp > max_hp || !max_bl || max_bl > 32767 || bl > max_bl)
				return;
			std::memcpy(data.targetName(), m.bytes.data() + name, length);
			data.setTargetIcon(icon);
			data.setTargetHealth(static_cast<u32>(1000ull * hp / max_hp));
			data.setTargetBreak(1000 * bl / max_bl);
		}

		void ReadBattle(const Memory& m, Xenosaga3Frame data)
		{
			ReadTarget(m, data);
			for (u32 side = 0; side < 2; side++)
			{
				const u32 gauge = 0xabcd10 + 4 * side;
				const u32 max = m.Read<u8>(gauge);
				const u32 stock = m.Read<u8>(gauge + 1);
				const u32 charge = m.Read<u8>(gauge + 2);
				if (max < 3 || max > 9 || stock > max || charge >= 100)
					continue;
				data.setBoostMax(side, max);
				data.setBoost(side, stock);
				data.setCharge(side, charge);
			}

			// Follow the displayed sprite slots. The scheduler can contain hidden entries.
			u32 place = 0;
			for (u32 i = 0; i < 12 && place < Xenosaga3Frame::TURNS; i++)
			{
				const u32 slot = 0x5ebc88 + 0x370 * i;
				const u32 id = m.Read(slot + 12);
				if (m.Read(slot) == 2) // Already acted.
					continue;
				if (m.Read(slot) != 1 || !id)
					break;
				u32 turn = EnemyIcon(m, id);
				if (!turn)
				{
					for (s32 j = 0; j < data.members(); j++)
					{
						if (id == m.Read<u8>(PARTY + 2 + j))
							turn = j + 1;
					}
				}
				if (!turn)
					break;
				data.setTurn(place++, turn);
				if (m.Read(slot + 0x34) == 1)
					data.setTargetTurn(place);
			}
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
			const bool battle = m.Object(UNITS) && m.Object(UNITS + 12);
			data.setInFight(battle);
			const u32 count = battle ? attackers : members;
			data.setMembers(count);
			data.setLeader(leader);
			u32 seen = 0;
			for (u32 i = 0; i < count; i++)
			{
				const u32 id = m.Read<u8>(PARTY + 2 + i);
				if (!id || id > Xenosaga3Frame::PARTY || (seen & (1u << id)) ||
					(i < attackers && m.Read<u16>(0x3e47b6 + i * 2) != id) || !ReadMember(m, data, i, id))
					return false;
				seen |= 1u << id;
			}
			if (battle)
				ReadBattle(m, data);
			return true;
		}

		bool CanMoveTurns(const Memory& m, Frame& f)
		{
			// Only the normal player turn layout. Keep the game in charge of transitions,
			// interrupted turns, extra slots, and any symbol we cannot represent.
			if (m.Read<u8>(0x5ee48c) != 2 || (m.Read(0x5c21b0) & 0x28) != 0x28)
				return false;
			const Xenosaga3View data{f};
			if (!ReadXenosaga3(m, f) || !data.inFight() || !data.actor() || data.actor() != data.turn(0) ||
				!data.boostMax(0) || !data.boostMax(1))
				return false;
			for (u32 i = 0; i < 4; i++)
			{
				if (m.Read(0x5eaec8 + i * 0x370))
					return false;
			}
			u32 place = 0;
			for (u32 i = 0; i < 12; i++)
			{
				const u32 slot = 0x5ebc88 + 0x370 * i;
				const u32 state = m.Read(slot);
				if (!state || state == 2 || state == 5)
					continue;
				if (state != 1 || place >= Xenosaga3Frame::TURNS || !data.turn(place) ||
					(m.Read(slot + 0x34) && data.targetTurn() != place + 1))
					return false;
				place++;
			}
			return true;
		}

		bool CanMoveParty(const Memory& m, Xenosaga3View data)
		{
			// Ordinary command list only. A target, a different highlight or an effect
			// on any character needs the original rows.
			if ((m.Read(0x5c21b0) & ~0x100u) != 0x4eb9 || m.Read(0x5e25b4) ||
				m.Read<u8>(0x5514a1) + 1 != data.actor() || data.members() != Xenosaga3Frame::ATTACKERS)
				return false;
			for (u32 i = 0; i < Xenosaga3Frame::ATTACKERS; i++)
			{
				const u32 row = 0x5c25c0 + 0xcf0 * i;
				if (m.Read(row + 0xcb8) || m.Read(row + 0xcc0) || m.Read<u8>(row + 0xce0) || m.Read<u8>(row + 0xce9) ||
					m.Read(row + 0x124) != m.Read<u8>(PARTY + 2 + i) ||
					m.Read(row + 0x128) != data.health(i) || m.Read(row + 0x130) != data.ether(i) ||
					!data.breaking(i) || m.Read(row + 0x138) != data.strain(i) || m.Read(row + 0x13c) != data.breaking(i) ||
					data.health(i) * 4 <= data.maxHealth(i))
					return false;
			}
			return true;
		}

		std::vector<Switch> Display(const Memory& m)
		{
			// Mask the tests in the human battle renderer, leaving the game's flags intact.
			if (m.Read(0x2ac040) != 0x0c0aec72 || m.Read(0x2ac070) != 0x0c0ab94c || m.Read(0x2abf54) != 0x0c0abcc2 ||
				m.Read(0x2abf90) != 0x0c0abcc2 || m.Read(0x2abfc8) != 0x0c0abcc2)
				return {};
			Frame f{};
			const bool ready = CanMoveTurns(m, f);
			const u32 turns = Bit(Item::Turns) | (ready ? 0 : Bit(Item::Other));
			const u32 party = Bit(Item::Party) | (ready && CanMoveParty(m, Xenosaga3View{f}) ? 0 : Bit(Item::Other));
			const Switch tests[] = {
				{turns, 0x2ac028, ~0u, 0x30420000, 0x30420008},
				{turns, 0x2ac058, ~0u, 0x30420000, 0x30420020},
				{party, 0x2abf3c, ~0u, 0x30420000, 0x30420200},
				{party, 0x2abf78, ~0u, 0x30420000, 0x30420400},
				{party, 0x2abfb0, ~0u, 0x30420000, 0x30420800},
			};
			return FixedSwitches(m, tests);
		}

		// Four portraits per GS page, with a different palette for each pair.
		constexpr Texture MENU[] = {
			{"faces0", 128, 64, 8, Layout::Local, 0x384000, 0x3b4800, 0x4f2a5311, 0x37460aa7},
			{"faces1", 128, 64, 8, Layout::Local, 0x384000, 0x3b4c00, 0x4f2a5311, 0xece0c5c0},
			{"faces2", 128, 64, 8, Layout::Local, 0x386000, 0x3b5800, 0x1ef3cf41, 0x7bf9482f},
			{"faces3", 128, 64, 8, Layout::Local, 0x386000, 0x3b5c00, 0x1ef3cf41, 0x0f2ed9ae},
			{"faces4", 128, 64, 8, Layout::Local, 0x394000, 0x3b6800, 0x6ac3d803, 0x9e4fe24d},
			// Capital letters, figures and party labels share indices but use different palettes.
			{"caps", 256, 64, 8, Layout::Local, 0x380000, 0x3b0800, 0x4e845cd6, 0x6c8aac9c},
			{"lower", 256, 64, 8, Layout::Local, 0x38c000, 0x3bc800, 0x168f0ad5, 0xe6acca69},
			{"figures", 256, 64, 8, Layout::Local, 0x380000, 0x3b0c00, 0x4e845cd6, 0xf3069cb8},
			{"roles", 256, 64, 8, Layout::Local, 0x380000, 0x3b1800, 0x4e845cd6, 0x0a56d824},
			{"icons", 128, 64, 8, Layout::Local, 0x392000, 0x3b3800, 0xf2d6d5bc, 0xc3da921d},
			{"bars", 128, 64, 8, Layout::Local, 0x392000, 0x3b2800, 0xf2d6d5bc, 0x3bee4645},
			{"turns", 256, 64, 8, Layout::Local, 0x3a4000, 0x3b7000, 0xe3c933c8, 0xc47d20fb},
		};
	} // namespace

	constexpr Panel Xenosaga3Panel = {.read = ReadXenosaga3, .memory = MENU, .switches = Display};
} // namespace GamePanels
