// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "R3000A.h"
#include "Common.h"
#include "Config.h"
#include "VMManager.h"

#include "DebugTools/PineStep.h"
#include "DebugTools/PinePoint.h"
#include "DebugTools/Breakpoints.h"
#include "IopBios.h"
#include "IopHw.h"
#include "IopThread/EeBridge.h"
#include "IopThread/IopThreadMode.h"

#include <optional>

using namespace R3000A;

// Used to flag delay slot instructions when throwig exceptions.
bool iopIsDelaySlot = false;

static bool branch2 = 0;
static u32 branchPC;
#if defined(ENABLE_PINE_DEBUGGER) && (defined(EXTRA_DEBUG) || defined(PCSX2_DEVBUILD))
static bool s_changeWatch;
#else
static constexpr bool s_changeWatch = false;
#endif

static void doBranch(s32 tar);	// forward declared prototype

/*********************************************************
* Register branch logic                                  *
* Format:  OP rs, offset                                 *
*********************************************************/

void psxBGEZ()         // Branch if Rs >= 0
{
	if (_i32(_rRs_) >= 0) doBranch(_BranchTarget_);
}

void psxBGEZAL()   // Branch if Rs >= 0 and link
{
	_SetLink(31);
	if (_i32(_rRs_) >= 0)
	{
		doBranch(_BranchTarget_);
	}
}

void psxBGTZ()          // Branch if Rs >  0
{
	if (_i32(_rRs_) > 0) doBranch(_BranchTarget_);
}

void psxBLEZ()         // Branch if Rs <= 0
{
	if (_i32(_rRs_) <= 0) doBranch(_BranchTarget_);
}
void psxBLTZ()          // Branch if Rs <  0
{
	if (_i32(_rRs_) < 0) doBranch(_BranchTarget_);
}

void psxBLTZAL()    // Branch if Rs <  0 and link
{
	_SetLink(31);
	if (_i32(_rRs_) < 0)
		{
			doBranch(_BranchTarget_);
		}
}

/*********************************************************
* Register branch logic                                  *
* Format:  OP rs, rt, offset                             *
*********************************************************/

void psxBEQ()   // Branch if Rs == Rt
{
	if (_i32(_rRs_) == _i32(_rRt_)) doBranch(_BranchTarget_);
}

void psxBNE()   // Branch if Rs != Rt
{
	if (_i32(_rRs_) != _i32(_rRt_)) doBranch(_BranchTarget_);
}

/*********************************************************
* Jump to target                                         *
* Format:  OP target                                     *
*********************************************************/
void psxJ()
{
	// check for iop module import table magic
	u32 delayslot = iopMemRead32(psxRegs.pc);
	if (delayslot >> 16 == 0x2400 && irxImportExec(irxImportTableAddr(psxRegs.pc), delayslot & 0xffff))
		return;

	doBranch(_JumpTarget_);
}

void psxJAL()
{
	_SetLink(31);
	doBranch(_JumpTarget_);
}

/*********************************************************
* Register jump                                          *
* Format:  OP rs, rd                                     *
*********************************************************/
void psxJR()
{
	doBranch(_u32(_rRs_));
}

void psxJALR()
{
	const u32 target = _u32(_rRs_); // latch the target before linking
	if (_Rd_)
	{
		_SetLink(_Rd_);
	}
	doBranch(target);
}

#if defined(ENABLE_PINE_DEBUGGER) || defined(ENABLE_QT_DEBUGGER)
static bool CheckIOPDataAccess(u32 branch, u32 op, bool skip, bool stage)
{
	u32 size = IOPAccessSize(op);
	if (!size || !CBreakPoints::GetNumMemchecks())
		return false;

	const u32 base = (op >> 21) & 31;
	u32 value = psxRegs.GPR.r[base];
	// A link instruction supplies the new return address to its slot.
	if (branch && base)
	{
		const u32 major = branch >> 26;
		if ((major == 0 && (branch & 63) == 9 && ((branch >> 11) & 31) == base) ||
			(base == 31 && (major == 3 || (major == 1 && (branch & (1u << 20))))))
			value = psxRegs.pc + 8;
	}

	u32 effective = value + static_cast<s16>(op);
	switch (op >> 26)
	{
		case 0x22: case 0x2a: // LWL, SWL
			size = (effective & 3) + 1;
			effective &= ~3u;
			break;
		case 0x26: case 0x2e: // LWR, SWR
			size -= effective & 3;
			break;
	}

	const auto access = (op & (1u << 29)) ? MEMCHECK_WRITE : MEMCHECK_READ;
	const u32 pc = branch ? psxRegs.pc + 4 : psxRegs.pc;
#ifdef ENABLE_PINE_DEBUGGER
	u32 change_address = UINT32_MAX;
#endif
	for (const auto& check : CBreakPoints::GetMemChecks(BREAKPOINT_IOP))
	{
		if (!check.result || !(check.memCond & access))
			continue;

		u32 address = effective;
		if (check.pine)
		{
			// iopMemRead/Write mask the segment and map the low 8 MiB
			// through mirrors of the configured IOP RAM.
			if (address & 0x1f800000u)
				continue;
			address &= Ps2MemSize::ExposedIopRam - 1;
		}
		else if ((address & 0xc0000000u) == 0x80000000u)
			address &= 0x1fffffffu;

		if (address >= check.end || static_cast<u64>(address) + size <= check.start)
			continue;
#ifdef ENABLE_PINE_DEBUGGER
		if (check.pineChange || check.pineAfterAccess)
		{
			if (stage)
				change_address = address;
			continue;
		}
#endif
		if (skip || (!check.pine && check.hasCond && !check.cond.Evaluate()))
			continue;
		if (CBreakPoints::HandleMemCheckHit(BREAKPOINT_IOP, check.start, check.end, pc,
				address, size, access, effective) && (check.result & MEMCHECK_BREAK))
		{
			CBreakPoints::SetBreakpointTriggered(true, BREAKPOINT_IOP, check.pine, access, address);
			return true;
		}
	}
#ifdef ENABLE_PINE_DEBUGGER
	// Wait for all prospective checks on this instruction to let it proceed.
	if (change_address != UINT32_MAX)
		PinePoint::Stage(BREAKPOINT_IOP, pc, op, effective, change_address, size, access);
#endif
	return false;
}

bool CheckIOPDebugStop()
{
	const u32 pc = psxRegs.pc;
#ifdef ENABLE_PINE_DEBUGGER
	PinePoint::Dispatch dispatch(BREAKPOINT_IOP, pc);
	PinePoint::Cancel(BREAKPOINT_IOP);
#endif
	const bool skip = CBreakPoints::CheckSkipFirst(BREAKPOINT_IOP, pc);
	if (skip)
	{
		CBreakPoints::ClearSkipFirst(BREAKPOINT_IOP);
		CBreakPoints::CommitClearSkipFirst(BREAKPOINT_IOP);
#ifdef ENABLE_PINE_DEBUGGER
		if (!CBreakPoints::HasPineChanges(BREAKPOINT_IOP))
#endif
			return false;
	}

	const u32 op = iopMemRead32(pc);
	const bool slot = IOPHasDelaySlot(op);
	for (u32 offset = 0; !skip && offset <= (slot ? 4u : 0u); offset += 4)
	{
		const u32 target = pc + offset;
		if (!CBreakPoints::IsAddressBreakPoint(BREAKPOINT_IOP, target))
			continue;
		const auto* condition = CBreakPoints::GetBreakPointCondition(BREAKPOINT_IOP, target);
		if (condition && !condition->pine && !condition->Evaluate())
			continue;
		if (CBreakPoints::HandleBreakpointHit(BREAKPOINT_IOP, target))
		{
			CBreakPoints::SetBreakpointTriggered(true, BREAKPOINT_IOP,
				CBreakPoints::IsPineBreakpoint(BREAKPOINT_IOP, target));
			return true;
		}
	}
	return slot ? CheckIOPDataAccess(op, iopMemRead32(pc + 4), skip, !s_changeWatch) :
	              CheckIOPDataAccess(0, op, skip, !s_changeWatch);
}
#endif

static __fi void execI()
{
	// Inject IRX hack
	if (psxRegs.pc == 0x1630 && EmuConfig.CurrentIRX.length() > 3) {
		if (iopMemRead32(0x20018) == 0x1F) {
			// FIXME do I need to increase the module count (0x1F -> 0x20)
			iopMemWrite32(0x20094, 0xbffc0000);
		}
	}

	psxRegs.code = iopMemRead32(psxRegs.pc);

#ifdef ENABLE_PINE_DEBUGGER
	// Snapshot after any interpreter overrides and the actual link write.
	// In particular, an untaken branch executes its slot on the next pass.
	if (s_changeWatch)
		CheckIOPDataAccess(0, psxRegs.code, true, true);
#endif

	PSXCPU_LOG("%s", disR3000AF(psxRegs.code, psxRegs.pc));

	psxRegs.pc+= 4;
	psxRegs.cycle++;

	psxBSC[psxRegs.code >> 26]();
}

static __fi void executeBranchSlot(u32 target, bool stepping)
{
	branch2 = iopIsDelaySlot = true;
	branchPC = target;
	execI();
	PSXCPU_LOG("\n");
	iopIsDelaySlot = false;
#ifdef ENABLE_PINE_DEBUGGER
	if (stepping && PineStep::Get().exception)
		return;
#endif
	psxRegs.pc = branchPC;

	if (!stepping && !s_changeWatch)
		iopEventTest();
}

static void doBranch(s32 tar) {
	if (tar == 0x0)
		DevCon.Warning("[R3000 Interpreter] Warning: Branch to 0x0!");

	// When upgrading the IOP, there are two resets, the second of which is a 'fake' reset
	// This second 'reset' involves UDNL calling SYSMEM and LOADCORE directly, resetting LOADCORE's modules
	// This detects when SYSMEM is called and clears the modules then
	if(tar == 0x890)
	{
		DevCon.WriteLn(Color_Gray, "R3000 Debugger: Branch to 0x890 (SYSMEM). Clearing modules.");
		R3000SymbolGuardian.ClearIrxModules();
	}

	// Override the memory size argument to IOPBOOT
	if(static_cast<u32>(tar) == 0xbfc4a000) {
		psxRegs.GPR.n.a0 = Ps2MemSize::ExposedIopRam >> 20;
	}

	const bool stepping = PinePoint::Serialized() && PineStep::Active(BREAKPOINT_IOP);
#ifdef ENABLE_PINE_DEBUGGER
	if (stepping)
	{
		if (psxCpu == &psxInt && PineStep::Splitting(BREAKPOINT_IOP))
		{
			// intRunBlock accounts for the branch and returns its remaining budget.
			PineStep::Suspend(BREAKPOINT_IOP, static_cast<u32>(tar));
			return;
		}
		PineStep::Internal::slot = 1;
	}
#endif
	executeBranchSlot(static_cast<u32>(tar), stepping);
}

// Interpret exactly one IOP instruction at psxRegs.pc, then return. This is the
// ARM64 IOP recompiler's per-instruction fallback for opcodes it cannot yet compile.
// It mirrors the interpreter's inner step: execI() reads the op, advances pc, charges
// one cycle and dispatches; for a branch opcode the interpreter's doBranch runs the
// delay slot, redirects pc and runs the IOP event test, exactly as in intExecuteBlock.
// It must NOT end the IOP timeslice (that is driven by the rec's recExecuteBlock loop
// via iopCycleEE).
void iopExecuteOneInst()
{
	execI();
}

static void intReserve() {
}

static void intAlloc() {
}

static void intReset() {
	intAlloc();
}

template <bool guarded>
static s32 intRunBlock(s32 eeCycles)
{
	psxRegs.iopBreak = 0;
	psxRegs.iopCycleEE = eeCycles;
	u64 lastIOPCycle = 0;

#ifdef ENABLE_PINE_DEBUGGER
	// Resume inside the original slice, even if issuing the branch
	// consumed the entire budget. Finish stops before the next event.
	const bool continuing = guarded && PineStep::Continuing(BREAKPOINT_IOP);
#else
	constexpr bool continuing = false;
#endif
#if (defined(EXTRA_DEBUG) || defined(PCSX2_DEVBUILD)) && (defined(ENABLE_PINE_DEBUGGER) || defined(ENABLE_QT_DEBUGGER))
	const bool probe = PinePoint::Serialized() && CBreakPoints::HasAnyPoints();
#endif
	while (psxRegs.iopCycleEE > 0 || continuing)
	{
		lastIOPCycle = psxRegs.cycle;
		if (!continuing && (psxHu32(HW_ICFG) & 8) && ((psxRegs.pc & 0x1fffffffU) == 0xa0 || (psxRegs.pc & 0x1fffffffU) == 0xb0 || (psxRegs.pc & 0x1fffffffU) == 0xc0))
			psxBiosCall();

		branch2 = 0;
#if (defined(EXTRA_DEBUG) || defined(PCSX2_DEVBUILD)) && (defined(ENABLE_PINE_DEBUGGER) || defined(ENABLE_QT_DEBUGGER))
		bool checked_slot = false;
#endif
		bool stopped = false;
		while (!branch2)
		{
#if (defined(EXTRA_DEBUG) || defined(PCSX2_DEVBUILD)) && (defined(ENABLE_PINE_DEBUGGER) || defined(ENABLE_QT_DEBUGGER))
			if (!checked_slot && probe && CheckIOPDebugStop())
			{
				stopped = true;
				break;
			}
			// A taken branch executes its slot inside doBranch. Fallthrough
			// returns here for the same slot, which was already checked.
			checked_slot = !checked_slot && probe && IOPHasDelaySlot(iopMemRead32(psxRegs.pc));
#endif
#ifdef ENABLE_PINE_DEBUGGER
			const bool stepping = guarded && PineStep::Active(BREAKPOINT_IOP);
			if (stepping)
			{
				if (PineStep::Enter(psxRegs.pc))
				{
					stopped = true;
					break;
				}
				iopIsDelaySlot = PineStep::FallthroughSlot();
			}
			if (continuing && !iopIsDelaySlot)
				executeBranchSlot(PineStep::Successor(), true);
			else
#endif
				execI();
			// The next pass runs the delay slot of a branch that was not taken. A J that was not
			// taken is an import call, which has returned.
			iopIsDelaySlot = !branch2 && IOPHasDelaySlot(psxRegs.code) && (psxRegs.code >> 26) != 2;
#ifdef ENABLE_PINE_DEBUGGER
			if constexpr (guarded)
			{
				if ((s_changeWatch && CBreakPoints::CommitPineChanges(BREAKPOINT_IOP)) || (stepping && PineStep::Finish()))
				{
					stopped = true;
					break;
				}
				if (branch2)
					iopEventTest();
			}
#endif
		}

		if ((psxHu32(HW_ICFG) & (1 << 3)))
		{
			// F = gcd(PS2CLK, PSXCLK) = 230400
			const u32 cnum = 1280; // PS2CLK / F
			const u32 cdenom = 147; // PSXCLK / F

			//One of the Iop to EE delta clocks to be set in PS1 mode.
			const u32 t = ((cnum * (psxRegs.cycle - lastIOPCycle)) + psxRegs.iopCycleEECarry);
			psxRegs.iopCycleEE -= t / cdenom;
			psxRegs.iopCycleEECarry = t % cdenom;
		}
		else
		{ 
			//default ps2 mode value
			psxRegs.iopCycleEE -= (psxRegs.cycle - lastIOPCycle) * 8;
		}
		if (stopped)
		{
			iopIsDelaySlot = false;
			if (!PineStep::Stopped())
				psxRegs.code = iopMemRead32(psxRegs.pc);
			if (VMManager::HasValidVM())
				EeBridge::RequestPause();
			break;
		}
	}

	return psxRegs.iopBreak + psxRegs.iopCycleEE;
}

static s32 intExecuteBlock(s32 eeCycles)
{
#ifdef ENABLE_PINE_DEBUGGER
#if defined(EXTRA_DEBUG) || defined(PCSX2_DEVBUILD)
	if (PinePoint::Serialized() && CBreakPoints::GetNumMemchecks() &&
		CBreakPoints::HasPineChanges(BREAKPOINT_IOP))
	{
		s_changeWatch = true;
		const s32 result = intRunBlock<true>(eeCycles);
		s_changeWatch = false;
		return result;
	}
#endif
	return PinePoint::Serialized() && PineStep::Active(BREAKPOINT_IOP) ? intRunBlock<true>(eeCycles) : intRunBlock<false>(eeCycles);
#else
	return intRunBlock<false>(eeCycles);
#endif
}

static void intClear(u32 Addr, u32 Size) {
}

static void intShutdown() {
}

R3000Acpu psxInt = {
	intReserve,
	intReset,
	intExecuteBlock,
	intClear,
	intShutdown
};
