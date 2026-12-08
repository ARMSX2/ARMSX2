// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// A semaphore wait that sleeps in the kernel ends only at a post. A signal handler that runs on the waiting thread
// (installed without SA_RESTART, so the kernel does not restart the wait) does not end it.

#include "common/SpinTime.h"
#include "common/Threading.h"

#include <gtest/gtest.h>

#ifndef _WIN32

#include <atomic>
#include <chrono>
#include <functional>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <thread>

namespace
{
	std::atomic<int> s_handled{0};

	void CountSignal(int)
	{
		s_handled.fetch_add(1, std::memory_order_relaxed);
	}

	/// Runs `wait` on a thread, interrupts it with a signal several times, checks it has not returned after any of them,
	/// then calls `post` and checks that the wait returns.
	void ExpectSignalsDoNotEndTheWait(const std::function<void()>& wait, const std::function<void()>& post)
	{
		struct sigaction action = {};
		action.sa_handler = CountSignal;
		sigemptyset(&action.sa_mask);
		action.sa_flags = 0; // no SA_RESTART
		struct sigaction previous = {};
		ASSERT_EQ(sigaction(SIGUSR1, &action, &previous), 0);

		std::atomic<bool> returned{false};
		std::thread waiter([&] {
			wait();
			returned.store(true, std::memory_order_release);
		});

		constexpr int kSignals = 10;
		int delivered = 0;
		for (int i = 0; i < kSignals && !returned.load(std::memory_order_acquire); i++)
		{
			// Long enough for the waiter to be asleep in the kernel when the signal comes.
			std::this_thread::sleep_for(std::chrono::milliseconds(10));
			const int before = s_handled.load(std::memory_order_relaxed);
			if (pthread_kill(waiter.native_handle(), SIGUSR1) != 0)
				break;
			for (int ms = 0; ms < 1000 && s_handled.load(std::memory_order_relaxed) == before; ms++)
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			delivered += s_handled.load(std::memory_order_relaxed) != before;
			// An interrupted wait that returns does so within this.
			std::this_thread::sleep_for(std::chrono::milliseconds(5));
			EXPECT_FALSE(returned.load(std::memory_order_acquire)) << "the wait returned after signal " << i + 1 << " with no post";
		}

		post();
		waiter.join();
		EXPECT_TRUE(returned.load(std::memory_order_acquire));
		EXPECT_EQ(delivered, kSignals) << "every signal ran its handler on the waiting thread";
		sigaction(SIGUSR1, &previous, nullptr);
	}
} // namespace

TEST(Semaphore, AKernelSemaphoreWaitThatASignalInterruptsWaitsForThePost)
{
	Threading::KernelSemaphore sema;
	ExpectSignalsDoNotEndTheWait([&] { sema.Wait(); }, [&] { sema.Post(); });
}

TEST(Semaphore, AWorkerAsleepInWaitForWorkThatASignalInterruptsWaitsForWork)
{
	Threading::WorkSema sema;
	ExpectSignalsDoNotEndTheWait([&] { sema.WaitForWork(); }, [&] { sema.NotifyOfWork(); });
}

#endif

#if defined(__linux__)
TEST(SpinTime, AWaitTimedByTheThreadClockLeavesOutTheTimeTheThreadGaveAway)
{
	// A spinning wait that yields its processor to a thread sharing it, as the EE's wait for VU1 ring space does, spent
	// most of its wall time off the processor. Timed by the thread's own clock, that time is not spin.
	cpu_set_t one;
	CPU_ZERO(&one);
	CPU_SET(sched_getcpu(), &one);
	cpu_set_t before;
	ASSERT_EQ(sched_getaffinity(0, sizeof(before), &before), 0);
	ASSERT_EQ(sched_setaffinity(0, sizeof(one), &one), 0);
	std::atomic<bool> stop{false};
	std::thread hog([&] {
		sched_setaffinity(0, sizeof(one), &one);
		while (!stop.load(std::memory_order_relaxed))
		{
		}
	});
	std::this_thread::sleep_for(std::chrono::milliseconds(5));

	const auto wall_begin = std::chrono::steady_clock::now();
	const u64 cpu_begin = Threading::ThreadCpuNs();
	while (std::chrono::steady_clock::now() - wall_begin < std::chrono::milliseconds(60))
		std::this_thread::yield();
	const u64 spin_ns = Threading::ThreadCpuNs() - cpu_begin;
	const u64 wall_ns = static_cast<u64>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - wall_begin).count());

	stop.store(true);
	hog.join();
	sched_setaffinity(0, sizeof(before), &before);
	EXPECT_GT(spin_ns, 0u);
	EXPECT_LT(spin_ns, wall_ns * 3 / 4) << "the hog had the processor for most of the wait";
}
#endif
