// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GamePanels/OnimushaFiles.h"
#include "IPU/mpeg2_vlc.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <numeric>

namespace GamePanels
{
	namespace
	{
		constexpr u32 PACKED = 0x4b5043, LINKED = 0x4b4e494c, PICTURE = 0x334d494f, STILL = 0x6d757069, ARCHIVE = 0x534641;
		constexpr u32 SECTOR = 2048;
		constexpr u32 MOST = 8 << 20; // no file is that large

		/// The bits of a picture, the highest one of each byte first. After the end there are only zeros.
		struct BitReader
		{
			Bytes data;
			size_t at = 0; // in bits

			u32 Peek(u32 count) const
			{
				u64 value = 0;
				for (size_t i = at / 8; i < at / 8 + 5; i++)
					value = value << 8 | (i < data.size() ? data[i] : 0);
				return static_cast<u32>(value >> (40 - at % 8 - count)) & ((1u << count) - 1);
			}
			u32 Take(u32 count)
			{
				const u32 value = Peek(count);
				at += count;
				return value;
			}
			bool Ended() const { return at > data.size() * 8; }
		};

		/// The first number of a block, as the difference to that of the block before.
		int FirstDifference(BitReader& bits, bool chroma)
		{
			const u32 code = bits.Peek(5);
			const DCtab entry = code < 31 ? (chroma ? DCtable.chrom0 : DCtable.lum0)[code] :
								chroma    ? DCtable.chrom1[bits.Peek(10) - 0x3e0] :
											DCtable.lum1[bits.Peek(9) - 0x1f0];
			bits.at += entry.len;
			if (entry.size == 0)
				return 0;
			const int value = bits.Take(entry.size);
			return value >> (entry.size - 1) ? value : value - (1 << entry.size) + 1;
		}

		/// The entry for the next code of a block, or null for a code that there is not.
		const DCTtab* NextCode(const BitReader& bits, bool second_table)
		{
			const u32 code = bits.Peek(16);
			if (code >= 16384 && !second_table)
				return &DCT.next[(code >> 12) - 4];
			if (code >= 1024)
				return second_table ? &DCT.tab0a[(code >> 8) - 4] : &DCT.tab0[(code >> 8) - 4];
			if (code >= 512)
				return second_table ? &DCT.tab1a[(code >> 6) - 8] : &DCT.tab1[(code >> 6) - 8];
			if (code >= 256)
				return &DCT.tab2[(code >> 4) - 16];
			if (code >= 128)
				return &DCT.tab3[(code >> 3) - 16];
			if (code >= 64)
				return &DCT.tab4[(code >> 2) - 16];
			if (code >= 32)
				return &DCT.tab5[(code >> 1) - 16];
			return code >= 16 ? &DCT.tab6[code - 16] : nullptr;
		}

		using Block = std::array<float, 64>;

		/// Reads the rest of a block. False when the data is damaged.
		bool ReadBlock(BitReader& bits, bool second_table, int scale, Block& block)
		{
			constexpr u8 order[64] = {
				0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5, 12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21, 28,
				35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};
			// The standard's matrix for pictures without a predecessor, in the order of the numbers.
			constexpr u8 matrix[64] = {
				8, 16, 16, 19, 16, 19, 22, 22, 22, 22, 22, 22, 26, 24, 26, 27, 27, 27, 26, 26, 26, 26, 27, 27, 27, 29, 29, 29, 34, 34, 34, 29,
				29, 29, 27, 27, 29, 29, 32, 32, 34, 34, 37, 38, 37, 35, 35, 34, 35, 38, 38, 40, 40, 40, 48, 48, 46, 46, 56, 56, 58, 69, 69, 83};
			constexpr int END = 64, ESCAPE = 65;
			for (int i = 1; i < 65; i++)
			{
				const DCTtab* const entry = NextCode(bits, second_table);
				if (!entry || bits.Ended())
					return false;
				bits.at += entry->len;
				if (entry->run == END)
					return true;
				int level = entry->level;
				if (entry->run == ESCAPE)
				{
					i += bits.Take(6);
					level = static_cast<int>(bits.Take(12) ^ 0x800) - 0x800;
				}
				else
				{
					i += entry->run;
					if (bits.Take(1))
						level = -level;
				}
				if (i >= 64)
					return false;
				block[order[i]] = std::clamp(level * scale * matrix[i] / 16, -2048, 2047);
			}
			return false;
		}

		/// From frequencies to values, rows and then columns.
		void Transform(Block& block)
		{
			static const std::array<float, 64> cosines = [] {
				std::array<float, 64> table;
				for (int x = 0; x < 8; x++)
				{
					for (int u = 0; u < 8; u++)
						table[x * 8 + u] = std::cos((2 * x + 1) * u * std::numbers::pi_v<float> / 16) * (u ? .5f : .5f / std::numbers::sqrt2_v<float>);
				}
				return table;
			}();
			const auto pass = [&](int step, int next) {
				for (int line = 0; line < 8; line++)
				{
					float out[8] = {};
					for (int x = 0; x < 8; x++)
					{
						for (int u = 0; u < 8; u++)
							out[x] += cosines[x * 8 + u] * block[line * next + u * step];
					}
					for (int x = 0; x < 8; x++)
						block[line * next + x * step] = out[x];
				}
			};
			pass(1, 8);
			pass(8, 1);
		}
	} // namespace

	Buffer UnpackOnimusha(Bytes file)
	{
		if (file.size() < 16 || (Word(file.data()) & 0xffffff) != PACKED)
			return {file.begin(), file.end()};
		const u32 size = Word(file.data() + 8);
		if (size > MOST)
			return {};
		// A bit for each step: a byte as it is, or some of the last 4096 bytes again. Before the first ones there are zeros.
		constexpr u32 WINDOW = 4096, START = WINDOW - 18;
		Buffer out;
		out.reserve(size + 18);
		size_t at = 16;
		while (out.size() < size)
		{
			if (at >= file.size())
				return {};
			for (u32 flags = file[at++] | 0x100; flags != 1 && out.size() < size; flags >>= 1)
			{
				if (at + (flags & 1 ? 1 : 2) > file.size())
					return {};
				if (flags & 1)
				{
					out.push_back(file[at++]);
					continue;
				}
				const u32 place = file[at] | (file[at + 1] & 0xf0) << 4, count = (file[at + 1] & 15) + 3;
				at += 2;
				// The place counts in a ring that the output goes round in.
				const u32 back = (static_cast<u32>(out.size()) + START - place + WINDOW - 1) % WINDOW + 1;
				for (u32 i = 0; i < count; i++)
					out.push_back(back <= out.size() ? out[out.size() - back] : 0);
			}
		}
		out.resize(size);
		return out;
	}

	Buffer PartOfOnimusha(Bytes file, u32 number)
	{
		constexpr u32 HEAD = 8, ENTRY = 16;
		if (file.size() < HEAD || Word(file.data()) != LINKED)
			return {};
		const u32 count = file[4];
		if (file.size() < HEAD + count * ENTRY)
			return {};
		for (u32 i = 0; i < count; i++)
		{
			const u8* const entry = file.data() + HEAD + i * ENTRY;
			const u32 at = Word(entry + 4), size = Word(entry + 8);
			if (Word(entry) == number)
				return at <= file.size() && size <= file.size() - at ? UnpackOnimusha(file.subspan(at, size)) : Buffer();
		}
		return {};
	}

	bool PublishOnimushaPicture(Bytes file, u32 which, const char* name, const Publish& publish, u32 set)
	{
		constexpr u32 HEAD = 16, ENTRY = 16;
		if (file.size() < HEAD || Word(file.data()) != PICTURE)
			return false;
		const u32 pictures = file[11], palettes = file[12];
		if (which >= pictures || palettes == 0 || file.size() < HEAD + (pictures + palettes) * ENTRY)
			return false;
		const auto part = [&](u32 number) -> Bytes {
			const u8* const entry = file.data() + HEAD + number * ENTRY;
			const u32 at = Word(entry), size = Word(entry + 4);
			return at <= file.size() && size <= file.size() - at ? file.subspan(at, size) : Bytes();
		};
		// The size as powers of two, and the GS's number for the form.
		const u8* const entry = file.data() + HEAD + which * ENTRY;
		const u32 wide = entry[8], high = entry[9], form = entry[10];
		if (wide > 10 || high > 10 || (form != 0x13 && form != 0x14))
			return false;
		const Texture texture = {name, 1 << wide, 1 << high, form == 0x13 ? 8 : 4, Layout::Linear, 0, 0};
		const Bytes colours = part(pictures + std::min(which, palettes - 1));
		const size_t skipped = set * 16 * sizeof(u32);
		return skipped <= colours.size() && Decode(texture, part(which), colours.subspan(skipped), publish);
	}

	bool PublishOnimushaStill(Bytes file, const char* name, const Publish& publish)
	{
		constexpr u32 HEAD = 16;
		if (file.size() <= HEAD || Word(file.data()) != STILL)
			return false;
		const int width = Word(file.data() + 8) & 0xffff, height = Word(file.data() + 8) >> 16;
		if (width == 0 || height == 0 || width > 1024 || height > 1024 || width % 16 || height % 16)
			return false;
		BitReader bits{file.subspan(HEAD)};
		// Bits 0 and 1 are for finer first numbers, bit 2 for a bit in front of each block of 16, 4 and 6 for other orders, 7 for the older
		// form. The games use none of them.
		const u32 flags = bits.Take(8);
		if (flags & ~0x20u)
			return false;
		const bool second_table = flags & 0x20;

		std::vector<u32> image(static_cast<size_t>(width) * height);
		int last[3] = {128, 128, 128}; // the first numbers of the block before, for brightness and the two colours
		int scale = 2;
		for (int top = 0; top < height; top += 16)
		{
			for (int left = 0; left < width; left += 16)
			{
				if ((top || left) && !bits.Take(1))
					return false;
				if (!bits.Take(1))
				{
					if (!bits.Take(1))
						return false;
					scale = bits.Take(5) * 2;
				}
				Block blocks[6] = {};
				for (int i = 0; i < 6; i++)
				{
					int& before = last[std::max(i - 3, 0)];
					before += FirstDifference(bits, i >= 4);
					blocks[i][0] = before * 8;
					if (!ReadBlock(bits, second_table, scale, blocks[i]))
						return false;
					Transform(blocks[i]);
				}
				for (int y = 0; y < 16; y++)
				{
					for (int x = 0; x < 16; x++)
					{
						const float light = 1.164f * (blocks[y / 8 * 2 + x / 8][y % 8 * 8 + x % 8] - 16);
						const float blue = blocks[4][y / 2 * 8 + x / 2] - 128, red = blocks[5][y / 2 * 8 + x / 2] - 128;
						const auto byte = [](float value) { return static_cast<u32>(std::clamp(value + .5f, 0.f, 255.f)); };
						image[(top + y) * width + left + x] = 0xff000000 | byte(light + 1.594f * red) << 16 |
															  byte(light - .391f * blue - .8125f * red) << 8 | byte(light + 2.016f * blue);
					}
				}
			}
		}
		return publish(name, width, height, -1, image);
	}

	Buffer OnimushaArchive::File(u32 number) const
	{
		const size_t entry = 8 + size_t(number) * 8;
		if (entry + 8 > m_list.size() || Word(m_list.data()) != ARCHIVE)
			return {};
		const u32 at = Word(&m_list[entry]), size = Word(&m_list[entry + 4]);
		if (size == 0 || size > MOST || at % SECTOR)
			return {};
		Buffer file(size);
		return m_read(m_sector + at / SECTOR, file) ? UnpackOnimusha(file) : Buffer();
	}

	u32 OnimushaArchive::Place(u32 number) const
	{
		const size_t entry = 8 + size_t(number) * 8;
		return entry + 8 > m_list.size() ? 0 : Word(&m_list[entry]);
	}

	bool PublishOnimushaIcons(const OnimushaArchive& archive, std::span<const u16> files, const char* name, const Publish& publish)
	{
		constexpr int width = ONIMUSHA_ICON_COLUMNS * ONIMUSHA_ICON_WIDTH;
		const int rows = (static_cast<int>(files.size()) + ONIMUSHA_ICON_COLUMNS - 1) / ONIMUSHA_ICON_COLUMNS;
		std::vector<u32> sheet(static_cast<size_t>(width) * rows * ONIMUSHA_ICON_HEIGHT);
		std::vector<size_t> order(files.size());
		std::iota(order.begin(), order.end(), size_t(0));
		std::ranges::sort(order, {}, [&](size_t i) { return archive.Place(files[i]); });
		for (const size_t i : order)
		{
			const size_t left = i % ONIMUSHA_ICON_COLUMNS * ONIMUSHA_ICON_WIDTH, top = i / ONIMUSHA_ICON_COLUMNS * ONIMUSHA_ICON_HEIGHT;
			const Publish keep = [&](const char*, int wide, int high, int, const std::vector<u32>& pixels) {
				if (wide != 256 || high != 128)
					return false;
				for (int y = 0; y < ONIMUSHA_ICON_HEIGHT; y++)
				{
					for (int x = 0; x < ONIMUSHA_ICON_WIDTH; x++)
					{
						const u32 pixel = pixels[(y + ONIMUSHA_ICON_TOP) * wide + x + ONIMUSHA_ICON_LEFT];
						const u32 red = pixel >> 16 & 255, green = pixel >> 8 & 255, blue = pixel & 255, light = std::max({red, green, blue, 1u});
						sheet[(top + y) * width + left + x] = light << 24 | red * 255 / light << 16 | green * 255 / light << 8 | blue * 255 / light;
					}
				}
				return true;
			};
			if (!PublishOnimushaPicture(archive.File(files[i]), 0, name, keep))
				return false;
		}
		return publish(name, width, rows * ONIMUSHA_ICON_HEIGHT, -1, sheet);
	}
} // namespace GamePanels
