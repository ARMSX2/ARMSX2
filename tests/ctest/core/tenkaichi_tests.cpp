// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

using namespace GamePanelTest;

namespace
{
	constexpr u32 DISPLAY = 0x1800000, BARS = DISPLAY + 0x80, ROOT = BARS + 0xb60;
	constexpr u32 HUD = 0x2feb3c, PAUSE = 0x3337b8, DRAW = 0x21cc08;

	GuestMemory Fight(u32 hud = HUD, u32 draw = DRAW)
	{
		GuestMemory m;
		m.Put(hud, DISPLAY);
		m.Put(hud + 12, BARS);
		m.Put(DISPLAY, ROOT);
		m.Put(DISPLAY + 0x30, 0x1fu);
		m.Put(BARS + 8, ROOT);
		m.Put(ROOT + 0x30, draw);
		m.Put(ROOT + 0x68, draw + 0x80);
		m.Put(ROOT + 0x58, 6);
		m.Put(ROOT + 0x6c, draw + 0x29d0);
		m.Put(ROOT + 0xa4, draw + 0x2720);
		m.Put(ROOT + 0xdc, draw + 0x2478);
		m.Put(ROOT + 0x114, draw + 0x29d0);
		m.Put(ROOT + 0x1f4, draw + 0x2798);
		m.Put(ROOT + 0x29c, draw + 0x2878);
		m.Put(BARS + 0x28, 34000);
		m.Put(BARS + 0x2c, 49000);
		m.Put(BARS + 0x30, 27000);
		m.Put(BARS + 0x34, 49000);
		m.Put(BARS + 0x70, 210000);
		m.Put(BARS + 0x74, 362000);
		m.Put(BARS + 0x78, 50100);
		m.Put(BARS + 0x7c, 100000);
		m.Put(BARS + 0x1f0, 0x900000);
		m.Put(BARS + 0x1f4, 0xa00000);
		m.Put(0x90000c, 12);
		m.Put(0xa0000c, 148);
		return m;
	}
} // namespace

TEST(GamePanels, TenkaichiUsesTheCurrentHealthAndKeepsTheDamageTrail)
{
	const auto m = Fight();
	const auto f = m.Read(Game::Tenkaichi3);
	ASSERT_TRUE(f[Valid]);
	EXPECT_EQ(f[Health], 27000);
	EXPECT_EQ(f[FoeHealth], 49000);
	EXPECT_EQ(f[Points], 34000);
	EXPECT_EQ(f[Points + 1], 49000);
	EXPECT_EQ(f[Points + 2], 50100);
	EXPECT_EQ(f[Points + 3], 100000);
	EXPECT_EQ(f[Points + 4], 210000);
	EXPECT_EQ(f[Points + 5], 362000);
	EXPECT_EQ(f[Scene], 12 | (148 << 8));
}

TEST(GamePanels, TenkaichiEditionsUseTheirOwnDisplay)
{
	EXPECT_EQ(Identify("SLUS-21678", 0x428113C2), Game::Tenkaichi3);
	EXPECT_EQ(Identify("SLPS-25815", 0xF28D21F1), Game::SparkingMeteor);
	EXPECT_EQ(Identify("SLES-54945", 0xA422BB13), Game::Tenkaichi3Europe);
	EXPECT_EQ(Identify("SLUS-21678", 0xA422BB13), Game::None);
	const auto jp = Fight(HUD, 0x21ca78);
	EXPECT_TRUE(jp.Read(Game::SparkingMeteor)[Valid]);
	ExpectInvalid(jp, Game::Tenkaichi3, "Japanese drawing routine");
	const auto eu = Fight(0x2fffbc, 0x21d158);
	EXPECT_TRUE(eu.Read(Game::Tenkaichi3Europe)[Valid]);
	ExpectRejected(eu, Game::Tenkaichi3Europe, 0x3305f8, 0x4100, "paused");
}

TEST(GamePanels, TenkaichiRejectsHiddenOrStaleGauges)
{
	const auto m = Fight();
	const auto game = Game::Tenkaichi3;
	ExpectRejected(m, game, PAUSE, 0x100, "paused");
	ExpectRejected(m, game, DISPLAY + 0x30, 0x1e, "film");
	ExpectRejected(m, game, DISPLAY, ROOT + 0x38, "other display");
	ExpectRejected(m, game, BARS + 8, 0x1fffffc, "stale root");
	ExpectRejected(m, game, BARS + 0x34, -1, "negative health");
	ExpectRejected(m, game, BARS + 0x78, 100001, "ki over five bars");
	ExpectRejected(m, game, BARS + 0x74, -1, "negative stock");
	ExpectRejected(m, game, BARS + 0x28, -1, "trail");
	ExpectRejected(m, game, BARS + 0x1f4, 3, "stale fighter");
	ExpectRejected(m, game, 0xa0000c, 256, "face");
	ExpectRejected(m, game, HUD, 0, "missing manager");
	ExpectRejected(m, game, HUD + 12, 0, "missing bars");
	ExpectRejected(m, game, ROOT + 0x68, DRAW, "different frame");
}

TEST(GamePanels, TenkaichiMovesOnlyTheTwoFighterDisplays)
{
	auto m = Fight();
	const auto game = Game::Tenkaichi3;
	ExpectTheReaderDoesNotNotice(game, m.Bytes());
	ExpectItemsComeBackWithout(game, m.Bytes(), HUD, 0);
	const auto original = m.Bytes();
	OwnDisplay display;
	const u32 items = Bit(Item::Health) | Bit(Item::Energy) | Bit(Item::Magic);
	EXPECT_FALSE(display.Update(game, m.Bytes(), Bit(Item::Health), false));
	ASSERT_TRUE(display.Update(game, m.Bytes(), items, false));
	auto hidden = Fight();
	hidden.Put(ROOT + 0x58, 0);
	for (u32 offset : {0x70, 0xa8, 0xe0, 0x1c0, 0x268})
		hidden.Put(ROOT + offset, 1);
	EXPECT_EQ(m.Bytes(), hidden.Bytes());
	EXPECT_TRUE(AfterLoading().Update(game, hidden.Bytes(), 0, false));
	EXPECT_EQ(hidden.Bytes(), original);
	m.Put(BARS + 0xec, 5000);
	EXPECT_TRUE(display.Update(game, m.Bytes(), items, false));
	m.Put(BARS + 0xec, 0);
	EXPECT_EQ(m.Bytes(), original);
	m.Put(ROOT + 0x114, 0);
	EXPECT_FALSE(display.Update(game, m.Bytes(), items, false));
	m.Put(ROOT + 0x114, DRAW + 0x29d0);
	m.Put(ROOT + 0x6c, 0);
	EXPECT_FALSE(display.Update(game, m.Bytes(), items, false));
}

TEST(GamePanels, TenkaichiReadsPortraitsEvenWhileTheGameIsNotDrawingThem)
{
	auto m = Fight();
	constexpr u32 FACE = 0xb00000;
	m.Put(0x900050, FACE);
	m.Put(FACE, 2);
	m.Put(FACE + 0x10, FACE + 0x20);
	m.Put(FACE + 0x58, FACE + 0xa0);
	m.Put(FACE + 0x5c, FACE + 0x1120);
	m.Put(FACE + 0xd0, 32);
	m.Put(FACE + 0xd4, 32);
	m.Put(FACE + 0x1150, 16);
	m.Put(FACE + 0x1154, 16);
	m.Put(FACE + 0x1180, 0x80773311);
	auto shots = TexturesInMemory(Game::Tenkaichi3, ~DISC_PART);
	ASSERT_EQ(shots.size(), 2u);
	CaptureMain(shots, m.Bytes());
	Collector out;
	PublishTextures(shots, out.Sink());
	ASSERT_EQ(out.pictures.size(), 1u);
	const auto& image = out.pictures.front();
	EXPECT_EQ(image.name, "left");
	ASSERT_EQ(image.pixels.size(), 64u * 64);
	EXPECT_EQ(image.pixels.front(), 0xff113377u);
	m.Put(FACE + 0x1154, 32);
	CaptureMain(shots, m.Bytes());
	EXPECT_EQ(PublishTextures(shots, out.Sink()), 0u);
}
