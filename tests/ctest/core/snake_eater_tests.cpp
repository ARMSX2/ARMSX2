// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Metal Gear Solid 3's panel.

#include "GamePanels/GamePanels.h"
#include "GamePanelTestSupport.h"

#include <string_view>
#include <tuple>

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

namespace
{
	/// A gauge's layout, its list of elements, and the element that holds the others: the second of the list.
	constexpr u32 LIFE_LAYOUT = 0x00901000, INDEX_LAYOUT = 0x00903000;
	constexpr u32 LIFE_WORD = LIFE_LAYOUT + 0x810, INDEX_WORD = INDEX_LAYOUT + 0x810;

	GuestMemory SnakeEaterWithItsGauges()
	{
		GuestMemory mem = SnakeEaterPlaying();
		for (const auto& [object, layout, name] : {std::tuple(SNAKE_OTHER, LIFE_LAYOUT, 0xff07c79cu), {SNAKE_GAUGE, INDEX_LAYOUT, 0x011b3a31u}})
		{
			mem.Put<u32>(object + 0x40, layout);
			mem.Put<u32>(layout + 0x3c, 2);
			mem.Put<u32>(layout + 0x48, layout + 0x400);
			mem.Put<u32>(layout + 0x400, layout + 0x700);
			mem.Put<u32>(layout + 0x408, layout + 0x800);
			mem.Put<u32>(layout + 0x710, 0x12700000); // the game shows the first one again by itself
			mem.Put<u32>(layout + 0x80c, name);
			mem.Put<u32>(layout + 0x810, 0x12700000);
		}
		return mem;
	}
} // namespace

TEST(GamePanels, SnakeEatersGaugesLeaveTheScreen)
{
	constexpr Game game = Game::SnakeEater;
	constexpr u32 life = Bit(Item::Health) | Bit(Item::Stamina), all = life | Bit(Item::Camouflage);
	const GuestMemory good = SnakeEaterWithItsGauges();
	GuestMemory mem = good, expected = good;
	const Frame frame = good.Read(game);
	OwnDisplay display;
	EXPECT_FALSE(display.Update(game, mem.Bytes(), Bit(Item::Health), false)) << "life and stamina go together";
	EXPECT_TRUE(display.Update(game, mem.Bytes(), life, false));
	expected.Put<u32>(LIFE_WORD, 0x12300000);
	EXPECT_EQ(mem.Bytes(), expected.Bytes());
	EXPECT_TRUE(display.Update(game, mem.Bytes(), all, false));
	expected.Put<u32>(INDEX_WORD, 0x12300000);
	EXPECT_EQ(mem.Bytes(), expected.Bytes());
	EXPECT_FALSE(display.Update(game, mem.Bytes(), all, false));
	EXPECT_EQ(mem.Read(game), frame);

	// They come back with the bit that has them laid out again, which the game clears.
	EXPECT_TRUE(display.Update(game, mem.Bytes(), 0, false));
	expected.Put<u32>(LIFE_WORD, 0x12f00000);
	expected.Put<u32>(INDEX_WORD, 0x12f00000);
	EXPECT_EQ(mem.Bytes(), expected.Bytes());
	EXPECT_FALSE(display.Update(game, mem.Bytes(), 0, false));
}

TEST(GamePanels, SnakeEaterKeepsHiddenWhatItHidesItself)
{
	// With and without the bit that has an element laid out again.
	for (const u32 word : {0x12300000u, 0x12b00000u})
	{
		GuestMemory mem = SnakeEaterWithItsGauges();
		mem.Put(LIFE_WORD, word);
		mem.Put(INDEX_WORD, word);
		const std::vector<u8> before = mem.Bytes();
		for (OwnDisplay display : {OwnDisplay(), AfterLoading()})
		{
			for (const u32 items : {0u, ~0u, 0u})
			{
				EXPECT_FALSE(display.Update(Game::SnakeEater, mem.Bytes(), items, false)) << std::hex << word << " " << items;
				EXPECT_FALSE(display.Update(Game::SnakeEater, mem.Bytes(), items, true)) << std::hex << word << " " << items;
			}
		}
		EXPECT_EQ(mem.Bytes(), before) << std::hex << word;
	}
}

TEST(GamePanels, SnakeEatersGaugesComeBackWithoutTheirList)
{
	const std::vector<u8> memory = SnakeEaterWithItsGauges().Bytes();
	OwnDisplay display;
	std::vector<u8> without_ring = memory;
	ASSERT_TRUE(display.Update(Game::SnakeEater, without_ring, ~0u, false));
	std::memset(&without_ring[SNAKE_RING + 0x10], 0, 4);
	EXPECT_TRUE(display.Update(Game::SnakeEater, without_ring, 0, false));
	for (const u32 word : {LIFE_WORD, INDEX_WORD})
		EXPECT_EQ(without_ring[word + 2] & 0xc0, 0xc0) << "visible, and laid out again";
	ExpectNothingIsWrittenTo(Game::SnakeEater, memory, SNAKE_RING + 0x10, {LIFE_WORD - 4, INDEX_WORD - 4});
}

TEST(GamePanels, SnakeEatersGaugesAreFoundOnTheirOwn)
{
	constexpr Game game = Game::SnakeEater;
	const GuestMemory good = SnakeEaterWithItsGauges();
	// Each of these takes one gauge away, or makes it look different.
	const auto expect_left_alone = [&](u32 address, u32 value, u32 word, u32 other) {
		SCOPED_TRACE(testing::Message() << std::hex << address << " " << value);
		GuestMemory mem = good;
		mem.Put(address, value);
		GuestMemory expected = mem;
		expected.Put<u32>(other, 0x12300000);
		EXPECT_TRUE(OwnDisplay().Update(game, mem.Bytes(), ~0u, false));
		EXPECT_EQ(mem.Bytes(), expected.Bytes()) << word;
	};
	for (const auto& [object, layout, word, other] : {std::tuple(SNAKE_OTHER, LIFE_LAYOUT, LIFE_WORD, INDEX_WORD),
			 {SNAKE_GAUGE, INDEX_LAYOUT, INDEX_WORD, LIFE_WORD}})
	{
		expect_left_alone(object + 0x38, 0, word, other);
		for (const u32 wild : {0u, 3u, 0x01fffffcu, 0xfffffffcu})
		{
			expect_left_alone(object + 0x40, wild, word, other);
			expect_left_alone(layout + 0x48, wild, word, other);
			expect_left_alone(layout + 0x408, wild, word, other);
		}
		expect_left_alone(layout + 0x3c, 1, word, other);
		expect_left_alone(layout + 0x3c, 257, word, other);
		expect_left_alone(layout + 0x80c, 0x07c79d, word, other);
	}
}
