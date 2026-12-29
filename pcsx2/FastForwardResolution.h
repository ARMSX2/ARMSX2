// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include <algorithm>

// One decision per fast-forward activation. A faster result at 1x tells us
// nothing about whether the original resolution can now sustain the goal.
class FastForwardResolution
{
public:
	bool Native() const { return m_phase == Phase::Trial || m_phase == Phase::Native; }
	bool Sampling() const { return m_phase == Phase::Measure || m_phase == Phase::Trial; }

	static double Goal(double normal, double cap)
	{
		// Leave room for timer error when the user's cap is the limiting factor.
		return cap > 0 ? std::min(normal * 1.5, cap * 0.99) : normal * 1.5;
	}

	// Called once per emulated field on the CPU thread. Times are in seconds.
	void OnField(double elapsed, double field, double goal)
	{
		if (m_phase == Phase::Measure)
		{
			// Accumulate missing game time, limiting the cost of any one stall.
			// A fast menu cannot bank credit against a later slow scene.
			m_wall += elapsed;
			m_guest += field;
			m_behind += goal * std::min(elapsed, 0.050) - field;

			// At a 150% goal, allow two seconds at 140% or 400 ms at 100%.
			if (m_behind <= 0)
				m_wall = m_guest = m_behind = 0;
			else if (m_wall >= 0.200 && m_behind >= 0.200)
			{
				m_before = m_guest / m_wall;
				m_phase = Phase::Trial;
				m_wall = m_guest = 0;
			}
		}
		else if (m_phase == Phase::Trial)
		{
			// Exclude the scale change and queued work at the old resolution.
			if (m_settle > 0)
			{
				m_settle -= elapsed;
				return;
			}
			m_wall += elapsed;
			m_guest += field;
			if (m_wall >= 0.500)
			{
				// Even below target, keep a substantial gain on a slow device.
				m_phase = m_guest / m_wall >= std::min(goal, m_before * 1.10) ? Phase::Native : Phase::Keep;
			}
		}
	}

private:
	enum class Phase { Measure, Trial, Native, Keep };
	Phase m_phase = Phase::Measure;
	double m_wall = 0;
	double m_guest = 0;
	double m_before = 0;
	double m_behind = 0;
	double m_settle = 0.100;
};
