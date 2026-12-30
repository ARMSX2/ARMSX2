// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Valkyrie Profile 2: Silmeria. What a saved game holds is in blocks that the program has a table of pointers to. Most
// numbers in them are scrambled, each with a constant of its own.

#include "GamePanels/ValkyrieProfile2Frame.h"
#include "panels/ValkyrieProfile2/Layout.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>

namespace GamePanels
{
	namespace
	{
		struct Program
		{
			u32 blocks, levels, items, stones, worn;
			u32 manager, fight;
			u32 earlier; // the class tables in Japan start 0x100 bytes earlier
			bool japanese;
		};

		constexpr Program US{0x1d3690, 0x35ebb8, 0x35ec08, 0x35ec10, 0x35ec18, 0x48e048, 0x36d880, 0, false};
		constexpr Program JAPAN{0x1d3590, 0x3643b8, 0x364408, 0x364410, 0x364418, 0x1d5908, 0x373080, 0x100, true};

		struct GameMemory : Memory
		{
			const Program& program;
		};

		/// The object that the pointer at `at` leads to when it is of that class, or 0. A class is known by its table of functions.
		u32 ObjectOf(const GameMemory& m, u32 at, u32 kind)
		{
			const u32 object = m.Object(at);
			return object && m.Read(object) == kind - m.program.earlier ? object : 0;
		}

		// ---- A saved game ----

		/// The blocks of a saved game: pointers, and behind them the number of each. The places of the blocks change.
		constexpr u32 BLOCK_COUNT = 16;
		enum Block : u32
		{
			GENERAL = 1,
			PEOPLE = 2,
			PROGRESS = 3,
		};

		u32 BlockOf(const GameMemory& m, Block number)
		{
			for (u32 i = 0; i < BLOCK_COUNT; i++)
			{
				if (m.Read(m.program.blocks + BLOCK_COUNT * 4 + i * 4) == number)
					return m.Object(m.program.blocks + i * 4);
			}
			return 0;
		}

		/// Of the general block: the money, the magic crystals, and the sealstones that the party holds, with another constant for each.
		constexpr u32 MONEY = 0x6c, MONEY_KEY = 0x37ce67a3, CRYSTALS = 0x78, CRYSTALS_SHIFT = 14, CRYSTALS_MASK = 0x1ffff, CRYSTALS_BIAS = 0x49f7;
		constexpr u32 HELD = 0x8e, HELD_COUNT = 4, HELD_KEY = 0x3677, HELD_KEY_STEP = 0x13d;
		constexpr s32 MOST_MONEY = 99999999, MOST_CRYSTALS = 99999;

		/// The first four of the people are the party, in the order square, cross, triangle, circle. All the others are not with it.
		constexpr u32 PERSON_SIZE = 0x140, PERSON_KIND = 0, PERSON_POINTS = 4, PERSON_MOST = 0xc, PERSON_HEALTH = 0x10, PERSON_SEED = 0x1c, PERSON_LEVEL = 0x12e;
		constexpr u32 KIND_KEY = 0x3f97 ^ 0x3b9a, SEED_MASK = 0x7fff, POINTS_KEY = 0x6cdf397e, MOST_KEY = 0x7db9fc97, HEALTH_KEY = 0x1c6f7603, LEVEL_KEY = 0xb9;
		/// A bit for each ailment. One of those that the game has a sign for is beyond the first eight, and goes to the place of the one for
		/// being down, which the health says too.
		constexpr u32 PERSON_ILL = 0x62, ILL_KEY = 0xa9c3, IS_DOWN = 0x20, HIGH_ILL = 0x400;
		constexpr s32 MOST_LEVEL = 99, MOST_HEALTH = 999999;
		/// Those who join in the story have the numbers from 1 on, and all the others the ones from 30 on. Their names are in one list.
		constexpr u32 FIRST_EINHERJAR = 30, EINHERJAR_NAMES = 17;

		/// How many points of experience the next level takes, or 0 behind the last one. Each number has a key that follows from the one before.
		constexpr u32 LEVEL_COUNT = 98, LEVELS_BIAS = 0x3c5c25;

		s32 PointsFor(const GameMemory& m, s32 level)
		{
			const u32 table = m.Object(m.program.levels);
			if (!table || level < 1 || level > static_cast<s32>(LEVEL_COUNT))
				return 0;
			u32 key = 0x163d;
			for (s32 i = 0; i < level; i++)
				key = key * 0x124ba9 + 0x15705;
			return static_cast<s32>((m.Read(table + (level - 1) * 4) ^ key >> 1) - LEVELS_BIAS);
		}

		/// What somebody can do, wears and has learned. The skills count up to LEARNED, with a bit above it for something else.
		constexpr u32 PERSON_ABILITIES = 0x3c, PERSON_WEARS = 0x92, PERSON_SKILLS = 0xa6, WORN_COUNT = 9, SKILLS_KEY = 0x5be, SKILLS_KEY_STEP = 0x13;
		constexpr u32 SKILL_MASK = 0x3ff, WORN_KEY = 0x59c6, WORN_KEY_STEP = 0x99;
		/// Strength, constitution, intelligence, agility and dexterity: three values for each, and the last one is as it is now.
		constexpr std::array<u16, 5> ABILITY_KEYS = {0x5c95, 0x553e, 0x1bac, 0x0b37, 0x3fe7};

		/// Three attacks, four bits for each, and a bit for each that he has. The first of them are in use, as many as the weapon allows.
		/// Each kind of fighter has 16 names for them: those of the story each their own, and the others by what they fight with.
		constexpr u32 PERSON_ATTACKS = 0x60, ATTACKS_KEY = 0xe6c5, PERSON_HAS = 0x12f, HAS_KEY = 0xb6, ATTACK_COUNT = 3, KIND_ATTACKS = 16, OTHERS_ATTACKS = 15;
		/// Those without any have a spell in their place: its number and 1 more.
		constexpr u32 PERSON_SPELL = 0x64, SPELL_KEY = 0x39;
		/// The skills that are in use, a byte for each: the number of the skill and 1 more.
		constexpr u32 PERSON_USES = 0x126, USES_COUNT = 8, USES_KEY = 0xba, USES_KEY_STEP = 7, SKILL_IN_USE = 2000;
		/// The table of all items, and for a thing to wear which one it is there.
		constexpr u32 ITEM_SIZE = 56, ITEM_ATTACKS = 0x2b, ITEM_ATTACKS_SHIFT = 6, WORN_SIZE = 4;

		/// How many attacks somebody's weapon allows.
		u8 AttacksInUse(const GameMemory& m, u32 person)
		{
			const u32 weapon = m.Read<u16>(person + PERSON_WEARS) ^ WORN_KEY;
			if (!weapon)
				return 1;
			const u32 item = m.Read<u16>(m.Object(m.program.worn) + (weapon - 1) * WORN_SIZE);
			return static_cast<u8>(std::max(m.Read<u8>(m.Object(m.program.items) + item * ITEM_SIZE + ITEM_ATTACKS) >> ITEM_ATTACKS_SHIFT, 1));
		}

		/// A row of the picture "outfits". The first has only a number: the one that OutfitStamp gives.
		struct OutfitRow
		{
			float button;
			float abilities[ABILITY_KEYS.size()];
			float worn[WORN_COUNT]; // the numbers of the items, 0 for none
			float skills[VP2_SKILLS]; // how far each skill is learned, of 1000, and SKILL_IN_USE more when he uses it
			float attacks[ATTACK_COUNT]; // the numbers of the attacks in use or that of the spell, and 1 more, 0 for none
		};

		/// Never 0.
		s32 OutfitStamp(Bytes party)
		{
			u32 stamp = 0;
			for (u32 i = 0; i < VP2_PARTY; i++)
			{
				const Bytes person = party.subspan(i * PERSON_SIZE, PERSON_SIZE);
				stamp = Checksum(person.subspan(PERSON_ABILITIES, ABILITY_KEYS.size() * 6), stamp);
				stamp = Checksum(person.subspan(PERSON_WEARS, PERSON_SKILLS + VP2_SKILLS * 2 - PERSON_WEARS), stamp);
				stamp = Checksum(person.subspan(PERSON_ATTACKS, 2), stamp);
				stamp = Checksum(person.subspan(PERSON_SPELL, 1), stamp);
				stamp = Checksum(person.subspan(PERSON_USES, USES_COUNT), stamp);
				stamp = Checksum(person.subspan(PERSON_HAS, 1), stamp);
				stamp = Checksum(person.first(2), stamp);
			}
			return static_cast<s32>(stamp & 0xffffff) | 1;
		}

		/// Who somebody is, or 0. In a fight foes have the same record, and numbers from 1000 on.
		u32 KindOf(const Memory& m, u32 person)
		{
			return m.Read<u16>(person + PERSON_KIND) ^ (m.Read(person + PERSON_SEED) & SEED_MASK) ^ KIND_KEY;
		}

		/// `fighting` is where a fight has its own records of those who are in it, or empty.
		bool ReadParty(const GameMemory& m, u32 people, std::span<const u32> fighting, Frame& f)
		{
			ValkyrieProfile2Frame panel{f};
			for (u32 button = 0; button < VP2_PARTY; button++)
			{
				u32 person = people + button * PERSON_SIZE;
				const u32 kind = KindOf(m, person);
				if (!kind)
					continue;
				const auto same = std::ranges::find_if(fighting, [&](u32 fighter) { return KindOf(m, fighter) == kind; });
				if (same != fighting.end())
					person = *same;
				const u32 name = kind < FIRST_EINHERJAR ? kind : kind - FIRST_EINHERJAR + EINHERJAR_NAMES;
				const s32 level = m.Read<u8>(person + PERSON_LEVEL) ^ LEVEL_KEY;
				const s32 health = static_cast<s32>(m.Read(person + PERSON_HEALTH) ^ HEALTH_KEY), most = static_cast<s32>(m.Read(person + PERSON_MOST) ^ MOST_KEY);
				const s32 points = static_cast<s32>(m.Read(person + PERSON_POINTS) ^ POINTS_KEY);
				if (name >= VP2_PEOPLE || level < 1 || level > MOST_LEVEL || most < 1 || most > MOST_HEALTH || health < 0 || health > most || points < 0)
					return false;
				const u32 index = panel.members()++;
				panel.health(index) = health;
				panel.most(index) = most;
				panel.next(index) = std::max(PointsFor(m, level) - points, 0);
				const u32 all = m.Read<u16>(person + PERSON_ILL) ^ ILL_KEY, ill = (all & 0xff & ~IS_DOWN) | (all & HIGH_ILL ? IS_DOWN : 0);
				panel.setName(index, name);
				panel.setLevel(index, level);
				panel.setButton(index, button);
				panel.setIll(index, ill);
			}
			panel.outfit() = OutfitStamp(m.bytes.subspan(people, VP2_PARTY * PERSON_SIZE));
			return true;
		}

		/// The party's records, and behind them how many attacks each one's weapon allows.
		template <const Program& p>
		bool GatherOutfits(Bytes memory, Buffer& data)
		{
			const GameMemory m{{memory}, p};
			const u32 people = BlockOf(m, PEOPLE);
			if (!people)
				return false;
			data.assign(memory.begin() + people, memory.begin() + people + VP2_PARTY * PERSON_SIZE);
			for (u32 i = 0; i < VP2_PARTY; i++)
				data.push_back(AttacksInUse(m, people + i * PERSON_SIZE));
			return true;
		}

		template <const Program& p>
		bool DrawOutfits(Bytes data, const Publish& publish)
		{
			const auto half = [&](u32 at) { return static_cast<u32>(data[at] | data[at + 1] << 8); };
			std::vector<OutfitRow> rows(1 + VP2_PARTY);
			rows[0].button = static_cast<float>(OutfitStamp(data));
			const u8* allowed = &data[VP2_PARTY * PERSON_SIZE];
			for (u32 i = 0; i < VP2_PARTY; i++)
			{
				const u32 person = i * PERSON_SIZE;
				OutfitRow& row = rows[1 + i];
				row.button = static_cast<float>(i);
				for (u32 k = 0; k < ABILITY_KEYS.size(); k++)
					row.abilities[k] = static_cast<s16>(half(person + PERSON_ABILITIES + k * 6 + 4) ^ ABILITY_KEYS[k]);
				for (u32 k = 0; k < WORN_COUNT; k++)
				{
					const u32 item = half(person + PERSON_WEARS + k * 2) ^ (WORN_KEY + k * WORN_KEY_STEP);
					// The Japanese inventory has 999 entries, including weapons beyond the US names.
					row.worn[k] = item < (p.japanese ? 1000u : VP2_ITEMS) ? static_cast<float>(item) : 0;
				}
				for (u32 k = 0; k < VP2_SKILLS; k++)
					row.skills[k] = static_cast<float>((half(person + PERSON_SKILLS + k * 2) ^ (SKILLS_KEY - k * SKILLS_KEY_STEP)) & SKILL_MASK);
				for (u32 k = 0; k < USES_COUNT; k++)
				{
					const u32 skill = data[person + PERSON_USES + k] ^ (USES_KEY - k * USES_KEY_STEP);
					if (skill && skill <= VP2_SKILLS)
						row.skills[skill - 1] += SKILL_IN_USE;
				}
				const u32 kind = half(person + PERSON_KIND) ^ (half(person + PERSON_SEED) & SEED_MASK) ^ KIND_KEY;
				const u32 fighter = kind < FIRST_EINHERJAR ? kind - 1 : OTHERS_ATTACKS + (kind - FIRST_EINHERJAR) / 10;
				const u32 attacks = half(person + PERSON_ATTACKS) ^ ATTACKS_KEY, has = data[person + PERSON_HAS] ^ HAS_KEY;
				for (u32 k = 0; k < std::min<u32>(allowed[i], ATTACK_COUNT); k++)
				{
					const u32 attack = fighter * KIND_ATTACKS + (attacks >> k * 4 & 15);
					if (has >> k & 1 && attack < VP2_ATTACKS)
						row.attacks[k] = static_cast<float>(attack + 1);
				}
				const u32 spell = data[person + PERSON_SPELL] ^ SPELL_KEY;
				if (!(has & ((1 << ATTACK_COUNT) - 1)) && spell && spell <= VP2_SPELLS)
					row.attacks[0] = static_cast<float>(VP2_ATTACKS + spell);
			}
			return PublishNumbers(publish, "outfits", rows);
		}

		/// What the game knows about each sealstone, from the one with the number 1 on, starting with its two effects.
		constexpr u32 STONE_SIZE = 12, STONE_COUNT = 100;

		/// Puts the effects of a stone behind the ones that are there already.
		void PutEffects(const GameMemory& m, u32 stone, const auto& put, u32& count)
		{
			const u32 table = m.Object(m.program.stones);
			for (u32 i = 0; i < 2 && table && stone && stone <= STONE_COUNT; i++)
			{
				const u32 effect = m.Read<u8>(table + (stone - 1) * STONE_SIZE + i);
				if (!effect || effect >= VP2_EFFECTS)
					continue;
				put(count++, effect);
			}
		}

		// ---- The field ----

		/// Everything of the field hangs on this object, as long as the program's part for it is in memory.
		constexpr u32 MANAGER_CLASS = 0x1614a0, OBJECTS = 4, STAGE = 8, PLAYER = 0x18;
		/// The small map in a corner is there in a dungeon only, also while it is not shown.
		constexpr u32 STAGE_ROOM = 0xac, ROOM_OF_THE_END = 2, STAGE_SCENE = 0x724, STAGE_SMALL_MAP = 0xc8, SMALL_MAP_CLASS = 0x1654f0, SMALL_MAP_LIST = 0x4c0;
		constexpr u32 BODY_NEXT = 8, BODY_IS = 0x18, BODY_PLACE = 0xa0, BODY_SIZE = 0x120, BODY_STATE = 0x2bc, IS_FOE = 0x20, UNSEEN = 0x80004;
		/// The effect of a sealstone that takes the foes off the game's small map.
		constexpr s32 HIDES_FOES = 0x36;

		/// What the player has done: a bit for each room that he has been in, and the sealstones that work on the one where he is.
		constexpr u32 VISITED = 0x694, AROUND = 0x714, AROUND_COUNT = 8, AROUND_SIZE = 8, AROUND_STONE = 4;
		static_assert(HELD_COUNT * 2 <= VP2_HELD && AROUND_COUNT * 2 <= VP2_AROUND, "a stone has two effects");

		/// The map of a dungeon: the list of its rooms, then their exits, then the picture of all rooms side by side.
		constexpr u32 LIST_COUNT = 4, LIST_LAYERS = 6, LIST_BYTES = 8, LIST_PICTURE = 0xc, LIST_ROOMS = 0x10;
		constexpr u32 PICTURE_ALIGN = 0x80, MOST_MAP = 0x40000;
		struct MapRoom
		{
			s16 number;
			s8 exits;
			u8 layer; // in the lower half
			u32 unused, first_exit;
			u16 left, top, right, bottom; // in the picture
			s32 x, y, x2, y2; // what of the room that is, in its own unit
			s32 map_x, map_y; // where its upper left corner is on the whole map
		};
		static_assert(sizeof(MapRoom) == 44);
		struct MapExit
		{
			s32 x, y, unused;
			u8 form, state;
			u16 room; // where it leads to, and its number there
			u32 other;
		};
		static_assert(sizeof(MapExit) == 20);

		/// The object of the game's small map, or 0.
		u32 SmallMap(const GameMemory& m)
		{
			const u32 manager = m.Object(m.program.manager);
			if (m.program.japanese && m.Read(manager) != MANAGER_CLASS - m.program.earlier)
				return 0;
			return ObjectOf(m, m.Object(manager + STAGE) + STAGE_SMALL_MAP, SMALL_MAP_CLASS);
		}

		/// The place of the current map in memory, or 0.
		u32 MapList(const GameMemory& m)
		{
			const u32 map = SmallMap(m), list = map ? m.Object(map + SMALL_MAP_LIST) : 0, count = list ? m.Read<u16>(list + LIST_COUNT) : 0;
			return count && count <= VP2_MAP_ROOMS && m.Read(list + LIST_BYTES) < MOST_MAP && m.Read(list + LIST_PICTURE) < MOST_MAP ? list : 0;
		}

		/// Stands for the map with these rooms, and is never 0.
		s32 Stamp(Bytes rooms)
		{
			return static_cast<s32>(Checksum(rooms) & 0xffffff) | 1;
		}

		/// For each room the area that it belongs to, and whether it is on that area's map at all. And all chests of the game, a number
		/// and a room for each up to a room of -1, with a bit for each that he has opened.
		constexpr u32 ROOMS = 0x482820, ROOM_SIZE = 16, ROOM_AREA = 8, ROOM_FORM = 0xd, CHESTS = 0x482810, CHEST_SIZE = 4, MOST_CHESTS = 1024, OPENED = 0x594;

		void ReadProgress(const Memory& m, u32 progress, u32 room, Frame& f)
		{
			ValkyrieProfile2Frame panel{f};
			const u32 area = m.Read<u16>(ROOMS + room * ROOM_SIZE + ROOM_AREA), chests = m.Object(CHESTS);
			const auto done = [&](u32 bits, u32 number) { return m.Read<u8>(progress + bits + number / 8) >> number % 8 & 1; };
			s32 rooms = 0, entered = 0, all = 0, opened = 0;
			for (u32 i = 0; i < VP2_ROOMS && m.Read(ROOMS + i * ROOM_SIZE); i++)
			{
				if (m.Read<u16>(ROOMS + i * ROOM_SIZE + ROOM_AREA) != area || m.Read<u8>(ROOMS + i * ROOM_SIZE + ROOM_FORM))
					continue;
				rooms++;
				entered += done(VISITED, i);
			}
			for (u32 i = 0; chests && i < MOST_CHESTS; i++)
			{
				const s32 number = m.Read<s16>(chests + i * CHEST_SIZE), place = m.Read<s16>(chests + i * CHEST_SIZE + 2);
				if (place < 0)
					break;
				if (number < 0 || number >= 0x800 || m.Read<u16>(ROOMS + static_cast<u32>(place) * ROOM_SIZE + ROOM_AREA) != area)
					continue;
				all++;
				opened += done(OPENED, static_cast<u32>(number));
			}
			panel.explored() = rooms ? entered * 100 / rooms : 0;
			panel.treasures() = all ? opened * 100 / all : -1;
		}

		/// The foes that the game's small map has. All bodies in the room are in a ring that starts and ends at the manager's list.
		void ReadFoesAround(const GameMemory& m, Frame& f)
		{
			ValkyrieProfile2Frame panel{f};
			for (u32 i = 0; i < VP2_HELD + VP2_AROUND; i++)
			{
				if ((i < VP2_HELD ? panel.heldEffect(i) : panel.areaEffect(i - VP2_HELD)) == HIDES_FOES)
					return;
			}
			const u32 list = m.Object(m.Object(m.program.manager) + OBJECTS);
			u32 body = m.Object(list + BODY_NEXT);
			for (u32 i = 0; i < 96 && body && body != list && panel.nearby() < static_cast<s32>(VP2_BODIES); i++, body = m.Object(body + BODY_NEXT))
			{
				if (!(m.Read(body + BODY_IS) & IS_FOE) || m.Read(body + BODY_STATE) & UNSEEN)
					continue;
				const float x = m.Read<float>(body + BODY_PLACE), y = m.Read<float>(body + BODY_PLACE + 4);
				const float wide = m.Read<float>(body + BODY_SIZE), high = m.Read<float>(body + BODY_SIZE + 4);
				if (!(std::abs(x) < 30000 && std::abs(y) < 30000 && wide > 0 && wide < 2000 && high > 0 && high < 4000))
					continue;
				const u32 index = panel.nearby()++;
				panel.setLeft(index, std::lround(x - wide));
				panel.setFeet(index, std::lround(y));
				panel.setWidth(index, std::lround(wide * 2));
				panel.setHeight(index, std::lround(high));
			}
		}

		void ReadMap(const GameMemory& m, u32 progress, u32 player, Frame& f)
		{
			ValkyrieProfile2Frame panel{f};
			const u32 list = MapList(m);
			if (!list || !player)
				return;
			const u32 count = m.Read<u16>(list + LIST_COUNT);
			const float x = m.Read<float>(player + BODY_PLACE), y = m.Read<float>(player + BODY_PLACE + 4);
			if (!(std::abs(x) < 100000 && std::abs(y) < 100000))
				return;
			panel.mapped() = Stamp(m.bytes.subspan(list + LIST_ROOMS, count * sizeof(MapRoom)));
			panel.east() = static_cast<s32>(std::lround(x));
			panel.north() = static_cast<s32>(std::lround(y));
			ReadFoesAround(m, f);
			for (u32 i = 0; i < count; i++)
			{
				const u32 number = m.Read<u16>(list + LIST_ROOMS + i * sizeof(MapRoom));
				if (number < 0x400 && m.Read<u8>(progress + VISITED + number / 8) >> number % 8 & 1)
					panel.setVisited(i, true);
			}
		}

		bool ReadField(const GameMemory& m, u32 progress, Frame& f)
		{
			ValkyrieProfile2Frame panel{f};
			const u32 manager = m.Object(m.program.manager), stage = m.Object(manager + STAGE), player = m.Object(manager + PLAYER);
			if (m.Read(manager) != MANAGER_CLASS - m.program.earlier || !player || !m.Object(stage + STAGE_SCENE))
				return false;
			const u32 room = m.Read(stage + STAGE_ROOM);
			// The scenes of the story and the title have numbers behind and between the others.
			if (!room || room == ROOM_OF_THE_END || room >= VP2_ROOMS)
				return false;
			// When everybody is down the game is over, and offers to load another one while all of this is still there.
			s32 health = 0;
			for (u32 i = 0; i < VP2_PARTY; i++)
				health += panel.health(i);
			if (!health)
				return false;
			// A dungeon is one also between two rooms, when its map is not there.
			if (m.program.japanese)
			{
				// The room and chest tables belong to the US field program. The map itself comes from the stage.
				panel.explored() = panel.treasures() = -1;
				panel.valkyriePlace() = VP2_FIELD;
			}
			else
				panel.valkyriePlace() = m.Read<u8>(ROOMS + room * ROOM_SIZE + ROOM_FORM) ? VP2_FIELD : VP2_DUNGEON;
			panel.room() = static_cast<s32>(room);
			if (panel.valkyriePlace() == VP2_DUNGEON)
				ReadProgress(m, progress, room, f);
			for (u32 i = 0, count = 0; i < AROUND_COUNT; i++)
				PutEffects(m, m.Read<u16>(progress + AROUND + i * AROUND_SIZE + AROUND_STONE),
					[&](u32 index, u32 effect) { panel.setAreaEffect(index, effect); }, count);
			ReadMap(m, progress, player, f);
			return true;
		}

		// ---- A fight ----

		/// What a fight has together: the points for actions and the heat, both scrambled, and the object that has everything else.
		constexpr u32 LEADER = 0x70, ACTION = 0x22, ACTION_KEY = 0x2839, ACTION_UNIT = 184, HEAT = 0x60, HEAT_KEY = 0x2c167e89, HEAT_UNIT = 2648;
		constexpr u32 FIGHT_MANAGER = 0x68, FIGHT_CLASS_BEFORE = 0x20, FIGHT_CLASS = 0x15bee0, FIGHT_STATE = 0x4c, FIGHT_RUNS = 3;
		/// The list of everybody in it, the party first. Who belongs to it is a scrambled number in his record.
		constexpr u32 FIGHTERS = 0xe8, FIGHTERS_CLASS = 0x16f7a0, FIGHTERS_COUNT = 0x2c, FIGHTERS_LIST = 0x34, MOST_FIGHTERS = 12;
		constexpr u32 FIGHTER_NUMBER = 0x2f8, FIGHTER_RECORD = 0x818, PERSON_SIDE = 0x5a, SIDE_KEY = 0x65, SIDE_MASK = 3, FOE_SIDE = 2;
		/// How far somebody sees, how wide, and how close to him it starts, then where he is and which way he looks.
		constexpr u32 SIGHT = 0xa40, SIGHT_FAR = 8, SIGHT_WIDTH = 0xc, SIGHT_NEAR = 0x10, SIGHT_PLACE = 0x20, SIGHT_WAY = 0x30;
		/// The game's display in a fight. The box with the target hangs on the fight, and the round map on an object for most of it.
		constexpr u32 TARGET_BOX = 0xf8, TARGET_CLASS = 0x1756b0, TARGET = 0x2d4;
		constexpr u32 DISPLAY = 0x150, DISPLAY_CLASS = 0x16f1c0, ROUND_MAP = 0xe8, ROUND_MAP_CLASS = 0x172f60;
		constexpr u32 PARTY_BAR = 0x364, PARTY_BAR_CLASS = 0x16efb0, ITS_PICTURES = 0xf0, FIELD_PICTURE = 2 * 12;
		/// The battlefield, from its middle: all have the same size.
		constexpr float FIELD_ACROSS = 1500, FIELD_DOWN = 2000;
		/// A foe's name has his number less this in the file with the texts.
		constexpr u32 FOE_KINDS = 0x34d, FIRST_FOE_NAME = 0xa5;

		/// The object of a fight, also while it begins or is over, or 0.
		u32 FightOf(const GameMemory& m)
		{
			const u32 fight = m.Object(m.Object(m.program.fight) + FIGHT_MANAGER);
			// The Japanese program keeps the current scene at a fixed address. In a fight it points into
			// the battle data, which also has a second reference to the fight manager.
			if (m.program.japanese)
				return m.Read(m.program.manager) == m.program.fight + 0x10 && m.Read(m.program.fight + 0x28) == fight &&
					ObjectOf(m, fight + DISPLAY, DISPLAY_CLASS) ? fight : 0;
			return m.Read(fight - FIGHT_CLASS_BEFORE) == FIGHT_CLASS ? fight : 0;
		}

		/// How large a picture file is, without its head.
		constexpr u32 FILE_SIZE = 4, FILE_HEAD = 0x10;

		/// A picture file that a part of the display has, or nothing.
		Bytes PartPicture(const GameMemory& m, u32 fight, u32 part, u32 kind, u32 which)
		{
			constexpr u32 LARGEST = 0x20000;
			const u32 object = fight ? ObjectOf(m, ObjectOf(m, fight + DISPLAY, DISPLAY_CLASS) + part, kind) : 0;
			const u32 file = object ? m.Object(m.Object(object + ITS_PICTURES) + which) : 0, size = file ? m.Read(file + FILE_SIZE) + FILE_HEAD : 0;
			return size > FILE_HEAD && size <= LARGEST && m.bytes.size() - file > size ? m.bytes.subspan(file, size) : Bytes{};
		}

		/// The file with the texts for a fight, or nothing.
		Bytes FightTexts(const GameMemory& m)
		{
			constexpr u32 TEXTS = 0x35e170, TEXTS_CLASS = 0x15a1e0, ITS_FILE = 0x94, SIZE = 0x20, LARGEST = 0x40000;
			const u32 texts = ObjectOf(m, TEXTS, TEXTS_CLASS), file = texts ? m.Object(texts + ITS_FILE) : 0, size = file ? m.Read(file + SIZE) : 0;
			return size <= LARGEST && m.bytes.size() - file > size ? m.bytes.subspan(file, size) : Bytes{};
		}

		Bytes FieldFile(const GameMemory& m, u32 fight) { return PartPicture(m, fight, ROUND_MAP, ROUND_MAP_CLASS, FIELD_PICTURE); }

		/// Stands for the picture of a battlefield, and is never 0. A part of it every so often is enough to tell it from the others.
		s32 FieldStamp(Bytes picture)
		{
			constexpr u32 PARTS = 64, PART = 16;
			u32 stamp = 0;
			for (u32 i = 0; i < PARTS; i++)
				stamp = Checksum(picture.subspan(picture.size() / (PARTS + 1) * i, PART), stamp);
			return static_cast<s32>(stamp & 0xffffff) | 1;
		}

		/// Where somebody stands and which way he looks, as two values. The game's map has the far side of the field above. False when it
		/// cannot be.
		bool PutStand(const Memory& m, u32 fighter, s32& position, s32& direction)
		{
			const float x = m.Read<float>(fighter + SIGHT + SIGHT_PLACE) + FIELD_ACROSS, y = FIELD_DOWN - m.Read<float>(fighter + SIGHT + SIGHT_PLACE + 8);
			const float across = m.Read<float>(fighter + SIGHT + SIGHT_WAY), up = m.Read<float>(fighter + SIGHT + SIGHT_WAY + 8);
			if (!(x >= -100 && x <= 2 * FIELD_ACROSS + 100 && y >= -100 && y <= 2 * FIELD_DOWN + 100) || !(std::abs(across) < 1.01f && std::abs(up) < 1.01f))
				return false;
			position = Point(x, y);
			direction = (static_cast<s32>(std::lround(std::atan2(across, up) * 57.29578f)) + 360) % 360;
			return true;
		}

		bool ReadFight(const GameMemory& m, u32 fight, u32 people, Frame& f)
		{
			ValkyrieProfile2Frame panel{f};
			const u32 list = ObjectOf(m, fight + FIGHTERS, FIGHTERS_CLASS), count = std::min(m.Read(list + FIGHTERS_COUNT), MOST_FIGHTERS), all = m.Object(m.program.fight);
			if (!count)
				return false;
			std::array<u32, MOST_FIGHTERS> fighters{}, records{};
			for (u32 i = 0; i < count; i++)
			{
				fighters[i] = m.Object(list + FIGHTERS_LIST + i * 4);
				records[i] = fighters[i] ? m.Object(fighters[i] + FIGHTER_RECORD) : 0;
			}
			const s32 action = (m.Read<u16>(all + ACTION) ^ ACTION_KEY) / static_cast<s32>(ACTION_UNIT);
			const u32 heat = (m.Read(all + HEAT) ^ HEAT_KEY) / HEAT_UNIT;
			if (action > 100 || heat > 1000 || !ReadParty(m, people, records, f))
				return false;
			panel.valkyriePlace() = VP2_FIGHT;
			panel.leading() = -1;
			panel.actionPoints() = action;
			panel.heatLeft() = static_cast<s32>(heat);
			for (s32 i = 0; i < panel.members(); i++)
			{
				// They are in the order of their buttons, as in the game's list.
				if (!fighters[i] || !PutStand(m, fighters[i], panel.stand(i), panel.direction(i)))
					return false;
				if (m.Read(fighters[i] + FIGHTER_NUMBER) == m.Read(all + LEADER))
					panel.leading() = i;
			}

			const u32 target = m.Object(ObjectOf(m, all + TARGET_BOX, TARGET_CLASS) + TARGET);
			for (u32 i = 0; i < count && panel.nearby() < static_cast<s32>(VP2_FOES); i++)
			{
				const u32 record = records[i], kind = KindOf(m, record);
				if (((m.Read<u8>(record + PERSON_SIDE) ^ SIDE_KEY) & SIDE_MASK) != FOE_SIDE)
					continue;
				const u32 health = m.Read(record + PERSON_HEALTH) ^ HEALTH_KEY, most = m.Read(record + PERSON_MOST) ^ MOST_KEY;
				const u32 name = kind - FOE_KINDS - FIRST_FOE_NAME, sight = fighters[i] + SIGHT;
				const float reach = m.Read<float>(sight + SIGHT_FAR), width = m.Read<float>(sight + SIGHT_WIDTH), close = m.Read<float>(sight + SIGHT_NEAR);
				const u32 index = panel.nearby();
				if (!health || health > most || most > 99999999 || !PutStand(m, fighters[i], panel.foeStand(index), panel.foeSight(index)))
					continue;
				if (reach < 8000 && width > 0 && width < 6.3f && close >= 0 && close < reach)
				{
					panel.setAngle(index, std::lround(width * 57.29578f));
					panel.setFarReach(index, std::lround(reach));
					panel.setNearReach(index, std::lround(close));
				}
				panel.setFoeHealth(index, std::max<u64>(u64(health) * 1000 / most, 1));
				panel.setFoeName(index, name < VP2_FOE_NAMES ? name : 0xffff);
				if (fighters[i] == target)
					panel.selected() = panel.nearby();
				panel.nearby()++;
			}
			const Bytes field = FieldFile(m, fight);
			panel.mapped() = field.empty() ? 0 : FieldStamp(field);
			return true;
		}

		template <const Program& p>
		bool ReadValkyrieProfile2(const Memory& memory, Frame& f)
		{
			ValkyrieProfile2Frame panel{f};
			const GameMemory m{memory, p};
			const u32 general = BlockOf(m, GENERAL), people = BlockOf(m, PEOPLE), progress = BlockOf(m, PROGRESS);
			if (!progress)
				return false;
			panel.selected() = -1;
			panel.money() = static_cast<s32>(m.Read(general + MONEY) ^ MONEY_KEY);
			panel.crystals() = static_cast<s32>(m.Read(general + CRYSTALS) >> CRYSTALS_SHIFT & CRYSTALS_MASK) - static_cast<s32>(CRYSTALS_BIAS);
			if (panel.money() < 0 || panel.money() > MOST_MONEY || panel.crystals() < 0 || panel.crystals() > MOST_CRYSTALS)
				return false;
			for (u32 i = 0, count = 0; i < HELD_COUNT; i++)
				PutEffects(m, m.Read<u16>(general + HELD + i * 2) ^ (HELD_KEY - i * HELD_KEY_STEP),
					[&](u32 index, u32 effect) { panel.setHeldEffect(index, effect); }, count);
			if (const u32 fight = FightOf(m); fight && m.Read<u8>(fight + FIGHT_STATE) == FIGHT_RUNS)
				return ReadFight(m, fight, people, f);
			return ReadParty(m, people, {}, f) && ReadField(m, progress, f);
		}

		// ---- The pictures and texts on the disc ----

		/// The game finds its files by sector. They are made of packed parts, each of which says where the next one starts.
		constexpr Extent LETTERS{273037, 34816, 0xa69b7921}, PORTRAITS{1137976, 645120, 0xf7784bdb}, MENU{1138296, 675840, 0x90cdd50b},
			STONES{1263460, 303104, 0xc7426634}, SKILLS{1138711, 24576, 0x1b246e68}, ATTACKS{1138723, 47104, 0x6bbe4658};
		constexpr u32 PART_HEAD = 16, LETTERS_AT = 23184, ROCK_AT = 549648, SKILLS_AT = 18960, ATTACKS_AT = 24464;

		/// Some parts are encrypted before they are unpacked, by this key and by the place of the byte.
		constexpr std::array<u8, 16> KEY = {0x66, 0x66, 0x54, 0x42, 0xb3, 0x79, 0xf0, 0xc7, 0xe7, 0xd5, 0x1e, 0x4b, 0x7b, 0xa4, 0x1c, 0x7d};

		u32 WordIn(Bytes bytes, size_t at) { return at <= bytes.size() && bytes.size() - at >= 4 ? Word(&bytes[at]) : 0; }
		u32 HalfIn(Bytes bytes, size_t at) { return at <= bytes.size() && bytes.size() - at >= 2 ? bytes[at] | bytes[at + 1] << 8 : 0; }

		/// Unpacks the part at `at`: bytes, or in one of the forms pairs of bytes, that are either there or a repetition of what came
		/// before. Nothing when it does not hold together. A checksum has shown that the file is the right one.
		Buffer Unpack(Bytes file, size_t at)
		{
			const u32 form = file[at + 3], packed = WordIn(file, at + 4), full = WordIn(file, at + 8);
			const Bytes behind = file.subspan(at + PART_HEAD);
			if (packed > behind.size())
				return {};
			Buffer from(behind.begin(), behind.begin() + packed);
			if (file[at + 2] == 'E')
			{
				for (u32 i = 0; i < packed; i++)
					from[i] = static_cast<u8>(from[i] - (3 + 3 * i)) ^ KEY[i % KEY.size()];
			}

			Buffer out;
			out.reserve(full);
			const u32 unit = form == 3 ? 2 : 1;
			size_t next = 0;
			while (out.size() < full)
			{
				u32 flags = unit == 2 ? HalfIn(from, next) : next < from.size() ? from[next] : 0;
				next += unit;
				for (u32 i = 0; i < unit * 8 && out.size() < full; i++, flags >>= 1)
				{
					if (next + unit > from.size())
						return {};
					if (flags & 1)
					{
						out.insert(out.end(), from.begin() + next, from.begin() + next + unit);
						next += unit;
						continue;
					}
					if (next + 2 > from.size())
						return {};
					const u32 first = from[next], second = from[next + 1];
					next += 2;
					size_t back, count;
					if (unit == 2)
					{
						const u32 pair = first | second << 8;
						back = (pair & 0xfff) * 2;
						count = ((pair >> 12) + 2) * 2;
					}
					else if (form == 2 && second >> 4 == 15)
					{
						// One value many times.
						const bool longer = !(second & 15);
						if (longer && next >= from.size())
							return {};
						const u8 value = longer ? from[next++] : static_cast<u8>(first);
						out.insert(out.end(), longer ? first + 19 : (second & 15) + 3, value);
						continue;
					}
					else
					{
						back = (second & 15) << 8 | first;
						count = (second >> 4) + 3;
					}
					if (back - 1 >= out.size())
						return {};
					for (; count; count--)
						out.push_back(out[out.size() - back]);
				}
			}
			out.resize(full);
			return out;
		}

		/// Where the parts of a file start.
		std::vector<size_t> PartsOf(Bytes file)
		{
			std::vector<size_t> parts;
			for (size_t at = 0; at + PART_HEAD <= file.size();)
			{
				parts.push_back(at);
				const u32 next = WordIn(file, at + 12);
				if (!next)
					break;
				at += next;
			}
			return parts;
		}

		/// A picture file of the game: a block with its palette, then one with its size, its form and its indices.
		struct Picture
		{
			int width = 0, height = 0, depth = 0;
			bool turned = false; // the indices are arranged for a transfer as 32-bit pixels
			Bytes palette, indices;
		};

		Picture PictureIn(Bytes file)
		{
			constexpr u32 PALETTE_BLOCK = 0x10, BLOCK_SIZE = 0xc, BLOCK_BYTES = 0x10, PALETTE_AT = 0xf0;
			constexpr u32 BYTES = 4, FORM = 0xc, WIDTH = 0xe, HEIGHT = 0xf, SENT_AS = 0xa7, INDICES_AT = 0x100, INDICES_8 = 0x13, INDICES_4 = 0x14;
			Picture picture;
			const size_t block = PALETTE_BLOCK + size_t(WordIn(file, PALETTE_BLOCK + BLOCK_SIZE));
			if (WordIn(file, 0) != 0x00534946 || block > file.size() || file.size() - block < INDICES_AT)
				return picture;
			const u32 form = file[block + FORM], bytes = WordIn(file, block + BYTES), palette = WordIn(file, PALETTE_BLOCK + BLOCK_BYTES);
			const u32 width = file[block + WIDTH], height = file[block + HEIGHT];
			if ((form != INDICES_8 && form != INDICES_4) || width < 4 || width > 9 || height > 9 || bytes > file.size() - block - INDICES_AT ||
				file.size() < PALETTE_BLOCK + PALETTE_AT || palette > file.size() - PALETTE_BLOCK - PALETTE_AT)
				return picture;
			picture.depth = form == INDICES_8 ? 8 : 4;
			picture.width = 1 << width;
			// The game's own height is a power of two, also when there is less than that.
			picture.height = static_cast<int>(std::min<u32>(bytes * 8 / picture.depth / picture.width, 1u << height));
			picture.turned = file[block + SENT_AS] == 0;
			picture.palette = file.subspan(PALETTE_BLOCK + PALETTE_AT, palette);
			picture.indices = file.subspan(block + INDICES_AT, bytes);
			return picture;
		}

		bool PublishPicture(Bytes file, const Publish& publish, const char* name)
		{
			const Picture p = PictureIn(file);
			return p.depth && Decode({name, p.width, p.height, p.depth, Layout::Linear, 0, 0}, p.indices, p.palette, publish);
		}

		/// The game's lettering, as the picture "letters" with LETTER_COLUMNS characters to a row, in the game's own order of them.
		bool PublishLetters(Bytes font, const Publish& publish)
		{
			constexpr u32 LETTER_WIDTH = 32, LETTER_HEIGHT = 28, LETTERS_FROM = 0x30, LETTER_COLUMNS = 16, COUNT = 95;
			constexpr u32 BYTES = LETTER_WIDTH * LETTER_HEIGHT / 2, ROWS = (COUNT + LETTER_COLUMNS - 1) / LETTER_COLUMNS;
			const size_t from = WordIn(font, LETTERS_FROM);
			if (font.size() < from + COUNT * BYTES)
				return false;
			constexpr u32 width = LETTER_COLUMNS * LETTER_WIDTH, height = ROWS * LETTER_HEIGHT;
			std::vector<u32> pixels(width * height);
			for (u32 i = 0; i < COUNT * LETTER_WIDTH * LETTER_HEIGHT; i++)
			{
				const u32 letter = i / (LETTER_WIDTH * LETTER_HEIGHT), x = i % LETTER_WIDTH, y = i / LETTER_WIDTH % LETTER_HEIGHT;
				// Up to the middle level it is the shadow around a letter, which the page has no use for on its dark ground.
				const u32 level = font[from + i / 2] >> (i % 2 * 4) & 15, light = level > 7 ? (level - 7) * 255 / 8 : 0;
				pixels[(letter / LETTER_COLUMNS * LETTER_HEIGHT + y) * width + letter % LETTER_COLUMNS * LETTER_WIDTH + x] = light << 24 | 0xffffff;
			}
			return publish("letters", width, height, -1, pixels);
		}

		/// The faces of everybody who can be in the party, side by side in one picture "faces" with FACE_COLUMNS to a row.
		bool PublishFaces(Bytes file, std::span<const size_t> parts, const Publish& publish)
		{
			constexpr u32 FACE = 128, FACE_COLUMNS = 8;
			const u32 width = FACE_COLUMNS * FACE, height = static_cast<u32>((parts.size() + FACE_COLUMNS - 1) / FACE_COLUMNS) * FACE;
			std::vector<u32> pixels(width * height);
			for (size_t i = 0; i < parts.size(); i++)
			{
				const auto put = [&](const char*, int, int, int, const std::vector<u32>& face) {
					for (u32 y = 0; y < FACE; y++)
						std::copy_n(&face[y * FACE], FACE, &pixels[(i / FACE_COLUMNS * FACE + y) * width + i % FACE_COLUMNS * FACE]);
					return true;
				};
				if (!PublishPicture(Unpack(file, parts[i]), put, "face"))
					return false;
			}
			return publish("faces", width, height, -1, pixels);
		}

		/// A text of the game's as numbers, three characters to each.
		constexpr u32 TEXT_PARTS = 11;
		struct Line
		{
			float numbers[3];
			float text[TEXT_PARTS];
		};

		/// The texts of a file have numbers of their own, in rising order. Only what is an ASCII character becomes part of a line.
		void PutText(Bytes texts, u32 number, Line& line)
		{
			constexpr u32 TABLE = 0x24, BODY = 0x28, COUNT = 0x54, TABLE_BIAS = 4;
			constexpr std::string_view FIRST = "0123456789-+% !\"#$&'()*,./:;<=>?@";
			const u32 table = WordIn(texts, TABLE), body = WordIn(texts, BODY), count = std::min(WordIn(texts, COUNT), 4096u);
			u32 at = 0;
			for (u32 i = 0; i < count && !at; i++)
			{
				if (WordIn(texts, table + size_t(i) * 8) == number)
					at = body + WordIn(texts, table + size_t(i) * 8 + TABLE_BIAS);
			}
			u32 parts[TEXT_PARTS] = {};
			for (u32 i = 0; at && i < TEXT_PARTS * 3 && size_t(at) + i < texts.size() && texts[at + i]; i++)
			{
				const u32 code = texts[at + i] - 1u;
				const char letter = code < FIRST.size() ? FIRST[code] : code < FIRST.size() + 62 ? static_cast<char>('A' + code - FIRST.size()) : '?';
				parts[i / 3] |= static_cast<u8>(letter) << (i % 3 * 8);
			}
			std::copy(std::begin(parts), std::end(parts), line.text);
		}

		std::vector<Line> Lines(Bytes texts, u32 first, u32 count)
		{
			std::vector<Line> lines(count);
			for (u32 i = 0; i < count; i++)
				PutText(texts, first + i, lines[i]);
			return lines;
		}

		/// Everything that the page takes from the disc. The game has most of it in memory only while its menu is open.
		bool PublishPictures(const SectorReader& read, s32, const Publish& publish)
		{
			// The numbers of the texts for the first of each kind.
			constexpr u32 PEOPLE = 0x50, EFFECTS = 0x10d, PLACES = 0x173, ITEMS = 0x61, SKILL_NAMES = 0x1b, ATTACK_NAMES = 0x30d, SPELL_NAMES = 0x584;
			constexpr u32 ITEM_TEXTS = 0, PLATE = 1, FIRST_FACE = 3, FACES = 53, STONE_TEXTS = 1, WORLD = 3, MENU_TEXTS = 16;
			const Buffer letters = Read(read, LETTERS), portraits = Read(read, PORTRAITS), menu = Read(read, MENU), stones = Read(read, STONES),
						 skills = Read(read, SKILLS), attacks = Read(read, ATTACKS);
			if (letters.empty() || portraits.empty() || menu.empty() || stones.empty() || skills.empty() || attacks.empty())
				return false;
			const std::vector<size_t> faces = PartsOf(portraits), signs = PartsOf(stones);
			if (faces.size() < FIRST_FACE + FACES || signs.size() <= WORLD)
				return false;
			const Buffer people = Unpack(menu, MENU_TEXTS), texts = Unpack(stones, signs[STONE_TEXTS]), names = Unpack(attacks, ATTACKS_AT);
			std::vector<Line> moves = Lines(names, ATTACK_NAMES, VP2_ATTACKS);
			const std::vector<Line> spells = Lines(names, SPELL_NAMES, VP2_SPELLS);
			moves.insert(moves.end(), spells.begin(), spells.end());
			return PublishLetters(Unpack(letters, LETTERS_AT), publish) && PublishPicture(Unpack(portraits, faces[PLATE]), publish, "plate") &&
			       PublishPicture(Unpack(menu, ROCK_AT), publish, "rock") && PublishPicture(Unpack(stones, signs[WORLD]), publish, "world") &&
			       PublishFaces(portraits, std::span(faces).subspan(FIRST_FACE, FACES), publish) &&
			       PublishNumbers(publish, "people", Lines(people, PEOPLE, VP2_PEOPLE)) &&
			       PublishNumbers(publish, "effects", Lines(texts, EFFECTS, VP2_EFFECTS)) &&
			       PublishNumbers(publish, "places", Lines(texts, PLACES, VP2_ROOMS)) &&
			       PublishNumbers(publish, "items", Lines(Unpack(portraits, faces[ITEM_TEXTS]), ITEMS, VP2_ITEMS)) &&
			       PublishNumbers(publish, "skills", Lines(Unpack(skills, SKILLS_AT), SKILL_NAMES, VP2_SKILLS)) &&
			       PublishNumbers(publish, "attacks", moves);
		}

		// ---- The map in memory ----

		template <const Program& p>
		bool GatherMap(Bytes memory, Buffer& data)
		{
			const GameMemory m{{memory}, p};
			const u32 list = MapList(m);
			if (!list)
				return BlockOf(m, PEOPLE); // in play there is none in towns and in fights, and Mapped changes when there is one
			const size_t size = size_t(m.Read(list + LIST_BYTES)) + PICTURE_ALIGN + m.Read(list + LIST_PICTURE);
			if (memory.size() - list < size)
				return false;
			data.assign(memory.begin() + list, memory.begin() + list + size);
			return true;
		}

		/// Two pictures in the form of the game's own, "floors" with the insides of the rooms and "walls" with the lines around them,
		/// and the lists "rooms" and "exits". The first row of "rooms" has the number that ReadMap gives for the map and how many
		/// layers it has. Then comes each room: its number and layer, its part of the pictures, that part in the room's own unit,
		/// and its place on the whole map. An exit has the index of its room, its place and its form, and the index of the
		/// room that it leads to with the place where he arrives, or -1.
		bool DrawMap(Bytes data, const Publish& publish)
		{
			if (data.empty())
				return true;
			struct RoomRow
			{
				float number, layer, left, top, right, bottom, x, y, x2, y2, map_x, map_y;
			};
			struct ExitRow
			{
				float room, x, y, form, to, to_x, to_y;
			};
			const u32 count = HalfIn(data, LIST_COUNT);
			if (data.size() < LIST_ROOMS + count * sizeof(MapRoom))
				return false;
			const Bytes list = data.subspan(LIST_ROOMS, count * sizeof(MapRoom));
			std::vector<MapRoom> rooms(count);
			std::memcpy(rooms.data(), list.data(), list.size());
			const auto exit = [&](const MapRoom& room, u32 index) {
				MapExit e{0, 0, 0, 0xff, 0, 0xffff, 0};
				const size_t at = size_t(room.first_exit) + index * sizeof(MapExit);
				if (static_cast<s32>(index) < room.exits && at + sizeof(e) <= data.size())
					std::memcpy(&e, &data[at], sizeof(e));
				return e;
			};

			std::vector<RoomRow> rows(1);
			rows[0].number = static_cast<float>(Stamp(list));
			rows[0].layer = data[LIST_LAYERS];
			std::vector<ExitRow> exits;
			for (u32 i = 0; i < count; i++)
			{
				const MapRoom& r = rooms[i];
				rows.push_back({static_cast<float>(r.number), static_cast<float>(r.layer & 15), static_cast<float>(r.left), static_cast<float>(r.top),
					static_cast<float>(r.right), static_cast<float>(r.bottom), static_cast<float>(r.x), static_cast<float>(r.y),
					static_cast<float>(r.x2), static_cast<float>(r.y2), static_cast<float>(r.map_x), static_cast<float>(r.map_y)});
				for (s32 k = 0; k < r.exits; k++)
				{
					const MapExit e = exit(r, static_cast<u32>(k));
					const auto to = std::ranges::find(rooms, static_cast<s16>(e.room), &MapRoom::number);
					const MapExit back = to != rooms.end() ? exit(*to, e.other & 0xff) : MapExit{};
					exits.push_back({static_cast<float>(i), static_cast<float>(e.x), static_cast<float>(e.y), static_cast<float>(e.form),
						to != rooms.end() ? static_cast<float>(to - rooms.begin()) : -1.0f, static_cast<float>(back.x), static_cast<float>(back.y)});
				}
			}

			const size_t from = (size_t(WordIn(data, LIST_BYTES)) + PICTURE_ALIGN - 1) & ~size_t(PICTURE_ALIGN - 1);
			const Picture p = PictureIn(data.subspan(from));
			const auto split = [&](const char*, int width, int height, int, const std::vector<u32>& pixels) {
				// What is not empty is white inside of a room and grey at its walls.
				std::vector<u32> floors(pixels.size()), walls(pixels.size());
				for (size_t i = 0; i < pixels.size(); i++)
				{
					const u32 light = pixels[i] >> 8 & 0xff, there = pixels[i] >> 24;
					floors[i] = there * light / 255 << 24 | 0xffffff;
					walls[i] = there * (255 - light) / 255 << 24 | 0xffffff;
				}
				return publish("floors", width, height, -1, floors) && publish("walls", width, height, -1, walls);
			};
			return p.depth && PublishNumbers(publish, "exits", exits) &&
			       Decode({"map", p.width, p.height, p.depth, p.turned ? Layout::Upload32 : Layout::Linear, 0, 0}, p.indices, p.palette, split) &&
			       PublishNumbers(publish, "rooms", rows);
		}

		/// The picture of the battlefield, behind it the one with the signs of the party's bar, and at last the texts for the fight.
		/// Nothing outside of fights.
		template <const Program& p>
		bool GatherField(Bytes memory, Buffer& data)
		{
			const GameMemory m{{memory}, p};
			const u32 fight = FightOf(m);
			if (!fight)
				return BlockOf(m, PEOPLE);
			const Bytes field = FieldFile(m, fight), signs = PartPicture(m, fight, PARTY_BAR, PARTY_BAR_CLASS, 0);
			if (field.empty())
				return false;
			data.assign(field.begin(), field.end());
			data.insert(data.end(), signs.begin(), signs.end());
			if constexpr (!p.japanese)
			{
				const Bytes texts = FightTexts(m);
				data.insert(data.end(), texts.begin(), texts.end());
			}
			return true;
		}

		/// The battlefield as the picture "ground", the game's signs for a fight as "signs", the names of the foes as "foes", and the list
		/// "field" with the number that ReadFight gives for the battlefield and the part of its picture that is not empty.
		template <const Program& p>
		bool DrawField(Bytes data, const Publish& publish)
		{
			// The page does not show the battlefield of an earlier fight, so that one can stay.
			if (data.empty())
				return true;
			const auto size = [&](size_t from) { return size_t(WordIn(data, from + FILE_SIZE)) + FILE_HEAD; };
			// Where the signs or the texts are not there, a size does not fit.
			const size_t field = size(0), signs = field + size(field);
			if (p.japanese ? signs != data.size() : signs >= data.size())
				return false;
			struct Row
			{
				float stamp, left, top, right, bottom;
			};
			std::vector<Row> row = {{static_cast<float>(FieldStamp(data.first(field))), 0, 0, 0, 0}};
			const auto put = [&](const char* name, size_t from, size_t to, const Publish& next) {
				const Picture picture = PictureIn(data.subspan(from, to - from));
				return picture.depth && Decode({name, picture.width, picture.height, picture.depth, picture.turned ? Layout::Upload32 : Layout::Linear, 0, 0}, picture.indices, picture.palette, next);
			};
			const auto ground = [&](const char* name, int width, int height, int tile, const std::vector<u32>& pixels) {
				int left = width, top = height, right = 0, bottom = 0;
				for (int i = 0; i < static_cast<int>(pixels.size()); i++)
				{
					if (!(pixels[i] >> 24))
						continue;
					left = std::min(left, i % width);
					right = std::max(right, i % width + 1);
					top = std::min(top, i / width);
					bottom = std::max(bottom, i / width + 1);
				}
				row[0] = {row[0].stamp, static_cast<float>(left), static_cast<float>(top), static_cast<float>(right), static_cast<float>(bottom)};
				return publish(name, width, height, tile, pixels);
			};
			return put("ground", 0, field, ground) && put("signs", field, signs, publish) &&
			       (p.japanese || PublishNumbers(publish, "foes", Lines(data.subspan(signs), FIRST_FOE_NAME, VP2_FOE_NAMES))) &&
			       PublishNumbers(publish, "field", row);
		}

		template <const Program& p>
		constexpr Drawing MAP_DRAWING{GatherMap<p>, DrawMap};
		template <const Program& p>
		constexpr Drawing OUTFIT_DRAWING{GatherOutfits<p>, DrawOutfits<p>};
		template <const Program& p>
		constexpr Drawing FIELD_DRAWING{GatherField<p>, DrawField<p>};

		constexpr Texture Made(const char* name, const Drawing& drawing)
		{
			return {.name = name, .width = 0, .height = 0, .depth = 0, .layout = Layout::Linear, .pixels = 0, .palette = 0, .drawing = &drawing};
		}

		template <const Program& p>
		constexpr Texture TEXTURES[] = {Made("rooms", MAP_DRAWING<p>), Made("outfits", OUTFIT_DRAWING<p>), Made("field", FIELD_DRAWING<p>)};

		// ---- Off the game's own screen ----

		/// The small map: how strongly it is drawn, from 0 to 128, and whether it is there and whether that changes now. The player can put it
		/// away, and then its strength goes to 0 and the game leaves it there. Any other strength stays as it is.
		constexpr u32 SMALL_MAP_STRENGTH = 0x15b0, SMALL_MAP_STATE = 0x15c0;
		constexpr u32 STATE_CHANGES = 4, STATE_SHOWN = 8, FULL_STRENGTH = 0x43000000 /* 128.0 */, NO_STRENGTH = 0x30000000 /* 5e-10 */;

		/// In a fight each part of the display has the number of the group that is drawn at the end, and nothing draws another group than
		/// the first two. The target's box is drawn as strongly as a number in it says, and so is the name in it.
		constexpr u32 PART_GROUP = 0x64, GROUP_BITS = 0xff00, LAST_GROUP = 0x100, NO_GROUP = 0x200, TARGET_STRENGTH = 0x308, FULL = 0x3f800000 /* 1.0 */;
		struct Part
		{
			u32 at, kind; // which pointer of the fight's display object leads to it, and its class
			Item item;
		};
		constexpr Part PARTS[] = {{ROUND_MAP, ROUND_MAP_CLASS, Item::Map}, {PARTY_BAR, PARTY_BAR_CLASS, Item::Health}, {0x36c, 0x175450, Item::Energy}};
		/// These two hang on the fight itself: the health of everybody together while one side attacks, and the heat. The heat and the points
		/// for actions are still there when the fight is over and its results are shown, and have to come back then.
		constexpr Part FIGHT_PARTS[] = {{0x94, 0x1753a0, Item::Health}, {0xfc, 0x174e30, Item::Heat}};

		template <const Program& p>
		std::vector<Switch> ValkyrieProfile2Switches(const Memory& memory)
		{
			const GameMemory m{memory, p};
			std::vector<Switch> switches;
			if (const u32 map = SmallMap(m))
			{
				const u32 strength = m.Read(map + SMALL_MAP_STRENGTH);
				if (m.Read(map + SMALL_MAP_STATE) & STATE_SHOWN && strength && strength <= FULL_STRENGTH)
				{
					switches.push_back({.items = Bit(Item::Map), .address = map + SMALL_MAP_STRENGTH, .bits = 0xffffffff, .hidden = NO_STRENGTH, .shown = FULL_STRENGTH,
						.marked = strength == NO_STRENGTH, .nudges = {{{map + SMALL_MAP_STATE, STATE_CHANGES, 0}}}});
				}
			}
			const u32 fight = FightOf(m), all = m.Object(m.program.fight);
			if (!fight)
				return switches;
			const auto add = [&](u32 from, const Part& part) {
				const u32 object = ObjectOf(m, from + part.at, part.kind), group = object ? m.Read(object + PART_GROUP) & GROUP_BITS : 0;
				if (group == LAST_GROUP || group == NO_GROUP)
				{
					switches.push_back({.items = Bit(part.item), .address = object + PART_GROUP, .bits = GROUP_BITS, .hidden = NO_GROUP, .shown = LAST_GROUP,
						.marked = group == NO_GROUP});
				}
			};
			if (const u32 display = ObjectOf(m, fight + DISPLAY, DISPLAY_CLASS))
			{
				for (const Part& part : PARTS)
					add(display, part);
			}
			for (const Part& part : FIGHT_PARTS)
				add(all, part);
			const u32 box = ObjectOf(m, all + TARGET_BOX, TARGET_CLASS), strength = box ? m.Read(box + TARGET_STRENGTH) : 1;
			if (!strength || strength == FULL)
				switches.push_back({.items = Bit(Item::Foe), .address = box + TARGET_STRENGTH, .bits = 0xffffffff, .hidden = 0, .shown = FULL, .marked = !strength});
			return switches;
		}
	} // namespace

	constinit const Panel ValkyrieProfile2Panel = {
		.read = ReadValkyrieProfile2<US>, .memory = TEXTURES<US>, .disc = PublishPictures, .switches = ValkyrieProfile2Switches<US>};
	constinit const Panel ValkyrieProfile2JapanPanel = {
		.read = ReadValkyrieProfile2<JAPAN>, .memory = TEXTURES<JAPAN>, .switches = ValkyrieProfile2Switches<JAPAN>};
} // namespace GamePanels
