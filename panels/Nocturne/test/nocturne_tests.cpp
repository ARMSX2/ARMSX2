// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GamePanels/NocturneFrame.h"
#include "GamePanelTestSupport.h"

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::Nocturne;
	constexpr u32 TASK = 0x610000, BATTLE = 0x620000, ACTORS = 0x630000, ORDER = 0x640000;
	constexpr u32 PARTY = 0x1200000, HERO = PARTY + 0xa54, HUD = 0x5753a0;

	void Member(GuestMemory& mem, u32 row, u32 fighter, u32 slot, u16 hp, u16 mp, u16 maximum)
	{
		const u32 actor = ACTORS + row * 0xf0, member = HERO + slot * 0xec;
		mem.Put(actor + 0x78, 0x143);
		mem.Put<u16>(actor + 0x90, fighter);
		mem.Put<u16>(ORDER + fighter * 0x80 + 4, slot);
		mem.Put<u16>(member + 6, hp);
		mem.Put<u16>(member + 8, maximum);
		mem.Put<u16>(member + 10, mp);
		mem.Put<u16>(member + 12, 75);
		mem.Put<u32>(HUD + row * 0x18 + 8, hp);
		mem.Put<u32>(HUD + row * 0x18 + 12, mp);
	}

	GuestMemory Fight()
	{
		GuestMemory mem;
		mem.Put(0x55116c, 1);
		mem.Put<u8>(0x55123d, 1);
		mem.Put(0x54e868, TASK - 0x80);
		mem.Put(TASK - 0x80 + 0x3c, TASK);
		mem.Put(TASK + 0x20, 0x3fa);
		mem.Put(TASK + 0x38, BATTLE);
		mem.Put(BATTLE, ACTORS);
		mem.Put(BATTLE + 0x10, ORDER);
		mem.Put(0x54ea20, PARTY);
		mem.Put<u8>(0x5511ab, 0x80);
		mem.Put(0x551fe4, 1);
		mem.Put(0x551fe8, 1);
		Member(mem, 0, 0, 0, 42, 10, 120);
		mem.Put(HUD, 1);
		for (int i = 1; i < 4; i++)
		{
			mem.Put(HUD + i * 0x18 + 8, -1);
			mem.Put(HUD + i * 0x18 + 12, -1);
		}
		return mem;
	}
} // namespace

TEST(GamePanels, NocturneSoloBattleAndHiddenRows)
{
	const GuestMemory mem = Fight();
	const Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Members], 1);
	EXPECT_EQ(f[Selected], 0);
	EXPECT_EQ(f[Points], 120 << 16 | 42);
	EXPECT_EQ(f[Points + 1], 75 << 16 | 10);
	EXPECT_EQ(f[TurnIcons], 0x101);
	ExpectRejected(mem, GAME, 0x55116c, 0, "field");
	ExpectRejected(mem, GAME, 0x55123d, u8(0), "dialogue during a battle");
	ExpectRejected(mem, GAME, TASK + 0x20, 0x3f7, "battle ended with stale rows");
	ExpectRejected(mem, GAME, TASK - 0x80 + 0x3c, TASK - 0x80, "cycle");
	for (u32 where : {0x54e868u, TASK - 0x80 + 0x3c, TASK + 0x38, BATTLE, BATTLE + 0x10, 0x54ea20u})
	{
		for (u32 pointer : {0u, BATTLE + 2, MEMORY_SIZE - 4})
			ExpectRejected(mem, GAME, where, pointer, "bad pointer");
	}
}

TEST(GamePanels, NocturneFollowsBothIndicesEvenWhenAmountsAreIdentical)
{
	GuestMemory mem = Fight();
	Member(mem, 1, 3, 5, 42, 10, 101);
	Member(mem, 2, 1, 15, 42, 10, 123);
	Member(mem, 3, 2, 4, 0, 0, 99);
	mem.Put(HUD, 0);
	mem.Put(0x55118c, 8);
	mem.Put(0x551fe4, 2);
	mem.Put(0x551fe8, 3);
	mem.Put<u16>(HERO + 15 * 0xec + 4, 11);
	mem.Put(0x3e7328 + 11 * 4, 0x710000);
	std::memcpy(&mem.Bytes()[0x710000], "Amber Spirit", 13);
	const Frame f = mem.Read(GAME);
	const NocturneView data{f};
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Members], 4);
	EXPECT_EQ(f[Selected], -1);
	EXPECT_EQ(f[TurnIcons], 0x212);
	EXPECT_EQ(data.maxHealth(1), 101);
	EXPECT_EQ(data.maxHealth(2), 123);
	EXPECT_EQ(data.maxHealth(3), 99);
	EXPECT_EQ(data.letter(2, 11), 't');
	EXPECT_EQ(f[Points + 12], 0x65626d41);
	for (u32 pointer : {0u, 0x710002u, MEMORY_SIZE - 4})
	{
		mem.Put(0x3e7328 + 11 * 4, pointer);
		const Frame no_name = mem.Read(GAME);
		EXPECT_EQ(no_name[Members], 4);
		EXPECT_EQ(no_name[Points + 12], 0);
	}
	mem.Put<u16>(ORDER + 0x80 + 4, 5);
	EXPECT_EQ(mem.Read(GAME)[Members], 3);
	mem.Put<u16>(ORDER + 0x80 + 4, 16);
	EXPECT_EQ(mem.Read(GAME)[Members], 3);
	mem.Put(ACTORS + 0xf0 + 0x78, 1);
	EXPECT_EQ(mem.Read(GAME)[Members], 2);
}

TEST(GamePanels, NocturneChecksTheCachedBarsAndTheirDelay)
{
	GuestMemory mem = Fight();
	ExpectRejected(mem, GAME, HERO + 6, u16(121), "over maximum");
	ExpectRejected(mem, GAME, HERO + 8, u16(1000), "bad maximum");
	ExpectRejected(mem, GAME, HERO + 12, u16(0), "missing maximum");
	ExpectRejected(mem, GAME, HUD + 8, 45, "different HP");
	ExpectRejected(mem, GAME, HUD + 12, 13, "different MP");
	ExpectRejected(mem, GAME, ACTORS + 0x90, u16(4), "enemy index");
	ExpectRejected(mem, GAME, ORDER + 4, u16(4), "missing protagonist");
	mem.Put(HUD + 8, 45);
	mem.Put(HUD + 16, 8);
	mem.Put(HUD + 12, 13);
	mem.Put(HUD + 20, 1);
	const Frame hit = mem.Read(GAME);
	EXPECT_EQ(hit[Points], 120 << 16 | 42);
	EXPECT_EQ(hit[Points + 1], 75 << 16 | 10);
	ExpectRejected(mem, GAME, HUD + 16, 9, "expired delay");
	ExpectRejected(mem, GAME, HUD + 8, 121, "bad cached HP");
	mem.Put(0x551fe4, 3);
	EXPECT_EQ(mem.Read(GAME)[TurnIcons], 0);
	mem.Put(0x551fe8, 9);
	EXPECT_EQ(mem.Read(GAME)[TurnIcons], 0);
	mem.Put(0x551fe8, 4);
	mem.Put<u8>(0x5511ab, 0);
	EXPECT_EQ(mem.Read(GAME)[TurnIcons], 0);
}
