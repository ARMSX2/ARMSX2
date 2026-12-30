// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Half-Life's panel: its reader, what it takes off the screen, and the pictures from the disc.

#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"
#include "GamePanels/Panel.h"

#include <set>
#include <string>
#include <zlib.h>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::HalfLife;
	constexpr u32 HUD = 0x308988, MENU = 0x331db4, PLAYERS = 0x334fb4, HEALTH = 0x308a54, SUIT = 0x308b7c, HAND = 0x308a20, ROUNDS = 0x3058f0;

	constexpr u32 Weapon(u32 number) { return 0x302a60 + number * 0x170; }

	void PutWeapon(GuestMemory& mem, u32 number, s32 kind, s32 other, s32 most, s32 loaded)
	{
		mem.Put(Weapon(number) + 0x80, kind);
		mem.Put(Weapon(number) + 0x84, other);
		mem.Put(Weapon(number) + 0x88, most);
		mem.Put(Weapon(number) + 0xa0, loaded);
	}

	/// He has a crowbar, a submachine gun in his hand, and hand grenades.
	GuestMemory Playing()
	{
		GuestMemory mem;
		mem.Put<u32>(PLAYERS, 1);
		mem.Put(HUD + 0x2a4, 0.0f);
		mem.Put<u32>(HUD + 0x20e4, 0x80001012);
		mem.Put<s32>(HEALTH, 81);
		mem.Put<s32>(SUIT, 35);
		PutWeapon(mem, 1, -1, -1, -1, -1);
		PutWeapon(mem, 4, 2, 3, 250, 25);
		PutWeapon(mem, 12, 10, -1, 10, -1);
		mem.Put<s32>(ROUNDS + 2 * 4, 67);
		mem.Put<s32>(ROUNDS + 3 * 4, 2);
		mem.Put<s32>(ROUNDS + 10 * 4, 5);
		mem.Put(HAND, Weapon(4));
		mem.Put<u32>(0x118d5c, 0x10400096);
		mem.Put<u32>(0x115928, 0x10c000ea);
		mem.Put<u32>(0x1132ec, 0x1040fffd);
		return mem;
	}

	s32 Pair(s32 loaded, s32 spare) { return loaded * 0x10000 + (spare & 0xffff); }
} // namespace

TEST(GamePanels, HalfLifeDiscs)
{
	EXPECT_EQ(Identify("SLUS-20066", 0xA880AE9B), GAME);
	EXPECT_EQ(Identify("SLUS-20066", 0xA880AE9C), Game::None);
	EXPECT_EQ(Identify("SLES-50504", 0xF9E3CF90), Game::HalfLifeEurope);
	EXPECT_EQ(Identify("SLES-50504", 0xA880AE9B), Game::None);
	EXPECT_EQ(Identify("SLUS-20066", 0xF9E3CF90), Game::None);
}

namespace
{
	constexpr Game EUROPE = Game::HalfLifeEurope;

	GuestMemory WithCrossbow()
	{
		GuestMemory mem;
		mem.Put(0x334cb4, 1);
		mem.Put(0x30a76c, 0x80000042u);
		mem.Put(0x308754, 84);
		mem.Put(0x30887c, 38);
		mem.Put(0x308720, 0x303000);
		mem.Put(0x303080, 7);
		mem.Put(0x303084, -1);
		mem.Put(0x303088, 50);
		mem.Put(0x3030a0, 1);
		mem.Put(0x30560c, 45);
		return mem;
	}
} // namespace

TEST(GamePanels, HalfLifeEuropeanDisplay)
{
	GuestMemory mem = WithCrossbow();
	const Frame f = mem.Read(EUROPE);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Health], 84);
	EXPECT_EQ(f[Armour], 38);
	EXPECT_EQ(f[Selected], 6);
	EXPECT_EQ(f[Weapons], 0x42);
	EXPECT_EQ(f[Points], -1);
	EXPECT_EQ(f[Points + 6], Pair(1, 45));
	EXPECT_EQ(f[Points + 16 + 6], 50);
	EXPECT_EQ(mem.Read(GAME)[Valid], 0);
	EXPECT_EQ(Playing().Read(EUROPE)[Valid], 0);
	ExpectRejected(mem, EUROPE, 0x334cb4, 2, "two players");
	ExpectRejected(mem, EUROPE, 0x331ab4, 4, "menu");
	ExpectRejected(mem, EUROPE, 0x3086d0, 4, "hidden");
	ExpectRejected(mem, EUROPE, 0x30892c, 1.0f, "title");
	mem.Put(0x331ab4, 5);
	EXPECT_EQ(mem.Read(EUROPE)[Valid], 1);
}

TEST(GamePanels, HalfLifeEuropeRequiresThreeMatchingBranchesInTheDrawMethods)
{
	GuestMemory mem = WithCrossbow();
	OwnDisplay display;
	const u32 all = Bit(Item::Health) | Bit(Item::Energy) | Bit(Item::Ammunition);
	mem.Put(0x338aec, 0x115a80);
	mem.Put(0x338afc, 0x115e90);
	mem.Put(0x338ec4, 0x118d88);
	mem.Put(0x338a0c, 0x113370);
	EXPECT_FALSE(display.Update(EUROPE, mem.Bytes(), all, false));
	const auto branches = [&](u32 delta) {
		mem.Put(0x118d5c + delta, 0x10400096);
		mem.Put(0x115928 + delta, 0x10c000ea);
		mem.Put(0x1132ec + delta, 0x1040fffd);
	};
	branches(0);
	branches(0x1bc); // lands at the next method
	EXPECT_FALSE(display.Update(EUROPE, mem.Bytes(), all, false));
	branches(0x180);
	mem.Put(0x11346c, 0);
	EXPECT_FALSE(display.Update(EUROPE, mem.Bytes(), all, false));
	branches(0x180);
	for (u32 slot : {0x338aec, 0x338afc, 0x338ec4, 0x338a0c})
	{
		const u32 saved = Memory{mem.Bytes()}.Read(slot);
		mem.Put(slot, 0);
		EXPECT_FALSE(display.Update(EUROPE, mem.Bytes(), all, false)) << std::hex << slot;
		mem.Put(slot, saved);
	}
	mem.Put(0x115ab0, 0x10c000ea); // another suit branch without matching health and ammunition
	const auto original = mem.Bytes();
	for (Item item : {Item::Health, Item::Energy, Item::Ammunition})
	{
		EXPECT_TRUE(display.Update(EUROPE, mem.Bytes(), Bit(item), false));
		const Memory m{mem.Bytes()};
		EXPECT_EQ(m.Read(0x118edc), item == Item::Health ? 0x10000096u : 0x10400096u);
		EXPECT_EQ(m.Read(0x115aa8), item == Item::Energy ? 0x100000eau : 0x10c000eau);
		EXPECT_EQ(m.Read(0x11346c), item == Item::Ammunition ? 0x1000fffdu : 0x1040fffdu);
	}
	EXPECT_TRUE(display.Update(EUROPE, mem.Bytes(), 0, false));
	EXPECT_EQ(mem.Bytes(), original);
	EXPECT_TRUE(display.Update(EUROPE, mem.Bytes(), all, false));
	OwnDisplay loaded;
	loaded.OnStateLoaded();
	EXPECT_TRUE(loaded.Update(EUROPE, mem.Bytes(), 0, false));
	EXPECT_EQ(mem.Bytes(), original);
	branches(0x188);
	const auto ambiguous = mem.Bytes();
	EXPECT_FALSE(display.Update(EUROPE, mem.Bytes(), all, false)) << "ambiguous";
	EXPECT_EQ(mem.Bytes(), ambiguous);
}

TEST(GamePanels, ReadsHalfLife)
{
	const Frame f = Playing().Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Health], 81);
	EXPECT_EQ(f[Armour], 35);
	EXPECT_EQ(f[Weapons], 0x1012);
	EXPECT_EQ(f[Selected], 4);
	EXPECT_EQ(f[Points], 2);
	EXPECT_EQ(f[Points + 1], Pair(-1, -1));
	EXPECT_EQ(f[Points + 4], Pair(25, 67));
	EXPECT_EQ(f[Points + 12], Pair(-1, 5));
	EXPECT_EQ(f[Points + 16 + 1], 0);
	EXPECT_EQ(f[Points + 16 + 4], 250);
	EXPECT_EQ(f[Points + 16 + 12], 10);
}

TEST(GamePanels, HalfLifeShowsNothingOfWeaponsHeDoesNotCarry)
{
	GuestMemory mem = Playing();
	PutWeapon(mem, 3, 4, -1, 36, 6);
	EXPECT_EQ(mem.Read(GAME)[Points + 3], 0);
	EXPECT_EQ(mem.Read(GAME)[Points + 16 + 3], 0);
	mem.Put(HAND, Weapon(3));
	EXPECT_EQ(mem.Read(GAME)[Selected], 0);
	PutWeapon(mem, 0, 2, 3, 250, 25);
	for (const u32 other : {0u, Weapon(4) + 4, Weapon(16), Weapon(36), 0xfffffffcu})
	{
		mem.Put(HAND, other);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		EXPECT_EQ(f[Selected], 0);
		EXPECT_EQ(f[Points], -1);
	}
	// Bits 0 and 16 are no weapons of a page, and a weapon can have a kind of rounds that is none.
	mem.Put<u32>(HUD + 0x20e4, 0xffffffff);
	mem.Put<s32>(Weapon(4) + 0x80, 32);
	EXPECT_EQ(mem.Read(GAME)[Weapons], 0xfffe);
	EXPECT_EQ(mem.Read(GAME)[Points + 4], Pair(25, -1));
	mem.Put<s32>(Weapon(4) + 0x80, 0);
	EXPECT_EQ(mem.Read(GAME)[Points + 4], Pair(25, -1));
}

TEST(GamePanels, HalfLifesNumbersStayInTheirPlaces)
{
	GuestMemory mem = Playing();
	mem.Put<s32>(ROUNDS + 2 * 4, 0x12345);
	mem.Put<s32>(Weapon(4) + 0xa0, 0x12345);
	mem.Put<s32>(Weapon(4) + 0x88, 0x12345);
	EXPECT_EQ(mem.Read(GAME)[Points + 4], Pair(999, 9999));
	EXPECT_EQ(mem.Read(GAME)[Points + 16 + 4], 9999);
	mem.Put<s32>(ROUNDS + 2 * 4, -7);
	mem.Put<s32>(Weapon(4) + 0xa0, -7);
	EXPECT_EQ(mem.Read(GAME)[Points + 4], Pair(-1, 0));
}

TEST(GamePanels, HalfLifeHasNoPageWhileTheGameHasNoDisplay)
{
	GuestMemory mem = Playing();
	ExpectRejected<u32>(mem, GAME, HUD + 0x20e4, 0x7fffffff, "he has no suit");
	ExpectRejected<u32>(mem, GAME, MENU, 4, "a menu");
	ExpectRejected<u32>(mem, GAME, MENU, 1, "another menu");
	ExpectRejected<u32>(mem, GAME, PLAYERS, 2, "two players");
	ExpectRejected<u32>(mem, GAME, HUD + 0x48, 4, "it is hidden");
	ExpectRejected<u32>(mem, GAME, HUD + 0x48, 8, "the health is hidden");
	ExpectRejected(mem, GAME, HUD + 0x2a4, 0.5f, "a title");
	ExpectRejected(mem, GAME, HUD + 0x2a4, NOT_A_NUMBER, "no number");
	for (const u32 at : {HEALTH, SUIT})
	{
		ExpectRejected<s32>(mem, GAME, at, -1, "less than nothing");
		ExpectRejected<s32>(mem, GAME, at, 1000, "too much");
	}
	mem.Put<u32>(MENU, 5);
	EXPECT_EQ(mem.Read(GAME)[Valid], 1) << "a pause leaves the display on the screen";
	mem.Put<u32>(HUD + 0x48, 0x41);
	EXPECT_EQ(mem.Read(GAME)[Valid], 1);
}

TEST(GamePanels, HalfLifeTakesEachNumberOffByItself)
{
	GuestMemory mem = Playing();
	ExpectTheReaderDoesNotNotice(GAME, mem.Bytes());
	struct
	{
		Item item;
		u32 at, shown, hidden;
	} constexpr PLACES[] = {{Item::Health, 0x118d5c, 0x10400096, 0x10000096}, {Item::Energy, 0x115928, 0x10c000ea, 0x100000ea},
		{Item::Ammunition, 0x1132ec, 0x1040fffd, 0x1000fffd}};
	OwnDisplay display;
	for (const auto& mine : PLACES)
	{
		EXPECT_TRUE(display.Update(GAME, mem.Bytes(), Bit(mine.item), false));
		for (const auto& place : PLACES)
		{
			u32 value;
			std::memcpy(&value, &mem.Bytes()[place.at], 4);
			EXPECT_EQ(value, place.item == mine.item ? place.hidden : place.shown) << std::hex << place.at;
		}
	}
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), 0, false));
	EXPECT_EQ(mem.Bytes(), Playing().Bytes());
}

// ---- The disc ----

namespace
{
	constexpr u32 SHEET_WIDTH = 256;

	void PutWord(std::vector<u8>& to, size_t at, u32 value) { std::memcpy(&to[at], &value, 4); }

	/// A sheet whose rows have a pixel of each entry of the palette, and in the palette the entry's own number up to 127.
	std::vector<u8> SheetOf(u32 height, u8 seed)
	{
		std::vector<u8> out(0x430 + SHEET_WIDTH * height);
		std::memcpy(&out[0], "SPAZ", 4);
		PutWord(out, 0x28, SHEET_WIDTH | height << 16);
		for (u32 i = 0; i < 256; i++)
			PutWord(out, 0x30 + i * 4, i | 0x80000000);
		for (u32 y = 0; y < height; y++)
		{
			for (u32 x = 0; x < SHEET_WIDTH; x++)
				out[0x430 + y * SHEET_WIDTH + x] = x + y * 3 + seed;
		}
		return out;
	}

	struct Entry
	{
		std::string name;
		std::vector<u8> data;
	};

	std::vector<u8> PackOf(const std::vector<Entry>& entries)
	{
		std::vector<u8> pack(12), list;
		std::memcpy(&pack[0], "PACK", 4);
		for (const Entry& entry : entries)
		{
			const size_t at = list.size();
			list.resize(at + 64);
			std::ranges::copy(entry.name, &list[at]);
			PutWord(list, at + 56, pack.size());
			PutWord(list, at + 60, entry.data.size());
			pack.insert(pack.end(), entry.data.begin(), entry.data.end());
		}
		PutWord(pack, 4, pack.size());
		PutWord(pack, 8, list.size());
		pack.insert(pack.end(), list.begin(), list.end());
		return pack;
	}

	std::vector<u8> Packed(const std::vector<u8>& pack)
	{
		uLongf size = compressBound(pack.size());
		std::vector<u8> out(4 + size);
		PutWord(out, 0, pack.size());
		EXPECT_EQ(compress(&out[4], &size, pack.data(), pack.size()), Z_OK);
		out.resize(4 + size);
		return out;
	}

	std::string SheetName(int number) { return "sprites/640hud" + std::to_string(number) + ".spz"; }

	/// The first pack has all the sheets but two, and the second one those.
	std::vector<Entry> Entries(int pack)
	{
		std::vector<Entry> entries = {{"sound/beep.wav", {1, 2, 3}}, {SheetName(1) + "x", {4}}};
		for (int i = 1; i <= 7; i++)
		{
			if ((i == 4 || i == 5) == (pack == 1))
				entries.push_back({SheetName(i), SheetOf(i == 7 ? 128 : 256, i * 10)});
		}
		return entries;
	}

	Disc PackedDisc(const std::vector<u8>& global, const std::vector<u8>& valve)
	{
		Disc disc;
		std::vector<u8>& volume = disc.Add(16, 2048);
		std::memcpy(&volume[1], "CD001", 5);
		PutWord(volume, 156 + 2, 20);
		PutWord(volume, 156 + 10, 2048);
		const auto entry = [&](u32 list, size_t at, const std::string& name, u32 sector, u32 size, u8 flags) {
			std::vector<u8>& to = disc.At(list);
			to[at] = 48;
			to[at + 25] = flags;
			to[at + 32] = name.size();
			std::memcpy(&to[at + 33], name.data(), name.size());
			PutWord(to, at + 2, sector);
			PutWord(to, at + 10, size);
		};
		for (const u32 at : {20, 21, 22})
			disc.Add(at, 2048);
		entry(20, 0, "PAKS", 21, 2048, 2);
		entry(20, 48, "VALVE", 22, 2048, 2);
		entry(21, 0, "GLOBAL.PAK;1", 100, global.size(), 0);
		entry(22, 0, "VALVE.PAK;1", 2000, valve.size(), 0);
		disc.Add(100, 0) = global;
		disc.Add(2000, 0) = valve;
		for (const u32 at : {100, 2000})
			disc.At(at).resize((disc.At(at).size() + 2047) / 2048 * 2048);
		return disc;
	}

	bool Loads(Disc disc, Collector& out) { return PublishDisc(GAME, disc.Reader(), out.Sink(), 0); }
	bool Loads(const std::vector<u8>& global, const std::vector<u8>& valve)
	{
		Collector out;
		return Loads(PackedDisc(global, valve), out);
	}

	const std::vector<u8>& Good(int pack)
	{
		static const std::vector<u8> packs[] = {Packed(PackOf(Entries(0))), Packed(PackOf(Entries(1)))};
		return packs[pack];
	}

	/// How the sheet's pixel should look.
	u32 PixelOf(int sheet, u32 x, u32 y)
	{
		const u32 color = (x + y * 3 + sheet * 10) & 0xff, at = (color & ~0x18) | (color & 8) << 1 | (color & 16) >> 1;
		return std::min(at * 2, 255u) << 24 | 0xffffff;
	}
} // namespace

TEST(GamePanelArt, CutsHalfLifesPicturesOutOfItsSheets)
{
	Collector out;
	ASSERT_TRUE(Loads(PackedDisc(Good(0), Good(1)), out));
	std::set<std::string> names;
	for (const Picture& p : out.pictures)
		names.insert(p.name);
	EXPECT_EQ(names.size(), out.pictures.size());
	EXPECT_EQ(names.size(), 4u + 14 + 14 + 14);
	struct
	{
		const char* name;
		int sheet;
		u32 x, y;
		int width, height;
	} constexpr PARTS[] = {{"digits", 7, 0, 0, 240, 24}, {"cross", 7, 80, 24, 32, 32}, {"suit", 7, 0, 24, 40, 40}, {"nosuit", 7, 40, 24, 40, 40},
		{"weapon1", 1, 0, 0, 170, 45}, {"weapon7", 1, 0, 180, 170, 45}, {"weapon6", 2, 0, 0, 170, 45}, {"weapon13", 3, 0, 90, 170, 45},
		{"chosen4", 4, 0, 135, 170, 45}, {"chosen9", 5, 0, 90, 170, 45}, {"chosen14", 6, 0, 45, 170, 45}, {"rounds8", 7, 120, 72, 24, 24},
		{"rounds16", 7, 48, 72, 24, 24}};
	for (const auto& part : PARTS)
	{
		const auto found = std::ranges::find(out.pictures, part.name, &Picture::name);
		ASSERT_NE(found, out.pictures.end()) << part.name;
		ASSERT_EQ(found->width, part.width) << part.name;
		ASSERT_EQ(found->height, part.height) << part.name;
		for (int y = 0; y < part.height; y++)
		{
			for (int x = 0; x < part.width; x++)
				ASSERT_EQ(found->pixels[y * part.width + x], PixelOf(part.sheet, part.x + x, part.y + y)) << part.name << " " << x << ", " << y;
		}
	}
}

TEST(GamePanelArt, StopsLoadingHalfLifesPictures)
{
	Collector two;
	two.limit = 2;
	EXPECT_FALSE(Loads(PackedDisc(Good(0), Good(1)), two));
	EXPECT_EQ(two.pictures.size(), 2u);
}

TEST(GamePanelArt, SurvivesBrokenPacksOfHalfLife)
{
	ASSERT_TRUE(Loads(Good(0), Good(1)));
	EXPECT_FALSE(Loads(Good(0), Good(0))) << "two sheets are missing";
	EXPECT_FALSE(Loads({}, Good(1)));
	EXPECT_FALSE(Loads({1, 2, 3, 4, 5}, Good(1)));
	for (const int size : {-1, 1})
	{
		std::vector<u8> bad = Good(0);
		PutWord(bad, 0, GamePanels::Word(&bad[0]) + size);
		EXPECT_FALSE(Loads(bad, Good(1))) << "another size than it says";
	}
	std::vector<u8> huge = Good(0);
	PutWord(huge, 0, 0xffffffff);
	EXPECT_FALSE(Loads(huge, Good(1)));
	std::vector<u8> cut = Good(0);
	cut.resize(cut.size() / 2);
	EXPECT_FALSE(Loads(cut, Good(1)));

	const std::vector<u8> pack = PackOf(Entries(0));
	const u32 list = GamePanels::Word(&pack[4]), row = list + 2 * 64;
	struct
	{
		size_t at;
		u32 value;
		const char* why;
	} const FAULTS[] = {{0, 0, "no pack"}, {4, 0, "no list"}, {4, 0xfffffff0, "a list outside"}, {8, 0x7fffffff, "a list that is too long"},
		{row + 56, 0xfffffff0, "a sheet outside"}, {row + 60, 0x7fffffff, "a sheet that is too long"}, {row + 60, 0x42f, "a sheet that is too short"},
		{4, list + 64, "a list that ends outside"}, {list + 6 * 64 + 60, 0x430 + 256 * 256, "a sheet that ends outside"},
		{row + 60, 0x430 + 255 * 256, "a sheet without its last row"}, {row, 0, "a sheet without its name"},
		{12 + 3 + 1 + 0x28, 169 | 256 << 16, "a narrow sheet"}, {12 + 3 + 1 + 0x28, 256 | 224 << 16, "a low sheet"},
		{12 + 3 + 1 + 0x28, 0xffffffff, "a huge sheet"}};
	for (const auto& fault : FAULTS)
	{
		std::vector<u8> bad = pack;
		PutWord(bad, fault.at, fault.value);
		EXPECT_FALSE(Loads(Packed(bad), Good(1))) << fault.why;
	}
	// A name that fills its place has no end.
	std::vector<Entry> entries = Entries(0);
	entries.insert(entries.begin(), {std::string(56, 'x'), {}});
	EXPECT_TRUE(Loads(Packed(PackOf(entries)), Good(1)));
}
