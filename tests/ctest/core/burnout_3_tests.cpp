// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Burnout 3's panel.

#include "GamePanels/GamePanels.h"
#include "GamePanelTestSupport.h"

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
