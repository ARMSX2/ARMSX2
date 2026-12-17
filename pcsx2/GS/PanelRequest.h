// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include <atomic>
#include <cstdint>

namespace PanelSync
{
	// The low bits describe the queue. Every new request or invalidation changes the
	// revision, so a late confirmation cannot authorize a different surface or session.
	class PanelRequest
	{
	public:
		using Ticket = std::uint64_t;

		Ticket Read() const { return m_state.load(std::memory_order_acquire); }
		static bool Wanted(Ticket ticket) { return (ticket & Mask) != 0; }
		static bool Ready(Ticket ticket) { return (ticket & Mask) == Confirmed; }

		void Invalidate()
		{
			Ticket old = Read();
			while (!m_state.compare_exchange_weak(old, Next(old), std::memory_order_acq_rel))
			{
			}
		}

		// A compatible guest retime needs fresh samples, but the same window
		// and queue. Ask graphics to verify it again without withdrawing it.
		void Recheck()
		{
			Ticket ticket = Read();
			if (Ready(ticket))
				m_state.compare_exchange_strong(ticket, Next(ticket) | Requested, std::memory_order_acq_rel);
		}

		void Set(Ticket ticket, bool wanted)
		{
			if (wanted != Wanted(ticket))
				m_state.compare_exchange_strong(ticket, Next(ticket) | (wanted ? Requested : 0), std::memory_order_acq_rel);
		}

		bool Confirm(Ticket ticket)
		{
			return (ticket & Mask) == Requested &&
				m_state.compare_exchange_strong(ticket, (ticket & ~Mask) | Confirmed, std::memory_order_acq_rel);
		}

	private:
		static constexpr Ticket Requested = 1, Confirmed = 2, Mask = 3;
		static Ticket Next(Ticket ticket) { return (ticket | Mask) + 1; }
		std::atomic<Ticket> m_state{0};
	};

	inline PanelRequest request;
	inline std::atomic<float> display_rate{0.0f};
}
