// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GamePanels/DarkCloud2Frame.h"
#include "GamePanels/GamePanelArt.h"
#include "GamePanelTestSupport.h"

using namespace GamePanelTest;

TEST(GamePanels, DarkCloud2ReadsTheMenuGroundFromMainMemory)
{
	const auto shots = TexturesInMemory(Game::DarkCloud2, AllParts(Game::DarkCloud2));
	ASSERT_EQ(shots.size(), 1u);
	EXPECT_FALSE(NeedsGraphicsMemory(shots));
	EXPECT_STREQ(shots.front().texture.name, "leather");
	EXPECT_EQ(shots.front().pixels.size(), 768u * 512u / 2u);
}

namespace
{
	constexpr u32 BAG = 0x1e1eab0;
	constexpr u32 ITEMS = 0x1e695a0;
	constexpr u32 NAMES = 0x1e72000;
	constexpr u32 MENU = 0x1700000;
	constexpr Game GAME = Game::DarkCloud2;

	void PutItem(GuestMemory& mem, u32 index, u16 kind, u16 number, u8 category, u16 count, const char* name)
	{
		const u32 slot = BAG + index * 0x6c;
		mem.Put(slot, kind);
		mem.Put(slot + 2, number);
		mem.Put(slot + 4, category);
		mem.Put(slot + (kind == 2 ? 0x4a : 0x10), count);
		mem.Put<u16>(0x1e71b70 + 2 * number, index);
		const u32 row = ITEMS + 44 * index;
		mem.Put(row, category);
		mem.Put(row + 2, number);
		mem.Put<u16>(row + 30, number == 311 ? 2000 : 999);
		mem.Put(row + 40, NAMES + index * 32);
		std::memcpy(mem.Bytes().data() + NAMES + index * 32, name, std::strlen(name) + 1);
	}

	GuestMemory Bag()
	{
		GuestMemory mem;
		mem.Put(0x37799c, BAG);
		mem.Put(0x1e69574, ITEMS);
		mem.Put(0x376fe4, BAG - 0x1d2a0);
		mem.Put(0x1e229f8, 43.f);
		mem.Put(0x1e229fc, 28.f);
		PutItem(mem, 0, 1, 3, 27, 1, "Key");
		PutItem(mem, 1, 1, 311, 33, 1, "Holder");
		PutItem(mem, 2, 2, 13, 16, 999, "Stone");
		return mem;
	}
} // namespace

TEST(GamePanels, DarkCloud2ReadsInBagOrderIncludingZeroMedals)
{
	GuestMemory mem = Bag();
	const Frame frame = mem.Read(GAME);
	ASSERT_EQ(frame[Valid], 1);
	const DarkCloud2View data{frame};
	EXPECT_EQ(data.health(), 28);
	EXPECT_EQ(data.maximum(), 43);
	EXPECT_EQ(data.rows(), 23);
	EXPECT_EQ(data.holder(), 2);
	EXPECT_EQ(data.cursor(), -1);
	EXPECT_EQ(frame[Points], 0xe80102);
	EXPECT_EQ(frame[Points + 36], 0x300);
	EXPECT_EQ(data.nameWords(), 4);
	EXPECT_EQ(std::memcmp(&frame[Crowd], "Key\nHolder\nStone", 16), 0);

	mem.Put<u16>(BAG + 0x44da0, 2000);
	mem.Put<u8>(BAG + 2 * 0x6c + 4, 0x11);
	mem.Put<u8>(ITEMS + 2 * 44, 0x11);
	const Frame changed = mem.Read(GAME);
	ASSERT_EQ(changed[Valid], 1);
	EXPECT_EQ(changed[Points], 0x02d102);
	EXPECT_EQ(changed[Points + 36], 0x70);
}

TEST(GamePanels, DarkCloud2KeepsHolesAndIgnoresSlotsOutsideTheBag)
{
	GuestMemory mem = Bag();
	PutItem(mem, 143, 4, 27, 22, 20, "Oil");
	mem.Put(0x3779e8, MENU);
	mem.Put(MENU + 0xa0, BAG);
	mem.Put<u32>(MENU + 0x54, 2);
	mem.Put<u16>(0x377a7c, 143);
	mem.Put<u32>(0x3779bc, 0x1ecd550);
	const Frame before = mem.Read(GAME);
	EXPECT_EQ(before[Points + 35], 0);
	EXPECT_EQ(before[Selected], -1);

	mem.Put<u32>(0x1e0182c, 1u << 30);
	const Frame after = mem.Read(GAME);
	ASSERT_EQ(after[Valid], 1);
	EXPECT_EQ(after[BagRows], 24);
	EXPECT_EQ(after[Points + 35], 0x15000000);
	EXPECT_EQ(after[Selected], 143);
	mem.Put<u32>(0x3779bc, 0);
	EXPECT_EQ(mem.Read(GAME)[Selected], -1);
}

TEST(GamePanels, DarkCloud2ChecksTheNamePoolAndBagBeforeReading)
{
	GuestMemory mem = Bag();
	mem.Put<u32>(ITEMS + 40, 0x100000);
	const Frame frame = mem.Read(GAME);
	ASSERT_EQ(frame[Valid], 1);
	EXPECT_EQ(std::memcmp(&frame[Crowd], "?\nHolder\nStone", 14), 0);
	ExpectRejected<u32>(mem, GAME, 0x1ece62c, 1, "event stream");
	ExpectRejected<u32>(mem, GAME, 0x1ece624, 1, "event pack");
	ExpectRejected<u32>(mem, GAME, 0x37799c, 0, "bag not loaded");
	ExpectRejected<u32>(mem, GAME, 0x1e69574, 0, "no catalogue");
	ExpectRejected<u16>(mem, GAME, 0x1e71b70 + 6, 0xffff, "missing row");
	ExpectRejected<u16>(mem, GAME, ITEMS + 2, 2, "item mismatch");
	ExpectRejected<u8>(mem, GAME, ITEMS, 2, "category mismatch");
	ExpectRejected<u16>(mem, GAME, BAG + 0x10, 1000, "above stack limit");
	ExpectRejected<u16>(mem, GAME, BAG + 0x44da0, 2001, "too many medals");
	ExpectRejected(mem, GAME, 0x1e229fc, NOT_A_NUMBER, "missing health");
	ExpectRejected(mem, GAME, 0x1e229fc, 44.f, "more than the maximum");
}

TEST(GamePanels, DarkCloud2FitsTheNamesOfAFullBag)
{
	GuestMemory mem = Bag();
	mem.Put<u32>(0x1e0182c, 1u << 30);
	for (u32 i = 0; i < 144; i++)
		PutItem(mem, i, 1, i + 1, 24, 3, "Lengthy placeholder");
	const Frame frame = mem.Read(GAME);
	ASSERT_EQ(frame[Valid], 1);
	EXPECT_EQ(frame[Points + 35], 0x04040404);
	EXPECT_EQ(frame[Points + 54], 360);
	EXPECT_EQ(std::memcmp(&frame[Crowd], "Lengthy .\n", 10), 0);
}
