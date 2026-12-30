// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Sonic Heroes: the reader, what comes off its screen, and its pictures.

#include "panels/SonicHeroes/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <string>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::SonicHeroes;
	constexpr u32 FLAGS = 0xb11890, STAGE = 0x5a0000, TEAM = 0xb7c280, EMBLEMS = 0xb7fd50, METER = 0xb80200;
	constexpr u32 LEADER = 0xbfeb20, RING = 0xbff4c0, FLIGHT = 0xbff620, BLAST = 0xbff8e0;
	constexpr u32 STATE = 0x4de0e0, CHARGE = 0x4de0f0, REMAINS = 0x4de100;

	/// The words of the code around the display as the game has them, and what they become.
	constexpr struct
	{
		u32 address, shown, hidden;
	} CODE[] = {
		{0x2b3b50, 0x14400131, 0x10000131}, {0x2b4024, 0x14400060, 0x10000060}, {0x2b377c, 0x144000cb, 0x100000cb},
		{0x2b35d8, 0x1440000b, 0}, {0x2b35e0, 0x8f82b5bc, 0x8f82b580}, {0x2b35e4, 0x12220007, 0x0222102b},
		{0x2b35e8, 0, 0x14400007}, {0x2b35ec, 0x8f82b5c4, 0x8f82b598}, {0x2b35f0, 0x12220004, 0x0051102b},
		{0x2b35f4, 0, 0x10400006}, {0x2b35fc, 0x16220004, 0}};

	/// In flight, with the gauge half full.
	GuestMemory Playing()
	{
		GuestMemory mem;
		mem.Put<u32>(0x4cddb8, 5);
		mem.Put(0x477df0, FLAGS);
		mem.Put<u8>(FLAGS + 0x1a, 1);
		mem.Put<u8>(FLAGS + 0x1b, 1);
		mem.Put<s32>(FLAGS + 0x40, -1);
		mem.Put(0x4cdde0, STAGE);
		mem.Put<u32>(STAGE + 4, 1);
		mem.Put(0x4cdc40, TEAM);
		mem.Put<u32>(TEAM, 0x462bd8);
		mem.Put<u32>(TEAM + 0x148, 2);
		mem.Put<u8>(TEAM + 0x208, 3);
		mem.Put<u8>(TEAM + 0x209, 2);
		mem.Put<u8>(TEAM + 0x20a, 1);
		mem.Put(0x4ddea0, EMBLEMS);
		mem.Put<u32>(EMBLEMS + 0x74, 0x4f);
		mem.Put(0x4ddef0, METER);
		mem.Put<u32>(METER + 0x3c, 1);
		mem.Put(METER + 0x34, 0.13f);
		mem.Put<s32>(0x4de0b0, 12000);
		mem.Put<s32>(0x4de0b4, 300);
		mem.Put<s32>(0x4de0b8, 40);
		mem.Put<s32>(0x4de080, 57);
		mem.Put<u8>(0x477d7c, 1);
		mem.Put<u8>(0x477d80, 11);
		mem.Put<u8>(0x477d84, 17);
		mem.Put(CHARGE, 55.0f);
		mem.Put(0x477cf0, LEADER);
		mem.Put(0x477ce8, RING);
		mem.Put(0x477cf8, FLIGHT);
		mem.Put(0x477d08, BLAST);
		for (const auto& word : CODE)
			mem.Put(word.address, word.shown);
		return mem;
	}

	u32 WordAt(const std::vector<u8>& memory, u32 address)
	{
		u32 value;
		std::memcpy(&value, &memory[address], sizeof(value));
		return value;
	}

	s32 Value(const GuestMemory& mem, u32 value) { return mem.Read(GAME)[Points + value]; }
} // namespace

TEST(GamePanels, SonicHeroesShowsWhatTheGameShows)
{
	const Frame f = Playing().Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	const s32 expected[] = {12340, 7128, 57, HEROES_CHARGING, 550, 2, 3, 1, 2, 4, 870};
	for (size_t i = 0; i < std::size(expected); i++)
		EXPECT_EQ(f[Points + i], expected[i]) << i;
}

TEST(GamePanels, SonicHeroesKeepsItsNumbersInTheirPlaces)
{
	GuestMemory mem = Playing();
	mem.Put<s32>(0x4de080, 1200);
	EXPECT_EQ(Value(mem, HEROES_RINGS), 999);
	mem.Put<s32>(0x4de080, -1);
	EXPECT_EQ(Value(mem, HEROES_RINGS), 0);
	mem.Put<s32>(0x4de0b0, 0x7fffffff);
	EXPECT_EQ(Value(mem, HEROES_SCORE), 99999999);
	mem.Put<s32>(0x4de0b0, -100000);
	EXPECT_EQ(Value(mem, HEROES_SCORE), 0);
	mem.Put<u8>(0x477d7c, 99);
	mem.Put<u8>(0x477d80, 59);
	mem.Put<u8>(0x477d84, 58);
	EXPECT_EQ(Value(mem, HEROES_TIME), 99 * 6000 + 5996);
	mem.Put<u8>(0x477d84, 59);
	EXPECT_EQ(Value(mem, HEROES_TIME), 99 * 6000 + 5999) << "the end of its clock";
	mem.Put<u8>(TEAM + 0x208, 9);
	EXPECT_EQ(Value(mem, HEROES_LEVEL), 3);
	mem.Put<u32>(METER + 0x3c, 0);
	EXPECT_EQ(Value(mem, HEROES_FLIGHT), -1);
}

TEST(GamePanels, SonicHeroesHasTheGaugeOfTheTeamBlast)
{
	const struct
	{
		u32 state;
		float charge, remains;
		s32 blast, share;
	} SEEN[] = {{0, 0, 0, HEROES_CHARGING, 0}, {0, 100, 0, HEROES_CHARGING, 1000}, {0, NAN, 0, HEROES_CHARGING, 0}, {1, 100, 0, HEROES_READY, 1000},
		{2, 100, 0, HEROES_BURNING, 1000}, {3, 100, 0.8f, HEROES_BURNING, 800}, {4, 100, 0.8f, HEROES_CHARGING, 0}};
	for (const auto& [state, charge, remains, blast, share] : SEEN)
	{
		GuestMemory mem = Playing();
		mem.Put(STATE, state);
		mem.Put(CHARGE, charge);
		mem.Put(REMAINS, remains);
		EXPECT_EQ(Value(mem, HEROES_BLAST), blast) << state;
		EXPECT_EQ(Value(mem, HEROES_CHARGE), share) << state << " " << charge;
	}
}

TEST(GamePanels, SonicHeroesHasAPageOnlyInPlay)
{
	const GuestMemory mem = Playing();
	for (const u32 mode : {0u, 1u, 6u})
		ExpectRejected<u32>(mem, GAME, 0x4cddb8, mode, "the title, loading, or the pause menu");
	for (const u32 flag : {5, 6, 7, 8, 9, 10, 0x18, 0x1e, 0x22})
		ExpectRejected<u8>(mem, GAME, FLAGS + flag, 1, "the game hides its display");
	for (const u32 flag : {0x1a, 0x1b})
		ExpectRejected<u8>(mem, GAME, FLAGS + flag, 0, "the game draws a part of it only");
	ExpectRejected<s32>(mem, GAME, FLAGS + 0x40, 0, "a scene");
	for (const u32 stage : {0x28, 0x31, 0x50, 0x59})
		ExpectRejected<u32>(mem, GAME, STAGE + 4, stage, "a bonus stage or one of an emerald");
	for (const u32 stage : {0x27, 0x32, 0x4f, 0x5a})
	{
		GuestMemory other = mem;
		other.Put(STAGE + 4, stage);
		EXPECT_EQ(other.Read(GAME)[Valid], 1) << stage;
	}
	for (const u32 pointer : {0x477df0, 0x4cdde0, 0x4cdc40, 0x4ddea0, 0x4ddef0})
		ExpectRejected<u32>(mem, GAME, pointer, 0, "nothing is there");
	ExpectRejected<u32>(mem, GAME, TEAM, 0x462bd4, "not a team");
	ExpectRejected<u32>(mem, GAME, TEAM + 0x148, 3, "no such formation");
	ExpectRejected<u32>(mem, GAME, 0x478050, 4, "no such team");
}

TEST(GamePanels, SonicHeroesLoadsTheHeadsOfEachTeam)
{
	for (u32 team = 0; team < 4; team++)
	{
		GuestMemory mem = Playing();
		mem.Put(0x478050, team);
		EXPECT_EQ(mem.Read(GAME)[Scene], s32(team + 1));
	}
}

TEST(GamePanels, SonicHeroesTakesItsDisplayOff)
{
	const GuestMemory good = Playing();
	ExpectTheReaderDoesNotNotice(GAME, good.Bytes());
	// The first two words are of the time and the score, the third is of the number of the rings, and the others are of the models,
	// which go together or not at all.
	constexpr u32 MODELS = Bit(Item::Money) | Bit(Item::Energy) | Bit(Item::Party);
	constexpr std::pair<u32, u32> PARTS[] = {{Bit(Item::Clock), 0b1}, {Bit(Item::Score), 0b10}, {Bit(Item::Money), 0b100}, {Bit(Item::Energy), 0},
		{Bit(Item::Party), 0}, {Bit(Item::Energy) | Bit(Item::Party), 0}, {MODELS, 0x7fc}};
	for (const auto& [items, words] : PARTS)
	{
		std::vector<u8> memory = good.Bytes();
		OwnDisplay display;
		EXPECT_EQ(display.Update(GAME, memory, items, false), words != 0);
		for (size_t i = 0; i < std::size(CODE); i++)
			EXPECT_EQ(WordAt(memory, CODE[i].address), words >> i & 1 ? CODE[i].hidden : CODE[i].shown) << i;
	}
	std::vector<u8> memory = good.Bytes();
	OwnDisplay display;
	EXPECT_TRUE(display.Update(GAME, memory, ~0u, false));
	for (const auto& word : CODE)
		EXPECT_EQ(WordAt(memory, word.address), word.hidden) << std::hex << word.address;
	// A state saved then has it back after it is loaded.
	OwnDisplay later = AfterLoading();
	EXPECT_TRUE(later.Update(GAME, memory, 0, false));
	EXPECT_EQ(memory, good.Bytes());
}

TEST(GamePanels, SonicHeroesLeavesOtherCodeAlone)
{
	const auto expect_untouched = [](u32 address, u32 value, const char* why) {
		GuestMemory mem = Playing();
		mem.Put(address, value);
		std::vector<u8> memory = mem.Bytes();
		OwnDisplay display;
		EXPECT_FALSE(display.Update(GAME, memory, ~0u, false)) << why;
		EXPECT_EQ(memory, mem.Bytes()) << why;
	};
	for (const auto& word : CODE)
		expect_untouched(word.address, 0x24020001, "another program");
	expect_untouched(0x477cf0, 0, "no models");
	expect_untouched(0x477ce8, LEADER - 0x160, "the ring comes before the leader");
	expect_untouched(0x477ce8, BLAST + 0x160, "the ring comes after the gauge");
	expect_untouched(0x477cf8, BLAST + 0x160, "the flight comes after the gauge");
	expect_untouched(0x477cf8, LEADER - 0x160, "the flight comes before the leader");
}

// ---- The pictures ----

namespace
{
	struct Kept
	{
		const char* name;
		int width, height, depth;
		u32 crc; // 0 for those that are not the same for each team
	};
	constexpr Kept KEPT[] = {{"fchg_001", 16, 16, 8, 0xf51c407e}, {"fchg_003", 16, 16, 8, 0x8a6ee9a9}, {"fchg_007", 64, 64, 8, 0x147aeb62}, {"fchg_009", 64, 64, 8, 0x411caad1},
		{"fchg_011", 64, 64, 8, 0xf3bcee93}, {"fchg_013", 64, 64, 8, 0}, {"fchg_015", 64, 64, 8, 0}, {"fchg_017", 64, 64, 8, 0},
		{"flymeter_005", 128, 128, 8, 0xacbb1ba9}, {"nofchg_001", 64, 64, 4, 0x314d4f53}, {"ring_001", 32, 32, 4, 0x2617c611}, {"sfa_001", 128, 16, 32, 0x2a07e8dd},
		{"sfa_003", 128, 16, 32, 0x7bc49a2e}, {"sfa_005", 8, 8, 32, 0xb81c0f70}, {"sfa_007", 64, 8, 32, 0xdd47f0ec}, {"sfa_011", 32, 16, 32, 0x9b4025b8},
		{"sfa_015", 16, 16, 32, 0x2769c926}, {"a", 128, 128, 32, 0xb5f638c0}};
	constexpr u32 SET = 0xd077a4, FONT = 0x700000, NUMBERS = 0xd07900, ENTRIES = 0x1000000, ENTRY = 0x100, FILES = 0x1100000, FILE_SIZE = 0x11000;

	u32 EntryOf(size_t i) { return ENTRIES + u32(i) * ENTRY; }
	u32 PixelsOf(size_t i) { return FILES + u32(i) * FILE_SIZE; }

	/// The sets as rings of links, with the first entry of the display's being none of ours, though its name starts like one.
	GuestMemory WithPictures()
	{
		GuestMemory mem = Playing();
		mem.Put(0x477cd8, SET);
		mem.Put(0x477d4c, FONT);
		mem.Put(FONT + 0x14, NUMBERS);
		constexpr size_t LAST = std::size(KEPT) - 1; // the numbers
		const u32 other = EntryOf(std::size(KEPT));
		mem.Put(SET + 8, other + 8);
		std::memcpy(&mem.Bytes()[other + 16], "fchg_0010", 10);
		mem.Put(other + 8, EntryOf(0) + 8);
		mem.Put(NUMBERS + 8, EntryOf(LAST) + 8);
		for (size_t i = 0; i < std::size(KEPT); i++)
		{
			const Kept& kept = KEPT[i];
			const u32 entry = EntryOf(i), raster = entry + 0x80, size = kept.width * kept.height * kept.depth / 8;
			mem.Put(entry, raster);
			mem.Put(entry + 8, i == LAST ? NUMBERS + 8 : i + 1 == LAST ? SET + 8 : EntryOf(i + 1) + 8);
			std::memcpy(&mem.Bytes()[entry + 16], kept.name, std::strlen(kept.name) + 1);
			mem.Put(raster + 4, PixelsOf(i));
			mem.Put(raster + 8, kept.depth == 32 ? 0 : PixelsOf(i) + size);
			mem.Put<s32>(raster + 0xc, kept.width);
			mem.Put<s32>(raster + 0x10, kept.height);
			mem.Put<s32>(raster + 0x14, kept.depth);
			// The pixels and then the colours, all of one shade but for what makes the checksum right.
			std::vector<u8> bytes(size + (kept.depth == 32 ? 0 : 4 << kept.depth), 0x80);
			bytes[0] = kept.depth == 32 ? 0x10 : 0x80;
			if (kept.crc)
				ForceChecksum(bytes, kept.crc);
			std::ranges::copy(bytes, mem.Bytes().begin() + PixelsOf(i));
		}
		return mem;
	}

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

TEST(GamePanelArt, FindsThePicturesOfSonicHeroes)
{
	const GuestMemory good = WithPictures();
	const std::map<std::string, Picture> pictures = PicturesIn(good);
	EXPECT_EQ(pictures.size(), std::size(KEPT));
	for (size_t i = 0; i < std::size(KEPT); i++)
	{
		const Kept& kept = KEPT[i];
		SCOPED_TRACE(kept.name);
		ASSERT_TRUE(pictures.contains(kept.name));
		const std::vector<u32>& pixels = pictures.at(kept.name).pixels;
		ASSERT_EQ(pixels.size(), size_t(kept.width * kept.height));
		EXPECT_EQ(pixels[0], kept.depth == 32 ? 0xff108080u : 0xff808080u);
		const u32 raster = EntryOf(i) + 0x80;
		for (const u32 at : {EntryOf(i) + 16, raster + 0xc, raster + 0x10, raster + 0x14, raster + 7, PixelsOf(i) + 9})
		{
			if (at == PixelsOf(i) + 9 && !kept.crc)
				continue;
			GuestMemory mem = good;
			mem.Bytes()[at] ^= 0x40;
			EXPECT_FALSE(PicturesIn(mem).contains(kept.name)) << std::hex << at;
		}
	}
	EXPECT_TRUE(PicturesIn(Playing()).empty());
}

TEST(GamePanelArt, SonicHeroesLeavesABrokenSetAlone)
{
	// The ring leads back to an entry instead of the set. A name that is not there must not be looked for forever.
	GuestMemory mem = WithPictures();
	mem.Put(EntryOf(3) + 8, EntryOf(2) + 8);
	const std::map<std::string, Picture> pictures = PicturesIn(mem);
	EXPECT_EQ(pictures.size(), 5u) << "four from the display and the numbers";
}

TEST(GamePanelArt, DecodesAPictureWithItsOwnColours)
{
	std::vector<u8> pixels(4 * 2 * 4);
	for (size_t i = 0; i < pixels.size(); i++)
		pixels[i] = u8(i);
	pixels[7] = 0x80;
	Collector out;
	EXPECT_TRUE(Decode(Texture{"own", 3, 2, 32, Layout::Linear, 0, 0, 0, 0, 4}, pixels, {}, out.Sink()));
	ASSERT_EQ(out.pictures.size(), 1u);
	const std::vector<u32> expected = {0x06000102, 0xff040506, 0x1608090a, 0x26101112, 0x2e141516, 0x3618191a};
	EXPECT_EQ(out.pictures[0].pixels, expected);
	pixels.pop_back();
	EXPECT_FALSE(Decode(Texture{"own", 3, 2, 32, Layout::Linear, 0, 0, 0, 0, 4}, pixels, {}, out.Sink()));
}
