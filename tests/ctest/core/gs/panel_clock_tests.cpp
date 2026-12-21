// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GS/PanelClock.h"
#include "GS/PanelWorkClock.h"

#include <gtest/gtest.h>

using namespace PanelSync;

TEST(PanelRequest, RejectsLateConfirmationsAndOldObservations)
{
	PanelRequest queue;
	const auto original = queue.Read();
	queue.Invalidate();
	queue.Set(original, true);
	EXPECT_FALSE(queue.Wanted(queue.Read()));
	queue.Set(queue.Read(), true);
	const auto pending = queue.Read();
	EXPECT_TRUE(queue.Wanted(pending));
	EXPECT_FALSE(queue.Ready(pending));
	queue.Set(pending, false);
	queue.Set(queue.Read(), true);
	EXPECT_FALSE(queue.Confirm(pending));
	ASSERT_TRUE(queue.Confirm(queue.Read()));
	const auto ready = queue.Read();
	queue.Set(ready, true);
	EXPECT_EQ(queue.Read(), ready);
	EXPECT_TRUE(queue.Ready(ready));
	queue.Invalidate();
	EXPECT_NE(queue.Read(), ready);
	EXPECT_FALSE(queue.Confirm(ready));
}

namespace
{
	struct PanelTest : testing::Test
	{
		using Ns = PanelClock::Ns;
		PanelRequest queue;
		PanelClock clock;
		static constexpr Ns field = 16683333;
		Ns target = 1000000000;
		Ns tick(Ns phase = -1000000, Ns mode = field, Ns duration = field)
		{
			target += duration;
			const auto ticket = queue.Read();
			const Ns adjustment = clock.step(queue, ticket, mode, target, target + phase, target, duration);
			if (!clock.commit(queue, ticket, adjustment))
			{
				EXPECT_EQ(adjustment, 0);
			}
			target += adjustment;
			return adjustment;
		}

		void activate()
		{
			for (int i = 0; i < 5; ++i)
			{
				EXPECT_EQ(tick(), 0);
				EXPECT_FALSE(queue.Wanted(queue.Read()));
			}
			EXPECT_EQ(tick(), 0);
			ASSERT_TRUE(queue.Wanted(queue.Read()));
			EXPECT_EQ(tick(), 0);
			ASSERT_TRUE(queue.Confirm(queue.Read()));
			for (int i = 0; i < 5; ++i)
				EXPECT_EQ(tick(), 0);
			EXPECT_EQ(tick(), -750000);
		}
	};
}

TEST_F(PanelTest, TrainsAgainAfterConfirmationAndInvalidation)
{
	activate();
	queue.Invalidate();
	activate();
	target += 4000000;
	EXPECT_EQ(tick(), 0);
	EXPECT_TRUE(queue.Ready(queue.Read()));
	EXPECT_EQ(tick(-1000000, 11111111), 0);
	EXPECT_FALSE(queue.Wanted(queue.Read()));
}

TEST_F(PanelTest, CompatibleRetimeRechecksTheQueueWithoutWithdrawingIt)
{
	queue.Recheck();
	EXPECT_FALSE(queue.Wanted(queue.Read()));
	activate();
	const auto before = queue.Read();
	queue.Recheck();
	const auto pending = queue.Read();
	EXPECT_NE(before, pending);
	EXPECT_TRUE(queue.Wanted(pending));
	EXPECT_FALSE(queue.Ready(pending));
	EXPECT_FALSE(queue.Confirm(before));
	ASSERT_TRUE(queue.Confirm(pending));
	for (int i = 0; i < 5; ++i)
		EXPECT_EQ(tick(), 0);
	EXPECT_EQ(tick(), -750000);
	queue.Invalidate();
	queue.Recheck();
	EXPECT_FALSE(queue.Wanted(queue.Read()));
}

TEST_F(PanelTest, RejectsIncompatibleGuestAndDisplayRates)
{
	for (const Ns mode : {0, 8333333, 11111111, 16900001})
		for (int i = 0; i < 20; ++i)
			EXPECT_EQ(tick(-1000000, mode), 0);
	EXPECT_FALSE(queue.Wanted(queue.Read()));
	activate();
	EXPECT_EQ(tick(-1000000, field, 20000000), 0);
	EXPECT_FALSE(queue.Wanted(queue.Read()));
}

TEST_F(PanelTest, CallbackLossRestartsCorrectionsOnTheSameQueue)
{
	activate();
	const auto ready = queue.Read();
	for (int i = 0; i < 60; ++i)
	{
		EXPECT_EQ(tick(-100000000), 0);
		ASSERT_EQ(queue.Read(), ready);
	}
	for (int i = 0; i < 5; ++i)
		EXPECT_EQ(tick(), 0);
	EXPECT_EQ(tick(), -750000);
	EXPECT_EQ(queue.Read(), ready);
}

TEST_F(PanelTest, LateFieldsPreserveAnOutstandingRequest)
{
	for (int i = 0; i < 6; ++i)
		EXPECT_EQ(tick(), 0);
	const auto ticket = queue.Read();
	ASSERT_TRUE(queue.Wanted(ticket));
	for (int i = 0; i < 20; ++i)
	{
		target += field;
		EXPECT_EQ(clock.step(queue, ticket, field, target + field, target, target, field), 0);
		EXPECT_FALSE(clock.commit(queue, ticket, 0));
		ASSERT_EQ(queue.Read(), ticket);
	}
	ASSERT_TRUE(queue.Confirm(ticket));
	for (int i = 0; i < 5; ++i)
		EXPECT_EQ(tick(), 0);
	EXPECT_EQ(tick(), -750000);
}

TEST(PanelRate, SustainedOverloadFallsBackUntilTheGuestCatchesUp)
{
	PanelRate rate;
	constexpr PanelRate::Ticks field = 320320;
	PanelRate::Ticks now = field;
	auto advance = [&](int periods) {
		now += periods * field;
		return rate.track(now, field);
	};

	// An isolated stall must not be able to consume the entire window.
	ASSERT_TRUE(advance(1));
	EXPECT_TRUE(advance(60));
	for (int i = 0; i < 29; ++i)
		EXPECT_TRUE(advance(1));
	for (int i = 0; i < 29; ++i)
		EXPECT_TRUE(advance(2));
	ASSERT_FALSE(advance(2));

	// A compatible retime or state load needs fresh timing samples.
	rate.retrain();
	EXPECT_FALSE(advance(60));

	// Six good intervals at a time can train the clock, but the guest
	// is still losing one field every eight.
	for (int i = 0; i < 120; ++i)
		EXPECT_FALSE(advance(i % 8 == 0 ? 2 : 1));
	for (int i = 0; i < 29; ++i)
		EXPECT_FALSE(advance(1));
	EXPECT_TRUE(advance(1));
}

TEST_F(PanelTest, RejectsLateSurfaceReplacementBetweenObservationAndCommit)
{
	activate();
	const auto ticket = queue.Read();
	target += field;
	const auto adjustment = clock.step(queue, ticket, field, target, target - 250000, target, field);
	ASSERT_NE(adjustment, 0);
	queue.Invalidate();
	EXPECT_FALSE(clock.commit(queue, ticket, adjustment));
	EXPECT_EQ(clock.step(queue, ticket, field, target, target, target, field), 0);
	activate();
}

TEST_F(PanelTest, MissingFutureOrOffRateCallbacksNeverTrain)
{
	for (int i = 0; i < 24; ++i)
	{
		EXPECT_EQ(tick(1), 0);
		EXPECT_EQ(tick(-100000000), 0);
	}
	for (int i = 0; i < 24; ++i)
		EXPECT_EQ(tick(i % 2 ? -5000000 : -1000000), 0);
	EXPECT_FALSE(queue.Wanted(queue.Read()));
}

TEST(PanelClock, ChecksReportedDisplayAndGuestSeparately)
{
	EXPECT_TRUE(PanelClock::Matches(59.54f, 59.94f));
	EXPECT_FALSE(PanelClock::Matches(60, 50));
	EXPECT_FALSE(PanelClock::Matches(60, 0));
	EXPECT_FALSE(PanelClock::Matches(0, 60));
	EXPECT_FALSE(PanelClock::Matches(90, 60));
	EXPECT_FALSE(PanelClock::Matches(120, 60));
}

TEST(PanelClock, RepaysSlipsOverFourFieldsInBothDirections)
{
	using Ns = PanelClock::Ns;
	constexpr Ns field = 16683333;
	for (const Ns period : {16795500, 16432900})
	{
		PanelClock clock;
		PanelRequest queue;
		Ns target = 1000000000;
		int burst = 0, slips = 0;
		for (int i = 0; i < 1000; ++i)
		{
			const auto ticket = queue.Read();
			const Ns stamp = target / period * period;
			const Ns shift = clock.step(queue, ticket, period, target, stamp, target, field);
			if (clock.commit(queue, ticket, shift))
				target += shift;
			else
				EXPECT_EQ(shift, 0);
			target += field;
			if (queue.Wanted(queue.Read()) && !queue.Ready(queue.Read()))
			{
				ASSERT_TRUE(queue.Confirm(queue.Read()));
			}
			if (std::abs(shift) > 750000)
			{
				EXPECT_EQ(shift < 0, period > field);
				++burst;
			}
			else if (burst)
			{
				EXPECT_EQ(burst, 4);
				burst = 0;
				++slips;
			}
		}
		EXPECT_GT(slips, 2);
	}
}

TEST(PanelWorkClock, BothSegmentsCountWithoutInheritingThePhaseShift)
{
	for (const int shift : {-4000, 4000})
	{
		WorkClock clock;
		EXPECT_EQ(clock.sample(true, 15000, 16667, -shift, shift), 0);
		clock.sample(false, 3000, 16667, 1333 - shift, 0);
		EXPECT_EQ(clock.sample(true, 15000, 16667, 1333 - shift, 0), 1333);
		clock.sample(false, 0, 16667, 0, 0);
		EXPECT_EQ(clock.sample(true, 18000, 16667, 3000 - shift, shift), 3000);
		clock.sample(false, 0, 16667, 1333 - shift, 0);
		EXPECT_EQ(clock.sample(true, 0, 16667, -shift, shift), 0);
	}
}

TEST(PanelWorkClock, AWaitAtTheVblankStartIsNotLatenessWithoutAShift)
{
	// The work fits the field: 14 ms to the vblank start, a 1 ms wait there, 3 ms of vblank. The field ends
	// 1.33 ms after its deadline because the wait used up the vblank's share. The next field's 14.7 ms
	// passes the 90% deadline by 1.03 ms though its work is 0.33 ms over budget.
	WorkClock clock;
	EXPECT_EQ(clock.sample(true, 14000, 16667, -1000, 0), -1000);
	clock.sample(false, 3000, 16667, 1333, 0);
	EXPECT_EQ(clock.sample(true, 14700, 16667, 1033, 0), 33);
}

TEST(PanelWorkClock, WorkBeyondTheFieldStaysLateWithoutAShift)
{
	// 17.5 ms of work every 16.67 ms field: the EE never waits and the lateness grows by 0.83 ms a field.
	WorkClock clock;
	WorkClock::Ticks late = clock.sample(true, 16000, 16667, 1000, 0);
	EXPECT_EQ(late, 1000);
	for (int i = 0; i < 4; i++)
	{
		clock.sample(false, 1500, 16667, late - 167, 0);
		const WorkClock::Ticks next = clock.sample(true, 16000, 16667, late + 833, 0);
		EXPECT_EQ(next, late + 833);
		late = next;
	}
}

TEST(PanelWorkClock, SpeedAndSequenceChangesDiscardDebt)
{
	WorkClock clock;
	clock.sample(true, 18000, 16667, 7000, -4000);
	clock.sample(false, 0, 16667, 4000, 0);
	EXPECT_EQ(clock.sample(true, 12000, 20000, -6000, 0), -6000);
	clock.sample(true, 18000, 16667, 7000, -4000);
	EXPECT_EQ(clock.sample(true, 14000, 16667, -1000, 0), -1000);
}
