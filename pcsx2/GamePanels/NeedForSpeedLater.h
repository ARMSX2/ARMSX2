// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// What the readers of Carbon and Undercover share. These two have the same records in other places.

#pragma once

#include "GamePanels/NeedForSpeed.h"
#include "GamePanels/PursuitFrame.h"
#include "GamePanels/RaceFrame.h"

#include <bit>
#include <initializer_list>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace GamePanels::NeedForSpeed
{
	/// Where a game has what both of them have: addresses, the numbers of a car's parts, and places in the records.
	struct Later
	{
		u32 players, player_kind, display_kind; // the kinds are the functions of these objects
		u32 status, clock;
		u32 places, place_list; // what the games mark on their maps, and where in that record its list is
		u8 checkpoint; // the kind of a mark for a gate that he has to go through
		u32 cars; // a number and an object for each, in the order of the numbers
		u32 lists, list_size; // of cars by what they are
		u32 driver; // the part of a car that has the police behind it

		struct
		{
			u32 cars, on, race, clock, extra, gates, traps;
		} state; // of the race, in the record of the status
		struct
		{
			u32 laps, kind;
		} settings; // in the race's own record
		struct
		{
			s32 knockout, pursuit_knockout, last;
		} kinds; // of races: those in which each lap takes one driver out, and the last one there is
		struct
		{
			u32 size, number, name, finished, finished_bits, out, out_bits, lap_covered, lap, gate, trap, clock, times;
		} drivers; // in the record that each of them has in a race
		struct
		{
			u32 time, held, lost, left, whole, near, police, wrecked, backup;
		} chase;

		u32 roads, road_points, road_count;
		u16 road_left_out; // a road with this bit is not in the course
	};

	// ---- The gauges of the display -------------------------------------------------------------------------------------------

	struct Gauge
	{
		u32 place; // of its address in the record of the display
		u32 functions; // the address of its functions, for each a different one
		u32 bits; // what it shows for
		bool alone = false; // whether its address is at a place of its own instead
	};
	inline constexpr u32 NOBODY = 1; // a bit that no gauge has
	inline constexpr u32 LAST = 0x40; // where the display has the bits it last went by, 64 of them

	/// A gauge of the display, or 0 when it is not what it should be.
	inline u32 Find(const Memory& m, u32 display, const Gauge& g)
	{
		const u32 gauge = m.Object(g.alone ? g.place : display + g.place), bits = gauge ? m.Read(gauge + 0x10) : 0;
		return gauge && m.Read(gauge + 0x20) == g.functions && (bits == g.bits || bits == NOBODY) && !m.Read(gauge + 0x14) ? gauge : 0;
	}

	struct GaugeItems
	{
		u32 items;
		const Gauge& gauge;
	};

	/// A group of pictures in the tree that the display consists of.
	struct Group
	{
		u32 root; // where the record of the display has the top of the tree
		u32 children; // where a group has how many there are in it, and after that the first one
		std::array<u32, 3> names; // on the way down, or 0
	};
	inline constexpr u32 GROUP_NAME = 0x10, GROUP_KIND = 0x18, GROUP_FLAGS = 0x1c;

	/// A group, or 0 when it is not there.
	inline u32 Find(const Memory& m, u32 display, const Group& g)
	{
		constexpr u32 a_group = 5, most = 64;
		u32 at = m.Object(display + g.root);
		for (const u32 name : g.names)
		{
			if (!at || !name)
				break;
			const u32 count = std::min(m.Read(at + g.children), most);
			u32 child = m.Object(at + g.children + 4);
			for (u32 i = 1; i < count && child && m.Read(child + GROUP_NAME) != name; i++)
				child = m.Object(child);
			at = child && m.Read(child + GROUP_NAME) == name && m.Read(child + GROUP_KIND) == a_group ? child : 0;
		}
		return at;
	}

	/// The switches of all these gauges, or none when one of them is not what it should be. The gauge for a chase is hidden in
	/// another way, for it also writes messages, such as what the chase has cost: the game does not call the function of a hidden
	/// gauge, which would then neither write them nor take the last one away. So only the group of its pictures goes. The game
	/// hides and shows the single pictures, and never the group.
	inline std::vector<Switch> SwitchesOf(const Memory& m, u32 display, std::initializer_list<GaugeItems> gauges, u32 chase_items, const Group& chase)
	{
		constexpr u32 hidden = 1;
		const u32 group = Find(m, display, chase);
		if (!group)
			return {};
		std::vector<Switch> switches = {{chase_items, group + GROUP_FLAGS, hidden, hidden, 0, (m.Read(group + GROUP_FLAGS) & hidden) != 0, group + GROUP_NAME}};
		for (const auto& [items, gauge] : gauges)
		{
			// The game sets a gauge's bits once and compares them with the wanted ones. It does that when these have changed, and then
			// for the gauges with a bit that differs from the last time.
			const u32 at = Find(m, display, gauge), last = display + LAST;
			if (!at)
				return {};
			switches.push_back({items, at + 0x10, 0xffffffff, NOBODY, gauge.bits, m.Read(at + 0x10) == NOBODY, at + 0x20,
				{{{last, gauge.bits, ~m.Read(last) & gauge.bits}}}});
		}
		return switches;
	}

	// ---- The player and the cars ---------------------------------------------------------------------------------------------

	struct Records
	{
		u32 player, car, display;
	};

	/// The records of the one player, while there is a display for him. Two of them would have half a screen each.
	inline std::optional<Records> FindPlayer(const Later& at, const Memory& m)
	{
		const u32 list = m.Read(at.players + 8) == 1 ? m.Object(at.players) : 0, player = list ? m.Object(list) : 0;
		if (!player || m.Read(player + 4) != at.player_kind)
			return {};
		const u32 car = m.Object(player - 0x10), display = m.Object(player + 0x4c);
		if (!car || !display || m.Read(display) != display - 0x10 || m.Read(display + 4) != at.display_kind)
			return {};
		return Records{player, car, display - 0x10};
	}

	/// The part of a car that is for one of its uses, by the number of that. 0 when it has none.
	inline u32 Part(const Memory& m, u32 car, u32 number)
	{
		const u32 list = m.Object(car), begin = list ? m.Object(list) : 0, end = list ? m.Object(list + 4) : 0;
		for (u32 at = begin; at < end && at < begin + 100 * 8; at += 8)
		{
			if (m.Read(at) == number)
				return m.Object(at + 4);
		}
		return 0;
	}

	/// Where one of the cars is, and which way it heads.
	struct Car
	{
		float east, north, east_ahead, north_ahead;

		s32 Facing() const { return (static_cast<s32>(std::lround(std::atan2(east_ahead, north_ahead) * 57.29578f)) + 360) % 360; }
	};

	inline std::optional<Car> FindCar(const Memory& m, u32 car)
	{
		// The world's first axis goes to the south, its third one to the east.
		const u32 body = m.Object(car + 0x8c), move = body ? m.Object(body + 0xa0) : 0, state = move ? m.Object(move) : 0;
		const Car c{m.Read<float>(state + 0x18), -m.Read<float>(state + 0x10), m.Read<float>(state + 0xa8), -m.Read<float>(state + 0xa0)};
		return state && std::abs(c.east_ahead) < 2 && std::abs(c.north_ahead) < 2 ? std::optional(c) : std::nullopt;
	}

	/// What the dial has, in the game's own units.
	struct Motor
	{
		float speed, revs, most, red;
		s32 gear;
	};

	inline bool ReadMotor(const Motor& motor, bool miles, Frame& f)
	{
		RoadFrame panel{f};
		const auto& [speed, revs, most, red, gear] = motor;
		if (!(speed < 300) || !(revs >= 0 && revs < 20000) || !(red > 0 && red <= most) || !(most < 20000) || gear < 0 || gear > 9)
			return false;
		panel.miles() = miles;
		RaceFrame{f}.speed() = static_cast<s32>(speed * (miles ? METRES_TO_MILES : METRES_TO_KILOMETRES));
		panel.gear() = gear == 0 ? 0 : gear == 1 ? NEUTRAL : gear - 1;
		panel.revs() = static_cast<s32>(revs);
		return true;
	}

	/// A bar that is full at 1, or -1 when there is nothing to show.
	inline s32 Full(float full) { return full >= 0 ? static_cast<s32>(std::min(full, 1.0f) * 1000) : -1; }

	/// How far the small map is turned. The player chooses in the game's options whether it turns with his car or has the north on top,
	/// once for races and once for driving around.
	inline s32 MapTurn(const Later& at, const Memory& m, u32 options, const Car& car)
	{
		const u32 status = m.Object(at.status);
		const bool racing = status && m.Object(status + at.state.race);
		return !options || m.Read<u8>(options + (racing ? 0x41 : 0x42)) ? TurnToward(car.east_ahead, car.north_ahead) : 0;
	}

	// ---- The race ------------------------------------------------------------------------------------------------------------

	/// Which kind of race it is, in the games' own numbers.
	enum Kind : s32
	{
		UNKNOWN_RACE = -2, // there is one, but not as it is known here: the game keeps what it shows of it
		NO_RACE = -1,
		TOLLBOOTH = 4,
		SPEED_TRAPS = 5,
	};

	struct Race
	{
		u32 status = 0, race = 0, own = 0;
		s32 kind = NO_RACE, laps = 0, cars = 0;
	};

	/// What the game keeps for each of the drivers in a race.
	inline constexpr u32 DRIVERS = 0x30;
	inline constexpr s32 MOST_DRIVERS = 8;

	/// The value that a description in the game's database has under a key, or else the one it is derived from.
	inline std::optional<u32> FindWord(const Memory& m, u32 description, u32 key)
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

	/// The description of a race.
	inline u32 EventOf(const Memory& m, const Race& race)
	{
		const u32 description = m.Object(race.race + 4);
		return description ? m.Object(description) : 0;
	}

	inline Race FindRace(const Later& at, const Memory& m, const Records& r)
	{
		Race found;
		const u32 status = m.Object(at.status), race = status ? m.Object(status + at.state.race) : 0, own = race ? m.Object(race) : 0;
		const s32 cars = m.Read<s32>(status + at.state.cars), kind = own ? m.Read<s8>(own + at.settings.kind) : -1;
		if (!status || m.Read(status + at.state.on) != 1)
			return found;
		found.kind = UNKNOWN_RACE;
		if (!own || cars < 1 || cars > MOST_DRIVERS || kind < 0 || kind > at.kinds.last)
			return found;
		const s32 laps = kind == at.kinds.knockout ? cars - 1 : kind == at.kinds.pursuit_knockout ? cars + 1 : m.Read<u8>(own + at.settings.laps);
		const u32 all = m.Object(at.cars), count = std::min(m.Read(at.cars + 8), 40u);
		for (s32 i = 0; i < cars; i++)
		{
			const u32 driver = status + DRIVERS + i * at.drivers.size, number = m.Read(driver + at.drivers.number);
			for (u32 c = 0; c < count && all; c++)
			{
				if (number && m.Read(all + c * 8) == number && m.Read(all + c * 8 + 4) == r.car)
					return {status, race, driver, kind, laps, cars};
			}
		}
		return found;
	}

	/// A clock of the game, which can stand still.
	inline float Seconds(const Later& at, const Memory& m, u32 clock)
	{
		const float past = m.Read<float>(clock + 4);
		return m.Read(clock + 8) ? past + m.Read<float>(at.clock) - m.Read<float>(clock) : past;
	}

	/// How much of the way there is behind him, in per cent. The game marks the end of his race at the finish, but also when he has lost
	/// it on the way, and Carbon then says 100 for both. What there is of his lap stays as it was at that moment.
	inline float CoveredBy(const Later& at, const Memory& m, u32 driver)
	{
		const bool ended = m.Read(driver + at.drivers.finished) & at.drivers.finished_bits;
		return std::clamp(m.Read<float>(driver + (ended ? at.drivers.lap_covered : 0x3c)), 0.0f, 100.0f);
	}

	/// Whether his race has ended at the finish.
	inline bool HasArrived(const Later& at, const Memory& m, u32 driver)
	{
		return (m.Read(driver + at.drivers.finished) & at.drivers.finished_bits) && CoveredBy(at, m, driver) > 98;
	}

	/// The gates of some races, the laps, or how much of the way there is behind him.
	inline void ReadWay(const Later& at, const Memory& m, const Race& race, Frame& f)
	{
		PursuitFrame panel{f};
		const bool traps = race.kind == SPEED_TRAPS, gates = race.kind == TOLLBOOTH || traps;
		const s32 all = traps ? m.Read<s32>(race.status + at.state.traps) : gates ? m.Read<s32>(race.status + at.state.gates) + 1 : race.laps;
		const s32 done = m.Read<s32>(race.own + (traps ? at.drivers.trap : gates ? at.drivers.gate : at.drivers.lap));
		const s32 passed = done + (traps ? 0 : gates ? HasArrived(at, m, race.own) : 1);
		if (gates && all > 0 && all < 100 && passed >= 0)
		{
			panel.gate() = std::min(passed, all);
			panel.gates() = all;
		}
		else if (!gates && race.laps > 1 && passed >= 1)
		{
			RaceFrame{f}.shown() |= SHOWS_LAP;
			RaceFrame{f}.lap() = std::min(passed, race.laps);
			RaceFrame{f}.laps() = race.laps;
		}
		else if (!gates)
		{
			panel.covered() = static_cast<s32>(std::lround(CoveredBy(at, m, race.own)));
		}
	}

	/// In a race against the clock it is what is left, with the seconds that he got at the gates.
	inline void ReadTime(const Later& at, const Memory& m, const Race& race, bool may_be_limited, Frame& f)
	{
		RaceFrame panel{f};
		constexpr u32 time_limit = 0x7585f041;
		const std::optional<u32> limited = may_be_limited ? FindWord(m, EventOf(m, race), time_limit) : std::nullopt;
		const float limit = limited ? std::bit_cast<float>(*limited) : 0;
		const float time = limit > 0 ? limit + m.Read<float>(race.status + at.state.extra) - Seconds(at, m, race.status + at.state.clock) :
									   Seconds(at, m, race.own + at.drivers.clock);
		if (!(time < 36000))
			return;
		panel.shown() |= SHOWS_CLOCK;
		panel.lapTime() = std::lround(std::max(time, 0.0f) * 1000);
	}

	/// The drivers by their places. What is beside a name is the time to him, or what the game has for a driver in other races.
	template <typename Beside, typename Mark>
	void ReadTable(const Later& at, const Memory& m, const Race& race, Frame& f, const Beside& beside, const Mark& mark)
	{
		RoadFrame panel{f};
		for (s32 place = 1; place <= race.cars && panel.board() < BOARD_ROWS; place++)
		{
			for (s32 i = 0; i < race.cars; i++)
			{
				const u32 driver = race.status + DRIVERS + i * at.drivers.size;
				if (m.Read<s32>(driver + 0x34) != place)
					continue;
				const u32 slot = panel.board()++;
				CopyName(m, driver + at.drivers.name, f, slot);
				panel.owner(slot) = driver == race.own ? 1 : mark(driver);
				if (m.Read(driver + at.drivers.out) & at.drivers.out_bits)
				{
					panel.gap(slot) = BOARD_NO_GAP;
				}
				else if (const std::optional<s32> value = beside(driver))
				{
					panel.gap(slot) = *value;
				}
				else
				{
					// The times at each hundredth of the way, as far as both have come.
					const float part = std::min(m.Read<float>(driver + 0x3c), m.Read<float>(race.own + 0x3c));
					const s32 hundredth = part >= 0 && part <= 100 ? static_cast<s32>(part) : 0;
					const u32 time = at.drivers.times + hundredth * 4;
					const float gap = hundredth ? m.Read<float>(driver + time) - m.Read<float>(race.own + time) : 0;
					panel.gap(slot) = std::abs(gap) < 3600 ? static_cast<s32>(std::lround(gap * 1000)) : BOARD_NO_GAP;
				}
				break;
			}
		}
	}

	// ---- The police ----------------------------------------------------------------------------------------------------------

	/// [hold] is how long they need beside him before they have him, in seconds.
	inline void ReadChase(const Later& at, const Memory& m, const Records& r, float hold, Frame& f)
	{
		PursuitFrame panel{f};
		const u32 driver = Part(m, r.car, at.driver), chase = driver ? m.Object(driver + 0xec) : 0;
		const float time = m.Read<float>(chase + at.chase.time), backup = m.Read<float>(chase + at.chase.backup);
		const float held = m.Read<float>(chase + at.chase.held), lost = m.Read<float>(chase + at.chase.lost), near = m.Read<float>(chase + at.chase.near);
		// The last seconds are not on the gauge.
		const float left = m.Read<float>(chase + at.chase.left), whole = m.Read<float>(chase + at.chase.whole) - 7;
		const s32 all = m.Read<s32>(chase + at.chase.police), wrecked = m.Read<s32>(chase + at.chase.wrecked);
		if (!chase || !(time >= 0 && time < 360000) || !(std::abs(near) <= 1.01f) || !(held >= 0) || all < 0 || all > 999 || wrecked < 0 ||
			wrecked > 9999)
			return;
		const bool cooldown = !(held > 0.03f) && (lost >= 0.05f || near <= -1);
		const float caught = held > 0.03f ? near + (1 - near) * std::min(held / hold, 1.0f) : near;
		RoadFrame{f}.chase() = cooldown ? ROAD_COOLDOWN : ROAD_CHASE;
		panel.chaseTime() = std::lround(time * 1000);
		panel.police() = all;
		panel.wrecked() = wrecked;
		panel.backup() = backup > 0 && backup < 3600 ? static_cast<s32>(backup * 1000) : 0;
		panel.caught() = cooldown ? -1000 : std::clamp(static_cast<s32>(caught * 1000), -1000, 1000);
		if (cooldown && whole > 0 && left >= 0)
			panel.hidden() = static_cast<s32>(std::clamp(1 - left / whole, 0.0f, 1.0f) * 1000);
	}

	// ---- The map -------------------------------------------------------------------------------------------------------------

	inline constexpr u32 BODY_IN_CAR = 0xf0;

	/// Goes over one of the game's lists of cars.
	template <typename Use>
	void ForCars(const Later& at, const Memory& m, u32 number, const Use& use)
	{
		const u32 list = at.lists + number * at.list_size, first = m.Object(list);
		for (s32 i = 0, count = first ? std::clamp(m.Read<s32>(list + 8), 0, 40) : 0; i < count; i++)
		{
			// What the list has is the car's body.
			const u32 body = m.Object(first + i * 4);
			if (const std::optional<Car> c = body ? FindCar(m, body - BODY_IN_CAR) : std::nullopt)
				use(body, *c);
		}
	}

	inline constexpr s32 MOST_PLACES = 280;

	/// Goes over what the game marks on its maps, of which each has a kind, flags, a place and a colour.
	template <typename Use>
	void ForPlaces(const Later& at, const Memory& m, const Use& use)
	{
		constexpr u32 shows = 3;
		const u32 places = m.Object(at.places), list = places ? m.Object(places + at.place_list) : 0;
		const s32 count = list ? std::clamp(m.Read<s32>(places + 0x320), 0, MOST_PLACES) : 0;
		for (s32 i = 0; i < count; i++)
		{
			const u32 place = m.Object(list + i * 4);
			if (place && (m.Read<u8>(place + 1) & shows) == shows && IsPlace(m.Read<float>(place + 0x10), m.Read<float>(place + 0x14)))
				use(place);
		}
	}

	/// Marks something with its direction, or -1 for one without.
	inline void MarkCar(Frame& f, const Square& square, const Car& c, RoadMark kind, u32 colour, s32 heading)
	{
		RoadFrame panel{f};
		if (!square.Has(c.east, c.north) || panel.nearby() >= static_cast<s32>(HEADING_COUNT))
			return;
		panel.heading(panel.nearby()) = heading;
		AddMark(f, HEADING_COUNT, square, c.east, c.north, kind, colour, 0);
	}

	inline void MarkCheckpoints(const Later& at, const Memory& m, const Square& square, Frame& f)
	{
		ForPlaces(at, m, [&](u32 place) {
			if (m.Read<u8>(place) == at.checkpoint)
				MarkCar(f, square, {m.Read<float>(place + 0x10), m.Read<float>(place + 0x14), 0, 0}, RoadMark::Checkpoint, m.Read(place + 0x20) & 0xffffff, -1);
		});
	}

	/// Changes with everything that a panel has to draw again on its map: the places the game marks and the course of a race.
	inline s32 ReadPainted(const Later& at, const Memory& m, const Race& race, s32 region)
	{
		u32 number = 2166136261;
		const auto add = [&](u32 value) { number = (number ^ value) * 16777619; };
		add(race.kind);
		add(m.Object(race.race + 4));
		ForPlaces(at, m, [&](u32 place) {
			if (m.Read<u8>(place) != at.checkpoint)
			{
				add(m.Read(place + 0x10));
				add(m.Read(place + 0x20));
			}
		});
		add(region);
		return static_cast<s32>(number >> 1 | 1);
	}

	/// Four numbers of a picture that is one of numbers.
	struct Row
	{
		float east, north, east_or_sign, north_or_colour;
	};

	inline void AddRow(Buffer& data, const Row& row)
	{
		const u8* bytes = reinterpret_cast<const u8*>(&row);
		data.insert(data.end(), bytes, bytes + sizeof(row));
	}

	inline std::vector<Row> Rows(Bytes data)
	{
		std::vector<Row> rows(data.size() / sizeof(Row));
		if (!rows.empty())
			std::memcpy(rows.data(), data.data(), rows.size() * sizeof(Row));
		return rows;
	}

	/// What the game marks on this part of the world, as numbers: a place, the number of its sign from [sign], and its colour. A sign
	/// below 0 leaves it out.
	template <typename Choose>
	void GatherPlaces(const Later& at, const Memory& m, const Square& square, Buffer& data, const Choose& sign)
	{
		AddRow(data, {0, 0, -1, 0}); // so that there is a picture also without any of them
		ForPlaces(at, m, [&](u32 place) {
			const float east = m.Read<float>(place + 0x10), north = m.Read<float>(place + 0x14);
			const u32 colour = m.Read(place + 0x20) & 0xffffff;
			const s32 number = m.Read<u8>(place) != at.checkpoint && square.Has(east, north) ? sign(m.Read(place + 0x24), colour) : -1;
			if (number >= 0)
				AddRow(data, {static_cast<float>(square.East(east)), static_cast<float>(square.North(north)), static_cast<float>(number),
					static_cast<float>(colour)});
		});
	}

	inline bool DrawPlaces(Bytes data, const Publish& publish) { return PublishNumbers(publish, "places", Rows(data)); }
	inline bool DrawCourse(Bytes data, const Publish& publish) { return PublishNumbers(publish, "course", Rows(data)); }

	/// The number of the sign with this name in a list, or -1.
	inline s32 NumberOfSign(std::span<const Sign> list, u32 name)
	{
		const auto at = std::ranges::find(list, name, [](const Sign& sign) { return NumberOf(sign.name); });
		return at == list.end() ? -1 : static_cast<s32>(at - list.begin());
	}

	/// Where one of the places in the world is at which the game waits for a car, and which way it goes through there.
	inline Car WaitingPlace(const Memory& m, u32 place)
	{
		return {m.Read<float>(place + 0x5c), -m.Read<float>(place + 0x54), m.Read<float>(place + 0x4c), -m.Read<float>(place + 0x44)};
	}

	/// The number of the place where the finish of a race is, from its description.
	inline std::optional<u32> FinishOf(const Memory& m, const Race& race) { return FindWord(m, EventOf(m, race), 0xb0a24adc); }

	/// The course of a race is a mark on parts of the game's network of roads, each of which goes from one of its points to another. The
	/// first row is for the finish, with its direction in place of the sign.
	inline void GatherCourse(const Later& at, const Memory& m, const Race& race, const std::optional<Car>& finish, const Square& square, Buffer& data)
	{
		constexpr u32 road_size = 22, point_size = 32;
		constexpr u16 in_course = 0x8000;
		const auto part = [&](float east, float north) {
			return std::pair{static_cast<float>(square.East(east)), static_cast<float>(square.North(north))};
		};
		if (finish && square.Has(finish->east, finish->north))
		{
			const auto [east, north] = part(finish->east, finish->north);
			AddRow(data, {east, north, static_cast<float>(finish->Facing()), 1});
		}
		else
		{
			AddRow(data, {0, 0, -1, 0});
		}
		const u32 first = m.Object(at.roads), first_point = m.Object(at.road_points), count = std::min(m.Read(at.road_count), 20000u);
		std::vector<std::pair<u16, u16>> roads;
		std::map<u16, int> meet; // how many of them meet at each point
		for (u32 i = 0; i < count && first && first_point && race.kind >= 0; i++)
		{
			const u32 road = first + i * road_size;
			if ((m.Read<u16>(road + 10) & (in_course | at.road_left_out)) != in_course)
				continue;
			const auto& [from, to] = roads.emplace_back(m.Read<u16>(road), m.Read<u16>(road + 2));
			meet[from]++;
			meet[to]++;
		}
		std::map<u16, int> go_on; // how many of those have another one at their other end
		for (const auto& [from, to] : roads)
		{
			go_on[from] += meet[to] > 1;
			go_on[to] += meet[from] > 1;
		}
		for (const auto& [from, to] : roads)
		{
			// Where the course turns off, the road straight on has the mark as well, up to its next point. That is no way to go. The
			// first and the last road have nothing beyond them either, but only one other to go on with.
			if ((meet[from] == 1 && go_on[to] > 1) || (meet[to] == 1 && go_on[from] > 1))
				continue;
			const auto end = [&](u32 number) {
				const u32 point = first_point + number * point_size;
				return part(m.Read<float>(point + 8), -m.Read<float>(point));
			};
			const auto [east, north] = end(from);
			const auto [to_east, to_north] = end(to);
			AddRow(data, {east, north, to_east, to_north});
		}
	}

	/// A picture between its pixels, with nothing around it.
	inline float Between(const std::vector<float>& from, s32 size, float x, float y)
	{
		const s32 x0 = static_cast<s32>(std::floor(x)), y0 = static_cast<s32>(std::floor(y));
		const auto at = [&](s32 i, s32 j) { return i < 0 || j < 0 || i >= size || j >= size ? 0 : from[j * size + i]; };
		const float right = x - x0, down = y - y0;
		return (at(x0, y0) * (1 - right) + at(x0 + 1, y0) * right) * (1 - down) + (at(x0, y0 + 1) * (1 - right) + at(x0 + 1, y0 + 1) * right) * down;
	}

	/// Goes over the pixels of a part of a large map, which these games have on the disc in pieces, 16 beside each other. The names of
	/// the pieces are [name] and their numbers. False when one of them is not there.
	template <typename Use>
	bool ForMapPieces(Bytes file, std::string_view name, s32 left, s32 top, s32 size, const Use& use)
	{
		constexpr s32 piece_size = 256, across = 16;
		constexpr Texture texture = {"piece", piece_size, piece_size, 4, Layout::Upload, 0, 0};
		constexpr size_t bytes = piece_size * piece_size / 2;
		for (s32 i = 0; i < across * across; i++)
		{
			const s32 x = i % across * piece_size - left, y = i / across * piece_size - top;
			if (x >= size || y >= size || x + piece_size <= 0 || y + piece_size <= 0)
				continue;
			const Buffer piece = ReadTexture(file, NumberOf(std::to_string(i), NumberOf(name)), piece_size, piece_size, 4);
			if (piece.empty())
				return false;
			const auto place = [&](const char*, int, int, int, const std::vector<u32>& pixels) {
				for (s32 down = std::max(0, -y); down < std::min(piece_size, size - y); down++)
				{
					for (s32 right = std::max(0, -x); right < std::min(piece_size, size - x); right++)
						use(x + right, y + down, pixels[down * piece_size + right]);
				}
				return true;
			};
			const Bytes whole = piece;
			if (!Decode(texture, whole.first(bytes), whole.subspan(bytes), place))
				return false;
		}
		return true;
	}
} // namespace GamePanels::NeedForSpeed
