// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "panels/DevilMayCry/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <algorithm>
#include <bit>
#include <numbers>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::DevilMayCry;
	constexpr u32 LOOP = 0x752110, STAGE = 0x752380, ROOM = 0x752384, DANTE = 0x5b71b0, FLAGS = 0x753e58, HOLDS = 0x753e68;
	constexpr u32 STATE = 0x754130, STORY = 0x754140, LOCKS = 0x7541f4, MISSION = 0x754014, BAG = 0x754240, BAG_COUNT = 0x75422b;
	constexpr u32 PLACE = DANTE + 0x120, ANGLE = DANTE + 0xd4, FOE = 0x1200000;
	constexpr u32 GARDEN = 2, CASTLE = 1, SHIP = 5;

	constexpr u32 PieceAt(u32 stage, u32 floor, u32 room) { return 0x535b60 + 9000 * stage + 1000 * floor + 20 * room; }
	constexpr u32 OriginAt(u32 stage, u32 room) { return 0x543250 + 400 * stage + 8 * room; }
	constexpr u32 RoomsAt(u32 mission) { return 0x542e50 + 32 * mission; }
	constexpr u32 DoorAt(u32 stage, u32 n) { return 0x543bb0 + 0x1000 * stage + 16 * n; }
	constexpr u32 GoalAt(u32 mission, u32 n) { return 0x549bb0 + 24 * mission + 8 * n; }
	constexpr u32 SizeAt(u32 stage, u32 room) { return 0x549e80 + 800 * stage + 16 * room; }
	constexpr u32 HeightsAt(u32 stage, u32 room) { return 0x54b140 + 2000 * stage + 40 * room; }

	using Things = std::vector<std::array<s16, 3>>;
	void PutBag(GuestMemory& mem, const Things& things)
	{
		mem.Put<u8>(BAG_COUNT, things.size());
		for (u32 i = 0; i < things.size(); i++)
		{
			mem.Put<u8>(BAG + i * 4, things[i][0]);
			mem.Put<u8>(BAG + i * 4 + 1, things[i][1]);
			mem.Put<s16>(BAG + i * 4 + 2, things[i][2]);
		}
	}

	void PutPiece(GuestMemory& mem, u32 at, u16 page, std::array<s32, 4> corners)
	{
		mem.Put<u16>(at, page);
		mem.Put(at + 4, corners);
	}

	void PutDoor(GuestMemory& mem, u32 at, s8 floor, u16 x, u16 y, s8 angle, u8 size, u8 kind, u16 room, u16 other, u8 lock)
	{
		mem.Put(at, floor);
		mem.Put(at + 2, x);
		mem.Put(at + 4, y);
		mem.Put(at + 6, angle);
		mem.Put(at + 7, size);
		mem.Put(at + 8, kind);
		mem.Put(at + 10, room);
		mem.Put(at + 12, other);
		mem.Put(at + 14, lock);
	}

	/// The part of the program with the tables of the map.
	void PutMap(GuestMemory& mem)
	{
		for (const auto& [stage, lowest, highest] : {std::tuple<u32, s8, s8>{1, -2, 4}, {2, -3, 3}, {3, -2, 4}, {4, 0, 0}, {5, -3, 5}})
			mem.Put(0x535b18 + 12 * stage, std::array<s8, 2>{lowest, highest});
		for (u32 stage = 0; stage < 6; stage++)
		{
			for (u32 room = 0; room < 50; room++)
				mem.Put(HeightsAt(stage, room), -1.f);
			mem.Put<s8>(DoorAt(stage, 0), 15);
		}
		// The first floor of the garden's fourth room, and the one above it.
		PutPiece(mem, PieceAt(GARDEN, 3, 4), 1, {10, 20, 110, 60});
		PutPiece(mem, PieceAt(GARDEN, 4, 4), 2, {0, 0, 100, 40});
		mem.Put(OriginAt(GARDEN, 4), std::array<s32, 2>{1000, 400});
		mem.Put(SizeAt(GARDEN, 4), std::array<float, 4>{-1000, 2000, 3000, -2000});
		mem.Put(HeightsAt(GARDEN, 4), std::array<float, 10>{-99999, -99998, -99997, -50, 500, 5000, -1});
	}

	/// The ninth mission, in the garden.
	GuestMemory Playing()
	{
		GuestMemory mem;
		mem.Put<u32>(FLAGS, 0x80040000);
		mem.Put<u8>(LOOP, 2);
		mem.Put<u32>(STAGE, GARDEN);
		mem.Put<u32>(ROOM, 4);
		mem.Put<u8>(MISSION, 9);
		mem.Put<u32>(STORY, 0x8000);
		mem.Put<s16>(DANTE + 0x10a6, 1500);
		mem.Put<s16>(DANTE + 0x143c, 2000);
		mem.Put<s16>(DANTE + 0x1442, 500);
		mem.Put<u8>(0x754615, 6);
		mem.Put<s32>(0x754624, 35803);
		mem.Put<u16>(0x754610, 26);
		mem.Put<s32>(0x754628, 3);
		mem.Put<u8>(DANTE + 0x1440, 1);
		mem.Put<u8>(DANTE + 0x14a0, 3);
		mem.Put<u32>(0x754618, 0x60000000);
		PutBag(mem, {{0, 0, 1}, {0, 3, 1}, {0, 7, 1}, {2, 10, 3}, {2, 11, 95}, {2, 12, 4}, {2, 13, 151}, {2, 14, 1}, {5, 2, 1}});
		PutMap(mem);
		mem.Put(PLACE, std::array<float, 3>{0, 100, 1000});
		mem.Put(ANGLE, 0.f);
		mem.Put<std::array<u32, 2>>(LOCKS, {0x80000001, 7});
		mem.Put<u16>(GoalAt(10, 0) + 2, 1710);
		mem.Put<u16>(GoalAt(10, 0) + 4, 1867);
		mem.Put<s8>(GoalAt(10, 0), 3);
		mem.Put<u8>(GoalAt(10, 0) + 6, GARDEN);
		return mem;
	}

	std::vector<s32> PointsOf(const Frame& f, u32 from, u32 count) { return {&f[Points + from], &f[Points + from] + count}; }
	using Values = std::vector<s32>;
} // namespace

TEST(DevilMayCry, ReadsWhatHeHas)
{
	const Frame f = Playing().Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Health], 1500);
	EXPECT_EQ(f[Capacity], 2000);
	EXPECT_EQ(f[Magic], 500);
	EXPECT_EQ(f[MagicCap], 720);
	EXPECT_EQ(f[Triggered], 0);
	EXPECT_EQ(f[Money], 35803);
	EXPECT_EQ(f[Held], 2);
	EXPECT_EQ(f[Equipped], 3);
	EXPECT_EQ(f[Weapons], 0b10001001);
	EXPECT_EQ(f[Powers], 0x60000000);
	EXPECT_EQ(f[Style], 0);
	EXPECT_EQ(f[TimeLeft], -1);
	EXPECT_EQ(f[Tally], -1);
	EXPECT_EQ(f[FoeCapacity], 0);
	EXPECT_EQ(f[InMenu], 0);
	EXPECT_EQ(PointsOf(f, 0, DANTE_ITEMS), (Values{3, 95, 4, 151, 26, 3}));
	EXPECT_EQ(PointsOf(f, DANTE_LOCKS, DANTE_LOCK_WORDS), (Values{s32(0x80000001), 7}));
	EXPECT_EQ(PointsOf(f, DANTE_KEYS, 3), (Values{2 << 8 | 14, 5 << 8 | 2, 0}));

	GuestMemory mem = Playing();
	mem.Put<u32>(STATE, 0x8000);
	mem.Put<s16>(DANTE + 0x10a6, -1);
	mem.Put<s32>(0x754628, 9);
	const Frame other = mem.Read(GAME);
	EXPECT_EQ(other[Triggered], 1);
	EXPECT_EQ(other[Health], 0);
	EXPECT_EQ(other[Points + 5], 4);
}

TEST(DevilMayCry, KnowsTheDevilArm)
{
	GuestMemory mem = Playing();
	for (const auto& [kind, which, arm] : std::initializer_list<std::array<u8, 3>>{{0, 0, 1}, {0, 2, 4}, {1, 0, 2}, {2, 0, 3}, {3, 0, 3}, {4, 0, 0}, {4, 1, 3}})
	{
		mem.Put(DANTE + 0x1440, kind);
		mem.Put(DANTE + 0x14a4, which);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Held], arm) << u32(kind) << " " << u32(which);
		EXPECT_EQ(f[MagicCap], kind == 4 ? 0 : 720) << "no runes with the Force Edge";
		EXPECT_EQ(f[Magic], kind == 4 ? 0 : 500);
	}
}

TEST(DevilMayCry, TakesNoMoreFromTheBagThanThereIsRoomFor)
{
	GuestMemory mem = Playing();
	Things things = {{0, 12, 1}, {8, 1, 1}, {2, 10, 0}, {2, 13, -4}, {1, 1, 0}};
	for (s16 i = 0; i < 20; i++)
		things.push_back({4, i, 1});
	PutBag(mem, things);
	const Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Weapons], 0);
	EXPECT_EQ(PointsOf(f, 0, 4), (Values{0, 0, 0, 0}));
	EXPECT_EQ(f[Points + DANTE_KEYS], 4 << 8);
	EXPECT_EQ(f[Points + DANTE_KEYS + DANTE_KEYS_MOST - 1], 4 << 8 | 15);
	EXPECT_EQ(f[Points + DANTE_KEYS + DANTE_KEYS_MOST], 0);
	mem.Put<u8>(BAG_COUNT, 64);
	EXPECT_EQ(mem.Read(GAME)[Valid], 1);
	mem.Put<u8>(BAG_COUNT, 65);
	ExpectInvalid(mem, GAME, "a bag that is too full");
}

TEST(DevilMayCry, KnowsWhereHeIsOnTheMap)
{
	GuestMemory mem = Playing();
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Room], 0x204);
	EXPECT_EQ(f[Storey], 0);
	// A quarter across, and three quarters down.
	EXPECT_EQ(f[East], 10000 + 5000 / 4);
	EXPECT_EQ(f[North], 4000 + 2000 * 3 / 4);
	EXPECT_EQ(f[Facing], 180);
	EXPECT_EQ(PointsOf(f, DANTE_GOAL, 3), (Values{1710, 1867, 3}));

	mem.Put(PLACE, std::array<float, 3>{3000, 500, -2000});
	mem.Put(ANGLE, std::numbers::pi_v<float> / 2);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Storey], 1);
	EXPECT_EQ(f[East], 15000);
	EXPECT_EQ(f[North], 4000);
	EXPECT_EQ(f[Facing], 90);
	mem.Put(ANGLE, -std::numbers::pi_v<float> * 3);
	EXPECT_EQ(mem.Read(GAME)[Facing], 0);

	mem.Put(ANGLE, -std::numbers::pi_v<float> + .005f);
	EXPECT_EQ(mem.Read(GAME)[Facing], 0) << "and not 360";

	// When he flies.
	mem.Put<u32>(0x752ec0, 0x900000);
	mem.Put(0x900190, std::array<float, 3>{1000, 0, 0});
	EXPECT_EQ(mem.Read(GAME)[East], 15000) << "not yet";
	mem.Put<u32>(STATE, 0x2000);
	f = mem.Read(GAME);
	EXPECT_EQ(f[East], 12500);
	EXPECT_EQ(f[North], 5000);
	EXPECT_EQ(f[Storey], 0);
	mem.Put<u32>(0x752ec0, 3);
	EXPECT_EQ(mem.Read(GAME)[East], 15000) << "a pointer that is none";

	// Floors that the map does not have.
	mem.Put<u32>(STATE, 0);
	mem.Put(HeightsAt(GARDEN, 4), std::array<float, 10>{1, 2, 3, 4, 5, 6, 7, 8, 9, 10});
	mem.Put(PLACE + 4, 100.f);
	EXPECT_EQ(mem.Read(GAME)[Storey], 3);
}

TEST(DevilMayCry, TurnsTheRoomsThatLieAcross)
{
	GuestMemory mem = Playing();
	mem.Put<u32>(STAGE, SHIP);
	mem.Put<u32>(ROOM, 9);
	PutPiece(mem, PieceAt(SHIP, 3, 9), 0, {0, 0, 40, 80});
	mem.Put(OriginAt(SHIP, 9), std::array<s32, 2>{100, 200});
	mem.Put(SizeAt(SHIP, 9), std::array<float, 4>{0, 1000, 1000, 0});
	mem.Put(HeightsAt(SHIP, 9), std::array<float, 10>{-9, -8, -7, -6, 900, -1});
	mem.Put(PLACE, std::array<float, 3>{750, 0, 100});
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Room], 0x502) << "the same room at another time";
	EXPECT_EQ(f[Scene] >> DANTE_STAGE_SHIFT & 0xff, 5);
	EXPECT_EQ(f[Storey], 0);
	EXPECT_EQ(f[East], 1000 + 200) << "what was down";
	EXPECT_EQ(f[North], 2000 + 1000) << "what was across, the other way round";
	EXPECT_EQ(f[Facing], 90);
	EXPECT_EQ(f[Points + DANTE_GOAL + 2], DANTE_NO_GOAL) << "it is in the garden";
	mem.Put<u32>(ROOM, 7);
	EXPECT_EQ(mem.Read(GAME)[Points + DANTE_GOAL + 2], 3) << "a room of the garden's map";
	EXPECT_EQ(mem.Read(GAME)[Scene] >> DANTE_STAGE_SHIFT & 0xff, 2);
	mem.Put<u32>(ROOM, 0);
	EXPECT_EQ(mem.Read(GAME)[Points + DANTE_GOAL + 2], 3);

	mem = Playing();
	mem.Put<u32>(ROOM, 7);
	PutPiece(mem, PieceAt(GARDEN, 0, 7), 0, {0, 0, 40, 80});
	mem.Put(SizeAt(GARDEN, 7), std::array<float, 4>{0, 1000, 1000, 0});
	mem.Put(PLACE, std::array<float, 3>{750, 0, 100});
	f = mem.Read(GAME);
	EXPECT_EQ(f[East], 200);
	EXPECT_EQ(f[North], 1000);
}

TEST(DevilMayCry, HasNoMapWhereTheGameHasNone)
{
	GuestMemory mem = Playing();
	for (const auto& [stage, room] : std::initializer_list<std::pair<u32, u32>>{{1, 13}, {1, 33}, {2, 20}, {2, 25}, {3, 20}, {3, 39}, {3, 42},
			 {3, 44}, {4, 3}, {4, 4}, {4, 9}, {4, 10}, {4, 11}, {5, 12}})
	{
		mem.Put<u32>(STAGE, stage);
		mem.Put<u32>(ROOM, room);
		const Frame f = mem.Read(GAME);
		ASSERT_EQ(f[Valid], 1);
		EXPECT_EQ(f[Room], -1) << stage << " " << room;
		EXPECT_EQ(f[Points + DANTE_GOAL + 2], DANTE_NO_GOAL);
		EXPECT_EQ(f[Points + DANTE_LOCKS], 0);
	}

	// Numbers that are none.
	const GuestMemory good = Playing();
	for (const auto& [at, value] : std::initializer_list<std::pair<u32, float>>{{PLACE, 1e9f}, {PLACE, NOT_A_NUMBER}, {PLACE + 8, -1e9f},
			 {ANGLE, 1e9f}, {ANGLE, NOT_A_NUMBER}, {SizeAt(GARDEN, 4), 3000}, {SizeAt(GARDEN, 4) + 4, -2000}})
	{
		mem = good;
		mem.Put(at, value);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		EXPECT_EQ(f[Room], -1) << std::hex << at << " " << value;
	}
	for (const auto& [at, value] : std::initializer_list<std::pair<u32, s32>>{{PieceAt(GARDEN, 3, 4) + 4, 5000}, {PieceAt(GARDEN, 3, 4) + 4, -5000},
			 {PieceAt(GARDEN, 3, 4) + 8, 5000}, {PieceAt(GARDEN, 3, 4) + 8, -5000}, {OriginAt(GARDEN, 4), 5001}, {OriginAt(GARDEN, 4) + 4, -5001},
			 {0x535b18 + 12 * GARDEN, 0x0000fd03}, {0x535b18 + 12 * GARDEN, 0x00007f00}})
	{
		mem = good;
		mem.Put(at, value);
		EXPECT_EQ(mem.Read(GAME)[Room], -1) << std::hex << at << " " << value;
	}
}

TEST(DevilMayCry, ShowsOneOfTheRoomsThatAreThereTwice)
{
	GuestMemory mem = Playing();
	const auto shown = [&](u32 stage, u32 room) {
		mem.Put<u32>(STAGE, stage);
		mem.Put<u32>(ROOM, room);
		mem.Put(SizeAt(stage, room), std::array<float, 4>{-1000, 2000, 3000, -2000});
		EXPECT_EQ(mem.Read(GAME)[Room] >> 8, s32(stage));
		return mem.Read(GAME)[Room] & 0xff;
	};
	for (const auto& [stage, room, other] : std::initializer_list<std::array<s32, 3>>{{3, 30, 2}, {4, 13, 8}, {5, 6, 4}, {5, 8, 1}, {5, 9, 2}, {5, 10, 3},
			 {5, 11, 5}, {2, 14, 14}, {1, 16, 16}, {1, 30, 30}, {1, 8, 8}})
		EXPECT_EQ(shown(stage, room), other) << stage << " " << room;
	mem.Put<u32>(STORY + 4, 0x40);
	for (const auto& [room, other] : std::initializer_list<std::pair<s32, s32>>{{14, 9}, {16, 4}, {17, 0}, {18, 1}, {19, 13}, {24, 5}, {26, 21}, {27, 22},
			 {28, 23}, {29, 2}, {3, 3}})
		EXPECT_EQ(shown(GARDEN, room), other) << room;
	EXPECT_EQ(shown(3, 30), 2);
}

TEST(DevilMayCry, KnowsTheMission)
{
	GuestMemory mem = Playing();
	const auto scene = [&](u8 mission) {
		mem.Put(MISSION, mission);
		return mem.Read(GAME)[Scene];
	};
	const auto of = [](s32 card, s32 mission) { return card | GARDEN << DANTE_STAGE_SHIFT | mission << DANTE_MISSION_SHIFT; };
	EXPECT_EQ(scene(1), of(16, 1));
	EXPECT_EQ(scene(4), of(19, 4));
	EXPECT_EQ(scene(5), of(20, 5));
	EXPECT_EQ(scene(6), of(22, 7));
	EXPECT_EQ(scene(9), of(25, 10));
	EXPECT_EQ(scene(22), of(38, 23));
	EXPECT_EQ(scene(23), of(39, 24));
	mem.Put<u32>(STORY + 4, 0x1000000);
	mem.Put<u32>(STORY + 16, 0x1000);
	EXPECT_EQ(scene(5), of(21, 6));
	EXPECT_EQ(scene(4), of(19, 4));
	EXPECT_EQ(scene(23), of(40, 25));
	EXPECT_EQ(scene(9), of(25, 10));

	// A secret one has its own picture, but the map stays.
	mem.Put<u8>(0x754222, 1);
	mem.Put<u32>(0x75421c, 1);
	EXPECT_EQ(scene(9), of(43, 10));
	mem.Put<u32>(0x75421c, 12);
	EXPECT_EQ(scene(9), of(54, 10));
	mem.Put<u32>(0x75421c, 13);
	ExpectInvalid(mem, GAME, "a secret mission that is none");
	mem.Put<u8>(0x754222, 0);
	EXPECT_EQ(scene(9), of(25, 10)) << "the last one stays in memory";
}

TEST(DevilMayCry, TheGoalChangesInTheMissionToo)
{
	for (const auto& [mission, row, flag, bit] : std::initializer_list<std::array<u32, 4>>{{4, 4, STORY, 0x100000}, {5, 6, STORY + 0x14, 4},
			 {9, 10, STORY + 0xc, 2}, {15, 16, STORY + 8, 0x20000000}, {16, 17, STORY + 4, 0x2000}, {19, 20, STORY + 0xc, 0x10000}})
	{
		GuestMemory mem = Playing();
		mem.Put<u8>(MISSION, mission);
		mem.Put<u32>(STORY + 4, 0x1000000); // the fifth is tried again
		for (u32 i = 0; i < 2; i++)
		{
			mem.Put<u16>(GoalAt(row, i) + 2, 10 + i);
			mem.Put<u8>(GoalAt(row, i) + 6, GARDEN);
		}
		EXPECT_EQ(mem.Read(GAME)[Points + DANTE_GOAL], 10) << mission;
		mem.Put(flag, ~bit);
		EXPECT_EQ(mem.Read(GAME)[Points + DANTE_GOAL], 10) << mission;
		mem.Put(flag, bit);
		EXPECT_EQ(mem.Read(GAME)[Points + DANTE_GOAL], 11) << mission;
	}
}

TEST(DevilMayCry, HasTheBarOfAGreatFoe)
{
	GuestMemory mem = Playing();
	mem.Put<u32>(0x9ee4cc, FOE);
	mem.Put<s16>(0x9ee4d2, 1000);
	mem.Put<s16>(FOE + 0x10a6, 700);
	mem.Put<u8>(FOE + 0x12, 0x1a);
	EXPECT_EQ(mem.Read(GAME)[FoeCapacity], 0) << "no bar yet";
	mem.Put<u8>(0x9ee4d4, 1);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[FoeCapacity], 1000);
	EXPECT_EQ(f[FoeHealth], 700);
	EXPECT_EQ(f[Foe], 0) << "the game has not told who it is";
	mem.Put<u32>(0x7546ac + 10 * 4, 1);
	EXPECT_EQ(mem.Read(GAME)[Foe], 11);
	for (const auto& [kind, file] : std::initializer_list<std::pair<u8, u32>>{{0, 8}, {5, 12}, {6, 12}, {0x17, 19}, {0x1b, 19}, {0x1d, 17}})
	{
		mem.Put<u8>(FOE + 0x12, kind);
		mem.Put<u32>(0x7546ac + file * 4, 1);
		EXPECT_EQ(mem.Read(GAME)[Foe], file + 1) << u32(kind);
	}
	mem.Put<u8>(FOE + 0x12, 0x30);
	mem.Put<u32>(0x7546ac, 1);
	EXPECT_EQ(mem.Read(GAME)[Foe], 0);
	mem.Put<s16>(FOE + 0x10a6, -5);
	EXPECT_EQ(mem.Read(GAME)[FoeHealth], 0);
	mem.Put<s16>(FOE + 0x10a6, 1001);
	EXPECT_EQ(mem.Read(GAME)[FoeCapacity], 0);
	mem.Put<s16>(FOE + 0x10a6, -9);
	mem.Put<s16>(0x9ee4d2, -5);
	EXPECT_EQ(mem.Read(GAME)[FoeCapacity], 0);
	mem.Put<s16>(0x9ee4d2, 1000);
	mem.Put<u32>(0x9ee4cc, 0x02000000);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[FoeCapacity], 0);
}

TEST(DevilMayCry, HasWhatShowsForAWhileOnly)
{
	GuestMemory mem = Playing();
	mem.Put<s32>(0x5b0a6c, 90 * 60 + 30);
	EXPECT_EQ(mem.Read(GAME)[TimeLeft], -1);
	mem.Put<u8>(0x5b0a63, 1);
	EXPECT_EQ(mem.Read(GAME)[TimeLeft], 9050);
	mem.Put<s32>(0x5b0a6c, 0);
	EXPECT_EQ(mem.Read(GAME)[TimeLeft], 0);
	mem.Put<s32>(0x5b0a6c, -600);
	EXPECT_EQ(mem.Read(GAME)[TimeLeft], -1);
	mem.Put<s32>(0x5b0a6c, 60 * 60 * 60);
	EXPECT_EQ(mem.Read(GAME)[TimeLeft], -1);
	mem.Put<s32>(0x5b0a6c, 60);
	mem.Put<u32>(HOLDS, 0x8000);
	EXPECT_EQ(mem.Read(GAME)[TimeLeft], -1) << "the game takes it away in an event";
	mem.Put<u32>(HOLDS, 0x80000000);
	EXPECT_EQ(mem.Read(GAME)[TimeLeft], -1);

	mem.Put<s32>(0x5b0a70, 12);
	EXPECT_EQ(mem.Read(GAME)[Tally], -1);
	mem.Put<u8>(0x5b0a65, 1);
	EXPECT_EQ(mem.Read(GAME)[Tally], 12);
	mem.Put<u8>(0x5b0a66, 1);
	EXPECT_EQ(mem.Read(GAME)[Tally], -1);
	mem.Put<u8>(0x5b0a66, 0);
	mem.Put<s32>(0x5b0a70, 1000);
	EXPECT_EQ(mem.Read(GAME)[Tally], -1);
	mem.Put<s32>(0x5b0a70, -5);
	EXPECT_EQ(mem.Read(GAME)[Tally], -1);

	mem.Put<u8>(0x9ee4f2, 4);
	EXPECT_EQ(mem.Read(GAME)[Style], 0);
	mem.Put<u8>(0x9ee4ed, 1);
	EXPECT_EQ(mem.Read(GAME)[Style], 5);
	mem.Put<u8>(0x9ee4f2, 5);
	EXPECT_EQ(mem.Read(GAME)[Style], 0);
}

TEST(DevilMayCry, IsThereOnlyWhileTheGameShowsItsGauges)
{
	const GuestMemory good = Playing();
	ExpectRejected<u32>(good, GAME, FLAGS, 0, "no game runs");
	for (const u8 loop : {0, 1, 3, 5})
		ExpectRejected<u8>(good, GAME, LOOP, loop, "it loads or ends");
	ExpectRejected<u32>(good, GAME, FLAGS, 0x90040000, "he goes through a door");
	ExpectRejected<u32>(good, GAME, STATE, 0x200, "a film");
	ExpectRejected<u32>(good, GAME, 0x753e60, 0x40000000, "a scene");
	ExpectRejected<u32>(good, GAME, 0x753e64, 0x20, "a scene");
	ExpectRejected<u32>(good, GAME, HOLDS, 0x80, "no gauges");
	ExpectRejected<u8>(good, GAME, 0x9a3795, 1, "an event");
	ExpectRejected<u32>(good, GAME, STAGE, 0, "no part of the game");
	ExpectRejected<u32>(good, GAME, STAGE, 6, "no part of the game");
	ExpectRejected<u32>(good, GAME, ROOM, 50, "no room");
	ExpectRejected<u8>(good, GAME, MISSION, 0, "no mission");
	ExpectRejected<u8>(good, GAME, MISSION, 24, "no mission");
	ExpectRejected<s16>(good, GAME, DANTE + 0x143c, 0, "no health at all");
	ExpectRejected<s16>(good, GAME, DANTE + 0x143c, 5001, "too much of it");
	GuestMemory dead = good;
	dead.Put<s16>(DANTE + 0x10a6, 0);
	ExpectRejected<s16>(dead, GAME, DANTE + 0x143c, 0, "no health at all");
	ExpectRejected<s16>(good, GAME, DANTE + 0x10a6, 2001, "more than the most");
	ExpectRejected<u8>(good, GAME, 0x754615, 11, "too many runes");
	ExpectRejected<s16>(good, GAME, DANTE + 0x1442, 721, "more than the runes hold");
	ExpectRejected<s16>(good, GAME, DANTE + 0x1442, -1, "less than none");
	ExpectRejected<s32>(good, GAME, 0x754624, -1, "no orbs");
	ExpectRejected<s32>(good, GAME, 0x754624, 1000000000, "too many orbs");
	ExpectRejected<u8>(good, GAME, DANTE + 0x1440, 5, "no arm");
	ExpectRejected<u8>(good, GAME, DANTE + 0x14a0, 6, "no gun");
}

TEST(DevilMayCry, StaysInTheGamesMenu)
{
	GuestMemory mem = Playing();
	mem.Put<u32>(FLAGS, 0x80840000);
	mem.Put<u32>(HOLDS, 0xfff80080);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[InMenu], 1);
	mem.Put<u32>(0x5af700, 0x80);
	ExpectInvalid(mem, GAME, "a menu in a moment without gauges");
	mem.Put<u32>(0x5af700, 0);
	mem.Put<u32>(FLAGS, 0x80840100);
	ExpectInvalid(mem, GAME, "he saves");
	mem.Put<u32>(FLAGS, 0x80040100);
	mem.Put<u32>(HOLDS, 0);
	EXPECT_EQ(mem.Read(GAME)[Valid], 1);
}

namespace
{
	constexpr struct
	{
		u32 at, hidden, shown;
		Item item;
	} WORDS[] = {
		{0x535580, 1500, 8, Item::Health}, {0x535588, 1500, 24, Item::Health}, {0x535590, 1500, 0, Item::Health},
		{0x5355e8, 1500, 622, Item::Money}, {0x535688, 1500, 420, Item::Style}, {0x4fbaa4, 0x44bb8000, 0x42c80000, Item::Clock},
		{0x535560, 200, 0, Item::Foe}, {0x535568, 200, 24, Item::Foe}, {0x535570, 36, 0, Item::Foe},
		{0x535574, 38, 24, Item::Foe}, {0x535578, 36, 154, Item::Foe}, {0x53557c, 38, 34, Item::Foe},
	};

	/// Where the pictures of the runes begin, from the left.
	constexpr u32 RUNES[] = {112, 112, 147, 182, 217, 0, 35, 70, 105, 140, 175, 210, 0, 35, 70, 105, 140, 175, 210, 0};
	constexpr u32 RuneAt(u32 i) { return 0x5352a4 + 20 * i + 12; }

	GuestMemory WithDisplay()
	{
		GuestMemory mem = Playing();
		for (const auto& word : WORDS)
			mem.Put(word.at, word.shown);
		for (u32 i = 0; i < std::size(RUNES); i++)
			mem.Put<u32>(RuneAt(i), RUNES[i] + 35);
		return mem;
	}

	u32 WordAt(const std::vector<u8>& memory, u32 at) { return *reinterpret_cast<const u32*>(&memory[at]); }
} // namespace

TEST(DevilMayCry, TakesItsGaugesOffTheScreen)
{
	ExpectTheReaderDoesNotNotice(GAME, WithDisplay().Bytes());
	for (const auto& one : WORDS)
	{
		std::vector<u8> memory = WithDisplay().Bytes();
		OwnDisplay display;
		ASSERT_TRUE(display.Update(GAME, memory, Bit(one.item) | (one.item == Item::Health ? Bit(Item::Magic) : 0), false));
		for (const auto& word : WORDS)
			EXPECT_EQ(WordAt(memory, word.at), word.item == one.item ? word.hidden : word.shown) << std::hex << word.at;
		for (u32 i = 0; i < std::size(RUNES); i++)
			EXPECT_EQ(WordAt(memory, RuneAt(i)), RUNES[i] + (one.item == Item::Health ? 0 : 35)) << i;
	}
	// The bar and the runes hang together.
	std::vector<u8> memory = WithDisplay().Bytes();
	OwnDisplay display;
	EXPECT_FALSE(display.Update(GAME, memory, Bit(Item::Health), false));

	GuestMemory other = WithDisplay();
	other.Put<u32>(0x5355e8, 600);
	EXPECT_FALSE(display.Update(GAME, other.Bytes(), ~0u, false)) << "a program with other places";
	EXPECT_EQ(WordAt(other.Bytes(), 0x535580), 8u);

	// A state that was saved with them off.
	other = WithDisplay();
	for (const auto& word : WORDS)
		other.Put(word.at, word.hidden);
	for (u32 i = 0; i < std::size(RUNES); i++)
		other.Put<u32>(RuneAt(i), RUNES[i]);
	OwnDisplay loaded = AfterLoading();
	EXPECT_TRUE(loaded.Update(GAME, other.Bytes(), 0, false));
	EXPECT_EQ(other.Bytes(), WithDisplay().Bytes());
}

namespace
{
	/// What the panel gets from the disc for the ninth mission in the garden, with tables made up here.
	class Files
	{
	public:
		static constexpr u32 TABLES = 2806, COCKPIT = 1053475, FOE_COCKPIT = 1066295, CARD = 1071982 + 114 * 25, MAPS = 1108246;
		static constexpr s32 SCENE = 25 | GARDEN << DANTE_STAGE_SHIFT | 10 << DANTE_MISSION_SHIFT;

		Files()
		{
			PutMap(m_mem);
			m_mem.Put(RoomsAt(10), std::array<u16, 4>{3, 0x200, 0x204, 0x500});
			m_mem.Put(RoomsAt(9), std::array<u16, 5>{4, 0x204, 0x201, 0x501, 0x23f});
			m_mem.Put(RoomsAt(1), std::array<u16, 3>{2, 0x202, 0x104});
			m_mem.Put(RoomsAt(11), std::array<u16, 2>{1, 0x203});
			for (const u32 room : {0, 1, 2, 3})
				PutPiece(m_mem, PieceAt(GARDEN, room, room), room, {0, 0, 10, 10});
			PutPiece(m_mem, PieceAt(GARDEN, 1, 13), 3, {0, 0, 10, 10}); // where the room 0x3f would be if there were as many
			PutPiece(m_mem, PieceAt(SHIP, 3, 0), 5, {1, 2, 3, 4});
			PutPiece(m_mem, PieceAt(SHIP, 3, 1), 5, {1, 2, 3, 4});
			PutDoor(m_mem, DoorAt(GARDEN, 0), 1, 30, 40, 0, 0, 0, 0x204, 0x20a, 5);
			PutDoor(m_mem, DoorAt(GARDEN, 1), 1, 30, 40, 0, 0, 0, 0x201, 0x20a, 5);
			PutDoor(m_mem, DoorAt(GARDEN, 2), -2, 50, 60, 90, 2, 3, 0x20a, 0x200, 33);
			PutDoor(m_mem, DoorAt(GARDEN, 3), 15, 0, 0, 0, 0, 0, 0, 0, 0);
			PutDoor(m_mem, DoorAt(GARDEN, 4), 1, 30, 40, 0, 0, 0, 0x204, 0x20a, 5);
		}

		GuestMemory& Program() { return m_mem; }

		/// The other files hold only what is looked at. All have the length and the checksum of the real ones.
		Disc Make()
		{
			Disc disc;
			auto& tables = disc.Add(TABLES, 101376);
			std::copy_n(m_mem.Bytes().begin() + 0x535580, 101008, tables.begin());
			ForceChecksum(std::span(tables).first(101008), 0x2aca6ca5);

			auto& cockpit = disc.Add(COCKPIT, 202752);
			for (u32 i = 0; i < 3; i++)
				std::fill_n(cockpit.begin() + 0xe0 + i * 0x10000, 0x10000, 0x21 + i);
			for (u32 palette = 0; palette < 4; palette++)
			{
				for (u32 i = 0; i < 256; i++)
					Put<u32>(cockpit, 0x301e0 + palette * 0x480 + i * 4, 0x80000000 | palette << 8 | i);
			}
			ForceChecksum(std::span(cockpit).first(201568), 0x8f9d0250);

			auto& foe = disc.Add(FOE_COCKPIT, 67584);
			std::fill_n(foe.begin() + 0xe0, 0x10000, 0x25);
			Put<u32>(foe, 0x101e0 + 0x25 * 4, 0x80000000 | 9);
			ForceChecksum(std::span(foe).first(67040), 0x9537ef30);

			auto& card = disc.Add(CARD, 231424);
			PutPicture(card, 0, 512, 448, 5, 7);
			ForceChecksum(std::span(card).first(0x38440), 0x290cd932);

			auto& maps = disc.Add(MAPS, 362496);
			Put<u32>(maps, 0, 5);
			for (u32 i = 0; i < 5; i++)
			{
				Put<u32>(maps, 4 + i * 4, 0x80 + i * 0x1000);
				PutPicture(maps, 0x80 + i * 0x1000, 16, 8 + i, 4, i);
			}
			ForceChecksum(std::span(maps).first(362096), 0x01e6811c);
			return disc;
		}

		template <typename T>
		static void Put(std::vector<u8>& data, u32 at, T value)
		{
			std::memcpy(&data[at], &value, sizeof(value));
		}

		/// A picture of one colour, which is the first one of its palette.
		static void PutPicture(std::vector<u8>& data, u32 at, u16 width, u16 height, u8 type, u8 colour)
		{
			const u32 pixels = type == 5 ? width * height : width * height / 2;
			Put<u32>(data, at, 0x324d4954);
			Put<u32>(data, at + 0x18, pixels);
			Put<u16>(data, at + 0x1c, 0x30);
			Put<u8>(data, at + 0x23, type);
			Put(data, at + 0x24, width);
			Put(data, at + 0x26, height);
			Put<u32>(data, at + 0x40 + pixels, 0x80000000 | colour);
		}

	private:
		GuestMemory m_mem;
	};

	Collector FromDisc(Disc disc, s32 scene, size_t limit = SIZE_MAX)
	{
		Collector out{.limit = limit};
		PublishDisc(GAME, disc.Reader(), out.Sink(), scene);
		return out;
	}

	std::vector<float> RowOf(const Collector& out, std::string_view name, u32 row)
	{
		const auto p = std::ranges::find(out.pictures, name, &Picture::name);
		if (p == out.pictures.end() || row >= u32(p->height))
			return {};
		std::vector<float> values;
		for (int i = 0; i < p->width; i += 2)
		{
			const u32* const at = &p->pixels[row * p->width + i];
			values.push_back(std::bit_cast<float>(at[0] << 16 | (at[1] & 0xffff)));
		}
		return values;
	}
} // namespace

TEST(DevilMayCry, HasThePicturesOfTheMission)
{
	const Collector out = FromDisc(Files().Make(), Files::SCENE);
	std::string names;
	for (const Picture& p : out.pictures)
		names += p.name + " ";
	ASSERT_EQ(names, "bar runes orbs words foe card title0 title1 title2 map0 map1 rooms doors ");
	for (const auto& [n, index, palette] : {std::tuple<u32, u32, u32>{0, 0x21, 0}, {1, 0x21, 1}, {2, 0x22, 2}, {3, 0x23, 3}})
	{
		ASSERT_EQ(out.pictures[n].width, 256);
		ASSERT_EQ(out.pictures[n].height, 256);
		EXPECT_EQ(out.pictures[n].pixels[1000], 0xff000000 | index << 16 | palette << 8);
	}
	EXPECT_EQ(out.pictures[4].pixels[1000], 0xff090000);
	EXPECT_EQ(out.pictures[5].width, 512);
	EXPECT_EQ(out.pictures[5].height, 448);
	EXPECT_EQ(out.pictures[5].pixels[0], 0xff070000);
	EXPECT_EQ(out.pictures[10].height, 12);
	EXPECT_EQ(out.pictures[10].pixels[0], 0xff040000);
}

TEST(DevilMayCry, HasTheRoomsAndTheDoorsOfTheMissionOnTheMap)
{
	using Row = std::vector<float>;
	const Collector out = FromDisc(Files().Make(), Files::SCENE);
	// First where the mission leads, then its other rooms, then the older ones. Two of them are of the part with the ship.
	EXPECT_EQ(RowOf(out, "rooms", 0), (Row{0x200, -3, 2, 0, 0, 0, 10, 10, 0, 0, 50, 50}));
	EXPECT_EQ(RowOf(out, "rooms", 1), (Row{0x204, 0, 1, 1, 10, 20, 110, 60, 1000, 400, 1500, 600}));
	EXPECT_EQ(RowOf(out, "rooms", 2), (Row{0x204, 1, 1, 2, 0, 0, 100, 40, 1000, 400, 1500, 600}));
	EXPECT_EQ(RowOf(out, "rooms", 3), (Row{0x500, 0, 1, 5, 1, 2, 3, 4, 0, 0, 10, 10}));
	EXPECT_EQ(RowOf(out, "rooms", 4), (Row{0x201, -2, 0, 1, 0, 0, 10, 10, 0, 0, 50, 50}));
	EXPECT_EQ(RowOf(out, "rooms", 5), (Row{0x202, -1, 0, 2, 0, 0, 10, 10, 0, 0, 50, 50}));
	EXPECT_EQ(RowOf(out, "rooms", 6), Row());

	EXPECT_EQ(RowOf(out, "doors", 0), (Row{1, 30, 40, 6.25f, 0, 0, 5}));
	const Row second = RowOf(out, "doors", 1);
	ASSERT_EQ(second.size(), 7u);
	EXPECT_EQ(second[0], -2);
	EXPECT_NEAR(second[3], 0, .001);
	EXPECT_NEAR(second[4], -18.75f, .001);
	EXPECT_EQ(second[5], 3);
	EXPECT_EQ(second[6], 33);
	EXPECT_EQ(RowOf(out, "doors", 2), Row()) << "the list ends";
}

TEST(DevilMayCry, ARoomOfTheGardenHasTwoOutlines)
{
	GuestMemory mem = Playing();
	const auto other = [&] { return (mem.Read(GAME)[Scene] >> DANTE_STAGE_SHIFT & 0xff) == s32(GARDEN | DANTE_OTHER_OUTLINE); };
	EXPECT_FALSE(other());
	mem.Put<u32>(STORY, 0);
	EXPECT_TRUE(other());
	mem.Put<u32>(STAGE, SHIP);
	mem.Put<u32>(ROOM, 7);
	EXPECT_TRUE(other());
	mem.Put<u32>(ROOM, 1);
	EXPECT_EQ(mem.Read(GAME)[Scene] >> DANTE_STAGE_SHIFT & 0xff, SHIP);
	mem = Playing();
	mem.Put<u32>(STORY + 4, 0x80000);
	EXPECT_TRUE(other());
	mem.Put<u32>(STORY + 4, 0x82000);
	EXPECT_FALSE(other());

	const Collector out = FromDisc(Files().Make(), Files::SCENE | DANTE_OTHER_OUTLINE << DANTE_STAGE_SHIFT);
	EXPECT_EQ(RowOf(out, "rooms", 0), (std::vector<float>{0x200, -3, 2, 0, 49, 0, 59, 10, 0, 0, 50, 50}));
	EXPECT_EQ(RowOf(out, "rooms", 1)[4], 10) << "only that room";
	EXPECT_EQ(RowOf(out, "rooms", 3)[4], 1) << "the first room of the ship's part is another one";
}

TEST(DevilMayCry, EachPartOfTheGameHasItsOwnRooms)
{
	const auto rooms = [](u32 stage, std::vector<u16> list) {
		Files files;
		list.insert(list.begin(), list.size());
		std::copy_n(reinterpret_cast<const u8*>(list.data()), list.size() * 2, files.Program().Bytes().begin() + RoomsAt(10));
		for (u32 room = 0; room < 50; room++)
			PutPiece(files.Program(), PieceAt(stage, 0, room), 0, {0, 0, 10, 10});
		Disc disc = files.Make();
		// The other parts have their maps in other files.
		constexpr std::array<std::array<u32, 3>, 6> maps = {{{}, {1107856, 434560, 0xb698a65b}, {}, {1108069, 361312, 0x23beb2c3}, {1108423, 197600, 0x5550e731}, {}}};
		if (maps[stage][0])
		{
			auto& data = disc.Add(maps[stage][0], (maps[stage][1] + 2047) / 2048 * 2048);
			ForceChecksum(std::span(data).first(maps[stage][1]), maps[stage][2]);
		}
		const Collector out = FromDisc(disc, 25 | stage << DANTE_STAGE_SHIFT | 10 << DANTE_MISSION_SHIFT);
		std::vector<u16> found;
		for (u32 i = 0; !RowOf(out, "rooms", i).empty(); i++)
		{
			const u16 room = RowOf(out, "rooms", i)[0];
			if (RowOf(out, "rooms", i)[2] != 0 && (found.empty() || found.back() != room))
				found.push_back(room);
		}
		return found;
	};
	using Rooms = std::vector<u16>;
	EXPECT_EQ(rooms(1, {0x100, 0x131, 0x204, 0x132}), (Rooms{0x100, 0x131}));
	EXPECT_EQ(rooms(3, {0x301, 0x31e, 0x327, 0x32a, 0x32c, 0x302, 0x401}), (Rooms{0x301, 0x302}));
	EXPECT_EQ(rooms(4, {0x401, 0x404, 0x40d, 0x402, 0x301}), (Rooms{0x401, 0x402}));
	EXPECT_EQ(rooms(5, {0x500, 0x501, 0x506, 0x507, 0x508, 0x509, 0x50a, 0x50b, 0x505, 0x201}), (Rooms{0x501, 0x505}));
}

TEST(DevilMayCry, TheMapOfTheShipHasNoDoorsOfTheGarden)
{
	Files files;
	files.Program().Put(RoomsAt(10), std::array<u16, 5>{4, 0x501, 0x500, 0x507, 0x207});
	PutDoor(files.Program(), DoorAt(SHIP, 0), 0, 1, 2, 0, 0, 0, 0x501, 0x500, 0);
	PutDoor(files.Program(), DoorAt(SHIP, 1), 0, 3, 4, 0, 0, 0, 0x507, 0x501, 0);
	PutDoor(files.Program(), DoorAt(SHIP, 2), 0, 5, 6, 0, 0, 0, 0x501, 0x502, 0);
	PutDoor(files.Program(), DoorAt(SHIP, 3), 15, 0, 0, 0, 0, 0, 0, 0, 0);
	const Collector out = FromDisc(files.Make(), 25 | SHIP << DANTE_STAGE_SHIFT | 10 << DANTE_MISSION_SHIFT);
	ASSERT_EQ(RowOf(out, "doors", 0).size(), 7u);
	EXPECT_EQ(RowOf(out, "doors", 0)[1], 5);
	EXPECT_TRUE(RowOf(out, "doors", 1).empty());
}

TEST(DevilMayCry, HasNothingFromAnotherDisc)
{
	const Disc good = Files().Make();
	const auto count = [&](u32 sector, u32 at) {
		Disc disc = good;
		disc.At(sector)[at] ^= 1;
		return FromDisc(disc, Files::SCENE).pictures.size();
	};
	EXPECT_EQ(count(Files::COCKPIT, 5), 0u);
	EXPECT_EQ(count(Files::FOE_COCKPIT, 5), 4u);
	EXPECT_EQ(count(Files::CARD, 0x100), 5u);
	EXPECT_EQ(count(Files::MAPS, 0x100), 6u);
	EXPECT_EQ(count(Files::TABLES, 5), 11u);
	for (size_t i = 1; i < 13; i++)
		EXPECT_EQ(FromDisc(good, Files::SCENE, i).pictures.size(), i) << "it ends when nobody wants more";

	// Numbers that no mission has.
	for (const s32 scene : {15 | 2 << 8 | 10 << 16, 55 | 2 << 8 | 10 << 16, 25 | 10 << 16, 25 | 6 << 8 | 10 << 16, 25 | 2 << 8, 25 | 2 << 8 | 26 << 16, -1})
		EXPECT_TRUE(FromDisc(good, scene).pictures.empty()) << std::hex << scene;

	// Pictures that are none.
	for (const auto& [at, value] : std::initializer_list<std::pair<u32, u32>>{{0x80, 0}, {0x80 + 0x18, 0x7fffffff}, {0x80 + 0x24, 2000}, {4, 0x7fffffff},
			 {4, 362096 - 8}, {4, 362096 - 0x50}})
	{
		Disc disc = good;
		auto& maps = disc.At(Files::MAPS);
		// The last one is a picture whose header goes beyond the end.
		Files::PutPicture(maps, 362096 - 0x50, 0, 0, 4, 0);
		Files::Put<u16>(maps, 362096 - 0x50 + 0x1c, 0xffff);
		Files::Put(maps, at, value);
		ForceChecksum(std::span(maps).first(362096), 0x01e6811c);
		EXPECT_EQ(FromDisc(disc, Files::SCENE).pictures.size(), 6u) << std::hex << at << " " << value;
	}
	Disc disc = good;
	auto& maps = disc.At(Files::MAPS);
	Files::Put<u32>(maps, 0, 1000);
	for (u32 i = 0; i < 30; i++)
		Files::Put<u32>(maps, 4 + i * 4, 0x1000);
	Files::PutPicture(maps, 0x1000, 16, 8, 4, 1);
	ForceChecksum(std::span(maps).first(362096), 0x01e6811c);
	EXPECT_EQ(FromDisc(disc, Files::SCENE).pictures.size(), 6u + 16 + 2);
}
