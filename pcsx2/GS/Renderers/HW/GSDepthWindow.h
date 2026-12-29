// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Pcsx2Defs.h"

#include <algorithm>

/// Picks the depth a 32-bit depth buffer counts from.
///
/// The host keeps depth as a float32, which holds every integer only up to 2^24. Some games draw their whole scene in a
/// narrow band far above that: Shox around 2^30, where a float32 steps by 64 to 128, and Crash Twinsanity just below 2^32,
/// where it steps by 256. Surfaces the game keeps apart by less than a step then land on one depth and flicker.
///
/// Counting from a base just below the band makes the numbers small again, so the float32 holds them exactly. The map stays
/// a straight line, so the rasteriser interpolates it as before and no shader writes depth.
///
/// The band is not known when a buffer is cleared, so the base comes from what was drawn after the two clears before.
///
/// Two passes over the same triangles find equal depths only if both were drawn with the same base, so a base stays until
/// the next clear. Where it cannot (a draw below it, or a write from elsewhere), the buffer goes without one for a while.
class GSDepthWindow
{
public:
	/// Below this depth a float32 holds every integer, so there is nothing to gain.
	static constexpr u32 EXACT = 1u << 24;

	/// The lowest depth of the band is stored at 2^23 or a little above. A float32 has no fraction bits from there up, so
	/// a stored depth is a whole GS depth, as it is without a base. It is also how far below the band a later draw may go
	/// before the base has to be given up.
	static constexpr u32 MARGIN = 1u << 23;

	/// Clears to go without a base after one had to be given up.
	static constexpr u32 PAUSE = 300;

	/// Draws that may sample the buffer between two clears. Each is given a copy without the base.
	static constexpr u32 MAX_SAMPLED = 4;

	/// The base had to be given up before the next clear, or would cost too much.
	__fi void GiveUp() { m_pause = PAUSE; }

	/// A draw samples the buffer while it has a base.
	__fi void Sampled()
	{
		if (++m_sampled > MAX_SAMPLED)
			GiveUp();
	}

	/// A draw's depths, `lo` to `hi`. Depth 0 drawn flat is not passed: it is stored as 0 whatever the base.
	__fi void Add(u32 lo, u32 hi)
	{
		m_now.lo = std::min(m_now.lo, lo);
		m_now.hi = std::max(m_now.hi, hi);
	}

	/// The buffer was cleared. A clear after which nothing was drawn does not count.
	__fi void Clear()
	{
		m_sampled = 0;
		if (m_now.lo > m_now.hi)
			return;
		m_before = m_last;
		m_last = m_now;
		m_now = {};
		if (m_pause > 0)
			m_pause--;
	}

	/// The base for what is drawn next, or 0 for none. Every depth above it can be stored.
	u32 Base() const
	{
		const u32 lo = std::min(m_last.lo, m_before.lo);
		const u32 hi = std::max(m_last.hi, m_before.hi);
		if (m_pause > 0 || lo >= hi || lo < EXACT)
			return 0;
		// The low 16 bits are dropped so that the base does not move with every small change of the scene.
		const u32 base = (lo & 0xFFFF0000u) - MARGIN;
		// Worth it only if it at least halves the largest number stored.
		return (base >= hi / 2) ? base : 0;
	}

private:
	struct Range
	{
		u32 lo = 0xFFFFFFFFu;
		u32 hi = 0;
	};
	Range m_now, m_last, m_before;
	u32 m_pause = 0;
	u32 m_sampled = 0;
};
