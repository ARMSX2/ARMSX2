// SPDX-License-Identifier: GPL-3.0+

// .hack//INFECTION, SLUS-20267. See Toyz/piney_apples, tools/test_fieldui_rs.py
// (US globals, party and menus), tools/test_battle.py (ccChar), tools/battle.py
// (ccCondition), and docs/formats/save.md (ccSaveData). Only the active ccChar
// objects carry live vitals. storeCondition is a snapshot for scene changes.

#include "GamePanels/Panel.h"
#include "GamePanels/DotHackInfectionFrame.h"
#include "panels/DotHackInfection/Map.h"
#include "panels/DotHackInfection/Markers.h"
#include "panels/DotHackInfection/Scenery.h"
#include "panels/DotHackInfection/Skills.h"
#include "panels/DotHackInfection/Target.h"
#include "panels/DotHackInfection/Art.h"

#include <cstring>

namespace GamePanels
{
	namespace
	{
		constexpr u32 PARTY = 0x00730310;
		constexpr u32 PLAYER = 0x00730300;
		constexpr u32 GAME = 0x003789cc;
		constexpr u32 SAVE_DATA = 0x003789d8;
		constexpr u32 MENU = 0x00378c88;

		// The name in ccChar.base can be an unaligned C string. Reject unsupported
		// encodings and unterminated names so the page can fall back to the ID.
		bool ReadName(const Memory& m, u32 address, s32* words, u32 length = 16, bool trim = false)
		{
			if (address < 0x100000 || address > MEMORY_SIZE || length > MEMORY_SIZE - address ||
				address + length > m.bytes.size())
				return false;
			for (u32 n = 0; n < length; n++)
			{
				const u8 c = m.Read<u8>(address + n);
				if (!c)
				{
					while (trim && n && m.Read<u8>(address + n - 1) == ' ')
						n--;
					std::memcpy(words, m.bytes.data() + address, n);
					return n != 0;
				}
				if (c < 0x20 || c > 0x7e)
					return false;
			}
			return false;
		}

		// word_a1, word_b1, word_c1, ..., word_c4. IDs are not row numbers.
		// Cache only the three row addresses, rechecking their IDs every sample.
		u32 AreaWord(const Memory& m, u32 slot, u32 id)
		{
			constexpr u32 starts[] = {0, 29, 57, 85, 110, 135, 161, 183, 207, 230, 254, 280, 305};
			thread_local u32 rows[3]{};
			u32& row = rows[slot];
			if (row && m.Read(row + 4) == id && m.Read(row))
				return m.Read(row);
			for (u32 group = slot; group < 12; group += 3)
				for (u32 j = starts[group]; j < starts[group + 1]; j++)
				{
					const u32 at = 0x00311790 + j * 0x30;
					if (m.Read(at + 4) == id && m.Read(at))
					{
						row = at;
						return m.Read(at);
					}
				}
			return 0;
		}

		// WORLD_MAN::GetFieldAttrb (0x1a3830), one-based in US gtNewStr0
		// order. SimGenerateCode (0x19ed48) narrows each terrain's weather
		// range before copying the resulting pair to WORLD_MAN.
		s32 FieldAttribute(u32 type, u32 weather)
		{
			enum : s32 { Earth = 1, Water, Fire, Wood, Thunder, Darkness };
			if (type > 10 || weather > (type <= 4 ? 3u : type <= 6 ? 5u : 7u))
				return 0;
			if (type <= 3) return Fire;
			if (type == 4) return Wood;
			if (type <= 6) return Water;
			if (type == 7) return Earth;
			if (weather >= 6) return Thunder;
			if (type == 8) return Darkness;
			if (weather < 4) return Wood;
			return type == 9 ? Water : Darkness;
		}

		// WORLD_MAN can already contain the next address while the gate is open.
		// Only publish a full, matching title. See docs/engine/area-words.md.
		void ReadArea(const Memory& m, DotHackInfectionFrame panel, u32 game, s32 area)
		{
			const u32 wm = m.Object(0x00378a7c);
			const u32 server = m.Read(game + 0x1c);
			if (!wm || m.Read<s32>(wm + 8) != area || server > 1)
				return;
			if (area == 0)
			{
				const u32 town = m.Read(game + 0x20);
				if (town != server)
					return;
				const u32 name = m.Read(0x00311734 + 12 * town);
				if (name < 0x353e98 || name >= 0x353ee0 || !ReadName(m, name, panel.areaWord(0)))
					return;
			}
			else
			{
				const u32 ids[] = {m.Read(wm + 0x14c), m.Read(wm + 0x150), m.Read(wm + 0x154)};
				const u32 param = m.Object(wm + 0x158);
				if (!param || ids[0] >= 305 || ids[1] >= 305 || ids[2] >= 305 ||
					m.Read(param + 4) != ids[0] * 1000000 + ids[1] * 1000 + ids[2])
					return;
				s32 words[3][4]{};
				for (u32 i = 0; i < 3; i++)
				{
					const u32 name = AreaWord(m, i, ids[i]);
					if (name < 0x353fb8 || name > 0x354f00 || !ReadName(m, name, words[i], 16, true))
						return;
				}
				for (u32 i = 0; i < 3; i++)
					std::memcpy(panel.areaWord(i), words[i], sizeof(words[i]));

				// GtNewMenuDisp (0x55fd70) uses the analyzed enemy level
				// cached on game. WORDPARAM + 0x20 is only a generation input.
				const s32 level = m.Read<s32>(game + 0x78);
				const u32 type = m.Read(param + 0x0c), weather = m.Read(param + 0x14);
				const s32 attribute = FieldAttribute(type, weather);
				if (level > 0 && level <= 99 && attribute &&
					type == m.Read(wm + 0x10) && weather == m.Read(wm + 0x0c))
				{
					panel.battleLevel() = level;
					panel.attribute() = attribute;
				}
			}
			panel.server() = static_cast<s32>(server + 1);
		}

		bool ReadMember(const Memory& m, DotHackInfectionFrame panel, u32 slot, s32 id, u32 ch)
		{
			const s32 hp = m.Read<s16>(ch + 0x70), sp = m.Read<s16>(ch + 0x72);
			const s32 hp_max = m.Read<s16>(ch + 0x74), sp_max = m.Read<s16>(ch + 0x76);
			if (hp_max < 1 || hp_max > 9999 || hp < 0 || hp > hp_max ||
				sp_max < 1 || sp_max > 999 || sp < 0 || sp > sp_max)
				return false;

			panel.who(slot) = id + 1;
			panel.hp(slot) = hp;
			panel.hpMax(slot) = hp_max;
			panel.sp(slot) = sp;
			panel.spMax(slot) = sp_max;
			for (u32 k = 0; k < 16; k++)
			{
				const s16 value = m.Read<s16>(ch + 8 + k * 2);
				// ConditionIconDisp distinguishes the two speed icons by multiplier.
				if (k == 15 && value > 0)
				{
					const float speed = m.Read<float>(ch + 0x28);
					if (speed > 1.0f) panel.conditions(slot) |= 1 << 15;
					if (speed < 1.0f) panel.conditions(slot) |= 1 << 16;
					continue;
				}
				// dead == 5 is a character getting back up.
				if (value > 0 && !(k == 0 && value == 5))
					panel.conditions(slot) |= 1 << k;
			}
			const u32 base = m.Object(ch);
			if (base && m.Read<s16>(base + 0x0c) == id)
			{
				const s32 level = m.Read<s16>(base + 0x0e);
				if (level >= 1 && level <= 99)
					panel.level(slot) = level;
				ReadName(m, m.Read(base), panel.name(slot));
			}
			return true;
		}

		// StatusMenuDisp (0x5362d0) uses the member's ccCharParam. The four
		// armour IDs precede the weapon ID in RAM. The weapon's table depends
		// on the job. Bounds are the US equipment*Tbl symbol sizes / 0x48.
		void ReadEquipment(const Memory& m, DotHackInfectionFrame panel, u32 slot, u32 param, u32 job)
		{
			static constexpr struct Table
			{
				u32 start;
				u32 count;
			} tables[] = {
				{0x63a8d0, 69}, {0x63bc40, 68}, {0x63cf60, 67}, {0x63e240, 68},
				{0x63f560, 82}, {0x640c70, 77}, {0x642220, 97}, {0x643d70, 75},
				{0x645290, 74}, {0x646760, 76},
			};
			// The generator's text fields only support Points and Crowd, both
			// already full. Keep the labels in a checked block of spare words.
			constexpr u32 count = DotHackInfectionFrame::GEAR_COUNT;
			constexpr u32 words = DotHackInfectionFrame::GEAR_WORDS;
			static_assert(Field::Height + DotHackInfectionFrame::PARTY * count * words == Field::StyleMoves);
			for (u32 kind = 0; kind < count; kind++)
			{
				const Table& table = tables[kind ? kind - 1 : 4 + job];
				const u32 id = m.Read<u16>(param + (kind ? 0xc8 + (kind - 1) * 2 : 0xd0));
				if (id >= table.count) // includes -1 for no item
					continue;
				const u32 name = m.Read(table.start + id * 0x48);
				if (name < 0x6d02e0 || name > 0x6dfde0)
					continue;
				s32* label = &panel.words[Field::Height + (slot * count + kind) * words];
				ReadName(m, name, label, words * 4, true);
			}
		}

		// ccGetCharParam (0x570cc0), LevelDisp (0x523a30), ParameterDisp
		// (0x523e50). A missing or changing optional record never costs vitals.
		void ReadDetails(const Memory& m, DotHackInfectionFrame panel, u32 slot, u32 save)
		{
			if (!panel.who(slot) || !panel.level(slot))
				return;
			const u32 id = static_cast<u32>(panel.who(slot) - 1);
			const u32 ch = m.Object(PARTY + slot * 4);
			const u32 param = save + 0x7488 + id * 0xdc;
			if (!ch || m.Object(ch) != param || m.Object(ch + 4) != param || m.Read<u16>(param + 0x0c) != id)
				return;
			const u32 exp = m.Read<u16>(param + 0x10);
			const u32 gp = m.Read(param + 0x14);
			const u32 job = m.Read<u16>(param + 0xd8);
			if (job < 6)
				ReadEquipment(m, panel, slot, param, job);
			if (exp < 1000 && gp <= 9999999 && job < 6)
			{
				panel.setDetails(slot, true);
				panel.setExp(slot, exp);
				panel.setJob(slot, job);
				(slot == 0 ? panel.gpA() : slot == 1 ? panel.gpB() : panel.gpC()) = static_cast<s32>(gp);
			}

			// Display the signed values as in the US Status screen, including
			// truncation toward zero. Ignore a not-yet-populated ability block.
			s32 stats[16];
			bool populated = false;
			for (u32 i = 0; i < 16; i++)
			{
				const s32 value = m.Read<s16>(param + 0x48 + i * 2);
				if (value < -5119 || value > 5119)
					return;
				stats[i] = value / 10;
				populated |= i < 8 && value != 0;
			}
			if (!populated)
				return;
			panel.setStats(slot, true);
			panel.setAtk(slot, stats[0]);
			panel.setDef(slot, stats[1]);
			panel.setAcc(slot, stats[2]);
			panel.setEva(slot, stats[3]);
			panel.setMagicAtk(slot, stats[4]);
			panel.setMagicDef(slot, stats[5]);
			panel.setMagicAcc(slot, stats[6]);
			panel.setMagicEva(slot, stats[7]);
			panel.setEarth(slot, stats[8]);
			panel.setWater(slot, stats[9]);
			panel.setFire(slot, stats[10]);
			panel.setWood(slot, stats[11]);
			panel.setThunder(slot, stats[12]);
			panel.setDark(slot, stats[13]);
			panel.setMindRes(slot, stats[14]);
			panel.setBodyRes(slot, stats[15]);
		}

		// The US skillTbl symbol spans 304 records. The save's first list is
		// the player's equipment, not an indication of targets or castability.
		void ReadSkills(const Memory& m, u32 save, DotHackInfectionFrame panel)
		{
			constexpr u32 SKILLS = 0x0061f4a0;
			for (u32 i = 0; i < 20; i++)
			{
				const s32 id = m.Read<s16>(save + 0x1ec4 + i * 2);
				if (id < 6 || id >= 304)
					continue;
				const u32 row = SKILLS + static_cast<u32>(id) * 0x38;
				const s32 cost = m.Read<s32>(row + 0x28);
				const u32 name = m.Read(row);
				if (cost < 0 || cost > 999 || name < 0x400800 || name >= 0x700000)
					continue;
				const u32 at = static_cast<u32>(panel.skillCount());
				if (ReadName(m, name, panel.skillName(at), 20))
				{
					panel.setSkillCost(at, cost);
					panel.setSkillId(at, id);
					panel.skillCount()++;
				}
			}
		}

		void ReadSave(const Memory& m, DotHackInfectionFrame panel)
		{
			const u32 save = m.Object(SAVE_DATA);
			const bool available = save && save <= MEMORY_SIZE - 0x8530;
			// Use the player's in-game colour change, independently of their name.
			panel.kiteFace() = available ? (m.Read<u8>(save + 0x6771) ? 0 : 18) : -1;
			if (available)
			{
				ReadSkills(m, save, panel);
				DotHack::ReadHelp(m, panel);
				for (u32 slot = 0; slot < 3; slot++)
					ReadDetails(m, panel, slot, save);
			}
			const s32 infection = available ? m.Read<s16>(save + 0x676e) : -1;
			panel.infection() = infection >= 0 && infection <= 100 ? infection : -1;
			for (u32 i = 0; i < 3; i++)
			{
				const s32 count = available ? m.Read<u8>(save + 0x0cfc + i) : -1;
				panel.cores(i) = count <= 99 ? count : -1;
			}
		}

		bool ReadParty(const Memory& m, u32 player, DotHackInfectionFrame panel)
		{
			const s32 count = m.Read<s32>(PARTY + 0x18);
			if (!player || m.Object(PARTY) != player || count < 1 || count > 3)
				return false;
			u32 used = 0;
			for (u32 slot = 0; slot < 3; slot++)
			{
				const s32 id = m.Read<s32>(PARTY + 0x0c + slot * 4);
				if (slot && id == -1)
					continue;
				const u32 ch = m.Object(PARTY + slot * 4);
				if (!ch || (!slot && id != 0) || id < 0 || id >= 18 || (used & (1u << id)))
					return false;
				for (u32 earlier = 0; earlier < slot; earlier++)
					if (panel.who(earlier) && m.Object(PARTY + earlier * 4) == ch)
						return false;
				if (!ReadMember(m, panel, slot, id, ch))
					return false;
				used |= 1u << id;
				panel.members()++;
			}
			return panel.members() == count;
		}

		// OwnDisplay alone applies this switch, and only while the page requests
		// Party. The status and bgStatus share a word. Leave the latter alone.
		std::vector<Switch> PartySwitches(const Memory& m)
		{
			const u32 menu = m.Object(MENU);
			// ccMenuCtrl is a 16-byte aligned heap allocation, outside the overlays.
			if (m.bytes.size() < MEMORY_SIZE || menu < 0x800000 || (menu & 15))
				return {};
			const u32 address = menu + 0x0c;
			const u32 status = m.Read<u16>(address);
			if (status != 0 && status != 2)
				return {}; // the game is already fading its panels

			const u32 game = m.Object(GAME), wm = m.Object(0x00378a7c);
			const s32 alpha = m.Read<s32>(menu + 0x40);
			const bool neutral = m.Read(0x00520640) == 0x8604000c && m.Read(0x00520a84) == 0x0c148bac &&
				m.Read(0x00520ab8) == 0x0c148a44 && game && wm && m.Read(game) == 5 &&
				m.Read(game + 0x14) <= 2 && m.Read(wm + 8) == m.Read(game + 0x14) && m.Read(game + 0x58) <= 2 &&
				m.Read<s16>(menu + 6) == -1 && m.Read<s16>(menu + 8) == -1 &&
				m.Read<s16>(menu + 0x0a) == 0 && m.Read<s16>(menu + 0x14) == -1 &&
				m.Read<s16>(menu + 0xfe) == 0 && (alpha == 128 || (!status && !alpha));
			if (!neutral)
			{
				if (status)
					return {};
				// A script can independently set the same zero. Retire any old
				// ownership without letting PutBack restore 2 during that script.
				return {{Bit(Item::Other), address, 0xffff, 0, 0, false, MENU}};
			}

			Frame frame{};
			DotHackInfectionFrame party{frame};
			bool safe = ReadParty(m, m.Object(PLAYER), party);
			for (u32 slot = 0; safe && slot < 3; slot++)
				if (party.who(slot) && party.hp(slot) * 5 < party.hpMax(slot))
					safe = false; // retain the native critical-HP warning
			const u32 items = Bit(Item::Party) | (safe ? 0 : Bit(Item::Other));
			// Zero also occurs naturally. Only restore it if OwnDisplay took it off.
			return {{items, address, 0xffff, 0, 2, false, MENU}};
		}

		bool ReadDotHackInfection(const Memory& m, Frame& f)
		{
			f = {};
			if (m.bytes.size() < MEMORY_SIZE)
				return false;
			const u32 game = m.Object(GAME);
			const u32 player = m.Object(PLAYER);
			// ccSetupGameCtrl sets status 5 in The World. The desktop and
			// title overlays can leave plausible old party data behind.
			if (!game || m.Read<s32>(game) != 5)
				return false;
			const s32 area = m.Read<s32>(game + 0x14);
			const s32 battle = m.Read<s32>(game + 0x58);
			DotHackInfectionFrame panel{f};
			if (area < 0 || area > 2 || battle < 0 || battle > 2 || !ReadParty(m, player, panel))
			{
				f = {};
				return false;
			}

			panel.area() = area;
			panel.inFight() = battle == 1; // 2 is the end-of-battle delay.
			ReadSave(m, panel);
			ReadArea(m, panel, game, area);
			DotHack::ReadMap(m, panel, game, player, area);
			if (panel.mapKind() == 2)
				DotHack::ReadMarkers(m, panel, game);
			else if (panel.mapKind() == 1)
				DotHack::ReadScenery(m, panel);
			DotHack::ReadTarget(m, panel, game);
			return true;
		}
	} // namespace

	constexpr Panel DotHackInfectionPanel = {
		.read = ReadDotHackInfection,
		.memory = {},
		.disc = DotHack::DiscArt,
		.switches = PartySwitches,
	};
} // namespace GamePanels
