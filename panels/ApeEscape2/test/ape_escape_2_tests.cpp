// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Ape Escape 2: the reader, what comes off its screen, and its pictures.

#include "panels/ApeEscape2/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <cstring>
#include <functional>
#include <string>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::ApeEscape2;
	constexpr u32 OBJECTS = 0x5c2f30, HANDLES = 0x5c4f30, IN_USE = 0x73277469, WINDOW = 0x1a00000, DISPLAY = 0x1a10000, LEVELS = 0x1a20000;
	constexpr u32 WINDOW_NUMBER = 0x123, DISPLAY_NUMBER = 0x7ff, PARK = 2, BOSS = 11, HOLE = 33;
	constexpr u32 COOKIES = DISPLAY + 0x1c4, GADGET_LIGHT = DISPLAY + 0x1d0, COINS_AT = 0x52d788, LIVES_AT = 0x52d87c, MONKEYS_AT = 0x52d890;
	constexpr u32 PICTURES = 0x5e7fb0, FILES = 0x1b00000, FILE_SIZE = 0x21000;

	void PutObject(GuestMemory& mem, u32 number, u32 at)
	{
		mem.Put(OBJECTS + number * 4, at);
		mem.Put(HANDLES + number * 16, number);
		mem.Put(HANDLES + number * 16 + 8, IN_USE);
	}

	/// In the first level, with three cookies and a broken one, four gadgets, and three monkeys to catch.
	GuestMemory InThePark()
	{
		GuestMemory mem;
		mem.Put(0x48cc70, WINDOW_NUMBER);
		mem.Put(0x48cc78, IN_USE);
		PutObject(mem, WINDOW_NUMBER, WINDOW);
		PutObject(mem, DISPLAY_NUMBER, DISPLAY);
		mem.Put(WINDOW + 0x50, DISPLAY_NUMBER);
		mem.Put(WINDOW + 0x60, 0x245bf0);
		mem.Put(DISPLAY + 0x18, 1);
		mem.Put(COOKIES, 0xabcd0001u); // only the lower half counts
		for (u32 i = 0; i < 4; i++)
			mem.Put(DISPLAY + 0x1cc + i * 4, 1.0f);
		mem.Put(0x3b20d4, 3);
		mem.Put(0x3b2104, 8); // nothing that halts it
		mem.Put(0x3e0664, 1);
		mem.Put(0x3e0668, 12);
		mem.Put(0x3e066c, 35);
		mem.Put(0x3e0670, 47);
		for (u32 i = 0; i < 4; i++)
			mem.Put(0x4d4d1c + i * 4, 9 + i);
		mem.Put(0x4d4d2c, 2);
		mem.Put(0x3b2118, PARK);
		mem.Put(0x536468, LEVELS);
		mem.Put(LEVELS + PARK * 0x30 + 4, 1);
		mem.Put(LEVELS + BOSS * 0x30 + 4, 2);
		mem.Put(LEVELS + 1 * 0x30 + 4, 4);
		mem.Put(LEVELS + 30 * 0x30 + 4, 3);
		mem.Put(LEVELS + 47 * 0x30 + 4, 1); // behind the last one
		mem.Put(0x53c0c8, 3);
		mem.Put(0x53c0c4, 11);
		mem.Put(COINS_AT, 0.42f);
		mem.Put(LIVES_AT, 0.12f);
		mem.Put(MONKEYS_AT, 0x3f5c28f5);
		return mem;
	}

	GuestMemory With(const std::function<void(GuestMemory&)>& change)
	{
		GuestMemory mem = InThePark();
		change(mem);
		return mem;
	}

	s32 Value(const GuestMemory& mem, u32 value) { return mem.Read(GAME)[Points + value]; }

	u32 WordAt(const std::vector<u8>& memory, u32 address)
	{
		u32 value;
		std::memcpy(&value, &memory[address], sizeof(value));
		return value;
	}
} // namespace

TEST(GamePanels, ApeEscape2ShowsWhatTheGameShows)
{
	const Frame f = InThePark().Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	const s32 expected[] = {1, 3, 1, 9, 10, 11, 12, 2, 0, 12, 47, 3, 11};
	static_assert(std::size(expected) == APE_ESCAPE_FACE + 1);
	for (size_t i = 0; i < std::size(expected); i++)
		EXPECT_EQ(f[Points + i], expected[i]) << i;

	for (const auto& [health, whole, broken] : {std::tuple(50, 5, 0), std::tuple(41, 4, 1), std::tuple(10, 1, 0), std::tuple(9, 0, 1), std::tuple(0, 0, 0)})
	{
		const GuestMemory mem = With([&](GuestMemory& m) { m.Put(0x3e066c, health); });
		EXPECT_EQ(Value(mem, APE_ESCAPE_COOKIES_WHOLE), whole) << health;
		EXPECT_EQ(Value(mem, APE_ESCAPE_COOKIE_BROKEN), broken) << health;
	}
	for (const auto& [character, jacket] : {std::pair(1, 0), std::pair(2, 0), std::pair(3, 1), std::pair(4, 1), std::pair(5, 0)})
		EXPECT_EQ(Value(With([&](GuestMemory& m) { m.Put(0x3e0664, character); }), APE_ESCAPE_JACKET), jacket) << character;

	// The training has none, and says nothing of them.
	const GuestMemory training = With([](GuestMemory& mem) { mem.Put(COOKIES, 0xabcd0000u); });
	for (const u32 value : {APE_ESCAPE_HAS_COOKIES, APE_ESCAPE_COOKIES_WHOLE, APE_ESCAPE_COOKIE_BROKEN})
		EXPECT_EQ(Value(training, value), 0) << value;
	EXPECT_EQ(Value(training, APE_ESCAPE_LIVES), 12);
}

TEST(GamePanels, ApeEscape2CountsMonkeysOnlyWhereThereAreAny)
{
	const auto left = [](u32 level) { return Value(With([&](GuestMemory& mem) { mem.Put(0x3b2118, level); }), APE_ESCAPE_LEFT); };
	EXPECT_EQ(left(PARK), 3);
	EXPECT_EQ(left(BOSS), 3);
	EXPECT_EQ(left(HOLE), 0) << "what is left of the level before";
	EXPECT_EQ(left(1), 0) << "the base";
	EXPECT_EQ(left(30), 0) << "the training";
	EXPECT_EQ(left(47), 0) << "no level";
	const auto changed = [](u32 address, s32 value) { return With([&](GuestMemory& mem) { mem.Put(address, value); }); };
	for (const s32 count : {-1, 0, 100})
		EXPECT_EQ(Value(changed(0x53c0c8, count), APE_ESCAPE_LEFT), 0) << count;
	EXPECT_EQ(Value(changed(0x53c0c8, 99), APE_ESCAPE_LEFT), 99);
	for (const s32 face : {-1, 15})
		EXPECT_EQ(Value(changed(0x53c0c4, face), APE_ESCAPE_LEFT), 0) << face;
	EXPECT_EQ(Value(changed(0x53c0c4, 14), APE_ESCAPE_FACE), 14);
	const GuestMemory without = With([](GuestMemory& mem) {
		mem.Put(0x536468, 0);
		mem.Put(PARK * 0x30 + 4, 1);
	});
	EXPECT_EQ(Value(without, APE_ESCAPE_LEFT), 0) << "no levels are loaded";
	EXPECT_EQ(without.Read(GAME)[Valid], 1);
}

TEST(GamePanels, ApeEscape2HasNoPanelWithoutTheDisplay)
{
	const GuestMemory good = InThePark();
	ASSERT_EQ(good.Read(GAME)[Valid], 1);
	ExpectRejected<u32>(good, GAME, 0x48cc70, 0, "no window");
	const GuestMemory many = With([](GuestMemory& mem) { PutObject(mem, 0x800, WINDOW); });
	ExpectRejected<u32>(many, GAME, 0x48cc70, 0x800, "a number that cannot be");
	ExpectRejected<u32>(good, GAME, 0x48cc78, 0, "a handle that is not in use");
	for (const u32 number : {WINDOW_NUMBER, DISPLAY_NUMBER})
	{
		ExpectRejected<u32>(good, GAME, HANDLES + number * 16, number + 1, "another object by now");
		ExpectRejected<u32>(good, GAME, HANDLES + number * 16 + 8, 0, "an object that is gone");
		ExpectRejected<u32>(good, GAME, OBJECTS + number * 4, 0, "no object");
	}
	ExpectRejected<u32>(good, GAME, WINDOW + 0x60, 0x245bf4, "another window");
	ExpectRejected<u32>(good, GAME, WINDOW + 0x50, 0, "a window without memory");
	ExpectRejected<u32>(good, GAME, DISPLAY + 0x18, 0, "a film");
	ExpectRejected<u32>(good, GAME, 0x3b20d4, 11, "loading");
	ExpectRejected<u32>(good, GAME, 0x3b2104, 1, "the menu opens");
	ExpectRejected<u32>(good, GAME, 0x3b2104, 2, "the menu");
	for (const u32 light : {0x1cc, 0x1d4, 0x1d8})
		ExpectRejected(good, GAME, DISPLAY + light, 0.0f, "a dark display");
	ExpectRejected(good, GAME, DISPLAY + 0x1cc, NOT_A_NUMBER, "no number");
}

TEST(GamePanels, ApeEscape2RejectsValuesThatCannotBe)
{
	const GuestMemory good = InThePark();
	const struct
	{
		u32 address;
		s32 low, high; // that cannot be
	} LIMITS[] = {{0x3e066c, -1, 51}, {0x3e0668, -1, 100}, {0x3e0670, -1, 1000}, {0x4d4d2c, -1, 4}, {0x4d4d1c, -1, 13}, {0x4d4d28, -1, 13}};
	for (const auto& [address, low, high] : LIMITS)
	{
		ExpectRejected(good, GAME, address, low, "too low");
		ExpectRejected(good, GAME, address, high, "too high");
		for (const s32 value : {low + 1, high - 1})
			EXPECT_EQ(With([&](GuestMemory& mem) { mem.Put(address, value); }).Read(GAME)[Valid], 1) << std::hex << address << " " << value;
	}
}

TEST(GamePanels, ApeEscape2TakesEachPartOffByItself)
{
	const GuestMemory good = InThePark();
	ExpectTheReaderDoesNotNotice(GAME, good.Bytes());
	constexpr struct
	{
		Item item;
		u32 address, hidden;
	} SWITCHES[] = {{Item::Money, COINS_AT, 0x40a00000}, {Item::Party, LIVES_AT, 0x40a00000}, {Item::Goal, MONKEYS_AT, 0x40a00000},
		{Item::Health, COOKIES, 0xabcd0002}, {Item::Weapon, GADGET_LIGHT, 0}};
	for (const u32 items : {Bit(Item::Money), Bit(Item::Party), Bit(Item::Goal), Bit(Item::Health), Bit(Item::Weapon), ~0u})
	{
		std::vector<u8> memory = good.Bytes();
		OwnDisplay display;
		EXPECT_TRUE(display.Update(GAME, memory, items, false));
		for (const auto& [item, address, hidden] : SWITCHES)
			EXPECT_EQ(WordAt(memory, address), items & Bit(item) ? hidden : WordAt(good.Bytes(), address)) << std::hex << address;
		// It comes back by itself, and after the state is loaded.
		std::vector<u8> loaded = memory;
		display.Update(GAME, memory, 0, false);
		OwnDisplay later = AfterLoading();
		later.Update(GAME, loaded, 0, false);
		EXPECT_EQ(memory, good.Bytes()) << items;
		EXPECT_EQ(loaded, good.Bytes()) << items;
	}
	// Without the display to be found, what was taken off comes back as well.
	ExpectItemsComeBackWithout(GAME, good.Bytes(), 0x48cc78, 0);
}

TEST(GamePanels, ApeEscape2WritesNothingToADisplayThatIsGone)
{
	constexpr u32 ITEMS = Bit(Item::Health) | Bit(Item::Weapon);
	// The window goes with the level, and its memory with it. What was the display is 0 or belongs to something else.
	for (const u32 items : {0u, ITEMS})
	{
		std::vector<u8> memory = InThePark().Bytes();
		OwnDisplay display;
		ASSERT_TRUE(display.Update(GAME, memory, ITEMS, false));
		std::memset(&memory[0x48cc70], 0, 4);
		for (const u32 number : {WINDOW_NUMBER, DISPLAY_NUMBER})
			std::memset(&memory[HANDLES + number * 16 + 8], 0, 4);
		const std::vector<u8> before = memory;
		EXPECT_FALSE(display.Update(GAME, memory, items, false));
		EXPECT_FALSE(display.Update(GAME, memory, 0, false));
		EXPECT_EQ(memory, before);
	}
	// Only the window is gone so far: then its display gets both back.
	std::vector<u8> memory = InThePark().Bytes(), expected = memory;
	OwnDisplay display;
	ASSERT_TRUE(display.Update(GAME, memory, ITEMS, false));
	std::memset(&memory[0x48cc70], 0, 4);
	std::memset(&expected[0x48cc70], 0, 4);
	EXPECT_TRUE(display.Update(GAME, memory, 0, false));
	EXPECT_EQ(memory, expected);
}

TEST(GamePanels, ApeEscape2LeavesTheRestToTheGame)
{
	// The game hides the cookies itself, or takes its light away. The other parts still go.
	for (const auto& [address, value] : {std::pair(COOKIES, 0xabcd0000u), std::pair(GADGET_LIGHT, 0x3f000000u)})
	{
		const GuestMemory mem = With([&, address = address, value = value](GuestMemory& m) { m.Put(address, value); });
		std::vector<u8> memory = mem.Bytes();
		OwnDisplay display;
		EXPECT_TRUE(display.Update(GAME, memory, ~0u, false));
		EXPECT_EQ(WordAt(memory, address), value) << std::hex << address;
		EXPECT_EQ(WordAt(memory, address == COOKIES ? GADGET_LIGHT : COOKIES), address == COOKIES ? 0 : 0xabcd0002);
		EXPECT_EQ(WordAt(memory, COINS_AT), 0x40a00000u);
		display.Update(GAME, memory, 0, false);
		EXPECT_EQ(memory, mem.Bytes());
	}
	// Another program, or one that was changed.
	for (const u32 address : {COINS_AT, LIVES_AT, MONKEYS_AT})
	{
		const GuestMemory other = With([&](GuestMemory& mem) { mem.Put(address, 0.5f); });
		std::vector<u8> memory = other.Bytes();
		OwnDisplay display;
		EXPECT_FALSE(display.Update(GAME, memory, ~0u, false));
		EXPECT_EQ(memory, other.Bytes());
	}
}

TEST(GamePanels, ApeEscape2FindsItsPictures)
{
	const struct
	{
		const char* name;
		u32 entry;
		u16 width, height;
		u32 depth;
	} EXPECTED[] = {{"biscuit", 5, 256, 256, 8}, {"bisc_paint", 6, 128, 128, 8}, {"life", 9, 128, 64, 8}, {"number_m", 20, 256, 64, 4}, {"button", 23, 128, 128, 8},
		{"pause_remain", 27, 128, 128, 4}, {"mecha1", 36, 512, 256, 8}, {"mecha7", 41, 256, 128, 8}, {"face_saru", 51, 256, 128, 8}, {"face_col", 52, 256, 128, 8},
		{"medal2", 60, 64, 64, 8}};
	constexpr size_t COUNT = std::size(EXPECTED);
	GuestMemory mem = InThePark();
	// Every place in the files has a number of its own.
	for (u32 at = FILES; at < FILES + COUNT * FILE_SIZE; at += 4)
		mem.Put(at, at);
	const auto entry = [&](size_t i) { return PICTURES + EXPECTED[i].entry * 0x90; };
	const auto file = [](size_t i) { return FILES + u32(i) * FILE_SIZE; };
	const auto size = [&](size_t i) { return EXPECTED[i].width * EXPECTED[i].height * EXPECTED[i].depth / 8; };
	for (size_t i = 0; i < COUNT; i++)
	{
		const std::string name = std::string("2d_") + EXPECTED[i].name;
		for (size_t j = 0; j <= name.size(); j++)
			mem.Put<char>(entry(i) + j, name.c_str()[j]);
		mem.Put(entry(i) + 0x40, file(i));
		mem.Put(file(i), 0x4d4959);
		mem.Put(file(i) + 0x30, EXPECTED[i].width);
		mem.Put(file(i) + 0x32, EXPECTED[i].height);
		mem.Put(file(i) + 0x4c, 0x50 + size(i));
	}
	const auto capture = [](const GuestMemory& from) {
		GuestMemory copy = from;
		std::vector<Snapshot> shots = TexturesInMemory(GAME, ~0u);
		CaptureMain(shots, copy.Bytes());
		return shots;
	};
	const std::vector<Snapshot> shots = capture(mem);
	ASSERT_EQ(shots.size(), COUNT);
	for (size_t i = 0; i < COUNT; i++)
	{
		EXPECT_STREQ(shots[i].texture.name, EXPECTED[i].name);
		ASSERT_TRUE(shots[i].captured) << EXPECTED[i].name;
		EXPECT_EQ(shots[i].pixels.size(), size(i)) << EXPECTED[i].name;
		EXPECT_EQ(WordAt(shots[i].pixels, 0), file(i) + 0x50) << EXPECTED[i].name;
		EXPECT_EQ(shots[i].palette.size(), 4u << EXPECTED[i].depth) << EXPECTED[i].name;
		EXPECT_EQ(WordAt(shots[i].palette, 0), file(i) + 0x50 + size(i)) << EXPECTED[i].name;

		// Another picture is in its place, or none.
		const std::pair<u32, u32> CHANGES[] = {{entry(i), WordAt(mem.Bytes(), entry(i)) + 1}, {entry(i) + 4, 0}, {entry(i) + 0x40, 0}, {file(i), 0}, {file(i) + 0x30, 0x400020},
			{file(i) + 0x30, u32(EXPECTED[i].width)}, {file(i) + 0x4c, 0x50}};
		for (const auto& [address, value] : CHANGES)
		{
			GuestMemory other = mem;
			other.Put(address, value);
			const std::vector<Snapshot> now = capture(other);
			for (size_t j = 0; j < COUNT; j++)
				EXPECT_EQ(now[j].captured, j != i) << EXPECTED[i].name << " " << std::hex << address << " " << EXPECTED[j].name;
		}
	}
}
