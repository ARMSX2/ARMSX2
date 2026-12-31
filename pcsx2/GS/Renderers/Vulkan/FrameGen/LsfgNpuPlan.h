// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace LsfgNpu
{
	// Android stores 0 for GPU, 1 for motion only, and 2–4 for the three output sizes.
	constexpr int SelectMode(int requested, int model, int multiplier)
	{
		return model == 0 && multiplier == 2 && requested >= 1 && requested <= 4 ? requested : 0;
	}

	struct Size
	{
		unsigned width, height;
	};

	// The panel may be pre-rotated. Never stretch a 4:3 capture to fit it.
	constexpr Size OutputSize(int mode, unsigned width, unsigned height)
	{
		const bool portrait = width < height;
		const unsigned w = portrait ? height : width;
		const unsigned h = portrait ? width : height;
		if (!h || w * 9ull != h * 16ull || mode < 2 || mode > 4)
			return {};
		const unsigned side = mode == 2 ? 720 : mode == 3 ? 900 :
		                                                    1080;
		const unsigned span = side * 16 / 9;
		return portrait ? Size{side, span} : Size{span, side};
	}

	constexpr bool HasHistory(unsigned long long completed)
	{
		return completed >= 3;
	}

	constexpr bool OverBudget(unsigned& consecutive, long long microseconds)
	{
		consecutive = microseconds > 50000 ? consecutive + 1 : 0;
		return consecutive >= 5;
	}
} // namespace LsfgNpu
