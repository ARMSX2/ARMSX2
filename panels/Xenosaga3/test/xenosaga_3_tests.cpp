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
	ASSERT_EQ(shots.size(), 5u);
	EXPECT_TRUE(NeedsGraphicsMemory(shots));
	for (size_t i = 0; i + 1 < shots.size(); i += 2)
	{
		EXPECT_EQ(shots[i].texture.pixel_crc, shots[i + 1].texture.pixel_crc);
		EXPECT_NE(shots[i].texture.palette_crc, shots[i + 1].texture.palette_crc);
	}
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
