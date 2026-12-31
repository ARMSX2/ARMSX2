// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The IOP's cached interpreter against its step interpreter. Every program runs in the step interpreter, then on the
// tape with an empty block cache and again with a full one. Both tape passes must leave the whole IOP state as the step
// interpreter does, clocks and counters included.

#include "harness/MipsEncode.h"
#include "harness/RecompilerTestEnvironment.h"
#include "harness/StateSnapshot.h"

#include "Config.h"
#include "IopCounters.h"
#include "IopHw.h"
#include "IopMem.h"
#include "R3000A.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstring>
#include <initializer_list>
#include <string>
#include <vector>

namespace
{

using namespace recompiler_tests;
using namespace mips;

constexpr u32 kProg = RecompilerTestEnvironment::kProgramPc;
constexpr u32 kScratch = RecompilerTestEnvironment::kScratchAddr;
constexpr u32 kPark = RecompilerTestEnvironment::kParkingPc;
constexpr u32 kVector = 0x80000080;
constexpr u32 kCp0Status = 12;
constexpr u32 kCp0Cause = 13;
constexpr u32 kCp0Epc = 14;

constexpr u32 At(u32 i)
{
	return kProg + 4 * i;
}

constexpr s16 Off(u32 from, u32 to)
{
	return static_cast<s16>(static_cast<s32>(to) - static_cast<s32>(from) - 1);
}

void Load(u32 addr, std::initializer_list<u32> words)
{
	for (const u32 w : words)
	{
		iopMemWrite32(addr, w);
		addr += 4;
	}
}

void Fill(u32 addr, u32 bytes)
{
	for (u32 i = 0; i < bytes; i += 4)
		iopMemWrite32(addr + i, 0);
}

MemWindow Window(u32 addr, u32 bytes)
{
	return MemWindow{addr, std::vector<u8>(bytes)};
}

// Saves what the tests touch, IOP RAM included, and puts it back at the end of the scope.
class ScopedIopTapeEnv
{
public:
	ScopedIopTapeEnv()
		: cpu_(psxCpu)
		, regs_(psxRegs)
		, counters_(psxCounters, psxCounters + NUM_COUNTERS)
		, next_start_(psxNextStartCounter)
		, next_delta_(psxNextDeltaCounter)
		, event_action_(iopEventAction)
		, irx_(EmuConfig.CurrentIRX)
		, hw_(iopHw, iopHw + sizeof(iopHw))
		, ram_(iopMem->Main, iopMem->Main + Ps2MemSize::ExposedIopRam)
	{
		psxCpu = &psxInt;
		std::memset(&psxRegs, 0, sizeof(psxRegs));
		psxHu32(HW_ICTRL) = 0;
		psxHu32(HW_ICFG) &= ~8u;
		psxInt.Reset();
	}

	~ScopedIopTapeEnv()
	{
		psxIntSetTapeEnabledForTest(true);
		std::memcpy(iopMem->Main, ram_.data(), ram_.size());
		std::memcpy(iopHw, hw_.data(), hw_.size());
		EmuConfig.CurrentIRX = irx_;
		iopEventAction = event_action_;
		psxNextDeltaCounter = next_delta_;
		psxNextStartCounter = next_start_;
		std::memcpy(psxCounters, counters_.data(), sizeof(psxCounters));
		psxRegs = regs_;
		psxInt.Reset();
		psxCpu = cpu_;
	}

	ScopedIopTapeEnv(const ScopedIopTapeEnv&) = delete;
	ScopedIopTapeEnv& operator=(const ScopedIopTapeEnv&) = delete;

private:
	R3000Acpu* cpu_;
	psxRegisters regs_;
	std::vector<psxCounter> counters_;
	u64 next_start_;
	s32 next_delta_;
	bool event_action_;
	std::string irx_;
	std::vector<u8> hw_;
	std::vector<u8> ram_;
};

struct Pass
{
	s32 ret = 0;
	IopSnapshot snap;
	std::vector<u8> hw;
	std::vector<psxCounter> counters;
};

// The state that all passes of a program start from.
struct Pre
{
	IopSnapshot snap;
	std::vector<u8> hw;
	std::vector<psxCounter> counters;

	explicit Pre(const std::vector<MemWindow>& windows)
		: snap(IopSnapshot::Capture(windows))
		, hw(iopHw, iopHw + sizeof(iopHw))
		, counters(psxCounters, psxCounters + NUM_COUNTERS)
	{
	}

	void Apply(bool tape, s32 counter_delta = 0x7FFFFFFF) const
	{
		psxIntSetTapeEnabledForTest(tape);
		snap.Restore();
		std::memcpy(iopHw, hw.data(), hw.size());
		std::memcpy(psxCounters, counters.data(), sizeof(psxCounters));
		psxNextStartCounter = snap.regs.cycle;
		psxNextDeltaCounter = counter_delta;
	}
};

Pass Execute(s32 budget, const std::vector<MemWindow>& windows)
{
	Pass p;
	p.ret = psxInt.ExecuteBlock(budget);
	p.snap = IopSnapshot::Capture(windows);
	p.hw.assign(iopHw, iopHw + sizeof(iopHw));
	p.counters.assign(psxCounters, psxCounters + NUM_COUNTERS);
	return p;
}

void ExpectSamePass(const std::string& label, const Pass& got, const Pass& want)
{
	SCOPED_TRACE(label);
	const psxRegisters& g = got.snap.regs;
	const psxRegisters& w = want.snap.regs;
	EXPECT_EQ(got.ret, want.ret) << "ExecuteBlock return";
	for (const std::string& d : DiffIop(got.snap, want.snap))
		ADD_FAILURE() << "tape vs step interpreter: " << d;
	EXPECT_EQ(g.code, w.code) << "code";
	EXPECT_EQ(g.cycle, w.cycle) << "cycle";
	EXPECT_EQ(g.interrupt, w.interrupt) << "interrupt";
	EXPECT_EQ(g.pcWriteback, w.pcWriteback) << "pcWriteback";
	EXPECT_EQ(g.iopNextEventCycle, w.iopNextEventCycle) << "iopNextEventCycle";
	EXPECT_EQ(g.iopBreak, w.iopBreak) << "iopBreak";
	EXPECT_EQ(g.iopCycleEE, w.iopCycleEE) << "iopCycleEE";
	EXPECT_EQ(g.iopCycleEECarry, w.iopCycleEECarry) << "iopCycleEECarry";
	EXPECT_EQ(std::memcmp(&g.CP2D, &w.CP2D, sizeof(g.CP2D)), 0) << "CP2D";
	EXPECT_EQ(std::memcmp(&g.CP2C, &w.CP2C, sizeof(g.CP2C)), 0) << "CP2C";
	for (int i = 0; i < 32; i++)
	{
		EXPECT_EQ(g.sCycle[i], w.sCycle[i]) << "sCycle[" << i << "]";
		EXPECT_EQ(g.eCycle[i], w.eCycle[i]) << "eCycle[" << i << "]";
	}
	for (int i = 0; i < NUM_COUNTERS; i++)
	{
		EXPECT_EQ(got.counters[i].count, want.counters[i].count) << "counter " << i << " count";
		EXPECT_EQ(got.counters[i].startCycle, want.counters[i].startCycle) << "counter " << i << " startCycle";
	}
	EXPECT_TRUE(got.hw == want.hw) << "IOP hardware registers";
}

// Returns the pass of the step interpreter.
Pass RunAndCompare(const std::string& label, const std::vector<MemWindow>& windows, s32 budget,
	s32 counter_delta = 0x7FFFFFFF)
{
	const Pre pre(windows);
	psxInt.Reset();
	pre.Apply(false, counter_delta);
	const Pass stepped = Execute(budget, windows);
	pre.Apply(true, counter_delta);
	const Pass cold = Execute(budget, windows);
	pre.Apply(true, counter_delta);
	const Pass warm = Execute(budget, windows);
	ExpectSamePass(label + ", tape cold", cold, stepped);
	ExpectSamePass(label + ", tape warm", warm, stepped);
	return stepped;
}

void Seed(u32 pc)
{
	std::memset(&psxRegs, 0, sizeof(psxRegs));
	psxRegs.pc = pc;
	psxRegs.GPR.n.ra = kPark;
	psxRegs.cycle = 0x1000;
	psxRegs.iopNextEventCycle = 0x1000 + 384;
}

u32 WindowWord(const Pass& p, size_t window, u32 offset)
{
	u32 v;
	std::memcpy(&v, p.snap.mem_windows[window].bytes.data() + offset, sizeof(v));
	return v;
}

} // namespace

TEST(IopInterpBlockCache, OpsBranchesAndChainedBlocks)
{
	const ScopedIopTapeEnv env;
	const auto seed = [] {
		Seed(kProg);
		psxRegs.GPR.n.s0 = kScratch;
		psxRegs.GPR.n.s1 = 5;
		psxRegs.GPR.n.t0 = 0x7F;
		psxRegs.GPR.n.t1 = 0xFFFFFFFD;
		psxRegs.GPR.n.k1 = 0x1F800000;
		psxRegs.cycle = 0xFFFFFF00;
		psxRegs.iopNextEventCycle = psxRegs.cycle + 40;
		// Counter 3 counts one per cycle, so a read returns the cycles run since the start.
		psxCounters[3].count = 0;
		psxCounters[3].rate = 1;
		psxCounters[3].startCycle = 0xFFFFFF00;
		psxCounters[3].mode.modeval = 0;
		Fill(kScratch, 0x40);
		Load(kScratch, {0x80FF7F01, 0x12345678, 0xFFFF8000, kScratch + 0x30});
		Load(kScratch + 0x30, {0xCAFEBABE});
	};

	using namespace reg;
	Load(kProg, {
		LUI(t9, 0x8765), ADDIU(t9, t9, -0x1234), LUI(t8, 1), ORI(t8, t8, 0x2FF0), // 0-3
		LW(t2, 0, s0), LW(t3, 4, s0), LB(t4, 3, s0), LBU(t5, 3, s0), LH(t6, 8, s0), LHU(t7, 8, s0), // 4-9: loop head
		LW(a1, 12, s0), LW(a2, 0, a1), LW(zero, 4, s0), ADDU(zero, t2, t3), // 10-13
		ADDU(v0, t2, t3), SUBU(v1, t2, t3), AND(a3, t2, t3), OR(s2, t2, t3), // 14-17
		XOR(s3, t2, t3), NOR(s4, t2, t3), SLT(s5, t2, t3), SLTU(s6, t2, t3), // 18-21
		SLTI(s7, t1, -2), SLTIU(gp, t1, -2), ANDI(k0, t2, 0xF0F0), XORI(k0, k0, 0xFFFF), // 22-25
		SLL(at, t2, 7), SRA(a0, t2, 4), SRL(at, at, 3), SLLV(v0, t3, t0), SRLV(v1, t2, t1), SRAV(a3, t2, t1), // 26-31
		MULT(t2, t1), MFHI(s2), MFLO(s3), MULTU(t2, t3), MFHI(s4), DIV(t2, zero), MFLO(s5), // 32-38
		DIVU(t3, zero), MFHI(s6), LUI(a0, 0x8000), ADDIU(a1, zero, -1), DIV(a0, a1), MFLO(s7), // 39-44
		DIV(t3, t1), MFHI(gp), MTHI(t2), MTLO(t3), MFHI(at), MFLO(a0), // 45-50
		SB(t2, 16, s0), SH(t3, 18, s0), SW(t4, 20, s0), SW(t5, 25, s0), LW(t6, 25, s0), // 51-55
		LWL(t7, 29, s0), LWR(t7, 26, s0), SWL(t2, 33, s0), SWR(t3, 38, s0), // 56-59
		LW(v0, 0x1480, k1), SW(v0, 40, s0), ADDIU(s1, s1, -1), BNE(s1, zero, Off(63, 4)), ADDIU(s0, s0, 0), // 60-64
		BNE(t0, zero, Off(65, 68)), ADDIU(t0, zero, 0), ADDIU(s7, zero, 0x77), // 65-67: the slot writes the BNE's register
		BEQ(zero, zero, Off(68, 71)), NOP, ADDIU(s7, zero, 0x77), // 68-70
		BLEZ(t1, Off(71, 74)), ADDIU(a0, a0, 1), ADDIU(s7, zero, 0x77), // 71-73
		BGTZ(t1, Off(74, 77)), ADDIU(a0, a0, 2), // 74-75: not taken
		BLTZ(t1, Off(76, 79)), ADDIU(a0, a0, 4), ADDIU(s7, zero, 0x77), // 76-78
		BGEZ(t1, Off(79, 82)), ADDIU(a0, a0, 8), // 79-80: not taken
		BGEZAL(zero, Off(81, 85)), ADDIU(a1, ra, 0), ADDIU(s7, zero, 0x77), ADDIU(s7, zero, 0x77), // 81-84
		BLTZAL(zero, Off(85, 89)), ADDIU(a2, ra, 0), // 85-86: not taken, still links
		JAL(At(91)), ADDIU(a3, ra, 0), // 87-88
		J(At(95)), NOP, // 89-90
		ADDIU(v1, v1, 3), JR(ra), ADDIU(v1, v1, 5), NOP, // 91-94
		JALR(s1, t8), ADDIU(v0, v0, 1), // 95-96
	});
	Load(0x12FF0, {ADDIU(v0, v0, 0x10), ADDIU(v0, v0, 0x20), ADDIU(v0, v0, 0x40), ADDIU(v0, v0, 0x80)});
	Load(0x13000, {LUI(ra, kPark >> 16), ORI(ra, ra, 0), J(0x13FF8), NOP});
	Load(0x13FF8, {ADDIU(v1, v1, 1), JR(ra), ADDIU(v1, v1, 0x40)});

	const std::vector<MemWindow> windows = {Window(kScratch, 0x40)};
	for (const s32 budget : {8, 8 * 70, 8 * 200, 8 * 4000})
	{
		seed();
		const Pass stepped = RunAndCompare("budget " + std::to_string(budget), windows, budget);
		const psxRegisters& r = stepped.snap.regs;
		if (budget != 8 * 4000)
		{
			const u32 trips = budget == 8 ? 1 : budget == 8 * 70 ? 2 : 4;
			EXPECT_EQ(r.pc, At(4)) << "the slice ends at the loop's taken branch";
			EXPECT_EQ(r.cycle, 0xFFFFFF00ull + 65 + 61 * (trips - 1));
			continue;
		}
		EXPECT_EQ(r.pc, kPark);
		EXPECT_EQ(WindowWord(stepped, 0, 40), 305u) << "counter 3 read on the fifth trip";
		EXPECT_EQ(r.GPR.n.v0, 305u + 0xF1u);
		EXPECT_EQ(r.GPR.n.v1, 4u + 0x49u);
		EXPECT_EQ(r.GPR.n.a0, 0x12345678u + 15u);
		EXPECT_EQ(r.GPR.n.a1, At(83));
		EXPECT_EQ(r.GPR.n.a2, At(87));
		EXPECT_EQ(r.GPR.n.a3, At(89));
		EXPECT_EQ(r.GPR.n.s1, At(97));
		EXPECT_EQ(r.GPR.n.s7, 0x80000000u);
		EXPECT_EQ(r.GPR.n.t0, 0u);
		EXPECT_EQ(r.GPR.n.ra, kPark);
	}

	EXPECT_GT(psxIntGetTapeOpCountForTest(), 0u);
	EXPECT_GT(psxIntGetTapeChainCountForTest(), 0u);
}

// The two routines have the same place in the block cache and take it from each other.
TEST(IopInterpBlockCache, RoutinesThatShareACachePlaceStayApart)
{
	const ScopedIopTapeEnv env;
	using namespace reg;

	Seed(kProg);
	Load(0x20000, {JR(ra), ADDIU(v0, v0, 1)});
	Load(0x60004, {JR(ra), ADDIU(v1, v1, 1)});
	Load(kProg, {ADDIU(s0, zero, 9), JAL(0x20000), NOP, JAL(0x60004), ADDIU(s0, s0, -1), BNE(s0, zero, Off(5, 1)), NOP,
		J(kPark), NOP});
	const Pass calls = RunAndCompare("two routines", {}, 8 * 1000);
	EXPECT_EQ(calls.snap.regs.GPR.n.v0, 9u);
	EXPECT_EQ(calls.snap.regs.GPR.n.v1, 9u);
}

TEST(IopInterpBlockCache, AStoreThroughAMirrorIsSeen)
{
	const ScopedIopTapeEnv env;
	constexpr s32 kBudget = 8 * 100;
	using namespace reg;

	for (const u32 alias : {0xA0010104u, 0x00210104u})
	{
		if (alias == 0x00210104u && Ps2MemSize::ExposedIopRam != Ps2MemSize::IopRam)
			continue;
		Seed(0x80010100);
		psxRegs.GPR.n.s1 = 2;
		psxRegs.GPR.n.t1 = ADDIU(v0, v0, 0x100);
		psxRegs.GPR.n.t2 = alias;
		Load(0x10100, {ADDIU(s1, zero, 2), ADDIU(v0, v0, 1), SW(t1, 0, t2), ADDIU(s1, s1, -1), BNE(s1, zero, Off(4, 1)), NOP,
			JR(ra), NOP});
		const Pass kseg = RunAndCompare("store through alias " + std::to_string(alias), {Window(0x10100, 8 * 4)}, kBudget);
		EXPECT_EQ(kseg.snap.regs.GPR.n.v0, 0x101u);
		EXPECT_EQ(kseg.snap.regs.pc, kPark);
	}

	EXPECT_GT(psxIntGetTapeOpCountForTest(), 0u);
}

// The stores land more than 64 bytes into the running block: a word, then a byte.
TEST(IopInterpBlockCache, AStoreIntoALaterLineOfItsBlockIsSeen)
{
	const ScopedIopTapeEnv env;
	constexpr s32 kBudget = 8 * 100;
	using namespace reg;

	for (const bool byte_store : {false, true})
	{
		Seed(kProg);
		psxRegs.GPR.n.t1 = byte_store ? 2 : ADDIU(v0, zero, 2);
		Load(kProg, {LUI(t0, 1), byte_store ? SB(t1, 4 * 20, t0) : SW(t1, 4 * 20, t0)});
		for (u32 i = 2; i < 20; i++)
			Load(At(i), {ADDIU(v1, v1, 1)});
		Load(At(20), {ADDIU(v0, zero, 1), JR(ra), NOP});
		const Pass later = RunAndCompare("store into a later line of its own block", {Window(kProg, 23 * 4)}, kBudget);
		EXPECT_EQ(later.snap.regs.GPR.n.v0, 2u);
		EXPECT_EQ(later.snap.regs.GPR.n.v1, 18u);
		EXPECT_EQ(later.snap.regs.pc, kPark);
	}

	EXPECT_GT(psxIntGetTapeOpCountForTest(), 0u);
}

// A DMA writes the memory itself and reports the range through psxCpu->Clear.
TEST(IopInterpBlockCache, ADmaIntoABlockIsSeen)
{
	const ScopedIopTapeEnv env;
	constexpr s32 kBudget = 8 * 100;
	using namespace reg;

	Seed(0x12000);
	Load(0x12000, {ADDIU(v0, zero, 1), JR(ra), NOP});
	const std::vector<MemWindow> dma_windows = {Window(0x12000, 3 * 4)};
	const Pre dma_pre(dma_windows);
	psxInt.Reset();
	std::vector<Pass> runs[3];
	for (int mode = 0; mode < 3; mode++)
	{
		dma_pre.Apply(mode != 0);
		runs[mode].push_back(Execute(kBudget, dma_windows));
		// The last range starts a page earlier and ends on the written word.
		for (const u32 clear_addr : {0x12000u, 0x80012000u, 0x10FF0u})
		{
			const u32 word = ADDIU(v0, zero, static_cast<s16>(runs[mode].size() + 1));
			std::memcpy(iopPhysMem(0x12000), &word, sizeof(word));
			psxCpu->Clear(clear_addr, (0x12000 - (clear_addr & 0x1FFFF)) / 4 + 1);
			psxRegs.pc = 0x12000;
			runs[mode].push_back(Execute(kBudget, dma_windows));
		}
	}
	for (size_t i = 0; i < runs[0].size(); i++)
	{
		EXPECT_EQ(runs[0][i].snap.regs.GPR.n.v0, i + 1);
		ExpectSamePass("DMA run " + std::to_string(i) + ", tape cold", runs[1][i], runs[0][i]);
		ExpectSamePass("DMA run " + std::to_string(i) + ", tape warm", runs[2][i], runs[0][i]);
	}

	EXPECT_GT(psxIntGetTapeOpCountForTest(), 0u);
}

TEST(IopInterpBlockCache, AnIsolatedCacheKeepsStoresOutOfMemory)
{
	const ScopedIopTapeEnv env;
	constexpr s32 kBudget = 8 * 100;
	using namespace reg;

	Seed(0x13000);
	psxRegs.GPR.n.s0 = kScratch;
	psxRegs.GPR.n.t1 = ADDIU(v1, zero, 0x55);
	psxRegs.GPR.n.t3 = 0x13000;
	Load(kScratch, {0x11223344, 0x55667788, 0});
	// The program isolates the cache itself, because the passes could not restore the memory otherwise.
	Load(0x13000, {LUI(t0, 1), MTC0(t0, kCp0Status), SW(t1, 0, s0), SB(t1, 4, s0), SW(t1, 0x20, t3), MTC0(zero, kCp0Status),
		LW(v0, 0, s0), SW(t1, 8, s0), ADDIU(v1, zero, 7), JR(ra), NOP});
	const Pass isc = RunAndCompare("isolated cache", {Window(kScratch, 3 * 4), Window(0x13000, 11 * 4)}, kBudget);
	EXPECT_EQ(isc.snap.regs.GPR.n.v0, 0x11223344u);
	EXPECT_EQ(WindowWord(isc, 0, 0), 0x11223344u);
	EXPECT_EQ(WindowWord(isc, 0, 4), 0x55667788u);
	EXPECT_EQ(WindowWord(isc, 0, 8), ADDIU(v1, zero, 0x55));
	EXPECT_EQ(isc.snap.regs.GPR.n.v1, 7u);
	EXPECT_EQ(isc.snap.regs.CP0.n.Status, 0u);

	EXPECT_GT(psxIntGetTapeOpCountForTest(), 0u);
}

TEST(IopInterpBlockCache, IrxImportsRunTheirHandlers)
{
	const ScopedIopTapeEnv env;
	constexpr s32 kBudget = 8 * 200;
	constexpr u32 kFollowOn = 0x14000;
	using namespace reg;

	// An import table: 0x41e00000, and the name of the library 0xC past it.
	for (const s16 index : {14, 99})
	{
		Seed(kProg);
		psxRegs.GPR.n.ra = kFollowOn;
		psxRegs.GPR.n.sp = kScratch;
		psxRegs.GPR.n.a0 = kScratch + 0x40;
		Fill(kScratch, 0x60);
		Fill(kProg - 0x20, 0x20);
		Load(kProg - 0x20, {0x41e00000});
		const char libname[8] = "sysmem";
		for (u32 i = 0; i < sizeof(libname); i++)
			iopMemWrite8(kProg - 0x14 + i, static_cast<u8>(libname[i]));
		Load(kProg, {J(kPark), ADDIU(zero, zero, index)});
		Load(kFollowOn, {ORI(v0, v0, 0x1234), J(kPark), NOP});
		const Pass irx = RunAndCompare("IRX import " + std::to_string(index), {Window(kScratch, 0x60)}, kBudget);
		EXPECT_EQ(irx.snap.regs.GPR.n.v0, index == 14 ? 0x1234u : 0u);
		EXPECT_EQ(WindowWord(irx, 0, 0), index == 14 ? kScratch + 0x40 : 0u) << "Kprintf stores a0 at sp";
		EXPECT_EQ(irx.snap.regs.pc, kPark);
	}
}

TEST(IopInterpBlockCache, SyscallBreakAndRfe)
{
	const ScopedIopTapeEnv env;
	constexpr s32 kBudget = 8 * 200;
	using namespace reg;

	Seed(kProg);
	psxRegs.CP0.n.Status = 0x1;
	Load(kVector, {MFC0(k0, kCp0Epc), ADDIU(k0, k0, 4), ADDIU(s6, s6, 1), JR(k0), RFE});
	Load(kProg, {SYSCALL_(), ADDIU(v1, v1, 1), BREAK, ADDIU(v1, v1, 2), BEQ(zero, zero, Off(4, 7)), SYSCALL_(),
		ADDIU(s7, zero, 0x77), JR(ra), NOP});
	const Pass exc = RunAndCompare("SYSCALL BREAK RFE", {}, kBudget);
	EXPECT_EQ(exc.snap.regs.GPR.n.s6, 2u);
	EXPECT_EQ(exc.snap.regs.GPR.n.v1, 3u);
	EXPECT_EQ(exc.snap.regs.GPR.n.s7, 0u);
	EXPECT_EQ(exc.snap.regs.CP0.r[kCp0Cause], 0x80000020u);
	EXPECT_EQ(exc.snap.regs.CP0.r[kCp0Epc], At(4));
	EXPECT_EQ(exc.snap.regs.CP0.n.Status, 0x4u);
	EXPECT_EQ(exc.snap.regs.pc, kPark);

	EXPECT_GT(psxIntGetTapeOpCountForTest(), 0u);
}

// PS1 mode charges 1280/147 EE cycles for each IOP cycle and carries the rest. The BIOS call at 0xA0 is an unknown one.
TEST(IopInterpBlockCache, Ps1ModeClockAndBiosCall)
{
	const ScopedIopTapeEnv env;
	using namespace reg;

	psxHu32(HW_ICFG) |= 8;
	Load(0xA0, {JR(ra), NOP});
	Load(kProg, {ADDIU(s1, zero, 3), ADDIU(s1, s1, -1), JAL(0xA0), ADDIU(v0, v0, 1), BNE(s1, zero, Off(4, 1)),
		ADDIU(v1, v1, 1), J(kPark), NOP});
	for (const s32 budget : {8 * 10, 8 * 200})
	{
		Seed(kProg);
		psxRegs.iopCycleEECarry = 5;
		const Pass ps1 = RunAndCompare("PS1 mode, budget " + std::to_string(budget), {}, budget);
		EXPECT_NE(ps1.snap.regs.iopCycleEECarry, 5u);
		if (budget == 8 * 10)
		{
			EXPECT_LE(ps1.ret, 0);
			EXPECT_NE(ps1.snap.regs.pc, kPark);
			continue;
		}
		EXPECT_EQ(ps1.snap.regs.GPR.n.v0, 3u);
		EXPECT_EQ(ps1.snap.regs.GPR.n.v1, 3u);
		EXPECT_EQ(ps1.snap.regs.pc, kPark);
	}

	EXPECT_GT(psxIntGetTapeOpCountForTest(), 0u);
}

// In a straight run and in the delay slot of a taken branch.
TEST(IopInterpBlockCache, TheIrxHackAt0x1630)
{
	const ScopedIopTapeEnv env;
	constexpr s32 kBudget = 8 * 200;
	using namespace reg;

	EmuConfig.CurrentIRX = "hack.irx";
	for (const bool in_delay_slot : {false, true})
	{
		Seed(0x1620);
		Fill(kScratch, 0x100);
		Load(kScratch + 0x18, {0x1F});
		if (in_delay_slot)
			Load(0x1620, {ADDIU(v0, v0, 1), ADDIU(v0, v0, 1), ADDIU(v0, v0, 1), BEQ(zero, zero, Off(3, 6)), ADDIU(v0, v0, 1),
				ADDIU(s7, zero, 0x77), JR(ra), NOP});
		else
			Load(0x1620, {ADDIU(v0, v0, 1), ADDIU(v0, v0, 1), ADDIU(v0, v0, 1), ADDIU(v0, v0, 1), ADDIU(v0, v0, 1),
				ADDIU(v0, v0, 1), JR(ra), NOP});
		const Pass hack = RunAndCompare(in_delay_slot ? "0x1630 hack, delay slot" : "0x1630 hack", {Window(kScratch, 0x100)}, kBudget);
		EXPECT_EQ(WindowWord(hack, 0, 0x94), 0xbffc0000u);
		EXPECT_EQ(hack.snap.regs.GPR.n.v0, in_delay_slot ? 4u : 6u);
		EXPECT_EQ(hack.snap.regs.GPR.n.s7, 0u);
		EXPECT_EQ(hack.snap.regs.pc, kPark);
	}

	EXPECT_GT(psxIntGetTapeOpCountForTest(), 0u);
}

// The hook of IOPBOOT writes a0. The one of SYSMEM is reached by a JR and by a JAL.
TEST(IopInterpBlockCache, HooksRunBeforeTheDelaySlotOfTheJumpToThem)
{
	const ScopedIopTapeEnv env;
	constexpr s32 kBudget = 8 * 200;
	using namespace reg;

	Seed(kProg);
	psxRegs.GPR.n.a0 = 0x77;
	u8* const rom = eeMem->ROM + 0x4a000;
	u32 saved_rom[2];
	std::memcpy(saved_rom, rom, sizeof(saved_rom));
	const u32 rom_stub[2] = {JR(ra), NOP};
	std::memcpy(rom, rom_stub, sizeof(rom_stub));
	Load(0x890, {JR(ra), NOP});
	Load(kProg, {LUI(t8, 0xbfc4), ORI(t8, t8, 0xa000), JALR(ra, t8), ADDIU(a1, a0, 0), ADDIU(t9, zero, 0x890), LUI(ra, 1),
		ORI(ra, ra, At(9) & 0xFFFF), JR(t9), ADDIU(s5, zero, 1), JAL(0x890), ADDIU(s4, zero, 2), J(kPark), NOP});
	const Pass hooks = RunAndCompare("branch-target hooks", {}, kBudget);
	std::memcpy(rom, saved_rom, sizeof(saved_rom));
	EXPECT_EQ(hooks.snap.regs.GPR.n.a1, Ps2MemSize::ExposedIopRam >> 20);
	EXPECT_EQ(hooks.snap.regs.GPR.n.a0, Ps2MemSize::ExposedIopRam >> 20);
	EXPECT_EQ(hooks.snap.regs.GPR.n.s5, 1u);
	EXPECT_EQ(hooks.snap.regs.GPR.n.s4, 2u);
	EXPECT_EQ(hooks.snap.regs.GPR.n.ra, At(11));
	EXPECT_EQ(hooks.snap.regs.pc, kPark);

	EXPECT_GT(psxIntGetTapeOpCountForTest(), 0u);
}

TEST(IopInterpBlockCache, SyscallAndBreakInTheDelaySlotOfABranchNotTaken)
{
	const ScopedIopTapeEnv env;
	constexpr s32 kBudget = 8 * 100;
	using namespace reg;

	Load(kVector, {MFC0(k0, kCp0Epc), MFC0(s5, kCp0Cause), ADDIU(s6, s6, 1), JR(s7), RFE});
	// The second start puts the slot at the head of the next page, outside the branch's block.
	for (const u32 pc : {kProg, 0x12FFCu})
	{
		for (const u32 trap : {SYSCALL_(), BREAK})
		{
			const std::string label = (trap == BREAK ? "BREAK at " : "SYSCALL at ") + std::to_string(pc);
			const u32 cause = trap == BREAK ? 0x24 : 0x20;

			Seed(pc);
			psxRegs.GPR.n.s7 = pc + 8;
			Load(pc, {BNE(zero, zero, 5), trap, ADDIU(v0, zero, 1), JR(ra), NOP});
			const Pass slot = RunAndCompare(label + ", in the slot", {}, kBudget);
			EXPECT_EQ(slot.snap.regs.GPR.n.s6, 1u);
			EXPECT_EQ(slot.snap.regs.GPR.n.s5, 0x80000000u | cause);
			EXPECT_EQ(slot.snap.regs.CP0.r[kCp0Epc], pc);
			EXPECT_EQ(slot.snap.regs.GPR.n.v0, 1u);
			EXPECT_EQ(slot.snap.regs.pc, kPark);

			Seed(pc);
			psxRegs.GPR.n.s7 = pc + 12;
			Load(pc, {BNE(zero, zero, 5), NOP, trap, ADDIU(v0, zero, 1), JR(ra), NOP});
			const Pass behind = RunAndCompare(label + ", behind the slot", {}, kBudget);
			EXPECT_EQ(behind.snap.regs.GPR.n.s6, 1u);
			EXPECT_EQ(behind.snap.regs.GPR.n.s5, cause);
			EXPECT_EQ(behind.snap.regs.CP0.r[kCp0Epc], pc + 8);
			EXPECT_EQ(behind.snap.regs.GPR.n.v0, 1u);
			EXPECT_EQ(behind.snap.regs.pc, kPark);
		}
	}

	EXPECT_GT(psxIntGetTapeOpCountForTest(), 0u);
}

TEST(IopInterpBlockCache, AnIdleLoopIsSkippedUpToEachEvent)
{
	const ScopedIopTapeEnv env;
	using namespace reg;

	// Spins on J, BEQ and BNE, two of them entered from the block before them.
	const std::vector<std::vector<u32>> programs = {
		{J(At(0)), NOP},
		{ADDIU(t0, zero, 1), J(At(1)), NOP},
		{BEQ(zero, zero, Off(0, 0)), NOP},
		{ADDIU(t0, zero, 1), BNE(t0, zero, Off(1, 1)), NOP},
	};
	const std::vector<MemWindow> windows = {Window(kScratch, 0x10)};
	for (size_t p = 0; p < programs.size(); p++)
	{
		Fill(kProg, 0x10);
		for (size_t i = 0; i < programs[p].size(); i++)
			iopMemWrite32(At(static_cast<u32>(i)), programs[p][i]);
		for (const s32 budget : {8, 8 * 3, 8 * 1001, 8 * 100000})
		{
			// A counter update needs SPU2 and DEV9, which the tests do not start, so the counter comes due just after
			// the slice ends.
			for (const s32 delta : {budget / 8 + 3, budget / 8 + 4, 0x7FFFFFFF})
			{
				Seed(kProg);
				const Pass stepped = RunAndCompare("program " + std::to_string(p) + ", budget " + std::to_string(budget) +
					", counter in " + std::to_string(delta), windows, budget, delta);
				EXPECT_EQ(stepped.snap.regs.pc, p % 2 ? At(1) : kProg);
				if (budget == 8 * 100000)
					EXPECT_GT(psxIntGetTapeIdleTripsSkippedForTest(), 2u * 49990u) << "all but the first and last few trips";
			}
		}
	}
}

TEST(IopInterpBlockCache, AnIdleLoopIsSkippedUpToAnInterrupt)
{
	const ScopedIopTapeEnv env;
	using namespace reg;

	const std::vector<MemWindow> windows = {Window(kScratch, 0x10)};
	Fill(kProg, 0x10);
	Load(kProg, {J(At(0)), NOP});
	// The event raises an interrupt, and its handler counts until the slice ends, so one trip too many or too few shows.
	Load(kVector, {ADDIU(t0, t0, 1), J(kVector), NOP});
	for (const s32 due : {1, 2, 3, 4, 5, 6, 999, 1000, 1001})
	{
		Seed(kProg);
		psxRegs.CP0.n.Status = 0x401;
		psxRegs.interrupt = 1u << IopEvt_Dma11;
		psxRegs.sCycle[IopEvt_Dma11] = psxRegs.cycle;
		psxRegs.eCycle[IopEvt_Dma11] = due;
		HW_DMA11_CHCR = 0x01000000;
		HW_DMA_ICR2 = 1u << 20;
		psxHu32(HW_ISTAT) = 0;
		psxHu32(HW_IMASK) = 1u << 3;
		psxHu32(HW_ICTRL) = 1;
		const Pass stepped = RunAndCompare("interrupt in " + std::to_string(due), windows, 8 * 4000);
		EXPECT_GT(stepped.snap.regs.GPR.n.t0, 900u);
	}
}
