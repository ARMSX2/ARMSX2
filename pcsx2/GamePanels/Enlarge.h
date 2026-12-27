// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Makes a game's small pictures larger, with smooth curves and with sharp edges.

#pragma once

#include "common/Pcsx2Defs.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <span>
#include <vector>

namespace GamePanels::Enlarge
{
	/// A picture as four numbers from 0 to 1 for each pixel: red, green and blue as far as they cover, and how much that is.
	struct Image
	{
		s32 width = 0, height = 0;
		std::vector<std::array<float, 4>> pixels;

		Image() = default;
		/// From pixels as 0xAARRGGBB.
		Image(s32 width, s32 height, std::span<const u32> from)
			: width(width)
			, height(height)
		{
			for (const u32 p : from)
			{
				const float covers = (p >> 24) / 255.0f, part = covers / 255;
				pixels.push_back({(p >> 16 & 0xff) * part, (p >> 8 & 0xff) * part, (p & 0xff) * part, covers});
			}
		}

		/// Between the pixels it goes along smooth curves. Beyond the part from left, top to right, bottom is nothing.
		std::array<float, 4> At(float x, float y, s32 left, s32 top, s32 right, s32 bottom) const
		{
			const s32 x0 = static_cast<s32>(std::floor(x)), y0 = static_cast<s32>(std::floor(y));
			const auto weights = [](float t) {
				return std::array{(1 - t) * (1 - t) * (1 - t) / 6, (3 * t * t * t - 6 * t * t + 4) / 6, (-3 * t * t * t + 3 * t * t + 3 * t + 1) / 6,
					t * t * t / 6};
			};
			const auto by_x = weights(x - x0), by_y = weights(y - y0);
			std::array<float, 4> sum{};
			for (s32 j = 0; j < 4; j++)
			{
				for (s32 i = 0; i < 4; i++)
				{
					const s32 from_x = x0 - 1 + i, from_y = y0 - 1 + j;
					if (from_x < left || from_y < top || from_x >= right || from_y >= bottom)
						continue;
					for (s32 c = 0; c < 4; c++)
						sum[c] += by_x[i] * by_y[j] * pixels[from_y * width + from_x][c];
				}
			}
			return sum;
		}
	};

	/// The edge of something that is enlarged so many times, sharp again.
	inline float Edge(float covers, float larger) { return std::clamp((covers - 0.42f) * larger * 1.4f + 0.5f, 0.0f, 1.0f); }

	inline u32 Pixel(float red, float green, float blue, float covers)
	{
		const auto part = [](float value) { return static_cast<u32>(std::lround(std::clamp(value, 0.0f, 1.0f) * 255)); };
		return part(covers) << 24 | part(red) << 16 | part(green) << 8 | part(blue);
	}
} // namespace GamePanels::Enlarge
