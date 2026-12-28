// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

using namespace GamePanelTest;

namespace
{
	constexpr auto GAME = Game::KungFuPanda;
	constexpr u32 HUD = 0x1200000, MESH = 0x1210000, NAMES = 0x1220000, NODE = 0x1230000;
	constexpr u32 FACE = NODE, RIM = NODE + 0x200, LIFE = NODE + 0x400, CHI = NODE + 0x600, BOSS = NODE + 0xa00;
	constexpr u32 ACTOR = 0xb00000, HANDLE = 0xa40000, PORTRAIT = 0x1260000, LOADING = 0x1020000;
	constexpr u32 SKIP_FACE = 0x37038c, SKIP_COINS = 0x37006c;
	constexpr u32 RING = Bit(Item::Health) | Bit(Item::Energy);

	GuestMemory Playing()
	{
		GuestMemory m;
		m.Put(0x785c38, 2);
		m.Put(0x785c50, HUD);
		m.Put(0x785c5c, LOADING);
		m.Put(LOADING + 0xf8, 0x900);
		m.Put(HUD + 0xac, ACTOR);
		m.Put(HUD + 0xb0, HANDLE);
		m.Put(HUD + 0xb4, ACTOR);
		m.Put(HUD + 0xb8, HANDLE);
		m.Put(HANDLE, 3);
		m.Put(HANDLE + 4, ACTOR);
		m.Put(HANDLE + 8, 0x64bff8);

		m.Put(HUD + 0xc4, PORTRAIT);
		m.Put(HUD + 0xd0, 0x354e9725);
		m.Put(PORTRAIT + 8, HUD + 0xc4);
		m.Put(PORTRAIT + 12, 0x354e9725);
		m.Put(PORTRAIT + 16, 0xf3aac72d);
		constexpr u32 offsets[] = {0x8c, 0x90, 0x94, 0x98, 0x110, 0x134};
		constexpr u32 ids[] = {0x1a7bc015, 0x09e474df, 0x6cb2ebbf, 0x03d8d17b, 0x355dfe3b, 0x1ab76895};
		m.Put(HUD + 0x80, FACE);
		m.Put(HUD + 0x84, HUD + 0x80);
		for (u32 i = 0; i < std::size(offsets); i++)
		{
			const u32 node = NODE + 0x200 * i, mesh = MESH + 0x100 * i;
			m.Put(HUD + offsets[i], mesh);
			m.Put(mesh, NAMES + 4 * i);
			m.Put(NAMES + 4 * i, ids[i]);
			m.Put(node, HUD + 0x80);
			m.Put(node + 4, i + 1 < std::size(offsets) ? node + 0x200 : HUD + 0x80);
			m.Put(node + 8, (i ? node - 0x200 : HUD + 0x80) | 2);
			m.Put(node + 0x10, mesh);
			m.Put(node + 0x114, 0x34567801);
		}
		m.Put(HUD + 0xa0, MESH + 0x200);
		m.Put(HUD + 0xa8, MESH + 0x300);
		m.Put(LIFE + 0xc4, 31.0f);
		m.Put(CHI + 0xc4, 100.0f);
		m.Put(BOSS + 0xc4, 66.0f);
		m.Put(HUD + 0x11c, 1);
		m.Put(HUD + 0x120, 20);
		m.Put(0x6a6b20, 20);
		m.Put(SKIP_FACE, 0x1057006f);
		m.Put(SKIP_COINS, 0x10400022);
		return m;
	}
} // namespace

TEST(GamePanels, KungFuPandaReadsThePlayerAndOnlyShowsCoinsDuringTheirAnimation)
{
	EXPECT_EQ(Identify("SLUS-21757", 0x436d2c83), GAME);
	EXPECT_EQ(Identify("SLUS-21757", 0x436d2c82), Game::None);
	auto m = Playing();
	const auto f = m.Read(GAME);
	ASSERT_TRUE(f[Valid]);
	EXPECT_EQ(f[Health], 31);
	EXPECT_EQ(f[Energy], 100);
	EXPECT_EQ(f[Money], 20);
	EXPECT_EQ(static_cast<u32>(f[Scene]), 0xf3aac72du);
	m.Put(HUD + 0x11c, 0);
	m.Put(LIFE + 0xc4, 100.0f);
	m.Put(CHI + 0xc4, 0.0f);
	m.Put(PORTRAIT + 16, 0xc2065931);
	const auto next = m.Read(GAME);
	ASSERT_TRUE(next[Valid]);
	EXPECT_EQ(next[Health], 100);
	EXPECT_EQ(next[Energy], 0);
	EXPECT_EQ(next[Money], -1);
	EXPECT_EQ(static_cast<u32>(next[Scene]), 0xc2065931u);
}

TEST(GamePanels, KungFuPandaRejectsStalePlayersMenusAndBrokenTrees)
{
	const auto m = Playing();
	for (u32 address : {0x6998a4u, 0x694e00u, 0x694edcu, 0x6b946cu})
		ExpectRejected(m, GAME, address, 1, "display bypassed");
	ExpectRejected(m, GAME, 0x785c38, 3, "journal");
	ExpectRejected(m, GAME, LOADING + 0xf8, 0x100, "loading");
	ExpectRejected(m, GAME, HUD + 0xd0, 0, "no portrait");
	ExpectRejected(m, GAME, PORTRAIT + 16, 0, "no portrait texture");
	ExpectRejected(m, GAME, HUD + 0x11c, 2, "bad flag");
	ExpectRejected(m, GAME, 0x6a6b20, 21, "old count");
	ExpectRejected(m, GAME, HANDLE, 0x10000, "released actor");
	ExpectRejected(m, GAME, HANDLE + 8, 0, "other type");
	ExpectRejected(m, GAME, NAMES + 8, 0, "wrong mesh");
	ExpectRejected(m, GAME, RIM + 4, RIM, "cycle");
	ExpectRejected(m, GAME, CHI + 8, FACE, "wrong parent");
	for (u32 node : {LIFE, CHI})
		for (float value : {-1.f, 101.f, 0.5f, NOT_A_NUMBER})
			ExpectRejected(m, GAME, node + 0xc4, value, "invalid display frame");
	for (u32 address : {0x785c50u, HUD + 0x80, HUD + 0x84, HUD + 0x8c, HUD + 0x90, HUD + 0x94, HUD + 0x98,
			 HUD + 0xa0, HUD + 0xa8, HUD + 0xac, HUD + 0xb0, HUD + 0xb4, HUD + 0xb8, HUD + 0xc4, HANDLE + 4,
			 MESH, MESH + 0x100, MESH + 0x200, MESH + 0x300, FACE + 4, RIM + 4, LIFE + 4})
		for (u32 bad : {0u, NODE + 2, 0x1fffffcu})
			ExpectRejected(m, GAME, address, bad, "bad pointer");
}

TEST(GamePanels, KungFuPandaLeavesTheBossBarAndOtherMeshesAlone)
{
	auto m = Playing();
	ExpectTheReaderDoesNotNotice(GAME, m.Bytes());
	ExpectItemsComeBackWithout(GAME, m.Bytes(), 0x785c50, 0);
	OwnDisplay display;
	EXPECT_FALSE(display.Update(GAME, m.Bytes(), Bit(Item::Health), false));
	EXPECT_FALSE(display.Update(GAME, m.Bytes(), RING, true));
	ASSERT_TRUE(display.Update(GAME, m.Bytes(), RING, false));
	auto expected = Playing();
	expected.Put(SKIP_FACE, 0x1000006f);
	for (u32 node : {RIM, LIFE, CHI})
		expected.Put<u8>(node + 0x114, 0);
	EXPECT_EQ(m.Bytes(), expected.Bytes());
	ASSERT_TRUE(display.Update(GAME, m.Bytes(), RING | Bit(Item::Money), false));
	expected.Put(SKIP_COINS, 0x10000022);
	EXPECT_EQ(m.Bytes(), expected.Bytes());
	EXPECT_TRUE(AfterLoading().Update(GAME, m.Bytes(), 0, false));
	EXPECT_EQ(m.Bytes(), Playing().Bytes());
}

TEST(GamePanels, KungFuPandaDoesNotWriteToAChangedDisplay)
{
	for (u32 address : {SKIP_FACE, SKIP_COINS, NAMES + 4, NAMES + 16, LIFE + 0x114, HUD + 0xd0})
	{
		auto m = Playing();
		m.Put(address, 2);
		const auto before = m.Bytes();
		EXPECT_FALSE(OwnDisplay().Update(GAME, m.Bytes(), ~0u, false));
		EXPECT_EQ(m.Bytes(), before);
	}
	auto m = Playing();
	OwnDisplay display;
	ASSERT_TRUE(display.Update(GAME, m.Bytes(), RING, false));
	m.Put(0x785c50, 0);
	m.Put(LIFE + 0x10, 0);
	const auto expected = m.Bytes()[LIFE + 0x114];
	EXPECT_TRUE(display.Update(GAME, m.Bytes(), 0, false));
	EXPECT_EQ(m.Bytes()[LIFE + 0x114], expected);
	EXPECT_EQ(m.Bytes()[CHI + 0x114], 1);
}

TEST(GamePanels, KungFuPandaFindsTheSelectedPortraitEvenWithItsDrawOff)
{
	auto m = Playing();
	constexpr u32 LIST = 0x1030000, ENTRY = LIST + 0x100, IMAGE = LIST + 0x1000, NAME = LIST + 0x2000;
	constexpr u32 PALETTE = 0x1090000, PIXELS = PALETTE + 0x460, KEY = 0x12345679;
	m.Put(PORTRAIT + 16, KEY);
	m.Put(0x62b4a8, LIST);
	m.Put(0x62b4ac, 3);
	m.Put(LIST + 4, ENTRY);
	m.Put(ENTRY, IMAGE);
	m.Put(IMAGE + 0x7c, NAME);
	m.Put(NAME, KEY);
	m.Put(IMAGE + 0x50, 0x57fcf0);
	m.Put(IMAGE + 0x54, 0x00800707);
	m.Put(IMAGE + 0x58, 128);
	m.Put(IMAGE + 0xa0, PALETTE);
	m.Put(IMAGE + 0xb4, PIXELS);
	m.Put(PALETTE, 0x60000045);
	m.Put(PIXELS, 0x6000018a);
	m.Put(PALETTE + 0x60, 0x80773311);
	m.Put(PALETTE + 0x64, 0x80112233);
	m.Put(PIXELS + 0x60, 0x01010101);
	OwnDisplay display;
	ASSERT_TRUE(display.Update(GAME, m.Bytes(), RING, false));
	auto shots = TexturesInMemory(GAME, ~DISC_PART);
	ASSERT_EQ(shots.size(), 3u);
	CaptureMain(shots, m.Bytes());
	Collector out;
	PublishTextures(shots, out.Sink());
	ASSERT_EQ(out.pictures.size(), 1u);
	const auto& image = out.pictures.front();
	EXPECT_EQ(image.name, "face");
	ASSERT_EQ(image.pixels.size(), 128u * 128);
	EXPECT_EQ(image.pixels.front(), 0xff332211u);
	EXPECT_EQ(image.pixels.back(), 0xff113377u);
	m.Put(NAME, KEY + 2);
	CaptureMain(shots, m.Bytes());
	EXPECT_FALSE(shots[0].captured);
	m.Put(NAME, KEY);
	m.Put(IMAGE + 0xb4, 0x1fffff0);
	CaptureMain(shots, m.Bytes());
	EXPECT_FALSE(shots[0].captured);
}
