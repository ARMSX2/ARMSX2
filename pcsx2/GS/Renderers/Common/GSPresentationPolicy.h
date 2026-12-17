// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Pcsx2Defs.h"

// Vulkan records GS work before presentation. A blank before the first GS output is startup noise
// and can be omitted, but a mid-game blank must reach the normal present path so Vulkan submits the
// commands recorded for a fade/transition instead of carrying incomplete state into the next frame.
//
// OpenGL does not have that hazard, so it keeps Android's alternating blank suppression.
//
// Ported from sashkinbro/EmuCoreX ("Fix GS interlace and Vulkan presentation policies").
constexpr bool ShouldSkipAndroidBlankFrame(
	bool blank_frame, bool has_current_output, bool is_vulkan, unsigned consecutive_blank_frames)
{
	if (!blank_frame)
		return false;

	return is_vulkan ? !has_current_output : (consecutive_blank_frames == 1);
}

static_assert(ShouldSkipAndroidBlankFrame(true, false, true, 1));
static_assert(!ShouldSkipAndroidBlankFrame(true, true, true, 1));
static_assert(ShouldSkipAndroidBlankFrame(true, true, false, 1));
static_assert(!ShouldSkipAndroidBlankFrame(false, false, true, 0));

/// The presented-FPS cap. The deadline moves on by one interval a present, not to one interval after it, which holds the
/// average rate when the cap is no whole division of the game's rate.
///
/// A frame may be up to a quarter of an interval early. Shows do not come at even times, and a game that runs at the
/// cap's own rate would lose each frame that is early by more than the frames before it have left over.
class GSPresentCap
{
public:
	/// Whether the frame that is ready at `now` is presented. Both in ticks.
	constexpr bool ShouldPresent(u64 now, u64 interval)
	{
		if (m_deadline == 0 || now + 2 * interval < m_deadline)
			m_deadline = now; // first frame, or the clock jumped backwards
		if (now + interval / 4 < m_deadline)
			return false;

		// More than an interval late: start again from here, so that a hitch does not bank a burst of frames.
		m_deadline = (now > m_deadline + interval) ? now + interval : m_deadline + interval;
		return true;
	}

	constexpr void Reset() { m_deadline = 0; }

private:
	u64 m_deadline = 0;
};
