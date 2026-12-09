// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/HostSys.h"
#include "common/Pcsx2Defs.h"

#include <array>
#include <atomic>

// Time a thread has spent spinning in waits instead of working, in nanoseconds. Every wait that
// spins times the spin (SpinTimer) and adds it to the calling thread's counter when the spin ends.
// Thread CPU time minus this is the thread's work.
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

	/// The calling thread's own processor time, ns; 0 where the platform has no thread clock. On Linux each read is a
	/// system call: the thread clock has no vDSO path.
	u64 ThreadCpuNs();

	const std::atomic<u64>* GetSpinCounterOfCallingThread();

	/// A check of a running spin comes within this of the one before; a later one means the thread was off its
	/// processor in between.
	inline constexpr u64 kSpinCheckGapNs = 20000;

	/// The clocks a SpinTimer reads.
	struct HostSpinClocks
	{
		static u64 Wall() { return GetCPUTicks(); }
		static u64 ThreadCpu() { return ThreadCpuNs(); }
		static u64 TicksToNs(u64 ticks);
		/// kSpinCheckGapNs in GetCPUTicks() units.
		static u64 GapTicks();
	};

	/// Times one spinning wait, for AddSpinTime. The wall clock, which costs no system call, times it while it runs as a
	/// spin does. From the moment it yields its processor, or from a check that comes more than kSpinCheckGapNs after
	/// the one before, the thread's own clock times the rest, so the time the thread spent off its processor is not
	/// counted: the gap that showed it is left out, and so is anything after it. A wait that does neither reads no
	/// thread clock; one that does reads it twice.
	template <typename Clocks>
	class BasicSpinTimer
	{
	public:
		explicit BasicSpinTimer(u64 now)
			: m_begin(now)
			, m_last(now)
			, m_gap(Clocks::GapTicks())
		{
		}
		BasicSpinTimer()
			: BasicSpinTimer(Clocks::Wall())
		{
		}

		/// Once each time round the spin, with the wall clock the loop read there.
		void Check(u64 now)
		{
			if (!m_thread_clock && now - m_last > m_gap)
				ToThreadClock();
			m_last = now;
		}
		void Check() { Check(Clocks::Wall()); }

		/// Before the spin gives its processor away.
		void Yielding()
		{
			if (m_thread_clock)
				return;
			Check();
			if (!m_thread_clock)
				ToThreadClock();
		}

		/// The spin's time, ns.
		u64 End()
		{
			if (m_thread_clock)
				return m_wall_ns + (Clocks::ThreadCpu() - m_cpu_begin);
			const u64 now = Clocks::Wall();
			return Clocks::TicksToNs((now - m_last > m_gap ? m_last : now) - m_begin);
		}

	private:
		void ToThreadClock()
		{
			m_wall_ns = Clocks::TicksToNs(m_last - m_begin);
			m_cpu_begin = Clocks::ThreadCpu();
			m_thread_clock = true;
		}

		u64 m_begin;
		u64 m_last;
		u64 m_gap;
		u64 m_wall_ns = 0;
		u64 m_cpu_begin = 0;
		bool m_thread_clock = false;
	};
	using SpinTimer = BasicSpinTimer<HostSpinClocks>;
} // namespace Threading
