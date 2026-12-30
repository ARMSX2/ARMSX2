// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GamePanels/FinalFantasyXIIFrame.h"
#include "GamePanelTestSupport.h"

using namespace GamePanelTest;

namespace
{
	constexpr auto GAME = Game::FinalFantasyXII;
	constexpr u32 LEADER = 0x57d5cc, GUEST = LEADER + 0xb0;

	GuestMemory Party()
	{
		GuestMemory m;
		m.Put(0x57d5b0, 1);
		m.Put(0x57d5b4, 0x10002);
		m.Put(0x57d5b8, 2);
		m.Put(0x57d5bc, 0x10000b);
		m.Put(0x57d5c0, 4);
		m.Put(0x57d5c8, LEADER);
		m.Put(LEADER, 0x2080);
		m.Put(LEADER + 4, 0x10000b);
		m.Put(LEADER + 0x58, 4);
		m.Put(LEADER + 0x34, 60);
		m.Put(LEADER + 0x38, 80);
		m.Put(LEADER + 0x54, 0x96);
		m.Put(GUEST, 2);
		m.Put(GUEST + 4, 0x10000c);
		m.Put(GUEST + 0x58, 12);
		for (u32 row : {LEADER, GUEST})
		{
			m.Put(row + 0x18, 2100);
			m.Put(row + 0x20, 5100);
			m.Put(row + 0x24, 150);
			m.Put(row + 0x28, 220);
		}
		return m;
	}
} // namespace

TEST(GamePanels, FinalFantasyXIIPartyGambitsAndCharge)
{
	auto m = Party();
	const Frame f = m.Read(GAME);
	const FinalFantasyXIIView v{f};
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(v.members(), 2);
	EXPECT_EQ(v.leader(), 0);
	EXPECT_EQ(v.actor(0), 4);
	EXPECT_TRUE(v.gambit(0));
	EXPECT_EQ(v.charge(0), 750);
	EXPECT_EQ(v.actor(1), 12);
	EXPECT_TRUE(v.guest(1));
	EXPECT_FALSE(v.gambit(1));
	EXPECT_EQ(v.charge(1), -1);
	EXPECT_EQ(v.hp(1), 2100);
	EXPECT_EQ(v.capacity(1), 5100);
	EXPECT_EQ(v.mp(1), 150);
	m.Put(LEADER + 0x34, 90);
	EXPECT_EQ(FinalFantasyXIIView{m.Read(GAME)}.charge(0), 1000);
	m.Put(LEADER + 0x38, 0);
	EXPECT_EQ(FinalFantasyXIIView{m.Read(GAME)}.charge(0), -1);
}

TEST(GamePanels, FinalFantasyXIIHidesStaleRows)
{
	auto m = Party();
	for (int state : {0x101, 0x303})
	{
		m.Put(0x5761ca, state);
		EXPECT_EQ(m.Read(GAME)[Valid], 0);
	}
	m.Put(0x5761ca, 0);
	m.Put(0x57d5c8, GUEST);
	EXPECT_EQ(m.Read(GAME)[Valid], 0);
	m.Put(0x57d5c8, LEADER);
	m.Put(GUEST, 0x42);
	EXPECT_EQ(m.Read(GAME)[Valid], 0);
	m.Put(GUEST, 2);
	m.Put(GUEST + 0x18, 0);
	EXPECT_EQ(m.Read(GAME)[Valid], 1);
	m.Put(GUEST + 0x18, 5101);
	EXPECT_EQ(m.Read(GAME)[Valid], 0);
}

TEST(GamePanels, FinalFantasyXIIExploredSquaresFollowTheCurrentMap)
{
	auto m = Party();
	m.Put(LEADER, 0x80);
	m.Put(0x54bc44, 27);
	m.Put(0x55f844, 0x110000);
	m.Put(0x110000, 0x4e4d4c50);
	m.Put(0x110004, 0x520);
	m.Put(0x110010 + 27 * 2, 0x1000);
	m.Put(0x111000, 0x004e3220);
	m.Put(0x4ba960, 0x57c248);
	m.Put(0x4ba964, 256);
	m.Put(0x4ba968, 128);
	m.Put(0x4ba96c, -2.25f);
	m.Put(0x4ba970, 10.5f);
	m.Put(0x4babc0, 0x4baae8);
	m.Put(0x4babc4, 0x00800100);
	m.Put(0x4babcc, 2);
	m.Put(0x4babd0, 95.75f);
	m.Put(0x4babd4, 101.f);
	m.Put(0x4babd8, 0.f);
	m.Put(0x4c96e0, 1.570796f);
	m.Put(0x4baae8 + 8, 1 << 22);
	std::memcpy(m.Bytes().data() + 0x57c248, "navi_Load", 10);
	m.Put(0x57c25c, 0x130000);
	m.Put(0x130000, 0x324d4954);
	m.Put(0x130018, 0x4000);
	m.Put(0x13001c, 0x30);
	m.Put(0x130020, 0x04000000);
	m.Put(0x130024, 0x00800100);
	const auto f = m.Read(GAME);
	EXPECT_EQ(f[Points + 21], (1448 << 16) + 1568);
	EXPECT_EQ(f[Points + 20], 90 << 13);
	EXPECT_EQ(f[Crowd + 2], 1 << 22);
	EXPECT_EQ(f[Scene], 28 * 256 + 13);
	m.Put(0x4babd0, std::numeric_limits<float>::quiet_NaN());
	EXPECT_EQ(m.Read(GAME)[Points + 22], 0);
	m.Put(0x4babd0, 12.f);
	m.Put(0x130024, 0x00800080);
	EXPECT_EQ(m.Read(GAME)[Points + 22], 0);
}

TEST(GamePanels, FinalFantasyXIIOrdersLeaderRulesAndSplitsTheCombatLog)
{
	auto m = Party();
	const u32 actor = 0x54cc00 + 4 * 0x1c4;
	m.Put(actor + 0x90, 0x00966001);
	m.Put(actor + 0x94, 0x000060a3);
	m.Put(actor + 0xc0, 2);
	m.Put(0x4b9e40, 0x110000);
	m.Put(0x110000, 15);
	m.Put(0x110004, 0x120000);
	m.Put(0x11001c, 0x130000);
	m.Put(0x120000, 0x220);
	m.Put(0x130000, 0x11c);
	m.Put(0x120004 + 0x96 * 4, 0x121001);
	m.Put(0x120004, 0x121005);
	m.Put(0x130008, 0x131001);
	m.Put(0x130004 + 0xa3 * 4, 0x131005);
	m.Put(0x121001, 0x20);
	m.Put(0x121005, 0x21);
	m.Put(0x131001, 0x22);
	m.Put(0x131005, 0x23);
	m.Put(0x57cf1c, 0x140000);
	m.Put(0x14000c, 0x150000);
	m.Put(0x150000, 0x40b5b8);
	m.Put(0x150008, 0x140000);
	m.Put(0x153f14, 0x151000);
	m.Put(0x151000, 0x9480290f);
	m.Put(0x151004, 0x006f0220);
	const auto f = m.Read(GAME);
	EXPECT_EQ(f[Points + 20], 5 | (1 << 22));
	EXPECT_EQ(f[Points + 43], 0x60a36001);
	EXPECT_EQ(f[Points + 49], 0x96);
	EXPECT_EQ(f[Crowd + 32], 'C');
	EXPECT_EQ(f[Crowd + 44], 'A');
	EXPECT_EQ(f[Crowd + 52], 'D');
	EXPECT_EQ(f[Crowd + 64], 'B');
	EXPECT_EQ(f[Crowd + 272], 'A');
	EXPECT_EQ(f[Crowd + 296], 0xa3c3);
	m.Put(0x150008, 0);
	m.Put(actor + 0x90, 0xffffffff);
	const auto changed = m.Read(GAME);
	EXPECT_EQ(changed[Crowd + 272], 0);
	EXPECT_EQ(changed[Crowd + 32], 0);
	EXPECT_EQ(changed[Crowd + 52], 'D');
}

TEST(GamePanels, FinalFantasyXIIPartyOpacityOnlyChangesTheMatchingWindows)
{
	auto m = Party();
	m.Put(LEADER, 0x80);
	m.Put(LEADER + 0x5c, 0xfefeffffu);
	m.Put(GUEST + 0x5c, 0xfefeffffu);
	m.Put(0x57cf4c, 0x120000);
	m.Put(0x120000, 0x4089e8);
	m.Put(0x12000c, 0x120100);
	for (u32 a : {0x120100, 0x120200, 0x120300, 0x120400})
	{
		m.Put(a, 0x406308);
		m.Put(a + 8, 0x120000);
		if (a != 0x120400)
			m.Put(a + 16, a + 256);
		m.Put(a + 0x6c, 0xff8080);
	}
	m.Put(0x120100, 0x407b10);
	m.Put(0x120300, 0x404c40);
	EXPECT_TRUE(FinalFantasyXIIView{m.Read(GAME)}.plainParty());
	ExpectTheReaderDoesNotNotice(GAME, m.Bytes());
	OwnDisplay display;
	ASSERT_TRUE(display.Update(GAME, m.Bytes(), Bit(Item::Party), false));
	EXPECT_EQ(Memory{m.Bytes()}.Read(0x12036c), 0xff8080u);
	EXPECT_EQ(Memory{m.Bytes()}.Read(0x12016c), 0xff8000u);
	EXPECT_EQ(Memory{m.Bytes()}.Read(0x12026c), 0xff8000u);
	EXPECT_EQ(Memory{m.Bytes()}.Read(0x12046c), 0xff8000u);
	EXPECT_TRUE(AfterLoading().Update(GAME, m.Bytes(), 0, false));
	EXPECT_EQ(Memory{m.Bytes()}.Read(0x12026c), 0xff8080u);
	m.Put(0x120208, 0);
	EXPECT_FALSE(OwnDisplay{}.Update(GAME, m.Bytes(), Bit(Item::Party), false));
	m.Put(LEADER, 0x20080);
	EXPECT_FALSE(FinalFantasyXIIView{m.Read(GAME)}.plainParty());
}

TEST(GamePanels, FinalFantasyXIILogTitleAndBodyTravelTogether)
{
	auto m = Party();
	m.Put(0x57cf1c, 0x120000);
	m.Put(0x57cf28, 0x121000);
	m.Put(0x120000, 0x40a680);
	m.Put(0x121000, 0x40b840);
	m.Put(0x122000, 0x40b5b8);
	m.Put(0x120008, 0x110000);
	m.Put(0x121008, 0x110000);
	m.Put(0x12000c, 0x122000);
	m.Put(0x122008, 0x120000);
	m.Put(0x125f14, 0x123000);
	m.Put(0x123000, 0x002120);
	for (u32 task : {0x120000, 0x121000, 0x122000})
		m.Put(task + 0x6c, 0xff8080);
	EXPECT_TRUE(FinalFantasyXIIView{m.Read(GAME)}.completeLog());
	ExpectTheReaderDoesNotNotice(GAME, m.Bytes());
	OwnDisplay display;
	EXPECT_FALSE(display.Update(GAME, m.Bytes(), Bit(Item::Party), false));
	EXPECT_TRUE(display.Update(GAME, m.Bytes(), Bit(Item::Goal), false));
	for (u32 task : {0x120000, 0x121000, 0x122000})
		EXPECT_EQ(Memory{m.Bytes()}.Read(task + 0x6c), 0xff8000u);
	EXPECT_TRUE(display.Update(GAME, m.Bytes(), 0, false));
	m.Put(0x121000, 0);
	EXPECT_FALSE(display.Update(GAME, m.Bytes(), Bit(Item::Goal), false));
	m.Put(0x123000, 0x00400f);
	EXPECT_FALSE(FinalFantasyXIIView{m.Read(GAME)}.completeLog());
}
