// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GamePanelTestSupport.h"

using namespace GamePanelTest;

namespace
{
	constexpr u32 STUDENT = 0x1000000, DIAL = 0x1200000, MISSION = 0x729fb0;
	constexpr Game GAME = Game::Bully;

	GuestMemory School()
	{
		GuestMemory m;
		m.Put(0x6c8520, STUDENT);
		m.Put(STUDENT, 0x5d35f0);
		m.Put(STUDENT + 0x1a08, 221.5f);
		m.Put(STUDENT + 0x19f4, 200.0f);
		m.Put(STUDENT + 0x19f0, 4450);
		m.Put(STUDENT + 0x1a90, 60);
		m.Put(0x5e63b0, 0x1190000);
		m.Put(0x1190038, 300);
		m.Put<u8>(0x5e4eb8, 18);
		m.Put<u8>(0x5e4ebc, 30);
		m.Put(0x622958, DIAL);
		m.Put(DIAL, 0x5d9690);
		m.Put(DIAL + 0x20, 22.0f);
		m.Put(DIAL + 0x28, 150.0f);
		m.Put(0x622968, 0x1210000);
		m.Put(0x6229e4, 0x1220000);
		m.Put(MISSION + 0x4b8, 0x1230000);
		m.Put(MISSION + 0x734, 100);
		m.Put(MISSION + 0x4bc, 3);
		m.Put(MISSION + 0x4c4, 4);
		m.Put(MISSION + 0x598, -1);
		return m;
	}
} // namespace

TEST(GamePanels, BullyCountsBonusHealthAndKeepsCents)
{
	ASSERT_EQ(Identify("SLUS-21269", 0x28703748), GAME);
	EXPECT_EQ(Identify("SLUS-21269", 0), Game::None);
	auto m = School();
	auto f = m.Read(GAME);
	ASSERT_TRUE(f[Valid]);
	EXPECT_EQ(f[Hour], 18);
	EXPECT_EQ(f[Minute], 30);
	EXPECT_EQ(f[Health], 222);
	EXPECT_EQ(f[Capacity], 200);
	EXPECT_EQ(f[Money], 4450);
	EXPECT_EQ(f[Heat], 200);
	ExpectTheReaderDoesNotNotice(GAME, m.Bytes());
	ExpectItemsComeBackWithout(GAME, m.Bytes(), 0x6c8520, 0);
	m.Put(DIAL + 0x20, 30.0f);
	OwnDisplay display;
	EXPECT_FALSE(display.Update(GAME, m.Bytes(), Bit(Item::Clock), false));
}

TEST(GamePanels, BullyRequiresTheRunningClockAndPlayer)
{
	auto m = School();
	ExpectRejected(m, GAME, 0x5e4c4c, 1, "cutscene");
	ExpectRejected(m, GAME, 0x5e6fd4, 1, "pause");
	ExpectRejected(m, GAME, 0x5e4eb0, 1, "time stopped");
	ExpectRejected(m, GAME, 0x5e4eb8, 24, "hour");
	ExpectRejected(m, GAME, 0x5e4ebc, 60, "minute");
	ExpectRejected(m, GAME, 0x622958, 0, "no clock");
	ExpectRejected(m, GAME, DIAL, 0, "other widget");
	ExpectRejected(m, GAME, DIAL + 0x15, 1, "override");
	ExpectRejected(m, GAME, 0x1210008, 1, "covering screen");
	ExpectRejected(m, GAME, 0x1220008, 1, "covering screen");
	ExpectRejected(m, GAME, STUDENT, 0, "wrong owner");
	ExpectRejected(m, GAME, STUDENT + 0x1a08, std::numeric_limits<float>::quiet_NaN(), "invalid health");
	ExpectRejected(m, GAME, STUDENT + 0x19f4, 0.0f, "no capacity");
	ExpectRejected(m, GAME, STUDENT + 0x1a90, 301, "trouble above limit");
	ExpectRejected(m, GAME, 0x1190038, 0, "no limit");
	ExpectRejected(m, GAME, STUDENT + 0x19f0, -1, "invalid cash");
	ExpectRejected(m, GAME, MISSION + 0x4bc, 100, "event outside table");
	m.Put(0x1230000 + 3 * 76 + 0x28, 5);
	ExpectInvalid(m, GAME, "event hides clock");
	m.Put(MISSION + 0x4c4, 11);
	EXPECT_TRUE(m.Read(GAME)[Valid]);
}
