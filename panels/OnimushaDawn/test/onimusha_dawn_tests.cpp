// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "panels/OnimushaDawn/Layout.h"
#include "GamePanelTestSupport.h"
#include "OnimushaTestSupport.h"
#include "GamePanels/OnimushaFiles.h"

#include <algorithm>
#include <initializer_list>
#include <map>
#include <numbers>
#include <string>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::OnimushaDawn;
	constexpr u32 FLAGS = 0x81cebc, PLAYERS = 0x68b3d0, PLAYED = 0x8d6c1c, RECORDS = 0x919e20, ADDED = 0x921760, THINGS = 0x91b000, FIRST_THING = THINGS + 0x9c;
	constexpr u32 SOKI = 0x801c60, OHATSU = 0x805900, MAP = 0x91a100, FORM = 0x658770, AREA = 0x7e6ac4, LEVELS = 0x4e0d04, STEP = 0x8095a0, GAUGE = 0x8d6cc0;

	struct Person
	{
		u16 health, most_health, level, magic, most_magic, power, most_power;
	};

	void PutPerson(GuestMemory& mem, u32 at, u8 who, const Person& p, u16 arm, std::array<float, 3> place, s16 angle)
	{
		mem.Put<u8>(at, 2);
		mem.Put(at + 0x20, place);
		mem.Put(at + 0xc2, angle);
		mem.Put(at + 0x29d0, who);
		const u32 record = RECORDS + who * 100;
		mem.Put(record, p);
		mem.Put<u32>(record + 0x18, 1000 * p.level - 100);
		mem.Put<u32>(record + 0x24, 0x800000);
		mem.Put<u16>(record + 0x44, 60 * who + 5);
		mem.Put<u16>(record + 0x58, who << 8 | arm);
		mem.Put(record + 0x5f, who);
	}
	void PutThing(GuestMemory& mem, u32 place, u16 kind, u8 count, u8 level = 0)
	{
		mem.Put(FIRST_THING + place * 8, std::array<u8, 2>{u8(count << 1 | (count > 0)), level});
		mem.Put(FIRST_THING + place * 8 + 4, kind);
	}

	/// Soki with Ohatsu on a map that they have found.
	GuestMemory Playing()
	{
		GuestMemory mem;
		mem.Put<u8>(STEP, 3);
		mem.Put<u32>(0x68bf18, RECORDS);
		mem.Put<u32>(0x8dbb34, THINGS);
		mem.Put(PLAYERS, std::array<u32, 2>{SOKI, OHATSU});
		PutPerson(mem, SOKI, 0, {3000, 4000, 42, 700, 1000, 100, 2000}, 29, {1100, 50, 2100}, 2047);
		PutPerson(mem, OHATSU, 2, {900, 1000, 7, 500, 500, 0, 600}, 3, {1200, 50, 2000}, 1024);
		mem.Put<u32>(RECORDS + 0x10, 41690);
		mem.Put<u32>(0x8dde4c, 1234);
		for (u32 level = 0; level <= 101; level++)
			mem.Put(LEVELS + level * 12, 1000 * level);
		mem.Put<u8>(GAUGE + 0xd7, 2);
		mem.Put<u8>(GAUGE + 0x220 + 0xd7, 7);
		mem.Put<u8>(0x8d6eb9, 1);
		PutThing(mem, 5, 29, 1, 9);
		PutThing(mem, 125, 0x203, 1, 2);
		PutThing(mem, 480, 0x950, 30);
		PutThing(mem, 481, 0x900, 15);
		PutThing(mem, 483, 0x902, 1);
		PutThing(mem, 582 + 6, 0xa06, 1);
		mem.Put<s16>(MAP + 4, 8);
		mem.Put<u16>(0x65a140 + 16, 11995 + 7);
		mem.Put<u16>(0x65a270 + 16, 0xa06);
		mem.Put<u32>(MAP + 0x10 + 8 * 128, 0x80000001);
		mem.Put<u32>(MAP + 0x10 + 8 * 128 + 31 * 4, 6);
		mem.Put(MAP + 0x1f98, std::array<float, 2>{.5f, .25f});
		mem.Put<u32>(MAP + 0x1fb8, FORM);
		mem.Put(FORM + 4, std::array<float, 4>{1000, 2000, 2000, 3000});
		mem.Put(FORM + 20, std::array<s16, 4>{100, 200, 300, 400});
		mem.Put<u16>(AREA, 0x451);
		return mem;
	}

	using Values = std::vector<s32>;
	Values PointsOf(const Frame& f, u32 from, u32 count) { return {&f[Points + from], &f[Points + from] + count}; }
	Values HeroOf(const Frame& f, u32 which) { return PointsOf(f, DAWN_HERO + which * DAWN_HERO_SIZE, DAWN_HERO_SIZE); }
	constexpr s32 PlaceOf(u32 x, u32 y, u32 angle) { return s32(1 | angle << 1 | x * 4 << 10 | y * 4 << 21); }
	constexpr s32 Both(s32 low, s32 high) { return low | high << 16; }
	s32 SceneOf(s32 map, s32 one, s32 arm, s32 other = DAWN_NOBODY, s32 others = 0)
	{
		return map | (one | arm << 3) << DAWN_WHO_SHIFT | (other | others << 3) << (DAWN_WHO_SHIFT + DAWN_WHO_BITS);
	}
	template <typename T>
	Frame With(u32 address, T value)
	{
		GuestMemory mem = Playing();
		mem.Put(address, value);
		return mem.Read(GAME);
	}
} // namespace

TEST(OnimushaDawn, IsOnTwoDiscs)
{
	EXPECT_EQ(Identify("SLUS-21180", 0xFE44479E), GAME);
	EXPECT_EQ(Identify("SLUS-21362", 0xFFDE85E9), GAME);
}

TEST(OnimushaDawn, ReadsBothHeroes)
{
	GuestMemory mem = Playing();
	Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Scene], SceneOf(7, 0, 29, 2, 3));
	EXPECT_EQ(f[Health], 3000);
	EXPECT_EQ(f[Capacity], 4000);
	EXPECT_EQ(f[Held], 0);
	EXPECT_EQ(HeroOf(f, 0), (Values{Both(3000, 4000), Both(700, 1000), Both(100, 2000), 42 | 10 << 8 | 2 << 16, PlaceOf(150, 225, 0), 100}));
	EXPECT_EQ(HeroOf(f, 1), (Values{Both(900, 1000), Both(500, 500), Both(0, 600), 7 | 3 << 8 | 7 << 16, PlaceOf(200, 200, 90), 100}));

	mem.Put<u8>(PLAYED, 1);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Scene], SceneOf(7, 0, 29, 2, 3)) << "it needs no other pictures";
	EXPECT_EQ(f[Held], 1);
	EXPECT_EQ(f[Health], 900);
	EXPECT_EQ(HeroOf(f, 0)[0], Both(900, 1000));
	EXPECT_EQ(HeroOf(f, 1)[0], Both(3000, 4000));
	mem.Put<u8>(PLAYED, 0);

	// What they wear adds to the most there can be, and one thing leaves them hardly any health.
	mem.Put(ADDED + 0x1cc, std::array<u16, 3>{200, 30, 4});
	f = mem.Read(GAME);
	EXPECT_EQ(PointsOf(f, DAWN_HERO, 3), (Values{Both(3000, 4200), Both(700, 1030), Both(100, 2004)}));
	EXPECT_EQ(HeroOf(f, 1)[0], Both(900, 1000));
	mem.Put<u32>(ADDED + 2 * 0x200 + 0x1d4, 4);
	EXPECT_EQ(HeroOf(mem.Read(GAME), 1)[0], Both(1, 1));
	mem.Put(ADDED + 0x1cc, std::array<u16, 3>{u16(-4000), u16(-1000), u16(-2000)});
	EXPECT_EQ(PointsOf(mem.Read(GAME), DAWN_HERO, 3), (Values{Both(1, 1), Both(1, 1), Both(1, 1)}));

	EXPECT_EQ(HeroOf(With<u32>(RECORDS + 0x24, 0), 0)[2], 0) << "he cannot change yet";
	mem = Playing();
	mem.Put<u16>(RECORDS + 0x44, 0xffff);
	PutThing(mem, 0xffff, 29, 1, 8);
	EXPECT_EQ(HeroOf(mem.Read(GAME), 0)[3], 42 | 1 << 8 | 2 << 16) << "a weapon that is nowhere";
	EXPECT_EQ(HeroOf(With<u8>(FIRST_THING + 5 * 8 + 1, 200), 0)[3], 42 | 99 << 8 | 2 << 16);
	EXPECT_EQ(HeroOf(With<u8>(GAUGE + 0xd7, 9), 0)[3], 42 | 10 << 8 | 1 << 16);
	EXPECT_EQ(HeroOf(With<u16>(RECORDS + 4, 99), 0)[5], 99000 - 41900);
	EXPECT_EQ(HeroOf(With<u16>(RECORDS + 4, 100), 0)[5], 0) << "no level comes after the last";
	EXPECT_EQ(HeroOf(With<u32>(RECORDS + 0x18, 50000), 0)[5], 0) << "enough for the next one";
}

TEST(OnimushaDawn, CanBeAlone)
{
	GuestMemory mem = Playing();
	mem.Put<u32>(PLAYERS + 4, 0);
	mem.Put<u8>(0, 2);
	mem.Put<u8>(0x29d0, 2);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Scene], SceneOf(7, 0, 29));
	EXPECT_EQ(HeroOf(f, 1), Values(DAWN_HERO_SIZE));
	for (const u8 state : {0, 1, 4})
		EXPECT_EQ(With(OHATSU, state)[Scene], SceneOf(7, 0, 29)) << u32(state);
	EXPECT_EQ(With<u8>(OHATSU, 3)[Scene], SceneOf(7, 0, 29, 2, 3));
	EXPECT_EQ(With<u8>(OHATSU + 0x29d0, 5)[Scene], SceneOf(7, 0, 29));
	mem = Playing();
	mem.Put<u32>(PLAYERS, 0);
	mem.Put<u8>(PLAYED, 1);
	EXPECT_EQ(mem.Read(GAME)[Scene], SceneOf(7, DAWN_NOBODY, 0, 2, 3));
}

TEST(OnimushaDawn, HasNothingOutsideThePlay)
{
	const GuestMemory good = Playing();
	for (const u8 step : {0, 1, 2, 4})
		ExpectRejected(good, GAME, STEP, step, "it loads, or the stage is over");
	ExpectRejected(good, GAME, FLAGS, 0x02000000u, "a film");
	ExpectRejected(good, GAME, FLAGS, 0x02012000u, "a talk in the hideout");
	GuestMemory third = good;
	third.Put(PLAYERS + 8, SOKI);
	ExpectRejected(third, GAME, PLAYED, u8(2), "only two are on the way");
	ExpectRejected(good, GAME, 0x68bf18, 0u, "no records");
	ExpectRejected(good, GAME, 0x8dbb34, 0u, "no things");
	ExpectRejected(good, GAME, PLAYERS, 0u, "nobody to play");
	ExpectRejected(good, GAME, PLAYERS, 0xffffff00u, "a wild pointer");
	ExpectRejected(good, GAME, SOKI, u8(1), "he is not there yet");
	ExpectRejected(good, GAME, SOKI, u8(4), "he is gone");
	ExpectRejected(good, GAME, SOKI + 0x29d0, u8(5), "somebody else");
	ExpectRejected(good, GAME, RECORDS + 4, u16(0), "no level");
	ExpectRejected(good, GAME, RECORDS + 4, u16(101), "no level");
	ExpectRejected(good, GAME, RECORDS + 0x58, u16(0x11d), "the weapon of another one");
	ExpectRejected(good, GAME, RECORDS + 0x58, u16(64), "no weapon");
	EXPECT_EQ(With<u16>(RECORDS + 4, 100)[Valid], 1);
	EXPECT_EQ(With<u16>(RECORDS + 0x58, 63)[Valid], 1);

	for (const u32 flags : {0x02002000u, 0x0a000000u, 0x8a000006u, 0x0a002000u, 0x10u})
		EXPECT_EQ(With(FLAGS, flags)[Valid], 1) << "in a hideout, a menu or the map: " << std::hex << flags;
	EXPECT_EQ(With<u32>(0x8dbb34, 0xfffffff0)[Valid], 1) << "a wild pointer gives no things";
}

TEST(OnimushaDawn, HasTheMapThatTheyHaveFound)
{
	GuestMemory mem = Playing();
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Destination], 0xa06);
	Values rows(DAWN_ROWS);
	rows[0] = s32(0x80000001);
	rows[31] = 6;
	EXPECT_EQ(PointsOf(f, 0, DAWN_ROWS), rows);

	PutThing(mem, 582 + 6, 0xa06, 0);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Scene], SceneOf(DAWN_NO_MAP, 0, 29, 2, 3));
	EXPECT_EQ(f[Destination], 0);
	EXPECT_EQ(PointsOf(f, 0, DAWN_ROWS), Values(DAWN_ROWS));
	EXPECT_EQ(HeroOf(f, 0)[4], 0);
	EXPECT_EQ(HeroOf(f, 1)[4], 0);

	mem.Put<u16>(0x65a270 + 16, 0xffff);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Scene], SceneOf(7, 0, 29, 2, 3)) << "one that needs nothing";
	EXPECT_EQ(f[Destination], 0);
	EXPECT_EQ(PointsOf(f, 0, DAWN_ROWS), rows);
	PutThing(mem, 582 + 6, 0xa06, 1);
	mem.Put<u16>(0x65a270 + 16, 0x906);
	EXPECT_EQ(mem.Read(GAME)[Scene] & DAWN_NO_MAP, DAWN_NO_MAP) << "no map";

	mem.Put<u16>(0x65a270 + 16, 0xa06);
	for (const s16 none : {-1, 63})
	{
		mem.Put<u16>(0x65a140 + none * 2, 11995 + 7);
		mem.Put<u16>(0x65a270 + none * 2, 0xa06);
		mem.Put(MAP + 4, none);
		EXPECT_EQ(mem.Read(GAME)[Scene] & DAWN_NO_MAP, DAWN_NO_MAP);
	}
	for (const u16 file : {11994, 11995 + 63, 11995 + 64})
		EXPECT_EQ(With(0x65a140 + 16, file)[Scene] & DAWN_NO_MAP, DAWN_NO_MAP);

	GuestMemory other = Playing();
	other.Put<s16>(MAP + 4, 13);
	other.Put<u16>(0x65a140 + 26, 11995 + 12);
	other.Put<u16>(0x65a270 + 26, 0xffff);
	other.Put<u32>(MAP + 0x10 + 13 * 128, 5);
	f = other.Read(GAME);
	EXPECT_EQ(f[Scene] & DAWN_NO_MAP, 12);
	EXPECT_EQ(PointsOf(f, 0, DAWN_ROWS), Values(DAWN_ROWS)) << "the game does not show its parts";
}

TEST(OnimushaDawn, HasThePlaceOnTheMap)
{
	const auto read = [](float x, float z, s16 angle, s16 turn, u16 area = 0x451, float turned = 0) {
		GuestMemory mem = Playing();
		mem.Put(SOKI + 0x20, std::array<float, 3>{x, 50, z});
		mem.Put(SOKI + 0xc2, angle);
		mem.Put(MAP + 0x1fb4, turn);
		mem.Put(AREA, area);
		for (const u32 pointer : {0x68bf28, 0x68bfcc})
			mem.Put<u32>(pointer, 0x700000);
		mem.Put(0x700000 + 0x1bc, turned);
		mem.Put(0x658740, std::array<float, 3>{1100, 0, 2100});
		mem.Put(0x65d0c0, std::array<float, 3>{1100, 0, 2100});
		const u32 at = HeroOf(mem.Read(GAME), 0)[4];
		return Values{s32(at >> 12 & 511), s32(at >> 23), s32(at >> 1 & 511), s32(at & 1)};
	};
	EXPECT_EQ(read(1000, 2000, 0, 0), (Values{100, 200, 180, 1}));
	EXPECT_EQ(read(1100, 2100, 1024, 0), (Values{150, 225, 90, 1}));
	EXPECT_EQ(read(1100, 2200, -1024, 0), (Values{150, 250, 270, 1}));
	// A map that lies on its side takes the place down first.
	EXPECT_EQ(read(1100, 2200, 0, 0x400), (Values{200, 225, 90, 1}));
	EXPECT_EQ(read(1100, 2200, 0, 0x800), (Values{150, 250, 0, 1}));
	const Values out(4);
	EXPECT_EQ(read(799, 2000, 0, 0), out);
	EXPECT_EQ(read(1824, 2000, 0, 0), out);
	EXPECT_EQ(read(1823, 2991, 0, 0)[3], 1);
	EXPECT_EQ(read(1000, 1199, 0, 0), out);
	EXPECT_EQ(read(1000, 2992, 0, 0), out);
	EXPECT_EQ(read(NOT_A_NUMBER, 2000, 0, 0), out);

	// Two areas turn under him, each with an object and a middle of its own.
	constexpr float quarter = std::numbers::pi_v<float> / 2;
	for (const u16 area : {0xc50, 0x8c7})
	{
		EXPECT_EQ(read(1200, 2100, 0, 0, area, quarter), (Values{150, 250, 270, 1})) << std::hex << area;
		EXPECT_EQ(read(1100, 2140, 0, 0, area, quarter), (Values{130, 225, 270, 1})) << std::hex << area;
		EXPECT_EQ(read(1200, 2100, 0, 0, area, NOT_A_NUMBER), (Values{200, 225, 180, 1}));
	}
	constexpr struct
	{
		u16 area;
		u32 object, middle;
	} turning[] = {{0xc50, 0x68bf28, 0x658740}, {0x8c7, 0x68bfcc, 0x65d0c0}};
	for (const auto& [area, object, middle] : turning)
	{
		GuestMemory mem = Playing();
		mem.Put(AREA, area);
		mem.Put<u32>(object, 0x700000);
		mem.Put(0x7001bc, quarter);
		mem.Put(middle, std::array<float, 3>{1000, 0, 2100});
		EXPECT_EQ(HeroOf(mem.Read(GAME), 0)[4], PlaceOf(100, 250, 90)) << std::hex << area;
	}

	// And one stands somewhere else than the map has it.
	GuestMemory mem = Playing();
	mem.Put<u16>(AREA, 0x562);
	mem.Put(FORM + 4, std::array<float, 4>{11401.35f, 13539.061f});
	mem.Put(MAP + 0x1f98, std::array<float, 2>{.01f, .01f});
	mem.Put(SOKI + 0x20, std::array<float, 3>{16084.5f + 549.19435f, 0, 16166.869f + 398.5f});
	const u32 at = HeroOf(mem.Read(GAME), 0)[4];
	EXPECT_NEAR((at >> 10 & 2047) / 4.f, 100 + 40.39f, .3f);
	EXPECT_NEAR((at >> 21) / 4.f, 200 + 39.62f, .3f);

	mem = Playing();
	mem.Put<u32>(MAP + 0x1fb8, 0);
	mem.Put(MAP + 0x1f98, std::array<float, 2>{.1f, .1f});
	EXPECT_EQ(HeroOf(mem.Read(GAME), 0)[4], 0) << "an area that is on no map";
}

TEST(OnimushaDawn, CountsSoulsGoldAndThings)
{
	GuestMemory mem = Playing();
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Orbs], 41);
	EXPECT_EQ(f[Experience], 690);
	EXPECT_EQ(f[Money], 1234);
	EXPECT_EQ(f[Style], 1);
	EXPECT_EQ(PointsOf(f, DAWN_THING, 3), (Values{Both(15 << 8, 1 << 8 | 2), 30 << 8 | 0x50, 0})) << "in the game's order";
	EXPECT_EQ(With<u32>(RECORDS + 0x10, 0xffffffff)[Orbs], 999);
	EXPECT_EQ(With<u32>(0x8dde4c, 0xffffffff)[Money], 999999999);
	EXPECT_EQ(With<u8>(0x8d6eb9, 9)[Style], 3);

	mem.Put<u8>(FIRST_THING + 481 * 8, 14); // a count without the mark that it is there
	PutThing(mem, 483, 0x802, 4); // of another kind
	PutThing(mem, 549, 0x901, 99);
	PutThing(mem, 550, 0x903, 1); // behind the last of them
	PutThing(mem, 479, 0x903, 1);
	EXPECT_EQ(PointsOf(mem.Read(GAME), DAWN_THING, 2), (Values{Both(99 << 8 | 1, 30 << 8 | 0x50), 0}));
	Values all;
	for (u32 i = 0; i < 70; i++)
		PutThing(mem, 480 + i, 0x900 + i, 2);
	for (u32 i = 0; i < DAWN_THINGS; i += 2)
		all.push_back(Both(2 << 8 | i, 2 << 8 | (i + 1)));
	EXPECT_EQ(PointsOf(mem.Read(GAME), DAWN_THING, DAWN_THINGS / 2), all);
}

// ---- The game's own gauges ----

TEST(OnimushaDawn, LeavesOutTheCallsThatDrawTheGauges)
{
	constexpr struct
	{
		u32 at, shown, items;
	} words[] = {{0x2d70c8, 0x0c0b5c48, Bit(Item::Health) | Bit(Item::Magic) | Bit(Item::Energy) | Bit(Item::Party)}, {0x2d70b4, 0x0c0b62f0, Bit(Item::Money)}, {0x2d7090, 0x0c0b608c, Bit(Item::Crew)}};
	GuestMemory mem = Playing();
	for (const auto& word : words)
		mem.Put(word.at, word.shown);
	ExpectTheReaderDoesNotNotice(GAME, mem.Bytes());
	u32 all = 0;
	for (const auto& word : words)
	{
		GuestMemory expected = mem;
		expected.Put<u32>(word.at, 0);
		std::vector<u8> memory = mem.Bytes();
		OwnDisplay display;
		EXPECT_TRUE(display.Update(GAME, memory, word.items, false));
		EXPECT_EQ(memory, expected.Bytes());
		all |= word.items;
	}
	std::vector<u8> memory = mem.Bytes();
	OwnDisplay display;
	EXPECT_FALSE(display.Update(GAME, memory, Bit(Item::Health), false)) << "the gauges of both are one";
	EXPECT_TRUE(display.Update(GAME, memory, all, false));
	OwnDisplay loaded = AfterLoading();
	EXPECT_TRUE(loaded.Update(GAME, memory, 0, false));
	EXPECT_EQ(memory, mem.Bytes()) << "a state that was saved with them off";
	mem.Put<u32>(0x2d70b4, 1);
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), all, false)) << "another program";
}

// ---- Pictures ----

namespace
{
	constexpr u32 FILES = 1627000, FILES_SIZE = 96424, FILES_CRC = 0xe726bedb;
	constexpr u32 GAUGES = 44, MENU = 3917, TEXTS = 3918, MAP_FILE = 11995 + 7, ICONS = 2433;
	constexpr int WIDTH = 256, HEIGHT = 18, CELL = 16;

	/// The game's texts: five lists of places, of which two are used here, and the texts, each with two bytes for a letter.
	std::vector<u8> Texts()
	{
		std::vector<u8> file(20);
		const auto list = [&](u32 number, u32 count, const std::map<u32, std::vector<u8>>& texts) {
			const size_t from = file.size();
			Set(file, number * 4, u32(from));
			file.resize(from + count * 4);
			const size_t none = file.size();
			file.insert(file.end(), {0xff, 0xff});
			for (u32 i = 0; i < count; i++)
				Set(file, from + i * 4, u32(none - from));
			for (const auto& [i, text] : texts)
			{
				Set(file, from + i * 4, u32(file.size() - from));
				file.insert(file.end(), text.begin(), text.end());
			}
		};
		list(1, 72, {{64, {0xf5, 8, 0, 0xff, 1, 0x90, 0x21, 0xe0, 0x50, 0xff}}, {71, {0xf5, 8, 0, 0xff, 1, 0x90, 0x21, 0xe0, 0x51, 0xe0, 0x52, 0xff}}});
		list(4, 1265, {{29, {0xe0, 1, 0xe0, 0x0e, 0xe0, 2, 0xff, 0x10}}, {128 + 3, {0xe0, 3, 0xe0, 0xff}}, {992 + 6, {0xe0, 4, 0xe0, 5}},
			{736, {0xe0, 6, 0xff}}, {736 + 0x50, {0xe0, 7, 0xff}}, {991, {0xe0, 8, 0xff}}});
		file.push_back(0xff);
		return file;
	}
	std::vector<u8> TextFile(const std::vector<u8>& texts)
	{
		std::vector<u8> sides(1024);
		for (u32 i = 0; i < 256; i++)
			sides[i * 4] = 0x43;
		return OnimushaLinked({{0x28, OnimushaPacked(texts)}, {0xa99, OnimushaPacked(sides)}, {0x200a80, OnimushaPictures({{256, 256, 4}})}});
	}

	/// The sheet with the gauges, in 19 sets of colours. The first colour of each has the set's number.
	std::vector<u8> Gauges(int height)
	{
		std::vector<u8> gauges = OnimushaPictures({{256, height, 4}});
		const size_t colours = gauges.size() - 64;
		for (u32 set = 1; set < 19; set++)
			gauges.insert(gauges.end(), gauges.begin() + colours, gauges.begin() + colours + 64);
		Set(gauges, 16 + 16 + 4, u32(19 * 64));
		for (u32 set = 0; set < 19; set++)
			gauges[colours + set * 64] = u8(set);
		return gauges;
	}

	using Files = std::map<u32, std::vector<u8>>;
	Files AllFiles()
	{
		Files files;
		const std::vector<u8> icon = OnimushaPictures({{256, 128, 8}});
		// Those of the two weapons, and of the things of the kind that can be used up which have a name.
		for (const u32 number : {29, 128 + 3, 726, 726 + 0x50, 726 + 255})
			files[ICONS + number] = icon;
		files[GAUGES] = OnimushaLinked({{0x101280, Gauges(256)}});
		files[MENU] = OnimushaLinked({{0xd0e8f, OnimushaPictures({{8, 8, 8}, {8, 16, 8}, {16, 8, 8}, {16, 16, 8}, {32, 8, 4}, {32, 16, 4}})}});
		files[TEXTS] = TextFile(Texts());
		files[MAP_FILE] = OnimushaLinked({{0xe0e8f, OnimushaPictures({{32, 32, 8}, {64, 8, 4}})}});
		return files;
	}
	const s32 SCENE = SceneOf(7, 0, 29, 2, 3);
	Collector FromDisc(const Files& files, s32 scene = SCENE, size_t limit = SIZE_MAX)
	{
		Collector out{.limit = limit};
		PublishDisc(GAME, OnimushaDisc(FILES, FILES_SIZE, FILES_CRC, {files.begin(), files.end()}).Reader(), out.Sink(), scene);
		return out;
	}
	constexpr const char* OF_ALL = "frame0 frame1 stones signs faces cross titles names nameplaces letters arms things thingnumbers ";
} // namespace

TEST(OnimushaDawn, HasThePicturesOfTheMapAndTheHeroes)
{
	const Files files = AllFiles();
	Collector out = FromDisc(files);
	ASSERT_EQ(NamesOf(out), std::string("ground marks ") + OF_ALL);
	EXPECT_EQ(Named(out, "marks").width, 64);
	EXPECT_EQ(Named(out, "signs").width, 8);
	EXPECT_EQ(Named(out, "faces").height, 8);
	EXPECT_EQ(Named(out, "cross").height, 8);
	EXPECT_EQ(Named(out, "titles").height, 16);
	EXPECT_EQ(Named(out, "letters").height, 256);
	EXPECT_EQ(Named(out, "arms").height, 104);
	EXPECT_EQ(NumbersOf(Named(out, "thingnumbers")), (std::vector<float>{0x900, 0x950, 0x9ff}));

	// The gauges have the colours of each hero: the red part of the first one is the number of the set.
	const auto set = [](const Picture& p) { return *std::ranges::find(p.pixels, 0xff55u, [](u32 c) { return c & 0xffff; }) >> 16 & 255; };
	EXPECT_EQ(set(Named(out, "frame0")), 0u);
	EXPECT_EQ(set(Named(out, "frame1")), 2u);

	// A cell for each element, with colours of its own, and the first one from another place.
	const Picture& stones = Named(out, "stones");
	ASSERT_EQ(stones.width, 8 * 20);
	ASSERT_EQ(stones.height, 23);
	for (u32 stone = 0; stone < 8; stone++)
	{
		Collector sheet;
		ASSERT_TRUE(PublishOnimushaPicture(PartOfOnimusha(files.at(GAUGES), 0x101280), 0, "sheet", sheet.Sink(), stone ? 8 + stone : 16));
		for (int y = 0; y < 23; y++)
		{
			const auto from = sheet.pictures[0].pixels.begin() + (40 + y) * 256 + (stone ? 214 : 235);
			EXPECT_TRUE(std::equal(from, from + 20, stones.pixels.begin() + y * 160 + stone * 20)) << stone << " " << y;
		}
	}

	out = FromDisc(files, SceneOf(DAWN_NO_MAP, 2, 3));
	ASSERT_EQ(NamesOf(out), "frame0 frame1 stones signs faces cross titles names nameplaces letters ") << "without the weapon of the first one, which stands for nobody";
	Files more = files;
	more[ICONS] = files.at(ICONS + 29);
	EXPECT_EQ(NamesOf(FromDisc(more, SceneOf(DAWN_NO_MAP, 2, 3))), OF_ALL) << "no map, and nobody else";
	EXPECT_TRUE(FromDisc(files, SceneOf(8, 0, 29, 2, 3)).pictures.empty()) << "the file of this map is empty";
	for (size_t limit = 1; limit < 15; limit++)
		EXPECT_EQ(FromDisc(files, SCENE, limit).pictures.size(), limit) << "it stops with the first one that nobody takes";
}

TEST(OnimushaDawn, MakesTheMapLighter)
{
	Collector plain;
	ASSERT_TRUE(PublishOnimushaPicture(OnimushaPictures({{32, 32, 8}}), 0, "plain", plain.Sink()));
	const Collector out = FromDisc(AllFiles());
	const std::vector<u32>& pixels = Named(out, "ground").pixels;
	ASSERT_EQ(pixels.size(), plain.pictures[0].pixels.size());
	for (size_t i = 0; i < pixels.size(); i++)
	{
		for (const u32 shift : {0, 8, 16})
			ASSERT_EQ(pixels[i] >> shift & 255, std::min((plain.pictures[0].pixels[i] >> shift & 255) * 7 / 4, 255u));
		ASSERT_EQ(pixels[i] >> 24, 255u);
	}
}

TEST(OnimushaDawn, WritesTheNames)
{
	const Collector out = FromDisc(AllFiles());
	const Picture& names = Named(out, "names");
	const std::vector<u32>& letters = Named(out, "letters").pixels;
	const std::vector<float> places = NumbersOf(Named(out, "nameplaces"));
	ASSERT_EQ(names.width, WIDTH);
	ASSERT_EQ(names.height, HEIGHT * (2 + 21 + 8 + 3));
	ASSERT_EQ(places.size(), 2u * (2 + 21 + 8 + 3));

	// 9 of the 16 columns of each letter are used, and the blank has 8 columns.
	const auto expect = [&](size_t row, float number, std::initializer_list<int> text) {
		EXPECT_EQ(places[row * 2], number);
		std::vector<u32> expected(WIDTH * HEIGHT);
		int x = 0;
		for (const int letter : text)
		{
			if (letter == 0x0e)
			{
				x += 8;
				continue;
			}
			for (int y = 0; y < CELL; y++)
			{
				for (int i = 0; i < 9; i++)
					expected[(y + 1) * WIDTH + x + i] = letters[(letter / 16 * CELL + y) * WIDTH + letter % 16 * CELL + 4 + i];
			}
			x += 9;
		}
		EXPECT_EQ(places[row * 2 + 1], x) << row;
		const auto from = names.pixels.begin() + row * WIDTH * HEIGHT;
		EXPECT_TRUE(std::equal(expected.begin(), expected.end(), from)) << row;
	};
	expect(0, 0x1d, {1, 0x0e, 2});
	expect(1, 0x203, {3});
	expect(2, 0xa00, {});
	expect(8, 0xa06, {4, 5});
	expect(23, 0x1000, {0x50});
	expect(30, 0x1007, {0x51, 0x52});
	expect(31, 0x900, {6});
	expect(32, 0x950, {7});
	expect(33, 0x9ff, {8});

	// A name that is too long ends with the last letter that has room.
	const auto width = [](std::initializer_list<std::pair<int, u8>> letters_of) {
		Files files = AllFiles();
		std::vector<u8> texts = Texts();
		const size_t list = texts[16] | texts[17] << 8;
		Set(texts, list + 29 * 4, u32(texts.size() - list));
		for (const auto& [count, letter] : letters_of)
		{
			for (int i = 0; i < count; i++)
				texts.insert(texts.end(), {0xe0, letter});
		}
		texts.push_back(0xff);
		files[TEXTS] = TextFile(texts);
		return NumbersOf(Named(FromDisc(files), "nameplaces"))[1];
	};
	EXPECT_EQ(width({{60, 0x21}}), WIDTH / 9 * 9);
	EXPECT_EQ(width({{23, 0x0e}, {8, 0x21}}), WIDTH) << "it fits exactly";
	EXPECT_EQ(width({{24, 0x0e}, {8, 0x21}}), 24 * 8 + 7 * 9);
}

TEST(OnimushaDawn, RefusesDamagedFiles)
{
	const Files good = AllFiles();
	const size_t all = FromDisc(good).pictures.size();
	for (const auto& [number, file] : good)
	{
		Files files = good;
		files.erase(number);
		EXPECT_LT(FromDisc(files).pictures.size(), all) << number;
		// Nothing may be read behind the end, whatever is left of a file.
		for (const size_t size : {size_t(7), file.size() / 3, file.size() / 2, file.size() - 1})
		{
			files[number] = {file.begin(), file.begin() + size};
			FromDisc(files);
		}
	}
	for (const u32 wild : {0u, 20u, 0x7fffffffu, 0xffffffffu})
	{
		std::vector<u8> texts = Texts();
		for (size_t at = 0; at < 20; at += 4)
			Set(texts, at, wild);
		Files files = good;
		files[TEXTS] = TextFile(texts);
		FromDisc(files);
	}
	Files files = good;
	std::vector<u8> texts = Texts();
	const size_t list = texts[16] | texts[17] << 8;
	Set(texts, list + 29 * 4, u32(texts.size() - list));
	texts.insert(texts.end(), {0xe0, 0x21, 0xe0});
	files[TEXTS] = TextFile(texts);
	EXPECT_EQ(NumbersOf(Named(FromDisc(files), "nameplaces"))[1], 9) << "the file ends in the middle of a letter";
	files[TEXTS] = OnimushaLinked({{0x28, Texts()}, {0xa99, std::vector<u8>(1020)}, {0x200a80, OnimushaPictures({{256, 256, 4}})}});
	EXPECT_EQ(NamesOf(FromDisc(files)), "ground marks ") << "too few letters";
	files[TEXTS] = OnimushaLinked({{0x28, Texts()}, {0xa99, std::vector<u8>(1024)}, {0x200a80, OnimushaPictures({{256, 128, 4}})}});
	EXPECT_EQ(NamesOf(FromDisc(files)), "ground marks ");
	files = good;
	files[GAUGES] = OnimushaLinked({{0x101280, OnimushaPictures({{256, 256, 4}})}});
	EXPECT_EQ(NamesOf(FromDisc(files)), "ground marks frame0 ") << "a sheet with one set of colours";
	files[GAUGES] = OnimushaLinked({{0x101280, Gauges(128)}});
	EXPECT_EQ(NamesOf(FromDisc(files)), "ground marks frame0 frame1 ") << "a sheet of another size";
}
