// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GamePanelTestSupport.h"
#include "GamePanels/GamePanelArt.h"
#include "GamePanels/MSSagaFrame.h"

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::MSSaga;
	constexpr u32 ORDER = 0x1fddb89, MEMBERS = 0x1fddb90, PILOTS = 0x1fde880, SUITS = 0x1fdeda8;

	GuestMemory Formation()
	{
		GuestMemory mem;
		mem.Put<u32>(0x1fdd000, 54321);
		for (u32 i = 0; i < 6; i++)
		{
			mem.Put<u8>(ORDER + i, i);
			const u32 who = 10 - i, pilot = PILOTS + who * 120, suit = SUITS + who * 124;
			const u32 row = MEMBERS + i * 12;
			mem.Put<u8>(row, who);
			mem.Put<u8>(row + 1, 8);
			mem.Put<u16>(row + 2, 11 + i);
			mem.Put<u32>(row + 4, 100 + i);
			mem.Put<u8>(pilot, 'A' + i);
			mem.Put<u8>(pilot + 14, 20 + i);
			mem.Put<u16>(pilot + 20, 60 + i);
			mem.Put<u8>(suit, 'a' + i);
			mem.Put<u8>(suit + 2, 'Z'); // Left over after a rename.
			mem.Put<u8>(suit + 21, 3 + i);
			mem.Put<u16>(suit + 22, 300 + i);
		}
		return mem;
	}
} // namespace

TEST(MSSaga, SwitchWithReserve)
{
	auto mem = Formation();
	const s32 lineup = mem.Read(GAME)[Scene];
	mem.Put<u8>(ORDER + 1, 4);
	mem.Put<u8>(ORDER + 4, 1);
	const Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	const MSSagaView data{f};
	EXPECT_EQ(data.members(), 6);
	EXPECT_EQ(data.credit(), 54321);
	EXPECT_EQ(*data.pilot(1), 'E');
	EXPECT_EQ(*data.suit(1), 'e');
	EXPECT_EQ(data.health(1), 104);
	EXPECT_EQ(data.healthMax(1), 304);
	EXPECT_EQ(data.technique(1), 15);
	EXPECT_EQ(data.techniqueMax(1), 64);
	EXPECT_EQ(data.energy(1), 7);
	EXPECT_EQ(*data.pilot(4), 'B');
	EXPECT_EQ(data.level(4), 21);
	EXPECT_EQ(data.portrait(1), 4);
	EXPECT_EQ(data.portrait(4), 1);
	EXPECT_EQ(f[Face], 0x513240);
	EXPECT_EQ(f[Scene], lineup);
	EXPECT_EQ(f[Points + 60], 0x17161814);
	EXPECT_EQ(f[Points + 62], 0x06050703);
	EXPECT_EQ(f[Points + 63], 0x0804);
	EXPECT_EQ(data.energy(4), 4);
	EXPECT_EQ(f[Points + 50], (305 << 16) | 105);
}

TEST(MSSaga, FaceBelongsToPilot)
{
	auto mem = Formation();
	constexpr u32 entry = 0x730fe4, raster = 0x101000;
	mem.Put<u32>(entry - 4, 0x00400040);
	mem.Put<u32>(entry, raster);
	mem.Put<u32>(raster, raster);
	mem.Put<u32>(raster + 4, 0x200000);
	mem.Put<u32>(raster + 8, 0x300000);
	mem.Put<u32>(raster + 12, 64);
	mem.Put<u32>(raster + 16, 64);
	mem.Put<u32>(raster + 20, 8);
	auto shots = TexturesInMemory(GAME, AllParts(GAME));
	ASSERT_GE(shots.size(), 6u);
	CaptureMain(shots, mem.Bytes());
	EXPECT_FALSE(shots[0].captured); // No verified portrait for pilot 10.
	mem.Put<u8>(MEMBERS, 0);
	CaptureMain(shots, mem.Bytes());
	EXPECT_TRUE(shots[0].captured);
	EXPECT_EQ(shots[0].texture.pixel_crc, 0x197460beu);
	EXPECT_FALSE(shots[1].captured);
	mem.Put<u32>(raster + 16, 128);
	CaptureMain(shots, mem.Bytes());
	EXPECT_FALSE(shots[0].captured);
}

TEST(MSSaga, MenuRaster)
{
	auto mem = Formation();
	constexpr u32 entry = 0x7314a8, raster = 0x101000;
	mem.Put<u32>(entry - 4, 0x00400040);
	mem.Put<u32>(entry, raster);
	mem.Put<u32>(raster, raster);
	mem.Put<u32>(raster + 4, 0x200000);
	mem.Put<u32>(raster + 8, 0x300000);
	mem.Put<u32>(raster + 12, 64);
	mem.Put<u32>(raster + 16, 64);
	mem.Put<u32>(raster + 20, 4);
	auto shots = TexturesInMemory(GAME, AllParts(GAME));
	ASSERT_EQ(shots.size(), 12u);
	CaptureMain(shots, mem.Bytes());
	ASSERT_TRUE(shots[8].captured);
	EXPECT_STREQ(shots[8].texture.name, "digits");
	EXPECT_EQ(shots[8].texture.pixel_crc, 0x86b1e89fu);
	mem.Put<u32>(raster + 20, 8);
	CaptureMain(shots, mem.Bytes());
	EXPECT_FALSE(shots[8].captured);
}

TEST(MSSaga, ShortPartyAndEmptyGauges)
{
	auto mem = Formation();
	mem.Put<u8>(ORDER + 1, 0xff);
	mem.Put<u16>(MEMBERS + 2, 0);
	mem.Put<u32>(MEMBERS + 4, 0);
	const Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Members], 1);
	EXPECT_EQ(f[Points], 300 << 16);
	EXPECT_EQ(f[Points + 1], 60 << 16);
	EXPECT_EQ(f[Points + 10], 0);
}

TEST(MSSaga, IncompleteParty)
{
	auto mem = Formation();
	ExpectRejected<u8>(mem, GAME, ORDER, 0xff, "nobody");
	ExpectRejected<u8>(mem, GAME, ORDER, 6, "bad slot");
	ExpectRejected<u8>(mem, GAME, ORDER, 1, "slot twice");
	ExpectRejected<u8>(mem, GAME, MEMBERS, 11, "bad pilot");
	ExpectRejected<u8>(mem, GAME, MEMBERS, 9, "pilot twice");
	ExpectRejected<s32>(mem, GAME, 0x1fdd000, -1, "credit");
	ExpectRejected<u32>(mem, GAME, MEMBERS + 4, 65536, "health exceeds capacity");
	ExpectRejected<u16>(mem, GAME, MEMBERS + 2, 61, "technique exceeds capacity");
	ExpectRejected<u8>(mem, GAME, PILOTS + 10 * 120, 0, "missing name");
	ExpectRejected<u8>(mem, GAME, SUITS + 10 * 124, 127, "invalid suit name");
	ExpectRejected<u8>(mem, GAME, PILOTS + 10 * 120 + 14, 100, "level");
	ExpectRejected<u8>(mem, GAME, PILOTS + 10 * 120 + 14, 0, "no level");
	mem.Put<u32>(MEMBERS + 4, 0);
	mem.Put<u16>(MEMBERS + 2, 0);
	ExpectRejected<u16>(mem, GAME, SUITS + 10 * 124 + 22, 0, "no health capacity");
	ExpectRejected<u16>(mem, GAME, PILOTS + 10 * 120 + 20, 0, "no technique capacity");
}
