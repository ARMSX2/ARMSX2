// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// God of War II's panel, for each of the programs that it knows.

#include "GamePanels/GamePanelArt.h"
#include "GamePanels/GamePanels.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"
#include "GodOfWarTestSupport.h"

#include <iterator>
#include <utility>

using namespace GamePanelTest;

namespace
{
	/// Where a program has its values, and what is where in its display's film.
	struct Edition
	{
		Game game;
		u32 shown, player, health, capacity, magic, magic_cap, orbs, story, rage, eyes, feathers;
		u32 screen, screen_mark, name; // the pointer to the screen, what the game adds to it, and the checksum of the screen's name
		u32 elements, labels, sprites, colours, no_colour, far_away;
		std::pair<Item, u32> words[8]; // the upper half is an entry's colour, and the lower half its place
		u32 blade, flames;
	};
	constexpr Edition US = {Game::GodOfWar2, 0x2d85e4, 0x2d8734, 0x2d8748, 0x2d874c, 0x2d8750, 0x2d8754, 0x2d8760, 0x335834, 0x335848, 0x335876, 0x335877,
		0x3bf004, 0, 0xc113941f, 0x57c, 0x22c, 0x1dd, 0x592a8, 925, 5379,
		{{Item::Health, 0x13d04}, {Item::Health, 0x13d10}, {Item::Health, 0x13d40}, {Item::Health, 0x13d4c}, {Item::Magic, 0x13cec},
			{Item::Magic, 0x13cf8}, {Item::Money, 0xeb74}, {Item::Rage, 0x3a5d8}}, 0x13cd4, 0x15f48};
	constexpr Edition EUROPE = {Game::GodOfWar2Europe, 0x2d7f74, 0x2d80c4, 0x2d80d8, 0x2d80dc, 0x2d80e0, 0x2d80e4, 0x2d80f0, 0x335234, 0x335248, 0x335276,
		0x335277, 0x3c0b44, 0x80000000, 0xc1139433, 0x57d, 0x230, 0x1db, 0x5770c, 895, 5096,
		{{Item::Health, 0x13d18}, {Item::Health, 0x13d24}, {Item::Health, 0x13d54}, {Item::Health, 0x13d60}, {Item::Magic, 0x13d00},
			{Item::Magic, 0x13d0c}, {Item::Money, 0xeb88}, {Item::Rage, 0x3a0b0}}, 0x13ce8, 0x15f5c};

	constexpr u32 SCREEN = 0x00a37000, FILM = 0x00af39fc;
	constexpr u32 ALL = Bit(Item::Health) | Bit(Item::Magic) | Bit(Item::Money) | Bit(Item::Rage);

	class GodOfWar2 : public testing::TestWithParam<const Edition*>
	{
	protected:
		const Edition& p = *GetParam();

		GuestMemory Playing() const
		{
			GuestMemory mem;
			mem.Put<u32>(p.shown, PLAYER);
			mem.Put<u32>(p.player, PLAYER);
			mem.Put(PLAYER - 0x388, 74.6f);
			mem.Put(p.health, 74.6f);
			mem.Put(p.capacity, 120.0f);
			mem.Put(p.magic, 0.0f);
			mem.Put(p.magic_cap, 100.0f);
			mem.Put<u32>(p.orbs, 12345);
			mem.Put<u8>(p.eyes, 10);
			mem.Put<u8>(p.feathers, 200);
			mem.Put<u32>(p.story, 0x200);
			mem.Put(p.rage, 55.0f);
			return mem;
		}

		void PutHeader(GuestMemory& mem, u32 film) const
		{
			for (const auto& [at, value] : {std::pair(4u, 0x1bu), {0x3c, p.elements}, {0x40, 0x115}, {0x4c, p.labels}, {0x54, p.sprites}, {0x2c, film + p.colours}})
				mem.Put(film + at, value);
		}

		GuestMemory WithAFilm(u32 without = 0) const
		{
			GuestMemory mem = Playing();
			mem.Put<u32>(p.screen, SCREEN | p.screen_mark);
			mem.Put<u32>(SCREEN + 8, p.name);
			mem.Put<u32>(SCREEN + 0xc, FILM + 4);
			PutHeader(mem, FILM);
			mem.Put<u32>(FILM + p.colours + (p.no_colour - 1) * 8 + 4, 0x01000100);
			mem.Put<u32>(FILM + p.colours + (p.no_colour + 1) * 8, 0x01000100);
			for (const auto& [item, at] : p.words)
				mem.Put<u32>(FILM + at, 0x779 | (without & Bit(item) ? p.no_colour << 16 : 0));
			const u32 bars = Bit(Item::Health) | Bit(Item::Magic);
			mem.Put<u32>(FILM + p.blade, 0x775 | ((without & bars) == bars ? p.no_colour << 16 : 0));
			mem.Put<u32>(FILM + p.flames, 0x99580000 | (without & Bit(Item::Rage) ? p.far_away : 0));
			return mem;
		}
	};
	INSTANTIATE_TEST_SUITE_P(Discs, GodOfWar2, testing::Values(&US, &EUROPE),
		[](const auto& info) { return info.param == &US ? "UnitedStates" : "Europe"; });
} // namespace

TEST_P(GodOfWar2, ReadsWhatTheDisplayHas)
{
	const GuestMemory good = Playing();
	Frame f = good.Read(p.game);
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
	locked.Put<u32>(p.story, 0);
	f = locked.Read(p.game);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Rage], -1);
	for (const float rage : {-1.0f, 101.0f, NOT_A_NUMBER})
	{
		GuestMemory wrong = good;
		wrong.Put(p.rage, rage);
		EXPECT_EQ(wrong.Read(p.game)[Rage], -1) << rage;
	}

	ExpectRejected<u32>(good, p.game, p.shown, 0, "no player");
	ExpectRejected<u32>(good, p.game, p.player, 3, "bad second pointer");
	ExpectRejected(good, p.game, PLAYER - 0x388, 0.0f, "dead");
	GuestMemory empty = good;
	empty.Put(p.health, 0.0f);
	ExpectRejected(empty, p.game, p.capacity, 0.0f, "no capacity");
	ExpectRejected(good, p.game, p.health, -1.0f, "negative health");
	ExpectRejected(good, p.game, p.magic, -1.0f, "negative magic");
	empty.Put(p.magic, -2.0f);
	ExpectRejected(empty, p.game, p.magic_cap, -1.0f, "negative magic and capacity");
	ExpectRejected(good, p.game, p.magic_cap, 10001.0f, "magic capacity too high");
	ExpectRejected(good, p.game, p.capacity, 10001.0f, "capacity too high");
	ExpectRejected(good, p.game, p.health, 121.0f, "more health than fits");
	ExpectRejected(good, p.game, p.health, NOT_A_NUMBER, "health is not a number");
	ExpectRejected(good, p.game, p.magic, 101.0f, "more magic than fits");
	ExpectRejected(good, p.game, p.magic_cap, -1.0f, "negative magic capacity");
	ExpectRejected<u32>(good, p.game, p.orbs, 100000000, "too many orbs");
}

TEST_P(GodOfWar2, TheGaugesLeaveTheScreen)
{
	GuestMemory mem = WithAFilm();
	ExpectTheReaderDoesNotNotice(p.game, mem.Bytes());
	OwnDisplay display;
	for (const u32 items : {Bit(Item::Health), Bit(Item::Magic), Bit(Item::Health) | Bit(Item::Magic), Bit(Item::Money), Bit(Item::Rage), ALL})
	{
		EXPECT_TRUE(display.Update(p.game, mem.Bytes(), items, false));
		EXPECT_EQ(mem.Bytes(), WithAFilm(items).Bytes()) << items;
	}

	// Another part of the world comes with a film of its own.
	mem = WithAFilm();
	EXPECT_TRUE(display.Update(p.game, mem.Bytes(), ALL, false));
	EXPECT_EQ(mem.Bytes(), WithAFilm(ALL).Bytes());
	EXPECT_TRUE(AfterLoading().Update(p.game, mem.Bytes(), 0, false));
	EXPECT_EQ(mem.Bytes(), WithAFilm().Bytes());
}

TEST_P(GodOfWar2, NothingIsWrittenWithoutAPanelUnlessAStateWasSavedWithOne)
{
	const std::vector<u8> with = WithAFilm().Bytes(), without = WithAFilm(ALL).Bytes();
	std::vector<u8> memory = without;
	OwnDisplay display;
	EXPECT_FALSE(display.Update(p.game, memory, 0, false));
	EXPECT_FALSE(display.Update(p.game, memory, ALL, true));
	EXPECT_EQ(memory, without);

	// A state can be loaded where the game has no display. It is looked at once, when there is one.
	display.OnStateLoaded();
	std::memset(&memory[p.screen], 0, 4);
	EXPECT_FALSE(display.Update(p.game, memory, 0, false));
	memory = without;
	EXPECT_TRUE(display.Update(p.game, memory, 0, false));
	EXPECT_EQ(memory, with);
	memory = without;
	EXPECT_FALSE(display.Update(p.game, memory, 0, false));
	EXPECT_EQ(memory, without);
}

TEST_P(GodOfWar2, NothingIsWrittenBehindTheMemory)
{
	// A film so close to the end that its entries would be behind it. What is read from there is 0, as in an entry that shows.
	constexpr u32 film = MEMORY_SIZE - 0x1000 - 4;
	GuestMemory mem = WithAFilm();
	mem.Bytes().resize(MEMORY_SIZE + 0x60000);
	mem.Put<u32>(SCREEN + 0xc, film + 4);
	PutHeader(mem, film);
	const std::vector<u8> before = mem.Bytes();
	OwnDisplay display;
	EXPECT_FALSE(display.Update(p.game, mem.Bytes(), ~Bit(Item::Other), false));
	EXPECT_EQ(mem.Bytes(), before);
}

TEST_P(GodOfWar2, TheGaugesComeBackWithoutTheirList)
{
	ExpectItemsComeBackWithout(p.game, WithAFilm().Bytes(), p.screen, 0);
}

TEST_P(GodOfWar2, TheBladeStaysForItsThirdBar)
{
	constexpr u32 bars = Bit(Item::Health) | Bit(Item::Magic);
	GuestMemory mem = WithAFilm(), expected = WithAFilm(bars);
	for (GuestMemory* m : {&mem, &expected})
		m->Put<u32>(p.story, 0x600);
	expected.Put<u32>(FILM + p.blade, 0x775);
	OwnDisplay display;
	EXPECT_TRUE(display.Update(p.game, mem.Bytes(), bars, false));
	EXPECT_EQ(mem.Bytes(), expected.Bytes());
}

TEST_P(GodOfWar2, ADisplayThatLooksDifferentIsLeftAlone)
{
	const auto expect_untouched = [&](u32 address, u32 value) {
		GuestMemory mem = WithAFilm();
		mem.Put(address, value);
		const std::vector<u8> before = mem.Bytes();
		EXPECT_FALSE(OwnDisplay().Update(p.game, mem.Bytes(), ~0u, false)) << std::hex << address << " " << value;
		EXPECT_EQ(mem.Bytes(), before);
	};
	for (const u32 wild : {0u, 3u, 0x01fffffcu, 0xfffffffcu})
	{
		expect_untouched(p.screen, wild);
		expect_untouched(SCREEN + 0xc, wild);
	}
	expect_untouched(SCREEN + 8, 0);
	for (const u32 at : {0x4u, 0x2cu, 0x3cu, 0x40u, 0x4cu, 0x54u})
		expect_untouched(FILM + at, 0x1c);
	expect_untouched(FILM + p.colours + p.no_colour * 8, 1);
	expect_untouched(FILM + p.colours + p.no_colour * 8 + 4, 1);
	for (const auto& [item, at] : p.words)
		expect_untouched(FILM + at, (p.no_colour - 1) << 16);
	expect_untouched(FILM + p.blade, (p.no_colour - 1) << 16);
	expect_untouched(FILM + p.flames, p.far_away - 1);
}

TEST_P(GodOfWar2, TheDisplayIsKnownInTheLanguagesOfTheDisc)
{
	for (u32 letter = 0; letter < 0x200; letter++)
	{
		const std::string_view languages = p.game == Game::GodOfWar2 ? "A" : "FGIRSU";
		const bool known = letter < 0x80 && languages.find(static_cast<char>(letter)) != languages.npos;
		GuestMemory mem = WithAFilm();
		mem.Put<u32>(SCREEN + 8, 0xc11393de + letter);
		EXPECT_EQ(OwnDisplay().Update(p.game, mem.Bytes(), ALL, false), known) << letter;
	}
}

TEST_P(GodOfWar2, FindsItsTwoPicturesOnTheDisc)
{
	// An entry has the name, the size, how often the file is there, and the number of the first of its places.
	constexpr u32 files = 5, entry = 36, places = 4 + files * entry, level = 3, sector = 4321;
	std::vector<u8> list(places + 9 * 4);
	PutWord(list, 0, files);
	const char* names[files] = {"ISLE06.VPK", "ISLE0.WAD", "ISLE05.WAD", "ISLE06.WAD", "ISLE07.WAD"};
	for (u32 i = 0; i < files; i++)
	{
		std::strcpy(reinterpret_cast<char*>(&list[4 + i * entry]), names[i]);
		PutWord(list, 4 + i * entry + 32, i * 2);
		PutWord(list, places + i * 8, 100000 * i);
	}
	PutWord(list, places + level * 8, sector);
	PutWord(list, places + level * 8 + 4, 7); // the second time that it is there
	std::vector<LevelPicture> pictures = {{"GFX_rockPlain03", 0xa4178, 0x03ca3b8a, 0x9896f4fa}, {"GFX_templeTrimA128", 0x578f8, 0xb81b2a7c, 0x6585e41d}};
	const std::vector<u8> good = LevelWith(pictures);
	ExpectBothPictures(p.game, GodOfWarDisc(list, sector, good));
	// They need not be at the same place in each region.
	pictures[0].at += 1152;
	pictures[1].at -= 16;
	ExpectBothPictures(p.game, GodOfWarDisc(list, sector, LevelWith(pictures)));

	ExpectNoPictures(p.game, GodOfWarDisc(list, sector + 1, good), "nothing at that place");
	ExpectNoPictures(p.game, GodOfWarDisc({}, sector, good), "an empty list");
	ExpectNoPictures(p.game, Disc{}, "another disc");
	std::vector<u8> without = list;
	without[4 + level * entry] = 'J';
	ExpectNoPictures(p.game, GodOfWarDisc(without, sector, good), "no such level");
	for (const u32 at : {0x578f8u, 0x578f8u + 0x30, 0x578f8u + 0x1070, 0xa4178u + 0x102f, 0xa4178u + 0x10af})
	{
		std::vector<u8> changed = good;
		changed[at] ^= 1;
		ExpectNoPictures(p.game, GodOfWarDisc(list, sector, changed), "another picture");
	}
	std::vector<u8> late(LEVEL_SIZE);
	std::strcpy(reinterpret_cast<char*>(&late[LEVEL_SIZE - 0x100]), "GFX_rockPlain03");
	ExpectNoPictures(p.game, GodOfWarDisc(list, sector, late), "a name at the end");
}
