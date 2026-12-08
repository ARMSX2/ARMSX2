// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "common/Threading.h"
#include "common/Assertions.h"
#include "common/HostSys.h"
#include "common/SpinTime.h"

#ifdef _WIN32
#include "common/RedtapeWindows.h"
#endif

#include <cerrno>
#include <ctime>
#include <limits>

// --------------------------------------------------------------------------------------
//  Semaphore Implementations
// --------------------------------------------------------------------------------------

namespace
{
	/// How long after the stamped release the calling thread runs again, in GetCPUTicks() units.
	u64 SinceRelease(const std::atomic<u64>& released)
	{
		const u64 now = GetCPUTicks();
		const u64 at = released.load(std::memory_order_relaxed);
		return now > at ? now - at : 0;
	}
} // namespace

void Threading::WorkSema::ReleaseWorker()
{
	m_work_released.store(GetCPUTicks(), std::memory_order_relaxed);
	m_sema.Post();
}

void Threading::WorkSema::ReleaseEmptyWaiter()
{
	m_empty_released.store(GetCPUTicks(), std::memory_order_relaxed);
	m_empty_sema.Post();
}

bool Threading::WorkSema::CheckForWork()
{
	s32 value = m_state.load(std::memory_order_relaxed);
	pxAssert(!IsDead(value));

	// we want to switch to the running state, but preserve the waiting empty bit for RUNNING_N -> RUNNING_0
	// otherwise, we clear the waiting flag (since we're notifying the waiter that we're empty below)
	while (!m_state.compare_exchange_weak(value,
		IsReadyForSleep(value) ? STATE_RUNNING_0 : (value & STATE_FLAG_WAITING_EMPTY),
		std::memory_order_acq_rel, std::memory_order_relaxed))
	{
	}

	// if we're not empty, we have work to do
	if (!IsReadyForSleep(value))
		return true;

	// this means we're empty, so notify any waiters
	if (value & STATE_FLAG_WAITING_EMPTY)
		ReleaseEmptyWaiter();

	// no work to do
	return false;
}

u64 Threading::WorkSema::WaitForWork()
{
	// State change:
	// SLEEPING, SPINNING: This is the worker thread and it's clearly not asleep or spinning, so these states should be impossible
	// RUNNING_0: Change state to SLEEPING, wake up thread if WAITING_EMPTY
	// RUNNING_N: Change state to RUNNING_0 (and preserve WAITING_EMPTY flag)
	s32 value = m_state.load(std::memory_order_relaxed);
	pxAssert(!IsDead(value));
	while (!m_state.compare_exchange_weak(value, NextStateWaitForWork(value), std::memory_order_acq_rel, std::memory_order_relaxed))
		;
	if (IsReadyForSleep(value))
	{
		if (value & STATE_FLAG_WAITING_EMPTY)
			ReleaseEmptyWaiter();
		m_sema.Wait();
		const u64 late = SinceRelease(m_work_released);
		// Acknowledge any additional work added between wake up request and getting here
		m_state.fetch_and(STATE_FLAG_WAITING_EMPTY, std::memory_order_acquire);
		return late;
	}
	return 0;
}

bool Threading::WorkSema::WaitForWorkWithSpin()
{
	s32 value = m_state.load(std::memory_order_relaxed);
	pxAssert(!IsDead(value));
	while (IsReadyForSleep(value))
	{
		if (m_state.compare_exchange_weak(value, STATE_SPINNING, std::memory_order_release, std::memory_order_relaxed))
		{
			if (value & STATE_FLAG_WAITING_EMPTY)
				ReleaseEmptyWaiter();
			value = STATE_SPINNING;
			break;
		}
	}
	const bool spun = value < 0;
	bool slept = false;
	u32 waited = 0;
	while (value < 0)
	{
		if (waited > SPIN_TIME_NS)
		{
			if (!m_state.compare_exchange_weak(value, STATE_SLEEPING, std::memory_order_relaxed))
				continue;
			m_sema.Wait();
			slept = true;
			break;
		}
		waited += ShortSpinOn(m_state, value);
		value = m_state.load(std::memory_order_relaxed);
	}
	AddSpinTime(waited);
	// Clear back to STATE_RUNNING_0 (but preserve waiting empty flag)
	m_state.fetch_and(STATE_FLAG_WAITING_EMPTY, std::memory_order_acquire);
	return spun && !slept;
}

bool Threading::WorkSema::WaitForEmpty(u64* late)
{
	s32 value = m_state.load(std::memory_order_acquire);
	while (true)
	{
		if (value < 0)
			return !IsDead(value); // STATE_SLEEPING or STATE_SPINNING, queue is empty!
		// Note: We technically only need memory_order_acquire on *failure* (because that's when we could leave without sleeping), but libstdc++ still asserts on failure < success
		if (m_state.compare_exchange_weak(value, value | STATE_FLAG_WAITING_EMPTY, std::memory_order_acquire))
			break;
	}
	pxAssertMsg(!(value & STATE_FLAG_WAITING_EMPTY), "Multiple threads attempted to wait for empty (not currently supported)");
	m_empty_sema.Wait();
	if (late)
		*late = SinceRelease(m_empty_released);
	return !IsDead(m_state.load(std::memory_order_relaxed));
}

bool Threading::WorkSema::WaitForEmptyWithSpin(bool* caught)
{
	s32 value = m_state.load(std::memory_order_acquire);
	u32 waited = 0;
	bool spun = false;
	while (true)
	{
		if (value < 0)
		{
			AddSpinTime(waited);
			if (caught)
				*caught = spun;
			return !IsDead(value); // STATE_SLEEPING or STATE_SPINNING, queue is empty!
		}
		if (waited > SPIN_TIME_NS && m_state.compare_exchange_weak(value, value | STATE_FLAG_WAITING_EMPTY, std::memory_order_acquire))
			break;
		waited += ShortSpinOn(m_state, value);
		spun = true;
		value = m_state.load(std::memory_order_acquire);
	}
	AddSpinTime(waited);
	pxAssertMsg(!(value & STATE_FLAG_WAITING_EMPTY), "Multiple threads attempted to wait for empty (not currently supported)");
	m_empty_sema.Wait();
	if (caught)
		*caught = false;
	return !IsDead(m_state.load(std::memory_order_relaxed));
}

void Threading::WorkSema::Kill()
{
	s32 value = m_state.exchange(std::numeric_limits<s32>::min(), std::memory_order_release);
	if (value & STATE_FLAG_WAITING_EMPTY)
		ReleaseEmptyWaiter();
}

void Threading::WorkSema::Reset()
{
	m_state = STATE_RUNNING_0;
}

void Threading::UserspaceSemaphore::Release(int count)
{
	m_released.store(GetCPUTicks(), std::memory_order_relaxed);
	for (int i = 0; i < count; i++)
		m_sema.Post();
}

u64 Threading::UserspaceSemaphore::SleepUntilPosted()
{
	m_sema.Wait();
	return SinceRelease(m_released);
}

bool Threading::UserspaceSemaphore::WaitWithSpin()
{
	// See header for rationale. The peek-and-CAS spin path is the win — when
	// the producer is about to Post (within ~50µs), we acquire in user space
	// and skip the futex syscall entirely.
	int32_t counter = m_counter.load(std::memory_order_relaxed);
	u32 waited = 0;
	bool spun = false;
	while (true)
	{
		while (counter > 0)
		{
			if (m_counter.compare_exchange_weak(counter, counter - 1,
				std::memory_order_acquire, std::memory_order_relaxed))
			{
				AddSpinTime(waited);
				return spun;
			}
		}
		if (waited >= SPIN_TIME_NS)
			break;
		waited += ShortSpinOn(m_counter, counter);
		spun = true;
		counter = m_counter.load(std::memory_order_relaxed);
	}
	AddSpinTime(waited);
	// Spin window expired — block in the kernel (same as plain Wait()).
	if (m_counter.fetch_sub(1, std::memory_order_acquire) <= 0)
	{
		m_sema.Wait();
		return false;
	}
	return spun;
}

#if !defined(__APPLE__) // macOS implementations are in DarwinThreads

Threading::KernelSemaphore::KernelSemaphore()
{
#ifdef _WIN32
	m_sema = CreateSemaphore(nullptr, 0, LONG_MAX, nullptr);
#else
	sem_init(&m_sema, false, 0);
#endif
}

Threading::KernelSemaphore::~KernelSemaphore()
{
#ifdef _WIN32
	CloseHandle(m_sema);
#else
	sem_destroy(&m_sema);
#endif
}

void Threading::KernelSemaphore::Post()
{
#ifdef _WIN32
	ReleaseSemaphore(m_sema, 1, nullptr);
#else
	sem_post(&m_sema);
#endif
}

void Threading::KernelSemaphore::Wait()
{
#ifdef _WIN32
	WaitForSingleObject(m_sema, INFINITE);
#else
	// sem_wait returns EINTR, with no post taken, when a signal handler runs on this thread: on Android for apps that
	// target API 24 and later, on Linux for a handler installed without SA_RESTART. Wait again.
	while (sem_wait(&m_sema) != 0 && errno == EINTR)
		;
#endif
}

bool Threading::KernelSemaphore::TimedWait(u32 microseconds)
{
#ifdef _WIN32
	return WaitForSingleObject(m_sema, (microseconds + 999) / 1000) == WAIT_OBJECT_0;
#else
	// sem_timedwait takes an absolute CLOCK_REALTIME deadline. A clock step
	// only makes this wait shorter or longer, never lost.
	timespec deadline;
	clock_gettime(CLOCK_REALTIME, &deadline);
	deadline.tv_nsec += static_cast<long>(microseconds % 1000000) * 1000;
	deadline.tv_sec += microseconds / 1000000 + deadline.tv_nsec / 1000000000;
	deadline.tv_nsec %= 1000000000;
	int res;
	while ((res = sem_timedwait(&m_sema, &deadline)) != 0 && errno == EINTR)
		;
	return res == 0;
#endif
}

bool Threading::KernelSemaphore::TryWait()
{
#ifdef _WIN32
	return WaitForSingleObject(m_sema, 0) == WAIT_OBJECT_0;
#else
	return sem_trywait(&m_sema) == 0;
#endif
}

#endif
