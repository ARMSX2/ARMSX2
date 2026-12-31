// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "Common.h"
#include "GSPace.h"

#include "Gif_Unit.h"
#include "Vif_Dma.h"
#include "MTVU.h"
#include "R5900.h"
#include "common/ARCADE.h"

Gif_Unit gifUnit;

#ifdef PCSX2_RECOMPILER_TESTS
namespace gif_test_hooks
{
	std::vector<u8>* g_path1_sink = nullptr;
	bool g_force_path1_busy = false;
	void (*g_path1_tap)(const u8* data, u32 size) = nullptr;
	std::vector<GsPacket>* g_gs_packet_sink = nullptr;
}
#endif

// Returns true on stalling SIGNAL
bool Gif_HandlerAD(u8* pMem)
{
	u32 reg = pMem[8];
	u32* data = (u32*)pMem;
	if (reg >= GIF_A_D_REG_BITBLTBUF && reg <= GIF_A_D_REG_TRXREG)
	{
		vif1.transfer_registers[reg - GIF_A_D_REG_BITBLTBUF] = *(u64*)pMem;
	}
	else if (reg == GIF_A_D_REG_TRXDIR)
	{ // TRXDIR
		if ((pMem[0] & 3) == 1)
		{                // local -> host
			u8 bpp = 32; // Onimusha does TRXDIR without BLTDIVIDE first, assume 32bit
			switch (vif1.BITBLTBUF.SPSM & 7)
			{
				case 0:
					bpp = 32;
					break;
				case 1:
					bpp = 24;
					break;
				case 2:
					bpp = 16;
					break;
				case 3:
					bpp = 8;
					break;
				default: // 4 is 4 bit but this is forbidden
					Console.Error("Illegal format for GS upload: SPSM=0%02o", vif1.BITBLTBUF.SPSM);
					break;
			}
			// qwords, rounded down; any extra bits are lost
			// games must take care to ensure transfer rectangles are exact multiples of a qword
			vif1.GSLastDownloadSize = vif1.TRXREG.RRW * vif1.TRXREG.RRH * bpp >> 7;
		}
	}
	else if (reg == GIF_A_D_REG_SIGNAL)
	{ // SIGNAL
		if (CSRreg.SIGNAL)
		{ // Time to ignore all subsequent drawing operations.
			GUNIT_WARN(Color_Orange, "GIF Handler - Stalling SIGNAL");
			if (!gifUnit.gsSIGNAL.queued)
			{
				gifUnit.gsSIGNAL.queued = true;
				gifUnit.gsSIGNAL.data[0] = data[0];
				gifUnit.gsSIGNAL.data[1] = data[1];
				return true; // Stalling SIGNAL
			}
		}
		else
		{
			GUNIT_WARN("GIF Handler - SIGNAL");
			GSSIGLBLID.SIGID = (GSSIGLBLID.SIGID & ~data[1]) | (data[0] & data[1]);
			if (!GSIMR.SIGMSK)
				gsIrq();
			CSRreg.SIGNAL = true;
		}
	}
	else if (reg == GIF_A_D_REG_FINISH)
	{ // FINISH
		GUNIT_WARN("GIF Handler - FINISH");
		gifUnit.gsFINISH.gsFINISHFired = false;
		gifUnit.gsFINISH.gsFINISHPending = true;
	}
	else if (reg == GIF_A_D_REG_LABEL)
	{ // LABEL
		GUNIT_WARN("GIF Handler - LABEL");
		GSSIGLBLID.LBLID = (GSSIGLBLID.LBLID & ~data[1]) | (data[0] & data[1]);
	}
	else if (reg >= 0x63 && reg != 0x7f)
	{
		//DevCon.Warning("GIF Handler - Write to unknown register! [reg=%x]", reg);
	}
	return false;
}

void Gif_HandlerAD_MTVU(u8* pMem)
{
	// Note: Atomic communication is with MTVU.cpp Get_GSChanges
	const u8 reg = pMem[8] & 0x7f;
	const u32* data = (u32*)pMem;

	if (reg == GIF_A_D_REG_SIGNAL)
	{ // SIGNAL
		GUNIT_WARN("GIF Handler - SIGNAL");
		if (vu1Thread.mtvuInterrupts.load(std::memory_order_acquire) & VU_Thread::InterruptFlagSignal)
			Console.Error("GIF Handler MTVU - Double SIGNAL Not Handled");
		vu1Thread.gsSignal.store(((u64)data[1] << 32) | data[0], std::memory_order_relaxed);
		vu1Thread.mtvuInterrupts.fetch_or(VU_Thread::InterruptFlagSignal, std::memory_order_release);
	}
	else if (reg == GIF_A_D_REG_FINISH)
	{ // FINISH
		GUNIT_WARN("GIF Handler - FINISH");
		u32 old = vu1Thread.mtvuInterrupts.fetch_or(VU_Thread::InterruptFlagFinish, std::memory_order_relaxed);
		if (old & VU_Thread::InterruptFlagFinish)
			Console.Error("GIF Handler MTVU - Double FINISH Not Handled");
	}
	else if (reg == GIF_A_D_REG_LABEL)
	{ // LABEL
		GUNIT_WARN("GIF Handler - LABEL");
		// It's okay to coalesce label updates
		u32 labelData = data[0];
		u32 labelMsk = data[1];
		u64 existing = 0;
		u64 wanted = ((u64)labelMsk << 32) | labelData;
		while (!vu1Thread.gsLabel.compare_exchange_weak(existing, wanted, std::memory_order_relaxed))
		{
			u32 existingData = (u32)existing;
			u32 existingMsk = (u32)(existing >> 32);
			u32 wantedData = (existingData & ~labelMsk) | (labelData & labelMsk);
			u32 wantedMsk = existingMsk | labelMsk;
			wanted = ((u64)wantedMsk << 32) | wantedData;
		}
		vu1Thread.mtvuInterrupts.fetch_or(VU_Thread::InterruptFlagLabel, std::memory_order_release);
	}
	else if (reg >= 0x63 && reg != 0x7f)
	{
		DevCon.Warning("GIF Handler Debug - Write to unknown register! [reg=%x]", reg);
	}
}

// Returns true if pcsx2 needed to process the packet...
bool Gif_HandlerAD_Debug(u8* pMem)
{
	const u8 reg = pMem[8] & 0x7f;
	if (reg == 0x50)
	{
		Console.Error("GIF Handler Debug - BITBLTBUF");
		return 1;
	}
	else if (reg == 0x52)
	{
		Console.Error("GIF Handler Debug - TRXREG");
		return 1;
	}
	else if (reg == 0x53)
	{
		Console.Error("GIF Handler Debug - TRXDIR");
		return 1;
	}
	else if (reg == 0x60)
	{
		Console.Error("GIF Handler Debug - SIGNAL");
		return 1;
	}
	else if (reg == 0x61)
	{
		Console.Error("GIF Handler Debug - FINISH");
		return 1;
	}
	else if (reg == 0x62)
	{
		Console.Error("GIF Handler Debug - LABEL");
		return 1;
	}
	else if (reg >= 0x63 && reg != 0x7f)
	{
		DevCon.Warning("GIF Handler Debug - Write to unknown register! [reg=%x]", reg);
	}
	return 0;
}

void Gif_FinishIRQEvent()
{
	if (GSPace::PacingOn() && GSPace::FinishPoll())
		return;

	if (gifUnit.gsFINISH.gsFINISHPending)
	{
		CSRreg.FINISH = true;
		gifUnit.gsFINISH.gsFINISHPending = false;
	}
	if (CSRreg.FINISH && !GSIMR.FINISHMSK && !gifUnit.gsFINISH.gsFINISHFired)
	{
		gsIrq();
		gifUnit.gsFINISH.gsFINISHFired = true;
	}
}

// GS draw latency on an arcade board: how long after the GIF drains to assert CSR.FINISH.
static constexpr int GS_FINISH_DRAW_DELAY = 0x10000;

void Gif_FinishIRQ()
{
	if (!Arcade::IsActive())
	{
		if (GSPace::PacingOn() && GSPace::HoldFinish())
			return;
		Gif_FinishIRQEvent();
		return;
	}

	if (gifUnit.gsFINISH.gsFINISHPending)
	{
		if (!(cpuRegs.interrupt & (1 << DMAC_GIF_UNIT)))
			CPU_INT(DMAC_GIF_UNIT, GS_FINISH_DRAW_DELAY);
		return;
	}
	if (CSRreg.FINISH && !GSIMR.FINISHMSK && !gifUnit.gsFINISH.gsFINISHFired)
	{
		gsIrq();
		gifUnit.gsFINISH.gsFINISHFired = true;
	}
}

void Gif_Path::GatherPendingPackets()
{
	std::vector<u8> data;
	u32 packets = 0;
	for (GS_Packet packet; mtvu.gsPackQueue.pop(packet); packets++)
		data.insert(data.end(), &buffer[packet.offset], &buffer[packet.offset] + packet.size);
	const u32 queued = static_cast<u32>(data.size());

	// What the path holds that is not in the queue goes behind them.
	data.insert(data.end(), &buffer[gsPack.offset], &buffer[curSize]);
	std::memcpy(buffer, data.data(), data.size());
	curOffset = queued + (curOffset - gsPack.offset);
	curSize = static_cast<u32>(data.size());
	gsPack.offset = queued;
	readAmount = queued;

	// One entry for all the bytes, and empty ones so that there is still one for each program.
	GS_Packet packet;
	packet.size = queued;
	for (u32 i = 0; i < packets; i++)
	{
		mtvu.gsPackQueue.push(packet);
		packet.Reset();
	}
}

void Gif_Path::RestorePendingPackets(u32 queuedSize)
{
	// A state can count programs whose packets it does not hold: ones saved by versions that did not gather them lost
	// those that were behind the end of the buffer when it wrapped. Empty packets are sent for them.
	const u32 size = (queuedSize <= gsPack.offset) ? queuedSize : 0;
	GS_Packet packet;
	packet.offset = gsPack.offset - size;
	packet.size = size;
	for (u32 i = 0; i < mtvu.fakePackets; i++)
	{
		mtvu.gsPackQueue.push(packet);
		vu1Thread.semaXGkick.Post();
		packet.Reset();
	}
	// With nothing pending, nothing would ever take these off again.
	readAmount = mtvu.fakePackets ? size : 0;
}

void Gif_Path::DropPendingPackets()
{
	for (GS_Packet packet; mtvu.gsPackQueue.pop(packet);)
		vu1Thread.semaXGkick.TryWait();
}

void Gif_Unit::MovePath1ToVu1Thread()
{
	Gif_Path& path = gifPath[GIF_PATH_1];
	// The thread does not follow the parser's state, and Execute() drops the command for a program's packet unless the
	// path is idle.
	path.state = GIF_PATH_IDLE;

	// Whole packets that waited for the GIF become a program's output, to be sent ahead of the next one's.
	if (!VU1.xgkickenable && path.curSize != path.gsPack.offset)
	{
		path.ExecuteGSPacketMTVU();
		path.FinishGSPacketMTVU();
		path.mtvu.fakePackets++;
		vu1Thread.semaXGkick.Post();
		return;
	}

	// Part way through a kick the front stays in the path, and ExecuteGSPacketMTVU() takes it with the rest. Until
	// then, as when the path holds nothing, there is nothing to send, so it gives the GIF up.
	if (stat.APATH == 1 && !path.mtvu.fakePackets)
	{
		stat.APATH = 0;
		stat.OPH = 0;
	}
}

bool SaveStateBase::gifPathFreeze(u32 path)
{

	Gif_Path& gifPath = gifUnit.gifPath[path];
	// gifFreeze drained the GS thread, so only the packets of pending VU1 programs are unread.
	pxAssertMsg(!gifPath.readAmount || gifPath.GetPendingGSPackets(), "Gif Path readAmount should be 0!");
	pxAssertMsg(!gifPath.gsPack.readAmount, "GS Pack readAmount should be 0!");

	if (IsSaving())
	{
		if (gifPath.GetPendingGSPackets())
			gifPath.GatherPendingPackets();
		// A blank packet here would let the worker change readAmount while we
		// serialize the path.
		else if (!gifPath.isMTVU())
			gifPath.MovePacketToStart(gifPath.curOffset - gifPath.gsPack.size);
	}
	else
	{
		gifPath.DropPendingPackets(); // of the VM being replaced
	}
	u8* bufferPtr = gifPath.buffer; // Backup current buffer ptr
	// The struct copy below includes the buffer size and limit; keep this build's instead of the state's.
	const u32 buffSize = gifPath.buffSize;
	const u32 buffLimit = gifPath.buffLimit;
	if (IsSaving())
	{
		// Older builds copy these two out of the state over their own 9 MB buffer's, so record what they allocate.
		gifPath.buffSize = _1mb * 9;
		gifPath.buffLimit = _1mb * 9 - (_1mb + _1kb);
	}
	Freeze(gifPath.mtvu.fakePackets);
	FreezeMem(&gifPath, sizeof(gifPath) - sizeof(gifPath.mtvu));
	gifPath.buffSize = buffSize;
	gifPath.buffLimit = buffLimit;
	if (gifPath.curSize > buffSize)
	{
		Console.Error("GIF path %u: the state holds %u bytes, more than this build's %u-byte buffer", path + 1, gifPath.curSize, buffSize);
		gifPath.buffer = bufferPtr;
		gifPath.Reset();
		m_error = true;
		return false;
	}
	FreezeMem(bufferPtr, gifPath.curSize);
	gifPath.buffer = bufferPtr;
	if (!IsSaving())
	{
		const u32 queuedSize = gifPath.readAmount;
		gifPath.readAmount = 0;
		gifPath.gsPack.readAmount = 0;
		if (gifPath.mtvu.fakePackets >= MTGS::RingBufferSize / 2 || gifPath.gsPack.offset > gifPath.curSize)
		{
			Console.Error("GIF path %u: the state's pending packets are out of range", path + 1);
			gifPath.Reset();
			m_error = true;
			return false;
		}
		gifPath.RestorePendingPackets(queuedSize);
	}

	return IsOkay();
}

bool SaveStateBase::gifFreeze()
{
	pxAssert(vu1Thread.IsDone());
	MTGS::WaitGS();
	if (!FreezeTag("Gif Unit"))
		return false;

	Freeze(m_vu1_thread);
	Freeze(gifUnit.stat);
	Freeze(gifUnit.gsSIGNAL);
	Freeze(gifUnit.gsFINISH);
	Freeze(gifUnit.lastTranType);
	if (!gifPathFreeze(GIF_PATH_1) || !gifPathFreeze(GIF_PATH_2) || !gifPathFreeze(GIF_PATH_3))
		return false;
	// A state saved without the VU1 thread and loaded with it is put right by vu1StateLoaded(), once all of VU1 is loaded.
	return true;
}
