// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "Common.h"
#include "GSPace.h"
#include "EECycleRateSampler.h"
#include "Gif_Unit.h"
#include "MTVU.h"
#include "PerformanceMetrics.h"
#include "Placement/ThreadObserver.h"
#include "Placement/WaitPolicy.h"
#include "VMManager.h"
#include "Vif_Dma.h"
#include "Vif_Dynarec.h"
#include "VuWebLink.h"
#ifdef ENABLE_VU_WEB
#include "GS/GSVector.h"
#include "VuWeb.h"
#endif

#include "common/SpinTime.h"

#include <optional>
#include <thread>

VU_Thread vu1Thread;

// Rounds up a size in bytes for size in u32's
static __fi u32 size_u32(u32 x) { return (x + 3) >> 2; }

static_assert(offsetof(vifStruct, StructEnd) - offsetof(vifStruct, tag) == MTVU_UNPACK_VIF_BYTES);
static_assert(sizeof(VIFregistersMTVU) == MTVU_UNPACK_REGS_BYTES);
static_assert(MTVU_UNPACK_REGS == (MTVU_UNPACK_VIF_BYTES + 3) / 4);
static_assert(MTVU_UNPACK_SIZE == MTVU_UNPACK_REGS + MTVU_UNPACK_REGS_BYTES / 4);

// Calls the vif unpack functions from the MTVU thread
static void MTVU_Unpack(void* data, VIFregisters& vifRegs)
{
	u16 wl = vifRegs.cycle.wl > 0 ? vifRegs.cycle.wl : 256;
	bool isFill = vifRegs.cycle.cl < wl;
	if (CanUseVifDynarec())
		dVifUnpack<1>((u8*)data, isFill);
	else
		_nVifUnpack(1, (u8*)data, vifRegs.mode, isFill);
}

// Called on Saving/Loading states...
bool SaveStateBase::mtvuFreeze()
{
	if (!FreezeTag("MTVU"))
		return false;

	pxAssert(vu1Thread.IsDone());
	if (!IsSaving())
	{
		// The VU thread is idle here, so set its state directly instead of queueing it.
		// VU1's micro and data memory are separate entries of the save state
		// (vu1MicroMem.bin, vu1Memory.bin), read after this function straight into VU1.Micro
		// and VU1.Mem. Queued copies would hold the memory as it was BEFORE the load, and the
		// VU thread would write them back over the loaded data whenever it got to the ring.
		//
		// The registers were already restored (vuMicroFreeze), the microVU caches were
		// cleared before the load began (PreLoadPrep), and the VU thread sees all of it once
		// the next notify publishes the write position with release ordering.
		vu1Thread.Reset();
		vu1Thread.vif.MaskRow = vif1.MaskRow;
		vu1Thread.vif.MaskCol = vif1.MaskCol;
	}
	for (size_t i = 0; i < 4; ++i)
	{
		unsigned int v = vu1Thread.vuCycles[i].load();
		Freeze(v);
	}

	// The word holds the E bit when an end is pending that the EE has not taken in, as it did
	// when E-bit ends were flagged in it. An end is pending only while VPU_STAT's VU1 half is
	// set; with it clear the next look would have taken the end in with no effect.
	u32 gsInterrupts = vu1Thread.mtvuInterrupts.load();
	if (IsSaving() && (VU0.VI[REG_VPU_STAT].UL & 0xFF00) && vu1Thread.m_ato_ends.load() != vu1Thread.m_ends_seen)
		gsInterrupts |= VU_Thread::InterruptFlagVUEBit;
	Freeze(gsInterrupts);
	if (!IsSaving())
	{
		// A save waits for the VU1 thread, so VU1 is in no program in a state saved with the thread on: the program has
		// ended, or stands at a T stop that gsInterrupts holds. VU1 is busy for the EE until the event VU_MTVU_BUSY.
		// States of format 0x9A2C have no such event, and have VU1 busy in games that turn the T stop on.
		if (m_vu1_thread && !(cpuRegs.interrupt & (1 << VU_MTVU_BUSY)))
			VU0.VI[REG_VPU_STAT].UL &= ~0x0100;

		// Saved with the thread off, the state may be from inside a program, and an end or a T stop in gsInterrupts is an
		// older one's.
		if (!m_vu1_thread)
			gsInterrupts &= ~(VU_Thread::InterruptFlagVUEBit | VU_Thread::InterruptFlagVUTBit);
		if (gsInterrupts & VU_Thread::InterruptFlagVUEBit)
			vu1Thread.m_ends_seen = vu1Thread.m_ato_ends.load() - 1;
		vu1Thread.mtvuInterrupts.store(gsInterrupts & ~VU_Thread::InterruptFlagVUEBit);
	}
	u64 gsSignal = vu1Thread.gsSignal.load();
	Freeze(gsSignal);
	vu1Thread.gsSignal.store(gsSignal);
	u64 gsLabel = vu1Thread.gsLabel.load();
	Freeze(gsLabel);
	vu1Thread.gsLabel.store(gsLabel);

	Freeze(vu1Thread.vuCycleIdx);
	return IsOkay();
}

VU_Thread::VU_Thread()
{
	Reset();
}

VU_Thread::~VU_Thread()
{
	Close();
}

void VU_Thread::Open()
{
	if (IsOpen())
		return;

	Reset();
	semaEvent.Reset();
	m_shutdown_flag.store(false, std::memory_order_release);
	m_thread.SetStackSize(VMManager::EMU_THREAD_STACK_SIZE);
	m_thread.Start([this]() { ExecuteRingBuffer(); });
}

void VU_Thread::Close()
{
	if (!IsOpen())
		return;

	m_shutdown_flag.store(true, std::memory_order_release);
	semaEvent.NotifyOfWork();
	m_thread.Join();
}

void VU_Thread::Reset()
{
	vuCycleIdx = 0;
	kickAddr = -1;
	m_ato_write_pos = 0;
	m_write_pos = 0;
	m_cached_read_pos = 0;
	m_reserved_end = 0;
	m_notify_pending = false;
	m_ato_read_pos = 0;
	m_read_pos = 0;
	std::memset(&vif, 0, sizeof(vif));
	std::memset(&vifRegs, 0, sizeof(vifRegs));
	for (size_t i = 0; i < 4; ++i)
		vu1Thread.vuCycles[i] = 0;
	vu1Thread.mtvuInterrupts = 0;
	vu1Thread.gsSignal = 0;
	vu1Thread.gsLabel = 0; // the next LABEL is merged with what is here
	m_ato_ends = 0;
	m_ends_seen = 0;
}

void VU_Thread::ExecuteRingBuffer()
{
	Threading::SetNameOfCurrentThread("MTVU");
	ThreadObserver::ScopedThread observed(ThreadObserver::Role::VU1);

	for (;;)
	{
		if (Placement::WaitSpins(Placement::WaitGroup::VU1ForWork))
		{
			Placement::SpinIn group(Placement::WaitGroup::VU1ForWork);
			if (semaEvent.WaitForWorkWithSpin())
				Placement::NoteCaught(Placement::WaitGroup::VU1ForWork);
		}
		else
			Placement::NoteOversleep(Placement::WaitGroup::VU1ForWork, semaEvent.WaitForWork());
		if (m_shutdown_flag.load(std::memory_order_acquire))
			break;

#ifdef ENABLE_VU_WEB
		if (VuWeb::Connection() && RunRingOnWeb())
			continue;
#endif

		// The read position is published in batches, not per item: before a program runs (it can
		// wait on the GS thread), at the wrap, every 256 KB, and when the ring is drained.
		s32 committed = m_read_pos;
		while (m_read_pos != GetWritePos())
		{
			u32 tag = Read();
			switch (tag)
			{
				case MTVU_VU_EXECUTE:
				{
					CommitReadPos();
					committed = m_read_pos;
					VU1.cycle = 0;
					s32 addr = Read();
					vifRegs.top = Read();
					vifRegs.itop = Read();
					vuFBRST = Read();
					if (addr != -1)
						VU1.VI[REG_TPC].UL = addr & 0x7FF;
					CpuVU1->SetStartPC(VU1.VI[REG_TPC].UL << 3);
					CpuVU1->Execute(vu1RunCycles);
					// VU1.cycle started at 0 above: it is now this program's length.
					__atomic_store_n(&g_vu1_cycles_run, g_vu1_cycles_run + VU1.cycle, __ATOMIC_RELAXED);
					gifUnit.gifPath[GIF_PATH_1].FinishGSPacketMTVU();
					semaXGkick.Post(); // Tell MTGS a path1 packet is complete
					vuCycles[vuCycleIdx].store(VU1.cycle, std::memory_order_release);
					vuCycleIdx = (vuCycleIdx + 1) & 3;
					break;
				}
				case MTVU_VU_WRITE_MICRO:
				{
					u32 vu_micro_addr = Read();
					u32 size = Read();
					CpuVU1->Clear(vu_micro_addr, size);
					Read(&VU1.Micro[vu_micro_addr], size);
					break;
				}
				case MTVU_VU_WRITE_DATA:
				{
					u32 vu_data_addr = Read();
					u32 size = Read();
					Read(&VU1.Mem[vu_data_addr], size);
					break;
				}
				case MTVU_VIF_WRITE_COL:
					Read(&vif.MaskCol, sizeof(vif.MaskCol));
					break;
				case MTVU_VIF_WRITE_ROW:
					Read(&vif.MaskRow, sizeof(vif.MaskRow));
					break;
				case MTVU_VIF_WRITE_ROW_PAIR:
				{
					const u32 lane = Read() & 2;
					vif.MaskRow._u32[lane] = Read();
					vif.MaskRow._u32[lane + 1] = Read();
					break;
				}
				case MTVU_VIF_UNPACK:
				{
					u32 vif_copy_size = static_cast<u32>((uptr)&vif.StructEnd - (uptr)&vif.tag);
					Read(&vif.tag, vif_copy_size);
					ReadRegs(&vifRegs);
					u32 size = Read();
					MTVU_Unpack(&buffer[m_read_pos], vifRegs);
					m_read_pos += size_u32(size);
					break;
				}
				case MTVU_NULL_PACKET:
					m_read_pos = 0;
					CommitReadPos();
					committed = 0;
					break;
					jNO_DEFAULT;
			}

			if (m_read_pos - committed > static_cast<s32>(_256kb / sizeof(u32)))
			{
				CommitReadPos();
				committed = m_read_pos;
			}
		}
		CommitReadPos();
	}

	semaEvent.Kill();
}


#ifdef ENABLE_VU_WEB
static bool GetWebState(VuWebState* s, const VU_Thread& t)
{
	// Only a program that stopped before its end leaves anything in the pipes.
	if (VU1.ebit || VU1.branch || VU1.takedelaybranch || VU1.fmaccount || VU1.ialucount || VU1.fdiv.enable ||
		VU1.efu.enable || VU1.VIBackupCycles || VU1.xgkickenable)
		return false;
	std::memcpy(s->vf, VU1.VF, sizeof(s->vf));
	for (u32 i = 0; i < 24; i++)
		s->vi[i] = i < 16 ? VU1.VI[i].US[0] : VU1.VI[i].UL;
	std::memcpy(s->acc, &VU1.ACC, sizeof(s->acc));
	std::memcpy(s->row, &t.vif.MaskRow, sizeof(s->row));
	std::memcpy(s->col, &t.vif.MaskCol, sizeof(s->col));
	s->tpc = VU1.VI[REG_TPC].UL;
	s->kick = t.kickAddr;
	std::memcpy(s->mem, VU1.Mem, sizeof(s->mem));
	return true;
}

static void SetWebState(const VuWebState& s, VU_Thread& t)
{
	std::memcpy(VU1.VF, s.vf, sizeof(s.vf));
	for (u32 i = 0; i < 24; i++)
	{
		if (i < 16)
			VU1.VI[i].US[0] = static_cast<u16>(s.vi[i]);
		else
			VU1.VI[i].UL = s.vi[i];
	}
	VU1.statusflag = s.vi[REG_STATUS_FLAG];
	VU1.macflag = s.vi[REG_MAC_FLAG];
	VU1.clipflag = s.vi[REG_CLIP_FLAG];
	VU1.q.UL = s.vi[REG_Q];
	VU1.p.UL = s.vi[REG_P];
	std::memcpy(&VU1.ACC, s.acc, sizeof(s.acc));
	std::memcpy(&t.vif.MaskRow, s.row, sizeof(s.row));
	std::memcpy(&t.vif.MaskCol, s.col, sizeof(s.col));
	VU1.VI[REG_TPC].UL = s.tpc;
	t.kickAddr = s.kick;
	std::memcpy(VU1.Mem, s.mem, sizeof(s.mem));
}

// Where each byte of a quadword is among the bytes that were kept, and how many those are.
struct GifQuad
{
	alignas(16) u8 shuffle[16];
	u32 bytes;
};

static constexpr auto s_gif_quads = [] {
	std::array<GifQuad, 16> quads{};
	for (u32 i = 0; i < 16; i++)
		for (u32 b = 0; b < 16; b++)
			quads[i].shuffle[b] = (VU_WEB_GIF_BYTES[i] >> b & 1) ? quads[i].bytes++ : 0x80;
	return quads;
}();

// Writes the packet at p out in full. Returns its size, 0 if it isn't one. `to` holds 16 KB, and 16 bytes past end can
// be read.
static u32 UnpackGifPacket(u8* to, const u8*& p, const u8* end)
{
	const u8* const start = to;
	const u8* const full = to + 0x4000;
	for (;;)
	{
		if (end - p < 16 || full - to < 16)
			return 0;
		u32 tag[4];
		std::memcpy(tag, p, 16);
		std::memcpy(to, p, 16);
		p += 16;
		to += 16;
		const u32 loops = tag[0] & 0x7FFF, format = tag[1] >> 26 & 3, regs = ((tag[1] >> 28) - 1 & 15) + 1;
		const u32 bytes = (format == 0 ? regs * loops : format == 1 ? (regs * loops + 1) / 2 : loops) * 16;
		if (bytes > static_cast<u32>(full - to))
			return 0;
		if (format == 0)
		{
			const GifQuad* order[16];
			u32 kept = 0;
			for (u32 i = 0; i < regs; i++)
			{
				order[i] = &s_gif_quads[tag[2 + i / 8] >> (i % 8 * 4) & 15];
				kept += order[i]->bytes;
			}
			if (kept * loops > static_cast<size_t>(end - p))
				return 0;
			for (u32 loop = 0; loop < loops; loop++)
			{
				for (u32 i = 0; i < regs; i++, to += 16)
				{
					GSVector4i::store<true>(to, GSVector4i::load<false>(p).shuffle8(GSVector4i::load<true>(order[i]->shuffle)));
					p += order[i]->bytes;
				}
			}
		}
		else
		{
			if (bytes > static_cast<size_t>(end - p))
				return 0;
			std::memcpy(to, p, bytes);
			p += bytes;
			to += bytes;
		}
		if (tag[0] & 0x8000)
			return static_cast<u32>(to - start);
	}
}

bool VU_Thread::RunRingOnWeb()
{
	// The VU thread's own fast math and the web engine's differ in the last bits, so it is one or the other for a game.
	if (!EmuConfig.Speedhacks.vu1FastMath || CHECK_XGKICKHACK)
		return false;

	// What the web engine has. The EE writes VU1 itself only while the ring is empty, so it is enough to look then.
	static VuWebState s_web, s_now;
	static u8 s_micro[0x4000];
	alignas(16) static u8 s_packet[0x4000];
	static u32 s_connection = 0;

	// A few messages at a time, so that the web engine has the next one when it is done with one, and none of them small
	// while there is another. What a message holds leaves the ring when its answer is here: until then the VU thread can
	// still run it itself.
	static constexpr s32 kEnough = 128 * 1024;
	s32 ends[3];
	u32 waiting = 0;
	s32 sent = m_read_pos;
	const char* why = nullptr;
	bool hung = false;
	for (;;)
	{
		while (waiting < std::size(ends))
		{
			const s32 to = GetWritePos();
			if (to == sent)
				break;
			const s32 end = to < sent ? m_wrap_pos : to;
			if (waiting && to > sent && to - sent < kEnough)
				break;
			bool changed = false;
			if (waiting == 0)
			{
				if (!GetWebState(&s_now, *this))
					return false; // a program is half done
				changed = s_connection != VuWeb::Connection() || std::memcmp(&s_now, &s_web, sizeof(s_now)) != 0 ||
						  std::memcmp(s_micro, VU1.Micro, sizeof(s_micro)) != 0;
			}
			if (changed)
			{
				s_connection = VuWeb::Connection();
				s_web = s_now;
				std::memcpy(s_micro, VU1.Micro, sizeof(s_micro));
			}
			const u32 round = static_cast<u32>(EmuConfig.Cpu.VU1FPCR.GetRoundMode());
			VuWeb::Send(VU_WEB_FAST | (EmuConfig.Speedhacks.vuFlagHack ? 0 : VU_WEB_ALL_FLAGS) | round << VU_WEB_ROUND_SHIFT,
				changed ? &s_web : nullptr, s_micro, &buffer[sent], end - sent);
			sent = to < end ? 0 : end;
			ends[waiting++] = sent;
		}
		if (waiting == 0)
			break;

		std::span<const u8> answer;
		const VuWeb::Answer got = VuWeb::Receive(&answer, waiting < std::size(ends));
		if (got == VuWeb::Answer::NotYet)
			continue;
		if (got == VuWeb::Answer::Lost)
			return false; // it may come back
		if (got == VuWeb::Answer::Never)
		{
			why = "no answer";
			hung = true;
			break;
		}
		const u8* p = answer.data();
		VuWebReply reply;
		std::memcpy(&reply, p, sizeof(reply));
		p += sizeof(reply);
		const size_t rest = sizeof(s_web) + (reply.hasMicro ? sizeof(s_micro) : 0) + reply.programs * sizeof(VuWebProgram);
		if (reply.failed || answer.size() - sizeof(reply) < rest)
		{
			why = "a program needs the VU thread";
			break;
		}
		const u8* state = answer.data() + answer.size() - sizeof(s_web);
		if (reply.hasMicro)
		{
			state -= sizeof(s_micro);
			std::memcpy(s_micro, state + sizeof(s_web), sizeof(s_micro));
			std::memcpy(VU1.Micro, s_micro, sizeof(s_micro));
			CpuVU1->Clear(0, 0x4000);
		}
		const u8* const programs = state - reply.programs * sizeof(VuWebProgram);
		std::memcpy(&s_web, state, sizeof(s_web));
		SetWebState(s_web, *this);
		m_read_pos = ends[0];
		CommitReadPos();
		waiting--;
		std::copy_n(ends + 1, waiting, ends);

		for (u32 i = 0; i < reply.programs; i++)
		{
			VuWebProgram program;
			std::memcpy(&program, programs + i * sizeof(program), sizeof(program));
			// One packet at a time, as XGKICK sends them.
			const u8* const end = p + program.packetBytes;
			while (p < end)
			{
				const u32 size = UnpackGifPacket(s_packet, p, end);
				if (size == 0)
					break;
				gifUnit.TransferGSPacketData(GIF_TRANS_XGKICK, s_packet, size);
			}
			p = end;
			VU1.cycle = program.cycles;
			__atomic_store_n(&g_vu1_cycles_run, g_vu1_cycles_run + program.cycles, __ATOMIC_RELAXED);
			CountVU1End();
			gifUnit.gifPath[GIF_PATH_1].FinishGSPacketMTVU();
			semaXGkick.Post();
			vuCycles[vuCycleIdx].store(program.cycles, std::memory_order_release);
			vuCycleIdx = (vuCycleIdx + 1) & 3;
		}
	}
	if (!why)
		return true;
	VuWeb::Disconnect(why, hung);
	return false;
}
#endif

// Should only be called by ReserveSpace()
__ri void VU_Thread::WaitOnSize(s32 size, bool before_wrap)
{
	// Hit on every VIF1 push, and almost always answered by one of the two breaks below,
	// so the clock is not read until the first yield actually happens.
	u64 wait_begin = 0;
	u64 ring_begin = 0;
	std::optional<Threading::SpinTimer> spin;
	bool fresh = false;

	for (;;)
	{
		// Load the shared read position only when the last copy shows too little room. A copy
		// taken in an earlier lap can look like one in the current lap, so "the reader only moves
		// forward" is not enough. What keeps a stale copy safe: the writer reloads it before it
		// comes within size + 4096 words of it, and two lap ends differ by less than one reservation
		// (a lap ends when the next reservation does not fit), so with no reservation over 4096
		// words (asserted in ReserveSpace) the writer always reloads before it can carry the copy
		// into a new lap.
		s32 readPos = m_cached_read_pos;
		if (fresh)
			readPos = m_cached_read_pos = GetReadPos();
		// A reader still at 0 hasn't started this lap; once the writer wraps to 0 it would look caught up.
		if (readPos <= m_write_pos && (readPos != 0 || !before_wrap))
			break; // MTVU is reading in back of write_pos
		// FIXME greg: there is a bug somewhere in the queue pointer
		// management. It creates a deadlock/corruption in SotC intro (before
		// the first menu). I added a 4KB safety net which seem to avoid to
		// trigger the bug.
		// Note: a wait lock instead of a yield also helps to avoid the bug.
		if (readPos > m_write_pos + size + _4kb)
			break; // Enough free front space
		if (!fresh)
		{
			fresh = true;
			continue;
		}
		{          // Let MTVU run to free up buffer space
			if (ring_begin == 0)
				ring_begin = GetCPUTicks();
			if (wait_begin == 0)
				wait_begin = EECycleRateSampler::BeginWait();
			if (!spin)
				spin.emplace();
			KickStart();
			// Locking might trigger a full flush of the ring buffer. Yield
			// will be more aggressive, and only flush the minimal size.
			// A slow VU1 can keep the ring full for much of the frame. Past a short
			// spin, nap instead: a full ring holds far more work than one nap.
			spin->Yielding();
			const u64 now = GetCPUTicks();
			static const u64 spin_ticks = GetTickFrequency() * SPIN_TIME_NS / 1000000000ull;
			if (now - ring_begin < spin_ticks)
				std::this_thread::yield();
			else
				Threading::SleepUntil(now + GetTickFrequency() / 4000); // 250 us
		}
	}

	if (ring_begin != 0)
		PerformanceMetrics::g_ee_wait_ring_ticks.fetch_add(GetCPUTicks() - ring_begin, std::memory_order_relaxed);
	if (wait_begin != 0)
		EECycleRateSampler::EndVU1Wait(wait_begin);
	if (spin)
		Threading::AddSpinTime(spin->End());
}

// Makes sure theres enough room in the ring buffer to write a continuous 'size * sizeof(u32)'
// bytes. It reserves at least 1024 words, so the items that follow (an UNPACK record is about 17
// words and its data) find their room by one compare in Reserve, without a look at the VU thread's
// read position on each one. A reservation is never over 4096 words, for WaitOnSize's margin.
void VU_Thread::ReserveSpace(s32 size)
{
	pxAssert(m_write_pos < buffer_size);
	pxAssert(size <= _4kb); // WaitOnSize's cached read position needs items within its margin.
	pxAssert(size < buffer_size);
	pxAssert(size > 0);
	const s32 want = std::max(size, static_cast<s32>(_1kb));

	if (m_write_pos + want > (buffer_size - 1))
	{
		WaitOnSize(1, true); // Size of MTVU_NULL_PACKET
		Write(MTVU_NULL_PACKET);
		m_wrap_pos = m_write_pos;
		// Reset local write pointer/position
		m_write_pos = 0;
		CommitWritePos();
	}

	WaitOnSize(want);
	m_reserved_end = m_write_pos + want;
}

// Use this when reading read_pos from ee thread
__fi s32 VU_Thread::GetReadPos()
{
	return m_ato_read_pos.load(std::memory_order_acquire);
}

// Use this when reading write_pos from vu thread
__fi s32 VU_Thread::GetWritePos()
{
	return m_ato_write_pos.load(std::memory_order_acquire);
}

// Gets the effective write pointer after
__fi u32* VU_Thread::GetWritePtr()
{
	pxAssert(m_write_pos < buffer_size);
	return &buffer[m_write_pos];
}

__fi void VU_Thread::CommitWritePos()
{
	m_ato_write_pos.store(m_write_pos, std::memory_order_release);
}

__fi void VU_Thread::CommitReadPos()
{
	m_ato_read_pos.store(m_read_pos, std::memory_order_release);
}

__fi u32 VU_Thread::Read()
{
	u32 ret = buffer[m_read_pos];
	m_read_pos++;
	return ret;
}

__fi void VU_Thread::Read(void* dest, u32 size)
{
	memcpy(dest, &buffer[m_read_pos], size);
	m_read_pos += size_u32(size);
}

__fi void VU_Thread::ReadRegs(VIFregisters* dest)
{
	VIFregistersMTVU* src = (VIFregistersMTVU*)&buffer[m_read_pos];
	dest->cycle = src->cycle;
	dest->mode = src->mode;
	dest->num = src->num;
	dest->mask = src->mask;
	dest->itop = src->itop;
	dest->top = src->top;
	m_read_pos += size_u32(sizeof(VIFregistersMTVU));
}

__fi void VU_Thread::Write(u32 val)
{
	GetWritePtr()[0] = val;
	m_write_pos += 1;
}

__fi void VU_Thread::Write(const void* src, u32 size)
{
	memcpy(GetWritePtr(), src, size);
	m_write_pos += size_u32(size);
}

__fi void VU_Thread::WriteRegs(VIFregisters* src)
{
	VIFregistersMTVU* dest = (VIFregistersMTVU*)GetWritePtr();
	dest->cycle = src->cycle;
	dest->mode = src->mode;
	dest->num = src->num;
	dest->mask = src->mask;
	dest->top = src->top;
	dest->itop = src->itop;
	m_write_pos += size_u32(sizeof(VIFregistersMTVU));
}

// Returns Average number of vu Cycles from last 4 runs
// Used for vu cycle stealing hack
u32 VU_Thread::Get_vuCycles()
{
	return (vuCycles[0].load(std::memory_order_acquire) +
			vuCycles[1].load(std::memory_order_acquire) +
			vuCycles[2].load(std::memory_order_acquire) +
			vuCycles[3].load(std::memory_order_acquire)) >>
		   2;
}

void VU_Thread::Apply_MTVUChanges(u32 interrupts)
{
	if (interrupts & InterruptFlagSignal)
	{
		std::atomic_thread_fence(std::memory_order_acquire);
		const u64 signal = gsSignal.load(std::memory_order_relaxed);
		// If load of signal was moved after clearing the flag, the other thread could write a new value before we load without noticing the double signal
		// Prevent that with release semantics
		mtvuInterrupts.fetch_and(~InterruptFlagSignal, std::memory_order_release);
		GUNIT_WARN("SIGNAL firing");
		const u32 signalMsk = (u32)(signal >> 32);
		const u32 signalData = (u32)signal;
		if (CSRreg.SIGNAL)
		{
			GUNIT_WARN("Queue SIGNAL");
			gifUnit.gsSIGNAL.queued = true;
			//DevCon.Warning("Firing pending signal");
			gifUnit.gsSIGNAL.data[0] = signalData;
			gifUnit.gsSIGNAL.data[1] = signalMsk;
		}
		else
		{
			CSRreg.SIGNAL = true;
			GSSIGLBLID.SIGID = (GSSIGLBLID.SIGID & ~signalMsk) | (signalData & signalMsk);

			if (!GSIMR.SIGMSK)
				gsIrq();
		}
	}
	if (interrupts & InterruptFlagFinish)
	{
		mtvuInterrupts.fetch_and(~InterruptFlagFinish, std::memory_order_relaxed);
		GUNIT_WARN("Finish firing");
		gifUnit.gsFINISH.gsFINISHFired = false;
		gifUnit.gsFINISH.gsFINISHPending = true;

		if (!gifUnit.checkPaths(false, true, true, true))
		{
			if (GSPace::PacingOn())
				GSPace::NoteFinishPath(GIF_PATH_1);
			Gif_FinishIRQ();
		}
	}
	if (interrupts & InterruptFlagLabel)
	{
		mtvuInterrupts.fetch_and(~InterruptFlagLabel, std::memory_order_acquire);
		// If other thread updates gsLabel for a second interrupt, that's okay.  Worst case we think there's a label interrupt but gsLabel is 0
		// We do not want the exchange of gsLabel to move ahead of clearing the flag, or the other thread could add more work before we clear the flag, resulting in an update with the flag unset
		// acquire semantics should supply that guarantee
		const u64 label = gsLabel.exchange(0, std::memory_order_relaxed);
		GUNIT_WARN("LABEL firing");
		const u32 labelMsk = (u32)(label >> 32);
		const u32 labelData = (u32)label;
		GSSIGLBLID.LBLID = (GSSIGLBLID.LBLID & ~labelMsk) | (labelData & labelMsk);
	}
	if (interrupts & InterruptFlagVUTBit)
	{
		mtvuInterrupts.fetch_and(~InterruptFlagVUTBit, std::memory_order_relaxed);
		// Takes in every end counted so far, so that none of them clears the stop. One may be of a program that VIF1
		// started behind the stopped one. The stop still holds: the game's interrupt handler runs after the next event
		// test and reads it from VPU_STAT.
		ReadVU1Ends();
		VU0.VI[REG_VPU_STAT].UL &= ~0xFF00;
		VU0.VI[REG_VPU_STAT].UL |= 0x0400;
		//DevCon.Warning("T-Bit registered %x", VU0.VI[REG_VPU_STAT].UL);
		hwIntcIrq(7);
	}
}

void VU_Thread::ReadVU1Ends()
{
	const u32 ends = m_ato_ends.load(std::memory_order_acquire);
	if (ends == m_ends_seen)
		return;
	m_ends_seen = ends;
	if (INSTANT_VU1)
		VU0.VI[REG_VPU_STAT].UL &= ~0xFF00;
}

void VU_Thread::KickStart()
{
	// Data items publish the write position here, with the notify, not one by one.
	CommitWritePos();
	m_notify_pending = false;
	semaEvent.NotifyOfWork();
}

bool VU_Thread::IsDone()
{
	// Against the EE's own write position: items written but not yet published are not done.
	return GetReadPos() == m_write_pos;
}

void VU_Thread::WaitVU()
{
	MTVU_LOG("MTVU - WaitVU!");
	// WaitForEmpty takes an idle VU thread as an empty ring, so it must have been told about
	// everything written.
	FlushKick();
	const u64 wait_begin = EECycleRateSampler::BeginWait();
	const u64 begin = GetCPUTicks();
	semaEvent.WaitForEmpty();
	PerformanceMetrics::g_ee_wait_vu_ticks.fetch_add(GetCPUTicks() - begin, std::memory_order_relaxed);
	EECycleRateSampler::EndVU1Wait(wait_begin);
}

void VU_Thread::ExecuteVU(u32 vu_addr, u32 vif_top, u32 vif_itop, u32 fbrst)
{
	MTVU_LOG("MTVU - ExecuteVU!");
	Get_MTVUChanges(); // Clear any pending interrupts
	Reserve(5);
	Write(MTVU_VU_EXECUTE);
	Write(vu_addr);
	Write(vif_top);
	Write(vif_itop);
	Write(fbrst);
	// Published before the GS packet hand-off so a VU thread still reading the ring takes the
	// launch without leaving its loop; KickStart publishes the same position again and notifies.
	CommitWritePos();
	gifUnit.TransferGSPacketData(GIF_TRANS_MTVU, NULL, 0);
	KickStart();
	// The VU thread's cycle counts are read only when they are used: by the cycle skip, and with
	// Instant VU1 off, to schedule the end.
	u32 cycles = 0;
	if (EmuConfig.Speedhacks.EECycleSkip || !INSTANT_VU1) [[unlikely]]
	{
		cycles = std::max(Get_vuCycles(), 4u);
		const u32 skip_cycles = std::min(cycles, 3000u);
		cpuRegs.cycle += skip_cycles * EmuConfig.Speedhacks.EECycleSkip;
		VU0.cycle += skip_cycles * EmuConfig.Speedhacks.EECycleSkip;
	}
	Get_MTVUChanges();

	if (!INSTANT_VU1)
	{
		// Setting busy: take in the ends so far, as the look above would have with VPU_STAT set.
		ReadVU1Ends();
		VU0.VI[REG_VPU_STAT].UL |= 0x100;
		CPU_INT(VU_MTVU_BUSY, cycles);
	}
}

void VU_Thread::VifUnpack(vifStruct& _vif, VIFregisters& _vifRegs, const u8* data, u32 size)
{
	MTVU_LOG("MTVU - VifUnpack!");
	u32 vif_copy_size = (u32)((uptr)&_vif.StructEnd - (uptr)&_vif.tag);
	Reserve(1 + size_u32(vif_copy_size) + size_u32(sizeof(VIFregistersMTVU)) + 1 + size_u32(size));
	Write(MTVU_VIF_UNPACK);
	Write(&_vif.tag, vif_copy_size);
	WriteRegs(&_vifRegs);
	Write(size);
	Write(data, size);
	m_notify_pending = true;
}

void VU_Thread::VifUnpack(vifStruct& _vif, VIFregisters& _vifRegs, const u8* data, u32 size, u32 tail0, u32 tail1)
{
	MTVU_LOG("MTVU - VifUnpack!");
	u32 vif_copy_size = (u32)((uptr)&_vif.StructEnd - (uptr)&_vif.tag);
	Reserve(1 + size_u32(vif_copy_size) + size_u32(sizeof(VIFregistersMTVU)) + 1 + size_u32(size) + 2);
	Write(MTVU_VIF_UNPACK);
	Write(&_vif.tag, vif_copy_size);
	WriteRegs(&_vifRegs);
	Write(size + 8);
	Write(data, size);
	u32* const tail = GetWritePtr();
	tail[0] = tail0;
	tail[1] = tail1;
	m_write_pos += 2;
	m_notify_pending = true;
}

void VU_Thread::WriteMicroMem(u32 vu_micro_addr, const void* data, u32 size)
{
	MTVU_LOG("MTVU - WriteMicroMem!");
	Reserve(3 + size_u32(size));
	Write(MTVU_VU_WRITE_MICRO);
	Write(vu_micro_addr);
	Write(size);
	Write(data, size);
	m_notify_pending = true;
}

void VU_Thread::WriteDataMem(u32 vu_data_addr, const void* data, u32 size)
{
	MTVU_LOG("MTVU - WriteDataMem!");
	Reserve(3 + size_u32(size));
	Write(MTVU_VU_WRITE_DATA);
	Write(vu_data_addr);
	Write(size);
	Write(data, size);
	m_notify_pending = true;
}

void VU_Thread::WriteCol(vifStruct& _vif)
{
	MTVU_LOG("MTVU - WriteCol!");
	Reserve(1 + size_u32(sizeof(_vif.MaskCol)));
	Write(MTVU_VIF_WRITE_COL);
	Write(&_vif.MaskCol, sizeof(_vif.MaskCol));
	m_notify_pending = true;
}

void VU_Thread::WriteRow(vifStruct& _vif)
{
	MTVU_LOG("MTVU - WriteRow!");
	Reserve(1 + size_u32(sizeof(_vif.MaskRow)));
	Write(MTVU_VIF_WRITE_ROW);
	Write(&_vif.MaskRow, sizeof(_vif.MaskRow));
	m_notify_pending = true;
}

void VU_Thread::WriteRowPair(u32 lane, u32 w0, u32 w1)
{
	MTVU_LOG("MTVU - WriteRowPair!");
	Reserve(4);
	Write(MTVU_VIF_WRITE_ROW_PAIR);
	Write(lane);
	Write(w0);
	Write(w1);
	m_notify_pending = true;
}
