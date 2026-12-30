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

	void Equip(GuestMemory& m, u32 shift)
	{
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
		m.Put(0x54abac - shift, 2);
		m.Put(0x54abbc - shift, 0xc02000);
		m.Put(0x54abcc - shift, 0xc02000);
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
	Equip(m, shift);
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

TEST(GamePanels, ManhuntUsesCurrentLevelAndOnlyAcceptsCompleteLabels)
{
	auto m = Playing(0);
	constexpr auto game = Game::ManhuntEurope;
	m.Put(0x54a8e0, 1);
	m.Put(0x59d500, 0x800000);
	m.Put(0x59d504, 1);
	m.Put(0x800000, 0x810002);
	std::memcpy(&m.Bytes()[0x800004], "LVL_1", 6);
	std::memcpy(&m.Bytes()[0x810002], u"TEST", 10);
	const auto scene = m.Read(game);
	EXPECT_EQ(scene[Points + 20], 1);
	EXPECT_EQ(scene[Points + 21], 0x54534554);
	m.Put(0x54a8e0, 2);
	EXPECT_EQ(m.Read(game)[Points + 21], 0);
	m.Put(0x54a8e0, 1);
	m.Put(0x810008, u16{5});
	EXPECT_EQ(m.Read(game)[Points + 21], 0);
}

TEST(GamePanels, ManhuntDropsHiddenContacts)
{
	auto m = Playing(0);
	constexpr auto game = Game::ManhuntEurope;
	m.Put(0x54a714, EYE - 0x100);
	m.Put(EYE - 0xfc, EYE);
	m.Put(EYE + 0x78, 1.0f);
	m.Put(0x54ab98, 1);
	m.Put(0x548ca4, 1);
	m.Put(0x548ca8, 1);
	m.Put(0x548cb0, 1);
	m.Put(0x548ca0, 30.0f);
	m.Put(0x5ae330, 15.0f);
	m.Put(0x5ae334, 6.0f);
	m.Put(0x5ae34c, 120);
	for (u32 offset : {8u, 12u, 24u, 28u})
		m.Put(0x5adfd4 + offset, 256.0f);
	for (u32 actor : {CASH, TARGET})
	{
		m.Put(actor + 0x64, actor + 0x2000);
		m.Put(actor + 0x2004, actor + 0x3000);
	}
	m.Put(0x559ab0, 1);
	m.Put(0x559ab4, 0x800000);
	m.Put(0x800000, TARGET);
	m.Put(TARGET + 0x60, TARGET + 0x1000);
	m.Put(TARGET + 0x1004, 0x1f);
	m.Put(TARGET + 0x10, 100.0f);
	m.Put(TARGET + 0x3080, 9.0f);
	m.Put(TARGET + 0x3070, 1.0f);
	m.Put(TARGET + 0x624, 75);
	const Frame seen = m.Read(game);
	EXPECT_EQ(seen[Points + 37], 1);
	EXPECT_EQ(seen[Crowd], static_cast<s32>(0xf4480000u));
	EXPECT_EQ(seen[Crowd + 1], (75 << 18) | 0xfc7c);
	EXPECT_TRUE(ManhuntView{seen}.sound());
	EXPECT_EQ(ManhuntView{seen}.noise(), 200);
	for (const auto& [address, value] : {std::pair{TARGET + 0x620, 3}, {TARGET + 0x624, 0},
			 {TARGET + 0x31c, 0x400000}, {TARGET + 0xac, 0x800}, {0x5e1f00u, 1}, {0x5ae550u, static_cast<int>(TARGET)}})
	{
		auto hidden = m;
		hidden.Put(address, value);
		const auto frame = hidden.Read(game);
		EXPECT_EQ(frame[Points + 37], 0);
		EXPECT_EQ(frame[Crowd], 0);
	}
	m.Put(TARGET + 0x10, -1.0f);
	m.Put(TARGET + 0x620, 3);
	const Frame body = m.Read(game);
	EXPECT_EQ(ManhuntView{body}.alert(0), 3);
	m.Put(TARGET + 0x3044, 5.0f);
	EXPECT_EQ(m.Read(game)[Points + 37], 0);
}

TEST(GamePanels, ManhuntRestoresTheHudForBothPrograms)
{
	for (Game game : {Game::ManhuntEurope, Game::Manhunt})
	{
		const bool us = game == Game::Manhunt;
		auto m = Playing(us ? 0x1880 : 0);
		const u32 delta = us ? 0x80 : 0;
		m.Put(0x2e2cc8 + delta, us ? 0x0c0472d8 : 0x0c0472b4);
		m.Put(0x2e2d3c + delta, us ? 0x0c0472d8 : 0x0c0472b4);
		for (u32 digit : {0x2e2f9c, 0x2e312c, 0x2e3208, 0x2e32cc, 0x2e33ac, 0x2e3514})
			m.Put(digit + delta, 0x0c0415b4);
		m.Put(0x11226c, us ? 0x0c0472d8 : 0x0c0472b4);
		m.Put(0x1122c8, us ? 0x0c0472d8 : 0x0c0472b4);
		m.Put(0x112b0c, 0x1040000f);
		m.Put(0x112b14, 0x3c010055);
		m.Put(0x112bac, us ? 0x0c0472d8 : 0x0c0472b4);
		m.Put(0x112f78, us ? 0x0c046f54 : 0x0c046f30);
		m.Put(0x113088, us ? 0x0c046f54 : 0x0c046f30);
		ExpectTheReaderDoesNotNotice(game, m.Bytes());
		const auto before = m.Bytes();
		OwnDisplay display;
		ASSERT_TRUE(display.Update(game, m.Bytes(), Bit(Item::Health), false));
		const Memory view{m.Bytes()};
		EXPECT_EQ(view.Read(0x112b14), 0x12c00027u);
		EXPECT_EQ(view.Read(0x112e34), 0x12c00054u);
		EXPECT_EQ(view.Read(0x113088), view.Read(0x112f78));
		EXPECT_TRUE(AfterLoading().Update(game, m.Bytes(), 0, false));
		EXPECT_EQ(m.Bytes(), before);
		const u32 shift = us ? 0x1880 : 0;
		m.Put(0x54cdbc - shift, 1);
		m.Put(0x54a418 - shift, 0x801000);
		m.Put(0x5513d4 - shift, 0x800000);
		m.Put(0x800000, 0x801000);
		OwnDisplay stance;
		ASSERT_TRUE(stance.Update(game, m.Bytes(), Bit(Item::Camouflage), false));
		EXPECT_EQ(view.Read(0x11226c), 0u);
		EXPECT_EQ(view.Read(0x1122c8), 0u);
		m.Put(0x54cdd4 - shift, 1);
		EXPECT_TRUE(stance.Update(game, m.Bytes(), Bit(Item::Camouflage), false));
		EXPECT_EQ(view.Read(0x11226c), view.Read(0x112bac));
		Equip(m, shift);
		OwnDisplay gear;
		const u32 items = Bit(Item::Weapon) | Bit(Item::Ammunition);
		ASSERT_TRUE(gear.Update(game, m.Bytes(), items, false));
		EXPECT_EQ(view.Read(0x2e2d3c + delta), 0u);
		EXPECT_EQ(view.Read(0x2e3514 + delta), 0u);
		EXPECT_EQ(m.Read(game)[Reserve], 29);
		m.Put(0x54abcc - shift, 0);
		EXPECT_TRUE(gear.Update(game, m.Bytes(), items, false));
		EXPECT_EQ(view.Read(0x2e2d3c + delta), view.Read(0x112bac));
		EXPECT_EQ(view.Read(0x2e3514 + delta), 0x0c0415b4u);
		m.Put(0x112b14, 42);
		EXPECT_FALSE(OwnDisplay().Update(game, m.Bytes(), ~0u, false));
	}
}

TEST(GamePanels, ManhuntKeepsTheEuropeanRadarForUnrepresentedMarks)
{
	auto m = Playing(0);
	constexpr auto game = Game::ManhuntEurope;
	m.Put(0x112b0c, 0x1040000f);
	m.Put(0x112f78, 0x0c046f30);
	m.Put(0x112b14, 0x3c010055);
	m.Put(0x2df898, 0x0c0b81c4);
	m.Put(0x2df8a0, 0x0c0b8450);
	for (u32 site : {0x2df85c, 0x2e00cc, 0x2e0144, 0x2e01bc, 0x2e020c, 0x2e02e4, 0x2e06a8})
		m.Put(site, 0x0c0472b4);
	for (u32 site : {0x2e0114, 0x2e018c, 0x2e01dc, 0x2e02b0})
		m.Put(site, 0x0c046bec);
	m.Put(0x2df81c, 0x0c047368);
	m.Put(0x2e05b8, 0x0c047368);
	m.Put(0x54a714, EYE - 0x100);
	m.Put(EYE - 0xfc, EYE);
	m.Put(EYE + 0x78, 1.0f);
	for (u32 at : {0x54ab98, 0x548ca4, 0x548ca8, 0x548cac, 0x548cb0})
		m.Put(at, 1);
	m.Put(0x548ca0, 30.0f);
	for (u32 offset : {8u, 12u, 24u, 28u})
		m.Put(0x5adfd4 + offset, 256.0f);
	for (u32 actor : {CASH, TARGET})
	{
		m.Put(actor + 0x64, actor + 0x2000);
		m.Put(actor + 0x2004, actor + 0x3000);
	}
	m.Put(0x559ab0, 1);
	m.Put(0x559ab4, 0x800000);
	m.Put(0x800000, TARGET);
	m.Put(TARGET + 0x60, TARGET + 0x1000);
	m.Put(TARGET + 0x1004, 0x20001);
	m.Put(TARGET + 0x3080, 9.0f);
	m.Put(0x5ae550, TARGET);
	m.Put(0x5ae578, 6);
	OwnDisplay radar;
	const Memory view{m.Bytes()};
	for (const auto& [address, value] : {std::pair{0x5ae350u, 1}, {0x5ae578u, 5}, {TARGET + 0x1004, 0x1f},
			 {0x550f9cu, 0x810000}, {0x5e1f00u, 1}, {0x559ab0u, 2}})
	{
		ASSERT_TRUE(radar.Update(game, m.Bytes(), Bit(Item::Map), false));
		EXPECT_EQ(view.Read(0x2df85c), 0u);
		EXPECT_EQ(view.Read(0x2e0114), 0u);
		EXPECT_EQ(view.Read(0x2df898), 0x0c0b81c4u);
		const u32 was = view.Read(address);
		m.Put(address, value);
		ASSERT_TRUE(radar.Update(game, m.Bytes(), Bit(Item::Map), false));
		EXPECT_EQ(view.Read(0x2df85c), 0x0c0472b4u);
		EXPECT_EQ(view.Read(0x2e0114), 0x0c046becu);
		m.Put(address, was);
	}
	m.Put(0x2e0144, 42);
	EXPECT_FALSE(radar.Update(game, m.Bytes(), Bit(Item::Map), false));
}
