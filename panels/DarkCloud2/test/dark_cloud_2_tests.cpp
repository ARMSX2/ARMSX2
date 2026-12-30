// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GamePanels/DarkCloud2Frame.h"
#include "GamePanels/GamePanelArt.h"
#include "GamePanelTestSupport.h"

using namespace GamePanelTest;

TEST(GamePanels, DarkCloud2UsesTheResidentMenuAndTheGamesEnglishLetters)
{
	auto shots = TexturesInMemory(Game::DarkCloud2, AllParts(Game::DarkCloud2));
	ASSERT_EQ(shots.size(), 8u);
	EXPECT_TRUE(NeedsGraphicsMemory(shots));
	EXPECT_STREQ(shots.front().texture.name, "leather");
	EXPECT_STREQ(shots[1].texture.name, "floor");
	EXPECT_STREQ(shots[2].texture.name, "frame");
	EXPECT_STREQ(shots[3].texture.name, "type");
	EXPECT_EQ(shots[3].texture.layout, Layout::HighTop);
	GuestMemory mem;
	mem.Put<u8>(0x5a9220, 7);
	mem.Put<u8>(0x1b74950, 42);
	CaptureMain(shots, mem.Bytes());
	EXPECT_FALSE(shots.front().captured);
	mem.Put<u32>(0x5a91e0, 0x324d4954);
	CaptureMain(shots, mem.Bytes());
	ASSERT_TRUE(shots.front().captured);
	ASSERT_EQ(shots.front().pixels.size(), 768u * 512u / 2u);
	EXPECT_EQ(shots.front().pixels.front(), 7);
	mem.Put<u32>(0x1b74910, 0x324d4954);
	CaptureMain(shots, mem.Bytes());
	EXPECT_EQ(shots.front().pixels.front(), 42);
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

static GuestMemory Channel()
{
	GuestMemory mem = Bag();
	constexpr u32 map = 0x1ea04c0, dungeon = 0x1ddb1f0, tiles = 0x1200000, grid = 0x1600000;
	constexpr u32 player = 0x1100000, boxes = 0x1300000;
	mem.Put(0x3772a0, dungeon);
	mem.Put(0x3772c8, player);
	mem.Put(0x3772c4, boxes);
	mem.Put<u32>(player, 0x3756f0);
	mem.Put(player + 0x10, 80.f);
	mem.Put(player + 0x18, 0.f);
	mem.Put(player + 0x24, -1.57f);
	mem.Put<u32>(map, 0x1000000);
	mem.Put(map + 4, tiles);
	mem.Put<u32>(map + 8, 2);
	mem.Put(map + 0x130, grid);
	mem.Put<u32>(map + 0x134, 0x33aa80);
	mem.Put<u16>(map + 0x138, 2);
	mem.Put<u16>(map + 0x13a, 1);
	mem.Put(map + 0x13c, 320.f);
	mem.Put(map + 0x140, 320.f);
	for (u32 i = 0; i < 2; i++)
	{
		const u32 piece = tiles + 0x310 * i;
		mem.Put<u32>(piece, 0x3754d0);
		mem.Put<u8>(piece + 0x70, 1);
		mem.Put(piece + 0x1dc, 20 + i);
		mem.Put(grid + 28 * i + 16, piece);
	}
	mem.Put<u16>(grid + 12, 1);
	mem.Put<u8>(boxes + 0x64, 1);
	mem.Put(boxes + 0x20, 320.f);
	return mem;
}

TEST(GamePanels, DarkCloud2KeepsUnrevealedRoomsAndTheirContentsOffTheMap)
{
	GuestMemory mem = Channel();
	constexpr u32 dungeon = 0x1ddb1f0, grid = 0x1600000, player = 0x1100000;
	const Frame first = mem.Read(GAME);
	EXPECT_EQ(first[Points + 56], 2);
	EXPECT_EQ(first[Points + 58], 32);
	EXPECT_EQ(first[Points + 60], -90);
	EXPECT_EQ(first[Crowd + 208], 21);
	EXPECT_EQ(first[Crowd + 308], 1);
	EXPECT_EQ(first[Points + 61], 0);
	mem.Put<u32>(dungeon + 0x64, 1);
	const Frame paper = mem.Read(GAME);
	EXPECT_EQ(paper[Crowd + 208], 0x1615);
	EXPECT_EQ(paper[Crowd + 308], 1);
	EXPECT_EQ(paper[Points + 61], 0);
	mem.Put<u32>(dungeon + 0x64, 3);
	const Frame detector = mem.Read(GAME);
	EXPECT_EQ(detector[Points + 61], 1);
	EXPECT_EQ(detector[Crowd + 321], 0x01000080);
	mem.Put<u32>(dungeon + 0x64, 0);
	mem.Put<u16>(grid + 28 + 12, 1);
	const Frame walked = mem.Read(GAME);
	EXPECT_EQ(walked[Crowd + 308], 3);
	EXPECT_EQ(walked[Points + 61], 1);
	mem.Put<u32>(dungeon + 0x58, 1);
	EXPECT_EQ(mem.Read(GAME)[Points + 56], 0);
	mem.Put<u32>(dungeon + 0x58, 0);
	mem.Put(player + 0x10, NOT_A_NUMBER);
	EXPECT_EQ(mem.Read(GAME)[Points + 56], 0);
}

TEST(GamePanels, DarkCloud2ReadsHoldersAndBothWeaponGauges)
{
	GuestMemory mem = Channel();
	mem.Put<u16>(0x1e22a02, 4);
	mem.Put<u32>(0x1e9f6ec, 1);
	const auto equip = [&](u32 i, u16 number, u8 category, u16 tile) {
		const u32 slot = 0x1e22a24 + 0x6c * i;
		const u32 row = ITEMS + 44 * (3 + i);
		mem.Put<u16>(slot, i < 3 ? 1 : 3);
		mem.Put(slot + 2, number);
		mem.Put(slot + 4, category);
		mem.Put<u16>(0x1e71b70 + 2 * number, 3 + i);
		mem.Put(row, category);
		mem.Put(row + 2, number);
		mem.Put(row + 6, tile);
		mem.Put<u16>(row + 30, 20);
		mem.Put<u8>(row + 32, i < 3);
	};
	equip(0, 275, 22, 83);
	equip(1, 290, 23, 98);
	equip(3, 90, 1, 90);
	equip(4, 22, 2, 21);
	mem.Put<u16>(0x1e22a34, 1);
	mem.Put<u16>(0x1e22aa0, 7);
	mem.Put(0x1e22b78, 44.f);
	mem.Put(0x1e22b7c, 21.201f);
	mem.Put(0x1e22b80, 48.f);
	mem.Put(0x1e22b84, 15.f);
	mem.Put(0x1e22be4, 36.f);
	mem.Put(0x1e22be8, 35.02f);
	mem.Put(0x1e22bec, 52.f);
	mem.Put(0x1e22bf0, 47.2f);
	const Frame frame = mem.Read(GAME);
	ASSERT_EQ(frame[Valid], 1);
	EXPECT_EQ(frame[Crowd + 184], 4);
	EXPECT_EQ(frame[Crowd + 185], 0);
	EXPECT_EQ(frame[Crowd + 186], 1);
	EXPECT_EQ(frame[Crowd + 187], 0x01230114);
	EXPECT_EQ(frame[Crowd + 188], 91 << 16);
	EXPECT_EQ(frame[Crowd + 189], 22);
	EXPECT_EQ(frame[Crowd + 190], 0x00070001);
	EXPECT_EQ(frame[Crowd + 191], 0);
	EXPECT_EQ(frame[Crowd + 192], (36 << 16) | 22);
	EXPECT_EQ(frame[Crowd + 193], (36 << 16) | 44);
	EXPECT_EQ(frame[Crowd + 194], (923 << 16) | 313);

	mem.Put<u32>(0x1e9f6ec, 3);
	mem.Put<u16>(ITEMS + 44 * 3 + 6, 192);
	mem.Put(0x1e22b7c, NOT_A_NUMBER);
	mem.Put(0x1e22be8, 35.00001f);
	mem.Put(0x1e22bec, 0.f);
	const Frame bad = mem.Read(GAME);
	EXPECT_EQ(bad[Crowd + 186], -1);
	EXPECT_EQ(bad[Crowd + 187], 291 << 16);
	EXPECT_EQ(bad[Crowd + 188], 0);
	EXPECT_EQ(bad[Crowd + 192], 35 << 16);
	EXPECT_EQ(bad[Crowd + 194], 0);
}

TEST(GamePanels, DarkCloud2FollowsTheFighterOnlyOnTheMap)
{
	GuestMemory mem = Channel();
	mem.Put<u16>(0x1e9b130, 1);
	mem.Put(0x1e22d84, 48.f);
	mem.Put(0x1e22d88, 35.1f);
	mem.Put<u16>(0x1e22d8e, 8);
	const Frame monica = mem.Read(GAME);
	EXPECT_EQ(monica[Health], 36);
	EXPECT_EQ(monica[Capacity], 48);
	EXPECT_EQ(monica[Crowd + 184], 8);
	EXPECT_EQ(monica[Crowd + 185], 1);
	for (u16 form : {2, 3})
	{
		mem.Put(0x1e9b130, form);
		const Frame other = mem.Read(GAME);
		EXPECT_EQ(other[Points + 56], 2);
		EXPECT_EQ(other[Health], 0);
		EXPECT_EQ(other[Capacity], 0);
		EXPECT_EQ(other[Crowd + 185], -1);
	}
	mem.Put<u32>(0x3772a0, 0);
	EXPECT_EQ(mem.Read(GAME)[Health], 28);
}

TEST(GamePanels, DarkCloud2KeepsTheFloorGoalsBesideAFullBag)
{
	GuestMemory mem = Channel();
	mem.Put<u32>(0x1e0182c, 1u << 30);
	for (u32 i = 0; i < 144; i++)
		PutItem(mem, i, 1, i + 1, 24, 3, "Lengthy placeholder");
	constexpr u32 dungeon = 0x1ddb1f0, node = 0xd24f10;
	mem.Put(dungeon + 0x18, node);
	mem.Put<u32>(dungeon + 0x1c, 1);
	std::memcpy(mem.Bytes().data() + dungeon + 0x24, "d01f01", 7);
	mem.Put<u32>(0x1f0de48, 0x1f0f179);
	std::memcpy(mem.Bytes().data() + 0x1f0f179, "Underground Channel", 20);
	mem.Put<u32>(0x1e1ddc8, 3);
	mem.Put<u16>(0x1e1de4a, 3);
	mem.Put<u16>(node, 1);
	mem.Put<u32>(node + 0x24, 0xd255e0);
	std::memcpy(mem.Bytes().data() + 0xd255e0, "Floor", 6);
	mem.Put<u8>(node + 0x28, 3);
	mem.Put<u32>(node + 0x2c, 1);
	mem.Put<u32>(node + 0x30, 10800);
	mem.Put<u8>(node + 0x35, 1);
	mem.Put<u8>(node + 0x3a, 2);
	mem.Put<u32>(node + 0x3c, 1);
	const Frame first = mem.Read(GAME);
	ASSERT_EQ(first[Valid], 1);
	EXPECT_EQ(first[Points + 54], 180);
	EXPECT_EQ(first[Points + 62], 3);
	EXPECT_EQ(first[Crowd + 195], 180);
	EXPECT_EQ(first[Crowd + 196], 2);
	EXPECT_EQ(first[Crowd + 197], 0);
	EXPECT_EQ(first[Crowd + 198], 3);
	EXPECT_EQ(std::memcmp(&first[Crowd + 202], "Underground Channel", 20), 0);
	EXPECT_EQ(first[Crowd + 208], 21);
	EXPECT_EQ(std::memcmp(&first[Crowd + 373], "Floor", 6), 0);
	mem.Put<u32>(0x1e01834, 1u << 29);
	mem.Put<u16>(0x1e1de4a, 0x98);
	mem.Put<u8>(node + 0x3a, 5);
	const Frame changed = mem.Read(GAME);
	EXPECT_EQ(changed[Crowd + 196], 8);
	EXPECT_EQ(changed[Crowd + 197], 1);
	EXPECT_EQ(changed[Crowd + 198], 0x98);
	mem.Put<u32>(node + 0x2c, 0);
	EXPECT_EQ(mem.Read(GAME)[Crowd + 195], 0);
	mem.Put<u32>(node + 0x2c, 1);
	mem.Put<u32>(0x1e1ddc4, 1);
	EXPECT_EQ(mem.Read(GAME)[Crowd + 198], 0);
}

TEST(GamePanels, DarkCloud2MovesOnlyTheDungeonDrawsAndRestoresThem)
{
	constexpr u32 map = Bit(Item::Map), gear = Bit(Item::Health) | Bit(Item::Weapon);
	auto hud = [](u32 moved) {
		GuestMemory mem = Channel();
		mem.Put(0x377290, BAG);
		mem.Put<u32>(0x1d02dc, 0x8c420014);
		mem.Put<u32>(0x1d02e0, moved & map ? 0x10000059 : 0x10400059);
		mem.Put<u32>(0x1bc61c, 0x0c04d104);
		for (u32 at : {0x1bc680, 0x1bc6a0, 0x1bc6c0})
			mem.Put<u32>(at, moved & gear ? 0 : 0x0c079f7c);
		for (u32 at : {0x1bc714, 0x1bc750, 0x1bc78c})
			mem.Put<u32>(at, moved & gear ? 0 : 0x0c079fa8);
		mem.Put<u32>(0x1bc84c, moved & gear ? 0 : 0x0c06efe0);
		mem.Put<u32>(0x1bc8b0, moved & gear ? 0 : 0x0c06eeb8);
		mem.Put<u32>(0x1bcb90, moved & gear ? 0x10000278 : 0x0c04d104);
		return mem;
	};
	GuestMemory mem = hud(0);
	ExpectTheReaderDoesNotNotice(GAME, mem.Bytes());
	OwnDisplay display;
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), Bit(Item::Health), false));
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), map, false));
	EXPECT_EQ(mem.Bytes(), hud(map).Bytes());
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), map | gear, false));
	EXPECT_EQ(mem.Bytes(), hud(map | gear).Bytes());
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), map | gear, true));
	EXPECT_EQ(mem.Bytes(), hud(0).Bytes());
	mem = hud(gear);
	EXPECT_TRUE(AfterLoading().Update(GAME, mem.Bytes(), 0, false));
	EXPECT_EQ(mem.Bytes(), hud(0).Bytes());
	mem.Put<u32>(0x1bc750, 0x0c079fa9);
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), gear | map, false));
	mem = hud(0);
	mem.Put<u16>(0x1e63846, 2);
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), gear, false));
	mem.Put<u32>(0x3772a0, 0);
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), map | gear, false));
}
