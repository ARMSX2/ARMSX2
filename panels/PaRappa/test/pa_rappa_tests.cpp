// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

using namespace GamePanelTest;

namespace
{
	constexpr Game US = Game::PaRappa2, EU = Game::PaRappa2Europe;

	GuestMemory Song(Game game, bool versus)
	{
		GuestMemory m;
		const u32 player = game == US ? 0x189318 : 0x189898;
		const u32 display = game == US ? 0x1c5e030 : 0x1c5c030;
		const u32 models = game == US ? 0x194250 : 0x194bb0;
		m.Put(game == US ? 0x3a5ed4 : 0x3a2b54, 1);
		m.Put(game == US ? 0x3a5ee4 : 0x3a2b64, game == US ? 0x10d700 : 0x10d098);
		m.Put(game == US ? 0x191130 : 0x191a90, 1);
		m.Put(game == US ? 0x189634 : 0x189bb4, versus ? 4 : 2);
		m.Put(display, player);
		m.Put(display + 0x50, 60);
		m.Put(player + 0x18, -3);
		m.Put(player + 0x20, 316);
		m.Put(models + 4, 1);
		m.Put(models + 8, 4);
		m.Put(models + 0x10, 1);
		m.Put(models + 0x14, 4);
		m.Put(models + 0x18, 8);
		m.Put(models + 0x1c, 9);
		if (versus)
		{
			m.Put(display + 4, player + 0xb8);
			m.Put(display + 0x14, 1);
			m.Put(display + 0x60, 526);
			m.Put(display + 0x64, 833);
			m.Put(player + 0xd0, 202);
			m.Put(player + 0xd8, 702);
		}
		return m;
	}
} // namespace

TEST(GamePanels, PaRappaFollowsTheRatingAndTheSignedChange)
{
	EXPECT_EQ(Identify("SCUS-97167", 0x2D368982), US);
	EXPECT_EQ(Identify("SCES-50408", 0x326339BF), EU);
	EXPECT_EQ(Identify("SCES-50408", 0x2D368982), Game::None);
	auto m = Song(US, false);
	auto f = m.Read(US);
	ASSERT_TRUE(f[Valid]);
	EXPECT_EQ(f[Members], 1);
	EXPECT_EQ(f[Rank], 24);
	EXPECT_EQ(f[Score], 316);
	EXPECT_EQ(f[Shown], 0);
	m.Put(0x1c5e080, 80);
	m.Put(0x1c5e040, 1);
	f = m.Read(US);
	ASSERT_TRUE(f[Valid]);
	EXPECT_EQ(f[Rank], 32);
	EXPECT_EQ(f[Score], -3);
	EXPECT_EQ(f[Shown], 1);
	ExpectRejected(m, US, 0x189330, -10000, "no room for the minus");
	ExpectRejected(m, US, 0x189330, 10000, "no room for the plus");
}

TEST(GamePanels, PaRappaChangesOneCounterAtATime)
{
	for (Game game : {US, EU})
	{
		auto m = Song(game, true);
		const u32 display = game == US ? 0x1c5e030 : 0x1c5c030;
		auto f = m.Read(game);
		ASSERT_TRUE(f[Valid]);
		EXPECT_EQ(f[Members], 2);
		EXPECT_EQ(f[Score], 316);
		EXPECT_EQ(f[Shown], 2);
		EXPECT_EQ(f[Points], 202);
		EXPECT_EQ(f[Points + 1], 526);
		EXPECT_EQ(f[Points + 2], 833);
		m.Put(display + 0x14, 0);
		m.Put(display + 0x10, 1);
		f = m.Read(game);
		EXPECT_EQ(f[Score], -3);
		EXPECT_EQ(f[Shown], 1);
		EXPECT_EQ(f[Points], 702);
		ExpectRejected(m, game, display + 0x64, 834, "past the end of the animation");
		for (u32 bad : {0u, 0x18989au, 0x1fffffcu})
			ExpectRejected(m, game, display + 4, bad, "second counter");
	}
}

TEST(GamePanels, PaRappaRejectsStaleOrHiddenCounters)
{
	const auto m = Song(US, false);
	ExpectInvalid(m, EU, "different program");
	ExpectRejected(m, US, 0x3a5ed4, 0, "retry prompt");
	ExpectRejected(m, US, 0x3a5ee4, 0x10d098, "another task");
	ExpectRejected(m, US, 0x191130, 0, "before the numbers are drawn");
	ExpectRejected(m, US, 0x3865c4, 1, "only subtitles");
	ExpectRejected(m, US, 0x189634, 1, "other display");
	ExpectRejected(m, US, 0x1c5e080, 241, "past the last rating");
	ExpectRejected(m, US, 0x1c5e034, 0x1893d0, "two scores in single play");
	ExpectRejected(m, US, 0x1c5e040, 2, "invalid change flag");
	ExpectRejected(m, US, 0x189338, 100000, "six digits");
	ExpectRejected(m, US, 0x189338, s64(-1), "negative total");
	ExpectRejected(m, US, 0x18933c, 1, "upper half of the total");
	for (u32 bad : {0u, 0x18931au, 0x1fffffcu})
		ExpectRejected(m, US, 0x1c5e030, bad, "first counter");
}

TEST(GamePanels, PaRappaMovesOnlyTheModelsInUse)
{
	for (Game game : {US, EU})
	{
		const u32 models = game == US ? 0x194250 : 0x194bb0;
		for (const bool versus : {false, true})
		{
			auto m = Song(game, versus);
			const auto before = m.Read(game);
			OwnDisplay display;
			EXPECT_FALSE(display.Update(game, m.Bytes(), Bit(Item::Rank), false));
			if (!versus)
				EXPECT_FALSE(display.Update(game, m.Bytes(), Bit(Item::Score), false));
			auto expected = m;
			if (versus)
			{
				expected.Put(models + 0x18, 1);
				expected.Put(models + 0x1c, 1);
			}
			else
				expected.Put(models, 1);
			const u32 both = Bit(Item::Rank) | Bit(Item::Score);
			ASSERT_TRUE(display.Update(game, m.Bytes(), both, false));
			EXPECT_EQ(m.Bytes(), expected.Bytes());
			EXPECT_EQ(before, m.Read(game));
			EXPECT_FALSE(display.Update(game, m.Bytes(), both, false));
			EXPECT_TRUE(AfterLoading().Update(game, m.Bytes(), 0, false));
			EXPECT_EQ(m.Bytes(), Song(game, versus).Bytes());
			m.Put(models + 0x1c, 7);
			EXPECT_FALSE(display.Update(game, m.Bytes(), both, false));
		}
	}
}

TEST(GamePanels, PaRappaTakesTheDigitsAndRatingsFromThePlayersGame)
{
	for (Game game : {US, EU})
	{
		GuestMemory m;
		const u32 start = game == US ? 0x1a5780 : 0x1a6bc0;
		m.Put(start + 0x8000, 0x324d4954);
		m.Put(start + 0x5000, 3);
		m.Put(start + 0x1040, 1);
		m.Put(start + 0xe844, 0x80332211);
		ForceChecksum(std::span(m.Bytes()).subspan(start, 0x10040), 0x3a9bcac0);
		auto shots = TexturesInMemory(game, AllParts(game));
		CaptureMain(shots, m.Bytes());
		Collector out;
		EXPECT_NE(PublishTextures(shots, out.Sink()), 0u);
		ASSERT_EQ(out.pictures.size(), 2u);
		EXPECT_EQ(out.pictures[0].name, "digits");
		EXPECT_EQ(out.pictures[0].pixels[0], 0xffffffffu);
		EXPECT_EQ(out.pictures[1].name, "rating");
		EXPECT_EQ(out.pictures[1].pixels[0], 0xff112233u);
		m.Put(start + 0x8000, 0);
		CaptureMain(shots, m.Bytes());
		EXPECT_FALSE(shots[0].captured);
		m.Put(start + 0x8000, 0x324d4954);
		m.Put(start, 1);
		CaptureMain(shots, m.Bytes());
		EXPECT_EQ(PublishTextures(shots, out.Sink()), 0u);
		CaptureMain(shots, std::span(m.Bytes()).first(start));
		EXPECT_EQ(PublishTextures(shots, out.Sink()), 0u);
	}
}
