// SPDX-FileCopyrightText: 2026 yaps2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// Self-modifying code coverage for the IOP recompiler.
//
// The chain: `iopMemWrite*` → `psxCpu->Clear(addr, 1)` → `recClearIOP` →
// `psxRecClearMem(pc)` → walk recBlocks, merge overlapping BASEBLOCKEX
// entries, `iopClearRecLUT` zeroes the LUT slots for the cleared range. The
// next dispatcher lookup misses and compilation re-fires via the JIT-compile
// trampoline.
//
// The SMC invalidation path requires tests that overwrite and re-dispatch;
// a single immutable program would not cover this.

#include "harness/JitTestHarness.h"

#include "IopMem.h"
#include "R3000A.h"

#include <gtest/gtest.h>

using namespace recompiler_tests;
using namespace mips;

namespace {
constexpr u32 kProgramPc = RecompilerTestEnvironment::kProgramPc;    // 0x00010000
constexpr u32 kParkingPc = RecompilerTestEnvironment::kParkingPc;    // 0x001F0000

// Block 2 well outside block 1's 4KB page so merging logic doesn't
// touch it across the tests that stay in block 1.
constexpr u32 kBlock2Pc = 0x00014000;
} // namespace

TEST(IopSmc, HarnessOverwriteThenRunProducesNewResult)
{
	// 1) Compile a 100-producing program. 2) Rewrite the first word in
	// place with a 200-producing ADDIU. 3) Re-run and verify the new
	// opcode executes.
	JitTestHarness h;
	h.LoadProgram({
		ADDIU(reg::v0, reg::zero, 100),
	});
	h.Run();
	ASSERT_EQ(h.GetGprInterp(reg::v0), 100u);

	// Overwrite the ADDIU in place. iopMemWrite32 calls psxCpu->Clear,
	// which invalidates the cached block at kProgramPc.
	iopMemWrite32(kProgramPc, ADDIU(reg::v0, reg::zero, 200));

	// Re-enter. SetPc restores the program's entry point; SetRa keeps
	// the `jr ra; nop` terminator going to the parking lot.
	h.SetPc(kProgramPc);
	h.SetRa(kParkingPc);
	h.RunResume();
	EXPECT_EQ(h.GetGprInterp(reg::v0), 200u);
}

TEST(IopSmc, GuestSwIntoOwnProgramRegionTriggersRecompile)
{
	// Block 1 builds an ADDIU instruction into a GPR (lui+ori), stores
	// it to block 2's address via SW (which calls psxCpu->Clear), then
	// jumps to block 2. Block 2 is pre-loaded with a different ADDIU
	// but should execute the just-written one.
	//
	// MIPS ADDIU opcode: 0x09 in top 6 bits.
	//   ADDIU v0, zero, 0x1337
	//     = (0x09 << 26) | (0 << 21) | (2 << 16) | 0x1337
	//     = 0x24020000 | 0x1337
	//     = 0x24021337
	JitTestHarness h;
	constexpr u32 kNewInstr = ADDIU(reg::v0, reg::zero, 0x1337);
	h.SetGpr(reg::a0, kBlock2Pc);
	// Pre-state: a1 holds the new ADDIU encoding. LUI+ORI to materialize
	// the 32-bit constant into a1.
	const u16 hi = static_cast<u16>(kNewInstr >> 16);
	const u16 lo = static_cast<u16>(kNewInstr & 0xFFFF);
	h.LoadProgramAt(kProgramPc, {
		LUI(reg::a1, hi),
		ORI(reg::a1, reg::a1, lo),
		SW(reg::a1, 0, reg::a0),            // overwrites block 2's 1st word
		J(kBlock2Pc),
		NOP,                                 // delay slot
	}, /*append_jr_ra_term=*/false);
	// Pre-load block 2 with a POISON opcode that the SW should replace.
	h.LoadProgramAt(kBlock2Pc, {
		ADDIU(reg::v0, reg::zero, 0x0BAD),   // should not execute
	}, /*append_jr_ra_term=*/true);
	h.Run();
	EXPECT_EQ(h.GetGprInterp(reg::v0), 0x1337u);
}

TEST(IopSmc, OverlappingBlockClearInvalidatesBoth)
{
	// Two blocks in the same 4KB page: kProgramPc + 0x000 and
	// kProgramPc + 0x100. Run each once so both are compiled. Then
	// overwrite a word inside the first block's range. `psxRecClearMem`
	// will merge overlapping entries; both should be invalidated and
	// recompiled on the next dispatch.
	JitTestHarness h;
	constexpr u32 kProgA = kProgramPc;
	constexpr u32 kProgB = kProgramPc + 0x100;

	h.LoadProgramAt(kProgA, {
		ADDIU(reg::v0, reg::zero, 1),
	}, /*append_jr_ra_term=*/true);
	h.LoadProgramAt(kProgB, {
		ADDIU(reg::v1, reg::zero, 2),
	}, /*append_jr_ra_term=*/true);

	// First run enters at block A (default kProgramPc).
	h.Run();
	ASSERT_EQ(h.GetGprInterp(reg::v0), 1u);

	// Second run entered at block B — proves block B was compiled too.
	h.SetPc(kProgB);
	h.SetRa(kParkingPc);
	h.RunResume();
	ASSERT_EQ(h.GetGprInterp(reg::v1), 2u);

	// Now overwrite block A's first word with a different instruction.
	// The SMC clear may merge-and-invalidate block B as well (depends
	// on the block's size tracking). Regardless, re-entering block A
	// should execute the NEW instruction.
	iopMemWrite32(kProgA, ADDIU(reg::v0, reg::zero, 99));
	h.SetPc(kProgA);
	h.SetRa(kParkingPc);
	h.RunResume();
	EXPECT_EQ(h.GetGprInterp(reg::v0), 99u);

	// Block B should still work — whether it was silently recompiled
	// or left cached, the correct instruction must run. Poison v1 first so
	// the assertion forces block B to actively WRITE 2 (RunResume does not
	// reset GPRs; without this, a silently-skipped block B would leave the
	// stale 2 from the second run and pass vacuously).
	h.SetGpr(reg::v1, 0xDEADBEEFu);
	h.SetPc(kProgB);
	h.SetRa(kParkingPc);
	h.RunResume();
	EXPECT_EQ(h.GetGprInterp(reg::v1), 2u);
}

TEST(IopSmc, ClearOutsideCodeRegionLeavesActiveBlockIntact)
{
	// Compile a block, then store at an address far from the code. The
	// store triggers a Clear(addr, 1) but the block's LUT slot is
	// unaffected, so a resume uses the cached block.
	JitTestHarness h;
	h.LoadProgram({
		ADDIU(reg::v0, reg::zero, 42),
	});
	h.Run();
	ASSERT_EQ(h.GetGprInterp(reg::v0), 42u);

	// Far-from-code store. kScratchAddr is in a different page from
	// kProgramPc, so Clear(kScratchAddr, 1) can't touch the program's
	// BASEBLOCK entry.
	iopMemWrite32(RecompilerTestEnvironment::kScratchAddr, 0xDEADBEEF);

	h.SetPc(kProgramPc);
	h.SetRa(kParkingPc);
	h.RunResume();
	EXPECT_EQ(h.GetGprInterp(reg::v0), 42u);
}

// The next three write a run of bytes the way a cheat patch does (IOPMemoryInterface: compare, then write what
// differs). The debugger and the file read the emulator does for the IOP use the same function underneath.
// An ADDIU's constant is the low halfword of its word, so two bytes at the start of the word change it.

TEST(IopSmc, BytesWrittenOverCompiledCodeTriggerRecompile)
{
	JitTestHarness h;
	h.LoadProgram({
		ADDIU(reg::v0, reg::zero, 100),
	});
	h.Run();
	ASSERT_EQ(h.GetGprJit(reg::v0), 100u);

	u32 patch = ADDIU(reg::v0, reg::zero, 200);
	ASSERT_TRUE(IOPMemoryInterface().IdempotentWriteBytes(kProgramPc, &patch, sizeof(patch)));
	h.SetPc(kProgramPc);
	h.SetRa(kParkingPc);
	h.RunResume();
	EXPECT_EQ(h.GetGprJit(reg::v0), 200u);
}

TEST(IopSmc, UnalignedBytesThatEndInCompiledCodeTriggerRecompile)
{
	// Four bytes, starting two bytes before the program: they touch two words, and the program is the second.
	// The first program is in the middle of a page, the other at the start of one, where the write is done in
	// two parts.
	for (const u32 pc : {kBlock2Pc + 0x204, kBlock2Pc + 0x1000})
	{
		SCOPED_TRACE(testing::Message() << "program at 0x" << std::hex << pc);
		JitTestHarness h;
		h.LoadProgramAt(pc, {
			ADDIU(reg::v0, reg::zero, 100),
		}, /*append_jr_ra_term=*/true);
		h.SetPc(pc);
		h.Run();
		ASSERT_EQ(h.GetGprJit(reg::v0), 100u);

		u16 patch[2] = {0, 200};
		ASSERT_TRUE(IOPMemoryInterface().IdempotentWriteBytes(pc - 2, patch, sizeof(patch)));
		ASSERT_EQ(iopMemRead32(pc), ADDIU(reg::v0, reg::zero, 200));
		h.SetPc(pc);
		h.SetRa(kParkingPc);
		h.RunResume();
		EXPECT_EQ(h.GetGprJit(reg::v0), 200u);
	}
}

TEST(IopSmc, BytesWrittenAtAKernelSegmentAddressTriggerRecompile)
{
	// RAM is at 0x80000000 and 0xA0000000 as well, and patches use those addresses.
	for (const u32 segment : {0x80000000u, 0xA0000000u})
	{
		SCOPED_TRACE(testing::Message() << "segment 0x" << std::hex << segment);
		ASSERT_EQ(iopVirtMemW<u8>(segment | kProgramPc), iopPhysMem(kProgramPc));
		EXPECT_EQ(iopVirtMemW<u8>(segment | 0x1FC00000), nullptr) << "the BIOS ROM is not writable";

		JitTestHarness h;
		h.LoadProgram({
			ADDIU(reg::v0, reg::zero, 100),
		});
		h.Run();
		ASSERT_EQ(h.GetGprJit(reg::v0), 100u);

		u16 patch = 200;
		ASSERT_TRUE(IOPMemoryInterface().IdempotentWriteBytes(segment | kProgramPc, &patch, sizeof(patch)));
		h.SetPc(kProgramPc);
		h.SetRa(kParkingPc);
		h.RunResume();
		EXPECT_EQ(h.GetGprJit(reg::v0), 200u);
	}
}

TEST(IopSmc, OverwritePastCoverageGranuleBoundaryTriggersRecompile)
{
	// Regression coverage for the s_iopCodeCov fast path in psxRecClearMem
	// (iR3000A-arm64.cpp): a zero coverage counter lets a store skip the
	// recBlocks search entirely. A block longer than one 256-byte granule
	// must bump the counter for EVERY granule its span overlaps — if only
	// the head granule were counted, a store into the block's tail would
	// early-out and leak the SMC through to stale compiled code.
	//
	// 70 body words = 280 bytes from kProgramPc (granule-aligned), so the
	// block spans two granules and the overwritten word (offset 268) sits
	// in the second one.
	JitTestHarness h;
	std::vector<u32> body;
	body.push_back(ADDIU(reg::v0, reg::zero, 0));
	for (int i = 0; i < 69; i++)
		body.push_back(ADDIU(reg::v0, reg::v0, 1));
	h.LoadProgramAt(kProgramPc, body.data(), body.size(), /*append_jr_ra_term=*/true);
	h.Run();
	ASSERT_EQ(h.GetGprInterp(reg::v0), 69u);

	// Word 67 (byte offset 268 >= 256): +1 becomes +100 → 68 + 100.
	iopMemWrite32(kProgramPc + 67 * 4, ADDIU(reg::v0, reg::v0, 100));
	h.SetPc(kProgramPc);
	h.SetRa(kParkingPc);
	h.RunResume();
	EXPECT_EQ(h.GetGprInterp(reg::v0), 168u);
}

TEST(IopSmc, MirrorAddressStoreClearsBlock)
{
	// Store through the KSEG0 mirror (0x8001xxxx) of a block compiled at
	// its KUSEG address. The clear path and the s_iopCodeCov fast path
	// both key on HWADDR (mirror prefix stripped), so the mirror store
	// must invalidate the same block. If the mirrored address were used
	// raw, its granule counter would read zero and the SMC would leak.
	JitTestHarness h;
	h.LoadProgram({
		ADDIU(reg::v0, reg::zero, 100),
	});
	h.Run();
	ASSERT_EQ(h.GetGprInterp(reg::v0), 100u);

	iopMemWrite32(0x80000000u | kProgramPc, ADDIU(reg::v0, reg::zero, 200));
	h.SetPc(kProgramPc);
	h.SetRa(kParkingPc);
	h.RunResume();
	EXPECT_EQ(h.GetGprInterp(reg::v0), 200u);
}

// Shared shape for the JIT-store invalidation tests below. The victim block
// (kBlock2Pc, producing 0x0BAD) is COMPILED FIRST by entering it directly —
// only then does the storing block run, so a stale-cache leak is actually
// observable. A fresh-Run-only version would pass vacuously: the store would
// execute before the victim is ever compiled and no invalidation would be
// needed.
static void RunStoreInvalidatesCompiledBlock(JitTestHarness& h,
	std::initializer_list<u32> store_block)
{
	h.LoadProgramAt(kProgramPc, store_block.begin(), store_block.size(),
		/*append_jr_ra_term=*/false);
	h.LoadProgramAt(kBlock2Pc, {
		ADDIU(reg::v0, reg::zero, 0x0BAD),   // original opcode; overwritten
	}, /*append_jr_ra_term=*/true);

	// 1st run enters the victim directly → compiles it with 0x0BAD.
	h.SetPc(kBlock2Pc);
	h.Run();
	ASSERT_EQ(h.GetGprInterp(reg::v0), 0x0BADu);

	// 2nd run enters the storing block. Its JIT store must invalidate the
	// compiled victim, or stale code produces 0x0BAD again.
	h.SetPc(kProgramPc);
	h.SetRa(kParkingPc);
	h.RunResume();
	EXPECT_EQ(h.GetGprInterp(reg::v0), 0x1337u);
}

TEST(IopSmc, JitStoreThroughKseg1MirrorInvalidatesCompiledBlock)
{
	// JIT-executed SW through the KSEG1 mirror (0xa001xxxx) of the victim's
	// KUSEG address. Exercises the inline store fast path's region gate and
	// mirror-collapsing mask (rpsxStoreGeneric): the store must land in the
	// same RAM bytes and its coverage probe must key on the same granule as
	// the KUSEG-compiled block, or the SMC leaks through to stale code.
	JitTestHarness h;
	h.SetGpr(reg::a0, 0xa0000000u | kBlock2Pc);
	h.SetGpr(reg::a1, ADDIU(reg::v0, reg::zero, 0x1337));
	RunStoreInvalidatesCompiledBlock(h, {
		SW(reg::a1, 0, reg::a0),
		J(kBlock2Pc),
		NOP,
	});
}

TEST(IopSmc, JitConstAddressStoreInvalidatesCompiledBlock)
{
	// Target address materialized in-block via LUI+ORI so constant
	// propagation marks rs const. This drives rpsxStoreGeneric's
	// compile-time-known RAM branch (no runtime region gate emitted) — the
	// store and coverage probe must still fire.
	JitTestHarness h;
	h.SetGpr(reg::a1, ADDIU(reg::v0, reg::zero, 0x1337));
	RunStoreInvalidatesCompiledBlock(h, {
		LUI(reg::a0, static_cast<u16>(kBlock2Pc >> 16)),
		ORI(reg::a0, reg::a0, static_cast<u16>(kBlock2Pc & 0xFFFF)),
		SW(reg::a1, 0, reg::a0),
		J(kBlock2Pc),
		NOP,
	});
}

TEST(IopSmc, JitByteStoreInvalidatesCompiledBlock)
{
	// SB over compiled code: the victim ADDIU's immediate low byte is
	// patched from 0xAD to 0x37 while its high byte is patched by a second
	// SB, turning 0x0BAD into 0x1337. Exercises the Strb fast path's
	// coverage probe.
	JitTestHarness h;
	h.SetGpr(reg::a0, kBlock2Pc);
	h.SetGpr(reg::a1, 0x37);
	h.SetGpr(reg::a2, 0x13);
	RunStoreInvalidatesCompiledBlock(h, {
		SB(reg::a1, 0, reg::a0),             // imm low byte 0xAD → 0x37
		SB(reg::a2, 1, reg::a0),             // imm high byte 0x0B → 0x13
		J(kBlock2Pc),
		NOP,
	});
}

TEST(IopSmc, JitHalfwordStoreInvalidatesCompiledBlock)
{
	// SH over compiled code: the victim ADDIU's imm16 replaced wholesale by
	// a JIT-executed halfword store. Exercises the Strh fast path's probe.
	JitTestHarness h;
	h.SetGpr(reg::a0, kBlock2Pc);
	h.SetGpr(reg::a1, 0x1337);
	RunStoreInvalidatesCompiledBlock(h, {
		SH(reg::a1, 0, reg::a0),             // imm16 0x0BAD → 0x1337
		J(kBlock2Pc),
		NOP,
	});
}

TEST(IopSmc, JitStoreThroughRamMirrorInvalidatesBlockCompiledThere)
{
	// The two mirror tests above use KSEG mirrors, whose only difference from
	// the physical address is a base that HWADDR strips — so every domain in
	// the clear path agrees and they pass either way. This is the *RAM*
	// mirror, which is a different thing entirely.
	//
	// In the default 2MB configuration the IOP's RAM appears four times across
	// the 8MB window: iopMemReset and the recLUT setup both map guest page `i`
	// to physical page `i & 0x1f`. So a block at 0x00214000 shares its bytes
	// AND its BASEBLOCK slots with one at 0x00014000 — and, since the hwLUT
	// collapse in recResetIOP, its HWADDR too: registration, coverage and the
	// clear path all key the canonical 0x14000. Historically HWADDR did NOT
	// collapse, and this same-alias case was the first casualty: the store
	// stub probed the collapsed granule 0x140 while the block's coverage sat
	// at the un-collapsed 0x2140, so the stub read zero and returned without
	// clearing — store and block at the very same guest address.
	ASSERT_EQ(Ps2MemSize::ExposedIopRam, 2u * 1024u * 1024u)
		<< "this test is about mirroring that only exists in the 2MB config";

	constexpr u32 kMirrorBlock2Pc = 0x00200000u + kBlock2Pc;

	JitTestHarness h;
	h.SetGpr(reg::a0, kMirrorBlock2Pc);
	h.SetGpr(reg::a1, ADDIU(reg::v0, reg::zero, 0x1337));
	h.LoadProgramAt(kProgramPc, {
		SW(reg::a1, 0, reg::a0),
		J(kMirrorBlock2Pc),
		NOP,
	}, /*append_jr_ra_term=*/false);
	h.LoadProgramAt(kMirrorBlock2Pc, {
		ADDIU(reg::v0, reg::zero, 0x0BAD),   // original opcode; overwritten
	}, /*append_jr_ra_term=*/true);

	// Compile the victim first, entering it directly at the mirror address.
	h.SetPc(kMirrorBlock2Pc);
	h.Run();
	ASSERT_EQ(h.GetGprInterp(reg::v0), 0x0BADu);

	h.SetPc(kProgramPc);
	h.SetRa(kParkingPc);
	h.RunResume();
	EXPECT_EQ(h.GetGprJit(reg::v0), 0x1337u) << "the JIT store stub probed the "
		"mirror-collapsed granule and missed the block's HWADDR coverage";
	EXPECT_EQ(h.GetGprInterp(reg::v0), 0x1337u);
}

// The three tests below pin CROSS-alias SMC: the store and the compiled block
// name *different* mirrors of the same physical RAM. The recLUT shares the
// BASEBLOCK slots across the four RAM mirrors (guest page i maps physical page
// i & 0x1f), so a block compiled at one alias stays dispatchable through every
// other — which means the clear path must find it from every other, too. The
// shuffle suite found this for real: IopIrxHle leaves a block compiled at
// canonical 0x14000, and JitStoreThroughRamMirrorInvalidatesBlockCompiledThere
// then loads its victim program through the 0x214000 mirror; the C clear keyed
// on the un-collapsed address missed the stale block and the JIT executed the
// IRX test's code. These are the deterministic forms.

TEST(IopSmc, CStoreThroughRamMirrorInvalidatesBlockAtCanonicalAddress)
{
	ASSERT_EQ(Ps2MemSize::ExposedIopRam, 2u * 1024u * 1024u)
		<< "this test is about mirroring that only exists in the 2MB config";

	constexpr u32 kMirrorBlock2Pc = 0x00200000u + kBlock2Pc;

	JitTestHarness h;
	h.LoadProgramAt(kBlock2Pc, {
		ADDIU(reg::v0, reg::zero, 0x0BAD),   // original opcode; overwritten
	}, /*append_jr_ra_term=*/true);
	h.SetPc(kBlock2Pc);
	h.Run();
	ASSERT_EQ(h.GetGprInterp(reg::v0), 0x0BADu);

	// C-path store through the +2MB mirror: same physical word the block was
	// compiled from, different guest alias.
	iopMemWrite32(kMirrorBlock2Pc, ADDIU(reg::v0, reg::zero, 0x1337));

	h.SetPc(kBlock2Pc);
	h.SetRa(kParkingPc);
	h.RunResume();
	EXPECT_EQ(h.GetGprJit(reg::v0), 0x1337u);
	EXPECT_EQ(h.GetGprInterp(reg::v0), 0x1337u);
}

TEST(IopSmc, CStoreAtCanonicalAddressInvalidatesBlockCompiledAtMirror)
{
	// Reverse orientation: the block is compiled while executing at the
	// mirror alias, the new code is stored at the canonical address.
	ASSERT_EQ(Ps2MemSize::ExposedIopRam, 2u * 1024u * 1024u)
		<< "this test is about mirroring that only exists in the 2MB config";

	constexpr u32 kMirrorBlock2Pc = 0x00200000u + kBlock2Pc;

	JitTestHarness h;
	h.LoadProgramAt(kMirrorBlock2Pc, {
		ADDIU(reg::v0, reg::zero, 0x0BAD),   // original opcode; overwritten
	}, /*append_jr_ra_term=*/true);
	h.SetPc(kMirrorBlock2Pc);
	h.Run();
	ASSERT_EQ(h.GetGprInterp(reg::v0), 0x0BADu);

	iopMemWrite32(kBlock2Pc, ADDIU(reg::v0, reg::zero, 0x1337));

	h.SetPc(kMirrorBlock2Pc);
	h.SetRa(kParkingPc);
	h.RunResume();
	EXPECT_EQ(h.GetGprJit(reg::v0), 0x1337u);
	EXPECT_EQ(h.GetGprInterp(reg::v0), 0x1337u);
}

TEST(IopSmc, JitStoreThroughRamMirrorInvalidatesBlockAtCanonicalAddress)
{
	// Same cross-alias geometry as the C-path test above, but the store is a
	// guest SW compiled by the JIT, so it exercises the store stub's coverage
	// probe rather than iopMemWrite32.
	ASSERT_EQ(Ps2MemSize::ExposedIopRam, 2u * 1024u * 1024u)
		<< "this test is about mirroring that only exists in the 2MB config";

	constexpr u32 kMirrorBlock2Pc = 0x00200000u + kBlock2Pc;

	JitTestHarness h;
	h.SetGpr(reg::a0, kMirrorBlock2Pc);
	h.SetGpr(reg::a1, ADDIU(reg::v0, reg::zero, 0x1337));
	h.LoadProgramAt(kProgramPc, {
		SW(reg::a1, 0, reg::a0),             // store through the mirror alias
		J(kBlock2Pc),                        // enter through the canonical one
		NOP,
	}, /*append_jr_ra_term=*/false);
	h.LoadProgramAt(kBlock2Pc, {
		ADDIU(reg::v0, reg::zero, 0x0BAD),   // original opcode; overwritten
	}, /*append_jr_ra_term=*/true);

	// Compile the victim first at its canonical address.
	h.SetPc(kBlock2Pc);
	h.Run();
	ASSERT_EQ(h.GetGprInterp(reg::v0), 0x0BADu);

	h.SetPc(kProgramPc);
	h.SetRa(kParkingPc);
	h.RunResume();
	EXPECT_EQ(h.GetGprJit(reg::v0), 0x1337u);
	EXPECT_EQ(h.GetGprInterp(reg::v0), 0x1337u);
}

TEST(IopSmc, JitStoreToUnmappedLowRegionIsDropped)
{
	// 0x00900000 has bit 28 clear but no WLUT mapping — iopMemWrite32 drops
	// the store. A fast path gated on bit 28 alone (lrps2-style) would alias
	// it into RAM at 0x00100000 (addr & 0x1FFFFF). Track the alias target so
	// the JIT-vs-interp diff catches any stray write.
	JitTestHarness h;
	iopMemWrite32(0x00100000, 0x5AFE5AFEu); // sentinel at the RAM alias
	h.TrackMemWindow(0x00100000, 4);
	h.SetGpr(reg::a0, 0x00900000u);
	h.SetGpr(reg::a1, 0xDEADBEEFu);
	h.LoadProgramAt(kProgramPc, {
		SW(reg::a1, 0, reg::a0),
	}, /*append_jr_ra_term=*/true);
	h.Run();
	EXPECT_EQ(iopMemRead32(0x00100000), 0x5AFE5AFEu);
}

TEST(IopSmc, JitStoreWithCacheIsolatedIsSwallowed)
{
	// BIOS-style cache isolation: with CP0 Status.IsC (bit 16) set, RAM
	// stores are swallowed — no memory write, no SMC clear. Block 2 must
	// keep executing its original opcode and RAM must be unmodified.
	JitTestHarness h;
	constexpr u32 kOldInstr = ADDIU(reg::v0, reg::zero, 0x0BAD);
	h.SetGpr(reg::a0, kBlock2Pc);
	h.SetGpr(reg::a1, ADDIU(reg::v0, reg::zero, 0x1337));
	h.LoadProgramAt(kProgramPc, {
		SW(reg::a1, 0, reg::a0),
		J(kBlock2Pc),
		NOP,
	}, /*append_jr_ra_term=*/false);
	h.LoadProgramAt(kBlock2Pc, {
		kOldInstr,
	}, /*append_jr_ra_term=*/true);
	psxRegs.CP0.n.Status |= 0x10000;
	h.Run();
	psxRegs.CP0.n.Status &= ~0x10000u;
	EXPECT_EQ(h.GetGprInterp(reg::v0), 0x0BADu);
	EXPECT_EQ(iopMemRead32(kBlock2Pc), kOldInstr);
}

TEST(IopSmc, OverwriteLastWordOfBlockBeforeTerminator)
{
	// Edge case: write at the exact last instruction of a block's body
	// (just before the `jr ra; nop` terminator). The entire block should
	// re-compile with the new instruction, without the terminator being
	// disturbed. Regression coverage for the LUT-fnptr early-exit in
	// psxRecClearMem (mid-block words still hold iopJITCompile so a
	// fnptr-based check would silently leak the SMC through to stale
	// compiled code).
	JitTestHarness h;
	h.LoadProgram({
		ADDIU(reg::t0, reg::zero, 10),
		ADDIU(reg::t1, reg::zero, 20),
		ADDU(reg::v0, reg::t0, reg::t1),         // last body word: v0 = 30
	});
	h.Run();
	ASSERT_EQ(h.GetGprInterp(reg::v0), 30u);

	// The 3rd body word sits at kProgramPc + 8. Replace with ADDU that
	// sums t0+t1 and leaves it in v1 instead.
	iopMemWrite32(kProgramPc + 8, ADDU(reg::v1, reg::t0, reg::t1));
	h.SetPc(kProgramPc);
	h.SetRa(kParkingPc);
	h.SetGpr(reg::v0, 0xDEAD);   // sentinel — should stay 0xDEAD since the
	                              // new opcode writes v1, not v0.
	h.SetGpr(reg::v1, 0);
	h.RunResume();
	EXPECT_EQ(h.GetGprInterp(reg::v1), 30u);
	EXPECT_EQ(h.GetGprInterp(reg::v0), 0xDEADu);
}

TEST(IopSmc, ClearScansPastNonOverlappingNeighborToStraddlerBelow)
{
	// psxRecClearMem walks DOWN from the block containing the written word to
	// pick up straddlers that start below it. recBlocks is ordered by startpc,
	// NOT by end address, so stopping at the first block that ends before the
	// write is unsound: a longer block lower down can jump clean over a short
	// one and still cover the write. The scan quits before it is ever examined,
	// the straddler is neither removed nor LUT-reset, and it keeps executing
	// stale code. (Upstream x86 carries the same stop — iR3000A.cpp — and it
	// is the IOP half of the same 2009 commit, 801d71f7f0, that put the
	// matching stop in the EE.)
	//
	// Geometry, built by compile order (block ends are set by the boundary
	// scan in psxRecRecompile):
	//
	//   A = [S,      S+0x48)   long — S to the `jr ra` terminator
	//   B = [S+0x10, S+0x20)   short — truncated against H's compiled head
	//   H = [S+0x20, S+0x48)
	//
	// A must compile FIRST (nothing above it to truncate against), then H,
	// then B — B's scan stops at H because H's LUT slot no longer holds
	// iopJITCompile. That is the only way to get a block that both starts
	// inside A and ends before A does.
	//
	// The write lands at S+0x30: inside A, inside H, and past B's end. The
	// downward walk starts at H, sees B ending at S+0x20 <= S+0x30, and stops
	// — never reaching A.
	JitTestHarness h;
	constexpr u32 kS = kProgramPc;
	constexpr u32 kU = kProgramPc + 0x10; // B's entry
	constexpr u32 kH = kProgramPc + 0x20; // H's entry
	constexpr u32 kP = kProgramPc + 0x30; // the word we overwrite

	// Straight-line body — no branches before the terminator, or A would end
	// early and the geometry collapses.
	h.LoadProgramAt(kS, {
		ADDIU(reg::v0, reg::zero, 1),   // S+0x00  A entry
		NOP, NOP, NOP,
		ADDIU(reg::a0, reg::zero, 4),   // S+0x10  B entry
		NOP, NOP, NOP,
		ADDIU(reg::a1, reg::zero, 8),   // S+0x20  H entry
		NOP, NOP, NOP,
		ADDIU(reg::v1, reg::zero, 0x11),// S+0x30  overwritten below
		NOP, NOP, NOP,
		JR(reg::ra),                    // S+0x40
		NOP,                            // S+0x44  delay slot; A ends at S+0x48
	}, /*append_jr_ra_term=*/false);

	// 1) A — enters at kS, runs to the terminator.
	h.Run();
	ASSERT_EQ(h.GetGprInterp(reg::v0), 1u);
	ASSERT_EQ(h.GetGprInterp(reg::v1), 0x11u);

	// 2) H — mid-A, so its LUT slot is still iopJITCompile and it compiles
	//    as its own block running to the same terminator.
	h.SetPc(kH);
	h.SetRa(kParkingPc);
	h.RunResume();
	ASSERT_EQ(h.GetGprInterp(reg::a1), 8u);

	// 3) B — its scan now hits H's compiled head and truncates there, so B
	//    ends at S+0x20 and falls through into H.
	h.SetPc(kU);
	h.SetRa(kParkingPc);
	h.RunResume();
	ASSERT_EQ(h.GetGprInterp(reg::a0), 4u);

	// The SMC write: inside A, past B's end.
	iopMemWrite32(kP, ADDIU(reg::v1, reg::zero, 0x22));

	// Re-enter at A. If the walk stopped at B, A is still cached with the old
	// 0x11 baked in — the JIT returns 0x11 while the interpreter reads the
	// patched word and returns 0x22, so DiffJitVsInterp fires as well.
	h.SetGpr(reg::v1, 0xDEAD);
	h.SetPc(kS);
	h.SetRa(kParkingPc);
	h.RunResume();
	EXPECT_EQ(h.GetGprJit(reg::v1), 0x22u) << "block A executed stale code — "
		"the downward walk in psxRecClearMem stopped at the short block B";
	EXPECT_EQ(h.GetGprInterp(reg::v1), 0x22u);
}

TEST(IopSmc, ClearFindsStraddlerOnThePreviousGuestPage)
{
	// The same geometry as ClearScansPastNonOverlappingNeighborToStraddlerBelow,
	// moved so that A starts on one 4 KiB guest page and B, H and the written
	// word sit on the next. recBlocks keeps one bucket of blocks per guest
	// page, so the downward walk has to step from B back across the page
	// boundary to reach A.
	JitTestHarness h;
	constexpr u32 kS = kProgramPc + 0x1000 - 0x10; // A's entry, 0x10 below the page boundary
	constexpr u32 kU = kS + 0x10;                  // B's entry, first word of the next page
	constexpr u32 kH = kS + 0x20;                  // H's entry
	constexpr u32 kP = kS + 0x30;                  // the word we overwrite
	static_assert((kS >> 12) + 1 == (kU >> 12) && (kU & 0xFFF) == 0);

	h.LoadProgramAt(kS, {
		ADDIU(reg::v0, reg::zero, 1),   // S+0x00  A entry
		NOP, NOP, NOP,
		ADDIU(reg::a0, reg::zero, 4),   // S+0x10  B entry
		NOP, NOP, NOP,
		ADDIU(reg::a1, reg::zero, 8),   // S+0x20  H entry
		NOP, NOP, NOP,
		ADDIU(reg::v1, reg::zero, 0x11),// S+0x30  overwritten below
		NOP, NOP, NOP,
		JR(reg::ra),                    // S+0x40
		NOP,                            // S+0x44  delay slot; A ends at S+0x48
	}, /*append_jr_ra_term=*/false);

	h.SetPc(kS);
	h.Run();
	ASSERT_EQ(h.GetGprInterp(reg::v0), 1u);
	ASSERT_EQ(h.GetGprInterp(reg::v1), 0x11u);

	h.SetPc(kH);
	h.SetRa(kParkingPc);
	h.RunResume();
	ASSERT_EQ(h.GetGprInterp(reg::a1), 8u);

	h.SetPc(kU);
	h.SetRa(kParkingPc);
	h.RunResume();
	ASSERT_EQ(h.GetGprInterp(reg::a0), 4u);

	iopMemWrite32(kP, ADDIU(reg::v1, reg::zero, 0x22));

	h.SetGpr(reg::v1, 0xDEAD);
	h.SetPc(kS);
	h.SetRa(kParkingPc);
	h.RunResume();
	EXPECT_EQ(h.GetGprJit(reg::v1), 0x22u) << "block A executed stale code — "
		"the downward walk in psxRecClearMem did not cross back to the previous page";
	EXPECT_EQ(h.GetGprInterp(reg::v1), 0x22u);
}
