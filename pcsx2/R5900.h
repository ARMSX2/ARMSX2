// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "EeFpuFormat.h"
#include "IopThread/IopThreadMode.h"

#include "common/Pcsx2Defs.h"

#include <array>

// --------------------------------------------------------------------------------------
//  EE Bios function name tables.
// --------------------------------------------------------------------------------------
namespace R5900 {
extern const char* const bios[256];
}

extern s32 EEsCycle;
extern u64 EEoCycle;

union GPR_reg {   // Declare union type GPR register
	u128 UQ;
	s128 SQ;
	u64 UD[2];      //128 bits
	s64 SD[2];
	u32 UL[4];
	s32 SL[4];
	u16 US[8];
	s16 SS[8];
	u8  UC[16];
	s8  SC[16];
};

union GPRregs {
	struct {
		GPR_reg r0, at, v0, v1, a0, a1, a2, a3,
				t0, t1, t2, t3, t4, t5, t6, t7,
				s0, s1, s2, s3, s4, s5, s6, s7,
				t8, t9, k0, k1, gp, sp, s8, ra;
	} n;
	GPR_reg r[32];
};

union PERFregs {
	struct
	{
		union
		{
			struct
			{
				u32 pad0:1;			// LSB should always be zero (or undefined)
				u32 EXL0:1;			// enable PCR0 during Level 1 exception handling
				u32 K0:1;			// enable PCR0 during Kernel Mode execution
				u32 S0:1;			// enable PCR0 during Supervisor mode execution
				u32 U0:1;			// enable PCR0 during User-mode execution
				u32 Event0:5;		// PCR0 event counter (all values except 1 ignored at this time)

				u32 pad1:1;			// more zero/undefined padding [bit 10]

				u32 EXL1:1;			// enable PCR1 during Level 1 exception handling
				u32 K1:1;			// enable PCR1 during Kernel Mode execution
				u32 S1:1;			// enable PCR1 during Supervisor mode execution
				u32 U1:1;			// enable PCR1 during User-mode execution
				u32 Event1:5;		// PCR1 event counter (all values except 1 ignored at this time)

				u32 Reserved:11;
				u32 CTE:1;			// Counter enable bit, no counting if set to zero.
			} b;

			u32 val;
		} pccr;

		u32 pcr0, pcr1, pad;
	} n;
	u32 r[4];
};

union CP0regs {
	struct {
		u32	Index,    Random,    EntryLo0,  EntryLo1,
			Context,  PageMask,  Wired,     Reserved0,
			BadVAddr, Count,     EntryHi,   Compare;
		union {
			struct {
				u32 IE:1;		// Bit 0: Interrupt Enable flag.
				u32 EXL:1;		// Bit 1: Exception Level, set on any exception not covered by ERL.
				u32 ERL:1;		// Bit 2: Error level, set on Resetm NMI, perf/debug exceptions.
				u32 KSU:2;		// Bits 3-4: Kernel [clear] / Supervisor [set] mode
				u32 unused0:3;
				u32 IM:8;		// Bits 10-15: Interrupt mask (bits 12,13,14 are unused)
				u32 EIE:1;		// Bit 16: IE bit enabler.  When cleared, ints are disabled regardless of IE status.
				u32 _EDI:1;		// Bit 17: Interrupt Enable (set enables ints in all modes, clear enables ints in kernel mode only)
				u32 CH:1;		// Bit 18: Status of most recent cache instruction (set for hit, clear for miss)
				u32 unused1:3;
				u32 BEV:1;		// Bit 22: if set, use bootstrap for TLB/general exceptions
				u32 DEV:1;		// Bit 23: if set, use bootstrap for perf/debug exceptions
				u32 unused2:2;
				u32 FR:1;		// (?)
				u32 unused3:1;
				u32 CU:4;		// Bits 28-31: Co-processor Usable flag
			} b;
			u32 val;
		} Status;
		u32   Cause,    EPC,       PRid,
			Config,   LLAddr,    WatchLO,   WatchHI,
			XContext, Reserved1, Reserved2, Debug,
			DEPC,     PerfCnt,   ErrCtl,    CacheErr,
			TagLo,    TagHi,     ErrorEPC,  DESAVE;
	} n;
	u32 r[32];
};

struct cpuRegisters {
	GPRregs GPR;		// GPR regs
	// NOTE: don't change order since recompiler uses it
	GPR_reg HI;
	GPR_reg LO;			// hi & log 128bit wide
	CP0regs CP0;		// is COP0 32bit?
	u32 sa;				// shift amount (32bit), needs to be 16 byte aligned
	u32 IsDelaySlot;	// set true when the current instruction is a delay slot.
	u32 pc;				// Program counter, when changing offset in struct, check iR5900-X.S to make sure offset is correct
	u32 code;			// current instruction
	PERFregs PERF;
	u32 eCycle[32];
	u64 sCycle[32];		// for internal counters
	u64 cycle;			// calculate cpucycles..
	u32 interrupt;
	int branch;
	int opmode;			// operating mode
	u32 tempcycles;
	u32 dmastall;
	u32 pcWriteback;

	// if cpuRegs.cycle is greater than this cycle, should check cpuEventTest for updates
	u64 nextEventCycle;
	u64 lastEventCycle;
	u64 lastCOP0Cycle;
	u64 lastPERFCycle[2];
};

// used for optimization
union GPR_reg64 {
	u64 UD[1];      //64 bits
	s64 SD[1];
	u32 UL[2];
	s32 SL[2];
	u16 US[4];
	s16 SS[4];
	u8  UC[8];
	s8  SC[8];
};

/*	One EE FPR. The architectural register is 32 bits and the slot is 64: read
	the word through Word(), write it through SetWord(). From eeClampMode 3 up a
	slot holds the relocation of EeFpuFormat.h, below that the word in its low
	half.
*/
union FPRreg {
	double d;
	u64 UD;

	u32 Word() const { return g_eeFprSlotsRelocated ? eeFprNarrowBits(UD) : static_cast<u32>(UD); }
	void SetWord(u32 word) { UD = g_eeFprSlotsRelocated ? eeFprWidenBits(word) : word; }
};

struct fpuRegisters {
	FPRreg fpr[32];		// 32 floating point registers
	u32 fprc[32];		// 32bit floating point control registers
	FPRreg ACC;			// accumulator
	u32 ACCflag;        // an internal accumulator overflow flag
};

/*	The FPU block as savestates carry it. The format is shared with upstream
	and does not move.
*/
struct fpuRegistersWire {
	u32 fpr[32];
	u32 fprc[32];
	u32 ACC;
	u32 ACCflag;
};
static_assert(sizeof(fpuRegistersWire) == 264, "the savestate FPU block is 264 bytes");

union PageMask_t
{
	struct
	{
		u32 : 13;
		u32 Mask : 12;
		u32 : 7;
	};
	u32 UL;
};

union EntryHi_t
{
	struct
	{
		u32 ASID:8;
		u32 : 5;
		u32 VPN2:19;
	};
	u32 UL;
};

union EntryLo_t
{
	struct
	{
		u32 G:1;
		u32 V:1;
		u32 D:1;
		u32 C:3;
		u32 PFN:20;
		u32 : 5;
		u32 S : 1; // Only used in EntryLo0
	};
	u32 UL;

	constexpr bool isCached() const { return C == 0x3; }
	constexpr bool isValidCacheMode() const { return C == 0x2 || C == 0x3 || C == 0x7; }
};

struct tlbs
{
	PageMask_t PageMask;
	EntryHi_t EntryHi;
	EntryLo_t EntryLo0;
	EntryLo_t EntryLo1;

	// (((cpuRegs.CP0.n.EntryLo0 >> 6) & 0xFFFFF) & (~tlb[i].Mask())) << 12;
	constexpr u32 PFN0() const { return (EntryLo0.PFN & ~Mask()) << 12; }
	constexpr u32 PFN1() const { return (EntryLo1.PFN & ~Mask()) << 12; }
	constexpr u32 VPN2() const {return ((EntryHi.VPN2) & (~Mask())) << 13; }
	constexpr u32 Mask() const { return PageMask.Mask; }
	constexpr bool isGlobal() const { return EntryLo0.G && EntryLo1.G; }
	constexpr bool isSPR() const { return EntryLo0.S; }

	constexpr bool operator==(const tlbs& other) const
	{
		return PageMask.UL == other.PageMask.UL &&
			   EntryHi.UL == other.EntryHi.UL &&
			   EntryLo0.UL == other.EntryLo0.UL &&
			   EntryLo1.UL == other.EntryLo1.UL;
	}
};

#ifndef _PC_

////////////////////////////////////////////////////////////////////
// R5900 Instruction Macros

#define _PC_       cpuRegs.pc       // The next PC to be executed - only used in this header and R3000A.h

#define _Funct_          ((cpuRegs.code      ) & 0x3F)  // The funct part of the instruction register
#define _Rd_             ((cpuRegs.code >> 11) & 0x1F)  // The rd part of the instruction register
#define _Rt_             ((cpuRegs.code >> 16) & 0x1F)  // The rt part of the instruction register
#define _Rs_             ((cpuRegs.code >> 21) & 0x1F)  // The rs part of the instruction register
#define _Sa_             ((cpuRegs.code >>  6) & 0x1F)  // The sa part of the instruction register
#define _Im_             ((u16)cpuRegs.code) // The immediate part of the instruction register
#define _InstrucTarget_  (cpuRegs.code & 0x03ffffff)    // The target part of the instruction register

#define _Imm_	((s16)cpuRegs.code) // sign-extended immediate
#define _ImmU_	(cpuRegs.code&0xffff) // zero-extended immediate
#define _ImmSB_	(cpuRegs.code&0x8000) // gets the sign-bit of the immediate value

#define _Opcode_ (cpuRegs.code >> 26 )

#define _JumpTarget_     ((_InstrucTarget_ << 2) + (_PC_ & 0xf0000000))   // Calculates the target during a jump instruction
#define _BranchTarget_   (((s32)(s16)_Im_ * 4) + _PC_)                 // Calculates the target during a branch instruction
#define _TrapCode_       ((u16)cpuRegs.code >> 6)	// error code for non-immediate trap instructions.

#define _SetLink(x)     (cpuRegs.GPR.r[x].UD[0] = _PC_ + 4)       // Sets the return address in the link register

#endif

// COP2 macro-mode rec constants + scratch (arm64 EE recompiler; emitters in
// iCOP2-arm64.cpp). Rec-private, NOT savestate-serialized; the constant
// entries are (re)written by cop2RecWritePackConstants() at every
// recResetRaw. denormStatusFlag is the divide-unit ops' per-op scratch:
// re-seeded from VU0.VI[REG_STATUS_FLAG] by each of them before it is read.
struct EeCop2RecState
{
	alignas(16) s8 guardShift[32];    // shift counts by exponent difference
	alignas(16) u32 destMasks[16][4]; // per-XYZW lane-select masks (lane = ~0 if written)
	alignas(16) u16 clipWeights[8];   // VCLIP per-comparison clip-bit weights
	alignas(16) u32 deficitPark[4];   // multiply-deficit scratch (block-transient)
	alignas(16) u32 bandFs[4];        // short-tail band operands and product
	alignas(16) u32 bandFt[4];        // (block-transient)
	alignas(16) u32 bandProduct[4];
	alignas(16) u16 flagNibbleMask[8];    // MAC nibbles, twice (COP2 flag run close)
	alignas(16) u16 flagNibbleWeights[8]; // their STATUS bits: current, then sticky
	u32 denormStatusFlag;             // denormalized status-flag scratch
	alignas(8) float mulScale[2];      // Exact multiply's two perturbations
};

struct cpuRegistersPack
{
	alignas(16) cpuRegisters cpuRegs;
	alignas(16) fpuRegisters fpuRegs;

	// The arm64 EE recompiler's call pairs live on the host stack of the thread
	// running it (see the call-pair notes in iR5900-arm64.cpp). These two
	// fields bound that stack: eeHostStackBase is the address of the sentinel
	// pair at its base, eeHostStackLimit the lowest stack pointer the event
	// stub accepts before it empties the stack. Both are written on every
	// entry into recompiled code. Not savestate state. x86 builds carry the
	// bytes and never touch them.
	alignas(16) u64 eeHostStackBase;
	u64 eeHostStackLimit;

	// COP2 macro-mode constants/scratch — in the pack for the same reason as
	// the host stack fields: one [RSTATE, #imm] instruction per access from
	// emitted code, instead of a 3-insn absolute-address materialization per
	// use (the JIT cache is too far from the data segment for adrp to reach).
	// x86 builds carry the bytes and never touch them.
	alignas(16) EeCop2RecState cop2Rec;

	// {0,1,...,15}. QFSRV's TBL index is this ramp plus a broadcast sa, and
	// it is here rather than in a literal for the same reason as the block
	// above: one load against RSTATE instead of a per-site literal.
	alignas(16) u8 byteRamp[16];
};

alignas(16) extern cpuRegistersPack _cpuRegistersPack;
alignas(16) extern tlbs tlb[48];

struct cachedTlbs_t
{
	u32 count;

	alignas(16) std::array<u32, 48> PageMasks;
	alignas(16) std::array<u32, 48> PFN1s;
	alignas(16) std::array<u32, 48> CacheEnabled1;
	alignas(16) std::array<u32, 48> PFN0s;
	alignas(16) std::array<u32, 48> CacheEnabled0;
};

extern cachedTlbs_t cachedTlbs;

static cpuRegisters& cpuRegs = _cpuRegistersPack.cpuRegs;
static fpuRegisters& fpuRegs = _cpuRegistersPack.fpuRegs;

static __fi void fpuRegsToWire(fpuRegistersWire& wire)
{
	for (int i = 0; i < 32; i++)
	{
		wire.fpr[i] = fpuRegs.fpr[i].Word();
		wire.fprc[i] = fpuRegs.fprc[i];
	}
	wire.ACC = fpuRegs.ACC.Word();
	wire.ACCflag = fpuRegs.ACCflag;
}

static __fi void fpuRegsFromWire(const fpuRegistersWire& wire)
{
	for (int i = 0; i < 32; i++)
	{
		// Whole slot, so no upper half survives from the previous state.
		fpuRegs.fpr[i].SetWord(wire.fpr[i]);
		fpuRegs.fprc[i] = wire.fprc[i];
	}
	fpuRegs.ACC.SetWord(wire.ACC);
	fpuRegs.ACCflag = wire.ACCflag;
}

extern bool eeEventTestIsActive;

// Set when the EE's clock was jumped to its next event because the guest was waiting: the recompiler's wait loop and timeout
// loop skips (SetBranchImm, recSkipTimeoutLoop) and the interpreter's wait loop skip. The bits are IopThread::FastForward
// (IopThreadMode.h). The skip writes it and the next event test, which is the one the jump ends in, takes it (reads and clears
// it). The IOP thread's late-reply statistics use it to know the EE was idle (IopThread::Thread::NoteEventTest).
extern u8 eeFastForwardKind;

void intUpdateCPUCycles();
void intEventTest();
bool intPrepareWord(u32 addr);
void intCompleteWord(u32 loaded);
void intSetBranch();

// This is a special form of the interpreter's doBranch that is run from various
// parts of the Recs (namely COP0's branch codes and stuff).
void intDoBranch(u32 target);

// The interpreter's issue-model path (R5900IssueModel.h) ends: charge its exit
// and start a new one. A branch-likely not taken leaves before its delay slot;
// an exception or ERET leaves without a branch.
void intIssueLikelyNotTaken();
void intIssuePathBreak();

#ifdef PCSX2_RECOMPILER_TESTS
// Arms intJmpBuf and runs the production EE interpreter loop (execEEBlock +
// execI fallback) until cpuRegs.pc == park_pc or max_iters loop iterations.
u64 intEeExecuteCachedForTest(u32 park_pc, u32 max_iters);
u64 intIssueReplayCountForTest();
// The same until the game ELF starts: intExecute's boot loop, BIOS hooks included.
u64 intEeExecuteBootForTest(u32 park_pc, u32 max_iters);
#endif

// Interpret a single instruction at cpuRegs.pc (recompiler per-opcode fallback).
// See the implementation in Interpreter.cpp for the contract.

// modules loaded at hardcoded addresses by the kernel
const u32 EEKERNEL_START	= 0;
const u32 EENULL_START		= 0x81FC0;
const u32 EELOAD_START		= 0x82000;
const u32 EELOAD_SIZE		= 0x20000; // overestimate for searching
extern u32 g_eeloadMain, g_eeloadExec;

extern void eeloadHook();
extern void eeloadHook2();

// --------------------------------------------------------------------------------------
//  R5900cpu
// --------------------------------------------------------------------------------------
// [TODO] : This is on the list to get converted to a proper C++ class.  I'm putting it
// off until I get my new IOPint and IOPrec re-merged. --air
//
struct R5900cpu
{
	// Memory allocation function, for allocating virtual memory spaces needed by
	// the virtual cpu provider.  Allocating additional heap memory from this method is
	// NOT recommended.  Heap allocations should be performed by Reset only.  This
	// maximizes the likeliness of reservations claiming addresses they prefer.
	void (*Reserve)();

	// Deallocates ram allocated by Allocate, Reserve, and/or by runtime code execution.
	void (*Shutdown)();

	// Initializes / Resets code execution states. Typically implementation is only
	// needed for recompilers, as interpreters have no internal execution states and
	// rely on the CPU/VM states almost entirely.
	void (*Reset)();

	// Steps a single instruction.  Meant to be used by debuggers.  Is currently unused
	// and unimplemented.  Future note: recompiler "step" should *always* fall back
	// on interpreters.
	void (*Step)();

	// Executes code until a break is signaled.  Execution can be paused or suspended
	// via thread-style signals that are handled by CheckExecutionState callbacks.
	// Execution Breakages are handled the same way, where-by a signal causes the Execute
	// call to return at the nearest state check (typically handled internally using
	// either C++ exceptions or setjmp/longjmp).
	void (*Execute)();

	// Immediately exits execution of recompiled code if we are in a state to do so, or
	// queues an exit as soon as it is safe. Safe in this case refers to whether we are
	// currently executing events or not.
	void (*ExitExecution)();

	// Cancels the currently-executing instruction, returning to the main loop.
	// Currently only works for the interpreter.
	void (*CancelInstruction)();

	// Manual recompiled code cache clear; typically useful to recompilers only.  Size is
	// in MIPS words (32 bits).  Dev note: this callback is nearly obsolete, and might be
	// better off replaced with some generic API callbacks from VTLB block protection.
	// Also: the calls from COP0's TLB remap code should be replaced with full recompiler
	// resets, since TLB remaps affect more than just the code they contain (code that
	// may reference the remapped blocks via memory loads/stores, for example).
	void (*Clear)(u32 Addr, u32 Size);
};

extern R5900cpu *Cpu;
extern R5900cpu intCpu;
extern R5900cpu recCpu;

enum EE_intProcessStatus
{
	INT_NOT_RUNNING = 0,
	INT_RUNNING,
	INT_REQ_LOOP
};
extern EE_intProcessStatus eeRunInterruptScan;

enum EE_EventType
{
	DMAC_VIF0	= 0,
	DMAC_VIF1,
	DMAC_GIF,
	DMAC_FROM_IPU,
	DMAC_TO_IPU,
	DMAC_SIF0,
	DMAC_SIF1,
	DMAC_SIF2,
	DMAC_FROM_SPR,
	DMAC_TO_SPR,

	DMAC_MFIFO_VIF,
	DMAC_MFIFO_GIF,

	// We're setting error conditions through hwDmacIrq, so these correspond to the conditions above.
	DMAC_STALL_SIS		= 13, // SIS
	DMAC_MFIFO_EMPTY	= 14, // MEIS
	DMAC_BUS_ERROR	= 15,      // BEIS

	DMAC_GIF_UNIT,
	VIF_VU0_FINISH,
	VIF_VU1_FINISH,
	IPU_PROCESS,
	VU_MTVU_BUSY
};

extern void CPU_INT( EE_EventType n, s32 ecycle );
extern void cpuSchedulePacingEvent(EE_EventType n, s32 delay);
extern void CPU_SET_DMASTALL(EE_EventType n, bool set);
extern uint intcInterrupt();
extern uint dmacInterrupt();

extern void cpuReset();
extern void cpuException(u32 code, u32 bd);
extern void cpuTlbMissR(u32 addr, u32 bd);
extern void cpuTlbMissW(u32 addr, u32 bd);
extern void cpuTestHwInts();
extern void cpuClearInt(uint n);
extern void GoemonPreloadTlb();
extern void GoemonUnloadTlb(u32 key);

extern void cpuSetNextEvent( u64 startCycle, s32 delta );
extern void cpuSetNextEventDelta( s32 delta );
extern int  cpuTestCycle( u64 startCycle, s32 delta );
extern void cpuSetEvent();
extern int cpuGetCycles(int interrupt);

// The shared event test, compiled once per IOP thread mode; the mode only changes how the IOP's
// slice is run. The instance in effect is g_eventTestShared, set with the mode, which the JIT's
// dispatcher and the interpreter both call through, so the Off instance has no test of the mode
// in it.
template <IopThreadMode M>
extern void _cpuEventTest_Shared();

// The Off instance under the original name, for the Dynarecs and Ints inside R5900. The x86
// recompilers call it (x86 resolves every IOP thread mode to Off); the ARM64 JIT and interpreter
// call the instance for the mode in effect. Inline, so no second copy of the event test is built
// where nothing calls it.
inline void _cpuEventTest_Shared()
{
	_cpuEventTest_Shared<IopThreadMode::Off>();
}

using CpuEventTestFn = void (*)();
CpuEventTestFn cpuEventTestFor(IopThreadMode mode);

/// The interpreter's and the ARM64 recompiler's event tests call this. It is the instance for the mode
/// in effect; the IOP thread code sets it together with the mode.
extern CpuEventTestFn g_eventTestShared;

/// What the IOP does with a slice once the EE has settled its books: its CPU runs the budget if it
/// has work, then its event test. In Lockstep the IOP thread runs this while the EE waits.
void iopRunSliceOnIopThread();

extern void cpuTestINTCInts();
extern void cpuTestDMACInts();
extern void cpuTestTIMRInts();
extern void cpuTestIntsAfterStatusChange();

// breakpoint code shared between interpreter and recompiler
int isMemcheckNeeded(u32 pc);
int isBreakpointNeeded(u32 addr);
bool CheckEEDebugStop(u32 pc);

////////////////////////////////////////////////////////////////////
// Exception Codes

#define EXC_CODE(x)     ((x)<<2)

#define EXC_CODE_Int    EXC_CODE(0)
#define EXC_CODE_Mod    EXC_CODE(1)     /* TLB Modification exception */
#define EXC_CODE_TLBL   EXC_CODE(2)     /* TLB Miss exception (load or instruction fetch) */
#define EXC_CODE_TLBS   EXC_CODE(3)     /* TLB Miss exception (store) */
#define EXC_CODE_AdEL   EXC_CODE(4)
#define EXC_CODE_AdES   EXC_CODE(5)
#define EXC_CODE_IBE    EXC_CODE(6)
#define EXC_CODE_DBE    EXC_CODE(7)
#define EXC_CODE_Sys    EXC_CODE(8)
#define EXC_CODE_Bp     EXC_CODE(9)
#define EXC_CODE_Ri     EXC_CODE(10)
#define EXC_CODE_CpU    EXC_CODE(11)
#define EXC_CODE_Ov     EXC_CODE(12)
#define EXC_CODE_Tr     EXC_CODE(13)
#define EXC_CODE_FPE    EXC_CODE(15)
#define EXC_CODE_WATCH  EXC_CODE(23)
#define EXC_CODE__MASK  0x0000007c
#define EXC_CODE__SHIFT 2
