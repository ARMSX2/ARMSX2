// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Samurai Champloo: Sidetracked: the reader, what comes off its screen, and its pictures.

#include "panels/SamuraiChamploo/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <algorithm>
#include <map>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::SamuraiChamploo;
	constexpr u32 WINDOWS = 0x1cb5600, SWORDSMAN = 0x1cbe280, PURSE = 0x1a013c0, MOVES = 0x1a07560, MAP = 0x1c4f700, AREA = 0x1012640;
	constexpr u32 SLIDE = WINDOWS + 0x4ec, ABOVE = 0x1fd524, JIN_TABLE = 0x41a630, RECORDS = 0x500000;

	struct Move
	{
		s32 move, x, y;
	};

	void PutMoves(GuestMemory& mem, std::initializer_list<Move> moves)
	{
		u32 at = MOVES;
		for (const Move& move : moves)
		{
			mem.Put(at, move);
			at += sizeof(Move);
		}
		mem.Put<s32>(at, -1);
	}

	/// Entry i of a hero's table: after this move, this button leads to that one.
	void PutEntry(GuestMemory& mem, u32 table, u32 i, s32 from, u8 button, u16 to)
	{
		const u32 record = RECORDS + i * 16;
		mem.Put<u32>(table + i * 16, 1);
		mem.Put(table + i * 16 + 4, from);
		mem.Put(table + i * 16 + 8, record);
		mem.Put(record + 5, button);
		mem.Put<u16>(record + 6, to | 0x1000);
	}

	void PutFoe(GuestMemory& mem, u32 i, float x, float z, u32 flags = 1)
	{
		mem.Put(MAP + 0x1cf0 + i * 0x2a0, x);
		mem.Put(MAP + 0x1cf8 + i * 0x2a0, z);
		mem.Put(MAP + 0x1de8 + i * 0x2a0, flags);
	}

	/// Jin on the second of three squares, with two around him.
	GuestMemory Playing()
	{
		GuestMemory mem;
		mem.Put(0x44c380, WINDOWS);
		mem.Put(0x49cca4, SWORDSMAN);
		mem.Put(0x44c39c, PURSE);
		mem.Put<u32>(ABOVE, 0x1a00010c);
		mem.Put(SLIDE, 1.0f);
		mem.Put<u8>(WINDOWS + 0x76c, 1);
		mem.Put<u8>(WINDOWS + 0x816, 1);
		mem.Put(WINDOWS + 0x1168, 0.805f);
		mem.Put(WINDOWS + 0xff8, 0.45f);
		mem.Put(WINDOWS + 0x140c, 0.25f);
		mem.Put<u32>(WINDOWS + 0xfec, 83);
		mem.Put<u32>(WINDOWS + 0x1150, 52);
		mem.Put<u32>(WINDOWS + 0x1154, 131);
		mem.Put<u32>(PURSE + 0x20, 12);
		std::memcpy(&mem.Bytes()[SWORDSMAN + 0x17564], "JIN000.RSL", 10);
		mem.Put<s32>(SWORDSMAN + 0x21bc, 107);

		PutMoves(mem, {{1, 204, 25}, {106, 218, 25}, {107, 232, 25}, {108, 246, 25}, {124, 246, 40}, {119, 217, 55}, {140, 217, 70}});
		PutEntry(mem, JIN_TABLE, 0, 1, 0x08, 106);
		PutEntry(mem, JIN_TABLE, 1, 106, 0x08, 107);
		PutEntry(mem, JIN_TABLE, 2, 107, 0x08, 108);
		PutEntry(mem, JIN_TABLE, 3, 107, 0x10, 124);
		PutEntry(mem, JIN_TABLE, 4, 1, 0x40, 119);
		PutEntry(mem, JIN_TABLE, 5, 1, 0x20, 140);
		PutEntry(mem, JIN_TABLE, 6, 2, 0x10, 106); // from another stance

		mem.Put(MAP + 0x70, AREA);
		mem.Put<u32>(AREA + 0x40, 512);
		mem.Put<u32>(AREA + 0x44, 512);
		mem.Put(MAP + 0x50, 100.0f);
		mem.Put(MAP + 0x54, -200.0f);
		mem.Put(MAP + 0x1844, 200.0f);
		mem.Put(MAP + 0x184c, -300.0f);
		mem.Put(MAP + 0x1840, 1.5707963f);
		PutFoe(mem, 0, 250.0f, -350.0f);
		PutFoe(mem, 1, 0.0f, 0.0f, 0xe);
		PutFoe(mem, 11, 100.0f, -200.0f);
		return mem;
	}

	s32 Value(const GuestMemory& mem, u32 value)
	{
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		return f[Points + value];
	}

	template <typename T>
	s32 With(u32 addr, T value, u32 wanted)
	{
		GuestMemory mem = Playing();
		mem.Put(addr, value);
		return Value(mem, wanted);
	}

	constexpr s32 Step(s32 button, s32 before, s32 right, s32 down, bool now = false)
	{
		return button | (before + 1) << 3 | right << 9 | down << 18 | now << 27;
	}

	std::vector<s32> Steps(const GuestMemory& mem)
	{
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		return {&f[Points + CHAMPLOO_STEP], &f[Points + CHAMPLOO_STEP] + f[Points + CHAMPLOO_STEPS]};
	}

	u32 WordAt(const std::vector<u8>& bytes, u32 at)
	{
		u32 value;
		std::memcpy(&value, &bytes[at], 4);
		return value;
	}
} // namespace

TEST(GamePanels, SamuraiChamplooReadsTheFight)
{
	const Frame f = Playing().Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	// On the map 100 to the right of its middle, and 100 above it.
	const s32 expected[] = {0, 805, 450, 250, 12, 83, 52, 131, 1, 4096 + 347, 4096 - 434, 90, 7};
	for (u32 i = 0; i < std::size(expected); i++)
		EXPECT_EQ(f[Points + i], expected[i]) << i;
	EXPECT_EQ(f[Nearby], 2);
	EXPECT_EQ(PointX(f[Points + CHAMPLOO_FOES]), 176);
	EXPECT_EQ(PointY(f[Points + CHAMPLOO_FOES]), -224);
	EXPECT_EQ(PointX(f[Points + CHAMPLOO_FOES + 1]), -352);
	EXPECT_EQ(PointY(f[Points + CHAMPLOO_FOES + 1]), 448);
}

TEST(GamePanels, SamuraiChamplooKeepsToWhatItsGaugesShow)
{
	EXPECT_EQ(With(WINDOWS + 0x1168, 1.5f, CHAMPLOO_HEALTH), 1000);
	EXPECT_EQ(With(WINDOWS + 0x1168, -1.0f, CHAMPLOO_HEALTH), 0);
	EXPECT_EQ(With(WINDOWS + 0xff8, NOT_A_NUMBER, CHAMPLOO_WEAPON), 0);
	EXPECT_EQ(With(WINDOWS + 0x140c, 2.0f, CHAMPLOO_TENSION), 1000);
	EXPECT_EQ(With<s32>(PURSE + 0x20, 1000000, CHAMPLOO_GOLD), 999999);
	EXPECT_EQ(With<s32>(WINDOWS + 0xfec, -1, CHAMPLOO_COINS), 0);
	EXPECT_EQ(With<s32>(WINDOWS + 0x1150, 1000000, CHAMPLOO_TRICK), 999999);
	EXPECT_EQ(With<s32>(WINDOWS + 0x1154, 1000, CHAMPLOO_SECONDS), 999);
	EXPECT_EQ(With(MAP + 0x1840, NOT_A_NUMBER, CHAMPLOO_ANGLE), 0);
	EXPECT_EQ(With(MAP + 0x1840, 6.2831855f + 1.5707963f, CHAMPLOO_ANGLE), 90);
	EXPECT_EQ(With(MAP + 0x1844, NOT_A_NUMBER, CHAMPLOO_ACROSS), 0);
	EXPECT_EQ(With(MAP + 0x184c, 1e30f, CHAMPLOO_DOWN), 32000);
}

TEST(GamePanels, SamuraiChamplooHasTheMovesOfTheComboWindow)
{
	const std::vector<s32> steps = {Step(CHAMPLOO_START, -1, 0, 0), Step(CHAMPLOO_SQUARE, 0, 14, 0), Step(CHAMPLOO_SQUARE, 1, 28, 0, true),
		Step(CHAMPLOO_SQUARE, 2, 42, 0), Step(CHAMPLOO_TRIANGLE, 2, 42, 15), Step(CHAMPLOO_CROSS, 0, 13, 30), Step(CHAMPLOO_CIRCLE, 0, 13, 45)};
	GuestMemory mem = Playing();
	EXPECT_EQ(Steps(mem), steps);

	// With its display away the game has them above the screen.
	for (u32 i = 0; i < steps.size(); i++)
		mem.Put<s32>(MOVES + i * 12 + 8, s32(WordAt(mem.Bytes(), MOVES + i * 12 + 8)) - 289);
	EXPECT_EQ(Steps(mem), steps);

	mem.Put<s32>(SWORDSMAN + 0x21bc, 1);
	EXPECT_EQ(Steps(mem)[0], Step(CHAMPLOO_START, -1, 0, 0, true)) << "he stands";
	mem.Put<s32>(SWORDSMAN + 0x21bc, 109);
	EXPECT_TRUE(std::ranges::none_of(Steps(mem), [](s32 step) { return step >> 27 & 1; })) << "no move of the window";
}

TEST(GamePanels, SamuraiChamplooKeepsToTheButtonOfALine)
{
	GuestMemory mem = Playing();
	PutEntry(mem, JIN_TABLE, 7, 107, 0x20, 108);
	EXPECT_EQ(Steps(mem)[3], Step(CHAMPLOO_SQUARE, 2, 42, 0)) << "a circle leads there as well";
	PutEntry(mem, JIN_TABLE, 2, 107, 0x20, 108);
	PutEntry(mem, JIN_TABLE, 7, 107, 0x08, 108);
	EXPECT_EQ(Steps(mem)[3], Step(CHAMPLOO_SQUARE, 2, 42, 0)) << "and comes first";
	PutEntry(mem, JIN_TABLE, 7, 107, 0x20, 108);
	EXPECT_EQ(Steps(mem)[3], Step(CHAMPLOO_CIRCLE, 2, 42, 0));
	PutEntry(mem, JIN_TABLE, 4, 1, 0x01, 119);
	EXPECT_EQ(Steps(mem)[5], Step(CHAMPLOO_START, 0, 13, 30)) << "no button";
}

TEST(GamePanels, SamuraiChamplooFindsTheMoveBeforeAnother)
{
	GuestMemory mem = Playing();
	PutEntry(mem, JIN_TABLE, 0, 2, 0x10, 106);
	PutEntry(mem, JIN_TABLE, 6, 1, 0x08, 106);
	EXPECT_EQ(Steps(mem)[1], Step(CHAMPLOO_SQUARE, 0, 14, 0)) << "the triangle leads there from another stance";
	PutMoves(mem, {{1, 204, 25}, {119, 217, 55}, {106, 231, 25}});
	EXPECT_EQ(Steps(mem)[2], Step(CHAMPLOO_START, -1, 27, 0)) << "no line goes up";
}

TEST(GamePanels, SamuraiChamplooHasRoomForManyMoves)
{
	GuestMemory mem = Playing();
	for (u32 i = 0; i < 40; i++)
		mem.Put(MOVES + i * 12, Move{s32(200 + i), s32(204 + i * 14), 25});
	const std::vector<s32> steps = Steps(mem);
	ASSERT_EQ(steps.size(), CHAMPLOO_MOST_STEPS);
	EXPECT_EQ(steps[31], Step(CHAMPLOO_START, 30, 434, 0));
	mem.Put<s32>(MOVES + 3 * 12, 0x200);
	EXPECT_EQ(Steps(mem).size(), 3u) << "no such move";
}

TEST(GamePanels, SamuraiChamplooKnowsItsHeroes)
{
	const struct
	{
		const char* file;
		u32 table;
	} HEROES[] = {{"JIN001.RSL", 0x41a630}, {"MUG000.RSL", 0x41caf0}, {"WRS000.RSL", 0x4243d0}};
	for (s32 i = 0; i < 3; i++)
	{
		GuestMemory mem = Playing();
		PutEntry(mem, JIN_TABLE, 0, 0, 0, 0);
		std::memcpy(&mem.Bytes()[SWORDSMAN + 0x17564], HEROES[i].file, 10);
		PutEntry(mem, HEROES[i].table, 9, 1, 0x10, 106);
		EXPECT_EQ(Value(mem, CHAMPLOO_HERO), i);
		EXPECT_EQ(Steps(mem)[1], Step(CHAMPLOO_TRIANGLE, 0, 14, 0)) << i;
	}
}

TEST(GamePanels, SamuraiChamplooHasAPageOnlyInAFight)
{
	const GuestMemory mem = Playing();
	ExpectRejected<u32>(mem, GAME, 0x44c380, 0, "no windows");
	ExpectRejected<u32>(mem, GAME, 0x49cca4, 0, "nobody is there, as in a film");
	ExpectRejected<u32>(mem, GAME, 0x49cca4, 0x1fff000, "somebody whose file is behind the end of the memory");
	ExpectRejected<u32>(mem, GAME, 0x44c39c, 0, "no purse");
	ExpectRejected<u32>(mem, GAME, 0x44c038, 1, "the pause menu");
	ExpectRejected<u8>(mem, GAME, WINDOWS + 0x76c, 0, "the game has its windows away");
	ExpectRejected<u8>(mem, GAME, SWORDSMAN + 0x17564, 'K', "not one of the heroes");
	ExpectRejected<s32>(mem, GAME, MOVES, -1, "it loads");
}

TEST(GamePanels, SamuraiChamplooHasAPageWithoutAMap)
{
	for (const auto& [at, value] : {std::pair{MAP + 0x70, 0u}, {AREA + 0x40, 256u}, {AREA + 0x44, 256u}, {WINDOWS + 0x816, 0u}, {MAP + 0x70, 0x1ff0000u}})
	{
		GuestMemory mem = Playing();
		mem.Put(at, value);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		EXPECT_EQ(f[Points + CHAMPLOO_MAP], 0) << std::hex << at;
		EXPECT_EQ(f[Nearby], 0);
	}
	GuestMemory cut = Playing();
	cut.Put<u32>(MAP + 0x70, 0x1fe0000);
	cut.Put<u32>(0x1fe0040, 512);
	cut.Put<u32>(0x1fe0044, 512);
	EXPECT_EQ(Value(cut, CHAMPLOO_MAP), 0) << "it goes on after the end of the memory";

	const GuestMemory mem = Playing();
	const s32 scene = mem.Read(GAME)[Scene];
	for (const u32 at : {AREA + 0x70 + 8 * 256, AREA + 0x70 + 504 * 256 + 255})
	{
		GuestMemory other = mem;
		other.Put<u8>(at, 1);
		EXPECT_NE(other.Read(GAME)[Scene], scene) << std::hex << at;
	}
}

TEST(GamePanels, SamuraiChamplooTakesItsDisplayOff)
{
	constexpr u32 ITEMS = Bit(Item::Map) | Bit(Item::Health) | Bit(Item::Weapon) | Bit(Item::Money) | Bit(Item::Score) | Bit(Item::Clock) |
						  Bit(Item::Style) | Bit(Item::Energy);
	const GuestMemory good = Playing();
	ExpectTheReaderDoesNotNotice(GAME, good.Bytes());
	std::vector<u8> memory = good.Bytes();
	OwnDisplay display;
	for (u32 item = 0; item < 32; item++)
	{
		if (ITEMS >> item & 1)
			EXPECT_FALSE(display.Update(GAME, memory, ITEMS & ~(1u << item), false)) << "the page has only a part of it";
	}
	EXPECT_EQ(memory, good.Bytes());
	EXPECT_TRUE(display.Update(GAME, memory, ITEMS, false));
	EXPECT_EQ(WordAt(memory, SLIDE), 0x35800000u);
	EXPECT_EQ(WordAt(memory, ABOVE), 0u);
	// A state saved then has it back after it is loaded.
	OwnDisplay later = AfterLoading();
	EXPECT_TRUE(later.Update(GAME, memory, 0, false));
	EXPECT_EQ(memory, good.Bytes());

	for (const u32 other : {SLIDE, ABOVE})
	{
		std::vector<u8> changed = good.Bytes();
		changed[other + 2] ^= 0x15;
		const u32 before = WordAt(changed, other);
		OwnDisplay fresh;
		fresh.Update(GAME, changed, ~0u, false);
		EXPECT_EQ(WordAt(changed, other), before) << std::hex << other;
		EXPECT_EQ(WordAt(changed, SLIDE) == 0x35800000, false) << "on its way, or another program";
	}
}

TEST(GamePanels, SamuraiChamplooLetsTheGameMoveItsWindows)
{
	GuestMemory mem = Playing();
	OwnDisplay display;
	ASSERT_TRUE(display.Update(GAME, mem.Bytes(), ~0u, false));
	// The game takes them away for a special move.
	mem.Put(SLIDE, 0.0f);
	mem.Put<u8>(WINDOWS + 0x76c, 0);
	display.Update(GAME, mem.Bytes(), 0, false);
	EXPECT_EQ(WordAt(mem.Bytes(), SLIDE), 0u);
	EXPECT_EQ(WordAt(mem.Bytes(), ABOVE), 0x1a00010cu);
	// They come back, and go once they are in their places.
	mem.Put<u8>(WINDOWS + 0x76c, 1);
	mem.Put(SLIDE, 0.5f);
	display.Update(GAME, mem.Bytes(), ~0u, false);
	EXPECT_EQ(WordAt(mem.Bytes(), SLIDE), 0x3f000000u);
	mem.Put(SLIDE, 1.0f);
	display.Update(GAME, mem.Bytes(), ~0u, false);
	EXPECT_EQ(WordAt(mem.Bytes(), SLIDE), 0x35800000u);
	display.Update(GAME, mem.Bytes(), 0, false);
	EXPECT_EQ(mem.Bytes(), Playing().Bytes());
}

// ---- The pictures ----

namespace
{
	struct Listed
	{
		const char* name;
		int width, height, depth;
		u32 pixels, colours, pixel_crc, colour_crc;
	};
	constexpr Listed PICTURES[] = {{"jin", 144, 92, 8, 0x1abffb0, 0x1ac33d0, 0x91e0de79, 0x863803a8},
		{"mugen", 144, 92, 8, 0x1ac3850, 0x1ac6c70, 0xd94af037, 0x40ac5c77}, {"worso", 144, 92, 8, 0x1ac70f0, 0x1aca510, 0x1a467b99, 0x3dcd3d1b},
		{"money", 144, 92, 8, 0x1acfef0, 0x1ad3310, 0xc66953d5, 0x905f66fb}, {"digits", 80, 48, 4, 0x1ad7f50, 0x1ad8730, 0xdc9e7d95, 0xaf286d9b},
		{"record", 80, 80, 8, 0x1adde70, 0x1adf7d0, 0xff08c096, 0x66864355}, {"triangle", 64, 64, 8, 0x1b46e50, 0x1b47eb0, 0xc5414cfa, 0xfbd07122},
		{"square", 64, 64, 8, 0x1b48330, 0x1b49390, 0xff077831, 0x4dd88b36}, {"circle", 64, 64, 8, 0x1b49810, 0x1b4a870, 0x92f83333, 0x9c42efed},
		{"cross", 64, 64, 8, 0x1b4acf0, 0x1b4bd50, 0x67aee343, 0x74a5a685}};

	std::map<std::string, Picture> PicturesIn(const GuestMemory& mem)
	{
		GuestMemory copy = mem;
		std::vector<Snapshot> shots = TexturesInMemory(GAME, ~0u);
		CaptureMain(shots, copy.Bytes());
		Collector out;
		PublishTextures(shots, out.Sink());
		std::map<std::string, Picture> pictures;
		for (const Picture& picture : out.pictures)
			pictures[picture.name] = picture;
		return pictures;
	}
} // namespace

TEST(GamePanelArt, FindsThePicturesOfSamuraiChamploo)
{
	GuestMemory good = Playing();
	for (const Listed& listed : PICTURES)
	{
		std::vector<u8> pixels(listed.width * listed.height * listed.depth / 8), colours(4 << listed.depth);
		for (size_t i = 0; i < pixels.size(); i++)
			pixels[i] = i * 73 + i / 97 * 31;
		for (size_t i = 0; i < colours.size(); i++)
			colours[i] = i % 4 == 3 ? 0x80 : i * 5 + i / 256 * 3;
		ForceChecksum(pixels, listed.pixel_crc);
		ForceChecksum(colours, listed.colour_crc);
		std::ranges::copy(pixels, good.Bytes().begin() + listed.pixels);
		std::ranges::copy(colours, good.Bytes().begin() + listed.colours);
	}
	// The map: one white pixel in the second column of the third row.
	good.Put<u8>(AREA + 0x70 + 2 * 256, 0xf0);
	good.Put<u32>(AREA + 0x70 + 0x20000 + 0x60 + 15 * 4, 0x80ffffff);

	const std::map<std::string, Picture> pictures = PicturesIn(good);
	EXPECT_EQ(pictures.size(), std::size(PICTURES) + 1);
	ASSERT_TRUE(pictures.contains("area"));
	const std::vector<u32>& area = pictures.at("area").pixels;
	ASSERT_EQ(area.size(), size_t(512 * 512));
	EXPECT_EQ(std::ranges::count(area, 0xffffffffu), 1);
	EXPECT_EQ(area[2 * 512 + 1], 0xffffffffu);
	for (const Listed& listed : PICTURES)
	{
		SCOPED_TRACE(listed.name);
		ASSERT_TRUE(pictures.contains(listed.name));
		const Picture& picture = pictures.at(listed.name);
		ASSERT_EQ(picture.pixels.size(), size_t(listed.width * listed.height));
		int wrong = 0;
		for (u32 i = 0; i < picture.pixels.size(); i++)
		{
			u32 index = good.Bytes()[listed.pixels + i * listed.depth / 8];
			if (listed.depth == 4)
				index = index >> i % 2 * 4 & 15;
			else
				index = (index & ~24) | (index & 8) << 1 | (index & 16) >> 1;
			const u8* c = &good.Bytes()[listed.colours + index * 4];
			wrong += (picture.pixels[i] & 0xffffff) != u32(c[0] << 16 | c[1] << 8 | c[2]);
		}
		EXPECT_EQ(wrong, 0);
		for (const u32 at : {listed.pixels + 10, listed.colours + 5})
		{
			GuestMemory mem = good;
			mem.Bytes()[at] ^= 1;
			EXPECT_FALSE(PicturesIn(mem).contains(listed.name)) << "another picture";
		}
	}
	GuestMemory none = good;
	none.Put<u32>(MAP + 0x70, 0);
	EXPECT_FALSE(PicturesIn(none).contains("area"));
}
