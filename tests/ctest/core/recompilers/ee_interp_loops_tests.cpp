// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// The EE cached interpreter: event tests, clock reads in the middle of a block, and the loops that it skips laps of.

#include "harness/EeInterpTestHarness.h"

#include "Config.h"
#include "Counters.h"
#include "EECycleRate.h"
#include "IopThread/IopThreadMode.h"
#include "Memory.h"
#include "R5900.h"
#include "common/ScopedGuard.h"
#include "no-jit-improvements.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

using namespace recompiler_tests;
using namespace mips;
using namespace mips::ee;

namespace
{
// A loop of three blocks that waits for an event to lower the word at kSpinData + 4: a branch out that is not taken, a
// likely one over two words, and one back. `middle` goes into the last block.
std::vector<u32> SpinProgram(const std::vector<u32>& middle = {})
{
	std::vector<u32> prog = {
		LUI(reg::t0, kSpinData >> 16),
		NOP,
		LW(reg::t1, 4, reg::t0), // 2: the head
		SLTI(reg::t2, reg::t1, 2),
		0, // 4: the branch out
		ANDI(reg::t3, reg::t1, 6),
		LHU(reg::t4, 8, reg::t0),
		BEQL(reg::t4, reg::zero, Off(7, 11)),
		SLL(reg::t3, reg::t3, 2),
		NOP,
		NOP,
	};
	prog.insert(prog.end(), middle.begin(), middle.end());
	prog.push_back(SLTU(reg::t6, reg::t4, reg::t3));
	const u32 back = static_cast<u32>(prog.size());
	prog.insert(prog.end(), {BGTZ(reg::t6, Off(back, 2)), XOR(reg::t3, reg::t3, reg::t1)});
	prog[4] = BNE(reg::t2, reg::zero, Off(4, back + 2));
	prog.insert(prog.end(), {MFC0(reg::t7, kCp0Count), JR(reg::ra), NOP});
	return prog;
}

// More blocks for `middle`: each a branch over one word, because one to the next word would look like a wait loop.
std::vector<u32> ForwardBranches(u32 n)
{
	std::vector<u32> words;
	for (; n > 0; --n)
		words.insert(words.end(), {BEQ(reg::zero, reg::zero, 2), OR(reg::a1, reg::t3, reg::zero), NOP});
	return words;
}

void ExpectNoSkip(const char* label, const std::vector<u32>& prog, const std::function<void()>& extra = {})
{
	for (const bool die : {true, false})
	{
		const EventRun run = RunAndCompareEvents(label, prog, 4096, 1u << 30, die, extra);
		EXPECT_EQ(run.skips, 0u) << label << ": skipped laps";
		EXPECT_FALSE(run.events[0].empty()) << label;
	}
}
} // namespace

// A lap that only reads RAM and lands where it started repeats until an event: the tape may skip whole laps up
// to the last one before the event, and must reach every event test in the same state as the step interpreter.
TEST(EeInterpLoops, SpinLoopIsSkippedUpToEachEvent)
{
	const ScopedInterpCacheEnv env;
	const std::vector<u32> prog = SpinProgram();
	std::vector<u64> distances;
	for (u64 n = 1; n <= 64; ++n)
		distances.push_back(n);
	for (const u64 n : {97u, 128u, 255u, 1000u, 4096u, 20011u})
		distances.push_back(n);

	u64 skips = 0;
	for (const bool die : {true, false})
	{
		for (const u64 period : {u64{1} << 30, u64{37}})
		{
			for (const u64 n : distances)
				skips += RunAndCompareEvents("spin", prog, n, period, die).skips;
		}
		EXPECT_GT(RunAndCompareEvents("spin long", prog, 20011, u64{1} << 30, die).skips, 0u) << "die " << die;
	}
	EXPECT_GT(skips, 0u);

	// Eight blocks still make a lap, and so does one that sets a load's base before the load.
	EXPECT_GT(RunAndCompareEvents("eight blocks", SpinProgram(ForwardBranches(5)), 20011, u64{1} << 30, true).skips, 0u);
	const std::vector<u32> written_base = SpinProgram({ADDIU(reg::t5, reg::t0, 0), LW(reg::t5, 4, reg::t5)});
	EXPECT_GT(RunAndCompareEvents("written base", written_base, 20011, u64{1} << 30, true).skips, 0u);

	// And one that calls a function.
	constexpr u32 kFunction = kProgPc + 0x400;
	LoadWords(kFunction, {JR(reg::t5), NOP});
	const std::vector<u32> call = SpinProgram(
		{LUI(reg::t8, kFunction >> 16), ORI(reg::t8, reg::t8, kFunction & 0xFFFFu), JALR(reg::t5, reg::t8), NOP});
	EXPECT_GT(RunAndCompareEvents("a call", call, 20011, u64{1} << 30, true).skips, 0u);

	// An event at the back edge that is due again at once fires at the branch out, before the tape has seen a lap.
	EventHook::rearm_now = true;
	const EventRun run = RunAndCompareEvents("event at the branch out", prog, 20011, 211, true);
	EventHook::rearm_now = false;
	EXPECT_GT(std::count_if(run.events[0].begin(), run.events[0].end(),
		[](const EeSnapshot& e) { return e.regs.pc == kProgPc + 4 * 6; }), 0) << "no event test fired there";
}

// A straight run longer than a block goes on in a second block with the same issue path.
TEST(EeInterpLoops, SpinLoopLongerThanABlockIsSkipped)
{
	const ScopedInterpCacheEnv env;
	const std::vector<u32> prog = SpinProgram(std::vector<u32>(250, NOP));
	u64 skips = 0;
	for (const bool die : {true, false})
	{
		for (const u64 n : {1u, 97u, 255u, 1000u, 20011u})
			skips += RunAndCompareEvents("long lap", prog, n, u64{1} << 30, die).skips;
	}
	EXPECT_GT(skips, 0u);
}

// Three laps of 200 NOPs and an ADDIU that the first lap's store turns from +1 into +5.
TEST(EeInterpLoops, AStoreIntoTheSecondBlockOfALongLapIsSeen)
{
	const ScopedInterpCacheEnv env;
	const u32 patched = ADDIU(reg::t9, reg::t9, 5);
	std::vector<u32> prog = {
		LUI(reg::a0, kProgPc >> 16),
		ORI(reg::a0, reg::a0, kProgPc & 0xFFFFu),
		LUI(reg::t8, patched >> 16),
		ORI(reg::t8, reg::t8, patched & 0xFFFFu),
		ADDIU(reg::s1, reg::zero, 3),
	};
	const u32 lap = static_cast<u32>(prog.size());
	prog.insert(prog.end(), 200, NOP);
	const u32 x = static_cast<u32>(prog.size());
	prog.push_back(ADDIU(reg::t9, reg::t9, 1));
	prog.push_back(SW(reg::t8, static_cast<s16>(4 * x), reg::a0));
	prog.push_back(ADDIU(reg::s1, reg::s1, -1));
	const u32 b = static_cast<u32>(prog.size());
	prog.insert(prog.end(), {BNE(reg::s1, reg::zero, Off(b, lap)), NOP, JR(reg::ra), NOP});

	const RunResult res = RunAndCompare(kProgPc, prog, {}, [&prog]() { LoadWords(kProgPc, prog); });
	EXPECT_EQ(res.stepped.regs.GPR.n.t9.UL[0], 11u);
	const auto* const blk = NoJITImprovements::LookupOrBuildEEBlock(kProgPc + 4 * lap);
	ASSERT_NE(blk, nullptr);
	EXPECT_TRUE(blk->goes_on);
}

TEST(EeInterpLoops, LapsThatCanEndAreNotSkipped)
{
	const ScopedInterpCacheEnv env;
	ExpectNoSkip("a store in the lap", SpinProgram({SW(reg::t3, 12, reg::t0)}));

	// A DMAC register and the mode of a stopped timer read the same every lap, but the tape cannot know that.
	ExpectNoSkip("a load from 0x1000E000", SpinProgram({LUI(reg::t5, 0x1001), LW(reg::t5, -0x2000, reg::t5)}));
	ExpectNoSkip("a load from 0x10000010", SpinProgram({LUI(reg::t5, 0x1000), LW(reg::t5, 0x10, reg::t5)}));

	// Nor may it skip a loop that reads the BIOS ROM, and a block in the ROM is not pure.
	{
		u32 saved_rom[4] = {};
		std::memcpy(saved_rom, eeMem->ROM, sizeof(saved_rom));
		std::memset(eeMem->ROM, 0, sizeof(saved_rom));
		const u32 rom_val = 0x12345678u;
		std::memcpy(eeMem->ROM, &rom_val, sizeof(rom_val));
		ExpectNoSkip("a load from direct-mapped BIOS ROM", SpinProgram({LUI(reg::t5, 0xBFC0), LW(reg::t5, 0, reg::t5)}));

		constexpr u32 kRomEdgeOffset = 0xFF8u;
		std::memset(eeMem->ROM + kRomEdgeOffset, 0, 8);
		NoJITImprovements::ResetEEBlockCache();
		NoJITImprovements::EEBlockHeader* const rom_hdr = NoJITImprovements::LookupOrBuildEEBlock(0xBFC00000u + kRomEdgeOffset);
		ASSERT_NE(rom_hdr, nullptr);
		EXPECT_EQ(rom_hdr->flags & NoJITImprovements::BLOCK_FLAG_PURE, 0u);
		std::memcpy(eeMem->ROM, saved_rom, sizeof(saved_rom));
	}

	ExpectNoSkip("a lap that counts", SpinProgram({ADDIU(reg::a1, reg::a1, 1)}));

	// The BIOS idle loop's head makes the back edge's block MAY_WAITLOOP, which intCheckWaitLoop owns.
	{
		constexpr u32 kHead = 0x81fc0u;
		ExpectNoSkip("a MAY_WAITLOOP block", {J(kHead - 8), NOP}, [&]() { LoadWords(kHead - 8, SpinProgram()); });
	}

	ExpectNoSkip("a lap of nine blocks", SpinProgram(ForwardBranches(6)));

	// The inner back edge sees the same registers on every pass of the outer loop, but the lap it starts leaves
	// through the outer loop's store.
	ExpectNoSkip("a head entered from outside the lap",
		{
			LUI(reg::gp, kSpinData >> 16),        // 0
			ADDIU(reg::s1, reg::zero, 1000),      // 1
			ADDIU(reg::t0, reg::zero, 0),         // 2
			XORI(reg::t0, reg::t0, 1),            // 3: head
			BNE(reg::t0, reg::zero, Off(4, 3)),   // 4
			NOP,                                  // 5
			SW(reg::s1, 12, reg::gp),             // 6
			ADDIU(reg::s1, reg::s1, -1),          // 7
			BNE(reg::s1, reg::zero, Off(8, 3)),   // 8
			NOP,                                  // 9
			JR(reg::ra),                          // 10
			NOP,                                  // 11
		});

	{
		const ScopedGuard restore = [saved = IopThread::s_mode] { IopThread::s_mode = saved; };
		IopThread::s_mode = IopThreadMode::Threaded;
		ExpectNoSkip("IOP thread mode Threaded", SpinProgram());
	}
}

namespace
{
// A delay loop on t0: addiu -1 in the body or in the delay slot, NOPs around it.
std::vector<u32> CountdownProgram(bool step_in_slot, u32 nops)
{
	std::vector<u32> prog = {ADDIU(reg::s0, reg::zero, 1)};
	// A branch first, so the loop head starts a block of its own.
	prog.insert(prog.end(), {BEQ(reg::zero, reg::zero, 2), NOP, NOP});
	const u32 head = static_cast<u32>(prog.size());
	prog.insert(prog.end(), nops, NOP);
	if (!step_in_slot)
		prog.push_back(ADDIU(reg::t0, reg::t0, -1));
	const u32 branch = static_cast<u32>(prog.size());
	prog.push_back(BNE(reg::t0, reg::zero, Off(branch, head)));
	prog.push_back(step_in_slot ? ADDIU(reg::t0, reg::t0, -1) : NOP);
	prog.insert(prog.end(), {MFC0(reg::t7, kCp0Count), JR(reg::ra), NOP});
	return prog;
}

u64 s_countdown_start = 0;
void SeedCountdown()
{
	cpuRegs.GPR.n.t0.UD[0] = s_countdown_start;
}
} // namespace

// A countdown may skip laps, but every event test must see the counter and the cycle of the loop run lap by lap,
// wherever in a lap the event falls due, and whether it changes the counter or takes an interrupt.
TEST(EeInterpLoops, CountdownLoopIsSkippedUpToEachEvent)
{
	const ScopedInterpCacheEnv env;
	const ScopedVectorHandler irq_guard(0x80000200u, {ADDIU(reg::s1, reg::s1, 1), ADDIU(reg::t0, reg::zero, 2), ERET});
	const auto end_loop = []() { cpuRegs.GPR.n.t0.UD[0] = 1; };
	const auto interrupt = []() { cpuException(0x400, cpuRegs.branch); };

	for (const bool slot : {false, true})
	{
		for (const u32 nops : {0u, 3u})
		{
			const std::vector<u32> prog = CountdownProgram(slot, nops);
			for (const u64 start : {u64{0}, u64{1}, u64{2}, u64{3}, u64{40}, u64{0x7FFFFFFF}, u64{0xFFFFFFFF80000000},
					 ~u64{0}, u64{0x100000000}})
			{
				s_countdown_start = start;
				for (u64 distance = 20; distance <= 52; ++distance)
				{
					EventHook::on_fire = (distance & 1) ? +interrupt : +end_loop;
					RunAndCompareEvents("countdown", prog, distance, (distance % 3) ? u64{1} << 30 : u64{7}, (distance & 2) != 0, SeedCountdown);
				}
			}
			s_countdown_start = ~u64{0};
			EventHook::on_fire = end_loop;
			EXPECT_GT(RunAndCompareEvents("long countdown", prog, 20011, u64{1} << 30, true, SeedCountdown).skips, 0u)
				<< "slot " << slot << " nops " << nops;
		}
	}
	EventHook::on_fire = nullptr;
}

TEST(EeInterpLoops, OtherCountdownLoopsAreNotSkipped)
{
	const ScopedInterpCacheEnv env;
	s_countdown_start = 4000;
	const std::vector<u32> base = CountdownProgram(false, 1); // the step is word 5, the branch word 6, the slot word 7
	const auto no_skip = [](const char* label, const std::vector<u32>& prog) { ExpectNoSkip(label, prog, SeedCountdown); };

	std::vector<u32> by_two = base;
	by_two[5] = ADDIU(reg::t0, reg::t0, -2);
	no_skip("a step of two", by_two);
	std::vector<u32> twice = base;
	twice[4] = twice[5];
	no_skip("two steps a lap", twice);
	std::vector<u32> to_register = base;
	to_register[6] = BNE(reg::t0, reg::t1, Off(6, 4));
	no_skip("a limit in a register", to_register);
	std::vector<u32> other = base;
	other[7] = ADDIU(reg::t2, reg::t2, 1);
	no_skip("a second counter", other);
	std::vector<u32> likely = base;
	likely[6] = BNEL(reg::t0, reg::zero, Off(6, 4));
	no_skip("a likely branch", likely);

	const ScopedGuard restore = [saved = IopThread::s_mode] { IopThread::s_mode = saved; };
	IopThread::s_mode = IopThreadMode::Threaded;
	no_skip("IOP thread mode Threaded", base);
}

namespace
{
// The first event test resets the CPU, as a settings change or a state load at vsync does.
struct ResetInEventTest
{
	static inline u32 calls = 0;
	CpuEventTestFn saved = g_eventTestShared;
	ResetInEventTest() { g_eventTestShared = &Run; }
	~ResetInEventTest() { g_eventTestShared = saved; }
	static void Run()
	{
		if (++calls == 1)
			intCpu.Reset();
	}
};
} // namespace

TEST(EeInterpLoops, AResetInAnEventTestKeepsTheCycleCount)
{
	const ScopedInterpCacheEnv env;
	std::vector<u32> prog = {
		LUI(reg::a0, kRcnt0 >> 16),
		ADDIU(reg::t2, reg::zero, 99),
		ADDIU(reg::t3, reg::zero, 7),
		DIV(reg::t2, reg::t3),
	};
	PushAluRun(prog, 12);
	prog.push_back(LW(reg::t6, 0, reg::a0)); // its event test resets the CPU
	PushAluRun(prog, 12);
	prog.push_back(MFLO(reg::t7));
	prog.push_back(MFC0(reg::t1, kCp0Count));
	prog.push_back(JR(reg::ra));
	prog.push_back(NOP);

	const ResetInEventTest hook;
	const RunResult res = RunAndCompare(
		kProgPc, prog, [] { cpuRegs.nextEventCycle = 1u << 30; },
		[] {
			ResetTimer0();
			ResetInEventTest::calls = 0;
		});
	EXPECT_GE(ResetInEventTest::calls, 1u) << "no event test ran";
	EXPECT_EQ(res.cold.regs.cycle, res.stepped.regs.cycle) << "cold pass";
	EXPECT_EQ(res.warm.regs.cycle, res.stepped.regs.cycle) << "warm pass";
}

TEST(EeInterpLoops, SkippedLoopsKeepTheClockAtEveryCycleRate)
{
	const ScopedInterpCacheEnv env;
	for (s8 rate = -3; rate <= 3; ++rate)
	{
		EmuConfig.Speedhacks.EECycleRate = rate;
		EECycleRate::SyncToConfigured();
		ASSERT_EQ(EECycleRate::GetEffective(), rate);
		const std::string label = "EECycleRate " + std::to_string(rate);
		// Both loops keep to the step interpreter's clock at every event test.
		for (const u64 period : {u64{1}, u64{7}, u64{1} << 30})
		{
			const u64 countdown = RunAndCompareEvents(label.c_str(), {ADDIU(reg::s0, reg::zero, 400), ADDIU(reg::s0, reg::s0, -1),
				BNE(reg::s0, reg::zero, -2), NOP, JR(reg::ra), NOP}, u64{1} << 20, period, true).skips;
			const u64 spin = RunAndCompareEvents(label.c_str(), SpinProgram(), 3000, period, true).skips;
			if (period > 7 && rate < 2) // from 2 up a lap leaves cycles for the next one
				EXPECT_TRUE(countdown > 0 && spin > 0) << label << ": no laps skipped";
		}
	}
}

TEST(EeInterpLoops, BootLoopChainsBlocksButStopsAtEveryHook)
{
	const ScopedInterpCacheEnv env;
	const u32 main_pc = EELOAD_START + 0x400;
	LoadWords(kProgPc, {
		ADDIU(reg::t0, reg::zero, 3),        // 0
		ADDIU(reg::t0, reg::t0, -1),         // 1: loop, chains into itself
		BNE(reg::t0, reg::zero, Off(2, 1)),  // 2
		NOP,                                 // 3
		J(main_pc),                          // 4: main_pc is no hook yet, so this chains
		NOP,                                 // 5
	});
	LoadWords(main_pc, {ADDIU(reg::t3, reg::t3, 1), J(EELOAD_START), NOP});
	// The EELOAD_START hook makes main_pc a hook; the jump back to it must then reach the dispatcher.
	LoadWords(EELOAD_START, {ADDIU(reg::t2, reg::zero, 7), J(main_pc), NOP});
	LoadWords(EELOAD_START + 0x9c, {JAL(main_pc)});

	intCpu.Reset();
	ResetAndSeedBase(kProgPc);
	ASSERT_NE(NoJITImprovements::LookupOrBuildEEBlock(main_pc), nullptr);
	g_eeloadMain = 0;
	intEeExecuteBootForTest(main_pc, 64);
	const u32 found_main = g_eeloadMain;
	g_eeloadMain = 0;

	EXPECT_EQ(found_main, main_pc) << "the EELOAD_START hook did not fire";
	EXPECT_EQ(cpuRegs.pc, main_pc) << "the second jump to main_pc chained past the dispatcher";
	EXPECT_EQ(cpuRegs.GPR.n.t0.UL[0], 0u);
	EXPECT_EQ(cpuRegs.GPR.n.t2.UL[0], 7u);
	EXPECT_EQ(cpuRegs.GPR.n.t3.UL[0], 1u) << "main_pc ran other than once";
	EXPECT_GT(NoJITImprovements::GetTapeChainCountForTest(), 0u) << "the boot loop chained no blocks";
}
