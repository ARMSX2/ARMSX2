// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Need for Speed: Carbon, the US disc.

#include "GamePanels/NeedForSpeed.h"

#include <array>
#include <bit>
#include <optional>
#include <string>

namespace GamePanels
{
	using namespace NeedForSpeed;

	namespace
	{
		constexpr u32 PLAYERS = 0x64a7e8, STATUS = 0x647760, CLOCK = 0x698b70, OPTIONS = 0x645f40, PLACES = 0x6478c0, GAME = 0x6477e8;
		constexpr u32 CARS = 0x64b078; // a number and an object for each, in the order of the numbers
		constexpr u32 PLAYER_KIND = 0x5b2cb0, DISPLAY_KIND = 0x5931d0; // the functions of these objects

		struct Gauge
		{
			u32 place; // of its address in the record of the display
			u32 functions; // the address of its functions, for each a different one
			u32 bits; // what it shows for
			bool alone = false; // whether its address is at a place of its own instead
		};
		constexpr Gauge DIAL = {0x314, 0x593260, 2}, BOTTLE = {0x320, 0x593340, 0x800}, SLOW = {0x324, 0x5932d8, 0x40000};
		constexpr Gauge HEAT = {0x6471e0, 0x593720, 0x4000, true}, CREW = {0x330, 0x593318, 0x200000}, RACE_DATA = {0x340, 0x593158, 0x4000000};
		constexpr Gauge CHASE = {0x344, 0x593130, 0x20000000}, TABLE = {0x34c, 0x5930c8, 8}, SMALL_MAP = {0x35c, 0x593430, 0x10000};
		constexpr u32 NOBODY = 1; // a bit that no gauge has
		constexpr u32 LAST = 0x40; // where the display has the bits it last went by, 64 of them

		/// A gauge of the display, or 0 when it is not what it should be.
		u32 Find(const Memory& m, u32 display, const Gauge& g)
		{
			const u32 gauge = m.Object(g.alone ? g.place : display + g.place), bits = gauge ? m.Read(gauge + 0x10) : 0;
			return gauge && m.Read(gauge + 0x20) == g.functions && (bits == g.bits || bits == NOBODY) && !m.Read(gauge + 0x14) ? gauge : 0;
		}

		struct Records
		{
			u32 player, car, display;
		};

		/// The records of the one player, while there is a display for him. Two of them would have half a screen each.
		std::optional<Records> FindPlayer(const Memory& m)
		{
			const u32 list = m.Read(PLAYERS + 8) == 1 ? m.Object(PLAYERS) : 0, player = list ? m.Object(list) : 0;
			if (!player || m.Read(player + 4) != PLAYER_KIND)
				return {};
			const u32 car = m.Object(player - 0x10), display = m.Object(player + 0x4c);
			if (!car || !display || m.Read(display) != display - 0x10 || m.Read(display + 4) != DISPLAY_KIND)
				return {};
			return Records{player, car, display - 0x10};
		}

		/// The part of a car that is for one of its uses, by the number of that. 0 when it has none.
		u32 Part(const Memory& m, u32 car, u32 number)
		{
			const u32 list = m.Object(car), begin = list ? m.Object(list) : 0, end = list ? m.Object(list + 4) : 0;
			for (u32 at = begin; at < end && at < begin + 100 * 8; at += 8)
			{
				if (m.Read(at) == number)
					return m.Object(at + 4);
			}
			return 0;
		}
		constexpr u32 BODY = 0x152460, ENGINE = 0x152760, GEARS = 0x152780, DRIVER = 0x152ce0, MIND = 0x151b90, FAME = 0x151bb8;

		/// Where one of the cars is, and which way it heads.
		struct Car
		{
			float east, north, east_ahead, north_ahead;

			s32 Facing() const { return (static_cast<s32>(std::lround(std::atan2(east_ahead, north_ahead) * 57.29578f)) + 360) % 360; }
		};

		std::optional<Car> FindCar(const Memory& m, u32 car)
		{
			// The world's first axis goes to the south, its third one to the east.
			const u32 body = m.Object(car + 0x8c), move = body ? m.Object(body + 0xa0) : 0, state = move ? m.Object(move) : 0;
			const Car c{m.Read<float>(state + 0x18), -m.Read<float>(state + 0x10), m.Read<float>(state + 0xa8), -m.Read<float>(state + 0xa0)};
			return state && std::abs(c.east_ahead) < 2 && std::abs(c.north_ahead) < 2 ? std::optional(c) : std::nullopt;
		}

		bool ReadCar(const Memory& m, const Records& r, Frame& f)
		{
			const u32 body = Part(m, r.car, BODY), engine = Part(m, r.car, ENGINE), gears = Part(m, r.car, GEARS);
			const u32 limits = engine ? m.Object(engine + 0x120) : 0;
			const float speed = std::abs(m.Read<float>(body + 0xa8)), revs = m.Read<float>(engine + 0x14c);
			const float most = m.Read<float>(limits + 0x54), red = m.Read<float>(limits + 0x58);
			const s32 gear = m.Read<s32>(gears + 0x74);
			if (!body || !limits || !gears || !(speed < 300) || !(revs >= 0 && revs < 20000) || !(red > 0 && red <= most) || !(most < 20000) ||
				gear < 0 || gear > 9)
				return false;
			const u32 options = m.Object(OPTIONS), profiles = options ? m.Object(options + 0xd8) : 0, profile = profiles ? m.Object(profiles) : 0;
			f[Miles] = !profile || m.Read(profile + 0x24218) != 1;
			f[Speed] = static_cast<s32>(speed * (f[Miles] ? METRES_TO_MILES : METRES_TO_KILOMETRES));
			f[Gear] = gear == 0 ? 0 : gear == 1 ? NEUTRAL : gear - 1;
			f[Revs] = static_cast<s32>(revs);
			f[DialEnd] = most <= 8000 ? 8000 : 10000; // the game has a picture for each
			f[RedLine] = std::min(static_cast<s32>(red), f[DialEnd]);

			const auto part = [&](float full) { return full >= 0 ? static_cast<s32>(std::min(full, 1.0f) * 1000) : -1; };
			const u32 bottle = m.Object(engine + 0x100);
			f[Nitrous] = bottle && m.Read<float>(bottle + 0x10) > 0 ? part(m.Read<float>(engine + 0xd8)) : -1;
			f[SlowMotion] = part(m.Read<float>(r.player + 0x5c));
			// Its full steps are written beside the gauge, which shows how much of the next one there is. In a race it is dark.
			const u32 fame = Part(m, r.car, FAME), gauge = Find(m, r.display, HEAT);
			const float heat = fame && gauge && m.Read(gauge + 0x28) ? m.Read<float>(fame + 0x40) : 0;
			f[Heat] = heat > 0 && heat < 20 ? static_cast<s32>(heat * 1000) : 0;
			return true;
		}

		/// The one of his crew who drives with him, or 0.
		u32 FindWingman(const Memory& m, const Records& r)
		{
			const u32 driver = Part(m, r.car, DRIVER);
			return driver ? m.Object(driver + 0x2f4) : 0;
		}

		void ReadCrew(const Memory& m, const Records& r, Frame& f)
		{
			f[Crew] = -1;
			const u32 wingman = m.Read(r.display + LAST) & CREW.bits ? FindWingman(m, r) : 0, mind = wingman ? Part(m, wingman, MIND) : 0;
			const float ready = mind ? m.Read<float>(mind + 0x84) : -1;
			const u32 kind = m.Read(mind + 0x90);
			if (ready >= 0 && ready <= 1 && kind >= 2 && kind <= 4) // the game has a sign for these
			{
				f[Crew] = static_cast<s32>(ready * 1000);
				f[Wingman] = kind - 1;
			}
		}

		/// Which kind of race it is, in the game's own numbers, or -1 outside of one.
		enum Kind : s32
		{
			NO_RACE = -1,
			TOLLBOOTH = 4,
			SPEED_TRAPS = 5,
			CHALLENGE = 8, // to get away from the police, for one
			DRIFT = 11,
			CANYON_DRIFT = 12,
			CANYON = 13,
			PURSUIT_TAG = 14,
			PURSUIT_KNOCKOUT = 15,
		};

		struct Race
		{
			u32 status = 0, race = 0, own = 0;
			s32 kind = NO_RACE, laps = 0;
		};

		/// The value that a description in the game's database has under a key, or else the one it is derived from.
		std::optional<u32> FindWord(const Memory& m, u32 description, u32 key)
		{
			for (int i = 0; i < 10 && description; i++, description = m.Object(description + 12))
			{
				const u32 entries = m.Object(description), size = std::min<u32>(m.Read<u16>(description + 4), 512);
				for (u32 e = 0; e < size && entries; e++)
				{
					constexpr u8 here = 0x40;
					if (m.Read(entries + e * 12) == key && m.Read<u8>(entries + e * 12 + 11) & here)
						return m.Read(entries + e * 12 + 4);
				}
			}
			return {};
		}

		/// What the game keeps for each of the drivers in a race.
		constexpr u32 DRIVERS = 0x30, DRIVER_SIZE = 0x3b0, SUM = 0x15c; // of his speeds or points
		constexpr s32 MOST_DRIVERS = 8;

		Race FindRace(const Memory& m, const Records& r)
		{
			Race found;
			const u32 status = m.Object(STATUS), race = status ? m.Object(status + 0xf14) : 0, own = race ? m.Object(race) : 0;
			const s32 cars = m.Read<s32>(status + 0xf00), kind = own ? m.Read<s8>(own + 0x2b) : -1, laps = m.Read<u8>(own + 0x28);
			if (!own || m.Read(status + 0xf0c) != 1 || cars < 1 || cars > MOST_DRIVERS || kind < 0 || kind > 16)
				return found;
			const u32 all = m.Object(CARS), count = std::min(m.Read(CARS + 8), 40u);
			for (s32 i = 0; i < cars; i++)
			{
				const u32 driver = status + DRIVERS + i * DRIVER_SIZE;
				for (u32 c = 0; c < count && all; c++)
				{
					if (m.Read(driver) && m.Read(all + c * 8) == m.Read(driver) && m.Read(all + c * 8 + 4) == r.car)
						return {status, race, driver, kind, laps};
				}
			}
			return found;
		}

		/// A clock of the game, which can stand still.
		float Seconds(const Memory& m, u32 at)
		{
			const float past = m.Read<float>(at + 4);
			return m.Read(at + 8) ? past + m.Read<float>(CLOCK) - m.Read<float>(at) : past;
		}

		/// In a drift he is alone on the road. The game has a tree of the drivers with their points, by their numbers, of which his is 0.
		void ReadPoints(const Memory& m, Frame& f)
		{
			struct Entry
			{
				u32 number, at;
				s32 points;
			};
			std::vector<Entry> entries;
			const u32 game = m.Object(GAME), board = game ? m.Object(game + 0x44) : 0;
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
				if (f[Board] == BOARD_ROWS)
					break;
				s32* to = &f[Points + BOARD_AT + f[Board]++ * BOARD_SIZE];
				CopyName(m, e.at + 0x4c, to);
				to[BOARD_GAP] = std::clamp(e.points, 0, 99999999);
				to[BOARD_OWN] = e.number == 0;
				if (e.number != 0)
					continue;
				f[Shown] |= SHOWS_POINTS | SHOWS_RANK;
				f[Score] = to[BOARD_GAP];
				f[Rank] = f[Board];
				f[Cars] = static_cast<s32>(entries.size());
			}
		}

		void ReadRace(const Memory& m, const Records& r, const Race& race, Frame& f)
		{
			f[Covered] = -1;
			if (race.kind == NO_RACE || race.kind == CHALLENGE)
				return;
			// In some of them the game takes away what else he could use, and has its bars dark.
			if (race.kind >= DRIFT && race.kind <= CANYON)
				f[SlowMotion] = -1;
			if ((race.kind >= CANYON && race.kind <= PURSUIT_KNOCKOUT) || !m.Read(race.race + 0x24))
				f[Nitrous] = -1;
			if (race.kind == DRIFT || race.kind == CANYON_DRIFT)
				ReadPoints(m, f);
			const float sum = m.Read<float>(race.own + SUM);
			if (race.kind == CANYON && sum >= 0 && sum < 1e8f)
			{
				f[Shown] |= SHOWS_POINTS;
				f[Score] = static_cast<s32>(sum);
			}
			const s32 cars = m.Read<s32>(race.status + 0xf00), rank = m.Read<s32>(race.own + 0x34), finished = m.Read(race.own + 0x58) != 0;
			const bool has_table = cars > 1 && !(f[Shown] & SHOWS_POINTS) && m.Read(r.display + LAST) & TABLE.bits;
			if (has_table && rank >= 1 && rank <= cars)
			{
				f[Shown] |= SHOWS_RANK;
				f[Rank] = rank;
				f[Cars] = cars;
			}

			// The gates of some races, the laps, or how much of the way there is behind him.
			const bool traps = race.kind == SPEED_TRAPS, gates = race.kind == TOLLBOOTH || traps;
			const s32 all = traps ? m.Read<s32>(race.status + 0x1c48) : gates ? m.Read<s32>(race.status + 0xf54) + 1 : race.laps;
			const s32 passed = m.Read<s32>(race.own + (traps ? 0xb0 : gates ? 0x6c : 0x64)) + (traps ? 0 : gates ? finished : 1);
			const float covered = m.Read<float>(race.own + 0x3c);
			if (gates && all > 0 && all < 100 && passed >= 0)
			{
				f[Gate] = std::min(passed, all);
				f[Gates] = all;
			}
			else if (!gates && race.laps > 1 && passed >= 1)
			{
				f[Shown] |= SHOWS_LAP;
				f[Lap] = std::min(passed, race.laps);
				f[Laps] = race.laps;
			}
			else if (!gates)
			{
				f[Covered] = static_cast<s32>(std::lround(std::clamp(finished ? 100.0f : covered, 0.0f, 100.0f)));
			}

			// In a race against the clock it is what is left, with the seconds that he got at the gates.
			const u32 description = m.Object(race.race + 4), event = description ? m.Object(description) : 0;
			const std::optional<u32> limited = race.kind == TOLLBOOTH ? FindWord(m, event, 0x7585f041) : std::nullopt;
			const float limit = limited ? std::bit_cast<float>(*limited) : 0;
			const float time = limit > 0 ? limit + m.Read<float>(race.status + 0xf2c) - Seconds(m, race.status + 0xf1c) : Seconds(m, race.own + 0x198);
			if (traps)
				f[Shown] |= SHOWS_SPEEDS;
			if (!(f[Shown] & SHOWS_POINTS) && time < 36000)
			{
				f[Shown] |= SHOWS_CLOCK;
				f[LapTime] = std::lround(std::max(time, 0.0f) * 1000);
			}

			// The table goes by the places. His own crew has its colour in it.
			for (s32 place = 1; has_table && place <= cars && f[Board] < BOARD_ROWS; place++)
			{
				for (s32 i = 0; i < cars; i++)
				{
					const u32 driver = race.status + DRIVERS + i * DRIVER_SIZE;
					if (m.Read<s32>(driver + 0x34) != place)
						continue;
					s32* to = &f[Points + BOARD_AT + f[Board]++ * BOARD_SIZE];
					CopyName(m, driver + 8, to);
					to[BOARD_OWN] = driver == race.own ? 1 : m.Read(driver + 0x2c) == m.Read(race.own + 0x2c) ? BOARD_CREW : 0;
					// The times at each hundredth of the way, as far as both have come.
					const float part = std::min(m.Read<float>(driver + 0x3c), covered);
					const s32 at = part >= 0 && part <= 100 ? static_cast<s32>(part) : 0;
					const float gap = at ? m.Read<float>(driver + 0x1f4 + at * 4) - m.Read<float>(race.own + 0x1f4 + at * 4) : 0;
					const bool out = m.Read(driver + 0x44) != 0;
					const float speeds = m.Read<float>(driver + SUM); // in kilometres an hour
					if (traps && !out && speeds >= 0 && speeds < 99999)
						to[BOARD_GAP] = std::lround(speeds * (f[Miles] ? METRES_TO_MILES / METRES_TO_KILOMETRES : 1));
					else
						to[BOARD_GAP] = out || !(std::abs(gap) < 3600) ? BOARD_NO_GAP : static_cast<s32>(std::lround(gap * 1000));
					break;
				}
			}
		}

		/// So long the police need beside him before they have him, in seconds.
		constexpr float HOLD = 5, HOLD_IN_TAG = 3;

		void ReadChase(const Memory& m, const Records& r, s32 kind, Frame& f)
		{
			const u32 driver = m.Read(r.display + LAST) & CHASE.bits ? Part(m, r.car, DRIVER) : 0, chase = driver ? m.Object(driver + 0xec) : 0;
			const float time = m.Read<float>(chase + 0x140), backup = m.Read<float>(chase + 0x288);
			const float held = m.Read<float>(chase + 0x16c), lost = m.Read<float>(chase + 0x194), near = m.Read<float>(chase + 0x1a8);
			const float left = m.Read<float>(chase + 0x198), whole = m.Read<float>(chase + 0x19c) - 7; // the last seconds are not on the gauge
			const s32 all = m.Read<s32>(chase + 0x1d0), wrecked = m.Read<s32>(chase + 0x1d4);
			if (!chase || !(time >= 0 && time < 360000) || !(std::abs(near) <= 1.01f) || !(held >= 0) || all < 0 || all > 999 || wrecked < 0 ||
				wrecked > 9999)
				return;
			const bool cooldown = !(held > 0.03f) && (lost >= 0.05f || near <= -1);
			const float caught = held > 0.03f ? near + (1 - near) * std::min(held / (kind == PURSUIT_TAG ? HOLD_IN_TAG : HOLD), 1.0f) : near;
			f[Chase] = cooldown ? ROAD_COOLDOWN : ROAD_CHASE;
			f[ChaseTime] = std::lround(time * 1000);
			f[Police] = all;
			f[Wrecked] = wrecked;
			f[Backup] = backup > 0 && backup < 3600 ? static_cast<s32>(backup * 1000) : 0;
			f[Caught] = cooldown ? -1000 : std::clamp(static_cast<s32>(caught * 1000), -1000, 1000);
			if (cooldown && whole > 0 && left >= 0)
				f[Hidden] = static_cast<s32>(std::clamp(1 - left / whole, 0.0f, 1.0f) * 1000);
		}

		// ---- The map -------------------------------------------------------------------------------------------------------

		// The game has one large picture of all roads. It shows the city, and each canyon lies in an empty part of it.
		constexpr s32 PIECE_SIZE = 256, PIECES_ACROSS = 16, WHOLE = PIECE_SIZE * PIECES_ACROSS;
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
				const Square s = REGIONS[i].InWorld();
				if (east >= s.west && east < s.west + s.size && north <= s.north && north > s.north - s.size)
					return i + 1;
			}
			return 0;
		}

		/// The game's lists of cars by what they are.
		constexpr u32 BODY_IN_CAR = 0xf0, LISTS = 0x649da8, LIST_SIZE = 0x38, RIVALS = 3, POLICE = 4, ROADBLOCKS = 11;

		constexpr s32 MOST_PLACES = 280, CHECKPOINT = 19;
		constexpr u32 PLACE_SHOWS = 3;

		/// Goes over what the game marks on its maps, of which each has a kind, flags, a place and a colour.
		template <typename Use>
		void ForPlaces(const Memory& m, const Use& use)
		{
			const u32 places = m.Object(PLACES), list = places ? m.Object(places + 0x324) : 0;
			const s32 count = list ? std::clamp(m.Read<s32>(places + 0x320), 0, MOST_PLACES) : 0;
			for (s32 i = 0; i < count; i++)
			{
				const u32 place = m.Object(list + i * 4);
				if (place && (m.Read<u8>(place + 1) & PLACE_SHOWS) == PLACE_SHOWS && IsPlace(m.Read<float>(place + 0x10), m.Read<float>(place + 0x14)))
					use(place);
			}
		}

		void ReadMap(const Memory& m, const Records& r, const Race& race, Frame& f)
		{
			const std::optional<Car> car = FindCar(m, r.car);
			const s32 region = car ? FindRegion(car->east, car->north) : 0;
			if (!region)
				return;
			const Square square = REGIONS[region - 1].InWorld();
			f[Scene] = region;
			f[East] = square.East(car->east);
			f[North] = square.North(car->north);
			f[Facing] = car->Facing();

			const auto mark = [&](const Car& c, RoadMark kind, u32 colour, s32 heading) {
				if (FindRegion(c.east, c.north) != region)
					return;
				const s32 index = f[Nearby];
				AddMark(f, HEADING_COUNT, square, c.east, c.north, kind, colour, 0);
				if (f[Nearby] > index)
					f[Points + HEADING_AT + index] = heading;
			};
			const u32 wingman = FindWingman(m, r);
			const auto cars = [&](u32 number, RoadMark kind, u32 colour) {
				const u32 list = LISTS + number * LIST_SIZE, first = m.Object(list);
				for (s32 i = 0, count = first ? std::clamp(m.Read<s32>(list + 8), 0, 40) : 0; i < count; i++)
				{
					// What the list has is the car's body.
					const u32 body = m.Object(first + i * 4), other = body - BODY_IN_CAR;
					if (!body)
						continue;
					if (const std::optional<Car> c = FindCar(m, other))
						mark(*c, kind, body == wingman ? 0x9bff41 : colour, c->Facing());
				}
			};
			// The police comes first, for they are the ones to look out for.
			if (f[Chase])
				cars(POLICE, RoadMark::Police, 0x4f7dff);
			cars(ROADBLOCKS, RoadMark::Roadblock, 0xffffff);
			if (race.kind == NO_RACE)
				return;
			ForPlaces(m, [&](u32 place) {
				if (m.Read<u8>(place) == CHECKPOINT)
					mark({m.Read<float>(place + 0x10), m.Read<float>(place + 0x14), 0, 0}, RoadMark::Checkpoint, m.Read(place + 0x20) & 0xffffff, -1);
			});
			cars(RIVALS, RoadMark::Rival, 0xf29000);
		}

		/// What he owns is in the menu only. Without a race he is in his career.
		s32 ReadMoney(const Memory& m, const Race& race, const Frame& f)
		{
			const u32 options = m.Object(OPTIONS), profiles = options ? m.Object(options + 0xd8) : 0, profile = profiles ? m.Object(profiles) : 0;
			const s32 money = m.Read<s32>(profile + 0x24354);
			return profile && race.kind == NO_RACE && !f[Chase] && money >= 0 ? money : -1;
		}

		/// Changes with everything that the panel has to draw again on its map: the places the game marks and the course of a race.
		s32 ReadPainted(const Memory& m, const Race& race, s32 region)
		{
			u32 number = 2166136261;
			const auto add = [&](u32 value) { number = (number ^ value) * 16777619; };
			add(race.kind);
			add(m.Object(race.race + 4));
			ForPlaces(m, [&](u32 place) {
				if (m.Read<u8>(place) != CHECKPOINT)
				{
					add(m.Read(place + 0x10));
					add(m.Read(place + 0x20));
				}
			});
			add(region);
			return static_cast<s32>(number >> 1 | 1);
		}

		bool Read(const Memory& m, Frame& f)
		{
			const std::optional<Records> records = FindPlayer(m);
			// It has some gauges in every case while he drives, and none in the menus, films and messages.
			constexpr u32 always = 0x10000000;
			if (!records || !(m.Read(records->display + LAST) & always) || !ReadCar(m, *records, f))
				return false;
			const Race race = FindRace(m, *records);
			ReadRace(m, *records, race, f);
			ReadChase(m, *records, race.kind, f);
			ReadCrew(m, *records, f);
			ReadMap(m, *records, race, f);
			f[Money] = ReadMoney(m, race, f);
			f[Painted] = f[Scene] ? ReadPainted(m, race, f[Scene]) : 0;
			return true;
		}

		std::vector<Switch> Switches(const Memory& m)
		{
			struct Items
			{
				u32 items;
				const Gauge& gauge;
			};
			const std::optional<Records> records = FindPlayer(m);
			if (!records)
				return {};
			constexpr u32 dial = Bit(Item::Speed);
			const Items gauges[] = {{dial, DIAL}, {dial, BOTTLE}, {dial, SLOW}, {Bit(Item::Heat), HEAT}, {Bit(Item::Crew), CREW},
				{Bit(Item::Rank) | Bit(Item::Lap) | Bit(Item::Times), RACE_DATA}, {Bit(Item::Rank), TABLE}, {Bit(Item::Wanted), CHASE},
				{Bit(Item::Map), SMALL_MAP}};
			std::vector<Switch> switches;
			for (const auto& [items, gauge] : gauges)
			{
				// The game sets a gauge's bits once and compares them with the wanted ones. It does that when these have changed, and then
				// for the gauges with a bit that differs from the last time.
				const u32 at = Find(m, records->display, gauge), last = records->display + LAST;
				if (!at)
					return {};
				switches.push_back({items, at + 0x10, 0xffffffff, NOBODY, gauge.bits, m.Read(at + 0x10) == NOBODY, at + 0x20,
					{{{last, gauge.bits, ~m.Read(last) & gauge.bits}}}});
			}
			return switches;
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
		constexpr SignSheet SIGNS_ON_MAP = {"signs", SIGN_LIST}, SIGNS_ON_DISPLAY = {"instruments", HUD_SIGN_LIST};
		// In the order of the panel's field for it.
		constexpr Sign CREW_SIGN_LIST[] = {{0xb02528, "WINGMAN_BLOCKER"}, {0xafee68, "WINGMAN_PATHFINDER"}, {0xb00ef4, "WINGMAN_DRAFTER"}};
		constexpr SignSheet SIGNS_OF_CREW = {"crew", CREW_SIGN_LIST, 64, 2};

		struct Row
		{
			float east, north, east_or_sign, north_or_colour;
		};

		void AddRow(Buffer& data, const Row& row)
		{
			const u8* bytes = reinterpret_cast<const u8*>(&row);
			data.insert(data.end(), bytes, bytes + sizeof(row));
		}

		std::vector<Row> Rows(Bytes data)
		{
			std::vector<Row> rows(data.size() / sizeof(Row));
			std::memcpy(rows.data(), data.data(), rows.size() * sizeof(Row));
			return rows;
		}

		/// What the game marks in the region, as numbers: a place, the number of its sign, and its colour.
		bool GatherPlaces(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			const std::optional<Records> records = FindPlayer(m);
			const std::optional<Car> car = records ? FindCar(m, records->car) : std::nullopt;
			const s32 region = car ? FindRegion(car->east, car->north) : 0;
			if (!region)
				return false;
			const Square square = REGIONS[region - 1].InWorld();
			AddRow(data, {0, 0, -1, 0}); // so that there is a picture also without any of them
			ForPlaces(m, [&](u32 place) {
				const u32 colour = m.Read(place + 0x20) & 0xffffff;
				if (FindRegion(m.Read<float>(place + 0x10), m.Read<float>(place + 0x14)) != region)
					return;
				for (size_t s = 0; s < std::size(SIGN_LIST) && m.Read<u8>(place) != CHECKPOINT; s++)
				{
					// The small map has the same sign in another colour for a race that he has won, and the map in the menu a tick.
					constexpr size_t race = 1, race_won = 2;
					constexpr u32 won = 0xf0e600;
					if (m.Read(place + 0x24) == NumberOf(SIGN_LIST[s].name))
						AddRow(data, {static_cast<float>(square.East(m.Read<float>(place + 0x10))), static_cast<float>(square.North(m.Read<float>(place + 0x14))),
							static_cast<float>(s == race && colour == won ? race_won : s), static_cast<float>(colour)});
				}
			});
			return true;
		}

		bool DrawPlaces(Bytes data, const Publish& publish) { return PublishNumbers(publish, "places", Rows(data)); }

		/// Where the finish of a race is, which is one of the places in its world that the game waits for him at. The description of the
		/// race has its number.
		std::optional<Car> FindFinish(const Memory& m, const Race& race)
		{
			constexpr u32 finish = 0xb0a24adc, places = 0x10150, place_kind = 0x596410;
			const u32 description = m.Object(race.race + 4), event = description ? m.Object(description) : 0, game = m.Object(GAME);
			const std::optional<u32> number = FindWord(m, event, finish);
			u32 place = number && game ? m.Object(game + places + 0x1c) : 0;
			for (int i = 0; i < 1000 && place; i++, place = m.Object(place + 0x1c))
			{
				const u32 named = m.Object(place);
				if (m.Read(place + 0x20) == place_kind && named && m.Read(named + 0x10) == *number)
					return Car{m.Read<float>(place + 0x5c), -m.Read<float>(place + 0x54), m.Read<float>(place + 0x4c), -m.Read<float>(place + 0x44)};
			}
			return {};
		}

		/// The course of a race is a mark on parts of the game's network of roads, each of which goes from one of its points to another. The
		/// first row is for the finish, with its direction in place of the sign.
		bool GatherCourse(Bytes memory, Buffer& data)
		{
			constexpr u32 roads = 0x687508, points = 0x687504, road_count = 0x6894ec, road_size = 22, point_size = 32;
			constexpr u16 in_course = 0x8000, left_out = 0x800;
			const Memory m{memory};
			const std::optional<Records> records = FindPlayer(m);
			const std::optional<Car> car = records ? FindCar(m, records->car) : std::nullopt;
			const s32 region = car ? FindRegion(car->east, car->north) : 0;
			if (!region)
				return false;
			const Square square = REGIONS[region - 1].InWorld();
			const auto part = [&](float east, float north) {
				return std::pair{static_cast<float>(square.East(east)), static_cast<float>(square.North(north))};
			};
			const Race race = FindRace(m, *records);
			const std::optional<Car> finish = race.kind == NO_RACE ? std::nullopt : FindFinish(m, race);
			if (finish && FindRegion(finish->east, finish->north) == region)
			{
				const auto [east, north] = part(finish->east, finish->north);
				AddRow(data, {east, north, static_cast<float>(finish->Facing()), 1});
			}
			else
			{
				AddRow(data, {0, 0, -1, 0});
			}
			const u32 first = m.Object(roads), first_point = m.Object(points), count = std::min(m.Read(road_count), 20000u);
			for (u32 i = 0; i < count && first && first_point && race.kind != NO_RACE; i++)
			{
				const u32 road = first + i * road_size;
				if ((m.Read<u16>(road + 10) & (in_course | left_out)) != in_course)
					continue;
				const auto end = [&](u32 number) {
					const u32 point = first_point + number * point_size;
					return part(m.Read<float>(point + 8), -m.Read<float>(point));
				};
				const auto [east, north] = end(m.Read<u16>(road));
				const auto [to_east, to_north] = end(m.Read<u16>(road + 2));
				AddRow(data, {east, north, to_east, to_north});
			}
			return true;
		}

		bool DrawCourse(Bytes data, const Publish& publish) { return PublishNumbers(publish, "course", Rows(data)); }

		constexpr Drawing PLACES_DRAWING = {GatherPlaces, DrawPlaces}, COURSE_DRAWING = {GatherCourse, DrawCourse};
		constexpr Font TEXTS = {{0x61bdac, 0x50}, "font_nfs_body", "letters", FONT_CHARACTERS, 12, 20, 24, 0, 4, Font::LATE};
		constexpr Font TITLES = {{0x61bdac, 0x50}, "font_nfs_title", "digits", FONT_CHARACTERS, 12, 30, 34, 4, 4, Font::LATE};
		// The first two change with the course and with what he has won.
		constexpr Texture TEXTURES[] = {Drawn("places", PLACES_DRAWING), Drawn("course", COURSE_DRAWING), Drawn("signs", SIGNS<SIGNS_ON_MAP>),
			Drawn("instruments", SIGNS<SIGNS_ON_DISPLAY>), Drawn("crew", SIGNS<SIGNS_OF_CREW>), Drawn("letters", LETTERS<TEXTS>), Drawn("digits", LETTERS<TITLES>)};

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
			for (s32 i = 0; i < PIECES_ACROSS * PIECES_ACROSS; i++)
			{
				const s32 left = i % PIECES_ACROSS * PIECE_SIZE - region.left, top = i / PIECES_ACROSS * PIECE_SIZE - region.top;
				if (left >= region.size || top >= region.size || left + PIECE_SIZE <= 0 || top + PIECE_SIZE <= 0)
					continue;
				const Buffer piece = ReadTexture(roads, NumberOf(std::to_string(i), NumberOf("MINI_MAP_CASINOTOWN_LOCKED_CHOP")), PIECE_SIZE, PIECE_SIZE, 4);
				if (piece.empty())
					return false;
				constexpr Texture texture = {"piece", PIECE_SIZE, PIECE_SIZE, 4, Layout::Upload, 0, 0};
				const auto place = [&](const char*, int, int, int, const std::vector<u32>& pixels) {
					for (s32 y = std::max(0, -top); y < std::min(PIECE_SIZE, region.size - top); y++)
					{
						for (s32 x = std::max(0, -left); x < std::min(PIECE_SIZE, region.size - left); x++)
							covered[(top + y) * region.size + left + x] = static_cast<float>(pixels[y * PIECE_SIZE + x] >> 8 & 0xff) / 255;
					}
					return true;
				};
				const Bytes whole = piece;
				if (!Decode(texture, whole.first(PIECE_SIZE * PIECE_SIZE / 2), whole.subspan(PIECE_SIZE * PIECE_SIZE / 2), place))
					return false;
			}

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
			const auto between = [](const std::vector<float>& from, s32 size, float x, float y) {
				const s32 x0 = static_cast<s32>(std::floor(x)), y0 = static_cast<s32>(std::floor(y));
				const auto at = [&](s32 i, s32 j) { return i < 0 || j < 0 || i >= size || j >= size ? 0 : from[j * size + i]; };
				const float right = x - x0, down = y - y0;
				return (at(x0, y0) * (1 - right) + at(x0 + 1, y0) * right) * (1 - down) + (at(x0, y0 + 1) * (1 - right) + at(x0 + 1, y0 + 1) * right) * down;
			};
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
						mix({24, 78, 76}, between(inside, BORDERS, at_x, at_y));
						mix({3, 12, 14}, between(border, BORDERS, at_x, at_y));
					}
					mix({178, 214, 208}, between(covered, region.size, from_x, from_y));
					city[y * width + x] = 0xff000000 | static_cast<u32>(colour[0]) << 16 | static_cast<u32>(colour[1]) << 8 | static_cast<u32>(colour[2]);
				}
			}
			return publish("city", width, width, -1, city);
		}
	} // namespace

	constexpr Panel CARBON_PANEL = {
		.read = Read,
		.memory = TEXTURES,
		.disc = PublishMap,
		.switches = Switches,
	};
} // namespace GamePanels
