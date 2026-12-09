// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// A spinning wait counts as spin only the time the thread spent on its processor. The wall clock times a spin that
// stays on its processor, at no system call; the thread's own clock times the rest of a spin from the moment it yields
// or shows it was held off its processor.

#include "common/SpinTime.h"

#include <gtest/gtest.h>

#if defined(__linux__)
#include <atomic>
#include <chrono>
#include <sched.h>
#include <thread>
#include <utility>
#endif

namespace
{
	// Clocks the test moves by hand: one wall tick a nanosecond, and a count of the thread clock's reads.
	struct FakeClocks
	{
		static inline u64 wall = 0;
		static inline u64 cpu = 0;
		static inline int cpu_reads = 0;

		static u64 Wall() { return wall; }
		static u64 ThreadCpu()
		{
			cpu_reads++;
			return cpu;
		}
		static u64 TicksToNs(u64 ticks) { return ticks; }
		static u64 GapTicks() { return Threading::kSpinCheckGapNs; }

		static void Reset()
		{
			wall = 1000000;
			cpu = 5000000;
			cpu_reads = 0;
		}
	};
	using Timer = Threading::BasicSpinTimer<FakeClocks>;

	// One time round a spin on its processor: both clocks move.
	void OnCpu(Timer& t, u64 ns)
	{
		FakeClocks::wall += ns;
		FakeClocks::cpu += ns;
		t.Check();
	}

	// Away from its processor: only the wall clock moves.
	void Away(u64 ns)
	{
		FakeClocks::wall += ns;
	}
} // namespace

TEST(SpinTimer, ASpinThatNeitherYieldsNorOverrunsIsTimedByTheWallClockAlone)
{
	FakeClocks::Reset();
	Timer t;
	for (int i = 0; i < 2000; i++)
		OnCpu(t, 500);
	EXPECT_EQ(t.End(), 1000000u);
	EXPECT_EQ(FakeClocks::cpu_reads, 0);
}

TEST(SpinTimer, ASpinThatYieldsIsTimedByTheThreadClockFromTheYield)
{
	FakeClocks::Reset();
	Timer t;
	OnCpu(t, 3000);
	t.Yielding();
	Away(2000000);
	OnCpu(t, 4000);
	t.Yielding();
	EXPECT_EQ(t.End(), 7000u);
	EXPECT_EQ(FakeClocks::cpu_reads, 2);
}

TEST(SpinTimer, ASpinHeldOffItsProcessorLeavesOutTheGapAndIsTimedByTheThreadClockAfter)
{
	FakeClocks::Reset();
	Timer t;
	for (int i = 0; i < 10; i++)
		OnCpu(t, 500);
	Away(3000000);
	t.Check();
	OnCpu(t, 500);
	OnCpu(t, 500);
	Away(1000000);
	OnCpu(t, 500);
	EXPECT_EQ(t.End(), 6500u);
	EXPECT_EQ(FakeClocks::cpu_reads, 2);
}

TEST(SpinTimer, ASpinHeldOffItsProcessorAtItsEndLeavesThatOutAndReadsNoThreadClock)
{
	FakeClocks::Reset();
	Timer t;
	for (int i = 0; i < 10; i++)
		OnCpu(t, 500);
	Away(3000000);
	EXPECT_EQ(t.End(), 5000u);
	EXPECT_EQ(FakeClocks::cpu_reads, 0);
}

#if defined(__linux__)
namespace
{
	// Runs `spin` on one processor shared with a busy thread, and returns the spin time it counted and the wall time it
	// took.
	template <typename Spin>
	std::pair<u64, u64> SpinBesideAHog(Spin&& spin)
	{
		cpu_set_t one;
		CPU_ZERO(&one);
		CPU_SET(sched_getcpu(), &one);
		cpu_set_t before;
		sched_getaffinity(0, sizeof(before), &before);
		sched_setaffinity(0, sizeof(one), &one);
		std::atomic<bool> stop{false};
		std::thread hog([&] {
			sched_setaffinity(0, sizeof(one), &one);
			while (!stop.load(std::memory_order_relaxed))
			{
			}
		});
		std::this_thread::sleep_for(std::chrono::milliseconds(5));

		const auto wall_begin = std::chrono::steady_clock::now();
		const u64 spin_ns = spin([&] { return std::chrono::steady_clock::now() - wall_begin < std::chrono::milliseconds(60); });
		const u64 wall_ns = static_cast<u64>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - wall_begin).count());

		stop.store(true);
		hog.join();
		sched_setaffinity(0, sizeof(before), &before);
		return {spin_ns, wall_ns};
	}
} // namespace

TEST(SpinTimer, AWaitThatYieldsToAThreadSharingItsProcessorCountsOnlyItsOwnTime)
{
	// As the EE's wait for VU1 ring space does.
	const auto [spin_ns, wall_ns] = SpinBesideAHog([](auto waiting) {
		Threading::SpinTimer t;
		while (waiting())
		{
			t.Yielding();
			std::this_thread::yield();
		}
		return t.End();
	});
	EXPECT_GT(spin_ns, 0u);
	EXPECT_LT(spin_ns, wall_ns * 3 / 4) << "the hog had the processor for most of the wait";
}

TEST(SpinTimer, AWaitTheSchedulerPreemptsCountsOnlyItsOwnTime)
{
	// As the frame limiter's spin does when the scheduler gives its processor to another thread.
	const auto [spin_ns, wall_ns] = SpinBesideAHog([](auto waiting) {
		Threading::SpinTimer t;
		while (waiting())
			t.Check();
		return t.End();
	});
	EXPECT_GT(spin_ns, 0u);
	EXPECT_LT(spin_ns, wall_ns * 3 / 4) << "the hog had the processor for most of the wait";
}
#endif
