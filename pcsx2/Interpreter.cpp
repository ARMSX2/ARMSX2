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

extern int vu0branch, vu1branch;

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

static __fi void intIssueStep(u32 pc, u32 code)
{
	cpuBlockCycles += R5900::Issue::Step(s_issue, pc, code) * intIssueEighths();
}

static void intIssueEndPath(R5900::Issue::Exit exit)
{
	cpuBlockCycles += R5900::Issue::EndCost(s_issue, exit) * intIssueEighths();
	R5900::Issue::Reset(s_issue);
}

void intIssueLikelyNotTaken()
{
	intIssueEndPath(R5900::Issue::Exit::LikelyNotTaken);
}

void intIssuePathBreak()
{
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
	const bool lowcycles = (cpuBlockCycles <= 40);
	const s8 cyclerate = EECycleRate::GetEffective();
	u32 scale_cycles = 0;

	if (cyclerate == 0 || lowcycles || cyclerate < -99 || cyclerate > 3)
		scale_cycles = cpuBlockCycles >> 3;

	else if (cyclerate > 1)
		scale_cycles = cpuBlockCycles >> (2 + cyclerate);

	else if (cyclerate == 1)
		scale_cycles = (cpuBlockCycles >> 3) / 1.3f; // Adds a mild 30% increase in clockspeed for value 1.

	else if (cyclerate == -1) // the mildest value.
		// These values were manually tuned to yield mild speedup with high compatibility
		scale_cycles = (cpuBlockCycles <= 80 || cpuBlockCycles > 168 ? 5 : 7) * cpuBlockCycles / 32;

	else
		scale_cycles = ((5 + (-2 * (cyclerate + 1))) * cpuBlockCycles) >> 5;

	// Ensure block cycle count is never less than 1.
	cpuRegs.cycle += (scale_cycles < 1) ? 1 : scale_cycles;

#ifdef PCSX2_RECOMPILER_TESTS
	const u32 raw_before = cpuBlockCycles;
#endif

	if (cyclerate > 1)
	{
		cpuBlockCycles &= (0x1 << (cyclerate + 2)) - 1;
	}
	else
	{
		cpuBlockCycles &= 0x7;
	}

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
}

#ifdef PCSX2_RECOMPILER_TESTS
// Test-only counterpart of recEeScaleBlockCyclesForTest: the interpreter keeps
// its own hand-written copy of the same seven formulas, so the characterization
// table drives both and requires them to agree. Restores cpuBlockCycles and
// cpuRegs.cycle.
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
	intEventTest();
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

static bool execCachedI(u32 pc, u32 code, const OPCODE& opcode)
{
	// A previous instruction can redirect execution without using an opcode
	// marked as a branch (for example, an exception). Stop at that boundary.
	if (cpuRegs.pc != pc)
		return false;

	cpuRegs.pc = pc + 4;
	cpuRegs.code = code;
	intIssueStep(pc, code);
	opcode.interpret();

#ifdef PCSX2_RECOMPILER_TESTS
	if (ee_divtrace::g_enabled.load(std::memory_order_relaxed))
		ee_divtrace::RecordSample(cpuRegs.pc);
#endif

	return (opcode.flags & IS_BRANCH) == 0 && cpuRegs.pc == (pc + 4);
}

static __fi void _doBranch_shared(u32 tar)
{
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
#ifdef ENABLE_PINE_DEBUGGER
	if (PineCode::Active()) [[unlikely]]
		execI<true>();
	else
#endif
		execI();

	// branch being 0 means an exception was thrown, since only the exception
	// handler should ever clear it.

	if( cpuRegs.branch != 0 )
	{
		// The path ends after its delay slot. (An exception in the slot ended
		// it already, in cpuException.)
		intIssueEndPath(R5900::Issue::ExitFor(s_issue, tar));

		if (Cpu == &intCpu)
		{
			if (intLastBranchTo == tar && EmuConfig.Speedhacks.WaitLoop)
			{
				intUpdateCPUCycles();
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
					if (static_cast<s64>(cpuRegs.nextEventCycle - cpuRegs.cycle) > 0)
						cpuRegs.cycle = cpuRegs.nextEventCycle;
					else
						cpuRegs.nextEventCycle = cpuRegs.cycle;
					eeFastForwardKind |= IopThread::FastForward::Interpreter;
				}
			}
		}
		intLastBranchTo = tar;
		cpuRegs.pc = tar;
		cpuRegs.branch = 0;
	}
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
		intEventTest();
}

void BNE()  // Branch if Rs != Rt
{
	if (cpuRegs.GPR.r[_Rs_].SD[0] != cpuRegs.GPR.r[_Rt_].SD[0])
		doBranch(_BranchTarget_);
	else
		intEventTest();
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
		intEventTest();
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
		intEventTest();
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
		intEventTest();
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
		intEventTest();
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
		intEventTest();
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
		intEventTest();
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
		intEventTest();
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
		intEventTest();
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
	R5900::Issue::Reset(s_issue);
	cpuRegs.branch = 0;
	branch2 = 0;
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
	fastjmp_jmp(&intJmpBuf, 0);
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
			// Avoid reloading every instruction.
			u32 elf_entry_point = VMManager::Internal::GetCurrentELFEntryPoint();
			u32 eeload_main = g_eeloadMain;
			u32 eeload_exec = g_eeloadExec;

			while (true)
			{
				execI<guarded>();

				if (cpuRegs.pc == EELOAD_START)
				{
					// The EELOAD _start function is the same across all BIOS versions afaik
					const u32 mainjump = memRead32(EELOAD_START + 0x9c);
					if (mainjump >> 26 == 3) // JAL
						g_eeloadMain = ((EELOAD_START + 0xa0) & 0xf0000000U) | (mainjump << 2 & 0x0fffffffU);

					eeload_main = g_eeloadMain;
				}
				else if (cpuRegs.pc == eeload_main)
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

						eeload_exec = g_eeloadExec;
					}

					elf_entry_point = VMManager::Internal::GetCurrentELFEntryPoint();
				}
				else if (cpuRegs.pc == eeload_exec)
				{
					eeloadHook2();
				}
				else if (cpuRegs.pc == elf_entry_point)
				{
					VMManager::Internal::EntryPointCompilingOnCPUThread();
					break;
				}
			}
		}
		else
		{
			while (true)
			{
				if constexpr (guarded)
					execI<true>();
				else if (!NoJITImprovements::ExecuteEEBlock(cpuRegs.pc, execCachedI))
					execI();
			}
		}
	}
}

static void intExecute()
{
#ifdef ENABLE_PINE_DEBUGGER
	if (PineRetire::Guarded() || PineRetire::Calls() || PineStep::Active(BREAKPOINT_EE) || PineCode::Active())
		intRun<true>();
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

static void intClear(u32 Addr, u32 Size)
{
	NoJITImprovements::InvalidateEEBlockCache(Addr, Size);
}

static void intShutdown() {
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
