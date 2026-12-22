// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GS/PanelSync.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <utility>

namespace PanelSync
{
	// The most the clock moves a field's deadline to bring it onto the phase, ns.
	inline constexpr std::int64_t Correction = 750000;

	// The GS's cost a field as the performance metrics last timed it, and which of their half-second windows that was.
	struct GsCost
	{
		std::int64_t cost = 0;
		std::uint32_t window = 0;
	};

	// Whether the lock follows the panel's rate: only while the game keeps up with it. The lock enters once the
	// game's work in a field fits the panel's period with a hundredth of a field to spare, for a panel faster or slower
	// than the game: the EE's (both of the limiter's segments, its waits left out), averaged over 64 fields, and the
	// GS's as the emulator times it (the most of its threads' CPU time and the GPU's), averaged over the last eight
	// half-second windows of the scene, none from before a state load. The GS's too, since the MTGS queue hides it from
	// the limiter until the queue is full: a game bound by the GS or the GPU shows room at the game's rate that it does
	// not have at a faster panel's. Averages, since a 30 fps game works in pairs, one long field and one short, and its
	// pictures fall unevenly across windows: Metal Gear Solid 3 at 2.47x on the RG 55G1 costs 16.65 ms a field, in
	// windows of 15.3 to 18.0, and the first two windows after a load read 16.47 and 16.02; eight windows never read
	// under the bar of 16.26. From outside the lock, an entry after a load waits for eight windows of the new scene; a
	// resume keeps the scene.
	//
	// It leaves when the game does not keep up: a field late by a whole field twice within ten seconds (the clock
	// restarts for each) when it was not itself a stall of two fields' work or more (a shader compile); or every field
	// later than a quarter of a field, or of more than a field's work, for two seconds; or 15 of the last 60 fields late
	// so after one that was not. That last is a game bound by the GS: its EE waits once a picture, so a field falls late
	// and the next catches up, and its longer waits of a little over two fields look like stalls. A game that holds
	// the panel's rate falls late in a few fields a second at most; one catching up after a stall is late in one run.
	// It does not leave on the GS's cost, which a game near the bar crosses in single windows. A state load keeps the
	// verdict: a new scene that cannot hold the panel's rate shows in its slow fields within a few seconds.
	//
	// After a leave it waits ten seconds before it enters again, twice as long after each further leave, up to 160 s,
	// so a game near the line does not flap. Five minutes of following take a step off again. CPU thread, once a field.
	struct PanelRate
	{
		using Ns = std::int64_t;
		// Reason::None while the lock follows the panel's rate, else why not.
		Reason why = Reason::Measuring;

		// `work` is 0 when the field was not measured and `gs.cost` when the GS is not timed; `late` is
		// how long after the deadline it follows the field reached its vsync start (negative when early); `missed` that
		// the clock restarted for a field a whole field late; `period` the vsync period the clock measured, 0 while it
		// trains. True while it follows.
		bool track(Ns work, GsCost gs, Ns late, bool missed, Ns period, Ns field)
		{
			// Each window once, and not the one a load fell in: it began before it.
			if (gs.cost > 0 && gs.window != gs_window)
			{
				gs_window = gs.window;
				if (!std::exchange(gs_skip, false))
					gs_windows[gs_count++ % gs_windows.size()] = gs.cost;
			}
			if (following())
			{
				// A field that took two fields of work is a stall, not lag.
				missed = missed && work < 2 * field && !grace;
				lates = (lates << 1 | (late > field / 4 && !behind && !grace)) & Second;
				grace -= grace > 0;
				// Fields in a row that were late or took more than a field's work, counted in time, a stall as two fields.
				// The work too, since in a scene that cannot hold the clock trains again and restarts, and reads some of
				// its fields on time.
				const bool slow = late > field / 4 || work > std::max(period, field);
				behind = slow ? behind + std::clamp(work, field, 2 * field) : 0;
				if ((missed && since < 600) || behind >= Ns{2000000000} || std::popcount(lates) >= 15)
				{
					const int left = std::min(leaves + 1, 5);
					*this = {};
					why = Reason::FellBehind;
					leaves = left;
					timeout = 600 << (left - 1);
					return false;
				}
				// Five minutes of following take a step off the back-off.
				if (leaves && ++steady >= 5 * 60 * 60)
				{
					--leaves;
					steady = 0;
				}
				since = missed ? 0 : since + (since < 600);
				return true;
			}
			if (work <= 0)
				return false;
			timeout -= timeout > 0;
			average = seen ? average + (work - average) / 32 : work;
			const bool measured = ++seen >= 64 && (gs.cost <= 0 || GsTimed());
			if (measured && why == Reason::Measuring)
				why = Reason::Slow;
			// Against the game's own field while the clock trains.
			const Ns bar = (period > 0 ? period : field) - field / 100;
			behind_bar = measured && (average > bar || (gs.cost > 0 && GsMean() > bar));
			if (!timeout && measured && period > 0 && !behind_bar)
			{
				why = Reason::None;
				since = 600;
				lates = 0;
				behind = steady = 0;
			}
			return following();
		}

		bool following() const { return why == Reason::None; }
		// Measured and below the bar; after a leave as soon as it is measured again, whatever the wait.
		bool slow() const { return why == Reason::Slow || (why == Reason::FellBehind && behind_bar); }
		// The wait of the current back-off step, in fields.
		int step() const { return 600 << std::max(leaves - 1, 0); }
		// A stop for a speed toggle (fast-forward, slow motion) or a setting: the measure goes, the back-off and a
		// wait after a leave stay. A reset, shutdown or a new display or renderer is `= {}`.
		void stop()
		{
			const PanelRate kept = *this;
			*this = {};
			leaves = kept.leaves;
			timeout = kept.timeout;
			if (kept.why == Reason::FellBehind)
				why = Reason::FellBehind;
		}

		// A state load (a new scene) or a resume: the work so far says nothing about the next fields, and after a load
		// the GS's cost says nothing about the new scene. The verdict and a time-out are kept.
		void retrain(bool scene = false)
		{
			seen = behind = 0;
			lates = 0;
			since = 600;
			grace = scene || !following() ? 0 : 120;
			if (scene)
			{
				gs_count = 0;
				gs_skip = true;
			}
		}

	private:
		// One bit a field, the last 60 while it follows: late by over a quarter of a field after a field that was not.
		static constexpr std::uint64_t Second = (std::uint64_t{1} << 60) - 1;
		std::uint64_t lates = 0;
		bool GsTimed() const { return gs_count >= static_cast<int>(gs_windows.size()); }
		Ns GsMean() const
		{
			Ns sum = 0;
			for (const Ns cost : gs_windows)
				sum += cost;
			return sum / static_cast<Ns>(gs_windows.size());
		}

		Ns average = 0;
		// The GS's cost in the last eight windows of the scene and how many it has had (the first after a load is
		// skipped).
		std::array<Ns, 8> gs_windows{};
		std::uint32_t gs_window = 0;
		int gs_count = 0;
		bool gs_skip = true;
		// Outside the lock, the last field measured was below the entry bar.
		bool behind_bar = false;
		Ns behind = 0;
		// Fields left after a resume inside the lock in which a late or missed one says nothing about the game's speed.
		int grace = 0;
		int since = 600, seen = 0, timeout = 0, leaves = 0, steady = 0;
	};

	// Whether the app asks a screen that runs at a multiple of the game's rate for the game's own: once the lock's entry
	// bar is met, since a game too slow for the lock shows its late pictures sooner on the faster screen. A leave keeps
	// the request until the game is measured again, about five seconds (eight windows of the GS's cost), and longer only
	// while it meets the bar and waits out the lock's back-off. Withdrawn, it is not made again for a step of that
	// back-off and five seconds: a game whose menus fit and whose scenes do not spends those few seconds of a slow scene
	// at the game's rate, and one that wanders about the bar changes the screen 25 to 35 times an hour, about as often as
	// if a leave kept the request for ten seconds. A slow part of 3 to 10 seconds that those ten bridged changes it twice.
	// CPU thread, once a field.
	struct ModeRequest
	{
		bool wanted = false;

		// `possible`: only the screen's rate or the game's speed can keep the lock out.
		bool field(const PanelRate& rate, bool possible)
		{
			wait -= wait > 0;
			const bool want = possible && (wanted ? !rate.slow() : rate.following() && !wait);
			if (wanted && possible && !want)
				wait = rate.step() + 300;
			return wanted = want;
		}

	private:
		int wait = 0;
	};

	// The rate the lock achieves, as a ratio to the game's own, for the audio and the speed readout: 1.0 while it
	// does not follow; from the field it starts, the field over the clock's period; then, each second of fields, the
	// fields over the time between the limiter's releases of them, between 1.0 and the panel's rate. A stall (a field
	// of two fields' work or more: a shader compile) is left out of the second, so that it changes nothing; a field
	// late for any other reason is the game's own rate, and counts. A game that lags behind the panel shows its own
	// rate there until the lock leaves.
	struct Achieved
	{
		using Ns = std::int64_t;
		static constexpr int Window = 60;
		float ratio = 1.0f;

		// One field: whether the lock follows the panel's rate, when the limiter lets the field's vblank start
		// (its deadline, or later when the game is late), the clock's period (0 while it trains), whether the field
		// was a stall. True when the ratio changed.
		bool field(bool in, Ns release, Ns measured, Ns length, bool stall = false)
		{
			period = measured > 0 ? measured : period;
			if (!in || period <= 0)
			{
				fields = 0;
				return Set(1.0f);
			}
			const double panel = static_cast<double>(length) / period;
			const Ns interval = release - last;
			last = release;
			if (!fields++)
			{
				span = counted = 0;
				return ratio == 1.0f && Set(static_cast<float>(panel));
			}
			if (stall || interval <= 0)
				return false;
			span += interval;
			if (++counted < Window)
				return false;
			const double achieved = static_cast<double>(counted) * length / span;
			span = counted = 0;
			return Set(static_cast<float>(std::clamp(achieved, std::min(1.0, panel), std::max(1.0, panel))));
		}

		// The next second starts afresh: the time to here was not the game's.
		void restart() { fields = 0; }

	private:
		bool Set(float next)
		{
			if (std::abs(next - ratio) < 0.0001f)
				return false;
			ratio = next;
			return true;
		}

		Ns last = 0, span = 0, period = 0;
		int fields = 0, counted = 0;
	};

	// The margin a compositor's report gives, to the refresh that showed the picture. A 60/120 Hz panel switched to its
	// 60 Hz mode reports the earliest present time, and the margin to it, on the 120 Hz grid: for a picture ready more
	// than half a refresh early, half a refresh before the refresh that shows it (the RG 477V and the Duo, traced:
	// every picture shown 8.3 ms after its earliest time). The slack between the two is part of the wait. Where they
	// agree, as on a panel held in one mode, nothing changes; a picture queued behind another reads it in its margin
	// there, not as slack.
	constexpr std::int64_t ShownMargin(std::int64_t margin, std::uint64_t actual, std::uint64_t earliest)
	{
		return margin + (actual > earliest ? static_cast<std::int64_t>(actual - earliest) : 0);
	}

	// Steers the lock's phase from the compositor's reports, so that a finished picture is ready a set share
	// of a refresh before the compositor latches it. A report's margin is the latch time less the time the
	// picture was finished, and a later phase makes it smaller. Reports come back three to five refreshes
	// after their present, so the loop judges only pictures its last move has reached: presented after the
	// fields the clock takes to carry the move to the deadline and the two the GS may already hold. It judges
	// the tenth percentile of 30 margins, against 35% of a refresh, room for a picture a few milliseconds later
	// than most. A percentile, not the sign: Android 14 latches a picture before it is finished and still shows it
	// on time. A compositor that queues pictures latches one a refresh, so a picture waiting behind another reads a
	// refresh or two early, and stays so while one arrives a refresh; a later phase takes that wait away a little at a
	// time while the picture queued ahead covers the longer fields, with none left out or shown twice. An earlier
	// phase never shortens it. So the loop judges margins as reported, more than a refresh included, save for a
	// picture that missed the latch the rest of its batch made: it waits for the next one and reads more than half a
	// refresh over the batch's median, and counts as that late. Where the margin does not follow a refresh of moves,
	// the loop holds at the phase of that walk that showed nine pictures in ten soonest after their present. GS thread
	// only.
	struct PhaseLoop
	{
		using Ns = std::int64_t;
		static constexpr int Pictures = 30;
		// Fields the GS may hold made before the CPU took a move or a stop.
		static constexpr std::uint32_t Queued = 2;
		// Added to the vsync's phase, and the last tenth-percentile margin judged.
		Ns offset = 0, judged = 0;
		// The batch's median time from the present call to the picture shown.
		Ns to_screen = 0;
		bool held = false;
		// Pictures left of a walk past the latch. A compositor can show every picture a refresh or two later after its
		// latch than it need, and no margin tells (the Duo, from its panel's change from 120 to 60 Hz: 39 or 52 ms from
		// finished to shown where 22 is normal). Refreshes with no new picture change nothing there, nor does a new swap
		// chain. A picture that just misses the latch does: the next one takes it and it is still shown on time, so a
		// refresh of the delay goes from behind the latch to before it, where the margin has it and the loop takes it away.
		// It has to be presented by then: a tenth of a millisecond after the latch is only a refresh with no new picture.
		// So at rest the loop looks at the time from the present call to the screen less the margin. The GPU's work after
		// the call is in it: 0.9 to 1.65 refreshes in the scenes traced on four devices, 1.8 to 1.9 where the GPU needs 0.9
		// of a refresh (Burnout 3 at 1.5x on the RG 476H), and 1.9 or 2.7 where it is too long. Over 1.75 the phase goes
		// later by 0.15 ms a picture until the margin jumps by a refresh; at a move's own 0.75 ms two walks of thirteen had
		// no picture just before the latch. Then it goes a quarter of a refresh later at once: a GPU near a full refresh
		// finishes its pictures right on the latch there, and the compositor drops up to every second one. The loop settles
		// as after any other move and looks again. After two walks in a row that took less than half a refresh off, that
		// time is this screen's and the game's own: no more walks until it is half a refresh longer, or the screen's mode
		// or the swap chain has changed.
		int walk = 0;

		// One present, and how the limiter followed the panel for the field the GS last took. Moving (the clock
		// carrying a move, or a late field, every other field of a 30 fps game whose work comes in pairs): the
		// picture is not judged and the batch, the travel and a hold are kept. No: the loop starts again. `screen` is
		// how often the screen's mode has changed.
		void present(std::uint32_t id, bool picture, Follow follow = Follow::Yes, std::uint64_t at = 0, std::uint32_t screen = 0)
		{
			if (vain.screen != screen)
				vain = {screen};
			if (follow == Follow::No)
			{
				hold(id + 1);
				return;
			}
			slots[id % slots.size()] = {id, picture && follow == Follow::Yes, at};
			newest = id;
		}

		// One report; true when the offset moved.
		bool record(std::uint32_t id, Ns margin, Ns period, std::uint64_t shown = 0)
		{
			const Slot& slot = slots[id % slots.size()];
			if (held || slot.id != id || !slot.picture || id < first || period <= 0)
				return false;
			// An offset found on another display mode says nothing about this one.
			if (std::abs(period - found) > period / 200)
			{
				found = period;
				if (offset)
				{
					hold(newest + 1);
					offset = 0;
					return true;
				}
			}
			if (walk)
			{
				const bool crossed = margin - previous > period / 2;
				walk = crossed ? 0 : walk - 1;
				previous = margin;
				// Past the latch, the move the next batch would make, at once.
				step_to(crossed ? period / 4 : walk ? 150000 : 0, period);
				// Each picture of the walk counts; after it, those its last step has reached.
				if (walk)
					first = id + 1;
				return walk || crossed;
			}
			shown_after[count] = shown > slot.at && slot.at ? static_cast<Ns>(shown - slot.at) : 0;
			margins[count++] = margin;
			if (count < Pictures)
				return false;
			count = 0;
			std::nth_element(shown_after.begin(), shown_after.begin() + Pictures / 2, shown_after.end());
			to_screen = shown_after[Pictures / 2];
			const Ns soon = to_screen > 0 ? to_screen : Unmeasured;
			// When nine pictures in ten are shown: the median hides a phase where they finish right on the latch.
			std::nth_element(shown_after.begin(), shown_after.begin() + Pictures * 9 / 10, shown_after.end());
			const Ns most = to_screen > 0 ? shown_after[Pictures * 9 / 10] : Unmeasured;
			std::nth_element(margins.begin(), margins.begin() + Pictures / 2, margins.end());
			const Ns median = margins[Pictures / 2];
			for (Ns& m : margins)
				m = m > median + period / 2 ? m - period : m;
			std::nth_element(margins.begin(), margins.begin() + Pictures / 10, margins.end());
			judged = margins[Pictures / 10];
			// The tenth percentile of 30 pictures wanders by about a millisecond: no move within that, half the error
			// otherwise, towards the latch a quarter of a refresh at most and away an eighth. A refresh of wait goes in
			// four moves: the clock closes on an offset the shorter way round, so a move of half a refresh or more
			// would turn into one the other way.
			const Ns error = judged - period * 35 / 100;
			if (std::abs(error) < period * 6 / 100)
			{
				travel = last = 0;
				soonest = Unmeasured;
				const Ns after = soon - median;
				if (soon != Unmeasured)
				{
					const bool walked = behind != Unmeasured, helped = walked && behind - after > period / 2;
					vain.walks = helped ? 0 : vain.walks + walked;
					if (vain.walks == 2)
						vain = {vain.screen, 0, after};
					walk = after > (vain.after ? vain.after + period / 2 : period * (helped ? 5 : 7) / 4) ? Walk : 0;
					behind = walk ? after : Unmeasured;
					previous = median;
				}
				return false;
			}
			const Ns step = std::clamp<Ns>(error / 2, -period / 8, period / 4);
			// More than a whole refresh of moves one way while the margin does not follow them: moving the phase
			// does not move it (a compositor that paces the app itself, a GPU that decides when the picture is
			// ready). Hold a phase until the lock stops following. A margin that came down by half of the last
			// move later starts the count again: a queue draining. Earlier moves always count: a margin bound by
			// the GPU jumps about by more than that from one batch to the next.
			const bool followed = last > 0 && previous - judged >= last / 2;
			const bool walking = !followed && (step > 0) == (last > 0);
			travel = walking ? travel + std::abs(step) : std::abs(step);
			if (!walking || most < soonest)
			{
				soonest = most;
				soonest_at = offset;
			}
			last = step;
			previous = judged;
			if (travel > period)
			{
				// A margin bound by the GPU says nothing of the phase; the time from present to shown does (Spider-Man
				// 3 on the RG 55G1: a quarter of a refresh less at the best phase of a walk than at the worst). Hold at
				// the phase of the walk that showed nine pictures in ten soonest. Not at the least median: that is where
				// pictures finish on the latch and nearly half are shown a refresh later (Stuntman there).
				held = true;
				if (soonest == Unmeasured || soonest_at == offset)
					return false;
				step_to(soonest_at - offset, period);
				return true;
			}
			step_to(step, period);
			return true;
		}

		// The lock does not follow: nothing presented before `next`, nor the pictures the GS holds, says anything
		// about the offset. Whatever the loop learnt about the margin goes too, save for walks that took nothing off.
		void hold(std::uint32_t next)
		{
			const Ns kept = offset, mode = found;
			const Vain walks = vain;
			*this = {};
			vain = walks;
			offset = kept;
			found = mode;
			first = next + Queued;
		}

	private:
		static constexpr Ns Unmeasured = std::numeric_limits<Ns>::max();
		// The most pictures of a walk: most of a refresh.
		static constexpr int Walk = 100;
		void step_to(Ns step, Ns period)
		{
			const Ns next = std::llround(std::remainder(static_cast<double>(offset + step), static_cast<double>(period)));
			const Ns moved = std::abs(static_cast<Ns>(std::remainder(static_cast<double>(next - offset), static_cast<double>(period))));
			offset = next;
			first = newest + 1 + Queued + static_cast<std::uint32_t>((moved + Correction - 1) / Correction);
		}

		struct Slot
		{
			std::uint32_t id = 0;
			bool picture = false;
			std::uint64_t at = 0;
		};
		std::array<Slot, 64> slots{};
		std::array<Ns, Pictures> margins{}, shown_after{};
		int count = 0;
		std::uint32_t first = 0, newest = 0;
		// From the present call to the screen less the margin when the last walk past the latch began.
		Ns behind = Unmeasured;
		// Since the screen's mode last changed (`screen` counts the changes), the walks in a row that did not make it
		// shorter, and what it was after two.
		struct Vain
		{
			std::uint32_t screen = 0;
			int walks = 0;
			Ns after = 0;
		} vain;
		// Moves one way the margin did not follow, the last move and the margin judged before it, and the period the
		// offset was found at. In the walk of those moves, the least time in which nine pictures in ten were shown after
		// their present, and its phase.
		Ns travel = 0, last = 0, previous = 0, found = 0, soonest = Unmeasured, soonest_at = 0;
	};

	// All timestamps and intervals use the monotonic clock in nanoseconds.
	struct PanelClock
	{
		using Ns = std::int64_t;
		static constexpr Ns low = 16300000, high = 16900000;

		static bool Matches(float display_hz, float guest_hz)
		{
			return display_hz >= 1e9 / high && display_hz <= 1e9 / low &&
				guest_hz >= 1e9 / 16800000 && guest_hz <= 1e9 / 16600000;
		}

		static bool Compatible(Ns mode, Ns field)
		{
			return mode >= low && mode <= high && field >= 16600000 && field <= 16800000;
		}

		// Why the last step() threw the interval history away, if it did, and the vsync period it
		// measured last (0 until it has five intervals).
		Restart restarted = Restart::None;
		Ns measured = 0;
		// Where the deadline sits after the vsync, from the phase loop; the caller sets it each field. Whether
		// the last shift put the deadline there, which takes a field per Correction of phase error.
		Ns offset = 0;
		bool settled = false;

		Ns step(Ns mode, Ns now, Ns stamp, Ns target, Ns field)
		{
			pending = settled = false;
			restarted = Restart::None;
			// A new display mode needs its own interval history.
			if (mode != known || !Compatible(mode, field))
			{
				const Ns kept = offset;
				*this = {};
				offset = kept;
				known = mode;
				if (!Compatible(mode, field))
					return 0;
			}

			// Late fields and bad callbacks invalidate the phase estimate.
			if (now - target >= field)
				return restart(0, target, Restart::Late);
			if (stamp <= 0 || stamp > now || now - stamp > 4 * high)
				return restart(0, target, Restart::Stamp);
			if (!previous)
				return restart(stamp, target, Restart::None);
			if (std::abs(target - deadline - field) > 2000000)
				return restart(stamp, target, Restart::Deadline);

			if (stamp != previous)
			{
				const Ns gap = stamp - previous;
				if (gap <= 0 || gap > 4 * high)
					return restart(stamp, target, Restart::Gap);
				const Ns count = (gap + mode / 2) / mode;
				if (count < 1 || count > 4 || gap < count * low || gap > count * high)
					return restart(stamp, target, Restart::Gap);
				history[next] = (gap + count / 2) / count;
				next = (next + 1) % history.size();
				samples = std::min(samples + 1, history.size());
				previous = stamp;
			}
			deadline = target;
			if (samples < 5)
				return 0;

			auto sorted = history;
			std::sort(sorted.begin(), sorted.begin() + samples);
			const Ns period = (sorted[samples / 2] + sorted[(samples - 1) / 2] + 1) / 2;
			measured = period;

			// Each field lasts one refresh, so the game runs at the panel's rate, faster or slower;
			// the clamped correction only takes out the phase's noise.
			const Ns rate = period - field;
			const Ns error = std::llround(std::remainder(static_cast<double>(stamp + offset - target - rate), static_cast<double>(period)));
			pending = true;
			settled = std::abs(error) <= Correction;
			return rate + std::clamp<Ns>(error, -Correction, Correction);
		}

		// The shift as the limiter applied it, rounded to its tick precision; false when step()
		// gave none.
		bool commit(Ns shift)
		{
			if (!pending)
				return false;
			pending = false;
			deadline += shift;
			return true;
		}

	private:
		Ns restart(Ns stamp, Ns target, Restart cause)
		{
			if (previous)
				restarted = cause;
			previous = stamp;
			deadline = target;
			next = samples = 0;
			return 0;
		}

		Ns known = 0, previous = 0, deadline = 0;
		bool pending = false;
		std::array<Ns, 17> history{};
		std::size_t next = 0, samples = 0;
	};
}
