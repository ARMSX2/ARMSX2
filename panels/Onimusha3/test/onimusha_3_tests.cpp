// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "panels/Onimusha3/Layout.h"
#include "GamePanelTestSupport.h"
#include "OnimushaTestSupport.h"

#include <algorithm>
#include <initializer_list>
#include <map>
#include <string>
#include <tuple>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::Onimusha3;
	constexpr u32 HERO = 0x8f08f0, AREA = 0x8e1db4, MODE = 0x8fa354, FLAGS = 0x9ed9fc, VISITED = 0x9f4470, ARMS = 0x547020, THINGS = 0xa1a228;
	constexpr u32 THING_TABLE = 0x4e8c10, MOVED = 0x4e3ec0;

	/// The game's list of its areas with the map of each, up to the one that ends it.
	void PutAreas(GuestMemory& mem, const std::vector<std::pair<u16, u16>>& areas)
	{
		for (u32 i = 0; i < areas.size(); i++)
		{
			mem.Put(0x4d8be0 + i * 12, areas[i].first);
			mem.Put(0x4d8be0 + i * 12 + 2, areas[i].second);
		}
		mem.Put<u16>(0x4d8be0 + areas.size() * 12, 0xffff);
	}

	void PutThing(GuestMemory& mem, u32 thing, std::array<u8, 4> counts, u16 flags = 0)
	{
		mem.Put<s16>(THINGS + thing * 8, 1);
		mem.Put(THINGS + thing * 8 + 2, flags);
		mem.Put(THINGS + thing * 8 + 4, counts);
	}

	/// Samanosuke in Paris.
	GuestMemory Playing()
	{
		GuestMemory mem;
		mem.Put<u8>(0x8f08d0, 2);
		mem.Put(HERO + 0x90, std::array<float, 3>{1200, 30, -450});
		mem.Put<s16>(HERO + 0xe2, 1024);
		mem.Put<s32>(HERO + 0x21e4, 1600);
		mem.Put<s32>(HERO + 0x21e8, 1100);
		mem.Put<s32>(HERO + 0x443c, 41690);
		mem.Put<s16>(HERO + 0x4440, 900);
		mem.Put<s16>(HERO + 0x4442, 700);
		mem.Put<s16>(HERO + 0x4448, 0x0d);
		mem.Put<u8>(HERO + 0x444c, 3);
		mem.Put<u8>(HERO + 0x444e, 1);
		mem.Put<u8>(HERO + 0x44da, 12);
		mem.Put<u16>(AREA, 0x202);
		PutAreas(mem, {{0x50, 0xb1}, {0x100, 0xb0}, {0x101, 0xb0}, {0x200, 0xb1}, {0x201, 0xb1}, {0x202, 0xb1}, {0x203, 0xb1}, {0x300, 0xffff}});
		mem.Put(VISITED, std::array<u8, 7>{0x30, 0x30, 0x10, 0x30, 0x10, 0x30, 0});
		mem.Put<u16>(MOVED, 0xffff);
		// He has the first two weapons, and the hero of the other time has one.
		PutThing(mem, 0xf0, {255, 0, 0, 0});
		PutThing(mem, 0xf4, {1, 0, 0, 0});
		PutThing(mem, 0x100, {0, 255, 0, 0});
		mem.Put<s16>(ARMS + 0x50 + 4, 650);
		mem.Put<u8>(ARMS + 0x50 + 6, 2);
		mem.Put<s16>(ARMS + 10 * 0x50 + 4, 9);
		PutThing(mem, 0x160, {3, 5, 0, 1});
		PutThing(mem, 0x17f, {0, 1, 0, 0});
		PutThing(mem, 0x180, {4, 0, 0, 0}, 0x2000);
		PutThing(mem, 0x181, {2, 0, 0, 0});
		mem.Put<u16>(THING_TABLE + 0x181 * 16, 0x2000);
		PutThing(mem, 0xfa, {99, 0, 0, 0});
		PutThing(mem, 0xfb, {12, 0, 0, 0});
		PutThing(mem, 0x114, {0, 0, 6, 0});
		mem.Put<s16>(THINGS + 0x1a0 * 8, 0);
		mem.Put<u8>(THINGS + 0x1a0 * 8 + 4, 8);
		return mem;
	}

	using Values = std::vector<s32>;
	Values PointsOf(const Frame& f, u32 from, u32 count) { return {&f[Points + from], &f[Points + from] + count}; }
	Values RoomsOf(const Frame& f, u32 count = 5)
	{
		Values rooms;
		for (u32 i = 0; i < count; i++)
			rooms.push_back(f[Points + SAMURAI_STATES] >> i * 2 & 3);
		return rooms;
	}
	template <typename T>
	Frame With(u32 address, T value)
	{
		GuestMemory mem = Playing();
		mem.Put(address, value);
		return mem.Read(GAME);
	}
} // namespace

TEST(Onimusha3, ReadsTheGauge)
{
	const Frame f = Playing().Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Scene], 1);
	EXPECT_EQ(f[Health], 1100);
	EXPECT_EQ(f[Capacity], 1600);
	EXPECT_EQ(f[Magic], 700);
	EXPECT_EQ(f[MagicCap], 900);
	EXPECT_EQ(f[Level], 41);
	EXPECT_EQ(f[Experience], 690);
	EXPECT_EQ(f[ExperienceCap], 1000);
	EXPECT_EQ(f[Orbs], 3);
	EXPECT_EQ(f[OrbsCap], 5);
	EXPECT_EQ(f[TimeLeft], -1);
	EXPECT_EQ(f[Held], 0x0d);
	EXPECT_EQ(f[InMenu], 0);

	EXPECT_EQ(With<s32>(HERO + 0x443c, 105300)[Level], 99);
	EXPECT_EQ(With<s32>(HERO + 0x21e8, -7)[Health], 0);
	for (const u8 menu : {3, 5})
		EXPECT_EQ(With<u8>(MODE, menu)[InMenu], 1);
	for (const u8 stop : {4, 8, 10})
		EXPECT_EQ(With<u8>(MODE, stop)[InMenu], 0) << "a message or a halt, and the gauge is there as before";
}

TEST(Onimusha3, ReadsHowLongHeStaysChanged)
{
	GuestMemory mem = Playing();
	mem.Put<s16>(HERO + 0x4494, 450);
	mem.Put<s16>(HERO + 0x4496, 600);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Triggered], 0);
	EXPECT_EQ(f[Tension], 0);
	EXPECT_EQ(f[TensionCap], 0);
	mem.Put<u8>(0x9c6e74, 1);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Triggered], 1);
	EXPECT_EQ(f[Tension], 450);
	EXPECT_EQ(f[TensionCap], 600);
	mem.Put<s16>(HERO + 0x4494, 601);
	EXPECT_EQ(mem.Read(GAME)[Tension], 600);
	mem.Put<s16>(HERO + 0x4494, -1);
	mem.Put<s16>(HERO + 0x4496, 0);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Tension], 0);
	EXPECT_EQ(f[TensionCap], 1);
}

TEST(Onimusha3, ReadsTheClock)
{
	constexpr u32 clock = 0x8fa350;
	GuestMemory mem = Playing();
	mem.Put<s32>(clock, 60 * 83);
	EXPECT_EQ(mem.Read(GAME)[TimeLeft], -1);
	mem.Put<u32>(FLAGS, 0x2000);
	EXPECT_EQ(mem.Read(GAME)[TimeLeft], 8300);
	mem.Put<s32>(clock, 60 * 83 + 1);
	EXPECT_EQ(mem.Read(GAME)[TimeLeft], 8400);
	for (const s32 none : {0, -5, 60 * 60 * 60})
	{
		mem.Put(clock, none);
		EXPECT_EQ(mem.Read(GAME)[TimeLeft], -1) << none;
	}
}

TEST(Onimusha3, HasNothingOutsideThePlay)
{
	const GuestMemory good = Playing();
	ExpectRejected(good, GAME, FLAGS, 0x02000000u, "a film");
	ExpectRejected(good, GAME, FLAGS, 0x40000000u, "an area that has only just been loaded");
	ExpectRejected(good, GAME, FLAGS, 0x8000u, "an event");
	for (const u8 now : {0, 1, 3})
		ExpectRejected(good, GAME, 0x8f08d0, now, "it is loading");
	ExpectRejected(good, GAME, MODE, u8(1), "the time is over");
	ExpectRejected(good, GAME, HERO + 2, u8(5), "nobody");
	ExpectRejected(good, GAME, HERO + 0x21e4, s32(0), "no health at all");
	GuestMemory dead = good;
	dead.Put<s32>(HERO + 0x21e8, 0);
	EXPECT_EQ(dead.Read(GAME)[Valid], 1);
	ExpectRejected(dead, GAME, HERO + 0x21e4, s32(0), "nobody");
	ExpectRejected(good, GAME, HERO + 0x21e4, s32(0xa01), "more than the game has");
	ExpectRejected(good, GAME, HERO + 0x21e8, s32(1601), "more health than he can have");
	ExpectRejected(good, GAME, HERO + 0x4440, s16(-1), "no magic");
	ExpectRejected(good, GAME, HERO + 0x4440, s16(0x1401), "too much magic");
	ExpectRejected(good, GAME, HERO + 0x4442, s16(901), "more magic than he can have");
	ExpectRejected(good, GAME, HERO + 0x4442, s16(-1), "less than none");
	ExpectRejected(good, GAME, HERO + 0x443c, s32(-1), "souls");
	ExpectRejected(good, GAME, HERO + 0x443c, s32(10000000), "souls");
	ExpectRejected(good, GAME, HERO + 0x444c, s8(6), "purple souls");
	ExpectRejected(good, GAME, HERO + 0x444c, s8(-1), "purple souls");
	for (const u32 at : {0x90, 0x94, 0x98})
	{
		ExpectRejected(good, GAME, HERO + at, NOT_A_NUMBER, "no place");
		ExpectRejected(good, GAME, HERO + at, 2e6f, "too far away");
	}
	EXPECT_EQ(With<s32>(HERO + 0x21e4, 0xa00)[Valid], 1);
	EXPECT_EQ(With<s16>(HERO + 0x4440, 0x1400)[Valid], 1);
	EXPECT_EQ(With<s32>(HERO + 0x443c, 9999999)[Valid], 1);
	EXPECT_EQ(With<u8>(HERO + 0x444c, 5)[Valid], 1);

	GuestMemory event = Playing();
	event.Put(FLAGS, 0x8000u);
	event.Put<u8>(0x9c6e74, 1);
	EXPECT_EQ(event.Read(GAME)[Valid], 1) << "the gauge of the changed hero stays";
}

TEST(Onimusha3, KnowsTheRoomsOfTheMap)
{
	EXPECT_EQ(RoomsOf(Playing().Read(GAME)), (Values{2, 1, 3, 0, 0}));
	EXPECT_EQ(RoomsOf(With<u16>(AREA, 0x203)), (Values{2, 1, 2, 3, 0})) << "one is where one is even without a mark";
	Frame f = With<u16>(AREA, 0x101);
	EXPECT_EQ(f[Scene], 0);
	EXPECT_EQ(RoomsOf(f), (Values{2, 3, 0, 0, 0}));
	for (const u16 area : {0x300, 0x999})
	{
		f = With<u16>(AREA, area);
		EXPECT_EQ(f[Valid], 1);
		EXPECT_EQ(f[Scene], SAMURAI_NO_MAP) << std::hex << area;
		EXPECT_EQ(RoomsOf(f), Values(5));
	}
	GuestMemory other = Playing();
	PutAreas(other, {{0x202, 0xbf}});
	EXPECT_EQ(other.Read(GAME)[Scene], 15);
	for (const u16 none : {0xc0, 0xaf, 0})
	{
		PutAreas(other, {{0x202, none}});
		f = other.Read(GAME);
		EXPECT_EQ(f[Scene], SAMURAI_NO_MAP);
		EXPECT_EQ(RoomsOf(f), Values(5)) << none;
	}
	PutAreas(other, {{0x201, 0xb1}});
	other.Put<u16>(0x4d8be0 - 10, 0xb1);
	EXPECT_EQ(other.Read(GAME)[Scene], SAMURAI_NO_MAP) << "not in the list, and what is before the list means nothing";

	// Some areas are two parts of one.
	for (const auto& [here, there] : {std::pair<u16, u16>{0x410, 0x400}, {0x413, 0x403}, {0x805, 0x80c}, {0x80c, 0x805}})
	{
		GuestMemory mem = Playing();
		PutAreas(mem, {{0x700, 0xb3}, {here, 0xb3}, {there, 0xb3}});
		mem.Put(AREA, here);
		EXPECT_EQ(RoomsOf(mem.Read(GAME), 4), (Values{2, 3, 3, 0})) << std::hex << here;
	}
	GuestMemory back = Playing();
	PutAreas(back, {{0x400, 0xb3}, {0x410, 0xb3}});
	back.Put<u16>(AREA, 0x400);
	EXPECT_EQ(RoomsOf(back.Read(GAME), 3), (Values{3, 2, 0}));
}

TEST(Onimusha3, KnowsTheAreasThatHaveTheMapOfOthers)
{
	const auto scene = [](u8 hero, u16 area, u16 listed) {
		GuestMemory mem = Playing();
		mem.Put(HERO + 2, hero);
		mem.Put(AREA, area);
		PutAreas(mem, {{listed, 0xb4}});
		return mem.Read(GAME)[Scene];
	};
	EXPECT_EQ(scene(1, 0x91a, 0x91c), 4 | 1 << SAMURAI_HERO_SHIFT);
	EXPECT_EQ(scene(0, 0x91a, 0x91c), SAMURAI_NO_MAP);
	for (const u16 area : {0x50, 0x55, 0x59, 0x5b, 0x70, 0x73, 0x75, 0x76})
	{
		const u16 other = (area & 0xf0) << 4 | (area & 15);
		EXPECT_EQ(scene(3, area, other), 4 | 3 << SAMURAI_HERO_SHIFT) << std::hex << area;
		EXPECT_EQ(scene(2, area, other), SAMURAI_NO_MAP | 2 << SAMURAI_HERO_SHIFT);
	}
	for (const u16 area : {0x4f, 0x56, 0x58, 0x5c, 0x6f, 0x74, 0x77})
		EXPECT_EQ(scene(3, area, (area & 0xf0) << 4 | (area & 15)), SAMURAI_NO_MAP | 3 << SAMURAI_HERO_SHIFT) << std::hex << area;
}

TEST(Onimusha3, HasARoomThatIsAnotherOneForJacques)
{
	GuestMemory mem = Playing();
	PutAreas(mem, {{0x910, 0xba}, {0x91a, 0xba}, {0x91c, 0xba}});
	mem.Put(VISITED, std::array<u8, 3>{0x30, 0x10, 0x30});
	mem.Put<u16>(AREA, 0x910);
	EXPECT_EQ(RoomsOf(mem.Read(GAME), 4), (Values{3, 1, 2, 0}));
	mem.Put<u8>(HERO + 2, 1);
	EXPECT_EQ(RoomsOf(mem.Read(GAME), 4), (Values{3, 2, 2, 0}));
	mem.Put<u8>(VISITED - 1, 0x30);
	PutAreas(mem, {{0x910, 0xba}, {0x91a, 0xba}});
	EXPECT_EQ(RoomsOf(mem.Read(GAME), 3), (Values{3, 0, 0})) << "the other one is not in the list";
}

TEST(Onimusha3, HasHisPlaceAsTheMapHasIt)
{
	struct Entry
	{
		u16 area;
		s16 turn;
		float x, z, below, from;
	};
	const auto read = [](std::vector<Entry> entries, s16 angle = 1024) {
		GuestMemory mem = Playing();
		entries.push_back({0xffff, 0, 0, 0, 0, 0});
		for (u32 i = 0; i < entries.size(); i++)
			mem.Put(MOVED + i * 20, entries[i]);
		mem.Put(HERO + 0xe2, angle);
		const Frame f = mem.Read(GAME);
		return Values{f[East], f[North], f[Facing]};
	};
	EXPECT_EQ(read({}), (Values{1200, -450, 90}));
	EXPECT_EQ(read({}, 0), (Values{1200, -450, 180}));
	EXPECT_EQ(read({}, -1024), (Values{1200, -450, 270}));
	EXPECT_EQ(read({}, 2048), (Values{1200, -450, 0}));
	EXPECT_EQ(read({}, 2049), (Values{1200, -450, 0})) << "a full turn is none";
	// The height decides, or the place down, or the one across. The lower end belongs to it.
	EXPECT_EQ(read({{0x202, 0, 100, 20, 90, 30}}), (Values{1300, -430, 90}));
	EXPECT_EQ(read({{0x202, 0, 100, 20, 30, 0}}), (Values{1200, -450, 90}));
	EXPECT_EQ(read({{0x1202, 0, 100, 20, -400, -500}}), (Values{1300, -430, 90}));
	EXPECT_EQ(read({{0x2202, 0, 100, 20, 9999, 1200}}), (Values{1300, -430, 90}));
	EXPECT_EQ(read({{0x201, 0, 100, 20, 100, 0}}), (Values{1200, -450, 90})) << "another area";
	EXPECT_EQ(read({{0x202, 0, 1, 2, 100, 0}, {0x202, 0, 100, 20, 100, 0}}), (Values{1300, -430, 90})) << "the last one counts";
	EXPECT_EQ(read({{0xffff, 0, 0, 0, 0, 0}, {0x202, 0, 100, 20, 100, 0}}), (Values{1200, -450, 90})) << "behind the end of the list";
	// A turn is for the whole area.
	EXPECT_EQ(read({{0x202, 1024, 7, 8, 600, 500}}), (Values{-450, -1200, 0}));
	EXPECT_EQ(read({{0x202, 1024, 7, 8, 600, 0}, {0x202, 0, 9, 9, 600, 500}}), (Values{-443, -1192, 0}));

	GuestMemory broken = Playing();
	broken.Put(MOVED, Entry{0x202, 0, NOT_A_NUMBER, 8, 600, 0});
	broken.Put<u16>(MOVED + 20, 0xffff);
	ExpectInvalid(broken, GAME, "not a place");

	GuestMemory endless = Playing();
	for (u32 i = 0; i < 200; i++)
		endless.Put(MOVED + i * 20, Entry{0x202, 0, float(i), 0, 100, 0});
	EXPECT_EQ(endless.Read(GAME)[East], 1200 + 63);
}

TEST(Onimusha3, HasTheWeaponsOfTheHeroAlone)
{
	GuestMemory mem = Playing();
	Values expected(SAMURAI_ARMS);
	expected[0] = 1;
	expected[1] = 1 | 2 << 1 | 650 << 4;
	EXPECT_EQ(PointsOf(mem.Read(GAME), SAMURAI_ARM, SAMURAI_ARMS), expected);
	mem.Put<s16>(ARMS + 0x50 + 4, -4);
	mem.Put<u8>(ARMS + 0x50 + 6, 200);
	EXPECT_EQ(mem.Read(GAME)[Points + SAMURAI_ARM + 1], 1 | 7 << 1);

	mem.Put<u8>(HERO + 2, 1);
	expected = Values(SAMURAI_ARMS);
	expected[10] = 1 | 9 << 4;
	EXPECT_EQ(PointsOf(mem.Read(GAME), SAMURAI_ARM, SAMURAI_ARMS), expected);

	for (u32 thing = 0xf0; thing < 0x130; thing++)
		PutThing(mem, thing, {1, 1, 1, 1});
	constexpr s32 whose[SAMURAI_ARMS] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 2, 2, 3, 2, 2};
	for (const u8 hero : {0, 1, 2, 3, 4})
	{
		mem.Put(HERO + 2, hero);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Scene] >> SAMURAI_HERO_SHIFT, hero % 4);
		for (u32 i = 0; i < SAMURAI_ARMS; i++)
			EXPECT_EQ(f[Points + SAMURAI_ARM + i] & 1, whose[i] == hero % 4) << u32(hero) << " " << i;
	}
	constexpr u32 things[SAMURAI_ARMS] = {0xf0, 0xf4, 0xf5, 0xf6, 0xf1, 0xf2, 0xf3, 0xf7, 0xf8, 0xf9, 0x100, 0x101, 0x102, 0x103, 0x104, 0x105, 0x110, 0x111, 0x120, 0x112, 0x113};
	for (u32 i = 0; i < SAMURAI_ARMS; i++)
	{
		GuestMemory one = Playing();
		for (const u32 thing : {0xf0, 0xf4, 0x100})
			PutThing(one, thing, {});
		one.Put<u8>(HERO + 2, whose[i]);
		PutThing(one, things[i], {1, 1, 1, 1});
		const Frame f = one.Read(GAME);
		for (u32 other = 0; other < SAMURAI_ARMS; other++)
			EXPECT_EQ(f[Points + SAMURAI_ARM + other] & 1, other == i) << i;
	}
}

TEST(Onimusha3, CountsArrowsAndGrenades)
{
	Frame f = Playing().Read(GAME);
	EXPECT_EQ(f[Special], 2);
	EXPECT_EQ(f[Clip], 12);
	EXPECT_EQ(PointsOf(f, SAMURAI_SHOT, SAMURAI_GRENADES), (Values{99, 12, 0, 0, 0, 0}));
	EXPECT_EQ(With<u8>(HERO + 0x44da, 0xff)[Clip], -1);
	EXPECT_EQ(With<u8>(HERO + 0x444e, 4)[Special], 5);
	EXPECT_EQ(With<u8>(HERO + 0x444e, 5)[Special], 0);
	EXPECT_EQ(With<u8>(HERO + 2, 1)[Special], 0);
	f = With<u8>(HERO + 2, 2);
	EXPECT_EQ(f[Special], s32(SAMURAI_GRENADES));
	EXPECT_EQ(PointsOf(f, SAMURAI_SHOT, SAMURAI_GRENADES), (Values{0, 0, 0, 0, 0, 6}));
}

TEST(Onimusha3, HasTheThingsOfTheHeroAndTheSharedOnes)
{
	EXPECT_EQ(PointsOf(Playing().Read(GAME), SAMURAI_THING, 4), (Values{0x160 << 16 | 3, 0x180 << 16 | 4, 0x181 << 16 | 2, 0}));
	EXPECT_EQ(PointsOf(With<u8>(HERO + 2, 1), SAMURAI_THING, 5), (Values{0x160 << 16 | 5, 0x17f << 16 | 1, 0x180 << 16 | 4, 0x181 << 16 | 2, 0}));

	GuestMemory all = Playing();
	for (u32 thing = 0; thing < 0x200; thing++)
		PutThing(all, thing, {1, 0, 0, 0});
	Values things = PointsOf(all.Read(GAME), SAMURAI_THING, SAMURAI_THINGS), expected;
	for (const auto& [from, to] : {std::pair{0x160, 0x16e}, {0x170, 0x173}, {0x177, 0x177}, {0x17f, 0x1ad}, {0x1e2, 0x1e7}})
	{
		for (s32 thing = from; thing <= to; thing++)
			expected.push_back(thing << 16 | 1);
	}
	// There is no room for all of them. Those behind come up as the first ones go.
	for (size_t i = 0; i + SAMURAI_THINGS < expected.size(); i++)
	{
		PutThing(all, expected[i] >> 16, {});
		things.push_back(all.Read(GAME)[Points + SAMURAI_THING + SAMURAI_THINGS - 1]);
	}
	EXPECT_EQ(things, expected);
}

// ---- The game's own gauge ----

TEST(Onimusha3, TakesTheStepsOfItsGaugeAway)
{
	constexpr struct
	{
		u32 at, shown, hidden;
	} words[] = {{0x1f339c, 0x0c07cd4c, 0}, {0x1f3d18, 0x0c07cffc, 0}, {0x1f3e90, 0x14600034, 0x1000004d}, {0x1f44e0, 0x14600227, 0x100002b8}, {0x1f5728, 0x100000ea, 0x100000f1}, {0x1a409c, 0x0c08a068, 0}};
	GuestMemory mem = Playing();
	for (const auto& word : words)
		mem.Put(word.at, word.shown);
	ExpectTheReaderDoesNotNotice(GAME, mem.Bytes());

	const u32 items = Bit(Item::Health) | Bit(Item::Magic) | Bit(Item::Energy) | Bit(Item::Ammunition);
	for (const bool clock : {true, false})
	{
		GuestMemory some = mem;
		for (const auto& word : words)
		{
			if ((word.at == 0x1a409c) == clock)
				some.Put(word.at, word.hidden);
		}
		std::vector<u8> changed = mem.Bytes();
		OwnDisplay one;
		EXPECT_TRUE(one.Update(GAME, changed, clock ? Bit(Item::Clock) : items, false));
		EXPECT_EQ(changed, some.Bytes()) << clock;
	}

	std::vector<u8> memory = mem.Bytes();
	OwnDisplay display;
	EXPECT_FALSE(display.Update(GAME, memory, items & ~Bit(Item::Health), false)) << "they hang together";
	EXPECT_TRUE(display.Update(GAME, memory, items, false));

	OwnDisplay loaded = AfterLoading();
	EXPECT_TRUE(loaded.Update(GAME, memory, 0, false));
	EXPECT_EQ(memory, mem.Bytes()) << "a state that was saved with it off";

	mem.Put<u32>(0x1f44e0, 0);
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), items, false)) << "another program";
	EXPECT_EQ(mem.Read(GAME)[Valid], 1);
}

// ---- Pictures ----

namespace
{
	constexpr u32 FILES = 1187680, FILES_SIZE = 9888, FILES_CRC = 0x57483db1;
	constexpr u32 MAP_FILE = 596, GAUGES = 7, LETTERS = 9;
	constexpr u32 FIRST_ROOM = 0xc0, ROOM_SIZE = 0x1900, PIECES = 0x12cc0, AREAS_OF_MAP = 0x130b0;

	/// The form of a map with two rooms: a triangle for area 0x205, and a square with one line for 0x201. One piece belongs to the first
	/// room, and one to both.
	std::vector<u8> MapForm()
	{
		std::vector<u8> form(AREAS_OF_MAP + 24);
		Set(form, 0, std::array<float, 4>{100, 0, 200, 2});
		Set(form, 16, std::array<float, 4>{-100, 0, 0, 2});
		Set(form, 32, std::array<float, 4>{0, 0, 0, .5f});
		const auto corner = [&](u32 room, u32 i, float x, float z) { Set(form, FIRST_ROOM + room * ROOM_SIZE + 8 + i * 12, std::array<float, 3>{x, 5, z}); };
		Set(form, FIRST_ROOM, std::array<u16, 4>{3, 1, 0, 0});
		corner(0, 0, 0, 0);
		corner(0, 1, 10, 0);
		corner(0, 2, 0, 10);
		Set(form, FIRST_ROOM + 8 + 3 * 12, std::array<u16, 4>{0, 1, 2, 0});
		Set(form, FIRST_ROOM + ROOM_SIZE, std::array<u16, 4>{4, 0, 1, 1});
		corner(1, 0, 0, 0);
		corner(1, 1, 20, 0);
		corner(1, 2, 0, 20);
		corner(1, 3, 20, 20);
		Set(form, FIRST_ROOM + ROOM_SIZE + 8 + 4 * 12, std::array<u16, 6>{0, 1, 2, 3, 1, 3});
		Set(form, PIECES, std::array<s16, 9>{0x1205, 1, 2, 3, 4, 5, 6, 4, 2});
		Set(form, PIECES + 18, std::array<s16, 9>{0x205, 11, 12, 13, 14, 15, 16, 0, 1});
		Set(form, AREAS_OF_MAP, std::array<u16, 12>{0x205, 0x201});
		return form;
	}

	std::vector<u8> Ground()
	{
		OnimushaStill still(16, 16);
		still.Bits(1, 1).Same();
		return still.Bytes();
	}
	std::vector<u8> TheMap(const std::vector<u8>& form)
	{
		return OnimushaPacked(OnimushaLinked({{0x1010e8f, OnimushaPictures({{16, 16, 8}, {32, 8, 8}, {8, 8, 8}})}, {8, form}, {0x27, Ground()}}));
	}

	constexpr u16 SWORDS[] = {264, 53, 54, 55, 681, 960, 971, 640, 962, 770, 323, 968, 771, 779, 1072, 1073, 615, 634, 675, 633, 511};
	constexpr u16 WHIPS[] = {1074, 373, 667, 964, 977, 568, 965, 896, 73, 967, 969, 776}, HERS[] = {700, 722, 122, 721, 723}, HIS[] = {455};
	constexpr u16 THINGS_OF_ALL[] = {666, 616, 617, 674, 207, 662, 781, 782, 783, 556, 636, 325, 206, 509, 508, 777, 774, 780, 769, 208, 659, 597, 348, 731, 668, 200,
		869, 815, 933, 741, 456, 635, 724, 454, 663, 638, 929, 873, 930, 816, 936, 753, 418, 980, 903, 310, 773, 897, 826, 898, 307, 483, 555, 767, 899, 768, 1085, 1086, 1087};

	using Files = std::map<u32, std::vector<u8>>;
	Files AllFiles()
	{
		Files files;
		const std::vector<u8> icon = OnimushaPictures({{256, 128, 8}});
		for (const std::span<const u16> some : {std::span<const u16>(SWORDS), std::span<const u16>(WHIPS), std::span<const u16>(HERS), std::span<const u16>(HIS), std::span<const u16>(THINGS_OF_ALL)})
		{
			for (const u16 number : some)
				files[number] = icon;
		}
		files[MAP_FILE] = TheMap(MapForm());
		std::vector<u8> gauges = OnimushaPictures({{256, 128, 4}});
		// Ten sets of colours, of which the first one is there already.
		const size_t colours = gauges.size() - 64;
		for (u32 set = 1; set < 10; set++)
			gauges.insert(gauges.end(), gauges.begin() + colours, gauges.begin() + colours + 64);
		Set(gauges, 16 + 16 + 4, u32(640));
		for (u32 set = 0; set < 10; set++)
			gauges[colours + set * 64] = u8(set);
		files[GAUGES] = OnimushaPacked(OnimushaLinked({{0xe80, gauges}}));
		files[LETTERS] = OnimushaLinked({{0x20a80, OnimushaPictures({{16, 32, 4}})}});
		return files;
	}
	Collector FromDisc(const Files& files, s32 scene = 1, size_t limit = SIZE_MAX)
	{
		Collector out{.limit = limit};
		PublishDisc(GAME, OnimushaDisc(FILES, FILES_SIZE, FILES_CRC, {files.begin(), files.end()}).Reader(), out.Sink(), scene);
		return out;
	}
	void ExpectNear(const std::vector<float>& a, const std::vector<float>& b)
	{
		ASSERT_EQ(a.size(), b.size());
		for (size_t i = 0; i < a.size(); i++)
			EXPECT_NEAR(a[i], b[i], .001f) << i;
	}
	constexpr const char* OF_THE_MAP = "rooms outlines floors pieces ground sheet0 sheet1 sheet2 ";
	constexpr const char* LASTING = "stones signs bars letters thingnumbers things ", *OF_ALL = "frame arms stones signs bars letters thingnumbers things ";
} // namespace

TEST(Onimusha3, HasThePicturesOfTheMapAndTheHero)
{
	const Files files = AllFiles();
	Collector out = FromDisc(files);
	ASSERT_EQ(NamesOf(out), std::string(OF_THE_MAP) + OF_ALL);
	EXPECT_EQ(Named(out, "ground").width, 16);
	EXPECT_EQ(Named(out, "sheet0").width, 16);
	EXPECT_EQ(Named(out, "sheet1").width, 32);
	EXPECT_EQ(Named(out, "sheet2").width, 8);
	EXPECT_EQ(Named(out, "letters").height, 32);
	EXPECT_EQ(Named(out, "arms").height, 4 * 104);
	EXPECT_EQ(Named(out, "things").height, 10 * 104);
	const std::vector<float> numbers = NumbersOf(Named(out, "thingnumbers"));
	ASSERT_EQ(numbers.size(), std::size(THINGS_OF_ALL));
	EXPECT_EQ(numbers.front(), 0x160);
	EXPECT_EQ(numbers.back(), 0x1e7);
	EXPECT_TRUE(std::ranges::is_sorted(numbers));

	// The red part of the first colour is the number of the set.
	const auto set = [](const Picture& p) { return *std::ranges::find(p.pixels, 0xff55u, [](u32 c) { return c & 0xffff; }) >> 16 & 255; };
	EXPECT_EQ(set(Named(out, "stones")), 8u);
	EXPECT_EQ(set(Named(out, "signs")), 3u);
	EXPECT_EQ(set(Named(out, "bars")), 2u);
	for (const auto& [hero, frame, rows] : {std::tuple{0, 6u, 4}, {1, 0u, 2}, {2, 7u, 1}, {3, 7u, 1}})
	{
		out = FromDisc(files, SAMURAI_NO_MAP | hero << SAMURAI_HERO_SHIFT);
		ASSERT_EQ(NamesOf(out), OF_ALL) << "there is no map";
		EXPECT_EQ(set(Named(out, "frame")), frame) << hero;
		EXPECT_EQ(Named(out, "arms").height, rows * 104) << hero;
	}
	EXPECT_TRUE(FromDisc(files, 1 | 4 << SAMURAI_HERO_SHIFT).pictures.empty()) << "nobody";
	EXPECT_TRUE(FromDisc(files, 2).pictures.empty()) << "the file of this map is empty";
	for (size_t limit = 1; limit < 16; limit++)
		EXPECT_EQ(FromDisc(files, 1, limit).pictures.size(), limit) << "it stops with the first one that nobody takes";
}

TEST(Onimusha3, LoadsWhatEverySceneHasOnItsOwnAndInTheOrderOfTheDisc)
{
	const Files files = AllFiles();
	Disc disc = OnimushaDisc(FILES, FILES_SIZE, FILES_CRC, {files.begin(), files.end()});
	const SectorReader read = disc.Reader();
	Collector scene, lasting;
	std::vector<u32> sectors;
	EXPECT_EQ(AllParts(GAME), DISC_PART | LASTING_PART);
	ASSERT_TRUE(PublishDisc(GAME, read, scene.Sink(), 1, DISC_PART));
	EXPECT_EQ(NamesOf(scene), std::string(OF_THE_MAP) + "frame arms ");
	ASSERT_TRUE(PublishDisc(GAME, [&](u32 sector, std::span<u8> dest) { return sectors.push_back(sector), read(sector, dest); }, lasting.Sink(), 1, LASTING_PART));
	EXPECT_EQ(NamesOf(lasting), LASTING);
	EXPECT_EQ(Named(lasting, "things").pixels, Named(FromDisc(files), "things").pixels);
	// The list, the gauges, the letters, and then the things.
	ASSERT_EQ(sectors.size(), 3 + std::size(THINGS_OF_ALL));
	EXPECT_TRUE(std::ranges::is_sorted(sectors.begin() + 3, sectors.end()));
	EXPECT_FALSE(PublishDisc(Game::GranTurismo4, read, lasting.Sink(), 1, LASTING_PART)) << "a game without such a part";
}

TEST(Onimusha3, HasTheFormOfTheMap)
{
	const Collector out = FromDisc(AllFiles());
	ASSERT_EQ(NamesOf(out), std::string(OF_THE_MAP) + OF_ALL);
	// The rooms go by the numbers of their areas, not as in the file.
	ExpectNear(NumbersOf(Named(out, "rooms")), {256 - 40, 224, .4f, .466667f, 256 + 40, 224 + 93.33333f, .4f, .466667f});
	ExpectNear(NumbersOf(Named(out, "outlines")), {0, 224, 224, 224, 233.33333f});
	ExpectNear(NumbersOf(Named(out, "floors")),
		{0, 216, 224, 224, 224, 216, 233.33333f, 0, 224, 224, 216, 233.33333f, 224, 233.33333f, 1, 296, 317.33333f, 300, 317.33333f, 296, 322});
	ExpectNear(NumbersOf(Named(out, "pieces")), {2, 0, 1, 11, 12, 13, 14, 15, 16, 3, 1, 2, 1, 2, 3, 4, 5, 6});
}

TEST(Onimusha3, LeavesPiecesOutForHeihachi)
{
	std::vector<u8> form = MapForm();
	Set(form, 28, 30.f);
	for (s16 i = 0; i < 30; i++)
		Set(form, PIECES + i * 18, std::array<s16, 9>{0x205, i});
	Files files = AllFiles();
	files[MAP_FILE] = TheMap(form);
	for (const u32 hero : {0, 1, 2, 3})
	{
		const std::vector<float> pieces = NumbersOf(Named(FromDisc(files, 1 | hero << SAMURAI_HERO_SHIFT), "pieces"));
		std::vector<float> places, expected;
		for (size_t i = 0; i < pieces.size(); i += 9)
			places.push_back(pieces[i + 3]);
		for (int i = 0; i < 30; i++)
		{
			if (hero != 3 || (i != 13 && i != 14 && i != 28))
				expected.push_back(i);
		}
		EXPECT_EQ(places, expected) << hero;
	}
}

TEST(Onimusha3, RefusesADamagedMap)
{
	const auto with = [](auto change) {
		std::vector<u8> form = MapForm();
		change(form);
		Files files = AllFiles();
		files[MAP_FILE] = TheMap(form);
		return FromDisc(files).pictures.size();
	};
	EXPECT_EQ(with([](auto&) {}), 16u);
	EXPECT_EQ(with([](auto& f) { f.pop_back(); }), 0u);
	EXPECT_EQ(with([](auto& f) { Set(f, 12, 0.f); }), 0u);
	EXPECT_EQ(with([](auto& f) { Set(f, 44, 0.f); }), 0u);
	EXPECT_EQ(with([](auto& f) { Set(f, 44, 1.f); }), 0u);
	EXPECT_EQ(with([](auto& f) { Set(f, FIRST_ROOM, u16(ROOM_SIZE / 12)); }), 0u) << "more corners than there is room for";
	EXPECT_EQ(with([](auto& f) { Set(f, FIRST_ROOM + 6, u16(ROOM_SIZE / 4)); }), 0u);
	EXPECT_EQ(with([](auto& f) { Set(f, 12, 1e9f); }), 16u) << "as many as there can be";
	EXPECT_EQ(with([](auto& f) { Set(f, 28, 1e9f); }), 16u);

	Files files = AllFiles();
	files[MAP_FILE] = OnimushaPacked(OnimushaLinked({{8, MapForm()}, {0x27, Ground()}}));
	EXPECT_EQ(NamesOf(FromDisc(files)), "rooms outlines floors pieces ground ");
}
