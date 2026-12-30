// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Tekken Tag Tournament's panel.

#include "GamePanels/GamePanelArt.h"
#include "GamePanelTestSupport.h"

#include <cstring>
#include <iomanip>
#include <iterator>

using namespace GamePanelTest;

namespace
{
	struct Disc
	{
		Game game;
		const char* serial;
		u32 crc, gp, mode, no_gauges, teams, fighters, costumes, names;
		u32 bars, left, right, clock, palette;
	};

	constexpr Disc US = {Game::TekkenTag, "SLUS-20001", 0x67454c1e, 0x5fd0f0, 0x43b7f8, 0x8bf006,
		0x440940, 0x879640, 0x415840, 0x5206b8, 0x3c27a4, 0x3c21a8, 0x3c21c4, 0x3c3104, 0x3f4000};
	constexpr Disc EUROPE = {Game::TekkenTagEurope, "SCES-50001", 0xd07e8f35, 0x600ff0, 0x43fb50, 0x8c2f06,
		0x444ca0, 0x87d540, 0x4169c0, 0x5245e8, 0x3c38f4, 0x3c32f8, 0x3c3314, 0x3c4254, 0x3f4000};
	constexpr Disc JAPAN = {Game::TekkenTagJapan, "SLPS-20015", 0x06979f19, 0x5ecff0, 0x43a478, 0x7e2d06,
		0x43f518, 0x79d340, 0x4140c0, 0x5105d8, 0x3c0dac, 0x3c07b0, 0x3c07cc, 0x3c170c, 0x18e700};
	constexpr u32 ENTRY = 0x780000, ALL = Bit(Item::Health) | Bit(Item::Clock) | Bit(Item::Score);

	class TekkenTag : public testing::TestWithParam<Disc>
	{
	protected:
		const Disc p = GetParam();

		GuestMemory Fight(u32 hidden = 0) const
		{
			GuestMemory mem;
			mem.Put<u16>(p.gp - 0x74ce, 8);
			mem.Put<u16>(p.gp - 0x747c, 1);
			mem.Put<u16>(p.gp - 0x7480, 3);
			mem.Put<u32>(p.gp - 0x74c0, 3501);
			mem.Put<u16>(p.fighters, 1);
			mem.Put<u16>(p.fighters + 0x5a, 2);
			mem.Put<u16>(p.fighters + 0xb8a0 + 0x5a, 1);
			for (u32 i = 0; i < 4; i++)
			{
				const u32 fighter = p.teams + 0x30 * i;
				mem.Put(fighter, i);
				mem.Put<u32>(fighter + 4, 2);
				mem.Put<u32>(fighter + 8, 1);
				mem.Put<u32>(fighter + 0xc, 100000 * (i + 1));
				mem.Put<u32>(fighter + 0x10, 100000 * (i + 2));
				mem.Put<u32>(fighter + 0x14, 500000);
				mem.Put(p.costumes + (i * 8 + 2) * 4, ENTRY + 0x10 * i);
				mem.Put<u8>(ENTRY + 0x10 * i + 4, static_cast<u8>(35 + i));
				mem.Put(p.names + (35 + i) * 8, i == 0 ? 75u : 111 + i);
			}
			mem.Put<u32>(p.bars, hidden & Bit(Item::Health) ? 0x2403fe00 : 0x2403001e);
			mem.Put<u32>(p.left, hidden & Bit(Item::Score) ? 0x2405fe00 : 0x2405003c);
			mem.Put<u32>(p.right, hidden & Bit(Item::Score) ? 0x2403fe00 : 0x2403003c);
			mem.Put<u32>(p.clock, hidden & Bit(Item::Clock) ? 0x2407fe00 : 0x24070006);
			return mem;
		}
	};
	INSTANTIATE_TEST_SUITE_P(Discs, TekkenTag, testing::Values(US, EUROPE, JAPAN));
} // namespace

TEST_P(TekkenTag, FollowsEachTagAndCountsTheWinsOfEachSide)
{
	EXPECT_EQ(Identify(p.serial, p.crc), p.game);
	EXPECT_EQ(Identify(p.serial, p.crc ^ 1), Game::None);
	GuestMemory mem = Fight();
	const Frame f = mem.Read(p.game);
	ASSERT_EQ(f[Valid], 1);
	const s32 expected[] = {36, 400, 600, 0, 200, 400, 37, 600, 800, 38, 800, 1000, 3, 2, 1};
	for (u32 i = 0; i < std::size(expected); i++)
		EXPECT_EQ(f[Points + i], expected[i]) << i;

	mem.Put<u16>(p.fighters + 0xb8a0, 1);
	mem.Put<u32>(p.teams + 0x90 + 0xc, 0);
	const Frame ko = mem.Read(p.game);
	ASSERT_EQ(ko[Valid], 1);
	EXPECT_EQ(ko[Points + 6], 38);
	EXPECT_EQ(ko[Points + 7], 0);
	EXPECT_EQ(ko[Points + 8], 0);
	EXPECT_EQ(ko[Points + 9], 37);
}

TEST_P(TekkenTag, IgnoresStaleDataInASoloFight)
{
	GuestMemory mem = Fight();
	mem.Put<u8>(p.mode, 5);
	mem.Put<u32>(p.teams, ~0u);
	mem.Put<u32>(p.teams + 8, 0);
	mem.Put<u32>(p.teams + 0x90 + 8, 0);
	mem.Put<u32>(p.teams + 0x90 + 0xc, ~0u);
	const Frame f = mem.Read(p.game);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Points + 3], -1);
	EXPECT_EQ(f[Points + 4], 0);
	EXPECT_EQ(f[Points + 9], -1);
	EXPECT_EQ(f[Points + 10], 0);
}

TEST_P(TekkenTag, TakesTheTextAndPictureFromTheSameCostume)
{
	GuestMemory mem = Fight();
	constexpr u32 label = ENTRY + 0x200;
	mem.Put(ENTRY + 0x10, label);
	std::memcpy(&mem.Bytes()[label], "SOUTH PAW", 10);
	const Frame f = mem.Read(p.game);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Points], 36);
	EXPECT_EQ(f[Points + 15], 0x54554f53);
	EXPECT_EQ(f[Points + 16], 0x41502048);
	EXPECT_EQ(f[Points + 17], 'W');
	EXPECT_EQ(f[Points + 18], 0);
	mem.Put(ENTRY + 0x10, GamePanelTest::MEMORY_SIZE);
	const Frame no_text = mem.Read(p.game);
	EXPECT_EQ(no_text[Points], 36);
	EXPECT_EQ(no_text[Points + 15], 0);
}

TEST_P(TekkenTag, UsesTheGamesSecondBoundaryAndUnlimitedTime)
{
	GuestMemory mem = Fight();
	const s32 seconds = p.game == Game::TekkenTagEurope ? 60 : 50;
	EXPECT_EQ(mem.Read(p.game)[TimeLeft], seconds - 1);
	mem.Put<u32>(p.gp - 0x74c0, 3502);
	EXPECT_EQ(mem.Read(p.game)[TimeLeft], seconds);
	mem.Put<u8>(p.mode + 0xb, 5);
	EXPECT_EQ(mem.Read(p.game)[TimeLeft], -1);
	mem.Put<u16>(p.gp - 0x74d0, 5);
	EXPECT_EQ(mem.Read(p.game)[TimeLeft], seconds);
	mem.Put<u32>(p.gp - 0x74c0, 0);
	const Frame f = mem.Read(p.game);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[TimeLeft], 0);
}

TEST_P(TekkenTag, RefusesAnIncompleteFight)
{
	GuestMemory mem = Fight();
	const auto reject = [&](u32 where, auto value) {
		SCOPED_TRACE(testing::Message() << std::hex << where << " " << +value);
		decltype(value) previous;
		std::memcpy(&previous, &mem.Bytes()[where], sizeof(previous));
		mem.Put(where, value);
		ExpectInvalid(mem, p.game, "no fight");
		EXPECT_FALSE(OwnDisplay().Update(p.game, mem.Bytes(), ALL, false));
		mem.Put(where, previous);
	};
	reject(p.gp - 0x74ce, u16{3});
	reject(p.gp - 0x747c, u16{0});
	reject(p.no_gauges, u16{1});
	for (const u8 mode : {2, 7, 9})
		reject(p.mode, mode);
	reject(p.gp - 0x74c0, ~0u);
	reject(p.gp - 0x7480, u16{0});
	reject(p.gp - 0x7480, u16{6});
	reject(p.fighters, u16{2});
	reject(p.fighters + 0xb8a0 + 0x5a, u16{4});
	reject(p.teams + 0x30 + 8, 0u);
	reject(p.teams + 8, 2u);
	reject(p.teams, 34u);
	reject(p.teams + 4, 8u);
	reject(p.teams + 0xc, 200001u);
	reject(p.teams + 0x10, 500001u);
	reject(p.teams + 0x14, ~0u);
	for (const u32 bad : {0u, ENTRY + 2, GamePanelTest::MEMORY_SIZE})
		reject(p.costumes + 8, bad);
	reject(ENTRY + 4, u8{39});
	reject(p.names + 35 * 8, 76u);
	reject(p.names + 35 * 8, 115u);
	mem.Put<u32>(p.teams + 0xc, 0);
	mem.Put<u32>(p.teams + 0x10, 0);
	reject(p.teams + 0x14, 99u);
}

TEST_P(TekkenTag, HidesOnlyWhatThePageDrawsAndRestoresIt)
{
	GuestMemory mem = Fight();
	ExpectTheReaderDoesNotNotice(p.game, mem.Bytes());
	OwnDisplay display;
	for (const u32 items : {Bit(Item::Health), Bit(Item::Score), Bit(Item::Clock), ALL})
	{
		EXPECT_TRUE(display.Update(p.game, mem.Bytes(), items, false));
		EXPECT_EQ(mem.Bytes(), Fight(items).Bytes());
	}
	EXPECT_TRUE(AfterLoading().Update(p.game, mem.Bytes(), 0, false));
	EXPECT_EQ(mem.Bytes(), Fight().Bytes());

	ASSERT_TRUE(display.Update(p.game, mem.Bytes(), ALL, false));
	mem.Put<u16>(p.gp - 0x74ce, 3);
	EXPECT_TRUE(display.Update(p.game, mem.Bytes(), ALL, false));
	mem.Put<u16>(p.gp - 0x74ce, 8);
	EXPECT_EQ(mem.Bytes(), Fight().Bytes());
	ExpectItemsComeBackWithout(p.game, mem.Bytes(), p.clock, 1);
	for (const u32 at : {p.bars, p.left, p.right, p.clock})
	{
		GuestMemory changed = Fight();
		changed.Put<u32>(at, 1);
		EXPECT_FALSE(OwnDisplay().Update(p.game, changed.Bytes(), ALL, false)) << at;
	}
}

TEST_P(TekkenTag, RequiresTheFightsOwnSheetAndPalettes)
{
	auto shots = TexturesInMemory(p.game, AllParts(p.game));
	ASSERT_EQ(shots.size(), 8u);
	EXPECT_TRUE(NeedsGraphicsMemory(shots));
	EXPECT_EQ(shots.front().texture.palette.address, p.palette + 0x3000);
	for (const auto& shot : shots)
	{
		EXPECT_EQ(shot.texture.layout, Layout::HighTopLocal);
		EXPECT_NE(shot.texture.pixel_crc, 0u);
		EXPECT_NE(shot.texture.palette_crc, 0u);
	}
	CaptureGraphics(shots, std::vector<u8>(0x400000));
	EXPECT_EQ(PublishTextures(shots, [](const auto&...) { return true; }), 0u);
}
