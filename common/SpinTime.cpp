// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "common/SpinTime.h"
#include "common/HostSys.h"

#if defined(__linux__) || defined(__APPLE__)
#include <time.h>
#endif

thread_local constinit std::atomic<u64> Threading::t_spin_time_ns{0};
thread_local constinit std::array<std::atomic<u64>, Threading::kSpinGroups> Threading::t_group_spin_ns{};
thread_local constinit u8 Threading::t_spin_group = Threading::kSpinUngrouped;

u64 Threading::HostSpinClocks::TicksToNs(u64 ticks)
{
	const u64 freq = GetTickFrequency();
	// Split so that ticks * 1e9 cannot overflow.
	return (ticks / freq) * 1000000000ull + ((ticks % freq) * 1000000000ull) / freq;
}

u64 Threading::HostSpinClocks::GapTicks()
{
	static const u64 gap = GetTickFrequency() * kSpinCheckGapNs / 1000000000ull;
	return gap;
}

u64 Threading::ThreadCpuNs()
{
#if defined(__linux__) || defined(__APPLE__)
	timespec ts = {};
	if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) != 0)
		return 0;
	return static_cast<u64>(ts.tv_sec) * 1000000000ull + static_cast<u64>(ts.tv_nsec);
#else
	return 0;
#endif
}

const std::atomic<u64>* Threading::GetSpinCounterOfCallingThread()
{
	return &t_spin_time_ns;
}

const std::array<std::atomic<u64>, Threading::kSpinGroups>* Threading::GetGroupSpinCountersOfCallingThread()
{
	return &t_group_spin_ns;
}
