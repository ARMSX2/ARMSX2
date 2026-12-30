// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Downhill Domination: the reader, what comes off its screen, and its digits.

#include "panels/DownhillDomination/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <algorithm>
#include <map>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::DownhillDomination;
	constexpr u32 RIDER = 0x2af2c0, SIZE = 0x7bd0, COUNT = 0x2ff468, DISPLAY = 0x3b23c0;
	constexpr u32 METER = 0x79b380, ATTACK = 0x79aa80, COURSE = 0x79ae80;
	constexpr u32 METER_MODEL = 0xa03f90, ATTACK_MODEL = 0xa167a0, COURSE_MODEL = 0xa12780;
	constexpr u32 LETTERS = 0x900000, DIGITS = 0x910000;
	constexpr u32 NAMES[] = {0x29ca48, 0x29ca50, 0x29ca58, 0x29ca60, 0x29ca68, 0x29ca70};

	/// Third of ten riders, 1:23 after the start.
	GuestMemory Playing(Game game = GAME)
	{
		GuestMemory mem;
		const bool europe = game == Game::DownhillDominationEurope;
		const u32 rider = europe ? 0x2d94c0 : RIDER, display = europe ? 0x3dc640 : DISPLAY;
		mem.Put<u32>(europe ? 0x4dcb28 : 0x4b2828, 1);
		mem.Put<u32>(europe ? 0x329668 : COUNT, 10);
		mem.Put<u32>(europe ? 0x2c7610 : 0x29d770, 1500);
		mem.Put(display + 0x1164, rider);
		constexpr u32 GROUPS[][4] = {{0x1168, METER, METER_MODEL, 0x7d040001}, {0x1170, ATTACK, ATTACK_MODEL, 0x7d440001},
			{0x1178, COURSE, COURSE_MODEL, 0x7eb80001}};
		for (const auto& [at, object, model, word] : GROUPS)
		{
			mem.Put(display + at, object);
			mem.Put(object, model);
			mem.Put<u8>(object + 4, 1);
			mem.Put(model, word);
		}
		for (u32 i = 0; i < 10; i++)
		{
			mem.Put<u32>(rider + i * SIZE + 0x7a5c, i ? 3 : 1);
			mem.Put<u32>(rider + i * SIZE + 0x797c, i);
			mem.Put(rider + i * SIZE + 0x7a40, 0.25f + i * 0.05f);
		}
		mem.Put<u32>(rider + 0x798c, 3);
		mem.Put(rider + 0x4180, 30.0f);
		mem.Put(rider + 0x4184, -40.0f);
		mem.Put(rider + 0x4188, 120.0f);
		mem.Put(rider + 0x661c, 1234.9f);
		mem.Put(rider + 0x663c, 750.0f);
		mem.Put(rider + (europe ? 0x2e9c : 0x2e98), 80.0f);
		mem.Put(rider + (europe ? 0x2ea0 : 0x2e9c), 100.0f);
		mem.Put<u32>(rider + 0x6390, 4);
		mem.Put<u32>(rider + 0x7adc, 3);
		if (europe)
		{
			mem.Put<u32>(0x17baf0, 0x1064004d);
			mem.Put<u32>(display + 0x1290, 5);
			mem.Put<u32>(display + 0x1344, 0x05000505);
			mem.Put<u8>(display + 0x1348, 6);
			mem.Put<u32>(display + 0x134a, 0x00010203);
			mem.Put<u32>(display + 0x134f, 0x00010204);
			mem.Put<u32>(0x4e7a2c, 3);
			mem.Put<u32>(0x2c7e30, 2);
			mem.Put<u32>(0x41ee90 + 8, 0x278c10);
			mem.Put<u32>(0x278c10 + 0x133 * 4, 0x900000);
			std::memcpy(&mem.Bytes()[0x900000], "Test", 5);
			return mem;
		}
		mem.Put<u32>(0x43eec8, 83 * 60 + 59);
		constexpr const char* WORDS[] = {"Punch", "Kick", "Check", "Stick", "%s%d", "Bottle"};
		for (u32 i = 0; i < std::size(NAMES); i++)
			std::memcpy(&mem.Bytes()[NAMES[i]], WORDS[i], std::strlen(WORDS[i]));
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
} // namespace

class DownhillDomination : public testing::TestWithParam<Game>
{
};

INSTANTIATE_TEST_SUITE_P(Discs, DownhillDomination, testing::Values(GAME, Game::DownhillDominationEurope));

TEST_P(DownhillDomination, ReadsTheRace)
{
	const Game game = GetParam();
	const GuestMemory mem = Playing(game);
	const Frame f = mem.Read(game);
	ExpectTheReaderDoesNotNotice(game, mem.Bytes());
	ExpectRejected<u8>(mem, game, METER + 4, 0, "no computer");
	ExpectInvalid(mem, game == GAME ? Game::DownhillDominationEurope : GAME, "different program");
	ASSERT_EQ(f[Valid], 1);
	const s32 expected[] = {55, 83, 1234, 800, 500, 4, 3, 3, 10, 250, 300, 350, 400, 450, 500, 550, 600, 650, 700};
	for (u32 i = 0; i < std::size(expected); i++)
		EXPECT_EQ(f[Points + i], expected[i]) << i;
}

TEST(GamePanels, DownhillDominationEuropeFollowsTheDigitsAndTheLanguage)
{
	constexpr Game game = Game::DownhillDominationEurope;
	EXPECT_EQ(Identify("SLES-52202", 0x73671EFD), game);
	EXPECT_EQ(Identify("SLES-52202", 0x5AE01D98), Game::None);
	EXPECT_EQ(Identify("SCUS-97177", 0x73671EFD), Game::None);
	GuestMemory mem = Playing(game);
	const Frame f = mem.Read(game);
	EXPECT_EQ(f[Scene], 3);
	EXPECT_STREQ(reinterpret_cast<const char*>(&f[Points + DOWNHILL_NAME]), "Test");
	mem.Put<u32>(0x3dc640 + 0x1290, 0);
	EXPECT_EQ(mem.Read(game)[Points + DOWNHILL_SPEED], 65);
	EXPECT_EQ(mem.Read(game)[Points + DOWNHILL_SECONDS], 84);
	mem.Put<u32>(0x41ee90, 0x278c10);
	mem.Put<u32>(0x2c7e30, 5);
	mem.Put<u32>(0x41ee90 + 20, 0x800000);
	EXPECT_EQ(mem.Read(game)[Points + DOWNHILL_NAME], f[Points + DOWNHILL_NAME]);
	mem.Put<u32>(0x278c10 + 0x133 * 4, 0);
	mem.Put<u32>(0, 0x61616161);
	EXPECT_EQ(mem.Read(game)[Points + DOWNHILL_NAME], 0);
	mem.Put<u32>(0x278c10 + 0x133 * 4, 0x900000);
	mem.Put<u32>(0x4dc9ac, 14);
	EXPECT_EQ(mem.Read(game)[Points + DOWNHILL_NAME], 0);
	EXPECT_EQ(mem.Read(game)[Points + DOWNHILL_WEAPON], -1);
}

TEST(GamePanels, DownhillDominationEuropeHidesOnlyTheWeaponAndItsLabel)
{
	constexpr Game game = Game::DownhillDominationEurope;
	GuestMemory mem = Playing(game);
	auto expected = mem.Bytes();
	OwnDisplay display;
	ASSERT_TRUE(display.Update(game, mem.Bytes(), Bit(Item::Weapon), false));
	expected[ATTACK_MODEL] |= 8;
	expected[0x17baf2] = 0;
	EXPECT_EQ(mem.Bytes(), expected);
	EXPECT_TRUE(AfterLoading().Update(game, mem.Bytes(), 0, false));
	const GuestMemory original = Playing(game);
	EXPECT_EQ(mem.Bytes(), original.Bytes());
	mem.Put<u32>(0x17baf0, 0);
	EXPECT_FALSE(display.Update(game, mem.Bytes(), ~0u, false));
}

TEST(GamePanels, DownhillDominationKeepsToWhatItsDigitsShow)
{
	EXPECT_EQ(With(RIDER + 0x4180, 5000.0f, DOWNHILL_SPEED), 99);
	EXPECT_EQ(With(RIDER + 0x4180, NOT_A_NUMBER, DOWNHILL_SPEED), 0);
	EXPECT_EQ(With<u32>(RIDER + 0x4098, 4, DOWNHILL_SPEED), 0) << "he stands";
	EXPECT_EQ(With<u32>(RIDER + 0x4098, 0xb, DOWNHILL_SPEED), 55);
	EXPECT_EQ(With(RIDER + 0x661c, 1e9f, DOWNHILL_SCORE), 999999);
	EXPECT_EQ(With(RIDER + 0x661c, -5.0f, DOWNHILL_SCORE), 0);
	EXPECT_EQ(With(RIDER + 0x661c, NOT_A_NUMBER, DOWNHILL_SCORE), 0);
	EXPECT_EQ(With(RIDER + 0x663c, 1900.0f, DOWNHILL_BOOST), 1000);
	EXPECT_EQ(With(RIDER + 0x2e98, -1.0f, DOWNHILL_HEALTH), 0);
	EXPECT_EQ(With(RIDER + 0x2e9c, 0.0f, DOWNHILL_HEALTH), 0);
	EXPECT_EQ(With<u32>(RIDER + 0x7adc, 0xffffffff, DOWNHILL_BOTTLES), 0);
	EXPECT_EQ(With<u32>(RIDER + 0x7adc, 100, DOWNHILL_BOTTLES), 99);
	EXPECT_EQ(With<u32>(0x43eec8, 60 * 3601, DOWNHILL_SECONDS), 1);
	GuestMemory slow = Playing();
	for (u32 i = 0; i < 3; i++)
		slow.Put(RIDER + 0x4180 + i * 4, 1.0f);
	EXPECT_EQ(Value(slow, DOWNHILL_SPEED), 0);
}

TEST(GamePanels, DownhillDominationShowsWhatTheKindOfRaceHas)
{
	constexpr u32 RACE = 0x4b26ac;
	GuestMemory mem = Playing();
	for (const auto& [at, points] : {std::pair(0x7ac8, 100.5f), std::pair(0x7acc, 20.5f), std::pair(0x7ad0, 3.0f), std::pair(0x7ad4, 1000.0f), std::pair(0x7ad8, 0.5f)})
		mem.Put(RIDER + at, points);
	for (const auto& [race, weapon, score] : {std::tuple(0, 4, 1234), std::tuple(12, 4, 1234), std::tuple(14, -1, 1234), std::tuple(15, 4, 1124)})
	{
		mem.Put(RACE, race);
		EXPECT_EQ(Value(mem, DOWNHILL_WEAPON), weapon) << race;
		EXPECT_EQ(Value(mem, DOWNHILL_SCORE), score) << race;
	}
}

TEST(GamePanels, DownhillDominationStopsHisClockAtTheFinish)
{
	GuestMemory mem = Playing();
	mem.Put<u32>(RIDER + 0x797c, 2);
	mem.Put<u32>(0x43eedc + 8, 61 * 60);
	EXPECT_EQ(Value(mem, DOWNHILL_SECONDS), 83);
	mem.Put<u8>(RIDER + 0x7a68, 1);
	EXPECT_EQ(Value(mem, DOWNHILL_SECONDS), 61);
}

TEST(GamePanels, DownhillDominationHasNoMarkForAPlaceThatNobodyHas)
{
	EXPECT_EQ(With<u32>(RIDER + 4 * SIZE + 0x7a5c, 0, DOWNHILL_DESCENTS + 4), -1);
	GuestMemory alone = Playing();
	alone.Put<u32>(COUNT, 1);
	alone.Put<u32>(RIDER + 0x798c, 1);
	EXPECT_EQ(Value(alone, DOWNHILL_RIDERS), 1);
	EXPECT_EQ(Value(alone, DOWNHILL_DESCENTS + 1), 0) << "nobody else is read";
}

TEST(GamePanels, DownhillDominationHasAPageOnlyInARaceOfOnePlayer)
{
	GuestMemory mem = Playing();
	mem.Put<u8>(4, 1);
	ExpectRejected<u32>(mem, GAME, 0x4b2828, 2, "two players");
	ExpectRejected<u32>(mem, GAME, DISPLAY + 0x1164, 0, "nobody rides");
	ExpectRejected<u32>(mem, GAME, DISPLAY + 0x1168, 0, "no display");
	ExpectRejected<u8>(mem, GAME, METER + 4, 0, "the display is away, as in the pause menu");
	ExpectRejected<u8>(mem, GAME, ATTACK + 4, 0, "no weapon on the screen");
	ExpectRejected<u8>(mem, GAME, COURSE + 4, 0, "no course on the screen");
	ExpectRejected<u32>(mem, GAME, COUNT, 0, "no riders");
	ExpectRejected<u32>(mem, GAME, COUNT, 11, "too many riders");
	ExpectRejected<u32>(mem, GAME, RIDER + 0x798c, 0, "no place");
	ExpectRejected<u32>(mem, GAME, RIDER + 0x798c, 11, "a place after the last");
	ExpectRejected<u32>(mem, GAME, RIDER + 0x6390, 5, "no such weapon");
}

TEST(GamePanels, DownhillDominationTakesItsDisplayOff)
{
	const GuestMemory good = Playing();
	ExpectTheReaderDoesNotNotice(GAME, good.Bytes());
	const auto word = [](const std::vector<u8>& bytes, u32 at) {
		u32 value;
		std::memcpy(&value, &bytes[at], 4);
		return value;
	};
	const struct
	{
		u32 items, model;
	} GROUPS[] = {{Bit(Item::Speed) | Bit(Item::Clock) | Bit(Item::Score) | Bit(Item::Health) | Bit(Item::Energy), METER_MODEL},
		{Bit(Item::Weapon), ATTACK_MODEL}, {Bit(Item::Map) | Bit(Item::Rank), COURSE_MODEL}};
	for (const auto& taken : GROUPS)
	{
		std::vector<u8> memory = good.Bytes();
		OwnDisplay display;
		EXPECT_TRUE(display.Update(GAME, memory, taken.items, false));
		for (const auto& group : GROUPS)
			EXPECT_EQ(word(memory, group.model), word(good.Bytes(), group.model) | (group.model == taken.model ? 8 : 0));
		for (const u32 name : NAMES)
			EXPECT_EQ(word(memory, name), taken.model == ATTACK_MODEL ? 0 : word(good.Bytes(), name));
		// A state saved then has them back after it is loaded.
		OwnDisplay later = AfterLoading();
		EXPECT_TRUE(later.Update(GAME, memory, 0, false));
		EXPECT_EQ(memory, good.Bytes());
	}
	for (const Item part : {Item::Speed, Item::Clock, Item::Score, Item::Health, Item::Energy, Item::Map, Item::Rank})
	{
		std::vector<u8> memory = good.Bytes();
		OwnDisplay display;
		EXPECT_FALSE(display.Update(GAME, memory, Bit(part), false)) << "the page has only a part of the group";
		EXPECT_EQ(memory, good.Bytes());
		EXPECT_TRUE(display.Update(GAME, memory, ~Bit(part), false));
		const u32 kept = part == Item::Map || part == Item::Rank ? COURSE_MODEL : METER_MODEL;
		EXPECT_EQ(word(memory, kept), word(good.Bytes(), kept)) << "the page has all but a part of the group";
	}
	for (const u32 other : {METER_MODEL, ATTACK_MODEL, COURSE_MODEL, NAMES[0], NAMES[5]})
	{
		std::vector<u8> memory = good.Bytes();
		memory[other + 2] ^= 0x55;
		const std::vector<u8> before = memory;
		OwnDisplay display;
		EXPECT_FALSE(display.Update(GAME, memory, ~0u, false)) << std::hex << other;
		EXPECT_EQ(memory, before);
	}
	ExpectItemsComeBackWithout(GAME, good.Bytes(), DISPLAY + 0x1168, 0);
}

// ---- The digits and the letters ----

namespace
{
	/// Pixels in the way the game sends them, and what the GS then reads.
	struct Sheet
	{
		std::vector<u8> sent;
		int side;
		GSLocalMemory mem;

		Sheet(int side, u32 checksum)
			: sent(side * side / 2)
			, side(side)
		{
			for (size_t i = 0; i < sent.size(); i++)
				sent[i] = (i * 73 + i / 97 * 31 >> 3 & 3) | (i * 41 + i / 61 * 17 >> 2 & 3) << 4;
			ForceChecksum(sent, checksum);
			const int width = side / 2, buffer = std::max(1, width / 64);
			for (int i = 0; i < int(sent.size() / 4); i++)
			{
				u32 pixel;
				std::memcpy(&pixel, &sent[i * 4], 4);
				mem.WritePixel32(i % width, i / width, pixel, 0, buffer);
			}
		}

		/// From the upper edge down, while the game has them from the lower one up.
		u32 At(int x, int y) { return mem.ReadPixel4(x, side - 1 - y, 0, std::max(1, side / 64)); }
	};

	void PutSheets(GuestMemory& mem, const Sheet& letters, const Sheet& digits)
	{
		mem.Put(0x621320 + 16 * 16, LETTERS);
		mem.Put(0x621320 + 17 * 16, DIGITS);
		std::ranges::copy(letters.sent, mem.Bytes().begin() + LETTERS + 0x80);
		std::ranges::copy(digits.sent, mem.Bytes().begin() + DIGITS + 0x80);
	}

	std::map<std::string, Picture> PicturesIn(const GuestMemory& mem, Game game = GAME)
	{
		GuestMemory copy = mem;
		std::vector<Snapshot> shots = TexturesInMemory(game, ~0u);
		CaptureMain(shots, copy.Bytes());
		Collector out;
		PublishTextures(shots, out.Sink());
		std::map<std::string, Picture> pictures;
		for (const Picture& picture : out.pictures)
			pictures[picture.name] = picture;
		return pictures;
	}
} // namespace

TEST(GamePanelArt, FindsTheDigitsOfDownhillDomination)
{
	const auto letters = std::make_unique<Sheet>(64, 0xf3a819a3), digits = std::make_unique<Sheet>(128, 0xad81983d);
	GuestMemory good = Playing();
	PutSheets(good, *letters, *digits);
	const std::map<std::string, Picture> pictures = PicturesIn(good);
	ASSERT_EQ(pictures.size(), 13u);
	const struct
	{
		const char* name;
		int x, y, width, height;
	} SIGNS[] = {{"d0", 85, 49, 24, 42}, {"d1", 2, 3, 7, 42}, {"d2", 12, 3, 24, 42}, {"d3", 38, 3, 23, 42}, {"d4", 63, 3, 24, 42},
		{"d5", 90, 3, 24, 42}, {"d6", 56, 49, 24, 42}, {"d7", 2, 49, 24, 42}, {"d8", 29, 49, 24, 42}, {"d9", 56, 49, 24, 42},
		{"colon", 115, 59, 5, 18}, {"mph", 2, 2, 61, 19}, {"pts", 3, 43, 50, 19}};
	for (const auto& sign : SIGNS)
	{
		SCOPED_TRACE(sign.name);
		ASSERT_TRUE(pictures.contains(sign.name));
		const Picture& picture = pictures.at(sign.name);
		ASSERT_EQ(picture.pixels.size(), size_t(sign.width * sign.height * 25));
		const bool letter = sign.height == 19, six = !std::strcmp(sign.name, "d6");
		int wrong = 0, inked = 0;
		for (int y = 0; y < sign.height; y++)
		{
			for (int x = 0; x < sign.width; x++)
			{
				// The 6 is a 9 turned around.
				const int from_x = sign.x + (six ? sign.width - 1 - x : x), from_y = sign.y + (six ? sign.height - 1 - y : y);
				const bool ink = (letter ? *letters : *digits).At(from_x, from_y) == (letter ? 1u : 2u);
				inked += ink;
				wrong += picture.pixels[(y * 5 + 2) * sign.width * 5 + x * 5 + 2] != (ink ? 0xffffffff : 0x00ffffff);
			}
		}
		EXPECT_EQ(wrong, 0);
		EXPECT_GT(inked, 5);
		EXPECT_TRUE(std::ranges::any_of(picture.pixels, [](u32 pixel) { return pixel >> 24 > 0 && pixel >> 24 < 255; })) << "smooth edges";
	}
	for (const u32 at : {0x621320u + 16 * 16, 0x621320u + 17 * 16})
	{
		for (const u32 pointer : {0u, 0x900008u, 0x1fffff0u, 0xffffffc0u})
		{
			GuestMemory mem = good;
			mem.Put(at, pointer);
			EXPECT_TRUE(PicturesIn(mem).empty()) << std::hex << pointer;
		}
	}
	for (const u32 at : {LETTERS, DIGITS})
	{
		GuestMemory mem = good;
		mem.Bytes()[at + 0x80 + 100] ^= 1;
		EXPECT_TRUE(PicturesIn(mem).empty()) << "another picture";
	}
}

TEST(GamePanelArt, DownhillDominationEuropeTakesTheUnitFromTheRightSheet)
{
	constexpr Game game = Game::DownhillDominationEurope;
	auto digits = std::make_unique<Sheet>(128, 0xad81983d);
	GuestMemory mem = Playing(game);
	mem.Put(0x64f8a0 + 19 * 16, DIGITS);
	std::ranges::copy(digits->sent, mem.Bytes().begin() + DIGITS + 0x80);
	for (const auto& [language, row, checksum] : {std::tuple{1, 16, 0xf3a819a3u}, std::tuple{3, 17, 0x94afd241u}, std::tuple{5, 18, 0x06439254u}})
	{
		auto letters = std::make_unique<Sheet>(64, checksum);
		mem.Put(0x4e7a2c, language);
		mem.Put(0x64f8a0 + row * 16, LETTERS);
		std::ranges::copy(letters->sent, mem.Bytes().begin() + LETTERS + 0x80);
		EXPECT_EQ(PicturesIn(mem, game).size(), 13u);
		mem.Bytes()[LETTERS + 0x80] ^= 1;
		EXPECT_TRUE(PicturesIn(mem, game).empty());
		mem.Put<u32>(0x64f8a0 + row * 16, 0);
	}
}
