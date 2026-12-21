// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GS/PanelSync.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <utility>

namespace PanelSync
{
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
				missed = missed && work < 2 * field;
				lates = (lates << 1 | (late > field / 4 && !behind)) & Second;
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
			if (++seen >= 64 && why == Reason::Measuring)
				why = Reason::Slow;
			const Ns bar = period - field / 100;
			if (!timeout && seen >= 64 && period > 0 && average <= bar && (gs.cost <= 0 || (GsTimed() && GsMean() <= bar)))
			{
				why = Reason::None;
				since = 600;
				lates = 0;
				behind = steady = 0;
			}
			return following();
		}

		bool following() const { return why == Reason::None; }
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
		Ns behind = 0;
		int since = 600, seen = 0, timeout = 0, leaves = 0, steady = 0;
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

		Ns step(Ns mode, Ns now, Ns stamp, Ns target, Ns field)
		{
			pending = false;
			restarted = Restart::None;
			// A new display mode needs its own interval history.
			if (mode != known || !Compatible(mode, field))
			{
				*this = {};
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
			const Ns error = std::llround(std::remainder(static_cast<double>(stamp - target - rate), static_cast<double>(period)));
			pending = true;
			return rate + std::clamp<Ns>(error, -750000, 750000);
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
