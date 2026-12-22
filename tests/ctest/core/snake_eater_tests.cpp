// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Metal Gear Solid 3's panel.

#include "GamePanels/GamePanels.h"
#include "GamePanelTestSupport.h"

#include <string_view>

using namespace GamePanelTest;

namespace
{
	// The ring of running objects: its own node, an object, the camouflage gauge, and back to the node.
	constexpr u32 SNAKE_RING = 0x213810, SNAKE_OTHER = 0x00900000, SNAKE_GAUGE = 0x00900100, SNAKE_NAMES = 0x00900200;

	void PutText(GuestMemory& mem, u32 addr, std::string_view text)
	{
		for (const char c : text)
			mem.Put(addr++, c);
		mem.Put(addr, '\0');
	}

	GuestMemory SnakeEaterPlaying()
	{
		GuestMemory mem;
		mem.Put<u32>(0x1d5b38, PLAYER);
		mem.Put<u32>(0x1d74a0, PLAYER);
		mem.Put<u32>(0x1d7444, 1);
		mem.Put<s16>(PLAYER + 0x684, 300);
		mem.Put<s16>(PLAYER + 0x686, 400);
		mem.Put<s16>(PLAYER + 0xa4a, 25000);
		mem.Put<s16>(PLAYER + 0xa4c, 30000);
		mem.Put<s8>(PLAYER + 0x67e, 5);
		mem.Put<s8>(PLAYER + 0x67f, -1);
		mem.Put<s32>(0x1d7448, -255);
		mem.Put<u32>(SNAKE_RING + 0x10, SNAKE_OTHER);
		mem.Put<u32>(SNAKE_OTHER + 0x10, SNAKE_GAUGE);
		mem.Put<u32>(SNAKE_GAUGE + 0x10, SNAKE_RING);
		mem.Put<u32>(SNAKE_OTHER + 0x38, SNAKE_NAMES);
		mem.Put<u32>(SNAKE_GAUGE + 0x38, SNAKE_NAMES + 0x20);
		PutText(mem, SNAKE_NAMES, "NewPlayerGauges");
		PutText(mem, SNAKE_NAMES + 0x20, "NewCamoufGauge");
		return mem;
	}
} // namespace

TEST(GamePanels, SnakeEater)
{
	const GuestMemory good = SnakeEaterPlaying();
	const Frame f = good.Read(Game::SnakeEater);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Health], 300);
	EXPECT_EQ(f[Capacity], 400);
	EXPECT_EQ(f[Stamina], 25000);
	EXPECT_EQ(f[StaminaCap], 30000);
	EXPECT_EQ(f[Uniform], 5);
	EXPECT_EQ(f[Face], -1);
	EXPECT_EQ(f[Camo], -25);

	const auto hidden = [&](u32 addr, u32 value, const char* what) {
		GuestMemory mem = good;
		mem.Put(addr, value);
		const Frame frame = mem.Read(Game::SnakeEater);
		EXPECT_EQ(frame[Valid], 1) << what;
		EXPECT_EQ(frame[Camo], -101) << what;
	};
	hidden(SNAKE_OTHER + 0x10, SNAKE_RING, "an area without the gauge");
	hidden(SNAKE_RING + 0x10, 0, "no objects");
	hidden(SNAKE_OTHER + 0x10, 0, "a ring that breaks off");
	hidden(SNAKE_OTHER + 0x10, 0xfffffff0, "a ring that leaves memory");
	hidden(SNAKE_OTHER + 0x10, SNAKE_OTHER, "a ring that never comes back");
	hidden(SNAKE_GAUGE + 0x38, 0, "an object without a name");
	hidden(SNAKE_GAUGE + 0x38, 0x01fffff8, "a name at the end of memory");
	hidden(SNAKE_NAMES + 0x20 + 14, 'X', "a longer name");
	hidden(SNAKE_GAUGE + 0x44, 1, "gauge switched off");
	hidden(0x24ec90, 8, "radio call or survival viewer");
	hidden(0x24ec94, 8, "radio call or survival viewer, second flag");
	hidden(0x1d7448, 1001, "index out of range");

	const Game game = Game::SnakeEater;
	ExpectRejected<u32>(good, game, 0x1d5b38, 0, "no player");
	ExpectRejected<u32>(good, game, 0x1d74a0, 0, "no gauges");
	ExpectRejected<u32>(good, game, 0x1d7444, 0, "gauges off");
	ExpectRejected<s16>(good, game, PLAYER + 0x684, -1, "negative life");
	ExpectRejected<s16>(good, game, PLAYER + 0x684, 401, "more life than fits");
	ExpectRejected<s16>(good, game, PLAYER + 0x686, 0, "no life capacity");
	ExpectRejected<s16>(good, game, PLAYER + 0xa4a, -1, "negative stamina");
	ExpectRejected<s16>(good, game, PLAYER + 0xa4a, 30001, "more stamina than fits");
	ExpectRejected<s16>(good, game, PLAYER + 0xa4c, 0, "no stamina capacity");
}
