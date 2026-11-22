// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Pcsx2Defs.h"

#include <atomic>

// Time a thread has spent spinning in waits instead of working, in nanoseconds. Every wait that
// spins adds what it spun to the calling thread's counter when the spin ends, reusing the clock
// reads the wait already makes where it has them. Thread CPU time minus this is the thread's work.
//
// Only the owning thread writes its counter, so the add is a relaxed load and store. Another thread
// reads it through the pointer GetSpinCounterOfCallingThread() returned to the owner, and must stop
// reading before the owner exits.

namespace Threading
{
	extern thread_local constinit std::atomic<u64> t_spin_time_ns;

	/// A wait that did not spin passes 0 and touches nothing: on Android without ELF TLS the counter's
	/// address costs a call.
	__forceinline_odr void AddSpinTime(u64 ns)
	{
		if (ns != 0)
			t_spin_time_ns.store(t_spin_time_ns.load(std::memory_order_relaxed) + ns, std::memory_order_relaxed);
	}

	/// The same, for a span measured in GetCPUTicks() units.
	void AddSpinTicks(u64 ticks);

	const std::atomic<u64>* GetSpinCounterOfCallingThread();
} // namespace Threading
