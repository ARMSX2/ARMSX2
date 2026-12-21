// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GS/PanelClock.h"
#include "GS/PanelRecord.h"
#include "GS/PanelWorkClock.h"

#include <gtest/gtest.h>

#include <utility>
#include <vector>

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

namespace
{
	// The frame limiter as Throttle runs it over a game that needs `work` a field, nine tenths of it before the
	// vblank, with the lock's pieces as Adjust calls them, on an exact vsync grid. The sound the game makes (a field
	// of its own time a field, resampled by the published rate) against the real time the device plays it in.
	struct LimiterModel
	{
		using Ns = PanelClock::Ns;
		static constexpr Ns field = 16683333;
		PanelRate rate;
		PanelClock clock;
		Achieved achieved;
		// Dynamic Pacing's processor-late vote (work_delta of a millisecond or more at a vsync start), field by field.
		WorkClock work_clock;
		std::vector<bool> votes;
		Ns now = 1000000000, start = now, vblank = 0;
		double made = 0, played = 0;
		int entries = 0, exits = 0, late = 0;
		float entered = 1.0f;
		bool on = false, followed = false, lock = true;
		// Work a field while the lock follows, when not 0: a game bound by the GS or the GPU, whose time the limiter
		// sees only once the MTGS queue is full.
		Ns following_work = 0;
		// When not 0, the work comes in pairs: a field of this, then the rest of two fields' work (a 30 fps game whose
		// EE waits for the GS once a picture).
		Ns pair = 0;
		// The GS's cost a field as the emulator times it (its threads' CPU time, the GPU's), 0 when not timed.
		Ns gs = 0;
		int timed = 0;

		// One field in `every` takes `odd` (by default a stall of six fields).
		void Run(Ns period, Ns work, int fields, int every = 0, Ns odd = 6 * field)
		{
			for (int i = 0; i < fields; i++)
			{
				const Ns even = following_work && on ? following_work : work;
				const Ns w = every && i % every == every / 2 ? odd : pair ? (i % 2 ? pair : 2 * even - pair) : even;
				const Ns begin = now;
				now += w * 9 / 10;
				const Ns target = start + field * 9 / 10;
				const Ns shift = clock.step(period, now, now - now % period, target, field);
				late += clock.restarted == Restart::Late;
				// As Adjust: no work for a field whose vblank was not measured.
				const Ns work = vblank ? vblank + w * 9 / 10 : 0;
				// The performance metrics time the GS in windows of 30 fields.
				const GsCost cost{gs, gs ? static_cast<std::uint32_t>(++timed / 30 + 1) : 0};
				const bool in = lock && rate.track(work, cost, now - target - shift, clock.restarted == Restart::Late, clock.measured, field);
				const bool was = std::exchange(followed, in && clock.commit(shift));
				if (followed)
					start += shift;
				else if (in || was)
					work_clock.reset();
				votes.push_back(work_clock.sample(true, w * 9 / 10, field, now - (start + field * 9 / 10), followed ? shift : 0) >= 1000000);
				const Ns release = std::max(now, start + field * 9 / 10);
				achieved.field(in, release, clock.measured, field, w >= 2 * field);
				if (in && !on)
					entered = achieved.ratio;
				entries += in && !on;
				exits += on && !in;
				on = in;
				// The vblank, and the vsync end's wait or its jump past whole fields.
				now = release + (w - w * 9 / 10);
				vblank = w - w * 9 / 10;
				const Ns delta = now - (start + field);
				work_clock.sample(false, vblank, field, delta, 0);
				if (delta >= field)
					start += delta / field * field;
				else
				{
					now = std::max(now, start + field);
					start += field;
				}
				made += field / achieved.ratio;
				played += now - begin;
			}
		}

		// Sound made less sound played, ms.
		double Drift() const { return (made - played) / 1e6; }
	};

	constexpr LimiterModel::Ns fast = 16432900; // 60.85 Hz
}

TEST(PanelLagModel, AGameThatFallsBehindThePanelLeavesItAndItsSoundKeepsUp)
{
	LimiterModel model;
	model.Run(fast, 15500000, 600);
	ASSERT_TRUE(model.on);
	// The scene gets heavier: the game still holds its own rate (100.5%), not the panel's 101.52%.
	model.Run(fast, 16600000, 3600);
	EXPECT_FALSE(model.on);
	EXPECT_EQ(model.rate.why, Reason::FellBehind);
	EXPECT_EQ(model.entries, 1);
	EXPECT_EQ(model.exits, 1);
	// It leaves on the second field a whole field late.
	EXPECT_LE(model.late, 2);
	EXPECT_EQ(model.achieved.ratio, 1.0f);
	// Sound made and sound played agree to 10 ms over the minute, and not at all by chance at its end.
	EXPECT_LT(std::abs(model.Drift()), 10.0) << model.Drift();
	const double drift = model.Drift();
	model.Run(fast, 16600000, 600);
	EXPECT_NEAR(model.Drift(), drift, 0.1);
}

TEST(PanelLagModel, AGameWithRoomFollowsThePanelAndItsRateIsPublishedAtOnce)
{
	for (const LimiterModel::Ns period : {fast, LimiterModel::Ns{16641704}})
	{
		LimiterModel model;
		model.Run(period, 15500000, 1800);
		// Entering moves the phase onto the vsync once, by up to half a refresh; after that nothing drifts.
		const double drift = model.Drift();
		EXPECT_LT(std::abs(drift), 8.5) << period;
		model.Run(period, 15500000, 1800);
		EXPECT_NEAR(model.Drift(), drift, 0.5) << period;
		EXPECT_EQ(model.entries, 1) << period;
		EXPECT_EQ(model.exits, 0) << period;
		EXPECT_EQ(model.late, 0) << period;
		const double panel = static_cast<double>(LimiterModel::field) / period;
		EXPECT_NEAR(model.entered, panel, panel * 0.0005) << period;
		EXPECT_NEAR(model.achieved.ratio, panel, panel * 0.0005) << period;
	}
}

TEST(PanelLagModel, AGameThatCannotHoldThePanelsRateNeverFollowsIt)
{
	// 100.5% with the limiter off: below the RG 55G1's 101.52%.
	LimiterModel model;
	model.Run(fast, 16600000, 3600);
	EXPECT_EQ(model.entries, 0);
	EXPECT_EQ(model.rate.why, Reason::Slow);
	EXPECT_EQ(model.late, 0);
	EXPECT_LT(std::abs(model.Drift()), 0.1);
}

TEST(PanelLagModel, AGameBoundByTheGsNeverEntersAFasterPanel)
{
	// The RG 55G1 with Metal Gear Solid 3 at 2.47x: the EE needs 14 ms a field, the GS and the GPU 16.6 ms, which holds
	// the game's own rate (16.68 ms) and not the panel's (16.43 ms). The limiter sees the GS only once the MTGS queue
	// is full, so following would show it every other field late; the entry bar sees it first.
	LimiterModel model;
	model.gs = 16600000;
	model.following_work = 16600000;
	model.Run(fast, 14000000, 70 * 60);
	EXPECT_EQ(model.entries, 0);
	EXPECT_EQ(model.rate.why, Reason::Slow);
	EXPECT_EQ(model.late, 0);
	EXPECT_LT(std::abs(model.Drift()), 0.1);
}

TEST(PanelLagModel, AGameNearTheBarWhoseGsWindowsVaryKeepsFollowing)
{
	// Metal Gear Solid 3 at 2.42x on the RG 55G1: the GS's cost averages 16.1 ms a field, within the panel's 16.43, in
	// windows of 14.4 to 17.9. Leaving whenever a few windows read over the period took the lock out 13 times a run.
	LimiterModel model;
	model.gs = 15500000;
	model.Run(fast, 14000000, 600);
	ASSERT_TRUE(model.on);
	for (int window = 0; window < 120; window++)
	{
		model.gs = window % 2 ? 17200000 : 15100000;
		model.Run(fast, 14000000, 30);
	}
	EXPECT_TRUE(model.on);
	EXPECT_EQ(model.exits, 0);
}

TEST(PanelLagModel, AnEntryAfterAStateLoadWaitsForEightWindowsOfTheNewScene)
{
	// Out of the lock (its GS too slow for the panel), a load into a scene whose first two windows read light (16.47
	// and 16.02 ms on the RG 55G1) and the rest 16.6: the lock does not enter on the first two.
	LimiterModel model;
	model.gs = 16600000;
	model.following_work = 16600000;
	model.Run(fast, 14000000, 600);
	ASSERT_FALSE(model.on);
	model.rate.retrain(true);
	const LimiterModel::Ns ramp[] = {16600000, 16470000, 16020000};
	for (int window = 0; window < 12; window++)
	{
		model.gs = window < 3 ? ramp[window] : 16600000;
		model.Run(fast, 14000000, 30);
	}
	EXPECT_EQ(model.entries, 0);
}

TEST(PanelLagModel, AResumeKeepsTheScenesGsAndFollowsAtOnce)
{
	LimiterModel model;
	model.gs = 15000000;
	model.Run(fast, 14000000, 600);
	ASSERT_TRUE(model.on);
	model.rate.retrain(false);
	model.Run(fast, 14000000, 10);
	EXPECT_TRUE(model.on);
}

TEST(PanelLagModel, AStateLoadKeepsFollowingAndASceneThatCannotHoldLeaves)
{
	// Following on a light scene, a load into one bound by the GS: the lock keeps following, the new scene falls late
	// and the lock leaves within three seconds and backs off; the eight windows keep it out after.
	LimiterModel model;
	model.gs = 15000000;
	model.Run(fast, 14000000, 600);
	ASSERT_TRUE(model.on);
	model.rate.retrain(true);
	model.gs = 16600000;
	model.following_work = 16600000;
	model.Run(fast, 14000000, 10);
	EXPECT_TRUE(model.on);
	model.Run(fast, 14000000, 170);
	EXPECT_FALSE(model.on);
	EXPECT_EQ(model.rate.why, Reason::FellBehind);
	model.Run(fast, 14000000, 60 * 60);
	EXPECT_EQ(model.entries, 1);
}

TEST(PanelLagModel, AStateLoadIntoASceneThatFitsKeepsFollowing)
{
	LimiterModel model;
	model.gs = 15000000;
	model.Run(fast, 14000000, 600);
	ASSERT_TRUE(model.on);
	model.rate.retrain(true);
	model.Run(fast, 14000000, 300);
	EXPECT_TRUE(model.on);
	EXPECT_EQ(model.exits, 0);
}

TEST(PanelLagModel, AGameWhoseGsHasRoomStillFollows)
{
	// The same game at 2.42x: the GS needs 16.0 ms, within the panel's period with a hundredth of a field to spare.
	LimiterModel model;
	model.gs = 16000000;
	model.Run(fast, 14000000, 1800);
	EXPECT_EQ(model.entries, 1);
	EXPECT_EQ(model.exits, 0);
	EXPECT_TRUE(model.on);
}

TEST(PanelLagModel, AGameWhoseWorkComesInPairsFallsBehindAndLeaves)
{
	// The RG 55G1 with Metal Gear Solid 3 at 2.47x: a field of 31 ms, then one of 2.2 ms, 100.5% on the mean.
	LimiterModel model;
	model.Run(fast, 15500000, 600);
	ASSERT_TRUE(model.on);
	model.pair = 31000000;
	model.Run(fast, 16600000, 3600);
	EXPECT_FALSE(model.on);
	EXPECT_EQ(model.exits, 1);
	EXPECT_LE(model.late, 3);
	EXPECT_LT(std::abs(model.Drift()), 20.0) << model.Drift();
}

TEST(PanelLagModel, AGameBoundByTheGsLeavesThoughItsLatenessAlternates)
{
	// The RG 55G1 with Metal Gear Solid 3 at 2.47x while it follows: the EE waits for the GS once a picture, so one
	// field of each pair is late by a third of a field and the next catches up, and every two seconds the wait takes a
	// whole refresh and the field, of a little over two fields' work, is a whole field late. On the mean it holds the
	// panel's period; on the panel it shows every other picture late.
	LimiterModel model;
	model.Run(fast, 15500000, 600);
	ASSERT_TRUE(model.on);
	model.pair = 24000000;
	model.following_work = fast;
	model.Run(fast, 15500000, 60, 120, 38000000);
	EXPECT_FALSE(model.on);
	EXPECT_EQ(model.rate.why, Reason::FellBehind);
	EXPECT_EQ(model.exits, 1);
}

TEST(PanelLagModel, OneLongFieldIsNotFallingBehind)
{
	LimiterModel model;
	model.Run(fast, 15500000, 600);
	ASSERT_TRUE(model.on);
	model.Run(fast, 15500000, 3600, 300);
	EXPECT_TRUE(model.on);
	EXPECT_EQ(model.exits, 0);
}

TEST(PanelLagModel, AGameNearTheLineEntersAtMostOnceInTenSeconds)
{
	// Two seconds with room, two without, for a minute.
	LimiterModel model;
	for (int i = 0; i < 15; i++)
	{
		model.Run(fast, 15500000, 120);
		model.Run(fast, 16600000, 120);
	}
	EXPECT_GE(model.entries, 1);
	EXPECT_LE(model.entries, 7);
	EXPECT_LT(std::abs(model.Drift()), 30.0) << model.Drift();
}

TEST(PanelLagModel, AGameThatShowsRoomItDoesNotHaveBacksOff)
{
	// Room at nominal speed, 100.5% while following: it enters, falls behind and leaves, again and again, each time
	// after twice the wait.
	LimiterModel model;
	model.following_work = 16600000;
	model.Run(fast, 14000000, 5 * 60 * 60);
	EXPECT_GE(model.entries, 3);
	EXPECT_LE(model.entries, 6);
	EXPECT_LE(model.late, 2 * model.entries);
	EXPECT_LT(std::abs(model.Drift()), 50.0) << model.Drift();
}

TEST(PanelLagModel, APanelSlowerThanTheGameHasTheSameBarToEnter)
{
	// 59.50 Hz: a game whose work fits the panel's period with a hundredth of a field to spare follows it; one that
	// holds its own rate with nothing to spare does not.
	LimiterModel model;
	model.Run(16807000, 16807000 - LimiterModel::field / 50, 1200);
	EXPECT_EQ(model.entries, 1);
	EXPECT_EQ(model.exits, 0);
	EXPECT_NEAR(model.achieved.ratio, static_cast<double>(LimiterModel::field) / 16807000, 0.0005);
	LimiterModel full;
	full.Run(16807000, LimiterModel::field, 1200);
	EXPECT_EQ(full.entries, 0);
}

TEST(PanelLagModel, DynamicPacingVotesAsWithoutTheLockUnderItsShiftEachField)
{
	// Work that fits the field but one field in sixteen 3 ms over it: Dynamic Pacing's processor-late vote comes on
	// the same fields with the lock moving every deadline to the panel's rate as with the lock out.
	LimiterModel locked, nominal;
	nominal.lock = false;
	for (LimiterModel* model : {&locked, &nominal})
		model->Run(fast, 14000000, 3600, 16, LimiterModel::field + 3000000);
	ASSERT_TRUE(locked.on);
	int votes = 0;
	for (size_t i = 120; i < locked.votes.size(); i++)
	{
		EXPECT_EQ(locked.votes[i], nominal.votes[i]) << "field " << i;
		votes += locked.votes[i];
	}
	EXPECT_GT(votes, 100);
}

TEST(PanelLagModel, TheBackOffSurvivesASpeedToggleAndDecays)
{
	// Out after two leaves, a speed toggle (a stop that keeps the back-off) does not bring the lock back before its
	// wait; five minutes of following later the next wait is one step shorter.
	LimiterModel model;
	model.following_work = 16600000;
	model.Run(fast, 14000000, 1500);
	ASSERT_EQ(model.exits, 2);
	model.rate.stop();
	model.Run(fast, 14000000, 300);
	EXPECT_EQ(model.entries, 2);
	EXPECT_EQ(model.rate.why, Reason::FellBehind);
	LimiterModel steady;
	steady.following_work = 16600000;
	steady.Run(fast, 14000000, 900);
	ASSERT_EQ(steady.exits, 2);
	steady.following_work = 0;
	steady.Run(fast, 14000000, 1500 + 5 * 60 * 60);
	ASSERT_TRUE(steady.on);
	steady.following_work = 16600000;
	const int entries = steady.entries;
	steady.Run(fast, 14000000, 300);
	ASSERT_FALSE(steady.on);
	// The third leave waits 20 s rather than 40.
	steady.following_work = 0;
	steady.Run(fast, 14000000, 1500);
	EXPECT_EQ(steady.entries, entries + 1);
}

TEST(PanelRate, ARestartKeepsTheVerdictAndAStopForgetsIt)
{
	LimiterModel model;
	model.Run(fast, 15500000, 600);
	ASSERT_TRUE(model.rate.following());
	model.rate.retrain();
	EXPECT_TRUE(model.rate.following());
	model.rate.stop();
	EXPECT_FALSE(model.rate.following());
	EXPECT_EQ(model.rate.why, Reason::Measuring);
}

TEST(PanelRate, ASceneAtHalfSpeedLeavesWithinThreeSecondsThoughTheClockReadsSomeFieldsOnTime)
{
	// The RG 55G1 with Metal Gear Solid 3 at 2.47x, after a load into a state whose fields take 30 to 40 ms (the game
	// at 45%), as its trace read: the clock trains again (period 0) and restarts on most fields, so a field reads 4 to
	// 21 ms late and, every second or two, under a quarter of a field; a field late by a whole one has two fields' work
	// and passes for a stall. The lock followed for 5.2 and 12.4 s before it left.
	LimiterModel model;
	model.Run(fast, 15500000, 600);
	ASSERT_TRUE(model.rate.following());
	model.rate.retrain(true);
	constexpr PanelRate::Ns field = LimiterModel::field, work = 36000000;
	PanelRate::Ns time = 0;
	for (int i = 0; model.rate.following() && time < 10000000000; i++, time += work)
	{
		const PanelRate::Ns late = i % 40 == 39 ? 3900000 : 6800000 + i % 6 * 2900000;
		model.rate.track(work, {}, late, late > field, 0, field);
	}
	EXPECT_FALSE(model.rate.following());
	EXPECT_LE(time, 3000000000);
	EXPECT_EQ(model.rate.why, Reason::FellBehind);
}

TEST(PanelAchieved, IsOneWithoutTheLockAndKeepsItsRateOverAStall)
{
	Achieved achieved;
	constexpr Achieved::Ns field = 16683333;
	EXPECT_FALSE(achieved.field(false, 1000, fast, field));
	EXPECT_EQ(achieved.ratio, 1.0f);
	// From the first followed field, the panel's rate.
	Achieved::Ns release = 1000000000;
	EXPECT_TRUE(achieved.field(true, release, fast, field));
	const float panel = achieved.ratio;
	EXPECT_NEAR(panel, static_cast<double>(field) / fast, 0.0001);
	// A second with a stall of a second in it keeps it; so does a clock that trains again (period 0).
	for (int i = 0; i < Achieved::Window; i++)
		achieved.field(true, release += (i == 30 ? 1000000000 : fast), i < 10 ? 0 : fast, field, i == 30);
	EXPECT_EQ(achieved.ratio, panel);
	// Seconds at the game's own rate while it follows: 1.0, never below.
	for (int i = 0; i < 3 * Achieved::Window; i++)
		achieved.field(true, release += field + 300000, fast, field);
	EXPECT_EQ(achieved.ratio, 1.0f);
	achieved.field(false, release, fast, field);
	EXPECT_EQ(achieved.ratio, 1.0f);
}

TEST(PanelAchieved, KeepsThePanelsRateOverStallsOfOneAndThreeFields)
{
	// A field that took one or three fields more (a shader compile) while the game otherwise keeps the panel's rate:
	// the second that holds it still reads the panel's rate.
	for (const int stall : {1, 3})
	{
		Achieved achieved;
		constexpr Achieved::Ns field = 16683333;
		Achieved::Ns release = 1000000000;
		achieved.field(true, release, fast, field);
		const float panel = achieved.ratio;
		int changes = 0;
		for (int i = 0; i < 4 * Achieved::Window; i++)
			changes += achieved.field(true, release += fast + (i == Achieved::Window + 20 ? stall * field : 0), fast, field,
				i == Achieved::Window + 20);
		EXPECT_EQ(changes, 0) << stall;
		EXPECT_NEAR(achieved.ratio, panel, 0.0002) << stall;
	}
}

TEST(PanelAchieved, ShowsAGameThatLosesAFieldEverySecondWhileItFollows)
{
	// A game that keeps the panel's rate but for one field a second a whole field late (a field of ordinary work,
	// not a stall): it plays 60 fields in 60 refreshes and a field, under its own rate, and the published rate says
	// 1.0 after a second, not the panel's.
	Achieved achieved;
	constexpr Achieved::Ns field = 16683333;
	Achieved::Ns release = 1000000000;
	achieved.field(true, release, fast, field);
	for (int i = 0; i < 3 * Achieved::Window; i++)
		achieved.field(true, release += fast + (i % Achieved::Window == 30 ? field : 0), fast, field);
	EXPECT_EQ(achieved.ratio, 1.0f);
}
