// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GS/PanelClock.h"
#include "GS/PanelRecord.h"
#include "GS/PanelWorkClock.h"

#include <gtest/gtest.h>

#include <deque>
#include <random>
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

TEST_F(PanelTest, IsSettledOnceTheDeadlineIsOnThePhase)
{
	// A millisecond of phase error takes two fields at the clock's correction.
	for (int i = 0; i < 5; ++i)
	{
		EXPECT_EQ(tick(), 0);
		EXPECT_FALSE(clock.settled);
	}
	EXPECT_EQ(tick(), -Correction);
	EXPECT_FALSE(clock.settled);
	tick(-1000000 + Correction);
	EXPECT_TRUE(clock.settled);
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
	record.shown.store(21600000);
	record.Reset(5);
	const Record::Snapshot fresh = record.Take(5);
	EXPECT_EQ(record.mode.load(), 0);
	EXPECT_EQ(record.shown.load(), 0);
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
	// Pictures through a compositor that queues them, one latched a refresh: each new picture is ready m0 before
	// the latch less the offset its field's deadline had, with some jitter, plus a refresh for each picture queued
	// ahead of it. A picture past the latch's edge waits a whole refresh, and so does every picture after it (it is
	// shown twice). The deadline takes a move two pictures later and closes on it by the clock's correction a field.
	// A report comes back `delay` presents later.
	struct PhaseModel
	{
		using Ns = PhaseLoop::Ns;
		static constexpr Ns period = 16641704;
		PhaseLoop loop;
		std::deque<std::pair<std::uint32_t, Ns>> pending;
		std::deque<Ns> taken;
		std::uint32_t id = 0;
		Ns deadline = 0, last_margin = 0;
		int moves = 0, moves_late = 0, shown_late = 0;
		// Pictures the compositor holds queued ahead of each new one from the start.
		int depth = 0;
		// When set, every other field reaches its vsync start late (a 30 fps game whose work comes in pairs).
		bool paired = false;
		// When set, the compositor reports on a grid of half refreshes (a 60/120 Hz panel in its 60 Hz mode): a
		// picture ready more than half a refresh before the refresh that shows it reads its margin to the half-refresh
		// tick before that one, and that tick as its earliest present time.
		bool half_grid = false;

		void Run(int presents, double m0, double jitter, int delay = 5, Ns edge = 0)
		{
			for (int i = 0; i < presents; i++)
			{
				++id;
				loop.present(id, true, paired && id % 2 ? Follow::Moving : Follow::Yes);
				taken.push_back(loop.offset);
				if (taken.size() > PhaseLoop::Queued)
					taken.pop_front();
				deadline += std::clamp<Ns>(std::remainder(static_cast<double>(taken.front() - deadline), period), -Correction, Correction);
				const double noise = jitter * std::sin(id * 2.3999632);
				Ns margin = static_cast<Ns>((m0 + noise) * period) - deadline + depth * period;
				while (margin < edge)
				{
					margin += period;
					++depth;
					++shown_late;
				}
				last_margin = margin;
				const Ns slack = half_grid && margin % period >= period / 2 ? period / 2 : 0;
				const std::uint64_t shown = 1000000000000ull + id * static_cast<std::uint64_t>(period);
				pending.emplace_back(id, ShownMargin(margin - slack, shown, shown - slack));
				while (static_cast<int>(pending.size()) > delay)
				{
					const bool moved = loop.record(pending.front().first, pending.front().second, period);
					moves += moved;
					moves_late += moved && i > presents / 2;
					pending.pop_front();
				}
			}
		}
	};
}

namespace
{
	// A compositor that takes one finished picture a refresh and shows it so many refreshes later than it need (the Duo,
	// traced: from its panel's change from 120 to 60 Hz), which no margin shows. Refreshes with no new picture are repeats
	// on the screen and change nothing, one or nine. A picture misses the latch from 0.5 ms before it on. Presented up to
	// 0.12 ms after it, it is taken by the next one and still shown on time: one refresh of the delay moves from behind
	// the latch to before it. Presented later than that, it is only a refresh with no new picture.
	struct PipeModel
	{
		using Ns = PhaseLoop::Ns;
		static constexpr Ns period = 16807000;
		// From the latch to the screen with an empty pipe, and from the present call to the end of the GPU's work.
		static constexpr Ns compositor = period * 9 / 10;
		Ns gpu = period / 20;
		// How far a picture's end wanders to either side, and the refreshes from one picture to the next.
		double jitter = 0.02;
		int every = 1;
		PhaseLoop loop;
		struct Picture
		{
			std::uint32_t id;
			Ns ready, margin, shown;
		};
		static constexpr Ns grace = 120000, setup = 500000;
		std::deque<Picture> queue, reports;
		std::deque<Ns> taken;
		std::uint32_t id = 0;
		Ns now = 1000 * period, deadline = 0, last_shown = 0, latency = 0, start = 0;
		// `duds`: pictures late for the latch that change nothing, before the first that does.
		int repeats = 0, kept, duds = 0;
		std::uint32_t screen = 1;
		bool empty = false;

		// The refreshes too many and the pictures queued before the latch at the start, and the phase the lock enters on.
		PipeModel(int kept, int queued, double phase) : last_shown(now + compositor + kept * period), start(Ns(phase * period)), kept(kept)
		{
			for (int i = 0; i < queued; i++)
				queue.push_back({0, now - period, 0, 0});
		}

		void Run(int refreshes)
		{
			for (int i = 0; i < refreshes; i++, now += period)
			{
				taken.push_back(loop.offset);
				if (taken.size() > PhaseLoop::Queued)
					taken.pop_front();
				deadline += std::clamp<Ns>(std::remainder(static_cast<double>(taken.front() - deadline), period), -Correction, Correction);
				// The deadline moves on past a refresh as the limiter's does, never back.
				const Ns ready = now + start + deadline + gpu + static_cast<Ns>(period * jitter * std::sin((id + 1) * 2.3999632));
				if (i % every == 0)
				{
					loop.present(++id, true, Follow::Yes, ready - gpu, screen);
					queue.push_back({id, ready, 0, 0});
				}
				// The latch at the end of this refresh.
				const Ns latch = now + period;
				if (queue.empty() || queue.front().ready > latch - setup)
				{
					empty = true;
				}
				else
				{
					if (std::exchange(empty, false) && kept && queue.front().ready - gpu <= now + grace)
						kept -= duds ? (duds--, 0) : 1;
					Picture p = queue.front();
					queue.pop_front();
					p.margin = latch - p.ready;
					p.shown = latch + compositor + kept * period;
					repeats += static_cast<int>((p.shown - last_shown) / period) - 1;
					last_shown = p.shown;
					latency = p.shown - p.ready;
					reports.push_back(p);
				}
				while (reports.size() > 4)
				{
					const Picture p = reports.front();
					reports.pop_front();
					p.id && loop.record(p.id, p.margin, period, p.shown);
				}
			}
		}
	};
}

TEST(PanelPhaseLoop, ACompositorThatShowsEveryPictureARefreshTooLateIsBroughtBack)
{
	for (const int kept : {1, 2})
		for (const int queued : {0, 1})
			for (int phase = 0; phase < 20; phase++)
			{
				SCOPED_TRACE(testing::Message() << kept << " " << queued << " " << phase);
				PipeModel model(kept, queued, phase / 20.0);
				// OutRun: the GPU is done as the picture is presented, nine calls of ten within 0.2 ms of their beat.
				model.gpu = 0;
				model.jitter = 0.012;
				model.Run(1800);
				EXPECT_EQ(model.kept, 0);
				EXPECT_LT(model.latency, PipeModel::period * 3 / 2);
				EXPECT_NEAR(static_cast<double>(model.loop.judged) / PipeModel::period, 0.35, 0.08);
				EXPECT_EQ(model.repeats, 0);
			}
}

TEST(PanelPhaseLoop, AWalkPastTheLatchThatTookNothingOffIsMadeOnceMore)
{
	for (const int duds : {1, 2})
	{
		SCOPED_TRACE(duds);
		PipeModel model(1, 0, 0.35);
		model.gpu = 0;
		model.jitter = 0.012;
		model.duds = duds;
		model.Run(3600);
		EXPECT_EQ(model.kept, duds - 1);
		// A walk in vain is a repeat on the screen; after two in a row there are no more.
		EXPECT_EQ(model.repeats, duds);
		EXPECT_NEAR(static_cast<double>(model.loop.judged) / PipeModel::period, 0.35, 0.08);
	}
}

TEST(PanelPhaseLoop, ThePhaseStaysWhereNoPictureIsShownTooLate)
{
	// The GPU's work is in the time after the latch: up to 0.75 refresh of it leaves the phase alone. More than that
	// takes the phase round twice each time the lock starts, for two repeats, not again and again.
	for (const double gpu : {0.05, 0.4, 0.75, 0.95})
	{
		SCOPED_TRACE(gpu);
		PipeModel model(0, 0, 0.0);
		model.gpu = static_cast<PipeModel::Ns>(gpu * PipeModel::period);
		model.Run(3600);
		EXPECT_EQ(model.repeats, gpu > 0.85 ? 2 : 0);
		EXPECT_NEAR(static_cast<double>(model.loop.judged) / PipeModel::period, 0.35, 0.08);
	}
}

TEST(PanelPhaseLoop, AWalkThatCrossedTheLatchMovesOnAtOnce)
{
	// Burnout 3 at 1.5x on the RG 476H, 15 ms of the GPU a picture: past the latch the pictures finish right on it, and the
	// compositor dropped up to every second one until the loop moved on, a batch of 30 later: 10 and 31 repeats a walk.
	PipeModel model(0, 0, 0.0);
	model.gpu = PipeModel::period * 9 / 10;
	while (!model.loop.walk && model.id < 1200)
		model.Run(1);
	ASSERT_GT(model.loop.walk, 0);
	PipeModel::Ns last = 0;
	for (; model.loop.walk; model.Run(1))
		last = model.loop.offset;
	// The move the next batch would make.
	EXPECT_NEAR(std::remainder(static_cast<double>(model.loop.offset - last), static_cast<double>(PipeModel::period)) / PipeModel::period, 0.25, 0.02);
}

TEST(PanelPhaseLoop, TwoWalksInVainAreRememberedOverAStopOfTheLock)
{
	// A game whose GPU needs nearly a refresh a picture, on a compositor that hides nothing, and a clock that trains again
	// every 10 or 20 s (shader compiles): two whole walks in all, not two after each stop. A stop can cut one or two short.
	for (const int every : {1, 2})
		for (const double gpu : {0.9, 0.97})
			for (const int stop : {600, 1200})
			{
				SCOPED_TRACE(testing::Message() << every << " " << gpu << " " << stop);
				PipeModel model(0, 0, 0.0);
				model.gpu = static_cast<PipeModel::Ns>(gpu * PipeModel::period);
				model.every = every;
				// The refreshes that showed a picture for longer than the game has it.
				const auto play = [&](int seconds) {
					const int before = model.repeats;
					for (int i = 0; i < seconds * 60 / stop; i++)
					{
						model.Run(stop);
						model.loop.present(model.id, false, Follow::No, 0, model.screen);
					}
					return model.repeats - before - seconds * 60 * (every - 1) / every;
				};
				EXPECT_LE(play(300), 4);
				EXPECT_EQ(play(300), 0);
				// A refresh hidden later still shows.
				model.kept = 1;
				play(60);
				EXPECT_EQ(model.kept, 0);
				EXPECT_EQ(play(60), 0);
				// Another mode of the screen may hide one that reads the same, one there and back with no present too.
				model.screen += 2;
				EXPECT_GE(play(60), 1);
			}
}

TEST(PanelPhaseLoop, ThePhaseIsNotTakenRoundForAGameThatFinishesItsPicturesUnevenly)
{
	// Burnout 3's intro on the Razr, 30 pictures a second whose ends wander by 8 ms to either side: a picture waits up to
	// 38 ms, since it makes up for the wander, and the time after the latch is as short as it gets.
	for (const int every : {1, 2})
		for (const double gpu : {0.05, 0.4, 0.7})
			for (const double phase : {0.0, 0.3, 0.6, 0.9})
			{
				SCOPED_TRACE(testing::Message() << every << " " << gpu << " " << phase);
				PipeModel model(0, 0, phase);
				model.gpu = static_cast<PipeModel::Ns>(gpu * PipeModel::period);
				model.jitter = 8.0 / 16.8;
				model.every = every;
				for (int i = 0; i < 240; i++)
				{
					model.Run(30);
					ASSERT_EQ(model.loop.walk, 0);
				}
			}
}

TEST(PanelPhaseLoop, SettlesWithTheTenthPercentileAt35PercentOfARefresh)
{
	// At the phase the lock starts from, pictures land 0.71 refresh early on the RG 477V and 0.35 on the RG 476H; Android 14
	// latches a picture up to a quarter refresh before it is finished.
	for (const double m0 : {0.71, 0.35, 0.05, 0.95})
		for (const PhaseModel::Ns edge : {PhaseModel::Ns{0}, -PhaseModel::period / 4})
		{
			PhaseModel model;
			model.Run(1200, m0, 0.04, 5, edge);
			EXPECT_NEAR(static_cast<double>(model.loop.judged) / PhaseModel::period, 0.35, 0.07) << m0 << " " << edge;
			EXPECT_EQ(model.moves_late, 0) << m0 << " " << edge;
			EXPECT_LE(model.moves, 14) << m0 << " " << edge;
		}
}

TEST(PanelPhaseLoop, ACompositorARefreshBehindIsDrainedByLaterFields)
{
	// The Duo and the RG 477V at 60 Hz in Burnout 3: from the lock's entry every picture waits a refresh or two behind
	// another (traced on the Duo: 2.4 refreshes from the present call to shown where 1.4 is shallow, the same phase).
	// Moving the phase later takes the wait away a little at a time while the picture queued ahead covers the longer
	// fields: none is left out and none shown twice.
	for (const int depth : {1, 2})
		for (const double m0 : {0.78, 0.35})
		{
			PhaseModel model;
			model.depth = depth;
			model.Run(1200, m0, 0.03);
			EXPECT_LT(model.last_margin, PhaseModel::period / 2) << depth << " " << m0;
			EXPECT_NEAR(static_cast<double>(model.loop.judged) / PhaseModel::period, 0.35, 0.07) << depth << " " << m0;
			EXPECT_EQ(model.shown_late, 0) << depth << " " << m0;
			// The last of the halving moves can land on the edge of the dead band and take one more, small.
			EXPECT_LE(model.moves_late, 1) << depth << " " << m0;
		}
}

TEST(PanelPhaseLoop, AReportOnAHalfRefreshGridIsJudgedToTheRefreshThatShowedThePicture)
{
	// A 60/120 Hz panel the app's vote switched to its 60 Hz mode: the platform reports the earliest present time on the
	// 120 Hz grid and the margin to it (the RG 477V and the Duo, traced: every picture shown 8.3 ms after its earliest
	// time). Judged to that phantom refresh, the loop held its margin against it and every picture waited 8 ms more.
	for (const double m0 : {0.71, 0.35})
	{
		PhaseModel model;
		model.half_grid = true;
		model.Run(1200, m0, 0.03);
		EXPECT_LT(model.last_margin, PhaseModel::period / 2) << m0;
		EXPECT_NEAR(static_cast<double>(model.loop.judged) / PhaseModel::period, 0.35, 0.07) << m0;
		EXPECT_EQ(model.shown_late, 0) << m0;
	}
}

TEST(PanelPhaseLoop, PicturesReadyJustAfterTheLatchAreMovedLater)
{
	// The Duo, traced: pictures called 2.2 ms before a latch with 2.5 ms of GPU work wait for the next one and read
	// 1.13 refresh. Earlier would put each behind the one before it, a refresh deeper; later takes the wait away.
	PhaseModel model;
	model.Run(1200, 1.13, 0.01);
	EXPECT_LT(model.last_margin, PhaseModel::period / 2);
	EXPECT_EQ(model.shown_late, 0);
}

TEST(PanelPhaseLoop, PicturesFinishedLongAfterTheLatchMoveThePhaseARefreshAtMost)
{
	// Android 14, a scene bound by the GPU: margins of -1 to -2 refreshes whatever the phase, so the tenth percentile
	// never reaches its mark. Where the phase sits still decides how many pictures miss their refresh (Spider-Man 3 on
	// the RG 55G1: 170 repeated refreshes a minute at the phase the lock entered on, 17 an eighth of a refresh later),
	// so the loop moves through one refresh as anywhere else and then holds.
	PhaseLoop loop;
	const PhaseLoop::Ns period = 16432818;
	int moves = 0;
	for (std::uint32_t id = 1; id <= 900; id++)
	{
		loop.present(id, true);
		moves += loop.record(id, -period * (10 + static_cast<int>(id % 10)) / 10, period);
	}
	EXPECT_GE(moves, 4);
	EXPECT_LE(moves, 8);
	EXPECT_TRUE(loop.held);
	EXPECT_LE(std::abs(loop.offset), period / 2);
}

TEST(PanelPhaseLoop, AGpuLateMarginThatJumpsAboutStillHolds)
{
	// Spider-Man 3 on the RG 55G1, Android 14, bound by the GPU: the tenth percentile reads about two thirds of a
	// refresh late whatever the phase, and jumps by more than a sixteenth of a refresh from one batch to the next.
	// A jump up after an earlier move is not the margin following it: the loop still holds after a refresh of moves
	// rather than walking the phase round, and the game faster than the panel with it.
	PhaseLoop loop;
	const PhaseLoop::Ns period = 16432818;
	int moves = 0;
	for (std::uint32_t id = 1; id <= 1800; id++)
	{
		loop.present(id, true);
		const PhaseLoop::Ns jump = (id / PhaseLoop::Pictures) % 2 ? period * 8 / 100 : -period * 8 / 100;
		moves += loop.record(id, -period * 7 / 10 + jump, period);
	}
	EXPECT_TRUE(loop.held);
	EXPECT_LE(moves, 9);
}

TEST(PanelPhaseLoop, AGpuLateMarginHoldsAtThePhaseThatShowedPicturesSoonest)
{
	// Spider-Man 3 on the RG 55G1, traced over four walks of the phase: the margin reads two thirds of a refresh late
	// whatever the phase, but the time from present to shown does not: 1.23 to 1.32 refreshes at 4 to 6 ms earlier,
	// 1.5 to 1.7 at the phase the lock starts from, where pictures also missed their refresh three times a second.
	// After a refresh of moves the loop holds at the phase of the walk that showed its pictures soonest.
	PhaseLoop loop;
	const PhaseLoop::Ns period = 16432818, best = -period * 3 / 10;
	const auto latency = [&](PhaseLoop::Ns offset) {
		const double away = std::remainder(static_cast<double>(offset - best), static_cast<double>(period)) / period;
		return static_cast<PhaseLoop::Ns>(period * (1.25 + 0.4 * std::abs(away) * 2));
	};
	std::uint64_t now = 1000000000000ull;
	for (std::uint32_t id = 1; id <= 1800; id++, now += period)
	{
		loop.present(id, true, Follow::Yes, now);
		const PhaseLoop::Ns jitter = static_cast<PhaseLoop::Ns>(period * 0.05 * std::sin(id * 2.3999632));
		loop.record(id, -period * 7 / 10 + jitter, period, now + latency(loop.offset) + jitter);
	}
	EXPECT_TRUE(loop.held);
	EXPECT_LE(std::abs(std::remainder(static_cast<double>(loop.offset - best), static_cast<double>(period))), period / 8 + 1);
}

TEST(PanelPhaseLoop, AGpuLateMarginDoesNotHoldWhereThePicturesStraddleTheLatch)
{
	// Stuntman on the RG 55G1, traced: 30 pictures a second, each 20.8 ms of the GPU, so the margin is late at every phase
	// and the loop holds after a refresh of moves. A picture waits for the next latch: 1.25 refreshes from its present
	// to the screen and the wait, 1.4 to 2.15 at the phases of the walk. At the one where the pictures finish on the
	// latch six in ten make it, so the median is the least of the walk, and the others are shown a refresh later: held
	// there, two thirds of the gaps on the screen were odd, 520 repeated refreshes a minute.
	PhaseLoop loop;
	const PhaseLoop::Ns period = 16432818;
	const auto wait = [&](std::uint32_t id) {
		const double jitter = 0.06 * std::sin(id * 2.3999632);
		const double phase = -0.48 - static_cast<double>(loop.offset) / period + jitter;
		return phase - std::floor(phase);
	};
	std::uint64_t now = 1000000000000ull;
	for (std::uint32_t id = 1; id <= 900; id++, now += 2 * period)
	{
		loop.present(id, true, Follow::Yes, now);
		loop.record(id, -period * 6 / 10, period, now + static_cast<std::uint64_t>(period * (1.25 + wait(id))));
	}
	ASSERT_TRUE(loop.held);
	int late = 0;
	double longest = 0;
	for (std::uint32_t id = 901; id <= 1000; id++)
	{
		late += wait(id) > 0.5;
		longest = std::max(longest, wait(id));
	}
	EXPECT_EQ(late, 0);
	EXPECT_LT(longest, 0.25);
}

TEST(PanelPhaseLoop, SteersAGameWhoseWorkComesInPairs)
{
	// Every other field reaches its vsync start more than a quarter of a field late: its picture is not judged, and
	// the batch is kept, so the loop steers as for any other game.
	for (const double m0 : {0.71, 0.05})
	{
		PhaseModel model;
		model.paired = true;
		model.Run(2400, m0, 0.03);
		EXPECT_GE(model.moves, 1) << m0;
		EXPECT_NEAR(static_cast<double>(model.loop.judged) / PhaseModel::period, 0.35, 0.07) << m0;
		EXPECT_EQ(model.moves_late, 0) << m0;
	}
}

TEST(PanelPhaseLoop, AHoldFormsThoughTheClockCarriesEachMove)
{
	// At 60 Hz a move is longer than the clock's correction, so for a field or two after it the limiter follows but
	// not yet on the offset. The loop keeps its travel over those fields and holds after a refresh of moves that do
	// not move the margin; a stop of the lock forgets the hold.
	PhaseLoop loop;
	const PhaseLoop::Ns period = 16641704;
	std::uint32_t id = 0;
	int moves = 0;
	for (int round = 0; round < 40; round++)
	{
		for (int i = 0; i < 2; i++)
			loop.present(++id, true, Follow::Moving);
		for (int i = 0; i < PhaseLoop::Pictures + 8; i++)
			loop.present(++id, true, Follow::Yes);
		for (std::uint32_t r = id - PhaseLoop::Pictures + 1; r <= id; r++)
			moves += loop.record(r, period / 20, period);
	}
	EXPECT_TRUE(loop.held);
	EXPECT_LE(moves, 17);
	loop.present(++id, true, Follow::No);
	EXPECT_FALSE(loop.held);
}

TEST(PanelPhaseLoop, HoldsWhenTheMarginDoesNotFollow)
{
	// The Duo at 120 Hz: the margin stays under the target whatever the phase. After a refresh of moves
	// the loop holds the phase instead of turning it round and round.
	PhaseLoop loop;
	const PhaseLoop::Ns period = 8300000;
	std::uint32_t id = 0;
	int moves = 0;
	PhaseLoop::Ns at = 0;
	for (int round = 0; round < 60; round++)
	{
		for (int i = 0; i < PhaseLoop::Pictures + 5; i++)
			loop.present(++id, true);
		for (std::uint32_t r = id - PhaseLoop::Pictures + 1; r <= id; r++)
			moves += loop.record(r, period / 20, period);
		if (round == 30)
			at = loop.offset;
	}
	EXPECT_TRUE(loop.held);
	EXPECT_LE(moves, 14);
	EXPECT_EQ(loop.offset, at);
}

TEST(PanelPhaseLoop, AHoldDoesNotOutliveARestart)
{
	// Held where the margin did not follow; after the lock stops following (a clock restart, a state load)
	// the loop steers again, and its travel starts from nothing.
	PhaseLoop loop;
	const PhaseLoop::Ns period = 16641704;
	std::uint32_t id = 0;
	for (int round = 0; round < 40 && !loop.held; round++)
	{
		for (int i = 0; i < PhaseLoop::Pictures + 8; i++)
			loop.present(++id, true);
		for (std::uint32_t r = id - PhaseLoop::Pictures + 1; r <= id; r++)
			loop.record(r, period / 20, period);
	}
	ASSERT_TRUE(loop.held);
	loop.hold(id + 1);
	EXPECT_FALSE(loop.held);
	for (int i = 0; i < PhaseLoop::Pictures + 8; i++)
		loop.present(++id, true);
	int moves = 0;
	for (std::uint32_t r = id - PhaseLoop::Pictures + 1; r <= id; r++)
		moves += loop.record(r, period / 20, period);
	EXPECT_EQ(moves, 1);
}

TEST(PanelPhaseLoop, KeepsItsOffsetOverAStopUntilTheDisplayChanges)
{
	PhaseLoop loop;
	const PhaseLoop::Ns period = 16641704;
	for (std::uint32_t id = 1; id <= 30; id++)
		loop.present(id, true);
	for (std::uint32_t id = 1; id <= 30; id++)
		loop.record(id, period * 7 / 10, period);
	const PhaseLoop::Ns moved = loop.offset;
	ASSERT_NE(moved, 0);
	// A stop of the lock: the offset stays for the next entry.
	loop.hold(31);
	EXPECT_EQ(loop.offset, moved);
	// The display's period changes by more than half a percent: the offset goes, once.
	loop.present(40, true);
	EXPECT_TRUE(loop.record(40, period / 2, 16807000));
	EXPECT_EQ(loop.offset, 0);
	loop.present(50, true);
	EXPECT_FALSE(loop.record(50, period / 2, 16807000));
}

TEST(PanelPhaseLoop, APictureThatMissedItsLatchCountsAsLate)
{
	// A heavy 30 fps scene: most pictures 40% of a refresh early, four in thirty a little late. The late ones
	// wait for the next latch and read as 95% early; counted as late, they move the phase away from the latch.
	PhaseLoop loop;
	const PhaseLoop::Ns period = 16807000;
	for (std::uint32_t id = 1; id <= 30; id++)
		loop.present(id, true);
	int moves = 0;
	for (std::uint32_t id = 1; id <= 30; id++)
		moves += loop.record(id, id % 7 == 0 ? period * 95 / 100 : period * 4 / 10, period);
	ASSERT_EQ(moves, 1);
	EXPECT_LT(loop.judged, 0);
	EXPECT_LT(loop.offset, 0);
}

TEST(PanelPhaseLoop, JudgesOnlyPicturesPresentedAfterItsLastMove)
{
	PhaseLoop loop;
	const PhaseLoop::Ns period = 16641704;
	for (std::uint32_t id = 1; id <= 40; id++)
		loop.present(id, true);
	// Thirty reports of pictures 0.7 refresh early move the phase once.
	int moves = 0;
	for (std::uint32_t id = 1; id <= 30; id++)
		moves += loop.record(id, period * 7 / 10, period);
	ASSERT_EQ(moves, 1);
	const PhaseLoop::Ns moved = loop.offset;
	EXPECT_GT(moved, 0);
	// The reports still on their way were presented before the move: they change nothing.
	for (std::uint32_t id = 31; id <= 40; id++)
		EXPECT_FALSE(loop.record(id, period * 7 / 10, period));
	for (std::uint32_t id = 41; id <= 100; id++)
		loop.present(id, true);
	// The move (half the error, a sixth of a refresh) reaches the deadline in four fields, and two pictures were
	// queued for the GS before it: those six are not judged either.
	for (std::uint32_t id = 41; id <= 46; id++)
		EXPECT_FALSE(loop.record(id, 0, period));
	for (std::uint32_t id = 47; id <= 75; id++)
		EXPECT_FALSE(loop.record(id, period * 7 / 10 - moved, period));
	EXPECT_TRUE(loop.record(76, period * 7 / 10 - moved, period));
	// Repeats of a picture and reports of unknown presents are not judged; a stretch without the lock
	// starts the count again.
	for (std::uint32_t id = 101; id <= 200; id++)
		loop.present(id, false);
	for (std::uint32_t id = 101; id <= 200; id++)
		EXPECT_FALSE(loop.record(id, 0, period));
	loop.present(201, true);
	loop.hold(202);
	EXPECT_FALSE(loop.record(201, 0, period));
}

TEST(PanelClock, FollowsThePhaseOffsetItIsGiven)
{
	using Ns = PanelClock::Ns;
	constexpr Ns field = 16683333, period = 16641704;
	PanelClock clock;
	Ns target = 1000000000;
	for (int i = 0; i < 400; ++i)
	{
		clock.offset = i < 200 ? 0 : 2000000;
		const Ns stamp = target - target % period;
		const Ns shift = clock.step(period, target, stamp, target, field);
		if (clock.commit(shift))
			target += shift;
		if (i == 199 || i == 399)
			EXPECT_NEAR(std::remainder(static_cast<double>(target - clock.offset), static_cast<double>(period)), 0.0, 2.0) << i;
		target += field;
	}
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
		// The screen runs at a multiple of the game's rate: the limiter only judges the game, as Adjust does.
		bool other = false;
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
				if (other)
					rate.track(work, cost, 0, false, field, field);
				const bool in = !other && lock && rate.track(work, cost, now - target - shift, clock.restarted == Restart::Late, clock.measured, field);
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

TEST(PanelRate, FieldsMissedJustAfterAResumeDoNotCountTowardsALeave)
{
	// Shadow of the Colossus on the RG 55G1, back from Home: a few fields miss while the game gets going again. The lock
	// left half a second after each of four returns and stayed out for 10, 20, 40 and 80 s.
	LimiterModel model;
	model.Run(fast, 15500000, 600);
	ASSERT_TRUE(model.rate.following());
	constexpr PanelRate::Ns field = LimiterModel::field;
	for (int resume = 0; resume < 4; resume++)
	{
		model.rate.retrain();
		for (int i = 0; i < 20 * 60; i++)
		{
			const bool missed = i == 12 || i == 30;
			model.rate.track(15500000, {}, missed ? field : 0, missed, fast, field);
		}
		EXPECT_TRUE(model.rate.following()) << resume;
	}
}

TEST(PanelRate, AGameTooSlowAfterAResumeLeavesOnceItsFirstSecondsAreOver)
{
	constexpr PanelRate::Ns field = LimiterModel::field;
	enum { Slow, Misses, Late };
	for (const int kind : {Slow, Misses, Late})
	{
		SCOPED_TRACE(kind);
		LimiterModel model;
		model.Run(fast, 15500000, 600);
		model.rate.retrain();
		int fields = 0;
		for (; model.rate.following() && fields < 600; fields++)
		{
			const bool missed = kind == Misses && fields % 15 == 14, late = kind == Late && fields % 3 == 0;
			model.rate.track(kind == Slow ? 20000000 : 15500000, {}, kind == Slow || late ? field / 2 : missed ? field : 0, missed, fast, field);
		}
		EXPECT_EQ(model.rate.why, Reason::FellBehind);
		EXPECT_GE(fields, 90);
		EXPECT_LE(fields, 180);
	}
}

TEST(PanelRate, AResumeOutsideTheLockLeavesNoAllowanceForALaterEntry)
{
	constexpr PanelRate::Ns field = LimiterModel::field;
	PanelRate rate;
	rate.retrain();
	for (int i = 0; i < 3600; i++)
		rate.track(20000000, {}, field / 2, false, fast, field);
	ASSERT_FALSE(rate.following());
	for (int i = 0; i < 600 && !rate.following(); i++)
		rate.track(15500000, {}, 0, false, fast, field);
	ASSERT_TRUE(rate.following());
	// Bound by the GS from its first field in the lock: every other one is late.
	int fields = 0;
	for (; rate.following() && fields < 600; fields++)
		rate.track(15500000, {}, fields % 2 ? field / 2 : 0, false, fast, field);
	EXPECT_EQ(rate.why, Reason::FellBehind);
	EXPECT_LE(fields, 60);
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

namespace
{
	// The app's request for the screen's mode, a field at a time over a game of this work, on a screen that can also run
	// at a multiple of the game's rate. `gs` is the GS's cost a field, 0 when not timed.
	struct RequestModel
	{
		using Ns = PanelRate::Ns;
		static constexpr Ns field = LimiterModel::field;
		PanelRate rate;
		ModeRequest request;
		int changes = 0, fields = 0;

		void Run(Ns work, int count, Ns gs = 0, bool possible = true)
		{
			for (int i = 0; i < count; i++)
			{
				const GsCost cost{gs, gs ? static_cast<std::uint32_t>(++fields / 30 + 1) : 0};
				// Late as the limiter sees it: a game slower than its field, only while it follows.
				rate.track(work, cost, rate.following() ? std::max<Ns>(work - field, 0) : 0, false, field, field);
				const bool was = request.wanted;
				changes += request.field(rate, possible) != was;
			}
		}
	};
	constexpr LimiterModel::Ns fits = 10000000, slow = 21000000;

	// A game of light and heavy parts on a 120 Hz screen with a 60 Hz mode: the limiter, the request and the app, which
	// looks at the request every second and switches the screen.
	struct ScreenModel
	{
		using Ns = LimiterModel::Ns;
		LimiterModel limiter;
		ModeRequest request;
		Ns look = limiter.now, changed = 0, shortest_at_120 = 3600 * Ns{1000000000};
		int changes = 0;

		ScreenModel() { limiter.other = true; }

		// Two fields of `work` each, or a long one of `pair` and the rest, for so many seconds of real time. Returns how
		// many of them the screen was at 60 Hz.
		double Play(Ns work, Ns pair, int seconds)
		{
			limiter.pair = pair;
			limiter.gs = work;
			Ns at60 = 0;
			for (const Ns end = limiter.now + seconds * Ns{1000000000}; limiter.now < end;)
			{
				const Ns from = limiter.now;
				limiter.Run(16641704, work, 2);
				request.field(limiter.rate, true);
				request.field(limiter.rate, true);
				at60 += limiter.other ? 0 : limiter.now - from;
				if (limiter.now < look)
					continue;
				look = limiter.now + Ns{1000000000};
				if (limiter.other == request.wanted)
				{
					if (limiter.other && changes)
						shortest_at_120 = std::min(shortest_at_120, limiter.now - changed);
					changed = limiter.now;
					limiter.other = !request.wanted;
					limiter.clock = {};
					limiter.on = limiter.followed = false;
					changes++;
				}
			}
			return at60 / 1e9;
		}
	};
}

TEST(PanelModeRequest, AGameOfLightAndSlowPartsSpendsLittleOfTheSlowOnesAt60Hz)
{
	struct Case
	{
		const char* name;
		int light;
		LimiterModel::Ns work, pair;
	};
	// 60 fps games at 76% speed, and a 30 fps game at 88% whose work comes in pairs of a long field and a short one.
	constexpr LimiterModel::Ns at76 = LimiterModel::field * 100 / 76, at88 = LimiterModel::field * 100 / 88;
	for (const Case& c : {Case{"40 s light", 40, at76, 0}, Case{"15 s light", 15, at76, 0}, Case{"30 fps, 40 s light", 40, at88, 26000000},
			 Case{"30 fps, 15 s light", 15, at88, 26000000}})
	{
		SCOPED_TRACE(c.name);
		ScreenModel m;
		double at60 = 0;
		constexpr int cycles = 12;
		for (int i = 0; i < cycles; i++)
		{
			m.Play(fits, 0, c.light);
			at60 += m.Play(c.work, c.pair, 180);
		}
		// A leave takes a second or two, the game's measure over eight windows of the GS's cost four and a half, and the
		// app up to one.
		EXPECT_LE(at60, 8 * cycles);
		EXPECT_LE(m.changes, 2 * cycles);
	}
}

TEST(PanelModeRequest, AGameThatWandersAboutTheBarDoesNotFlap)
{
	// Work between 5% under the entry bar and 5% over it, another every few seconds, for two hours.
	ScreenModel m;
	std::mt19937 random(1);
	for (const LimiterModel::Ns end = m.limiter.now + 7200 * LimiterModel::Ns{1000000000}; m.limiter.now < end;)
		m.Play(LimiterModel::field * 99 / 100 * (950 + random() % 101) / 1000, 0, 3 + random() % 5);
	EXPECT_LE(m.changes, 2 * 37);
	EXPECT_GE(m.shortest_at_120, 10 * LimiterModel::Ns{1000000000});
}

TEST(PanelModeRequest, WaitsForTheEntryBarAndIsNeverMadeForAGameTooSlow)
{
	RequestModel m;
	m.Run(fits, 200, fits);
	EXPECT_FALSE(m.request.wanted) << "the GS is not measured yet";
	m.Run(fits, 100, fits);
	EXPECT_TRUE(m.request.wanted);
	EXPECT_EQ(m.changes, 1);

	RequestModel ee, gpu;
	ee.Run(slow, 60 * 60);
	gpu.Run(fits, 60 * 60, slow);
	EXPECT_EQ(ee.changes, 0);
	EXPECT_EQ(gpu.changes, 0);
}

TEST(PanelModeRequest, IsKeptOverALeaveAGameComesBackFrom)
{
	RequestModel m;
	m.Run(fits, 300, fits);
	ASSERT_TRUE(m.request.wanted);
	m.Run(slow, 180, slow);
	ASSERT_FALSE(m.rate.following());
	m.Run(fits, 60 * 60, fits);
	EXPECT_TRUE(m.rate.following());
	EXPECT_EQ(m.changes, 1);
}

TEST(PanelModeRequest, AGameNearTheBarChangesTheModeAtMostOnceABackOffStep)
{
	RequestModel m;
	m.Run(fits, 300, fits);
	m.Run(slow, 60 * 60, slow);
	EXPECT_FALSE(m.request.wanted);
	EXPECT_EQ(m.changes, 2);

	// Room at once: the step of the first leave and five seconds, from the withdrawal; a request made stands for the
	// four seconds and more that a leave takes to be measured.
	RequestModel n;
	n.Run(fits, 300, fits);
	int since = 0;
	for (int i = 0; i < 10 * 60 * 60; i++)
	{
		const bool was = n.request.wanted;
		const PanelRate::Ns work = i / 700 % 2 ? fits : slow;
		n.Run(work, 1, work);
		since++;
		if (n.request.wanted != was)
		{
			EXPECT_GE(since, was ? 240 : 900);
			since = 0;
		}
	}
}

TEST(PanelModeRequest, ASpeedToggleKeepsItAndTheSwitchWithdrawsItAtOnce)
{
	RequestModel m;
	m.Run(fits, 300, fits);
	ASSERT_TRUE(m.request.wanted);
	m.rate.stop();
	m.Run(fits, 600, fits);
	EXPECT_EQ(m.changes, 1);
	m.Run(fits, 1, fits, false);
	EXPECT_FALSE(m.request.wanted);
	m.Run(fits, 1, fits);
	EXPECT_TRUE(m.request.wanted);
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
