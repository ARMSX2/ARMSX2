// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::Budokai3;
	constexpr u32 HUD = 0x58abe0, BATTLE = 0x510000, DRAW = 0x810000;
	constexpr u32 RIGHT = HUD + 0x650, LEFT = RIGHT + 0x190;
	constexpr u32 BANK = 0x900000, ICONS = 0xa00000, STATUS = 0xb00000;

	GuestMemory Duel()
	{
		GuestMemory m;
		m.Put(0x46fdfc, HUD);
		m.Put(0x470570, BATTLE);
		m.Put(BATTLE + 0x88d8, 2);
		m.Put(0x470680, 0x80000003u);
		m.Put(0x470684, 0x80000009u);
		m.Put(HUD + 0xee8, DRAW);
		m.Put(DRAW + 0x1c, 0x21b810);
		m.Put<u16>(HUD + 0xca0, 1);
		m.Put(HUD + 0xe84, ICONS);
		for (u32 side = 0; side < 2; side++)
		{
			const u32 icon = STATUS + 0x100 * side;
			m.Put(0x58c1cc + 0x64 * side, icon);
			m.Put(icon + 4, 1);
			m.Put(icon + 0x10, ICONS);
			m.Put(icon + 0x18, 22);
			m.Put(icon + 0x50, 1.f);
			m.Put(icon + 0x54, 0.5f);
			m.Put(icon + 0x58, 0.25f);
			m.Put(icon + 0x5c, side ? 1.f : 0.5f);
			m.Put(0x58c188 + 0x64 * side, icon + 0x60);
			m.Put(icon + 0x64, 1);
			m.Put(icon + 0x78, side ? 3 : 5);
		}
		m.Put(0x58c040, 1);
		m.Put(LEFT, 12);
		m.Put(LEFT + 4, 4800);
		m.Put(LEFT + 8, 3125);
		m.Put(LEFT + 0x10, 4280);
		m.Put(LEFT + 0x14, 5000);
		m.Put(LEFT + 0x114, 3100);
		m.Put(LEFT + 0x118, 164);
		m.Put(RIGHT, 23);
		m.Put(RIGHT + 4, 3000);
		m.Put(RIGHT + 8, 2850);
		m.Put(RIGHT + 0x10, 500);
		m.Put(RIGHT + 0x14, 3000);
		m.Put(RIGHT + 0x114, 2850);
		m.Put(RIGHT + 0x118, -7);
		return m;
	}
} // namespace

TEST(GamePanels, BudokaiMovesTheCompleteDisplayAndRestoresItWhenTheBattleEnds)
{
	auto m = Duel();
	m.Put(0x23d6ec, 0x10200018);
	m.Put(0x23d7e4, 0x10400004);
	m.Put(0x23d8a0, 0x10400009);
	m.Put(0x23c914, 0x10400022);
	m.Put(0x23d8ec, 0x0c08b1ac);
	const auto original = m;
	constexpr u32 both = Bit(Item::Health) | Bit(Item::Energy);
	OwnDisplay display;
	EXPECT_FALSE(display.Update(GAME, m.Bytes(), Bit(Item::Health), false));
	ASSERT_TRUE(display.Update(GAME, m.Bytes(), both, false));
	auto hidden = m;
	EXPECT_TRUE(AfterLoading().Update(GAME, hidden.Bytes(), 0, false));
	EXPECT_EQ(hidden.Bytes(), original.Bytes());
	m.Put(0x470680, 0x80000002u);
	EXPECT_TRUE(display.Update(GAME, m.Bytes(), both, false));
	m.Put(0x470680, 0x80000003u);
	EXPECT_EQ(m.Bytes(), original.Bytes());
	m.Put(0x23d8a0, 1);
	EXPECT_FALSE(display.Update(GAME, m.Bytes(), both, false));
}

TEST(GamePanels, BudokaiDrawsTheTwoFightersInScreenOrder)
{
	EXPECT_EQ(Identify("SLUS-20998", 0x2a4b60eb), GAME);
	EXPECT_EQ(Identify("SLUS-20998", 0x2a4b60ea), Game::None);
	auto m = Duel();
	const auto f = m.Read(GAME);
	ASSERT_TRUE(f[Valid]);
	EXPECT_EQ(f[Health], 3100);
	EXPECT_EQ(f[Capacity], 4800);
	EXPECT_EQ(f[FoeHealth], 2850);
	EXPECT_EQ(f[FoeCapacity], 3000);
	EXPECT_EQ(f[Points], 164);
	EXPECT_EQ(f[Points + 1], 0);
	EXPECT_EQ(f[Points + 2], 4280);
	EXPECT_EQ(f[Points + 3], 500);
	EXPECT_EQ(f[Points + 4], 5);
	EXPECT_EQ(f[Points + 5], 3);
	EXPECT_EQ(static_cast<u32>(f[Points + 6]), 0x80ff8040u);
	EXPECT_EQ(static_cast<u32>(f[Points + 7]), 0xffff8040u);
	EXPECT_EQ(f[Points + 8], 5);
	EXPECT_EQ(f[Points + 9], 3);
	EXPECT_EQ(f[Scene], 12 | (1 << 8) | (23 << 16));
	m.Put<u16>(HUD + 0xca0, 0x100);
	m.Put(LEFT + 0x114, 0);
	m.Put(RIGHT + 0x10, 7000);
	const auto swapped = m.Read(GAME);
	ASSERT_TRUE(swapped[Valid]);
	EXPECT_EQ(swapped[Health], 2850);
	EXPECT_EQ(swapped[FoeHealth], 0);
	EXPECT_EQ(swapped[Points + 2], 7000);
}

TEST(GamePanels, BudokaiRejectsHiddenOrUnrelatedDisplays)
{
	const auto m = Duel();
	ExpectRejected(m, GAME, 0x46fdfc, 0, "no gauges");
	ExpectRejected(m, GAME, 0x470570, 0, "no battle");
	ExpectRejected(m, GAME, BATTLE + 0x88d8, 1, "one player record");
	ExpectRejected(m, GAME, BATTLE + 0x8975, 1, "drawing suspended");
	ExpectRejected(m, GAME, HUD + 0xee8, 0, "draw task removed");
	ExpectRejected(m, GAME, DRAW + 0x1c, 0x21b7a0, "demo task");
	ExpectRejected(m, GAME, 0x470680, 3, "display off");
	ExpectRejected(m, GAME, 0x470684, 9, "scene off");
	ExpectRejected(m, GAME, 0x470680, 0x80000002u, "gauges disabled");
	ExpectRejected(m, GAME, 0x470684, 0x80000008u, "gauges masked");
	ExpectRejected(m, GAME, HUD + 0xca0, 0, "duplicate fighter");
	ExpectRejected(m, GAME, HUD + 0xca0, 0xff01, "missing fighter");
	ExpectRejected(m, GAME, LEFT + 0x110, 0x4000, "other display");
	ExpectRejected(m, GAME, RIGHT + 0xe8, 1, "replacement ki gauge");
	ExpectRejected(m, GAME, LEFT + 0x110, 0x100000, "special ki");
	ExpectRejected(m, GAME, RIGHT + 4, 0, "missing health limit");
	ExpectRejected(m, GAME, LEFT + 4, 7001, "too many health bars");
	ExpectRejected(m, GAME, RIGHT + 0x114, 3001, "health above limit");
	ExpectRejected(m, GAME, LEFT + 0x114, -1, "invalid health");
	ExpectRejected(m, GAME, RIGHT + 0x118, 7001, "invalid damage");
	ExpectRejected(m, GAME, LEFT + 0x10, 7001, "ki over seven bars");
	ExpectRejected(m, GAME, RIGHT + 0x14, -1, "invalid ki threshold");
	ExpectRejected(m, GAME, 0x58c1cc, 0, "missing status");
	ExpectRejected(m, GAME, STATUS + 0x10, BANK, "old texture bank");
	ExpectRejected(m, GAME, STATUS + 0x18, 21, "another icon");
	ExpectRejected(m, GAME, STATUS + 0x150, std::numeric_limits<float>::quiet_NaN(), "invalid colour");
	ExpectRejected(m, GAME, STATUS + 0x5c, 1.5f, "invalid opacity");
}

TEST(GamePanels, BudokaiReadsTheCurrentPortraitAndChecksItsDirectory)
{
	auto m = Duel();
	m.Put(HUD + 0xe90, BANK);
	m.Put(BANK, 0x544d4121);
	m.Put(BANK + 0x10, 2);
	m.Put(BANK + 0x14, 0x20);
	m.Put(BANK + 0x24, 0x60);
	m.Put(BANK + 0x60, 1);
	m.Put(BANK + 0x68, 0x13);
	m.Put(BANK + 0x70, 0x500080);
	m.Put(BANK + 0x74, 0x100);
	m.Put(BANK + 0x78, 0x2800);
	m.Put(BANK + 0x84, 0x2920);
	m.Put(BANK + 0x88, 0x400);
	m.Put<u8>(BANK + 0x120, 1);
	m.Put(BANK + 0x2944, 0x80553311);
	auto shots = TexturesInMemory(GAME, ~DISC_PART);
	CaptureMain(shots, m.Bytes());
	Collector out;
	PublishTextures(shots, out.Sink());
	ASSERT_EQ(out.pictures.size(), 1u);
	const auto& portrait = out.pictures.front();
	EXPECT_EQ(portrait.name, "left");
	ASSERT_EQ(portrait.pixels.size(), 128u * 80);
	EXPECT_EQ(portrait.pixels.front(), 0xff113355u);
	m.Put(0x58c040, 2);
	CaptureMain(shots, m.Bytes());
	EXPECT_EQ(PublishTextures(shots, out.Sink()), 0u);
	m.Put(0x58c040, 1);
	m.Put(BANK + 0x74, 0xff700100u);
	CaptureMain(shots, m.Bytes());
	EXPECT_EQ(PublishTextures(shots, out.Sink()), 0u);
}
