// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Ultraman Fighting Evolution Rebirth's panel.

#include "GamePanels/GamePanelArt.h"
#include "GamePanelTestSupport.h"

#include <iterator>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::Ultraman;
	constexpr u32 FIGHT = 0x600000, COCKPIT = 0x700000, BARS = 0x704000, NAMES = 0x705000, TIMER = 0x706000;
	constexpr u32 PARTS[] = {BARS, NAMES, TIMER};

	GuestMemory Match(u32 moved = 0)
	{
		GuestMemory mem;
		mem.Put(0x314d40, FIGHT);
		mem.Put(FIGHT, 0x357c80u);
		mem.Put(FIGHT + 0x23ec, 0x31417cu);
		mem.Put(FIGHT + 0xf0, 16u);
		mem.Put(FIGHT + 0xb4, 20u);
		mem.Put(FIGHT + 0x1ba0, 3329u);
		mem.Put(FIGHT + 0x1ba4, 110u);
		mem.Put(FIGHT + 0x1afc, COCKPIT);
		mem.Put(COCKPIT, 0x3581e0u);
		mem.Put(COCKPIT + 0x10, FIGHT + 0x1adc);
		mem.Put<u8>(COCKPIT + 0x30, 1);
		mem.Put(COCKPIT + 0x38, FIGHT);
		for (u32 i = 0; i < 3; i++)
		{
			constexpr u32 table[] = {0x3582d0, 0x358210, 0x358310};
			mem.Put(COCKPIT + 0x5c + 4 * i, PARTS[i]);
			mem.Put(PARTS[i], table[i]);
			mem.Put(PARTS[i] + 8, FIGHT);
			mem.Put<u8>(PARTS[i] + 12, 1);
		}
		mem.Put(BARS + 0x10, 3u);
		for (u32 i = 0; i < 2; i++)
		{
			const u32 player = PLAYER + i * 0x3000;
			mem.Put(0x31417c + 4 * i, player);
			mem.Put(player, i);
			mem.Put(player + 8, i);
			mem.Put(player + 0x8e4, 450 + i * 600);
			mem.Put(BARS + 0x18 + 4 * i, 481.75f + i * 600);
			mem.Put(BARS + 0x20 + 4 * i, i * 0.5f);
			mem.Put(BARS + 0x40 + 4 * i, 478 + i * 600);
			mem.Put(BARS + 0x48 + 4 * i, 1 + i * 2);
			mem.Put(0x32c920 + i * 16, i);
			mem.Put(0x32c924 + i * 16, ~0u);
			mem.Put(0x32c698 + i * 24, 20 + i * 40);
			mem.Put(0x32c69c + i * 24, 32u);
			mem.Put(0x32c6a0 + i * 24, 40u);
			mem.Put(0x32c6a4 + i * 24, 16u);
		}
		mem.Put<u8>(BARS + 0x53, 1);
		const bool bars = moved & Bit(Item::Health);
		mem.Put(0x248338, bars ? 0xafa00058u : 0xafb50058u);
		mem.Put(0x24843c, bars ? 0xafa00058u : 0xafb40058u);
		mem.Put(0x24a0b0, bars ? 0xafa00058u : 0xafae0058u);
		mem.Put(0x24a374, bars ? 0xafa00058u : 0xafac0058u);
		for (u32 address : {0x24a4c0, 0x24a5e8, 0x24a67c})
			mem.Put(address, bars ? 0xafa00058u : 0xafad0058u);
		mem.Put(0x24a754, bars ? 0xafa00058u : 0xafaf0058u);
		mem.Put(0x24a810, bars ? 0xafa00058u : 0xafa20058u);
		mem.Put(0x24abb8, moved & Bit(Item::Clock) ? 0xafa00058u : 0xafb20058u);
		return mem;
	}
} // namespace

TEST(Ultraman, ReadsBothSidesAndThePiecesOfTheirNames)
{
	EXPECT_EQ(Identify("SLPS-25529", 0x4e811100), GAME);
	EXPECT_EQ(Identify("SLPS-25529", 0x4e811101), Game::None);
	GuestMemory mem = Match();
	mem.Put(0x32c924, 1u);
	mem.Put(0x32c928, 1u);
	mem.Put(0x32c92c, 0u);
	const Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[TimeLeft], 110);
	EXPECT_EQ(f[Health], 450);
	EXPECT_EQ(f[FoeHealth], 1050);
	const s32 expected[] = {481, 1, 0, 0, 0x282014, 0x28203c, 0x28203c, 0x282014,
		1081, 3, 63, 2, 0x28203c, 0, 0, 0, 3, 3};
	for (u32 i = 0; i < std::size(expected); i++)
		EXPECT_EQ(f[Points + i], expected[i]) << i;

	mem.Put<u8>(PLAYER + 0x7ce, 1);
	mem.Put<u8>(BARS + 0x50, 1);
	mem.Put(BARS + 0x40, 8u);
	const Frame held = mem.Read(GAME);
	EXPECT_EQ(held[Health], 8);
	EXPECT_EQ(held[Points + 3], 1);
	mem.Put(FIGHT + 0x18, 1u);
	mem.Put<u8>(0x3054c2, 1);
	mem.Put(FIGHT + 0x1ba0, 1799u);
	mem.Put(FIGHT + 0x1ba4, 59u);
	EXPECT_EQ(mem.Read(GAME)[Points + 17], 2);
	mem.Put<u8>(TIMER + 0xc, 0);
	EXPECT_EQ(mem.Read(GAME)[Points + 17], 4);
	mem.Put(FIGHT + 0x1ba0, 1800u);
	mem.Put(FIGHT + 0x1ba4, 60u);
	EXPECT_EQ(mem.Read(GAME)[Points + 17], 3);
}

TEST(Ultraman, RefusesMenusMissingPartsAndInvalidRanges)
{
	GuestMemory mem = Match();
	const auto reject = [&](u32 where, auto value) {
		SCOPED_TRACE(where);
		decltype(value) previous;
		std::memcpy(&previous, &mem.Bytes()[where], sizeof(previous));
		mem.Put(where, value);
		ExpectInvalid(mem, GAME, "not a complete pair of gauges");
		EXPECT_FALSE(OwnDisplay().Update(GAME, mem.Bytes(), ~0u, false));
		mem.Put(where, previous);
	};
	for (u32 bad : {0u, PLAYER + 2, GamePanelTest::MEMORY_SIZE})
	{
		for (u32 where : {0x314d40u, FIGHT + 0x1afc, COCKPIT + 0x5c, COCKPIT + 0x60, COCKPIT + 0x64, 0x31417cu, 0x314180u})
			reject(where, bad);
	}
	reject(FIGHT, 0u);
	reject(FIGHT + 0x23ec, 0u);
	reject(FIGHT + 0xf0, 15u);
	reject(FIGHT + 0xb4, 21u);
	reject(FIGHT + 0xcd, u8{1});
	reject(0x3054c2, u8{1});
	for (u32 mode : {5u, 6u, 7u, 8u})
		reject(FIGHT + 0x18, mode);
	reject(COCKPIT, 0u);
	reject(COCKPIT + 0x10, FIGHT);
	reject(COCKPIT + 0x30, u8{0});
	reject(COCKPIT + 0x38, FIGHT + 4);
	for (u32 part : PARTS)
	{
		reject(part, 0u);
		reject(part + 8, FIGHT + 4);
	}
	reject(BARS + 12, u8{0});
	reject(NAMES + 12, u8{0});
	reject(FIGHT + 0x1ba4, 111u);
	reject(BARS + 0x10, 0u);
	reject(BARS + 0x10, 5u);
	reject(PLAYER, 1u);
	reject(PLAYER + 8, 29u);
	reject(0x32c920, ~0u);
	reject(0x32c920, 27u);
	reject(0x32c698, 217u);
	reject(0x32c69c, 113u);
	reject(0x32c6a0, 0u);
	reject(0x32c6a0, 97u);
	reject(0x32c6a4, 17u);
	reject(PLAYER + 0x8e4, 1537u);
	reject(BARS + 0x18, NOT_A_NUMBER);
	reject(BARS + 0x18, -1.0f);
	reject(BARS + 0x18, 1537.0f);
	reject(BARS + 0x20, NOT_A_NUMBER);
	reject(BARS + 0x20, -0.01f);
	reject(BARS + 0x20, 1.01f);
	reject(BARS + 0x48, 0u);
	reject(BARS + 0x48, 4u);
	mem.Put(FIGHT + 0x1ba0, 5430u);
	reject(FIGHT + 0x1ba4, 181u);
}

TEST(Ultraman, ChangesOnlySpriteOpacityAndRestoresItOnPause)
{
	auto mem = Match();
	ExpectTheReaderDoesNotNotice(GAME, mem.Bytes());
	OwnDisplay display;
	const u32 both = Bit(Item::Health) | Bit(Item::Clock);
	for (u32 items : {Bit(Item::Health), Bit(Item::Clock), both})
	{
		ASSERT_TRUE(display.Update(GAME, mem.Bytes(), items, false));
		EXPECT_EQ(mem.Bytes(), Match(items).Bytes());
	}
	mem.Put<u8>(FIGHT + 0xcd, 1);
	ASSERT_TRUE(display.Update(GAME, mem.Bytes(), both, false));
	auto paused = Match();
	paused.Put<u8>(FIGHT + 0xcd, 1);
	EXPECT_EQ(mem.Bytes(), paused.Bytes());
	auto loaded = Match(both);
	AfterLoading().PutBack(GAME, loaded.Bytes());
	EXPECT_EQ(loaded.Bytes(), Match().Bytes());
}

TEST(Ultraman, LeavesAnUnrecognizedSpriteRoutineAlone)
{
	auto mem = Match();
	mem.Put(0x24a67c, 0);
	const auto before = mem.Bytes();
	EXPECT_FALSE(OwnDisplay().Update(GAME, mem.Bytes(), ~0u, false));
	EXPECT_EQ(mem.Bytes(), before);
}

TEST(Ultraman, FollowsTheTransferListsAndRejectsUnverifiedArt)
{
	GuestMemory mem = Match();
	for (u32 i = 0; i < 3; i++)
	{
		const u32 sheet = 0x900000 + i * 0x20000;
		mem.Put(PARTS[i] + 4, sheet);
		mem.Put(sheet + 0x40, sheet + 0x1000);
		mem.Put(sheet + 0x48, sheet + 0x4000);
	}
	auto shots = TexturesInMemory(GAME, AllParts(GAME));
	ASSERT_EQ(shots.size(), 9u);
	EXPECT_FALSE(NeedsGraphicsMemory(shots));
	CaptureMain(shots, mem.Bytes());
	constexpr u32 index[] = {1, 2, 3, 4, 5, 1, 3, 2, 4};
	for (u32 i = 0; i < shots.size(); i++)
	{
		const u32 sheet = i < 5 ? 0x900000 : i == 5 ? 0x920000 : 0x940000;
		const Texture& t = shots[i].texture;
		EXPECT_TRUE(shots[i].captured);
		EXPECT_EQ(t.layout, Layout::Linear);
		EXPECT_EQ(t.pixels.address, sheet + 0x4070);
		EXPECT_EQ(t.palette.address, sheet + 0x1070 + index[i] * (i < 5 ? 0x470 : 0xb0));
		EXPECT_NE(t.pixel_crc, 0u);
		EXPECT_NE(t.palette_crc, 0u);
	}
	EXPECT_EQ(PublishTextures(shots, [](const auto&...) { return true; }), 0u);
	for (u32 where : {BARS + 4, 0x900040u, 0x900048u, FIGHT + 0x1afc})
	{
		for (u32 bad : {0u, PLAYER + 2, GamePanelTest::MEMORY_SIZE})
		{
			GuestMemory copy = mem;
			copy.Put(where, bad);
			CaptureMain(shots, copy.Bytes());
			EXPECT_FALSE(shots[0].captured);
		}
	}
}
