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
#include "no-jit-improvements.h"

#include <algorithm>
#include <bit>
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

// The addresses the interpreter hooks: where execI adds a module to the boot list, and the entries of SYSMEM and IOPBOOT.
static constexpr u32 kIrxHookPc = 0x1630;
static constexpr u32 kSysmemEntry = 0x890;
static constexpr u32 kIopbootEntry = 0xbfc4a000;

static __fi void execI()
{
	// Inject IRX hack
	if (psxRegs.pc == kIrxHookPc && EmuConfig.CurrentIRX.length() > 3) {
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

static __fi void doBranchHooks(u32 tar)
{
	if (tar == 0x0)
		DevCon.Warning("[R3000 Interpreter] Warning: Branch to 0x0!");

	// When upgrading the IOP, there are two resets, the second of which is a 'fake' reset
	// This second 'reset' involves UDNL calling SYSMEM and LOADCORE directly, resetting LOADCORE's modules
	// This detects when SYSMEM is called and clears the modules then
	if(tar == kSysmemEntry)
	{
		DevCon.WriteLn(Color_Gray, "R3000 Debugger: Branch to 0x890 (SYSMEM). Clearing modules.");
		R3000SymbolGuardian.ClearIrxModules();
	}

	// Override the memory size argument to IOPBOOT
	if(tar == kIopbootEntry) {
		psxRegs.GPR.n.a0 = Ps2MemSize::ExposedIopRam >> 20;
	}
}

static void doBranch(s32 tar) {
	doBranchHooks(static_cast<u32>(tar));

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

static __fi void Ps1BiosHook()
{
	if ((psxHu32(HW_ICFG) & 8) && ((psxRegs.pc & 0x1fffffffU) == 0xa0 || (psxRegs.pc & 0x1fffffffU) == 0xb0 || (psxRegs.pc & 0x1fffffffU) == 0xc0))
		psxBiosCall();
}

static __fi void AccountIteration(u64 lastIOPCycle)
{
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
		if (!continuing)
			Ps1BiosHook();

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

		AccountIteration(lastIOPCycle);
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

// The IOP's blocks, a smaller version of the EE's (see the top of no-jit-improvements.cpp). The words block, tape, link
// and step loop (intRunBlock here) mean the same. An IOP instruction costs one cycle, so there are no paths to charge.
// A write to a line that holds code moves the generation of its page on, which ends the page's blocks, and moves
// s_link_epoch on, so that every link is checked again. BuildIopBlock makes a block, intExecuteBlock runs them.
namespace
{
	struct IopTapeOp;
	struct IopExecCtx;

#if EE_TAPE_DIRECT_THREADED
	using IopTapeFn = void EE_TAPE_CC (*)(const IopTapeOp* op, u32* gpr, u8* ram, IopExecCtx* ctx);
#else
	using IopTapeFn = const IopTapeOp* (*)(const IopTapeOp* op, u32* gpr, u8* ram, IopExecCtx* ctx);
#endif

	struct IopTapeOp
	{
		IopTapeFn fn;
		u8 rd;
		u8 rs;
		u8 rt;
		u8 meta; // instruction index in the block
		u32 imm;
	};
	static_assert(sizeof(IopTapeOp) == 16);

	struct alignas(64) IopBlockHeader
	{
		u32 start_pc;
		u32 phys_page;
		u32 page_gen;
		u32 cache_gen; // 0 never matches, written last
		u32 pool_offset;
		u32 taken_pc;
		u32 last_code;
		u8 insn_count; // the cycles the terminator charges
		u8 body_end; // ops below this index stop when the block goes stale under them
		IopBlockHeader* taken_link;
		IopBlockHeader* fallthrough_link;
		u64 taken_epoch; // s_link_epoch when the link was checked, 0 for none
		u64 fallthrough_epoch;
	};
	static_assert(sizeof(IopBlockHeader) == 64);

	// curBlock and cycleBase are stored apart each block, so keep them from sharing one paired load.
	struct IopExecCtx
	{
		u64 iterStartCycle;
		IopBlockHeader* curBlock;
		u32 branchTarget;
		u32 ramMask;
		u64 cycleBase;
		u64 takenCycle; // the clock at the last taken branch; SettleTaken has done its accounting up to iterStartCycle
		u64 quietUntil; // before this clock a taken branch meets no event and not the slice's end. A call-out clears it.
		u8 branchTaken;
		u8 sliceDone;
	};

	constexpr u32 kIopTapeMaxInsns = 192;
	constexpr u32 kIopBlockCacheSize = 16384;
	constexpr u32 kIopPoolCapacity = 131072;
	constexpr u32 kIopTrackedPages = Ps2MemSize::TotalIopRam >> 12;

	// One bit for each 64 bytes of a page that hold block code. IRX modules keep their data next to their
	// code, so a write elsewhere in the page must not cost the page its blocks.
	alignas(64) u64 s_code_lines[kIopTrackedPages];
	u32 s_page_gen[kIopTrackedPages];
	IopBlockHeader s_blocks[kIopBlockCacheSize];
	alignas(64) IopTapeOp s_pool_tape[kIopPoolCapacity];
	u32 s_pool_code[kIopPoolCapacity];
	u32 s_cache_gen = 1;
	u32 s_pool_cursor = 0;
	u64 s_link_epoch = 1;

#ifdef PCSX2_RECOMPILER_TESTS
	// The core tests' switch and counters.
	bool s_tape_enabled_for_test = true;
	u64 s_tape_op_count = 0;
	u64 s_tape_chain_count = 0;
	u64 s_tape_idle_trips = 0;
#endif
} // namespace

// Can run under a tape (a store that wraps a page generation): it only ever kills headers,
// so the running block stops at its next check.
static void ResetIopBlockCache()
{
	if (++s_cache_gen == 0)
	{
		for (IopBlockHeader& b : s_blocks)
			b.cache_gen = 0;
		s_cache_gen = 1;
	}
	s_pool_cursor = 0;
	s_link_epoch++;
	std::memset(s_code_lines, 0, sizeof(s_code_lines));
}

// The lines of a page from byte offset first to last, both included.
static __fi u64 LineMask(u32 first, u32 last)
{
	return (~0ull << (first >> 6)) & (~0ull >> (63 - (last >> 6)));
}

static __noinline void OnCodePageWritten(u32 page)
{
	if (++s_page_gen[page] == 0) [[unlikely]]
	{
		ResetIopBlockCache();
		return;
	}
	s_code_lines[page] = 0;
	s_link_epoch++;
}

void psxIntNotifyRamWrite(u32 mem, u32 bytes)
{
	if ((mem & 0x1F800000u) || !bytes)
		return;
	const u32 mask = Ps2MemSize::ExposedIopRam - 1;
	u32 addr = mem & mask;
	for (u32 left = bytes > mask ? mask + 1 : bytes; left;)
	{
		const u32 first = addr & 0xFFF;
		const u32 size = std::min(left, 0x1000 - first);
		if (s_code_lines[addr >> 12] & LineMask(first, first + size - 1)) [[unlikely]]
			OnCodePageWritten(addr >> 12);
		addr = (addr + size) & mask;
		left -= size;
	}
}

static __fi u32 CacheIndex(u32 pc)
{
	return ((pc >> 2) ^ (pc >> 18)) & (kIopBlockCacheSize - 1);
}

static __fi bool IsBlockLive(const IopBlockHeader* b)
{
	return b->cache_gen == s_cache_gen && b->page_gen == s_page_gen[b->phys_page];
}

static __fi bool IsChainable(const IopBlockHeader* b, u32 pc)
{
	return b && b->start_pc == pc && IsBlockLive(b);
}

// What iopEventTest sets iopNextEventCycle to while neither the counters nor a pending event are due. Returns the
// cycles until the first of them, which is 0 or less when one is.
static __fi s64 NextEventCycle(u64 cycle, u64* next)
{
	const u64 start = psxNextStartCounter;
	const s32 delta = psxNextDeltaCounter;
	*next = cycle + iopWaitCycles;
	if (delta < static_cast<s32>(*next - start))
		*next = start + delta;
	s64 due_in = static_cast<s64>(delta) - static_cast<s32>(cycle - start);
	for (u32 pending = psxRegs.interrupt; pending != 0; pending &= pending - 1u)
	{
		const u32 n = std::countr_zero(pending);
		const u64 set_at = psxRegs.sCycle[n];
		const s32 wait = psxRegs.eCycle[n];
		if (static_cast<s32>(*next - set_at) > wait)
			*next = set_at + wait;
		due_in = std::min(due_in, static_cast<s64>(wait) - static_cast<s32>(cycle - set_at));
	}
	return due_in;
}

// Taken branches before quietUntil only move the clock. Does what the last of them left.
static __fi void SettleTaken(IopExecCtx* ctx)
{
	ctx->quietUntil = 0;
	if (ctx->takenCycle == ctx->iterStartCycle)
		return;
	psxRegs.iopCycleEE -= (ctx->takenCycle - ctx->iterStartCycle) * 8;
	ctx->iterStartCycle = ctx->takenCycle;
	NextEventCycle(ctx->takenCycle, &psxRegs.iopNextEventCycle);
}

// Leaves pc, code and cycle exactly as execI has them while instruction `index` runs.
static __fi void SyncForCall(IopExecCtx* ctx, u32 index)
{
	SettleTaken(ctx);
	const IopBlockHeader* const blk = ctx->curBlock;
	psxRegs.pc = blk->start_pc + ((index + 1u) << 2);
	psxRegs.code = s_pool_code[blk->pool_offset + index];
	psxRegs.cycle = ctx->cycleBase + index + 1;
}

static __fi bool MustStopAfter(const IopExecCtx* ctx, u32 index)
{
	return index < ctx->curBlock->body_end && !IsBlockLive(ctx->curBlock);
}

#define IOP_ARGS const IopTapeOp *op, u32 *gpr, u8 *ram, IopExecCtx *ctx
#ifdef PCSX2_RECOMPILER_TESTS
#define IOP_NOTE_CHAIN() (++s_tape_chain_count)
#else
#define IOP_NOTE_CHAIN() ((void)0)
#endif

#if EE_TAPE_DIRECT_THREADED
#define IOP_RET void EE_TAPE_CC
#define IOP_COLD [[gnu::cold, gnu::noinline]]
#define IOP_NEXT() \
	do \
	{ \
		const IopTapeOp* const next_ = op + 1; \
		EE_TAPE_MUSTTAIL return next_->fn(next_, gpr, ram, ctx); \
	} while (0)
#define IOP_TAIL(...) \
	do \
	{ \
		EE_TAPE_MUSTTAIL return (__VA_ARGS__)(op, gpr, ram, ctx); \
	} while (0)
#define IOP_CHAIN_TO(blk_) \
	do \
	{ \
		IopBlockHeader* const chained_ = (blk_); \
		ctx->curBlock = chained_; \
		const IopTapeOp* const first_ = &s_pool_tape[chained_->pool_offset]; \
		EE_TAPE_MUSTTAIL return first_->fn(first_, gpr, ram, ctx); \
	} while (0)
#define IOP_STOP() return
#else
#define IOP_RET const IopTapeOp*
#define IOP_COLD __noinline
#define IOP_NEXT() return op + 1
#define IOP_TAIL(...) return (__VA_ARGS__)(op, gpr, ram, ctx)
#define IOP_CHAIN_TO(blk_) \
	do \
	{ \
		IopBlockHeader* const chained_ = (blk_); \
		ctx->curBlock = chained_; \
		return &s_pool_tape[chained_->pool_offset]; \
	} while (0)
#define IOP_STOP() return nullptr
#endif

IOP_COLD static IOP_RET Op_Generic(IOP_ARGS)
{
	SyncForCall(ctx, op->meta);
	const u32 next_pc = psxRegs.pc;
	psxBSC[psxRegs.code >> 26]();
	if (psxRegs.pc != next_pc || MustStopAfter(ctx, op->meta)) [[unlikely]]
		IOP_STOP();
	IOP_NEXT();
}

static __fi bool IsExceptionWord(u32 code)
{
	return (code >> 26) == 0 && ((code & 0x3F) == 0x0C || (code & 0x3F) == 0x0D);
}

// After an instruction that ends the tape or runs without it: as intRunBlock does, but only for a slot that looks at it,
// because the tape does not clear the flag behind any other.
static __fi void UpdateUntakenSlot()
{
	iopIsDelaySlot = !branch2 && IOPHasDelaySlot(psxRegs.code) && (psxRegs.code >> 26) != 2 &&
					 IsExceptionWord(iopMemRead32(psxRegs.pc));
}

// SYSCALL, BREAK, and branches whose delay slot only the step loop can run.
IOP_COLD static IOP_RET Op_CallAndStop(IOP_ARGS)
{
	SyncForCall(ctx, op->meta);
	psxBSC[psxRegs.code >> 26]();
	UpdateUntakenSlot();
	IOP_STOP();
}

// rd, rs, rt and imm come from one 64-bit load of the op.
static __fi u64 OpFields(const IopTapeOp* op)
{
	u64 fields;
	std::memcpy(&fields, &op->rd, sizeof(fields));
	return fields;
}

#define IOP_FIELDS() \
	const u64 fields_ = OpFields(op); \
	[[maybe_unused]] const u32 rd = fields_ & 0xFF; \
	[[maybe_unused]] const u32 rs = (fields_ >> 8) & 0xFF; \
	[[maybe_unused]] const u32 rt = (fields_ >> 16) & 0xFF; \
	[[maybe_unused]] const u32 imm = static_cast<u32>(fields_ >> 32)

#define IOP_OP(name, body) \
	static IOP_RET name(IOP_ARGS) \
	{ \
		IOP_FIELDS(); \
		body; \
		IOP_NEXT(); \
	}

IOP_OP(Op_ADDU, gpr[rd] = gpr[rs] + gpr[rt])
IOP_OP(Op_SUBU, gpr[rd] = gpr[rs] - gpr[rt])
IOP_OP(Op_AND, gpr[rd] = gpr[rs] & gpr[rt])
IOP_OP(Op_OR, gpr[rd] = gpr[rs] | gpr[rt])
IOP_OP(Op_XOR, gpr[rd] = gpr[rs] ^ gpr[rt])
IOP_OP(Op_NOR, gpr[rd] = ~(gpr[rs] | gpr[rt]))
IOP_OP(Op_SLT, gpr[rd] = static_cast<s32>(gpr[rs]) < static_cast<s32>(gpr[rt]))
IOP_OP(Op_SLTU, gpr[rd] = gpr[rs] < gpr[rt])
IOP_OP(Op_SLL, gpr[rd] = gpr[rt] << imm)
IOP_OP(Op_SRL, gpr[rd] = gpr[rt] >> imm)
IOP_OP(Op_SRA, gpr[rd] = static_cast<u32>(static_cast<s32>(gpr[rt]) >> imm))
IOP_OP(Op_SLLV, gpr[rd] = gpr[rt] << (gpr[rs] & 31))
IOP_OP(Op_SRLV, gpr[rd] = gpr[rt] >> (gpr[rs] & 31))
IOP_OP(Op_SRAV, gpr[rd] = static_cast<u32>(static_cast<s32>(gpr[rt]) >> (gpr[rs] & 31)))
IOP_OP(Op_ADDIU, gpr[rd] = gpr[rs] + imm)
IOP_OP(Op_ANDI, gpr[rd] = gpr[rs] & imm)
IOP_OP(Op_ORI, gpr[rd] = gpr[rs] | imm)
IOP_OP(Op_XORI, gpr[rd] = gpr[rs] ^ imm)
IOP_OP(Op_SLTI, gpr[rd] = static_cast<s32>(gpr[rs]) < static_cast<s32>(imm))
IOP_OP(Op_SLTIU, gpr[rd] = gpr[rs] < imm)
IOP_OP(Op_LoadConst, gpr[rd] = imm)
IOP_OP(Op_MFHI, gpr[rd] = gpr[32])
IOP_OP(Op_MFLO, gpr[rd] = gpr[33])
IOP_OP(Op_MTHI, gpr[32] = gpr[rs])
IOP_OP(Op_MTLO, gpr[33] = gpr[rs])
IOP_OP(Op_MFC0, gpr[rd] = psxRegs.CP0.r[imm])
IOP_OP(Op_MTC0, psxRegs.CP0.r[imm] = gpr[rt])
IOP_OP(Op_RFE, psxRegs.CP0.n.Status = (psxRegs.CP0.n.Status & 0xfffffff0) | ((psxRegs.CP0.n.Status & 0x3c) >> 2))

static IOP_RET Op_MULT(IOP_ARGS)
{
	const u64 res = static_cast<u64>(static_cast<s64>(static_cast<s32>(gpr[op->rs])) * static_cast<s64>(static_cast<s32>(gpr[op->rt])));
	gpr[33] = static_cast<u32>(res);
	gpr[32] = static_cast<u32>(res >> 32);
	IOP_NEXT();
}

static IOP_RET Op_MULTU(IOP_ARGS)
{
	const u64 res = static_cast<u64>(gpr[op->rs]) * gpr[op->rt];
	gpr[33] = static_cast<u32>(res);
	gpr[32] = static_cast<u32>(res >> 32);
	IOP_NEXT();
}

static IOP_RET Op_DIV(IOP_ARGS)
{
	const u32 rs = gpr[op->rs];
	const u32 rt = gpr[op->rt];
	if (rt == 0)
	{
		gpr[33] = static_cast<s32>(rs) < 0 ? 1 : 0xFFFFFFFFu;
		gpr[32] = rs;
	}
	else if (rs == 0x80000000u && rt == 0xFFFFFFFFu)
	{
		gpr[33] = 0x80000000u;
		gpr[32] = 0;
	}
	else
	{
		gpr[33] = static_cast<u32>(static_cast<s32>(rs) / static_cast<s32>(rt));
		gpr[32] = static_cast<u32>(static_cast<s32>(rs) % static_cast<s32>(rt));
	}
	IOP_NEXT();
}

static IOP_RET Op_DIVU(IOP_ARGS)
{
	const u32 rs = gpr[op->rs];
	const u32 rt = gpr[op->rt];
	if (rt == 0)
	{
		gpr[33] = 0xFFFFFFFFu;
		gpr[32] = rs;
	}
	else
	{
		gpr[33] = rs / rt;
		gpr[32] = rs % rt;
	}
	IOP_NEXT();
}

template <typename T, bool Signed>
static __fi u32 ExtendLoad(T value)
{
	if constexpr (Signed)
		return static_cast<u32>(static_cast<s32>(static_cast<std::make_signed_t<T>>(value)));
	else
		return value;
}

template <typename T, bool Signed, bool WriteDest>
IOP_COLD static IOP_RET Slow_Load(IOP_ARGS)
{
	SyncForCall(ctx, op->meta);
	const u32 addr = gpr[op->rs] + op->imm;
	T value;
	if constexpr (sizeof(T) == 1)
		value = iopMemRead8(addr);
	else if constexpr (sizeof(T) == 2)
		value = iopMemRead16(addr);
	else
		value = iopMemRead32(addr);
	if constexpr (WriteDest)
		gpr[op->rd] = ExtendLoad<T, Signed>(value);
	if (MustStopAfter(ctx, op->meta)) [[unlikely]]
		IOP_STOP();
	IOP_NEXT();
}

template <typename T, bool Signed, bool WriteDest>
static IOP_RET Op_Load(IOP_ARGS)
{
	IOP_FIELDS();
	const u32 addr = gpr[rs] + imm;
	if (addr & 0x1F800000u) [[unlikely]]
		IOP_TAIL(Slow_Load<T, Signed, WriteDest>);
	T value;
	std::memcpy(&value, ram + (addr & ctx->ramMask), sizeof(T));
	if constexpr (WriteDest)
		gpr[rd] = ExtendLoad<T, Signed>(value);
	IOP_NEXT();
}

template <typename T>
IOP_COLD static IOP_RET Slow_Store(IOP_ARGS)
{
	SyncForCall(ctx, op->meta);
	const u32 addr = gpr[op->rs] + op->imm;
	if constexpr (sizeof(T) == 1)
		iopMemWrite8(addr, static_cast<u8>(gpr[op->rt]));
	else if constexpr (sizeof(T) == 2)
		iopMemWrite16(addr, static_cast<u16>(gpr[op->rt]));
	else
		iopMemWrite32(addr, gpr[op->rt]);
	if (MustStopAfter(ctx, op->meta)) [[unlikely]]
		IOP_STOP();
	IOP_NEXT();
}

IOP_COLD static IOP_RET Slow_SmcStore(IOP_ARGS)
{
	OnCodePageWritten(((gpr[op->rs] + op->imm) & ctx->ramMask) >> 12);
	if (MustStopAfter(ctx, op->meta)) [[unlikely]]
	{
		SyncForCall(ctx, op->meta);
		IOP_STOP();
	}
	IOP_NEXT();
}

// RAM only, aligned, and not while IsC swallows stores; everything else takes iopMemWrite.
template <typename T>
static IOP_RET Op_Store(IOP_ARGS)
{
	IOP_FIELDS();
	const u32 addr = gpr[rs] + imm;
	if ((addr & (0x1F800000u | (sizeof(T) - 1))) | (psxRegs.CP0.n.Status & 0x10000u)) [[unlikely]]
		IOP_TAIL(Slow_Store<T>);
	const u32 offset = addr & ctx->ramMask;
	const T value = static_cast<T>(gpr[rt]);
	std::memcpy(ram + offset, &value, sizeof(T));
	if ((s_code_lines[offset >> 12] >> ((offset >> 6) & 63)) & 1) [[unlikely]]
		IOP_TAIL(Slow_SmcStore);
	IOP_NEXT();
}

static __fi u32 FallthroughPc(const IopBlockHeader* blk)
{
	return blk->start_pc + (blk->insn_count << 2);
}

IOP_COLD static IOP_RET Slow_FallthroughChain(IOP_ARGS)
{
	IopBlockHeader* const blk = ctx->curBlock;
	const u32 pc = FallthroughPc(blk);
	IopBlockHeader* const next = &s_blocks[CacheIndex(pc)];
	if (IsChainable(next, pc))
	{
		blk->fallthrough_link = next;
		blk->fallthrough_epoch = s_link_epoch;
		IOP_NOTE_CHAIN();
		IOP_CHAIN_TO(next);
	}
	psxRegs.pc = pc;
	psxRegs.code = blk->last_code;
	psxRegs.cycle = ctx->cycleBase;
	IOP_STOP();
}

// A link cached under the current epoch still points at a live block: anything that
// invalidates a block moves the epoch on. Chained blocks leave pc, code and cycle to the
// next stop or call-out, which writes them first.
static IOP_RET Op_TermFallthrough(IOP_ARGS)
{
	IopBlockHeader* const blk = ctx->curBlock;
	ctx->cycleBase += blk->insn_count;
	if (blk->fallthrough_epoch == s_link_epoch) [[likely]]
		IOP_CHAIN_TO(blk->fallthrough_link);
	IOP_TAIL(Slow_FallthroughChain);
}

IOP_COLD static IOP_RET Slow_TakenChain(IOP_ARGS)
{
	IopBlockHeader* const blk = ctx->curBlock;
	const u32 pc = psxRegs.pc;
	IopBlockHeader* const next = &s_blocks[CacheIndex(pc)];
	if (!IsChainable(next, pc))
		IOP_STOP();
	if (pc == ctx->branchTarget)
	{
		blk->taken_pc = pc;
		blk->taken_link = next;
		blk->taken_epoch = s_link_epoch;
	}
	IOP_NOTE_CHAIN();
	IOP_CHAIN_TO(next);
}

// The step loop's order after a taken branch: event test, PS1 hand-back, timeslice accounting.
IOP_COLD static IOP_RET Slow_TakenExit(IOP_ARGS)
{
	SettleTaken(ctx);
	iopEventTest();
	if (psxHu32(HW_ICFG) & 8)
	{
		branch2 = true;
		IOP_STOP();
	}
	psxRegs.iopCycleEE -= (psxRegs.cycle - ctx->iterStartCycle) * 8;
	if (psxRegs.iopCycleEE <= 0)
	{
		ctx->sliceDone = 1;
		IOP_STOP();
	}
	ctx->iterStartCycle = ctx->takenCycle = psxRegs.cycle;
	IOP_TAIL(Slow_TakenChain);
}

// What the step loop leaves after a taken branch, for anything past the chained path.
static __fi void PublishTaken(IopExecCtx* ctx, u32 target, u64 cycle)
{
	ctx->branchTarget = target;
	psxRegs.pc = target;
	psxRegs.code = ctx->curBlock->last_code;
	psxRegs.cycle = cycle;
}

// iopEventTest while it has nothing to do: no counter or event due, no interrupt raised. Anything else, and PS1 mode,
// takes the real one in Slow_TakenExit.
template <bool IdleSpin>
static IOP_RET Slow_TakenTest(IOP_ARGS)
{
	IopBlockHeader* const blk = ctx->curBlock;
	const u32 target = ctx->branchTarget;
	u64 cycle = ctx->cycleBase;
	u64 next_event;
	const s64 due_in = NextEventCycle(cycle, &next_event);
	if (due_in <= 0 || (psxHu32(HW_ICFG) & 8) ||
		(psxHu32(HW_ICTRL) != 0 && (psxHu32(HW_ISTAT) & psxHu32(HW_IMASK)) != 0)) [[unlikely]]
	{
		PublishTaken(ctx, target, cycle);
		IOP_TAIL(Slow_TakenExit);
	}
	psxRegs.iopNextEventCycle = next_event;

	psxRegs.iopCycleEE -= (cycle - ctx->iterStartCycle) * 8;
	ctx->iterStartCycle = ctx->takenCycle = cycle;
	if (psxRegs.iopCycleEE <= 0) [[unlikely]]
	{
		PublishTaken(ctx, target, cycle);
		ctx->sliceDone = 1;
		IOP_STOP();
	}
	ctx->quietUntil = cycle + std::min<s64>(due_in, (static_cast<s64>(psxRegs.iopCycleEE) + 7) >> 3);
	if (IdleSpin && target == blk->start_pc)
	{
		// Take at once every whole trip that reaches neither an event nor the end of the slice; the next runs for real.
		const s64 step = blk->insn_count;
		const s64 trips = std::min((due_in - 1) / step, (psxRegs.iopCycleEE - 1) / (step * 8));
		cycle += static_cast<u64>(trips * step);
		ctx->cycleBase = ctx->takenCycle = cycle;
#ifdef PCSX2_RECOMPILER_TESTS
		s_tape_idle_trips += static_cast<u64>(trips);
#endif
	}
	if (target == blk->taken_pc && blk->taken_epoch == s_link_epoch) [[likely]]
		IOP_CHAIN_TO(blk->taken_link);
	PublishTaken(ctx, target, cycle);
	IOP_TAIL(Slow_TakenChain);
}

static __noinline void RunBranchHooks(u32 target)
{
	doBranchHooks(target);
}

enum class IopBr : u8
{
	BEQ, BNE, BLEZ, BGTZ, BLTZ, BGEZ, BLTZAL, BGEZAL, J, JAL, JR, JALR
};

// Links first, as the interpreter's handlers do, then evaluates.
template <IopBr B>
static __fi bool EvalBranch(const IopTapeOp* op, u32* gpr, const IopExecCtx* ctx, u32* target_out)
{
	IOP_FIELDS();
	const u32 link = ctx->curBlock->start_pc + ((((fields_ >> 24) & 0xFF) + 2u) << 2);
	u32 target = imm;
	bool taken = true;
	if constexpr (B == IopBr::BLTZAL || B == IopBr::BGEZAL || B == IopBr::JAL)
		gpr[31] = link;
	if constexpr (B == IopBr::JR || B == IopBr::JALR)
	{
		target = gpr[rs];
		if constexpr (B == IopBr::JALR)
		{
			if (rd)
				gpr[rd] = link;
		}
		if (target == 0 || target == kSysmemEntry || target == kIopbootEntry) [[unlikely]]
			RunBranchHooks(target);
	}
	if constexpr (B == IopBr::BEQ)
		taken = gpr[rs] == gpr[rt];
	if constexpr (B == IopBr::BNE)
		taken = gpr[rs] != gpr[rt];
	if constexpr (B == IopBr::BLEZ)
		taken = static_cast<s32>(gpr[rs]) <= 0;
	if constexpr (B == IopBr::BGTZ)
		taken = static_cast<s32>(gpr[rs]) > 0;
	if constexpr (B == IopBr::BLTZ || B == IopBr::BLTZAL)
		taken = static_cast<s32>(gpr[rs]) < 0;
	if constexpr (B == IopBr::BGEZ || B == IopBr::BGEZAL)
		taken = static_cast<s32>(gpr[rs]) >= 0;
	*target_out = target;
	return taken;
}

// The delay op and Op_TermBranch<false> follow.
template <IopBr B>
static IOP_RET Op_Branch(IOP_ARGS)
{
	u32 target;
	ctx->branchTaken = EvalBranch<B>(op, gpr, ctx, &target);
	ctx->branchTarget = target;
	IOP_NEXT();
}

// Folded runs the branch itself: its delay op was elided or already ran before it. IdleSpin is a
// block of one branch back to its start that links nothing, so a trip changes only the clock.
template <bool Folded, IopBr B = IopBr::BEQ, bool IdleSpin = false>
static IOP_RET Op_TermBranch(IOP_ARGS)
{
	u32 target;
	bool taken;
	if constexpr (Folded)
	{
		taken = EvalBranch<B>(op, gpr, ctx, &target);
	}
	else
	{
		taken = ctx->branchTaken;
		target = ctx->branchTarget;
	}
	IopBlockHeader* const blk = ctx->curBlock;
	u64 cycle = ctx->cycleBase + blk->insn_count;
	ctx->cycleBase = cycle;
	if (!taken)
	{
		if (blk->fallthrough_epoch == s_link_epoch) [[likely]]
			IOP_CHAIN_TO(blk->fallthrough_link);
		IOP_TAIL(Slow_FallthroughChain);
	}

	if (IdleSpin || cycle >= ctx->quietUntil) [[unlikely]]
	{
		ctx->branchTarget = target;
		IOP_TAIL(Slow_TakenTest<IdleSpin>);
	}
	ctx->takenCycle = cycle;
	if (target == blk->taken_pc && blk->taken_epoch == s_link_epoch) [[likely]]
		IOP_CHAIN_TO(blk->taken_link);
	PublishTaken(ctx, target, cycle);
	IOP_TAIL(Slow_TakenChain);
}

static bool DecodeBranch(u32 code, u32 pc, IopBr* kind, u32* target)
{
	const u32 next = pc + 4;
	const u32 rel = next + (static_cast<u32>(static_cast<s32>(static_cast<s16>(code))) << 2);
	*target = rel;
	switch (code >> 26)
	{
		case 0:
			if ((code & 0x3F) == 0x08)
				*kind = IopBr::JR;
			else if ((code & 0x3F) == 0x09)
				*kind = IopBr::JALR;
			else
				return false;
			return true;
		case 1:
			switch ((code >> 16) & 0x1F)
			{
				case 0x00: *kind = IopBr::BLTZ; return true;
				case 0x01: *kind = IopBr::BGEZ; return true;
				case 0x10: *kind = IopBr::BLTZAL; return true;
				case 0x11: *kind = IopBr::BGEZAL; return true;
				default: return false;
			}
		case 2:
		case 3:
			*kind = (code >> 26) == 2 ? IopBr::J : IopBr::JAL;
			*target = ((code & 0x03ffffff) << 2) + (next & 0xf0000000);
			return true;
		case 4: *kind = IopBr::BEQ; return true;
		case 5: *kind = IopBr::BNE; return true;
		case 6: *kind = IopBr::BLEZ; return true;
		case 7: *kind = IopBr::BGTZ; return true;
		default: return false;
	}
}

template <IopBr B>
static IopTapeFn BranchFn(bool folded, bool idle)
{
	return idle ? Op_TermBranch<true, B, true> : folded ? Op_TermBranch<true, B> : Op_Branch<B>;
}

static IopTapeFn BranchHandler(IopBr kind, bool folded, bool idle)
{
	switch (kind)
	{
		case IopBr::BEQ: return BranchFn<IopBr::BEQ>(folded, idle);
		case IopBr::BNE: return BranchFn<IopBr::BNE>(folded, idle);
		case IopBr::BLEZ: return BranchFn<IopBr::BLEZ>(folded, idle);
		case IopBr::BGTZ: return BranchFn<IopBr::BGTZ>(folded, idle);
		case IopBr::BLTZ: return BranchFn<IopBr::BLTZ>(folded, idle);
		case IopBr::BGEZ: return BranchFn<IopBr::BGEZ>(folded, idle);
		case IopBr::BLTZAL: return BranchFn<IopBr::BLTZAL>(folded, false);
		case IopBr::BGEZAL: return BranchFn<IopBr::BGEZAL>(folded, false);
		case IopBr::J: return BranchFn<IopBr::J>(folded, idle);
		case IopBr::JAL: return BranchFn<IopBr::JAL>(folded, false);
		case IopBr::JR: return BranchFn<IopBr::JR>(folded, false);
		case IopBr::JALR: return BranchFn<IopBr::JALR>(folded, false);
	}
	return BranchFn<IopBr::BEQ>(folded, false);
}

// The delay op may run ahead of its branch when the branch never sees the difference: it writes
// nothing the branch reads, keeps off the link register and the a0 the IOPBOOT hook sets, and only
// a plain branch takes one that can call out or touch CP0.
static bool CanRunBeforeBranch(IopBr kind, const IopTapeOp& br, const IopTapeOp& d, u32 dcode)
{
	if (d.fn == Op_Generic)
		return false;
	const bool reg_jump = kind == IopBr::JR || kind == IopBr::JALR;
	const u32 link = kind == IopBr::JALR ? br.rd : (kind == IopBr::BLTZAL || kind == IopBr::BGEZAL || kind == IopBr::JAL) ? 31 : 0;
	if ((dcode >> 26) >= 0x10 && (reg_jump || link))
		return false;
	const bool reads_rs = kind != IopBr::J && kind != IopBr::JAL;
	const bool reads_rt = kind == IopBr::BEQ || kind == IopBr::BNE;
	if (d.rd && ((reads_rs && d.rd == br.rs) || (reads_rt && d.rd == br.rt)))
		return false;
	const auto touches = [&d](u32 r) { return d.rd == r || d.rs == r || d.rt == r; };
	return !(link && touches(link)) && !(reg_jump && touches(4));
}

template <typename T, bool Signed>
static IopTapeFn LoadHandler(u32 rt)
{
	return rt ? Op_Load<T, Signed, true> : Op_Load<T, Signed, false>;
}

// The ops of one non-branch instruction; returns how many instructions they cover. A pure
// register op that writes r0 emits nothing, and LUI fuses with the ORI or ADDIU that completes it.
static u32 EmitInstruction(IopTapeOp*& out, u32 code, u32 index, u32 next_code, bool next_in_body)
{
	const u8 rs = (code >> 21) & 0x1F;
	const u8 rt = (code >> 16) & 0x1F;
	const u8 rd = (code >> 11) & 0x1F;
	const u32 simm = static_cast<u32>(static_cast<s32>(static_cast<s16>(code)));
	const u32 uimm = code & 0xFFFF;
	IopTapeFn fn = nullptr;
	u8 dest = 0;
	u32 imm = 0;
	u32 used = 1;

	switch (code >> 26)
	{
		case 0x00:
		{
			static constexpr IopTapeFn kRegOps[64] = {
				Op_SLL, nullptr, Op_SRL, Op_SRA, Op_SLLV, nullptr, Op_SRLV, Op_SRAV,
				nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
				Op_MFHI, Op_MTHI, Op_MFLO, Op_MTLO, nullptr, nullptr, nullptr, nullptr,
				Op_MULT, Op_MULTU, Op_DIV, Op_DIVU, nullptr, nullptr, nullptr, nullptr,
				Op_ADDU, Op_ADDU, Op_SUBU, Op_SUBU, Op_AND, Op_OR, Op_XOR, Op_NOR,
				nullptr, nullptr, Op_SLT, Op_SLTU};
			const u32 funct = code & 0x3F;
			fn = kRegOps[funct];
			dest = rd;
			imm = (code >> 6) & 0x1F;
			const bool no_dest = funct == 0x11 || funct == 0x13 || (funct >= 0x18 && funct <= 0x1B);
			if (fn && !no_dest && rd == 0)
				return 1;
			break;
		}
		case 0x08:
		case 0x09: fn = Op_ADDIU; imm = simm; break;
		case 0x0A: fn = Op_SLTI; imm = simm; break;
		case 0x0B: fn = Op_SLTIU; imm = simm; break;
		case 0x0C: fn = Op_ANDI; imm = uimm; break;
		case 0x0D: fn = Op_ORI; imm = uimm; break;
		case 0x0E: fn = Op_XORI; imm = uimm; break;
		case 0x0F:
		{
			fn = Op_LoadConst;
			imm = uimm << 16;
			const u32 next_op = next_code >> 26;
			if (next_in_body && rt && (next_op == 0x0D || next_op == 0x09) && ((next_code >> 21) & 0x1F) == rt &&
				((next_code >> 16) & 0x1F) == rt)
			{
				imm = next_op == 0x0D ? (imm | (next_code & 0xFFFF)) : (imm + static_cast<u32>(static_cast<s32>(static_cast<s16>(next_code))));
				used = 2;
			}
			break;
		}
		case 0x10:
			if (rs == 0x00 || rs == 0x02)
				fn = Op_MFC0;
			else if (rs == 0x04 || rs == 0x06)
				fn = Op_MTC0;
			else if (rs == 0x10)
				fn = Op_RFE;
			imm = rd;
			if (fn == Op_MFC0 && rt == 0)
				return 1;
			break;
		case 0x20: fn = LoadHandler<u8, true>(rt); imm = simm; break;
		case 0x21: fn = LoadHandler<u16, true>(rt); imm = simm; break;
		case 0x23: fn = LoadHandler<u32, false>(rt); imm = simm; break;
		case 0x24: fn = LoadHandler<u8, false>(rt); imm = simm; break;
		case 0x25: fn = LoadHandler<u16, false>(rt); imm = simm; break;
		case 0x28: fn = Op_Store<u8>; imm = simm; break;
		case 0x29: fn = Op_Store<u16>; imm = simm; break;
		case 0x2B: fn = Op_Store<u32>; imm = simm; break;
		default: break;
	}

	if (!fn)
	{
		*out++ = IopTapeOp{Op_Generic, 0, 0, 0, static_cast<u8>(index), 0};
		return 1;
	}
	if (code >> 26 != 0x00 && code >> 26 != 0x10)
		dest = rt;
	// I-type ALU ops and LUI write rt; r0 makes them no-ops.
	if (dest == 0 && (code >> 26) >= 0x08 && (code >> 26) <= 0x0F)
		return used;
	if ((code >> 26) == 0x10)
		dest = rt;
	*out++ = IopTapeOp{fn, dest, rs, rt, static_cast<u8>(index + used - 1), imm};
#ifdef PCSX2_RECOMPILER_TESTS
	s_tape_op_count++;
#endif
	return used;
}

static void BuildIopBlock(IopBlockHeader& h, u32 pc)
{
	if (s_pool_cursor + kIopTapeMaxInsns + 2 > kIopPoolCapacity)
		ResetIopBlockCache();

	const u32 mask = Ps2MemSize::ExposedIopRam - 1;
	const u8* const ram = iopMem->Main;
	const auto read = [ram, mask](u32 addr) {
		u32 word;
		std::memcpy(&word, ram + (addr & mask), sizeof(word));
		return word;
	};
	const auto ends_before = [](u32 addr) { return (addr & 0xFFF) == 0 || addr == kIrxHookPc; };

	h.cache_gen = 0;
	s_link_epoch++; // links into this slot may have meant the block it held before
	const u32 base = s_pool_cursor;
	IopTapeOp* out = &s_pool_tape[base];
	u32* const codes = &s_pool_code[base];
	u32 n = 0;
	u32 body_end = 0;
	h.taken_pc = 0xFFFFFFFFu;
	h.taken_link = nullptr;
	h.fallthrough_link = nullptr;
	h.taken_epoch = 0;
	h.fallthrough_epoch = 0;

	for (;;)
	{
		const u32 ipc = pc + 4 * n;
		if (n > 0 && (ends_before(ipc) || n >= kIopTapeMaxInsns))
		{
			*out++ = IopTapeOp{Op_TermFallthrough, 0, 0, 0, static_cast<u8>(n - 1), 0};
			body_end = n;
			break;
		}
		const u32 code = read(ipc);
		codes[n] = code;

		IopBr kind;
		u32 target;
		if (DecodeBranch(code, ipc, &kind, &target))
		{
			const u32 dpc = ipc + 4;
			const bool delay_outside = ends_before(dpc);
			const u32 dcode = delay_outside ? 0 : read(dpc);
			IopBr delay_kind;
			u32 delay_target;
			// Left to the step loop: a delay slot outside the block, a branch or exception in it, an IRX
			// import with a handler (looked up once, as the recompilers do), and the static targets doBranch hooks.
			const bool needs_step_loop = delay_outside || DecodeBranch(dcode, dpc, &delay_kind, &delay_target) || IsExceptionWord(dcode) ||
				(kind == IopBr::J && (dcode >> 16) == 0x2400 && irxImportIsHandled(irxImportTableAddr(dpc), dcode & 0xffff)) ||
				(kind != IopBr::JR && kind != IopBr::JALR && (target == 0 || target == kSysmemEntry || target == kIopbootEntry));
			body_end = n;
			if (needs_step_loop)
			{
				*out++ = IopTapeOp{Op_CallAndStop, 0, 0, 0, static_cast<u8>(n), 0};
				n++;
				break;
			}
			IopTapeOp branch{nullptr, static_cast<u8>((code >> 11) & 0x1F), static_cast<u8>((code >> 21) & 0x1F),
				static_cast<u8>((code >> 16) & 0x1F), static_cast<u8>(n), target};
			codes[n + 1] = dcode;
			IopTapeOp delay;
			IopTapeOp* delay_end = &delay;
			EmitInstruction(delay_end, dcode, n + 1, 0, false);
			const bool has_delay = delay_end != &delay;
			const bool folded = !has_delay || CanRunBeforeBranch(kind, branch, delay, dcode);
			branch.fn = BranchHandler(kind, folded, n == 0 && !has_delay && target == pc);
			if (folded && has_delay)
				*out++ = delay;
			*out++ = branch;
			if (!folded)
			{
				*out++ = delay;
				*out++ = IopTapeOp{Op_TermBranch<false>, 0, 0, 0, static_cast<u8>(n + 1), 0};
			}
			if (kind != IopBr::JR && kind != IopBr::JALR)
				h.taken_pc = target;
			n += 2;
			break;
		}
		if (IsExceptionWord(code))
		{
			*out++ = IopTapeOp{Op_CallAndStop, 0, 0, 0, static_cast<u8>(n), 0};
			n++;
			body_end = n;
			break;
		}
		const bool next_in_body = !ends_before(ipc + 4) && n + 1 < kIopTapeMaxInsns;
		const u32 next_code = next_in_body ? read(ipc + 4) : 0;
		const u32 used = EmitInstruction(out, code, n, next_code, next_in_body);
		if (used == 2)
			codes[n + 1] = next_code;
		n += used;
	}

	const u32 ops = static_cast<u32>(out - &s_pool_tape[base]);
	s_pool_cursor += std::max(ops, n);
	h.start_pc = pc;
	h.phys_page = (pc & mask) >> 12;
	h.pool_offset = base;
	h.insn_count = static_cast<u8>(n);
	h.last_code = codes[n - 1];
	h.body_end = static_cast<u8>(body_end);
	h.page_gen = s_page_gen[h.phys_page];
	s_code_lines[h.phys_page] |= LineMask(pc & 0xFFF, (pc & 0xFFF) + 4 * n - 1);
	h.cache_gen = s_cache_gen;
}

static __fi IopBlockHeader* LookupOrBuildIopBlock(u32 pc)
{
	IopBlockHeader& b = s_blocks[CacheIndex(pc)];
	if (b.start_pc == pc && IsBlockLive(&b)) [[likely]]
		return &b;
	if ((pc & (0x1F800000u | 3u)) || pc == kIrxHookPc) [[unlikely]]
		return nullptr;
	BuildIopBlock(b, pc);
	return &b;
}

static __fi void RunIopTape(IopBlockHeader& b, IopExecCtx& ctx)
{
	ctx.curBlock = &b;
	ctx.cycleBase = psxRegs.cycle;
	ctx.takenCycle = ctx.iterStartCycle;
	const IopTapeOp* op = &s_pool_tape[b.pool_offset];
	u32* const gpr = psxRegs.GPR.r;
	u8* const ram = iopMem->Main;
#if EE_TAPE_DIRECT_THREADED
	op->fn(op, gpr, ram, &ctx);
#else
	while (op)
		op = op->fn(op, gpr, ram, &ctx);
#endif
	SettleTaken(&ctx);
}

static __fi bool IopTapeEnabled()
{
#ifdef PCSX2_RECOMPILER_TESTS
	if (!s_tape_enabled_for_test)
		return false;
#endif
#if defined(EXTRA_DEBUG) || defined(PCSX2_DEVBUILD)
	if (TraceActive(IOP.R3000A) || CBreakPoints::HasAnyBreakpointsOrMemchecks())
		return false;
#endif
	return psxCpu == &psxInt && iopMem;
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
	if (PinePoint::Serialized() && PineStep::Active(BREAKPOINT_IOP))
		return intRunBlock<true>(eeCycles);
#endif

	if (!IopTapeEnabled())
		return intRunBlock<false>(eeCycles);

	psxRegs.iopBreak = 0;
	psxRegs.iopCycleEE = eeCycles;
	IopExecCtx ctx{};
	ctx.ramMask = Ps2MemSize::ExposedIopRam - 1;

	while (psxRegs.iopCycleEE > 0)
	{
		ctx.iterStartCycle = psxRegs.cycle;
		Ps1BiosHook();

		branch2 = 0;
		ctx.sliceDone = 0;
		do
		{
			if (IopBlockHeader* const b = LookupOrBuildIopBlock(psxRegs.pc))
				RunIopTape(*b, ctx);
			else
			{
				execI();
				UpdateUntakenSlot();
			}
		} while (!branch2 && !ctx.sliceDone);

		// The tape has already charged the slice it ended.
		if (ctx.sliceDone)
			break;
		AccountIteration(ctx.iterStartCycle);
	}

	return psxRegs.iopBreak + psxRegs.iopCycleEE;
}

static void intReset()
{
	intAlloc();
	ResetIopBlockCache();
#ifdef PCSX2_RECOMPILER_TESTS
	s_tape_op_count = 0;
	s_tape_chain_count = 0;
	s_tape_idle_trips = 0;
#endif
}

static void intClear(u32 Addr, u32 Size)
{
	psxIntNotifyRamWrite(Addr, static_cast<u32>(std::min<u64>(static_cast<u64>(Size) * 4, 0xFFFFFFFFu)));
}

static void intShutdown()
{
	intReset();
}

#ifdef PCSX2_RECOMPILER_TESTS
void psxIntSetTapeEnabledForTest(bool enabled)
{
	s_tape_enabled_for_test = enabled;
}

u64 psxIntGetTapeOpCountForTest()
{
	return s_tape_op_count;
}

u64 psxIntGetTapeChainCountForTest()
{
	return s_tape_chain_count;
}

u64 psxIntGetTapeIdleTripsSkippedForTest()
{
	return s_tape_idle_trips;
}
#endif

R3000Acpu psxInt = {
	intReserve,
	intReset,
	intExecuteBlock,
	intClear,
	intShutdown
};
