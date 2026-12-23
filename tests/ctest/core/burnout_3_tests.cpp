// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Burnout 3's panel.

#include "GamePanels/GamePanels.h"
#include "GamePanelTestSupport.h"

#include <tuple>

using namespace GamePanelTest;

namespace
{
	constexpr u32 RACER = 0x64d3b0;

	// Heading along +X, two rivals.
	GuestMemory Burnout3Racing()
	{
		GuestMemory mem;
		mem.Put<u32>(0x64d380, 6);
		mem.Put<u32>(0x64d384, 3);
		mem.Put<u32>(0x64d388, RACER);
		mem.Put(RACER + 0x20, 1.0f);
		mem.Put(RACER + 0x28, 0.0f);
		mem.Put(RACER + 0x30, 100.0f);
		mem.Put(RACER + 0x38, 200.0f);
		mem.Put(RACER + 0x54, 61.25f);
		mem.Put(0x57bbac, 60.0f);
		const u32 first = 0x652350, second = 0x652350 + 0x2460;
		mem.Put<u32>(0x64d38c, first);
		mem.Put(first + 0x30, 150.0f);
		mem.Put(first + 0x38, 200.0f);
		mem.Put<u32>(0x64d390, second);
		mem.Put(second + 0x30, 100.0f);
		mem.Put(second + 0x38, 230.0f);
		return mem;
	}
} // namespace

TEST(GamePanels, Burnout3TurnsRivalsToThePlayersHeading)
{
	const Frame f = Burnout3Racing().Read(Game::Burnout3);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Speed], 6125);
	ASSERT_EQ(f[Nearby], 2);
	// 50 m ahead is up the screen; 30 m along +z is to the right when driving along +x.
	EXPECT_EQ(PointX(f[Points]), 0);
	EXPECT_EQ(PointY(f[Points]), -500);
	EXPECT_EQ(PointX(f[Points + 1]), 300);
	EXPECT_EQ(PointY(f[Points + 1]), 0);
}

TEST(GamePanels, Burnout3SkipsCarsItCannotTrust)
{
	GuestMemory mem = Burnout3Racing();
	mem.Put<u32>(0x64d38c, 0x652354); // not where the first rival is kept
	mem.Put(0x652350 + 0x2460 + 0x30, 5000.0f); // too far to place
	const Frame f = mem.Read(Game::Burnout3);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Nearby], 0);
}

TEST(GamePanels, Burnout3Rejects)
{
	const GuestMemory good = Burnout3Racing();
	ASSERT_EQ(good.Read(Game::Burnout3)[Valid], 1);
	const Game game = Game::Burnout3;
	ExpectRejected<u32>(good, game, 0x64d388, RACER + 0x10, "another player object");
	ExpectRejected<u32>(good, game, 0x64d384, 0, "no cars");
	ExpectRejected<u32>(good, game, 0x64d384, 7, "too many cars");
	ExpectRejected<u32>(good, game, 0x64d380, 2, "more cars than slots");
	ExpectRejected(good, game, RACER + 0x20, 0.1f, "no heading");
	ExpectRejected(good, game, RACER + 0x20, 1.5f, "heading too long");
	ExpectRejected(good, game, RACER + 0x30, 100000.0f, "off the map");
	ExpectRejected(good, game, RACER + 0x54, 250.0f, "impossible speed");
	ExpectRejected(good, game, RACER + 0x54, NOT_A_NUMBER, "speed is not a number");
	ExpectRejected(good, game, 0x57bbac, 50.0f, "speed differs from the game's gauge");
}

namespace
{
	constexpr u32 SPEEDOMETER = 0x66ae10, GROUPS = 0x006672d0, GROUP = GROUPS + 2 * 16, FADE = 0x6683ec;

	GuestMemory Burnout3WithASpeedometer()
	{
		GuestMemory mem = Burnout3Racing();
		mem.Put<u32>(SPEEDOMETER, 0x4ddea0);
		mem.Put<u32>(SPEEDOMETER + 4, 0x66a3d0);
		mem.Put<s16>(SPEEDOMETER + 0x10, 2);
		mem.Put<s16>(SPEEDOMETER + 0x12, 1);
		mem.Put<u32>(0x66a410, GROUPS);
		mem.Put<u32>(GROUP, 0x01234400); // other bits of the word
		mem.Put<u32>(GROUP + 4, 0x66a3fc);
		mem.Put(FADE, 1.0f);
		return mem;
	}
} // namespace

TEST(GamePanels, Burnout3sSpeedometerLeavesTheScreen)
{
	const GuestMemory good = Burnout3WithASpeedometer();
	ExpectTheReaderDoesNotNotice(Game::Burnout3, good.Bytes());
	GuestMemory mem = good, expected = good;
	expected.Put<u32>(GROUP, 0x01234501);
	OwnDisplay display;
	EXPECT_FALSE(display.Update(Game::Burnout3, mem.Bytes(), ~Bit(Item::Speed), false));
	EXPECT_TRUE(display.Update(Game::Burnout3, mem.Bytes(), Bit(Item::Speed), false));
	EXPECT_EQ(mem.Bytes(), expected.Bytes());

	// The game may turn its own bit at the end of a fade.
	mem.Put<u32>(GROUP, 0x01234500);
	EXPECT_TRUE(display.Update(Game::Burnout3, mem.Bytes(), Bit(Item::Speed), false));
	EXPECT_EQ(mem.Bytes(), expected.Bytes());

	// A state that was saved without it says so by itself.
	EXPECT_TRUE(AfterLoading().Update(Game::Burnout3, mem.Bytes(), 0, false));
	EXPECT_EQ(mem.Bytes(), good.Bytes());
}

TEST(GamePanels, Burnout3KeepsItsSpeedometerHiddenWhenItWantsTo)
{
	// Before the start and after the finish.
	GuestMemory gone = Burnout3WithASpeedometer();
	gone.Put(FADE, 0.0f);
	gone.Put<u32>(GROUP, 0x01234401);
	GuestMemory mem = gone;
	OwnDisplay display;
	EXPECT_FALSE(display.Update(Game::Burnout3, mem.Bytes(), Bit(Item::Speed), false));
	EXPECT_FALSE(display.Update(Game::Burnout3, mem.Bytes(), 0, false));

	// It has to be so as well when the panel had it off before.
	mem = Burnout3WithASpeedometer();
	EXPECT_TRUE(display.Update(Game::Burnout3, mem.Bytes(), Bit(Item::Speed), false));
	mem.Put(FADE, 0.0f);
	EXPECT_TRUE(display.Update(Game::Burnout3, mem.Bytes(), Bit(Item::Speed), false));
	EXPECT_EQ(mem.Bytes(), gone.Bytes());
	EXPECT_FALSE(display.Update(Game::Burnout3, mem.Bytes(), 0, false));
}

TEST(GamePanels, Burnout3sSpeedometerComesBackWithoutItsList)
{
	const std::vector<u8> memory = Burnout3WithASpeedometer().Bytes();
	ExpectItemsComeBackWithout(Game::Burnout3, memory, SPEEDOMETER, 0);
	ExpectNothingIsWrittenTo(Game::Burnout3, memory, SPEEDOMETER, {GROUP + 4});
}

TEST(GamePanels, Burnout3sDisplayIsLeftAloneWhenItLooksDifferent)
{
	const std::tuple<u32, u32> wrong[] = {{SPEEDOMETER, 0}, {SPEEDOMETER + 4, 0x66a3d4}, {SPEEDOMETER + 0x10, 2},
		{SPEEDOMETER + 0x10, 0x00010003}, {SPEEDOMETER + 0x10, 0x0001ffff}, {0x66a410, 0}, {0x66a410, 0xfffffff0}, {0x66a410, GROUPS + 4},
		{GROUP + 4, 0}};
	for (const auto& [address, value] : wrong)
	{
		GuestMemory mem = Burnout3WithASpeedometer();
		mem.Put(address, value);
		const std::vector<u8> before = mem.Bytes();
		EXPECT_FALSE(OwnDisplay().Update(Game::Burnout3, mem.Bytes(), Bit(Item::Speed), false)) << std::hex << address << " " << value;
		EXPECT_EQ(mem.Bytes(), before);
	}
}
