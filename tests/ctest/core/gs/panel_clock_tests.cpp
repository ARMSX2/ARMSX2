// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GS/PanelClock.h"
#include "GS/PanelRecord.h"
#include "GS/PanelWorkClock.h"

#include <gtest/gtest.h>

using namespace PanelSync;

namespace
{
	struct PanelTest : testing::Test
	{
		using Ns = PanelClock::Ns;
		PanelClock clock;
		static constexpr Ns field = 16683333;
		Ns target = 1000000000;
		Ns tick(Ns phase = -1000000, Ns mode = field, Ns duration = field)
		{
			target += duration;
			const Ns adjustment = clock.step(mode, target, target + phase, target, duration);
			if (!clock.commit(adjustment))
			{
				EXPECT_EQ(adjustment, 0);
			}
			target += adjustment;
			return adjustment;
		}

		// Five intervals train the clock; the sixth field moves.
		void activate()
		{
			for (int i = 0; i < 5; ++i)
				EXPECT_EQ(tick(), 0);
			EXPECT_EQ(tick(), -750000);
		}
	};
}

TEST_F(PanelTest, TrainsAgainAfterADisplayModeChange)
{
	activate();
	EXPECT_EQ(tick(-1000000, 11111111), 0);
	activate();
	target += 4000000;
	EXPECT_EQ(tick(), 0);
	EXPECT_EQ(clock.restarted, Restart::Deadline);
}

TEST_F(PanelTest, RejectsIncompatibleGuestAndDisplayRates)
{
	for (const Ns mode : {0, 8333333, 11111111, 16900001})
		for (int i = 0; i < 20; ++i)
			EXPECT_EQ(tick(-1000000, mode), 0);
	activate();
	EXPECT_EQ(tick(-1000000, field, 20000000), 0);
}

TEST_F(PanelTest, CallbackLossRestartsCorrections)
{
	activate();
	for (int i = 0; i < 60; ++i)
		EXPECT_EQ(tick(-100000000), 0);
	activate();
}

TEST_F(PanelTest, LateFieldsRestartTheClock)
{
	activate();
	for (int i = 0; i < 20; ++i)
	{
		target += field;
		EXPECT_EQ(clock.step(field, target + field, target, target, field), 0);
		EXPECT_FALSE(clock.commit(0));
		EXPECT_EQ(clock.restarted, i ? Restart::None : Restart::Late);
	}
	activate();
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

TEST_F(PanelTest, MissingFutureOrOffRateCallbacksNeverTrain)
{
	for (int i = 0; i < 24; ++i)
	{
		EXPECT_EQ(tick(1), 0);
		EXPECT_EQ(tick(-100000000), 0);
	}
	for (int i = 0; i < 24; ++i)
		EXPECT_EQ(tick(i % 2 ? -5000000 : -1000000), 0);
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
		Ns target = 1000000000;
		int burst = 0, slips = 0;
		for (int i = 0; i < 1000; ++i)
		{
			const Ns stamp = target / period * period;
			const Ns shift = clock.step(period, target, stamp, target, field);
			if (clock.commit(shift))
				target += shift;
			else
				EXPECT_EQ(shift, 0);
			target += field;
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

TEST(PanelReason, EveryReasonAndRestartHasAName)
{
	for (int i = 0; i < static_cast<int>(Reason::Count); i++)
		EXPECT_STRNE(Name(static_cast<Reason>(i)), "unknown");
	for (int i = 0; i < static_cast<int>(Restart::Count); i++)
		EXPECT_STRNE(Name(static_cast<Restart>(i)), "unknown");
}

TEST(PanelReason, OnlyAMailboxChainOnTheWindowLetsTheLockRun)
{
	// VkPresentModeKHR: immediate 0, mailbox 1, FIFO 2 (frame generation's), FIFO relaxed 3; -1 is no chain.
	EXPECT_EQ(Chain(-1, true), Reason::Renderer);
	EXPECT_EQ(Chain(0, true), Reason::PresentMode);
	EXPECT_EQ(Chain(2, true), Reason::PresentMode);
	EXPECT_EQ(Chain(3, true), Reason::PresentMode);
	EXPECT_EQ(Chain(1, true), Reason::None);
	// The software renderer presents through the Vulkan device on Android; the lock is the hardware renderer's.
	EXPECT_EQ(Chain(1, false), Reason::Renderer);
	EXPECT_EQ(Record{}.present_mode.load(), -1);
}

TEST_F(PanelTest, NamesWhyTheClockLostItsTraining)
{
	// Waiting for the first callback loses nothing.
	EXPECT_EQ(tick(1), 0);
	EXPECT_EQ(clock.restarted, Restart::None);

	activate();
	target += field;
	EXPECT_EQ(clock.step(field, target + field, target, target, field), 0);
	EXPECT_EQ(clock.restarted, Restart::Late);

	clock = {};
	activate();
	EXPECT_EQ(tick(1), 0);
	EXPECT_EQ(clock.restarted, Restart::Stamp);

	clock = {};
	activate();
	target += 4000000;
	EXPECT_EQ(tick(), 0);
	EXPECT_EQ(clock.restarted, Restart::Deadline);

	clock = {};
	activate();
	EXPECT_EQ(tick(-5000000), 0);
	EXPECT_EQ(clock.restarted, Restart::Gap);

	// Training afresh restarts nothing.
	clock = {};
	for (int i = 0; i < 5; ++i)
	{
		EXPECT_EQ(tick(), 0);
		EXPECT_EQ(clock.restarted, Restart::None);
	}
}

TEST(PanelRecord, KeepsTheLastChangesInOrderAndCountsTheSession)
{
	Record record;
	record.Reset(1000);
	EXPECT_EQ(record.Take(1000).count, 0u);
	EXPECT_TRUE(record.Take(1000).valid);
	EXPECT_FALSE(record.Take(1000).seen[static_cast<std::size_t>(Record::Kind::Display)]);

	for (int i = 0; i < 40; i++)
	{
		Record::Change change;
		change.kind = i % 2 ? Record::Kind::Display : Record::Kind::Limiter;
		change.reason = Reason::Mismatch;
		change.value = static_cast<float>(i);
		record.Note(change, 1000 + i * 1000000);
	}
	Record::Change vote;
	vote.kind = Record::Kind::Vote;
	vote.event = 1;
	vote.value = 60.0f;
	record.Note(vote, 1000 + 40 * 1000000);
	record.Restarted(Restart::None);
	record.Restarted(Restart::Late);
	record.Restarted(Restart::Late);
	record.Restarted(Restart::Gap);

	const Record::Snapshot snap = record.Take(1000 + 41 * 1000000);
	EXPECT_EQ(snap.total, 41u);
	EXPECT_EQ(snap.now, 41000000);
	ASSERT_EQ(snap.count, Record::Size);
	// Oldest first: the first 9 fell out of the ring.
	EXPECT_EQ(snap.changes.front().value, 9.0f);
	EXPECT_EQ(snap.changes.front().ns, 9000000);
	EXPECT_EQ(snap.changes.back().kind, Record::Kind::Vote);
	EXPECT_EQ(snap.last[static_cast<std::size_t>(Record::Kind::Display)].value, 39.0f);
	EXPECT_EQ(snap.last[static_cast<std::size_t>(Record::Kind::Limiter)].value, 38.0f);
	// A display change carries no reason.
	EXPECT_EQ(snap.reasons[static_cast<std::size_t>(Reason::Mismatch)], 20u);
	EXPECT_EQ(snap.votes, 1u);
	EXPECT_EQ(snap.restarts[static_cast<std::size_t>(Restart::Late)], 2u);
	EXPECT_EQ(snap.restarts[static_cast<std::size_t>(Restart::Gap)], 1u);
	EXPECT_EQ(snap.restarts[static_cast<std::size_t>(Restart::None)], 0u);
	for (int i = 0; i < static_cast<int>(Restart::Count); i++)
		EXPECT_STRNE(Name(static_cast<Restart>(i)), "unknown");

	record.mode.store(16666666);
	record.Reset(5);
	const Record::Snapshot fresh = record.Take(5);
	EXPECT_EQ(record.mode.load(), 0);
	EXPECT_EQ(fresh.total, 0u);
	EXPECT_EQ(fresh.votes, 0u);
	EXPECT_EQ(fresh.restarts[static_cast<std::size_t>(Restart::Late)], 0u);
	EXPECT_FALSE(fresh.seen[static_cast<std::size_t>(Record::Kind::Vote)]);
}

TEST(PanelRecord, AProcessThatNeverBootedTimesFromItsFirstChange)
{
	Record record;
	EXPECT_FALSE(record.Take(5000).valid);
	EXPECT_EQ(record.Take(5000).now, 0);
	Record::Change display;
	display.kind = Record::Kind::Display;
	display.value = 60.0f;
	record.Note(display, 7000000000);
	const Record::Snapshot snap = record.Take(7002000000);
	EXPECT_FALSE(snap.valid);
	ASSERT_EQ(snap.count, 1u);
	EXPECT_EQ(snap.changes[0].ns, 0);
	EXPECT_EQ(snap.now, 2000000);
}
