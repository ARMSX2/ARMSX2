// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// The EE cached interpreter: what drops a block or changes how it runs, besides its own stores.

#include "harness/EeInterpTestHarness.h"

#include "Cache.h"
#include "Config.h"
#include "Memory.h"
#include "R5900.h"
#include "VMManager.h"
#include "common/FPControl.h"
#include "common/ScopedGuard.h"
#include "no-jit-improvements.h"
#include "vtlb.h"

#include <gtest/gtest.h>

#include <cstring>
#include <vector>

using namespace recompiler_tests;
using namespace mips;
using namespace mips::ee;

TEST(EeInterpBlocks, ResetAndShutdownDropTheCyclesOfAnOpenBlock)
{
	const ScopedInterpCacheEnv env;
	constexpr u32 kAluPc = kProgPc;
	constexpr u32 kBranchPc = kProgPc + 0x100u;

	std::vector<u32> alu(32, ADDIU(reg::t0, reg::t0, 1));
	LoadWords(kAluPc, alu);
	LoadWords(kBranchPc, {BEQ(reg::zero, reg::zero, 1), NOP, NOP});

	// What one branch costs when nothing is left over.
	intCpu.Reset();
	DrainBlockCycles();
	ResetAndSeedBase(kBranchPc);
	const u64 clean_start = cpuRegs.cycle;
	intCpu.Step();
	const u64 clean_delta = cpuRegs.cycle - clean_start;
	ASSERT_GT(clean_delta, 0u);

	auto dirty_block_cycles = [&]() {
		ResetAndSeedBase(kAluPc);
		for (u32 i = 0; i < 32; ++i)
			intCpu.Step();
	};

	dirty_block_cycles();
	intCpu.Reset();
	ResetAndSeedBase(kBranchPc);
	const u64 reset_start = cpuRegs.cycle;
	intCpu.Step();
	EXPECT_EQ(cpuRegs.cycle - reset_start, clean_delta) << "intReset leaked stale cpuBlockCycles";

	dirty_block_cycles();
	intCpu.Shutdown();
	ResetAndSeedBase(kBranchPc);
	const u64 shutdown_start = cpuRegs.cycle;
	intCpu.Step();
	EXPECT_EQ(cpuRegs.cycle - shutdown_start, clean_delta) << "intShutdown leaked stale cpuBlockCycles";
}

// Two blocks whose pcs hash alike each keep their header, and a run that meets the end of the headers starts over.
TEST(EeInterpBlocks, BlockHeadersNeverEvictEachOtherAndRunOutCleanly)
{
	const ScopedInterpCacheEnv env;
	constexpr u32 kBlockB = 0x10100u;
	constexpr u32 kBlockC = kBlockB ^ 0x100010u;
	const std::vector<u32> prog = {
		ADDIU(reg::t0, reg::zero, 100),      // 0
		J(kBlockB),                          // 1: lap head
		NOP,                                 // 2
		ADDIU(reg::t0, reg::t0, -1),         // 3: back from C
		BNE(reg::t0, reg::zero, Off(4, 1)),  // 4
		NOP,                                 // 5
		MFC0(reg::t7, kCp0Count),            // 6
		JR(reg::ra),                         // 7
		NOP,                                 // 8
	};
	const auto load = [&]() {
		LoadWords(kBlockB, {ADDIU(reg::s0, reg::s0, 1), J(kBlockC), NOP});
		LoadWords(kBlockC, {ADDIU(reg::s1, reg::s1, 1), J(kProgPc + 4u * 3u), NOP});
	};
	u64 builds = NoJITImprovements::GetBlockBuildCountForTest();
	RunAndCompare(kProgPc, prog, {}, load);
	EXPECT_LT(NoJITImprovements::GetBlockBuildCountForTest() - builds, 20u) << "B and C rebuild each other";

	// Small blocks take all headers but a few, so the program's own blocks no longer fit.
	constexpr u32 kSmall = 0x00400000u;
	constexpr u32 kSmallBlocks = NoJITImprovements::BLOCK_CACHE_SIZE - 4u;
	u8* const ram = &eeMem->Main[kSmall];
	const std::vector<u8> saved(ram, ram + 8u * kSmallBlocks);
	for (u32 i = 0; i < kSmallBlocks; ++i)
		memWrite32(kSmall + 8u * i, JR(reg::ra));
	for (u32 i = 0; i < kSmallBlocks; ++i)
		memWrite32(kSmall + 8u * i + 4u, NOP);
	builds = NoJITImprovements::GetBlockBuildCountForTest();
	const RunResult res = RunAndCompare(kProgPc, prog, {}, [&]() {
		load();
		for (u32 i = 0; i < kSmallBlocks; ++i)
			ASSERT_NE(NoJITImprovements::LookupOrBuildEEBlock(kSmall + 8u * i), nullptr);
	});
	EXPECT_GT(NoJITImprovements::GetBlockBuildCountForTest() - builds, 3u * kSmallBlocks);
	EXPECT_EQ(res.warm.regs.GPR.n.s1.UL[0], 100u);
	std::memcpy(ram, saved.data(), saved.size());
	intCpu.Reset();
}

TEST(EeInterpBlocks, StoresThroughAMirrorDropTheBlock)
{
	const ScopedInterpCacheEnv env;

	// The BIOS would map the uncached mirror at 0x20000000.
	vtlb_VMap(0x20000000u | kProgPc, kProgPc, 0x1000);
	const ScopedGuard unmap = [] { vtlb_VMapUnmap(0x20000000u | kProgPc, 0x1000); };

	const std::vector<u32> base_prog = {
		ADDIU(reg::v0, reg::zero, 1),
		JR(reg::ra),
		NOP,
	};

	u32 val = 10;
	for (const u32 alias : {0x20000000u, 0x80000000u, 0xA0000000u})
	{
		LoadWords(kProgPc, base_prog);
		intCpu.Reset();
		EXPECT_EQ(RunCachedAndReturnV0(kProgPc), 1u);

		++val;
		memWrite32(alias | kProgPc, ADDIU(reg::v0, reg::zero, static_cast<s16>(val)));
		EXPECT_EQ(RunCachedAndReturnV0(kProgPc), val) << "alias=0x" << std::hex << alias;
	}

	// The same from a store that the EE runs.
	const u32 kPatcherPc = 0x00011000;
	const u32 patched_word = ADDIU(reg::v0, reg::zero, 99);
	const std::vector<u32> patcher = {
		LUI(reg::a0, (0xA0000000u | kProgPc) >> 16),
		LUI(reg::t0, patched_word >> 16),
		ORI(reg::t0, reg::t0, patched_word & 0xFFFF),
		SW(reg::t0, 0, reg::a0),
		J(kProgPc),
		NOP,
	};
	LoadWords(kProgPc, base_prog);
	LoadWords(kPatcherPc, patcher);
	intCpu.Reset();
	EXPECT_EQ(RunCachedAndReturnV0(kProgPc), 1u);
	EXPECT_EQ(RunCachedAndReturnV0(kPatcherPc), 99u);
}

TEST(EeInterpBlocks, WritesFromTheHostDropTheBlock)
{
	const ScopedInterpCacheEnv env;

	const std::vector<u32> base_prog = {
		ADDIU(reg::v0, reg::zero, 10),
		JR(reg::ra),
		NOP,
	};
	LoadWords(kProgPc, base_prog);
	intCpu.Reset();
	EXPECT_EQ(RunCachedAndReturnV0(kProgPc), 10u);

	// A DMA writes the memory itself and reports the range.
	const u32 word20 = ADDIU(reg::v0, reg::zero, 20);
	std::memcpy(&eeMem->Main[kProgPc], &word20, sizeof(word20));
	NoJITImprovements::InvalidateHostRange(&eeMem->Main[kProgPc], sizeof(word20));
	EXPECT_EQ(RunCachedAndReturnV0(kProgPc), 20u);

	const u32 word30 = ADDIU(reg::v0, reg::zero, 30);
	EXPECT_TRUE(vtlb_ramWrite<mem32_t>(kProgPc, word30));
	EXPECT_EQ(RunCachedAndReturnV0(kProgPc), 30u);

	const u32 word40 = ADDIU(reg::v0, reg::zero, 40);
	EXPECT_TRUE(vtlb_memSafeWriteBytes(kProgPc, &word40, sizeof(word40)));
	EXPECT_EQ(RunCachedAndReturnV0(kProgPc), 40u);
}

TEST(EeInterpBlocks, AFullPoolStartsOver)
{
	const ScopedInterpCacheEnv env;
	std::vector<u32> prog;
	prog.reserve(40);
	for (u32 i = 0; i < 38; ++i)
		prog.push_back(ADDIU(reg::v0, reg::v0, 1));
	prog.push_back(JR(reg::ra));
	prog.push_back(NOP);

	LoadWords(kProgPc, prog);
	intCpu.Reset();

	// More words than the pool holds. Each pass changes the first word, so the block cannot be kept and every
	// lookup builds.
	for (u32 iter = 0; iter < NoJITImprovements::POOL_CAPACITY / 30; ++iter)
	{
		memWrite32(kProgPc, ADDIU(reg::v0, reg::v0, static_cast<s16>(1 + (iter & 1))));
		NoJITImprovements::InvalidateHostRange(&eeMem->Main[kProgPc], sizeof(u32));
		const u64 builds = NoJITImprovements::GetBlockBuildCountForTest();
		const auto* const blk = NoJITImprovements::LookupOrBuildEEBlock(kProgPc);
		ASSERT_NE(blk, nullptr);
		ASSERT_EQ(blk->instruction_count, 39u);
		ASSERT_EQ(NoJITImprovements::GetBlockBuildCountForTest(), builds + 1);
	}
	memWrite32(kProgPc, prog[0]);

	EXPECT_EQ(RunCachedAndReturnV0(kProgPc), 38u);
}

TEST(EeInterpBlocks, DataStoreOnACodePageKeepsTheBlock)
{
	const ScopedInterpCacheEnv env;
	static_assert((kProgPc & 0xFFFu) == 0);
	const std::vector<u32> prog = {
		ADDIU(reg::v0, reg::v0, 1),
		JR(reg::ra),
		NOP,
	};
	LoadWords(kProgPc, prog);
	intCpu.Reset();

	const auto* const blk = NoJITImprovements::LookupOrBuildEEBlock(kProgPc);
	ASSERT_NE(blk, nullptr);
	const u64 builds = NoJITImprovements::GetBlockBuildCountForTest();

	// Beside the block's last word and further on, both twice, so the second store lands after the page is watched again.
	for (const u32 offset : {0x00Cu, 0x00Cu, 0xF00u, 0xF00u})
	{
		memWrite32(kProgPc + offset, 0x12345678u);
		EXPECT_EQ(NoJITImprovements::LookupOrBuildEEBlock(kProgPc), blk);
		EXPECT_EQ(NoJITImprovements::GetBlockBuildCountForTest(), builds) << "a data store rebuilt the block";
	}

	// A store to an instruction word still rebuilds, and the new code runs.
	const std::vector<u32> patched = {ADDIU(reg::v0, reg::v0, 5), JR(reg::ra), NOP};
	memWrite32(kProgPc, patched[0]);
	const auto* const rebuilt = NoJITImprovements::LookupOrBuildEEBlock(kProgPc);
	ASSERT_NE(rebuilt, nullptr);
	EXPECT_EQ(NoJITImprovements::GetBlockBuildCountForTest(), builds + 1);
	EXPECT_EQ(NoJITImprovements::g_ee_pool_code[rebuilt->pool_offset], patched[0]);
	const RunResult res = RunAndCompare(kProgPc, patched);
	EXPECT_EQ(res.warm.regs.GPR.n.v0.UL[0], 5u);
}

// The event test of a branch not taken writes the branch's delay slot, which is on the next page.
TEST(EeInterpBlocks, EventWritesTheDelaySlotOnTheNextPage)
{
	const ScopedInterpCacheEnv env;
	static constexpr u32 kBranch = 1023;
	static constexpr u32 kSlotPc = kProgPc + (kBranch + 1) * 4;
	static u32 s_tests_at_slot;
	std::vector<u32> prog(kBranch, NOP);
	prog[0] = DADDU(reg::k1, reg::ra, reg::zero);
	prog[1] = ADDIU(reg::s0, reg::zero, 5);
	prog[2] = J(kProgPc + (kBranch - 1) * 4);
	prog.insert(prog.end(), {BNE(reg::zero, reg::zero, 10), ADDIU(reg::v0, reg::v0, 1), ADDIU(reg::s0, reg::s0, -1),
		BNE(reg::s0, reg::zero, Off(kBranch + 3, kBranch - 1)), NOP, JR(reg::k1), NOP});

	const CpuEventTestFn saved = g_eventTestShared;
	g_eventTestShared = [] {
		if (cpuRegs.pc == kSlotPc && ++s_tests_at_slot == 2)
			memWrite32(kSlotPc, ADDIU(reg::v0, reg::v0, 0x100));
		cpuRegs.nextEventCycle = cpuRegs.cycle;
	};
	const RunResult res = RunAndCompare(kProgPc, prog, {}, [&] {
		s_tests_at_slot = 0;
		memWrite32(kSlotPc, prog[kBranch + 1]);
	});
	g_eventTestShared = saved;
	EXPECT_EQ(res.warm.regs.GPR.n.v0.UL[0], 0x401u);
}

// A return on the last word of a page. The page after it is mapped elsewhere in RAM, so the delay slot is not the word
// behind the return there, and it changes between two calls.
TEST(EeInterpBlocks, DelaySlotOnANextPageMappedElsewhere)
{
	const ScopedInterpCacheEnv env;
	static constexpr u32 kNext = 0x00081000;
	const u32 old_word = ADDIU(reg::v0, reg::v0, 1), new_word = ADDIU(reg::v0, reg::v0, 0x100);
	vtlb_VMap(kNext, 0x000A0000, 0x1000);
	RunAndCompare(kProgPc, {DADDU(reg::k1, reg::ra, reg::zero), LUI(reg::a0, kNext >> 16), ORI(reg::a0, reg::a0, kNext & 0xFFFF),
		LUI(reg::a1, new_word >> 16), ORI(reg::a1, reg::a1, new_word & 0xFFFF), JAL(kNext - 4), NOP, JAL(kNext - 4), NOP,
		SW(reg::a1, 0, reg::a0), JAL(kNext - 4), NOP, JR(reg::k1), NOP}, {}, [&] {
			memWrite32(kNext - 4, JR(reg::ra));
			std::memcpy(&eeMem->Main[kNext], &old_word, sizeof(old_word));
			memWrite32(kNext, old_word);
		});
	vtlb_VMap(kNext, kNext, 0x1000);
}

TEST(EeInterpBlocks, RemappingAPageDropsItsBlocks)
{
	const ScopedInterpCacheEnv env;

	constexpr u32 kVirtPage = 0x00080000;
	constexpr u32 kPhysA = 0x00080000;
	constexpr u32 kPhysB = 0x00081000;
	constexpr u32 kPhysC = 0x00082000;

	const ScopedGuard restore = [] { vtlb_VMap(kVirtPage, kVirtPage, 0x1000); };

	auto write_prog = [](u32 phys_addr, s16 imm) {
		const u32 words[3] = {ADDIU(reg::v0, reg::zero, imm), JR(reg::ra), NOP};
		std::memcpy(&eeMem->Main[phys_addr], words, sizeof(words));
	};
	write_prog(kPhysA, 0x1111);
	write_prog(kPhysB, 0x2222);
	write_prog(kPhysC, 0x3333);

	vtlb_VMap(kVirtPage, kPhysA, 0x1000);
	intCpu.Reset();
	EXPECT_EQ(RunCachedAndReturnV0(kVirtPage), 0x1111u);

	vtlb_VMap(kVirtPage, kPhysB, 0x1000);
	EXPECT_EQ(RunCachedAndReturnV0(kVirtPage), 0x2222u);

	vtlb_VMapBuffer(kVirtPage, &eeMem->Main[kPhysC], 0x1000);
	EXPECT_EQ(RunCachedAndReturnV0(kVirtPage), 0x3333u);
}

TEST(EeInterpBlocks, LoadsAndStoresUseTheEmulatedDataCache)
{
	const ScopedInterpCacheEnv env;
	EmuConfig.Cpu.Recompiler.EnableEECache = true;

	const ScopedGuard restore = [tlbs = cachedTlbs, config = cpuRegs.CP0.n.Config] {
		resetCache();
		cachedTlbs = tlbs;
		cpuRegs.CP0.n.Config = config;
	};

	// The data cache is on (Config bit 16) and a cached TLB entry covers kScratch.
	cpuRegs.CP0.n.Config |= 0x10000u;
	std::memset(&cachedTlbs, 0, sizeof(cachedTlbs));
	cachedTlbs.count = 1;
	cachedTlbs.PFN0s[0] = kScratch;
	cachedTlbs.PFN1s[0] = kScratch + 0x1000u;
	cachedTlbs.PageMasks[0] = 0xFFFu;
	cachedTlbs.CacheEnabled0[0] = ~0u;
	cachedTlbs.CacheEnabled1[0] = 0u;

	// A write stays in the cache and leaves the RAM as it was, until the cache is written back.
	const auto check = [](u32 addr, auto old_value, auto value, auto write, auto read) {
		SCOPED_TRACE(::testing::Message() << sizeof(value) * 8 << " bits");
		u8* const ram = &eeMem->Main[addr];
		std::memcpy(ram, &old_value, sizeof(old_value));
		resetCache();
		write(addr, value);
		EXPECT_EQ(std::memcmp(ram, &old_value, sizeof(value)), 0) << "the write went past the cache into the RAM";
		EXPECT_TRUE(read(addr) == value) << "the read went past the cache";
		writebackCache();
		EXPECT_EQ(std::memcmp(ram, &value, sizeof(value)), 0);
	};
	const auto read128 = [](u32 addr) {
		alignas(16) u128 value;
		memRead128(addr, &value);
		return value;
	};
	alignas(16) const u128 old_quad = u128::From64(0x0102030405060708u), quad = u128::From64(0xFEEDFACE2468ACE0u);
	check(kScratch, u8{0x11}, u8{0x99}, [](u32 a, u8 v) { memWrite8(a, v); }, [](u32 a) { return memRead8(a); });
	check(kScratch, u16{0x1122}, u16{0x9944}, [](u32 a, u16 v) { memWrite16(a, v); }, [](u32 a) { return memRead16(a); });
	check(kScratch, 0x11223344u, 0xCAFEBABEu, [](u32 a, u32 v) { memWrite32(a, v); }, [](u32 a) { return memRead32(a); });
	check(kScratch, u64{0x1020304050607080}, u64{0xAABBCCDDEEFF0011}, [](u32 a, u64 v) { memWrite64(a, v); },
		[](u32 a) { return memRead64(a); });
	check(kScratch, old_quad, quad, [](u32 a, const u128& v) { memWrite128(a, v); }, read128);

	// Without the emulated cache a write goes to the RAM at once.
	resetCache();
	EmuConfig.Cpu.Recompiler.EnableEECache = false;
	memWrite32(kScratch, 0x12345678u);
	u32 ram32;
	std::memcpy(&ram32, &eeMem->Main[kScratch], sizeof(ram32));
	EXPECT_EQ(ram32, 0x12345678u);
}

TEST(EeInterpBlocks, SkipMpegHackWorksInBothInterpreters)
{
	const ScopedInterpCacheEnv env;
	const ScopedGuard restore = [saved = EmuConfig.Gamefixes.SkipMPEGHack] { EmuConfig.Gamefixes.SkipMPEGHack = saved; };

	constexpr u32 kFnPc = kProgPc + 0x100u;
	constexpr u32 kFlagPtr = kScratch + 0x80u;
	constexpr u32 kNaturalV0 = 0x0EADBEEFu;
	constexpr u64 kT0Sentinel = UINT64_C(0xCAFEBABEDEADBEEF);

	LoadWords(kFnPc, {
		LW(reg::t0, 0x40, reg::a0),
		JR(reg::ra),
		LW(reg::v0, 0, reg::t0),
	});
	// Almost the same function, which must never be skipped.
	constexpr u32 kNearMissPc = kProgPc + 0x200u;
	LoadWords(kNearMissPc, {
		LW(reg::t0, 0x44, reg::a0),
		JR(reg::ra),
		LW(reg::v0, 0, reg::t0),
	});
	constexpr u32 kCallerPc = kProgPc;
	LoadWords(kCallerPc, {
		JAL(kFnPc),
		NOP,
		JR(reg::k0),
		NOP,
	});

	auto seed = [&](u32 entry, u32 a0_val) {
		ResetAndSeedBase(entry);
		memWrite32(kScratch + 0x40u, kFlagPtr);
		memWrite32(kScratch + 0x44u, kFlagPtr);
		memWrite32(kFlagPtr, kNaturalV0);
		cpuRegs.GPR.n.a0.UD[0] = a0_val;
		cpuRegs.GPR.n.t0.UD[0] = kT0Sentinel;
		cpuRegs.GPR.n.v0.UD[0] = 0;
		cpuRegs.GPR.n.k0.UD[0] = kParkingPc;
	};

	auto run_step = [&](u32 entry, u32 a0_val) {
		seed(entry, a0_val);
		for (u32 i = 0; i < 64 && cpuRegs.pc != kParkingPc; ++i)
			intCpu.Step();
		EXPECT_EQ(cpuRegs.pc, kParkingPc);
	};

	auto run_cached = [&](u32 entry, u32 a0_val) {
		seed(entry, a0_val);
		const u64 iters = intEeExecuteCachedForTest(kParkingPc, 64);
		EXPECT_LT(iters, 64u);
		EXPECT_EQ(cpuRegs.pc, kParkingPc);
	};

	// Off: the function runs.
	intCpu.Reset();
	EmuConfig.Gamefixes.SkipMPEGHack = false;
	run_step(kFnPc, kScratch);
	EXPECT_EQ(cpuRegs.GPR.n.v0.UD[0], static_cast<u64>(kNaturalV0));
	EXPECT_EQ(cpuRegs.GPR.n.t0.UL[0], kFlagPtr);

	run_cached(kCallerPc, kScratch);
	EXPECT_EQ(cpuRegs.GPR.n.v0.UD[0], static_cast<u64>(kNaturalV0));
	EXPECT_EQ(cpuRegs.GPR.n.t0.UL[0], kFlagPtr);

	// On, without a reset of the CPU: the function returns 1 and never reads through a0, which is unmapped here.
	EmuConfig.Gamefixes.SkipMPEGHack = true;
	run_step(kFnPc, kUnmapped);
	EXPECT_EQ(cpuRegs.GPR.n.v0.UD[0], 1u);
	EXPECT_EQ(cpuRegs.GPR.n.t0.UD[0], kT0Sentinel);

	run_cached(kCallerPc, kUnmapped);
	EXPECT_EQ(cpuRegs.GPR.n.v0.UD[0], 1u);
	EXPECT_EQ(cpuRegs.GPR.n.t0.UD[0], kT0Sentinel);

	run_cached(kFnPc, kUnmapped);
	EXPECT_EQ(cpuRegs.GPR.n.v0.UD[0], 1u);
	EXPECT_EQ(cpuRegs.GPR.n.t0.UD[0], kT0Sentinel);

	run_step(kNearMissPc, kScratch);
	EXPECT_EQ(cpuRegs.GPR.n.v0.UD[0], static_cast<u64>(kNaturalV0));
	run_cached(kNearMissPc, kScratch);
	EXPECT_EQ(cpuRegs.GPR.n.v0.UD[0], static_cast<u64>(kNaturalV0));

	// Off again, also without a reset.
	EmuConfig.Gamefixes.SkipMPEGHack = false;
	run_cached(kCallerPc, kScratch);
	EXPECT_EQ(cpuRegs.GPR.n.v0.UD[0], static_cast<u64>(kNaturalV0));
	EXPECT_EQ(cpuRegs.GPR.n.t0.UL[0], kFlagPtr);

	// On, but the function's first word runs as a delay slot of a branch to its second word: no skip.
	EmuConfig.Gamefixes.SkipMPEGHack = true;
	constexpr u32 kBranchBeforeFn = kFnPc - 4u;
	LoadWords(kBranchBeforeFn, {BEQ(reg::zero, reg::zero, 1)});
	seed(kBranchBeforeFn, kScratch);
	cpuRegs.GPR.n.ra.UD[0] = kParkingPc;
	intCpu.Step();
	EXPECT_EQ(cpuRegs.GPR.n.t0.UL[0], kFlagPtr);
	EXPECT_EQ(cpuRegs.GPR.n.v0.UD[0], 0u);
}

TEST(EeInterpBlocks, TheInterpreterThreadAlwaysRoundsToZero)
{
	const ScopedInterpCacheEnv env;
	const FPControlRegister saved_cfg_fpcr = EmuConfig.Cpu.FPUFPCR;
	const FPControlRegister saved_host_fpcr = FPControlRegister::GetCurrent();
	const bool saved_ee_rec = EmuConfig.Cpu.Recompiler.EnableEE;

	FPControlRegister nearest_no_ftz = FPControlRegister::GetDefault();
	nearest_no_ftz = nearest_no_ftz.SetDenormalsAreZero(false);
	nearest_no_ftz = nearest_no_ftz.SetFlushToZero(false);
	nearest_no_ftz.SetRoundMode(FPRoundMode::Nearest);

	EmuConfig.Cpu.Recompiler.EnableEE = false;
	EmuConfig.Cpu.FPUFPCR = nearest_no_ftz;
	VMManager::Internal::ApplyEEThreadFPCR();

	const FPControlRegister host_now = FPControlRegister::GetCurrent();
	EXPECT_EQ(host_now.GetRoundMode(), FPRoundMode::ChopZero);
	EXPECT_TRUE(host_now.GetFlushToZero());
	// The setting stays as it was, for the recompiler.
	EXPECT_EQ(EmuConfig.Cpu.FPUFPCR.bitmask, nearest_no_ftz.bitmask);

	// 2^30 + 127 needs more bits than a float has. The EE chops it to 0x4E800000, and rounding to nearest would give
	// 0x4E800001.
	const std::vector<u32> prog = {
		LUI(reg::t0, 0x4000),
		ORI(reg::t0, reg::t0, 0x007Fu),
		MTC1(reg::t0, 2),
		CVT_S_W(4, 2),
		MFC1(reg::v0, 4),
		JR(reg::ra),
		NOP,
	};
	const RunResult res = RunAndCompare(kProgPc, prog);
	EXPECT_EQ(res.stepped.regs.GPR.n.v0.UL[0], 0x4E800000u);
	EXPECT_EQ(res.warm.regs.GPR.n.v0.UL[0], 0x4E800000u);

	EmuConfig.Cpu.Recompiler.EnableEE = true;
	VMManager::Internal::ApplyEEThreadFPCR();
	EXPECT_EQ(FPControlRegister::GetCurrent().bitmask, nearest_no_ftz.bitmask);

	EmuConfig.Cpu.Recompiler.EnableEE = saved_ee_rec;
	EmuConfig.Cpu.FPUFPCR = saved_cfg_fpcr;
	FPControlRegister::SetCurrent(saved_host_fpcr);
}
