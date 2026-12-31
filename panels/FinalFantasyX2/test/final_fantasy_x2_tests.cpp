// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GamePanelTestSupport.h"
#include "GamePanels/FinalFantasyX2Frame.h"
#include "GamePanels/Panel.h"

using namespace GamePanelTest;

namespace
{
	constexpr Game X2 = Game::FinalFantasyX2;
	constexpr u32 START = 0xc00000, RIKKU = START + 0x1580, PAINE = RIKKU + 0x1580;
	constexpr u32 ROWS = 0x53e6e8, BRANCH = 0x229ccc;
	GuestMemory Fight()
	{
		GuestMemory mem;
		mem.Put(0x51b860, START);
		mem.Put(0x36a8e0, 1);
		mem.Put(0x37c348, 1);
		mem.Put(0x37c34c, 1);
		mem.Put(0x53cf58, 2);
		mem.Put(0x53cfe4, 0x53cf60);
		mem.Put(0x53cf60, 1);
		mem.Put(0x53cf64, 2);
		mem.Put(ROWS - 8, 0x302);
		mem.Put(ROWS, 1);
		mem.Put(ROWS + 0x11c, 2);
		mem.Put(0x53d10c, 1);
		mem.Put(0x53d048, 2);
		mem.Put(0x37c8f2, 2);
		for (u32 id = 1; id <= 2; ++id)
		{
			const u32 fighter = START + id * 0x1580;
			mem.Put<u8>(fighter + 0x16, id);
			mem.Put<u16>(fighter + 0x620, id == 1 ? 0x5001 : 0x5004);
			mem.Put(fighter + 0x16c, 188);
			mem.Put(fighter + 0x13c, 204);
			mem.Put(fighter + 0x170, 23);
			mem.Put(fighter + 0x140, 23);
			mem.Put(fighter + 0x794, 12000);
		}
		mem.Put(RIKKU + 0x790, 3000);
		mem.Put(PAINE + 0x790, -79);
		mem.Put(BRANCH, 0x1040000b);
		mem.Put(BRANCH + 4, 0x3c020054);
		return mem;
	}
} // namespace

TEST(GamePanels, FinalFantasyX2BattleOrderAndTimers)
{
	auto mem = Fight();
	const auto frame = mem.Read(X2);
	ASSERT_EQ(frame[Valid], 1);
	EXPECT_EQ(frame[Members], 2);
	EXPECT_EQ(frame[Selected], 1);
	EXPECT_EQ(frame[Points + 13], 0x101);
	EXPECT_EQ(frame[Points + 25], 0x10402);
	EXPECT_EQ(frame[Points + 16], 0x00170017);
	EXPECT_EQ(frame[Points + 17], 9000);
	EXPECT_EQ(frame[Points + 29], 12000);
	ExpectRejected(mem, X2, 0x36a8e0, 0, "film");
	ExpectRejected(mem, X2, 0x37c348, 0, "window closed");
	ExpectRejected(mem, X2, 0x53f0b0, 1, "another display");
	ExpectRejected(mem, X2, 0x51b860, 0x1ffff00, "incomplete allocation");
	ExpectRejected(mem, X2, 0x53cf58, 4, "too many participants");
	ExpectRejected(mem, X2, ROWS + 0x11c, 1, "stale party row");
	ExpectRejected(mem, X2, RIKKU + 0x16c, 205, "excess HP");
	ExpectRejected(mem, X2, RIKKU + 0x170, 24, "excess MP");
}

TEST(GamePanels, FinalFantasyX2PreviewDoesNotEquipOrCountAsVisited)
{
	auto mem = Fight();
	mem.Put(0x37c8f2, 1);
	mem.Put(0x373f14, 1);
	mem.Put(0x372900, 0x81);
	mem.Put(0x46b40c, 0x800000);
	mem.Put(0x800024, 0x100);
	mem.Put(0x800100, 0x801000);
	mem.Put(0x801000, 2);
	for (u32 i = 0; i < 2; ++i)
	{
		const u32 at = 0x801004 + 32 * i;
		mem.Put(at + 4, 0x02000200 + i * 0x200);
		mem.Put<u8>(at + 8, 1 - i);
		mem.Put<u8>(at + 9, 255);
		for (u32 j = 10; j < 16; ++j)
			mem.Put<u8>(at + j, 255);
	}
	mem.Put(0x36c138, 0x900000);
	mem.Put(0x900000, 1);
	mem.Put(0x900014, 72);
	mem.Put(0x900018, 72);
	mem.Put(0x90001c, 32);
	mem.Put<u8>(0x900068, 'T' + 15);
	mem.Put(0x5ac790, 1);
	mem.Put(0x46b550, 1);
	mem.Put(0x46b560, 1);
	mem.Put<u16>(0x374956, 0x5008);
	mem.Put(0x37493c, 142);
	mem.Put(0x374940, 45);
	const auto frame = mem.Read(X2);
	EXPECT_EQ(frame[Points], 0x10202);
	EXPECT_EQ(frame[Points + 1], 1);
	EXPECT_EQ(frame[Points + 2], 131);
	EXPECT_EQ(frame[Points + 3], 142);
	EXPECT_EQ(frame[Points + 4], 45);
	EXPECT_EQ(frame[Points + 5], 45);
	EXPECT_EQ(frame[Points + 14], 188);
	EXPECT_EQ(frame[Points + 15], 204);
	EXPECT_EQ(frame[Crowd + 1], 0x201);
	EXPECT_EQ(frame[Crowd + 3], 0x108);
	mem.Put(0x5ac790, 0);
	EXPECT_EQ(mem.Read(X2)[Points], 0x200);
	mem.Put<u8>(0x373f1c + 18, 1);
	mem.Put(0x801000, 3);
	mem.Put(0x801044, 2);
	mem.Put(0x801048, 0x04000300);
	mem.Put(0x80104c, 0xffff0100u);
	mem.Put(0x801050, -1);
	mem.Put(0x80100c, 0xffffff02u);
	mem.Put(0x80102c, 0xffffff02u);
	mem.Put(0x5ad248, 5);
	const auto gated = mem.Read(X2);
	EXPECT_EQ(gated[Points], 0x304);
	EXPECT_EQ(gated[Points + 1], 1);
	EXPECT_EQ(gated[Crowd + 5], 0x0a000300);
	mem.Put(0x80100c, 0xff);
	EXPECT_EQ(mem.Read(X2)[Points], 0);
}

TEST(GamePanels, FinalFantasyX2UsesTheFrontOfTheActionQueueOnly)
{
	auto mem = Fight();
	mem.Put<u8>(RIKKU + 0xc1e, 1);
	mem.Put<u8>(RIKKU + 0xc1d, 7);
	const u32 command = RIKKU + 0xc50 + 7 * 0xcc;
	mem.Put(command + 0xa8, 1000);
	mem.Put(command + 0xac, 3000);
	const auto frame = mem.Read(X2);
	EXPECT_EQ(frame[Points + 13], 0x60101);
	EXPECT_EQ(frame[Points + 17], 2000);
	EXPECT_EQ(frame[Points + 18], 3000);
	mem.Put<u8>(RIKKU + 0xc1e, 0);
	EXPECT_EQ(mem.Read(X2)[Points + 17], 9000);
}

TEST(GamePanels, FinalFantasyX2KeepsOtherWindowsAndRestoresTheParty)
{
	auto mem = Fight();
	ExpectTheReaderDoesNotNotice(X2, mem.Bytes());
	const u32 items = Bit(Item::Party);
	OwnDisplay display;
	EXPECT_TRUE(display.Update(X2, mem.Bytes(), items, false));
	EXPECT_EQ(Memory{mem.Bytes()}.Read(BRANCH), 0x104001a7u);
	EXPECT_TRUE(AfterLoading().Update(X2, mem.Bytes(), 0, false));
	EXPECT_EQ(Memory{mem.Bytes()}.Read(BRANCH), 0x1040000bu);
	for (const u32 address : {0x53f464u, ROWS + 0x5e, ROWS - 7, BRANCH + 4, BRANCH})
	{
		auto changed = Fight();
		changed.Put<u8>(address, 1);
		EXPECT_FALSE(OwnDisplay().Update(X2, changed.Bytes(), items, false));
	}
}
