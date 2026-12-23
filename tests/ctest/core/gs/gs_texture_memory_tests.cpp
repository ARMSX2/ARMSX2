// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Pins that GSTexture::GetMemUsage is what a texture's levels take in its own format. The hash cache's memory limit and
// the memory figures on screen are sums of it.

#include "GS/Renderers/Null/GSDeviceNone.h"

#include <gtest/gtest.h>

namespace
{
	using Format = GSTexture::Format;

	TEST(GSTextureMemory, ATextureTakesWhatItsLevelsTakeInItsFormat)
	{
		struct Case
		{
			Format format;
			int width, height, levels;
			u64 bytes;
		};
		static constexpr Case cases[] = {
			{Format::Color, 64, 32, 1, 64 * 32 * 4},
			{Format::DepthStencil, 64, 32, 1, 64 * 32 * 4},
			{Format::UNorm8, 64, 32, 1, 64 * 32},
			{Format::UInt16, 64, 32, 1, 64 * 32 * 2},
			{Format::ColorHDR, 64, 32, 1, 64 * 32 * 8},
			{Format::ColorClip, 64, 32, 1, 64 * 32 * 8},
			// Blocks of 4x4 texels in 8 or 16 bytes. A part of a block at an edge takes the whole block.
			{Format::BC1, 64, 64, 1, 16 * 16 * 8},
			{Format::BC7, 64, 64, 1, 16 * 16 * 16},
			{Format::BC7, 66, 61, 1, 17 * 16 * 16},
			// 16 bytes for a block of any size.
			{Format::ASTC4x4, 64, 64, 1, 16 * 16 * 16},
			{Format::ASTC8x5, 64, 64, 1, 8 * 13 * 16},
			{Format::ASTC12x12, 64, 64, 1, 6 * 6 * 16},
			// Each level is half the one above it each way, and at least one texel, or one block.
			{Format::Color, 64, 64, 7, (4096 + 1024 + 256 + 64 + 16 + 4 + 1) * 4},
			{Format::Color, 8, 2, 4, (16 + 4 + 2 + 1) * 4},
			{Format::BC7, 64, 64, 7, (256 + 64 + 16 + 4 + 1 + 1 + 1) * 16},
			{Format::Color, 16384, 16384, 1, 1ull << 30},
		};
		for (const Case& c : cases)
		{
			SCOPED_TRACE(testing::Message() << GSTexture::GetFormatName(c.format) << " " << c.width << "x" << c.height << ", " << c.levels << " levels");
			EXPECT_EQ(GSTextureNone(GSTexture::Texture, c.width, c.height, c.levels, c.format).GetMemUsage(), c.bytes);
		}
	}
} // namespace
