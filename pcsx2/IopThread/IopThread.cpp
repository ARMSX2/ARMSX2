// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The IOP thread object. The states, the sleep handshake and the deadlock argument are in IopThread.h.

#include "IopThread/IopThread.h"

#include "Placement/ThreadObserver.h"
#include "Placement/WaitPolicy.h"
#include "common/Assertions.h"
#include "common/FPControl.h"
#include "common/HostSys.h"
#include "common/SpinTime.h"

#include <algorithm>
#include <chrono>

#if defined(__linux__)
#include <linux/membarrier.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

namespace IopThread
{
	namespace
	{
		// How long a Lifecycle hold, and the IOP waiting for room in the I2E queue, sleep between
		// looks once they have given up spinning.
		constexpr auto kPollSleep = std::chrono::microseconds(20);
		constexpr auto kI2ESpacePollSleep = std::chrono::microseconds(50);

		// Spins in the I2E-space wait before it starts sleeping. The EE empties the queue at every
		// event test, a few microseconds apart, so this almost always ends it.
		constexpr u32 kI2ESpaceSpins = 4096;

		// A Lifecycle hold that is sleeping wakes a parked IOP every this many looks.
		constexpr u64 kSleepingWakeInterval = 64;

		u64 NowNs()
		{
			return static_cast<u64>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
		}

#if defined(__linux__)
		long Membarrier(int cmd)
		{
			return syscall(__NR_membarrier, cmd, 0, 0);
		}

		// MEMBARRIER_CMD_PRIVATE_EXPEDITED needs the process registered first (Linux 4.14). Registration is
		// process-wide and cannot be undone, so it is done once.
		bool RegisterMembarrier()
		{
			static const bool s_ok = [] {
				const long cmds = Membarrier(MEMBARRIER_CMD_QUERY);
				if (cmds < 0 || !(cmds & MEMBARRIER_CMD_PRIVATE_EXPEDITED))
					return false;
				return Membarrier(MEMBARRIER_CMD_REGISTER_PRIVATE_EXPEDITED) == 0;
			}();
			return s_ok;
		}
#endif

		// Waits until another core writes the cache line holding `word` (or `word` is already not
		// `expected`), the event stream fires, or an interrupt comes. Like ShortSpinOn (HostSys.cpp),
		// for a 64-bit word: LDAXR arms the exclusive monitor on the line, and a store to it by the EE
		// clears the monitor, which is the event WFE waits for. Elsewhere it is the spin hint.
		__fi void WaitForLineChange(const std::atomic<u64>& word, u64 expected)
		{
#if defined(__aarch64__) && !defined(_MSC_VER)
			u64 seen;
			__asm__ __volatile__(
				"sevl\n"
				"wfe\n"
				"ldaxr %0, [%1]\n"
				"cmp   %0, %2\n"
				"b.ne  1f\n"
				"wfe\n"
				"1:\n"
				: "=&r"(seen)
				: "r"(&word), "r"(expected)
				: "cc", "memory");
			(void)seen;
#else
			(void)word;
			(void)expected;
			SpinHint();
#endif
		}
	} // namespace

	Thread::Thread() = default;

	Thread::~Thread()
	{
		Stop();
	}

	bool Thread::Start(Params params)
	{
		if (m_running)
			return false;
		if (params.mode == IopThreadMode::Off || !params.run_slice)
			return false;
		pxAssertMsg(params.lag > 0, "the lag bound must be positive");

		m_params = std::move(params);
		m_mode = m_params.mode;
		m_lag = m_params.lag;
		m_min_slice = std::max<s32>(m_params.min_slice, 0);
		m_lockstep_skew = (m_mode == IopThreadMode::Lockstep) ? std::clamp<s64>(m_params.lockstep_skew, 0, kMaxLag) : 0;
		m_idle_spin_ns = m_params.idle_spin_ns;
#if defined(__linux__)
		m_use_membarrier = (m_params.sleep_barrier == SleepBarrier::Auto) && RegisterMembarrier();
#else
		m_use_membarrier = false;
#endif
		m_ee_fence = !m_use_membarrier;

		// Nothing else touches any of this: the IOP thread does not exist yet. The thread's creation
		// orders these writes before its first read.
		m_replies.Reset();
		m_rules.Configure(m_params.rules);
		m_rules.Reset(m_params.start_frame);
		m_streams.store(0, std::memory_order_relaxed);
		m_ev_idle = false;
		m_ev_frame = 0;
		m_lockstep_skew_cur = m_lockstep_skew;
		m_e2i.Reset();
		m_e2i_spill.clear();
		m_e2i_spill_total = 0;
		m_e2i_spill_max = 0;
		m_catchups = 0;
		m_catchup_cycles = 0;
		m_i2e.Reset();
		m_e2i_kicks.TakeAll();
		m_call.fn = nullptr;
		m_call.arg = nullptr;
		m_call.state.store(kCallIdle, std::memory_order_relaxed);

		m_iop_pos = m_params.start_iop_pos;
		m_iop.pos_pub.store(m_iop_pos, std::memory_order_relaxed);
		m_iop.idle.store(false, std::memory_order_relaxed);
		m_sleep.sleeping.store(false, std::memory_order_relaxed);
		m_iop.held_gen.store(0, std::memory_order_relaxed);
		m_iop.done_seq.store(0, std::memory_order_relaxed);
		m_ee_wm_local = m_params.start_ee_cycle;
		m_ee.wm.store(m_ee_wm_local, std::memory_order_relaxed);
		m_ee.hold_target.store(kNoHold, std::memory_order_relaxed);
		m_ee.hold_gen.store(0, std::memory_order_relaxed);
		m_ee.spinning.store(false, std::memory_order_relaxed);
		m_ee.shutdown.store(false, std::memory_order_relaxed);
		m_ee.req_seq.store(0, std::memory_order_relaxed);
		m_last_seen_iop_pos = m_iop_pos;
		m_hold_requested = false;
		m_hold_pending = false;
		m_hold_gen_local = 0;
		m_in_call = false;
		m_req_seq_local = 0;
		m_iop_tid = std::thread::id();

		for (detail::Counter* c : {&m_lag_spins, &m_lag_spin_iterations, &m_lag_stall_ns, &m_lag_spins_parked, &m_lag_parked_stall_ns,
				 &m_emu_hold_requests, &m_emu_hold_stall_ns, &m_sif_ee_pumps, &m_hold_requests, &m_hold_markers, &m_hold_spin_iterations, &m_hold_sleeps,
				 &m_e2i_full_spins, &m_e2i_full_iterations, &m_e2i_full_failfast, &m_i2e_drained, &m_calls_served, &m_wakes_sent,
				 &m_wakes_dropped, &m_stop_checks, &m_handoffs, &m_slices, &m_items_applied, &m_parks, &m_holds_entered,
				 &m_calls_posted, &m_calls_cancelled, &m_i2e_full_waits, &m_kicks_applied, &m_lag_spins_idle, &m_lag_idle_stall_ns,
				 &m_idle_waits, &m_idle_ns, &m_sif_deferred, &m_near_waits, &m_near_wait_iterations, &m_near_wait_ns, &m_sif_deferred_applied,
				 &m_ee_event_tests, &m_ee_ff_wait_loop, &m_ee_ff_timeout_loop, &m_ee_ff_interpreter})
			c->Reset();

		// A hold that is live when the thread starts keeps it stopped: the IOP comes up held at the
		// position it was given, so there is nothing to catch up and it touches nothing.
		if (m_mode == IopThreadMode::Threaded && m_hold_depth > 0)
		{
			m_hold_gen_local = 1;
			m_ee.hold_gen.store(1, std::memory_order_relaxed);
			m_ee.hold_target.store(m_iop_pos, std::memory_order_relaxed);
			m_hold_requested = true;
		}

		m_sema.Reset();
		m_started.store(false, std::memory_order_relaxed);
		if (m_params.stack_size != 0)
			m_thread.SetStackSize(m_params.stack_size);
		// Open after the semaphore is reset: a host thread whose post is accepted wakes the semaphore, and
		// that wake-up must not be reset away.
		m_host.Open();
		if (!m_thread.Start([this] { ThreadMain(); }))
		{
			m_host.Close();
			return false;
		}

		// The thread has finished its setup (and recorded its id) when it sets this. A caller can
		// rely on the FPCR, the name and OnIopThread() as soon as Start() returns.
		while (!m_started.load(std::memory_order_acquire))
			std::this_thread::yield();
		m_running = true;
		m_start_count++;
		return true;
	}

	void Thread::Stop()
	{
		if (!m_running)
			return;
		pxAssertMsg(!OnIopThread(), "the IOP thread cannot stop itself");
		pxAssertMsg(!m_in_call, "Stop() from inside a CallOnEE function");

		// Host threads stop being accepted first. What was accepted before this point is in the queue, and
		// the IOP thread runs it before it exits (ThreadMain), so a command is never left behind.
		m_host.Close();

		// Every wait the IOP has checks this flag, so it never waits for the EE past here: a
		// CallOnEE still Posted is cancelled, a full I2E queue gives up, a hold ends.
		m_ee.shutdown.store(true, std::memory_order_release);
		m_hold_requested = false; // a ScopedHold destroyed after Stop() has nothing to release
		m_sema.NotifyOfWork(); // not filtered: this one must not be lost
		m_thread.Join();
		m_running = false;
		m_iop_tid = std::thread::id();
		m_mode = IopThreadMode::Off;
		m_lockstep_skew = 0;
		m_lockstep_skew_cur = 0;
	}

	void Thread::ThreadMain()
	{
		// Per-thread setup, as in MTVU.cpp and MTGS.cpp.
		Threading::SetNameOfCurrentThread(m_params.name);
		ThreadObserver::ScopedThread observed(ThreadObserver::Role::IOP);
		PageFaultHandler::InstallSecondaryThread();
		FPControlRegister::SetCurrent(m_params.fpcr);

		m_iop_tid = std::this_thread::get_id();
		m_started.store(true, std::memory_order_release);

		if (m_mode == IopThreadMode::Lockstep)
			LockstepLoop();
		else
			ThreadedLoop();

		// Stop() closed the queue to host threads before it asked this thread to leave; whatever they got in
		// before that runs here, on the thread that owns the devices, with the CPU thread waiting for the join.
		m_host.RunPending();
	}

	// Parks until `ready()` reports work or the thread is woken: the hold wait, the CallOnEE wait and
	// Lockstep's wait for a request. `ready` re-reads everything that can end the wait after `sleeping`
	// is set. Those wake-ups are never filtered by `sleeping` (hold release, call completion, Stop()) or,
	// in Lockstep, are ordered by a seq_cst store and load on the EE side, so a seq_cst store here is
	// enough. WorkSema spins for SPIN_TIME_NS before it blocks.
	template <class Ready>
	void Thread::ParkUntil(Ready&& ready)
	{
		m_iop.idle.store(true, std::memory_order_relaxed);
		m_sleep.sleeping.store(true, std::memory_order_seq_cst);
		if (!ready())
		{
			m_parks.Add();
			m_sema.WaitForWorkWithSpin();
		}
		m_sleep.sleeping.store(false, std::memory_order_relaxed);
		m_iop.idle.store(false, std::memory_order_relaxed);
	}

	// The IOP's half of the sleep handshake's barrier (IopThread.h, "Going to sleep"). False if the
	// barrier could not be made, in which case the IOP must not sleep.
	bool Thread::IopStoreLoadBarrier()
	{
#if defined(__linux__)
		if (m_use_membarrier)
			return Membarrier(MEMBARRIER_CMD_PRIVATE_EXPEDITED) == 0;
#endif
		std::atomic_thread_fence(std::memory_order_seq_cst);
		return true;
	}

	// The pacing loop has nothing to run. Watch the EE's words for idle_spin_ns: a publish stores to the
	// watermark's line, which ends the WFE, and WorkAvailable() looks again. The EE sends no wake-up
	// while the IOP watches, since `sleeping` is not set. After idle_spin_ns, sleep through the
	// handshake. Returns with work available or after a wake-up. While the IOP's wait group sleeps the
	// watch is kSleepingIdleWatchNs at most.
	void Thread::IdleWait()
	{
		m_idle_waits.Add();
		m_iop.idle.store(true, std::memory_order_relaxed);
		const u64 begin = NowNs();
		const bool watch_long = Placement::WaitSpins(Placement::WaitGroup::IOPForWork);
		const u64 deadline = begin + (watch_long ? m_idle_spin_ns : std::min<u64>(m_idle_spin_ns, kSleepingIdleWatchNs));
		u64 watch_end = 0; // when the watch gave way to a sleep; 0 while it has not
		bool watched = false;
		for (;;)
		{
			const u64 wm = m_ee.wm.load(std::memory_order_acquire);
			if (WorkAvailable())
				break;
			if (const u64 now = NowNs(); now >= deadline)
			{
				m_sleep.sleeping.store(true, std::memory_order_seq_cst);
				if (IopStoreLoadBarrier())
				{
					watch_end = now;
					if (!WorkAvailable())
					{
						m_parks.Add();
						const u64 late = m_sema.WaitForWork();
						if (!watch_long)
							Placement::NoteOversleep(Placement::WaitGroup::IOPForWork, late);
					}
					m_sleep.sleeping.store(false, std::memory_order_relaxed);
					break;
				}
				m_sleep.sleeping.store(false, std::memory_order_relaxed);
			}
			WaitForLineChange(m_ee.wm, wm);
			watched = true;
		}
		m_iop.idle.store(false, std::memory_order_relaxed);
		const u64 end = NowNs();
		m_idle_ns.Add(end - begin);
		// The watch found work before it gave way to a sleep.
		if (watched && watch_end == 0)
			Placement::NoteCaught(Placement::WaitGroup::IOPForWork);
		// The watch holds the core; the sleep after it does not.
		Placement::SpinIn group(Placement::WaitGroup::IOPForWork);
		Threading::AddSpinTime((watch_end != 0 ? watch_end : end) - begin);
	}

	Thread::Plan Thread::MakePlan(u64 wm)
	{
		const u64 next = m_e2i.NextStamp();
		const u64 target = std::min(wm, next);
		const s64 budget = static_cast<s64>(target - m_iop_pos);

		bool run = false;
		if (budget > 0)
		{
			// An item at the end of the slice is `next <= wm`, because target is then next.
			run = budget >= m_min_slice || next <= wm || m_ee.spinning.load(std::memory_order_relaxed);
		}
		if (!run && m_params.has_event && m_params.has_event())
			run = true;
		return {run, target};
	}

	bool Thread::WorkAvailable()
	{
		if (m_ee.shutdown.load(std::memory_order_seq_cst))
			return true;
		if (m_ee.hold_target.load(std::memory_order_seq_cst) != kNoHold)
			return true;
		if (m_host.HasPending() || m_e2i_kicks.Pending())
			return true;
		// An item that became due while the loop was deciding to sleep.
		if (m_e2i.NextStamp() <= m_iop_pos)
			return true;
		return MakePlan(m_ee.wm.load(std::memory_order_seq_cst)).run;
	}

	void Thread::ApplyDueItems()
	{
		E2IItem item;
		while (PopDueE2I(m_iop_pos, item))
		{
			if (m_params.apply_item)
				m_params.apply_item(item);
			m_items_applied.Add();
		}
	}

	void Thread::ApplyKicks()
	{
		if (!m_e2i_kicks.Pending())
			return;
		const u32 bits = m_e2i_kicks.TakeAll();
		if (bits == 0)
			return;
		m_kicks_applied.Add();
		if (m_params.apply_kicks)
			m_params.apply_kicks(bits);
	}

	// One slice, then the items that fell due inside it, then the publication. Publishing last lets the
	// EE's lag check (and a hold) trust that an iop_pos it reads has had its items applied.
	void Thread::RunOneSlice(u64 target)
	{
		u64 reached = m_params.run_slice(m_iop_pos, target);
		pxAssertMsg(reached >= m_iop_pos, "run_slice moved the IOP backwards");
		if (reached < m_iop_pos)
			reached = m_iop_pos;
		m_iop_pos = reached;
		ApplyDueItems();
		SampleStreams();
		// Pairs with the acquire load in CheckLag, the hold handshake and PublishedPos().
		m_iop.pos_pub.store(m_iop_pos, std::memory_order_release);
		m_slices.Add();
	}

	// IOP thread, at the end of a slice: what the IOP's devices are doing, for LagRule::Stream. Written only when it changes.
	void Thread::SampleStreams()
	{
		if (!m_params.sample_streams)
			return;
		const u32 now = m_params.sample_streams(m_iop_pos);
		if (now != m_streams.load(std::memory_order_relaxed))
			m_streams.store(now, std::memory_order_relaxed);
	}

	void Thread::ThreadedLoop()
	{
		while (!m_ee.shutdown.load(std::memory_order_acquire))
		{
			if (TryHold())
				continue;
			if (m_host.HasPending())
				m_host.RunPending();
			ApplyKicks();

			// The watermark is loaded before the ring is looked at: an item stamped at or before the
			// watermark was pushed before it was published, so the acquire here makes it visible.
			const u64 wm = m_ee.wm.load(std::memory_order_acquire);
			ApplyDueItems();
			const Plan plan = MakePlan(wm);
			if (plan.run)
			{
				RunOneSlice(plan.target);
				continue;
			}

			IdleWait();
		}
	}

	// A hold request, if there is one: run up to its cycle, say so, and stay still until it ends.
	// Returns false if there is no request.
	bool Thread::TryHold()
	{
		// A consistent (target, generation) pair. The EE stores the generation, then the target
		// (release), and clears the target before it bumps the generation again, so a generation
		// that reads the same before and after the target is the one that target was stored with.
		u64 target;
		u32 gen;
		for (;;)
		{
			const u32 before = m_ee.hold_gen.load(std::memory_order_acquire);
			target = m_ee.hold_target.load(std::memory_order_acquire);
			gen = m_ee.hold_gen.load(std::memory_order_relaxed);
			if (gen == before)
				break;
		}
		if (target == kNoHold)
			return false;

		// Catch up. Slices run exactly as in the normal loop, so the items stamped up to the
		// target are applied on the way.
		for (;;)
		{
			if (m_ee.shutdown.load(std::memory_order_acquire))
				return true;
			ApplyDueItems();
			if (static_cast<s64>(target - m_iop_pos) <= 0)
				break;
			RunOneSlice(std::min(target, m_e2i.NextStamp()));
		}
		ApplyKicks();

		m_holds_entered.Add();
		// Pairs with the acquire load of held_gen in AcquireHold(): everything this thread wrote is
		// visible to the EE once it sees its generation here. If the EE gave the request up while
		// this ran (its stop predicate fired), or made a newer one, this answers a generation nobody
		// waits for and HoldWait() returns at once, because the generation has moved on.
		m_iop.held_gen.store(gen, std::memory_order_release);
		HoldWait(gen);
		return true;
	}

	void Thread::HoldWait(u32 gen)
	{
		// The hold ends when hold_target is cleared, or when the generation moves on (the EE released
		// it and asked again before this thread looked), or on shutdown.
		const auto still_held = [this, gen] {
			return !m_ee.shutdown.load(std::memory_order_seq_cst) && m_ee.hold_target.load(std::memory_order_seq_cst) != kNoHold &&
			       m_ee.hold_gen.load(std::memory_order_seq_cst) == gen;
		};
		while (still_held())
			ParkUntil([&] { return !still_held(); });
	}

	bool Thread::PostI2E(u16 kind, u32 arg)
	{
		// The time of production is the IOP's now, not the time the item gets into the queue, which is later when the queue is full.
		const u32 stamp = static_cast<u32>(IopNow());
		if (m_i2e.TryPush(kind, arg, stamp)) [[likely]]
			return true;
		return WaitForI2ESpace(kind, arg, stamp);
	}

	// The IOP waits for the EE here, which the deadlock argument in IopThread.h allows. The EE empties
	// the queue at every event test and in every spin, so this is short. It polls rather than parks so
	// that the EE's drain has nothing to notify.
	bool Thread::WaitForI2ESpace(u16 kind, u32 arg, u32 stamp)
	{
		m_i2e_full_waits.Add();
		for (u32 n = 0;; n++)
		{
			if (m_ee.shutdown.load(std::memory_order_acquire))
				return false;
			if (m_i2e.TryPush(kind, arg, stamp))
				return true;
			if (n < kI2ESpaceSpins)
				SpinHint();
			else
				std::this_thread::sleep_for(kI2ESpacePollSleep);
		}
	}

	bool Thread::CallOnEEImpl(void (*fn)(void*), void* arg)
	{
		if (m_mode == IopThreadMode::Lockstep)
		{
			// The EE is blocked in the handoff and ordered with this thread by it.
			fn(arg);
			return true;
		}
		pxAssertMsg(OnIopThread(), "CallOnEE from a thread that is not the IOP thread");

		m_call.fn = fn;
		m_call.arg = arg;
		m_call.stamp = static_cast<u32>(IopNow());
		// Pairs with the acquire CAS in ServeCall().
		m_call.state.store(kCallPosted, std::memory_order_release);
		m_calls_posted.Add();

		if (!PostI2E(I2EKind::CallOnEE, 0))
		{
			m_call.state.store(kCallIdle, std::memory_order_relaxed);
			m_calls_cancelled.Add();
			return false;
		}

		for (;;)
		{
			u32 state = m_call.state.load(std::memory_order_acquire);
			if (state == kCallDone)
			{
				m_call.state.store(kCallIdle, std::memory_order_relaxed);
				return true;
			}
			if (state == kCallPosted && m_ee.shutdown.load(std::memory_order_acquire))
			{
				// Take the request back before the EE does. If the EE got there first it is running
				// the function; wait for it, because the function may be using this thread's state.
				if (m_call.state.compare_exchange_strong(state, kCallIdle, std::memory_order_acq_rel, std::memory_order_acquire))
				{
					m_calls_cancelled.Add();
					return false;
				}
				continue;
			}
			ParkUntil([this] {
				const u32 s = m_call.state.load(std::memory_order_seq_cst);
				return s == kCallDone || (s == kCallPosted && m_ee.shutdown.load(std::memory_order_seq_cst));
			});
		}
	}

	bool Thread::ShouldStop()
	{
		m_stop_checks.Add();
		return m_params.should_stop && m_params.should_stop();
	}

	void Thread::WakeIfParked(WakeSite site)
	{
		// The EE half of the sleep handshake: every caller has just stored what the IOP should see.
		EeStoreLoadBarrier();
		if (!m_sleep.sleeping.load(std::memory_order_relaxed))
			return;
		if (m_params.drop_wake && m_params.drop_wake(site))
		{
			m_wakes_dropped.Add();
			return;
		}
		m_wakes_sent.Add();
		m_sema.NotifyOfWork();
	}

	void Thread::WakeAfterPublish(u64 cycle)
	{
		// Waking an IOP with no budget to use is a wasted syscall: wake it when the EE is at least
		// S_min (and at least one cycle) ahead of where it was last seen.
		if (static_cast<s64>(cycle - m_last_seen_iop_pos) >= std::max<s64>(m_min_slice, 1))
			WakeIfParked(WakeSite::Publish);
	}

	void Thread::Wake()
	{
		WakeIfParked(WakeSite::Post);
	}

	void Thread::KickIop(u32 bits)
	{
		// A raise that finds every bit already up is covered by the earlier raise, whose wake-up
		// the IOP has either acted on or will.
		if (m_e2i_kicks.Raise(bits) != 0)
			WakeIfParked(WakeSite::Kick);
	}

	size_t Thread::DrainI2E()
	{
		size_t taken = 0;
		while (const I2EItem* head = m_i2e.Peek())
		{
			// Copy before Pop(): the slot is the IOP's to reuse once it is released. And pop before
			// handling, so a handler that waits and drains again sees only the later items.
			const I2EItem item = *head;
			m_i2e.Pop();
			taken++;
			if (item.kind == I2EKind::CallOnEE)
			{
				ServeCall();
			}
			else
			{
				if (item.kind == I2EKind::SbusIrq)
				{
					NoteReply(ReplyKind::SbusIrq, item.stamp);
					m_rules.OnIopReply(m_params.ee_cycle ? m_params.ee_cycle() : m_ee_wm_local);
				}
				if (m_params.handle_i2e)
					m_params.handle_i2e(item);
			}
		}
		m_i2e_drained.Add(taken);
		return taken;
	}

	void Thread::ServeCall()
	{
		// An entry whose request is gone (cancelled) or already served finds the slot in another
		// state and does nothing. A newer request it finds Posted is served early, which is fine:
		// each request runs once, because only one claim succeeds.
		u32 expected = kCallPosted;
		if (!m_call.state.compare_exchange_strong(expected, kCallRunning, std::memory_order_acq_rel, std::memory_order_acquire))
			return;

		void (*fn)(void*) = m_call.fn;
		void* arg = m_call.arg;
		NoteReply(ReplyKind::Call, m_call.stamp);
		const bool was_in_call = m_in_call;
		m_in_call = true;
		fn(arg);
		m_in_call = was_in_call;
		m_calls_served.Add();

		// Pairs with the acquire load of the state in CallOnEEImpl(): what the function wrote is
		// visible to the IOP when it sees Done.
		m_call.state.store(kCallDone, std::memory_order_release);
		m_sema.NotifyOfWork(); // not filtered: the IOP may be asleep waiting for exactly this
	}

	bool Thread::LagSpin(u64 cycle, s64 bound, bool near_bound)
	{
		// A held or stopped IOP cannot catch up, and a CallOnEE function runs with the IOP blocked.
		if (m_mode != IopThreadMode::Threaded || !m_running || m_hold_depth > 0 || m_in_call)
			return true;

		// The near bound's waits are not the lag bound's: they have counters of their own.
		if (!near_bound)
			m_lag_spins.Add();
		// What the IOP was doing when the wait began, read before the wake-up below: asleep (or on its
		// way), so the EE also waits for it to wake, or idle and awake, watching a watermark that gives it
		// less than S_min to run.
		const bool found_parked = m_sleep.sleeping.load(std::memory_order_relaxed);
		const bool found_idle = !found_parked && m_iop.idle.load(std::memory_order_relaxed);
		const auto begin = std::chrono::steady_clock::now();
		m_ee.spinning.store(true, std::memory_order_relaxed);
		WakeIfParked(WakeSite::SpinEntry);

		bool reached = false;
		u64 iterations = 0;
		for (;;)
		{
			SpinHint();
			iterations++;
			if (m_i2e.MayHaveItems())
				DrainI2E();
			const u64 pos = m_iop.pos_pub.load(std::memory_order_acquire);
			if (static_cast<s64>(cycle - pos) <= bound)
			{
				m_last_seen_iop_pos = pos;
				reached = true;
				break;
			}
			if ((iterations & (kSpinCheckInterval - 1)) == 0)
			{
				if (ShouldStop())
					break;
				WakeIfParked(WakeSite::SpinPeriodic);
			}
		}
		m_ee.spinning.store(false, std::memory_order_relaxed);
		const u64 stall_ns = static_cast<u64>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - begin).count());
		Threading::AddSpinTime(stall_ns);
		if (near_bound)
		{
			m_near_waits.Add();
			m_near_wait_iterations.Add(iterations);
			m_near_wait_ns.Add(stall_ns);
			return reached;
		}
		m_lag_spin_iterations.Add(iterations);
		m_lag_stall_ns.Add(stall_ns);
		if (found_parked)
		{
			m_lag_spins_parked.Add();
			m_lag_parked_stall_ns.Add(stall_ns);
		}
		else if (found_idle)
		{
			m_lag_spins_idle.Add();
			m_lag_idle_stall_ns.Add(stall_ns);
		}
		return reached;
	}

	bool Thread::PopDueE2I(u64 now, E2IItem& out)
	{
		if (m_e2i.TryPopDue(now, out))
			return true;
		// The ring is older than the spill, so the spill is looked at only once the ring has nothing due (and nothing at all
		// behind a head that is not due).
		if (m_e2i_spill.empty() || m_e2i.NextStamp() != StampedRing<kE2IRingCapacity>::kNoStamp || m_e2i_spill.front().stamp > now)
			return false;
		out = m_e2i_spill.front();
		m_e2i_spill.pop_front();
		return true;
	}

	u64 Thread::NextE2IStamp()
	{
		const u64 ring = m_e2i.NextStamp();
		if (ring != StampedRing<kE2IRingCapacity>::kNoStamp || m_e2i_spill.empty())
			return ring;
		return m_e2i_spill.front().stamp;
	}

	bool Thread::PostE2I(u64 stamp, u16 kind, u32 arg)
	{
		if (m_mode == IopThreadMode::Lockstep && m_lockstep_skew > 0) [[unlikely]]
		{
			// Never fails and never waits: see m_e2i_spill.
			if (m_e2i_spill.empty() && m_e2i.TryPush(stamp, kind, arg))
				return true;
			m_e2i_spill.push_back(E2IItem{stamp, kind, 0, arg});
			m_e2i_spill_total++;
			m_e2i_spill_max = std::max<u64>(m_e2i_spill_max, m_e2i_spill.size());
			return true;
		}
		if (!m_e2i.TryPush(stamp, kind, arg))
		{
			if (!WaitForE2ISpace(stamp, kind, arg))
				return false;
		}
		if (m_mode == IopThreadMode::Threaded)
		{
			// The watermark never trails a stamp in the ring, so the IOP learns of the item and may
			// run up to it. The push (the ring's release store) came first.
			if (stamp > m_ee_wm_local)
			{
				m_ee_wm_local = stamp;
				m_ee.wm.store(stamp, std::memory_order_release);
			}
			WakeIfParked(WakeSite::Post);
		}
		return true;
	}

	bool Thread::WaitForE2ISpace(u64 stamp, u16 kind, u32 arg)
	{
		// Making room takes the IOP consuming, which it cannot do while it is held, while it is
		// blocked in CallOnEE (this may be that call's function), or if it is not running.
		if (m_mode != IopThreadMode::Threaded || !m_running || m_hold_depth > 0 || m_in_call)
		{
			m_e2i_full_failfast.Add();
			return false;
		}

		m_e2i_full_spins.Add();
		m_ee.spinning.store(true, std::memory_order_relaxed);
		WakeIfParked(WakeSite::SpinEntry);

		bool queued = false;
		Threading::SpinTimer spin;
		u64 iterations = 0;
		for (;;)
		{
			SpinHint();
			spin.Check();
			iterations++;
			if (m_i2e.MayHaveItems())
			{
				// What the EE runs for the IOP meanwhile is work, not waiting.
				Threading::AddSpinTime(spin.End());
				DrainI2E();
				spin = {};
			}
			if (m_e2i.TryPush(stamp, kind, arg))
			{
				queued = true;
				break;
			}
			if ((iterations & (kSpinCheckInterval - 1)) == 0)
			{
				if (ShouldStop())
					break;
				WakeIfParked(WakeSite::SpinPeriodic);
			}
		}
		m_ee.spinning.store(false, std::memory_order_relaxed);
		Threading::AddSpinTime(spin.End());
		m_e2i_full_iterations.Add(iterations);
		return queued;
	}

	void Thread::AcquireHold(HoldKind kind)
	{
		// The IOP is already stopped for a hold taken inside another, inside a CallOnEE function, in
		// Lockstep (it only runs while the EE is in a handoff) and with no thread running, so those
		// only count.
		if (m_hold_depth > 0 || m_in_call || !m_running || m_mode != IopThreadMode::Threaded)
		{
			m_hold_depth++;
			m_hold_markers.Add();
			return;
		}

		m_hold_requests.Add();
		const u64 cycle = m_params.ee_cycle ? m_params.ee_cycle() : m_ee_wm_local;
		if (cycle > m_ee_wm_local)
		{
			m_ee_wm_local = cycle;
			m_ee.wm.store(cycle, std::memory_order_release);
		}

		// The generation first, relaxed; the target after it, release. The IOP reads them in the
		// opposite order, so a target it sees carries the generation that went with it.
		const u32 gen = ++m_hold_gen_local;
		m_ee.hold_gen.store(gen, std::memory_order_relaxed);
		m_ee.hold_target.store(cycle, std::memory_order_release);
		m_hold_requested = true;
		m_hold_pending = true;

		m_ee.spinning.store(true, std::memory_order_relaxed);
		WakeIfParked(WakeSite::SpinEntry);

		// A hold never gives up and never asks Params::should_stop (see ScopedHold). The IOP reaches the
		// hold after its current slice, and this loop serves its queue and CallOnEE functions meanwhile.
		const bool may_sleep = (kind == HoldKind::Lifecycle);
		const auto begin = std::chrono::steady_clock::now();
		Threading::SpinTimer spin;
		bool sleeping = false;
		u64 iterations = 0;
		for (;;)
		{
			if (sleeping)
			{
				m_hold_sleeps.Add();
				spin.Yielding();
				std::this_thread::sleep_for(kPollSleep);
			}
			else
			{
				SpinHint();
				spin.Check();
			}
			iterations++;
			// Pairs with the release store in TryHold(): the IOP's state is visible from here.
			if (m_iop.held_gen.load(std::memory_order_acquire) == gen)
				break;
			if (m_i2e.MayHaveItems())
			{
				// What the EE runs for the IOP meanwhile is work, not waiting.
				Threading::AddSpinTime(spin.End());
				DrainI2E();
				spin = {};
			}
			if (sleeping)
			{
				if (iterations % kSleepingWakeInterval == 0)
					WakeIfParked(WakeSite::SpinPeriodic);
			}
			else if ((iterations & (kSpinCheckInterval - 1)) == 0)
			{
				WakeIfParked(WakeSite::SpinPeriodic);
				if (may_sleep && std::chrono::steady_clock::now() - begin >= std::chrono::nanoseconds(SPIN_TIME_NS))
					sleeping = true;
			}
		}
		m_ee.spinning.store(false, std::memory_order_relaxed);
		Threading::AddSpinTime(spin.End());
		m_hold_spin_iterations.Add(iterations);
		m_hold_pending = false;
		if (kind == HoldKind::Emulation)
		{
			m_emu_hold_requests.Add();
			m_emu_hold_stall_ns.Add(static_cast<u64>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - begin).count()));
		}

		m_hold_depth++;
		// The loop looks for the hold before it drains, so the IOP's last items may still be queued.
		// With the IOP stopped the queue cannot grow, so after this nothing it did before the hold
		// is waiting for the EE.
		DrainI2E();
		if (m_params.on_hold_acquired)
			m_params.on_hold_acquired();
	}

	void Thread::ReleaseHold()
	{
		pxAssertMsg(m_hold_depth > 0, "ScopedHold released with none held");
		if (--m_hold_depth != 0)
			return;
		// A hold taken inside a CallOnEE function that the spin of AcquireHold() ran is a counter
		// that starts and ends while the outer request is still waiting to be granted. Ending it must
		// leave that request alone.
		if (!m_hold_requested || m_hold_pending)
			return;
		m_hold_requested = false;
		// Pairs with the acquire load of hold_target in HoldWait(): what the EE wrote while it held
		// the IOP is visible to the IOP when it resumes.
		m_ee.hold_target.store(kNoHold, std::memory_order_release);
		m_sema.NotifyOfWork(); // not filtered
	}

	void Thread::Resync(u64 ee_cycle, u64 iop_pos)
	{
		pxAssertMsg(m_hold_depth > 0 || !m_running, "Resync() needs the IOP held or stopped");
		m_e2i.Reset();
		m_e2i_spill.clear();
		m_i2e.Reset();
		m_e2i_kicks.TakeAll();
		m_rules.ResetClocks();
		m_ee_wm_local = ee_cycle;
		m_iop_pos = iop_pos;
		m_last_seen_iop_pos = iop_pos;
		// Relaxed: the IOP reads these after the release that ends the hold (or, in Lockstep, after
		// the next handoff's request), which orders them.
		m_ee.wm.store(ee_cycle, std::memory_order_relaxed);
		m_iop.pos_pub.store(iop_pos, std::memory_order_relaxed);
	}

	u64 Thread::LockstepCall(u32 kind, u64 arg)
	{
		pxAssertMsg(m_running && m_mode == IopThreadMode::Lockstep, "a Lockstep handoff needs a running Lockstep thread");
		pxAssertMsg(!OnIopThread(), "a Lockstep handoff from the IOP thread");

		m_ls.kind = kind;
		m_ls.arg = arg;
		const u64 seq = ++m_req_seq_local;
		// The request is the plain writes above, released by this store. seq_cst, with the IOP's
		// seq_cst store of `sleeping` and re-check (ParkUntil), means a request cannot be slept through, so
		// the wake can be filtered by `sleeping` and WorkSema's state does not pile up wake-ups.
		m_ee.req_seq.store(seq, std::memory_order_seq_cst);
		if (m_sleep.sleeping.load(std::memory_order_seq_cst))
		{
			m_wakes_sent.Add();
			m_sema.NotifyOfWork();
		}

		// The EE is blocked here, and the IOP never waits for it in Lockstep, so this ends when the
		// request does. It does not look at the stop predicate: giving up halfway would leave the
		// IOP running against the EE.
		while (m_iop.done_seq.load(std::memory_order_acquire) != seq)
			SpinHint();
		m_handoffs.Add();
		return m_ls.result;
	}

	u64 Thread::LockstepRunSlice(u64 target)
	{
		return LockstepCall(kLsRunSlice, target);
	}

	size_t Thread::LockstepApplyUpTo(u64 stamp)
	{
		return static_cast<size_t>(LockstepCall(kLsApplyUpTo, stamp));
	}

	u64 Thread::LockstepCatchUp(u64 ee_cycle)
	{
		const u64 before = m_iop_pos;
		const u64 reached = LockstepCall(kLsCatchUp, ee_cycle);
		m_catchups++;
		if (reached > before)
			m_catchup_cycles += reached - before;
		return reached;
	}

	void Thread::LockstepLoop()
	{
		u64 done = 0;
		for (;;)
		{
			// Pairs with the release (seq_cst) store of req_seq in LockstepCall(): the request's
			// fields, and everything the EE did before it, are visible.
			const u64 seq = m_ee.req_seq.load(std::memory_order_acquire);
			if (seq != done)
			{
				// The EE is blocked in the handoff, so host commands may touch EE-owned state here
				// as IOP code may.
				if (m_host.HasPending())
					m_host.RunPending();

				if (m_ls.kind == kLsCatchUp)
				{
					LockstepSkewedSlice(m_ls.arg, 0);
					m_iop.pos_pub.store(m_iop_pos, std::memory_order_relaxed);
					m_ls.result = m_iop_pos;
				}
				else if (m_ls.kind == kLsRunSlice)
				{
					if (m_lockstep_skew > 0)
					{
						LockstepSkewedSlice(m_ls.arg, m_lockstep_skew_cur);
					}
					else
					{
						const u64 reached = m_params.run_slice(m_iop_pos, m_ls.arg);
						pxAssertMsg(reached >= m_iop_pos, "run_slice moved the IOP backwards");
						m_iop_pos = std::max(reached, m_iop_pos);
					}
					SampleStreams();
					m_iop.pos_pub.store(m_iop_pos, std::memory_order_relaxed);
					m_ls.result = m_iop_pos;
				}
				else
				{
					u64 applied = 0;
					while (const E2IItem* head = m_e2i.Peek())
					{
						if (head->stamp > m_ls.arg)
							break;
						const E2IItem item = *head;
						m_e2i.Pop();
						if (m_params.apply_item)
							m_params.apply_item(item);
						m_items_applied.Add();
						applied++;
					}
					m_ls.result = applied;
				}

				done = seq;
				// Pairs with the acquire load of done_seq in LockstepCall(): what the IOP wrote while
				// it ran is visible to the EE once it returns.
				m_iop.done_seq.store(seq, std::memory_order_release);
				continue;
			}

			if (m_ee.shutdown.load(std::memory_order_acquire))
				break;
			ParkUntil([this, done] {
				return m_ee.req_seq.load(std::memory_order_seq_cst) != done || m_ee.shutdown.load(std::memory_order_seq_cst);
			});
		}
	}

	// The Lockstep handoff with a skew. The IOP runs towards `ee_cycle - skew`, one slice per item, as the Threaded loop
	// does: it applies the items that are due, runs to the next item's stamp or to the goal, whichever comes first, and
	// repeats. So an item takes effect when the IOP's own clock reaches its stamp, and the IOP ends the handoff
	// at the goal, D behind the EE, plus the overshoot of its last block (which the next handoff takes into account:
	// it runs from where the IOP really is). Until the EE has run `skew` cycles from where the IOP started there is no
	// budget, and the IOP does not run.
	//
	// The one extra slice with no budget is the pending-event case of the pacing loop (has_event): the IOP has work of
	// its own (an interrupt) even though the clock has nothing to give it, once per handoff, as in Off.
	u64 Thread::LockstepSkewedSlice(u64 ee_cycle, s64 skew)
	{
		const s64 goal = static_cast<s64>(ee_cycle) - skew;
		bool event_slice_run = false;
		for (;;)
		{
			ApplyDueItems();

			s64 stop = goal;
			const u64 next = NextE2IStamp();
			if (next != StampedRing<kE2IRingCapacity>::kNoStamp && static_cast<s64>(next) < stop)
				stop = static_cast<s64>(next);

			if (stop - static_cast<s64>(m_iop_pos) <= 0)
			{
				if (event_slice_run || !m_params.has_event || !m_params.has_event())
					break;
				event_slice_run = true;
			}

			const u64 reached = m_params.run_slice(m_iop_pos, static_cast<u64>(stop));
			pxAssertMsg(reached >= m_iop_pos, "run_slice moved the IOP backwards");
			m_iop_pos = std::max(reached, m_iop_pos);
			m_slices.Add();
		}
		SampleStreams();
		return m_iop_pos;
	}

	Thread::Ticket Thread::PostHostCommand(HostCommandQueue::Command command)
	{
		const Ticket ticket = m_host.Post(std::move(command));
		// Not filtered: a host thread cannot know whether the IOP is about to sleep, and commands are
		// rare (a disc change, a settings change).
		m_sema.NotifyOfWork();
		return ticket;
	}

	Thread::Ticket Thread::TryPostHostCommand(HostCommandQueue::Command command)
	{
		const Ticket ticket = m_host.TryPost(std::move(command));
		// Only an accepted command wakes the thread; a refused one is not in the queue.
		if (ticket != 0)
			m_sema.NotifyOfWork();
		return ticket;
	}

	void Thread::ReapplyFpcr(FPControlRegister value)
	{
		PostHostCommand([value] { FPControlRegister::SetCurrent(value); });
	}

	Stats Thread::GetStats() const
	{
		Stats s = {};
		s.lag_spins = m_lag_spins.Get();
		s.lag_spin_iterations = m_lag_spin_iterations.Get();
		s.lag_stall_ns = m_lag_stall_ns.Get();
		s.lag_spins_parked = m_lag_spins_parked.Get();
		s.lag_parked_stall_ns = m_lag_parked_stall_ns.Get();
		s.emu_hold_requests = m_emu_hold_requests.Get();
		s.emu_hold_stall_ns = m_emu_hold_stall_ns.Get();
		s.sif_ee_pumps = m_sif_ee_pumps.Get();
		s.sif_deferred = m_sif_deferred.Get();
		s.near_waits = m_near_waits.Get();
		s.near_wait_iterations = m_near_wait_iterations.Get();
		s.near_wait_ns = m_near_wait_ns.Get();
		s.sif_deferred_applied = m_sif_deferred_applied.Get();
		s.hold_requests = m_hold_requests.Get();
		s.hold_markers = m_hold_markers.Get();
		s.hold_spin_iterations = m_hold_spin_iterations.Get();
		s.hold_sleeps = m_hold_sleeps.Get();
		s.e2i_full_spins = m_e2i_full_spins.Get();
		s.e2i_full_iterations = m_e2i_full_iterations.Get();
		s.e2i_full_failfast = m_e2i_full_failfast.Get();
		s.i2e_drained = m_i2e_drained.Get();
		s.calls_served = m_calls_served.Get();
		s.wakes_sent = m_wakes_sent.Get();
		s.wakes_dropped = m_wakes_dropped.Get();
		s.stop_checks = m_stop_checks.Get();
		s.handoffs = m_handoffs.Get();
		s.ee_event_tests = m_ee_event_tests.Get();
		s.ee_ff_wait_loop = m_ee_ff_wait_loop.Get();
		s.ee_ff_timeout_loop = m_ee_ff_timeout_loop.Get();
		s.ee_ff_interpreter = m_ee_ff_interpreter.Get();
		const ReplyStats& r = m_replies.Stats();
		s.replies = r.replies;
		s.late_replies = r.late;
		s.idle_overshoots = r.idle_overshoots;
		s.idle_overshoot_cycles = r.idle_overshoot_cycles;
		s.idle_overshoot_max = r.idle_overshoot_max;
		s.late_ee_busy = r.late_ee_busy;
		s.late_idle_light = r.late_idle_light;
		s.idle_overshoots_unbroken = r.idle_overshoots_unbroken;
		s.idle_overshoots_90 = r.idle_overshoots_90;
		s.slices = m_slices.Get();
		s.items_applied = m_items_applied.Get();
		s.parks = m_parks.Get();
		s.holds_entered = m_holds_entered.Get();
		s.calls_posted = m_calls_posted.Get();
		s.calls_cancelled = m_calls_cancelled.Get();
		s.i2e_full_waits = m_i2e_full_waits.Get();
		s.kicks_applied = m_kicks_applied.Get();
		s.lag_spins_idle = m_lag_spins_idle.Get();
		s.lag_idle_stall_ns = m_lag_idle_stall_ns.Get();
		s.idle_waits = m_idle_waits.Get();
		s.idle_ns = m_idle_ns.Get();
		s.sleep_barrier_membarrier = m_use_membarrier ? 1 : 0;
		return s;
	}
} // namespace IopThread
