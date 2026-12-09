// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Pcsx2Defs.h"
#include "common/Threading.h"

#include <atomic>

// The VU1 thread's wait for room in GIF path 1 under MTVU. VU1 arms it with a mark and sleeps until the GS thread
// has read the path down to at most that many unread bytes; the GS thread checks the mark after each VU1 packet it
// reads, and posts once when the count reaches it.
//
// Lost wake-ups: VU1's "store mark; load count" and the GS thread's "decrement count; load mark" are all seq_cst, a
// Dekker pair, so at least one side sees the other. VU1 also wakes the GS thread before each sleep, and sleeps with a
// timeout after which it wakes the GS thread again and re-checks: a wake that is missed or never sent (the GS thread
// asleep with VU1's packets queued) costs one timeout, never a hang.
//
// Exactly one post per wait the GS thread claims. VU1, when it disarms the wait itself and finds it already
// claimed, takes that post, so the semaphore count is zero after every wait.
class GifRoomWait
{
public:
	// The tests pass a long timeout, so that a lost wake-up shows up as a hang instead of a timeout.
	explicit GifRoomWait(u32 timeout_us = 1000)
		: m_timeout_us(timeout_us)
	{
	}

	// VU1 thread. Returns once `count` is at most `mark`, which is 0 or more. `wake_reader` wakes the GS thread.
	template <typename WakeReader>
	void Wait(const std::atomic<int>& count, s32 mark, WakeReader&& wake_reader)
	{
		for (;;)
		{
			m_mark.store(mark, std::memory_order_seq_cst);
			if (count.load(std::memory_order_seq_cst) <= mark)
			{
				Disarm();
				return;
			}
			wake_reader();
			if (!m_sema.TimedWait(m_timeout_us))
				Disarm();
			if (count.load(std::memory_order_acquire) <= mark)
				return;
		}
	}

	// GS thread, right after it lowered the count to `count`.
	void NotifyRead(s32 count)
	{
		s32 mark = m_mark.load(std::memory_order_seq_cst);
		if (count > mark) [[likely]] // also when nothing waits: IDLE is below every count
			return;
		if (m_mark.compare_exchange_strong(mark, IDLE, std::memory_order_relaxed))
			m_sema.Post();
	}

	// Only while VU1 is idle.
	void Reset() { m_mark.store(IDLE, std::memory_order_relaxed); }

private:
	static constexpr s32 IDLE = -1;

	// VU1. Takes the post if the GS thread claimed the wait first.
	void Disarm()
	{
		if (m_mark.exchange(IDLE, std::memory_order_relaxed) == IDLE)
			m_sema.Wait();
	}

	// The GS thread loads the mark after every VU1 packet. The padding keeps it alone on a 128-byte line whatever
	// the compiler and linker place next to this object.
	[[maybe_unused]] u8 m_pad_front[128];
	std::atomic<s32> m_mark{IDLE};
	[[maybe_unused]] u8 m_pad_back[128 - sizeof(std::atomic<s32>)];
	u32 m_timeout_us;
	Threading::KernelSemaphore m_sema;
};
