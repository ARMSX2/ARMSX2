// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The files of the Onimusha games, made up here.

#include "GamePanelArtTestSupport.h"
#include "GamePanels/OnimushaFiles.h"
#include "OnimushaTestSupport.h"

#include <cmath>
#include <numbers>

using namespace GamePanelTest;

namespace
{
	Buffer Text(std::string_view text) { return {text.begin(), text.end()}; }

	/// Writes a picture as the console's film decoder takes it.
	class Still
	{
	public:
		Still(u32 width, u32 height, u32 flags = 0)
		{
			for (const u32 word : {0x6d757069u, 0u, width | height << 16, 1u})
				Append(m_bytes, word);
			Bits(flags, 8);
		}

		Still& Bits(u32 value, u32 count)
		{
			for (u32 i = count; i-- > 0;)
			{
				if (m_free == 0)
				{
					m_bytes.push_back(0);
					m_free = 8;
				}
				m_bytes.back() |= (value >> i & 1) << --m_free;
			}
			return *this;
		}

		/// A block that only has its first number, as the difference to the one before: -1, 0 or 1 for each of the two kinds.
		Still& Light(int difference) { return difference ? Bits(0, 2).Bits(difference > 0, 1) : Bits(4, 3); }
		Still& Colour(int difference) { return difference ? Bits(1, 2).Bits(difference > 0, 1) : Bits(0, 2); }
		Still& End() { return Bits(2, 2); }

		/// All blocks of one square without a change.
		Still& Same()
		{
			for (int i = 0; i < 4; i++)
				Light(0).End();
			for (int i = 0; i < 2; i++)
				Colour(0).End();
			return *this;
		}

		const Buffer& Bytes() const { return m_bytes; }

	private:
		Buffer m_bytes;
		u32 m_free = 0;
	};

	u32 Grey(float light)
	{
		const u32 value = static_cast<u32>(1.164f * (light - 16) + .5f);
		return 0xff000000 | value * 0x010101;
	}

	std::vector<Picture> StillOf(const Buffer& file)
	{
		Collector collector;
		const bool done = PublishOnimushaStill(file, "still", collector.Sink());
		EXPECT_EQ(done, !collector.pictures.empty());
		return collector.pictures;
	}
} // namespace

TEST(OnimushaFiles, UnpacksBytesAndWhatIsThereAlready)
{
	// The first of the ring's 4096 places that is written to is 0xfee.
	// Three bytes from the start, then six from the second one on, which run into themselves.
	const Buffer packed = OnimushaPacked(12, Buffer{0x07, 'a', 'b', 'c', 0xee, 0xf0, 0xef, 0xf3});
	EXPECT_EQ(UnpackOnimusha(packed), Text("abcabcbcabcb"));
}

TEST(OnimushaFiles, HasZerosInFrontOfAFile)
{
	const Buffer packed = OnimushaPacked(5, Buffer{0x02, 0x00, 0x00, 'z', 0xed, 0xf0});
	// Three zeros, a letter, and from the last place before the file on a zero again.
	EXPECT_EQ(UnpackOnimusha(packed), (Buffer{0, 0, 0, 'z', 0}));
}

TEST(OnimushaFiles, LeavesOtherFilesAsTheyAre)
{
	EXPECT_EQ(UnpackOnimusha(Text("LINK and more than sixteen")), Text("LINK and more than sixteen"));
	EXPECT_EQ(UnpackOnimusha(Text("CPK0")), Text("CPK0"));
	EXPECT_TRUE(UnpackOnimusha({}).empty());
}

TEST(OnimushaFiles, GivesNothingForADamagedFile)
{
	const Buffer content = Text("an entire file");
	const Buffer good = OnimushaPacked(content);
	ASSERT_EQ(UnpackOnimusha(good), content);
	for (size_t size = 16; size < good.size(); size++)
		EXPECT_TRUE(UnpackOnimusha(Bytes(good).first(size)).empty()) << size;
	Buffer endless = good;
	endless[11] = 0x7f;
	EXPECT_TRUE(UnpackOnimusha(endless).empty());
	// The second byte of a place in the ring can be missing too.
	EXPECT_TRUE(UnpackOnimusha(OnimushaPacked(4, Buffer{0, 0xee})).empty());
}

TEST(OnimushaFiles, FindsAPartByItsNumber)
{
	const Buffer file = OnimushaLinked({{0x27, Text("still")}, {0x20a80, OnimushaPacked(Text("letters"))}, {0x27, Text("second")}});
	EXPECT_EQ(PartOfOnimusha(file, 0x27), Text("still"));
	EXPECT_EQ(PartOfOnimusha(file, 0x20a80), Text("letters"));
	EXPECT_TRUE(PartOfOnimusha(file, 0x28).empty());
	EXPECT_TRUE(PartOfOnimusha(OnimushaPacked(file), 0x27).empty());
	EXPECT_TRUE(PartOfOnimusha({}, 0x27).empty());
	EXPECT_TRUE(PartOfOnimusha(Bytes(file).first(8 + 3 * 16 - 1), 0x27).empty());
	for (const u32 where : {8 + 16 + 4, 8 + 16 + 8}) // the place and the size
	{
		Buffer wild = file;
		wild[where + 3] = 0xff;
		EXPECT_TRUE(PartOfOnimusha(wild, 0x20a80).empty()) << where;
	}
}

TEST(OnimushaFiles, DecodesPicturesOfBothDepths)
{
	const Buffer file = OnimushaPictures({{16, 8, 8}, {32, 16, 4}});
	Collector collector;
	EXPECT_TRUE(PublishOnimushaPicture(file, 0, "first", collector.Sink()));
	EXPECT_TRUE(PublishOnimushaPicture(file, 1, "second", collector.Sink()));
	EXPECT_FALSE(PublishOnimushaPicture(file, 2, "third", collector.Sink()));
	ASSERT_EQ(collector.pictures.size(), 2u);
	EXPECT_EQ(collector.pictures[0].name, "first");
	ExpectMadeUpPicture(collector.pictures[0], 16, 8, 8);
	ExpectMadeUpPicture(collector.pictures[1], 32, 16, 4);
}

TEST(OnimushaFiles, SeveralPicturesCanShareTheColours)
{
	Buffer file = OnimushaPictures({{16, 8, 8}, {16, 8, 8}});
	file[12] = 1;
	Collector collector;
	EXPECT_TRUE(PublishOnimushaPicture(file, 1, "second", collector.Sink()));
	ASSERT_EQ(collector.pictures.size(), 1u);
	ExpectMadeUpPicture(collector.pictures[0], 16, 8, 8);
	file[12] = 0;
	EXPECT_FALSE(PublishOnimushaPicture(file, 1, "second", collector.Sink()));
}

TEST(OnimushaFiles, APictureCanHaveSeveralSetsOfColours)
{
	Buffer file = OnimushaPictures({{16, 8, 4}});
	// Behind the first set comes one that has the same colour everywhere.
	file[16 + 16 + 4] = 128;
	for (int i = 0; i < 16; i++)
		Append(file, 0x80030201);
	Collector collector;
	EXPECT_TRUE(PublishOnimushaPicture(file, 0, "first", collector.Sink(), 0));
	EXPECT_TRUE(PublishOnimushaPicture(file, 0, "second", collector.Sink(), 1));
	EXPECT_FALSE(PublishOnimushaPicture(file, 0, "third", collector.Sink(), 2));
	EXPECT_FALSE(PublishOnimushaPicture(file, 0, "far", collector.Sink(), 1000));
	ASSERT_EQ(collector.pictures.size(), 2u);
	ExpectMadeUpPicture(collector.pictures[0], 16, 8, 4);
	EXPECT_EQ(collector.pictures[1].pixels, std::vector<u32>(16 * 8, 0xff010203));
}

TEST(OnimushaFiles, HasNoPictureInADamagedFile)
{
	const Buffer good = OnimushaPictures({{16, 8, 8}});
	Collector collector;
	const auto expect_none = [&](size_t where, u8 value) {
		Buffer bad = good;
		bad[where] = value;
		EXPECT_FALSE(PublishOnimushaPicture(bad, 0, "bad", collector.Sink())) << where;
	};
	expect_none(3, '2'); // another kind of file
	expect_none(16 + 3, 0x7f); // the place, the size and both sides of the picture
	expect_none(16 + 7, 0x7f);
	expect_none(16 + 8, 11);
	expect_none(16 + 9, 11);
	expect_none(16 + 10, 0); // and its form
	expect_none(32 + 3, 0x7f); // the place of the colours
	expect_none(32 + 7, 0x7f);
	EXPECT_FALSE(PublishOnimushaPicture(Bytes(good).first(47), 0, "bad", collector.Sink()));
	EXPECT_FALSE(PublishOnimushaPicture(Bytes(good).first(15), 0, "bad", collector.Sink()));
	EXPECT_TRUE(collector.pictures.empty());
}

TEST(OnimushaFiles, DecodesAPlainStill)
{
	// Two squares side by side and one row. The first number starts at 128 and goes on from block to block.
	Still still(32, 16);
	still.Bits(1, 1);
	for (const int difference : {1, 0, 1, 0})
		still.Light(difference).End();
	still.Colour(0).End().Colour(0).End();
	still.Bits(1, 1).Bits(1, 1).Same();
	const std::vector<Picture> pictures = StillOf(still.Bytes());
	ASSERT_EQ(pictures.size(), 1u);
	const Picture& p = pictures[0];
	EXPECT_EQ(p.name, "still");
	ASSERT_EQ(p.width, 32);
	ASSERT_EQ(p.height, 16);
	EXPECT_EQ(p.tile, -1);
	EXPECT_EQ(p.pixels[0], Grey(129));
	EXPECT_EQ(p.pixels[15], Grey(129));
	EXPECT_EQ(p.pixels[7 * 32 + 15], Grey(129));
	EXPECT_EQ(p.pixels[8 * 32], Grey(130));
	EXPECT_EQ(p.pixels[16], Grey(130));
	EXPECT_EQ(p.pixels.back(), Grey(130));
}

TEST(OnimushaFiles, DecodesTheColoursOfAStill)
{
	const auto colours = [](int blue, int red) {
		Still still(16, 16);
		still.Bits(1, 1);
		for (int i = 0; i < 4; i++)
			still.Light(0).End();
		// Six bits of a difference are 63 at most.
		for (const int value : {blue, red})
			still.Bits(0x3e, 6).Bits(value > 0 ? value : value + 63, 6).End();
		const std::vector<Picture> pictures = StillOf(still.Bytes());
		return pictures.empty() ? 0 : pictures[0].pixels[100];
	};
	const float grey = 1.164f * 112;
	const auto expected = [&](int blue, int red) {
		const auto byte = [](float value) { return static_cast<u32>(std::clamp(value + .5f, 0.f, 255.f)); };
		return 0xff000000 | byte(grey + 1.594f * red) << 16 | byte(grey - .391f * blue - .8125f * red) << 8 | byte(grey + 2.016f * blue);
	};
	EXPECT_EQ(colours(63, 32), expected(63, 32)); // blue ends at the brightest there is
	EXPECT_EQ(colours(-63, -40), expected(-63, -40));
	EXPECT_EQ(colours(40, -63), expected(40, -63));
}

TEST(OnimushaFiles, DecodesTheOtherNumbersOfABlock)
{
	// One number in the first block: how many it skips, its value, and which wave of the block it is. The scale is 2 until a square says
	// another one, and each wave has a divisor of its own.
	const auto check = [](u32 flags, u32 scale, auto&& write, int column, int row, float number) {
		Still still(16, 16, flags);
		if (scale)
			still.Bits(1, 2).Bits(scale, 5);
		else
			still.Bits(1, 1);
		still.Light(0);
		write(still);
		const auto end = [&] { flags ? still.Bits(6, 4) : still.End(); };
		end();
		for (int i = 0; i < 3; i++)
		{
			still.Light(0);
			end();
		}
		for (int i = 0; i < 2; i++)
		{
			still.Colour(0);
			end();
		}
		const std::vector<Picture> pictures = StillOf(still.Bytes());
		ASSERT_EQ(pictures.size(), 1u);
		const auto wave = [](int x, int n) { return std::cos((2 * x + 1) * n * std::numbers::pi_v<float> / 16) * (n ? .5f : std::sqrt(.125f)); };
		for (int y = 0; y < 8; y++)
		{
			for (int x = 0; x < 8; x++)
			{
				const float light = 128 + number * wave(x, column) * wave(y, row);
				const int got = pictures[0].pixels[y * 16 + x] & 255;
				ASSERT_NEAR(got, 1.164f * (light - 16), 1.01f) << x << "," << y << " of " << column << "," << row;
			}
		}
		EXPECT_EQ(pictures[0].pixels[8], Grey(128));
	};
	// The shortest code, 11 and a bit for the sign, has a 1 that skips none.
	check(0, 0, [](Still& s) { s.Bits(6, 3); }, 1, 0, 2 * 16 / 16);
	check(0, 20, [](Still& s) { s.Bits(6, 3); }, 1, 0, 40 * 16 / 16);
	check(0, 20, [](Still& s) { s.Bits(7, 3); }, 1, 0, -40 * 16 / 16);
	check(0x20, 20, [](Still& s) { s.Bits(4, 3); }, 1, 0, 40 * 16 / 16);
	// 011 skips one.
	check(0, 20, [](Still& s) { s.Bits(6, 4); }, 0, 1, 40 * 16 / 16);
	// Six bits for how many to skip and twelve for the value stand behind 000001. The last wave has the largest divisor.
	check(0, 1, [](Still& s) { s.Bits(1, 6).Bits(62, 6).Bits(20, 12); }, 7, 7, 2 * 20 * 83 / 16);
	check(0, 1, [](Still& s) { s.Bits(1, 6).Bits(2, 6).Bits(4096 - 100, 12); }, 0, 2, -2 * 100 * 19 / 16);
	check(0, 1, [](Still& s) { s.Bits(1, 6).Bits(3, 6).Bits(100, 12); }, 1, 1, 2 * 100 * 16 / 16);
	// And one after the other.
	check(0, 1, [](Still& s) { s.Bits(1, 6).Bits(1, 6).Bits(0, 12).Bits(1, 6).Bits(2, 6).Bits(100, 12); }, 2, 0, 2 * 100 * 19 / 16);
}

TEST(OnimushaFiles, HasNoStillInADamagedFile)
{
	Still still(16, 16);
	still.Bits(1, 1).Same();
	const Buffer good = still.Bytes();
	ASSERT_EQ(StillOf(good).size(), 1u);
	const auto expect_none = [&](size_t where, u8 value) {
		Buffer bad = good;
		bad[where] = value;
		EXPECT_TRUE(StillOf(bad).empty()) << where;
	};
	expect_none(0, 'x'); // another kind of file
	expect_none(8, 0); // both sides of the picture
	expect_none(8, 8);
	expect_none(9, 8);
	expect_none(10, 0);
	expect_none(10, 24);
	expect_none(11, 8);
	expect_none(16, 1); // a form that the games do not have
	expect_none(16, 0x80);
	expect_none(17, 0); // no square begins like this
	for (size_t size = 0; size < good.size(); size++)
		EXPECT_TRUE(StillOf(Buffer(good.begin(), good.begin() + size)).empty()) << size;
	// A square has to begin with a 1, a code has to be one of the table, and a block has no more than 64 numbers.
	EXPECT_TRUE(StillOf(Still(32, 16).Bits(1, 1).Same().Bits(0, 1).Bits(1, 1).Same().Bytes()).empty());
	EXPECT_TRUE(StillOf(Still(16, 16).Bits(1, 1).Light(0).Bits(0, 16).End().Bytes()).empty());
	EXPECT_TRUE(StillOf(Still(16, 16).Bits(1, 1).Light(0).Bits(1, 6).Bits(63, 6).Bits(1, 12).End().Bytes()).empty());
}

TEST(OnimushaFiles, ReadsAFileOfTheArchive)
{
	constexpr u32 sector = 1000;
	Disc disc;
	const Buffer content = Text("the second file");
	const std::vector<u8> list = OnimushaList({5000, OnimushaPacked(content).size(), 0});
	OnimushaPut(disc, sector, list, 1, OnimushaPacked(content));
	const SectorReader read = disc.Reader();
	const OnimushaArchive archive(read, {sector, u32(list.size()), GamePanelTest::Checksum(list)});
	ASSERT_TRUE(archive);
	EXPECT_EQ(archive.File(1), content);
	EXPECT_TRUE(archive.File(0).empty()); // it is not on this disc
	EXPECT_TRUE(archive.File(2).empty()); // it has no bytes
	EXPECT_TRUE(archive.File(3).empty()); // there is none
	EXPECT_TRUE(archive.File(0xffffffff).empty());
	const OnimushaArchive other(read, {sector, u32(list.size()), GamePanelTest::Checksum(list) + 1});
	EXPECT_FALSE(other);
	EXPECT_TRUE(other.File(1).empty());
}

TEST(OnimushaFiles, PutsIconsIntoOnePicture)
{
	constexpr u32 sector = 1000;
	Disc disc;
	const Buffer icon = OnimushaPictures({{256, 128, 8}});
	const Buffer narrow = OnimushaPictures({{128, 128, 8}});
	std::vector<size_t> sizes(8, icon.size());
	sizes.push_back(narrow.size());
	const std::vector<u8> list = OnimushaList(sizes);
	for (u32 i = 0; i < 8; i++)
		OnimushaPut(disc, sector, list, i, icon);
	OnimushaPut(disc, sector, list, 8, narrow);
	const SectorReader read = disc.Reader();
	const OnimushaArchive archive(read, {sector, u32(list.size()), GamePanelTest::Checksum(list)});
	Collector collector;
	constexpr u16 seven[] = {0, 1, 2, 3, 4, 5, 6};
	ASSERT_TRUE(PublishOnimushaIcons(archive, seven, "icons", collector.Sink()));
	ASSERT_EQ(collector.pictures.size(), 1u);
	const Picture& p = collector.pictures[0];
	EXPECT_EQ(p.name, "icons");
	ASSERT_EQ(p.width, 6 * 152);
	ASSERT_EQ(p.height, 2 * 104);
	for (const auto& [left, top] : {std::pair{0, 0}, std::pair{5 * 152, 0}, std::pair{0, 104}})
	{
		for (const auto& [x, y] : {std::pair{0, 0}, std::pair{151, 103}, std::pair{40, 7}})
		{
			const u32 pixel = p.pixels[(top + y) * p.width + left + x], source = ArgbColour(IndexAt(52 + x, 11 + y, 8));
			EXPECT_EQ(pixel >> 24, std::max({source >> 16 & 255, source >> 8 & 255, source & 255}));
			// Added to black it gives the colour again, up to what is lost in rounding.
			for (const int shift : {0, 8, 16})
				EXPECT_NEAR((pixel >> shift & 255) * (pixel >> 24) / 255., source >> shift & 255, 1.01) << x << "," << y;
		}
	}
	EXPECT_EQ(p.pixels.back(), 0u); // no icon there
	constexpr u16 other[] = {0, 8}, missing[] = {0, 9};
	EXPECT_FALSE(PublishOnimushaIcons(archive, other, "icons", collector.Sink()));
	EXPECT_FALSE(PublishOnimushaIcons(archive, missing, "icons", collector.Sink()));
	EXPECT_EQ(collector.pictures.size(), 1u);
}
