// SPDX-FileCopyrightText: 2026 yaps2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// EE↔VU0 CFC2/CTC2 handoff DiffJitVsInterp suite.
//
// CFC2 ($t = VU0.VI[$d]) and CTC2 (VU0.VI[$d] = $t) are the EE-side
// gateway to VU0's integer/control register file. Both engines share the
// same VU0 register bank (vuRegs[0]) so the test contract is:
//   1. EE GPR target gets the correct VI value (CFC2).
//   2. VU0 VI target gets the correct EE value (CTC2).
//   3. Special-register paths (REG_R, REG_FBRST, REG_VPU_STAT, ...) hit
//      the correct fallback emitter — they're not plain MOVs.
//
// VU0 capture is enabled so any divergence in vuRegs[0].VI mid-program is
// flagged.

#include "harness/EeRecTestHarness.h"
#include "harness/MicroVu0Scope.h"

#include "VU.h"

#include <gtest/gtest.h>

namespace recompiler_tests {

using namespace mips;
using namespace mips::ee;

namespace {

constexpr u32 r_t0 = 8;
constexpr u32 r_t1 = 9;
constexpr u32 r_t2 = 10;

} // namespace

// =========================================================================
//  CFC2 — EE reads VU0.VI[fs]
// =========================================================================

TEST(EeVu0Cfc2, ReadsPlainViLow16BitsZeroExtended)
{
	EeRecTestHarness h;
	h.EnableVu0Capture();
	h.EnableCop1();
	// VI[1] is a plain 16-bit VI register; only low 16 bits are architectural.
	h.SeedVu0Vi(1, 0x1234);
	h.LoadProgram({CFC2(r_t0, 1)});
	h.Run();
	// CFC2 sign-extends per real hardware, but for low values the high half
	// is zero. Both engines should agree on the full 64-bit GPR.
	EXPECT_EQ(h.GetGpr64Jit(r_t0), h.GetGpr64Interp(r_t0));
	EXPECT_EQ(static_cast<u32>(h.GetGpr64Jit(r_t0)), 0x1234u);
}

TEST(EeVu0Cfc2, ReadsHighBit15SignExtendsTo32)
{
	EeRecTestHarness h;
	h.EnableVu0Capture();
	h.EnableCop1();
	h.SeedVu0Vi(1, 0x8000); // bit 15 set → sign-extends to 0xFFFF8000
	h.LoadProgram({CFC2(r_t0, 1)});
	h.Run();
	EXPECT_EQ(h.GetGpr64Jit(r_t0), h.GetGpr64Interp(r_t0));
}

TEST(EeVu0Cfc2, ReadsRegRClampsAndSignExtends)
{
	// REG_R is the random-number register (24-bit valid). CFC2 of REG_R is a
	// recCall fallback in the JIT — exercise the mask path.
	EeRecTestHarness h;
	h.EnableVu0Capture();
	h.EnableCop1();
	vuRegs[0].VI[REG_R].UL = 0x12345678u;
	h.LoadProgram({CFC2(r_t0, REG_R)});
	h.Run();
	EXPECT_EQ(h.GetGpr64Jit(r_t0), h.GetGpr64Interp(r_t0));
}

TEST(EeVu0Cfc2, ReadsRegStatusFlagFullWidth)
{
	EeRecTestHarness h;
	h.EnableVu0Capture();
	h.EnableCop1();
	vuRegs[0].VI[REG_STATUS_FLAG].UL = 0x00000A05u;
	h.LoadProgram({CFC2(r_t0, REG_STATUS_FLAG)});
	h.Run();
	EXPECT_EQ(h.GetGpr64Jit(r_t0), h.GetGpr64Interp(r_t0));
}

TEST(EeVu0Cfc2, ReadsRegMacFlagFullWidth)
{
	EeRecTestHarness h;
	h.EnableVu0Capture();
	h.EnableCop1();
	vuRegs[0].VI[REG_MAC_FLAG].UL = 0x0000ABCDu;
	h.LoadProgram({CFC2(r_t0, REG_MAC_FLAG)});
	h.Run();
	EXPECT_EQ(h.GetGpr64Jit(r_t0), h.GetGpr64Interp(r_t0));
}

TEST(EeVu0Cfc2, ReadsRegClipFlag24BitWidth)
{
	EeRecTestHarness h;
	h.EnableVu0Capture();
	h.EnableCop1();
	vuRegs[0].VI[REG_CLIP_FLAG].UL = 0x00ABCDEFu;
	h.LoadProgram({CFC2(r_t0, REG_CLIP_FLAG)});
	h.Run();
	EXPECT_EQ(h.GetGpr64Jit(r_t0), h.GetGpr64Interp(r_t0));
}

TEST(EeVu0Cfc2, ReadsRegFbrstAfterEeWrite)
{
	EeRecTestHarness h;
	h.EnableVu0Capture();
	h.EnableCop1();
	vuRegs[0].VI[REG_FBRST].UL = 0x0000000Cu; // D-stop + T-stop
	h.LoadProgram({CFC2(r_t0, REG_FBRST)});
	h.Run();
	EXPECT_EQ(h.GetGpr64Jit(r_t0), h.GetGpr64Interp(r_t0));
}

TEST(EeVu0Cfc2, ReadsRegTpcAsByteAddressDivBy8)
{
	EeRecTestHarness h;
	h.EnableVu0Capture();
	h.EnableCop1();
	vuRegs[0].VI[REG_TPC].UL = 0x40; // pair index 8
	h.LoadProgram({CFC2(r_t0, REG_TPC)});
	h.Run();
	EXPECT_EQ(h.GetGpr64Jit(r_t0), h.GetGpr64Interp(r_t0));
}

TEST(EeVu0Cfc2, ReadsViZeroIsZero)
{
	EeRecTestHarness h;
	h.EnableVu0Capture();
	h.EnableCop1();
	h.LoadProgram({CFC2(r_t0, 0)});
	h.Run();
	EXPECT_EQ(h.GetGpr64Jit(r_t0), 0u);
}

// =========================================================================
//  CTC2 — EE writes VU0.VI[fs]
// =========================================================================

TEST(EeVu0Ctc2, WritesPlainViLow16Bits)
{
	EeRecTestHarness h;
	h.EnableVu0Capture();
	h.EnableCop1();
	h.SetGpr64(r_t0, 0xDEADBEEFu);
	h.LoadProgram({CTC2(r_t0, 1)});
	h.Run();
	// VI[1] retains only low 16 bits.
	EXPECT_EQ(h.GetVu0ViJit(1), 0xBEEFu);
	EXPECT_EQ(h.GetVu0ViJit(1), h.GetVu0ViInterp(1));
}

// CTC2 to a plain integer VI (1-15) must store only the low 16 bits — those
// registers are physically 16-bit and the micro JIT reads/writes them 16-bit,
// so a 32-bit store leaves stale upper bits that a later CFC2 (.UL) reads back.
// CTC2(0xDEADBEEF -> VI1) then CFC2(VI1) must yield 0xBEEF, not 0xDEADBEEF.
//
// HARDWARE-CORRECT JIT-vs-interp divergence (adopted from upstream a7af3cd48):
// the shared interpreter CTC2 stores the full 32 bits, so its CFC2 reads back
// the sign-extended 0xDEADBEEF. The VU only has 16-bit integer VIs, so the JIT
// (and real PS2) are right; assert the JIT post-state directly via RunJitNoDiff.
TEST(EeVu0Ctc2, WritesPlainViTruncatesUpperBitsAcrossCfc2)
{
	EeRecTestHarness h;
	h.EnableVu0Capture();
	h.EnableCop1();
	h.SeedVu0Vi(1, 0);            // clear VI[1] upper bits (deterministic across tests)
	h.SetGpr64(r_t0, 0xDEADBEEFu);
	h.LoadProgram({
		CTC2(r_t0, 1), // VU0.VI[1] = 0xDEADBEEF -> must keep only 0xBEEF
		CFC2(r_t1, 1), // read VI[1].UL back (bit 31 clear -> zero-extended)
	});
	h.RunJitNoDiff();
	EXPECT_EQ(h.GetGpr64Jit(r_t1), 0xBEEFu);
}

TEST(EeVu0Ctc2, WritesRegStatusFlagMasksStickyFieldAndDenormalizesToMicroStatusflags)
{
	// CTC2 to REG_STATUS_FLAG is microVU-aware: only the 0xFC0 "sticky" field
	// is taken from the GPR, the low-6 current-flag bits in VI[STATUS] are
	// preserved, and the result is denormalized + broadcast into all four
	// lanes of micro_statusflags (which the microVU JIT reads for flag sync).
	// Mirrors x86 microVU_Macro.inl recCTC2.
	//
	// BY-DESIGN JIT-vs-interp divergence: the shared interpreter CTC2
	// (VU0.cpp) falls through to a plain full-width VI store with no masking
	// and no micro_statusflags update — same divergence x86 has. So we opt
	// VI[STATUS] out of Run()'s auto-diff and assert the JIT post-state
	// directly. micro_statusflags is pipeline state (PipelinePermissive
	// already ignores it in the auto-diff).
	EeRecTestHarness h;
	h.EnableVu0Capture();
	h.IgnoreVu0Vi(REG_STATUS_FLAG);
	h.EnableCop1();
	h.SeedVu0Vi(REG_STATUS_FLAG, 0x3Fu);   // pre-existing current-flag bits 0-5
	h.SetGpr64(r_t0, 0xFFFFFFFFu);
	h.LoadProgram({CTC2(r_t0, REG_STATUS_FLAG)});
	h.Run();

	// VI[STATUS] = (0x3F & 0x3F) | (0xFFFFFFFF & 0xFC0) = 0x3F | 0xFC0 = 0xFFF.
	EXPECT_EQ(h.Vu0JitSnapshot().regs.VI[REG_STATUS_FLAG].UL, 0xFFFu);

	// Denormalize 0xFFF: ((s>>3)&0x18) | ((s<<11)&0x1800) | ((s<<14)&0x3cf0000)
	//                  = 0x18 | 0x1800 | 0x3cf0000 = 0x3cf1818, in all 4 lanes.
	const u32 expected_denorm = 0x3cf1818u;
	for (int lane = 0; lane < 4; ++lane)
		EXPECT_EQ(h.Vu0JitSnapshot().regs.micro_statusflags[lane], expected_denorm)
			<< "micro_statusflags lane " << lane;
}

TEST(EeVu0Ctc2, WritesRegMacFlagIsReadOnly)
{
	// REG_MAC_FLAG is read-only on CTC2 (per real hardware) — neither engine
	// should modify the cell. Pre-load with a sentinel and verify it persists.
	EeRecTestHarness h;
	h.EnableVu0Capture();
	h.EnableCop1();
	vuRegs[0].VI[REG_MAC_FLAG].UL = 0xCAFEBABEu;
	h.SetGpr64(r_t0, 0x11111111u);
	h.LoadProgram({CTC2(r_t0, REG_MAC_FLAG)});
	h.Run();
	EXPECT_EQ(h.GetVu0ViJit(REG_MAC_FLAG), h.GetVu0ViInterp(REG_MAC_FLAG));
}

TEST(EeVu0Ctc2, WritesRegClipFlagDualWritesStructAndVi)
{
	EeRecTestHarness h;
	h.EnableVu0Capture();
	h.EnableCop1();
	h.SetGpr64(r_t0, 0x00ABCDEFu);
	h.LoadProgram({CTC2(r_t0, REG_CLIP_FLAG)});
	h.Run();
	EXPECT_EQ(h.GetVu0ViJit(REG_CLIP_FLAG), h.GetVu0ViInterp(REG_CLIP_FLAG));
}

TEST(EeVu0Ctc2, WritesRegFbrstFullCallFallback)
{
	EeRecTestHarness h;
	h.EnableVu0Capture();
	h.EnableCop1();
	h.SetGpr64(r_t0, 0x0000000Fu);
	h.LoadProgram({CTC2(r_t0, REG_FBRST)});
	h.Run();
	EXPECT_EQ(h.GetVu0ViJit(REG_FBRST), h.GetVu0ViInterp(REG_FBRST));
}

TEST(EeVu0Ctc2, WritesViZeroIsNoop)
{
	EeRecTestHarness h;
	h.EnableVu0Capture();
	h.EnableCop1();
	h.SetGpr64(r_t0, 0xFFFFFFFFu);
	h.LoadProgram({CTC2(r_t0, 0)});
	h.Run();
	EXPECT_EQ(h.GetVu0ViJit(0), 0u);
	EXPECT_EQ(h.GetVu0ViInterp(0), 0u);
}

// =========================================================================
//  Round trips — CTC2 then CFC2 (and vice versa)
// =========================================================================

TEST(EeVu0Cfc2Ctc2RoundTrip, CtcThenCfcMatchesOriginalLow16)
{
	EeRecTestHarness h;
	h.EnableVu0Capture();
	h.EnableCop1();
	h.SetGpr64(r_t0, 0x4321);
	h.LoadProgram({
		CTC2(r_t0, 5),
		CFC2(r_t1, 5),
	});
	h.Run();
	EXPECT_EQ(static_cast<u32>(h.GetGpr64Jit(r_t1)), 0x4321u);
	EXPECT_EQ(h.GetGpr64Jit(r_t1), h.GetGpr64Interp(r_t1));
}

TEST(EeVu0Cfc2Ctc2RoundTrip, CfcThenCtcShufflesViBetweenIndices)
{
	EeRecTestHarness h;
	h.EnableVu0Capture();
	h.EnableCop1();
	h.SeedVu0Vi(3, 0x9876);
	h.LoadProgram({
		CFC2(r_t0, 3),
		CTC2(r_t0, 7),
		CFC2(r_t2, 7),
	});
	h.Run();
	EXPECT_EQ(static_cast<u32>(h.GetGpr64Jit(r_t2)), 0x9876u);
	EXPECT_EQ(h.GetVu0ViJit(7), 0x9876u);
	EXPECT_EQ(h.GetGpr64Jit(r_t2), h.GetGpr64Interp(r_t2));
	EXPECT_EQ(h.GetVu0ViJit(7), h.GetVu0ViInterp(7));
}

// =========================================================================
//  CTC2 to vi00 — the write is a no-op, the SYNC is not
// =========================================================================

// vi00 is hardwired to zero, so `CTC2 rt, $vi00` stores nothing — which makes
// it a free VU0 barrier, and games use it as exactly that. The emitter used to
// `return` on `fs == 0` BEFORE emitting the conditional sync, deleting the
// barrier: the EE then ran ahead of an in-flight micro program and consumed
// half-computed VU0 results. (Xenosaga Episode I rendered massively zoomed in;
// the game brackets its transform setup with interlocked CTC2-to-vi00.)
//
// Both references emit the sync before any destination-based early return:
// x86 recCTC2 calls COP2_Interlock(1) ahead of its `if (!_Rd_) return`, and the
// interpreter runs vu0Sync() + _vu0WaitMicro() ahead of its `_Fs_ == 0` check.
//
// The following CFC2 is the detector: the COP2 analysis pass marks only the
// FIRST COP2 op after a kick as the sync point ("nothing can trigger a VU0
// program between COP2 instructions"), so the CFC2 emits no sync of its own and
// reads whatever VI state the barrier left behind.
TEST(EeVu0Ctc2, InterlockedWriteToVi00DrainsPendingMicro)
{
	EeRecTestHarness h;
	h.EnableVu0Capture();
	h.EnableCop1();
	h.SeedVu0Vi(REG_VPU_STAT, 0); // start clean
	h.SeedVu0Vi(1, 0x0000);       // stale; the micro program rewrites it to 0x111

	// 32 NOP pairs keep VPU_STAT bit 0 set past the kick, so the barrier's sync
	// seam takes the CALL path rather than the "already idle" skip.
	u32 off = 0;
	for (int i = 0; i < 32; i++, off += 8)
		h.SeedVu0Microprogram(off, {vu::NopPair()});
	h.SeedVu0Microprogram(off, {
		vu::VuOp{vu::VIADDIU_L(vu::vi::vi1, vu::vi::vi0, 0x111), vu::VNOP_U()},
		vu::EBitNopPair(),
		vu::NopPair(), // explicit E-bit delay pair — keep micro mem deterministic
	});

	h.LoadProgram({
		VCALLMS(0),      // kick — VPU_STAT busy, vi1 not yet written
		CTC2_I(r_t0, 0), // barrier: interlocked write to read-only vi00
		CFC2(r_t1, 1),   // analysis clears this op's sync — relies on the barrier
	});
	h.Run();

	// With the barrier the micro has drained and vi1 == 0x111. Without it the
	// JIT reads the stale 0.
	EXPECT_EQ(static_cast<u32>(h.GetGpr64Jit(r_t1)), 0x111u);
	EXPECT_EQ(h.GetGpr64Jit(r_t1), h.GetGpr64Interp(r_t1));
	EXPECT_EQ(h.GetVu0ViJit(1), h.GetVu0ViInterp(1));
}

// =========================================================================
//  A VU0 wait loop released by CTC2, then the next input
// =========================================================================

// Ratchet & Clank: Up Your Arsenal feeds a VU0 program that never ends. VU0
// waits in a NOP loop while vi1 != 0; the EE writes an input to vf1, releases
// the loop with `CTC2 $zero, vi1` and, a few cycles later, writes the next
// input to vf1. VU0 leaves the loop and reads vf1 between the two writes.
//
// VU0 runs only when the EE syncs it. A sync that grants VU0 more cycles than
// the EE has run sends it into the EE's future, where the wait loop spends
// them before the release that comes next. The syncs after the release then
// find VU0 ahead of the EE and run nothing, and VU0 reads the second input.
// That drew Ratchet's characters with wrong bone matrices.
//
// JIT only: the harness runs its interpreter leg under the recompiler's
// settings, where _vu0run does not charge the interpreter's pending cycles
// before a sync, so in a program without a branch its VU0 never runs.
TEST(EeVu0WaitRelease, LoopReadsTheInputWrittenBeforeTheRelease)
{
	constexpr u32 kUpperNop = 0x000002FFu;
	constexpr u32 kLowerNop = 0x8000033Cu;
	constexpr u32 kBase = 0x200; // not 0: a TPC of 0 reads the same in both units
	constexpr u64 kFirst = 0x1111111111111111ull;
	constexpr u64 kSecond = 0x2222222222222222ull;

	EeRecTestHarness h;
	h.EnableVu0Capture();
	h.EnableCop1();
	h.SeedVu0Microprogram(kBase, {
		vu::VuOp{vu::VIBNE_L(vu::vi::vi1, vu::vi::vi0, -1), kUpperNop}, // wait while vi1 != 0
		vu::VuOp{kLowerNop, kUpperNop},
		vu::VuOp{vu::VMOVE_L(vu::mask::xyzw, vu::vf::vf10, vu::vf::vf1), kUpperNop},
		vu::EBitNopPair(),
		vu::NopPair(),
	});
	h.SeedVu0Vi(1, 1);
	h.SeedVu0Vi(REG_TPC, kBase / 8);
	h.SeedVu0Vi(REG_VPU_STAT, 1);
	vuRegs[0].flags = 0;
	vuRegs[0].cycle = cpuRegs.cycle;
	h.SetGpr128(r_t0, kFirst, kFirst);
	h.SetGpr128(r_t1, kSecond, kSecond);

	// Eight cycles from the release to the next input: room for VU0 to leave
	// the loop and copy vf1, and fewer than the 16 cycles the JIT once ran it
	// ahead by.
	h.LoadProgram({
		QMTC2(r_t0, 1),    // the input for this pass
		CTC2(0, 1),        // release the wait
		NOP, NOP, NOP, NOP, NOP, NOP, NOP, NOP,
		QMTC2(r_t1, 1),    // the input for the next pass
		QMFC2_I(r_t2, 10), // what the loop copied; drains VU0 to its E-bit
	});
	h.RunJitNoDiff();

	EXPECT_EQ(h.GetGpr64Jit(r_t2), kFirst) << "VU0 read the input written after the release";
	EXPECT_EQ(h.GetGprUpper64Jit(r_t2), kFirst);
	EXPECT_EQ(h.GetVu0ViJit(REG_VPU_STAT) & 1, 0u);
}

// Crash Twinsanity's VU0 copy loop has the same shape, with the M-bit on the
// wait loop's branch: VU0 stores vf1..vf8 once the EE releases it, and the EE
// loads the next batch into vf1..vf8 a few cycles after the release.
//
// An M-bit ends a VU0 run early, so that an interlocked transfer waiting on
// VU0 can go on; VU0 itself does not stop there. A sync that left VU0 at the
// M-bit, short of the EE's clock, let the EE's next write land before VU0 used
// the input: the game's ground, grass and sea were drawn from the next batch's
// data and came out flat grey-blue.
//
// EE JIT only, for the reason given above. The game showed the bug with VU0 on
// microVU, so the test runs once with VU0 on the interpreter and once on
// microVU.
static void MBitLoopReadsTheInputWrittenBeforeTheRelease()
{
	constexpr u32 kUpperNop = 0x000002FFu;
	constexpr u32 kLowerNop = 0x8000033Cu;
	constexpr u32 kBase = 0x200;
	constexpr u64 kFirst = 0x1111111111111111ull;
	constexpr u64 kSecond = 0x2222222222222222ull;

	EeRecTestHarness h;
	h.EnableVu0Capture();
	h.EnableCop1();
	h.SeedVu0Microprogram(kBase, {
		vu::MBit(vu::VuOp{vu::VIBNE_L(vu::vi::vi1, vu::vi::vi0, -1), kUpperNop}), // wait while vi1 != 0
		vu::VuOp{kLowerNop, kUpperNop},
		vu::VuOp{vu::VMOVE_L(vu::mask::xyzw, vu::vf::vf10, vu::vf::vf1), kUpperNop},
		vu::EBitNopPair(),
		vu::NopPair(),
	});
	h.SeedVu0Vi(1, 1);
	h.SeedVu0Vi(REG_TPC, kBase / 8);
	h.SeedVu0Vi(REG_VPU_STAT, 1);
	vuRegs[0].flags = 0;
	vuRegs[0].cycle = cpuRegs.cycle;
	h.SetGpr128(r_t0, kFirst, kFirst);
	h.SetGpr128(r_t1, kSecond, kSecond);

	h.LoadProgram({
		QMTC2(r_t0, 1),
		CTC2(0, 1),
		NOP, NOP, NOP, NOP, NOP, NOP, NOP, NOP,
		QMTC2(r_t1, 1),
		QMFC2_I(r_t2, 10),
	});
	h.RunJitNoDiff();

	EXPECT_EQ(h.GetGpr64Jit(r_t2), kFirst) << "VU0 read the input written after the release";
	EXPECT_EQ(h.GetGprUpper64Jit(r_t2), kFirst);
	EXPECT_EQ(h.GetVu0ViJit(REG_VPU_STAT) & 1, 0u);
}

TEST(EeVu0WaitRelease, MBitLoopReadsTheInputWrittenBeforeTheRelease)
{
	MBitLoopReadsTheInputWrittenBeforeTheRelease();
}

TEST(EeVu0WaitRelease, MicroVu0MBitLoopReadsTheInputWrittenBeforeTheRelease)
{
	ScopedMicroVu0 vu0;
	MBitLoopReadsTheInputWrittenBeforeTheRelease();
}

} // namespace recompiler_tests
