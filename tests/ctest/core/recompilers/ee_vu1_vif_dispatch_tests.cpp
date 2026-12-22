// SPDX-FileCopyrightText: 2026 yaps2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// EE↔VU1 handoff via VIF1 MSCAL/MSCALF/MSCNT.
//
// VU1 microprogram dispatch goes through VIF1: the DMAC hands a packet to
// `VIF1transfer`, which calls the handler of each command word
// (`vifCode_MSCAL/MSCALF/MSCNT` in Vif_Codes.cpp), and `vu1ExecMicro` then
// kicks the microprogram on `CpuVU1`.
//
// These tests give VIF1transfer the command words themselves, through
// EeRecTestHarness::EnableVu1VifCapture():
//   - the EE program is a no-op (LoadProgram({NOP}));
//   - QueueVif1* builds the packet;
//   - SetGifPath1Busy / SetVu1Busy pre-stage what the commands wait for;
//   - Run() sends the packet twice — once with CpuVU1 = CpuMicroVU1 (JIT
//     VU1), once with CpuVU1 = CpuIntVU1 — and snapshots VU1 + VIF1 state
//     on each side, asserting the VU1 states agree.
//
// Path-1-busy is faked via gif_test_hooks::g_force_path1_busy, the same
// PCSX2_RECOMPILER_TESTS-gated stub the XGKICK suite uses.

#include "harness/EeRecTestHarness.h"
#include "harness/VuTestHarness.h"

#include "VU.h"
#include "VUmicro.h"
#include "Vif.h"

#include <gtest/gtest.h>

namespace recompiler_tests {

using namespace mips;
using namespace mips::ee;
using namespace vu;

namespace {

// VADD vf2, vf1, vf0 (xyzw) — the canonical "kick fired" assertion: vf2
// holds vf1 + vf0 = (vf1.x, vf1.y, vf1.z, vf1.w + 1) after one program run.
constexpr u32 kVaddVf2Vf1Vf0 = VADD_U(/*mask*/ mask::xyzw, /*fd*/ 2, /*fs*/ 1, /*ft*/ 0);

VuOp VaddPair() { return VuOp{VLitZero(), kVaddVf2Vf1Vf0}; }

} // namespace

// MSCAL with imm=0 kicks a VU1 microprogram starting at VU1.Micro byte 0.
// Verifies the dispatch path runs the program to E-bit termination on both
// the JIT and interp VU1 engines, and both arrive at the same vf2.
TEST(EeVu1Vif, Mscal_KickMicroProgramAtZero)
{
	EeRecTestHarness h;
	h.EnableVu1VifCapture();
	h.SeedVu1Microprogram(0, {VaddPair(), EBitNopPair(), NopPair()});
	h.SeedVu1Vf(1, 5.0f, 7.0f, 11.0f, 0.0f);
	h.LoadProgram({NOP});
	h.QueueVif1Mscal(0);
	h.Run();
	for (const bool jit : {true, false})
	{
		SCOPED_TRACE(jit ? "jit" : "interp");
		const auto& vif = h.Vif1After(jit);
		EXPECT_EQ(vif.vpu_stat & 0x100u, 0u) << "the program never ended";
		EXPECT_EQ(vif.words_left, 0u);
		EXPECT_FALSE(vif.dma_stalled);
	}
	h.ExpectVu1Vf(2, 5.0f, 7.0f, 11.0f, 1.0f); // vf0.w = 1.0 hardware constant
}

// The immediate of MSCAL and MSCALF is the program's address, in instruction
// pairs. The rest of the memory ends a program, so that one started at a wrong
// address does not run on to the right one.
TEST(EeVu1Vif, MscalAndMscalf_StartAtTheirAddress)
{
	EeRecTestHarness h;
	h.EnableVu1VifCapture();
	for (u32 pair = 0; pair < VU1_PROGSIZE / 8; pair += 2)
		h.SeedVu1Microprogram(pair * 8, {EBitNopPair(), NopPair()});
	// vfN.xyzw += vf0.w (=1) in each lane via VADDw.
	const auto count = [](u32 vf) { return VuOp{VLitZero(), VADDw_U(mask::xyzw, /*fd*/ vf, /*fs*/ vf, /*ft*/ 0)}; };
	h.SeedVu1Microprogram(0, {count(2)});
	h.SeedVu1Microprogram(0x010 * 8, {count(3)});
	h.SeedVu1Microprogram(0x7f0 * 8, {count(4)});
	for (const u32 vf : {2u, 3u, 4u})
		h.SeedVu1Vf(vf, 0.0f, 0.0f, 0.0f, 0.0f);
	h.LoadProgram({NOP});
	h.QueueVif1Mscal(0x010);
	h.QueueVif1Mscalf(0x7f0);
	h.Run();
	h.ExpectVu1Vf(2, 0.0f, 0.0f, 0.0f, 0.0f);
	h.ExpectVu1Vf(3, 1.0f, 1.0f, 1.0f, 1.0f);
	h.ExpectVu1Vf(4, 1.0f, 1.0f, 1.0f, 1.0f);
}

// MSCALF stalls if GIF path 1 is busy: vifCode_MSCALF sets vif1Regs.stat.VGW
// and DMA-stalls without dispatching the microprogram. VIF1 keeps the command
// to run it later. Both engines must agree on the stall and leave vf2
// untouched.
TEST(EeVu1Vif, Mscalf_StallsOnGifPath1Busy)
{
	EeRecTestHarness h;
	h.EnableVu1VifCapture();
	h.SeedVu1Microprogram(0, {VaddPair(), EBitNopPair(), NopPair()});
	h.SeedVu1Vf(1, 5.0f, 7.0f, 11.0f, 0.0f);
	h.SeedVu1Vf(2, 0.0f, 0.0f, 0.0f, 0.0f);
	h.LoadProgram({NOP});
	h.SetGifPath1Busy(true);
	h.QueueVif1Mscalf(0);
	h.Run();
	// Microprogram never ran — vf2 holds its seeded zero value.
	h.ExpectVu1Vf(2, 0.0f, 0.0f, 0.0f, 0.0f);
	for (const bool jit : {true, false})
	{
		SCOPED_TRACE(jit ? "jit" : "interp");
		const auto& vif = h.Vif1After(jit);
		EXPECT_NE(vif.stat & VIF1_STAT_VGW, 0u);
		EXPECT_EQ(vif.words_left, 1u) << "the MSCALF was taken";
		EXPECT_TRUE(vif.dma_stalled);
	}
}

// MSCNT (vu1ExecMicro with addr=-1) starts where the previous program ended.
// MSCAL(0) runs the program at pairs 0-2, which ends with TPC at pair 3; MSCNT
// then runs the program that starts there. Each program counts its runs in a
// register of its own.
TEST(EeVu1Vif, Mscnt_ReusesPreviousMicroprogramPC)
{
	EeRecTestHarness h;
	h.EnableVu1VifCapture();
	// vfN.xyzw += vf0.w (=1) in each lane via VADDw.
	const u32 count_vf2 = VADDw_U(mask::xyzw, /*fd*/ 2, /*fs*/ 2, /*ft*/ 0);
	const u32 count_vf3 = VADDw_U(mask::xyzw, /*fd*/ 3, /*fs*/ 3, /*ft*/ 0);
	h.SeedVu1Microprogram(0, {
		VuOp{VLitZero(), count_vf2}, EBitNopPair(), NopPair(),
		VuOp{VLitZero(), count_vf3}, EBitNopPair(), NopPair()});
	h.SeedVu1Vf(2, 0.0f, 0.0f, 0.0f, 0.0f);
	h.SeedVu1Vf(3, 0.0f, 0.0f, 0.0f, 0.0f);
	h.LoadProgram({NOP});
	h.QueueVif1Mscal(0);
	h.QueueVif1Mscnt();
	h.Run();
	h.ExpectVu1Vf(2, 1.0f, 1.0f, 1.0f, 1.0f);
	h.ExpectVu1Vf(3, 1.0f, 1.0f, 1.0f, 1.0f);
}

// MSCAL waits while VU1 still runs a program: VIF1 sets stat.VEW, DMA-stalls
// and keeps the command. The new program does not start.
TEST(EeVu1Vif, VifWaitForVuFromInflightMicroprogram)
{
	EeRecTestHarness h;
	h.EnableVu1VifCapture();
	h.SeedVu1Microprogram(0, {VaddPair(), EBitNopPair(), NopPair()});
	h.SeedVu1Vf(1, 5.0f, 7.0f, 11.0f, 0.0f);
	h.SeedVu1Vf(2, 0.0f, 0.0f, 0.0f, 0.0f);
	h.LoadProgram({NOP});
	h.SetVu1Busy(true);
	h.QueueVif1Mscal(0);
	h.Run();
	// Microprogram never ran — vf2 unchanged.
	h.ExpectVu1Vf(2, 0.0f, 0.0f, 0.0f, 0.0f);
	for (const bool jit : {true, false})
	{
		SCOPED_TRACE(jit ? "jit" : "interp");
		const auto& vif = h.Vif1After(jit);
		EXPECT_NE(vif.stat & VIF1_STAT_VEW, 0u);
		EXPECT_EQ(vif.words_left, 1u) << "the MSCAL was taken";
		EXPECT_TRUE(vif.dma_stalled);
	}
}

// Double-buffered TOP: after BASE and OFFSET, stat.DBF is clear and tops is
// base. Each kick latches tops into top, then swaps tops between base+ofst and
// base:
//   kick #1 — top = base,      tops = base+ofst, DBF = 1
//   kick #2 — top = base+ofst, tops = base,      DBF = 0
TEST(EeVu1Vif, DoubleBufferedTopAdvancesOnEachKick)
{
	EeRecTestHarness h;
	h.EnableVu1VifCapture();
	h.SeedVu1Microprogram(0, {EBitNopPair(), NopPair()});
	h.LoadProgram({NOP});
	h.QueueVif1Doublebuffer(/*base*/ 0x10, /*ofst*/ 0x20);
	h.QueueVif1Mscal(0);
	h.QueueVif1Mscal(0);
	h.Run();
	for (const bool jit : {true, false})
	{
		SCOPED_TRACE(jit ? "jit" : "interp");
		const auto& vif = h.Vif1After(jit);
		EXPECT_EQ(vif.top, 0x30u);  // base+ofst (latched at kick #2)
		EXPECT_EQ(vif.tops, 0x10u); // base (DBF flipped back)
		EXPECT_EQ(vif.stat & VIF1_STAT_DBF, 0u);
	}
}

// Each kick latches ITOPS into ITOP, which the program reads with XITOP. An ITOP
// command after the kick is for the next program.
TEST(EeVu1Vif, ItopIsLatchedOnEachKick)
{
	EeRecTestHarness h;
	h.EnableVu1VifCapture();
	h.SeedVu1Microprogram(0, {VuOp{VXITOP_L(vi::vi1), VNOP_U()}, EBitNopPair(), NopPair()});
	h.SeedVu1Microprogram(0x010 * 8, {VuOp{VXITOP_L(vi::vi2), VNOP_U()}, EBitNopPair(), NopPair()});
	h.LoadProgram({NOP});
	h.QueueVif1Itop(0x123);
	h.QueueVif1Mscal(0);
	h.QueueVif1Itop(0x045);
	h.QueueVif1Mscal(0x010);
	h.QueueVif1Itop(0x067);
	h.Run();
	h.ExpectVu1Vi(1, 0x123);
	h.ExpectVu1Vi(2, 0x045);
	for (const bool jit : {true, false})
		EXPECT_EQ(h.Vif1After(jit).itop, 0x045u) << (jit ? "jit" : "interp");
}

} // namespace recompiler_tests
