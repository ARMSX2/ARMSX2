// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Scarface: The World Is Yours, the US and European discs.

#include "GamePanels/MarkerFrame.h"
#include "GamePanels/ScarfaceFrame.h"
#include "panels/Scarface/Layout.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <limits>
#include <numbers>
#include <string_view>
#include <utility>

namespace GamePanels
{
	namespace
	{
		struct Program
		{
			u32 building, map_ready, player, loading, map_marks, show_marks;
			u32 objects, last, values, region, next_region, pictures;
			u32 display, icons, icons_end, maps, classes;
		};
		constexpr Program US{
			0x807e78, 0x807e7c, 0x8089f8, 0x8099c4, 0x809b04, 0x809b08,
			0x80a574, 0x80a578, 0x80a66c, 0x80a758, 0x80a75c, 0x80ad9c,
			0x81dfe8, 0x81ee40, 0x81ee44, 0x82eac0, 0};
		constexpr Program EUROPE{
			0x808d38, 0x808d3c, 0x8098fc, 0x80a8bc, 0x80a9fc, 0x80aa00,
			0x80b454, 0x80b458, 0x80b54c, 0x80b638, 0x80b63c, 0x80bc7c,
			0x81edb8, 0x81fc10, 0x81fc14, 0x82f890, 0x1080};

		struct GameMemory : Memory
		{
			const Program& program;
			// All of the game's class tables moved by the same amount.
			u32 Tag(u32 at) const { return Read(at) - program.classes; }
		};

		/// The game's classes, by the address of their tables of functions, which is the first word of every object.
		enum class Class : u32
		{
			Character = 0x7de510,
			Heat = 0x7ec0a0,
			Balls = 0x7ec2d0,
			Health = 0x7ec3f0,
			Dialog = 0x7ecae0,
			MapIcon = 0x7ecd10,
			Weapon = 0x7e61f0,
			Product = 0x7e9820,
			Money = 0x7e9930,
			Map = 0x7f9230,
			Circle = 0x7f9390,
			Frame = 0x7f94a0,
			Track = 0x7ff430,
		};

		bool Within(float value, float low, float high) { return value >= low && value <= high; }

		/// The game gives its objects a number each, which it keeps in place of a pointer because the object can go away. The
		/// number is taken again only with other upper bits. 0 when the object is gone.
		u32 Numbered(const GameMemory& m, u32 number)
		{
			constexpr u32 PLACES = 6000;
			const u32 place = number & 0x3fff, table = m.Object(m.program.objects);
			if (!number || number > m.Read(m.program.last) || place >= PLACES || !table || m.Read(table + place * 8 + 4) != number)
				return 0;
			return m.Object(table + place * 8);
		}

		// ---- The numbers of the game's display ----

		/// What the display shows is in a table, where each number has a place that the game's scripts call by its name.
		enum class Value : u32
		{
			CleanCash = 13,
			DirtyCash = 14,
			Product = 18,
			CopHeat = 32,
			MostCopHeat = 33,
			GangHeat = 34,
			MostGangHeat = 35,
			Health = 37,
			MostHealth = 38,
			VehicleHealth = 39,
			MostVehicleHealth = 40,
			Balls = 73,
			MostBalls = 74,
			InVehicle = 119,
			VehicleKind = 120,
			InRage = 121,
			Weapon = 124,
			Rounds = 125,
			SpareRounds = 126,
			Grenades = 127,
		};

		class Values
		{
		public:
			explicit Values(const GameMemory& m)
				: m(m)
			{
				const u32 all = m.Object(m.program.values);
				table = all ? m.Object(all + 0x14) : 0;
			}

			bool Found() const { return table != 0; }

			/// A number with a fraction, or NaN when it is not one.
			float operator[](Value value) const
			{
				const u32 entry = table + 4 + static_cast<u32>(value) * 8, at = m.Object(entry);
				return at && m.Read<u8>(entry + 4) == 1 ? m.Read<float>(at) : NAN;
			}

			/// A whole number from 0 to most, or -1 when it is not one.
			s32 Whole(Value value, s32 most) const
			{
				const u32 entry = table + 4 + static_cast<u32>(value) * 8, at = m.Object(entry);
				const s32 number = at && !m.Read<u8>(entry + 4) ? m.Read<s32>(at) : -1;
				return number >= 0 && number <= most ? number : -1;
			}

			/// One value as thousandths of another, or -1 when they do not go together.
			s32 Part(Value value, Value most) const
			{
				const float part = (*this)[value] / (*this)[most];
				return Within(part, 0, 1.001f) && (*this)[most] > 0 ? static_cast<s32>(std::min(std::lround(part * 1000), 1000l)) : -1;
			}

		private:
			const GameMemory& m;
			u32 table = 0;
		};

		// ---- The parts of the game's display ----

		/// Finds the parts of the display. Each has a class and a number that stands for its name. There are none of them in the
		/// pause menu, in the front end and while something is loaded.
		struct Display
		{
			static constexpr u8 VISIBLE = 16;

			explicit Display(const GameMemory& m)
				: m(m)
			{
				const u32 display = m.Object(m.program.display);
				if (!display)
					return;
				// The ones of the running game, and the ones that are always there.
				for (const u32 list : {display + 8, display + 0x18})
				{
					const u32 first = m.Object(list), end = m.Read(list + 4);
					if (!first || end < first || end - first > 128 * 4)
						continue;
					for (u32 at = first; at < end; at += 4)
					{
						if (const u32 part = m.Object(at))
							Note(part);
					}
				}
			}

			void Note(u32 part)
			{
				const u32 name = m.Read(part + 0xc);
				switch (static_cast<Class>(m.Tag(part)))
				{
					case Class::Health:
						health = part;
						break;
					case Class::Balls:
						balls = part;
						break;
					case Class::Heat:
						(name == 0xae97cee8 ? cops : gangs) = part;
						break;
					case Class::Weapon:
						weapon = part;
						break;
					case Class::Money:
						(name == 0xaccbfd21 ? dirty : clean) = part;
						break;
					case Class::Product:
						product = part;
						break;
					case Class::Map:
						map = part;
						break;
					case Class::Circle:
						circles.push_back(part);
						break;
					case Class::Frame:
						frame = part;
						break;
					case Class::Dialog:
						dialog = part;
						break;
					default:
						break;
				}
			}

			/// Whether the game has a part on its screen, or would have it there as soon as its number changes. Its health, for
			/// instance, is faded out while it is full.
			bool Shows(u32 part) const
			{
				constexpr u8 LOADED = 4, RUNNING = 8;
				return part && (m.Read<u8>(part + 0x64) & (LOADED | RUNNING | VISIBLE)) == (LOADED | RUNNING | VISIBLE);
			}

			const GameMemory& m;
			u32 health = 0, balls = 0, cops = 0, gangs = 0, weapon = 0, dirty = 0, clean = 0, product = 0, map = 0, frame = 0, dialog = 0;
			std::vector<u32> circles;
		};

		// ---- The map ----

		// All maps of the game have the same coordinates, in metres: x goes east and z goes north. A Scene is 0 without a map, one
		// of the first three, or that of a floor in a building.
		constexpr s32 MIAMI = 1, ISLANDS = 2, TUTORIAL = 3;

		/// The game's numbers for its maps, of which it has two for the streets and one for a building.
		constexpr u32 TUTORIAL_REGION = 23;
		constexpr u32 FLOORS = 8; // more than any building has

		constexpr s32 FloorScene(u32 region, u32 floor) { return static_cast<s32>(region * FLOORS + floor); }

		/// Consecutive sectors with one of the game's maps, which is a file of its own on the disc.
		struct MapFile
		{
			u32 region;
			Extent extent;
		};

		// The floors of a building are in the game's order.
		constexpr MapFile MAP_FILES[] = {
			{0, {1364158, 23656, 0xe1df863d}}, // TonyMansionIsland_All
			{6, {1364170, 31728, 0x38c257af}}, // Downtown_All
			{3, {1364186, 20224, 0xbdbcf89f}}, // Industrial_All
			{2, {1364196, 27556, 0x02ecc49a}}, // LittleHavana_All
			{4, {1372814, 31712, 0x550f7306}}, // NorthBeach_All
			{5, {1369585, 25920, 0x260e7a47}}, // SouthBeach_All
			{9, {1364210, 11312, 0x762f1de1}}, // DevilsCay_All
			{10, {1364216, 15904, 0x99e55346}}, // Tranquil_All
			{8, {1364224, 30876, 0x4d222125}}, // Lobster_All
			{7, {1364240, 31588, 0xc83e1adf}}, // FountainRock_All
			{23, {1390732, 4832, 0x14d4be59}}, // Tutorial_All
			{15, {1390723, 5000, 0x20f54ebe}}, // tonyMansion_hudmap_lv1
			{15, {1390726, 4904, 0x227638c4}}, // tonyMansion_hudmap_lv2
			{15, {1390729, 4604, 0x76c2a06c}}, // tonyMansion_hudmap_tunel
			{20, {1390698, 4484, 0x5b29093f}}, // Tanker_hudmap_Lv1
			{20, {1390701, 8612, 0xf775b5f5}}, // Tanker_hudmap_Lv2
			{20, {1390706, 2516, 0xa81842a7}}, // Tanker_hudmap_Lv3
			{20, {1390708, 1764, 0x3a193ec8}}, // Tanker_hudmap_Lv4
			{20, {1390709, 1908, 0x3dedab7f}}, // Tanker_hudmap_Lv5
			{20, {1390710, 2468, 0xe9fff2e7}}, // Tanker_hudmap_Lv6
			{19, {1390149, 1960, 0x5d4cf2ed}}, // CargoShip_hudmap_Lv1
			{19, {1390150, 2888, 0x380f7a04}}, // CargoShip_hudmap_Lv2
			{19, {1390152, 3336, 0xd2d264cc}}, // CargoShip_hudmap_Lv3
			{19, {1390154, 3000, 0x6e4fb03b}}, // CargoShip_hudmap_Lv4
			{19, {1390156, 1656, 0x835f62fc}}, // CargoShip_hudmap_Lv5
			{17, {1389968, 5984, 0x812a6923}}, // Bank_hudmap_Lv1
			{17, {1389971, 2336, 0xd4499058}}, // Bank_hudmap_Lv2
			{18, {1390332, 4196, 0x0dacc3c6}}, // Hotel_hudmap_Lv1
			{18, {1390338, 4612, 0x3a66210c}}, // Hotel_hudmap_Lv3
			{18, {1390341, 6164, 0xd4e31070}}, // Hotel_hudmap_Lv4
			{16, {1390471, 1976, 0x53bc75dc}}, // Penthouse_hudmap_Lv1
			{16, {1390472, 4056, 0xb614d4bd}}, // Penthouse_hudmap_Lv2
			{16, {1390474, 3448, 0x736bf54d}}, // Penthouse_hudmap_Lv3
			{22, {1364256, 6920, 0x755e7591}}, // Sosa_Mansion_hudmap_Lv1
			{22, {1364260, 4384, 0x0d8d0c7d}}, // Sosa_Mansion_hudmap_Lv2
			{13, {1389961, 11512, 0xcd1b1786}}, // BabylonClub_hudmap_Lv1
			{21, {1390311, 5416, 0xd5e6eefd}}, // Freedomtown_hudmap_lv1
		};

		/// The part of the world that a picture shows. A map comes in squares, eight in a row and eight rows.
		struct View
		{
			s32 scene; // for a building the one of its first floor
			float x, z; // the middle, in metres
			float pixel; // the size of one, in metres
			int width, height; // of a square, in pixels
		};
		constexpr int COLUMNS = 8, ROWS = 8;

		constexpr float STREET_PIXEL = 2, FLOOR_PIXEL = 0.2f;

		constexpr View VIEWS[] = {
			{MIAMI, -600, -625, STREET_PIXEL, 288, 204},
			{ISLANDS, -2925, -8290, STREET_PIXEL, 248, 262},
			{TUTORIAL, -9369, -8073, STREET_PIXEL, 24, 28},
			{FloorScene(13, 0), -1821, 18, FLOOR_PIXEL, 60, 50}, // the Babylon
			{FloorScene(15, 0), -2255, -1705, FLOOR_PIXEL, 68, 56}, // the player's mansion
			{FloorScene(16, 0), 1227, -808, FLOOR_PIXEL, 32, 42}, // the penthouse
			{FloorScene(17, 0), 1154, -74, FLOOR_PIXEL, 30, 34}, // the bank
			{FloorScene(18, 0), 1281, -825, FLOOR_PIXEL, 150, 76}, // the hotel
			{FloorScene(19, 0), -2755, -8233, FLOOR_PIXEL, 82, 50}, // the cargo ship
			{FloorScene(20, 0), -3803, -8099, FLOOR_PIXEL, 90, 116}, // the tanker
			{FloorScene(21, 0), -69, 548, FLOOR_PIXEL, 100, 114}, // Freedomtown
			{FloorScene(22, 0), -12000, -4, FLOOR_PIXEL, 64, 58}, // Sosa's mansion
		};

		const View* FindView(s32 scene)
		{
			const s32 first = scene > TUTORIAL ? scene - scene % static_cast<s32>(FLOORS) : scene;
			const auto view = std::ranges::find(VIEWS, first, &View::scene);
			return view == std::end(VIEWS) ? nullptr : view;
		}

		/// The floor of a building that the player is on, as the scene of its map, or 0 while the game has no map of it.
		s32 FindFloor(const GameMemory& m, u32 region)
		{
			// The game's list of its maps: the number of the region, a name, and for a region its maps, while they are in memory.
			constexpr u32 MAP_COUNT = 57, MAP_SIZE = 24, IS_REGION = 25, READY = 1;
			if (m.Read(m.program.map_ready) != READY)
				return 0;
			for (u32 at = m.program.maps; at < m.program.maps + MAP_COUNT * MAP_SIZE; at += MAP_SIZE)
			{
				if (m.Read(at) != region || m.Read(at + 8) != IS_REGION)
					continue;
				const u32 maps = m.Object(at + 0x14), first = maps ? m.Object(maps) : 0, end = maps ? m.Read(maps + 4) : 0;
				if (!first || !m.Read<u8>(maps + 0x10) || end < first || end - first > FLOORS * 12)
					return 0;
				for (u32 floor = 0; first + floor * 12 < end; floor++)
				{
					// The other floors are half transparent.
					const u32 drawn = m.Object(first + floor * 12);
					if (drawn && m.Tag(drawn) == 0x7dffd0 && m.Read<float>(drawn + 0x28) == 0)
						return FloorScene(region, floor);
				}
				return 0;
			}
			return 0;
		}

		/// The map for a place in the world. The last one stays in the middle of the sea, and until the game has its own map of a
		/// building ready.
		s32 FindScene(const GameMemory& m, float x, float z, s32 last)
		{
			const u32 building = m.Read(m.program.building);
			if (building < TUTORIAL_REGION && FindView(FloorScene(building, 0)))
			{
				const s32 floor = FindFloor(m, building);
				return floor ? floor : last;
			}
			if (x < -7000)
			{
				// The first mission is in a corner of the world of its own.
				const bool there = m.Read(m.program.region) == TUTORIAL_REGION || m.Read(m.program.next_region) == TUTORIAL_REGION || building == TUTORIAL_REGION;
				return there ? TUTORIAL : 0;
			}
			return z < (last == ISLANDS ? -3800 : -4600) ? ISLANDS : MIAMI;
		}

		// ---- The marks on the map ----

		/// Reads the circles that the game draws red on its map: up to four areas that the police look for him in, which he has to
		/// get out of, and up to eight around policemen outside of these. False when one of them cannot be right.
		bool ReadCircles(const Memory& m, const Display& display, const View& view, Frame& f)
		{
			ScarfaceFrame panel{f};
			for (const u32 circle : display.circles)
			{
				if (!display.Shows(circle))
					continue;
				const float x = m.Read<float>(circle + 0x70), z = m.Read<float>(circle + 0x78), radius = m.Read<float>(circle + 0x7c);
				if (!Within(x, -20000, 20000) || !Within(z, -20000, 20000) || !Within(radius, 0, 3000))
					return false;
				const float east = (x - view.x) * 10, north = (z - view.z) * 10;
				if (std::max(std::abs(east), std::abs(north)) > 32000 || panel.circles() == static_cast<s32>(CIRCLE_COUNT))
					continue;
				const u32 index = ScarfaceFrame::CIRCLES - ++panel.circles();
				panel.setCircleEast(index, std::lround(east));
				panel.setCircleNorth(index, std::lround(north));
				panel.radius(index) = std::lround(radius * 10);
			}
			return true;
		}

		/// Fills in what the game has on its map, the marks that wait on its rim first and then the nearest first.
		void ReadMarks(const GameMemory& m, const View& view, float x, float y, float z, Frame& f)
		{
			ScarfaceFrame panel{f};
			constexpr u32 MOST = 256, FIRST_ICON = 2, LAST_ICON = 28; // 1 is the N of the small map
			const u32 first = m.Object(m.program.icons), end = m.Read(m.program.icons_end);
			if (!m.Object(m.program.map_marks) || !m.Read<u8>(m.program.show_marks) || !first || end < first || end - first > MOST * 4)
				return;
			struct Mark
			{
				float order;
				s32 place, look;
			};
			std::array<Mark, MARKER_COUNT> marks;
			const u32 room = MARKER_COUNT - panel.circles();
			u32 used = 0;
			for (u32 at = first; at < end; at += 4)
			{
				const u32 shown = m.Object(at), icon = shown ? m.Object(shown) : 0;
				if (!icon || m.Tag(icon) != static_cast<u32>(Class::MapIcon) || !m.Object(shown + 4))
					continue;
				const u32 number = m.Read(icon + 0x3c), object = Numbered(m, m.Read(icon + 0x30));
				if (!object || number < FIRST_ICON || number > LAST_ICON)
					continue;
				constexpr u8 WAITS_ON_RIM = 1, IS_A_PLACE = 8;
				const u8 flags = m.Read<u8>(icon + 0x45);
				const u32 position = object + (flags & IS_A_PLACE ? 0x20 : 0x70);
				const float to_x = m.Read<float>(position), to_z = m.Read<float>(position + 8);
				if (!Within(to_x, -20000, 20000) || !Within(to_z, -20000, 20000))
					continue;

				// In decimetres from the middle. What lies beyond the numbers of a frame is brought in along the way to it.
				float east = (to_x - view.x) * 10, north = (to_z - view.z) * 10;
				const float most = std::max(std::abs(east), std::abs(north));
				if (most > 32000)
				{
					if (!(flags & WAITS_ON_RIM))
						continue;
					const float from_east = (x - view.x) * 10, from_north = (z - view.z) * 10;
					const float way = std::max(std::abs(east - from_east), std::abs(north - from_north));
					const float room = 32000 - std::max(std::abs(from_east), std::abs(from_north));
					if (!(room > 0))
						continue;
					east = from_east + (east - from_east) * room / way;
					north = from_north + (north - from_north) * room / way;
				}
				// The game has a sign for that only at some.
				constexpr float LEVEL = 3;
				const float up = m.Read<u8>(shown + 0x1c) ? m.Read<float>(position + 4) - y : 0;
				const s32 level = up > LEVEL ? MARKER_ABOVE : up < -LEVEL ? MARKER_BELOW : 0;
				const bool near = !(flags & WAITS_ON_RIM);
				const Mark mark = {std::hypot(to_x - x, to_z - z) + (near ? 100000.0f : 0.0f), Point(east, north),
					level | static_cast<s32>((near ? MARKER_NEAR : 0) | number)};
				u32 place = used;
				while (place && marks[place - 1].order > mark.order)
					place--;
				if (place == room)
					continue;
				used = std::min(used + 1, room);
				std::move_backward(marks.begin() + place, marks.begin() + used - 1, marks.begin() + used);
				marks[place] = mark;
			}
			for (u32 i = 0; i < used; i++)
			{
				MarkerFrame{f}.place(i) = marks[i].place;
				MarkerFrame{f}.look(i) = marks[i].look;
			}
			panel.nearby() = used;
		}

		// ---- One reading ----

		/// Fills in what the player has in his hand, as the game shows it.
		void ReadWeapon(const Values& values, Frame& f)
		{
			ScarfaceFrame panel{f};
			// Up to here they need no rounds. Two of the rifles have a second barrel for grenades.
			constexpr s32 LAST_BLADE = 5, LAST_WEAPON = 26, NO_COUNT = 999;
			panel.held() = std::max(values.Whole(Value::Weapon, LAST_WEAPON), 0);
			const s32 rounds = values.Whole(Value::Rounds, NO_COUNT - 1), spare = values.Whole(Value::SpareRounds, 99999);
			const bool counts = panel.held() > LAST_BLADE && rounds >= 0 && spare >= 0 && spare != NO_COUNT;
			panel.clip() = counts ? rounds : -1;
			panel.reserve() = counts ? std::min(spare, NO_COUNT) : -1;
			panel.magazine() = panel.held() == 12 || panel.held() == 14 ? std::max(values.Whole(Value::Grenades, 99), 0) : 0;
		}

		/// How fast something drives, in kilometres an hour, or 0 while the game does not move it.
		float SpeedOf(const Memory& m, u32 vehicle)
		{
			const u32 body = m.Read(vehicle + 0xc4) ? m.Object(vehicle + 0xdc) : 0;
			const u32 motion = body && m.Read<u8>(body + 0x44) ? m.Object(body + 0x78) : 0;
			if (!motion)
				return 0;
			return std::hypot(m.Read<float>(motion + 0x50), m.Read<float>(motion + 0x54), m.Read<float>(motion + 0x58)) * 3.6f;
		}

		template <const Program& p>
		bool ReadScarface(const Memory& memory, Frame& f)
		{
			ScarfaceFrame panel{f};
			const GameMemory m{memory, p};
			const s32 last = panel.scene();
			const u32 player = m.Object(m.program.player);
			const Values values(m);
			const Display display(m);
			// Something is loaded behind a black screen, or a message is in the way.
			if (!player || m.Tag(player) != static_cast<u32>(Class::Character) || !values.Found() || m.Read<u8>(m.program.loading) ||
				!display.dialog || display.Shows(display.dialog))
				return false;

			// The game has its own map on the whole screen when one of the two is not 0.
			const bool has_map = display.map && display.Shows(display.map);
			if (has_map && (m.Read(display.map + 0x9c) || m.Read(display.map + 0xa0)))
				return false;
			const auto shows = [&](u32 part, ScarfaceDisplay bit) { return display.Shows(part) ? bit : 0; };
			panel.shown() = (has_map ? SHOWS_MAP : 0) | shows(display.health, SHOWS_HEALTH) | shows(display.balls, SHOWS_BALLS) |
					   shows(display.weapon, SHOWS_WEAPON) | shows(display.dirty, SHOWS_CASH) | shows(display.clean, SHOWS_BANK) |
					   shows(display.product, SHOWS_DRUGS) | shows(display.cops, SHOWS_COPS) | shows(display.gangs, SHOWS_GANGS);
			// In films the game has none of these.
			if (!(panel.shown() & (SHOWS_MAP | SHOWS_HEALTH | SHOWS_BALLS)))
				return false;

			// The frame around the map shows how much the police have seen of him, and once they come, how long they have been after
			// him. It has a track of its own for that, from 0 to 100 and on to 200.
			if (has_map && display.Shows(display.frame))
			{
				const u32 track = m.Object(display.frame + 0x70);
				const float seen = track ? m.Read<float>(track + 0x28) : 0;
				if (track && (m.Tag(track) != static_cast<u32>(Class::Track) || !Within(seen, 0, 200)))
					return false;
				panel.seen() = std::lround(seen * 10);
			}

			constexpr s32 MOST_MONEY = 999999999, MOST_HEALTH = 100000;
			panel.health() = values.Whole(Value::Health, MOST_HEALTH);
			panel.capacity() = values.Whole(Value::MostHealth, MOST_HEALTH);
			panel.money() = values.Whole(Value::DirtyCash, MOST_MONEY);
			panel.bank() = values.Whole(Value::CleanCash, MOST_MONEY);
			panel.drugs() = values.Whole(Value::Product, MOST_MONEY);
			panel.balls() = values.Part(Value::Balls, Value::MostBalls);
			panel.copHeat() = values.Part(Value::CopHeat, Value::MostCopHeat);
			panel.gangHeat() = values.Part(Value::GangHeat, Value::MostGangHeat);
			if (panel.health() < 0 || panel.capacity() < 1 || panel.health() > panel.capacity() || panel.money() < 0 || panel.bank() < 0 || panel.drugs() < 0 || panel.balls() < 0 ||
				panel.copHeat() < 0 || panel.gangHeat() < 0)
				return false;
			const s32 raging = values.Whole(Value::InRage, 1);
			if (raging < 0)
				return false;
			panel.raging() = raging;
			ReadWeapon(values, f);

			// In something that drives, floats or flies he faces the way it does.
			const u32 vehicle = Numbered(m, m.Read(player + 0x3a8));
			const s32 kind = values.Whole(Value::VehicleKind, 5);
			if (vehicle && values.Whole(Value::InVehicle, 1) == 1 && kind > 0)
			{
				const s32 condition = values.Part(Value::VehicleHealth, Value::MostVehicleHealth);
				const float speed = SpeedOf(m, vehicle);
				if (condition < 0 || !Within(speed, 0, 2000))
					return false;
				panel.vehicle() = kind;
				panel.condition() = condition;
				panel.speed() = std::lround(speed);
			}
			const u32 turned = vehicle ? vehicle : player;
			const float x = m.Read<float>(player + 0x70), z = m.Read<float>(player + 0x78);
			const float facing = std::atan2(m.Read<float>(turned + 0x60), m.Read<float>(turned + 0x68)) * 180 / std::numbers::pi_v<float>;
			if (!Within(x, -20000, 20000) || !Within(z, -20000, 20000) || !Within(facing, -180, 180))
				return false;
			panel.scene() = FindScene(m, x, z, last);
			panel.facing() = std::lround(facing);
			// What the small map has at its top: the way the camera looks. The game keeps that with its map and works it out for each
			// frame, also while the map's pictures are off the screen.
			panel.turned() = has_map ? TurnToward(m.Read<float>(display.map + 0xe4), m.Read<float>(display.map + 0xec)) : KEEPS_TURN;
			const View* view = FindView(panel.scene());
			// Without a map the places are counted from somewhere near.
			const View nowhere = {0, std::round(x / 1000) * 1000, std::round(z / 1000) * 1000, STREET_PIXEL, 0, 0};
			if (!view)
				view = &nowhere;
			panel.east() = std::lround((x - view->x) * 10);
			panel.north() = std::lround((z - view->z) * 10);
			if (has_map)
			{
				if (!ReadCircles(m, display, *view, f))
					return false;
				ReadMarks(m, *view, x, m.Read<float>(player + 0x74), z, f);
			}
			return true;
		}

		// ---- The game's own display ----

		// The display is a tree of pages, layers and pictures. A page or a layer has a byte for being drawn, and a picture a bit. The
		// game draws from lists, though, in which each picture has a word of its own for that. It works that word out from the
		// tree whenever it brings the picture up to date. Nothing else goes by the byte or by the word.

		/// The words of the pictures in the game's lists.
		class DrawnPictures
		{
		public:
			explicit DrawnPictures(const GameMemory& m)
				: m(m)
			{
				// Shapes and models are in 13 lists, together with the address of the picture.
				constexpr u32 FIRST_LIST = 0xe0, LISTS = 13, LAYER_WITH_DISPLAY = 3;
				const u32 all = m.Object(m.program.pictures);
				lists = all ? m.Object(all + 0x14 + LAYER_WITH_DISPLAY * 4) : 0;
				for (u32 list = 0; lists && list < LISTS; list++)
				{
					const u32 first = m.Object(lists + FIRST_LIST + list * 12), count = m.Read(lists + FIRST_LIST + list * 12 + 4);
					for (u32 i = 0; first && i < count && i < 256; i++)
						others.emplace_back(m.Read(first + i * 8 + 4), first + i * 8);
				}
			}

			struct Word
			{
				u32 address, bits;
			};

			/// The one of a picture. Its address is 0 when there is none.
			Word Find(u32 picture) const
			{
				constexpr u32 SPRITE = 0x8013b0, TEXT = 0x801420;
				const u32 kind = m.Tag(picture), order = m.Read<u8>(picture + 0x12), number = m.Read(picture + 0x2c) >> 7 & 0xffffff;
				if (kind == SPRITE)
				{
					const u32 list = lists + (order == 0 ? 0xb0 : order == 1 ? 0xbc : order == 6 ? 0xa4 : 0xc8), first = m.Object(list);
					return first && number < m.Read(list + 4) ? Word{first + number * 0x60, 0xff} : Word{};
				}
				if (kind == TEXT)
				{
					const u32 list = lists + (order <= 1 ? 0x19c : order == 6 ? 0x17c : 0x18c), first = m.Object(list + 4);
					return first && number < m.Read(list + 8) ? Word{first + number * 4, 1} : Word{};
				}
				const auto entry = std::ranges::find(others, picture, &std::pair<u32, u32>::first);
				return entry == others.end() ? Word{} : Word{entry->second, 0xff};
			}

			/// The list that the marks on the map are added to in each frame. Nothing else is. Its place, or 0.
			u32 Marks() const { return lists && m.Object(lists + 0xd4) ? lists + 0xd4 : 0; }

		private:
			const GameMemory& m;
			u32 lists = 0;
			std::vector<std::pair<u32, u32>> others;
		};

		/// Calls use(child) for what is in a page or a layer.
		template <typename Use>
		void ForChildren(const Memory& m, u32 parent, const Use& use)
		{
			const u32 first = m.Object(parent + 0x14), end = m.Read(parent + 0x18);
			for (u32 at = first; first && at < end && at < first + 64 * 4; at += 4)
			{
				if (const u32 child = m.Object(at))
					use(child);
			}
		}

		/// Takes the parts of the display off the screen that the panel draws. The game sets the byte of a part's page only
		/// together with the flag for VISIBLE of the part, and goes by the flag everywhere else, as the reader does.
		template <const Program& p>
		std::vector<Switch> ScarfaceSwitches(const Memory& memory)
		{
			const GameMemory m{memory, p};
			constexpr u32 PAGE = 0x8011d0, LAYER = 0x801190, DRAWN = 0x01000000, PICTURE_DRAWN = 0x40;
			const Display display(m);
			const DrawnPictures pictures(m);
			const std::pair<u32, Item> parts[] = {{display.map, Item::Map}, {display.frame, Item::Map}, {display.health, Item::Health},
				{display.balls, Item::Rage}, {display.weapon, Item::Weapon}, {display.dirty, Item::Money}, {display.clean, Item::Money},
				{display.product, Item::Money}, {display.cops, Item::Heat}, {display.gangs, Item::Heat}};
			std::vector<Switch> switches;
			for (const auto& [part, item] : parts)
			{
				// On the page of his health there is more, such as a red light over the whole picture. Its first layer has the health,
				// and the game sets the byte of that together with the page's.
				const bool is_layer = item == Item::Health;
				const u32 layout = part ? m.Object(part + (is_layer ? 0x74 : 0x44)) : 0, top = layout ? m.Object(layout + 0x40) : 0;
				// Both have the number for the same name.
				if (!top || m.Tag(top) != (is_layer ? LAYER : PAGE) || m.Read(top + 8) != m.Read(layout + 0xc))
					continue;
				const bool visible = m.Read<u8>(part + 0x64) & Display::VISIBLE;
				// The proof is not the name, which is still there after the game has freed the page for its pause menu.
				const auto add = [&, items = Bit(item)](u32 address, u32 bits, u32 shown, u32 proof) {
					switches.push_back({items, address, bits, 0, shown, shown && !(m.Read(address) & bits), proof});
				};
				add(top + 0x10, 0xff000000, visible ? DRAWN : 0, top);
				const auto add_layer = [&](u32 layer, bool drawn) {
					ForChildren(m, layer, [&](u32 picture) {
						const DrawnPictures::Word word = pictures.Find(picture);
						if (word.address)
							add(word.address, word.bits, drawn && m.Read(picture + 0x2c) & PICTURE_DRAWN ? 1 : 0, picture);
					});
				};
				if (is_layer)
					add_layer(top, visible);
				else
					ForChildren(m, top, [&](u32 layer) { add_layer(layer, visible && m.Read(layer + 0x10) & DRAWN); });
			}
			// The game sets how many marks have room when it loads, and never has a list without room.
			constexpr u32 MOST_MARKS = 150;
			const u32 marks = display.map ? pictures.Marks() : 0, room = marks ? marks + 8 : 0;
			if (marks && (m.Read(room) == MOST_MARKS || !m.Read(room)))
				switches.push_back({Bit(Item::Map), room, ~0u, 0, MOST_MARKS, !m.Read(room), marks});
			return switches;
		}

		// ---- The pictures on the disc ----

		/// The files are made of chunks: a number, the size of the chunk's own part, and its size with the chunks inside it.
		enum class Chunk : u32
		{
			Texture = 0x19001,
			Pixels = 0x19002,
			Packets = 0x10012,
			Letters = 0x22001,
		};

		template <typename T>
		T At(Bytes bytes, size_t at)
		{
			T value{};
			if (at <= bytes.size() && bytes.size() - at >= sizeof(T))
				std::memcpy(&value, bytes.data() + at, sizeof(value));
			return value;
		}

		/// Calls use(number, what is in the chunk's own part) for each chunk, those inside of another one after it.
		template <typename Use>
		void ForChunks(Bytes file, const Use& use)
		{
			constexpr size_t HEAD = 12;
			for (size_t at = 0; at + HEAD <= file.size();)
			{
				const u32 own = At<u32>(file, at + 4), size = At<u32>(file, at + 8);
				if (own < HEAD || own > size || size > file.size() - at)
					return;
				use(static_cast<Chunk>(At<u32>(file, at)), file.subspan(at + HEAD, own - HEAD));
				at += own; // and so into the chunks that follow inside
			}
		}

		// ---- Drawing a map ----

		/// The map has the colours of the game's triangles, and the sea that of the plate below its small map.
		constexpr u32 SEA = 0xff182436;

		struct Triangle
		{
			std::array<float, 3> x, z;
			float top;
			u16 colour;
			bool faint; // on another floor
		};

		/// Takes the triangles out of the packets for the PS2's vector unit. Each packet has up to 72 corners of strips: a byte
		/// that is 0 for a corner that ends a triangle, a colour of 16 bits, and three coordinates of 16 bits. One of the maps has
		/// two numbers of 16 bits for a texture in place of the byte, and the lowest bit of the first is the same as that.
		void ReadPackets(Bytes data, bool faint, std::vector<Triangle>& triangles)
		{
			constexpr size_t START = 16;
			constexpr u32 HEADER = 0x6c, ENDS = 0x62, TEXTURED = 0x75, COLOURS = 0x6f, PLACES = 0x79;
			std::array<u8, 256> ends{};
			std::array<u16, 256> colours{};
			u32 ends_count = 0, colours_count = 0;
			float scale = 0;
			for (size_t at = START; at + 4 <= data.size();)
			{
				const u32 code = At<u32>(data, at), command = code >> 24 & 0x7f, count = code >> 16 & 0xff;
				at += 4;
				if ((command & 0x60) != 0x60)
				{
					// Three of the other commands bring something with them that a map does not need.
					at += command == 0x20 ? 4 : command == 0x30 || command == 0x31 ? 16 : 0;
					continue;
				}
				const u32 bits = command == COLOURS ? 16 : (32u >> (command & 3)) * ((command >> 2 & 3) + 1);
				const size_t size = (size_t(bits) * count + 31) / 32 * 4;
				if (!count || size > data.size() - at)
					return;
				const Bytes unpacked = data.subspan(at, size);
				at += size;
				switch (command)
				{
					case HEADER:
						scale = At<float>(unpacked, 32);
						ends_count = colours_count = 0;
						break;
					case ENDS:
						std::memcpy(ends.data(), unpacked.data(), count);
						ends_count = count;
						break;
					case TEXTURED:
						for (u32 i = 0; i < count; i++)
							ends[i] = At<u8>(unpacked, i * 4) & 1;
						ends_count = count;
						break;
					case COLOURS:
						std::memcpy(colours.data(), unpacked.data(), count * 2);
						colours_count = count;
						break;
					case PLACES:
						if (ends_count != count || colours_count != count || !Within(scale, 0.0001f, 10))
							break;
						for (u32 i = 2; i < count; i++)
						{
							if (ends[i])
								continue;
							Triangle t = {{}, {}, -100000, colours[i], faint};
							for (u32 c = 0; c < 3; c++)
							{
								const size_t corner = (i - 2 + c) * 6;
								t.x[c] = At<s16>(unpacked, corner) * scale;
								t.top = std::max(t.top, At<s16>(unpacked, corner + 2) * scale);
								t.z[c] = At<s16>(unpacked, corner + 4) * scale;
							}
							triangles.push_back(t);
						}
						break;
					default:
						break;
				}
			}
		}

		/// Fills the pixels of a wide by high picture whose middles are inside a triangle.
		void Fill(std::vector<u32>& to, int wide, int high, const std::array<float, 3>& x, const std::array<float, 3>& y, u32 colour)
		{
			const auto [top, bottom] = std::ranges::minmax(y);
			const int first = static_cast<int>(std::ceil(std::clamp(top - 0.5f, 0.0f, float(high))));
			const int last = static_cast<int>(std::floor(std::clamp(bottom - 0.5f, -1.0f, high - 1.0f)));
			for (int row = first; row <= last; row++)
			{
				float left = float(wide), right = -1;
				for (int i = 0; i < 3; i++)
				{
					const int j = (i + 1) % 3;
					const float from = y[i] - (row + 0.5f), until = y[j] - (row + 0.5f);
					if ((from < 0) == (until < 0))
						continue;
					const float at = x[i] + (x[j] - x[i]) * from / (from - until);
					left = std::min(left, at);
					right = std::max(right, at);
				}
				const int start = static_cast<int>(std::ceil(std::clamp(left - 0.5f, 0.0f, float(wide))));
				const int end = static_cast<int>(std::floor(std::clamp(right - 0.5f, -1.0f, wide - 1.0f)));
				if (start <= end)
					std::fill(to.begin() + row * wide + start, to.begin() + row * wide + end + 1, colour);
			}
		}

		/// Half of one colour and half of another.
		u32 Mix(u32 a, u32 b) { return 0xff000000 | (((a & 0xfefefe) >> 1) + ((b & 0xfefefe) >> 1)); }

		bool DrawMap(std::vector<Triangle>& triangles, const View& view, const Publish& publish)
		{
			// The game lets the higher ones cover the lower ones, and the floor the player is on covers the others.
			std::ranges::stable_sort(triangles, [](const Triangle& a, const Triangle& b) {
				return a.faint != b.faint ? a.faint : a.top < b.top;
			});
			// Each square is drawn twice as large first, so that edges come out smooth.
			const int wide = 2 * view.width, high = 2 * view.height;
			const float scale = 2 / view.pixel;
			for (Triangle& t : triangles)
			{
				for (int c = 0; c < 3; c++)
				{
					t.x[c] = (t.x[c] - view.x) * scale + wide * COLUMNS / 2;
					t.z[c] = (view.z - t.z[c]) * scale + high * ROWS / 2;
				}
			}
			std::vector<u32> large(size_t(wide) * high), pixels(size_t(view.width) * view.height);
			for (int tile = 0; tile < COLUMNS * ROWS; tile++)
			{
				const float left = float(tile % COLUMNS * wide), top = float(tile / COLUMNS * high);
				std::ranges::fill(large, SEA);
				for (const Triangle& t : triangles)
				{
					const auto [x0, x1] = std::ranges::minmax(t.x);
					const auto [y0, y1] = std::ranges::minmax(t.z);
					if (x1 < left || x0 > left + wide || y1 < top || y0 > top + high)
						continue;
					u32 colour = 0xff000000 | (t.colour & 0x1f) << 19 | (t.colour >> 5 & 0x1f) << 11 | (t.colour >> 10 & 0x1f) << 3;
					if (t.faint)
						colour = Mix(colour, SEA);
					std::array<float, 3> x = t.x, y = t.z;
					for (int c = 0; c < 3; c++)
					{
						x[c] -= left;
						y[c] -= top;
					}
					Fill(large, wide, high, x, y, colour);
				}
				for (int i = 0; i < view.width * view.height; i++)
				{
					// The mean of four, two channels at a time.
					const u32* from = &large[size_t(i / view.width) * 2 * wide + i % view.width * 2];
					u32 even = 0, odd = 0;
					for (const u32 c : {from[0], from[1], from[wide], from[wide + 1]})
					{
						even += c & 0xff00ff;
						odd += c >> 8 & 0xff;
					}
					pixels[i] = 0xff000000 | (even >> 2 & 0xff00ff) | (odd >> 2) << 8;
				}
				if (!publish("map", view.width, view.height, tile, pixels))
					return false;
			}
			return true;
		}

		/// The European CEMENT.RCF has more files in three places. Within each group all the
		/// maps and pictures moved by the same number of sectors relative to the US archive.
		struct Archive
		{
			const SectorReader& read;
			u32 europe = 0;

			u32 Sector(u32 us) const
			{
				constexpr u32 US_ARCHIVE = 818505;
				const u32 shift = us >= 1390471 ? 638 : us >= 1389961 ? 394 : 100;
				return europe ? europe + (us - US_ARCHIVE) + shift : us;
			}

			Buffer Get(Extent extent) const
			{
				extent.sector = Sector(extent.sector);
				return Read(read, extent);
			}
		};

		bool PublishMap(const Archive& archive, s32 scene, const Publish& publish)
		{
			const View* view = FindView(scene);
			if (!view)
				return true;
			std::vector<Triangle> triangles;
			u32 floor = 0;
			for (const MapFile& file : MAP_FILES)
			{
				const u32 region = file.region;
				const bool on_islands = region >= 7 && region <= 10;
				const bool wanted = scene == MIAMI ? region < 7 : scene == ISLANDS ? on_islands : scene == TUTORIAL ? region == TUTORIAL_REGION : region == scene / FLOORS;
				if (!wanted)
					continue;
				const Buffer data = archive.Get(file.extent);
				if (data.empty())
					return false;
				const bool faint = scene > TUTORIAL && floor++ != scene % FLOORS;
				ForChunks(data, [&](Chunk chunk, Bytes own) {
					if (chunk == Chunk::Packets)
						ReadPackets(own, faint, triangles);
				});
			}
			return DrawMap(triangles, *view, publish);
		}

		// ---- The icons, the title and the lettering ----

		/// The files with the pictures of the game's display, of its title and of the end of the game, which has the film's poster.
		constexpr Extent PICTURE_FILES[] = {{1364066, 187767, 0x4a3d9e7e}, {1390629, 17717, 0x46f11223}, {1390314, 35939, 0x96d960df}};
		constexpr Extent FONT = {1390286, 50580, 0x782bb9d7};

		/// What a picture has for its name there, and here. A weapon and a mark on the map have the game's number for it, and
		/// weapons that share a picture the lowest of theirs.
		struct Named
		{
			std::string_view file;
			const char* name;
		};
		constexpr Named NAMED[] = {
			{"leadpipe.tga", "weapon1"},
			{"machete.tga", "weapon2"},
			{"chainsaw.tga", "weapon5"},
			{"colt45.tga", "weapon6"},
			{"ppk.tga", "weapon7"},
			{"deserteagle.tga", "weapon8"},
			{"shotgun.tga", "weapon9"},
			{"spas12.tga", "weapon10"},
			{"ak47.tga", "weapon11"},
			{"m16.tga", "weapon13"},
			{"sniper.tga", "weapon15"},
			{"uzi.tga", "weapon17"},
			{"mac10.tga", "weapon18"},
			{"law1.tga", "weapon20"},
			{"4law2.tga", "weapon21"},
			{"m79.tga", "weapon22"},
			{"m240.tga", "weapon24"},
			{"ScarfaceTWIY.tga", "title"},
			{"death_tony.tga", "poster"},
			{"metagame_money_32.tga", "cash"},
			{"metagame_clean cash_32.tga", "bank"},
			{"metagame_grams_32.tga", "drugs"},
			{"icon_cops.tga", "cops"},
			{"icon_gang.tga", "gangs"},
			{"health_icon_tony.tga", "vehicle0"},
			{"icon_vehicle.tga", "vehicle1"},
			{"icon_vehicle_boat.tga", "vehicle2"},
			{"health_helicopter.tga", "vehicle3"},
			{"icon_vehicle_plane.tga", "vehicle4"},
			{"MIcon02.png", "icon2"},
			{"MIcon03.png", "icon3"},
			{"MIcon04.png", "icon4"},
			{"MIcon05.png", "icon5"},
			{"MIcon06.png", "icon6"},
			{"MIcon07.png", "icon7"},
			{"MIcon08.png", "icon8"},
			{"MIcon09.png", "icon9"},
			{"MIcon10.png", "icon10"},
			{"MIcon11.png", "icon11"},
			{"MIcon12.png", "icon12"},
			{"MIcon13.png", "icon13"},
			{"MIcon14.png", "icon14"},
			{"MIcon15.png", "icon15"},
			{"MIcon16.png", "icon16"},
			{"MIcon17.png", "icon17"},
			{"MIcon18.png", "icon18"},
			{"MIcon19.png", "icon19"},
			{"MIcon20.png", "icon20"},
			{"MIcon21.png", "icon21"},
			{"MIcon22.png", "icon22"},
			{"MIcon23.png", "icon23"},
			{"MIcon24.png", "icon24"},
			{"MIcon25.png", "icon25"},
			{"MIcon29.png", "icon26"},
			{"MIcon27.png", "icon27"},
			{"MIcon28.png", "icon28"},
		};

		/// Decodes one picture. All are upside down in the file, with a palette of 16 colours in front of the pixels.
		bool PublishPicture(const char* name, Bytes own, const Publish& publish)
		{
			constexpr size_t PALETTE = 32, COLOURS = 64;
			const int width = At<s32>(own, 12), height = At<s32>(own, 16), depth = At<s32>(own, 20);
			if (width < 8 || width > 256 || height < 8 || height > 256 || depth != 4 || own.size() < PALETTE + COLOURS)
				return false;
			// Squares of 32 and more are arranged for the GS.
			const Layout layout = width == height && width >= 32 ? Layout::Upload32 : Layout::Linear;
			return Decode(Texture{name, width, height, depth, layout, 0, 0}, own.subspan(PALETTE + COLOURS), own.subspan(PALETTE),
				[&](const char* to, int w, int h, int tile, const std::vector<u32>& pixels) {
					std::vector<u32> turned(pixels.size());
					for (int row = 0; row < h; row++)
						std::copy_n(pixels.begin() + size_t(h - 1 - row) * w, w, turned.begin() + size_t(row) * w);
					return publish(to, w, h, tile, turned);
				});
		}

		/// Publishes the characters that the panel writes with as cells of one size in a row. Around each there is some room, so
		/// that it does not run into the next cell when it is made larger.
		bool PublishLetters(Bytes file, const Publish& publish)
		{
			constexpr std::string_view LETTERS = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789$,./%-";
			constexpr int CELL = 24, HEIGHT = 28, MARGIN = 2;
			std::vector<u32> font; // the first of its pictures has all of these
			int width = 0, height = 0;
			std::vector<u32> cells(LETTERS.size() * CELL * HEIGHT);
			size_t found = 0;
			ForChunks(file, [&](Chunk chunk, Bytes own) {
				if (chunk == Chunk::Pixels && font.empty())
				{
					PublishPicture("", own, [&](const char*, int w, int h, int, const std::vector<u32>& pixels) {
						width = w;
						height = h;
						font = pixels;
						return true;
					});
				}
				if (chunk != Chunk::Letters || font.empty())
					return;
				// Each has the picture it is in, its left and lower and its right and upper edge there, and its code last.
				constexpr size_t LETTER = 40;
				for (size_t at = 4; at + LETTER <= own.size(); at += LETTER)
				{
					const u32 code = At<u32>(own, at + 36);
					const size_t place = code < 128 ? LETTERS.find(static_cast<char>(code)) : LETTERS.npos;
					if (place == LETTERS.npos || At<u32>(own, at) != 0)
						continue;
					const auto edge = [&](size_t offset, int size) {
						const float part = At<float>(own, at + offset);
						return Within(part, 0, 1) ? static_cast<int>(std::lround(part * size)) : 0;
					};
					const int left = edge(4, width), right = edge(12, width);
					const int top = height - edge(16, height), bottom = height - edge(8, height);
					if (right <= left || right - left > CELL - 2 * MARGIN || bottom - top != HEIGHT)
						continue;
					for (int row = 0; row < HEIGHT; row++)
						std::copy_n(font.begin() + size_t(top + row) * width + left, right - left, cells.begin() + (row * LETTERS.size() + place) * CELL + MARGIN);
					found++;
				}
			});
			return found == LETTERS.size() && publish("letters", CELL * static_cast<int>(LETTERS.size()), HEIGHT, -1, cells);
		}

		template <typename Use>
		void ForPictures(Bytes data, const Use& use)
		{
			std::string_view name;
			ForChunks(data, [&](Chunk chunk, Bytes own) {
				if (chunk == Chunk::Texture && !own.empty())
				{
					const Bytes text = own.subspan(1, std::min<size_t>(own[0], own.size() - 1));
					name = {reinterpret_cast<const char*>(text.data()), text.size()};
					name = name.substr(0, name.find('\0'));
				}
				if (chunk != Chunk::Pixels)
					return;
				const auto wanted = std::ranges::find(NAMED, name, &Named::file);
				if (wanted != std::end(NAMED))
					use(*wanted, own);
			});
		}

		/// The European in-game display file has different text but the same palettes and pixels.
		/// Check those for all the pictures used here, in the order of NAMED.
		bool PublishEuropeanIcons(const Archive& archive, const Publish& publish)
		{
			Buffer data(187811);
			if (!archive.read(archive.Sector(PICTURE_FILES[0].sector), data))
				return false;
			std::array<Bytes, std::size(NAMED)> parts{};
			ForPictures(data, [&](const Named& wanted, Bytes own) { parts[&wanted - NAMED] = own; });
			u32 crc = 0;
			for (Bytes part : parts)
			{
				if (part.size() > 32)
					crc = Checksum(part.subspan(32), crc);
			}
			if (crc != 0xd00787e8)
				return false;
			for (size_t i = 0; i < parts.size(); i++)
			{
				if (!parts[i].empty() && !PublishPicture(NAMED[i].name, parts[i], publish))
					return false;
			}
			return true;
		}

		bool PublishAll(const Archive& archive, s32 scene, const Publish& publish)
		{
			if (archive.europe && !PublishEuropeanIcons(archive, publish))
				return false;
			for (size_t i = archive.europe ? 1 : 0; i < std::size(PICTURE_FILES); i++)
			{
				const Buffer data = archive.Get(PICTURE_FILES[i]);
				if (data.empty())
					return false;
				bool good = true;
				ForPictures(data, [&](const Named& wanted, Bytes own) {
					if (good && !PublishPicture(wanted.name, own, publish))
						good = false;
				});
				if (!good)
					return false;
			}
			return PublishLetters(archive.Get(FONT), publish) && PublishMap(archive, scene, publish);
		}

		bool PublishEurope(const SectorReader& read, s32 scene, const Publish& publish)
		{
			const DiscFile file = FindFile(read, "CEMENT.RCF");
			// The tutorial map occupies the last three sectors used by the panel.
			constexpr u32 LAST = 572865 + 2;
			if (file.size / 2048 <= LAST || file.sector > std::numeric_limits<u32>::max() - LAST)
				return false;
			return PublishAll({read, file.sector}, scene, publish);
		}

		bool PublishScarface(const SectorReader& read, s32 scene, const Publish& publish)
		{
			const Archive archive{read};
			return PublishAll(archive, scene, publish);
		}
	} // namespace

	constexpr Panel ScarfacePanel = {
		.read = ReadScarface<US>,
		.memory = {},
		.disc = PublishScarface,
		.switches = ScarfaceSwitches<US>,
		.side_by_side = true,
	};
	constexpr Panel ScarfaceEuropePanel = {
		.read = ReadScarface<EUROPE>,
		.memory = {},
		.disc = PublishEurope,
		.switches = ScarfaceSwitches<EUROPE>,
		.side_by_side = true,
	};
} // namespace GamePanels
