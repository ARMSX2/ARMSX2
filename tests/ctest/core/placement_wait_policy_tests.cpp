// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The wait policy store (Placement/WaitPolicy.h), and the waits a sleeping group's sites call: each
// blocks without spinning, so the calling thread's spin-time counter does not move. The spinning form
// of each is checked against the same partner, so a counter that never moves is seen to be wrong.

#include <gtest/gtest.h>

#include "GS/GSBackQueue.h"
#include "Placement/WaitPolicy.h"

#include "common/HostSys.h"
#include "common/SpinTime.h"
#include "common/Threading.h"

#include <atomic>
#include <functional>
#include <chrono>
#include <string>
#include <thread>

#if defined(__linux__)
#include <fstream>
#include <sched.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

using namespace Placement;

namespace
{
	// Long enough that a spin of any of the waits (50 us, 4 us) runs out before the partner acts.
	constexpr auto kPartnerDelay = std::chrono::milliseconds(3);

	u64 SpinNs()
	{
		return Threading::t_spin_time_ns.load(std::memory_order_relaxed);
	}

	class WaitPolicyTest : public ::testing::Test
	{
	protected:
		void TearDown() override { ResetWaitPolicy(); }
	};

	// The spin time a wait adds on the calling thread. `wait` blocks until `partner`, run on a second
	// thread after kPartnerDelay, lets it go.
	template <typename Wait, typename Partner>
	u64 SpinOf(Wait&& wait, Partner&& partner)
	{
		std::thread other([&]() {
			std::this_thread::sleep_for(kPartnerDelay);
			partner();
		});
		const u64 before = SpinNs();
		wait();
		const u64 spun = SpinNs() - before;
		other.join();
		return spun;
	}
} // namespace

TEST_F(WaitPolicyTest, EveryGroupStartsAtSpin)
{
	for (size_t g = 0; g < kWaitGroupCount; g++)
	{
		EXPECT_TRUE(WaitSpins(static_cast<WaitGroup>(g)));
		EXPECT_EQ(GetWaitPolicy(static_cast<WaitGroup>(g)), Wait::Spin);
	}
}

TEST_F(WaitPolicyTest, OneGroupSleepsAlone)
{
	SetWaitPolicy(WaitGroup::FrameLimiter, Wait::Sleep);
	for (size_t g = 0; g < kWaitGroupCount; g++)
	{
		const WaitGroup group = static_cast<WaitGroup>(g);
		EXPECT_EQ(WaitSpins(group), group != WaitGroup::FrameLimiter) << WaitGroupName(group);
	}
	SetWaitPolicy(WaitGroup::FrameLimiter, Wait::Spin);
	EXPECT_TRUE(WaitSpins(WaitGroup::FrameLimiter));
}

TEST_F(WaitPolicyTest, ResetPutsEveryGroupBackToSpin)
{
	for (size_t g = 0; g < kWaitGroupCount; g++)
		SetWaitPolicy(static_cast<WaitGroup>(g), Wait::Sleep);
	ResetWaitPolicy();
	for (size_t g = 0; g < kWaitGroupCount; g++)
		EXPECT_TRUE(WaitSpins(static_cast<WaitGroup>(g)));
}

TEST_F(WaitPolicyTest, AForcedPolicyWinsOverThePlanUntilReleased)
{
	// The debug socket holds a group for a measurement; the plan applied meanwhile does not move it.
	ForceWaitPolicy(WaitGroup::EEOnGS, Wait::Sleep);
	SetWaitPolicy(WaitGroup::EEOnGS, Wait::Spin);
	EXPECT_FALSE(WaitSpins(WaitGroup::EEOnGS));
	EXPECT_EQ(ForcedWaitPolicy(WaitGroup::EEOnGS), Wait::Sleep);

	// The plan's choice was kept underneath and comes back on release.
	SetWaitPolicy(WaitGroup::EEOnGS, Wait::Sleep);
	ForceWaitPolicy(WaitGroup::EEOnGS, Wait::Spin);
	EXPECT_TRUE(WaitSpins(WaitGroup::EEOnGS));
	ForceWaitPolicy(WaitGroup::EEOnGS, std::nullopt);
	EXPECT_FALSE(WaitSpins(WaitGroup::EEOnGS));
	EXPECT_FALSE(ForcedWaitPolicy(WaitGroup::EEOnGS).has_value());

	ResetWaitPolicy();
	EXPECT_TRUE(WaitSpins(WaitGroup::EEOnGS));
	EXPECT_FALSE(ForcedWaitPolicy(WaitGroup::EEOnGS).has_value());
}

TEST_F(WaitPolicyTest, SpinTimeIsCountedByTheGroupItWasSpentIn)
{
	const auto group = [](size_t g) { return Threading::t_group_spin_ns[g].load(std::memory_order_relaxed); };
	const u64 limiter = group(static_cast<size_t>(WaitGroup::FrameLimiter));
	const u64 ungrouped = group(Threading::kSpinUngrouped);
	const u64 total = SpinNs();
	{
		SpinIn in(WaitGroup::FrameLimiter);
		Threading::AddSpinTime(1000);
	}
	Threading::AddSpinTime(500);
	EXPECT_EQ(group(static_cast<size_t>(WaitGroup::FrameLimiter)) - limiter, 1000u);
	EXPECT_EQ(group(Threading::kSpinUngrouped) - ungrouped, 500u) << "outside a group's scope a spin is ungrouped";
	EXPECT_EQ(SpinNs() - total, 1500u) << "the thread's total counts both";
}

TEST_F(WaitPolicyTest, NamesRoundTrip)
{
	for (size_t g = 0; g < kWaitGroupCount; g++)
	{
		const WaitGroup group = static_cast<WaitGroup>(g);
		EXPECT_EQ(ParseWaitGroup(WaitGroupName(group)), group);
	}
	EXPECT_EQ(ParseWaitGroup("limiter"), WaitGroup::FrameLimiter);
	EXPECT_EQ(ParseWaitGroup("all"), std::nullopt);
	EXPECT_EQ(ParseWaitGroup(""), std::nullopt);
}

// VU1ForWork, GSBack's back thread, GSForWork after a served read: WaitForWork in place of WaitForWorkWithSpin.
TEST(WaitPolicyPrimitives, WorkSemaWaitForWorkNeverSpins)
{
	Threading::WorkSema sema;
	EXPECT_EQ(SpinOf([&]() { sema.WaitForWork(); }, [&]() { sema.NotifyOfWork(); }), 0u);
	EXPECT_GT(SpinOf([&]() { sema.WaitForWorkWithSpin(); }, [&]() { sema.NotifyOfWork(); }), 0u);
}

// EEOnGS in InitAndReadFIFO: WaitForEmpty in place of WaitForEmptyWithSpin. A worker takes one item
// of work, holds it past the spin window, and goes back to wait.
TEST(WaitPolicyPrimitives, WorkSemaWaitForEmptyNeverSpins)
{
	for (const bool spin : {false, true})
	{
		Threading::WorkSema sema;
		std::atomic<bool> stop{false};
		std::atomic<bool> took{false};
		std::atomic<bool> begun{false};
		std::thread worker([&]() {
			for (;;)
			{
				sema.WaitForWork();
				if (stop.load(std::memory_order_acquire))
					return;
				took.store(true, std::memory_order_release);
				// The hold starts once the wait has begun, so a test thread held off the processor cannot miss it.
				while (!begun.load(std::memory_order_acquire))
					std::this_thread::yield();
				std::this_thread::sleep_for(kPartnerDelay);
			}
		});
		sema.NotifyOfWork();
		while (!took.load(std::memory_order_acquire))
			std::this_thread::yield();

		const u64 before = SpinNs();
		begun.store(true, std::memory_order_release);
		EXPECT_TRUE(spin ? sema.WaitForEmptyWithSpin() : sema.WaitForEmpty());
		const u64 spun = SpinNs() - before;
		if (spin)
			EXPECT_GT(spun, 0u);
		else
			EXPECT_EQ(spun, 0u);

		stop.store(true, std::memory_order_release);
		sema.NotifyOfWork();
		worker.join();
	}
}

// GSForWork at XGKICK: Wait in place of WaitWithSpin.
TEST(WaitPolicyPrimitives, UserspaceSemaphoreWaitNeverSpins)
{
	Threading::UserspaceSemaphore sema;
	EXPECT_EQ(SpinOf([&]() { sema.Wait(); }, [&]() { sema.Post(); }), 0u);
	EXPECT_GT(SpinOf([&]() { sema.WaitWithSpin(); }, [&]() { sema.Post(); }), 0u);
}

// GSBack at the front thread's node wait: SpaceWait::Wait with spin false.
TEST(WaitPolicyPrimitives, SpaceWaitWithoutSpinNeverSpins)
{
	for (const bool spin : {false, true})
	{
		GSBackQueue::SpaceWait space;
		std::atomic<bool> ready{false};
		const u64 spun = SpinOf(
			[&]() { space.Wait([&]() { return ready.load(std::memory_order_acquire); }, spin); },
			[&]() {
				ready.store(true, std::memory_order_release);
				space.NotifyIdle();
			});
		if (spin)
			EXPECT_GT(spun, 0u);
		else
			EXPECT_EQ(spun, 0u);
	}
}

// ---- how late a sleeping wait ran again (NoteOversleep) ----

// The limiter's sleep to its deadline. Sly 3 on the M2 at 19% speed reached its throttles past their deadlines, where
// the sleep has nothing to wait for and returns at once; counted from the deadline, each read 10 to 16 ms late.
TEST(WaitPolicyOversleep, TheLimitersSleepIsLateOnlyPastADeadlineItWasEarlyFor)
{
	EXPECT_EQ(LimiterOversleep(100, 1000, 1030), 30u) << "began before its deadline, ran again 30 ticks after it";
	EXPECT_EQ(LimiterOversleep(100, 1000, 1000), 0u) << "on time";
	EXPECT_EQ(LimiterOversleep(100, 1000, 990), 0u) << "the clock read before the deadline";
	EXPECT_EQ(LimiterOversleep(1200, 1000, 1210), 0u) << "began past its deadline: the frame's lateness, not the sleep's";
	EXPECT_EQ(LimiterOversleep(1000, 1000, 1010), 0u) << "began at its deadline";
}

// A wait released by another thread: how long after the release it ran again, from the releasing thread's stamp. 0 when
// it did not sleep. Measured from the wait's start instead, it would be the partner's 3 ms delay and more.
TEST(WaitPolicyOversleep, ASemaphoreWaitSaysHowLongAfterItsReleaseItRanAgain)
{
	const u64 delay = GetTickFrequency() * kPartnerDelay.count() / 1000;
	const auto check = [&](const char* what, const std::function<u64()>& wait, const std::function<void()>& release) {
		u64 late = 0;
		const u64 begin = GetCPUTicks();
		SpinOf([&]() { late = wait(); }, release);
		const u64 waited = GetCPUTicks() - begin;
		EXPECT_GT(late, 0u) << what;
		EXPECT_LT(late, waited - delay / 2) << what << ": from the release, not from the start of the wait";
	};
	{
		Threading::WorkSema sema;
		check("WorkSema::WaitForWork", [&]() { return sema.WaitForWork(); }, [&]() { sema.NotifyOfWork(); });
		sema.NotifyOfWork();
		EXPECT_EQ(sema.WaitForWork(), 0u) << "work was there";
	}
	{
		Threading::UserspaceSemaphore sema;
		check("UserspaceSemaphore::Wait", [&]() { return sema.Wait(); }, [&]() { sema.Post(); });
		sema.Post();
		EXPECT_EQ(sema.Wait(), 0u);
	}
	{
		// The empty side: a worker holds one item past the delay, then goes back to wait and releases the waiter.
		Threading::WorkSema sema;
		std::atomic<bool> stop{false};
		std::atomic<bool> took{false};
		std::atomic<bool> begun{false};
		std::thread worker([&]() {
			for (;;)
			{
				sema.WaitForWork();
				if (stop.load(std::memory_order_acquire))
					return;
				took.store(true, std::memory_order_release);
				// The hold starts once the wait has begun, so a test thread held off the processor cannot miss it.
				while (!begun.load(std::memory_order_acquire))
					std::this_thread::yield();
				std::this_thread::sleep_for(kPartnerDelay);
			}
		});
		sema.NotifyOfWork();
		while (!took.load(std::memory_order_acquire))
			std::this_thread::yield();
		u64 late = 0;
		const u64 begin = GetCPUTicks();
		begun.store(true, std::memory_order_release);
		EXPECT_TRUE(sema.WaitForEmpty(&late));
		const u64 waited = GetCPUTicks() - begin;
		EXPECT_GT(late, 0u);
		EXPECT_LT(late, waited - delay / 2) << "WorkSema::WaitForEmpty: from the release, not from the start of the wait";
		stop.store(true, std::memory_order_release);
		sema.NotifyOfWork();
		worker.join();
	}
}

// The counters each reader takes once a window of its own (the thread observer, and the controller at the sampler's
// window): per group, in all and the largest, every oversleep once for each reader, whenever the other reads.
TEST(WaitPolicyOversleep, EachReaderGetsEveryGroupsTotalAndLargestOnce)
{
	TakeOversleep(OversleepReader::Observer);
	TakeOversleep(OversleepReader::Controller);
	const u64 ms = GetTickFrequency() / 1000;
	constexpr size_t limiter = static_cast<size_t>(WaitGroup::FrameLimiter);
	NoteOversleep(WaitGroup::FrameLimiter, 2 * ms);
	const std::array<Oversleep, kWaitGroupCount> first = TakeOversleep(OversleepReader::Observer);
	EXPECT_NEAR(first[limiter].total_ms, 2.0, 0.01);
	NoteOversleep(WaitGroup::FrameLimiter, 5 * ms);
	NoteOversleep(WaitGroup::GSForWork, 0);
	const std::array<Oversleep, kWaitGroupCount> controller = TakeOversleep(OversleepReader::Controller);
	EXPECT_NEAR(controller[limiter].total_ms, 7.0, 0.01) << "the observer's read took nothing from the controller";
	EXPECT_NEAR(controller[limiter].largest_ms, 5.0, 0.01);
	EXPECT_EQ(controller[static_cast<size_t>(WaitGroup::GSForWork)].total_ms, 0.0);
	const std::array<Oversleep, kWaitGroupCount> observer = TakeOversleep(OversleepReader::Observer);
	EXPECT_NEAR(observer[limiter].total_ms, 5.0, 0.01);
	EXPECT_NEAR(observer[limiter].largest_ms, 5.0, 0.01);
	for (const OversleepReader reader : {OversleepReader::Observer, OversleepReader::Controller})
	{
		const std::array<Oversleep, kWaitGroupCount> again = TakeOversleep(reader);
		EXPECT_EQ(again[limiter].total_ms, 0.0);
		EXPECT_EQ(again[limiter].largest_ms, 0.0);
	}
}

// ---- the waits a spin caught, and the waits that slept ----
//
// A wait reports whether its spin caught the release. That a wait slept is made certain: its partner releases it only
// once the waiting thread is asleep in the kernel. That a spin catches a release cannot be: the release has to come
// inside the spin's 50 us of wall time, which needs the scheduler to run both threads at once, and no test can make it
// do that. Those tests run the two threads on different processors and try until a spin catches one.

namespace
{
	int CallingThreadId()
	{
#if defined(__linux__)
		return static_cast<int>(syscall(SYS_gettid));
#else
		return 0;
#endif
	}

	// Returns once thread `tid` of this process is asleep in the kernel, or after ten seconds. Where a thread's state
	// cannot be read, after kPartnerDelay, longer than any of the spins.
	void UntilAsleep(int tid)
	{
#if defined(__linux__)
		const std::string path = "/proc/self/task/" + std::to_string(tid) + "/stat";
		const auto give_up = std::chrono::steady_clock::now() + std::chrono::seconds(10);
		while (std::chrono::steady_clock::now() < give_up)
		{
			std::ifstream file(path);
			std::string stat;
			std::getline(file, stat);
			const size_t comm_end = stat.rfind(')'); // the state follows the name, which may hold spaces
			if (comm_end != std::string::npos && comm_end + 2 < stat.size() && stat[comm_end + 2] == 'S')
				return;
			std::this_thread::yield();
		}
		ADD_FAILURE() << "the waiting thread never slept";
#else
		(void)tid;
		std::this_thread::sleep_for(kPartnerDelay);
#endif
	}

	// What `wait` returns when `release` comes only once the calling thread sleeps in it.
	bool ReleasedOnceAsleep(const std::function<bool()>& wait, const std::function<void()>& release)
	{
		const int waiter = CallingThreadId();
		std::thread partner([&]() {
			UntilAsleep(waiter);
			release();
		});
		const bool result = wait();
		partner.join();
		return result;
	}

	// Puts the calling thread on one processor of those allowed and a partner (Partner()) on another, so the two can
	// run at once; puts the caller back when it goes. With one processor allowed, both stay where they were.
	class Apart
	{
	public:
		Apart()
		{
#if defined(__linux__)
			m_saved = sched_getaffinity(0, sizeof(m_before), &m_before) == 0;
			int found = 0;
			for (int cpu = 0; m_saved && cpu < CPU_SETSIZE && found < 2; cpu++)
			{
				if (CPU_ISSET(cpu, &m_before))
					m_cpus[found++] = cpu;
			}
			if (found == 2)
				Pin(m_cpus[0]);
			else
				m_saved = false;
#endif
		}
		~Apart()
		{
#if defined(__linux__)
			if (m_saved)
				sched_setaffinity(0, sizeof(m_before), &m_before);
#endif
		}
		Apart(const Apart&) = delete;
		Apart& operator=(const Apart&) = delete;

		/// Called on the partner thread.
		void Partner() const
		{
#if defined(__linux__)
			if (m_saved)
				Pin(m_cpus[1]);
#endif
		}

	private:
#if defined(__linux__)
		static void Pin(int cpu)
		{
			cpu_set_t one;
			CPU_ZERO(&one);
			CPU_SET(cpu, &one);
			sched_setaffinity(0, sizeof(one), &one);
		}

		cpu_set_t m_before;
		int m_cpus[2] = {};
		bool m_saved = false;
#endif
	};

	// Whether a wait's spin catches a release that comes about 5 us after the wait starts, well inside its 50 us spin,
	// from a partner that is already running on another processor. Tried until one is, for up to ten seconds.
	bool CatchesARelease(const std::function<bool()>& wait, const std::function<void()>& release)
	{
		const Apart apart;
		std::atomic<int> go{0};
		std::atomic<int> done{0};
		std::atomic<bool> stop{false};
		std::thread partner([&]() {
			apart.Partner();
			for (int seen = 0;;)
			{
				int now;
				while ((now = go.load(std::memory_order_acquire)) == seen)
				{
					if (stop.load(std::memory_order_acquire))
						return;
				}
				seen = now;
				const u64 until = GetCPUTicks() + GetTickFrequency() / 200000;
				while (GetCPUTicks() < until)
					;
				release();
				done.store(seen, std::memory_order_release);
			}
		});
		const auto give_up = std::chrono::steady_clock::now() + std::chrono::seconds(10);
		bool caught = false;
		for (int i = 1; !caught && std::chrono::steady_clock::now() < give_up; i++)
		{
			go.store(i, std::memory_order_release);
			caught = wait();
			while (done.load(std::memory_order_acquire) != i)
				std::this_thread::yield();
		}
		stop.store(true, std::memory_order_release);
		partner.join();
		return caught;
	}

	// A worker that takes one item at a time and calls `hold` with it before it goes back to wait, which releases a
	// thread waiting for the queue to empty. `start` runs first on the worker's thread.
	class Worker
	{
	public:
		explicit Worker(std::function<void()> hold, std::function<void()> start = {})
			: m_hold(std::move(hold))
			, m_thread([this, start = std::move(start)]() {
				if (start)
					start();
				for (;;)
				{
					m_sema.WaitForWork();
					if (m_stop.load(std::memory_order_acquire))
						return;
					m_took.store(true, std::memory_order_release);
					m_hold();
				}
			})
		{
		}
		~Worker()
		{
			m_stop.store(true, std::memory_order_release);
			m_sema.NotifyOfWork();
			m_thread.join();
		}
		/// Hands it one item and returns once it holds it.
		void Give()
		{
			m_took.store(false, std::memory_order_release);
			m_sema.NotifyOfWork();
			while (!m_took.load(std::memory_order_acquire))
				std::this_thread::yield();
		}
		Threading::WorkSema& Sema() { return m_sema; }

	private:
		Threading::WorkSema m_sema;
		std::function<void()> m_hold;
		std::atomic<bool> m_stop{false};
		std::atomic<bool> m_took{false};
		std::thread m_thread;
	};

	void BusyFor(std::chrono::microseconds time)
	{
		const auto until = std::chrono::steady_clock::now() + time;
		while (std::chrono::steady_clock::now() < until)
			;
	}
} // namespace

// VU1ForWork, GSBack's back thread, GSForWork after a served read.
TEST(WaitPolicyCaught, WorkSemaWaitForWorkWithSpinSaysWhetherItsSpinFoundTheWork)
{
	Threading::WorkSema sema;
	sema.NotifyOfWork();
	EXPECT_FALSE(sema.WaitForWorkWithSpin()) << "the work was there before any spin";
	EXPECT_FALSE(ReleasedOnceAsleep([&]() { return sema.WaitForWorkWithSpin(); }, [&]() { sema.NotifyOfWork(); }))
		<< "the work came after the spin, and the thread slept";
	EXPECT_TRUE(CatchesARelease([&]() { return sema.WaitForWorkWithSpin(); }, [&]() { sema.NotifyOfWork(); }));
}

// GSForWork at XGKICK.
TEST(WaitPolicyCaught, UserspaceSemaphoreWaitWithSpinSaysWhetherItsSpinTookThePost)
{
	Threading::UserspaceSemaphore sema;
	sema.Post();
	EXPECT_FALSE(sema.WaitWithSpin()) << "the post was there before any spin";
	EXPECT_FALSE(ReleasedOnceAsleep([&]() { return sema.WaitWithSpin(); }, [&]() { sema.Post(); }))
		<< "the post came after the spin, and the thread slept";
	EXPECT_TRUE(CatchesARelease([&]() { return sema.WaitWithSpin(); }, [&]() { sema.Post(); }));
}

// EEOnGS in InitAndReadFIFO.
TEST(WaitPolicyCaught, WorkSemaWaitForEmptyWithSpinSaysWhetherItsSpinSawTheQueueEmpty)
{
	{
		Worker idle([]() {});
		idle.Give();
		std::this_thread::sleep_for(kPartnerDelay); // back asleep: the queue is empty
		bool caught = true;
		EXPECT_TRUE(idle.Sema().WaitForEmptyWithSpin(&caught));
		EXPECT_FALSE(caught) << "the queue was empty before any spin";
	}
	{
		const int waiter = CallingThreadId();
		Worker slow([waiter]() { UntilAsleep(waiter); });
		slow.Give();
		bool caught = true;
		EXPECT_TRUE(slow.Sema().WaitForEmptyWithSpin(&caught));
		EXPECT_FALSE(caught) << "the worker held its item until the thread slept";
	}
	{
		// The worker, on another processor, empties the queue 5 us after it takes the item; tried until a spin sees it.
		const Apart apart;
		Worker quick([]() { BusyFor(std::chrono::microseconds(5)); }, [&apart]() { apart.Partner(); });
		const auto give_up = std::chrono::steady_clock::now() + std::chrono::seconds(10);
		bool caught = false;
		while (!caught && std::chrono::steady_clock::now() < give_up)
		{
			quick.Give();
			EXPECT_TRUE(quick.Sema().WaitForEmptyWithSpin(&caught));
		}
		EXPECT_TRUE(caught);
	}
}

// The limiter's spinning wait is caught when it reaches its deadline by spinning alone; one that sleeps off whole
// milliseconds first sleeps in both policies.
TEST(WaitPolicyCaught, TheLimitersSpinningWaitIsCaughtWhenItSpinsAlone)
{
	EXPECT_TRUE(LimiterSpinsAlone(100, 1000, 0)) << "under a millisecond to spare";
	EXPECT_TRUE(LimiterSpinsAlone(100, 1000, 1)) << "under two: no sleep before the spin";
	EXPECT_FALSE(LimiterSpinsAlone(100, 1000, 2)) << "it sleeps one millisecond first";
	EXPECT_FALSE(LimiterSpinsAlone(1000, 1000, 0)) << "at its deadline: nothing to wait for";
	EXPECT_FALSE(LimiterSpinsAlone(1200, 1000, -1)) << "past its deadline";
}

// The counts each group's sites leave, which the thread observer takes once a window.
TEST(WaitPolicyCaught, EachGroupCountsItsCaughtSpinsAndItsSleepsOnce)
{
	TakeWaitCounts();
	NoteCaught(WaitGroup::VU1ForWork);
	NoteCaught(WaitGroup::VU1ForWork);
	NoteCaught(WaitGroup::VU1ForWork);
	NoteOversleep(WaitGroup::VU1ForWork, 0); // did not sleep
	NoteOversleep(WaitGroup::VU1ForWork, 10);
	NoteOversleep(WaitGroup::VU1ForWork, 20);
	NoteOversleep(WaitGroup::FrameLimiter, 5);
	const std::array<WaitCounts, kWaitGroupCount> counts = TakeWaitCounts();
	for (size_t g = 0; g < kWaitGroupCount; g++)
	{
		const WaitGroup group = static_cast<WaitGroup>(g);
		const u64 caught = group == WaitGroup::VU1ForWork ? 3 : 0;
		const u64 slept = group == WaitGroup::VU1ForWork ? 2 : group == WaitGroup::FrameLimiter ? 1 : 0;
		EXPECT_EQ(counts[g].caught, caught) << WaitGroupName(group);
		EXPECT_EQ(counts[g].slept, slept) << WaitGroupName(group);
	}
	for (const WaitCounts& again : TakeWaitCounts())
	{
		EXPECT_EQ(again.caught, 0u);
		EXPECT_EQ(again.slept, 0u);
	}
}
