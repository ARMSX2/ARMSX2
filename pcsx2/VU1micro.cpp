// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// This module contains code shared by both the dynarec and interpreter versions
// of the VU0 micro.

#include "Common.h"
#include "DebugTools/PinePacket.h"
#include <cmath>
#include "Gif_Unit.h"
#include "VUmicro.h"
#include "MTVU.h"

#ifdef PCSX2_DEBUG
u32 vudump = 0;
#endif

// This is called by the COP2 as per the CTC instruction
void vu1ResetRegs()
{
	VU0.VI[REG_VPU_STAT].UL &= ~0xff00; // stop vu1
	VU0.VI[REG_FBRST].UL &= ~0xff00; // stop vu1
	vif1Regs.stat.VEW = false;
}

void vu1Finish(bool add_cycles) {
	if (THREAD_VU1) {
		//if (VU0.VI[REG_VPU_STAT].UL & 0x100) DevCon.Error("MTVU: VU0.VI[REG_VPU_STAT].UL & 0x100");
		if (INSTANT_VU1 || add_cycles)
		{
			vu1Thread.WaitVU();
		}
		vu1Thread.Get_MTVUChanges();
		return;
	}
	u64 vu1cycles = VU1.cycle;
	if(VU0.VI[REG_VPU_STAT].UL & 0x100) {
		VUM_LOG("vu1ExecMicro > Stalling until current microprogram finishes");
		CpuVU1->Execute(vu1RunCycles);
	}
	if (VU0.VI[REG_VPU_STAT].UL & 0x100) {
		DevCon.Warning("Force Stopping VU1, ran for too long");
		VU0.VI[REG_VPU_STAT].UL &= ~0x100;
	}
	if (add_cycles)
	{
		cpuRegs.cycle += VU1.cycle - vu1cycles;
	}
}

u64 g_vu1_programs = 0;
u64 g_vu1_cycles_run = 0;

namespace
{
	// Without the VU1 thread a program starts at the EE's cycle and VU1.cycle runs on from there: VU1.cycle at the start
	// of the last program, so its length is taken once it has finished, at the next start.
	u64 s_vu1_program_start = 0;
	// Longer than any program VU1 runs between two starts (a game's longest are well under a frame, 4.9 million cycles at
	// 60 Hz); a larger gap is a state load or a switch of the VU1 thread, not a program.
	constexpr u64 kMaxProgramCycles = 1u << 24;
} // namespace

// Kept out of vu1ExecMicro and never inlined: a branch there changes that function's control flow, and with it the
// profile-guided build's record for it.
__noinline void vu1CountProgramStart()
{
	if (THREAD_VU1)
		return;
	if (VU1.cycle >= s_vu1_program_start && VU1.cycle - s_vu1_program_start <= kMaxProgramCycles)
		__atomic_store_n(&g_vu1_cycles_run, g_vu1_cycles_run + (VU1.cycle - s_vu1_program_start), __ATOMIC_RELAXED);
	// vu1ExecMicro sets VU1.cycle to this.
	s_vu1_program_start = cpuRegs.cycle;
}

void vu1ExecMicro(u32 addr)
{
	__atomic_store_n(&g_vu1_programs, g_vu1_programs + 1, __ATOMIC_RELAXED);
	if (THREAD_VU1) {
		VU0.VI[REG_VPU_STAT].UL &= ~0xFF00;
		// Okay this is a little bit of a hack, but with good reason.
		// Most of the time with MTVU we want to pretend the VU has finished quickly as to gain the benefit from running another thread
		// however with T-Bit games when the T-Bit is enabled, it needs to wait in case a T-Bit happens, so we need to set "Busy"
		// We shouldn't do this all the time as it negates the extra thread and causes games like Ratchet & Clank to be no faster.
		// if (VU0.VI[REG_FBRST].UL & 0x800)
		// {
		//	VU0.VI[REG_VPU_STAT].UL |= 0x0100;
		// }
		// Update 25/06/2022: Disabled this for now, let games YOLO it, if it breaks MTVU, disable MTVU (it doesn't work properly anyway) - Refraction
		vu1Thread.ExecuteVU(addr, vif1Regs.top, vif1Regs.itop, VU0.VI[REG_FBRST].UL);
		return;
	}
	static int count = 0;
	vu1Finish(false);

	VUM_LOG("vu1ExecMicro %x (count=%d)", addr, count++);
	VU1.cycle = cpuRegs.cycle;
	VU0.VI[REG_VPU_STAT].UL &= ~0xFF00;
	VU0.VI[REG_VPU_STAT].UL |=  0x0100;
	if ((s32)addr != -1) VU1.VI[REG_TPC].UL = addr & 0x7FF;

	CpuVU1->SetStartPC(VU1.VI[REG_TPC].UL << 3);
	if (PinePacket::Active()) [[unlikely]]
		PinePacket::Launch(VU1.VI[REG_TPC].UL << 3);
	_vuExecMicroDebug(VU1);
	if(!INSTANT_VU1)
		CpuVU1->ExecuteBlock(1);
	else
		CpuVU1->Execute(vu1RunCycles);
}

// VU1 has run its program to the end or to a T stop, and is busy until the event VU_MTVU_BUSY only for the EE (Instant VU1
// off). Without the thread, busy means that the program has more to run, and nothing takes in what the thread has left.
void vu1EndThreadProgram()
{
	// An end that the EE has not seen came after a T stop that it has seen, and VU1 is not stopped any more. A T stop that
	// it has not seen is taken as the last program's.
	if (vu1Thread.m_ato_ends.load() != vu1Thread.m_ends_seen)
	{
		vu1Thread.ReadVU1Ends();
		VU0.VI[REG_VPU_STAT].UL &= ~0xFF00;
	}
	vu1Thread.Get_MTVUChanges();
	if (cpuRegs.interrupt & (1 << VU_MTVU_BUSY))
	{
		cpuClearInt(VU_MTVU_BUSY);
		// The program's own T stop has ended busy. A stop beside busy is older than the program, and goes with it.
		if (VU0.VI[REG_VPU_STAT].UL & 0x0100)
			MTVUInterrupt();
	}
}

void vu1StateLoaded()
{
	if (!THREAD_VU1)
	{
		vu1EndThreadProgram();
		return;
	}

	// A state saved without the thread can have data in path 1, and VU1 inside a program (see mtvuFreeze), which the
	// thread goes on with.
	gifUnit.MovePath1ToVu1Thread();
	if ((VU0.VI[REG_VPU_STAT].UL & 0x0100) && !(cpuRegs.interrupt & (1 << VU_MTVU_BUSY)))
		vu1ExecMicro(-1);
}

void MTVUInterrupt()
{
	VU0.VI[REG_VPU_STAT].UL &= ~0xFF00;
}
