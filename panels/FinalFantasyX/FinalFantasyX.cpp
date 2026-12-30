// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Final Fantasy X, SLUS-20312, of which there are two programs, and Final Fantasy X International, SLPS-25088. The program and
// what a saved game holds are at fixed addresses, which are others in each of the three. The fighters are there only during a fight, and a place's floor and its
// figures belong to the place; both are found through pointers.

#include "GamePanels/FinalFantasyXFrame.h"
#include "panels/FinalFantasyX/Layout.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <map>
#include <numbers>
#include <optional>
#include <set>
#include <string>

namespace GamePanels
{
	namespace
	{
		/// Where a program has its values, and in what its records differ from those of the others.
		struct Program
		{
			u32 saved; // what a saved game holds
			u32 fight, coming; // what the fight does at the moment, and what one does that is about to start: 0 without one
			u32 windows; // which windows the game has on
			u32 set_up, offered; // whether the windows of a fight are there, and whether its first command has been offered
			u32 choosing, front, waiting; // whose command is chosen, the three who fight, and those who wait
			u32 turns, rows; // the pointers to the turns to come, and the rows that they point to
			u32 fighters, event, guide; // the pointers to the records of a fight, to the figures of a place and to the small map
			u32 texts; // the pointer to the texts in English
			u32 faces, palettes, faces_sum; // the pointers to the sheet with the marks of the window of turns, and its checksum
			u32 map_on, map_waits, map_comes; // whether the small map is on, how long it waits, and how long it takes to come in
			u32 party_place, turns_place; // where the game draws the lines of the party and the window of turns
			u32 fighter_size, row_size;
			s32 longer; // how much more there is in a fighter's record before his values than in US: they lie that much farther on
			u32 at_front; // in a fighter's record, whether he is at the front. Five bytes on, whether he is kept out of the fight
			/// In a fighter's record, whether its name is in Latin letters in every language. 0 for a program that has only one.
			u32 latin;
			bool accents; // whether names can have letters with accents, as in translations made by fans
		};

		constexpr Program US = {
			.saved = 0x3162e0, .fight = 0x314130, .coming = 0x314132, .windows = 0x672c2c, .set_up = 0x3217b0, .offered = 0x3217f0,
			.choosing = 0x3220b4, .front = 0x6763a8, .waiting = 0x3160eb, .turns = 0x674000, .rows = 0x674080,
			.fighters = 0x646360, .event = 0x5721d0, .guide = 0x310710, .texts = 0x64ec40,
			.faces = 0x64f2d4, .palettes = 0x64f2d8, .faces_sum = 0xf63f749f,
			.map_on = 0x310760, .map_waits = 0x310778, .map_comes = 0x310780, .party_place = 0x321124, .turns_place = 0x321184,
			.fighter_size = 0xc40, .row_size = 20, .longer = 0, .at_front = 0xa80, .latin = 0, .accents = false,
		};
		constexpr Program EARLIER_US = {
			.saved = 0x31af90, .fight = 0x318e00, .coming = 0x318e02, .windows = 0x66d730, .set_up = 0x325bd0, .offered = 0x325c10,
			.choosing = 0x3264d4, .front = 0x670c28, .waiting = 0x31adbb, .turns = 0x66e880, .rows = 0x66e900,
			.fighters = 0x64fbe0, .event = 0x57bb50, .guide = 0x3153e0, .texts = 0x659100,
			.faces = 0x3255a4, .palettes = 0x3255a8, .faces_sum = 0xf63f749f,
			.map_on = 0x315430, .map_waits = 0x315448, .map_comes = 0x315450, .party_place = 0x3254ac, .turns_place = 0x32550c,
			.fighter_size = 0xbf0, .row_size = 20, .longer = -0x28, .at_front = 0xa34, .latin = 0, .accents = false,
		};
		constexpr Program INTERNATIONAL = {
			.saved = 0x319150, .fight = 0x316f80, .coming = 0x316f82, .windows = 0x68e9dc, .set_up = 0x324620, .offered = 0x324660,
			.choosing = 0x324f24, .front = 0x6921d8, .waiting = 0x318f43, .turns = 0x68fdb0, .rows = 0x68fe30,
			.fighters = 0x662070, .event = 0x58df58, .guide = 0x313350, .texts = 0x66aa04,
			.faces = 0x66b094, .palettes = 0x66b098, .faces_sum = 0x94ec0a2f,
			.map_on = 0x3133a0, .map_waits = 0x3133b8, .map_comes = 0x3133c0, .party_place = 0x323f94, .turns_place = 0x323ff4,
			.fighter_size = 0xc50, .row_size = 24, .longer = 0x14, .at_front = 0xa88, .latin = 0xa95, .accents = true,
		};

		constexpr u32 STORY = 0xbec; // in what is saved: how far the story is
		constexpr u32 LANGUAGE = 0x3d0e; // in what is saved: 1 for texts in English, where the program has them in Japanese too
		constexpr u32 NOBODY = 255, CHARACTERS = FANTASY_CHARACTERS, GUEST = 7, AEONS = 8;
		constexpr u32 FIRST_ENEMY = 20, FIGHTERS = 31;

		/// A character of the game's own lettering in Latin-1.
		u8 Letter(u8 code, bool accents)
		{
			if (code >= '0' && code <= '9')
				return code;
			if (code >= 0x3a && code <= 0x49)
				return code - 0x1a; // from the space to the slash
			if (code >= 0x4a && code <= 0x4f)
				return code - 0x10; // from the colon to the question mark
			if (code >= 0x50 && code <= 0x89)
				return code - 0xf;
			// From the A with a grave accent to the u with two dots, without those that the game's lettering lacks.
			constexpr u8 accented[] = {0xc0, 0xc1, 0xc2, 0xc4, 0xc7, 0xc8, 0xc9, 0xca, 0xcb, 0xcc, 0xcd, 0xce, 0xcf, 0xd1, 0xd2, 0xd3, 0xd4, 0xd6,
				0xd9, 0xda, 0xdb, 0xdc, 0xdf, 0xe0, 0xe1, 0xe2, 0xe4, 0xe7, 0xe8, 0xe9, 0xea, 0xeb, 0xec, 0xed, 0xee, 0xef, 0xf1, 0xf2, 0xf3, 0xf4,
				0xf6, 0xf9, 0xfa, 0xfb, 0xfc};
			constexpr u8 first = 0xa3;
			return accents && code >= first && code < first + std::size(accented) ? accented[code - first] : '?';
		}

		/// Writes a text of the game into values, four characters to one, and leaves out what is too long.
		void PutText(const Program& p, const Memory& m, u32 text, s32* values, u32 size)
		{
			for (u32 i = 0; i < size * 4; i++)
			{
				const u8 code = m.Read<u8>(text + i);
				if (!code)
					break;
				values[i / 4] |= static_cast<s32>(u32{Letter(code, p.accents)} << (i % 4 * 8));
			}
		}

		/// The player can give a character another name, and the game itself hides the names of the ones he has not met.
		u32 NameOf(const Program& p, u32 character) { return p.saved + 0x634c + character * 20; }

		/// As the game's window of the turns has it.
		u32 FaceOf(const Program& p, const Memory& m, u32 character)
		{
			return character + 1 == FANTASY_RIKKU && m.Read<u16>(p.saved + STORY) < 1076 ? FANTASY_MASKED : character + 1;
		}

		struct Values
		{
			s32 health, most_health, magic, most_magic;
			u32 overdrive, most_overdrive;
		};

		/// False when the values cannot be those of a character.
		bool PutValues(const Values& v, u32 levels, bool front, u32 late, u32 states, u32 face, FinalFantasyXFrame panel)
		{
			if (v.most_health < 1 || v.most_health > FANTASY_MOST_HEALTH || v.health < 0 || v.health > v.most_health ||
				v.most_magic > FANTASY_MOST_MAGIC || v.magic < 0 || v.magic > v.most_magic || v.overdrive > v.most_overdrive)
				return false;
			const u32 percent = v.most_overdrive ? v.overdrive * 100 / v.most_overdrive : 0;
			const u32 index = panel.members();
			panel.setHealth(index, v.health);
			panel.setOverdrive(index, percent);
			panel.setLevels(index, levels);
			panel.setFront(index, front);
			panel.setMostHealth(index, v.most_health);
			panel.setLateEffects(index, late);
			panel.setMagic(index, v.magic);
			panel.setMostMagic(index, v.most_magic);
			panel.setEffects(index, states);
			panel.setFace(index, face);
			return true;
		}

		/// Where the saved game has a character.
		u32 Character(const Program& p, u32 character) { return p.saved + 0x55cc + character * 0x94; }

		/// A character as the saved game has it: the state in which it comes out of a fight.
		bool ReadSaved(const Program& p, const Memory& m, u32 character, FinalFantasyXFrame panel)
		{
			const u32 at = Character(p, character);
			const Values values = {m.Read<s32>(at + 0x1c), m.Read<s32>(at + 0x24), m.Read<s32>(at + 0x20), m.Read<s32>(at + 0x28),
				m.Read<u8>(at + 0x39), m.Read<u8>(at + 0x3a)};
			const u32 levels = std::min<u32>(m.Read<u8>(at + 0x3b), 99);
			PutText(p, m, NameOf(p, character), panel.name(panel.members()), FANTASY_NAME_SIZE);
			return PutValues(values, levels, false, 0, 0, FaceOf(p, m, character), panel);
		}

		u32 Fighter(const Program& p, u32 fighters, u32 number) { return fighters + number * p.fighter_size; }

		bool ReadFighter(const Program& p, const Memory& m, u32 fighters, u32 character, bool front, FinalFantasyXFrame panel)
		{
			const u32 at = Fighter(p, fighters, character) + p.longer;
			const Values values = {m.Read<s32>(at + 0x27c), m.Read<s32>(at + 0x240), m.Read<s32>(at + 0x280), m.Read<s32>(at + 0x244),
				m.Read<u8>(at + 0x268), m.Read<u8>(at + 0x269)};
			constexpr u32 lasting = static_cast<u32>(FantasyEffect::Sleep);
			u32 states = m.Read<u16>(at + 0x2b2) & ((1 << lasting) - 1);
			// How many turns each of the others lasts.
			for (u32 i = lasting; i < FANTASY_STATE_COUNT; i++)
				states |= (m.Read<u8>(at + 0x2b4 + i - lasting) ? 1u : 0u) << i;
			PutText(p, m, NameOf(p, character), panel.name(panel.members()), FANTASY_NAME_SIZE);
			return PutValues(values, 0, front, m.Read<u16>(at + 0x2c2) & 0x7fff, states, FaceOf(p, m, character), panel);
		}

		/// The turns to come, as the game's own window has them. It moves its rows about, and this is their order. When an aeon has
		/// come or gone since that window was last there, they are out of date, and there are none.
		void ReadTurns(const Program& p, const Memory& m, u32 fighters, bool aeon_fights, Frame& f)
		{
			constexpr u32 row_count = 32;
			const bool english = !p.latin || m.Read<u16>(p.saved + LANGUAGE) & 1;
			std::array<std::array<s32, FANTASY_FOE_SIZE>, FANTASY_FOE_COUNT> names{};
			std::array<u16, FANTASY_TURNS> turns{};
			u32 kinds = 0;
			bool aeon = false;
			for (u32 i = 0; i < FANTASY_TURNS; i++)
			{
				const u32 row = m.Read(p.turns + i * 4);
				if (row < p.rows || row >= p.rows + row_count * p.row_size || (row - p.rows) % p.row_size)
					break;
				const u32 number = m.Read<u8>(row + 1);
				u32 turn = number < CHARACTERS ? FaceOf(p, m, number) : 0;
				if (number >= FIRST_ENEMY && number < FIGHTERS)
				{
					const u32 enemy = Fighter(p, fighters, number), sign = enemy + p.longer + 0x26e;
					std::array<s32, FANTASY_FOE_SIZE> name{};
					// The same bytes are other letters in Japanese. Such an enemy has only its mark.
					if (english || m.Read<u8>(enemy + p.latin))
						PutText(p, m, enemy + 0x200, name.data(), FANTASY_FOE_SIZE);
					u32 kind = std::find(names.begin(), names.begin() + kinds, name) - names.begin();
					if (kind == kinds && kinds < FANTASY_FOE_COUNT)
						names[kinds++] = name;
					// The kinds from 20 on are Letter, Boss, BossPart and Fighter.
					const u32 mark = m.Read<u8>(sign) - 20u;
					const u32 badge = mark < 4 ? mark + static_cast<u32>(FantasyBadge::Letter) : static_cast<u32>(FantasyBadge::Plain);
					turn = FANTASY_ENEMY | badge << 8 | std::min<u32>(m.Read<u8>(sign + 1), 15) << 4 |
						   (kind < FANTASY_FOE_COUNT ? kind : FANTASY_NAMELESS);
				}
				else if (number >= CHARACTERS)
					break;
				aeon |= number >= AEONS && number < CHARACTERS;
				turns[i] = static_cast<u16>(turn);
			}
			if (aeon != aeon_fights)
				return;
			FinalFantasyXFrame panel{f};
			for (u32 i = 0; i < turns.size(); i++)
				panel.setTurn(i, turns[i]);
			for (u32 i = 0; i < kinds; i++)
				std::copy(names[i].begin(), names[i].end(), panel.foeName(i));
		}

		/// Adds whoever the game offers to change someone for: the ones it keeps as waiting, and then anyone else of the party. They
		/// must be there in this fight, not at the front already, and not be kept out of it.
		bool AddWaiting(const Program& p, const Memory& m, u32 fighters, Frame& f, u32 seen)
		{
			FinalFantasyXFrame panel{f};
			constexpr u32 waiting = 17, party = 8;
			for (u32 i = 0; i < waiting + party && static_cast<u32>(panel.members()) < FANTASY_PARTY; i++)
			{
				const u32 character = i < waiting ? m.Read<u8>(p.waiting + i) : i - waiting;
				if (character >= CHARACTERS || seen >> character & 1)
					continue;
				const u32 at = Fighter(p, fighters, character);
				if (!m.Read<u8>(at + 0x10) || m.Read<u8>(at + p.at_front) || m.Read<u8>(at + p.at_front + 5))
					continue;
				seen |= 1 << character;
				if (!ReadFighter(p, m, fighters, character, false, panel))
					return false;
				panel.members()++;
			}
			return true;
		}

		bool ReadFight(const Program& p, const Memory& m, Frame& f)
		{
			FinalFantasyXFrame panel{f};
			const u32 fighters = m.Object(p.fighters);
			// The game sets its windows up when the fighters are there.
			if (!fighters || !m.Read(p.set_up))
				return false;
			panel.inFight() = 1;
			panel.selected() = -1;
			const u32 choosing = m.Read<u16>(p.choosing);
			// The ones who fight, as the game's own window has them. An aeon takes the place of all.
			u32 front = 0;
			bool change = false;
			for (u32 i = 0; i < 3; i++)
			{
				const u32 character = m.Read<u16>(p.front + i * 2);
				if (character == NOBODY)
					continue;
				if (character >= CHARACTERS || front >> character & 1 ||
					!ReadFighter(p, m, fighters, character, true, panel))
					return false;
				front |= 1 << character;
				if (character == choosing)
					panel.selected() = panel.members();
				panel.members()++;
				// An aeon is never changed, and a fight can bar the command for each of the others, as it does when Tidus is alone.
				change |= character < AEONS && !(m.Read<u8>(Fighter(p, fighters, character) + p.longer + 0x33c) & 4);
			}
			if (!front)
				return false;
			// Until the first command of a fight is chosen, the window of turns has not been there, and has those of the last fight.
			if (m.Read(p.offered))
				ReadTurns(p, m, fighters, front >> AEONS != 0, f);
			return !change || AddWaiting(p, m, fighters, f, front);
		}

		/// The first word of the figures of a place, which are people, doors, things and areas.
		enum Playing : u32
		{
			LOADED = 1,
			CONTROLLED = 2, // the player walks, and does so again after a talk
			MAP_ON = 0x20000000,
		};

		/// Where a figure is, or none for one that is not to be seen.
		struct Figure
		{
			u32 marks; // what the game shows for it on its small map
			float x, z; // to the right and up on the map
			float heading; // counter-clockwise from the right
		};

		std::optional<Figure> ReadFigure(const Memory& m, u32 event, u32 number, u32 marks)
		{
			// Four lists of different sizes lie behind each other.
			const u32 total = m.Read<u16>(event + 12), things = m.Read<u16>(event + 20), areas = m.Read<u16>(event + 22),
					  others = m.Read<u16>(event + 24);
			if (number >= total || things + areas + others > total)
				return std::nullopt;
			u32 at = m.Object(event + 28), left = number;
			if (!at)
				return std::nullopt;
			for (const auto [count, size] : {std::pair{total - things - areas - others, 2904u}, {areas, 1368u}, {things, 1464u}, {others, 744u}})
			{
				if (left < count)
				{
					at += left * size;
					break;
				}
				at += count * size;
				left -= count;
			}
			if (!(m.Read(at + 52) >> 27 & 1))
				return std::nullopt;
			// The game can change what a figure has on the map.
			if (const u32 own = m.Read(at + 188); own >> 31)
				marks = own;
			const u32 kind = m.Object(at) ? m.Read<u8>(m.Object(at)) : 4;
			if (kind == 4)
				return std::nullopt;
			const u32 place = at + (kind == 5 || kind == 6 ? 644 : 1368);
			Figure figure = {marks, m.Read<float>(place), m.Read<float>(place + 8), m.Read<float>(place + 52)};
			if (kind == 2 || kind == 5)
			{
				// It goes from one point to another.
				figure.x = (figure.x + m.Read<float>(place + 48)) / 2;
				figure.z = (figure.z + m.Read<float>(place + 56)) / 2;
			}
			return figure;
		}

		/// The model of the game's own small map: triangles that lie flat. A corner is white, or black where the map fades out.
		struct Floor
		{
			u32 number; // stands for it
			float unit; // of its points, in the world
			u32 points, point_count; // three numbers of two bytes each: to the right, height, up
			u32 triangles, triangle_count; // a colour for each corner, then the numbers of the three points
		};
		constexpr u32 MOST_POINTS = 1536, MOST_TRIANGLES = 1024, POINT_SIZE = 6, TRIANGLE_SIZE = 20, TRIANGLE_POINTS = 12;

		std::optional<Floor> CurrentFloor(const Program& p, const Memory& m)
		{
			const u32 guide = m.Object(p.guide), map = guide ? m.Object(guide + 4) : 0;
			// Most places bring a model along, and for some the game makes one out of the ground. With neither there is no small map.
			// A few places uncover it bit by bit, with a picture of what was seen.
			const u32 model = map ? (m.Object(map) ? m.Object(map) : m.Object(map + 8)) : 0;
			const u32 data = model ? m.Object(model + 20) : 0;
			if (!data || m.Read(map + 112))
				return std::nullopt;
			// Its parts are at offsets. The first one says of what kind and how many the triangles are.
			const u32 first = data + m.Read(data + 4), points = data + m.Read(data + 8);
			const Floor floor = {Checksum(m.bytes.subspan(data, 48), Checksum(m.bytes.subspan(model + 144, 52))) >> 1 | 1, m.Read<float>(model + 192),
				points, m.Read<u16>(data + 18), first + 16, m.Read<u16>(data + 16)};
			if (first <= data || first > MEMORY_SIZE - MOST_TRIANGLES * TRIANGLE_SIZE - 0x1000 || points <= data ||
				points > MEMORY_SIZE - MOST_POINTS * POINT_SIZE - 0x1000 || floor.point_count < 3 || floor.point_count > MOST_POINTS ||
				!floor.triangle_count || floor.triangle_count > MOST_TRIANGLES || m.Read<u8>(first + 1) || m.Read<u16>(first + 2) != floor.triangle_count ||
				!(floor.unit > 1e-5f && floor.unit < 100))
				return std::nullopt;
			return floor;
		}

		/// The place of a figure in the unit of the floor's points, or none when it is too far away for a sane one.
		std::optional<std::pair<s32, s32>> OnFloor(const Figure& figure, float scale)
		{
			const float x = figure.x * scale, z = figure.z * scale;
			if (!(std::abs(x) < 32768 && std::abs(z) < 32768))
				return std::nullopt;
			return std::pair{static_cast<s32>(std::lround(x)), static_cast<s32>(std::lround(z))};
		}

		s32 Degrees(float angle)
		{
			return std::abs(angle) < 100 ? static_cast<s32>(std::lround(angle * 180 / std::numbers::pi_v<float>)) : 0;
		}

		/// The small map with its marks, if the game has one for the place and the moment.
		void ReadMap(const Program& p, const Memory& m, u32 event, Frame& f)
		{
			FinalFantasyXFrame panel{f};
			const std::optional<Floor> floor = CurrentFloor(p, m);
			const u32 view = m.Object(m.Object(p.guide)) ? m.Object(m.Object(m.Object(p.guide)) + 8) : 0;
			const u32 data = m.Object(event + 72), head = data ? data + m.Read(data + 44) : 0;
			if (!floor || !view || !data || head == data || head > MEMORY_SIZE - 0x1000 || !(m.Read(event) & MAP_ON) || !(m.Read(p.map_on) & 1))
				return;
			const float unit = m.Read<float>(view + 252);
			const std::optional<Figure> player = ReadFigure(m, event, m.Read<u16>(event + 10), 0);
			if (!(unit > 0.01f && unit < 1e4f) || !player)
				return;
			const float scale = 10 / unit / floor->unit;
			const auto spot = OnFloor(*player, scale);
			if (!spot)
				return;

			// The map turns with the picture, so that up on the stick is up on the map.
			const u32 turns = m.Read(head + 60), number = m.Read<u16>(view + 26);
			const float turned = turns ? (number < 64 ? m.Read<float>(data + turns + 68 + number * 4) : 0) : m.Read<float>(head + 20);
			panel.turned() = -Degrees(turned);
			panel.scene() = static_cast<s32>(floor->number);
			panel.east() = spot->first;
			panel.north() = spot->second;
			panel.facing() = 90 - Degrees(player->heading);

			const u32 list = m.Read(head + 24) ? data + m.Read(head + 24) : 0;
			if (!list)
				return;
			// The way comes first, and the rest while there is room.
			for (const bool goals : {true, false})
			{
				for (u32 i = 0; i < std::min(m.Read(list), 64u); i++)
				{
					const u32 who = m.Read<u16>(list + 8 + i * 8);
					const std::optional<Figure> figure = who == m.Read<u16>(event + 10) ? std::nullopt : ReadFigure(m, event, who, m.Read(list + 4 + i * 8));
					constexpr u32 goal = 0x2000, disc = 0x20000, any = 0xf0300;
					if (!figure || static_cast<bool>(figure->marks & goal) != goals || !(figure->marks & (goal | any)))
						continue;
					const auto at = OnFloor(*figure, scale);
					if (!at || panel.nearby() >= FinalFantasyXFrame::MARKS)
						continue;
					const FantasyMark mark = goals ? FantasyMark::Goal : (figure->marks & any) == disc ? FantasyMark::Disc : FantasyMark::Square;
					const u32 index = panel.nearby()++;
					panel.setColour(index, figure->marks & 15);
					panel.setForm(index, static_cast<s32>(mark));
					panel.setMarkEast(index, at->first / FANTASY_MARK_UNIT);
					panel.setMarkNorth(index, at->second / FANTASY_MARK_UNIT);
				}
			}
		}

		/// In English also while the game's texts are in Japanese: International has both in memory.
		void ReadPlaceName(const Program& p, const Memory& m, Frame& f)
		{
			// A table of texts, the full name and a short one for each place.
			const u32 number = m.Read<u16>(p.saved + 14), texts = m.Object(p.texts), names = texts ? m.Object(texts + 0x2c) : 0;
			if (names && number && number * 4 < m.Read<u16>(names))
				PutText(p, m, names + m.Read<u16>(names + number * 4), FinalFantasyXFrame{f}.place(), FANTASY_PLACE_SIZE);
		}

		bool ReadWalk(const Program& p, const Memory& m, Frame& f)
		{
			FinalFantasyXFrame panel{f};
			const u32 event = m.Object(p.event);
			// The last word counts how long the place has been there.
			if (!event || (m.Read(event) & (LOADED | CONTROLLED)) != (LOADED | CONTROLLED) || m.Read(event + 500) <= 2)
				return false;
			panel.selected() = -1;
			panel.scene() = 0;
			ReadPlaceName(p, m, f);
			ReadMap(p, m, event, f);
			// In the order of the game's own menu, which skips empty places and the guest. Whoever has not joined is not shown.
			for (u32 i = 0; i < 20 && static_cast<u32>(panel.members()) < FANTASY_PARTY; i++)
			{
				const u32 character = m.Read<u8>(p.saved + 0x3d58 + i);
				if (character >= GUEST || !(m.Read(Character(p, character) + 0x2c) & 1))
					continue;
				if (!ReadSaved(p, m, character, panel))
					return false;
				panel.members()++;
			}
			return panel.members() > 0;
		}

		template <const Program& P>
		bool ReadFinalFantasyX(const Memory& m, Frame& f)
		{
			FinalFantasyXFrame panel{f};
			panel.money() = m.Read<s32>(P.saved + 0x3d48);
			if (panel.money() < 0 || panel.money() > 999999999)
				return false;
			// Which windows the game has on: none, those of a fight, or a menu that covers the picture, such as what a fight has
			// brought. The other two are about the fight that runs, and one that is about to.
			const u32 windows = m.Read(P.windows), fight = m.Read<u8>(P.fight);
			// While a fight is loaded and the last picture breaks, there is neither the one page nor the other.
			constexpr u32 loading = 4, seen = 12;
			if (fight)
				return windows == 1 && (fight < loading || fight >= seen) && ReadFight(P, m, f);
			return !windows && !m.Read<u8>(P.coming) && ReadWalk(P, m, f);
		}

		// The floor as it is copied: how many points it has, in four bytes, then the points and the triangles.
		constexpr u32 FLOOR_HEAD = 4;

		template <const Program& P>
		bool GatherFloor(Bytes memory, Buffer& data)
		{
			const std::optional<Floor> floor = CurrentFloor(P, Memory{memory});
			if (!floor)
				return false;
			data.resize(FLOOR_HEAD);
			std::memcpy(data.data(), &floor->point_count, FLOOR_HEAD);
			const auto points = memory.subspan(floor->points, floor->point_count * POINT_SIZE);
			const auto triangles = memory.subspan(floor->triangles, floor->triangle_count * TRIANGLE_SIZE);
			data.insert(data.end(), points.begin(), points.end());
			data.insert(data.end(), triangles.begin(), triangles.end());
			return true;
		}

		/// Publishes the lines around the floor and around the holes in it. A side that two triangles share is not on the edge.
		bool DrawFloor(Bytes data, const Publish& publish)
		{
			const u32 count = data.size() < FLOOR_HEAD ? 0 : Word(data.data()), first = FLOOR_HEAD + count * POINT_SIZE;
			if (!count || count > MOST_POINTS || data.size() <= first || (data.size() - first) % TRIANGLE_SIZE)
				return false;
			struct Point
			{
				s16 x, height, y;
				bool faded;
				auto operator<=>(const Point&) const = default;
			};
			// Two points can lie in the same spot, so a side goes by its spots.
			std::set<std::pair<Point, Point>> sides;
			std::vector<std::array<Point, 3>> triangles;
			for (u32 at = first; at < data.size(); at += TRIANGLE_SIZE)
			{
				std::array<Point, 3> corners;
				for (u32 k = 0; k < 3; k++)
				{
					u16 number;
					std::memcpy(&number, &data[at + TRIANGLE_POINTS + k * 2], sizeof(number));
					if (number >= count)
						return false;
					std::memcpy(&corners[k], &data[FLOOR_HEAD + number * POINT_SIZE], POINT_SIZE);
					corners[k].faded = !(Word(&data[at + k * 4]) & 0xffffff);
				}
				// The game does not show what is black all over.
				if (corners[0].faded && corners[1].faded && corners[2].faded)
					continue;
				// All go round the same way, or a side that is shared would not look like one.
				const auto& [a, b, c] = corners;
				const s64 area = s64(b.x - a.x) * (c.y - a.y) - s64(c.x - a.x) * (b.y - a.y);
				if (!area)
					continue;
				if (area < 0)
					std::swap(corners[1], corners[2]);
				for (u32 k = 0; k < 3; k++)
					sides.emplace(corners[k], corners[(k + 1) % 3]);
				triangles.push_back(corners);
			}
			std::multimap<Point, Point> edge;
			for (const auto& side : sides)
			{
				if (!sides.contains({side.second, side.first}))
					edge.insert(side);
			}
			// The floor goes on where it fades out, and where another part of it lies on the far side without a corner in common.
			const auto goes_on = [&](const Point& a, const Point& b) {
				if (a.faded && b.faded)
					return true;
				const float dx = b.x - a.x, dy = b.y - a.y, length = std::hypot(dx, dy);
				const float x = (a.x + b.x) / 2.0f + dy / length * 2, y = (a.y + b.y) / 2.0f - dx / length * 2;
				return std::ranges::any_of(triangles, [&](const std::array<Point, 3>& t) {
					for (u32 k = 0; k < 3; k++)
					{
						const Point &p = t[k], &q = t[(k + 1) % 3];
						if (float(q.x - p.x) * (y - p.y) - (x - p.x) * float(q.y - p.y) < 0)
							return false;
					}
					return true;
				});
			};
			struct Corner
			{
				float x, y;
				float first; // whether a new line starts here
				float open; // whether the side from here to the next corner is not on the edge after all
			};
			std::vector<Corner> corners;
			while (!edge.empty())
			{
				float starts = 1;
				for (auto next = edge.begin(); next != edge.end(); starts = 0)
				{
					const auto [from, to] = *next;
					corners.push_back({static_cast<float>(from.x), static_cast<float>(from.y), starts, goes_on(from, to) ? 1.0f : 0.0f});
					edge.erase(next);
					next = edge.find(to);
				}
			}
			return !corners.empty() && PublishNumbers(publish, "floor", corners);
		}

		template <const Program& P>
		constexpr Drawing FLOOR = {GatherFloor<P>, DrawFloor};

		// The marks of the window of turns are the right quarter of a sheet that stays in memory: 256 colours, row by row. Its
		// palette is a square of 16 rows in a wider picture.
		constexpr u32 FACES_WIDTH = 64, FACES_HEIGHT = 256, SHEET_WIDTH = 256, PALETTE_WIDTH = 16;

		template <const Program& P>
		bool GatherFaces(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			const u32 sheet = m.Object(P.faces), palettes = m.Object(P.palettes);
			if (!sheet || !palettes || sheet > MEMORY_SIZE - SHEET_WIDTH * FACES_HEIGHT)
				return false;
			const auto copy = [&](u32 from, u32 rows, u32 size) {
				for (u32 y = 0; y < rows; y++)
					data.insert(data.end(), &memory[from + y * 256], &memory[from + y * 256] + size);
			};
			data.clear();
			copy(sheet + SHEET_WIDTH - FACES_WIDTH, FACES_HEIGHT, FACES_WIDTH);
			copy(palettes + 0x40, PALETTE_WIDTH, PALETTE_WIDTH * sizeof(u32));
			return true;
		}

		/// Publishes each of them by itself, because the page draws them as they are.
		template <const Program& P>
		bool DrawFaces(Bytes data, const Publish& publish)
		{
			constexpr u32 size = FACES_WIDTH * FACES_HEIGHT;
			if (data.size() != size + PALETTE_WIDTH * PALETTE_WIDTH * sizeof(u32) || Checksum(data) != P.faces_sum)
				return false;
			const auto cut = [&](const std::string& name, u32 left, u32 top, u32 width, u32 height) {
				std::vector<u32> picture;
				for (u32 i = 0; i < width * height; i++)
				{
					// The GS has the second and the third eight colours of every 32 the other way round.
					const u8 code = data[(top + i / width) * FACES_WIDTH + left + i % width];
					const u32 index = (code & 0xe7) | (code & 8) << 1 | (code & 16) >> 1;
					const u8* colour = &data[size + index * sizeof(u32)];
					picture.push_back(std::min(255u, colour[3] * 2u) << 24 | colour[0] << 16 | colour[1] << 8 | colour[2]);
				}
				return publish(name.c_str(), width, height, -1, picture);
			};
			// Two in a row, each with a dark edge below and to the right: the party and the guest, one for all aeons, five for enemies, and the
			// masked face.
			constexpr std::array names = {"face1", "face2", "face3", "face4", "face5", "face6", "face7", "face8", "aeon", "plain", "boss", "part",
				"letter", "fighter", "face19"};
			static_assert(FANTASY_MASKED == 19);
			for (u32 i = 0; i < names.size(); i++)
			{
				if (!cut(names[i], i % 2 * 32, i / 2 * 24, 30, 19))
					return false;
			}
			for (u32 i = 0; i < 8; i++)
			{
				if (!cut("letter" + std::to_string(i), i % 4 * 16, 224 + i / 4 * 16, 16, 16) || !cut("number" + std::to_string(i), i * 8, 208, 8, 16))
					return false;
			}
			return true;
		}

		template <const Program& P>
		constexpr Drawing FACES = {GatherFaces<P>, DrawFaces<P>};

		/// Each of these words is only ever read by the game.
		template <const Program& P>
		std::vector<Switch> FinalFantasyXSwitches(const Memory& m)
		{
			// A place that the game uncovers bit by bit has no map here, so the game's own stays.
			const bool map = CurrentFloor(P, m) || m.Read<u8>(P.fight);
			const u32 floor = Bit(Item::Map) | (map ? 0 : Bit(Item::Other));
			constexpr u32 below = 900, beside = 900; // the screen is 512 wide and 416 high
			const Switch words[] = {
				// How long the small map waits before it comes in and before it goes, and how long it takes to. It is as bright as
				// the time so far divided by that, and not drawn at 0.
				{.items = floor, .address = P.map_waits, .bits = ~0u, .hidden = 0x7fffffff, .shown = 2},
				{.items = floor, .address = P.map_comes, .bits = ~0u, .hidden = 0xc0000000, .shown = 6},
				// Where the lines of the party start, and the window of turns.
				{.items = Bit(Item::Party), .address = P.party_place, .bits = 0xffff0000, .hidden = below << 16, .shown = 346 << 16},
				{.items = Bit(Item::Turns), .address = P.turns_place, .bits = 0xffff0000, .hidden = beside << 16, .shown = 438 << 16},
			};
			return FixedSwitches(m, words);
		}

		constexpr Texture DrawnHere(const char* name, const Drawing& drawing)
		{
			return {.name = name, .width = 0, .height = 0, .depth = 0, .layout = Layout::Linear, .pixels = 0, .palette = 0, .drawing = &drawing};
		}

		template <const Program& P>
		constexpr Texture FINAL_FANTASY_X_TEXTURES[] = {
			DrawnHere("floor", FLOOR<P>),
			DrawnHere("faces", FACES<P>),
		};

		template <const Program& P>
		constexpr Panel PANEL = {
			.read = ReadFinalFantasyX<P>,
			.memory = FINAL_FANTASY_X_TEXTURES<P>,
			.switches = FinalFantasyXSwitches<P>,
			.side_by_side = true, // a fight has no map, and after it the last one is there again
		};
	} // namespace

	constexpr Panel FinalFantasyXPanel = PANEL<US>;
	constexpr Panel FinalFantasyXEarlierPanel = PANEL<EARLIER_US>;
	constexpr Panel FinalFantasyXInternationalPanel = PANEL<INTERNATIONAL>;
} // namespace GamePanels
