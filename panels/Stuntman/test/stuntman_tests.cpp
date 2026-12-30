// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Stuntman's panel: its reader, what it takes off the game's screen, and the pictures it makes from the disc.

#include "panels/Stuntman/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <random>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::Stuntman;

	constexpr u32 STUNTMAN_STUNTS = 24, STUNTMAN_ICON_SHIFT = 8;
	constexpr u32 STUNTMAN_MIRRORED = 1 << 16, STUNTMAN_UPRIGHT = 1 << 17;
	constexpr u32 STUNTMAN_ACTIVE = 1 << 18, STUNTMAN_DONE = 2 << 18, STUNTMAN_MISSED = 3 << 18;
	constexpr u32 STUNTMAN_NAME_AT = 32, STUNTMAN_NAME_SIZE = 8;

	// The objects the game keeps, at places made up here, and the words of the program that lead to them.
	constexpr u32 STATE = 0x00300000, SCENE = 0x00310000, DRIVEN = 0x00d00000, HANDLE = 0x00320000, OTHER = 0x00d80000, CLOCK_AT = 0x00330000;
	constexpr u32 LEFT = 0x00340000, STUNT_AT = 0x00350000, PARTS = 0x00360000, PART = 0x00370000, SCORES = 0x00380000, TASKS = 0x00390000, NAME = 0x003a0000, SCREEN = 0x01fe7010;
	constexpr u32 GAME_AT = 0x266130, CAR_AT = 0x267464, COUNT_AT = 0x266580, SHOWS = 0x26b71c, SCREEN_AT = 0x26b754, LEVEL_AT = 0x315118, OWN = 0x315120;
	constexpr u32 LEVELS = 0x269b70, NEEDED = 0x27b260, NAMES = 0x266e38, TESTS = 0x314080, SIGNS = SCENE + 0x1790 + 8;
	constexpr u32 SCENE_CLASS = 0x27afe8, CAR_CLASS = 0x2889f0, SCORE_CLASS = 0x27b768, TASK_CLASS = 0x27b5f0, PLAYED = 0x283868;

	// The words of the display and what the game has there.
	struct Word
	{
		u32 address, shown, item, bits = ~0u, hidden = 1000;
	};
	constexpr u32 CLOCK = Bit(Item::Clock), SPEED = Bit(Item::Speed), DAMAGE = Bit(Item::Energy), SCORE = Bit(Item::Score), LAP = Bit(Item::Lap);
	constexpr Word WORDS[] = {{0x266434, 22, CLOCK}, {0x266538, 22, CLOCK}, {0x266454, 379, SPEED}, {0x2664d0, 521, DAMAGE}, {0x266508, 14, SCORE},
		{0x287728, 0x656b6f54, LAP, 0xff, 0}, {0x287740, 0x65746147, LAP, 0xff, 0}, {0x287758, 0x2070614c, LAP, 0xff, 0}, {0x287770, 0x73696854, LAP, 0xff, 0},
		{0x287790, 0x74736146, LAP, 0xff, 0}, {0x2877a8, 0x74736146, LAP, 0xff, 0}};

	/// What scores a stunt, and the sign in the street that belongs to it.
	void PutTask(GuestMemory& mem, u32 index, u32 stunt, u32 icon, u32 looks, u32 seen)
	{
		const u32 part = PART + index * 0x40, score = SCORES + index * 0x40, task = TASKS + index * 0x100;
		mem.Put(PARTS + index * 4, part);
		mem.Put(part + 0x14, score);
		mem.Put(score, SCORE_CLASS);
		mem.Put(score + 0x1c, part + 0x20);
		mem.Put(score + 0x20, stunt);
		mem.Put(part + 0x20, task);
		mem.Put(task, TASK_CLASS);
		mem.Put(task + 0x28, looks);
		mem.Put(task + 0x30, seen);
		mem.Put(task + 0x48, icon);
	}

	/// The first film's second scene, 12 seconds after the start: one stunt done, one missed and one to be done now.
	GuestMemory Filming()
	{
		GuestMemory mem;
		mem.Put(GAME_AT, STATE);
		mem.Put(STATE + 0x9c, SCENE);
		mem.Put(SCENE, SCENE_CLASS);
		mem.Put<u32>(SCENE + 0x30, 1);
		mem.Put<u32>(SHOWS, 1);
		mem.Put(SCREEN_AT, SCREEN);
		mem.Put(SCREEN + 0x10, PLAYED);
		mem.Put(CAR_AT, DRIVEN);
		mem.Put(DRIVEN, CAR_CLASS);
		mem.Put(DRIVEN + 0x1a8, 0.25f);
		mem.Put(DRIVEN + 0x1e0, -20.0f);
		mem.Put(DRIVEN + 0x334, 0.55f);
		mem.Put(SCENE + 0x48, HANDLE);
		mem.Put(HANDLE, DRIVEN);
		mem.Put<u32>(SCENE + 0x2d4, 1);
		mem.Put<u32>(SCENE + 0x2e8, 0x1c);
		mem.Put(SCENE + 4, CLOCK_AT);
		mem.Put<s32>(CLOCK_AT + 4, 241);
		mem.Put<s32>(CLOCK_AT + 8, 241 + 12 * 60 + 30);
		mem.Put<u32>(LEVEL_AT, 0);
		mem.Put<u32>(LEVELS + 8, 4);
		mem.Put<s32>(NEEDED, 75);
		mem.Put(COUNT_AT, LEFT);
		mem.Put<u32>(LEFT + 4, 1);
		mem.Put<u32>(SCENE + 0x2fc, 4);
		mem.Put(SCENE + 0x300, STUNT_AT);
		mem.Put<s32>(SCENE + 0x304, 10);
		constexpr u32 shares[] = {10, 20, 30, 40}, states[] = {2, 0x18, 0x10, 0};
		for (u32 i = 0; i < 4; i++)
		{
			mem.Put(STUNT_AT + i * 16, shares[i]);
			mem.Put(STUNT_AT + i * 16 + 12, states[i]);
			PutTask(mem, i + 1, 3 - i, 9 + i, i * 4, i != 0);
		}
		mem.Put<u32>(SCENE + 0x18, 6);
		mem.Put(SCENE + 0x4c, PARTS);
		mem.Put(PARTS, PART);
		mem.Put(PART + 0x14, PART + 0x30); // a part of another kind
		mem.Put<u32>(PART + 0x30, 0x27c258);
		mem.Put(NAMES + 4, NAME);
		std::memcpy(&mem.Bytes()[NAME], "Safe Stealin'", 13);
		for (const Word& word : WORDS)
			mem.Put(word.address, word.shown);
		return mem;
	}

	void PutSign(GuestMemory& mem, u32 icon, s32 state)
	{
		mem.Put<u32>(SIGNS + 8, 1);
		mem.Put<u32>(SIGNS + 0xc, 3);
		mem.Put<s32>(SIGNS + 0x14, state);
		mem.Put<u32>(SIGNS + 0x18, 4);
		mem.Put(SIGNS + 0x1c, icon);
	}

	/// A driving game: 1 with tokens, 2 with gates and 3 with laps.
	GuestMemory Driving(u32 kind)
	{
		GuestMemory mem = Filming();
		mem.Put<u32>(SCENE + 0x2d4, 2);
		mem.Put<u32>(SCREEN + 0x10, 0x284100);
		mem.Put<u32>(SCENE + 0x2e8, kind == 1 ? 0x14 : kind == 2 ? 0xa : 0x35);
		mem.Put<u32>(SCENE + 0x2fc, 0);
		mem.Put<u32>(LEVEL_AT, 24);
		mem.Put<u32>(LEVELS + 24 * 0x54 + 8, 0x14);
		mem.Put(TESTS, kind);
		const std::array<s32, 16> numbers = {s32(kind), 0, 0, 12, 5, 3, 0, 8, 1, 6, 1830, 300, 7, 30, 4, 0};
		for (u32 i = 0; i < numbers.size(); i++)
			mem.Put(TESTS + i * 4, numbers[i]);
		return mem;
	}

	std::string NameOf(const Frame& frame)
	{
		std::string name;
		for (u32 i = 0; i < STUNTMAN_NAME_SIZE * 4; i++)
		{
			if (const char letter = static_cast<char>(frame[Points + STUNTMAN_NAME_AT + i / 4] >> i % 4 * 8))
				name += letter;
		}
		return name;
	}
	constexpr s32 Known(u32 icon) { return static_cast<s32>((icon + 1) << STUNTMAN_ICON_SHIFT); }
} // namespace

TEST(Stuntman, ReadsAScene)
{
	const Frame f = Filming().Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Speed], 44) << "backwards";
	EXPECT_EQ(f[Miles], 1);
	EXPECT_EQ(f[Throttle], 500);
	EXPECT_EQ(f[Brake], 0);
	EXPECT_EQ(f[Condition], 750);
	EXPECT_EQ(f[LapTime], 12500);
	EXPECT_EQ(f[Shown], STUNTMAN_CLOCK | STUNTMAN_DAMAGE);
	EXPECT_EQ(f[TimeLeft], 0);
	EXPECT_EQ(f[Scene], static_cast<s32>(StuntmanPoster::London));
	EXPECT_EQ(f[Level], 2);
	EXPECT_EQ(NameOf(f), "Safe Stealin'");
	EXPECT_EQ(f[Score], 10);
	EXPECT_EQ(f[StuntmanNeeded], 75);
	EXPECT_EQ(f[StuntmanSign], 0);
	EXPECT_EQ(f[Event], 0);
	ASSERT_EQ(f[StuntmanStunts], 4);
	EXPECT_EQ(f[Points], static_cast<s32>(10 | STUNTMAN_DONE | STUNTMAN_MIRRORED | STUNTMAN_UPRIGHT) | Known(12));
	EXPECT_EQ(f[Points + 1], static_cast<s32>(20 | STUNTMAN_MISSED | STUNTMAN_UPRIGHT) | Known(11));
	EXPECT_EQ(f[Points + 2], static_cast<s32>(30 | STUNTMAN_ACTIVE | STUNTMAN_MIRRORED) | Known(10));
	EXPECT_EQ(f[Points + 3], 40) << "its sign has not been seen";
	EXPECT_EQ(f[Points + 4], 0);
}

TEST(Stuntman, ReadsTheClocks)
{
	GuestMemory mem = Filming();
	mem.Put<s32>(CLOCK_AT + 8, 241 + 61 * 60 + 59);
	EXPECT_EQ(mem.Read(GAME)[LapTime], 61990) << "the last frame of a second";
	mem.Put<s32>(CLOCK_AT + 8, 241 + 61 * 60 + 58);
	EXPECT_EQ(mem.Read(GAME)[LapTime], 61960);
	mem.Put<s32>(CLOCK_AT + 0x10, 70 * 60);
	EXPECT_EQ(mem.Read(GAME)[LapTime], 8030) << "down from a limit";
	mem.Put<s32>(CLOCK_AT + 8, 100000);
	EXPECT_EQ(mem.Read(GAME)[LapTime], 0);
	mem.Put<s32>(CLOCK_AT + 0x10, 0);
	mem.Put<s32>(CLOCK_AT + 8, 400000);
	EXPECT_EQ(mem.Read(GAME)[LapTime], 5999990);

	mem.Put<u32>(LEFT, 1);
	mem.Put<s32>(LEFT + 0x14, 270);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Shown], STUNTMAN_CLOCK | STUNTMAN_DAMAGE | STUNTMAN_COUNTDOWN);
	EXPECT_EQ(f[TimeLeft], 450);
	mem.Put<u32>(LEFT + 4, 0);
	EXPECT_FALSE(mem.Read(GAME)[Shown] & STUNTMAN_COUNTDOWN) << "it counts, and the game does not show it";
	mem.Put<u32>(COUNT_AT, 0);
	mem.Put<u32>(0, 1); // what a console has at the start of its memory
	mem.Put<u32>(4, 1);
	EXPECT_EQ(mem.Read(GAME)[Valid], 1);
	EXPECT_FALSE(mem.Read(GAME)[Shown] & STUNTMAN_COUNTDOWN);

	// Some levels have no clock, but one that a player has built has it.
	mem.Put<u32>(LEVELS + 8, 6);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Shown], STUNTMAN_DAMAGE);
	EXPECT_EQ(f[LapTime], 0);
	mem.Put<u32>(OWN, 1);
	EXPECT_TRUE(mem.Read(GAME)[Shown] & STUNTMAN_CLOCK);
}

TEST(Stuntman, ShowsNoDamageWhereTheGameDoesNot)
{
	const auto expect_none = [](u32 address, auto value, const char* what) {
		GuestMemory mem = Filming();
		mem.Put(address, value);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1) << what;
		EXPECT_FALSE(f[Shown] & STUNTMAN_DAMAGE) << what;
		EXPECT_EQ(f[Condition], 0) << what;
	};
	expect_none(SCENE + 0x48, 0u, "no car named");
	expect_none(HANDLE, 0u, "it is not there");
	expect_none(HANDLE, OTHER, "it is no car");
	expect_none(DRIVEN + 0x1a8, NOT_A_NUMBER, "no number");
	expect_none(DRIVEN + 0x1a8, -1.0f, "less than nothing");
	GuestMemory mem = Filming();
	mem.Put(DRIVEN + 0x1a8, 7.0f);
	EXPECT_EQ(mem.Read(GAME)[Condition], 0);
	EXPECT_TRUE(mem.Read(GAME)[Shown] & STUNTMAN_DAMAGE);
	mem.Put(DRIVEN + 0x1e0, 1000.0f);
	EXPECT_EQ(mem.Read(GAME)[Speed], 999);
	mem.Put(DRIVEN + 0x334, 3.0f);
	EXPECT_EQ(mem.Read(GAME)[Throttle], 1000);
	mem.Put(DRIVEN + 0x334, 0.05f);
	EXPECT_EQ(mem.Read(GAME)[Throttle], 0);
	mem.Put(DRIVEN + 0x334, -0.55f);
	mem.Put(DRIVEN + 0x338, 0.19f);
	EXPECT_EQ(mem.Read(GAME)[Throttle], 0);
	EXPECT_EQ(mem.Read(GAME)[Brake], 600) << "backwards, and a little of the brake";
	mem.Put(DRIVEN + 0x338, 1.0f);
	EXPECT_EQ(mem.Read(GAME)[Brake], 1000);
}

TEST(Stuntman, HasTheSignOfTheDisplay)
{
	GuestMemory mem = Filming();
	PutSign(mem, 21, 0);
	EXPECT_EQ(mem.Read(GAME)[StuntmanSign], Known(21) | static_cast<s32>(STUNTMAN_ACTIVE));
	PutSign(mem, 26, 1);
	mem.Put<u32>(SIGNS + 4, 1);
	EXPECT_EQ(mem.Read(GAME)[StuntmanSign], Known(26) | static_cast<s32>(STUNTMAN_DONE | STUNTMAN_MIRRORED));
	PutSign(mem, 0, -1);
	mem.Put<u32>(SIGNS + 4, 0);
	mem.Put<u32>(SIGNS, 1);
	EXPECT_EQ(mem.Read(GAME)[StuntmanSign], Known(0) | static_cast<s32>(STUNTMAN_MISSED | STUNTMAN_UPRIGHT));
	const auto expect_none = [&](u32 address, u32 value, const char* what) {
		GuestMemory other = mem;
		other.Put(address, value);
		const Frame f = other.Read(GAME);
		EXPECT_EQ(f[Valid], 1) << what;
		EXPECT_EQ(f[StuntmanSign], 0) << what;
	};
	expect_none(SIGNS + 0xc, 0, "it is the next one, and is not shown yet");
	expect_none(SIGNS + 0x14, 2, "it is on its way out");
	expect_none(SIGNS + 0x14, static_cast<u32>(-2), "no such state");
	expect_none(SIGNS + 0x18, 3, "a picture of another file");
	expect_none(SIGNS + 0x1c, STUNTMAN_ICONS, "no such sign");
}

TEST(Stuntman, ReadsTheDrivingGames)
{
	Frame f = Driving(1).Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Event], static_cast<s32>(StuntmanTest::Tokens));
	EXPECT_EQ(f[Gate], 5);
	EXPECT_EQ(f[Gates], 12);
	EXPECT_EQ(f[Level], 2);
	EXPECT_EQ(f[Scene], static_cast<s32>(StuntmanPoster::DrivingGames));
	EXPECT_EQ(NameOf(f), "");
	EXPECT_EQ(f[StuntmanStunts], 0);
	EXPECT_TRUE(f[Shown] & STUNTMAN_CLOCK);
	EXPECT_EQ(f[LapTime], 12500);

	f = Driving(2).Read(GAME);
	EXPECT_EQ(f[Event], static_cast<s32>(StuntmanTest::Gates));
	EXPECT_EQ(f[Gate], 7);
	EXPECT_EQ(f[Gates], 30);
	EXPECT_EQ(f[StuntmanPenalty], 4);
	EXPECT_EQ(f[Level], 3);

	f = Driving(3).Read(GAME);
	EXPECT_EQ(f[Event], static_cast<s32>(StuntmanTest::Laps));
	EXPECT_EQ(f[Lap], 1);
	EXPECT_EQ(f[Laps], 3);
	EXPECT_EQ(f[Gate], 6);
	EXPECT_EQ(f[Gates], 8);
	EXPECT_EQ(f[BestLap], 30500);
	EXPECT_EQ(f[StuntmanLap], 7500);
	EXPECT_EQ(f[LapTime], 12500);
	EXPECT_EQ(f[Level], 7);

	GuestMemory mem = Driving(3);
	mem.Put<s32>(TESTS + 0x20, 4);
	EXPECT_EQ(mem.Read(GAME)[Lap], 3) << "after the last lap";
	mem.Put<s32>(TESTS + 0x24, -5);
	mem.Put<s32>(TESTS + 0x1c, 100000);
	EXPECT_EQ(mem.Read(GAME)[Gate], 0);
	EXPECT_EQ(mem.Read(GAME)[Gates], 999);
	mem.Put<u32>(TESTS, 4);
	EXPECT_EQ(mem.Read(GAME)[Event], 0);
	EXPECT_EQ(mem.Read(GAME)[Gates], 0);

	// The numbers of the last driving game are still there in a scene of a film.
	mem = Driving(3);
	mem.Put<u32>(SCENE + 0x2d4, 1);
	EXPECT_EQ(mem.Read(GAME)[Event], 0);
	mem.Put<u32>(SCENE + 0x2d4, 3);
	mem.Put<u32>(SCENE + 0x2e8, 0x34);
	mem.Put<u32>(SCREEN + 0x10, 0x283cb0);
	mem.Put<u32>(DRIVEN, 0x286218); // a car of another kind, and a clock that never starts
	mem.Put<u32>(CLOCK_AT + 4, 0);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Condition], 750);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Scene], static_cast<s32>(StuntmanPoster::Constructor));
}

TEST(Stuntman, KnowsEveryScene)
{
	struct Case
	{
		u32 number;
		StuntmanPoster poster;
		s32 scene;
		s32 name;
	};
	using enum StuntmanPoster;
	for (const Case& c : {Case{0x1b, London, 1, 0}, {0x1f, London, 5, 4}, {0x16, Show1, 1, 5}, {0x20, Louisiana, 1, 6}, {0x22, Louisiana, 3, 8}, {0x17, Show2, 2, 9},
			 {0x23, Bangkok, 1, 10}, {0x26, Bangkok, 4, 13}, {0x18, Show3, 3, 14}, {0x27, Switzerland, 1, 15}, {0x28, Switzerland, 2, 16}, {0x2a, Switzerland, 3, 17},
			 {0x19, Show4, 4, 18}, {0x2b, Egypt, 1, 19}, {0x2e, Egypt, 4, 22}, {0x1a, Show5, 5, 23}, {0x2f, Monaco, 1, 24}, {0x33, Monaco, 5, 28},
			 {8, DrivingGames, 1, -1}, {0xc, DrivingGames, 5, -1}, {0xd, DrivingGames, 1, -1}, {0x12, DrivingGames, 6, -1}, {0x13, DrivingGames, 1, -1},
			 {0x15, DrivingGames, 3, -1}, {0x35, DrivingGames, 7, -1}, {0x34, Constructor, 0, -1}, {0x29, None, 0, -1}, {7, None, 0, -1}, {0x36, None, 0, -1},
			 {0xffffffff, None, 0, -1}})
	{
		GuestMemory mem = Filming();
		for (u32 i = 0; i < 29; i++)
		{
			mem.Put(NAMES + i * 4, NAME + i * 16);
			mem.Put<u32>(NAME + i * 16, 'a' + i);
		}
		mem.Put(NAMES - 4, NAME); // other words before the list
		mem.Put<u32>(0, 'x');
		mem.Put(SCENE + 0x2e8, c.number);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		EXPECT_EQ(f[Scene], static_cast<s32>(c.poster)) << c.number;
		EXPECT_EQ(f[Level], c.scene) << c.number;
		EXPECT_EQ(NameOf(f), c.name < 0 ? "" : std::string(1, static_cast<char>('a' + c.name))) << c.number;
	}
	GuestMemory mem = Filming();
	std::memset(&mem.Bytes()[NAME], 'x', 100);
	EXPECT_EQ(NameOf(mem.Read(GAME)), std::string(31, 'x'));
	mem.Put<u8>(NAME + 3, 0x80);
	EXPECT_EQ(NameOf(mem.Read(GAME)), "xxx");
}

TEST(Stuntman, HasNoGaugesOutsideOfAScene)
{
	ExpectRejected<u32>(Filming(), GAME, SHOWS, 0, "in the menu, and in a replay without them");
	ExpectRejected<u32>(Filming(), GAME, SCENE + 0x30, 0, "a replay");
	ExpectRejected<s32>(Filming(), GAME, CLOCK_AT + 8, 59, "behind the poster, while the scene loads");
	ExpectRejected<u32>(Filming(), GAME, SCREEN_AT, 0, "no screen");
	ExpectRejected<u32>(Filming(), GAME, SCREEN + 0x10, 0x281858, "the message after a failed take");
	ExpectRejected<u32>(Filming(), GAME, CAR_AT, 0, "without a car");
	ExpectRejected<u32>(Filming(), GAME, DRIVEN, CAR_CLASS + 8, "another object for the car");
	ExpectRejected<u32>(Filming(), GAME, GAME_AT, 0, "while the game starts");
	ExpectRejected<u32>(Filming(), GAME, STATE + 0x9c, 0, "no scene");
	ExpectRejected<u32>(Filming(), GAME, SCENE, 0, "another object for the scene");
	for (const u32 kind : {0u, 4u, 5u, 6u, 7u, 8u, 9u})
		ExpectRejected(Filming(), GAME, SCENE + 0x2d4, kind, "a film, or something that no player sees");
}

TEST(Stuntman, RefusesWrongValues)
{
	ExpectRejected(Filming(), GAME, DRIVEN + 0x1e0, NOT_A_NUMBER, "speed");
	ExpectRejected(Filming(), GAME, DRIVEN + 0x1e0, 1e9f, "speed");
	ExpectRejected(Filming(), GAME, DRIVEN + 0x334, NOT_A_NUMBER, "gas");
	ExpectRejected(Filming(), GAME, DRIVEN + 0x338, NOT_A_NUMBER, "brake");
	ExpectRejected<s32>(Filming(), GAME, SCENE + 0x304, 101, "more than all of it");
	ExpectRejected<s32>(Filming(), GAME, SCENE + 0x304, -1, "less than nothing");
	ExpectRejected<u32>(Filming(), GAME, SCENE + 0x300, 0, "no list of stunts");
	ExpectRejected<u32>(Filming(), GAME, SCENE + 0x2fc, STUNTMAN_STUNTS + 1, "too many stunts");
	ExpectRejected<u32>(Filming(), GAME, STUNT_AT + 3 * 16, 101, "a stunt with too much");
	ExpectRejected<u32>(Filming(), GAME, LEVEL_AT, 20, "stunts in a level without a career");
	GuestMemory mem = Filming();
	mem.Put<s32>(NEEDED, 1000);
	EXPECT_EQ(mem.Read(GAME)[StuntmanNeeded], 100);
	mem.Put<s32>(STUNT_AT + 12, 4);
	EXPECT_EQ(mem.Read(GAME)[Points] & 3 << 18, static_cast<s32>(STUNTMAN_DONE)) << "on its way to the lower bar";
	mem.Put<s32>(STUNT_AT + 12, 8);
	EXPECT_EQ(mem.Read(GAME)[Points] & 3 << 18, static_cast<s32>(STUNTMAN_MISSED));
}

TEST(Stuntman, FindsTheSignsOfTheStunts)
{
	const auto without = [](u32 address, u32 value, const char* what) {
		GuestMemory mem = Filming();
		mem.Put(address, value);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1) << what;
		EXPECT_EQ(f[Points + 2] >> STUNTMAN_ICON_SHIFT & 0xff, 0) << what;
		EXPECT_EQ(f[Points + 4], 0) << what;
	};
	EXPECT_EQ(Filming().Read(GAME)[Points + 2] >> STUNTMAN_ICON_SHIFT & 0xff, 11);
	without(TASKS + 2 * 0x100 + 0x30, 0, "not seen yet");
	without(TASKS + 2 * 0x100 + 0x48, STUNTMAN_ICONS, "no such sign");
	without(TASKS + 2 * 0x100, 1, "another object for the task");
	without(PART + 2 * 0x40 + 0x20, 0, "no task");
	without(SCORES + 2 * 0x40 + 0x1c, 0, "no task");
	without(SCORES + 2 * 0x40 + 0x20, 4, "no such stunt");
	without(SCORES + 2 * 0x40, 1, "another part");
	without(PART + 2 * 0x40 + 0x14, 0, "a part without an object");
	without(PARTS + 2 * 4, 0, "no part");
	without(SCENE + 0x18, 2, "a shorter list");
	without(SCENE + 0x4c, 0, "no list");

	// It looks through a list only so far, whatever its length says.
	GuestMemory mem = Filming();
	mem.Put<u32>(PARTS + 2 * 4, 0);
	mem.Put(PARTS + 599 * 4, PART + 2 * 0x40);
	mem.Put<u32>(SCENE + 0x18, 0xffffffff);
	EXPECT_EQ(mem.Read(GAME)[Points + 2] >> STUNTMAN_ICON_SHIFT & 0xff, 11);
	mem.Put<u32>(PARTS + 599 * 4, 0);
	mem.Put(PARTS + 600 * 4, PART + 2 * 0x40);
	EXPECT_EQ(mem.Read(GAME)[Points + 2] >> STUNTMAN_ICON_SHIFT & 0xff, 0);
}

// ---- The game's own display ----

TEST(Stuntman, ItsGaugesLeaveTheScreen)
{
	ExpectTheReaderDoesNotNotice(GAME, Filming().Bytes());
	ExpectTheReaderDoesNotNotice(GAME, Driving(3).Bytes());
	constexpr u32 ALL = CLOCK | SPEED | DAMAGE | SCORE | LAP;
	for (const u32 items : {CLOCK, SPEED, DAMAGE, SCORE, LAP, ALL})
	{
		GuestMemory mem = Filming(), expected = Filming();
		for (const Word& word : WORDS)
		{
			if (word.item & items)
				expected.Put(word.address, (word.shown & ~word.bits) | word.hidden);
		}
		OwnDisplay display;
		EXPECT_TRUE(display.Update(GAME, mem.Bytes(), items, false));
		EXPECT_TRUE(mem.Bytes() == expected.Bytes()) << std::hex << items;
		EXPECT_TRUE(display.Update(GAME, mem.Bytes(), 0, false));
		EXPECT_TRUE(mem.Bytes() == Filming().Bytes()) << std::hex << items;
	}
	GuestMemory mem = Filming();
	OwnDisplay display;
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), ALL, false));
	EXPECT_TRUE(AfterLoading().Update(GAME, mem.Bytes(), 0, false)) << "a state that was saved without them";
	EXPECT_TRUE(mem.Bytes() == Filming().Bytes());
}

TEST(Stuntman, TouchesNothingThatItDoesNotKnow)
{
	const auto stays = [](u32 address, u32 value) {
		GuestMemory mem = Filming();
		mem.Put(address, value);
		const std::vector<u8> before = mem.Bytes();
		OwnDisplay display;
		EXPECT_FALSE(display.Update(GAME, mem.Bytes(), ~Bit(Item::Other), false)) << std::hex << address;
		EXPECT_TRUE(mem.Bytes() == before);
	};
	for (const Word& word : WORDS)
		stays(word.address, word.shown + 1);
	stays(SHOWS, 0);
	stays(CAR_AT, 0);
	ExpectItemsComeBackWithout(GAME, Filming().Bytes(), SHOWS, 0);
}

TEST(Stuntman, StaysInsideOfTheMemoryWithWildPointers)
{
	std::mt19937 random(7);
	GuestMemory mem = Driving(3);
	mem.Put<u32>(SCENE + 0x2fc, 4);
	mem.Put<u32>(LEVEL_AT, 0);
	const std::vector<u8> before = mem.Bytes();
	for (const u32 pointer : {GAME_AT, STATE + 0x9c, SCREEN_AT, CAR_AT, COUNT_AT, SCENE + 4, SCENE + 0x18, SCENE + 0x48, SCENE + 0x4c, SCENE + 0x2fc, SCENE + 0x300, HANDLE,
			 LEVEL_AT, PARTS + 4, PART + 0x54, SCORES + 0x5c, SCORES + 0x60, PART + 0x60, NAMES + 4, SCENE + 0x2e8, TESTS + 0x2c, CLOCK_AT + 4, CLOCK_AT + 8, LEFT + 0x14})
	{
		u32 good;
		std::memcpy(&good, &mem.Bytes()[pointer], 4);
		for (const u32 value : {0xffffffffu, 0x01fffffcu, 0x01fff000u, 0x7ffffffcu, 0x80000000u, static_cast<u32>(random()) & 0x1fffffc})
		{
			mem.Put(pointer, value);
			(void)mem.Read(GAME);
			OwnDisplay display;
			display.Update(GAME, mem.Bytes(), ~Bit(Item::Other), false);
			display.Update(GAME, mem.Bytes(), 0, false);
		}
		mem.Put(pointer, good);
	}
	EXPECT_TRUE(mem.Bytes() == before);
}

// ---- The disc ----

namespace
{
	constexpr u32 SIGN_SECTOR = 1570, DISPLAY_SECTOR = 1643, LETTER_SECTOR = 409803, TABLE_SECTOR = 409266;
	struct Poster
	{
		u32 sector, crc;
	};
	constexpr Poster POSTERS[] = {{189301, 0x67bb4a2b}, {189172, 0x70fa513c}, {188905, 0x0d5a7cd5}, {188776, 0x4b85ddb3}, {189043, 0xa5523ee8}, {189559, 0xff73f352},
		{188002, 0x8625eb23}, {188131, 0xde0964c4}, {188260, 0x6f73ae76}, {188389, 0x3fac75e6}, {188518, 0x35af815f}, {189430, 0x305ae4b4}, {188647, 0x3ac88659}};

	/// The palette of the letters and signs here: a light grey, and nothing for an even index.
	std::vector<u8> InkPalette()
	{
		std::vector<u8> palette(1024);
		for (int i = 0; i < 256; i++)
		{
			const u32 colour = i & 1 ? 0x80ffffff : 0;
			std::memcpy(&palette[4 * (PaletteY(i, 8) * 16 + PaletteX(i, 8))], &colour, 4);
		}
		return palette;
	}
	void PutBytes(std::vector<u8>& file, size_t at, const std::vector<u8>& bytes) { std::copy(bytes.begin(), bytes.end(), file.begin() + at); }

	/// A picture as the game has it on its disc. Narrow ones are longer than the GS's pages are high, so they come in pieces.
	void PutPicture(std::vector<u8>& file, size_t at, int width, int height, int (*index)(int x, int y, int depth))
	{
		if (width >= 64)
		{
			GSLocalMemory mem;
			PutBytes(file, at, UploadPixels(mem, width, height, 8, index));
			return;
		}
		static int (*piece)(int, int, int);
		static int above;
		piece = index;
		for (above = 0; above < height; above += 32)
		{
			GSLocalMemory mem;
			PutBytes(file, at + above * width, UploadPixels(mem, width, 32, 8, [](int x, int y, int depth) { return piece(x, y + above, depth); }));
		}
	}

	std::vector<u8>& PosterFile(Disc& disc, u32 number)
	{
		std::vector<u8>& file = disc.Add(POSTERS[number].sector, 263600);
		PutPicture(file, 0x180, 512, 512, IndexAt);
		PutBytes(file, 0x40180, LinearPalette(8));
		ForceChecksum(file, POSTERS[number].crc);
		return file;
	}

	/// Every letter is a solid block of its own size, from its own place on.
	constexpr int LETTER_WIDTH = 14, LETTER_HEIGHT = 25;
	int LetterInk(int, int, int) { return 1; }
	int SignInk(int x, int y, int) { return y < 24 && x < 32 ? 1 : 0; }
	int DigitInk(int, int y, int) { return y % 2048 < 22 * 3 || y >= 22 * 10 ? 1 : 0; } // of the clock: 0, 1, 2 and the colon
	int CarInk(int x, int, int) { return x < 64 ? 1 : 0; }

	Disc MakeDisc(u32 poster = 0)
	{
		Disc disc;
		PosterFile(disc, poster);
		std::vector<u8>& letters = disc.Add(LETTER_SECTOR, 203920);
		PutPicture(letters, 0x20b00, 256, 256, LetterInk);
		PutBytes(letters, 0x20700, InkPalette());
		ForceChecksum(letters, 0x8633dfc1);
		std::vector<u8>& table = disc.Add(TABLE_SECTOR, 2048);
		for (u32 i = 0; i < 189; i++)
		{
			const u32 head = (0x21 + i) | 7 << 24, place = i % 16 * 15 | (i / 16 * 20) << 8 | LETTER_WIDTH << 16 | LETTER_HEIGHT << 24;
			std::memcpy(&table[0x24 + i * 8], &head, 4);
			std::memcpy(&table[0x28 + i * 8], &place, 4);
		}
		ForceChecksum(table, 0x5f598115);
		std::vector<u8>& signs = disc.Add(SIGN_SECTOR, 147624);
		for (u32 i = 0; i < STUNTMAN_ICONS; i++)
		{
			PutPicture(signs, 0x2000 + i * 0x1000, 64, 64, SignInk);
			PutBytes(signs, 0x1d000 + i * 0x400, InkPalette());
		}
		ForceChecksum(signs, 0x7ae54588);
		std::vector<u8>& display = disc.Add(DISPLAY_SECTOR, 225348);
		PutPicture(display, 0x8d80, 16, 256, DigitInk);
		PutPicture(display, 0xad80, 32, 512, LetterInk);
		PutPicture(display, 0x24180, 128, 64, CarInk);
		PutPicture(display, 0x26180, 128, 64, LetterInk);
		for (const u32 palette : {0x34580, 0x34980, 0x35980, 0x35d80})
			PutBytes(display, palette, InkPalette());
		ForceChecksum(display, 0xdc6cdd57);
		return disc;
	}

	const Picture* Find(const Collector& all, std::string_view name)
	{
		const auto it = std::ranges::find(all.pictures, name, &Picture::name);
		return it == all.pictures.end() ? nullptr : &*it;
	}
	u32 At(const Picture& picture, int x, int y) { return picture.pixels[size_t(y) * picture.width + x]; }
} // namespace

TEST(Stuntman, MakesItsPicturesFromTheDisc)
{
	Disc disc = MakeDisc();
	Collector all;
	ASSERT_TRUE(PublishDisc(GAME, disc.Reader(), all.Sink(), 1));
	ASSERT_EQ(all.pictures.size(), 7u);
	const Picture *poster = Find(all, "poster"), *letters = Find(all, "letters"), *signs = Find(all, "signs"), *clock = Find(all, "clock");
	const Picture *digits = Find(all, "digits"), *car = Find(all, "car"), *wreck = Find(all, "wreck");
	ASSERT_TRUE(poster && letters && signs && clock && digits && car && wreck);
	ExpectMadeUpPicture(*poster, 512, 512, 8);

	// A letter begins one row below the upper edge of its cell and is 25 rows high, all of it twice as large.
	const int count = static_cast<int>(STUNTMAN_LETTERS.size());
	ASSERT_EQ(letters->width, count * 48);
	ASSERT_EQ(letters->height, 64);
	for (int i = 0; i < count; i++)
	{
		EXPECT_EQ(At(*letters, i * 48 + 10, 20), 0xffffffff) << STUNTMAN_LETTERS[i];
		EXPECT_EQ(At(*letters, i * 48 + 10, 50), 0xffffffff) << STUNTMAN_LETTERS[i];
		EXPECT_EQ(At(*letters, i * 48 + 10, 56) >> 24, 0u) << STUNTMAN_LETTERS[i];
		EXPECT_EQ(At(*letters, i * 48 + 32, 20) >> 24, 0u) << STUNTMAN_LETTERS[i];
	}

	// The game draws its signs upside down, and here each is there in three colours.
	ASSERT_EQ(signs->width, 27 * 128);
	ASSERT_EQ(signs->height, 3 * 128);
	for (int i = 0; i < 27; i++)
	{
		const u32 yellow = At(*signs, i * 128 + 20, 100), green = At(*signs, i * 128 + 20, 228), red = At(*signs, i * 128 + 20, 356);
		EXPECT_TRUE((yellow >> 16 & 255) > 200 && (yellow >> 8 & 255) > 180 && (yellow & 255) < 40) << i;
		EXPECT_TRUE((green >> 16 & 255) < 60 && (green >> 8 & 255) > 180) << i;
		EXPECT_TRUE((red >> 16 & 255) > 200 && (red >> 8 & 255) < 80) << i;
		EXPECT_EQ(At(*signs, i * 128 + 20, 40) >> 24, 0u) << i;
		EXPECT_EQ(At(*signs, i * 128 + 100, 100) >> 24, 0u) << i;
	}

	ASSERT_EQ(clock->width, 11 * 64);
	ASSERT_EQ(clock->height, 88);
	for (int i = 0; i < 11; i++)
		EXPECT_EQ(At(*clock, i * 64 + 32, 44) >> 24, i < 3 || i == 10 ? 255u : 0u) << i;
	ASSERT_EQ(digits->width, 10 * 128);
	ASSERT_EQ(digits->height, 144);
	EXPECT_EQ(At(*digits, 9 * 128 + 64, 72), 0xffffffff);

	for (const Picture* picture : {car, wreck})
	{
		ASSERT_EQ(picture->width, 512);
		ASSERT_EQ(picture->height, 256);
		EXPECT_EQ(At(*picture, 100, 128) >> 24, 255u);
		EXPECT_EQ(At(*picture, 400, 128) >> 24, picture == car ? 255u : 0u);
	}
}

TEST(Stuntman, HasAPosterForEveryFilm)
{
	for (u32 i = 0; i < std::size(POSTERS); i++)
	{
		Disc disc = MakeDisc(i);
		Collector all;
		all.limit = 1;
		EXPECT_FALSE(PublishDisc(GAME, disc.Reader(), all.Sink(), static_cast<s32>(i) + 1)) << "it stops when it is told to";
		ASSERT_EQ(all.pictures.size(), 1u) << i;
		EXPECT_EQ(all.pictures[0].name, "poster");
	}
	Disc disc = MakeDisc();
	for (const s32 scene : {0, 14, -1, 1000})
	{
		Collector all;
		EXPECT_TRUE(PublishDisc(GAME, disc.Reader(), all.Sink(), scene)) << scene;
		EXPECT_FALSE(Find(all, "poster")) << scene;
		EXPECT_TRUE(Find(all, "letters")) << scene;
	}
}

TEST(Stuntman, TakesNothingFromAnotherDisc)
{
	for (const u32 sector : {SIGN_SECTOR, DISPLAY_SECTOR, LETTER_SECTOR, TABLE_SECTOR, POSTERS[0].sector})
	{
		Disc disc = MakeDisc();
		disc.At(sector)[100] ^= 1;
		Collector all;
		EXPECT_FALSE(PublishDisc(GAME, disc.Reader(), all.Sink(), 1)) << sector;
	}
	for (size_t limit = 1; limit < 7; limit++)
	{
		Disc disc = MakeDisc();
		Collector all;
		all.limit = limit;
		EXPECT_FALSE(PublishDisc(GAME, disc.Reader(), all.Sink(), 1));
		EXPECT_EQ(all.pictures.size(), limit);
	}
}
