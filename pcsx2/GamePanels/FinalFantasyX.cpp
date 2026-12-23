// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Final Fantasy X, SLUS-20312. The program and what a saved game holds are at fixed addresses. The fighters are there only
// during a fight, and a place's floor and its figures belong to the place; both are found through pointers.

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
		constexpr u32 SAVED = 0x3162e0; // what a saved game holds
		constexpr u32 STORY = SAVED + 0xbec; // how far the story is
		constexpr u32 NOBODY = 255, CHARACTERS = FANTASY_CHARACTERS, GUEST = 7, AEONS = 8;
		constexpr u32 FIGHT = 0x314130; // what the fight does at the moment, and 0 without one
		constexpr u32 FIRST_ENEMY = 20, FIGHTERS = 31;

		/// A character of the game's own lettering in ASCII.
		char Letter(u8 code)
		{
			if (code >= '0' && code <= '9')
				return code;
			if (code >= 0x3a && code <= 0x49)
				return code - 0x1a; // from the space to the slash
			if (code >= 0x4a && code <= 0x4f)
				return code - 0x10; // from the colon to the question mark
			return code >= 0x50 && code <= 0x89 ? code - 0xf : '?';
		}

		/// Writes a text of the game into values, four characters to one, and leaves out what is too long.
		void PutText(const Memory& m, u32 text, s32* values, u32 size)
		{
			for (u32 i = 0; i < size * 4; i++)
			{
				const u8 code = m.Read<u8>(text + i);
				if (!code)
					break;
				values[i / 4] |= Letter(code) << (i % 4 * 8);
			}
		}

		/// The player can give a character another name, and the game itself hides the names of the ones he has not met.
		u32 NameOf(u32 character) { return SAVED + 0x634c + character * 20; }

		/// As the game's window of the turns has it.
		u32 FaceOf(const Memory& m, u32 character)
		{
			return character + 1 == FANTASY_RIKKU && m.Read<u16>(STORY) < 1076 ? FANTASY_MASKED : character + 1;
		}

		struct Values
		{
			s32 health, most_health, magic, most_magic;
			u32 overdrive, most_overdrive;
		};

		/// False when the values cannot be those of a character.
		bool PutValues(const Values& v, u32 health_bits, u32 cap_bits, u32 states, u32 face, s32* member)
		{
			if (v.most_health < 1 || v.most_health > FANTASY_MOST_HEALTH || v.health < 0 || v.health > v.most_health ||
				v.most_magic > FANTASY_MOST_MAGIC || v.magic < 0 || v.magic > v.most_magic || v.overdrive > v.most_overdrive)
				return false;
			const u32 percent = v.most_overdrive ? v.overdrive * 100 / v.most_overdrive : 0;
			member[FANTASY_HEALTH] = static_cast<s32>(v.health | percent << 17 | health_bits);
			member[FANTASY_HEALTH_CAP] = static_cast<s32>(v.most_health | cap_bits << 17);
			member[FANTASY_MAGIC] = v.magic << 16 | v.most_magic;
			member[FANTASY_STATES] = static_cast<s32>(states | face << FANTASY_STATE_COUNT);
			return true;
		}

		/// Where the saved game has a character.
		u32 Character(u32 character) { return SAVED + 0x55cc + character * 0x94; }

		/// A character as the saved game has it: the state in which it comes out of a fight.
		bool ReadSaved(const Memory& m, u32 character, s32* member)
		{
			const u32 at = Character(character);
			const Values values = {m.Read<s32>(at + 0x1c), m.Read<s32>(at + 0x24), m.Read<s32>(at + 0x20), m.Read<s32>(at + 0x28),
				m.Read<u8>(at + 0x39), m.Read<u8>(at + 0x3a)};
			const u32 levels = std::min<u32>(m.Read<u8>(at + 0x3b), 99);
			PutText(m, NameOf(character), member, FANTASY_NAME_SIZE);
			return PutValues(values, levels << 24, 0, 0, FaceOf(m, character), member);
		}

		u32 Fighter(u32 fighters, u32 number) { return fighters + number * 0xc40; }

		bool ReadFighter(const Memory& m, u32 fighters, u32 character, bool front, s32* member)
		{
			const u32 at = Fighter(fighters, character);
			const Values values = {m.Read<s32>(at + 0x27c), m.Read<s32>(at + 0x240), m.Read<s32>(at + 0x280), m.Read<s32>(at + 0x244),
				m.Read<u8>(at + 0x268), m.Read<u8>(at + 0x269)};
			constexpr u32 lasting = static_cast<u32>(FantasyEffect::Sleep);
			u32 states = m.Read<u16>(at + 0x2b2) & ((1 << lasting) - 1);
			// How many turns each of the others lasts.
			for (u32 i = lasting; i < FANTASY_STATE_COUNT; i++)
				states |= (m.Read<u8>(at + 0x2b4 + i - lasting) ? 1u : 0u) << i;
			PutText(m, NameOf(character), member, FANTASY_NAME_SIZE);
			return PutValues(values, front ? FANTASY_FRONT : 0, m.Read<u16>(at + 0x2c2) & 0x7fff, states, FaceOf(m, character), member);
		}

		/// The turns to come, as the game's own window has them. It moves its rows about, and this is their order. When an aeon has
		/// come or gone since that window was last there, they are out of date, and there are none.
		void ReadTurns(const Memory& m, u32 fighters, bool aeon_fights, Frame& f)
		{
			constexpr u32 rows = 0x674080, row_size = 20, row_count = 32;
			std::array<std::array<s32, FANTASY_FOE_SIZE>, FANTASY_FOE_COUNT> names{};
			std::array<s32, FANTASY_TURNS / 2> turns{};
			u32 kinds = 0;
			bool aeon = false;
			for (u32 i = 0; i < FANTASY_TURNS; i++)
			{
				const u32 row = m.Read(0x674000 + i * 4);
				if (row < rows || row >= rows + row_count * row_size || (row - rows) % row_size)
					break;
				const u32 number = m.Read<u8>(row + 1);
				u32 turn = number < CHARACTERS ? FaceOf(m, number) : 0;
				if (number >= FIRST_ENEMY && number < FIGHTERS)
				{
					const u32 enemy = Fighter(fighters, number);
					std::array<s32, FANTASY_FOE_SIZE> name{};
					PutText(m, enemy + 0x200, name.data(), FANTASY_FOE_SIZE);
					u32 kind = std::find(names.begin(), names.begin() + kinds, name) - names.begin();
					if (kind == kinds && kinds < FANTASY_FOE_COUNT)
						names[kinds++] = name;
					// The kinds from 20 on are Letter, Boss, BossPart and Fighter.
					const u32 mark = m.Read<u8>(enemy + 0x26e) - 20u;
					const u32 badge = mark < 4 ? mark + static_cast<u32>(FantasyBadge::Letter) : static_cast<u32>(FantasyBadge::Plain);
					turn = FANTASY_ENEMY | badge << 8 | std::min<u32>(m.Read<u8>(enemy + 0x26f), 15) << 4 |
						   (kind < FANTASY_FOE_COUNT ? kind : FANTASY_NAMELESS);
				}
				else if (number >= CHARACTERS)
					break;
				aeon |= number >= AEONS && number < CHARACTERS;
				turns[i / 2] |= static_cast<s32>(turn << (i % 2 * 16));
			}
			if (aeon != aeon_fights)
				return;
			std::ranges::copy(turns, f.begin() + Points + FANTASY_REST);
			for (u32 i = 0; i < kinds; i++)
				std::copy(names[i].begin(), names[i].end(), f.begin() + Points + FANTASY_FOES + i * FANTASY_FOE_SIZE);
		}

		/// Adds whoever the game offers to change someone for: the ones it keeps as waiting, and then anyone else of the party. They
		/// must be there in this fight, not at the front already, and not be kept out of it.
		bool AddWaiting(const Memory& m, u32 fighters, Frame& f, u32 seen)
		{
			constexpr u32 waiting = 17, party = 8;
			for (u32 i = 0; i < waiting + party && static_cast<u32>(f[Members]) < FANTASY_PARTY; i++)
			{
				const u32 character = i < waiting ? m.Read<u8>(0x3160eb + i) : i - waiting;
				if (character >= CHARACTERS || seen >> character & 1)
					continue;
				const u32 at = Fighter(fighters, character);
				if (!m.Read<u8>(at + 0x10) || m.Read<u8>(at + 0xa80) || m.Read<u8>(at + 0xa85))
					continue;
				seen |= 1 << character;
				if (!ReadFighter(m, fighters, character, false, &f[Points + f[Members] * FANTASY_MEMBER_SIZE]))
					return false;
				f[Members]++;
			}
			return true;
		}

		bool ReadFight(const Memory& m, Frame& f)
		{
			const u32 fighters = m.Object(0x646360);
			// The game sets its windows up when the fighters are there.
			if (!fighters || !m.Read(0x3217b0))
				return false;
			f[InFight] = 1;
			f[Selected] = -1;
			const u32 choosing = m.Read<u16>(0x3220b4);
			// The ones who fight, as the game's own window has them. An aeon takes the place of all.
			u32 front = 0;
			bool change = false;
			for (u32 i = 0; i < 3; i++)
			{
				const u32 character = m.Read<u16>(0x6763a8 + i * 2);
				if (character == NOBODY)
					continue;
				if (character >= CHARACTERS || front >> character & 1 ||
					!ReadFighter(m, fighters, character, true, &f[Points + f[Members] * FANTASY_MEMBER_SIZE]))
					return false;
				front |= 1 << character;
				if (character == choosing)
					f[Selected] = f[Members];
				f[Members]++;
				// An aeon is never changed, and a fight can bar the command for each of the others, as it does when Tidus is alone.
				change |= character < AEONS && !(m.Read<u8>(Fighter(fighters, character) + 0x33c) & 4);
			}
			if (!front)
				return false;
			// Until the first command of a fight is chosen, the window of turns has not been there, and has those of the last fight.
			if (m.Read(0x3217f0))
				ReadTurns(m, fighters, front >> AEONS != 0, f);
			return !change || AddWaiting(m, fighters, f, front);
		}

		/// The figures of a place: people, doors, things and areas. The first word has the bits of Playing.
		constexpr u32 EVENT = 0x5721d0;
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

		std::optional<Floor> CurrentFloor(const Memory& m)
		{
			const u32 guide = m.Object(0x310710), map = guide ? m.Object(guide + 4) : 0;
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
		void ReadMap(const Memory& m, u32 event, Frame& f)
		{
			const std::optional<Floor> floor = CurrentFloor(m);
			const u32 view = m.Object(m.Object(0x310710)) ? m.Object(m.Object(m.Object(0x310710)) + 8) : 0;
			const u32 data = m.Object(event + 72), head = data ? data + m.Read(data + 44) : 0;
			if (!floor || !view || !data || head == data || head > MEMORY_SIZE - 0x1000 || !(m.Read(event) & MAP_ON) || !(m.Read(0x310760) & 1))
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
			f[Turned] = -Degrees(turned);
			f[Scene] = static_cast<s32>(floor->number);
			f[East] = spot->first;
			f[North] = spot->second;
			f[Facing] = 90 - Degrees(player->heading);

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
					if (!at || FANTASY_MARKS + f[Nearby] >= POINT_COUNT)
						continue;
					const FantasyMark mark = goals ? FantasyMark::Goal : (figure->marks & any) == disc ? FantasyMark::Disc : FantasyMark::Square;
					f[Points + FANTASY_MARKS + f[Nearby]++] =
						static_cast<s32>((figure->marks & 15) << 28 | static_cast<u32>(mark) << 26 | (at->first / FANTASY_MARK_UNIT & 0x1fff) << 13 |
										 (at->second / FANTASY_MARK_UNIT & 0x1fff));
				}
			}
		}

		void ReadPlaceName(const Memory& m, Frame& f)
		{
			// A table of texts, the full name and a short one for each place.
			const u32 number = m.Read<u16>(SAVED + 14), texts = m.Object(0x64ec40), names = texts ? m.Object(texts + 0x2c) : 0;
			if (names && number && number * 4 < m.Read<u16>(names))
				PutText(m, names + m.Read<u16>(names + number * 4), &f[Points + FANTASY_REST], FANTASY_PLACE_SIZE);
		}

		bool ReadWalk(const Memory& m, Frame& f)
		{
			const u32 event = m.Object(EVENT);
			// The last word counts how long the place has been there.
			if (!event || (m.Read(event) & (LOADED | CONTROLLED)) != (LOADED | CONTROLLED) || m.Read(event + 500) <= 2)
				return false;
			f[Selected] = -1;
			f[Scene] = 0;
			ReadPlaceName(m, f);
			ReadMap(m, event, f);
			// In the order of the game's own menu, which skips empty places and the guest. Whoever has not joined is not shown.
			for (u32 i = 0; i < 20 && static_cast<u32>(f[Members]) < FANTASY_PARTY; i++)
			{
				const u32 character = m.Read<u8>(SAVED + 0x3d58 + i);
				if (character >= GUEST || !(m.Read(Character(character) + 0x2c) & 1))
					continue;
				if (!ReadSaved(m, character, &f[Points + f[Members] * FANTASY_MEMBER_SIZE]))
					return false;
				f[Members]++;
			}
			return f[Members] > 0;
		}

		bool ReadFinalFantasyX(const Memory& m, Frame& f)
		{
			f[Money] = m.Read<s32>(SAVED + 0x3d48);
			if (f[Money] < 0 || f[Money] > 999999999)
				return false;
			// Which windows the game has on: none, those of a fight, or a menu that covers the picture, such as what a fight has
			// brought. The other two are about the fight that runs, and one that is about to.
			const u32 windows = m.Read(0x672c2c), fight = m.Read<u8>(FIGHT);
			// While a fight is loaded and the last picture breaks, there is neither the one page nor the other.
			constexpr u32 loading = 4, seen = 12;
			if (fight)
				return windows == 1 && (fight < loading || fight >= seen) && ReadFight(m, f);
			return !windows && !m.Read<u8>(0x314132) && ReadWalk(m, f);
		}

		// The floor as it is copied: how many points it has, in four bytes, then the points and the triangles.
		constexpr u32 FLOOR_HEAD = 4;

		bool GatherFloor(Bytes memory, Buffer& data)
		{
			const std::optional<Floor> floor = CurrentFloor(Memory{memory});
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

		constexpr Drawing FLOOR = {GatherFloor, DrawFloor};

		// The marks of the window of turns are the right quarter of a sheet that stays in memory: 256 colours, row by row. Its
		// palette is a square of 16 rows in a wider picture.
		constexpr u32 FACES_WIDTH = 64, FACES_HEIGHT = 256, SHEET_WIDTH = 256, PALETTE_WIDTH = 16;

		bool GatherFaces(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			const u32 sheet = m.Object(0x64f2d4), palettes = m.Object(0x64f2d8);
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
		bool DrawFaces(Bytes data, const Publish& publish)
		{
			constexpr u32 size = FACES_WIDTH * FACES_HEIGHT;
			if (data.size() != size + PALETTE_WIDTH * PALETTE_WIDTH * sizeof(u32) || Checksum(data) != 0xf63f749f)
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

		constexpr Drawing FACES = {GatherFaces, DrawFaces};

		/// Each of these words is only ever read by the game.
		std::vector<Switch> FinalFantasyXSwitches(const Memory& m)
		{
			// A place that the game uncovers bit by bit has no map here, so the game's own stays.
			const bool map = CurrentFloor(m) || m.Read<u8>(FIGHT);
			const u32 floor = Bit(Item::Map) | (map ? 0 : Bit(Item::Other));
			constexpr u32 below = 900, beside = 900; // the screen is 512 wide and 416 high
			const Switch words[] = {
				// How long the small map waits before it comes in and before it goes, and how long it takes to. It is as bright as
				// the time so far divided by that, and not drawn at 0.
				{.items = floor, .address = 0x310778, .bits = ~0u, .hidden = 0x7fffffff, .shown = 2},
				{.items = floor, .address = 0x310780, .bits = ~0u, .hidden = 0xc0000000, .shown = 6},
				// Where the lines of the party start, and the window of turns.
				{.items = Bit(Item::Party), .address = 0x321124, .bits = 0xffff0000, .hidden = below << 16, .shown = 346 << 16},
				{.items = Bit(Item::Turns), .address = 0x321184, .bits = 0xffff0000, .hidden = beside << 16, .shown = 438 << 16},
			};
			return FixedSwitches(m, words);
		}

		constexpr Texture DrawnHere(const char* name, const Drawing& drawing)
		{
			return {.name = name, .width = 0, .height = 0, .depth = 0, .layout = Layout::Linear, .pixels = 0, .palette = 0, .drawing = &drawing};
		}

		constexpr Texture FINAL_FANTASY_X_TEXTURES[] = {
			DrawnHere("floor", FLOOR),
			DrawnHere("faces", FACES),
		};
	} // namespace

	constexpr Panel FINAL_FANTASY_X_PANEL = {
		.read = ReadFinalFantasyX,
		.memory = FINAL_FANTASY_X_TEXTURES,
		.switches = FinalFantasyXSwitches,
		.side_by_side = true, // a fight has no map, and after it the last one is there again
	};
} // namespace GamePanels
