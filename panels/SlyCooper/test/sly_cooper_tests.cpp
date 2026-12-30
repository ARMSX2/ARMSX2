// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The panel of Sly Cooper and the Thievius Raccoonus.

#include "panels/SlyCooper/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::SlyCooper;
	constexpr u32 SCREEN = 0x275bc4, LEAVING = 0x275f84, STOPPED = 0x262c6c, PLACE = 0x275bf0, LEVEL_POINTER = 0x275710, PROGRESS_POINTER = 0x2623c0;
	constexpr u32 LEVEL = 0x880000, SAVED = 0x27c220, TABLE = 0x247af0, TEXTS = 0x890000, SELECTED = 0x274f74;
	constexpr u32 DRAW = 0x1ab198, NOTHING = 0x1aa8a8;
	constexpr u32 DRAWS[] = {0x217e54, 0x217ea4, 0x217ef4, 0x217f44, 0x218214}; // lives, clues, keys, coins, percent
	constexpr u32 CLOCK_DRAWS = 0x218534, BOSS_DRAWS = 0x218304, CLOCK = 0x26e760, BOSS = 0x26e248;

	/// What only some levels count: an object, and the table of its functions.
	constexpr std::pair<u32, u32> EXTRAS[] = {{0x26d0c8, 0x217f70}, {0x26d348, 0x217fc0}, {0x26d5c8, 0x2180b0}, {0x26d848, 0x218010}, {0x26dac8, 0x218060},
		{0x26dd48, 0x218100}, {0x26dfc8, 0x218150}, {0x26e4e0, 0x2181a0}, {0x272430, 0x218240}, {0x2726b0, 0x218290}};

	constexpr u32 WorldAt(u32 world) { return SAVED + 0x10 + world * 0x44c; }
	constexpr u32 LevelAt(u32 world, u32 level) { return WorldAt(world) + level * 0x78; }

	/// Puts a text of up to 31 characters to a place of its own and returns that.
	u32 PutText(GuestMemory& mem, u32 number, const char* text)
	{
		const u32 at = TEXTS + number * 32;
		std::memcpy(&mem.Bytes()[at], text, std::strlen(text) + 1);
		return at;
	}

	/// The levels of the game with a thing or two to get in each. The last world has seven levels and nothing to get.
	void PutLevels(GuestMemory& mem)
	{
		u32 row = 0;
		const auto put = [&](u32 world, u32 level, u32 has, const std::string& name) {
			mem.Put<u32>(TABLE + row * 0x2c + 0x20, world << 8 | level);
			mem.Put(TABLE + row * 0x2c + 0x24, PutText(mem, 10 + row, name.c_str()));
			mem.Put<u32>(TABLE + row * 0x2c + 0x28, has);
			row++;
		};
		put(0, 2, 0, "Splash");
		put(0, 3, 0, "Paris");
		put(0, 4, 0, "The Hideout");
		for (u32 world = 1; world <= 5; world++)
		{
			mem.Put(0x274430 + world * 4, PutText(mem, world, ("World " + std::to_string(world)).c_str()));
			for (u32 level = 0; level < 9; level++)
			{
				if (world == 5 && (level == 1 || level == 7))
					continue;
				// The middle level and the last one have nothing, and each world one level with a key only.
				const u32 has = world == 5 || level == 1 || level == 8 ? 0 : level == 6 ? 2 : 0xe;
				put(world, level, has, "Level " + std::to_string(world) + "-" + std::to_string(level));
			}
		}
		ASSERT_EQ(row, 46u);
	}

	/// In the fourth level of the second world, with the first three visited.
	GuestMemory Playing()
	{
		GuestMemory mem;
		mem.Put<u32>(SCREEN, 3);
		mem.Put<s32>(PLACE, -1);
		mem.Put<u32>(LEVEL_POINTER, LEVEL);
		mem.Put<u32>(PROGRESS_POINTER, SAVED);
		mem.Put<u32>(LEVEL + 0x2300, 40);
		mem.Put<u32>(LEVEL + 0x2354, 1);
		mem.Put<u32>(LEVEL + 0x235c, ~0x40u); // the mine is not for this level
		mem.Put<u32>(SAVED + 0x19d8, 2);
		mem.Put<u32>(SAVED + 0x19dc, 3);
		mem.Put<u32>(SAVED + 0x19e0, 12);
		mem.Put<u32>(SAVED + 0x19e4, 1);
		mem.Put<u32>(SAVED + 0x19e8, 87);
		mem.Put<u32>(SAVED + 0x19f0, 0x2 | 0x400 | 0x40 | 0x100); // dive, a second kind of roll, mine and one without a button
		constexpr u32 moves[] = {0x12, 0x404, 0x1008, 0x40, 0x80, 0x200, 0x8000};
		for (u32 i = 0; i < std::size(moves); i++)
			mem.Put(0x274f38 + i * 4, moves[i]);
		mem.Put<s32>(SELECTED, 1);
		constexpr u32 gates[] = {0, 2, 4, 4, 4, 0};
		for (u32 i = 0; i < std::size(gates); i++)
			mem.Put(0x275fc8 + i * 4, gates[i]);
		PutLevels(mem);
		mem.Put<u32>(LevelAt(2, 0), 0xf);
		mem.Put(LevelAt(2, 0) + 8, 73.46f);
		mem.Put<u32>(LevelAt(2, 1), 1);
		mem.Put<u32>(LevelAt(2, 3), 1 | 2 | 0x200);
		mem.Put<u32>(LevelAt(2, 3) + 0x64, 25);
		mem.Put(LevelAt(2, 3) + 8, 60.0f); // without having done it
		mem.Put<u32>(WorldAt(2) + 0x438, 2);
		mem.Put<u32>(WorldAt(2) + 0x43c, 1);
		mem.Put<u32>(WorldAt(2) + 0x440, 1);
		mem.Put<u32>(WorldAt(2) + 0x448, 1);
		for (const u32 word : DRAWS)
			mem.Put(word, DRAW);
		for (const auto& [object, functions] : EXTRAS)
		{
			mem.Put(functions + 0x24, DRAW);
			mem.Put(object + 0x264, object + 0x260);
		}
		mem.Put(CLOCK_DRAWS, 0x1ab710);
		mem.Put(BOSS_DRAWS, 0x1ac0e8);
		return mem;
	}

	/// The signs, numbers and limits of what the level counts of its own.
	std::vector<std::array<s32, 3>> Extras(const GuestMemory& mem)
	{
		const Frame f = mem.Read(GAME);
		std::vector<std::array<s32, 3>> extras;
		for (u32 at = Points + THIEF_EXTRAS_AT; at < Points + THIEF_EXTRAS_AT + THIEF_EXTRAS * THIEF_EXTRA_SIZE && f[at]; at += THIEF_EXTRA_SIZE)
			extras.push_back({f[at], f[at + 1], f[at + 2]});
		return extras;
	}
	using Three = std::vector<std::array<s32, 3>>;

	s32 LevelIn(const Frame& f, u32 world, u32 level) { return f[Points + (world - 1) * THIEF_LEVELS + level]; }
	s32 WorldIn(const Frame& f, u32 world) { return f[Points + THIEF_WORLDS_AT + world - 1]; }
	bool Open(const GuestMemory& mem, u32 world, u32 level) { return LevelIn(mem.Read(GAME), world, level) & THIEF_OPEN; }

	u32 Word(const GuestMemory& mem, u32 address)
	{
		u32 value;
		std::memcpy(&value, &mem.Bytes()[address], sizeof(value));
		return value;
	}
} // namespace

TEST(GamePanels, SlyCooperReadsTheCounters)
{
	const Frame f = Playing().Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Lives], 12);
	EXPECT_EQ(f[Charms], 1);
	EXPECT_EQ(f[Money], 87);
	EXPECT_EQ(f[Bottles], 25);
	EXPECT_EQ(f[BottlesCap], 40);
	EXPECT_EQ(f[Scene], 2);
	EXPECT_EQ(f[Room], 3);
}

TEST(GamePanels, SlyCooperHasNoCoinsWhereTheLevelHasNone)
{
	GuestMemory mem = Playing();
	mem.Put<u32>(LEVEL + 0x2354, 0);
	EXPECT_EQ(mem.Read(GAME)[Money], -1);
	EXPECT_EQ(mem.Read(GAME)[Lives], 12);
}

TEST(GamePanels, SlyCooperReadsWhatALevelCountsOfItsOwn)
{
	const GuestMemory good = Playing();
	EXPECT_EQ(Extras(good), Three());
	constexpr u32 now = LEVEL + 0x3000, most = LEVEL + 0x3004;
	const auto counting = [&](u32 object, u32 shown) {
		GuestMemory mem = good;
		mem.Put<s32>(now, 7);
		mem.Put<s32>(most, 50);
		mem.Put(object + 0x250, shown);
		mem.Put(object + 0x264, now);
		mem.Put(object + 0x268, most);
		return mem;
	};
	EXPECT_EQ(Extras(counting(0x26d0c8, 2)), (Three{{'V', 7, 50}}));
	EXPECT_EQ(Extras(counting(0x26d348, 2)), (Three{{'N', 7, 50}}));
	EXPECT_EQ(Extras(counting(0x26d5c8, 1)), (Three{{'F', 7, 50}}));
	EXPECT_EQ(Extras(counting(0x26d848, 1)), (Three{{'N', 7, 0}}));
	EXPECT_EQ(Extras(counting(0x26dac8, 1)), (Three{{'V', 7, 50}}));
	EXPECT_EQ(Extras(counting(0x26dd48, 1)), (Three{{'d', 7, 50}}));
	EXPECT_EQ(Extras(counting(0x26dfc8, 2)), (Three{{THIEF_HEALTH, 7, 5}}));
	EXPECT_EQ(Extras(counting(0x26e4e0, 3)), (Three{{'F', 7, 5}}));
	EXPECT_EQ(Extras(counting(0x272430, 2)), (Three{{'V', 7, 60}}));
	EXPECT_EQ(Extras(counting(0x2726b0, 2)), (Three{{'N', 7, 60}}));
	for (const auto& [object, functions] : EXTRAS)
		EXPECT_EQ(Extras(counting(object, 0)), Three()) << "a race sets up more than it shows";

	GuestMemory mem = counting(0x26d348, 2);
	for (const u32 wild : {0u, 2u, MEMORY_SIZE - 4, 0xffffffffu})
	{
		mem.Put(0x26d348 + 0x264, wild);
		EXPECT_EQ(Extras(mem), Three()) << wild;
	}
	mem.Put(0x26d348 + 0x264, now);
	mem.Put(0x26d348 + 0x268, 2u);
	EXPECT_EQ(Extras(mem), (Three{{'N', 7, 0}})) << "of how many is not known";
	mem.Put(0x26d348 + 0x268, most);
	for (const s32 wrong : {-1, 10000})
	{
		mem.Put(now, wrong);
		EXPECT_EQ(Extras(mem), Three()) << wrong;
		mem.Put(now, 7);
		mem.Put(most, wrong);
		EXPECT_EQ(Extras(mem), Three()) << wrong;
		mem.Put(most, 50);
	}
	// There is an end to them.
	for (const auto& [object, functions] : EXTRAS)
	{
		mem.Put(object + 0x250, 2);
		mem.Put(object + 0x264, now);
	}
	EXPECT_EQ(Extras(mem).size(), THIEF_EXTRAS);
}

TEST(GamePanels, SlyCooperReadsTheClockAndTheBoss)
{
	GuestMemory mem = Playing();
	mem.Put(CLOCK + 0x268, 75.46f);
	mem.Put(BOSS + 0x278, 0.255f);
	mem.Put<s32>(BOSS + 0x26c, 3);
	EXPECT_EQ(Extras(mem), Three());
	mem.Put<u32>(CLOCK + 0x250, 2);
	EXPECT_EQ(Extras(mem), (Three{{THIEF_CLOCK, 754, 0}}));
	mem.Put(CLOCK + 0x268, -9.0f); // the game counts from below 0 at times
	mem.Put<u32>(BOSS + 0x250, 2);
	EXPECT_EQ(Extras(mem), (Three{{THIEF_CLOCK, 90, 0}, {THIEF_BOSS, 26, 3}}));
	for (const float none : {1e30f, 6000.0f, NOT_A_NUMBER})
	{
		mem.Put(CLOCK + 0x268, none);
		EXPECT_EQ(Extras(mem), (Three{{THIEF_BOSS, 26, 3}})) << none;
	}
	for (const float none : {-0.1f, 1.1f, NOT_A_NUMBER})
	{
		mem.Put(BOSS + 0x278, none);
		EXPECT_EQ(Extras(mem), Three()) << none;
	}
	mem.Put(BOSS + 0x278, 0.0f);
	EXPECT_EQ(Extras(mem), (Three{{THIEF_BOSS, 0, 3}}));
	mem.Put<s32>(BOSS + 0x26c, 5);
	EXPECT_EQ(Extras(mem), (Three{{THIEF_BOSS, 0, 4}}));
	mem.Put<s32>(BOSS + 0x26c, -1);
	EXPECT_EQ(Extras(mem), (Three{{THIEF_BOSS, 0, 0}}));
}

TEST(GamePanels, SlyCooperReadsTheMovesThatThePlayerCanChoose)
{
	GuestMemory mem = Playing();
	EXPECT_EQ(mem.Read(GAME)[Powers], 1 | 2);
	EXPECT_EQ(mem.Read(GAME)[Selected], 1);
	mem.Put<u32>(LEVEL + 0x235c, ~0u);
	EXPECT_EQ(mem.Read(GAME)[Powers], 1 | 2 | 8);
	mem.Put<u32>(SAVED + 0x19f0, 0xffff);
	EXPECT_EQ(mem.Read(GAME)[Powers], 127);
	for (const s32 none : {-1, 7, 1000})
	{
		mem.Put(SELECTED, none);
		EXPECT_EQ(mem.Read(GAME)[Selected], -1);
	}
	mem.Put<s32>(SELECTED, 6);
	EXPECT_EQ(mem.Read(GAME)[Selected], 6);
	mem.Put<u32>(SAVED + 0x19f0, 0x2);
	EXPECT_EQ(mem.Read(GAME)[Selected], -1) << "one that he does not have";
}

TEST(GamePanels, SlyCooperReadsWhatIsDone)
{
	const Frame f = Playing().Read(GAME);
	EXPECT_EQ(LevelIn(f, 2, 0), 0xf | 0xe * s32(THIEF_HAS) | s32(THIEF_OPEN) | 734 * s32(THIEF_BEST));
	EXPECT_EQ(LevelIn(f, 2, 1), s32(THIEF_VISITED | THIEF_OPEN));
	EXPECT_EQ(LevelIn(f, 2, 2), s32(0xe * THIEF_HAS | THIEF_OPEN)) << "behind a door of the middle level";
	EXPECT_EQ(LevelIn(f, 2, 3), s32(1 | 2 | 0xe * THIEF_HAS | THIEF_OPEN)) << "without a time";
	EXPECT_EQ(LevelIn(f, 2, 6), s32(2 * THIEF_HAS));
	EXPECT_EQ(LevelIn(f, 1, 0), s32(0xe * THIEF_HAS));
	EXPECT_EQ(LevelIn(f, 5, 0), 0);
	EXPECT_EQ(WorldIn(f, 2), s32(THIEF_KNOWN | 2 << 8 | 1 << 16 | 1 << 24));
	EXPECT_EQ(WorldIn(f, 1), 0);
}

TEST(GamePanels, SlyCooperShowsTheLevelsThatTheGameHasOnItsMap)
{
	// Which levels are behind the first and the second part of the middle one.
	for (const u32 world : {1u, 2u, 3u, 4u})
	{
		SCOPED_TRACE(world);
		GuestMemory mem = Playing();
		mem.Put<u32>(LevelAt(world, 1), 0);
		for (u32 level = 0; level < 9; level++)
			EXPECT_EQ(Open(mem, world, level), world == 2 && (level == 0 || level == 3)) << level;
		mem.Put<u32>(WorldAt(world) + 0x448, 0xff);
		EXPECT_FALSE(Open(mem, world, 5)) << "nobody has been there";
		mem.Put<u32>(WorldAt(world) + 0x448, world == 1 ? ~2u : ~4u);
		mem.Put<u32>(LevelAt(world, 1), 1);
		const u32 first_behind_gate = world == 1 ? 6 : 5;
		for (u32 level = 1; level < 9; level++)
			EXPECT_EQ(Open(mem, world, level), level < first_behind_gate) << level;
		EXPECT_FALSE(WorldIn(mem.Read(GAME), world) & THIEF_GATE);
		mem.Put<u32>(WorldAt(world) + 0x448, world == 1 ? 2u : 4u);
		for (u32 level = 1; level < 9; level++)
			EXPECT_EQ(Open(mem, world, level), level < 8) << level;
		EXPECT_EQ(WorldIn(mem.Read(GAME), world) & 0xff, s32(THIEF_GATE));
		mem.Put<u32>(LevelAt(world, 8), 1);
		EXPECT_TRUE(Open(mem, world, 8));
	}
	// The middle level says nothing about the one that leads to it.
	{
		GuestMemory mem = Playing();
		mem.Put<u32>(LevelAt(2, 0), 0);
		EXPECT_FALSE(Open(mem, 2, 0));
		EXPECT_TRUE(Open(mem, 2, 4));
	}
	// In the last world one level follows the other.
	GuestMemory mem = Playing();
	mem.Put<u32>(LevelAt(5, 1), 1);
	mem.Put<u32>(WorldAt(5) + 0x448, ~0u);
	for (const u32 level : {0u, 2u, 3u, 4u, 5u, 6u, 8u})
	{
		EXPECT_FALSE(Open(mem, 5, level)) << level;
		mem.Put<u32>(LevelAt(5, level), 1);
		EXPECT_TRUE(Open(mem, 5, level)) << level;
	}
}

TEST(GamePanels, SlyCooperCountsHowMuchIsDone)
{
	// 43 levels, a key, a vault and a sprint in six of them in each of four worlds and a key in one, and five worlds to win.
	constexpr s32 all = 43 + 4 * (6 * 3 + 1) + 5;
	GuestMemory mem = Playing();
	EXPECT_EQ(mem.Read(GAME)[Progress], (4 + 1 + 2) * 100 / all);
	mem.Put<u32>(WorldAt(1) + 0x448, 0x20);
	mem.Put<u32>(WorldAt(5) + 0x448, 0x20);
	EXPECT_EQ(mem.Read(GAME)[Progress], 9 * 100 / all);
	for (u32 world = 1; world <= 5; world++)
	{
		mem.Put<u32>(WorldAt(world) + 0x448, 0x20);
		for (u32 level = 0; level < 9; level++)
			mem.Put<u32>(LevelAt(world, level), 0xf);
	}
	EXPECT_EQ(mem.Read(GAME)[Progress], 100);
	mem.Put<u32>(LevelAt(4, 8), 0);
	EXPECT_EQ(mem.Read(GAME)[Progress], 99);
	for (u32 world = 1; world <= 5; world++)
	{
		mem.Put<u32>(WorldAt(world) + 0x448, 1);
		for (u32 level = 0; level < 9; level++)
			mem.Put<u32>(LevelAt(world, level), 0);
	}
	EXPECT_EQ(mem.Read(GAME)[Progress], 0);
	mem.Put<u32>(LevelAt(4, 8), 1);
	EXPECT_EQ(mem.Read(GAME)[Progress], 1) << "never 0 once there is something";
}

TEST(GamePanels, SlyCooperLeavesOutALevelThatIsNone)
{
	const auto read = [](u32 number) {
		GuestMemory mem = Playing();
		mem.Put(TABLE + 3 * 0x2c + 0x20, number);
		return mem.Read(GAME);
	};
	const Frame without = read(0xffffffff);
	EXPECT_EQ(LevelIn(without, 1, 0), 0);
	EXPECT_EQ(LevelIn(without, 2, 0), LevelIn(Playing().Read(GAME), 2, 0));
	for (const u32 number : {0u, 0x109u, 0x409u, 0x509u, 0x600u})
		EXPECT_EQ(read(number), without) << number;
}

TEST(GamePanels, SlyCooperReadsNoTimeThatCannotBeOne)
{
	GuestMemory mem = Playing();
	for (const float none : {-1.0f, 0.0f, 3600.0f, 1e30f, NOT_A_NUMBER})
	{
		mem.Put(LevelAt(2, 0) + 8, none);
		EXPECT_EQ(LevelIn(mem.Read(GAME), 2, 0) & 0xffff0000, 0u) << none;
	}
	mem.Put<s32>(WorldAt(2) + 0x438, -5);
	mem.Put<s32>(WorldAt(2) + 0x43c, 5000);
	EXPECT_EQ(WorldIn(mem.Read(GAME), 2), s32(THIEF_KNOWN | 99 << 16 | 1 << 24));
}

TEST(GamePanels, SlyCooperKnowsTheHideoutAndParis)
{
	GuestMemory mem = Playing();
	mem.Put<u32>(SAVED + 0x19d8, 0);
	EXPECT_EQ(mem.Read(GAME)[Scene], 0);
	mem.Put<u32>(SAVED + 0x19dc, 4);
	mem.Put<u32>(PLACE, 2);
	EXPECT_EQ(mem.Read(GAME)[Scene], THIEF_HIDEOUT);
	mem.Put<u32>(SAVED + 0x19d8, 5);
	EXPECT_EQ(mem.Read(GAME)[Scene], 5);
}

TEST(GamePanels, SlyCooperRejects)
{
	GuestMemory good = Playing();
	good.Put<u32>(LevelAt(2, 3) + 0x64, 0);
	for (const u32 pointer : {LEVEL_POINTER, PROGRESS_POINTER})
	{
		for (const u32 wild : {0u, 2u, MEMORY_SIZE - 4, 0xffffffffu})
			ExpectRejected(good, GAME, pointer, wild, "a wild pointer");
	}
	for (const u32 screen : {0u, 1u, 2u, 8u, 100u})
		ExpectRejected(good, GAME, SCREEN, screen, "the title or no screen of the game");
	good.Put<u32>(LevelAt(2, 3) + 0x64, 25);
	ExpectRejected<u32>(good, GAME, LEAVING, 1, "on the way to another level");
	ExpectRejected<u32>(good, GAME, STOPPED, 3, "a film");
	ExpectRejected<u32>(good, GAME, SAVED + 0x19d8, 6, "a world that is none");
	ExpectRejected<u32>(good, GAME, SAVED + 0x19dc, 9, "a level that is none");
	ExpectRejected<s32>(good, GAME, SAVED + 0x19e0, -1, "less than no lives");
	ExpectRejected<s32>(good, GAME, SAVED + 0x19e0, 1000, "too many lives");
	ExpectRejected<s32>(good, GAME, SAVED + 0x19e4, -1, "less than no charms");
	ExpectRejected<s32>(good, GAME, SAVED + 0x19e4, 10, "too many charms");
	ExpectRejected<s32>(good, GAME, SAVED + 0x19e8, -1, "less than no coins");
	ExpectRejected<s32>(good, GAME, SAVED + 0x19e8, 10000, "too many coins");
	ExpectRejected<s32>(good, GAME, LEVEL + 0x2300, 24, "more clues than there are");
	ExpectRejected<s32>(good, GAME, LEVEL + 0x2300, 1000, "too many clues");
	ExpectRejected<s32>(good, GAME, LevelAt(2, 3) + 0x64, -1, "less than no clues");
}

TEST(GamePanels, SlyCooperStaysInThePauseMenuAndOnTheMap)
{
	GuestMemory mem = Playing();
	mem.Put<u32>(STOPPED, 1);
	EXPECT_EQ(mem.Read(GAME)[Valid], 1);
	for (const u32 screen : {4u, 5u, 6u, 7u})
	{
		mem.Put(SCREEN, screen);
		EXPECT_EQ(mem.Read(GAME)[Valid], 1) << screen;
		ExpectRejected<u32>(mem, GAME, PLACE, 1, "the options of the title");
	}
}

TEST(GamePanels, SlyCoopersCountersLeaveTheScreen)
{
	constexpr Item items[] = {Item::Health, Item::Goal, Item::Score, Item::Money};
	const GuestMemory before = Playing();
	ExpectTheReaderDoesNotNotice(GAME, before.Bytes());
	for (u32 i = 0; i < 4; i++)
	{
		GuestMemory mem = before;
		OwnDisplay display;
		EXPECT_TRUE(display.Update(GAME, mem.Bytes(), Bit(items[i]), false));
		for (u32 k = 0; k < 4; k++)
			EXPECT_EQ(Word(mem, DRAWS[k]), k == i ? NOTHING : DRAW) << i << " " << k;
		EXPECT_EQ(Word(mem, DRAWS[4]), items[i] == Item::Score ? NOTHING : DRAW) << i;
		EXPECT_TRUE(display.Update(GAME, mem.Bytes(), 0, false));
		EXPECT_EQ(mem.Bytes(), before.Bytes());
	}
	const auto alone = [&](Item item, const std::vector<u32>& words, u32 drawn) {
		GuestMemory mem = before;
		EXPECT_TRUE(OwnDisplay().Update(GAME, mem.Bytes(), Bit(item), false));
		for (const u32 word : words)
		{
			EXPECT_EQ(Word(mem, word), NOTHING) << std::hex << word;
			EXPECT_EQ(Word(before, word), drawn);
			mem.Put(word, drawn);
		}
		if (item == Item::Goal)
			mem.Put(DRAWS[1], DRAW);
		EXPECT_EQ(mem.Bytes(), before.Bytes()) << "nothing else";
	};
	alone(Item::Clock, {CLOCK_DRAWS}, 0x1ab710);
	alone(Item::Foe, {BOSS_DRAWS}, 0x1ac0e8);
	std::vector<u32> extras;
	for (const auto& [object, functions] : EXTRAS)
		extras.push_back(functions + 0x24);
	alone(Item::Goal, extras, DRAW);

	GuestMemory saved = before;
	OwnDisplay().Update(GAME, saved.Bytes(), ~0u, false);
	ASSERT_NE(saved.Bytes(), before.Bytes());
	OwnDisplay display = AfterLoading();
	EXPECT_TRUE(display.Update(GAME, saved.Bytes(), 0, false)) << "a state that was saved without them";
	EXPECT_EQ(saved.Bytes(), before.Bytes());
	ExpectItemsComeBackWithout(GAME, before.Bytes(), SCREEN, 1);
}

TEST(GamePanels, SlyCoopersCountersStayWhereTheyAreNotKnown)
{
	for (const u32 word : DRAWS)
	{
		GuestMemory mem = Playing();
		mem.Put<u32>(word, 0x1ab1a0);
		const std::vector<u8> before = mem.Bytes();
		EXPECT_FALSE(OwnDisplay().Update(GAME, mem.Bytes(), ~0u, false));
		EXPECT_EQ(mem.Bytes(), before);
	}
}

// ---- Pictures ----

namespace
{
	constexpr u32 MAPS = 0x26fa6c, FONTS = 0x262268;
	constexpr u32 PICTURES = 0x900000, PICTURE_STEP = 0x20000, OBJECTS = 0xe00000;
	constexpr u32 MAP_CLASS = 0x221020, PICTURE_CLASS = 0x217498, PLACE_CLASS = 0x2177c0;

	/// What describes a made-up picture: its size, its bytes and its palette. Returns the address, with the palette's 0x20 after it.
	u32 PutPicture(GuestMemory& mem, u32 number, int width, int height, int depth)
	{
		const u32 at = PICTURES + number * PICTURE_STEP;
		const std::vector<u8> pixels = LinearPixels(width, height, depth), palette = LinearPalette(depth);
		mem.Put(at, u16(width));
		mem.Put(at + 2, u16(height));
		mem.Put<u32>(at + 0xc, u32(pixels.size()));
		mem.Put(at + 0x10, at + 0x1000);
		mem.Put(at + 0x28, at + 0x100);
		std::memcpy(&mem.Bytes()[at + 0x100], palette.data(), palette.size());
		std::memcpy(&mem.Bytes()[at + 0x1000], pixels.data(), pixels.size());
		return at;
	}

	/// An upright rectangle in the game's space with a picture on it. Its middle is `left` and `up` from that of the world.
	void PutRectangle(GuestMemory& mem, u32 at, u32 picture, float left, float up, float half_width, float half_height)
	{
		mem.Put(at, PICTURE_CLASS);
		mem.Put(at + 0x144, 2000.0f + left);
		mem.Put(at + 0x148, 50.0f + up);
		mem.Put<u32>(at + 0x238, 1);
		mem.Put(at + 0x23c, at + 0x300);
		mem.Put(at + 0x240, at + 0x400);
		mem.Put(at + 0x300 + 0xb8, at + 0x600);
		mem.Put(at + 0x600 + 0x14, at + 0x640);
		mem.Put(at + 0x640 + 0xc, at + 0x660);
		mem.Put(at + 0x640 + 0x10, at + 0x664);
		mem.Put(at + 0x660, picture);
		mem.Put(at + 0x664, picture + 0x20);
		mem.Put<u32>(at + 0x400 + 0x104, 0x6c04c026);
		mem.Put(at + 0x400 + 0x10c, half_height);
		mem.Put(at + 0x400 + 0x110, -half_width);
	}

	constexpr u32 Map(u32 world) { return OBJECTS + world * 0x40000; }
	constexpr u32 Part(u32 world, u32 part) { return Map(world) + 0x2000 + part * 0x1000; }

	/// The map of a world with all of its parts but the eighth.
	void PutMap(GuestMemory& mem, u32 world)
	{
		const u32 map = Map(world), whole = map + 0x1000;
		mem.Put(MAPS + world * 4, map);
		mem.Put(map, MAP_CLASS);
		PutRectangle(mem, whole, PutPicture(mem, 0, 128, 128, 4), 0, 0, 800, 600);
		for (u32 i = 0; i < THIEF_PARTS; i++)
		{
			const u32 slot = map + 0x2f8 + i * 0x34, bright = map + 0x20000 + i * 0x100, mark = bright + 0x80;
			mem.Put(slot + 4, bright);
			mem.Put(bright, PICTURE_CLASS);
			mem.Put(bright + 0x18, whole);
			mem.Put(slot + 0xc, Part(world, i));
			PutRectangle(mem, Part(world, i), PutPicture(mem, 1 + i, 32, 16, 8), 400.0f - 80 * i, 300, 80, 60);
			mem.Put(slot + 0x14, mark);
			mem.Put(mark, PLACE_CLASS);
			mem.Put(mark + 0x44, -300.0f);
			mem.Put(mark + 0x48, -400.0f + 80 * i);
		}
		mem.Put<u32>(Part(world, 7) + 0x238, 0);
	}

	void PutFonts(GuestMemory& mem)
	{
		constexpr const char* letters[] = {"AZaz09'", "TlrLRa", "0123456789/%:.L?hiT", "!CKklvw"};
		for (u32 i = 0; i < 4; i++)
		{
			const u32 font = 0xd80000 + i * 0x1000, count = u32(std::strlen(letters[i]));
			const u32 picture = PutPicture(mem, 13 + i, 256, 64, i ? 8 : 4);
			mem.Put(FONTS + i * 4, font);
			mem.Put<u32>(font + 8, 20);
			mem.Put<u32>(font + 0x4c, 0x24a220);
			mem.Put(font + 0x54, picture);
			mem.Put(font + 0x58, picture + 0x20);
			mem.Put(font + 0x78, count + 1);
			mem.Put(font + 0x7c, font + 0x100);
			// A letter of another style comes first.
			mem.Put(font + 0x100, letters[i][0]);
			mem.Put<u8>(font + 0x101, 1);
			mem.Put<u16>(font + 0x106, 3);
			for (u32 k = 0; k < count; k++)
			{
				const u32 at = font + 0x108 + k * 8;
				mem.Put(at, letters[i][k]);
				mem.Put(at + 2, u16(1 + k * 12));
				mem.Put(at + 4, u16(1 + i * 5));
				mem.Put(at + 6, u16(10 - k % 2));
			}
		}
	}

	GuestMemory WithPictures()
	{
		GuestMemory mem = Playing();
		PutMap(mem, 2);
		PutFonts(mem);
		return mem;
	}

	std::vector<Picture> Pictures(const GuestMemory& mem, Game game = GAME)
	{
		std::vector<Snapshot> shots = TexturesInMemory(game, AllParts(game));
		CaptureMain(shots, mem.Bytes());
		Collector collector;
		PublishTextures(shots, collector.Sink());
		return collector.pictures;
	}

	/// How many of the three kinds are done: the maps, the letters and the names.
	int Done(const GuestMemory& mem)
	{
		std::vector<Snapshot> shots = TexturesInMemory(GAME, AllParts(GAME));
		CaptureMain(shots, mem.Bytes());
		Collector collector;
		return std::popcount(PublishTextures(shots, collector.Sink()));
	}

	const Picture* Find(const std::vector<Picture>& pictures, const std::string& name)
	{
		const auto found = std::ranges::find(pictures, name, &Picture::name);
		return found == pictures.end() ? nullptr : &*found;
	}

	std::vector<float> Numbers(const Picture& picture)
	{
		std::vector<float> numbers;
		for (size_t i = 0; i + 1 < picture.pixels.size(); i += 2)
			numbers.push_back(std::bit_cast<float>(picture.pixels[i] << 16 | (picture.pixels[i + 1] & 0xffff)));
		return numbers;
	}

	/// The colour of a made-up picture that lies upside down in memory.
	u32 ColourAt(int x, int y, int height, int depth) { return ArgbColour(IndexAt(x, height - 1 - y, depth)); }
} // namespace

TEST(GamePanels, SlyRaccoonReadsTheLongerLevelsAndCounters)
{
	const Game europe = Identify("SCES-50917", 0xDA3DD765);
	ASSERT_NE(europe, Game::None);
	EXPECT_EQ(Identify("SCES-50917", 0xC77AF2CA), Game::None);
	GuestMemory mem = Playing();
	mem.Put(0x26d0c8 + 0x250, 1);
	mem.Put(0x26d0c8 + 0x260, 6);
	mem.Put(CLOCK + 0x250, 1);
	mem.Put(CLOCK + 0x268, 104.5f);
	mem.Put(BOSS + 0x250, 1);
	mem.Put(BOSS + 0x278, 0.75f);
	Frame expected = mem.Read(GAME);
	ASSERT_EQ(expected[Valid], 1);
	const auto move = [&](u32 from, u32 to, u32 bytes = 4) {
		std::memcpy(&mem.Bytes()[to], &mem.Bytes()[from], bytes);
		std::memset(&mem.Bytes()[from], 0, bytes);
	};
	move(SCREEN, 0x27f334);
	move(PLACE, 0x27f360);
	move(LEVEL_POINTER, 0x27ee80);
	move(PROGRESS_POINTER, 0x2636f0);
	move(0x274f38, 0x27e688, 7 * 4);
	move(SELECTED, 0x27e6c4);
	move(0x275fc8, 0x27f748, 6 * 4);
	for (u32 row = 0; row < 46; row++)
		move(TABLE + 0x2c * row + 0x20, 0x249190 + 0xac * row, 12);
	move(0x26d0c8 + 0x250, 0x26f138 + 0x560, 0x1c);
	mem.Put(0x26f138 + 0x574, 0x26f138 + 0x570);
	move(CLOCK + 0x250, 0x272360 + 0x560, 0x1c);
	move(BOSS + 0x250, 0x271828 + 0x560, 0x2c);
	for (u32 at : DRAWS)
		mem.Put(at + 0x1500, 0x1abf98);
	for (const auto& [object, functions] : EXTRAS)
		mem.Put(functions + 0x1524, 0x1abf98);
	mem.Put(CLOCK_DRAWS + 0x1500, 0x1ac528);
	mem.Put(BOSS_DRAWS + 0x1500, 0x1acee0);
	expected[Id] = static_cast<s32>(europe);
	EXPECT_EQ(mem.Read(europe), expected);
	ExpectInvalid(mem, GAME, "other disc");
	ExpectRejected(mem, europe, 0x263ed4, 2, "film");
	ExpectRejected(mem, europe, 0x27f704, 1, "leaving");
	ExpectTheReaderDoesNotNotice(europe, mem.Bytes());
	OwnDisplay display;
	ASSERT_TRUE(display.Update(europe, mem.Bytes(), ~0u, false));
	EXPECT_EQ(Word(mem, CLOCK_DRAWS + 0x1500), 0x1ab6a0u);
	EXPECT_EQ(Word(mem, DRAWS[0]), DRAW);
}

TEST(GamePanelArt, SlyRaccoonLooksUpTranslatedNamesAndPictures)
{
	const Game europe = Identify("SCES-50917", 0xDA3DD765);
	GuestMemory mem = WithPictures();
	mem.Put(0x27ed80, TEXTS);
	mem.Put(0x27ee8c, 190);
	mem.Put(0x27db84, 177);
	mem.Put(0x249190, 0x100);
	mem.Put(0x249194, 28);
	mem.Put(TEXTS + 177 * 4, TEXTS + 0x1000);
	mem.Put(TEXTS + 28 * 4, TEXTS + 0x1100);
	mem.Put(TEXTS + 0x1000, std::array<u16, 6>{'C', 'a', 'f', 0xe9, 0, 0x100});
	mem.Put(TEXTS + 0x1100, std::array<u16, 4>{'O', 'n', 'e', 0});
	for (u32 i = 0; i < 4; i++)
	{
		const u32 font = Word(mem, FONTS + i * 4);
		mem.Put(0x263578 + i * 4, font);
		mem.Put(font + 0x4c, 0x24ca50);
	}
	const u32 map = Map(2);
	mem.Put(0x274ddc + 8, map);
	mem.Put(map, 0x222520);
	mem.Put(map + 0x1000, 0x218998);
	for (u32 i = 0; i < THIEF_PARTS; i++)
	{
		mem.Put(map + 0x20000 + i * 0x100, 0x218998);
		mem.Put(map + 0x20080 + i * 0x100, 0x218cc0);
		mem.Put(Part(2, i), 0x218998);
	}
	const auto pictures = Pictures(mem, europe);
	EXPECT_TRUE(Find(pictures, "world2"));
	EXPECT_TRUE(Find(pictures, "part2_10"));
	EXPECT_TRUE(Find(pictures, "letters"));
	const Picture* names = Find(pictures, "names");
	ASSERT_TRUE(names);
	const auto numbers = Numbers(*names);
	ASSERT_GT(numbers.size(), 5u * THIEF_NAME / 4);
	EXPECT_EQ(std::bit_cast<u32>(numbers[0]), 0xe9666143u);
	EXPECT_EQ(std::bit_cast<u32>(numbers[5 * THIEF_NAME / 4]), 0x00656e4fu);
	mem.Put(0x27db84, 190);
	mem.Put(TEXTS + 190 * 4, TEXTS + 0x1100);
	EXPECT_FALSE(Find(Pictures(mem, europe), "names"));
	mem.Put(0x27ee8c, 4097);
	mem.Put(0x27db84, 4096);
	mem.Put(TEXTS + 4096 * 4, TEXTS + 0x1100);
	EXPECT_FALSE(Find(Pictures(mem, europe), "names"));
	mem.Put(0x27db84, 177);
	mem.Put(0x27ed80, 0);
	mem.Put(177 * 4, TEXTS + 0x1100);
	EXPECT_FALSE(Find(Pictures(mem, europe), "names"));
	mem.Put(0x27ed80, TEXTS);
	mem.Put<u16>(TEXTS + 0x1004, 0x100);
	EXPECT_FALSE(Find(Pictures(mem, europe), "names"));
}

TEST(GamePanelArt, TakesTheMapOfSlyCoopersWorld)
{
	const std::vector<Picture> pictures = Pictures(WithPictures());
	const Picture* whole = Find(pictures, "world2");
	ASSERT_TRUE(whole);
	EXPECT_EQ(whole->width, 128);
	EXPECT_EQ(whole->height, 128);
	const Picture* part = Find(pictures, "part2_10");
	ASSERT_TRUE(part);
	ASSERT_EQ(part->pixels.size(), 32u * 16);
	for (const auto& [x, y] : {std::pair(0, 0), std::pair(31, 2), std::pair(7, 15)})
	{
		EXPECT_EQ(whole->pixels[y * 128 + x], ColourAt(x, y, 128, 4));
		EXPECT_EQ(part->pixels[y * 32 + x], ColourAt(x, y, 16, 8));
	}
	for (u32 i = 0; i < THIEF_PARTS; i++)
		EXPECT_EQ(Find(pictures, "part2_" + std::to_string(i)) != nullptr, i != 7) << i;
	EXPECT_FALSE(Find(pictures, "world1"));

	const Picture* places = Find(pictures, "places2");
	ASSERT_TRUE(places);
	const std::vector<float> numbers = Numbers(*places);
	ASSERT_EQ(numbers.size(), THIEF_PARTS * 6);
	// In thousandths of the map: a tenth wide and high, a quarter from the left and from the top.
	constexpr float first[] = {200, 200, 300, 300, 250, 750}, second[] = {250, 200, 350, 300, 300, 750};
	for (u32 i = 0; i < 6; i++)
	{
		EXPECT_NEAR(numbers[i], first[i], 0.01f) << i;
		EXPECT_NEAR(numbers[6 + i], second[i], 0.01f) << i;
		EXPECT_EQ(numbers[7 * 6 + i], 0) << i;
	}
}

TEST(GamePanelArt, TakesAllMapsInSlyCoopersHideout)
{
	GuestMemory mem = WithPictures();
	for (const u32 world : {1u, 5u})
		PutMap(mem, world);
	mem.Put<u32>(MAPS, Map(2)); // the place of Paris, which the game also uses for the map that it shows
	const std::vector<Picture> pictures = Pictures(mem);
	for (const char* name : {"world1", "world2", "world5", "part1_0", "part5_10", "places1", "places2", "places5"})
		EXPECT_TRUE(Find(pictures, name)) << name;
	EXPECT_EQ(std::ranges::count_if(pictures, [](const Picture& p) { return p.name.starts_with("world"); }), 3);
}

TEST(GamePanelArt, HasNoMapOfSlyCooperThatDoesNotHoldTogether)
{
	constexpr u32 map = Map(2), whole = map + 0x1000, first = map + 0x20000, slot = map + 0x2f8;
	const auto world = [](u32 address, auto value) {
		GuestMemory bad = WithPictures();
		bad.Put(address, value);
		const std::vector<Picture> pictures = Pictures(bad);
		EXPECT_TRUE(Find(pictures, "letters")) << "the rest comes all the same";
		return Find(pictures, "world2") != nullptr;
	};
	EXPECT_TRUE(world(map + 0x10, 1u));
	for (const u32 wild : {0u, 2u, MEMORY_SIZE - 4, 0xfffffffcu})
	{
		for (const u32 pointer : {MAPS + 8, slot + 4, first + 0x18, whole + 0x23c, whole + 0x240, whole + 0x3b8, whole + 0x614, whole + 0x64c, whole + 0x650,
				 whole + 0x660, whole + 0x664, PICTURES + 0x10, PICTURES + 0x28})
			EXPECT_FALSE(world(pointer, wild)) << std::hex << pointer << " " << wild;
	}
	EXPECT_FALSE(world(map, PICTURE_CLASS));
	EXPECT_FALSE(world(first, MAP_CLASS));
	EXPECT_FALSE(world(whole, MAP_CLASS));
	EXPECT_FALSE(world(whole + 0x238, 2u));
	EXPECT_FALSE(world(whole + 0x504, 0u)) << "something else than four corners";
	EXPECT_FALSE(world(whole + 0x144, NOT_A_NUMBER));
	EXPECT_FALSE(world(whole + 0x148, 2e6f));
	EXPECT_FALSE(world(whole + 0x50c, 0.5f));
	EXPECT_FALSE(world(whole + 0x50c, 6000.0f));
	EXPECT_FALSE(world(whole + 0x510, 800.0f)) << "the other way round";
	EXPECT_FALSE(world(whole + 0x510, -6000.0f));
	EXPECT_FALSE(world(PICTURES, u16(0)));
	EXPECT_FALSE(world(PICTURES, u16(65535)));
	for (const auto& [width, height] : {std::pair(1024, 16), std::pair(16, 1024)})
	{
		GuestMemory large = WithPictures();
		large.Put(PICTURES, u16(width));
		large.Put(PICTURES + 2, u16(height));
		large.Put(PICTURES + 0xc, 8192u);
		EXPECT_FALSE(Find(Pictures(large), "world2")) << width;
	}
	EXPECT_FALSE(world(PICTURES + 0x28, MEMORY_SIZE - 0x20)) << "a palette past the end of memory";
	EXPECT_FALSE(world(PICTURES + 0xc, 1000u)) << "neither 4 nor 8 bits";
	EXPECT_FALSE(world(PICTURES + 0x10, MEMORY_SIZE - 0x1000)) << "past the end of memory";
}

TEST(GamePanelArt, LeavesOutAPartOfSlyCoopersMapThatDoesNotHoldTogether)
{
	constexpr u32 slot = Map(2) + 0x2f8 + 0x34, part = Part(2, 1), mark = Map(2) + 0x20180;
	const auto pictures = [](u32 address, auto value) {
		GuestMemory bad = WithPictures();
		bad.Put(address, value);
		return Pictures(bad);
	};
	const auto left_out = [&](u32 address, auto value) {
		const std::vector<Picture> found = pictures(address, value);
		EXPECT_TRUE(Find(found, "part2_0") && Find(found, "part2_2")) << std::hex << address;
		return !Find(found, "part2_1");
	};
	EXPECT_TRUE(left_out(slot + 0xc, 0u));
	EXPECT_TRUE(left_out(part, MAP_CLASS));
	EXPECT_TRUE(left_out(part + 0x144, 1e30f));
	EXPECT_TRUE(left_out(part + 0x660, 2u));
	EXPECT_FALSE(left_out(part + 0x10, 1u));
	{
		// Nothing at all is no picture either.
		GuestMemory bad = WithPictures();
		bad.Put(part + 0x660, PICTURES + 0x3f0000);
		bad.Put(PICTURES + 0x3f0010, PICTURES);
		const std::vector<Picture> found = Pictures(bad);
		EXPECT_FALSE(Find(found, "part2_1"));
		ASSERT_TRUE(Find(found, "places2"));
		EXPECT_EQ(Numbers(*Find(found, "places2"))[8], 0);
	}
	// Without its mark it is still there.
	for (const u32 address : {slot + 0x14, mark})
	{
		const std::vector<Picture> found = pictures(address, 0u);
		ASSERT_TRUE(Find(found, "part2_1"));
		const std::vector<float> numbers = Numbers(*Find(found, "places2"));
		EXPECT_NEAR(numbers[6], 250, 0.01f);
		EXPECT_EQ(numbers[10], 0);
	}
	const std::vector<Picture> odd = pictures(mark + 0x48, NOT_A_NUMBER);
	EXPECT_EQ(Numbers(*Find(odd, "places2"))[10], 0);
}

TEST(GamePanelArt, TakesSlyCoopersLetters)
{
	const std::vector<Picture> pictures = Pictures(WithPictures());
	const Picture* sheet = Find(pictures, "letters");
	ASSERT_TRUE(sheet);
	EXPECT_EQ(sheet->width, 16 * 36);
	EXPECT_EQ(sheet->height, 5 * 20);
	// Z is the second letter of the game's list, 9 pixels wide at 13, 1, and the 26th of the sheet.
	const auto pixel = [&](int x, int y) { return sheet->pixels[(20 + y) * sheet->width + 9 * 36 + x]; };
	EXPECT_EQ(pixel(0, 0), ColourAt(13, 1, 64, 4));
	EXPECT_EQ(pixel(8, 19), ColourAt(21, 20, 64, 4));
	EXPECT_EQ(pixel(9, 0), 0u) << "past the letter";
	EXPECT_EQ(sheet->pixels[36], 0u) << "there is no B";
	EXPECT_EQ(sheet->pixels[8], ColourAt(1 + 8, 1, 64, 4)) << "the wide A, not the one of another style";

	const Picture* digits = Find(pictures, "digits");
	ASSERT_TRUE(digits);
	const u32 three = ColourAt(1 + 3 * 12, 11, 64, 8);
	EXPECT_EQ(digits->pixels[3 * 38], three);
	const Picture* gold = Find(pictures, "gold");
	ASSERT_TRUE(gold);
	EXPECT_EQ(gold->pixels[3 * 38],
		(three & 0xff000000) | (three >> 16 & 255) * 178 / 255 << 16 | (three >> 8 & 255) * 168 / 255 << 8 | (three & 255) * 61 / 255);
	for (const char* name : {"l2", "r2", "triangle", "mask", "sly", "bottle", "sprint", "nosprint", "coin", "keys", "key", "nokey", "vault", "novault", "own_T"})
		EXPECT_TRUE(Find(pictures, name)) << name;
	const Picture* coin = Find(pictures, "coin");
	EXPECT_EQ(coin->width, 9);
	EXPECT_EQ(coin->height, 20);
	EXPECT_EQ(coin->pixels[20], ColourAt(13 + 2, 16 + 2, 64, 8));
}

TEST(GamePanelArt, TakesTheIconsOfSlyCoopersLevel)
{
	GuestMemory mem = WithPictures();
	EXPECT_FALSE(Find(Pictures(mem), "own_N"));
	// The fifth font looks like the fourth here, with other letters.
	const u32 font = 0xd83000;
	mem.Put(FONTS + 16, font);
	mem.Put(font + 0x108, 't');
	mem.Put(font + 0x110, 'N');
	const std::vector<Picture> pictures = Pictures(mem);
	for (const char* name : {"letters", "boss2", "own_N"})
		EXPECT_TRUE(Find(pictures, name)) << name;
	EXPECT_FALSE(Find(pictures, "own_F"));
	mem.Put(font + 0x4c, 0u);
	EXPECT_FALSE(Find(Pictures(mem), "own_N"));
}

TEST(GamePanelArt, HasNoLettersOfSlyCooperThatDoNotHoldTogether)
{
	constexpr u32 font = 0xd80000;
	const auto found = [](u32 address, auto value, const char* name) {
		GuestMemory bad = WithPictures();
		bad.Put(address, value);
		const std::vector<Picture> pictures = Pictures(bad);
		EXPECT_TRUE(Find(pictures, "world2"));
		return Find(pictures, name) != nullptr;
	};
	for (const u32 wild : {0u, 2u, 0xfffffffcu})
	{
		for (const u32 pointer : {FONTS, font + 0x54, font + 0x58, font + 0x7c})
			EXPECT_FALSE(found(pointer, wild, "letters")) << std::hex << pointer << " " << wild;
	}
	EXPECT_FALSE(found(font + 0x4c, 0u, "letters"));
	EXPECT_FALSE(found(font + 0x78, 201u, "letters"));
	EXPECT_FALSE(found(font + 8, 0u, "letters"));
	EXPECT_FALSE(found(font + 8, 101u, "letters"));
	// Letters that are partly or all outside of the picture.
	for (const u16 x : {u16(250), u16(300), u16(65535)})
		EXPECT_TRUE(found(font + 0x10a, x, "letters")) << x;
	EXPECT_TRUE(found(font + 0x10c, u16(60000), "letters"));
	{
		GuestMemory wide = WithPictures();
		wide.Put(font + 0x10e, u16(60000));
		const std::vector<Picture> pictures = Pictures(wide);
		ASSERT_TRUE(Find(pictures, "letters"));
		EXPECT_NE(Find(pictures, "letters")->pixels[35], 0u);
		EXPECT_EQ(Find(pictures, "letters")->pixels[36], 0u) << "a letter stays in its place";
	}
	constexpr u32 coin = font + 0x3110;
	EXPECT_FALSE(found(coin + 6, u16(60000), "coin"));
	EXPECT_FALSE(found(coin + 6, u16(0), "coin"));
	EXPECT_TRUE(found(coin + 6, u16(256), "coin"));
}

TEST(GamePanelArt, TakesTheNamesOfSlyCoopersLevels)
{
	GuestMemory mem = WithPictures();
	mem.Put(0x274430 + 4 * 4, PutText(mem, 4, "The Name of the World is long"));
	mem.Put<u32>(0x274430 + 5 * 4, 0);
	const std::vector<Picture> pictures = Pictures(mem);
	const Picture* names = Find(pictures, "names");
	ASSERT_TRUE(names);
	ASSERT_EQ(names->pixels.size(), 52 * THIEF_NAME / 2);
	const auto name = [&](u32 row) {
		std::string text;
		for (const float number : Numbers(*names))
		{
			for (int i = 0; i < 4; i++)
				text += static_cast<char>(std::bit_cast<u32>(number) >> i * 8);
		}
		return std::string(text.c_str() + row * THIEF_NAME);
	};
	EXPECT_EQ(name(0), "World 1");
	EXPECT_EQ(name(3), "The Name of the World i") << "a 0 stays at the end";
	EXPECT_EQ(name(4), "");
	EXPECT_EQ(name(5), "Level 1-0");
	EXPECT_EQ(name(5 + 9 + 3), "Level 2-3");
	EXPECT_EQ(name(5 + 4 * 9 + 1), "") << "a level that there is not";
	EXPECT_EQ(name(49), "Level 5-8");
	EXPECT_EQ(name(50), "Paris");
	EXPECT_EQ(name(51), "The Hideout");
	mem.Put<u32>(0x274430 + 4, 0);
	EXPECT_FALSE(Find(Pictures(mem), "names")) << "the program is not there yet";
}

TEST(GamePanelArt, SaysWhatIsStillToComeOfSlyCooper)
{
	const GuestMemory good = WithPictures();
	EXPECT_EQ(Done(good), 3);
	const auto done = [&](u32 address) {
		GuestMemory mem = good;
		mem.Put(address, 0u);
		return Done(mem);
	};
	EXPECT_EQ(done(MAPS + 8), 2) << "no map";
	EXPECT_EQ(done(FONTS), 2) << "no letters";
	EXPECT_EQ(done(FONTS + 12), 2) << "not all of them";
	EXPECT_EQ(done(0x274434), 2) << "no names";
}

TEST(GamePanelArt, StopsWhenNobodyWantsMoreOfSlyCooper)
{
	const GuestMemory mem = WithPictures();
	const size_t all = Pictures(mem).size();
	for (size_t limit = 0; limit < all; limit++)
	{
		std::vector<Snapshot> shots = TexturesInMemory(GAME, AllParts(GAME));
		CaptureMain(shots, mem.Bytes());
		Collector collector;
		collector.limit = limit;
		PublishTextures(shots, collector.Sink());
		EXPECT_LE(collector.pictures.size(), std::max<size_t>(limit, 1) + 2) << "one more for each of the other two kinds";
	}
}
