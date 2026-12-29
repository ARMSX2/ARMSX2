// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Pcsx2Defs.h"

#if defined(__APPLE__)
#include <mach/semaphore.h>
#elif !defined(_WIN32)
#include <semaphore.h>
#endif

#include <atomic>
#include <functional>

namespace Threading
{
	// --------------------------------------------------------------------------------------
	//  Platform Specific External APIs
	// --------------------------------------------------------------------------------------
	// The following set of documented functions have Linux/Win32 specific implementations,
	// which are found in WinThreads.cpp and LnxThreads.cpp

	extern u64 GetThreadCpuTime();
	extern u64 GetThreadTicksPerSecond();

	/// Set the name of the current thread
	extern void SetNameOfCurrentThread(const char* name);

	// Releases a timeslice to other threads.
	extern void Timeslice();

	// For use in spin/wait loops.
	extern void SpinWait();

	// Optional implementation to enable hires thread/process scheduler for the operating system.
	// Needed by Windows, but might not be relevant to other platforms.
	extern void EnableHiresScheduler();
	extern void DisableHiresScheduler();

	// sleeps the current thread for the given number of milliseconds.
	extern void Sleep(int ms);

	// sleeps the current thread until the specified time point, or later.
	extern void SleepUntil(u64 ticks);

	// --------------------------------------------------------------------------------------
	//  ThreadHandle
	// --------------------------------------------------------------------------------------
	// Abstracts an OS's handle to a thread, closing the handle when necessary. Currently,
	// only used for getting the CPU time for a thread.
	//
	class ThreadHandle
	{
	public:
		ThreadHandle();
		ThreadHandle(ThreadHandle&& handle);
		ThreadHandle(const ThreadHandle& handle);
		~ThreadHandle();

		/// Returns a new handle for the calling thread.
		static ThreadHandle GetForCallingThread();

		ThreadHandle& operator=(ThreadHandle&& handle);
		ThreadHandle& operator=(const ThreadHandle& handle);

		operator void*() const { return m_native_handle; }
		operator bool() const { return (m_native_handle != nullptr); }

		/// Returns the amount of CPU time consumed by the thread, at the GetThreadTicksPerSecond() frequency.
		u64 GetCPUTime() const;

		/// Sets the affinity for a thread to the specified processors.
		/// Obviously, only works up to 64 processors.
		bool SetAffinity(u64 processor_mask) const;

		/// Nudges the thread's scheduling priority (nice value on POSIX).
		/// Negative = higher priority. Silently no-ops on platforms without
		/// per-thread priority support.
		bool SetNicePriority(int nice) const;

		/// Diagnostic: current CPU-affinity mask (cores this thread may run on),
		/// reflecting any cpuset/cgroup clamp. 0 if unsupported/failed.
		u64 GetAffinity() const;

		/// Diagnostic: the CPU core this thread last executed on, or -1 if unknown.
		int GetCurrentCpu() const;

	protected:
		void* m_native_handle = nullptr;

		// We need the thread ID for affinity adjustments on Linux.
#if defined(__linux__)
		unsigned int m_native_id = 0;
#endif
	};

	// --------------------------------------------------------------------------------------
	//  Thread
	// --------------------------------------------------------------------------------------
	// Abstracts a native thread in a lightweight manner. Provides more functionality than
	// std::thread (allowing stack size adjustments).
	//
	class Thread : public ThreadHandle
	{
	public:
		using EntryPoint = std::function<void()>;

		Thread();
		Thread(Thread&& thread);
		Thread(const Thread&) = delete;
		Thread(EntryPoint func);
		~Thread();

		ThreadHandle& operator=(Thread&& thread);
		ThreadHandle& operator=(const Thread& handle) = delete;

		__fi bool Joinable() const { return (m_native_handle != nullptr); }
		__fi u32 GetStackSize() const { return m_stack_size; }

		/// Sets the stack size for the thread. Do not call if the thread has already been started.
		void SetStackSize(u32 size);

		bool Start(EntryPoint func);
		void Detach();
		void Join();

	protected:
#ifdef _WIN32
		static unsigned __stdcall ThreadProc(void* param);
#else
		static void* ThreadProc(void* param);
#endif

		u32 m_stack_size = 0;
	};

	/// A semaphore that may not have a fast userspace path
	/// (Used in other semaphore-based algorithms where the semaphore is just used for its thread sleep/wake ability)
	class KernelSemaphore
	{
#if defined(_WIN32)
		void* m_sema;
#elif defined(__APPLE__)
		semaphore_t m_sema;
#else
		sem_t m_sema;
#endif
	public:
		KernelSemaphore();
		~KernelSemaphore();
		void Post();
		void Wait();
		/// Wait at most `microseconds`. Returns true if the semaphore was taken,
		/// false on timeout. Resolution is the platform's timer: about 50us of
		/// slack on Linux/Android, 1ms steps on Windows.
		bool TimedWait(u32 microseconds);
		bool TryWait();
	};

	/// A semaphore for notifying a work-processing thread of new work in a (separate) queue
	///
	/// Usage:
	/// - Processing thread loops on `WaitForWork()` followed by processing all work in the queue
	/// - Threads adding work first add their work to the queue, then call `NotifyOfWork()`
	class alignas(__cachelinesize) WorkSema
	{
		/// Semaphore for sleeping the worker thread
		KernelSemaphore m_sema;
		/// Semaphore for sleeping thread waiting on worker queue empty
		KernelSemaphore m_empty_sema;
		/// GetCPUTicks() when the sleeping worker, or the thread sleeping in WaitForEmpty, was last released: how late a
		/// sleeper ran again is measured from it. Written only on the path that wakes a sleeper.
		std::atomic<u64> m_work_released{0};
		std::atomic<u64> m_empty_released{0};
		/// Current state (see enum below)
		///
		/// Isolated to its own cache line: m_state is hammered on every
		/// NotifyOfWork/WaitForWork. Sharing a line with m_sema/m_empty_sema
		/// caused cross-core invalidations on the rare wake path. On ARM64
		/// big.LITTLE this false-sharing was visible in EE/MTVU traffic.
		alignas(__cachelinesize) std::atomic<s32> m_state{0};

		// Expected call frequency is NotifyOfWork > WaitForWork > WaitForEmpty
		// So optimize states for fast NotifyOfWork
		enum
		{
			/* Any <-2 state: STATE_DEAD: Thread has crashed and is awaiting revival */
			STATE_SPINNING = -2, ///< Worker thread is spinning waiting for work
			STATE_SLEEPING = -1, ///< Worker thread is sleeping on m_sema
			STATE_RUNNING_0 = 0, ///< Worker thread is processing work, but no work has been added since it last checked for new work
			/* Any >0 state: STATE_RUNNING_N: Worker thread is processing work, and work has been added since it last checked for new work */
			STATE_FLAG_WAITING_EMPTY = 1 << 30, ///< Flag to indicate that a thread is sleeping on m_empty_sema (can be applied to any STATE_RUNNING)
		};

		bool IsDead(s32 state)
		{
			return state < STATE_SPINNING;
		}

		bool IsReadyForSleep(s32 state)
		{
			s32 waiting_empty_cleared = state & (STATE_FLAG_WAITING_EMPTY - 1);
			return waiting_empty_cleared == STATE_RUNNING_0;
		}

		s32 NextStateWaitForWork(s32 current)
		{
			s32 new_state = IsReadyForSleep(current) ? STATE_SLEEPING : STATE_RUNNING_0;
			return new_state | (current & STATE_FLAG_WAITING_EMPTY); // Preserve waiting empty flag for RUNNING_N → RUNNING_0
		}

	public:
		/// Notify the worker thread that you've added new work to its queue
		void NotifyOfWork()
		{
			// State change:
			// DEAD: Stay in DEAD (starting DEAD state is INT_MIN so we can assume we won't flip over to anything else)
			// SPINNING: Change state to RUNNING.  Thread will notice and process the new data
			// SLEEPING: Change state to RUNNING and wake worker.  Thread will wake up and process the new data.
			// RUNNING_0: Change state to RUNNING_N.
			// RUNNING_N: Stay in RUNNING_N
			s32 old = m_state.fetch_add(2, std::memory_order_release);
			if (old == STATE_SLEEPING)
				ReleaseWorker();
		}

		/// Checks if there's any work in the queue
		bool CheckForWork();
		/// For the worker thread, out of work: whether some was added since it last checked. Changes nothing.
		bool HasNewWork() const { return (m_state.load(std::memory_order_acquire) & (STATE_FLAG_WAITING_EMPTY - 1)) != 0; }
		/// For the worker thread: whether another thread sleeps until the queue is empty.
		bool IsEmptyAwaited() const { return (m_state.load(std::memory_order_acquire) & STATE_FLAG_WAITING_EMPTY) != 0; }
		/// For the only thread that adds work: whether the worker has done all of it.
		bool IsWorkerWaiting() const { return m_state.load(std::memory_order_acquire) < 0; }
		/// Wait for work to be added to the queue. Returns how long after NotifyOfWork released it the thread ran again,
		/// in GetCPUTicks() units, when it slept; 0 when it did not.
		u64 WaitForWork();
		/// Wait for work to be added to the queue, spinning for a bit before sleeping the thread. True when the spin found
		/// the work; false when the work was there already or the thread slept.
		bool WaitForWorkWithSpin();
		/// Wait for the worker thread to finish processing all entries in the queue or die
		/// Returns false if the thread is dead. `late`, if given, gets how long after the worker released this thread it
		/// ran again (GetCPUTicks() units), 0 when it did not sleep.
		bool WaitForEmpty(u64* late = nullptr);
		/// Wait for the worker thread to finish processing all entries in the queue or die, spinning a bit before sleeping the thread
		/// Returns false if the thread is dead. `caught`, if given, is set true when the spin saw the queue empty; false when
		/// it was empty already or the thread slept.
		bool WaitForEmptyWithSpin(bool* caught = nullptr);
		/// Called by the worker thread to notify others of its death
		/// Dead threads don't process work, and WaitForEmpty will return instantly even though there may be work in the queue
		void Kill();
		/// Reset the semaphore to the initial state
		/// Should be called by the worker thread if it restarts after dying
		void Reset();

	private:
		/// Stamp the release and wake the sleeping worker, or the thread sleeping in WaitForEmpty.
		void ReleaseWorker();
		void ReleaseEmptyWaiter();
	};

	/// A semaphore that definitely has a fast userspace path
	class alignas(__cachelinesize) UserspaceSemaphore
	{
		KernelSemaphore m_sema;
		/// GetCPUTicks() when a Post last released a sleeping waiter (Wait()'s lateness). Written only on that path, and
		/// kept off the counter's line.
		std::atomic<u64> m_released{0};
		/// Isolated to its own cache line: m_counter is hot (Post/Wait fast path,
		/// WaitWithSpin spins on .load()) while m_sema is touched only on the
		/// slow blocking fallback. Sharing a line caused cross-core invalidation
		/// of m_sema state on every counter tick.
		alignas(__cachelinesize) std::atomic<int32_t> m_counter{0};

		/// Stamp the release and wake `count` sleeping waiters.
		void Release(int count);
		/// Sleep in the kernel until a Post; how long after its release this thread ran again.
		u64 SleepUntilPosted();

	public:
		UserspaceSemaphore() = default;
		~UserspaceSemaphore() = default;

		void Post()
		{
			if (m_counter.fetch_add(1, std::memory_order_release) < 0)
				Release(1);
		}

		/// Post `count` times atomically. Used to batch signals to a single
		/// waiter — when `count > 1` and the counter was negative (waiters
		/// blocked), wakes only as many waiters as were actually queued
		/// (`min(count, -prev)`); the rest stay accumulated in the counter
		/// for subsequent Wait() callers to drain without a syscall.
		///
		/// MTVU uses this to coalesce per-VU-execute Posts into one batch
		/// per ring-buffer drain — reduces sem_post syscall storm during
		/// heavy GIF traffic (FFXII intro-style cinematic VU bursts).
		void Post(int count)
		{
			if (count <= 0)
				return;
			const int prev = m_counter.fetch_add(count, std::memory_order_release);
			if (prev < 0)
				Release(std::min(count, -prev));
		}

		/// Returns how long after a Post released it this thread ran again, in GetCPUTicks() units, when it slept; 0
		/// when it did not.
		u64 Wait()
		{
			if (m_counter.fetch_sub(1, std::memory_order_acquire) <= 0)
				return SleepUntilPosted();
			return 0;
		}

		/// Adaptive spin-before-block. Same semantics as Wait(), but spends up
		/// to SPIN_TIME_NS in a userspace busy-wait checking the counter
		/// before falling back to the kernel sema. Designed for high-frequency
		/// producer-consumer pairs where the producer typically posts within
		/// microseconds of the consumer's wait — avoids the futex syscall on
		/// the common case (perf data showed ~27% of MTVU thread time was
		/// inside `syscall` for sem_wait → futex).
		///
		/// Implementation note: peek-and-CAS BEFORE the fetch_sub, so a
		/// successful spin acquisition doesn't race with concurrent Posts the
		/// way a fetch_sub-then-rollback would. If the spin window expires
		/// without seeing a positive counter, fall through to the same code
		/// path as Wait() (fetch_sub + m_sema.Wait()).
		///
		/// True when it took a Post that came while it spun; false when one was there already or the thread slept.
		bool WaitWithSpin();

		bool TryWait()
		{
			int32_t counter = m_counter.load(std::memory_order_relaxed);
			while (counter > 0 && !m_counter.compare_exchange_weak(counter, counter - 1, std::memory_order_acquire, std::memory_order_relaxed))
				;
			return counter > 0;
		}
	};
} // namespace Threading
