// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once
#include "common/Threading.h"
#include "Vif.h"
#include "Vif_Dma.h"
#include "VUmicro.h"

#include <thread>

#define MTVU_LOG(...) do{} while(0)
//#define MTVU_LOG DevCon.WriteLn

// Notes:
// - This class should only be accessed from the EE thread...
// - buffer_size must be power of 2
// - ring-buffer has no complete pending packets when read_pos==write_pos
class VU_Thread final {
	static const s32 buffer_size = (_1mb * 16) / sizeof(s32);

	u32 buffer[buffer_size];
	// Note: keep atomic on separate cache line to avoid CPU conflict
	alignas(__cachelinesize) std::atomic<int> m_ato_read_pos; // Only modified by VU thread
	alignas(__cachelinesize) std::atomic<int> m_ato_write_pos;    // Only modified by EE thread
	alignas(__cachelinesize) int  m_read_pos; // temporary read pos (local to the VU thread)
	// The EE's own fields get a line apart from m_read_pos, which the VU thread moves on every item it reads.
	alignas(__cachelinesize) int  m_write_pos; // temporary write pos (local to the EE thread)
	int  m_cached_read_pos = 0; // EE thread: the VU thread's read position as last read
	int  m_reserved_end = 0; // EE thread: the ring is known free from m_write_pos up to here
	int  m_wrap_pos = 0; // the end of the last lap, set by the EE thread before it publishes a position in the next one
	// EE thread only: the ring holds items written since the VU thread was last notified.
	bool m_notify_pending = false;
	Threading::WorkSema semaEvent;
	std::atomic_bool m_shutdown_flag{false};

	Threading::Thread m_thread;

public:
	alignas(16)  vifStruct        vif;
	alignas(16)  VIFregisters     vifRegs;
	Threading::UserspaceSemaphore semaXGkick;

	// Written by the VU thread after every program. The EE reads them only when it acts on them,
	// so the line stays in the VU thread's cache.
	alignas(__cachelinesize) std::atomic<u32> m_ato_ends; // E-bit program ends, counted by the VU thread
	std::atomic<unsigned int> vuCycles[4]; // Used for VU cycle stealing hack
	u32 vuCycleIdx;  // Used for VU cycle stealing hack
	u32 vuFBRST;
	s32 kickAddr; // VU1 interpreter: the VI of an XGKICK whose packet has not left yet, or -1

	enum InterruptFlag {
		InterruptFlagFinish = 1 << 0,
		InterruptFlagSignal = 1 << 1,
		InterruptFlagLabel  = 1 << 2,
		InterruptFlagVUEBit = 1 << 3,
		InterruptFlagVUTBit = 1 << 4,
	};

	// GS SIGNAL, FINISH and LABEL, and the T-bit stop. The EE tests the word on every event test;
	// the VU thread writes it only when one of these happens. An E-bit end is not in it: see
	// m_ato_ends. InterruptFlagVUEBit is kept for the save state format.
	alignas(__cachelinesize) std::atomic<u32> mtvuInterrupts;
	std::atomic<u64> gsLabel; // Used for GS Label command
	std::atomic<u64> gsSignal; // Used for GS Signal command
	u32 m_ends_seen; // EE thread: m_ato_ends as of the EE's last look

	VU_Thread();
	~VU_Thread();

	__fi const Threading::ThreadHandle& GetThreadHandle() const { return m_thread; }

	/// Returns true if the VU thread has been started.
	__fi bool IsOpen() const { return m_thread.Joinable(); }

	/// Ensures the VU thread is started.
	void Open();

	/// Shuts down the VU thread if it is currently running.
	void Close();

	void Reset();

	// Get MTVU to start processing its packets if it isn't already
	void KickStart();

	// Publishes the write position and notifies the VU thread if anything was written since the
	// last notify. Data items (unpacks, micro and data memory writes, row and column writes) do
	// neither on their own; this, a program launch, a wait or a full ring does it for them.
	__fi void FlushKick()
	{
		if (m_notify_pending)
			KickStart();
	}

	// Used for assertions...
	bool IsDone();

	// Waits till MTVU is done processing
	void WaitVU();

	// Applies what the VU thread has flagged (GS signal/finish/label, VU1
	// E-bit and T-bit stops) on the EE thread. Called on every EE event test
	// and almost always finds nothing, so the flag test is inline and only
	// the handling is a call.
	//
	// An E-bit end changes nothing the guest sees unless VPU_STAT holds VU1
	// bits for it to clear: a T stop the EE applied, or busy with Instant VU1
	// off. Only then does the EE read the VU thread's count of ends. Ends it
	// does not read while VPU_STAT's VU1 half is clear are taken in whole at
	// each point that sets that half (ReadVU1Ends), as the EE's look at that
	// moment would have taken them.
	__fi void Get_MTVUChanges()
	{
		if (VU0.VI[REG_VPU_STAT].UL & 0xFF00) [[unlikely]]
			ReadVU1Ends();
		// Note: Atomic communication is with Gif_Unit.cpp Gif_HandlerAD_MTVU
		const u32 interrupts = mtvuInterrupts.load(std::memory_order_relaxed);
		if (interrupts)
			Apply_MTVUChanges(interrupts);
	}

	// VU thread: a VU1 program ended on the E bit.
	__fi void CountVU1End()
	{
		m_ato_ends.store(m_ato_ends.load(std::memory_order_relaxed) + 1, std::memory_order_release);
	}

	// EE thread: takes in every E-bit end the VU thread has counted. With Instant VU1 an end
	// clears VPU_STAT's VU1 half.
	void ReadVU1Ends();

	// The out-of-line half of Get_MTVUChanges: `interrupts` is the flag word
	// it just loaded.
	void Apply_MTVUChanges(u32 interrupts);

	void ExecuteVU(u32 vu_addr, u32 vif_top, u32 vif_itop, u32 fbrst);

	void VifUnpack(vifStruct& _vif, VIFregisters& _vifRegs, const u8* data, u32 size);
	// For V3 and filling writes, which read up to two stream words past the
	// data: the record carries the data and then those two words.
	void VifUnpack(vifStruct& _vif, VIFregisters& _vifRegs, const u8* data, u32 size, u32 tail0, u32 tail1);

	// Writes to VU's Micro Memory (size in bytes)
	void WriteMicroMem(u32 vu_micro_addr, const void* data, u32 size);

	// Writes to VU's Data Memory (size in bytes)
	void WriteDataMem(u32 vu_data_addr, const void* data, u32 size);

	void WriteCol(vifStruct& _vif);

	void WriteRow(vifStruct& _vif);
	// Row words `lane` and `lane + 1` (lane 0 or 2): a STROW pair that lands
	// before the rest of its data.
	void WriteRowPair(u32 lane, u32 w0, u32 w1);

private:
	void ExecuteRingBuffer();

	// Runs the ring in the web engine until it is empty. False: the VU thread goes on by itself from m_read_pos.
	// Only defined with ENABLE_VU_WEB.
	bool RunRingOnWeb();

	void WaitOnSize(s32 size, bool before_wrap = false);
	void ReserveSpace(s32 size);
	// Makes room for an item: free without a look at the read position while the last reservation lasts.
	__fi void Reserve(s32 size)
	{
		if (m_write_pos + size > m_reserved_end) [[unlikely]]
			ReserveSpace(size);
	}

	s32 GetReadPos();
	s32 GetWritePos();

	u32* GetWritePtr();

	void CommitWritePos();
	void CommitReadPos();

	u32 Read();
	void Read(void* dest, u32 size);
	void ReadRegs(VIFregisters* dest);

	void Write(u32 val);
	void Write(const void* src, u32 size);
	void WriteRegs(VIFregisters* src);

	u32 Get_vuCycles();
};

extern VU_Thread vu1Thread;
