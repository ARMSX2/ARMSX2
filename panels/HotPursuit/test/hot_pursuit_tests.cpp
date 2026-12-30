// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GamePanelTestSupport.h"

#include <cstring>

namespace
{
	using namespace GamePanelTest;

	constexpr Game GAME = Game::HotPursuit;
	constexpr u32 PLAYER = 0x600000, CAR = 0x610000, DRIVER = 0x620000, RACE = 0x630000, STATE = 0x640000;
	constexpr u32 POS = 0x700000, SUFFIX = 0x700100, TOTAL = 0x700200, LAP = 0x710000, NOW = 0x720000, BEST = 0x730000;
	constexpr u32 SPEC = 0x650000, SPEED = 0x740000, GEAR = 0x750000, FACE = SPEED + 0x3474, NEEDLE = 0x760000, ARC = 0x770000;
	constexpr float POINTS[] = {566, 566, 510, 510, 510, 566, 622, 622, 622};
	constexpr u32 RANK_ITEMS = Bit(Item::Rank), TIMES = Bit(Item::Lap) | Bit(Item::Times);

	void Text(GuestMemory& m, u32 node, const char* value)
	{
		std::memcpy(m.Bytes().data() + node + 0x64, value, std::strlen(value) + 1);
	}

	GuestMemory Circuit()
	{
		GuestMemory m;
		m.Put(0x330728, PLAYER);
		m.Put(0x330228, STATE);
		m.Put(0x3301f0, RACE);
		m.Put(0x330738, 1);
		m.Put(0x3304d4, 1);
		m.Put(0x31a8b8, 1);
		m.Put(STATE, 3);
		m.Put(RACE, 4);
		m.Put(RACE + 0x18, 4);
		m.Put(RACE + 0x62c, DRIVER);
		m.Put(RACE + 0x644, 2);
		m.Put(PLAYER + 4, CAR);
		m.Put(CAR + 0x18, PLAYER);
		m.Put(CAR + 0x1c, DRIVER);
		m.Put(DRIVER, CAR);
		m.Put<u8>(DRIVER + 9, 1);
		m.Put<u8>(DRIVER + 10, 3);
		m.Put(PLAYER + 0x300, 0x708);
		m.Put(PLAYER + 0x304, 0xf1f1f8e5u);
		m.Put(PLAYER + 0x3d4, POS);
		m.Put(PLAYER + 0x3dc, SUFFIX);
		m.Put(PLAYER + 0x3e0, TOTAL);
		m.Put(PLAYER + 0x3e4, LAP);
		m.Put(PLAYER + 0x3e8, NOW);
		m.Put(PLAYER + 0x3ec, BEST);
		const auto element = [&](u32 node, u32 key, float x, u32 caption = 0, bool image = false) {
			m.Put(node + 8, key);
			m.Put(node + 12, node < LAP ? 0x457755c9u : 0xb7a3bc7au);
			m.Put(node + 0x28, image ? 0x50102 : 0x101);
			m.Put(node + 0x30, x);
			m.Put(node + 0x60, caption);
		};
		element(POS, 0x004e27a0, 83);
		element(SUFFIX, 0x9a492668, 88, 0xeeaf);
		element(TOTAL, 0x84bb420f, 77);
		element(LAP, 0x6486623b, 613);
		element(NOW, 0xfc1b498a, 614);
		element(BEST, 0xa8247197, 614);
		element(LAP + 0xe08, 0x40e81be1, 444, 0, true);
		element(LAP + 0xea0, 0x40e81be2, 444, 0, true);
		element(LAP + 0xf38, 0x40e81be3, 444, 0, true);
		element(LAP + 0xfd0, 0x0390d3e0, 523, 0x494a9);
		element(LAP + 0x1048, 0x0390d3e1, 523, 0x494a8);
		element(LAP + 0x10c0, 0x0390d3df, 525, 0x494aa);
		Text(m, POS, "3");
		Text(m, TOTAL, "/4");
		Text(m, LAP, "2/2");
		Text(m, NOW, "   23.65");
		Text(m, BEST, " 2:37.06");
		return m;
	}

	GuestMemory Dashboard()
	{
		auto m = Circuit();
		m.Put(PLAYER + 0x300, 0x748);
		m.Put(PLAYER + 0x408, SPEED);
		m.Put(PLAYER + 0x410, GEAR);
		m.Put(PLAYER + 0x310, NEEDLE);
		m.Put(PLAYER + 0x318, ARC);
		m.Put(PLAYER + 0x658, 16);
		m.Put(CAR + 0xc, SPEC);
		m.Put(CAR + 0x3c8, 4);
		m.Put(CAR + 0x3d0, 1118.75f);
		m.Put(SPEC + 0x2b4, 6000.f);
		m.Put(SPEC + 0x2b8, 6600.f);
		const auto element = [&](u32 node, u32 key, u32 group, float x) {
			m.Put(node + 8, key);
			m.Put(node + 12, group);
			m.Put(node + 0x28, node == GEAR || node == SPEED ? 0x101 : 0x102);
			m.Put(node + 0x30, x);
		};
		element(SPEED, 0xd2f7fa46, 0xcd086c25, 541);
		element(GEAR, 0x7be1e0f4, 0x0faf5a2f, 568);
		element(FACE, 0x9309e75c, 0x457755c9, 492);
		element(NEEDLE, 0xd312f0cb, 0x457755c9, 557);
		element(ARC, 0x39c9eead, 0x457755c9, 510);
		m.Put(FACE + 0x50, 0xc2a113c5u);
		m.Put(ARC + 0x6c, PLAYER + 0x31c);
		for (u32 i = 0; i < std::size(POINTS); i++)
			m.Put(PLAYER + 0x31c + 20 * i, POINTS[i]);
		Text(m, SPEED, " 16");
		Text(m, GEAR, "3");
		return m;
	}

	TEST(HotPursuit, CircuitAndKnockout)
	{
		auto m = Circuit();
		const auto f = m.Read(GAME);
		ASSERT_TRUE(f[Valid]);
		EXPECT_EQ(f[Rank], 3);
		EXPECT_EQ(f[Cars], 4);
		EXPECT_EQ(f[Lap], 2);
		EXPECT_EQ(f[Laps], 2);
		EXPECT_EQ(f[LapTime], 23650);
		EXPECT_EQ(f[BestLap], 157060);

		m.Put(0x31a8b8, 3);
		m.Put(RACE + 0x18, 6);
		m.Put(RACE + 0x1c, 2);
		m.Put(RACE + 0x630, DRIVER);
		m.Put<u8>(DRIVER + 10, 4);
		m.Put<u8>(DRIVER + 9, 0);
		m.Put(RACE + 0x644, 3);
		m.Put(SUFFIX + 0x60, 0xeeb0);
		Text(m, POS, "4");
		Text(m, LAP, "1/3");
		Text(m, NOW, " 1:11.73");
		Text(m, BEST, "--:--:--");
		const auto next = m.Read(GAME);
		ASSERT_TRUE(next[Valid]);
		EXPECT_EQ(next[Rank], 4);
		EXPECT_EQ(next[Cars], 4);
		EXPECT_EQ(next[Lap], 1);
		EXPECT_EQ(next[Laps], 3);
		EXPECT_EQ(next[LapTime], 71730);
		EXPECT_EQ(next[BestLap], NO_TIME);
		Text(m, NOW, "    0.01");
		EXPECT_EQ(m.Read(GAME)[LapTime], 10);
	}

	TEST(HotPursuit, ReadsTheCarAndItsDisplayedSpeed)
	{
		auto m = Dashboard();
		const auto f = m.Read(GAME);
		ASSERT_TRUE(f[Valid]);
		EXPECT_EQ(f[Speed], 16);
		EXPECT_EQ(f[Miles], 1);
		EXPECT_EQ(f[Gear], 3);
		EXPECT_EQ(f[Revs], 1118);
		EXPECT_EQ(f[RedLine], 6000);
		EXPECT_EQ(f[DialEnd], 6600);
		EXPECT_EQ(f[Scene], 7);
		m.Put(FACE + 0x50, 0xc2a1a026u);
		m.Put<u8>(0x31ab85, 1);
		m.Put(PLAYER + 0x658, -9);
		m.Put(CAR + 0x3c8, 0);
		Text(m, SPEED, "  9");
		Text(m, GEAR, "R");
		const auto reverse = m.Read(GAME);
		EXPECT_EQ(reverse[Speed], 9);
		EXPECT_EQ(reverse[Miles], 0);
		EXPECT_EQ(reverse[Gear], 0);
		EXPECT_EQ(reverse[Scene], 8);
		m.Put(CAR + 0x3c8, 1);
		Text(m, GEAR, "N");
		EXPECT_EQ(m.Read(GAME)[Gear], NEUTRAL);
	}

	TEST(HotPursuit, KeepsTheWholeDialOnTheFirstScreenWhenOnePartIsUnknown)
	{
		const auto check = [](u32 address, auto wrong) {
			auto m = Dashboard();
			m.Put(address, wrong);
			auto f = m.Read(GAME);
			EXPECT_TRUE(f[Valid]);
			EXPECT_EQ(f[DialEnd], 0);
			EXPECT_FALSE(OwnDisplay().Update(GAME, m.Bytes(), Bit(Item::Speed), false));
		};
		check(PLAYER + 0x23, u8{1});
		check(PLAYER + 0x300, 0x728);
		check(PLAYER + 0x658, 17);
		check(CAR + 0xc, 0x1fffffc);
		check(CAR + 0x3c8, 9);
		check(CAR + 0x3d0, NOT_A_NUMBER);
		check(SPEC + 0x2b4, 7000.f);
		check(FACE + 0x50, 0);
		check(GEAR + 0x29, u8{0});
		check(NEEDLE + 8, 0);
		auto m = Dashboard();
		m.Put(ARC + 0x6c, 0);
		EXPECT_FALSE(OwnDisplay().Update(GAME, m.Bytes(), Bit(Item::Speed), false));
		m.Put(ARC + 0x6c, PLAYER + 0x31c);
		m.Put(PLAYER + 0x31c + 8 * 20, 623.f);
		EXPECT_FALSE(OwnDisplay().Update(GAME, m.Bytes(), Bit(Item::Speed), false));
	}

	TEST(HotPursuit, PreservesPendingTextUpdatesWhenRequestingARedraw)
	{
		auto m = Dashboard();
		m.Put<u8>(SPEED + 0x2b, 5);
		OwnDisplay display;
		ASSERT_TRUE(display.Update(GAME, m.Bytes(), Bit(Item::Speed), false));
		EXPECT_EQ(m.Bytes()[SPEED + 0x2b], 5);
	}

	TEST(HotPursuit, MovesAndRestoresTheDialIncludingAllNinePointsOfTheRedSector)
	{
		auto m = Dashboard();
		const auto frame = m.Read(GAME);
		OwnDisplay display;
		ASSERT_TRUE(display.Update(GAME, m.Bytes(), Bit(Item::Speed), false));
		auto expected = Dashboard();
		for (const u32 node : {SPEED, GEAR, FACE, NEEDLE})
			expected.Put(node + 0x30, -1000.f);
		for (u32 i = 0; i < std::size(POINTS); i++)
			expected.Put(PLAYER + 0x31c + 20 * i, POINTS[i] - 1600);
		for (const u32 node : {SPEED, GEAR, FACE, NEEDLE, ARC})
			expected.Put<u8>(node + 0x2b, 4);
		EXPECT_EQ(m.Bytes(), expected.Bytes());
		EXPECT_EQ(m.Read(GAME), frame);
		EXPECT_FALSE(display.Update(GAME, m.Bytes(), Bit(Item::Speed), false));
		m.Put<u8>(ARC + 0x2b, 0);
		AfterLoading().PutBack(GAME, m.Bytes());
		expected = Dashboard();
		for (const u32 node : {SPEED, GEAR, FACE, NEEDLE, ARC})
			expected.Put<u8>(node + 0x2b, 4);
		EXPECT_EQ(m.Bytes(), expected.Bytes());
	}

	TEST(HotPursuit, RejectsThePauseMenuAndOldRaceObjects)
	{
		const auto m = Circuit();
		for (u32 addr : {0x330728u, 0x330228u, 0x3301f0u, PLAYER + 4, CAR + 0x1c, PLAYER + 0x3d4, PLAYER + 0x3dc,
				 PLAYER + 0x3e0, PLAYER + 0x3e4, PLAYER + 0x3e8, PLAYER + 0x3ec})
		{
			for (u32 bad : {0u, 0x600002u, 0x1fffffcu})
				ExpectRejected(m, GAME, addr, bad, "pointer");
		}
		ExpectRejected(m, GAME, STATE, 6, "pause");
		ExpectRejected(m, GAME, RACE, 3, "outside race");
		ExpectRejected(m, GAME, 0x330738, 2, "split screen");
		ExpectRejected(m, GAME, 0x3304d4, 0, "other camera target");
		ExpectRejected(m, GAME, PLAYER + 0x58, 1, "overlay");
		ExpectRejected(m, GAME, PLAYER + 0x304, 0, "layout gone");
		ExpectRejected(m, GAME, 0x31a8b8, 2, "other event");
		ExpectRejected(m, GAME, 0x31a8bc, 1, "countdown");
		ExpectRejected(m, GAME, 0x31a8c0, 1, "percentage");
		for (u32 bit : {0x200u, 0x400u, 0x100u, 8u})
			ExpectRejected(m, GAME, PLAYER + 0x300, 0x708 ^ bit, "disabled item");
		ExpectRejected(m, GAME, DRIVER, 0, "another driver");
		ExpectRejected(m, GAME, CAR + 0x18, 0, "another car");
		ExpectRejected(m, GAME, RACE + 0x62c, 0, "out of the field");
		ExpectRejected(m, GAME, RACE + 0x18, 9, "too many drivers");
		ExpectRejected(m, GAME, DRIVER + 10, u8{0}, "no rank");
		ExpectRejected(m, GAME, RACE + 0x644, 100, "too many laps");
		ExpectRejected(m, GAME, DRIVER + 9, u8{2}, "finished");
	}

	TEST(HotPursuit, RequiresAllDisplayedLabelsAndWellFormedTimes)
	{
		const auto m = Circuit();
		ExpectRejected(m, GAME, POS + 0x29, u8{0}, "hidden rank");
		ExpectRejected(m, GAME, BEST + 0x28, u8{2}, "not text");
		ExpectRejected(m, GAME, NOW + 12, 0, "another group");
		ExpectRejected(m, GAME, LAP + 0xfd0 + 8, 0, "another label");
		ExpectRejected(m, GAME, LAP + 0x1048 + 0x60, 0, "another clock");
		ExpectRejected(m, GAME, SUFFIX + 0x60, 0xeeb0, "another ordinal");
		ExpectRejected(m, GAME, POS + 0x64, u8{'1'}, "rank differs");
		ExpectRejected(m, GAME, TOTAL + 0x65, u8{'5'}, "field differs");
		ExpectRejected(m, GAME, LAP + 0x64, u8{'1'}, "lap differs");
		for (auto value : {"1:23.45", " 1:60.00", " 2:1A.23", "    1,90", " 1:23.4X", " 1.23.45", "00:13.011", " 1: 1.01"})
		{
			auto bad = m;
			Text(bad, NOW, value);
			ExpectInvalid(bad, GAME, value);
		}
	}

	TEST(HotPursuit, MovesTheRankAndTheTimingTableSeparatelyAndRefreshesTheCache)
	{
		auto m = Circuit();
		const auto original = m.Read(GAME);
		OwnDisplay display;
		EXPECT_FALSE(display.Update(GAME, m.Bytes(), RANK_ITEMS, true));
		EXPECT_FALSE(display.Update(GAME, m.Bytes(), Bit(Item::Times), false));
		ASSERT_TRUE(display.Update(GAME, m.Bytes(), RANK_ITEMS, false));
		auto expected = Circuit();
		for (const u32 node : {POS, SUFFIX, TOTAL})
		{
			expected.Put(node + 0x30, -1000.0f);
			expected.Put<u8>(node + 0x2b, 4);
		}
		EXPECT_EQ(m.Bytes(), expected.Bytes());
		ASSERT_TRUE(display.Update(GAME, m.Bytes(), RANK_ITEMS | TIMES, false));
		for (const u32 node : {LAP, NOW, BEST, LAP + 0xe08, LAP + 0xea0, LAP + 0xf38, LAP + 0xfd0, LAP + 0x1048, LAP + 0x10c0})
		{
			expected.Put(node + 0x30, -1000.0f);
			expected.Put<u8>(node + 0x2b, 4);
		}
		EXPECT_EQ(m.Bytes(), expected.Bytes());
		EXPECT_EQ(m.Read(GAME), original);
		EXPECT_FALSE(display.Update(GAME, m.Bytes(), RANK_ITEMS | TIMES, false));

		m.Put<u8>(NOW + 0x2b, 0);
		AfterLoading().PutBack(GAME, m.Bytes());
		expected = Circuit();
		for (const u32 node : {POS, SUFFIX, TOTAL, LAP, NOW, BEST, LAP + 0xe08, LAP + 0xea0, LAP + 0xf38, LAP + 0xfd0,
				 LAP + 0x1048, LAP + 0x10c0})
			expected.Put<u8>(node + 0x2b, 4);
		EXPECT_EQ(m.Bytes(), expected.Bytes());
	}

	TEST(HotPursuit, RespectsUnexpectedLayoutsAndReusedObjects)
	{
		auto m = Circuit();
		OwnDisplay display;
		m.Put(POS + 0x30, 9.0f);
		EXPECT_FALSE(display.Update(GAME, m.Bytes(), RANK_ITEMS, false));
		m.Put(LAP + 0x1048 + 0x30, 18.0f);
		EXPECT_FALSE(display.Update(GAME, m.Bytes(), TIMES, false));
		m = Circuit();
		ASSERT_TRUE(display.Update(GAME, m.Bytes(), RANK_ITEMS, false));
		m.Put(STATE, 6);
		EXPECT_TRUE(display.Update(GAME, m.Bytes(), RANK_ITEMS, false));
		EXPECT_FALSE(display.Update(GAME, m.Bytes(), TIMES, false));
		ExpectNothingIsWrittenTo(GAME, Circuit().Bytes(), 0x330728,
			{POS + 8, SUFFIX + 8, TOTAL + 8, LAP + 8, NOW + 8, BEST + 8, LAP + 0xe10, LAP + 0xea8, LAP + 0xf40,
				LAP + 0xfd8, LAP + 0x1050, LAP + 0x10c8});
	}
} // namespace
