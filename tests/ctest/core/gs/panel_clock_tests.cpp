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

TEST(PanelClock, FollowsAnyCompatiblePanelAtItsOwnRate)
{
	// Every field lasts one refresh: the shift is the rate difference and nothing is repaid later,
	// for panels faster and slower than the game, and the deadline stays on the vsync.
	using Ns = PanelClock::Ns;
	constexpr Ns field = 16683333;
	for (const Ns period : {16300000, 16432900, 16600000, 16641704, 16683333, 16807000, 16880000})
	{
		PanelClock clock;
		const Ns grid = 777777;
		Ns target = 1000000000;
		int followed = 0;
		for (int i = 0; i < 2000; ++i)
		{
			const Ns stamp = target - (target - grid) % period;
			const Ns shift = clock.step(period, target, stamp, target, field);
			if (clock.commit(shift))
			{
				target += shift;
				if (++followed > 15)
				{
					EXPECT_NEAR(shift, period - field, 2) << period << " field " << i;
					EXPECT_NEAR(std::remainder(static_cast<double>(target - grid), static_cast<double>(period)), 0.0, 2.0)
						<< period << " field " << i;
				}
			}
			else
				EXPECT_EQ(shift, 0);
			target += field;
		}
		EXPECT_GT(followed, 1980) << period;
	}
}

TEST(PanelClock, AJitteryVsyncIsFollowedWithoutDrift)
{
	// Android's vsync times carry tens of microseconds of noise. Over a minute the deadline keeps the
	// vsync's mean phase and each field still lasts one refresh on average.
	using Ns = PanelClock::Ns;
	constexpr Ns field = 16683333, period = 16432900;
	PanelClock clock;
	Ns target = 1000000000, sum = 0;
	double phase = 0;
	int followed = 0;
	for (int i = 0; i < 3600; ++i)
	{
		const Ns jitter = (i * 7919 % 81 - 40) * 1000;
		const Ns stamp = target - target % period + jitter;
		const Ns shift = clock.step(period, target, std::min(stamp, target), target, field);
		if (clock.commit(shift))
		{
			target += shift;
			if (++followed > 60)
			{
				sum += shift;
				phase += std::remainder(static_cast<double>(target), static_cast<double>(period));
			}
		}
		target += field;
	}
	ASSERT_GT(followed, 3500);
	EXPECT_NEAR(static_cast<double>(sum) / (followed - 60), static_cast<double>(period - field), 50.0);
	EXPECT_NEAR(phase / (followed - 60), 0.0, 20000.0);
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

TEST(PanelWorkClock, AFollowedRateIsNotLateness)
{
	// The lock moves every field by the panel's rate difference (a field 1.5% short, or 0.75% long).
	// Work that fits the field is never late for Dynamic Pacing, though each deadline is moved.
	for (const WorkClock::Ticks shift : {-250, 125})
	{
		WorkClock clock;
		for (int i = 0; i < 100; i++)
		{
			EXPECT_LE(clock.sample(true, 14000, 16667, -1000 - shift, shift), -1000 + 250) << shift << " field " << i;
			clock.sample(false, 2000, 16667, -500, 0);
		}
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

namespace
{
	// The lock over a panel's vsync, field after field: how often it starts and stops following.
	struct FollowModel
	{
		using Ns = PanelClock::Ns;
		PanelClock clock;
		int entries = 0, exits = 0;
		int restarts[static_cast<int>(Restart::Count)] = {};
		bool on = false;

		void Run(Ns period, Ns field, int seconds, Ns jitter = 0)
		{
			Ns target = 1000000000;
			Ns vsync = target - target % period + 333;
			int refresh = 0;
			for (const Ns end = target + seconds * Ns{1000000000}; target < end;)
			{
				target += field;
				while (vsync + period <= target)
				{
					vsync += period;
					++refresh;
				}
				// Android's time for each vsync, with the measuring noise of the device.
				const Ns stamp = vsync + ((refresh & 1) ? jitter : -jitter);
				// Android reports its nominal mode, not the measured period.
				const Ns shift = clock.step(16666667, target, std::min(stamp, target), target, field);
				const bool now_on = clock.commit(shift);
				restarts[static_cast<int>(clock.restarted)]++;
				if (now_on)
					target += shift;
				entries += now_on && !on;
				exits += on && !now_on;
				on = now_on;
			}
		}
	};
}

TEST(PanelFollowModel, APanelFasterOrSlowerThanTheGameIsFollowedWithoutABreak)
{
	constexpr FollowModel::Ns field = 16683333;
	// 60.85, 60.09 and 60.00 Hz; the game's own rate; 59.50 Hz, a 60 Hz handheld panel that runs slow.
	for (const FollowModel::Ns period : {FollowModel::Ns{16432900}, FollowModel::Ns{16641704}, FollowModel::Ns{16666667}, field,
			 FollowModel::Ns{16807000}})
	{
		FollowModel model;
		model.Run(period, field, 30);
		EXPECT_EQ(model.entries, 1) << period;
		EXPECT_EQ(model.exits, 0) << period;
	}
}

TEST(PanelFollowModel, APanelAtTheGamesOwnRateDoesNotFlap)
{
	// The vsync times carry a few microseconds of noise either way.
	constexpr FollowModel::Ns field = 16683333;
	FollowModel model;
	model.Run(field, field, 60, 4000);
	for (int i = 1; i < static_cast<int>(Restart::Count); i++)
		EXPECT_EQ(model.restarts[i], 0) << Name(static_cast<Restart>(i));
	EXPECT_EQ(model.entries, 1);
	EXPECT_EQ(model.exits, 0);
}

TEST(PanelFollowModel, APanelThatTurnsSlowIsStillFollowed)
{
	constexpr FollowModel::Ns field = 16683333;
	FollowModel model;
	model.Run(field, field, 5);
	ASSERT_TRUE(model.on);
	// The model starts a new vsync grid, a jump in phase the clock may restart for once.
	model.Run(16807000, field, 5);
	EXPECT_TRUE(model.on);
	EXPECT_LE(model.exits, 1);
}
