// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// MAC and STATUS after runs of COP2 macro FMACs, read through every path that
// can see them.
//
// The recompiler does not write MAC and STATUS per FMAC. A run of FMACs keeps
// its flag bits in registers and writes both words once, when something could
// read them: a CFC2 or CTC2 of either, VCALLMS, a divide-unit op, a store that
// can start VU0, any C call, any way out of the block. These tests read the
// words at each of those points, in the middle of a block and at its end, and
// compare them with the interpreter and with values worked out by hand.
//
// Seeds used throughout:
//   vf1 + vf2 = (-4, 0, 4, 5): sign in x, zero in y  -> MAC 0x84
//   vf4 + vf4 = ( 2, 4, 6, 8): neither               -> MAC 0x00
//   vf4 - vf4 = ( 0, 0, 0, 0): zero in every lane    -> MAC 0x0F
// STATUS: Z bit 0, S bit 1, ZS bit 6, SS bit 7.

#include "harness/EeRecTestHarness.h"
#include "harness/RecompilerTestEnvironment.h"

#include "R5900.h"
#include "VU.h"
#include "Config.h"
#include "vtlb.h"
#include "Hw.h"
#include "Memory.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <vector>

extern void (*g_eeHarnessEventTestHook)();
extern bool recEeBlockIsLoopResident(u32 pc_query);
extern bool recEeBlockHostInfo(u32 pc_query, uptr* fnptr, u32* host_size, uptr* lut_fnptr);

using namespace recompiler_tests;
using namespace mips;
using namespace mips::ee;

namespace {

constexpr u32 kPc = RecompilerTestEnvironment::kProgramPc;
constexpr u32 kScratch = RecompilerTestEnvironment::kScratchAddr;
constexpr u32 kMmioReg = 0x1000F000u; // INTC_STAT: harmless to read, W1C to write
constexpr u32 kXyzw = 0xF;

constexpr u32 kMacSz = 0x84; // vf1 + vf2
constexpr u32 kMacZero = 0x0F; // vf4 - vf4

// The run's three FMACs.
constexpr u32 SignZero(u32 fd = 3) { return VADD_C2(kXyzw, fd, 1, 2); }
constexpr u32 NoFlags(u32 fd = 5) { return VADD_C2(kXyzw, fd, 4, 4); }
constexpr u32 AllZero(u32 fd = 7) { return VSUB_C2(kXyzw, fd, 4, 4); }

bool s_hack = false;

struct ScopedFlagHack
{
	bool saved;
	explicit ScopedFlagHack(bool on)
		: saved(EmuConfig.Speedhacks.vuFlagHack)
	{
		EmuConfig.Speedhacks.vuFlagHack = on;
		s_hack = on;
	}
	~ScopedFlagHack()
	{
		EmuConfig.Speedhacks.vuFlagHack = saved;
		s_hack = false;
	}
};

void Seed(EeRecTestHarness& h)
{
	h.EnableVu0Capture();
	h.EnableCop1();
	h.SeedVu0Vf(1, -5.0f, 0.0f, 3.0f, 4.0f);
	h.SeedVu0Vf(2, 1.0f, 0.0f, 1.0f, 1.0f);
	h.SeedVu0Vf(4, 1.0f, 2.0f, 3.0f, 4.0f);
}

// With the flag hack on, the hack's own liveness drops the sticky bits of
// FMACs it judges unread (EeVu0Cop2MacroFlagHack.IntermediateStickyLossIsThe
// DocumentedHack), so the interpreter is no oracle: those runs are JIT-only and
// compare MAC and the current STATUS bits with the expected values. The
// stickies are compared with the hack off, against the interpreter as well.
u32 StatusMask(bool hack) { return hack ? 0x3Fu : 0xFFFu; }

void RunFor(EeRecTestHarness& h, bool hack)
{
	if (hack)
		h.RunJitNoDiff();
	else
		h.Run();
}

// The value a CFC2 left in `r`, and the expected one.
void ExpectRead(const EeRecTestHarness& h, u32 r, u32 want, u32 mask, const char* what)
{
	EXPECT_EQ(h.GetGprJit(r) & mask, want & mask) << "[jit] " << what;
	if (!s_hack)
		EXPECT_EQ(h.GetGprInterp(r) & mask, want & mask) << "[interp] " << what;
}

void ExpectFinal(const EeRecTestHarness& h, u32 mac, u32 status, u32 mask)
{
	EXPECT_EQ(h.GetVu0ViJit(REG_MAC_FLAG), mac) << "[jit] final MAC";
	EXPECT_EQ(h.GetVu0ViJit(REG_STATUS_FLAG) & mask, status & mask) << "[jit] final STATUS";
	if (s_hack)
		return;
	EXPECT_EQ(h.GetVu0ViInterp(REG_MAC_FLAG), mac) << "[interp] final MAC";
	EXPECT_EQ(h.GetVu0ViInterp(REG_STATUS_FLAG) & mask, status & mask) << "[interp] final STATUS";
}

// What VU0's MAC and STATUS held at the first event test, which the harness
// puts at every block tail.
struct EventSnapshot
{
	bool taken = false;
	u32 mac = 0;
	u32 status = 0;
};
EventSnapshot s_event;

void TakeEventSnapshot()
{
	if (s_event.taken)
		return;
	s_event.taken = true;
	s_event.mac = VU0.VI[REG_MAC_FLAG].UL;
	s_event.status = VU0.VI[REG_STATUS_FLAG].UL;
}

class EventHook
{
public:
	EventHook()
	{
		s_event = {};
		g_eeHarnessEventTestHook = TakeEventSnapshot;
	}
	~EventHook() { g_eeHarnessEventTestHook = nullptr; }
};

bool AnyFaultingPc()
{
	bool faulted = false;
	for (u32 a = kPc; a < kPc + 0x80; a += 4)
		faulted |= vtlb_IsFaultingPC(a);
	return faulted;
}

const bool kHackModes[] = {false, true};

} // namespace

// Readers in the middle of a block and at its end. The first pair of CFC2s
// sees the run of two FMACs, the second pair a run that starts after them.
TEST(EeVu0Cop2FlagRun, Cfc2InTheMiddleAndAtTheEnd)
{
	for (bool hack : kHackModes)
	{
		SCOPED_TRACE(hack ? "flag hack on" : "flag hack off");
		ScopedFlagHack sh(hack);
		EeRecTestHarness h;
		Seed(h);
		h.LoadProgram({
			SignZero(),
			NoFlags(),
			CFC2(reg::t0, REG_STATUS_FLAG),
			CFC2(reg::t1, REG_MAC_FLAG),
			NoFlags(),
			AllZero(),
			CFC2(reg::t2, REG_STATUS_FLAG),
			CFC2(reg::t3, REG_MAC_FLAG),
		});
		RunFor(h, hack);
		const u32 m = StatusMask(hack);
		ExpectRead(h, reg::t0, 0x0C0, m, "STATUS after S/Z then none");
		ExpectRead(h, reg::t1, 0x00, 0xFFFF, "MAC after S/Z then none");
		ExpectRead(h, reg::t2, 0x0C1, m, "STATUS after the second run");
		ExpectRead(h, reg::t3, kMacZero, 0xFFFF, "MAC after the second run");
		ExpectFinal(h, kMacZero, 0x0C1, m);
	}
}

TEST(EeVu0Cop2FlagRun, AccumulatorLastWriterAndReaderOrder)
{
	for (bool hack : kHackModes)
	{
		SCOPED_TRACE(hack ? "flag hack on" : "flag hack off");
		ScopedFlagHack sh(hack);
		EeRecTestHarness h;
		Seed(h);
		h.LoadProgram({
			NoFlags(),
			VADDA_C2(kXyzw, 1, 2),
			CFC2(reg::t0, REG_MAC_FLAG),
			CFC2(reg::t1, REG_STATUS_FLAG),
			VMULA_C2(kXyzw, 4, 4),
			VMSUBA_C2(kXyzw, 4, 4), // ACC - vf4 * vf4 = 0
			CFC2(reg::t2, REG_STATUS_FLAG),
			CFC2(reg::t3, REG_MAC_FLAG),
			VADDA_C2(kXyzw, 1, 2),
			NoFlags(8),
		});
		RunFor(h, hack);
		const u32 m = StatusMask(hack);
		ExpectRead(h, reg::t0, kMacSz, 0xffff, "MAC after ADDA");
		ExpectRead(h, reg::t1, 0xc3, m, "STATUS after ADDA");
		ExpectRead(h, reg::t2, 0xc1, m, "STATUS after MSUBA");
		ExpectRead(h, reg::t3, kMacZero, 0xffff, "MAC after MSUBA");
		ExpectFinal(h, 0, 0xc0, m);
	}
}

// The current bits are the last FMAC's, the sticky bits every FMAC's.
TEST(EeVu0Cop2FlagRun, CurrentIsTheLastStickyIsEvery)
{
	ScopedFlagHack sh(false);
	EeRecTestHarness h;
	Seed(h);
	h.LoadProgram({
		AllZero(),
		NoFlags(),
		SignZero(),
		NoFlags(),
		SignZero(8),
		CFC2(reg::t0, REG_STATUS_FLAG),
		CFC2(reg::t1, REG_MAC_FLAG),
	});
	h.Run();
	ExpectRead(h, reg::t0, 0x0C3, 0xFFF, "STATUS");
	ExpectRead(h, reg::t1, kMacSz, 0xFFFF, "MAC");
}

// A run that ends at the block's end: the words in memory when the event test
// runs at the tail must already be the run's, whichever way the block leaves.
TEST(EeVu0Cop2FlagRun, BlockExitWritesTheRun)
{
	struct Case
	{
		const char* name;
		std::vector<u32> prog;
		u32 mac;
		u32 status;
		// The flag hack's pass takes the delay slot of a likely branch for the
		// last writer before the block's end, so on the not-taken path it has
		// already called the FMAC before the branch dead.
		bool hackExact = true;
	};
	const Case cases[] = {
		{"branch, nop in the delay slot",
			{SignZero(), NoFlags(), BEQ(reg::zero, reg::zero, 1), NOP, CFC2(reg::t0, REG_STATUS_FLAG)},
			0x00, 0x0C0},
		{"branch, FMAC in the delay slot",
			{SignZero(), NoFlags(), BEQ(reg::zero, reg::zero, 1), AllZero(), CFC2(reg::t0, REG_STATUS_FLAG)},
			kMacZero, 0x0C1},
		{"likely branch taken, FMAC in the delay slot",
			{SignZero(), NoFlags(), BEQL(reg::zero, reg::zero, 1), AllZero(), CFC2(reg::t0, REG_STATUS_FLAG)},
			kMacZero, 0x0C1},
		{"likely branch not taken, FMAC in the skipped delay slot",
			{NoFlags(), SignZero(), BNEL(reg::zero, reg::zero, 1), AllZero(), CFC2(reg::t0, REG_STATUS_FLAG)},
			kMacSz, 0x0C3, /*hackExact=*/false},
		{"jump, FMAC in the delay slot",
			{SignZero(), NoFlags(), J(kPc + 4 * 4), SignZero(8), CFC2(reg::t0, REG_STATUS_FLAG)},
			kMacSz, 0x0C3},
	};
	for (bool hack : kHackModes)
	{
		for (const Case& c : cases)
		{
			if (hack && !c.hackExact)
				continue;
			SCOPED_TRACE(c.name);
			SCOPED_TRACE(hack ? "flag hack on" : "flag hack off");
			ScopedFlagHack sh(hack);
			EventHook hook;
			EeRecTestHarness h;
			Seed(h);
			h.LoadProgram(c.prog);
			RunFor(h, hack);
			const u32 m = StatusMask(hack);
			ASSERT_TRUE(s_event.taken) << "no event test ran";
			EXPECT_EQ(s_event.mac, c.mac) << "MAC at the event test";
			EXPECT_EQ(s_event.status & m, c.status & m) << "STATUS at the event test";
			ExpectRead(h, reg::t0, c.status, m, "STATUS read in the next block");
			ExpectFinal(h, c.mac, c.status, m);
		}
	}
}

// A conditional branch the recompiler continues through (a superblock): the
// taken arm leaves through an outlined side exit, the other runs on.
TEST(EeVu0Cop2FlagRun, SuperblockSideExitWritesTheRun)
{
	for (bool hack : kHackModes)
	{
		for (bool taken : {false, true})
		{
			SCOPED_TRACE(taken ? "side exit taken" : "side exit not taken");
			SCOPED_TRACE(hack ? "flag hack on" : "flag hack off");
			ScopedFlagHack sh(hack);
			EventHook hook;
			EeRecTestHarness h;
			Seed(h);
			h.SetGpr64(reg::t5, taken ? static_cast<u64>(-1) : 1);
			h.LoadProgram({
				SignZero(),
				NoFlags(),
				BLTZ(reg::t5, 3),
				ORI(reg::t6, reg::t6, 1),
				AllZero(),
				NOP,
				CFC2(reg::t0, REG_STATUS_FLAG),
				CFC2(reg::t1, REG_MAC_FLAG),
			});
			RunFor(h, hack);
			const u32 m = StatusMask(hack);
			const u32 status = taken ? 0x0C0 : 0x0C1;
			const u32 mac = taken ? 0x00 : kMacZero;
			ExpectRead(h, reg::t0, status, m, "STATUS");
			ExpectRead(h, reg::t1, mac, 0xFFFF, "MAC");
			ASSERT_TRUE(s_event.taken);
			EXPECT_EQ(s_event.mac, mac) << "MAC at the first event test";
			EXPECT_EQ(s_event.status & m, status & m) << "STATUS at the first event test";
		}
	}
}

// A load that faults out of fastmem into the vtlb handler, between FMACs of one
// run: the run's registers survive the handler's C call.
TEST(EeVu0Cop2FlagRun, FastmemFaultInsideTheRun)
{
	for (bool hack : kHackModes)
	{
		SCOPED_TRACE(hack ? "flag hack on" : "flag hack off");
		ScopedFlagHack sh(hack);
		EeRecTestHarness h;
		Seed(h);
		psHu32(kMmioReg) = 0;
		h.SetGpr64(reg::a1, kMmioReg);
		h.SetGpr64(reg::a0, kScratch);
		h.SetFprBits(6, 0x40400000u);
		vtlb_ClearLoadStoreInfo();
		h.LoadProgram({
			SignZero(),
			LW(reg::t4, 0, reg::a1), // faults, thunk, C handler
			NoFlags(),
			SWC1(6, 0, reg::a1), // faults too; a store that is not a VU0 starter
			AllZero(8),
			LW(reg::t4, 4, reg::a1),
			NoFlags(9),
			CFC2(reg::t0, REG_STATUS_FLAG),
			CFC2(reg::t1, REG_MAC_FLAG),
		});
		RunFor(h, hack);
		EXPECT_TRUE(AnyFaultingPc()) << "the MMIO accesses did not take the fastmem fault path";
		const u32 m = StatusMask(hack);
		ExpectRead(h, reg::t0, 0x0C0, m, "STATUS");
		ExpectRead(h, reg::t1, 0x00, 0xFFFF, "MAC");
	}
}

// VCALLMS starts VU0 with the macro flags in its flag instances. The micro
// program reads them back into VI registers.
TEST(EeVu0Cop2FlagRun, VcallmsStartsVu0WithTheRunsFlags)
{
	for (bool hack : kHackModes)
	{
		SCOPED_TRACE(hack ? "flag hack on" : "flag hack off");
		ScopedFlagHack sh(hack);
		EeRecTestHarness h;
		Seed(h);
		h.SeedVu0Vi(1, 0x7FFF);
		h.SeedVu0Microprogram(0, {
			vu::VuOp{vu::VFMAND_L(/*it*/3, /*is*/1), vu::VNOP_U()},
			vu::VuOp{vu::VFSAND_L(/*it*/4, 0xFFF), vu::VNOP_U()},
			vu::EBitNopPair(),
		});
		h.LoadProgram({
			AllZero(),
			NoFlags(),
			SignZero(),
			VCALLMS(0),
			CFC2(reg::t0, 3),
			CFC2(reg::t1, 4),
		});
		RunFor(h, hack);
		const u32 m = StatusMask(hack);
		EXPECT_EQ(h.GetGprJit(reg::t0), kMacSz) << "MAC seen by VU0";
		EXPECT_EQ(h.GetGprJit(reg::t1) & m, 0x0C3u & m) << "STATUS seen by VU0";
		if (!hack)
		{
			EXPECT_EQ(h.GetGprJit(reg::t0), h.GetGprInterp(reg::t0)) << "MAC seen by VU0";
			EXPECT_EQ(h.GetGprJit(reg::t1), h.GetGprInterp(reg::t1)) << "STATUS seen by VU0";
		}
	}
}

// A divide-unit op reads and writes STATUS itself: the run before it is
// written first, and a run after it starts from what it left.
TEST(EeVu0Cop2FlagRun, DivideUnitOpBetweenRuns)
{
	ScopedFlagHack sh(false);
	EeRecTestHarness h;
	Seed(h);
	h.SeedVu0Vf(10, 2.0f, 4.0f, 0.0f, 0.0f);
	h.LoadProgram({
		SignZero(),
		NoFlags(),
		VDIV_C2(/*fsf*/0, /*ftf*/1, /*fs*/10, /*ft*/10), // 2/4, clean
		CFC2(reg::t0, REG_STATUS_FLAG),
		AllZero(),
		VSQRT_C2(/*ftf*/1, /*ft*/10), // clean
		NoFlags(),
		CFC2(reg::t1, REG_STATUS_FLAG),
		CFC2(reg::t2, REG_MAC_FLAG),
	});
	h.Run();
	ExpectRead(h, reg::t0, 0x0C0, 0xFFF, "STATUS after the divide");
	ExpectRead(h, reg::t1, 0x0C0, 0xFFF, "STATUS after the second run");
	ExpectRead(h, reg::t2, 0x00, 0xFFFF, "MAC after the second run");
}

// CTC2 to STATUS keeps the low six bits and replaces the sticky ones: it has
// to see the run's current bits, and the next run builds on what it wrote.
TEST(EeVu0Cop2FlagRun, Ctc2StatusInsideTheRun)
{
	ScopedFlagHack sh(false);
	EeRecTestHarness h;
	Seed(h);
	h.SetGpr64(reg::t4, 0x040); // ZS only
	h.LoadProgram({
		SignZero(),
		CTC2(reg::t4, REG_STATUS_FLAG),
		CFC2(reg::t0, REG_STATUS_FLAG),
		NoFlags(),
		CFC2(reg::t1, REG_STATUS_FLAG),
	});
	h.Run();
	ExpectRead(h, reg::t0, 0x043, 0xFFF, "STATUS after CTC2");
	ExpectRead(h, reg::t1, 0x040, 0xFFF, "STATUS after the next FMAC");
}

// Stores that can start VU0 through VIF0 end the run; other memory traffic and
// the transfers do not need to. Every combination reads the same words.
TEST(EeVu0Cop2FlagRun, StoresAndTransfersInsideTheRun)
{
	for (bool hack : kHackModes)
	{
		SCOPED_TRACE(hack ? "flag hack on" : "flag hack off");
		ScopedFlagHack sh(hack);
		EeRecTestHarness h;
		Seed(h);
		h.SetGpr64(reg::a0, kScratch);
		h.LoadProgram({
			SignZero(),
			SW(reg::t4, 0, reg::a0),
			NoFlags(),
			SD(reg::t4, 8, reg::a0),
			SignZero(8),
			SQC2(3, 0x10, reg::a0),
			NoFlags(9),
			LQC2(11, 0x10, reg::a0),
			QMFC2(reg::t5, 11),
			AllZero(),
			QMTC2(reg::t5, 12),
			SB(reg::t4, 0x20, reg::a0),
			NoFlags(10),
			CFC2(reg::t0, REG_STATUS_FLAG),
			CFC2(reg::t1, REG_MAC_FLAG),
		});
		RunFor(h, hack);
		const u32 m = StatusMask(hack);
		ExpectRead(h, reg::t0, 0x0C0, m, "STATUS");
		ExpectRead(h, reg::t1, 0x00, 0xFFFF, "MAC");
	}
}

// An interlocked transfer makes every COP2 op of the block a VU0 sync site, and
// each sync is a C call: every FMAC ends its own run.
TEST(EeVu0Cop2FlagRun, InterlockedBlockSyncsInsideTheRun)
{
	for (bool hack : kHackModes)
	{
		SCOPED_TRACE(hack ? "flag hack on" : "flag hack off");
		ScopedFlagHack sh(hack);
		EeRecTestHarness h;
		Seed(h);
		h.LoadProgram({
			SignZero(),
			QMFC2_I(reg::t5, 3),
			NoFlags(),
			AllZero(),
			CFC2_I(reg::t0, REG_STATUS_FLAG),
			NoFlags(9),
			CFC2(reg::t1, REG_STATUS_FLAG),
			CFC2(reg::t2, REG_MAC_FLAG),
		});
		RunFor(h, hack);
		const u32 m = StatusMask(hack);
		ExpectRead(h, reg::t0, 0x0C1, m, "STATUS");
		ExpectRead(h, reg::t1, 0x0C0, m, "STATUS");
		ExpectRead(h, reg::t2, 0x00, 0xFFFF, "MAC");
	}
}

// VU0 still running a program when the run starts: the program finishes first,
// its flags are the base the run builds on.
TEST(EeVu0Cop2FlagRun, Vu0ProgramFinishesBeforeTheRun)
{
	ScopedFlagHack sh(false);
	EeRecTestHarness h;
	Seed(h);
	std::vector<vu::VuOp> micro;
	for (int i = 0; i < 40; i++)
		micro.push_back(vu::NopPair());
	micro.push_back(vu::VuOp{0, vu::VADD_U(vu::mask::xyzw, /*fd*/13, /*fs*/1, /*ft*/2)}); // S/Z
	micro.push_back(vu::EBitNopPair());
	micro.push_back(vu::NopPair());
	u32 off = 0;
	for (const vu::VuOp& op : micro)
	{
		h.SeedVu0Microprogram(off, {op});
		off += 8;
	}
	h.LoadProgram({
		VCALLMS(0),
		NoFlags(),
		NoFlags(9),
		CFC2(reg::t0, REG_STATUS_FLAG),
		CFC2(reg::t1, REG_MAC_FLAG),
	});
	h.Run();
	EXPECT_EQ(h.GetGprJit(reg::t0), h.GetGprInterp(reg::t0)) << "STATUS";
	EXPECT_EQ(h.GetGprJit(reg::t1), h.GetGprInterp(reg::t1)) << "MAC";
	EXPECT_EQ(h.GetGprJit(reg::t1), 0u) << "MAC is the macro run's";
	EXPECT_EQ(h.GetGprJit(reg::t0) & 0xC3u, 0xC0u) << "the program's stickies under the run's current bits";
}

// An FMAC with an empty dest mask writes MAC 0 and clears the current bits,
// keeping the stickies, also as the last op of a run.
TEST(EeVu0Cop2FlagRun, EmptyDestMaskEndsTheRun)
{
	ScopedFlagHack sh(false);
	EeRecTestHarness h;
	Seed(h);
	h.LoadProgram({
		SignZero(),
		VADD_C2(0x0, 5, 1, 2),
		CFC2(reg::t0, REG_STATUS_FLAG),
		CFC2(reg::t1, REG_MAC_FLAG),
		VADD_C2(0x0, 5, 1, 2),
		CFC2(reg::t2, REG_STATUS_FLAG),
	});
	h.Run();
	ExpectRead(h, reg::t0, 0x0C0, 0xFFF, "STATUS");
	ExpectRead(h, reg::t1, 0x00, 0xFFFF, "MAC");
	ExpectRead(h, reg::t2, 0x0C0, 0xFFF, "STATUS, run of one empty-mask FMAC");
}

// A block that loops on itself: the back-edge leaves the run written.
TEST(EeVu0Cop2FlagRun, LoopBackEdge)
{
	for (bool hack : kHackModes)
	{
		SCOPED_TRACE(hack ? "flag hack on" : "flag hack off");
		ScopedFlagHack sh(hack);
		EeRecTestHarness h;
		Seed(h);
		h.SetGpr64(reg::t4, 3);
		h.LoadProgram({
			NoFlags(),
			SignZero(),
			ADDIU(reg::t4, reg::t4, -1),
			BNE(reg::t4, reg::zero, -4),
			NoFlags(9),
			CFC2(reg::t0, REG_STATUS_FLAG),
			CFC2(reg::t1, REG_MAC_FLAG),
		});
		RunFor(h, hack);
		const u32 m = StatusMask(hack);
		ExpectRead(h, reg::t0, 0x0C0, m, "STATUS");
		ExpectRead(h, reg::t1, 0x00, 0xFFFF, "MAC");
	}
}

// The same loop with a body whose flags differ per iteration: zero in every
// lane the first time round, nothing after. The first iteration's sticky ZS
// has to survive the back-edge into the iterations that follow.
TEST(EeVu0Cop2FlagRun, LoopBackEdgeCarriesTheStickyBits)
{
	for (bool hack : kHackModes)
	{
		SCOPED_TRACE(hack ? "flag hack on" : "flag hack off");
		ScopedFlagHack sh(hack);
		// Earlier tests rewrote the program page, which leaves it in manual
		// protection mode, and a manually protected block is never compiled
		// as a resident loop.
		recCpu.Reset();
		mmap_ResetBlockTracking();
		EeRecTestHarness h;
		Seed(h);
		h.SeedVu0Vf(6, -1.0f, -2.0f, -3.0f, -4.0f);
		h.SetGpr64(reg::t4, 3);
		h.SetGpr64(reg::a0, kScratch);
		// The store keeps the loop from reading as an idle loop, which the
		// recompiler fast-forwards instead of compiling as a resident loop.
		h.LoadProgram({
			VADD_C2(kXyzw, 6, 6, 4), // (0,0,0,0), then (1,2,3,4), then (2,4,6,8)
			SQC2(6, 0, reg::a0),
			ADDIU(reg::t4, reg::t4, -1),
			BNE(reg::t4, reg::zero, -4),
			NOP,
			CFC2(reg::t0, REG_STATUS_FLAG),
			CFC2(reg::t1, REG_MAC_FLAG),
		});
		RunFor(h, hack);
		EXPECT_TRUE(recEeBlockIsLoopResident(kPc)) << "the loop did not take the resident back-edge";
		const u32 m = StatusMask(hack);
		ExpectRead(h, reg::t0, 0x040, m, "STATUS");
		ExpectRead(h, reg::t1, 0x00, 0xFFFF, "MAC");
	}
}

namespace {
// A vtlb handler that does what AAPCS64 allows any C callee to do with the
// caller-saved vector registers: overwrite them. q16-q31 and the upper halves
// of q8-q15 are the callee's.
void ClobberCallerSavedVectors()
{
#if defined(__aarch64__) && !defined(_MSC_VER)
	asm volatile(
		"movi v16.2d, #0xffffffffffffffff\n movi v17.2d, #0xffffffffffffffff\n"
		"movi v18.2d, #0xffffffffffffffff\n movi v19.2d, #0xffffffffffffffff\n"
		"movi v20.2d, #0xffffffffffffffff\n movi v21.2d, #0xffffffffffffffff\n"
		"movi v22.2d, #0xffffffffffffffff\n movi v23.2d, #0xffffffffffffffff\n"
		"movi v24.2d, #0xffffffffffffffff\n movi v25.2d, #0xffffffffffffffff\n"
		"movi v26.2d, #0xffffffffffffffff\n movi v27.2d, #0xffffffffffffffff\n"
		"movi v28.2d, #0xffffffffffffffff\n movi v29.2d, #0xffffffffffffffff\n"
		"movi v30.2d, #0xffffffffffffffff\n movi v31.2d, #0xffffffffffffffff\n"
		::: "v16", "v17", "v18", "v19", "v20", "v21", "v22", "v23",
		    "v24", "v25", "v26", "v27", "v28", "v29", "v30", "v31");
#endif
}
mem8_t ClobR8(u32) { ClobberCallerSavedVectors(); return 0; }
mem16_t ClobR16(u32) { ClobberCallerSavedVectors(); return 0; }
mem32_t ClobR32(u32) { ClobberCallerSavedVectors(); return 0; }
mem64_t ClobR64(u32) { ClobberCallerSavedVectors(); return 0; }
RETURNS_R128 ClobR128(u32) { ClobberCallerSavedVectors(); return r128_zero(); }
void ClobW8(u32, mem8_t) { ClobberCallerSavedVectors(); }
void ClobW16(u32, mem16_t) { ClobberCallerSavedVectors(); }
void ClobW32(u32, mem32_t) { ClobberCallerSavedVectors(); }
void ClobW64(u32, mem64_t) { ClobberCallerSavedVectors(); }
void TAKES_R128 ClobW128(u32, r128) { ClobberCallerSavedVectors(); }

// Points the handler of INTC_STAT's page at the clobbering functions for the
// life of the object; memBindConditionalHandlers puts the real ones back.
class ClobberingMmioPage
{
public:
	ClobberingMmioPage()
	{
		const auto vmv = vtlb_private::vtlbdata.vmap[kMmioReg >> vtlb_private::VTLB_PAGE_BITS];
		vtlb_ReassignHandler(vmv.assumeHandlerGetID(), ClobR8, ClobR16, ClobR32, ClobR64, ClobR128,
			ClobW8, ClobW16, ClobW32, ClobW64, ClobW128);
	}
	~ClobberingMmioPage() { memBindConditionalHandlers(); }
};
} // namespace

// A fastmem fault in the middle of a run whose handler uses every caller-saved
// vector register: the thunk must keep the run's registers across it. JIT
// only, against hand-worked values (the interpreter has no thunk).
TEST(EeVu0Cop2FlagRun, FastmemFaultHandlerClobbersVectorRegisters)
{
#if !defined(__aarch64__) || defined(_MSC_VER)
	GTEST_SKIP() << "the clobbering handler is AArch64 GCC/Clang inline assembly";
#endif
	for (bool hack : kHackModes)
	{
		SCOPED_TRACE(hack ? "flag hack on" : "flag hack off");
		ScopedFlagHack sh(hack);
		EeRecTestHarness h;
		Seed(h);
		h.SetGpr64(reg::a1, kMmioReg);
		vtlb_ClearLoadStoreInfo();
		h.LoadProgram({
			SignZero(),
			AllZero(8),
			LW(reg::t4, 0, reg::a1), // faults; the handler clobbers q16-q31
			NoFlags(),
			CFC2(reg::t0, REG_STATUS_FLAG),
			CFC2(reg::t1, REG_MAC_FLAG),
		});
		{
			ClobberingMmioPage clobber;
			h.RunJitNoDiff();
		}
		EXPECT_TRUE(AnyFaultingPc()) << "the MMIO load did not take the fastmem fault path";
		EXPECT_EQ(h.GetGprJit(reg::t0) & StatusMask(hack), 0x0C0u & StatusMask(hack)) << "STATUS";
		EXPECT_EQ(h.GetGprJit(reg::t1), 0u) << "MAC";
	}
}

// vuClampMode 4 models MAC U and O. A product past the top of the range raises
// O in its lane and in STATUS, current and sticky; a later in-range FMAC clears
// the current one only.
TEST(EeVu0Cop2FlagRun, ExactModeOverflowInTheRun)
{
	ScopedFlagHack sh(false);
	EeRecTestHarness h;
	Seed(h);
	h.SetVu0ClampMode(4);
	h.SeedVu0VfBits(10, 0x7F000000u, 0x3F800000u, 0x3F800000u, 0x3F800000u);
	h.SeedVu0VfBits(11, 0x7F000000u, 0x3F800000u, 0x3F800000u, 0x3F800000u);
	h.LoadProgram({
		VMUL_C2(kXyzw, 12, 10, 11), // x overflows
		CFC2(reg::t0, REG_STATUS_FLAG),
		CFC2(reg::t1, REG_MAC_FLAG),
		VMUL_C2(kXyzw, 13, 4, 4), // in range
		NoFlags(),
		CFC2(reg::t2, REG_STATUS_FLAG),
		CFC2(reg::t3, REG_MAC_FLAG),
	});
	h.Run();
	EXPECT_EQ(h.GetGprJit(reg::t1) & 0x8000u, 0x8000u) << "MAC O in x";
	EXPECT_EQ(h.GetGprJit(reg::t0) & 0x208u, 0x208u) << "STATUS O current and sticky";
	EXPECT_EQ(h.GetGprJit(reg::t3), 0u) << "MAC after the in-range ops";
	EXPECT_EQ(h.GetGprJit(reg::t2) & 0x208u, 0x200u) << "STATUS keeps OS, drops O";
	for (u32 r : {reg::t0, reg::t1, reg::t2, reg::t3})
		EXPECT_EQ(h.GetGprJit(r), h.GetGprInterp(r)) << "r" << r;
}

// The shape: a run of FMACs with the flag hack off writes MAC and STATUS once,
// not once per FMAC.
TEST(EeVu0Cop2FlagRun, RunWritesMacAndStatusOnce)
{
	ScopedFlagHack sh(false);
	EeRecTestHarness h;
	Seed(h);
	h.LoadProgram({
		SignZero(), NoFlags(), AllZero(), SignZero(8),
		NoFlags(9), AllZero(10), SignZero(11), NoFlags(12),
	});
	h.Run();
	ExpectFinal(h, 0x00, 0x0C0, 0xFFF);

	uptr fn = 0, lut = 0;
	u32 size = 0;
	ASSERT_TRUE(recEeBlockHostInfo(kPc, &fn, &size, &lut));
	const auto offset = [](const void* p) {
		return static_cast<u32>(reinterpret_cast<const u8*>(p) - reinterpret_cast<const u8*>(&VU0));
	};
	const u32 macOff = offset(&VU0.VI[REG_MAC_FLAG]);
	const u32 statusOff = offset(&VU0.VI[REG_STATUS_FLAG]);
	// STR (immediate, unsigned offset) of a W or an S register off x24 (&VU0).
	const auto isStore32To = [](u32 w, u32 off) {
		const u32 base = (w & 0xFFC003E0u);
		const bool str32 = base == (0xB9000000u | (24u << 5)) || base == (0xBD000000u | (24u << 5));
		return str32 && ((w >> 10) & 0xFFF) * 4 == off;
	};
	u32 macStores = 0, statusStores = 0;
	const u32* code = reinterpret_cast<const u32*>(fn);
	for (u32 i = 0; i < size / 4; i++)
	{
		macStores += isStore32To(code[i], macOff);
		statusStores += isStore32To(code[i], statusOff);
	}
	EXPECT_EQ(macStores, 1u) << "stores to VI[MAC] in a block of eight FMACs";
	EXPECT_EQ(statusStores, 1u) << "stores to VI[STATUS] in a block of eight FMACs";
}
