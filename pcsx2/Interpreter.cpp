// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "Common.h"
#include "R5900OpcodeTables.h"
#include "R5900IssueModel.h"
#include "VMManager.h"
#include "Elfheader.h"
#include "Cache.h"
#include "EECycleRate.h"
#include "ee_divtrace.h"
#include "no-jit-improvements.h"

#include "DebugTools/PineCode.h"
#include "DebugTools/PineStep.h"
#include "DebugTools/PinePoint.h"
#include "DebugTools/PineRetire.h"
#include "DebugTools/PineTrace.h"
#include "DebugTools/Breakpoints.h"

#include "common/FastJmp.h"

#include <atomic>
#include <float.h>

using namespace R5900;		// for OPCODE and OpcodeImpl

extern int vu0branch;

static int branch2 = 0;
static u32 cpuBlockCycles = 0;		// 3 bit fixed point version of cycle count

// The issue model's state for the path being executed. Every instruction is
// charged what it adds to the path (R5900::Issue::Step) as it runs; where the
// path leaves, its exit is charged and the state starts over.
static R5900::Issue::State s_issue;

// Eighths of a cycle per model cycle: one cycle, two with dual issue off
// (Config.DIE clear), as every charge has been.
static __fi u32 intIssueEighths()
{
	return 8 * (2 - ((cpuRegs.CP0.n.Config >> 18) & 0x1));
}

#ifdef PCSX2_RECOMPILER_TESTS
static u64 s_issue_replays = 0;
u64 intIssueReplayCountForTest() { return s_issue_replays; }
#endif

static __noinline void intMaterializeIssue()
{
	const NoJITImprovements::EEBlockHeader* const block = NoJITImprovements::g_deferred.block;
	if (!block)
		return;
#ifdef PCSX2_RECOMPILER_TESTS
	++s_issue_replays;
#endif

	const u32 count = NoJITImprovements::g_deferred.count;
	const bool delay_ran = NoJITImprovements::g_deferred.delay_ran;
	const u32 eighths = NoJITImprovements::g_deferred.eighths;
	const u32* const codes = &NoJITImprovements::g_ee_pool_code[block->pool_offset];
	NoJITImprovements::g_deferred.block = nullptr;
	// The tape left the state alone, at a path's start. A block that carries a path on starts where that path is.
	NoJITImprovements::PathEntryState(*block, s_issue);

	u32 cycles = 0;
	u32 pc = block->start_pc;
	for (u32 i = 0; i < count; ++i, pc += 4)
		cycles += R5900::Issue::Step(s_issue, pc, codes[i]);
	if (delay_ran)
		cycles += R5900::Issue::Step(s_issue, pc, codes[block->instruction_count]);

	cpuBlockCycles += cycles * eighths;
}

static __fi void intIssueStep(u32 pc, u32 code)
{
	cpuBlockCycles += R5900::Issue::Step(s_issue, pc, code) * intIssueEighths();
}

static void intIssueEndPath(R5900::Issue::Exit exit)
{
	cpuBlockCycles += R5900::Issue::EndCost(s_issue, exit) * intIssueEighths();
	R5900::Issue::Reset(s_issue);
}

void intIssuePathBreak()
{
	NoJITImprovements::g_branch_handled = true;
	if (const NoJITImprovements::EEBlockHeader* const blk = NoJITImprovements::g_deferred.block)
	{
		if (!NoJITImprovements::g_deferred.delay_ran &&
			(blk->flags & NoJITImprovements::BLOCK_FLAG_ENDS_WITH_BRANCH) == 0 &&
			NoJITImprovements::g_deferred.count == blk->instruction_count) [[likely]]
		{
			cpuBlockCycles += NoJITImprovements::EEBlockHeader::Eighths(blk->not_taken_cost);
			NoJITImprovements::g_deferred.block = nullptr;
			return;
		}
		intMaterializeIssue();
	}
	intIssueEndPath(R5900::Issue::Exit::None);
}
static std::string disOut;
// Set by intSafeExitExecution (Cpu->ExitExecution), which hosts call from any
// thread, and taken on the CPU thread by intEventTest after the next branch.
static std::atomic<bool> intExitRequested{false};
static fastjmp_buf intJmpBuf;
static u32 intLastBranchTo;

void intEventTest();
[[noreturn]] static void intExitExecution();

static __fi void intBranchEventTest()
{
	if (static_cast<s64>(cpuRegs.cycle - cpuRegs.nextEventCycle) >= 0) [[unlikely]]
		intEventTest();
}

// Charge raw block cycles for a syscall handler the interpreter
// SKIPPED (FlushCache/iFlushCache under g_skip_flushcache_syscall), mirroring the
// JIT's recSYSCALL `s_nBlockCycles += 5650`. cpuBlockCycles is the same 3-bit
// fixed-point accumulator as the JIT's s_nBlockCycles with identical scaling
// (intUpdateCPUCycles == scaleblockcycles_calculation), so adding the same raw
// constant keeps the cycle-derived hardware (EE timers) in lockstep across the
// skip. Gated entirely by the caller; no effect in production.
void intChargeSkippedHandlerCycles(u32 raw_block_cycles)
{
	cpuBlockCycles += raw_block_cycles;
}

void intUpdateCPUCycles()
{
	// A deferred block stays on the tape: the words it has run are charged as a debt, which its exit's
	// whole-path total pays back. With no word run, the index would land in the previous block's slot.
	u32 prefix_debt = 0;
	if (const NoJITImprovements::EEBlockHeader* const block = NoJITImprovements::g_deferred.block) [[unlikely]]
	{
		const u32 n = NoJITImprovements::g_deferred.count + (NoJITImprovements::g_deferred.delay_ran ? 1u : 0u);
		if (n != 0)
			prefix_debt = NoJITImprovements::g_ee_pool_prefix[block->pool_offset + n - 1u] *
						  NoJITImprovements::g_deferred.eighths;
		cpuBlockCycles += prefix_debt;
	}

#ifdef PCSX2_RECOMPILER_TESTS
	const u32 raw_before = cpuBlockCycles;
#endif
	cpuRegs.cycle += NoJITImprovements::ScaleBlockCycles(cpuBlockCycles, EECycleRate::GetEffective());

#ifdef PCSX2_RECOMPILER_TESTS
	// Test hook: every charge scaled by (1024 + extra) / 1024, the fraction
	// carried from one charge to the next, as the recompiler's hook does.
	if (const u32 extra = R5900::Issue::g_testExtraPer1024)
	{
		static u64 s_acc = 0;
		s_acc += static_cast<u64>(raw_before - cpuBlockCycles) * extra;
		cpuRegs.cycle += s_acc >> 13;
		s_acc &= 0x1FFF;
	}
#endif
	cpuBlockCycles -= prefix_debt;
}

// A branch-likely not taken ends the block, as in the JIT: the clock moves on and events get their turn.
void intIssueLikelyNotTaken()
{
	NoJITImprovements::g_branch_handled = true;
	if (NoJITImprovements::g_deferred.block)
	{
		cpuBlockCycles += NoJITImprovements::EEBlockHeader::Eighths(NoJITImprovements::g_deferred.block->not_taken_cost);
		NoJITImprovements::g_deferred.block = nullptr;
	}
	else
	{
		intIssueEndPath(R5900::Issue::Exit::LikelyNotTaken);
	}
	if (Cpu == &intCpu)
	{
		intUpdateCPUCycles();
		intBranchEventTest();
	}
}

// A branch not taken ends the block after its delay slot, as in the JIT. The path's tail is charged here, not by
// the next Step, so the clock moves on before the next word runs.
static __fi void intSettleNotTaken()
{
	if (!s_issue.complete || s_issue.branch_code == 0) [[likely]]
		return;
	intIssueEndPath(R5900::Issue::ExitFor(s_issue, s_issue.branch_pc + 8));
	intUpdateCPUCycles();
	intBranchEventTest();
}

#ifdef PCSX2_RECOMPILER_TESTS
// Test-only counterpart of recEeScaleBlockCyclesForTest: the recompiler and the
// interpreter each have their own copy of the formulas, and the test wants them
// to agree. Restores cpuBlockCycles and cpuRegs.cycle.
u32 intScaleBlockCyclesForTest(u32 raw_block_cycles, u32* out_remainder)
{
	const u32 saved_block = cpuBlockCycles;
	const u32 saved_cycle = cpuRegs.cycle;
	cpuBlockCycles = raw_block_cycles;
	intUpdateCPUCycles();
	const u32 charge = cpuRegs.cycle - saved_cycle;
	if (out_remainder)
		*out_remainder = cpuBlockCycles;
	cpuBlockCycles = saved_block;
	cpuRegs.cycle = saved_cycle;
	return charge;
}
#endif

#ifdef ENABLE_PINE_DEBUGGER
// The issue model identifies the slot even when an untaken ordinary
// branch falls through to execI instead of entering doBranch.
bool intPrepareWord(u32 addr)
{
	return Cpu == &intCpu && PineRetire::Prepare(cpuRegs.pc - 4, cpuRegs.code, addr, s_issue.complete);
}

static bool s_retireSlot = false;
static u32 s_slotValue;

static void intCommitWord(u32 loaded)
{
	if (PineRetire::Commit(cpuRegs.pc, loaded) || CBreakPoints::CommitPineChanges(BREAKPOINT_EE))
	{
		VMManager::SetPaused(true);
		intExitExecution();
	}
}

void intCompleteWord(u32 loaded)
{
	// A taken branch still has to install its destination. Finish the
	// access after that, before an interrupt can replace the successor.
	if (cpuRegs.branch)
	{
		s_retireSlot = true;
		s_slotValue = loaded;
		return;
	}
	intUpdateCPUCycles();
	intCommitWord(loaded);
}

// Translation resets clear s_issue between debugger stops. Keep the
// partially charged path only for a validated interpreter continuation.
static struct
{
	R5900::Issue::State issue;
	u32 block_cycles;
	u32 last_target;
} s_slotPath;

static void intFinishStep()
{
	if (PineStep::Finish())
	{
		if (PineStep::Pending(BREAKPOINT_EE))
			s_slotPath = {s_issue, cpuBlockCycles, intLastBranchTo};
		VMManager::SetPaused(true);
		intExitExecution();
	}
}
#endif

static void intFinishBranch(u32 pc, u32 word)
{
	intUpdateCPUCycles();
#ifdef ENABLE_PINE_DEBUGGER
	if (PineCode::Active()) [[unlikely]]
		PineCode::Internal::Finish();
	if (s_retireSlot) [[unlikely]]
	{
		s_retireSlot = false;
		intCommitWord(s_slotValue);
	}
	if (PineRetire::Active() && PineRetire::ObservesTransfer(word))
		PineRetire::Transfer(pc, word);
	if (PineStep::Active(BREAKPOINT_EE)) [[unlikely]]
		intFinishStep();
#endif
	intBranchEventTest();
}

template <bool guarded = false>
static void execI()
{
	// execI is called for every instruction so it must remains as light as possible.
	// If you enable the next define, Interpreter will be much slower (around
	// ~4fps on 3.9GHz Haswell vs ~8fps (even 10fps on dev build))
	// Extra note: due to some cycle count issue PCSX2's internal debugger is
	// not yet usable with the interpreter
//#define EXTRA_DEBUG
	intSettleNotTaken();
#if (defined(EXTRA_DEBUG) || defined(PCSX2_DEVBUILD)) && (defined(ENABLE_PINE_DEBUGGER) || defined(ENABLE_QT_DEBUGGER))
	// A taken branch executes its slot recursively. A fallthrough may
	// reach it in the next iteration. Both were already checked.
	const bool points = CBreakPoints::HasAnyPoints();
	if (points && !cpuRegs.branch && !(s_issue.branch_pending && s_issue.branch_pc + 4 == cpuRegs.pc) &&
		!(guarded && PineStep::FallthroughSlot()))
	{
		if (CheckEEDebugStop(cpuRegs.pc))
		{
			VMManager::SetPaused(true);
			intExitExecution();
		}
	}
#endif

	const u32 pc = cpuRegs.pc;
	// We need to increase the pc before executing the memRead32. An exception could appears
	// and it expects the PC counter to be pre-incremented
	cpuRegs.pc += 4;

	// interprete instruction
	cpuRegs.code = memRead32( pc );

#ifdef ENABLE_PINE_DEBUGGER
	if constexpr (guarded)
	{
		// Check the branch and its slot together before the link or any
		// slot effect. An annulled slot may conservatively reject a guard.
		cpuRegs.pc = pc;
		const u32 bytes = R5900::Issue::IsBranch(cpuRegs.code) ? 8 : 4;
		if (!PineRetire::CheckDispatch(pc, bytes) ||
			(PineStep::Active(BREAKPOINT_EE) && PineStep::Enter(pc)))
		{
			VMManager::SetPaused(true);
			intExitExecution();
		}
		if (PineStep::FallthroughSlot())
			cpuRegs.branch = 1;
		cpuRegs.pc = pc + 4;
	}
#endif

	// The first word of the pattern IsSceMpegIsEndPattern looks for, before reading the other two.
	if (!guarded && CHECK_SKIPMPEGHACK && cpuRegs.branch == 0 && (cpuRegs.code & 0xffe0ffffu) == 0x8c800040u) [[unlikely]]
	{
		u32 tail[2];
		if (vtlb_memSafeReadBytes(pc + 4, tail, sizeof(tail)) &&
			NoJITImprovements::IsSceMpegIsEndPattern(cpuRegs.code, tail[0], tail[1]))
		{
			cpuRegs.GPR.n.v0.UD[0] = 1;
			const u32 target = cpuRegs.GPR.n.ra.UL[0];
			if (s_issue.steps != 0)
				intIssueEndPath(R5900::Issue::Exit::None);
			cpuBlockCycles += intIssueEighths();
			intLastBranchTo = target;
			cpuRegs.pc = target;
			intUpdateCPUCycles();
			intBranchEventTest();
			return;
		}
	}

	const OPCODE& opcode = GetCurrentInstruction();
#if 0
	static long int runs = 0;
	//use this to find out what opcodes your game uses. very slow! (rama)
	runs++;
	 //leave some time to startup the testgame
	if (runs > 1599999999)
	{
		 //find all opcodes beginning with "L"
		if (opcode.Name[0] == 'L')
		{
			Console.WriteLn ("Load %s", opcode.Name);
		}
	}
#endif

#if 0
	static long int print_me = 0;
	// Based on cycle
	// if ( cpuRegs.cycle > 0x4f24d714 )
	// Or dump from a particular PC (useful to debug handler/syscall)
	if (pc == 0x80000000)
	{
		print_me = 2000;
	}
	if (print_me)
	{
		print_me--;
		disOut.clear();
		disR5900Fasm(disOut, cpuRegs.code, pc);
		CPU_LOG( disOut.c_str() );
	}
#endif


	intIssueStep(pc, cpuRegs.code);
#ifdef ENABLE_PINE_DEBUGGER
	if constexpr (guarded)
	{
		if (PineCode::Active() && !PineCode::Internal::Issue(pc, cpuRegs.code, s_issue.complete, 0))
		{
			cpuRegs.pc = pc;
			VMManager::SetPaused(true);
			intExitExecution();
		}
	}
	const u32 ordinary = guarded && !s_issue.complete ? cpuRegs.code : 0;
#ifdef PCSX2_DEVBUILD
	if (PineTrace::EEInstructions()) [[unlikely]]
		PineTrace::EEIssue(pc, cpuRegs.code);
#endif
#if defined(EXTRA_DEBUG) || defined(PCSX2_DEVBUILD)
	const bool observe = points && (opcode.flags & IS_MEMORY) &&
		CBreakPoints::HasPineChanges(BREAKPOINT_EE, 0, 0, (opcode.flags & IS_STORE) ? MEMCHECK_WRITE : MEMCHECK_READ);
	if (observe)
	{
		const u32 va = cpuRegs.GPR.r[(cpuRegs.code >> 21) & 31].UL[0] + static_cast<s16>(cpuRegs.code);
		PinePoint::PrepareEE(pc, cpuRegs.code, va);
	}
#endif
#endif
	opcode.interpret();
#ifdef ENABLE_PINE_DEBUGGER
#if defined(EXTRA_DEBUG) || defined(PCSX2_DEVBUILD)
	if (observe && PinePoint::Pending(BREAKPOINT_EE))
	{
		if (guarded && PineStep::FallthroughSlot())
			cpuRegs.branch = 0;
		intCompleteWord(0);
	}
#endif
	if constexpr (guarded)
	{
		// A recursively executed slot gets its successor in intFinishBranch.
		if (PineCode::Active() && !cpuRegs.branch)
			PineCode::Internal::Finish();
		PineRetire::FinishInterpreterInstruction(pc, ordinary);
		if (PineStep::Active(BREAKPOINT_EE))
		{
			if (PineStep::FallthroughSlot())
				cpuRegs.branch = 0;
			intUpdateCPUCycles();
			intFinishStep();
		}
	}
#endif

#ifdef PCSX2_RECOMPILER_TESTS
	// One sample per retired instruction (including branch delay slots, which also
	// flow through execI). cpuRegs.pc now points at the next instruction to execute,
	// so a sample with pc=X is "architectural state just before executing X" — the
	// same point the JIT block hook captures for block entry X. Off unless
	// ee_divtrace::g_enabled was set for this frame (single relaxed load otherwise).
	// Test-hook only — release builds drop the per-instruction probe entirely.
	if (ee_divtrace::g_enabled.load(std::memory_order_relaxed))
		ee_divtrace::RecordSample(cpuRegs.pc);
#endif
}

static u32 execEEBlock(
	NoJITImprovements::EEBlockHeader& block
#ifdef PCSX2_RECOMPILER_TESTS
	, u32 park_pc = 0xFFFFFFFFu, u32 chain_budget = 0xFFFFFFFFu
#endif
)
{
	struct ScopedActiveBlock
	{
		explicit ScopedActiveBlock(u32 phys_page) { NoJITImprovements::BeginActiveBlock(phys_page); }
		~ScopedActiveBlock() { NoJITImprovements::ClearActiveBlock(); }
	} active_guard(block.phys_page);

	const u32 start_pc = block.start_pc;
	const u32* const codes = &NoJITImprovements::g_ee_pool_code[block.pool_offset];
	const NoJITImprovements::EEInterpretFn* const fns = &NoJITImprovements::g_ee_pool_fn[block.pool_offset];
	const u8 flags = block.flags;
	const bool ends_with_branch = (flags & NoJITImprovements::BLOCK_FLAG_ENDS_WITH_BRANCH) != 0;
	const bool ends_issue_path = (flags & NoJITImprovements::BLOCK_FLAG_ENDS_ISSUE_PATH) != 0;

	if (s_issue.complete ||
		(s_issue.steps != 0 && (block.skip_mpeg != 0 || (!s_issue.branch_pending && (start_pc & 0xFFF) == 0))))
	{
		intIssueEndPath(
			s_issue.complete ? R5900::Issue::ExitFor(s_issue, s_issue.branch_pc + 8) : R5900::Issue::Exit::None);
	}

	const u32 n = block.instruction_count;
	// An address error in a taken branch's delay slot leaves cpuRegs.branch set. The tape does not clear it.
	if (s_issue.steps == 0 && (ends_issue_path || block.goes_on) && cpuRegs.branch == 0)
	{
		const u32 eighths = intIssueEighths();
		NoJITImprovements::g_deferred.block = &block;
		NoJITImprovements::g_deferred.count = 0;
		NoJITImprovements::g_deferred.delay_ran = false;
		NoJITImprovements::g_deferred.eighths = eighths;
		return NoJITImprovements::ExecuteEEBlockTape(
			block, &cpuBlockCycles, eighths, &intLastBranchTo
#ifdef PCSX2_RECOMPILER_TESTS
			, park_pc, chain_budget
#endif
		);
	}

	u32 pc = start_pc;
	for (u32 i = 0; i < n; ++i, pc += 4)
	{
		intSettleNotTaken();
		if (cpuRegs.pc != pc || NoJITImprovements::ConsumeActiveBlockInvalidated()) [[unlikely]]
			break;

		cpuRegs.pc = pc + 4;
		cpuRegs.code = codes[i];
		intIssueStep(pc, codes[i]);
		fns[i]();

		if (ends_with_branch && i == n - 1)
			break;
		if (cpuRegs.pc != pc + 4 || NoJITImprovements::ConsumeActiveBlockInvalidated()) [[unlikely]]
			break;
	}
	return 1u;
}

static __noinline void intCheckWaitLoop(u32 tar)
{
	bool can_skip = true;
	if (tar != 0x81fc0)
	{
		if ((cpuRegs.pc - tar) < (4 * 10))
		{
			for (u32 i = tar; i < cpuRegs.pc; i += 4)
			{
				if (PSM(i) != 0)
				{
					can_skip = false;
					break;
				}
			}
		}
		else
			can_skip = false;
	}

	if (can_skip)
	{
		intUpdateCPUCycles();
		if (static_cast<s64>(cpuRegs.nextEventCycle - cpuRegs.cycle) > 0)
			cpuRegs.cycle = cpuRegs.nextEventCycle;
		else
			cpuRegs.nextEventCycle = cpuRegs.cycle;
		eeFastForwardKind |= IopThread::FastForward::Interpreter;
	}
}

namespace NoJITImprovements
{
	void IntMaterializeIssue()
	{
		intMaterializeIssue();
	}

	bool IntIsPathStart()
	{
		return s_issue.steps == 0;
	}

	void IntSetIssueState(const R5900::Issue::State& state)
	{
		s_issue = state;
	}

	void IntIssueEndPathForTarget(u32 target)
	{
		intIssueEndPath(R5900::Issue::ExitFor(s_issue, target));
	}

	void IntFinishTakenBranch(u32 target)
	{
		if (Cpu == &intCpu && intLastBranchTo == target && EmuConfig.Speedhacks.WaitLoop) [[unlikely]]
			intCheckWaitLoop(target);
		intLastBranchTo = target;
		cpuRegs.pc = target;
		cpuRegs.branch = 0;
		intUpdateCPUCycles();
		intBranchEventTest();
	}
}

static __fi void _doBranch_shared(u32 tar)
{
	NoJITImprovements::g_branch_handled = true;
#ifdef ENABLE_PINE_DEBUGGER
	if (PineStep::Active(BREAKPOINT_EE)) [[unlikely]]
	{
		if (Cpu == &intCpu && PineStep::Splitting(BREAKPOINT_EE))
		{
			PineStep::Suspend(BREAKPOINT_EE, tar);
			intFinishStep();
			return;
		}
		PineStep::Internal::slot = 1;
	}
#endif
	branch2 = cpuRegs.branch = 1;

	if (NoJITImprovements::g_deferred.block &&
		(NoJITImprovements::g_deferred.block->flags & NoJITImprovements::BLOCK_FLAG_HAS_CACHED_DELAY) != 0 &&
		NoJITImprovements::g_deferred.count == NoJITImprovements::g_deferred.block->instruction_count &&
		!NoJITImprovements::g_deferred.delay_ran)
	{
		const NoJITImprovements::EEBlockHeader* const block = NoJITImprovements::g_deferred.block;
		const u32 delay_pc = cpuRegs.pc;
		const u32 delay_idx = block->pool_offset + block->instruction_count;
		const u32 delay_code = NoJITImprovements::g_ee_pool_code[delay_idx];
		const NoJITImprovements::EEInterpretFn delay_fn = NoJITImprovements::g_ee_pool_fn[delay_idx];
		const u32 taken_eighths = NoJITImprovements::EEBlockHeader::Eighths(block->taken_cost);

		cpuRegs.pc = delay_pc + 4;
		cpuRegs.code = delay_code;
		NoJITImprovements::g_deferred.delay_ran = true;
		delay_fn();

		// branch being 0 means an exception was thrown, since only the exception
		// handler should ever clear it.
		if (cpuRegs.branch == 0)
			return;

		if (NoJITImprovements::g_deferred.block)
		{
			cpuBlockCycles += taken_eighths;
			NoJITImprovements::g_deferred.block = nullptr;
		}
		else
		{
			intIssueEndPath(R5900::Issue::ExitFor(s_issue, tar));
		}
	}
	else
	{
		if (NoJITImprovements::g_deferred.block)
			intMaterializeIssue();

#ifdef ENABLE_PINE_DEBUGGER
		if (PineCode::Active()) [[unlikely]]
			execI<true>();
		else
#endif
			execI();

		// branch being 0 means an exception was thrown, since only the exception
		// handler should ever clear it.
		if (cpuRegs.branch == 0)
			return;

		// The path ends after its delay slot. (An exception in the slot ended
		// it already, in cpuException.)
		intIssueEndPath(R5900::Issue::ExitFor(s_issue, tar));
	}

	if (Cpu == &intCpu && intLastBranchTo == tar && EmuConfig.Speedhacks.WaitLoop) [[unlikely]]
		intCheckWaitLoop(tar);
	intLastBranchTo = tar;
	cpuRegs.pc = tar;
	cpuRegs.branch = 0;
}

static void doBranch( u32 target )
{
	const u32 pc = cpuRegs.pc - 4;
	const u32 word = cpuRegs.code;
	_doBranch_shared( target );
	intFinishBranch(pc, word);
}

void intDoBranch(u32 target)
{
	//Console.WriteLn("Interpreter Branch ");
	const u32 pc = cpuRegs.pc - 4;
	const u32 word = cpuRegs.code;
	_doBranch_shared( target );

	if( Cpu == &intCpu )
		intFinishBranch(pc, word);
}

void intSetBranch()
{
	branch2 = /*cpuRegs.branch =*/ 1;
}

////////////////////////////////////////////////////////////////////
// R5900 Branching Instructions!
// These are the interpreter versions of the branch instructions.  Unlike other
// types of interpreter instructions which can be called safely from the recompilers,
// these instructions are not "recSafe" because they may not invoke the
// necessary branch test logic that the recs need to maintain sync with the
// cpuRegs.pc and delaySlot instruction and such.

namespace R5900 {
namespace Interpreter {
namespace OpcodeImpl {

/*********************************************************
* Jump to target                                         *
* Format:  OP target                                     *
*********************************************************/
// fixme: looking at the other branching code, shouldn't those _SetLinks in BGEZAL and such only be set
// if the condition is true? --arcum42

void J()
{
	doBranch(_JumpTarget_);
}

void JAL()
{
	// 0x3563b8 is the start address of the function that invalidate entry in TLB cache
	if (EmuConfig.Gamefixes.GoemonTlbHack) {
		if (_JumpTarget_ == 0x3563b8)
			GoemonUnloadTlb(cpuRegs.GPR.n.a0.UL[0]);
	}
	_SetLink(31);
	doBranch(_JumpTarget_);
}

/*********************************************************
* Register branch logic                                  *
* Format:  OP rs, rt, offset                             *
*********************************************************/

void BEQ()  // Branch if Rs == Rt
{
	if (cpuRegs.GPR.r[_Rs_].SD[0] == cpuRegs.GPR.r[_Rt_].SD[0])
		doBranch(_BranchTarget_);
	else
		intBranchEventTest();
}

void BNE()  // Branch if Rs != Rt
{
	if (cpuRegs.GPR.r[_Rs_].SD[0] != cpuRegs.GPR.r[_Rt_].SD[0])
		doBranch(_BranchTarget_);
	else
		intBranchEventTest();
}

/*********************************************************
* Register branch logic                                  *
* Format:  OP rs, offset                                 *
*********************************************************/

void BGEZ()    // Branch if Rs >= 0
{
	if(cpuRegs.GPR.r[_Rs_].SD[0] >= 0)
	{
		doBranch(_BranchTarget_);
	}
}

void BGEZAL() // Branch if Rs >= 0 and link
{
	_SetLink(31);
	if (cpuRegs.GPR.r[_Rs_].SD[0] >= 0)
	{
		doBranch(_BranchTarget_);
	}
}

void BGTZ()    // Branch if Rs >  0
{
	if (cpuRegs.GPR.r[_Rs_].SD[0] > 0)
	{
		doBranch(_BranchTarget_);
	}
}

void BLEZ()   // Branch if Rs <= 0
{
	if (cpuRegs.GPR.r[_Rs_].SD[0] <= 0)
	{
		doBranch(_BranchTarget_);
	}
}

void BLTZ()    // Branch if Rs <  0
{
	if (cpuRegs.GPR.r[_Rs_].SD[0] < 0)
	{
		doBranch(_BranchTarget_);
	}
}

void BLTZAL()  // Branch if Rs <  0 and link
{
	_SetLink(31);
	if (cpuRegs.GPR.r[_Rs_].SD[0] < 0)
	{
		doBranch(_BranchTarget_);
	}
}

/*********************************************************
* Register branch logic  Likely                          *
* Format:  OP rs, offset                                 *
*********************************************************/


void BEQL()    // Branch if Rs == Rt
{
	if(cpuRegs.GPR.r[_Rs_].SD[0] == cpuRegs.GPR.r[_Rt_].SD[0])
	{
		doBranch(_BranchTarget_);
	}
	else
	{
		cpuRegs.pc +=4;
		intIssueLikelyNotTaken();
	}
}

void BNEL()     // Branch if Rs != Rt
{
	if(cpuRegs.GPR.r[_Rs_].SD[0] != cpuRegs.GPR.r[_Rt_].SD[0])
	{
		doBranch(_BranchTarget_);
	}
	else
	{
		cpuRegs.pc +=4;
		intIssueLikelyNotTaken();
	}
}

void BLEZL()    // Branch if Rs <= 0
{
	if(cpuRegs.GPR.r[_Rs_].SD[0] <= 0)
	{
		doBranch(_BranchTarget_);
	}
	else
	{
		cpuRegs.pc +=4;
		intIssueLikelyNotTaken();
	}
}

void BGTZL()     // Branch if Rs >  0
{
	if(cpuRegs.GPR.r[_Rs_].SD[0] > 0)
	{
		doBranch(_BranchTarget_);
	}
	else
	{
		cpuRegs.pc +=4;
		intIssueLikelyNotTaken();
	}
}

void BLTZL()     // Branch if Rs <  0
{
	if(cpuRegs.GPR.r[_Rs_].SD[0] < 0)
	{
		doBranch(_BranchTarget_);
	}
	else
	{
		cpuRegs.pc +=4;
		intIssueLikelyNotTaken();
	}
}

void BGEZL()     // Branch if Rs >= 0
{
	if(cpuRegs.GPR.r[_Rs_].SD[0] >= 0)
	{
		doBranch(_BranchTarget_);
	}
	else
	{
		cpuRegs.pc +=4;
		intIssueLikelyNotTaken();
	}
}

void BLTZALL()   // Branch if Rs <  0 and link
{
	_SetLink(31);
	if(cpuRegs.GPR.r[_Rs_].SD[0] < 0)
	{
		doBranch(_BranchTarget_);
	}
	else
	{
		cpuRegs.pc +=4;
		intIssueLikelyNotTaken();
	}
}

void BGEZALL()   // Branch if Rs >= 0 and link
{
	_SetLink(31);
	if(cpuRegs.GPR.r[_Rs_].SD[0] >= 0)
	{
		doBranch(_BranchTarget_);
	}
	else
	{
		cpuRegs.pc +=4;
		intIssueLikelyNotTaken();
	}
}

/*********************************************************
* Register jump                                          *
* Format:  OP rs, rd                                     *
*********************************************************/
void JR()
{
	// 0x33ad48 and 0x35060c are the return address of the function (0x356250) that populate the TLB cache
	if (EmuConfig.Gamefixes.GoemonTlbHack) {
		const u32 add = cpuRegs.GPR.r[_Rs_].UL[0];
		if (add == 0x33ad48 || add == 0x35060c)
			GoemonPreloadTlb();
	}
	doBranch(cpuRegs.GPR.r[_Rs_].UL[0]);
}

void JALR()
{
	const u32 temp = cpuRegs.GPR.r[_Rs_].UL[0];

	if (_Rd_)  _SetLink(_Rd_);

	doBranch(temp);
}

} } }		// end namespace R5900::Interpreter::OpcodeImpl


// --------------------------------------------------------------------------------------
//  R5900cpu/intCpu interface (implementations)
// --------------------------------------------------------------------------------------

static void intReserve()
{
	// fixme : detect cpu for use the optimize asm code
}

static void intReset()
{
	NoJITImprovements::SettlePathGoesOn();
	// A reset in a sync's event test would otherwise drop the cycles a deferred block still owes.
	if (NoJITImprovements::g_deferred.block)
		intMaterializeIssue();
	NoJITImprovements::g_deferred = {};
	NoJITImprovements::g_branch_handled = false;
	R5900::Issue::Reset(s_issue);
	cpuBlockCycles = 0;
	cpuRegs.branch = 0;
	branch2 = 0;
	NoJITImprovements::ClearActiveBlock();
#ifdef ENABLE_PINE_DEBUGGER
	s_retireSlot = false;
#endif
	NoJITImprovements::ResetEEBlockCache();
}

// The event test instance for the IOP thread mode in effect. The interpreter's and the ARM64
// recompiler's event tests reach it through this pointer, which the IOP thread code sets with the mode.
CpuEventTestFn g_eventTestShared = &_cpuEventTest_Shared<IopThreadMode::Off>;

void intEventTest()
{
	// Perform counters, ints, and IOP updates:
	g_eventTestShared();

	// A relaxed load on every branch, and the acquire as a fence on the taken
	// path: a relaxed load that reads the release store of `true` in
	// intSafeExitExecution, followed by an acquire fence, synchronizes with
	// that store. `false` is stored only by this thread.
	if (intExitRequested.load(std::memory_order_relaxed)) [[unlikely]]
	{
		std::atomic_thread_fence(std::memory_order_acquire);
		intExitRequested.store(false, std::memory_order_relaxed);
#ifdef ENABLE_PINE_DEBUGGER
		// Untaken branches and counter reads can test events inside
		// either half. Let Finish service this exit after the guest event.
		if (PineStep::Splitting(BREAKPOINT_EE) || PineStep::Continuing(BREAKPOINT_EE))
			return;
#endif
		intExitExecution();
	}
}

// Leaves intExecute (or intStep) through intJmpBuf. Only the CPU thread may
// call it, and only from inside one of those two, which arm the buffer.
[[noreturn]] static void intExitExecution()
{
	if (NoJITImprovements::g_deferred.block)
		intMaterializeIssue();
	// The jump skips ScopedActiveBlock's destructor.
	NoJITImprovements::ClearActiveBlock();
	if (CHECK_EEREC)
		writebackCache();
	fastjmp_jmp(&intJmpBuf, 1);
}

// Cpu->ExitExecution. Callable from any thread, and while the CPU thread is
// outside intExecute: it only sets the request, which intEventTest takes after
// the next branch, with the instruction and its delay slot complete. A request
// made outside intExecute stays set, and the next intExecute leaves at its
// first event test, as the recompiler does.
static void intSafeExitExecution()
{
	intExitRequested.store(true, std::memory_order_release);
}

static void intCancelInstruction()
{
#ifdef ENABLE_PINE_DEBUGGER
	if (PineCode::Active())
		PineCode::Internal::Cancel();
	PineRetire::Cancel();
	if (PineStep::Active(BREAKPOINT_EE))
		intFinishStep();
#endif
	// See execute function.
	if (NoJITImprovements::g_deferred.block)
		intMaterializeIssue();
	// The jump skips ScopedActiveBlock's destructor.
	NoJITImprovements::ClearActiveBlock();
	fastjmp_jmp(&intJmpBuf, 0);
}

namespace
{
	struct BootHookPcs
	{
		u32 elf_entry_point = VMManager::Internal::GetCurrentELFEntryPoint();
		u32 eeload_main = g_eeloadMain;
		u32 eeload_exec = g_eeloadExec;
	};
} // namespace

static void intSetBootChainBarriers(const BootHookPcs& hooks)
{
	NoJITImprovements::SetChainBarrierPcs({EELOAD_START, hooks.eeload_main, hooks.eeload_exec, hooks.elf_entry_point});
}

// Fires the BIOS boot hook for the instruction at cpuRegs.pc. Returns true at the game ELF's entry point.
static bool intBootHooks(BootHookPcs& hooks)
{
	if (cpuRegs.pc == EELOAD_START)
	{
		// The EELOAD _start function is the same across all BIOS versions afaik
		const u32 mainjump = memRead32(EELOAD_START + 0x9c);
		if (mainjump >> 26 == 3) // JAL
			g_eeloadMain = ((EELOAD_START + 0xa0) & 0xf0000000U) | (mainjump << 2 & 0x0fffffffU);

		hooks.eeload_main = g_eeloadMain;
		intSetBootChainBarriers(hooks);
	}
	else if (cpuRegs.pc == hooks.eeload_main)
	{
		eeloadHook();
		if (VMManager::Internal::IsFastBootInProgress())
		{
			// See comments on this code in iR5900.cpp's recRecompile()
			const u32 typeAexecjump = memRead32(EELOAD_START + 0x470);
			const u32 typeBexecjump = memRead32(EELOAD_START + 0x5B0);
			const u32 typeCexecjump = memRead32(EELOAD_START + 0x618);
			const u32 typeDexecjump = memRead32(EELOAD_START + 0x600);
			if ((typeBexecjump >> 26 == 3) || (typeCexecjump >> 26 == 3) || (typeDexecjump >> 26 == 3)) // JAL to 0x822B8
				g_eeloadExec = EELOAD_START + 0x2B8;
			else if (typeAexecjump >> 26 == 3) // JAL to 0x82170
				g_eeloadExec = EELOAD_START + 0x170;
			else
				Console.WriteLn("intExecute: Could not enable launch arguments for fast boot mode; unidentified BIOS version! Please report this to the PCSX2 developers.");

			hooks.eeload_exec = g_eeloadExec;
		}

		hooks.elf_entry_point = VMManager::Internal::GetCurrentELFEntryPoint();
		intSetBootChainBarriers(hooks);
	}
	else if (cpuRegs.pc == hooks.eeload_exec)
	{
		eeloadHook2();
	}
	else if (cpuRegs.pc == hooks.elf_entry_point)
	{
		VMManager::Internal::EntryPointCompilingOnCPUThread();
		return true;
	}
	return false;
}

// One step of the loop that runs until the game ELF starts. Returns true at its entry point.
// The hooks fire at block starts, as in the JIT, so blocks chain into anything but a hook PC.
template <bool guarded>
static bool intBootStep(BootHookPcs& hooks)
{
	intSettleNotTaken();
	if (intBootHooks(hooks))
		return true;
	if constexpr (guarded)
		execI<true>();
	else if (NoJITImprovements::EEBlockHeader* const block = NoJITImprovements::LookupOrBuildEEBlock(cpuRegs.pc))
		execEEBlock(*block);
	else
		execI();
	return false;
}

#ifdef ENABLE_PINE_DEBUGGER
static void intContinueSlot()
{
	s_issue = s_slotPath.issue;
	cpuBlockCycles = s_slotPath.block_cycles;
	intLastBranchTo = s_slotPath.last_target;
	if (PineStep::FallthroughSlot())
	{
		// The ordinary untaken path already ran any branch event test.
		execI<true>();
		return;
	}
	if (PineStep::Enter(cpuRegs.pc))
	{
		intFinishStep();
		return;
	}

	// The branch has already linked. Rejoin its recursive slot and
	// epilogue using the target latched before the link write.
	const auto& branch = PineStep::Get();
	_doBranch_shared(PineStep::Successor());
	intFinishBranch(branch.pc, branch.word);
}
#endif

template <bool guarded>
static void intRun()
{
	// This will come back as zero the first time it runs, or on instruction cancel.
	// It will come back as nonzero when we exit execution.
	if (fastjmp_set(&intJmpBuf) != 0)
		return;

#ifdef ENABLE_PINE_DEBUGGER
	if (guarded && PineStep::Continuing(BREAKPOINT_EE))
		return intContinueSlot();
#endif

	for (;;)
	{
		if (!VMManager::Internal::HasBootedELF())
		{
			BootHookPcs hooks;
			intSetBootChainBarriers(hooks);
			while (!intBootStep<guarded>(hooks))
				;
		}
		else
		{
			while (true)
			{
				intSettleNotTaken();
				if constexpr (guarded)
					execI<true>();
				else if (NoJITImprovements::EEBlockHeader* const block = NoJITImprovements::LookupOrBuildEEBlock(cpuRegs.pc))
					execEEBlock(*block);
				else
					execI();
			}
		}
	}
}

static void intExecute()
{
#ifdef ENABLE_PINE_DEBUGGER
	// The block tape has none of the debugger's hooks, so any recording runs word by word.
	if (PineRetire::Guarded() || PineRetire::Active() || PineRetire::Calls() || PineTrace::EEInstructions() ||
		PineStep::Active(BREAKPOINT_EE) || PineCode::Active())
	{
		NoJITImprovements::SettlePathGoesOn();
		intRun<true>();
	}
	else
#endif
		intRun<false>();
}

static void intStep()
{
	// Arm the cancel target: intCancelInstruction (TLB miss / vtlb_Miss path)
	// longjmps to intJmpBuf, which only intExecute used to arm — a cancel
	// during a single Step (debugger stepping, recompiler_tests interp
	// oracle) jumped through an unarmed buffer straight to PC=0. A cancelled
	// instruction has already vectored via cpuException, so returning here
	// with pc on the exception vector is exactly one completed "step".
	if (fastjmp_set(&intJmpBuf) != 0)
		return;
	NoJITImprovements::SettlePathGoesOn();
#ifdef ENABLE_PINE_DEBUGGER
	if (PineRetire::Guarded() || PineRetire::Calls() || PineStep::Active(BREAKPOINT_EE) || PineCode::Active())
	{
		if (PineStep::Continuing(BREAKPOINT_EE))
			return intContinueSlot();
		execI<true>();
		if (PineStep::FallthroughSlot())
			execI<true>();
	}
	else
#endif
		execI();
}

#ifdef PCSX2_RECOMPILER_TESTS
u64 intEeExecuteCachedForTest(u32 park_pc, u32 max_iters)
{
	volatile u64 iters = 0;
	if (fastjmp_set(&intJmpBuf) != 0)
		return iters;

	while (cpuRegs.pc != park_pc && iters < max_iters)
	{
		intSettleNotTaken();
		if (NoJITImprovements::EEBlockHeader* const block = NoJITImprovements::LookupOrBuildEEBlock(cpuRegs.pc))
		{
			const u32 budget = static_cast<u32>(max_iters - iters - 1);
			const u32 blocks_run = execEEBlock(*block, park_pc, budget);
			iters = iters + blocks_run;
		}
		else
		{
			execI();
			iters = iters + 1;
		}
	}
	NoJITImprovements::SettlePathGoesOn();
	return iters;
}

u64 intEeExecuteBootForTest(u32 park_pc, u32 max_iters)
{
	volatile u64 iters = 0;
	if (fastjmp_set(&intJmpBuf) != 0)
		return iters;

	BootHookPcs hooks;
	intSetBootChainBarriers(hooks);
	while (cpuRegs.pc != park_pc && iters < max_iters)
	{
		if (intBootStep<false>(hooks))
			break;
		iters = iters + 1;
	}
	NoJITImprovements::SettlePathGoesOn();
	return iters;
}
#endif

static void intClear(u32 Addr, u32 Size)
{
	NoJITImprovements::SettlePathGoesOn();
	if (NoJITImprovements::g_deferred.block)
		intMaterializeIssue();
	NoJITImprovements::InvalidateEEBlockCache(Addr, Size);
}

static void intShutdown() {
	NoJITImprovements::SettlePathGoesOn();
	NoJITImprovements::g_deferred = {};
	NoJITImprovements::g_branch_handled = false;
	R5900::Issue::Reset(s_issue);
	cpuBlockCycles = 0;
	NoJITImprovements::ClearActiveBlock();
	NoJITImprovements::ResetEEBlockCache();
}

R5900cpu intCpu =
{
	intReserve,
	intShutdown,

	intReset,
	intStep,
	intExecute,

	intSafeExitExecution,
	intCancelInstruction,

	intClear
};
