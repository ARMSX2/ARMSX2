// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Shared by the tests of the two God of War panels: a disc with the game's packed files, their list and one level, in which are
// the two pictures of the page's background.

#pragma once

#include "GamePanelArtTestSupport.h"

#include <string>
#include <utility>

namespace GamePanelTest
{
	constexpr u32 LIST = 700, PACKED = 750, LEVEL_SIZE = 768 * 1024;

	struct LevelPicture
	{
		std::string name;
		u32 at, pixel_crc, palette_crc;
	};

	inline void PutWord(std::vector<u8>& to, size_t at, u32 value) { std::memcpy(&to[at], &value, sizeof(value)); }

	/// The made-up picture, whose last eight pixels and last colour are such that the checksums are right.
	inline std::vector<u8> LevelWith(const std::vector<LevelPicture>& pictures)
	{
		std::vector<u8> level(LEVEL_SIZE);
		for (const LevelPicture& p : pictures)
		{
			std::vector<u8> pixels = LinearPixels(128, 64, 4), palette = LinearPalette(4);
			ForceChecksum(pixels, p.pixel_crc);
			ForceChecksum(palette, p.palette_crc);
			std::copy_n(p.name.c_str(), p.name.size() + 1, &level[p.at]);
			std::copy(pixels.begin(), pixels.end(), &level[p.at + 0x30]);
			std::copy(palette.begin(), palette.end(), &level[p.at + 0x1070]);
			// What a material says of the picture comes after it.
			std::copy_n(p.name.c_str(), p.name.size() + 1, &level[p.at + 0x10dc]);
		}
		return level;
	}

	/// The level lies at this sector of the packed files.
	inline Disc GodOfWarDisc(const std::vector<u8>& list, u32 sector, const std::vector<u8>& level)
	{
		Disc disc;
		std::vector<u8>& volume = disc.Add(16, 2048);
		std::memcpy(&volume[1], "CD001", 5);
		PutWord(volume, 156 + 2, 20);
		PutWord(volume, 156 + 10, 2048);
		std::vector<u8>& root = disc.Add(20, 2048);
		size_t at = 0;
		for (const auto& [name, start, size] : {std::tuple(std::string("GODOFWAR.TOC;1"), LIST, static_cast<u32>(list.size())),
				 {std::string("PART1.PAK;1"), PACKED, 0xf0000000}})
		{
			root[at] = 48;
			root[at + 32] = name.size();
			std::memcpy(&root[at + 33], name.data(), name.size());
			PutWord(root, at + 2, start);
			PutWord(root, at + 10, size);
			at += 48;
		}
		disc.Add(LIST, 0) = list;
		disc.Add(PACKED + sector, 0) = level;
		return disc;
	}

	inline void ExpectBothPictures(Game game, Disc disc)
	{
		Collector out;
		ASSERT_TRUE(PublishDisc(game, disc.Reader(), out.Sink()));
		ASSERT_EQ(out.pictures.size(), 2u);
		EXPECT_EQ(out.pictures[0].name, "stone");
		EXPECT_EQ(out.pictures[1].name, "frieze");
		for (const Picture& p : out.pictures)
		{
			EXPECT_EQ(p.tile, -1);
			ASSERT_EQ(p.width, 128);
			ASSERT_EQ(p.height, 64);
			for (int i = 0; i < 128 * 64 - 8; i++)
			{
				const int index = IndexAt(i % 128, i / 128, 4);
				if (index != 15)
				{
					ASSERT_EQ(p.pixels[i], ArgbColour(index)) << i;
				}
			}
		}
	}

	inline void ExpectNoPictures(Game game, Disc disc, const char* what)
	{
		Collector out;
		EXPECT_FALSE(PublishDisc(game, disc.Reader(), out.Sink())) << what;
	}
} // namespace GamePanelTest
