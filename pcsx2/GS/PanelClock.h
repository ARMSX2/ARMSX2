// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GS/PanelRequest.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace PanelSync
{
	// Measure guest throughput in limiter ticks, independently of display callbacks.
	struct PanelRate
	{
		using Ticks = std::int64_t;

		void retrain()
		{
			// A state load replaces the workload. Keep the queue decision
			// until we have measured the new one.
			last = elapsed = 0;
			fields = 0;
		}

		bool track(Ticks now, Ticks field)
		{
			constexpr int window = 30;
			if (last)
			{
				// Bound the effect of a single stall or swapchain rebuild.
				elapsed += std::clamp<Ticks>(now - last, 0, 3 * field);
				if (++fields == window)
				{
					// FIFO can pin a slow guest to half refresh. Leave below
					// two-thirds speed, retry within one field of full speed.
					if (elapsed > field * window * 3 / 2)
						tracking = false;
					else if (elapsed <= field * (window + 1))
						tracking = true;
					elapsed = 0;
					fields = 0;
				}
			}
			last = now;
			return tracking;
		}

		bool following() const { return tracking; }

	private:
		Ticks last = 0, elapsed = 0;
		int fields = 0;
		bool tracking = true;
	};

	// All timestamps and intervals use the monotonic clock in nanoseconds.
	struct PanelClock
	{
		using Ns = std::int64_t;
		using Ticket = PanelRequest::Ticket;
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

		Ns step(PanelRequest& queue, Ticket ticket, Ns mode, Ns now, Ns stamp, Ns target, Ns field)
		{
			pending = false;
			restarted = Restart::None;
			if (queue.Read() != ticket)
				return 0;
			// A new surface, new policy or confirmation needs its own interval history.
			if (ticket != revision)
			{
				*this = {};
				revision = ticket;
			}
			if (!Compatible(mode, field))
			{
				queue.Set(ticket, false);
				*this = {};
				return 0;
			}

			// Late fields and bad callbacks invalidate the phase estimate.
			// Keep the compatible queue while we collect fresh intervals.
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

			if (!PanelRequest::Ready(ticket))
			{
				queue.Set(ticket, true);
				return 0;
			}

			auto sorted = history;
			std::sort(sorted.begin(), sorted.begin() + samples);
			const Ns period = (sorted[samples / 2] + sorted[(samples - 1) / 2] + 1) / 2;
			measured = period;
			const Ns diff = stamp - remaining * period / 4 - target;
			const Ns error = std::llround(std::remainder(static_cast<double>(diff), static_cast<double>(period)));
			Ns shift = std::clamp<Ns>(error, -750000, 750000);
			pending = true;
			next_remaining = remaining;
			// Repay one refresh over four fields instead of changing nominal speed.
			if (!next_remaining && std::abs(balance + shift) > period / 2)
				next_remaining = balance + shift > 0 ? -4 : 4;
			if (next_remaining)
			{
				const int direction = next_remaining > 0 ? 1 : -1;
				shift += direction * period / 4;
				next_remaining -= direction;
			}
			return shift;
		}

		// Only advance the phase when the queue is still ready. Use the shift
		// rounded to the limiter's tick precision, which is what it actually applies.
		bool commit(const PanelRequest& queue, Ticket ticket, Ns shift)
		{
			if (!pending || revision != ticket || queue.Read() != ticket)
				return false;
			pending = false;
			remaining = next_remaining;
			deadline += shift;
			balance += shift;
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
			balance = remaining = 0;
			return 0;
		}

		Ticket revision = 0;
		Ns previous = 0, deadline = 0, balance = 0;
		int remaining = 0, next_remaining = 0;
		bool pending = false;
		std::array<Ns, 17> history{};
		std::size_t next = 0, samples = 0;
	};
}
