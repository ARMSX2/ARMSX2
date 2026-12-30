// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Need for Speed: Carbon: the US disc and its Collector's Edition, and three European ones. All programs have the same code, and their values and
// the functions of their objects at other addresses.

#include "GamePanels/NeedForSpeedCarbonFrame.h"
#include "GamePanels/NeedForSpeedLater.h"

#include <array>

namespace GamePanels
{
	using namespace NeedForSpeed;

	namespace
	{
		constexpr Later US_PLACES = {
			.players = 0x64a7e8,
			.player_kind = 0x5b2cb0,
			.display_kind = 0x5931d0,
			.status = 0x647760,
			.clock = 0x698b70,
			.places = 0x6478c0,
			.place_list = 0x324,
			.checkpoint = 19,
			.cars = 0x64b078,
			.lists = 0x649da8,
			.list_size = 0x38,
			.driver = 0x152ce0,
			.state = {.cars = 0xf00, .on = 0xf0c, .race = 0xf14, .clock = 0xf1c, .extra = 0xf2c, .gates = 0xf54, .traps = 0x1c48},
			.settings = {.laps = 0x28, .kind = 0x2b},
			.kinds = {.knockout = NO_RACE, .pursuit_knockout = 15, .last = 16},
			.drivers = {.size = 0x3b0, .number = 0, .name = 8, .finished = 0x58, .finished_bits = 0xffffffff, .out = 0x44, .out_bits = 0xffffffff,
				.lap_covered = 0x60, .lap = 0x64, .gate = 0x6c, .trap = 0xb0, .clock = 0x198, .times = 0x1f4},
			.chase = {.time = 0x140, .held = 0x16c, .lost = 0x194, .left = 0x198, .whole = 0x19c, .near = 0x1a8, .police = 0x1d0, .wrecked = 0x1d4, .backup = 0x288},
			.roads = 0x687508,
			.road_points = 0x687504,
			.road_count = 0x6894ec,
			.road_left_out = 0x800,
		};
		constexpr u32 BODY = 0x152460, ENGINE = 0x152760, GEARS = 0x152780, MIND = 0x151b90, FAME = 0x151bb8; // the parts of a car
		constexpr u32 SUM = 0x15c; // of a driver's speeds or points

		constexpr u32 SHOWS_CHASE = 0x20000000;
		constexpr Group CHASE = {0x308, 0x5c, {0x5d0101f1, 0x5c7a5c8a, 0x82308c63}};

		/// Where a program has what differs from one to another.
		struct Program
		{
			Later places;
			u32 options, game, fonts; // pointers to them
			u32 waiting_place; // the functions of a place in the world that waits for a car
			u32 signs; // how much farther on than the US program it has the descriptions of its signs
			Gauge dial, bottle, slow, heat, crew, race_data, table, small_map;
			Gauge caught_ring; // around the small map while they are about to have him
		};
		constexpr Program US = {
			.places = US_PLACES, .options = 0x645f40, .game = 0x6477e8, .fonts = 0x61bdac, .waiting_place = 0x596410, .signs = 0,
			.dial = {0x314, 0x593260, 2}, .bottle = {0x320, 0x593340, 0x800}, .slow = {0x324, 0x5932d8, 0x40000},
			.heat = {0x6471e0, 0x593720, 0x4000, true}, .crew = {0x330, 0x593318, 0x200000}, .race_data = {0x340, 0x593158, 0x4000000},
			.table = {0x34c, 0x5930c8, 8}, .small_map = {0x35c, 0x593430, 0x10000}, .caught_ring = {0x328, 0x5932b0, 0x800000},
		};

		/// How much farther on than the US program another one has each part of these.
		struct Moved
		{
			u32 options, values, clock; // the options with the fonts, the clock, and all other values
			u32 gauges, waiting_place, player; // the functions of these objects
			u32 signs;
		};
		constexpr Program Move(const Moved& by)
		{
			Program p = US;
			for (u32* const value : {&p.places.players, &p.places.status, &p.places.places, &p.places.cars, &p.places.lists, &p.places.roads,
					 &p.places.road_points, &p.places.road_count, &p.game, &p.heat.place})
				*value += by.values;
			p.places.clock += by.clock;
			p.options += by.options;
			p.fonts += by.options;
			p.places.player_kind += by.player;
			p.places.display_kind += by.gauges;
			for (Gauge* const gauge : {&p.dial, &p.bottle, &p.slow, &p.heat, &p.crew, &p.race_data, &p.table, &p.small_map, &p.caught_ring})
				gauge->functions += by.gauges;
			p.waiting_place += by.waiting_place;
			p.signs = by.signs;
			return p;
		}
		constexpr Program COLLECTORS = Move({0, 0, 0, 0, 0x10, 0x20, 0u - 0x200}); // SLUS-21494
		constexpr Program EUROPE = Move({0x180, 0x180, 0x180, 0x70, 0x80, 0x1d0, 0x180}); // SLES-54321
		constexpr Program EUROPE_COLLECTORS = Move({0x180, 0x180, 0x180, 0x70, 0x70, 0x1c0, 0x300}); // SLES-54492
		constexpr Program RUSSIAN = Move({0x480, 0x510, 0x500, 0x360, 0x360, 0x490, 0u - 0x480}); // SLES-54324

		/// The game's memory, and the program in it.
		struct Guest : Memory
		{
			const Program& at;
		};

		/// What the game keeps for the player's profile.
		u32 FindProfile(const Guest& m)
		{
			const u32 options = m.Object(m.at.options), profiles = options ? m.Object(options + 0xd8) : 0;
			return profiles ? m.Object(profiles) : 0;
		}

		bool ReadCar(const Guest& m, const Records& r, Frame& f)
		{
			NeedForSpeedCarbonFrame panel{f};
			const u32 body = Part(m, r.car, BODY), engine = Part(m, r.car, ENGINE), gears = Part(m, r.car, GEARS);
			const u32 limits = engine ? m.Object(engine + 0x120) : 0, profile = FindProfile(m);
			const Motor motor = {std::abs(m.Read<float>(body + 0xa8)), m.Read<float>(engine + 0x14c), m.Read<float>(limits + 0x54),
				m.Read<float>(limits + 0x58), m.Read<s32>(gears + 0x74)};
			if (!body || !limits || !gears || !ReadMotor(motor, !profile || m.Read<u8>(profile + 0x24218) != 1, f))
				return false;
			panel.dialEnd() = motor.most <= 8000 ? 8000 : 10000; // the game has a picture for each
			panel.redLine() = std::min(static_cast<s32>(motor.red), panel.dialEnd());

			const u32 bottle = m.Object(engine + 0x100);
			panel.nitrous() = bottle && m.Read<float>(bottle + 0x10) > 0 ? Full(m.Read<float>(engine + 0xd8)) : -1;
			panel.slowMotion() = Full(m.Read<float>(r.player + 0x5c));
			// Its full steps are written beside the gauge, which shows how much of the next one there is. In a race it is dark.
			const u32 fame = Part(m, r.car, FAME), gauge = Find(m, r.display, m.at.heat);
			const float heat = fame && gauge && m.Read(gauge + 0x28) ? m.Read<float>(fame + 0x40) : 0;
			panel.heat() = heat > 0 && heat < 20 ? static_cast<s32>(heat * 1000) : 0;
			return true;
		}

		/// The one of his crew who drives with him, or 0.
		u32 FindWingman(const Guest& m, const Records& r)
		{
			const u32 driver = Part(m, r.car, m.at.places.driver);
			return driver ? m.Object(driver + 0x2f4) : 0;
		}

		void ReadCrew(const Guest& m, const Records& r, Frame& f)
		{
			NeedForSpeedCarbonFrame panel{f};
			panel.crew() = -1;
			const u32 wingman = FindWingman(m, r), mind = wingman ? Part(m, wingman, MIND) : 0;
			const float ready = mind ? m.Read<float>(mind + 0x84) : -1;
			const u32 kind = m.Read(mind + 0x90);
			if (ready >= 0 && ready <= 1 && kind >= 2 && kind <= 4) // the game has a sign for these
			{
				panel.crew() = static_cast<s32>(ready * 1000);
				panel.wingman() = kind - 1;
			}
		}

		enum KindInCarbon : s32
		{
			CHALLENGE = 8, // to get away from the police, for one
			DRIFT = 11,
			CANYON_DRIFT = 12,
			CANYON = 13,
			PURSUIT_TAG = 14,
			PURSUIT_KNOCKOUT = 15,
		};

		/// In a drift he is alone on the road. The game has a tree of the drivers with their points, by their numbers, of which his is 0.
		void ReadPoints(const Guest& m, Frame& f)
		{
			NeedForSpeedCarbonFrame panel{f};
			struct Entry
			{
				u32 number, at;
				s32 points;
			};
			std::vector<Entry> entries;
			const u32 game = m.Object(m.at.game), board = game ? m.Object(game + 0x44) : 0;
			std::vector<u32> next = {board ? m.Object(board + 0xfc) : 0};
			while (!next.empty() && entries.size() < 16)
			{
				const u32 at = next.back();
				next.pop_back();
				if (!at)
					continue;
				entries.push_back({m.Read(at + 0x10), at, m.Read<s32>(at + 0x20)});
				next.push_back(m.Object(at));
				next.push_back(m.Object(at + 4));
			}
			std::ranges::sort(entries, [](const Entry& a, const Entry& b) { return a.points != b.points ? a.points > b.points : a.number < b.number; });
			for (const Entry& e : entries)
			{
				if (panel.board() == BOARD_ROWS)
					break;
				const u32 slot = panel.board()++;
				CopyName(m, e.at + 0x4c, f, slot);
				panel.gap(slot) = std::clamp(e.points, 0, 99999999);
				panel.owner(slot) = e.number == 0;
				if (e.number != 0)
					continue;
				panel.shown() |= SHOWS_POINTS | SHOWS_RANK;
				panel.score() = panel.gap(slot);
				panel.rank() = panel.board();
				panel.cars() = static_cast<s32>(entries.size());
			}
		}

		void ReadRace(const Guest& m, const Race& race, Frame& f)
		{
			NeedForSpeedCarbonFrame panel{f};
			panel.covered() = -1;
			if (race.kind < 0 || race.kind == CHALLENGE)
				return;
			// In some of them the game takes away what else he could use, and has its bars dark.
			if (race.kind >= DRIFT && race.kind <= CANYON)
				panel.slowMotion() = -1;
			if ((race.kind >= CANYON && race.kind <= PURSUIT_KNOCKOUT) || !m.Read(race.race + 0x24))
				panel.nitrous() = -1;
			if (race.kind == DRIFT || race.kind == CANYON_DRIFT)
				ReadPoints(m, f);
			const float sum = m.Read<float>(race.own + SUM);
			if (race.kind == CANYON && sum >= 0 && sum < 1e8f)
			{
				panel.shown() |= SHOWS_POINTS;
				panel.score() = static_cast<s32>(sum);
			}
			const s32 rank = m.Read<s32>(race.own + 0x34);
			const bool has_table = race.cars > 1 && !(panel.shown() & SHOWS_POINTS);
			if (has_table && rank >= 1 && rank <= race.cars)
			{
				panel.shown() |= SHOWS_RANK;
				panel.rank() = rank;
				panel.cars() = race.cars;
			}
			ReadWay(m.at.places, m, race, f);
			const bool traps = race.kind == SPEED_TRAPS;
			if (traps)
				panel.shown() |= SHOWS_SPEEDS;
			if (!(panel.shown() & SHOWS_POINTS))
				ReadTime(m.at.places, m, race, race.kind == TOLLBOOTH, f);
			if (!has_table)
				return;
			// His own crew has its colour in the table.
			const auto beside = [&](u32 driver) -> std::optional<s32> {
				const float speeds = m.Read<float>(driver + SUM); // in kilometres an hour
				if (!traps || !(speeds >= 0 && speeds < 99999))
					return {};
				return std::lround(speeds * (panel.miles() ? METRES_TO_MILES / METRES_TO_KILOMETRES : 1));
			};
			ReadTable(m.at.places, m, race, f, beside, [&](u32 driver) { return m.Read(driver + 0x2c) == m.Read(race.own + 0x2c) ? BOARD_CREW : 0; });
		}

		// ---- The map -------------------------------------------------------------------------------------------------------

		// The game has one large picture of all roads. It shows the city, and each canyon lies in an empty part of it.
		constexpr s32 WHOLE = 4096;
		constexpr float WORLD = 16000, WORLD_WEST = -7300, WORLD_NORTH = 14000; // in metres

		/// A square of that picture, in its pixels.
		struct Region
		{
			s32 left, top, size;

			Square InWorld() const { return {left * WORLD / WHOLE + WORLD_WEST, WORLD_NORTH - top * WORLD / WHOLE, size * WORLD / WHOLE}; }
		};
		constexpr Region REGIONS[] = {{1896, 2520, 1614}, {1548, 132, 728}, {3426, 204, 600}, {92, 220, 392}, {772, 156, 544}, {2496, 304, 600},
			{760, 972, 544}, {3360, 1020, 728}, {2700, 1100, 608}, {1404, 1432, 308}, {-20, 1832, 460}, {864, 1832, 460}, {1124, 2888, 388}};

		/// The number of the region that a place is in, from 1, or 0.
		s32 FindRegion(float east, float north)
		{
			for (s32 i = 0; i < static_cast<s32>(std::size(REGIONS)); i++)
			{
				if (REGIONS[i].InWorld().Has(east, north))
					return i + 1;
			}
			return 0;
		}

		constexpr u32 RIVALS = 3, POLICE = 4, ROADBLOCKS = 11; // the game's lists of cars

		void ReadMap(const Guest& m, const Records& r, const Race& race, Frame& f)
		{
			NeedForSpeedCarbonFrame panel{f};
			const std::optional<Car> car = FindCar(m, r.car);
			const s32 region = car ? FindRegion(car->east, car->north) : 0;
			if (!region)
				return;
			const Square square = REGIONS[region - 1].InWorld();
			panel.scene() = region;
			panel.east() = square.East(car->east);
			panel.north() = square.North(car->north);
			panel.facing() = car->Facing();
			const u32 profile = FindProfile(m);
			panel.turned() = MapTurn(m.at.places, m, profile ? profile + 0x241d8 : 0, *car);

			const u32 wingman = FindWingman(m, r);
			const auto cars = [&](u32 number, RoadMark kind, u32 colour) {
				ForCars(m.at.places, m, number, [&](u32 body, const Car& c) { MarkCar(f, square, c, kind, body == wingman ? 0x9bff41 : colour, c.Facing()); });
			};
			// The police comes first, for they are the ones to look out for.
			if (panel.chase())
				cars(POLICE, RoadMark::Police, 0x4f7dff);
			cars(ROADBLOCKS, RoadMark::Roadblock, 0xffffff);
			if (race.kind < 0)
				return;
			MarkCheckpoints(m.at.places, m, square, f);
			cars(RIVALS, RoadMark::Rival, 0xf29000);
		}

		/// What he owns is in the menu only. Without a race he is in his career.
		s32 ReadMoney(const Guest& m, const Race& race, const Frame& f)
		{
			NeedForSpeedCarbonView panel{f};
			const u32 profile = FindProfile(m);
			const s32 money = m.Read<s32>(profile + 0x24354);
			return profile && race.kind == NO_RACE && !panel.chase() && money >= 0 ? money : -1;
		}

		template <const Program& P>
		bool Read(const Memory& memory, Frame& f)
		{
			NeedForSpeedCarbonFrame panel{f};
			const Guest m{memory, P};
			const std::optional<Records> records = FindPlayer(m.at.places, m);
			// It has some gauges in every case while he drives, and none in the menus, films and messages.
			constexpr u32 always = 0x10000000;
			if (!records || !(m.Read(records->display + LAST) & always) || !ReadCar(m, *records, f))
				return false;
			const Race race = FindRace(m.at.places, m, *records);
			ReadRace(m, race, f);
			if (m.Read(records->display + LAST) & SHOWS_CHASE)
				ReadChase(m.at.places, m, *records, race.kind == PURSUIT_TAG ? 3 : 5, f);
			ReadCrew(m, *records, f);
			ReadMap(m, *records, race, f);
			panel.money() = ReadMoney(m, race, f);
			panel.painted() = panel.scene() ? ReadPainted(m.at.places, m, race, panel.scene()) : 0;
			return true;
		}

		template <const Program& P>
		std::vector<Switch> Switches(const Memory& memory)
		{
			const Guest m{memory, P};
			const std::optional<Records> records = FindPlayer(m.at.places, m);
			if (!records)
				return {};
			constexpr u32 dial = Bit(Item::Speed), never = ~0u;
			const bool known = FindRace(m.at.places, m, *records).kind != UNKNOWN_RACE;
			return SwitchesOf(m, records->display, {{dial, P.dial}, {dial, P.bottle}, {dial, P.slow}, {Bit(Item::Heat), P.heat},
				{Bit(Item::Crew), P.crew}, {known ? Bit(Item::Rank) | Bit(Item::Lap) | Bit(Item::Times) : never, P.race_data},
				{known ? Bit(Item::Rank) : never, P.table}, {Bit(Item::Map), P.small_map}, {Bit(Item::Map) | Bit(Item::Wanted), P.caught_ring}},
				Bit(Item::Wanted), CHASE);
		}

		// ---- Pictures ------------------------------------------------------------------------------------------------------

		// In the order of the panel's own list.
		constexpr Sign SIGN_LIST[] = {{0xb01408, "MINIMAP_ICON_CAR"}, {0xb01618, "MINIMAP_ICON_EVENT"}, {0xb00cc8, "MINIMAP_ICON_EVENT_OWNED"},
			{0xb007c0, "MINIMAP_ICON_EVENT_BOSSRACE"}, {0xb0002c, "MINIMAP_ICON_EVENT_BOSSRACE_OWNED"}, {0xb01ca4, "MINIMAP_ICON_EVENT_RACEWAR"},
			{0xaff308, "MINIMAP_ICON_EVENT_RACEWAR_OWNED"}, {0xafe800, "MINIMAP_ICON_CAR_LOT"}, {0x95afe4, "SAFEHOUSE_ICON"},
			{0xafeb68, "MINIMAP_ICON_CHOP_SHOP"}, {0xb00178, "MINIMAP_ICON_CHECKPOINT"}, {0xafe8d4, "MINIMAP_ICON_FINISHLINE"},
			{0xafe790, "MINIMAP_ICON_ROADBLOCK"}, {0xb012bc, "MINIMAP_ICON_SPEEDTRAP"}, {0xb00dac, "MINIMAP_ICON_PURSUIT_BREAKER"},
			{0xb01e60, "MINIMAP_ICON_HIDING_SPOT"}, {0xb018f4, "HEAT_ICON"}};
		constexpr Sign HUD_SIGN_LIST[] = {{0x985da8, "NOS_ICON"}, {0x9863fc, "SPEEDBREAKER_ICON"}, {0x98602c, "HUD_GEAR"}, {0x986544, "COPS_INVOLVED"},
			{0x986a04, "COPS_DESTROYED"},
			{0xb00e90, "TIMER_ICON"}, {0x98709c, "POINTS_ICON"}};
		// In the order of the panel's field for it.
		constexpr Sign CREW_SIGN_LIST[] = {{0xb02528, "WINGMAN_BLOCKER"}, {0xafee68, "WINGMAN_PATHFINDER"}, {0xb00ef4, "WINGMAN_DRAFTER"}};
		template <const Program& P>
		constexpr SignSheet SIGNS_ON_MAP = {"signs", SIGN_LIST, 32, 3, P.signs};
		template <const Program& P>
		constexpr SignSheet SIGNS_ON_DISPLAY = {"instruments", HUD_SIGN_LIST, 32, 3, P.signs};
		template <const Program& P>
		constexpr SignSheet SIGNS_OF_CREW = {"crew", CREW_SIGN_LIST, 64, 2, P.signs};

		/// The part of the map that the player is on.
		std::optional<Square> FindSquare(const Guest& m, const std::optional<Records>& records)
		{
			const std::optional<Car> car = records ? FindCar(m, records->car) : std::nullopt;
			const s32 region = car ? FindRegion(car->east, car->north) : 0;
			return region ? std::optional(REGIONS[region - 1].InWorld()) : std::nullopt;
		}

		template <const Program& P>
		bool GatherMarks(Bytes memory, Buffer& data)
		{
			const Guest m{{memory}, P};
			const std::optional<Square> square = FindSquare(m, FindPlayer(m.at.places, m));
			if (!square)
				return false;
			GatherPlaces(m.at.places, m, *square, data, [&](u32 name, u32 colour) -> s32 {
				// The small map has the same sign in another colour for a race that he has won, and the map in the menu a tick.
				constexpr s32 race = 1, race_won = 2;
				constexpr u32 won = 0xf0e600;
				const s32 sign = NumberOfSign(SIGN_LIST, name);
				return sign == race && colour == won ? race_won : sign;
			});
			return true;
		}

		/// Where the finish of a race is, which is one of the places in its world that the game waits for him at.
		std::optional<Car> FindFinish(const Guest& m, const Race& race)
		{
			constexpr u32 places = 0x10150;
			const std::optional<u32> number = race.kind < 0 ? std::nullopt : FinishOf(m, race);
			const u32 game = m.Object(m.at.game);
			u32 place = number && game ? m.Object(game + places + 0x1c) : 0;
			for (int i = 0; i < 1000 && place; i++, place = m.Object(place + 0x1c))
			{
				const u32 named = m.Object(place);
				if (m.Read(place + 0x20) == m.at.waiting_place && named && m.Read(named + 0x10) == *number)
					return WaitingPlace(m, place);
			}
			return {};
		}

		template <const Program& P>
		bool GatherRoute(Bytes memory, Buffer& data)
		{
			const Guest m{{memory}, P};
			const std::optional<Records> records = FindPlayer(m.at.places, m);
			const std::optional<Square> square = FindSquare(m, records);
			if (!square)
				return false;
			const Race race = FindRace(m.at.places, m, *records);
			GatherCourse(m.at.places, m, race, FindFinish(m, race), *square, data);
			return true;
		}

		template <const Program& P>
		constexpr Drawing PLACES_DRAWING = {GatherMarks<P>, DrawPlaces};
		template <const Program& P>
		constexpr Drawing COURSE_DRAWING = {GatherRoute<P>, DrawCourse};
		template <const Program& P>
		constexpr Font TEXTS = {{P.fonts, 0x50}, "font_nfs_body", "letters", FONT_CHARACTERS, 12, 20, 24, 0, 4, Font::LATE};
		template <const Program& P>
		constexpr Font TITLES = {{P.fonts, 0x50}, "font_nfs_title", "digits", FONT_CHARACTERS, 12, 30, 34, 4, 4, Font::LATE};
		// The first two change with the course and with what he has won.
		template <const Program& P>
		constexpr Texture TEXTURES[] = {Drawn("places", PLACES_DRAWING<P>), Drawn("course", COURSE_DRAWING<P>), Drawn("signs", SIGNS<SIGNS_ON_MAP<P>>),
			Drawn("instruments", SIGNS<SIGNS_ON_DISPLAY<P>>), Drawn("crew", SIGNS<SIGNS_OF_CREW<P>>), Drawn("letters", LETTERS<TEXTS<P>>),
			Drawn("digits", LETTERS<TITLES<P>>)};

		/// The roads of a region, and in the city its districts behind them.
		bool PublishMap(const SectorReader& read, s32 scene, const Publish& publish)
		{
			if (scene < 1 || scene > static_cast<s32>(std::size(REGIONS)))
				return false;
			const Region& region = REGIONS[scene - 1];
			constexpr std::string_view roads_name = "TRACKS\\L5RA\\MINI_MAP_CASINOTOWN_LOCKED.BIN", maps_name = "TRACKS\\L5RA\\TRACKMAPS.BIN";
			const Buffer roads = ReadFile(read, NumberOf(roads_name));
			if (roads.empty())
				return false;
			std::vector<float> covered(static_cast<size_t>(region.size) * region.size);
			const auto cover = [&](s32 x, s32 y, u32 pixel) { covered[y * region.size + x] = static_cast<float>(pixel >> 8 & 0xff) / 255; };
			if (!ForMapPieces(roads, "MINI_MAP_CASINOTOWN_LOCKED_CHOP", region.left, region.top, region.size, cover))
				return false;

			// The districts' borders lie in a smaller picture, at this place in the large one.
			constexpr s32 BORDERS = 512;
			constexpr float BORDERS_LEFT = 1895.6f, BORDERS_TOP = 2521.5f, BORDERS_SCALE = 3.15f;
			std::vector<float> border, inside;
			if (scene == 1)
			{
				const Buffer maps = ReadFile(read, NumberOf(maps_name)), found = ReadTexture(maps, NumberOf("TRACK_MAP_UNLOCK_1_REGIONS"), BORDERS, BORDERS, 8);
				constexpr Texture texture = {"districts", BORDERS, BORDERS, 8, Layout::Upload, 0, 0};
				const auto keep = [&](const char*, int, int, int, const std::vector<u32>& pixels) {
					for (const u32 pixel : pixels)
						border.push_back(static_cast<float>(pixel >> 24) / 255);
					return true;
				};
				const Bytes whole = found;
				if (found.empty() || !Decode(texture, whole.first(BORDERS * BORDERS), whole.subspan(BORDERS * BORDERS), keep))
					return false;
				// What cannot be reached from the corner is inside.
				inside.assign(border.size(), 1);
				std::vector<s32> next = {0};
				inside[0] = 0;
				while (!next.empty())
				{
					const s32 at = next.back(), x = at % BORDERS, y = at / BORDERS;
					next.pop_back();
					const auto go = [&](s32 to, bool is_in) {
						if (is_in && inside[to] > 0 && border[to] < 0.55f)
						{
							inside[to] = 0;
							next.push_back(to);
						}
					};
					go(at - 1, x > 0);
					go(at + 1, x < BORDERS - 1);
					go(at - BORDERS, y > 0);
					go(at + BORDERS, y < BORDERS - 1);
				}
			}

			constexpr s32 width = 1280;
			const float scale = static_cast<float>(region.size) / width;
			std::vector<u32> city(width * width);
			for (s32 y = 0; y < width; y++)
			{
				for (s32 x = 0; x < width; x++)
				{
					const float from_x = (x + 0.5f) * scale - 0.5f, from_y = (y + 0.5f) * scale - 0.5f;
					std::array<float, 3> colour = {6, 20, 24};
					const auto mix = [&](const std::array<float, 3>& with, float part) {
						for (int c = 0; c < 3; c++)
							colour[c] += (with[c] - colour[c]) * std::clamp(part, 0.0f, 1.0f);
					};
					if (!border.empty())
					{
						const float at_x = (region.left + from_x + 0.5f - BORDERS_LEFT) / BORDERS_SCALE - 0.5f;
						const float at_y = (region.top + from_y + 0.5f - BORDERS_TOP) / BORDERS_SCALE - 0.5f;
						mix({24, 78, 76}, Between(inside, BORDERS, at_x, at_y));
						mix({3, 12, 14}, Between(border, BORDERS, at_x, at_y));
					}
					mix({178, 214, 208}, Between(covered, region.size, from_x, from_y));
					city[y * width + x] = 0xff000000 | static_cast<u32>(colour[0]) << 16 | static_cast<u32>(colour[1]) << 8 | static_cast<u32>(colour[2]);
				}
			}
			return publish("city", width, width, -1, city);
		}

		template <const Program& P>
		constexpr Panel PANEL = {.read = Read<P>, .memory = TEXTURES<P>, .disc = PublishMap, .switches = Switches<P>};
	} // namespace

	constexpr Panel CarbonPanel = PANEL<US>;
	constexpr Panel CarbonCollectorsPanel = PANEL<COLLECTORS>;
	constexpr Panel CarbonEuropePanel = PANEL<EUROPE>;
	constexpr Panel CarbonEuropeCollectorsPanel = PANEL<EUROPE_COLLECTORS>;
	constexpr Panel CarbonRussianPanel = PANEL<RUSSIAN>;
} // namespace GamePanels
