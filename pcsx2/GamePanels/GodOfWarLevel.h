// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// What the panels of the two God of War games share: they take their background, a wall and a border, from a level's file.
// The discs keep all files in one, in another order for each region and even for two pressings of one region.

#pragma once

#include "GamePanels/Panel.h"

#include <algorithm>

namespace GamePanels::GodOfWarLevel
{
	/// The disc's own list of its files, and the sector from which the places in that list count.
	struct Files
	{
		Buffer list;
		u32 start = 0;
	};

	inline Files ReadFiles(const SectorReader& read)
	{
		constexpr u32 most = 1 << 18;
		const DiscFile list = FindFile(read, "GODOFWAR.TOC"), packed = FindFile(read, "PART1.PAK");
		Files files{Buffer(std::min(list.size, most)), packed.sector};
		if (!packed.sector || files.list.empty() || !read(list.sector, files.list))
			return {};
		return files;
	}

	/// Where this text and the zero after it start, or the end.
	inline u32 Find(Bytes bytes, std::string_view text)
	{
		return static_cast<u32>(std::search(bytes.begin(), bytes.end(), text.data(), text.data() + text.size() + 1) - bytes.begin());
	}

	/// A picture of 128 by 64 pixels with 16 colours.
	struct Picture
	{
		const char* name;
		std::string_view original; // what the game calls it
		u32 pixel_crc, palette_crc;
	};

	/// Publishes pictures from the first part of a level's file. They are found by their names, since the file is not quite the same
	/// in each region.
	inline bool PublishPictures(const SectorReader& read, u32 sector, std::span<const Picture> pictures, const Publish& publish)
	{
		constexpr u32 part = 768 * 1024, pixels = 0x30, palette = 0x1070, size = 4096, colours = 64;
		Buffer bytes(part);
		if (!read(sector, bytes))
			return false;
		for (const Picture& p : pictures)
		{
			const u32 at = Find(bytes, p.original);
			if (at > part - palette - colours)
				return false;
			const Bytes indices = Bytes(bytes).subspan(at + pixels, size), wheel = Bytes(bytes).subspan(at + palette, colours);
			if (Checksum(indices) != p.pixel_crc || Checksum(wheel) != p.palette_crc ||
				!Decode({p.name, 128, 64, 4, Layout::Linear, 0, 0}, indices, wheel, publish))
				return false;
		}
		return true;
	}
} // namespace GamePanels::GodOfWarLevel
