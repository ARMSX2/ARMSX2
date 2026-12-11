// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include <cmath>

namespace LibretroCore
{
struct FrameTiming
{
	static constexpr double DEFAULT_FPS = 59.94;
	double advertised = DEFAULT_FPS;
	double last_requested = DEFAULT_FPS;

	template <typename Publish>
	void Update(double fps, Publish publish)
	{
		if (!(fps > 1.0) || std::abs(fps - last_requested) <= 0.25)
			return;
		last_requested = fps;
		if (std::abs(fps - advertised) > 0.25 && publish(fps))
			advertised = fps;
	}
};
}
