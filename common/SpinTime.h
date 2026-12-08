// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Pcsx2Defs.h"

#include <array>
#include <atomic>

// Time a thread has spent spinning in waits instead of working, in nanoseconds. Every wait that
// spins adds what it spun to the calling thread's counter when the spin ends, reusing the clock
// reads the wait already makes where it has them. Thread CPU time minus this is the thread's work.
//
// Only the owning thread writes its counter, so the add is a relaxed load and store. Another thread
// reads it through the pointer GetSpinCounterOfCallingThread() returned to the owner, and must stop
// reading before the owner exits.

// The same time is also counted by the group of waits it was spent in, so a reader can tell, say, the EE's
// frame limiter from its waits on the GS. A site that belongs to a group names it with a SpinGroupScope
// around the spinning wait; any other spin counts as ungrouped (the last slot). The groups are the
// thread placement's wait groups (Placement::WaitGroup), by index.

namespace Threading
{
	inline constexpr size_t kSpinGroups = 7; // six wait groups, then ungrouped
	inline constexpr u8 kSpinUngrouped = kSpinGroups - 1;

	extern thread_local constinit std::atomic<u64> t_spin_time_ns;
	extern thread_local constinit std::array<std::atomic<u64>, kSpinGroups> t_group_spin_ns;
	extern thread_local constinit u8 t_spin_group;

	/// A wait that did not spin passes 0 and touches nothing: on Android without ELF TLS the counter's
	/// address costs a call.
	__forceinline_odr void AddSpinTime(u64 ns)
	{
		if (ns != 0)
		{
			t_spin_time_ns.store(t_spin_time_ns.load(std::memory_order_relaxed) + ns, std::memory_order_relaxed);
			std::atomic<u64>& g = t_group_spin_ns[t_spin_group];
			g.store(g.load(std::memory_order_relaxed) + ns, std::memory_order_relaxed);
		}
	}

	/// Spin time inside it counts toward `group`. Placed only on the spinning branch of a site.
	class SpinGroupScope
	{
	public:
		__forceinline_odr explicit SpinGroupScope(u8 group) { t_spin_group = group; }
		__forceinline_odr ~SpinGroupScope() { t_spin_group = kSpinUngrouped; }
		SpinGroupScope(const SpinGroupScope&) = delete;
		SpinGroupScope& operator=(const SpinGroupScope&) = delete;
	};

	/// The calling thread's counters by group, for the same kind of reader as GetSpinCounterOfCallingThread().
	const std::array<std::atomic<u64>, kSpinGroups>* GetGroupSpinCountersOfCallingThread();

	/// The same, for a span measured in GetCPUTicks() units.
	void AddSpinTicks(u64 ticks);

	/// The calling thread's own processor time, ns; 0 where the platform has no thread clock. A wait that times its spin
	/// with this, read where the spin starts and where it ends, counts none of the time the thread yielded its processor
	/// or was preempted. On Linux each read is a system call: the thread clock has no vDSO path.
	u64 ThreadCpuNs();

	const std::atomic<u64>* GetSpinCounterOfCallingThread();
} // namespace Threading
