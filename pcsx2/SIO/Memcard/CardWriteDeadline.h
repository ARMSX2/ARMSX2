// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include <chrono>

class CardWriteDeadline
{
public:
	using Clock = std::chrono::steady_clock;
	static constexpr std::chrono::seconds LIMIT{15};

	explicit CardWriteDeadline(Clock::time_point start)
		: m_end(start + LIMIT)
	{
	}

	bool Waiting(bool writing, Clock::time_point now) const
	{
		return writing && now < m_end;
	}

private:
	Clock::time_point m_end;
};
