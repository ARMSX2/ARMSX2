// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The panel of Need for Speed: Carbon.

#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <bit>
#include <cmath>
#include <map>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::Carbon;
	constexpr u32 PLAYERS = 0x64a7e8, CARS = 0x64b078, CLOCK = 0x698b70, LISTS = 0x649da8;
	constexpr u32 LIST = 0x800000, OWNER = 0x801010, DISPLAY = 0x802000, GAUGES = 0x804000, CAR_NUMBERS = 0x806000;
	constexpr u32 BODY = 0, ENGINE = 1, GEARS = 2, DRIVER = 3, MIND = 4, FAME = 5;
	constexpr u32 STATUS = 0x830000, RACE = 0x838000, EVENT = 0x839000, DESCRIPTION = 0x83a000, PARENT = 0x83b000, ENTRIES = 0x83c000;
	constexpr u32 PLACES = 0x840000, PLACE_LIST = 0x841000, PROFILE = 0x850000, ROADS = 0x880000, ROAD_POINTS = 0x881000, FINISH = 0x882000, CHASE = 0x88a000;
	constexpr u32 GAME_RECORD = 0x88c000, POINTS = 0x88d000, HEAT_GAUGE = 0x88f000, LAST = DISPLAY + 0x40;

	/// The cars: the player's, three rivals of which the first one is of his crew, and one of the police.
	constexpr u32 Car(u32 number) { return 0x810000 + number * 0x2000; }
	constexpr u32 Part(u32 car, u32 part) { return Car(car) + 0x400 + part * 0x300; }
	constexpr u32 Driver(u32 number) { return STATUS + 0x30 + number * 0x3b0; }
	constexpr u32 Gauge(u32 place) { return GAUGES + (place - 0x314) * 0x10; }
	constexpr u32 PlaceAt(u32 number) { return PLACE_LIST + 0x1000 + number * 0x40; }

	void PutText(GuestMemory& mem, u32 address, const char* text) { std::strcpy(reinterpret_cast<char*>(&mem.Bytes()[address]), text); }

	/// The city is a square of 1614 of 4096 parts of 16 km.
	constexpr float CITY_WEST = 1896 * 3.90625f - 7300, CITY_NORTH = 14000 - 2520 * 3.90625f, CITY_SIZE = 1614 * 3.90625f;
	s32 At(float part) { return static_cast<s32>(std::lround((part - 0.5f) * ROAD_MAP)); }

	/// Puts a car on a place of the city, in parts of its width from the west and the south, and turns it.
	void PutCar(GuestMemory& mem, u32 number, float east, float north, float degrees)
	{
		const u32 move = Car(number) + 0x1400, state = Car(number) + 0x1600, body = Car(number) + 0x1300;
		mem.Put(Car(number) + 0x8c, body);
		mem.Put(body + 0xa0, move);
		mem.Put(move, state);
		mem.Put(state + 0x18, CITY_WEST + east * CITY_SIZE);
		mem.Put(state + 0x10, -(CITY_NORTH - (1 - north) * CITY_SIZE));
		mem.Put(state + 0xa8, std::sin(degrees * 0.01745329f));
		mem.Put(state + 0xa0, -std::cos(degrees * 0.01745329f));
	}

	struct GaugeRecord
	{
		u32 place, functions, bits;
	};
	constexpr GaugeRecord GAUGE_LIST[] = {{0x314, 0x593260, 2}, {0x320, 0x593340, 0x800}, {0x324, 0x5932d8, 0x40000},
		{0x330, 0x593318, 0x200000}, {0x340, 0x593158, 0x4000000}, {0x344, 0x593130, 0x20000000}, {0x34c, 0x5930c8, 8},
		{0x35c, 0x593430, 0x10000}};
	constexpr u32 ALWAYS = 0x10000000, DIAL = 2 | 0x800 | 0x40000, IN_RACE = 0x4000000 | 8, CREW = 0x200000, IN_CHASE = 0x20000000;

	/// Third of four in the second of three laps, in the middle of the city, facing east.
	GuestMemory InARace()
	{
		GuestMemory mem;
		mem.Put(PLAYERS, LIST);
		mem.Put<u32>(PLAYERS + 8, 1);
		mem.Put(LIST, OWNER);
		mem.Put(OWNER - 0x10, Car(0));
		mem.Put<u32>(OWNER + 4, 0x5b2cb0);
		mem.Put(OWNER + 0x4c, DISPLAY + 0x10);
		mem.Put(OWNER + 0x5c, 0.75f);
		mem.Put(DISPLAY + 0x10, DISPLAY);
		mem.Put<u32>(DISPLAY + 0x14, 0x5931d0);
		mem.Put<u32>(LAST, ALWAYS | DIAL | IN_RACE | CREW | 0x10000);
		for (const auto& [place, functions, bits] : GAUGE_LIST)
		{
			mem.Put(DISPLAY + place, Gauge(place));
			mem.Put(Gauge(place) + 0x10, bits);
			mem.Put(Gauge(place) + 0x20, functions);
		}
		mem.Put(0x6471e0, HEAT_GAUGE);
		mem.Put<u32>(HEAT_GAUGE + 0x10, 0x4000);
		mem.Put<u32>(HEAT_GAUGE + 0x20, 0x593720);

		constexpr u32 numbers[] = {0x152460, 0x152760, 0x152780, 0x152ce0, 0x151b90, 0x151bb8};
		for (u32 car = 0; car < 5; car++)
		{
			const u32 list = Car(car) + 0x200, entries = Car(car) + 0x300;
			mem.Put(Car(car), list);
			mem.Put(Car(car) + 0xf0, list);
			mem.Put(list, entries);
			mem.Put<u32>(list + 4, entries + std::size(numbers) * 8);
			for (u32 i = 0; i < std::size(numbers); i++)
			{
				mem.Put(entries + i * 8, numbers[i]);
				mem.Put(entries + i * 8 + 4, Part(car, i));
			}
		}
		mem.Put(Part(0, BODY) + 0xa8, 50.0f);
		mem.Put(Part(0, ENGINE) + 0x14c, 5000.0f);
		mem.Put(Part(0, ENGINE) + 0x120, Car(0) + 0x1700);
		mem.Put(Car(0) + 0x1754, 7600.0f);
		mem.Put(Car(0) + 0x1758, 7000.0f);
		mem.Put(Part(0, ENGINE) + 0x100, Car(0) + 0x1800);
		mem.Put(Car(0) + 0x1810, 1.0f);
		mem.Put(Part(0, ENGINE) + 0xd8, 0.5f);
		mem.Put<u32>(Part(0, GEARS) + 0x74, 4);
		mem.Put(Part(0, DRIVER) + 0x2f4, Car(1) + 0xf0);
		mem.Put(Part(1, MIND) + 0x84, 0.25f);
		mem.Put<u32>(Part(1, MIND) + 0x90, 2);
		mem.Put(Part(0, FAME) + 0x40, 2.5f);
		PutCar(mem, 0, 0.5f, 0.5f, 90);

		// The profile is reached over two more records.
		mem.Put(0x645f40, PROFILE - 0x1000);
		mem.Put(PROFILE - 0x1000 + 0xd8, PROFILE - 0x800);
		mem.Put(PROFILE - 0x800, PROFILE);
		mem.Put<u32>(PROFILE + 0x24354, 123456);

		mem.Put(CLOCK, 100.0f);
		mem.Put(0x647760, STATUS);
		mem.Put<u32>(STATUS + 0xf00, 4);
		mem.Put<u32>(STATUS + 0xf0c, 1);
		mem.Put(STATUS + 0xf14, RACE);
		mem.Put(RACE, EVENT);
		mem.Put(RACE + 4, DESCRIPTION - 0x10);
		mem.Put(DESCRIPTION - 0x10, DESCRIPTION);
		mem.Put<u32>(RACE + 0x24, 1);
		mem.Put<u8>(EVENT + 0x28, 3);
		mem.Put<u8>(EVENT + 0x2b, 1);
		mem.Put(CARS, CAR_NUMBERS);
		mem.Put<u32>(CARS + 8, 5);
		const char* const names[] = {"PLAYER", "FRIEND", "ONE", "A NAME OF MORE THAN SIXTEEN"};
		const u32 places[] = {3, 4, 1, 2};
		const float covered[] = {50.4f, 40.9f, 60.0f, 55.0f};
		for (u32 i = 0; i < 4; i++)
		{
			mem.Put<u32>(CAR_NUMBERS + i * 8, 11 + i);
			mem.Put(CAR_NUMBERS + i * 8 + 4, Car(i));
			mem.Put<u32>(Driver(i), 11 + i);
			PutText(mem, Driver(i) + 8, names[i]);
			mem.Put<u32>(Driver(i) + 0x2c, i < 2 ? 1 : 2 + i);
			mem.Put(Driver(i) + 0x34, places[i]);
			mem.Put(Driver(i) + 0x3c, covered[i]);
			// Each needs 1 s for a hundredth, and starts half a second after the one before.
			for (u32 p = 0; p <= 100; p++)
				mem.Put(Driver(i) + 0x1f4 + p * 4, p + i * 0.5f);
		}
		mem.Put<u32>(Driver(0) + 0x64, 1);
		mem.Put(Driver(0) + 0x198, 80.0f);
		mem.Put(Driver(0) + 0x19c, 45.25f);
		mem.Put<u32>(Driver(0) + 0x1a0, 1);

		// His friend and the first rival are near.
		PutCar(mem, 1, 0.25f, 0.5f, 0);
		PutCar(mem, 2, 0.75f, 0.25f, 180);
		mem.Put(LISTS + 3 * 0x38, LIST + 0x100);
		mem.Put<u32>(LISTS + 3 * 0x38 + 8, 2);
		mem.Put(LIST + 0x100, Car(1) + 0xf0);
		mem.Put(LIST + 0x104, Car(2) + 0xf0);

		return mem;
	}

	/// The kinds of races that the tests need.
	constexpr u8 TOLLBOOTH = 4, SPEED_TRAPS = 5, CHALLENGE = 8, DRIFT = 11;

	GuestMemory InFreeRoam()
	{
		GuestMemory mem = InARace();
		mem.Put<u32>(LAST, ALWAYS | DIAL | 0x4000 | 0x10000);
		mem.Put<u32>(HEAT_GAUGE + 0x28, 1);
		mem.Put<u32>(STATUS + 0xf0c, 0);
		mem.Put<u32>(STATUS + 0xf14, 0);
		return mem;
	}

	GuestMemory InAChase()
	{
		GuestMemory mem = InFreeRoam();
		mem.Put<u32>(LAST, ALWAYS | DIAL | 0x4000 | 0x10000 | IN_CHASE);
		mem.Put(Part(0, DRIVER) + 0xec, CHASE);
		mem.Put(CHASE + 0x140, 65.5f);
		mem.Put(CHASE + 0x16c, 0.0f);
		mem.Put(CHASE + 0x198, 38.0f);
		mem.Put(CHASE + 0x19c, 45.0f);
		mem.Put(CHASE + 0x1a8, 0.25f);
		mem.Put<u32>(CHASE + 0x1d0, 7);
		mem.Put<u32>(CHASE + 0x1d4, 3);
		PutCar(mem, 4, 0.6f, 0.6f, 270);
		mem.Put(LISTS + 4 * 0x38, LIST + 0x200);
		mem.Put<u32>(LISTS + 4 * 0x38 + 8, 1);
		mem.Put(LIST + 0x200, Car(4) + 0xf0);
		return mem;
	}

	/// The drivers in a drift are in a tree by their numbers, and he is the second one of them.
	GuestMemory InADrift()
	{
		GuestMemory mem = InARace();
		mem.Put<u8>(EVENT + 0x2b, DRIFT);
		mem.Put<u8>(EVENT + 0x28, 1);
		mem.Put<u32>(STATUS + 0xf00, 1);
		mem.Put(0x6477e8, GAME_RECORD);
		mem.Put(GAME_RECORD + 0x44, GAME_RECORD + 0x100);
		mem.Put(GAME_RECORD + 0x100 + 0xfc, POINTS + 0x100);
		const char* const names[] = {"PLAYER", "ONE", "TWO"};
		const u32 points[] = {600, 900, 300};
		for (u32 i = 0; i < 3; i++)
		{
			mem.Put(POINTS + i * 0x100 + 0x10, i);
			mem.Put(POINTS + i * 0x100 + 0x20, points[i]);
			PutText(mem, POINTS + i * 0x100 + 0x4c, names[i]);
		}
		mem.Put(POINTS + 0x100, POINTS);
		mem.Put(POINTS + 0x104, POINTS + 0x200);
		return mem;
	}

	/// The place of a gate, or what else the game marks.
	void AddPlace(GuestMemory& mem, u32 number, u8 kind, const char* sign, float east, float north, u32 colour)
	{
		u32 name = 0xffffffff;
		for (const char* c = sign; *c; c++)
			name = name * 33 + static_cast<u8>(*c);
		mem.Put(0x6478c0, PLACES);
		mem.Put<u32>(PLACES + 0x320, number + 1);
		mem.Put(PLACES + 0x324, PLACE_LIST);
		mem.Put(PLACE_LIST + number * 4, PlaceAt(number));
		mem.Put(PlaceAt(number), kind);
		mem.Put<u8>(PlaceAt(number) + 1, 3);
		mem.Put(PlaceAt(number) + 0x10, CITY_WEST + east * CITY_SIZE);
		mem.Put(PlaceAt(number) + 0x14, CITY_NORTH - (1 - north) * CITY_SIZE);
		mem.Put(PlaceAt(number) + 0x20, 0xff000000 | colour);
		mem.Put(PlaceAt(number) + 0x24, name);
	}

	struct Row
	{
		std::string name;
		s32 beside, own;
		bool operator==(const Row&) const = default;
	};

	std::vector<Row> Table(const Frame& f)
	{
		std::vector<Row> rows;
		for (s32 i = 0; i < f[Board]; i++)
		{
			const s32* row = &f[Points + BOARD_AT + i * BOARD_SIZE];
			char name[BOARD_NAME + 1] = {};
			std::memcpy(name, row, BOARD_NAME);
			rows.push_back({name, row[BOARD_GAP], row[BOARD_OWN]});
		}
		return rows;
	}

	struct Mark
	{
		s32 east, north;
		RoadMark kind;
		u32 colour;
		s32 heading;
		bool operator==(const Mark&) const = default;
	};

	std::vector<Mark> Marks(const Frame& f)
	{
		std::vector<Mark> marks;
		for (s32 i = 0; i < f[Nearby]; i++)
		{
			const u32 look = static_cast<u32>(f[Points + i * 2 + 1]);
			marks.push_back({PointX(f[Points + i * 2]), PointY(f[Points + i * 2]), static_cast<RoadMark>(look & 0x1f), look >> 8,
				f[Points + HEADING_AT + i]});
		}
		return marks;
	}
} // namespace

TEST(GamePanels, CarbonReadsTheCar)
{
	const Frame f = InARace().Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Miles], 1);
	EXPECT_EQ(f[Speed], 111);
	EXPECT_EQ(f[Gear], 3);
	EXPECT_EQ(f[Revs], 5000);
	EXPECT_EQ(f[RedLine], 7000);
	EXPECT_EQ(f[DialEnd], 8000);
	EXPECT_EQ(f[Nitrous], 500);
	EXPECT_EQ(f[SlowMotion], 750);
	EXPECT_EQ(f[Crew], 250);
	EXPECT_EQ(f[Wingman], 1);
}

TEST(GamePanels, CarbonHasTheGamesUnitsAndGears)
{
	GuestMemory mem = InARace();
	mem.Put<u32>(PROFILE + 0x24218, 1);
	mem.Put<u32>(Part(0, GEARS) + 0x74, 1);
	mem.Put(Car(0) + 0x1754, 9000.0f);
	mem.Put(Car(0) + 0x1810, 0.0f);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Miles], 0);
	EXPECT_EQ(f[Speed], 180);
	EXPECT_EQ(f[Gear], NEUTRAL);
	EXPECT_EQ(f[DialEnd], 10000);
	EXPECT_EQ(f[Nitrous], -1) << "without a bottle";
	mem.Put(Car(0) + 0x1810, 1.0f);
	mem.Put<u32>(RACE + 0x24, 0);
	EXPECT_EQ(mem.Read(GAME)[Nitrous], -1) << "a race without it";
	mem.Put<u32>(Part(0, GEARS) + 0x74, 0);
	mem.Put(Part(0, BODY) + 0xa8, -10.0f);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Gear], 0);
	EXPECT_EQ(f[Speed], 36);
}

TEST(GamePanels, CarbonShowsTheCrewWhileTheGameDoes)
{
	GuestMemory mem = InARace();
	mem.Put<u32>(LAST, ALWAYS | DIAL | IN_RACE);
	EXPECT_EQ(mem.Read(GAME)[Crew], -1);
	mem = InARace();
	mem.Put<u32>(Part(1, MIND) + 0x90, 5);
	EXPECT_EQ(mem.Read(GAME)[Crew], -1) << "no such kind";
	mem = InARace();
	mem.Put(Part(1, MIND) + 0x84, NOT_A_NUMBER);
	EXPECT_EQ(mem.Read(GAME)[Crew], -1);
	mem = InARace();
	mem.Put<u32>(Part(0, DRIVER) + 0x2f4, 0);
	EXPECT_EQ(mem.Read(GAME)[Crew], -1) << "he is alone";
}

TEST(GamePanels, CarbonReadsARace)
{
	const Frame f = InARace().Read(GAME);
	EXPECT_EQ(f[Shown], SHOWS_RANK | SHOWS_LAP | SHOWS_CLOCK);
	EXPECT_EQ(f[Rank], 3);
	EXPECT_EQ(f[Cars], 4);
	EXPECT_EQ(f[Lap], 2);
	EXPECT_EQ(f[Laps], 3);
	EXPECT_EQ(f[LapTime], 65250);
	EXPECT_EQ(f[Covered], -1);
	EXPECT_EQ(f[Money], -1);
	EXPECT_EQ(f[Heat], 0) << "the game does not show it now";
	// By the times at the last hundredth of the way that both of them have reached.
	EXPECT_EQ(Table(f), (std::vector<Row>{{"ONE", 1000, 0}, {"A NAME OF MORE T", 1500, 0}, {"PLAYER", 0, 1}, {"FRIEND", 500, BOARD_CREW}}));
}

TEST(GamePanels, CarbonStopsTheClockWithTheRace)
{
	GuestMemory mem = InARace();
	mem.Put<u32>(Driver(0) + 0x1a0, 0);
	mem.Put<u32>(Driver(0) + 0x64, 3);
	mem.Put<u32>(Driver(3) + 0x44, 1);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[LapTime], 45250);
	EXPECT_EQ(f[Lap], 3);
	EXPECT_EQ(Table(f)[1].beside, BOARD_NO_GAP) << "out of the race";
}

TEST(GamePanels, CarbonHasNoGapsBeforeTheFirstHundredth)
{
	GuestMemory mem = InARace();
	mem.Put(Driver(0) + 0x3c, 0.9f);
	EXPECT_EQ(Table(mem.Read(GAME))[0].beside, 0);
	mem.Put(Driver(0) + 0x3c, NOT_A_NUMBER);
	mem.Put(Driver(2) + 0x3c, NOT_A_NUMBER);
	EXPECT_EQ(Table(mem.Read(GAME))[0].beside, 0);
	mem.Put(Driver(0) + 0x3c, -5.0f);
	mem.Put(Driver(2) + 0x3c, 50.0f);
	mem.Put(Driver(2) + 0x1f4 - 5 * 4, 3.0f);
	EXPECT_EQ(Table(mem.Read(GAME))[0].beside, 0) << "before the list of the times";
}

TEST(GamePanels, CarbonHasHowFarHeHasComeInARaceWithoutLaps)
{
	GuestMemory mem = InARace();
	mem.Put<u8>(EVENT + 0x28, 1);
	mem.Put<u8>(EVENT + 0x2b, 0);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Shown], SHOWS_RANK | SHOWS_CLOCK);
	EXPECT_EQ(f[Covered], 50);
	mem.Put<u32>(Driver(0) + 0x58, 1);
	EXPECT_EQ(mem.Read(GAME)[Covered], 100);
}

TEST(GamePanels, CarbonCountsDownToTheNextGate)
{
	GuestMemory mem = InARace();
	mem.Put<u8>(EVENT + 0x2b, TOLLBOOTH);
	mem.Put<u32>(STATUS + 0xf00, 1);
	mem.Put<u32>(STATUS + 0xf54, 5);
	mem.Put<u32>(Driver(0) + 0x6c, 2);
	mem.Put(STATUS + 0xf1c, 90.0f);
	mem.Put<u32>(STATUS + 0xf24, 1);
	mem.Put(STATUS + 0xf2c, 12.5f);
	// The limit is not in the description itself but in the one that it is derived from.
	mem.Put(DESCRIPTION, ENTRIES);
	mem.Put<u16>(DESCRIPTION + 4, 1);
	mem.Put<u32>(ENTRIES, 0x1234);
	mem.Put<u32>(DESCRIPTION + 12, PARENT);
	mem.Put(PARENT, ENTRIES + 0x100);
	mem.Put<u16>(PARENT + 4, 2);
	mem.Put<u32>(ENTRIES + 0x100 + 12, 0x7585f041);
	mem.Put(ENTRIES + 0x100 + 16, 20.0f);
	mem.Put<u8>(ENTRIES + 0x100 + 23, 0x40);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Shown], SHOWS_CLOCK);
	EXPECT_EQ(f[Gate], 2);
	EXPECT_EQ(f[Gates], 6);
	EXPECT_EQ(f[LapTime], 22500);
	EXPECT_EQ(f[Covered], -1);
	mem.Put(CLOCK, 1000.0f);
	EXPECT_EQ(mem.Read(GAME)[LapTime], 0);
	GuestMemory other = mem;
	other.Put<u8>(ENTRIES + 0x100 + 23, 0);
	EXPECT_EQ(other.Read(GAME)[LapTime], 965250) << "the entry does not have the value itself";
	mem.Put<u32>(PARENT + 12, DESCRIPTION);
	mem.Put<u32>(ENTRIES + 0x100 + 12, 0x1234);
	EXPECT_EQ(mem.Read(GAME)[LapTime], 965250) << "a ring of descriptions, and then his own time";
	mem.Put<u32>(Driver(0) + 0x58, 1);
	EXPECT_EQ(mem.Read(GAME)[Gate], 3) << "the last one is the finish";
}

TEST(GamePanels, CarbonAddsTheSpeedsAtItsTraps)
{
	GuestMemory mem = InARace();
	mem.Put<u8>(EVENT + 0x2b, SPEED_TRAPS);
	mem.Put<u32>(STATUS + 0x1c48, 6);
	mem.Put<u32>(Driver(0) + 0xb0, 1);
	mem.Put(Driver(0) + 0x15c, 147.5f);
	mem.Put(Driver(2) + 0x15c, 231.7f);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Shown], SHOWS_RANK | SHOWS_CLOCK | SHOWS_SPEEDS);
	EXPECT_EQ(f[Gate], 1);
	EXPECT_EQ(f[Gates], 6);
	EXPECT_EQ(Table(f)[0], (Row{"ONE", 144, 0}));
	EXPECT_EQ(Table(f)[2], (Row{"PLAYER", 92, 1}));
	mem.Put<u32>(PROFILE + 0x24218, 1);
	EXPECT_EQ(Table(mem.Read(GAME))[0].beside, 232);
	mem.Put<u32>(Driver(2) + 0x44, 1);
	EXPECT_EQ(Table(mem.Read(GAME))[0].beside, BOARD_NO_GAP) << "out of the race";
}

TEST(GamePanels, CarbonRanksByPointsInADrift)
{
	GuestMemory mem = InADrift();
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Shown], SHOWS_RANK | SHOWS_POINTS);
	EXPECT_EQ(f[Score], 600);
	EXPECT_EQ(f[Rank], 2);
	EXPECT_EQ(f[Cars], 3);
	EXPECT_EQ(f[Covered], 50);
	EXPECT_EQ(f[SlowMotion], -1) << "it cannot be used";
	EXPECT_EQ(f[Nitrous], 500);
	EXPECT_EQ(Table(f), (std::vector<Row>{{"ONE", 900, 0}, {"PLAYER", 600, 1}, {"TWO", 300, 0}}));
	mem.Put(POINTS + 0x200, POINTS + 0x100); // a ring without an end
	EXPECT_EQ(mem.Read(GAME)[Valid], 1);
	EXPECT_LE(mem.Read(GAME)[Board], static_cast<s32>(BOARD_ROWS));
	mem.Put<u32>(0x6477e8, 0);
	EXPECT_EQ(mem.Read(GAME)[Board], 0);
}

TEST(GamePanels, CarbonHasThePointsOfADuel)
{
	GuestMemory mem = InARace();
	mem.Put<u8>(EVENT + 0x2b, 13);
	mem.Put<u8>(EVENT + 0x28, 1);
	mem.Put<u32>(LAST, ALWAYS | DIAL | 0x4000000 | 0x10000);
	mem.Put(Driver(0) + 0x15c, 11547.5f);
	mem.Put(Driver(0) + 0x3c, 2.6f);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Shown], SHOWS_POINTS);
	EXPECT_EQ(f[Score], 11547);
	EXPECT_EQ(f[Covered], 3);
	for (const float wrong : {-1.0f, NOT_A_NUMBER, 1e9f})
	{
		mem.Put(Driver(0) + 0x15c, wrong);
		EXPECT_EQ(mem.Read(GAME)[Shown] & SHOWS_POINTS, 0) << wrong;
	}
	EXPECT_EQ(f[Board], 0);
	EXPECT_EQ(f[Nitrous], -1);
	EXPECT_EQ(f[SlowMotion], -1);
}

TEST(GamePanels, CarbonHasThePolice)
{
	GuestMemory mem = InAChase();
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Shown], 0);
	EXPECT_EQ(f[Chase], ROAD_CHASE);
	EXPECT_EQ(f[ChaseTime], 65500);
	EXPECT_EQ(f[Police], 7);
	EXPECT_EQ(f[Wrecked], 3);
	EXPECT_EQ(f[Caught], 250);
	EXPECT_EQ(f[Hidden], 0);
	EXPECT_EQ(f[Backup], 0);
	EXPECT_EQ(f[Heat], 2500);
	EXPECT_EQ(f[Money], -1);
	EXPECT_EQ(Marks(f), (std::vector<Mark>{{At(0.6f), At(0.6f), RoadMark::Police, 0x4f7dff, 270}}));

	mem.Put(CHASE + 0x16c, 2.5f); // halfway to being caught, from where he stands
	mem.Put(CHASE + 0x288, 12.0f);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Caught], 625);
	EXPECT_EQ(f[Backup], 12000);

	mem.Put(CHASE + 0x16c, 0.0f);
	mem.Put(CHASE + 0x1a8, -0.5f);
	EXPECT_EQ(mem.Read(GAME)[Caught], -500);
	mem.Put(CHASE + 0x1a8, -1.0f);
	mem.Put(CHASE + 0x198, 9.5f);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Chase], ROAD_COOLDOWN);
	EXPECT_EQ(f[Caught], -1000);
	EXPECT_EQ(f[Hidden], 750);

	const auto none = [&](u32 address, auto value) {
		GuestMemory other = InAChase();
		other.Put(address, value);
		const Frame left = other.Read(GAME);
		EXPECT_EQ(left[Valid], 1);
		EXPECT_EQ(left[Chase], 0);
		EXPECT_EQ(left[Nearby], 0);
	};
	none(LAST, u32(ALWAYS | DIAL));
	none(Part(0, DRIVER) + 0xec, u32(0));
	none(CHASE + 0x140, NOT_A_NUMBER);
	none(CHASE + 0x16c, NOT_A_NUMBER);
	none(CHASE + 0x1a8, NOT_A_NUMBER);
	none(CHASE + 0x1d0, u32(-1));
	none(CHASE + 0x1d4, u32(100000));
}

TEST(GamePanels, CarbonHasNoRaceWhileHeGetsAwayFromThePolice)
{
	GuestMemory mem = InAChase();
	mem.Put<u32>(STATUS + 0xf0c, 1);
	mem.Put(STATUS + 0xf14, RACE);
	mem.Put<u8>(EVENT + 0x2b, CHALLENGE);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Shown], 0);
	EXPECT_EQ(f[Covered], -1);
	EXPECT_EQ(f[Board], 0);
	EXPECT_EQ(f[Chase], ROAD_CHASE);
}

TEST(GamePanels, CarbonHasWhatHeOwnsWhileHeDrivesAround)
{
	GuestMemory mem = InFreeRoam();
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Money], 123456);
	EXPECT_EQ(f[Shown], 0);
	EXPECT_EQ(f[Board], 0);
	EXPECT_EQ(f[Nearby], 0);
	EXPECT_EQ(f[Covered], -1);
	EXPECT_EQ(f[Heat], 2500);
}

TEST(GamePanels, CarbonMarksWhatTheGameHasOnItsMap)
{
	GuestMemory mem = InARace();
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Scene], 1);
	EXPECT_EQ(f[East], 0);
	EXPECT_EQ(f[North], 0);
	EXPECT_EQ(f[Facing], 90);
	EXPECT_EQ(Marks(f), (std::vector<Mark>{{At(0.25f), At(0.5f), RoadMark::Rival, 0x9bff41, 0}, {At(0.75f), At(0.25f), RoadMark::Rival, 0xf29000, 180}}));

	AddPlace(mem, 0, 1, "MINIMAP_ICON_EVENT", 0.1f, 0.1f, 0xa082dc);
	AddPlace(mem, 1, 19, "MINIMAP_ICON_CHECKPOINT", 0.2f, 0.3f, 0xf29010);
	f = mem.Read(GAME);
	ASSERT_EQ(f[Nearby], 3) << "the first one does not move and is in a picture";
	EXPECT_EQ(Marks(f)[0], (Mark{At(0.2f), At(0.3f), RoadMark::Checkpoint, 0xf29010, -1}));
	mem.Put<u8>(PlaceAt(1) + 1, 1);
	EXPECT_EQ(mem.Read(GAME)[Nearby], 2) << "not on the game's map now";
}

TEST(GamePanels, CarbonHasAMapForEachCanyon)
{
	GuestMemory mem = InARace();
	const u32 state = Car(0) + 0x1600;
	mem.Put(state + 0x18, 1900 * 3.90625f - 7300);
	mem.Put(state + 0x10, -(14000 - 500 * 3.90625f));
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Scene], 2);
	EXPECT_NEAR(f[East], ((1900 - 1548) / 728.0f - 0.5f) * ROAD_MAP, 2);
	EXPECT_NEAR(f[North], (0.5f - (500 - 132) / 728.0f) * ROAD_MAP, 2);
	EXPECT_EQ(f[Nearby], 0) << "the others are far away";
	mem.Put(state + 0x18, 7000.0f);
	mem.Put(state + 0x10, 20000.0f);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Scene], 0);
	EXPECT_EQ(f[Painted], 0);
}

TEST(GamePanels, CarbonPaintsItsMapAgainForAnotherCourseOrMark)
{
	GuestMemory mem = InARace();
	AddPlace(mem, 0, 1, "MINIMAP_ICON_EVENT", 0.1f, 0.1f, 0xa082dc);
	const s32 before = mem.Read(GAME)[Painted];
	EXPECT_NE(before, 0);
	PutCar(mem, 0, 0.6f, 0.6f, 0);
	EXPECT_EQ(mem.Read(GAME)[Painted], before) << "that he drives on changes nothing";
	GuestMemory other = mem;
	other.Put(RACE + 4, DESCRIPTION);
	EXPECT_NE(other.Read(GAME)[Painted], before) << "another race";
	other = mem;
	other.Put<u32>(STATUS + 0xf0c, 0);
	EXPECT_NE(other.Read(GAME)[Painted], before) << "the race is over";
	other = mem;
	other.Put<u32>(PlaceAt(0) + 0x20, 0xfff0e600);
	EXPECT_NE(other.Read(GAME)[Painted], before) << "he has won it";
	other = mem;
	other.Put<u8>(PlaceAt(0) + 1, 0);
	EXPECT_NE(other.Read(GAME)[Painted], before);
}

TEST(GamePanels, CarbonHasRoomForItsMarks)
{
	GuestMemory mem = InARace();
	mem.Put<u32>(LISTS + 3 * 0x38 + 8, 1000);
	for (u32 i = 0; i < 40; i++)
		mem.Put(LIST + 0x100 + i * 4, Car(2) + 0xf0);
	mem.Put<u32>(STATUS + 0xf00, 8);
	for (u32 i = 4; i < 8; i++)
		mem.Put<u32>(Driver(i) + 0x34, i + 1);
	for (u32 i = 0; i < 400; i++)
		AddPlace(mem, i % 300, 19, "MINIMAP_ICON_CHECKPOINT", 0.2f, 0.3f, 0xf29010);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Nearby], static_cast<s32>(HEADING_COUNT));
	EXPECT_LE(f[Board], static_cast<s32>(BOARD_ROWS));
	EXPECT_EQ(Table(f)[2], (Row{"PLAYER", 0, 1}));
}

TEST(GamePanels, CarbonRejects)
{
	const GuestMemory good = InARace();
	ASSERT_EQ(good.Read(GAME)[Valid], 1);
	ExpectRejected<u32>(good, GAME, PLAYERS + 8, 2, "two players");
	ExpectRejected<u32>(good, GAME, PLAYERS, 0, "no list");
	ExpectRejected<u32>(good, GAME, LIST, 0, "no player");
	ExpectRejected<u32>(good, GAME, OWNER + 4, 0x5b2cb4, "something else in the player's place");
	ExpectRejected<u32>(good, GAME, OWNER - 0x10, 0, "no car");
	ExpectRejected<u32>(good, GAME, OWNER + 0x4c, 0, "no display");
	ExpectRejected<u32>(good, GAME, DISPLAY + 0x10, DISPLAY + 0x10, "a display that is not its own");
	ExpectRejected<u32>(good, GAME, DISPLAY + 0x14, 0, "something else in the display's place");
	ExpectRejected<u32>(good, GAME, LAST, DIAL, "a film, a message or the end of the race");
	ExpectRejected<u32>(good, GAME, Car(0), 0, "a car without parts");
	ExpectRejected<u32>(good, GAME, Car(0) + 0x300, 0, "without a body");
	ExpectRejected<u32>(good, GAME, Car(0) + 0x308, 0, "without an engine");
	ExpectRejected<u32>(good, GAME, Car(0) + 0x310, 0, "without gears");
	ExpectRejected<u32>(good, GAME, Part(0, ENGINE) + 0x120, 0, "an engine without limits");
	ExpectRejected(good, GAME, Part(0, BODY) + 0xa8, NOT_A_NUMBER, "speed is not a number");
	ExpectRejected(good, GAME, Part(0, BODY) + 0xa8, 400.0f, "impossible speed");
	ExpectRejected(good, GAME, Part(0, ENGINE) + 0x14c, NOT_A_NUMBER, "revs are not a number");
	ExpectRejected(good, GAME, Car(0) + 0x1758, 0.0f, "no red line");
	ExpectRejected(good, GAME, Car(0) + 0x1758, 8000.0f, "a red line beyond the most");
	ExpectRejected<u32>(good, GAME, Part(0, GEARS) + 0x74, 10, "no such gear");
}

TEST(GamePanels, CarbonDrivesOnWithoutAMapOrARace)
{
	const GuestMemory good = InARace();
	const auto without = [&](u32 address, auto value) {
		GuestMemory mem = good;
		mem.Put(address, value);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		return f;
	};
	EXPECT_EQ(without(Car(0) + 0x8c, u32(0))[Scene], 0);
	EXPECT_EQ(without(Car(0) + 0x1600 + 0x18, NOT_A_NUMBER)[Scene], 0);
	EXPECT_EQ(without(Car(0) + 0x1600 + 0xa8, NOT_A_NUMBER)[Scene], 0);
	EXPECT_EQ(without(0x647760, u32(0))[Shown], 0);
	EXPECT_EQ(without(STATUS + 0xf0c, u32(0))[Shown], 0);
	EXPECT_EQ(without(STATUS + 0xf00, u32(9))[Shown], 0);
	EXPECT_EQ(without(CARS, u32(0))[Shown], 0);
	EXPECT_EQ(without(CAR_NUMBERS + 4, Car(1))[Shown], 0) << "none of the drivers is he";
	EXPECT_EQ(without(EVENT + 0x2b, u8(200))[Shown], 0);
	EXPECT_EQ(without(EVENT + 0x2b, u8(17))[Shown], 0);
	EXPECT_EQ(without(LAST, ALWAYS | DIAL | 0x4000000)[Board], 0);
	EXPECT_EQ(without(Driver(0) + 0x34, u32(0))[Shown], SHOWS_LAP | SHOWS_CLOCK);
	EXPECT_EQ(without(Driver(0) + 0x19c, NOT_A_NUMBER)[Shown], SHOWS_RANK | SHOWS_LAP);
	EXPECT_EQ(without(LISTS + 3 * 0x38, u32(0))[Nearby], 0);
	EXPECT_EQ(without(OWNER + 0x5c, NOT_A_NUMBER)[SlowMotion], -1);
	EXPECT_EQ(without(0x645f40, u32(0))[Miles], 1);
}

namespace
{
	/// What the game does with its display in each frame, as far as the switches go by it: when it wants others than before, it
	/// tells those gauges about it whose bits are not as they were.
	class Screen
	{
	public:
		Screen(GuestMemory& mem, u32 wanted)
			: m_mem(mem)
			, m_wanted(wanted)
		{
			for (const auto& [place, functions, bits] : GAUGE_LIST)
				m_visible[place] = (bits & wanted) != 0;
			m_visible[0] = (0x4000 & wanted) != 0;
		}

		/// The places of the gauges on the screen after one more frame, and 0 for the heat.
		std::vector<u32> Run()
		{
			const u32 changed = Get(LAST) ^ m_wanted;
			std::vector<u32> places;
			for (auto& [place, visible] : m_visible)
			{
				// The bits by which a gauge is told are its first ones, which the display keeps in a list of its own.
				if (changed & (place ? ToldBy(place) : 0x4000))
					visible = (Get((place ? Gauge(place) : HEAT_GAUGE) + 0x10) & m_wanted) != 0;
				if (visible)
					places.push_back(place);
			}
			m_mem.Put(LAST, m_wanted);
			return places;
		}

	private:
		u32 Get(u32 address) const
		{
			u32 value;
			std::memcpy(&value, &m_mem.Bytes()[address], sizeof(value));
			return value;
		}

		static u32 ToldBy(u32 place)
		{
			return std::ranges::find(GAUGE_LIST, place, &GaugeRecord::place)->bits;
		}

		GuestMemory& m_mem;
		u32 m_wanted;
		std::map<u32, bool> m_visible;
	};

	constexpr u32 WITH_ALL = ALWAYS | DIAL | IN_RACE | CREW | IN_CHASE | 0x4000 | 0x10000;
	const std::vector<u32> ALL_PLACES = {0, 0x314, 0x320, 0x324, 0x330, 0x340, 0x344, 0x34c, 0x35c};

	GuestMemory WithAllGauges()
	{
		GuestMemory mem = InARace();
		mem.Put<u32>(LAST, WITH_ALL);
		return mem;
	}
} // namespace

TEST(GamePanels, CarbonsGaugesLeaveTheScreenAndComeBack)
{
	GuestMemory mem = WithAllGauges();
	const std::vector<u8> before = mem.Bytes();
	const Frame frame = mem.Read(GAME);
	Screen game(mem, WITH_ALL);
	ASSERT_EQ(game.Run(), ALL_PLACES);

	OwnDisplay display;
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), ~Bit(Item::Other), false));
	EXPECT_EQ(game.Run(), std::vector<u32>{});
	EXPECT_EQ(mem.Read(GAME), frame);
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), ~Bit(Item::Other), false)) << "once is enough";
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), 0, false));
	EXPECT_EQ(game.Run(), ALL_PLACES);
	EXPECT_EQ(mem.Read(GAME), frame);
	EXPECT_EQ(mem.Bytes(), before);
}

TEST(GamePanels, CarbonsGaugesGoWithTheirItems)
{
	const auto gone = [](u32 items) {
		GuestMemory mem = WithAllGauges();
		Screen game(mem, WITH_ALL);
		OwnDisplay display;
		display.Update(GAME, mem.Bytes(), items, false);
		const std::vector<u32> left = game.Run();
		std::vector<u32> places;
		std::ranges::set_difference(ALL_PLACES, left, std::back_inserter(places));
		return places;
	};
	using Places = std::vector<u32>;
	EXPECT_EQ(gone(Bit(Item::Speed)), (Places{0x314, 0x320, 0x324}));
	EXPECT_EQ(gone(Bit(Item::Rank)), Places{0x34c});
	EXPECT_EQ(gone(Bit(Item::Rank) | Bit(Item::Lap) | Bit(Item::Times)), (Places{0x340, 0x34c}));
	EXPECT_EQ(gone(Bit(Item::Lap)), Places{}) << "the time is with it";
	EXPECT_EQ(gone(Bit(Item::Map)), Places{0x35c});
	EXPECT_EQ(gone(Bit(Item::Heat)), Places{0});
	EXPECT_EQ(gone(Bit(Item::Wanted)), Places{0x344});
	EXPECT_EQ(gone(Bit(Item::Crew)), Places{0x330});
}

TEST(GamePanels, CarbonsGaugesComeBackInAStateThatWasSavedWithoutThem)
{
	GuestMemory mem = WithAllGauges();
	Screen game(mem, WITH_ALL);
	OwnDisplay().Update(GAME, mem.Bytes(), ~Bit(Item::Other), false);
	ASSERT_EQ(game.Run(), std::vector<u32>{});
	OwnDisplay display = AfterLoading();
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), 0, false));
	EXPECT_EQ(game.Run(), ALL_PLACES);
}

TEST(GamePanels, CarbonsGaugesStayWhereTheyAreNotKnown)
{
	const GuestMemory good = WithAllGauges();
	const auto untouched = [&](u32 address, auto value, const char* what) {
		GuestMemory mem = good;
		mem.Put(address, value);
		const std::vector<u8> before = mem.Bytes();
		OwnDisplay display;
		EXPECT_FALSE(display.Update(GAME, mem.Bytes(), ~0u, false)) << what;
		EXPECT_EQ(mem.Bytes(), before) << what;
	};
	untouched(Gauge(0x34c) + 0x10, u32(0x18), "a gauge with other bits");
	untouched(Gauge(0x314) + 0x14, u32(1), "or with more of them");
	untouched(Gauge(0x344) + 0x20, u32(0x593158), "or another gauge in its place");
	untouched(0x6471e0, u32(0), "no heat");
	untouched(PLAYERS + 8, u32(2), "two players");
	untouched(OWNER + 0x4c, u32(0), "no display");
	untouched(LAST, DIAL, "nothing for the panel to show");
}

TEST(GamePanels, CarbonsGaugesComeBackWithoutTheirPlayer)
{
	// The game takes its display down before it lets go of the memory.
	std::vector<u32> proofs = {HEAT_GAUGE + 0x20};
	for (const auto& gauge : GAUGE_LIST)
		proofs.push_back(Gauge(gauge.place) + 0x20);
	ExpectNothingIsWrittenTo(GAME, WithAllGauges().Bytes(), PLAYERS, proofs);
}

// ---- Pictures -------------------------------------------------------------------------------------------------------------

namespace
{
	std::map<std::string, Picture> Pictures(const GuestMemory& mem)
	{
		std::vector<Snapshot> shots = TexturesInMemory(GAME, AllParts(GAME));
		CaptureMain(shots, mem.Bytes());
		Collector collector;
		PublishTextures(shots, collector.Sink());
		std::map<std::string, Picture> pictures;
		for (Picture& picture : collector.pictures)
			pictures[picture.name] = std::move(picture);
		return pictures;
	}

	/// The numbers that a picture stands for, by four.
	std::vector<std::array<float, 4>> Numbers(const Picture& picture)
	{
		std::vector<std::array<float, 4>> rows(picture.pixels.size() / 8);
		for (size_t i = 0; i < rows.size() * 4; i++)
			rows[i / 4][i % 4] = std::bit_cast<float>(picture.pixels[i * 2] << 16 | (picture.pixels[i * 2 + 1] & 0xffff));
		return rows;
	}

	/// One of the game's roads, between two of its points.
	void AddRoad(GuestMemory& mem, u32 number, u16 flags, u16 from, u16 to)
	{
		mem.Put<u32>(0x687508, ROADS);
		mem.Put<u32>(0x687504, ROAD_POINTS);
		mem.Put<u32>(0x6894ec, number + 1);
		mem.Put(ROADS + number * 22, from);
		mem.Put(ROADS + number * 22 + 2, to);
		mem.Put(ROADS + number * 22 + 10, flags);
	}

	void PutRoadPoint(GuestMemory& mem, u32 number, float east, float north)
	{
		mem.Put(ROAD_POINTS + number * 32, -(CITY_NORTH - (1 - north) * CITY_SIZE));
		mem.Put(ROAD_POINTS + number * 32 + 8, CITY_WEST + east * CITY_SIZE);
	}
} // namespace

TEST(GamePanelArt, HasTheCourseOfACarbonRace)
{
	GuestMemory mem = InARace();
	PutRoadPoint(mem, 0, 0.1f, 0.2f);
	PutRoadPoint(mem, 1, 0.3f, 0.2f);
	PutRoadPoint(mem, 2, 0.3f, 0.5f);
	AddRoad(mem, 0, 0x8001, 0, 1);
	AddRoad(mem, 1, 0x0001, 0, 2);
	AddRoad(mem, 2, 0x8800, 0, 2);
	AddRoad(mem, 3, 0x8000, 1, 2);
	// The finish is the second one of the places in the world.
	mem.Put(DESCRIPTION, ENTRIES);
	mem.Put<u16>(DESCRIPTION + 4, 1);
	mem.Put<u32>(ENTRIES, 0xb0a24adc);
	mem.Put<u32>(ENTRIES + 4, 0x1e00c279);
	mem.Put<u8>(ENTRIES + 11, 0x40);
	mem.Put(0x6477e8, GAME_RECORD);
	mem.Put(GAME_RECORD + 0x10150 + 0x1c, FINISH);
	for (const u32 place : {FINISH, FINISH + 0x100})
	{
		mem.Put(place, place + 0x80);
		mem.Put<u32>(place + 0x80 + 0x10, place == FINISH ? 0x1234 : 0x1e00c279);
		mem.Put(place + 0x1c, place == FINISH ? FINISH + 0x100 : FINISH); // the last one leads to the first
		mem.Put<u32>(place + 0x20, 0x596410);
		mem.Put(place + 0x44, -1.0f);
		mem.Put(place + 0x54, -(CITY_NORTH - 0.25f * CITY_SIZE));
		mem.Put(place + 0x5c, CITY_WEST + 0.5f * CITY_SIZE);
	}
	using Rows = std::vector<std::array<float, 4>>;
	const auto place = [](float part) { return static_cast<float>(At(part)); };
	const auto course = [](const GuestMemory& from) { return Numbers(Pictures(from).at("course")); };
	const Rows roads = {{place(0.1f), place(0.2f), place(0.3f), place(0.2f)}, {place(0.3f), place(0.2f), place(0.3f), place(0.5f)}};
	EXPECT_EQ(course(mem), (Rows{{place(0.5f), place(0.75f), 0, 1}, roads[0], roads[1]}));

	const auto without_finish = [&](u32 address, auto value) {
		GuestMemory other = mem;
		other.Put(address, value);
		EXPECT_EQ(course(other), (Rows{{0, 0, -1, 0}, roads[0], roads[1]}));
	};
	without_finish(ENTRIES, u32(0));
	without_finish(ENTRIES + 4, u32(0x5678)); // and the places lead to one another without an end
	without_finish(0x6477e8, u32(0));
	without_finish(FINISH + 0x120, u32(0));
	without_finish(FINISH + 0x15c, NOT_A_NUMBER);
	GuestMemory other = mem;
	other.Put<u32>(0x687508, 0);
	EXPECT_EQ(course(other).size(), 1u);
	other = mem;
	other.Put<u32>(STATUS + 0xf0c, 0);
	EXPECT_EQ(course(other), (Rows{{0, 0, -1, 0}}));
	other = mem;
	other.Put<u32>(PLAYERS + 8, 0);
	EXPECT_FALSE(Pictures(other).contains("course"));
}

TEST(GamePanelArt, HasTheMarksOnCarbonsMap)
{
	GuestMemory mem = InFreeRoam();
	AddPlace(mem, 0, 1, "MINIMAP_ICON_EVENT", 0.1f, 0.1f, 0xa082dc);
	AddPlace(mem, 1, 2, "MINIMAP_ICON_EVENT", 0.25f, 0.5f, 0xf0e600);
	AddPlace(mem, 2, 10, "SAFEHOUSE_ICON", 0.5f, 0.75f, 0x66ba44);
	AddPlace(mem, 3, 19, "MINIMAP_ICON_CHECKPOINT", 0.5f, 0.75f, 0xf29010);
	AddPlace(mem, 4, 1, "SOMETHING_ELSE", 0.5f, 0.75f, 0xf29010);
	AddPlace(mem, 5, 1, "MINIMAP_ICON_EVENT", 1.5f, 0.1f, 0xa082dc); // not in this part of the map
	AddPlace(mem, 6, 1, "MINIMAP_ICON_EVENT", 0.3f, 0.3f, 0xa082dc);
	mem.Put<u8>(PlaceAt(6) + 1, 1); // that the game does not show
	using Rows = std::vector<std::array<float, 4>>;
	const auto place = [](float part) { return static_cast<float>(At(part)); };
	EXPECT_EQ(Numbers(Pictures(mem).at("places")), (Rows{{0, 0, -1, 0}, {place(0.1f), place(0.1f), 1, 0xa082dc},
		{place(0.25f), place(0.5f), 2, 0xf0e600}, {place(0.5f), place(0.75f), 8, 0x66ba44}}));
	mem.Put<u32>(0x6478c0, 0);
	EXPECT_EQ(Numbers(Pictures(mem).at("places")), (Rows{{0, 0, -1, 0}}));
}

TEST(GamePanelArt, DrawsTheSignsOfCarbon)
{
	struct Sign
	{
		u32 description;
		const char* name;
	};
	constexpr Sign signs[] = {{0x985da8, "NOS_ICON"}, {0x9863fc, "SPEEDBREAKER_ICON"}, {0x98602c, "HUD_GEAR"}, {0x986544, "COPS_INVOLVED"},
		{0x986a04, "COPS_DESTROYED"}, {0xb00e90, "TIMER_ICON"}, {0x98709c, "POINTS_ICON"}};
	constexpr u32 PIXELS = 0xc00000, PALETTE = 0xc10000;
	GSLocalMemory gs;
	GuestMemory good;
	for (const auto& [description, name] : signs)
	{
		good.Put<u32>(description + 0x1c, 32 << 16 | 32);
		good.Put<u8>(description + 0x22, 4);
		good.Put(description + 0x44, PIXELS);
		good.Put(description + 0x48, PALETTE);
		PutText(good, description + 0x4d, name);
	}
	// A white square within a black one.
	const auto square = [](int x, int y, int) { return x >= 12 && x < 20 && y >= 12 && y < 20 ? 2 : x >= 4 && x < 28 && y >= 4 && y < 28 ? 1 : 0; };
	const std::vector<u8> pixels = UploadPixels(gs, 32, 32, 4, square);
	std::ranges::copy(pixels, good.Bytes().begin() + PIXELS);
	good.Put<u32>(PALETTE + 4, 0x80000000);
	good.Put<u32>(PALETTE + 8, 0x80ffffff);

	const auto pictures = Pictures(good);
	ASSERT_EQ(pictures.size(), 1u);
	const Picture& sheet = pictures.at("instruments");
	ASSERT_EQ(sheet.width, 8 * 96);
	ASSERT_EQ(sheet.height, 2 * 96);
	const auto alpha = [&](s32 cell, s32 x, s32 y) { return sheet.pixels[(cell / 8 * 96 + y) * sheet.width + cell % 8 * 96 + x] >> 24; };
	for (const s32 cell : {0, 6})
	{
		EXPECT_EQ(alpha(cell, 48, 48), 255u) << "white";
		EXPECT_EQ(alpha(cell, 20, 48), 0u) << "black";
		EXPECT_EQ(alpha(7 + cell, 48, 48), 255u) << "the whole shape";
		EXPECT_EQ(alpha(7 + cell, 20, 48), 255u);
		EXPECT_EQ(alpha(7 + cell, 4, 48), 0u);
	}

	const auto without = [&](u32 address, auto value) {
		GuestMemory mem = good;
		mem.Put(address, value);
		EXPECT_TRUE(Pictures(mem).empty());
	};
	without(0x98602c + 0x4d, u8('X'));
	without(0x98602c + 0x1c, u16(64));
	without(0x98602c + 0x22, u8(8));
	without(0x98602c + 0x44, u32(MEMORY_SIZE - 256));
	without(0x98602c + 0x48, u32(MEMORY_SIZE - 32));
}

TEST(GamePanelArt, HasTheLettersOfCarbon)
{
	constexpr u32 LIST_HEAD = 0x900000, FONT = 0x901000, NAME = 0x902000, TABLE_OF_FONT = 0x903000, TEXTURE = 0x908000;
	constexpr u32 PIXELS = 0x910000, PALETTE = 0x930000;
	GSLocalMemory gs;
	GuestMemory mem;
	mem.Put(0x61bdac, LIST_HEAD);
	mem.Put(LIST_HEAD + 0x50, FONT);
	mem.Put<u32>(FONT, LIST_HEAD + 0x50);
	mem.Put(FONT + 12, TEXTURE);
	mem.Put(FONT + 16, TABLE_OF_FONT);
	mem.Put(FONT + 0x1c, NAME);
	PutText(mem, NAME, "font_nfs_title");
	PutText(mem, TABLE_OF_FONT, "FntF");
	const std::map<std::string, Picture> none = Pictures(mem);
	EXPECT_TRUE(none.empty()) << "a font without letters";
	mem.Put<u16>(TABLE_OF_FONT + 10, 2);
	const u32 letter = TABLE_OF_FONT + 0x80 + 16;
	mem.Put<u16>(letter, '1');
	mem.Put<u8>(letter + 2, 8);
	mem.Put<u8>(letter + 3, 16);
	mem.Put<u16>(letter + 4, 16);
	mem.Put<u16>(letter + 6, 32);
	mem.Put<u8>(letter + 9, 2);
	mem.Put<u8>(letter + 10, 10);
	mem.Put<u16>(TEXTURE + 0x28, 128);
	mem.Put<u16>(TEXTURE + 0x2a, 128);
	mem.Put<u8>(TEXTURE + 0x2e, 4);
	mem.Put(TEXTURE + 0x50, PIXELS);
	mem.Put(TEXTURE + 0x54, PALETTE);
	const std::vector<u8> pixels = UploadPixels(gs, 128, 128, 4, [](int x, int y, int) { return x >= 16 && x < 24 && y >= 32 && y < 48 ? 15 : 0; });
	std::ranges::copy(pixels, mem.Bytes().begin() + PIXELS);
	mem.Put<u32>(PALETTE + 15 * 4, 0x80ffffff);
	EXPECT_TRUE(Pictures(mem).contains("digits"));
	PutText(mem, NAME, "font_nfs_body");
	EXPECT_TRUE(Pictures(mem).contains("letters"));
	PutText(mem, TABLE_OF_FONT, "FNTS");
	EXPECT_TRUE(Pictures(mem).empty());
}

namespace
{
	u32 NameNumber(const std::string& name)
	{
		u32 number = 0xffffffff;
		for (const char c : name)
			number = number * 33 + static_cast<u8>(c);
		return number;
	}

	void Append(std::vector<u8>& to, std::initializer_list<u32> words)
	{
		for (const u32 word : words)
		{
			for (int shift = 0; shift < 32; shift += 8)
				to.push_back(static_cast<u8>(word >> shift));
		}
	}

	/// Packs without any copies: a flag for each eight bytes.
	std::vector<u8> PackBytes(std::span<const u8> bytes)
	{
		std::vector<u8> out;
		out.insert(out.end(), {'J', 'D', 'L', 'Z', 2, 16, 0, 0});
		Append(out, {static_cast<u32>(bytes.size()), 0});
		for (size_t i = 0; i < bytes.size(); i++)
		{
			if (i % 8 == 0)
				out.push_back(0);
			if (i == 0)
				out.push_back(0); // the other flags, which only copies use up
			out.push_back(bytes[i]);
		}
		return out;
	}

	/// A file with textures, each of one colour or of what `index` gives.
	std::vector<u8> TexturePack(const std::map<std::string, std::vector<u8>>& textures)
	{
		std::vector<u8> entries, blocks;
		const u32 first = static_cast<u32>(8 + 8 + textures.size() * 24);
		for (const auto& [name, data] : textures)
		{
			const std::vector<u8> packed = PackBytes(data);
			const u32 size = static_cast<u32>(data.size()), all = static_cast<u32>(packed.size() + 24);
			Append(entries, {NameNumber(name), first + static_cast<u32>(blocks.size()), all, size, 0, 0});
			Append(blocks, {0x55441122, size, all, 0, 0, 0});
			blocks.insert(blocks.end(), packed.begin(), packed.end());
		}
		std::vector<u8> file;
		Append(file, {0xb3310000, static_cast<u32>(8 + entries.size()), 0x33310003, static_cast<u32>(entries.size())});
		file.insert(file.end(), entries.begin(), entries.end());
		file.insert(file.end(), blocks.begin(), blocks.end());
		return file;
	}

	constexpr u32 DIRECTORY = 20, INNER_DIRECTORY = 21, LIST_SECTOR = 30, FILES_SECTOR = 40;

	/// An entry of a directory on a disc.
	size_t AddEntry(std::vector<u8>& to, size_t at, std::string_view name, u32 sector, u32 size, bool directory)
	{
		const size_t length = (33 + name.size() + 1) & ~size_t(1);
		to[at] = static_cast<u8>(length);
		std::memcpy(&to[at + 2], &sector, 4);
		std::memcpy(&to[at + 10], &size, 4);
		to[at + 25] = directory ? 2 : 0;
		to[at + 32] = static_cast<u8>(name.size());
		std::ranges::copy(name, to.begin() + at + 33);
		return at + length;
	}

	Disc WithFiles(const std::map<std::string, std::vector<u8>>& files)
	{
		std::vector<u8> list, all;
		for (const auto& [name, data] : files)
		{
			Append(list, {NameNumber(name), 0, static_cast<u32>(all.size() / 2048), 0, static_cast<u32>(data.size()), 0});
			all.insert(all.end(), data.begin(), data.end());
			all.resize((all.size() + 2047) / 2048 * 2048);
		}
		Disc disc;
		std::vector<u8>& volume = disc.Add(16, 2048);
		volume[0] = 1;
		std::ranges::copy(std::string_view("CD001"), volume.begin() + 1);
		AddEntry(volume, 156, std::string_view("\0", 1), DIRECTORY, 2048, true);
		AddEntry(disc.Add(DIRECTORY, 2048), 0, "NFS", INNER_DIRECTORY, 2048, true);
		std::vector<u8>& inner = disc.Add(INNER_DIRECTORY, 2048);
		const size_t next = AddEntry(inner, 0, "ZDIR.BIN;1", LIST_SECTOR, static_cast<u32>(list.size()), false);
		AddEntry(inner, next, "ZZDATA0.BIN;1", FILES_SECTOR, static_cast<u32>(all.size()), false);
		disc.Add(LIST_SECTOR, list.size()) = list;
		disc.Add(FILES_SECTOR, all.size()) = all;
		return disc;
	}

	const std::string ROADS_FILE = "TRACKS\\L5RA\\MINI_MAP_CASINOTOWN_LOCKED.BIN", DISTRICTS_FILE = "TRACKS\\L5RA\\TRACKMAPS.BIN";

	/// A picture of one of 16 colours with its palette, in which the fourth of them has a light green.
	std::vector<u8> OfOneColour(u8 index)
	{
		std::vector<u8> data(256 * 256 / 2, static_cast<u8>(index << 4 | index));
		data.resize(data.size() + 64);
		data[256 * 256 / 2 + 4 * 4 + 1] = 0xff;
		return data;
	}

	/// The city has roads everywhere in its first piece, which is the 8th from the left and the 10th from above, and a border
	/// around its middle.
	std::map<std::string, std::vector<u8>> CityFiles(size_t more = 0)
	{
		std::map<std::string, std::vector<u8>> pieces;
		for (int i = 0; i < 256; i++)
		{
			// Only those that the test needs, of the city and of the first canyon.
			if (i / 16 >= 9 ? i % 16 >= 7 && i % 16 < 14 : i / 16 < 4 && i % 16 >= 6 && i % 16 < 9)
				pieces["MINI_MAP_CASINOTOWN_LOCKED_CHOP" + std::to_string(i)] = OfOneColour(i == 9 * 16 + 7 ? 4 : 0);
		}
		GSLocalMemory gs;
		std::vector<u8> border = UploadPixels(gs, 512, 512, 8, [](int x, int y, int) {
			const int away = std::max(std::abs(x - 256), std::abs(y - 256));
			return away >= 100 && away < 110 ? 1 : 0;
		});
		border.resize(512 * 512 + 1024 + more);
		border[512 * 512 + 4 + 3] = 0x80;
		return {{ROADS_FILE, TexturePack(pieces)}, {DISTRICTS_FILE, TexturePack({{"TRACK_MAP_UNLOCK_1_REGIONS", border}})}};
	}
} // namespace

TEST(GamePanelArt, DrawsCarbonsCityFromItsDisc)
{
	const std::map<std::string, std::vector<u8>> files = CityFiles();
	Disc disc = WithFiles(files);
	Collector out;
	EXPECT_TRUE(PublishDisc(GAME, disc.Reader(), out.Sink(), 1));
	ASSERT_EQ(out.pictures.size(), 1u);
	const Picture& city = out.pictures[0];
	EXPECT_EQ(city.name, "city");
	ASSERT_EQ(city.width, 1280);
	ASSERT_EQ(city.height, 1280);
	const auto at = [&](int x, int y) { return city.pixels[y * 1280 + x]; };
	EXPECT_EQ(at(20, 20), 0xffb2d6d0) << "a road";
	EXPECT_EQ(at(400, 20), 0xff061418) << "nothing";
	EXPECT_EQ(at(640, 640), 0xff184e4c) << "within a border";
	EXPECT_EQ(at(640 - 105 * 1280 / 512, 640), 0xff030c0e) << "a border";

	// A canyon is in another part of the same picture, without borders.
	Collector canyon;
	EXPECT_TRUE(PublishDisc(GAME, disc.Reader(), canyon.Sink(), 2));
	ASSERT_EQ(canyon.pictures.size(), 1u);
	EXPECT_TRUE(std::ranges::all_of(canyon.pictures[0].pixels, [](u32 pixel) { return pixel == 0xff061418; }));

	const auto nothing = [&](Disc from, s32 scene, const char* what) {
		Collector none;
		EXPECT_FALSE(PublishDisc(GAME, from.Reader(), none.Sink(), scene)) << what;
		EXPECT_TRUE(none.pictures.empty()) << what;
	};
	std::map<std::string, std::vector<u8>> roads = files;
	roads.erase(DISTRICTS_FILE);
	EXPECT_TRUE(PublishDisc(GAME, WithFiles(roads).Reader(), canyon.Sink(), 2)) << "a canyon has no districts";
	nothing(WithFiles(roads), 1, "no districts");
	nothing(disc, 0, "no part of the map");
	nothing(disc, 14, "no such part");
	const auto without = [&](const std::string& file, const char* what, const auto& change) {
		std::map<std::string, std::vector<u8>> other = files;
		change(other.at(file));
		nothing(WithFiles(other), 1, what);
	};
	without(ROADS_FILE, "no file", [](std::vector<u8>& file) { file.clear(); });
	without(DISTRICTS_FILE, "a file without a list", [](std::vector<u8>& file) { file[8] = 0; });
	without(DISTRICTS_FILE, "a list that is longer than the file", [](std::vector<u8>& file) { file[14] = 0xff; });
	without(DISTRICTS_FILE, "another texture", [](std::vector<u8>& file) { file[16]++; });
	without(DISTRICTS_FILE, "a texture beyond the file", [](std::vector<u8>& file) { file[23] = 1; });
	without(DISTRICTS_FILE, "a smaller texture", [](std::vector<u8>& file) { file[30] = 0; });
	without(DISTRICTS_FILE, "a smaller texture, with a block to match", [](std::vector<u8>& file) { file[30] = file[46] = 3; });
	std::map<std::string, std::vector<u8>> larger = CityFiles(0x200);
	larger.at(DISTRICTS_FILE)[29] -= 2;
	nothing(WithFiles(larger), 1, "a block that is larger than its texture");
	without(DISTRICTS_FILE, "a block of another kind", [](std::vector<u8>& file) { file[40] = 0; });
	without(DISTRICTS_FILE, "a block that is longer than the file", [](std::vector<u8>& file) { file[50] = 0xff; });
	without(DISTRICTS_FILE, "a block beyond its texture", [](std::vector<u8>& file) { file[54] = 0xff; });
	without(DISTRICTS_FILE, "a block that ends too soon", [](std::vector<u8>& file) { file[49]--; });
	without(DISTRICTS_FILE, "packed in another way", [](std::vector<u8>& file) { file[64] = 'X'; });
	Disc broken = disc;
	broken.At(LIST_SECTOR)[4 + 24] = 1;
	broken.At(LIST_SECTOR)[4] = 1;
	nothing(broken, 1, "in a volume that is not there");
	broken = disc;
	broken.At(INNER_DIRECTORY)[33] = 'X';
	nothing(broken, 1, "no list of files");
	broken = disc;
	broken.At(LIST_SECTOR).resize(2 << 20);
	broken.At(INNER_DIRECTORY)[10] = 0;
	broken.At(INNER_DIRECTORY)[11] = 0;
	broken.At(INNER_DIRECTORY)[12] = 0x20;
	nothing(broken, 1, "a list that is too long");
	broken = disc;
	for (const int byte : {0, 1, 2})
		broken.At(INNER_DIRECTORY)[44 + 10 + byte] = 1;
	broken.At(INNER_DIRECTORY)[44 + 12] = 0;
	nothing(broken, 1, "a file beyond the end of the large one");
}
