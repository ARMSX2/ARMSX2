// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The panel of Midnight Club 3: DUB Edition, and of its Remix.

#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"
#include "NeedForSpeedTestSupport.h"

#include <cmath>
#include <map>
#include <utility>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::MidnightClub3, LATER = Game::MidnightClub3Later;
	constexpr Game REMIX = Game::MidnightClub3Remix, REMIX_EUROPE = Game::MidnightClub3RemixEurope;
	constexpr Game GAMES[] = {GAME, LATER, REMIX, REMIX_EUROPE};

	/// The records of the game, at places that are made up here.
	constexpr u32 PLAYERS = 0x800000, DRIVER = 0x801000, CAR = 0x802000, SIMULATION = 0x803000, ENGINE = 0x804000, GEARS = 0x805000;
	constexpr u32 BODY = 0x806000, STRENGTH = 0x807000, BOTTLES = 0x808000, SLIPSTREAM = 0x809000, PLACE = 0x80a000, MODEL = 0x80b000;
	constexpr u32 DISPLAY = 0x810000, SMALL_MAP = 0x811000, SPEED_DIAL = 0x812000, REVS_DIAL = 0x813000, STANDINGS = 0x814000, LISTS = 0x815000;
	constexpr u32 FLOW = 0x820000, CLOCK = 0x821000, RACES = 0x822000, RACE = 0x823000, RACERS = 0x826000, ENTRIES = 0x827000, GATES = 0x828000;
	constexpr u32 CAREER = 0x840000, RECORD = 0x841000, CITY_LIST = 0x842000, STARTS = 0x843000, RACE_LIST = 0x844000, CLASSES = 0x846000;
	constexpr u32 PLACE_POINTERS = 0x847000, OTHERS = 0x850000, POLICE = 0x860000, PICTURES = 0x870000;

	/// Where the Remix has the game's own numbers, tables and functions, and what its records have elsewhere.
	const std::map<u32, u32> REMIX_HAS = {{0x614280, 0x618ae0}, {0x6142f0, 0x618b50}, {0x615100, 0x619958}, {0x6152a8, 0x619b00}, {0x6152b8, 0x619b10},
		{0x6154f4, 0x619d4c}, {0x615560, 0x619db8}, {0x6155a8, 0x619e00}, {0x6113bc, 0x615c14}, {0x616978, 0x61b1e0}, {0x620e98, 0x6256d0},
		{0x62b5f8, 0x62fe30}, {0x62b618, 0x62fe50}, {0x6b8dc0, 0x6bde20}, {0x6da4b8, 0x6e0170}, {0x6dab28, 0x6e0648}, {0x701e04, 0x70e584},
		{0x7032e4, 0x70fa64}, {0x707a68, 0x7141e8}, {RECORD + 0x3c, RECORD + 0x40}, {RECORD + 0x7e0, RECORD + 0xa58}, {RECORD + 0x7e4, RECORD + 0xa5c},
		{RECORD + 0x82c, RECORD + 0xac0}, {CLASSES + 7 * 0x18 + 8, CLASSES + 7 * 0x1c + 8}, {0x278a60, 0x279130}, {0x6217a8, 0x625fe0}, {0x2855e0, 0x2863b8},
		{0x621ed0, 0x6266c0}, {0x294480, 0x294838}, {0x622190, 0x626980}, {0x298ab0, 0x298e78}, {0x6213f0, 0x625c28}, {0x2799b0, 0x27a080},
		{0x621980, 0x6261b8}, {0x28a1b8, 0x28b068}, {0x621b20, 0x626358}, {0x28bbb8, 0x28ca68}, {0x622258, 0x626a48}, {0x29a368, 0x29a730},
		{0x6210a0, 0x6258d8}, {0x274d70, 0x275438}, {0x621be8, 0x626420}, {0x28d510, 0x28e3d0}, {0x620fd8, 0x625810}, {0x273f70, 0x274638},
		{0x621d10, 0x626500}, {0x291a10, 0x291dc8}, {0x621540, 0x625d78}, {0x27b1d0, 0x27b8b0}};

	/// The memory of one of the programs. The addresses in the tests are those of the first one.
	class Midnight : public GuestMemory
	{
	public:
		explicit Midnight(Game game) : game(game) {}
		bool IsRemix() const { return game == REMIX || game == REMIX_EUROPE; }
		u32 At(u32 address) const
		{
			if (IsRemix())
				return REMIX_HAS.at(address) - (game == REMIX_EUROPE && address < 0x600000 ? 0x50 : 0);
			return game == GAME || address >= PLAYERS ? address : address + (address < 0x600000 ? 0x128 : address < 0x61e000 ? 0x410 : 0x400);
		}
		Frame Read() const { return GuestMemory::Read(game); }

		Game game;
	};

	/// Puts a car on a place, in the game's unit to the east and to the north, and turns it.
	void PutCar(GuestMemory& mem, u32 car, u32 place, float east, float north, float degrees)
	{
		mem.Put(car + 0x18, place);
		mem.Put(place + 0x28, -std::sin(degrees * 0.01745329f));
		mem.Put(place + 0x30, std::cos(degrees * 0.01745329f));
		mem.Put(place + 0x34, east);
		mem.Put(place + 0x38, 5.0f);
		mem.Put(place + 0x3c, -north);
	}

	/// The city goes from -1000 to 1000 both ways.
	s32 On(float place) { return static_cast<s32>(std::lround(place / 2000 * ROAD_MAP)); }

	/// In Atlanta, a quarter of the way from the middle to the east, heading there with 50 metres in a second.
	Midnight Cruising(Game game = GAME)
	{
		Midnight mem(game);
		mem.Put(mem.At(0x616978), PLAYERS);
		mem.Put(PLAYERS + 8, DRIVER);
		mem.Put<u32>(PLAYERS + 0x28, 1);
		mem.Put(DRIVER + 0x10, MODEL);
		mem.Put(DRIVER + 0x14, CAR);
		mem.Put(DRIVER + 0x70, DISPLAY);
		mem.Put<u32>(DRIVER + 0xf4, 2);
		mem.Put(DRIVER + 0xf8, 0.25f);
		mem.Put<u32>(DRIVER + 0x11c, 1);
		mem.Put<u32>(MODEL + 4, 7);
		mem.Put(mem.At(0x6da4b8), CLASSES);
		mem.Put<u32>(mem.At(CLASSES + 7 * 0x18 + 8), 3);

		mem.Put(CAR + 4, SIMULATION);
		mem.Put(CAR + 0x10, BODY);
		mem.Put(SIMULATION + 0x10, ENGINE);
		mem.Put(SIMULATION + 0x14, GEARS);
		mem.Put(SIMULATION + 0xb0, 50.0f);
		mem.Put(SIMULATION + 0x180, BOTTLES);
		mem.Put(SIMULATION + 0x184, SLIPSTREAM);
		mem.Put(ENGINE + 8, 4000 / 9.5493f);
		mem.Put(ENGINE + 0x40, 7000 / 9.5493f);
		mem.Put(ENGINE + 0x44, 6400 / 9.5493f);
		mem.Put<u32>(GEARS + 0x14, 4);
		mem.Put(BODY + 0xc, STRENGTH);
		mem.Put(BODY + 0x24, 700.0f);
		mem.Put(STRENGTH + 0xc, 1000.0f);
		mem.Put<s16>(BOTTLES + 0xe, 3);
		mem.Put<s16>(BOTTLES + 0x12, 2);
		mem.Put(SLIPSTREAM + 0x24, 0.5f);
		PutCar(mem, CAR, PLACE, 250, 0, 90);

		mem.Put(DISPLAY, mem.At(0x620e98));
		mem.Put(DISPLAY + 0x14, LISTS);
		mem.Put(DISPLAY + 0x18, SMALL_MAP);
		mem.Put(DISPLAY + 0x28, SPEED_DIAL);
		mem.Put(DISPLAY + 0x2c, REVS_DIAL);
		mem.Put(DISPLAY + 0x54, STANDINGS);
		mem.Put<u8>(DISPLAY + 0x98, 1);
		mem.Put(SPEED_DIAL + 0x3c, 1 / 175.0f);
		mem.Put<s32>(SMALL_MAP + 0x94, 1);
		mem.Put<s32>(SMALL_MAP + 0x98, -1);
		for (u32 city = 0; city < 3; city++)
		{
			const u32 borders = mem.At(0x6b8dc0) + city * 0x20;
			const float size = city == 1 ? 1000 : 1500;
			mem.Put(borders, -size);
			mem.Put(borders + 4, size);
			mem.Put(borders + 0x10, -size);
			mem.Put(borders + 0x14, size);
		}

		mem.Put(mem.At(0x615100), FLOW);
		mem.Put<u32>(FLOW + 4, 2);
		mem.Put(mem.At(0x615560), CLOCK);
		mem.Put<u32>(CLOCK + 4, 4);
		mem.Put(CLOCK + 0xc, 83.45f);
		mem.Put(mem.At(0x614280), RACES);
		mem.Put(RACES + 4, RACE);
		mem.Put<u32>(RACE + 0x10, 1);
		mem.Put(mem.At(0x701e04), RACERS);
		mem.Put(RACERS, DRIVER);
		mem.Put<u32>(RACERS + 0x28, 1);

		mem.Put<u32>(mem.At(0x6152a8), 2);
		mem.Put(mem.At(0x6155a8), CAREER);
		mem.Put(CAREER + 0xc, RECORD);
		mem.Put<u32>(mem.At(RECORD + 0x82c), 123456);
		mem.Put(mem.At(0x6154f4), CITY_LIST);
		mem.Put<s32>(mem.At(0x6113bc), -1);
		return mem;
	}

	constexpr u32 UNORDERED = 4, ORDERED = 7, CAPTURE_THE_FLAG = 10, FRENZY = 18, AUTOCROSS = 21;
	constexpr s32 CARS = 4;
	constexpr u32 PLAYER_ENTRY = RACE + 0x98;
	u32 Other(u32 number) { return OTHERS + number * 0x800; }
	u32 Entry(u32 number) { return number ? ENTRIES + 0x100 + number * 0x60 : PLAYER_ENTRY; }

	void PutWideText(GuestMemory& mem, u32 address, std::string_view text)
	{
		for (const char c : text)
			mem.Put<u16>(std::exchange(address, address + 2), c);
	}

	/// Third of four in the second of three laps, on the way to the third of five checkpoints.
	Midnight InARace(Game game = GAME, u32 kind = ORDERED)
	{
		Midnight mem = Cruising(game);
		mem.Put<u32>(mem.At(0x6152a8), 1);
		mem.Put(RACE + 0x10, kind);
		mem.Put<u32>(RACE + 0x24, 5);
		mem.Put(RACE + 0x28, GATES);
		mem.Put(RACE + 0x5bc, ENTRIES);
		mem.Put<u32>(RACE + 0x664, 3);
		for (u32 i = 0; i < 5; i++)
		{
			mem.Put(GATES + i * 0x140 + 0x110, i * 100.0f);
			mem.Put(GATES + i * 0x140 + 0x118, -500.0f + i * 200);
		}
		mem.Put<u32>(RACERS + 0x28, CARS);
		const char* const names[] = {"Player", "One", "A name of more than sixteen", "Two"};
		const u32 ranks[] = {3, 1, 4, 2};
		for (u32 i = 0; i < CARS; i++)
		{
			mem.Put(ENTRIES + i * 4, Entry(i));
			mem.Put(Entry(i) + 0x10, ranks[i]);
			mem.Put(Entry(i) + 0x58, mem.At(i ? 0x62b5f8 : 0x62b618));
			const u32 name = i ? Other(i) + 0x700 : Entry(0) + 0x64;
			PutWideText(mem, name, names[i]);
			if (!i)
				continue;
			mem.Put(Entry(i) + 0x5c, name);
			mem.Put(RACERS + i * 4, Other(i));
			mem.Put(Other(i) + 0x14, Other(i) + 0x100);
			PutCar(mem, Other(i) + 0x100, Other(i) + 0x200, i * -100.0f, i * 50.0f, i * 45.0f);
		}
		mem.Put(PLAYER_ENTRY + 0x18, 60.2f);
		mem.Put<u32>(PLAYER_ENTRY + 0x14, 2);
		mem.Put<s16>(PLAYER_ENTRY + 0x30, 2);
		return mem;
	}

	struct Row
	{
		std::string name;
		s32 own;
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
			EXPECT_EQ(row[BOARD_GAP], BOARD_NO_GAP);
			rows.push_back({name, row[BOARD_OWN]});
		}
		return rows;
	}
} // namespace

TEST(GamePanels, MidnightClubReadsTheCar)
{
	for (const Game game : GAMES)
	{
		const Frame f = Cruising(game).Read();
		EXPECT_EQ(f[Valid], 1);
		EXPECT_EQ(f[Miles], 1);
		EXPECT_EQ(f[Speed], 111);
		EXPECT_EQ(f[Dial], 175);
		EXPECT_EQ(f[Gear], 3);
		EXPECT_NEAR(f[Revs], 4000, 1);
		EXPECT_EQ(f[RedLine], 6400);
		EXPECT_EQ(f[DialEnd], 7000);
		EXPECT_EQ(f[Condition], 30);
		EXPECT_EQ(f[Magazine], 3);
		EXPECT_EQ(f[Clip], 2);
		EXPECT_EQ(f[Nitrous], 0);
		EXPECT_EQ(f[Boost], 500);
		EXPECT_EQ(f[Turbo], 0);
		EXPECT_EQ(f[Style], 2);
		EXPECT_EQ(f[Special], 2);
		EXPECT_EQ(f[Adrenaline], 250);
		EXPECT_EQ(f[Raging], 0);
		EXPECT_EQ(f[Money], 123456);
		EXPECT_EQ(f[Shown], 0);
	}
}

TEST(GamePanels, MidnightClubHasTheGamesGearsAndWhatDrivesHimForward)
{
	Midnight mem = Cruising();
	for (const auto& [number, gear] : {std::pair{0, 0}, {1, NEUTRAL}, {2, 1}, {8, 7}})
	{
		mem.Put<u32>(GEARS + 0x14, number);
		EXPECT_EQ(mem.Read()[Gear], gear);
	}
	mem.Put(SIMULATION + 0xb0, -10.0f);
	mem.Put(ENGINE + 8, -1.0f);
	mem.Put<u8>(SIMULATION + 0x14e, 1);
	mem.Put(SIMULATION + 0x150, 0.75f);
	mem.Put<u8>(BOTTLES + 0x20, 1);
	mem.Put(BOTTLES + 0x1c, 0.4f);
	mem.Put<u32>(DRIVER + 0x118, 3);
	mem.Put(DRIVER + 0xfc, 0.6f);
	mem.Put<u32>(DRIVER + 0xf4, 9);
	Frame f = mem.Read();
	EXPECT_EQ(f[Speed], 22);
	EXPECT_EQ(f[Revs], 0);
	EXPECT_EQ(f[Turbo], 1);
	EXPECT_EQ(f[Boost], 750);
	EXPECT_EQ(f[Nitrous], 400);
	EXPECT_EQ(f[Special], 5);
	EXPECT_EQ(f[Raging], 601);
	mem.Put<s16>(BOTTLES + 0xe, 9);
	mem.Put<s16>(BOTTLES + 0x12, 7);
	f = mem.Read();
	EXPECT_EQ(f[Magazine], 5) << "as many as the game shows";
	EXPECT_EQ(f[Clip], 5);
	mem.Put<u16>(SIMULATION + 0x14c, 8);
	EXPECT_EQ(mem.Read()[Magazine], 0) << "a race without it";
	mem.Put<u32>(DRIVER + 0x11c, 0xffffffff);
	EXPECT_EQ(mem.Read()[Style], 0) << "a car without a special move";
	mem.Put(BODY + 0x24, 5000.0f);
	EXPECT_EQ(mem.Read()[Condition], 0);
}

TEST(GamePanels, MidnightClubReadsARace)
{
	for (const Game game : GAMES)
	{
		const Frame f = InARace(game).Read();
		EXPECT_EQ(f[Shown], SHOWS_RANK | SHOWS_LAP | SHOWS_CLOCK);
		EXPECT_EQ(f[Event], 7);
		EXPECT_EQ(f[Rank], 3);
		EXPECT_EQ(f[Cars], 4);
		EXPECT_EQ(f[Lap], 2);
		EXPECT_EQ(f[Laps], 3);
		EXPECT_EQ(f[LapTime], 83450);
		EXPECT_NEAR(f[LastLap], 23250, 1);
		EXPECT_EQ(f[TimeLeft], NO_TIME);
		EXPECT_EQ(f[Gate], 2);
		EXPECT_EQ(f[Gates], 5);
		EXPECT_EQ(f[Money], -1);
		EXPECT_EQ(Table(f), (std::vector<Row>{{"One", 0}, {"Two", 0}, {"Player", 1}, {"A name of more t", 0}}));
		EXPECT_EQ(Marks(f), (std::vector<Mark>{{On(-100), On(50), RoadMark::Rival, 0x66b6d5, 45}, {On(-200), On(100), RoadMark::Rival, 0x66b6d5, 90},
			{On(-300), On(150), RoadMark::Rival, 0x66b6d5, 135}}));
	}
}

TEST(GamePanels, MidnightClubCountsTheCheckpointsOfARaceWithoutAnOrder)
{
	Midnight mem = InARace(GAME, UNORDERED);
	mem.Put<u32>(RACE + 0x664, 1);
	mem.Put<u32>(RACE + 0x24, 34);
	mem.Put<u32>(PLAYER_ENTRY + 0x48, 0x80000005);
	mem.Put<u32>(PLAYER_ENTRY + 0x4c, 0xfffffffe); // of which there is only the first
	const Frame f = mem.Read();
	EXPECT_EQ(f[Shown], SHOWS_RANK | SHOWS_CLOCK);
	EXPECT_EQ(f[Gate], 4);
	EXPECT_EQ(f[Gates], 34);
	EXPECT_EQ(static_cast<u32>(f[Beaten]), 0x80000005);
	EXPECT_EQ(f[Unexplored], 2);
	EXPECT_EQ(f[Lap], 0);
}

TEST(GamePanels, MidnightClubHasTheTimeToBeatAndThatOfEachLap)
{
	Midnight mem = InARace(GAME, AUTOCROSS);
	mem.Put(DISPLAY + 0x58, STANDINGS);
	mem.Put(RACE + 0x12e0, 24.374f);
	const float times[] = {23.5f, 0.02f, 0, NOT_A_NUMBER, 5}; // he is in the second lap
	for (u32 i = 0; i < 5; i++)
		mem.Put(STANDINGS + 0xc0 + i * 4, times[i]);
	const auto laps = [](const Frame& f) { return std::vector<s32>(&f[Points + BOARD_AT], &f[Points + BOARD_AT] + 5); };
	Frame f = mem.Read();
	EXPECT_EQ(f[GoldTime], 24374);
	EXPECT_EQ(laps(f), (std::vector<s32>{23500, 23249, 0, 0, 0})) << "of three laps";
	mem.Put<u32>(RACE + 0x664, 99);
	EXPECT_EQ(laps(mem.Read()), (std::vector<s32>{23500, 20, 0, 0, 5000})) << "no more than the display has";
	mem.Put(RACE + 0x12e0, NOT_A_NUMBER);
	EXPECT_EQ(mem.Read()[GoldTime], 0);
	mem.Put(RACE + 0x12e0, 24.374f);
	mem.Put<u32>(RACE + 0x10, ORDERED);
	f = mem.Read();
	EXPECT_EQ(f[GoldTime], 0);
	EXPECT_EQ(Table(f)[0].name, "One");
}

TEST(GamePanels, MidnightClubCountsNoLapsInTheFrenzy)
{
	Midnight mem = InARace(GAME, FRENZY);
	mem.Put<s32>(RACE + 0x664, 0x7fffffff);
	mem.Put<u32>(RACERS + 0x28, 1);
	mem.Put<u8>(RACE + 0x690, 1);
	mem.Put(PLAYER_ENTRY + 8, 12.25f);
	const Frame f = mem.Read();
	EXPECT_EQ(f[Shown], SHOWS_CLOCK);
	EXPECT_EQ(f[Gate], 2);
	EXPECT_EQ(f[Gates], 5);
	EXPECT_EQ(f[TimeLeft], 12250);
}

TEST(GamePanels, MidnightClubStopsTheClockWithTheRace)
{
	Midnight mem = InARace();
	mem.Put<u8>(PLAYER_ENTRY, 1);
	mem.Put(PLAYER_ENTRY + 0xc, 70.5f);
	mem.Put<u32>(PLAYER_ENTRY + 0x14, 0);
	mem.Put<s16>(PLAYER_ENTRY + 0x30, -1);
	Frame f = mem.Read();
	EXPECT_EQ(f[LapTime], 70500);
	EXPECT_EQ(f[Lap], 3);
	EXPECT_EQ(f[Gate], 0);
	mem = InARace();
	mem.Put<u8>(RACE + 0x690, 1);
	mem.Put(PLAYER_ENTRY + 8, 12.25f);
	mem.Put<u8>(Entry(1), 1);
	f = mem.Read();
	EXPECT_EQ(f[TimeLeft], 12250);
	mem.Put(PLAYER_ENTRY + 8, NOT_A_NUMBER);
	mem.Put(CLOCK + 0xc, NOT_A_NUMBER);
	f = mem.Read();
	EXPECT_EQ(f[TimeLeft], NO_TIME);
	EXPECT_EQ(f[LapTime], NO_TIME);
}

TEST(GamePanels, MidnightClubHasNoPlaceForOneWhoIsAlone)
{
	Midnight mem = InARace(GAME, AUTOCROSS);
	EXPECT_EQ(mem.Read()[Shown], SHOWS_LAP | SHOWS_CLOCK);
	EXPECT_EQ(mem.Read()[Board], 0);
	mem = InARace();
	mem.Put<u32>(RACERS + 0x28, 1);
	EXPECT_EQ(mem.Read()[Shown], SHOWS_LAP | SHOWS_CLOCK);
	mem = InARace();
	mem.Put<u32>(PLAYER_ENTRY + 0x10, 5);
	EXPECT_EQ(mem.Read()[Rank], 0) << "behind the last one";
	mem.Put<u32>(PLAYER_ENTRY + 0x10, 0);
	EXPECT_EQ(mem.Read()[Rank], 0) << "before the race has begun";
}

TEST(GamePanels, MidnightClubTakesNoTooLongLists)
{
	Midnight mem = InARace();
	mem.Put<u32>(RACERS + 0x28, 1000);
	for (u32 i = 0; i < 100; i++)
	{
		mem.Put(ENTRIES + i * 4, Entry(1));
		if (i != 1)
			mem.Put(RACERS + i * 4, i * 4 == 0x28 ? 1000 : Other(1));
	}
	Frame f = mem.Read();
	EXPECT_EQ(f[Valid], 1);
	EXPECT_LE(f[Board], static_cast<s32>(BOARD_ROWS));
	EXPECT_LE(f[Nearby], static_cast<s32>(HEADING_COUNT));
	for (const s32 wrong : {-1, 129})
	{
		mem = InARace();
		mem.Put(RACE + 0x24, wrong);
		f = mem.Read();
		EXPECT_EQ(f[Valid], 1);
		EXPECT_EQ(f[Gates], 0);
		EXPECT_EQ(f[Shown], 0);
	}
	mem = InARace();
	mem.Put<u32>(RACE + 0x664, 100);
	EXPECT_EQ(mem.Read()[Shown], 0);
	mem = InARace();
	mem.Put<u32>(RACE + 0x5bc, 0);
	EXPECT_EQ(mem.Read()[Board], 0);
}

TEST(GamePanels, MidnightClubRejects)
{
	const Midnight good = Cruising();
	const auto rejected = [&](u32 address, auto value, const char* what) { ExpectRejected(good, GAME, address, value, what); };
	rejected(PLAYERS + 0x28, u32(2), "two players");
	rejected(PLAYERS + 8, u32(0), "no player");
	rejected(DRIVER + 0x14, u32(0), "no car");
	rejected(DRIVER + 0x70, u32(0), "no display");
	rejected(DISPLAY, u32(0x621298), "another record in its place");
	rejected(0x614280, u32(0), "no races");
	rejected(RACES + 4, u32(0), "no race");
	rejected(RACE + 0x10, u32(23), "no such kind of race");
	rejected(0x615100, u32(0), "a cold start");
	rejected(FLOW + 4, u32(3), "a menu");
	rejected(FLOW + 9, u8(1), "a film");
	rejected(0x615560, u32(0), "no clock");
	for (const u32 phase : {1, 2, 7, 8, 9, 10, 11, 32})
		rejected(CLOCK + 4, phase, "before a race or after it");
	rejected(CAR + 4, u32(0), "no simulation");
	rejected(SIMULATION + 0x10, u32(0), "no engine");
	rejected(SIMULATION + 0x14, u32(0), "no gears");
	rejected(CAR + 0x10, u32(0), "no body");
	Midnight low = good;
	low.Put(0xc, 1000.0f); // where a pointer that is 0 leads to
	ExpectRejected(low, GAME, BODY + 0xc, u32(0), "no kind of body");
	rejected(DISPLAY + 0x28, u32(0), "no dial");
	rejected(SIMULATION + 0xb0, NOT_A_NUMBER, "speed");
	rejected(SIMULATION + 0xb0, 301.0f, "speed");
	rejected(ENGINE + 8, NOT_A_NUMBER, "revs");
	rejected(ENGINE + 0x40, 0.0f, "revs");
	rejected(ENGINE + 0x44, 0.0f, "revs");
	rejected(SPEED_DIAL + 0x3c, 0.0f, "dial");
	rejected(BODY + 0x24, -1.0f, "damage");
	rejected(STRENGTH + 0xc, 0.0f, "damage");
	rejected(GEARS + 0x14, u32(-1), "gear");
	rejected(GEARS + 0x14, u32(9), "gear");
	for (const u32 phase : {0, 3, 4, 5, 6, 12})
	{
		Midnight mem = good;
		mem.Put(CLOCK + 4, phase);
		EXPECT_EQ(mem.Read()[Valid], 1) << phase;
	}
	EXPECT_EQ(Sample(LATER, good.Bytes(), false)[Valid], 0) << "the other revision has everything elsewhere";
}

TEST(GamePanels, MidnightClubDrivesOnWithoutWhatIsNotThere)
{
	Midnight city = Cruising();
	std::ranges::copy_n(city.Bytes().begin() + 0x6b8dc0, 0x20, city.Bytes().begin() + 0x6b8dc0 + 3 * 0x20);
	city.Put<s32>(SMALL_MAP + 0x94, 3);
	EXPECT_EQ(city.Read()[Scene], 0) << "there are three cities";
	Midnight race = InARace();
	race.Put<u16>(Other(1) + 0x702, 0xe9);
	EXPECT_EQ(Table(race.Read())[0].name, "O") << "a letter that the page does not have";
	const Midnight good = Cruising();
	const auto without = [&](u32 address, auto value) {
		Midnight mem = good;
		mem.Put(address, value);
		const Frame f = mem.Read();
		EXPECT_EQ(f[Valid], 1) << std::hex << address;
		return f;
	};
	EXPECT_EQ(without(DISPLAY + 0x98, u8(0))[Speed], 111) << "he has switched the game's display off";
	EXPECT_EQ(without(SIMULATION + 0x180, u32(0))[Magazine], 0);
	EXPECT_EQ(without(BOTTLES + 0xe, s16(-1))[Magazine], 0);
	EXPECT_EQ(without(SIMULATION + 0x184, u32(0))[Boost], 0);
	EXPECT_EQ(without(SLIPSTREAM + 0x24, NOT_A_NUMBER)[Boost], 0);
	EXPECT_EQ(without(DRIVER + 0xf8, NOT_A_NUMBER)[Style], 0);
	EXPECT_EQ(without(BOTTLES + 0x1c, 0.4f)[Nitrous], 0) << "left from the last one";
	const Frame turning = without(SIMULATION + 0x150, 0.75f);
	EXPECT_EQ(turning[Boost], 0) << "no burnout";
	EXPECT_EQ(turning[Turbo], 0);
	EXPECT_EQ(without(DRIVER + 0xf4, u32(-1))[Style], 0);
	EXPECT_EQ(without(DRIVER + 0x11c, u32(-1))[Special], 0);
	EXPECT_EQ(without(DRIVER + 0x11c, u32(3))[Style], 0);
	EXPECT_EQ(without(0x6152a8, u32(1))[Money], -1) << "only the career has it";
	EXPECT_EQ(without(0x6155a8, u32(0))[Money], -1);
	EXPECT_EQ(without(CAREER + 0xc, u32(0))[Money], -1);
	for (const Frame& f : {without(DISPLAY + 0x18, u32(0)), without(SMALL_MAP + 0x94, u32(3)), without(SMALL_MAP + 0x94, u32(-1)),
			 without(0x6b8dc0 + 0x20, NOT_A_NUMBER), without(0x6b8dc0 + 0x34, -1000.0f), without(CAR + 0x18, u32(0)), without(PLACE + 0x34, NOT_A_NUMBER),
			 without(PLACE + 0x28, 3.0f)})
	{
		EXPECT_EQ(f[Scene], 0);
		EXPECT_EQ(f[Painted], 0);
	}
}

TEST(GamePanels, MidnightClubTurnsItsMapWhenThePlayerWantsIt)
{
	constexpr u32 OPTIONS = 0x880000, CHOICE = OPTIONS + 0x128;
	for (const Game game : GAMES)
	{
		Midnight mem = Cruising(game);
		for (const float degrees : {0.0f, 45.5f, 90.0f, 179.0f})
		{
			PutCar(mem, CAR, PLACE, 0, 0, degrees);
			EXPECT_EQ(mem.Read()[Turned], std::lround(degrees * -10));
		}
		PutCar(mem, CAR, PLACE, 0, 0, -30);
		EXPECT_EQ(mem.Read()[Turned], 300);

		mem.Put(mem.At(0x6152b8), OPTIONS);
		for (u32 choice = 0; choice < 4; choice++)
			mem.Put<u32>(mem.At(0x6dab28) + choice * 4, choice >= 2);
		mem.Put<u32>(mem.At(0x6dab28) + 4 * 4, 1);
		for (const u32 choice : {0, 1, 2, 3, 4, -1})
		{
			mem.Put(CHOICE, choice);
			EXPECT_EQ(mem.Read()[Turned], choice == 2 || choice == 3 ? 0 : 300) << choice;
		}
		EXPECT_EQ(mem.Read()[Facing], 330);
	}
}

TEST(GamePanels, MidnightClubKnowsWhereHeIs)
{
	Midnight mem = Cruising();
	Frame f = mem.Read();
	EXPECT_EQ(f[Scene], 2);
	EXPECT_EQ(f[East], On(250));
	EXPECT_EQ(f[North], 0);
	EXPECT_EQ(f[Facing], 90);
	for (const float degrees : {0.0f, 180.0f, 270.0f, 359.8f})
	{
		PutCar(mem, CAR, PLACE, -500, 250, degrees);
		f = mem.Read();
		EXPECT_EQ(f[East], On(-500));
		EXPECT_EQ(f[North], On(250));
		EXPECT_EQ(f[Facing], static_cast<s32>(std::lround(degrees)) % 360);
	}
	mem.Put(SMALL_MAP + 0x94, 0);
	f = mem.Read();
	EXPECT_EQ(f[Scene], 1);
	EXPECT_EQ(f[East], static_cast<s32>(std::lround(-500 / 3000.0f * ROAD_MAP))) << "another city is larger";
}

namespace
{
	/// A race that the career has for him, from one of the starts in Atlanta.
	void AddRace(Midnight& mem, u32 number, s16 start, u8 city, s8 hookman, s8 club, float east, float north)
	{
		const u32 race = RACE_LIST + number * 0x4c, place = STARTS + start * 0x30;
		mem.Put(mem.At(RECORD + 0x7e0), RACE_LIST);
		mem.Put(mem.At(RECORD + 0x7e4), race + 0x4c);
		mem.Put(race + 2, start);
		mem.Put(race + 4, city);
		mem.Put(race + 5, hookman);
		mem.Put(race + 6, club);
		mem.Put(CITY_LIST + 0x4c + 0x20, STARTS);
		mem.Put(place + 0x14, east);
		mem.Put(place + 0x1c, -north);
	}

	/// A garage, a way to another city or a tournament, in the list for its kind.
	void AddPlace(Midnight& mem, u32 list, u8 kind, u8 city, const char* name, float east, float north)
	{
		const u32 pointers = PLACE_POINTERS + list * 0x100, place = pointers + 0x80;
		mem.Put(LISTS + list * 12, pointers);
		mem.Put(LISTS + list * 12 + 4, pointers + 4);
		mem.Put(LISTS + list * 12 + 8, pointers + 12); // there is room for three
		mem.Put(pointers, place);
		mem.Put(pointers + 4, 0xcdcdcdcd);
		mem.Put(pointers + 8, 0xcdcdcdcd);
		PutText(mem, place, name);
		mem.Put(place + 0xd, kind);
		mem.Put(place + 0xe, city);
		const u32 where = place + (mem.IsRemix() ? 0x38 : 0x34);
		mem.Put(where, east);
		mem.Put(where + 8, -north);
	}

	Midnight InTheCareer(Game game = GAME)
	{
		Midnight mem = Cruising(game);
		AddRace(mem, 0, 3, 1, -1, -1, 100, 200);
		AddRace(mem, 1, 4, 1, 2, -1, 300, -400);
		AddRace(mem, 2, 5, 1, -1, 3, -500, 0);
		AddRace(mem, 3, 6, 1, -1, 4, -600, 0);
		AddRace(mem, 4, 7, 2, -1, -1, 0, 0); // in another city
		AddPlace(mem, 0, 6, 1, "atl_garage", 50, 60);
		AddPlace(mem, 1, 5, 1, "atl_mover", 70, 80);
		AddPlace(mem, 2, 4, 1, "atl_cup", 90, 100);
		return mem;
	}

	std::map<std::string, Picture> PicturesIn(const Midnight& mem) { return PicturesOf(mem.game, mem); }
	using Rows = std::vector<std::array<float, 4>>;
	float Across(float place) { return static_cast<float>(On(place)); }
} // namespace

TEST(GamePanels, MidnightClubHasTokyoInTheRemix)
{
	for (const Game game : GAMES)
	{
		Midnight mem = InTheCareer(game);
		mem.Put<s32>(SMALL_MAP + 0x94, 3);
		const u32 borders = mem.At(0x6b8dc0) + 3 * 0x20;
		mem.Put(borders, -500.0f);
		mem.Put(borders + 4, 500.0f);
		mem.Put(borders + 0x10, -500.0f);
		mem.Put(borders + 0x14, 500.0f);
		const Frame f = mem.Read();
		EXPECT_EQ(f[Valid], 1);
		EXPECT_EQ(f[Scene], mem.IsRemix() ? 4 : 0);
		EXPECT_EQ(f[East], mem.IsRemix() ? ROAD_MAP / 4 : 0);
		mem.Put<s32>(SMALL_MAP + 0x94, 4);
		EXPECT_EQ(mem.Read()[Scene], 0) << "there is no such city";
	}
}

TEST(GamePanels, MidnightClubMarksWhereTheArrowLeads)
{
	for (const Game game : GAMES)
	{
		Midnight mem = InTheCareer(game);
		EXPECT_EQ(mem.Read()[Nearby], 0);
		mem.Put<s32>(mem.At(0x6113bc), 1);
		const Frame f = mem.Read();
		ASSERT_EQ(f[Nearby], 1);
		EXPECT_EQ(f[Points + 1] & 0xff, static_cast<s32>(RoadMark::Checkpoint) | static_cast<s32>(ROAD_GOAL));
		EXPECT_EQ(PointX(f[Points]), On(300));
		EXPECT_EQ(PointY(f[Points]), On(-400));
		for (const s32 none : {4, 5, 1000000})
		{
			mem.Put(mem.At(0x6113bc), none);
			EXPECT_EQ(mem.Read()[Nearby], 0) << "in another city, or nowhere";
		}
		mem.Put<s32>(mem.At(0x6113bc), -1);
		PutText(mem, mem.At(RECORD + 0x3c), "atl_cup");
		EXPECT_EQ(PointX(mem.Read()[Points]), On(90));
		PutText(mem, mem.At(RECORD + 0x3c), "atl_cups");
		EXPECT_EQ(mem.Read()[Nearby], 0);
		PutText(mem, mem.At(RECORD + 0x3c), "atl_mover");
		EXPECT_EQ(PointY(mem.Read()[Points]), On(80));
		mem.Put<u32>(RACE + 0x10, ORDERED);
		EXPECT_EQ(mem.Read()[Nearby], 0) << "in a race";
		mem.Put<u32>(RACE + 0x10, 1);
		mem.Put<u32>(mem.At(0x6152a8), 1);
		EXPECT_EQ(mem.Read()[Nearby], 0) << "outside the career";
	}
}

TEST(GamePanels, MidnightClubHasThePoliceWhoAreAfterHim)
{
	for (const Game game : GAMES)
	{
		Midnight mem = Cruising(game);
		mem.Put<u32>(mem.At(0x6142f0), 3);
		for (u32 i = 0; i < 3; i++)
		{
			const u32 one = POLICE + i * 0x1000;
			mem.Put(mem.At(0x707a68) + i * 4, one);
			mem.Put<u32>(one + 0x1c0, 6 + i);
			mem.Put(one + 0x218, DRIVER);
			mem.Put(one + 0xc, one + 0x800); // the driver, who has the car
			mem.Put(one + 0x24, 1.0f);
			mem.Put(one + 0x800 + 0x24, one + 0x400);
			PutCar(mem, one + 0x400, one + 0x500, 100.0f * i, 0, 180);
		}
		Frame f = mem.Read();
		EXPECT_EQ(f[Chase], ROAD_CHASE);
		EXPECT_EQ(f[Police], 2) << "the third one only drives around";
		EXPECT_EQ(Marks(f), (std::vector<Mark>{{0, 0, RoadMark::Police, 0xd4251e, 180}, {On(100), 0, RoadMark::Police, 0xd4251e, 180}}));
		mem.Put(POLICE + 0x218, Other(1));
		EXPECT_EQ(mem.Read()[Police], 1) << "after somebody else";
		const Midnight one_left = mem;
		for (const u32 nowhere : {0u, 0xcdcdcdcdu, u32(MEMORY_SIZE)})
		{
			for (const u32 pointer : {POLICE + 0x1000 + 0xc, POLICE + 0x1000 + 0x800 + 0x24})
			{
				mem = one_left;
				mem.Put(pointer, nowhere);
				f = mem.Read();
				EXPECT_EQ(f[Police], 1);
				EXPECT_EQ(f[Nearby], 0) << "without a car there is no place for him";
			}
		}
		mem.Put<u32>(mem.At(0x6142f0), 0xffffffff);
		EXPECT_EQ(mem.Read()[Chase], 0);
		mem.Put<u32>(mem.At(0x6142f0), 100000);
		EXPECT_EQ(mem.Read()[Valid], 1);
	}
}

TEST(GamePanels, MidnightClubPaintsItsMapAgainForAnotherRaceOrCar)
{
	const Midnight good = InTheCareer();
	const s32 before = good.Read()[Painted];
	EXPECT_NE(before, 0);
	Midnight mem = good;
	PutCar(mem, CAR, PLACE, 0, 0, 0);
	mem.Put(CLOCK + 0xc, 90.0f);
	mem.Put(SIMULATION + 0xb0, 20.0f);
	EXPECT_EQ(mem.Read()[Painted], before) << "that he drives on changes nothing";
	mem.Put(LISTS + 4, PLACE_POINTERS);
	EXPECT_EQ(mem.Read()[Painted], before) << "the game empties this list in every frame";
	const auto changes = [](const Midnight& from, u32 address, auto value) {
		Midnight other = from;
		other.Put(address, value);
		EXPECT_NE(other.Read()[Painted], from.Read()[Painted]) << std::hex << address;
	};
	changes(good, RECORD + 0x7e4, RACE_LIST + 0x4c);
	changes(good, LISTS, PLACE_POINTERS + 4);
	changes(good, MODEL + 4, u32(8));
	changes(good, SPEED_DIAL + 0x38, PICTURES);
	changes(good, REVS_DIAL + 0x38, PICTURES);
	changes(good, RACE + 0x10, u32(4));
	const Midnight race = InARace();
	changes(race, RACE + 0x24, u32(6));
	changes(race, GATES + 0x110, 7.0f);
	changes(race, SMALL_MAP + 0x98, 5);
	mem = race;
	mem.Put<s16>(PLAYER_ENTRY + 0x30, 3);
	EXPECT_EQ(mem.Read()[Painted], race.Read()[Painted]) << "the course stays while he drives it";
}

TEST(GamePanelArt, HasThePlacesOnTheMapOfMidnightClub)
{
	for (const Game game : GAMES)
	{
		Midnight mem = InTheCareer(game);
		EXPECT_EQ(Numbers(PicturesIn(mem).at("places")), (Rows{{Across(50), Across(60), 3, 0}, {Across(70), Across(80), 5, 0},
			{Across(90), Across(100), 4, 0}, {Across(100), Across(200), 0, 0}, {Across(300), Across(-400), 1, 0}, {Across(-500), 0, 2, 1},
			{Across(-600), 0, 2, 0}}));
		EXPECT_FALSE(PicturesIn(mem).contains("course"));
	}
	Midnight mem = InTheCareer();
	mem.Put<u32>(MODEL + 4, 1024);
	mem.Put<u32>(CLASSES + 1024 * 0x18 + 8, 3);
	EXPECT_EQ(Numbers(PicturesIn(mem).at("places"))[5][3], 0) << "no such car";
	mem = InTheCareer();
	const auto left = [&](u32 address, auto value) {
		Midnight other = mem;
		other.Put(address, value);
		const auto pictures = PicturesIn(other);
		return pictures.contains("places") ? Numbers(pictures.at("places")).size() : 0;
	};
	EXPECT_EQ(left(0x6152a8, u32(1)), 3u) << "outside the career";
	EXPECT_EQ(left(RECORD + 0x7e4, RACE_LIST - 4), 3u);
	EXPECT_EQ(left(RECORD + 0x7e4, RACE_LIST + 0x100000), 3u) << "too long a list";
	EXPECT_EQ(left(0x6154f4, u32(0)), 3u);
	EXPECT_EQ(left(RACE_LIST + 2, s16(-1)), 6u);
	EXPECT_EQ(left(STARTS + 3 * 0x30 + 0x14, NOT_A_NUMBER), 6u);
	EXPECT_EQ(left(LISTS + 4, PLACE_POINTERS), 7u) << "the game is filling the list anew";
	EXPECT_EQ(left(PLACE_POINTERS + 4, PLACE_POINTERS + 0x80), 7u) << "left there from a longer list";
	EXPECT_EQ(left(LISTS + 8, PLACE_POINTERS - 4), 6u);
	EXPECT_EQ(left(LISTS + 8, PLACE_POINTERS + 0x1000), 6u);
	EXPECT_EQ(left(PLACE_POINTERS, u32(0)), 6u);
	EXPECT_EQ(left(PLACE_POINTERS + 0x80 + 0xd, u8(3)), 6u);
	EXPECT_EQ(left(PLACE_POINTERS + 0x80 + 0xe, u8(2)), 6u) << "in another city";
	EXPECT_EQ(left(DISPLAY + 0x14, u32(0)), 4u);
	EXPECT_EQ(left(RACE + 0x10, u32(7)), 0u) << "a race has other marks";
	EXPECT_EQ(left(PLAYERS + 0x28, u32(2)), 0u);
}

TEST(GamePanelArt, HasEitherThePlacesOrTheCourseOfMidnightClub)
{
	// The one it has none of goes from the page, and is not looked for again and again.
	const auto check = [](const Midnight& mem, const std::string& none) {
		constexpr Parts both = DISC_PART << 1 | DISC_PART << 2;
		std::vector<Snapshot> shots = TexturesInMemory(mem.game, both);
		CaptureMain(shots, mem.Bytes());
		Collector out;
		EXPECT_EQ(PublishTextures(shots, out.Sink()), both);
		EXPECT_EQ(out.pictures.size(), 1u);
		EXPECT_EQ(out.gone, std::vector<std::string>{none});
	};
	check(InTheCareer(), "course");
	check(InARace(), "places");
}

TEST(GamePanelArt, HasTheCourseOfAMidnightClubRace)
{
	Midnight mem = InARace();
	const Rows course = {{0, Across(500), 0, 0}, {Across(100), Across(300), 0, 0}, {Across(200), Across(100), 0, 0}, {Across(300), Across(-100), 0, 0},
		{Across(400), Across(-300), 0, 0}};
	EXPECT_EQ(Numbers(PicturesIn(mem).at("course")), course);
	EXPECT_FALSE(PicturesIn(mem).contains("places"));
	mem.Put<u32>(RACE + 0x664, 1);
	EXPECT_EQ(Numbers(PicturesIn(mem).at("course"))[4][2], 1) << "the finish";
	mem.Put(GATES + 0x118, NOT_A_NUMBER);
	EXPECT_EQ(Numbers(PicturesIn(mem).at("course")).size(), 4u);
	for (const u32 wrong : {0, 129, -1})
	{
		mem.Put(RACE + 0x24, wrong);
		EXPECT_FALSE(PicturesIn(mem).contains("course"));
	}
}

// ---- Pictures -------------------------------------------------------------------------------------------------------------

namespace
{
	constexpr u32 SOLID = 0x80ffffff; // as the GS has it

	/// A palette with nothing but white in its last colour, or another one.
	std::vector<u8> PaletteWith(int depth, u32 colour = SOLID)
	{
		std::vector<u8> palette(4 << depth);
		std::memcpy(&palette[palette.size() - 4], &colour, 4);
		return palette;
	}

	/// As UploadPixels, for a picture of 16 colours that the game sends as one of 32 bits.
	std::vector<u8> UploadPixels32(GSLocalMemory& mem, int size, int (*index)(int x, int y, int depth))
	{
		const u32 buffer = std::max(1, size / 64), sent_buffer = std::max(1, size / 2 / 64);
		for (int i = 0; i < size * size; i++)
			mem.WritePixel4(i % size, i / size, index(i % size, i / size, 4), 0, buffer);
		std::vector<u8> bytes(size * size / 2);
		for (int i = 0; i < size * size / 8; i++)
		{
			const u32 value = mem.ReadPixel32(i % (size / 2), i / (size / 2), 0, sent_buffer);
			std::memcpy(&bytes[i * 4], &value, 4);
		}
		return bytes;
	}

	bool IsWhite(u32 pixel) { return (pixel & 0xfffcfcfc) == 0xfffcfcfc; }

	void PutBytes(GuestMemory& mem, u32 address, const std::vector<u8>& bytes) { std::ranges::copy(bytes, mem.Bytes().begin() + address); }

	/// One of the pictures that come from the disc while the game runs, in a block of its own.
	void PutStreamed(GuestMemory& mem, u32 record, u32 block, const std::vector<u8>& pixels, const std::vector<u8>& palette)
	{
		mem.Put(record + 0x48, block);
		mem.Put(block + 8, record + 0x48);
		mem.Put(block + 12, static_cast<u32>(pixels.size() + palette.size()));
		PutBytes(mem, block + 0x90, pixels);
		PutBytes(mem, block + 0x90 + static_cast<u32>(pixels.size()), palette);
	}

	/// One of the other pictures, with its colours and its pixels after its record.
	void PutPicture(GuestMemory& mem, u32 record, int size, int depth, const std::vector<u8>& pixels, u32 colour = SOLID)
	{
		mem.Put<u16>(record + 0x88, size);
		mem.Put<u16>(record + 0x8a, size);
		mem.Put(record + 0x90, record + 0x100);
		mem.Put(record + 0x94, record + 0x600);
		mem.Put<u32>(record + 0x100, (1 << depth) << 16 | 1);
		PutBytes(mem, record + 0x110, PaletteWith(depth, colour));
		mem.Put(record + 0x608, record + 0x700);
		PutBytes(mem, record + 0x700, pixels);
	}

	u32 PixelAt(const Picture& picture, int x, int y) { return picture.pixels[y * picture.width + x]; }

	/// The city with a square in the upper left quarter of its picture, which is stored upside down.
	Midnight WithACity(Game game = GAME)
	{
		Midnight mem = Cruising(game);
		GSLocalMemory gs;
		mem.Put(mem.At(0x7032e4), PICTURES);
		mem.Put<u32>(PICTURES + 8, 3);
		mem.Put(PICTURES + 12, PICTURES + 0x100);
		mem.Put(PICTURES + 0x104, PICTURES + 0x200);
		mem.Put(PICTURES + 0x108, PICTURES + 0x300);
		PutStreamed(mem, PICTURES + 0x200, 0xa00000, UploadPixels(gs, 256, 256, 8, [](int x, int y, int) { return x < 128 && y >= 128 ? 255 : 0; }),
			PaletteWith(8));
		return mem;
	}
} // namespace

TEST(GamePanelArt, DrawsTheCitiesOfMidnightClub)
{
	for (const Game game : GAMES)
	{
		const Picture city = PicturesIn(WithACity(game)).at("city");
		ASSERT_EQ(city.width, 1024);
		ASSERT_EQ(city.height, 1024);
		EXPECT_TRUE(IsWhite(PixelAt(city, 256, 256)));
		EXPECT_EQ(PixelAt(city, 768, 256), 0u);
		EXPECT_EQ(PixelAt(city, 256, 768), 0u);
	}
	// A city that is wider than it is high has nothing above and below.
	Midnight mem = WithACity();
	mem.Put(0x6b8dc0 + 0x20 + 0x10, -500.0f);
	mem.Put(0x6b8dc0 + 0x20 + 0x14, 500.0f);
	const Picture city = PicturesIn(mem).at("city");
	EXPECT_EQ(PixelAt(city, 256, 240), 0u);
	EXPECT_TRUE(IsWhite(PixelAt(city, 256, 300)));
	EXPECT_EQ(PixelAt(city, 256, 520), 0u);

	const auto without = [](u32 address, auto value) {
		Midnight other = WithACity();
		other.Put(address, value);
		EXPECT_FALSE(PicturesIn(other).contains("city")) << std::hex << address;
	};
	without(0x7032e4, u32(0));
	without(PICTURES + 8, u32(1));
	without(PICTURES + 0x104, u32(0));
	without(PICTURES + 0x248, u32(0)); // not loaded
	without(0xa00008, u32(0)); // or still being loaded
	without(0xa0000c, u32(65536));
	without(SMALL_MAP + 0x94, u32(3));
	without(SMALL_MAP + 0x98, u32(63));
	without(SMALL_MAP + 0x98, u32(2)); // the picture of a closed course, which is not there
	without(0x6b8dc0 + 0x20, NOT_A_NUMBER);
	mem = WithACity();
	mem.Put(PICTURES + 0x248, MEMORY_SIZE - 0x1000);
	mem.Put(MEMORY_SIZE - 0x1000 + 8, PICTURES + 0x248);
	mem.Put<u32>(MEMORY_SIZE - 0x1000 + 12, 0x20000);
	EXPECT_FALSE(PicturesIn(mem).contains("city")) << "beyond the end of memory";
}

TEST(GamePanelArt, HasTheDialsOfMidnightClub)
{
	GSLocalMemory gs;
	const auto corner = [](int x, int y, int) { return x < 32 && y < 32 ? 255 : 0; };
	const std::vector<u8> pixels = UploadPixels(gs, 128, 128, 8, corner);
	for (const Game game : GAMES)
	{
		Midnight mem = Cruising(game);
		mem.Put(SPEED_DIAL + 0x38, 0xa00000);
		mem.Put(REVS_DIAL + 0x38, 0xa10000);
		PutPicture(mem, 0xa00000, 128, 8, pixels);
		PutPicture(mem, 0xa10000, 128, 8, pixels, 0x800000ff);
		const auto pictures = PicturesIn(mem);
		for (const auto& [name, colour] : {std::pair{"speedometer", 0xffffffffu}, {"tachometer", 0xffff0000u}})
		{
			const Picture& dial = pictures.at(name);
			ASSERT_EQ(dial.width, 512);
			ASSERT_EQ(dial.height, 512);
			EXPECT_EQ(PixelAt(dial, 40, 512 - 40), colour) << "the lowest row comes first";
			EXPECT_EQ(PixelAt(dial, 40, 40), 0u);
		}
	}
	const auto without = [&](u32 address, auto value) {
		Midnight mem = Cruising();
		mem.Put(SPEED_DIAL + 0x38, 0xa00000);
		PutPicture(mem, 0xa00000, 128, 8, pixels);
		ASSERT_TRUE(PicturesIn(mem).contains("speedometer"));
		mem.Put(address, value);
		EXPECT_FALSE(PicturesIn(mem).contains("speedometer")) << std::hex << address;
	};
	without(SPEED_DIAL + 0x38, u32(0));
	without(0xa00088, u16(256));
	without(0xa0008a, u16(64));
	without(0xa00090, u32(0));
	without(0xa00094, u32(0));
	without(0xa00608, u32(0));
	without(0xa00608, u32(MEMORY_SIZE - 0x100));
	without(0xa00100, u32(0x100001)); // of 16 colours
	without(PLAYERS + 0x28, u32(2));
}

TEST(GamePanelArt, HasTheSignsOfMidnightClub)
{
	GSLocalMemory gs;
	Midnight mem = Cruising();
	const auto full = [](int, int, int) { return 15; };
	u32 at = 0xa00000;
	for (const auto& [place, size] : {std::pair{0x9c, 16}, {0xa0, 32}, {0xa4, 32}, {0xa8, 16}})
	{
		mem.Put(SMALL_MAP + place, at);
		// The small ones are sent as they are.
		PutStreamed(mem, at, at + 0x100, size == 16 ? std::vector<u8>(128, 0xff) : UploadPixels32(gs, size, full), PaletteWith(4));
		at += 0x1000;
	}
	const Picture signs = PicturesIn(mem).at("signs");
	ASSERT_EQ(signs.width, 5 * 96);
	ASSERT_EQ(signs.height, 96);
	const u32 colours[] = {0xffffffff, 0xffffff54, 0xffffffff, 0xffffff4d, 0xff808080};
	for (int i = 0; i < 5; i++)
		EXPECT_EQ(PixelAt(signs, i * 96 + 48, 48), colours[i]) << i;
	mem.Put(SMALL_MAP + 0xa4, 0);
	EXPECT_FALSE(PicturesIn(mem).contains("signs"));
}

TEST(GamePanelArt, HasTheLettersOfMidnightClub)
{
	constexpr u32 FONT = 0xb00000, GLYPHS = 0xb01000, SHEETS = 0xb02000;
	GSLocalMemory gs;
	Midnight good = Cruising();
	good.Put(STANDINGS + 0x90, FONT);
	good.Put(FONT, SHEETS);
	good.Put<u16>(FONT + 4, 2);
	good.Put(FONT + 0x64, GLYPHS);
	good.Put<u32>(FONT + 0x68, 3);
	struct Glyph
	{
		u32 character;
		u8 left, top, width, height;
		s8 up;
	};
	// The second letter begins the second picture.
	constexpr Glyph glyphs[] = {{'1', 0, 0, 10, 24, -20}, {'0', 0, 0, 20, 24, -20}, {'2', 30, 0, 20, 24, -20}};
	for (u32 i = 0; i < std::size(glyphs); i++)
	{
		good.Put(GLYPHS + i * 12, glyphs[i].character);
		for (u32 b = 0; b < 5; b++)
			good.Put<u8>(GLYPHS + i * 12 + 4 + b, reinterpret_cast<const u8*>(&glyphs[i].left)[b]);
	}
	for (u32 i = 0; i < 2; i++)
	{
		good.Put(SHEETS + i * 4, 0xb10000 + i * 0x10000);
		PutPicture(good, 0xb10000 + i * 0x10000, 128, 4,
			i ? UploadPixels32(gs, 128, [](int x, int y, int) { return x < 20 && y < 24 ? 15 : 0; }) :
				UploadPixels32(gs, 128, [](int x, int y, int) { return x < 10 && y < 24 ? 15 : 0; }));
	}
	const Picture letters = PicturesIn(good).at("letters");
	ASSERT_EQ(letters.width, 12 * 46 * 3);
	const auto alpha = [&](int cell, int x, int y) { return PixelAt(letters, cell * 46 * 3 + x * 3 + 1, y * 3 + 1) >> 24; };
	EXPECT_EQ(alpha(0, 15, 12), 255u) << "from the second picture";
	EXPECT_EQ(alpha(1, 5, 12), 255u);
	EXPECT_EQ(alpha(1, 15, 12), 0u) << "from the first one";
	EXPECT_EQ(alpha(1, 5, 1), 0u) << "above it";
	EXPECT_EQ(alpha(2, 10, 12), 0u) << "nothing is drawn there";
	EXPECT_EQ(alpha(3, 10, 12), 0u) << "a letter that the font does not have";
	EXPECT_FALSE(PicturesIn(good).contains("digits"));

	const auto without = [&](u32 address, auto value) {
		Midnight mem = good;
		mem.Put(address, value);
		EXPECT_FALSE(PicturesIn(mem).contains("letters")) << std::hex << address;
	};
	without(DISPLAY + 0x54, u32(0));
	without(STANDINGS + 0x90, u32(0));
	without(FONT, u32(0));
	without(FONT + 4, u16(0));
	without(FONT + 0x64, u32(0));
	without(FONT + 0x68, u32(256));
	without(SHEETS + 4, u32(0));
	Midnight mem = good;
	mem.Put<u8>(GLYPHS + 4, 125); // beyond the edge of its picture
	const Picture some = PicturesIn(mem).at("letters");
	EXPECT_EQ(PixelAt(some, 46 * 3 + 16, 37) >> 24, 0u);
	mem = good;
	for (u32 i = 0; i < 5; i++)
		mem.Put(SHEETS + i * 4, 0xb10000);
	mem.Put<u16>(FONT + 4, 5);
	EXPECT_FALSE(PicturesIn(mem).contains("letters")) << "more pictures than a font has";
}

// ---- The game's own display -----------------------------------------------------------------------------------------------

namespace
{
	/// Where each part of the display has the function that draws it, and that function.
	struct Part
	{
		u32 items, entry, draws;
	};
	constexpr u32 NOTHING = 0x278a60;
	constexpr u32 RACE_NUMBERS = Bit(Item::Rank) | Bit(Item::Lap) | Bit(Item::Times);
	constexpr Part PARTS[] = {{Bit(Item::Map), 0x6217a8, 0x2855e0}, {Bit(Item::Speed), 0x621ed0, 0x294480}, {Bit(Item::Speed), 0x622190, 0x298ab0},
		{Bit(Item::Speed), 0x6213f0, 0x2799b0}, {Bit(Item::Speed), 0x621980, 0x28a1b8}, {Bit(Item::Speed), 0x621b20, 0x28bbb8},
		{Bit(Item::Speed), 0x622258, 0x29a368}, {Bit(Item::Health), 0x6210a0, 0x274d70}, {RACE_NUMBERS, 0x621be8, 0x28d510},
		{RACE_NUMBERS, 0x620fd8, 0x273f70}, {RACE_NUMBERS, 0x621d10, 0x291a10}, {RACE_NUMBERS, 0x621540, 0x27b1d0}};

	Midnight WithItsDisplay(Game game = GAME)
	{
		Midnight mem = InARace(game);
		for (const Part& part : PARTS)
			mem.Put(mem.At(part.entry), mem.At(part.draws));
		return mem;
	}
} // namespace

TEST(GamePanels, MidnightClubsGaugesLeaveTheScreenAndComeBack)
{
	for (const Game game : GAMES)
	{
		ExpectTheReaderDoesNotNotice(game, WithItsDisplay(game).Bytes());
		for (const u32 items : {Bit(Item::Map), Bit(Item::Speed), Bit(Item::Health), RACE_NUMBERS, Bit(Item::Rank), Bit(Item::Other)})
		{
			Midnight mem = WithItsDisplay(game);
			OwnDisplay display;
			display.Update(game, mem.Bytes(), items, false);
			for (const Part& part : PARTS)
			{
				u32 draws;
				std::memcpy(&draws, &mem.Bytes()[mem.At(part.entry)], 4);
				EXPECT_EQ(draws, mem.At((part.items & items) == part.items ? NOTHING : part.draws)) << std::hex << part.entry << " " << items;
			}
		}
	}
}

TEST(GamePanels, MidnightClubsRaceKeepsItsNumbersWhereThePageHasNone)
{
	Midnight mem = WithItsDisplay();
	mem.Put(RACE + 0x10, CAPTURE_THE_FLAG);
	OwnDisplay().Update(GAME, mem.Bytes(), ~Bit(Item::Other), false);
	for (const Part& part : PARTS)
	{
		u32 draws;
		std::memcpy(&draws, &mem.Bytes()[part.entry], 4);
		EXPECT_EQ(draws, part.items == RACE_NUMBERS ? part.draws : NOTHING) << std::hex << part.entry;
	}
}

TEST(GamePanels, MidnightClubsGaugesComeBackInAStateThatWasSavedWithoutThem)
{
	Midnight mem = WithItsDisplay();
	const std::vector<u8> before = mem.Bytes();
	OwnDisplay().Update(GAME, mem.Bytes(), ~0u, false);
	ASSERT_NE(mem.Bytes(), before);
	OwnDisplay display = AfterLoading();
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), 0, false));
	EXPECT_EQ(mem.Bytes(), before);
}

TEST(GamePanels, MidnightClubsGaugesStayInAnotherProgram)
{
	for (const Part& part : PARTS)
	{
		Midnight mem = WithItsDisplay();
		mem.Put(part.entry, part.draws + 8);
		const std::vector<u8> before = mem.Bytes();
		OwnDisplay display;
		EXPECT_FALSE(display.Update(GAME, mem.Bytes(), ~0u, false));
		EXPECT_EQ(mem.Bytes(), before);
	}
}
