// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "Placement/WaitPolicy.h"

#include "common/HostSys.h"

#include <mutex>

namespace Placement
{
	namespace
	{
		constexpr std::array<const char*, kWaitGroupCount> kWaitGroupNames = {
			"eeongs", "gsforwork", "vu1forwork", "gsback", "limiter", "iopforwork"};

		// What the plan asked for and what the debug socket forces (0 none, else 1 + Wait). The sites read only the
		// effective value, Detail::s_wait_policy, which every setter below writes under s_set_mutex: the plan's setter
		// and the socket's run on different threads, and each publishes from both values.
		constinit std::array<std::atomic<Wait>, kWaitGroupCount> s_planned{};
		constinit std::array<std::atomic<u8>, kWaitGroupCount> s_forced{};
		std::mutex s_set_mutex;

		void Publish(size_t i)
		{
			const u8 forced = s_forced[i].load(std::memory_order_relaxed);
			const Wait wait = forced ? static_cast<Wait>(forced - 1) : s_planned[i].load(std::memory_order_relaxed);
			Detail::s_wait_policy[i].store(wait, std::memory_order_relaxed);
		}
	}

	namespace Detail
	{
		// Value-initialised: every group Spin.
		constinit std::array<std::atomic<Wait>, kWaitGroupCount> s_wait_policy{};
		constinit std::array<GroupCounter, kWaitGroupCount> s_group{};
	}

	std::array<Oversleep, kWaitGroupCount> TakeOversleep(OversleepReader reader)
	{
		// Each reader's total when it last took them; only that reader's thread touches its row.
		static std::array<std::array<u64, kWaitGroupCount>, kOversleepReaders> s_taken{};
		const size_t r = static_cast<size_t>(reader);
		const double ms_per_tick = 1e3 / static_cast<double>(GetTickFrequency());
		std::array<Oversleep, kWaitGroupCount> out{};
		for (size_t g = 0; g < kWaitGroupCount; g++)
		{
			const u64 total = Detail::s_group[g].total.load(std::memory_order_relaxed);
			out[g].total_ms = static_cast<double>(total - s_taken[r][g]) * ms_per_tick;
			s_taken[r][g] = total;
			out[g].largest_ms = static_cast<double>(Detail::s_group[g].largest[r].exchange(0, std::memory_order_relaxed)) * ms_per_tick;
		}
		return out;
	}

	std::array<WaitCounts, kWaitGroupCount> TakeWaitCounts()
	{
		static std::array<WaitCounts, kWaitGroupCount> s_taken{};
		std::array<WaitCounts, kWaitGroupCount> out{};
		for (size_t g = 0; g < kWaitGroupCount; g++)
		{
			const u64 caught = Detail::s_group[g].caught.load(std::memory_order_relaxed);
			const u64 slept = Detail::s_group[g].slept.load(std::memory_order_relaxed);
			out[g] = {caught - s_taken[g].caught, slept - s_taken[g].slept};
			s_taken[g] = {caught, slept};
		}
		return out;
	}

	void SetWaitPolicy(WaitGroup group, Wait wait)
	{
		const size_t i = static_cast<size_t>(group);
		std::unique_lock lock(s_set_mutex);
		s_planned[i].store(wait, std::memory_order_relaxed);
		Publish(i);
	}

	void ForceWaitPolicy(WaitGroup group, std::optional<Wait> wait)
	{
		const size_t i = static_cast<size_t>(group);
		std::unique_lock lock(s_set_mutex);
		s_forced[i].store(wait ? static_cast<u8>(static_cast<u8>(*wait) + 1) : u8{0}, std::memory_order_relaxed);
		Publish(i);
	}

	std::optional<Wait> ForcedWaitPolicy(WaitGroup group)
	{
		const u8 forced = s_forced[static_cast<size_t>(group)].load(std::memory_order_relaxed);
		return forced ? std::optional<Wait>(static_cast<Wait>(forced - 1)) : std::nullopt;
	}

	Wait GetWaitPolicy(WaitGroup group)
	{
		return Detail::s_wait_policy[static_cast<size_t>(group)].load(std::memory_order_relaxed);
	}

	void ResetWaitPolicy()
	{
		std::unique_lock lock(s_set_mutex);
		for (size_t i = 0; i < kWaitGroupCount; i++)
		{
			s_planned[i].store(Wait::Spin, std::memory_order_relaxed);
			s_forced[i].store(0, std::memory_order_relaxed);
			Publish(i);
		}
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
