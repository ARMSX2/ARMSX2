// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GamePanels/GamePanelArt.h"
#include "GamePanels/Xenosaga3Frame.h"
#include "GamePanelTestSupport.h"

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::Xenosaga3;
	constexpr u32 ROSTER = 0x3e6b80;
	constexpr u32 CHARACTER = 0x4cac00;
	constexpr u32 GROWTH = 0x4cbc50;
	constexpr u32 SKILLS = 0x4de36c;
	constexpr u32 ACCESSORIES = 0x4dfe74;

	GuestMemory Party()
	{
		GuestMemory mem;
		mem.Put<u32>(0xa98314, 0x2442ac00);
		mem.Put<u32>(0x4cc8f8, 0x11aac);
		mem.Put<u32>(0x4cc8fc, 0x135b4);
		mem.Put<u32>(0x4cc920, 0x1bbd0);
		mem.Put<u32>(0x4e8490 + 4 * 9, 1000);
		constexpr char names[] = "Ace\0Bo\0Cal\0Dee";
		std::memcpy(mem.Bytes().data() + 0x4cccf0, names, sizeof(names));
		mem.Put<u8>(0x538e00, 0xff);
		mem.Put<u8>(0x538e01, 0);
		mem.Put<u8>(0x538e02, 9);
		mem.Put<u8>(0x538e03, 3);
		mem.Put<u8>(0x538e04, 0xff);
		mem.Put<u8>(ROSTER, 4);
		mem.Put<u8>(ROSTER + 1, 1);
		mem.Put<u16>(0x3e47b4, 3);
		constexpr u8 order[] = {3, 1, 4, 2};
		for (u32 i = 0; i < 4; i++)
		{
			mem.Put(ROSTER + 2 + i, order[i]);
			if (i < 3)
				mem.Put<u16>(0x3e47b6 + 2 * i, order[i]);
			const u32 member = CHARACTER + 0xe8 * i;
			mem.Put<u32>(member, 1400);
			mem.Put<u16>(member + 4, 100);
			mem.Put<u8>(member + 0x14, 10);
			mem.Put<u32>(member + 0x38, 900 + i);
			mem.Put<u16>(member + 0x3c, 72 + i);
			mem.Put<u16>(member + 0x3e, i + 1);
			mem.Put<u32>(GROWTH + 0x58 * i + 4, 150);
		}
		return mem;
	}

	void Effect(GuestMemory& mem, u32 id, u16 mask, u32 amount)
	{
		const u32 row = SKILLS + 20 * (id - 1);
		mem.Put<u16>(row + 8, 1);
		mem.Put(row + 10, mask);
		mem.Put(row + 12, amount);
	}
} // namespace

TEST(GamePanels, Xenosaga3UsesTheCurrentPartyOrderAndStopsAtItsCount)
{
	GuestMemory mem = Party();
	const Frame frame = mem.Read(GAME);
	ASSERT_EQ(frame[Valid], 1);
	EXPECT_EQ(frame[Members], 4);
	EXPECT_EQ(frame[Selected], 1);
	EXPECT_EQ(frame[Points], 902 | (1400 << 16));
	EXPECT_EQ(frame[Points + 1], 74 | (100 << 16));
	EXPECT_EQ(frame[Points + 2], 10 | (850 << 8) | (4 << 18));
	const Xenosaga3View data{frame};
	EXPECT_EQ(data.portrait(0), 4);
	EXPECT_EQ(data.portrait(1), 1);
	EXPECT_EQ(data.portrait(2), 0);
	EXPECT_EQ(data.portrait(3), 10);
	EXPECT_EQ(frame[Points + 3], 0x6c6143);
	EXPECT_EQ(frame[Points + 15], 901 | (1400 << 16));

	mem.Put<u8>(ROSTER, 1);
	mem.Put<u8>(ROSTER + 1, 0);
	mem.Put<u16>(0x3e47b4, 1);
	const Frame solo = mem.Read(GAME);
	ASSERT_EQ(solo[Valid], 1);
	EXPECT_EQ(solo[Members], 1);
	EXPECT_EQ(solo[Points + 5], 0);
}

TEST(GamePanels, Xenosaga3IncludesPassiveSkillsAndAllAccessoryEffects)
{
	GuestMemory mem = Party();
	Effect(mem, 89, 0x100, 100);
	Effect(mem, 92, 0x200, 10);
	mem.Put<u8>(GROWTH + 0x43, 9);
	Effect(mem, 27, 0x100, 300);
	Effect(mem, 30, 0x200, 50);
	mem.Put<u16>(CHARACTER + 0x56, 10);
	mem.Put<u8>(ACCESSORIES + 20 * 9 + 16, 27);
	mem.Put<u8>(ACCESSORIES + 20 * 9 + 19, 30);
	mem.Put<u32>(CHARACTER + 0x38, 1540);
	mem.Put<u16>(CHARACTER + 0x3c, 158);
	const Frame frame = mem.Read(GAME);
	ASSERT_EQ(frame[Valid], 1);
	const Xenosaga3View data{frame};
	EXPECT_EQ(data.health(1), 1540);
	EXPECT_EQ(data.ether(1), 158);
	EXPECT_EQ(data.maxHealth(1), 1800);
	EXPECT_EQ(data.maxEther(1), 160);
	EXPECT_EQ(data.maxHealth(0), 1400);
	EXPECT_EQ(data.maxEther(0), 100);
}

TEST(GamePanels, Xenosaga3PortraitsUseTheGraphicsPagesAndSeparatePalettes)
{
	const auto shots = TexturesInMemory(GAME, AllParts(GAME));
	ASSERT_EQ(shots.size(), 12u);
	EXPECT_TRUE(NeedsGraphicsMemory(shots));
	for (size_t i = 0; i + 1 < 5; i += 2)
	{
		EXPECT_EQ(shots[i].texture.pixel_crc, shots[i + 1].texture.pixel_crc);
		EXPECT_NE(shots[i].texture.palette_crc, shots[i + 1].texture.palette_crc);
	}
	EXPECT_EQ(shots[5].texture.pixel_crc, shots[7].texture.pixel_crc);
	EXPECT_NE(shots[5].texture.palette_crc, shots[7].texture.palette_crc);
	EXPECT_EQ(shots[6].texture.pixels.address, 0x38c000u);
	EXPECT_EQ(shots[7].texture.palette.address, 0x3b0c00u);
}

TEST(GamePanels, Xenosaga3RequiresTheHumanPartyAndItsTables)
{
	const GuestMemory mem = Party();
	ASSERT_EQ(mem.Read(GAME)[Valid], 1);
	ExpectRejected<u8>(mem, GAME, ROSTER, 0, "no party");
	ExpectRejected<u8>(mem, GAME, ROSTER, 11, "too many");
	ExpectRejected<u8>(mem, GAME, ROSTER + 1, 3, "a reserve cannot lead");
	ExpectRejected<u8>(mem, GAME, ROSTER + 5, 1, "duplicate");
	ExpectRejected<u8>(mem, GAME, ROSTER + 5, 11, "unidentified character");
	ExpectRejected<u8>(mem, GAME, ROSTER + 0x26, 1, "machines");
	ExpectRejected<u16>(mem, GAME, 0x3e47b6, 2, "other attackers");
	ExpectRejected<u32>(mem, GAME, 0xa98314, 0, "overlay absent");
	ExpectRejected<u32>(mem, GAME, 0x4cc8fc, 0, "other equipment table");
	ExpectRejected<u16>(mem, GAME, CHARACTER + 0x3e, 3, "wrong character");
	ExpectRejected<u16>(mem, GAME, CHARACTER + 0x52, 129, "bad accessory");
	ExpectRejected<u32>(mem, GAME, CHARACTER + 0x38, 1401, "health above maximum");
	ExpectRejected<u16>(mem, GAME, CHARACTER + 0x3c, 101, "ether above maximum");
	ExpectRejected<u8>(mem, GAME, CHARACTER + 0x14, 100, "level above maximum");
	ExpectRejected<u8>(mem, GAME, 0x4cccf0, 1, "missing name");
}

TEST(GamePanels, Xenosaga3OnlyShowsTheLeadersLearnedActions)
{
	auto mem = Party();
	constexpr u32 heal = 0x4d7a2c, special = 0x4db728;
	mem.Put<u32>(0x4cc8e0, 0xb16c);
	mem.Put<u32>(0x4cc8e8, 0xee68);
	mem.Put<u16>(heal, 0xb00);
	mem.Put<u8>(heal + 0x12, 6);
	std::memcpy(mem.Bytes().data() + heal + 0xb00, "Heal", 5);
	mem.Put<u16>(special, 0x870);
	mem.Put<u8>(special + 0x12, 2);
	mem.Put<u16>(special + 0x24, 1);
	mem.Put<u16>(0xab7ab0, 1);
	std::memcpy(mem.Bytes().data() + special + 0x870, "Hit", 4);
	EXPECT_EQ(mem.Read(GAME)[Points + 60], 0);
	mem.Put<u8>(GROWTH + 0x22, 1);
	mem.Put<u16>(GROWTH + 0x48, 1);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Points + 50], 0x6c616548);
	EXPECT_EQ(f[Points + 55], 0x746948);
	EXPECT_EQ(f[Points + 60], 0x206);
	mem.Put<u8>(special + 12, 8);
	EXPECT_EQ(mem.Read(GAME)[Points + 60], 0x80206);
	mem.Put<u8>(special + 12, 0);
	mem.Put<u16>(SKILLS + 8, 10);
	mem.Put<u16>(SKILLS + 10, 1);
	mem.Put<u8>(GROWTH + 0x38, 1);
	EXPECT_EQ(mem.Read(GAME)[Points + 60], 0x203);
	mem.Put<u16>(SKILLS + 10, 3);
	EXPECT_EQ(mem.Read(GAME)[Points + 60], 0x201);
	mem.Put<u16>(special + 0x24, 2);
	EXPECT_EQ(mem.Read(GAME)[Points + 60], 1);
	mem.Put<u16>(heal, 0xffff);
	EXPECT_EQ(mem.Read(GAME)[Points + 60], 0);
}

namespace
{
	GuestMemory Fight()
	{
		auto mem = Party();
		mem.Put<u32>(0x4cc8cc, 0x4a0);
		mem.Put<u16>(0x4ccd60 + 56 * 2 + 0x1a, 0x1c);
		mem.Put<u16>(0x4ccd60 + 56 * 81 + 0x1a, 0xe);
		mem.Put<u32>(0xabcd10, 0x320103);
		mem.Put<u32>(0xabcd14, 0x203);
		mem.Put<u32>(0xabccf4, 0x602000);
		mem.Put<u8>(0x5514a1, 2);
		mem.Put<u32>(0x2abf54, 0x0c0abcc2);
		mem.Put<u32>(0x2abf90, 0x0c0abcc2);
		mem.Put<u32>(0x2abfc8, 0x0c0abcc2);
		mem.Put<u32>(0x2abf3c, 0x30420200);
		mem.Put<u32>(0x2abf78, 0x30420400);
		mem.Put<u32>(0x2abfb0, 0x30420800);
		mem.Put<u32>(0x5c21b0, 0x4fb9);
		mem.Put<u8>(0x5ee48c, 2);
		mem.Put<u32>(0x2ac040, 0x0c0aec72);
		mem.Put<u32>(0x2ac070, 0x0c0ab94c);
		mem.Put<u32>(0x2ac028, 0x30420008);
		mem.Put<u32>(0x2ac058, 0x30420020);
		constexpr u32 order[] = {4, 1, 20, 20, 3, 99};
		for (u32 i = 0; i < 6; i++)
		{
			const u32 unit = 0x600000 + 0x1000 * i;
			const u32 stats = 0x700000 + 0x1000 * i;
			mem.Put<u32>(0xac51f0 + i * 4, unit);
			mem.Put<u32>(unit + 0x2b0, stats);
			constexpr u16 ids[] = {3, 1, 4, 20, 20, 99};
			mem.Put<u16>(stats + 0x3e, ids[i]);
			mem.Put<u32>(stats, 720);
			mem.Put<u16>(stats + 4, 170);
			mem.Put<u32>(stats + 0x38, 210 + i);
			mem.Put<u16>(stats + 0x3c, 17 + i);
			mem.Put<u16>(stats + 0x80, 33);
			mem.Put<u16>(stats + 0xe, 120);
			if (i < 3)
			{
				const u32 row = 0x5c25c0 + 0xcf0 * i;
				mem.Put<u32>(row + 0x124, ids[i]);
				mem.Put<u32>(row + 0x128, 210 + i);
				mem.Put<u32>(row + 0x130, 17 + i);
				mem.Put<u32>(row + 0x138, 33);
				mem.Put<u32>(row + 0x13c, 120);
			}
			mem.Put<u32>(0x5ebc88 + 0x370 * i, 1);
			mem.Put<u32>(0x5ebc94 + 0x370 * i, order[i]);
		}
		return mem;
	}
} // namespace

TEST(GamePanels, Xenosaga3BattleReadsTheLiveUnitsAndTheDisplayedSequence)
{
	auto mem = Fight();
	const auto f = mem.Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[InFight], 1);
	EXPECT_EQ(f[Members], 3);
	EXPECT_EQ(f[Points], (720 << 16) | 210);
	EXPECT_EQ(f[Points + 1], (170 << 16) | 17);
	EXPECT_EQ(f[Points + 15], (120 << 16) | 33);
	EXPECT_EQ(f[Points + 18], 0x04040203);
	EXPECT_EQ(f[Points + 19], 0x0501);
	EXPECT_EQ(f[Points + 20], 0x320103);
	EXPECT_EQ(f[Points + 21], 0x203);
	EXPECT_EQ(f[Points + 22], 3);
	mem.Put<u32>(0x5ebc88 + 0x370, 0);
	EXPECT_EQ(mem.Read(GAME)[Points + 18], 3);
	mem.Put<u8>(0xabcd11, 7);
	EXPECT_EQ(mem.Read(GAME)[Points + 20], 0);
	ExpectRejected<u32>(mem, GAME, 0x6002b0, 0xfffffff0, "missing unit stats");
	mem.Put<u32>(0xac51f0, 0);
	const auto field = mem.Read(GAME);
	EXPECT_EQ(field[InFight], 0);
	EXPECT_EQ(field[Members], 4);
	EXPECT_EQ(field[Points], 902 | (1400 << 16));
}

TEST(GamePanels, Xenosaga3TargetUsesOnlyTheTwoRevealedBars)
{
	auto mem = Fight();
	mem.Put<u32>(0x5c21b0, 0x1000);
	mem.Put<u32>(0x5c5940, 1);
	mem.Put<u32>(0xabccfc, 0x603000);
	mem.Put<u32>(0x5c4db4, 20);
	mem.Put<u32>(0x5c4db8, 220);
	mem.Put<u32>(0x5c4dbc, 365);
	mem.Put<u32>(0x5c4dc8, 5);
	mem.Put<u32>(0x5c4dcc, 30);
	mem.Put<u32>(0x5c4c98, 0x4cf442);
	mem.Put<u16>(0x4ccd60 + 56 * 2 + 0x16, 0x26e2);
	std::memcpy(mem.Bytes().data() + 0x4cf442, "Test", 5);
	mem.Put<u8>(0x5c5970, 2);
	EXPECT_EQ(mem.Read(GAME)[Points + 23], 0);
	EXPECT_EQ(mem.Read(GAME)[Points + 24], 0);
	mem.Put<u8>(0x5c5970, 3);
	mem.Put<u32>(0x5ebc88 + 0x370 * 3 + 0x34, 1);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Points + 22], 0x40403);
	EXPECT_EQ(f[Points + 23], (166 << 16) | 602);
	EXPECT_EQ(f[Points + 24], 0x74736554);
	mem.Put<u32>(0x5c5940, 0);
	EXPECT_EQ(mem.Read(GAME)[Points + 23], 0);
	EXPECT_EQ(mem.Read(GAME)[Points + 24], 0);
}

TEST(GamePanels, Xenosaga3OnlyMovesCompleteTurnDisplaysAndRestoresBothInstructions)
{
	auto mem = Fight();
	const auto before = mem.Bytes();
	constexpr u32 items = Bit(Item::Turns);
	ExpectTheReaderDoesNotNotice(GAME, mem.Bytes());
	OwnDisplay display;
	ASSERT_TRUE(display.Update(GAME, mem.Bytes(), items, false));
	EXPECT_EQ(mem.Bytes()[0x2ac028], 0);
	EXPECT_EQ(mem.Bytes()[0x2ac058], 0);
	EXPECT_EQ(mem.Bytes()[0x5c21b0], 0xb9);
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), items, false));
	mem.Put<u8>(0x5ee48c, 4);
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), items, false));
	mem.Put<u8>(0x5ee48c, 2);
	EXPECT_EQ(mem.Bytes(), before);
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), items, false));
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), items, true));
	EXPECT_EQ(mem.Bytes(), before);
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), items, false));
	EXPECT_TRUE(AfterLoading().Update(GAME, mem.Bytes(), 0, false));
	EXPECT_EQ(mem.Bytes(), before);
	mem.Put<u32>(0x5ebc88, 2);
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), items, false));
	EXPECT_EQ(mem.Read(GAME)[Points + 18], 0x01040402);
	mem.Put<u32>(0x5ebc88, 1);
	mem.Put<u32>(0x2ac058, 0x30420040);
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), items, false));
}

TEST(GamePanels, Xenosaga3KeepsPartyIndicatorsDuringTargetingAndStatusChanges)
{
	auto mem = Fight();
	constexpr u32 items = Bit(Item::Party);
	OwnDisplay display;
	ASSERT_TRUE(display.Update(GAME, mem.Bytes(), items, false));
	EXPECT_EQ(mem.Bytes()[0x2abf3d], 0);
	EXPECT_EQ(mem.Bytes()[0x2abf79], 0);
	EXPECT_EQ(mem.Bytes()[0x2abfb1], 0);
	EXPECT_EQ(mem.Bytes()[0x2ac028], 8);
	mem.Put<u32>(0x5c3278, 1);
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), items, false));
	EXPECT_EQ(mem.Bytes()[0x2abf3d], 2);
	EXPECT_EQ(mem.Bytes()[0x2abf79], 4);
	EXPECT_EQ(mem.Bytes()[0x2abfb1], 8);
	mem.Put<u32>(0x5c3278, 0);
	mem.Put<u32>(0x5e25b4, 1);
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), items, false));
	mem.Put<u32>(0x5e25b4, 0);
	mem.Put<u8>(0x5514a1, 1);
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), items, false));
}
