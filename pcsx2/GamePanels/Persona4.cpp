// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Shin Megami Tensei: Persona 4, the US disc. What a saved game holds is at fixed addresses. What belongs to a place or to a
// fight is found through the program's pointers, most of them to one of its tasks, which have names.

#include "GamePanels/Panel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <string>

namespace GamePanels
{
	namespace
	{
		/// A task of the game starts with its name and has a pointer to its own data.
		constexpr u32 TASK_DATA = 0x38;

		/// The data of the task that a pointer leads to, or 0 without that task.
		u32 TaskData(const Memory& m, u32 pointer, std::string_view name)
		{
			const u32 task = m.Object(pointer);
			return task && m.Text(task, name) ? m.Object(task + TASK_DATA) : 0;
		}

		/// Says which part of the game runs. A fight in a dungeon is a part of the dungeon.
		constexpr u32 OBSERVER = 0x764298, OBSERVER_NOW = 4, IN_FIELD = 9, IN_DUNGEON = 11, ON_TOWN_MAP = 12;

		/// What the game covers its whole screen with between two places. It starts with 0 when there is nothing, and with 3 as long as
		/// nothing else can be seen.
		constexpr u32 COVER = 0x7642bc, COVERED = 3;

		/// The display of the date. What the game shows of it is in SHOWS, and OPEN is 0 while it goes away.
		constexpr u32 DATE = 0x7642cc, DATE_DAY = 4, DATE_TIME = 6, DATE_WEATHER = 8, DATE_SHOWS = 0xc, DATE_OPEN = 0x14;
		constexpr u32 DATE_WORDS = 2;
		constexpr s32 DAYS = 365, TIMES = 6, WEATHERS = 5;
		/// What the game knows about each day, starting with whether it is a holiday. Then its afternoon has another name.
		constexpr u32 CALENDAR = 0x5e3a00, CALENDAR_SIZE = 6;
		constexpr s32 AFTERNOON = 3, DAYTIME = 6;

		/// What belongs to the place that is loaded: tasks, and in a dungeon the cells of the floor.
		constexpr u32 FIELD = 0x7d2510, FIELD_MAP = FIELD + 0x18, FIELD_PLATE = FIELD + 0x30, CELLS = FIELD + 0x54;
		/// The plate with the name of the place, which goes away while the player has the large map open.
		constexpr u32 PLATE_AWAY = 4;

		// ---- The party ----

		/// What the game has about the hero and about each of the others, who have the numbers from 2 on.
		constexpr u32 HERO = 0x7973c4, FRIENDS = 0x796e54, FRIEND_SIZE = 0x88, LAST_FRIEND = 8;
		constexpr u32 UNIT_KIND = 2, UNIT_LEVEL = 6, UNIT_HEALTH = 8, UNIT_SPIRIT = 0xa, UNIT_STATES = 0xc;
		constexpr u32 STATES = 0x1fffff, STRUCK_DOWN = 0x80000;
		constexpr u32 PARTY_SLOTS = 0x79b690;
		/// Weapon, armour and accessory.
		constexpr u32 HERO_WEARS = 0x797574, FRIEND_WEARS = 0x48;

		constexpr u32 PERSONA_KIND = 2, PERSONA_LEVEL = 4, PERSONA_POINTS = 8, PERSONA_SKILLS = 0xc, PERSONA_SIZE = 0x30;
		constexpr u32 STOCK = 0x797f8c, IN_USE = 0x797f88, FRIEND_PERSONA = 0x50;

		constexpr u32 ITEMS = 0x7642a0, ITEM_SIZE = 0x44, ITEM_SKILL = 0x24, ITEM_EFFECT = 0x28;
		/// The most HP and SP for each level: a pair for each number of the party, 11 pairs to a level.
		constexpr u32 GROWTH = 0x5dd844, GROWTH_LEVEL = 44;
		constexpr s32 MOST = 999, MOST_LEVEL = 99;

		u32 Unit(u32 member) { return member == 1 ? HERO : FRIENDS + (member - 2) * FRIEND_SIZE; }

		/// The persona that somebody has now, or 0.
		u32 PersonaOf(const Memory& m, u32 member)
		{
			if (member != 1)
				return Unit(member) + FRIEND_PERSONA;
			const s32 number = m.Read<s16>(IN_USE);
			return number >= 0 && number < static_cast<s32>(P4_STOCK) ? STOCK + number * PERSONA_SIZE : 0;
		}

		/// What makes the most HP and SP of somebody larger or smaller: in percent for a skill, in points for what he wears.
		struct Bonus
		{
			u32 what;
			s32 health, spirit;
		};

		/// The game does not keep the most HP and SP of anybody but works them out from the level, the skills and what he wears.
		s32 Largest(const Memory& m, u32 member, s32 level, bool spirit)
		{
			static constexpr Bonus SKILLS[] = {
				{0x1f0, 10, 0}, {0x1f1, 20, 0}, {0x1f2, 30, 0}, {0x22d, 50, 0}, {0x20c, 100, -50}, {0x20d, -50, 100},
				{0x1f3, 0, 10}, {0x1f4, 0, 20}, {0x1f5, 0, 30}, {0x22e, 0, 50}};
			static constexpr Bonus EFFECTS[] = {
				{0x1a, 10, 0}, {0x1b, 20, 0}, {0x1c, 30, 0}, {0x1d, 40, 0}, {0x1e, 50, 0}, {0x5b, 100, 0},
				{0x1f, 0, 10}, {0x20, 0, 20}, {0x21, 0, 30}, {0x22, 0, 40}, {0x23, 0, 50}, {0x8a, 0, 100}};
			const s32 basis = m.Read<u16>(GROWTH + level * GROWTH_LEVEL + member * 4 + (spirit ? 2 : 0));
			const u32 persona = PersonaOf(m, member), wears = member == 1 ? HERO_WEARS : Unit(member) + FRIEND_WEARS;
			const auto item = [&](u32 place) { return m.Read(ITEMS) + m.Read<u16>(wears + place * 2) * ITEM_SIZE; };
			std::array<u32, P4_SKILLS + 1> skills;
			for (u32 i = 0; i < P4_SKILLS; i++)
				skills[i] = persona ? m.Read<u16>(persona + PERSONA_SKILLS + i * 2) : 0;
			skills[P4_SKILLS] = m.Read<u16>(item(2) + ITEM_SKILL);
			s32 most = basis;
			for (const Bonus& bonus : SKILLS)
			{
				if (std::ranges::find(skills, bonus.what) != skills.end())
					most += basis * (spirit ? bonus.spirit : bonus.health) / 100;
			}
			for (const u32 place : {0, 1})
			{
				for (const Bonus& bonus : EFFECTS)
				{
					if (m.Read<u16>(item(place) + ITEM_EFFECT) == bonus.what)
						most += spirit ? bonus.spirit : bonus.health;
				}
			}
			return std::min(most, MOST);
		}

		/// False when the values cannot be those of one of the party.
		bool ReadMember(const Memory& m, u32 member, s32* values)
		{
			const u32 unit = Unit(member), persona = PersonaOf(m, member);
			const s32 level = member == 1 ? m.Read<u8>(unit + UNIT_LEVEL) : m.Read<u8>(persona + PERSONA_LEVEL);
			const s32 health = m.Read<u16>(unit + UNIT_HEALTH), spirit = m.Read<u16>(unit + UNIT_SPIRIT);
			if (m.Read<u16>(unit + UNIT_KIND) != member || level < 1 || level > MOST_LEVEL || health > MOST || spirit > MOST)
				return false;
			const s32 most_health = Largest(m, member, level, false), most_spirit = Largest(m, member, level, true);
			if (most_health < 1 || most_spirit < 1)
				return false;
			values[P4_HEALTH] = health << 16 | most_health;
			values[P4_SPIRIT] = spirit << 16 | most_spirit;
			values[P4_STATES] = static_cast<s32>((m.Read(unit + UNIT_STATES) & STATES) | member << P4_WHO_SHIFT | u32(level) << P4_LEVEL_SHIFT);
			return true;
		}

		bool ReadParty(const Memory& m, Frame& f)
		{
			std::array<u32, P4_PARTY> members = {1};
			for (u32 i = 1; i < P4_PARTY; i++)
				members[i] = m.Read<u16>(PARTY_SLOTS + (i - 1) * 2);
			for (const u32 member : members)
			{
				if (member > LAST_FRIEND)
					return false;
				if (member && !ReadMember(m, member, &f[Points + f[Members]++ * P4_MEMBER_SIZE]))
					return false;
			}
			return true;
		}

		// ---- The personas ----

		constexpr u32 PERSONAS = 0x7644c4, PERSONA_TABLE_SIZE = 14, PERSONA_ARCANA = 2, PERSONA_BASIS = 3;
		/// The numbers from here on are the personas of the others.
		constexpr u32 OTHERS_PERSONAS = 0xc0;

		/// How many points of experience the game asks for a level.
		s32 PointsFor(s32 level, s32 basis)
		{
			const float each = 3.7f - 0.019f * static_cast<float>(basis);
			const float l = static_cast<float>(level);
			return static_cast<s32>(10.0f + each * (l * (1.4f * l * l)));
		}

		void ReadPersonas(const Memory& m, Frame& f)
		{
			f[Scene] = -1;
			const u32 persona = PersonaOf(m, 1), table = m.Object(PERSONAS);
			if (!table)
				return;
			for (u32 i = 0; i < P4_STOCK; i++)
			{
				const u32 at = STOCK + i * PERSONA_SIZE, kind = m.Read<u16>(at + PERSONA_KIND), level = m.Read<u8>(at + PERSONA_LEVEL);
				if (!(m.Read<u16>(at) & 1) || !kind || kind >= OTHERS_PERSONAS || !level || level > MOST_LEVEL)
					continue;
				f[Points + P4_STOCK_AT + i] = static_cast<s32>(kind | level << 9 | (at == persona ? P4_IN_USE : 0));
				if (at != persona)
					continue;
				f[Scene] = static_cast<s32>(kind);
				f[PersonaLevel] = static_cast<s32>(level);
				const s32 next = PointsFor(level + 1, m.Read<u8>(table + kind * PERSONA_TABLE_SIZE + PERSONA_BASIS));
				f[Missing] = level < MOST_LEVEL ? std::max(next - m.Read<s32>(at + PERSONA_POINTS), 0) : 0;
				for (u32 k = 0; k < P4_SKILLS; k++)
					f[Points + P4_SKILLS_AT + k / 2] |= m.Read<u16>(at + PERSONA_SKILLS + k * 2) << (k % 2 * 16);
			}
		}

		// ---- The map of a dungeon's floor ----

		constexpr u32 DUNGEON = 0x764334, EXPLORED = 0x764658;
		/// For each cell the sides on which it goes on, a bit each for up, left, down and right, and in the next byte the same for doors.
		constexpr u32 CELL_SIZE = 16, CELL_PART = 1, CELL_SHAPE = 4, CELL_WAYS = 0xa, CELL_DOORS = 0xb;
		constexpr u32 UP = 1, LEFT = 2, DOWN = 4, RIGHT = 8;
		/// Two shapes are pieces of two by two cells with one way through them at a slant.
		constexpr u32 SLANT_1 = 7, SLANT_2 = 8;
		/// A single cell with the stairs that he has come by.
		constexpr u32 ENTRANCE = 6;
		/// The first cell of the piece of the floor that has the stairs, its column and then its row.
		constexpr u32 STAIRS = FIELD + 0x46;
		constexpr u32 MAP_PEOPLE = 0xd0, PERSON_PLACE = 0xc;
		/// A bit for each of many things that have happened, or that hold on this floor.
		constexpr u32 FLAGS = 0x79b1cc, SEES_SHADOWS = 0x1012, SEES_CHESTS = 0x1013, SEES_ALL = 0x1416, SEES_NOTHING = 0x1417;
		constexpr u32 PLAYER = 0x7efa00, BODY_AHEAD = 0x20, BODY_PLACE = 0x30;
		constexpr u32 CHESTS = 0x7e80a0, CHEST_SIZE = 0x168, CHEST_OPENED = 8, CHEST_PLACE = 0x150;
		constexpr u32 SHADOWS = 0x7e8c00, SHADOW_SIZE = 0x750, SHADOW_KIND = 0x48, SHADOW_BODY = 0x50, SHADOW_MODEL = 0x54;
		/// A cell is this wide and high, with its middle at whole numbers of them. The map has a shadow only when it is NEAR.
		constexpr float CELL = 1200, NEAR = 2400;

		bool Flag(const Memory& m, u32 number) { return m.Read(FLAGS + number / 32 * 4) >> number % 32 & 1; }

		/// A place on the map, from its upper left corner, in cells.
		struct MapPlace
		{
			float x, z;
			bool Inside() const { return x >= 0 && z >= 0 && x < P4_COLUMNS && z < P4_ROWS; }
			/// In parts of a cell, and never 0.
			u32 Packed() const { return 1 + static_cast<u32>(z * P4_CELL_PARTS) * P4_COLUMNS * P4_CELL_PARTS + static_cast<u32>(x * P4_CELL_PARTS); }
		};

		MapPlace PlaceAt(const Memory& m, u32 at)
		{
			return {m.Read<float>(at) / CELL + 0.5f, m.Read<float>(at + 8) / CELL + 0.5f};
		}

		/// Stands for the cells of the floor, and is never 0. Each visit makes another floor.
		s32 Stamp(const Memory& m)
		{
			u32 stamp = m.Read<u16>(STAIRS);
			for (u32 at = CELLS + CELL_WAYS; at < CELLS + P4_COLUMNS * P4_ROWS * CELL_SIZE; at += CELL_SIZE)
				stamp = stamp * 31 + (m.Read<u16>(at) & 0xf0f);
			return static_cast<s32>((stamp ^ stamp >> 24) & 0xffffff) + 1;
		}

		void ReadMap(const Memory& m, Frame& f)
		{
			const u32 explored = m.Object(EXPLORED), body = m.Object(PLAYER), map = TaskData(m, FIELD_MAP, "YazySMapDraw");
			if (!map || !explored || !body || Flag(m, SEES_NOTHING))
				return;
			const MapPlace player = PlaceAt(m, body + BODY_PLACE);
			const float ahead_x = m.Read<float>(body + BODY_AHEAD), ahead_z = m.Read<float>(body + BODY_AHEAD + 8);
			if (!player.Inside() || !std::isfinite(ahead_x) || !std::isfinite(ahead_z))
				return;
			std::array<u32, P4_ROWS> rows;
			for (u32 z = 0; z < P4_ROWS; z++)
			{
				rows[z] = m.Read<u16>(explored + z * 2);
				f[Points + P4_EXPLORED_AT + z / 2] |= (Flag(m, SEES_ALL) ? 0xffff : rows[z]) << (z % 2 * 16);
			}
			// Who sees all of the floor still does not see what is on it.
			const auto seen = [&](const MapPlace& p) { return p.Inside() && (rows[static_cast<u32>(p.z)] >> static_cast<u32>(p.x) & 1); };
			f[Mapped] = Stamp(m);
			f[East] = static_cast<s32>(player.x * 100);
			f[North] = static_cast<s32>(player.z * -100);
			f[Facing] = static_cast<s32>(std::lround(std::atan2(ahead_x, -ahead_z) * 180 / std::numbers::pi_v<float>));
			for (u32 i = 0, count = 0; i < P4_CHESTS; i++)
			{
				const u32 chest = CHESTS + i * CHEST_SIZE;
				const MapPlace place = PlaceAt(m, chest + CHEST_PLACE);
				if (m.Read(chest) && m.Read(chest + CHEST_OPENED) != 1 && (seen(place) || (place.Inside() && Flag(m, SEES_CHESTS))))
				{
					f[Points + P4_CHESTS_AT + count / 2] |= place.Packed() << (count % 2 * 16);
					count++;
				}
			}
			for (u32 i = 0; i < P4_PEOPLE; i++)
			{
				const u32 person = TaskData(m, map + MAP_PEOPLE + i * 4, "Y_NpcSymbolDraw");
				const MapPlace place = PlaceAt(m, person + PERSON_PLACE);
				if (person && seen(place))
					f[Points + P4_PEOPLE_AT] |= place.Packed() << (i * 16);
			}
			for (u32 i = 0, count = 0; i < P4_SHADOWS; i++)
			{
				const u32 shadow = SHADOWS + i * SHADOW_SIZE, at = m.Object(shadow + SHADOW_BODY);
				if (!m.Read(shadow + SHADOW_KIND) || !m.Read(shadow + SHADOW_MODEL) || !at)
					continue;
				const MapPlace place = PlaceAt(m, at + BODY_PLACE);
				const bool near = std::hypot(place.x - player.x, place.z - player.z) < NEAR / CELL;
				if ((near && seen(place)) || (place.Inside() && Flag(m, SEES_SHADOWS)))
				{
					f[Points + P4_SHADOWS_AT + count / 2] |= place.Packed() << (count % 2 * 16);
					count++;
				}
			}
		}

		// ---- A fight ----

		constexpr u32 FIGHT = 0x76449c, FIGHT_STATE = 0xc, FIGHT_PANEL = 0x800, FIGHT_FOES = 0x180, FIGHT_TURN = 0x29c;
		constexpr u32 TURN_FIGHTER = 0x30;
		constexpr u32 FIGHTER_UNIT = 0xa64, FIGHTER_NEXT = 0xa6c;
		constexpr u32 UNITS = 0x7644b4, UNIT_TABLE_SIZE = 60, UNIT_SECRET = 0x4004, FOE_KINDS = 0x150;
		constexpr u32 AFFINITIES = 0x7644b8, AFFINITY_SIZE = 32, KNOWN = 0x79bcd8;
		constexpr u32 TEACHES = 0x1403, KNOWS_ALL = 0x1408, KNOWS_NONE = 0x1409;

		/// What the game's analysis has for this enemy and element.
		P4Affinity AffinityOf(const Memory& m, u32 kind, u32 element)
		{
			const bool secret = m.Read<u16>(m.Read(UNITS) + kind * UNIT_TABLE_SIZE) & UNIT_SECRET;
			const u32 bit = kind * 8 + element;
			bool known = m.Read(KNOWN + bit / 32 * 4) >> bit % 32 & 1;
			if (!secret && Flag(m, TEACHES))
				known = Flag(m, KNOWS_ALL) || (known && !Flag(m, KNOWS_NONE));
			if (!known)
				return P4Affinity::Unknown;
			const u32 value = m.Read<u16>(m.Read(AFFINITIES) + kind * AFFINITY_SIZE + element * 2) >> 8;
			// In the order in which the game looks at them.
			return value & 8 ? P4Affinity::Weak : value & 1 ? P4Affinity::Null : value & 0x10 ? P4Affinity::Strong :
				   value & 4 ? P4Affinity::Drain : value & 2 ? P4Affinity::Repel : P4Affinity::Usual;
		}

		void ReadFoes(const Memory& m, u32 fight, Frame& f)
		{
			f[Selected] = -1;
			const u32 turn = m.Object(fight + FIGHT_TURN), acting = m.Object(m.Object(turn + TURN_FIGHTER) + FIGHTER_UNIT);
			for (s32 i = 0; turn && i < f[Members]; i++)
			{
				if (acting == Unit(static_cast<u32>(f[Points + i * P4_MEMBER_SIZE + P4_STATES]) >> P4_WHO_SHIFT & 15))
					f[Selected] = i;
			}
			// The game's numbers of the elements in its analysis: the one between wind and light is not in it.
			static constexpr u32 ELEMENTS[P4_ELEMENTS] = {0, 1, 2, 3, 4, 6, 7};
			u32 fighter = m.Object(fight + FIGHT_FOES);
			for (u32 i = 0; fighter && i < 16 && f[Nearby] < static_cast<s32>(P4_FOES); i++, fighter = m.Object(fighter + FIGHTER_NEXT))
			{
				const u32 unit = m.Object(fighter + FIGHTER_UNIT), kind = m.Read<u16>(unit + UNIT_KIND), level = m.Read<u8>(unit + UNIT_LEVEL);
				const u32 states = m.Read(unit + UNIT_STATES);
				if (!unit || !kind || kind >= FOE_KINDS || level > MOST_LEVEL || !m.Read<u16>(unit + UNIT_HEALTH) || states & STRUCK_DOWN)
					continue;
				u32 affinities = 0;
				for (u32 e = 0; e < P4_ELEMENTS; e++)
					affinities |= static_cast<u32>(AffinityOf(m, kind, ELEMENTS[e])) << (e * 3);
				const bool secret = m.Read<u16>(m.Read(UNITS) + kind * UNIT_TABLE_SIZE) & UNIT_SECRET;
				s32* foe = &f[Points + P4_FOES_AT + f[Nearby]++ * P4_FOE_SIZE];
				foe[0] = static_cast<s32>(kind | (secret ? 0 : level) << 9);
				foe[1] = static_cast<s32>(affinities);
				foe[2] = static_cast<s32>(states & STATES);
			}
		}

		// ---- Outside of the dungeons ----

		constexpr u32 VIRTUES = 0x7973f4, VIRTUE_STEPS = 0x8814ac;
		constexpr u32 LINKS = 0x797410, LINK_SIZE = 16, LINK_WHO = 4, LINK_RANK = 6, LINK_TABLE = 0x881480, LINK_ENTRY = 100, LINK_ARCANA = 8;

		void ReadLinks(const Memory& m, Frame& f)
		{
			const u32 steps = m.Object(VIRTUE_STEPS), table = m.Object(LINK_TABLE);
			if (!steps || !table)
				return;
			for (u32 i = 0; i < P4_VIRTUES; i++)
			{
				s32 rank = 1, needed = 0;
				for (; rank < P4_MOST_VIRTUE; rank++)
				{
					needed += m.Read<s16>(steps + 8 + i * 8 + (rank - 1) * 2);
					if (m.Read<s16>(VIRTUES + i * 2) < needed)
						break;
				}
				f[Points + P4_VIRTUES_AT] |= rank << (i * 4);
			}
			for (u32 i = 0, count = 0; i < P4_LINKS; i++)
			{
				const u32 link = LINKS + i * LINK_SIZE, who = m.Read<u16>(link + LINK_WHO), rank = m.Read<u16>(link + LINK_RANK);
				if (!who || who >= std::min(m.Read(table + 4), 64u) || rank > 10)
					continue;
				const u32 arcana = m.Read<u8>(table + 8 + who * LINK_ENTRY + LINK_ARCANA);
				if (!arcana || arcana >= 32)
					continue;
				f[Points + P4_LINKS_AT + count / 2] |= (arcana | rank << 5 | (m.Read(link) & 3) << 9) << (count % 2 * 16);
				count++;
			}
		}

		/// The place that he is in: an area and a number in it. Each area that has names has a list of which one it is for each number.
		constexpr u32 PLACE = 0x762ea0, AREA_LISTS = 0x5f51e0, AREAS = 40, PLACE_NAMES = 0x5f2210, PLACE_NAME = 26;
		/// The floors of all dungeons have one number after the other, and the names are in the same order.
		constexpr u32 DUNGEON_FLOOR = 4, FLOOR_NAMES = 0x5f4090, FLOOR_NAME = 27, FLOORS = 163;

		void ReadPlace(const Memory& m, Frame& f)
		{
			u32 name = 0;
			if (const u32 dungeon = TaskData(m, DUNGEON, "automatic dungeon "))
			{
				const u32 floor = m.Read(dungeon + DUNGEON_FLOOR);
				name = floor < FLOORS ? FLOOR_NAMES + floor * FLOOR_NAME : 0;
			}
			else if (const u32 place = m.Object(PLACE))
			{
				const u32 area = m.Read(place), list = area < AREAS ? m.Object(AREA_LISTS + area * 4) : 0;
				name = list ? PLACE_NAMES + m.Read<u16>(list + m.Read(place + 4) * 2) * PLACE_NAME : 0;
			}
			// Places without a name of their own have a text in Japanese there.
			for (u32 i = 0; name && i < P4_PLACE_SIZE * 4; i++)
			{
				const u8 letter = m.Read<u8>(name + i);
				if (letter < ' ' || letter > '~')
					break;
				f[Points + P4_PLACE_AT + i / 4] |= letter << (i % 4 * 8);
			}
		}

		// ---- All of it ----

		constexpr u32 MONEY = 0x79b68c;

		bool ReadPersona4(const Memory& m, Frame& f)
		{
			const u32 observer = TaskData(m, OBSERVER, "sequence observer"), now = m.Read(observer + OBSERVER_NOW);
			// The plate with the name comes when a place is loaded. On the map of the town, where he chooses the next one, there is none.
			const bool in_place = (now == IN_FIELD || now == IN_DUNGEON) && TaskData(m, FIELD_PLATE, "field 2d panel");
			if (!observer || (!in_place && now != ON_TOWN_MAP))
				return false;
			const u32 cover = m.Object(COVER);
			if (!cover || m.Read(cover) == COVERED)
				return false;
			const u32 fight = m.Object(FIGHT), date = m.Object(DATE);
			if (fight)
			{
				if (!(m.Read(fight + FIGHT_STATE) & FIGHT_PANEL))
					return false;
				f[PersonaPlace] = P4_FIGHT;
			}
			else
			{
				if (!date || !(m.Read(date + DATE_SHOWS) & DATE_WORDS) || !m.Read(date + DATE_OPEN))
					return false;
				f[PersonaPlace] = m.Object(DUNGEON) ? P4_DUNGEON : P4_TOWN;
			}
			if (!ReadParty(m, f))
				return false;

			const s32 day = m.Read<s16>(date + DATE_DAY), time = m.Read<s16>(date + DATE_TIME), weather = m.Read<s16>(date + DATE_WEATHER);
			const bool known = day >= 0 && day < DAYS, holiday = known && m.Read<u8>(CALENDAR + day * CALENDAR_SIZE);
			f[Day] = known ? day | (holiday ? P4_HOLIDAY : 0) : -1;
			f[TimeOfDay] = time < 0 || time >= TIMES ? -1 : holiday && time == AFTERNOON ? DAYTIME : time;
			f[Weather] = f[PersonaPlace] == P4_TOWN && weather >= 0 && weather < WEATHERS ? weather : -1;
			f[Money] = std::clamp(m.Read<s32>(MONEY), 0, 9999999);
			ReadPersonas(m, f);
			ReadPlace(m, f);
			if (f[PersonaPlace] == P4_FIGHT)
				ReadFoes(m, fight, f);
			else if (f[PersonaPlace] == P4_DUNGEON)
				ReadMap(m, f);
			else
				ReadLinks(m, f);
			return true;
		}
		// ---- What the page takes out of memory once ----

		Buffer CopyOf(Bytes memory, u32 at, u32 size)
		{
			return at && at <= memory.size() && size <= memory.size() - at ? Buffer(memory.begin() + at, memory.begin() + at + size) : Buffer();
		}

		/// By the sides on which the piece with this first cell is open.
		P4Slant SlantOf(const Memory& m, u32 cell)
		{
			const auto open = [&](u32 from, u32 side) { return m.Read<u8>(from + CELL_WAYS) & side; };
			return open(cell, LEFT) ? P4Slant::LeftDown : open(cell + P4_COLUMNS * CELL_SIZE, LEFT) ? P4Slant::LeftUp :
				   open(cell, UP) ? P4Slant::UpRight : P4Slant::UpLeft;
		}

		bool GatherCells(Bytes memory, Buffer& data)
		{
			if (!TaskData(Memory{memory}, FIELD_MAP, "YazySMapDraw"))
				return false;
			data.assign(memory.begin() + STAIRS, memory.begin() + CELLS + P4_COLUMNS * P4_ROWS * CELL_SIZE);
			return true;
		}

		/// The first row has the number that ReadMap gives for the floor, and the place of the stairs, which is a corner of cells: the
		/// column, the row, and 0 for both without stairs. Then comes each row of cells: the ways and, from 16 on, the doors on the
		/// right and below. The first cell of a slant has its P4Slant from 256 on, and the ways of all four are 0.
		bool DrawCells(Bytes data, const Publish& publish)
		{
			struct Row
			{
				float cells[P4_COLUMNS];
			};
			// The same addresses as in the game.
			Buffer memory(STAIRS + data.size());
			std::ranges::copy(data, memory.begin() + STAIRS);
			const Memory m{memory};
			std::vector<Row> rows(1 + P4_ROWS);
			rows[0].cells[0] = static_cast<float>(Stamp(m));
			const auto cell = [&](u32 x, u32 z) { return CELLS + (z * P4_COLUMNS + x) * CELL_SIZE; };
			// The stairs are in the middle of a room of two by two cells, somewhere in the piece.
			const u32 left = m.Read<u8>(STAIRS), top = m.Read<u8>(STAIRS + 1);
			for (u32 i = 0; i < 4 && (left || top); i++)
			{
				const u32 x = left + i % 2, z = top + i / 2;
				if (x + 1 >= P4_COLUMNS || z + 1 >= P4_ROWS || m.Read<u8>(cell(x, z) + CELL_PART) >> 4 != 2)
					continue;
				rows[0].cells[1] = static_cast<float>(x + 1);
				rows[0].cells[2] = static_cast<float>(z + 1);
				break;
			}
			for (u32 z = 0; z < P4_ROWS; z++)
			{
				for (u32 x = 0; x < P4_COLUMNS; x++)
				{
					const u32 at = cell(x, z), shape = m.Read<u8>(at + CELL_SHAPE);
					// A piece can have a place for a door where the next one has none, and then there is no door.
					const auto door = [&](u32 to_x, u32 to_z, u32 side, u32 back) {
						return to_x < P4_COLUMNS && to_z < P4_ROWS && m.Read<u8>(at + CELL_DOORS) & side && m.Read<u8>(cell(to_x, to_z) + CELL_DOORS) & back ? side << 4 : 0;
					};
					u32 ways = m.Read<u8>(at + CELL_WAYS) & 15;
					if (shape == SLANT_1 || shape == SLANT_2)
						ways = m.Read<u8>(at + CELL_PART) & 1 ? static_cast<u32>(SlantOf(m, at)) << 8 : 0;
					else if (shape == ENTRANCE)
						ways |= P4_ENTRANCE;
					rows[1 + z].cells[x] = static_cast<float>(ways | door(x + 1, z, RIGHT, LEFT) | door(x, z + 1, DOWN, UP));
				}
			}
			return PublishNumbers(publish, "cells", rows);
		}

		/// The names of the personas, the skills and the enemies are in tables of the game, all of one length in each.
		constexpr u32 NAME_PARTS = 7;
		constexpr u32 PERSONA_NAMES = 0x764530, PERSONA_NAME = 17, PERSONA_COUNT = 256;
		constexpr u32 SKILL_NAMES = 0x764538, SKILL_NAME = 19, SKILL_COUNT = 0x240, SKILLS_TABLE = 0x7644a8, SKILL_SIZE = 40, SKILL_COST = 3;
		constexpr u32 FOE_NAMES = 0x764534, FOE_NAME = 21;

		/// What the page knows about one persona, skill or enemy: numbers, and the name with three characters to each number.
		struct Entry
		{
			float numbers[3];
			float name[NAME_PARTS];
		};

		void PutName(const u8* from, u32 size, Entry& entry)
		{
			u32 parts[NAME_PARTS] = {};
			for (u32 i = 0; i < size && from[i]; i++)
				parts[i / 3] |= (from[i] >= ' ' && from[i] <= '~' ? from[i] : '?') << (i % 3 * 8);
			std::copy(std::begin(parts), std::end(parts), entry.name);
		}

		template <u32 NAMES, u32 NAME, u32 TABLE, u32 SIZE, u32 COUNT>
		bool GatherNames(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			data = CopyOf(memory, m.Read(NAMES), NAME * COUNT);
			const Buffer table = CopyOf(memory, m.Read(TABLE), SIZE * COUNT);
			if (data.empty() || table.empty())
				return false;
			data.insert(data.end(), table.begin(), table.end());
			return true;
		}

		template <u32 NAME, u32 SIZE, u32 COUNT>
		bool DrawNames(Bytes data, const Publish& publish, const char* name, void (*numbers)(const u8* row, float* numbers))
		{
			std::vector<Entry> entries(COUNT);
			for (u32 i = 0; i < COUNT; i++)
			{
				PutName(data.data() + i * NAME, NAME, entries[i]);
				numbers(data.data() + COUNT * NAME + i * SIZE, entries[i].numbers);
			}
			return PublishNumbers(publish, name, entries);
		}

		u16 Half(const u8* p) { return static_cast<u16>(p[0] | p[1] << 8); }

		constexpr Drawing CELLS_DRAWING{GatherCells, DrawCells};
		constexpr Drawing PERSONA_DRAWING{GatherNames<PERSONA_NAMES, PERSONA_NAME, PERSONAS, PERSONA_TABLE_SIZE, PERSONA_COUNT>,
			[](Bytes data, const Publish& publish) {
				// The arcana.
				return DrawNames<PERSONA_NAME, PERSONA_TABLE_SIZE, PERSONA_COUNT>(
					data, publish, "personas", [](const u8* row, float* numbers) { numbers[0] = row[PERSONA_ARCANA]; });
			}};
		constexpr Drawing SKILL_DRAWING{GatherNames<SKILL_NAMES, SKILL_NAME, SKILLS_TABLE, SKILL_SIZE, SKILL_COUNT>,
			[](Bytes data, const Publish& publish) {
				// What it takes, 1 for a part of the HP in percent and 2 for SP, and how much.
				return DrawNames<SKILL_NAME, SKILL_SIZE, SKILL_COUNT>(data, publish, "skills", [](const u8* row, float* numbers) {
					numbers[0] = row[SKILL_COST];
					numbers[1] = Half(row + SKILL_COST + 1);
				});
			}};
		constexpr Drawing FOE_DRAWING{GatherNames<FOE_NAMES, FOE_NAME, UNITS, UNIT_TABLE_SIZE, FOE_KINDS>,
			[](Bytes data, const Publish& publish) {
				// The arcana and the most HP and SP.
				return DrawNames<FOE_NAME, UNIT_TABLE_SIZE, FOE_KINDS>(data, publish, "foes", [](const u8* row, float* numbers) {
					numbers[0] = row[2];
					numbers[1] = Half(row + 4);
					numbers[2] = Half(row + 6);
				});
			}};

		constexpr Texture Made(const char* name, const Drawing& drawing)
		{
			return {.name = name, .width = 0, .height = 0, .depth = 0, .layout = Layout::Linear, .pixels = 0, .palette = 0, .drawing = &drawing};
		}

		// The cells come first: the page asks for that part again.
		constexpr Texture TEXTURES[] = {
			Made("cells", CELLS_DRAWING), Made("personas", PERSONA_DRAWING), Made("skills", SKILL_DRAWING), Made("foes", FOE_DRAWING)};

		// ---- The pictures on the disc ----

		/// Almost all files of the game are in one file, which is the image of a disc behind a header of this many sectors.
		constexpr const char* ARCHIVE = "DATA.CVM";
		constexpr u32 ARCHIVE_HEADER = 3, FILE_MOST = 1 << 20;

		Buffer FileIn(const SectorReader& archive, std::string_view path)
		{
			const DiscFile file = FindFile(archive, path);
			Buffer bytes(file.size <= FILE_MOST ? file.size : 0);
			return file.sector && !bytes.empty() && archive(file.sector, bytes) ? bytes : Buffer();
		}

		/// A picture of the game has a header with its size, its form and its name, then its palette, then its pixels. False when it
		/// has a form that is not among those that the page's pictures have, when it does not end within the file, or when publish
		/// returns false.
		bool PublishPicture(Bytes file, const Publish& publish, const char* name)
		{
			constexpr u32 HEADER = 0x40, WIDTH = 0x12, HEIGHT = 0x14, FORM = 0x16, INDICES_8 = 0x13, INDICES_4 = 0x14;
			if (file.size() < HEADER)
				return false;
			const int width = Half(&file[WIDTH]), height = Half(&file[HEIGHT]), form = file[FORM];
			const int depth = form == INDICES_8 ? 8 : 4;
			if ((form != INDICES_8 && form != INDICES_4) || width < 1 || height < 1 || width > 512 || height > 512)
				return false;
			const u32 palette = 4 << depth, pixels = static_cast<u32>(width * height * depth / 8);
			if (file.size() - HEADER < palette + pixels)
				return false;
			return Decode({name, width, height, depth, Layout::Linear, 0, 0}, file.subspan(HEADER + palette, pixels), file.subspan(HEADER, palette), publish);
		}

		/// The pictures with these names out of a file with many of them.
		bool PublishNamed(Bytes file, const Publish& publish, std::span<const std::array<const char*, 2>> names)
		{
			constexpr u32 STEP = 16, MARK = 8, NAME = 0x24, NAME_SIZE = 28;
			size_t found = 0;
			for (size_t at = 0; at + 0x40 <= file.size(); at += STEP)
			{
				if (std::memcmp(&file[at + MARK], "TMX0", 4))
					continue;
				const char* text = reinterpret_cast<const char*>(&file[at + NAME]);
				const std::string_view here(text, strnlen(text, NAME_SIZE));
				const auto name = std::ranges::find_if(names, [&](const auto& n) { return here == n[0]; });
				if (name == names.end())
					continue;
				if (!PublishPicture(file.subspan(at), publish, (*name)[1]))
					return false;
				found++;
			}
			return found >= names.size();
		}

		/// The game's lettering, as the picture "letters": the characters of ASCII from the space on, LETTER_COLUMNS to a row. They are
		/// packed with one tree for all of them, bit by bit, and come out as squares of LETTER by LETTER pixels with 4 bits each.
		bool PublishLetters(Bytes file, const Publish& publish)
		{
			constexpr u32 COUNT = 0xe, WIDTHS = 0x60, PLACE_SIZE = 4;
			constexpr u32 LETTER = 32, LETTER_BYTES = LETTER * LETTER / 2, LETTER_COLUMNS = 32, LETTERS = 96;
			struct Head
			{
				u32 size, tree, packed, unused, letter, places, places_size, unpacked;
			} head;
			struct Node
			{
				u16 unused, next[2]; // a leaf has 0 and then its value
			};
			const auto word = [&](size_t at) { return at <= file.size() && file.size() - at >= 4 ? Word(&file[at]) : 0; };
			// After the width of each character and an empty table comes one with 4 empty bytes for each of them.
			const size_t from = size_t(WIDTHS) + 8 + word(WIDTHS) + size_t(word(COUNT) & 0xffff) * PLACE_SIZE;
			if (from > file.size() || file.size() - from < sizeof(head))
				return false;
			std::memcpy(&head, &file[from], sizeof(head));
			const size_t left = file.size() - from - sizeof(head);
			if (head.size != sizeof(head) || head.letter != LETTER_BYTES || head.tree > left || head.places_size > left - head.tree ||
				head.packed > left - head.tree - head.places_size)
				return false;
			std::vector<Node> tree(head.tree / sizeof(Node));
			if (tree.empty())
				return false;
			std::memcpy(tree.data(), &file[from + sizeof(head)], tree.size() * sizeof(Node));
			const Bytes packed = file.subspan(from + sizeof(head) + head.tree + head.places_size, head.packed);
			Buffer letters;
			u32 node = 0;
			for (size_t bit = 0; bit < packed.size() * 8 && letters.size() < LETTERS * LETTER_BYTES; bit++)
			{
				node = tree[node].next[packed[bit / 8] >> bit % 8 & 1];
				if (node >= tree.size())
					return false;
				if (!tree[node].next[0])
				{
					letters.push_back(static_cast<u8>(tree[node].next[1]));
					node = 0;
				}
			}
			if (letters.size() < LETTERS * LETTER_BYTES)
				return false;
			constexpr u32 width = LETTER_COLUMNS * LETTER, height = LETTERS / LETTER_COLUMNS * LETTER;
			std::vector<u32> pixels(width * height);
			for (u32 i = 0; i < LETTERS * LETTER * LETTER; i++)
			{
				const u32 letter = i / (LETTER * LETTER), x = i % LETTER, y = i / LETTER % LETTER;
				// The lightest level is a shadow around each letter that would only keep them apart.
				u32 light = letters[i / 2] >> (i % 2 * 4) & 15;
				light = light > 1 ? light : 0;
				pixels[(letter / LETTER_COLUMNS * LETTER + y) * width + letter % LETTER_COLUMNS * LETTER + x] = (light * 17) << 24 | 0xffffff;
			}
			return publish("letters", width, height, -1, pixels);
		}

		/// `scene` is the number of the persona whose picture the page needs, or -1.
		bool PublishPictures(const SectorReader& read, s32 scene, const Publish& publish)
		{
			static constexpr std::array<const char*, 2> MENU[] = {
				{"C_top_01", "words"}, {"C_top_05", "signs"}, {"C_top_06", "titles"}, {"C_top_10", "arcana"}, {"C_top_12", "virtues"},
				{"C_top_22", "star"}, {"fld_01", "days"}, {"fld_03", "times"}, {"fld_04", "ring"}, {"fld_icon_01", "weather0"},
				{"fld_icon_02", "weather1"}, {"fld_icon_03", "weather2"}, {"fld_icon_04", "weather3"}, {"fld_icon_05", "weather4"}};
			static constexpr std::array<const char*, 2> MARKS[] = {{"fld_map_02", "symbols"}, {"fld_map_04", "ground"}};
			// The hero has the number 1 like everywhere. The one with the number 5 is never in a fight and has no face for it.
			static constexpr int FACES[] = {1, 2, 3, 4, 6, 7, 8};
			constexpr int CARDS = 21;
			const DiscFile file = FindFile(read, ARCHIVE);
			const SectorReader archive = [&](u32 sector, std::span<u8> dest) {
				return sector < file.size / 2048 && read(file.sector + ARCHIVE_HEADER + sector, dest);
			};
			const auto path = [](const char* form, int number) {
				char text[64];
				std::snprintf(text, sizeof(text), form, number);
				return std::string(text);
			};
			if (scene > 0 && !PublishPicture(FileIn(archive, path("CARD/PERSONA/I_PRC%03X.TMX", scene)), publish, "persona"))
				return false;
			bool all = PublishNamed(FileIn(archive, "INIT/CAMP.BIN"), publish, MENU) &&
			           PublishNamed(FileIn(archive, "SMAP/FLD_MAP_01.SPR"), publish, MARKS) && PublishLetters(FileIn(archive, "FONT/FONT0.FNT"), publish);
			for (const int who : FACES)
			{
				const std::string inside = path("fld_kao%02x", who), name = "face" + std::to_string(who);
				const std::array<const char*, 2> face[] = {{inside.c_str(), name.c_str()}};
				all = all && PublishNamed(FileIn(archive, path("CAMP/PARTY/FLD_KAO%02X.SPR", who)), publish, face);
			}
			for (int arcana = 1; all && arcana <= CARDS; arcana++)
			{
				const std::string name = "card" + std::to_string(arcana);
				all = PublishPicture(FileIn(archive, path("CAMP/COMMU/CARD/C_CARD%02X.TMX", arcana - 1)), publish, name.c_str());
			}
			return all;
		}

		// ---- Off the game's own screen ----

		/// Data of the date's display: for each of its five parts the place where it starts and the one where it stays.
		constexpr u32 DATE_PARTS = 0x20, DATE_PART_SIZE = 0x30, DATE_PART_COUNT = 5, DATE_HEIGHTS[] = {4, 0xc};
		constexpr u32 FAR_BELOW = 0x447a0000; // 1000.0

		/// The game calls this for every picture to draw a part of its display, and NOTHING is a function that only returns.
		constexpr u32 NOTHING = 0x21b1e0;
		constexpr u32 DUNGEON_PARTY = 0x1c, PARTY_DRAWS = 0xb8, DRAW_PARTY = 0x363540;
		constexpr u32 FIGHT_DISPLAY = 0xdd4, FIGHT_PARTY_DRAWS = 0x824, DRAW_FIGHT_PARTY = 0x2167f0;
		/// Whether the map is to be drawn. The game only ever sets it to 1.
		constexpr u32 MAP_SHOWN = 0x76464c;

		std::vector<Switch> Persona4Switches(const Memory& m)
		{
			std::vector<Switch> switches;
			const auto add = [&](u32 items, u32 address, u32 hidden, u32 shown) {
				const u32 value = m.Read(address);
				if (value == hidden || value == shown)
					switches.push_back({items, address, 0xffffffff, hidden, shown, value == hidden});
			};
			if (const u32 date = m.Object(DATE))
			{
				for (u32 part = 0; part < DATE_PART_COUNT; part++)
				{
					for (const u32 height : DATE_HEIGHTS)
						add(Bit(Item::Clock), date + DATE_PARTS + part * DATE_PART_SIZE + height, FAR_BELOW, 0);
				}
			}
			if (const u32 party = TaskData(m, TaskData(m, DUNGEON, "automatic dungeon ") + DUNGEON_PARTY, "cmpPartyPanelDraw"))
				add(Bit(Item::Party), party + PARTY_DRAWS, NOTHING, DRAW_PARTY);
			if (const u32 display = TaskData(m, m.Object(FIGHT) + FIGHT_DISPLAY, "battle_panel"))
				add(Bit(Item::Party), display + FIGHT_PARTY_DRAWS, NOTHING, DRAW_FIGHT_PARTY);
			// The word is for the small map and for the one that the player can open. That one stays: no page has it for him.
			const u32 plate = TaskData(m, FIELD_PLATE, "field 2d panel");
			if (TaskData(m, FIELD_MAP, "YazySMapDraw"))
				add(Bit(Item::Map) | (m.Read(plate + PLATE_AWAY) ? Bit(Item::Other) : 0), MAP_SHOWN, 0, 1);
			return switches;
		}
	} // namespace

	constinit const Panel PERSONA_4_PANEL{
		.read = ReadPersona4, .memory = TEXTURES, .disc = PublishPictures, .switches = Persona4Switches};
} // namespace GamePanels
