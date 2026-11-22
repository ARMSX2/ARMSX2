// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The wait policy store (Placement/WaitPolicy.h), and the waits a sleeping group's sites call: each
// blocks without spinning, so the calling thread's spin-time counter does not move. The spinning form
// of each is checked against the same partner, so a counter that never moves is seen to be wrong.

#include <gtest/gtest.h>

#include "GS/GSBackQueue.h"
#include "Placement/WaitPolicy.h"

#include "common/SpinTime.h"
#include "common/Threading.h"

#include <atomic>
#include <chrono>
#include <thread>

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
		std::thread worker([&]() {
			for (;;)
			{
				sema.WaitForWork();
				if (stop.load(std::memory_order_acquire))
					return;
				took.store(true, std::memory_order_release);
				std::this_thread::sleep_for(kPartnerDelay);
			}
		});
		sema.NotifyOfWork();
		while (!took.load(std::memory_order_acquire))
			std::this_thread::yield();

		const u64 before = SpinNs();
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
