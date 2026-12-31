// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GamePanelTestSupport.h"
#include "GamePanels/JakAndDaxterFrame.h"

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::JakAndDaxter;
	constexpr u32 RECORDS = 0x799140;

	GuestMemory Exploring()
	{
		GuestMemory m;
		m.Put(0x14a0cc, 0x1432d4);
		m.Put(0x14d5b4, 0x149e04);
		m.Put(0x144dfc, 0x16b354);
		m.Put(0x16b350, 0x167074);
		m.Put(0x14fa24, 0x17a314);
		m.Put(0x17a310, 0x66c2a4);
		m.Put(0x17a3c8, 0x642d84);
		m.Put(0x14a1fc, 0x642d84);
		m.Put(0x642d80, 0x642f74);
		m.Put(0x642d84, 0x149234);
		m.Put(0x642d94, 270.0f);
		m.Put(0x642d98, 480.0f);
		m.Put(0x642ddc, 39.0f);
		m.Put(0x642de0, 21.0f);

		// Map 9 and map 10 both belong to area 7.
		m.Put(0x17a4ec, 0x2ac374);
		m.Put(0x2ac370, 0x2ae464);
		m.Put(0x2ac374, 0x1433bc);
		m.Put(0x2ac3a8, 0x7da304);
		m.Put(0x7da300, 0x2ae5f4);
		m.Put(0x7da304, 0x1433bc);
		m.Put(0x7da310, 9);
		m.Put(0x14353c, 0x8d5554);
		m.Put(0x8d5554, 23);
		m.Put(0x8d5580, 7);
		m.Put(0x8d5584, 7);
		m.Put<u8>(0x642dfb, 1);
		m.Put<u8>(0x642da3, 4);
		m.Put(0x148bdc, 0xb566e4);
		m.Put(0xb566e4, 16);
		m.Put(0xb56720, 200);

		m.Put(0x144a04, 0x8d4434);
		m.Put(0x8d4434, 16);
		m.Put(0x8d445c, 0x8d4ce4);
		m.Put(0x8d4ce0, 0x67bf04);
		m.Put(0x8d4ce4, 1);
		m.Put(0x8d4cec, 8);
		m.Put(0x8d4cf0, 7);
		m.Put(0x642de8, 0x799134);
		m.Put(0x799130, 0x678574);
		m.Put(0x799134, 116);
		for (u32 i = 0; i < 8; i++)
		{
			const u32 entry = 0x8d4e04 - i * 32, task = 2 + i;
			m.Put(0x8d4cf4 + i * 4, entry);
			m.Put(entry - 4, 0x67bec4);
			m.Put(entry, task);
			m.Put(entry + 4, 2);
			m.Put(RECORDS + 16 * task + 8, task << 24);
		}
		m.Put<u8>(RECORDS + 102 * 16, 6);
		m.Put<u8>(RECORDS + 103 * 16, 4);

		m.Put(0x14e41c, 0x7f07c4);
		m.Put(0x7f07c0, 0x611a64);
		m.Put(0x7f07c4, 2);
		m.Put(0x7f07c8, 1);
		m.Put(0x7f07cc, 0x7f41f4);
		m.Put(0x7f07d0, 2);
		m.Put(0x7f07d4, 0x7f4214);
		m.Put(0x7f41f0, 0x161e84);
		m.Put(0x7f41f4, 4);
		m.Put(0x7f41f8, 0x59544943); // CITY
		m.Put(0x7f4210, 0x161e84);
		m.Put(0x7f4214, 4);
		m.Put(0x7f4218, 0x4e45504f); // OPEN
		return m;
	}
} // namespace

TEST(GamePanels, JakAndDaxterCountsLocalCellsAndOnlyNamesKnownTasks)
{
	auto m = Exploring();
	const Frame first = m.Read(GAME);
	ASSERT_EQ(first[Valid], 1);
	EXPECT_EQ(first[Money], 270);
	EXPECT_EQ(first[Orbs], 4);
	EXPECT_EQ(first[OrbsCap], 200);
	EXPECT_EQ(first[Points], 0);
	EXPECT_EQ(first[Points + 1], 8);
	EXPECT_EQ(first[Points + 3], 21);
	EXPECT_EQ(first[Points + 4], 45);
	EXPECT_EQ(first[Points + 5], 0x59544943);
	EXPECT_EQ(first[Goals], 0);
	EXPECT_EQ(first[Points + 49], 480);
	EXPECT_EQ(first[Points + 50], 39);
	m.Put(0x7da310, 10);
	EXPECT_EQ(m.Read(GAME), first);
	m.Put<u8>(RECORDS + 32, 2);
	m.Put<u8>(RECORDS + 9 * 16 + 1, 0x6e);
	const Frame hint = m.Read(GAME);
	EXPECT_EQ(hint[Goals], 1);
	EXPECT_EQ(hint[Points + 13], 0x4e45504f);
	EXPECT_EQ(hint[Points + 2], 5);
	m.Put(RECORDS + 40, 0x02000120);
	m.Put(0x642d94, 180.0f);
	const Frame done = m.Read(GAME);
	EXPECT_EQ(done[Goals], 0);
	EXPECT_EQ(done[Points], 1);
	EXPECT_EQ(done[Money], 180);
	EXPECT_EQ(done[Orbs], 4);
}

TEST(GamePanels, JakAndDaxterKeepsUnannouncedRoutesAndMenusOffThePage)
{
	auto m = Exploring();
	m.Put<u8>(RECORDS + 103 * 16, 0);
	EXPECT_EQ(m.Read(GAME)[Points + 4], 0);
	m.Put<u8>(RECORDS + 102 * 16, 0);
	m.Put<u8>(RECORDS + 109 * 16, 7);
	EXPECT_EQ(m.Read(GAME)[Points + 4], 20);
	m.Put<u8>(RECORDS + 102 * 16, 6);
	m.Put<u8>(RECORDS + 103 * 16, 6);
	m.Put<u8>(RECORDS + 105 * 16, 3);
	EXPECT_EQ(m.Read(GAME)[Points + 4], 72);
	m.Put<u8>(RECORDS + 108 * 16, 6);
	EXPECT_EQ(m.Read(GAME)[Points + 4], 0);
	ExpectRejected(m, GAME, 0x7da310, 24, "title");
	ExpectRejected(m, GAME, 0x7da310, 23, "demo");
	ExpectRejected(m, GAME, 0x14d5b4, 0x18fe38, "menu");
	ExpectRejected(m, GAME, 0x16b354, 0x841, "movie");
	ExpectRejected(m, GAME, 0x642d94, 490.0f, "more orbs in hand than collected");
	ExpectRejected(m, GAME, 0x7f41f4, 35, "oversized area name");
	ExpectRejected(m, GAME, 0x8d4cf4, 0xfffffff0u, "broken task pointer");
}

TEST(GamePanels, JakAndDaxterOnlyMovesTheDrawsThatAreReplaced)
{
	auto m = Exploring();
	m.Put(0x149f2c, 0x161f24);
	m.Put(0x161f24, 0x03e00008);
	m.Put(0x8d41f4, 0x14c404);
	m.Put(0x8d4274, 0x14bd2c);
	m.Put(0x8d42f4, 0x14903c);
	m.Put(0x8d2cd0, 0x67bbf4);
	m.Put(0x8d2020, 0x67bbf4);
	m.Put(0x8d4240, 0x8cffac);
	m.Put(0x8d42c0, 0x8cf764);
	m.Put(0x8d4340, 0x8cec94);
	m.Put(0x8d2cdc, 399);
	m.Put(0x8d202c, 256);
	ExpectTheReaderDoesNotNotice(GAME, m.Bytes());
	const auto before = m.Bytes();
	OwnDisplay display;
	ASSERT_TRUE(display.Update(GAME, m.Bytes(), Bit(Item::Money), false));
	EXPECT_EQ(Memory{m.Bytes()}.Read(0x8d4240), 0x161f24u);
	EXPECT_EQ(Memory{m.Bytes()}.Read(0x8d2cdc), 1024u);
	EXPECT_EQ(Memory{m.Bytes()}.Read(0x8d42c0), 0x8cf764u);
	EXPECT_EQ(Memory{m.Bytes()}.Read(0x8d4340), 0x8cec94u);
	EXPECT_TRUE(display.Update(GAME, m.Bytes(), ~0u, true));
	EXPECT_EQ(m.Bytes(), before);
	m.Put(0x8d42c0, 0x8cf768);
	EXPECT_FALSE(display.Update(GAME, m.Bytes(), ~0u, false));
}
