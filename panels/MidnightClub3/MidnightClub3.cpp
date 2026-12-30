// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Midnight Club 3: DUB Edition, two revisions of the US disc, and its Remix with one more city, on the US and the European disc. What the
// panel shows follows the functions that draw the game's own display, and their conditions.

#include "GamePanels/MidnightClub3Frame.h"
#include "panels/MidnightClub3/Layout.h"
#include "GamePanels/NeedForSpeed.h"

#include <array>
#include <iterator>
#include <optional>

namespace GamePanels
{
	using NeedForSpeed::Drawn;
	using NeedForSpeed::METRES_TO_MILES;
	using NeedForSpeed::Square;

	namespace
	{
		// ---- Where things are ----------------------------------------------------------------------------------------------

		/// The game draws each part of its display through the table of its kind. There the part gets the game's own function that does
		/// nothing, which other parts of the display have for what they need not do. All of these are in fixed data that nobody writes.
		struct Part
		{
			u32 items, entry, draws;
		};
		constexpr u32 DIALS = Bit(Item::Speed), RACE_NUMBERS = Bit(Item::Rank) | Bit(Item::Lap) | Bit(Item::Times);

		/// Where a program has what differs from one to another.
		struct Program
		{
			u32 flow, clock, players, race, racers, career, game_mode, options, cities, police, police_cars;
			u32 map_borders, map_pictures, car_classes, north_up;
			u32 target; // the number of the race that the game's arrow leads to, or -1
			u32 display_kind, player_entry; // the functions of the whole display, and of a player's record in a race
			u32 nothing;
			std::array<Part, 12> parts;
			u32 city_count;
			u32 goal, races, cash; // in the record of the career
			u32 place; // in the record of a garage, a tournament or a way to another city
			u32 car_class; // the size of a car's row in the table of the classes
		};
		constexpr Program FIRST = {
			.flow = 0x615100, .clock = 0x615560, .players = 0x616978, .race = 0x614280, .racers = 0x701e04, .career = 0x6155a8,
			.game_mode = 0x6152a8, .options = 0x6152b8, .cities = 0x6154f4, .police = 0x6142f0, .police_cars = 0x707a68,
			.map_borders = 0x6b8dc0, .map_pictures = 0x7032e4, .car_classes = 0x6da4b8, .north_up = 0x6dab28, .target = 0x6113bc,
			.display_kind = 0x620e98, .player_entry = 0x62b618, .nothing = 0x278a60,
			.parts = {{
				{Bit(Item::Map), 0x6217a8, 0x2855e0},
				{DIALS, 0x621ed0, 0x294480}, // speed
				{DIALS, 0x622190, 0x298ab0}, // revs
				{DIALS, 0x6213f0, 0x2799b0}, // the gear
				{DIALS, 0x621980, 0x28a1b8}, // nitrous
				{DIALS, 0x621b20, 0x28bbb8}, // slipstream
				{DIALS, 0x622258, 0x29a368}, // the special move
				{Bit(Item::Health), 0x6210a0, 0x274d70},
				{RACE_NUMBERS, 0x621be8, 0x28d510}, // the time that is left
				{RACE_NUMBERS, 0x620fd8, 0x273f70}, // the clock
				{RACE_NUMBERS, 0x621d10, 0x291a10}, // the place
				{RACE_NUMBERS, 0x621540, 0x27b1d0}, // laps
			}},
			.city_count = 3, .goal = 0x3c, .races = 0x7e0, .cash = 0x82c, .place = 0x34, .car_class = 0x18,
		};
		constexpr Program REMIX = {
			.flow = 0x619958, .clock = 0x619db8, .players = 0x61b1e0, .race = 0x618ae0, .racers = 0x70e584, .career = 0x619e00,
			.game_mode = 0x619b00, .options = 0x619b10, .cities = 0x619d4c, .police = 0x618b50, .police_cars = 0x7141e8,
			.map_borders = 0x6bde20, .map_pictures = 0x70fa64, .car_classes = 0x6e0170, .north_up = 0x6e0648, .target = 0x615c14,
			.display_kind = 0x6256d0, .player_entry = 0x62fe50, .nothing = 0x279130,
			.parts = {{
				{Bit(Item::Map), 0x625fe0, 0x2863b8},
				{DIALS, 0x6266c0, 0x294838},
				{DIALS, 0x626980, 0x298e78},
				{DIALS, 0x625c28, 0x27a080},
				{DIALS, 0x6261b8, 0x28b068},
				{DIALS, 0x626358, 0x28ca68},
				{DIALS, 0x626a48, 0x29a730},
				{Bit(Item::Health), 0x6258d8, 0x275438},
				{RACE_NUMBERS, 0x626420, 0x28e3d0},
				{RACE_NUMBERS, 0x625810, 0x274638},
				{RACE_NUMBERS, 0x626500, 0x291dc8},
				{RACE_NUMBERS, 0x625d78, 0x27b8b0},
			}},
			.city_count = 4, .goal = 0x40, .races = 0xa58, .cash = 0xac0, .place = 0x38, .car_class = 0x1c,
		};

		/// A program with the same records whose numbers, tables and code lie farther on.
		constexpr Program Move(Program p, u32 numbers, u32 tables, u32 code)
		{
			const auto move = [&](u32& address) { address += address < 0x600000 ? code : address < 0x61e000 ? numbers : tables; };
			for (u32* const address : {&p.flow, &p.clock, &p.players, &p.race, &p.racers, &p.career, &p.game_mode, &p.options, &p.cities, &p.police,
					 &p.police_cars, &p.map_borders, &p.map_pictures, &p.car_classes, &p.north_up, &p.target, &p.display_kind, &p.player_entry, &p.nothing})
				move(*address);
			for (Part& part : p.parts)
			{
				move(part.entry);
				move(part.draws);
			}
			return p;
		}
		constexpr Program LATER = Move(FIRST, 0x410, 0x400, 0x128), REMIX_EUROPE = Move(REMIX, 0, 0, 0u - 0x50);

		constexpr u32 CAREER_MODE = 2, PLACE_LISTS = 3, RACE_SIZE = 0x4c;

		/// The parts of the display, by their place in its record.
		constexpr u32 SMALL_MAP = 0x18, SPEEDOMETER = 0x28, TACHOMETER = 0x2c, STANDINGS = 0x54;

		struct Records
		{
			u32 player, vehicle, display, race;
		};

		/// The one player who is driving, by the game's own conditions for drawing the display, or none. He can switch the display off in
		/// the options (the byte 0x98 of its record), and has the panel all the same.
		std::optional<Records> FindPlayer(const Program& at, const Memory& m)
		{
			const u32 players = m.Object(at.players), flow = m.Object(at.flow), clock = m.Object(at.clock), races = m.Object(at.race);
			Records r{};
			r.player = players && m.Read(players + 0x28) == 1 ? m.Object(players + 8) : 0;
			r.vehicle = r.player ? m.Object(r.player + 0x14) : 0;
			r.display = r.player ? m.Object(r.player + 0x70) : 0;
			r.race = races ? m.Object(races + 4) : 0;
			if (!r.vehicle || !r.display || !r.race || !flow || !clock || m.Read(r.display) != at.display_kind)
				return {};
			// It draws nothing or only messages while a menu is up, before a race and after its end.
			constexpr u32 driving = 2, nothing_drawn = 1 << 1 | 1 << 2 | 1 << 7 | 1 << 8 | 1 << 9 | 1 << 10 | 1 << 11;
			const u32 phase = m.Read(clock + 4);
			if (m.Read(flow + 4) != driving || m.Read<u8>(flow + 9) || phase > 31 || nothing_drawn >> phase & 1)
				return {};
			return r;
		}

		bool Is(float value, float least, float most) { return value >= least && value <= most; } // false for what is no number
		s32 Thousandths(float part) { return static_cast<s32>(std::lround(std::clamp(part, 0.0f, 1.0f) * 1000)); }

		// ---- The car -------------------------------------------------------------------------------------------------------

		constexpr float TURNS = 9.5493f; // in a minute, for a radian in a second

		bool ReadCar(const Memory& m, const Records& r, Frame& f)
		{
			MidnightClub3Frame panel{f};
			const u32 car = m.Object(r.vehicle + 4), engine = car ? m.Object(car + 0x10) : 0, gears = car ? m.Object(car + 0x14) : 0;
			const u32 body = m.Object(r.vehicle + 0x10), kind = body ? m.Object(body + 0xc) : 0, needle = m.Object(r.display + SPEEDOMETER);
			if (!engine || !gears || !kind)
				return false;
			const float speed = std::abs(m.Read<float>(car + 0xb0)), revs = m.Read<float>(engine + 8) * TURNS;
			const float most = m.Read<float>(engine + 0x40) * TURNS, red = m.Read<float>(engine + 0x44) * TURNS;
			const float scale = m.Read<float>(needle + 0x3c); // of the dial: its end is at 1
			const float damage = m.Read<float>(body + 0x24), withstands = m.Read<float>(kind + 0xc);
			const s32 gear = m.Read<s32>(gears + 0x14);
			if (!Is(speed, 0, 300) || !Is(revs, -100, 30000) || !Is(most, 1000, 30000) || !Is(red, 500, 30000) || !Is(scale, 0.001f, 0.02f) ||
				!(damage >= 0) || !(withstands > 0) || gear < 0 || gear > 8)
				return false;
			panel.miles() = 1;
			panel.speed() = static_cast<s32>(speed * METRES_TO_MILES);
			panel.dial() = static_cast<s32>(std::lround(1 / scale));
			panel.gear() = gear == 0 ? 0 : gear == 1 ? NEUTRAL : gear - 1;
			panel.revs() = std::max(0, static_cast<s32>(revs));
			panel.redLine() = static_cast<s32>(std::lround(red));
			panel.dialEnd() = static_cast<s32>(std::lround(most));
			panel.condition() = 100 - static_cast<s32>(std::min(damage / withstands, 1.0f) * 100);

			// The bottles of nitrous, of which the display shows five at the most and in some races none.
			const u32 bottles = m.Object(car + 0x180);
			const s32 all = bottles ? std::min<s32>(m.Read<s16>(bottles + 0xe), 5) : 0, left = bottles ? m.Read<s16>(bottles + 0x12) : 0;
			if (all > 0 && !(m.Read<u16>(car + 0x14c) & 8))
			{
				panel.magazine() = all;
				panel.clip() = std::clamp(left, 0, all);
				const float rest = m.Read<float>(bottles + 0x1c); // of the one that he is using
				if (m.Read<u8>(bottles + 0x20) && Is(rest, 0, 1))
					panel.nitrous() = Thousandths(rest);
			}

			// What drives him forward for a moment: the slipstream of another car, or the wheels that he lets spin before he starts.
			const u32 slipstream = m.Object(car + 0x184);
			const float spin = m.Read<float>(car + 0x150), behind = slipstream ? m.Read<float>(slipstream + 0x24) : 0;
			if (slipstream && spin == 0 && Is(behind, 0, 100))
				panel.boost() = Thousandths(behind);
			else if (m.Read<s8>(car + 0x14e) > 0 && Is(spin, 0, 100))
				panel.turbo() = 1, panel.boost() = Thousandths(spin);

			// He earns the special move bit by bit and keeps up to five of them.
			const s32 special = m.Read<s32>(r.player + 0x11c), kept = m.Read<s32>(r.player + 0xf4);
			const float next = m.Read<float>(r.player + 0xf8), rest = m.Read<float>(r.player + 0xfc);
			if (special >= 0 && special < 3 && kept >= 0 && Is(next, 0, 100))
			{
				constexpr u32 in_use = 3;
				panel.style() = special + 1;
				panel.special() = std::min(kept, 5);
				panel.adrenaline() = Thousandths(next);
				if (m.Read(r.player + 0x118) == in_use)
					panel.raging() = 1 + (Is(rest, 0, 1) ? Thousandths(rest) : 0);
			}
			return true;
		}

		// ---- The race ------------------------------------------------------------------------------------------------------

		/// The game's numbers for what is going on.
		enum Kind : u32
		{
			CRUISING = 1, // the first four are for driving around, alone or with someone who leads him to a race
			UNORDERED = 4, // with the checkpoints in any order, like the next two, which are against the clock
			ORDERED = 7, // the same three in their order
			CAPTURE_THE_FLAG = 10,
			FRENZY = 18, // from one checkpoint to the next for as long as the time lasts
			AUTOCROSS = 21, // alone on a closed course
			TRACK = 22, // a closed course with others
			KINDS = 23,
		};
		bool IsAnyOrder(u32 kind) { return kind >= UNORDERED && kind < ORDERED; }
		bool IsInOrder(u32 kind) { return (kind >= ORDERED && kind < CAPTURE_THE_FLAG) || kind == FRENZY || kind == AUTOCROSS || kind == TRACK; }
		bool HasCheckpoints(u32 kind) { return IsAnyOrder(kind) || IsInOrder(kind); }

		constexpr u32 LAP_TIMES = 0x58; // the part of the display that has them
		constexpr u32 GATES = 0x24, GATE_LIST = 0x28, GATE_SIZE = 0x140, GATE_PLACE = 0x110, MOST_GATES = 128, LAPS = 0x664;
		constexpr s32 MOST_RACERS = 8;

		/// What the race has of one of the cars in it, by its number. The player is the first.
		u32 FindEntry(const Memory& m, u32 race, s32 number)
		{
			const u32 list = m.Object(race + 0x5bc);
			return list ? m.Object(list + number * 4) : 0;
		}

		s32 CountRacers(const Program& at, const Memory& m)
		{
			const u32 racers = m.Object(at.racers);
			return racers ? std::clamp(m.Read<s32>(racers + 0x28), 0, MOST_RACERS) : 0;
		}

		bool ReadRace(const Program& at, const Memory& m, const Records& r, Frame& f)
		{
			MidnightClub3Frame panel{f};
			const u32 kind = m.Read(r.race + 0x10), clock = m.Object(at.clock), own = r.race + 0x98;
			if (kind >= KINDS)
				return false;
			panel.event() = kind;
			panel.lapTime() = panel.lastLap() = panel.bestLap() = panel.timeLeft() = NO_TIME;
			if (!HasCheckpoints(kind))
				return true;
			const s32 gates = m.Read<s32>(r.race + GATES), laps = kind == FRENZY ? 0 : m.Read<s32>(r.race + LAPS), rank = m.Read<s32>(own + 0x10);
			const s32 left = m.Read<s32>(own + 0x14), next = m.Read<s16>(own + 0x30), cars = CountRacers(at, m);
			if (gates < 0 || gates > static_cast<s32>(MOST_GATES) || laps < 0 || laps > 99)
				return true;
			const auto time = [&](float seconds) { return Is(seconds, 0, 36000) ? static_cast<s32>(seconds * 1000) : NO_TIME; };
			const float now = m.Read<u8>(own) ? m.Read<float>(own + 0xc) : m.Read<float>(clock + 0xc);
			panel.lapTime() = time(now);
			if (m.Read<u8>(r.race + 0x690))
				panel.timeLeft() = time(m.Read<float>(own + 8));
			panel.shown() |= SHOWS_CLOCK;
			if (kind != AUTOCROSS && cars > 1 && rank >= 1 && rank <= cars)
			{
				panel.shown() |= SHOWS_RANK;
				panel.rank() = rank;
				panel.cars() = cars;
			}
			if (laps > 1)
			{
				panel.shown() |= SHOWS_LAP;
				panel.laps() = laps;
				panel.lap() = std::clamp(laps - std::max(left - 1, 0), 1, laps);
				panel.lastLap() = time(now - m.Read<float>(own + 0x18));
			}
			// Alone on a closed course he has a time to beat, and each lap's is on the display.
			const u32 times = kind == AUTOCROSS ? m.Object(r.display + LAP_TIMES) : 0;
			const float target = m.Read<float>(r.race + 0x12e0);
			if (times)
			{
				panel.goldTime() = std::max(time(target), 0);
				for (s32 i = 0; i < std::min(laps, 5); i++)
					panel.lapHistory(i) = i == panel.lap() - 1 ? panel.lastLap() : std::max(time(m.Read<float>(times + 0xc0 + i * 4)), 0);
			}
			panel.gates() = gates;
			if (IsInOrder(kind))
				panel.gate() = std::clamp<s32>(next, 0, gates);
			for (u32 i = 0; i < 64 && IsAnyOrder(kind); i++)
			{
				if (static_cast<s32>(i) < gates && m.Read(own + 0x48 + i / 32 * 4) >> i % 32 & 1)
				{
					(i < 32 ? panel.beaten() : panel.unexplored()) |= 1u << i % 32;
					panel.gate()++;
				}
			}
			return true;
		}

		// ---- The map -------------------------------------------------------------------------------------------------------

		/// The part of the world on the picture of a city, by the game's own numbers for it.
		struct Borders
		{
			float west, east, north, south;
		};
		std::optional<Borders> FindBorders(const Program& at, const Memory& m, u32 city)
		{
			const u32 from = at.map_borders + city * 0x20;
			const Borders b = {m.Read<float>(from), m.Read<float>(from + 4), m.Read<float>(from + 0x10), m.Read<float>(from + 0x14)};
			if (!Is(b.east - b.west, 100, 100000) || !Is(b.south - b.north, 100, 100000))
				return {};
			return b;
		}

		/// The panel's map is a square with that in its middle. The game counts to the south.
		Square SquareOf(const Borders& b)
		{
			const float size = std::max(b.east - b.west, b.south - b.north);
			return {(b.west + b.east - size) / 2, -(b.north + b.south - size) / 2, size};
		}

		struct Spot
		{
			float east, north;
			s32 facing; // degrees clockwise from north
			s32 turned; // how far a map is turned that has at its top where the car goes
		};
		std::optional<Spot> FindVehicle(const Memory& m, u32 vehicle)
		{
			const u32 body = vehicle ? m.Object(vehicle + 0x18) : 0;
			if (!body)
				return {};
			// Rows of three: to the right, up, back, and the place.
			const float back_x = m.Read<float>(body + 0x28), back_z = m.Read<float>(body + 0x30);
			const float x = m.Read<float>(body + 0x34), z = m.Read<float>(body + 0x3c);
			if (!Is(back_x, -2, 2) || !Is(back_z, -2, 2) || !Is(x, -100000, 100000) || !Is(z, -100000, 100000))
				return {};
			const float degrees = std::atan2(-back_x, back_z) * 57.29578f;
			return Spot{x, -z, (static_cast<s32>(std::lround(degrees)) + 360) % 360, TurnToward(-back_x, back_z)};
		}

		/// Whether the player has chosen in the options that the small map has the north on top. The game has a table of what each of the four
		/// choices for its map means.
		bool KeepsNorthUp(const Program& at, const Memory& m)
		{
			constexpr u32 MAP_CHOICE = 0x128, CHOICES = 4;
			const u32 options = m.Object(at.options), choice = options ? m.Read(options + MAP_CHOICE) : 0;
			return choice < CHOICES && m.Read(at.north_up + choice * 4);
		}

		/// Adds a car to the marks. Where it heads is in a list of its own.
		void MarkCar(Frame& f, const Square& map, const Spot& spot, RoadMark kind, u32 colour)
		{
			MidnightClub3Frame panel{f};
			const s32 before = panel.nearby();
			NeedForSpeed::AddMark(f, HEADING_COUNT, map, spot.east, spot.north, kind, colour, 0);
			if (panel.nearby() > before)
				panel.heading(before) = spot.facing;
		}

		/// The policemen who are after him, and where all are that the map shows.
		void ReadPolice(const Program& at, const Memory& m, const Records& r, const Square& map, Frame& f)
		{
			MidnightClub3Frame panel{f};
			const s32 count = std::min(m.Read<s32>(at.police), 16);
			for (s32 i = 0; i < count; i++)
			{
				const u32 one = m.Object(at.police_cars + i * 4), doing = one ? m.Read(one + 0x1c0) : 0;
				if ((doing != 6 && doing != 7) || m.Read(one + 0x218) != r.player)
					continue;
				panel.police()++;
				panel.chase() = ROAD_CHASE;
				const u32 driver = m.Object(one + 0xc), its = driver ? m.Object(driver + 0x24) : 0;
				if (const std::optional<Spot> spot = FindVehicle(m, its))
					MarkCar(f, map, *spot, RoadMark::Police, 0xd4251e);
			}
		}

		/// The table of a race, and the others on the map.
		void ReadRacers(const Program& at, const Memory& m, const Records& r, const Square& map, Frame& f)
		{
			MidnightClub3Frame panel{f};
			const u32 racers = m.Object(at.racers);
			const s32 count = CountRacers(at, m);
			std::array<s32, MOST_RACERS + 1> by_rank{};
			for (s32 i = 0; i < count; i++)
			{
				if (const u32 other = i ? m.Object(racers + i * 4) : 0)
				{
					if (const std::optional<Spot> spot = FindVehicle(m, m.Object(other + 0x14)))
						MarkCar(f, map, *spot, RoadMark::Rival, 0x66b6d5);
				}
				const u32 entry = panel.shown() & SHOWS_RANK ? FindEntry(m, r.race, i) : 0;
				const s32 rank = entry ? m.Read<s32>(entry + 0x10) : 0;
				if (rank >= 1 && rank <= MOST_RACERS)
					by_rank[rank] = i + 1;
			}
			for (s32 rank = 1; rank <= count && panel.board() < BOARD_ROWS; rank++)
			{
				const u32 entry = by_rank[rank] ? FindEntry(m, r.race, by_rank[rank] - 1) : 0;
				if (!entry)
					continue;
				const u32 slot = panel.board()++;
				// The players' records have their names in them, and those of the others lead to them.
				const u32 name = m.Read(entry + 0x58) == at.player_entry ? entry + 0x64 : m.Object(entry + 0x5c);
				for (u32 c = 0; name && c < BOARD_NAME; c++)
				{
					const u16 letter = m.Read<u16>(name + c * 2);
					if (letter < 0x20 || letter > 0x7e)
						break;
					panel.setLetter(slot, c, letter);
				}
				panel.gap(slot) = BOARD_NO_GAP; // the game says nowhere how far they are from each other
				panel.owner(slot) = by_rank[rank] == 1;
			}
		}

		/// Which of the pictures of the game's map the small one has: that of the city, or on a closed course one with only that on it.
		s32 FindMapPicture(const Program& at, const Memory& m, const Records& r)
		{
			const u32 small = m.Object(r.display + SMALL_MAP);
			const s32 city = small ? m.Read<s32>(small + 0x94) : -1, course = small ? m.Read<s32>(small + 0x98) : -1;
			return city < 0 || city >= static_cast<s32>(at.city_count) ? -1 : course >= 0 && course < 64 ? course : city;
		}

		std::optional<Borders> FindCity(const Program& at, const Memory& m, const Records& r, u32& city)
		{
			const u32 small = m.Object(r.display + SMALL_MAP);
			city = small ? m.Read(small + 0x94) : at.city_count;
			return city < at.city_count ? FindBorders(at, m, city) : std::nullopt;
		}

		// ---- What waits for him in the city --------------------------------------------------------------------------------

		/// Gives each race that the career has for him now, with where it begins.
		template <typename Use>
		void ForRaces(const Program& at, const Memory& m, u32 city, const Use& use)
		{
			constexpr u32 size = RACE_SIZE, most = 256;
			const u32 career = m.Read(at.game_mode) == CAREER_MODE ? m.Object(at.career) : 0, list = career ? m.Object(career + 0xc) : 0;
			const u32 begin = list ? m.Object(list + at.races) : 0, end = list ? m.Object(list + at.races + 4) : 0, cities = m.Object(at.cities);
			if (!begin || !cities || end < begin || (end - begin) / size > most)
				return;
			for (u32 race = begin; race + size <= end; race += size)
			{
				const s32 start = m.Read<s16>(race + 2);
				const u32 starts = m.Object(cities + city * 0x4c + 0x20);
				if (m.Read<u8>(race + 4) == city && starts && start >= 0 && start < 1024)
					use(race, starts + start * 0x30 + 0x14);
			}
		}

		/// Gives the garages, the ways to the other cities and the tournaments, each kind of which is in a list of pointers that the
		/// display keeps. It empties and fills them anew in every frame, so they are read as far as they have room and not up to their
		/// end: what was there is still there, and the rest has no pointers.
		template <typename Use>
		void ForPlaces(const Program& at, const Memory& m, const Records& r, u32 city, const Use& use)
		{
			const u32 lists = m.Object(r.display + 0x14);
			for (u32 i = 0; lists && i < PLACE_LISTS; i++)
			{
				const u32 begin = m.Object(lists + i * 12), room = m.Read(lists + i * 12 + 8) - begin;
				if (!begin || room > 32 * 4)
					continue;
				for (u32 at_place = begin; at_place < begin + room; at_place += 4)
				{
					const u32 place = m.Object(at_place);
					bool again = false; // when there is one less, the last one is there twice
					for (u32 before = begin; before < at_place; before += 4)
						again = again || m.Read(before) == place;
					if (place && !again && m.Read<u8>(place + 0xe) == city)
						use(place, m.Read<u8>(place + 0xd), place + at.place);
				}
			}
		}

		/// Marks the place that he has chosen in the menu's map, to which the game's arrow leads.
		void ReadTarget(const Program& at, const Memory& m, const Records& r, u32 city, const Square& map, Frame& f)
		{
			const auto mark = [&](u32 place) {
				NeedForSpeed::AddMark(f, HEADING_COUNT, map, m.Read<float>(place), -m.Read<float>(place + 8), RoadMark::Checkpoint, 0xff8a25, ROAD_GOAL);
			};
			const s32 number = m.Read<s32>(at.target);
			const u32 career = m.Read(at.game_mode) == CAREER_MODE ? m.Object(at.career) : 0, record = career ? m.Object(career + 0xc) : 0, races = record ? m.Object(record + at.races) : 0;
			if (number >= 0 && races)
			{
				ForRaces(at, m, city, [&](u32 race, u32 place) {
					if (race == races + number * RACE_SIZE)
						mark(place);
				});
			}
			else if (record && m.Read<u8>(record + at.goal))
			{
				ForPlaces(at, m, r, city, [&](u32 place, u32, u32 at_place) {
					bool same = true;
					for (u32 i = 0; i < 12; i++)
					{
						const u8 letter = m.Read<u8>(place + i);
						same = same && letter == m.Read<u8>(record + at.goal + i);
						if (!letter)
							break;
					}
					if (same)
						mark(at_place);
				});
			}
		}

		/// Changes whenever another picture is needed for the map, the course or the places.
		s32 ReadPainted(const Program& at, const Memory& m, const Records& r, u32 city, const Frame& f)
		{
			MidnightClub3View panel{f};
			u32 sum = 2166136261u;
			const auto add = [&](u32 value) { sum = (sum ^ value) * 16777619u; };
			add(FindMapPicture(at, m, r));
			add(panel.event());
			for (const u32 dial : {SPEEDOMETER, TACHOMETER}) // they differ between cars
			{
				const u32 part = m.Object(r.display + dial);
				add(part ? m.Read(part + 0x38) : 0);
			}
			if (HasCheckpoints(panel.event()))
			{
				add(m.Read(r.race + GATES));
				add(m.Read(r.race + GATE_LIST));
				const u32 first = m.Object(r.race + GATE_LIST);
				add(first ? m.Read(first + GATE_PLACE) : 0);
			}
			else
			{
				ForRaces(at, m, city, [&](u32 race, u32) {
					add(m.Read(race));
					add(m.Read(race + 4));
				});
				const u32 lists = m.Object(r.display + 0x14), model = m.Object(r.player + 0x10);
				for (u32 i = 0; lists && i < PLACE_LISTS; i++)
					add(m.Read(lists + i * 12));
				add(model ? m.Read(model + 4) : 0);
			}
			return static_cast<s32>(sum & 0x7fffffff) | 1;
		}

		void ReadMap(const Program& at, const Memory& m, const Records& r, Frame& f)
		{
			MidnightClub3Frame panel{f};
			u32 city = 0;
			const std::optional<Borders> borders = FindCity(at, m, r, city);
			const std::optional<Spot> spot = FindVehicle(m, r.vehicle);
			if (!borders || !spot)
				return;
			const Square map = SquareOf(*borders);
			panel.scene() = city + 1;
			panel.east() = map.East(spot->east);
			panel.north() = map.North(spot->north);
			panel.facing() = spot->facing;
			panel.turned() = KeepsNorthUp(at, m) ? 0 : spot->turned;
			panel.painted() = ReadPainted(at, m, r, city, f);
			if (!HasCheckpoints(panel.event()))
				ReadTarget(at, m, r, city, map, f);
			ReadPolice(at, m, r, map, f);
			ReadRacers(at, m, r, map, f);
		}

		template <const Program& at>
		bool Read(const Memory& m, Frame& f)
		{
			MidnightClub3Frame panel{f};
			const std::optional<Records> r = FindPlayer(at, m);
			if (!r || !ReadCar(m, *r, f) || !ReadRace(at, m, *r, f))
				return false;
			ReadMap(at, m, *r, f);
			// The map in the menu of the career says how much he has.
			const u32 career = m.Read(at.game_mode) == CAREER_MODE ? m.Object(at.career) : 0, record = career ? m.Object(career + 0xc) : 0;
			panel.money() = record ? std::max(m.Read<s32>(record + at.cash), 0) : -1;
			return true;
		}

		// ---- The display on the game's own screen --------------------------------------------------------------------------

		template <const Program& at>
		std::vector<Switch> Switches(const Memory& m)
		{
			// In the modes that the panel does not know the numbers of the race stay.
			const u32 races = m.Object(at.race), race = races ? m.Object(races + 4) : 0;
			const bool stays = race && m.Read(race + 0x10) >= UNORDERED && !HasCheckpoints(m.Read(race + 0x10));
			std::array<Switch, std::tuple_size_v<decltype(at.parts)>> switches{};
			for (size_t i = 0; i < switches.size(); i++)
			{
				const auto& [items, entry, draws] = at.parts[i];
				switches[i] = {items | (stays && items == RACE_NUMBERS ? Bit(Item::Other) : 0), entry, ~0u, at.nothing, draws};
			}
			return FixedSwitches(m, switches);
		}

		// ---- Pictures ------------------------------------------------------------------------------------------------------

		/// Copies from main memory, or nothing when that is not all there.
		bool Copy(Bytes memory, u32 from, size_t bytes, Buffer& data)
		{
			if (!from || from > memory.size() || memory.size() - from < bytes)
				return false;
			data.insert(data.end(), memory.begin() + from, memory.begin() + from + bytes);
			return true;
		}

		/// How the pixels of a picture lie in main memory. Large ones of 4 bits are sent to the GS as if they had 32.
		Layout LayoutOf(int width, int depth) { return depth == 8 ? Layout::Upload : width >= 32 ? Layout::Upload32 : Layout::Linear; }

		/// The pictures of the map that come from the disc while the game runs. A block of its own has the pixels and then the palette.
		bool CopyStreamed(const Memory& m, u32 picture, int width, int height, int depth, Buffer& data)
		{
			constexpr u32 head = 0x90;
			const u32 block = picture ? m.Object(picture + 0x48) : 0;
			const size_t pixels = size_t(width) * height * depth / 8, palette = size_t(4) << depth;
			// The block names the place that leads to it, which it does not while it is still being read.
			if (!block || m.Read(block + 8) != picture + 0x48 || m.Read(block + 0xc) < pixels + palette)
				return false;
			return Copy(m.bytes, block + head, pixels + palette, data);
		}

		/// The other pictures of the display. The record of one says its size and leads to its colours and its pixels.
		bool CopyPicture(const Memory& m, u32 picture, int width, int height, int depth, Buffer& data)
		{
			const u32 colours = picture ? m.Object(picture + 0x90) : 0, sent = picture ? m.Object(picture + 0x94) : 0;
			const u32 pixels = sent ? m.Object(sent + 8) : 0;
			if (!colours || !pixels || m.Read<u16>(picture + 0x88) != width || m.Read<u16>(picture + 0x8a) != height ||
				m.Read<u16>(colours + 2) != 1 << depth)
				return false;
			return Copy(m.bytes, pixels, size_t(width) * height * depth / 8, data) && Copy(m.bytes, colours + 0x10, size_t(4) << depth, data);
		}

		/// One of these copies as colours. Most are stored from the lowest row to the highest.
		std::vector<u32> Colours(Bytes data, int width, int height, int depth, bool turn_over)
		{
			const size_t pixels = size_t(width) * height * depth / 8;
			std::vector<u32> found;
			const Texture texture = {"part", width, height, depth, LayoutOf(width, depth), 0, 0};
			if (data.size() < pixels + (size_t(4) << depth) ||
				!Decode(texture, data.first(pixels), data.subspan(pixels), [&](const char*, int, int, int, const std::vector<u32>& all) {
					found = all;
					return true;
				}))
				return {};
			for (int y = 0; turn_over && y < height / 2; y++)
				std::swap_ranges(found.begin() + y * width, found.begin() + (y + 1) * width, found.begin() + (height - 1 - y) * width);
			return found;
		}

		/// A place in a picture between its pixels, along smooth curves through them. Beyond its edges there is nothing.
		u32 Between(const std::vector<u32>& picture, int width, int height, float x, float y)
		{
			const int x0 = static_cast<int>(std::floor(x)), y0 = static_cast<int>(std::floor(y));
			const auto weights = [](float t) {
				return std::array{((2 - t) * t - 1) * t / 2, ((3 * t - 5) * t * t + 2) / 2, ((4 - 3 * t) * t + 1) * t / 2, (t - 1) * t * t / 2};
			};
			const auto by_x = weights(x - x0), by_y = weights(y - y0);
			std::array<float, 4> sum{}; // with the colours by how much there is of them
			for (int j = 0; j < 4; j++)
			{
				for (int i = 0; i < 4; i++)
				{
					const int at_x = x0 - 1 + i, at_y = y0 - 1 + j;
					if (at_x < 0 || at_y < 0 || at_x >= width || at_y >= height)
						continue;
					const u32 pixel = picture[at_y * width + at_x];
					const float part = by_x[i] * by_y[j], covered = part * (pixel >> 24) / 255;
					sum[3] += part * (pixel >> 24);
					for (int c = 0; c < 3; c++)
						sum[c] += covered * (pixel >> (16 - 8 * c) & 0xff);
				}
			}
			const float alpha = std::clamp(sum[3], 0.0f, 255.0f);
			if (alpha < 1)
				return 0;
			u32 colour = static_cast<u32>(alpha + 0.5f) << 24;
			for (int c = 0; c < 3; c++)
				colour |= static_cast<u32>(std::clamp(sum[c] * 255 / alpha, 0.0f, 255.0f) + 0.5f) << (16 - 8 * c);
			return colour;
		}

		std::vector<u32> Larger(const std::vector<u32>& picture, int width, int height, int k)
		{
			std::vector<u32> larger(size_t(width) * height * k * k);
			for (int y = 0; y < height * k; y++)
			{
				for (int x = 0; x < width * k; x++)
					larger[size_t(y) * width * k + x] = Between(picture, width, height, (x + 0.5f) / k - 0.5f, (y + 0.5f) / k - 0.5f);
			}
			return larger;
		}

		constexpr int CITY_SIZE = 256;

		template <const Program& at>
		bool GatherCity(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			const std::optional<Records> r = FindPlayer(at, m);
			u32 city = 0;
			const std::optional<Borders> borders = r ? FindCity(at, m, *r, city) : std::nullopt;
			const s32 number = r ? FindMapPicture(at, m, *r) : -1;
			const u32 pictures = m.Object(at.map_pictures), list = pictures ? m.Object(pictures + 0xc) : 0;
			if (!borders || number < 0 || !list || number >= m.Read<s32>(pictures + 8))
				return false;
			data.resize(sizeof(Borders));
			std::memcpy(data.data(), &*borders, sizeof(Borders));
			return CopyStreamed(m, m.Object(list + number * 4), CITY_SIZE, CITY_SIZE, 8, data);
		}

		bool DrawCity(Bytes data, const Publish& publish)
		{
			if (data.size() < sizeof(Borders))
				return false;
			Borders b;
			std::memcpy(&b, data.data(), sizeof(b));
			const std::vector<u32> picture = Colours(data.subspan(sizeof(b)), CITY_SIZE, CITY_SIZE, 8, true);
			if (picture.empty())
				return false;
			constexpr int size = 1024;
			const Square map = SquareOf(b);
			std::vector<u32> pixels(size * size);
			for (int y = 0; y < size; y++)
			{
				for (int x = 0; x < size; x++)
				{
					const float east = map.west + (x + 0.5f) / size * map.size, south = -map.north + (y + 0.5f) / size * map.size;
					pixels[y * size + x] = Between(picture, CITY_SIZE, CITY_SIZE, (east - b.west) / (b.east - b.west) * CITY_SIZE - 0.5f,
						(south - b.north) / (b.south - b.north) * CITY_SIZE - 0.5f);
				}
			}
			return publish("city", size, size, -1, pixels);
		}

		/// The dials with their needles.
		struct Sheet
		{
			const char* name;
			u32 part, picture; // which part of the display has it, and where in its record
			int size, larger;
		};
		constexpr Sheet SPEED_DIAL = {"speedometer", SPEEDOMETER, 0x38, 128, 4}, REVS_DIAL = {"tachometer", TACHOMETER, 0x38, 128, 4};

		template <const Program& at, const Sheet& sheet>
		constexpr Drawing SHEET = {
			[](Bytes memory, Buffer& data) {
				const Memory m{memory};
				const std::optional<Records> r = FindPlayer(at, m);
				const u32 part = r ? m.Object(r->display + sheet.part) : 0;
				return part && CopyPicture(m, m.Object(part + sheet.picture), sheet.size, sheet.size, 8, data);
			},
			[](Bytes data, const Publish& publish) {
				const std::vector<u32> picture = Colours(data, sheet.size, sheet.size, 8, true);
				constexpr int size = sheet.size * sheet.larger;
				return !picture.empty() && publish(sheet.name, size, size, -1, Larger(picture, sheet.size, sheet.size, sheet.larger));
			},
		};

		/// The signs of the small map for places, in a row of cells.
		struct Sign
		{
			u32 picture; // where the small map's record has it
			int size;
			u32 colour; // that the game gives it
		};
		constexpr Sign SIGNS[] = {{0x9c, 16, 0xffffff}, {0xa0, 32, 0xffff54}, {0xa4, 32, 0xffffff}, {0xa8, 16, 0xffff4d}, {0xa8, 16, 0x808080}};
		constexpr int SIGN_SIZE = 96, SIGN_DEPTH = 4;
		constexpr size_t SignBytes(const Sign& sign) { return size_t(sign.size) * sign.size / 2 + (4 << SIGN_DEPTH); }

		template <const Program& at>
		bool GatherSigns(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			const std::optional<Records> r = FindPlayer(at, m);
			const u32 small = r ? m.Object(r->display + SMALL_MAP) : 0;
			return small && std::ranges::all_of(SIGNS, [&](const Sign& sign) {
				return CopyStreamed(m, m.Object(small + sign.picture), sign.size, sign.size, SIGN_DEPTH, data);
			});
		}

		bool DrawSigns(Bytes data, const Publish& publish)
		{
			constexpr int across = SIGN_SIZE * static_cast<int>(std::size(SIGNS));
			std::vector<u32> row(across * SIGN_SIZE);
			int left = 0;
			for (const Sign& sign : SIGNS)
			{
				const int k = SIGN_SIZE / sign.size;
				const std::vector<u32> larger = Larger(Colours(data, sign.size, sign.size, SIGN_DEPTH, true), sign.size, sign.size, k);
				for (int i = 0; i < SIGN_SIZE * SIGN_SIZE; i++)
				{
					u32 pixel = larger[i] & 0xff000000;
					for (int c = 0; c < 24; c += 8)
						pixel |= (larger[i] >> c & 0xff) * (sign.colour >> c & 0xff) / 255 << c;
					row[i / SIGN_SIZE * across + left + i % SIGN_SIZE] = pixel;
				}
				left += SIGN_SIZE;
				data = data.subspan(SignBytes(sign));
			}
			return publish("signs", across, SIGN_SIZE, -1, row);
		}

		/// One of the display's fonts. Its letters are on up to four pictures, and each picture begins with a letter in its corner.
		struct Letters
		{
			const char* name;
			u32 font; // where the record of the standings has it
			std::string_view characters;
			int columns, width, height, above; // the cells of the panel's picture, in the font's pixels, and how much of them is above the line
			int larger;
		};
		constexpr Letters TEXTS = {"letters", 0x90, NeedForSpeed::FONT_CHARACTERS, 12, 46, 34, 23, 3};
		constexpr Letters DIGITS = {"digits", 0x94, "0123456789", 5, 56, 30, 29, 3};
		constexpr int FONT_SIZE = 128, FONT_DEPTH = 4;
		constexpr u32 FONT_BYTES = FONT_SIZE * FONT_SIZE / 2 + (4 << FONT_DEPTH), GLYPH_SIZE = 12, MOST_FONT_PICTURES = 4;

		template <const Program& at, const Letters& letters>
		bool GatherLetters(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			const std::optional<Records> r = FindPlayer(at, m);
			const u32 standings = r ? m.Object(r->display + STANDINGS) : 0, font = standings ? m.Object(standings + letters.font) : 0;
			const u32 pictures = font ? m.Object(font) : 0, count = font ? m.Read<u16>(font + 4) : 0;
			const u32 glyphs = font ? m.Object(font + 0x64) : 0, glyph_count = font ? m.Read(font + 0x68) : 0;
			if (!pictures || !glyphs || count < 1 || count > MOST_FONT_PICTURES || glyph_count > 255)
				return false;
			// First each character's glyph with the number of its picture in the last byte. All of 255 fit behind a good pointer.
			for (const char character : letters.characters)
			{
				std::array<u8, GLYPH_SIZE> found{};
				u8 picture = 0;
				for (u32 i = 0; i < glyph_count; i++)
				{
					const u32 glyph = glyphs + i * GLYPH_SIZE;
					picture += i && !m.Read<u16>(glyph + 4);
					if (m.Read(glyph) != static_cast<u8>(character))
						continue;
					std::memcpy(found.data(), memory.data() + glyph, GLYPH_SIZE);
					found.back() = picture;
				}
				data.insert(data.end(), found.begin(), found.end());
			}
			for (u32 i = 0; i < count; i++)
			{
				if (!CopyPicture(m, m.Object(pictures + i * 4), FONT_SIZE, FONT_SIZE, FONT_DEPTH, data))
					return false;
			}
			return true;
		}

		template <const Letters& letters>
		bool DrawLetters(Bytes data, const Publish& publish)
		{
			const size_t head = letters.characters.size() * GLYPH_SIZE;
			std::vector<std::vector<float>> ink; // how much of each pixel is letter
			for (size_t from = head; from + FONT_BYTES <= data.size(); from += FONT_BYTES)
			{
				std::vector<float>& picture = ink.emplace_back();
				for (const u32 pixel : Colours(data.subspan(from, FONT_BYTES), FONT_SIZE, FONT_SIZE, FONT_DEPTH, false))
					picture.push_back(static_cast<float>(pixel >> 24) / 255);
			}
			const s32 k = letters.larger, wide = letters.width * k, high = letters.height * k, across = letters.columns * wide;
			const s32 rows = (static_cast<s32>(letters.characters.size()) + letters.columns - 1) / letters.columns;
			std::vector<u32> sheet(across * rows * high, 0x00ffffff);
			for (size_t i = 0; i < letters.characters.size(); i++)
			{
				const u8* glyph = &data[i * GLYPH_SIZE];
				const s32 left = glyph[4], top = glyph[5], w = std::min<s32>(glyph[6], letters.width), h = glyph[7], up = static_cast<s8>(glyph[8]);
				const u8 picture = glyph[GLYPH_SIZE - 1];
				if (!w || picture >= ink.size() || ink[picture].empty() || left + w > FONT_SIZE || top + h > FONT_SIZE)
					continue;
				u32* cell = &sheet[i / letters.columns * high * across + i % letters.columns * wide];
				NeedForSpeed::Enlarge({&ink[picture][top * FONT_SIZE + left], FONT_SIZE, w, h}, k, 0, letters.above + up, {cell, across, wide, high});
			}
			return publish(letters.name, across, rows * high, -1, sheet);
		}

		template <const Program& at, const Letters& letters>
		constexpr Drawing LETTERS = {GatherLetters<at, letters>, DrawLetters<letters>};

		/// Four numbers for each place, see MidnightClubPlace.
		using PlaceRow = std::array<float, 4>;

		void AddRow(Buffer& data, const PlaceRow& row)
		{
			const size_t from = data.size();
			data.resize(from + sizeof(row));
			std::memcpy(data.data() + from, row.data(), sizeof(row));
		}

		template <const char* name>
		bool DrawRows(Bytes data, const Publish& publish)
		{
			std::vector<PlaceRow> rows(data.size() / sizeof(PlaceRow));
			if (!rows.empty())
				std::memcpy(rows.data(), data.data(), rows.size() * sizeof(PlaceRow));
			return PublishNumbers(publish, name, rows);
		}

		template <const Program& at>
		bool GatherPlaces(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			const std::optional<Records> r = FindPlayer(at, m);
			u32 city = 0;
			const std::optional<Borders> borders = r ? FindCity(at, m, *r, city) : std::nullopt;
			if (!borders)
				return false;
			const Square map = SquareOf(*borders);
			const auto add = [&](float x, float z, MidnightClubPlace kind, s32 club) {
				if (NeedForSpeed::IsPlace(x, -z))
					AddRow(data, {float(map.East(x)), float(map.North(-z)), float(static_cast<s32>(kind)), float(club)});
			};
			// Only while he drives around. In a race the map has the race.
			if (HasCheckpoints(m.Read(r->race + 0x10)))
				return true;
			ForPlaces(at, m, *r, city, [&](u32, u32 kind, u32 place) {
				if (kind >= 4 && kind <= 6)
					add(m.Read<float>(place), m.Read<float>(place + 8),
						kind == 6 ? MidnightClubPlace::Garage : kind == 5 ? MidnightClubPlace::Transport : MidnightClubPlace::Tournament, 0);
			});
			// Each club has its races for one class of cars.
			const u32 model = m.Object(r->player + 0x10), classes = m.Object(at.car_classes), number = model ? m.Read(model + 4) : 1024;
			const s32 own_class = classes && number < 1024 ? m.Read<s32>(classes + number * at.car_class + 8) : -1;
			ForRaces(at, m, city, [&](u32 race, u32 place) {
				const s32 club = m.Read<s8>(race + 6), hookman = m.Read<s8>(race + 5);
				const MidnightClubPlace kind = club >= 0 ? MidnightClubPlace::ClubRace : hookman >= 0 ? MidnightClubPlace::Hookman : MidnightClubPlace::CityRace;
				add(m.Read<float>(place), m.Read<float>(place + 8), kind, club == own_class);
			});
			return true;
		}

		template <const Program& at>
		bool GatherCourse(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			const std::optional<Records> r = FindPlayer(at, m);
			u32 city = 0;
			const std::optional<Borders> borders = r ? FindCity(at, m, *r, city) : std::nullopt;
			if (!borders)
				return false;
			const Square map = SquareOf(*borders);
			const u32 list = m.Object(r->race + GATE_LIST), count = m.Read(r->race + GATES);
			if (!HasCheckpoints(m.Read(r->race + 0x10)) || !list || count > MOST_GATES)
				return true;
			for (u32 i = 0; i < count; i++)
			{
				const u32 gate = list + i * GATE_SIZE + GATE_PLACE;
				const float x = m.Read<float>(gate), z = m.Read<float>(gate + 8);
				if (NeedForSpeed::IsPlace(x, -z))
					AddRow(data, {float(map.East(x)), float(map.North(-z)), i + 1 == count && m.Read(r->race + LAPS) <= 1 ? 1.0f : 0.0f, 0});
			}
			return true;
		}

		constexpr char PLACES_NAME[] = "places", COURSE_NAME[] = "course";
		template <const Program& at>
		constexpr Drawing CITY = {GatherCity<at>, DrawCity};
		template <const Program& at>
		constexpr Drawing PLACES = {GatherPlaces<at>, DrawRows<PLACES_NAME>};
		template <const Program& at>
		constexpr Drawing COURSE = {GatherCourse<at>, DrawRows<COURSE_NAME>};
		template <const Program& at>
		constexpr Drawing SIGN_ROW = {GatherSigns<at>, DrawSigns};

		// The first ones change with the race and with the car.
		template <const Program& at>
		constexpr Texture TEXTURES[] = {Drawn(PLACES_NAME, PLACES<at>), Drawn(COURSE_NAME, COURSE<at>), Drawn("city", CITY<at>),
			Drawn(SPEED_DIAL.name, SHEET<at, SPEED_DIAL>), Drawn(REVS_DIAL.name, SHEET<at, REVS_DIAL>),
			Drawn("signs", SIGN_ROW<at>), Drawn(TEXTS.name, LETTERS<at, TEXTS>), Drawn(DIGITS.name, LETTERS<at, DIGITS>)};
	} // namespace

	constexpr Panel MidnightClub3Panel = {.read = Read<FIRST>, .memory = TEXTURES<FIRST>, .switches = Switches<FIRST>};
	constexpr Panel MidnightClub3LaterPanel = {.read = Read<LATER>, .memory = TEXTURES<LATER>, .switches = Switches<LATER>};
	constexpr Panel MidnightClub3RemixPanel = {.read = Read<REMIX>, .memory = TEXTURES<REMIX>, .switches = Switches<REMIX>};
	constexpr Panel MidnightClub3RemixEuropePanel = {
		.read = Read<REMIX_EUROPE>, .memory = TEXTURES<REMIX_EUROPE>, .switches = Switches<REMIX_EUROPE>};
} // namespace GamePanels
