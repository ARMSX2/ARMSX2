// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// GifRoomWait, the VU1 thread's wait for room in GIF path 1, against a reader shaped like the GS thread: it sleeps
// on a WorkSema when nothing is unread, and after each read lowers the count and calls NotifyRead.
//
// This file includes nothing from the core but GifRoomWait.h, so it can be built on its own with other atomics
// (-march=armv8-a -mno-outline-atomics gives the LL/SC sequences the cores without LSE run).

#include "GifRoomWait.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <random>
#include <thread>

namespace
{
	using Clock = std::chrono::steady_clock;

	// Long enough that only a post, never the timeout, ends a wait within any test's deadline.
	constexpr u32 kStrictTimeoutUs = 30'000'000;

	template <typename Body>
	void RunWithDeadline(const char* name, std::chrono::seconds limit, Body&& body)
	{
		std::mutex m;
		std::condition_variable cv;
		bool done = false;
		std::thread watchdog([&]() {
			std::unique_lock lock(m);
			if (!cv.wait_for(lock, limit, [&]() { return done; }))
			{
				std::fprintf(stderr, "%s: no progress after %llds, the waiter or the reader is stuck\n", name,
					static_cast<long long>(limit.count()));
				std::abort();
			}
		});
		body();
		{
			std::lock_guard lock(m);
			done = true;
		}
		cv.notify_one();
		watchdog.join();
	}

	void BusyFor(std::chrono::nanoseconds ns)
	{
		const auto end = Clock::now() + ns;
		while (Clock::now() < end)
		{
		}
	}

	// Lowers the count as the GS thread does after reading a packet.
	void Read(std::atomic<int>& count, GifRoomWait& wait, s32 bytes)
	{
		wait.NotifyRead(count.fetch_sub(bytes, std::memory_order_seq_cst) - bytes);
	}

	// The reader reads enough to meet the mark and then stays busy for a second: the waiter returns when the bytes
	// are read, not when the reader next goes idle.
	TEST(GifRoomWait, ReturnsWhenTheBytesAreReadNotWhenTheReaderIsIdle)
	{
		RunWithDeadline("ReturnsWhenTheBytesAreReadNotWhenTheReaderIsIdle", std::chrono::seconds(60), []() {
			std::atomic<int> count{1000};
			GifRoomWait wait(kStrictTimeoutUs);
			Clock::time_point read_at;
			std::atomic<bool> read{false};

			std::thread reader([&]() {
				std::this_thread::sleep_for(std::chrono::milliseconds(50)); // the waiter is asleep by now
				read_at = Clock::now();
				read.store(true, std::memory_order_release);
				Read(count, wait, 400);
				BusyFor(std::chrono::seconds(1));
			});

			wait.Wait(count, 600, []() {});
			const Clock::time_point returned = Clock::now();
			ASSERT_TRUE(read.load(std::memory_order_acquire));
			EXPECT_LT(returned - read_at, std::chrono::milliseconds(100));
			EXPECT_EQ(count.load(), 600);
			reader.join();
		});
	}

	// A write that needs less room than the margin waits with the mark floored at 0: until everything is read.
	TEST(GifRoomWait, AMarkOfZeroWaitsUntilEverythingIsRead)
	{
		RunWithDeadline("AMarkOfZeroWaitsUntilEverythingIsRead", std::chrono::seconds(60), []() {
			std::atomic<int> count{1000};
			GifRoomWait wait(kStrictTimeoutUs);
			std::atomic<bool> returned{false};

			std::thread waiter([&]() {
				wait.Wait(count, 0, []() {});
				returned.store(true, std::memory_order_release);
			});

			std::this_thread::sleep_for(std::chrono::milliseconds(20));
			Read(count, wait, 999);
			std::this_thread::sleep_for(std::chrono::milliseconds(50));
			EXPECT_FALSE(returned.load(std::memory_order_acquire));
			Read(count, wait, 1);
			waiter.join();
			EXPECT_TRUE(returned.load());
			EXPECT_EQ(count.load(), 0);
		});
	}

	// A writer that adds random sizes to a 64 KB buffer and, when it is too full, waits for a random mark below the
	// room it needs; a reader that reads random amounts at a random pace and sleeps when nothing is unread. The
	// writer wakes the reader only before it sleeps and, now and then, after a write, so the reader is often asleep
	// with bytes unread when the writer waits. With the strict timeout a lost wake-up hangs.
	void Stress(u32 seed, bool strict, u64 waits_wanted)
	{
		constexpr s32 kBuffer = 64 * 1024;
		std::atomic<int> count{0};
		Threading::WorkSema work;
		work.Reset();
		GifRoomWait wait(strict ? kStrictTimeoutUs : 50);
		std::atomic<bool> exit{false};

		std::thread reader([&]() {
			std::mt19937 rng(seed * 31 + 7);
			for (;;)
			{
				work.WaitForWork();
				if (exit.load(std::memory_order_acquire))
					break;
				for (s32 unread; (unread = count.load(std::memory_order_acquire)) != 0;)
				{
					Read(count, wait, std::min<s32>(unread, 1 + rng() % 4096));
					const u32 pace = rng() % 1024;
					if (pace < 1)
						std::this_thread::sleep_for(std::chrono::microseconds(100));
					else if (pace < 200)
						BusyFor(std::chrono::nanoseconds(rng() % 2000));
				}
			}
		});

		std::mt19937 rng(seed);
		u64 waits = 0;
		u64 bad = 0;
		while (waits < waits_wanted)
		{
			const s32 size = 1 + rng() % 8192;
			const s32 room = kBuffer - size;
			if (count.load(std::memory_order_acquire) > room)
			{
				const s32 mark = std::max<s32>(room - static_cast<s32>(rng() % (kBuffer / 4)), 0);
				wait.Wait(count, mark, [&work]() { work.NotifyOfWork(); });
				if (count.load(std::memory_order_acquire) > mark)
					bad++;
				waits++;
			}
			count.fetch_add(size, std::memory_order_acq_rel);
			if (rng() % 8 == 0)
				work.NotifyOfWork();
		}

		while (count.load(std::memory_order_acquire) != 0)
			work.NotifyOfWork();
		exit.store(true, std::memory_order_release);
		work.NotifyOfWork();
		reader.join();
		EXPECT_EQ(bad, 0u) << "seed " << seed << " strict " << strict;
	}

	TEST(GifRoomWait, StressAMillionWaits)
	{
		// Eight runs of 150,000 waits: 1.2 million.
		for (u32 seed = 0; seed < 8; seed++)
		{
			const bool strict = seed < 4;
			RunWithDeadline("StressAMillionWaits", std::chrono::seconds(300), [&]() { Stress(seed, strict, 150'000); });
		}
	}
} // namespace
