// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The panel of The Lord of the Rings: The Return of the King: its reader, what it takes off the screen, and the pictures.

#include "panels/ReturnOfTheKing/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"
#include "GamePanels/Panel.h"

#include <string>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::ReturnOfTheKing;
	constexpr u32 DISPLAY = 0x2af914, SECOND = 0x2af9a4, DRAWN = 0x2af718, PAGE = 0x2af6f8, PAGE_AT = 0x700000, MENU_AT = 0x708000;
	constexpr u32 PIECES = 0x710000, NAMES = 0x720000, TEXT = 0x2af7a0, BOOK = 0x800000;
	constexpr u32 HEAD_RING = 4, EXPERIENCE = 8, HEALTH = 0xc, MOMENTUM = 0x18, ARROWS = 0x30, POINTS = 0x8c;
	constexpr u32 HEADS[] = {0x48, 0x4c, 0x58, 0x6c, 0x70, 0x78, 0x80, 0x7c, 0x84};
	constexpr u32 WEAPONS[] = {0x44, 0x50, 0x54, 0x74, 0x88, 0x5c, 0x60, 0x64, 0x68};

	/// The part whose pointer is this far into the display's list. Each has 0x100 bytes here.
	constexpr u32 Part(u32 place) { return PIECES + place * 0x40; }

	void PutText(GuestMemory& mem, u32 at, const std::string& text)
	{
		for (u32 i = 0; i <= text.size(); i++)
			mem.Put<char>(at + i, i < text.size() ? text[i] : 0);
	}

	/// Aragorn with his sword and 30 arrows.
	GuestMemory Playing()
	{
		GuestMemory mem;
		mem.Put<u32>(DRAWN, 1);
		mem.Put(PAGE, PAGE_AT);
		for (u32 place = 0; place < 0x90; place += 4)
		{
			mem.Put(DISPLAY + place, Part(place));
			mem.Put(Part(place), place ? Part(0) : PAGE_AT);
			mem.Put(Part(place) + 8, NAMES + place);
			mem.Put<u32>(Part(place) + 0x74, 0x00640001);
		}
		mem.Put<u32>(Part(0) + 0x74, 0x00140001);
		for (const u32 place : HEADS)
			mem.Put<u32>(Part(place) + 0x74, place == 0x4c ? 0x00640001 : 0x00640000);
		for (const u32 place : WEAPONS)
			mem.Put<u32>(Part(place) + 0x74, place == 0x50 ? 0x00640001 : 0x00640000);
		mem.Put(Part(HEALTH) + 0x88, 0.571f);
		mem.Put(Part(MOMENTUM) + 0x88, 0.25f);
		mem.Put(Part(EXPERIENCE) + 0x88, 0.111f);
		mem.Put(Part(ARROWS) + 0x88, 30.0f);
		mem.Put(Part(POINTS) + 0x8c, TEXT);
		PutText(mem, TEXT, "@3775/10000");
		return mem;
	}

	using Values = std::vector<s32>;

	Values Of(const GuestMemory& mem)
	{
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		return Values(&f[Points], &f[Points] + GamePanels::KING_VALUES);
	}
	const Values GOOD = {1, 1, 571, 250, 111, 30, 3775, 10000};

	template <typename T>
	Values After(u32 address, T value)
	{
		GuestMemory mem = Playing();
		mem.Put(address, value);
		return Of(mem);
	}
	Values With(u32 at, s32 value)
	{
		Values values = GOOD;
		values[at] = value;
		return values;
	}
} // namespace

TEST(GamePanels, ReturnOfTheKingIsTheUsDisc)
{
	EXPECT_EQ(Identify("SLUS-20770", 0x4CE187F6), GAME);
	EXPECT_EQ(Identify("SLUS-20770", 0x4CE187F7), Game::None);
}

TEST(GamePanels, ReadsReturnOfTheKing)
{
	EXPECT_EQ(Of(Playing()), GOOD);
}

TEST(GamePanels, ReturnOfTheKingTellsHeroesAndWeaponsApart)
{
	const auto with = [](u32 place, u32 other, u32 value) {
		GuestMemory mem = Playing();
		mem.Put<u32>(Part(other) + 0x74, 0x00640000);
		mem.Put<u32>(Part(place) + 0x74, 0x00640001);
		return Of(mem)[value];
	};
	for (s32 i = 0; i < 9; i++)
	{
		EXPECT_EQ(with(HEADS[i], 0x4c, GamePanels::KING_HERO), i);
		EXPECT_EQ(with(WEAPONS[i], 0x50, GamePanels::KING_WEAPON), i);
	}
	EXPECT_EQ(After(Part(0x50) + 0x74, 0x00640000u), With(1, -1)) << "no weapon";
	EXPECT_EQ(After(DISPLAY + 0x50, 0u), With(1, -1));
}

TEST(GamePanels, ReturnOfTheKingsBarsStayInTheirFrames)
{
	for (const auto& [place, at] : {std::pair{HEALTH, 2u}, {MOMENTUM, 3u}, {EXPERIENCE, 4u}})
	{
		EXPECT_EQ(After(Part(place) + 0x88, 1.5f), With(at, 1000));
		EXPECT_EQ(After(Part(place) + 0x88, -0.5f), With(at, 0));
		EXPECT_EQ(After(Part(place) + 0x88, NOT_A_NUMBER), With(at, 0));
		EXPECT_EQ(After(Part(place) + 0x88, 0.4996f), With(at, 500));
	}
}

TEST(GamePanels, ReturnOfTheKingHasNumbers)
{
	EXPECT_EQ(After(Part(ARROWS) + 0x88, 0.0f), With(5, 0));
	EXPECT_EQ(After(Part(ARROWS) + 0x88, 999.0f), With(5, 999));
	EXPECT_EQ(After(Part(ARROWS) + 0x88, 1000.0f), With(5, -1));
	EXPECT_EQ(After(Part(ARROWS) + 0x88, -5.0f), With(5, -1));
	EXPECT_EQ(After(Part(ARROWS) + 0x88, NOT_A_NUMBER), With(5, -1));
	EXPECT_EQ(After(Part(ARROWS) + 0x74, 0x00820000u), With(5, -1)) << "nothing to shoot";

	const auto points = [](const std::string& text) {
		GuestMemory mem = Playing();
		PutText(mem, TEXT, text);
		const Values values = Of(mem);
		return std::pair{values[6], values[7]};
	};
	EXPECT_EQ(points("@0/1000"), std::pair(0, 1000));
	EXPECT_EQ(points("@1234567/7654321"), std::pair(1234567, 7654321));
	for (const char* text : {"", "@", "@/", "@12", "@12/", "@/12", "12/34", "@12a/34", "@12/3 4", "@12345678/1", "@1/12345678", "@-1/2"})
		EXPECT_EQ(points(text), std::pair(-1, -1)) << text;
	Values none = GOOD;
	none[6] = none[7] = -1;
	EXPECT_EQ(After(Part(POINTS) + 0x74, 0x00820000u), none) << "not shown";
	EXPECT_EQ(After(Part(POINTS) + 0x8c, 0u), none);
}

TEST(GamePanels, ReturnOfTheKingHasNoPanelInFilmsAndMenus)
{
	const GuestMemory good = Playing();
	ExpectRejected(good, GAME, DRAWN, 0u, "a film");
	ExpectRejected(good, GAME, PAGE, MENU_AT, "the pause menu");
	ExpectRejected(good, GAME, Part(0) + 0x74, 0x00140000u, "the display does not show");
	ExpectRejected(good, GAME, SECOND, Part(0), "two players");
	ExpectRejected(good, GAME, Part(0x4c) + 0x74, 0x00640000u, "nobody");
	for (const u32 place : {0u, HEALTH, EXPERIENCE, MOMENTUM, ARROWS, POINTS})
		ExpectRejected(good, GAME, DISPLAY + place, 0u, "a part is missing");
}

// ---- What the panel takes off the screen ----

TEST(GamePanels, TakesReturnOfTheKingsDisplayAway)
{
	GuestMemory mem = Playing();
	ExpectTheReaderDoesNotNotice(GAME, mem.Bytes());
	const auto state = [&] {
		u32 value;
		std::memcpy(&value, &mem.Bytes()[Part(0) + 0x74], 4);
		return value;
	};
	OwnDisplay display;
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), Bit(Item::Health), false));
	EXPECT_EQ(state(), 0x7fff0001u);
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), 0, false));
	EXPECT_EQ(mem.Bytes(), Playing().Bytes());

	mem.Put<u32>(Part(0) + 0x74, 0x00640001);
	EXPECT_FALSE(OwnDisplay().Update(GAME, mem.Bytes(), Bit(Item::Health), false)) << "another kind of part";
	mem = Playing();
	mem.Put<u32>(DISPLAY, 0);
	EXPECT_FALSE(OwnDisplay().Update(GAME, mem.Bytes(), Bit(Item::Health), false)) << "no display";
}

// The panel stays for some seconds after its last reading. The game may do anything with its display in that time.
TEST(GamePanels, ReturnOfTheKingsDisplayIsWholeOnceTheGameDrawsSomethingElse)
{
	for (const auto& [address, value, what] : {std::tuple{DRAWN, 0u, "a film"}, {PAGE, MENU_AT, "another page"}})
	{
		GuestMemory mem = Playing();
		OwnDisplay display;
		ASSERT_TRUE(display.Update(GAME, mem.Bytes(), Bit(Item::Health), false));
		mem.Put(address, value);
		EXPECT_TRUE(display.Update(GAME, mem.Bytes(), Bit(Item::Health), false)) << what;
		GuestMemory expected = Playing();
		expected.Put(address, value);
		EXPECT_EQ(mem.Bytes(), expected.Bytes()) << what;
		EXPECT_FALSE(display.Update(GAME, mem.Bytes(), Bit(Item::Health), false)) << what;

		// And away again when the game goes on, or from a state that was saved in between.
		mem.Put(address, address == PAGE ? PAGE_AT : 1u);
		EXPECT_TRUE(display.Update(GAME, mem.Bytes(), Bit(Item::Health), false)) << what;
		mem.Put(address, value);
		EXPECT_TRUE(AfterLoading().Update(GAME, mem.Bytes(), 0, false)) << what;
		EXPECT_EQ(mem.Bytes(), expected.Bytes()) << what;
	}
}

// ---- The pictures ----

namespace
{
	struct Stored
	{
		const char* name;
		int width, height;
	};
	/// In the order in which they are published.
	constexpr Stored STORED[] = {{"gandalf", 64, 64}, {"aragorn", 64, 64}, {"gimli", 64, 64}, {"sam", 64, 64}, {"legolas", 64, 64}, {"frodo", 64, 64},
		{"pippin", 64, 64}, {"merry", 64, 64}, {"faramir", 64, 64}, {"staff", 64, 32}, {"sword1", 64, 64}, {"axe", 128, 64}, {"bow", 64, 64},
		{"sword2", 64, 64}, {"swordsam", 64, 32}, {"swordfar", 64, 64}, {"swordmer", 64, 64}, {"swordpip", 64, 64}, {"headring", 64, 64},
		{"colorund", 64, 64}, {"orname01", 128, 64}, {"star", 32, 32}, {"image", 64, 64}};
	constexpr u32 COUNT = std::size(STORED), LIST = BOOK + 0x40, PALETTES = BOOK + 0x2000, SENT = BOOK + 0x3000, SENT_SIZE = 0x2e000;
	constexpr u32 RING = 18, OTHERS = 23 - RING, BLOCKS_EACH = 16, PALETTE_BLOCKS = SENT_SIZE / 256 - COUNT; // the last ones

	/// The ring is the 24th in the game's list. Others that the panel does not use come first.
	constexpr u32 EntryOf(u32 picture) { return LIST + (picture + OTHERS) * 0x50; }
	u32 IndexAt(u32 picture, int x, int y) { return (x * 5 + y * 3 + x * y / 7 + picture) % 16; }
	u32 ColorAt(u32 picture, u32 index) { return (index * 9) << 24 | (index * 16) << 16 | (255 - index) << 8 | picture; }

	GuestMemory WithPictures()
	{
		GuestMemory mem = Playing();
		mem.Put(Part(HEAD_RING) + 0x90, EntryOf(RING));
		mem.Put<u32>(BOOK, 0x20465854);
		mem.Put(BOOK + 0x24, PALETTES);
		mem.Put(BOOK + 0x28, SENT);
		mem.Put<u32>(BOOK + 0x3c, (COUNT + OTHERS) * 0x50);
		for (u32 i = 0; i < OTHERS; i++)
			PutText(mem, LIST + i * 0x50, "gandal");
		std::vector<u8> graphics(SENT_SIZE);
		for (u32 n = 0; n < COUNT; n++)
		{
			const auto& [name, width, height] = STORED[n];
			const u32 entry = EntryOf(n), palette = COUNT - 1 - n;
			PutText(mem, entry, name);
			mem.Put<u32>(entry + 0x10, 0xabcd0000 | (0x3003 + n * BLOCKS_EACH));
			mem.Put<u16>(entry + 0x38, width);
			mem.Put<u16>(entry + 0x3a, height);
			mem.Put<u32>(entry + 0x44, palette << 16 | 0x1234);
			mem.Put<u32>(PALETTES + palette * 12 + 4, (0x4000 | (0x3003 + PALETTE_BLOCKS + n)) << 16 | 0x77);
			for (u32 i = 0; i < 16; i++)
			{
				const u32 c = ColorAt(n, i), stored = (c & 0xff00ff00) | (c >> 16 & 0xff) | (c & 0xff) << 16;
				std::memcpy(&graphics[(PALETTE_BLOCKS + n) * 256 + GamePanels::Position(i % 8, i / 8, 64, 32) * 4], &stored, 4);
			}
			for (int y = 0; y < height; y++)
			{
				for (int x = 0; x < width; x++)
				{
					const u32 at = n * BLOCKS_EACH * 512 + GamePanels::Position(x, y, 128, 4);
					graphics[at / 2] |= IndexAt(n, x, y) << at % 2 * 4;
				}
			}
		}
		for (u32 i = 0; i < SENT_SIZE / 4; i++)
			std::memcpy(&mem.Bytes()[SENT + i * 4], &graphics[GamePanels::Position(i % 64, i / 64, 64, 32) * 4], 4);
		return mem;
	}

	/// Whether the display's pictures were published. The letters need the graphics memory of the game itself.
	bool Loads(const GuestMemory& mem, Collector& out)
	{
		std::vector<Snapshot> shots = TexturesInMemory(GAME, AllParts(GAME));
		CaptureMain(shots, mem.Bytes());
		CaptureGraphics(shots, std::vector<u8>(4 * 1024 * 1024));
		PublishTextures(shots, out.Sink());
		return !out.pictures.empty();
	}
} // namespace

TEST(GamePanelArt, HasReturnOfTheKingsPictures)
{
	Collector out;
	ASSERT_TRUE(Loads(WithPictures(), out));
	ASSERT_EQ(out.pictures.size(), COUNT);
	for (u32 n = 0; n < COUNT; n++)
	{
		const Picture& p = out.pictures[n];
		ASSERT_EQ(p.name, STORED[n].name);
		ASSERT_EQ(p.width, STORED[n].width);
		ASSERT_EQ(p.height, STORED[n].height);
		for (int i = 0; i < p.width * p.height; i++)
		{
			const u32 color = ColorAt(n, IndexAt(n, i % p.width, i / p.width));
			ASSERT_EQ(p.pixels[i], std::min((color >> 24) * 2, 255u) << 24 | (color & 0xffffff)) << p.name << ", " << i;
		}
	}
}

TEST(GamePanelArt, WaitsForAllOfReturnOfTheKingsPictures)
{
	const GuestMemory good = WithPictures();
	const std::pair<u32, u32> changes[] = {{DISPLAY, 0}, {DISPLAY + HEAD_RING, 0}, {Part(HEAD_RING) + 0x90, 0}, {Part(HEAD_RING) + 0x90, EntryOf(RING - 1)},
		{BOOK, 0x20465855}, {BOOK + 0x24, 0}, {BOOK + 0x28, 0}, {BOOK + 0x28, GamePanelTest::MEMORY_SIZE - 0x10000}, {BOOK + 0x3c, 201 * 0x50},
		{BOOK + 0x3c, (COUNT + OTHERS - 1) * 0x50}, {EntryOf(3), 0}, {EntryOf(3) + 0x38, 64}, {EntryOf(3) + 0x10, 0x3002}, {EntryOf(3) + 0x10, 0x3003 + 0x2e0},
		{PALETTES + 5 * 12 + 4, 0x30020000}, {PALETTES + 5 * 12 + 4, 0x32e30000}};
	for (const auto& [address, value] : changes)
	{
		GuestMemory mem = good;
		mem.Put(address, value);
		Collector out;
		EXPECT_FALSE(Loads(mem, out)) << std::hex << address << ", " << value;
	}

	// One that begins within what was sent and ends outside.
	GuestMemory mem = good;
	mem.Put<u32>(EntryOf(COUNT - 1) + 0x10, 0x3003 + 0x2df);
	Collector all_but_one;
	Loads(mem, all_but_one);
	EXPECT_EQ(all_but_one.pictures.size(), COUNT - 1);
	for (const u32 limit : {1u, 5u, 22u})
	{
		Collector out;
		out.limit = limit;
		Loads(good, out);
		EXPECT_EQ(out.pictures.size(), limit);
	}
}
