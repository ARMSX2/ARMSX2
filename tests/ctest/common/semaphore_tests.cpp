// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// A semaphore wait that sleeps in the kernel ends only at a post. A signal handler that runs on the waiting thread
// (installed without SA_RESTART, so the kernel does not restart the wait) does not end it.

#include "common/Threading.h"

#include <gtest/gtest.h>

#ifndef _WIN32

#include <atomic>
#include <chrono>
#include <functional>
#include <pthread.h>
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
