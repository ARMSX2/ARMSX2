// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// What the panels of three games share that are made with one engine: its loaded files, its texts, its pictures and its fonts.

#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"
#include "SnowblindTestSupport.h"

using namespace GamePanelTest;
using namespace GamePanels::Snowblind;

namespace
{
	constexpr Engine POINTERS{0x00300000, 0x00308000, Listing::Pointers, 0x00310000, 16};
	constexpr Engine NAMES{0x00300000, 0x00308000, Listing::Names, 0x00310000, 16};

	Memory Of(const GuestMemory& m) { return Memory{m.Bytes()}; }

	/// The bytes of a picture that the game sends as one of 32 bits.
	std::vector<u8> SentPixels(int width, int height, int depth)
	{
		const auto mem = std::make_unique<GSLocalMemory>();
		for (int y = 0; y < height; y++)
		{
			for (int x = 0; x < width; x++)
			{
				if (depth == 4)
					mem->WritePixel4(x, y, IndexAt(x, y, 4), 0, width / 64);
				else
					mem->WritePixel8(x, y, IndexAt(x, y, 8), 0, width / 64);
			}
		}
		std::vector<u8> bytes;
		for (int i = 0; i < width * height * depth / 32; i++)
		{
			const u32 value = mem->ReadPixel32(i % (width / 2), i / (width / 2), 0, width / 128);
			const u8* p = reinterpret_cast<const u8*>(&value);
			bytes.insert(bytes.end(), p, p + 4);
		}
		return bytes;
	}

	/// The picture at an address, by the way over the copy.
	Image Take(const GuestMemory& m, u32 at)
	{
		Buffer data;
		CopyPicture(Of(m), at, data);
		Bytes left = data;
		Image image = TakePicture(left);
		EXPECT_TRUE(left.empty());
		return image;
	}
} // namespace

TEST(Snowblind, FindsPartsOfFilesByTheirNames)
{
	for (const Engine& engine : {POINTERS, NAMES})
	{
		SnowblindMemory m(engine);
		m.File("first.lmp", {{"b.tex", 0x500000}});
		std::map<std::string, u32> parts;
		for (int i = 0; i < 40; i++)
			parts["part" + std::to_string(i) + ".tex"] = 0x600000 + i * 16;
		const u32 entry = m.File("hud.lmp", parts);
		for (const auto& [name, at] : parts)
			EXPECT_EQ(Find(Of(m), engine, "hud.lmp", name), at) << name;
		EXPECT_EQ(Find(Of(m), engine, "first.lmp", "b.tex"), 0x500000u);
		for (const char* none : {"part", "part0.te", "part41.tex", "a.tex", "z.tex", ""})
			EXPECT_EQ(Find(Of(m), engine, "hud.lmp", none), 0u) << none;
		EXPECT_EQ(Find(Of(m), engine, "hud.lm", "part0.tex"), 0u);
		EXPECT_EQ(Find(Of(m), engine, "other.lmp", "part0.tex"), 0u);

		// Wild numbers of files and of parts, and a wild address of a file.
		GuestMemory wild = m;
		wild.Put<u32>(engine.file_count, 0xffffffff);
		EXPECT_EQ(Find(Of(wild), engine, "hud.lmp", "part7.tex"), 0x600070u);
		// Far behind there is something like a file.
		const u32 size = engine.listing == Listing::Names ? 0x40 : 0x28;
		std::memcpy(&wild.Bytes()[engine.files + 300 * size], &m.Bytes()[entry], size);
		wild.Put<char>(engine.files + 300 * size, 'm');
		EXPECT_EQ(Find(Of(wild), engine, "mud.lmp", "part7.tex"), 0u);
		const u32 start = entry + (engine.listing == Listing::Names ? 0x30 : 0x10);
		for (const u32 at : {0u, 3u, 0x1fffffcu, 0x2000000u, 0xffffffffu})
		{
			wild.Put<u32>(start, at);
			EXPECT_EQ(Find(Of(wild), engine, "hud.lmp", "part7.tex"), 0u);
		}
	}
	SnowblindMemory m(POINTERS);
	const u32 entry = m.File("one.lmp", {{"a", 0x500000}});
	EXPECT_EQ(Find(Of(m), POINTERS, "one.lmp", "a"), 0x500000u);
	m.Put<u32>(entry + 0x14, 1);
	EXPECT_EQ(Find(Of(m), POINTERS, "one.lmp", "a"), 0u) << "a file that is one thing";
}

TEST(Snowblind, FindsTextsByTheSumOfTheirNames)
{
	SnowblindMemory m(POINTERS);
	// More than half of the places are taken, so some are not at the first one.
	for (int i = 0; i < 12; i++)
		m.Say("name" + std::to_string(i), u"Text " + std::u16string(1, u'A' + i));
	for (int i = 0; i < 12; i++)
		EXPECT_EQ(Text(Of(m), POINTERS, "name" + std::to_string(i)), std::string("Text ") + static_cast<char>('A' + i));
	EXPECT_EQ(Text(Of(m), POINTERS, "name12"), "");
	EXPECT_EQ(Text(Of(m), POINTERS, "name"), "");
	EXPECT_EQ(Text(Of(m), POINTERS, ""), "");
	m.Say("caf\xe9", u"\u201cCaf\u00e9\u201d \u2019 \u4e00\uf834\uf84f\uf800\uc02d\uc045\uc001\uf860");
	EXPECT_EQ(Text(Of(m), POINTERS, "caf\xe9"), "\"Caf\xe9\" '  To Me! ");
	m.Say("long", std::u16string(5000, u'x'));
	EXPECT_EQ(Text(Of(m), POINTERS, "long").size(), 1000u);
	// All places are taken now, and none of them has it.
	m.Say("one", u"1");
	m.Say("two", u"2");
	EXPECT_EQ(Text(Of(m), POINTERS, "three"), "");
}

TEST(Snowblind, FindsTheTextOfAnAreaUnderAShorterName)
{
	SnowblindMemory m(POINTERS);
	m.Say("tower", u"The Tower");
	m.Say("tower2", u"The Second Tower");
	m.Say("ca", u"The Cave");
	m.Say("h", u"No area");
	EXPECT_EQ(AreaText(Of(m), POINTERS, "tower"), "The Tower");
	EXPECT_EQ(AreaText(Of(m), POINTERS, "tower1"), "The Tower");
	EXPECT_EQ(AreaText(Of(m), POINTERS, "tower2"), "The Second Tower");
	EXPECT_EQ(AreaText(Of(m), POINTERS, "tower2_3"), "The Second Tower");
	EXPECT_EQ(AreaText(Of(m), POINTERS, "cave"), "The Cave");
	EXPECT_EQ(AreaText(Of(m), POINTERS, "hall"), "");
	EXPECT_EQ(AreaText(Of(m), POINTERS, "h"), "");
	EXPECT_EQ(AreaText(Of(m), POINTERS, ""), "");
}

TEST(Snowblind, TakesPicturesOutOfTheirListOfTransfers)
{
	SnowblindMemory m(POINTERS);
	const Image small = Take(m, m.Picture(21, 9, 4));
	ASSERT_EQ(small.width, 21);
	ASSERT_EQ(small.height, 9);
	for (int y = 0; y < 9; y++)
	{
		for (int x = 0; x < 21; x++)
			ASSERT_EQ(small.pixels[y * 21 + x], ArgbColour(IndexAt(x, y, 4))) << x << "," << y;
	}

	// With an odd width every second row begins in the middle of a byte.
	std::vector<u8> odd((21 * 9 + 1) / 2);
	for (int i = 0; i < 21 * 9; i++)
		odd[i / 2] |= IndexAt(i % 21, i / 21, 4) << i % 2 * 4;
	const Image narrow = Take(m, m.Picture(21, 9, 4, false, odd, 21, 9));
	ASSERT_EQ(narrow.width, 21);
	EXPECT_EQ(narrow.pixels, small.pixels);

	// Sent as a picture of 32 bits, in whole pages, and in two parts because it is large.
	for (const int depth : {4, 8})
	{
		const std::vector<u8> pixels = SentPixels(256, depth == 4 ? 256 : 128, depth);
		const int height = depth == 4 ? 200 : 100;
		const u32 at = m.Picture(200, height, depth, true, pixels, 128, 64);
		const u32 split = m.Picture(200, height, depth, true, pixels, 128, 64, 4096);
		for (const Image& image : {Take(m, at), Take(m, split)})
		{
			ASSERT_EQ(image.width, 200);
			ASSERT_EQ(image.height, height);
			for (int y = 0; y < height; y++)
			{
				for (int x = 0; x < 200; x++)
					ASSERT_EQ(image.pixels[y * 200 + x], ArgbColour(IndexAt(x, y, depth))) << depth << ": " << x << "," << y;
			}
		}
	}
}

TEST(Snowblind, TakesNothingOutOfAWildList)
{
	SnowblindMemory good(POINTERS);
	const u32 picture = good.Picture(16, 16, 8), list = picture + 0x80, second = list + 16 + 64 + 16 + 1024;
	ASSERT_EQ(Take(good, picture).width, 16);
	EXPECT_EQ(Take(good, 0).width, 0);
	const auto expect_none = [&](u32 address, auto value, const char* why) {
		GuestMemory m = good;
		m.Put(address, value);
		EXPECT_EQ(Take(m, picture).width, 0) << why;
	};
	for (const u32 at : {0u, 1u, 0x1fffff0u, 0x1ffffffu, 0x2000000u, 0xffffffffu})
		expect_none(picture + 0x10, at, "the list is nowhere");
	expect_none(picture, u16(0), "no width");
	expect_none(picture + 2, u16(0), "no height");
	expect_none(picture, u16(17), "wider than what was sent");
	expect_none(list, u64(0x8000 | 0x7fff), "a long list of registers");
	expect_none(list + 16 + 32, u64(8) << 32 | 8, "a palette of 64 colours");
	expect_none(list + 80, u64(2) << 58 | 0x8000 | 63, "half a palette");
	expect_none(list + 80, u64(3) << 58 | 0x8000 | 64, "no such transfer");
	expect_none(second + 16, u64(1) << 48 | u64(0x14) << 56, "another depth than the palette's");
	expect_none(second + 80, u64(2) << 58 | 0x8000 | 15, "not all of the pixels");

	// All there, and wider or higher than a picture can be.
	EXPECT_EQ(Take(good, good.Picture(2048, 8, 8)).width, 2048);
	EXPECT_EQ(Take(good, good.Picture(2056, 8, 8)).width, 0);
	EXPECT_EQ(Take(good, good.Picture(8, 2048, 8)).height, 2048);
	EXPECT_EQ(Take(good, good.Picture(8, 2056, 8)).width, 0);

	// A palette of 16 colours less, with the pixels right behind it.
	GuestMemory less = good;
	less.Put<u64>(list + 80, u64(2) << 58 | 0x8000 | 60);
	std::memmove(&less.Bytes()[second - 64], &less.Bytes()[second], 80 + 16 + 256);
	EXPECT_EQ(Take(less, picture).width, 0);

	// Too many transfers of nothing before the pixels, or too many registers.
	const u32 rest = 80 + 16 + 256;
	const std::vector<u8> pixels(good.Bytes().begin() + second, good.Bytes().begin() + second + rest);
	GuestMemory far = good;
	std::memset(&far.Bytes()[second], 0, 20 * 16);
	std::ranges::copy(pixels, far.Bytes().begin() + second + 20 * 16);
	EXPECT_EQ(Take(far, picture).width, 0);
	std::memset(&far.Bytes()[second], 0, 24 * 16);
	far.Put<u64>(second, 0x8000 | 24);
	std::ranges::copy(pixels, far.Bytes().begin() + second + 25 * 16);
	EXPECT_EQ(Take(far, picture).width, 0);
	// The pixels go beyond the end of memory.
	SnowblindMemory end(POINTERS);
	const u32 large = end.Picture(128, 64, 8), from = large + 0x80, size = 16 + 64 + 16 + 1024 + 80 + 16 + 128 * 64;
	for (const u32 cut : {0u, 16u})
	{
		const u32 at = GamePanels::MEMORY_SIZE - size + cut;
		std::memcpy(&end.Bytes()[at], &end.Bytes()[from], size - cut);
		end.Put<u32>(large + 0x10, at);
		EXPECT_EQ(Take(end, large).width, cut ? 0 : 128);
	}

	Bytes nothing;
	EXPECT_EQ(TakePicture(nothing).width, 0);
}

TEST(Snowblind, LaysTheLettersOutInCells)
{
	SnowblindMemory m(POINTERS);
	const u32 font = m.next;
	m.next += 32;
	m.Put<u16>(font, 3);
	m.Put<u32>(font + 0x10, m.Picture(64, 64, 8));
	const u32 glyphs = m.next;
	m.next += 0x1000;
	m.Put<u32>(font + 8, glyphs);
	m.Put(glyphs, std::array<s16, 24>{'A', 4, 14, 8, 20, 6, 12, -1, '|', 20, 30, 0, 10, 0, 12, -1, 'B', 0, 0, 0, 0, 0, 5, -1});
	Buffer data;
	ASSERT_TRUE(GatherLetters(Of(m), font, data));
	Collector collector;
	ASSERT_TRUE(DrawLetters(data, collector.Sink()));
	ASSERT_EQ(collector.pictures.size(), 2u);
	EXPECT_EQ(collector.pictures[0].name, "triangle");
	EXPECT_EQ(collector.pictures[0].width, 10);
	const Picture& letters = collector.pictures[1];
	EXPECT_EQ(letters.name, "letters");
	const int x = ('A' - ' ') % LETTER_COLUMNS * LETTER_WIDTH, y = ('A' - ' ') / LETTER_COLUMNS * LETTER_HEIGHT;
	// The lines of its picture are in two fields.
	const u32 colour = ArgbColour(IndexAt(4 + 3, 32 + 9 / 2, 8));
	EXPECT_EQ(letters.pixels[(y + 6 + 1) * letters.width + x + 3], (colour >> 24) * (colour >> 8 & 255) / 255 << 24 | 0xffffff);
	EXPECT_EQ(letters.pixels[(y + 5) * letters.width + x + 3] >> 24, 0u) << "above it";

	EXPECT_FALSE(GatherLetters(Of(m), 0, data));
	for (const u16 count : {u16(0), u16(513), u16(0xffff)})
	{
		m.Put<u16>(font, count);
		EXPECT_FALSE(GatherLetters(Of(m), font, data));
	}
	// A list that ends with the memory, and one that goes on.
	m.Put<u32>(font + 8, GamePanels::MEMORY_SIZE - 0x1000);
	m.Put<u16>(font, 256);
	EXPECT_TRUE(GatherLetters(Of(m), font, data));
	m.Put<u16>(font, 257);
	EXPECT_FALSE(GatherLetters(Of(m), font, data));
}

TEST(Snowblind, DrawsPicturesOfItsFiles)
{
	SnowblindMemory m(NAMES);
	const u32 at = m.Picture(16, 8, 8);
	m.File("hud.lmp", {{"bar.tex", at}, {"map.tex", at}});
	constexpr FilePicture WANTED[] = {{"bar", "hud.lmp", "bar.tex"}, {"none", "hud.lmp", "none.tex"}, {"map", "hud.lmp", "map.tex", false}};
	Buffer data;
	EXPECT_FALSE(GatherPictures(Of(GuestMemory()), NAMES, WANTED, data)) << "none of them";
	ASSERT_TRUE(GatherPictures(Of(m), NAMES, WANTED, data));
	Collector collector;
	EXPECT_FALSE(DrawPictures(data, WANTED, collector.Sink())) << "one of them is not there yet";
	ASSERT_EQ(collector.pictures.size(), 2u);
	const Picture &bar = collector.pictures[0], &map = collector.pictures[1];
	EXPECT_EQ(bar.name, "bar");
	EXPECT_EQ(map.name, "map");
	for (int y = 0; y < 8; y++)
	{
		EXPECT_EQ(map.pixels[y * 16 + 3], ArgbColour(IndexAt(3, y, 8))) << y;
		EXPECT_EQ(bar.pixels[y * 16 + 3], ArgbColour(IndexAt(3, y % 2 * 4 + y / 2, 8))) << "its lines are in two fields: " << y;
	}
}
