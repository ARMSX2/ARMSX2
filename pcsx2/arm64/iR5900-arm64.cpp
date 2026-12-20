// SPDX-FileCopyrightText: 2026 yaps2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// ARM64 EE (R5900) Dynamic Recompiler Core
// Dispatcher, block management, all instructions as interpreter fallbacks.

#include <algorithm>
#include <atomic>
#include <cfloat>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "arm64/iR5900-arm64.h"
#include "arm64/iR5900Analysis.h"
#include "arm64/AsmHelpers.h"
#include "common/HostSys.h"
#ifdef __APPLE__
#include "common/Darwin/DarwinMisc.h"
#endif
#include "Host.h"
#include "R3000A.h"
#include "R5900.h"
#include "IopThread/IopThreadMode.h"
#include "arm64/BaseblockEx-arm64.h"
#include "arm64/BlockLut-arm64.h"
#include "arm64/RecCrashReport-arm64.h"
#include "arm64/RecErrorReport-arm64.h"
#include "R5900OpcodeTables.h"
#include "R5900IssueModel.h"
#include "Common.h"
#include "VMManager.h"
#include "Patch.h"
#include "Config.h"
#include "vtlb.h"
#include "Dmac.h"
#include "EECycleRate.h"
#include "GS.h"
#ifdef PCSX2_RECOMPILER_TESTS
#include "ee_divtrace.h" // diagnostic divergence-trace hooks (test builds only)
#endif

#include "common/Assertions.h"
#include "common/AlignedMalloc.h"
#include "common/Console.h"
#include "common/FastJmp.h"
#include "common/HeapArray.h"
#include "common/Perf.h"

#include "DebugTools/PineCode.h"
#include "DebugTools/PineStep.h"
#include "DebugTools/PinePoint.h"
#include "DebugTools/PineOrder.h"
#include "DebugTools/PineRetire.h"
#include "DebugTools/PineTrace.h"
#include "DebugTools/Breakpoints.h"

namespace a64 = vixl::aarch64;

// =====================================================================================================
//  Global State
// =====================================================================================================

u32 maxrecmem = 0;
// Longest guest extent, in bytes, of any block compiled since the last reset.
// Bounds how far back the stale-overlap walk in recRecompile must scan.
static u32 s_maxBlockBytes = 0;
u32 pc;
int g_branch;
u32 target;
#ifdef ENABLE_PINE_DEBUGGER
// Compile-time decisions. A capture starts and ends with a cache reset.
static bool s_stepping;
static bool s_observing;
static bool s_changeWatch;
static u32 s_transferPc, s_transferWord;
static u32 s_priorAddiu;
static bool s_retireAtExit;
static bool s_splitting, s_resumingSlot, s_suspendArm;
static u32 s_singleUseBlock = UINT32_MAX;
// A guarded branch is the first instruction in its translation. Both
// arms have the same issue state before the slot. This value survives
// resetting the code cache while the CPU is suspended.
static R5900::Issue::State s_slotIssue;
static u32 s_slotCycles;
#else
static constexpr bool s_stepping = false, s_observing = false, s_retireAtExit = false;
#endif

u32 s_nBlockCycles;

// The issue model's state for the path being compiled (R5900IssueModel.h).
// Each instruction adds what it costs the path to s_nBlockCycles as it is
// compiled; each exit adds its constant. The interpreter runs the same model as
// it executes, so the two charge a path the same.
static R5900::Issue::State s_eeIssue;
// The current flow's exit has been charged: SetBranchImm and its kin are
// reached from one another, and charge it once.
static bool s_eeIssueExitCharged = false;

// Eighths of a cycle per model cycle: one cycle, two with dual issue off.
static u32 recEeIssueEighths()
{
	return 8 * (2 - ((cpuRegs.CP0.n.Config >> 18) & 0x1));
}

// The flow leaving toward `target` charges its path's exit: taken, not taken,
// a branch-likely not taken, or a register jump, from the branch the path
// holds.
static void recEeIssueChargeExit(u32 target)
{
	if (s_eeIssueExitCharged)
		return;
	s_eeIssueExitCharged = true;
	s_nBlockCycles += R5900::Issue::EndCost(s_eeIssue, R5900::Issue::ExitFor(s_eeIssue, target)) * recEeIssueEighths();
}

// The block ends at `next_pc` without a branch: a page edge, an existing block
// or a loop head at next_pc, a forced event test. The next block starts a new
// path at next_pc, as a branch to it would. Entered by falling through from
// here, the path really goes on, so this block charges the difference: the
// rest of the path (to its next delay slot, page edge or instruction that ends
// a path) costed as a continuation of this one, less what the blocks after it
// charge for it from a fresh start. The interpreter runs the path as one and
// charges the same. (A page edge ends the path in both engines; then the
// difference is only what a divide still running is owed.)
static void recEeIssueChargeCut(u32 next_pc)
{
	using namespace R5900::Issue;
	if (s_eeIssueExitCharged)
		return;
	s_eeIssueExitCharged = true;
	if (s_eeIssue.steps == 0)
		return;
	if (s_eeIssue.complete)
	{
		// The path ended at a not-taken branch's delay slot.
		s_nBlockCycles += EndCost(s_eeIssue, ExitFor(s_eeIssue, next_pc)) * recEeIssueEighths();
		return;
	}
	State carried = s_eeIssue;
	State fresh;
	Reset(fresh);
	s32 diff = 0;
	for (u32 p = next_pc, n = 0; n < 1024; p += 4, n++)
	{
		// A page edge ends the path in both engines. (A delay slot across it is
		// not followed: the next page may not be mapped at compile time.)
		if (carried.complete || (p & 0xFFF) == 0)
			break;
		const u32 code = memRead32(p);
		diff += static_cast<s32>(Step(carried, p, code)) - static_cast<s32>(Step(fresh, p, code));
		if (EndsPath(code))
			break;
	}
	diff += static_cast<s32>(EndCost(carried, ExitFor(carried, 0))) - static_cast<s32>(EndCost(fresh, ExitFor(fresh, 0)));
	const s32 eighths = diff * static_cast<s32>(recEeIssueEighths());
	// A continuation can be one cycle cheaper than a fresh start (its first
	// instruction joins the last cycle here). Never below zero.
	if (eighths < 0 && static_cast<u32>(-eighths) > s_nBlockCycles)
		s_nBlockCycles = 0;
	else
		s_nBlockCycles = static_cast<u32>(static_cast<s32>(s_nBlockCycles) + eighths);
}

// The instruction just compiled by recBranchCall ends the block and the path:
// SYSCALL, BREAK, a trap, ERET or EI (R5900::Issue::EndsPath), or a branch run
// by the interpreter, whose delay slot it runs too.
static void recEeIssueChargeCall()
{
	if (s_eeIssueExitCharged)
		return;
	s_eeIssueExitCharged = true;
	s_nBlockCycles += R5900::Issue::EndCost(s_eeIssue, R5900::Issue::Exit::None) * recEeIssueEighths();
}

void recEeIssueForkRestored()
{
	s_eeIssueExitCharged = false;
}

bool g_recompilingDelaySlot = false;
bool g_cpuFlushedPC = false;
bool g_cpuFlushedCode = false;
// Mirrors x86 iR5900.cpp:64. Set only by the (currently #if 0'd) FLUSH_CAUSE
// path in iFlushCall and reset after every recompiled instruction, so in
// practice it is always false and the two BD-bit clears it guards never emit at
// runtime — exactly matching x86. Kept so the delay-slot handling is a
// line-for-line mirror of x86 and re-syncs cleanly if upstream re-enables it.
bool g_maySignalException = false;

// LDL/LDR pair fusion state (see iR5900-arm64.h). g_eeUnalignedFused is set by the
// leading half of a fused unaligned 64-bit load and consumed by the trailing half;
// g_eeUnalignedFuseCount is a diagnostic/test tally.
bool g_eeUnalignedFused = false;
u32 g_eeUnalignedFuseCount = 0;
u32 g_eeShiftPairPc = ~0u;

// Constant propagation — defined here, declared extern in iR5900-arm64.h

static uptr recLUT[0x10000];
static u32 hwLUT[0x10000];

static __fi u32 HWADDR(u32 mem) { return hwLUT[mem >> 16] + mem; }

static BASEBLOCK* recRAM = nullptr;
static BASEBLOCK* recROM = nullptr;
static BASEBLOCK* recROM1 = nullptr;
static BASEBLOCK* recROM2 = nullptr;
static Arm64BaseBlocks recBlocks;
static u8* recPtr = nullptr;
static u8* recPtrEnd = nullptr;

// SL-10: cold side-exit arena. Superblock taken arms outline into a separate
// region carved from the top of the EE cache (below the constant pool) instead
// of inline after each block's tail — inline placement puts cold bytes between
// consecutive hot blocks in the compile-order stream, which the S2 device A/B
// measured as +5.4% EErec icache-miss density. The arena stays inside the EE
// rec region, so fastmem fault range checks and perf bucketing are unaffected.
// Bump-allocated; recycled only by the full cache reset, like block memory.
static u8* s_coldBase = nullptr;
// Where blocks start: the dispatchers and stubs recResetRaw generates come
// first. For the crash post-mortem.
static u8* s_blocksStart = nullptr;
static u8* s_coldPtr = nullptr;
static u8* s_coldPtrEnd = nullptr;

static EEINST* s_pInstCache = nullptr;
static u32 s_nInstCacheSize = 0;

static BASEBLOCK* s_pCurBlock = nullptr;
static BASEBLOCKEX* s_pCurBlockEx = nullptr;

static u32 s_nEndBlock = 0;
static u32 s_branchTo;
// SL-1: terminal branch class permits a resident back-edge (conditional
// branches and plain J — not JAL/JR, which own call-ret/indirect tails).
static bool s_branchLoopable;
static bool s_nBlockFF;

// Shift and unaligned load fusion must leave a selected second instruction
// with its own input registers. Treat it as a boundary only for pair lookup.
u32 recCurrentBlockEndPC()
{
	return PineTrace::EEInstructions() && PineTrace::HasEESites(pc, pc + 4) ? pc : s_nEndBlock;
}

static BlockLut recLutReserve_RAM;
static DynamicHeapArray<BASEBLOCK, 4096> recLutUnmapped;
static DynamicHeapArray<u8> recRAMCopy;
static size_t recLutEntries = 0;

static ArmConstantPool s_eeConstantPool;

// Execution state
static fastjmp_buf m_SetJmp_StateCheck;
static bool eeCpuExecuting = false;
static bool eeRecNeedsReset = false;
// Set by recSafeExitExecution() — which the Android pause/stop JNI calls from the UI thread via
// Cpu->ExitExecution() — and consumed on the CPU thread in recEventTest(). Atomic because a plain
// bool here is a cross-thread data race: under ARM64's weak memory model the request can be
// reordered or hoisted, leaving the EE spinning through a pause the user already asked for.
static std::atomic<bool> eeRecExitRequested{false};

#ifdef PCSX2_RECOMPILER_TESTS
// Harness-entry state. Set by recEeExecuteBlock before entering the JIT,
// observed by recEventTest at every iBranchTest event-due fall-out.
// Production execution (recExecute) leaves g_eeHarnessActive false; the
// predicate short-circuits on it. Compiled out entirely in release builds
// (ENABLE_RECOMPILER_TEST_HOOKS=OFF) so the live VM path carries no
// test-only symbols or branches.
static bool g_eeHarnessActive = false;
static u32 g_eeHarnessParkPc = 0;
static s32 g_eeHarnessCycleBudget = 0;
static u64 g_eeHarnessCycleStart = 0;
static constexpr s32 kExecuteBlockSafetyCap = 1 << 20;
// Wait-loop detection verdict for the most recently analysed block —
// non-static: read by the AX-07 detector tests via extern.
bool g_eeRecLastBlockFF = false;
// The next recRecompile resets the code region first, as a full cache does.
static bool s_testResetAtNextCompile = false;
// Guest cycles between harness event tests. 0 (the default) makes every
// block tail an event test; more lets block-to-block paths such as a return
// to its call pair's landing run as they do in a game.
static u32 s_harnessEventSpacing = 0;
#endif

// Self-modifying code detection. Sized for the 128 MB map (Ps2MemSize::TotalRam), as on x86; a 32 MB
// machine only ever touches the first quarter.
static u16 manual_page[Ps2MemSize::TotalRam / 4096] = {};
static u8 manual_counter[Ps2MemSize::TotalRam / 4096] = {};

// Forward declarations
static void recRecompile(const u32 startpc);
static void recResetRaw();
[[noreturn]] static void recExitExecution();
static void recSafeExitExecution();
#ifdef PCSX2_RECOMPILER_TESTS
static bool harnessShouldExit();
#endif
// recError's codes. RecErrorExit passes w0-w2 through as its arguments.
enum RecErrorCode : u32
{
	kRecErrorUnmappedPage = 0,
	kRecErrorUnalignedJump = 1, // jump_pc and jump_rs are the jump's; its target is in cpuRegs.pc
	kRecErrorUnalignedEntry = 2, // the pc was unaligned on entry; the others are unused
	kRecErrorUnalignedEret = 3, // jump_pc is the ERET's; it returned to cpuRegs.pc
};
[[noreturn]] static void recError(u32 error, u32 jump_pc, u32 jump_rs);
static void dyna_block_discard(u32 start, u32 sz);
static void dyna_page_reset(u32 start, u32 sz);
static void iopClearRecLUT(BASEBLOCK* base, int count);

// recBackpropBSC declared in arm64/iR5900Analysis.h

#define GETBLOCK(x) PC_GETBLOCK_(x, recLUT)

// =====================================================================================================
//  Dynamically Compiled Dispatchers - R5900 ARM64
// =====================================================================================================

static const void* DispatcherEvent = nullptr;
static const void* DispatcherReg = nullptr;
// SL-11: shared tail for cold side exits (pc in RWSCRATCH, cycles in RWARG2):
// Str pc / Adds cycles / event-exit / Ret. BL'd from each exit so the per-exit
// tail shrinks to Mov+Mov+BL+linked-B.
static const void* SuperblockExitStub = nullptr;
static const void* JITCompile = nullptr;
static const void* EnterRecompiledCode = nullptr;
static const void* DispatchBlockDiscard = nullptr;
static const void* DispatchPageReset = nullptr;
static const void* UnmappedRecLUTPage = nullptr;
static const void* RecErrorExit = nullptr;

// Call pairs on the host stack; the notes are above emitCallPairPush.
static constexpr u64 kHostStackSentinelKey = 1;
static constexpr u32 kHostStackDepthBound = 16 * 1024;
static constexpr u32 kReturnMissScanPairs = 8;
// The sentinel pair's landing. Taken only if a word-aligned target equals key
// 1, which cannot happen; it stops through recError if it ever does.
static const void* StackBaseStub = nullptr;
// Where a JR $ra and an ERET go when the top pair's key is not their target.
static const void* ReturnMissJr = nullptr;
static const void* ReturnMissEret = nullptr;
// EnterRecompiledCode from an empty pair stack at the existing base, for C
// code that has just reset the code region underneath recompiled code.
static const void* ReenterRecompiledCode = nullptr;
[[noreturn]] static void recReenterAtStackBase();

#ifdef PCSX2_RECOMPILER_TESTS
// Test builds count entries to the two ReturnMiss stubs, the matches they find
// below the top pair, and the deepest stack the event stub has had to empty,
// so tests can tell a return that took its pair from one that missed. Only
// the cold stubs carry the counting code.
enum : u32
{
	kCountReturnMissJr,
	kCountReturnMissEret,
	kCountReturnMissFound,
	kCountDeepestReset, // bytes below the base, a maximum, not a count
	kCountReturnMissSlots,
};
static u64 s_returnMissCounts[kCountReturnMissSlots];
void recEeReturnMissCounts(u64* jr_misses, u64* eret_misses, u64* found_below, u64* deepest_reset_bytes)
{
	*jr_misses = s_returnMissCounts[kCountReturnMissJr];
	*eret_misses = s_returnMissCounts[kCountReturnMissEret];
	*found_below = s_returnMissCounts[kCountReturnMissFound];
	*deepest_reset_bytes = s_returnMissCounts[kCountDeepestReset];
}
void recEeResetReturnMissCounts()
{
	std::fill(std::begin(s_returnMissCounts), std::end(s_returnMissCounts), 0);
}
// Clobbers addr and val.
static void emitCountReturnMiss(u32 slot, const a64::Register& addr, const a64::Register& val)
{
	armMoveAddressToReg(addr, &s_returnMissCounts[slot]);
	armAsm->Ldr(val, a64::MemOperand(addr));
	armAsm->Add(val, val, 1);
	armAsm->Str(val, a64::MemOperand(addr));
}
#endif

// B.cond and CBZ reach ±1MB. The dispatchers are generated at the base of a
// code cache tens of megabytes deep, so past its first megabyte the event
// check at every block exit and the delay-slot exception bracket both fell
// back to an inverted condition branching over a B: an instruction more, and
// a taken branch on the path the condition does not take. A veneer pair in
// front of a block restores the short form for the megabyte that follows it,
// and starts out as the dispatchers themselves. Both emit sites re-measure
// the distance, so a block wider than the reach left over, and the cold arena
// above the hot one, still get the long form.
static const u8* s_condVeneerEvent = nullptr;
static const u8* s_condVeneerReg = nullptr;

#ifdef PCSX2_RECOMPILER_TESTS
// A test cache never grows past the first megabyte, so a test reaches the
// veneers by forcing them: every block then emits a pair and every event
// check and bracket hops through one whatever the distance. A forced run
// that counts no hops tested the direct form twice.
static bool s_condVeneerForced = false;
static u32 s_condVeneerHops = 0;
void recEeForceCondVeneers(bool on)
{
	s_condVeneerForced = on;
}
u32 recEeCondVeneerHops()
{
	return s_condVeneerHops;
}
// The dispatchers, so a test can follow a block's conditional exits into the
// veneer and read what it branches to. Nothing the harness observes separates
// the two: DispatcherEvent falls through into DispatcherReg, and the parking
// lot leaves through an unconditional jump to DispatcherEvent whatever a
// block's own event check did.
void recEeDispatcherAddrs(const void** dispatcher_event, const void** dispatcher_reg)
{
	*dispatcher_event = DispatcherEvent;
	*dispatcher_reg = DispatcherReg;
}
#define COUNT_VENEER_HOP() (void)(s_condVeneerHops++)
#else
static constexpr bool s_condVeneerForced = false;
#define COUNT_VENEER_HOP() ((void)0)
#endif

#if FPU_GUARD_MASK_STUB
// Shared FPU add/sub guard-bit masking stub. Emitted once per dispatcher
// generation, re-set on cache reset. See iFPU-arm64.cpp.
const void* g_fpuGuardMaskStub = nullptr;
#endif

#ifdef PCSX2_RECOMPILER_TESTS
// Runs inside recEventTest, after the shared event test, as host code
// reached from there would: interrupt delivery, or a savestate save from the
// message pump at vsync. The harness runs with no VM, where the shared event
// test returns early, so this is how a test puts work there.
void (*g_eeHarnessEventTestHook)() = nullptr;
#endif

// The shared event test is the instance for the IOP thread mode in effect (g_eventTestShared, set with the mode), so
// the dispatcher does not depend on the mode and a change of mode keeps the code.
static void recEventTest()
{
	eeEventTestIsActive = true;
	g_eventTestShared();
	eeEventTestIsActive = false;

	// A relaxed load, and the acquire as a fence on the taken path. An acquire load (LDAR) may not
	// complete before an earlier release store (STLR) has, and the Threaded event test has just made
	// one, of the IOP's watermark, to a line the IOP thread is reading: an LDAR here would wait for
	// that line on every event test. Same guarantee: a relaxed load that reads the release store of
	// `true` in recSafeExitExecution, followed by an acquire fence, synchronizes with that store, so
	// what the requesting thread wrote before it is visible to the exit below. Reading `false`
	// gives nothing to depend on: `false` is stored only by this thread.
	if (eeRecExitRequested.load(std::memory_order_relaxed))
	{
		std::atomic_thread_fence(std::memory_order_acquire);
		eeRecExitRequested.store(false, std::memory_order_relaxed);
		recExitExecution();
	}

#ifdef PCSX2_RECOMPILER_TESTS
	if (g_eeHarnessActive)
	{
		if (g_eeHarnessEventTestHook)
			g_eeHarnessEventTestHook();
		if (s_harnessEventSpacing)
			cpuRegs.nextEventCycle = cpuRegs.cycle + s_harnessEventSpacing;
		if (harnessShouldExit())
			recExitExecution();
	}
#endif

	if (eeRecNeedsReset)
	{
		eeRecNeedsReset = false;
		recResetRaw();
		// The landings of every pair on the host stack were in the code just
		// discarded. DispatcherEvent stored the pins and the cycle count.
		recReenterAtStackBase();
	}
}

#ifdef PCSX2_RECOMPILER_TESTS
// Harness-exit predicate. Returns true when running under recEeExecuteBlock
// AND either the parking PC has been reached or the cycle budget has been
// exhausted. Test-only — release builds drop the call site entirely.
static bool harnessShouldExit()
{
	if (!g_eeHarnessActive)
		return false;
	if (cpuRegs.pc == g_eeHarnessParkPc)
		return true;
	const u64 elapsed = cpuRegs.cycle - g_eeHarnessCycleStart;
	return elapsed >= static_cast<u64>(g_eeHarnessCycleBudget);
}
#endif

// Set when recRecompile resets the code region before compiling: the pairs
// on the host stack are dead, so the dispatcher must not return into it.
static bool s_recompileResetInPlace = false;

// JITCompile's callee.
static void recRecompileFromDispatcher(const u32 startpc)
{
	recRecompile(startpc);
	if (s_recompileResetInPlace)
	{
		s_recompileResetInPlace = false;
		// JITCompile stored the pins and the cycle count before the call.
		recReenterAtStackBase();
	}
}

[[noreturn]] static void recReenterAtStackBase()
{
	reinterpret_cast<void (*)()>(const_cast<void*>(ReenterRecompiledCode))();
	pxFailRel("ReenterRecompiledCode returned");
	std::abort();
}

// The sentinel pair, written at sp. Clobbers x8 and x17.
static void emitWriteSentinelAtSp()
{
	armAsm->Mov(RXSCRATCH, kHostStackSentinelKey);
	armMoveAddressToReg(RSCRATCHADDR, StackBaseStub);
	armAsm->Stp(RXSCRATCH, RSCRATCHADDR, a64::MemOperand(a64::sp));
}

static const void* _DynGen_StackBaseStub()
{
	u8* retval = armGetCurrentCodePointer();
	// RecErrorExit is generated later in the same pass; read it at run time.
	armMoveAddressToReg(RSCRATCHADDR, &RecErrorExit);
	armAsm->Ldr(RSCRATCHADDR, a64::MemOperand(RSCRATCHADDR));
	armAsm->Mov(a64::w1, 0);
	armAsm->Mov(a64::w2, 0);
	armAsm->Mov(RWARG1, kRecErrorUnalignedJump);
	armAsm->Br(RSCRATCHADDR);
	return retval;
}

// The body shared by the two ReturnMiss entries. On entry the top pair is the
// one that did not match (the JR entry pushed it back; an ERET never popped
// it), w0 is the target, and cpuRegs.pc holds it too. Looks at up to
// kReturnMissScanPairs pairs below the top, stopping at the sentinel by
// address. On a match every pair above it is dropped, each with one RET so the
// core's return predictor stays in step with the stack, and the match is
// taken. Otherwise a JR $ra drops the top pair (the stack heals by one level
// a return) and leaves with RET into the dispatcher, which consumes the
// dropped pair's prediction; an ERET drops nothing (it is a return from an
// interrupt or a thread switch: the pairs are someone else's) and leaves with
// B. Dropping costs a code whose JR $ra is not a return (Jak 3's process
// switches) more misses, as each return above it then misses in turn, but
// measured faster in EE cycles than dropping nothing.
static void emitReturnMissBody(bool from_jr)
{
	const a64::Register base = a64::x9;
	const a64::Register cursor = a64::x10;
	const a64::Register left = a64::w1;
	const a64::Register key = a64::w2;
	a64::Label scan, found, nomatch, drop, take;

	armAsm->Ldr(base, armCpuRegMem(&_cpuRegistersPack.eeHostStackBase));
	armAsm->Add(cursor, a64::sp, 16);
	armAsm->Mov(left, kReturnMissScanPairs);
	armAsm->Bind(&scan);
	armAsm->Cmp(cursor, base);
	armAsm->B(&nomatch, a64::hs); // at the sentinel
	armAsm->Ldr(key, a64::MemOperand(cursor));
	armAsm->Cmp(key, a64::w0);
	armAsm->B(&found, a64::eq);
	armAsm->Add(cursor, cursor, 16);
	armAsm->Subs(left, left, 1);
	armAsm->B(&scan, a64::ne);

	armAsm->Bind(&nomatch);
	if (from_jr)
	{
		a64::Label at_base;
		armAsm->Mov(a64::x10, a64::sp);
		armAsm->Cmp(a64::x10, base);
		armAsm->B(&at_base, a64::hs); // only the sentinel: nothing to drop
		armAsm->Add(a64::sp, a64::sp, 16);
		armMoveAddressToReg(RSCRATCHADDR, DispatcherReg);
		armAsm->Ret(RSCRATCHADDR); // the dropped pair's BL is consumed here
		armAsm->Bind(&at_base);
	}
	armEmitJmp(DispatcherReg);

	armAsm->Bind(&found);
#ifdef PCSX2_RECOMPILER_TESTS
	emitCountReturnMiss(kCountReturnMissFound, a64::x1, a64::x2);
#endif
	armAsm->Bind(&drop);
	armAsm->Mov(RXSCRATCH, a64::sp);
	armAsm->Cmp(RXSCRATCH, cursor);
	armAsm->B(&take, a64::hs);
	armAsm->Add(a64::sp, a64::sp, 16);
	{
		a64::Label next;
		armAsm->Adr(RSCRATCHADDR, &next);
		armAsm->Ret(RSCRATCHADDR);
		armAsm->Bind(&next);
	}
	armAsm->B(&drop);
	armAsm->Bind(&take);
	armAsm->Ldp(RXSCRATCH, RSCRATCHADDR, a64::MemOperand(a64::sp, 16, a64::PostIndex));
	armAsm->Ret(RSCRATCHADDR);
}

// Both entries are reached by B. A JR $ra has popped the pair, which is still
// in x8 (key) and x17 (landing), and pushes it back first; that also restores
// the sentinel when the stack was empty. An ERET has popped nothing.
static void _DynGen_ReturnMiss()
{
	ReturnMissJr = armGetCurrentCodePointer();
#ifdef PCSX2_RECOMPILER_TESTS
	emitCountReturnMiss(kCountReturnMissJr, a64::x9, a64::x10);
#endif
	armAsm->Stp(RXSCRATCH, RSCRATCHADDR, a64::MemOperand(a64::sp, -16, a64::PreIndex));
	armAsm->Ldr(a64::w0, armCpuRegMem(&cpuRegs.pc));
	emitReturnMissBody(true);

	ReturnMissEret = armGetCurrentCodePointer();
#ifdef PCSX2_RECOMPILER_TESTS
	emitCountReturnMiss(kCountReturnMissEret, a64::x9, a64::x10);
#endif
	armAsm->Ldr(a64::w0, armCpuRegMem(&cpuRegs.pc));
	emitReturnMissBody(false);
}

// ARM64 EE dispatcher — same two-level LUT as IOP but using cpuRegs.pc
static const void* _DynGen_DispatcherReg()
{
	u8* retval = armGetCurrentCodePointer();

	armAsm->Ldr(a64::w0, armCpuRegMem(&cpuRegs.pc));

	// Two-level LUT lookup:
	// base = recLUT[pc >> 16]
	// block = *(BASEBLOCK*)(base + pc * sizeof(BASEBLOCK)/4)
	// sizeof(BASEBLOCK) = 8, so /4 = *2, hence: base + pc*2
	// Note: use FULL pc as index (not pc & 0xFFFF) because recLUT_SetPage
	// adjusts the base address to account for the upper bits.
	armAsm->Lsr(a64::w1, a64::w0, 16);
	armMoveAddressToReg(RSCRATCHADDR, recLUT);
	armAsm->Ldr(RSCRATCHADDR, a64::MemOperand(RSCRATCHADDR, a64::x1, a64::LSL, 3));

	// Index with full PC: base + pc * 2 (not (pc & 0xFFFF) * 2)
	armAsm->Add(RSCRATCHADDR, RSCRATCHADDR, a64::Operand(a64::x0, a64::LSL, 1));

	armAsm->Ldr(RSCRATCHADDR, a64::MemOperand(RSCRATCHADDR));

	armAsm->Br(RSCRATCHADDR);

	return retval;
}

static const void* _DynGen_JITCompile()
{
	u8* retval = armGetCurrentCodePointer();

	// Flush pinned cycle delta (as the absolute counter) before the C call,
	// then re-derive after — recRecompile itself doesn't modify
	// cpuRegs.cycle, but other paths (e.g. block discard) might, and the
	// convention is "every C-call boundary syncs RECCYCLE both ways".
	armFlushCycleDelta();

	armFlushEEGPRPins(); // lazy-dirty seam: compile-time hooks read guest GPRs
	armAsm->Ldr(RWARG1, armCpuRegMem(&cpuRegs.pc));
	armEmitCall((void*)recRecompileFromDispatcher);

	armReloadCycleDelta();
	// Compile-time hooks (EntryPointCompilingOnCPUThread → game starting /
	// ELF load) can write guest GPRs — refresh the pin mirrors.
	armReloadEEGPRPins();

	armEmitJmp(DispatcherReg);

	return retval;
}

static const void* _DynGen_DispatcherEvent()
{
	// Out of line ahead of the entry, since the stub falls through into
	// DispatcherReg: put sp back on the base and rewrite the sentinel, which a
	// signal frame may have overwritten while sp was above it.
	a64::Label checked;
	u8* const reset = armGetCurrentCodePointer();
	armAsm->Ldr(RSCRATCHADDR, armCpuRegMem(&_cpuRegistersPack.eeHostStackBase));
#ifdef PCSX2_RECOMPILER_TESTS
	// The depth being emptied, kept as a maximum (negative when sp was above
	// the base, which never wins).
	armAsm->Mov(a64::x8, a64::sp);
	armAsm->Sub(a64::x8, RSCRATCHADDR, a64::x8);
	armMoveAddressToReg(a64::x9, &s_returnMissCounts[kCountDeepestReset]);
	armAsm->Ldr(a64::x10, a64::MemOperand(a64::x9));
	armAsm->Cmp(a64::x8, a64::x10);
	armAsm->Csel(a64::x10, a64::x8, a64::x10, a64::gt);
	armAsm->Str(a64::x10, a64::MemOperand(a64::x9));
#endif
	armAsm->Mov(a64::sp, RSCRATCHADDR);
	emitWriteSentinelAtSp();
	armAsm->B(&checked);

	u8* retval = armGetCurrentCodePointer();
	// The pair stack's bounds, before any C call: sp above the base (a JR $ra
	// popped the sentinel just before its event check) or more than
	// kHostStackDepthBound below it (calls that never return, or return
	// through other code) empties the stack. One unsigned compare of
	// sp - limit against the bound covers both. The bound holds at fired event
	// tests only; see the call-pair notes for the real ceiling.
	armAsm->Ldr(RSCRATCHADDR, armCpuRegMem(&_cpuRegistersPack.eeHostStackLimit));
	armAsm->Sub(RSCRATCHADDR, a64::sp, RSCRATCHADDR);
	armAsm->Cmp(RSCRATCHADDR, kHostStackDepthBound);
	armEmitCondBranch(a64::hi, reset);
	armAsm->Bind(&checked);

	// Flush pinned cycle delta for recEventTest (it reads cpuRegs.cycle for
	// counter / interrupt scheduling), then re-derive — the event test both
	// modifies cpuRegs.cycle (e.g. fast-forwarding to nextEventCycle) and
	// reschedules nextEventCycle itself.
	armFlushCycleDelta();
	// Store every pin: a savestate save from the host message pump at vsync
	// reads GPR memory, and recExitExecution leaves with only memory.
	armFlushEEGPRPins();
	armEmitCall(reinterpret_cast<const void*>(&recEventTest));
	armReloadCycleDelta();
	// A normal return means nothing wrote guest GPR memory: interrupt and
	// exception delivery write only CP0 and pc, and whatever does rewrite GPRs
	// (savestate load, VM reset, a recompiler reset from a settings change)
	// also requests an exit, so recEventTest leaves through recExitExecution
	// and EnterRecompiledCode reloads every pin on the way back in. The
	// callee-saved pins are still in their registers; reload only the ones
	// the call destroyed. (An in-place reset from recEventTest does not
	// return here; it re-enters through ReenterRecompiledCode.)
	armReloadEEClobberedPins();
	return retval; // falls through to DispatcherReg
}

static const void* _DynGen_EnterRecompiledCode()
{
	// ReenterRecompiledCode: called from C running under recompiled code that
	// has just reset the code region. Every frame below the pair stack's base
	// is abandoned (nothing returns into them; the way out stays the longjmp
	// to recExecute's frame, above the base), and the entry below starts again
	// on the same base with an empty stack. x20 may not hold RSTATE here.
	ReenterRecompiledCode = armGetCurrentCodePointer();
	armMoveAddressToReg(RSCRATCHADDR, &_cpuRegistersPack.eeHostStackBase);
	armAsm->Ldr(RSCRATCHADDR, a64::MemOperand(RSCRATCHADDR));
	armAsm->Add(a64::sp, RSCRATCHADDR, 16);

	u8* retval = armGetCurrentCodePointer();

	// We never return through this function — we exit via fastjmp_jmp (longjmp).
	// fastjmp_set/fastjmp_jmp save and restore callee-saved registers, so we
	// don't need armBeginStackFrame. The 16 bytes reserved here hold the
	// sentinel pair at the base of the pair stack.
	armAsm->Sub(a64::sp, a64::sp, 16);

	// Park PS2 FPU clamp constants in callee-saved scalar NEON registers.
	// s8 = +FLT_MAX, s9 = -FLT_MAX. AAPCS64 preserves the lower 64 bits of
	// d8-d15 across C calls, so these survive every armEmitCall path inside
	// JIT blocks without compile-time tracking. fpuClampResult and iCOP2
	// scalar VDIV/VSQRT/VRSQRT clamps read them directly. v8/v9 are removed
	// from the NEON allocator pool (see NEON_RESERVED_FPU_{MAX,MIN} in
	// iCore-arm64.cpp), so nothing in JIT codegen can clobber them.
	armAsm->Ldr(a64::s8, FLT_MAX);
	armAsm->Ldr(a64::s9, -FLT_MAX);

	// Same convention, three registers along: d11 = 2^kEeFprScaleExp, which
	// turns a slot into the value it denotes. The contract is on
	// NEON_RESERVED_EEFPU_UNSCALE; iFPUd-arm64.cpp is the consumer.
	//
	// Emitted unconditionally rather than under CHECK_FPU_FULL: two
	// instructions once per JIT entry are not worth a dispatcher that goes
	// stale if the clamp mode changes without a recompiler reset.
	armAsm->Mov(RXSCRATCH, kEeFprUnscaleBits);
	armAsm->Fmov(a64::VRegister(NEON_RESERVED_EEFPU_UNSCALE, 64), RXSCRATCH);

	// Load fastmem base into x19 if enabled
	if (CHECK_FASTMEM)
	{
		armMoveAddressToReg(RSCRATCHADDR, &vtlb_private::vtlbdata.fastmem_base);
		armAsm->Ldr(RFASTMEMBASE, a64::MemOperand(RSCRATCHADDR));
	}

	// Load &cpuRegs into RSTATE. Callee-saved, never modified by C, so this
	// load happens once per JIT entry. Subsequent cpuRegs.X accesses become
	// `Ldr/Str ..., [RSTATE, #offsetof(...)]` instead of materializing the
	// full address each time.
	armMoveAddressToReg(RSTATE, &cpuRegs);

	// An empty pair stack: the sentinel at sp, which is the base.
	armAsm->Mov(RSCRATCHADDR, a64::sp);
	armAsm->Str(RSCRATCHADDR, armCpuRegMem(&_cpuRegistersPack.eeHostStackBase));
	armAsm->Sub(RSCRATCHADDR, RSCRATCHADDR, kHostStackDepthBound);
	armAsm->Str(RSCRATCHADDR, armCpuRegMem(&_cpuRegistersPack.eeHostStackLimit));
	emitWriteSentinelAtSp();

	// Load pinned cycle delta into RECCYCLE (cycle - nextEventCycle; see
	// iR5900-arm64.h). The convention is that RECCYCLE holds the delta for
	// the entire duration of JIT execution, with flush+reload around C
	// calls that touch cycle/nextEventCycle.
	armReloadCycleDelta();

	// Load the write-through pin mirrors for every kEEPinTable entry
	// (see the REEPIN_* doc in iR5900-arm64.h).
	armReloadEEGPRPins();

	// Load &VU0 into RVU0. Same idea as RSTATE: VU0 is a static reference
	// (constant address), so iCOP2 codegen can reach every VURegs field via
	// [RVU0, #imm12]. Survives both armEmitCall and mVU dispatcher runs.
	armMoveAddressToReg(RVU0, &VU0);

	// Jump into dispatcher
	armEmitJmp(DispatcherReg);

	// Exit point — restore callee-saved and return
	// We get here via fastjmp_jmp, not via normal return
	return retval;
}

static const void* _DynGen_DispatchBlockDiscard()
{
	u8* retval = armGetCurrentCodePointer();
	armFlushEEClobberedPins(); // lazy-dirty seam: pairs with the reload below
	armEmitCall((void*)dyna_block_discard);
	// DispatcherReg's cache-hit path reloads nothing — restore the
	// caller-saved pins the C call clobbered before re-entering blocks.
	armReloadEEClobberedPins();
	armEmitJmp(DispatcherReg);
	return retval;
}

static const void* _DynGen_DispatchPageReset()
{
	u8* retval = armGetCurrentCodePointer();
	armFlushEEClobberedPins(); // lazy-dirty seam: pairs with the reload below
	armEmitCall((void*)dyna_page_reset);
	// See _DynGen_DispatchBlockDiscard.
	armReloadEEClobberedPins();
	armEmitJmp(DispatcherReg);
	return retval;
}

// Every recLUT entry of an unmapped page points here. Falls into RecErrorExit.
static const void* _DynGen_UnmappedRecLUTPage()
{
	u8* retval = armGetCurrentCodePointer();
	armAsm->Mov(RWARG1, 0);
	return retval;
}

// Leaves generated code for good through recError, with w0-w2 its arguments
// (w0 the code). Jumped to, not called. recExitExecution restores only the host
// registers fastjmp_set saved, so the cycle count and the pinned guest
// registers are stored first, as DispatcherEvent does before an exit from
// recEventTest.
static const void* _DynGen_RecErrorExit()
{
	u8* retval = armGetCurrentCodePointer();
	armFlushCycleDelta();
	armFlushEEGPRPins();
	armEmitCall((void*)recError);
	armAsm->Brk(0); // recError does not return
	return retval;
}

#if FPU_GUARD_MASK_STUB
// Shared PS2 FPU guard-bit masking stub. Branchless, GPR-only; does the masking
// but not the fadd/fsub, so one stub serves both add and sub (the caller does
// the op):
//   in:  w0 = operand A bits, w1 = operand B bits
//   out: w0 = masked A bits,  w1 = masked B bits
//   clobbers w0/w1/w8/w9/w10/w16/w17, x30; no NEON, no memory. Leaf (ret x30).
//
// ⚠️ Scratches must stay OFF the int-allocator pools: a resident FCR31
// (ARM64TYPE_FPRC, GE-12) lives in {x2-x7, x14, x15} across ops and is NOT
// evicted around this call (the caller emits a raw bl, no iFlushCall). The
// original w2-w6 scratch choice corrupted it — the SotC guard-bit bug; see
// fpuEmitGuardedAddSub's contract note and the
// EeRecFpu.CompareSurvivesInterposedGuardedAdd* tests. w8-w10 are the
// non-allocatable value scratches, w16/w17 the vixl/addr scratches (dead
// across a bl — veneers may clobber them anyway).
static const void* _DynGen_FpuGuardMaskStub()
{
	u8* retval = armGetCurrentCodePointer();
	armAsm->Ubfx(a64::w8, a64::w0, 23, 8);              // expA
	armAsm->Ubfx(a64::w9, a64::w1, 23, 8);              // expB
	armAsm->Sub(a64::w8, a64::w8, a64::w9);             // diff = expA - expB
	armAsm->Sub(a64::w9, a64::w8, 1);                   // diff - 1
	armAsm->Mvn(a64::w10, a64::wzr);                    // 0xffffffff
	armAsm->Lsl(a64::w9, a64::w10, a64::w9);            // mask B: clear low (diff-1) bits
	armAsm->Lsl(a64::w16, a64::w10, 31);                // 0x80000000 (sign-only)
	armAsm->Cmp(a64::w8, 25);
	armAsm->Csel(a64::w9, a64::w16, a64::w9, a64::ge);  // diff >= 25 -> keep only sign
	armAsm->And(a64::w9, a64::w1, a64::w9);             // masked-B candidate
	armAsm->Mvn(a64::w17, a64::w8);                     // ~diff = -diff - 1
	armAsm->Lsl(a64::w17, a64::w10, a64::w17);          // mask A: clear low (-diff-1) bits
	armAsm->Cmn(a64::w8, 25);
	armAsm->Csel(a64::w17, a64::w16, a64::w17, a64::le); // diff <= -25 -> keep only sign
	armAsm->And(a64::w17, a64::w0, a64::w17);           // masked-A candidate
	armAsm->Cmp(a64::w8, 0);
	armAsm->Csel(a64::w1, a64::w9, a64::w1, a64::gt);   // diff > 0 -> B is smaller, mask B
	armAsm->Csel(a64::w0, a64::w17, a64::w0, a64::lt);  // diff < 0 -> A is smaller, mask A
	armAsm->Ret();
	return retval;
}
#endif // FPU_GUARD_MASK_STUB

static void _DynGen_Dispatchers()
{
	const u8* start = armGetCurrentCodePointer();

	// Call sites take a pair's key from $ra's pin (emitCallPairPush). vixl's
	// registers are not constexpr, so the pin table cannot be checked by a
	// static_assert; this runs at every generation instead.
	const a64::Register* ra_pin = armEEPinForGPR(31);
	pxAssertRel(ra_pin && ra_pin->GetCode() == REEPIN_RA.GetCode(), "call pairs take their key from $ra's pin in REEPIN_RA");

	StackBaseStub = _DynGen_StackBaseStub(); // before anything writes a sentinel
	DispatcherEvent = _DynGen_DispatcherEvent();
	DispatcherReg = _DynGen_DispatcherReg(); // DispatcherEvent falls into it
	_DynGen_ReturnMiss();
#if FPU_GUARD_MASK_STUB
	g_fpuGuardMaskStub = _DynGen_FpuGuardMaskStub();
#endif
	cop2DynGenSyncStubs();
	cop2DynGenModelStubs();
	fpuDynGenModelStubs();

	JITCompile = _DynGen_JITCompile();
	EnterRecompiledCode = _DynGen_EnterRecompiledCode();
	DispatchBlockDiscard = _DynGen_DispatchBlockDiscard();
	DispatchPageReset = _DynGen_DispatchPageReset();
	UnmappedRecLUTPage = _DynGen_UnmappedRecLUTPage();
	RecErrorExit = _DynGen_RecErrorExit(); // must follow UnmappedRecLUTPage

	// Block linker: stale / not-yet-compiled link sites divert to
	// DispatcherReg — re-dispatch from the pc the site's tail already
	// stored, never a direct re-compile (see the stale-dispatch policy in
	// BaseblockEx-arm64.h). JITCompile is the direct-instantiation
	// fallback and stays registered for the unit tests' sake.
	recBlocks.SetJITCompile(JITCompile);
	recBlocks.SetDispatcher(DispatcherReg);

	Perf::any.Register(start, static_cast<u32>(armGetCurrentCodePointer() - start), "EE Dispatcher");
}

// =====================================================================================================
//  Error handling
// =====================================================================================================

[[noreturn]] static void recError(u32 error, u32 jump_pc, u32 jump_rs)
{
	if (error == kRecErrorUnmappedPage)
	{
		Host::ReportErrorAsync("R5900 Exception",
			fmt::format("Jump to unmapped recLUT page (PC: 0x{:08x})", cpuRegs.pc));
		RecErrorReport::LogEe(RecErrorReport::Kind::UnmappedPage, std::nullopt);
	}
	else if (error == kRecErrorUnalignedEret)
	{
		Host::ReportErrorAsync("R5900 Exception",
			fmt::format("ERET to unaligned address (PC: 0x{:08x})", cpuRegs.pc));
		RecErrorReport::LogEeEret(jump_pc);
	}
	else
	{
		Host::ReportErrorAsync("R5900 Exception",
			fmt::format("Jump to unaligned address (PC: 0x{:08x})", cpuRegs.pc));
		std::optional<RecErrorReport::Jump> jump;
		if (error == kRecErrorUnalignedJump)
			jump = RecErrorReport::Jump{jump_pc, jump_rs, cpuRegs.pc};
		RecErrorReport::LogEe(RecErrorReport::Kind::UnalignedJump, jump);
	}

	// Runs on the EE thread with fastjmp_set armed, so it can leave at once.
	// Cpu->ExitExecution only sets the flag the next event test reads, and the
	// generated code that called this has no path back to an event test.
	VMManager::SetPaused(true);
	recExitExecution();
}

void recEmitEretTargetCheck(u32 eret_pc)
{
	// ERET takes the pc from EPC or ErrorEPC, which the guest can set to
	// anything. The pins and the cycle count are live in their registers here
	// (recBranchCallNoGprWrite reloaded them), which RecErrorExit expects. The
	// error path is out of line: three instructions on the normal one.
	armAsm->Ldr(RWSCRATCH, armCpuRegMem(&cpuRegs.pc));
	armAsm->Tst(RWSCRATCH, 3);
	recEmitColdIslandBranch(a64::ne, [eret_pc]() {
		armAsm->Mov(a64::w1, eret_pc);
		armAsm->Mov(RWARG1, kRecErrorUnalignedEret);
		armEmitJmp(RecErrorExit);
	});
}

// =====================================================================================================
//  Code generation helpers
// =====================================================================================================

void iFlushCall(int flushtype)
{
	// A run of COP2 FMACs keeps MAC/STATUS in caller-saved q21/q22, and every
	// way out of a block comes through here: write the run to VU0 first.
	cop2FlagRunClose();

	// EP-2b: the COP2 VF residency cache lives in caller-saved q16-q20 and
	// never survives a C-call seam — write back dirty slots and invalidate
	// before anything else. Every block tail also funnels through here; the
	// SetBranch* fork tails restore the compile-time state afterwards
	// (Cop2VfCacheScope) so each fork emits its own writebacks.
	cop2VfCacheFlush();

	// SL-13: the callee may clobber the caller-saved q25/q26 clamp-constant
	// broadcasts — pure compile-time invalidation (constants are clean by
	// definition; the next clamp site re-materializes with 2 Dups).
	// Unconditional on flushtype: ANY C call can clobber them.
	cop2ClampConstsInvalidate();

	// Free caller-saved registers
	for (int i = 0; i < NUM_ARM_GPR_REGS; i++)
	{
		if (!arm64gprs[i].inuse)
			continue;

		if (!armIsCalleeSavedRegister(i) ||
			((flushtype & FLUSH_FREE_NONTEMP_X86) && arm64gprs[i].type != ARM64TYPE_TEMP) ||
			((flushtype & FLUSH_FREE_TEMP_X86) && arm64gprs[i].type == ARM64TYPE_TEMP))
		{
			_freeArm64GPR(i);
		}
	}

	// GE-15: FPR-class slots (NEONTYPE_FPREG/FPACC) in the callee-saved
	// q10-q15 range survive plain C-helper seams — AAPCS64 preserves the
	// LOWER 64 bits of v8-v15, and this class only ever reads/writes lane 0,
	// at S width, or at D width where eeClampMode 3 and up put a relocated
	// double in the slot. Both fit the preserved half, and _writebackNEONreg stores
	// the same width it filled, so post-call garbage above it is never
	// observed. Writeback if
	// dirty but KEEP mapped — 4248's writeback-dirty-but-keep passes, whose
	// type-mask 0x482 likewise excludes the 128-bit classes: GPRREG quads /
	// VFREG upper lanes are caller-saved and must still flush
	// (feedback_arm64_callee_saved_neon_const_pattern).
	//
	// Retention is vetoed by FLUSH_FREE_XMM: FLUSH_EVERYTHING/INTERPRETER
	// carry it (interp fallbacks like recRSQRT_S RMW fpr[]/ACC memory in C,
	// so a kept slot would go stale), and the COP2 macro wrappers pass it
	// explicitly (the inlined mVU bodies need the NEON file to themselves).
	// Everything outside q10-q15 always frees (x86 iFlushCall model,
	// pcsx2/x86/ix86-32/iR5900.cpp:1196-1207 — all XMM caller-saved there).
	for (int i = 0; i < NUM_ARM_NEON_REGS; i++)
	{
		if (!arm64neon[i].inuse)
			continue;

		const bool retainable = !(flushtype & FLUSH_FREE_XMM) &&
			static_cast<u32>(i) >= NEON_CALLEE_SAVED_START &&
			static_cast<u32>(i) < NEON_CALLEE_SAVED_END &&
			(arm64neon[i].type == NEONTYPE_FPREG || arm64neon[i].type == NEONTYPE_FPACC);
		if (retainable)
			_flushNEONreg(i);
		else
			_freeNEONreg(i);
	}

	if (flushtype & FLUSH_ALL_X86)
		_flushArm64GPRregs();

	// the callee can't write guest GPRs, so const values are written back
	// for memory coherence but the marks survive. Post-call code keeps
	// folding const addresses (x86 parity: FLUSH_FULLVTLB doesn't even
	// write the values). Without the modifier (interpreter seams),
	// delete: the callee may change cpuRegs.GPR.
	if (flushtype & FLUSH_CONSTANT_REGS)
		_flushConstRegs(!(flushtype & FLUSH_CONST_KEEP));

	if ((flushtype & FLUSH_PC) && !g_cpuFlushedPC)
	{
		armAsm->Mov(RWSCRATCH, pc);
		armAsm->Str(RWSCRATCH, armCpuRegMem(&cpuRegs.pc));
		g_cpuFlushedPC = true;
	}

	if ((flushtype & FLUSH_CODE) && !g_cpuFlushedCode)
	{
		armAsm->Mov(RWSCRATCH, cpuRegs.code);
		armAsm->Str(RWSCRATCH, armCpuRegMem(&cpuRegs.code));
		g_cpuFlushedCode = true;
	}

	// Lazy-dirty pin seam (EE-SRA 2 WS-B; no-op in write-through mode).
	// Flush ALL pins only before GPR-READING callees — the exact
	// FLUSH_INTERPRETER mode (recCall/recBranchCall interpreter fallbacks).
	// FLUSH_KEEP_PINS opts out for callees with a known read set and no GPR
	// writes (recBranchCallNoGprWrite, Interp::MTC0), whose call sites store
	// only the pins they need. FLUSH_EVERYTHING at block tails is NOT a C seam: dirty
	// pins deliberately ride across the dispatcher in their registers (the
	// entire prize), and the JIT-exit paths (JITCompile/DispatcherEvent
	// stubs) flush explicitly. Lighter modes flush nothing here — their
	// call sites carry the caller-saved flush paired with the reload.
	// Ordered after _flushConstRegs: a const-tracked pinned reg
	// materializes through the pin first. First lazy census with the naive
	// FLUSH_ALL_X86 gate: +224k emitted Strs (+20%) — placement is the
	// whole game here.
	if ((flushtype & FLUSH_INTERPRETER) == FLUSH_INTERPRETER && !(flushtype & FLUSH_KEEP_PINS))
		armFlushEEGPRPins();

#if 0
	// Disabled in x86 too (iR5900.cpp:1235-1242). Left here #if 0'd so the
	// FLUSH_CAUSE / g_maySignalException mechanism stays a faithful mirror of
	// x86 and re-enables in lockstep if upstream ever does.
	if ((flushtype == FLUSH_CAUSE) && !g_maySignalException)
	{
		if (g_recompilingDelaySlot)
		{
			armAsm->Ldr(RWSCRATCH, armCpuRegMem(&cpuRegs.CP0.n.Cause));
			armAsm->Orr(RWSCRATCH, RWSCRATCH, 1u << 31); // BD
			armAsm->Str(RWSCRATCH, armCpuRegMem(&cpuRegs.CP0.n.Cause));
		}
		g_maySignalException = true;
	}
#endif
}

// Emit cpuRegs.CP0.n.Cause &= ~(1 << 31) — clears the branch-delay (BD) bit.
// Mirrors x86's inline `xAND(ptr32[&cpuRegs.CP0.n.Cause], ~(1 << 31))`.
static void armClearCauseBD()
{
	armAsm->Ldr(RWSCRATCH, armCpuRegMem(&cpuRegs.CP0.n.Cause));
	armAsm->And(RWSCRATCH, RWSCRATCH, ~(1u << 31));
	armAsm->Str(RWSCRATCH, armCpuRegMem(&cpuRegs.CP0.n.Cause));
}

// Interp-called ops assume the interpreter's post-fetch convention:
// cpuRegs.pc = op + 4 at handler entry (trap()/SYSCALL/BREAK subtract 4 to
// find the faulting op). Non-delay-slot compiles advance `pc` before the
// body, so FLUSH_PC already matches; delay slots advance only afterwards —
// compensate here or a raising delay-slot op computes EPC one slot low
// under the cpuRegs.branch bracket. (AX-05)
static u32 interpCallFlushPcBias()
{
	return g_recompilingDelaySlot ? 4 : 0;
}

// Bridges for mVU macro-mode emit bodies (can't see kEEPinTable): emit the
// caller-saved pin flush-before / reload-after around a C call emitted inline
// into an EE block. The flush is a lazy-dirty-mode no-op in write-through.
void armEmitEEClobberedPinFlushForCOP2()
{
	armFlushEEClobberedPins();
}

void armEmitEEClobberedPinReloadForCOP2()
{
	armReloadEEClobberedPins();
}

void recCall(void (*func)())
{
	const u32 saved_pc = pc;
	pc += interpCallFlushPcBias();
	iFlushCall(FLUSH_INTERPRETER);
	pc = saved_pc;

	// Flush the delta → cpuRegs.cycle so the interpreter sees the live cycle
	// value (some opcodes — COP0 Count, TLB miss, branch helpers — read it).
	armFlushCycleDelta();

	armEmitCall((void*)func);

	// Re-derive the delta in case the interpreter modified cpuRegs.cycle or
	// rescheduled nextEventCycle.
	armReloadCycleDelta();

	// The interpreter writes guest GPRs in memory — refresh the pin mirrors.
	armReloadEEGPRPins();
}

void recBranchCall(void (*func)())
{
	const u32 saved_pc = pc;
	pc += interpCallFlushPcBias(); // see recCall (AX-05)
	iFlushCall(FLUSH_INTERPRETER);
	pc = saved_pc;

	// Apply accumulated block cycles to the delta, then flush to memory
	// before the C call — the interpreter's intEventTest reads
	// cpuRegs.cycle. Re-derive after, so the g_branch=2 exit code that
	// follows can keep using RECCYCLE.
	recEeIssueChargeCall();
	u32 cycles = scaleblockcycles_clear(EeChargeForm::AddImm12);
	if (cycles > 0)
		armAsm->Add(RECCYCLE, RECCYCLE, cycles);
	recEeNoteChargeSite(EeChargeSite::BranchCall);

	armFlushCycleDelta();

	armEmitCall((void*)func);
	g_branch = 2;

	armReloadCycleDelta();
	armReloadEEGPRPins();
}

// recBranchCall for a callee that reads at most the guest GPRs in `gpr_reads`
// (bit n = GPR n) from memory and writes none: ERET, EI, and SYSCALL when the
// call number is a constant the interpreter has no case for. The full seam
// stores all nine pins and reloads all nine; this one stores the pins the
// callee reads plus the caller-saved pins, and reloads only the caller-saved
// ones. Callee-saved pins stay dirty in their registers across the call and
// across the dispatcher, under the same rule as any block tail: every later
// C reader of GPR memory (the event-test and compile stubs, interpreter
// fallbacks) stores the pins itself first.
//
// The callee must not write a guest GPR. A write would land in memory behind
// a callee-saved pin that is not reloaded, and the pin would overwrite it at
// the next flush.
void recBranchCallNoGprWrite(void (*func)(), u32 gpr_reads)
{
	const u32 saved_pc = pc;
	pc += interpCallFlushPcBias(); // see recCall
	iFlushCall(FLUSH_INTERPRETER | FLUSH_KEEP_PINS);
	pc = saved_pc;

	recEeIssueChargeCall();
	u32 cycles = scaleblockcycles_clear(EeChargeForm::AddImm12);
	if (cycles > 0)
		armAsm->Add(RECCYCLE, RECCYCLE, cycles);
	recEeNoteChargeSite(EeChargeSite::BranchCallNoGprWrite);

	armFlushCycleDelta();
	armFlushEEPinsForCall(gpr_reads);

	armEmitCall((void*)func);
	g_branch = 2;

	armReloadCycleDelta();
	armReloadEEClobberedPins();
}

// s_nBlockCycles is 3-bit fixed point. Divide by 8 when done!
// Scaling blocks under 40 cycles seems to produce countless problems, so let's try to avoid them.
// Matches x86 scaleblockcycles_calculation() in ix86-32/iR5900.cpp
#define DEFAULT_SCALED_BLOCKS() (s_nBlockCycles >> 3)

// The scaler for an explicit selector. The production entry point below passes the
// live effective one; the encoding-form classifier passes each selector the governor
// could move to, to see what this block would be charged there. Keep this the only
// copy of the formula besides the interpreter's: a slip in either is a silent timing
// change (ee_rec_cycle_rate_tests).
static u32 scaleblockcycles_calculation_for(s8 cyclerate)
{
	const bool lowcycles = (s_nBlockCycles <= 40);
	u32 scale_cycles = 0;

	if (cyclerate == 0 || lowcycles || cyclerate < -99 || cyclerate > 3)
		scale_cycles = DEFAULT_SCALED_BLOCKS();

	else if (cyclerate > 1)
		scale_cycles = s_nBlockCycles >> (2 + cyclerate);

	else if (cyclerate == 1)
		scale_cycles = DEFAULT_SCALED_BLOCKS() / 1.3f;

	else if (cyclerate == -1)
		scale_cycles = (s_nBlockCycles <= 80 || s_nBlockCycles > 168 ? 5 : 7) * s_nBlockCycles / 32;

	else
		scale_cycles = ((5 + (-2 * (cyclerate + 1))) * s_nBlockCycles) >> 5;

	return (scale_cycles < 1) ? 1 : scale_cycles;
}

static u32 scaleblockcycles_calculation()
{
	return scaleblockcycles_calculation_for(EECycleRate::GetEffective());
}

static u32 scaleblockcycles_clear_impl()
{
	const u32 scaled = scaleblockcycles_calculation();

	const s8 cyclerate = EECycleRate::GetEffective();
	const bool lowcycles = (s_nBlockCycles <= 40);

	if (!lowcycles && cyclerate > 1)
		s_nBlockCycles &= (0x1 << (cyclerate + 2)) - 1;
	else
		s_nBlockCycles &= 0x7;

	return scaled;
}

// Charge sites emitted since the last reset. Counted in scaleblockcycles_clear()
// rather than at each emitter: every emitter calls it once per site, and the scaler
// floors its charge at 1 (pinned by ee_rec_cycle_rate_tests), so a consumed charge
// always has an instruction emitted for it.
static u32 s_eeChargeSites = 0;

// Sites whose charge would not stay in one instruction across the governor's
// window, and blocks holding at least one of them.
static u32 s_eeFormChangeSites = 0;
static u32 s_eeFormChangeBlocks = 0;
static bool s_eeBlockHasFormChange = false;

// Does `charge` still fit the single-instruction form this site was emitted
// in? A charge that stops fitting cannot be patched in place: vixl would emit a
// longer sequence for it, and there is no room on the page.
//
// The MOVZ test is deliberately the narrow one. vixl also reaches one
// instruction through MOVN or an ORR-immediate for some values, so for that site
// the count below is an upper bound. Failing at all takes a charge over 65535,
// which no realistic block reaches.
static bool eeChargeFitsForm(u32 charge, EeChargeForm form)
{
	switch (form)
	{
		case EeChargeForm::AddImm12:
			// vixl Assembler::IsImmAddSub. Anything else makes AddSubMacro
			// acquire a scratch register and emit a materialise-then-add of
			// two to five instructions.
			return (charge <= 0xfffu) || (((charge >> 12) <= 0xfffu) && ((charge & 0xfffu) == 0));

		case EeChargeForm::MovzImm16:
			// vixl Assembler::IsImmMovz for a 32-bit destination: at least one
			// of the two halfwords clear.
			return ((charge & 0xffff0000u) == 0) || ((charge & 0x0000ffffu) == 0);
	}
	return false;
}

// Whether this site's charge stops being a single instruction at any selector in
// the governor's window, [GetFloor(), GetConfigured()] (at most three values).
// Returns true when it does: such a site cannot be repaired by rewriting its
// immediate, so the transition pass invalidates and recompiles its block instead.
static bool eeClassifyChargeForm(EeChargeForm form)
{
	const s8 floor = EECycleRate::GetFloor();
	const s8 top = EECycleRate::GetConfigured();

	for (int sel = floor; sel <= top; sel++)
	{
		if (eeChargeFitsForm(scaleblockcycles_calculation_for(static_cast<s8>(sel)), form))
			continue;

		s_eeFormChangeSites++;
		if (!s_eeBlockHasFormChange)
		{
			s_eeBlockHasFormChange = true;
			s_eeFormChangeBlocks++;
		}
		return true;
	}
	return false;
}

// The charge-site side table: one record per emitted charge, so a cycle-rate
// transition can rewrite the immediates in place instead of resetting the
// recompiler.
//
// Records live in their own vectors rather than on BASEBLOCKEX, which is memcpy'd
// on grow, memmove'd on insert and erased without destructors; a pointer field
// there would need ownership handling on three paths that have none. A flat
// vector also suits the pass, which walks in code-address order.
//
// Nothing prunes them. They grow by one record per site actually emitted, so they
// are bounded by arena occupancy. Patching a record whose block has since been
// recompiled writes into orphaned code, which nothing executes.

// This site's charge leaves its single-instruction encoding form somewhere in
// the governor's window, so its block cannot be repaired in place.
static constexpr u8 kEeChargeUnpatchable = 1u << 0;

// This site is the block's entry point, and is patchable while the block is live.
// The only thing that overwrites an entry word is Arm64BaseBlocks::Remove/Invalidate,
// which stamps a `B` redirect stub over it, so an entry record whose word no longer
// decodes as its form belongs to a removed block and the pass skips it instead of
// refusing.
static constexpr u8 kEeChargeAtBlockEntry = 1u << 1;

struct EeChargeRecord
{
	u32 offset;        // from the base of the arena this record's vector covers
	u32 raw;           // s_nBlockCycles as this site saw it, before the mask
	u32 owner_startpc; // the block that emitted it, so a flagged one is findable
	u8  form;
	u8  flags;
};

// Two vectors because the two arenas have different bases and are flushed as
// separate ranges. Appended in emit order, which is increasing code address
// within each arena.
static std::vector<EeChargeRecord> s_eeChargeRecords;
static std::vector<EeChargeRecord> s_eeColdChargeRecords;

// scaleblockcycles_clear() knows the raw and the form but runs before the
// emitter emits, so it cannot know the address. It parks what it has here and
// recEeNoteChargeSite() picks it up one instruction later.
static bool s_eeChargePending = false;
static u32 s_eeChargePendingRaw = 0;
static u32 s_eeChargePendingCharge = 0;
static EeChargeForm s_eeChargePendingForm = EeChargeForm::AddImm12;
static bool s_eeChargePendingUnpatchable = false;

// Does the word at a charge site actually carry the form the emitter declared?
// Checked at record time against what vixl really emitted, and again by the
// patch pass before it writes.
//
//   ADD/ADDS (immediate), 64-bit:  sf=1 op=0 S=? 10001 sh imm12 Rn Rd
//     0x91000000 (ADD) or 0xB1000000 (ADDS), bit 23 clear, Rn = Rd = RECCYCLE.
//   MOVZ (32-bit):                 sf=0 opc=10 100101 hw imm16 Rd
//     0x52800000 with hw = 0 and Rd = RWARG2.
//
// A charge that outgrew its immediate makes vixl acquire a scratch register
// and emit a materialise-then-add, whose last instruction is the shifted-
// REGISTER form of ADD (0x8B...). This test tells the two apart by reading the
// page, not by trusting bookkeeping.
static bool eeChargeSiteHasForm(u32 word, EeChargeForm form)
{
	switch (form)
	{
		case EeChargeForm::AddImm12:
		{
			const u32 fixed = word & 0xFF800000u;
			if (fixed != 0x91000000u && fixed != 0xB1000000u)
				return false;
			return ((word & 0x1Fu) == RECCYCLE.GetCode()) &&
			       (((word >> 5) & 0x1Fu) == RECCYCLE.GetCode());
		}

		case EeChargeForm::MovzImm16:
			return ((word & 0xFF800000u) == 0x52800000u) && ((word & 0x00600000u) == 0) &&
			       ((word & 0x1Fu) == RWARG2.GetCode());
	}
	return false;
}

// Rewrite only the immediate field, leaving every other bit as vixl emitted it
// — the S bit that separates ADD from ADDS, the operand size, the registers.
// Only meaningful when eeChargeFitsForm(charge, form) says the charge still
// fits; the caller checks that first.
static u32 eeEncodeChargeWord(u32 word, EeChargeForm form, u32 charge)
{
	switch (form)
	{
		case EeChargeForm::AddImm12:
			// sh at bit 22, imm12 at 21..10. sh = 1 is the shifted-by-12 form
			// vixl picks for a charge that is a multiple of 4096.
			word &= ~0x007FFC00u;
			return (charge <= 0xfffu) ? (word | (charge << 10))
			                          : (word | 0x00400000u | ((charge >> 12) << 10));

		case EeChargeForm::MovzImm16:
			// hw at 22..21 (stays 0), imm16 at 20..5.
			word &= ~0x007FFFE0u;
			return word | (charge << 5);
	}
	return word;
}

#ifdef PCSX2_RECOMPILER_TESTS
// The fraction of a cycle the charge-scaling test hook carries, in 1/8192.
static u64 s_eeTestChargeAcc = 0;
#endif

u32 scaleblockcycles_clear(EeChargeForm form)
{
	s_eeChargeSites++;
	pxAssertMsg(!s_eeChargePending,
		"an EE cycle charge was computed and never recorded at a site");

	// Before the impl: it masks s_nBlockCycles down to the retained remainder,
	// and both the classifier and the side table need the raw this site saw.
	s_eeChargePendingRaw = s_nBlockCycles;
	s_eeChargePendingForm = form;
	s_eeChargePendingUnpatchable = eeClassifyChargeForm(form);
	s_eeChargePendingCharge = scaleblockcycles_clear_impl();
	s_eeChargePending = true;

#ifdef PCSX2_RECOMPILER_TESTS
	// Test hook: every charge scaled by (1024 + extra) / 1024, the fraction
	// carried at run time from one charge to the next, as the interpreter
	// carries it. Emitted ahead of the site's own instruction, which stays the
	// last one written.
	if (const u32 extra = R5900::Issue::g_testExtraPer1024)
	{
		// x16 and x17 may hold anything here; they are saved around it.
		const u32 consumed = s_eeChargePendingRaw - s_nBlockCycles;
		const a64::Register addr = a64::x16;
		const a64::Register acc = a64::x17;
		armAsm->Stp(addr, acc, a64::MemOperand(a64::sp, -16, a64::PreIndex));
		armAsm->Mov(addr, reinterpret_cast<uintptr_t>(&s_eeTestChargeAcc));
		armAsm->Ldr(acc, a64::MemOperand(addr));
		armAsm->Mov(addr, static_cast<u64>(consumed) * extra);
		armAsm->Add(acc, acc, addr);
		armAsm->Add(RECCYCLE, RECCYCLE, a64::Operand(acc, a64::LSR, 13));
		armAsm->And(acc, acc, 0x1FFF);
		armAsm->Mov(addr, reinterpret_cast<uintptr_t>(&s_eeTestChargeAcc));
		armAsm->Str(acc, a64::MemOperand(addr));
		armAsm->Ldp(addr, acc, a64::MemOperand(a64::sp, 16, a64::PostIndex));
	}
#endif

	// The scaler floors at 1, so every caller below emits its charge
	// instruction — the `if (cycles != 0) ... else Cmp` arms are dead. The
	// record protocol depends on that: a caller that emitted nothing would
	// leave the charge unconsumed and trip the assertion above at the next
	// site.
	pxAssert(s_eeChargePendingCharge >= 1);
	return s_eeChargePendingCharge;
}

#ifdef PCSX2_RECOMPILER_TESTS
// Per-emitter tally, for the coverage tests. Cleared with the rest of the
// side table.
static u32 s_eeChargeSiteByEmitter[static_cast<int>(EeChargeSite::Count)] = {};

u32 recEeGetChargeSiteCountFor(EeChargeSite which)
{
	return s_eeChargeSiteByEmitter[static_cast<int>(which)];
}
#endif

void recEeNoteChargeSite(EeChargeSite which)
{
#ifdef PCSX2_RECOMPILER_TESTS
	s_eeChargeSiteByEmitter[static_cast<int>(which)]++;
#else
	(void)which;
#endif

	pxAssertMsg(s_eeChargePending, "an EE charge site was recorded with no charge behind it");
	s_eeChargePending = false;

	// The instruction just emitted. Taken from the cursor rather than from a
	// pointer captured before the emit, because vixl may flush a literal pool
	// on its way in — the last word written is the charge either way.
	const u8* const site = armGetCurrentCodePointer() - 4;

	// A charge can be a block's own entry point, even though the manual-protection
	// check and pin reloads normally come first. Two ways in: a block whose first
	// guest instruction is a COP2 op needing a VU0 sync emits its charge Add before
	// anything else, on a page still write-protected, so there is no
	// manual-protection prologue
	// (EeVu0Cop2GuardMask.MultiplyAccumulateFormsMatchTheInterpreter compiles
	// exactly that); and constant propagation, since `addiu t0, zero, 1` emits no
	// code, so anything behind one lands on the entry.
	//
	// It is recorded, not refused: while the block is live the entry word is the
	// ADD/ADDS this record describes, and patching only moves the immediate. The
	// flag lets the pass recognise a removed block (the word is now a redirect
	// stub) without mistaking it for the recompiler contradicting itself.
	const bool at_block_entry =
		(s_pCurBlockEx && reinterpret_cast<uptr>(site) == s_pCurBlockEx->fnptr);

	const EeChargeForm form = s_eeChargePendingForm;
	const u32 charge = s_eeChargePendingCharge;

	u32 word = 0;
	std::memcpy(&word, armGetWritableCodePtr(const_cast<u8*>(site)), sizeof(word));

	const bool single = eeChargeSiteHasForm(word, form) &&
	                    (eeEncodeChargeWord(word, form, charge) == word);
	pxAssertMsg(!eeChargeFitsForm(charge, form) || single,
		"an EE cycle-charge site did not emit the single instruction its form names");

	u8 flags = 0;
	if (s_eeChargePendingUnpatchable || !single)
		flags |= kEeChargeUnpatchable;
	if (at_block_entry)
		flags |= kEeChargeAtBlockEntry;

	// Which arena. Everything at or above s_coldBase is the cold side-exit
	// arena (the constant pool above it holds no charge sites).
	const bool cold = (s_coldBase != nullptr && site >= s_coldBase);
	const u8* const base = cold ? s_coldBase : SysMemory::GetEERec();
	std::vector<EeChargeRecord>& table = cold ? s_eeColdChargeRecords : s_eeChargeRecords;

	pxAssert(site >= base);
	table.push_back(EeChargeRecord{
		static_cast<u32>(site - base),
		s_eeChargePendingRaw,
		s_pCurBlockEx ? s_pCurBlockEx->startpc : 0,
		static_cast<u8>(form),
		flags});
}

#ifdef PCSX2_RECOMPILER_TESTS
u32 recEeGetChargeRecordCount()
{
	return static_cast<u32>(s_eeChargeRecords.size() + s_eeColdChargeRecords.size());
}

bool recEeArenaExtent(bool cold, uptr* base, u32* used)
{
	if (!s_coldBase || !recPtr)
		return false;
	u8* const arena_base = cold ? s_coldBase : SysMemory::GetEERec();
	u8* const arena_end = cold ? s_coldPtr : recPtr;
	*base = reinterpret_cast<uptr>(arena_base);
	*used = static_cast<u32>(arena_end - arena_base);
	return true;
}

u32 recEeEncodeChargeWordForTest(u32 word, EeChargeForm form, u32 charge)
{
	return eeEncodeChargeWord(word, form, charge);
}

bool recEeChargeWordHasFormForTest(u32 word, EeChargeForm form)
{
	return eeChargeSiteHasForm(word, form);
}
#endif

// Charge sites emitted since the last reset, and blocks currently registered.
u32 recEeGetChargeSiteCount()
{
	return s_eeChargeSites;
}

u32 recEeGetFormChangeSiteCount()
{
	return s_eeFormChangeSites;
}

u32 recEeGetFormChangeBlockCount()
{
	return s_eeFormChangeBlocks;
}

u32 recEeGetLiveBlockCount()
{
	return recBlocks.size();
}

#ifdef PCSX2_RECOMPILER_TESTS
// Test-only: drive the production block-cycle scaler with a synthetic raw
// count so a characterization table can pin the seven selector formulas
// without transcribing them into the test. Returns the charge; hands back the
// remainder the scaler retains for the next block. Restores s_nBlockCycles.
u32 recEeScaleBlockCyclesForTest(u32 raw_block_cycles, u32* out_remainder)
{
	const u32 saved = s_nBlockCycles;
	s_nBlockCycles = raw_block_cycles;
	// The impl, not the counting wrapper: a synthetic raw driven through the
	// scaler emits nothing, so it is not a charge site.
	const u32 charge = scaleblockcycles_clear_impl();
	if (out_remainder)
		*out_remainder = s_nBlockCycles;
	s_nBlockCycles = saved;
	return charge;
}
#endif

void _eeFlushAllDirty()
{
	_flushConstRegs(false);
	_flushArm64GPRregs();
	_flushNEONregs();
}

void _eeOnWriteReg(int reg, int signext)
{
	GPR_DEL_CONST(reg);
}

void _deleteEEreg(int reg, int flush)
{
	if (!reg)
		return;
	if (flush && GPR_IS_CONST1(reg))
		_flushConstReg(reg);

	GPR_DEL_CONST(reg);
	_deleteGPRtoArm64GPR(reg, flush ? DELETE_REG_FREE : DELETE_REG_FREE_NO_WRITEBACK);
	// NEON side: ALWAYS writeback before free. EE GPRs are 128-bit and scalar
	// MIPS ops only overwrite UD[0]; the slot's UD[1] holds the live upper-64
	// from a prior MMI write (MMI routes through eeRecompileCodeXMM, so Rd stays
	// live in the slot with MODE_WRITE). Dropping without writeback silently
	// zeros UD[1] in memory and breaks the interpreter's "preserve UD[1]"
	// contract for LUI/MFLO/MOVZ/ADDIU/...
	_deleteGPRtoNEONreg(reg, DELETE_REG_FREE);
}

void _deleteEEreg128(int reg)
{
	if (!reg)
		return;
	if (GPR_IS_CONST1(reg))
		_flushConstReg(reg);

	GPR_DEL_CONST(reg);
	_deleteGPRtoArm64GPR(reg, DELETE_REG_FREE_NO_WRITEBACK);
	_deleteGPRtoNEONreg(reg, DELETE_REG_FREE);
}

void _flushEEreg(int reg, bool clear)
{
	if (!reg)
		return;

	if (GPR_IS_DIRTY_CONST(reg))
		_flushConstReg(reg);
	if (clear)
		GPR_DEL_CONST(reg);

	// Per-register flush honoring reg/clear, mirroring x86 _flushEEreg.
	// clear=false → writeback but keep the allocation; clear=true → also free.
	// (The previous arm64 impl flushed ALL registers and ignored reg/clear —
	// a behavior-equivalent superset given the lone caller, but a lying API.)
	_deleteGPRtoNEONreg(reg, clear ? DELETE_REG_FLUSH_AND_FREE : DELETE_REG_FLUSH);
	_deleteGPRtoArm64GPR(reg, clear ? DELETE_REG_FLUSH_AND_FREE : DELETE_REG_FLUSH);
}

void _eeMoveGPRtoR(const a64::Register& to, int fromgpr, bool allow_preload)
{
	if (fromgpr == 0)
	{
		// r0 is always zero
		if (to.Is64Bits())
			armAsm->Mov(to, a64::xzr);
		else
			armAsm->Mov(to, a64::wzr);
		return;
	}

	if (GPR_IS_CONST1(fromgpr))
	{
		// Value known at compile time — emit immediate load
		if (to.Is64Bits())
			armAsm->Mov(to, g_cpuConstRegs[fromgpr].SD[0]);
		else
			armAsm->Mov(to, g_cpuConstRegs[fromgpr].UL[0]);
		return;
	}

	// Check if the register is currently allocated in an ARM64 GPR with
	// MODE_READ — meaning the host register holds the current guest value.
	// MODE_WRITE-only means it's a destination allocation; the current value
	// was never loaded, so the host register contains stale data.
	for (int i = 0; i < NUM_ARM_GPR_REGS; i++)
	{
		if (arm64gprs[i].inuse && arm64gprs[i].type == ARM64TYPE_GPR &&
			arm64gprs[i].reg == fromgpr && (arm64gprs[i].mode & MODE_READ))
		{
			if (to.Is64Bits())
				armAsm->Mov(to, armXRegister(i));
			else
				armAsm->Mov(to, armWRegister(i));
			return;
		}
	}

	// Check if allocated in a NEON register. A MODE_WRITE-only slot is also
	// authoritative — the MMI op that allocated it has written the live value
	// to qreg even though the slot was never MODE_READ-loaded. Reading from
	// memory in that case would return the pre-MMI stale value. eeRecompileCodeXMM
	// passes MODE_WRITE alone (no MODE_READ unless XMMINFO_READD is set) for Rd,
	// so every MMI destination lands here.
	for (int i = 0; i < NUM_ARM_NEON_REGS; i++)
	{
		if (arm64neon[i].inuse && arm64neon[i].type == NEONTYPE_GPRREG &&
			arm64neon[i].reg == fromgpr && (arm64neon[i].mode & (MODE_READ | MODE_WRITE)))
		{
			if (to.Is64Bits())
				armAsm->Fmov(to, armDRegister(i));     // FMOV Xd, Dn
			else
				armAsm->Fmov(to, armSRegister(i));      // FMOV Wd, Sn (lower 32 bits)
			return;
		}
	}

	// Not allocated anywhere — load from cpuRegs memory
	armLoadEERegPtr(to, &cpuRegs.GPR.r[fromgpr].UD[0]);
}

// Operand-substitution variant of _eeMoveGPRtoR (EE-SRA 2 WS-C): returns a
// register that CURRENTLY holds the guest value — the pin, or an allocator
// slot already in MODE_READ — emitting nothing at all in those cases; only
// the fallback (const / NEON-resident / memory) materializes into `scratch`.
// Contract:
//   - dirty-safe by construction: a resident allocator/NEON slot IS the newest
//     value (a dirty slot is exactly what we want to read), and pin / GPR-slot /
//     NEON residency are mutually exclusive (invariants I1/I2), so the
//     pin>slot>fallback order never returns a stale home. (The GE-M2 write
//     helpers below mark their dest slots MODE_READ after depositing, which is
//     what keeps a within-block writer→reader chain coherent here.)
//   - consume the returned register in the immediately following
//     instruction(s), before anything can mutate pins or allocator slots.
//   - the returned register may be `scratch` or may not be — never write it.
//   - $zero materializes 0 into `scratch` rather than returning xzr: reg 31
//     in an Rn operand position encodes SP for arithmetic ops (Cmp!), and
//     callers shouldn't have to care.
vixl::aarch64::Register _eeGetGPRSourceReg(const a64::Register& scratch, int fromgpr)
{
	if (fromgpr != 0 && !GPR_IS_CONST1(fromgpr))
	{
		// A live 128-bit NEON home (an in-flight MMI / LQ result) is authoritative
		// over BOTH the pin mirror and any GPR slot: an MMI write updates only the
		// quad, and the pin + cpuRegs memory stay stale until a seam runs
		// armStoreEEGPRQuad to refresh them. Take the no-emit pin/slot fast path
		// only when no quad is live; otherwise fall through to _eeMoveGPRtoR, which
		// reads lane 0 straight out of the quad. This is the coherence the RC0
		// residency flip depends on — pre-flip the templates flushed the source
		// (refreshing the pin) so the fast path was always current; post-flip a
		// producer's quad can still be live when a consumer reads the reg here.
		if (!_hasNEONreg(NEONTYPE_GPRREG, fromgpr))
		{
			if (const a64::Register* pin = armEEPinForGPR(fromgpr))
				return scratch.Is64Bits() ? *pin : pin->W();

			for (int i = 0; i < NUM_ARM_GPR_REGS; i++)
			{
				if (arm64gprs[i].inuse && arm64gprs[i].type == ARM64TYPE_GPR &&
					arm64gprs[i].reg == fromgpr && (arm64gprs[i].mode & MODE_READ))
				{
					return scratch.Is64Bits() ? armXRegister(i) : armWRegister(i);
				}
			}
		}
	}

	_eeMoveGPRtoR(scratch, fromgpr);
	return scratch;
}

// WRITE-side operand substitution (GE-M2 central write API). Resolve a guest
// GPR's 64-bit write home so that a hand-written op deposits its result into a
// pinned mirror or an allocator-resident host register when one exists, instead
// of always storing to cpuRegs memory — the dest counterpart of
// _eeGetGPRSourceReg. Mirrors PCSX2's x86 allocator-template dest handling
// (pcsx2/x86/ix86-32/iR5900Templates.cpp + _allocX86reg, pcsx2/x86/iCore.cpp).
//
// Returns the X-sized write home (like armEEDestForGPR — the caller writes .W()
// and sign-/zero-extends into it as the op requires). Before resolving, a scalar
// write invalidates any live 128-bit dual-residence copy (writeback first so the
// slot's UD[1] upper half survives in memory — the _deleteEEreg UD[1] rationale)
// and clears the compile-time-const flag.
//
// alloc_if_used == false (the default, used by the Phase-1 coherence sweep) never
// creates a new slot: it resolves to a pin, an already-resident slot, or the
// caller's scratch — bit-for-bit today's pin/memory behavior when nothing is
// resident. alloc_if_used == true lets the op claim a fresh MODE_WRITE slot for a
// still-live dest (the residency flip, Phases 3/4).
//
// Emit-ordering contract (identical to armEEDestForGPR): ONLY the final
// result-producing instruction may target the returned register, reading its
// guest sources in that same instruction; follow it with _eeStoreGPRDestReg
// before anything can observe the reg.
vixl::aarch64::Register _eeGetGPRDestReg(int gpr, const a64::Register& scratch, bool alloc_if_used)
{
	// Scalar write kills any 128-bit copy (writeback preserves UD[1]) and any
	// known-constant value for this reg.
	_deleteGPRtoNEONreg(gpr, DELETE_REG_FREE);
	GPR_DEL_CONST(gpr);

	if (const a64::Register* pin = armEEPinForGPR(gpr))
		return *pin;

	int r = _checkArm64GPR(ARM64TYPE_GPR, gpr, MODE_WRITE);
	if (r < 0 && alloc_if_used && EEINST_USEDTEST(gpr))
		r = _allocArm64GPR(ARM64TYPE_GPR, gpr, MODE_WRITE);
	if (r >= 0)
		return armXRegister(r);

	return scratch.X();
}

// Deposit `src` (the dest home itself, a source register, or xzr) into gpr's
// resolved home. An allocator-resident dest takes a DEFERRED store: mark the
// slot MODE_READ so _eeGetGPRSourceReg / branch / COP2 consumers pick the value
// up before the next seam writes it back, and Mov only when src isn't already
// the slot's host reg. A pinned or memory-backed dest takes the existing
// lazy-dirty / canonical helper (a src that IS the pin emits nothing).
void _eeStoreGPRDestReg(int gpr, const a64::Register& src)
{
	const int r = _checkArm64GPR(ARM64TYPE_GPR, gpr, MODE_READ | MODE_WRITE);
	if (r >= 0)
	{
		if (src.GetCode() != static_cast<unsigned>(r))
			armAsm->Mov(armXRegister(r), src.X());
		return;
	}
	armStoreEERegPtr(src, &cpuRegs.GPR.r[gpr].UD[0]);
}

#ifdef PCSX2_DEVBUILD
// GE-M2 coherence tripwire body (see armAssertRawGPRPtrCoherent's header
// declaration for the full rationale). Reject a raw guest-GPR memory access
// only when the reg's allocator/NEON copy is DIRTY (memory stale) and the reg
// is neither $zero nor pinned.
void armAssertRawGPRPtrCoherent(const void* field)
{
	const uptr base = reinterpret_cast<uptr>(&cpuRegs.GPR.r[0]);
	const uptr f = reinterpret_cast<uptr>(field);
	if (f < base || f >= base + sizeof(cpuRegs.GPR.r))
		return; // not a guest-GPR pointer

	const uptr rel = f - base;
	if ((rel % sizeof(cpuRegs.GPR.r[0])) >= 8)
		return; // upper 64 bits are never scalar-resident

	const int n = static_cast<int>(rel / sizeof(cpuRegs.GPR.r[0]));
	if (n == 0 || armEEPinForGPR(n) != nullptr)
		return; // $zero and pinned regs: the raw path is authoritative

	pxAssertMsg(!_hasArm64GPR(ARM64TYPE_GPR, n, MODE_WRITE) &&
					!_hasNEONreg(NEONTYPE_GPRREG, n, MODE_WRITE),
		"GE-M2 I3: raw guest-GPR memory access while its allocator/NEON copy is dirty");
}
#endif

// =====================================================================================================
//  Branch handling
// =====================================================================================================

// Call pairs on the host stack. A guest call (JAL, JALR with rd $ra, a taken
// BxxAL, SYSCALL) pushes the 16-byte pair {guest return pc, host landing} on
// the stack of the thread running recompiled code, then transfers with BL, so
// the core's return predictor gets the matching entry. The landing is the
// instruction after that BL: a linked B to the return pc's block. A guest
// JR $ra (and ERET) pops the top pair and, when its key equals the target,
// returns to the landing with RET.
//
// The stack between eeHostStackBase and sp holds nothing but these pairs;
// C code and signal frames live below sp as always. At the base sits a
// sentinel pair, key 1, which no word-aligned target equals.
//
// Taking a pair whose key equals the target is correct whoever pushed it and
// whatever has happened since: its landing is a B linked to exactly that pc,
// and Remove() keeps a removed block's entry and its incoming links
// resolving through the dispatcher, from the pc the return already stored.
// So tail calls, interrupts, guest thread switches and code clears need
// nothing of their own. A miss goes to ReturnMiss, which looks up to eight
// pairs further down for the target and cuts the stack back to it (a kernel
// handler that ERETs past its own frames does this), and otherwise leaves
// through the dispatcher, a JR $ra dropping the top pair and an ERET nothing.
// Pairs nobody returns through are cleared that way, by a later cut-back, or
// by the depth bound.
//
// What does need care:
//  - A JR $ra pops before its event check, so an event taken there runs with
//    the pair already gone. On an empty stack that pop takes the sentinel and
//    leaves sp 16 bytes above the base. The event stub therefore checks sp
//    before it calls C and puts it back on the base when it is above it, or
//    more than kHostStackDepthBound (16 KB) below it.
//  - That bound is enforced only where an event test fires. Between two, guest
//    code can push one pair per call block, and every call block charges at
//    least one cycle, so the most it can add is the event horizon in cycles
//    (eeWaitCycles, 3,072) times 16 bytes: 48 KB. The pairs therefore never
//    take more than 64 KB of the thread's stack, and C code called under the
//    blocks runs at most that much deeper.
//  - A branch-and-link whose target is its own return address (`bgezal $zero`
//    to the next instruction but one, to read the pc) never returns through
//    JR $ra, so it pushes no pair.
//  - Resetting the code region frees every landing. recResetRaw run in place
//    under recompiled code (recEventTest, recRecompile) does not return into
//    it: it re-enters through ReenterRecompiledCode, which starts again from
//    an empty stack. Every other way out (exit, savestate load, stop) is a
//    longjmp, and the next entry writes a fresh sentinel.
//
// (Under GoemonTlbHack no site pushes or pops: SetBranchReg compares
// V2P-translated targets there, which never equal the virtual return pcs.
// Gamefix changes reset the recompiler, so the emit-time choice is sound.)

// Push {return_pc, landing}. Emitted after the tail flush and before the
// event check, so the pair is on the stack on every path that reaches the
// callee. When $ra's pin already holds return_pc (the link is a known
// constant the flush has materialised there) it is the key; otherwise the
// key is built in x8. Clobbers x8 and x17.
static void emitCallPairPush(u32 return_pc, a64::Label* landing, bool key_in_ra_pin)
{
	const a64::Register key = key_in_ra_pin ? REEPIN_RA : RXSCRATCH;
	if (!key_in_ra_pin)
		armAsm->Mov(RXSCRATCH, return_pc);
	armAsm->Adr(RSCRATCHADDR, landing);
	armAsm->Stp(key, RSCRATCHADDR, a64::MemOperand(a64::sp, -16, a64::PreIndex));
}

// A block ended by an interpreter call that takes part in the pair stack: a
// SYSCALL pushes its pair before the call, an ERET pops one in the block's
// tail. Set by recSYSCALL/recERET, read and cleared by the g_branch == 2 tail.
enum class EeBlockEndPair : u8
{
	None,
	Syscall,
	Eret,
};
static EeBlockEndPair s_blockEndPair = EeBlockEndPair::None;
static u32 s_syscallReturnPc = 0;
static std::unique_ptr<a64::Label> s_syscallLanding;

// Neither is ever reached in a delay slot: a branch-class op there (SYSCALL
// and ERET included) runs through the interpreter (recompileNextInstruction).
void recSyscallPushPair(u32 return_pc)
{
	if (s_stepping || EmuConfig.Gamefixes.GoemonTlbHack)
		return;
	s_blockEndPair = EeBlockEndPair::Syscall;
	s_syscallReturnPc = return_pc;
	s_syscallLanding = std::make_unique<a64::Label>();
	emitCallPairPush(return_pc, s_syscallLanding.get(), false);
}

void recEretPopPair()
{
	if (s_stepping || EmuConfig.Gamefixes.GoemonTlbHack)
		return;
	s_blockEndPair = EeBlockEndPair::Eret;
}

// The g_branch == 2 tail, in two halves around its event check. cpuRegs.pc
// is the target the interpreter left. Both kinds settle the stack before the
// check, so an event taken there leaves it balanced, and compare again after
// it (the check only sets flags and branches, so w0 and x8 survive it).
//
// SYSCALL: the interpreter either raised the exception (pc is a vector; the
// kernel's ERET takes the pair) or finished the call itself (pc is the return
// pc: the pair is popped here and the block goes straight to its landing).
//
// ERET: the top pair is popped only when its key is the target. An ERET that
// finds another pair is a return from an interrupt or a thread switch, and
// ReturnMissEret looks further down without having taken anything.
static void emitBlockEndPairBeforeEventCheck()
{
	if (s_blockEndPair == EeBlockEndPair::Syscall)
	{
		a64::Label raised;
		armAsm->Ldr(a64::w0, armCpuRegMem(&cpuRegs.pc));
		armAsm->Mov(RWSCRATCH, s_syscallReturnPc);
		armAsm->Cmp(a64::w0, RWSCRATCH);
		armAsm->B(&raised, a64::ne);
		armAsm->Add(a64::sp, a64::sp, 16);
		armAsm->Bind(&raised);
	}
	else if (s_blockEndPair == EeBlockEndPair::Eret)
	{
		a64::Label other;
		armAsm->Ldr(a64::w0, armCpuRegMem(&cpuRegs.pc));
		armAsm->Ldp(RXSCRATCH, RSCRATCHADDR, a64::MemOperand(a64::sp));
		armAsm->Cmp(RWSCRATCH, a64::w0);
		armAsm->B(&other, a64::ne);
		armAsm->Add(a64::sp, a64::sp, 16);
		armAsm->Bind(&other);
	}
}

static void emitBlockEndPairAfterEventCheck()
{
	const EeBlockEndPair kind = s_blockEndPair;
	s_blockEndPair = EeBlockEndPair::None;
	if (kind == EeBlockEndPair::Syscall)
	{
		armAsm->Cmp(a64::w0, RWSCRATCH);
		armAsm->B(s_syscallLanding.get(), a64::eq);
		armEmitCall(DispatcherReg);
		armAsm->Bind(s_syscallLanding.get());
		{
			a64::SingleEmissionCheckScope guard(armAsm);
			u8* patch_site = armGetCurrentCodePointer();
			armAsm->b(int64_t{0}); // placeholder; recBlocks.Link will overwrite
			recBlocks.Link(HWADDR(s_syscallReturnPc), patch_site);
		}
		s_syscallLanding.reset();
	}
	else if (kind == EeBlockEndPair::Eret)
	{
		a64::Label miss;
		armAsm->Cmp(RWSCRATCH, a64::w0);
		armAsm->B(&miss, a64::ne);
		armAsm->Ret(RSCRATCHADDR);
		armAsm->Bind(&miss);
		armEmitJmp(ReturnMissEret);
	}
	else
	{
		armEmitJmp(DispatcherReg);
	}
}

// Whether $ra's pin will hold `return_pc` once the tail flush has run: the
// link was recorded as a constant and nothing in the delay slot replaced it.
static bool callPairKeyInRaPin(u32 return_pc)
{
	return GPR_IS_CONST1(31) && g_cpuConstRegs[31].UD[0] == static_cast<u64>(return_pc);
}

// Reach a veneer keeps in hand for the block emitted after it: B.cond's ±1MB
// less twice the 64KB of overhang armSetAsmPtr grants a compile.
static constexpr s64 kCondVeneerReach = (1 << 20) - 2 * _64kb;

static bool condBranchReaches(const void* target)
{
	const s64 d = static_cast<s64>(reinterpret_cast<intptr_t>(target) -
								   reinterpret_cast<intptr_t>(armGetCurrentCodePointer()));
	return a64::Instruction::IsValidImmPCOffset(a64::CondBranchType, d >> 2);
}

static s64 condBranchOffset(const void* target)
{
	return static_cast<s64>(reinterpret_cast<intptr_t>(target) -
							reinterpret_cast<intptr_t>(armGetCurrentCodePointer())) >> 2;
}

// A dispatcher exit taken on a condition, hopping through `veneer` when the
// dispatcher is out of imm19 reach and it is not.
static void emitDispatcherCondBranch(a64::Condition cond, const void* target, const u8* veneer)
{
	if ((s_condVeneerForced || !condBranchReaches(target)) && veneer && condBranchReaches(veneer))
	{
		target = veneer;
		COUNT_VENEER_HOP();
	}
	if (condBranchReaches(target))
	{
		a64::SingleEmissionCheckScope guard(armAsm);
		armAsm->b(condBranchOffset(target), cond);
		return;
	}
	armEmitCondBranch(cond, target);
}

// The CBZ form. armEmitCbnz tests the other way, so its fallback is the shape
// this replaces rather than one to call.
static void emitDispatcherCbz(const a64::Register& reg, const void* target, const u8* veneer)
{
	if ((s_condVeneerForced || !condBranchReaches(target)) && veneer && condBranchReaches(veneer))
	{
		target = veneer;
		COUNT_VENEER_HOP();
	}
	if (condBranchReaches(target))
	{
		a64::SingleEmissionCheckScope guard(armAsm);
		armAsm->cbz(reg, condBranchOffset(target));
		return;
	}
	a64::Label taken;
	armAsm->Cbnz(reg, &taken);
	armEmitJmp(target);
	armAsm->Bind(&taken);
}

// Emitted in front of a block, where nothing can fall into it: the entry
// pointer the block manager links against is taken after this returns.
static void emitCondVeneers()
{
	const u8* here = armGetCurrentCodePointer();
	if (!s_condVeneerForced && s_condVeneerEvent && (here - s_condVeneerEvent) < kCondVeneerReach)
		return;

	s_condVeneerEvent = here;
	armEmitJmp(DispatcherEvent);
	s_condVeneerReg = armGetCurrentCodePointer();
	armEmitJmp(DispatcherReg);

	// armStartBlock aligned the entry to 16 bytes and the veneers displace it;
	// pad the alignment back rather than leave block entries straddling.
	while ((reinterpret_cast<uintptr_t>(armGetCurrentCodePointer()) & 15) != 0)
	{
		a64::SingleEmissionCheckScope guard(armAsm);
		armAsm->nop();
	}
}

#ifdef ENABLE_PINE_DEBUGGER
static u32 s_loadRegister;
static u32 s_discardedLoad;

static bool observesAccess(u32 word)
{
	if (PineRetire::Observes(word))
		return true;
	if (!s_changeWatch)
		return false;
	const auto flags = R5900::GetInstruction(word).flags;
	return (flags & IS_MEMORY) &&
		CBreakPoints::HasPineChanges(BREAKPOINT_EE, 0, 0, (flags & IS_STORE) ? MEMCHECK_WRITE : MEMCHECK_READ);
}

static void prepareWord(u32 instruction_pc, u32 word, u32 slot, u32 prior)
{
	const u32 base = (word >> 21) & 31;
	const u32 va = cpuRegs.GPR.r[base].UL[0] + static_cast<s16>(word);
	cpuRegs.pc = instruction_pc + 4;
	s_loadRegister = (word >> 16) & 31;
	if (CBreakPoints::HasPineChanges(BREAKPOINT_EE))
		PinePoint::PrepareEE(instruction_pc, word, va);
	PineRetire::Prepare(instruction_pc, word, va, slot != 0, prior);
}

static void finishRetirement(u32 transfer_pc, u32 transfer_word)
{
	if (PineCode::Active())
		PineCode::Internal::Finish();
	const u32 value = s_loadRegister ? cpuRegs.GPR.r[s_loadRegister].UL[0] : s_discardedLoad;
	if (PineRetire::Commit(cpuRegs.pc, value) || CBreakPoints::CommitPineChanges(BREAKPOINT_EE) ||
		(PineStep::Active(BREAKPOINT_EE) && PineStep::Finish()))
	{
		VMManager::SetPaused(true);
		recExitExecution();
	}
	if (transfer_word)
		PineRetire::Transfer(transfer_pc, transfer_word);
}

static void issueCode(u32 instruction_pc, u32 word, u32 site, u32 translation)
{
	if (!PineCode::Internal::Issue(instruction_pc, word, site & 1, translation, site & ~1u))
	{
		cpuRegs.pc = instruction_pc;
		VMManager::SetPaused(true);
		recExitExecution();
	}
}

static void emitCodeIssue(u32 instruction_pc, u32 word, bool slot)
{
	const u32 address = PineCode::Internal::Match(instruction_pc);
	if (address == UINT32_MAX)
		return;

	// Bind the backing and literal to this translation. The low bit of the
	// aligned address carries the slot flag in the third argument.
	iFlushCall(FLUSH_EVERYTHING | FLUSH_CONST_KEEP);
	armFlushEEGPRPins();
	armFlushCycleDelta();
	armAsm->Mov(RWARG1, instruction_pc);
	armAsm->Mov(RWARG2, word);
	armAsm->Mov(RWARG3, address | static_cast<u32>(slot));
	armAsm->Mov(RWARG4, PineCode::Internal::NewTranslation());
	armEmitCall(reinterpret_cast<const void*>(&issueCode));
	armReloadEEClobberedPins();
	s_retireAtExit = true;
}

static void emitWordPreparation(u32 instruction_pc, u32 word, bool slot)
{
	// Leave the actual load or store to its normal emitter, including
	// fastmem and the backpatch path. A link written before a slot is live.
	iFlushCall(FLUSH_EVERYTHING | FLUSH_CONST_KEEP);
	armFlushEEGPRPins();
	armFlushCycleDelta();
	armAsm->Mov(RWARG1, instruction_pc);
	armAsm->Mov(RWARG2, word);
	armAsm->Mov(RWARG3, slot ? 1 : 0);
	armAsm->Mov(RWARG4, s_priorAddiu);
	armEmitCall(reinterpret_cast<const void*>(&prepareWord));
	armReloadEEClobberedPins();
	s_retireAtExit = true;
}

static void emitRetirementCheck()
{
	if (s_retireAtExit)
	{
		// The tail has written the successor, flushed allocations and
		// charged the instruction. Commit before dispatching any event.
		armFlushCycleDelta();
		armFlushEEGPRPins();
		armAsm->Mov(RWARG1, s_transferPc);
		armAsm->Mov(RWARG2, s_transferWord);
		armEmitCall(reinterpret_cast<const void*>(&finishRetirement));
		armReloadEEClobberedPins();
		armAsm->Cmp(RECCYCLE, 0);
	}
}
#endif

// Block-tail cycle update + event check under the delta representation:
// fold the pending block cycles into RECCYCLE with a flag-setting add, then
// branch to DispatcherEvent when the delta is non-negative (an event is
// due). Replaces the old per-exit `ldr nextEventCycle; cmp; b.ge` — no
// memory access on the hot linked path. The adds can't overflow s64: the
// delta stays within the event-scheduling horizon (≤ a frame) and block
// cycles are 16-bit scaled.
static void emitCycleUpdateAndEventCheck()
{
	const u32 cycles = scaleblockcycles_clear(EeChargeForm::AddImm12);
	if (cycles != 0)
		armAsm->Adds(RECCYCLE, RECCYCLE, cycles);
	else
		armAsm->Cmp(RECCYCLE, 0);
	recEeNoteChargeSite(EeChargeSite::BlockTail);
#ifdef ENABLE_PINE_DEBUGGER
	emitRetirementCheck();
#endif
	emitDispatcherCondBranch(a64::ge, DispatcherEvent, s_condVeneerEvent);
}

#ifdef ENABLE_PINE_DEBUGGER
[[noreturn]] static void suspendEeSlot(u32 successor)
{
	PineStep::Suspend(BREAKPOINT_EE, successor);
	VMManager::SetPaused(true);
	recExitExecution();
}

static void emitSlotSuspension(bool indirect, u32 successor)
{
	s_suspendArm = false;
	const Cop2VfCacheScope vfCacheScope;
	g_branch = 1;
	// Keep MODE_WRITE on an indirect jump's PCWRITEBACK allocation.
	// The flush writes the pre-link target even if JALR aliased its source.
	iFlushCall(FLUSH_EVERYTHING);
	armFlushEEGPRPins();
	armFlushCycleDelta();
	if (indirect)
		armLoadEERegPtr(RWARG1, &cpuRegs.pcWriteback);
	else
		armAsm->Mov(RWARG1, successor);
	armEmitCall(reinterpret_cast<const void*>(&suspendEeSlot));
}
#endif

void SetBranchReg(EEBranchRegMode mode, u32 call_return_pc, int wbreg, u32 jump_pc, u32 jump_rs)
{
#ifdef ENABLE_PINE_DEBUGGER
	if (s_suspendArm)
		return emitSlotSuspension(true, 0);
#endif
	recEeIssueChargeExit(0);
	const Cop2VfCacheScope vfCacheScope; // fork tail: preserve compile-time cache state
	g_branch = 1;

	// A retirement callback would clobber a popped return pair. During
	// capture use the ordinary dispatcher for both halves of a call.
	if (s_observing)
		mode = EEBranchRegMode::Jump;

	// Where the target is. recJR/recJALR park it in an ARM64TYPE_PCWRITEBACK
	// slot, whose allocator home is cpuRegs.pcWriteback — so a delay slot that
	// took the register back has already spilled the value there, and one that
	// left it alone means the register is still the newest copy. Dropping
	// MODE_WRITE tells the flush below to release the slot without emitting
	// that spill.
	const bool parked = wbreg >= 0 && arm64gprs[wbreg].inuse &&
		arm64gprs[wbreg].type == ARM64TYPE_PCWRITEBACK;
	if (parked)
		arm64gprs[wbreg].mode &= ~MODE_WRITE;

	const bool key_in_ra_pin = mode == EEBranchRegMode::Call && callPairKeyInRaPin(call_return_pc);

	// Flush all GPR/NEON/constant allocations FIRST, while host registers
	// still hold correct guest values. iFlushCall writes back delay slot
	// results (like addiu sp) before the branch target is loaded into w0.
	iFlushCall(FLUSH_EVERYTHING);

	// The tail reads the target wherever it already is — the parked register or
	// w0 — rather than funnelling it through w0 first. Nothing below writes an
	// allocatable register before it's read: the pair and event-check code use
	// x8 and x17, both carved out of the allocator pool.
	if (parked)
	{
		// iFlushCall allocates no registers, so the released slot still holds
		// the target.
		pxAssert(!arm64gprs[wbreg].inuse);
	}
	else
	{
		armLoadEERegPtr(a64::w0, &cpuRegs.pcWriteback);
	}
	const a64::Register target_w = parked ? armWRegister(wbreg) : a64::w0;

	// GoemonTlbHack: recJR/recJALR store the raw virtual register target; the
	// JIT dispatches in physical space, so translate it before use. Mirrors
	// recJ/recJAL (compile-time vtlb_V2P via SetBranchImm) and x86
	// recJR/recJALR (vtlb_DynV2P). The V2P lives in SetBranchReg, whose only
	// EE callers are recJR/recJALR, so no other target gets double-translated.
	// The iFlushCall(FLUSH_EVERYTHING) above has already spilled guest state;
	// vtlb_V2P preserves callee-saved x25 (RECCYCLE) per AAPCS64, so the
	// C-call needs no extra save. w0 (== RWARG1) already holds the virtual
	// target and receives the translated paddr. (Call/Return modes are
	// emit-gated off under this hack — see the call-pair notes.)
	if (EmuConfig.Gamefixes.GoemonTlbHack)
	{
		pxAssert(mode == EEBranchRegMode::Jump);
		armFlushEEClobberedPins(); // lazy-dirty seam: pairs with the reload below
		armAsm->Mov(a64::w0, target_w); // RWARG1: the virtual target in, the paddr out
		armEmitCall((void*)vtlb_V2P);
		// vtlb_V2P writes no guest GPRs but clobbers the caller-saved pins;
		// the DispatcherReg jump below can cache-hit straight into a block.
		armReloadEEClobberedPins();
	}
	const a64::Register& branch_w = EmuConfig.Gamefixes.GoemonTlbHack ? a64::w0 : target_w;

	// Store to cpuRegs.pc
	armAsm->Str(branch_w, armCpuRegMem(&cpuRegs.pc));

	// Alignment check
	a64::Label unaligned;
	armAsm->Tst(branch_w, 3);
	armAsm->B(&unaligned, a64::ne);

	if (mode == EEBranchRegMode::Return)
	{
		// Guest JR $ra: pop the top pair before the event check, so an event
		// taken here (which still reaches the target, through the dispatcher)
		// leaves the stack balanced. On an empty stack this pops the sentinel
		// and the event stub puts sp back. The pair survives the event check,
		// which only sets flags and branches.
		armAsm->Ldp(RXSCRATCH, RSCRATCHADDR, a64::MemOperand(a64::sp, 16, a64::PostIndex));

		emitCycleUpdateAndEventCheck();

		// Hit: RET to the landing, which the core predicts from the pushing
		// BL. Keys are compared in 32 bits: a key taken from $ra's pin may be
		// sign-extended.
		a64::Label miss;
		armAsm->Cmp(RWSCRATCH, branch_w);
		armAsm->B(&miss, a64::ne);
		armAsm->Ret(RSCRATCHADDR);

		armAsm->Bind(&miss);
		armEmitJmp(ReturnMissJr);
	}
	else if (mode == EEBranchRegMode::Call)
	{
		// Guest JALR with rd $ra: push the pair (before the event check — the
		// callee is reached either way and its return must find it), then
		// transfer with a BL through the shared dispatcher. The BL gives the
		// core's return predictor the entry the callee's RET will consume.
		a64::Label landing;
		emitCallPairPush(call_return_pc, &landing, key_in_ra_pin);

		emitCycleUpdateAndEventCheck();

		armEmitCall(DispatcherReg);

		armAsm->Bind(&landing);
		{
			a64::SingleEmissionCheckScope guard(armAsm);
			u8* patch_site = armGetCurrentCodePointer();
			armAsm->b(int64_t{0});
			recBlocks.Link(HWADDR(call_return_pc), patch_site);
		}
	}
	else
	{
		// Update the pinned cycle delta and check events (delta >= 0 →
		// DispatcherEvent converts RECCYCLE itself before calling recEventTest).
		emitCycleUpdateAndEventCheck();

		armEmitJmp(DispatcherReg);
	}

	// recError's arguments. The target it reports is the one stored to
	// cpuRegs.pc above.
	armAsm->Bind(&unaligned);
	armAsm->Mov(a64::w1, jump_pc);
	armAsm->Mov(a64::w2, jump_rs);
	armAsm->Mov(RWARG1, kRecErrorUnalignedJump);
	armEmitJmp(RecErrorExit);
}

// =====================================================================================================
//  SL-1: loop-carried residency for self-loop blocks
// =====================================================================================================
// A block whose terminal branch targets its own startpc (the scanner's
// backward-split rule guarantees loop heads are block starts) compiles with a
// register-resident back-edge: the loop-live guest GPRs are allocated once in
// a preheader (dirty-pessimized, loop-pinned), the loop-top label is bound
// after it, and the taken arm of the terminal branch — instead of the normal
// flush + event check + linked-B tail — emits a reconcile back to the loop-top
// allocator state, the cycle/event check (side-exiting to a cold spill stub),
// and a direct B to the loop-top. Dirty values ride host registers across
// iterations; memory becomes current only on the exit arm, the event side
// exit, or across any mid-body C seam (iFlushCall frees caller-saved entries
// coherently, so seams stay correct — they just localize the win away).
//
// The runtime contract at the back-edge → loop-top jump: every snapshot (S0)
// mapping holds its guest value in its host reg; every other allocatable host
// reg is dead; memory is current for every guest reg NOT mapped by S0. The S0
// dirty bits are pessimized (preheader allocates MODE_READ|MODE_WRITE) so the
// body-emitted evictions always write back — a clean S0 bit over a runtime-
// dirty value would lose writes.
//
// External observers never see mid-loop stale memory: reaching any frame
// boundary, savestate, or C code requires leaving through the exit arm (full
// flush), the spill stub (spills S0), or a mid-body seam (iFlushCall).

static bool s_loopResident = false;
static bool s_loopBackedgeEmitted = false;
static u32 s_loopTopPc = 0;
static _arm64gprregs s_loopEntryState[NUM_ARM_GPR_REGS];
static std::unique_ptr<a64::Label> s_loopTopLabel;

#ifdef PCSX2_RECOMPILER_TESTS
static std::unordered_set<u32> s_loopResidentBlocks;
bool recEeBlockIsLoopResident(u32 pc_query)
{
	return s_loopResidentBlocks.find(HWADDR(pc_query)) != s_loopResidentBlocks.end();
}

// SL-03 introspection: the continuation sites a compiled block actually FORMED,
// keyed by block startpc.
//
// Recorded at EMISSION time, not scan time, and the distinction is the whole
// point: the scanner can record a site that the branch handler then declines —
// it does exactly that when the delay slot would itself end the block — and only
// the sites that survive into emission shape the code. A scan-time list reports
// both alike and so cannot tell a formed superblock from a refused one.
static std::unordered_map<u32, std::vector<u32>> s_blockContSites;
static std::vector<u32> s_curBlockContSites;

// How many continuation sites the compiled block at pc_query formed (0 = none,
// or no such block). Fills `out` with their guest BRANCH pcs, up to out_len.
u32 recEeBlockContinuationSites(u32 pc_query, u32* out, u32 out_len)
{
	const auto it = s_blockContSites.find(HWADDR(pc_query));
	if (it == s_blockContSites.end())
		return 0;
	const std::vector<u32>& v = it->second;
	if (out)
	{
		const u32 n = std::min<u32>(out_len, static_cast<u32>(v.size()));
		for (u32 i = 0; i < n; i++)
			out[i] = v[i];
	}
	return static_cast<u32>(v.size());
}
#endif

// Emit the state transform "compile-state S1 → loop-top state S0" at the
// back-edge. Phase A makes memory current for everything S0 doesn't carry: VF
// compile cache, body-created constants (materialized BEFORE phase B so its
// reloads see them), and every allocator entry that is not exactly an S0 pin
// sitting in its S0 slot (misplaced pin guests route through memory — no
// move-cycle handling needed). Phase B reloads S0 pins the body displaced.
static void _eeLoopReconcileBackedge()
{
	cop2FlagRunClose();
	cop2VfCacheFlush();
	_flushConstRegs(false);

	for (int i = 0; i < NUM_ARM_GPR_REGS; i++)
	{
		if (!arm64gprs[i].inuse)
			continue;
		const _arm64gprregs& want = s_loopEntryState[i];
		if (want.inuse && arm64gprs[i].type == want.type && arm64gprs[i].reg == want.reg)
			continue; // S0 pin riding through — stays resident and dirty
		_freeArm64GPR(i); // writeback-if-dirty + free
	}

	// S0 carries no NEON entries: write back dirty quads so memory is current.
	// The emitted loop-top code loads on demand; a residual clean value being
	// clobbered by a later alloc is harmless.
	_flushNEONregs();

	for (int i = 0; i < NUM_ARM_GPR_REGS; i++)
	{
		const _arm64gprregs& want = s_loopEntryState[i];
		if (!want.inuse)
			continue;
		if (arm64gprs[i].inuse && arm64gprs[i].type == want.type && arm64gprs[i].reg == want.reg)
			continue;
		pxAssert(!arm64gprs[i].inuse); // phase A vacated every mismatch
		armLoadEERegPtrRaw(armXRegister(i), &cpuRegs.GPR.r[want.reg].UD[0]);
	}
}

// Back-edge tail — replaces SetBranchImm on the resident self-loop taken arm.
static void SetBranchBackedge()
{
	const Cop2VfCacheScope vfCacheScope; // fork tail: preserve compile-time cache state
	g_branch = 1;

	_eeLoopReconcileBackedge();

	// Cycle update + event check, side-exiting to a local cold stub instead of
	// DispatcherEvent (the stub owes the spill + pc store first).
	a64::Label spill;
	const u32 cycles = scaleblockcycles_clear(EeChargeForm::AddImm12);
	if (cycles != 0)
		armAsm->Adds(RECCYCLE, RECCYCLE, cycles);
	else
		armAsm->Cmp(RECCYCLE, 0);
	recEeNoteChargeSite(EeChargeSite::LoopBackedge);
	armAsm->B(&spill, a64::ge);

	// The resident back-edge. Registered on the block so recClear can repoint
	// it to the spill stub (see Arm64BaseBlocks::Remove) — the entry redirect
	// alone can't catch an internal branch, and a cleared self-loop must not
	// keep executing stale code until the next event.
	u8* backedge_site;
	{
		a64::SingleEmissionCheckScope guard(armAsm);
		backedge_site = armGetCurrentCodePointer();
		armAsm->b(s_loopTopLabel.get());
	}

	// Cold spill stub: runtime state here is exactly S0 (the reconcile ran on
	// the fall-through into the event check). Write back the pinned set (S0
	// pessimizes every pin dirty), publish the loop-top pc, and hand off to
	// DispatcherEvent. Re-entry after the event comes through the block head,
	// whose preheader reloads the pins.
	armAsm->Bind(&spill);
	s_pCurBlockEx->backedge_site = reinterpret_cast<uptr>(backedge_site);
	s_pCurBlockEx->backedge_stub = reinterpret_cast<uptr>(armGetCurrentCodePointer());
	for (int i = 0; i < NUM_ARM_GPR_REGS; i++)
	{
		const _arm64gprregs& want = s_loopEntryState[i];
		if (want.inuse && (want.mode & MODE_WRITE))
			armStoreEERegPtrRaw(armXRegister(i), &cpuRegs.GPR.r[want.reg].UD[0]);
	}
	armAsm->Mov(RWSCRATCH, s_loopTopPc);
	armAsm->Str(RWSCRATCH, armCpuRegMem(&cpuRegs.pc));
	armEmitJmp(DispatcherEvent);

	s_loopBackedgeEmitted = true;
#ifdef PCSX2_RECOMPILER_TESTS
	s_loopResidentBlocks.insert(HWADDR(s_loopTopPc));
#endif
}

// A fast-forward is about to jump to DispatcherEvent: tell the event test that is the way it is reached (eeFastForwardKind). One
// byte store through a scratch address register, on a path that costs a whole event test anyway. Clobbers RWSCRATCH and RSCRATCHADDR;
// every caller has flushed.
static void emitNoteFastForward(u8 kind)
{
	armMoveAddressToReg(RSCRATCHADDR, &eeFastForwardKind);
	armAsm->Ldrb(RWSCRATCH, a64::MemOperand(RSCRATCHADDR));
	armAsm->Orr(RWSCRATCH, RWSCRATCH, kind);
	armAsm->Strb(RWSCRATCH, a64::MemOperand(RSCRATCHADDR));
}

void SetBranchImm(u32 imm)
{
#ifdef ENABLE_PINE_DEBUGGER
	if (s_suspendArm)
		return emitSlotSuspension(false, imm);
#endif
	recEeIssueChargeExit(imm);
	if (s_loopResident && !s_loopBackedgeEmitted && imm == s_loopTopPc)
	{
		SetBranchBackedge();
		return;
	}

	const Cop2VfCacheScope vfCacheScope; // fork tail: preserve compile-time cache state
	g_branch = 1;

	// Zero is an ordinary target here, not a sign that a caller forgot to
	// compute one. A call to an unresolved weak symbol links as `jal 0` behind
	// a null test that always skips it — PS2SDK's libc glue ships four such
	// sites, so any homebrew built against it carries the shape — and SL-03
	// continuation compiles that skipped path, so the emitter meets the zero
	// target even though nothing ever jumps to it. Should something jump there
	// anyway, address 0 resolves like any other: a block in RAM page 0, or the
	// unmapped-page handler. (x86's iR5900.cpp asserts here and would abort on
	// the same ELF.)
	armAsm->Mov(RWSCRATCH, imm);
	armAsm->Str(RWSCRATCH, armCpuRegMem(&cpuRegs.pc));

	iFlushCall(FLUSH_EVERYTHING);

	// WaitLoop speedhack: when the block scanner detected this block as a
	// pure-nop spin branching back to itself (s_nBlockFF), fast-forward the
	// delta to max(delta, 0) — i.e. cycle to max(cycle, nextEventCycle) —
	// and jump straight to DispatcherEvent. Saves the dozens of iterations
	// the loop would otherwise burn waiting for an event to fire. Matches
	// the x86 path in iR5900.cpp:iBranchTest under Speedhacks.WaitLoop.
	if (EmuConfig.Speedhacks.WaitLoop && s_nBlockFF && imm == s_branchTo)
	{
		const u32 cycles = scaleblockcycles_clear(EeChargeForm::AddImm12);
		if (cycles != 0)
			armAsm->Add(RECCYCLE, RECCYCLE, cycles);
		recEeNoteChargeSite(EeChargeSite::WaitLoopFastFwd);
		armAsm->Cmp(RECCYCLE, 0);
		armAsm->Csel(RECCYCLE, RECCYCLE, a64::xzr, a64::gt);
		emitNoteFastForward(IopThread::FastForward::WaitLoop); // the flags are dead: DispatcherEvent does not read them
		armEmitJmp(DispatcherEvent);
		return;
	}

	// Update the pinned cycle delta and check events.
	emitCycleUpdateAndEventCheck();

	// Block linking: emit a single B as the patch site. Initially routed
	// through JITCompile via recBlocks.Link(); once the target block is
	// compiled, recBlocks.New() rewrites this B's imm26 to branch to the
	// target's fnptr directly, bypassing the dispatcher.
	{
		a64::SingleEmissionCheckScope guard(armAsm);
		u8* patch_site = armGetCurrentCodePointer();
		armAsm->b(int64_t{0}); // placeholder; recBlocks.Link will overwrite
		recBlocks.Link(HWADDR(imm), patch_site);
	}
}

// recJAL tail (and a taken BxxAL's): SetBranchImm's shape plus a call pair
// push, a BL-form link to the callee (the return predictor's push), and a
// linked landing at the return PC. See the call-pair notes above
// emitCallPairPush.
void SetBranchImmCall(u32 imm, u32 return_pc)
{
	// A call to its own return address only reads the pc: no return will take
	// a pair, so leave none behind.
	if (s_observing || imm == return_pc)
	{
		SetBranchImm(imm);
		return;
	}
	recEeIssueChargeExit(imm);
	// A WaitLoop-FF-shaped block wants the fast-forward path, and a
	// self-spinning JAL never returns anyway — keep the plain tail.
	if (EmuConfig.Speedhacks.WaitLoop && s_nBlockFF && imm == s_branchTo)
	{
		SetBranchImm(imm);
		return;
	}

	const Cop2VfCacheScope vfCacheScope; // fork tail: preserve compile-time cache state
	g_branch = 1;
	// A zero target is legal and reachable here — see SetBranchImm. This is the
	// site the PS2SDK `jal 0` lands on.

	armAsm->Mov(RWSCRATCH, imm);
	armAsm->Str(RWSCRATCH, armCpuRegMem(&cpuRegs.pc));

	const bool key_in_ra_pin = callPairKeyInRaPin(return_pc);
	iFlushCall(FLUSH_EVERYTHING);

	// Push before the event check: an event detour still reaches the callee
	// (via DispatcherEvent → DispatcherReg), whose eventual return must find
	// this pair. Only the return predictor's pairing is lost on that path.
	a64::Label landing;
	emitCallPairPush(return_pc, &landing, key_in_ra_pin);

	emitCycleUpdateAndEventCheck();

	// BL-form link site: patched toward JITCompile now, re-patched to the
	// callee block when it compiles — always keeping the BL opcode so the
	// RAS entry gets pushed no matter where the site currently points.
	{
		a64::SingleEmissionCheckScope guard(armAsm);
		u8* patch_site = armGetCurrentCodePointer();
		armAsm->bl(int64_t{0}); // placeholder; recBlocks.Link will overwrite
		recBlocks.Link(HWADDR(imm), patch_site, /*call=*/true);
	}

	// The RET landing: a plain linked B to the return-PC block (the one
	// conscious deviation from FEX/MAMBO-X64 — they translate through the
	// call so the continuation falls through; our block formation ends at
	// the call, and one predicted direct B costs ~a cycle on the hit path).
	armAsm->Bind(&landing);
	{
		a64::SingleEmissionCheckScope guard(armAsm);
		u8* patch_site = armGetCurrentCodePointer();
		armAsm->b(int64_t{0}); // placeholder; recBlocks.Link will overwrite
		recBlocks.Link(HWADDR(return_pc), patch_site);
	}
}

// =====================================================================================================
//  Block state save/restore for delay slots
// =====================================================================================================

// The full per-fork compile state: everything a branch arm needs restored to
// re-emit from the fork point. Shared by the delay-slot fork
// (SaveBranchState/LoadBranchState) and the superblock side-exit snapshots.
struct BranchCompileState
{
	_arm64gprregs gprs[NUM_ARM_GPR_REGS];
	_arm64neonregs neon[NUM_ARM_NEON_REGS];
	GPR_reg64 constRegs[32];
	u32 hasConstReg, flushedConstReg;
	u32 blockCycles;
	EEINST* instInfo;
	Cop2VfCacheState vfCache;
	bool clampConstsValid; // SL-13: q25/q26 broadcast validity at the fork point
	R5900::Issue::State issue;
	bool issueExitCharged;

	void capture()
	{
		issue = s_eeIssue;
		issueExitCharged = s_eeIssueExitCharged;
		vfCache = cop2VfCacheGetState();
		clampConstsValid = cop2ClampConstsValid();
		blockCycles = s_nBlockCycles;
		memcpy(constRegs, g_cpuConstRegs, sizeof(g_cpuConstRegs));
		hasConstReg = g_cpuHasConstReg;
		flushedConstReg = g_cpuFlushedConstReg;
		instInfo = g_pCurInstInfo;
		memcpy(gprs, arm64gprs, sizeof(arm64gprs));
		memcpy(neon, arm64neon, sizeof(arm64neon));
	}

	void restore() const
	{
		s_eeIssue = issue;
		s_eeIssueExitCharged = issueExitCharged;
		cop2VfCacheSetState(vfCache);
		cop2ClampConstsSetValid(clampConstsValid);
		s_nBlockCycles = blockCycles;
		memcpy(g_cpuConstRegs, constRegs, sizeof(g_cpuConstRegs));
		g_cpuHasConstReg = hasConstReg;
		g_cpuFlushedConstReg = flushedConstReg;
		g_pCurInstInfo = instInfo;
		memcpy(arm64gprs, gprs, sizeof(arm64gprs));
		memcpy(arm64neon, neon, sizeof(arm64neon));
	}
};

static BranchCompileState s_savedBranchState;

void SaveBranchState()
{
	s_savedBranchState.capture();
}

void LoadBranchState()
{
	s_savedBranchState.restore();
}

// =====================================================================================================
//  SL-03: superblocks — conditional-fallthrough continuation
// =====================================================================================================
// The scanner records forward conditional branches (BEQ/BNE/BLEZ/BGTZ/BLTZ/
// BGEZ; non-likely, non-link) as continuation sites and keeps scanning at the
// fallthrough, so the not-taken path compiles as one straight line: no pc
// store, no event check, no linked-B, no next-head reload — register/const
// residency rides through the former boundary. The taken arm becomes a cold
// side exit outlined after the block tail; it snapshots the compile state at
// the branch, and its emission restores that snapshot, compiles the taken-path
// delay slot (unless TrySwapDelaySlot already hoisted it), and ends with the
// normal SetBranchImm tail. Analysis stays exactly as conservative as today's
// block ends: the liveness backward pass merges all-live at each site (the
// taken path leaves the block there), and the COP2 deferred-commit passes run
// per segment delimited at sites. Event-check coarsening equals today's
// straight-line blocks (one check per exit, range capped by the 4K page).

static constexpr int kMaxContSites = 8;
static constexpr u32 kMaxSuperblockInsns = 128;

static u32 s_contSitePcs[kMaxContSites]; // ascending (scan order)
static int s_numContSites = 0;

struct SuperblockSideExit
{
	std::unique_ptr<a64::Label> label;
	u32 branchTo;
	u32 dsPc;
	bool needDs;
	BranchCompileState state;
};
static SuperblockSideExit s_sideExits[kMaxContSites];
static int s_numSideExits = 0;

bool recSuperblockIsContSite(u32 branch_pc)
{
	for (int i = 0; i < s_numContSites; i++)
		if (s_contSitePcs[i] == branch_pc)
			return true;
	return false;
}

// Snapshot the compile state for the taken path and hand back the label the
// handler's inverted condition branches to. Call after _eeFlushAllDirty and
// (for a swapped slot) after the delay-slot emission; the compare itself is a
// pure post-flush read and may be emitted after the snapshot. pc points at the
// delay slot here.
a64::Label* recSuperblockAddSideExit(u32 branch_target, bool need_delay_slot)
{
	pxAssert(s_numSideExits < kMaxContSites);
	SuperblockSideExit& x = s_sideExits[s_numSideExits++];
	x.label = std::make_unique<a64::Label>();
	x.branchTo = branch_target;
	x.dsPc = pc;
	x.needDs = need_delay_slot;
	x.state.capture();
#ifdef PCSX2_RECOMPILER_TESTS
	s_curBlockContSites.push_back(pc - 4); // pc is the delay slot; the site is its branch
#endif
	return x.label.get();
}

// SL-10: the in-block footprint of a side exit is one island — a single far B
// (imm26, ±128MB reaches the cold arena) that the site's short-range
// conditional (Tbz ±32KB / B.cond ±1MB) can target. Bound after the tail,
// patched toward the outlined exit body once the cold session has emitted it.
static u8* s_sideExitIslands[kMaxContSites];

// A conditional call-out outlined like a side exit: B.cond to a one-word island
// after the tail, body in the cold arena at block end, B back to the site. The
// body is emitted after the block, so it must not touch allocator state.
struct ColdIsland
{
	std::unique_ptr<a64::Label> label;
	u8* island;
	u8* resume;
	u8* cold;
	std::function<void()> body;
};
static std::vector<ColdIsland> s_coldIslands;

#ifdef PCSX2_RECOMPILER_TESTS
static u32 s_coldIslandBodiesEmitted = 0;
u32 recTestColdIslandBodiesEmitted()
{
	return s_coldIslandBodiesEmitted;
}
#endif

void recEmitColdIslandBranch(a64::Condition cond, std::function<void()> body)
{
	ColdIsland x;
	x.label = std::make_unique<a64::Label>();
	x.body = std::move(body);
	armAsm->B(x.label.get(), cond);
	x.resume = armGetCurrentCodePointer();
	s_coldIslands.push_back(std::move(x));
}

// Emit the per-exit islands after the block tail (still inside the hot
// emission session — they are part of the block and count in x86size).
// The mainline pc/size/recRAMCopy bookkeeping ran before this — pc is dead.
static void recEmitSideExitIslands()
{
	for (int k = 0; k < s_numSideExits; k++)
	{
		SuperblockSideExit& x = s_sideExits[k];
		armAsm->Bind(x.label.get());
		a64::SingleEmissionCheckScope guard(armAsm);
		s_sideExitIslands[k] = armGetCurrentCodePointer();
		armAsm->b(int64_t{0}); // placeholder; patched to the cold exit body
	}
	for (ColdIsland& x : s_coldIslands)
	{
		armAsm->Bind(x.label.get());
		a64::SingleEmissionCheckScope guard(armAsm);
		x.island = armGetCurrentCodePointer();
		armAsm->b(int64_t{0}); // placeholder; patched to the cold body
	}
}

// SL-11: compact cold-exit tail — SetBranchImm's shape with the Str-pc /
// cycle-update / event-check factored into the shared SuperblockExitStub.
// Falls back to SetBranchImm for its special-case shapes (resident back-edge,
// WaitLoop FF), which never apply to a continuation side exit in practice.
static void recEmitSideExitTail(u32 imm)
{
	// The shared exit stub has no retirement callback for the taken slot.
	if (s_observing)
	{
		SetBranchImm(imm);
		return;
	}
	recEeIssueChargeExit(imm);
	if ((s_loopResident && !s_loopBackedgeEmitted && imm == s_loopTopPc) ||
		(EmuConfig.Speedhacks.WaitLoop && s_nBlockFF && imm == s_branchTo))
	{
		SetBranchImm(imm);
		return;
	}

	const Cop2VfCacheScope vfCacheScope; // fork tail: preserve compile-time cache state
	g_branch = 1;
	// A zero target is legal and reachable here — see SetBranchImm.

	iFlushCall(FLUSH_EVERYTHING);

	armAsm->Mov(RWSCRATCH, imm);
	armAsm->Mov(RWARG2, scaleblockcycles_clear(EeChargeForm::MovzImm16));
	recEeNoteChargeSite(EeChargeSite::SuperblockExit);
	armEmitCall(SuperblockExitStub);

	// RET lands here: the linked B (same patch protocol as SetBranchImm).
	a64::SingleEmissionCheckScope guard(armAsm);
	u8* patch_site = armGetCurrentCodePointer();
	armAsm->b(int64_t{0}); // placeholder; recBlocks.Link will overwrite
	recBlocks.Link(HWADDR(imm), patch_site);
}

// Island → cold-body patch: same single-word B rewrite + cache maintenance
// protocol as Arm64BaseBlocks link patching (compile-thread only here).
static void recPatchIslandB(u8* site, const u8* target)
{
	const intptr_t imm26 = (reinterpret_cast<intptr_t>(target) - reinterpret_cast<intptr_t>(site)) >> 2;
	pxAssertRel(imm26 >= -(1 << 25) && imm26 < (1 << 25), "Cold-exit island out of B imm26 range");
	// armPatchCodeWord opens its own W^X scope: the islands live in the hot
	// block, whose window armEndBlock() already closed by the time the cold
	// session patches them.
	armPatchCodeWord(site, 0x14000000u | (static_cast<u32>(imm26) & 0x03FFFFFFu));
	HostSys::FlushInstructionCache(site, 4);
}

// Emit every pending side exit body into the cold arena (a second emission
// session, after the hot block finalized) and patch the islands to reach
// them. Each body restores its branch-point snapshot, so the exit charges
// exactly the branch-point cycles and the flush writes back exactly what was
// live-dirty there.
static void recEmitColdSideExits()
{
	const int n = s_numSideExits;
	s_numSideExits = 0;
	if (n == 0 && s_coldIslands.empty())
		return;

	const u8* coldStart[kMaxContSites];

	armSetAsmPtr(s_coldPtr, s_coldPtrEnd - s_coldPtr + _64kb, &s_eeConstantPool);
	armStartBlock();
	for (int k = 0; k < n; k++)
	{
		SuperblockSideExit& x = s_sideExits[k];
		coldStart[k] = armGetCurrentCodePointer();
		x.state.restore();
		g_branch = 0;
		if (x.needDs)
		{
			pc = x.dsPc;
			recompileNextInstruction(true, false);
		}
		recEmitSideExitTail(x.branchTo);
		x.label.reset();
	}
	for (ColdIsland& x : s_coldIslands)
	{
		x.cold = armGetCurrentCodePointer();
		x.body();
		armEmitJmp(x.resume);
		x.label.reset();
#ifdef PCSX2_RECOMPILER_TESTS
		++s_coldIslandBodiesEmitted;
#endif
	}
	pxAssert(armGetCurrentCodePointer() < SysMemory::GetEERecEnd());
	s_coldPtr = armEndBlock();

	// Each island patch opens its own write scope (armPatchCodeWord); an
	// arena-wide Begin/EndCodeWrite here would RX-flip a concurrently open
	// MTVU emit window in Legacy mode on its way out.
	for (int k = 0; k < n; k++)
		recPatchIslandB(s_sideExitIslands[k], coldStart[k]);
	for (const ColdIsland& x : s_coldIslands)
		recPatchIslandB(x.island, x.cold);
	s_coldIslands.clear();

	g_branch = 1;
}

// Liveness barrier for the backward pass: `addr` is a continuation branch or
// its delay slot. The taken path leaves the block after the delay slot, so no
// dead-value assumption may cross either out-state.
static bool recSuperblockLivenessBarrier(u32 addr)
{
	for (int i = 0; i < s_numContSites; i++)
		if (addr == s_contSitePcs[i] || addr == s_contSitePcs[i] + 4)
			return true;
	return false;
}

// =====================================================================================================
//  Instruction recompilation
// =====================================================================================================

// AX-05 bracket gate (EE-SRA 2 WS-A): TRUE when a delay-slot instruction can
// observe cpuRegs.branch at runtime, i.e. can reach cpuException (which takes
// it as bd) or the bracket epilogue's exception divert. Fork-verified raiser
// inventory (2026-07-07):
//   - memory ops: the MMIO fallback _ext_memRead/Write (Memory.cpp) calls
//     cpuTlbMissR/W(addr, cpuRegs.branch) from BOTH the fastmem slow path and
//     softmem. The inline load/store paths poll nothing, so the vector divert
//     rides the bracket epilogue and these must keep the bracket.
//   - SYSCALL (IS_BRANCH|BRANCHTYPE_SYSCALL), BREAK, and the trap family
//     TGE..TNE / TGEI..TNEI — all recBranchCall/recCall interpreter fallbacks
//     whose bodies call cpuException(_, cpuRegs.branch). BREAK and the traps
//     carry flags==0 in the opcode table, so they are keyed on opcode fields.
//   - any instruction without native codegen (interpreter fallback via
//     recCall): kept conservatively — an interp body may raise.
// NON-raisers (bracket dropped — the 4-insn win on the common ALU/move/shift/
// lui fillers): integer overflow is never raised by the rec (plain Add/Sub,
// same as x86), FPU/COP2 have no bd path,
// INTC/DMAC/TIMR fire only at event tests (block boundary, branch==0 there),
// and AdEL (RaiseAddressError) is a stub. Pinned by ee_rec_traps_tests.cpp
// delay-slot raiser tests + AluDelaySlotBranchSemanticsSurviveWithoutBracket.
//
// Memory ops compiled on the fastmem path drop the bracket too. Under a
// recompiler neither vtlb_Miss nor _ext_memUnknown raises (they report and
// return), and nothing else a load or store can reach calls cpuException, so
// the bracket's store, reload, branch and clear never observe anything. The
// fastmem backpatch thunk also has no divert to offer: it is generated at
// fault time and cannot name the block's live guest values
// (ee_rec_tlb_divert_tests.cpp). Softmem compiles (fastmem off, or a PC that
// has faulted before) keep the bracket, because the staged TLB-miss divert in
// those tests rides its epilogue. Pinned by ee_rec_delay_slot_bracket_tests.cpp.
#ifdef PCSX2_RECOMPILER_TESTS

namespace EERecFallback
{
	u32 g_groups = 0;
	u32 g_cop2RegMask[kCop2MoveOpCount] = {~0u, ~0u, ~0u, ~0u};
	u64 g_cop2VuMask[kCop2VuIdCount / 64] = {~0ull, ~0ull, ~0ull, ~0ull};
	u64 g_fpuMask[kFpuIdCount / 64] = {~0ull, ~0ull};

	enum : int
	{
		kFpuCvtSW = 0x40, kFpuMfc1, kFpuCfc1, kFpuMtc1, kFpuCtc1, kFpuBc1,
		kFpuLwc1, kFpuSwc1,
	};

	int FpuOpId(u32 code)
	{
		const u32 primary = code >> 26;
		if (primary == 0x31)
			return kFpuLwc1;
		if (primary == 0x39)
			return kFpuSwc1;
		if (primary != 0x11)
			return -1;
		const u32 rs = (code >> 21) & 0x1F;
		if (rs == 0x10)
			return static_cast<int>(code & 0x3F);
		if (rs == 0x14)
			return ((code & 0x3F) == 0x20) ? kFpuCvtSW : -1;
		switch (rs)
		{
			case 0x00: return kFpuMfc1;
			case 0x02: return kFpuCfc1;
			case 0x04: return kFpuMtc1;
			case 0x06: return kFpuCtc1;
			case 0x08: return kFpuBc1;
			default:   return -1;
		}
	}

	const char* FpuOpName(int id)
	{
		switch (id)
		{
			case 0x00: return "add";    case 0x01: return "sub";
			case 0x02: return "mul";    case 0x03: return "div";
			case 0x04: return "sqrt";   case 0x05: return "abs";
			case 0x06: return "mov";    case 0x07: return "neg";
			case 0x16: return "rsqrt";  case 0x18: return "adda";
			case 0x19: return "suba";   case 0x1A: return "mula";
			case 0x1C: return "madd";   case 0x1D: return "msub";
			case 0x1E: return "madda";  case 0x1F: return "msuba";
			case 0x24: return "cvtw";   case 0x28: return "max";
			case 0x29: return "min";    case 0x30: return "cf";
			case 0x32: return "ceq";    case 0x34: return "clt";
			case 0x36: return "cle";
			case kFpuCvtSW: return "cvts"; case kFpuMfc1: return "mfc1";
			case kFpuCfc1:  return "cfc1"; case kFpuMtc1: return "mtc1";
			case kFpuCtc1:  return "ctc1"; case kFpuBc1:  return "bc1";
			case kFpuLwc1:  return "lwc1"; case kFpuSwc1: return "swc1";
			default: return nullptr;
		}
	}

	// Mnemonics parallel to recCOP2_BC2t / recCOP2SPECIAL1t / recCOP2SPECIAL2t
	// (iR5900Misc-arm64.cpp). nullptr marks a hole in the encoding.
	static const char* const kBc2Names[4] = {"vbc2f", "vbc2t", "vbc2fl", "vbc2tl"};

	static const char* const kSpec1Names[64] = {
		"vaddx",   "vaddy",    "vaddz",   "vaddw",   "vsubx",   "vsuby",   "vsubz",   "vsubw",
		"vmaddx",  "vmaddy",   "vmaddz",  "vmaddw",  "vmsubx",  "vmsuby",  "vmsubz",  "vmsubw",
		"vmaxx",   "vmaxy",    "vmaxz",   "vmaxw",   "vminix",  "vminiy",  "vminiz",  "vminiw",
		"vmulx",   "vmuly",    "vmulz",   "vmulw",   "vmulq",   "vmaxi",   "vmuli",   "vminii",
		"vaddq",   "vmaddq",   "vaddi",   "vmaddi",  "vsubq",   "vmsubq",  "vsubi",   "vmsubi",
		"vadd",    "vmadd",    "vmul",    "vmax",    "vsub",    "vmsub",   "vopmsub", "vmini",
		"viadd",   "visub",    "viaddi",  nullptr,   "viand",   "vior",    nullptr,   nullptr,
		"vcallms", "vcallmsr", nullptr,   nullptr,   nullptr,   nullptr,   nullptr,   nullptr,
	};

	static const char* const kSpec2Names[128] = {
		"vaddax",  "vadday",  "vaddaz",  "vaddaw",  "vsubax",  "vsubay",  "vsubaz",  "vsubaw",
		"vmaddax", "vmadday", "vmaddaz", "vmaddaw", "vmsubax", "vmsubay", "vmsubaz", "vmsubaw",
		"vitof0",  "vitof4",  "vitof12", "vitof15", "vftoi0",  "vftoi4",  "vftoi12", "vftoi15",
		"vmulax",  "vmulay",  "vmulaz",  "vmulaw",  "vmulaq",  "vabs",    "vmulai",  "vclip",
		"vaddaq",  "vmaddaq", "vaddai",  "vmaddai", "vsubaq",  "vmsubaq", "vsubai",  "vmsubai",
		"vadda",   "vmadda",  "vmula",   nullptr,   "vsuba",   "vmsuba",  "vopmula", "vnop",
		"vmove",   "vmr32",   nullptr,   nullptr,   "vlqi",    "vsqi",    "vlqd",    "vsqd",
		"vdiv",    "vsqrt",   "vrsqrt",  "vwaitq",  "vmtir",   "vmfir",   "vilwr",   "viswr",
		"vrnext",  "vrget",   "vrinit",  "vrxor",   nullptr,   nullptr,   nullptr,   nullptr,
		// 0x48-0x7F are holes.
	};

	int Cop2VuOpId(u32 code)
	{
		if ((code >> 26) != 0x12)
			return -1;
		const u32 rs = (code >> 21) & 0x1F;
		if (rs == 0x08) // BC2
			return static_cast<int>((code >> 16) & 0x1F);
		if (rs < 0x10) // QMFC2/CFC2/QMTC2/CTC2 and holes are not VU macro ops
			return -1;

		const u32 funct = code & 0x3F;
		if (funct >= 0x3C) // SPECIAL2 escape
			return 0x80 + static_cast<int>((code & 0x3) | ((code >> 4) & 0x7C));
		return 0x40 + static_cast<int>(funct);
	}

	const char* Cop2VuOpName(int id)
	{
		if (id < 0 || id >= kCop2VuIdCount)
			return nullptr;
		if (id < 0x20)
			return (id < 4) ? kBc2Names[id] : nullptr;
		if (id >= 0x40 && id < 0x80)
			return kSpec1Names[id - 0x40];
		if (id >= 0x80)
			return kSpec2Names[id - 0x80];
		return nullptr;
	}

	static u32 s_cop2VuCensus[kCop2VuIdCount];
	static u32 s_cop2VuCensusTotal;
	static u32 s_cop2VuCensusLogged;

	void NoteCop2VuCompiled(u32 code)
	{
		const int id = Cop2VuOpId(code);
		if (id >= 0)
		{
			s_cop2VuCensus[id]++;
			s_cop2VuCensusTotal++;
		}
	}

	std::string DescribeCop2VuCensus()
	{
		std::string s;
		u32 total = 0;
		for (int id = 0; id < kCop2VuIdCount; id++)
		{
			if (s_cop2VuCensus[id] == 0)
				continue;
			total += s_cop2VuCensus[id];
			const char* name = Cop2VuOpName(id);
			if (!s.empty())
				s += " ";
			s += fmt::format("{}={}", name ? name : fmt::format("id0x{:02x}", id), s_cop2VuCensus[id]);
		}
		if (s.empty())
			return "no VU macro ops compiled";
		return fmt::format("{} (total {})", s, total);
	}

	void InitFromEnvOnce()
	{
		static bool s_done = false;
		if (s_done)
			return;
		s_done = true;

		const char* list = std::getenv("ARMSX2_REC_FALLBACK");
		if (!list || !*list)
			return;

		u32 groups = 0;
		u32 reg_masks[kCop2MoveOpCount] = {~0u, ~0u, ~0u, ~0u};
		u64 fpu_mask[kFpuIdCount / 64] = {~0ull, ~0ull};
		u64 vu_mask[kCop2VuIdCount / 64] = {~0ull, ~0ull, ~0ull, ~0ull};
		std::string error;
		if (!ParseGroups(list, &groups, reg_masks, fpu_mask, vu_mask, &error))
		{
			Console.Error("ARMSX2_REC_FALLBACK: %s", error.c_str());
			return;
		}

		g_groups = groups;
		std::memcpy(g_cop2RegMask, reg_masks, sizeof(g_cop2RegMask));
		std::memcpy(g_fpuMask, fpu_mask, sizeof(g_fpuMask));
		std::memcpy(g_cop2VuMask, vu_mask, sizeof(g_cop2VuMask));
		std::string detail;
		if ((g_groups & Fpu) && (fpu_mask[0] != ~0ull || fpu_mask[1] != ~0ull))
		{
			for (int i = 0; i < kFpuIdCount; i++)
			{
				if ((g_fpuMask[i >> 6] & (1ull << (i & 63))) == 0)
					continue;
				if (const char* n = FpuOpName(i))
					detail += detail.empty() ? fmt::format(" (fpu {}", n) : fmt::format(":{}", n);
			}
			if (!detail.empty())
				detail += ")";
		}
		Console.WriteLn(Color_Yellow, "EERecFallback: forcing %s to the interpreter%s",
			DescribeGroups(g_groups).c_str(), detail.c_str());
	}

	void MaybeLogCop2VuCensus(bool end_of_run)
	{
		const char* want = std::getenv("ARMSX2_REC_FALLBACK_CENSUS");
		if (!want || *want == '0')
			return;
		// A reset with nothing new to report is a boot artifact: the first
		// resets fire before a block has reached the emitter, and an empty
		// census there reads as "this game compiles no VU macro ops".
		if (!end_of_run && s_cop2VuCensusTotal == s_cop2VuCensusLogged)
			return;
		s_cop2VuCensusLogged = s_cop2VuCensusTotal;
		Console.WriteLn(Color_Yellow, "COP2VU CENSUS: %s", DescribeCop2VuCensus().c_str());
	}

	bool Selected(u32 code)
	{
		if (g_groups == 0)
			return false;

		const u32 primary = code >> 26;
		u32 group = 0;

		switch (primary)
		{
			case 0x00: // SPECIAL
			{
				const u32 funct = code & 0x3F;
				if (funct == 0x08 || funct == 0x09) // JR / JALR
					group = Branch;
				else if (funct == 0x0A || funct == 0x0B || (funct >= 0x10 && funct <= 0x13))
					group = Move; // MOVZ/MOVN, MFHI/MTHI/MFLO/MTLO
				else if (funct >= 0x18 && funct <= 0x1B)
					group = MultDiv;
				else if (funct <= 0x07 || funct == 0x14 || funct == 0x16 || funct == 0x17 ||
						 funct == 0x38 || funct == 0x3A || funct == 0x3B || funct == 0x3C ||
						 funct == 0x3E || funct == 0x3F)
					group = Shift;
				else if ((funct >= 0x20 && funct <= 0x2F) || funct == 0x28 || funct == 0x29)
					group = Arith; // ADD..NOR, SLT/SLTU, DADD..DSUBU, MFSA/MTSA
				break;
			}
			case 0x01: // REGIMM — branches (trap immediates stay native)
			{
				const u32 rt = (code >> 16) & 0x1F;
				if (rt <= 0x03 || (rt >= 0x10 && rt <= 0x13))
					group = Branch;
				break;
			}
			case 0x02: case 0x03:                                     // J / JAL
			case 0x04: case 0x05: case 0x06: case 0x07:               // BEQ/BNE/BLEZ/BGTZ
			case 0x14: case 0x15: case 0x16: case 0x17:               // *L variants
				group = Branch;
				break;
			case 0x08: case 0x09: case 0x0A: case 0x0B:               // ADDI/ADDIU/SLTI/SLTIU
			case 0x0C: case 0x0D: case 0x0E: case 0x0F:               // ANDI/ORI/XORI/LUI
			case 0x18: case 0x19:                                     // DADDI/DADDIU
				group = Arith;
				break;
			case 0x10: group = Cop0; break;
			case 0x11: group = Fpu; break;                            // COP1
			case 0x12: // COP2 — split by rs so the VU macro ops can be isolated
			{
				const u32 rs = (code >> 21) & 0x1F;
				int moveOp = -1;
				switch (rs)
				{
					case 0x01: group = Qmfc2; moveOp = kQmfc2; break;
					case 0x02: group = Cfc2;  moveOp = kCfc2;  break;
					case 0x05: group = Qmtc2; moveOp = kQmtc2; break;
					case 0x06: group = Ctc2;  moveOp = kCtc2;  break;
					default:   group = Cop2Vu; break;                 // BC2 + CO=1 macro ops
				}
				// Register filter: fs/rd is bits 15-11 for all four move ops.
				if (moveOp >= 0 && (g_cop2RegMask[moveOp] & (1u << ((code >> 11) & 0x1F))) == 0)
					return false;
				break;
			}
			case 0x1C: group = Mmi; break;
			case 0x31: case 0x39: group = Fpu; break;                 // LWC1 / SWC1
			case 0x36: case 0x3E: group = Cop2Ls; break;              // LQC2 / SQC2
			case 0x1A: case 0x1B:                                     // LDL / LDR
			case 0x1E: case 0x1F:                                     // LQ / SQ
			case 0x37: case 0x3F:                                     // LD / SD
				group = LoadStore;
				break;
			default:
				if (primary >= 0x20 && primary <= 0x2E) // LB..SWR
					group = LoadStore;
				break;
		}

		// An unfiltered `fpu` stays every COP1 encoding: the S format's
		// unassigned functs have ids but no mnemonic to filter by.
		if (group == Fpu && (g_fpuMask[0] != ~0ull || g_fpuMask[1] != ~0ull))
		{
			const int id = FpuOpId(code);
			if (id < 0 || (g_fpuMask[id >> 6] & (1ull << (id & 63))) == 0)
				return false;
		}

		if (group == Cop2Vu)
		{
			// Per-op filter: an unnamed/unmapped encoding is never selected, so a
			// mnemonic filter can't accidentally widen to the whole group.
			const int id = Cop2VuOpId(code);
			if (id < 0 || (g_cop2VuMask[id >> 6] & (1ull << (id & 63))) == 0)
				return false;
		}

		return group != 0 && (g_groups & group) != 0;
	}

	static const struct { const char* name; u32 bit; } kGroupNames[] = {
		{"fpu", Fpu}, {"cop2", Cop2All}, {"mmi", Mmi}, {"multdiv", MultDiv},
		{"shift", Shift}, {"arith", Arith}, {"loadstore", LoadStore},
		{"move", Move}, {"cop0", Cop0}, {"branch", Branch},
		{"cop2move", Cop2Move}, {"cop2vu", Cop2Vu}, {"cop2ls", Cop2Ls},
		{"qmfc2", Qmfc2}, {"cfc2", Cfc2}, {"qmtc2", Qmtc2}, {"ctc2", Ctc2},
	};

	// Maps a group bit to its COP2 move-op register-filter slot, or -1.
	static int MoveOpSlotForGroup(u32 bit)
	{
		switch (bit)
		{
			case Qmfc2: return kQmfc2;
			case Cfc2:  return kCfc2;
			case Qmtc2: return kQmtc2;
			case Ctc2:  return kCtc2;
			default:    return -1;
		}
	}

	bool ParseGroups(const std::string_view& list, u32* out, u32* reg_masks, u64* fpu_mask,
		u64* cop2vu_mask, std::string* error)
	{
		u32 local_reg_masks[kCop2MoveOpCount] = {~0u, ~0u, ~0u, ~0u};
		bool reg_filtered[kCop2MoveOpCount] = {false, false, false, false};
		u64 local_fpu_mask[kFpuIdCount / 64] = {~0ull, ~0ull};
		bool fpu_filtered = false;
		u64 local_vu_mask[kCop2VuIdCount / 64] = {~0ull, ~0ull, ~0ull, ~0ull};
		bool vu_filtered = false;
		u32 mask = 0;
		size_t pos = 0;
		while (pos <= list.size())
		{
			const size_t comma = list.find(',', pos);
			const size_t end = (comma == std::string_view::npos) ? list.size() : comma;
			std::string_view tok = list.substr(pos, end - pos);
			while (!tok.empty() && tok.front() == ' ') tok.remove_prefix(1);
			while (!tok.empty() && tok.back() == ' ') tok.remove_suffix(1);

			if (!tok.empty())
			{
				if (tok == "none")
				{
					mask = 0;
				}
				else if (tok == "all")
				{
					for (const auto& g : kGroupNames)
						mask |= g.bit;
				}
				else
				{
					// Optional "<group>:<reg>[:<reg>...]" register filter.
					std::string_view name = tok;
					std::string_view regs;
					const size_t colon = tok.find(':');
					if (colon != std::string_view::npos)
					{
						name = tok.substr(0, colon);
						regs = tok.substr(colon + 1);
					}

					bool found = false;
					for (const auto& g : kGroupNames)
					{
						if (name != g.name)
							continue;
						found = true;
						mask |= g.bit;

						if (!regs.empty() && g.bit == Fpu)
						{
							// "fpu:mul:madd" — narrow to named COP1 ops.
							size_t rp = 0;
							while (rp <= regs.size())
							{
								const size_t rc = regs.find(':', rp);
								const size_t rend = (rc == std::string_view::npos) ? regs.size() : rc;
								const std::string_view mnem = regs.substr(rp, rend - rp);
								int id = -1;
								for (int i = 0; i < kFpuIdCount; i++)
								{
									const char* n = FpuOpName(i);
									if (n && mnem == n)
									{
										id = i;
										break;
									}
								}
								if (id < 0)
								{
									if (error)
									{
										*error = fmt::format("unknown COP1 op '{}' in EE rec fallback "
											"filter '{}'", std::string(mnem), std::string(tok));
									}
									return false;
								}
								if (!fpu_filtered)
								{
									for (auto& w : local_fpu_mask)
										w = 0;
									fpu_filtered = true;
								}
								local_fpu_mask[id >> 6] |= (1ull << (id & 63));
								if (rc == std::string_view::npos)
									break;
								rp = rc + 1;
							}
						}
						else if (!regs.empty() && g.bit == Cop2Vu)
						{
							// "cop2vu:vmulaw:vmaddaz" — narrow to named macro ops.
							size_t rp = 0;
							while (rp <= regs.size())
							{
								const size_t rc = regs.find(':', rp);
								const size_t rend = (rc == std::string_view::npos) ? regs.size() : rc;
								const std::string_view mnem = regs.substr(rp, rend - rp);
								int id = -1;
								for (int i = 0; i < kCop2VuIdCount; i++)
								{
									const char* n = Cop2VuOpName(i);
									if (n && mnem == n)
									{
										id = i;
										break;
									}
								}
								if (id < 0)
								{
									if (error)
									{
										*error = fmt::format("unknown VU macro op '{}' in EE rec fallback "
											"filter '{}'", std::string(mnem), std::string(tok));
									}
									return false;
								}
								if (!vu_filtered)
								{
									for (auto& w : local_vu_mask)
										w = 0;
									vu_filtered = true;
								}
								local_vu_mask[id >> 6] |= (1ull << (id & 63));
								if (rc == std::string_view::npos)
									break;
								rp = rc + 1;
							}
						}
						else if (!regs.empty())
						{
							const int slot = MoveOpSlotForGroup(g.bit);
							if (slot < 0)
							{
								if (error)
								{
									*error = fmt::format("EE rec fallback group '{}' does not take a register "
										"filter (only qmfc2/cfc2/qmtc2/ctc2 take ':<reg>', fpu and cop2vu "
										"take ':<mnemonic>')", std::string(name));
								}
								return false;
							}
							size_t rp = 0;
							while (rp <= regs.size())
							{
								const size_t rc = regs.find(':', rp);
								const size_t rend = (rc == std::string_view::npos) ? regs.size() : rc;
								const std::string_view rtok = regs.substr(rp, rend - rp);
								const std::optional<u32> parsed = StringUtil::FromChars<u32>(rtok, 10);
								const u32 reg = parsed.value_or(0);
								if (rtok.empty() || !parsed.has_value() || reg > 31)
								{
									if (error)
									{
										*error = fmt::format("bad register '{}' in EE rec fallback filter "
											"'{}' (expected 0-31)", std::string(rtok), std::string(tok));
									}
									return false;
								}
								if (!reg_filtered[slot])
								{
									local_reg_masks[slot] = 0;
									reg_filtered[slot] = true;
								}
								local_reg_masks[slot] |= (1u << reg);
								if (rc == std::string_view::npos)
									break;
								rp = rc + 1;
							}
						}
						break;
					}
					if (!found)
					{
						if (error)
						{
							*error = fmt::format("unknown EE rec fallback group '{}'; valid: none, all, "
								"fpu, cop2, mmi, multdiv, shift, arith, loadstore, move, cop0, branch, "
								"cop2move, cop2vu, cop2ls, qmfc2, cfc2, qmtc2, ctc2 (the last four accept "
								"a ':<reg>' filter, e.g. ctc2:27; cop2vu accepts a ':<mnemonic>' filter, "
								"e.g. cop2vu:vmaddaw)",
								std::string(name));
						}
						return false;
					}
				}
			}

			if (comma == std::string_view::npos)
				break;
			pos = comma + 1;
		}

		*out = mask;
		for (int i = 0; i < kCop2MoveOpCount; i++)
			reg_masks[i] = local_reg_masks[i];
		for (int i = 0; i < kFpuIdCount / 64; i++)
			fpu_mask[i] = local_fpu_mask[i];
		for (int i = 0; i < kCop2VuIdCount / 64; i++)
			cop2vu_mask[i] = local_vu_mask[i];
		return true;
	}

	std::string DescribeGroups(u32 groups)
	{
		if (groups == 0)
			return "none (full native codegen)";
		std::string s;
		for (const auto& g : kGroupNames)
		{
			if (groups & g.bit)
			{
				if (!s.empty()) s += ",";
				s += g.name;
			}
		}
		return s;
	}
} // namespace EERecFallback

#endif // PCSX2_RECOMPILER_TESTS

static bool delaySlotNeedsBranchBracket(u32 code, const R5900::OPCODE& op)
{
	if (op.flags & IS_BRANCH)
		return true; // SYSCALL + branch-in-delay-slot interpreter fallback
	if (!op.recompile)
		return true; // conservative: interpreter fallback may raise
#ifdef PCSX2_RECOMPILER_TESTS
	if (EERecFallback::Selected(code))
		return true; // same conservatism for a harness-forced interpreter fallback,
		             // so the bisect switch cannot itself change exception semantics
#endif
	if (op.flags & (IS_LOAD | IS_STORE | IS_MEMORY))
	{
		// Same test every memory emitter makes for its own access (pc is the
		// delay slot's here; it advances after the slot compiles).
		const bool fastmem = CHECK_FASTMEM && !vtlb_IsFaultingPC(pc);
		return !fastmem; // softmem keeps the staged TLB-miss divert's seam
	}
	const u32 primary = code >> 26;
	if (primary == 0x00)
	{
		const u32 funct = code & 0x3F;
		if (funct == 0x0D) // BREAK (flags==0 in the table)
			return true;
		if (funct >= 0x30 && funct <= 0x36) // TGE/TGEU/TLT/TLTU/TEQ/TNE
			return true;
	}
	else if (primary == 0x01)
	{
		const u32 rt = (code >> 16) & 0x1F;
		if (rt >= 0x08 && rt <= 0x0E) // TGEI/TGEIU/TLTI/TLTIU/TEQI/TNEI
			return true;
	}
	return false;
}

void recompileNextInstruction(bool delayslot, bool swapped_delay_slot)
{
#ifdef ENABLE_PINE_DEBUGGER
	// Native branch emitters call here on executed arms only. Let the
	// corresponding branch tail supply the real target. An annulled arm
	// skips this path and completes through ordinary step retirement.
	if (delayslot && s_splitting)
	{
		s_suspendArm = true;
		s_slotIssue = s_eeIssue;
		s_slotCycles = s_nBlockCycles;
		g_pCurInstInfo++;
		pc += 4;
		return;
	}
#endif
	// Apply GameDB DynamicPatch pattern-matches during recompilation, matching
	// x86 recompileNextInstruction. Without this, per-instruction dynamic
	// patches from the game database never take effect under the arm64 EE rec.
	// Upstream 7ee62b822.
	if (EmuConfig.EnablePatches)
		Patch::ApplyDynamicPatches(pc);

	const u32 old_code = cpuRegs.code;
	EEINST* old_inst_info = g_pCurInstInfo;

	cpuRegs.code = memRead32(pc);
	const bool shift_pair_second = !delayslot && pc == g_eeShiftPairPc;
	g_eeShiftPairPc = ~0u;

	// EP-2b: default-flush seam — any op that is not a cache-aware
	// hand-rolled COP2 macro op kills the VF residency cache (dirty
	// writebacks emit here, before the op's own code). Whitelist over
	// blocklist: an emitter this policy doesn't know about can never
	// corrupt or be corrupted by the cache.
	if (!cop2OpPreservesVfCache(cpuRegs.code))
		cop2VfCacheFlush();
	if (cop2FlagRunClosesBefore(cpuRegs.code))
		cop2FlagRunClose();

	if (!delayslot)
	{
		pc += 4;
		g_cpuFlushedPC = false;
		g_cpuFlushedCode = false;
	}
	else
	{
		// For delay slots, increment pc after recompiling (at the end of this function)
		g_recompilingDelaySlot = true;
	}

	g_pCurInstInfo++;

	// Branch/jump in a delay slot. Verbatim port of the x86 check_branch_delay
	// block (iR5900.cpp:1742-1803, "new code by FlatOut"). When the delay slot is
	// itself a branch, the inner branch is squashed — emit NOTHING (not even an
	// interpreter call) and return before cycle counting, so cpuRegs.cycle and pc
	// match x86 exactly. This matches x86's behavior, not the interpreter's: the
	// EE interpreter (_doBranch_shared) fully EXECUTES the inner branch, so this
	// path deliberately diverges from interp on this undefined-behavior corner
	// (ps2autotests: HW returns 2, both JIT and interp imperfect). Opcode set is
	// the exact x86 switch (jr/jalr; bltz/bgez(al)(l) family; j/jal/b{eq,ne,lez,
	// gtz}(l)). The downstream isBranchInDelaySlot fallback is now unreachable for
	// these but kept as defense-in-depth.
	if (delayslot)
	{
		bool check_branch_delay = false;
		switch (_Opcode_)
		{
			case 0:
				switch (_Funct_)
				{
					case 8:  // jr
					case 9:  // jalr
						check_branch_delay = true;
						break;
				}
				break;

			case 1:
				switch (_Rt_)
				{
					case 0:
					case 1:
					case 2:
					case 3:
					case 0x10:
					case 0x11:
					case 0x12:
					case 0x13:
						check_branch_delay = true;
						break;
				}
				break;

			case 2:
			case 3:
			case 4:
			case 5:
			case 6:
			case 7:
			case 0x14:
			case 0x15:
			case 0x16:
			case 0x17:
				check_branch_delay = true;
				break;
		}

		if (check_branch_delay)
		{
			DevCon.Warning("Branch %x in delay slot!", cpuRegs.code);
			_clearNeededArm64GPRregs();
			_clearNeededNEONregs();
			pc += 4;
			g_cpuFlushedPC = false;
			g_cpuFlushedCode = false;
			if (g_maySignalException)
				armClearCauseBD();

			g_recompilingDelaySlot = false;
			return;
		}
	}

#ifdef ENABLE_PINE_DEBUGGER
	if (s_stepping && delayslot)
	{
		// Even a NOP in a likely branch has a distinct executed path.
		armAsm->Mov(RWSCRATCH, 1);
		armStorePtr(RWSCRATCH, &PineStep::Internal::slot);
	}
#endif

	// Bracket can-raise delay-slot bodies with cpuRegs.branch = 1 / 0,
	// mirroring the interpreter's _doBranch_shared. Every exception raiser
	// (trap/SYSCALL/BREAK, and the aarch64 vtlb TLB-miss path) passes
	// cpuRegs.branch as the bd argument to cpuException — with no store the
	// rec always raised BD=0 with a delay-slot resume address, and the kernel
	// would ERET straight to the delay slot, losing the branch. The epilogue
	// below also uses the flag to detect that an exception fired
	// (cpuException zeroes it) and divert to the dispatcher — without that,
	// the enclosing branch's static dispatch overwrites the exception vector
	// and the branch target executes as if nothing happened. (AX-05)
	// Gated to raiser classes only (EE-SRA 2 WS-A): cpuRegs.branch was the
	// single hottest state field at 4.2% of ALL emitted EE instructions when
	// every non-NOP slot paid the 4-insn bracket; the common ALU/move/shift
	// fillers can't observe it (see delaySlotNeedsBranchBracket).
	const bool dsExceptionBracket = delayslot && (cpuRegs.code != 0) &&
		delaySlotNeedsBranchBracket(cpuRegs.code, R5900::GetCurrentInstruction());
	if (dsExceptionBracket)
	{
		armAsm->Mov(RWSCRATCH, 1);
		armAsm->Str(RWSCRATCH, armCpuRegMem(&cpuRegs.branch));
	}

	// Every instruction is charged what it adds to its path under the issue
	// model, NOP (SLL $0, $0, 0) included, as the interpreter charges it. NOP
	// emits no code.
	const R5900::OPCODE& opcode = R5900::GetCurrentInstruction();
	s_nBlockCycles += R5900::Issue::Step(s_eeIssue, delayslot ? pc : pc - 4, cpuRegs.code) * recEeIssueEighths();
	s_eeIssueExitCharged = false;
#ifdef ENABLE_PINE_DEBUGGER
	if (s_observing && !delayslot && PineRetire::ObservesTransfer(cpuRegs.code))
	{
		s_transferPc = pc - 4;
		s_transferWord = cpuRegs.code;
		s_retireAtExit = true;
	}
	if (PineCode::Active())
		emitCodeIssue(delayslot ? pc : pc - 4, cpuRegs.code, delayslot);
#ifdef PCSX2_DEVBUILD
	const u32 issue_pc = delayslot ? pc : pc - 4;
	if (PineTrace::EEInstructions() && PineTrace::ObserveEE(issue_pc, cpuRegs.code))
	{
		// Record the dispatched instruction, including a taken slot. The
		// architectural PC can still hold the preceding block's exit here.
		iFlushCall(FLUSH_EVERYTHING | FLUSH_CONST_KEEP);
		armFlushEEGPRPins();
		armFlushCycleDelta();
		armAsm->Mov(RWARG1, issue_pc);
		armAsm->Mov(RWARG2, cpuRegs.code);
		armEmitCall(reinterpret_cast<const void*>(&PineTrace::EEIssue));
		armReloadEEClobberedPins();
	}
#endif
	const u32 ordinary = s_observing && !delayslot ? cpuRegs.code : 0;
#endif
	if (cpuRegs.code != 0)
	{
		// Guard: branch/jump in a delay slot would cause infinite
		// compile-time recursion. Use interpreter for the instruction.
		const bool isBranchInDelaySlot = delayslot && (opcode.flags & IS_BRANCH);
#ifdef PCSX2_RECOMPILER_TESTS
		// Harness-only: --rec-fallback bisect switch (see EERecFallback).
		const bool forcedInterp = EERecFallback::Selected(cpuRegs.code);
#else
		constexpr bool forcedInterp = false;
#endif
#ifdef ENABLE_PINE_DEBUGGER
		const bool observe = s_observing && observesAccess(cpuRegs.code);
		if (observe)
			emitWordPreparation(delayslot ? pc : pc - 4, cpuRegs.code, delayslot);
#endif
		if (shift_pair_second)
			; // emitted with the first half
		else if (isBranchInDelaySlot || !opcode.recompile || forcedInterp)
		{
			if ((opcode.flags & IS_BRANCH) && !isBranchInDelaySlot)
				recBranchCall(opcode.interpret);
			else
				recCall(opcode.interpret);
		}
		else
		{
			opcode.recompile();
#ifdef ENABLE_PINE_DEBUGGER
			// LW to $zero still performed the read, but no register
			// receives its result. Both memory paths return it in w0.
			if (observe && (cpuRegs.code >> 26) == 0x23 && !_Rt_)
				armStorePtr(RWRET, &s_discardedLoad);
#endif
		}
	}

#ifdef ENABLE_PINE_DEBUGGER
	// Only a consecutive pair emitted in this straight-line block proves
	// fallthrough. Never read back a possibly skipped word at pc - 4.
	if (s_observing)
		s_priorAddiu = (ordinary >> 26) == 9 ? ordinary : 0;
#endif

	// SP misalignment check disabled: MMI/COP2 instructions legitimately use
	// r29 as SIMD data, causing massive false-positive spam.

	if (!swapped_delay_slot)
	{
		_clearNeededArm64GPRregs();
		_clearNeededNEONregs();
	}

	if (delayslot)
	{
		if (dsExceptionBracket)
		{
			// cpuException zeroes cpuRegs.branch; still-1 means the delay
			// slot completed without raising. On an exception, divert to the
			// dispatcher on the vector PC before the enclosing branch's
			// static dispatch can clobber it. Cycle undercount on this
			// exceptional path is accepted. (AX-05)
			armAsm->Ldr(RWSCRATCH, armCpuRegMem(&cpuRegs.branch));
#ifdef ENABLE_PINE_DEBUGGER
			if (s_resumingSlot)
			{
				// Finish the exception at its vector without entering a
				// handler translation or installing the saved successor.
				a64::Label normal;
				armAsm->Cbnz(RWSCRATCH, &normal);
				emitRetirementCheck();
				armEmitJmp(DispatcherReg);
				armAsm->Bind(&normal);
			}
			else
#endif
				emitDispatcherCbz(RWSCRATCH, DispatcherReg, s_condVeneerReg);
			armAsm->Str(a64::wzr, armCpuRegMem(&cpuRegs.branch));
		}

		pc += 4;
		g_cpuFlushedPC = false;
		g_cpuFlushedCode = false;
		if (g_maySignalException) // mirrors x86 iR5900.cpp:1830 (dormant: always false)
			armClearCauseBD();
		g_recompilingDelaySlot = false;
	}

	g_maySignalException = false; // mirrors x86 iR5900.cpp:1835

	// When called from TrySwapDelaySlot (swapped_delay_slot=true), restore
	// cpuRegs.code so that the caller's _Rs_/_Rt_/_Rd_ macros still work.
	// Matches x86 at iR5900.cpp:1918-1921.
	if (swapped_delay_slot)
	{
		cpuRegs.code = old_code;
		g_pCurInstInfo = old_inst_info;
	}
}

// Hoisting must preserve the branch inputs and leave every read or write
// of JALR's link register after the link write.
bool TrySwapDelaySlot(u32 rs, u32 rt, u32 rd, bool allow_loadstore)
{
	if (s_stepping || PineCode::Active() || g_recompilingDelaySlot ||
		PineTrace::EEUnfiltered() || (PineTrace::EEInstructions() && PineTrace::HasEESites(pc, pc + 4)))
		return false;

	const u32 opcode_encoded = memRead32(pc);
#ifdef ENABLE_PINE_DEBUGGER
	if (s_observing && observesAccess(opcode_encoded))
		return false;
#endif
	if (opcode_encoded == 0) // NOP
	{
		recompileNextInstruction(true, true);
		return true;
	}

	const u32 opcode_rs = ((opcode_encoded >> 21) & 0x1F);
	const u32 opcode_rt = ((opcode_encoded >> 16) & 0x1F);
	const u32 opcode_rd = ((opcode_encoded >> 11) & 0x1F);

	switch (opcode_encoded >> 26)
	{
		case 8: // ADDI
		case 9: // ADDIU
		case 10: // SLTI
		case 11: // SLTIU
		case 12: // ANDIU
		case 13: // ORI
		case 14: // XORI
		case 24: // DADDI
		case 25: // DADDIU
		{
			if ((rs != 0 && rs == opcode_rt) || (rt != 0 && rt == opcode_rt) || (rd != 0 && (rd == opcode_rs || rd == opcode_rt)))
				goto is_unsafe;
		}
		break;

		case 26: // LDL
		case 27: // LDR
		case 30: // LQ
		case 31: // SQ
		case 32: // LB
		case 33: // LH
		case 34: // LWL
		case 35: // LW
		case 36: // LBU
		case 37: // LHU
		case 38: // LWR
		case 39: // LWU
		case 40: // SB
		case 41: // SH
		case 42: // SWL
		case 43: // SW
		case 44: // SDL
		case 45: // SDR
		case 46: // SWR
		case 55: // LD
		case 63: // SD
		{
			// We can't allow loadstore swaps for BC0x/BC2x, since they could affect the condition.
			if (!allow_loadstore || (rs != 0 && rs == opcode_rt) || (rt != 0 && rt == opcode_rt) || (rd != 0 && (rd == opcode_rs || rd == opcode_rt)))
				goto is_unsafe;
		}
		break;

		case 15: // LUI
		{
			if ((rs != 0 && rs == opcode_rt) || (rt != 0 && rt == opcode_rt) || (rd != 0 && rd == opcode_rt))
				goto is_unsafe;
		}
		break;

		case 49: // LWC1
		case 57: // SWC1
		case 54: // LQC2
		case 62: // SQC2
			if (!allow_loadstore || (rd != 0 && rd == opcode_rs))
				goto is_unsafe;
			break;

		case 0: // SPECIAL
		{
			switch (opcode_encoded & 0x3F)
			{
				case 0: // SLL
				case 2: // SRL
				case 3: // SRA
				case 4: // SLLV
				case 6: // SRLV
				case 7: // SRAV
				case 10: // MOVZ
				case 11: // MOVN
				case 20: // DSLLV
				case 22: // DSRLV
				case 23: // DSRAV
				case 24: // MULT
				case 25: // MULTU
				case 32: // ADD
				case 33: // ADDU
				case 34: // SUB
				case 35: // SUBU
				case 36: // AND
				case 37: // OR
				case 38: // XOR
				case 39: // NOR
				case 42: // SLT
				case 43: // SLTU
				case 44: // DADD
				case 45: // DADDU
				case 46: // DSUB
				case 47: // DSUBU
				case 56: // DSLL
				case 58: // DSRL
				case 59: // DSRA
				case 60: // DSLL32
				case 62: // DSRL31
				case 64: // DSRA32
				{
					if ((rs != 0 && rs == opcode_rd) || (rt != 0 && rt == opcode_rd) ||
						(rd != 0 && (rd == opcode_rs || rd == opcode_rt || rd == opcode_rd)))
						goto is_unsafe;
				}
				break;

				case 15: // SYNC
					break;
				case 26: // DIV
				case 27: // DIVU
					if (rd != 0 && (rd == opcode_rs || rd == opcode_rt))
						goto is_unsafe;
					break;

				default:
					goto is_unsafe;
			}
		}
		break;

		case 16: // COP0
		{
			switch ((opcode_encoded >> 21) & 0x1F)
			{
				case 0: // MFC0
				case 2: // CFC0
				{
					if ((rs != 0 && rs == opcode_rt) || (rt != 0 && rt == opcode_rt) || (rd != 0 && rd == opcode_rt))
						goto is_unsafe;
				}
				break;

				case 4: // MTC0
				case 6: // CTC0
					if (rd != 0 && rd == opcode_rt)
						goto is_unsafe;
					break;

				case 16: // TLB (technically would be safe, but we don't use it anyway)
				default:
					goto is_unsafe;
			}
			break;
		}
		break;

		case 17: // COP1
		{
			switch ((opcode_encoded >> 21) & 0x1F)
			{
				case 0: // MFC1
				case 2: // CFC1
				{
					if ((rs != 0 && rs == opcode_rt) || (rt != 0 && rt == opcode_rt) || (rd != 0 && rd == opcode_rt))
						goto is_unsafe;
				}
				break;

				case 4: // MTC1
				case 6: // CTC1
					if ((rd != 0 && rd == opcode_rt) || (opcode_rs == 6 && opcode_rd == 31 && _Opcode_ == 17))
						goto is_unsafe;
					break;

				case 16: // S
				{
					const u32 funct = (opcode_encoded & 0x3F);
					// C.F, C.EQ, C.LT and C.LE update the condition tested by BC1.
					if (_Opcode_ == 17 && (funct == 48 || funct == 50 || funct == 52 || funct == 54))
						goto is_unsafe;
				}
				break;

				case 20: // W
					break;

				default:
					goto is_unsafe;
			}
		}
		break;

		case 18: // COP2
		{
			switch ((opcode_encoded >> 21) & 0x1F)
			{
				case 8: // BC2XX
					goto is_unsafe;

				case 5: // QMTC2
				case 6: // CTC2
					if ((rd != 0 && rd == opcode_rt) ||
						(_Opcode_ == 18 && opcode_rs == 6 && (opcode_rd == REG_CMSAR1 || opcode_rd == REG_FBRST)))
						goto is_unsafe;
					break;

				case 1: // QMFC2
				case 2: // CFC2
				{
					if ((rs != 0 && rs == opcode_rt) || (rt != 0 && rt == opcode_rt) || (rd != 0 && rd == opcode_rt))
						goto is_unsafe;
				}
				break;

				default:
					break;
			}
		}
		break;

		case 28: // MMI
		{
			switch (opcode_encoded & 0x3F)
			{
				case 8: // MMI0
				case 9: // MMI1
				case 10: // MMI2
				case 40: // MMI3
				case 41: // MMI3
				case 52: // PSLLH
				case 54: // PSRLH
				case 55: // LSRAH
				case 60: // PSLLW
				case 62: // PSRLW
				case 63: // PSRAW
				{
					if ((rs != 0 && rs == opcode_rd) || (rt != 0 && rt == opcode_rd) ||
						(rd != 0 && (rd == opcode_rs || rd == opcode_rt || rd == opcode_rd)))
						goto is_unsafe;
				}
				break;

				default:
					goto is_unsafe;
			}
		}
		break;

		default:
			goto is_unsafe;
	}

	recompileNextInstruction(true, true);
	return true;

is_unsafe:
	return false;
}

// =====================================================================================================
//  Memory management and block clearing
// =====================================================================================================

static void recClear(u32 addr, u32 size)
{
	addr = HWADDR(addr);
	const u32 end = addr + size * 4;

#ifdef PCSX2_RECOMPILER_TESTS
	// Keep the loop-residency introspection in sync with the live block set.
	for (auto it = s_loopResidentBlocks.begin(); it != s_loopResidentBlocks.end();)
	{
		if (*it >= addr && *it < end)
			it = s_loopResidentBlocks.erase(it);
		else
			++it;
	}
#endif

	auto position = recBlocks.AtOrBefore(end - 4);
	if (!position)
		return;

	// No write scope here: the only code writes below are Remove()'s entry
	// stubs, and those open their own per-site scope (armPatchCodeWord).
	// SetFnptr/recLUT targets are ordinary heap data. The arena-wide
	// Begin/EndCodeWrite this used to hold was worse than useless on iOS
	// Legacy mode — the range-window emit scope bypasses the refcount, so
	// when recClear runs mid-compile (the stale-overlap walk in
	// recRecompile) the paired EndCodeWrite RX-flipped the open emit window
	// and the next emitted instruction faulted.

	// Track the EE-address span of all blocks we touch so the post-walk
	// tail can reset interior BLOCKs across the *full* extent of the
	// removed blocks (a straddler can extend well past `end` or below
	// `addr`). `ceiling` clamps the tail at the next surviving block's
	// startpc so we never trample its interior.
	//
	// There is deliberately no matching floor clamp. A survivor skipped by the
	// scan below can sit INSIDE a removed straddler's extent, and raising
	// lowerextent to that survivor's end would leave the straddler's own start
	// word still pointing at its removed stub — the fnptr-assert case
	// StraddlerBlockRecClearResetsStartFnptr pins. Resetting a survivor's entry
	// instead merely costs it a recompile.
	u32 lowerextent = static_cast<u32>(-1);
	u32 upperextent = 0;
	u32 ceiling = static_cast<u32>(-1);

	if (const BASEBLOCKEX* peb_above = recBlocks[recBlocks.Next(position)])
		ceiling = peb_above->startpc;

	auto toRemoveLast = position;

	// Walk down through blocks overlapping [addr, end). For each, reset
	// BLOCK->fnptr at the block's actual start (the straddle-from-below
	// case is load-bearing — Arm64BaseBlocks::Remove() patches only the
	// compiled-code stub, so any BLOCK->fnptr left pointing at a stub
	// trips the recRecompile fnptr assertion on the next dispatch).
	//
	// Skip s_pCurBlock if we hit it: it's the block currently being
	// compiled, and yanking it mid-emit corrupts the in-progress block.
	// Splitting the Remove range around it preserves it. Mirrors x86
	// recClear (pcsx2/x86/ix86-32/iR5900.cpp:786).
	while (const BASEBLOCKEX* pexblock = recBlocks[position])
	{
		const u32 blockstart = pexblock->startpc;
		const u32 blockend = blockstart + pexblock->size * 4;
		BASEBLOCK* pblock = GETBLOCK(blockstart);

		if (pblock == s_pCurBlock)
		{
			if (toRemoveLast != position)
				recBlocks.Remove(recBlocks.Next(position), toRemoveLast);
			position = recBlocks.Previous(position);
			toRemoveLast = position;
			continue;
		}

		if (blockend <= addr)
		{
			// Not overlapping — but recBlocks is ordered by startpc, NOT by
			// end address, so a block further down can still be long enough
			// to reach [addr, end); this one is no proof the rest miss too.
			// Keep it, splitting the pending remove range around it exactly
			// as for s_pCurBlock, and carry on until even the longest block
			// compiled since the last reset could not span the gap.
			if (blockstart + s_maxBlockBytes <= addr)
				break;

			if (toRemoveLast != position)
				recBlocks.Remove(recBlocks.Next(position), toRemoveLast);
			position = recBlocks.Previous(position);
			toRemoveLast = position;
			continue;
		}

		lowerextent = std::min(lowerextent, blockstart);
		upperextent = std::max(upperextent, blockend);
		pblock->SetFnptr((uptr)JITCompile);

		position = recBlocks.Previous(position);
	}

	if (toRemoveLast != position)
		recBlocks.Remove(recBlocks.Next(position), toRemoveLast);

	upperextent = std::min(upperextent, ceiling);

#ifdef PCSX2_DEVBUILD
	// The walk above must leave no surviving block overlapping [addr, end).
	// Upstream x86 asserts the same thing and calls it "Impossible block
	// clearing failure" (iR5900.cpp) — and it was reachable there, because the
	// same commit that added the check (801d71f7f0, 2009) also added the
	// startpc-ordered early break that lets a straddler-from-below slip past.
	//
	// Upstream rescans every block in the array; bound it instead the way the
	// walk itself is bounded. A survivor overlapping [addr, end) has to start
	// within s_maxBlockBytes below addr, so the window is the same size the
	// walk already covers rather than O(live blocks) on every clear.
	{
		const u32 floor = (addr > s_maxBlockBytes) ? (addr - s_maxBlockBytes) : 0;
		auto pos = recBlocks.AtOrBefore(floor);
		if (!pos)
			pos = recBlocks.Next({});
		for (; const BASEBLOCKEX* peb = recBlocks[pos]; pos = recBlocks.Next(pos))
		{
			if (peb->startpc >= end)
				break;
			if (GETBLOCK(peb->startpc) == s_pCurBlock)
				continue; // spared on purpose — it is mid-compile

			const u32 peb_end = peb->startpc + peb->size * 4;
			if (peb_end > addr) [[unlikely]]
			{
				Console.Error("[EE] Impossible block clearing failure: block %08X..%08X survived clear of %08X..%08X",
					peb->startpc, peb_end, addr, end);
				pxFail("[EE] Impossible block clearing failure");
			}
		}
	}
#endif

	// Reset interior BLOCKs across the full removed-block extent. Without
	// this, interior fnptrs of straddler blocks can stay non-JITCompile
	// from a prior compilation, leading to wrong dispatch on a later JR
	// into the middle of a freshly-recompiled block.
	if (upperextent > lowerextent)
		iopClearRecLUT(GETBLOCK(lowerextent), upperextent - lowerextent);
}

static void iopClearRecLUT(BASEBLOCK* base, int count)
{
	for (int i = 0; i < count / 4; i++)
		base[i].SetFnptr((uptr)JITCompile);
}

static void dyna_block_discard(u32 start, u32 sz)
{
	DevCon.WriteLn("%.8X rec block discard (sz=%d)", start, sz);
	recClear(start, sz);
}

static void dyna_page_reset(u32 start, u32 sz)
{
	recClear(start & ~0xFFF, 0x400); // clear 4KB page
	manual_counter[start >> 12]++;
	mmap_MarkCountedRamPage(start);
}

// Self-modifying code detection — generates inline memory comparison checks
// for blocks in manually-protected pages, and sets up page protection for new pages.
// Port of x86 memory_protect_recompiled_code(). Returns true when the block
// got an inline manual SMC check — such blocks are excluded from SL-1 loop
// residency (the entry check must run every iteration).
static bool memory_protect_recompiled_code(u32 startpc, u32 size)
{
	u32 inpage_ptr = HWADDR(startpc);
	const u32 inpage_sz = size * 4;

	// The kernel context register is stored @ 0x800010C0-0x80001300
	// The EENULL thread context register is stored @ 0x81000-....
	bool check_on_entry = ((startpc >> 12) == 0x81) || ((startpc >> 12) == 0x80001);

#if defined(__linux__) && !defined(__ANDROID__)
	// Checked stores on the debugger's data page do not fault. Compare the
	// code on every entry instead of claiming the page for write tracking.
	if (const uptr base = PineOrder::Internal::GuardedBase())
		check_on_entry |= reinterpret_cast<uptr>(PSM(inpage_ptr)) - base < __pagesize;
#endif

	const vtlb_ProtectionMode PageType = check_on_entry ? ProtMode_Manual : mmap_GetRamPageInfo(inpage_ptr);

	switch (PageType)
	{
		case ProtMode_NotRequired:
			break;

		case ProtMode_None:
		case ProtMode_Write:
			mmap_MarkCountedRamPage(inpage_ptr);
			manual_page[inpage_ptr >> 12] = 0;
			break;

		case ProtMode_Manual:
		{
			// Set up arguments for DispatchBlockDiscard (w0=addr, w1=size)
			armAsm->Mov(a64::w0, inpage_ptr);
			armAsm->Mov(a64::w1, inpage_sz / 4);

			// FX-03a fast compare (a hoisted-base wide compare, 16 bytes a
			// step): snapshot the source words into the constant pool,
			// hoist both base addresses once, then Ldp 16-byte pairs through
			// a single Cmp/Ccmp flag chain with ONE exit branch. ~1.3
			// insns/word vs ~8 for the per-word fallback below. Post-index
			// addressing dodges the Ldp imm7 range limit on page-size blocks.
			// The snapshot must be OUR frozen copy — comparing against
			// recRAMCopy would alias later recompiles of overlapping blocks.
			const u8* expected_blob = armConstantPool ?
				armConstantPool->GetBlob((const u8*)PSM(inpage_ptr), inpage_sz) : nullptr;
			if (expected_blob)
			{
				// Clobbers x2/x3/x8/x9/x10/x17 — all dead at block head
				// (w0/w1 hold the discard args and are untouched).
				armMoveAddressToReg(RSCRATCHADDR, (void*)PSM(inpage_ptr));
				armMoveAddressToReg(RXSCRATCH, expected_blob);
				u32 rem = inpage_sz;
				bool first = true;
				while (rem >= 16)
				{
					armAsm->Ldp(a64::x9, a64::x10, a64::MemOperand(RSCRATCHADDR, 16, a64::PostIndex));
					armAsm->Ldp(a64::x2, a64::x3, a64::MemOperand(RXSCRATCH, 16, a64::PostIndex));
					if (first)
						armAsm->Cmp(a64::x9, a64::x2);
					else
						armAsm->Ccmp(a64::x9, a64::x2, a64::NoFlag, a64::eq);
					armAsm->Ccmp(a64::x10, a64::x3, a64::NoFlag, a64::eq);
					first = false;
					rem -= 16;
				}
				if (rem >= 8)
				{
					armAsm->Ldr(a64::x9, a64::MemOperand(RSCRATCHADDR, 8, a64::PostIndex));
					armAsm->Ldr(a64::x2, a64::MemOperand(RXSCRATCH, 8, a64::PostIndex));
					if (first)
						armAsm->Cmp(a64::x9, a64::x2);
					else
						armAsm->Ccmp(a64::x9, a64::x2, a64::NoFlag, a64::eq);
					first = false;
					rem -= 8;
				}
				if (rem)
				{
					armAsm->Ldr(a64::w9, a64::MemOperand(RSCRATCHADDR));
					armAsm->Ldr(a64::w2, a64::MemOperand(RXSCRATCH));
					if (first)
						armAsm->Cmp(a64::w9, a64::w2);
					else
						armAsm->Ccmp(a64::w9, a64::w2, a64::NoFlag, a64::eq);
				}
				armEmitCondBranch(a64::ne, DispatchBlockDiscard);
			}
			else
			{
				// Pool full — per-word fallback (the original emission).
				u32 lpc = inpage_ptr;
				u32 stg = inpage_sz;

				while (stg > 0)
				{
					const u32 expected = *(u32*)PSM(lpc);

					// Load current memory word
					armMoveAddressToReg(RSCRATCHADDR, (void*)PSM(lpc));
					armAsm->Ldr(RWSCRATCH, a64::MemOperand(RSCRATCHADDR));

					// Compare with compile-time snapshot
					armAsm->Mov(a64::w9, expected);
					armAsm->Cmp(RWSCRATCH, a64::w9);
					armEmitCondBranch(a64::ne, DispatchBlockDiscard);

					stg -= 4;
					lpc += 4;
				}
			}

			// Counted blocks: track how often this block runs. If the counter overflows,
			// reset the page to write-protected mode (faster than manual checks).
			if (!check_on_entry && manual_counter[inpage_ptr >> 12] <= 3)
			{
				armMoveAddressToReg(RSCRATCHADDR, &manual_page[inpage_ptr >> 12]);
				armAsm->Ldrh(RWSCRATCH, a64::MemOperand(RSCRATCHADDR));
				armAsm->Add(RWSCRATCH, RWSCRATCH, size);
				armAsm->Strh(RWSCRATCH, a64::MemOperand(RSCRATCHADDR));
				// Check for u16 overflow (bit 16+ set means wrapped past 0xFFFF)
				armAsm->Tst(RWSCRATCH, 0xFFFF0000u);
				armEmitCondBranch(a64::ne, DispatchPageReset);
			}
			break;
		}
	}

	return PageType == ProtMode_Manual;
}

// =====================================================================================================
//  Reserve / Reset / Shutdown / Execute
// =====================================================================================================

// Guest RAM the LUT, recRAM and recRAMCopy below were last sized for (Ps2MemSize::ExposedRam):
// 32 MB, or 128 MB with Extended RAM, which every Namco System 246/256 arcade game runs with
// (memSetExtraMemMode).
static u32 s_reservedRam = 0;

static void recReserveRAM()
{
	s_reservedRam = Ps2MemSize::ExposedRam;
	recLutEntries = (Ps2MemSize::ExposedRam + Ps2MemSize::Rom + Ps2MemSize::Rom1 + Ps2MemSize::Rom2) / 4;

	recLutReserve_RAM.Resize(recLutEntries);

	recLutUnmapped.resize(_64kb / 4);

	BASEBLOCK* curpos = recLutReserve_RAM.data();
	recRAM = curpos;
	curpos += (Ps2MemSize::ExposedRam / 4);
	recROM = curpos;
	curpos += (Ps2MemSize::Rom / 4);
	recROM1 = curpos;
	curpos += (Ps2MemSize::Rom1 / 4);
	recROM2 = curpos;
	curpos += (Ps2MemSize::Rom2 / 4);

	// ExposedRam, like everything else that covers guest RAM here: recLutEntries and the recRAM
	// advance above, the alias mask and page loop in recResetRaw, and manual_page / manual_counter
	// (x86 iR5900.cpp:564-577 does the same). They have to move together: a buffer wider than the
	// LUT would hand two blocks aliased to one LUT entry two different snapshots.
	if (recRAMCopy.size() != Ps2MemSize::ExposedRam)
		recRAMCopy.resize(Ps2MemSize::ExposedRam);
}

static void recReserve()
{
	Console.WriteLn(Color_Green, "EE: ARM64 Recompiler reserved.");

	// 256KB: the FX-03a manual-check snapshots are blobs, not dedup'd
	// literals — a manual-heavy title banks ~70-80KB of them per rec
	// generation (SotC 17k words, UYA 19k). Overflow falls back to the
	// per-word check emission, so this is a soft ceiling.
	const u32 poolSize = 262144;
	u8* poolBase = SysMemory::GetEERecEnd() - poolSize;
	s_eeConstantPool.Init(poolBase, poolSize);

	// Code region: everything below the pool, minus the 64KB slop a single
	// compile may overhang past recPtrEnd (armSetAsmPtr grants capacity
	// recPtrEnd - recPtr + 64KB; the cache-full reset triggers on the NEXT
	// compile). recPtrEnd must sit BELOW poolBase by the slop, or a block
	// compiled near the full mark overwrites the pool — whose first bytes
	// are the dispatcher stubs' far-call veneers (bl → mov x16/../br), so
	// the corruption fires on the next event dispatch, far from the cause.
	// (Latent since the pool moved to the cache tail; surfaced by SL-03
	// superblocks growing per-block emission enough for the fuzz soak to
	// fill the cache into the overlap.)
	// SL-10: cold side-exit arena between the hot code region and the pool.
	// Same slop discipline as the hot region: a session's capacity grant is
	// (end - ptr + 64KB), so each region's ptr-end sits one slop below the
	// next region's base and an overhanging emission can never cross it.
	const u32 coldArenaSize = 8 * _1mb;
	s_coldBase = poolBase - coldArenaSize;
	s_coldPtr = s_coldBase;
	s_coldPtrEnd = poolBase - _64kb;

	recPtr = SysMemory::GetEERec();
	recPtrEnd = s_coldBase - _64kb;
	pxAssertRel(recPtrEnd > recPtr && recPtrEnd + _64kb <= s_coldBase &&
		s_coldPtrEnd + _64kb <= poolBase,
		"EE rec code region and cold arena must not reach the constant pool");

	recReserveRAM();

	pxAssertRel(!s_pInstCache, "InstCache not allocated");
	s_nInstCacheSize = 128;
	s_pInstCache = (EEINST*)malloc(sizeof(EEINST) * s_nInstCacheSize);
	if (!s_pInstCache)
		pxFailRel("Failed to allocate R5900 InstCache array.");
}

// The rebuild's own measured duration, in GetCPUTicks() units. Published to
// EECycleRate at the end of every reset, because the caller that most wants it
// (EECycleRate::ApplyEffective) usually does not get it from timing its own
// Cpu->Reset() call: recResetEE defers when the EE is mid-execute, so the call
// returns long before the rebuild happens.
static u64 s_lastResetRawTicks = 0;

static void recResetRaw()
{
	const u64 reset_t0 = GetCPUTicks();

	Console.WriteLn(Color_Green, "iR5900-ARM64 Recompiler reset.");
	EECycleRate::NoteEeReset();

	// The RAM map changed size since the last reset (Extended RAM turned on or off, or an arcade
	// session started or ended). Mirrors x86 recResetRaw; everything that points into the old
	// arrays is rebuilt below.
	if (s_reservedRam != Ps2MemSize::ExposedRam)
		recReserveRAM();

	// The code-cache rewind below frees every landing a call pair on the host
	// stack points at. Run in place under recompiled code, the callers do not
	// return into it (recEventTest, recRecompileFromDispatcher); every other
	// caller runs with no recompiled code on the stack.

#ifdef PCSX2_RECOMPILER_TESTS
	s_loopResidentBlocks.clear();
	s_blockContSites.clear();
	s_curBlockContSites.clear();
#endif

#ifdef PCSX2_RECOMPILER_TESTS
	// Before the first block compiles: a group forced to the interpreter here
	// changes what every later block emits. The census runs to the same beat
	// but reports the generation being thrown away, so a run long enough to
	// exhaust the cache leaves a trail even if it never shuts down cleanly.
	EERecFallback::InitFromEnvOnce();
	EERecFallback::MaybeLogCop2VuCensus(false);
#endif

	// COP2 macro-mode emitters read their clamp/mask constants from the pack
	// ([RSTATE, #imm]) — (re)write them before any block compiles.
	cop2RecWritePackConstants();

	// recQFSRV reads this ramp as its TBL index base ([RSTATE, #imm]); rewrite
	// it here for the same reason as cop2RecWritePackConstants above.
	for (u8 i = 0; i < 16; i++)
		_cpuRegistersPack.byteRamp[i] = i;

	// Full reset regenerates every block and dispatcher, so nothing can
	// reference old pool content — drop it. Required since FX-03a: the
	// manual-check snapshot blobs are not dedup'd, so without this the pool
	// grows monotonically across resets into permanent per-word fallback.
	s_eeConstantPool.Reset();

	armSetAsmPtr(SysMemory::GetEERec(), SysMemory::GetEERecEnd() - SysMemory::GetEERec(), &s_eeConstantPool);
	armStartBlock();
	const u8* dispStart = armGetCurrentCodePointer();
	_DynGen_Dispatchers();

	// SL-11: the shared cold-exit tail. Contract on entry: guest state fully
	// flushed, RWSCRATCH = target guest pc, RWARG2 (w1) = scaled block cycles
	// (zero-extended). Adds with a zero register still sets N/Z from RECCYCLE,
	// matching emitCycleUpdateAndEventCheck's Cmp-on-zero-cycles shape. The
	// no-event path RETs to the BL site's linked B; the event path discards
	// the link register (pc is already stored, DispatcherEvent re-enters
	// through the dispatcher).
	SuperblockExitStub = armGetCurrentCodePointer();
	armAsm->Str(RWSCRATCH, armCpuRegMem(&cpuRegs.pc));
	armAsm->Adds(RECCYCLE, RECCYCLE, a64::x1);
	armEmitCondBranch(a64::ge, DispatcherEvent);
	armAsm->Ret();

	// Until a block passes out of their reach, the dispatchers are their own
	// veneers.
	s_condVeneerEvent = static_cast<const u8*>(DispatcherEvent);
	s_condVeneerReg = static_cast<const u8*>(DispatcherReg);

	const u8* dispEnd = armGetCurrentCodePointer();
	recPtr = armEndBlock();
	s_blocksStart = recPtr;

	s_coldPtr = s_coldBase;

	Console.WriteLn(Color_Green, "EE ARM64: Dispatcher generated at %p (%zu bytes)", dispStart, (size_t)(dispEnd - dispStart));

	recLutReserve_RAM.Reset((uptr)JITCompile);

	BASEBLOCK* unmapped = recLutUnmapped.data();

	for (int i = 0; i < 0x10000; i++)
		recLUT_SetPage(recLUT, hwLUT, unmapped, i, 0, 0);

	for (int i = 0; i < _64kb / 4; i++)
		unmapped[i].SetFnptr((uptr)UnmappedRecLUTPage);

	// Map EE RAM
	for (int i = 0; i < static_cast<int>(Ps2MemSize::ExposedRam / _64kb); i++)
	{
		u32 mask = (Ps2MemSize::ExposedRam / _64kb) - 1;
		recLUT_SetPage(recLUT, hwLUT, recRAM, 0x0000, i, i & mask);
		recLUT_SetPage(recLUT, hwLUT, recRAM, 0x2000, i, i & mask);
		recLUT_SetPage(recLUT, hwLUT, recRAM, 0x3000, i, i & mask);
		recLUT_SetPage(recLUT, hwLUT, recRAM, 0x8000, i, i & mask);
		recLUT_SetPage(recLUT, hwLUT, recRAM, 0xa000, i, i & mask);
		recLUT_SetPage(recLUT, hwLUT, recRAM, 0xb000, i, i & mask);
		recLUT_SetPage(recLUT, hwLUT, recRAM, 0xc000, i, i & mask);
		recLUT_SetPage(recLUT, hwLUT, recRAM, 0xd000, i, i & mask);
	}

	// Map BIOS ROM
	for (int i = 0x1fc0; i < 0x2000; i++)
	{
		recLUT_SetPage(recLUT, hwLUT, recROM, 0x0000, i, i - 0x1fc0);
		recLUT_SetPage(recLUT, hwLUT, recROM, 0x8000, i, i - 0x1fc0);
		recLUT_SetPage(recLUT, hwLUT, recROM, 0xa000, i, i - 0x1fc0);
	}

	// Map ROM1 (full 4 MB / 64 pages). EROM lives inside ROM1 at a variable
	// offset, so games using EROM above page 0x1e04 must dispatch to mapped JIT
	// pages. recROM1 is already reserved for Rom1/4 entries above; matches x86
	// iR5900.cpp:573 and the arm64 IOP twin. Upstream fix 8fbb1e556.
	for (int i = 0x1e00; i < 0x1e40; i++)
	{
		recLUT_SetPage(recLUT, hwLUT, recROM1, 0x0000, i, i - 0x1e00);
		recLUT_SetPage(recLUT, hwLUT, recROM1, 0x8000, i, i - 0x1e00);
		recLUT_SetPage(recLUT, hwLUT, recROM1, 0xa000, i, i - 0x1e00);
	}

	// Map ROM2 (EROM2, Chinese BIOS extension, phys 0x1e400000-0x1e800000,
	// full 4 MB / 64 pages). x86 EE (iR5900.cpp:580-584), x86 IOP, and our
	// own arm64 IOP all map it; without it EE fetches from EROM2 dispatch to
	// UnmappedRecLUTPage and pause the VM. (AX-06)
	for (int i = 0x1e40; i < 0x1e80; i++)
	{
		recLUT_SetPage(recLUT, hwLUT, recROM2, 0x0000, i, i - 0x1e40);
		recLUT_SetPage(recLUT, hwLUT, recROM2, 0x8000, i, i - 0x1e40);
		recLUT_SetPage(recLUT, hwLUT, recROM2, 0xa000, i, i - 0x1e40);
	}

	if (s_pInstCache)
		memset(s_pInstCache, 0, sizeof(EEINST) * s_nInstCacheSize);

	recBlocks.Reset();
	s_eeChargeSites = 0;
	s_eeFormChangeSites = 0;
	s_eeFormChangeBlocks = 0;
	s_eeBlockHasFormChange = false;
	// Both arenas rewind here, so this is the one place a charge record can
	// dangle. clear() keeps the capacity, since a cache-full reset is followed
	// by rebuilding the same working set.
	s_eeChargeRecords.clear();
	s_eeColdChargeRecords.clear();
	s_eeChargePending = false;
#ifdef PCSX2_RECOMPILER_TESTS
	std::memset(s_eeChargeSiteByEmitter, 0, sizeof(s_eeChargeSiteByEmitter));
#endif
	// The code cache is about to be rewound, so every fastmem backpatch record
	// points at code that no longer exists. vtlb_AddLoadStoreInfo overwrites a
	// colliding code_address, so a stale record cannot mispatch — but nothing
	// else prunes the map, and it would otherwise accumulate for the whole VM
	// session. Mirrors x86 iR5900.cpp.
	vtlb_ClearLoadStoreInfo();
	maxrecmem = 0;
	s_maxBlockBytes = 0;

	memset(manual_page, 0, sizeof(manual_page));
	memset(manual_counter, 0, sizeof(manual_counter));
	// Discard instead of memset, which would keep all 32 MB resident.
	if (recRAMCopy.data())
		HostSys::DiscardMemory(recRAMCopy.data(), recRAMCopy.size());

	g_branch = 0;

	s_lastResetRawTicks = GetCPUTicks() - reset_t0;
	EECycleRate::NoteEeRebuildCost(s_lastResetRawTicks);
}

u64 recEeGetLastResetTicks()
{
	return s_lastResetRawTicks;
}

// =====================================================================================================
//  Immediate patching: a cycle-rate transition without a reset
//
// The scaled charge is a pure function of the raw block-cycle count and the
// selector, and the remainder the scaler retains between sites in one block is
// `& 0x7` for every selector from -3 through +1. So for any governor window
// whose top is +1 or below, rewriting a site's immediate produces exactly the
// bytes a fresh compile at the new selector would have emitted
// (EmittedCodeAfterPatchingMatchesAFreshCompile pins this byte for byte).
//
// This avoids recResetRaw()'s block-pointer LUT rewrite and recRAMCopy memset,
// and the lazy re-JIT of everything the next frame touches.
// =====================================================================================================

// A pass that has to throw away more than this share of the live blocks is not
// buying anything. Each invalidated block pays a full recompile on next
// dispatch, which is what the reset pays anyway, and the reset at least pays it
// once instead of spread over the next second.
//
// The value is a judgement call, not a measured knee. It only keeps a
// pathological workload from turning a repair into a slow reset.
static constexpr u32 kEeMaxInvalidatedBlockPercent = 10;

// Scratch, held across passes so a transition does not allocate. One planned
// write per patchable site, and one entry per block that has to be thrown away.
namespace
{
	struct EePatchWrite
	{
		u8* site;
		u32 word;
	};
} // namespace

static std::vector<EePatchWrite> s_eePatchWritesHot;
static std::vector<EePatchWrite> s_eePatchWritesCold;
static std::vector<u32> s_eeDoomedBlocks;

// Walk one arena's records and work out what the pass would do, WITHOUT
// touching a byte of code. Returns nullptr on success, or the reason the whole
// pass has to be refused.
//
// A site whose word no longer holds the instruction it was recorded as is either
// an ENTRY record whose block was removed (its code is orphaned; see
// kEeChargeAtBlockEntry) or the recompiler contradicting itself, which only the
// full reset can answer.
static const char* recEePlanArena(const std::vector<EeChargeRecord>& table, u8* base, s8 new_selector,
	std::vector<EePatchWrite>& out, u32* orphaned)
{
	out.clear();
	out.reserve(table.size());

	for (const EeChargeRecord& r : table)
	{
		if (r.flags & kEeChargeUnpatchable)
		{
			s_eeDoomedBlocks.push_back(r.owner_startpc);
			continue;
		}

		u8* const site = base + r.offset;
		const EeChargeForm form = static_cast<EeChargeForm>(r.form);

		u32 word = 0;
		std::memcpy(&word, armGetWritableCodePtr(site), sizeof(word));
		if (!eeChargeSiteHasForm(word, form))
		{
			if (r.flags & kEeChargeAtBlockEntry)
			{
				// The redirect stub, not a charge. Nothing executes this block
				// any more, so there is nothing to repair.
				(*orphaned)++;
				continue;
			}
			return "a recorded charge site no longer holds its charge instruction";
		}

		// The production scaler at the target selector, so there is no second
		// copy of the formula to drift.
		s_nBlockCycles = r.raw;
		const u32 charge = scaleblockcycles_calculation_for(new_selector);
		if (!eeChargeFitsForm(charge, form))
			return "a charge outgrew its encoding form the classifier said it kept";

		const u32 patched = eeEncodeChargeWord(word, form, charge);
		if (patched != word)
			out.push_back(EePatchWrite{site, patched});
	}

	return nullptr;
}

bool recEeRepatchCycleCharges(s8 new_selector)
{
	const u64 t0 = GetCPUTicks();
	u32 unpatchable_blocks = 0;
	const auto refuse = [t0, &unpatchable_blocks](const char* why) {
		EECycleRate::TransitionPath path;
		path.patched = false;
		path.reason = why;
		path.ticks = GetCPUTicks() - t0;
		path.blocks_unpatchable = unpatchable_blocks;
		EECycleRate::NoteEePatchPass(path);
		return false;
	};

	// Only the CPU thread executes EE recompiled code — Cpu->Execute() is
	// called from VMManager::Execute() on this thread, MTVU only ever reaches
	// CpuVU1->Execute, and the GS thread runs no guest code at all. That is
	// what makes single-PE cache maintenance sufficient below.
	pxAssertMsg(VMManager::Internal::IsOnCPUThread(),
		"recEeRepatchCycleCharges rewrites live EE code — CPU thread only.");
	// And never from inside a compile: the arena-wide write scopes below would
	// RX-flip an open emit window on their way out, which is the failure
	// recClear documents having hit on iOS Legacy mode.
	pxAssertMsg(!armHasBlock(), "recEeRepatchCycleCharges must not run mid-compile.");

	if (Cpu != &recCpu)
		return refuse("the EE recompiler is not the active provider");

	if (!recPtr)
		return refuse("the EE recompiler has no code cache yet");

	// The remainder the scaler retains between sites in one block widens to
	// & 0xF at +2 and & 0x1F at +3, so above a configured +1 the raw a later
	// site in the same block sees is no longer selector-independent and every
	// recorded raw is simply wrong for the other selectors in the window.
	if (EECycleRate::GetConfigured() > 1)
		return refuse("configured rate above +1 widens the retained remainder");

	// A reset is already queued for the next safe boundary, so repairing the
	// code it is about to throw away is work for nothing.
	if (eeRecNeedsReset)
		return refuse("an EE recompiler reset is already pending");

	s_eeDoomedBlocks.clear();
	u32 orphaned_sites = 0;
	const u32 saved_block_cycles = s_nBlockCycles;
	const char* refused =
		recEePlanArena(s_eeChargeRecords, SysMemory::GetEERec(), new_selector, s_eePatchWritesHot, &orphaned_sites);
	if (!refused)
		refused =
			recEePlanArena(s_eeColdChargeRecords, s_coldBase, new_selector, s_eePatchWritesCold, &orphaned_sites);
	s_nBlockCycles = saved_block_cycles;
	if (refused)
		return refuse(refused);

	std::sort(s_eeDoomedBlocks.begin(), s_eeDoomedBlocks.end());
	s_eeDoomedBlocks.erase(std::unique(s_eeDoomedBlocks.begin(), s_eeDoomedBlocks.end()), s_eeDoomedBlocks.end());
	unpatchable_blocks = static_cast<u32>(s_eeDoomedBlocks.size());

	const u32 live_blocks = recBlocks.size();
	if (s_eeDoomedBlocks.size() * 100 > static_cast<size_t>(live_blocks) * kEeMaxInvalidatedBlockPercent)
	{
		DevCon.WriteLn("EE cycle rate: %zu of %u live blocks cannot be repaired in place, over the %u%% cap — "
		               "resetting instead of patching",
			s_eeDoomedBlocks.size(), live_blocks, kEeMaxInvalidatedBlockPercent);
		return refuse("more unpatchable blocks than the cap allows");
	}

	// One write scope per arena for the whole pass, not one per word.
	// armPatchCodeWord opens its own page-granular scope, which suits a handful
	// of link sites but would be an mprotect pair per word here on iOS Legacy mode.
	//
	// Flipping the whole used arena to RW mid-execute is safe, unlike during a
	// compile: nothing executes EE code between the Begin and the End (this is
	// the CPU thread, running straight-line C), and live return addresses are
	// only returned into after the End restores RX.
	ArmCodePatchFlusher flusher;
	u32 patched_sites = 0;

	const auto write_arena = [&flusher, &patched_sites](std::vector<EePatchWrite>& writes, u8* base, u8* end) {
		if (writes.empty())
			return;

		HostSys::BeginCodeWriteRange(base, static_cast<size_t>(end - base));
		for (const EePatchWrite& w : writes)
		{
			// Aligned 32-bit stores are single-copy atomic on AArch64, so even
			// the hypothetical concurrent reader never sees a torn word.
			std::memcpy(armGetWritableCodePtr(w.site), &w.word, sizeof(w.word));
			flusher.Note(w.site);
			patched_sites++;
		}
		HostSys::EndCodeWriteRange(base, static_cast<size_t>(end - base));
	};

	write_arena(s_eePatchWritesHot, SysMemory::GetEERec(), recPtr);
	write_arena(s_eePatchWritesCold, s_coldBase, s_coldPtr);
	flusher.Finish();

	// What could not be repaired is thrown away one block at a time: reset the
	// LUT entry so the next dispatch recompiles at the new rate, and stamp the
	// redirect stub over the entry so a link site still branching straight into
	// the old code re-dispatches instead. This is what recClear does, minus the
	// metadata erase.
	//
	// After the write scopes, not inside them: Arm64BaseBlocks::Remove-style
	// patching opens its own scope per site, and nesting one inside an open
	// range makes iOS Legacy mode RX-flip a window somebody else still holds.
	u32 invalidated = 0;
	for (const u32 startpc : s_eeDoomedBlocks)
	{
		const auto pos = recBlocks.Index(startpc);
		const BASEBLOCKEX* b = recBlocks[pos];
		if (!b || b->startpc != startpc)
			continue; // the record is stale; its block is already gone

		GETBLOCK(startpc)->SetFnptr((uptr)JITCompile);
		recBlocks.Invalidate(pos);
		invalidated++;
	}

	EECycleRate::TransitionPath path;
	path.patched = true;
	path.reason = "patched in place";
	path.ticks = GetCPUTicks() - t0;
	path.sites = patched_sites;
	path.sites_orphaned = orphaned_sites;
	path.blocks_invalidated = invalidated;
	path.blocks_unpatchable = unpatchable_blocks;
	EECycleRate::NoteEePatchPass(path);
	return true;
}

static void recShutdown()
{
#ifdef PCSX2_RECOMPILER_TESTS
	// The only dump a short run reaches: every reset it saw came before the
	// first block compiled.
	EERecFallback::MaybeLogCop2VuCensus(true);
#endif

	s_eeConstantPool.Destroy();
	recRAMCopy.deallocate();
	recLutReserve_RAM.Free();
	recLutUnmapped.deallocate();

	safe_free(s_pInstCache);
	s_nInstCacheSize = 0;

	recPtr = nullptr;
	recPtrEnd = nullptr;
	s_coldBase = nullptr;
	s_blocksStart = nullptr;
	s_coldPtr = nullptr;
	s_coldPtrEnd = nullptr;
}

RecCrashReport::RecSlices RecCrashReport::EeSlices()
{
	RecSlices slices;
	slices.blocks_start = reinterpret_cast<uptr>(s_blocksStart);
	slices.cold_start = reinterpret_cast<uptr>(s_coldBase);
	// recReserve puts the cold arena's end one slop below the constant pool.
	slices.pool_start = s_coldPtrEnd ? reinterpret_cast<uptr>(s_coldPtrEnd) + _64kb : 0;
	return slices;
}

bool RecCrashReport::FindEeBlock(uptr host_pc, BlockHit* hit)
{
	const BASEBLOCKEX* block = recBlocks.FindByHostPc(host_pc);
	if (!block)
		return false;
	hit->guest_pc = block->startpc;
	hit->guest_words = block->size;
	hit->host_start = block->fnptr;
	hit->host_size = block->x86size;
	return true;
}

void RecCrashReport::EePinnedRegisters(const u64 host_x[31], u64 gpr[32])
{
	for (const EEPinnedGPR& pin : kEEPinTable)
		gpr[pin.gpr] = host_x[pin.host.GetCode()];
}

static void recResetEE()
{
	if (eeCpuExecuting)
	{
		eeRecNeedsReset = true;
		recSafeExitExecution();
		return;
	}

	recResetRaw();
}

static void recStep()
{
}

[[noreturn]] static void recExitExecution()
{
	fastjmp_jmp(&m_SetJmp_StateCheck, 1);
}

static void recSafeExitExecution()
{
	// Callable from ANY thread: the Android pause/stop JNI fires this cross-thread
	// against a running EE (desktop hosts only call it from the CPU thread). The
	// flag is the whole mechanism — recEventTest consumes it at the next event
	// test, at most one scheduler horizon (~an hblank of guest time) away.
	//
	// The x86-inherited accelerants this used to carry were cross-thread poison:
	//
	//  - `cpuRegs.nextEventCycle = 0` raced the pinned cycle delta (RECCYCLE =
	//    cycle - nextEventCycle). A hit landing while the EE was mid-chain made
	//    the next armFlushCycleDelta reconstruct cycle = delta + 0, warping the
	//    EE clock back to near VM birth (observed: -142e9 cycles). Counter
	//    baselines were then "ahead" of cycle, and the old u32 rcntSyncCounter
	//    blowup minted the GoW2 poisoned-savestate scar from exactly this seam.
	//    On x86 the store was safe AND useful — block tails compare cycle
	//    against nextEventCycle in MEMORY, so zeroing it forced the very next
	//    tail into the event test. arm64 tails test the pinned delta's sign, so
	//    here it never even accelerated the exit.
	//
	//  - the iopCycleEE/iopBreak fold raced the IOP timeslice bookkeeping on
	//    the CPU thread. It only ever shaved one IOP slice of exit latency.
	eeRecExitRequested.store(true, std::memory_order_release);
}

static void recCancelInstruction()
{
#ifdef ENABLE_PINE_DEBUGGER
	if (PineCode::Active())
		PineCode::Internal::Cancel();
	PineRetire::Cancel();
#endif
	// The interpreter's version longjmps out of the instruction it is inside;
	// a recompiled block has no such seam. x86 asserts here instead; its only
	// rec-reachable caller is RaiseAddressError, which just logs.
}

// Runs generated code from cpuRegs.pc until something calls recExitExecution;
// fastjmp_set must be armed. DispatcherReg finds a block with an 8-byte load at
// pc * 2 into the page's table, which reads the right entry only when pc is a
// multiple of 4. A jump to an unaligned address stops with pc at that address
// (SetBranchReg), so the entry after it, a Resume, reports the error again.
static void recEnterRecompiledCode()
{
	if (cpuRegs.pc & 3) [[unlikely]]
		recError(kRecErrorUnalignedEntry, 0, 0);
	((void (*)())EnterRecompiledCode)();
}

#ifdef ENABLE_PINE_DEBUGGER
static void clearSlotTranslation()
{
	// A later ordinary entry at either PC must have normal semantics,
	// even when a test or host has retained the surrounding translations.
	if (s_singleUseBlock != UINT32_MAX)
	{
		recClear(s_singleUseBlock, 1);
		s_singleUseBlock = UINT32_MAX;
	}
}
#endif

static void recExecute()
{
	if (eeRecNeedsReset)
	{
		eeRecNeedsReset = false;
		recResetRaw();
	}

#ifdef __APPLE__
	// [iOS] Ensure the JIT region is executable before dispatching. Under the
	// Legacy (mprotect-toggle) W^X mode the region can be left RW by code
	// emission, and the OS can revoke the JIT grant between boots;
	// LegacyEnsureExecutable re-arms the RX protection. No-op on macOS and on
	// the dual-map modes. (Ported from ARMSX2 master's aR5900 recExecute.)
	DarwinMisc::LegacyEnsureExecutable();
#endif

	Console.WriteLn(Color_Green, "EE ARM64: Entering recompiled code (pc=0x%08X)", cpuRegs.pc);

	if (!fastjmp_set(&m_SetJmp_StateCheck))
	{
		eeCpuExecuting = true;
		recEnterRecompiledCode();
	}

	eeCpuExecuting = false;
#ifdef ENABLE_PINE_DEBUGGER
	clearSlotTranslation();
#endif
}

#ifdef PCSX2_RECOMPILER_TESTS
// Harness entry. Not part of R5900cpu; called directly by EeRecTestHarness
// for a bounded number of guest cycles ending at park_pc. Forces
// nextEventCycle = cpuRegs.cycle so iBranchTest at every block tail routes
// through DispatcherEvent (where recEventTest's harnessShouldExit check
// can observe parking-PC arrival or cycle exhaust). Returns the cycle
// delta consumed in this run.
s32 recEeExecuteBlock(s32 cycles, u32 park_pc)
{
	const s32 cap = std::min(cycles, kExecuteBlockSafetyCap);

	g_eeHarnessActive = true;
	g_eeHarnessParkPc = park_pc;
	g_eeHarnessCycleBudget = cap;
	g_eeHarnessCycleStart = cpuRegs.cycle;
	eeRecExitRequested.store(false, std::memory_order_relaxed);

	cpuRegs.nextEventCycle = cpuRegs.cycle + s_harnessEventSpacing;

	if (!fastjmp_set(&m_SetJmp_StateCheck))
	{
		recEnterRecompiledCode();
	}

	g_eeHarnessActive = false;
#ifdef ENABLE_PINE_DEBUGGER
	clearSlotTranslation();
#endif

	return static_cast<s32>(cpuRegs.cycle - g_eeHarnessCycleStart);
}

// The two in-place code region resets, for the pair stack tests: the one a
// fastmem fault thunk requests, which the next event test performs, and the
// one a full cache makes recRecompile perform before it compiles.
void recEeRequestCodeReset()
{
	eeRecNeedsReset = true;
}
void recEeResetAtNextCompile()
{
	s_testResetAtNextCompile = true;
}
void recEeSetHarnessEventSpacing(u32 cycles)
{
	s_harnessEventSpacing = cycles;
}

// Test-harness link introspection. Forwards to Arm64BaseBlocks::IsLinked,
// which walks the link multimap for any patch site within the block
// containing src_pc that targets dst_pc.
bool recEeIsBlockLinked(u32 src_pc, u32 dst_pc)
{
	return recBlocks.IsLinked(src_pc, dst_pc);
}

// SL-1 introspection: the registered back-edge patch site + spill stub of the
// block at pc_query, so tests can assert Remove()'s repoint after a recClear.
bool recEeLoopBackedgeInfo(u32 pc_query, uptr* site, uptr* stub)
{
	BASEBLOCKEX* b = recBlocks.Get(HWADDR(pc_query));
	if (!b || !b->backedge_site)
		return false;
	*site = b->backedge_site;
	*stub = b->backedge_stub;
	return true;
}

// SL-03 introspection: guest-insn size of the compiled block starting at
// pc_query (0 = no block), so tests can assert superblock formation (the
// range spans past a continuation branch) vs termination (it doesn't).
u32 recEeBlockGuestSize(u32 pc_query)
{
	BASEBLOCKEX* b = recBlocks.Get(HWADDR(pc_query));
	return b ? b->size : 0;
}

// The block entry at pc_query as the linker sees it (BASEBLOCKEX fnptr +
// host byte size) plus the LUT dispatch target, so tests can assert that
// the two dispatch routes agree. A mid-compile recClear whose removed-
// straddler extent covers the in-progress startpc can wipe the LUT entry;
// if nothing restores it, the next dispatch recompiles the block a second
// time into the surviving BASEBLOCKEX. Returns false if no entry starts
// exactly at pc_query.
bool recEeBlockHostInfo(u32 pc_query, uptr* fnptr, u32* host_size, uptr* lut_fnptr)
{
	BASEBLOCKEX* b = recBlocks.Get(HWADDR(pc_query));
	if (!b || b->startpc != HWADDR(pc_query))
		return false;
	*fnptr = b->fnptr;
	*host_size = b->x86size;
	*lut_fnptr = GETBLOCK(pc_query)->GetFnptr();
	return true;
}

// Test-harness recLUT coverage introspection: does this guest PC dispatch to
// a real (compile-on-first-hit) LUT page rather than UnmappedRecLUTPage?
// The harness can't execute code from ROM regions (it's hardwired to EE
// RAM), so region-mapping fixes like the ROM2 one (AX-06) are pinned by
// asserting page coverage directly.
bool recEeIsPcMapped(u32 pc_query)
{
	const BASEBLOCK* b = GETBLOCK(pc_query);
	return b && (b->GetFnptr() != (uptr)UnmappedRecLUTPage);
}
#endif

// =====================================================================================================
//  Timeout Loop Speedhack
// =====================================================================================================

// Detects and skips timeout loops like:
//   addiu v0,v0,-1 / nop*N / bne v0,zero,loop / nop
// Instead of spinning, advances the cycle counter and decrements the register.
// Port of x86 skipMPEG_By_Pattern (pcsx2/x86/ix86-32/iR5900.cpp). The IOP FMV
// path's sceMpegIsEnd compiles to the 3-instruction leaf
//     lw  reg, 0x40(a0) ; jr ra ; lw v0, 0(reg)
// When CHECK_SKIPMPEGHACK is on, recognize that signature at a block boundary
// and replace the whole block with "v0 = 1; pc = ra" — telling the game the
// video already finished so the (often unplayable/looping) FMV is skipped.
// Several games hard-depend on this to boot — Katamari (our benchmark) among
// them. Emits a complete self-contained block (like recSkipTimeoutLoop) and
// makes the caller skip normal codegen by returning true. Restores Skip-MPEG
// host hook B4 on arm64 (DT-03); was a silent no-op before this.
static bool skipMPEG_By_Pattern(u32 sPC)
{
	if (!CHECK_SKIPMPEGHACK)
		return false;

	// sceMpegIsEnd: lw reg, 0x40(a0); jr ra; lw v0, 0(reg)
	if ((s_nEndBlock == sPC + 12) && (memRead32(sPC + 4) == 0x03e00008))
	{
		const u32 code = memRead32(sPC);
		const u32 p1 = 0x8c800040;
		const u32 p2 = 0x8c020000 | (code & 0x1f0000) << 5;
		if ((code & 0xffe0ffff) != p1)
			return false;
		if (memRead32(sPC + 8) != p2)
			return false;

		// v0 = 1 (low) / 0 (high); pc = ra.
		armAsm->Mov(RWSCRATCH, 1);
		armStoreEERegPtr(RWSCRATCH, &cpuRegs.GPR.n.v0.UL[0]);
		armStoreEERegPtr(a64::wzr, &cpuRegs.GPR.n.v0.UL[1]);
		armLoadEERegPtr(a64::w0, &cpuRegs.GPR.n.ra.UL[0]);
		armAsm->Str(a64::w0, armCpuRegMem(&cpuRegs.pc));

		// x86 iBranchTest() tail (newpc == 0xffffffff path): commit the block's
		// cycles into the delta, then route to DispatcherEvent if an event is
		// due (delta >= 0), else DispatcherReg to run the block at pc=ra.
		// s_nBlockCycles is still 0 here (no instruction emitted yet) — matches
		// x86, where iBranchTest's scaleblockcycles() also sees a zero count.
		emitCycleUpdateAndEventCheck();
		armEmitJmp(DispatcherReg);

		g_branch = 1;
		pc = s_nEndBlock;
		Console.WriteLn(Color_StrongGreen, "sceMpegIsEnd pattern found! Recompiling skip video fix...");
		return true;
	}
	return false;
}

// Port of x86 recSkipTimeoutLoop().
static bool recSkipTimeoutLoop(s32 reg, bool is_timeout_loop)
{
	if (!EmuConfig.Speedhacks.WaitLoop || !is_timeout_loop)
		return false;

	DevCon.WriteLn("[EE] Skipping timeout loop at 0x%08X -> 0x%08X (reg=%d)",
		s_pCurBlockEx->startpc, s_nEndBlock, reg);

	// Logic: skip the loop by advancing cycles based on the register value.
	// In delta terms (delta = cycle - nextEventCycle; subtract nextEventCycle
	// from every absolute quantity in the x86 original):
	// new_delta = min(reg * 8 + delta, 0)
	// new_reg = reg - (new_delta - delta) / 8
	// if new_reg > 0, jump to dispatcher (an event interrupted the loop)
	// else loop finished, continue at s_nEndBlock

	// if (delta >= 0) goto DispatcherEvent
	armAsm->Cmp(RECCYCLE, 0);
	armEmitCondBranch(a64::ge, DispatcherEvent);

	// w9 = reg value (the decrementing counter). Scratches are w9/x10/w8
	// (reserved — w4-w7 are allocatable and may hold live values in the
	// surrounding EE block). MUST go through the pin helper: the counter can
	// be a pinned GPR (UYA idles on $at; any pinned register can be the
	// counter), and under lazy-dirty the loop's
	// decrements live in the pin while canonical memory is stale — a raw Ldr
	// here read a stale counter and the pin-aware store below then clobbered
	// the real one, collapsing UYA's frame pacing (600 frames in 1s).
	armLoadEERegPtr(a64::w9, &cpuRegs.GPR.r[reg].UL[0]);

	// x10 = reg * 8 + delta (estimated end delta, s64)
	armAsm->Add(a64::x10, RECCYCLE, a64::Operand(a64::x9, a64::LSL, 3));

	// x10 = min(x10, 0) — can't run past the next event
	armAsm->Cmp(a64::x10, 0);
	armAsm->Csel(a64::x10, a64::xzr, a64::x10, a64::gt); // if x10 > 0, clamp to 0

	// w8 = (new_delta - old_delta) >> 3 = iterations consumed (deltas share
	// the same nextEventCycle base, so their difference equals the absolute
	// cycle difference).
	armAsm->Sub(RWSCRATCH, a64::w10, RECCYCLE.W());
	armAsm->Lsr(RWSCRATCH, RWSCRATCH, 3);

	// Commit the new delta into RECCYCLE (no memory store — DispatcherEvent
	// converts and flushes it if we exit there; otherwise the next block-tail
	// event check uses RECCYCLE directly).
	armAsm->Mov(RECCYCLE, a64::x10);

	// reg -= iterations consumed; sign-extend into the 64-bit guest reg
	// (the full UD[0] store covers the UL[0] half).
	armAsm->Sub(a64::w9, a64::w9, RWSCRATCH);
	armAsm->Sxtw(a64::x9, a64::w9);
	armStoreEERegPtr(a64::x9, &cpuRegs.GPR.r[reg].UD[0]);

	// if reg != 0, event interrupted the loop — go to dispatcher. The jump ended in the event the loop was waiting out, so it is a
	// fast-forward as far as the event test is concerned; a loop that ran to its end is not (the clock went by its own cost).
	{
		a64::Label loop_finished;
		armAsm->Cbz(a64::w9, &loop_finished);
		emitNoteFastForward(IopThread::FastForward::TimeoutLoop);
		armEmitJmp(DispatcherEvent);
		armAsm->Bind(&loop_finished);
	}

	// Loop finished — set PC to end of block and dispatch
	armAsm->Mov(RWSCRATCH, s_nEndBlock);
	armAsm->Str(RWSCRATCH, armCpuRegMem(&cpuRegs.pc));
	armEmitJmp(DispatcherReg);

	g_branch = 1;
	pc = s_nEndBlock;

	return true;
}

// =====================================================================================================
//  Main Recompilation Loop
// =====================================================================================================

// Scanner-side decode: is `code` any branch/jump/eret/syscall-class op (a
// block-ender or continuation candidate)? Used to refuse continuation through
// a branch whose delay slot is itself a branch (architecturally-UB shape) —
// those fall back to ending the block, which is today's behavior.
static bool eeScanInsnIsBranchClass(u32 code)
{
	switch (code >> 26)
	{
		case 0: // SPECIAL
		{
			const u32 funct = code & 0x3f;
			return funct == 8 || funct == 9 || funct == 12 || funct == 13; // JR/JALR/SYSCALL/BREAK
		}
		case 1: // REGIMM
		{
			const u32 rt = (code >> 16) & 0x1f;
			return rt < 4 || (rt >= 16 && rt < 20);
		}
		case 2: case 3: // J, JAL
		case 4: case 5: case 6: case 7: // BEQ, BNE, BLEZ, BGTZ
		case 20: case 21: case 22: case 23: // likely forms
			return true;
		case 16: // COP0: BC0x or ERET
			return ((code >> 21) & 0x1f) == 8 ||
				   (((code >> 21) & 0x1f) == 16 && (code & 0x3f) == 24);
		case 17: case 18: // COP1/COP2: BCx
			return ((code >> 21) & 0x1f) == 8;
	}
	return false;
}

// Scanner-side continuation gate for a conditional branch at `i` targeting
// `target`. Forward-only (backward keeps the split/end logic), bounded, and
// refuses a branch-class delay slot.
static bool eeScanContinuable(u32 startpc, u32 i, u32 target, bool di_successor)
{
	// recDI emits its mask update after compiling the successor. Preserve
	// the inline fallthrough so observation cannot bypass that update.
	return (!s_observing || di_successor) && target > i + 4 &&
		   s_numContSites < kMaxContSites &&
		   ((i + 8 - startpc) / 4) < kMaxSuperblockInsns &&
		   !eeScanInsnIsBranchClass(memRead32(i + 4));
}

// A backward-split target that lands exactly on a continuation site's delay
// slot would leave that branch as the last insn of the range with its delay
// slot outside the analyzed block (instinfo overrun, split-pair emission).
// End the block before the branch instead; the split's purpose — making the
// target a block start — is preserved (a block starting at the delay-slot
// address compiles it as a plain instruction, which is the architectural
// meaning of branching into a delay slot).
//
// Degenerate case: the site is the block's FIRST instruction (guest loops
// that re-enter at the head branch's delay slot — e.g. UYA's dcache flush
// routine: `beqz exit; addiu t2,-1; ...; bgtz t2, <the addiu>`). Clamping
// there would yield s_nEndBlock == startpc — a zero-length block whose
// short tail is an unconditional self-linked B with no event check, i.e. a
// hard wedge. Skipping the split is always correct (the target simply gets
// its own block when branched to), so fall back to ending at the branch.
static u32 eeSuperblockClampSplit(u32 startpc, u32 branch_i, u32 target)
{
	for (int k = 0; k < s_numContSites; k++)
	{
		if (target == s_contSitePcs[k] + 4)
		{
			if (s_contSitePcs[k] > startpc)
				return s_contSitePcs[k];
			return branch_i + 8; // degenerate: no split, end at the branch
		}
	}
	return target;
}

#if defined(ENABLE_PINE_DEBUGGER) || defined(ENABLE_QT_DEBUGGER)
static bool NeedsEntryProbe(u32 pc)
{
	// recDI emits its successor recursively before updating the interrupt mask.
	// A probe on that instruction must enter at the start of the pair.
	return memRead32(pc) == 0x42000039 || isBreakpointNeeded(pc) || isMemcheckNeeded(pc);
}

#ifdef ENABLE_PINE_DEBUGGER
static void CheckGuardedBlock(u32 startpc, u32 size)
{
	const u32 actual = cpuRegs.pc;
	cpuRegs.pc = startpc;
	if ((PineCode::Active() && !PineCode::Internal::CheckEntry(startpc, actual, size)) ||
		!PineRetire::CheckDispatch(startpc, size) ||
		(PineStep::Active(BREAKPOINT_EE) && PineStep::Enter(startpc)))
	{
		VMManager::SetPaused(true);
		recExitExecution();
	}
}
#endif

static void CheckBlockDebugStop(u32 pc)
{
	// A direct link can arrive without updating the memory copy of the PC.
	cpuRegs.pc = pc;
	if (!CheckEEDebugStop(pc))
		return;

	VMManager::SetPaused(true);
	recExitExecution();
}
#endif

static void recRecompile(const u32 startpc)
{
	u32 i;

	// Note: startpc=0 is valid (EE RAM address 0). The x86 rec asserts on this
	// but it can legitimately happen during BIOS init (e.g., JR $ra with ra=0).
	// We allow it since address 0 is properly mapped in recLUT.

	if (recPtr >= recPtrEnd || s_coldPtr >= s_coldPtrEnd)
	{
		Console.WriteLn("EE ARM64: cache-full reset trigger — hot used=%zu/%zu cold used=%zu/%zu",
			(size_t)(recPtr - SysMemory::GetEERec()), (size_t)(recPtrEnd - SysMemory::GetEERec()),
			(size_t)(s_coldPtr - s_coldBase), (size_t)(s_coldPtrEnd - s_coldBase));
		eeRecNeedsReset = true;
	}

	// Signal that the ELF entry point is now compiling, so VMManager flips
	// HasBootedELF() and applies the per-game GameDB fixes (both game fixes and
	// GS hardware fixes — e.g. Baldur's Gate: Dark Alliance's textureInsideRT,
	// which fixes the right-half-black menu render). Must fire before the
	// deferred reset below — the hook can change settings and flush the JIT.
	// Mirrors iR5900.cpp's recRecompile.
	if (HWADDR(startpc) == VMManager::Internal::GetCurrentELFEntryPoint())
		VMManager::Internal::EntryPointCompilingOnCPUThread();

#ifdef PCSX2_RECOMPILER_TESTS
	if (s_testResetAtNextCompile)
	{
		s_testResetAtNextCompile = false;
		eeRecNeedsReset = true;
	}
#endif

	if (eeRecNeedsReset)
	{
		eeRecNeedsReset = false;
		recResetRaw();
		s_recompileResetInPlace = true;
	}

	armSetAsmPtr(recPtr, recPtrEnd - recPtr + _64kb, &s_eeConstantPool);
	armStartBlock();
	emitCondVeneers();

	s_pCurBlock = GETBLOCK(startpc);
	pxAssert(s_pCurBlock->GetFnptr() == (uptr)JITCompile || s_pCurBlock->GetFnptr() == (uptr)UnmappedRecLUTPage);

	// armStartBlock() aligned armAsmPtr to 16 bytes, so the actual block
	// code starts at armGetCurrentCodePointer(), not at recPtr. Block
	// linking branches to BASEBLOCKEX::fnptr, so it must be the aligned
	// address — using recPtr instead lands the branch on padding bytes
	// and triggers SIGILL.
	const uptr block_fnptr = (uptr)armGetCurrentCodePointer();

	// New() both creates and re-binds: a startpc whose BASEBLOCKEX survived a
	// straddled recClear is retargeted at the new code rather than left with
	// a stale fnptr. It also publishes the block as the owner of every link
	// site the emission below registers.
	s_pCurBlockEx = recBlocks.New(HWADDR(startpc), block_fnptr);

	g_branch = 0;
	s_blockEndPair = EeBlockEndPair::None;
	s_syscallLanding.reset();
	cop2VfCacheReset();
	cop2ClampConstsInvalidate(); // SL-13: q25/q26 state unknown at block entry

	s_pCurBlock->SetFnptr(block_fnptr);
	s_nBlockCycles = 0;
	R5900::Issue::Reset(s_eeIssue);
	s_eeIssueExitCharged = false;
	s_eeBlockHasFormChange = false; // per-block, so the block counter counts blocks

	// A recompile at a startpc reuses the existing BASEBLOCKEX — drop any
	// stale SL-1 back-edge registration from the previous compile.
	s_pCurBlockEx->backedge_site = 0;
	s_pCurBlockEx->backedge_stub = 0;

	pc = startpc;
	g_cpuHasConstReg = g_cpuFlushedConstReg = 1;
	g_cpuFlushedPC = false;
	g_cpuFlushedCode = false;

	_initArm64GPRregs();
	_initArm64NEONregs();

	// Split at probe sites so a linked entry and a dispatcher entry see the
	// same architectural state. With no probes, emit no extra guest work.
#ifdef ENABLE_PINE_DEBUGGER
	s_stepping = PineStep::Active(BREAKPOINT_EE);
	s_splitting = s_stepping && PineStep::Splitting(BREAKPOINT_EE) && startpc == PineStep::Get().pc;
	s_resumingSlot = s_stepping && PineStep::Continuing(BREAKPOINT_EE) && startpc == PineStep::Get().pc + 4;
	s_suspendArm = false;
	if (s_splitting || s_resumingSlot)
		s_singleUseBlock = startpc;
	const bool guarded = s_stepping || PineRetire::Guarded() || PineCode::Active();
	s_changeWatch = CBreakPoints::GetNumMemchecks() && CBreakPoints::HasPineChanges(BREAKPOINT_EE);
	s_observing = guarded || s_changeWatch || PineRetire::Active() || PineTrace::EEUnfiltered();
	s_transferPc = s_transferWord = s_priorAddiu = 0;
	s_retireAtExit = s_stepping;
#else
	constexpr bool guarded = false;
#endif
#if defined(ENABLE_PINE_DEBUGGER) || defined(ENABLE_QT_DEBUGGER)
	const bool debugging = CBreakPoints::HasAnyPoints();
	const bool has_probe = debugging && NeedsEntryProbe(startpc);
	if (has_probe)
	{
		armFlushCycleDelta();
		armFlushEEGPRPins();
		armAsm->Mov(RWARG1, startpc);
		armEmitCall(reinterpret_cast<const void*>(&CheckBlockDebugStop));
		armReloadEEClobberedPins();
	}
#else
	constexpr bool has_probe = false;
#endif

#ifdef PCSX2_RECOMPILER_TESTS
	// Optional block-entry diagnostic hook (test builds only). Emitted only when
	// g_emit_block_hook is set before recReset; production recompiles emit
	// nothing. Fires on EVERY block entry, including statically-linked ones,
	// because linked branches target block_fnptr — i.e. exactly here. At the
	// prologue all guest state is memory-resident (the allocator was just
	// re-initialized to memory), so the hook's FingerprintCpu() reads correct
	// cpuRegs. We pass startpc as an immediate because cpuRegs.pc is not updated
	// on a static-linked entry, and flush the cycle delta -> cpuRegs.cycle so
	// the hook sees the live cycle. The hook is read-only (no cycle/event
	// mutation) and RECCYCLE (x25) is callee-saved across the C call, so no
	// reload is needed.
	if (ee_divtrace::g_emit_block_hook)
	{
		armFlushCycleDelta();
		armAsm->Mov(RWARG1, startpc);
		armFlushEEGPRPins(); // lazy-dirty seam: the hook READS guest GPR memory
		armEmitCall((void*)ee_divtrace_jit_block_hook);
		// Read-only hook, but the C call clobbers the caller-saved pins and
		// the block body it precedes reads guest state through them.
		armReloadEEClobberedPins();
	}
#endif

	// EELOAD detection + ELF-load hooks (mirrors iR5900.cpp's recRecompile).
	// These compile-time-detected, run-time-emitted calls are how PCSX2 learns
	// which game ELF is booting: eeloadHook() -> ELFLoadingOnCPUThread() sets
	// s_elf_entry_point / CRC, which gates HasBootedELF() and therefore ALL
	// per-game patches, game fixes, GS hardware fixes, widescreen, symbol import
	// and achievements. The emitted calls run at block-execution time; at the
	// prologue all guest state is memory-resident, so no iFlushCall is needed,
	// and the pinned bases (x24/x25) are callee-saved across the C call.
	if (HWADDR(startpc) == EELOAD_START)
	{
		// The EELOAD _start function is the same across all BIOS versions.
		const u32 mainjump = memRead32(EELOAD_START + 0x9c);
		if (mainjump >> 26 == 3) // JAL
			g_eeloadMain = ((EELOAD_START + 0xa0) & 0xf0000000U) | (mainjump << 2 & 0x0fffffffU);
	}

	if (g_eeloadMain && HWADDR(startpc) == HWADDR(g_eeloadMain))
	{
		// eeloadHook can do arbitrary VM work (ELF load, patch/achievement
		// init) that may reschedule nextEventCycle — keep the cycle delta
		// coherent across it. Boot-only path, cost is irrelevant.
		armFlushCycleDelta();
		// lazy-dirty seam: eeloadHook READS $a0/$a1 (argc/argv) from GPR
		// memory, and the full reload below must see flushed memory or it
		// would clobber dirty pins with stale values.
		armFlushEEGPRPins();
		armEmitCall((void*)eeloadHook);
		armReloadCycleDelta();
		armReloadEEGPRPins(); // ELF load / arg injection writes guest GPRs
		if (VMManager::Internal::IsFastBootInProgress())
		{
			// Four known EELOAD versions, identified by the location of the 'jal' to
			// the EELOAD function that calls ExecPS2(). The function itself is at the
			// same address in all BIOSs after v1.00-v1.10.
			const u32 typeAexecjump = memRead32(EELOAD_START + 0x470); // v1.00, v1.01?, v1.10?
			const u32 typeBexecjump = memRead32(EELOAD_START + 0x5B0); // v1.20, v1.50, v1.60 (3000x models)
			const u32 typeCexecjump = memRead32(EELOAD_START + 0x618); // v1.60 (3900x models)
			const u32 typeDexecjump = memRead32(EELOAD_START + 0x600); // v1.70, v1.90, v2.00, v2.20, v2.30
			if ((typeBexecjump >> 26 == 3) || (typeCexecjump >> 26 == 3) || (typeDexecjump >> 26 == 3)) // JAL to 0x822B8
				g_eeloadExec = EELOAD_START + 0x2B8;
			else if (typeAexecjump >> 26 == 3) // JAL to 0x82170
				g_eeloadExec = EELOAD_START + 0x170;
			else // Unexamined BIOS models: 18000, 3500x, 3700x, 5500x, 7900x (and v1.01/v1.10).
				Console.WriteLn("recRecompile: Could not enable launch arguments for fast boot mode; unidentified BIOS version! Please report this to the PCSX2 developers.");
		}
	}

	if (g_eeloadExec && HWADDR(startpc) == HWADDR(g_eeloadExec))
	{
		// Same coherence rationale as the eeloadHook call above.
		armFlushCycleDelta();
		// lazy-dirty seam: the full reload below must not clobber dirty pins
		// with stale memory (eeloadHook2 itself only WRITES $a0/$a1).
		armFlushEEGPRPins();
		armEmitCall((void*)eeloadHook2);
		armReloadCycleDelta();
		armReloadEEGPRPins(); // eeloadHook2 injects launch arguments into GPRs
	}

	// Goemon TLB-cache preload/unload intercept (mirrors x86 iR5900.cpp:2241-2255,
	// dropped-host-hook item B5). PCSX2 precalculates all TLB mappings, but Goemon
	// dynamically remaps; these boot-region PC hooks keep the precalculated cache
	// in sync. The branch-target V2P half is already handled (SetBranchReg / recJ*
	// when GoemonTlbHack is set). pc == startpc here, and the addresses are useg so
	// HWADDR would be a no-op on them — use the raw pc to mirror x86 literally.
	if (EmuConfig.Gamefixes.GoemonTlbHack)
	{
		if (pc == 0x33ad48 || pc == 0x35060c)
		{
			// 0x33ad48 / 0x35060c are the return address of the function (0x356250)
			// that populates the TLB cache.
			armFlushEEClobberedPins(); // lazy-dirty seam: pairs with the reload below
			armEmitCall((void*)GoemonPreloadTlb);
			// TLB-cache population writes no guest GPRs; restore the
			// caller-saved pins the C call clobbered before the block body.
			armReloadEEClobberedPins();
		}
		else if (pc == 0x3563b8)
		{
			// Game unmaps some virtual addresses; a constant address hardcoded into a
			// compiled block would go stale, so force a full rec reset.
			eeRecNeedsReset = true;
			// 0x3563b8 is the start of the function that invalidates a TLB-cache entry;
			// a0 holds the key. $a0 is pinned — read the mirror (authoritative in
			// both pin modes), NOT canonical memory, which is stale under
			// lazy-dirty until the seam flush (and $a0's pin is callee-saved, so
			// no clobber flush ever covers it).
			armLoadEERegPtr(RWARG1, &cpuRegs.GPR.n.a0.UL[0]);
			armFlushEEClobberedPins(); // lazy-dirty seam: pairs with the reload below
			armEmitCall((void*)GoemonUnloadTlb);
			armReloadEEClobberedPins(); // see GoemonPreloadTlb above
		}
	}

	// Scan for block boundary
	i = startpc;
	s_nEndBlock = 0xffffffff;
	s_branchTo = -1;
	s_branchLoopable = false;
	s_numContSites = 0;
#ifdef PCSX2_RECOMPILER_TESTS
	s_curBlockContSites.clear();
#endif

	// Timeout loop detection (matches x86 recSkipTimeoutLoop pattern):
	//   addiu reg,reg,-N / nop*N / bne reg,zero,loop / nop
	s32 timeout_reg = -1;
	bool is_timeout_loop = !has_probe && !s_observing;
	bool timeout_has_bne = false;
#if defined(ENABLE_PINE_DEBUGGER) || defined(ENABLE_QT_DEBUGGER)
	bool follows_di = false;
#else
	constexpr bool follows_di = false;
#endif

#ifdef ENABLE_PINE_DEBUGGER
	if (s_resumingSlot)
	{
		s_nEndBlock = startpc + 4;
		goto StartRecomp;
	}
#endif
	while (1)
	{
		// A continued DI successor still retires at the end of its slot.
		if (s_observing && s_numContSites)
		{
			s_nEndBlock = i;
			break;
		}
		BASEBLOCK* pblock = GETBLOCK(i);
		// A branch must stay with its slot, and DI with its successor.
		if (i != startpc && !follows_di && (guarded || pblock->GetFnptr() != (uptr)JITCompile))
		{
			s_nEndBlock = i;
			break;
		}
		if (i != startpc && !follows_di && (i & 0xffc) == 0)
		{
			s_nEndBlock = i;
			break;
		}
#if defined(ENABLE_PINE_DEBUGGER) || defined(ENABLE_QT_DEBUGGER)
		if (i != startpc && !follows_di && debugging && NeedsEntryProbe(i))
		{
			s_nEndBlock = i;
			break;
		}
#endif

		cpuRegs.code = memRead32(i);
#ifdef ENABLE_PINE_DEBUGGER
		// An observed ordinary access ends its block. A slot already
		// ends at its branch, including a conditional fallthrough.
		if (s_observing && observesAccess(cpuRegs.code))
		{
			s_nEndBlock = i + 4;
			break;
		}
#endif
		const bool di_successor = follows_di;
#if defined(ENABLE_PINE_DEBUGGER) || defined(ENABLE_QT_DEBUGGER)
		follows_di = cpuRegs.code == 0x42000039;
#endif

		// Timeout loop pattern matching
		if (is_timeout_loop)
		{
			if ((cpuRegs.code >> 26) == 8 || (cpuRegs.code >> 26) == 9)
			{
				// addi/addiu — must be first non-nop, decrementing same reg
				if (timeout_reg >= 0 || _Rs_ != _Rt_ || _Imm_ >= 0)
					is_timeout_loop = false;
				else
					timeout_reg = _Rs_;
			}
			else if ((cpuRegs.code >> 26) == 5)
			{
				// bne — must branch back using the timeout reg vs zero
				if (timeout_reg != static_cast<s32>(_Rs_) || _Rt_ != 0 || memRead32(i + 4) != 0)
					is_timeout_loop = false;
				else
					timeout_has_bne = true;
			}
			else if (cpuRegs.code != 0)
			{
				is_timeout_loop = false;
			}
		}

		switch (cpuRegs.code >> 26)
		{
			case 0: // SPECIAL
				if (_Funct_ == 8 || _Funct_ == 9) // JR, JALR
				{
					s_nEndBlock = i + 8;
					goto StartRecomp;
				}
				if (_Funct_ == 12 || _Funct_ == 13) // SYSCALL, BREAK
				{
					s_nEndBlock = i + 4; // no delay slot
					goto StartRecomp;
				}
				break;

			case 1: // REGIMM
				if (_Rt_ < 4 || (_Rt_ >= 16 && _Rt_ < 20))
				{
					// rt 16-19 are the AL link variants — call-shaped tails
					// (SetBranchImmCall), not back-edge candidates.
					// SL-03: forward BLTZ/BGEZ (rt 0/1) become continuation
					// sites — scan on at the fallthrough. Likely + AL forms
					// keep ending the block.
					if (_Rt_ < 2 && eeScanContinuable(startpc, i, _Imm_ * 4 + i + 4, di_successor))
					{
						s_contSitePcs[s_numContSites++] = i;
						i += 8; // skip the delay slot word in the scan
						continue;
					}
					s_branchLoopable = _Rt_ < 4;
					s_branchTo = _Imm_ * 4 + i + 4;
					// Backward branch into the current block: end the block at the
					// target so the loop head becomes its own linkable block.
					// Mirrors x86 iR5900.cpp:2362 and the COP1/COP2 case below.
					if (s_branchTo > startpc && s_branchTo < i)
						s_nEndBlock = eeSuperblockClampSplit(startpc, i, s_branchTo);
					else
					{
						s_nEndBlock = i + 8;
					}
					goto StartRecomp;
				}
				break;

			case 2: case 3: // J, JAL
				s_branchLoopable = (cpuRegs.code >> 26) == 2; // JAL = call tail
				s_branchTo = (_InstrucTarget_ << 2) | ((i + 4) & 0xf0000000);
				s_nEndBlock = i + 8;
				goto StartRecomp;

			case 4: case 5: case 6: case 7: // BEQ, BNE, BLEZ, BGTZ
				// SL-03: forward conditionals become continuation sites — scan
				// on at the fallthrough. BEQ rs==rt is the unconditional-`b`
				// idiom (always taken: everything after is unreachable on the
				// fallthrough) and keeps ending the block.
				if (!((cpuRegs.code >> 26) == 4 && _Rs_ == _Rt_) &&
					eeScanContinuable(startpc, i, _Imm_ * 4 + i + 4, di_successor))
				{
					s_contSitePcs[s_numContSites++] = i;
					i += 8; // skip the delay slot word in the scan
					continue;
				}
				[[fallthrough]];
			case 20: case 21: // BEQL, BNEL
			case 22: case 23: // BLEZL, BGTZL
				s_branchLoopable = true;
				s_branchTo = _Imm_ * 4 + i + 4;
				// Backward branch into the current block: split so the loop head
				// is its own linkable block. Mirrors x86 iR5900.cpp:2387 and
				// the COP1/COP2 case below.
				if (s_branchTo > startpc && s_branchTo < i)
					s_nEndBlock = eeSuperblockClampSplit(startpc, i, s_branchTo);
				else
				{
					s_nEndBlock = i + 8;
				}
				goto StartRecomp;

			case 16: // COP0
				if (_Rs_ == 16 && _Funct_ == 24) // ERET (no delay slot)
				{
					s_nEndBlock = i + 4;
					goto StartRecomp;
				}
				// Fall through: COP0's branch opcodes line up with COP1/COP2's.
				[[fallthrough]];

			case 17: // COP1
			case 18: // COP2
				if (_Rs_ == 8) // BC0/BC1/BC2 F/T/FL/TL
				{
					s_branchLoopable = true;
					s_branchTo = _Imm_ * 4 + i + 4;
					if (s_branchTo > startpc && s_branchTo < i)
						s_nEndBlock = eeSuperblockClampSplit(startpc, i, s_branchTo);
					else
					{
						s_nEndBlock = i + 8;
					}
					goto StartRecomp;
				}
				break;
		}

		i += 4;
	}

StartRecomp:

	// SL-03: a backward-split can truncate s_nEndBlock below already-recorded
	// continuation sites — drop any site whose branch+delay-slot pair no longer
	// fits inside [startpc, s_nEndBlock). (Sites are ascending; the compile
	// loop never reaches a dropped one, but the analysis passes below must not
	// treat it as an exit boundary either.)
	while (s_numContSites > 0 && s_contSitePcs[s_numContSites - 1] + 8 > s_nEndBlock)
		s_numContSites--;

	// A zero-length block would compile to an unconditional self-linked B
	// with no event check (hard wedge) — eeSuperblockClampSplit's degenerate
	// fallback guarantees this can't happen.
	pxAssert(s_nEndBlock > startpc);

#ifdef ENABLE_PINE_DEBUGGER
	if (guarded)
	{
		armFlushCycleDelta();
		armFlushEEGPRPins();
		armAsm->Mov(RWARG1, startpc);
		armAsm->Mov(RWARG2, s_nEndBlock - startpc);
		armEmitCall(reinterpret_cast<const void*>(&CheckGuardedBlock));
		armReloadEEClobberedPins();
	}
#endif

	// Self-modifying code detection: generate inline memory checks for manual blocks.
	const bool is_manual_block = memory_protect_recompiled_code(startpc, (s_nEndBlock - startpc) >> 2);

	// Infinite (wait) loop detection — verbatim port of the x86 hazard
	// tracker (ix86-32/iR5900.cpp:2438-2515), replacing the old all-NOP-only
	// scan (AX-07). The idea: as long as a self-loop doesn't write a register
	// it has already read (registers initialised from constants or memory
	// loads excepted) and uses no instruction that alters machine state
	// beyond registers, every iteration does the same thing — so it can be
	// fast-forwarded to the next event. This admits the shape of real
	// hardware-poll idle loops (lw STATUS; andi/test; beq back), which the
	// NOP-only scan never matched. The last-pair skip (i == s_nEndBlock - 8)
	// excludes the backward branch + its delay slot.
	s_nBlockFF = false;
	const bool site_loop = PineTrace::EEInstructions() && PineTrace::HasEESites(startpc, s_nEndBlock);
	const bool observed_loop = s_observing || has_probe || site_loop;
	if (!observed_loop && s_branchTo == startpc)
	{
		s_nBlockFF = true;

		u32 reads = 0, loads = 1;

		for (i = startpc; i < s_nEndBlock; i += 4)
		{
			if (i == s_nEndBlock - 8)
				continue;
			cpuRegs.code = memRead32(i);
			// nop
			if (cpuRegs.code == 0)
				continue;
			// cache, sync
			else if (_Opcode_ == 057 || (_Opcode_ == 0 && _Funct_ == 017))
				continue;
			// imm arithmetic
			else if ((_Opcode_ & 070) == 010 || (_Opcode_ & 076) == 030)
			{
				if (loads & 1 << _Rs_)
				{
					loads |= 1 << _Rt_;
					continue;
				}
				else
					reads |= 1 << _Rs_;
				if (reads & 1 << _Rt_)
				{
					s_nBlockFF = false;
					break;
				}
			}
			// common register arithmetic instructions
			else if (_Opcode_ == 0 && (_Funct_ & 060) == 040 && (_Funct_ & 076) != 050)
			{
				if (loads & 1 << _Rs_ && loads & 1 << _Rt_)
				{
					loads |= 1 << _Rd_;
					continue;
				}
				else
					reads |= 1 << _Rs_ | 1 << _Rt_;
				if (reads & 1 << _Rd_)
				{
					s_nBlockFF = false;
					break;
				}
			}
			// loads
			else if ((_Opcode_ & 070) == 040 || (_Opcode_ & 076) == 032 || _Opcode_ == 067)
			{
				if (loads & 1 << _Rs_)
				{
					loads |= 1 << _Rt_;
					continue;
				}
				else
					reads |= 1 << _Rs_;
				if (reads & 1 << _Rt_)
				{
					s_nBlockFF = false;
					break;
				}
			}
			// mfc*, cfc*
			else if ((_Opcode_ & 074) == 020 && _Rs_ < 4)
			{
				loads |= 1 << _Rt_;
			}
			else
			{
				s_nBlockFF = false;
				break;
			}
		}
	}
	else
	{
		// A timeout loop must branch back to its own start (a self-loop). If the
		// block's terminating branch targets anywhere else, it is NOT a timeout
		// loop and must be recompiled normally. Mirrors x86 iR5900.cpp:2510-2513.
		// Without this guard, the early-exit `bne reg,zero,<forward>` at the TOP
		// of a counted compute loop gets misdetected as a timeout loop and
		// recSkipTimeoutLoop fast-forwards the counter to 0 while skipping the
		// loop BODY's real work. timeout_has_bne alone is insufficient because it
		// matches the forward early-exit branch without checking the branch target.
		is_timeout_loop = false;
	}

#ifdef PCSX2_RECOMPILER_TESTS
	// Test-harness introspection: the wait-loop detection verdict for the
	// block most recently analysed. The FF fast-forward itself is not
	// observable from the harness (both engines are cycle-budget bounded),
	// so the detector (AX-07) is pinned at this seam.
	g_eeRecLastBlockFF = s_nBlockFF;
#endif

	// Instruction analysis (backward pass)
	{
		EEINST* pcur;

		if (s_nInstCacheSize < (s_nEndBlock - startpc) / 4 + 1)
		{
			free(s_pInstCache);
			s_nInstCacheSize = (s_nEndBlock - startpc) / 4 + 10;
			s_pInstCache = (EEINST*)malloc(sizeof(EEINST) * s_nInstCacheSize);
			pxAssert(s_pInstCache != NULL);
		}

		pcur = s_pInstCache + (s_nEndBlock - startpc) / 4;
		_recClearInst(pcur);
		pcur->info = 0;

		bool has_cop2_instructions = false;
		for (i = s_nEndBlock; i > startpc; i -= 4)
		{
			cpuRegs.code = memRead32(i - 4);
			// SL-03: at a continuation site the taken path leaves the block
			// after the delay slot — merge "everything live" (the block-end
			// init state) into the out-state of both the branch and its delay
			// slot so no dead-value assumption crosses the side exit. This is
			// exactly today's block-end conservatism at the former boundary.
			if (recSuperblockLivenessBarrier(i - 4))
			{
				memset(pcur->regs, EEINST_LIVE, sizeof(pcur->regs));
				memset(pcur->fpuregs, EEINST_LIVE, sizeof(pcur->fpuregs));
				memset(pcur->vfregs, EEINST_LIVE, sizeof(pcur->vfregs));
				memset(pcur->viregs, EEINST_LIVE, sizeof(pcur->viregs));
			}
			pcur[-1] = pcur[0];
			recBackpropBSC(cpuRegs.code, pcur - 1, pcur);
			pcur--;

			has_cop2_instructions |= (_Opcode_ == 022 || _Opcode_ == 066 || _Opcode_ == 076);
		}

		// Run COP2 analysis passes — sets EEINST_COP2_SYNC_VU0/FINISH_VU0 flags
		// for conditional VU0 synchronization in transfer ops.
		// SL-03: run per segment, delimited at continuation sites. Both passes
		// defer commits forward (flag-hack elision, micro-finish placement); a
		// deferral must not cross a side exit that can escape before the
		// superseding instruction executes. Per-segment == today's per-block
		// semantics at each former boundary.
		if (has_cop2_instructions)
		{
			u32 seg_start = startpc;
			for (int k = 0; k <= s_numContSites; k++)
			{
				const u32 seg_end = (k < s_numContSites) ? (s_contSitePcs[k] + 8) : s_nEndBlock;
				if (seg_end <= seg_start)
					continue;
				EEINST* const seg_inst = s_pInstCache + 1 + (seg_start - startpc) / 4;
				R5900::COP2MicroFinishPass().Run(seg_start, seg_end, seg_inst);

				if (EmuConfig.Speedhacks.vuFlagHack)
					R5900::COP2FlagHackPass().Run(seg_start, seg_end, seg_inst);

				seg_start = seg_end;
			}
		}
	}

	// Try timeout loop speedhack — if detected, skip normal codegen
	// Timer-poll loops (mfc0 Count / subu / sltu / bne) are NOT skipped because
	// they need to wait for a specific elapsed time — the correct fix is native codegen.
	// Require timeout_reg >= 0 (actually found an addiu) to avoid matching all-nop blocks
	// Skip-MPEG speedhack fires first (short-circuits the timeout-loop check, as
	// in x86); both emit a complete self-contained block + set g_branch/pc.
	const bool doRecompilation = (site_loop || !skipMPEG_By_Pattern(startpc)) &&
		!recSkipTimeoutLoop(timeout_reg, !site_loop && is_timeout_loop && timeout_reg >= 0 && timeout_has_bne);

	// Code generation (forward pass)
	if (doRecompilation)
	{
		g_pCurInstInfo = s_pInstCache;
		// Sweep any LDL/LDR fusion residue from an aborted prior compile (the
		// per-pair gate otherwise guarantees same-block consume).
		g_eeUnalignedFused = false;
		g_eeShiftPairPc = ~0u;
		// SL-03: sweep side-exit residue the same way (recEmitPendingSideExits
		// drains the list on every completed compile).
		s_numSideExits = 0;
		s_coldIslands.clear();

		// SL-1 candidacy: a resident self-loop is a block whose terminal branch
		// targets its own startpc. Wait-loop-FF blocks keep the fast-forward
		// tail; manual/SMC blocks are excluded (the entry check must run per
		// iteration). Pin the most-used guest GPRs in a preheader and bind the
		// loop-top label after it — see the SL-1 comment block above
		// SetBranchBackedge for the full contract.
		s_loopResident = false;
		s_loopBackedgeEmitted = false;
		if (!observed_loop && s_branchLoopable && s_branchTo == startpc && !s_nBlockFF && !is_manual_block)
		{
			const int ninsts = static_cast<int>((s_nEndBlock - startpc) / 4);
			int uses[32] = {};
			for (int k = 1; k <= ninsts; k++)
				for (int r = 1; r < 32; r++)
					if (s_pInstCache[k].regs[r] & EEINST_USED)
						uses[r]++;

			struct LoopCand
			{
				int reg;
				int uses;
			};
			LoopCand cands[32];
			int ncand = 0;
			for (int r = 1; r < 32; r++)
			{
				// Pin-table guest regs already live in dedicated mirrors and
				// must never get a scalar allocator home (GE-M2 I1).
				if (uses[r] > 0 && !armEEPinForGPR(r))
					cands[ncand++] = {r, uses[r]};
			}
			std::sort(cands, cands + ncand,
				[](const LoopCand& a, const LoopCand& b) { return a.uses > b.uses; });

			// Leave ≥2 pool regs unpinned for temps/FPRC churn; eviction of a
			// pin is legal anyway (reconcile restores), this just keeps the
			// common body allocation off the pins.
			// A zero-pin candidate (loop-live set entirely pin-table regs) still
			// activates: S0 = empty allocator is valid, and the back-edge still
			// drops the pc-store + link hop.
			constexpr int kMaxLoopPins = 5;
			const int npins = std::min(ncand, kMaxLoopPins);
			for (int k = 0; k < npins; k++)
			{
				// MODE_WRITE up front pessimizes the dirty bit: the loop-top
				// snapshot must claim dirty ⊇ any runtime dirty, or a body-
				// emitted eviction could drop a previous iteration's write.
				const int host = _allocArm64GPR(ARM64TYPE_GPR, cands[k].reg, MODE_READ | MODE_WRITE);
				arm64gprs[host].looppin = 1;
			}
			_clearNeededArm64GPRregs();
			std::memcpy(s_loopEntryState, arm64gprs, sizeof(arm64gprs));
			s_loopTopPc = startpc;
			s_loopTopLabel = std::make_unique<a64::Label>();
			armAsm->Bind(s_loopTopLabel.get());
			s_loopResident = true;
		}

#ifdef ENABLE_PINE_DEBUGGER
		if (s_resumingSlot)
		{
			// Reuse normal delayed instruction emission, including the
			// branch-delay fault bracket and the pair's single cycle charge.
			s_eeIssue = s_slotIssue;
			s_nBlockCycles = s_slotCycles;
			recompileNextInstruction(true, false);
			SetBranchImm(PineStep::Successor());
		}
		else
#endif
		{
			while (!g_branch && pc < s_nEndBlock)
				recompileNextInstruction(false, false);
		}

		s_loopResident = false;
	}

	pxAssert((pc - startpc) >> 2 <= 0xffff);
#ifdef PCSX2_RECOMPILER_TESTS
	s_blockContSites[HWADDR(startpc)] = s_curBlockContSites;
#endif
	s_pCurBlockEx->size = (pc - startpc) >> 2;

	// High-water mark of any compiled block's guest extent, for the
	// stale-overlap walk's scan-back bound below. Reset with the block array.
	s_maxBlockBytes = std::max(s_maxBlockBytes, pc - startpc);

	if (!(pc & 0x10000000))
		maxrecmem = std::max((pc & ~0xa0000000), maxrecmem);

	// Stale-overlap walk + snapshot (x86 iR5900.cpp:2636-2661, GE-18). Walk
	// OLDER blocks overlapping [startpc, pc) and memcmp each one's recRAMCopy
	// snapshot — taken when THAT block compiled — against live memory. A
	// mismatch means the old block went stale through a write no protection
	// path caught (raw host pokes, protection-bypassing writes); recClear the
	// range so it recompiles. recClear skips s_pCurBlockEx (in-progress), so
	// the re-Get below always finds it. The original port compared the NEW
	// block's not-yet-snapshotted (zeroed) region instead — every compile
	// mismatched and recompile-looped — which is why this was disabled; the
	// old-block-region compare is the correct x86 semantics
	// (OverlapWalkIgnoresUnmodifiedNeighbors pins the no-false-positive side).
	if (HWADDR(pc) <= Ps2MemSize::ExposedRam)
	{
		auto pos = recBlocks.AtOrBefore(HWADDR(pc) - 4);
		for (; const BASEBLOCKEX* oldBlock = recBlocks[pos]; pos = recBlocks.Previous(pos))
		{
			if (oldBlock == s_pCurBlockEx)
				continue;
			if (oldBlock->startpc >= HWADDR(pc))
				continue;
			// recBlocks is ordered by startpc, NOT by end address: a block
			// starting lower can be longer and still reach us, jumping clean
			// over a short one between it and [startpc, pc). So one
			// non-overlapping neighbour is no proof the blocks below it miss
			// too — skip it, and only stop once even the longest block ever
			// compiled could not span the gap. (Upstream x86 breaks here —
			// iR5900.cpp:2688 — and silently skips the stale block below.)
			if (oldBlock->startpc + s_maxBlockBytes <= HWADDR(startpc))
				break;
			if ((oldBlock->startpc + oldBlock->size * 4) <= HWADDR(startpc))
				continue;

			// recRAMCopy is a byte array covering guest main RAM 1:1 — index
			// it by guest address. Do NOT reintroduce the `/ 4` upstream x86
			// still carries (iR5900.cpp:2691/2701): it dates from when
			// recRAMCopy was u32* (dropped in 2010), and it packs the
			// snapshots 4:1 so overlapping blocks overwrite each other's and
			// the compare never matches — each then recClears the other
			// forever. Clamp keeps a block straddling the top of RAM in bounds.
			const u32 cmplen = std::min<u32>(oldBlock->size * 4,
				Ps2MemSize::ExposedRam - oldBlock->startpc);
			if (memcmp(&recRAMCopy[oldBlock->startpc], PSM(oldBlock->startpc), cmplen))
			{
				recClear(startpc, (pc - startpc) / 4);
				s_pCurBlockEx = recBlocks.Get(HWADDR(startpc));
				pxAssert(s_pCurBlockEx && s_pCurBlockEx->startpc == HWADDR(startpc));
				break;
			}
		}

		memcpy(&recRAMCopy[HWADDR(startpc)], PSM(startpc), pc - startpc);
	}

	if (g_branch == 2)
	{
		// Branch taken — flush and dispatch. recBranchCall already accumulated
		// any pre-call cycles into RECCYCLE and re-derived it after the C
		// call, so what is left is the sub-cycle remainder. The scaler floors
		// a charge at 1, which here would charge the block a cycle the
		// interpreter does not, so a remainder under a cycle is not charged.
		// A block ended by a forced event test (an EE timer read) charges its
		// cut here; one ended by an interpreter call charged it there.
		recEeIssueChargeCut(pc);
		iFlushCall(FLUSH_EVERYTHING);
		emitBlockEndPairBeforeEventCheck();

		if (s_nBlockCycles < 8)
		{
			s_nBlockCycles = 0;
#ifdef ENABLE_PINE_DEBUGGER
			emitRetirementCheck();
#endif
			armAsm->Cmp(RECCYCLE, 0);
			emitDispatcherCondBranch(a64::ge, DispatcherEvent, s_condVeneerEvent);
		}
		else
			emitCycleUpdateAndEventCheck();

		emitBlockEndPairAfterEventCheck();
	}
	else
	{
		if (g_branch)
		{
			// g_branch == 1: block ended with a branch instruction.
			// pc may not equal s_nEndBlock for branch-likely instructions
			// where the not-taken path skips the delay slot.
		}
		else
		{
			// Non-branch block end (split / page boundary / cycle cap).
			// Mirrors x86 iR5900.cpp:2680-2698:
			//   long block  (>6 insns): SetBranchImm(pc)         — event check + static-linked B
			//   short block (≤6 insns): flush + pc + cycle + bare static-linked B
			// Short blocks skip the event check entirely; a few-insn block can't
			// have advanced cycles far enough to cross an event boundary, so the
			// load+cmp+B.ge is dead-weight code per block tail.
			if (pc != s_nEndBlock)
				Console.Error("EE ARM64: Block end mismatch! startpc=0x%08X pc=0x%08X s_nEndBlock=0x%08X", startpc, pc, s_nEndBlock);
			pxAssert(pc == s_nEndBlock);

			recEeIssueChargeCut(pc);
			const int numinsts = (pc - startpc) / 4;
			if (s_retireAtExit || numinsts > 6)
			{
				SetBranchImm(pc);
			}
			else
			{
				iFlushCall(FLUSH_EVERYTHING);

				armAsm->Mov(RWSCRATCH, pc);
				armAsm->Str(RWSCRATCH, armCpuRegMem(&cpuRegs.pc));

				u32 cycles = scaleblockcycles_clear(EeChargeForm::AddImm12);
				if (cycles != 0)
					armAsm->Add(RECCYCLE, RECCYCLE, cycles);
				recEeNoteChargeSite(EeChargeSite::ShortBlockTail);

				a64::SingleEmissionCheckScope guard(armAsm);
				u8* patch_site = armGetCurrentCodePointer();
				armAsm->b(int64_t{0}); // placeholder; recBlocks.Link will overwrite
				recBlocks.Link(HWADDR(pc), patch_site);
			}
		}
	}

	// SL-03/SL-10: the taken side exits' in-block footprint — one far-B island
	// each after the tail (mainline pc is dead — size and recRAMCopy
	// bookkeeping ran on it above). The bodies outline into the cold arena
	// below, after the hot block finalizes.
	recEmitSideExitIslands();

	pxAssert(armGetCurrentCodePointer() < SysMemory::GetEERecEnd());

	// Size is from the aligned block_fnptr, not the pre-alignment recPtr —
	// keeps Perf::ee.RegisterPC consistent with the linker's view of the block.
	s_pCurBlockEx->x86size = static_cast<u32>((uptr)armGetCurrentCodePointer() - s_pCurBlockEx->fnptr);

	Perf::ee.RegisterPC((void*)s_pCurBlockEx->fnptr, s_pCurBlockEx->x86size, s_pCurBlockEx->startpc);

	recPtr = armEndBlock();

	// SL-10: outline the side-exit bodies into the cold arena and patch the
	// islands. Runs as its own emission session so the bodies land outside
	// the hot compile-order stream.
	recEmitColdSideExits();

	pxAssert((g_cpuHasConstReg & g_cpuFlushedConstReg) == g_cpuHasConstReg);

	s_pCurBlock = NULL;
	s_pCurBlockEx = NULL;
}

// =====================================================================================================
//  Thunk helpers for fastmem backpatching
// =====================================================================================================

u8* recBeginThunk()
{
	// Check for recompiler cache overflow
	if (recPtr >= recPtrEnd)
		eeRecNeedsReset = true;

	// Set up assembler to emit thunk code at the current recompiler pointer.
	// No constant pool needed for thunks (they're small and self-contained).
	armSetAsmPtr(recPtr, recPtrEnd - recPtr + _64kb, nullptr);
	u8* aligned = armStartBlock();

	// Return the aligned address where code actually starts, not recPtr.
	// armStartBlock() aligns to 16 bytes — branching to recPtr would hit padding.
	return aligned;
}

u8* recEndThunk()
{
	recPtr = armEndBlock();
	pxAssert(recPtr < SysMemory::GetEERecEnd());
	return recPtr;
}

// =====================================================================================================
//  R5900cpu struct — public interface
// =====================================================================================================

R5900cpu recCpu = {
	recReserve,
	recShutdown,
	recResetEE,
	recStep,
	recExecute,
	recSafeExitExecution,
	recCancelInstruction,
	recClear,
};
