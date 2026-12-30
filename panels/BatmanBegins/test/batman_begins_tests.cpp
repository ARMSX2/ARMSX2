// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Batman Begins: the reader, what comes off its screen, and its pictures.

#include "panels/BatmanBegins/Layout.h"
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
	constexpr Game GAME = Game::BatmanBegins;
	constexpr u32 SCREEN = 0x45eff0, EMBLEM = 0x4605d4, REPUTATION = 0x4625a4, FEAR = 0x462980, WEAKNESS = 0x462e00, FOE = 0x4636dc, CORNER = 0x4640d0;
	constexpr u32 HEALTH = 0x460bf4, GLOW = 0x460658, HURT = 0x460c04, SOMEBODY = 0x4c6a10, NAME = 0x469fe0, HEART = 0x46a160;
	constexpr u32 OBJECTS[] = {EMBLEM, REPUTATION, FEAR, WEAKNESS};
	constexpr u32 NAME_TEXT = 0x4637c8, WEAPON_PIECE = 0x463b14, HEART_TEXT = 0x463c54, HEALTH_BAR = 0x463dcc;
	constexpr u32 CARD_TEXTS[] = {NAME_TEXT, HEART_TEXT};
	constexpr u32 CARD_PIECES[] = {0x463914, 0x4639b4, 0x463a54, WEAPON_PIECE, 0x463bb4, 0x463d28, 0x463e34, 0x463ed4, 0x463f78};

	void PutText(GuestMemory& mem, u32 at, std::string_view text)
	{
		for (const char letter : text)
		{
			mem.Put<u16>(at, u8(letter));
			at += 2;
		}
		mem.Put<u16>(at, 0);
	}

	/// In a fight, just hit.
	GuestMemory Playing()
	{
		GuestMemory mem;
		for (const auto& [object, type] : {std::pair{EMBLEM, 0x3c6f50u}, {REPUTATION, 0x3c6b98u}, {FEAR, 0x3c70a0u}, {WEAKNESS, 0x3c7138u}, {FOE, 0x3c6920u}})
			mem.Put(object + 0x64, type);
		for (const u32 text : CARD_TEXTS)
			mem.Put<u32>(text + 0x64, 0x3c58a0);
		for (const u32 piece : CARD_PIECES)
			mem.Put<u32>(piece + 0x64, 0x3c5990);
		for (const u32 part : {NAME_TEXT, HEART_TEXT, WEAPON_PIECE})
			mem.Put<u32>(part + 4, 0x20);
		mem.Put<u32>(CORNER + 4, 0x1000);
		mem.Put<u32>(REPUTATION + 4, 4);
		mem.Put<u32>(FEAR + 4, 0x35);
		mem.Put<u32>(WEAKNESS + 4, 0x30);
		mem.Put<u32>(0x408504, 0x4af660);
		mem.Put<u32>(0x4af660 + 0x14c, SOMEBODY);
		mem.Put(SOMEBODY + 0x528, 30.0f);
		mem.Put(HEALTH, 0.9f);
		mem.Put<u32>(GLOW, 0x20);
		mem.Put(HURT, 0.667f);
		mem.Put(FEAR + 0x300, 0.25f);
		mem.Put(FEAR + 0x1a0, 47.5f / 64);
		mem.Put(WEAKNESS + 0x300, 0.75f);
		mem.Put(0x463830, NAME);
		mem.Put(0x463cbc, HEART);
		PutText(mem, NAME, "Crane Thug");
		PutText(mem, HEART, "102");
		mem.Put<u32>(0x463b7c, 0x6000176);
		mem.Put<u32>(0x463cdc, 0xff00ff00);
		mem.Put(0x464024, 0.6667f);
		return mem;
	}

	u32 WordAt(const std::vector<u8>& memory, u32 address)
	{
		u32 value;
		std::memcpy(&value, &memory[address], sizeof(value));
		return value;
	}

	s32 Value(const GuestMemory& mem, u32 value) { return mem.Read(GAME)[Points + value]; }

	std::string NameIn(const GuestMemory& mem)
	{
		const Frame f = mem.Read(GAME);
		return std::string(reinterpret_cast<const char*>(&f[u32(Points) + BEGINS_NAME]));
	}
} // namespace

TEST(GamePanels, BatmanBeginsShowsWhatTheGameShows)
{
	const GuestMemory mem = Playing();
	const Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	const s32 expected[] = {6, 1, 667, 1, 1, 102, s32(0xff00ff00), 667, 300, -1, 2, -1};
	for (size_t i = 0; i < std::size(expected); i++)
		EXPECT_EQ(f[Points + i], expected[i]) << i;
	EXPECT_EQ(NameIn(mem), "Crane Thug");
}

TEST(GamePanels, BatmanBeginsLightsItsSegments)
{
	const struct
	{
		float health;
		s32 full, part;
	} SEEN[] = {{1.0f, 7, 0}, {17 / 21.0f, 5, 2}, {0.904762f, 6, 1}, {6.5f / 7, 6, 2}, {6.7f / 7, 6, 3}, {0.01f, 0, 1}, {0, 0, 0}, {-1, 0, 0}, {2, 7, 0}, {NAN, 0, 0}};
	for (const auto& [health, full, part] : SEEN)
	{
		GuestMemory mem = Playing();
		mem.Put(HEALTH, health);
		EXPECT_EQ(Value(mem, BEGINS_HEALTH), full) << health;
		EXPECT_EQ(Value(mem, BEGINS_PART), part) << health;
	}
	GuestMemory mem = Playing();
	mem.Put<u32>(GLOW, 0x21);
	EXPECT_EQ(Value(mem, BEGINS_HURT), 0) << "the glow is over";
}

TEST(GamePanels, BatmanBeginsKnowsItsEnemies)
{
	const u32 weapons[] = {0x6000176, 0x6000177, 0x6000273, 0x6000274, 0x6000342, 0x600036a, 0x6000139};
	for (s32 i = 0; i < 7; i++)
	{
		GuestMemory mem = Playing();
		mem.Put(0x463b7c, weapons[i]);
		EXPECT_EQ(Value(mem, BEGINS_WEAPON), i < 6 ? i + 1 : 0);
	}
	GuestMemory mem = Playing();
	mem.Put<u32>(0x463cdc, 0xff1020ff);
	EXPECT_EQ(Value(mem, BEGINS_HEART_COLOUR), s32(0xffff2010));
	mem.Put<u8>(0x464020, 1);
	EXPECT_EQ(Value(mem, BEGINS_FOE_HEALTH), -1) << "he is too afraid to have a bar";
	PutText(mem, HEART, "--");
	EXPECT_EQ(Value(mem, BEGINS_HEART), 0);
	PutText(mem, HEART, "1023");
	EXPECT_EQ(Value(mem, BEGINS_HEART), 102);
	PutText(mem, NAME, "A name that has more letters than fit in there");
	EXPECT_EQ(NameIn(mem), "A name that has more letters th");
	PutText(mem, NAME, "Thug");
	mem.Put<u16>(NAME + 4, 0x3042);
	EXPECT_EQ(NameIn(mem), "Th");

	for (const u32 gone : {FOE + 4, u32(0x463830), u32(0x463cbc)})
	{
		GuestMemory none = Playing();
		none.Put<u32>(gone, gone == FOE + 4 ? 1 : 0);
		const Frame f = none.Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		for (u32 i = BEGINS_FOE; i <= BEGINS_FOE_HEALTH; i++)
			EXPECT_EQ(f[Points + i], 0) << std::hex << gone;
		EXPECT_EQ(f[u32(Points) + BEGINS_NAME], 0);
	}
}

TEST(GamePanels, BatmanBeginsHasOnlyTheNameOfADoor)
{
	GuestMemory mem = Playing();
	PutText(mem, NAME, "Door");
	for (const u32 part : {WEAPON_PIECE, HEART_TEXT, HEALTH_BAR})
		mem.Put<u32>(part + 4, 0x21);
	EXPECT_EQ(Value(mem, BEGINS_FOE), 1);
	EXPECT_EQ(NameIn(mem), "Door");
	EXPECT_EQ(Value(mem, BEGINS_WEAPON), 0) << "these are the last enemy's";
	EXPECT_EQ(Value(mem, BEGINS_HEART), -1);
	EXPECT_EQ(Value(mem, BEGINS_FOE_HEALTH), -1);
	// Each goes by a part of its own, and the panel's own mark does not count.
	mem.Put<u32>(HEART_TEXT + 4, 0x1020);
	EXPECT_EQ(Value(mem, BEGINS_HEART), 102);
	EXPECT_EQ(Value(mem, BEGINS_FOE_HEALTH), -1);
	mem.Put<u32>(HEALTH_BAR + 4, 0);
	EXPECT_EQ(Value(mem, BEGINS_FOE_HEALTH), 667);
	mem.Put<u32>(WEAPON_PIECE + 4, 0x1020);
	EXPECT_EQ(Value(mem, BEGINS_WEAPON), 1);
}

TEST(GamePanels, BatmanBeginsLeavesTheSignForAGadget)
{
	const GuestMemory good = Playing();
	std::vector<u8> memory = good.Bytes();
	OwnDisplay display;
	EXPECT_TRUE(display.Update(GAME, memory, Bit(Item::Foe), false));
	EXPECT_EQ(WordAt(memory, FOE + 4), WordAt(good.Bytes(), FOE + 4)) << "the card draws the sign too";
	for (const auto parts : {std::span<const u32>(CARD_TEXTS), std::span<const u32>(CARD_PIECES)})
	{
		for (const u32 part : parts)
			EXPECT_EQ(WordAt(memory, part + 4), WordAt(good.Bytes(), part + 4) | 0x1000) << std::hex << part;
	}
	EXPECT_TRUE(display.Update(GAME, memory, 0, false));
	EXPECT_EQ(memory, good.Bytes());
}

TEST(GamePanels, BatmanBeginsHasItsBarsWhileTheGameShowsThem)
{
	for (const auto& [object, value, share] : {std::tuple{FEAR, u32(BEGINS_FEAR), 250}, {WEAKNESS, u32(BEGINS_WEAKNESS), 750}})
	{
		GuestMemory mem = Playing();
		mem.Put<u32>(object + 4, 0x20);
		EXPECT_EQ(Value(mem, value), share);
		for (const u32 flag : {1u, 2u, 4u, 8u, 16u})
		{
			mem.Put(object + 4, flag);
			EXPECT_EQ(Value(mem, value), -1) << flag;
		}
	}
	for (s32 i = 0; i < 3; i++)
	{
		GuestMemory mem = Playing();
		mem.Put(FEAR + 0x1a0, (15.5f + i * 16) / 64);
		EXPECT_EQ(Value(mem, BEGINS_FEAR_COLOUR), i);
	}
}

TEST(GamePanels, BatmanBeginsHasAPageOnlyInPlay)
{
	const GuestMemory mem = Playing();
	ExpectRejected<u32>(mem, GAME, SCREEN + 4, 0x20, "the pause menu");
	ExpectRejected<u32>(mem, GAME, CORNER + 4, 0x1002, "a menu, a film, or it loads");
	ExpectRejected<u32>(mem, GAME, CORNER + 4, 0x1008, "a scene");
	ExpectRejected<u32>(mem, GAME, 0x408504, 0, "no level");
	ExpectRejected<u32>(mem, GAME, 0x4af660 + 0x14c, 0, "nobody is there");
	for (const u32 object : OBJECTS)
		ExpectRejected<u32>(mem, GAME, object + 0x64, 0, "no display");
	for (const u32 object : {FOE, NAME_TEXT, HEART_TEXT, WEAPON_PIECE})
		ExpectRejected<u32>(mem, GAME, object + 0x64, 0, "no card");
}

TEST(GamePanels, BatmanBeginsTakesItsDisplayOff)
{
	constexpr std::pair<Item, u32> PARTS[] = {
		{Item::Health, EMBLEM}, {Item::HeroPoints, REPUTATION}, {Item::Camouflage, FEAR}, {Item::Rage, WEAKNESS}};
	const GuestMemory good = Playing();
	ExpectTheReaderDoesNotNotice(GAME, good.Bytes());
	for (const auto& [item, object] : PARTS)
	{
		std::vector<u8> memory = good.Bytes();
		OwnDisplay display;
		EXPECT_TRUE(display.Update(GAME, memory, Bit(item), false));
		for (const u32 one : OBJECTS)
			EXPECT_EQ(WordAt(memory, one + 4), WordAt(good.Bytes(), one + 4) | (one == object ? 0x1000 : 0)) << std::hex << one;
		// The game goes on to show and hide the part by its own flags.
		memory[object + 4] ^= 0x11;
		display.Update(GAME, memory, Bit(item), false);
		EXPECT_EQ(WordAt(memory, object + 4), (WordAt(good.Bytes(), object + 4) ^ 0x11) | 0x1000);
		// A state saved then has it back after it is loaded.
		OwnDisplay later = AfterLoading();
		EXPECT_TRUE(later.Update(GAME, memory, 0, false));
		EXPECT_EQ(WordAt(memory, object + 4), WordAt(good.Bytes(), object + 4) ^ 0x11);
	}
	std::vector<u8> other = good.Bytes();
	other[FOE + 0x64] ^= 4;
	const std::vector<u8> before = other;
	OwnDisplay fresh;
	EXPECT_FALSE(fresh.Update(GAME, other, ~0u, false));
	EXPECT_EQ(other, before) << "another program";
	other[EMBLEM + 5] |= 0x10;
	const std::vector<u8> loaded = other;
	OwnDisplay later = AfterLoading();
	EXPECT_FALSE(later.Update(GAME, other, 0, false)) << "the bit is not from here";
	EXPECT_EQ(other, loaded);
}

// ---- The pictures ----

namespace
{
	struct Listed
	{
		const char* name;
		int width, height, depth;
		u32 entry, crc;
	};
	constexpr Listed PICTURES[] = {{"emblem", 128, 64, 8, 0x4961e4, 0xf1368c5b}, {"glow", 128, 64, 4, 0x496ff4, 0x98a2e38b},
		{"segments", 128, 128, 8, 0x496784, 0xa65df16c}, {"card", 128, 128, 8, 0x496964, 0xf18f2a49}, {"bars", 128, 64, 8, 0x4970e4, 0xc7136a95},
		{"weapon1", 32, 32, 4, 0x4850b4, 0xf215d808}, {"weapon2", 32, 32, 4, 0x4851a4, 0x1e307c01}, {"weapon3", 32, 32, 4, 0x485384, 0x7ba94dec},
		{"weapon4", 32, 32, 4, 0x485474, 0x2e018760}, {"weapon5", 32, 32, 4, 0x485b04, 0xa98d8bd4}, {"weapon6", 32, 32, 4, 0x485bf4, 0x8782af3c}};
	constexpr u32 FILES = 0x1e00000, FILE_SIZE = 0x6000, PIXELS = 0x340;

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

TEST(GamePanelArt, FindsThePicturesOfBatmanBegins)
{
	GuestMemory good = Playing();
	for (size_t i = 0; i < std::size(PICTURES); i++)
	{
		const Listed& listed = PICTURES[i];
		const u32 file = FILES + i * FILE_SIZE, size = listed.width * listed.height * listed.depth / 8;
		good.Put(listed.entry, file);
		good.Put<u16>(file, listed.width);
		good.Put<u16>(file + 2, listed.height);
		good.Put<u32>(file + 0x30, PIXELS - 0x30);
		good.Put<u32>(file + 0x2c, PIXELS + size - 0x2c);
		// The pixels and then the colours, all of one shade but for what makes the checksum right.
		std::vector<u8> bytes(size + (4 << listed.depth), 0x80);
		ForceChecksum(bytes, listed.crc);
		std::ranges::copy(bytes, good.Bytes().begin() + file + PIXELS);
	}
	const std::map<std::string, Picture> pictures = PicturesIn(good);
	EXPECT_EQ(pictures.size(), std::size(PICTURES));
	for (size_t i = 0; i < std::size(PICTURES); i++)
	{
		const Listed& listed = PICTURES[i];
		SCOPED_TRACE(listed.name);
		ASSERT_TRUE(pictures.contains(listed.name));
		EXPECT_EQ(pictures.at(listed.name).pixels.size(), size_t(listed.width * listed.height));
		EXPECT_EQ(pictures.at(listed.name).pixels[0], 0xff808080u);
		const u32 file = FILES + i * FILE_SIZE;
		for (const u32 at : {listed.entry + 3, file, file + 2, file + PIXELS + 9})
		{
			GuestMemory mem = good;
			mem.Bytes()[at] ^= 0x40;
			EXPECT_FALSE(PicturesIn(mem).contains(listed.name)) << std::hex << at;
		}
	}
}
