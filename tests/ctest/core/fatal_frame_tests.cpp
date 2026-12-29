// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GamePanelTestSupport.h"

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::FatalFrame;

	GuestMemory Mansion()
	{
		GuestMemory m;
		m.Put(0x252a70, 0x600);
		m.Put(0x252a78, 7);
		m.Put(0x252a7c, 54);
		m.Put<u16>(0x252aa4, 325);
		m.Put<u8>(0x252aca, 2);
		m.Put<u8>(0x254369, 1);
		for (u32 i = 0; i < 7; i++)
			m.Put<u8>(0x254361 + i, 9 + i);
		m.Put<u8>(0x254368, 1);
		m.Put<u8>(0x265ce9, 3);
		m.Put(0x265cf8, 25500);
		return m;
	}
} // namespace

TEST(GamePanels, FatalFrameFilmInTheCameraAndTheBag)
{
	EXPECT_EQ(Identify("SLUS-20388", 0x339a0b8c), GAME);
	EXPECT_EQ(Identify("SLUS-20388", 0), Game::None);
	auto m = Mansion();
	const Frame f = m.Read(GAME);
	ASSERT_TRUE(f[Valid]);
	EXPECT_EQ(f[Health], 325);
	EXPECT_EQ(f[Capacity], 500);
	EXPECT_EQ(f[Score], 25500);
	EXPECT_EQ(f[Held], 2);
	EXPECT_EQ(f[Clip], 10);
	EXPECT_EQ(f[Points + 4], 13);
	EXPECT_EQ(f[Points + 7], 1);
	EXPECT_EQ(f[Points + 9], 3);
	EXPECT_EQ(f[Points + 11], 54);
	EXPECT_EQ(f[Points + 12], 7);
	m.Put<u8>(0x252aca, 4);
	EXPECT_EQ(m.Read(GAME)[Clip], 12);
	m.Put<u8>(0x252aca, 0);
	EXPECT_EQ(m.Read(GAME)[Clip], 0);
}

TEST(GamePanels, FatalFrameLeavesTheMenusAndTheShutterAlone)
{
	const auto m = Mansion();
	ExpectRejected(m, GAME, 0x252a70, 0x80000600u, "pause");
	ExpectRejected(m, GAME, 0x252a70, 0x20000a00, "player data");
	ExpectRejected(m, GAME, 0x252a70, 0x30000600, "photograph");
	ExpectRejected<u8>(m, GAME, 0x254369, 0, "no camera");
	ExpectRejected<u16>(m, GAME, 0x252aa4, 0, "no life");
	ExpectRejected<u16>(m, GAME, 0x252aa4, 501, "too much life");
	ExpectRejected<u8>(m, GAME, 0x252aca, 5, "unknown film");
	ExpectRejected<u8>(m, GAME, 0x254361, 100, "film count");
	ExpectRejected<u8>(m, GAME, 0x254368, 2, "second mirror");
	ExpectRejected<u8>(m, GAME, 0x265cea, 4, "camera level");
	ExpectRejected(m, GAME, 0x265cf8, -1, "invalid score");
}
