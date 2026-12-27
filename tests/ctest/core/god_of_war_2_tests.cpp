// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// God of War II's panel.

#include "GamePanels/GamePanelArt.h"
#include "GamePanels/GamePanels.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <utility>

using namespace GamePanelTest;

TEST(GamePanels, GodOfWar2)
{
	const GuestMemory good = GodOfWar2Playing();
	Frame f = good.Read(Game::GodOfWar2);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Health], 75);
	EXPECT_EQ(f[Capacity], 120);
	EXPECT_EQ(f[Magic], 0);
	EXPECT_EQ(f[MagicCap], 100);
	EXPECT_EQ(f[Money], 12345);
	EXPECT_EQ(f[Eyes], 10);
	EXPECT_EQ(f[Feathers], 200);
	EXPECT_EQ(f[Rage], 55);

	GuestMemory locked = good;
	locked.Put<u32>(0x335834, 0);
	f = locked.Read(Game::GodOfWar2);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Rage], -1);

	const Game game = Game::GodOfWar2;
	ExpectRejected<u32>(good, game, 0x2d85e4, 0, "no player");
	ExpectRejected<u32>(good, game, 0x2d8734, 3, "bad second pointer");
	ExpectRejected(good, game, PLAYER - 0x388, 0.0f, "dead");
	ExpectRejected(good, game, 0x2d874c, 0.0f, "no capacity");
	ExpectRejected(good, game, 0x2d874c, 10001.0f, "capacity too high");
	ExpectRejected(good, game, 0x2d8748, 121.0f, "more health than fits");
	ExpectRejected(good, game, 0x2d8748, NOT_A_NUMBER, "health is not a number");
	ExpectRejected(good, game, 0x2d8750, 101.0f, "more magic than fits");
	ExpectRejected(good, game, 0x2d8754, -1.0f, "negative magic capacity");
	ExpectRejected<u32>(good, game, 0x2d8760, 100000000, "too many orbs");
}

TEST(GamePanelArt, ReadsTwoPicturesFromTheDiscForGodOfWar2)
{
	Disc disc;
	const std::vector<u8> pixels = LinearPixels(128, 64, 4), palette = LinearPalette(4);
	const auto add = [&](u32 sector, u32 pixels_at, u32 palette_at, u32 crc) {
		std::vector<u8>& file = disc.Add(sector, 0x1800);
		std::copy(pixels.begin(), pixels.end(), file.begin() + pixels_at);
		std::copy(palette.begin(), palette.end(), file.begin() + palette_at);
		ForceChecksum(file, crc);
	};
	add(967172, 424, 4584, 0x81fd1160);
	add(967019, 296, 4456, 0x6722d0a0);
	Collector out;
	ASSERT_TRUE(PublishDisc(Game::GodOfWar2, disc.Reader(), out.Sink()));
	ASSERT_EQ(out.pictures.size(), 2u);
	EXPECT_EQ(out.pictures[0].name, "stone");
	EXPECT_EQ(out.pictures[1].name, "frieze");
	for (const Picture& picture : out.pictures)
	{
		EXPECT_EQ(picture.tile, -1);
		ExpectMadeUpPicture(picture, 128, 64, 4);
	}

	disc.At(967019)[0] ^= 1;
	Collector changed;
	EXPECT_FALSE(PublishDisc(Game::GodOfWar2, disc.Reader(), changed.Sink()));
}

namespace
{
	constexpr u32 SCREEN = 0x00a37000, FILM = 0x00af39fc, COLOURS = 0x00b30000;

	/// The upper half of an entry's second word is its colour, and the lower half its place.
	constexpr std::pair<Item, u32> FILM_COLOURS[] = {{Item::Health, 0x13d04}, {Item::Health, 0x13d10}, {Item::Health, 0x13d40},
		{Item::Health, 0x13d4c}, {Item::Magic, 0x13cec}, {Item::Magic, 0x13cf8}, {Item::Money, 0xeb74}, {Item::Rage, 0x3a5d8}};
	constexpr u32 BLADE = 0x13cd4, FLAMES = 0x15f48;

	GuestMemory GodOfWar2WithAFilm(u32 without = 0)
	{
		GuestMemory mem = GodOfWar2Playing();
		mem.Put<u32>(0x3bf004, SCREEN);
		mem.Put<u32>(SCREEN + 8, 0xc113941f);
		mem.Put<u32>(SCREEN + 0xc, FILM + 4);
		for (const auto& [at, value] : {std::pair(4u, 0x1bu), {0x3c, 0x57c}, {0x40, 0x115}, {0x4c, 0x22c}, {0x54, 0x1dd}, {0x2c, COLOURS}})
			mem.Put(FILM + at, value);
		mem.Put<u32>(COLOURS + 924 * 8 + 4, 0x01000100);
		mem.Put<u32>(COLOURS + 926 * 8, 0x01000100);
		for (const auto& [item, at] : FILM_COLOURS)
			mem.Put<u32>(FILM + at, 0x779 | (without & Bit(item) ? 925 << 16 : 0));
		const u32 bars = Bit(Item::Health) | Bit(Item::Magic);
		mem.Put<u32>(FILM + BLADE, 0x775 | ((without & bars) == bars ? 925 << 16 : 0));
		mem.Put<u32>(FILM + FLAMES, 0x99580000 | (without & Bit(Item::Rage) ? 5379 : 0));
		return mem;
	}
} // namespace

TEST(GamePanels, GodOfWar2sGaugesLeaveTheScreen)
{
	constexpr Game game = Game::GodOfWar2;
	constexpr u32 all = Bit(Item::Health) | Bit(Item::Magic) | Bit(Item::Money) | Bit(Item::Rage);
	GuestMemory mem = GodOfWar2WithAFilm();
	ExpectTheReaderDoesNotNotice(game, mem.Bytes());
	OwnDisplay display;
	for (const u32 items : {Bit(Item::Health), Bit(Item::Magic), Bit(Item::Health) | Bit(Item::Magic), Bit(Item::Money), Bit(Item::Rage), all})
	{
		EXPECT_TRUE(display.Update(game, mem.Bytes(), items, false));
		EXPECT_EQ(mem.Bytes(), GodOfWar2WithAFilm(items).Bytes()) << items;
	}

	// Another part of the world comes with a film of its own.
	mem = GodOfWar2WithAFilm();
	EXPECT_TRUE(display.Update(game, mem.Bytes(), all, false));
	EXPECT_EQ(mem.Bytes(), GodOfWar2WithAFilm(all).Bytes());
	EXPECT_TRUE(AfterLoading().Update(game, mem.Bytes(), 0, false));
	EXPECT_EQ(mem.Bytes(), GodOfWar2WithAFilm().Bytes());
}

TEST(GamePanels, NothingIsWrittenWithoutAPanelUnlessAStateWasSavedWithOne)
{
	constexpr Game game = Game::GodOfWar2;
	constexpr u32 all = Bit(Item::Health) | Bit(Item::Magic) | Bit(Item::Money) | Bit(Item::Rage);
	const std::vector<u8> with = GodOfWar2WithAFilm().Bytes(), without = GodOfWar2WithAFilm(all).Bytes();
	std::vector<u8> memory = without;
	OwnDisplay display;
	EXPECT_FALSE(display.Update(game, memory, 0, false));
	EXPECT_FALSE(display.Update(game, memory, all, true));
	EXPECT_EQ(memory, without);

	// A state can be loaded where the game has no display. It is looked at once, when there is one.
	display.OnStateLoaded();
	std::memset(&memory[0x3bf004], 0, 4);
	EXPECT_FALSE(display.Update(game, memory, 0, false));
	memory = without;
	EXPECT_TRUE(display.Update(game, memory, 0, false));
	EXPECT_EQ(memory, with);
	memory = without;
	EXPECT_FALSE(display.Update(game, memory, 0, false));
	EXPECT_EQ(memory, without);
}

TEST(GamePanels, NothingIsWrittenBehindTheMemory)
{
	// A film so close to the end that its entries would be behind it. What is read from there is 0, as in an entry that shows.
	constexpr u32 film = MEMORY_SIZE - 0x1000 - 4;
	GuestMemory mem = GodOfWar2WithAFilm();
	mem.Bytes().resize(MEMORY_SIZE + 0x40000);
	mem.Put<u32>(SCREEN + 0xc, film + 4);
	for (const auto& [at, value] : {std::pair(4u, 0x1bu), {0x3c, 0x57c}, {0x40, 0x115}, {0x4c, 0x22c}, {0x54, 0x1dd}, {0x2c, COLOURS}})
		mem.Put(film + at, value);
	const std::vector<u8> before = mem.Bytes();
	OwnDisplay display;
	EXPECT_FALSE(display.Update(Game::GodOfWar2, mem.Bytes(), ~Bit(Item::Other), false));
	EXPECT_EQ(mem.Bytes(), before);
}

TEST(GamePanels, GodOfWar2sGaugesComeBackWithoutTheirList)
{
	ExpectItemsComeBackWithout(Game::GodOfWar2, GodOfWar2WithAFilm().Bytes(), 0x3bf004, 0);
}

TEST(GamePanels, GodOfWar2KeepsTheBladeForItsThirdBar)
{
	constexpr u32 bars = Bit(Item::Health) | Bit(Item::Magic);
	GuestMemory mem = GodOfWar2WithAFilm(), expected = GodOfWar2WithAFilm(bars);
	for (GuestMemory* m : {&mem, &expected})
		m->Put<u32>(0x335834, 0x600);
	expected.Put<u32>(FILM + BLADE, 0x775);
	OwnDisplay display;
	EXPECT_TRUE(display.Update(Game::GodOfWar2, mem.Bytes(), bars, false));
	EXPECT_EQ(mem.Bytes(), expected.Bytes());
}

TEST(GamePanels, GodOfWar2sDisplayIsLeftAloneWhenItLooksDifferent)
{
	const auto expect_untouched = [](u32 address, u32 value) {
		GuestMemory mem = GodOfWar2WithAFilm();
		mem.Put(address, value);
		const std::vector<u8> before = mem.Bytes();
		EXPECT_FALSE(OwnDisplay().Update(Game::GodOfWar2, mem.Bytes(), ~0u, false)) << std::hex << address << " " << value;
		EXPECT_EQ(mem.Bytes(), before);
	};
	for (const u32 wild : {0u, 3u, 0x01fffffcu, 0xfffffffcu})
	{
		expect_untouched(0x3bf004, wild);
		expect_untouched(SCREEN + 0xc, wild);
	}
	expect_untouched(SCREEN + 8, 0);
	for (const u32 at : {0x4u, 0x3cu, 0x40u, 0x4cu, 0x54u})
		expect_untouched(FILM + at, 0x1c);
	expect_untouched(COLOURS + 925 * 8, 1);
	expect_untouched(COLOURS + 925 * 8 + 4, 1);
	for (const auto& [item, at] : FILM_COLOURS)
		expect_untouched(FILM + at, 924 << 16);
	expect_untouched(FILM + BLADE, 924 << 16);
	expect_untouched(FILM + FLAMES, 5378);
}
