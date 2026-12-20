// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "harness/EeRecTestHarness.h"

#include "DebugTools/PineStep.h"
#include "Memory.h"
#include "R3000A.h"
#include "R5900.h"

#include <gtest/gtest.h>

extern s32 recEeExecuteBlock(s32 cycles, u32 park_pc);
extern void (*g_eeHarnessEventTestHook)();
extern void recEeSetHarnessEventSpacing(u32 cycles);

using namespace recompiler_tests;
using namespace mips;

namespace
{
	constexpr u32 start = RecompilerTestEnvironment::kProgramPc;
	constexpr u32 park = RecompilerTestEnvironment::kParkingPc;
	constexpr u32 data = 0x140000;
	constexpr u32 inc = ADDIU(reg::v0, reg::v0, 1);
	constexpr auto ee = BREAKPOINT_EE;

	class PineEeSlot : public ::testing::Test
	{
	protected:
		decltype(Cpu) previous = Cpu;
		decltype(g_eeHarnessEventTestHook) previous_hook = g_eeHarnessEventTestHook;
		EeRecTestHarness h;

		void SetUp() override
		{
			Cpu = &recCpu;
			psxRegs.pc = park;
			cpuRegs.GPR.n.ra.UD[0] = park;
			cpuRegs.pc = start;
			recCpu.Reset();
		}

		void TearDown() override
		{
			PineStep::Reset();
			recCpu.Reset();
			g_eeHarnessEventTestHook = previous_hook;
			recEeSetHarnessEventSpacing(0);
			Cpu = previous;
		}

		static void Execute(PineStep::Kind kind)
		{
			ASSERT_TRUE(PineStep::Begin(ee, kind));
			recCpu.Reset();
			recEeExecuteBlock(1024, park);
			ASSERT_TRUE(PineStep::Stopped());
			EXPECT_FALSE(PineStep::Get().uncertain);
			EXPECT_EQ(PineStep::Get().pc, start);
		}

		static void Split(u32 successor)
		{
			ASSERT_NO_FATAL_FAILURE(Execute(PineStep::Kind::Slot));
			ASSERT_TRUE(PineStep::Pending(ee));
			EXPECT_EQ(PineStep::SlotWord(), memRead32(start + 4));
			EXPECT_EQ(PineStep::Successor(), successor);
			EXPECT_EQ(PineStep::Get().slot, UINT32_MAX);
			EXPECT_EQ(cpuRegs.pc, start + 4);
			EXPECT_FALSE(PineStep::Get().exception);
		}

		static void Finish(u32 successor)
		{
			ASSERT_NO_FATAL_FAILURE(Execute(PineStep::Kind::Into));
			EXPECT_FALSE(PineStep::Pending(ee));
			EXPECT_EQ(PineStep::Get().slot, start + 4);
			EXPECT_EQ(PineStep::Get().after, successor);
			EXPECT_EQ(cpuRegs.pc, successor);
			EXPECT_EQ(cpuRegs.branch, 0u);
		}
	};

	TEST_F(PineEeSlot, StoreSeesPublishedLinkAfterTranslationReset)
	{
		h.SetGpr64(reg::a0, data);
		h.WriteU32(data, 77);
		h.LoadProgramNoTerm({JAL(start + 12), SW(reg::ra, 0, reg::a0), inc, J(park), NOP});
		ASSERT_NO_FATAL_FAILURE(Split(start + 12));
		EXPECT_EQ(memRead32(data), 77u);
		EXPECT_EQ(cpuRegs.GPR.n.ra.UD[0], start + 8);
		EXPECT_EQ(PineStep::Get().link_before.lo, park);
		EXPECT_EQ(PineStep::Get().link_after.lo, start + 8);
		ASSERT_NO_FATAL_FAILURE(Finish(start + 12));
		EXPECT_EQ(memRead32(data), start + 8);
		EXPECT_EQ(cpuRegs.GPR.n.v0.UL[0], 0u);
	}

	TEST_F(PineEeSlot, IndirectTargetSurvivesOverlappingLinkAndSlotWrite)
	{
		constexpr u64 high = 0x1122334455667788ull;
		h.SetGpr128(reg::a1, start + 12, high);
		h.LoadProgramNoTerm({JALR(reg::a1, reg::a1), ADDIU(reg::a1, reg::a1, 9), inc, J(park), NOP});
		ASSERT_NO_FATAL_FAILURE(Split(start + 12));
		EXPECT_EQ(PineStep::Get().link_before.lo, start + 12);
		EXPECT_EQ(PineStep::Get().link_after.lo, start + 8);
		EXPECT_EQ(PineStep::Get().link_after.hi, high);
		ASSERT_NO_FATAL_FAILURE(Finish(start + 12));
		EXPECT_EQ(cpuRegs.GPR.n.a1.UD[0], start + 17);
		EXPECT_EQ(cpuRegs.GPR.n.a1.UD[1], high);
	}

	TEST_F(PineEeSlot, DynamicArmsPreserveIssueCyclesAndAnnulment)
	{
		for (u32 op : {4u, 5u, 20u, 21u})
		{
			SCOPED_TRACE(op);
			h.SetGpr64(reg::a0, 1);
			h.SetGpr64(reg::a1, 1);
			h.LoadProgramNoTerm({IType(op, reg::a0, reg::a1, 2), inc, inc, J(park), NOP});
			const u32 next = (op & 1) ? start + 8 : start + 12;
			const u32 count = op == 21 ? 0 : 1;
			const u64 before = cpuRegs.cycle;
			ASSERT_NO_FATAL_FAILURE(Execute(PineStep::Kind::Into));
			const u64 after = cpuRegs.cycle;
			EXPECT_EQ(cpuRegs.pc, next);
			EXPECT_EQ(cpuRegs.GPR.n.v0.UL[0], count);
			PineStep::Reset();
			cpuRegs.pc = start;
			cpuRegs.cycle = before;
			h.SetGpr64(reg::v0, 0);
			if (op == 21)
			{
				ASSERT_NO_FATAL_FAILURE(Execute(PineStep::Kind::Slot));
				EXPECT_FALSE(PineStep::Pending(ee));
				EXPECT_EQ(PineStep::Get().slot, UINT32_MAX);
			}
			else
			{
				ASSERT_NO_FATAL_FAILURE(Split(next));
				EXPECT_EQ(cpuRegs.GPR.n.v0.UL[0], 0u);
				EXPECT_EQ(cpuRegs.cycle, before);
				ASSERT_NO_FATAL_FAILURE(Finish(next));
			}
			EXPECT_EQ(cpuRegs.GPR.n.v0.UL[0], count);
			EXPECT_EQ(cpuRegs.pc, next);
			EXPECT_EQ(cpuRegs.cycle, after);
			cpuRegs.pc = start;
			h.SetGpr64(reg::v0, 0);
			PineStep::Reset();
		}
	}

	TEST_F(PineEeSlot, SlotFaultPreservesBranchException)
	{
		h.LoadProgramNoTerm({J(park), SYSCALL_()});
		ASSERT_NO_FATAL_FAILURE(Split(park));
		EXPECT_EQ(cpuRegs.CP0.n.Status.b.EXL, 0u);
		ASSERT_NO_FATAL_FAILURE(Finish(0x80000180));
		const auto& step = PineStep::Get();
		EXPECT_TRUE(step.exception);
		EXPECT_EQ(step.epc, start);
		EXPECT_EQ(step.cause & 0x8000007fu, 0x80000020u);
	}

	TEST_F(PineEeSlot, ConditionalLinkAndAnnulmentAtSameSuccessor)
	{
		for (u32 rt : {16u, 17u, 18u, 19u})
		{
			SCOPED_TRACE(rt);
			h.SetGpr64(reg::a0, 1);
			h.SetGpr64(reg::ra, park);
			h.SetGpr64(reg::v0, 0);
			cpuRegs.pc = start;
			// Both destinations are +8. Only BLTZALL annuls the slot.
			h.LoadProgramNoTerm({IType(1, reg::a0, rt, 1), ADDIU(reg::v0, reg::ra, 3), J(park), NOP});
			if (rt == 18)
			{
				ASSERT_NO_FATAL_FAILURE(Execute(PineStep::Kind::Slot));
				EXPECT_FALSE(PineStep::Pending(ee));
				EXPECT_EQ(cpuRegs.GPR.n.v0.UL[0], 0u);
			}
			else
			{
				ASSERT_NO_FATAL_FAILURE(Split(start + 8));
				EXPECT_EQ(cpuRegs.GPR.n.ra.UL[0], start + 8);
				EXPECT_EQ(cpuRegs.GPR.n.v0.UL[0], 0u);
				ASSERT_NO_FATAL_FAILURE(Finish(start + 8));
				EXPECT_EQ(cpuRegs.GPR.n.v0.UL[0], start + 11);
			}
			EXPECT_EQ(cpuRegs.GPR.n.ra.UL[0], start + 8);
			EXPECT_EQ(cpuRegs.pc, start + 8);
			PineStep::Reset();
		}
	}

	TEST_F(PineEeSlot, SelfLoopAndNopRetireBeforeEvent)
	{
		static int events;
		for (u32 spacing : {0u, 64u})
		{
			events = 0;
			recEeSetHarnessEventSpacing(spacing);
			g_eeHarnessEventTestHook = [] { ++events; };
			h.LoadProgramNoTerm({J(start), NOP});
			const u64 before = cpuRegs.cycle;
			ASSERT_NO_FATAL_FAILURE(Split(start));
			EXPECT_EQ(cpuRegs.cycle, before);
			EXPECT_EQ(events, 0);
			ASSERT_NO_FATAL_FAILURE(Finish(start));
			EXPECT_GT(cpuRegs.cycle, before);
			EXPECT_EQ(events, 0);
			PineStep::Reset();
		}
	}

	TEST_F(PineEeSlot, SlotChangedBeforeContinuationLeavesStatePending)
	{
		h.LoadProgramNoTerm({J(start + 8), inc, J(park), NOP});
		ASSERT_NO_FATAL_FAILURE(Split(start + 8));
		h.WriteU32(start + 4, NOP);
		EXPECT_FALSE(PineStep::Begin(ee, PineStep::Kind::Into));
		ASSERT_TRUE(PineStep::Pending(ee));
		EXPECT_EQ(cpuRegs.pc, start + 4);
		h.WriteU32(start + 4, inc);
		ASSERT_NO_FATAL_FAILURE(Finish(start + 8));
		EXPECT_EQ(cpuRegs.GPR.n.v0.UL[0], 1u);
	}

	TEST_F(PineEeSlot, BreakSlotMatchesWholeStepExceptionAndCycles)
	{
		h.LoadProgramNoTerm({J(park), BREAK});
		const auto initial = cpuRegs;
		ASSERT_NO_FATAL_FAILURE(Execute(PineStep::Kind::Into));
		const auto control = PineStep::Get();
		const u64 after = cpuRegs.cycle;
		ASSERT_TRUE(control.exception);
		PineStep::Reset();
		cpuRegs = initial;
		ASSERT_NO_FATAL_FAILURE(Split(park));
		ASSERT_NO_FATAL_FAILURE(Finish(control.after));
		EXPECT_TRUE(PineStep::Get().exception);
		EXPECT_EQ(PineStep::Get().epc, control.epc);
		EXPECT_EQ(PineStep::Get().cause, control.cause);
		EXPECT_EQ(cpuRegs.cycle, after);
	}

	TEST_F(PineEeSlot, OrdinaryEntryDoesNotReuseSlotTranslation)
	{
		h.LoadProgramNoTerm({J(start + 4), inc, J(park), NOP});
		ASSERT_NO_FATAL_FAILURE(Split(start + 4));
		ASSERT_NO_FATAL_FAILURE(Finish(start + 4));
		EXPECT_EQ(cpuRegs.GPR.n.v0.UL[0], 1u);
		PineStep::Reset();
		recEeExecuteBlock(1024, park);
		EXPECT_EQ(cpuRegs.pc, park);
		EXPECT_EQ(cpuRegs.GPR.n.v0.UL[0], 2u);
	}
}
