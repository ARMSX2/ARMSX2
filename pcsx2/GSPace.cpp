// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "Common.h"
#include "GSPace.h"

#include "Config.h"
#include "Dmac.h"
#include "EECycleRateSampler.h"
#include "GS.h"
#include "Gif.h"
#include "Gif_Unit.h"
#include "IPU/IPU.h"
#include "MTGS.h"
#include "Memory.h"
#include "R5900.h"
#include "VMManager.h"
#include "ps2/HwInternal.h"

#include "common/HostSys.h"
#include "common/Threading.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <utility>

namespace GSPace
{
	bool g_configured = false;
	bool g_running = false;

	namespace
	{
		constexpr s32 POLL_CYCLES = 153754; // 1/32 NTSC field
		constexpr u32 MAX_HOLD_FIELDS = 30;
		constexpr u32 QUIET_FIELDS = 120;
		constexpr u32 RECENT_FIELDS = 60;
		constexpr u64 NTSC_FIELD_CYCLES = 4920120;
		constexpr u32 MARK_COUNT = 8192;

		enum Signal : u8 { D1, D2, Finish };
		enum class Delay : u8 { None, Graphics, Processor };

		struct Hold
		{
			Delay delay = Delay::None;
			u32 mark = 0; // last packet before this signal
			u32 need = 0; // last packet due when the transfer started
			u32 field = 0;
			u64 cycle = 0;
			u64 finish_due = 0;
			bool ever_read = false;
			bool read = false;
			bool skipped = false;

			bool Open() const { return delay != Delay::None; }
		};

		struct Mark
		{
			u64 ticks;
			u32 field;
			u32 path;
		};

		// The EE owns all policy state. Only the sequence number crosses the
		// thread boundary, in the same queue as the packets it covers.
		struct State
		{
			Hold holds[3];
			bool bypass[3] = {};
			u32 newest = 0;
			bool pending = false;
			bool data = false;
			u32 last_path = 0;
			u32 finish_path = 3;
			u32 latch = 0;
			u32 need[2] = {};
			u32 newest_need = 0;
			u32 field = 0;
			u64 anchor = 0;
			u64 field_cycles = NTSC_FIELD_CYCLES;
			u64 frequency = 0;
			bool graphics_late = false;
			u32 last_late = 0;
			bool processor_late = false;
			u8 late_fields = 0;
			u32 quiet = 0;
			u32 graphics_activity = 0;
			u32 idle_activity = 0;
		};
		State s;
		Mark s_marks[MARK_COUNT];
		std::atomic_bool s_submit{false};
		std::atomic<u32> s_passed{0};
		std::atomic_bool s_waiting{false};
		Threading::KernelSemaphore s_semaphore;

		u32 NextMark(u32 number)
		{
			return number == UINT32_MAX ? 1 : number + 1;
		}

		struct Backlog
		{
			u32 age;
			const Mark* oldest;
		};

		Backlog GraphicsBacklog()
		{
			const u32 passed = s_passed.load();
			if (passed == s.newest)
				return {};
			const u32 oldest = NextMark(passed);
			// The command queue is larger than the history. Stop queuing and
			// skip synthetic busy reads until the oldest mark is known again.
			if (s.newest - oldest >= MARK_COUNT)
				return {MAX_HOLD_FIELDS + 2, nullptr};
			const Mark& mark = s_marks[oldest % MARK_COUNT];
			return {s.field - mark.field, &mark};
		}

		bool Behind(u32 need)
		{
			return s.graphics_late && need && static_cast<s32>(need - s_passed.load()) > 0;
		}

		u32 PushMark()
		{
			s.newest = NextMark(s.newest);
			s.data = false;
			s.pending = false;
			s_marks[s.newest % MARK_COUNT] = {GetCPUTicks(), s.field, std::min(s.last_path + 1, 3u)};
			MTGS::SendPaceMark(s.newest);
			return s.newest;
		}

		u32 CompletionMark()
		{
			if (s.pending)
				return NextMark(s.newest);
			if (!s.data && s.newest)
				return s.newest;
			// VU1 packets still waiting for their place in the queue must
			// precede this mark. Reserve the number until the next event test.
			if (gifUnit.gifPath[GIF_PATH_1].mtvu.fakePackets != 0)
			{
				s.pending = true;
				return NextMark(s.newest);
			}
			return PushMark();
		}

		u64 DueTicks()
		{
			// A reset can move the guest clock backwards before the next field.
			const u64 cycles = cpuRegs.cycle - s.anchor;
			if (cycles >= 2 * NTSC_FIELD_CYCLES)
				return 0;
			const double ticks = static_cast<double>(VMManager::Internal::GetLimiterTicksPerFrame());
			return VMManager::Internal::GetLimiterFrameStart() + static_cast<u64>(cycles * ticks / s.field_cycles);
		}

		// Let the GS thread catch up while the guest is ahead of the limiter.
		// With a vblank interrupt pending the guest clock must stay stopped,
		// even when behind the limiter. Give up after one second in that case.
		template <typename F>
		void WaitWhile(F pending, u64 until)
		{
			const u64 now = GetCPUTicks();
			if (!pending() || now >= until || until - now > s.frequency)
				return;
			const u64 begin = EECycleRateSampler::BeginWait();
			// Sequential consistency pairs with GSOnMark. Either its store is
			// visible to pending() or it sees this waiter and posts.
			s_waiting.store(true);
			MTGS::PaceWake();
			while (pending())
			{
				const u64 ticks = GetCPUTicks();
				if (ticks >= until)
					break;
				const u64 left = std::min(until - ticks, s.frequency / 50);
				s_semaphore.TimedWait(static_cast<u32>(std::max<u64>(1, left * 1000000 / s.frequency)));
			}
			s_waiting.store(false);
			while (s_semaphore.TryWait())
				;
			EECycleRateSampler::EndGSWait(begin);
		}

		bool InterruptsEnabled()
		{
			const auto& st = cpuRegs.CP0.n.Status;
			return (st.val & 0x400) && st.b.EIE && st.b.IE && !st.b.EXL && !st.b.ERL;
		}

		bool VBlankBlocked()
		{
			if (InterruptsEnabled())
				return false;
			const u32 pending = psHu32(INTC_STAT) & psHu32(INTC_MASK);
			return (pending & (1u << INTC_VBLANK_S)) || ((pending & (1u << INTC_GS)) && CSRreg.VSINT && !GSIMR.VSMSK);
		}

		EE_EventType Event(Signal sig)
		{
			return sig == D1 ? DMAC_VIF1 : sig == D2 ? DMAC_GIF : DMAC_GIF_UNIT;
		}

		bool Masked(Signal sig)
		{
			if (sig == Finish)
				return GSIMR.FINISHMSK || !(psHu32(INTC_MASK) & (1u << INTC_GS));
			// With D_PCR set, BC0F/BC0T can observe completion without a read.
			return !((psHu32(DMAC_PCR) | psHu16(DMAC_STAT + 2)) & (1u << Event(sig)));
		}

		void Schedule(Signal sig, s32 cycles)
		{
			cpuSchedulePacingEvent(Event(sig), cycles);
			CPU_SET_DMASTALL(Event(sig), true);
		}

		void Release(Signal sig)
		{
			const Hold h = std::exchange(s.holds[sig], Hold{});
			if (!h.Open())
				return;

			CPU_SET_DMASTALL(Event(sig), false);
			// A channel and FINISH covering the same packet must complete in order.
			Hold& finish = s.holds[Finish];
			if (sig != Finish && h.delay == Delay::Graphics && finish.delay == Delay::Graphics &&
				h.mark == finish.mark && !finish.finish_due)
			{
				finish.finish_due = cpuRegs.cycle + 120;
				Schedule(Finish, 120);
			}
		}

		bool DelayProcessor(Signal sig, const Hold& h, s32* step)
		{
			if (!s.processor_late || cpuRegs.cycle - h.cycle >= 4 * s.field_cycles)
				return false;
			const u64 due = DueTicks();
			if (!due)
				return false;
			const s64 lag = static_cast<s64>(GetCPUTicks() - due);
			if (lag <= static_cast<s64>(s.frequency * 52 / 100000))
				return false;

			// Only a masked signal can wait through a handler. Once the game
			// stops polling it, or resumes work after a skip, let it through.
			const bool masked = Masked(sig);
			if (!InterruptsEnabled())
			{
				if (!masked || VBlankBlocked())
					return false;
			}
			else if (h.Open() && !h.read && (masked ? h.ever_read : !h.skipped))
				return false;

			const double cycles = static_cast<double>(lag) * s.field_cycles / VMManager::Internal::GetLimiterTicksPerFrame();
			*step = static_cast<s32>(std::clamp<double>(cycles, 64, POLL_CYCLES));
			return true;
		}

		bool Poll(Signal sig)
		{
			if (!PacingOn() || std::exchange(s.bypass[sig], false))
				return false;
			Hold& h = s.holds[sig];
			if (!h.Open())
			{
				h.cycle = cpuRegs.cycle;
				h.field = s.field;
				const u32 path = s.finish_path < 3 ? s.finish_path : s.last_path;
				h.need = s.need[sig == Finish ? (path == 2 ? D2 : D1) : sig];
				h.mark = CompletionMark();
			}

			// VIF1 can mask path 3. Keep its packet mark, but let the game
			// observe GIF completion before it starts the next transfer.
			if ((sig == D2 && vif1ch.chcr.STR) || (!h.Open() && sig != D1 && !InterruptsEnabled() && Behind(h.need)))
			{
				Release(sig);
				return false;
			}

			const auto pending = [&h] { return Behind(h.need); };
			const auto shares = [&h](const Hold& channel) {
				return channel.delay == Delay::Graphics && channel.mark == h.mark;
			};
			s32 step = POLL_CYCLES;
			if (pending() || (sig == Finish && (shares(s.holds[D1]) || shares(s.holds[D2]))))
			{
				if (s.field - h.field >= MAX_HOLD_FIELDS)
				{
					Release(sig);
					return false;
				}
				if (h.delay != Delay::Graphics)
					MTGS::PaceWake();
				h.delay = Delay::Graphics;
				s.graphics_activity = RECENT_FIELDS;
				WaitWhile(pending, DueTicks());
				if (VBlankBlocked() && pending())
				{
					WaitWhile(pending, GetCPUTicks() + s.frequency);
					if (pending())
					{
						Release(sig);
						return false;
					}
				}
				if (!pending())
					step = 64;
			}
			else if (DelayProcessor(sig, h, &step))
				h.delay = Delay::Processor;
			else
			{
				Release(sig);
				return false;
			}
			h.read = h.skipped = false;
			Schedule(sig, step);
			return true;
		}

		void ReadHeld(Signal sig)
		{
			Hold& h = s.holds[sig];
			if (!h.Open())
				return;
			h.read = h.ever_read = true;
			if (VBlankBlocked())
			{
				if (h.delay == Delay::Graphics)
					WaitWhile([&h] { return Behind(h.need); }, GetCPUTicks() + s.frequency);
				cpuSchedulePacingEvent(Event(sig), 4);
				return;
			}
			if (cpuRegs.nextEventCycle > cpuRegs.cycle && cpuRegs.cycle - cpuRegs.lastEventCycle > 8)
			{
				cpuRegs.cycle = cpuRegs.nextEventCycle;
				s.idle_activity = RECENT_FIELDS;
			}
		}

		// Movies are not paced. A game can show another buffer while it uploads the next picture of a movie, and an end that is held back leaves
		// that on the screen.
		bool CanPace()
		{
			return g_configured && !FMVstarted && VMManager::GetLimiterMode() == LimiterModeType::Nominal &&
				VMManager::GetTargetSpeed() == 1.0f && !VMManager::IsUsingVSyncForTiming() &&
				!VMManager::IsTargetSpeedAdjustedToHost() && VMManager::Internal::GetLimiterTicksPerFrame() > 0;
		}

		void Reset(bool running)
		{
			// No old mark may arrive after the sequence restarts.
			if ((running || g_running) && MTGS::IsOpen())
			{
				if (g_running)
					MTGS::RunOnGSThread(GSResetPacing);
				MTGS::WaitForRingEmpty();
			}
			s = {};
			s.anchor = cpuRegs.cycle;
			s.frequency = GetTickFrequency();
			s_passed.store(0);
			g_running = running;
			s_submit.store(running, std::memory_order_release);
		}

		void CheckLimiter()
		{
			const bool running = CanPace();
			if (running == g_running)
				return;

			// Every held signal already has an event. Keep delivery in the
			// ordinary handlers, with the channels before a shared FINISH.
			for (Signal sig : {D1, D2, Finish})
			{
				if (!s.holds[sig].Open())
					continue;
				Release(sig);
				if (sig != Finish)
					cpuSchedulePacingEvent(Event(sig), 4);
			}
			Reset(running);
		}
	} // namespace

	void OnBoot()
	{
		g_configured = EmuConfig.Speedhacks.DynamicPacing;
		Reset(CanPace());
	}

	void OnShutdown()
	{
		g_configured = false;
		if (g_running)
			Reset(false);
	}

	void OnStateLoaded()
	{
		// The loaded EE event queue replaces the old one. Don't deliver holds
		// from the previous timeline into it.
		OnBoot();
	}

	void OnSettingsChanged()
	{
		g_configured = EmuConfig.Speedhacks.DynamicPacing;
		CheckLimiter();
	}

	void OnVSyncStart(u64)
	{
		CheckLimiter();
		if (!PacingOn())
			return;

		s.field++;
		if (s.graphics_activity)
			s.graphics_activity--;
		if (s.idle_activity)
			s.idle_activity--;
		if (s.processor_late && ++s.quiet >= QUIET_FIELDS)
			s.processor_late = false;

		// Don't move the target of new transfers while a graphics completion
		// is already waiting for work from a previous field.
		for (const Hold& h : s.holds)
		{
			if (h.delay == Delay::Graphics)
				return;
		}
		s.latch = s.newest;
	}

	void OnVSyncEnd(u64 cycle)
	{
		if (s.field > 1 && cycle > s.anchor && cycle - s.anchor < 2 * NTSC_FIELD_CYCLES)
			s.field_cycles = cycle - s.anchor;
		s.anchor = cycle;
	}

	void OnLimiterDone()
	{
		// Catch-up can run several vblanks in less than a field of real time.
		const auto [age, oldest] = GraphicsBacklog();
		if (oldest && age >= 2 &&
			GetCPUTicks() - oldest->ticks >= static_cast<u64>(VMManager::Internal::GetLimiterTicksPerFrame()))
		{
			s.graphics_late = true;
			s.last_late = s.field;
		}
		else if (s.field - s.last_late >= QUIET_FIELDS)
			s.graphics_late = false;
	}

	bool OnThrottle(bool vsync_start, s64 delta, s64 work_delta, s64 ticks_per_frame, u64 expected_end, u64* frame_start)
	{
		// Two starts at least 1 ms late in eight fields indicate processor lag.
		if (vsync_start)
		{
			const bool late = work_delta >= static_cast<s64>((s.frequency + 999) / 1000);
			s.late_fields = static_cast<u8>((s.late_fields << 1) | late);
			if (late)
				s.quiet = 0;
			if (!s.processor_late && std::popcount(s.late_fields) >= 2)
			{
				s.processor_late = true;
				s.quiet = 0;
			}
		}

		// Carry up to three fields of lag only while idle skips can repay it.
		if (!s.processor_late || !s.idle_activity || delta < 0)
			return false;
		if (!vsync_start)
			*frame_start = expected_end + static_cast<u64>(std::max<s64>(0, delta - 3 * ticks_per_frame));
		return true;
	}

	void OnDataCommand(u32 path)
	{
		s.data = true;
		s.last_path = path;
	}

	void OnEventTest(bool iop_off)
	{
		if (eeFastForwardKind)
		{
			OnIntcSkip();
			if (iop_off)
				eeFastForwardKind = 0;
		}
		if (s.pending && gifUnit.gifPath[GIF_PATH_1].mtvu.fakePackets == 0)
			PushMark();
	}

	void OnIntcSkip()
	{
		for (Hold& h : s.holds)
		{
			if (h.Open())
			{
				h.skipped = true;
				s.idle_activity = RECENT_FIELDS;
			}
		}
	}

	void OnD1Start()
	{
		s.newest_need = s.need[D1] = s.latch;
		if (s.holds[D2].Open())
		{
			// Retry the earlier GIF end with its usual FIFO and mask checks.
			Release(D2);
			cpuClearInt(DMAC_GIF);
			s.bypass[D2] = true;
			gifInterrupt();
			s.bypass[D2] = false;
		}
	}

	void OnD2Start()
	{
		s.newest_need = s.need[D2] = s.latch;
	}

	void NoteFinishPath(u32 path)
	{
		s.finish_path = path;
	}

	bool HoldD1End()
	{
		return Poll(D1);
	}

	bool HoldD2End()
	{
		return Poll(D2);
	}

	bool HoldFinish()
	{
		const bool held = gifUnit.gsFINISH.gsFINISHPending && (s.holds[Finish].Open() || Poll(Finish));
		s.finish_path = 3;
		return held;
	}

	bool FinishPoll()
	{
		const Hold& h = s.holds[Finish];
		if (!h.Open())
			return false;
		if (!h.finish_due)
			return Poll(Finish);
		if (cpuRegs.cycle >= h.finish_due)
		{
			Release(Finish);
			return false;
		}
		Schedule(Finish, static_cast<s32>(h.finish_due - cpuRegs.cycle));
		return true;
	}

	void CancelFinish()
	{
		Release(Finish);
		s.finish_path = 3;
		cpuClearInt(DMAC_GIF_UNIT);
	}

	bool OnHeldChannelWrite(u32 channel, bool start)
	{
		const Signal sig = channel == DMAC_VIF1 ? D1 : D2;
		if (!s.holds[sig].Open())
			return false;
		Release(sig);
		s.bypass[sig] = start;
		return start;
	}

	void OnHeldRegRead(u32 mem)
	{
		ReadHeld(mem == D1_CHCR ? D1 : mem == D2_CHCR ? D2 : Finish);
	}

	bool GifStatRead(u32 stat, u32* value)
	{
		ReadHeld(s.holds[D2].Open() ? D2 : Finish);
		const auto [age, oldest] = GraphicsBacklog();
		const auto busy = [] { return Behind(s.newest_need); };
		if (!oldest || !busy() || age >= 2 + MAX_HOLD_FIELDS)
			return false;
		WaitWhile(busy, DueTicks());
		if (!busy())
			return false;
		if (VBlankBlocked())
		{
			WaitWhile(busy, GetCPUTicks() + s.frequency);
			return false;
		}
		*value = (stat & ~(7u << 9)) | (1u << 9) | (std::max(1u, oldest->path) << 10);
		if (!CHECK_OPHFLAGHACK)
			s.graphics_activity = RECENT_FIELDS;
		return true;
	}

	bool QueueStop(int queued_before)
	{
		const int limit = EmuConfig.GS.VsyncQueueSize;
		if (limit != 2 && limit != 3)
			return queued_before >= limit;

		// The guest can spend the same timeout polling a held completion as
		// it does polling GIF_STAT. Count queued vsyncs too, since the last
		// mark can retire before the worker processes those vsyncs.
		const u32 age = GraphicsBacklog().age;
		if (s.holds[D1].Open() || s.holds[D2].Open() || s.holds[Finish].Open() || (s.graphics_late && s.graphics_activity))
			return age > 8 || queued_before >= 8;
		return age > 3 || queued_before + 1 >= 4;
	}

	bool ChainSubmitEnabled()
	{
		return s_submit.load(std::memory_order_acquire);
	}

	void GSOnMark(u32 number)
	{
		GSPaceTransferEnd();
		s_passed.store(number);
		if (s_waiting.load())
			s_semaphore.Post();
	}

#ifdef PCSX2_RECOMPILER_TESTS
	void SeedD2DelayForTest(bool graphics, u32 outstanding)
	{
		s.newest = s.latch = outstanding;
		s_marks[outstanding % MARK_COUNT] = {GetCPUTicks(), s.field, 3};
		s.graphics_late = graphics;
		s.processor_late = !graphics;
	}

	void SeedHoldsForTest()
	{
		SeedD2DelayForTest(true, 1);
		for (Signal sig : {D1, D2, Finish})
		{
			s.holds[sig] = {Delay::Graphics, 1, 1, s.field, cpuRegs.cycle};
			Schedule(sig, POLL_CYCLES);
		}
		alignas(16) u8 packet[16] = {};
		packet[8] = GIF_A_D_REG_FINISH;
		Gif_HandlerAD(packet);
	}

	u32 PassedMarkForTest()
	{
		return s_passed.load();
	}

	u32 HeldSignalsForTest()
	{
		return s.holds[D1].Open() | (s.holds[D2].Open() << 1) | (s.holds[Finish].Open() << 2);
	}
#endif
} // namespace GSPace
