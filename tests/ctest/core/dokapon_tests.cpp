// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GamePanelTestSupport.h"

using namespace GamePanelTest;

namespace
{
	constexpr u32 TASK = 0x810000, EFFECT = 0xf10000, CURRENT = 0x545360;
	constexpr Game GAME = Game::Dokapon;

	GuestMemory FieldTurn()
	{
		GuestMemory m;
		m.Put(0x578594, TASK);
		m.Put(TASK + 0x18, 0x2032c0);
		m.Put(TASK + 0x2c, 0x542850);
		m.Put(TASK + 0x34, 0x4e414d47);
		m.Put(TASK + 0x8c, 1.0f);
		m.Put(0x58cae0, 0x531000);
		m.Put<u16>(0x5312e0, 2);
		m.Put<u16>(0x578c0e, 4);
		m.Put<u16>(0x578c10, 4);
		m.Put(0x542864, 1);
		m.Put(0x542868, 4);
		m.Put<u16>(0x54287c, 42);
		m.Put<u8>(0x54287e, 6);
		m.Put(0x56de04, EFFECT);
		m.Put(0x56de08, 1);
		m.Put<u8>(EFFECT, 20);
		m.Put<u8>(EFFECT + 1, 3);
		m.Put<s16>(EFFECT + 2, 120);

		constexpr u32 order[] = {1, 3, 0, 2}, ranks[] = {2, 1, 3, 0};
		for (u32 i = 0; i < 4; i++)
		{
			m.Put(0x54286c + 4 * i, order[i]);
			m.Put(0x573ad8 + 16 * i, ranks[i]);
			const u32 p = 0x544ad8 + i * 0x2d8;
			m.Put(p, 1);
			m.Put(p + 0x60, i);
			m.Put(p + 0x6c, i);
			m.Put(0x599150 + 4 * i, i + 1);
			m.Put<u8>(p + 0x218, 'A' + i);
			m.Put<u8>(p + 0x2c9, 4 + i);
			m.Put<s16>(p + 0x3c, 10 * i);
		}
		constexpr s16 job[] = {5, 4, 1, 2, 5}, growth[] = {4, 3, 3, 2, 4};
		for (u32 i = 0; i < 5; i++)
		{
			m.Put(0x547508 + 2 * i, job[i]);
			m.Put(CURRENT + 0x44 + 2 * i, growth[i]);
		}
		m.Put<u8>(CURRENT + 0xc2, 1);
		m.Put<u8>(CURRENT + 0xc3, 1);
		m.Put<s16>(0x55c6e0 + 0x3c, 4);
		m.Put<s16>(0x55e9e0 + 0x3e, 3);
		m.Put<s16>(0x55e9e0 + 0x42, 1);
		m.Put<u8>(CURRENT + 0x20, 2);
		m.Put(CURRENT + 0x200, -321);
		return m;
	}
} // namespace

TEST(GamePanels, DokaponUsesTurnOrderForTheRowAndStandingsForThePlace)
{
	EXPECT_EQ(Identify("SLUS-21778", 0xCDE9832D), GAME);
	EXPECT_EQ(Identify("SLUS-21778", 0xCDE9832C), Game::None);
	auto m = FieldTurn();
	const auto f = m.Read(GAME);
	ASSERT_TRUE(f[Valid]);
	EXPECT_EQ(f[Day], 6);
	EXPECT_EQ(f[Points], 42);
	EXPECT_EQ(f[Rank], 3);
	EXPECT_EQ(f[Money], -321);
	EXPECT_EQ(f[Health], 30);
	EXPECT_EQ(f[Capacity], 90);
	EXPECT_EQ(f[Level], 7);
	EXPECT_EQ(f[Members], 4);
	EXPECT_EQ(f[Scene], 0x4321);
	EXPECT_EQ(f[Points + 11], 'D');
	EXPECT_EQ(f[Points + 25], 'B');
	EXPECT_EQ(f[Points + 39], 'A');
	EXPECT_EQ(f[Points + 53], 'C');
	EXPECT_EQ(f[Points + 24], 22);
	EXPECT_EQ(f[Points + 38], 0);

	m.Put(0x542864, 3);
	m.Put<u8>(0x54287f, 1);
	m.Put(0x542c4c, 0x84);
	const auto next = m.Read(GAME);
	ASSERT_TRUE(next[Valid]);
	EXPECT_EQ(next[Points], 999);
	EXPECT_EQ(next[Condition], 4);
	EXPECT_EQ(next[Level], 6);
	EXPECT_EQ(next[Rank], 1);
	EXPECT_EQ(next[Health], 20);
	EXPECT_EQ(next[Capacity], 50);
	EXPECT_EQ(next[Points + 11], 'C');
}

TEST(GamePanels, DokaponAppliesEffectsAfterEquipmentAndShowsTheirColours)
{
	auto m = FieldTurn();
	const auto f = m.Read(GAME);
	ASSERT_TRUE(f[Valid]);
	EXPECT_EQ(f[Points + 1], 15);
	EXPECT_EQ(f[Points + 2], 10);
	EXPECT_EQ(f[Points + 3], 4);
	EXPECT_EQ(f[Points + 4], 5);
	EXPECT_EQ(f[Points + 5], 1);

	m.Put<s16>(EFFECT + 2, 75);
	m.Put<s16>(EFFECT + 10, 75);
	const auto weak = m.Read(GAME);
	ASSERT_TRUE(weak[Valid]);
	EXPECT_EQ(weak[Points + 1], 9);
	EXPECT_EQ(weak[Capacity], 67);
	EXPECT_EQ(weak[Points + 5], 0x202);
	m.Put<u8>(CURRENT + 0x20, 0);
	EXPECT_EQ(m.Read(GAME)[Points + 1], 13);
	m.Put(CURRENT + 4, 0x100000);
	m.Put<s16>(CURRENT + 0x50, 2000);
	EXPECT_EQ(m.Read(GAME)[Points + 1], 999);
}

TEST(GamePanels, DokaponRejectsDismissedWindowsAndDamagedRecords)
{
	const auto m = FieldTurn();
	ExpectRejected(m, GAME, 0x578594, 0, "spinner or battle");
	ExpectRejected(m, GAME, 0x578594, TASK + 2, "misaligned window");
	ExpectRejected(m, GAME, 0x578594, 0x1fffffc, "window past memory");
	ExpectRejected(m, GAME, TASK + 0x18, 0, "unrelated callback");
	ExpectRejected(m, GAME, TASK + 0x2c, 0, "missing owner");
	ExpectRejected(m, GAME, TASK + 0x34, 0, "another command");
	ExpectRejected(m, GAME, TASK + 0x8c, NOT_A_NUMBER, "bad opacity");
	ExpectRejected(m, GAME, 0x58cae0, 0, "inactive field");
	ExpectRejected(m, GAME, 0x5785d0, 1, "transition");
	ExpectRejected(m, GAME, 0x5312e0, 3, "leaving");
	ExpectRejected(m, GAME, 0x578c0e, u16{3}, "calendar sliding in");
	ExpectRejected(m, GAME, 0x578c10, u16{0}, "player off screen");
	ExpectRejected(m, GAME, 0x542868, 5, "player count");
	ExpectRejected(m, GAME, 0x542864, 4, "turn index");
	ExpectRejected(m, GAME, 0x542870, 1, "duplicate player");
	ExpectRejected(m, GAME, 0x573ae8, 2, "duplicate standing");
	ExpectRejected(m, GAME, 0x54287e, u8{7}, "day");
	ExpectRejected(m, GAME, 0x54287c, u16{0}, "week");
	ExpectRejected(m, GAME, CURRENT, 0, "empty slot");
	ExpectRejected(m, GAME, CURRENT + 0x60, 0, "different slot");
	ExpectRejected(m, GAME, CURRENT + 0x64, 2, "invalid class table");
	ExpectRejected(m, GAME, CURRENT + 0x68, 12, "invalid job");
	ExpectRejected(m, GAME, CURRENT + 0x6c, 7, "invalid colour");
	ExpectRejected(m, GAME, CURRENT + 0x2c9, u8{100}, "level");
	ExpectRejected(m, GAME, CURRENT + 0x218, 0, "no name");
	ExpectRejected(m, GAME, CURRENT + 0x3c, s16{-1}, "negative health");
	ExpectRejected(m, GAME, CURRENT + 0x3c, s16{91}, "above capacity");
	ExpectRejected(m, GAME, CURRENT + 0x200, -1000000000, "money");
	ExpectRejected(m, GAME, CURRENT + 0xc2, u8{71}, "invalid weapon");
	ExpectRejected(m, GAME, CURRENT + 0xc3, u8{46}, "invalid shield");
	ExpectRejected(m, GAME, CURRENT + 0xc4, u8{41}, "invalid accessory");
	ExpectRejected(m, GAME, 0x59915c, 1, "old portrait");
	ExpectRejected(m, GAME, 0x56de04, 2, "bad effects table");
	ExpectRejected(m, GAME, 0x56de08, 65, "effects count");
	ExpectRejected(m, GAME, EFFECT + 1, u8{5}, "wrong effect type");
}
