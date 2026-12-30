// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GamePanels/GamePanelArt.h"
#include "GamePanelTestSupport.h"

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::TekkenFour;
	constexpr u32 BARS = Bit(Item::Health) | Bit(Item::Clock), MARKS = Bit(Item::Score);
	constexpr u32 LEFT = 0x2a9660, RIGHT = 0x2aa580;
	constexpr u32 WORDS[][3] = {
		{0x1f1934, 0x24070220, 0x2407e000},
		{0x1f1960, 0x24070230, 0x2407e000},
		{0x1f1994, 0x24070230, 0x2407e000},
		{0x1f19c4, 0x24050220, 0x2405e000},
		{0x1f19e4, 0x24070240, 0x2407e000},
		{0x1f1a10, 0x24070240, 0x2407e000},
		{0x1f07b4, 0x1040005b, 0x1000005b},
		{0x1f1dc8, 0x24070390, 0x2407e000},
		{0x1f1e0c, 0x24070390, 0x2407e000},
		{0x1f0e00, 0x2415003b, 0x2415fe00},
		{0x1f1394, 0x00073900, 0x2407e000},
	};

	GuestMemory Fight(u32 hidden = 0)
	{
		GuestMemory m;
		m.Put(0x3b6438, 4u);
		m.Put(0x3b6444, 13u);
		m.Put(0x3b5f30, 5u);
		m.Put(0x3b6458, 1u);
		m.Put(0x3b648c, 1u);
		m.Put(0x3b61fc, 2u);
		m.Put(0x3b6474, 3u);
		m.Put(0x3b3b1c, 2879u);
		m.Put(0x2a94d0, LEFT);
		m.Put(0x2a94d4, RIGHT);
		m.Put<u16>(LEFT + 0x48, 11);
		m.Put<u16>(RIGHT + 0x48, 42);
		m.Put(0x311658 + 11 * 32, 6u);
		m.Put(0x311658 + 42 * 32, 9u);
		m.Put(0x333400 + 6 * 16, 2u);
		m.Put(0x333400 + 9 * 16, 22u);
		m.Put(LEFT + 0x6a4, 0x360000u);
		m.Put(LEFT + 0x6a8, 0x900000u);
		m.Put(RIGHT + 0x6a4, 0xa50000u);
		m.Put(RIGHT + 0x6a8, 0xa50000u);
		m.Put(0x3ed5b8, 1u);
		m.Put(0x3ed5d4, 2u);
		m.Put(0x3216d0 + 6 * 4, 0x320000u);
		std::memcpy(&m.Bytes()[0x320000], "ABCDEFGHIJK", 12);
		for (const auto& [at, on, off] : WORDS)
		{
			const u32 items = at == 0x1f0e00 || at == 0x1f1394 ? MARKS : BARS;
			m.Put(at, (hidden & items) == items ? off : on);
		}
		return m;
	}
} // namespace

TEST(TekkenFour, FollowsCostumesAndCountsTheMarkersThatHaveLitUp)
{
	EXPECT_EQ(Identify("SLPS-25100", 0x26173f9a), GAME);
	EXPECT_EQ(Identify("SLPS-25100", 0x26173f9b), Game::None);
	GuestMemory m = Fight();
	const Frame f = m.Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[TimeLeft], 47);
	const s32 expected[] = {3, 2, 375, 1, 22, 1000, 2, 0x44434241, 0x48474645, 0x4a49, 0, 0, 0};
	for (u32 i = 0; i < 13; i++)
		EXPECT_EQ(f[Points + i], expected[i]) << i;

	m.Put(0x2a8c70, 2u);
	m.Put(0x3b3b1c, 2880u);
	m.Put(LEFT + 0x6a4, 0u);
	m.Put(0x3ed5d4, 3u);
	m.Put(0x3216d0 + 6 * 4, 1u);
	const Frame ko = m.Read(GAME);
	ASSERT_EQ(ko[Valid], 1);
	EXPECT_EQ(ko[TimeLeft], 48);
	EXPECT_EQ(ko[Points + 2], 0);
	EXPECT_EQ(ko[Points + 6], 3);
	EXPECT_EQ(ko[Points + 7], 0);
	m.Put(0x3b3b1c, 0u);
	EXPECT_EQ(m.Read(GAME)[TimeLeft], 0);
	m.Put(0x3b3b50, 1u);
	m.Put(0x3b6474, 5u);
	EXPECT_EQ(m.Read(GAME)[TimeLeft], -1);
	EXPECT_EQ(m.Read(GAME)[Points], 5);
}

TEST(TekkenFour, DrawsOnlyActiveDamageBeyondTheCurrentLife)
{
	GuestMemory m = Fight();
	m.Put(RIGHT + 0x6a4, 0u);
	const auto hit = [&](u32 slot, u32 side, u32 state, u32 edge, float alpha) {
		const u32 at = 0x3ed5f0 + slot * 0x80;
		m.Put(at, side);
		m.Put(at + 4, state);
		m.Put(at + 0x50 + side * 8, edge);
		m.Put(at + 0x70, alpha);
	};
	hit(0, 0, 1, 952, 1.0f);
	hit(1, 1, 0, 0, 1.0f);
	hit(2, 0, 1, 2856, 1.0f);
	hit(3, 1, 2, 4096, 0.5f);
	hit(4, 1, 2, 0, NOT_A_NUMBER);
	hit(5, 2, 2, 0, 0.5f);
	hit(127, 1, 2, 1904, 0.5f);
	const Frame f = m.Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	ASSERT_EQ(f[Points + 13], 2);
	EXPECT_EQ(f[Crowd], 0);
	EXPECT_EQ(f[Crowd + 1], 750);
	EXPECT_EQ(f[Crowd + 2], 255);
	EXPECT_EQ(f[Crowd + 3], 1);
	EXPECT_EQ(f[Crowd + 4], 500);
	EXPECT_EQ(f[Crowd + 5], 128);
}

TEST(TekkenFour, RejectsMenusOtherLayoutsAndBrokenRecords)
{
	GuestMemory m = Fight();
	const auto reject = [&](u32 at, auto value) {
		SCOPED_TRACE(testing::Message() << at << " = " << value);
		decltype(value) before;
		std::memcpy(&before, &m.Bytes()[at], sizeof(value));
		m.Put(at, value);
		ExpectInvalid(m, GAME, "no gauges");
		EXPECT_FALSE(OwnDisplay().Update(GAME, m.Bytes(), BARS | MARKS, false));
		m.Put(at, before);
	};
	for (const u32 mode : {1u, 4u, 7u, 8u, 9u, 10u})
		reject(0x2a8c70, mode);
	reject(0x3b6438, 6u);
	reject(0x3b6444, 12u);
	reject(0x3b5f30, 21u);
	reject(0x3b5f30, 31u);
	reject(0x3b6458, 0u);
	reject(0x3b648c, 0u);
	reject(0x3b61fc, 1u);
	reject(0x2af208, 1u);
	reject(0x2ac910, 1u);
	reject(0x3b3b1c, 5941u);
	reject(0x3b3b50, 2u);
	reject(0x3b6474, 0u);
	reject(0x3b6474, 6u);
	reject(0x2a94d0, RIGHT);
	reject(0x2a94d4, 0u);
	reject(LEFT + 0x48, u16{112});
	reject(0x311658 + 42 * 32, 24u);
	reject(0x333400 + 6 * 16, 23u);
	reject(LEFT + 0x6a4, 0x900001u);
	reject(RIGHT + 0x6a8, ~0u);
	reject(0x3ed5d4, 4u);
	m.Put(LEFT + 0x6a4, 0u);
	reject(LEFT + 0x6a8, 0u);
}

TEST(TekkenFour, KeepsTheClockWithItsFrameAndRestoresOnPause)
{
	GuestMemory m = Fight();
	ExpectTheReaderDoesNotNotice(GAME, m.Bytes());
	OwnDisplay display;
	EXPECT_FALSE(display.Update(GAME, m.Bytes(), Bit(Item::Clock), false));
	EXPECT_FALSE(display.Update(GAME, m.Bytes(), Bit(Item::Health), false));
	for (const u32 items : {MARKS, BARS, BARS | MARKS})
	{
		EXPECT_TRUE(display.Update(GAME, m.Bytes(), items, false));
		EXPECT_EQ(m.Bytes(), Fight(items).Bytes());
	}
	m.Put(0x3b648c, 0u);
	EXPECT_TRUE(display.Update(GAME, m.Bytes(), BARS | MARKS, false));
	m.Put(0x3b648c, 1u);
	EXPECT_EQ(m.Bytes(), Fight().Bytes());
	m = Fight(BARS | MARKS);
	EXPECT_TRUE(AfterLoading().Update(GAME, m.Bytes(), 0, false));
	EXPECT_EQ(m.Bytes(), Fight().Bytes());
	for (const auto& word : WORDS)
	{
		m.Put(word[0], 1u);
		EXPECT_FALSE(OwnDisplay().Update(GAME, m.Bytes(), BARS | MARKS, false)) << word[0];
		m.Put(word[0], word[1]);
	}
}

TEST(TekkenFour, RequiresBothChecksumsForEachPicture)
{
	auto shots = TexturesInMemory(GAME, AllParts(GAME));
	ASSERT_EQ(shots.size(), 6u);
	EXPECT_FALSE(NeedsGraphicsMemory(shots));
	for (const auto& shot : shots)
	{
		EXPECT_NE(shot.texture.pixel_crc, 0u);
		EXPECT_NE(shot.texture.palette_crc, 0u);
		EXPECT_EQ(shot.texture.layout, Layout::Linear);
	}
	CaptureMain(shots, Fight().Bytes());
	EXPECT_EQ(PublishTextures(shots, [](const auto&...) { return true; }), 0u);
}
