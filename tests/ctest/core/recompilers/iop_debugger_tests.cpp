// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "harness/JitTestHarness.h"

#include "DebugTools/Breakpoints.h"

using namespace recompiler_tests;
using namespace mips;

namespace
{
	constexpr u32 pc = RecompilerTestEnvironment::kProgramPc;
	constexpr u32 data = RecompilerTestEnvironment::kScratchAddr;
	constexpr u32 park = RecompilerTestEnvironment::kParkingPc;

	struct Point
	{
		u32 start;
		u32 end;

		explicit Point(u32 address, u32 size = 0, MemCheckCondition access = MEMCHECK_INVALID)
			: start(address), end(size ? address + size : 0)
		{
			EXPECT_TRUE(CBreakPoints::AddPinePoint(BREAKPOINT_IOP, start, end, access, false));
		}

		~Point()
		{
			CBreakPoints::RemovePinePoint(BREAKPOINT_IOP, start, end, false);
			CBreakPoints::SetBreakpointTriggered(false);
			CBreakPoints::SetSkipFirst(BREAKPOINT_IOP, 0);
		}
	};

	void Resume(JitTestHarness& h)
	{
		CBreakPoints::SetBreakpointTriggered(false);
		CBreakPoints::SetSkipFirst(BREAKPOINT_IOP, psxRegs.pc);
		h.RunResume();
	}
}

TEST(IopDebugger, BreakBeforeInstructionAndResumeOnce)
{
	JitTestHarness h(JitTestHarness::Mode::JitOnly);
	h.SetGpr(reg::a0, 40);
	h.LoadProgram({ADDIU(reg::v0, reg::a0, 1), ADDIU(reg::v1, reg::zero, 7),
		ADDIU(reg::v0, reg::v0, 1)});
	Point point(pc + 8);
	h.Run();
	ASSERT_TRUE(CBreakPoints::GetPineTriggered());
	EXPECT_EQ(CBreakPoints::GetBreakpointTriggeredCpu(), BREAKPOINT_IOP);
	EXPECT_EQ(psxRegs.pc, pc + 8);
	EXPECT_EQ(psxRegs.cycle, 2u);
	EXPECT_EQ(psxRegs.iopCycleEE, 184);
	EXPECT_EQ(h.GetGprJit(reg::v0), 41u);
	EXPECT_EQ(h.GetGprJit(reg::v1), 7u);
	Resume(h);
	EXPECT_FALSE(CBreakPoints::GetPineTriggered());
	EXPECT_EQ(psxRegs.pc, park);
	EXPECT_EQ(h.GetGprJit(reg::v0), 42u);
}

TEST(IopDebugger, SlotBreakpointRestartsAtJump)
{
	JitTestHarness h(JitTestHarness::Mode::JitOnly);
	h.LoadProgram({J(pc + 12), ADDIU(reg::v0, reg::v0, 1), ADDIU(reg::v1, reg::zero, 99)});
	Point point(pc + 4);
	h.Run();
	ASSERT_TRUE(CBreakPoints::GetPineTriggered());
	EXPECT_EQ(psxRegs.pc, pc);
	EXPECT_EQ(h.GetGprJit(reg::v0), 0u);
	Resume(h);
	EXPECT_EQ(psxRegs.pc, park);
	EXPECT_EQ(h.GetGprJit(reg::v0), 1u);
	EXPECT_EQ(h.GetGprJit(reg::v1), 0u);
}

TEST(IopDebugger, DelaySlotWriteTakenAndFallthrough)
{
	for (u32 taken : {0u, 1u})
	{
		JitTestHarness h(JitTestHarness::Mode::JitOnly);
		h.SetGpr(reg::a0, 0xa0000000u + data + 8);
		h.SetGpr(reg::a1, taken);
		h.WriteU32(data, 0);
		h.LoadProgram({ADDIU(reg::v0, reg::zero, 7), BNE(reg::a1, reg::zero, 2),
			SW(reg::v0, -8, reg::a0), ADDIU(reg::v1, reg::zero, 1)});
		Point point(data + 2, 1, MEMCHECK_WRITE);
		h.Run();
		ASSERT_TRUE(CBreakPoints::GetPineTriggered());
		EXPECT_EQ(psxRegs.pc, pc + 4);
		EXPECT_EQ(CBreakPoints::GetTriggeredAccess(), MEMCHECK_WRITE);
		EXPECT_EQ(CBreakPoints::GetTriggeredAddress(), data);
		EXPECT_EQ(h.ReadU32(data), 0u);
		Resume(h);
		EXPECT_EQ(psxRegs.pc, park);
		EXPECT_EQ(h.ReadU32(data), 7u);
		EXPECT_EQ(h.GetGprJit(reg::v1), 1u - taken);
	}
}

TEST(IopDebugger, ReadWatchIgnoresStoresAndStopsAtLaterIteration)
{
	JitTestHarness h(JitTestHarness::Mode::JitOnly);
	h.SetGpr(reg::a0, 0x80000000u + data);
	h.WriteU32(data, 3);
	h.WriteU32(data + 4, 5);
	h.LoadProgram({SW(reg::zero, 4, reg::a0), LW(reg::v0, 0, reg::a0),
		J(pc + 4), ADDIU(reg::a0, reg::a0, 4)});
	Point point(data + 4, 4, MEMCHECK_READ);
	h.Run();
	ASSERT_TRUE(CBreakPoints::GetPineTriggered());
	EXPECT_EQ(CBreakPoints::GetTriggeredAccess(), MEMCHECK_READ);
	EXPECT_EQ(CBreakPoints::GetTriggeredAddress(), data + 4);
	EXPECT_EQ(psxRegs.pc, pc + 4);
	EXPECT_EQ(h.GetGprJit(reg::v0), 3u);
}

TEST(IopDebugger, InstallingAfterCompileAndRemovingBeforeResume)
{
	JitTestHarness h(JitTestHarness::Mode::JitOnly);
	h.LoadProgram({ADDIU(reg::v0, reg::v0, 1)});
	h.Run();
	{
		Point point(pc);
		psxRec.Reset();
		h.SetPc(pc);
		h.RunResume();
		ASSERT_TRUE(CBreakPoints::GetPineTriggered());
		EXPECT_EQ(h.GetGprJit(reg::v0), 1u);
	}
	psxRec.Reset();
	h.RunResume();
	EXPECT_EQ(h.GetGprJit(reg::v0), 2u);
	EXPECT_EQ(psxRegs.pc, park);
}

TEST(IopDebugger, ResumeSkipsExactlyOneLoopIteration)
{
	JitTestHarness h(JitTestHarness::Mode::JitOnly);
	h.LoadProgramNoTerm({ADDIU(reg::v0, reg::v0, 1), J(pc), NOP});
	Point point(pc);
	h.Run();
	ASSERT_TRUE(CBreakPoints::GetPineTriggered());
	Resume(h);
	EXPECT_TRUE(CBreakPoints::GetPineTriggered());
	EXPECT_EQ(psxRegs.pc, pc);
	EXPECT_EQ(h.GetGprJit(reg::v0), 1u);
}

TEST(IopDebugger, AliasUsesRuntimeInstructionAddress)
{
	JitTestHarness h(JitTestHarness::Mode::JitOnly);
	h.LoadProgram({ADDIU(reg::v0, reg::v0, 1), ADDIU(reg::v1, reg::v1, 1)});
	constexpr u32 cached = 0x80000000u + pc;
	Point point(cached + 4);
	h.Run();
	ASSERT_FALSE(CBreakPoints::GetPineTriggered());
	h.SetPc(cached);
	h.RunResume();
	ASSERT_TRUE(CBreakPoints::GetPineTriggered());
	EXPECT_EQ(psxRegs.pc, cached + 4);
	EXPECT_EQ(h.GetGprJit(reg::v0), 2u);
	EXPECT_EQ(h.GetGprJit(reg::v1), 1u);
}

TEST(IopDebugger, OnlyTouchedBytesOfPartialStore)
{
	JitTestHarness h(JitTestHarness::Mode::JitOnly);
	h.SetGpr(reg::a0, data);
	h.SetGpr(reg::v0, 0xaabbccddu);
	h.WriteU32(data, 0);
	h.LoadProgram({SWL(reg::v0, 1, reg::a0), SWR(reg::v0, 3, reg::a0)});
	Point point(data + 3, 1, MEMCHECK_WRITE);
	h.Run();
	ASSERT_TRUE(CBreakPoints::GetPineTriggered());
	EXPECT_EQ(psxRegs.pc, pc + 4);
	EXPECT_EQ(CBreakPoints::GetTriggeredAddress(), data + 3);
	EXPECT_EQ(h.ReadU32(data), 0x0000aabbu);
}

TEST(IopDebugger, LinkRegisterSuppliesDelaySlotAddress)
{
	JitTestHarness h(JitTestHarness::Mode::JitOnly);
	constexpr u32 word = ADDIU(reg::v1, reg::zero, 1);
	h.LoadProgramNoTerm({JAL(pc + 12), LW(reg::v0, 0, reg::ra), word, J(park), NOP});
	Point point(pc + 8, 4, MEMCHECK_READ);
	h.Run();
	ASSERT_TRUE(CBreakPoints::GetPineTriggered());
	EXPECT_EQ(psxRegs.pc, pc);
	EXPECT_EQ(CBreakPoints::GetTriggeredAddress(), pc + 8);
	EXPECT_EQ(h.GetGprJit(reg::ra), park);
	Resume(h);
	EXPECT_EQ(h.GetGprJit(reg::ra), pc + 8);
	EXPECT_EQ(h.GetGprJit(reg::v0), word);
	EXPECT_EQ(h.GetGprJit(reg::v1), 0u);
	EXPECT_EQ(psxRegs.pc, park);
}
