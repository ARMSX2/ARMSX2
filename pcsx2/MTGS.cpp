// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "Counters.h"
#include "DebugTools/PinePacket.h"
#include "EECycleRateSampler.h"
#include "GS.h"
#include "GSPace.h"
#include "Gif_Unit.h"
#include "MTGS.h"
#include "MTVU.h"
#include "Host.h"
#include "IconsFontAwesome.h"
#include "PerformanceMetrics.h"
#include "Placement/ThreadObserver.h"
#include "Placement/WaitPolicy.h"
#include "VMManager.h"

#include "common/FPControl.h"
#include "common/HostSys.h"
#include "common/ScopedGuard.h"
#include "common/SpinTime.h"
#include "common/StringUtil.h"
#include "common/WrappedMemCopy.h"

#include <algorithm>
#include <list>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

// Uncomment this to enable profiling of the GS RingBufferCopy function.
//#define PCSX2_GSRING_SAMPLING_STATS

#if 0 //PCSX2_DEBUG
#define MTGS_LOG Console.WriteLn
#else
#define MTGS_LOG(...) \
	do                \
	{                 \
	} while (0)
#endif

namespace MTGS
{
	struct BufferedData
	{
		u128 m_Ring[RingBufferSize];
		u8 Regs[Ps2MemSize::GSregs];

		u128& operator[](uint idx)
		{
			pxAssert(idx < RingBufferSize);
			return m_Ring[idx];
		}
	};

	static void ThreadEntryPoint();
	static void MainLoop();

	static void GenericStall(uint size);

	static void PrepDataPacket(Command cmd, u32 size);
	static void PrepDataPacket(GIF_PATH pathidx, u32 size);
	static void SendDataPacket(u32 flags = 0);

	static void PushVsync(bool may_wait);
	static void SendSimplePacket(Command type, int data0, int data1, int data2);
	static void SendSimpleGSPacket(Command type, u32 offset, u32 size, GIF_PATH path);
	static void SendPointerPacket(Command type, u32 data0, void* data1);
	static void PushAsyncCall(AsyncCallType func);
	static void _FinishSimplePacket();
	static u8* GetDataPacketPtr();

	static void SetEvent();

	alignas(__cachelinesize) BufferedData RingBuffer;

	// note: when m_ReadPos == m_WritePos, the fifo is empty
	// Threading info: m_ReadPos is updated by the MTGS thread. m_WritePos is updated by the EE thread
	alignas(__cachelinesize) static std::atomic<unsigned int> s_ReadPos; // cur pos gs is reading from
	alignas(__cachelinesize) static std::atomic<unsigned int> s_WritePos; // cur pos ee thread is writing to

	// These vars maintain instance data for sending Data Packets.
	// Only one data packet can be constructed and uploaded at a time.
	static u32 s_packet_startpos; // size of the packet (data only, ie. not including the 16 byte command!)
	static u32 s_packet_size; // size of the packet (data only, ie. not including the 16 byte command!)
	static u32 s_packet_writepos; // index of the data location in the ringbuffer.

	static std::atomic<bool> s_SignalRingEnable;
	static std::atomic<int> s_SignalRingPosition;

	static std::atomic<int> s_QueuedFrameCount; // the packet that waits included
	// EE thread.
	static bool s_vsync_waits; // PostVsyncStart() left the packet to SendVsync()
	static bool s_vsync_may_wait; // what PostVsyncStart() was told for this field
	static bool s_swapped; // the game swapped buffers in this field
	static bool s_late_swap; // and its packet had gone
	static bool s_last_swap_late; // the same of the field before
	static bool s_vblank_open; // from PostVsyncStart() to VblankEnd(), for a packet that waits
	static bool s_vblank_end_due; // the packet went inside the vblank: VblankEnd() sends the registers
	static u32 s_provisional_count; // EE: numbers the packets that went inside the vblank, from 1
	static u32 s_provisional_field; // GS thread: the one that waits for its vblank end, or 0
	static std::atomic<bool> s_VsyncSignalListener;
	static bool s_vsync_unfinished; // GS thread: FinishVsync() is still to come

	static Threading::WorkSema s_sem_event;
	static Threading::UserspaceSemaphore s_sem_OnRingReset;
	static Threading::UserspaceSemaphore s_sem_Vsync;

	// Used to delay the sending of events.  Performance is better if the ringbuffer
	// has more than one command in it when the thread is kicked.
	static int s_CopyDataTally;

#ifdef RINGBUF_DEBUG_STACK
	static std::mutex s_lock_Stack;
	static std::list<uint> ringposStack;
#endif

	static Threading::Thread s_thread;
	static std::atomic_bool s_open_flag{false};
	static std::atomic_bool s_shutdown_flag{false};
	static std::atomic_bool s_run_idle_flag{false};
	static Threading::UserspaceSemaphore s_open_or_close_done;
} // namespace MTGS

// =====================================================================================================
//  MTGS Threaded Class Implementation
// =====================================================================================================

const Threading::ThreadHandle& MTGS::GetThreadHandle()
{
	return s_thread;
}

bool MTGS::IsOpen()
{
	return s_open_flag.load(std::memory_order_acquire);
}

void MTGS::StartThread()
{
	if (s_thread.Joinable())
		return;

	pxAssertRel(!s_open_flag.load(), "GS thread should not be opened when starting");
	s_sem_event.Reset();
	s_shutdown_flag.store(false, std::memory_order_release);
	s_thread.Start(&MTGS::ThreadEntryPoint);
}

void MTGS::ShutdownThread()
{
	if (!s_thread.Joinable())
		return;

	// just go straight to shutdown, don't wait-for-open again
	s_shutdown_flag.store(true, std::memory_order_release);
	if (IsOpen())
		WaitForClose();

	// make sure the thread actually exits
	s_sem_event.NotifyOfWork();
	s_thread.Join();
}

void MTGS::ThreadEntryPoint()
{
	Threading::SetNameOfCurrentThread("GS");
	ThreadObserver::ScopedThread observed(ThreadObserver::Role::GSFront);

	// GS can hit SMC write traps when executing InitAndReadFIFO
	// As racey as it sounds, it should be safe, since InitAndReadFIFO is requested and immediately waited for,
	// so the EE thread shouldn't be touching any of its codegen structures while it happens.
	PageFaultHandler::InstallSecondaryThread();

	// Explicitly set rounding mode to default (nearest, FTZ off).
	// Otherwise it appears to get inherited from the EE thread on Linux.
	FPControlRegister::SetCurrent(FPControlRegister::GetDefault());

	for (;;)
	{
		// wait until we're actually asked to initialize (and config has been loaded, etc)
		while (!s_open_flag.load(std::memory_order_acquire))
		{
			if (s_shutdown_flag.load(std::memory_order_acquire))
			{
				s_sem_event.Kill();
				return;
			}

			s_sem_event.WaitForWork();
		}

		// try initializing.. this could fail
		std::memcpy(RingBuffer.Regs, PS2MEM_GS, sizeof(PS2MEM_GS));
		const bool opened = GSopen(VMManager::GetEffectiveGSOptions(), EmuConfig.GS.Renderer, RingBuffer.Regs,
			VMManager::GetEffectiveVSyncMode(), VMManager::ShouldAllowPresentThrottle());
		s_open_flag.store(opened, std::memory_order_release);

		// notify emu thread that we finished opening (or failed)
		s_open_or_close_done.Post();

		// are we open?
		if (!opened)
		{
			// wait until we're asked to try again...
			continue;
		}

		// we're ready to go
		MainLoop();

		// when we come back here, it's because we closed (or shutdown)
		// that means the emu thread should be blocked, waiting for us to be done
		pxAssertRel(!s_open_flag.load(std::memory_order_relaxed), "Open flag is clear on close");
		GSclose();
		s_open_or_close_done.Post();

		// we need to reset sem_event here, because MainLoop() kills it.
		s_sem_event.Reset();
	}
}

void MTGS::ResetGS(bool hardware_reset)
{
	// MTGS Reset process:
	//  * clear the ringbuffer.
	//  * Signal a reset.
	//  * clear the path and byRegs structs (used by GIFtagDummy)

	if (hardware_reset)
	{
		s_ReadPos = s_WritePos.load();
		s_QueuedFrameCount = 0;
		s_VsyncSignalListener = 0;
		s_vsync_waits = s_vsync_may_wait = false;
		s_swapped = s_late_swap = s_last_swap_late = false;
		s_vblank_open = s_vblank_end_due = false;
	}

	MTGS_LOG("MTGS: Sending Reset...");
	SendSimplePacket(Command::Reset, static_cast<int>(hardware_reset), 0, 0);

	if (hardware_reset)
		SetEvent();
}

#ifdef PCSX2_RECOMPILER_TESTS
u32 MTGS::WritePositionForTest()
{
	return s_WritePos.load(std::memory_order_relaxed);
}
#endif

int MTGS::GetCurrentVsyncQueueSize()
{
	return s_QueuedFrameCount.load(std::memory_order_acquire);
}

union PacketTagType
{
	struct
	{
		u32 command;
		u32 data[3];
	};
	struct
	{
		u32 _command;
		u32 _data[1];
		uptr pointer;
	};
};

struct RingCmdPacket_Vsync
{
	u8 regset1[0x0f0];
	u32 csr;
	u32 imr;
	GSRegSIGBLID siglblid;
};
static_assert(sizeof(RingCmdPacket_Vsync) == 16 * sizeof(u128));

static constexpr u32 VSYNC_REGISTERS_WRITTEN = 1;
static constexpr u32 VSYNC_MAY_WAIT = 2; // for its copy (GSFieldShow)
static constexpr u32 VSYNC_PROVISIONAL = 4; // sent inside the vblank: a VblankEnd command follows
static constexpr u32 DISPLAY_REGISTER_SLOTS = 0xf; // PMODE to BGCOLOR

// The display registers of a provisional packet's vblank end, for the GS thread to take as soon as the EE gets there: the
// VblankEnd command follows everything the game sent in the vblank, which can be most of a field of GS work. With them,
// the field's CSR and whether the handler wrote a display register after the packet. One slot for each of the last
// packets, more than the vsync queue lets the EE run ahead, so that a GS thread fields behind finds its own. Each is a
// sequence lock: the EE writes it while `field` is 0, then stores the number of the packet it belongs to.
struct VblankEndSlot
{
	std::atomic<u32> field{0};
	u32 csr = 0;
	bool written = false;
	alignas(16) u128 regs[DISPLAY_REGISTER_SLOTS];
};
static constexpr u32 VBLANK_END_SLOTS = 16;
static VblankEndSlot s_vblank_ends[VBLANK_END_SLOTS];

void MTGS::PushVsync(bool may_wait)
{
	// Optimization note: Typically regset1 isn't needed.  The regs in that area are typically
	// changed infrequently, usually during video mode changes.  However, on modern systems the
	// 256-byte copy is only a few dozen cycles -- executed 60 times a second -- so probably
	// not worth the effort or overhead of trying to selectively avoid it.

	uint packsize = sizeof(RingCmdPacket_Vsync) / 16;
	PrepDataPacket(Command::VSync, packsize);
	MemCopy_WrappedDest((u128*)PS2MEM_GS, RingBuffer.m_Ring, s_packet_writepos, RingBufferSize, DISPLAY_REGISTER_SLOTS);

	u32* remainder = (u32*)GetDataPacketPtr();
	remainder[0] = rcntGetNextFieldCSR(s_last_swap_late && !s_swapped);
	remainder[1] = GSIMR._u32;
	(GSRegSIGBLID&)remainder[2] = GSSIGLBLID;
	s_packet_writepos = (s_packet_writepos + 1) & RingBufferMask;

	// The final register slot can be the last slot of the ring. Keep
	// the flags in the tag so the tail never crosses the boundary.
	s_vblank_end_due = s_vblank_open;
	if (s_vblank_end_due)
	{
		s_provisional_count = std::max(s_provisional_count + 1, 1u); // 0 is no packet
		((PacketTagType&)RingBuffer[s_packet_startpos]).data[2] = s_provisional_count;
	}
	SendDataPacket((gsTakeRegistersWritten() ? VSYNC_REGISTERS_WRITTEN : 0) | (may_wait ? VSYNC_MAY_WAIT : 0) |
				   (s_vblank_end_due ? VSYNC_PROVISIONAL : 0));

	if (s_CopyDataTally != 0)
		SetEvent();
}

void MTGS::FinishVsync()
{
	if (!s_vsync_unfinished)
		return;

	s_vsync_unfinished = false;
	s_QueuedFrameCount.fetch_sub(1);
	if (s_VsyncSignalListener.exchange(false))
		s_sem_Vsync.Post();
}

void MTGS::SendVsync()
{
	if (s_vsync_waits) [[unlikely]]
	{
		s_vsync_waits = false;
		PushVsync(true);
	}
}

void MTGS::NoteDisplaySwap()
{
	if (!s_vsync_may_wait)
		return;

	s_swapped = true;
	if (!s_vsync_waits && !s_vblank_end_due && !std::exchange(s_late_swap, true) && IsOpen())
		SendSimplePacket(Command::LateSwap, 0, 0, 0);
}

void MTGS::VblankEnd()
{
	s_vblank_open = false;
	if (!std::exchange(s_vblank_end_due, false))
		return;

	// The writes are this field's, not the next one's.
	const bool written = gsTakeRegistersWritten();
	// A swap after the packet is this field's too, and decides its FIELD as one before the packet would have.
	const u32 csr = rcntGetNextFieldCSR(s_last_swap_late && !s_swapped);

	VblankEndSlot& slot = s_vblank_ends[s_provisional_count % VBLANK_END_SLOTS];
	slot.field.store(0, std::memory_order_relaxed);
	std::atomic_thread_fence(std::memory_order_release);
	std::memcpy(slot.regs, PS2MEM_GS, sizeof(slot.regs));
	slot.csr = csr;
	slot.written = written;
	slot.field.store(s_provisional_count, std::memory_order_release);

	PrepDataPacket(Command::VblankEnd, DISPLAY_REGISTER_SLOTS);
	MemCopy_WrappedDest((u128*)PS2MEM_GS, RingBuffer.m_Ring, s_packet_writepos, RingBufferSize, DISPLAY_REGISTER_SLOTS);
	((PacketTagType&)RingBuffer[s_packet_startpos]).data[2] = csr;
	SendDataPacket(written ? VSYNC_REGISTERS_WRITTEN : 0);
	SetEvent();
}

void MTGS::PollVblankEnd()
{
	const u32 field = s_provisional_field;
	if (!field)
		return;
	const VblankEndSlot& slot = s_vblank_ends[field % VBLANK_END_SLOTS];
	if (slot.field.load(std::memory_order_acquire) != field)
		return;

	alignas(16) u128 regs[DISPLAY_REGISTER_SLOTS];
	std::memcpy(regs, slot.regs, sizeof(regs));
	const u32 csr = slot.csr;
	const bool written = slot.written;
	std::atomic_thread_fence(std::memory_order_acquire);
	if (slot.field.load(std::memory_order_relaxed) != field)
		return; // written again meanwhile: the field's VblankEnd command brings them

	s_provisional_field = 0;
	std::memcpy(RingBuffer.Regs, regs, sizeof(regs));
	((u32&)RingBuffer.Regs[0x1000]) = csr;
	GSVblankEnd(written);
}

void MTGS::PostVsyncStart(bool wait_for_data)
{
	// The field has passed, whenever its packet goes.
	PerformanceMetrics::OnFieldPassed(GetCPUTicks());

	// The last vblank's end, if it did not come.
	VblankEnd();
	// The field before sent the GS nothing.
	SendVsync();

	s_last_swap_late = s_late_swap;
	s_swapped = s_late_swap = false;
	s_vsync_waits = s_vsync_may_wait = s_vblank_open = wait_for_data;

	// Count the field once, before an immediate packet can reach the worker.
	const int queued = s_QueuedFrameCount.fetch_add(1);
	if (!wait_for_data)
		PushVsync(false);

	const int limit = EmuConfig.GS.VsyncQueueSize;
	const bool stop = GSPace::PacingOn() ? GSPace::QueueStop(queued) : queued >= limit;
	if (!stop)
		return;

	if (limit == 0)
	{
		// Wait for older packets without sending this field before its swap.
		WaitForRingEmpty();
		return;
	}

	// A worker that finished the packet before this store must see the
	// listener on its next empty-ring check.
	s_VsyncSignalListener.store(true, std::memory_order_release);
	SetEvent();

	// The EE thread blocks here for as long as the GS thread is behind. Only this path is timed:
	// the queue-has-room return above is the frame's normal path and reads only the tick counter, once.
	const u64 wait_begin = EECycleRateSampler::BeginWait();
	s_sem_Vsync.Wait();
	EECycleRateSampler::EndGSWait(wait_begin);
}

/// GS thread only: the last packet it served answered a GS-to-EE read, so it may spin for the next one.
static bool s_read_fifo_served = false;

namespace
{
	/// Whether spinning for the other side of a GS-to-EE read is paying, learnt from what it has
	/// been doing. A spin is bounded: WorkSema spins up to SPIN_TIME_NS (50 us) in WFE, which the
	/// architecture timer's event stream ends at most ~100 us later, and then sleeps. One that ran
	/// out (the answer was a long GPU wait, or both threads share a core so the other could not run)
	/// counts against spinning, an answer inside the window for it; while the count is negative the
	/// side sleeps at once and only every 32nd wait spins, to notice when spinning pays again.
	class ReadSpinLearner
	{
	public:
		bool ShouldSpin()
		{
			if (m_score >= 0)
				return true;
			if (++m_skipped < 32)
				return false;
			m_skipped = 0;
			return true;
		}

		void Record(u64 waited_ticks)
		{
			const u64 waited_ns = waited_ticks * 1000000000ull / GetTickFrequency();
			m_score = (waited_ns <= SPIN_TIME_NS) ? std::min(m_score + 1, 8) : std::max(m_score - 2, -8);
		}

	private:
		int m_score = 0;
		u32 m_skipped = 0;
	};

	ReadSpinLearner s_ee_read_spin; // EE thread
	ReadSpinLearner s_gs_read_spin; // GS thread
} // namespace

void MTGS::InitAndReadFIFO(u8* mem, u32 qwc)
{
	if (EmuConfig.GS.HWDownloadMode == GSHardwareDownloadMode::Asynchronous && GSIsHardwareRenderer())
	{
		// Hand back the CPU-side shadow of GS memory immediately; the ordered GS-thread command
		// below schedules the real GPU download, which refreshes that shadow a few frames later.
		// The EE thread never waits on the GS thread here.
		GSReadLocalMemoryUnsync(mem, qwc, vif1.BITBLTBUF._u64, vif1.TRXPOS._u64, vif1.TRXREG._u64);
		SendSimplePacket(Command::AsyncReadFIFO, static_cast<int>(qwc), 0, 0);
		SetEvent();
		return;
	}

	// NOTE: GSHardwareDownloadMode is no longer ordered (Asynchronous is appended after
	// Disabled), so this has to enumerate the modes explicitly. NoReadbacks is deliberately
	// NOT in this set — it falls through to the synchronizing path below.
	if ((EmuConfig.GS.HWDownloadMode == GSHardwareDownloadMode::Unsynchronized ||
			EmuConfig.GS.HWDownloadMode == GSHardwareDownloadMode::Disabled) &&
		GSIsHardwareRenderer())
	{
		if (EmuConfig.GS.HWDownloadMode == GSHardwareDownloadMode::Unsynchronized)
			GSReadLocalMemoryUnsync(mem, qwc, vif1.BITBLTBUF._u64, vif1.TRXPOS._u64, vif1.TRXREG._u64);
		else
			std::memset(mem, 0, qwc * 16);

		return;
	}

	SendPointerPacket(Command::InitAndReadFIFO, qwc, mem);

	// The answer usually comes back within tens of microseconds, and games that read GS memory read it
	// in bursts (SOCOM II probes 179 positions a frame, The Punisher 18): spin for it before sleeping,
	// as the GS thread does for the next packet after serving one (s_read_fifo_served). Sleeping on
	// both sides turned every read into two kernel wake-ups. Bounded and learnt (ReadSpinLearner).
	SetEvent();
	const u64 wait_begin = EECycleRateSampler::BeginWait();
	const bool spins = Placement::WaitSpins(Placement::WaitGroup::EEOnGS);
	if (spins && s_ee_read_spin.ShouldSpin())
	{
		Placement::SpinIn group(Placement::WaitGroup::EEOnGS);
		const u64 spin_begin = GetCPUTicks();
		bool caught = false;
		if (!s_sem_event.WaitForEmptyWithSpin(&caught))
			pxFailRel("MTGS Thread Died");
		s_ee_read_spin.Record(GetCPUTicks() - spin_begin);
		if (caught)
			Placement::NoteCaught(Placement::WaitGroup::EEOnGS);
	}
	else
	{
		// The learnt rule's own sleeps, in a spinning group, are not the group's sleep.
		u64 late = 0;
		if (!s_sem_event.WaitForEmpty(spins ? nullptr : &late))
			pxFailRel("MTGS Thread Died");
		Placement::NoteOversleep(Placement::WaitGroup::EEOnGS, late);
	}
	EECycleRateSampler::EndGSWait(wait_begin);
}

void MTGS::MainLoop()
{
	// Threading info: run in MTGS thread
	// m_ReadPos is only update by the MTGS thread so it is safe to load it with a relaxed atomic

	s_vsync_unfinished = false;

#ifdef RINGBUF_DEBUG_STACK
	PacketTagType prevCmd;
#endif

	while (true)
	{
		if (s_run_idle_flag.load(std::memory_order_acquire) && VMManager::GetState() != VMState::Running && GSHasDisplayWindow())
		{
			if (!s_sem_event.CheckForWork())
			{
				GSPresentCurrentFrame();
				GSThrottlePresentation();
			}
		}
		else
		{
			// After serving a GS-to-EE read the next request of a burst is usually tens of
			// microseconds away: spin for it before sleeping (see InitAndReadFIFO).
			if (s_read_fifo_served && Placement::WaitSpins(Placement::WaitGroup::GSForWork) && s_gs_read_spin.ShouldSpin())
			{
				s_read_fifo_served = false;
				Placement::SpinIn group(Placement::WaitGroup::GSForWork);
				const u64 spin_begin = GetCPUTicks();
				const bool caught = s_sem_event.WaitForWorkWithSpin();
				s_gs_read_spin.Record(GetCPUTicks() - spin_begin);
				if (caught)
					Placement::NoteCaught(Placement::WaitGroup::GSForWork);
			}
			else
			{
				// Only a wait the group's sleep took from the spin is the sleep's: one after a served read.
				const bool group_sleep = s_read_fifo_served && !Placement::WaitSpins(Placement::WaitGroup::GSForWork);
				s_read_fifo_served = false;
				const u64 late = s_sem_event.WaitForWork();
				if (group_sleep)
					Placement::NoteOversleep(Placement::WaitGroup::GSForWork, late);
			}
		}

		if (!s_open_flag.load(std::memory_order_acquire))
			break;

		// note: m_ReadPos is intentionally not volatile, because it should only
		// ever be modified by this thread.
		while (s_ReadPos.load(std::memory_order_relaxed) != s_WritePos.load(std::memory_order_acquire))
		{
			const unsigned int local_ReadPos = s_ReadPos.load(std::memory_order_relaxed);

			pxAssert(local_ReadPos < RingBufferSize);

			const PacketTagType& tag = (PacketTagType&)RingBuffer[local_ReadPos];
			u32 ringposinc = 1;

#ifdef RINGBUF_DEBUG_STACK
			// pop a ringpos off the stack.  It should match this one!

			s_lock_Stack.Lock();
			uptr stackpos = ringposStack.back();
			if (stackpos != local_ReadPos)
			{
				Console.Error("MTGS Ringbuffer Critical Failure ---> %x to %x (prevCmd: %x)\n", stackpos, local_ReadPos, prevCmd.command);
			}
			pxAssert(stackpos == local_ReadPos);
			prevCmd = tag;
			ringposStack.pop_back();
			s_lock_Stack.Release();
#endif

			switch (static_cast<Command>(tag.command))
			{
#if COPY_GS_PACKET_TO_MTGS == 1
				case Command::GIFPath1:
				{
					uint datapos = (local_ReadPos + 1) & RingBufferMask;
					const int qsize = tag.data[0];
					const u128* data = &RingBuffer[datapos];

					MTGS_LOG("(MTGS Packet Read) ringtype=P1, qwc=%u", qsize);

					uint endpos = datapos + qsize;
					if (endpos >= RingBufferSize)
					{
						uint firstcopylen = RingBufferSize - datapos;
						GSgifTransfer((u8*)data, firstcopylen);
						datapos = endpos & RingBufferMask;
						GSgifTransfer((u8*)RingBuffer.m_Ring, datapos);
					}
					else
					{
						GSgifTransfer((u8*)data, qsize);
					}

					ringposinc += qsize;
					GSPacketEnd();
				}
				break;

				case Command::GIFPath2:
				{
					uint datapos = (local_ReadPos + 1) & RingBufferMask;
					const int qsize = tag.data[0];
					const u128* data = &RingBuffer[datapos];

					MTGS_LOG("(MTGS Packet Read) ringtype=P2, qwc=%u", qsize);

					uint endpos = datapos + qsize;
					if (endpos >= RingBufferSize)
					{
						uint firstcopylen = RingBufferSize - datapos;
						GSgifTransfer2((u32*)data, firstcopylen);
						datapos = endpos & RingBufferMask;
						GSgifTransfer2((u32*)RingBuffer.m_Ring, datapos);
					}
					else
					{
						GSgifTransfer2((u32*)data, qsize);
					}

					ringposinc += qsize;
					GSPacketEnd();
				}
				break;

				case Command::GIFPath3:
				{
					uint datapos = (local_ReadPos + 1) & RingBufferMask;
					const int qsize = tag.data[0];
					const u128* data = &RingBuffer[datapos];

					MTGS_LOG("(MTGS Packet Read) ringtype=P3, qwc=%u", qsize);

					uint endpos = datapos + qsize;
					if (endpos >= RingBufferSize)
					{
						uint firstcopylen = RingBufferSize - datapos;
						GSgifTransfer3((u32*)data, firstcopylen);
						datapos = endpos & RingBufferMask;
						GSgifTransfer3((u32*)RingBuffer.m_Ring, datapos);
					}
					else
					{
						GSgifTransfer3((u32*)data, qsize);
					}

					ringposinc += qsize;
					GSPacketEnd();
				}
				break;
#endif
				case Command::GSPacket:
				{
					Gif_Path& path = gifUnit.gifPath[tag.data[2]];
					u32 offset = tag.data[0];
					u32 size = tag.data[1];
					if (offset != ~0u)
						GSgifTransfer((u8*)&path.buffer[offset], size / 16);
					path.readAmount.fetch_sub(size, std::memory_order_acq_rel);
					GSPacketEnd();
					break;
				}

				case Command::MTVUGSPacket:
				{
					MTVU_LOG("MTGS - Waiting on semaXGkick!");
					if (!vu1Thread.semaXGkick.TryWait())
					{
						// Wait for MTVU to complete vu1 program
						if (Placement::WaitSpins(Placement::WaitGroup::GSForWork))
						{
							Placement::SpinIn group(Placement::WaitGroup::GSForWork);
							if (vu1Thread.semaXGkick.WaitWithSpin())
								Placement::NoteCaught(Placement::WaitGroup::GSForWork);
						}
						else
							Placement::NoteOversleep(Placement::WaitGroup::GSForWork, vu1Thread.semaXGkick.Wait());
					}
					Gif_Path& path = gifUnit.gifPath[GIF_PATH_1];
					GS_Packet gsPack = path.GetGSPacketMTVU(); // Get vu1 program's xgkick packet(s)
					if (gsPack.size)
						GSgifTransfer((u8*)&path.buffer[gsPack.offset], gsPack.size / 16);
					const s32 read = gsPack.size + gsPack.readAmount;
					path.mtvu.roomWait.NotifyRead(path.readAmount.fetch_sub(read, std::memory_order_seq_cst) - read);
					path.PopGSPacketMTVU();
					GSPacketEnd();
					break;
				}

				default:
				{
					switch (static_cast<Command>(tag.command))
					{
						case Command::VSync:
						{
							const int qsize = tag.data[0];
							ringposinc += qsize;

							MTGS_LOG("(MTGS Packet Read) ringtype=Vsync, flags=%u", tag.data[1]);

							// The field before is shown with its own registers.
							GSFinishField();

							// Mail in the important GS registers.
							// This seemingly obtuse system is needed in order to handle cases where the vsync data wraps
							// around the edge of the ringbuffer.  If not for that I'd just use a struct. >_<

							uint datapos = (local_ReadPos + 1) & RingBufferMask;
							MemCopy_WrappedSrc(RingBuffer.m_Ring, datapos, RingBufferSize, (u128*)RingBuffer.Regs, 0xf);

							u32* remainder = (u32*)&RingBuffer[datapos];
							((u32&)RingBuffer.Regs[0x1000]) = remainder[0];
							((u32&)RingBuffer.Regs[0x1010]) = remainder[1];
							((GSRegSIGBLID&)RingBuffer.Regs[0x1080]) = (GSRegSIGBLID&)remainder[2];

							// CSR & 0x2000; is the pageflip id.
							s_vsync_unfinished = true;
							const bool provisional = (tag.data[1] & VSYNC_PROVISIONAL) != 0;
							s_provisional_field = provisional ? tag.data[2] : 0;
							if (GSvsync((((u32&)RingBuffer.Regs[0x1000]) & 0x2000) ? 0 : 1, (tag.data[1] & VSYNC_REGISTERS_WRITTEN) != 0,
									(tag.data[1] & VSYNC_MAY_WAIT) != 0, provisional))
							{
								FinishVsync();
							}
							if (PinePacket::Active()) [[unlikely]]
								PinePacket::Field();
							// The EE may be past the vblank already.
							PollVblankEnd();

							// Do not StateCheckInThread() here
							// Otherwise we could pause while there's still data in the queue
							// Which could make the MTVU thread wait forever for it to empty
						}
						break;

						case Command::PaceMark:
							GSPace::GSOnMark(tag.data[0]);
							break;

						case Command::AsyncCall:
							{
								AsyncCallType* const func = (AsyncCallType*)tag.pointer;
								(*func)();
								delete func;
							}
							break;

						case Command::Freeze:
						{
							MTGS::FreezeData* data = (MTGS::FreezeData*)tag.pointer;
							int mode = tag.data[0];
							data->retval = GSfreeze((FreezeAction)mode, (freezeData*)data->fdata);
						}
						break;

						case Command::Reset:
							MTGS_LOG("(MTGS Packet Read) ringtype=Reset");
							GSreset(tag.data[0] != 0);
							break;

						case Command::SoftReset:
						{
							int mask = tag.data[0];
							MTGS_LOG("(MTGS Packet Read) ringtype=SoftReset");
							GSgifSoftReset(mask);
						}
						break;

						case Command::VblankEnd:
						{
							s_provisional_field = 0;
							ringposinc += tag.data[0];
							uint datapos = (local_ReadPos + 1) & RingBufferMask;
							MemCopy_WrappedSrc(RingBuffer.m_Ring, datapos, RingBufferSize, (u128*)RingBuffer.Regs,
								DISPLAY_REGISTER_SLOTS);
							((u32&)RingBuffer.Regs[0x1000]) = tag.data[2];
							GSVblankEnd((tag.data[1] & VSYNC_REGISTERS_WRITTEN) != 0);
						}
						break;

						case Command::LateSwap:
							GSLateSwap();
							break;

						case Command::InitAndReadFIFO:
							MTGS_LOG("(MTGS Packet Read) ringtype=Fifo2, size=%d", tag.data[0]);
							GSInitAndReadFIFO((u8*)tag.pointer, tag.data[0]);
							s_read_fifo_served = true;
							break;

						case Command::AsyncReadFIFO:
						{
							// The EE thread already took its answer from the shadow; this only
							// exists to issue the GPU download that refreshes it. The result goes
							// into a scratch buffer (some GS formats write one quadword past the
							// requested transfer size, hence the +1).
							MTGS_LOG("(MTGS Packet Read) ringtype=AsyncFifo, size=%d", tag.data[0]);
							static thread_local std::vector<u8> async_fifo_buffer;
							async_fifo_buffer.resize((static_cast<size_t>(tag.data[0]) + 1) * 16);
							GSInitAndReadFIFO(async_fifo_buffer.data(), tag.data[0]);
						}
						break;

#ifdef PCSX2_DEVBUILD
						default:
							Console.Error("GSThreadProc, bad packet (%x) at m_ReadPos: %x, m_WritePos: %x", tag.command, local_ReadPos, s_WritePos.load());
							pxFail("Bad packet encountered in the MTGS Ringbuffer.");
							s_ReadPos.store(s_WritePos.load(std::memory_order_acquire), std::memory_order_release);
							continue;
#else
							// Optimized performance in non-Dev builds.
							jNO_DEFAULT;
#endif
					}
				}
			}

			uint newringpos = (s_ReadPos.load(std::memory_order_relaxed) + ringposinc) & RingBufferMask;

			if (IsDevBuild && EmuConfig.GS.SynchronousMTGS) [[unlikely]]
			{
				pxAssert(s_WritePos == newringpos);
			}

			s_ReadPos.store(newringpos, std::memory_order_release);

			if (s_SignalRingEnable.load(std::memory_order_acquire))
			{
				// The EEcore has requested a signal after some amount of processed data.
				if (s_SignalRingPosition.fetch_sub(ringposinc) <= 0)
				{
					// Make sure to post the signal after the m_ReadPos has been updated...
					s_SignalRingEnable.store(false, std::memory_order_release);
					s_sem_OnRingReset.Post();
					continue;
				}
			}
		}

		GSRingDrained();
		if (GSPace::ChainSubmitEnabled())
			GSPaceRingEmpty();

		// TODO: With the new race-free WorkSema do we still need these?

		// Safety valve in case standard signals fail for some reason -- this ensures the EEcore
		// won't sleep the eternity, even if SignalRingPosition didn't reach 0 for some reason.
		// Important: Need to unlock the MTGS busy signal PRIOR, so that EEcore SetEvent() calls
		// parallel to this handler aren't accidentally blocked.
		if (s_SignalRingEnable.exchange(false))
		{
			//Console.Warning( "(MTGS Thread) Dangling RingSignal on empty buffer!  signalpos=0x%06x", m_SignalRingPosition.exchange(0) ) );
			s_SignalRingPosition.store(0, std::memory_order_release);
			s_sem_OnRingReset.Post();
		}

		if (s_VsyncSignalListener.exchange(false))
			s_sem_Vsync.Post();

		//Console.Warning( "(MTGS Thread) Nothing to do!  ringpos=0x%06x", m_ReadPos );
	}

	// Unblock any threads in WaitGS in case MTGS gets cancelled while still processing work
	s_ReadPos.store(s_WritePos.load(std::memory_order_acquire), std::memory_order_relaxed);
	s_sem_event.Kill();
}

void MTGS::WaitForRingEmpty()
{
	SetEvent();

	// Sleeps until the ring drains, so it is timed.
	const u64 wait_begin = EECycleRateSampler::BeginWait();
	if (!s_sem_event.WaitForEmpty())
		pxFailRel("MTGS Thread Died");
	EECycleRateSampler::EndGSWait(wait_begin);
}

// Waits for the GS to empty out the entire ring buffer contents.
// If syncRegs, then writes pcsx2's gs regs to MTGS's internal copy
void MTGS::WaitGS(bool syncRegs)
{
	// Another thread's RunOnGSThread() call may not be in the ring yet, so this would not wait for it.
	pxAssertMsg(VMManager::Internal::IsOnCPUThread(), "MTGS::WaitGS() off the CPU thread");
	pxAssertMsg(IsOpen(), "MTGS Warning!  WaitGS issued on a closed thread.");
	if (!IsOpen()) [[unlikely]]
		return;

	SendVsync();
	WaitForRingEmpty();

	if (syncRegs)
	{
		// Completely synchronize GS and MTGS register states.
		memcpy(RingBuffer.Regs, PS2MEM_GS, sizeof(RingBuffer.Regs));
	}
}

void MTGS::SendPaceMark(u32 number)
{
	// The mark follows its GIF data. A hold wakes the worker, not each mark.
	SendSimplePacket(Command::PaceMark, static_cast<int>(number), 0, 0);
}

void MTGS::PaceWake()
{
	SetEvent();
}

void MTGS::NotifyOfVU1Work()
{
	// Not SetEvent(): s_CopyDataTally belongs to the EE thread.
	s_sem_event.NotifyOfWork();
}

// Sets the gsEvent flag and releases a timeslice.
// For use in loops that wait on the GS thread to do certain things.
void MTGS::SetEvent()
{
	s_sem_event.NotifyOfWork();
	s_CopyDataTally = 0;
}

u8* MTGS::GetDataPacketPtr()
{
	return (u8*)&RingBuffer[s_packet_writepos & RingBufferMask];
}

// Closes the data packet send command, and initiates the gs thread (if needed).
void MTGS::SendDataPacket(u32 flags)
{
	// make sure a previous copy block has been started somewhere.
	pxAssert(s_packet_size != 0);

	uint actualSize = ((s_packet_writepos - s_packet_startpos) & RingBufferMask) - 1;
	pxAssert(actualSize <= s_packet_size);
	pxAssert(s_packet_writepos < RingBufferSize);

	PacketTagType& tag = (PacketTagType&)RingBuffer[s_packet_startpos];
	tag.data[0] = actualSize;
	tag.data[1] = flags;

	s_WritePos.store(s_packet_writepos, std::memory_order_release);

	if (IsDevBuild && EmuConfig.GS.SynchronousMTGS) [[unlikely]]
	{
		WaitGS();
	}
	else
	{
		s_CopyDataTally += s_packet_size;
		if (s_CopyDataTally > 0x2000)
			SetEvent();
	}

	s_packet_size = 0;

	//m_PacketLocker.Release();
}

void MTGS::GenericStall(uint size)
{
	// Note on volatiles: m_WritePos is not modified by the GS thread, so there's no need
	// to use volatile reads here.  We do cache it though, since we know it never changes,
	// except for calls to RingbufferRestert() -- handled below.
	const uint writepos = s_WritePos.load(std::memory_order_relaxed);

	// Sanity checks! (within the confines of our ringbuffer please!)
	pxAssert(size < RingBufferSize);
	pxAssert(writepos < RingBufferSize);

	// generic gs wait/stall.
	// if the writepos is past the readpos then we're safe.
	// But if not then we need to make sure the readpos is outside the scope of
	// the block about to be written (writepos + size)

	uint readpos = s_ReadPos.load(std::memory_order_acquire);
	uint freeroom;

	if (writepos < readpos)
		freeroom = readpos - writepos;
	else
		freeroom = RingBufferSize - (writepos - readpos);

	if (freeroom <= size)
	{
		// Both branches below block the EE thread (one sleeps, one spins) and are timed; the fast
		// return above is not.
		const u64 wait_begin = EECycleRateSampler::BeginWait();

		// writepos will overlap readpos if we commit the data, so we need to wait until
		// readpos is out past the end of the future write pos, or until it wraps around
		// (in which case writepos will be >= readpos).

		// Ideally though we want to wait longer, because if we just toss in this packet
		// the next packet will likely stall up too.  So lets set a condition for the MTGS
		// thread to wake up the EE once there's a sizable chunk of the ringbuffer emptied.

		uint somedone = (RingBufferSize - freeroom) / 4;
		if (somedone < size + 1)
			somedone = size + 1;

		// FMV Optimization: FMVs typically send *very* little data to the GS, in some cases
		// every other frame is nothing more than a page swap.  Sleeping the EEcore is a
		// waste of time, and we get better results using a spinwait. Unless this wait's
		// group sleeps (Placement::WaitGroup::EEOnGS).

		if (somedone > 0x80 || !Placement::WaitSpins(Placement::WaitGroup::EEOnGS))
		{
			// A wait for a large stretch of ring sleeps whatever the group does: only a small one is the group's sleep.
			const bool group_sleep = somedone <= 0x80;
			pxAssertMsg(s_SignalRingEnable == 0, "MTGS Thread Synchronization Error");
			s_SignalRingPosition.store(somedone, std::memory_order_release);

			//Console.WriteLn( Color_Blue, "(EEcore Sleep) PrepDataPacker \tringpos=0x%06x, writepos=0x%06x, signalpos=0x%06x", readpos, writepos, m_SignalRingPosition );

			while (true)
			{
				s_SignalRingEnable.store(true, std::memory_order_release);
				SetEvent();
				const u64 late = s_sem_OnRingReset.Wait();
				if (group_sleep)
					Placement::NoteOversleep(Placement::WaitGroup::EEOnGS, late);
				readpos = s_ReadPos.load(std::memory_order_acquire);
				//Console.WriteLn( Color_Blue, "(EEcore Awake) Report!\tringpos=0x%06x", readpos );

				if (writepos < readpos)
					freeroom = readpos - writepos;
				else
					freeroom = RingBufferSize - (writepos - readpos);

				if (freeroom > size)
					break;
			}

			pxAssertMsg(s_SignalRingPosition <= 0, "MTGS Thread Synchronization Error");
		}
		else
		{
			//Console.WriteLn( Color_StrongGray, "(EEcore Spin) PrepDataPacket!" );
			SetEvent();
			Placement::SpinIn group(Placement::WaitGroup::EEOnGS);
			Threading::SpinTimer spin;
			while (true)
			{
				Threading::SpinWait();
				spin.Check();
				readpos = s_ReadPos.load(std::memory_order_acquire);

				if (writepos < readpos)
					freeroom = readpos - writepos;
				else
					freeroom = RingBufferSize - (writepos - readpos);

				if (freeroom > size)
					break;
			}
			Threading::AddSpinTime(spin.End());
			Placement::NoteCaught(Placement::WaitGroup::EEOnGS);
		}

		EECycleRateSampler::EndGSWait(wait_begin);
	}
}

void MTGS::PrepDataPacket(Command cmd, u32 size)
{
	s_packet_size = size;
	++size; // takes into account our RingCommand QWC.
	GenericStall(size);

	// Command qword: Low word is the command, and the high word is the packet
	// length in SIMDs (128 bits).
	const unsigned int local_WritePos = s_WritePos.load(std::memory_order_relaxed);

	PacketTagType& tag = (PacketTagType&)RingBuffer[local_WritePos];
	tag.command = static_cast<u32>(cmd);
	tag.data[0] = s_packet_size;
	s_packet_startpos = local_WritePos;
	s_packet_writepos = (local_WritePos + 1) & RingBufferMask;
}

// Returns the amount of giftag data processed (in simd128 values).
// Return value is used by VU1's XGKICK instruction to wrap the data
// around VU memory instead of having buffer overflow...
// Parameters:
//  size - size of the packet data, in smd128's
void MTGS::PrepDataPacket(GIF_PATH pathidx, u32 size)
{
	//m_PacketLocker.Acquire();

	SendVsync();
	PrepDataPacket(static_cast<Command>(pathidx), size);
}

__fi void MTGS::_FinishSimplePacket()
{
	uint future_writepos = (s_WritePos.load(std::memory_order_relaxed) + 1) & RingBufferMask;
	pxAssert(future_writepos != s_ReadPos.load(std::memory_order_acquire));
	s_WritePos.store(future_writepos, std::memory_order_release);

	if (IsDevBuild && EmuConfig.GS.SynchronousMTGS) [[unlikely]]
		WaitGS();
	else
		++s_CopyDataTally;
}

void MTGS::SendSimplePacket(Command type, int data0, int data1, int data2)
{
	//ScopedLock locker( m_PacketLocker );

	// A mark can refer to data from the previous field. It must not
	// snapshot the display before the game writes its swap registers.
	if (type != Command::PaceMark)
		SendVsync();
	GenericStall(1);
	PacketTagType& tag = (PacketTagType&)RingBuffer[s_WritePos.load(std::memory_order_relaxed)];

	tag.command = static_cast<u32>(type);
	tag.data[0] = data0;
	tag.data[1] = data1;
	tag.data[2] = data2;

	_FinishSimplePacket();
}

void MTGS::SendSimpleGSPacket(Command type, u32 offset, u32 size, GIF_PATH path)
{
	SendSimplePacket(type, (int)offset, (int)size, (int)path);

	if (!IsDevBuild || !EmuConfig.GS.SynchronousMTGS) [[likely]]
	{
		s_CopyDataTally += size / 16;
		if (s_CopyDataTally > 0x2000)
			SetEvent();
	}
}

void MTGS::SendPointerPacket(Command type, u32 data0, void* data1)
{
	//ScopedLock locker( m_PacketLocker );

	// A call is no part of the picture: one that is posted between the vblank and the game's swap, as each button press
	// posts one, must not send the packet without the swap.
	if (type != Command::AsyncCall)
		SendVsync();
	GenericStall(1);
	PacketTagType& tag = (PacketTagType&)RingBuffer[s_WritePos.load(std::memory_order_relaxed)];

	tag.command = static_cast<u32>(type);
	tag.data[0] = data0;
	tag.pointer = (uptr)data1;

	_FinishSimplePacket();
}

bool MTGS::WaitForOpen()
{
	if (IsOpen())
		return true;

	StartThread();

	// request open, and kick the thread.
	s_open_flag.store(true, std::memory_order_release);
	s_sem_event.NotifyOfWork();

	// wait for it to finish its stuff
	s_open_or_close_done.Wait();

	// did we succeed?
	const bool result = s_open_flag.load(std::memory_order_acquire);
	if (!result)
		Console.Error("GS failed to open.");

	return result;
}

void MTGS::WaitForClose()
{
	if (!IsOpen())
		return;

	// After the open flag clears, the worker can exit before it sees a
	// final packet. Drain first so the next open starts with no queued fields.
	WaitGS(false);

	// ask the thread to stop processing work, by clearing the open flag
	s_open_flag.store(false, std::memory_order_release);

	// and kick the thread if it's sleeping
	s_sem_event.NotifyOfWork();

	// and wait for it to finish up..
	s_open_or_close_done.Wait();
}

void MTGS::Freeze(FreezeAction mode, MTGS::FreezeData& data)
{
	pxAssertRel(IsOpen(), "GS thread is open");

	// synchronize regs before loading
	if (mode == FreezeAction::Load)
		WaitGS(true);

	SendPointerPacket(Command::Freeze, (int)mode, &data);
	WaitGS(false);
}

void MTGS::PushAsyncCall(AsyncCallType func)
{
	SendPointerPacket(Command::AsyncCall, 0, new AsyncCallType(std::move(func)));

	// wake the gs thread in case it's sleeping
	SetEvent();
}

void MTGS::RunOnGSThread(AsyncCallType func)
{
	// The ring has one producer. s_WritePos belongs to the CPU thread, and the send path is a relaxed load, a slot
	// write and a release store with no CAS. Two producers can claim the same slot and lose one of the packets, and if
	// that was the header of a data packet the GS thread reads the data as commands and calls a garbage pointer.
	//
	// So a call from any other thread, the GS thread too, goes to the CPU thread, which runs what it is handed at every
	// vsync and while the VM is paused or stopped. The task must push the call itself and not come back here: a host
	// that has no CPU thread at the moment runs the task in its caller, which would hand it over again without end.
	//
	// The data-packet path (PrepDataPacket/SendDataPacket/SendSimpleGSPacket) does not check its thread: it is reached
	// only from Gif_Unit, which is EE-thread code, and it runs for every GIF packet.
	if (!VMManager::Internal::IsOnCPUThread())
	{
		Host::RunOnCPUThread([func = std::move(func)]() mutable {
			if (IsOpen())
				PushAsyncCall(std::move(func));
		});
		return;
	}

	PushAsyncCall(std::move(func));
}

void MTGS::GameChanged()
{
	pxAssertRel(IsOpen(), "MTGS is running");
	// Read here on the CPU thread; the GS thread must not wait on the VM info lock.
	RunOnGSThread([serial = VMManager::GetDiscSerial(), crc = VMManager::GetDiscCRC()]() { GSGameChanged(serial, crc); });
}

void MTGS::ApplySettings()
{
	pxAssertRel(IsOpen(), "MTGS is running");

	RunOnGSThread([opts = VMManager::GetEffectiveGSOptions()]() {
		GSUpdateConfig(opts);
	});

	// We need to synchronize the thread when changing any settings when the download mode
	// reads local memory from the EE thread, because otherwise we might potentially read in
	// the middle of the GS renderer being reopened.
	if (IsHardwareDownloadEEThreadRead(EmuConfig.GS.HWDownloadMode))
		WaitForRingEmpty();
}

void MTGS::ResizeDisplayWindow(u32 width, u32 height, float scale)
{
	pxAssertRel(IsOpen(), "MTGS is running");
	RunOnGSThread([width, height, scale]() {
		GSResizeDisplayWindow(width, height, scale);

		// If we're paused, re-present the current frame at the new window size.
		if (VMManager::GetState() == VMState::Paused)
			GSPresentCurrentFrame();
	});
}

void MTGS::UpdateDisplayWindow()
{
	pxAssertRel(IsOpen(), "MTGS is running");
	RunOnGSThread([]() {
		GSUpdateDisplayWindow();

		// If we're paused, re-present the current frame at the new window size.
		if (VMManager::GetState() == VMState::Paused)
		{
			// Hackity hack, on some systems, presenting a single frame isn't enough to actually get it
			// displayed. Two seems to be good enough. Maybe something to do with direct scanout.
			GSPresentCurrentFrame();
			GSPresentCurrentFrame();
		}
	});
}

void MTGS::SetVSyncMode(GSVSyncMode mode, bool allow_present_throttle)
{
	pxAssertRel(IsOpen(), "MTGS is running");

	RunOnGSThread([mode, allow_present_throttle]() { GSSetVSyncMode(mode, allow_present_throttle); });
}

void MTGS::UpdateVSyncMode()
{
	SetVSyncMode(VMManager::GetEffectiveVSyncMode(), VMManager::ShouldAllowPresentThrottle());
}

void MTGS::SetSoftwareRendering(bool software, GSInterlaceMode interlace, bool display_message /* = true */)
{
	pxAssertRel(IsOpen(), "MTGS is running");

	if (display_message)
	{
		Host::AddIconOSDMessage("SwitchRenderer", ICON_FA_WAND_MAGIC_SPARKLES, software ?
			TRANSLATE_STR("GS", "Switching to Software Renderer...") : TRANSLATE_STR("GS", "Switching to Hardware Renderer..."),
			Host::OSD_QUICK_DURATION);
	}

	RunOnGSThread([software, interlace]() {
		GSSetSoftwareRendering(software, interlace);
	});

	// See note in ApplySettings() for reasoning here.
	if (IsHardwareDownloadEEThreadRead(EmuConfig.GS.HWDownloadMode))
		WaitGS(false);
}

void MTGS::ToggleSoftwareRendering()
{
	// reading from the GS thread.. but should be okay here
	SetSoftwareRendering(GSIsHardwareRenderer(), EmuConfig.GS.InterlaceMode);
}

bool MTGS::SaveMemorySnapshot(u32 window_width, u32 window_height, bool apply_aspect, bool crop_borders,
	u32* width, u32* height, std::vector<u32>* pixels)
{
	bool result = false;
	RunOnGSThread([window_width, window_height, apply_aspect, crop_borders, width, height, pixels, &result]() {
		result = GSSaveSnapshotToMemory(window_width, window_height, apply_aspect, crop_borders, width, height, pixels);
	});
	WaitGS(false);
	return result;
}

void MTGS::PresentCurrentFrame()
{
	if (s_run_idle_flag.load(std::memory_order_relaxed))
	{
		// If we're running idle, we're going to re-present anyway.
		return;
	}

	RunOnGSThread([]() {
		GSPresentCurrentFrame();
	});
}

void MTGS::SetRunIdle(bool enabled)
{
	// NOTE: Should only be called on the GS thread.
	s_run_idle_flag.store(enabled, std::memory_order_release);
}

// Used in MTVU mode... MTVU will later complete a real packet
void Gif_AddGSPacketMTVU(GS_Packet& gsPack, GIF_PATH path)
{
	if (GSPace::PacingOn())
		GSPace::OnDataCommand(static_cast<u32>(path));
	MTGS::SendSimpleGSPacket(MTGS::Command::MTVUGSPacket, 0, 0, path);
}

void Gif_AddCompletedGSPacket(GS_Packet& gsPack, GIF_PATH path)
{
	if (GSPace::PacingOn())
		GSPace::OnDataCommand(static_cast<u32>(path));
	//DevCon.WriteLn("Adding Completed Gif Packet [size=%x]", gsPack.size);
	if (COPY_GS_PACKET_TO_MTGS)
	{
		MTGS::PrepDataPacket(path, gsPack.size / 16);
		MemCopy_WrappedDest((u128*)&gifUnit.gifPath[path].buffer[gsPack.offset], MTGS::RingBuffer.m_Ring,
							MTGS::s_packet_writepos, MTGS::RingBufferSize, gsPack.size / 16);
		MTGS::SendDataPacket();
	}
	else
	{
		pxAssertMsg(!gsPack.readAmount, "Gif Unit - gsPack.readAmount only valid for MTVU path 1!");
		gifUnit.gifPath[path].readAmount.fetch_add(gsPack.size);
		MTGS::SendSimpleGSPacket(MTGS::Command::GSPacket, gsPack.offset, gsPack.size, path);
	}
}

void Gif_AddBlankGSPacket(u32 size, GIF_PATH path)
{
	if (GSPace::PacingOn())
		GSPace::OnDataCommand(static_cast<u32>(path));
	//DevCon.WriteLn("Adding Blank Gif Packet [size=%x]", size);
	gifUnit.gifPath[path].readAmount.fetch_add(size);
	MTGS::SendSimpleGSPacket(MTGS::Command::GSPacket, ~0u, size, path);
}

void Gif_MTGS_Wait()
{
	MTGS::WaitGS(false);
}
