// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GamePanelTestSupport.h"

using namespace GamePanelTest;

namespace
{
	struct Disc
	{
		Game game;
		u32 map, gui, world, paused, tables, target, show;
	};
	constexpr Disc US{Game::JustCause, 0x7ba65c, 0x7bea4c, 0x7b6ab8, 0x7ba330, 0x730000, 0x5ecfd0, 0x278ef0};
	constexpr Disc EU{Game::JustCauseEurope, 0x7ba1dc, 0x7be5cc, 0x7b6638, 0x7b9eb0, 0x72fc00, 0x5ecbd0, 0x278eec};
	constexpr u32 MAP = 0x1210000, GROUP = 0x1220000, HUD = 0x1230000, ROOT = 0x1240000;
	constexpr u32 DIAL = 0x1250000, FACTIONS = 0x1260000, CELLS = 0x1270000, TEXT = 0x1280000;
	constexpr u32 SCALE = 0x1290000, HAND = 0x1291000, GROUND = 0x1292000;
	constexpr u32 GOAL = Bit(Item::Goal), ALT = Bit(Item::Altitude);

	void Label(GuestMemory& m, const char* text)
	{
		const u32 n = static_cast<u32>(std::strlen(text));
		m.Put(TEXT - 12, n);
		std::memcpy(&m.Bytes()[TEXT], text, n + 1);
	}

	GuestMemory Skydiving(const Disc& p)
	{
		GuestMemory m;
		m.Put(p.world, 0x1000000);
		m.Put(0x100002c, PLAYER);
		m.Put(PLAYER, p.tables + 0x528);
		m.Put(PLAYER + 0x18, 0x1100000);
		m.Put(p.gui, 0x1200000);
		m.Put(0x1200008, ROOT);
		m.Put(p.map, MAP);
		m.Put(MAP, p.tables + 0x7470);
		m.Put(MAP + 4, MAP);
		const auto window = [&](u32 at, u32 parent, u32 name, u32 count) {
			m.Put(at, p.tables + 0xe348);
			m.Put(at + 0x2c, 2);
			m.Put(at + 0x34, name);
			m.Put(at + 0x3c, parent);
			m.Put(at + 0x40, at + 0x1000);
			m.Put(at + 0x44, at + 0x1000 + count * 4);
		};
		window(MAP + 0xe4, GROUP, 0x3568ccd3, 0);
		window(GROUP, HUD, 0xfcbc640c, 0);
		window(HUD, ROOT, 0xf740dac7, 1);
		window(ROOT, 0, 0, 1);
		window(DIAL, HUD, 0xca9d9e6d, 3);
		window(FACTIONS, ROOT, 0x185abe59, 36);
		m.Put(ROOT + 0x1000, FACTIONS);
		m.Put(HUD + 0x1000, DIAL);
		m.Put(DIAL + 0x38, 0xf740dac7u);
		m.Put(DIAL + 0x2c, 6);
		for (u32 i = 0; i < 3; i++)
		{
			const u32 part = SCALE + i * 0x1000;
			m.Put(DIAL + 0x1000 + i * 4, part);
			m.Put(part, p.tables + 0xe2d8);
			m.Put(part + 0x3c, DIAL);
			m.Put(part + 0x2c, 0xa00002);
		}
		m.Put(SCALE + 0x18, 0.125f);
		m.Put(SCALE + 0x28, 0.5f);
		m.Put(HAND + 0x18, 0.34375f);
		m.Put(HAND + 0x28, 0.0625f);
		m.Put(GROUND + 0x28, 0.125f);
		for (u32 i = 0; i < 20; i++)
		{
			const u32 cell = CELLS + i * 0x100;
			m.Put(FACTIONS + 0x1000 + (10 + i) * 4, cell);
			m.Put(cell, p.tables + 0xe2d8);
			m.Put(cell + 0x3c, FACTIONS);
			m.Put(cell + 0x2c, i % 4 < 2 || i == 3 ? 2 : 0);
			m.Put(cell + 0x50, (9 - i / 4) / 16.0f);
		}
		m.Put(MAP + 0x604, 4);
		m.Put(p.target, 100.0f);
		m.Put(MAP + 0x3f4, p.tables + 0xe210);
		m.Put(MAP + 0x430, MAP + 0xe4);
		m.Put(MAP + 0x454, TEXT);
		Label(m, " 641 M");
		for (u32 offset : {0, 12, 24})
			m.Put(p.show + offset, 0x24050001);
		return m;
	}
} // namespace

TEST(GamePanels, JustCauseUsesTheDisplayedUnitsAndBothColumns)
{
	EXPECT_EQ(Identify("SLUS-21436", 0x34c62b5c), US.game);
	EXPECT_EQ(Identify("SLES-54137", 0x5cc61637), EU.game);
	EXPECT_EQ(Identify("SLES-54137", 0x34c62b5c), Game::None);
	for (const Disc& p : {US, EU})
	{
		auto m = Skydiving(p);
		auto f = m.Read(p.game);
		ASSERT_EQ(f[Valid], 1);
		EXPECT_EQ(f[Wanted], 5);
		EXPECT_EQ(f[Heat], 0);
		EXPECT_EQ(f[Reach], 641);
		EXPECT_EQ(f[Miles], 0);
		EXPECT_EQ(f[Altitude], 500);
		EXPECT_EQ(f[Height], 250);
		EXPECT_EQ(f[Points], 160);
		m.Put(CELLS + 0x32c, 0);
		m.Put(CELLS + 0x122c, 2);
		m.Put(HAND + 0x18, 0.21875f);
		Label(m, "10579 YD");
		f = m.Read(p.game);
		ASSERT_EQ(f[Valid], 1);
		EXPECT_EQ(f[Wanted], 0);
		EXPECT_EQ(f[Heat], 1);
		EXPECT_EQ(f[Reach], 10579);
		EXPECT_EQ(f[Miles], 1);
		EXPECT_EQ(f[Altitude], 750);
		m.Put(p.target, 0);
		EXPECT_EQ(m.Read(p.game)[Reach], -1);
		m.Put(p.target, 5.0f);
		m.Put(MAP + 0x604, 1);
		m.Put(DIAL + 0x2c, 0);
		f = m.Read(p.game);
		ASSERT_EQ(f[Valid], 1);
		EXPECT_EQ(f[Reach], -1);
		EXPECT_EQ(f[Altitude], -1);
		ExpectRejected(m, p.game, FACTIONS + 0x2c, 0, "all three displays gone");
	}
}

TEST(GamePanels, JustCauseDiscardsAHiddenParentAndStaleLabels)
{
	auto m = Skydiving(US);
	for (u32 node : {ROOT, HUD, GROUP, MAP + 0xe4})
		ExpectRejected(m, US.game, node + 0x2c, 4, "ancestor hidden during loading");
	for (u32 bad : {0u, MAP + 2, GamePanelTest::MEMORY_SIZE})
	{
		ExpectRejected(m, US.game, US.map, bad, "map");
		ExpectRejected(m, US.game, MAP + 0x454, bad, "distance");
		ExpectRejected(m, US.game, DIAL + 0x1004, bad, "hand");
		ExpectRejected(m, US.game, ROOT + 0x1000, bad, "factions");
	}
	ExpectRejected(m, US.game, ROOT + 0x44, ROOT + 0x1000 + 257 * 4, "long list");
	ExpectRejected(m, US.game, DIAL + 0x44, DIAL + 0x1010, "other child on altimeter");
	ExpectRejected(m, US.game, HAND + 0x3c, GROUP, "wrong owner");
	ExpectRejected(m, US.game, HAND + 0x18, NOT_A_NUMBER, "bad altitude");
	ExpectRejected(m, US.game, GROUND + 0x28, 1.0f, "ground above scale");
	ExpectRejected(m, US.game, PLAYER + 0x18, 0, "no character");
	ExpectRejected(m, US.game, US.paused, 1, "pause");
	ExpectRejected(m, US.game, US.paused, 0x100, "other screen");
	m.Put(US.paused, 0x10100);
	EXPECT_EQ(m.Read(US.game)[Valid], 1);
	for (const char* text : {" 123 K", "1 22 M", "    M", "     M", " 12 M", "999999 M"})
	{
		Label(m, text);
		ExpectInvalid(m, US.game, text);
	}
}

TEST(GamePanels, JustCauseRestoresTheDistanceStripAndAltimeterIndependently)
{
	for (const Disc& p : {US, EU})
	{
		auto m = Skydiving(p);
		ExpectTheReaderDoesNotNotice(p.game, m.Bytes());
		ExpectItemsComeBackWithout(p.game, m.Bytes(), p.map, 0);
		const auto before = m.Bytes();
		OwnDisplay display;
		ASSERT_TRUE(display.Update(p.game, m.Bytes(), GOAL, false));
		EXPECT_EQ(m.Bytes()[p.show], 0);
		EXPECT_EQ(m.Bytes()[DIAL + 0x17], 0);
		ASSERT_TRUE(display.Update(p.game, m.Bytes(), ALT, false));
		EXPECT_EQ(m.Bytes()[p.show], 1);
		EXPECT_EQ(m.Bytes()[DIAL + 0x17], 0x40);
		m.Put(DIAL + 0x2c, 2);
		EXPECT_TRUE(AfterLoading().Update(p.game, m.Bytes(), 0, false));
		EXPECT_EQ(m.Bytes(), before);
		m.Put(p.show + 12, 0x24050004);
		EXPECT_FALSE(display.Update(p.game, m.Bytes(), GOAL, false));
		m.Put(DIAL + 0x14, 0.5f);
		EXPECT_FALSE(display.Update(p.game, m.Bytes(), ALT, false));
	}
}
