// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Pins that the keys of the texture cache's surface offset cache spread over its buckets. A key is two surfaces, a
// texture or a write and the target it lies in, and the two are often alike: the same width and format, a rectangle
// from the origin.

#include "GS/Renderers/HW/GSTextureCache.h"

#include <gtest/gtest.h>

#include <unordered_set>

namespace
{
	using Key = GSTextureCache::SurfaceOffsetKey;

	size_t Hash(const Key& key)
	{
		return GSTextureCache::SurfaceOffsetKeyHash{}(key);
	}

	/// A `width` by `height` rectangle at `bp` inside a 640x448 target at block 0, both `bw` wide and PSMCT32.
	Key InsideFrame(u32 bp, u32 bw, int width, int height)
	{
		Key key;
		key.elems[0] = {PSMCT32, bp, bw, GSVector4i(0, 0, width, height)};
		key.elems[1] = {PSMCT32, 0, bw, GSVector4i(0, 0, 640, 448)};
		return key;
	}

	TEST(GSSurfaceOffsetKey, AFieldThatIsTheSameInBothSurfacesCounts)
	{
		std::unordered_set<size_t> hashes;
		for (u32 bw = 1; bw <= 32; bw++)
			hashes.insert(Hash(InsideFrame(0x800, bw, 64, 32)));
		EXPECT_EQ(hashes.size(), 32u);
	}

	TEST(GSSurfaceOffsetKey, EveryFieldOfEachSurfaceCounts)
	{
		const Key key = InsideFrame(0x800, 10, 64, 32);
		for (size_t i = 0; i < key.elems.size(); i++)
		{
			SCOPED_TRACE(i);
			Key other = key;
			other.elems[i].psm = PSMZ32;
			EXPECT_NE(Hash(other), Hash(key));
			other = key;
			other.elems[i].bp += GS_BLOCKS_PER_PAGE;
			EXPECT_NE(Hash(other), Hash(key));
			other = key;
			other.elems[i].bw++;
			EXPECT_NE(Hash(other), Hash(key));
			for (int side = 0; side < 4; side++)
			{
				other = key;
				other.elems[i].rect.I32[side] += 8;
				EXPECT_NE(Hash(other), Hash(key)) << "side " << side;
			}
		}
	}

	TEST(GSSurfaceOffsetKey, TheOrderOfTheSurfacesCounts)
	{
		const Key key = InsideFrame(0x800, 10, 64, 32);
		Key swapped;
		swapped.elems = {key.elems[1], key.elems[0]};
		EXPECT_NE(Hash(key), Hash(swapped));
	}

	// The textures a game reads out of one frame: every page of it, in sizes from 16x16 to 256x256.
	TEST(GSSurfaceOffsetKey, TexturesInsideOneFrameDoNotShareHashes)
	{
		std::unordered_set<size_t> hashes;
		size_t keys = 0;
		for (u32 page = 0; page < 140; page++)
		{
			for (int width = 16; width <= 256; width *= 2)
			{
				for (int height = 16; height <= 256; height *= 2)
				{
					hashes.insert(Hash(InsideFrame(page * GS_BLOCKS_PER_PAGE, 10, width, height)));
					keys++;
				}
			}
		}
		EXPECT_EQ(hashes.size(), keys);
	}
} // namespace
