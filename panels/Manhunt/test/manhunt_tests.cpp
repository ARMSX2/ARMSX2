// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GamePanels/ManhuntFrame.h"
#include "GamePanelTestSupport.h"

#include <limits>

using namespace GamePanelTest;

namespace
{
	constexpr u32 CASH = 0xac0000, DEFINITION = 0xaf0000, TARGET = 0xb00000, EYE = 0xb10000;

	GuestMemory Playing(u32 shift)
	{
		GuestMemory m;
		m.Put(0x54a71c - shift, CASH);
		m.Put(CASH + 0x60, DEFINITION);
		m.Put(DEFINITION + 4, 0x20f);
		m.Put(DEFINITION + 0x88, 100);
		m.Put(CASH + 0x10, 73.0f);
		m.Put(0x54cb70 - shift, 1);
		m.Put(0x550fc4 - shift, 2);
		m.Put(0x54cdb4 - shift, 1);
		m.Put(0x54cdb8 - shift, 1);
		m.Put(0x550fac - shift, 0.875f);
		return m;
	}
} // namespace

TEST(GamePanels, ManhuntRotatesScriptGoalsAndKeepsHardcoreBlind)
{
	auto m = Playing(0);
	constexpr auto game = Game::ManhuntEurope;
	m.Put(0x54a714, EYE - 0x100);
	m.Put(EYE - 0xfc, EYE);
	m.Put(EYE + 0x78, 1.0f);
	m.Put(0x54ab98, 1);
	m.Put(0x548ca4, 1);
	m.Put(0x548ca0, 30.0f);
	for (u32 offset : {8u, 12u, 24u, 28u})
		m.Put(0x5adfd4 + offset, 256.0f);
	for (u32 actor : {CASH, TARGET})
	{
		m.Put(actor + 0x64, actor + 0x2000);
		m.Put(actor + 0x2004, actor + 0x3000);
	}
	m.Put(TARGET + 0x60, TARGET + 0x1000);
	m.Put(TARGET + 0x1004, 0x20001);
	m.Put(TARGET + 0x3080, 15.0f);
	m.Put(TARGET + 0x3044, -4.0f);
	m.Put(0x5ae550, 0xffffffffu);
	m.Put(0x5ae554, TARGET);
	m.Put(0x5ae57c, 6);
	const Frame ahead = m.Read(game);
	const ManhuntView view{ahead};
	ASSERT_EQ(ahead[Valid], 1);
	EXPECT_EQ(view.health(), 730);
	EXPECT_EQ(view.stamina(), 875);
	EXPECT_TRUE(view.radar());
	ASSERT_EQ(view.goals(), 1);
	EXPECT_EQ(view.right(0), -5000);
	EXPECT_EQ(view.down(0), 0);
	EXPECT_EQ(ahead[Points + 1], 0xff06);
	EXPECT_EQ(view.floor(0), -1);
	m.Put(EYE + 0x70, 1.0f);
	m.Put(EYE + 0x78, 0.0f);
	m.Put(TARGET + 0x3080, 55.0f);
	const Frame turned = m.Read(game);
	EXPECT_EQ(ManhuntView{turned}.right(0), 0);
	EXPECT_EQ(ManhuntView{turned}.down(0), -10000);
	EXPECT_EQ(ManhuntView{turned}.floor(0), 0);
	m.Put(TARGET + 0x1004, 0x1f);
	EXPECT_EQ(m.Read(game)[Nearby], 0);
	m.Put(TARGET + 0x1004, 0x20001);
	m.Put(0x5e1f00, 1);
	const Frame hard = m.Read(game);
	EXPECT_FALSE(ManhuntView{hard}.radar());
	EXPECT_EQ(hard[Nearby], 0);
	m.Put(0x54cdb4, 0);
	EXPECT_EQ(m.Read(game)[Valid], 0);
}

TEST(GamePanels, ManhuntReadsOnlyTheDisplayedGun)
{
	constexpr u32 shift = 0x1880;
	auto m = Playing(shift);
	constexpr auto game = Game::Manhunt;
	m.Put(0x548cb8 - shift, 1);
	m.Put(0x5ae704 - shift, 2);
	m.Put(0x5ae720 - shift, 0x27);
	m.Put(CASH + 0x138, 0xc00000);
	m.Put(0xc00008, 0xc01000);
	m.Put(0xc01008, 0xc02000);
	m.Put(0xc02060, 0xc03000);
	m.Put(0xc03004, 0x3001);
	m.Put(0xc03164, 0x27);
	m.Put(0xc02194, 0xc04000);
	m.Put(0xc04004, 0xc05000);
	m.Put(0xc05004, 3);
	m.Put(0xc040a0, 6);
	m.Put(0xc04098, 29);
	const Frame gun = m.Read(game);
	ASSERT_EQ(gun[Valid], 1);
	EXPECT_EQ(gun[Scene], 0x27);
	EXPECT_EQ(gun[Shown], 2);
	EXPECT_EQ(gun[Clip], 6);
	EXPECT_EQ(gun[Reserve], 29);
	m.Put(0xc040a0, 5);
	EXPECT_EQ(m.Read(game)[Clip], 5);
	m.Put(0xc05004, 0);
	EXPECT_EQ(m.Read(game)[Reserve], 0);
	m.Put(0x5ae720 - shift, 0x21);
	EXPECT_EQ(m.Read(game)[Scene], 0);
	m.Put(CASH + 0x10, std::numeric_limits<float>::quiet_NaN());
	EXPECT_EQ(m.Read(game)[Valid], 0);
}
