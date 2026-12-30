// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "panels/TalesOfTheAbyss/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <random>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::TalesOfTheAbyss;

	// The program's own addresses.
	constexpr u32 PROGRAM = 0x64b884, SAVED_AT = 0x5d7808, NUMBERS_AT = 0x5f4fc0, LEVELS = 0x538bc4, ITEMS_AT = 0x5d7b70, ARTES_AT = 0x5d7ba4;
	constexpr u32 COOKBOOK_AT = 0x5d7f9c, PLACES_AT = 0x5d7b10, FIELD_AT = 0x5d9008, REGIONS_AT = 0x6c1370, FIGHT_AT = 0x5d86e0, CHAPTERS = 0x5406d0;
	constexpr u32 PLACE_LOADED = 0x5d7ae0, TOWNS_AT = 0x55e430, DUNGEONS_AT = 0x55e434, POINTS_AT = 0x55e438, PAGE_BEGINS = 0x5838e8, CHAPTER_ENDS = 0x583d80;

	// Where this test puts what the program finds through pointers.
	constexpr u32 SAVED = 0x00900000, NUMBERS = 0x00980000, FIELD = 0x01000000, FIGHT = 0x01200000, TABLES = 0x01500000, TOWNS = 0x01510000;
	constexpr u32 DUNGEONS = 0x01514000, SEARCHES = 0x01518000, ARTES = 0x01520000, ITEMS = 0x01530000, ITEM_ROWS = 0x01530100, BOOK = 0x01540000;
	constexpr u32 RECIPES = 0x01541000, KINDS = 0x01542000, NAMES = 0x01550000, CHAPTER = 0x01560000, TEXTS = 0x01570000, FOES = 0x01580000;
	constexpr u32 ARTES_OF = 0x01590000;

	void PutText(GuestMemory& mem, u32 at, std::string_view text)
	{
		std::copy(text.begin(), text.end(), mem.Bytes().begin() + at);
		mem.Put<u8>(at + static_cast<u32>(text.size()), 0);
	}

	void SetFlag(GuestMemory& mem, u32 number, bool on = true)
	{
		u8& byte = mem.Bytes()[SAVED + 0x58 + number / 8];
		byte = static_cast<u8>((byte & ~(1 << number % 8)) | (on ? 1 : 0) << number % 8);
	}

	template <typename T>
	void PutNumber(GuestMemory& mem, u32 number, T value)
	{
		mem.Put<T>(NUMBERS + number * 8 + 4, value);
	}

	void PutItems(GuestMemory& mem, u32 item, u32 count) { mem.Put<u8>(SAVED + 0x3df + item, static_cast<u8>(count)); }

	constexpr u32 Person(u32 who) { return SAVED + 0x690 + (who - 1) * 0x350; }

	void PutPerson(GuestMemory& mem, u32 who, u32 level, s32 health, s32 most, s32 tech, s32 most_tech)
	{
		const u32 at = Person(who);
		mem.Put<u8>(at + 0x10, static_cast<u8>(level));
		mem.Put<u8>(at + 0x12, static_cast<u8>(who));
		mem.Put<s32>(at + 0x18, static_cast<s32>(level * 100 - 30));
		mem.Put<s32>(at + 0x1c, health);
		mem.Put<s32>(at + 0x20, tech);
		mem.Put<s32>(at + 0x64, most);
		mem.Put<s32>(at + 0x68, most_tech);
		mem.Put<u16>(at + 0x320, static_cast<u16>(who * 150));
	}

	void PutPlace(GuestMemory& mem, u32 list, u32 row, s32 flag, float x, float y, s32 number, std::string_view name)
	{
		const u32 at = list + row * 0xd4, text = NAMES + 0x1000 + (list - TOWNS) / 4 + row * 0x20;
		mem.Put<s32>(at + 4, flag);
		mem.Put<u32>(at + 0x14, text);
		PutText(mem, text, name);
		mem.Put<s32>(at + 0x54, number);
		mem.Put<float>(at + 0x58, x);
		mem.Put<float>(at + 0x5c, y);
		mem.Put<s32>(at + 0x64, -2);
	}

	/// In a town: four of the party, a recipe, and three places on the map.
	GuestMemory InTown()
	{
		GuestMemory mem;
		mem.Put<u32>(PROGRAM, 3);
		mem.Put<u32>(SAVED_AT, SAVED);
		mem.Put<u32>(NUMBERS_AT, NUMBERS);
		mem.Put<s32>(SAVED + 0x3b0, 308437);
		mem.Put<s32>(SAVED + 0x3b4, 94817 * 60 + 59);
		mem.Put<u32>(SAVED + 0x3c4, 139);
		mem.Put<u32>(PLACE_LOADED, 139);
		for (u32 level = 1; level < 200; level++)
			mem.Put<s32>(LEVELS + level * 4, static_cast<s32>(level * 100));
		PutPerson(mem, 1, 43, 2817, 2817, 202, 240);
		PutPerson(mem, 5, 42, 0, 2577, 276, 276);
		PutPerson(mem, 3, 41, 2636, 2692, 0, 312);
		PutPerson(mem, 2, 40, 12, 2352, 290, 290);
		for (u32 i = 0; i < 4; i++)
			mem.Put<u8>(SAVED + 0x661 + i, std::array<u8, 4>{1, 5, 3, 2}[i]);
		PutItems(mem, 0, 9); // no item
		PutItems(mem, 1, 16);
		PutItems(mem, 2, 3);
		PutItems(mem, 20, 1);
		PutItems(mem, 40, 7);
		PutItems(mem, 43, 9);

		mem.Put<u32>(PLACES_AT, TABLES);
		mem.Put<u32>(TABLES + 139 * 0x14 + 4, NAMES);
		PutText(mem, NAMES, "Daath, Headquarters of the Order of Lorelei");

		mem.Put<u32>(COOKBOOK_AT, BOOK);
		mem.Put<u32>(BOOK + 4, 20);
		mem.Put<u32>(BOOK + 8, RECIPES);
		mem.Put<u32>(BOOK + 0xc, 9);
		mem.Put<u32>(BOOK + 0x10, KINDS);
		// The seventh takes any bread and cheese.
		mem.Put<s16>(RECIPES + 6 * 0xa0 + 8, 0x807);
		mem.Put<s16>(RECIPES + 6 * 0xa0 + 10, 90);
		mem.Put<s16>(KINDS + 7 * 0x24 + 4, 81);
		mem.Put<s16>(KINDS + 7 * 0x24 + 6, 84);
		mem.Put<u32>(SAVED + 0x2110, 1 << 7);
		mem.Put<u8>(SAVED + 0x2115, 7);
		mem.Put<u8>(SAVED + 0x2116, 2);
		PutItems(mem, 84, 1);

		mem.Put<u32>(TOWNS_AT, TOWNS);
		mem.Put<u32>(DUNGEONS_AT, DUNGEONS);
		mem.Put<u32>(POINTS_AT, SEARCHES);
		for (const u32 list : {TOWNS, DUNGEONS, SEARCHES})
		{
			for (u32 i = 0; i < 24; i++)
				PutPlace(mem, list, i, -1, 0, 0, -2, "");
		}
		PutPlace(mem, TOWNS, 9, 0x261, 121.9f, 225.9f, 9, "Daath");
		PutPlace(mem, DUNGEONS, 14, 0x29e, 76.5f, 225.1f, 39, "Mt. Zaleho");
		PutPlace(mem, SEARCHES, 17, 0x772, 300, 400, -1, "Search Point 18");
		for (const auto& [list, row] : {std::pair(TOWNS, 9u), {DUNGEONS, 14u}, {SEARCHES, 17u}})
			mem.Put<u32>(list + row * 0xd4 + 0x24 + 3 * 4, 1);
		for (const u32 flag : {0x261, 0x29e, 0x772})
			SetFlag(mem, flag);
		PutNumber<s32>(mem, 0x88, 3032999);
		PutNumber<s32>(mem, 0x151, 9);
		PutNumber<float>(mem, 0x187, -108800);
		PutNumber<float>(mem, 0x189, -108800);

		// The third chapter has two pages, of which the party has seen the first.
		mem.Put<u8>(SAVED + 0x4e048, 1);
		mem.Put<u8>(SAVED + 0x4e048 + 2, 1);
		for (u32 chapter = 0; chapter < 114; chapter++)
		{
			mem.Put<u32>(CHAPTERS + chapter * 4, CHAPTER + chapter * 0x100);
			mem.Put<u32>(CHAPTER + chapter * 0x100, TEXTS + 0x100);
			mem.Put<u32>(CHAPTER + chapter * 0x100 + 4, CHAPTER_ENDS);
		}
		const u32 list = CHAPTER + 2 * 0x100;
		const std::array<u32, 13> words = {TEXTS, 0x80000058, PAGE_BEGINS, 0x80000001, 0x80000010, 0x80000020, TEXTS + 0x100, PAGE_BEGINS,
			0x80000003, 0x80000020, 0x80000030, TEXTS + 0x200, CHAPTER_ENDS};
		for (u32 i = 0; i < words.size(); i++)
			mem.Put<u32>(list + i * 4, words[i]);
		PutText(mem, TEXTS, "The Talking Cheagle");
		PutText(mem, TEXTS + 0x100, "   We met it.\n\n   Then we left.");
		PutText(mem, TEXTS + 0x200, "And came back.");
		return mem;
	}

	/// On the world map, somewhat to the west of the middle.
	GuestMemory InTheWorld()
	{
		GuestMemory mem = InTown();
		mem.Put<u32>(SAVED + 0x3c4, 8000);
		mem.Put<u32>(PLACE_LOADED, 8000);
		mem.Put<u32>(FIELD_AT, FIELD);
		mem.Put<u8>(FIELD + 0x84abf, 1);
		mem.Put<float>(FIELD + 0x574, -27200);
		mem.Put<float>(FIELD + 0x57c, 13600);
		mem.Put<float>(FIELD + 0x59c, -95.8f);
		mem.Put<float>(FIELD + 0x1d4, .094f);
		mem.Put<float>(FIELD + 0x1dc, -.923f);
		mem.Put<float>(FIELD + 0x22e0, 54399);
		mem.Put<float>(FIELD + 0x22e8, -54399);
		mem.Put<u32>(FIELD + 0x658, 5);
		mem.Put<u32>(REGIONS_AT + 5 * 4, NAMES + 0x100);
		PutText(mem, NAMES + 0x100, "Padamiya");
		mem.Put<float>(FIELD + 0x8e1c4, 70);
		mem.Put<float>(FIELD + 0x8e1ec, 432);
		return mem;
	}

	constexpr u32 Unit(u32 number) { return FIGHT + 0x99070 + number * 0x2d10; }
	constexpr u32 ShapeOf(u32 number) { return FOES + number * 0x1000; }

	/// In a fight, where Guy moves by himself and the player is Jade, who aims at the second foe.
	GuestMemory Fighting()
	{
		GuestMemory mem = InTown();
		mem.Put<u32>(PROGRAM, 1);
		mem.Put<u32>(FIGHT_AT, FIGHT);
		mem.Put<u32>(FIGHT + 0x2270, 2);
		mem.Put<u8>(FIGHT + 0x2290, 3);
		constexpr u32 who[] = {5, 3, 1};
		for (u32 i = 0; i < 3; i++)
		{
			mem.Put<u8>(FIGHT + 0x2292 + i, static_cast<u8>(2 - i));
			mem.Put<u32>(Unit(2 - i) + 0x28, Person(who[i]));
			mem.Put<u32>(Unit(2 - i) + 0x30, ShapeOf(2 - i));
			mem.Put<u32>(Unit(2 - i) + 0x2c, ShapeOf(2 - i) + 0x800);
			mem.Put<s32>(ShapeOf(2 - i) + 0x804, static_cast<s32>(1000 + i));
			mem.Put<s32>(ShapeOf(2 - i) + 0x808, static_cast<s32>(100 + i));
			mem.Put<s32>(ShapeOf(2 - i) + 0x80c, static_cast<s32>(3000 + i));
			mem.Put<s32>(ShapeOf(2 - i) + 0x810, static_cast<s32>(300 + i));
			PutText(mem, ShapeOf(2 - i), "One of the party");
			mem.Put<s16>(Unit(2 - i) + 0x23e, static_cast<s16>(i * 400));
			mem.Put<u8>(Unit(2 - i) + 0x249, i == 1 ? 0x41 : 0x02);
		}
		for (u32 i = 4; i < 6; i++)
		{
			const u32 kind = FOES + i * 0x1000;
			mem.Put<u8>(Unit(i) + 0x24a, 1);
			mem.Put<u16>(Unit(i) + 0x24e, static_cast<u16>(i * 10));
			mem.Put<u32>(Unit(i) + 0x30, kind);
			mem.Put<u32>(Unit(i) + 0x2c, kind + 0x800);
			mem.Put<s32>(kind + 0x804, 1234);
			mem.Put<s32>(kind + 0x80c, 5678);
			PutText(mem, kind, i == 4 ? "Cheagle" : "Primeval Cheagle");
			for (u32 e = 0; e < 6; e++)
				mem.Put<s32>(kind + 0x3c + e * 4, std::array<s32, 6>{-50, 0, 30, 100, -1, 0}[e]);
		}
		mem.Put<u32>(Unit(1) + 0x40, Unit(5));
		mem.Put<u8>(SAVED + 0x3d0c4 + 50, 0x63);

		mem.Put<u32>(ARTES_AT, ARTES);
		const auto arte = [&](u32 number, u32 cost, u32 changed) {
			mem.Put<u8>(ARTES + number * 0x3c + 0x10, static_cast<u8>(cost));
			mem.Put<u32>(ARTES + number * 0x3c + 0x18, changed);
		};
		arte(86, 24, 87);
		arte(84, 18, 85);
		arte(45, 9, 0);
		for (u32 i = 0; i < 4; i++)
			mem.Put<u16>(Person(3) + 0xa0 + i * 2, std::array<u16, 4>{86, 84, 0, 0x11d}[i]);
		mem.Put<u16>(Person(3) + 0xfc + 4, 2);
		mem.Put<u16>(Person(3) + 0xfe + 4, 45);
		mem.Put<u32>(Person(3) + 0xa8, ARTES_OF);
		mem.Put<u32>(ARTES_OF, 3);
		for (u32 i = 0; i < 3; i++)
			mem.Put<u32>(ARTES_OF + 4 + i * 4, std::array<u32, 3>{80, 86, 84}[i]);
		mem.Put<u32>(Person(3) + 0x34c, 1 << 1);
		return mem;
	}

	std::string TextOf(const Frame& f, u32 at, u32 size)
	{
		const char* text = reinterpret_cast<const char*>(&f[Points + at]);
		return std::string(text, strnlen(text, size * 4));
	}
	std::string NameOf(const Frame& f) { return TextOf(f, ABYSS_NAME_AT, ABYSS_NAME_SIZE); }
	s32 PointOf(const GuestMemory& mem, u32 at) { return mem.Read(GAME)[Points + at]; }
	u32 StatesOf(const GuestMemory& mem, u32 member) { return static_cast<u32>(PointOf(mem, member * ABYSS_MEMBER_SIZE + ABYSS_STATES)); }
} // namespace

// ---- The party ----

TEST(TalesOfTheAbyss, ReadsTheParty)
{
	const Frame f = InTown().Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[AbyssPlace], ABYSS_TOWN);
	ASSERT_EQ(f[Members], 4);
	constexpr struct
	{
		u32 who, level, health, most, tech, most_tech, limit;
	} expected[] = {{1, 43, 2817, 2817, 202, 240, 15}, {5, 42, 0, 2577, 276, 276, 75}, {3, 41, 2636, 2692, 0, 312, 45}, {2, 40, 12, 2352, 290, 290, 30}};
	for (u32 i = 0; i < 4; i++)
	{
		const s32* member = &f[Points + i * ABYSS_MEMBER_SIZE];
		const auto& e = expected[i];
		EXPECT_EQ(member[ABYSS_HEALTH], static_cast<s32>(e.health << 16 | e.most));
		EXPECT_EQ(member[ABYSS_TECH], static_cast<s32>(e.tech << 16 | e.most_tech));
		EXPECT_EQ(member[ABYSS_NEXT], 30);
		EXPECT_EQ(member[ABYSS_STATES], static_cast<s32>(e.who << ABYSS_WHO_SHIFT | e.level << ABYSS_LEVEL_SHIFT | e.limit << ABYSS_LIMIT_SHIFT));
	}
	EXPECT_EQ(f[Points + 4 * ABYSS_MEMBER_SIZE], 0);
	EXPECT_EQ(f[Money], 308437);
	EXPECT_EQ(f[Played], 94817);
}

TEST(TalesOfTheAbyss, KnowsWhatIsTheMatterWithThem)
{
	GuestMemory mem = InTown();
	const auto states = [&](u32 member) { return StatesOf(mem, member) & ((1u << ABYSS_WHO_SHIFT) - 1); };
	const auto bit = [](AbyssState state) { return 1u << static_cast<u32>(state); };
	for (const auto& [game, ours] : {std::pair(2u, AbyssState::Poison), {4u, AbyssState::Paralysis}, {8u, AbyssState::Stone}, {0x10u, AbyssState::Seal},
			 {0x20u, AbyssState::Weak}, {0x40u, AbyssState::Virus}})
	{
		mem.Put<u32>(Person(1) + 0x84, game);
		EXPECT_EQ(states(0), bit(ours)) << game;
	}
	mem.Put<u32>(Person(1) + 0x84, 0xffffff83);
	EXPECT_EQ(states(0), bit(AbyssState::Poison)) << "the rest is not in the menus";
	EXPECT_EQ(states(1), 0u);
	mem = Fighting();
	for (const auto& [game, ours] : {std::pair(0x20000u, AbyssState::Burden), {0x100u, AbyssState::Attack}, {0x200u, AbyssState::Defence},
			 {0x1000u, AbyssState::FonicDefence}, {0x2000u, AbyssState::FonicAttack}, {0x400u, AbyssState::Speed}, {2u, AbyssState::Poison}})
	{
		for (const u32 part : {0x58u, 0x60u, 0x70u})
		{
			mem.Put<u32>(ShapeOf(1) + part, game);
			EXPECT_EQ(states(1), bit(ours)) << game;
			mem.Put<u32>(ShapeOf(1) + part, 0);
		}
	}
	EXPECT_EQ(states(1), 0u);
	mem = InTown();
	SetFlag(mem, 0x7d5);
	EXPECT_EQ(StatesOf(mem, 0) >> ABYSS_WHO_SHIFT & 15, ABYSS_SHORT_HAIR);
	EXPECT_EQ(StatesOf(mem, 1) >> ABYSS_WHO_SHIFT & 15, 5u) << "only his own hair";
}

TEST(TalesOfTheAbyss, TheLastLevelHasNoNext)
{
	GuestMemory mem = InTown();
	mem.Put<u8>(Person(1) + 0x10, 200);
	mem.Put<s32>(LEVELS + 200 * 4, 1 << 30);
	EXPECT_EQ(PointOf(mem, ABYSS_NEXT), 0);
	mem = InTown();
	mem.Put<s32>(Person(1) + 0x18, 1 << 30);
	EXPECT_EQ(PointOf(mem, ABYSS_NEXT), 0);
	mem = InTown();
	mem.Put<u16>(Person(1) + 0x320, 1000);
	EXPECT_EQ(StatesOf(mem, 0) >> ABYSS_LIMIT_SHIFT, 100u);
	mem.Put<u16>(Person(1) + 0x320, 2000);
	EXPECT_EQ(StatesOf(mem, 0) >> ABYSS_LIMIT_SHIFT, 100u);
}

TEST(TalesOfTheAbyss, TakesAPartyOfSeven)
{
	GuestMemory mem = InTown();
	for (u32 who = 1; who <= 7; who++)
	{
		PutPerson(mem, who, who, 10, 10, 10, 10);
		mem.Put<u8>(SAVED + 0x660 + who, static_cast<u8>(who));
	}
	mem.Put<u8>(SAVED + 0x668, 1);
	const Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Members], 7);
	EXPECT_EQ(f[Points + 6 * ABYSS_MEMBER_SIZE + ABYSS_HEALTH], 10 << 16 | 10);
	EXPECT_EQ(f[Points + ABYSS_ITEMS_AT], 16 | 3 << 8) << "the values of the items stay their own";
}

TEST(TalesOfTheAbyss, CountsWhatIsOfUseInAFight)
{
	for (const GuestMemory& mem : {InTown(), InTheWorld(), Fighting()})
	{
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Points + ABYSS_ITEMS_AT], 16 | 3 << 8);
		EXPECT_EQ(f[Points + ABYSS_ITEMS_AT + 4], 1 << 24);
		EXPECT_EQ(f[Points + ABYSS_ITEMS_AT + 5], 7 | 9 << 24);
	}
}

TEST(TalesOfTheAbyss, RefusesWhatDoesNotHoldTogether)
{
	const GuestMemory town = InTown(), world = InTheWorld(), fight = Fighting();
	EXPECT_EQ(world.Read(GAME)[Valid], 1);
	EXPECT_EQ(fight.Read(GAME)[Valid], 1);
	ExpectInvalid(GuestMemory(), GAME, "nothing is loaded");
	GuestMemory below = town;
	std::copy_n(town.Bytes().begin() + SAVED, 0x3000, below.Bytes().begin());
	ExpectRejected<u32>(below, GAME, SAVED_AT, 0, "no game");
	for (const GuestMemory& scene : {town, world, fight})
		ExpectRejected<u32>(scene, GAME, 0x5d7c34, 0x687624, "a film");
	ExpectRejected<u32>(town, GAME, PLACE_LOADED, 0xffffff, "the place is still to come");
	for (const u32 place : {0u, 636u, 8000u})
	{
		GuestMemory mem = town;
		mem.Put<u32>(SAVED + 0x3c4, place);
		mem.Put<u32>(PLACE_LOADED, place);
		ExpectInvalid(mem, GAME, "no place, the title, or a world map that is not loaded");
	}
	below = world;
	below.Put<u8>(0x84abf, 1);
	ExpectRejected<u32>(below, GAME, FIELD_AT, 0, "nor here");
	ExpectRejected<u8>(world, GAME, FIELD + 0x84abf, 0, "nothing of it is to be seen");
	ExpectRejected<u32>(world, GAME, PROGRAM, 1, "another program in its place");
	ExpectRejected<u8>(town, GAME, SAVED + 0x661, 0, "no party");
	GuestMemory eighth = town;
	eighth.Put<u8>(SAVED + 0x662, 8);
	std::copy_n(town.Bytes().begin() + Person(1), 0x350, eighth.Bytes().begin() + Person(8));
	ExpectInvalid(eighth, GAME, "nobody has this number");
	ExpectRejected<u8>(town, GAME, Person(5) + 0x12, 0, "he is not there");
	ExpectRejected<u8>(town, GAME, Person(5) + 0x10, 0, "no level");
	ExpectRejected<u8>(town, GAME, Person(5) + 0x10, 201, "too high a level");
	ExpectRejected<s32>(town, GAME, Person(5) + 0x1c, -1, "less than no HP");
	ExpectRejected<s32>(town, GAME, Person(5) + 0x1c, 0x10000, "too much HP");
	ExpectRejected<s32>(town, GAME, Person(5) + 0x64, 0, "no HP at all");
	ExpectRejected<s32>(town, GAME, Person(5) + 0x64, 0x10000, "too much HP");
	ExpectRejected<s32>(town, GAME, Person(5) + 0x20, -1, "less than no TP");
	ExpectRejected<s32>(town, GAME, Person(5) + 0x20, 0x10000, "too much TP");
	ExpectRejected<s32>(town, GAME, Person(5) + 0x68, -1, "less than no TP");
	ExpectRejected<s32>(town, GAME, Person(5) + 0x68, 0x10000, "too much TP");
	ExpectRejected<u32>(fight, GAME, PROGRAM, 3, "the program of the fight is not there");
	ExpectRejected<u8>(fight, GAME, FIGHT + 0x2290, 0, "no fighters");
	ExpectRejected<u8>(fight, GAME, FIGHT + 0x2290, 5, "too many fighters");
	GuestMemory beyond = fight;
	std::copy_n(fight.Bytes().begin() + Unit(2), 0x300, beyond.Bytes().begin() + Unit(24));
	ExpectRejected<u8>(beyond, GAME, FIGHT + 0x2292, 24, "a fighter beyond the last");
	ExpectRejected<u32>(fight, GAME, Unit(1) + 0x28, 0, "nobody");
	GuestMemory more = fight;
	std::copy_n(fight.Bytes().begin() + ShapeOf(1) + 0x800, 0x14, more.Bytes().begin());
	ExpectRejected<u32>(more, GAME, Unit(1) + 0x2c, 0, "nothing about him");
	ExpectRejected<u32>(fight, GAME, Unit(1) + 0x30, 0, "nor how he is");
	ExpectRejected<u32>(fight, GAME, FIGHT + 0x60, 1, "the fight is over");
	ExpectRejected<u32>(fight, GAME, FIGHT + 0x2270, 8, "it has the results");
	ExpectRejected<u32>(fight, GAME, FIGHT + 0x2280, 0x40, "the game shows no gauges");
	ExpectRejected<u32>(fight, GAME, FIGHT + 0x2280, 2, "nor here");
}

// ---- The head of the page and the synopsis ----

TEST(TalesOfTheAbyss, ReadsTheNameOfThePlace)
{
	GuestMemory mem = InTown();
	EXPECT_EQ(NameOf(mem.Read(GAME)), "Daath, Headquarters of the Order of Lorelei");
	PutText(mem, NAMES, "A name that is quite a bit longer than all forty-eight letters");
	EXPECT_EQ(NameOf(mem.Read(GAME)), "A name that is quite a bit longer than all forty");
	EXPECT_EQ(PointOf(mem, ABYSS_MARKS_AT), PointOf(InTown(), ABYSS_MARKS_AT)) << "it stays in its own values";
	PutText(mem, NAMES, "Half\x80 of it");
	EXPECT_EQ(NameOf(mem.Read(GAME)), "Half");
	mem.Put<u32>(PLACES_AT, 0);
	mem.Put<u8>(0, 'A');
	EXPECT_EQ(NameOf(mem.Read(GAME)), "");
	EXPECT_EQ(NameOf(InTheWorld().Read(GAME)), "Padamiya");
	mem = InTheWorld();
	mem.Put<u32>(FIELD + 0x658, 0x1a);
	mem.Put<u32>(REGIONS_AT + 0x1a * 4, NAMES);
	EXPECT_EQ(NameOf(mem.Read(GAME)), "");
}

TEST(TalesOfTheAbyss, KeepsMoneyWithinItsRoom)
{
	GuestMemory mem = InTown();
	mem.Put<s32>(SAVED + 0x3b0, -5);
	EXPECT_EQ(mem.Read(GAME)[Money], 0);
	mem.Put<s32>(SAVED + 0x3b0, 1 << 30);
	EXPECT_EQ(mem.Read(GAME)[Money], 99999999);
}

TEST(TalesOfTheAbyss, SaysWhichPageOfTheSynopsisIsTheNewest)
{
	GuestMemory mem = InTown();
	EXPECT_EQ(mem.Read(GAME)[AbyssDiary], 3 << 8 | 1);
	mem.Put<u8>(SAVED + 0x4e048 + 2, 2);
	EXPECT_EQ(mem.Read(GAME)[AbyssDiary], 3 << 8 | 2);
	mem.Put<u8>(SAVED + 0x4e048 + 2, 255);
	EXPECT_EQ(mem.Read(GAME)[AbyssDiary], 3 << 8 | 2) << "there are no more";
	mem.Put<u8>(SAVED + 0x4e048 + 2, 0);
	EXPECT_EQ(mem.Read(GAME)[AbyssDiary], 1 << 8) << "the first one has no page in this test";
	mem.Put<u8>(SAVED + 0x4e048 + 113, 1);
	EXPECT_EQ(mem.Read(GAME)[AbyssDiary], 114 << 8);
	mem.Put<u8>(SAVED + 0x4e048, 0);
	mem.Put<u8>(SAVED + 0x4e048 + 113, 0);
	mem.Put<u8>(SAVED + 0x4e048 + 114, 1);
	EXPECT_EQ(mem.Read(GAME)[AbyssDiary], 0);
}

// ---- The map ----

TEST(TalesOfTheAbyss, FindsThePartyOnTheMap)
{
	Frame f = InTheWorld().Read(GAME);
	EXPECT_EQ(f[AbyssPlace], ABYSS_WORLD);
	EXPECT_EQ(f[East], 12800);
	EXPECT_EQ(f[North], 32000);
	EXPECT_EQ(f[Facing], 276);
	EXPECT_EQ(f[View], 186);
	f = InTown().Read(GAME);
	EXPECT_NEAR(f[East], 12190, 1) << "where the map has the town";
	EXPECT_NEAR(f[North], 22590, 1);
	EXPECT_EQ(f[Facing], 0);
	EXPECT_EQ(f[View], 0);
	GuestMemory mem = InTown();
	PutNumber<s32>(mem, 0x151, 39);
	EXPECT_NEAR(mem.Read(GAME)[East], 7650, 1) << "or a dungeon";
	PutNumber<s32>(mem, 0x151, 12);
	EXPECT_EQ(mem.Read(GAME)[East], -1) << "or nothing";
	EXPECT_EQ(mem.Read(GAME)[North], -1);
	for (const float place : {-54401.0f, 54401.0f, NOT_A_NUMBER})
	{
		for (const u32 at : {0x574u, 0x57cu})
		{
			mem = InTheWorld();
			mem.Put<float>(FIELD + at, place);
			EXPECT_EQ(mem.Read(GAME)[East], -1) << place;
			EXPECT_EQ(mem.Read(GAME)[North], -1) << place;
		}
	}
	mem = InTheWorld();
	mem.Put<float>(FIELD + 0x59c, NOT_A_NUMBER);
	EXPECT_LT(std::abs(mem.Read(GAME)[Facing]), 360);
	for (const auto& [turned, facing] : {std::pair(0.0f, 180), {90.0f, 90}, {180.0f, 0}, {-90.0f, 270}, {1000.0f, 260}, {-1000.0f, 100}})
	{
		mem.Put<float>(FIELD + 0x59c, turned);
		EXPECT_EQ(mem.Read(GAME)[Facing], facing) << turned;
	}
}

TEST(TalesOfTheAbyss, TheSecondSpotOfAPlaceCountsToo)
{
	GuestMemory mem = InTown();
	const u32 spot = TOWNS + 9 * 0xd4 + 0x54 + 16;
	mem.Put<s32>(spot + 16, 77);
	mem.Put<float>(spot + 16 + 4, 10);
	mem.Put<float>(spot + 16 + 8, 20);
	PutNumber<s32>(mem, 0x151, 77);
	EXPECT_EQ(mem.Read(GAME)[East], -1) << "the list has ended before it";
	mem.Put<s32>(spot, 12);
	EXPECT_EQ(mem.Read(GAME)[East], 1000);
	EXPECT_EQ(mem.Read(GAME)[North], 2000);
}

TEST(TalesOfTheAbyss, HasTheShipWhereItStands)
{
	EXPECT_EQ(PointOf(InTown(), ABYSS_SHIP_AT), 0);
	const u32 ship = static_cast<u32>(PointOf(InTheWorld(), ABYSS_SHIP_AT));
	EXPECT_NEAR(ship >> 16, 51199, 1);
	EXPECT_NEAR(ship & 0xffff, 0, 1);
	GuestMemory mem = InTown();
	PutNumber<float>(mem, 0x187, 0);
	PutNumber<float>(mem, 0x189, -27200);
	EXPECT_EQ(PointOf(mem, ABYSS_SHIP_AT), 25600 << 16 | 12800);
}

TEST(TalesOfTheAbyss, TakesTheMapThatGoesWithTheStory)
{
	constexpr struct
	{
		s32 story, above, below;
	} expected[] = {{0, 1, 7}, {1003160, 1, 7}, {1012999, 1, 7}, {1013000, 1, 7}, {2013000, 2, 7}, {2022000, 2, 7}, {2022001, 1, 7}, {2022010, 3, 8},
		{3025060, 3, 8}, {3025070, 4, 9}, {3033999, 4, 9}, {3034000, 1, 7}, {4034000, 5, 9}, {4036270, 5, 9}, {4036280, 6, 9}, {4039999, 6, 9}, {4040000, 1, 7}};
	for (const auto& e : expected)
	{
		GuestMemory mem = InTown();
		PutNumber<s32>(mem, 0x88, e.story);
		EXPECT_EQ(mem.Read(GAME)[Scene], e.above) << e.story;
		PutNumber<s32>(mem, 0x183, 1);
		EXPECT_EQ(mem.Read(GAME)[Scene], e.below) << e.story;
	}
}

TEST(TalesOfTheAbyss, MarksThePlacesThatThePartyKnows)
{
	GuestMemory mem = InTown();
	EXPECT_EQ(PointOf(mem, ABYSS_MARKS_AT), 1 << 9);
	EXPECT_EQ(PointOf(mem, ABYSS_MARKS_AT + 1), 1 << (19 + 14 - 32) | 1 << (19 + 22 + 17 - 32));
	SetFlag(mem, 0x261, false);
	EXPECT_EQ(PointOf(mem, ABYSS_MARKS_AT), 0) << "it has not been there";
	SetFlag(mem, 0x261);
	PutNumber<s32>(mem, 0x183, 1);
	EXPECT_EQ(PointOf(mem, ABYSS_MARKS_AT), 0) << "it is not on the map of the world below";
	mem.Put<u32>(TOWNS + 9 * 0xd4 + 0x24 + 9 * 4, 1);
	EXPECT_EQ(PointOf(mem, ABYSS_MARKS_AT), 1 << 9);
	mem.Put<u32>(TOWNS_AT, 0);
	std::copy_n(InTown().Bytes().begin() + TOWNS + 9 * 0xd4, 0xd4, mem.Bytes().begin());
	mem.Put<u32>(0x24 + 9 * 4, 1);
	EXPECT_EQ(PointOf(mem, ABYSS_MARKS_AT), 0);
	PutNumber<s32>(mem, 0x183, 0);
	EXPECT_NE(PointOf(mem, ABYSS_MARKS_AT + 1), 0) << "the other lists are still there";
}

// ---- The kitchen ----

TEST(TalesOfTheAbyss, KnowsWhatIsThereForTheRecipe)
{
	GuestMemory mem = InTown();
	EXPECT_EQ(PointOf(mem, ABYSS_COOK_AT), 7 | 2 << ABYSS_COOK_SHIFT | 1 << ABYSS_LARDER_SHIFT) << "bread, but no cheese";
	PutItems(mem, 90, 1);
	EXPECT_EQ(PointOf(mem, ABYSS_COOK_AT) >> ABYSS_LARDER_SHIFT, 3);
	PutItems(mem, 84, 0);
	EXPECT_EQ(PointOf(mem, ABYSS_COOK_AT) >> ABYSS_LARDER_SHIFT, 2);
	PutItems(mem, 81, 1);
	EXPECT_EQ(PointOf(mem, ABYSS_COOK_AT) >> ABYSS_LARDER_SHIFT, 3);
	mem.Put<u8>(SAVED + 0x2114, 1);
	EXPECT_EQ(PointOf(mem, ABYSS_COOK_AT), 7 | 2 << ABYSS_COOK_SHIFT | ABYSS_SATED | 3 << ABYSS_LARDER_SHIFT);

	// The same kind twice takes two of it.
	mem.Put<s16>(RECIPES + 6 * 0xa0 + 10, 0x807);
	EXPECT_EQ(PointOf(mem, ABYSS_COOK_AT) >> ABYSS_LARDER_SHIFT, 1);
	PutItems(mem, 81, 2);
	EXPECT_EQ(PointOf(mem, ABYSS_COOK_AT) >> ABYSS_LARDER_SHIFT, 3);

	// The list ends with the first empty place, and a kind that is not there has nothing.
	mem.Put<s16>(RECIPES + 6 * 0xa0 + 10, 0);
	mem.Put<s16>(RECIPES + 6 * 0xa0 + 12, 1);
	EXPECT_EQ(PointOf(mem, ABYSS_COOK_AT) >> ABYSS_LARDER_SHIFT, 1);
	mem.Put<s16>(KINDS + 9 * 0x24 + 4, 1);
	mem.Put<s16>(RECIPES + 6 * 0xa0 + 8, 0x809);
	EXPECT_EQ(PointOf(mem, ABYSS_COOK_AT) >> ABYSS_LARDER_SHIFT, 0);
	mem.Put<s16>(RECIPES + 6 * 0xa0 + 8, 0x277);
	PutItems(mem, 0x277, 1);
	EXPECT_EQ(PointOf(mem, ABYSS_COOK_AT) >> ABYSS_LARDER_SHIFT, 0);
}

TEST(TalesOfTheAbyss, HasNoRecipeThatThePartyDoesNotKnow)
{
	const GuestMemory good = InTown();
	const auto without = [&](u32 address, auto value) {
		GuestMemory mem = good;
		mem.Put(address, value);
		return PointOf(mem, ABYSS_COOK_AT);
	};
	EXPECT_EQ(without(SAVED + 0x2110, u32(1 << 6)), 0);
	EXPECT_EQ(without(SAVED + 0x2115, u8(0)), 0);
	EXPECT_EQ(without(SAVED + 0x2116, u8(8)), 0);
	EXPECT_EQ(without(BOOK + 4, u32(6)), 0);
	EXPECT_EQ(without(BOOK + 8, u32(0)), 0);
	EXPECT_EQ(without(BOOK + 0x10, u32(0)), 0);
	GuestMemory mem = good;
	std::copy_n(good.Bytes().begin() + BOOK, 0x14, mem.Bytes().begin());
	mem.Put<u32>(COOKBOOK_AT, 0);
	EXPECT_EQ(PointOf(mem, ABYSS_COOK_AT), 0);
	mem = good;
	mem.Put<u32>(SAVED + 0x2110, ~0u);
	mem.Put<u8>(SAVED + 0x2115, 0);
	EXPECT_EQ(PointOf(mem, ABYSS_COOK_AT), 0);
	mem.Put<u32>(BOOK + 4, 30);
	mem.Put<u8>(SAVED + 0x2115, 21);
	EXPECT_EQ(PointOf(mem, ABYSS_COOK_AT), 0) << "the page has no more names";
}

// ---- A fight ----

TEST(TalesOfTheAbyss, ReadsTheFighters)
{
	const Frame f = Fighting().Read(GAME);
	EXPECT_EQ(f[AbyssPlace], ABYSS_FIGHT);
	EXPECT_EQ(f[Scene], InTheWorld().Read(GAME)[Scene]) << "the map is not loaded again after each fight";
	ASSERT_EQ(f[Members], 3);
	constexpr u32 who[] = {5, 3, 1}, limits[] = {0, 40, 80};
	for (u32 i = 0; i < 3; i++)
	{
		const u32 states = static_cast<u32>(f[Points + i * ABYSS_MEMBER_SIZE + ABYSS_STATES]);
		EXPECT_EQ(states >> ABYSS_WHO_SHIFT & 15, who[i]);
		EXPECT_EQ(states >> ABYSS_LIMIT_SHIFT, limits[i]) << "as it is in the fight";
		EXPECT_EQ(f[Points + i * ABYSS_MEMBER_SIZE + ABYSS_HEALTH], static_cast<s32>(1000 + i) << 16 | static_cast<s32>(3000 + i));
		EXPECT_EQ(f[Points + i * ABYSS_MEMBER_SIZE + ABYSS_TECH], static_cast<s32>(100 + i) << 16 | static_cast<s32>(300 + i));
	}
	EXPECT_EQ(f[Selected], 1);
	GuestMemory two = Fighting();
	two.Put<u8>(Unit(0) + 0x249, 0x81);
	EXPECT_EQ(two.Read(GAME)[Selected], 1) << "the first one of two players";
}

TEST(TalesOfTheAbyss, HasTheArtesOnTheButtons)
{
	GuestMemory mem = Fighting();
	const auto artes = [&]() {
		const Frame f = mem.Read(GAME);
		return std::vector<s32>(&f[Points + ABYSS_ARTES_AT], &f[Points + ABYSS_ARTES_AT] + ABYSS_ARTES);
	};
	const auto arte = [](u32 number, u32 changed, u32 cost, u32 by) {
		return static_cast<s32>(number | changed << ABYSS_CHANGED_SHIFT | cost << ABYSS_COST_SHIFT | by << ABYSS_BY_SHIFT);
	};
	EXPECT_EQ(artes(), (std::vector<s32>{arte(86, 87, 24, 3), arte(84, 0, 18, 3), 0, 0, 0, arte(45, 0, 9, 2), 0, 0}))
		<< "the player has not seen what the second one becomes";
	mem.Put<u32>(Person(3) + 0x34c, 6);
	EXPECT_EQ(artes()[1], arte(84, 85, 18, 3));
	mem.Put<u32>(ARTES + 84 * 0x3c + 0x18, 0x11d);
	EXPECT_EQ(artes()[1], arte(84, 0, 18, 3));
	for (const u32 nobody : {0u, 8u})
	{
		mem.Put<u16>(Person(3) + 0xfc + 4, static_cast<u16>(nobody));
		EXPECT_EQ(artes()[5], 0) << nobody;
	}
	mem.Put<u32>(ARTES_AT, 0);
	EXPECT_EQ(artes(), std::vector<s32>(8));

	// Nobody is the player's.
	mem = Fighting();
	mem.Put<u8>(Unit(1) + 0x249, 0x42);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Selected], -1);
	EXPECT_EQ(f[Points + ABYSS_ARTES_AT], 0);
	EXPECT_EQ(TextOf(f, ABYSS_FOE_NAME_AT, ABYSS_FOE_NAME_SIZE), "");
}

TEST(TalesOfTheAbyss, SaysOfAFoeWhatThePlayerHasFoundOut)
{
	GuestMemory mem = Fighting();
	const auto foe = [&]() {
		const Frame f = mem.Read(GAME);
		const s32* values = &f[Points + ABYSS_FOE_AT];
		return std::tuple(TextOf(f, ABYSS_FOE_NAME_AT, ABYSS_FOE_NAME_SIZE), values[ABYSS_FOE_LEFT], values[ABYSS_FOE_MOST], values[ABYSS_FOE_KNOWN]);
	};
	const std::string name = "Primeval Cheagle";
	constexpr s32 WEAK = 1 | 1 << 8, STRONG = 2 << 4 | 2 << 6;
	EXPECT_EQ(foe(), std::tuple(name, 1234, 5678, WEAK | STRONG));
	for (const auto& [known, left, most, elements] :
		{std::tuple(0x01, 0, 0, 0), {0x02, 1234, 5678, 0}, {0x20, 0, 0, WEAK}, {0x40, 0, 0, STRONG}, {0x9d, 0, 0, 0}})
	{
		mem.Put<u8>(SAVED + 0x3d0c4 + 50, static_cast<u8>(known));
		EXPECT_EQ(foe(), std::tuple(name, left, most, elements)) << std::hex << known;
	}
	mem = Fighting();
	mem.Put<s32>(FOES + 5 * 0x1000 + 0x804, -3);
	mem.Put<s32>(FOES + 5 * 0x1000 + 0x80c, -3);
	EXPECT_EQ(foe(), std::tuple(name, 0, 0, WEAK | STRONG));
	const std::tuple nothing(std::string(), 0, 0, 0);
	for (const u32 outside : {FIGHT + 0x10000, Unit(24)})
	{
		mem = Fighting();
		std::copy_n(mem.Bytes().begin() + Unit(5), 0x300, mem.Bytes().begin() + outside);
		mem.Put<u32>(Unit(1) + 0x40, outside);
		EXPECT_EQ(foe(), nothing) << std::hex << outside;
	}
	for (const auto& [address, value] : {std::pair(Unit(1) + 0x40, 0u), {Unit(1) + 0x40, Unit(24)}, {Unit(1) + 0x40, FIGHT}, {Unit(1) + 0x40, Unit(0)},
			 {Unit(5) + 0x30, 0u}, {Unit(5) + 0x2c, 0u}, {Unit(5) + 0x24c, 320u << 16}})
	{
		mem = Fighting();
		mem.Put<u32>(address, value);
		EXPECT_EQ(foe(), nothing) << std::hex << address << " " << value;
	}
}

// ---- The pictures ----

namespace
{
	enum : u32
	{
		DIARY_PART,
		PLACES_PART,
		ARTES_PART,
		ITEMS_PART,
		RECIPES_PART,
		KINDS_PART,
	};

	Collector FromMemory(const GuestMemory& mem, u32 part)
	{
		Collector out;
		std::vector<Snapshot> shots = TexturesInMemory(GAME, DISC_PART << (1 + part));
		CaptureMain(shots, mem.Bytes());
		PublishTextures(shots, out.Sink());
		return out;
	}

	constexpr u32 ENTRY = 14, ENTRY_NAME = 4;

	float NumberAt(const Picture& picture, u32 at)
	{
		const u32* halves = &picture.pixels[at * 2];
		return std::bit_cast<float>(halves[0] << 16 | (halves[1] & 0xffff));
	}

	std::string LettersAt(const Picture& picture, u32 at, u32 most)
	{
		std::string text;
		for (u32 i = 0; i < most; i++)
			text += static_cast<char>(static_cast<u32>(NumberAt(picture, at + i / 3)) >> i % 3 * 8 & 0xff);
		return text.substr(0, text.find('\0'));
	}

	/// The names of the tables, which the towns do not need.
	GuestMemory WithTables()
	{
		GuestMemory mem = InTown();
		mem.Put<u32>(ITEMS_AT, ITEMS);
		mem.Put<u32>(ITEMS + 0xc, ITEM_ROWS);
		mem.Put<u32>(ARTES_AT, ARTES);
		mem.Put<u32>(ITEM_ROWS + 98 * 0x3c, NAMES + 0x201);
		mem.Put<u32>(ITEM_ROWS + 99 * 0x3c, NAMES + 0x201);
		PutText(mem, NAMES + 0x201, "The last of the ingredients is long");
		mem.Put<u32>(ARTES + 86 * 0x3c, NAMES + 0x240);
		PutText(mem, NAMES + 0x240, "Rending Thrust\x81");
		mem.Put<u8>(ARTES + 86 * 0x3c + 0x10, 9);
		mem.Put<u8>(ARTES + 86 * 0x3c + 0x12, 3);
		mem.Put<u8>(ARTES + 86 * 0x3c + 0x13, 2);
		mem.Put<u32>(RECIPES + 6 * 0xa0, NAMES + 0x280);
		PutText(mem, NAMES + 0x280, "Pizza");
		mem.Put<u32>(KINDS + 7 * 0x24, NAMES + 0x2c0);
		PutText(mem, NAMES + 0x2c0, "Any Bread");
		return mem;
	}
} // namespace

TEST(TalesOfTheAbyss, TakesTheNewestPageOfTheSynopsis)
{
	GuestMemory mem = InTown();
	Collector out = FromMemory(mem, DIARY_PART);
	ASSERT_EQ(out.pictures.size(), 1u);
	EXPECT_EQ(out.pictures[0].name, "diary");
	EXPECT_EQ(NumberAt(out.pictures[0], 0), static_cast<float>(mem.Read(GAME)[AbyssDiary]));
	EXPECT_EQ(LettersAt(out.pictures[0], 1, 200), "The Talking Cheagle\t   We met it.\n\n   Then we left.");
	mem.Put<u8>(SAVED + 0x4e048 + 2, 2);
	EXPECT_EQ(LettersAt(FromMemory(mem, DIARY_PART).pictures.at(0), 1, 200), "The Talking Cheagle\tAnd came back.");
	PutText(mem, TEXTS + 0x200, std::string(5000, 'x'));
	EXPECT_EQ(LettersAt(FromMemory(mem, DIARY_PART).pictures.at(0), 1, 831 * 3).size(), 831 * 3 - 3u) << "as much as there is room for";
	mem.Put<u8>(SAVED + 0x4e048 + 2, 0);
	EXPECT_TRUE(FromMemory(mem, DIARY_PART).pictures.empty()) << "a chapter without a page";
	mem.Put<u32>(SAVED_AT, 0);
	EXPECT_TRUE(FromMemory(mem, DIARY_PART).pictures.empty());
}

TEST(TalesOfTheAbyss, TakesTheNamesOutOfTheGamesTables)
{
	GuestMemory mem = WithTables();
	const Picture places = FromMemory(mem, PLACES_PART).pictures.at(0);
	EXPECT_EQ(places.name, "places");
	EXPECT_EQ(places.width * places.height, static_cast<int>((19 + 22 + 18) * ENTRY * 2));
	const auto name = [](const Picture& picture, u32 row) { return LettersAt(picture, row * ENTRY + ENTRY_NAME, 30); };
	EXPECT_EQ(name(places, 9), "Daath");
	EXPECT_EQ(NumberAt(places, 9 * ENTRY), 121.9f);
	EXPECT_EQ(NumberAt(places, 9 * ENTRY + 1), 225.9f);
	EXPECT_EQ(name(places, 19 + 14), "Mt. Zaleho");
	EXPECT_EQ(name(places, 19 + 22 + 17), "Search Point 18");

	const Picture artes = FromMemory(mem, ARTES_PART).pictures.at(0);
	EXPECT_EQ(artes.name, "artes");
	EXPECT_EQ(name(artes, 86), "Rending Thrust?");
	EXPECT_EQ(NumberAt(artes, 86 * ENTRY), 9);
	EXPECT_EQ(NumberAt(artes, 86 * ENTRY + 1), 3);
	EXPECT_EQ(NumberAt(artes, 86 * ENTRY + 2), 2);

	const Picture items = FromMemory(mem, ITEMS_PART).pictures.at(0);
	EXPECT_EQ(items.name, "items");
	EXPECT_EQ(name(items, 98), "The last of the ingredients is");
	EXPECT_EQ(name(items, 99), "The last of the ingredients is");

	const Picture recipes = FromMemory(mem, RECIPES_PART).pictures.at(0);
	EXPECT_EQ(recipes.name, "recipes");
	EXPECT_EQ(name(recipes, 6), "Pizza");
	EXPECT_EQ(NumberAt(recipes, 6 * ENTRY), 0x807);
	EXPECT_EQ(NumberAt(recipes, 6 * ENTRY + 1), 90);

	const Picture kinds = FromMemory(mem, KINDS_PART).pictures.at(0);
	EXPECT_EQ(kinds.name, "kinds");
	EXPECT_EQ(name(kinds, 7), "Any Bread");

	for (const u32 wild : {0u, 0xffffff00u, 0x01ffff00u, 0x80000000u})
	{
		for (const auto& [pointer, part] : {std::pair(TOWNS_AT, PLACES_PART), {DUNGEONS_AT, PLACES_PART}, {POINTS_AT, PLACES_PART}, {ARTES_AT, ARTES_PART},
				 {ITEMS_AT, ITEMS_PART}, {ITEMS + 0xc, ITEMS_PART}, {COOKBOOK_AT, RECIPES_PART}, {BOOK + 8, RECIPES_PART}, {BOOK + 0x10, KINDS_PART}})
		{
			mem = WithTables();
			mem.Put<u32>(pointer, wild);
			EXPECT_TRUE(FromMemory(mem, part).pictures.empty()) << std::hex << pointer << " " << wild;
		}
	}
}

// ---- The pictures on the disc ----

namespace
{
	constexpr u32 SECTOR = 2048, ARCHIVE = 100, ARCHIVE_HEADER = 3;
	using Files = std::map<std::string, std::vector<u8>>;

	void AddEntry(std::vector<u8>& directory, size_t& at, std::string_view name, u32 sector, u32 size)
	{
		directory[at] = static_cast<u8>((33 + name.size() + 1) & ~size_t(1));
		std::memcpy(&directory[at + 2], &sector, 4);
		std::memcpy(&directory[at + 10], &size, 4);
		directory[at + 32] = static_cast<u8>(name.size());
		std::copy(name.begin(), name.end(), directory.begin() + at + 33);
		at += directory[at];
	}

	void AddVolume(Disc& disc, u32 base)
	{
		std::vector<u8>& volume = disc.Add(base + 16, SECTOR);
		std::copy_n("CD001", 5, volume.begin() + 1);
		size_t at = 156;
		AddEntry(volume, at, std::string_view("\0", 1), 20, SECTOR);
	}

	/// The game's disc: one large file, in which the others are as on a disc of their own.
	Disc WithFiles(const Files& files)
	{
		Disc disc;
		constexpr u32 inside = ARCHIVE + ARCHIVE_HEADER;
		AddVolume(disc, 0);
		AddVolume(disc, inside);
		disc.Add(inside + 20, SECTOR);
		u32 next = 21;
		size_t entry = 0;
		for (const auto& [name, bytes] : files)
		{
			AddEntry(disc.At(inside + 20), entry, name + ";1", next, static_cast<u32>(bytes.size()));
			disc.Add(inside + next, bytes.size()) = bytes;
			next += static_cast<u32>(bytes.size() / SECTOR) + 1;
		}
		size_t at = 0;
		AddEntry(disc.Add(20, SECTOR), at, "TO7ROOT.CVM;1", ARCHIVE, (ARCHIVE_HEADER + next) * SECTOR);
		return disc;
	}

	void Append(std::vector<u8>& file, const std::vector<u8>& part) { file.insert(file.end(), part.begin(), part.end()); }

	/// One picture for a file of many. The palettes after the first one are each one brighter in blue.
	std::vector<u8> PictureOf(int width, int height, int depth, u32 palettes = 1, bool alpha = true)
	{
		constexpr u32 HEAD = 0x30;
		std::vector<u8> picture(HEAD);
		const std::vector<u8> pixels = LinearPixels(width, height, depth);
		Append(picture, pixels);
		for (u32 k = 0; k < palettes; k++)
		{
			const std::vector<u8> palette = LinearPalette(depth);
			for (size_t i = 0; i < palette.size(); i++)
			{
				if (alpha || i % 4 < 3)
					picture.push_back(static_cast<u8>(palette[i] + (i % 4 == 2 ? k : 0)));
			}
		}
		const u32 size = static_cast<u32>(picture.size()), bytes = static_cast<u32>(pixels.size());
		std::memcpy(&picture[0], &size, 4);
		std::memcpy(&picture[8], &bytes, 4);
		picture[0xc] = HEAD;
		picture[0x12] = alpha ? 3 : 2;
		picture[0x13] = depth == 4 ? 4 : 5;
		const u16 sides[2] = {static_cast<u16>(width), static_cast<u16>(height)};
		std::memcpy(&picture[0x14], sides, 4);
		return picture;
	}

	std::vector<u8> PictureFile(const std::vector<std::vector<u8>>& pictures)
	{
		std::vector<u8> file(16);
		std::copy_n("TIM2", 4, file.begin());
		file[6] = static_cast<u8>(pictures.size());
		for (const std::vector<u8>& picture : pictures)
			Append(file, picture);
		return file;
	}

	constexpr u32 MAP_PIXELS = 0x124, MAP_SIDE = 512, MAP_PALETTE = MAP_PIXELS + MAP_SIDE * MAP_SIDE + 0x50;

	/// The file of the fights, whose first part is packed: every byte as it is, but for a run of 200, a place that is copied from
	/// what came before it, and two that are copied from what is there before the first byte. `part` is where it says that the third
	/// file starts, and `more` how many bytes come after everything.
	constexpr u32 THIRD_PART = 0x90;
	std::vector<u8> FightFile(u32 part = THIRD_PART, u32 more = 0)
	{
		constexpr u32 PART = THIRD_PART, FIRST_SIZE = 0xff00;
		std::vector<u8> parts(PART), first(FIRST_SIZE);
		std::memcpy(&first[0], &FIRST_SIZE, 4);
		const std::vector<u8> sheet = PictureFile({first, PictureOf(256, 256, 4, 40)});
		std::memcpy(&parts[12], &part, 4);
		std::fill(parts.begin() + 0x20, parts.begin() + 0x20 + 40, u8(200));
		Append(parts, sheet);
		std::vector<u8> packed(9);
		packed[0] = 3;
		const u32 size = static_cast<u32>(parts.size()) + more;
		std::memcpy(&packed[5], &size, 4);
		size_t flags = 0;
		int left = 0;
		const auto put = [&](bool as_it_is, std::initializer_list<u8> bytes) {
			if (!left)
			{
				flags = packed.size();
				packed.push_back(0);
				left = 8;
			}
			packed[flags] |= as_it_is << (8 - left--);
			packed.insert(packed.end(), bytes);
		};
		for (size_t i = 0; i < parts.size();)
		{
			if (i == 0x20)
			{
				put(false, {21 - 19, 0x0f, 200}); // 21 times
				put(false, {200, 0x9f}); // 12 times
				i += 33;
			}
			else if (i == 0x20 + 33)
			{
				const u32 at = (0xfef + i - 5) & 0xfff;
				put(false, {static_cast<u8>(at), static_cast<u8>(at >> 4 & 0xf0 | (7 - 3))});
				i += 7;
			}
			else if (i == 11 && part == PART)
			{
				put(false, {(PART * 8 - 1) & 255, (PART * 8 - 1) >> 4 & 0xf0}); // 0, PART, 0
				i += 3;
			}
			else if (i == PART + 16)
			{
				constexpr u32 at = 256 * 8; // 0, 255, 0: the size of the first picture
				put(false, {at & 255, at >> 4 & 0xf0});
				i += 3;
			}
			else
			{
				put(true, {parts[i++]});
			}
		}
		for (u32 i = 0; i < more; i += 19 + 255)
			put(false, {255, 0x0f, 0});
		packed.resize(packed.size() + 8);
		std::vector<u8> file(16);
		file[4] = 16;
		Append(file, packed);
		return file;
	}

	/// The menus' pictures, the fourth of which is the first that the page needs.
	std::vector<u8> MenuFile(const std::vector<u8>& fourth)
	{
		std::vector<std::vector<u8>> menu;
		for (int i = 0; i < 130; i++)
			menu.push_back(PictureOf(16 + i % 4 * 8, 8, 4, 6));
		menu[3] = fourth;
		menu[10] = PictureOf(32, 16, 8, 1, false);
		return PictureFile(menu);
	}

	const Files& GameFiles()
	{
		static const Files files = [] {
			std::vector<u8> map(MAP_PALETTE + 1024);
			GSLocalMemory mem;
			const std::vector<u8> pixels = UploadPixels(mem, MAP_SIDE, MAP_SIDE, 8), palette = LinearPalette(8);
			std::copy(pixels.begin(), pixels.end(), map.begin() + MAP_PIXELS);
			std::copy(palette.begin(), palette.end(), map.begin() + MAP_PALETTE);
			return Files{{"BTL_USU.BIN", FightFile()}, {"_FONTB.TM2", PictureFile({PictureOf(256, 256, 4), PictureOf(8, 8, 4), PictureOf(256, 256, 4)})}, {"_S_MENU.TM2", MenuFile(PictureOf(32, 16, 8))},
				{"_S_WORLDMAP3.TXD", map}, {"_S_WORLDMAPB2.TXD", map}};
		}();
		return files;
	}

	const Picture* Find(const Collector& out, std::string_view name)
	{
		const auto it = std::ranges::find(out.pictures, name, &Picture::name);
		return it == out.pictures.end() ? nullptr : &*it;
	}
} // namespace

TEST(TalesOfTheAbyss, FindsItsPicturesOnTheDisc)
{
	Disc disc = WithFiles(GameFiles());
	Collector out;
	EXPECT_TRUE(PublishDisc(GAME, disc.Reader(), out.Sink(), 4));
	ASSERT_TRUE(Find(out, "map"));
	ExpectMadeUpPicture(*Find(out, "map"), 512, 512, 8);
	ASSERT_TRUE(Find(out, "gold"));
	ExpectMadeUpPicture(*Find(out, "gold"), 32, 16, 8);
	ASSERT_TRUE(Find(out, "face1") && Find(out, "fallen1") && Find(out, "element1") && Find(out, "words"));
	ExpectMadeUpPicture(*Find(out, "face1"), 16 + 70 % 4 * 8, 8, 4);
	const Picture &face = *Find(out, "face1"), &fallen = *Find(out, "fallen1");
	EXPECT_EQ(fallen.pixels[1], face.pixels[1] + 1) << "the same picture with its second palette";
	EXPECT_EQ(Find(out, "element1")->pixels[1], Find(out, "element3")->pixels[1] + 3);
	EXPECT_TRUE(std::ranges::all_of(Find(out, "words")->pixels, [](u32 pixel) { return pixel >> 24 == 255; })) << "a palette without transparency";
	for (const char* name : {"states", "element6", "face8", "fallen8", "directions", "stick", "letters"})
		EXPECT_TRUE(Find(out, name)) << name;
	EXPECT_EQ(out.pictures.size(), 1 + 2 + 6 + 16 + 2 + 2u);

	Collector below;
	EXPECT_TRUE(PublishDisc(GAME, disc.Reader(), below.Sink(), 9)) << "the world below";
	EXPECT_TRUE(Find(below, "map"));
	Collector other;
	EXPECT_FALSE(PublishDisc(GAME, disc.Reader(), other.Sink(), 1)) << "there is no such map here";
	EXPECT_TRUE(PublishDisc(GAME, disc.Reader(), other.Sink(), 0)) << "without a map";
	EXPECT_EQ(other.pictures.size(), out.pictures.size() - 1);
	Collector few;
	few.limit = 3;
	EXPECT_FALSE(PublishDisc(GAME, disc.Reader(), few.Sink(), 4));
	EXPECT_EQ(few.pictures.size(), 3u) << "nobody wants the rest";
}

TEST(TalesOfTheAbyss, SortsTheLettersByTheirCharacters)
{
	Disc disc = WithFiles(GameFiles());
	Collector out;
	EXPECT_TRUE(PublishDisc(GAME, disc.Reader(), out.Sink(), 0));
	const Picture* letters = Find(out, "letters");
	ASSERT_TRUE(letters);
	ASSERT_EQ(letters->width, 384);
	ASSERT_EQ(letters->height, 192);
	constexpr struct
	{
		char letter;
		int column, row, lower; // on its sheet, and how far below its line it goes
	} expected[] = {{'0', 5, 0, 0}, {'9', 4, 1, 0}, {'A', 2, 2, 0}, {'Z', 7, 4, 0}, {'a', 5, 5, 0}, {'g', 1, 6, 6}, {'z', 0, 8, 0}, {'j', 4, 6, 4}, {'p', 0, 7, 6}, {'q', 1, 7, 2}, {'y', 9, 7, 7},
		{'.', 4, 0, 0}, {',', 3, 0, 3}, {';', 7, 0, 3}, {'%', 3, 8, 0}};
	for (const auto& e : expected)
	{
		const int cell = e.letter - ' ', left = cell % 16 * 24, top = cell / 16 * 32 + e.lower;
		for (int y = 0; y < 24; y++)
		{
			for (int x = 0; x < 24; x++)
				ASSERT_EQ(letters->pixels[(top + y) * 384 + left + x], ArgbColour(IndexAt(e.column * 24 + x, e.row * 24 + y, 4))) << e.letter << " " << x << " " << y;
		}
	}
	for (const char missing : {' ', '$', '@', '^'})
		EXPECT_EQ(letters->pixels[((missing - ' ') / 16 * 32 + 5) * 384 + (missing - ' ') % 16 * 24 + 5], 0u) << missing;
}

TEST(TalesOfTheAbyss, HasTheSignsOfAFight)
{
	Disc disc = WithFiles(GameFiles());
	Collector out;
	EXPECT_TRUE(PublishDisc(GAME, disc.Reader(), out.Sink(), 0));
	const Picture* states = Find(out, "states");
	ASSERT_TRUE(states);
	constexpr int SIDE = ABYSS_STATE_SIDE;
	constexpr struct
	{
		int x, y;
		u32 palette;
	} expected[] = {{169, 73, 24}, {145, 73, 23}, {73, 73, 20}, {193, 73, 25}, {121, 73, 22}, {97, 73, 21}, {97, 97, 31}, {49, 73, 26}, {49, 97, 29}, {73, 97, 30},
		{25, 97, 28}, {121, 97, 32}};
	constexpr int COUNT = static_cast<int>(std::size(expected));
	ASSERT_EQ(states->width, COUNT * SIDE);
	ASSERT_EQ(states->height, SIDE);
	for (int i = 0; i < COUNT; i++)
	{
		for (int y = 0; y < SIDE; y++)
		{
			for (int x = 0; x < SIDE; x++)
			{
				const u32 colour = ArgbColour(IndexAt(expected[i].x + x, expected[i].y + y, 4));
				ASSERT_EQ(states->pixels[(y * COUNT + i) * SIDE + x], (colour & ~255u) | ((colour + expected[i].palette) & 255)) << i << " " << x << " " << y;
			}
		}
	}
}

TEST(TalesOfTheAbyss, StaysInsideOfDamagedFiles)
{
	const auto result = [](const Files& files) {
		Disc disc = WithFiles(files);
		Collector out;
		const SectorReader read = [reader = disc.Reader()](u32 sector, std::span<u8> dest) {
			EXPECT_LE(dest.size(), 1u << 20);
			return reader(sector, dest);
		};
		return PublishDisc(GAME, read, out.Sink(), 4);
	};
	EXPECT_TRUE(result(GameFiles()));
	for (const auto& [path, bytes] : GameFiles())
	{
		if (path == "_S_WORLDMAPB2.TXD")
			continue;
		Files files = GameFiles();
		files.erase(path);
		EXPECT_FALSE(result(files)) << "without " << path;
		for (const size_t size : {size_t(3), size_t(20), size_t(0x50), bytes.size() - 1})
		{
			files[path] = std::vector<u8>(bytes.begin(), bytes.begin() + size);
			// What is at the end of these two is not the page's.
			EXPECT_EQ(result(files), (path == "_S_MENU.TM2" || path == "BTL_USU.BIN") && size == bytes.size() - 1) << "the first " << size << " of " << path;
		}
		files[path] = std::vector<u8>((1 << 20) + 1);
		EXPECT_FALSE(result(files)) << "too large: " << path;
	}
	const auto fights = [&](std::vector<u8> file, size_t at = 0, u32 value = 0, size_t size = 0) {
		Files files = GameFiles();
		std::memcpy(&file[at], &value, size);
		files["BTL_USU.BIN"] = std::move(file);
		return result(files);
	};
	EXPECT_TRUE(fights(FightFile(THIRD_PART, 5000))) << "nobody reads what comes after the signs";
	EXPECT_FALSE(fights(FightFile(THIRD_PART, 1 << 20))) << "more than there is room for";
	EXPECT_FALSE(fights(FightFile(), 16, 2, 1)) << "packed in another way";
	EXPECT_FALSE(fights(FightFile(), 16 + 5, 0, 4)) << "nothing in it";
	for (const u32 wild : {0u, 0x7ffffff0u, 0xfffffff0u})
	{
		EXPECT_FALSE(fights(FightFile(), 4, wild, 4)) << "a first file at " << wild;
		EXPECT_FALSE(fights(FightFile(wild))) << "a third part at " << wild;
	}
	const auto changed = [&](size_t at, u32 value, size_t size = 4) {
		Files files = GameFiles();
		std::memcpy(&files["_FONTB.TM2"][at], &value, size);
		return result(files);
	};
	EXPECT_TRUE(changed(0x10 + 4, 1)) << "nobody reads this";
	EXPECT_FALSE(changed(0, 0)) << "another kind of file";
	EXPECT_FALSE(changed(6, 2, 2)) << "too few pictures";
	EXPECT_FALSE(changed(0x10, 0xffffff00)) << "the next one is behind the end";
	EXPECT_FALSE(changed(0x18, 0xffffffff)) << "too many pixels";
	EXPECT_FALSE(changed(0x18, 100)) << "too few pixels";
	EXPECT_FALSE(changed(0x1c, 0xffff, 2)) << "a head that is too long";
	EXPECT_FALSE(changed(0x22, 1, 1)) << "colours of another size";
	EXPECT_FALSE(changed(0x23, 3, 1)) << "pixels that are colours";
	for (const u32 side : {0u, 513u, 0xffffu})
	{
		EXPECT_FALSE(changed(0x24, side, 2)) << side;
		EXPECT_FALSE(changed(0x26, side, 2)) << side;
	}
	EXPECT_FALSE(changed(0x24, 128, 2)) << "not a sheet of letters";
	const auto with = [&](const std::vector<u8>& fourth, size_t cut = SIZE_MAX) {
		Files files = GameFiles();
		std::vector<u8>& menu = files["_S_MENU.TM2"] = MenuFile(fourth);
		menu.resize(std::min(menu.size(), cut));
		return result(files);
	};
	const std::vector<u8> good = PictureOf(32, 16, 8);
	const auto head = [&](size_t at, u8 value) {
		std::vector<u8> picture = good;
		picture[at] = value;
		return picture;
	};
	EXPECT_TRUE(with(good));
	EXPECT_FALSE(with(head(0x13, 6))) << "neither 16 nor 256 colours";
	EXPECT_FALSE(with(head(0x12, 1))) << "colours of two bytes";
	EXPECT_FALSE(with(head(0x14, 0))) << "no width";
	EXPECT_FALSE(with(head(0x16, 0))) << "no height";
	EXPECT_TRUE(with(PictureOf(512, 2, 4)));
	EXPECT_FALSE(with(PictureOf(520, 2, 4))) << "wider than any";
	EXPECT_FALSE(with(PictureOf(2, 520, 4))) << "higher than any";
	const size_t fourth = 16 + PictureOf(16, 8, 4, 6).size() + PictureOf(24, 8, 4, 6).size() + PictureOf(32, 8, 4, 6).size();
	EXPECT_FALSE(with(head(0xd, 0xff), fourth + 0x30)) << "its pixels are behind the end";
	Collector out;
	EXPECT_FALSE(PublishDisc(GAME, Disc().Reader(), out.Sink(), 0)) << "no disc";
	Disc shorter = WithFiles(GameFiles());
	const u32 size = (ARCHIVE_HEADER + 17) * SECTOR;
	std::memcpy(&shorter.At(20)[10], &size, 4);
	EXPECT_FALSE(PublishDisc(GAME, shorter.Reader(), out.Sink(), 0)) << "the files are behind its end";
	EXPECT_TRUE(out.pictures.empty());
}

// ---- The game's own gauges ----

namespace
{
	constexpr u32 CHOICE = FIELD + 0x8e498, COMPASS = FIELD + 0x8e1c4, ROUND_MAP = FIELD + 0x8e1ec, GAUGES = 0x6c1150;
	constexpr u32 ALL = ~Bit(Item::Other), MAPS = Bit(Item::Map) | Bit(Item::Compass);

	GuestMemory WithGauges()
	{
		GuestMemory mem = Fighting();
		for (u32 i = 0; i < 4; i++)
		{
			mem.Put<float>(GAUGES + i * 8, 36.0f + 152 * i);
			mem.Put<float>(GAUGES + i * 8 + 4, 400);
		}
		return mem;
	}

	void ExpectHidden(const GuestMemory& before, u32 items, const GuestMemory& after)
	{
		ExpectTheReaderDoesNotNotice(GAME, before.Bytes());
		std::vector<u8> memory = before.Bytes();
		OwnDisplay display;
		EXPECT_TRUE(display.Update(GAME, memory, items, false));
		EXPECT_EQ(memory, after.Bytes());
		EXPECT_FALSE(display.Update(GAME, memory, items, false));
		EXPECT_TRUE(display.Update(GAME, memory, 0, false));
		EXPECT_EQ(memory, before.Bytes());
		memory = after.Bytes();
		EXPECT_TRUE(AfterLoading().Update(GAME, memory, 0, false)) << "saved without them";
		EXPECT_EQ(memory, before.Bytes());
	}
} // namespace

TEST(TalesOfTheAbyss, ItsMapsLeaveTheWorldMap)
{
	GuestMemory expected = InTheWorld();
	expected.Put<float>(COMPASS, -70);
	ExpectHidden(InTheWorld(), Bit(Item::Compass), expected);
	expected.Put<float>(ROUND_MAP, 592);
	ExpectHidden(InTheWorld(), MAPS, expected);
	ExpectHidden(InTheWorld(), ALL, expected);
	std::vector<u8> town = InTown().Bytes();
	OwnDisplay display;
	EXPECT_FALSE(display.Update(GAME, town, ALL, false)) << "there is nothing of it in a town";
}

TEST(TalesOfTheAbyss, WhatThePlayerHasSwitchedOffStaysOff)
{
	// The small compass alone.
	GuestMemory mem = InTheWorld();
	mem.Put<u32>(CHOICE, 1);
	mem.Put<float>(COMPASS, 50);
	mem.Put<float>(ROUND_MAP, 592);
	GuestMemory expected = mem;
	expected.Put<float>(COMPASS, -70);
	ExpectHidden(mem, MAPS, expected);

	// He goes from both to nothing while they are away.
	mem = InTheWorld();
	OwnDisplay display;
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), MAPS, false));
	mem.Put<u32>(CHOICE, 2);
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), MAPS, false));
	const std::vector<u8> before = mem.Bytes();
	display.Update(GAME, mem.Bytes(), 0, false);
	EXPECT_EQ(mem.Bytes(), before) << "nothing to put back";

	// And back again.
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), MAPS, false));
	mem.Put<u32>(CHOICE, 0);
	mem.Put<float>(COMPASS, 70);
	mem.Put<float>(ROUND_MAP, 432);
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), MAPS, false));
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), 0, false));
	EXPECT_EQ(mem.Bytes(), InTheWorld().Bytes());
}

TEST(TalesOfTheAbyss, ItsFightersLeaveTheScreen)
{
	GuestMemory expected = WithGauges();
	for (u32 i = 0; i < 4; i++)
		expected.Put<float>(GAUGES + i * 8 + 4, 528);
	ExpectHidden(WithGauges(), Bit(Item::Party), expected);
	GuestMemory mem = WithGauges();
	mem.Put<float>(GAUGES + 8 + 4, 300);
	OwnDisplay display;
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), Bit(Item::Party), false));
	expected.Put<float>(GAUGES + 8 + 4, 300);
	EXPECT_EQ(mem.Bytes(), expected.Bytes()) << "what the game has elsewhere stays there";
}

TEST(TalesOfTheAbyss, LeavesWhatOnlyLooksLikeItsGauges)
{
	// The program of the fights is not the only one that is loaded there, and the object of the last fight can still be found.
	const auto stays = [](GuestMemory mem) {
		const std::vector<u8> before = mem.Bytes();
		OwnDisplay display;
		EXPECT_FALSE(display.Update(GAME, mem.Bytes(), ALL, false));
		EXPECT_EQ(mem.Bytes(), before);
		// The same with the values that a hidden gauge has.
		for (u32 i = 0; i < 4; i++)
			mem.Put<float>(GAUGES + i * 8 + 4, 528);
		mem.Put<float>(COMPASS - FIELD, -70);
		const std::vector<u8> hidden = mem.Bytes();
		EXPECT_FALSE(AfterLoading().Update(GAME, mem.Bytes(), 0, false));
		EXPECT_EQ(mem.Bytes(), hidden);
	};
	GuestMemory mem = WithGauges();
	mem.Put<u32>(PROGRAM, 3);
	stays(mem);
	mem = WithGauges();
	mem.Put<u32>(FIGHT_AT, 0);
	stays(mem);
	mem = InTheWorld();
	mem.Put<u32>(FIELD_AT, 0);
	mem.Put<float>(COMPASS - FIELD, 70);
	mem.Put<float>(ROUND_MAP - FIELD, 432);
	stays(mem);
}

TEST(TalesOfTheAbyss, ItsGaugesComeBackWhereTheyAreNotFound)
{
	ExpectItemsComeBackWithout(GAME, InTheWorld().Bytes(), CHOICE, 3);
	for (const auto& [scene, pointer] : {std::pair(InTheWorld(), FIELD_AT), {InTheWorld(), PROGRAM}, {WithGauges(), FIGHT_AT}, {WithGauges(), PROGRAM}})
	{
		GuestMemory mem = scene, expected = scene;
		OwnDisplay display;
		ASSERT_TRUE(display.Update(GAME, mem.Bytes(), ALL, false));
		mem.Put<u32>(pointer, 0);
		display.Update(GAME, mem.Bytes(), ALL, false);
		display.Update(GAME, mem.Bytes(), 0, false);
		expected.Put<u32>(pointer, 0);
		EXPECT_EQ(mem.Bytes(), expected.Bytes()) << std::hex << pointer;
	}
}

TEST(TalesOfTheAbyss, StaysInsideOfTheMemoryWithWildPointers)
{
	std::mt19937 random(5);
	constexpr u32 pointers[] = {SAVED_AT, NUMBERS_AT, ARTES_AT, COOKBOOK_AT, PLACES_AT, FIELD_AT, FIGHT_AT, TOWNS_AT, DUNGEONS_AT, POINTS_AT, REGIONS_AT + 5 * 4,
		TABLES + 139 * 0x14 + 4, BOOK + 4, BOOK + 8, BOOK + 0xc, BOOK + 0x10, CHAPTERS + 8, CHAPTER + 0x200, CHAPTER + 0x200 + 6 * 4, SAVED + 0x3c4, FIELD + 0x658, CHOICE,
		TOWNS + 9 * 0xd4 + 4, Person(3) + 0xa8, ARTES_OF, Unit(1) + 0x28, Unit(1) + 0x40, Unit(5) + 0x2c, Unit(5) + 0x30, FIGHT + 0x2290, FIGHT + 0x2292,
		SAVED + 0x660, SAVED + 0x2114, Unit(5) + 0x24c};
	for (const GuestMemory& scene : {InTown(), InTheWorld(), WithGauges()})
	{
		GuestMemory mem = scene;
		for (const u32 pointer : pointers)
		{
			u32 before;
			std::memcpy(&before, &mem.Bytes()[pointer], 4);
			for (const u32 value : {0xffffffffu, 0x01fffffcu, 0x01fff000u, 0x7ffffffcu, 0x80000000u, static_cast<u32>(random()) & 0x1fffffc})
			{
				mem.Put<u32>(pointer, value);
				(void)mem.Read(GAME);
				(void)FromMemory(mem, DIARY_PART);
				(void)FromMemory(mem, PLACES_PART);
				OwnDisplay display;
				display.Update(GAME, mem.Bytes(), ALL, false);
				display.Update(GAME, mem.Bytes(), 0, false);
			}
			mem.Put<u32>(pointer, before);
		}
		EXPECT_EQ(mem.Bytes(), scene.Bytes());
	}
}
