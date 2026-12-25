// ARMSX2FilmTimes.h — a film's times without the jumps joined and recorded files have
// SPDX-License-Identifier: GPL-3.0+
#pragma once

#include <cstdint>
#include <cstdlib>

// The clock of a VOB or a TV recording may start again partway, or leap ahead. Each stream then goes on from
// its own last time, and the second to get there moves by exactly as much as the first, so the two stay together.
// All times are in ms.
struct FilmTimes
{
    enum Stream { Video, Sound };
    static constexpr int64_t NONE = INT64_MIN;
    // Further ahead of the last time than this is a jump, not a gap. A stream never steps back but by one, though
    // the key frame a seek finds is before its place, by less than JUMP too.
    static constexpr int64_t JUMP = 10000;
    static constexpr int64_t STEP_BACK = 1000;

    // Set for the kinds of file whose clocks jump. In any other a gap is a gap.
    bool canJump = false;

    // The next times are read from about `to` on; or, with `byClock` off, from a place whose own clock may say
    // anything earlier, which counts as `to`.
    void Seek(int64_t to, bool byClock = true)
    {
        m_moved[0] = m_moved[1] = 0;
        m_last[0] = m_last[1] = to;
        m_isFirst[0] = m_isFirst[1] = byClock;
    }

    int64_t Smooth(int64_t time, Stream stream)
    {
        if (!canJump || time == NONE)
            return time;
        int64_t& moved = m_moved[stream];
        int64_t& last = m_last[stream];
        const int64_t step = last == NONE ? 0 : time - moved - last;
        if (step > JUMP || step < (m_isFirst[stream] ? -JUMP : -STEP_BACK))
        {
            moved = time - last;
            const int64_t other = m_moved[1 - stream];
            if (std::llabs(moved - other) < 1000)
                moved = other;
        }
        m_isFirst[stream] = false;
        last = time - moved;
        return last;
    }

private:
    int64_t m_moved[2] = {0, 0};
    int64_t m_last[2] = {NONE, NONE};
    bool m_isFirst[2] = {false, false};
};
