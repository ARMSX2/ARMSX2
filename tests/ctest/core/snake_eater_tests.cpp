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
	struct Edition
	{
		Game game;
		u32 player, gauges, active, status, ring, camo_ring, clothes, life, stamina;
	};
	constexpr Edition SUBSISTENCE = {Game::SnakeEater, 0x1d5b38, 0x1d74a0, 0x1d7444, 0x24ec90, 0x213810, 0x213810, 0x67e, 0x684, 0xa4a};
	constexpr Edition US = {Game::SnakeEaterOriginal, 0x1d30a8, 0x1d4a20, 0x1d49c4, 0x23cc10, 0x210bf0, 0x210c80, 0x646, 0x64c, 0xa12};
	constexpr Edition EUROPE = {Game::SnakeEaterEurope, 0x1d4c08, 0x1d6560, 0x1d6504, 0x2407d0, 0x214770, 0x214770, 0x67e, 0x684, 0xa4a};

	class SnakeEater : public testing::TestWithParam<Edition>
	{
	protected:
		const Edition& e = GetParam();
		const Game game = e.game;
	};

	INSTANTIATE_TEST_SUITE_P(Discs, SnakeEater, testing::Values(SUBSISTENCE, US, EUROPE),
		[](const testing::TestParamInfo<Edition>& info) {
			return info.param.game == US.game ? "US" : info.param.game == EUROPE.game ? "Europe" : "Subsistence";
		});

	// The gauges can run in the same ring or in separate rings.
	constexpr u32 SNAKE_LIFE = 0x00900000, SNAKE_OTHER = 0x00900080, SNAKE_GAUGE = 0x00900100, SNAKE_NAMES = 0x00900200;

	void PutText(GuestMemory& mem, u32 addr, std::string_view text)
	{
		for (const char c : text)
			mem.Put(addr++, c);
		mem.Put(addr, '\0');
	}

	GuestMemory SnakeEaterPlaying(const Edition& e)
	{
		GuestMemory mem;
		mem.Put<u32>(e.player, PLAYER);
		mem.Put<u32>(e.gauges, PLAYER);
		mem.Put<u32>(e.active, 1);
		mem.Put<s16>(PLAYER + e.life, 300);
		mem.Put<s16>(PLAYER + e.life + 2, 400);
		mem.Put<s16>(PLAYER + e.stamina, 25000);
		mem.Put<s16>(PLAYER + e.stamina + 2, 30000);
		mem.Put<s8>(PLAYER + e.clothes, 5);
		mem.Put<s8>(PLAYER + e.clothes + 1, -1);
		mem.Put<s32>(e.active + 4, -255);
		mem.Put<u32>(e.ring + 0x10, SNAKE_LIFE);
		mem.Put<u32>(SNAKE_LIFE + 0x10, e.ring == e.camo_ring ? SNAKE_OTHER : e.ring);
		if (e.ring != e.camo_ring)
			mem.Put<u32>(e.camo_ring + 0x10, SNAKE_OTHER);
		mem.Put<u32>(SNAKE_OTHER + 0x10, SNAKE_GAUGE);
		mem.Put<u32>(SNAKE_GAUGE + 0x10, e.camo_ring);
		mem.Put<u32>(SNAKE_LIFE + 0x38, SNAKE_NAMES);
		mem.Put<u32>(SNAKE_GAUGE + 0x38, SNAKE_NAMES + 0x20);
		PutText(mem, SNAKE_NAMES, "NewPlayerGauges");
		PutText(mem, SNAKE_NAMES + 0x20, "NewCamoufGauge");
		return mem;
	}
} // namespace

TEST(GamePanels, IdentifiesSnakeEaterDiscs)
{
	EXPECT_EQ(Identify("SLUS-21359", 0x053D2239), SUBSISTENCE.game);
	EXPECT_EQ(Identify("SLUS-20915", 0xAA31B5BF), US.game);
	EXPECT_EQ(Identify("SLES-82013", 0x086273D2), EUROPE.game);
	EXPECT_EQ(Identify("SLUS-20915", 0x053D2239), Game::None);
	EXPECT_EQ(Identify("SLUS-21359", 0xAA31B5BF), Game::None);
	EXPECT_EQ(Identify("SLES-82013", 0xAA31B5BF), Game::None);
	EXPECT_EQ(Identify("SLUS-20915", 0x086273D2), Game::None);
}

TEST_P(SnakeEater, ReadsTheGauges)
{
	const GuestMemory good = SnakeEaterPlaying(e);
	const Frame f = good.Read(game);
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
		const Frame frame = mem.Read(game);
		EXPECT_EQ(frame[Valid], 1) << what;
		EXPECT_EQ(frame[Camo], -101) << what;
	};
	hidden(SNAKE_OTHER + 0x10, e.camo_ring, "an area without the gauge");
	hidden(e.camo_ring + 0x10, 0, "no objects");
	hidden(SNAKE_OTHER + 0x10, 0, "a ring that breaks off");
	hidden(SNAKE_OTHER + 0x10, 0xfffffff0, "a ring that leaves memory");
	hidden(SNAKE_OTHER + 0x10, SNAKE_OTHER, "a ring that never comes back");
	hidden(SNAKE_GAUGE + 0x38, 0, "an object without a name");
	hidden(SNAKE_GAUGE + 0x38, 0x01fffff8, "a name at the end of memory");
	hidden(SNAKE_NAMES + 0x20 + 14, 'X', "a longer name");
	hidden(SNAKE_GAUGE + 0x44, 1, "gauge switched off");
	hidden(e.status, 8, "radio call or survival viewer");
	hidden(e.status + 4, 8, "radio call or survival viewer, second flag");
	hidden(e.active + 4, 1001, "index out of range");
	hidden(e.active + 4, static_cast<u32>(-1001), "index below range");

	ExpectRejected<u32>(good, game, e.player, 0, "no player");
	ExpectRejected<u32>(good, game, e.gauges, 0, "no gauges");
	ExpectRejected<u32>(good, game, e.active, 0, "gauges off");
	ExpectRejected<s16>(good, game, PLAYER + e.life, -1, "negative life");
	ExpectRejected<s16>(good, game, PLAYER + e.life, 401, "more life than fits");
	ExpectRejected<s16>(good, game, PLAYER + e.life + 2, 0, "no life capacity");
	ExpectRejected<s16>(good, game, PLAYER + e.stamina, -1, "negative stamina");
	ExpectRejected<s16>(good, game, PLAYER + e.stamina, 30001, "more stamina than fits");
	ExpectRejected<s16>(good, game, PLAYER + e.stamina + 2, 0, "no stamina capacity");

	GuestMemory empty = good;
	empty.Put<s16>(PLAYER + e.life, 0);
	empty.Put<s16>(PLAYER + e.stamina, 0);
	EXPECT_EQ(empty.Read(game)[Valid], 1);
	ExpectRejected<s16>(empty, game, PLAYER + e.life + 2, 0, "no life gauge");
	ExpectRejected<s16>(empty, game, PLAYER + e.stamina + 2, 0, "no stamina gauge");
	empty.Put<s16>(e.life + 2, 400);
	empty.Put<s16>(e.stamina + 2, 30000);
	ExpectRejected<u32>(empty, game, e.player, 0, "a player cannot be at address zero");
}

namespace
{
	/// A gauge's layout, its list of elements, and the element that holds the others: the second of the list.
	constexpr u32 LIFE_LAYOUT = 0x00901000, INDEX_LAYOUT = 0x00903000;
	constexpr u32 LIFE_WORD = LIFE_LAYOUT + 0x810, INDEX_WORD = INDEX_LAYOUT + 0x810;

	GuestMemory SnakeEaterWithItsGauges(const Edition& e)
	{
		GuestMemory mem = SnakeEaterPlaying(e);
		for (const auto& [object, layout, name] : {std::tuple(SNAKE_LIFE, LIFE_LAYOUT, 0xff07c79cu), {SNAKE_GAUGE, INDEX_LAYOUT, 0x011b3a31u}})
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

TEST_P(SnakeEater, DoesNotFollowMissingPointersIntoLowMemory)
{
	// A broken link must stop the search even when the next field looks right at address zero.
	GuestMemory good = SnakeEaterWithItsGauges(e);
	good.Put<u32>(0x40, LIFE_LAYOUT);
	good.Put<u32>(0x48, LIFE_LAYOUT + 0x400);
	good.Put<u32>(0x3c, 2);
	good.Put<u32>(0, LIFE_WORD - 0x10);
	good.Put<u32>(0xc, 0x07c79c);
	good.Put<u32>(0x10, 0x12700000);
	for (const u32 link : {SNAKE_LIFE + 0x38, SNAKE_LIFE + 0x40, LIFE_LAYOUT + 0x48, LIFE_LAYOUT + 0x408})
	{
		GuestMemory mem = good;
		mem.Put<u32>(link, 0);
		const auto before = mem.Bytes();
		EXPECT_FALSE(OwnDisplay().Update(game, mem.Bytes(), Bit(Item::Health) | Bit(Item::Stamina), false));
		EXPECT_EQ(mem.Bytes(), before);
	}
}

TEST_P(SnakeEater, GaugesLeaveTheScreen)
{
	constexpr u32 life = Bit(Item::Health) | Bit(Item::Stamina), all = life | Bit(Item::Camouflage);
	const GuestMemory good = SnakeEaterWithItsGauges(e);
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

TEST_P(SnakeEater, KeepsHiddenWhatItHidesItself)
{
	// With and without the bit that has an element laid out again.
	for (const u32 word : {0x12300000u, 0x12b00000u})
	{
		GuestMemory mem = SnakeEaterWithItsGauges(e);
		mem.Put(LIFE_WORD, word);
		mem.Put(INDEX_WORD, word);
		const std::vector<u8> before = mem.Bytes();
		for (OwnDisplay display : {OwnDisplay(), AfterLoading()})
		{
			for (const u32 items : {0u, ~0u, 0u})
			{
				EXPECT_FALSE(display.Update(game, mem.Bytes(), items, false)) << std::hex << word << " " << items;
				EXPECT_FALSE(display.Update(game, mem.Bytes(), items, true)) << std::hex << word << " " << items;
			}
		}
		EXPECT_EQ(mem.Bytes(), before) << std::hex << word;
	}
}

TEST_P(SnakeEater, GaugesComeBackWithoutTheirList)
{
	const std::vector<u8> memory = SnakeEaterWithItsGauges(e).Bytes();
	OwnDisplay display;
	std::vector<u8> without_ring = memory;
	ASSERT_TRUE(display.Update(game, without_ring, ~0u, false));
	std::memset(&without_ring[e.ring + 0x10], 0, 4);
	std::memset(&without_ring[e.camo_ring + 0x10], 0, 4);
	EXPECT_TRUE(display.Update(game, without_ring, 0, false));
	for (const u32 word : {LIFE_WORD, INDEX_WORD})
		EXPECT_EQ(without_ring[word + 2] & 0xc0, 0xc0) << "visible, and laid out again";
	ExpectNothingIsWrittenTo(game, memory, e.ring + 0x10, {LIFE_WORD - 4, INDEX_WORD - 4});
}

TEST_P(SnakeEater, GaugesAreFoundOnTheirOwn)
{
	const GuestMemory good = SnakeEaterWithItsGauges(e);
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
	for (const auto& [object, layout, word, other] : {std::tuple(SNAKE_LIFE, LIFE_LAYOUT, LIFE_WORD, INDEX_WORD),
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
