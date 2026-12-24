// GamepadCapture.h — the button a mapping row waits for
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include <atomic>
#include <cstdint>

/// The press that opened the row is still down, so a controller counts only once all its buttons were up.
class GamepadCapture
{
public:
	void Start()
	{
		m_released = 0;
		m_button = -1;
		m_active = true;
	}
	void Stop() { m_active = false; }
	bool IsActive() const { return m_active; }

	/// `source` tells the controllers apart; `button` is one that is down, or -1.
	void Poll(uint32_t source, int button)
	{
		if (button < 0)
			m_released |= 1u << source;
		else if (m_released & (1u << source))
			m_button = button;
	}

	/// The button pressed since the last call, or -1.
	int Take() { return m_button.exchange(-1); }

private:
	std::atomic<bool> m_active{false};
	std::atomic<uint32_t> m_released{0};
	std::atomic<int> m_button{-1};
};
