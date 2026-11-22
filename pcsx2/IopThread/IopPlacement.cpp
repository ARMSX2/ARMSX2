// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "IopThread/IopPlacement.h"

#include <algorithm>
#include <bit>

u64 IopThread::PerformanceMask(const std::vector<CpuCapacity>& cpus)
{
	u32 peak = 0;
	for (const CpuCapacity& cpu : cpus)
		peak = std::max(peak, cpu.capacity);
	if (peak == 0)
		return 0;

	const u32 threshold = static_cast<u32>(static_cast<double>(peak) * kPerformanceClusterRatio);

	u64 mask = 0;
	for (const CpuCapacity& cpu : cpus)
	{
		if (!cpu.first_thread || cpu.capacity < threshold || cpu.processor_id >= 64)
			continue;
		mask |= static_cast<u64>(1) << cpu.processor_id;
	}
	return mask;
}

IopThread::HostCpuInfo IopThread::MakeHostInfo(bool is_arm64, u32 total_cores, u64 performance_mask)
{
	HostCpuInfo host;
	host.is_arm64 = is_arm64;
	host.total_cores = total_cores;
	host.performance_cores = static_cast<u32>(std::popcount(performance_mask));
	return host;
}

bool IopThread::GsSplitFits(u32 performance_cores, u32 processors, bool iop_thread_threaded)
{
	const u32 needed = 4 + (iop_thread_threaded ? 1 : 0);
	return performance_cores >= needed && performance_cores < processors;
}
