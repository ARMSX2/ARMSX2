// SPDX-FileCopyrightText: 2026 yaps2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// Jump opcodes for the EE: J, JAL, JR, JALR.
// Architectural behaviors exercised here:
//   - J    absolute-in-256MB-region target, delay slot executes
//   - JAL  link register (r31) receives PC+8
//   - JR   register target; ra-style returns
//   - JALR link register is explicit (rd), can equal rs
//   - Delay slot executes before the control transfer lands

#include "harness/EeRecTestHarness.h"

#include "Memory.h"
#include "R5900.h"

#include <gtest/gtest.h>

using namespace recompiler_tests;
using namespace mips;

extern bool recEeArenaExtent(bool cold, uptr* base, u32* used);

namespace {
constexpr u32 kProgramPc = RecompilerTestEnvironment::kProgramPc;
constexpr u32 kPark      = RecompilerTestEnvironment::kParkingPc;
} // namespace

TEST(EeRecJump, JHitsAbsoluteTargetViaDelaySlot)
{
	// J park. Delay slot sets v0=1. Control transfers to park, ending the run.
	// Without `j park`, the fall-through would set v0=99.
	EeRecTestHarness h;
	h.LoadProgramNoTerm({
		J(kPark),
		ADDIU(reg::v0, reg::zero, 1),
		ADDIU(reg::v0, reg::zero, 99),
	});
	h.Run();
	h.ExpectGpr64(reg::v0, 1ull);
}

TEST(EeRecJump, JalLinkRegisterReceivesPcPlus8)
{
	// JAL park — link register (ra) is PC+8. Program is at kProgramPc.
	// So after JAL at kProgramPc: ra = kProgramPc + 8.
	EeRecTestHarness h;
	h.LoadProgramNoTerm({
		JAL(kPark),
		NOP,         // delay slot
	});
	h.Run();
	h.ExpectGpr64(reg::ra, static_cast<s64>(static_cast<s32>(kProgramPc + 8)));
}

TEST(EeRecJump, JrReturnsToAddressInRegister)
{
	// Manually set up "ra = park", then jr ra;nop. Should land at park.
	// This is the default exit path of every LoadProgram() test, but this
	// test asserts explicitly that JR alone (without any ADDIU side-effects)
	// works as a return.
	EeRecTestHarness h;
	h.LoadProgramNoTerm({
		JR(reg::ra),
		NOP,
		ADDIU(reg::v0, reg::zero, 99),   // not reached
	});
	h.Run();
	// v0 is zero-initialized; fall-through path would have set it to 99.
	h.ExpectGpr64(reg::v0, 0ull);
}

TEST(EeRecJump, JalrLinkRegisterExplicitSeparateFromJumpTarget)
{
	// JALR rd=v1, rs=t0. t0 is set to park. rd=v1 receives PC+8.
	EeRecTestHarness h;
	h.SetGpr64(reg::t0, kPark);
	h.LoadProgramNoTerm({
		JALR(reg::v1, reg::t0),
		NOP,
	});
	h.Run();
	h.ExpectGpr64(reg::v1, static_cast<s64>(static_cast<s32>(kProgramPc + 8)));
}

TEST(EeRecJump, JalrCanAliasLinkAndTarget)
{
	// JALR rd=rs (same reg). Target is evaluated *before* link is written,
	// per MIPS-III: JALR with rd==rs is allowed, jump lands at old value of
	// the register, link receives PC+8.
	EeRecTestHarness h;
	h.SetGpr64(reg::t0, kPark);
	h.LoadProgramNoTerm({
		JALR(reg::t0, reg::t0),
		NOP,
	});
	h.Run();
	// After the jump: t0 = PC+8 (the link).
	h.ExpectGpr64(reg::t0, static_cast<s64>(static_cast<s32>(kProgramPc + 8)));
}

TEST(EeRecJump, DelaySlotRunsBeforeJumpTargetExecutes)
{
	// Delay-slot ADDIU sets v0=42 *before* the jump lands at park. So the
	// post-state has v0=42, not whatever the fall-through would have produced.
	EeRecTestHarness h;
	h.LoadProgramNoTerm({
		J(kPark),
		ADDIU(reg::v0, reg::zero, 42),   // delay slot — runs
		ADDIU(reg::v0, reg::zero, 99),   // skipped
	});
	h.Run();
	h.ExpectGpr64(reg::v0, 42ull);
}

TEST(EeRecJump, JalLinkUpperHalfClearedAndSignExtended)
{
	// recJAL writes UL[0]=pc+4 + UL[1]=0 (mirrors x86: link is plain u32 zero-
	// extended, not sign-extended). For a kProgramPc that fits in 31 bits, this
	// matches s64-sign-extension. The contract under test: UD[0] == pc+8 with
	// UD[1] left at its prior value (set nonzero pre-run to detect any
	// stray full-128 write).
	EeRecTestHarness h;
	h.SetGpr128(reg::ra, 0xDEADBEEFCAFEBABEull, 0x1122334455667788ull);
	h.LoadProgramNoTerm({
		JAL(kPark),
		NOP,
	});
	h.Run();
	h.ExpectGpr128(reg::ra,
		static_cast<u64>(kProgramPc + 8),
		0x1122334455667788ull);
}

TEST(EeRecJump, JrTargetCapturedBeforeDelaySlotClobbersRs)
{
	// Delay slot writes t0=garbage AFTER the JR captured t0=kPark into
	// pcWriteback. Per MIPS, the captured target wins and execution lands at kPark.
	EeRecTestHarness h;
	h.SetGpr64(reg::t0, kPark);
	h.LoadProgramNoTerm({
		JR(reg::t0),
		ADDIU(reg::t0, reg::zero, 0x1234), // delay slot clobbers t0
		ADDIU(reg::v0, reg::zero, 99),     // skipped
	});
	h.Run();
	// t0's final value is the delay-slot write (sign-extended); v0 untouched.
	h.ExpectGpr64(reg::t0, static_cast<s64>(static_cast<s32>(0x1234)));
	h.ExpectGpr64(reg::v0, 0ull);
}

TEST(EeRecJump, JalrWithRdZeroBehavesLikeJr)
{
	// JALR rd=0, rs=t0 — Rd==0 path skips the link write. Acts as plain jr.
	EeRecTestHarness h;
	h.SetGpr64(reg::t0, kPark);
	h.LoadProgramNoTerm({
		JALR(reg::zero, reg::t0),
		NOP,
		ADDIU(reg::v0, reg::zero, 99), // skipped
	});
	h.Run();
	h.ExpectGpr64(reg::zero, 0ull);
	h.ExpectGpr64(reg::v0, 0ull);
}

TEST(EeRecJump, JalrLinkUpperBitsZero)
{
	// JALR writes UD[0] = pc+8 (full 64-bit; recJALR uses x14 and stores to
	// UD[0]). Distinct from JAL's UL[0]+UL[1] pair. Verify via UD[0]/UD[1]
	// observation that the upper 64 bits of rd are not zeroed.
	EeRecTestHarness h;
	h.SetGpr64(reg::t0, kPark);
	h.SetGpr128(reg::v1, 0xDEADBEEF, 0xAA55AA55AA55AA55ull);
	h.LoadProgramNoTerm({
		JALR(reg::v1, reg::t0),
		NOP,
	});
	h.Run();
	h.ExpectGpr128(reg::v1,
		static_cast<u64>(kProgramPc + 8),
		0xAA55AA55AA55AA55ull);
}

// ===========================================================================
//  Delay-slot hoisting (TrySwapDelaySlot) on register jumps — the swap must
//  fire only when the slot can't observe the difference. The JIT-vs-interp
//  diff is the oracle; the swap conditions below are static, so each test
//  deterministically takes the intended path.
// ===========================================================================

TEST(EeRecJump, JrSwappableDelaySlotHoisted)
{
	// Slot writes v0 (unrelated to rs=t0) → TrySwapDelaySlot hoists it ahead
	// of the jump. Target and slot result must both be correct.
	EeRecTestHarness h;
	h.SetGpr64(reg::t0, kPark);
	h.SetGpr64(reg::t1, 0x0000000000000700ull);
	h.LoadProgramNoTerm({
		JR(reg::t0),
		ADDIU(reg::v0, reg::t1, 0x42),  // swappable delay slot
		ADDIU(reg::v0, reg::zero, 99),  // skipped
	});
	h.Run();
	h.ExpectGpr64(reg::v0, 0x742ull);
}

TEST(EeRecJump, JalrSwappableDelaySlotHoisted)
{
	// Slot touches neither rs=t0 nor rd=v1 → hoisted. Link, target, and slot
	// result must all be correct.
	EeRecTestHarness h;
	h.SetGpr64(reg::t0, kPark);
	h.SetGpr64(reg::t1, 0x0000000000000100ull);
	h.LoadProgramNoTerm({
		JALR(reg::v1, reg::t0),
		ADDIU(reg::v0, reg::t1, 0x23),  // swappable delay slot
		ADDIU(reg::v0, reg::zero, 99),  // skipped
	});
	h.Run();
	h.ExpectGpr64(reg::v0, 0x123ull);
	h.ExpectGpr64(reg::v1, static_cast<u64>(kProgramPc + 8));
}

namespace {
// Host code that a branch on $t0 with `slot` behind it takes. A slot that is
// not hoisted is compiled twice, once for each way out of the branch.
u32 HostBytesOfBranchWithSlot(u32 slot)
{
	recCpu.Reset();
	mmap_ResetBlockTracking();
	EeRecTestHarness h;
	h.SetGpr64(reg::t0, 1);
	h.SetGpr64(reg::t1, 0x8234567800000000ull);
	h.LoadProgramNoTerm({BNE(reg::t0, reg::zero, 2), slot, NOP, JR(reg::ra), NOP});
	h.Run();

	uptr base = 0;
	u32 hot = 0, cold = 0;
	EXPECT_TRUE(recEeArenaExtent(false, &base, &hot));
	EXPECT_TRUE(recEeArenaExtent(true, &base, &cold));
	return hot + cold;
}
} // namespace

TEST(EeRecJump, Dsra32IsHoistedLikeTheOtherShifts)
{
	const u32 hoisted = HostBytesOfBranchWithSlot(ee::DSRL32(reg::t2, reg::t1, 4));
	ASSERT_GT(HostBytesOfBranchWithSlot(ee::DSRL32(reg::t0, reg::t1, 4)), hoisted)
		<< "a slot that writes the branch's operand has to stay behind it";
	EXPECT_EQ(HostBytesOfBranchWithSlot(ee::DSRA32(reg::t2, reg::t1, 4)), hoisted);
}

TEST(EeRecJump, Dsra32WritingTheBranchOperandStaysBehindIt)
{
	for (const bool taken : {false, true})
	{
		SCOPED_TRACE(taken);
		EeRecTestHarness h;
		h.SetGpr64(reg::t0, taken ? 1 : 0); // the slot inverts what the branch tested
		h.SetGpr64(reg::t1, taken ? 0 : 0x0000000100000000ull);
		h.LoadProgramNoTerm({
			BNE(reg::t0, reg::zero, 3),
			ee::DSRA32(reg::t0, reg::t1, 0),
			ADDIU(reg::v0, reg::zero, 99), // only when not taken
			NOP,
			JR(reg::ra), NOP,
		});
		h.Run();
		h.ExpectGpr64(reg::v0, taken ? 0ull : 99ull);
		h.ExpectGpr64(reg::t0, taken ? 0ull : 1ull);
	}
}

TEST(EeRecJump, JalrDelaySlotReadingLinkSeesNewValue)
{
	// On hardware the link register is written BEFORE the delay slot runs, so
	// a slot reading rd must see pc+8 — TrySwapDelaySlot's rd argument
	// excludes this slot from hoisting (a hoisted slot would read the stale
	// value). v0 = v1 + 4 = (kProgramPc + 8) + 4.
	EeRecTestHarness h;
	h.SetGpr64(reg::t0, kPark);
	h.SetGpr64(reg::v1, 0x0000000000001111ull); // stale value the slot must NOT see
	h.LoadProgramNoTerm({
		JALR(reg::v1, reg::t0),
		ADDIU(reg::v0, reg::v1, 4),     // reads the link — must not be hoisted
		ADDIU(reg::v0, reg::zero, 99),  // skipped
	});
	h.Run();
	h.ExpectGpr64(reg::v0, static_cast<u64>(kProgramPc + 8 + 4));
}

namespace {
// A landing pad the jump has to actually reach: sets v0 to a marker, then
// parks. Asserting the marker distinguishes "did not fall through" from
// "landed where the target said", which a lost target would fail.
constexpr u32 kLandingPc = kProgramPc + 0x100;
constexpr u64 kLandingMarker = 0x5A;

void PlantLandingPad(EeRecTestHarness& h)
{
	h.WriteU32(kLandingPc + 0, J(kPark));
	h.WriteU32(kLandingPc + 4, ADDIU(reg::v0, reg::zero, kLandingMarker)); // delay slot
}
} // namespace

TEST(EeRecJump, JrTargetSurvivesDelaySlotCSeam)
{
	// Forces the parked target (see recJR) into its spill arm: MFC0 from the
	// performance counters (CP0 r25) is the cheapest instruction that drops to
	// the interpreter, whose iFlushCall evicts it to cpuRegs.pcWriteback for
	// SetBranchReg to read back.
	//
	// Ordinary blocks never take this arm — a census over recompiler_tests
	// found 64539 register-resident tails against 1 spilled one.
	EeRecTestHarness h;
	PlantLandingPad(h);
	h.SetGpr64(reg::t0, kLandingPc);
	h.LoadProgramNoTerm({
		JR(reg::t0),
		MFPS(reg::v1),                 // delay slot: interpreter seam
		ADDIU(reg::v0, reg::zero, 99), // skipped
	});
	h.Run();
	h.ExpectGpr64(reg::v0, kLandingMarker);
}

TEST(EeRecJump, JalrTargetSurvivesDelaySlotCSeam)
{
	// JALR's half of the spill path above, with the link write in between.
	EeRecTestHarness h;
	PlantLandingPad(h);
	h.SetGpr64(reg::t0, kLandingPc);
	h.LoadProgramNoTerm({
		JALR(reg::ra, reg::t0),
		MFPS(reg::v1),                 // delay slot: interpreter seam
		ADDIU(reg::v0, reg::zero, 99), // skipped
	});
	h.Run();
	h.ExpectGpr64(reg::v0, kLandingMarker);
	h.ExpectGpr64(reg::ra, static_cast<u64>(kProgramPc + 8));
}

// A jump whose target address is zero is a legal encoding, and toolchains emit
// it: a call to an unresolved weak symbol links as `jal 0`, guarded by a null
// test on the symbol's address that always skips it. PS2SDK's libc glue ships
// three such sites (plus one `j 0`), so any homebrew built against it carries
// the shape. The jump never runs — but SL-03 continuation compiles the skipped
// path anyway, so the emitter meets a zero target at compile time and must
// treat it as an ordinary address.
//
// The guard register is set at runtime here on purpose. When its value is a
// compile-time constant instead, the branch resolves at emit time and the
// continuation refuses it (recTrySuperblockContinueEQ), so the dead jump is
// never emitted and the shape hides — which is why an ELF carrying it can run
// clean until one block boundary lands between the address materialization and
// the test.
TEST(EeRecJump, ZeroTargetJalOnASkippedPathCompiles)
{
	EeRecTestHarness h;
	h.SetGpr64(reg::v0, 0); // the weak symbol's address: null, so the guard skips
	h.LoadProgramNoTerm({
		BEQ(reg::v0, reg::zero, 2),   // idx0 → idx3, always taken
		NOP,                          // idx1 ds
		JAL(0),                       // idx2 never executed, still compiled
		NOP,                          // idx3 ds -- also the branch target
		ADDIU(reg::t1, reg::zero, 5), // idx4
		J(kPark), NOP,                // idx5/6
	});
	h.Run();
	h.ExpectGpr64(reg::t1, 5ull);
}

TEST(EeRecJump, ZeroTargetJOnASkippedPathCompiles)
{
	// The plain-jump half of the shape above — PS2SDK's `_libcglue_rtc_update`.
	EeRecTestHarness h;
	h.SetGpr64(reg::v0, 0);
	h.LoadProgramNoTerm({
		BEQ(reg::v0, reg::zero, 2),   // idx0 → idx3, always taken
		NOP,                          // idx1 ds
		J(0),                         // idx2 never executed, still compiled
		NOP,                          // idx3 ds -- also the branch target
		ADDIU(reg::t1, reg::zero, 5), // idx4
		J(kPark), NOP,                // idx5/6
	});
	h.Run();
	h.ExpectGpr64(reg::t1, 5ull);
}
