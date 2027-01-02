// SPDX-License-Identifier: GPL-3.0-or-later
#include "GS/Renderers/Vulkan/FrameGen/LsfgNpuPlan.h"

namespace
{
	using namespace LsfgNpu;

	static_assert(SelectMode(0, 0, 2) == 0);
	static_assert(SelectMode(1, 0, 2) == 1);
	static_assert(SelectMode(4, 0, 2) == 4);
	static_assert(SelectMode(2, 1, 2) == 0);
	static_assert(SelectMode(3, 0, 3) == 0);
	static_assert(SelectMode(5, 0, 2) == 0);
	static_assert(OutputSize(2, 1080, 1920).width == 720);
	static_assert(OutputSize(3, 1920, 1080).width == 1600);
	static_assert(OutputSize(4, 1080, 1920).height == 1920);
	static_assert(OutputSize(2, 640, 480).width == 0);
	static_assert(OutputSize(2, 0, 0).width == 0);
	static_assert(!HasHistory(2) && HasHistory(3));

	constexpr bool RequiresConsecutiveOverruns()
	{
		unsigned slow = 0;
		for (int i = 0; i < 4; ++i)
			if (OverBudget(slow, 50001))
				return false;
		if (OverBudget(slow, 50000) || slow != 0)
			return false;
		for (int i = 0; i < 4; ++i)
			if (OverBudget(slow, 51000))
				return false;
		return OverBudget(slow, 51000);
	}
	static_assert(RequiresConsecutiveOverruns());
} // namespace
