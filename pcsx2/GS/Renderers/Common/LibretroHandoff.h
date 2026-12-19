// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Pcsx2Types.h"

#include <chrono>
#include <condition_variable>
#include <mutex>

/// One vsync of the game for each retro_run of a libretro frontend.
///
/// The GS thread arrives at every vsync, with a frame or with none (a skipped duplicate), and waits until
/// retro_run has taken it. retro_run waits for the next arrival. So neither side can miss the other by a
/// moment and lose a whole frame, and whichever is slower sets the speed.
///
/// One vsync ahead (Fradzera, the OpenGL renderer): the GS thread waits instead for retro_run to have
/// taken the vsync before, then hands this one over and goes on, drawing the next vsync while this one
/// waits. Waiting for this very vsync left the GS thread idle until the next retro_run every time; a frame
/// whose rendering crossed a vblank then cost two, and throughput fell in steps (60, 30, 20) with no unit
/// saturated (Shadow of the Colossus on a Pi 5, 2026-10-07). It needs the renderer to keep the picture
/// handed over apart from the one being drawn, as GL's three rotating backbuffers do.
template <typename Frame>
class LibretroHandoff
{
public:
	LibretroHandoff() = default;
	explicit LibretroHandoff(bool one_ahead)
		: m_one_ahead(one_ahead)
	{
	}

	/// GS thread, once a vsync. `frame` is null for a vsync that presents nothing. `release` is called on
	/// a frame that retro_run never took (pacing was off), before this one replaces it. One vsync ahead,
	/// it waits for the previous vsync to be taken first, and not for this one.
	template <typename Release>
	void Arrive(const Frame* frame, Release&& release)
	{
		std::unique_lock<std::mutex> lock(m_mutex);
		if (m_one_ahead)
			m_cv.wait(lock, [this]() { return !m_pacing || m_taken == m_arrived; });
		if (frame)
		{
			if (m_has_frame)
				release(m_frame);
			m_frame = *frame;
			m_has_frame = true;
		}
		m_arrived++;
		m_cv.notify_all();
		if (!m_one_ahead)
			m_cv.wait(lock, [this]() { return !m_pacing || m_taken == m_arrived; });
	}

	/// Frontend thread, once a retro_run. Waits for a vsync that has not been taken yet, for `timeout` at
	/// most: the game may be loading, and the frontend has a menu to draw. Without pacing it does not wait.
	/// True if there is a new frame, which is then the caller's.
	bool Take(Frame* out, std::chrono::milliseconds timeout)
	{
		std::unique_lock<std::mutex> lock(m_mutex);
		m_cv.wait_for(lock, timeout, [this]() { return !m_pacing || m_taken != m_arrived; });
		m_taken = m_arrived;
		m_cv.notify_all();
		if (!m_has_frame)
			return false;
		*out = m_frame;
		m_has_frame = false;
		return true;
	}

	/// Off lets both sides go on without each other: for a save state, and before the frontend's context
	/// or the game goes away.
	void SetPacing(bool enabled)
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		m_pacing = enabled;
		m_cv.notify_all();
	}

	bool IsPacing()
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		return m_pacing;
	}

	/// Back to the start, without pacing. The frame held is forgotten, not released.
	void Reset()
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		m_frame = Frame();
		m_has_frame = false;
		m_arrived = m_taken = 0;
		m_pacing = false;
		m_cv.notify_all();
	}

private:
	std::mutex m_mutex;
	std::condition_variable m_cv;
	Frame m_frame{};
	u64 m_arrived = 0;
	u64 m_taken = 0;
	bool m_has_frame = false;
	bool m_pacing = false;
	const bool m_one_ahead = false;
};
