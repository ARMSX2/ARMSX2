// SPDX-FileCopyrightText: 2026 PCSX2x6 contributors
// SPDX-License-Identifier: GPL-3.0+

#include "pcsx2/DEV9/ACCardFile.h"

#include "common/Error.h"
#include "common/FileSystem.h"
#include "common/Path.h"

#include <gtest/gtest.h>

#include <cstdlib>
#include <cstring>

// A card with everything in it: three 69-byte tracks, a print, and front and back art. The
// external reader's cardfile test builds the same card, for the interop test below.
static ACCardFile::Card SampleCard()
{
	ACCardFile::Card card;
	for (u32 i = 0; i < 3 * 69; i++)
		card.data.push_back(static_cast<u8>(i * 7 + 3));
	std::vector<u32> ink(336 * 576, 0);
	for (u32 y = 0; y < 576; y++)
		for (u32 x = 0; x < 336; x++)
			if ((x / 24 + y / 24) % 2 == 0 && (x + y) % 3 != 0) // dotted checkerboard: the head's ink is 1-bit
				ink[y * 336 + x] = 0xFF000000u | ACCardFile::INK_RGB;
	card.ink = RGBA8Image(336, 576, std::move(ink));
	std::vector<u32> front(442 * 700), back(442 * 700);
	for (u32 i = 0; i < front.size(); i++)
	{
		front[i] = 0xFF800000u | ((i / 442 & 0xFF) << 8) | (i % 442 & 0xFF); // RGBA bytes: x, y, 0x80
		back[i] = 0xFF000000u | ((i % 442 & 0xFF) << 16) | (i / 442 & 0xFF); // y, 0, x
	}
	card.front = RGBA8Image(442, 700, std::move(front));
	card.back = RGBA8Image(442, 700, std::move(back));
	return card;
}

static void ExpectSameImage(const RGBA8Image& a, const RGBA8Image& b)
{
	ASSERT_EQ(a.GetWidth(), b.GetWidth());
	ASSERT_EQ(a.GetHeight(), b.GetHeight());
	EXPECT_EQ(std::memcmp(a.GetPixels(), b.GetPixels(), a.GetWidth() * a.GetHeight() * 4), 0);
}

TEST(CardFile, RoundTrip)
{
	const ACCardFile::Card card = SampleCard();
	Error error;
	std::optional<std::vector<u8>> file = ACCardFile::Pack(card, &error);
	ASSERT_TRUE(file.has_value()) << error.GetDescription();

	ACCardFile::Card back;
	ASSERT_TRUE(ACCardFile::Unpack(*file, &back, &error)) << error.GetDescription();
	EXPECT_EQ(back.data, card.data);
	ExpectSameImage(back.ink, card.ink);
	ExpectSameImage(back.front, card.front);
	ExpectSameImage(back.back, card.back);

	// Packing what came out gives the same file, byte for byte.
	std::optional<std::vector<u8>> again = ACCardFile::Pack(back, &error);
	ASSERT_TRUE(again.has_value());
	EXPECT_EQ(*again, *file);
}

TEST(CardFile, IsAPlainImage)
{
	// Any PNG reader sees the card's front: art with the print over it.
	const ACCardFile::Card card = SampleCard();
	std::optional<std::vector<u8>> file = ACCardFile::Pack(card, nullptr);
	ASSERT_TRUE(file.has_value());
	RGBA8Image visible;
	ASSERT_TRUE(visible.LoadFromBuffer("card.png", file->data(), file->size()));
	ExpectSameImage(visible, ACCardFile::RenderFront(card));
	EXPECT_EQ(visible.GetPixel(0, 0), card.front.GetPixel(0, 0)); // art outside the print window
	EXPECT_EQ(visible.GetPixel(ACCardFile::PRINT_X + 1, ACCardFile::PRINT_Y), 0xFF966464u); // solid ink inside it
}

TEST(CardFile, MinimalCard)
{
	ACCardFile::Card card; // a blank IC card: data only, no images
	card.data.assign(624, 0xA5);
	std::optional<std::vector<u8>> file = ACCardFile::Pack(card, nullptr);
	ASSERT_TRUE(file.has_value());
	ACCardFile::Card back;
	ASSERT_TRUE(ACCardFile::Unpack(*file, &back, nullptr));
	EXPECT_EQ(back.data, card.data);
	EXPECT_FALSE(back.ink.IsValid());
	EXPECT_FALSE(back.front.IsValid());
	EXPECT_FALSE(back.back.IsValid());
}

// Finds a chunk's offset (its length field) in a PNG.
static size_t FindChunk(const std::vector<u8>& file, const char* type)
{
	for (size_t pos = 8; pos + 12 <= file.size();)
	{
		const u32 len = (u32{file[pos]} << 24) | (u32{file[pos + 1]} << 16) | (u32{file[pos + 2]} << 8) | file[pos + 3];
		if (std::memcmp(&file[pos + 4], type, 4) == 0)
			return pos;
		pos += 12 + len;
	}
	return 0;
}

TEST(CardFile, RefusesEditedOrDamagedFiles)
{
	std::optional<std::vector<u8>> file = ACCardFile::Pack(SampleCard(), nullptr);
	ASSERT_TRUE(file.has_value());
	const size_t data = FindChunk(*file, "caDt");
	ASSERT_NE(data, 0u);
	ACCardFile::Card card;

	// An image editor drops unknown chunks: no card data, so no card (not a blank one).
	std::vector<u8> edited = *file;
	const u32 len = (u32{edited[data]} << 24) | (u32{edited[data + 1]} << 16) | (u32{edited[data + 2]} << 8) | edited[data + 3];
	edited.erase(edited.begin() + data, edited.begin() + data + 12 + len);
	EXPECT_FALSE(ACCardFile::Unpack(edited, &card, nullptr));

	// A flipped bit in the card data fails its CRC.
	std::vector<u8> damaged = *file;
	damaged[data + 8 + 5] ^= 0x10;
	EXPECT_FALSE(ACCardFile::Unpack(damaged, &card, nullptr));

	// A newer format version is not guessed at.
	std::vector<u8> newer = *file;
	newer[data + 8] = ACCardFile::VERSION + 1;
	EXPECT_FALSE(ACCardFile::Unpack(newer, &card, nullptr));
}

TEST(CardFile, LoadsOlderCardsAndSavesNewOnes)
{
	const std::string dir = Path::Combine(FileSystem::GetWorkingDirectory(), "card_file_test");
	FileSystem::RecursiveDeleteDirectory(dir.c_str());
	ASSERT_TRUE(FileSystem::EnsureDirectoryExists(dir.c_str(), false));
	const ACCardFile::Card card = SampleCard();

	// "<card>.bin" with its print and art beside it.
	const std::string bin = Path::Combine(dir, "player.bin");
	ASSERT_TRUE(FileSystem::WriteBinaryFile(bin.c_str(), card.data.data(), card.data.size()));
	ASSERT_TRUE(card.ink.SaveToFile((bin + ".png").c_str()));
	ASSERT_TRUE(card.front.SaveToFile((bin + ".front.png").c_str()));
	ASSERT_TRUE(card.back.SaveToFile((bin + ".back.png").c_str()));

	Error error;
	ACCardFile::Card old;
	ASSERT_TRUE(ACCardFile::Load(bin, &old, &error)) << error.GetDescription();
	EXPECT_EQ(old.data, card.data);
	ExpectSameImage(old.ink, card.ink);
	ExpectSameImage(old.front, card.front);
	ExpectSameImage(old.back, card.back);

	EXPECT_TRUE(ACCardFile::IsLegacyCardFile(bin));
	const std::string path = ACCardFile::SavePath(bin);
	EXPECT_EQ(path, Path::Combine(dir, "player.card.png"));
	EXPECT_TRUE(ACCardFile::IsCardFile(path));
	EXPECT_FALSE(ACCardFile::IsCardFile(bin + ".card.png")); // an old render, not a card
	ASSERT_TRUE(ACCardFile::Save(path, old, &error)) << error.GetDescription();

	ACCardFile::Card loaded;
	ASSERT_TRUE(ACCardFile::Load(path, &loaded, &error)) << error.GetDescription();
	EXPECT_EQ(loaded.data, card.data);
	ExpectSameImage(loaded.ink, card.ink);
	ExpectSameImage(loaded.front, card.front);
	ExpectSameImage(loaded.back, card.back);
	EXPECT_FALSE(FileSystem::FileExists((path + ".tmp").c_str()));

	FileSystem::RecursiveDeleteDirectory(dir.c_str());
}

// A card file the external reader wrote (its internal/cardfile, `go test -update`) reads back as
// the same card. CARD_FILE_SAMPLE=<path> writes ours, for its test.
TEST(CardFile, Interop)
{
	if (const char* out = std::getenv("CARD_FILE_SAMPLE"))
		ASSERT_TRUE(ACCardFile::Save(out, SampleCard(), nullptr));

#ifdef CORE_TEST_DATA_DIR
	const std::string sample = Path::Combine(CORE_TEST_DATA_DIR, "card_file/hitouch.card.png");
#else
	const std::string sample = Path::Combine(Path::GetDirectory(__FILE__), "card_file/hitouch.card.png");
#endif
	const ACCardFile::Card want = SampleCard();
	ACCardFile::Card got;
	Error error;
	ASSERT_TRUE(ACCardFile::Load(sample, &got, &error)) << sample << ": " << error.GetDescription();
	EXPECT_EQ(got.data, want.data);
	ExpectSameImage(got.ink, want.ink);
	ExpectSameImage(got.front, want.front);
	ExpectSameImage(got.back, want.back);
}

TEST(CardFile, InkIsOneBit)
{
	// An older smoothed print is rounded to whole dots: half alpha or more is a dot.
	ACCardFile::Card card;
	card.data.assign(69, 1);
	std::vector<u32> ink(336 * 576, 0);
	ink[0] = 0x7F000000u | ACCardFile::INK_RGB; // under half: no dot
	ink[1] = 0x80000000u | 0x00123456u; // half, any colour: a dot in the ink colour
	ink[2] = 0xFF000000u | ACCardFile::INK_RGB;
	card.ink = RGBA8Image(336, 576, std::move(ink));
	std::optional<std::vector<u8>> file = ACCardFile::Pack(card, nullptr);
	ASSERT_TRUE(file.has_value());
	ACCardFile::Card back;
	ASSERT_TRUE(ACCardFile::Unpack(*file, &back, nullptr));
	EXPECT_EQ(back.ink.GetPixel(0, 0), 0u);
	EXPECT_EQ(back.ink.GetPixel(1, 0), 0xFF000000u | ACCardFile::INK_RGB);
	EXPECT_EQ(back.ink.GetPixel(2, 0), 0xFF000000u | ACCardFile::INK_RGB);

	// The chunk itself is a 1-bit greyscale PNG (IHDR: bit depth 1, colour type 0).
	const size_t at = FindChunk(*file, "caIn");
	ASSERT_NE(at, 0u);
	const u8* ihdr = &(*file)[at + 8 + 8 + 8]; // chunk body: PNG signature, then IHDR's length and type
	EXPECT_EQ(ihdr[8], 1);
	EXPECT_EQ(ihdr[9], 0);
}
