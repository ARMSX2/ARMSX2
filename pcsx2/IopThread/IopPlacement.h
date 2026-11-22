// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The performance tier as ResolveMode, DefaultOnForHost and the game database's GS split rule read
// it: which processors count as fast when deciding whether the IOP thread and the split are on.
// Where the threads then run is the placement planner's (Placement/Placement.h), not this file's.

#pragma once

#include "IopThread/IopThreadMode.h"

#include "common/Pcsx2Types.h"

#include <cstddef>
#include <vector>

namespace IopThread
{
	struct CpuCapacity
	{
		u32 processor_id = 0; // the OS's number for it (Linux: linux_id); the mask bit is this number
		u32 capacity = 0; // cpu_capacity, else the maximum frequency, else cpuinfo's frequency: only ratios matter
		bool first_thread = true; // false for the second hardware thread of a core, which is not counted
	};

	/// A processor is in the tier when its capacity is at least this fraction of the fastest one's.
	/// 0.75 keeps a 4x A715 at 855 beside an X3 at 1024 (0.83), and drops an A510 at 280 (0.27).
	/// Mid tiers on 1+2+2+3 parts sit around 0.80 to 0.90 and are kept on purpose.
	inline constexpr double kPerformanceClusterRatio = 0.75;

	/// Every processor within kPerformanceClusterRatio of the fastest one. Deliberately not "the
	/// cluster owning the fastest core": on any 1+3+4 flagship the prime core is a cluster of one,
	/// and confining the emulation threads to a single core is worse than not confining them. The
	/// prime and the big cores form one mask, which is what is meant by "performance cores".
	///
	/// 0 when no processor has a reading (the cores cannot be told apart): the caller must not
	/// confine anything then, and ResolveMode takes it as "no spare big core".
	u64 PerformanceMask(const std::vector<CpuCapacity>& cpus);

	/// What ResolveMode needs to know about a host, from the topology: the performance-core count is
	/// the number of processors in the mask.
	HostCpuInfo MakeHostInfo(bool is_arm64, u32 total_cores, u64 performance_mask);

	/// Whether the game database's GS back-thread split fits on a host: the EE, VU1, GS front and GS back threads each
	/// want a performance core, and a concurrent IOP thread wants a fifth. It is busy 40 to 99% of a core, and with it
	/// running and only four big cores the split measured slower than a single GS thread in most games tried. That
	/// measurement had the IOP thread on the fast cores; it runs on the slow ones now and this rule has not been
	/// measured again. There also has to be a slower core left beside the tier: a host whose every processor is in
	/// the tier (`performance_cores >= processors`) has none.
	///
	/// `iop_thread_threaded` is whether the IOP thread will actually run concurrently on this host, which is what
	/// IopThread::ResolveMode says (Threaded), not whether the setting is on: on a host that can never give Threaded the
	/// setting costs the split nothing.
	bool GsSplitFits(u32 performance_cores, u32 processors, bool iop_thread_threaded);
} // namespace IopThread
