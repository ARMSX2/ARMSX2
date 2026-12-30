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
