// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Tales of the Abyss, the US disc. What a saved game holds is in one structure, and what the game knows about items, artes,
// recipes and places is in tables that it keeps in memory all the time. The world map and the fights are programs of their own
// that are loaded to the same place, so what belongs to them counts only while the right one is there.

#include "panels/TalesOfTheAbyss/Layout.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <string>

namespace GamePanels
{
	namespace
	{
		/// The part of the program that is loaded now starts with this number.
		constexpr u32 PROGRAM = 0x64b884, FIGHT_PROGRAM = 1, FIELD_PROGRAM = 3;

		/// What is saved. The flags are bits, by their numbers.
		constexpr u32 GAME = 0x5d7808, FLAGS = 0x58, MONEY = 0x3b0, PLAYED = 0x3b4, PLACE = 0x3c4;
		constexpr u32 ITEM_COUNTS = 0x3df, PARTY = 0x661, RECIPES_KNOWN = 0x2110, SATED = 0x2114, RECIPE = 0x2115, COOK = 0x2116;
		constexpr u32 FOES_KNOWN = 0x3d0c4, FOE_KINDS = 0x140, DIARY_PAGES = 0x4e048;
		constexpr u32 SHORT_HAIR = 0x7d5;
		constexpr u32 PLACES = 636; // the ones behind these are the title and the like
		constexpr u32 WORLD = 8000; // from this number on it is the world map
		/// The place that is loaded. While the game loads one, this is not the one that the party is in.
		constexpr u32 PLACE_LOADED = 0x5d7ae0;
		/// What plays a film, or 0 without one.
		constexpr u32 FILM = 0x5d7c34;

		bool Flag(const Memory& m, u32 game, u32 flag)
		{
			return m.Read<u8>(game + FLAGS + flag / 8) >> flag % 8 & 1;
		}

		/// The numbers that the story keeps, 8 bytes each. One is how far it has come, one the place that he is in.
		constexpr u32 NUMBERS = 0x5f4fc0, NUMBER_SIZE = 8, NUMBER_VALUE = 4, STORY = 0x88, WHERE = 0x151;

		s32 Number(const Memory& m, u32 number)
		{
			const u32 numbers = m.Object(NUMBERS);
			return numbers ? m.Read<s32>(numbers + number * NUMBER_SIZE + NUMBER_VALUE) : 0;
		}

		// ---- The party ----

		/// Everybody who can be in the party, by their numbers from 1 on.
		constexpr u32 PEOPLE = 0x690, PERSON_SIZE = 0x350, PERSON_COUNT = 7;
		constexpr u32 PERSON_LEVEL = 0x10, PERSON_NUMBER = 0x12, EXPERIENCE = 0x18, HEALTH = 0x1c, TECH = 0x20, MOST_HEALTH = 0x64, MOST_TECH = 0x68;
		constexpr u32 STATES = 0x84, SHORTCUTS = 0xa0, OTHER_SHORTCUTS = 0xfc, ARTES = 0xa8, CHANGES_SEEN = 0x34c, LIMIT = 0x320;
		/// How much experience each level takes from the start.
		constexpr u32 LEVELS = 0x538bc4, MOST_LEVEL = 200;
		constexpr s32 MOST_LIMIT = 1000;

		/// The game's own bit for each AbyssState. The menus know the first six.
		constexpr u32 STATE_BITS[] = {0x10, 0x20, 0x40, 4, 2, 8, 0x20000, 0x100, 0x200, 0x1000, 0x2000, 0x400}, IN_MENUS = 0x7e;
		static_assert(std::size(STATE_BITS) == static_cast<size_t>(AbyssState::Count));

		/// How somebody is. In a fight the game has this apart from the person, and writes it back at the end.
		struct Shape
		{
			s32 health, most, tech, most_tech, limit;
			u32 states;
		};

		/// False when what is there cannot be somebody of the party.
		bool PutPerson(const Memory& m, u32 game, u32 person, const Shape& shape, s32* out)
		{
			const u32 who = m.Read<u8>(person + PERSON_NUMBER), level = m.Read<u8>(person + PERSON_LEVEL);
			const auto [health, most, tech, most_tech, limit, game_states] = shape;
			if (who < 1 || who > PERSON_COUNT || level < 1 || level > MOST_LEVEL || most < 1 || most > 0xffff || health < 0 || health > 0xffff ||
				tech < 0 || tech > 0xffff || most_tech < 0 || most_tech > 0xffff)
				return false;
			const s32 next = level < MOST_LEVEL ? m.Read<s32>(LEVELS + level * 4) - m.Read<s32>(person + EXPERIENCE) : 0;
			u32 states = 0;
			for (u32 i = 0; i < std::size(STATE_BITS); i++)
				states |= game_states & STATE_BITS[i] ? 1u << i : 0;
			const u32 shown = who == 1 && Flag(m, game, SHORT_HAIR) ? ABYSS_SHORT_HAIR : who;
			out[ABYSS_HEALTH] = static_cast<s32>(static_cast<u32>(health) << 16 | static_cast<u32>(most));
			out[ABYSS_TECH] = static_cast<s32>(static_cast<u32>(tech) << 16 | static_cast<u32>(most_tech));
			out[ABYSS_NEXT] = std::max(next, 0);
			out[ABYSS_STATES] = static_cast<s32>(states | shown << ABYSS_WHO_SHIFT | level << ABYSS_LEVEL_SHIFT |
												 static_cast<u32>(std::clamp(limit, 0, MOST_LIMIT) / 10) << ABYSS_LIMIT_SHIFT);
			return true;
		}

		bool ReadParty(const Memory& m, u32 game, Frame& f)
		{
			for (u32 i = 0; i < ABYSS_PARTY; i++)
			{
				const u32 who = m.Read<u8>(game + PARTY + i);
				if (!who)
					break;
				const u32 person = game + PEOPLE + (who - 1) * PERSON_SIZE;
				const Shape shape{m.Read<s32>(person + HEALTH), m.Read<s32>(person + MOST_HEALTH), m.Read<s32>(person + TECH),
					m.Read<s32>(person + MOST_TECH), m.Read<u16>(person + LIMIT), m.Read(person + STATES) & IN_MENUS};
				if (who > PERSON_COUNT || !PutPerson(m, game, person, shape, &f[Points + i * ABYSS_MEMBER_SIZE]))
					return false;
				f[Members]++;
			}
			return f[Members] > 0;
		}

		void ReadItems(const Memory& m, u32 game, Frame& f)
		{
			for (u32 i = 0; i < ABYSS_ITEMS; i++)
			{
				const u32 item = i < ABYSS_FIRST_ITEMS ? 1 + i : ABYSS_SECOND_ITEM + i - ABYSS_FIRST_ITEMS;
				f[Points + ABYSS_ITEMS_AT + i / 4] |= static_cast<s32>(static_cast<u32>(m.Read<u8>(game + ITEM_COUNTS + item)) << (i % 4 * 8));
			}
		}

		void PutText(const Memory& m, u32 text, u32 at, u32 size, Frame& f)
		{
			for (u32 i = 0; text && i < size * 4; i++)
			{
				const u8 letter = m.Read<u8>(text + i);
				if (letter < ' ' || letter > '~')
					break;
				f[Points + at + i / 4] |= static_cast<s32>(static_cast<u32>(letter) << (i % 4 * 8));
			}
		}

		// ---- The game's tables ----

		/// A table is in a file that the game keeps in memory. The files start with a head, and the pointers in them are already the
		/// addresses.
		constexpr u32 ITEMS = 0x5d7b70, ITEM_ROWS = 0xc, ITEM_SIZE = 0x3c, ITEM_KINDS = 0x277;
		constexpr u32 ARTE_ROWS = 0x5d7ba4, ARTE_SIZE = 0x3c, ARTE_COUNT = 0x11d, ARTE_COST = 0x10;
		constexpr u32 ARTE_ELEMENT = 0x12, ARTE_FIELD = 0x13, ARTE_CHANGED = 0x18;
		constexpr u32 COOKBOOK = 0x5d7f9c, RECIPE_COUNT = 4, RECIPE_ROWS = 8, RECIPE_SIZE = 0xa0, RECIPE_NEEDS = 8, RECIPE_MOST = 20;
		constexpr u32 KIND_COUNT = 0xc, KIND_ROWS = 0x10, KIND_SIZE = 0x24, KIND_ITEMS = 4, KIND_MOST = 16;
		constexpr s32 A_KIND = 0x800; // the ingredient is any item of a kind

		s32 HowMany(const Memory& m, u32 game, s32 item)
		{
			return item > 0 && item < static_cast<s32>(ITEM_KINDS) ? m.Read<u8>(game + ITEM_COUNTS + item) : 0;
		}

		/// What the party cooked last, with the game's own answer to whether it has what it takes: one of each, where a kind of
		/// ingredient that comes twice takes two.
		void ReadCooking(const Memory& m, u32 game, Frame& f)
		{
			const u32 book = m.Object(COOKBOOK), number = m.Read<u8>(game + RECIPE), cook = m.Read<u8>(game + COOK);
			const u32 rows = m.Object(book + RECIPE_ROWS), kinds = m.Object(book + KIND_ROWS);
			if (!book || !rows || !kinds || !number || number > std::min(m.Read(book + RECIPE_COUNT), RECIPE_MOST) || cook > PERSON_COUNT ||
				!(m.Read(game + RECIPES_KNOWN) >> number & 1))
				return;
			u32 larder = 0;
			std::array<s32, ABYSS_INGREDIENTS> needs{};
			for (u32 i = 0; i < ABYSS_INGREDIENTS; i++)
			{
				needs[i] = m.Read<s16>(rows + (number - 1) * RECIPE_SIZE + RECIPE_NEEDS + i * 2);
				if (needs[i] <= 0)
					break;
				s32 there = 0;
				if (needs[i] < A_KIND)
				{
					there = HowMany(m, game, needs[i]);
				}
				else if (const u32 kind = needs[i] - A_KIND; kind < std::min(m.Read(book + KIND_COUNT), KIND_MOST))
				{
					for (u32 item = 0; item < KIND_MOST; item++)
						there += HowMany(m, game, m.Read<s16>(kinds + kind * KIND_SIZE + KIND_ITEMS + item * 2));
				}
				const auto same = std::count(needs.begin(), needs.begin() + i + 1, needs[i]);
				larder |= there >= same ? 1u << i : 0;
			}
			f[Points + ABYSS_COOK_AT] = static_cast<s32>(number | cook << ABYSS_COOK_SHIFT | larder << ABYSS_LARDER_SHIFT) |
			                            (m.Read<u8>(game + SATED) ? ABYSS_SATED : 0);
		}

		// ---- The world map ----

		/// The game has one picture for each part of the story, and three more of the world below. These are the stories' numbers where
		/// each picture starts and ends. Outside of them it is the first one.
		struct Era
		{
			s32 from, until;
		};
		constexpr Era ERAS[] = {{1001000, 1013000}, {2013000, 2022001}, {2022010, 3025061}, {3025070, 3034000}, {4034000, 4036271}, {4036280, 4040000}};
		constexpr u32 ABOVE = 6, LAYER = 0x183;

		/// The places on it are in three lists: towns, dungeons, and points to search. Each has the spots of the map that belong to it,
		/// with the number of the place that the party is in there. The first spot is where the map has its mark.
		constexpr u32 PLACE_LISTS[] = {0x55e430, 0x55e434, 0x55e438}, PLACE_ROWS[] = {19, 22, 18};
		constexpr u32 PLACE_SIZE = 0xd4, PLACE_FLAG = 4, PLACE_NAME = 0x14, PLACE_SHOWN = 0x24;
		constexpr u32 PLACE_SPOTS = 0x54, SPOT_X = 4, SPOT_Y = 8, SPOT_SIZE = 16, SPOT_COUNT = 8;

		/// The map is a square of this many pixels, and the world as wide as this in the game's unit, with its middle in the middle.
		constexpr float MAP_SIZE = 512, WORLD_SIZE = 108800;

		/// The picture of the world that goes with the story, from 0.
		u32 EraOf(s32 story)
		{
			for (u32 i = 0; i < std::size(ERAS); i++)
			{
				if (story >= ERAS[i].from && story < ERAS[i].until)
					return i;
			}
			return 0;
		}

		/// The world map's own data: what goes on there (0 until its first picture, as behind a black screen), where the party is,
		/// how far it is turned, the direction from it to the camera, and the ship while it stands there.
		constexpr u32 FIELD = 0x5d9008, FIELD_MODE = 0x84abf, FIELD_PLACE = 0x574, FIELD_TURNED = 0x59c;
		constexpr u32 FIELD_REGION = 0x658, FIELD_CAMERA = 0x1d4, FIELD_SHIP = 0x22e0;
		/// Where the ship that flies stands, among the story's numbers. Without one it is far off the map.
		constexpr u32 SHIP_EAST = 0x187, SHIP_SOUTH = 0x189;

		void ReadMap(const Memory& m, u32 game, u32 field, u32 era, u32 below, Frame& f)
		{
			const auto on_map = [](float world) { return world / WORLD_SIZE * MAP_SIZE + MAP_SIZE / 2; };
			const auto is_there = [](float x, float y) { return x > 0 && x < MAP_SIZE && y > 0 && y < MAP_SIZE; };
			float x = -1, y = -1;
			if (field)
			{
				x = on_map(m.Read<float>(field + FIELD_PLACE));
				y = on_map(m.Read<float>(field + FIELD_PLACE + 8));
				// The game counts from the south to the east, and has the direction from the party to the camera. Both turn into the
				// degrees from the north to the east.
				const auto degrees = [](float turned) { return static_cast<s32>(std::lround(std::fmod(turned, 360.0f) + 720)) % 360; };
				f[Facing] = degrees(180 - m.Read<float>(field + FIELD_TURNED));
				const float back_x = m.Read<float>(field + FIELD_CAMERA), back_y = m.Read<float>(field + FIELD_CAMERA + 8);
				f[View] = degrees(std::atan2(-back_x, back_y) * 180 / 3.14159265f);
			}
			const s32 where = Number(m, WHERE);
			u32 row = 0;
			for (u32 list = 0; list < std::size(PLACE_LISTS); list++)
			{
				const u32 rows = m.Object(PLACE_LISTS[list]);
				for (u32 i = 0; i < PLACE_ROWS[list]; i++, row++)
				{
					const u32 place = rows + i * PLACE_SIZE;
					if (!rows || m.Read<s32>(place + PLACE_FLAG) < 0)
						continue;
					if (Flag(m, game, m.Read(place + PLACE_FLAG)) && m.Read(place + PLACE_SHOWN + (below * ABOVE + era) * 4) == 1)
						f[Points + ABYSS_MARKS_AT + row / 32] |= static_cast<s32>(1u << row % 32);
					for (u32 spot = 0; !field && spot < SPOT_COUNT; spot++)
					{
						const u32 at = place + PLACE_SPOTS + spot * SPOT_SIZE;
						if (m.Read<s32>(at) < 0)
							break;
						if (m.Read<s32>(at) == where)
						{
							x = m.Read<float>(at + SPOT_X);
							y = m.Read<float>(at + SPOT_Y);
						}
					}
				}
			}
			// Outside of the map, as aboard a ship that the game keeps apart, there is no place.
			const bool there = is_there(x, y);
			f[East] = there ? static_cast<s32>(x * 100) : -1;
			f[North] = there ? static_cast<s32>(y * 100) : -1;
			const float ship_x = on_map(field ? m.Read<float>(field + FIELD_SHIP) : std::bit_cast<float>(Number(m, SHIP_EAST)));
			const float ship_y = on_map(field ? m.Read<float>(field + FIELD_SHIP + 8) : std::bit_cast<float>(Number(m, SHIP_SOUTH)));
			if (is_there(ship_x, ship_y))
				f[Points + ABYSS_SHIP_AT] = static_cast<s32>(static_cast<u32>(ship_x * 100) << 16 | static_cast<u32>(ship_y * 100));
		}

		/// The names of the places by their numbers, and those of the world's regions, which are in the world map's program.
		constexpr u32 PLACE_TABLE = 0x5d7b10, PLACE_ROW = 0x14, PLACE_ROW_NAME = 4, REGION_NAMES = 0x6c1370, REGIONS = 0x1a;

		// ---- The synopsis ----

		/// The chapters of the synopsis: a list of pointers to their title, and then, among marks, to each page after one that says
		/// that a page begins.
		constexpr u32 CHAPTERS = 0x5406d0, CHAPTER_COUNT = 114, PAGE_BEGINS = 0x5838e8, CHAPTER_ENDS = 0x583d80, PAGE_TEXT = 4;
		constexpr u32 MOST_PAGES = 40, MOST_STEPS = 256;

		/// The newest chapter that the synopsis has, and the text of its newest page.
		struct Diary
		{
			u32 chapter = 0, page = 0, title = 0, text = 0; // counted from 1
		};

		Diary ReadDiary(const Memory& m, u32 game)
		{
			for (u32 chapter = CHAPTER_COUNT; chapter > 0; chapter--)
			{
				const u32 pages = m.Read<u8>(game + DIARY_PAGES + chapter - 1), list = pages ? m.Object(CHAPTERS + (chapter - 1) * 4) : 0;
				if (!list)
					continue;
				Diary diary{chapter, 0, m.Read(list), 0};
				for (u32 step = 1; step < MOST_STEPS && diary.page < std::min(pages, MOST_PAGES); step++)
				{
					const u32 word = m.Read(list + step * 4);
					if (word == CHAPTER_ENDS)
						break;
					if (word != PAGE_BEGINS)
						continue;
					diary.text = m.Read(list + (step + PAGE_TEXT) * 4);
					diary.page++;
				}
				return diary;
			}
			return {};
		}

		// ---- A fight ----

		constexpr u32 FIGHT = 0x5d86e0, UNITS = 0x99070, UNIT_SIZE = 0x2d10, UNIT_COUNT = 24, FIGHTERS = 4;
		constexpr u32 FIGHT_OVER = 0x60, FIGHT_STATE = 0x2270, FIGHT_WON = 8; // from the last blow on, with the results
		constexpr u32 FIGHT_BITS = 0x2280, GAUGES_AWAY = 0x42, FIGHTER_COUNT = 0x2290, FIGHTER_UNITS = 0x2292;
		constexpr u32 UNIT_PERSON = 0x28, UNIT_VALUES = 0x2c, UNIT_KIND = 0x30, UNIT_AIM = 0x40, UNIT_LIMIT = 0x23e;
		constexpr u32 UNIT_CONTROL = 0x249, UNIT_SIDE = 0x24a, UNIT_NUMBER = 0x24e, VALUES_HEALTH = 4, VALUES_TECH = 8, VALUES_MOST = 0xc, VALUES_MOST_TECH = 0x10;
		constexpr u32 KIND_WEAK = 0x3c, KIND_STATES[] = {0x58, 0x60, 0x70};
		constexpr u32 SIDE_BITS = 3, SIDE_FOE = 1, CONTROL_BITS = 7, CONTROL_AUTO = 2;
		/// What the player has found out about a kind of foe.
		constexpr u8 KNOWS_HEALTH = 2, KNOWS_WEAK = 0x20, KNOWS_STRONG = 0x40;

		/// The effect of an item that lowers what artes cost.
		constexpr u32 ARTE_NONE = 0;

		void ReadArtes(const Memory& m, u32 game, u32 person, Frame& f)
		{
			const u32 table = m.Object(ARTE_ROWS), self = m.Read<u8>(person + PERSON_NUMBER);
			for (u32 i = 0; table && i < ABYSS_ARTES; i++)
			{
				const bool other = i >= ABYSS_ARTES / 2;
				const u32 at = person + OTHER_SHORTCUTS + (i - ABYSS_ARTES / 2) * 4;
				const u32 who = other ? m.Read<u16>(at) : self, arte = other ? m.Read<u16>(at + 2) : m.Read<u16>(person + SHORTCUTS + i * 2);
				if (arte == ARTE_NONE || arte >= ARTE_COUNT || who < 1 || who > PERSON_COUNT)
					continue;
				const u32 by = game + PEOPLE + (who - 1) * PERSON_SIZE, list = m.Object(by + ARTES), row = table + arte * ARTE_SIZE;
				u32 changed = 0;
				for (u32 k = 0; list && k < std::min(m.Read(list), 32u); k++)
				{
					if (m.Read(list + 4 + k * 4) == arte && m.Read(by + CHANGES_SEEN) >> k & 1)
						changed = m.Read(row + ARTE_CHANGED);
				}
				f[Points + ABYSS_ARTES_AT + i] = static_cast<s32>(arte | (changed < ARTE_COUNT ? changed : 0) << ABYSS_CHANGED_SHIFT |
																  static_cast<u32>(m.Read<u8>(row + ARTE_COST)) << ABYSS_COST_SHIFT | who << ABYSS_BY_SHIFT);
			}
		}

		void ReadFoe(const Memory& m, u32 game, u32 unit, Frame& f)
		{
			const u32 kind = m.Object(unit + UNIT_KIND), values = m.Object(unit + UNIT_VALUES), number = m.Read<u16>(unit + UNIT_NUMBER);
			if ((m.Read<u8>(unit + UNIT_SIDE) & SIDE_BITS) != SIDE_FOE || !kind || !values || number >= FOE_KINDS)
				return;
			PutText(m, kind, ABYSS_FOE_NAME_AT, ABYSS_FOE_NAME_SIZE, f);
			s32* foe = &f[Points + ABYSS_FOE_AT];
			const u8 known = m.Read<u8>(game + FOES_KNOWN + number);
			if (known & KNOWS_HEALTH)
			{
				foe[ABYSS_FOE_LEFT] = std::max(m.Read<s32>(values + VALUES_HEALTH), 0);
				foe[ABYSS_FOE_MOST] = std::max(m.Read<s32>(values + VALUES_MOST), 0);
			}
			for (u32 e = 0; e < ABYSS_ELEMENTS; e++)
			{
				const s32 resists = m.Read<s32>(kind + KIND_WEAK + e * 4);
				const u32 says = resists < 0 && known & KNOWS_WEAK ? 1 : resists > 0 && known & KNOWS_STRONG ? 2 :
				                                                                                               0;
				foe[ABYSS_FOE_KNOWN] |= static_cast<s32>(says << (e * 2));
			}
		}

		bool ReadFight(const Memory& m, u32 game, u32 fight, Frame& f)
		{
			f[Selected] = -1;
			const u32 count = m.Read<u8>(fight + FIGHTER_COUNT);
			if (count < 1 || count > FIGHTERS)
				return false;
			u32 aims = 0;
			for (u32 i = 0; i < count; i++)
			{
				const u32 number = m.Read<u8>(fight + FIGHTER_UNITS + i), unit = fight + UNITS + number * UNIT_SIZE;
				const u32 person = number < UNIT_COUNT ? m.Object(unit + UNIT_PERSON) : 0;
				const u32 values = person ? m.Object(unit + UNIT_VALUES) : 0, kind = person ? m.Object(unit + UNIT_KIND) : 0;
				if (!values || !kind)
					return false;
				Shape shape{m.Read<s32>(values + VALUES_HEALTH), m.Read<s32>(values + VALUES_MOST), m.Read<s32>(values + VALUES_TECH),
					m.Read<s32>(values + VALUES_MOST_TECH), m.Read<s16>(unit + UNIT_LIMIT), 0};
				for (const u32 states : KIND_STATES)
					shape.states |= m.Read(kind + states);
				if (!PutPerson(m, game, person, shape, &f[Points + i * ABYSS_MEMBER_SIZE]))
					return false;
				if (f[Selected] < 0 && (m.Read<u8>(unit + UNIT_CONTROL) & CONTROL_BITS) < CONTROL_AUTO)
				{
					f[Selected] = static_cast<s32>(i);
					ReadArtes(m, game, person, f);
					aims = m.Object(unit + UNIT_AIM);
				}
				f[Members]++;
			}
			if (aims >= fight + UNITS && aims < fight + UNITS + UNIT_COUNT * UNIT_SIZE)
				ReadFoe(m, game, aims, f);
			return true;
		}

		// ---- All of it ----

		bool ReadAbyss(const Memory& m, Frame& f)
		{
			const u32 game = m.Object(GAME), program = m.Read(PROGRAM);
			if (!game || m.Read(FILM))
				return false;
			const u32 fight = m.Object(FIGHT), field = program == FIELD_PROGRAM ? m.Object(FIELD) : 0;
			const u32 place = m.Read(game + PLACE);
			const u32 era = EraOf(Number(m, STORY)), below = Number(m, LAYER) == 1;
			if (fight)
			{
				if (program != FIGHT_PROGRAM || m.Read(fight + FIGHT_OVER) || m.Read(fight + FIGHT_STATE) == FIGHT_WON ||
					(m.Read(fight + FIGHT_BITS) & GAUGES_AWAY) || !ReadFight(m, game, fight, f))
					return false;
				f[AbyssPlace] = ABYSS_FIGHT;
			}
			else
			{
				const bool world = place >= WORLD;
				const bool shown = world ? field && m.Read<u8>(field + FIELD_MODE) : place && place < PLACES;
				if (place != m.Read(PLACE_LOADED) || !shown || !ReadParty(m, game, f))
					return false;
				f[AbyssPlace] = world ? ABYSS_WORLD : ABYSS_TOWN;
				u32 name = 0;
				if (!world)
					name = m.Object(PLACE_TABLE) ? m.Read(m.Object(PLACE_TABLE) + place * PLACE_ROW + PLACE_ROW_NAME) : 0;
				else if (const u32 region = m.Read(field + FIELD_REGION); region < REGIONS)
					name = m.Read(REGION_NAMES + region * 4);
				PutText(m, name, ABYSS_NAME_AT, ABYSS_NAME_SIZE, f);
				ReadCooking(m, game, f);
				ReadMap(m, game, world ? field : 0, era, below, f);
			}
			// Also in a fight, so that the map is still there after it.
			f[Scene] = static_cast<s32>(1 + (below ? ABOVE + (era ? std::min(era - 1, 2u) : 0) : era));
			ReadItems(m, game, f);
			f[Money] = std::clamp(m.Read<s32>(game + MONEY), 0, 99999999);
			f[Played] = m.Read<s32>(game + PLAYED) / 60;
			const Diary diary = ReadDiary(m, game);
			f[AbyssDiary] = static_cast<s32>(diary.chapter << 8 | diary.page);
			return true;
		}

		// ---- What the page takes out of memory once ----

		/// What the page knows about a place, an arte, an item or a recipe: numbers, and the name with three characters to each number.
		constexpr u32 ENTRY_NUMBERS = 4, NAME_PARTS = 10;
		struct Entry
		{
			float numbers[ENTRY_NUMBERS] = {};
			float name[NAME_PARTS] = {};
		};

		/// Puts characters into numbers, three to each, and returns how many of them the text has.
		u32 PutLetters(const u8* from, u32 most, float* parts)
		{
			u32 i = 0;
			std::vector<u32> bits((most + 2) / 3);
			for (; i < most && from[i]; i++)
				bits[i / 3] |= static_cast<u32>(from[i] == '\n' || from[i] == '\t' || (from[i] >= ' ' && from[i] <= '~') ? from[i] : '?') << (i % 3 * 8);
			std::ranges::copy(bits, parts);
			return i;
		}

		/// Copies the rows of a table with their names, to what Draw below takes: for each row its own bytes and then its name.
		bool GatherRows(const Memory& m, u32 rows, u32 count, u32 size, u32 name_at, Buffer& data)
		{
			if (!rows || size_t(count) * size > m.bytes.size() - rows)
				return false;
			for (u32 i = 0; i < count; i++)
			{
				const u32 row = rows + i * size, name = m.Read(row + name_at);
				data.insert(data.end(), m.bytes.begin() + row, m.bytes.begin() + row + size);
				for (u32 k = 0; k < NAME_PARTS * 3; k++)
					data.push_back(name ? m.Read<u8>(name + k) : 0);
			}
			return true;
		}

		bool DrawRows(Bytes data, const Publish& publish, const char* name, u32 size, void (*numbers)(const u8* row, float* numbers))
		{
			const u32 step = size + NAME_PARTS * 3;
			std::vector<Entry> entries(data.size() / step);
			for (u32 i = 0; i < entries.size(); i++)
			{
				PutLetters(&data[i * step + size], NAME_PARTS * 3, entries[i].name);
				numbers(&data[i * step], entries[i].numbers);
			}
			return PublishNumbers(publish, name, entries);
		}

		float Real(const u8* p)
		{
			float value;
			std::memcpy(&value, p, sizeof(value));
			return value;
		}

		/// The newest page of the synopsis: what AbyssDiary says about it, and the title and the text with a 0 after each.
		constexpr u32 DIARY_PARTS = 832;
		struct DiaryText
		{
			float parts[DIARY_PARTS];
		};

		constexpr Drawing DIARY_DRAWING{
			[](Bytes memory, Buffer& data) {
				const Memory m{memory};
				const u32 game = m.Object(GAME);
				const Diary diary = game ? ReadDiary(m, game) : Diary{};
				if (!diary.title || !diary.text)
					return false;
				data = {static_cast<u8>(diary.page), static_cast<u8>(diary.chapter)};
				for (const u32 text : {diary.title, diary.text})
				{
					for (u32 at = text; m.Read<u8>(at) && data.size() < (DIARY_PARTS - 1) * 3 - 1; at++)
						data.push_back(m.Read<u8>(at));
					data.push_back(text == diary.title ? '\t' : 0);
				}
				return true;
			},
			[](Bytes data, const Publish& publish) {
				std::vector<DiaryText> text(1);
				if (data.size() < 3 || data.back())
					return false;
				text[0].parts[0] = static_cast<float>(data[1] << 8 | data[0]);
				PutLetters(&data[2], static_cast<u32>(data.size() - 2), &text[0].parts[1]);
				return PublishNumbers(publish, "diary", text);
			}};

		constexpr Drawing PLACE_DRAWING{
			[](Bytes memory, Buffer& data) {
				const Memory m{memory};
				for (u32 list = 0; list < std::size(PLACE_LISTS); list++)
				{
					if (!GatherRows(m, m.Object(PLACE_LISTS[list]), PLACE_ROWS[list], PLACE_SIZE, PLACE_NAME, data))
						return false;
				}
				return true;
			},
			[](Bytes data, const Publish& publish) {
				// Where it is on the picture of the map.
				return DrawRows(data, publish, "places", PLACE_SIZE, [](const u8* row, float* numbers) {
					numbers[0] = Real(row + PLACE_SPOTS + SPOT_X);
					numbers[1] = Real(row + PLACE_SPOTS + SPOT_Y);
				});
			}};

		constexpr Drawing ARTE_DRAWING{
			[](Bytes memory, Buffer& data) {
				const Memory m{memory};
				return GatherRows(m, m.Object(ARTE_ROWS), ARTE_COUNT, ARTE_SIZE, 0, data);
			},
			[](Bytes data, const Publish& publish) {
				// What it costs, its element, and the kind of field that changes it.
				return DrawRows(data, publish, "artes", ARTE_SIZE, [](const u8* row, float* numbers) {
					numbers[0] = row[ARTE_COST];
					numbers[1] = row[ARTE_ELEMENT];
					numbers[2] = row[ARTE_FIELD];
				});
			}};

		/// Up to the last ingredient.
		constexpr u32 ITEMS_NAMED = 100;
		constexpr Drawing ITEM_DRAWING{
			[](Bytes memory, Buffer& data) {
				const Memory m{memory};
				return GatherRows(m, m.Object(m.Object(ITEMS) + ITEM_ROWS), ITEMS_NAMED, ITEM_SIZE, 0, data);
			},
			[](Bytes data, const Publish& publish) { return DrawRows(data, publish, "items", ITEM_SIZE, [](const u8*, float*) {}); }};

		constexpr Drawing RECIPE_DRAWING{
			[](Bytes memory, Buffer& data) {
				const Memory m{memory};
				return GatherRows(m, m.Object(m.Object(COOKBOOK) + RECIPE_ROWS), RECIPE_MOST, RECIPE_SIZE, 0, data);
			},
			[](Bytes data, const Publish& publish) {
				// The items that it takes, or A_KIND and more for a row of "kinds".
				return DrawRows(data, publish, "recipes", RECIPE_SIZE, [](const u8* row, float* numbers) {
					for (u32 i = 0; i < ABYSS_INGREDIENTS; i++)
						numbers[i] = static_cast<float>(row[RECIPE_NEEDS + i * 2] | row[RECIPE_NEEDS + i * 2 + 1] << 8);
				});
			}};

		constexpr u32 KINDS_NAMED = 8;
		constexpr Drawing KIND_DRAWING{
			[](Bytes memory, Buffer& data) {
				const Memory m{memory};
				return GatherRows(m, m.Object(m.Object(COOKBOOK) + KIND_ROWS), KINDS_NAMED, KIND_SIZE, 0, data);
			},
			[](Bytes data, const Publish& publish) { return DrawRows(data, publish, "kinds", KIND_SIZE, [](const u8*, float*) {}); }};

		constexpr Texture Made(const char* name, const Drawing& drawing)
		{
			return {.name = name, .width = 0, .height = 0, .depth = 0, .layout = Layout::Linear, .pixels = 0, .palette = 0, .drawing = &drawing};
		}

		// The synopsis comes first: the page asks for that part again.
		constexpr Texture TEXTURES[] = {Made("diary", DIARY_DRAWING), Made("places", PLACE_DRAWING), Made("artes", ARTE_DRAWING),
			Made("items", ITEM_DRAWING), Made("recipes", RECIPE_DRAWING), Made("kinds", KIND_DRAWING)};

		// ---- The pictures on the disc ----

		/// The files of the menus are in one file, which is the image of a disc behind a header of this many sectors.
		constexpr const char* ARCHIVE = "TO7ROOT.CVM";
		constexpr u32 ARCHIVE_HEADER = 3, FILE_MOST = 1 << 20;

		Buffer FileIn(const SectorReader& archive, std::string_view path)
		{
			const DiscFile file = FindFile(archive, path);
			Buffer bytes(file.size <= FILE_MOST ? file.size : 0);
			return file.sector && !bytes.empty() && archive(file.sector, bytes) ? bytes : Buffer();
		}

		u32 Half(Bytes file, size_t at) { return at + 2 <= file.size() ? file[at] | file[at + 1] << 8 : 0; }

		/// One picture of a TIM2 file, by its number. A picture has a head with its size, then its pixels, and then its palettes, of
		/// which `palette` is the one to use. False when it has a form that is not among those of the page's pictures, when it does
		/// not end within the file, or when publish returns false.
		bool PublishPicture(Bytes file, u32 number, u32 palette, const Publish& publish, const char* name)
		{
			constexpr u32 COUNT = 6, FIRST = 0x10, HEAD = 0x30, SIZE = 0, PIXELS = 8, HEAD_SIZE = 0xc, COLOURS = 0x12;
			constexpr u32 FORM = 0x13, WIDTH = 0x14, HEIGHT = 0x16, INDICES_4 = 4, INDICES_8 = 5, RGB = 2, RGBA = 3;
			if (file.size() < FIRST || std::memcmp(file.data(), "TIM2", 4) || number >= Half(file, COUNT))
				return false;
			size_t at = FIRST;
			for (u32 i = 0; i < number; i++)
			{
				if (at > file.size() || file.size() - at < HEAD)
					return false;
				at += Word(&file[at + SIZE]);
			}
			if (at > file.size() || file.size() - at < HEAD)
				return false;
			const u32 pixels = Word(&file[at + PIXELS]), form = file[at + FORM], colours = file[at + COLOURS] & 0x3f;
			const int width = static_cast<int>(Half(file, at + WIDTH)), height = static_cast<int>(Half(file, at + HEIGHT));
			const size_t from = at + Half(file, at + HEAD_SIZE);
			if ((form != INDICES_4 && form != INDICES_8) || (colours != RGB && colours != RGBA) || width < 1 || height < 1 || width > 512 || height > 512)
				return false;
			const u32 count = form == INDICES_4 ? 16 : 256, each = colours + 1;
			if (from > file.size() || pixels > file.size() - from || size_t(palette + 1) * count * each > file.size() - from - pixels)
				return false;
			Buffer table(count * 4);
			const u8* read = &file[from + pixels + size_t(palette) * count * each];
			for (u32 i = 0; i < count; i++)
			{
				std::copy_n(read + i * each, 3, &table[i * 4]);
				table[i * 4 + 3] = colours == RGB ? 0x80 : read[i * each + 3];
			}
			return Decode({name, width, height, form == INDICES_4 ? 4 : 8, Layout::Linear, 0, 0}, file.subspan(from, pixels), table, publish);
		}

		/// The menu's lettering as the picture "letters": the characters of ASCII from the space on, LETTER_COLUMNS to a row, each LETTER
		/// wide and LETTER_ROW high. The game has them among those of its Japanese font, on several pictures of 10 by 10 squares. There
		/// all of them stand on one line, and the ones that go below it are moved down when they are written.
		bool PublishLetters(Bytes file, const Publish& publish)
		{
			constexpr int LETTER = 24, SHEET = 256, SHEET_COLUMNS = 10, SHEET_LETTERS = 100, LETTER_COLUMNS = 16, LETTERS = 96, LETTER_ROW = 32;
			// Where the characters are that are not digits and letters.
			static constexpr struct
			{
				char letter;
				int place;
			} SIGNS[] = {{',', 3}, {'.', 4}, {':', 6}, {';', 7}, {'?', 8}, {'!', 9}, {'-', 29}, {'/', 30}, {'~', 32}, {'\'', 38}, {'"', 40}, {'(', 41},
				{')', 42}, {'[', 45}, {']', 46}, {'+', 59}, {'=', 65}, {'<', 67}, {'>', 68}, {'%', 83}, {'#', 84}, {'&', 85}, {'*', 86}};
			constexpr int DIGITS = 205, CAPITALS = 222, SMALL = 255;
			const auto drop = [](char letter) {
				switch (letter)
				{
					case 'g':
					case 'p':
						return 6;
					case 'y':
						return 7;
					case 'j':
						return 4;
					case ',':
					case ';':
						return 3;
					case 'q':
						return 2;
					default:
						return 0;
				}
			};
			std::array<int, LETTERS> places{};
			for (const auto& sign : SIGNS)
				places[sign.letter - ' '] = sign.place;
			for (int i = 0; i < 26; i++)
			{
				if (i < 10)
					places['0' - ' ' + i] = DIGITS + i;
				places['A' - ' ' + i] = CAPITALS + i;
				places['a' - ' ' + i] = SMALL + i;
			}
			std::vector<u32> pixels(LETTER_COLUMNS * LETTER * (LETTERS / LETTER_COLUMNS) * LETTER_ROW);
			for (const int sheet : {0, 2})
			{
				const Publish take = [&](const char*, int width, int height, int, const std::vector<u32>& from) {
					if (width != SHEET || height != SHEET)
						return false;
					for (int i = 0; i < LETTERS; i++)
					{
						const int place = places[i] - sheet * SHEET_LETTERS;
						if (place <= 0 || place >= SHEET_LETTERS)
							continue;
						const int top = i / LETTER_COLUMNS * LETTER_ROW + drop(static_cast<char>(' ' + i));
						for (int y = 0; y < LETTER; y++)
						{
							const u32* row = &from[(place / SHEET_COLUMNS * LETTER + y) * SHEET + place % SHEET_COLUMNS * LETTER];
							std::copy_n(row, LETTER, &pixels[(top + y) * LETTER_COLUMNS * LETTER + i % LETTER_COLUMNS * LETTER]);
						}
					}
					return true;
				};
				if (!PublishPicture(file, sheet, 0, take, ""))
					return false;
			}
			return publish("letters", LETTER_COLUMNS * LETTER, LETTERS / LETTER_COLUMNS * LETTER_ROW, -1, pixels);
		}

		/// Unpacks a file of the fights: 3, the size it has here, the size of the whole, and then for each bit of a byte, from the
		/// lowest on, a byte as it is (1), or what came before it (0). Empty when it is something else.
		Buffer Unpack(Bytes from)
		{
			constexpr u32 HEAD = 9, FORM = 3, WINDOW = 4096, START = 0xfef, LEAST = 3, REPEATS = 15;
			const u32 size = from.size() > HEAD && from[0] == FORM ? Word(&from[5]) : 0;
			if (size > FILE_MOST)
				return {};
			// Before the first byte there are pairs of each number with 0 and with 255.
			Buffer to(WINDOW);
			for (u32 i = 0; i < 256 * 8; i++)
				to[(i + WINDOW - START) % WINDOW] = static_cast<u8>(i % 2 ? 0 : i / 8);
			for (u32 i = 0; i < 256 * 7; i++)
				to[(256 * 8 + i + WINDOW - START) % WINDOW] = static_cast<u8>(i % 7 % 2 ? 255 : i / 7);
			to.reserve(WINDOW + size + 300);
			size_t at = HEAD;
			for (u32 bits = 1; to.size() < WINDOW + size; bits >>= 1)
			{
				if (at + LEAST + 1 > from.size())
					return {};
				if (bits == 1)
					bits = 0x100 | from[at++];
				if (bits & 1)
				{
					to.push_back(from[at++]);
					continue;
				}
				const u32 low = from[at], high = from[at + 1] >> 4, count = from[at + 1] & 15;
				at += 2;
				if (count == REPEATS)
				{
					to.insert(to.end(), high ? high + LEAST : low + 19, static_cast<u8>(high ? low : from[at++]));
					continue;
				}
				const u32 back = (START + static_cast<u32>(to.size()) - (low | high << 8) - 1) % WINDOW + 1;
				for (u32 i = 0; i < count + LEAST; i++)
					to.push_back(to[to.size() - back]);
			}
			return Buffer(to.begin() + WINDOW, to.begin() + WINDOW + size);
		}

		/// The signs that a fight has for what is the matter with somebody, side by side as "states". They are on one picture, each
		/// with a palette of its own.
		bool PublishStates(Bytes file, const Publish& publish)
		{
			constexpr u32 PARTS = 8, GAUGES = 12, PICTURE = 1; // where the first file and its third part start, and the picture in it
			constexpr int SIDE = ABYSS_STATE_SIDE, SHEET = 256;
			static constexpr struct
			{
				int x, y;
				u32 palette;
			} SIGNS[] = {{169, 73, 24}, {145, 73, 23}, {73, 73, 20}, {193, 73, 25}, {121, 73, 22}, {97, 73, 21}, {97, 97, 31}, {49, 73, 26}, {49, 97, 29},
				{73, 97, 30}, {25, 97, 28}, {121, 97, 32}};
			constexpr int COUNT = static_cast<int>(std::size(SIGNS));
			static_assert(COUNT == static_cast<int>(AbyssState::Count));
			const u32 from = file.size() > PARTS ? Word(&file[4]) : 0;
			const Buffer gauges = from < file.size() ? Unpack(file.subspan(from)) : Buffer();
			const u32 part = gauges.size() > GAUGES + 4 ? Word(&gauges[GAUGES]) : 0;
			if (part > gauges.size())
				return false;
			std::vector<u32> pixels(COUNT * SIDE * SIDE);
			for (int i = 0; i < COUNT; i++)
			{
				const Publish take = [&](const char*, int width, int height, int, const std::vector<u32>& all) {
					for (int y = 0; y < SIDE && width == SHEET && height == SHEET; y++)
						std::copy_n(&all[(SIGNS[i].y + y) * SHEET + SIGNS[i].x], SIDE, &pixels[(y * COUNT + i) * SIDE]);
					return width == SHEET && height == SHEET;
				};
				if (!PublishPicture(Bytes(gauges).subspan(part), PICTURE, SIGNS[i].palette, take, ""))
					return false;
			}
			return publish("states", COUNT * SIDE, SIDE, -1, pixels);
		}

		/// The picture of the world map, which is in a file of the RenderWare library: after two heads the pixels, as the game sends
		/// them to the GS, and after another head the palette.
		bool PublishMap(Bytes file, const Publish& publish)
		{
			constexpr u32 PIXELS = 0x124, SIDE = 512, PALETTE = PIXELS + SIDE * SIDE + 0x50, COLOURS = 1024;
			return file.size() >= PALETTE + COLOURS &&
			       Decode({"map", SIDE, SIDE, 8, Layout::Upload, 0, 0}, file.subspan(PIXELS, SIDE * SIDE), file.subspan(PALETTE, COLOURS), publish);
		}

		/// `scene` is the picture of the world map that the page needs, from 1.
		bool PublishPictures(const SectorReader& read, s32 scene, const Publish& publish)
		{
			struct Wanted
			{
				u32 number, palette;
				const char* name;
			};
			static constexpr Wanted MENU[] = {
				{3, 0, "gold"}, {10, 0, "words"}, {12, 0, "element3"}, {12, 1, "element2"}, {12, 2, "element4"}, {12, 3, "element1"},
				{12, 4, "element5"}, {12, 5, "element6"}, {70, 0, "face1"}, {71, 0, "face2"}, {72, 0, "face3"}, {73, 0, "face4"},
				{74, 0, "face5"}, {75, 0, "face6"}, {76, 0, "face7"}, {77, 0, "face8"}, {70, 1, "fallen1"}, {71, 1, "fallen2"},
				{72, 1, "fallen3"}, {73, 1, "fallen4"}, {74, 1, "fallen5"}, {75, 1, "fallen6"}, {76, 1, "fallen7"}, {77, 1, "fallen8"},
				{126, 0, "directions"}, {123, 0, "stick"},
			};
			const DiscFile file = FindFile(read, ARCHIVE);
			const SectorReader archive = [&](u32 sector, std::span<u8> dest) {
				return sector < file.size / 2048 && read(file.sector + ARCHIVE_HEADER + sector, dest);
			};
			if (scene > 0)
			{
				const s32 below = scene - 1 - static_cast<s32>(ABOVE);
				const std::string number = below >= 0 ? "B" + std::to_string(below) : std::to_string(scene - 1);
				if (!PublishMap(FileIn(archive, "_S_WORLDMAP" + number + ".TXD"), publish))
					return false;
			}
			const Buffer menu = FileIn(archive, "_S_MENU.TM2");
			for (const Wanted& wanted : MENU)
			{
				if (!PublishPicture(menu, wanted.number, wanted.palette, publish, wanted.name))
					return false;
			}
			return PublishLetters(FileIn(archive, "_FONTB.TM2"), publish) && PublishStates(FileIn(archive, "BTL_USU.BIN"), publish);
		}

		// ---- Off the game's own screen ----

		/// With a button the player chooses what the world map shows: the compass and the round map, a small compass alone, or nothing.
		/// These are the choice, and where the middle of both of them is to go, from left to right. The game moves them there by itself.
		constexpr u32 FIELD_CHOICE = 0x8e498, COMPASS_GOES = 0x8e1c4, ROUND_MAP_GOES = 0x8e1ec;
		constexpr u32 COMPASS_AWAY = 0xc28c0000, ROUND_MAP_AWAY = 0x44140000; // -70 and 592
		constexpr u32 COMPASS_THERE[] = {0x428c0000, 0x42480000, COMPASS_AWAY}; // 70, 50
		constexpr u32 ROUND_MAP_THERE[] = {0x43d80000, ROUND_MAP_AWAY, ROUND_MAP_AWAY}; // 432

		/// In a fight each fighter's gauge has a place to be, x and y. The game moves the gauge there from below, or lets it go down
		/// to the lower one of these heights when it wants none.
		constexpr u32 FIGHT_GAUGES = 0x6c1150, FIGHT_GAUGE_SIZE = 8, FIGHT_GAUGE_Y = 4;
		constexpr u32 FIGHT_GAUGE_AWAY = 0x44040000, FIGHT_GAUGE_THERE = 0x43c80000; // 528 and 400

		std::vector<Switch> AbyssSwitches(const Memory& m)
		{
			std::vector<Switch> switches;
			const u32 program = m.Read(PROGRAM), fight = program == FIGHT_PROGRAM ? m.Object(FIGHT) : 0;
			const u32 field = program == FIELD_PROGRAM ? m.Object(FIELD) : 0, choice = m.Read(field + FIELD_CHOICE);
			const auto add = [&](Item item, u32 address, u32 hidden, u32 shown) {
				const u32 value = m.Read(address);
				if (value == hidden || value == shown)
					switches.push_back({Bit(item), address, 0xffffffff, hidden, shown, value == hidden});
			};
			for (u32 i = 0; fight && i < FIGHTERS; i++)
				add(Item::Party, FIGHT_GAUGES + i * FIGHT_GAUGE_SIZE + FIGHT_GAUGE_Y, FIGHT_GAUGE_AWAY, FIGHT_GAUGE_THERE);
			if (!field || choice >= std::size(COMPASS_THERE))
				return switches;
			// Also what the player has chosen not to see, or it would come back when the panel goes.
			add(Item::Compass, field + COMPASS_GOES, COMPASS_AWAY, COMPASS_THERE[choice]);
			add(Item::Map, field + ROUND_MAP_GOES, ROUND_MAP_AWAY, ROUND_MAP_THERE[choice]);
			return switches;
		}
	} // namespace

	constinit const Panel TalesOfTheAbyssPanel{
		.read = ReadAbyss, .memory = TEXTURES, .disc = PublishPictures, .switches = AbyssSwitches};
} // namespace GamePanels
