// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GS/PanelSync.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>

namespace PanelSync
{
	// The display-timing decisions of a game session, kept in memory for a problem report and never
	// written anywhere during play. Note() runs only when a decision changes; the atomics are the
	// few values that are stored more often.
	class Record
	{
	public:
		enum class Kind : std::uint8_t
		{
			Limiter, // event 1: the frame limiter may follow the panel
			Vote, // event 1: Android took the request, value: Hz asked, 0 to withdraw
			Display, // value: the display rate the app reported
			Count,
		};

		struct Change
		{
			std::int64_t ns = 0; // since Reset(), or since the first change of a process that never booted a game
			Kind kind = Kind::Limiter;
			std::uint8_t event = 0;
			Reason reason = Reason::None;
			float display = 0.0f, guest = 0.0f, value = 0.0f;
		};

		static constexpr std::size_t Size = 32;

		struct Snapshot
		{
			bool valid = false; // a game was booted in this process
			std::int64_t now = 0; // on the clock of Change::ns
			std::array<Change, Size> changes{}; // oldest first
			std::size_t count = 0;
			std::uint64_t total = 0;
			std::array<Change, static_cast<std::size_t>(Kind::Count)> last{};
			std::array<bool, static_cast<std::size_t>(Kind::Count)> seen{};
			std::array<std::uint32_t, static_cast<std::size_t>(Reason::Count)> reasons{};
			std::array<std::uint32_t, static_cast<std::size_t>(Restart::Count)> restarts{};
			std::uint32_t votes = 0;
		};

		std::atomic<std::int64_t> period{0}; // the clock's measured vsync period, ns
		std::atomic<std::int64_t> mode{0}; // Android's refresh period, ns
		std::atomic<std::int32_t> present_mode{-1}; // VkPresentModeKHR of the swap chain, -1 while there is none
		std::atomic<std::uint32_t> images{0};
		std::atomic<std::int64_t> margin{0}; // the phase loop's last tenth-percentile margin, ns
		std::atomic<std::int64_t> shown{0}; // that batch's median time from the present call to the picture shown, ns
		std::atomic<bool> held{false}; // the phase loop stopped moving: its moves did not move the margin

		void Reset(std::int64_t now)
		{
			std::lock_guard lock(m_mutex);
			m_valid = m_started = true;
			m_start = now;
			m_total = 0;
			m_seen = {};
			m_reasons = {};
			m_votes = 0;
			for (auto& count : m_restarts)
				count.store(0, std::memory_order_relaxed);
			period.store(0, std::memory_order_relaxed);
			mode.store(0, std::memory_order_relaxed);
			margin.store(0, std::memory_order_relaxed);
			shown.store(0, std::memory_order_relaxed);
			held.store(false, std::memory_order_relaxed);
		}

		void Note(Change change, std::int64_t now)
		{
			std::lock_guard lock(m_mutex);
			if (!m_started)
			{
				m_started = true;
				m_start = now;
			}
			change.ns = now - m_start;
			if (change.kind == Kind::Vote)
				m_votes++;
			else if (change.kind != Kind::Display)
				m_reasons[static_cast<std::size_t>(change.reason)]++;
			m_last[static_cast<std::size_t>(change.kind)] = change;
			m_seen[static_cast<std::size_t>(change.kind)] = true;
			m_ring[m_total % Size] = change;
			m_total++;
		}

		void Restarted(Restart restart)
		{
			if (restart != Restart::None)
				m_restarts[static_cast<std::size_t>(restart)].fetch_add(1, std::memory_order_relaxed);
		}

		Snapshot Take(std::int64_t now) const
		{
			std::lock_guard lock(m_mutex);
			Snapshot snap;
			snap.valid = m_valid;
			snap.now = m_started ? now - m_start : 0;
			snap.total = m_total;
			snap.count = m_total < Size ? static_cast<std::size_t>(m_total) : Size;
			for (std::size_t i = 0; i < snap.count; i++)
				snap.changes[i] = m_ring[(m_total - snap.count + i) % Size];
			snap.last = m_last;
			snap.seen = m_seen;
			snap.reasons = m_reasons;
			for (std::size_t i = 0; i < snap.restarts.size(); i++)
				snap.restarts[i] = m_restarts[i].load(std::memory_order_relaxed);
			snap.votes = m_votes;
			return snap;
		}

	private:
		mutable std::mutex m_mutex;
		bool m_valid = false, m_started = false;
		std::int64_t m_start = 0;
		std::uint64_t m_total = 0;
		std::array<Change, Size> m_ring{};
		std::array<Change, static_cast<std::size_t>(Kind::Count)> m_last{};
		std::array<bool, static_cast<std::size_t>(Kind::Count)> m_seen{};
		std::array<std::uint32_t, static_cast<std::size_t>(Reason::Count)> m_reasons{};
		std::array<std::atomic<std::uint32_t>, static_cast<std::size_t>(Restart::Count)> m_restarts{};
		std::uint32_t m_votes = 0;
	};

	inline Record record;
}
