// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Draws a model of a game's into a picture of its own, for the games that have models where a panel needs pictures.

#pragma once

#include "GamePanels/Panel.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace GamePanels
{
	/// A corner of a triangle. The place is in the picture's fine pixels, and a larger z is closer.
	struct Vertex
	{
		float x, y, z, u, v, light;
	};

	/// Calls `pixel(x, y, a, b, c)` for each pixel of a triangle, with how much each corner counts there. Returns how many
	/// pixels it had to look at.
	template <typename Pixel>
	int Fill(const float (&x)[3], const float (&y)[3], int width, int height, const Pixel& pixel)
	{
		const float whole = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
		if (!(std::abs(whole) > 1e-6f))
			return 0;
		const auto inside = [](float v, int size) { return static_cast<int>(std::clamp(v, 0.0f, static_cast<float>(size))); };
		const int left = inside(std::floor(std::min({x[0], x[1], x[2]})), width);
		const int right = inside(std::ceil(std::max({x[0], x[1], x[2]})), width);
		const int top = inside(std::floor(std::min({y[0], y[1], y[2]})), height);
		const int bottom = inside(std::ceil(std::max({y[0], y[1], y[2]})), height);
		for (int py = top; py < bottom; py++)
		{
			for (int px = left; px < right; px++)
			{
				const float dx = px + 0.5f - x[0], dy = py + 0.5f - y[0];
				const float b = (dx * (y[2] - y[0]) - (x[2] - x[0]) * dy) / whole;
				const float c = ((x[1] - x[0]) * dy - dx * (y[1] - y[0])) / whole;
				if (b >= 0 && c >= 0 && b + c <= 1)
					pixel(px, py, 1 - b - c, b, c);
			}
		}
		return (right - left) * (bottom - top);
	}

	using Color = std::array<float, 3>;

	struct Colors
	{
		int width = 0, height = 0;
		std::vector<Color> pixels;
		std::vector<bool> solid;

		/// The colour at a place that goes from 0 to 1, over which the picture repeats, mixed from the four around it. False
		/// where the picture is clear.
		bool At(float u, float v, Color& color) const
		{
			const auto wrap = [](int at, int size) { return (at % size + size) % size; };
			const float x = (u - std::floor(u)) * width - 0.5f, y = (v - std::floor(v)) * height - 0.5f;
			const int left = static_cast<int>(std::floor(x)), top = static_cast<int>(std::floor(y));
			const float fx = x - left, fy = y - top;
			if (!solid[wrap(top + (fy >= 0.5f), height) * width + wrap(left + (fx >= 0.5f), width)])
				return false;
			color = {};
			for (int i = 0; i < 4; i++)
			{
				const Color& c = pixels[wrap(top + i / 2, height) * width + wrap(left + i % 2, width)];
				const float part = (i % 2 ? fx : 1 - fx) * (i / 2 ? fy : 1 - fy);
				for (int k = 0; k < 3; k++)
					color[k] += c[k] * part;
			}
			return true;
		}
	};

	class ModelPicture
	{
	public:
		static constexpr int FINER = 2; // so many fine pixels to a pixel, each way

		/// All colours are multiplied with `exposure`.
		ModelPicture(int width, int height, float exposure = 1)
			: m_width(width * FINER)
			, m_height(height * FINER)
			, m_exposure(exposure)
			, m_depth(m_width * m_height, NOTHING)
			, m_colors(m_width * m_height)
		{
		}

		/// Draws a triangle over what is farther away. Returns how many pixels it had to look at.
		int Draw(const Vertex (&p)[3], const Colors& texture)
		{
			const float x[3] = {p[0].x, p[1].x, p[2].x}, y[3] = {p[0].y, p[1].y, p[2].y};
			return Fill(x, y, m_width, m_height, [&](int px, int py, float a, float b, float c) {
				const auto mix = [&](float Vertex::* value) { return p[0].*value * a + p[1].*value * b + p[2].*value * c; };
				const float z = mix(&Vertex::z);
				Color color;
				if (z <= m_depth[py * m_width + px] || !texture.At(mix(&Vertex::u), mix(&Vertex::v), color))
					return;
				m_depth[py * m_width + px] = z;
				const float light = std::min(0.55f + 0.6f * mix(&Vertex::light), 1.15f) * m_exposure;
				for (int k = 0; k < 3; k++)
					m_colors[py * m_width + px][k] = std::min(color[k] * light, 255.0f);
			});
		}

		/// The picture as 0xAARRGGBB, clear where nothing was drawn.
		std::vector<u32> Pixels() const
		{
			std::vector<u32> image(m_width / FINER * m_height / FINER);
			for (size_t i = 0; i < image.size(); i++)
			{
				const int px = static_cast<int>(i) % (m_width / FINER) * FINER, py = static_cast<int>(i) / (m_width / FINER) * FINER;
				Color sum{};
				int there = 0;
				for (int k = 0; k < FINER * FINER; k++)
				{
					const int at = (py + k / FINER) * m_width + px + k % FINER;
					if (m_depth[at] <= NOTHING)
						continue;
					there++;
					for (int c = 0; c < 3; c++)
						sum[c] += m_colors[at][c];
				}
				if (there)
				{
					image[i] = static_cast<u32>(255 * there / (FINER * FINER)) << 24 | static_cast<u32>(sum[0] / there) << 16 |
					           static_cast<u32>(sum[1] / there) << 8 | static_cast<u32>(sum[2] / there);
				}
			}
			return image;
		}

	private:
		static constexpr float NOTHING = -1e9f;

		int m_width, m_height;
		float m_exposure;
		std::vector<float> m_depth;
		std::vector<Color> m_colors;
	};
} // namespace GamePanels
