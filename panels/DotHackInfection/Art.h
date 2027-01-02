// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+
#pragma once

#include "panels/DotHackInfection/Faces.h"
#include <algorithm>
#include <zlib.h>

// US Part 1. All artwork comes from the currently mounted disc. Coordinates
// follow ccFacePanel, ccMenuCtrl and the CCS format described by piney_apples.
namespace GamePanels::DotHack
{
	namespace Hud
	{
		struct Member
		{
			u32 sector, compressed, size, crc;
		};

		// Individual gzip members in DATA/DATA.BIN. Check the expected trailer
		// before expanding. zlib also verifies the CRC during inflation.
		inline Buffer Load(const SectorReader& read, Member m)
		{
			// Sizes are from the table below, never from disc headers.
			if (!read || m.compressed < 18 || m.compressed > 2 * 1024 * 1024 || !m.size || m.size > 4 * 1024 * 1024)
				return {};
			Buffer sectors((m.compressed + 2047) / 2048 * 2048);
			if (!read(m.sector, sectors) || Word(sectors.data() + m.compressed - 8) != m.crc ||
				Word(sectors.data() + m.compressed - 4) != m.size)
				return {};
			Buffer data(m.size);
			z_stream stream{};
			stream.next_in = sectors.data();
			stream.avail_in = m.compressed;
			stream.next_out = data.data();
			stream.avail_out = m.size;
			if (inflateInit2(&stream, MAX_WBITS + 16) != Z_OK)
				return {};
			const int result = inflate(&stream, Z_FINISH);
			inflateEnd(&stream);
			if (result != Z_STREAM_END || stream.total_in != m.compressed || stream.total_out != m.size)
				return {};
			return data;
		}

		// CCS textures in these members are linear, bottom row first. Crop
		// once on the art thread. The draw loop only refers to picture names.
		struct Sheet
		{
			Bytes data;
			const Publish& publish;
			int clut, pixels, width, height, bits = 8;
			bool valid() const
			{
				if (!publish || clut < 0 || pixels < 0 || width < 1 || width > 512 || height < 1 || height > 512 ||
					(bits != 4 && bits != 8))
					return false;
				const u32 bytes = (width * height * bits + 7) / 8;
				return clut + (4u << bits) <= data.size() && pixels + bytes <= data.size();
			}
			u32 at(int x, int y) const
			{
				const int offset = (height - 1 - y) * width + x;
				const int idx = bits == 8 ? data[pixels + offset] :
					(data[pixels + offset / 2] >> (4 * (offset & 1))) & 15;
				const u8* rgba = data.data() + clut + idx * 4;
				const u32 alpha = std::min(255, (rgba[3] * 255 + 64) / 128);
				return alpha << 24 | rgba[0] << 16 | rgba[1] << 8 | rgba[2];
			}
			bool cut(const std::string& key, int x, int y, int w, int h, bool flip = false) const
			{
				if (!valid() || x < 0 || y < 0 || w < 1 || h < 1 || w > width - x || h > height - y)
					return false;
				std::vector<u32> out(w * h);
				for (int row = 0; row < h; ++row)
					for (int col = 0; col < w; ++col)
						out[row * w + col] = at(x + (flip ? w - 1 - col : col), y + row);
				return publish(key.c_str(), w, h, -1, out);
			}
		};

		// The Default Map draws trees and rocks from the top two rows
		// of the terrain-specific sheet. Keep the game's subdued opacity.
		inline bool Scenery(const Sheet& field, const std::string& id)
		{
			constexpr int w = 160, h = 30;
			if (!field.valid() || field.width < 96 + w || field.height < h)
				return false;
			std::vector<u32> out(w * h);
			for (int y = 0; y < h; ++y)
				for (int x = 0; x < w; ++x)
				{
					const u32 colour = field.at(96 + x, y);
					const u32 alpha = ((colour >> 24) * 44 + 64) / 128;
					out[y * w + x] = (alpha << 24) | (colour & 0xffffff);
				}
			return field.publish(("dh-scenery-" + id).c_str(), w, h, -1, out);
		}

		inline bool Lettering(Bytes data, const Publish& publish)
		{
			if (data.size() != 33164)
				return false;
			Sheet font{data, publish, 0x110, 0x174, 256, 256, 4};
			for (int c = 33; c <= 126; ++c)
			{
				const int n = c - 32;
				if (!font.cut("dh-type-" + std::to_string(c), n % 16 * 12, n / 16 * 16, 12, 16))
					return false;
				if (c <= '9' && !font.cut("dh-num-" + std::to_string(c),
						128 + n % 12 * 10, 96 + n / 12 * 12, 10, 12))
					return false;
			}
			return font.cut("dh-delta", 180, 80, 12, 16);
		}

		inline bool Interface(Bytes data, const Publish& publish)
		{
			if (data.size() != 142988)
				return false;
			Sheet ui{data, publish, 0x10610, 0x10a34, 256, 256};
			Sheet icon{data, publish, 0x1d0, 0x5f4, 128, 512};
			for (int i : {0, 1, 2, 3, 4, 5, 6, 20, 21, 22})
				if (!icon.cut("dh-status-" + std::to_string(i), (i % 4) * 32, (i / 4) * 32, 32, 32))
					return false;
			// Element emblems are fourteen pixels wide on the status sheet,
			// in the same order as the six resistances on Equipment.
			for (int i = 0; i < 6; ++i)
				if (!icon.cut("dh-element-" + std::to_string(i), i * 14, 320, 14, 16))
					return false;
			for (int i = 0; i < 39; ++i)
				if (!ui.cut("dh-tab-" + std::to_string(i), i % 28 * 9, 32 + i / 28 * 16, 9, 16))
					return false;
			for (int i = 1; i <= 9; ++i)
				if (!ui.cut("dh-window-" + std::to_string(i), i * 14, 0, 14, 16))
					return false;
			return ui.cut("dh-top", 64, 192, 90, 44) && ui.cut("dh-base", 154, 192, 90, 44) &&
				ui.cut("dh-name", 64, 96, 16, 24) && ui.cut("dh-fade", 80, 96, 16, 24) &&
				ui.cut("dh-band", 16, 96, 16, 24) && ui.cut("dh-end", 40, 96, 8, 24) &&
				ui.cut("dh-hp", 0, 128, 26, 16) && ui.cut("dh-sp", 0, 144, 26, 16) &&
				ui.cut("dh-track", 32, 128, 32, 16) && ui.cut("dh-edge", 82, 128, 2, 16) &&
				ui.cut("dh-l", 76, 128, 8, 16, true) && ui.cut("dh-mid", 68, 128, 8, 16) &&
				ui.cut("dh-r", 76, 128, 8, 16) && ui.cut("dh-pointer", 160, 48, 16, 16) &&
				ui.cut("dh-sel0", 96, 96, 16, 20) && ui.cut("dh-sel1", 112, 96, 16, 20) &&
				ui.cut("dh-sel2", 128, 96, 16, 20) && ui.cut("dh-tri", 16, 64, 16, 16) &&
				ui.cut("dh-square", 32, 64, 16, 16) &&
				ui.cut("dh-select", 64, 237, 48, 11);
		}

		inline bool Backdrop(Bytes data, const Publish& publish)
		{
			if (data.size() != 66892)
				return false;
			const Sheet world{data, publish, 0x110, 0x534, 256, 256};
			// The game's wide area card is packed onto two rows. Keep the
			// corner ornaments at their natural proportions on the 4:3 screen.
			const auto card = [&](int x, int y) {
				return x < 256 ? world.at(x, y) : world.at(x - 256, y + 128);
			};
			std::vector<u32> image(400 * 300);
			for (int y = 0; y < 300; ++y)
			{
				const int edge = std::min(y, 299 - y);
				const int weight = std::clamp((113 - edge) * 4, 0, 256);
				for (int x = 0; x < 400; ++x)
				{
					const u32 end = card(x, y < 150 ? std::min(y, 119) : std::max(0, y - 180));
					const u32 middle = card(82 + x * 220 / 400, 6 + y * 105 / 300);
					u32 pixel = 0xff000000u;
					for (int c = 0; c <= 16; c += 8)
					{
						const int a = ((end >> c) & 255) * (end >> 24) / 255;
						const int b = ((middle >> c) & 255) * 5 / 8;
						pixel |= static_cast<u32>((a * weight + b * (256 - weight)) / 256) << c;
					}
					image[y * 400 + x] = pixel;
				}
			}
			return publish("dh-world", 400, 300, -1, image);
		}

		inline bool Logo(Bytes data, const Publish& publish)
		{
			if (data.size() != 49492)
				return false;
			const Sheet load{data, publish, 0x3d18, 0x413c, 256, 128};
			// The loading screen draws this highlight additively over black.
			std::vector<u32> title(142 * 47);
			for (int y = 0; y < 47; ++y)
				for (int x = 0; x < 142; ++x)
				{
					const u32 raw = load.at(18 + x, y);
					const u32 value = raw & 0xffffff;
					const u32 alpha = std::max({value >> 16, (value >> 8) & 255, value & 255});
					title[y * 142 + x] = (alpha << 24) | value;
				}
			return publish("dh-logo", 142, 47, -1, title);
		}
	}

	inline bool DiscArt(const SectorReader& read, s32, const Publish& publish)
	{
		if (!read || !publish)
			return false;
		// A different layout or an unreadable disc keeps the procedural page.
		auto letters = Hud::Load(read, {12464, 4890, 33164, 0x28bbbf0e});
		auto windows = Hud::Load(read, {12558, 27961, 142988, 0x54287f08});
		if (letters.empty() || windows.empty() ||
			!Hud::Lettering(letters, publish) || !Hud::Interface(windows, publish))
			return false;
		auto world = Hud::Load(read, {12475, 35846, 66892, 0x43770520});
		if (!world.empty() && !Hud::Backdrop(world, publish))
			return false;
		if (auto a = Hud::Load(read, {12468, 12787, 49492, 0x3bd6e322}); !a.empty() &&
			!Hud::Logo(a, publish))
			return false;
		auto faces = Hud::Load(read, {21945, 105717, 333964, 0x0943ba46});
		if (!faces.empty() && !Faces(faces, publish))
			return false;
		// Shared cursor and cartography. These are the base textures alone.
		// Exploration, position, terrain and entrance come from the live frame.
		if (auto a = Hud::Load(read, {12493, 260, 1612, 0x3ac616c6}); !a.empty())
		{
			Hud::Sheet cursor{a, publish, 0x110, 0x534, 16, 16};
			if (!cursor.cut("dh-arrow", 0, 0, 16, 16))
				return false;
		}
		// WORLD::Init selects the field map by terrain ID, not file order.
		// Type 4 has no field. The arrow is identical in all ten palettes.
		struct Atlas { int type; Hud::Member member; int palette; };
		constexpr Atlas fields[] = {
			{0, {45824, 793133, 1405696, 0xea1d326f}, 0xbb58c},
			{1, {46966, 874903, 1518332, 0x1ac4edb5}, 0xc1928},
			{2, {48205, 1017620, 1828800, 0xc267afb3}, 0x100d84},
			{3, {49610, 872152, 1674156, 0x496d67d9}, 0xdfe38},
			{5, {50842, 1031382, 1824668, 0xbadfe1d6}, 0xf71c8},
			{6, {52410, 753634, 1343024, 0xd808dc08}, 0xb730c},
			{7, {53913, 1057240, 1779124, 0x9190049b}, 0xf7a50},
			{8, {55742, 979703, 1846664, 0xc82f6e00}, 0x122364},
			{9, {57472, 1022764, 1815752, 0x48d07e40}, 0x109a44},
			{10, {59243, 958675, 1631424, 0x4470d453}, 0xc3fa4},
		};
		bool arrow = false;
		for (const auto& atlas : fields)
		{
			auto a = Hud::Load(read, atlas.member);
			if (a.empty())
				continue;
			Hud::Sheet field{a, publish, atlas.palette, atlas.palette + 0x424, 256, 256};
			const auto id = std::to_string(atlas.type);
			if (!Hud::Scenery(field, id) ||
				!field.cut("dh-stairs-" + id, 96, 12, 18, 18) ||
				!field.cut("dh-portal-" + id, 80, 0, 16, 16) ||
				!field.cut("dh-spring-" + id, 185, 13, 18, 18) ||
				(!arrow && !field.cut("dh-go", 81, 65, 12, 15)))
				return false;
			arrow = true;
		}
		if (auto a = Hud::Load(read, {60893, 1163857, 4033996, 0xafb9880b}); !a.empty())
		{
			Hud::Sheet map{a, publish, 0x3b8550, 0x3b8974, 256, 256};
			if (!map.cut("dh-scroll", 0, 0, 224, 224))
				return false;
		}
		if (auto a = Hud::Load(read, {39776, 1310295, 3257316, 0x9b0ec4fb}); !a.empty())
		{
			Hud::Sheet town{a, publish, 0x237ca8, 0x2380cc, 256, 256};
			if (!town.cut("dh-town-1", 0, 0, 140, 256))
				return false;
		}
		if (auto a = Hud::Load(read, {41066, 1228697, 2775488, 0xda936175}); !a.empty())
		{
			Hud::Sheet town{a, publish, 0x1c95c4, 0x1c99e8, 256, 256};
			if (!town.cut("dh-town-2", 0, 0, 140, 256))
				return false;
		}
		return true;
	}
}
