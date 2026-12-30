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

TEST(GamePanels, NocturneAutoMapTracksTheSelectedFloorAndHidesUnexploredRooms)
{
	GuestMemory mem;
	constexpr u32 admin = 0x600000, draw = TASK + 0x80, sections = 0x680000;
	constexpr u32 rooms = 0x690000, origin = 0x6a0000, icons = 0x6b0000, bounds = 0x6c0000;
	constexpr u32 visited = PARTY + 0xfc58 + 5 * 256;
	mem.Put(0x54e850, TASK);
	mem.Put(TASK + 0x20, 2);
	mem.Put(TASK + 0x38, admin);
	mem.Put<u8>(admin + 9, 0xff);
	mem.Put(0x54e868, draw);
	mem.Put(draw + 0x20, 0x2b0a);
	mem.Put(draw + 0x30, 0x1250c0);
	mem.Put(0x54eb84, 4);
	mem.Put(0x2fc0e8, 1);
	mem.Put(0x54ea20, PARTY);
	mem.Put<u8>(PARTY + 0xa40, 3);
	mem.Put<u8>(PARTY + 0xa41, 8);
	mem.Put(HERO, 7);
	Member(mem, 0, 0, 0, 20, 10, 30);
	mem.Put(0x2fbf84, 15);
	mem.Put(0x54ee50, 15);
	mem.Put(0x2fbfe4, 2);
	mem.Put(0x54ee64, sections);
	mem.Put(0x54ee68, 1);
	mem.Put(sections - 8, sections);
	mem.Put(sections - 4, 1);
	mem.Put(sections + 4, rooms);
	mem.Put(sections + 8, 3);
	mem.Put(sections + 16, origin);
	mem.Put(origin, -500.f);
	mem.Put(origin + 8, 100.f);
	mem.Put(0x2fc080, 200.f);
	mem.Put(0x2fc088, 50.f);
	mem.Put(0x2fc0a4, -90.f);
	mem.Put(0x54ea64, 105.f);
	std::memcpy(&mem.Bytes()[0x30a670 + 15 * 26], "Town ", 6);
	mem.Put(0x30fbd0 + 28, 0x2000f);
	std::memcpy(&mem.Bytes()[0x30fbd0 + 32], "Hall", 5);
	mem.Put(visited, 5);
	for (u32 i = 0; i < 3; i++)
	{
		mem.Put(rooms + i * 28 + 4, i);
		mem.Put(rooms + i * 28 + 16, i == 2 ? 0 : 1);
		mem.Put(rooms + i * 28 + 20, bounds + i * 32);
		mem.Put(rooms + i * 28 + 24, bounds + i * 32 + 16);
		mem.Put(bounds + i * 32, -600.f);
		mem.Put(bounds + i * 32 + 16, 100.f + 300.f * i);
		mem.Put(bounds + i * 32 + 24, 400.f);
	}
	mem.Put(rooms + 8, icons);
	mem.Put(rooms + 12, 1);
	mem.Put(icons, 1);
	mem.Put(icons + 4, origin);
	const Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Members], 1);
	EXPECT_EQ(f[Points + 35], 9);
	EXPECT_EQ(f[Points + 20], 3 | (270 << 2) | (1 << 11) | (1 << 19));
	EXPECT_EQ(f[Points + 21], Point(-150, -300));
	EXPECT_EQ(f[Points + 22], 0x6e776f54);
	EXPECT_EQ(f[Points + 29], 0x6c6c6148);
	EXPECT_EQ(f[Crowd], Point(-400, -600));
	EXPECT_EQ(f[Crowd + 1], 100);
	EXPECT_EQ(f[Crowd + 320], Point(-100, -500));
	EXPECT_EQ(f[Crowd + 368], 1);
	EXPECT_EQ(f[Crowd + 374], 285);
	EXPECT_EQ(f[Crowd + 375], (64 << 8) | 1);
	mem.Put<u8>(PARTY + 0x1924, 4);
	mem.Put(PARTY + 0x1914, 0x05050400);
	Member(mem, 1, 1, 4, 50, 3, 110);
	Member(mem, 2, 2, 5, 61, 8, 90);
	mem.Put<u8>(HERO + 4 * 0xec, 1);
	mem.Put<u8>(HERO + 5 * 0xec, 3);
	const Frame summoned = mem.Read(GAME);
	EXPECT_EQ(summoned[Members], 2);
	EXPECT_EQ(summoned[Points + 5], 90 << 16 | 61);
	ExpectRejected(mem, GAME, admin + 9, u8(6), "white transition with resident map");
	ExpectRejected(mem, GAME, draw + 0x30, 0, "inactive field");
	ExpectRejected(mem, GAME, 0x54eb80, 2, "battle");
	ExpectRejected(mem, GAME, sections - 4, 2, "inconsistent section count");
	ExpectRejected(mem, GAME, sections + 8, 65, "out of exploration mask");
	ExpectRejected(mem, GAME, visited, 4, "no explored rooms on this floor");
	ExpectRejected(mem, GAME, 0x2fc080, std::numeric_limits<float>::quiet_NaN(), "invalid position");
	constexpr u32 model = 0x700000, root = model + 32, door = root + 160;
	constexpr u32 parts = 0x710000, packet = 0x720000;
	mem.Put(sections + 12, model);
	mem.Put(model, root - 16);
	mem.Put(root - 16, 3);
	mem.Put(door + 12, 1);
	mem.Put(door + 32, -300.f);
	mem.Put(door + 68, parts - 16);
	mem.Put(parts - 16, parts);
	mem.Put(parts, 2);
	mem.Put(parts + 8, parts + 16);
	mem.Put<u16>(parts + 22, 1);
	mem.Put(parts + 24, packet);
	mem.Put<u16>(packet + 26, 0x6804);
	mem.Put(packet + 36, 300.f);
	mem.Put(packet + 72, 400.f);
	const Frame marked = mem.Read(GAME);
	EXPECT_EQ(marked[Crowd + 321], Point(-350, -300));
	EXPECT_EQ(marked[Crowd + 368], 0xd1);
	mem.Put(visited, 7);
	EXPECT_EQ(NocturneView{mem.Read(GAME)}.rooms(), 2);
	mem.Put(0x54ee60, 1);
	mem.Put(0x54ee78, 1);
	const Frame lower = mem.Read(GAME);
	EXPECT_EQ(lower[Points + 20], 1 | (1 << 11));
	EXPECT_EQ(lower[Crowd + 1], 700);

	mem.Put(0x2fc040, 1);
	mem.Put(0x551520, 100);
	mem.Put(0x54ef54, 80);
	mem.Put<u16>(PARTY + 0x1cf8, 33);
	EXPECT_EQ(mem.Read(GAME)[Crowd + 375], (104 << 8) | 1);
	mem.Put<u16>(0x3bade0 + 420 + 26, 100);
	EXPECT_EQ(mem.Read(GAME)[Crowd + 375], (80 << 8) | 2);
	mem.Put<u16>(PARTY + 0x1cf8, 34);
	EXPECT_EQ(mem.Read(GAME)[Crowd + 375], (80 << 8) | 3);
	mem.Put<u16>(PARTY + 0x1cf8, 67);
	EXPECT_EQ(mem.Read(GAME)[Crowd + 375], (80 << 8) | 4);
}

TEST(GamePanels, NocturneTargetBannerAndAnalyzeHonorSeparateVisibilityRules)
{
	GuestMemory mem = Fight();
	constexpr u32 actor = ACTORS + 6 * 0xf0, entry = ORDER + 4 * 0x80;
	constexpr u32 enemies = 0x660000, enemy = enemies + 0xec;
	constexpr u32 task = TASK + 0x80, help = 0x670000;
	constexpr u32 kind = 70, type = 0x3497c0 + 60 * kind;
	mem.Put(BATTLE + 8, enemies);
	mem.Put(actor + 0x78, 0x24f);
	mem.Put<u16>(actor + 0x90, 4);
	mem.Put(entry, 3);
	mem.Put<u16>(entry + 4, 1);
	mem.Put(enemy, 0x23);
	mem.Put<u16>(enemy + 4, kind);
	mem.Put<u16>(enemy + 6, 100);
	mem.Put<u16>(enemy + 8, 120);
	mem.Put<u16>(enemy + 10, 15);
	mem.Put<u16>(enemy + 12, 20);
	mem.Put<u16>(enemy + 20, 19);
	mem.Put<u8>(type + 4, 2);
	mem.Put<u16>(type + 14, 9);
	mem.Put<u16>(type + 22, 33);
	mem.Put(0x3e7328 + kind * 4, 0x700000);
	mem.Put(0x3e7930 + 2 * 4, 0x700020);
	mem.Put(0x3e7a70 + 9 * 4, 0x700040);
	mem.Put(0x3e83f0 + 33 * 4, 0x700080);
	std::memcpy(&mem.Bytes()[0x700000], "Owl", 4);
	std::memcpy(&mem.Bytes()[0x700020], "Bird", 5);
	std::memcpy(&mem.Bytes()[0x700040], "Weak:air", 9);
	std::memcpy(&mem.Bytes()[0x700080], "Gust", 5);

	mem.Put(TASK + 0x3c, task);
	mem.Put(task + 0x20, 0x3f9);
	mem.Put(task + 0x30, 0x289630);
	mem.Put(task + 0x38, help);
	mem.Put(help + 4, 0x700020);
	mem.Put(help + 8, 0x700000);
	EXPECT_EQ(mem.Read(GAME)[Points + 39], 0);
	mem.Put(actor + 0x80, 8);
	mem.Put<u16>(HERO + 0x38, 1);
	mem.Put<u16>(HERO + 0x3a, 33);
	const Frame target = mem.Read(GAME);
	EXPECT_EQ(target[Crowd + 32], 0x74737547);
	EXPECT_EQ(target[Points + 39], 0x6c774f);
	EXPECT_EQ(target[Points + 43], 0x64726942);
	EXPECT_EQ(target[Points + 36], 0);
	EXPECT_EQ(target[Points + 37], 0);
	EXPECT_EQ(target[Points + 45], 0);
	EXPECT_EQ(target[Crowd], 0);
	mem.Put(help + 8, 0x700080);
	EXPECT_EQ(mem.Read(GAME)[Points + 39], 0);

	mem.Put(0x551220, 3);
	mem.Put(0x55122c, enemy);
	const Frame card = mem.Read(GAME);
	EXPECT_EQ(card[Points + 36], 1 | (19 << 8) | (1 << 16));
	EXPECT_EQ(card[Points + 37], (120 << 16) | 100);
	EXPECT_EQ(card[Points + 38], (20 << 16) | 15);
	EXPECT_EQ(card[Points + 45], 0x6b616557);
	EXPECT_EQ(card[Crowd], 0x74737547);
	mem.Put<u8>(0x3dc9b8 + kind, 0x79);
	mem.Put<u8>(0x55123d, 0);
	const Frame masked = mem.Read(GAME);
	EXPECT_EQ(masked[Valid], 1);
	EXPECT_EQ(masked[Members], 1);
	mem.Put<u8>(0x55123d, 1);
	EXPECT_EQ(masked[Points + 36], 1);
	EXPECT_EQ(masked[Points + 37], 0);
	EXPECT_EQ(masked[Points + 38], 0);
	EXPECT_EQ(masked[Points + 39], 0x6c774f);
	EXPECT_EQ(masked[Points + 43], 0x64726942);
	EXPECT_EQ(masked[Points + 45], 0);
	EXPECT_EQ(masked[Crowd], 0);
	mem.Put(0x55122c, enemies);
	EXPECT_EQ(mem.Read(GAME)[Points + 36], 0);
	mem.Put(0x55122c, enemy);
	mem.Put(0x551220, 5);
	EXPECT_EQ(mem.Read(GAME)[Points + 36], 0);
}

TEST(GamePanels, NocturneRestoresDrawsOnDialogueAndWhenThePageCloses)
{
	GuestMemory mem = Fight();
	mem.Put<u8>(PARTY + 0xa40, 1);
	mem.Put(0x1e9bd4, 0x10400401);
	mem.Put(0x14a590, 0x44130800);
	mem.Put(0x14cdb4, 0x44130800);
	mem.Put(0x282694, 0x0c09eac4);
	mem.Put(0x2826ac, 0x0c09ea90);
	for (u32 at : {0x282750, 0x282784, 0x27c52c, 0x27c584, 0x27c628, 0x27c684, 0x27ca68, 0x27cac4,
			 0x27cb6c, 0x27cbd4, 0x27d0d8, 0x27d13c, 0x27d5b4, 0x27d610})
		mem.Put(at, 0x0c09e6a2);
	for (u32 at : {0x27c870, 0x27c8d4, 0x27c96c})
		mem.Put(at, 0x0c09e74c);
	for (u32 at : {0x27cd0c, 0x27cd64, 0x27ce2c, 0x27ce90, 0x27d17c, 0x27d1bc,
			 0x27d2c8, 0x27d2fc, 0x27d6b0, 0x27d6e4, 0x27d734, 0x27d76c})
		mem.Put(at, 0x0c09e7c4);
	constexpr u32 items = Bit(Item::Party) | Bit(Item::Turns) | Bit(Item::Clock);
	const auto before = mem.Bytes();
	ExpectTheReaderDoesNotNotice(GAME, mem.Bytes());
	OwnDisplay display;
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), items, false));
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), items, false));
	EXPECT_EQ(mem.Bytes()[0x282694], 0);
	EXPECT_EQ(mem.Bytes()[0x27c870], 0);
	mem.Put<u8>(0x55123d, 0);
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), items, false));
	mem.Put<u8>(0x55123d, 1);
	EXPECT_EQ(mem.Bytes(), before);
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), items, false));
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), items, true));
	EXPECT_EQ(mem.Bytes(), before);
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), items, false));
	EXPECT_TRUE(AfterLoading().Update(GAME, mem.Bytes(), 0, false));
	EXPECT_EQ(mem.Bytes(), before);
	mem.Put(0x27c870, 0x0c09e74d);
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), items, false));
}

TEST(GamePanels, NocturneStatusAndLowestConditionBit)
{
	GuestMemory mem = Fight();
	mem.Put<u16>(HERO + 14, 0x440);
	mem.Put<u16>(HERO + 20, 3);
	mem.Put<u16>(HERO + 22, 7);
	mem.Put(HERO + 24, 0x03030403);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Points + 61], 3 << 16 | 6);
	EXPECT_EQ(f[Points + 62], 0x03040307);
	EXPECT_EQ(f[Points + 63], 3);
}
