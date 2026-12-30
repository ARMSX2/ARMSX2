// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Sonic Riders: Zero Gravity: the reader, what comes off its screen, and its pictures.

#include "panels/SonicRidersZeroGravity/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <cmath>
#include <cstring>
#include <map>
#include <string>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::SonicRiders;
	constexpr u32 RACE = 0x1d00000, DISPLAY = 0x1c00000, CLOCK = 0x1c10000, MAP = 0x1c20000;
	constexpr u32 KINDS = 0x1a00000, WAYS = 0x1a10000, GEARS = 0x1a20000, SHOWN_IN_STORY = 0x1f7f, SPARE = 0x01d80101;

	u32 RacerOf(u32 i) { return 0x1b00000 + i * 0x2000; }
	u32 GearOf(u32 i) { return GEARS + i * 0x200; }

	void Move(GuestMemory& mem, u32 racer, float x, float y, float z)
	{
		mem.Put(RacerOf(racer) + 0x2c0, x);
		mem.Put(RacerOf(racer) + 0x2c4, y);
		mem.Put(RacerOf(racer) + 0x2c8, z);
	}

	/// The second lap of a race of the story with three on the course, in the third place.
	GuestMemory InRace()
	{
		GuestMemory mem;
		mem.Put(0xaf0e00, RACE);
		mem.Put(0xaf0e2c, DISPLAY);
		mem.Put(RACE + 0x960, SHOWN_IN_STORY);
		mem.Put<u32>(RACE + 0x968, 1);
		mem.Put<u32>(RACE + 0xcb4, 8);
		mem.Put<u32>(RACE + 0x77c, 3);
		mem.Put<u32>(RACE + 0x78c, 3);
		mem.Put<u32>(RACE + 0x83c, 1);
		mem.Put<u32>(RACE + 0x840, 50);
		mem.Put(RACE + 0x844, 68.9f);
		mem.Put<u32>(DISPLAY, 0x6a87f0);
		mem.Put<u8>(DISPLAY + 0x10, 4);
		mem.Put(DISPLAY + 0xf8, MAP);
		mem.Put(DISPLAY + 0xfc, CLOCK);
		mem.Put<u32>(DISPLAY + 0x110, 1);
		mem.Put<u8>(DISPLAY + 0x116, 255);
		mem.Put<u32>(CLOCK, 5);
		mem.Put(CLOCK + 0x14, SPARE);
		const u32 characters[] = {0, 17, 0x12};
		for (u32 i = 0; i < 3; i++)
		{
			const u32 racer = RacerOf(i);
			mem.Put(0xaf0e04 + i * 4, racer);
			mem.Put<u32>(racer, 0x69cec0);
			mem.Put<u8>(racer + 0x11a1, 1);
			mem.Put(racer + 0xd70, GearOf(i));
			mem.Put(RACE + 0x758 + i * 4, characters[i] | 0xe0);
		}
		const u32 player = RacerOf(0), first = player + 0x440 + 0x54, second = player + 0x440 + 0xa8;
		mem.Put(player + 0x440 + 0xfc, KINDS);
		mem.Put(first + 0x34, 100.0f);
		mem.Put<s16>(first + 0x50, 100);
		mem.Put(second + 0x34, 200.0f);
		mem.Put<s16>(second + 0x50, 60);
		mem.Put(player + 0xd78, WAYS);
		mem.Put<s32>(WAYS + 0x3c, 2);
		mem.Put<u8>(player + 0xe3f, 2);
		mem.Put(player + 0xde4, 0.75f);
		mem.Put<s32>(player + 0xe00, 64);
		mem.Put(player + 0xa7c, 75.0f);
		mem.Put(player + 0xa84, 80.0f);
		const u32 parts[] = {9, 6, 8};
		for (u32 i = 0; i < 3; i++)
			mem.Put(GearOf(0) + 0xf4 + i * 4, parts[i]);
		mem.Put<u32>(GearOf(0) + 0x100, 2);
		mem.Put<u8>(GearOf(0) + 0x108, 3);
		mem.Put<u8>(GearOf(0) + 0x1b, 1);
		// The matrix lets x go up and y to the left, with the course's middle in the middle of the map.
		mem.Put<s16>(MAP + 4, 541);
		mem.Put<s16>(MAP + 6, 113);
		const float across = 221 / (320 * 1.8111511f), up = 111 / (224 * 2.4148684f);
		const float matrix[16] = {0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 1, 0, across * 10, up * 10, -10, 1};
		std::memcpy(&mem.Bytes()[MAP + 0x40], matrix, sizeof(matrix));
		Move(mem, 1, 1, 0, 0);
		Move(mem, 2, 0, 0.5f, 0);
		return mem;
	}

	s32 Head(u32 who, u32 across, u32 down) { return s32((who + 1) << 24 | (RIDERS_HEAD_FROM + across) << 12 | (RIDERS_HEAD_FROM + down)); }

	s32 Value(const GuestMemory& mem, u32 value) { return mem.Read(GAME)[Points + value]; }

	u32 WordAt(const std::vector<u8>& memory, u32 address)
	{
		u32 value;
		std::memcpy(&value, &memory[address], sizeof(value));
		return value;
	}

	/// Within a pixel's tenth, for a place that is worked out with fractions.
	void ExpectHead(s32 head, u32 who, float across, float down)
	{
		EXPECT_EQ(head >> 24, s32(who + 1));
		EXPECT_NEAR((head >> 12 & 0xfff) - RIDERS_HEAD_FROM, across, 1);
		EXPECT_NEAR((head & 0xfff) - RIDERS_HEAD_FROM, down, 1);
	}
} // namespace

TEST(GamePanels, SonicRidersShowsTheRace)
{
	const Frame f = InRace().Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	const s32 expected[] = {RIDERS_HAS_SPEED | RIDERS_HAS_MAP, 11068, 162, 750, 800, 64, 100, 3, 2, 3, 10, 7 | RIDERS_READY, 9 | RIDERS_USED};
	for (size_t i = 0; i < std::size(expected); i++)
		EXPECT_EQ(f[Points + i], expected[i]) << i;
	const s32* heads = &f[Points + RIDERS_HEADS];
	ExpectHead(heads[0], 0, 640, 640);
	ExpectHead(heads[1], 17, 640, 640 - 224 * 2.4148684f);
	ExpectHead(heads[2], 0, 640 - 160 * 1.8111511f, 640);
	for (u32 i = 3; i < RIDERS_RACERS; i++)
		EXPECT_EQ(heads[i], 0);
}

TEST(GamePanels, SonicRidersHasOnlyWhatTheKindOfRaceShows)
{
	const auto with = [](u32 shows) {
		GuestMemory mem = InRace();
		mem.Put(RACE + 0x960, shows);
		return mem.Read(GAME);
	};
	const Frame lesson = with(0xff8), alone = with(0x1ffe), blind = with(0x1f5f), left_here = with(0x80001367);
	EXPECT_EQ(lesson[Points + RIDERS_PLACE], 0);
	EXPECT_EQ(lesson[Points + RIDERS_LAPS], 0);
	EXPECT_EQ(lesson[Points + RIDERS_LAP], 0);
	EXPECT_EQ(lesson[Points + RIDERS_PARTS], 3);
	EXPECT_EQ(alone[Points + RIDERS_PLACE], 0);
	EXPECT_EQ(alone[Points + RIDERS_LAPS], 3);
	EXPECT_EQ(blind[Points + RIDERS_PARTS], 1) << "no map";
	EXPECT_EQ(blind[Points + RIDERS_HEADS], 0);
	EXPECT_EQ(left_here[Valid], 1) << "the rings are off the screen because they are here";
	EXPECT_EQ(left_here[Points + RIDERS_RINGS], 64);
	EXPECT_EQ(with(0x1070)[Valid], 0) << "survival has another display";
}

TEST(GamePanels, SonicRidersHasNoPlaceAndNoMapBeforeTheStart)
{
	for (u32 state = 0; state < 12; state++)
	{
		GuestMemory mem = InRace();
		mem.Put(RACE + 0xcb4, state);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], state >= 5 && state <= 8 ? 1 : 0) << state;
		if (!f[Valid])
			continue;
		EXPECT_EQ(f[Points + RIDERS_PLACE], state == 8 ? 3 : 0) << state;
		EXPECT_EQ(f[Points + RIDERS_PARTS], state == 8 ? 3 : 1) << state;
		EXPECT_EQ(f[Points + RIDERS_LAPS], 3);
	}
}

TEST(GamePanels, SonicRidersHidesWhatTheGameHidesItself)
{
	const auto with = [](u32 hides) {
		GuestMemory mem = InRace();
		mem.Put(DISPLAY + 0xe4, hides);
		return mem.Read(GAME);
	};
	EXPECT_EQ(with(2)[Points + RIDERS_PLACE], 0);
	EXPECT_EQ(with(2)[Points + RIDERS_LAPS], 0);
	EXPECT_EQ(with(4)[Points + RIDERS_PARTS], RIDERS_HAS_MAP);
	EXPECT_EQ(with(8)[Points + RIDERS_PARTS], RIDERS_HAS_SPEED);
	const Frame here = with(0x0e0e);
	EXPECT_EQ(here[Points + RIDERS_PLACE], 3) << "all of it is off the screen because it is here";
	EXPECT_EQ(here[Points + RIDERS_LAPS], 3);
	EXPECT_EQ(here[Points + RIDERS_PARTS], 3);
}

TEST(GamePanels, SonicRidersKeepsItsNumbersInTheirPlaces)
{
	const u32 player = RacerOf(0), able = player + 0x440 + 0x54;
	const struct
	{
		u32 address;
		float value;
		u32 field;
		s32 expected;
	} SHARES[] = {{player + 0xde4, -0.75f, RIDERS_SPEED, 162}, {player + 0xde4, 20, RIDERS_SPEED, 999}, {player + 0xde4, NAN, RIDERS_SPEED, 999},
		{player + 0xa7c, 0, RIDERS_GRAVITY, 0}, {player + 0xa7c, -4, RIDERS_GRAVITY, 0}, {player + 0xa7c, 300, RIDERS_GRAVITY, 1000}, {player + 0xa7c, NAN, RIDERS_GRAVITY, 0},
		{able + 0x34, 125, RIDERS_GRAVITY, 600}, {able + 0x34, 0, RIDERS_GRAVITY, 0}, {player + 0xa84, 10, RIDERS_GRAVITY_BEFORE, 750}, {RACE + 0x844, 250, RIDERS_TIME, 11099}};
	for (const auto& [address, value, field, expected] : SHARES)
	{
		GuestMemory mem = InRace();
		mem.Put(address, value);
		EXPECT_EQ(Value(mem, field), expected) << std::hex << address << " " << value;
	}
	const struct
	{
		u32 address;
		s32 value;
		u32 field;
		s32 expected;
	} NUMBERS[] = {{player + 0xe00, -1, RIDERS_RINGS, 0}, {player + 0xe00, 5000, RIDERS_RINGS, 999}, {WAYS + 0x3c, 4, RIDERS_LAP, 3}, {WAYS + 0x3c, -1, RIDERS_LAP, 0},
		{RACE + 0x78c, 5000, RIDERS_LAPS, 99}, {RACE + 0x83c, 100, RIDERS_TIME, 599999}, {RACE + 0x83c, -1, RIDERS_TIME, 599999}, {RACE + 0x83c, 99, RIDERS_TIME, 599068},
		{RACE + 0x840, 75, RIDERS_TIME, 11968}, {KINDS + 0xcc, 1, RIDERS_GRAVITY, 375}, {KINDS + 0xcc, 1, RIDERS_MOST_RINGS, 60}};
	for (const auto& [address, value, field, expected] : NUMBERS)
	{
		GuestMemory mem = InRace();
		mem.Put(address, value);
		EXPECT_EQ(Value(mem, field), expected) << std::hex << address << " " << value;
	}
	GuestMemory mem = InRace();
	mem.Put<u8>(player + 0xe3f, 200);
	EXPECT_EQ(Value(mem, RIDERS_PLACE), 8);
}

TEST(GamePanels, SonicRidersShowsThePartsOfTheGear)
{
	GuestMemory mem = InRace();
	mem.Put<u32>(GearOf(0) + 0x100, 0xffffffff);
	mem.Put<u32>(GearOf(0) + 0xf4, 0xffffffff);
	EXPECT_EQ(Value(mem, RIDERS_GEAR), 0) << "none there";
	EXPECT_EQ(Value(mem, RIDERS_GEAR + 1), 7) << "too dear";
	mem.Put<u32>(GearOf(0) + 0x100, 3);
	EXPECT_EQ(Value(mem, RIDERS_GEAR + 2), 9 | s32(RIDERS_USED)) << "it had its turn";
	mem.Put<u32>(GearOf(0) + 0xf4, 33);
	EXPECT_EQ(Value(mem, RIDERS_GEAR), 0) << "no such picture";
	mem.Put<u32>(GearOf(0) + 0xf4, 32);
	EXPECT_EQ(Value(mem, RIDERS_GEAR), 33);
	mem.Put<u8>(GearOf(0) + 0x108, 1);
	EXPECT_EQ(Value(mem, RIDERS_GEAR + 1), 0);
	mem.Put<u8>(GearOf(0) + 0x108, 200);
	ExpectHead(Value(mem, RIDERS_HEADS), 0, 640, 640);
	mem.Put<u32>(RACE + 0xcb4, 5);
	EXPECT_EQ(Value(mem, RIDERS_HEADS), 0) << "no more than three";
}

TEST(GamePanels, SonicRidersLeavesHeadsOffTheMapAway)
{
	constexpr float across = 221 / (320 * 1.8111511f), up = 111 / (224 * 2.4148684f);
	const auto second = [](const auto& change) {
		GuestMemory mem = InRace();
		change(mem);
		EXPECT_NE(Value(mem, RIDERS_HEADS), 0);
		return Value(mem, RIDERS_HEADS + 1);
	};
	EXPECT_NE(second([](GuestMemory&) {}), 0);
	EXPECT_EQ(second([](GuestMemory& mem) { mem.Put<u8>(RacerOf(1) + 0x11a1, 0); }), 0) << "not there";
	EXPECT_EQ(second([](GuestMemory& mem) { mem.Put<u32>(GearOf(1) + 0xa4, 0x20); }), 0) << "the game leaves it away";
	EXPECT_EQ(second([](GuestMemory& mem) { mem.Put<u32>(RacerOf(1) + 0xd70, 0); }), 0) << "no gear";
	EXPECT_EQ(second([](GuestMemory& mem) { mem.Put<u32>(RacerOf(1), 0); }), 0) << "no racer";
	EXPECT_EQ(second([](GuestMemory& mem) { mem.Put<u32>(0xaf0e08, 0); }), 0) << "nobody";
	EXPECT_EQ(second([](GuestMemory& mem) { mem.Put<u32>(RACE + 0x77c, 1); }), 0) << "only one";
	EXPECT_EQ(second([](GuestMemory& mem) { Move(mem, 1, 0, 0, 10); }), 0) << "beside the eye";
	EXPECT_EQ(second([](GuestMemory& mem) { Move(mem, 1, -20 * up, 20 * across, 20); }), 0) << "behind it";
	EXPECT_EQ(second([](GuestMemory& mem) { Move(mem, 1, NAN, 0, 0); }), 0) << "nowhere";
	for (const float far : {-9.0f, 9.0f})
	{
		EXPECT_EQ(second([&](GuestMemory& mem) { Move(mem, 1, far, 0, 0); }), 0) << "above or below";
		EXPECT_EQ(second([&](GuestMemory& mem) { Move(mem, 1, 0, far, 0); }), 0) << "to the left or right";
	}
	// Twice as far from the eye, everything is half as far from the middle of the screen.
	GuestMemory mem = InRace();
	Move(mem, 1, 0, 0, -10);
	ExpectHead(Value(mem, RIDERS_HEADS + 1), 17, 640 - 1105, 640 + 555);
	// More than there are places for.
	mem.Put<u32>(RACE + 0x77c, 5000);
	EXPECT_EQ(mem.Read(GAME)[Valid], 1);
}

TEST(GamePanels, SonicRidersHasAPageOnlyInARace)
{
	const GuestMemory mem = InRace();
	const u32 player = RacerOf(0);
	ExpectRejected<u32>(mem, GAME, 0xaf0e00, 0, "no race");
	ExpectRejected<u32>(mem, GAME, 0xaf0e04, 0, "nobody in it");
	ExpectRejected<u32>(mem, GAME, 0xaf0e2c, 0, "no display");
	ExpectRejected<u32>(mem, GAME, player, 0x69cec4, "not a racer");
	ExpectRejected<u32>(mem, GAME, DISPLAY, 0x6a87f4, "not a display");
	ExpectRejected<u8>(mem, GAME, DISPLAY + 0x10, 3, "the pause menu");
	ExpectRejected<u8>(mem, GAME, DISPLAY + 0x10, 2, "a film");
	ExpectRejected<u8>(mem, GAME, DISPLAY + 0x116, 0, "it is clear");
	ExpectRejected<u32>(mem, GAME, DISPLAY + 0x110, 2, "a split screen");
	ExpectRejected<u8>(mem, GAME, player + 0x11a1, 0, "he is not there");
	ExpectRejected<u32>(mem, GAME, player + 0xda0, 0x10, "he is out of sight");
	ExpectRejected<u32>(mem, GAME, player + 0xd70, 0, "no gear");
	ExpectRejected<u32>(mem, GAME, player + 0xd78, 0, "no way");
	ExpectRejected<u32>(mem, GAME, player + 0x53c, 0, "no kind");
	ExpectRejected<u32>(mem, GAME, DISPLAY + 0xf8, 0, "no map");
	ExpectRejected<u32>(mem, GAME, DISPLAY + 0xfc, 0, "no clock");
}

TEST(GamePanels, SonicRidersLoadsTheMapOfEachCourse)
{
	GuestMemory mem = InRace();
	const s32 first = mem.Read(GAME)[Scene];
	EXPECT_GT(first, 0);
	mem.Put<u32>(RACE + 0x968, 2);
	EXPECT_NE(mem.Read(GAME)[Scene], first);
}

TEST(GamePanels, SonicRidersTakesItsDisplayOff)
{
	constexpr u32 PLACES = Bit(Item::Rank) | Bit(Item::Lap), SPEEDS = Bit(Item::Speed) | Bit(Item::Energy), RINGS = Bit(Item::Money) | Bit(Item::Weapon);
	const struct
	{
		u32 items, hides, shows, clock;
	} CASES[] = {{PLACES, 0x0202, SHOWN_IN_STORY, SPARE}, {SPEEDS, 0x0404, SHOWN_IN_STORY, SPARE}, {Bit(Item::Map), 0x0808, SHOWN_IN_STORY, SPARE},
		{RINGS, 0, 0x80001367, SPARE}, {Bit(Item::Clock), 0, SHOWN_IN_STORY, 0x01d80100}, {~0u, 0x0e0e, 0x80001367, 0x01d80100},
		{Bit(Item::Rank), 0, SHOWN_IN_STORY, SPARE}, {Bit(Item::Speed), 0, SHOWN_IN_STORY, SPARE}, {Bit(Item::Energy), 0, SHOWN_IN_STORY, SPARE}, {Bit(Item::Lap), 0, SHOWN_IN_STORY, SPARE}, {Bit(Item::Money), 0, SHOWN_IN_STORY, SPARE}};
	const GuestMemory good = InRace();
	ExpectTheReaderDoesNotNotice(GAME, good.Bytes());
	for (const auto& [items, hides, shows, clock] : CASES)
	{
		std::vector<u8> memory = good.Bytes();
		OwnDisplay display;
		EXPECT_EQ(display.Update(GAME, memory, items, false), memory != good.Bytes()) << items;
		EXPECT_EQ(WordAt(memory, DISPLAY + 0xe4), hides) << items;
		EXPECT_EQ(WordAt(memory, RACE + 0x960), shows) << items;
		EXPECT_EQ(WordAt(memory, CLOCK + 0x14), clock) << items;
		// It comes back by itself, and after the state is loaded.
		std::vector<u8> loaded = memory;
		display.Update(GAME, memory, 0, false);
		OwnDisplay later = AfterLoading();
		later.Update(GAME, loaded, 0, false);
		EXPECT_EQ(memory, good.Bytes()) << items;
		EXPECT_EQ(loaded, good.Bytes()) << items;
	}
}

TEST(GamePanels, SonicRidersLeavesOtherThingsAlone)
{
	const auto expect_untouched = [](u32 address, u32 value, u32 items, const char* why) {
		GuestMemory mem = InRace();
		mem.Put(address, value);
		std::vector<u8> memory = mem.Bytes();
		OwnDisplay display;
		EXPECT_FALSE(display.Update(GAME, memory, items, false)) << why;
		EXPECT_EQ(memory, mem.Bytes()) << why;
		OwnDisplay later = AfterLoading();
		EXPECT_FALSE(later.Update(GAME, memory, 0, false)) << why;
		EXPECT_EQ(memory, mem.Bytes()) << why;
	};
	expect_untouched(DISPLAY, 0, ~0u, "not a display");
	// The second player's bits, which the game sets itself there, are the marks with one screen.
	for (const u32 hides : {0u, 0x0202u, 0x0e0eu})
	{
		GuestMemory split = InRace();
		split.Put(DISPLAY + 0xe4, hides);
		split.Put<u32>(DISPLAY + 0x110, 2);
		std::vector<u8> memory = split.Bytes();
		OwnDisplay display, later = AfterLoading();
		for (const u32 items : {~0u, 0u})
		{
			EXPECT_FALSE(display.Update(GAME, memory, items, false)) << hides;
			EXPECT_FALSE(later.Update(GAME, memory, items, false)) << hides;
		}
		EXPECT_EQ(memory, split.Bytes()) << hides;
	}
	expect_untouched(DISPLAY + 0xe4, 2, Bit(Item::Rank) | Bit(Item::Lap), "the game hides it itself");
	expect_untouched(DISPLAY + 0xe4, 8, Bit(Item::Map), "the game hides it itself");
	expect_untouched(RACE + 0x960, 0x1070, Bit(Item::Money) | Bit(Item::Weapon), "survival");
	expect_untouched(CLOCK + 0x14, 0x01d80102, Bit(Item::Clock), "no such number");
	expect_untouched(CLOCK, 1, Bit(Item::Clock), "the clock is not ready");
	expect_untouched(DISPLAY + 0xfc, 0, Bit(Item::Clock), "no clock");
}

TEST(GamePanels, SonicRidersHidesAgainWhatTheGameHasPutBack)
{
	// The game clears its own byte when it sets up the display, and not the marks behind it.
	GuestMemory mem = InRace();
	mem.Put<u32>(DISPLAY + 0xe4, 0x0800);
	mem.Put<u32>(RACE + 0x960, 0x80001f7f);
	std::vector<u8> memory = mem.Bytes();
	OwnDisplay display;
	EXPECT_TRUE(display.Update(GAME, memory, ~0u, false));
	EXPECT_EQ(WordAt(memory, DISPLAY + 0xe4), 0x0e0eu);
	EXPECT_EQ(WordAt(memory, RACE + 0x960), 0x80001367u);
}

// ---- The pictures ----

namespace
{
	constexpr struct
	{
		const char* name;
		u32 at, size, checksum;
	} KEPT[] = {{"display", 0, 256, 0x62c45740}, {"heads", 1, 128, 0x214f7a19}, {"places", 3, 256, 0xeaca5424}, {"gear", 5, 256, 0x0da3a843}, {"names", 7, 256, 0xe3f196d3},
		{"names 2", 8, 256, 0x4712ed66}};
	constexpr u32 LIST = 0x1500000, COURSES = 0x1510000, FILES = 0x1600000, COURSE_FILE = 0x15f0000;

	u32 EntryOf(u32 list, u32 i) { return list + 8 + i * 0x50; }
	u32 FileOf(u32 i) { return FILES + i * 0x11000; }

	void PutEntry(GuestMemory& mem, u32 entry, u32 size, u32 data)
	{
		mem.Put(entry + 0xc, size << 16 | size);
		mem.Put<u32>(entry + 0x18, 0xdd30b183);
		mem.Put(entry + 0x30, data);
	}

	GuestMemory WithPictures()
	{
		GuestMemory mem = InRace();
		mem.Put(0xaf1c88, LIST);
		mem.Put(0xaf1c8c, COURSES);
		mem.Put<u32>(LIST, 11);
		mem.Put<u32>(COURSES, 2);
		for (const auto& [name, at, size, checksum] : KEPT)
		{
			// The checksum is of the pixels and then the colours, which are in front of them.
			std::vector<u8> all(size * size + 0x400, 0x80);
			ForceChecksum(all, checksum);
			PutEntry(mem, EntryOf(LIST, at), size, FileOf(at));
			std::copy(all.end() - 0x400, all.end(), mem.Bytes().begin() + FileOf(at));
			std::copy(all.begin(), all.end() - 0x400, mem.Bytes().begin() + FileOf(at) + 0x400);
		}
		PutEntry(mem, EntryOf(COURSES, 0), 128, COURSE_FILE);
		std::fill_n(mem.Bytes().begin() + COURSE_FILE, 0x4400, 0x55);
		return mem;
	}

	std::map<std::string, Picture> PicturesIn(const GuestMemory& mem)
	{
		GuestMemory copy = mem;
		std::vector<Snapshot> shots = TexturesInMemory(GAME, ~0u);
		CaptureMain(shots, copy.Bytes());
		Collector out;
		PublishTextures(shots, out.Sink());
		std::map<std::string, Picture> pictures;
		for (const Picture& picture : out.pictures)
			EXPECT_TRUE(pictures.emplace(picture.name, picture).second);
		return pictures;
	}
} // namespace

TEST(GamePanelArt, FindsThePicturesOfSonicRiders)
{
	const GuestMemory good = WithPictures();
	const std::map<std::string, Picture> pictures = PicturesIn(good);
	ASSERT_EQ(pictures.size(), std::size(KEPT) + 1);
	EXPECT_EQ(pictures.at("course").width, 128);
	EXPECT_EQ(PicturesIn(InRace()).size(), 0u);
	for (const auto& [name, at, size, checksum] : KEPT)
	{
		EXPECT_EQ(u32(pictures.at(name).width), size);
		EXPECT_EQ(u32(pictures.at(name).height), size);
		for (const u32 address : {FileOf(at) + 8, FileOf(at) + 0x500, EntryOf(LIST, at) + 0xc, EntryOf(LIST, at) + 0x1a})
		{
			GuestMemory mem = good;
			mem.Bytes()[address] ^= 0x40;
			const std::map<std::string, Picture> others = PicturesIn(mem);
			EXPECT_EQ(others.count(name), 0u) << name << std::hex << " " << address;
			EXPECT_EQ(others.size(), std::size(KEPT)) << name;
		}
	}
}

TEST(GamePanelArt, FindsTheMapOfEachCourseOfSonicRiders)
{
	const GuestMemory good = WithPictures();
	GuestMemory other = good;
	other.Bytes()[COURSE_FILE + 0x500] ^= 0x40;
	EXPECT_EQ(PicturesIn(other).count("course"), 1u) << "each course has another";
	const auto expect_none = [&](u32 address, u32 value, const char* why) {
		GuestMemory mem = good;
		mem.Put(address, value);
		EXPECT_EQ(PicturesIn(mem).count("course"), 0u) << why;
	};
	expect_none(0xaf1c8c, 0, "no list");
	expect_none(COURSES, 0, "nothing in it");
	expect_none(EntryOf(COURSES, 0) + 0xc, 0x400100, "another size");
	expect_none(EntryOf(COURSES, 0) + 0x18, 0xdd40b183, "other colours");
	expect_none(EntryOf(COURSES, 0) + 0x30, 0, "no pixels");
	GuestMemory end = good;
	end.Put(EntryOf(COURSES, 0) + 0x30, u32(end.Bytes().size()) - 0x4000);
	EXPECT_EQ(PicturesIn(end).count("course"), 0u) << "past the end";
}
