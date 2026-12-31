// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "Common.h"
#include "GSPace.h"

#include "common/Path.h"
#include "common/StringUtil.h"
#include "ps2/BiosTools.h"
#include "R5900.h"
#include "common/ARCADE.h"
#include "R3000A.h"
#include "ps2/pgif.h" // pgif init
#include "VUmicro.h"
#include "COP0.h"
#include "MTVU.h"
#include "SaveState.h"
#include "VMManager.h"

#include "Hardware.h"
#include "IPU/IPUdma.h"

#include "Elfheader.h"
#include "CDVD/CDVD.h"
#include "Patch.h"
#include "GameDatabase.h"
#include "GSDumpReplayer.h"
#include "IopThread/IopThreadMode.h"
#include "IopThread/EeBridge.h"
#include "IopThread/IopBridge.h"
#include "IopThread/OwnerAsserts.h"

#include "DebugTools/PineCode.h"
#include "DebugTools/PineStep.h"
#include "DebugTools/PinePoint.h"
#include "DebugTools/PineRetire.h"
#include "DebugTools/Breakpoints.h"
#include "DebugTools/Debug.h"
#include "DebugTools/MIPSAnalyst.h"
#include "DebugTools/SymbolGuardian.h"
#include "R5900OpcodeTables.h"
#include "vtlb.h"

#include "fmt/format.h"

using namespace R5900;	// for R5900 disasm tools

s32 EEsCycle;		// used to sync the IOP to the EE
u64 EEoCycle;

alignas(16) cpuRegistersPack _cpuRegistersPack;
alignas(16) tlbs tlb[48];
cachedTlbs_t cachedTlbs;

R5900cpu *Cpu = NULL;

static constexpr uint eeWaitCycles = IopThread::kEeWaitCycles;

bool eeEventTestIsActive = false;
u8 eeFastForwardKind = 0;
EE_intProcessStatus eeRunInterruptScan = INT_NOT_RUNNING;

u32 g_eeloadMain = 0, g_eeloadExec = 0, g_osdsys_str = 0;

/* I don't know how much space for args there is in the memory block used for args in full boot mode,
but in fast boot mode, the block we use can fit at least 16 argv pointers (varies with BIOS version).
The second EELOAD call during full boot has three built-in arguments ("EELOAD rom0:PS2LOGO <ELF>"),
meaning that only the first 13 game arguments supplied by the user can be added on and passed through.
In fast boot mode, 15 arguments can fit because the only call to EELOAD is "<ELF> <<args>>". */
const int kMaxArgs = 16;
uptr g_argPtrs[kMaxArgs];
#define DEBUG_LAUNCHARG 0 // show lots of helpful console messages as the launch arguments are passed to the game

void cpuReset()
{
	std::memset(&cpuRegs, 0, sizeof(cpuRegs));
	std::memset(&fpuRegs, 0, sizeof(fpuRegs));
	std::memset(&tlb, 0, sizeof(tlb));
	cachedTlbs.count = 0;

	cpuRegs.pc				= 0xbfc00000; //set pc reg to stack
	cpuRegs.CP0.n.Config	= 0x440;
	cpuRegs.CP0.n.Status.val= 0x70400004; //0x10900000 <-- wrong; // COP0 enabled | BEV = 1 | TS = 1
	cpuRegs.CP0.n.PRid		= 0x00002e20; // PRevID = Revision ID, same as R5900
	fpuRegs.fprc[0]			= 0x00002e30; // fpu Revision..
	fpuRegs.fprc[31]		= 0x01000001; // fpu Status/Control
	eeFprSyncSlotFormat();

	cpuRegs.nextEventCycle = cpuRegs.cycle + 4;
	EEsCycle = 0;
	EEoCycle = cpuRegs.cycle;

	ParamsRead = false; // the IOP's reset sets the console's clock from them

	// The reset writes the IOP's registers and devices, so the IOP must be held. A VM reset
	// already holds it and boot runs before the IOP thread exists; the hold covers other callers.
	{
		IopBridge::EmuHold hold(IopThread::HoldKind::Lifecycle);
		psxReset();
	}
	pgifInit();

	extern void Deci2Reset();		// lazy, no good header for it yet.
	Deci2Reset();

	AllowParams1 = !VMManager::Internal::IsFastBootInProgress();
	AllowParams2 = !VMManager::Internal::IsFastBootInProgress();
	ParamsRead = false; // the BIOS can change them before a game asks

	g_eeloadMain = 0;
	g_eeloadExec = 0;
	g_osdsys_str = 0;

	CBreakPoints::ClearSkipFirst();
	SaveState_OnMachineReset();
}

// Taking an exception costs an SCPH-30001 9 cycles more than the table charges
// for the instructions it runs: a BREAK into a five-instruction handler that
// returns with ERET takes 33 cycles, against 24 for the BREAK, the kernel's
// ten-instruction common vector and the handler. Both engines take every
// exception here (SYSCALL, BREAK, traps, interrupts from the event test), so it
// is charged here.
static constexpr u32 kExceptionEntryCycles = 9;

__ri void cpuException(u32 code, u32 bd)
{
	bool errLevel2, checkStatus;
	u32 offset = 0;

#ifdef ENABLE_PINE_DEBUGGER
	if (PineCode::Active())
		PineCode::Internal::Cancel();
	PineRetire::Cancel();
	PinePoint::Cancel(BREAKPOINT_EE);
#endif
	// The interpreter's path ends here; the handler starts a new one.
	intIssuePathBreak();

    cpuRegs.branch = 0;		// Tells the interpreter that an exception occurred during a branch.
	cpuRegs.CP0.n.Cause = code & 0xffff;

	if(cpuRegs.CP0.n.Status.b.ERL == 0)
	{
		//Error Level 0-1
		errLevel2 = false;
		checkStatus = (cpuRegs.CP0.n.Status.b.BEV == 0); //  for TLB/general exceptions

		if (((code & 0x7C) >= 0x8) && ((code & 0x7C) <= 0xC))
			offset = 0x0; //TLB Refill
		else if ((code & 0x7C) == 0x0)
			offset = 0x200; //Interrupt
		else
			offset = 0x180; // Everything else
	}
	else
	{
		//Error Level 2
		errLevel2 = true;
		checkStatus = (cpuRegs.CP0.n.Status.b.DEV == 0); // for perf/debug exceptions

		Console.Error("*PCSX2* FIX ME: Level 2 cpuException");
		if ((code & 0x38000) <= 0x8000 )
		{
			//Reset / NMI
			cpuRegs.pc = 0xBFC00000;
			Console.Warning("Reset request");
			cpuUpdateOperationMode();
			return;
		}
		else if ((code & 0x38000) == 0x10000)
			offset = 0x80; //Performance Counter
		else if ((code & 0x38000) == 0x18000)
			offset = 0x100; //Debug
		else
			Console.Error("Unknown Level 2 Exception!! Cause %x", code);
	}

	if (cpuRegs.CP0.n.Status.b.EXL == 0)
	{
		cpuRegs.CP0.n.Status.b.EXL = 1;
		if (bd)
		{
			Console.Warning("branch delay!!");
			cpuRegs.CP0.n.EPC = cpuRegs.pc - 4;
			cpuRegs.CP0.n.Cause |= 0x80000000;
		}
		else
		{
			cpuRegs.CP0.n.EPC = cpuRegs.pc;
			cpuRegs.CP0.n.Cause &= ~0x80000000;
		}
	}
	else
	{
		offset = 0x180; //Override the cause
		if (errLevel2) Console.Warning("cpuException: Status.EXL = 1 cause %x", code);
	}

	if (checkStatus)
		cpuRegs.pc = 0x80000000 + offset;
	else
		cpuRegs.pc = 0xBFC00200 + offset;

	cpuRegs.cycle += kExceptionEntryCycles;

#ifdef ENABLE_PINE_DEBUGGER
	PineStep::Exception(BREAKPOINT_EE);
#endif
	cpuUpdateOperationMode();
}

void cpuTlbMiss(u32 addr, u32 bd, u32 excode)
{
	// Avoid too much spamming on the interpreter
	if (Cpu != &intCpu || IsDebugBuild) {
		Console.Error("cpuTlbMiss pc:%x, cycl:%llx, addr: %x, status=%x, code=%x",
				cpuRegs.pc, cpuRegs.cycle, addr, cpuRegs.CP0.n.Status.val, excode);
	}

	cpuRegs.CP0.n.BadVAddr = addr;
	cpuRegs.CP0.n.Context &= 0xFF80000F;
	cpuRegs.CP0.n.Context |= (addr >> 9) & 0x007FFFF0;
	cpuRegs.CP0.n.EntryHi = (addr & 0xFFFFE000) | (cpuRegs.CP0.n.EntryHi & 0x1FFF);

	// The interpreter advances cpuRegs.pc past the current instruction
	// before executing it, so pc -= 4 gets back to the faulting instruction.
	// The recompiler's FLUSH_PC writes the current instruction's PC
	// (not advanced), so we must NOT subtract 4 in that case.
	if (Cpu == &intCpu)
		cpuRegs.pc -= 4;

	cpuException(excode, bd);
}

void cpuTlbMissR(u32 addr, u32 bd) {
	cpuTlbMiss(addr, bd, EXC_CODE_TLBL);
}

void cpuTlbMissW(u32 addr, u32 bd) {
	cpuTlbMiss(addr, bd, EXC_CODE_TLBS);
}

// sets a branch test to occur some time from an arbitrary starting point.
__fi void cpuSetNextEvent( u64 startCycle, s32 delta )
{
	// typecast the conditional to signed so that things don't blow up
	// if startCycle is greater than our next branch cycle.

	if( (int)(cpuRegs.nextEventCycle - startCycle) > delta )
	{
		cpuRegs.nextEventCycle = startCycle + delta;
	}
}

// sets a branch to occur some time from the current cycle
__fi void cpuSetNextEventDelta( s32 delta )
{
	cpuSetNextEvent( cpuRegs.cycle, delta );
}

__fi int cpuGetCycles(int interrupt)
{
	if(interrupt == VU_MTVU_BUSY && (!THREAD_VU1 || INSTANT_VU1))
		return 1;
	else
	{
		const int cycles = (cpuRegs.sCycle[interrupt] + cpuRegs.eCycle[interrupt]) - cpuRegs.cycle;
		return std::max(1, cycles);
	}

}

// tests the cpu cycle against the given start and delta values.
// Returns true if the delta time has passed.
__fi int cpuTestCycle( u64 startCycle, s32 delta )
{
	// typecast the conditional to signed so that things don't explode
	// if the startCycle is ahead of our current cpu cycle.

	return (int)(cpuRegs.cycle - startCycle) >= delta;
}

// tells the EE to run the branch test the next time it gets a chance.
__fi void cpuSetEvent()
{
	cpuRegs.nextEventCycle = cpuRegs.cycle;
}

__fi void cpuClearInt( uint i )
{
	pxAssume( i < 32 );
	cpuRegs.interrupt &= ~(1 << i);
	cpuRegs.dmastall &= ~(1 << i);
}

// An unmasked INTC cause, an unmasked DMAC channel cause or a DMAC bus error: the only states in which
// intcInterrupt() or dmacInterrupt() does anything. The event test looks at this before calling them, and
// cpuTestIntsAfterStatusChange() before asking for an event test.
static __fi bool cpuIntcDmacCausePending()
{
	return (psHu32(INTC_STAT) & psHu32(INTC_MASK)) |
		(psHu16(DMAC_STAT + 2) & psHu16(DMAC_STAT)) | (psHu16(DMAC_STAT) & 0x8000);
}

static __fi void TESTINT( u8 n, void (*callback)() )
{
	if( !(cpuRegs.interrupt & (1 << n)) ) return;

	if(CHECK_INSTANTDMAHACK || cpuTestCycle( cpuRegs.sCycle[n], cpuRegs.eCycle[n] ) )
	{
		cpuClearInt( n );
		callback();
	}
	else
		cpuSetNextEvent( cpuRegs.sCycle[n], cpuRegs.eCycle[n] );
}

// [TODO] move this function to Dmac.cpp, and remove most of the DMAC-related headers from
// being included into R5900.cpp.
static __fi bool _cpuTestInterrupts()
{

	if (!dmacRegs.ctrl.DMAE || (psHu8(DMAC_ENABLER+2) & 1))
	{
		//Console.Write("DMAC Disabled or suspended");

		// A VIF takes what its FIFO holds without the DMAC. If its DMA has been started the data follows, so that waits
		// for the DMAC.
		if (vifFifoWords(0) != 0 && !vif0ch.chcr.STR)
			TESTINT(VIF_VU0_FINISH, vif0VUFinish);
		if (vifFifoWords(1) != 0 && !vif1ch.chcr.STR)
		{
			TESTINT(VU_MTVU_BUSY, MTVUInterrupt);
			TESTINT(VIF_VU1_FINISH, vif1VUFinish);
		}
		return false;
	}

	eeRunInterruptScan = INT_RUNNING;

	while (eeRunInterruptScan == INT_RUNNING)
	{
		/* These are 'pcsx2 interrupts', they handle asynchronous stuff
		   that depends on the cycle timings */
		TESTINT(VU_MTVU_BUSY, MTVUInterrupt);
		TESTINT(DMAC_VIF1, vif1Interrupt);
		TESTINT(DMAC_GIF, gifInterrupt);
		TESTINT(DMAC_SIF0, EEsif0Interrupt);
		TESTINT(DMAC_SIF1, EEsif1Interrupt);
		// Profile-guided Optimization (sorta)
		// The following ints are rarely called.  Encasing them in a conditional
		// as follows helps speed up most games.

		if (cpuRegs.interrupt & ((1 << DMAC_VIF0) | (1 << DMAC_FROM_IPU) | (1 << DMAC_TO_IPU)
			| (1 << DMAC_FROM_SPR) | (1 << DMAC_TO_SPR) | (1 << DMAC_MFIFO_VIF) | (1 << DMAC_MFIFO_GIF)
			| (1 << VIF_VU0_FINISH) | (1 << VIF_VU1_FINISH) | (1 << IPU_PROCESS) | (1 << DMAC_GIF_UNIT)))
		{
			TESTINT(DMAC_VIF0, vif0Interrupt);

			// Only an arcade board schedules it: CSR.FINISH after its GS draw delay (Gif_FinishIRQ).
			TESTINT(DMAC_GIF_UNIT, Gif_FinishIRQEvent);

			TESTINT(DMAC_FROM_IPU, ipu0Interrupt);
			TESTINT(DMAC_TO_IPU, ipu1Interrupt);
			TESTINT(IPU_PROCESS, ipuCMDProcess);

			TESTINT(DMAC_FROM_SPR, SPRFROMinterrupt);
			TESTINT(DMAC_TO_SPR, SPRTOinterrupt);

			TESTINT(DMAC_MFIFO_VIF, vifMFIFOInterrupt);
			TESTINT(DMAC_MFIFO_GIF, gifMFIFOInterrupt);

			TESTINT(VIF_VU0_FINISH, vif0VUFinish);
			TESTINT(VIF_VU1_FINISH, vif1VUFinish);
		}

		if (eeRunInterruptScan == INT_REQ_LOOP)
			eeRunInterruptScan = INT_RUNNING;
		else
			break;
	}

	eeRunInterruptScan = INT_NOT_RUNNING;

	if ((cpuRegs.interrupt & 0x1FFFF) & ~cpuRegs.dmastall)
		return true;
	else
		return false;
}

static __fi void _cpuTestTIMR()
{
	cpuRegs.CP0.n.Count += cpuRegs.cycle - cpuRegs.lastCOP0Cycle;
	cpuRegs.lastCOP0Cycle = cpuRegs.cycle;

	// fixme: this looks like a hack to make up for the fact that the TIMR
	// doesn't yet have a proper mechanism for setting itself up on a nextEventCycle.
	// A proper fix would schedule the TIMR to trigger at a specific cycle anytime
	// the Count or Compare registers are modified.

	if ( (cpuRegs.CP0.n.Status.val & 0x8000) &&
		cpuRegs.CP0.n.Count >= cpuRegs.CP0.n.Compare && cpuRegs.CP0.n.Count < cpuRegs.CP0.n.Compare+1000 )
	{
		Console.WriteLn( Color_Magenta, "timr intr: %x, %x", cpuRegs.CP0.n.Count, cpuRegs.CP0.n.Compare);
		cpuException(0x808000, cpuRegs.branch);
	}
}

static __fi void _cpuTestPERF()
{
	// Perfs are updated when read by games (COP0's MFC0/MTC0 instructions), so we need
	// only update them at semi-regular intervals to keep cpuRegs.cycle from wrapping
	// around twice on us btween updates.  Hence this function is called from the cpu's
	// Counters update.

	COP0_UpdatePCCR();
}

// Checks the COP0.Status for exception enablings.
// Exception handling for certain modes is *not* currently supported, this function filters
// them out.  Exceptions while the exception handler is active (EIE), or exceptions of any
// level other than 0 are ignored here.

static bool cpuIntsEnabled(int Interrupt)
{
	bool IntType = !!(cpuRegs.CP0.n.Status.val & Interrupt); //Choose either INTC or DMAC, depending on what called it

	return IntType && cpuRegs.CP0.n.Status.b.EIE && cpuRegs.CP0.n.Status.b.IE &&
		!cpuRegs.CP0.n.Status.b.EXL && (cpuRegs.CP0.n.Status.b.ERL == 0);
}

#ifdef PCSX2_RECOMPILER_TESTS
// Read by ee_divtrace's FingerprintSystem: EE event tests run and IOP time slices
// handed out. Two builds with identical emulated timing must agree on both at
// every frame.
u64 g_twinEeEventTests = 0;
u64 g_twinIopSlices = 0;
#endif

// The second half of iopRunSliceForEE() below, run by the IOP thread in Lockstep
// while the EE waits in the handoff.
void iopRunSliceOnIopThread()
{
	// ExecuteBlock and iopEventTest are IOP-side entries. Neither carries the assert itself: they run
	// up to 18,000 times a frame in Off, where this function is not used.
	IOP_SIDE_ASSERT();

	if (iopEventAction)
	{
		EEsCycle = psxCpu->ExecuteBlock(EEsCycle);
		iopEventAction = false;
	}

#ifdef ENABLE_PINE_DEBUGGER
	// Hand the actual stopped PC back to the EE before a pending interrupt
	// can replace it with the exception vector.
	if (IopThread::g_pause_requested.load(std::memory_order_relaxed)) [[unlikely]]
	{
		IopThread::DeferLockstepEvent();
		return;
	}
#endif
	iopEventTest();
}

// The EE hands the IOP a time slice. This is the one place the EE runs IOP code.
//
// Off runs the slice here, on the EE's thread. Lockstep hands it to the IOP thread and waits;
// the EE's side of the books is settled first and the twin counter is counted here, so both
// match Off. Threaded runs nothing here: the IOP paces itself from the watermark, and the EE
// only makes sure it is not too far ahead (IopThread::EeLagWait).
template <IopThreadMode M>
static __fi void iopRunSliceForEE()
{
	if constexpr (M == IopThreadMode::Threaded)
	{
		// With no IOP thread (a mode switch or a shutdown in progress) the slice is run here, as Off does,
		// from the books the thread's stop rewrote.
		if (IopThread::EeLagWait(cpuRegs.cycle))
			return;
	}

	// * It's important to run a iopEventTest before calling ExecuteBlock. This
	//   is because the IOP does not always perform branch tests before returning
	//   (during the prev branch) and also so it can act on the state the EE has
	//   given it before executing any code.
	//
	// * The IOP cannot always be run.  If we run IOP code every time through the
	//   cpuEventTest, the IOP generally starts to run way ahead of the EE.

	// It's also important to sync up the IOP before updating the timers, since gates will depend on starting/stopping in the right place!
	EEsCycle += cpuRegs.cycle - EEoCycle;
	EEoCycle = cpuRegs.cycle;

	// A Lockstep skew (testing only) keeps the IOP that many cycles behind, so what it is owed to run is the books
	// less the skew. 0 for Off and Threaded, and for Lockstep without the knob.
	s32 owed = EEsCycle;
	if constexpr (M == IopThreadMode::Lockstep)
		owed -= IopThread::LockstepSkewCycles();
	if (owed > 0)
		iopEventAction = true;

	if constexpr (M == IopThreadMode::Lockstep)
	{
		// A Lockstep dispatcher can outlive the thread for a moment (a mode switch or a shutdown);
		// with no thread the slice is run here, as Off does.
		if (IopThread::LockstepActive())
		{
#ifdef PCSX2_RECOMPILER_TESTS
			if (iopEventAction)
				g_twinIopSlices++;
#endif
			IopThread::RunLockstepSlice();
			return;
		}
	}

	if (iopEventAction)
	{
		//if( EEsCycle < -450 )
		//	Console.WriteLn( " IOP ahead by: %d cycles", -EEsCycle );

#ifdef PCSX2_RECOMPILER_TESTS
		g_twinIopSlices++;
#endif
		EEsCycle = psxCpu->ExecuteBlock(EEsCycle);
		iopEventAction = false;
	}

#if defined(ENABLE_PINE_DEBUGGER) || defined(ENABLE_QT_DEBUGGER)
	// Keep an interrupt from replacing the stopped IOP program counter.
	if (VMManager::GetState() != VMState::Paused)
#endif
		iopEventTest();
}

// The EE sets when it comes back from how far behind the IOP is and when the IOP's next
// event is due.
static __fi void eeScheduleForIop(s32 skew)
{
	const float mutiplier = static_cast<float>(PS2CLK) / static_cast<float>(PSXCLK);
	// See R3000A.cpp:PSX_INT for the host-divergence rationale: cast the u32
	// cycle delta to s32 *before* the float multiply.
	const s32 iopCyclesUntilEvent = static_cast<s32>(psxRegs.iopNextEventCycle - psxRegs.cycle);
	const int nextIopEventDeta = static_cast<s32>(iopCyclesUntilEvent * mutiplier);
	// A Lockstep skew (testing only) keeps the IOP `skew` cycles behind on purpose, which is not the IOP running late:
	// it is owed what the books say less the skew, and its next event comes that much later in the EE's time. Without
	// this the EE would find the IOP "way behind" at every event test and look again every 48 cycles.
	const s32 owed = EEsCycle - skew;

	// 8 or more cycles behind and there's an event scheduled
	if (owed >= nextIopEventDeta)
	{
		// EE's running way ahead of the IOP still, so we should branch quickly to give the
		// IOP extra timeslices in short order.

		cpuSetNextEventDelta(48);
	}
	else
	{
		// Otherwise IOP is caught up/not doing anything so we can wait for the next event.
		cpuSetNextEventDelta(nextIopEventDeta - owed);
	}
}

// Shared portion of the branch test, called from both the Interpreter
// and the recompiler.
template <IopThreadMode M>
__fi void _cpuEventTest_Shared()
{
#ifdef PCSX2_RECOMPILER_TESTS
	g_twinEeEventTests++;
#endif
	eeEventTestIsActive = true;
	vu0CatchUp();
	cpuRegs.nextEventCycle = cpuRegs.cycle + eeWaitCycles;
	cpuRegs.lastEventCycle = cpuRegs.cycle;

	// Android's in-game Exit/Reset can flip the VM to Stopping from another thread while the EE
	// recompiler is in its generated-code event path. Once Stopping is visible, return at once
	// so the recompiler's outer recEventTest can fastjmp out of Cpu->Execute(); otherwise
	// IOP/vsync work keeps running after the stop latch and the Java shutdown call times out.
	//
	// Use a relaxed load plus an acquire fence on the taken path, not GetState()'s acquire load.
	// In Threaded mode the previous event test ended with a release store (STLR) of the IOP's
	// watermark to a line the IOP thread reads, and an acquire load (LDAR) may not complete
	// before an earlier STLR, so GetState() would wait for that line. A relaxed load that reads
	// the release store of Stopping or Shutdown, followed by an acquire fence, synchronizes with
	// that store. Any other state only means "go on", and nothing below reads data published
	// with it.
	const VMState vm_state = VMManager::Internal::GetStateForEventTest();
	if (vm_state == VMState::Stopping || vm_state == VMState::Shutdown)
	{
		std::atomic_thread_fence(std::memory_order_acquire);
		eeEventTestIsActive = false;
		return;
	}

	// Observe a skipped wait loop before the IOP consumes its flag.
	if (GSPace::PacingOn()) [[unlikely]]
		GSPace::OnEventTest(M == IopThreadMode::Off);

	// Lockstep and Threaded: how the EE got here. A fast-forward (a wait loop skipped to the next event) leaves its mark, which this
	// event test takes. Off has no consumer and leaves it set; SyncThread clears it when a thread starts.
	if constexpr (M != IopThreadMode::Off)
	{
		const u8 ff_kind = eeFastForwardKind;
		eeFastForwardKind = 0;
		IopThread::g_thread.NoteEventTest(cpuRegs.cycle, ff_kind, g_FrameCount);
	}

	// Threaded: publish where the EE has got and take what the IOP queued for it (the SBUS interrupt, a
	// pause request), so that the interrupt checks below see it at once.
	if constexpr (M == IopThreadMode::Threaded)
		IopThread::EeEventTestBegin(cpuRegs.cycle);

	// ---- INTC / DMAC (CPU-level Exceptions) -----------------
	// Done first because exceptions raised during event tests need to be postponed a few
	// cycles (fixes Grandia II [PAL], which does a spin loop on a vsync and expects to
	// be able to read the value before the exception handler clears it).

	// intcInterrupt() and dmacInterrupt() return 0 and change nothing unless
	// a cause is pending (cpuIntcDmacCausePending), which on most event tests
	// none is. Look first. Do not gate on Status: intcInterrupt() latches the
	// counter HOLD registers whether or not the interrupt is then taken.
	if (cpuIntcDmacCausePending())
	{
		const uint mask = intcInterrupt() | dmacInterrupt();
		if (cpuIntsEnabled(mask))
			cpuException(mask, cpuRegs.branch);
	}

	iopRunSliceForEE<M>();

	if (cpuTestCycle(nextStartCounter, nextDeltaCounter))
	{
		rcntUpdate<M>();
		_cpuTestPERF();
	}

	_cpuTestTIMR();

	// ---- Interrupts -------------
	// These are basically just DMAC-related events, which also piggy-back the same bits as
	// the PS2's own DMA channel IRQs and IRQ Masks.

	if (cpuRegs.interrupt)
	{
		// This is a BIOS hack because the coding in the BIOS is terrible but the bug is masked by Data Cache
		// where a DMA buffer is overwritten without waiting for the transfer to end, which causes the fonts to get all messed up
		// so to fix it, we run all the DMA's instantly when in the BIOS.
		// Only use the lower 17 bits of the cpuRegs.interrupt as the upper bits are for VU0/1 sync which can't be done in a tight loop
		if (CHECK_INSTANTDMAHACK && dmacRegs.ctrl.DMAE && !(psHu8(DMAC_ENABLER + 2) & 1) && (cpuRegs.interrupt & 0x1FFFF))
		{
			while ((cpuRegs.interrupt & 0x1FFFF) && _cpuTestInterrupts())
				;
		}
		else
			_cpuTestInterrupts();
	}

#if defined(__ANDROID__)
	// Android pause/stop requests can be pumped during the counter/vsync work
	// above. Once that happens, return to the rec/interpreter wrapper immediately
	// instead of continuing through VU sync and scheduling a fresh event.
	if (VMManager::Internal::IsExecutionInterrupted())
	{
		eeEventTestIsActive = false;
		return;
	}
#endif

	// ---- VU Sync -------------
	// We're in a EventTest.  All dynarec registers are flushed
	// so there is no need to freeze registers here.
	//
	// BaseVUmicroCPU::ExecuteBlock does nothing for a VU that is not running, and under
	// MTVU VU1's sync is only Get_MTVUChanges, whatever VPU_STAT says. Test here so the
	// usual case, both VUs idle, costs no calls.
	if (VU0.VI[REG_VPU_STAT].UL & 0x1)
		CpuVU0->ExecuteBlock();
	if (THREAD_VU1)
	{
		// The DMA work above queues VIF1 data for the VU thread without notifying it; notify once
		// for all of it before returning to guest code.
		vu1Thread.FlushKick();
		vu1Thread.Get_MTVUChanges();
	}
	else if (VU0.VI[REG_VPU_STAT].UL & 0x100)
		CpuVU1->ExecuteBlock();

	// ---- Schedule Next Event Test --------------
	// Threaded: the IOP paces itself, so the EE ignores its events unless there is no IOP thread.
	if constexpr (M == IopThreadMode::Threaded)
	{
		if (!IopThread::g_thread.IsRunning()) [[unlikely]]
			eeScheduleForIop(0);
	}
	else if constexpr (M == IopThreadMode::Lockstep)
		eeScheduleForIop(IopThread::LockstepSkewCycles());
	else
		eeScheduleForIop(0);

	// Apply vsync and other counter nextCycles
	cpuSetNextEvent(nextStartCounter, nextDeltaCounter);

	eeEventTestIsActive = false;
}

template void _cpuEventTest_Shared<IopThreadMode::Off>();
template void _cpuEventTest_Shared<IopThreadMode::Lockstep>();
template void _cpuEventTest_Shared<IopThreadMode::Threaded>();

CpuEventTestFn cpuEventTestFor(IopThreadMode mode)
{
	switch (mode)
	{
		case IopThreadMode::Lockstep:
			return &_cpuEventTest_Shared<IopThreadMode::Lockstep>;
		case IopThreadMode::Threaded:
			return &_cpuEventTest_Shared<IopThreadMode::Threaded>;
		case IopThreadMode::Off:
		default:
			return &_cpuEventTest_Shared<IopThreadMode::Off>;
	}
}

__ri void cpuTestINTCInts()
{
	// Check the COP0's Status register for general interrupt disables, and the 0x400
	// bit (which is INTC master toggle).
	if (!cpuIntsEnabled(0x400))
		return;

	if ((psHu32(INTC_STAT) & psHu32(INTC_MASK)) == 0)
		return;

	cpuSetNextEventDelta(4);
	if (eeEventTestIsActive && (psxRegs.iopCycleEE > 0))
		EeBridge::BreakIopSlice();
}

__fi void cpuTestDMACInts()
{
	// Check the COP0's Status register for general interrupt disables, and the 0x800
	// bit (which is the DMAC master toggle).
	if (!cpuIntsEnabled(0x800))
		return;

	if (((psHu16(0xe012) & psHu16(0xe010)) == 0) &&
		((psHu16(0xe010) & 0x8000) == 0))
		return;

	cpuSetNextEventDelta(4);
	if (eeEventTestIsActive && (psxRegs.iopCycleEE > 0))
		EeBridge::BreakIopSlice();
}

// MTC0 Status, EI and ERET can let a waiting interrupt through, so each asks for an event test 4 cycles on,
// which takes it. With nothing waiting that test has nothing to do, which is most of the time: on Shadow of
// the Colossus the BIOS writes Status several times per syscall. So the test is asked for only when it could
// act:
//  - an INTC or DMAC cause is pending (cpuIntcDmacCausePending). Not gated on Status: the BIOS returns from
//    an exception with a Status write (EXL still set) and ERET in one block, and the write's test, due at the
//    end of that block, is what takes a waiting interrupt at the return address. intcInterrupt() also
//    latches the counter HOLD registers whatever Status says.
//  - Status.IM7: the COP0 timer is only looked at inside event tests (_cpuTestTIMR), and not gated on IE.
//  - an interrupt the threaded IOP has queued for the EE (the SBUS interrupt), which the event test raises at
//    its top. Threaded runs depend on host timing anyway.
// Every other way a cause becomes pending asks for its own test (hwIntcIrq, hwDmacIrq, the INTC_MASK and
// D_STAT writes) or waits for an event test the EE runs anyway. That includes the VU1 thread's flags (GS
// SIGNAL, FINISH and LABEL, the VU1 E and T bits): they become causes only when an event test applies them,
// and reading the flag word here would make the schedule, and so a whole MTVU run, depend on when the VU1
// thread got there. On the console these instructions have no visible effect when nothing is waiting.
void cpuTestIntsAfterStatusChange()
{
	const bool timer = cpuRegs.CP0.n.Status.val & 0x8000;
	const bool queued = IopThread::GetMode() == IopThreadMode::Threaded && IopThread::g_thread.MayHaveI2E();
	if (cpuIntcDmacCausePending() || timer || queued)
		cpuSetNextEventDelta(4);
}

__fi void cpuTestTIMRInts()
{
	if ((cpuRegs.CP0.n.Status.val & 0x10007) == 0x10001)
	{
		_cpuTestPERF();
		_cpuTestTIMR();
	}
}

__fi void cpuTestHwInts()
{
	cpuTestINTCInts();
	cpuTestDMACInts();
	cpuTestTIMRInts();
}

__fi void CPU_SET_DMASTALL(EE_EventType n, bool set)
{
	if (set)
		cpuRegs.dmastall |= 1 << n;
	else
		cpuRegs.dmastall &= ~(1 << n);
}

static __fi void cpuScheduleEvent(EE_EventType n, s32 delay)
{
	cpuRegs.interrupt |= 1u << n;
	cpuRegs.sCycle[n] = cpuRegs.cycle;
	cpuRegs.eCycle[n] = static_cast<u32>(delay);

	if (delay <= 28 && psxRegs.iopCycleEE > 0)
		EeBridge::BreakIopSlice();

	cpuSetNextEventDelta(delay);
}

void cpuSchedulePacingEvent(EE_EventType n, s32 delay)
{
	// Internal polls bypass both the immediate DMA rescan and the EE timing fix.
	pxAssert(n == DMAC_VIF1 || n == DMAC_MFIFO_VIF || n == DMAC_GIF || n == DMAC_MFIFO_GIF || n == DMAC_GIF_UNIT);
	pxAssert(delay > 0);
	cpuScheduleEvent(n, delay);
}

__fi void CPU_INT( EE_EventType n, s32 ecycle)
{
	// If it's retunning too quick, just rerun the DMA, there's no point in running the EE for < 4 cycles.
	// This causes a huge uplift in performance for ONI FMV's.
	if (ecycle < 4 && !(cpuRegs.dmastall & (1 << n)) && eeRunInterruptScan != INT_NOT_RUNNING)
	{
		eeRunInterruptScan = INT_REQ_LOOP;
		cpuRegs.interrupt |= 1 << n;
		cpuRegs.sCycle[n] = cpuRegs.cycle;
		cpuRegs.eCycle[n] = 0;
		return;
	}

	// EE events happen 8 cycles in the future instead of whatever was requested.
	// This can be used on games with PATH3 masking issues for example, or when
	// some FMV look bad.
	if (CHECK_EETIMINGHACK && n < VIF_VU0_FINISH)
		ecycle = 8;

	cpuScheduleEvent(n, ecycle);
}

// Count arguments, save their starting locations, and replace the space separators with null terminators so they're separate strings
int ParseArgumentString(u32 arg_block)
{
	if (!arg_block)
		return 0;

	int argc = 0;
	bool wasSpace = true; // status of last char. scanned
	int args_len = strlen((char *)PSM(arg_block));
	for (int i = 0; i < args_len; i++)
	{
		char curchar = *(char *)PSM(arg_block + i);
		if (curchar == '\0')
			break; // should never reach this

		bool isSpace = (curchar == ' ');
		if (isSpace)
			memset(PSM(arg_block + i), 0, 1);
		else if (wasSpace) // then we're at a new arg
		{
			if (argc < kMaxArgs)
			{
				g_argPtrs[argc] = arg_block + i;
				argc++;
			}
			else
			{
				Console.WriteLn("ParseArgumentString: Discarded additional arguments beyond the maximum of %d.", kMaxArgs);
				break;
			}
		}
		wasSpace = isSpace;
	}
#if DEBUG_LAUNCHARG
	// Check our args block
	Console.WriteLn("ParseArgumentString: Saving these strings:");
	for (int a = 0; a < argc; a++)
		Console.WriteLn("%p -> '%s'.", g_argPtrs[a], (char *)PSM(g_argPtrs[a]));
#endif
	return argc;
}

// Called from recompilers; define is mandatory.
void eeloadHook()
{
	std::string elfname;
	int argc = cpuRegs.GPR.n.a0.SD[0];
	if (argc) // calls to EELOAD *after* the first one during the startup process will come here
	{
#if DEBUG_LAUNCHARG
		Console.WriteLn("eeloadHook: EELOAD was called with %d arguments according to $a0 and %d according to vargs block:",
			argc, memRead32(cpuRegs.GPR.n.a1.UD[0] - 4));
		for (int a = 0; a < argc; a++)
			Console.WriteLn("argv[%d]: %p -> %p -> '%s'", a, cpuRegs.GPR.n.a1.UL[0] + (a * 4),
				memRead32(cpuRegs.GPR.n.a1.UD[0] + (a * 4)), (char *)PSM(memRead32(cpuRegs.GPR.n.a1.UD[0] + (a * 4))));
#endif
		if (argc > 1)
			elfname = (char*)PSM(memRead32(cpuRegs.GPR.n.a1.UD[0] + 4)); // argv[1] in OSDSYS's invocation "EELOAD <game ELF>"

		// This code fires if the user chooses "full boot". First the Sony Computer Entertainment screen appears. This is the result
		// of an EELOAD call that does not want to accept launch arguments (but we patch it to do so in eeloadHook2() in fast boot
		// mode). Then EELOAD is called with the argument "rom0:PS2LOGO". At this point, we do not need any additional tricks
		// because EELOAD is now ready to accept launch arguments. So in full-boot mode, we simply wait for PS2LOGO to be called,
		// then we add the desired launch arguments. PS2LOGO passes those on to the game itself as it calls EELOAD a third time.
		if (!EmuConfig.CurrentGameArgs.empty() && elfname == "rom0:PS2LOGO")
		{
			const char *argString = EmuConfig.CurrentGameArgs.c_str();
			Console.WriteLn("eeloadHook: Supplying launch argument(s) '%s' to module '%s'...", argString, elfname.c_str());

			// Join all arguments by space characters so they can be processed as one string by ParseArgumentString(), then add the
			// user's launch arguments onto the end
			u32 arg_ptr = 0;
			int arg_len = 0;
			for (int a = 0; a < argc; a++)
			{
				arg_ptr = memRead32(cpuRegs.GPR.n.a1.UD[0] + (a * 4));
				arg_len = strlen((char *)PSM(arg_ptr));
				memset(PSM(arg_ptr + arg_len), 0x20, 1);
			}
			strcpy((char *)PSM(arg_ptr + arg_len + 1), EmuConfig.CurrentGameArgs.c_str());
			u32 first_arg_ptr = memRead32(cpuRegs.GPR.n.a1.UD[0]);
#if DEBUG_LAUNCHARG
			Console.WriteLn("eeloadHook: arg block is '%s'.", (char *)PSM(first_arg_ptr));
#endif
			argc = ParseArgumentString(first_arg_ptr);

			// Write pointer to next slot in $a1
			for (int a = 0; a < argc; a++)
				memWrite32(cpuRegs.GPR.n.a1.UD[0] + (a * 4), g_argPtrs[a]);
			cpuRegs.GPR.n.a0.SD[0] = argc;
#if DEBUG_LAUNCHARG
			// Check our work
			Console.WriteLn("eeloadHook: New arguments are:");
			for (int a = 0; a < argc; a++)
				Console.WriteLn("argv[%d]: %p -> '%s'", a, memRead32(cpuRegs.GPR.n.a1.UD[0] + (a * 4)),
				(char *)PSM(memRead32(cpuRegs.GPR.n.a1.UD[0] + (a * 4))));
#endif
		}
		// else it's presumed that the invocation is "EELOAD <game ELF> <<launch args>>", coming from PS2LOGO, and we needn't do
		// anything more
	}
#if DEBUG_LAUNCHARG
	// This code fires in full/fast boot mode when EELOAD is called the first/only time. When EELOAD is not given any arguments,
	// it calls rom0:OSDSYS by default, which displays the Sony Computer Entertainment screen. OSDSYS then calls "EELOAD
	// rom0:PS2LOGO" and we end up above.
	else
		Console.WriteLn("eeloadHook: EELOAD was called with no arguments.");
#endif

	// If "fast boot" was chosen, then on EELOAD's first call we won't yet know what the game's ELF is. Find the name and write it
	// into EELOAD's memory.
	if (VMManager::Internal::IsFastBootInProgress() && elfname.empty())
	{
		const std::string& elf_override = VMManager::Internal::GetELFOverride();
		if (!elf_override.empty())
		{
			// The host: root should be directory containg the elf, so get only the filename part
			elfname = fmt::format("host:{}", Path::GetFileName(elf_override));
		}
		else
		{
			CDVDDiscType disc_type;
			std::string disc_elf;
			cdvdGetDiscInfo(nullptr, &disc_elf, nullptr, nullptr, nullptr, &disc_type);
			if (disc_type == CDVDDiscType::PS2Disc)
			{
				// only allow fast boot for PS2 games
				elfname = std::move(disc_elf);
			}
			else
			{
				Console.Warning(fmt::format("Not allowing fast boot for non-PS2 ELF {}", disc_elf));
			}
		}

		// When fast-booting, we insert the game's ELF name into EELOAD so that the game is called instead of the default call of
		// "rom0:OSDSYS"; any launch arguments supplied by the user will be inserted into EELOAD later by eeloadHook2()
		if (!elfname.empty())
		{
			// Find and save location of default/fallback call "rom0:OSDSYS"; to be used later by eeloadHook2()
			if (Arcade::IsActive())
			{
				// An arcade board's EELOAD names OSDSYS more than once: point every one of them at the game,
				// and let launch arguments go in at the last (PCSX2x6).
				g_osdsys_str = 0;
				for (u32 scan = EELOAD_START; scan < EELOAD_START + EELOAD_SIZE; scan += 8) // strings are 64-bit aligned
				{
					if (!strcmp((char*)PSM(scan), "rom0:OSDSYS"))
					{
						strcpy((char*)PSM(scan), elfname.c_str());
						g_osdsys_str = scan;
					}
				}
			}
			else
			{
				for (g_osdsys_str = EELOAD_START; g_osdsys_str < EELOAD_START + EELOAD_SIZE; g_osdsys_str += 8) // strings are 64-bit aligned
				{
					if (!strcmp((char*)PSM(g_osdsys_str), "rom0:OSDSYS"))
					{
						strcpy((char*)PSM(g_osdsys_str), elfname.c_str());
						break;
					}
				}
			}
		}
		else
		{
			// Stop fast forwarding if we're doing that for boot.
			VMManager::Internal::DisableFastBoot();
			AllowParams1 = true;
			AllowParams2 = true;
		}
	}

	VMManager::Internal::ELFLoadingOnCPUThread(std::move(elfname));

	if (CHECK_EXTRAMEM)
	{
		// Map extra memory.
		vtlb_VMap(Ps2MemSize::MainRam, Ps2MemSize::MainRam, Ps2MemSize::ExtraRam);

		// Map RAM mirrors for extra memory.
		vtlb_VMap(0x20000000 | Ps2MemSize::MainRam, Ps2MemSize::MainRam, Ps2MemSize::ExtraRam);
		vtlb_VMap(0x30000000 | Ps2MemSize::MainRam, Ps2MemSize::MainRam, Ps2MemSize::ExtraRam);
	}
}

// Called from recompilers; define is mandatory.
// Only called if g_SkipBiosHack is true
void eeloadHook2()
{
	if (EmuConfig.CurrentGameArgs.empty())
		return;

	if (!g_osdsys_str)
	{
		Console.WriteLn("eeloadHook2: Called before \"rom0:OSDSYS\" was found by eeloadHook()!");
		return;
	}

	const char *argString = EmuConfig.CurrentGameArgs.c_str();
	Console.WriteLn("eeloadHook2: Supplying launch argument(s) '%s' to ELF '%s'.", argString, (char *)PSM(g_osdsys_str));

	// Add args string after game's ELF name that was written over "rom0:OSDSYS" by eeloadHook(). In between the ELF name and args
	// string we insert a space character so that ParseArgumentString() has one continuous string to process.
	int game_len = strlen((char *)PSM(g_osdsys_str));
	memset(PSM(g_osdsys_str + game_len), 0x20, 1);
	strcpy((char *)PSM(g_osdsys_str + game_len + 1), EmuConfig.CurrentGameArgs.c_str());
#if DEBUG_LAUNCHARG
	Console.WriteLn("eeloadHook2: arg block is '%s'.", (char *)PSM(g_osdsys_str));
#endif
	int argc = ParseArgumentString(g_osdsys_str);

	// Back up 4 bytes from start of args block for every arg + 4 bytes for start of argv pointer block, write pointers
	uptr block_start = g_osdsys_str - (argc * 4);
	for (int a = 0; a < argc; a++)
	{
#if DEBUG_LAUNCHARG
		Console.WriteLn("eeloadHook2: Writing address %p to location %p.", g_argPtrs[a], block_start + (a * 4));
#endif
		memWrite32(block_start + (a * 4), g_argPtrs[a]);
	}

	// Save argc and argv as incoming arguments for EELOAD function which calls ExecPS2()
#if DEBUG_LAUNCHARG
	Console.WriteLn("eeloadHook2: Saving %d and %p in $a0 and $a1.", argc, block_start);
#endif
	cpuRegs.GPR.n.a0.SD[0] = argc;
	cpuRegs.GPR.n.a1.UD[0] = block_start;
}

inline bool isBranchOrJump(u32 addr)
{
	u32 op = memRead32(addr);
	const OPCODE& opcode = GetInstruction(op);

	// Return false for eret & syscall as they are branch type in pcsx2 debugging tools,
	// but shouldn't have delay slot in isBreakpointNeeded/isMemcheckNeeded.
	if ((opcode.flags == (IS_BRANCH | BRANCHTYPE_SYSCALL)) || (opcode.flags == (IS_BRANCH | BRANCHTYPE_ERET)))
		return false;

	return (opcode.flags & IS_BRANCH) != 0;
}

// The next two functions return 0 if no breakpoint is needed,
// 1 if it's needed on the current pc, 2 if it's needed in the delay slot
// 3 if needed in both

int isBreakpointNeeded(u32 addr)
{
	int bpFlags = 0;
	if (CBreakPoints::IsAddressBreakPoint(BREAKPOINT_EE, addr))
		bpFlags += 1;

	// there may be a breakpoint in the delay slot
	if (isBranchOrJump(addr) && CBreakPoints::IsAddressBreakPoint(BREAKPOINT_EE, addr+4))
		bpFlags += 2;

	return bpFlags;
}

int isMemcheckNeeded(u32 pc)
{
	if (CBreakPoints::GetNumMemchecks() == 0)
		return 0;

	u32 addr = pc;
	if (isBranchOrJump(addr))
		addr += 4;

	u32 op = memRead32(addr);
	const OPCODE& opcode = GetInstruction(op);

	if (opcode.flags & IS_MEMORY)
		return addr == pc ? 1 : 2;

	return 0;
}

#if defined(ENABLE_PINE_DEBUGGER) || defined(ENABLE_QT_DEBUGGER)
static u32 TouchedBytes(u32 op, u32& address)
{
	const auto& opcode = GetInstruction(op);
	u32 size;
	switch (opcode.flags & MEMTYPE_MASK)
	{
		case MEMTYPE_BYTE: size = 1; break;
		case MEMTYPE_HALF: size = 2; break;
		case MEMTYPE_WORD: size = 4; break;
		case MEMTYPE_DWORD: size = 8; break;
		case MEMTYPE_QWORD: size = 16; break;
		default: return 0;
	}

	if (size == 16)
		address &= ~15u;
	// The left/right opcodes merge only the addressed part of the aligned word.
	switch (op >> 26)
	{
		case 0x1a: case 0x22: case 0x2a: case 0x2c: // LDL, LWL, SWL, SDL
			size = (address & (size - 1)) + 1;
			address -= size - 1;
			break;
		case 0x1b: case 0x26: case 0x2e: case 0x2d: // LDR, LWR, SWR, SDR
			size -= address & (size - 1);
			break;
	}
	return size;
}

#ifdef ENABLE_PINE_DEBUGGER
static bool EEPhysical(u32 va, u32& address)
{
	const auto page = vtlb_private::vtlbdata.vmap[va >> vtlb_private::VTLB_PAGE_BITS];
	if (page.isHandler(va))
		return false;
	const uptr offset = page.assumePtr(va) - reinterpret_cast<uptr>(eeMem->Main);
	if (offset >= Ps2MemSize::ExposedRam)
		return false;
	address = static_cast<u32>(offset);
	return true;
}

void PinePoint::PrepareEE(u32 pc, u32 word, u32 va)
{
	Cancel(BREAKPOINT_EE);
	const u32 size = TouchedBytes(word, va);
	u32 address;
	if (size && EEPhysical(va, address))
		Stage(BREAKPOINT_EE, pc, word, va, address, size,
			(GetInstruction(word).flags & IS_STORE) ? MEMCHECK_WRITE : MEMCHECK_READ);
}
#endif

static bool CheckEEDataAccess(u32 pc, bool annulled)
{
	const int offset = isMemcheckNeeded(pc);
	if (!offset || (offset == 2 && annulled))
		return false;

	// A slot and its branch leave execution together. Check a possible slot
	// access at the branch, before either instruction has run.
	const u32 op = memRead32(offset == 2 ? pc + 4 : pc);
	const OPCODE& opcode = GetInstruction(op);
	const bool store = (opcode.flags & IS_STORE) != 0;

	const u32 base = (op >> 21) & 31;
	u32 value = cpuRegs.GPR.r[base].UL[0];
	if (offset == 2 && base)
	{
		const u32 branch = memRead32(pc);
		const u32 major = branch >> 26;
		if ((major == 0 && (branch & 63) == 9 && ((branch >> 11) & 31) == base) ||
			(base == 31 && (major == 3 || (major == 1 && ((branch >> 16) & 28) == 16))))
			value = pc + 8;
	}

	u32 address = value + static_cast<s16>(op);
	const u32 size = TouchedBytes(op, address);
	if (!size)
		return false;

	const u32 effective = address;
	for (const auto& check : CBreakPoints::GetMemChecks(BREAKPOINT_EE))
	{
#ifdef ENABLE_PINE_DEBUGGER
		if (check.pineChange || check.pineAfterAccess)
			continue;
		if (check.pine)
		{
			if (!EEPhysical(effective, address))
				continue;
		}
		else
#endif
			address = standardizeBreakpointAddress(effective);
		if (!check.result || !(check.memCond & (store ? MEMCHECK_WRITE : MEMCHECK_READ)))
			continue;
		if (address >= check.end || static_cast<u64>(address) + size <= check.start)
			continue;
		if (!check.pine && check.hasCond && !check.cond.Evaluate())
			continue;
		if (CBreakPoints::HandleMemCheckHit(BREAKPOINT_EE, check.start, check.end, offset == 2 ? pc + 4 : pc,
				address, size, store ? MEMCHECK_WRITE : MEMCHECK_READ, effective) && (check.result & MEMCHECK_BREAK))
		{
			CBreakPoints::SetBreakpointTriggered(true, BREAKPOINT_EE, check.pine,
				store ? MEMCHECK_WRITE : MEMCHECK_READ, address);
			return true;
		}
	}
	return false;
}

bool CheckEEDebugStop(u32 pc)
{
#ifdef ENABLE_PINE_DEBUGGER
	PinePoint::Dispatch dispatch(BREAKPOINT_EE, pc);
#endif
	if (CBreakPoints::CheckSkipFirst(BREAKPOINT_EE, pc))
	{
		CBreakPoints::ClearSkipFirst(BREAKPOINT_EE);
		CBreakPoints::CommitClearSkipFirst(BREAKPOINT_EE);
		return false;
	}

#ifdef ARCH_ARM64
	if (Cpu == &recCpu)
	{
		while (memRead32(pc) == 0x42000039)
		{
			if (CBreakPoints::IsAddressBreakPoint(BREAKPOINT_EE, pc))
			{
				const auto* condition = CBreakPoints::GetBreakPointCondition(BREAKPOINT_EE, pc);
				if ((!condition || condition->pine || condition->Evaluate()) && CBreakPoints::HandleBreakpointHit(BREAKPOINT_EE, pc))
				{
					CBreakPoints::SetBreakpointTriggered(true, BREAKPOINT_EE,
						CBreakPoints::IsPineBreakpoint(BREAKPOINT_EE, pc));
					return true;
				}
			}
			pc += 4;
		}
	}
#endif
	const auto& opcode = GetInstruction(memRead32(pc));
	const bool annulled = (opcode.flags & IS_BRANCH) && (opcode.flags & IS_LIKELY) &&
		!MIPSAnalyst::GetOpcodeInfo(&r5900Debug, pc).conditionMet;
	const int points = isBreakpointNeeded(pc) & (annulled ? 1 : 3);
	for (u32 index = 0; index < 2; index++)
	{
		if (!(points & (1 << index)))
			continue;
		const u32 target = pc + index * 4;
		const auto* condition = CBreakPoints::GetBreakPointCondition(BREAKPOINT_EE, target);
		if (condition && !condition->pine && !condition->Evaluate())
			continue;
		if (CBreakPoints::HandleBreakpointHit(BREAKPOINT_EE, target))
		{
			CBreakPoints::SetBreakpointTriggered(true, BREAKPOINT_EE,
				CBreakPoints::IsPineBreakpoint(BREAKPOINT_EE, target));
			return true;
		}
	}
	return CheckEEDataAccess(pc, annulled);
}
#endif
