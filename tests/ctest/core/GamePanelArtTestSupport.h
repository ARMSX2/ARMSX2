// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Shared by the tests of the pictures that the second screen takes from a game. The disc tests build files with the right
// names in the right places and then set their last four bytes so that the checksum comes out as expected.

#pragma once

#include "GS/GSLocalMemory.h"
#include "GamePanels/GamePanelArt.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <map>
#include <string>
#include <vector>
#include <zlib.h>

namespace GamePanelTest
{
	using namespace GamePanels;

	struct Picture
	{
		std::string name;
		int width, height, tile;
		std::vector<u32> pixels;
	};

	/// Keeps what is published and stops after `limit` pictures.
	struct Collector
	{
		std::vector<Picture> pictures;
		size_t limit = SIZE_MAX;
		std::vector<std::string> gone; // lists that have nothing in them

		Publish Sink()
		{
			return [this](const char* name, int width, int height, int tile, const std::vector<u32>& pixels) {
				if (!pixels.empty())
					pictures.push_back({name, width, height, tile, pixels});
				else if (width && !height)
					gone.push_back(name);
				return pictures.size() < limit;
			};
		}
	};

	inline u32 Checksum(std::span<const u8> bytes, u32 seed = 0)
	{
		return crc32(seed, bytes.data(), static_cast<uInt>(bytes.size()));
	}

	/// The index at (x, y) of every made-up texture.
	inline int IndexAt(int x, int y, int depth) { return (x * 7 + y * 13 + (x ^ y) / 5) & ((1 << depth) - 1); }

	/// The made-up palette's colour as the GS keeps it, and as the decoder returns it.
	inline u32 GsColour(int i) { return (i * 3 & 255) | ((255 - i) << 8) | ((i ^ 85) << 16) | ((i & 127) << 24); }
	inline u32 ArgbColour(int i) { return ((i & 127) * 2u << 24) | ((i * 3 & 255) << 16) | ((255 - i) << 8) | (i ^ 85); }

	/// Where the GS looks for colour i of a palette.
	inline int PaletteX(int i, int depth) { return depth == 4 ? i & 7 : (i & 7) | ((i & 16) >> 1); }
	inline int PaletteY(int i, int depth) { return depth == 4 ? i >> 3 : ((i & 0xe0) >> 4) | ((i & 8) >> 3); }

	inline std::vector<u8> LinearPalette(int depth)
	{
		std::vector<u8> palette(4 << depth);
		for (int i = 0; i < 1 << depth; i++)
		{
			const u32 colour = GsColour(i);
			std::memcpy(&palette[4 * (PaletteY(i, depth) * (depth == 4 ? 8 : 16) + PaletteX(i, depth))], &colour, 4);
		}
		return palette;
	}

	inline std::vector<u8> LinearPixels(int width, int height, int depth)
	{
		std::vector<u8> pixels(width * height * depth / 8);
		for (int y = 0; y < height; y++)
		{
			for (int x = 0; x < width; x++)
			{
				const int p = y * width + x;
				if (depth == 4)
					pixels[p / 2] |= IndexAt(x, y, 4) << (4 * (p & 1));
				else
					pixels[p] = IndexAt(x, y, 8);
			}
		}
		return pixels;
	}

	inline void ExpectMadeUpPicture(const Picture& picture, int width, int height, int depth)
	{
		ASSERT_EQ(picture.width, width);
		ASSERT_EQ(picture.height, height);
		ASSERT_EQ(picture.pixels.size(), size_t(width) * height);
		for (int y = 0; y < height; y++)
		{
			for (int x = 0; x < width; x++)
				ASSERT_EQ(picture.pixels[y * width + x], ArgbColour(IndexAt(x, y, depth))) << x << "," << y;
		}
	}

	/// The bytes a game keeps in main memory for a texture it sends as a half-size picture: fill GS memory with the
	/// texture as it will be read, then take it out again in the format it is sent in.
	inline std::vector<u8> UploadPixels(GSLocalMemory& mem, int width, int height, int depth, int (*index)(int x, int y, int depth) = IndexAt)
	{
		const int sent_width = std::max(128 / depth, width);
		const u32 buffer = std::max(1, sent_width / 64), sent_buffer = std::max(1, sent_width / 2 / 64);
		for (int y = 0; y < height; y++)
		{
			for (int x = 0; x < width; x++)
			{
				if (depth == 4)
					mem.WritePixel4(x, y, index(x, y, 4), 0, buffer);
				else
					mem.WritePixel8(x, y, index(x, y, 8), 0, buffer);
			}
		}
		std::vector<u8> bytes;
		for (int y = 0; y < height / 2; y++)
		{
			for (int x = 0; x < sent_width / 2; x++)
			{
				const u32 value = depth == 4 ? mem.ReadPixel16(x, y, 0, sent_buffer) : mem.ReadPixel32(x, y, 0, sent_buffer);
				const u8* p = reinterpret_cast<const u8*>(&value);
				bytes.insert(bytes.end(), p, p + (depth == 4 ? 2 : 4));
			}
		}
		return bytes;
	}

	/// Sets the last four bytes so that the whole has this CRC-32.
	inline void ForceChecksum(std::span<u8> data, u32 wanted)
	{
		std::array<u32, 256> table;
		for (u32 i = 0; i < 256; i++)
		{
			table[i] = i;
			for (int bit = 0; bit < 8; bit++)
				table[i] = (table[i] >> 1) ^ (table[i] & 1 ? 0xedb88320 : 0);
		}
		u32 state = ~wanted;
		for (int i = 0; i < 4; i++)
		{
			const u32 last = std::find_if(table.begin(), table.end(), [&](u32 t) { return t >> 24 == state >> 24; }) - table.begin();
			state = ((state ^ table[last]) << 8) | last;
		}
		const std::span<u8> body = data.first(data.size() - 4);
		state ^= ~Checksum(body);
		std::memcpy(&data[body.size()], &state, 4);
		ASSERT_EQ(Checksum(data), wanted);
	}

	/// A disc of a few files at their sectors.
	class Disc
	{
	public:
		std::vector<u8>& Add(u32 sector, size_t size) { return m_files[sector] = std::vector<u8>(size); }
		std::vector<u8>& At(u32 sector) { return m_files.at(sector); }

		struct Member
		{
			u32 sector, size;
			std::string name;
		};

		/// A single archive on an ISO disc. The test supplies its files with Add at their absolute sectors.
		void AddAfs(const std::string& path, const std::vector<Member>& files, bool late = false)
		{
			constexpr u32 archive = 64, first = 4, names = 0x1f0000;
			const auto put = [](u8* address, u32 value) { std::memcpy(address, &value, 4); };
			auto& volume = Add(16, 2048);
			std::memcpy(&volume[1], "CD001", 5);
			put(&volume[158], 32);
			put(&volume[166], 2048);
			ASSERT_LE(path.size(), 222u);
			auto& root = Add(32, 2048);
			root[0] = static_cast<u8>(33 + path.size());
			put(&root[2], archive);
			put(&root[10], names * 2048u + 0x40000u);
			root[32] = static_cast<u8>(path.size());
			std::memcpy(&root[33], path.data(), path.size());
			auto& table = Add(archive, first * 2048);
			std::memcpy(table.data(), "AFS", 3);
			const u32 count = static_cast<u32>(files.size());
			ASSERT_GT(count, 0u);
			ASSERT_LT(count, 1000u);
			ASSERT_EQ(files.front().sector, archive + first);
			put(&table[4], count);
			const u32 where = late ? first * 2048 - 8 : 8 + 8 * count;
			put(&table[where], names * 2048);
			put(&table[where + 4], count * 48);
			auto& directory = Add(archive + names, count * 48);
			for (u32 i = 0; i < count; i++)
			{
				put(&table[8 + i * 8], (files[i].sector - archive) * 2048);
				put(&table[12 + i * 8], files[i].size);
				ASSERT_LE(files[i].name.size(), 32u);
				std::memcpy(&directory[i * 48], files[i].name.data(), files[i].name.size());
			}
		}

		SectorReader Reader()
		{
			return [this](u32 sector, std::span<u8> dest) {
				auto it = m_files.upper_bound(sector);
				if (it == m_files.begin())
					return false;
				--it;
				const size_t start = size_t(sector - it->first) * 2048;
				if (start + dest.size() > it->second.size())
					return false;
				std::copy_n(it->second.begin() + start, dest.size(), dest.begin());
				return true;
			};
		}

	private:
		std::map<u32, std::vector<u8>> m_files;
	};
} // namespace GamePanelTest
