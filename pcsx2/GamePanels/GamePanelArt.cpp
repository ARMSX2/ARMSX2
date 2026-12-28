// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GamePanels/Panel.h"

#include "GS/GSTables.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <zlib.h>

namespace GamePanels
{
	u32 Checksum(Bytes bytes, u32 seed)
	{
		return crc32(seed, bytes.data(), static_cast<uInt>(bytes.size()));
	}

	u32 Follow(Bytes memory, const Place& place)
	{
		u64 from = place.pointer;
		for (int step = 0; step < place.steps; step++)
		{
			if (from > memory.size() || memory.size() - from < sizeof(u32))
				return 0;
			from = Word(memory.data() + from);
			if (from < 0x100000 || (from & 3))
				return 0;
		}
		return static_cast<u32>(from);
	}

	Buffer Read(const SectorReader& read, const Extent& extent)
	{
		Buffer bytes(extent.size);
		if (!read(extent.sector, bytes) || Checksum(bytes) != extent.crc)
			return {};
		return bytes;
	}

	bool PublishLetters(const Publish& publish, const char* name, int width, int height, const std::vector<u32>& image,
		const std::vector<Letter>& letters)
	{
		return PublishNumbers(publish, (std::string(name) + " letters").c_str(), letters) && publish(name, width, height, -1, image);
	}

	bool PublishTim2(std::span<const u8> data, const char* name, const Publish& publish)
	{
		// The file's header can take up as much as a line of the cache, and so can that of the picture.
		constexpr u32 magic = 0x324d4954;
		const u32 start = data.size() > 0x10 && data[5] ? 0x80 : 0x10;
		if (data.size() < start + 0x30 || Word(data.data()) != magic)
			return false;
		const u8* const p = data.data() + start;
		const u32 pixels = Word(p + 8), header = Word(p + 12) & 0xffff, at = start + header;
		const int width = Word(p + 20) & 0xffff, height = Word(p + 20) >> 16;
		if (width > 1024 || height > 1024 || at > data.size() || pixels > data.size() - at)
			return false;
		const Texture texture = {name, width, height, p[19] == 5 ? 8 : 4, Layout::Linear, 0, 0};
		return Decode(texture, data.subspan(at, pixels), data.subspan(at + pixels), publish);
	}

	DiscFile FindFile(const SectorReader& read, std::string_view path)
	{
		// ISO 9660. The volume's description has the entry of the root directory in it.
		constexpr u32 sector = 2048, description = 16, root = 156, most = 1 << 20;
		Buffer bytes(sector);
		if (!read(description, bytes) || std::memcmp(bytes.data() + 1, "CD001", 5))
			return {};
		DiscFile found{Word(bytes.data() + root + 2), Word(bytes.data() + root + 10)};
		while (!path.empty())
		{
			const std::string_view name = path.substr(0, path.find('/'));
			path.remove_prefix(std::min(path.size(), name.size() + 1));
			if (found.size > most)
				return {};
			bytes.resize((found.size + sector - 1) / sector * sector);
			if (!read(found.sector, bytes))
				return {};
			found = {};
			for (size_t at = 0; at + 34 < bytes.size() && !found.sector;)
			{
				const u8* entry = bytes.data() + at;
				// An entry does not go over the end of a sector.
				if (!entry[0])
				{
					at = (at / sector + 1) * sector;
					continue;
				}
				const std::string_view here(reinterpret_cast<const char*>(entry) + 33, std::min<size_t>(entry[32], bytes.size() - at - 33));
				if (here.substr(0, here.find(';')) == name)
					found = {Word(entry + 2), Word(entry + 10)};
				at += entry[0];
			}
			if (!found.sector)
				return {};
		}
		return found;
	}

	std::vector<AfsFile> AfsFiles(const SectorReader& read, std::string_view path)
	{
		const DiscFile archive = FindFile(read, path);
		constexpr u32 sector = 2048, limit = 8192;
		Buffer table(8);
		if (!archive.sector || archive.size < table.size() || !read(archive.sector, table) || std::memcmp(table.data(), "AFS\0", 4))
			return {};
		const u32 count = Word(table.data() + 4);
		if (!count || count > limit || 16 + count * 8 > archive.size || archive.sector > ~0u - (archive.size - 1) / sector)
			return {};
		table.resize(16 + count * 8);
		if (!read(archive.sector, table))
			return {};
		// The name directory follows the file data. Its address is after the list or just before the first file.
		const u32 first = Word(&table[8]);
		if (first < table.size() || first % sector || first > archive.size)
			return {};
		constexpr u32 row = 48;
		Buffer tail(sector);
		const u8* info = &table[8 + count * 8];
		if (!Word(info))
		{
			if (!read(archive.sector + first / sector - 1, tail))
				return {};
			info = &tail[sector - 8];
		}
		const u32 names = Word(info);
		if (names < first || names % sector || names > archive.size || count * row > archive.size - names || Word(info + 4) != count * row)
			return {};
		Buffer directory(count * row);
		if (!read(archive.sector + names / sector, directory))
			return {};
		std::vector<AfsFile> files(count);
		for (u32 i = 0; i < count; i++)
		{
			const u32 offset = Word(&table[8 + i * 8]), size = Word(&table[12 + i * 8]);
			if (!size)
				continue;
			if (offset < first || offset % sector || offset > names || size > names - offset)
				return {};
			const char* name = reinterpret_cast<const char*>(&directory[i * row]);
			files[i] = {archive.sector + offset / sector, size, std::string(name, std::find(name, name + 32, '\0'))};
		}
		return files;
	}

	int Position(int x, int y, int width, int depth)
	{
		const int page_width = depth >= 16 ? 64 : 128;
		const int page_height = 65536 / depth / page_width;
		const int page = (y / page_height) * std::max(1, width / page_width) + x / page_width;
		switch (depth)
		{
			case 4:
				return (page * 32 + blockTable4.lookup(x / 32, y / 16)) * 512 + columnTable4[y % 16][x % 32];
			case 8:
				return (page * 32 + blockTable8.lookup(x / 16, y / 16)) * 256 + columnTable8[y % 16][x % 16];
			case 16:
				return (page * 32 + blockTable16.lookup(x / 16, y / 8)) * 128 + columnTable16[y % 8][x % 16];
			default:
				return (page * 32 + blockTable32.lookup(x / 8, y / 8)) * 64 + columnTable32[y % 8][x % 8];
		}
	}

	namespace
	{
		constexpr int PAGE_WIDTH = 64; // of 32-bit pixels

		bool IsTop(const Texture& t) { return t.layout == Layout::HighTop || t.layout == Layout::HighTopLocal; }
		bool IsHigh(const Texture& t) { return t.layout == Layout::High || t.layout == Layout::HighHalf || IsTop(t); }
		bool PaletteInGraphics(const Texture& t)
		{
			return t.layout == Layout::Local || t.layout == Layout::HighHalf || t.layout == Layout::HighTopLocal;
		}
		bool IsUpload(const Texture& t) { return t.layout == Layout::Upload || t.layout == Layout::Upload32; }
		bool IsPages(const Texture& t) { return t.layout == Layout::Pages || t.layout == Layout::Sheet; }

		/// Pages of 4 bits that are not used to the bottom. They are sent under each other, each as the left part of a page of 32 bits.
		bool IsCutPages(const Texture& t)
		{
			return t.layout == Layout::Upload32 && t.depth == 4 && t.width % 128 == 0 && t.height < 128 && t.width > t.height;
		}

		/// The indices from one row to the next. The transfer that carries an Upload texture is at least one block of GS
		/// memory wide, which is 32 indices of 4 bits or 16 of 8.
		int RowLength(const Texture& t)
		{
			if (t.layout == Layout::Sheet)
				return (t.width + 127) / 128 * 128;
			return IsUpload(t) ? std::max(128 / t.depth, t.width) : std::max(t.stride, t.width);
		}

		size_t PixelBytes(const Texture& t)
		{
			if (IsPages(t))
			{
				// 8 KiB each, 128 indices wide.
				const int height = t.depth == 8 ? 64 : 128;
				return size_t((t.width + 127) / 128) * ((t.height + height - 1) / height) * 8192;
			}
			return size_t(RowLength(t)) * t.height * (IsHigh(t) ? 32 : t.depth) / 8;
		}

		// The width of a palette where it is a picture of its own.
		int PaletteWidth(const Texture& t) { return t.depth == 8 ? 16 : 8; }

		size_t PaletteBytes(const Texture& t)
		{
			// Between the rows of a palette sent as part of a wider picture lie other palettes.
			if (t.depth == 32)
				return 0;
			const int width = PaletteWidth(t), rows = (1 << t.depth) / width;
			return t.layout == Layout::Pages ? ((rows - 1) * PAGE_WIDTH + width) * 4 : size_t(4) << t.depth;
		}
	} // namespace

	bool Decode(const Texture& t, Bytes pixels, Bytes palette, const Publish& publish, int tile)
	{
		if (palette.size() < PaletteBytes(t) || pixels.size() < PixelBytes(t))
			return false;

		// An alpha of 128 is opaque.
		const auto colour = [](const u8* c) { return (std::min(255u, c[3] * 2u) << 24) | (c[0] << 16) | (c[1] << 8) | c[2]; };
		if (t.depth == 32)
		{
			std::vector<u32> image(t.width * t.height);
			for (int i = 0; i < static_cast<int>(image.size()); i++)
				image[i] = colour(pixels.data() + (i / t.width * RowLength(t) + i % t.width) * 4);
			return publish(t.name, t.width, t.height, tile, image);
		}

		const int colours = 1 << t.depth;
		std::array<u32, 256> table;
		for (int i = 0; i < colours; i++)
		{
			// In a palette of 256 the GS swaps the second and the third 8 of every 32 colours.
			int from = colours == 256 && t.layout != Layout::Indexed ? (i & ~24) | ((i & 8) << 1) | ((i & 16) >> 1) : i;
			const int stride = PaletteWidth(t);
			if (PaletteInGraphics(t))
				from = Position(from % stride, from / stride, stride, 32);
			else if (t.layout == Layout::Pages)
				from = from / stride * PAGE_WIDTH + from % stride;
			table[i] = colour(palette.data() + from * 4);
		}

		// The game sends an Upload texture as a picture of half the width and half the height with four indices to a
		// pixel, and an Upload32, a Pages or a Sheet texture as a 32-bit picture. sent[] gives the place in the file of each
		// such pixel of GS memory.
		const int width = RowLength(t);
		const bool cut = IsCutPages(t);
		const int sent_width = IsPages(t) ? PAGE_WIDTH : cut ? t.height / 2 : width / 2;
		const int sent_depth = t.layout == Layout::Upload ? t.depth * 4 : 32;
		const int group = sent_depth / t.depth; // indices to a pixel
		constexpr int NOT_SENT = -1;
		std::vector<int> sent;
		if (IsUpload(t) || IsPages(t))
		{
			const int count = static_cast<int>(PixelBytes(t) * 8 / sent_depth);
			sent.resize(cut ? width / 128 * PAGE_WIDTH * 32 : count, NOT_SENT);
			for (int i = 0; i < count; i++)
			{
				const size_t at = Position(i % sent_width, i / sent_width, cut ? PAGE_WIDTH : sent_width, sent_depth);
				if (at >= sent.size())
					return false;
				sent[at] = i;
			}
		}

		std::vector<u32> image(t.width * t.height);
		for (int y = 0; y < t.height; y++)
		{
			for (int x = 0; x < t.width; x++)
			{
				int p = y * width + x;
				if (t.layout != Layout::Linear && t.layout != Layout::Indexed)
					p = Position(x, y, width, IsHigh(t) ? 32 : t.depth);
				if (!sent.empty())
				{
					if (static_cast<size_t>(p / group) >= sent.size() || sent[p / group] == NOT_SENT)
						return false;
					p = sent[p / group] * group + p % group;
				}
				const size_t byte = IsHigh(t) ? p * 4 + 3 : p * t.depth / 8;
				if (byte >= pixels.size())
					return false;
				const int half = IsHigh(t) ? IsTop(t) : p & 1;
				image[y * t.width + x] = table[t.depth == 4 ? pixels[byte] >> (4 * half) & 15 : pixels[byte]];
			}
		}
		return publish(t.name, t.width, t.height, tile, image);
	}

	Buffer InGraphics(Bytes sent, int width)
	{
		// Whole pages, as the last rows can be in any part of theirs.
		constexpr size_t page = 8192;
		Buffer memory((sent.size() + page * width / 64 - 1) / (page * width / 64) * (page * width / 64));
		for (int i = 0; i < static_cast<int>(sent.size() / 4); i++)
			std::memcpy(memory.data() + Position(i % width, i / width, width, 32) * 4, sent.data() + i * 4, 4);
		return memory;
	}

	Parts AllParts(Game game)
	{
		const Panel* panel = FindPanel(game);
		if (!panel)
			return 0;
		const Parts textures = ((1u << (panel->memory.size() + (panel->icons ? 1 : 0))) - 1) * (DISC_PART << 1);
		return textures | (panel->disc || !panel->pictures.empty() ? DISC_PART : 0) | (panel->lasting ? LASTING_PART : 0);
	}

	Snapshot::Snapshot(const Texture& texture, Parts part)
		: texture(texture)
		, part(part)
		, pixels(PixelBytes(texture))
		, palette(PaletteBytes(texture))
	{
	}

	std::vector<Snapshot> TexturesInMemory(Game game, Parts wanted)
	{
		std::vector<Snapshot> shots;
		if (const Panel* panel = FindPanel(game))
		{
			Parts part = DISC_PART;
			for (const Texture& texture : panel->memory)
			{
				part <<= 1;
				if (wanted & part)
					shots.emplace_back(texture, part);
			}
			// The icons are one part, as none of them comes or goes on its own.
			part <<= 1;
			for (int i = 0; panel->icons && (wanted & part) && i < panel->icons->count; i++)
			{
				const Icons& icons = *panel->icons;
				Texture icon{"marks", ICON_SIZE, ICON_SIZE, 4, icons.layout, {icons.table + i * 4, 0, icons.steps}, 0};
				icon.tile = i;
				icon.find = icons.find;
				shots.emplace_back(icon, part);
			}
		}
		return shots;
	}

	namespace
	{
		bool PixelsInGraphics(const Texture& t) { return t.layout == Layout::Local || IsHigh(t); }

		bool Copy(Bytes memory, const Place& place, Buffer& to)
		{
			u64 from = Follow(memory, place);
			if (!from && place.steps)
				return false;
			from += place.address;
			if (from > memory.size() || memory.size() - from < to.size())
				return false;
			std::copy_n(memory.begin() + from, to.size(), to.begin());
			return true;
		}
	} // namespace

	bool NeedsGraphicsMemory(const std::vector<Snapshot>& shots)
	{
		return std::any_of(shots.begin(), shots.end(), [](const Snapshot& shot) { return PixelsInGraphics(shot.texture); });
	}

	void CaptureMain(std::vector<Snapshot>& shots, Bytes memory)
	{
		for (Snapshot& shot : shots)
		{
			if (shot.texture.drawing)
			{
				shot.captured = shot.texture.drawing->gather(memory, shot.pixels);
				continue;
			}
			if (shot.texture.find)
			{
				shot.captured = shot.texture.find(memory, shot.texture);
				if (!shot.captured)
					continue;
				shot.pixels.resize(PixelBytes(shot.texture));
				shot.palette.resize(PaletteBytes(shot.texture));
			}
			if (!PixelsInGraphics(shot.texture))
				shot.captured &= Copy(memory, shot.texture.pixels, shot.pixels);
			if (!PaletteInGraphics(shot.texture))
				shot.captured &= Copy(memory, shot.texture.palette, shot.palette);
		}
	}

	void CaptureGraphics(std::vector<Snapshot>& shots, Bytes memory)
	{
		for (Snapshot& shot : shots)
		{
			if (PixelsInGraphics(shot.texture))
				shot.captured &= Copy(memory, shot.texture.pixels, shot.pixels);
			if (PaletteInGraphics(shot.texture))
				shot.captured &= Copy(memory, shot.texture.palette, shot.palette);
		}
	}

	Parts PublishTextures(const std::vector<Snapshot>& shots, const Publish& publish)
	{
		Parts published = 0;
		for (const Snapshot& shot : shots)
		{
			const Texture& t = shot.texture;
			bool matches = false;
			if (!shot.captured)
				continue;
			if (t.drawing)
			{
				if (t.drawing->draw(shot.pixels, publish))
					published |= shot.part;
				continue;
			}
			if (t.find && !t.pixel_crc)
				matches = true;
			else if (IsUpload(t))
				matches = Checksum(shot.palette, Checksum(shot.pixels)) == t.pixel_crc;
			else if (IsHigh(t))
			{
				// Only the top byte, or a half of it, is this texture's. The game keeps other pictures in the rest.
				// One that is found can be in main memory as well, so its checksum is that of its rows.
				Buffer plane(shot.pixels.size() / 4);
				const u8 bits = t.layout == Layout::High ? 0xff : IsTop(t) ? 0xf0 : 0xf;
				for (int i = 0; i < static_cast<int>(plane.size()); i++)
				{
					const size_t from = t.find ? Position(i % t.width, i / t.width, t.width, 32) : i;
					if (from < plane.size())
						plane[i] = shot.pixels[4 * from + 3] & bits;
				}
				matches = Checksum(plane) == t.pixel_crc && Checksum(shot.palette) == t.palette_crc;
			}
			else
				matches = Checksum(shot.pixels) == t.pixel_crc && Checksum(shot.palette) == t.palette_crc;

			if (!matches)
				continue;
			if (!Decode(t, shot.pixels, shot.palette, publish, t.tile))
				break;
			published |= shot.part;
		}
		return published;
	}

	bool PublishDisc(Game game, const SectorReader& read, const Publish& publish, s32 scene, Parts parts)
	{
		const Panel* panel = FindPanel(game);
		if (!panel || !(AllParts(game) & parts))
			return false;
		if (parts & DISC_PART)
		{
			if (panel->disc && !panel->disc(read, scene, publish))
				return false;
			for (const DiscPicture& picture : panel->pictures)
			{
				const Buffer data = Read(read, picture.extent);
				const Texture& t = picture.texture;
				if (data.empty() ||
					!Decode(t, Bytes(data).subspan(t.pixels.address), Bytes(data).subspan(t.palette.address), publish))
					return false;
			}
		}
		return !(parts & LASTING_PART) || !panel->lasting || panel->lasting(read, publish);
	}
} // namespace GamePanels
