// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "Placement/WaitPolicy.h"

namespace Placement
{
	namespace
	{
		constexpr std::array<const char*, kWaitGroupCount> kWaitGroupNames = {
			"eeongs", "gsforwork", "vu1forwork", "gsback", "limiter"};
	}

	namespace Detail
	{
		// Value-initialised: every group Spin.
		constinit std::array<std::atomic<Wait>, kWaitGroupCount> s_wait_policy{};
	}

	void SetWaitPolicy(WaitGroup group, Wait wait)
	{
		Detail::s_wait_policy[static_cast<size_t>(group)].store(wait, std::memory_order_relaxed);
	}

	Wait GetWaitPolicy(WaitGroup group)
	{
		return Detail::s_wait_policy[static_cast<size_t>(group)].load(std::memory_order_relaxed);
	}

	void ResetWaitPolicy()
	{
		for (std::atomic<Wait>& w : Detail::s_wait_policy)
			w.store(Wait::Spin, std::memory_order_relaxed);
	}

	const char* WaitGroupName(WaitGroup group)
	{
		return kWaitGroupNames[static_cast<size_t>(group)];
	}

	std::optional<WaitGroup> ParseWaitGroup(std::string_view name)
	{
		for (size_t i = 0; i < kWaitGroupCount; i++)
		{
			if (name == kWaitGroupNames[i])
				return static_cast<WaitGroup>(i);
		}
		return std::nullopt;
	}
} // namespace Placement
