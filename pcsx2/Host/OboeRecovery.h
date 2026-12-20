// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include <atomic>
#include <chrono>

class OboeRecovery
{
public:
	using Clock = std::chrono::steady_clock;
	enum class Failure { Disconnect, Timeout, Other };
	enum class PauseAction { None, Pause, Resume, Rebuild };

	// What SetPaused has to do. An output closed after a failed recovery has no stream while it is
	// not paused, so any resume rebuilds it, even one that finds the state unchanged (closing the
	// in-game menu). A live stream is only touched when the state changes.
	static PauseAction OnSetPaused(bool was_paused, bool paused, bool has_stream)
	{
		if (paused)
			return was_paused ? PauseAction::None : PauseAction::Pause;
		if (!has_stream)
			return PauseAction::Rebuild;
		return was_paused ? PauseAction::Resume : PauseAction::None;
	}

	void AudioReady()
	{
		if (m_reconnecting.load(std::memory_order_relaxed))
			m_reconnecting.store(false, std::memory_order_relaxed);
	}

	bool Begin(Failure error)
	{
		if (error == Failure::Timeout && !m_timeout_retried)
		{
			m_timeout_retried = true;
			m_remaining = 0;
			return true;
		}
		if (error != Failure::Disconnect)
			return false;
		if (!m_reconnecting.load(std::memory_order_relaxed))
			m_remaining = 3;
		else if (!m_remaining)
			return false;
		else
			--m_remaining;
		return true;
	}

	template <typename Reopen>
	void Attempt(Reopen reopen)
	{
		m_reconnecting.store(true, std::memory_order_relaxed);
		m_due = {};
		if (!reopen() && m_remaining)
		{
			m_due = Clock::now() + std::chrono::milliseconds(1000 >> (m_remaining - 1));
			--m_remaining;
		}
	}

	Clock::time_point Deadline() const { return m_due; }
	bool Due(Clock::time_point now) const { return m_due != Clock::time_point{} && now >= m_due; }
	void Pause()
	{
		m_due = {};
		m_remaining = 0;
	}

private:
	Clock::time_point m_due{};
	unsigned m_remaining = 0;
	bool m_timeout_retried = false;
	std::atomic<bool> m_reconnecting{false};
};
