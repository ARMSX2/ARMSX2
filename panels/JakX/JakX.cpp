// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Jak X: Combat Racing, the US disc.
//
// As in the other games of the series, the program is made of many small pieces that are loaded and linked while the game
// runs, and an object says itself what it is: the word before it leads to its type. What stays in one place is the table of
// the program's symbols, whose values lead to everything here. What the game has on its display is a list of items for each
// kind of event, so this goes by the list that is up.

#include "GamePanels/JakXFrame.h"
#include "panels/JakX/Layout.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <numbers>
#include <string>
#include <string_view>

namespace GamePanels
{
	namespace
	{
		constexpr float METRE = 4096; // the unit of the game's world
		constexpr u32 NIL = 0x2e1601; // the symbol that stands for false, and whose value is itself

		// Addresses of the values of symbols: objects the game has one of.
		constexpr u32 PLAYERS = 0x2da580, WORLD = 0x2db0d8, NETWORK = 0x2e2eb8, EVENT = 0x2dd420;
		constexpr u32 NAMES = 0x2dc8bc, SETTINGS = 0x2e4030, RACE = 0x2e83c4, MAPS = 0x2dc9b0, SMALL_MAP = 0x2e7268;
		constexpr u32 MARK_KINDS = 0x2e766c, LEVELS = 0x2e2aa8, PAGES = 0x2e29ac, DRIVERS = 0x2e7558, INFO = 0x2e33a0;
		constexpr u32 VEHICLE_DISPLAY = 0x2e7388, VEHICLE_ITEMS = 0x2e7394, VIEWS = 0x2e8a60, NOTHING = 0x2e1694;
		constexpr u32 HERO_MODE = 0x2db4d8, ADVENTURE = 0x2e8e81;
		// The lists of results that come up after an event, and then stay for a while. Without any of them it is still on.
		constexpr u32 RESULTS[] = {0x2db49c, 0x2db444, 0x2db548, 0x2db0a0, 0x2df0cc, 0x2db5b0, 0x2e7da0, 0x2dede4, 0x2dedf8};
		// And types.
		constexpr u32 LEVELS_TYPE = 0x2e2a84, PAGE_TYPE = 0x2e16d8, TEXTURE_TYPE = 0x2e1d8c, SETTINGS_TYPE = 0x2e2c64;
		constexpr u32 MESH_TYPE = 0x2e1e04, MAP_TYPE = 0x2e3d50, SPRITE_TYPE = 0x2da38c, WEAPON_TYPE = 0x2e5934;
		constexpr u32 CLOCK_TYPE = 0x2e53d8, LAP_TYPE = 0x2da630, RANK_TYPE = 0x2da66c, RACERS_TYPE = 0x2dadbc;
		constexpr u32 SCORE_TYPE = 0x2dab70, SCORES_TYPE = 0x2da794, MEDAL_TYPE = 0x2da620;
		constexpr u32 LEADER_TYPE = 0x2dacfc, BONUS_TYPE = 0x2db39c;

		/// The game's memory with its own rules for objects.
		struct Heap : Memory
		{
			explicit Heap(const Memory& m)
				: Memory(m)
			{
			}

			/// Whether an object is of the type whose symbol has its value here.
			bool Is(u32 object, u32 type) const { return object && Read(object - 4) == Read(type); }

			/// The object at `pointer`, or 0 when it is not of this type.
			u32 Of(u32 pointer, u32 type) const
			{
				const u32 object = Object(pointer);
				return Is(object, type) ? object : 0;
			}

			/// The one object that belongs to a handle, or 0 when it is gone: its place is used again with another number.
			u32 Process(u32 handle) const
			{
				const u32 holder = Object(handle);
				const u32 process = holder ? Object(holder) : 0;
				return process && Read(process + 0x30) == Read(handle + 4) ? process : 0;
			}

			/// Entry `i` of a list of objects, which begins with their number.
			u32 Entry(u32 list, u32 i) const { return Object(list + 0xc + i * 4); }

			bool Named(u32 string, std::string_view name) const
			{
				const u32 text = Object(string);
				return text && Text(text + 4, name);
			}
		};

		// ---- The course ----

		/// Where the picture of the course is in the world: its upper left corner, and how many units a pixel has.
		struct Course
		{
			s32 number = 0; // of the game's own map, from 1, or 0 without one
			u32 mesh = 0; // the road itself, where there is one
			float left = 0, top = 0, unit = 0;
			int width = 0, height = 0; // of the picture
		};

		constexpr int COURSE_SIDE = 1024; // pixels of the longer side
		constexpr int COURSE_RIM = 24;
		constexpr int MAP_SIDE = 128; // of the game's own picture
		constexpr u32 MOST_MAPS = 32, MOST_EDGES = 1024, MOST_SLICES = 1024, MOST_LAPS = 99;
		constexpr u32 EDGE_SIZE = 0x20, EDGE_RIGHT = 0x10; // an edge goes across the road, from its left to its right side

		struct Road
		{
			u32 edges = 0, slices = 0, edge_count = 0, slice_count = 0;

			explicit Road(const Memory& m, u32 mesh)
				: edges(m.Object(mesh + 0x10))
				, slices(m.Object(mesh + 0xc))
				, edge_count(m.Read<u16>(mesh + 4) + 1) // the last one is the first of the next lap
				, slice_count(m.Read<u16>(mesh + 2))
			{
				// That many slices always fit into memory behind the place of an object.
				if (!slices || edge_count > MOST_EDGES || slice_count > MOST_SLICES)
					edge_count = slice_count = 0;
			}
		};

		/// The road of a race is a mesh that the game goes by to see who is ahead. An arena has none, but both have a picture.
		Course FindCourse(const Heap& m)
		{
			Course course;
			const u32 settings = m.Of(SETTINGS, SETTINGS_TYPE), maps = m.Object(MAPS);
			const u32 number = settings ? m.Read(settings + 0x174) : MOST_MAPS;
			if (!maps || number >= MOST_MAPS)
				return course;
			const u32 race = m.Object(RACE);
			if (const u32 mesh = race ? m.Of(race + 0x5c, MESH_TYPE) : 0)
			{
				const Road road(m, mesh);
				float low[2] = {1e9f, 1e9f}, high[2] = {-1e9f, -1e9f};
				for (u32 i = 0; i < road.edge_count * 2; i++)
				{
					for (u32 k = 0; k < 2; k++)
					{
						const float at = m.Read<float>(road.edges + i * EDGE_RIGHT + k * 8);
						low[k] = std::min(low[k], at);
						high[k] = std::max(high[k], at);
					}
				}
				const float wide = high[0] - low[0], tall = high[1] - low[1], side = std::max(wide, tall);
				if (side > 10 * METRE && side < 3e4f * METRE)
				{
					course.unit = side / (COURSE_SIDE - 2 * COURSE_RIM);
					course.left = low[0] - COURSE_RIM * course.unit;
					course.top = low[1] - COURSE_RIM * course.unit;
					course.width = static_cast<int>(wide / course.unit) + 2 * COURSE_RIM;
					course.height = static_cast<int>(tall / course.unit) + 2 * COURSE_RIM;
					course.mesh = mesh;
					course.number = static_cast<s32>(number) + 1;
					return course;
				}
			}
			const u32 map = maps + number * 0x20, corner = m.Object(map);
			const float unit = m.Read<float>(map + 0xc);
			// The ones with a way that only goes along have a picture without a place in the world.
			if (!corner || m.Read(map + 0x10) > 1 || !(unit > 100 && unit < 1e6f))
				return course;
			course.left = m.Read<float>(corner);
			course.top = m.Read<float>(corner + 4);
			course.unit = unit * MAP_SIDE / COURSE_SIDE;
			course.width = course.height = COURSE_SIDE;
			course.number = std::abs(course.left) < 1e9f && std::abs(course.top) < 1e9f ? static_cast<s32>(number) + 1 : 0;
			return course;
		}

		// ---- Who is there ----

		struct Body
		{
			float x = 0, z = 0, ahead_x = 0, ahead_z = 0;

			bool Read(const Heap& m, u32 process)
			{
				const u32 root = process ? m.Object(process + 0xb8) : 0;
				if (!root)
					return false;
				x = m.Memory::Read<float>(root + 0xc);
				z = m.Memory::Read<float>(root + 0x14);
				float q[4];
				for (u32 i = 0; i < 4; i++)
					q[i] = m.Memory::Read<float>(root + 0x1c + i * 4);
				ahead_x = 2 * (q[0] * q[2] + q[3] * q[1]);
				ahead_z = 1 - 2 * (q[0] * q[0] + q[1] * q[1]);
				return std::abs(ahead_x) + std::abs(ahead_z) < 5; // and so no NaN
			}

			s32 Heading() const { return static_cast<s32>(std::lround(std::atan2(ahead_x, -ahead_z) * 180 / std::numbers::pi_v<float>) + 360) % 360; }
		};

		/// A place on the picture of the course, in JAKX_PIXEL of its pixels, or -1 beside it.
		struct Place
		{
			s32 right, down;
		};

		Place PlaceOn(const Course& course, const Body& body)
		{
			const float right = (body.x - course.left) / course.unit, down = (body.z - course.top) / course.unit;
			if (!course.number || !(right >= 0 && right < course.width && down >= 0 && down < course.height))
				return {-1, -1};
			return {static_cast<s32>(right * JAKX_PIXEL), static_cast<s32>(down * JAKX_PIXEL)};
		}

		/// A name in ASCII, four characters to a value with the first lowest. After a '~' come orders of the game: a number and
		/// a letter, for instance to shift what follows.
		void ReadName(const Memory& m, u32 text, s32* to)
		{
			u32 size = 0;
			for (u32 at = text; at < text + 0x20 && size < JAKX_NAME * 4; at++)
			{
				u8 c = m.Read<u8>(at);
				if (!c)
					break;
				if (c == '~')
				{
					do
						c = m.Read<u8>(++at);
					while (at < text + 0x20 && (c == '+' || c == '-' || (c >= '0' && c <= '9')));
				}
				else if (c >= ' ' && c < 0x7f)
				{
					to[size / 4] |= static_cast<s32>(u32(c) << size % 4 * 8);
					size++;
				}
			}
		}

		constexpr u32 PLAYER_COUNT = 24, DRIVER_COUNT = 23, RACER_KINDS = 7, KIND_COUNT = 15, KIND_SIZE = 0x30;
		constexpr u32 VEHICLE_OF = 0xd4; // the handle in a player

		u32 PlayerOf(const Heap& m, u32 players, u32 number) { return number < PLAYER_COUNT ? m.Entry(players, number) : 0; }

		/// Everybody is in a team, without teams alone in one. The game's list of points has one number for each team, what all in it have
		/// together. The page knows how to show that for everybody alone and for the first two teams.
		struct Teams
		{
			s32 points[2]{};
			bool shared = false, known = true;
		};
		Teams ReadTeams(const Heap& m, u32 event, u32 players)
		{
			Teams teams;
			u32 seen = 0;
			for (s32 i = 0; i < std::min<s32>(m.Read<s8>(event + 0xc0), PLAYER_COUNT); i++)
			{
				const u32 number = m.Read<u8>(event + 0xc2 + i), who = PlayerOf(m, players, number);
				if (!who)
					continue;
				const u32 team = m.Read<u8>(who + 0xed), bit = 1u << std::min(team, 31u);
				teams.shared |= (seen & bit) != 0;
				seen |= bit;
				if (team < std::size(teams.points))
					teams.points[team] = std::clamp(teams.points[team] + m.Read<s32>(who + 0xe8), -99999, 99999);
			}
			teams.known = !teams.shared || seen == 3;
			return teams;
		}

		/// The colour that the game gives a player, as the number of the mark on its map. Its own drivers begin at 16.
		s32 ColorOf(u32 number) { return number ? std::clamp(static_cast<s32>(number) - 14, 0, s32(RACER_KINDS)) : 1; }

		/// The marks that the game has on its map now: the cars with their colours, and whatever else there is.
		void ReadMarks(const Heap& m, const Course& course, Frame& f, const u32 (&vehicles)[JAKX_CARS])
		{
			JakXFrame panel{f};
			const u32 small = m.Object(SMALL_MAP), marks = small ? m.Object(small + 0x110) : 0, kinds = m.Object(MARK_KINDS);
			u32 mark = marks && kinds ? m.Object(marks + 0x14) : 0;
			for (int i = 0; mark && i < 100; i++, mark = m.Object(mark))
			{
				const u32 process = m.Process(mark + 8), kind = (m.Read(mark + 0x1c) - kinds) / KIND_SIZE;
				Body body;
				if (kind < 1 || kind >= KIND_COUNT || !body.Read(m, process))
					continue;
				const Place place = PlaceOn(course, body);
				const auto car = std::find(std::begin(vehicles), std::end(vehicles), process);
				if (car != std::end(vehicles) && kind <= RACER_KINDS)
				{
					const auto index = car - std::begin(vehicles);
					panel.setCarRight(index, place.right);
					panel.setCarDown(index, place.down);
					panel.setHeading(index, body.Heading());
					panel.setColour(index, kind);
				}
				else if (place.right >= 0 && panel.others() < JakXFrame::MARKS)
				{
					const u32 index = panel.others()++;
					panel.setMarkRight(index, place.right / JAKX_PIXEL);
					panel.setMarkDown(index, place.down / JAKX_PIXEL);
					panel.setMarkKind(index, kind);
					panel.setMarkHeading(index, kind <= RACER_KINDS ? (body.Heading() * 2 + 22) / 45 : 0);
				}
			}
		}

		// ---- The display ----

		constexpr u32 VISIBLE = 1; // in what is at 0x18 of an item

		/// What one of the round displays has: the number of the weapon's picture and the colour behind it, as the game shows them, and
		/// the rounds.
		void ReadWeapon(const Heap& m, u32 side, u32 vehicle, u32 slot, s32& weapon, s32& rounds)
		{
			rounds = -1;
			// An item that is not on the screen has no picture either.
			if (!(m.Read(side + 0x18) & VISIBLE))
				return;
			const u32 items = m.Object(side + 0x24), field = items ? m.Entry(items, 1) : 0;
			const u32 parts = m.Is(field, WEAPON_TYPE) ? m.Object(field + 0x24) : 0;
			if (!parts)
				return;
			const auto texture = [&](u32 part) {
				const u32 item = m.Entry(parts, part), sprite = m.Is(item, SPRITE_TYPE) ? m.Object(item + 0x24) : 0;
				return sprite ? m.Of(sprite + 0x30, TEXTURE_TYPE) : 0;
			};
			const u32 back = texture(0), icon = texture(1);
			for (u32 i = 0; icon && i < JAKX_WEAPONS; i++)
			{
				if (m.Read(field + 0x58 + i * 4) == icon)
					weapon = static_cast<s32>(i + 1) | (back == m.Read(field + 0x48) ? JAKX_YELLOW : back == m.Read(field + 0x50) ? JAKX_RED : 0);
			}
			// While the display runs through the weapons it has no number.
			const u32 held = vehicle ? m.Process(vehicle + 0x1194 + slot * 8) : 0;
			if (held && m.Read<s32>(vehicle + 0x11dc + slot * 4) <= 0)
				rounds = m.Read<s8>(held + 0xfc);
		}

		/// A share as the game's bars show it, in thousandths.
		s32 Share(float value) { return static_cast<s32>(std::lround(std::clamp(value, 0.0f, 1.0f) * 1000)); }

		constexpr u32 TICKS = 300; // a second

		s32 Milliseconds(s32 ticks) { return static_cast<s32>(s64(ticks) * 1000 / s32(TICKS)); }

		/// The next medal, as the display names it: 0 is bronze, 2 is gold. The points or the seconds for it are in AimCount.
		void ReadMedal(const Heap& m, u32 item, u32 node, u32 player, Frame& f)
		{
			JakXFrame panel{f};
			const u32 info = m.Object(INFO);
			const bool hero = m.Read(HERO_MODE) == ADVENTURE && info && (m.Read(info + 0x43c) & 1);
			const bool timed = m.Read(item + 0x28) != NIL, less = m.Read(node + 0x14) & 0x80000;
			s32 score = m.Read<s32>(player + (panel.event() == s32(JakXEvent::Freeze) ? 0xe8 : 0x154));
			if (timed)
				score /= s32(TICKS);
			const auto wanted = [&](int medal) { return static_cast<s32>(m.Read<float>(node + 0x4c - medal * 8 + hero * 4)); };
			if (less)
				panel.medal() = score < wanted(2) ? 2 : score < wanted(1) ? 1 : 0;
			else
				panel.medal() = score < wanted(0) ? 0 : score < wanted(1) ? 1 : 2;
			panel.aimCount() = std::clamp(wanted(panel.medal()), 0, 99999);
			panel.aim() = timed ? JAKX_SECONDS : JAKX_POINTS;
		}

		constexpr u32 EVENT_DISPLAY = 0xfc; // the handle in an event
		constexpr u32 MOST_ITEMS = 8;

		/// The list of what a display of the game has, or 0.
		u32 ItemsOf(const Heap& m, u32 display)
		{
			const u32 items = display ? m.Object(display + 0x18dc) : 0;
			return items && m.Read(items) <= MOST_ITEMS ? items : 0;
		}

		bool ReadJakX(const Memory& memory, Frame& f)
		{
			JakXFrame panel{f};
			const Heap m(memory);
			// A second player has the other half of the screen. That display is another one.
			if (m.Read(NIL - 1) != NIL || m.Read(VIEWS) != 1)
				return false;
			const u32 event = m.Object(EVENT), world = m.Object(WORLD), players = m.Object(PLAYERS), network = m.Object(NETWORK);
			const u32 settings = m.Of(SETTINGS, SETTINGS_TYPE);
			if (!event || !world || !network || !settings)
				return false;
			const u32 player = m.Entry(players, 0), node = m.Object(world + 0x454);
			// The display of the car comes when the event begins, and the game hides all of it in films and at the end. In the menu of an
			// event it is still there, though it is not drawn, so the page stays.
			const u32 dials = m.Object(VEHICLE_DISPLAY), sides = m.Object(VEHICLE_ITEMS), items = ItemsOf(m, m.Process(event + EVENT_DISPLAY));
			if (!player || m.Read(player + 0xd0) != event || !node || !dials || !sides || !items)
				return false;
			if (m.Read(settings + 0x1ec) != 0 || m.Read(event + 0xbc) != NIL)
				return false;
			for (const u32 results : RESULTS)
			{
				if (m.Read(results) != NIL)
					return false;
			}
			panel.event() = m.Read<u8>(node + 5) + 1;

			const Teams teams = ReadTeams(m, event, players);
			bool listed = false;
			for (u32 i = 0; i < m.Read(items); i++)
			{
				const u32 item = m.Entry(items, i);
				listed |= m.Is(item, RACERS_TYPE) || (m.Is(item, SCORES_TYPE) && !teams.shared);
			}
			// The game's own order. Its numbers are those of the players. In some events there are others that it does not list.
			const s32 count = m.Read<s8>(event + 0xc0);
			if (count < 1 || count > s32(PLAYER_COUNT))
				return false;
			u32 vehicles[JAKX_CARS]{};
			panel.cars() = count;
			const u32 names = m.Object(NAMES);
			for (s32 i = 0; i < count && panel.nearby() < s32(JAKX_CARS); i++)
			{
				const u32 number = m.Read<u8>(event + 0xc2 + i), who = PlayerOf(m, players, number);
				if (!who || m.Read(who + 0xd0) != event || (!listed && who != player))
					continue;
				const s32 rank = m.Read<s8>(who + 0x11e) + 1, driver = m.Read<s8>(world + 0x3bc + number);
				if (rank < 1 || rank > s32(PLAYER_COUNT))
					return false;
				const u32 vehicle = m.Process(who + VEHICLE_OF);
				const u32 index = panel.nearby()++;
				vehicles[index] = vehicle;
				panel.setCarRight(index, -1);
				panel.setCarDown(index, -1);
				panel.setCarRank(index, rank);
				panel.setDriver(index, driver >= 0 && driver < s32(DRIVER_COUNT) ? driver + 1 : 0);
				panel.setOwn(index, who == player);
				panel.setWrecked(index, !vehicle);
				panel.setColour(index, ColorOf(number));
				panel.carScore(index) = std::clamp(m.Read<s32>(who + 0xe8), -99999, 9999999);
				if (names)
					ReadName(m, names + number * 0x60, panel.driverName(index));
			}

			const u32 vehicle = m.Process(player + VEHICLE_OF);
			if (vehicle)
			{
				panel.health() = Share(m.Read<float>(vehicle + 0x2ac));
				panel.boost() = Share(m.Read<float>(vehicle + 0x2bc));
				panel.darkEco() = Share(m.Read<float>(vehicle + 0x2c0));
			}
			ReadWeapon(m, m.Entry(sides, 0), vehicle, 0, panel.held(), panel.clip());
			ReadWeapon(m, m.Entry(sides, 1), vehicle, 1, panel.equipped(), panel.reserve());

			// The clock of an event stands still in its menu.
			const s32 ticks = m.Read<s32>(network + 0xa8) - m.Read<s32>(world + 0x3dc) - m.Read<s32>(world + 0x3e0) - m.Read<s32>(event + 0xdc);
			for (u32 i = 0; i < m.Read(items); i++)
			{
				const u32 item = m.Entry(items, i);
				if (!item || !(m.Read(item + 0x18) & VISIBLE))
					continue;
				if (m.Is(item, RANK_TYPE))
				{
					panel.shown() |= SHOWS_RANK;
					panel.rank() = m.Read<s8>(player + 0x11e) + 1;
				}
				else if (m.Is(item, LAP_TYPE))
				{
					panel.shown() |= SHOWS_LAP;
					// It says only for some events how many there are.
					panel.laps() = m.Read(item + 0x28) == NIL ? 0 : std::min<u32>(m.Read<u8>(world + 0x411), MOST_LAPS);
					panel.lap() = std::clamp<s32>(m.Read<s8>(player + 0x1d8) + 1, 1, panel.laps() ? panel.laps() : MOST_LAPS);
				}
				else if (m.Is(item, CLOCK_TYPE))
				{
					panel.shown() |= SHOWS_CLOCK;
					// In a freeze rally it is told the time without the seconds that it stood still. Otherwise it goes by the event's clock
					// itself, up from nothing or down from the minutes that were chosen.
					const bool told = m.Read(item + 0x30) != NIL, down = !told && m.Read(item + 0x2c) == NIL;
					const s32 passed = told ? m.Read<s32>(item + 0x40) : std::max(ticks, 0);
					const s32 shown = std::clamp(down ? m.Read<u8>(world + 0x411) * 60 * s32(TICKS) - passed : passed, 0, s32(TICKS) * 35999);
					panel.lapTime() = Milliseconds(shown);
					panel.shown() |= shown < m.Read<s32>(item + 0x38) ? JAKX_LAST_SECONDS : 0;
				}
				else if (m.Is(item, SCORE_TYPE))
				{
					panel.shown() |= SHOWS_POINTS;
					panel.score() = m.Read<s32>(player + 0xe8);
				}
				else if (m.Is(item, SCORES_TYPE) && !teams.shared)
					panel.shown() |= JAKX_SHOWS_SCORES;
				else if (m.Is(item, SCORES_TYPE) && teams.known)
				{
					const u32 own = m.Read<u8>(player + 0xed) != 0;
					panel.aim() = JAKX_TEAMS;
					panel.score() = teams.points[own];
					panel.aimCount() = teams.points[1 - own];
					panel.medal() = own + 1;
				}
				else if (m.Is(item, RACERS_TYPE))
					panel.shown() |= JAKX_SHOWS_RACERS;
				else if (m.Is(item, BONUS_TYPE))
				{
					// What a hit counts more with each lap.
					panel.shown() |= JAKX_SHOWS_BONUS;
					panel.lap() = std::clamp((m.Read<s8>(player + 0x1d8) + 1) * m.Read<s8>(player + 0xf5), 0, 999);
				}
				else if (m.Is(item, LEADER_TYPE))
				{
					// The best of the others, and whether that is the first of all.
					const u32 first = m.Read<u8>(event + 0xc2), number = first < PLAYER_COUNT && m.Entry(players, first) != player ? first : m.Read<u8>(event + 0xc3);
					if (const u32 who = count > 1 ? PlayerOf(m, players, number) : 0)
					{
						panel.aim() = number == first ? JAKX_LEADER : JAKX_SECOND;
						panel.aimCount() = std::clamp(m.Read<s32>(who + 0xe8), -99999, 99999);
						panel.medal() = ColorOf(number);
					}
				}
				else if (m.Is(item, MEDAL_TYPE))
					ReadMedal(m, item, node, player, f);
			}

			const Course course = FindCourse(m);
			if (course.number)
			{
				// The faces of those who drive belong to the scene. They go by the players' numbers here, as the list above is in the order of
				// the race, and the game sorts it in every update.
				u32 drivers = 0;
				for (u32 number = 0; number < PLAYER_COUNT; number++)
				{
					if (const u32 who = PlayerOf(m, players, number); who && m.Read(who + 0xd0) == event)
						drivers = drivers * 31 + m.Read<u8>(world + 0x3bc + number);
				}
				panel.scene() = course.number | (drivers & 0x3ffff) << 8 | (course.mesh ? 0x80 : 0);
				panel.mapSide() = static_cast<s32>(std::lround(course.unit * COURSE_SIDE / METRE));
				ReadMarks(m, course, f, vehicles);
			}
			return true;
		}

		// ---- Off the game's screen ----

		/// A display draws as many texts and pictures as these two numbers say. With their highest bit they are below 0, and it draws none.
		/// It goes on otherwise, because some of what it has also makes the sounds that belong to it.
		void Hide(const Memory& m, u32 display, u32 items, std::vector<Switch>& switches)
		{
			constexpr u32 hidden = 0x80000000;
			for (const u32 address : {display + 0x18cc, display + 0x18d0})
			{
				const u32 now = m.Read(address), own = now & ~hidden;
				if (own <= 64)
					switches.push_back({items, address, 0xffffffff, own | hidden, own, now != own});
			}
		}

		std::vector<Switch> JakXSwitches(const Memory& memory)
		{
			const Heap m(memory);
			const u32 event = m.Object(EVENT), dials = m.Object(VEHICLE_DISPLAY), map = m.Object(MAP_TYPE);
			if (m.Read(NIL - 1) != NIL)
				return {};
			// The map is an object with a method that draws it. Instead of it goes the function that does nothing.
			constexpr u32 method = 16 + 24 * 4, draw = 0xabb354;
			const Switch word{Bit(Item::Map), map + method, 0xffffffff, m.Read(NOTHING), draw, false, map + 4};
			std::vector<Switch> switches = FixedSwitches(m, {&word, 1});
			if (dials)
				Hide(m, dials, Bit(Item::Health) | Bit(Item::Energy) | Bit(Item::Magic) | Bit(Item::Weapon) | Bit(Item::Ammunition), switches);
			constexpr struct
			{
				u32 type;
				Item item;
			} kinds[] = {{RANK_TYPE, Item::Rank}, {LAP_TYPE, Item::Lap}, {CLOCK_TYPE, Item::Clock}, {SCORE_TYPE, Item::Score}, {SCORES_TYPE, Item::Party},
				{RACERS_TYPE, Item::Party}, {MEDAL_TYPE, Item::Goal}, {BONUS_TYPE, Item::Lap}, {LEADER_TYPE, Item::Goal}};
			const u32 display = event ? m.Process(event + EVENT_DISPLAY) : 0, items = ItemsOf(m, display);
			u32 all = 0;
			for (u32 i = 0; items && i < m.Read(items); i++)
			{
				const auto kind = std::find_if(std::begin(kinds), std::end(kinds), [&, item = m.Entry(items, i)](const auto& k) { return m.Is(item, k.type); });
				// With something that the page does not know, all of it stays.
				if (kind == std::end(kinds) || (kind->type == SCORES_TYPE && !ReadTeams(m, event, m.Object(PLAYERS)).known))
					return switches;
				all |= Bit(kind->item);
			}
			if (all)
				Hide(m, display, all, switches);
			return switches;
		}

		// ---- Pictures: the course ----

		constexpr u32 FILL = 0xffa2a4bc, EDGE = 0xff14161c, START = 0xff2fb02f; // as in the game's own maps

		struct Point
		{
			float x, y;
		};

		/// The road from edge to edge, in pixels of the picture, two corners for each. The first edge is where a lap starts.
		struct Plan
		{
			s32 width, height;
			u32 edges, slices;
		};

		/// The textures that a page of the game has are in graphics memory only while the game draws with them, so this copies
		/// what it sends there. It keeps the words in main memory to send them again, and sends whole rows of blocks.
		struct Entry
		{
			u32 sheet, words; // of all that is sent of this page: where in the copy it begins, and how much it is
			u32 width, height, depth, pixels, palette;
		};

		constexpr u32 PAGE_SENT = 128; // 32-bit pixels in a row of what the game sends
		constexpr u32 LEVEL_COUNT = 18; // besides the one that is always there and comes last
		constexpr u32 LEVEL_PAGES = 16;

		u32 PageOf(const Heap& m, u32 level, u32 i)
		{
			const u32 levels = m.Of(LEVELS, LEVELS_TYPE);
			return levels ? m.Of(levels + 0x220 + level * 0x5a0 + 0x100 + i * 4, PAGE_TYPE) : 0;
		}

		u32 TextureOf(const Heap& m, u32 page, u32 i) { return i < std::min(m.Read(page + 0xc), 512u) ? m.Of(page + 0x7c + i * 4, TEXTURE_TYPE) : 0; }

		/// Copies one texture, with its page when that is not the last one that was copied.
		bool Copy(const Heap& m, u32 page, u32 texture, std::vector<Entry>& entries, Buffer& sent, u32& last)
		{
			// A page comes in up to three parts, and these textures are in the first.
			const u32 from = m.Object(page + 0x18), start = m.Read(page + 0x20) * 4, words = (m.Read(page + 0x1c) + 0x7ff) & ~0x7ffu;
			constexpr u32 indices_8 = 0x13, indices_4 = 0x14;
			const u32 format = m.Read<u8>(texture + 6), width = m.Read<u16>(texture), height = m.Read<u16>(texture + 2);
			if (!from || words > 0x20000 || from + words * 4 > MEMORY_SIZE || (format != indices_8 && format != indices_4) || width > 128 || height > 128)
				return false;
			if (page != last)
			{
				sent.insert(sent.end(), m.bytes.begin() + from, m.bytes.begin() + from + words * 4);
				last = page;
			}
			entries.push_back({static_cast<u32>(sent.size()) - words * 4, words * 4, width, height, format == indices_8 ? 8u : 4u,
				m.Read<u16>(texture + 0xa) * 256u - start, m.Read<u16>(texture + 0x18) * 256u - start});
			return true;
		}

		void Pack(const std::vector<Entry>& entries, const Buffer& sent, Buffer& data)
		{
			const size_t head = entries.size() * sizeof(Entry);
			data.resize(head + sent.size());
			std::memcpy(data.data(), entries.data(), head);
			std::memcpy(data.data() + head, sent.data(), sent.size());
		}

		/// The textures of such a copy, one after the other.
		class Unpacked
		{
		public:
			Unpacked(Bytes data, size_t count)
				: m_entries(count)
				, m_sent(data.size() >= count * sizeof(Entry) ? data.subspan(count * sizeof(Entry)) : Bytes())
			{
				if (!m_sent.empty())
					std::memcpy(m_entries.data(), data.data(), count * sizeof(Entry));
			}

			const Entry& operator[](size_t i) const { return m_entries[i]; }

			bool Decode(size_t i, std::vector<u32>& image)
			{
				const Entry& e = m_entries[i];
				if (!e.width || !e.height || e.sheet > m_sent.size() || e.words > m_sent.size() - e.sheet)
					return false;
				if (m_graphics.empty() || m_sheet != e.sheet)
					m_graphics = InGraphics(m_sent.subspan(e.sheet, e.words), PAGE_SENT);
				m_sheet = e.sheet;
				if (e.pixels >= m_graphics.size() || e.palette >= m_graphics.size())
					return false;
				Texture t{"", static_cast<int>(e.width), static_cast<int>(e.height), static_cast<int>(e.depth), Layout::Local, 0, 0};
				t.stride = PAGE_SENT;
				return GamePanels::Decode(t, Bytes(m_graphics).subspan(e.pixels), Bytes(m_graphics).subspan(e.palette), [&](const char*, int, int, int, const std::vector<u32>& pixels) {
					image = pixels;
					return true;
				});
			}

		private:
			std::vector<Entry> m_entries;
			Bytes m_sent;
			Buffer m_graphics;
			u32 m_sheet = 0;
		};

		/// The road as the game goes by it, or in an arena the picture of the game's own small map.
		bool GatherCourse(Bytes memory, Buffer& data)
		{
			const Heap m(Memory{memory});
			const Course course = FindCourse(m);
			if (!course.number)
				return false;
			if (course.mesh)
			{
				const Road road(m, course.mesh);
				const Plan plan{course.width, course.height, road.edge_count, road.slice_count};
				std::vector<Point> points;
				for (u32 i = 0; i < road.edge_count * 2; i++)
				{
					const u32 at = road.edges + i * EDGE_RIGHT;
					points.push_back({(m.Read<float>(at) - course.left) / course.unit, (m.Read<float>(at + 8) - course.top) / course.unit});
				}
				const size_t corners = points.size() * sizeof(Point);
				data.resize(sizeof(plan) + corners + road.slice_count * 4);
				std::memcpy(data.data(), &plan, sizeof(plan));
				std::memcpy(data.data() + sizeof(plan), points.data(), corners);
				std::memcpy(data.data() + sizeof(plan) + corners, memory.data() + road.slices, road.slice_count * 4);
				return true;
			}
			const u32 small = m.Object(SMALL_MAP), texture = small ? m.Of(small + 0xf8, TEXTURE_TYPE) : 0;
			for (u32 i = 0; texture && i < LEVEL_COUNT * LEVEL_PAGES; i++)
			{
				const u32 page = PageOf(m, i / LEVEL_PAGES, i % LEVEL_PAGES);
				for (u32 k = 0; page && k < std::min(m.Read(page + 0xc), 8u); k++)
				{
					if (TextureOf(m, page, k) != texture)
						continue;
					std::vector<Entry> entries;
					Buffer sent;
					u32 last = 0;
					if (!Copy(m, page, texture, entries, sent, last))
						return false;
					const Plan plan{COURSE_SIDE, COURSE_SIDE, 0, 0};
					Pack(entries, sent, data);
					data.insert(data.begin(), reinterpret_cast<const u8*>(&plan), reinterpret_cast<const u8*>(&plan + 1));
					return true;
				}
			}
			return false;
		}

		/// Spreads each value over its neighbours in a row or in a column, as far as `reach` to both sides.
		void Spread(std::vector<float>& plane, int count, int step, int lines, int line_step, int reach)
		{
			std::vector<float> row(count);
			for (int k = 0; k < lines; k++)
			{
				float* at = &plane[static_cast<size_t>(k) * line_step];
				float sum = 0;
				for (int i = -reach; i < count; i++)
				{
					if (i + reach < count)
						sum += at[static_cast<size_t>(i + reach) * step];
					if (i - reach > 0)
						sum -= at[static_cast<size_t>(i - reach - 1) * step];
					if (i >= 0)
						row[i] = sum / static_cast<float>(2 * reach + 1);
				}
				for (int i = 0; i < count; i++)
					at[static_cast<size_t>(i) * step] = row[i];
			}
		}

		/// Sets what lies within the four corners.
		void Fill(std::vector<float>& plane, int width, int height, const Point (&corners)[4])
		{
			float top = corners[0].y, bottom = top;
			for (const Point& p : corners)
			{
				top = std::min(top, p.y);
				bottom = std::max(bottom, p.y);
			}
			for (int y = std::max(static_cast<int>(top), 0); y <= std::min(static_cast<int>(bottom), height - 1); y++)
			{
				// The form is without dents but for crossed corners, which do no harm.
				const float line = static_cast<float>(y) + 0.5f;
				float from = 1e9f, until = -1e9f;
				for (int i = 0; i < 4; i++)
				{
					const Point &a = corners[i], &b = corners[(i + 1) % 4];
					if ((a.y <= line) == (b.y <= line))
						continue;
					const float x = a.x + (b.x - a.x) * (line - a.y) / (b.y - a.y);
					from = std::min(from, x);
					until = std::max(until, x);
				}
				for (int x = std::max(static_cast<int>(from + 0.5f), 0); x < std::min(static_cast<int>(until + 0.5f), width); x++)
					plane[static_cast<size_t>(y) * width + x] = 1;
			}
		}

		/// How much of `over` lies on `under`, from 0 to 1.
		u32 Blend(u32 under, u32 over, float share)
		{
			u32 color = 0;
			for (int shift = 0; shift < 32; shift += 8)
			{
				const float a = static_cast<float>(under >> shift & 255), b = static_cast<float>(over >> shift & 255);
				color |= static_cast<u32>(std::lround(a + (b - a) * share)) << shift;
			}
			return color;
		}

		/// Where the picture has something in it, as the page wants to know it: the corner, the width and the height, in pixels.
		struct Extents
		{
			float left, top, width, height;
		};

		bool DrawRoad(Bytes data, const Plan& plan, const Publish& publish)
		{
			const size_t corners = plan.edges * 2 * sizeof(Point);
			if (plan.edges > MOST_EDGES || plan.slices > MOST_SLICES || data.size() != corners + plan.slices * 4 || plan.width < COURSE_RIM || plan.height < COURSE_RIM ||
				plan.width > COURSE_SIDE + 2 || plan.height > COURSE_SIDE + 2)
				return false;
			std::vector<Point> points(plan.edges * 2);
			std::memcpy(points.data(), data.data(), corners);
			for (const Point& p : points)
			{
				if (!(std::abs(p.x) < 4096 && std::abs(p.y) < 4096))
					return false;
			}
			const int w = plan.width, h = plan.height;
			std::vector<float> plane(static_cast<size_t>(w) * h);
			for (u32 i = 0; i < plan.slices; i++)
			{
				const u32 both = Word(&data[corners + i * 4]), a = both & 0xffff, b = both >> 16;
				if (a < plan.edges && b < plan.edges)
					Fill(plane, w, h, {points[a * 2], points[a * 2 + 1], points[b * 2 + 1], points[b * 2]});
			}
			// The game's road has corners where its picture is round. Where half of what is around a place is road, there is road.
			for (int i = 0; i < 3; i++)
			{
				Spread(plane, w, 1, h, w, 3);
				Spread(plane, h, w, w, 1, 3);
			}
			std::vector<u32> image(plane.size());
			for (size_t i = 0; i < image.size(); i++)
			{
				const float road = std::clamp((plane[i] - 0.5f) * 8 + 0.5f, 0.0f, 1.0f), rim = std::clamp((plane[i] - 0.06f) * 10, 0.0f, 1.0f);
				if (rim > 0)
					image[i] = (Blend(EDGE, FILL, road) & 0xffffff) | static_cast<u32>(rim * 255) << 24;
			}
			// The line where a lap starts, across the road.
			const Point a = points[0], b = points[1];
			const float length = std::hypot(b.x - a.x, b.y - a.y);
			for (int y = 0; length > 1 && y < h; y++)
			{
				for (int x = 0; x < w; x++)
				{
					const float px = static_cast<float>(x) + 0.5f - a.x, py = static_cast<float>(y) + 0.5f - a.y;
					const float along = (px * (b.x - a.x) + py * (b.y - a.y)) / length, beside = std::abs(px * (b.y - a.y) - py * (b.x - a.x)) / length;
					if (along >= 0 && along <= length && beside < 6)
						image[static_cast<size_t>(y) * w + x] = Blend(image[static_cast<size_t>(y) * w + x], START, std::min(6 - beside, 1.0f));
				}
			}
			return publish("course", w, h, -1, image) && PublishNumbers(publish, "ground", std::vector{Extents{0, 0, static_cast<float>(w), static_cast<float>(h)}});
		}

		/// The game's picture of an arena, as large as the ones of the roads. It is drawn soft, so a larger one stays without steps.
		bool DrawArena(Bytes data, const Publish& publish)
		{
			std::vector<u32> image;
			if (Unpacked textures(data, 1); !textures.Decode(0, image) || image.size() != MAP_SIDE * MAP_SIDE)
				return false;
			constexpr int k = COURSE_SIDE / MAP_SIDE;
			int left = MAP_SIDE, top = MAP_SIDE, right = 0, bottom = 0;
			std::vector<float> planes[4];
			for (auto& plane : planes)
				plane.resize(COURSE_SIDE * COURSE_SIDE);
			for (int i = 0; i < MAP_SIDE * MAP_SIDE; i++)
			{
				const u32 c = image[i];
				const int x = i % MAP_SIDE, y = i / MAP_SIDE;
				if (c >> 24 > 24)
				{
					left = std::min(left, x);
					right = std::max(right, x + 1);
					top = std::min(top, y);
					bottom = std::max(bottom, y + 1);
				}
				const float share = static_cast<float>(c >> 24) / 255;
				for (int at = 0; at < k * k; at++)
				{
					const size_t to = static_cast<size_t>(y * k + at / k) * COURSE_SIDE + x * k + at % k;
					for (int n = 0; n < 3; n++)
						planes[n][to] = static_cast<float>(c >> n * 8 & 255) * share;
					planes[3][to] = share;
				}
			}
			if (right <= left || bottom <= top)
				return false;
			for (auto& plane : planes)
			{
				for (int i = 0; i < 2; i++)
				{
					Spread(plane, COURSE_SIDE, 1, COURSE_SIDE, COURSE_SIDE, k / 2);
					Spread(plane, COURSE_SIDE, COURSE_SIDE, COURSE_SIDE, 1, k / 2);
				}
			}
			std::vector<u32> large(COURSE_SIDE * COURSE_SIDE);
			for (size_t i = 0; i < large.size(); i++)
			{
				const float share = planes[3][i];
				if (share < 0.004f)
					continue;
				for (int n = 0; n < 3; n++)
					large[i] |= static_cast<u32>(std::min(planes[n][i] / share, 255.0f)) << n * 8;
				large[i] |= static_cast<u32>(std::min(share, 1.0f) * 255) << 24;
			}
			const auto scaled = [](int v) { return static_cast<float>(v * k); };
			return publish("course", COURSE_SIDE, COURSE_SIDE, -1, large) &&
				   PublishNumbers(publish, "ground", std::vector{Extents{scaled(left), scaled(top), scaled(right - left), scaled(bottom - top)}});
		}

		bool DrawCourse(Bytes data, const Publish& publish)
		{
			Plan plan;
			if (data.size() < sizeof(plan))
				return false;
			std::memcpy(&plan, data.data(), sizeof(plan));
			return plan.edges ? DrawRoad(data.subspan(sizeof(plan)), plan, publish) : DrawArena(data.subspan(sizeof(plan)), publish);
		}

		// ---- Pictures: the drivers and the display ----

		/// The faces of those who are in the event, each in two textures, one above the other.
		bool GatherFaces(Bytes memory, Buffer& data)
		{
			const Heap m(Memory{memory});
			const u32 event = m.Object(EVENT), world = m.Object(WORLD), drivers = m.Object(DRIVERS), pages = m.Object(PAGES);
			if (!event || !world || !drivers || !pages)
				return false;
			std::vector<Entry> entries;
			Buffer sent;
			u32 last = 0;
			std::vector<u32> numbers;
			const s32 count = std::min<s32>(m.Read<s8>(event + 0xc0), JAKX_CARS);
			for (s32 i = 0; i < count; i++)
			{
				const u32 number = m.Read<u8>(event + 0xc2 + i), driver = number < PLAYER_COUNT ? m.Read<u8>(world + 0x3bc + number) : DRIVER_COUNT;
				const u32 description = driver < DRIVER_COUNT ? m.Entry(drivers, driver) : 0;
				if (!description || std::find(numbers.begin(), numbers.end(), driver) != numbers.end())
					continue;
				for (u32 part = 0; part < 2; part++)
				{
					const u32 id = m.Read(description + 0x10 + part * 4);
					const u32 page = id >> 20 < std::min(m.Read(pages), 0x1000u) ? m.Of(pages + 4 + (id >> 20) * 0xc + 4, PAGE_TYPE) : 0;
					const u32 texture = page ? TextureOf(m, page, id >> 8 & 0xfff) : 0;
					if (!Copy(m, page, texture, entries, sent, last))
						return false;
				}
				numbers.push_back(driver);
			}
			if (numbers.empty())
				return false;
			Pack(entries, sent, data);
			const u32 size = static_cast<u32>(numbers.size());
			data.insert(data.begin(), reinterpret_cast<const u8*>(numbers.data()), reinterpret_cast<const u8*>(numbers.data() + size));
			data.insert(data.begin(), reinterpret_cast<const u8*>(&size), reinterpret_cast<const u8*>(&size + 1));
			return true;
		}

		bool DrawFaces(Bytes data, const Publish& publish)
		{
			const u32 count = data.size() >= 4 ? Word(data.data()) : 0;
			if (!count || count > JAKX_CARS || data.size() < 4 + count * 4)
				return false;
			Unpacked textures(data.subspan(4 + count * 4), count * 2);
			for (u32 i = 0; i < count; i++)
			{
				std::vector<u32> image, lower;
				if (!textures.Decode(i * 2, image) || !textures.Decode(i * 2 + 1, lower) || textures[i * 2].width != textures[i * 2 + 1].width)
					return false;
				image.insert(image.end(), lower.begin(), lower.end());
				const std::string name = "face" + std::to_string(Word(&data[4 + i * 4]) + 1);
				const int width = static_cast<int>(textures[i * 2].width);
				if (!publish(name.c_str(), width, static_cast<int>(image.size()) / width, -1, image))
					return false;
			}
			return true;
		}

		/// The pictures of the display. The weapons are in the order that the display itself has them in, which the numbers in
		/// Held and Equipped count from 1.
		struct Named
		{
			const char* name;
			const char* texture;
		};
		constexpr Named DISPLAY[] = {{"weapon1", "hud-w-peashooter-01"}, {"weapon3", "hud-w-chain-gun-01"}, {"weapon4", "hud-w-coil-gun-01"},
			{"weapon5", "hud-w-tracking-missile-double-01"}, {"weapon6", "hud-w-tracking-missile-quad-01"}, {"weapon7", "hud-w-skullsplitter-01"},
			{"weapon8", "hud-w-fragmentation-01"}, {"weapon9", "hud-w-suc-seeker-01"}, {"weapon10", "hud-w-sup-suc-seeker-01"},
			{"weapon11", "hud-w-chickendrone-01"}, {"weapon12", "hud-w-homing-drone-01"}, {"weapon13", "hud-w-mine-magna-01"}, {"weapon14", "hud-w-mine-01"},
			{"weapon15", "hud-w-smokescreen-01"}, {"weapon16", "hud-w-pcell-01"}, {"weapon17", "hud-w-smokescreen-electric-01"}, {"weapon18", "hud-w-oilslick-01"},
			{"weapon19", "hud-w-stelnova-01"}, {"weapon20", "hud-w-firewall-01"}, {"weapon21", "hud-w-angrybot-01"}, {"weapon22", "hud-w-dumbbot-01"},
			{"weapon23", "hud-w-turbozap-01"}, {"weapon24", "hud-w-ultraturbo-01"}, {"weapon25", "hud-w-lilbuddy-01"}, {"weapon26", "hud-w-demondrone-01"},
			{"weapon27", "hud-w-shield-deflexor-01"}, {"weapon28", "hud-w-shield-deathtouch-01"}, {"weapon29", "hud-w-earthshaker-01"},
			{"field", "hud-display-weapon-field"}, {"yellow", "hud-display-weapon-field-yellow"}, {"red", "hud-display-weapon-field-red"},
			{"medal0", "is-medal-bronze-01"}, {"medal1", "is-medal-silver-01"}, {"medal2", "is-medal-gold-01"}};

		bool GatherDisplay(Bytes memory, Buffer& data)
		{
			const Heap m(Memory{memory});
			for (u32 i = 0; i < LEVEL_PAGES; i++)
			{
				const u32 page = PageOf(m, LEVEL_COUNT, i);
				if (!page || !m.Named(page + 4, "level-default-minimap"))
					continue;
				std::vector<Entry> entries(std::size(DISPLAY));
				std::vector<Entry> found;
				Buffer sent;
				u32 last = 0;
				for (u32 k = 0; k < std::min(m.Read(page + 0xc), 512u); k++)
				{
					const u32 texture = TextureOf(m, page, k);
					for (size_t n = 0; texture && n < std::size(DISPLAY); n++)
					{
						if (m.Named(texture + 0x24, DISPLAY[n].texture) && Copy(m, page, texture, found, sent, last))
							entries[n] = found.back();
					}
				}
				if (sent.empty())
					return false;
				Pack(entries, sent, data);
				return true;
			}
			return false;
		}

		bool DrawDisplay(Bytes data, const Publish& publish)
		{
			Unpacked textures(data, std::size(DISPLAY));
			for (size_t i = 0; i < std::size(DISPLAY); i++)
			{
				std::vector<u32> image;
				if (textures.Decode(i, image) && !publish(DISPLAY[i].name, static_cast<int>(textures[i].width), static_cast<int>(textures[i].height), -1, image))
					return false;
			}
			return true;
		}

		constexpr Drawing COURSE = {GatherCourse, DrawCourse}, FACES = {GatherFaces, DrawFaces}, DIALS = {GatherDisplay, DrawDisplay};

		constexpr Texture Drawn(const char* name, const Drawing& drawing) { return {name, 0, 0, 4, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &drawing}; }

		// The page asks for the first two again with every event. The letters are where the game keeps them in graphics memory.
		constexpr Texture TEXTURES[] = {Drawn("course", COURSE), Drawn("faces", FACES), Drawn("display", DIALS),
			{"letters", 256, 416, 4, Layout::HighHalf, 0x23c000, 0x3fc000, 0x2a3d94e3, 0xcc1e5225, 256}};
	} // namespace

	constexpr Panel JakXPanel = {
		.read = ReadJakX,
		.memory = TEXTURES,
		.switches = JakXSwitches,
	};
} // namespace GamePanels
