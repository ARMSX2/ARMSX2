// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GamePanelTestSupport.h"

using namespace GamePanelTest;

namespace
{
	GuestMemory Stage(bool revised)
	{
		GuestMemory m;
		const u32 level = (revised ? 0x5a2db8 : 0x5993e8) + 7 * 84;
		m.Put(revised ? 0x647888 : 0x63f7b0, 7);
		m.Put(revised ? 0x64787c : 0x63f7a4, level);
		m.Put<u16>(level + 0x24, 0x1dd);
		m.Put(revised ? 0x647660 : 0x63f580, 0x710000);
		m.Put(revised ? 0x6477e8 : 0x63f708, 1);
		m.Put(revised ? 0x6499ac : 0x641844, -1);
		m.Put<s8>(revised ? 0x5adc2e : 0x5a43de, -1);
		m.Put(revised ? 0x5e9e90 : 0x5e0728, 0x680000);
		m.Put(0x680000, 0x54534554);
		const u32 counters = revised ? 0x648d20 : 0x640c58;
		m.Put<u16>(counters, 65);
		m.Put<u16>(counters + 2, 64);
		m.Put<u16>(counters + 10, 27);
		m.Put<u16>(counters + 18, 5);
		m.Put(revised ? 0x647f8c : 0x63fed4, 120);
		m.Put<u8>((revised ? 0x5a6d78 : 0x59d518) + 0x3ff, 19);
		m.Put<u8>((revised ? 0x5a6d78 : 0x59d518) + 0x400, 10);
		m.Put(revised ? 0x23c0f4 : 0x236564, revised ? 0x10600047 : 0x1060004c);
		m.Put(revised ? 0x23c218 : 0x23669c, revised ? 0x10a0005d : 0x10a00069);
		m.Put(revised ? 0x23c394 : 0x236848, revised ? 0x1060007d : 0x10600081);
		return m;
	}
} // namespace

TEST(GamePanels, WrathOfCortexHasDifferentCountersOnEachRevision)
{
	EXPECT_EQ(Identify("SLUS-20238", 0x103B5706), Game::WrathOfCortex);
	EXPECT_EQ(Identify("SLUS-20238", 0x5188ABCA), Game::WrathOfCortexRevised);
	EXPECT_EQ(Identify("SLUS-20238", 0), Game::None);
	for (bool revised : {false, true})
	{
		const auto m = Stage(revised);
		const Game game = revised ? Game::WrathOfCortexRevised : Game::WrathOfCortex;
		const Frame f = m.Read(game);
		ASSERT_TRUE(f[Valid]);
		EXPECT_EQ(f[Score], 64);
		EXPECT_EQ(f[PrimaryDone], 27);
		EXPECT_EQ(f[Targets], 120);
		EXPECT_EQ(f[Lives], 5);
		EXPECT_EQ(f[Points], 0x54534554);
		EXPECT_EQ(f[Progress], 19);
		EXPECT_EQ(f[Crystals], 10);
		ExpectTheReaderDoesNotNotice(game, m.Bytes());
	}
}

TEST(GamePanels, WrathOfCortexDoesNotUseStaleLevelOrBossCrates)
{
	auto m = Stage(false);
	const auto game = Game::WrathOfCortex;
	constexpr u32 HERE = 0x5993e8 + 7 * 84;
	ExpectRejected(m, game, 0x63f7b0, 37, "hub");
	ExpectRejected(m, game, 0x63f7a4, HERE + 84, "wrong level");
	ExpectRejected(m, game, 0x63f580, 0, "no player");
	ExpectRejected(m, game, 0x63f708, 0, "no display");
	ExpectRejected(m, game, 0x63e628, 1, "film");
	ExpectRejected(m, game, 0x63e72c, 1, "loading");
	ExpectRejected(m, game, 0x641844, 0, "menu");
	ExpectRejected(m, game, 0x63f70c, 30, "pause");
	ExpectRejected(m, game, 0x5a43de, 4, "pause screen");
	ExpectRejected(m, game, 0x640c5a, 101, "fruit");
	ExpectRejected(m, game, 0x640c6a, 100, "lives");
	ExpectRejected(m, game, 0x59d917, 107, "percentage");
	ExpectRejected(m, game, 0x59d918, 26, "crystals");
	ExpectRejected(m, game, HERE + 0x24, 0, "no counters");
	ExpectRejected(m, game, 0x63fed4, 26, "too many crates");
	ExpectRejected(m, game, 0x63fed4, 1000, "too many targets");
	ExpectRejected(m, game, 0x5e0728, 0, "missing title");
	ExpectRejected(m, game, 0x680000, 0, "empty title");
	ExpectRejected(m, game, 0x680000, 1, "invalid letter");
	m.Put(0x63fed4, -1);
	m.Put<u16>(HERE + 0x24, 3);
	const auto boss = m.Read(game);
	ASSERT_TRUE(boss[Valid]);
	EXPECT_EQ(boss[Targets], 0);
	EXPECT_EQ(boss[PrimaryDone], 0);
}
