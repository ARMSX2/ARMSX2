// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::GuitarHero;
	constexpr u32 LABEL = 0x500000, BOARD = 0x510000, HUD = 0x520000, ROOT = 0x530000, DIGITS = 0x540000;

	GuestMemory Song()
	{
		GuestMemory m;
		m.Put(0x371fe8, PLAYER);
		m.Put(0x3acb30, LABEL);
		m.Put(LABEL + 8, 0x33ae18);
		m.Put(LABEL + 0x2c, 0xa180e1ec);
		m.Put(LABEL + 0x6c, BOARD);
		m.Put(LABEL + 0x190, 1.0f);
		m.Put(LABEL + 0x1bc, 480.0f);
		m.Put(LABEL + 0x240, DIGITS);
		m.Put(BOARD + 8, 0x33ab98);
		m.Put(BOARD + 12, 0x14000);
		m.Put(BOARD + 0x2c, 0xb8e1f6de);
		m.Put(BOARD + 0x6c, HUD);
		m.Put(HUD + 0x2c, 0x512d1fa6);
		m.Put(HUD + 0x6c, ROOT);
		m.Put(ROOT + 0x2c, 0x56a1eae3);
		m.Put(0x373168, 123456);
		std::memcpy(m.Bytes().data() + DIGITS, "123456", 7);
		m.Put(0x373180, 17);
		m.Put(0x373188, 2);
		return m;
	}
} // namespace

TEST(GamePanels, GuitarHeroCountsHalfLampsAndDoublesTheMultiplier)
{
	EXPECT_EQ(Identify("SLUS-21672", 0xA46E2D44), GAME);
	EXPECT_EQ(Identify("SLUS-21672", 0xA46E2D45), Game::None);
	auto m = Song();
	struct Example
	{
		s32 streak, factor, halves;
		bool star;
	};
	constexpr Example examples[] = {
		{0, 1, 0, false}, {9, 1, 9, false}, {10, 2, 10, false}, {11, 2, 1, false}, {17, 2, 7, false},
		{19, 4, 9, true}, {20, 3, 10, false}, {21, 3, 1, false}, {29, 6, 9, true}, {30, 4, 10, false},
		{32, 4, 10, false}, {56, 8, 10, true}, {8, 2, 8, true},
	};
	for (const auto& [streak, factor, halves, star] : examples)
	{
		SCOPED_TRACE(streak);
		m.Put(0x373180, streak);
		m.Put(0x373188, factor);
		const Frame f = m.Read(GAME);
		ASSERT_TRUE(f[Valid]);
		EXPECT_EQ(f[Score], 123456);
		EXPECT_EQ(f[Factor], factor);
		EXPECT_EQ(f[Progress], halves);
		EXPECT_EQ(f[Shown], star);
	}
	m.Put(0x373168, 0);
	m.Put(DIGITS, 0x30);
	ASSERT_TRUE(m.Read(GAME)[Valid]);
	EXPECT_EQ(m.Read(GAME)[Score], 0);
}

TEST(GamePanels, GuitarHeroRejectsPausedAndStaleScoreboards)
{
	const auto m = Song();
	for (const u32 slot : {0x371fe8u, 0x3acb30u, LABEL + 0x6c, BOARD + 0x6c, HUD + 0x6c, LABEL + 0x240})
	{
		for (const u32 bad : {0u, LABEL + 2, 0x1fffffcu})
			ExpectRejected(m, GAME, slot, bad, "missing object");
	}
	ExpectRejected(m, GAME, 0x371fec, PLAYER + 0x1000, "two players");
	ExpectRejected(m, GAME, 0x3acb3c, LABEL + 0x1000, "second score");
	for (const u32 slot : {LABEL + 8, LABEL + 0x2c, BOARD + 8, BOARD + 0x2c, HUD + 0x2c, ROOT + 0x2c})
		ExpectRejected(m, GAME, slot, 0, "reused object");
	for (const u32 obj : {LABEL, HUD, ROOT})
	{
		ExpectRejected(m, GAME, obj + 12, 0x34000, "paused");
		ExpectRejected(m, GAME, obj + 12, 0x414000, "hidden");
	}
	for (const float bad : {NOT_A_NUMBER, 0.0f, 1.1f})
		ExpectRejected(m, GAME, LABEL + 0x190, bad, "invalid alpha");
	for (const float bad : {NOT_A_NUMBER, -201.0f, 729.0f})
		ExpectRejected(m, GAME, LABEL + 0x1bc, bad, "off screen");
	ExpectRejected(m, GAME, DIGITS + 4, 0x373635, "extra digit");
	ExpectRejected(m, GAME, 0x373168, 123455, "old value");
	ExpectRejected(m, GAME, 0x373180, 10000, "too many notes");
	ExpectRejected(m, GAME, 0x373188, 3, "wrong multiplier");
	auto negative = Song();
	negative.Put(0x373168, -1);
	negative.Put(DIGITS, 0x312d);
	ExpectInvalid(negative, GAME, "initial score");
}

TEST(GamePanels, GuitarHeroMovesOnlyTheLeftBoardAndRestoresItsOwnBit)
{
	auto m = Song();
	ExpectTheReaderDoesNotNotice(GAME, m.Bytes());
	ExpectItemsComeBackWithout(GAME, m.Bytes(), 0x3acb30, 0);
	ExpectNothingIsWrittenTo(GAME, m.Bytes(), 0x3acb30, {BOARD + 0x2c});

	OwnDisplay display;
	const u32 items = Bit(Item::Score);
	EXPECT_FALSE(display.Update(GAME, m.Bytes(), Bit(Item::Rank), false));
	EXPECT_FALSE(display.Update(GAME, m.Bytes(), items, true));
	ASSERT_TRUE(display.Update(GAME, m.Bytes(), items, false));
	auto expected = Song();
	expected.Put(BOARD + 12, 0x414000);
	EXPECT_EQ(m.Bytes(), expected.Bytes());
	m.Put(BOARD + 12, 0x434000);
	EXPECT_TRUE(display.Update(GAME, m.Bytes(), 0, false));
	expected.Put(BOARD + 12, 0x34000);
	EXPECT_EQ(m.Bytes(), expected.Bytes());
	EXPECT_FALSE(display.Update(GAME, m.Bytes(), items, false));
	m.Put(BOARD + 12, 0x414000);
	EXPECT_FALSE(display.Update(GAME, m.Bytes(), items, false));
	EXPECT_FALSE(display.Update(GAME, m.Bytes(), 0, false));
	m.Put(BOARD + 12, 0x14000);
	m.Put(HUD + 12, 0x434000);
	EXPECT_FALSE(display.Update(GAME, m.Bytes(), items, false));
}

TEST(GamePanels, GuitarHeroChecksBothPlanesOfTheBoard)
{
	GuestMemory m;
	constexpr u32 pixels = 0x16056b0, palette = 0x1605250;
	m.Put(pixels, 1);
	m.Put(palette + 4, 0x80332211);
	ForceChecksum(std::span(m.Bytes()).subspan(pixels, 128 * 128), 0x4fad61e8);
	ForceChecksum(std::span(m.Bytes()).subspan(palette, 1024), 0xc68c71da);
	auto shots = TexturesInMemory(GAME, AllParts(GAME));
	Collector out;
	CaptureMain(shots, m.Bytes());
	EXPECT_NE(PublishTextures(shots, out.Sink()), 0u);
	ASSERT_EQ(out.pictures.size(), 1u);
	EXPECT_EQ(out.pictures[0].name, "board");
	EXPECT_EQ(out.pictures[0].pixels[0], 0xff112233u);
	for (const u32 address : {pixels, palette})
	{
		m.Bytes()[address] ^= 1;
		CaptureMain(shots, m.Bytes());
		EXPECT_EQ(PublishTextures(shots, out.Sink()), 0u);
		m.Bytes()[address] ^= 1;
	}
}
