// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The panel of the first Need for Speed: Underground.

#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"
#include "GamePanels/NeedForSpeed.h"

#include <cmath>
#include <map>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::Underground;
	constexpr u32 CAR = 0x810000, MODEL = 0x811000, DRIVER = 0x812000, BODY = 0x813000, ENGINE = 0x814000, RIVAL = 0x820000;
	constexpr u32 DISPLAY = 0x840000, GAUGES = 0x850000, STATE = 0x860000, CARS = 0x861000, TRACK = 0x862000, COURSE = 0x870000;
	constexpr u32 RACE = 0x890000, RACERS = 0x891000, DRIFTERS = 0x893000, SMALL_MAP = 0x894000, DRIFT = 0x895000;
	constexpr u32 CAMERAS = 0x4d9ca4, CAMERA = 0x897000, FOLLOWED = 0x898000; // the list of them for the first view
	constexpr u32 WANTED = PLAYER + 0x4c0, SETTINGS = 0x46fac0, NOW = 400000;

	constexpr u32 Gauge(u32 place) { return GAUGES + place * 0x20; }
	constexpr u32 Racer(u32 number) { return RACERS + number * 0x200; }

	void PutText(GuestMemory& mem, u32 address, const char* text) { std::strcpy(reinterpret_cast<char*>(&mem.Bytes()[address]), text); }

	/// A place on the made-up map, which is 1000 m wide, as the frame has it.
	s32 At(float metres) { return static_cast<s32>(std::lround((metres / 1000 - 0.5f) * ROAD_MAP)); }

	/// One of the four cars. The player is number 1.
	u32 Car(u32 number) { return number == 1 ? CAR : RIVAL + number * 0x1000; }

	/// Second of four in the second of three laps, at (600, 300) of a map that starts at (0, 1000), facing north.
	GuestMemory InARace()
	{
		GuestMemory mem;
		mem.Put(0x500598, PLAYER);
		mem.Put<u32>(0x5005a8, 1);
		mem.Put(0x500418, STATE);
		mem.Put<u32>(STATE, 4);
		mem.Put(0x500698, RACE);
		mem.Put(0x5003d8, CARS);
		mem.Put(0x500704, TRACK);
		mem.Put(0x5043a0, NOW);
		mem.Put<u32>(SETTINGS, 1003);
		mem.Put<u32>(SETTINGS + 0x30, 3);
		mem.Put<u8>(SETTINGS + 0x11d, 1);

		mem.Put(PLAYER + 4, CAR);
		mem.Put(PLAYER + 0x54c, SMALL_MAP);
		mem.Put(PLAYER + 0x9a4, DISPLAY);
		mem.Put(CAR + 0x18, PLAYER);
		mem.Put(CAR + 0x20, MODEL);
		mem.Put(MODEL + 0x1f4, 7000.0f);
		mem.Put(MODEL + 0x1f8, 7600.0f);
		mem.Put(CAR + 0x60, 600.0f);
		mem.Put(CAR + 0x64, 300.0f);
		mem.Put<u16>(CAR + 0x3b4, 0x4000);
		mem.Put(CAR + 0x3d4, 30.0f);
		mem.Put<u32>(CAR + 0x3d8, 4);
		mem.Put(CAR + 0x3e0, 5000.0f);
		mem.Put<u32>(CAR + 0x3f0, 4000);
		mem.Put<u32>(CAR + 0x3f8, 1000);

		mem.Put<u32>(RACE, 4);
		mem.Put<u32>(RACE + 0x24, 4);
		mem.Put<u32>(RACE + 0x540, 3);
		mem.Put(RACE + 0x564, 500.0f); // the start
		mem.Put(RACE + 0x568, 250.0f);
		mem.Put(RACE + 0x574, COURSE);
		mem.Put<u8>(RACE + 0x54e, 1);
		mem.Put<u8>(RACE + 0x54f, 2);
		// Usually 80 s for a lap, and each part of it at the same speed.
		mem.Put(COURSE, 80.0f);
		for (u32 i = 0; i < 256; i++)
		{
			mem.Put(COURSE + 4 + i * 8, 1 / 80.0f);
			mem.Put(COURSE + 8 + i * 8, i * 80 / 256.0f);
		}
		const char* const names[] = {"Scott", "Player", "Someone", "A name of more than sixteen"};
		for (u32 i = 0; i < 4; i++)
		{
			const u32 driver = DRIVER + i * 0x800;
			mem.Put(RACE + 0x530 + i * 4, Racer(i));
			mem.Put(Racer(i), Car(i));
			mem.Put(Racer(i) + 0x20, 1.5f - i * 0.0125f); // 1 s behind the one before
			mem.Put(Car(i) + 0x14, driver);
			mem.Put(Car(i) + 0x1c, Racer(i));
			mem.Put<u16>(Car(i) + 10, 20 + i);
			PutText(mem, driver + 0x73c, names[i]);
		}
		mem.Put<u8>(Racer(1) + 9, 1);
		mem.Put<u8>(Racer(1) + 10, 2);
		mem.Put<u32>(Racer(1) + 0x28, NOW - 4 * 12345);
		mem.Put<u32>(Racer(1) + 0x68, 4 * 65432);

		// One player, then two rivals that the game marks and one that it does not.
		const u32 cars[] = {CAR, Car(0), Car(2), Car(3)};
		mem.Put<u32>(CARS + 0x1c, 1);
		mem.Put<u32>(CARS + 0x20, 4);
		mem.Put<u32>(CARS + 0x24, 4);
		for (u32 i = 0; i < 4; i++)
			mem.Put(CARS + 0x28 + i * 4, cars[i]);
		mem.Put(Car(0) + 0x60, 700.0f);
		mem.Put(Car(0) + 0x64, 400.0f);
		mem.Put(Car(2) + 0x60, 550.0f);
		mem.Put(Car(2) + 0x64, 400.0f);
		for (const u32 car : {CAR, Car(0), Car(2)})
		{
			mem.Put<u8>(car + 0x4d0, 1);
			mem.Put<u32>(car + 0x8bc, 1);
		}

		PutText(mem, TRACK, "XY12 - A Street");
		mem.Put<u16>(TRACK + 0x6c, 1003);
		mem.Put(TRACK + 0x8c, 0.0f);
		mem.Put(TRACK + 0x90, 1000.0f);
		mem.Put(TRACK + 0x94, 1000.0f);

		mem.Put<u32>(DISPLAY + 0x50, 0x3ff5a0);
		for (const auto& [place, bits] : std::initializer_list<std::pair<u32, u64>>{{0x10, 0x10000060}, {0x14, 0x10000060},
				 {0x20, 0x4000000000000}, {0x18, 0x200}, {0x38, 0x508}, {0x3c, 0x800000}, {0x34, 1}, {0x48, 0x20000}})
		{
			mem.Put(DISPLAY + place, Gauge(place));
			mem.Put<u32>(Gauge(place) + 8, 0x3f0000 + place);
			mem.Put(Gauge(place) + 0x10, bits);
		}
		mem.Put(SMALL_MAP + 0xa0, PLAYER);
		for (const u32 picture : {0x78, 0x7c, 0x80, 0x84, 0x88})
			mem.Put<u32>(SMALL_MAP + picture, 0x896000);
		mem.Put<u32>(SMALL_MAP + 0xbc, 1);
		mem.Put(CAMERAS, CAMERA);
		mem.Put<u32>(CAMERA + 8, 17);
		mem.Put(CAMERA + 0x18, FOLLOWED);
		mem.Put(FOLLOWED + 0x54, 1.0f); // to the north, as the car
		mem.Put(CAR + 0x94, 1.0f);
		return mem;
	}

	/// Alone on the road, as the second of three in points.
	GuestMemory InADrift()
	{
		GuestMemory mem = InARace();
		mem.Put<u32>(SETTINGS + 0x64, 1);
		mem.Put<u32>(RACE + 0x24, 1);
		mem.Put<u32>(0x5006c0, DRIFTERS);
		const u32 ids[] = {100, 21, 101};
		const char* const names[] = {"Scott", "Player", "Someone"};
		for (u32 i = 0; i < 3; i++)
		{
			const u32 entry = DRIFTERS + i * 0x40;
			mem.Put<u32>(entry, i == 2 ? 0x5006c0 : entry + 0x40);
			mem.Put(entry + 8, ids[i]);
			mem.Put(entry + 0x10, 9000.0f - i * 3000);
			mem.Put(entry + 0x18, entry + 0x20);
			PutText(mem, entry + 0x20, names[i]);
		}
		return mem;
	}

	struct Row
	{
		std::string name;
		s32 gap, own;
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
} // namespace

TEST(GamePanels, UndergroundReadsTheCar)
{
	const Frame f = InARace().Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Speed], 108);
	EXPECT_EQ(f[Miles], 0);
	EXPECT_EQ(f[Gear], 3);
	EXPECT_EQ(f[Revs], 5000);
	EXPECT_EQ(f[RedLine], 7000);
	EXPECT_EQ(f[DialEnd], 8000);
	EXPECT_EQ(f[Nitrous], 250);
	EXPECT_EQ(f[Turbo], 0);
}

TEST(GamePanels, UndergroundHasTheGamesUnitsAndGears)
{
	GuestMemory mem = InARace();
	mem.Put<u8>(SETTINGS + 0x11d, 0);
	mem.Put<u32>(CAR + 0x3d8, 1);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Miles], 1);
	EXPECT_EQ(f[Speed], 67);
	EXPECT_EQ(f[Gear], NEUTRAL);
	mem.Put<u32>(CAR + 0x3d8, 0);
	mem.Put(CAR + 0x3d4, -10.0f);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Gear], 0);
	EXPECT_EQ(f[Speed], 22) << "backwards";
}

TEST(GamePanels, UndergroundCountsTheBottleWhileItIsInUse)
{
	GuestMemory mem = InARace();
	mem.Put<u32>(CAR + 0x3f8, 3000);
	mem.Put<u32>(CAR + 0x3fc, NOW - 1000);
	EXPECT_EQ(mem.Read(GAME)[Nitrous], 500);
	mem.Put<u32>(CAR + 0x3fc, INT32_MAX);
	EXPECT_EQ(mem.Read(GAME)[Nitrous], 750);
	mem.Put<u32>(CAR + 0x3fc, NOW - 9000);
	EXPECT_EQ(mem.Read(GAME)[Nitrous], 0);
	mem.Put<u32>(CAR + 0x3f0, 0);
	EXPECT_EQ(mem.Read(GAME)[Nitrous], -1) << "it has none";
}

TEST(GamePanels, UndergroundShowsATurboOnlyInACarThatHasOne)
{
	GuestMemory mem = InARace();
	mem.Put<u32>(CAR + 0x28, 1);
	mem.Put(CAR + 0x34, BODY);
	mem.Put(BODY + 0x48, ENGINE);
	mem.Put(ENGINE + 0xa4, -0.5f);
	EXPECT_EQ(mem.Read(GAME)[Turbo], 0);
	mem.Put(ENGINE + 0xa8, 1.0f);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Turbo], 1);
	EXPECT_EQ(f[Boost], -500);
	mem.Put(ENGINE + 0xa4, NOT_A_NUMBER);
	EXPECT_EQ(mem.Read(GAME)[Turbo], 0);
	mem.Put(ENGINE + 0xa4, -0.5f);
	mem.Put<u32>(CAR + 0x28, 2);
	EXPECT_EQ(mem.Read(GAME)[Turbo], 0) << "a car without this simulation";
}

TEST(GamePanels, UndergroundReadsARace)
{
	const Frame f = InARace().Read(GAME);
	EXPECT_EQ(f[Shown], SHOWS_RANK | SHOWS_LAP | SHOWS_CLOCK | SHOWS_BEST);
	EXPECT_EQ(f[Rank], 2);
	EXPECT_EQ(f[Cars], 4);
	EXPECT_EQ(f[Lap], 2);
	EXPECT_EQ(f[Laps], 3);
	EXPECT_EQ(f[LapTime], 12345);
	EXPECT_EQ(f[BestLap], 65432);
	EXPECT_EQ(Table(f), (std::vector<Row>{{"Scott", -1000, 0}, {"Player", 0, 1}, {"Someone", 1000, 0}, {"A name of more t", 2000, 0}}));
}

TEST(GamePanels, UndergroundTakesOutWhoIsOut)
{
	GuestMemory mem = InARace();
	mem.Put<u16>(Racer(3) + 0x10, 3);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Cars], 3);
	ASSERT_EQ(f[Board], 4);
	EXPECT_EQ(Table(f)[3].gap, BOARD_NO_GAP);
}

TEST(GamePanels, UndergroundCountsOnForWhoHasFinished)
{
	GuestMemory mem = InARace();
	mem.Put<u16>(Racer(0) + 0x10, 1);
	mem.Put<u8>(Racer(0) + 9, 2);
	mem.Put<u32>(RACE + 0x10, 100000);
	mem.Put<u32>(Racer(0) + 0x110, NOW - 100000 - 4 * 3000); // 3 s ago
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Cars], 4);
	// The player has 1.4875 laps of 80 s.
	EXPECT_EQ(Table(f)[0].gap, 119000 - 160000 - 3000);
}

TEST(GamePanels, UndergroundHasGapsByThePlaceOnTheCourse)
{
	// The way from 124 to 128 parts of the lap usually takes 11 s here.
	GuestMemory mem = InARace();
	mem.Put(COURSE + 8 + 128 * 8, 50.0f);
	EXPECT_EQ(Table(mem.Read(GAME))[0].gap, 39000 - 50000);
	mem.Put(COURSE + 4 + 124 * 8, 0.0f);
	EXPECT_EQ(Table(mem.Read(GAME))[0].gap, 38750 - 50000) << "no speed there";
}

TEST(GamePanels, UndergroundStaysInTheLastLap)
{
	GuestMemory mem = InARace();
	mem.Put<u8>(Racer(1) + 9, 3);
	EXPECT_EQ(mem.Read(GAME)[Lap], 3);
}

TEST(GamePanels, UndergroundWaitsForTheStart)
{
	GuestMemory mem = InARace();
	mem.Put<u32>(RACE, 3);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Shown], 0);
	EXPECT_EQ(f[Board], 0);
	EXPECT_EQ(f[Scene], 1003);
	EXPECT_EQ(f[Nearby], 0) << "the game has no marks yet";
	mem = InARace();
	mem.Put<u32>(Racer(1) + 0x28, 0);
	mem.Put<u32>(Racer(1) + 0x68, INT32_MAX);
	f = mem.Read(GAME);
	EXPECT_EQ(f[LapTime], 0);
	EXPECT_EQ(f[BestLap], NO_TIME);
}

TEST(GamePanels, UndergroundCountsDownWithALimit)
{
	GuestMemory mem = InARace();
	mem.Put<u32>(SETTINGS + 0x20, 2);
	mem.Put<u32>(SETTINGS + 0x24, 4 * 20000);
	EXPECT_EQ(mem.Read(GAME)[LapTime], 20000 - 12345);
	mem.Put<u32>(SETTINGS + 0x24, 4 * 10000);
	EXPECT_EQ(mem.Read(GAME)[LapTime], 0);
	mem.Put<u32>(SETTINGS + 0x90, 1);
	EXPECT_EQ(mem.Read(GAME)[LapTime], 12345);
}

TEST(GamePanels, UndergroundHasNoEndInAFreeRun)
{
	GuestMemory mem = InARace();
	mem.Put<u32>(SETTINGS + 0x20, 1);
	mem.Put<u32>(SETTINGS + 0x30, 0);
	mem.Put<u32>(RACE + 0x24, 1);
	mem.Put<u32>(RACE + 0x540, 0);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Shown], SHOWS_LAP | SHOWS_CLOCK | SHOWS_BEST);
	EXPECT_EQ(f[Lap], 2);
	EXPECT_EQ(f[Laps], 0);
	EXPECT_EQ(f[Board], 0);
}

TEST(GamePanels, UndergroundMarksWhatTheGameHasOnItsMap)
{
	GuestMemory mem = InARace();
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Scene], 1003);
	EXPECT_EQ(f[East], At(600));
	EXPECT_EQ(f[North], At(300));
	EXPECT_EQ(f[Facing], 0);
	ASSERT_EQ(f[Nearby], 3);
	EXPECT_EQ(PointX(f[Points]), At(700));
	EXPECT_EQ(PointY(f[Points]), At(400));
	EXPECT_EQ(f[Points + 1] & 0xff, static_cast<s32>(RoadMark::Rival));
	EXPECT_EQ(f[Points + HEADING_AT], 90);
	EXPECT_EQ(PointX(f[Points + 2]), At(550));
	EXPECT_EQ(PointX(f[Points + 4]), At(500));
	EXPECT_EQ(PointY(f[Points + 4]), At(250));
	EXPECT_EQ(f[Points + 5] & 0xff, static_cast<s32>(RoadMark::Start));
	EXPECT_EQ(f[Points + HEADING_AT + 2], -1);
	char name[COURSE_SIZE * 4 + 1] = {};
	std::memcpy(name, &f[Points + COURSE_AT], COURSE_SIZE * 4);
	EXPECT_STREQ(name, "A Street");

	for (const u32 off : {Car(2) + 0x4d0, Car(2) + 0x8bc})
	{
		GuestMemory other = mem;
		other.Put<u32>(off, 0);
		EXPECT_EQ(other.Read(GAME)[Nearby], 2) << "the game does not mark this one now";
	}

	mem.Put<u32>(SETTINGS + 0x2c, 1); // to another place
	mem.Put(RACE + 0x56c, 900.0f);
	mem.Put(RACE + 0x570, 800.0f);
	mem.Put<u16>(CAR + 0x3b4, 0);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Facing], 90);
	ASSERT_EQ(f[Nearby], 4);
	EXPECT_EQ(PointX(f[Points + 6]), At(900));
	EXPECT_EQ(f[Points + 7] & 0xff, static_cast<s32>(RoadMark::Finish));
}

TEST(GamePanels, UndergroundHasRoomForItsMarks)
{
	GuestMemory mem = InARace();
	mem.Put<u32>(CARS + 0x24, 1000);
	for (u32 i = 1; i < 40; i++)
		mem.Put(CARS + 0x28 + i * 4, Car(0));
	PutText(mem, TRACK, "XY12 - A course with a name that is longer than the room for it");
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Nearby], static_cast<s32>(HEADING_COUNT));
	for (u32 i = 0; i < HEADING_COUNT; i++)
		EXPECT_EQ(f[Points + HEADING_AT + i], 90);
	EXPECT_EQ(std::memcmp(&f[Points + COURSE_AT], "A course with a name that is longer", COURSE_SIZE * 4), 0);
	EXPECT_EQ(Table(f), Table(InARace().Read(GAME)));
}

TEST(GamePanels, UndergroundRanksByPointsInADrift)
{
	GuestMemory mem = InADrift();
	mem.Put(PLAYER + 0x9a8, DRIFT);
	mem.Put(DRIFT + 0x34, 2345.6f);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Shown], SHOWS_RANK | SHOWS_LAP | SHOWS_POINTS);
	EXPECT_EQ(f[Score], 2345);
	EXPECT_EQ(f[Rank], 2);
	EXPECT_EQ(f[Cars], 3);
	EXPECT_EQ(f[Nitrous], -1) << "it cannot be used";
	EXPECT_EQ(Table(f), (std::vector<Row>{{"Scott", 9000, 0}, {"Player", 6000, 1}, {"Someone", 3000, 0}}));

	mem.Put(DRIFTERS + 0x80, DRIFTERS); // a ring without an end
	EXPECT_EQ(mem.Read(GAME)[Board], static_cast<s32>(BOARD_ROWS));
	mem.Put(DRIFT + 0x34, NOT_A_NUMBER);
	EXPECT_EQ(mem.Read(GAME)[Score], 0);
	mem.Put(DRIFTERS + 0x10, NOT_A_NUMBER);
	EXPECT_EQ(mem.Read(GAME)[Board], 0);
	mem.Put<u32>(0x5006c0, 0);
	EXPECT_EQ(mem.Read(GAME)[Board], 0);
}

TEST(GamePanels, UndergroundHasNoMapInADrag)
{
	GuestMemory mem = InARace();
	mem.Put<u32>(0x500654, 1);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Shown], SHOWS_RANK | SHOWS_LAP | SHOWS_CLOCK);
	EXPECT_EQ(f[Rank], 2);
	EXPECT_EQ(f[LapTime], 12345);
	EXPECT_EQ(f[Scene], 0);
	EXPECT_EQ(f[Board], 0);
}

TEST(GamePanels, UndergroundRejects)
{
	const GuestMemory good = InARace();
	ASSERT_EQ(good.Read(GAME)[Valid], 1);
	ExpectRejected<u32>(good, GAME, 0x5005a8, 2, "two players");
	ExpectRejected<u32>(good, GAME, 0x500598, 0, "no player");
	ExpectRejected<u32>(good, GAME, PLAYER + 4, 0, "no car");
	ExpectRejected<u32>(good, GAME, PLAYER + 0x9a4, 0, "no display");
	ExpectRejected<u32>(good, GAME, DISPLAY + 0x50, 0x3ff5a4, "something else in the display's place");
	ExpectRejected<u32>(good, GAME, CAR + 0x18, PLAYER + 0x10, "the car of another");
	ExpectRejected<u32>(good, GAME, STATE, 7, "not driving");
	ExpectRejected<u32>(good, GAME, 0x500418, 0, "nothing is going on");
	ExpectRejected<u32>(good, GAME, 0x500698, 0, "no race");
	ExpectRejected<u32>(good, GAME, RACE, 2, "the film before the race");
	ExpectRejected<u32>(good, GAME, PLAYER + 0x60, 4, "a film");
	ExpectRejected<u32>(good, GAME, PLAYER + 0x58, 1, "the race is over");
	ExpectRejected(good, GAME, CAR + 0x3d4, NOT_A_NUMBER, "speed is not a number");
	ExpectRejected(good, GAME, CAR + 0x3d4, 250.0f, "impossible speed");
	ExpectRejected<u32>(good, GAME, CAR + 0x3d8, 9, "no such gear");
	ExpectRejected(good, GAME, CAR + 0x3e0, NOT_A_NUMBER, "revs are not a number");
	ExpectRejected(good, GAME, MODEL + 0x1f8, 0.0f, "a dial without an end");
	ExpectRejected(good, GAME, MODEL + 0x1f4, 8000.0f, "a red line beyond the dial");
	ExpectRejected<u32>(good, GAME, CAR + 0x20, 0, "no model");
}

TEST(GamePanels, UndergroundDrivesOnWithoutAMapOrARace)
{
	const GuestMemory good = InARace();
	const auto without = [&](u32 address, auto value) {
		GuestMemory mem = good;
		mem.Put(address, value);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		return f;
	};
	const auto no_map = [&](u32 address, auto value) {
		const Frame f = without(address, value);
		EXPECT_EQ(f[Scene], 0);
		EXPECT_EQ(f[Nearby], 0);
	};
	no_map(0x500704, u32(0));
	no_map(SETTINGS, u32(1004)); // the track is another one
	no_map(TRACK + 0x98, u16(0x4000)); // turned
	no_map(TRACK + 0x94, 0.0f);
	no_map(TRACK + 0x94, NOT_A_NUMBER);
	no_map(CAR + 0x60, NOT_A_NUMBER);
	EXPECT_EQ(without(CAR + 0x1c, u32(0))[Shown], 0);
	EXPECT_EQ(without(Racer(1), RIVAL)[Shown], 0);
	EXPECT_EQ(without(RACE + 0x24, u32(100))[Shown], 0);
	EXPECT_EQ(without(RACE + 0x534, u32(0))[Board], 1);
	EXPECT_EQ(without(RACE + 0x54e, u8(200))[Shown], SHOWS_RANK | SHOWS_LAP);
	EXPECT_EQ(without(RACE + 0x540, u32(0))[Shown], SHOWS_RANK | SHOWS_CLOCK | SHOWS_BEST);
	EXPECT_EQ(Table(without(RACE + 0x574, u32(0)))[0].gap, BOARD_NO_GAP);
	EXPECT_EQ(Table(without(Racer(0) + 0x20, NOT_A_NUMBER))[0].name, "Scott");
	EXPECT_EQ(without(0x5003d8, u32(0))[Nearby], 1) << "only the start";
}

namespace
{
	/// What the game does with its display in each frame, as far as the switches go by it: when it wants others than before, it
	/// tells those gauges about it whose bits are not as they were.
	class Screen
	{
	public:
		Screen(GuestMemory& mem, u64 wanted)
			: m_mem(mem)
			, m_wanted(wanted)
		{
			for (const u32 place : {0x10, 0x14, 0x18, 0x20, 0x34, 0x38, 0x3c, 0x48})
				m_visible[place] = (Get(Gauge(place) + 0x10) & wanted) != 0;
		}

		/// The places of the gauges on the screen after one more frame, and 0 for the map.
		std::vector<u32> Run()
		{
			if (Get(WANTED) != m_wanted)
			{
				const u64 changed = Get(DISPLAY) ^ m_wanted;
				for (auto& [place, visible] : m_visible)
				{
					if (changed & TOLD_BY.at(place))
						visible = (Get(Gauge(place) + 0x10) & m_wanted) != 0;
				}
				m_mem.Put(DISPLAY, m_wanted);
				m_mem.Put(WANTED, m_wanted);
			}
			std::vector<u32> places;
			if (static_cast<u32>(Get(SMALL_MAP + 0xbc)) != 0)
				places.push_back(0);
			for (const auto& [place, visible] : m_visible)
			{
				if (visible)
					places.push_back(place);
			}
			return places;
		}

	private:
		u64 Get(u32 address) const
		{
			u64 value;
			std::memcpy(&value, &m_mem.Bytes()[address], sizeof(value));
			return value;
		}

		inline static const std::map<u32, u64> TOLD_BY = {{0x10, 0x40}, {0x14, 0x40}, {0x18, 0x200}, {0x20, 0x4000000000000}, {0x34, 1},
			{0x38, 0x400}, {0x3c, 0x800000}, {0x48, 0x20000}};
		GuestMemory& m_mem;
		u64 m_wanted;
		std::map<u32, bool> m_visible;
	};

	constexpr u64 WITH_ALL = 0x4000000860641;
	const std::vector<u32> ALL_PLACES = {0, 0x10, 0x14, 0x18, 0x20, 0x34, 0x38, 0x3c, 0x48};

	GuestMemory WithAllGauges(GuestMemory mem = InARace())
	{
		mem.Put(WANTED, WITH_ALL);
		mem.Put(DISPLAY, WITH_ALL);
		return mem;
	}
} // namespace

TEST(GamePanels, UndergroundsGaugesLeaveTheScreenAndComeBack)
{
	GuestMemory mem = WithAllGauges();
	const std::vector<u8> before = mem.Bytes();
	const Frame frame = mem.Read(GAME);
	Screen game(mem, WITH_ALL);
	ASSERT_EQ(game.Run(), ALL_PLACES);

	OwnDisplay display;
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), ~Bit(Item::Other), false));
	EXPECT_EQ(mem.Read(GAME), frame) << "before the game has seen it";
	EXPECT_EQ(game.Run(), std::vector<u32>{0x48}) << "the points for style stay";
	EXPECT_EQ(mem.Read(GAME), frame);
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), ~Bit(Item::Other), false)) << "once is enough";
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), 0, false));
	EXPECT_EQ(mem.Read(GAME), frame);
	EXPECT_EQ(game.Run(), ALL_PLACES);
	EXPECT_EQ(mem.Bytes(), before);
}

TEST(GamePanels, UndergroundsGaugesGoWithTheirItems)
{
	const auto gone = [](u32 items, GuestMemory mem = InARace()) {
		mem = WithAllGauges(mem);
		Screen game(mem, WITH_ALL);
		OwnDisplay display;
		display.Update(GAME, mem.Bytes(), items, false);
		const std::vector<u32> left = game.Run();
		std::vector<u32> places;
		std::ranges::set_difference(ALL_PLACES, left, std::back_inserter(places));
		return places;
	};
	using Places = std::vector<u32>;
	EXPECT_EQ(gone(Bit(Item::Speed)), (Places{0x10, 0x14, 0x20}));
	EXPECT_EQ(gone(Bit(Item::Rank)), (Places{0x18, 0x3c}));
	EXPECT_EQ(gone(Bit(Item::Lap)), Places{}) << "the time is with it";
	EXPECT_EQ(gone(Bit(Item::Lap) | Bit(Item::Times)), Places{0x38});
	EXPECT_EQ(gone(Bit(Item::Map)), (Places{0, 0x34}));

	GuestMemory other = InARace();
	other.Put(SMALL_MAP + 0xa0, PLAYER + 0x10);
	EXPECT_EQ(gone(Bit(Item::Map), other), Places{0x34}) << "the map of another";

	// In a drag the time is with the position, and the dial has a light that the page does not have.
	GuestMemory drag = InARace();
	drag.Put<u32>(SETTINGS + 0x60, 1);
	drag.Put<u32>(DISPLAY + 0x10, 0);
	drag.Put(DISPLAY + 0x30, Gauge(0x30));
	drag.Put<u64>(Gauge(0x30) + 0x10, 0x10000060);
	EXPECT_EQ(gone(Bit(Item::Speed), drag), Places{0x14}) << "and the nitrous belongs to it";
	EXPECT_EQ(gone(Bit(Item::Rank), drag), Places{0x3c});
	EXPECT_EQ(gone(Bit(Item::Rank) | Bit(Item::Times), drag), (Places{0x18, 0x3c}));
}

TEST(GamePanels, UndergroundsGaugesComeBackInAStateThatWasSavedWithoutThem)
{
	GuestMemory mem = WithAllGauges();
	Screen game(mem, WITH_ALL);
	OwnDisplay().Update(GAME, mem.Bytes(), ~Bit(Item::Other), false);
	ASSERT_EQ(game.Run(), std::vector<u32>{0x48});
	OwnDisplay display = AfterLoading();
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), 0, false));
	EXPECT_EQ(game.Run(), ALL_PLACES);
}

TEST(GamePanels, UndergroundsGaugesStayWhereTheyAreNotKnown)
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
	untouched(Gauge(0x34) + 0x10, u32(3), "a gauge with other bits");
	untouched(Gauge(0x18) + 0x14, u32(1), "or with more of them");
	untouched(SMALL_MAP + 0xbc, u32(0x1234), "no small map");
	untouched(SMALL_MAP + 0x7c, u32(0), "a map without all of its pictures");
	untouched(SETTINGS + 0x2c, u32(1), "or without the one for the finish");
	untouched(0x5005a8, u32(2), "two players");
	untouched(0x500598, u32(0), "no player");
	untouched(DISPLAY + 0x50, u32(0), "no display");
	untouched(STATE, u32(7), "nothing for the panel to show");
}

TEST(GamePanels, UndergroundsGaugesComeBackWithoutTheirPlayer)
{
	// The game takes its display down before it lets go of the memory.
	ExpectNothingIsWrittenTo(GAME, WithAllGauges().Bytes(), 0x500598, {Gauge(0x10) + 8, Gauge(0x14) + 8, Gauge(0x18) + 8,
		Gauge(0x20) + 8, Gauge(0x34) + 8, Gauge(0x38) + 8, Gauge(0x3c) + 8, SMALL_MAP + 0x78});
}

// ---- Pictures -------------------------------------------------------------------------------------------------------------

namespace
{
	constexpr u32 PACK = 0x900000, OTHER_PACK = 0x901000, HEADER = 0x902000, TABLE = 0x903000, ENTRY = 0x904000, OTHER_ENTRY = 0x905000;
	constexpr u32 PIXELS = 0x910000, PALETTE = 0x960000;

	/// The map is the third texture of the second pack in the list.
	GuestMemory WithTheMap(GSLocalMemory& gs)
	{
		GuestMemory mem;
		mem.Put<u32>(SETTINGS, 1003);
		mem.Put(0x503320, OTHER_PACK);
		mem.Put(OTHER_PACK, PACK);
		mem.Put<u32>(PACK, 0x503320);
		PutText(mem, OTHER_PACK + 8, "GLOBAL");
		PutText(mem, PACK + 8, "TRACK");
		mem.Put(PACK + 0x70, HEADER);
		mem.Put(HEADER + 0x74, TABLE);
		mem.Put<u32>(TABLE - 4, 3 * 8);
		mem.Put(TABLE + 4, OTHER_ENTRY);
		mem.Put(TABLE + 12, OTHER_ENTRY);
		mem.Put(TABLE + 20, ENTRY);
		PutText(mem, OTHER_ENTRY + 0xc, "SKY");
		PutText(mem, ENTRY + 0xc, "TRACK1003_MAP");
		mem.Put<u16>(ENTRY + 0x44, 256);
		mem.Put<u16>(ENTRY + 0x46, 256);
		mem.Put<u8>(ENTRY + 0x4a, 4);
		mem.Put(ENTRY + 0x70, PIXELS);
		mem.Put(ENTRY + 0x74, PALETTE);
		const std::vector<u8> pixels = UploadPixels(gs, 256, 256, 4), palette = LinearPalette(4);
		std::copy(pixels.begin(), pixels.end(), mem.Bytes().begin() + PIXELS);
		std::copy(palette.begin(), palette.end(), mem.Bytes().begin() + PALETTE);
		return mem;
	}

	constexpr u32 FONT = 0x970000, FONT_ENTRY = 0x971000, FONT_TABLE = 0x972000, FONT_NAME = 0x978000, OTHER_FONT = 0x979000;
	constexpr u32 FONT_PIXELS = 0x980000, FONT_PALETTE = 0x990000;

	/// A font of 128 by 128 pixels, with a 1 that is a block of 8 by 16 at (16, 32) and stands 2 to the right and 10 down.
	GuestMemory WithAFont(GSLocalMemory& gs, const char* name)
	{
		GuestMemory mem;
		mem.Put(0x502658, OTHER_FONT);
		mem.Put(OTHER_FONT, FONT);
		mem.Put<u32>(FONT, 0x502658);
		mem.Put(FONT + 8, FONT_ENTRY);
		mem.Put(FONT + 12, FONT_TABLE);
		mem.Put(FONT + 0x1c, FONT_NAME);
		PutText(mem, FONT_NAME, name);
		PutText(mem, FONT_TABLE, "FNTS");
		mem.Put<u16>(FONT_TABLE + 10, 2);
		const u32 letter = FONT_TABLE + 0x80 + 16;
		mem.Put<u16>(letter, '1');
		mem.Put<u8>(letter + 2, 8);
		mem.Put<u8>(letter + 3, 16);
		mem.Put<u16>(letter + 4, 16);
		mem.Put<u16>(letter + 6, 32);
		mem.Put<u8>(letter + 9, 2);
		mem.Put<u8>(letter + 10, 10);
		mem.Put<u16>(FONT_ENTRY + 0x44, 128);
		mem.Put<u16>(FONT_ENTRY + 0x46, 128);
		mem.Put<u8>(FONT_ENTRY + 0x4a, 4);
		mem.Put(FONT_ENTRY + 0x70, FONT_PIXELS);
		mem.Put(FONT_ENTRY + 0x74, FONT_PALETTE);
		const auto block = [](int x, int y, int) { return x >= 16 && x < 24 && y >= 32 && y < 48 ? 15 : 0; };
		const std::vector<u8> pixels = UploadPixels(gs, 128, 128, 4, block);
		std::copy(pixels.begin(), pixels.end(), mem.Bytes().begin() + FONT_PIXELS);
		mem.Put<u32>(FONT_PALETTE + 15 * 4, 0x80ffffff);
		return mem;
	}

	std::vector<Picture> Pictures(const GuestMemory& mem)
	{
		std::vector<Snapshot> shots = TexturesInMemory(GAME, AllParts(GAME));
		CaptureMain(shots, mem.Bytes());
		Collector collector;
		PublishTextures(shots, collector.Sink());
		return collector.pictures;
	}
} // namespace

TEST(GamePanelArt, FindsTheMapOfUndergroundByItsName)
{
	GSLocalMemory gs;
	const GuestMemory good = WithTheMap(gs);
	const std::vector<Picture> found = Pictures(good);
	ASSERT_EQ(found.size(), 1u);
	EXPECT_EQ(found[0].name, "city");
	ASSERT_EQ(found[0].width, 256);
	ASSERT_EQ(found[0].pixels.size(), size_t(256 * 256));
	for (int i = 0; i < 256 * 256; i += 77)
		ASSERT_EQ(found[0].pixels[i], ArgbColour(IndexAt(i % 256, i / 256, 4)) | 0xff000000) << i;

	const auto without = [&](u32 address, auto value, const char* what) {
		GuestMemory mem = good;
		mem.Put(address, value);
		EXPECT_TRUE(Pictures(mem).empty()) << what;
	};
	without(SETTINGS, u32(1004), "the map of another track");
	without(0x503320, u32(0), "no list");
	without(PACK + 8, u32(0), "another pack");
	without(PACK + 0x70, u32(0), "no header");
	without(HEADER + 0x74, u32(0), "no table");
	without(TABLE - 4, u32(2 * 8), "the table ends before it");
	without(ENTRY + 0xc, u32(0), "another texture");
	without(ENTRY + 0x44, u16(128), "another size");
	without(ENTRY + 0x4a, u8(8), "another depth");
	without(ENTRY + 0x70, u32(MEMORY_SIZE - 256 * 128 + 16), "a picture beyond the memory");
	without(ENTRY + 0x74, u32(MEMORY_SIZE + 16), "a palette beyond the memory");
}

TEST(GamePanelArt, DrawsTheLettersOfUnderground)
{
	GSLocalMemory gs;
	const GuestMemory good = WithAFont(gs, "conduitmditc_tt21i");
	const std::vector<Picture> found = Pictures(good);
	ASSERT_EQ(found.size(), 1u);
	EXPECT_EQ(found[0].name, "letters");
	// Twelve cells to a row, each of 20 by 28 pixels from line 3 on, four times as large. The 1 is in the second one.
	ASSERT_EQ(found[0].width, 12 * 20 * 4);
	ASSERT_EQ(found[0].height, 7 * 28 * 4);
	constexpr int left = (20 + 2) * 4, top = (10 - 3) * 4, right = left + 8 * 4, bottom = top + 16 * 4;
	for (int y = 0; y < found[0].height; y++)
	{
		for (int x = 0; x < found[0].width; x++)
		{
			const u32 pixel = found[0].pixels[y * found[0].width + x];
			if (x >= left + 4 && x < right - 4 && y >= top + 4 && y < bottom - 4)
				ASSERT_EQ(pixel, 0xffffffff) << x << ", " << y;
			else if (x < left - 4 || x >= right + 4 || y < top - 4 || y >= bottom + 4)
				ASSERT_EQ(pixel >> 24, 0u) << x << ", " << y;
		}
	}
	EXPECT_EQ(Pictures(WithAFont(gs, "font_conduitmditctt38bi"))[0].name, "bold");
	EXPECT_EQ(Pictures(WithAFont(gs, "lcd_let48"))[0].name, "digits");

	const auto without = [&](u32 address, auto value, const char* what) {
		GuestMemory mem = good;
		mem.Put(address, value);
		EXPECT_TRUE(Pictures(mem).empty()) << what;
	};
	without(0x502658, u32(0), "no list");
	without(FONT_NAME, u32(0), "another font");
	without(OTHER_FONT, OTHER_FONT, "a list without an end");
	without(FONT_TABLE, u32(0), "no table");
	without(FONT_TABLE + 10, u16(5000), "too many letters");
	without(FONT_ENTRY + 0x44, u16(100), "a size that no texture has");
	without(FONT_ENTRY + 0x46, u16(0xffff), "far too high");
	without(FONT_ENTRY + 0x4a, u8(16), "another depth");
	without(FONT_ENTRY + 0x70, u32(MEMORY_SIZE - 128 * 64 + 16), "a texture beyond the memory");
	without(FONT_ENTRY + 0x74, u32(MEMORY_SIZE + 16), "a palette beyond the memory");

	// A letter that is not in the texture is left out.
	GuestMemory outside = good;
	outside.Put<u16>(FONT_TABLE + 0x80 + 16 + 4, 0xfff0);
	const std::vector<Picture> empty = Pictures(outside);
	ASSERT_EQ(empty.size(), 1u);
	EXPECT_TRUE(std::ranges::all_of(empty[0].pixels, [](u32 pixel) { return pixel >> 24 == 0; }));
}

TEST(GamePanels, UndergroundTurnsItsMapWithTheCar)
{
	GuestMemory mem = InARace();
	EXPECT_EQ(mem.Read(GAME)[Turned], 0);
	const auto turned = [&](u32 ahead, float east, float north) {
		mem.Put(ahead, east);
		mem.Put(ahead + 4, north);
		return mem.Read(GAME)[Turned];
	};
	EXPECT_EQ(turned(FOLLOWED + 0x50, 1, 0), -900);
	EXPECT_EQ(turned(FOLLOWED + 0x50, -0.5f, 0.866f), 300);
	EXPECT_EQ(turned(FOLLOWED + 0x50, -0.866f, -0.5f), 1200);
	mem.Put<u32>(CAMERA + 0x48, 1);
	EXPECT_EQ(mem.Read(GAME)[Turned], -600) << "he looks back";
	mem.Put<u32>(CAMERA + 8, 1);
	EXPECT_EQ(mem.Read(GAME)[Turned], 1200) << "a camera that cannot";
	EXPECT_EQ(turned(FOLLOWED + 0x50, 0, 0), KEEPS_TURN);
	EXPECT_EQ(turned(FOLLOWED + 0x50, std::nanf(""), 1), KEEPS_TURN);

	// Another camera, in the race and before it.
	mem.Put<u32>(CAMERA + 8, 5);
	EXPECT_EQ(turned(CAR + 0x90, 1, 0), KEEPS_TURN);
	mem.Put<u32>(RACE, 3);
	EXPECT_EQ(mem.Read(GAME)[Turned], -900);
	mem.Put(CAMERAS, CAMERAS); // an empty list, with a number behind it that would be a camera's kind
	mem.Put<u32>(CAMERAS + 8, 1);
	EXPECT_EQ(mem.Read(GAME)[Turned], -900);
	// The list is that of his own view.
	mem.Put(CAMERAS + 0x60, CAMERA);
	mem.Put<u32>(CAMERA + 8, 17);
	mem.Put<u32>(PLAYER + 0x18, 1);
	EXPECT_EQ(turned(FOLLOWED + 0x50, 0, 1), 1800);
}
