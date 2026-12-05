// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// A VU0 finish that runs without a sync first: the first COP2 macro op of a
// block (the finish-only sync) and VCALLMS while a program runs. On the
// console the EE is held to the program's end, or not at all once the end
// has passed, and Count never goes back (SCPH-30001, VNOP, VADD and VCALLMS
// after a VCALLMS, with the EE's work before the op shorter and longer than
// the program).
//
// VU0 is set up behind the EE with a few cycles of program left. Past the
// end: VU0 ends long before the EE's clock, and the op must not move Count.
// Before the end: VU0's program ends after the EE's clock, and the op holds
// the EE to it. Both engines, VU0 on the interpreter and on microVU.
//
// A scratchpad transfer into VU0 data memory started while VU0 runs does not
// hold the EE at all on the console: the CHCR write returns at once and the
// transfer ends while VU0's program goes on.

#include "harness/EeRecTestHarness.h"
#include "harness/MicroVu0Scope.h"

#include "Hardware.h"
#include "Memory.h"
#include "R5900.h"
#include "VU.h"

#include <cstring>

#include <gtest/gtest.h>

namespace recompiler_tests {

using namespace mips;
using namespace mips::ee;

namespace {

// VU0 busy at TPC 0 on `nop_pairs` NOP pairs and an E-bit, its clock `behind`
// cycles behind the EE's.
void ConstructBehindVu0(EeRecTestHarness& h, u32 nop_pairs, u32 behind)
{
	u32 off = 0;
	for (u32 i = 0; i < nop_pairs; i++, off += 8)
		h.SeedVu0Microprogram(off, {vu::NopPair()});
	h.SeedVu0Microprogram(off, {vu::EBitNopPair(), vu::NopPair()});
	// A second program at 0x200 for the VCALLMS case.
	h.SeedVu0Microprogram(0x200, {vu::EBitNopPair(), vu::NopPair()});
	h.SeedVu0Vi(REG_TPC, 0);
	h.SeedVu0Vi(REG_VPU_STAT, 1);
	vuRegs[0].flags = 0;
	vuRegs[0].cycle = cpuRegs.cycle - behind;
}

constexpr u32 r_t0 = 8, r_t1 = 9;

// Count read before and after `op`, the first COP2 op of the block: the
// difference on each engine. (The EE clock at the end of a run is no
// witness: the recompiler's leg runs on until its event check.)
struct Clocks
{
	s32 interp;
	s32 jit;
};

Clocks RunFinishFirst(u32 op, u32 nop_pairs, u32 behind)
{
	EeRecTestHarness h;
	h.EnableVu0Capture();
	h.EnableCop1();
	ConstructBehindVu0(h, nop_pairs, behind);
	h.LoadProgram({MFC0(r_t1, 9), op, MFC0(r_t0, 9)});
	// The two engines read Count one cycle apart at every MFC0 here; the
	// finish's effect is the difference of two reads, compared below.
	h.RequireEeDivergence("Count reads one cycle apart on the two engines");
	h.Run();
	EXPECT_EQ(h.GetVu0ViJit(REG_VPU_STAT) & 1, h.GetVu0ViInterp(REG_VPU_STAT) & 1);
	return {static_cast<s32>(static_cast<u32>(h.GetGpr64Interp(r_t0) - h.GetGpr64Interp(r_t1))),
		static_cast<s32>(static_cast<u32>(h.GetGpr64Jit(r_t0) - h.GetGpr64Jit(r_t1)))};
}

// Past the end: 4 NOP pairs, 400 cycles behind. Count goes on by the op's
// own few cycles.
void ExpectNoHold(u32 op)
{
	const Clocks c = RunFinishFirst(op, 4, 400);
	EXPECT_GE(c.interp, 0) << "interpreter: Count must not go back";
	EXPECT_GE(c.jit, 0) << "recompiler: Count must not go back";
	EXPECT_LT(c.interp, 16) << "interpreter: no hold once the program has ended";
	EXPECT_LT(c.jit, 16) << "recompiler: no hold once the program has ended";
	// The engines charge the op itself differently (the recompiler adds the
	// block's cycles up to it at the sync), so the two need not be equal here.
}

// Before the end: 60 NOP pairs, 10 cycles behind. The EE is held to the
// program's end, about 50 cycles on.
void ExpectHoldToTheEnd(u32 op)
{
	const Clocks c = RunFinishFirst(op, 60, 10);
	EXPECT_GT(c.interp, 40) << "interpreter: the op must wait for the program's end";
	EXPECT_GT(c.jit, 40) << "recompiler: the op must wait for the program's end";
	EXPECT_EQ(c.interp, c.jit) << "both engines must land on the same EE clock";
}

// A fromSPR transfer of 4 qwords from scratchpad 0x2000 into VU0 data memory
// at qword 0xF0, started by its CHCR write with VU0 set up as above: the EE
// clock across the write.
s64 SprToVu0ClockStep(u32 nop_pairs, u32 behind)
{
	EeRecTestHarness h;
	h.EnableVu0Capture();
	ConstructBehindVu0(h, nop_pairs, behind);
	CpuVU0->Clear(0, VU0_PROGSIZE); // microVU compiles the program seeded here, not one from an earlier call
	for (u32 i = 0; i < 16; i++)
		psSu32(0x2000 + i * 4) = 0x5A5A0000u | i;
	std::memset(vuRegs[0].Mem + 0xF00, 0, 64);
	psHu32(DMAC_CTRL) = 1; // DMAE
	psHu32(DMAC_ENABLER) = 0;
	psHu32(DMAC_RBOR) = 0;
	psHu32(DMAC_RBSR) = 0;
	psHu32(D8_CHCR) = 0;
	psHu32(D8_QWC) = 4;
	psHu32(D8_MADR) = 0x11004F00u;
	psHu32(D8_SADR) = 0x2000;
	const u64 before = cpuRegs.cycle;
	memWrite32(D8_CHCR, 0x100); // STR, normal mode, from scratchpad
	const s64 step = static_cast<s64>(cpuRegs.cycle - before);
	EXPECT_EQ(std::memcmp(vuRegs[0].Mem + 0xF00, &psSu32(0x2000), 64), 0) << "the transfer reaches VU0 data memory";
	// The transfer's end is an event; this test stops before it.
	cpuClearInt(DMAC_FROM_SPR);
	psHu32(D8_CHCR) = 0;
	return step;
}

void ExpectSprDoesNotHold()
{
	EXPECT_EQ(SprToVu0ClockStep(4, 400), 0) << "past the program's end: the EE clock stays";
	EXPECT_EQ(SprToVu0ClockStep(60, 10), 0) << "before the program's end: the EE is not held";
}

} // namespace

TEST(EeVu0FinishClock, SprTransferToVu0DoesNotHoldTheEe)
{
	ExpectSprDoesNotHold();
}

TEST(EeVu0FinishClock, SprTransferToVu0DoesNotHoldTheEeMicroVu0)
{
	ScopedMicroVu0 vu0;
	ExpectSprDoesNotHold();
}

TEST(EeVu0FinishClock, MacroOpPastTheEndDoesNotMoveTheClockBack)
{
	ExpectNoHold(VADD_C2(0xF, 3, 1, 2));
}

TEST(EeVu0FinishClock, MacroOpPastTheEndDoesNotMoveTheClockBackMicroVu0)
{
	ScopedMicroVu0 vu0;
	ExpectNoHold(VADD_C2(0xF, 3, 1, 2));
}

TEST(EeVu0FinishClock, VcallmsPastTheEndDoesNotMoveTheClockBack)
{
	ExpectNoHold(VCALLMS(0x200 / 8));
}

TEST(EeVu0FinishClock, VcallmsPastTheEndDoesNotMoveTheClockBackMicroVu0)
{
	ScopedMicroVu0 vu0;
	ExpectNoHold(VCALLMS(0x200 / 8));
}

TEST(EeVu0FinishClock, MacroOpBeforeTheEndHoldsTheEe)
{
	ExpectHoldToTheEnd(VADD_C2(0xF, 3, 1, 2));
}

TEST(EeVu0FinishClock, MacroOpBeforeTheEndHoldsTheEeMicroVu0)
{
	ScopedMicroVu0 vu0;
	ExpectHoldToTheEnd(VADD_C2(0xF, 3, 1, 2));
}

TEST(EeVu0FinishClock, VcallmsBeforeTheEndHoldsTheEe)
{
	ExpectHoldToTheEnd(VCALLMS(0x200 / 8));
}

TEST(EeVu0FinishClock, VcallmsBeforeTheEndHoldsTheEeMicroVu0)
{
	ScopedMicroVu0 vu0;
	ExpectHoldToTheEnd(VCALLMS(0x200 / 8));
}

} // namespace recompiler_tests
