// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GamePanels/GamePanelArt.h"
#include "GamePanelTestSupport.h"

namespace
{
	using namespace GamePanelTest;

	constexpr Game GAME = Game::Fifa14;
	constexpr u32 ROSTER = 0x777b50, FIRST = 0x900000, MATCH = 0xa00000;

	void Text(GuestMemory& m, u32 p, const char* text)
	{
		const u32 length = static_cast<u32>(std::strlen(text));
		m.Put(p, length);
		m.Put(p + 4, length);
		m.Put(p + 0x48, p + 8);
		std::memcpy(m.Bytes().data() + p + 8, text, length + 1);
	}

	GuestMemory Match()
	{
		GuestMemory m;
		m.Put(0x7a38c4, 1);
		m.Put(0x77b4d0, 3705);
		m.Put(0x7a38c8, 3705);
		m.Put(0x77b4c8, 3);
		m.Put(0x7a3998, 3);
		m.Put(0x77b4cc, 2);
		m.Put(0x7a39dc, 2);
		m.Put(0x835ef0, 1920.f);
		m.Put(0x835ef4, 2880.f);
		m.Put(0x6eda88, MATCH);
		m.Put(0x7a0bac, 960.f);
		m.Put(0x7a0bb4, -288.f);
		for (u32 side = 0; side < 2; side++)
		{
			const u32 names = ROSTER + 0xa20 * side, squad = 0x844a98 + 0x110 * side;
			m.Put(squad + 0xbc, 11);
			m.Put(0x77efb8 + 4 * side, 0xff8899aau);
			Text(m, names, "TST");
			m.Put(0x7a3958 + 0x44 * side, 0x545354);
			Text(m, names + 0x6c, "Athletic");
			for (u32 i = 0; i < 11; i++)
			{
				const u32 player = FIRST + (11 * side + i) * 0x1000;
				m.Put(squad + 12 + 4 * i, player);
				m.Put(player + 0x4e0, player + 0x800);
				Text(m, names + (i + 1) * 0xd8, "J. Field");
				Text(m, names + (i + 1) * 0xd8 + 0x6c, "14");
			}
		}
		m.Put(FIRST + 0xdc, 0xb00000);
		m.Put(FIRST + 0x808, -192.f);
		m.Put(FIRST + 0x810, 1440.f);
		m.Put(0x1f8df8, 0x10400004);
		m.Put(0x1f8dfc, 0x7bb000c0);
		m.Put(0x1f8e00, 0x0c080cd4);
		m.Put(0x1f8e08, 0x7bb000c0);
		return m;
	}

	TEST(Fifa, BothDiscsUseTheSameRadarSheet)
	{
		EXPECT_EQ(Identify("SLES-55671", 0xcb325472), GAME);
		EXPECT_EQ(Identify("SLES-55672", 0xcb325472), GAME);
		EXPECT_EQ(Identify("SLES-55672", 0xcb325473), Game::None);
		auto m = Match();
		m.Put(0x77eac0, 0xb00000);
		m.Put(0xb0009c, 0xb10000);
		m.Put(0xb10018, 0xb20000);
		m.Put(0xb20004, 0xb30000);
		m.Put(0xb30000, 0x44455355);
		m.Put(0xb30040, 0x100100);
		m.Put(0xb30044, 0xc00000);
		m.Put(0xb3002c, 0xc10000);
		auto shots = TexturesInMemory(GAME, AllParts(GAME));
		ASSERT_EQ(shots.size(), 1u);
		CaptureMain(shots, m.Bytes());
		ASSERT_TRUE(shots[0].captured);
		EXPECT_EQ(shots[0].texture.pixels.address, 0xc00000u);
		EXPECT_EQ(shots[0].texture.palette.address, 0xc10000u);
		m.Put(0xb30040, 0);
		CaptureMain(shots, m.Bytes());
		EXPECT_FALSE(shots[0].captured);
	}

	TEST(Fifa, ReadsBothLineupsAndFollowsTheBallInAndOutOfPossession)
	{
		auto m = Match();
		const Frame f = m.Read(GAME);
		ASSERT_EQ(f[Valid], 1);
		EXPECT_EQ(f[LapTime], 3705000);
		EXPECT_EQ(f[Score], 3);
		EXPECT_EQ(f[Goals], 2);
		EXPECT_EQ(f[Selected], 1);
		EXPECT_EQ(PointX(f[Points]), -500);
		EXPECT_EQ(PointY(f[Points]), -100);
		EXPECT_EQ(PointX(f[Points + 22]), 100);
		EXPECT_EQ(PointY(f[Points + 22]), 500);
		EXPECT_EQ(f[Crowd + 16], 0x46202e4a);
		EXPECT_EQ(f[Crowd + 383], 0x3431);
		m.Put(MATCH + 0x2884, FIRST);
		EXPECT_EQ(m.Read(GAME)[Points + 22], f[Points]);
	}

	TEST(Fifa, LeavesTheGameAloneOutsideACompleteMatch)
	{
		const auto m = Match();
		ExpectRejected(m, GAME, 0x6d30e0, 1, "pause");
		ExpectRejected(m, GAME, 0x7a38c4, 0, "scoreboard off");
		ExpectRejected(m, GAME, 0x77b4d0, 0, "old time");
		ExpectRejected(m, GAME, 0x77b4cc, 3, "old score");
		ExpectRejected(m, GAME, ROSTER + 4, 65, "invalid length");
		ExpectRejected(m, GAME, ROSTER + 0x48, 0, "old name");
		ExpectRejected(m, GAME, 0x844a98 + 0xbc, 10, "different team layout");
		ExpectRejected(m, GAME, FIRST + 0x4e0, 0, "player missing");
		ExpectRejected(m, GAME, FIRST + 0x808, std::numeric_limits<float>::quiet_NaN(), "invalid position");
		ExpectRejected(m, GAME, 0x835ef4, 0, "no pitch");
		ExpectRejected(m, GAME, 0x6eda88, 0x1fff000, "short match object");
		ExpectRejected(m, GAME, MATCH + 0x2884, 0xffffffffu, "bad carrier");
	}

	TEST(Fifa, OnlyMovesTheRadarWhenItsDrawCallMatches)
	{
		auto m = Match();
		ExpectTheReaderDoesNotNotice(GAME, m.Bytes());
		OwnDisplay display;
		EXPECT_FALSE(display.Update(GAME, m.Bytes(), Bit(Item::Score), false));
		ASSERT_TRUE(display.Update(GAME, m.Bytes(), Bit(Item::Map), false));
		auto expected = Match();
		expected.Put(0x1f8e00, 0);
		EXPECT_EQ(m.Bytes(), expected.Bytes());
		AfterLoading().PutBack(GAME, m.Bytes());
		EXPECT_EQ(m.Bytes(), Match().Bytes());
		m.Put(0x1f8df8, 0);
		EXPECT_FALSE(display.Update(GAME, m.Bytes(), Bit(Item::Map), false));
	}
}
