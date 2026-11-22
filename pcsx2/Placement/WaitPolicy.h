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

#include "Placement/Placement.h"

#include "common/Pcsx2Defs.h"
#include "common/SpinTime.h"

#include <array>
#include <atomic>
#include <optional>
#include <string_view>

namespace Placement
{
	namespace Detail
	{
		extern constinit std::array<std::atomic<Wait>, kWaitGroupCount> s_wait_policy;
	}

	/// For the sites: true when the group spins.
	__forceinline_odr bool WaitSpins(WaitGroup group)
	{
		return Detail::s_wait_policy[static_cast<size_t>(group)].load(std::memory_order_relaxed) == Wait::Spin;
	}

	/// The plan's policy for a group (Placement::ApplyWaits). A forced policy wins over it until released.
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
