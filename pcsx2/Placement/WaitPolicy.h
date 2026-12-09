// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

// Whether each group of wait sites spins before it blocks, or blocks at once. One value per
// Placement::WaitGroup, every one Spin until something sets it. Spin is the waits' own behaviour:
// spin up to their budget, then block. Sleep skips the spin. The frame limiter's Sleep sleeps to
// the deadline instead of sleeping short and spinning the last millisecond.
//
// The sites, by group:
//   EEOnGS        EE waiting for a GS-to-EE read (MTGS::InitAndReadFIFO), EE waiting for ring
//                 space when the room it needs is small (MTGS::GenericStall's spin branch)
//   GSForWork     GS thread waiting for the next packet after a served read (MTGS::MainLoop),
//                 GS thread waiting for VU1's XGKICK (Command::MTVUGSPacket)
//   VU1ForWork    the VU1 thread waiting for work (VU_Thread::ExecuteRingBuffer)
//   GSBack        the GS back thread waiting for work (GSState::BackThreadLoop), the GS front
//                 thread waiting for a back-queue node (GSBackQueue::SpaceWait)
//   FrameLimiter  VMManager::Internal::Throttle
//   IOPForWork    the IOP thread's idle watch (IopThread::Thread::IdleWait): with nothing to run, it
//                 watches the EE's watermark line before it sleeps in the kernel. Spin watches for the
//                 thread's idle_spin_ns (500 us); Sleep watches only kSleepingIdleWatchNs (50 us), long
//                 enough to cover the gap between two of the EE's publishes but not an EE stall.
//                 The EE's own waits on the IOP (the lag spin, holds, a full queue) are in no group
//                 and never sleep.
//
// A site reads its group with one relaxed load. A learnt per-site rule (MTGS's ReadSpinLearner)
// still decides inside a spinning group and is not consulted in a sleeping one.
//
// Every wait that sleeps because its group sleeps says how late it ran again (NoteOversleep): from
// when it was due to wake, the limiter's deadline, or the moment the thread that ended the wait
// released it (stamped by that thread on the path that wakes a sleeper, Threading::WorkSema and
// Threading::UserspaceSemaphore), to when it ran. A wait that sleeps in a spinning group too (the GS
// thread's wait for work outside a read burst, the EE's wait for a large stretch of ring) is not the
// group's sleep and is not counted. Not timed: the GS front thread's wait for a back-queue node
// (GSBackQueue::SpaceWait), a full queue, whose short timed sleep ends at its timeout as often as at a
// post. The IOP thread sleeps after its watch in both policies; while its group sleeps, all its
// sleeps are counted, which is more than the sleep's own share.
//
// Each group also counts, for the window records, its waits that slept (the ones NoteOversleep times)
// and its spinning waits whose spin found the work before they slept (NoteCaught): a wait that the
// sleeping policy would turn into a sleep and a wake-up by the thread that ends it. A wait that found
// its work there already, before any spin, is neither. Where each spinning wait is caught:
//   EEOnGS        InitAndReadFIFO's spin saw the GS thread drain (WaitForEmptyWithSpin); every spinning
//                 wait of GenericStall, which never sleeps
//   GSForWork     the spin after a served read found the next packet (WaitForWorkWithSpin); the XGKICK
//                 spin took VU1's post (UserspaceSemaphore::WaitWithSpin)
//   VU1ForWork    WaitForWorkWithSpin found work
//   GSBack        the back thread's WaitForWorkWithSpin found work. The front thread's wait for a node
//                 is not counted, as it is not timed.
//   FrameLimiter  the wait reached its deadline by spinning alone, with no sleep before it: the spinning
//                 policy sleeps off whole milliseconds first, and that sleep happens in both policies
//   IOPForWork    the watch ended with work and no sleep. Counted in both policies: while the group
//                 sleeps, the watch is kSleepingIdleWatchNs.
// One thread counts each group's waits: the EE thread EEOnGS's and FrameLimiter's, the GS thread
// GSForWork's, the VU1 thread VU1ForWork's, the GS back thread GSBack's, the IOP thread IOPForWork's.
// So each count is a relaxed load and store, no atomic add.

#include "Placement/Placement.h"

#include "common/Pcsx2Defs.h"
#include "common/SpinTime.h"

#include <array>
#include <atomic>
#include <optional>
#include <string_view>

namespace Placement
{
	/// Who takes the oversleep counters, each once a window of its own: the thread observer, for its window records and
	/// trace; and the placement runtime at the frame sampler's window, the frames the controller's late flag covers.
	enum class OversleepReader : u8
	{
		Observer,
		Controller,
	};
	inline constexpr size_t kOversleepReaders = 2;

	namespace Detail
	{
		extern constinit std::array<std::atomic<Wait>, kWaitGroupCount> s_wait_policy;

		/// Per group: how late its sleeping waits ran again in all, in GetCPUTicks() units, and how many waits were caught
		/// by their spin and how many slept (all never reset: each reader takes the difference); and for each oversleep
		/// reader the largest single oversleep since it last took them.
		struct alignas(64) GroupCounter
		{
			std::atomic<u64> total{0};
			std::array<std::atomic<u64>, kOversleepReaders> largest{};
			std::atomic<u64> caught{0};
			std::atomic<u64> slept{0};
		};
		extern constinit std::array<GroupCounter, kWaitGroupCount> s_group;
	}

	/// For the sites: true when the group spins.
	__forceinline_odr bool WaitSpins(WaitGroup group)
	{
		return Detail::s_wait_policy[static_cast<size_t>(group)].load(std::memory_order_relaxed) == Wait::Spin;
	}

	/// For the sites: a wait that slept because `group` sleeps ran again `ticks` (GetCPUTicks() units) after it was due;
	/// 0 when it did not sleep. Counts the sleep, with an atomic add of the lateness and per reader a load and at most a
	/// store; nothing for 0. The largest is kept with a plain store: two threads of one group would lose each other's at
	/// the same moment, which only makes the figure a little low.
	__forceinline_odr void NoteOversleep(WaitGroup group, u64 ticks)
	{
		if (ticks == 0)
			return;
		Detail::GroupCounter& c = Detail::s_group[static_cast<size_t>(group)];
		c.slept.store(c.slept.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
		c.total.fetch_add(ticks, std::memory_order_relaxed);
		for (std::atomic<u64>& largest : c.largest)
		{
			if (ticks > largest.load(std::memory_order_relaxed))
				largest.store(ticks, std::memory_order_relaxed);
		}
	}

	/// For the sites: a spinning wait of `group` found its work before it slept (above).
	__forceinline_odr void NoteCaught(WaitGroup group)
	{
		std::atomic<u64>& caught = Detail::s_group[static_cast<size_t>(group)].caught;
		caught.store(caught.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
	}

	/// The limiter's sleep to `deadline`, entered at `began`, ran again at `woke` (GetCPUTicks() units): how late. A sleep
	/// entered at or past its deadline (a frame that came in late) had nothing to wait for, and is not late.
	constexpr u64 LimiterOversleep(u64 began, u64 deadline, u64 woke)
	{
		return (began < deadline && woke > deadline) ? woke - deadline : 0;
	}

	/// The limiter's spinning wait, entered at `began` for `deadline` with `msec` whole milliseconds to spare: whether it
	/// reaches the deadline by spinning alone, a wait the sleeping policy turns into a sleep. With two or more to spare it
	/// sleeps all but one of them first, which it does in either policy.
	constexpr bool LimiterSpinsAlone(u64 began, u64 deadline, s32 msec)
	{
		return began < deadline && msec <= 1;
	}

	/// Each group's oversleep since `reader` last took it, ms. Each reader calls it from one thread of its own.
	std::array<Oversleep, kWaitGroupCount> TakeOversleep(OversleepReader reader);

	/// Each group's waits caught by their spin and waits that slept since the last call. For the thread observer's
	/// window records, from its one thread.
	std::array<WaitCounts, kWaitGroupCount> TakeWaitCounts();

	static_assert(kWaitGroupCount + 1 == Threading::kSpinGroups, "spin time is counted per wait group, then ungrouped");

	/// Around a spinning wait of a group: its spin time counts toward the group (Threading::SpinGroupScope).
	class SpinIn : public Threading::SpinGroupScope
	{
	public:
		__forceinline_odr explicit SpinIn(WaitGroup group)
			: Threading::SpinGroupScope(static_cast<u8>(group))
		{
		}
	};

	/// The plan's policy for a group (Placement::ApplyWaits). A forced policy wins over it until released.
	void SetWaitPolicy(WaitGroup group, Wait wait);
	/// The policy in effect: the forced one if there is one, else the plan's.
	Wait GetWaitPolicy(WaitGroup group);
	/// The debug socket's: holds a group at `wait` whatever the plan says; empty releases it to the plan's.
	void ForceWaitPolicy(WaitGroup group, std::optional<Wait> wait);
	std::optional<Wait> ForcedWaitPolicy(WaitGroup group);
	/// Every group back to Spin, forced ones released, at VM shutdown.
	void ResetWaitPolicy();

	/// "eeongs", "gsforwork", "vu1forwork", "gsback", "limiter", "iopforwork": the names the debug socket and the
	/// record use.
	const char* WaitGroupName(WaitGroup group);
	std::optional<WaitGroup> ParseWaitGroup(std::string_view name);
} // namespace Placement
