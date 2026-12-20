// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "harness/JitTestHarness.h"

#include "DebugTools/PineStep.h"
#include "R3000A.h"

using namespace recompiler_tests;
using namespace mips;

namespace
{
	constexpr u32 start = RecompilerTestEnvironment::kProgramPc;
	constexpr u32 park = RecompilerTestEnvironment::kParkingPc;
	constexpr u32 data_address = 0x20000;
	constexpr u32 inc = ADDIU(reg::v0, reg::v0, 1);
	constexpr auto cpu = BREAKPOINT_IOP;

	class PineIopSlot : public ::testing::Test
	{
	protected:
		JitTestHarness h{JitTestHarness::Mode::JitOnly};

		void TearDown() override
		{
			PineStep::Reset();
			psxRec.Reset();
		}

		void Start(u32 branch, u32 slot, u32 successor, s32 budget = 100)
		{
			h.LoadProgramNoTerm({branch, slot, J(park), NOP});
			psxRegs.pc = start;
			psxRec.Reset();
			ASSERT_TRUE(PineStep::Begin(cpu, PineStep::Kind::Slot));
			EXPECT_EQ(psxRec.ExecuteBlock(budget), budget);
			ASSERT_TRUE(PineStep::Stopped());
			ASSERT_TRUE(PineStep::Pending(cpu));
			EXPECT_EQ(PineStep::Successor(), successor);
			EXPECT_EQ(psxRegs.pc, start + 4);
			EXPECT_EQ(PineStep::Get().pc, start);
			EXPECT_EQ(PineStep::Get().slot, UINT32_MAX);
		}

		void Complete(s32 budget = 100)
		{
			psxRec.Reset();
			ASSERT_TRUE(PineStep::Begin(cpu, PineStep::Kind::Into));
			ASSERT_TRUE(PineStep::Continuing(cpu));
			psxRec.ExecuteBlock(budget);
			ASSERT_TRUE(PineStep::Stopped());
			EXPECT_FALSE(PineStep::Pending(cpu));
			EXPECT_EQ(PineStep::Get().pc, start);
			EXPECT_EQ(PineStep::Get().slot, start + 4);
			EXPECT_EQ(PineStep::Get().after, psxRegs.pc);
		}
	};

	TEST_F(PineIopSlot, OverlappingIndirectLinkAndStoreAcrossCacheReset)
	{
		h.SetGpr(reg::a1, park);
		h.SetGpr(reg::a0, data_address);
		h.WriteU32(data_address, 0xdeadbeef);
		ASSERT_NO_FATAL_FAILURE(Start(JALR(reg::a1, reg::a1), SW(reg::a1, 0, reg::a0), park));
		EXPECT_EQ(psxRegs.GPR.n.a1, start + 8);
		EXPECT_EQ(h.ReadU32(data_address), 0xdeadbeefu);
		ASSERT_NO_FATAL_FAILURE(Complete());
		EXPECT_EQ(h.ReadU32(data_address), start + 8);
		EXPECT_EQ(psxRegs.pc, park);
	}

	TEST_F(PineIopSlot, RuntimeConditionalArmsSuspendBeforeTheAdd)
	{
		for (u32 value : {0u, 1u})
		{
			const u32 successor = value ? start + 12 : start + 8;
			h.SetGpr(reg::a0, value);
			h.SetGpr(reg::v0, 7);
			ASSERT_NO_FATAL_FAILURE(Start(BNE(reg::a0, reg::zero, 2), inc, successor));
			EXPECT_EQ(psxRegs.GPR.n.v0, 7u);
			ASSERT_NO_FATAL_FAILURE(Complete());
			EXPECT_EQ(psxRegs.GPR.n.v0, 8u);
			EXPECT_EQ(psxRegs.pc, successor);
			PineStep::Reset();
		}
	}

	TEST_F(PineIopSlot, SlotTargetExecutesNormallyAfterContinuationWithoutAnotherReset)
	{
		ASSERT_NO_FATAL_FAILURE(Start(J(start + 4), inc, start + 4));
		ASSERT_NO_FATAL_FAILURE(Complete());
		ASSERT_EQ(psxRegs.pc, start + 4);
		EXPECT_EQ(psxRegs.GPR.n.v0, 1u);
		PineStep::Reset();
		ASSERT_TRUE(PineStep::Begin(cpu, PineStep::Kind::Into));
		psxRec.ExecuteBlock(100);
		ASSERT_TRUE(PineStep::Stopped());
		EXPECT_EQ(PineStep::Get().pc, start + 4);
		EXPECT_EQ(PineStep::Get().slot, UINT32_MAX);
		EXPECT_EQ(psxRegs.pc, start + 8);
		EXPECT_EQ(psxRegs.GPR.n.v0, 2u);
	}

	TEST_F(PineIopSlot, BothConditionalLinkArmsSurviveCancellationAndSlotOverwrite)
	{
		for (u32 value : {1u, UINT32_MAX})
		{
			const u32 successor = value == 1 ? start + 12 : start + 8;
			h.SetGpr(reg::a0, value);
			h.SetGpr(reg::ra, park);
			ASSERT_NO_FATAL_FAILURE(Start(BGEZAL(reg::a0, 2), ADDIU(reg::ra, reg::ra, 4), successor));
			EXPECT_EQ(psxRegs.GPR.n.ra, start + 8);
			EXPECT_EQ(PineStep::Get().link_before.lo, park);
			EXPECT_EQ(PineStep::Get().link_after.lo, start + 8);
			PineStep::End();
			psxRec.Reset();
			ASSERT_TRUE(PineStep::Begin(cpu, PineStep::Kind::Into));
			PineStep::End();
			EXPECT_TRUE(PineStep::Pending(cpu));
			EXPECT_FALSE(PineStep::Continuing(cpu));
			ASSERT_NO_FATAL_FAILURE(Complete());
			EXPECT_EQ(psxRegs.GPR.n.ra, start + 12);
			EXPECT_EQ(psxRegs.pc, successor);
			PineStep::Reset();
		}
	}

	TEST_F(PineIopSlot, ReplacementBetweenArmingAndEntryCannotExecute)
	{
		h.SetGpr(reg::a0, park);
		ASSERT_NO_FATAL_FAILURE(Start(JR(reg::a0), inc, park));
		ASSERT_TRUE(PineStep::Begin(cpu, PineStep::Kind::Into));
		h.WriteU32(start + 4, ADDIU(reg::v0, reg::v0, 11));
		const u64 cycle = psxRegs.cycle;
		EXPECT_EQ(psxRec.ExecuteBlock(100), 100);
		EXPECT_TRUE(PineStep::Stopped());
		EXPECT_TRUE(PineStep::Get().uncertain);
		EXPECT_EQ(psxRegs.cycle, cycle);
		EXPECT_EQ(psxRegs.pc, start + 4);
		EXPECT_EQ(psxRegs.GPR.n.v0, 0u);
	}

	TEST_F(PineIopSlot, SliceAtZeroBudgetChargesThePairOnceBeforeEvents)
	{
		const u32 word = MULT(reg::a0, reg::a1);
		h.SetGpr(reg::a0, 7);
		h.SetGpr(reg::a1, 11);
		h.LoadProgramNoTerm({J(start), word});
		psxRegs.pc = start;
		psxRegs.cycle = UINT32_MAX;
		psxRegs.iopNextEventCycle = psxRegs.cycle + 1;
		psxRegs.iopCycleEECarry = 37;
		psxRec.Reset();
		ASSERT_TRUE(PineStep::Begin(cpu, PineStep::Kind::Into));
		const s32 remaining = psxRec.ExecuteBlock(0);
		ASSERT_TRUE(PineStep::Stopped());
		const auto control = psxRegs;
		EXPECT_GT(control.cycle, static_cast<u64>(UINT32_MAX) + 2);
		EXPECT_EQ(control.GPR.r[33], 77u);
		PineStep::Reset();

		h.SetLo(0);
		psxRegs.cycle = UINT32_MAX;
		psxRegs.iopCycleEECarry = 37;
		ASSERT_NO_FATAL_FAILURE(Start(J(start), word, start, 0));
		EXPECT_EQ(psxRegs.cycle, UINT32_MAX);
		EXPECT_EQ(psxRegs.GPR.r[33], 0u);
		ASSERT_NO_FATAL_FAILURE(Complete(0));
		EXPECT_EQ(psxRegs.cycle, control.cycle);
		EXPECT_EQ(psxRegs.iopNextEventCycle, control.iopNextEventCycle);
		EXPECT_EQ(psxRegs.iopCycleEECarry, control.iopCycleEECarry);
		EXPECT_EQ(psxRegs.iopBreak + psxRegs.iopCycleEE, remaining);
		EXPECT_EQ(psxRegs.GPR.r[33], 77u);
		EXPECT_EQ(psxRegs.pc, start);
	}

	TEST_F(PineIopSlot, FaultKeepsTheBranchExceptionPc)
	{
		for (u32 word : {SYSCALL_(), BREAK})
		{
			const auto initial = psxRegs;
			h.LoadProgramNoTerm({J(park), word});
			psxRegs.pc = start;
			psxRec.Reset();
			ASSERT_TRUE(PineStep::Begin(cpu, PineStep::Kind::Into));
			const s32 remaining = psxRec.ExecuteBlock(100);
			ASSERT_TRUE(PineStep::Stopped());
			ASSERT_TRUE(PineStep::Get().exception);
			const auto control = psxRegs;
			PineStep::Reset();
			psxRegs = initial;
			ASSERT_NO_FATAL_FAILURE(Start(J(park), word, park));
			EXPECT_FALSE(PineStep::Get().exception);
			ASSERT_NO_FATAL_FAILURE(Complete());
			const auto& result = PineStep::Get();
			ASSERT_TRUE(result.exception);
			EXPECT_EQ(result.after, 0x80000080u);
			EXPECT_EQ(result.epc, start);
			EXPECT_EQ(result.cause & 0x8000007fu, word == BREAK ? 0x80000024u : 0x80000020u);
			EXPECT_EQ(psxRegs.cycle, control.cycle);
			EXPECT_EQ(psxRegs.iopNextEventCycle, control.iopNextEventCycle);
			EXPECT_EQ(psxRegs.iopCycleEECarry, control.iopCycleEECarry);
			EXPECT_EQ(psxRegs.iopBreak + psxRegs.iopCycleEE, remaining);
			PineStep::Reset();
		}
	}
}
