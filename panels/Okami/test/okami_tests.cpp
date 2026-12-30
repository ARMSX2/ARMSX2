// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "panels/Okami/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <bit>
#include <functional>
#include <set>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::Okami;
	constexpr u32 ROOM = 0x67e738, ROOM_BEFORE = 0x67e740, PLAYER_POINTER = 0x67e7a8, CORE_POINTER = 0x67e4f4, COCKPIT_POINTER = 0x408318;
	constexpr u32 BUSY_1 = 0x67e78c, BUSY_2 = 0x67e790, BUSY_3 = 0x67e794, SAVE_POINTER = 0x4aced0, SAVE = 0x4acee0, STATUS = 0x683270;
	constexpr u32 MENUS_POINTER = 0x410d14, PART_POINTER = 0x549630, SEEN_POINTER = 0x539818, BRUSH = 0x4f22a8;
	constexpr u32 CORE = 0xb56b80, WOLF = 0x1200000, MENUS = 0x1210000, PART = 0x1220000, SEEN = 0x1230000;
	constexpr u32 DUNGEONS = 0x47eff0, LAIRS = 0x47f030, PLACES = 0x47f1a8, INNER_ROOMS = 0x47f590, VISITS = 0x416a20, VISITED = 0x539900;
	constexpr u32 MARK_TABLE = 0x471b78, WARPS = 0x412538, GOAL_TABLE = 0x40be30, NO_EVENT = 0xffffffff;
	constexpr u32 GOALS_OF_CORE = CORE + 0x788a0, MOVED = CORE + 0x78a90, PLACES_OF_CORE = CORE + 0x78cd0;

	constexpr u32 VILLAGE = 0x102, FIELD = 0xf02, RUINS = 0x104, RUINS_LAIR = 0x106, HOUSE = 0x10a, DOJO = 0x10c;

	void Happen(GuestMemory& mem, u32 event, bool happened = true)
	{
		const u32 at = SAVE + 0x35c + (event >> 16) * 32 + (event & 0xffff) / 32 * 4, bit = 0x80000000u >> (event & 31);
		u32 word;
		std::memcpy(&word, &mem.Bytes()[at], 4);
		mem.Put<u32>(at, happened ? word | bit : word & ~bit);
	}

	void MarkOn(GuestMemory& mem, u32 mark, u32 on)
	{
		u32 word;
		std::memcpy(&word, &mem.Bytes()[SAVE + 0xe44], 4);
		mem.Put<u32>(SAVE + 0xe44, on ? word | 0x80000000u >> mark : word & ~(0x80000000u >> mark));
	}

	/// The wolf in the village, a part of whose map is a place of its own.
	GuestMemory Playing()
	{
		GuestMemory mem;
		mem.Put<u16>(ROOM, VILLAGE);
		mem.Put<u16>(ROOM_BEFORE, FIELD);
		mem.Put<u32>(PLAYER_POINTER, WOLF);
		mem.Put<u32>(CORE_POINTER, CORE);
		mem.Put<u32>(COCKPIT_POINTER, 0x4abb90);
		mem.Put<u32>(SAVE_POINTER, SAVE);
		mem.Put<u32>(MENUS_POINTER, MENUS);
		mem.Put(MENUS + 0x40, 1200.4f);
		mem.Put(MENUS + 0x44, 30.0f);
		mem.Put(MENUS + 0x48, -2499.6f);
		mem.Put(WOLF + 0xa4, -1.5707964f);

		mem.Put<s32>(SAVE + 8, 40000);
		mem.Put<s32>(SAVE + 0xc, 0x3c00 * 4);
		mem.Put<s32>(SAVE + 0x10, 123456);
		mem.Put<s16>(SAVE + 0x60 + 0xcc * 2, 27);
		mem.Put<s16>(SAVE + 0x60 + 0x1f * 2, 413);
		mem.Put<u8>(SAVE + 0x2e8, 0x9d);
		mem.Put<u8>(SAVE + 0x2e9, 0x0b);
		mem.Put<s16>(STATUS, 700);
		mem.Put<s16>(STATUS + 2, 1800);
		mem.Put<s16>(STATUS + 4, 150);
		mem.Put<s16>(STATUS + 6, 400);
		mem.Put<s16>(STATUS + 0xa, 85);
		mem.Put<u8>(STATUS + 0x18, 0x20);
		mem.Put<u8>(STATUS + 0x19, 1);
		mem.Put<u32>(0x4991f0 + 0x20 * 4, 0x620);
		mem.Put<u32>(0x4992b0 + 1 * 4, 0x635);
		mem.Put<u64>(BRUSH, u64(1) << 12 | u64(1) << 4 | u64(1) << 1);

		// The dungeons with the number of floors and the first of them, and a room of one that has a number of its own.
		mem.Put<u16>(DUNGEONS, RUINS);
		mem.Put<s8>(DUNGEONS + 2, 4);
		mem.Put<s8>(DUNGEONS + 3, 1);
		mem.Put<u16>(DUNGEONS + 4, RUINS_LAIR);
		mem.Put<u16>(DUNGEONS + 8, 0x110);
		mem.Put<s8>(DUNGEONS + 11, -1);
		mem.Put<u16>(DUNGEONS + 12, 0x20d);
		mem.Put<u16>(DUNGEONS + 16, 0x208);
		mem.Put<s8>(DUNGEONS + 19, -1);
		mem.Put<u16>(LAIRS, RUINS_LAIR);
		mem.Put<u16>(LAIRS + 2, RUINS);
		mem.Put<u16>(LAIRS + 8, 0x20d);
		mem.Put<u16>(LAIRS + 10, 0x208);
		mem.Put<u16>(PLACES, 0x20c);
		mem.Put<u16>(PLACES + 2, 0x201);
		mem.Put<u16>(INNER_ROOMS, HOUSE);
		mem.Put<u16>(INNER_ROOMS + 2, 0x20c);
		mem.Put<u16>(PLACES + 10, 0x310);
		mem.Put<u16>(PLACES + 12, 0xf12);
		mem.Put<u16>(INNER_ROOMS + 4, 0x310);

		// Rooms that the wolf has been to.
		for (u32 i = 0; i < 3; i++)
		{
			mem.Put<u16>(VISITS + i * 0x1c, std::array<u16, 3>{VILLAGE, RUINS, FIELD}[i]);
			mem.Put<s16>(VISITS + i * 0x1c + 2, static_cast<s16>(i));
			mem.Put<u32>(VISITED + i * 0xe4 + 0x98, 1);
		}
		for (u32 i = 0; i < 34; i++)
		{
			mem.Put<u32>(MARK_TABLE + i * 12, 31);
			mem.Put<u32>(MARK_TABLE + i * 12 + 4, NO_EVENT);
			mem.Put<u32>(MARK_TABLE + i * 12 + 8, NO_EVENT);
		}
		mem.Put<u16>(GOAL_TABLE + 2, 0xffff);
		// What lies where an event with the number NO_EVENT would be.
		mem.Put<u32>(SAVE + 0x35c + 0xffff * 32 + 0x7ff * 4, ~0u);
		return mem;
	}

	/// The place of a goal in the file with what is needed everywhere.
	void PutGoal(GuestMemory& mem, u32 number, u16 room, s16 x, s16 z)
	{
		const u32 at = GOALS_OF_CORE + 0x10 + number * 16;
		mem.Put<u32>(GOALS_OF_CORE + 4, 30);
		mem.Put<u16>(at, room);
		mem.Put<s16>(at + 2, x);
		mem.Put<s16>(at + 6, z);
	}

	void PutPlace(GuestMemory& mem, u32 number, u16 room, u8 kind, float x, float y, float z, u8 warp = 0)
	{
		const u32 at = PLACES_OF_CORE + 0x10 + number * 0x14;
		mem.Put<u32>(PLACES_OF_CORE + 4, number + 1);
		mem.Put<u16>(at, room);
		mem.Put<u8>(at + 2, kind);
		mem.Put<u8>(at + 3, warp);
		mem.Put(at + 8, x);
		mem.Put(at + 12, y);
		mem.Put(at + 16, z);
	}

	struct Mark
	{
		u32 kind;
		s32 x, z;
		bool operator==(const Mark&) const = default;
	};
	void PrintTo(const Mark& mark, std::ostream* out) { *out << mark.kind << " at " << mark.x << "," << mark.z; }

	std::vector<Mark> MarksOf(const Frame& f)
	{
		std::vector<Mark> marks;
		for (s32 i = 0; i < f[Nearby]; i++)
		{
			const s32 bits = f[Points + i];
			marks.push_back({static_cast<u32>(bits) >> 28, bits << 4 >> 18, bits << 18 >> 18});
		}
		return marks;
	}

	/// The wolf is in this part of the room.
	void PutPart(GuestMemory& mem, s16 floor, u16 number)
	{
		mem.Put<u32>(PART_POINTER, PART);
		mem.Put<s16>(PART + 0x5c, floor);
		mem.Put<u16>(PART + 0x5e, number);
	}

	/// The scene of a room as if the wolf had just come in.
	s32 SceneOf(u16 room, std::function<void(GuestMemory&)> change = {})
	{
		GuestMemory mem = Playing();
		mem.Put<u16>(ROOM, room);
		if (change)
			change(mem);
		return mem.Read(GAME)[Scene];
	}
} // namespace

// ---- Values ----

TEST(Okami, ReadsItsValues)
{
	const Frame f = Playing().Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Health], 700);
	EXPECT_EQ(f[Capacity], 1800);
	EXPECT_EQ(f[Magic], 40000);
	EXPECT_EQ(f[MagicCap], 4 * OKAMI_INK_POT);
	EXPECT_EQ(f[Stamina], 150);
	EXPECT_EQ(f[StaminaCap], 2 * OKAMI_POUCH);
	EXPECT_EQ(f[Money], 123456);
	EXPECT_EQ(f[Experience], 85);
	EXPECT_EQ(f[Orbs], 27);
	EXPECT_EQ(f[OrbsCap], 99);
	EXPECT_EQ(f[Special], 413);
	EXPECT_EQ(f[Held], 1);
	EXPECT_EQ(f[Equipped], 11);
	EXPECT_EQ(f[Weapons], 0x0b9d);
}

TEST(Okami, HasTheInstrumentsInTheOrderOfTheMenu)
{
	GuestMemory mem = Playing();
	for (const auto& [model, number] : {std::pair{0u, 1}, {4u, 5}, {5u, 11}, {9u, 15}, {10u, 6}, {14u, 10}, {15u, 0}})
	{
		mem.Put<u32>(0x4991f0 + 0x20 * 4, 0x620 + model);
		mem.Put<u32>(0x4992b0 + 1 * 4, 0x630 + model);
		EXPECT_EQ(mem.Read(GAME)[Held], number) << model;
		EXPECT_EQ(mem.Read(GAME)[Equipped], number) << model;
	}
}

TEST(Okami, KnowsTheTechniquesInTheOrderOfTheMenu)
{
	GuestMemory mem = Playing();
	// Sunrise, power slash and bloom.
	EXPECT_EQ(mem.Read(GAME)[Powers], 1 << 4 | 1 << 6 | 1 << 8);
	mem.Put<u64>(BRUSH, ~u64(0));
	EXPECT_EQ(mem.Read(GAME)[Powers], (1 << OKAMI_TECHNIQUES) - 1);
	std::set<s32> seen;
	for (u32 bit = 0; bit < 64; bit++)
	{
		mem.Put<u64>(BRUSH, u64(1) << bit);
		if (const s32 powers = mem.Read(GAME)[Powers])
			EXPECT_TRUE(std::has_single_bit(static_cast<u32>(powers)) && seen.insert(powers).second) << bit;
	}
	EXPECT_EQ(seen.size(), OKAMI_TECHNIQUES);
	// The sun can be lost again.
	mem.Put<u64>(BRUSH, ~u64(0));
	Happen(mem, 2);
	EXPECT_EQ(mem.Read(GAME)[Powers], ((1 << OKAMI_TECHNIQUES) - 1) & ~(1 << 4));
}

TEST(Okami, IsAwayWhenTheGameShowsNoGauges)
{
	const GuestMemory good = Playing();
	for (const u32 bit : {0x10000000u, 0x4000u, 0x20000000u, 0x40u, 0x40000000u, 0x200000u, 0x2000u, 0x02000000u, 0x1000u, 0x20000u, 0x8000u, 0x200u})
		ExpectRejected<u32>(good, GAME, BUSY_1, bit, "busy");
	for (const u32 bit : {0x40000000u, 0x04000000u, 0x1000u})
		ExpectRejected<u32>(good, GAME, BUSY_2, bit, "busy");
	for (const u32 bit : {0x10u, 0x80000u})
		ExpectRejected<u32>(good, GAME, BUSY_3, bit, "busy");
	// It stays while one of the menus is open, which uses the same values.
	GuestMemory menu = good;
	menu.Put<u32>(BUSY_1, 0x08000000);
	menu.Put<u32>(BUSY_2, 0x00080000);
	EXPECT_EQ(menu.Read(GAME), good.Read(GAME));
}

TEST(Okami, RefusesWhatDoesNotHoldTogether)
{
	const GuestMemory good = Playing();
	ExpectRejected<u16>(good, GAME, ROOM, 0, "no room");
	ExpectRejected<u16>(good, GAME, ROOM, 0xc00, "the title");
	ExpectRejected<u16>(good, GAME, ROOM, 0xc02, "the title");
	for (const u32 pointer : {PLAYER_POINTER, CORE_POINTER, COCKPIT_POINTER, SAVE_POINTER})
	{
		ExpectRejected<u32>(good, GAME, pointer, 0, "no object");
		ExpectRejected<u32>(good, GAME, pointer, 0xfffffff0, "a wild pointer");
	}
	ExpectRejected<s16>(good, GAME, STATUS, -1, "life");
	ExpectRejected<s16>(good, GAME, STATUS, 1801, "life");
	ExpectRejected<s16>(good, GAME, STATUS + 2, 0, "no life to have");
	ExpectRejected<u32>(good, GAME, STATUS, 0, "no life at all");
	ExpectRejected<s16>(good, GAME, STATUS + 4, -1, "pouch");
	ExpectRejected<s16>(good, GAME, STATUS + 6, -1, "pouch");
	ExpectRejected<s32>(good, GAME, SAVE + 8, -1, "ink");
	ExpectRejected<s32>(good, GAME, SAVE + 0xc, -1, "ink");
	ExpectRejected<s32>(good, GAME, SAVE + 0xc, 0x3c00 * 21, "ink");
}

TEST(Okami, KeepsValuesWithinTheirGauges)
{
	GuestMemory mem = Playing();
	mem.Put<s32>(SAVE + 8, 0x3c00 * 5);
	mem.Put<s16>(STATUS + 4, 500);
	mem.Put<s32>(SAVE + 0x10, -5);
	mem.Put<s16>(SAVE + 0x60 + 0xcc * 2, 120);
	mem.Put<s16>(SAVE + 0x60 + 0x1f * 2, -3);
	mem.Put<u8>(STATUS + 0x18, 48); // where the table of the other place begins
	mem.Put<u32>(0x4992b0, 0x621);
	mem.Put<u8>(STATUS + 0x19, 0xff);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Magic], f[MagicCap]);
	EXPECT_EQ(f[Stamina], f[StaminaCap]);
	EXPECT_EQ(f[Money], 0);
	EXPECT_EQ(f[Orbs], 100);
	EXPECT_EQ(f[OrbsCap], 100);
	EXPECT_EQ(f[Special], 0);
	EXPECT_EQ(f[Held], 0);
	EXPECT_EQ(f[Equipped], 0);
	mem.Put<s32>(SAVE + 0x10, 0x7fffffff);
	EXPECT_EQ(mem.Read(GAME)[Money], 99999999);
	// Without solar energy there is still a page.
	mem.Put<s16>(STATUS, 0);
	EXPECT_EQ(mem.Read(GAME)[Valid], 1);
}

TEST(Okami, ListsWhatThereIsToDo)
{
	GuestMemory mem = Playing();
	const auto row = [&](u32 i, u16 text, u32 from, u32 until) {
		mem.Put<u16>(GOAL_TABLE + i * 12 + 2, text);
		mem.Put<u32>(GOAL_TABLE + i * 12 + 4, from);
		mem.Put<u32>(GOAL_TABLE + i * 12 + 8, until);
	};
	const auto listed = [&]() {
		const Frame f = mem.Read(GAME);
		return std::vector<s32>(f.begin() + Points + OKAMI_GOALS_AT, f.begin() + Points + OKAMI_GOALS_AT + f[Goals]);
	};
	EXPECT_TRUE(listed().empty());
	row(0, 0x2003, 0x10005, 0x20040);
	row(1, 0x2004, 0x10006, 0x20041);
	row(2, 0x2005, 0x10007, NO_EVENT);
	row(3, 0x2006, NO_EVENT, NO_EVENT);
	row(4, 0x205b, 0x10005, NO_EVENT); // there is no such text
	row(5, 0xffff, 0x10005, NO_EVENT);
	row(6, 0x2007, 0x10005, NO_EVENT);
	EXPECT_TRUE(listed().empty());
	Happen(mem, 0x10005);
	Happen(mem, 0x10007);
	EXPECT_EQ(listed(), (std::vector<s32>{3, 5}));
	Happen(mem, 0x20040);
	EXPECT_EQ(listed(), (std::vector<s32>{5}));
	for (u32 i = 0; i < 120; i++)
		row(i, static_cast<u16>(0x2000 + i % 80), 0x10005, NO_EVENT);
	EXPECT_EQ(listed(), (std::vector<s32>{0, 1, 2, 3, 4}));
}

// ---- The map ----

TEST(Okami, HasAMapForEachPlace)
{
	std::set<s32> scenes{0};
	for (const u16 room : {0x100, 0x101, 0x102, 0x103, 0x105, 0x109, 0x10e, 0x112, 0x122, 0x200, 0x201, 0x203, 0x204, 0x205, 0x206, 0x20a, 0x20d, 0x301,
			 0x302, 0x305, 0x306, 0x307, 0x308, 0x309, 0x30a, 0x30b, 0x30c, 0x312, 0x313, 0xf01, 0xf02, 0xf03, 0xf04, 0xf06, 0xf07, 0xf08, 0xf09, 0xf0a,
			 0xf11, 0xf12, 0xf13, 0xf20, 0xf21, 0xf50})
		EXPECT_TRUE(scenes.insert(SceneOf(room)).second) << std::hex << room;
	// The parts of a place that have a map of their own.
	for (const u16 room : {0x108, 0xf03, 0xf04, 0xf0c, 0xf50})
		EXPECT_TRUE(scenes.insert(SceneOf(room, [](GuestMemory& mem) { PutPart(mem, 0, 1); })).second) << std::hex << room;
	EXPECT_EQ(SceneOf(0x102, [](GuestMemory& mem) { PutPart(mem, 0, 1); }), 0);
	EXPECT_EQ(SceneOf(0x30e), 0);
	EXPECT_EQ(SceneOf(0x111), 0);
}

TEST(Okami, HasAMapForEachFloorOfADungeon)
{
	const auto floor = [](u16 room, s16 number, u16 part = 0) { return SceneOf(room, [=](GuestMemory& mem) { PutPart(mem, number, part); }); };
	// The first floor of the ruins is on the ground.
	const s32 ground = floor(RUINS, 1);
	EXPECT_GT(ground, 0);
	EXPECT_EQ(floor(RUINS, 2), ground + 1);
	EXPECT_EQ(floor(RUINS, 4), ground + 3);
	EXPECT_EQ(floor(RUINS, 5), 0);
	EXPECT_EQ(floor(RUINS, -3), ground);
	EXPECT_EQ(floor(RUINS_LAIR, 4), ground + 3) << "a room of the same dungeon";
	// The cave goes below the ground, and there is no floor with the number 0.
	const s32 cellar = floor(0x110, -2);
	EXPECT_EQ(floor(0x110, -1), cellar + 1);
	EXPECT_EQ(floor(0x110, 1), cellar + 2);
	// The gate of the island is a place outside and the way into the dungeon.
	EXPECT_NE(SceneOf(0x20d), floor(0x20d, 1, 0x16));
	EXPECT_EQ(floor(0x20d, 1, 0x16), floor(0x208, 1));
	EXPECT_EQ(floor(0x20d, 1, 3), 0);
}

TEST(Okami, ShowsTheMapAroundAHouse)
{
	EXPECT_EQ(SceneOf(HOUSE), SceneOf(0xf03));
	EXPECT_EQ(SceneOf(HOUSE, [](GuestMemory& mem) { Happen(mem, 0x480003); }), SceneOf(0xf04));
	EXPECT_EQ(SceneOf(0x20c), SceneOf(0x201));
	EXPECT_EQ(SceneOf(DOJO), SceneOf(FIELD));
	EXPECT_EQ(SceneOf(DOJO, [](GuestMemory& mem) { mem.Put<u16>(ROOM_BEFORE, 0xf0a); }), SceneOf(0xf0a));
	EXPECT_EQ(SceneOf(DOJO, [](GuestMemory& mem) { mem.Put<u16>(ROOM_BEFORE, VILLAGE); }), 0);
}

TEST(Okami, HasTheSeaAsTheStoryHasIt)
{
	const auto sea = [](std::initializer_list<u32> events) {
		return SceneOf(0xf0c, [&](GuestMemory& mem) {
			for (const u32 event : events)
				Happen(mem, event);
		});
	};
	const s32 first = SceneOf(0xf50);
	EXPECT_EQ(sea({}), first);
	EXPECT_EQ(sea({0x4d002d}), first + 1);
	EXPECT_EQ(sea({0x4d002d, 0x210007}), first + 2);
	EXPECT_EQ(sea({0x4d002d, 0x210007, 0x280001}), first + 1);
	for (const u16 room : {0x116, 0x117, 0x11a})
		EXPECT_EQ(SceneOf(room, [](GuestMemory& mem) { PutPart(mem, 0, 2); }), first);
	EXPECT_NE(SceneOf(0xf0c, [](GuestMemory& mem) { PutPart(mem, 0, 0); }), first) << "ashore";
	EXPECT_EQ(SceneOf(0xf13, [](GuestMemory& mem) { Happen(mem, 0x4f0005); }), SceneOf(0xf13) + 1);
}

TEST(Okami, NamesThePlace)
{
	GuestMemory mem = Playing();
	EXPECT_EQ(mem.Read(GAME)[Chapter], 2);
	mem.Put<u16>(ROOM, 0x122);
	EXPECT_EQ(mem.Read(GAME)[Chapter], 1);
	mem.Put<u16>(ROOM, RUINS_LAIR); // which has no name of its own
	EXPECT_EQ(mem.Read(GAME)[Chapter], 0x11);
	mem.Put<u16>(ROOM, HOUSE); // which is on the map of another place
	EXPECT_EQ(mem.Read(GAME)[Chapter], 13);
	mem.Put<u16>(ROOM, 0x30e);
	EXPECT_EQ(mem.Read(GAME)[Chapter], 0);
}

TEST(Okami, FindsTheWolfOnTheMap)
{
	GuestMemory mem = Playing();
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[East], 1200);
	EXPECT_EQ(f[North], 2500);
	EXPECT_EQ(f[Facing], 270);
	EXPECT_EQ(f[Indoors], 0);
	mem.Put(WOLF + 0xa4, 1.5707964f);
	EXPECT_EQ(mem.Read(GAME)[Facing], 90);
	mem.Put(WOLF + 0xa4, 3.1425f);
	EXPECT_EQ(mem.Read(GAME)[Facing], 0);
	for (const u32 at : {MENUS + 0x40, MENUS + 0x48, WOLF + 0xa4})
	{
		for (const float wild : {NOT_A_NUMBER, std::numeric_limits<float>::infinity()})
		{
			GuestMemory bad = mem;
			bad.Put(at, wild);
			f = bad.Read(GAME);
			EXPECT_EQ(f[Valid], 1);
			EXPECT_EQ(f[Indoors], 1);
			EXPECT_EQ(f[East], 0);
		}
	}
	mem.Put(MENUS + 0x40, 2e5f);
	EXPECT_EQ(mem.Read(GAME)[Indoors], 1);
	mem.Put<u32>(MENUS_POINTER, 0);
	EXPECT_EQ(mem.Read(GAME)[Indoors], 1);
}

TEST(Okami, IsAtTheDoorOfAHouse)
{
	GuestMemory mem = Playing();
	mem.Put<u16>(ROOM, HOUSE);
	const auto number = [&](u32 at, float value) {
		const u32 bits = std::bit_cast<u32>(value);
		mem.Put<u32>(at, 0x3c010000 | bits >> 16);
		mem.Put<u32>(at + 4, bits & 0xffff ? 0x34210000 | (bits & 0xffff) : 0x4481f800);
	};
	number(0x24f7c4, -2522);
	number(0x24f7e0, 3400);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[East], -2522);
	EXPECT_EQ(f[North], -3400);
	EXPECT_EQ(f[Facing], 180);
	mem.Put<u32>(0x24f7c4, 0x2402c51d);
	EXPECT_EQ(mem.Read(GAME)[East], 0) << "another program";
	// The dojo has more than one door.
	mem.Put<u16>(ROOM, DOJO);
	number(0x24f70c, -970);
	number(0x24f748, -2560); // for which one instruction is enough
	EXPECT_EQ(mem.Read(GAME)[East], -970);
	mem.Put<u16>(ROOM_BEFORE, 0xf0a);
	EXPECT_EQ(mem.Read(GAME)[East], -2560);
	// Others have their place among the program's data.
	mem.Put<u16>(ROOM, 0x310);
	mem.Put(0x553cb0, 900.0f);
	mem.Put(0x553cb8, -5100.0f);
	f = mem.Read(GAME);
	EXPECT_EQ(f[East], 900);
	EXPECT_EQ(f[North], 5100);
}

TEST(Okami, HasNoPlaceForTheWolfInACave)
{
	for (const u16 room : {0x200, 0xf07, 0xf08, 0xf11, 0xf12})
	{
		GuestMemory mem = Playing();
		mem.Put<u16>(ROOM, room);
		EXPECT_EQ(mem.Read(GAME)[Indoors], 0);
		PutPart(mem, 0, 0);
		EXPECT_EQ(mem.Read(GAME)[Indoors], 1) << std::hex << room;
	}
	GuestMemory mem = Playing();
	PutPart(mem, 0, 0);
	EXPECT_EQ(mem.Read(GAME)[Indoors], 0) << "the village has none";
	mem.Put<u16>(ROOM, 0x203);
	mem.Put(0x553c40, 280.0f);
	mem.Put<u32>(PART_POINTER, 0);
	EXPECT_EQ(mem.Read(GAME)[East], 1200);
	mem.Put<u32>(PART_POINTER, PART);
	mem.Put(0x553c48, -1509.0f);
	EXPECT_EQ(mem.Read(GAME)[East], 280);
	EXPECT_EQ(mem.Read(GAME)[North], 1509);
	// A court of the palace is on the same map as the rest of it.
	PutPart(mem, 0, 1);
	mem.Put<u16>(ROOM, 0x200);
	mem.Put(0x553c30, 7.0f);
	EXPECT_EQ(mem.Read(GAME)[East], 7);
	EXPECT_EQ(mem.Read(GAME)[Scene], SceneOf(0x200));
}

TEST(Okami, ReadsADungeon)
{
	GuestMemory mem = Playing();
	mem.Put<u16>(ROOM, RUINS);
	PutPart(mem, 1, 7);
	mem.Put<u32>(SEEN_POINTER, SEEN);
	mem.Put<u32>(SEEN + 0xd4, 0x81000000);
	mem.Put<u32>(SEEN + 0xd8, 0x40000000);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Room], 7);
	EXPECT_EQ(f[RoomsShown], 0);
	EXPECT_EQ(f[Points + OKAMI_SEEN_AT], 1 << 0 | 1 << 7);
	EXPECT_EQ(f[Points + OKAMI_SEEN_AT + 1], 1 << 1);
	EXPECT_EQ(f[Nearby], 0);
	mem.Put<s16>(SAVE + 0x60 + 0xf8 * 2, 1);
	EXPECT_EQ(mem.Read(GAME)[RoomsShown], 1);
	mem.Put<u32>(0xd4, ~0u);
	mem.Put<u32>(SEEN_POINTER, 0xffffff00);
	EXPECT_EQ(mem.Read(GAME)[Points + OKAMI_SEEN_AT], 0);
	mem.Put<u32>(PART_POINTER, 0);
	EXPECT_EQ(mem.Read(GAME)[Room], -1);
}

TEST(Okami, MovesAPartOfADungeonToItsPlace)
{
	GuestMemory mem = Playing();
	mem.Put<u16>(ROOM, RUINS);
	PutPart(mem, 1, 7);
	EXPECT_EQ(mem.Read(GAME)[East], 1200);
	const u32 entry = MOVED + 0x10 + 0x14;
	mem.Put<u32>(MOVED + 4, 2);
	mem.Put<u16>(entry, RUINS);
	mem.Put<u16>(entry + 2, 7);
	mem.Put<s16>(entry + 4, 1000);
	mem.Put<s16>(entry + 6, -2700);
	mem.Put<s16>(entry + 8, -50);
	mem.Put<s16>(entry + 10, 60);
	mem.Put(entry + 12, 0.5f);
	mem.Put(entry + 16, 90.0f);
	Frame f = mem.Read(GAME);
	EXPECT_NEAR(f[East], -50 - 100, 1);
	EXPECT_NEAR(f[North], -(60 + 100), 1);
	EXPECT_EQ(f[Facing], 0);
	PutPart(mem, 1, 6);
	EXPECT_EQ(mem.Read(GAME)[East], 1200);
	PutPart(mem, 1, 7);
	mem.Put<u16>(entry, 0x110);
	EXPECT_EQ(mem.Read(GAME)[East], 1200) << "a part of another dungeon";
	// One of them is not scaled, whatever its number says.
	mem.Put<u16>(ROOM, 0x303);
	mem.Put<u16>(DUNGEONS, 0x303);
	mem.Put<u32>(entry, 0x190303);
	mem.Put(entry + 16, 0.0f);
	PutPart(mem, 1, 0x19);
	EXPECT_EQ(mem.Read(GAME)[East], 1200 - 1000 - 50);
	mem.Put<u32>(MOVED + 4, 0xffffffff);
	EXPECT_EQ(mem.Read(GAME)[Valid], 1);
}

TEST(Okami, MarksWhereToGo)
{
	GuestMemory mem = Playing();
	PutGoal(mem, 3, VILLAGE, 400, -800);
	PutGoal(mem, 4, FIELD, 40, 80);
	PutGoal(mem, 5, VILLAGE, -8000, 16000);
	EXPECT_TRUE(MarksOf(mem.Read(GAME)).empty());
	for (const u32 mark : {3, 4, 5})
		MarkOn(mem, mark, true);
	EXPECT_EQ(MarksOf(mem.Read(GAME)), (std::vector<Mark>{{0, 100, -200}, {0, -2000, 4000}}));
	// The game looks at the story only when its map opens. The page does not wait for that.
	mem.Put<u32>(MARK_TABLE, 3);
	mem.Put<u32>(MARK_TABLE + 8, 0x30009);
	mem.Put<u32>(MARK_TABLE + 12, 5);
	mem.Put<u32>(MARK_TABLE + 16, 0x30008);
	MarkOn(mem, 5, false);
	Happen(mem, 0x30009);
	EXPECT_TRUE(MarksOf(mem.Read(GAME)).empty());
	Happen(mem, 0x30008);
	EXPECT_EQ(MarksOf(mem.Read(GAME)), (std::vector<Mark>{{0, -2000, 4000}}));
	// What comes later takes a mark away, also when its beginning stands behind that in the list.
	mem.Put<u32>(MARK_TABLE + 24, 3);
	mem.Put<u32>(MARK_TABLE + 28, 0x30008);
	EXPECT_EQ(MarksOf(mem.Read(GAME)).size(), 1u);
	// One mark says that the others are done.
	PutGoal(mem, 26, VILLAGE, 0, 4);
	MarkOn(mem, 26, true);
	EXPECT_EQ(MarksOf(mem.Read(GAME)), (std::vector<Mark>{{1, -2000, 4000}, {0, 0, 1}}));
}

TEST(Okami, MarksWhatCanBeUsed)
{
	GuestMemory mem = Playing();
	PutPlace(mem, 0, VILLAGE, 0, 4, 0, 8);
	PutPlace(mem, 1, VILLAGE, 1, 8, 0, 8);
	PutPlace(mem, 2, VILLAGE, 2, 12, 0, 8, 3);
	PutPlace(mem, 3, VILLAGE, 3, 16, 0, 8);
	PutPlace(mem, 4, VILLAGE, 4, 20, 0, 8); // of no known kind
	PutPlace(mem, 5, VILLAGE, 0, 24, -9000, 8); // in a room underneath
	PutPlace(mem, 6, VILLAGE, 0, 28, NOT_A_NUMBER, 8);
	PutPlace(mem, 7, FIELD, 0, 32, 0, 8);
	PutPlace(mem, 8, VILLAGE, 0, NOT_A_NUMBER, 0, 8);
	PutPlace(mem, 9, VILLAGE, 0, 1e6f, 0, 8);
	PutPlace(mem, 10, VILLAGE, 0, 4, 0, 1e6f);
	const Mark mirror{2, 1, 2}, great{3, 2, 2}, spring{4, 3, 2}, cat{5, 4, 2};
	EXPECT_EQ(MarksOf(mem.Read(GAME)), (std::vector<Mark>{mirror, great}));
	// A spring needs the technique for it and a visit, and the statues need Catwalk.
	mem.Put<u32>(WARPS + 3 * 0x20 + 0x1c, 0x50003);
	Happen(mem, 0x50003);
	EXPECT_EQ(MarksOf(mem.Read(GAME)).size(), 2u);
	Happen(mem, 0xa0024);
	EXPECT_EQ(MarksOf(mem.Read(GAME)), (std::vector<Mark>{mirror, great, spring}));
	Happen(mem, 0x50003, false);
	mem.Put<u64>(BRUSH, u64(1) << 30);
	EXPECT_EQ(MarksOf(mem.Read(GAME)), (std::vector<Mark>{mirror, great, cat}));
	// Nothing of a place without a visit, or one that the game has no entry for.
	mem.Put<u32>(VISITED + 0x98, 0);
	EXPECT_TRUE(MarksOf(mem.Read(GAME)).empty());
	mem.Put<u32>(VISITED + 0x98, 1);
	mem.Put<u16>(VISITS, 0x999);
	EXPECT_TRUE(MarksOf(mem.Read(GAME)).empty());
}

TEST(Okami, KeepsNoMoreMarksThanThereIsRoomFor)
{
	GuestMemory mem = Playing();
	for (u32 i = 0; i < 40; i++)
		PutPlace(mem, i, VILLAGE, 0, 4.0f * i, 0, 0);
	mem.Put<u32>(PLACES_OF_CORE + 4, 0xffffffff);
	mem.Put<u32>(GOALS_OF_CORE + 4, 0xffffffff);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Nearby], static_cast<s32>(OKAMI_MARKS));
	EXPECT_EQ(f[Points + OKAMI_SEEN_AT], 0);
}

TEST(Okami, HasNoOtherMarksInsideOfAHouse)
{
	GuestMemory mem = Playing();
	PutPlace(mem, 0, FIELD, 0, 4, 0, 8);
	PutGoal(mem, 1, FIELD, 4, 4);
	MarkOn(mem, 1, true);
	mem.Put<u16>(ROOM, FIELD);
	EXPECT_EQ(MarksOf(mem.Read(GAME)).size(), 2u);
	mem.Put<u16>(ROOM, DOJO);
	EXPECT_EQ(MarksOf(mem.Read(GAME)), (std::vector<Mark>{{0, 1, 1}}));
	// And nothing at all without a map.
	mem.Put<u16>(ROOM_BEFORE, VILLAGE);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Scene], 0);
	EXPECT_EQ(f[Nearby], 0);
	EXPECT_EQ(f[Points + OKAMI_BEEN_AT], 0);
}

/// Puts a part of the room into the game's list, from one corner to the opposite one.
void PutPartOfRoom(GuestMemory& mem, u32 number, float x, float z, float x2, float z2, s16 floor, u16 part, u16 seen, float bottom = -100)
{
	const u32 list = 0x5495b0 + 0x64, at = PART + 0x100 + number * 0x100;
	// Between two of them the list goes on somewhere else.
	const u32 link = at + 0x80;
	mem.Put<u32>(number ? PART + number * 0x100 : list, link);
	mem.Put<u32>(link, at | 0x80000000);
	mem.Put<u8>(link + 5, 1);
	mem.Put(link + 12, 1e9f);
	for (const auto& [corner, value] : {std::pair{0u, -1e6f}, {4u, -1e6f}, {8u, 1e6f}, {12u, -1e6f}, {16u, 1e6f}, {20u, 1e6f}, {24u, -1e6f}, {28u, 1e6f}})
		mem.Put(link + 0x14 + corner, value);
	mem.Put<u8>(link + 0x35, 11);
	mem.Put<u32>(at, 0xffffffff);
	mem.Put<u8>(at + 5, 1);
	mem.Put(at + 8, bottom);
	mem.Put(at + 12, 200.0f);
	const float corners[] = {x, z, x2, z, x2, z2, x, z2};
	for (u32 i = 0; i < 8; i++)
		mem.Put(at + 0x14 + i * 4, corners[i]);
	mem.Put<u8>(at + 0x35, 11);
	mem.Put<s16>(at + 0x5c, floor);
	mem.Put<u16>(at + 0x5e, part);
	mem.Put<u16>(at + 0x60, seen);
}

TEST(Okami, HasOnlyTheMarksOfItsOwnPart)
{
	GuestMemory mem = Playing();
	mem.Put<u16>(ROOM, 0xf04);
	mem.Put<u16>(VISITS, 0xf04);
	PutPartOfRoom(mem, 0, 0, 0, 100, 100, 1, 1, 0);
	PutPartOfRoom(mem, 1, 100, 0, 200, 100, 1, 0, 0);
	PutPlace(mem, 0, 0xf04, 0, 40, 0, 40);
	PutPlace(mem, 1, 0xf04, 0, 140, 0, 40);
	PutPlace(mem, 2, 0xf04, 0, 240, 0, 40); // in no part of it
	PutPlace(mem, 3, 0xf04, 0, 144, 150, 40); // above it
	PutPlace(mem, 4, 0xf04, 0, 148, -150, 40);
	EXPECT_EQ(MarksOf(mem.Read(GAME)), (std::vector<Mark>{{2, 35, 10}}));
	PutPart(mem, 1, 1);
	EXPECT_EQ(MarksOf(mem.Read(GAME)), (std::vector<Mark>{{2, 10, 10}}));
	// The corners can go round the other way, and there are round parts too.
	const u32 first = PART + 0x100;
	mem.Put(first + 0x1c, 0.0f);
	mem.Put(first + 0x20, 100.0f);
	mem.Put(first + 0x2c, 100.0f);
	mem.Put(first + 0x30, 0.0f);
	EXPECT_EQ(MarksOf(mem.Read(GAME)).size(), 1u);
	mem.Put<u8>(first + 5, 2);
	mem.Put(first + 0x10, 56.0f); // round, with its middle in the first corner
	EXPECT_TRUE(MarksOf(mem.Read(GAME)).empty());
	mem.Put(first + 0x10, 57.0f);
	EXPECT_EQ(MarksOf(mem.Read(GAME)).size(), 1u);
	mem.Put<u8>(first + 5, 3);
	EXPECT_TRUE(MarksOf(mem.Read(GAME)).empty());
	mem.Put<u8>(first + 5, 1);
	mem.Put<u8>(first + 0x35, 10);
	EXPECT_TRUE(MarksOf(mem.Read(GAME)).empty());
}

TEST(Okami, MarksThePlacesInADungeon)
{
	GuestMemory mem = Playing();
	mem.Put<u16>(ROOM, RUINS);
	PutPart(mem, 1, 7);
	PutPartOfRoom(mem, 0, 0, 0, 100, 100, 1, 7, 3);
	PutPartOfRoom(mem, 1, 100, 0, 200, 100, 2, 8, 4);
	PutPlace(mem, 0, RUINS, 0, 40, 0, 40);
	PutPlace(mem, 1, RUINS, 0, 140, 0, 40); // on the next floor
	mem.Put<u32>(SEEN_POINTER, SEEN);
	mem.Put<u32>(VISITED + 0xe4 + 0x98, 0); // which only counts outside
	EXPECT_TRUE(MarksOf(mem.Read(GAME)).empty()) << "without a visit";
	mem.Put<u32>(SEEN + 0xd4, 0x80000000u >> 3);
	EXPECT_EQ(MarksOf(mem.Read(GAME)), (std::vector<Mark>{{2, 10, 10}}));
	mem.Put<u32>(SEEN + 0xd4, 0);
	mem.Put<s16>(SAVE + 0x60 + 0xf8 * 2, 1);
	EXPECT_EQ(MarksOf(mem.Read(GAME)).size(), 1u) << "with the map of the dungeon";
	// A room of the dungeon with a number of its own is on the same map.
	mem.Put<u16>(PLACES_OF_CORE + 0x10, RUINS_LAIR);
	EXPECT_TRUE(MarksOf(mem.Read(GAME)).empty());
	mem.Put<u16>(ROOM, RUINS_LAIR);
	EXPECT_EQ(MarksOf(mem.Read(GAME)).size(), 1u);
	mem.Put<u16>(ROOM, RUINS);
	// The deepest places are on the map too, unlike those of a place outside.
	PutPlace(mem, 0, RUINS, 0, 40, -8050, 40);
	mem.Put(PART + 0x108, -8100.0f);
	EXPECT_EQ(MarksOf(mem.Read(GAME)).size(), 1u);
	PutPlace(mem, 0, RUINS, 0, 40, 0, 40);
	mem.Put(PART + 0x108, -100.0f);
	// A goal is there without either, and it is moved with its part.
	mem.Put<s16>(SAVE + 0x60 + 0xf8 * 2, 0);
	PutGoal(mem, 0, RUINS, 80, 40);
	MarkOn(mem, 0, true);
	EXPECT_EQ(MarksOf(mem.Read(GAME)), (std::vector<Mark>{{0, 20, 10}}));
	const u32 entry = MOVED + 0x10;
	mem.Put<u32>(MOVED + 4, 1);
	mem.Put<u16>(entry, RUINS);
	mem.Put<u16>(entry + 2, 7);
	mem.Put<s16>(entry + 8, 400);
	mem.Put(entry + 12, 0.5f);
	EXPECT_EQ(MarksOf(mem.Read(GAME)), (std::vector<Mark>{{0, 110, 5}}));
}

TEST(Okami, MarksTheLockedDoorsOfADungeon)
{
	GuestMemory mem = Playing();
	mem.Put<u16>(ROOM, RUINS);
	PutPart(mem, 1, 7);
	PutPartOfRoom(mem, 0, 0, -100, 100, 100, 1, 7, 3);
	mem.Put<u32>(SEEN_POINTER, SEEN);
	mem.Put<u32>(SEEN + 0xd4, 0x80000000u >> 3);
	constexpr u32 DOORS = 0x950000;
	mem.Put<u32>(0x537128, DOORS);
	mem.Put<u32>(DOORS, 3);
	for (u32 i = 0; i < 3; i++)
	{
		const u32 door = DOORS + 4 + i * 0x20;
		mem.Put<u16>(door, i == 1 ? 0x102 : 0x103);
		mem.Put<s16>(door + 0xa, static_cast<s16>(20 + 20 * i));
		mem.Put<s16>(door + 0xc, 50);
		mem.Put<s16>(door + 0xe, -40);
		mem.Put<u8>(door + 0x10, static_cast<u8>(5 + 30 * i));
	}
	EXPECT_TRUE(MarksOf(mem.Read(GAME)).empty()) << "they are open";
	mem.Put<u32>(SAVE + 0xe64, 0x80000000u >> 5);
	EXPECT_EQ(MarksOf(mem.Read(GAME)), (std::vector<Mark>{{6, 5, -10}}));
	mem.Put<u32>(SAVE + 0xe68, 0x80000000u >> 3);
	EXPECT_EQ(MarksOf(mem.Read(GAME)).size(), 1u) << "another kind of door";
	mem.Put<u32>(SAVE + 0xe6c, 0x80000000u >> 1);
	EXPECT_EQ(MarksOf(mem.Read(GAME)), (std::vector<Mark>{{6, 5, -10}, {6, 15, -10}}));
	mem.Put<u32>(DOORS, 0xffffffff);
	EXPECT_EQ(MarksOf(mem.Read(GAME)).size(), 2u);
	mem.Put<u32>(SEEN + 0xd4, 0);
	EXPECT_TRUE(MarksOf(mem.Read(GAME)).empty()) << "without a visit";
	mem.Put<u32>(SEEN + 0xd4, 0x80000000u >> 3);
	mem.Put<u32>(0, 1);
	mem.Put<u16>(4, 0x103);
	mem.Put<s16>(4 + 0xa, 20);
	mem.Put<u8>(4 + 0x10, 5);
	for (const u32 pointer : {0u, 0xfffffff0u})
	{
		mem.Put<u32>(0x537128, pointer);
		EXPECT_EQ(mem.Read(GAME)[Nearby], 0) << "without a list";
	}
	// Only in a dungeon.
	mem.Put<u32>(0x537128, DOORS);
	mem.Put<u16>(ROOM, VILLAGE);
	EXPECT_EQ(mem.Read(GAME)[Nearby], 0);
}

TEST(Okami, StaysInAListOfPartsThatIsDamaged)
{
	GuestMemory mem = Playing();
	mem.Put<u16>(ROOM, RUINS);
	PutPart(mem, 1, 7);
	PutPlace(mem, 0, RUINS, 0, 40, 0, 40);
	const u32 list = 0x5495b0 + 0x64;
	for (const u32 next : {0u, list, list | 0x80000000, 0xfffffff0u, 0x7ffffff0u, 0x80000000u, 3u})
	{
		mem.Put<u32>(list, next);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		EXPECT_EQ(f[Nearby], 0);
	}
	// One with more parts than any room has.
	for (u32 i = 0; i < 70; i++)
		PutPartOfRoom(mem, i, 1000, 1000, 1100, 1100, 1, 7, 3);
	EXPECT_EQ(mem.Read(GAME)[Nearby], 0);
}

TEST(Okami, KnowsWhereTheWolfHasBeen)
{
	GuestMemory mem = Playing();
	const auto been = [&](u32 name) {
		const Frame f = mem.Read(GAME);
		return (f[Points + OKAMI_BEEN_AT + name / 32] >> (name % 32) & 1) != 0;
	};
	const auto count = [&]() {
		const Frame f = mem.Read(GAME);
		return std::popcount(static_cast<u32>(f[Points + OKAMI_BEEN_AT])) + std::popcount(static_cast<u32>(f[Points + OKAMI_BEEN_AT + 1]));
	};
	EXPECT_EQ(count(), 3);
	EXPECT_TRUE(been(2)) << "the village";
	EXPECT_TRUE(been(4)) << "the ruins";
	mem.Put<u32>(VISITED + 0xe4 + 0x98, 2);
	EXPECT_FALSE(been(4));
	mem.Put<s16>(VISITS + 2, -1);
	mem.Put<u32>(VISITED - 0xe4 + 0x98, 1);
	EXPECT_FALSE(been(2));
	// Neither is a room without a name one of these, nor one behind the last of them.
	mem.Put<u16>(VISITS, 0x10b);
	mem.Put<s16>(VISITS + 2, 0);
	EXPECT_EQ(count(), 1);
	mem.Put<u16>(VISITS, 0xfff);
	EXPECT_EQ(count(), 0);
	// The island comes up out of the sea and goes under again, and the palace below it is not to be reached in between.
	mem = Playing();
	for (u32 i = 0; i < 3; i++)
		mem.Put<u16>(VISITS + i * 0x1c, std::array<u16, 3>{0x203, 0x204, 0x20d}[i]);
	EXPECT_EQ(count(), 2);
	Happen(mem, 0x210007);
	EXPECT_EQ(count(), 2);
	const Frame up = mem.Read(GAME);
	Happen(mem, 0x280001);
	EXPECT_EQ(count(), 2);
	EXPECT_NE(mem.Read(GAME), up);
	Happen(mem, 0x230021);
	EXPECT_EQ(count(), 1);
}

// ---- Off the screen ----

namespace
{
	constexpr u32 NOTHING = 0x1613e0;
	constexpr std::array<std::pair<u32, u32>, 5> DRAWS = {
		{{0x46e60c, 0x169020}, {0x46e6f4, 0x169f90}, {0x46ea74, 0x170118}, {0x46e834, 0x16c818}, {0x46e5b4, 0x167e10}}};

	GuestMemory WithGauges()
	{
		GuestMemory mem = Playing();
		for (const auto& [at, function] : DRAWS)
			mem.Put<u32>(at, function);
		return mem;
	}

	u32 WordAt(const std::vector<u8>& memory, u32 at)
	{
		u32 word;
		std::memcpy(&word, &memory[at], 4);
		return word;
	}
} // namespace

TEST(Okami, ItsGaugesLeaveTheScreen)
{
	std::vector<u8> memory = WithGauges().Bytes();
	ExpectTheReaderDoesNotNotice(GAME, memory);
	OwnDisplay display;
	EXPECT_TRUE(display.Update(GAME, memory, Bit(Item::Magic) | Bit(Item::Money), false));
	for (u32 i = 0; i < DRAWS.size(); i++)
		EXPECT_EQ(WordAt(memory, DRAWS[i].first), i == 0 || i == 3 ? NOTHING : DRAWS[i].second);
	EXPECT_TRUE(display.Update(GAME, memory, Bit(Item::Health) | Bit(Item::Stamina) | Bit(Item::HeroPoints), false));
	for (u32 i = 0; i < DRAWS.size(); i++)
		EXPECT_EQ(WordAt(memory, DRAWS[i].first), i == 0 || i == 3 ? DRAWS[i].second : NOTHING);
	// A state that was saved so shows them again.
	OwnDisplay later = AfterLoading();
	EXPECT_TRUE(later.Update(GAME, memory, 0, false));
	EXPECT_EQ(memory, WithGauges().Bytes());
}

TEST(Okami, ItsGaugesAreLeftAloneWhenTheyLookDifferent)
{
	GuestMemory mem = WithGauges();
	mem.Put<u32>(DRAWS[2].first, 0x170119);
	const std::vector<u8> before = mem.Bytes();
	OwnDisplay display;
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), ~0u, false));
	EXPECT_EQ(mem.Bytes(), before);
}

// ---- The disc ----

namespace
{
	/// A file on the disc that is taken only with the right checksum.
	struct File
	{
		u32 sector, size, crc;
	};
	constexpr File CORE_FILE{722, 695264, 0x92f91812}, BRUSH_FILE{790125, 360224, 0xc12ccc00}, ITEM_FILE{790301, 385952, 0x114b46f1};
	constexpr File STATUS_FILE{790548, 336064, 0x1093546c}, JOURNAL_FILE{789440, 140096, 0x62914e97};
	constexpr File VILLAGE_FILE{805076, 263632, 0xa2f7056b}, FLOOR_FILE{809444, 383872, 0x39175bf6};
	constexpr u32 LESSON_SIZE = 132160;
	/// In the order of the menu.
	constexpr File LESSONS[] = {{784572, LESSON_SIZE, 0xe1ae179e}, {784507, LESSON_SIZE, 0xcaa83dc2}, {784442, LESSON_SIZE, 0x3f3caa6c},
		{784117, LESSON_SIZE, 0x501d7eb7}, {784637, LESSON_SIZE, 0xb9da05f3}, {784182, LESSON_SIZE, 0xfa07d757}, {784377, LESSON_SIZE, 0xccc3e1fb},
		{785060, LESSON_SIZE, 0x20f4cd04}, {784702, LESSON_SIZE, 0x98e512b4}, {784767, LESSON_SIZE, 0x25cc8bd6}, {784832, LESSON_SIZE, 0x085922c8},
		{784995, LESSON_SIZE, 0xb58686cc}, {784247, LESSON_SIZE, 0x2dfb8df1}, {784930, LESSON_SIZE, 0x7dd13a19}, {784312, LESSON_SIZE, 0x28ec3aac}};
	constexpr u32 STROKES[] = {0xe4a0, 0x20920, 0x1c820, 0x166a0, 0x10520, 0x14620, 0x8320, 0x1e8a0, 0xc420, 0x46ca0, 0x48d20, 0x18720, 0x1a7a0, 0xa3a0, 0x125a0};
	constexpr u32 PLATES[] = {0x4d020, 0x51ca0, 0x50ba0, 0x4f220, 0x4d8a0, 0x4e9a0, 0x4b6a0, 0x51420, 0x4c7a0, 0x46420, 0x45ba0, 0x4faa0, 0x50320, 0x4bf20, 0x4e120};
	constexpr u32 VILLAGE_SCENE = 3, FLOOR_SCENE = 5;

	template <typename T>
	void Put(std::vector<u8>& file, size_t at, T value)
	{
		std::memcpy(&file[at], &value, sizeof(value));
	}

	/// A picture of the game, row by row, that has the colour `index` everywhere but in its upper left corner.
	void PutPicture(std::vector<u8>& file, size_t at, int width, int height, int depth, int index = 5)
	{
		const u32 pixels = static_cast<u32>(width * height * depth / 8), palette = 4u << depth;
		std::memcpy(&file[at], "TIM2", 4);
		Put<u32>(file, at + 0x14, palette);
		Put<u32>(file, at + 0x18, pixels);
		Put<u8>(file, at + 0x23, depth == 8 ? 5 : 4);
		Put<u16>(file, at + 0x24, static_cast<u16>(width));
		Put<u16>(file, at + 0x26, static_cast<u16>(height));
		std::fill_n(file.begin() + at + 0x40, pixels, static_cast<u8>(depth == 8 ? index : index * 17));
		file[at + 0x40] = 0;
		const std::vector<u8> colours = LinearPalette(depth);
		std::ranges::copy(colours, file.begin() + at + 0x40 + pixels);
	}

	void PutNumbers(std::vector<u8>& file, size_t at, s16 x, s16 z, s16 width, s16 height, u8 scale, u8 part, u8 seen)
	{
		Put<s16>(file, at, x);
		Put<s16>(file, at + 2, z);
		Put<s16>(file, at + 4, width);
		Put<s16>(file, at + 6, height);
		file[at + 9] = scale;
		file[at + 14] = part;
		file[at + 15] = seen;
	}

	/// Texts of the game, one after the other, from this place on.
	void PutTexts(std::vector<u8>& file, size_t at, u32 count, const std::map<u32, std::vector<u16>>& texts)
	{
		Put<u32>(file, at, count);
		u32 to = 4 + count * 8;
		const u32 nothing = to;
		Put<u16>(file, at + to, 0x8001);
		to += 2;
		for (u32 i = 0; i < count; i++)
			Put<u32>(file, at + 4 + i * 8, nothing);
		for (const auto& [number, text] : texts)
		{
			Put<u32>(file, at + 4 + number * 8, to);
			for (const u16 letter : text)
			{
				Put<u16>(file, at + to, letter);
				to += 2;
			}
			Put<u16>(file, at + to, 0x8001);
			to += 2;
		}
	}

	class OkamiDisc : public testing::Test
	{
	protected:
		void SetUp() override
		{
			std::vector<u8>& core = Add(CORE_FILE);
			PutTexts(core, 0xd0, 616, {{0x126 + 0x10, {24 + 3, 13 + 1}}, {0x22c + 1, {24, 0, 0xc6, 0xcb, 0xcc, 1}}});
			for (const u32 at : {0x7f0c0, 0x81cc0, 0x82dc0, 0x83ac0, 0x85440, 0x8df40, 0x900c0, 0x90940, 0x9a840, 0xa1340, 0xa5040, 0xa52c0, 0xa5540, 0xa57c0, 0xa5a40, 0xa62c0, 0xa4bc0})
				PutPicture(core, at, 32, 32, 4);
			std::vector<u8>& status = Add(STATUS_FILE);
			for (const u32 at : {0x45f40, 0x27300, 0x50b40})
				PutPicture(status, at, 64, 64, 4);
			std::vector<u8>& brush = Add(BRUSH_FILE);
			for (u32 i = 0; i < OKAMI_TECHNIQUES; i++)
			{
				PutPicture(brush, STROKES[i], 128, 128, 4, static_cast<int>(i % 15 + 1));
				PutPicture(brush, PLATES[i], 128, 32, 4, static_cast<int>(15 - i % 15));
				PutPicture(Add(LESSONS[i]), 0, 512, 256, 8, static_cast<int>(i));
			}
			std::vector<u8>& items = Add(ITEM_FILE);
			for (u32 i = 0; i < OKAMI_ICONS; i++)
				PutPicture(items, 0xd7d0 + i * 0x880, 64, 64, 4, static_cast<int>(i % 15 + 1));
			std::vector<u16> longest(3000, 15);
			PutTexts(Add(JOURNAL_FILE), 0x70, 181,
				{{2, {0xb602, 1, 25, 0xb301, 0xa001, 51, 0xa301, 0xa101, 52, 0xc8}}, {2 + OKAMI_GOAL_TEXTS, {25, 26}}, {3, longest}});

			std::vector<u8>& village = Add(VILLAGE_FILE);
			Put<u32>(village, 0, 4);
			Put<u32>(village, 4, 48);
			Put<u32>(village, 8, 80);
			PutNumbers(village, 52, -300, 1500, 512, 512, 2, 0, 0);
			PutPicture(village, 80, 512, 512, 8);
			// The ways out: one with a name, one that is not shown, and one to a room without a name.
			const u32 ways = VILLAGE_FILE.size - 16 - 3 * 16;
			Put<u32>(village, 12, ways);
			Put<u32>(village, ways + 4, 3);
			for (u32 i = 0; i < 3; i++)
			{
				const u32 way = ways + 16 + i * 16;
				Put<u16>(village, way, std::array<u16, 3>{0xf01, 0xf02, 0x10b}[i]);
				Put<s16>(village, way + 2, 2438);
				Put<s16>(village, way + 6, -3096);
				Put<s16>(village, way + 8, 30);
				Put<s16>(village, way + 10, -27);
				Put<u32>(village, way + 12, i != 1);
			}

			std::vector<u8>& floor = Add(FLOOR_FILE);
			Put<u32>(floor, 0, 2);
			for (u32 i = 0; i < 2; i++)
			{
				const u32 at = 0x100 + i * 0x4000;
				Put<u32>(floor, 4 + i * 4, at);
				Put<u32>(floor, at, 4);
				Put<u32>(floor, at + 4, 48);
				Put<u32>(floor, at + 8, 80);
				Put<u32>(floor, at + 16, 80 + 0x1000);
				PutNumbers(floor, at + 52, static_cast<s16>(100 * i), -50, 64, 64, 1, static_cast<u8>(7 - i), static_cast<u8>(1 + i));
				PutPicture(floor, at + 80, 64, 64, 4);
				PutPicture(floor, at + 80 + 0x1000, 64, 64, 4);
			}
		}

		std::vector<u8>& Add(const File& file)
		{
			m_files.push_back(file);
			return m_disc.Add(file.sector, file.size);
		}

		bool Load(s32 scene, size_t limit = SIZE_MAX)
		{
			for (const File& file : m_files)
				ForceChecksum(m_disc.At(file.sector), file.crc);
			m_out = {};
			m_out.limit = limit;
			return PublishDisc(GAME, m_disc.Reader(), m_out.Sink(), scene);
		}

		const Picture* Find(std::string_view name) const
		{
			const auto found = std::ranges::find(m_out.pictures, name, &Picture::name);
			return found == m_out.pictures.end() ? nullptr : &*found;
		}

		/// A row of a picture that stands for numbers.
		std::vector<float> Numbers(std::string_view name, u32 row) const
		{
			const Picture* picture = Find(name);
			std::vector<float> numbers;
			for (int x = 0; picture && x < picture->width; x += 2)
			{
				const u32* pixel = &picture->pixels[row * picture->width + x];
				numbers.push_back(std::bit_cast<float>(pixel[0] << 16 | (pixel[1] & 0xffff)));
			}
			return numbers;
		}

		std::string Text(std::string_view name, u32 row, u32 from, u32 count) const
		{
			const std::vector<float> numbers = Numbers(name, row);
			std::string text;
			for (u32 i = from; i < from + count && i < numbers.size(); i++)
			{
				for (int shift = 0; shift < 24; shift += 8)
				{
					if (const char letter = static_cast<char>(static_cast<u32>(numbers[i]) >> shift))
						text += letter;
				}
			}
			return text;
		}

		Disc m_disc;
		Collector m_out;
		std::vector<File> m_files;
	};
} // namespace

TEST_F(OkamiDisc, HasTheMapOfAPlace)
{
	ASSERT_TRUE(Load(VILLAGE_SCENE));
	ASSERT_TRUE(Find("map"));
	EXPECT_EQ(Find("map")->width, 512);
	EXPECT_EQ(Numbers("area", 0), (std::vector<float>{-300, 1500, 512, 512, 20, 0, 0, 0, 0, 0, 0})) << "nothing of the made-up colour can be seen";
	EXPECT_FALSE(Find("floor0"));
	ASSERT_TRUE(Load(0));
	EXPECT_FALSE(Find("map"));
	EXPECT_FALSE(Find("area"));
	EXPECT_TRUE(Find("strokes"));
	ASSERT_TRUE(Load(1000));
	EXPECT_FALSE(Find("map"));
}

TEST_F(OkamiDisc, SortsThePixelsThatLieAsInTheGraphicsChip)
{
	constexpr size_t WOLF_PICTURE = 0x83ac0;
	std::vector<u8>& core = m_disc.At(CORE_FILE.sector);
	for (size_t i = 0; i < 32 * 32 / 2; i++)
		core[WOLF_PICTURE + 0x40 + i] = static_cast<u8>(i * 7);
	ASSERT_TRUE(Load(0));
	const std::vector<u32> in_rows = Find("wolf")->pixels;
	core[WOLF_PICTURE + 5] = 6;
	ASSERT_TRUE(Load(0));
	EXPECT_NE(Find("wolf")->pixels, in_rows);
}

TEST_F(OkamiDisc, NamesTheWaysOutOfAPlace)
{
	ASSERT_TRUE(Load(VILLAGE_SCENE));
	const Picture* ways = Find("ways");
	ASSERT_TRUE(ways);
	EXPECT_EQ(ways->height, 1);
	const std::vector<float> way = Numbers("ways", 0);
	EXPECT_EQ(way[0], 3) << "Shinshu Field";
	EXPECT_EQ(std::vector<float>(way.begin() + 2, way.end()), (std::vector<float>{2438, -3096, 30, -27}));
}

TEST_F(OkamiDisc, MeasuresWhatIsOnTheMap)
{
	std::vector<u8>& village = m_disc.At(VILLAGE_FILE.sector);
	constexpr size_t PIXELS = 80 + 0x40;
	std::fill_n(village.begin() + PIXELS, 512 * 512, 0);
	village[PIXELS + 100 * 512 + 30] = 100;
	village[PIXELS + 300 * 512 + 500] = 100;
	ASSERT_TRUE(Load(VILLAGE_SCENE));
	const std::vector<float> numbers = Numbers("area", 0);
	EXPECT_EQ(std::vector<float>(numbers.begin() + 7, numbers.end()), (std::vector<float>{30, 100, 501, 301}));
}

TEST_F(OkamiDisc, HasThePartsOfADungeon)
{
	ASSERT_TRUE(Load(FLOOR_SCENE));
	EXPECT_FALSE(Find("map"));
	for (const char* name : {"floor0", "line0", "floor1", "line1"})
		EXPECT_TRUE(Find(name)) << name;
	EXPECT_FALSE(Find("floor2"));
	EXPECT_EQ(Numbers("area", 1), (std::vector<float>{100, -50, 64, 64, 10, 6, 2, 0, 0, 0, 0}));
}

TEST_F(OkamiDisc, PutsSmallPicturesTogether)
{
	ASSERT_TRUE(Load(0));
	const Picture* strokes = Find("strokes");
	ASSERT_TRUE(strokes);
	EXPECT_EQ(strokes->width, 5 * 128);
	EXPECT_EQ(strokes->height, 3 * 128);
	const Picture* plates = Find("plates");
	ASSERT_TRUE(plates);
	EXPECT_EQ(plates->height, 3 * 32);
	for (u32 i = 0; i < OKAMI_TECHNIQUES; i++)
	{
		EXPECT_EQ(strokes->pixels[(i / 5 * 128 + 64) * 640 + i % 5 * 128 + 64], ArgbColour(static_cast<int>(i + 1)));
		EXPECT_EQ(plates->pixels[(i / 5 * 32 + 16) * 640 + i % 5 * 128 + 64], ArgbColour(static_cast<int>(15 - i)));
		const Picture* lesson = Find("lesson" + std::to_string(i));
		ASSERT_TRUE(lesson);
		EXPECT_EQ(lesson->pixels.back(), ArgbColour(static_cast<int>(i)));
	}
	const Picture* icons = Find("icons");
	ASSERT_TRUE(icons);
	EXPECT_EQ(icons->height, 8 * 64);
	EXPECT_EQ(icons->pixels[(7 * 64 + 32) * 640 + 7 * 64 + 32], ArgbColour(77 % 15 + 1));
}

TEST_F(OkamiDisc, HasTheTexts)
{
	ASSERT_TRUE(Load(0));
	EXPECT_EQ(Text("names", 0x10, 0, OKAMI_NAME_PARTS), "E1");
	EXPECT_EQ(Text("names", OKAMI_ITEMS + 1, 0, OKAMI_NAME_PARTS), "B -:?.");
	EXPECT_EQ(Text("names", 3, 0, OKAMI_NAME_PARTS), "");
	EXPECT_EQ(Text("goals", 2, 0, OKAMI_NAME_PARTS), "CD");
	EXPECT_EQ(Text("goals", 2, OKAMI_NAME_PARTS, OKAMI_TEXT_PARTS), "C\nc\nd?");
	EXPECT_EQ(Text("goals", 3, OKAMI_NAME_PARTS, OKAMI_TEXT_PARTS), std::string(OKAMI_TEXT_PARTS * 3, '2'));
	EXPECT_EQ(Find("goals")->height, static_cast<int>(OKAMI_GOAL_TEXTS));
	// The file has one title less. Behind the last one lies a text.
	std::vector<u8>& journal = m_disc.At(JOURNAL_FILE.sector);
	constexpr size_t TABLE = 0x70 + 4;
	std::copy_n(&journal[TABLE + (2 + OKAMI_GOAL_TEXTS) * 8], 4, &journal[TABLE + 181 * 8]);
	ASSERT_TRUE(Load(0));
	EXPECT_EQ(Text("goals", OKAMI_GOAL_TEXTS - 1, 0, OKAMI_NAME_PARTS), "");
}

TEST_F(OkamiDisc, SortsTheLettering)
{
	// The whole picture has one index: the lower half of its bits is one kind of light, and the upper half another.
	std::vector<u8>& core = m_disc.At(CORE_FILE.sector);
	std::fill_n(core.begin() + 0x71f0 + 0x40, 0x20000, static_cast<u8>(0x99));
	ASSERT_TRUE(Load(0));
	const Picture* letters = Find("letters");
	ASSERT_TRUE(letters);
	EXPECT_EQ(letters->width, 16 * 40);
	EXPECT_EQ(letters->height, 6 * 40);
	const auto light = [&](char letter) { return letters->pixels[((letter - ' ') / 16 * 40 + 20) * 640 + (letter - ' ') % 16 * 40 + 20]; };
	EXPECT_EQ(light('.'), 0xffffffffu) << "an odd one";
	EXPECT_EQ(light(','), 0xc0ffffffu) << "an even one";
	EXPECT_EQ(light('-'), 0xc0ffffffu);
	EXPECT_EQ(light(':'), 0xffffffffu);
	EXPECT_EQ(light(' '), 0u);
	EXPECT_EQ(light('%'), 0u) << "the game has none";
}

TEST_F(OkamiDisc, StopsWithoutAnyOfTheFiles)
{
	ASSERT_TRUE(Load(VILLAGE_SCENE));
	const size_t count = m_out.pictures.size();
	for (size_t limit = 1; limit < count; limit++)
		EXPECT_FALSE(Load(VILLAGE_SCENE, limit)) << limit;
	for (const File& file : m_files)
	{
		if (file.sector == FLOOR_FILE.sector)
			continue;
		m_disc.At(file.sector)[0] ^= 1;
		Collector out;
		EXPECT_FALSE(PublishDisc(GAME, m_disc.Reader(), out.Sink(), VILLAGE_SCENE)) << file.sector;
		m_disc.At(file.sector)[0] ^= 1;
	}
}
