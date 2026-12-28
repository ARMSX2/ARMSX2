// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The panel of the Need for Speed games.

#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"
#include "NeedForSpeedTestSupport.h"

#include <cmath>
#include <tuple>

using namespace GamePanelTest;

namespace
{
	const Edition EDITIONS[] = {{"UnitedStates", Game::Underground2, {{0, 0}}},
		{"Europe", Game::Underground2Europe,
			{{0x475758, 0x46b890}, {0x4acd84, 0x4a2b84}, {0x5711dc, 0x566fec}, {0x571f38, 0x567d50}, {0x573458, 0x569210}}}};

	constexpr u32 CAR = 0x810000, RESULT = 0x820000, MODEL = 0x830000, DISPLAY = 0x840000, GAUGES = 0x850000, MANAGER = 0x860000;
	constexpr u32 BODY = 0x861000, ENGINE = 0x862000;
	constexpr u32 MAP = 0x870000, MAP_TRACK = 0x871000, ITEMS = 0x872000, CARS = 0x880000, RIVALS = 0x881000;
	constexpr u32 RACE = 0x890000, RACERS = 0x891000, TURNINGS = 0x8a0000, ROADS = 0x8b0000;
	constexpr u32 SHOWN = PLAYER + 0x260;

	constexpr u32 Gauge(u32 place) { return GAUGES + place * 0x20; }

	/// A place on the made-up map, which is 1000 m wide, as the frame has it.
	s32 At(float metres) { return static_cast<s32>(std::lround((metres / 1000 - 0.5f) * ROAD_MAP)); }

	/// Adds a mark to the front of the map's list. The kinds are the game's own numbers.
	u32 AddItem(GuestMemory& mem, int number, u32 kind, float east, float north)
	{
		const u32 item = ITEMS + number * 0x100, look = item + 0x40, image = item + 0x60, drawn = item + 0xa0;
		mem.Put(item, *reinterpret_cast<const u32*>(&mem.Bytes()[MAP]));
		mem.Put(MAP, item);
		mem.Put<u32>(item + 8, 100 + number);
		mem.Put(item + 12, east);
		mem.Put(item + 16, north);
		mem.Put(item + 0x1c, look);
		mem.Put(look, image);
		mem.Put(look + 4, kind);
		mem.Put<u32>(image + 0x24, 0x25559384);
		mem.Put(image + 0x2c, drawn);
		mem.Put<u32>(drawn, 0x33); // blue
		mem.Put<u32>(drawn + 4, 0x22);
		mem.Put<u32>(drawn + 8, 0x11);
		mem.Put(drawn + 0x20, 140.0f);
		return item;
	}
	constexpr u32 PICTURE_NAME = 0x60 + 0x24, SCREEN_HEIGHT = 0xa0 + 0x20;

	/// A car in the list of all, which a mark finds by its number.
	u32 AddCar(GuestMemory& mem, int index, u16 id, float east, float north)
	{
		const u32 car = RIVALS + index * 0x1000;
		mem.Put<u32>(CARS + 0x18, index + 1);
		mem.Put(CARS + 0x1c + index * 4, car);
		mem.Put(car + 10, id);
		mem.Put<u8>(car + 0x570, 1);
		mem.Put(car + 0x50, east);
		mem.Put(car + 0x54, north);
		return car;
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

	constexpr u32 POINT = 0x38, FIRST_POINT = 0x8c;
	u32 PointOf(u32 road, u32 index) { return ROADS + road * 0x1000 + FIRST_POINT + index * POINT; }

	/// Adds a turning to a point of a road, and says which it is.
	u32 AddTurning(GuestMemory& mem, u32 number, u32 road, u32 index, u32 to_road, u32 to_index, u32 kind)
	{
		const u32 at = TURNINGS + number * 0x20;
		mem.Put<s16>(at + 4, to_index);
		mem.Put<s16>(at + 6, index);
		mem.Put<s16>(at + 8, to_road);
		mem.Put<s16>(at + 10, road);
		mem.Put<u32>(at + 12, kind);
		mem.Put<u16>(PointOf(road, index) + 0x1c, number);
		return number;
	}

	std::vector<std::pair<s32, s32>> Way(const Frame& f)
	{
		std::vector<std::pair<s32, s32>> way;
		for (s32 i = 0; i < f[Route]; i++)
			way.emplace_back(PointX(f[Points + ROUTE_AT + i]), PointY(f[Points + ROUTE_AT + i]));
		return way;
	}

	constexpr u32 PACK = 0x900000, OTHER_PACK = 0x901000, HEADER = 0x902000, TABLE = 0x903000, ENTRY = 0x904000;
	constexpr u32 PIXELS = 0x910000, PALETTE = 0x960000;

	constexpr u64 WITH_ALL = 0xc000000840641;

	class Underground2 : public EachEdition
	{
	protected:
		/// In the city, at (600, 300) of a map that starts at (0, 1000), facing north.
		GuestMemory InTheCity() const
		{
			GuestMemory mem;
			mem.Put<u32>(Own(0x5216f4), 6);
			mem.Put<u32>(Own(0x548624), 1);
			mem.Put<u32>(Own(0x510d50), 1);
			mem.Put<u32>(Own(0x548600), 4000);
			mem.Put<u32>(Own(0x573848), PLAYER);
			mem.Put<u32>(Own(0x5738f0), MANAGER);
			mem.Put<u32>(MANAGER, 4);
			mem.Put<u32>(PLAYER + 4, CAR);
			mem.Put<u32>(PLAYER + 0x9c0, DISPLAY);
			mem.Put<u64>(SHOWN, 0xc008200160041);
			mem.Put<u32>(CAR + 0x18, PLAYER);
			mem.Put<u32>(CAR + 0x1c, RESULT);
			mem.Put<u32>(CAR + 0x14, 0x5486b0);
			mem.Put<u32>(CAR + 0x10, 0x5486c0);
			mem.Put<u32>(CAR + 0x20, MODEL);
			mem.Put(MODEL + 0x1f4, 7000.0f);
			mem.Put(MODEL + 0x1f8, 8000.0f);
			mem.Put(CAR + 0x50, 600.0f);
			mem.Put(CAR + 0x54, 300.0f);
			mem.Put<u16>(CAR + 0x424, 0x4000);
			mem.Put(CAR + 0x448, 30.0f);
			mem.Put<u32>(CAR + 0x44c, 4);
			mem.Put(CAR + 0x458, 5000.0f);
			mem.Put<u32>(CAR + 0x46c, 4000);
			mem.Put<u32>(CAR + 0x474, 1000);
			mem.Put<u32>(RESULT, CAR);
			mem.Put<u32>(Own(0x4f9a64), 1234);
			mem.Put<u8>(Own(0x4fb4e8), 1);

			mem.Put<u32>(DISPLAY + 0x7c, Own(0x475758));
			mem.Put<u64>(DISPLAY, 0xc008200120041);
			for (const auto& [place, bits] : std::initializer_list<std::pair<u32, u64>>{{0x10, 0x10000060}, {0x14, 0x10000060},
					 {0x20, 0x4000000000000}, {0x18, 0x200}, {0x34, 0x508}, {0x38, 0x800000}, {0x78, 0x8000000000000}, {0x54, 1}})
			{
				mem.Put<u32>(DISPLAY + place, Gauge(place));
				mem.Put<u32>(Gauge(place) + 8, 0x48eb78);
				mem.Put<u64>(Gauge(place) + 0x10, bits);
				mem.Put<u64>(Gauge(place) + 0x18, 0xc008200120041);
			}

			mem.Put<u32>(Own(0x5711dc), MAP);
			mem.Put<u32>(MAP, MAP); // no marks yet
			mem.Put<u32>(MAP + 0x14, MAP_TRACK);
			mem.Put<u32>(Own(0x573458), MAP_TRACK);
			mem.Put<s16>(MAP_TRACK + 0x8a, 4000);
			mem.Put(MAP_TRACK + 0xac, 0.0f);
			mem.Put(MAP_TRACK + 0xb0, 1000.0f);
			mem.Put(MAP_TRACK + 0xb4, 1000.0f);
			mem.Put<u32>(Own(0x5737e0), CARS);
			return mem;
		}

		/// The second of three cars, in the second of four laps.
		GuestMemory InARace() const
		{
			GuestMemory mem = InTheCity();
			mem.Put<u32>(Own(0x548614), 1);
			mem.Put<u32>(Own(0x573a28), RACE);
			mem.Put<u32>(RACE + 0x24, 3);
			mem.Put<u32>(RACE + 0xbe8, 4);
			mem.Put<u32>(Own(0x5725e0), 400000);
			mem.Put<u8>(RESULT + 9, 1);
			mem.Put<u8>(RESULT + 10, 2);
			mem.Put<u32>(RESULT + 0x30, 400000 - 4 * 12345);
			mem.Put<u32>(RESULT + 0x6c, 4 * 65432);
			const u32 table = Gauge(0x38);
			mem.Put<u64>(table + 0x18, 0x800000);
			mem.Put<u32>(table + 0x170, 4);
			const char* const names[] = {"Scott", "Someone", "A name of more than sixteen"};
			for (u32 i = 0; i < 3; i++)
			{
				// The rows are not in the order of the race.
				const u32 row = table + 0x20 + (2 - i) * 0x34, racer = RACERS + i * 0x100;
				mem.Put<u32>(table + 0x158 + i * 4, 2 - i);
				mem.Put<u32>(row, i + 1);
				mem.Put<s32>(row + 8, (s32(i) - 1) * 4 * 1500);
				std::strcpy(reinterpret_cast<char*>(&mem.Bytes()[row + 12]), names[i]);
				mem.Put<u32>(RACE + 0xbd0 + i * 4, racer);
			}
			return mem;
		}

		/// Road 0 goes east at 300 m north and ends in road 1, which goes on to the east. From its middle a turning leads north,
		/// to the far end of road 2, whose points come from there.
		GuestMemory WithARoute() const
		{
			GuestMemory mem = InTheCity();
			mem.Put<u32>(Own(0x57345c), TURNINGS);
			mem.Put<u32>(Own(0x573460), 10);
			const auto road = [&](u32 number, float east, float north, float x, float y) {
				mem.Put<u32>(Own(0x52e0dc) + number * 4, ROADS + number * 0x1000);
				mem.Put<s16>(ROADS + number * 0x1000 + 0x34, 5);
				for (u32 i = 0; i < 5; i++)
				{
					mem.Put(PointOf(number, i), east + x * i);
					mem.Put(PointOf(number, i) + 4, north + y * i);
					mem.Put<u32>(PointOf(number, i) + 0xc, 0xabcd0000 | number);
					mem.Put<u32>(PointOf(number, i) + 0x1c, 0xffffffff);
				}
			};
			road(0, 500, 300, 20, 0);
			road(1, 600, 300, 20, 0);
			road(2, 650, 500, 0, -40);
			constexpr u32 forward = 0, backward = 1 << 18, turns = 1 << 23, end = 2, crossing = 4;
			AddTurning(mem, 1, 0, 4, 1, 0, forward | end);
			AddTurning(mem, 2, 1, 1, 0, 2, forward | crossing); // he comes by it
			AddTurning(mem, 3, 1, 2, 2, 4, forward | turns | crossing); // and takes this one
			AddTurning(mem, 4, 1, 4, 0, 0, backward | end);
			mem.Put<u32>(Own(0x4fb43c), 1);
			mem.Put<u32>(Own(0x4acd84), 2);
			mem.Put<u32>(Own(0x4ae460), PointOf(0, 0));
			mem.Put<u32>(Own(0x4ae464), PointOf(2, 1));
			mem.Put<u16>(Own(0x4ae460) + 0x38, 2);
			mem.Put<u16>(Own(0x4ae460) + 0x3a, 0x2000 | 3);
			mem.Put<u8>(Own(0x4ae460) + 0xb9, 2);
			return mem;
		}

		GuestMemory WithAllGauges() const
		{
			GuestMemory mem = InARace();
			mem.Put(SHOWN, WITH_ALL);
			mem.Put(DISPLAY, WITH_ALL);
			return mem;
		}

		/// The map is in the second pack of the list.
		GuestMemory WithTheMap(GSLocalMemory& gs) const
		{
			GuestMemory mem;
			mem.Put<u32>(Own(0x548600), 4001);
			mem.Put(Own(0x56fa58), OTHER_PACK);
			mem.Put(OTHER_PACK, PACK);
			mem.Put<u32>(PACK, Own(0x56fa58));
			PutText(mem, OTHER_PACK + 8, "TRACKMAP4000");
			PutText(mem, PACK + 8, "TRACKMAP4001");
			mem.Put(PACK + 0x70, HEADER);
			mem.Put(HEADER + 0x70, PACK);
			mem.Put(HEADER + 0x74, TABLE);
			mem.Put(TABLE + 4, ENTRY);
			PutText(mem, ENTRY + 0xc, "TRACKMAP4001");
			mem.Put<u16>(ENTRY + 0x44, 512);
			mem.Put<u16>(ENTRY + 0x46, 512);
			mem.Put<u8>(ENTRY + 0x4a, 8);
			mem.Put(ENTRY + 0x70, PIXELS);
			mem.Put(ENTRY + 0x74, PALETTE);
			const std::vector<u8> pixels = UploadPixels(gs, 512, 512, 8), palette = LinearPalette(8);
			std::copy(pixels.begin(), pixels.end(), mem.Bytes().begin() + PIXELS);
			std::copy(palette.begin(), palette.end(), mem.Bytes().begin() + PALETTE);
			return mem;
		}
	};
} // namespace

INSTANTIATE_TEST_SUITE_P(GamePanels, Underground2, testing::ValuesIn(EDITIONS), NameOfEdition);

TEST_P(Underground2, ReadsTheCarInTheCity)
{
	const Frame f = InTheCity().Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Speed], 108);
	EXPECT_EQ(f[Miles], 0);
	EXPECT_EQ(f[Gear], 3);
	EXPECT_EQ(f[Revs], 5000);
	EXPECT_EQ(f[RedLine], 7000);
	EXPECT_EQ(f[DialEnd], 8000);
	EXPECT_EQ(f[Nitrous], 250);
	EXPECT_EQ(f[Turbo], 0);
	EXPECT_EQ(f[Money], 1234);
	EXPECT_EQ(f[Shown], 0);
	EXPECT_EQ(f[Scene], 4000);
	EXPECT_EQ(f[East], At(600));
	EXPECT_EQ(f[North], At(300));
	EXPECT_EQ(f[Facing], 0);
}

TEST_P(Underground2, TurnsThePlayerFromEastAgainstTheClock)
{
	GuestMemory mem = InTheCity();
	mem.Put<u16>(CAR + 0x424, 0);
	EXPECT_EQ(mem.Read(GAME)[Facing], 90);
	mem.Put<u16>(CAR + 0x424, 0x8000);
	EXPECT_EQ(mem.Read(GAME)[Facing], 270);
	mem.Put<u16>(CAR + 0x424, 0xc000);
	EXPECT_EQ(mem.Read(GAME)[Facing], 180);
}

TEST_P(Underground2, TurnsItsMapWhenThePlayerWantsIt)
{
	const u32 IN_RACES = Own(0x4fb4e9), IN_THE_CITY = Own(0x4fb4ea);
	const auto turned = [this](GuestMemory mem, u32 option, u8 value, u16 heading) {
		mem.Put(option, value);
		mem.Put(CAR + 0x424, heading);
		return mem.Read(GAME)[Turned];
	};
	for (const auto& [mem, own, other] : {std::tuple(InTheCity(), IN_THE_CITY, IN_RACES), {InARace(), IN_RACES, IN_THE_CITY}})
	{
		EXPECT_EQ(turned(mem, own, 2, 0x4000), 0);
		EXPECT_EQ(turned(mem, own, 2, 0), -900) << "to the east";
		EXPECT_EQ(turned(mem, own, 2, 0x6000), 450);
		EXPECT_EQ(turned(mem, own, 2, 0x4123), 16);
		EXPECT_EQ(turned(mem, own, 1, 0), 0) << "the north stays on top";
		EXPECT_EQ(turned(mem, other, 2, 0), 0);
	}
}

TEST_P(Underground2, HasTheGamesUnitsAndGears)
{
	GuestMemory mem = InTheCity();
	mem.Put<u8>(Own(0x4fb4e8), 0);
	mem.Put<u32>(CAR + 0x44c, 1);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Miles], 1);
	EXPECT_EQ(f[Speed], 67);
	EXPECT_EQ(f[Gear], NEUTRAL);
	mem.Put<u32>(CAR + 0x44c, 0);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Gear], 0);
}

TEST_P(Underground2, ShowsATurboAndABottleOnlyInACarThatHasThem)
{
	GuestMemory mem = InTheCity();
	mem.Put<u32>(CAR + 0x46c, 0);
	mem.Put<u32>(CAR + 0x28, 1);
	mem.Put<u32>(CAR + 0x34, BODY);
	mem.Put<u32>(BODY + 0x48, ENGINE);
	mem.Put(ENGINE + 0x98, 1.0f);
	mem.Put(ENGINE + 0x9c, -0.5f);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Nitrous], -1);
	EXPECT_EQ(f[Turbo], 1);
	EXPECT_EQ(f[Boost], -500);
	mem.Put(ENGINE + 0x98, 0.0f);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Turbo], 0);
	EXPECT_EQ(f[Boost], 0);
}

TEST_P(Underground2, MarksWhatTheGameHasOnItsMap)
{
	GuestMemory mem = InTheCity();
	AddItem(mem, 0, 1, 1, 1); // the line where a race starts
	AddItem(mem, 1, 4, 1, 1); // the player
	const u32 won = AddItem(mem, 2, 13, 100, 200);
	mem.Put<u32>(won + PICTURE_NAME, 0xb90f50bb);
	const u32 away = AddItem(mem, 3, 12, 300, 300);
	mem.Put(away + SCREEN_HEIGHT, 512.0f);
	AddItem(mem, 4, 6, 700, 800);
	const Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Nearby], 2);
	EXPECT_EQ(PointX(f[Points]), At(700));
	EXPECT_EQ(PointY(f[Points]), At(800));
	EXPECT_EQ(static_cast<u32>(f[Points + 1]), 0x11223300 | static_cast<u32>(RoadMark::SafeHouse));
	EXPECT_EQ(PointX(f[Points + 2]), At(100));
	EXPECT_EQ(PointY(f[Points + 2]), At(200));
	EXPECT_EQ(static_cast<u32>(f[Points + 3]), 0x11223300 | ROAD_DONE | static_cast<u32>(RoadMark::Drag));
}

TEST_P(Underground2, MarksOnlyTheCarsThatTheGameMarks)
{
	GuestMemory mem = InTheCity();
	const u32 item = AddItem(mem, 0, 3, 0, 0), car = AddCar(mem, 0, 100, 500, 400);
	const Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Nearby], 1);
	EXPECT_EQ(PointX(f[Points]), At(500));
	EXPECT_EQ(PointY(f[Points]), At(400));
	EXPECT_EQ(f[Points + 1] & 0xff, static_cast<s32>(RoadMark::Rival));

	const auto without = [&](u32 address, auto value, const char* what) {
		GuestMemory other = mem;
		other.Put(address, value);
		const Frame g = other.Read(GAME);
		EXPECT_EQ(g[Valid], 1) << what;
		EXPECT_EQ(g[Nearby], 0) << what;
	};
	without(item + SCREEN_HEIGHT, 512.0f, "too far away for the game's map");
	without(car + 0x570, u8(0), "not in the world");
	without(car + 0x9c8, u32(1), "out");
	without(car + 10, u16(5), "another car");
	without(Own(0x4f3518), u32(1), "a drive with nobody else on the map");
}

TEST_P(Underground2, PutsTheGoalFirst)
{
	GuestMemory mem = InTheCity();
	AddItem(mem, 0, 12, 100, 200);
	AddItem(mem, 1, 6, 700, 800);
	AddItem(mem, 2, 11, 300, 300);
	mem.Put(Own(0x4fb430), 101.0f); // where he can stop, next to it
	mem.Put(Own(0x4fb434), 199.0f);
	EXPECT_EQ(mem.Read(GAME)[Points + 1] & ROAD_GOAL, 0u);
	mem.Put<u32>(Own(0x4fb43c), 1);
	const Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Nearby], 3);
	EXPECT_EQ(f[Points + 1] & 0xff, static_cast<s32>(ROAD_GOAL | static_cast<u32>(RoadMark::Circuit)));
	EXPECT_EQ(PointX(f[Points]), At(100));
	EXPECT_EQ(f[Points + 3] & ROAD_GOAL, 0u);
	EXPECT_EQ(f[Points + 5] & ROAD_GOAL, 0u);
	EXPECT_EQ(f[Route], 0) << "it has not found a way yet";
}

TEST_P(Underground2, FollowsTheGamesRouteToTheGoal)
{
	GuestMemory mem = WithARoute();
	// From next to the player on. The points on a straight road between two others are left out.
	using Ways = std::vector<std::pair<s32, s32>>;
	EXPECT_EQ(Way(mem.Read(GAME)), (Ways{{At(600), At(300)}, {At(640), At(300)}, {At(650), At(340)}, {At(650), At(460)}}));
	mem.Put(CAR + 0x50, 510.0f);
	mem.Put(CAR + 0x54, 290.0f);
	EXPECT_EQ(Way(mem.Read(GAME)), (Ways{{At(510), At(300)}, {At(640), At(300)}, {At(650), At(340)}, {At(650), At(460)}}));
}

TEST_P(Underground2, HasNoRouteThatDoesNotHoldTogether)
{
	const GuestMemory mem = WithARoute();
	const auto without = [&](u32 address, auto value, const char* what) {
		GuestMemory other = mem;
		other.Put(address, value);
		const Frame f = other.Read(GAME);
		EXPECT_EQ(f[Valid], 1) << what;
		EXPECT_EQ(f[Route], 0) << what;
	};
	without(Own(0x4fb43c), u32(0), "the navigation is off");
	without(Own(0x4acd84), u32(1), "it is still looking");
	without(Own(0x4ae460), u32(0), "no start");
	without(Own(0x4ae460), u32(PLAYER), "a start that is no point of a road");
	without(Own(0x4ae464), PointOf(1, 0), "a goal that it does not come to");
	without(Own(0x4ae460) + 0x38, u16(4), "a turning that it does not come by");
	without(Own(0x4ae460) + 0x3a, u16(0x2000 | 9), "a turning that nothing leads to");
	without(Own(0x4ae460) + 0x3a, u16(0x2000 | 0x1000), "a turning that does not exist");
	without(Own(0x4ae460) + 0xb9, u8(65), "too many turnings");
	without(Own(0x4ae460) + 0xb9, u8(0xff), "less than none");
	without(Own(0x573460), u32(0x10000), "a network that is too large");
	without(PointOf(2, 3), NOT_A_NUMBER, "a point that is nowhere");
}

TEST_P(Underground2, ThinsALongRoute)
{
	GuestMemory mem = WithARoute();
	mem.Put<u8>(Own(0x4ae460) + 0xb9, 0);
	mem.Put<s16>(ROADS + 0x34, 64);
	mem.Put<u32>(Own(0x4ae464), PointOf(0, 63));
	for (u32 i = 0; i < 64; i++)
	{
		// A winding road.
		mem.Put(PointOf(0, i), 100.0f + 10 * i);
		mem.Put(PointOf(0, i) + 4, i % 4 < 2 ? 300.0f : 310.0f);
		mem.Put<u32>(PointOf(0, i) + 0xc, 0);
		mem.Put<u32>(PointOf(0, i) + 0x1c, 0xffffffff);
	}
	mem.Put(CAR + 0x50, 100.0f);
	const Frame f = mem.Read(GAME);
	const auto way = Way(f);
	ASSERT_GE(way.size(), 2u);
	EXPECT_LE(way.size(), ROUTE_COUNT);
	EXPECT_EQ(way.front(), std::pair(At(100), At(300)));
	EXPECT_EQ(way.back(), std::pair(At(730), At(310)));
}

TEST_P(Underground2, MakesRoomForTheRoute)
{
	GuestMemory mem = WithARoute();
	for (int i = 0; i < 30; i++)
		AddItem(mem, i, 12, 10.0f * i, 0);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Nearby] * 2, static_cast<s32>(ROUTE_AT));
	EXPECT_EQ(f[Route], 4);
	mem.Put<u32>(Own(0x4fb43c), 0);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Nearby], 30);
}

TEST_P(Underground2, ReadsARace)
{
	const Frame f = InARace().Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Rank], 2);
	EXPECT_EQ(f[Cars], 3);
	EXPECT_EQ(f[Lap], 2);
	EXPECT_EQ(f[Laps], 4);
	EXPECT_EQ(f[LapTime], 12345);
	EXPECT_EQ(f[BestLap], 65432);
	EXPECT_EQ(f[Shown], SHOWS_RANK | SHOWS_LAP | SHOWS_CLOCK | SHOWS_BEST);
	EXPECT_EQ(Table(f), (std::vector<Row>{{"Scott", -1500, 0}, {"Someone", 0, 1}, {"A name of more t", 1500, 0}}));
}

TEST_P(Underground2, HasNoNitrousOnShortTracks)
{
	for (const u32 kind : {Own(0x548644), Own(0x573a04), Own(0x548658), Own(0x573a0c)})
	{
		GuestMemory mem = InTheCity();
		mem.Put<u32>(kind, 1);
		EXPECT_EQ(mem.Read(GAME)[Nitrous], -1) << std::hex << kind;
	}
}

TEST_P(Underground2, StaysInTheLastLapAtTheEnd)
{
	GuestMemory mem = InARace();
	mem.Put<u8>(RESULT + 9, 4);
	EXPECT_EQ(mem.Read(GAME)[Lap], 4);
}

TEST_P(Underground2, HasNoMapOfAnotherTrack)
{
	GuestMemory mem = InTheCity();
	mem.Put<s16>(MAP_TRACK + 0x8a, 4001);
	EXPECT_EQ(mem.Read(GAME)[Scene], 0);
}

TEST_P(Underground2, RanksByPointsInADrift)
{
	GuestMemory mem = InARace();
	const u32 LIST = Own(0x571f38), ENTRIES = 0x8f0000;
	mem.Put<u32>(Own(0x548644), 1);
	mem.Put<u16>(CAR + 10, 7);
	const auto link = [&](std::vector<u32> drivers) {
		u32 at = LIST;
		for (size_t i = 0; i < drivers.size(); i++)
		{
			const u32 entry = ENTRIES + static_cast<u32>(i) * 0x20;
			mem.Put<u32>(at, entry);
			mem.Put<u32>(entry + 8, drivers[i]);
			at = entry;
		}
		mem.Put<u32>(at, LIST);
		return mem.Read(GAME);
	};
	EXPECT_EQ(link({100, 101, 7})[Rank], 3) << "he is second on the road";
	EXPECT_EQ(link({7, 100, 101})[Rank], 1);
	EXPECT_EQ(link({7, 100, 101})[Board], 0) << "its table has points";
	EXPECT_EQ(link({100, 101, 102})[Shown] & SHOWS_RANK, 0) << "he is not in it";
	EXPECT_EQ(link({})[Shown] & SHOWS_RANK, 0);
	mem.Put<u32>(LIST, ENTRIES);
	mem.Put<u32>(ENTRIES, ENTRIES); // a ring without an end
	mem.Put<u32>(ENTRIES + 8, 100);
	EXPECT_EQ(mem.Read(GAME)[Shown] & SHOWS_RANK, 0);
}

TEST_P(Underground2, HasTheTableAsLongAsTheGameHasIt)
{
	const GuestMemory mem = InARace();
	GuestMemory other = mem;
	other.Put<u64>(Gauge(0x38) + 0x18, 0x40);
	EXPECT_EQ(other.Read(GAME)[Board], 0);
	other = mem;
	other.Put<u32>(Own(0x548644), 1); // points in a drift
	EXPECT_EQ(other.Read(GAME)[Board], 0);
	other = mem;
	other.Put<u16>(RACERS + 0x10, 3); // the first one is out
	EXPECT_EQ(Table(other.Read(GAME)), (std::vector<Row>{{"Scott", BOARD_NO_GAP, 0}, {"Someone", 0, 1}, {"A name of more t", 1500, 0}}));
	other = mem;
	other.Put<u32>(Own(0x548614), 7); // percentages in a race of the league
	EXPECT_EQ(Table(other.Read(GAME))[0], (Row{"Scott", BOARD_NO_GAP, 0}));
	EXPECT_EQ(other.Read(GAME)[Shown] & SHOWS_LAP, 0);
	EXPECT_EQ(other.Read(GAME)[Covered], -1);
	other = mem;
	other.Put<u32>(Gauge(0x38) + 0x158 + 4, 6); // no such row
	EXPECT_EQ(other.Read(GAME)[Board], 1);
}

TEST_P(Underground2, MeasuresARaceToAnotherPlaceInPercent)
{
	GuestMemory mem = InARace();
	mem.Put<u32>(Own(0x548618), 1);
	mem.Put(RESULT + 0x14, 0.42f);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Covered], 42);
	EXPECT_EQ(f[Shown], SHOWS_RANK | SHOWS_CLOCK);
	EXPECT_EQ(f[Laps], 0);
}

// The display of a drag has no usual dial, but one with a light for the moment to shift, which the page does not have.
TEST_P(Underground2, KeepsTheDialOfADrag)
{
	GuestMemory mem = InARace();
	mem.Put<u32>(Own(0x548618), 1);
	mem.Put(RESULT + 0x14, 0.42f);
	mem.Put<u32>(DISPLAY + 0x10, 0);
	mem.Put(DISPLAY + 0x2c, Gauge(0x2c));
	mem.Put<u32>(Gauge(0x2c) + 0x10, 0x10000060);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Shown], SHOWS_RANK | SHOWS_CLOCK);
	EXPECT_EQ(f[Covered], 42);

	const std::vector<u8> before = mem.Bytes();
	OwnDisplay display;
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), Bit(Item::Rank) | Bit(Item::Speed), false));
	const auto bits = [&](u32 place) { return mem.Bytes()[Gauge(place) + 0x13]; };
	EXPECT_EQ(bits(0x2c), 0x10) << "as the game has it";
	EXPECT_EQ(bits(0x14), 0x40);
	EXPECT_EQ(bits(0x18), 0) << "the time is with it";
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), Bit(Item::Rank) | Bit(Item::Times), false));
	EXPECT_EQ(bits(0x18), 0x40);
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), 0, false));
	EXPECT_EQ(mem.Bytes()[Gauge(0x18) + 0x13], before[Gauge(0x18) + 0x13]);
}

TEST_P(Underground2, WaitsForTheStart)
{
	GuestMemory mem = InARace();
	mem.Put<u8>(RESULT + 9, 0);
	mem.Put<u32>(RESULT + 0x30, 0);
	mem.Put<u32>(RESULT + 0x6c, INT32_MAX);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Lap], 1);
	EXPECT_EQ(f[LapTime], 0);
	EXPECT_EQ(f[BestLap], -1);
}

TEST_P(Underground2, Rejects)
{
	const GuestMemory good = InTheCity();
	ASSERT_EQ(good.Read(GAME)[Valid], 1);
	ExpectRejected<u32>(good, GAME, Own(0x5216f4), 3, "in the menus");
	ExpectRejected<u32>(good, GAME, Own(0x548624), 2, "two players");
	ExpectRejected<u32>(good, GAME, Own(0x573848), 0, "no player");
	ExpectRejected<u32>(good, GAME, PLAYER + 4, 0, "no car");
	ExpectRejected<u32>(good, GAME, PLAYER + 0x9c0, 0, "no display");
	ExpectRejected<u32>(good, GAME, DISPLAY + 0x7c, 0x475750, "something else in the display's place");
	ExpectRejected<u32>(good, GAME, CAR + 0x18, PLAYER + 0x10, "the car of another");
	ExpectRejected<u32>(good, GAME, RESULT, CAR + 0x10, "the result of another car");
	ExpectRejected<u64>(good, GAME, SHOWN, 0, "a menu, a film or a message");
	ExpectRejected<u32>(good, GAME, MANAGER, 6, "not driving yet");
	ExpectRejected<u32>(good, GAME, Own(0x5738f0), 0, "nothing is going on");
	ExpectRejected(good, GAME, CAR + 0x448, NOT_A_NUMBER, "speed is not a number");
	ExpectRejected(good, GAME, CAR + 0x448, 250.0f, "impossible speed");
	ExpectRejected<u32>(good, GAME, CAR + 0x44c, 9, "no such gear");
	ExpectRejected(good, GAME, CAR + 0x458, NOT_A_NUMBER, "revs are not a number");
	ExpectRejected(good, GAME, MODEL + 0x1f8, 0.0f, "a dial without an end");
	ExpectRejected(good, GAME, MODEL + 0x1f4, 12000.0f, "a red line beyond the dial");
	ExpectRejected<u32>(good, GAME, Own(0x4f9a64), 0x7fffffff, "too much money");
}

TEST_P(Underground2, DrivesOnWithoutAMap)
{
	const GuestMemory good = InTheCity();
	const auto without = [&](u32 address, auto value) {
		GuestMemory mem = good;
		mem.Put(address, value);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		EXPECT_EQ(f[Scene], 0);
		EXPECT_EQ(f[Nearby], 0);
	};
	without(Own(0x573458), u32(0));
	without(MAP_TRACK + 0xb4, 0.0f);
	without(MAP_TRACK + 0xb4, NOT_A_NUMBER);
	without(CAR + 0x50, NOT_A_NUMBER);
	GuestMemory drag = InARace();
	EXPECT_NE(drag.Read(GAME)[Scene], 0);
	drag.Put<u32>(Own(0x5711dc), 0);
	EXPECT_EQ(drag.Read(GAME)[Scene], 0);
}

TEST_P(Underground2, KeepsItsMapWhileTheGameMakesANewOne)
{
	// Around the city the game makes its small map anew when there are other signs to show. It has none for a frame, or one that is wiped.
	GuestMemory mem = InTheCity();
	const Frame before = mem.Read(GAME);
	const auto expect_the_same = [&](const char* what) {
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Scene], 4000) << what;
		EXPECT_EQ(f[East], before[East]) << what;
		EXPECT_EQ(f[North], before[North]) << what;
		EXPECT_EQ(f[Nearby], 0) << what;
	};
	mem.Put<u32>(MAP, 0xeeeeeeee);
	mem.Put<u32>(MAP + 0x14, 0xeeeeeeee);
	expect_the_same("wiped");
	mem.Put<u32>(Own(0x5711dc), 0);
	expect_the_same("none");
}

namespace
{
	/// What the game does with its display in each frame, as far as the switches go by it: it works out what to show, and tells
	/// those gauges about it whose bits are not as they were.
	class Display
	{
	public:
		explicit Display(GuestMemory& mem, u64 wanted)
			: m_mem(mem)
			, m_wanted(wanted)
		{
			for (const u32 place : {0x10, 0x14, 0x20, 0x18, 0x34, 0x38, 0x78, 0x54})
				m_visible[place] = (Bits(place) & wanted) != 0;
		}

		/// The places of the gauges on the screen after one more frame.
		std::vector<u32> Run()
		{
			if (Get(SHOWN) != m_wanted)
			{
				const u64 changed = Get(DISPLAY) ^ m_wanted;
				for (auto& [place, visible] : m_visible)
				{
					if (changed & TOLD_BY.at(place))
						visible = (Bits(place) & m_wanted) != 0;
				}
				m_mem.Put(DISPLAY, m_wanted);
				m_mem.Put(SHOWN, m_wanted);
			}
			std::vector<u32> places;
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
		u64 Bits(u32 place) const { return Get(Gauge(place) + 0x10); }

		// One bit for each is what it goes by.
		inline static const std::map<u32, u64> TOLD_BY = {{0x10, 0x40}, {0x14, 0x40}, {0x20, 0x4000000000000}, {0x18, 0x200},
			{0x34, 0x400}, {0x38, 0x800000}, {0x78, 0x8000000000000}, {0x54, 1}};
		GuestMemory& m_mem;
		u64 m_wanted;
		std::map<u32, bool> m_visible;
	};

} // namespace

TEST_P(Underground2, GaugesLeaveTheScreenAndComeBack)
{
	GuestMemory mem = WithAllGauges();
	const std::vector<u8> before = mem.Bytes();
	const Frame frame = mem.Read(GAME);
	Display game(mem, WITH_ALL);
	const std::vector<u32> all = {0x10, 0x14, 0x18, 0x20, 0x34, 0x38, 0x54, 0x78};
	ASSERT_EQ(game.Run(), all);

	OwnDisplay display;
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), ~Bit(Item::Other), false));
	EXPECT_EQ(mem.Read(GAME), frame) << "before the game has seen it";
	EXPECT_EQ(game.Run(), std::vector<u32>{});
	EXPECT_EQ(mem.Read(GAME), frame);
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), ~Bit(Item::Other), false)) << "once is enough";
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), 0, false));
	EXPECT_EQ(mem.Read(GAME), frame);
	// Until the next frame of the game only the two values are different that it compares and writes in each frame.
	GuestMemory back = mem;
	back.Put(DISPLAY, WITH_ALL);
	back.Put(SHOWN, WITH_ALL);
	EXPECT_EQ(back.Bytes(), before);
	EXPECT_EQ(game.Run(), all);
	EXPECT_EQ(mem.Bytes(), before);
}

TEST_P(Underground2, GaugesLeaveOneAfterTheOtherInOneFrame)
{
	GuestMemory mem = WithAllGauges();
	Display game(mem, WITH_ALL);
	game.Run();
	OwnDisplay display;
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), Bit(Item::Map), false));
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), Bit(Item::Map) | Bit(Item::Money), false));
	EXPECT_EQ(game.Run(), (std::vector<u32>{0x10, 0x14, 0x18, 0x20, 0x34, 0x38}));
}

TEST_P(Underground2, GaugesGoWithTheirItems)
{
	const auto left = [this](u32 items) {
		GuestMemory mem = WithAllGauges();
		Display game(mem, WITH_ALL);
		OwnDisplay display;
		display.Update(GAME, mem.Bytes(), items, false);
		return game.Run();
	};
	using Places = std::vector<u32>;
	EXPECT_EQ(left(Bit(Item::Speed)), (Places{0x18, 0x34, 0x38, 0x54, 0x78}));
	EXPECT_EQ(left(Bit(Item::Rank)), (Places{0x10, 0x14, 0x20, 0x34, 0x54, 0x78}));
	EXPECT_EQ(left(Bit(Item::Lap)), (Places{0x10, 0x14, 0x18, 0x20, 0x34, 0x38, 0x54, 0x78})) << "the time is with it";
	EXPECT_EQ(left(Bit(Item::Lap) | Bit(Item::Times)), (Places{0x10, 0x14, 0x18, 0x20, 0x38, 0x54, 0x78}));
	EXPECT_EQ(left(Bit(Item::Money)), (Places{0x10, 0x14, 0x18, 0x20, 0x34, 0x38, 0x54}));
	EXPECT_EQ(left(Bit(Item::Map)), (Places{0x10, 0x14, 0x18, 0x20, 0x34, 0x38, 0x78}));
}

TEST_P(Underground2, KeepsItsTableInADrift)
{
	GuestMemory mem = WithAllGauges();
	mem.Put<u32>(Own(0x548644), 1);
	Display game(mem, WITH_ALL);
	OwnDisplay display;
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), ~Bit(Item::Other), false));
	EXPECT_EQ(game.Run(), std::vector<u32>{0x38});
}

TEST_P(Underground2, GaugesComeBackInAStateThatWasSavedWithoutThem)
{
	GuestMemory mem = WithAllGauges();
	Display game(mem, WITH_ALL);
	const std::vector<u32> all = game.Run();
	OwnDisplay().Update(GAME, mem.Bytes(), ~Bit(Item::Other), false);
	ASSERT_EQ(game.Run(), std::vector<u32>{});
	OwnDisplay display = AfterLoading();
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), 0, false));
	EXPECT_EQ(game.Run(), all);
}

TEST_P(Underground2, GaugesStayWhereTheyAreNotKnown)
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
	untouched(Gauge(0x54) + 0x10, u32(3), "a gauge with other bits");
	untouched(Gauge(0x18) + 0x14, u32(1), "or with more of them");
	untouched(Own(0x548624), u32(2), "two players");
	untouched(Own(0x573848), u32(0), "no player");
	untouched(DISPLAY + 0x7c, u32(0), "no display");
	untouched(Own(0x5738f0), u32(0), "nothing for the panel to show");
}

TEST_P(Underground2, GaugesComeBackWithoutTheirPlayer)
{
	// The game takes its display down before it lets go of the memory.
	ExpectNothingIsWrittenTo(GAME, WithAllGauges().Bytes(), Own(0x573848), {Gauge(0x10) + 8, Gauge(0x14) + 8, Gauge(0x20) + 8,
		Gauge(0x18) + 8, Gauge(0x34) + 8, Gauge(0x38) + 8, Gauge(0x78) + 8, Gauge(0x54) + 8});
}

TEST_P(Underground2, FindsItsMapByItsName)
{
	GSLocalMemory gs;
	const GuestMemory good = WithTheMap(gs);
	const auto pictures = [this](const GuestMemory& mem) {
		std::vector<Snapshot> shots = TexturesInMemory(GAME, AllParts(GAME));
		CaptureMain(shots, mem.Bytes());
		Collector collector;
		PublishTextures(shots, collector.Sink());
		return collector.pictures;
	};
	const std::vector<Picture> found = pictures(good);
	ASSERT_EQ(found.size(), 1u);
	EXPECT_EQ(found[0].name, "city");
	ASSERT_EQ(found[0].width, 512);
	ASSERT_EQ(found[0].pixels.size(), size_t(512 * 512));
	for (int i = 0; i < 512 * 512; i += 77)
		ASSERT_EQ(found[0].pixels[i], ArgbColour(IndexAt(i % 512, i / 512, 8)) | 0xff000000) << i;

	const auto without = [&](u32 address, auto value, const char* what) {
		GuestMemory mem = good;
		mem.Put(address, value);
		EXPECT_TRUE(pictures(mem).empty()) << what;
	};
	without(Own(0x548600), u32(4002), "the map of another track");
	without(Own(0x56fa58), u32(0), "no list");
	without(PACK + 0x70, u32(0), "no header");
	without(HEADER + 0x70, OTHER_PACK, "the header of another pack");
	without(HEADER + 0x74, u32(0), "no table");
	without(ENTRY + 0xc, u32(0), "another texture");
	without(ENTRY + 0x44, u16(256), "another size");
	without(ENTRY + 0x4a, u8(4), "another depth");
	without(ENTRY + 0x70, u32(MEMORY_SIZE - 512 * 512 + 16), "a picture beyond the memory");
	without(ENTRY + 0x74, u32(MEMORY_SIZE - 512), "a palette beyond the memory");
}

// The map of a race has the course in white. Where that is goes to the page as well.
TEST_P(Underground2, FindsTheCourseOnItsMap)
{
	GSLocalMemory gs;
	GuestMemory mem = WithTheMap(gs);
	const std::vector<u8> pixels = UploadPixels(gs, 512, 512, 8, [](int x, int y, int) { return int(x >= 100 && x < 200 && y >= 300 && y < 450); });
	std::copy(pixels.begin(), pixels.end(), mem.Bytes().begin() + PIXELS);
	const auto pictures = [&](u32 around, u32 course) {
		mem.Put(PALETTE, around);
		mem.Put(PALETTE + 4, course);
		return PicturesOf(GAME, mem);
	};
	const std::map<std::string, Picture> found = pictures(0xffffef, 0xf0f0f0);
	ASSERT_TRUE(found.contains("city") && found.contains("course"));
	EXPECT_EQ(Numbers(found.at("course")), (std::vector<std::array<float, 4>>{{0, 0, 0, 1}, {-15600, -19400, -5600, -4400}}));
	EXPECT_EQ(pictures(0xffffef, 0xffefff).size(), 1u) << "a map without a course";
	EXPECT_EQ(pictures(0xffffef, 0xefffff).size(), 1u);
}

// ---- Most Wanted ----------------------------------------------------------------------------------------------------------

namespace MostWantedTest
{
	constexpr Game WANTED = Game::MostWanted;
	constexpr u32 FIRST = 0x810000, OWNER = FIRST - 0xb0, ACCESS = 0x811000, HUD = 0x812000, OPTIONS = 0x814000, PROFILE = 0x815000;
	constexpr u32 VEHICLE = 0x820000, STATUS = 0x830000, RACE_OBJECT = 0x836000, DESCRIPTION = 0x837000;
	constexpr u32 PIECES = 0x840000, TRACKS = 0x850000, WORLD = 0x860000, ICONS = 0x861000, OTHERS = 0x870000;
	constexpr u32 LAST = HUD + 0x30;
	constexpr u64 ALL = 0x73f7f5c1a;

	/// The places of the gauges in the display's record, their functions, and what they show for.
	const std::map<u32, std::pair<u32, u64>> GAUGE = {{0x2e4, {0x4e1908, 0x8000000}}, {0x2e8, {0x4e18d8, 2}}, {0x300, {0x4e1048, 0x80020000}},
		{0x308, {0x4e1998, 0x80000800}}, {0x30c, {0x4e1968, 0x40000}}, {0x2fc, {0x4e22d8, 0x40004000}}, {0x31c, {0x4e1858, 0x4000000}},
		{0x320, {0x4e17e8, 0x18}}, {0x344, {0x4e1a98, 0x40010000}}, {0x324, {0x4e1168, 0x100000}}, {0x2f4, {0x4e22a0, 0x1000}}, {0x328, {0x4e1768, 0x400000000}}};
	constexpr u32 GaugeAt(u32 gauge) { return 0x900000 + gauge * 0x20; }

	s32 On(float metres) { return static_cast<s32>(std::lround((metres / 1000 - 0.5f) * ROAD_MAP)); }

	/// A car of the game, with the parts of it that lead to its place. The world's first axis goes south.
	void PutCar(GuestMemory& mem, u32 car, float east, float north, float east_ahead, float north_ahead)
	{
		mem.Put(car + 0xe0, car + 0x400);
		mem.Put(car + 0x400 + 0xa0, car + 0x600);
		mem.Put(car + 0x600, car + 0x700);
		mem.Put(car + 0x700 + 0x10, -north);
		mem.Put(car + 0x700 + 0x18, east);
		mem.Put(car + 0x700 + 0xa0, -north_ahead);
		mem.Put(car + 0x700 + 0xa8, east_ahead);
	}

	/// GaugeAt (600, 300) of a map of 1000 m from (0, 0) on, heading north, in the second gear.
	GuestMemory Driving()
	{
		GuestMemory mem;
		mem.Put<u32>(0x5754e0, 0x5754f0);
		mem.Put<u32>(0x5754e8, 1);
		mem.Put(0x5754f0, FIRST);
		mem.Put<u32>(FIRST + 4, 0x4fc610);
		mem.Put(OWNER + 0xfc, ACCESS);
		mem.Put(OWNER + 0xa0, VEHICLE + 0x50);
		mem.Put(ACCESS, HUD);
		mem.Put(HUD + 0x10, HUD);
		mem.Put<u32>(HUD + 0x14, 0x4e1ac0);
		mem.Put(LAST, ALL);
		mem.Put<u32>(0x56f0ec, PROFILE);
		mem.Put(PROFILE + 0x1c, OPTIONS);
		mem.Put<u8>(OPTIONS + 0x44, 1);
		mem.Put<u32>(OPTIONS + 0x48, 0xffffffff);
		for (const auto& [place, gauge] : GAUGE)
		{
			mem.Put(HUD + place, GaugeAt(place));
			mem.Put(GaugeAt(place) + 0x24, gauge.first);
			mem.Put(GaugeAt(place) + 0x10, gauge.second);
			mem.Put(GaugeAt(place) + 0x18, ALL);
		}
		mem.Put(GaugeAt(0x2e4) + 0x50, 50.0f);
		mem.Put(GaugeAt(0x2e8) + 0x5c, 5124.0f);
		mem.Put(GaugeAt(0x2e8) + 0x60, 6500.0f);
		mem.Put(GaugeAt(0x2e8) + 0x64, 7500.0f);
		mem.Put<u32>(GaugeAt(0x2e8) + 0x68, 3);
		mem.Put(GaugeAt(0x308) + 0x40, 0.5f);
		mem.Put(GaugeAt(0x30c) + 0x40, 0.75f);
		mem.Put(GaugeAt(0x300) + 0x44, 10.0f);
		mem.Put(GaugeAt(0x2fc) + 0x48, 2.25f);
		PutCar(mem, VEHICLE, 600, 300, 0, 1);
		mem.Put<u32>(PIECES, 64);
		mem.Put<u32>(0x56e1b4, PIECES);
		std::strcpy(reinterpret_cast<char*>(&mem.Bytes()[PIECES + 8]), "MINI_MAP");
		mem.Put<s16>(0x59f6c8, 2000);
		mem.Put<u32>(0x58b214, 2);
		mem.Put(0x58b210, TRACKS);
		mem.Put<s16>(TRACKS + 0x120 + 0x8a, 2000);
		mem.Put(TRACKS + 0x120 + 0xb4, 1000.0f);
		return mem;
	}

	u32 AddIcon(GuestMemory& mem, int number, u16 kind, u16 flags, float east, float north)
	{
		const u32 icon = ICONS + 0x400 + number * 0x40;
		mem.Put(0x570f10, WORLD);
		mem.Put(WORLD + 0x2f0, ICONS);
		mem.Put<u32>(WORLD + 0x2ec, number + 1);
		mem.Put(ICONS + number * 4, icon);
		mem.Put(icon, kind);
		mem.Put<u16>(icon + 2, flags);
		mem.Put(icon + 0x10, east);
		mem.Put(icon + 0x14, north);
		mem.Put<u32>(0x56e1f4 + kind * 20, 1u << kind);
		return icon;
	}

	/// Adds a car to the list of the police or of the race.
	u32 AddOther(GuestMemory& mem, u32 list, int number, float east, float north)
	{
		const u32 car = OTHERS + (list & 0xf0) * 0x100 + number * 0x1000, parts = car + 0x900, mind = car + 0xa00;
		mem.Put(list, list + 0x10);
		mem.Put<u32>(list + 8, number + 1);
		mem.Put(list + 0x10 + number * 4, car + 0x130);
		PutCar(mem, car, east, north, 0, 1);
		mem.Put<u32>(car + 0x224, 1);
		mem.Put<u32>(car + 0x1d8, 5);
		mem.Put(car + 0x130, parts);
		mem.Put(parts + 4, parts + 0x20);
		mem.Put(parts + 8, parts + 0x30);
		mem.Put<u32>(parts + 0x20, 0x143590);
		mem.Put<u32>(parts + 0x28, 0x143b80);
		mem.Put(parts + 0x2c, mind);
		mem.Put<u32>(mind + 0x3c, 1);
		return car;
	}
	constexpr u32 POLICE_LIST = 0x574c20, RIVAL_LIST = 0x574be0 + 8;

	GuestMemory InAChase()
	{
		GuestMemory mem = Driving();
		mem.Put<u32>(0x5772f8, 77);
		const u32 chase = GaugeAt(0x324);
		mem.Put<u32>(chase + 0x40, 1);
		mem.Put(chase + 0x4c, 0.25f);
		mem.Put(chase + 0x58, 83.5f);
		mem.Put(chase + 0x60, 60.0f);
		mem.Put<u32>(chase + 0x64, 4);
		mem.Put<u32>(chase + 0x68, 2);
		mem.Put<u32>(chase + 0x74, 1); // one of the four flies
		mem.Put<u32>(chase + 0x78, 5000);
		mem.Put<u32>(chase + 0x6c, 6);
		mem.Put(chase + 0x50, 9.5f);
		mem.Put<u32>(GaugeAt(0x2f4) + 0x44, 12345);
		return mem;
	}

	GuestMemory InARaceOf(s8 kind)
	{
		GuestMemory mem = Driving();
		mem.Put(0x570dfc, STATUS);
		mem.Put<u32>(STATUS + 0x1c38, 1);
		mem.Put(STATUS + 0x1c40, RACE_OBJECT);
		mem.Put(STATUS + 0x4768, 2000.0f);
		mem.Put(RACE_OBJECT, DESCRIPTION);
		mem.Put(DESCRIPTION + 0x2b, kind);
		const u32 data = GaugeAt(0x31c), table = GaugeAt(0x320);
		mem.Put<u32>(data + 0x40, 3);
		mem.Put<u32>(data + 0x44, 5);
		mem.Put<u32>(data + 0x48, 2);
		mem.Put<u32>(data + 0x4c, 4);
		mem.Put(data + 0x50, 61.5f);
		mem.Put(data + 0x58, 42.9f);
		mem.Put<u32>(data + 0x5c, 1);
		mem.Put<u32>(data + 0x60, 6);
		mem.Put<u32>(table + 0x40, 3);
		mem.Put<u32>(table + 0x48, 1);
		const char* const names[] = {"RAZOR", "PLAYER", "BULL"};
		for (u32 i = 0; i < 3; i++)
		{
			std::strcpy(reinterpret_cast<char*>(&mem.Bytes()[table + 0x50 + i * 0x80]), names[i]);
			mem.Put(table + 0x60 + i * 0x80, 45.0f - i);
		}
		return mem;
	}
} // namespace MostWantedTest

TEST(GamePanels, MostWantedBlackChecksItsOwnDisplay)
{
	using namespace MostWantedTest;
	constexpr Game black = Game::MostWantedBlack;
	for (GuestMemory mem : {Driving(), InARaceOf(1), InAChase()})
	{
		Frame expected = mem.Read(WANTED);
		ASSERT_EQ(expected[Valid], 1);
		ExpectInvalid(mem, black, "standard disc");
		mem.Put<u32>(FIRST + 4, 0x4fc620);
		mem.Put<u32>(HUD + 0x14, 0x4e1ad0);
		for (const auto& [place, gauge] : GAUGE)
			mem.Put(GaugeAt(place) + 0x24, gauge.first + 0x10);
		ExpectInvalid(mem, WANTED, "Black Edition");
		expected[Id] = static_cast<s32>(black);
		EXPECT_EQ(mem.Read(black), expected);
		ExpectTheReaderDoesNotNotice(black, mem.Bytes());
		EXPECT_EQ(Sample(black, mem.Bytes(), true), Frame{});
		EXPECT_FALSE(OwnDisplay().Update(black, mem.Bytes(), ~0u, true));
		ExpectRejected<u32>(mem, black, OWNER + 0xfc, 0xffffffff, "bad display pointer");
		ExpectRejected<u32>(mem, black, HUD + 0x14, 0x4e1ac0, "standard HUD");
		mem.Put<u32>(GaugeAt(0x2e4) + 0x24, 0x4e1908);
		ExpectInvalid(mem, black, "standard speed gauge");
		EXPECT_FALSE(OwnDisplay().Update(black, mem.Bytes(), ~0u, false));
	}
}

TEST(GamePanels, MostWantedBlackReadsTheDragDial)
{
	using namespace MostWantedTest;
	constexpr Game black = Game::MostWantedBlack;
	constexpr u32 dial = 0x8f8000;
	GuestMemory mem = InARaceOf(2);
	mem.Put<u32>(FIRST + 4, 0x4fc620);
	mem.Put<u32>(HUD + 0x14, 0x4e1ad0);
	for (const auto& [place, gauge] : GAUGE)
		mem.Put(GaugeAt(place) + 0x24, gauge.first + 0x10);
	for (const u32 place : {0x2e8, 0x2f4, 0x2fc, 0x324, 0x328, 0x344})
		mem.Put<u32>(HUD + place, 0);
	mem.Put(HUD + 0x2ec, dial);
	mem.Put<u64>(dial + 0x10, 2);
	mem.Put<u32>(dial + 0x24, 0x4e0f90);
	mem.Put(dial + 0x64, 5124.0f);
	mem.Put(dial + 0x68, 6500.0f);
	mem.Put(dial + 0x6c, 7500.0f);
	mem.Put<u32>(dial + 0x70, 3);
	const Frame f = mem.Read(black);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Revs], 5124);
	EXPECT_EQ(f[Gear], 2);
	EXPECT_EQ(f[Shown], SHOWS_RANK | SHOWS_CLOCK);
	EXPECT_EQ(f[Scene], 0);
	EXPECT_EQ(f[Board], 0);
	EXPECT_EQ(f[Chase], 0);
	ExpectTheReaderDoesNotNotice(black, mem.Bytes());
	ExpectRejected<u32>(mem, black, dial + 0x24, 0x4e0f80, "standard drag dial");
	EXPECT_TRUE(OwnDisplay().Update(black, mem.Bytes(), ~0u, false));
	EXPECT_EQ(mem.Bytes()[dial + 0x10], 2);
}

TEST(GamePanels, MostWantedReadsTheCar)
{
	using namespace MostWantedTest;
	GuestMemory mem = Driving();
	Frame f = mem.Read(WANTED);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Speed], 180);
	EXPECT_EQ(f[Miles], 0);
	EXPECT_EQ(f[Gear], 2);
	EXPECT_EQ(f[Revs], 5124);
	EXPECT_EQ(f[RedLine], 6500);
	EXPECT_EQ(f[DialEnd], 8000);
	EXPECT_EQ(f[Nitrous], 500);
	EXPECT_EQ(f[SlowMotion], 750);
	EXPECT_EQ(f[Turbo], 0) << "the car has none";
	EXPECT_EQ(f[Heat], 2250);
	EXPECT_EQ(f[Money], -1);
	EXPECT_EQ(f[Shown], 0);
	EXPECT_EQ(f[Chase], ROAD_NO_CHASE);
	EXPECT_NE(f[Scene], 0);
	EXPECT_EQ(f[East], On(600));
	EXPECT_EQ(f[North], On(300));
	EXPECT_EQ(f[Facing], 0);
	mem.Put<u8>(OPTIONS + 0x44, 0);
	mem.Put<u32>(HUD + 0x2e0, 1);
	mem.Put(GaugeAt(0x308) + 0x40, 100.0f); // as with a cheat
	mem.Put(GaugeAt(0x2fc) + 0x44, 5.0f);
	PutCar(mem, VEHICLE, 600, 300, 1, 0);
	f = mem.Read(WANTED);
	EXPECT_EQ(f[Miles], 1);
	EXPECT_EQ(f[Speed], 111);
	EXPECT_EQ(f[Turbo], 1);
	EXPECT_EQ(f[Boost], 500);
	EXPECT_EQ(f[Nitrous], 1000);
	EXPECT_EQ(f[Heat], 5000);
	EXPECT_EQ(f[Facing], 90);
}

TEST(GamePanels, MostWantedTurnsItsMapWhenThePlayerWantsIt)
{
	using namespace MostWantedTest;
	constexpr u32 IN_RACES = OPTIONS + 0x45, IN_THE_CITY = OPTIONS + 0x46;
	const auto turned = [](GuestMemory mem, u32 option, float east_ahead, float north_ahead) {
		mem.Put<u8>(option, 1);
		PutCar(mem, VEHICLE, 600, 300, east_ahead, north_ahead);
		const s32 turned = mem.Read(WANTED)[Turned];
		mem.Put<u32>(FIRST + 4, 0x4fc620);
		mem.Put<u32>(HUD + 0x14, 0x4e1ad0);
		for (const auto& [place, gauge] : GAUGE)
			mem.Put(GaugeAt(place) + 0x24, gauge.first + 0x10);
		EXPECT_EQ(mem.Read(Game::MostWantedBlack)[Turned], turned) << "Black Edition";
		return turned;
	};
	for (const auto& [mem, own, other] : {std::tuple(Driving(), IN_THE_CITY, IN_RACES), {InARaceOf(1), IN_RACES, IN_THE_CITY}})
	{
		EXPECT_EQ(turned(mem, own, 0, 1), 0);
		EXPECT_EQ(turned(mem, own, 1, 0), -900);
		EXPECT_EQ(turned(mem, own, -0.5f, 0.866f), 300);
		EXPECT_EQ(turned(mem, own, -0.866f, -0.5f), 1200);
		EXPECT_EQ(turned(mem, own, 0, 0), KEEPS_TURN);
		EXPECT_EQ(turned(mem, other, 1, 0), 0) << "the north stays on top";
	}
}

TEST(GamePanels, MostWantedHasAMapForEachRace)
{
	using namespace MostWantedTest;
	GuestMemory mem = Driving();
	const s32 city = mem.Read(WANTED)[Scene];
	EXPECT_GT(city, 0);
	std::strcpy(reinterpret_cast<char*>(&mem.Bytes()[PIECES + 8]), "MINI_MAP_15_3_1");
	EXPECT_NE(mem.Read(WANTED)[Scene], city);
	EXPECT_GT(mem.Read(WANTED)[Scene], 0);
	mem.Put<u32>(PIECES, 63);
	const Frame f = mem.Read(WANTED);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Scene], 0) << "it is still loading them";
}

TEST(GamePanels, MostWantedMarksWhatIsNearAndTheGoal)
{
	using namespace MostWantedTest;
	GuestMemory mem = Driving();
	AddIcon(mem, 0, 8, 3, 700, 300);
	AddIcon(mem, 1, 2, 3, 600, 540); // too far away
	AddIcon(mem, 2, 5, 3 | 0x80, 100, 900); // the goal
	AddIcon(mem, 3, 9, 1, 600, 310); // hidden
	AddIcon(mem, 4, 16, 3, 600, 310); // no such kind
	Frame f = mem.Read(WANTED);
	ASSERT_EQ(f[Nearby], 2);
	EXPECT_EQ(PointX(f[Points]), On(100));
	EXPECT_EQ(PointY(f[Points]), On(900));
	EXPECT_EQ(f[Points + 1] & 0xff, static_cast<s32>(ROAD_GOAL | static_cast<u32>(RoadMark::Tollbooth)));
	EXPECT_EQ(PointX(f[Points + 2]), On(700));
	EXPECT_EQ(f[Points + 3] & 0xff, static_cast<s32>(RoadMark::SafeHouse));
	mem.Put<u32>(OPTIONS + 0x48, ~(1u << 8)); // the player's filter
	f = mem.Read(WANTED);
	EXPECT_EQ(f[Nearby], 1);
}

// The game's map has eight of a kind, and which ones it takes goes by the east and the height.
TEST(GamePanels, MostWantedMarksAsManyOfAKindAsTheGame)
{
	using namespace MostWantedTest;
	GuestMemory mem = Driving();
	mem.Put(VEHICLE + 0x700 + 0x14, 50.0f);
	for (int i = 0; i < 8; i++)
		mem.Put(AddIcon(mem, i, 12, 3, 620.0f + i, i % 2 ? 320.0f : 900.0f) + 0x18, 50.0f);
	mem.Put(AddIcon(mem, 8, 12, 3, 640, 300) + 0x18, 50.0f);
	mem.Put(AddIcon(mem, 9, 12, 3, 600, 310) + 0x18, 90.0f);
	mem.Put(AddIcon(mem, 10, 11, 3, 700, 300) + 0x18, 50.0f);
	const Frame f = mem.Read(WANTED);
	ASSERT_EQ(f[Nearby], 5);
	for (int i = 0; i < 4; i++)
		EXPECT_EQ(PointX(f[Points + i * 2]), On(621.0f + i * 2)) << "and not those further to the east or higher up";
	EXPECT_EQ(f[Points + 9] & 0xff, static_cast<s32>(RoadMark::HidingPlace));
	mem.Put(AddIcon(mem, 11, 8, 3, 600, 300) + 0x18, NOT_A_NUMBER);
	AddIcon(mem, 12, 8, 3, NOT_A_NUMBER, 300);
	EXPECT_EQ(mem.Read(WANTED)[Nearby], 5);
}

TEST(GamePanels, MostWantedReadsAChase)
{
	using namespace MostWantedTest;
	GuestMemory mem = InAChase();
	Frame f = mem.Read(WANTED);
	EXPECT_EQ(f[Chase], ROAD_CHASE);
	EXPECT_EQ(f[ChaseTime], 83500);
	EXPECT_EQ(f[Police], 3);
	EXPECT_EQ(f[Wrecked], 2);
	EXPECT_EQ(f[Damaged], 6);
	EXPECT_EQ(f[Backup], 9500);
	EXPECT_EQ(f[Caught], 250);
	EXPECT_EQ(f[Cost], 12345);
	EXPECT_EQ(f[Bounty], 5000);
	EXPECT_EQ(f[Hidden], 0);
	mem.Put(GaugeAt(0x324) + 0x4c, -1.0f);
	mem.Put(GaugeAt(0x324) + 0x5c, 15.0f);
	f = mem.Read(WANTED);
	EXPECT_EQ(f[Chase], ROAD_COOLDOWN);
	EXPECT_EQ(f[Hidden], 750);
	mem.Put(GaugeAt(0x324) + 0x4c, NOT_A_NUMBER);
	f = mem.Read(WANTED);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Chase], ROAD_NO_CHASE);
	EXPECT_EQ(f[Police], 0);
}

TEST(GamePanels, MostWantedReadsMilestones)
{
	using namespace MostWantedTest;
	GuestMemory mem = InAChase();
	const u32 board = GaugeAt(0x328);
	const auto put = [&](u32 row, RoadMilestone kind, u32 name, float goal, float now, u32 reached) {
		mem.Put(board + 0x68 + row * 0x18, kind);
		mem.Put(board + 0x5c + row * 0x18, name);
		mem.Put(board + 0x60 + row * 0x18, goal);
		mem.Put(board + 0x64 + row * 0x18, now);
		mem.Put(board + 0x6c + row * 0x18, reached);
	};
	mem.Put<u32>(board + 0x40, 1);
	mem.Put<u32>(board + 0x4c, 4);
	put(0, RoadMilestone::CopsDamaged, 0x850a64bc, 2, 3, 1); // more than he needs
	put(1, RoadMilestone::Evasion, 0x5392e4fd, 240, 0, 0); // counts down from the time of the chase
	put(2, RoadMilestone::Roadblocks, 0x12345678, 5, 1, 0); // the name of something else
	put(3, RoadMilestone::Length, 0x33fa23a, 120, 83.5f, 0);
	Frame f = mem.Read(WANTED);
	ASSERT_EQ(f[Milestones], 3);
	const auto row = [&](u32 i) { return std::vector<s32>(&f[Points + MILESTONE_AT + i * MILESTONE_SIZE], &f[Points + MILESTONE_AT + i * MILESTONE_SIZE] + 3); };
	EXPECT_EQ(row(0), (std::vector<s32>{s32(RoadMilestone::CopsDamaged) | s32(ROAD_DONE), 2, 2}));
	EXPECT_EQ(row(1), (std::vector<s32>{s32(RoadMilestone::Evasion), 156500, 240000}));
	EXPECT_EQ(row(2), (std::vector<s32>{s32(RoadMilestone::Length), 83500, 120000}));
	mem.Put(board + 0x60, NOT_A_NUMBER);
	EXPECT_EQ(mem.Read(WANTED)[Milestones], 2);
	mem.Put<u32>(board + 0x80, 9); // no such kind
	EXPECT_EQ(mem.Read(WANTED)[Milestones], 1);
	mem.Put<u32>(board + 0x4c, 55); // the game itself has written too many
	EXPECT_EQ(mem.Read(WANTED)[Milestones], 0);
	mem.Put<u32>(board + 0x4c, 4);
	mem.Put<u32>(board + 0x40, 0);
	EXPECT_EQ(mem.Read(WANTED)[Milestones], 0);
	mem.Put<u32>(board + 0x40, 1);
	mem.Put<u32>(GaugeAt(0x324) + 0x40, 0); // no chase
	EXPECT_EQ(mem.Read(WANTED)[Milestones], 0);
}

TEST(GamePanels, MostWantedMarksThePoliceInAChaseOnly)
{
	using namespace MostWantedTest;
	GuestMemory mem = InAChase();
	AddOther(mem, POLICE_LIST, 0, 620, 320);
	const u32 second = AddOther(mem, POLICE_LIST, 1, 580, 300);
	mem.Put<u32>(second + 0x1d8, 77);
	const u32 third = AddOther(mem, POLICE_LIST, 2, 590, 300);
	mem.Put<u32>(third + 0xa00 + 0x3c, 0); // on patrol
	const u32 fourth = AddOther(mem, POLICE_LIST, 3, 590, 300);
	mem.Put<u32>(fourth + 0x224, 0); // not in the world
	AddOther(mem, POLICE_LIST, 4, 990, 300); // far away
	Frame f = mem.Read(WANTED);
	ASSERT_EQ(f[Nearby], 2);
	EXPECT_EQ(PointX(f[Points]), On(620));
	EXPECT_EQ(PointY(f[Points]), On(320));
	EXPECT_EQ(f[Points + 1] & 0xff, static_cast<s32>(RoadMark::Police));
	EXPECT_EQ(f[Points + 3] & 0xff, static_cast<s32>(RoadMark::Helicopter));
	mem.Put<u32>(GaugeAt(0x324) + 0x40, 0);
	EXPECT_EQ(mem.Read(WANTED)[Nearby], 0);
}

TEST(GamePanels, MostWantedReadsRaces)
{
	using namespace MostWantedTest;
	GuestMemory mem = InARaceOf(1);
	AddOther(mem, RIVAL_LIST, 0, 620, 320);
	Frame f = mem.Read(WANTED);
	EXPECT_EQ(f[Shown], SHOWS_RANK | SHOWS_LAP | SHOWS_CLOCK);
	EXPECT_EQ(f[Rank], 2);
	EXPECT_EQ(f[Cars], 3);
	EXPECT_EQ(f[Lap], 4);
	EXPECT_EQ(f[Laps], 5);
	EXPECT_EQ(f[Covered], -1);
	EXPECT_EQ(f[LapTime], 61500);
	EXPECT_EQ(Table(f), (std::vector<Row>{{"RAZOR", -20, 0}, {"PLAYER", 0, 1}, {"BULL", 20, 0}}));
	ASSERT_EQ(f[Nearby], 1);
	EXPECT_EQ(f[Points + 1] & 0xff, static_cast<s32>(RoadMark::Rival));

	mem.Put<u8>(OPTIONS + 0x44, 0);
	mem.Put<u32>(GaugeAt(0x320) + 0x50 + 0x78, 1); // the first one is out
	EXPECT_EQ(Table(mem.Read(WANTED)), (std::vector<Row>{{"RAZOR", BOARD_NO_GAP, 0}, {"PLAYER", 0, 1}, {"BULL", 66, 0}}));

	f = InARaceOf(0).Read(WANTED);
	EXPECT_EQ(f[Shown], SHOWS_RANK | SHOWS_CLOCK);
	EXPECT_EQ(f[Covered], 42);
	f = InARaceOf(4).Read(WANTED);
	EXPECT_EQ(f[Shown], SHOWS_CLOCK);
	EXPECT_EQ(f[Gate], 1);
	EXPECT_EQ(f[Gates], 6);
	EXPECT_EQ(f[Covered], 42);
	EXPECT_EQ(f[Board], 0);
	EXPECT_EQ(Table(InARaceOf(5).Read(WANTED))[0].gap, BOARD_NO_GAP) << "speeds";

	// A race of the career is a description in a database, here derived from another one.
	mem = InARaceOf(1);
	const u32 event = RACE_OBJECT + 0x100, first = event + 0x100, second = event + 0x200;
	mem.Put<u32>(RACE_OBJECT, 0);
	mem.Put(RACE_OBJECT + 4, event);
	mem.Put(event + 4, first);
	EXPECT_EQ(mem.Read(WANTED)[Shown], 0) << "no kind at all";
	mem.Put(first + 0x10, second);
	mem.Put(second, second + 0x40);
	mem.Put<u32>(second + 4, 2);
	mem.Put<u32>(second + 8, 1);
	mem.Put<u32>(second + 0x40 + 12, 0x0f6bcde1);
	mem.Put(second + 0x40 + 16, second + 0x81);
	mem.Put<u8>(second + 0x40 + 23, 0x20);
	std::strcpy(reinterpret_cast<char*>(&mem.Bytes()[second + 0x81]), "speedtrap");
	f = mem.Read(WANTED);
	EXPECT_EQ(f[Shown], SHOWS_RANK | SHOWS_CLOCK);
	EXPECT_EQ(Table(f)[0].gap, BOARD_NO_GAP);
	std::strcpy(reinterpret_cast<char*>(&mem.Bytes()[second + 0x81]), "knockout");
	EXPECT_EQ(mem.Read(WANTED)[Shown], SHOWS_RANK | SHOWS_LAP | SHOWS_CLOCK);
	mem.Put<u8>(second + 0x40 + 23, 0x02);
	EXPECT_EQ(mem.Read(WANTED)[Shown], 0) << "a list of several";
	mem.Put<u32>(second + 0x18, second + 0xa0);
	mem.Put<u32>(second + 0x40 + 16, 0x20);
	mem.Put<u8>(second + 0x40 + 23, 0x10);
	mem.Put(second + 0xc0, second + 0x81);
	EXPECT_EQ(mem.Read(WANTED)[Shown], SHOWS_RANK | SHOWS_LAP | SHOWS_CLOCK) << "among the description's own data";
	mem.Put<u32>(second + 8, 0);
	EXPECT_EQ(mem.Read(WANTED)[Shown], 0) << "the description is not filled in";

	mem = InARaceOf(1);
	mem.Put<u32>(STATUS + 0x1c38, 0); // over
	f = mem.Read(WANTED);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Shown], 0);
	EXPECT_EQ(f[Board], 0);
	mem = InARaceOf(1);
	for (u32 i = 0x40; i < 0x50; i += 4)
		mem.Put<s32>(GaugeAt(0x31c) + i, -1); // not filled in yet
	f = mem.Read(WANTED);
	EXPECT_EQ(f[Shown], SHOWS_CLOCK);
}

TEST(GamePanels, MostWantedsDialHasOneOfFourEnds)
{
	using namespace MostWantedTest;
	GuestMemory mem = Driving();
	for (const auto& [most, end] : std::initializer_list<std::pair<float, s32>>{{6900, 7000}, {7000, 8000}, {7999, 8000}, {8000, 9000}, {9000, 10000}, {9900, 10000}})
	{
		mem.Put(GaugeAt(0x2e8) + 0x64, most);
		EXPECT_EQ(mem.Read(WANTED)[DialEnd], end) << most;
	}
}

TEST(GamePanels, MostWantedRejects)
{
	using namespace MostWantedTest;
	const GuestMemory good = Driving();
	ASSERT_EQ(good.Read(WANTED)[Valid], 1);
	ExpectRejected<u32>(good, WANTED, LAST, 0, "a menu, a film or a message");
	ExpectRejected<u32>(good, WANTED, 0x5754e8, 0, "no player");
	ExpectRejected<u32>(good, WANTED, 0x5754e8, 2, "two of them");
	ExpectRejected<u32>(good, WANTED, FIRST + 4, 0x4fc600, "not a player");
	ExpectRejected<u32>(good, WANTED, OWNER + 0xfc, 0, "no display");
	ExpectRejected<u32>(good, WANTED, HUD + 0x10, HUD + 0x10, "something else in its place");
	ExpectRejected<u32>(good, WANTED, HUD + 0x14, 0, "not a display");
	ExpectRejected<u32>(good, WANTED, GaugeAt(0x2e8) + 0x10, 6, "a gauge that was written over");
	ExpectRejected<u32>(good, WANTED, GaugeAt(0x2e4) + 0x24, 0, "a gauge of another kind");
	ExpectRejected<u32>(good, WANTED, 0x56f0ec, 0, "no options");
	ExpectRejected(good, WANTED, GaugeAt(0x2e4) + 0x50, NOT_A_NUMBER, "speed is not a number");
	ExpectRejected(good, WANTED, GaugeAt(0x2e4) + 0x50, 250.0f, "impossible speed");
	ExpectRejected(good, WANTED, GaugeAt(0x2e8) + 0x5c, -1.0f, "less than no revs");
	ExpectRejected(good, WANTED, GaugeAt(0x2e8) + 0x60, 12000.0f, "a red line beyond the dial");
	ExpectRejected(good, WANTED, GaugeAt(0x2e8) + 0x64, 0.0f, "a dial without an end");
	ExpectRejected<u32>(good, WANTED, GaugeAt(0x2e8) + 0x68, 10, "no such gear");
}

TEST(GamePanels, MostWantedDrivesOnWithoutAMap)
{
	using namespace MostWantedTest;
	const auto without = [](u32 address, auto value) {
		GuestMemory mem = Driving();
		AddIcon(mem, 0, 8, 3, 700, 300);
		mem.Put(address, value);
		const Frame f = mem.Read(WANTED);
		EXPECT_EQ(f[Valid], 1);
		EXPECT_EQ(f[Scene], 0);
		EXPECT_EQ(f[Nearby], 0);
	};
	without(0x56e1b4, u32(0));
	without(0x58b214, u32(1));
	without(TRACKS + 0x120 + 0xb4, NOT_A_NUMBER);
	without(VEHICLE + 0xe0, u32(0));
	without(VEHICLE + 0x700 + 0x18, NOT_A_NUMBER);
}

namespace MostWantedTest
{
	/// The game's own part, as for Underground 2: each frame it compares what to show with what it was, and tells the gauges
	/// whose bits have changed.
	std::vector<u32> RunDisplay(GuestMemory& mem, std::map<u32, bool>& visible)
	{
		const auto get = [&](u32 address) {
			u64 value;
			std::memcpy(&value, &mem.Bytes()[address], sizeof(value));
			return value;
		};
		const u64 changed = get(LAST) ^ ALL;
		std::vector<u32> places;
		for (const auto& [place, gauge] : GAUGE)
		{
			if (!visible.contains(place) || (changed & gauge.second))
				visible[place] = (get(GaugeAt(place) + 0x10) & ALL) != 0;
			if (visible[place])
				places.push_back(place);
		}
		mem.Put(LAST, ALL);
		return places;
	}
} // namespace MostWantedTest

TEST(GamePanels, MostWantedsGaugesLeaveTheScreenAndComeBack)
{
	using namespace MostWantedTest;
	GuestMemory mem = InARaceOf(1);
	const std::vector<u8> before = mem.Bytes();
	const Frame frame = mem.Read(WANTED);
	std::map<u32, bool> visible;
	const std::vector<u32> all = RunDisplay(mem, visible);
	ASSERT_EQ(all.size(), GAUGE.size());
	const std::vector<u32> message = {0x2f4};
	OwnDisplay display;
	EXPECT_TRUE(display.Update(WANTED, mem.Bytes(), ~Bit(Item::Other), false));
	EXPECT_EQ(mem.Read(WANTED), frame) << "before the game has seen it";
	EXPECT_EQ(RunDisplay(mem, visible), message);
	EXPECT_EQ(mem.Read(WANTED), frame);
	EXPECT_FALSE(display.Update(WANTED, mem.Bytes(), ~Bit(Item::Other), false));

	// A state that was saved without them.
	GuestMemory loaded = mem;
	std::map<u32, bool> then = visible;
	EXPECT_TRUE(AfterLoading().Update(WANTED, loaded.Bytes(), 0, false));
	EXPECT_EQ(RunDisplay(loaded, then), all);

	EXPECT_TRUE(display.Update(WANTED, mem.Bytes(), 0, false));
	EXPECT_EQ(RunDisplay(mem, visible), all);
	EXPECT_EQ(mem.Bytes(), before);
}

TEST(GamePanels, MostWantedsGaugesGoWithTheirItems)
{
	using namespace MostWantedTest;
	const auto gone = [](u32 items) {
		GuestMemory mem = Driving();
		std::map<u32, bool> visible;
		RunDisplay(mem, visible);
		OwnDisplay display;
		display.Update(WANTED, mem.Bytes(), items, false);
		RunDisplay(mem, visible);
		std::vector<u32> places;
		for (const auto& [place, shown] : visible)
		{
			if (!shown)
				places.push_back(place);
		}
		return places;
	};
	using Places = std::vector<u32>;
	EXPECT_EQ(gone(Bit(Item::Speed)), (Places{0x2e4, 0x2e8, 0x300, 0x308, 0x30c}));
	EXPECT_EQ(gone(Bit(Item::Rank)), Places{0x320});
	EXPECT_EQ(gone(Bit(Item::Rank) | Bit(Item::Lap) | Bit(Item::Times)), (Places{0x31c, 0x320}));
	EXPECT_EQ(gone(Bit(Item::Heat)), Places{0x2fc});
	EXPECT_EQ(gone(Bit(Item::Wanted)), (Places{0x324, 0x328})) << "the message of the cost stays";
	EXPECT_EQ(gone(Bit(Item::Map)), Places{0x344});
}

TEST(GamePanels, MostWantedKeepsItsTableInAChaseInARace)
{
	using namespace MostWantedTest;
	GuestMemory mem = InARaceOf(1);
	mem.Put<u32>(GaugeAt(0x324) + 0x40, 1);
	std::map<u32, bool> visible;
	RunDisplay(mem, visible);
	OwnDisplay display;
	EXPECT_TRUE(display.Update(WANTED, mem.Bytes(), ~Bit(Item::Other), false));
	EXPECT_EQ(RunDisplay(mem, visible), (std::vector<u32>{0x2f4, 0x320}));
	mem.Put<u32>(GaugeAt(0x324) + 0x40, 0);
	EXPECT_TRUE(display.Update(WANTED, mem.Bytes(), ~Bit(Item::Other), false));
	EXPECT_EQ(RunDisplay(mem, visible), std::vector<u32>{0x2f4});
}

TEST(GamePanels, MostWantedReadsTheDisplayOfADrag)
{
	using namespace MostWantedTest;
	GuestMemory mem = InARaceOf(2);
	const Frame usual = mem.Read(WANTED);
	constexpr u32 DIAL = 0x8f8000;
	for (const u32 place : {0x2e8, 0x2f4, 0x2fc, 0x324, 0x328, 0x344})
		mem.Put<u32>(HUD + place, 0);
	EXPECT_EQ(mem.Read(WANTED)[Valid], 0) << "without any dial";
	mem.Put(HUD + 0x2ec, DIAL);
	mem.Put<u64>(DIAL + 0x10, 2);
	mem.Put<u32>(DIAL + 0x24, 0x4e0f80);
	mem.Put(DIAL + 0x64, 5124.0f);
	mem.Put(DIAL + 0x68, 6500.0f);
	mem.Put(DIAL + 0x6c, 7500.0f);
	mem.Put<u32>(DIAL + 0x70, 3);
	mem.Put(GaugeAt(0x31c) + 0x58, 42.9f);
	const Frame f = mem.Read(WANTED);
	EXPECT_EQ(f[Covered], 42);
	EXPECT_EQ(f[Valid], 1);
	for (const Field same : {Speed, Gear, Revs, RedLine, DialEnd, Nitrous, SlowMotion, Rank, Cars, LapTime})
		EXPECT_EQ(f[same], usual[same]) << same;
	EXPECT_EQ(f[Shown], SHOWS_RANK | SHOWS_CLOCK);
	EXPECT_EQ(f[Board], 0) << "the game shows no table";
	EXPECT_EQ(f[Scene], 0) << "nor a map";
	EXPECT_EQ(f[Nearby], 0);

	const std::vector<u8> before = mem.Bytes();
	OwnDisplay display;
	EXPECT_TRUE(display.Update(WANTED, mem.Bytes(), ~Bit(Item::Other), false));
	std::vector<u32> hidden;
	for (const auto& [place, gauge] : GAUGE)
	{
		u64 now, then;
		std::memcpy(&now, &mem.Bytes()[GaugeAt(place) + 0x10], 8);
		std::memcpy(&then, &before[GaugeAt(place) + 0x10], 8);
		if (now != then)
			hidden.push_back(place);
	}
	EXPECT_EQ(hidden, (std::vector<u32>{0x2e4, 0x300, 0x308, 0x30c, 0x31c, 0x320}));
	EXPECT_EQ(mem.Bytes()[DIAL + 0x10], 2) << "the dial has the light for the moment to shift";
}

TEST(GamePanels, MostWantedsGaugesStayWhereTheyAreNotKnown)
{
	using namespace MostWantedTest;
	for (const auto& [place, gauge] : GAUGE)
	{
		if (place == 0x2f4)
			continue; // it stays in any case
		GuestMemory mem = Driving();
		mem.Put(GaugeAt(place) + 0x10, gauge.second | 0x100);
		const std::vector<u8> before = mem.Bytes();
		OwnDisplay display;
		EXPECT_FALSE(display.Update(WANTED, mem.Bytes(), ~0u, false)) << std::hex << place;
		EXPECT_EQ(mem.Bytes(), before);
	}
	std::vector<u32> functions;
	for (const auto& [place, gauge] : GAUGE)
		functions.push_back(GaugeAt(place) + 0x24);
	const std::vector<u8> memory = Driving().Bytes();
	OwnDisplay display;
	std::vector<u8> after = memory;
	ASSERT_TRUE(display.Update(WANTED, after, ~Bit(Item::Other), false));
	std::memset(&after[0x5754e0], 0, 4);
	for (const u32 word : functions)
		after[word] ^= 0x55;
	const std::vector<u8> left = after;
	EXPECT_FALSE(display.Update(WANTED, after, 0, false)) << "the memory has another use now";
	EXPECT_EQ(after, left);
}

namespace MostWantedTest
{
	constexpr u32 PIECE_DATA = 0x1000000, PIECE_ROOM = 0x4000;

	std::vector<u8> PieceHead(const char* form, u32 packed)
	{
		std::vector<u8> head(16);
		std::memcpy(head.data(), form, 4);
		const u32 size = 9088;
		std::memcpy(&head[8], &size, 4);
		std::memcpy(&head[12], &packed, 4);
		return head;
	}

	/// Packs as the game's "JDLZ". Each eight steps have a byte in front that says which are copies, and each eight copies
	/// one that says which of the two forms they have.
	std::vector<u8> PackCopies(const std::vector<u8>& data)
	{
		std::vector<u8> out;
		size_t copies_at = 0, forms_at = 0;
		u32 steps = 0, copies = 8;
		for (size_t at = 0; at < data.size(); steps++)
		{
			const auto same = [&](size_t back, size_t most) {
				size_t n = 0;
				while (back <= at && n < most && at + n < data.size() && data[at + n] == data[at + n - back])
					n++;
				return n;
			};
			if (steps % 8 == 0)
			{
				copies_at = out.size();
				out.push_back(0);
			}
			if (copies == 8)
			{
				forms_at = out.size();
				out.push_back(0);
				copies = 0;
			}
			constexpr size_t far = 1044;
			const size_t near = same(1, 4098), away = same(far, 34), count = std::max(near, away);
			if (count < 3)
			{
				out.push_back(data[at++]);
				continue;
			}
			out[copies_at] |= 1 << steps % 8;
			if (near > away)
			{
				out[forms_at] |= 1 << copies;
				out.push_back(static_cast<u8>((near - 3) >> 8 << 4));
				out.push_back(static_cast<u8>(near - 3));
			}
			else
			{
				out.push_back(static_cast<u8>((far - 17) >> 8 << 5 | (away - 3)));
				out.push_back(static_cast<u8>(far - 17));
			}
			copies++;
			at += count;
		}
		std::vector<u8> whole = PieceHead("JDLZ", static_cast<u32>(16 + out.size()));
		whole.insert(whole.end(), out.begin(), out.end());
		return whole;
	}

	/// Packs as the game's "HUFF": codes of 1, 8 and 9 bits, with 0xaa for a run, for itself and for the end.
	std::vector<u8> PackCodes(const std::vector<u8>& data, u32 claimed = 9088)
	{
		std::vector<bool> bits;
		const auto put = [&](u32 value, u32 count) {
			while (count--)
				bits.push_back(value >> count & 1);
		};
		const auto number = [&](u32 value) {
			u32 length = 2;
			while (value >= (2u << length) - 4)
				length++;
			put(1, length - 1);
			put(value + 4 - (1u << length), length);
		};
		constexpr u8 common = 0x11, other = 0xaa;
		put(0x30fb, 16);
		put(claimed, 24);
		put(other, 8);
		for (const u32 count : {1, 0, 0, 0, 0, 0, 0, 1, 254})
			number(count);
		number(common); // from 0 on
		number(other - common - 1);
		for (int i = 0; i < 254; i++)
			number(0);
		std::array<u32, 256> codes{};
		for (u32 i = 0, byte = other + 1; i < 254; byte++)
		{
			if (u8(byte) != common && u8(byte) != other)
				codes[u8(byte)] = 258 + i++;
		}
		for (size_t at = 0; at < data.size();)
		{
			size_t run = 0;
			while (at > 0 && at + run < data.size() && data[at + run] == data[at - 1])
				run++;
			if (run > 3)
			{
				put(128, 8);
				number(run);
				at += run;
				continue;
			}
			const u8 byte = data[at++];
			if (byte == common)
				put(0, 1);
			else if (byte != other)
				put(codes[byte], 9);
			else
			{
				put(128, 8);
				number(0);
				put(byte, 9);
			}
		}
		put(128, 8);
		number(0);
		put(1, 1);
		std::vector<u8> out(bits.size() / 8 + 1);
		for (size_t i = 0; i < bits.size(); i++)
			out[i / 8] |= bits[i] << (7 - i % 8);
		std::vector<u8> whole = PieceHead("HUFF", static_cast<u32>(out.size()));
		whole.insert(whole.end(), out.begin(), out.end());
		return whole;
	}

	/// The unpacked piece: some description, 16 colours, and the pixels as the game sends them.
	std::vector<u8> Piece(GSLocalMemory& gs, u32 number)
	{
		std::vector<u8> piece(9088);
		for (u32 i = 0; i < 0x300; i++)
			piece[i] = i % 3 ? 0x11 : static_cast<u8>(i * number);
		const std::vector<u8> palette = LinearPalette(4), pixels = UploadPixels(gs, 128, 128, 4);
		std::copy(palette.begin(), palette.end(), piece.begin() + 0x300);
		std::copy(pixels.begin(), pixels.end(), piece.begin() + 0x380);
		// The lower half has one colour, which differs from piece to piece.
		std::fill(piece.begin() + 0x380 + 0x1000, piece.end(), u8(number % 16 * 0x11));
		return piece;
	}

	void PutPiece(GuestMemory& mem, u32 number, const std::vector<u8>& packed)
	{
		const u32 at = PIECE_DATA + number * PIECE_ROOM;
		ASSERT_LE(packed.size(), PIECE_ROOM);
		std::copy(packed.begin(), packed.end(), mem.Bytes().begin() + at);
		mem.Put(PIECES + 0x48 + number * 4, at);
	}

	std::vector<Picture> Pictures(const GuestMemory& mem)
	{
		std::vector<Snapshot> shots = TexturesInMemory(WANTED, AllParts(WANTED));
		CaptureMain(shots, mem.Bytes());
		Collector collector;
		PublishTextures(shots, collector.Sink());
		return collector.pictures;
	}
} // namespace MostWantedTest

TEST(GamePanelArt, PutsTheMapOfMostWantedTogether)
{
	using namespace MostWantedTest;
	GSLocalMemory gs;
	GuestMemory good = Driving();
	for (u32 i = 0; i < 64; i++)
		PutPiece(good, i, i % 3 ? PackCodes(Piece(gs, i)) : PackCopies(Piece(gs, i)));
	const std::vector<Picture> found = Pictures(good);
	ASSERT_EQ(found.size(), 1u);
	EXPECT_EQ(found[0].name, "city");
	ASSERT_EQ(found[0].width, 1024);
	ASSERT_EQ(found[0].height, 1024);
	for (int piece = 0; piece < 64; piece++)
	{
		for (int i = 0; i < 128 * 64; i += 7)
		{
			const int x = i % 128, y = i / 128, at = (piece / 8 * 128 + y) * 1024 + piece % 8 * 128 + x;
			ASSERT_EQ(found[0].pixels[at], ArgbColour(IndexAt(x, y, 4)) | 0xff000000) << piece << " at " << x << ", " << y;
			ASSERT_EQ(found[0].pixels[at + 64 * 1024], ArgbColour(piece % 16) | 0xff000000) << piece;
		}
	}

	const auto without = [&](u32 number, const std::vector<u8>& packed, const char* what) {
		GuestMemory mem = good;
		PutPiece(mem, number, packed);
		EXPECT_TRUE(Pictures(mem).empty()) << what;
	};
	const std::vector<u8> piece = Piece(gs, 5);
	std::vector<u8> bad = PackCodes(piece);
	bad[0] = 'X';
	without(5, bad, "another form");
	bad = PackCodes(piece);
	bad[8]++;
	without(5, bad, "another size");
	bad = PackCodes(piece);
	bad[16]++;
	without(5, bad, "another kind of codes");
	for (const u32 cut : {8u, 40u, 600u})
	{
		bad = PackCodes(piece);
		bad[12] = u8(cut), bad[13] = u8(cut >> 8), bad[14] = 0;
		without(5, bad, "codes that end too early");
		bad = PackCopies(piece);
		bad[12] = u8(cut), bad[13] = u8(cut >> 8), bad[14] = 0;
		without(6, bad, "copies that end too early");
	}
	without(5, PackCodes(std::vector<u8>(piece.begin(), piece.end() - 1)), "a byte is missing");
	without(5, PackCodes(piece, 9087), "its own size is another one");
	without(6, PieceHead("JDLZ", 0), "nothing in it");
	bad = PieceHead("JDLZ", 32);
	bad.insert(bad.end(), {0xff, 0xff, 0x00, 0x00, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0});
	without(6, bad, "a copy of what is not there");
	GuestMemory mem = good;
	mem.Put<u32>(PIECES + 0x48 + 9 * 4, 0);
	EXPECT_TRUE(Pictures(mem).empty()) << "a piece that is not there yet";
	mem.Put(PIECES + 0x48 + 9 * 4, u32(MEMORY_SIZE - 0x1000));
	EXPECT_TRUE(Pictures(mem).empty());
}

// The map of a race is cut out of the city's. Its rim runs into the colour of the ground, which goes on around it.
TEST(GamePanelArt, GivesTheMapOfARaceGroundAround)
{
	using namespace MostWantedTest;
	GuestMemory mem = Driving();
	const auto piece = [](u8 index) {
		std::vector<u8> data(9088);
		const u32 colours[] = {0x80000000, 0x80604020, 0x80ffffff};
		std::memcpy(&data[0x300], colours, sizeof(colours));
		std::fill(data.begin() + 0x380, data.end(), index);
		return data;
	};
	for (u32 i = 0; i < 64; i++)
	{
		const bool inside = i / 8 >= 2 && i / 8 < 5 && i % 8 >= 1 && i % 8 < 4;
		PutPiece(mem, i, PackCopies(piece(i == 3 * 8 + 2 ? 0x22 : inside ? 0x11 : 0)));
	}
	// Eight dark pixels, as at the rims of the roads.
	std::vector<u8> dark = piece(0x11);
	std::fill_n(dark.begin() + 0x380 + 4000, 4, 0);
	PutPiece(mem, 3 * 8 + 3, PackCopies(dark));
	const std::vector<Picture> found = Pictures(mem);
	ASSERT_EQ(found.size(), 2u);
	EXPECT_EQ(found[1].name, "course");
	EXPECT_EQ(Numbers(found[1]), (std::vector<std::array<float, 4>>{{0, 0, 0, 1}, {-12800, 0, -6400, 6400}})) << "the white piece";
	const auto at = [&](int x, int y) { return found[0].pixels[y * 1024 + x]; };
	constexpr u32 ground = 0xff204060;
	EXPECT_EQ(at(0, 0), ground);
	EXPECT_EQ(at(1023, 1023), ground);
	EXPECT_EQ(at(130, 260), ground);
	EXPECT_EQ(at(2 * 128 + 64, 3 * 128 + 64), 0xffffffff) << "the middle is as it was";
	EXPECT_EQ(std::ranges::count(found[0].pixels, 0xff000000), 8) << "and so are dark places in it";

	// A step in the cut: without its corner the map has the ground there too, and none of the black.
	PutPiece(mem, 2 * 8 + 1, PackCopies(piece(0)));
	const std::vector<Picture> step = Pictures(mem);
	ASSERT_EQ(step.size(), 2u);
	EXPECT_EQ(std::ranges::count(step[0].pixels, 0xff000000), 8);
	EXPECT_EQ(step[0].pixels[(2 * 128 + 64) * 1024 + 128 + 64], ground);
	PutPiece(mem, 2 * 8 + 1, PackCopies(piece(0x11)));

	// With something at the cut that is not ground, on each of its sides.
	for (const u32 number : {2 * 8 + 2, 4 * 8 + 2, 3 * 8 + 1, 3 * 8 + 3})
		PutPiece(mem, number, PackCopies(piece(0x22)));
	const std::vector<Picture> cut = Pictures(mem);
	ASSERT_EQ(cut.size(), 2u);
	const auto red = [&](int x, int y) { return cut[0].pixels[y * 1024 + x] >> 16 & 255; };
	constexpr int middle_x = 2 * 128 + 64, middle_y = 3 * 128 + 64, left = 128, right = 4 * 128 - 1, top = 2 * 128, bottom = 5 * 128 - 1;
	EXPECT_EQ(red(middle_x, top - 6), 0x20u);
	EXPECT_EQ(red(middle_x, top), 0x20u);
	EXPECT_EQ(red(middle_x, top + 24), 0xffu);
	const u32 between = red(middle_x, top + 12);
	EXPECT_GT(between, 0x60u);
	EXPECT_LT(between, 0xb0u);
	EXPECT_EQ(red(middle_x, bottom - 12), between);
	EXPECT_EQ(red(left + 12, middle_y), between);
	EXPECT_EQ(red(right - 12, middle_y), between);
}

// Whatever is in a piece, nothing may be read or written outside of it. The sanitizers look on.
TEST(GamePanelArt, SurvivesAnythingInTheMapOfMostWanted)
{
	using namespace MostWantedTest;
	GSLocalMemory gs;
	GuestMemory mem = Driving();
	for (u32 i = 1; i < 64; i++)
		PutPiece(mem, i, PieceHead("none", 16));
	const std::vector<u8> piece = Piece(gs, 3), forms[] = {PackCopies(piece), PackCodes(piece)};
	u32 random = 1;
	const auto next = [&]() {
		random = random * 1664525 + 1013904223;
		return random >> 8;
	};
	for (int round = 0; round < 400; round++)
	{
		std::vector<u8> packed = forms[round % 2];
		for (int n = 0; n <= round / 50; n++)
		{
			// Mostly near the beginning, where the codes are described.
			const size_t room = n % 2 ? packed.size() - 16 : 200;
			packed[16 + next() % room] = static_cast<u8>(next());
		}
		PutPiece(mem, 0, packed);
		EXPECT_TRUE(Pictures(mem).empty());
	}
}
