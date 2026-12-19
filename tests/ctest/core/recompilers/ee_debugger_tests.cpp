// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "harness/EeRecTestHarness.h"
#include "DebugTools/Breakpoints.h"
#include "Memory.h"
#include "vtlb.h"
#include "R5900.h"

#include <gtest/gtest.h>

using namespace recompiler_tests;
using namespace mips;

namespace
{
	constexpr u32 start = RecompilerTestEnvironment::kProgramPc;
	constexpr u32 data = 0x00140000;

	class EeDebugger : public ::testing::Test
	{
	protected:
		void TearDown() override
		{
			CBreakPoints::RemovePinePoint(BREAKPOINT_EE, start + 4, 0, false);
			CBreakPoints::RemovePinePoint(BREAKPOINT_EE, start + 8, 0, true);
			CBreakPoints::RemovePinePoint(BREAKPOINT_EE, data, data + 4, false);
			CBreakPoints::SetBreakpointTriggered(false);
			CBreakPoints::SetSkipFirst(BREAKPOINT_EE, 0);
			recCpu.Reset();
		}
	};

	TEST_F(EeDebugger, WarmBlockStopsBeforeInstructionAndResumesOnce)
	{
		EeRecTestHarness h;
		h.LoadProgram({ADDIU(reg::a0, reg::zero, 9), ADDIU(reg::a0, reg::a0, 2), ADDIU(reg::v0, reg::a0, 1)});
		h.RunJitNoDiff();
		ASSERT_EQ(h.GetGprJit(reg::a0), 11u);
		ASSERT_TRUE(CBreakPoints::AddPinePoint(BREAKPOINT_EE, start + 4, 0, MEMCHECK_READ, false));
		recCpu.Reset();
		h.RunJitNoDiff(EeRecTestHarness::RunMode::PreserveCache);
		EXPECT_TRUE(CBreakPoints::GetBreakpointTriggered());
		EXPECT_EQ(h.JitSnapshot().regs.pc, start + 4);
		EXPECT_EQ(h.GetGprJit(reg::a0), 9u);

		CBreakPoints::SetBreakpointTriggered(false);
		CBreakPoints::SetSkipFirst(BREAKPOINT_EE, start + 4);
		h.RunJitNoDiff(EeRecTestHarness::RunMode::PreserveCache);
		EXPECT_FALSE(CBreakPoints::GetBreakpointTriggered());
		EXPECT_EQ(h.GetGprJit(reg::v0), 12u);
		h.RunJitNoDiff(EeRecTestHarness::RunMode::PreserveCache);
		EXPECT_TRUE(CBreakPoints::GetBreakpointTriggered());
	}

	TEST_F(EeDebugger, MemoryPointReadsPinnedAddressBeforeStore)
	{
		EeRecTestHarness h;
		h.SetGpr64(reg::a0, data - 4);
		h.SetGpr64(reg::a1, 77);
		memWrite32(data, 44);
		h.LoadProgram({ADDIU(reg::a0, reg::a0, 4), SW(reg::a1, 0, reg::a0), LW(reg::v0, 0, reg::a0)});
		ASSERT_TRUE(CBreakPoints::AddPinePoint(BREAKPOINT_EE, data, data + 4, MEMCHECK_WRITE, false));
		h.RunJitNoDiff();
		EXPECT_TRUE(CBreakPoints::GetBreakpointTriggered());
		EXPECT_EQ(h.JitSnapshot().regs.pc, start + 4);
		EXPECT_EQ(h.GetGprJit(reg::a0), data);
		EXPECT_EQ(memRead32(data), 44u);
	}

	TEST_F(EeDebugger, PartialStoreReportsOnlyGuestBytesWritten)
	{
		EeRecTestHarness h;
		h.SetGpr64(reg::a0, data);
		h.LoadProgram({IType(0x2a, reg::a0, reg::a1, 1), NOP}); // SWL writes bytes 0 and 1.
		ASSERT_TRUE(CBreakPoints::AddPinePoint(BREAKPOINT_EE, data + 2, data + 4, MEMCHECK_WRITE, false));
		h.RunJitNoDiff();
		EXPECT_FALSE(CBreakPoints::GetBreakpointTriggered());
		CBreakPoints::RemovePinePoint(BREAKPOINT_EE, data + 2, data + 4, false);
	}

	TEST_F(EeDebugger, DataPointFollowsRemappedGuestPage)
	{
		constexpr u32 alias = 0x00640000;
		EeRecTestHarness h;
		h.SetGpr64(reg::a0, alias);
		h.LoadProgram({SW(reg::a1, 0, reg::a0), NOP});
		ASSERT_TRUE(CBreakPoints::AddPinePoint(BREAKPOINT_EE, data, data + 4, MEMCHECK_WRITE, false));
		vtlb_VMap(alias, data, 4096);
		h.RunJitNoDiff();
		vtlb_VMap(alias, alias, 4096);
		EXPECT_TRUE(CBreakPoints::GetBreakpointTriggered());
		EXPECT_EQ(CBreakPoints::GetTriggeredAddress(), data);
	}

	TEST_F(EeDebugger, DelayedInterruptMaskAndStoreRemainOneUnit)
	{
		EeRecTestHarness h;
		h.SetGpr64(reg::a0, data);
		h.SetGpr64(reg::a1, 77);
		memWrite32(data, 44);
		h.LoadProgram({0x42000039, SW(reg::a1, 0, reg::a0), NOP}); // DI, SW
		ASSERT_TRUE(CBreakPoints::AddPinePoint(BREAKPOINT_EE, data, data + 4, MEMCHECK_WRITE, false));
		h.RunJitNoDiff();
		ASSERT_TRUE(CBreakPoints::GetPineTriggered());
		EXPECT_EQ(h.JitSnapshot().regs.pc, start);
		EXPECT_EQ(memRead32(data), 44u);
		CBreakPoints::SetBreakpointTriggered(false);
		CBreakPoints::SetSkipFirst(BREAKPOINT_EE, start);
		h.RunJitNoDiff(EeRecTestHarness::RunMode::PreserveCache);
		EXPECT_EQ(memRead32(data), 77u);
	}

	TEST_F(EeDebugger, AnnulledSlotDoesNotReportAStore)
	{
		EeRecTestHarness h;
		h.SetGpr64(reg::a0, data);
		h.LoadProgram({IType(0x15, reg::zero, reg::zero, 1), SW(reg::a1, 0, reg::a0), ADDIU(reg::v0, reg::zero, 7)});
		ASSERT_TRUE(CBreakPoints::AddPinePoint(BREAKPOINT_EE, data, data + 4, MEMCHECK_WRITE, false));
		h.RunJitNoDiff();
		EXPECT_FALSE(CBreakPoints::GetBreakpointTriggered());
		EXPECT_EQ(h.GetGprJit(reg::v0), 7u);
	}

	TEST_F(EeDebugger, LinkedBackedgeChecksEveryStore)
	{
		EeRecTestHarness h;
		h.SetGpr64(reg::a0, data - 16);
		h.SetGpr64(reg::a1, 99);
		h.SetGpr64(reg::t0, 7);
		memWrite32(data, 51);
		h.LoadProgram({SW(reg::a1, 0, reg::a0), ADDIU(reg::a0, reg::a0, 4), ADDIU(reg::t0, reg::t0, -1),
			BNE(reg::t0, reg::zero, -4), NOP});
		ASSERT_TRUE(CBreakPoints::AddPinePoint(BREAKPOINT_EE, data, data + 4, MEMCHECK_WRITE, false));
		h.RunJitNoDiff();
		EXPECT_TRUE(CBreakPoints::GetBreakpointTriggered());
		EXPECT_EQ(h.GetGprJit(reg::a0), data);
		EXPECT_EQ(memRead32(data), 51u);
	}

	TEST_F(EeDebugger, TemporaryPointStopsAfterBranchAndItsSlot)
	{
		EeRecTestHarness h;
		h.LoadProgram({J(start + 8), ADDIU(reg::a0, reg::zero, 6), ADDIU(reg::a0, reg::a0, 1)});
		ASSERT_TRUE(CBreakPoints::AddPinePoint(BREAKPOINT_EE, start + 8, 0, MEMCHECK_READ, true));
		h.RunJitNoDiff();
		EXPECT_TRUE(CBreakPoints::GetBreakpointTriggered());
		EXPECT_EQ(h.JitSnapshot().regs.pc, start + 8);
		EXPECT_EQ(h.GetGprJit(reg::a0), 6u);
	}
}
