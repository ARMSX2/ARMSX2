// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The panel of Need for Speed: Undercover. What it has in common with Carbon is in the tests of that game.

#include "GamePanelTestSupport.h"
#include "NeedForSpeedTestSupport.h"

#include <cmath>
#include <tuple>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::Undercover;
	constexpr u32 PLAYERS = 0x691528, CARS = 0x691e38, CLOCK = 0x6e0850, LISTS = 0x690a28;
	constexpr u32 LIST = 0x800000, OWNER = 0x801010, DISPLAY = 0x802000, GAUGES = 0x804000, CAR_NUMBERS = 0x806000;
	constexpr u32 BODY = 0, ENGINE = 1, GEARS = 2, DRIVER = 3, FAME = 4;
	constexpr u32 STATUS = 0x830000, RACE = 0x838000, EVENT = 0x839000, DESCRIPTION = 0x83a000, ENTRIES = 0x83c000, GATE_LIST = 0x83d000, GATES = 0x83e000;
	constexpr u32 PLACES = 0x840000, PLACE_LIST = 0x841000, PROFILE = 0x850000, ROADS = 0x880000, ROAD_POINTS = 0x881000, CHASE = 0x88a000, MANAGER = 0x88c000, SKILL = 0x88d000, MESSAGE = 0x88e000, GROUPS = 0x890000, CHASE_GROUP = GROUPS + 0x200, HEAT_GAUGE = 0x891000;
	constexpr u32 LAST = DISPLAY + 0x40;

	/// The cars: the player's, three rivals, and one of the police.
	constexpr u32 Car(u32 number) { return 0x810000 + number * 0x2000; }
	constexpr u32 Part(u32 car, u32 part) { return Car(car) + 0x400 + part * 0x300; }
	constexpr u32 Driver(u32 number) { return STATUS + 0x30 + number * 0x3d0; }
	constexpr u32 Gauge(u32 place) { return GAUGES + (place - 0x238) * 0x10; }
	constexpr u32 PlaceAt(u32 number) { return PLACE_LIST + 0x1000 + number * 0x40; }

	/// The square that the map is, in metres.
	constexpr float SIZE = 8885, WEST = -3419, NORTH = 4825 + 372 * SIZE / 4096;
	s32 At(float part) { return static_cast<s32>(std::lround((part - 0.5f) * ROAD_MAP)); }

	/// Puts something that has a place in the game's world at one, in parts of the map's width from the west and the south.
	void PutPlace(GuestMemory& mem, u32 across, u32 down, float east, float north)
	{
		mem.Put(across, WEST + east * SIZE);
		mem.Put(down, -(NORTH - (1 - north) * SIZE));
	}

	void PutCar(GuestMemory& mem, u32 number, float east, float north, float degrees)
	{
		const u32 move = Car(number) + 0x1400, state = Car(number) + 0x1600, body = Car(number) + 0x1300;
		mem.Put(Car(number) + 0x8c, body);
		mem.Put(body + 0xa0, move);
		mem.Put(move, state);
		PutPlace(mem, state + 0x18, state + 0x10, east, north);
		mem.Put(state + 0xa8, std::sin(degrees * 0.01745329f));
		mem.Put(state + 0xa0, -std::cos(degrees * 0.01745329f));
	}

	struct GaugeRecord
	{
		u32 place, functions, bits;
	};
	constexpr GaugeRecord GAUGE_LIST[] = {{0x238, 0x5c9888, 2}, {0x244, 0x5c9928, 0x800}, {0x248, 0x5c9900, 0x40000}, {0x24c, 0x5c98d8, 0x400000}, {0x260, 0x5c9750, 0x2000000},
		{0x264, 0x5c9728, 0x8000000}, {0x278, 0x5c9a20, 0x10000}, {0x284, 0x5c94d8, 0x8000}};
	constexpr u32 DRIVES = 0x20, IN_RACE = DRIVES | 2 | 0x800 | 0x8000 | 0x40000 | 0x2000000 | 0x10000, IN_CHASE = 0x8000000;

	/// The kinds of races that the tests need.
	constexpr u8 SPRINT = 0, CIRCUIT = 1, KNOCKOUT = 3, TOLLBOOTH = 4, JOB = 9, PURSUIT_TAG = 12, PURSUIT_KNOCKOUT = 13, TIMED_CIRCUIT = 15, OUTRUN = 16, GETAWAY = 22, WANTED = 23;

	/// Third of four in the second of three laps, in the middle of the map, facing east.
	GuestMemory InARace(u8 kind = CIRCUIT)
	{
		GuestMemory mem;
		mem.Put(PLAYERS, LIST);
		mem.Put<u32>(PLAYERS + 8, 1);
		mem.Put(LIST, OWNER);
		mem.Put(OWNER - 0x10, Car(0));
		mem.Put<u32>(OWNER + 4, 0x5eb9a0);
		mem.Put(OWNER + 0x4c, DISPLAY + 0x10);
		mem.Put(OWNER + 0x5c, 0.75f);
		mem.Put(DISPLAY + 0x10, DISPLAY);
		mem.Put<u32>(DISPLAY + 0x14, 0x5c97c8);
		mem.Put(LAST, IN_RACE);
		for (const auto& [place, functions, bits] : GAUGE_LIST)
		{
			mem.Put(DISPLAY + place, Gauge(place));
			mem.Put(Gauge(place) + 0x10, bits);
			mem.Put(Gauge(place) + 0x20, functions);
		}

		mem.Put(0x6849a8, HEAT_GAUGE);
		mem.Put<u32>(HEAT_GAUGE + 0x10, 0x4000);
		mem.Put<u32>(HEAT_GAUGE + 0x20, 0x5c9d18);
		PutGroups(mem, DISPLAY + 0x228, GROUPS, 0x60, {0xcbe1a10a});

		constexpr u32 numbers[] = {0x153530, 0x153d28, 0x153d48, 0x1542a8, 0x152c40};
		for (u32 car = 0; car < 5; car++)
		{
			const u32 list = Car(car) + 0x200, entries = Car(car) + 0x300;
			mem.Put(Car(car), list);
			mem.Put(list, entries);
			mem.Put<u32>(list + 4, entries + std::size(numbers) * 8);
			for (u32 i = 0; i < std::size(numbers); i++)
			{
				mem.Put(entries + i * 8, numbers[i]);
				mem.Put(entries + i * 8 + 4, Part(car, i));
			}
		}
		mem.Put(Part(0, BODY) + 0xa8, -50.0f); // backwards
		mem.Put(Part(0, ENGINE) + 0x150, 5000.0f);
		mem.Put(Part(0, ENGINE) + 0x124, Car(0) + 0x1700);
		mem.Put(Car(0) + 0x1754, 8000.0f);
		mem.Put(Car(0) + 0x1750, 7000.0f);
		mem.Put(Part(0, ENGINE) + 0x104, Car(0) + 0x1800);
		mem.Put(Car(0) + 0x1810, 1.0f);
		mem.Put(Part(0, ENGINE) + 0xd8, 0.5f);
		mem.Put<u32>(Part(0, GEARS) + 0x74, 4);
		mem.Put(0x6862b0, SKILL);
		mem.Put(SKILL + 4, 614);
		mem.Put(SKILL + 8, 2);
		mem.Put(Part(0, FAME) + 0x40, 0.75f);
		PutCar(mem, 0, 0.5f, 0.5f, 90);

		// The profile is reached over two more records.
		mem.Put(0x683790, PROFILE - 0x1000);
		mem.Put(PROFILE - 0x1000 + 0xfc, PROFILE - 0x800);
		mem.Put(PROFILE - 0x800, PROFILE);

		mem.Put(CLOCK, 100.0f);
		mem.Put(0x685e70, STATUS);
		mem.Put<u32>(STATUS + 0xf80, 4);
		mem.Put<u32>(STATUS + 0xf88, 1);
		mem.Put(STATUS + 0xf90, RACE);
		mem.Put(RACE, EVENT);
		mem.Put(RACE + 4, DESCRIPTION - 0x10);
		mem.Put(DESCRIPTION - 0x10, DESCRIPTION);
		mem.Put<u8>(EVENT + 0x26, 3);
		mem.Put(EVENT + 0x29, kind);
		mem.Put(CARS, CAR_NUMBERS);
		mem.Put<u32>(CARS + 8, 5);
		const u32 ranks[] = {3, 4, 1, 2};
		for (u32 i = 0; i < 4; i++)
		{
			mem.Put<u32>(CAR_NUMBERS + i * 8, 11 + i);
			mem.Put(CAR_NUMBERS + i * 8 + 4, Car(i));
			mem.Put<u32>(Driver(i) + 4, 11 + i);
			mem.Put(Driver(i) + 0x34, ranks[i]);
			mem.Put(Driver(i) + 0x3c, 50.4f);
		}
		mem.Put<u32>(Driver(0) + 0x50, 1);
		mem.Put(Driver(0) + 0x18c, 80.0f);
		mem.Put(Driver(0) + 0x190, 45.25f);
		mem.Put<u32>(Driver(0) + 0x194, 1);

		PutCar(mem, 1, 0.25f, 0.5f, 0);
		PutCar(mem, 2, 0.75f, 0.25f, 180);
		mem.Put(LISTS + 3 * 0x48, LIST + 0x100);
		mem.Put<u32>(LISTS + 3 * 0x48 + 8, 2);
		mem.Put(LIST + 0x100, Car(1) + 0xf0);
		mem.Put(LIST + 0x104, Car(2) + 0xf0);
		return mem;
	}

	GuestMemory InFreeRoam()
	{
		GuestMemory mem = InARace();
		mem.Put<u32>(LAST, IN_RACE & ~0x2000000);
		mem.Put<u32>(STATUS + 0xf88, 0);
		mem.Put<u32>(STATUS + 0xf90, 0);
		return mem;
	}

	/// The police is after him, and he has a rate of 2.5.
	GuestMemory WithThePolice(GuestMemory mem)
	{
		mem.Put(LAST, IN_RACE | IN_CHASE);
		mem.Put(Part(0, FAME) + 0x40, 2.5f);
		mem.Put(Part(0, DRIVER) + 0xec, CHASE);
		mem.Put(CHASE + 0x154, 65.5f);
		mem.Put(CHASE + 0x1b0, 38.0f);
		mem.Put(CHASE + 0x1b4, 45.0f);
		mem.Put(CHASE + 0x1c0, 0.25f);
		mem.Put<u32>(CHASE + 0x1f0, 7);
		mem.Put(0x6905f8, MANAGER);
		mem.Put<u32>(MANAGER + 0x80, 5);
		mem.Put<u32>(CHASE + 0x1f4, 3);
		PutCar(mem, 4, 0.6f, 0.6f, 270);
		mem.Put(LISTS + 4 * 0x48, LIST + 0x200);
		mem.Put<u32>(LISTS + 4 * 0x48 + 8, 1);
		mem.Put(LIST + 0x200, Car(4) + 0xf0);
		return mem;
	}

	/// The places that the drivers have to go through, of which the first is the start and the last the finish.
	void PutGates(GuestMemory& mem, u32 count)
	{
		mem.Put(STATUS + 0xfec, GATE_LIST);
		mem.Put(STATUS + 0xff0, GATE_LIST + count * 4);
		for (u32 i = 0; i < count; i++)
		{
			const u32 place = GATES + i * 0x100;
			mem.Put(GATE_LIST + i * 4, place);
			mem.Put(place, place + 0x80);
			mem.Put<u32>(place + 0x80 + 0x10, 0x1000 + i);
			mem.Put(place + 0x44, -1.0f);
			PutPlace(mem, place + 0x5c, place + 0x54, 0.125f * (i + 1), 0.75f);
		}
	}

	/// One value of the race's description.
	void Describe(GuestMemory& mem, u32 number, u32 key, auto value)
	{
		mem.Put(DESCRIPTION, ENTRIES);
		mem.Put<u16>(DESCRIPTION + 4, number + 1);
		mem.Put(ENTRIES + number * 12, key);
		mem.Put(ENTRIES + number * 12 + 4, value);
		mem.Put<u8>(ENTRIES + number * 12 + 11, 0x40);
	}
	constexpr u32 FINISH_KEY = 0xb0a24adc, TIME_KEY = 0x7585f041;

	void AddPlace(GuestMemory& mem, u32 number, u8 kind, const char* sign, float east, float north, u32 colour)
	{
		mem.Put(0x686030, PLACES);
		mem.Put<u32>(PLACES + 0x320, number + 1);
		mem.Put(PLACES + 0x328, PLACE_LIST);
		mem.Put(PLACE_LIST + number * 4, PlaceAt(number));
		mem.Put(PlaceAt(number), kind);
		mem.Put<u8>(PlaceAt(number) + 1, 3);
		mem.Put(PlaceAt(number) + 0x10, WEST + east * SIZE);
		mem.Put(PlaceAt(number) + 0x14, NORTH - (1 - north) * SIZE);
		mem.Put(PlaceAt(number) + 0x20, 0xff000000 | colour);
		mem.Put(PlaceAt(number) + 0x24, NameNumber(sign));
	}
} // namespace

TEST(GamePanels, UndercoverTurnsItsMapWhenThePlayerWantsIt)
{
	constexpr u32 IN_RACES = PROFILE + 0x2aa10 + 0x41, AROUND = PROFILE + 0x2aa10 + 0x42;
	const auto turned = [](GuestMemory mem, u32 option, float bearing) {
		mem.Put<u8>(option, 1);
		PutCar(mem, 0, 0.5f, 0.5f, bearing);
		return mem.Read(GAME)[Turned];
	};
	for (const auto& [mem, own, other] : {std::tuple(InARace(), IN_RACES, AROUND), {InFreeRoam(), AROUND, IN_RACES}})
	{
		EXPECT_EQ(turned(mem, own, 0), 0);
		EXPECT_EQ(turned(mem, own, 90), -900);
		EXPECT_EQ(turned(mem, own, 300), 600);
		EXPECT_EQ(turned(mem, own, 12.5f), -125);
		EXPECT_EQ(turned(mem, other, 90), 0) << "the north stays on top";
	}
	GuestMemory mem = InARace();
	mem.Put<u32>(0x683790, 0);
	EXPECT_EQ(turned(mem, AROUND, 90), -900) << "without a profile, as the game starts";
}

TEST(GamePanels, UndercoverReadsTheCar)
{
	const Frame f = InARace().Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Miles], 1);
	EXPECT_EQ(f[Speed], 111);
	EXPECT_EQ(f[Gear], 3);
	EXPECT_EQ(f[Revs], 5000);
	EXPECT_EQ(f[DialEnd], 8000);
	EXPECT_EQ(f[Nitrous], 500);
	EXPECT_EQ(f[SlowMotion], 750);
	EXPECT_EQ(f[Heat], 0) << "only from the first step on";
	EXPECT_EQ(f[Money], -1);
	EXPECT_EQ(f[Factor], 3) << "one and a half";
	EXPECT_EQ(f[Experience], 386);
	EXPECT_EQ(f[ExperienceCap], 1000);

	GuestMemory mem = InARace();
	mem.Put<u8>(PROFILE + 0x2aa50, 1);
	mem.Put(Car(0) + 0x1810, 0.0f);
	mem.Put(Part(0, FAME) + 0x40, 1.25f);
	EXPECT_EQ(mem.Read(GAME)[Miles], 0);
	EXPECT_EQ(mem.Read(GAME)[Speed], 180);
	EXPECT_EQ(mem.Read(GAME)[Nitrous], -1) << "no bottle";
	EXPECT_EQ(mem.Read(GAME)[Heat], 1250);
}

TEST(GamePanels, UndercoverReadsARace)
{
	const Frame f = InARace().Read(GAME);
	EXPECT_EQ(f[Shown], SHOWS_RANK | SHOWS_LAP | SHOWS_CLOCK);
	EXPECT_EQ(f[Rank], 3);
	EXPECT_EQ(f[Cars], 4);
	EXPECT_EQ(f[Lap], 2);
	EXPECT_EQ(f[Laps], 3);
	EXPECT_EQ(f[LapTime], 65250);
	EXPECT_EQ(f[Covered], -1);
	EXPECT_EQ(f[Chase], 0);

	GuestMemory sprint = InARace(SPRINT);
	sprint.Put<u8>(EVENT + 0x26, 1);
	EXPECT_EQ(sprint.Read(GAME)[Shown], SHOWS_RANK | SHOWS_CLOCK);
	EXPECT_EQ(sprint.Read(GAME)[Covered], 50);
	sprint.Put<u32>(Driver(0), 1);
	sprint.Put(Driver(0) + 0x4c, 18.84f);
	EXPECT_EQ(sprint.Read(GAME)[Covered], 19) << "he has lost the race on the way";
	sprint.Put(Driver(0) + 0x4c, 99.7f);
	EXPECT_EQ(sprint.Read(GAME)[Covered], 100) << "at the finish";
	sprint.Put<u32>(STATUS + 0xf80, 1);
	sprint.Put<u32>(Driver(0) + 0x34, 1);
	EXPECT_EQ(sprint.Read(GAME)[Shown], SHOWS_CLOCK) << "no place when he is alone";
}

TEST(GamePanels, UndercoverTakesOneDriverOutInEachLap)
{
	GuestMemory mem = InARace(KNOCKOUT);
	mem.Put<u8>(EVENT + 0x26, 2);
	EXPECT_EQ(mem.Read(GAME)[Laps], 3) << "one less than there are drivers";
	EXPECT_EQ(mem.Read(GAME)[Lap], 2);
	mem.Put<u32>(Driver(0) + 0x50, 5);
	EXPECT_EQ(mem.Read(GAME)[Lap], 3);
}

TEST(GamePanels, UndercoverCountsDownToTheNextGate)
{
	GuestMemory mem = InARace(TOLLBOOTH);
	mem.Put<u32>(STATUS + 0xf80, 1);
	mem.Put<u32>(STATUS + 0xfd4, 2);
	mem.Put<u32>(Driver(0) + 0x58, 1);
	Describe(mem, 0, TIME_KEY, 90.0f);
	mem.Put(STATUS + 0xf98, 70.0f);
	mem.Put(STATUS + 0xf9c, 10.0f);
	mem.Put<u32>(STATUS + 0xfa0, 1);
	mem.Put(STATUS + 0xfac, 5.0f);
	PutGates(mem, 4);
	mem.Put<u32>(LISTS + 3 * 0x48 + 8, 0);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Shown], SHOWS_CLOCK);
	EXPECT_EQ(f[LapTime], 55000);
	EXPECT_EQ(f[Gate], 1);
	EXPECT_EQ(f[Gates], 3);
	EXPECT_EQ(Marks(f), (std::vector<Mark>{{At(0.375f), At(0.75f), RoadMark::Checkpoint, 0xf29010, -1}})) << "without the start, the one he had and the finish";

	mem.Put<u32>(Driver(0), 1);
	mem.Put(Driver(0) + 0x4c, 42.0f);
	EXPECT_EQ(mem.Read(GAME)[Gate], 1) << "his time is over";
	mem.Put(Driver(0) + 0x4c, 99.7f);
	EXPECT_EQ(mem.Read(GAME)[Gate], 2) << "the finish is the last one";
	mem.Put<u32>(Driver(0), 0);

	mem.Put<u32>(Driver(0) + 0x58, 0);
	EXPECT_EQ(Marks(mem.Read(GAME)).size(), 2u);
	GuestMemory other = mem;
	other.Put<u32>(STATUS + 0xfec, 0);
	EXPECT_TRUE(Marks(other.Read(GAME)).empty());
	other = mem;
	other.Put(EVENT + 0x29, u8(5));
	other.Put<u32>(STATUS + 0x1e10, 3);
	EXPECT_EQ(other.Read(GAME)[Gates], 3);
	EXPECT_TRUE(Marks(other.Read(GAME)).empty()) << "speed traps are on the map by themselves";
}

TEST(GamePanels, UndercoverHasHowFarHeHasComeInATimedCircuit)
{
	GuestMemory mem = InARace(TIMED_CIRCUIT);
	mem.Put<u8>(EVENT + 0x26, 10);
	mem.Put(STATUS + 0x1af0, 13207.0f);
	mem.Put(Driver(0) + 0x3c, 3.0f);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Shown], SHOWS_RANK | SHOWS_LAP | SHOWS_CLOCK);
	EXPECT_EQ(f[Lap], 2);
	EXPECT_EQ(f[Laps], 0) << "the game shows no last one";
	EXPECT_EQ(f[Driven], 1299);
	mem.Put<u8>(PROFILE + 0x2aa50, 1);
	EXPECT_EQ(mem.Read(GAME)[Driven], 396);
	mem.Put(STATUS + 0x1af0, NOT_A_NUMBER);
	EXPECT_EQ(mem.Read(GAME)[Driven], 0);
	EXPECT_EQ(InARace().Read(GAME)[Driven], 0);
}

TEST(GamePanels, UndercoverShowsOnlyWhatTheGameDoesInAMission)
{
	GuestMemory mem = InARace(JOB);
	mem.Put(STATUS + 0x2174, 50.0f);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Money], 50) << "what the police would get for him";
	EXPECT_EQ(f[Covered], -1);
	EXPECT_EQ(f[Shown], SHOWS_CLOCK) << "and no place and no laps";
	EXPECT_EQ(InARace(OUTRUN).Read(GAME)[Covered], -1);

	EXPECT_EQ(InARace(GETAWAY).Read(GAME)[Shown], SHOWS_CLOCK);
	EXPECT_EQ(InARace(WANTED).Read(GAME)[Shown], 0) << "its time is that of the chase";
	EXPECT_GT(InARace(WANTED + 2).Read(GAME)[Nearby], 0);
	EXPECT_EQ(InARace(WANTED + 3).Read(GAME)[Nearby], 0) << "nothing is known of such a race";

	// A pursuit tag has a limit that is not for the clock.
	for (const u8 kind : {PURSUIT_TAG, OUTRUN})
	{
		mem = InARace(kind);
		Describe(mem, 0, TIME_KEY, 90.0f);
		EXPECT_EQ(mem.Read(GAME)[LapTime], kind == PURSUIT_TAG ? 65250 : 90000);
	}
}

TEST(GamePanels, UndercoverHasThePolice)
{
	GuestMemory mem = WithThePolice(InFreeRoam());
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Shown], 0);
	EXPECT_EQ(f[Heat], 2500);
	EXPECT_EQ(f[Chase], ROAD_CHASE);
	EXPECT_EQ(f[ChaseTime], 65500);
	EXPECT_EQ(f[Police], 5) << "those near him";
	EXPECT_EQ(f[Wrecked], 3);
	EXPECT_EQ(f[Caught], 250);
	EXPECT_EQ(f[Backup], 0);
	EXPECT_EQ(Marks(f), (std::vector<Mark>{{At(0.6f), At(0.6f), RoadMark::Police, 0xffffff, 270}}));

	GuestMemory quiet = mem;
	quiet.Put(LAST, IN_RACE);
	EXPECT_EQ(quiet.Read(GAME)[Police], 0) << "they are not after him";

	mem.Put(Part(0, FAME) + 0x40, 0.75f);
	mem.Put(CHASE + 0x2c0, 12.5f);
	mem.Put(CHASE + 0x184, 2.5f);
	EXPECT_EQ(mem.Read(GAME)[Heat], 750) << "in a chase also the first step";
	EXPECT_EQ(mem.Read(GAME)[Backup], 12500);
	EXPECT_EQ(mem.Read(GAME)[Caught], 625) << "they need five seconds";
	mem.Put(CHASE + 0x184, 0.0f);
	mem.Put(CHASE + 0x1c0, -1.0f);
	EXPECT_EQ(mem.Read(GAME)[Chase], ROAD_COOLDOWN);
	EXPECT_EQ(mem.Read(GAME)[Hidden], 0);
	mem.Put(CHASE + 0x1b0, 9.5f);
	EXPECT_EQ(mem.Read(GAME)[Hidden], 750);
	mem.Put(CHASE + 0x1c0, 0.0f);
	mem.Put(CHASE + 0x1ac, 0.1f);
	EXPECT_EQ(mem.Read(GAME)[Chase], ROAD_COOLDOWN);

	mem = WithThePolice(InARace(PURSUIT_TAG));
	mem.Put(CHASE + 0x1c0, 0.0f);
	mem.Put(CHASE + 0x184, 1.5f);
	EXPECT_EQ(mem.Read(GAME)[Caught], 500) << "or three, in a pursuit tag";

	mem.Put(0x6905f8, 0);
	EXPECT_EQ(mem.Read(GAME)[Police], 7) << "without it all of them";
	EXPECT_EQ(WithThePolice(InARace(GETAWAY)).Read(GAME)[Chase], 0) << "the gauge has something else there";
	mem.Put(LAST, IN_RACE);
	EXPECT_EQ(mem.Read(GAME)[Chase], 0) << "the game shows no chase";
	EXPECT_TRUE(std::ranges::none_of(Marks(mem.Read(GAME)), [](const Mark& mark) { return mark.kind == RoadMark::Police; }));
}

TEST(GamePanels, UndercoverMarksTheOtherCars)
{
	GuestMemory mem = InARace();
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Scene], 1);
	EXPECT_NEAR(f[East], 0, 4);
	EXPECT_NEAR(f[North], 0, 4);
	EXPECT_EQ(f[Facing], 90);
	EXPECT_EQ(Marks(f), (std::vector<Mark>{{At(0.25f), At(0.5f), RoadMark::Rival, 0xff013d, 0}, {At(0.75f), At(0.25f), RoadMark::Rival, 0xcdfb00, 180}}));

	mem.Put(LISTS + 11 * 0x48, LIST + 0x300);
	mem.Put<u32>(LISTS + 11 * 0x48 + 8, 1);
	mem.Put(LIST + 0x300, Car(2) + 0xf0);
	mem.Put<u32>(LISTS + 3 * 0x48 + 8, 0);
	EXPECT_EQ(Marks(mem.Read(GAME)), (std::vector<Mark>{{At(0.75f), At(0.25f), RoadMark::Roadblock, 0xffffff, 180}}));
	mem.Put<u32>(LISTS + 11 * 0x48 + 8, 0);
	mem.Put<u32>(LISTS + 3 * 0x48 + 8, 2);
	mem.Put<u32>(STATUS + 0xf88, 0);
	EXPECT_TRUE(Marks(mem.Read(GAME)).empty()) << "no rivals without a race";
}

TEST(GamePanels, UndercoverPaintsItsMapAgain)
{
	const GuestMemory good = InARace();
	const s32 before = good.Read(GAME)[Painted];
	EXPECT_NE(before, 0);
	GuestMemory other = good;
	other.Put(RACE + 4, DESCRIPTION - 0x20);
	EXPECT_NE(other.Read(GAME)[Painted], before) << "another course";
	EXPECT_NE(WithThePolice(good).Read(GAME)[Painted], before) << "with the places against the police";
	PutCar(other, 0, 2, 0.5f, 0);
	EXPECT_EQ(other.Read(GAME)[Painted], 0) << "beside the map";
	EXPECT_EQ(other.Read(GAME)[Scene], 0);
	EXPECT_EQ(other.Read(GAME)[Valid], 1);
}

TEST(GamePanels, UndercoverRejects)
{
	const GuestMemory good = InARace();
	ASSERT_EQ(good.Read(GAME)[Valid], 1);
	const auto rejects = [&](u32 address, auto value, const char* what) {
		GuestMemory mem = good;
		mem.Put(address, value);
		EXPECT_EQ(mem.Read(GAME)[Valid], 0) << what;
	};
	rejects(LAST, IN_RACE & ~DRIVES, "a film or a menu");
	rejects(PLAYERS, u32(0), "no list of players");
	rejects(PLAYERS + 8, u32(2), "two players");
	rejects(OWNER + 4, u32(0x5eb9a4), "another kind of player");
	rejects(OWNER + 0x4c, u32(0), "no display");
	rejects(DISPLAY + 0x14, u32(0x5c97cc), "another kind of display");
	rejects(OWNER - 0x10, u32(MEMORY_SIZE), "a car beyond the memory");
	rejects(Car(0) + 0x300, u32(1), "a car without a body");
	rejects(Car(0) + 0x308, u32(1), "without an engine");
	rejects(Car(0) + 0x310, u32(1), "without gears");
	rejects(Part(0, ENGINE) + 0x124, u32(0), "without its limits");
	rejects(Part(0, ENGINE) + 0x150, NOT_A_NUMBER, "a wild number of revs");
	rejects(Part(0, BODY) + 0xa8, 1000.0f, "a wild speed");
	rejects(Part(0, GEARS) + 0x74, 12, "a wild gear");
}

TEST(GamePanels, UndercoverDrivesOnWithoutAMapOrARace)
{
	const GuestMemory good = InARace();
	const auto without = [&](u32 address, auto value) {
		GuestMemory mem = good;
		mem.Put(address, value);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Speed], 111);
		return f;
	};
	EXPECT_EQ(without(0x685e70, u32(0))[Shown], 0);
	EXPECT_EQ(without(EVENT + 0x29, u8(26))[Shown], 0);
	EXPECT_EQ(without(Driver(0) + 4, u32(99))[Shown], 0);
	EXPECT_EQ(without(Driver(0) + 0x34, u32(5))[Shown], SHOWS_LAP | SHOWS_CLOCK);
	EXPECT_EQ(without(Driver(0) + 0x34, u32(0))[Shown], SHOWS_LAP | SHOWS_CLOCK);
	EXPECT_EQ(without(Car(0) + 0x8c, u32(0))[Scene], 0);
	EXPECT_EQ(without(STATUS + 0x2174, NOT_A_NUMBER)[Money], -1);
	EXPECT_EQ(without(Car(0) + 0x320, u32(1))[Heat], 0);
	EXPECT_EQ(without(Part(0, FAME) + 0x40, NOT_A_NUMBER)[Heat], 0);
	EXPECT_EQ(without(0x683790, u32(0))[Miles], 1);
	EXPECT_EQ(without(0x6862b0, u32(0))[Factor], 0);
	EXPECT_EQ(without(LAST, IN_RACE & ~0x8000)[Factor], 0);
	EXPECT_EQ(without(SKILL + 8, -1)[Experience], 0);
	EXPECT_EQ(without(SKILL + 8, 99)[Factor], 0);
	EXPECT_EQ(without(SKILL + 4, 1001)[Factor], 0);
	EXPECT_EQ(without(SKILL + 4, -1)[Experience], 0);
}

// ---- The game's own gauges --------------------------------------------------------------------------------------------------

namespace
{
	constexpr u32 WITH_ALL = IN_RACE | IN_CHASE;

	/// The places of the gauges that are hidden with these items on the page, and 0 for the heat.
	std::vector<u32> Gone(GuestMemory mem, u32 items)
	{
		OwnDisplay display;
		display.Update(GAME, mem.Bytes(), items, false);
		std::vector<u32> places;
		u32 heat;
		std::memcpy(&heat, &mem.Bytes()[HEAT_GAUGE + 0x10], sizeof(heat));
		if (heat == 1)
			places.push_back(0);
		else
			EXPECT_EQ(heat, 0x4000u);
		for (const auto& [place, functions, bits] : GAUGE_LIST)
		{
			// The gauge for a chase goes on, and only its pictures leave.
			const bool chase = place == 0x264;
			u32 now;
			std::memcpy(&now, &mem.Bytes()[chase ? CHASE_GROUP + 0x1c : Gauge(place) + 0x10], sizeof(now));
			if (now == (chase ? 0x42000000 : bits))
				continue;
			EXPECT_EQ(now, chase ? 0x42000001u : 1u);
			places.push_back(place);
		}
		return places;
	}
	const std::vector<u32> ALL_PLACES = {0, 0x238, 0x244, 0x248, 0x24c, 0x260, 0x264, 0x278};
} // namespace

TEST(GamePanels, UndercoversGaugesGoWithTheirItems)
{
	GuestMemory mem = InARace();
	mem.Put(LAST, WITH_ALL);
	using Places = std::vector<u32>;
	EXPECT_EQ(Gone(mem, ~Bit(Item::Other)), ALL_PLACES);
	EXPECT_EQ(Gone(mem, Bit(Item::Speed)), (Places{0x238, 0x244, 0x248}));
	EXPECT_EQ(Gone(mem, Bit(Item::Rank) | Bit(Item::Lap) | Bit(Item::Times)), Places{0x260});
	EXPECT_EQ(Gone(mem, Bit(Item::Rank) | Bit(Item::Lap)), Places{}) << "the time is with them";
	EXPECT_EQ(Gone(mem, Bit(Item::Wanted)), Places{0x264});
	EXPECT_EQ(Gone(mem, Bit(Item::Map)), Places{0x278});
	EXPECT_EQ(Gone(mem, Bit(Item::Heat)), Places{0});
	EXPECT_EQ(Gone(mem, Bit(Item::Map) | Bit(Item::Wanted)), (Places{0x24c, 0x264, 0x278}));
}

TEST(GamePanels, UndercoverTellsWhatHeHasDoneWell)
{
	// The message is a group with an action and a text of its own.
	constexpr u32 GROUP = MESSAGE, ACTION = MESSAGE + 0x100, TEXT = MESSAGE + 0x200, LETTERS = MESSAGE + 0x300, SHOW = 0x1ca7c0, INIT = 0x1744b3;
	const auto with = [](std::u16string_view text) {
		GuestMemory mem = InARace();
		mem.Put(Gauge(0x284) + 0x50, GROUP);
		mem.Put(GROUP + 0x58, ACTION);
		mem.Put(GROUP + 0x64, TEXT);
		mem.Put(ACTION + 0x30, SHOW);
		mem.Put(TEXT + 0x68, LETTERS);
		for (u32 i = 0; i < text.size(); i++)
			mem.Put<u16>(LETTERS + i * 2, text[i]);
		return mem;
	};
	const auto read = [](const GuestMemory& mem) {
		const Frame f = mem.Read(GAME);
		std::string text;
		for (s32 row = 0; row < f[Board]; row++)
		{
			for (u32 c = 0; c < BOARD_NAME; c++)
			{
				if (const char letter = static_cast<char>(f[Points + BOARD_AT + row * BOARD_SIZE + c / 4] >> c % 4 * 8))
					text += letter;
			}
		}
		return text;
	};
	EXPECT_EQ(read(InARace()), "");
	const GuestMemory mem = with(u"Close Call \n+86 SP");
	EXPECT_EQ(read(mem), "Close Call +86 SP");
	EXPECT_EQ(mem.Read(GAME)[Board], 2);
	EXPECT_EQ(with(u"Air \n+104 SP").Read(GAME)[Board], 1);
	EXPECT_EQ(read(with(std::u16string(400, u'x'))), std::string(48, 'x'));
	EXPECT_EQ(read(with(std::u16string(400, u'\n'))), "");
	EXPECT_EQ(read(with(u"One\u00b0two")), "One");
	const auto changed = [&](u32 address, u32 value) {
		GuestMemory other = mem;
		other.Put(address, value);
		return read(other);
	};
	EXPECT_EQ(changed(ACTION + 0x30, INIT), "") << "the text stays when the message is over";
	EXPECT_EQ(changed(LAST, IN_RACE & ~0x8000), "");
	EXPECT_EQ(changed(Gauge(0x284) + 0x20, 0x5c94dc), "") << "another gauge";
	for (const u32 pointer : {DISPLAY + 0x284, Gauge(0x284) + 0x50, GROUP + 0x58, GROUP + 0x64, TEXT + 0x68})
	{
		EXPECT_EQ(changed(pointer, 0), "");
		EXPECT_EQ(changed(pointer, 0xaaaaaaaa), "");
	}
}

TEST(GamePanels, UndercoversMissionsKeepTheirOwnGauges)
{
	const std::vector<u32> with_mission = {0, 0x238, 0x244, 0x248, 0x24c, 0x264, 0x278};
	const auto gone = [](u8 kind, u32 mission = 0) {
		GuestMemory mem = InARace(kind);
		mem.Put(LAST, WITH_ALL);
		mem.Put(EVENT + 0x14, mission);
		return Gone(mem, ~Bit(Item::Other));
	};
	for (const u8 kind : {SPRINT, CIRCUIT, KNOCKOUT, TOLLBOOTH, u8(5), JOB, TIMED_CIRCUIT})
		EXPECT_EQ(gone(kind, 0x607f2579), ALL_PLACES) << int(kind);
	for (const u8 kind : {u8(2), u8(8), PURSUIT_TAG, PURSUIT_KNOCKOUT, OUTRUN, u8(25)})
		EXPECT_EQ(gone(kind), with_mission) << int(kind);
	EXPECT_EQ(gone(26), with_mission) << "nothing is known of such a race";
	EXPECT_EQ(gone(GETAWAY), (std::vector<u32>{0, 0x238, 0x244, 0x248, 0x24c, 0x278}));
	for (const u32 mission : {0x07bbf3a6u, 0x1218f44fu, 0x3177408au})
		EXPECT_EQ(gone(JOB, mission), with_mission);
	EXPECT_EQ(Gone(InFreeRoam(), ~Bit(Item::Other)), ALL_PLACES);
}

TEST(GamePanels, UndercoversGaugesComeBack)
{
	GuestMemory mem = InARace();
	mem.Put(LAST, WITH_ALL);
	const std::vector<u8> before = mem.Bytes();
	const Frame frame = mem.Read(GAME);
	OwnDisplay display;
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), ~Bit(Item::Other), false));
	EXPECT_NE(mem.Bytes(), before);
	EXPECT_EQ(mem.Read(GAME), frame) << "the page goes on, also before the game has told its gauges";
	const GuestMemory saved = mem;
	mem.Put(LAST, WITH_ALL); // as the game does after it has told its gauges
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), ~Bit(Item::Other), false)) << "once is enough";

	// A race that begins gives a gauge back that the page does not have there.
	mem.Put(EVENT + 0x29, OUTRUN);
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), ~Bit(Item::Other), false));
	u32 bits;
	std::memcpy(&bits, &mem.Bytes()[Gauge(0x260) + 0x10], sizeof(bits));
	EXPECT_EQ(bits, 0x2000000u);
	mem.Put(EVENT + 0x29, CIRCUIT);
	mem.Put(LAST, WITH_ALL);

	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), 0, false));
	mem.Put(LAST, WITH_ALL);
	EXPECT_EQ(mem.Bytes(), before);

	mem = saved;
	OwnDisplay after = AfterLoading();
	EXPECT_TRUE(after.Update(GAME, mem.Bytes(), 0, false)) << "in a state that was saved without them";
	mem.Put(LAST, WITH_ALL);
	EXPECT_EQ(mem.Bytes(), before);
}

TEST(GamePanels, UndercoversGaugesStayWhereTheyAreNotKnown)
{
	GuestMemory good = InARace();
	good.Put(LAST, WITH_ALL);
	const auto untouched = [&](u32 address, auto value, const char* what) {
		GuestMemory mem = good;
		mem.Put(address, value);
		const std::vector<u8> before = mem.Bytes();
		OwnDisplay display;
		EXPECT_FALSE(display.Update(GAME, mem.Bytes(), ~0u, false)) << what;
		EXPECT_EQ(mem.Bytes(), before) << what;
	};
	untouched(Gauge(0x260) + 0x10, u32(0x18), "a gauge with other bits");
	untouched(Gauge(0x238) + 0x14, u32(1), "or with more of them");
	untouched(Gauge(0x260) + 0x20, u32(0x5c9728), "or another gauge in its place");
	untouched(CHASE_GROUP + 0x10, u32(0x1234), "no pictures for a chase");
	untouched(PLAYERS + 8, u32(2), "two players");
	untouched(0x6849a8, u32(0), "no heat");
	std::vector<u32> proofs = {HEAT_GAUGE + 0x20};
	for (const auto& gauge : GAUGE_LIST)
		proofs.push_back(gauge.place == 0x264 ? CHASE_GROUP + 0x10 : Gauge(gauge.place) + 0x20);
	ExpectNothingIsWrittenTo(GAME, good.Bytes(), PLAYERS, proofs);
}

// ---- Pictures ---------------------------------------------------------------------------------------------------------------

namespace
{
	std::map<std::string, Picture> Pictures(const GuestMemory& mem) { return PicturesOf(GAME, mem); }
	using Rows = std::vector<std::array<float, 4>>;
	float InMap(float part) { return static_cast<float>(At(part)); }
} // namespace

TEST(GamePanelArt, HasTheCourseOfAnUndercoverRace)
{
	GuestMemory mem = InARace(SPRINT);
	mem.Put<u32>(0x6cf888, ROADS);
	mem.Put<u32>(0x6cf884, ROAD_POINTS);
	mem.Put<u32>(0x6d186c, 3);
	PutPlace(mem, ROAD_POINTS + 8, ROAD_POINTS, 0.1f, 0.2f);
	PutPlace(mem, ROAD_POINTS + 32 + 8, ROAD_POINTS + 32, 0.3f, 0.2f);
	for (const auto& [road, flags] : std::initializer_list<std::pair<u32, u16>>{{0, 0x8001}, {1, 0x0001}, {2, 0x8080}})
	{
		mem.Put<u16>(ROADS + road * 22 + 2, 1);
		mem.Put(ROADS + road * 22 + 10, flags);
	}
	PutGates(mem, 4);
	Describe(mem, 0, FINISH_KEY, u32(0x1003));
	const auto course = [](const GuestMemory& from) { return Numbers(Pictures(from).at("course")); };
	const std::array<float, 4> road = {InMap(0.1f), InMap(0.2f), InMap(0.3f), InMap(0.2f)};
	EXPECT_EQ(course(mem), (Rows{{InMap(0.5f), InMap(0.75f), 0, 1}, road}));

	for (const u8 kind : {u8(5), u8(15)})
	{
		mem.Put(EVENT + 0x29, kind);
		EXPECT_EQ(course(mem).size(), 2u);
	}
	for (const u8 kind : {JOB, OUTRUN})
	{
		mem.Put(EVENT + 0x29, kind);
		EXPECT_EQ(course(mem), (Rows{{0, 0, -1, 0}})) << "a mission says where to go in its own way";
	}
	mem.Put(EVENT + 0x29, SPRINT);
	const auto without_finish = [&](u32 address, auto value) {
		GuestMemory other = mem;
		other.Put(address, value);
		EXPECT_EQ(course(other), (Rows{{0, 0, -1, 0}, road}));
	};
	without_finish(ENTRIES, u32(0));
	without_finish(ENTRIES + 4, u32(0x5678));
	without_finish(STATUS + 0xff0, GATE_LIST + 12);
	without_finish(GATES + 0x300 + 0x5c, NOT_A_NUMBER);
	{
		// The course turns off at its third point, and the road straight on from there has the mark as well.
		GuestMemory turns = mem;
		turns.Put<u32>(0x6d186c, 5);
		const std::array<std::pair<float, float>, 4> places = {{{0.4f, 0.3f}, {0.4f, 0.4f}, {0.5f, 0.4f}, {0.5f, 0.2f}}};
		for (u32 i = 0; i < places.size(); i++)
			PutPlace(turns, ROAD_POINTS + (i + 2) * 32 + 8, ROAD_POINTS + (i + 2) * 32, places[i].first, places[i].second);
		const auto connect = [&](u32 number, u16 from, u16 to) {
			turns.Put<u16>(ROADS + number * 22, from);
			turns.Put<u16>(ROADS + number * 22 + 2, to);
			turns.Put<u16>(ROADS + number * 22 + 10, 0x8000);
		};
		connect(1, 1, 2);
		connect(2, 2, 3);
		connect(3, 3, 4);
		connect(4, 2, 5);
		const auto to = [](float east, float north, float to_east, float to_north) {
			return std::array<float, 4>{InMap(east), InMap(north), InMap(to_east), InMap(to_north)};
		};
		Rows want = course(mem);
		want.insert(want.end(), {to(0.3f, 0.2f, 0.4f, 0.3f), to(0.4f, 0.3f, 0.4f, 0.4f), to(0.4f, 0.4f, 0.5f, 0.4f)});
		EXPECT_EQ(course(turns), want);
		connect(4, 5, 2);
		EXPECT_EQ(course(turns), want) << "the other way round";
		// At the second point only one goes on, and the first road could be either of the others.
		connect(4, 1, 5);
		want.push_back(to(0.3f, 0.2f, 0.5f, 0.2f));
		EXPECT_EQ(course(turns), want);
	}
	PutCar(mem, 0, 2, 0.5f, 0);
	EXPECT_FALSE(Pictures(mem).contains("course")) << "he is beside the map";
	EXPECT_FALSE(Pictures(mem).contains("places"));
}

TEST(GamePanelArt, HasTheMarksOnUndercoversMap)
{
	GuestMemory mem = InFreeRoam();
	AddPlace(mem, 0, 1, "MINIMAP_ICON_EVENT", 0.1f, 0.1f, 0xfccd1a);
	AddPlace(mem, 1, 17, "SAFEHOUSE_ICON", 0.5f, 0.75f, 0x66ba44);
	AddPlace(mem, 2, 26, "MINIMAP_ICON_CHECKPOINT", 0.5f, 0.75f, 0xf29010);
	AddPlace(mem, 3, 20, "MINIMAP_ICON_HIDING_SPOT", 0.25f, 0.25f, 0xc8ebff);
	AddPlace(mem, 4, 21, "MINIMAP_ICON_PURSUIT_BREAKER", 0.75f, 0.25f, 0xff795f);
	AddPlace(mem, 5, 1, "MINIMAP_ICON_EVENT", 0.3f, 0.3f, 0xfccd1a);
	mem.Put<u8>(PlaceAt(5) + 1, 0); // that he has not found yet
	Rows places = {{0, 0, -1, 0}, {InMap(0.1f), InMap(0.1f), 1, 0xfccd1a}, {InMap(0.5f), InMap(0.75f), 7, 0x66ba44}};
	EXPECT_EQ(Numbers(Pictures(mem).at("places")), places);
	places.push_back({InMap(0.25f), InMap(0.25f), 13, 0xc8ebff});
	places.push_back({InMap(0.75f), InMap(0.25f), 12, 0xff795f});
	EXPECT_EQ(Numbers(Pictures(WithThePolice(mem)).at("places")), places) << "what is of use against the police only with them";
}

TEST(GamePanelArt, HasTheSignsAndLettersOfUndercover)
{
	struct Sign
	{
		u32 description;
		const char* name;
	};
	constexpr Sign signs[] = {{0xb47fbc, "MINIMAP_ICON_CAR"}, {0xb48238, "MINIMAP_ICON_EVENT"}, {0xb47a30, "MINIMAP_ICON_EVENT_OWNED"},
		{0xb47600, "MINIMAP_ICON_EVENT_BOSSRACE"}, {0xb46e68, "MINIMAP_ICON_EVENT_BOSSRACE_OWNED"}, {0xb4892c, "MINIMAP_ICON_EVENT_RACEWAR"},
		{0xb46484, "MINIMAP_ICON_EVENT_RACEWAR_OWNED"}, {0x957118, "SAFEHOUSE_ICON"}, {0xb46fb4, "MINIMAP_ICON_CHECKPOINT"},
		{0xb45abc, "MINIMAP_ICON_FINISHLINE"}, {0xb4597c, "MINIMAP_ICON_ROADBLOCK"}, {0xb47e70, "MINIMAP_ICON_SPEEDTRAP"},
		{0xb47aa4, "MINIMAP_ICON_PURSUIT_BREAKER"}, {0xb48bc0, "MINIMAP_ICON_HIDING_SPOT"}, {0xb48514, "HEAT_ICON"}, {0xb47b88, "TIMER_ICON"},
		{0x9950e4, "COPS_INVOLVED"}, {0x995860, "COPS_DESTROYED"}};
	constexpr u32 PIXELS = 0xc00000, PALETTE = 0xc10000;
	GSLocalMemory gs;
	GuestMemory mem;
	for (const auto& [description, name] : signs)
	{
		mem.Put<u32>(description + 0x1c, 32 << 16 | 32);
		mem.Put<u8>(description + 0x22, 4);
		mem.Put(description + 0x44, PIXELS);
		mem.Put(description + 0x48, PALETTE);
		PutText(mem, description + 0x4d, name);
	}
	const std::vector<u8> square = UploadPixels(gs, 32, 32, 4, [](int x, int y, int) { return x >= 12 && x < 20 && y >= 12 && y < 20 ? 2 : 0; });
	std::ranges::copy(square, mem.Bytes().begin() + PIXELS);
	mem.Put<u32>(PALETTE + 8, 0x80ffffff);
	const auto sheet = Pictures(mem);
	ASSERT_TRUE(sheet.contains("signs"));
	EXPECT_EQ(sheet.at("signs").height, 5 * 96) << "18 signs and their shapes, eight in a row";

	constexpr u32 LIST_HEAD = 0x900000, FONT = 0x901000, NAME = 0x902000, TABLE_OF_FONT = 0x903000, TEXTURE = 0x908000;
	constexpr u32 GLYPHS = 0x910000, COLOURS = 0x930000;
	mem = GuestMemory();
	mem.Put(0x65099c, LIST_HEAD);
	mem.Put(LIST_HEAD + 0x50, FONT);
	mem.Put<u32>(FONT, LIST_HEAD + 0x50);
	mem.Put(FONT + 12, TEXTURE);
	mem.Put(FONT + 16, TABLE_OF_FONT);
	mem.Put(FONT + 0x1c, NAME);
	PutText(mem, NAME, "font_nfs_title");
	PutText(mem, TABLE_OF_FONT, "FntF");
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
	mem.Put(TEXTURE + 0x50, GLYPHS);
	mem.Put(TEXTURE + 0x54, COLOURS);
	mem.Put<u32>(COLOURS + 15 * 4, 0x80ffffff);
	EXPECT_TRUE(Pictures(mem).contains("titles"));
	EXPECT_FALSE(Pictures(mem).contains("letters"));
	PutText(mem, NAME, "font_nfs_body");
	EXPECT_TRUE(Pictures(mem).contains("letters"));
}

TEST(GamePanelArt, DrawsUndercoversMapFromItsDisc)
{
	const std::string name = "TRACKS\\L2RA\\MINI_MAP.BIN";
	std::map<std::string, std::vector<u8>> pieces;
	GSLocalMemory gs;
	const std::vector<u8> grey(256 * 256 / 2, 0x11), striped = UploadPixels(gs, 256, 256, 4, [](int x, int, int) { return 1 + (x & 1); });
	for (int i = 0; i < 15 * 16; i++)
	{
		// Only the first piece is not of one colour.
		std::vector<u8> piece = i == 0 ? striped : grey;
		piece.resize(piece.size() + 64);
		const u32 colours[] = {0, 0x80818181, 0x80fc0004};
		std::memcpy(&piece[256 * 256 / 2], colours, sizeof(colours));
		pieces["MINI_MAP_CHOP" + std::to_string(i)] = piece;
	}
	Disc disc = WithFiles({{name, TexturePack(pieces)}});
	Collector out;
	EXPECT_TRUE(PublishDisc(GAME, disc.Reader(), out.Sink(), 1));
	ASSERT_EQ(out.pictures.size(), 1u);
	const Picture& city = out.pictures[0];
	EXPECT_EQ(city.name, "city");
	ASSERT_EQ(city.width, 2048);
	ASSERT_EQ(city.height, 2048);
	const auto at = [&](int x, int y) { return city.pixels[y * 2048 + x]; };
	EXPECT_EQ(at(20, 185), 0xff080f16) << "the page's ground above the map";
	EXPECT_EQ(at(20, 186), 0xff4240be) << "between the two colours of a pair";
	EXPECT_EQ(at(127, 313), 0xff4240be);
	EXPECT_EQ(at(128, 186), 0xff808080) << "the next piece";
	EXPECT_EQ(at(2047, 2047), 0xff808080);

	Collector none;
	EXPECT_FALSE(PublishDisc(GAME, disc.Reader(), none.Sink(), 0));
	EXPECT_FALSE(PublishDisc(GAME, disc.Reader(), none.Sink(), 2));
	pieces.erase("MINI_MAP_CHOP77");
	EXPECT_FALSE(PublishDisc(GAME, WithFiles({{name, TexturePack(pieces)}}).Reader(), none.Sink(), 1)) << "a part is missing";
	EXPECT_FALSE(PublishDisc(GAME, WithFiles({{"OTHER.BIN", TexturePack(pieces)}}).Reader(), none.Sink(), 1));
	EXPECT_TRUE(none.pictures.empty());
}
