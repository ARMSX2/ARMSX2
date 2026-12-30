// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Need for Speed: Undercover, the US disc.

#include "GamePanels/NeedForSpeedUndercoverFrame.h"
#include "GamePanels/NeedForSpeedLater.h"

namespace GamePanels
{
	using namespace NeedForSpeed;

	namespace
	{
		constexpr Later AT = {
			.players = 0x691528,
			.player_kind = 0x5eb9a0,
			.display_kind = 0x5c97c8,
			.status = 0x685e70,
			.clock = 0x6e0850,
			.places = 0x686030,
			.place_list = 0x328,
			.checkpoint = 26,
			.cars = 0x691e38,
			.lists = 0x690a28,
			.list_size = 0x48,
			.driver = 0x1542a8,
			.state = {.cars = 0xf80, .on = 0xf88, .race = 0xf90, .clock = 0xf98, .extra = 0xfac, .gates = 0xfd4, .traps = 0x1e10},
			.settings = {.laps = 0x26, .kind = 0x29},
			.kinds = {.knockout = 3, .pursuit_knockout = 13, .last = 25},
			.drivers = {.size = 0x3d0, .number = 4, .name = 12, .finished = 0, .finished_bits = 1, .out = 0, .out_bits = 4,
				.lap_covered = 0x4c, .lap = 0x50, .gate = 0x58, .trap = 0x9c, .clock = 0x18c, .times = 0x1e4},
			.chase = {.time = 0x154, .held = 0x184, .lost = 0x1ac, .left = 0x1b0, .whole = 0x1b4, .near = 0x1c0, .police = 0x1f0, .wrecked = 0x1f4, .backup = 0x2c0},
			.roads = 0x6cf888,
			.road_points = 0x6cf884,
			.road_count = 0x6d186c,
			.road_left_out = 0x80,
		};
		constexpr u32 OPTIONS = 0x683790, POLICE_MANAGER = 0x6905f8, SKILL = 0x6862b0;
		constexpr u32 BODY = 0x153530, ENGINE = 0x153d28, GEARS = 0x153d48, FAME = 0x152c40; // the parts of a car

		constexpr Gauge DIAL = {0x238, 0x5c9888, 2}, BOTTLE = {0x244, 0x5c9928, 0x800}, SLOW = {0x248, 0x5c9900, 0x40000};
		constexpr Gauge RACE_DATA = {0x260, 0x5c9750, 0x2000000}, SMALL_MAP = {0x278, 0x5c9a20, 0x10000};
		constexpr Gauge HEAT = {0x6849a8, 0x5c9d18, 0x4000, true}; // on the small map's rim
		constexpr Gauge POLICE_LIGHT = {0x24c, 0x5c98d8, 0x400000}; // there as well, where the police comes from
		constexpr u32 SHOWS_CHASE = 0x8000000;
		constexpr Group CHASE = {0x228, 0x60, {0xcbe1a10a}};
		constexpr u32 SHOWS_FACTOR = 0x8000; // a gauge that is on the dial and goes with it

		/// What the player has chosen in the game's options, or 0.
		u32 FindOptions(const Memory& m)
		{
			const u32 options = m.Object(OPTIONS), profiles = options ? m.Object(options + 0xfc) : 0, profile = profiles ? m.Object(profiles) : 0;
			return profile ? profile + 0x2aa10 : 0;
		}

		bool ReadCar(const Memory& m, const Records& r, Frame& f)
		{
			NeedForSpeedUndercoverFrame panel{f};
			const u32 body = Part(m, r.car, BODY), engine = Part(m, r.car, ENGINE), gears = Part(m, r.car, GEARS);
			const u32 limits = engine ? m.Object(engine + 0x124) : 0, options = FindOptions(m);
			const Motor motor = {std::abs(m.Read<float>(body + 0xa8)), m.Read<float>(engine + 0x150), m.Read<float>(limits + 0x54),
				m.Read<float>(limits + 0x50), m.Read<s32>(gears + 0x74)};
			if (!body || !limits || !gears || !ReadMotor(motor, !options || m.Read<u8>(options + 0x40) != 1, f))
				return false;
			panel.dialEnd() = static_cast<s32>(motor.most); // the scale has no numbers, and goes to the most that this motor does

			const u32 bottle = m.Object(engine + 0x104), fame = Part(m, r.car, FAME);
			panel.nitrous() = bottle && m.Read<float>(bottle + 0x10) > 0 ? Full(m.Read<float>(engine + 0xd8)) : -1;
			panel.slowMotion() = Full(m.Read<float>(r.player + 0x5c));
			// By how much his driving multiplies what he wins.
			constexpr s32 needed = 1000;
			const u32 skill = m.Read(r.display + LAST) & SHOWS_FACTOR ? m.Object(SKILL) : 0;
			const s32 halves = skill ? m.Read<s32>(skill + 8) + 1 : 0, left = m.Read<s32>(skill + 4);
			if (halves > 0 && halves < 100 && left >= 0 && left <= needed)
			{
				panel.factor() = halves;
				panel.experience() = needed - left;
				panel.experienceCap() = needed;
			}
			// The heat's full steps are written beside the small map, from the first one on, and its rim shows how much of the next one there is.
			// Below the first one the heat is dark, but not while they are after him.
			const float heat = fame ? m.Read<float>(fame + 0x40) : 0, least = m.Read(r.display + LAST) & SHOWS_CHASE ? 0.001f : 1;
			panel.heat() = heat >= least && heat < 20 ? static_cast<s32>(heat * 1000) : 0;
			return true;
		}

		/// What he has just done well, with the points for it. The game writes it beside the dial, and it goes with the dial.
		void ReadPraise(const Memory& m, const Records& r, Frame& f)
		{
			NeedForSpeedUndercoverFrame panel{f};
			constexpr Gauge praise = {0x284, 0x5c94d8, SHOWS_FACTOR};
			constexpr u32 no_message = 0x1744b3; // the name of what the message does while there is none
			constexpr u32 rows = 3;
			const u32 gauge = m.Read(r.display + LAST) & praise.bits ? Find(m, r.display, praise) : 0, message = gauge ? m.Object(gauge + 0x50) : 0;
			const u32 action = message ? m.Object(message + 0x58) : 0, text = action ? m.Object(message + 0x64) : 0;
			const u32 letters = text && m.Read(action + 0x30) != no_message ? m.Object(text + 0x68) : 0;
			for (u32 i = 0, put = 0; letters && i < rows * BOARD_NAME; i++)
			{
				const u16 letter = m.Read<u16>(letters + i * 2);
				if (letter == '\n')
					continue;
				if (letter < 0x20 || letter > 0x7e)
					break;
				panel.setLetter(put / BOARD_NAME, put % BOARD_NAME, letter);
				panel.board() = put++ / BOARD_NAME + 1;
			}
		}

		enum KindInUndercover : s32
		{
			SPRINT = 0,
			CIRCUIT = 1,
			KNOCKOUT = 3,
			JOB = 9, // a mission, of which there are several
			PURSUIT_TAG = 12,
			TIMED_CIRCUIT = 15, // which the first one wins when the time is over
			GETAWAY = 22, // in which the gauge for a chase shows how far ahead he is
			WANTED = 23, // and the ones after it: challenges with the police, whose time is that of the chase
		};

		/// Whether the game marks the course on its small map. A mission says where to go in its own way.
		bool HasCourse(const Race& race) { return (race.kind >= SPRINT && race.kind <= SPEED_TRAPS) || race.kind == TIMED_CIRCUIT; }

		/// Whether the game shows in this race what the page has as well: the time, a place, and laps, gates or how far he is. Some
		/// missions have gauges of their own in the same place.
		bool IsPlainRace(const Memory& m, const Race& race)
		{
			switch (race.kind)
			{
				case NO_RACE:
				case SPRINT:
				case CIRCUIT:
				case KNOCKOUT:
				case TOLLBOOTH:
				case SPEED_TRAPS:
				case TIMED_CIRCUIT:
					return true;
				case JOB:
				{
					constexpr u32 with_a_gauge[] = {0x07bbf3a6, 0x1218f44f, 0x3177408a};
					const u32 own = m.Object(race.race);
					return own && std::ranges::find(with_a_gauge, m.Read(own + 0x14)) == std::end(with_a_gauge);
				}
				default:
					return false;
			}
		}

		void ReadRace(const Memory& m, const Race& race, Frame& f)
		{
			NeedForSpeedUndercoverFrame panel{f};
			panel.covered() = -1;
			panel.money() = -1;
			if (race.kind < 0)
				return;
			if (race.kind < WANTED)
				ReadTime(AT, m, race, race.kind != PURSUIT_TAG, f);
			const s32 rank = m.Read<s32>(race.own + 0x34);
			if (HasCourse(race))
			{
				if (race.cars > 1 && rank >= 1 && rank <= race.cars)
				{
					panel.shown() |= SHOWS_RANK;
					panel.rank() = rank;
					panel.cars() = race.cars;
				}
				ReadWay(AT, m, race, f);
			}
			if (race.kind == TIMED_CIRCUIT)
			{
				const float driven = m.Read<float>(race.own + 0x3c) / 100 * m.Read<float>(race.status + 0x1af0);
				panel.laps() = 0; // the race has a number of them that nobody gets to
				panel.driven() = driven > 0 && driven < 1e6f ? static_cast<s32>(driven * (panel.miles() ? 3.28084f : 1)) : 0;
			}
			const float bounty = m.Read<float>(race.status + 0x2174);
			if (bounty > 0 && bounty < 1e8f)
				panel.money() = static_cast<s32>(bounty);
		}

		// ---- The map -------------------------------------------------------------------------------------------------------

		// The game has one large picture of its world, on which this is the place of the whole of it, in metres. Nothing is on its lower
		// part, so the page has the rest of it in the middle of a square of the same size.
		constexpr float WORLD = 8885, WORLD_WEST = -3419, WORLD_NORTH = 4825;
		constexpr s32 WHOLE = 4096, ABOVE = 372;
		constexpr Square SQUARE = {WORLD_WEST, WORLD_NORTH + ABOVE * WORLD / WHOLE, WORLD};
		constexpr s32 SCENE = 1;

		constexpr u32 RIVALS = 3, POLICE = 4, ROADBLOCKS = 11; // the game's lists of cars

		/// Goes over the places that the drivers have to go through, in their order. The last one is the finish.
		template <typename Use>
		void ForGates(const Memory& m, const Race& race, const Use& use)
		{
			const u32 first = m.Object(race.status + 0xfec), end = first ? m.Read(race.status + 0xff0) : 0;
			for (s32 i = 0; i < 64 && first + i * 4 < end; i++)
			{
				if (const u32 place = m.Object(first + i * 4))
					use(i, place);
			}
		}

		void ReadMap(const Memory& m, const Records& r, const Race& race, Frame& f)
		{
			NeedForSpeedUndercoverFrame panel{f};
			const std::optional<Car> car = FindCar(m, r.car);
			if (!car || !SQUARE.Has(car->east, car->north))
				return;
			panel.scene() = SCENE;
			panel.east() = SQUARE.East(car->east);
			panel.north() = SQUARE.North(car->north);
			panel.facing() = car->Facing();
			panel.turned() = MapTurn(AT, m, FindOptions(m), *car);

			// The colours of the first three rivals, one after the other. Races with more of them have not been seen.
			constexpr u32 colours[] = {0xff013d, 0xcdfb00, 0xffba16};
			const auto cars = [&](u32 number, RoadMark kind, std::span<const u32> of) {
				size_t i = 0;
				ForCars(AT, m, number, [&](u32, const Car& c) { MarkCar(f, SQUARE, c, kind, of[i++ % of.size()], c.Facing()); });
			};
			constexpr u32 white[] = {0xffffff};
			// The police comes first, for they are the ones to look out for.
			if (panel.chase())
				cars(POLICE, RoadMark::Police, white);
			cars(ROADBLOCKS, RoadMark::Roadblock, white);
			if (race.kind == TOLLBOOTH)
			{
				ForGates(m, race, [&](s32 number, u32 place) {
					// The first one is the start and the last one the finish, which has a sign of its own.
					if (number > panel.gate() && number < panel.gates())
						MarkCar(f, SQUARE, WaitingPlace(m, place), RoadMark::Checkpoint, 0xf29010, -1);
				});
			}
			if (race.kind >= 0)
				cars(RIVALS, RoadMark::Rival, colours);
		}

		bool Read(const Memory& m, Frame& f)
		{
			NeedForSpeedUndercoverFrame panel{f};
			// It has some gauges in every case while he drives, and none in the menus, films and messages. This is one that stays.
			constexpr u32 always = 0x20;
			const std::optional<Records> records = FindPlayer(AT, m);
			if (!records || !(m.Read(records->display + LAST) & always) || !ReadCar(m, *records, f))
				return false;
			ReadPraise(m, *records, f);
			const Race race = FindRace(AT, m, *records);
			ReadRace(m, race, f);
			if (m.Read(records->display + LAST) & SHOWS_CHASE && race.kind != GETAWAY)
				ReadChase(AT, m, *records, race.kind == PURSUIT_TAG ? 3 : 5, f);
			// The gauge has only those that are near.
			if (const u32 police = m.Object(POLICE_MANAGER); panel.chase() && police)
				panel.police() = std::clamp(m.Read<s32>(police + 0x80), 0, 999);
			ReadMap(m, *records, race, f);
			panel.painted() = panel.scene() ? ReadPainted(AT, m, race, panel.chase() ? 2 : 1) : 0;
			return true;
		}

		std::vector<Switch> Switches(const Memory& m)
		{
			const std::optional<Records> records = FindPlayer(AT, m);
			if (!records)
				return {};
			constexpr u32 dial = Bit(Item::Speed), never = ~0u;
			const Race race = FindRace(AT, m, *records);
			return SwitchesOf(m, records->display, {{dial, DIAL}, {dial, BOTTLE}, {dial, SLOW},
				{IsPlainRace(m, race) ? Bit(Item::Rank) | Bit(Item::Lap) | Bit(Item::Times) : never, RACE_DATA},
				{Bit(Item::Map), SMALL_MAP}, {Bit(Item::Heat), HEAT},
				{Bit(Item::Map) | Bit(Item::Wanted), POLICE_LIGHT}}, race.kind != GETAWAY ? Bit(Item::Wanted) : never, CHASE);
		}

		// ---- Pictures ------------------------------------------------------------------------------------------------------

		// In the order of the panel's own list.
		constexpr Sign SIGN_LIST[] = {{0xb47fbc, "MINIMAP_ICON_CAR"}, {0xb48238, "MINIMAP_ICON_EVENT"}, {0xb47a30, "MINIMAP_ICON_EVENT_OWNED"},
			{0xb47600, "MINIMAP_ICON_EVENT_BOSSRACE"}, {0xb46e68, "MINIMAP_ICON_EVENT_BOSSRACE_OWNED"}, {0xb4892c, "MINIMAP_ICON_EVENT_RACEWAR"},
			{0xb46484, "MINIMAP_ICON_EVENT_RACEWAR_OWNED"}, {0x957118, "SAFEHOUSE_ICON"}, {0xb46fb4, "MINIMAP_ICON_CHECKPOINT"},
			{0xb45abc, "MINIMAP_ICON_FINISHLINE"}, {0xb4597c, "MINIMAP_ICON_ROADBLOCK"}, {0xb47e70, "MINIMAP_ICON_SPEEDTRAP"},
			{0xb47aa4, "MINIMAP_ICON_PURSUIT_BREAKER"}, {0xb48bc0, "MINIMAP_ICON_HIDING_SPOT"}, {0xb48514, "HEAT_ICON"}, {0xb47b88, "TIMER_ICON"},
			{0x9950e4, "COPS_INVOLVED"}, {0x995860, "COPS_DESTROYED"}};
		constexpr s32 PURSUIT_BREAKER_SIGN = 12, HIDING_SPOT_SIGN = 13;
		constexpr SignSheet SIGN_SHEET = {"signs", SIGN_LIST};

		std::optional<Records> FindDriver(const Memory& m)
		{
			const std::optional<Records> records = FindPlayer(AT, m);
			const std::optional<Car> car = records ? FindCar(m, records->car) : std::nullopt;
			return car && SQUARE.Has(car->east, car->north) ? records : std::nullopt;
		}

		bool GatherMarks(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			const std::optional<Records> records = FindDriver(m);
			if (!records)
				return false;
			const bool chase = m.Read(records->display + LAST) & SHOWS_CHASE;
			GatherPlaces(AT, m, SQUARE, data, [&](u32 name, u32) -> s32 {
				// There are many places to hide at and to bring down on the police, which are of use only while they are after him.
				const s32 sign = NumberOfSign(SIGN_LIST, name);
				return (sign == PURSUIT_BREAKER_SIGN || sign == HIDING_SPOT_SIGN) && !chase ? -1 : sign;
			});
			return true;
		}

		bool GatherRoute(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			const std::optional<Records> records = FindDriver(m);
			if (!records)
				return false;
			Race race = FindRace(AT, m, *records);
			if (!HasCourse(race))
				race.kind = NO_RACE;
			std::optional<Car> finish;
			if (const std::optional<u32> number = race.kind < 0 ? std::nullopt : FinishOf(m, race))
			{
				ForGates(m, race, [&](s32, u32 place) {
					const u32 named = m.Object(place);
					if (named && m.Read(named + 0x10) == *number)
						finish = WaitingPlace(m, place);
				});
			}
			GatherCourse(AT, m, race, finish, SQUARE, data);
			return true;
		}

		constexpr Drawing PLACES_DRAWING = {GatherMarks, DrawPlaces}, COURSE_DRAWING = {GatherRoute, DrawCourse};
		constexpr Font TEXTS = {{0x65099c, 0x50}, "font_nfs_body", "letters", FONT_CHARACTERS, 12, 24, 26, 2, 4, Font::LATE};
		constexpr Font TITLES = {{0x65099c, 0x50}, "font_nfs_title", "titles", FONT_CHARACTERS, 12, 32, 28, 4, 3, Font::LATE};
		// The first two change with the course and with the marks.
		constexpr Texture TEXTURES[] = {Drawn("places", PLACES_DRAWING), Drawn("course", COURSE_DRAWING), Drawn("signs", SIGNS<SIGN_SHEET>),
			Drawn("letters", LETTERS<TEXTS>), Drawn("titles", LETTERS<TITLES>)};

		/// The map in half of the size that it has on the disc.
		bool PublishMap(const SectorReader& read, s32 scene, const Publish& publish)
		{
			const Buffer file = scene == SCENE ? ReadFile(read, NumberOf("TRACKS\\L2RA\\MINI_MAP.BIN")) : Buffer();
			if (file.empty())
				return false;
			constexpr s32 size = WHOLE / 2;
			std::vector<u32> city(size * size);
			const auto add = [&](s32 x, s32 y, u32 pixel) { city[y / 2 * size + x / 2] += pixel >> 2 & 0x3f3f3f; };
			if (!ForMapPieces(file, "MINI_MAP_CHOP", 0, -ABOVE, WHOLE, add))
				return false;
			// Its edges are black, and there is nothing above and below it. The page's ground goes on there.
			constexpr u32 ground = 0xff080f16;
			for (u32& pixel : city)
				pixel = 0xff000000 | std::max(pixel & 0xff0000, ground & 0xff0000) | std::max(pixel & 0xff00, ground & 0xff00) | std::max(pixel & 0xff, ground & 0xff);
			return publish("city", size, size, -1, city);
		}
	} // namespace

	constexpr Panel UndercoverPanel = {
		.read = Read,
		.memory = TEXTURES,
		.disc = PublishMap,
		.switches = Switches,
	};
} // namespace GamePanels
