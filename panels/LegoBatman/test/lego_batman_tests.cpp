// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// LEGO Batman's panel: its reader, what it takes off the screen, and the pictures from the disc.

#include "panels/LegoBatman/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <set>
#include <string>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::LegoBatman;
	constexpr u32 HEROES = 0x4b3770, HALVES = 0x4b37a8, LEVEL = 0x4bf7b8, SLIDE = 0x512048, SUITS = 0x4a1d08;
	constexpr u32 LEVEL_AT = 0x4b5018, AREA_AT = 0x9c4c8c, MODE_AT = 0x9d68f0, BATMAN = 0x8579e0, ROBIN = 0x859040, CAR = 0x860000,
				  STUDS_1 = 0x50b6a0, STUDS_2 = 0x50b6b0;

	void PutHero(GuestMemory& mem, u32 hero, u32 studs, s16 number, u32 suit, bool played)
	{
		mem.Put<u64>(hero + 0x200, 0x1300100004042 | u64(played) << 39);
		mem.Put(hero + 0xba0, studs);
		mem.Put(hero + 0x115c, SUITS + suit * 0x50);
		mem.Put(hero + 0x15c8, number);
		mem.Put<u8>(hero + 0x15de, 8);
		mem.Put<u8>(hero + 0x15df, 8);
	}

	/// Batman is played and has lost some health. Robin goes along with him.
	GuestMemory Playing()
	{
		GuestMemory mem;
		mem.Put(LEVEL, LEVEL_AT);
		mem.Put(LEVEL_AT + 0x12c, AREA_AT);
		mem.Put(LEVEL_AT + 0x130, MODE_AT);
		mem.Put<u32>(AREA_AT + 0x64, 0x200f);
		mem.Put<u32>(MODE_AT + 0x7c, 0x24010);
		mem.Put(SLIDE, 1.0f);
		mem.Put<u32>(HALVES, 1);
		mem.Put(HEROES, BATMAN);
		mem.Put(HEROES + 4, ROBIN);
		PutHero(mem, BATMAN, STUDS_1, 0, 0, true);
		PutHero(mem, ROBIN, STUDS_2, 1, 5, false);
		mem.Put<u8>(BATMAN + 0x15df, 5);
		mem.Put<u32>(STUDS_1, 23630);
		mem.Put<u16>(STUDS_1 + 8, 158);
		mem.Put<u16>(STUDS_2 + 8, 168);
		mem.Put<u32>(0x1dc83c, 0x52400229);
		return mem;
	}

	s32 Of(const Frame& f, u32 hero, GamePanels::LegoBatmanHero what) { return f[Points + hero * GamePanels::LEGO_BATMAN_VALUES + what]; }
	s32 First(const GuestMemory& mem, GamePanels::LegoBatmanHero what) { return Of(mem.Read(GAME), 0, what); }
} // namespace

TEST(GamePanels, LegoBatmanIsTheUsDisc)
{
	EXPECT_EQ(Identify("SLUS-21785", 0xE01F57EC), GAME);
	EXPECT_EQ(Identify("SLUS-21785", 0xE01F57ED), Game::None);
}

TEST(GamePanels, ReadsLegoBatman)
{
	using namespace GamePanels;
	const Frame f = Playing().Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Members], 2);
	constexpr s32 HEROES_ARE[2][LEGO_BATMAN_VALUES] = {{1, 0, 1, 0, 4, 3, 23630, 1}, {1, 1, 0, 0, 0, 0, 0, 2}};
	for (u32 hero = 0; hero < 2; hero++)
	{
		for (u32 i = 0; i < LEGO_BATMAN_VALUES; i++)
			EXPECT_EQ(Of(f, hero, LegoBatmanHero(i)), HEROES_ARE[hero][i]) << hero << ", " << i;
	}
}

TEST(GamePanels, LegoBatmanCountsHealthInHearts)
{
	using namespace GamePanels;
	GuestMemory mem = Playing();
	const auto expect = [&](u8 most, s8 now, s32 hearts, s32 full) {
		mem.Put(BATMAN + 0x15de, most);
		mem.Put(BATMAN + 0x15df, now);
		EXPECT_EQ(First(mem, LEGO_BATMAN_HEARTS), hearts) << int(most) << ", " << int(now);
		EXPECT_EQ(First(mem, LEGO_BATMAN_FULL_HEARTS), full) << int(most) << ", " << int(now);
	};
	expect(8, 1, 4, 1);
	expect(8, 0, 4, 0);
	expect(8, -3, 4, 0);
	expect(7, 7, 4, 4);
	expect(8, 100, 4, 4);
	expect(0, 5, 1, 1);
	expect(200, 100, LEGO_BATMAN_MOST_HEARTS, LEGO_BATMAN_MOST_HEARTS);
	mem.Put<u32>(HALVES, 0);
	expect(4, 3, 4, 3);
	// A vehicle's health is never counted in halves.
	mem.Put<u32>(HALVES, 1);
	mem.Put(BATMAN + 0x1170, CAR);
	expect(4, 3, 4, 3);
	EXPECT_EQ(First(mem, LEGO_BATMAN_VEHICLE), 1);
}

TEST(GamePanels, LegoBatmanHasAPictureForEachHeroAndSuit)
{
	using namespace GamePanels;
	GuestMemory mem = Playing();
	const auto expect = [&](s16 number, u32 suit, s32 picture) {
		mem.Put(BATMAN + 0x15c8, number);
		mem.Put(BATMAN + 0x115c, SUITS + suit);
		EXPECT_EQ(First(mem, LEGO_BATMAN_PICTURE), picture) << number << ", " << suit;
	};
	// Batman, Batgirl, Robin, and Nightwing
	constexpr s32 WEARING[4][5] = {{0, 10, 9, 8, 11}, {12, 107, 106, 105, 108}, {1, 29, 30, 28, 27}, {23, 111, 112, 110, 109}};
	constexpr s16 NUMBERS[] = {0, 2, 1, 17};
	for (u32 who = 0; who < 4; who++)
	{
		for (u32 suit = 0; suit < 10; suit++)
			expect(NUMBERS[who], suit * 0x50, WEARING[who][who < 2 == suit < 5 ? suit % 5 : 0]);
		expect(NUMBERS[who], 10 * 0x50, WEARING[who][0]);
		expect(NUMBERS[who], (who < 2 ? 1 : 6) * 0x50 + 4, WEARING[who][0]);
	}
	expect(9, 0x50, 20);
	expect(129, 0, 57);
	expect(192, 0, 62); // the game has another one's picture for it
	expect(206, 0, 62);
	expect(3, 0, -1);
	expect(-1, 0, -1);
	expect(256, 0, -1);

	// In a vehicle he has the picture of that, unless it has none of its own.
	expect(0, 0x50, 10);
	mem.Put<u16>(CAR + 0x15c8, 130);
	mem.Put(BATMAN + 0x1170, CAR);
	EXPECT_EQ(First(mem, LEGO_BATMAN_PICTURE), 58);
	mem.Put<u32>(BATMAN + 0x1430, 0x800);
	EXPECT_EQ(First(mem, LEGO_BATMAN_PICTURE), 10);
}

TEST(GamePanels, LegoBatmanCountsStuds)
{
	using namespace GamePanels;
	GuestMemory mem = Playing();
	constexpr struct
	{
		s16 picture;
		s32 kind;
	} KINDS[] = {{149, 0}, {150, 0}, {157, 0}, {158, 1}, {165, 1}, {166, 2}, {173, 2}, {174, 0}, {183, 0}, {184, 3}, {191, 3}, {192, 0}, {-1, 0}};
	for (const auto& kind : KINDS)
	{
		mem.Put(STUDS_1 + 8, kind.picture);
		EXPECT_EQ(First(mem, LEGO_BATMAN_STUD), kind.kind) << kind.picture;
	}
	mem.Put<u32>(STUDS_1, 0xffffffff);
	EXPECT_EQ(First(mem, LEGO_BATMAN_STUDS), 999999999);
	mem.Put<u32>(BATMAN + 0xba0, 0);
	mem.Put<s16>(8, 160);
	EXPECT_EQ(First(mem, LEGO_BATMAN_STUDS), -1);
	EXPECT_EQ(First(mem, LEGO_BATMAN_STUD), 0);
	EXPECT_EQ(First(mem, LEGO_BATMAN_HEARTS), 4);
}

TEST(GamePanels, LegoBatmanMultipliesTheStudsAsTheExtrasDo)
{
	using namespace GamePanels;
	constexpr u32 EXTRAS_AT = 0x4b1710;
	GuestMemory mem = Playing();
	const auto factor = [&] { return mem.Read(GAME)[Points + LEGO_BATMAN_FACTOR]; };
	EXPECT_EQ(factor(), 1) << "without any extras to be found";
	mem.Put(0x4b1728, EXTRAS_AT);
	for (const auto& [on, times] : {std::pair(0u, 1), std::pair(0x01000003u, 1), std::pair(4u, 2), std::pair(8u, 4), std::pair(0x10u, 6), std::pair(0x20u, 8),
			 std::pair(0x40u, 10), std::pair(0x80u, 1), std::pair(0xcu, 8), std::pair(0xffffffffu, 3840)})
	{
		mem.Put(EXTRAS_AT + 0x10, on);
		EXPECT_EQ(factor(), times) << std::hex << on;
	}
}

TEST(GamePanels, LegoBatmanCanHaveOneHero)
{
	using namespace GamePanels;
	GuestMemory mem = Playing();
	mem.Put<u32>(HEROES, 0);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Members], 1);
	EXPECT_EQ(Of(f, 0, LEGO_BATMAN_THERE), 0);
	EXPECT_EQ(Of(f, 0, LEGO_BATMAN_PICTURE), -1);
	EXPECT_EQ(Of(f, 1, LEGO_BATMAN_THERE), 1);
	EXPECT_EQ(Of(f, 1, LEGO_BATMAN_PICTURE), 1);
	ExpectRejected<u32>(mem, GAME, HEROES + 4, 0, "nobody is there");
}

TEST(GamePanels, LegoBatmanHasNoPageWhileTheGameHasNoDisplay)
{
	GuestMemory mem = Playing();
	// What a missing object would seem to say
	mem.Put<u32>(0x64, 0x200f);
	mem.Put<u32>(0x7c, 0x40);
	ExpectRejected<u32>(mem, GAME, LEVEL, 0, "no level");
	ExpectRejected<u32>(mem, GAME, LEVEL_AT + 0x12c, 0, "no area");
	ExpectRejected<u32>(mem, GAME, AREA_AT + 0x64, 0x404, "an area without a display");
	ExpectRejected<u32>(mem, GAME, MODE_AT + 0x7c, 0x100, "a level that counts no studs");
	ExpectRejected<u32>(mem, GAME, MODE_AT + 0x7c, 0x40, "another one");
	ExpectRejected(mem, GAME, SLIDE, 0.0f, "it is out of the screen");
	ExpectRejected(mem, GAME, SLIDE, NOT_A_NUMBER, "no number");
	for (const u32 at : {0x58a774, 0x579874, 0x4b21a4, 0x584e60, 0x4afaac, 0x4b3620})
		ExpectRejected<u32>(mem, GAME, at, 1, "something else is going on");
	mem.Put<u32>(LEVEL_AT + 0x130, 0);
	EXPECT_EQ(mem.Read(GAME)[Valid], 1) << "not every level has a mode";
}

TEST(GamePanels, LegoBatmanTakesBothHeroesOff)
{
	GuestMemory mem = Playing();
	ExpectTheReaderDoesNotNotice(GAME, mem.Bytes());
	const auto value = [&] {
		u32 word;
		std::memcpy(&word, &mem.Bytes()[0x1dc83c], 4);
		return word;
	};
	OwnDisplay display;
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), Bit(Item::Health), false));
	EXPECT_EQ(value(), 0x50000229u);
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), 0, false));
	EXPECT_EQ(mem.Bytes(), Playing().Bytes());
}

// ---- The disc ----

namespace
{
	constexpr u32 PACK = 3046, HEROES_FILE = PACK + 553575, THINGS_FILE = PACK + 552909, LETTERS_FILE = PACK + 567585;

	void PutWord(std::vector<u8>& to, size_t at, u32 value) { std::memcpy(&to[at], &value, 4); }

	/// Its pixels and colours are only the numbers of their bytes, stirred a bit.
	std::vector<u8> Filled(Disc& disc, u32 sector, u32 size, u32 first)
	{
		std::vector<u8>& data = disc.Add(sector, size);
		for (u32 i = 0; i < size; i++)
			data[i] = i * 7 + i / 251;
		PutWord(data, 0, first);
		return data;
	}

	Disc PackedDisc(u32 size = 1166120348)
	{
		Disc disc;
		std::vector<u8>& volume = disc.Add(16, 2048);
		std::memcpy(&volume[1], "CD001", 5);
		PutWord(volume, 156 + 2, 20);
		PutWord(volume, 156 + 10, 2048);
		std::vector<u8>& list = disc.Add(20, 2048);
		list[0] = 48;
		list[32] = 10;
		std::memcpy(&list[33], "GAME.DAT;1", 10);
		PutWord(list, 2, PACK);
		PutWord(list, 10, size);
		Filled(disc, HEROES_FILE, 411 * 2048, 0x3032554e);
		Filled(disc, THINGS_FILE, 112 * 2048, 0x3032554e);
		Filled(disc, LETTERS_FILE, 131 * 2048, 0x41160);
		return disc;
	}

	bool Loads(Disc disc, Collector& out) { return PublishDisc(GAME, disc.Reader(), out.Sink(), 0); }

	/// How the colour of the GS at this place should look.
	u32 ColorAt(const std::vector<u8>& data, u32 at)
	{
		return std::min(data[at + 3], u8(127)) * 255 / 127 << 24 | data[at] << 16 | data[at + 1] << 8 | data[at + 2];
	}
	u32 Swizzled(u32 color) { return (color & ~0x18) | (color & 8) << 1 | (color & 16) >> 1; }
} // namespace

TEST(GamePanelArt, LoadsLegoBatmansPictures)
{
	Disc disc = PackedDisc();
	Collector out;
	ASSERT_TRUE(Loads(disc, out));
	std::set<std::string> names;
	for (const Picture& p : out.pictures)
		names.insert(p.name);
	EXPECT_EQ(names.size(), out.pictures.size());
	EXPECT_EQ(names.size(), 116u + 9 + 1);
	const auto of = [&](const std::string& name, int width, int height) -> const Picture& {
		const auto found = std::ranges::find(out.pictures, name, &Picture::name);
		EXPECT_NE(found, out.pictures.end()) << name;
		EXPECT_EQ(found->width, width) << name;
		EXPECT_EQ(found->height, height) << name;
		return *found;
	};

	const std::vector<u8>& heroes = disc.At(HEROES_FILE);
	for (const u32 number : {0, 1, 57, 115})
	{
		const Picture& p = of("hero" + std::to_string(number), 64, 64);
		const u32 colors = 0x11a0 + number * 0x1580;
		for (u32 i = 0; i < 64 * 64; i++)
			ASSERT_EQ(p.pixels[i], ColorAt(heroes, colors + Swizzled(heroes[colors + 0x4c0 + i]) * 4)) << number << ", " << i;
	}

	const std::vector<u8>& things = disc.At(THINGS_FILE);
	constexpr struct
	{
		const char* name;
		u32 colors, side;
	} THINGS[] = {{"ring0", 0xaa0, 64}, {"ring1", 0x14a0, 64}, {"heart", 0x2120, 16}, {"silverheart", 0x6620, 16}, {"bat", 0x7020, 128},
		{"stud0", 0x1f4a0, 32}, {"stud1", 0x174a0, 32}, {"stud2", 0x278a0, 32}, {"stud3", 0x2f8a0, 32}};
	for (const auto& thing : THINGS)
	{
		const Picture& p = of(thing.name, thing.side, thing.side);
		for (u32 i = 0; i < thing.side * thing.side; i++)
		{
			const u8 two = things[thing.colors + 0x140 + i / 2];
			u32 color = ColorAt(things, thing.colors + (i % 2 ? two >> 4 : two & 15) * 4);
			if (!std::strcmp(thing.name, "bat"))
				color = (0xff - (color >> 16 & 0xff)) << 24 | 0xffffff;
			ASSERT_EQ(p.pixels[i], color) << thing.name << ", " << i;
		}
	}

	const std::vector<u8>& letters = disc.At(LETTERS_FILE);
	const Picture& digits = of("digits", 11 * 28, 48);
	constexpr u32 LEFT[] = {0, 31, 61, 92, 124, 155, 187, 217, 248, 280, 13};
	for (u32 y = 0; y < 48; y++)
	{
		for (u32 i = 0; i < 11; i++)
		{
			for (u32 x = 0; x < 28; x++)
			{
				const u32 color = ColorAt(letters, 0xca0 + Swizzled(letters[0x1160 + (y + (i == 10 ? 288 : 240)) * 512 + LEFT[i] + x]) * 4);
				const u32 gold = x < (i == 10 ? 14u : 27u) ? (color & 0xffff0000) | (color >> 8 & 0xff) * 3 / 4 << 8 : 0;
				ASSERT_EQ(digits.pixels[(y * 11 + i) * 28 + x], gold) << i << ": " << x << ", " << y;
			}
		}
	}
}

TEST(GamePanelArt, ReadsLegoBatmansPicturesInTheOrderOfTheDisc)
{
	Disc disc = PackedDisc();
	Collector out;
	std::vector<u32> sectors;
	const auto noting = [&, read = disc.Reader()](u32 sector, std::span<u8> dest) { return sectors.push_back(sector), read(sector, dest); };
	ASSERT_TRUE(PublishDisc(GAME, noting, out.Sink(), 0));
	EXPECT_TRUE(std::ranges::is_sorted(sectors));
}

TEST(GamePanelArt, StopsLoadingLegoBatmansPictures)
{
	for (const u32 limit : {2, 9, 12})
	{
		Collector out;
		out.limit = limit;
		EXPECT_FALSE(Loads(PackedDisc(), out));
		EXPECT_EQ(out.pictures.size(), limit);
	}
}

TEST(GamePanelArt, SurvivesOtherDiscsThanLegoBatmans)
{
	for (const u32 file : {HEROES_FILE, THINGS_FILE, LETTERS_FILE})
	{
		Disc disc = PackedDisc();
		PutWord(disc.At(file), 0, 0x1234);
		Collector out;
		EXPECT_FALSE(Loads(disc, out)) << file;
	}
	Collector out;
	EXPECT_FALSE(Loads(PackedDisc((567585 + 130) * 2048), out)) << "the pack ends before the letters do";
	EXPECT_FALSE(Loads(PackedDisc(0), out));
	EXPECT_FALSE(Loads(Disc(), out));
}
