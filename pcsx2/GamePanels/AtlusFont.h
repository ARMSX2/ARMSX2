// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/Panel.h"

namespace GamePanels::AtlusFont
{
	// The GS caches only recently used characters. The font tasks keep the compressed originals in main memory.
	struct Font
	{
		const char* name;
		u32 pointer, size, crc;
		u32 offsets, stream;
		int first, count, side;
		bool outline;
	};

	template <const Font& F>
	bool Gather(Bytes memory, Buffer& data)
	{
		const u32 at = Follow(memory, {F.pointer, 0});
		if (!at || at > memory.size() || memory.size() - at < F.size)
			return false;
		data.assign(memory.data() + at, memory.data() + at + F.size);
		return true;
	}

	template <const Font& F>
	bool Draw(Bytes data, const Publish& publish)
	{
		if (data.size() != F.size || Checksum(data) != F.crc)
			return false;

		// Each Huffman node has three halfwords. A leaf's last halfword holds two four-bit indices.
		constexpr u32 TREE = 0x20;
		static_assert(F.side > 0 && F.side % 2 == 0 && F.offsets >= TREE + 6);
		static_assert(F.offsets + 4 * (F.first + F.count + 1) <= F.stream && F.stream < F.size);
		const auto half = [&](u32 at) -> u32 { return data[at] | data[at + 1] << 8; };
		const auto offset = [&](int i) { return Word(data.data() + F.offsets + 4 * (F.first + i)); };
		constexpr int SIDE = F.side, CELL = SIDE + 2, WIDTH = 16 * CELL, HEIGHT = (F.count + 15) / 16 * CELL;
		std::vector<u32> edge(F.outline ? WIDTH * HEIGHT : 0), face(WIDTH * HEIGHT);
		for (int i = 0; i < F.count; i++)
		{
			u32 bit = offset(i);
			const u32 end = offset(i + 1);
			if (end > (F.size - F.stream) * 8)
				return false;
			for (int p = 0; p < SIDE * SIDE; p += 2)
			{
				u32 node = TREE;
				while (half(node + 2))
				{
					if (bit >= end)
						return false;
					const u32 branch = (data[F.stream + bit / 8] >> (bit % 8)) & 1;
					bit++;
					node = TREE + 6 * half(node + 2 + branch * 2);
					if (node + 6 > F.offsets)
						return false;
				}
				const u32 pair = data[node + 4];
				// Leave a transparent pixel around each cell for filtering. In outlined fonts 1 is clear and 0 is ink.
				const int x = i % 16 * CELL + 1 + p % SIDE, y = i / 16 * CELL + 1 + p / SIDE;
				for (int j = 0; j < 2; j++)
				{
					const u32 ink = (pair >> (j * 4)) & 15;
					if (F.outline && ink != 1)
						edge[y * WIDTH + x + j] = 0xffffffff;
					if (ink > (F.outline ? 1u : 0u))
						face[y * WIDTH + x + j] = ink * 0x11000000u | 0xffffff;
				}
			}
			if (bit != end)
				return false;
		}
		if (F.outline && !publish((std::string(F.name) + " edge").c_str(), WIDTH, HEIGHT, -1, edge))
			return false;
		return publish(F.name, WIDTH, HEIGHT, -1, face);
	}

	template <const Font& F>
	inline constexpr Drawing SHEET{Gather<F>, Draw<F>};
	template <const Font& F>
	inline constexpr Texture TEXTURE{F.name, 0, 0, 4, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &SHEET<F>};
} // namespace GamePanels::AtlusFont
