// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GamePanels/Panel.h"
#include "GamePanels/Persona3Frame.h"
#include "GamePanelTestSupport.h"

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::Persona3;
	constexpr u32 DISPLAY = 0x1300000, SECOND = DISPLAY + 0x1690, THIRD = SECOND + 0x1690;

	void Fighter(GuestMemory& mem, u32 row, u16 id, u32 character, u16 hp, u16 sp)
	{
		mem.Put(row + 0x14, id);
		mem.Put<u32>(row + 0x20, hp);
		mem.Put<u32>(row + 0x24, sp);
		mem.Put(row + 0x30, 1);
		mem.Put(row + 0x34, id);
		mem.Put(row + 0x868, 144);
		mem.Put(row + 0x870, 96);
		mem.Put(character + 2, id);
		mem.Put(character + 8, hp);
		mem.Put(character + 10, sp);
	}

	GuestMemory Battle()
	{
		GuestMemory mem;
		mem.Put(0x7ce2f4, DISPLAY);
		mem.Put(DISPLAY, 0x87);
		mem.Put(DISPLAY + 0x5a50, 3);
		mem.Put(DISPLAY + 0x5a5c, 10);
		mem.Put(DISPLAY + 0x5a60, 10);
		Fighter(mem, DISPLAY, 1, 0x836224, 75, 10);
		Fighter(mem, SECOND, 5, 0x834a40, 52, 30);
		Fighter(mem, THIRD, 2, 0x834014, 0, 0);
		mem.Put(SECOND + 0x30, 0x11);
		mem.Put(0x5e37d0 + 5 * 4, 0x810000);
		std::memcpy(&mem.Bytes()[0x810000], "Ally", 5);
		return mem;
	}
} // namespace

TEST(GamePanels, Persona3UsesTheOrderOfTheBattleDisplay)
{
	const GuestMemory mem = Battle();
	const Frame f = mem.Read(GAME);
	const Persona3View data{f};
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Members], 3);
	EXPECT_EQ(f[Selected], 1);
	EXPECT_EQ(f[Scene], 0x251);
	EXPECT_EQ(f[Points], 144 << 16 | 75);
	EXPECT_EQ(f[Points + 5], 96 << 16 | 30);
	EXPECT_EQ(f[Points + 6], 0x796c6c41);
	EXPECT_EQ(data.health(1), 52);
	EXPECT_EQ(data.maxHealth(1), 144);
	EXPECT_EQ(data.spirit(2), 0);
	EXPECT_EQ(data.maxSpirit(2), 96);
	EXPECT_EQ(data.letter(0, 0), 0);
	EXPECT_EQ(data.letter(1, 3), 'y');
}

TEST(GamePanels, Persona3RequiresLiveVisibleRows)
{
	const GuestMemory mem = Battle();
	for (u32 ptr : {0u, DISPLAY + 2, MEMORY_SIZE - 4})
		ExpectRejected(mem, GAME, 0x7ce2f4, ptr, "no display, even if the title has starting HP and SP");
	ExpectRejected(mem, GAME, DISPLAY, 7, "display disabled");
	ExpectRejected(mem, GAME, DISPLAY + 0x5a50, 0, "empty party");
	ExpectRejected(mem, GAME, DISPLAY + 0x5a50, 5, "too many rows");
	ExpectRejected(mem, GAME, DISPLAY + 0x5a5c, 4, "top row invisible");
	ExpectRejected(mem, GAME, DISPLAY + 0x5a5c, 11, "fade exceeds duration");
	ExpectRejected(mem, GAME, DISPLAY + 0x5a60, 12, "duration belongs to another party");
	ExpectRejected(mem, GAME, SECOND + 0x30, 0, "uninitialized portrait");
	ExpectRejected(mem, GAME, SECOND + 0x34, u16(3), "another portrait");
	ExpectRejected(mem, GAME, THIRD + 0x14, u16(11), "invalid id");
	ExpectRejected(mem, GAME, 0x834a42, u16(4), "another character");
	ExpectRejected(mem, GAME, 0x83622c, u16(74), "stale health");
	ExpectRejected(mem, GAME, 0x83401e, u16(1), "stale spirit");
	ExpectRejected(mem, GAME, SECOND + 0x868, 51, "health over maximum");
	ExpectRejected(mem, GAME, SECOND + 0x870, 29, "spirit over maximum");
	ExpectRejected(mem, GAME, THIRD + 0x868, 0, "no health maximum");
	ExpectRejected(mem, GAME, THIRD + 0x870, 1000, "invalid spirit maximum");
}

TEST(GamePanels, Persona3LooksUpAPortraitByCharacter)
{
	GuestMemory mem = Battle();
	constexpr u32 resources = 0xc00000, sprites = 0xc01000, table = 0xc02000, image = 0xc03000;
	mem.Put(0x7ce304, resources);
	mem.Put(resources + 0x44, 2);
	mem.Put(resources + 0x48, 2);
	mem.Put(resources + 0x4c, 5);
	mem.Put(resources + 0x3c, sprites);
	mem.Put(sprites + 8, table);
	mem.Put(table, image);
	mem.Put(image, image);
	mem.Put(image + 4, 0xd00000);
	mem.Put(image + 8, 0xd04000);
	mem.Put(image + 12, 128);
	mem.Put(image + 16, 128);
	mem.Put(image + 20, 8);
	Texture face = Persona3Panel.memory[2];
	ASSERT_TRUE(face.find(mem.Bytes(), face));
	EXPECT_EQ(face.pixels.address, 0xd00000u);
	EXPECT_EQ(face.palette.address, 0xd04000u);
	for (u32 where : {0x7ce304u, resources + 0x3c, sprites + 8, table, image, image + 4, image + 8})
	{
		const u32 old = Memory{mem.Bytes()}.Read(where);
		for (u32 pointer : {0u, image + 2, MEMORY_SIZE - 4})
		{
			mem.Put(where, pointer);
			EXPECT_FALSE(face.find(mem.Bytes(), face));
		}
		mem.Put(where, old);
	}
	mem.Put(image + 20, 4);
	EXPECT_FALSE(face.find(mem.Bytes(), face));
	EXPECT_EQ(mem.Read(GAME)[Valid], 1);
}

TEST(GamePanels, Persona3OnlyReportsLiveTargetsInTheirOriginalSlots)
{
	GuestMemory mem = Battle();
	constexpr u32 battle = 0x1100000, group = 0x1200000, units = group + 12, actor = 0x1500000;
	mem.Put(0x7ce3ec, battle);
	mem.Put(battle + 0xbbc, group);
	mem.Put(group + 4, units);
	mem.Put(0x7ce4e8, 0x887eb0);
	std::memcpy(&mem.Bytes()[0x889566], "Test", 5);
	mem.Put(battle + 0x158, actor);
	mem.Put(actor + 0x9c, 8);
	mem.Put(actor + 0xa4, 0x132);
	mem.Put(actor + 0xa2c, units + 0x78);
	mem.Put(units + 0x78, 0x01320005);
	mem.Put(units + 0x80, 174);
	mem.Put(units + 0x84, 0x100000);
	const Frame hit = mem.Read(GAME);
	EXPECT_EQ(hit[Points + 16], 0x404);
	EXPECT_EQ(hit[Points + 17], 0);
	EXPECT_EQ(hit[Points + 27], 0x74736554);
	mem.Put(units + 0x80, 120);
	EXPECT_EQ(hit, mem.Read(GAME));
	mem.Put(units + 0x84, 0);
	EXPECT_EQ(mem.Read(GAME)[Points + 16], 4);
	mem.Put(units + 0x84, 0x80000);
	EXPECT_EQ(mem.Read(GAME)[Points + 16], 0);
	mem.Put(units + 0x84, 0);
	mem.Put(actor + 0xa34, actor);
	EXPECT_EQ(mem.Read(GAME)[Points + 16], 0);
	mem.Put(actor + 0xa34, 0);
	mem.Put(actor + 0x9c, 0);
	EXPECT_EQ(mem.Read(GAME)[Points + 16], 0);
	mem.Put(actor + 0x9c, 8);
	mem.Put(0x7ce4e8, MEMORY_SIZE - 0x1000);
	EXPECT_EQ(mem.Read(GAME)[Points + 27], 0);
	mem.Put(actor + 0xa2c, units + 4);
	EXPECT_EQ(mem.Read(GAME)[Points + 16], 0);
	EXPECT_EQ(mem.Read(GAME)[Valid], 1);
}

TEST(GamePanels, Persona3RequiresOneLoadedNavigator)
{
	GuestMemory mem = Battle();
	constexpr u32 window = 0x1200000;
	mem.Put(0x7ce67c, window);
	mem.Put(window + 0x4c, 2);
	mem.Put(window + 0x50, 4);
	mem.Put(window + 0x54, 0x1400000);
	mem.Put(0x5e37e0, 0x820000);
	std::memcpy(&mem.Bytes()[0x820000], "Name", 5);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Points + 16], 0x40000);
	EXPECT_EQ(f[Points + 47], 0x656d614e);
	EXPECT_EQ(f[Scene], 0x40251);
	mem.Put(window + 0x64, 2);
	mem.Put(window + 0x68, 6);
	mem.Put(window + 0x6c, 0x1500000);
	EXPECT_EQ(mem.Read(GAME)[Points + 16], 0);
}

TEST(GamePanels, Persona3OnlySkipsThePartyGaugeDraw)
{
	GuestMemory mem = Battle();
	mem.Put(0x22e2c4, 0x0260202d);
	mem.Put(0x22e2c8, 0x2405000a);
	const Frame shown = mem.Read(GAME);
	OwnDisplay display;
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), Bit(Item::Party), false));
	EXPECT_EQ(Memory{mem.Bytes()}.Read(0x22e2c4), 0x100000f8u);
	EXPECT_EQ(Memory{mem.Bytes()}.Read(0x22e2c8), 0x2405000au);
	EXPECT_EQ(mem.Read(GAME), shown);
	display.Update(GAME, mem.Bytes(), 0, false);
	EXPECT_EQ(Memory{mem.Bytes()}.Read(0x22e2c4), 0x0260202du);
	mem.Put(0x22e2c4, 0x0260202c);
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), Bit(Item::Party), false));
}
