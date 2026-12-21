// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include <algorithm>
#include <cstdint>

namespace PanelSync
{
	// Measure processing time in limiter ticks. A shift, or a wait at the vblank
	// start that leaves the vblank too little time, can leave the next field
	// starting late even if the work fit. Carry only work beyond the nominal
	// field budget and never bank spare time from idle fields.
	struct WorkClock
	{
		using Ticks = std::int64_t;
		Ticks field = 0, debt = 0, work = 0;
		bool open = false;

		void reset() { *this = {}; }

		Ticks sample(bool start, Ticks segment, Ticks length, Ticks delta, Ticks shift)
		{
			if (field != length || open == start || (start && !segment))
				reset();

			if (start)
			{
				const Ticks budget = length * 9 / 10;
				if (!field)
				{
					if (!segment)
						return delta + shift;
					// Keep any lateness that existed before the first field measured.
					debt = std::clamp<Ticks>(delta + shift + budget - segment, 0, 3 * length);
				}
				field = length;
				open = true;
				work = debt + segment;
				return work - budget;
			}

			if (open)
			{
				open = false;
				debt = std::clamp<Ticks>(work + segment - field, 0, 3 * field);
				// Once both schedules are caught up the ordinary deadline suffices.
				if (!debt && delta <= 0)
					reset();
			}
			return delta;
		}
	};
}
