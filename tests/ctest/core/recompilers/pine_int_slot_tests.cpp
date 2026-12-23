// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "harness/EeRecTestHarness.h"
#include "harness/JitTestHarness.h"

#include "DebugTools/PineStep.h"
#include "IopHw.h"
#include "Memory.h"
#include "R5900.h"

using namespace recompiler_tests;
using namespace mips;

namespace
{
	constexpr u32 start = RecompilerTestEnvironment::kProgramPc;
	constexpr u32 data = RecompilerTestEnvironment::kScratchAddr;
	constexpr u32 target = start + 16;
	constexpr u32 inc = ADDIU(reg::v0, reg::v0, 1);
	constexpr u32 overlap = JALR(reg::a1, reg::a1);
	constexpr auto into = PineStep::Kind::Into;
	constexpr auto split = PineStep::Kind::Slot;

	class PineIntSlot : public ::testing::Test
	{
	protected:
		CpuEventTestFn saved_event = g_eventTestShared;
		u32 saved_icfg = psxHu32(HW_ICFG);
		bool saved_delay = iopIsDelaySlot;

		void SetUp() override
		{
			g_eventTestShared = [] {};
			psxHu32(HW_ICFG) &= ~8u;
			iopIsDelaySlot = false;
			intCpu.Reset();
		}

		void TearDown() override
		{
			PineStep::Reset();
			intCpu.Reset();
			iopIsDelaySlot = saved_delay;
			psxHu32(HW_ICFG) = saved_icfg;
			g_eventTestShared = saved_event;
		}
	};

	TEST_F(PineIntSlot, EELinkVisibleBeforeStoreAndTargetLatchedAcrossReset)
	{
		EeRecTestHarness h;
		h.SetGpr128(reg::a1, target, 0x1122334455667788ull);
		h.SetGpr64(reg::a0, data);
		h.LoadProgramNoTerm({overlap, SW(reg::a1, 0, reg::a0)});
		memWrite32(data, 42);
		cpuRegs.pc = start;
		ASSERT_TRUE(PineStep::Begin(BREAKPOINT_EE, split));
		intCpu.Step();
		ASSERT_TRUE(PineStep::Stopped());
		ASSERT_TRUE(PineStep::Pending(BREAKPOINT_EE));
		EXPECT_EQ(PineStep::Get().slot, UINT32_MAX);
		EXPECT_EQ(cpuRegs.pc, start + 4);
		EXPECT_EQ(cpuRegs.GPR.n.a1.UD[0], start + 8);
		EXPECT_EQ(cpuRegs.GPR.n.a1.UD[1], 0x1122334455667788ull);
		EXPECT_EQ(memRead32(data), 42u);
		EXPECT_EQ(PineStep::Successor(), target);

		intCpu.Reset();
		ASSERT_TRUE(PineStep::Begin(BREAKPOINT_EE, into));
		intCpu.Execute();
		ASSERT_TRUE(PineStep::Stopped());
		EXPECT_FALSE(PineStep::Pending(BREAKPOINT_EE));
		EXPECT_EQ(PineStep::Get().pc, start);
		EXPECT_EQ(PineStep::Get().slot, start + 4);
		EXPECT_EQ(PineStep::Get().after, target);
		EXPECT_EQ(cpuRegs.pc, target);
		EXPECT_EQ(memRead32(data), start + 8);
		EXPECT_EQ(cpuRegs.branch, 0);
	}

	void CompareEEArms(u32 previous)
	{
		SCOPED_TRACE(previous);
		for (const u32 op : {4u, 5u, 20u, 21u})
		{
			SCOPED_TRACE(op);
			u64 expected = 0;
			for (bool suspend : {false, true})
			{
				// Wait-loop detection remembers the prior target through intCpu.Reset().
				// Give both runs the same branch history, including a matching target.
				{
					EeRecTestHarness seed;
					intCpu.Reset();
					seed.LoadProgram({J(previous), NOP});
					cpuRegs.pc = start;
					intCpu.Step();
				}
				EeRecTestHarness h;
				intCpu.Reset();
				h.LoadProgram({IType(op, reg::zero, reg::zero, 1), inc, inc});
				cpuRegs.pc = start;
				cpuRegs.cycle = 0xffffffffu;
				ASSERT_TRUE(PineStep::Begin(BREAKPOINT_EE, suspend ? split : into));
				intCpu.Step();
				if (suspend && op != 21)
				{
					ASSERT_TRUE(PineStep::Pending(BREAKPOINT_EE));
					EXPECT_EQ(PineStep::Successor(), start + 8);
					EXPECT_EQ(cpuRegs.pc, start + 4);
					EXPECT_EQ(cpuRegs.GPR.n.v0.UL[0], 0u);
					ASSERT_TRUE(PineStep::Begin(BREAKPOINT_EE, into));
					intCpu.Reset();
					intCpu.Step();
				}
				ASSERT_TRUE(PineStep::Stopped());
				EXPECT_FALSE(PineStep::Pending(BREAKPOINT_EE));
				EXPECT_EQ(PineStep::Get().slot, op == 21 ? UINT32_MAX : start + 4);
				EXPECT_EQ(cpuRegs.pc, start + 8);
				EXPECT_EQ(cpuRegs.GPR.n.v0.UL[0], op == 21 ? 0u : 1u);
				if (suspend)
					EXPECT_EQ(cpuRegs.cycle, expected);
				else
					expected = cpuRegs.cycle;
				PineStep::Reset();
			}
		}
	}

	TEST_F(PineIntSlot, EEBranchArmsMatchPairClockAndRetireSlotOnce)
	{
		CompareEEArms(target);
	}

	TEST_F(PineIntSlot, EEBranchArmsWithMatchedPriorTarget)
	{
		CompareEEArms(start + 8);
	}

	TEST_F(PineIntSlot, EERefusesUnalignedAccessBeforeBranch)
	{
		for (const u32 op : {0x21u, 0x25u, 0x29u, 0x23u, 0x27u, 0x2bu, 0x37u, 0x3fu})
		{
			SCOPED_TRACE(op);
			const u32 offset = op >= 0x37 ? 4 : (op & 3) == 3 ? 2 : 1;
			EeRecTestHarness h;
			h.LoadProgram({JAL(target), IType(op, reg::a0, reg::v0, offset)});
			h.SetGpr64(reg::a0, data);
			cpuRegs.pc = start;
			EXPECT_FALSE(PineStep::Begin(BREAKPOINT_EE, split));
			EXPECT_EQ(cpuRegs.pc, start);
			EXPECT_EQ(cpuRegs.GPR.n.ra.UD[0], 0u);
			PineStep::Reset();
		}
	}

	TEST_F(PineIntSlot, EEAccessAlignmentUsesPostLinkBase)
	{
		EeRecTestHarness h;
		h.LoadProgram({NOP, overlap, ee::LD(reg::v0, 0, reg::a1)});
		h.SetGpr64(reg::a1, target);
		cpuRegs.pc = start + 4;
		EXPECT_FALSE(PineStep::Begin(BREAKPOINT_EE, split));
		EXPECT_EQ(cpuRegs.GPR.n.a1.UD[0], target);
		PineStep::Reset();

		constexpr u32 call = JALR(reg::a1, reg::a0);
		h.LoadProgram({call, LW(reg::v0, -8, reg::a1)});
		h.SetGpr64(reg::a0, target);
		h.SetGpr64(reg::a1, 1);
		cpuRegs.pc = start;
		ASSERT_TRUE(PineStep::Begin(BREAKPOINT_EE, split));
		intCpu.Step();
		ASSERT_TRUE(PineStep::Pending(BREAKPOINT_EE));
		ASSERT_TRUE(PineStep::Begin(BREAKPOINT_EE, into));
		intCpu.Step();
		EXPECT_EQ(cpuRegs.pc, target);
		EXPECT_EQ(cpuRegs.GPR.n.v0.UL[0], call);
	}

	TEST_F(PineIntSlot, EEHostExitDuringCounterLoadWaitsForSuccessor)
	{
		EeRecTestHarness h;
		h.LoadProgram({J(target), LW(reg::v0, 0, reg::a0)});
		h.SetGpr64(reg::a0, 0x10000000);
		cpuRegs.pc = start;
		ASSERT_TRUE(PineStep::Begin(BREAKPOINT_EE, split));
		intCpu.Step();
		ASSERT_TRUE(PineStep::Pending(BREAKPOINT_EE));
		ASSERT_TRUE(PineStep::Begin(BREAKPOINT_EE, into));
		intCpu.ExitExecution();
		intCpu.Step();
		ASSERT_TRUE(PineStep::Stopped());
		EXPECT_FALSE(PineStep::Pending(BREAKPOINT_EE));
		EXPECT_EQ(cpuRegs.pc, target);
		EXPECT_EQ(cpuRegs.branch, 0);
	}

	TEST_F(PineIntSlot, EEUnmappedSlotCancelsAtException)
	{
		EeRecTestHarness h;
		h.LoadProgram({J(target), LW(reg::v0, 0, reg::a0)});
		h.SetGpr64(reg::a0, 0x40000000);
		h.SetGpr64(reg::v0, 42);
		cpuRegs.pc = start;
		ASSERT_TRUE(PineStep::Begin(BREAKPOINT_EE, split));
		intCpu.Step();
		ASSERT_TRUE(PineStep::Pending(BREAKPOINT_EE));
		ASSERT_TRUE(PineStep::Begin(BREAKPOINT_EE, into));
		intCpu.Step();
		ASSERT_TRUE(PineStep::Stopped());
		EXPECT_FALSE(PineStep::Pending(BREAKPOINT_EE));
		EXPECT_EQ(cpuRegs.pc, 0x80000000u);
		EXPECT_TRUE(PineStep::Get().exception);
		EXPECT_EQ(PineStep::Get().epc, start);
		EXPECT_EQ(PineStep::Get().cause & 0x8000007f, 0x80000008u);
		EXPECT_EQ(cpuRegs.CP0.n.BadVAddr, 0x40000000u);
		EXPECT_EQ(cpuRegs.GPR.n.v0.UL[0], 42u);
	}

	TEST_F(PineIntSlot, EEHostExitStillPublishesUntakenSlot)
	{
		EeRecTestHarness h;
		h.LoadProgram({BNE(reg::zero, reg::zero, 2), inc, inc});
		cpuRegs.pc = start;
		ASSERT_TRUE(PineStep::Begin(BREAKPOINT_EE, split));
		intCpu.ExitExecution();
		intCpu.Step();
		ASSERT_TRUE(PineStep::Stopped());
		ASSERT_TRUE(PineStep::Pending(BREAKPOINT_EE));
		EXPECT_EQ(cpuRegs.pc, start + 4);
		EXPECT_EQ(cpuRegs.GPR.n.v0.UL[0], 0u);
		ASSERT_TRUE(PineStep::Begin(BREAKPOINT_EE, into));
		intCpu.Step();
		EXPECT_TRUE(PineStep::Stopped());
		EXPECT_EQ(cpuRegs.pc, start + 8);
		EXPECT_EQ(cpuRegs.GPR.n.v0.UL[0], 1u);
	}

	TEST_F(PineIntSlot, EEInterruptCanPreemptUntakenSlot)
	{
		EeRecTestHarness h;
		h.LoadProgram({BNE(reg::zero, reg::zero, 2), inc});
		cpuRegs.pc = start;
		ASSERT_TRUE(PineStep::Begin(BREAKPOINT_EE, split));
		g_eventTestShared = [] { cpuException(0x400, 0); };
		intCpu.Step();
		ASSERT_TRUE(PineStep::Stopped());
		EXPECT_FALSE(PineStep::Pending(BREAKPOINT_EE));
		EXPECT_TRUE(PineStep::Get().exception);
		EXPECT_EQ(PineStep::Get().epc, start + 4);
		EXPECT_EQ(PineStep::Get().slot, UINT32_MAX);
		EXPECT_EQ(cpuRegs.pc, 0x80000200u);
		EXPECT_EQ(cpuRegs.GPR.n.v0.UL[0], 0u);
	}

	TEST_F(PineIntSlot, EEExceptionsRetainBranchEpc)
	{
		for (const u32 branch : {J(target), BNE(reg::zero, reg::zero, 2)})
		{
			EeRecTestHarness h;
			h.LoadProgram({branch, SYSCALL_()});
			cpuRegs.pc = start;
			ASSERT_TRUE(PineStep::Begin(BREAKPOINT_EE, split));
			intCpu.Step();
			ASSERT_TRUE(PineStep::Pending(BREAKPOINT_EE));
			EXPECT_FALSE(PineStep::Get().exception);
			ASSERT_TRUE(PineStep::Begin(BREAKPOINT_EE, into));
			intCpu.Step();
			ASSERT_TRUE(PineStep::Stopped());
			EXPECT_FALSE(PineStep::Pending(BREAKPOINT_EE));
			EXPECT_TRUE(PineStep::Get().exception);
			EXPECT_EQ(PineStep::Get().slot, start + 4);
			EXPECT_EQ(PineStep::Get().epc, start);
			EXPECT_EQ(PineStep::Get().cause & 0x8000007f, 0x80000020u);
			EXPECT_EQ(cpuRegs.pc, 0x80000180u);
			PineStep::Reset();
		}
	}

	TEST_F(PineIntSlot, IOPLinkStoreAtZeroBudget)
	{
		JitTestHarness h(JitTestHarness::Mode::InterpOnly);
		h.SetGpr(reg::a1, target);
		h.SetGpr(reg::a0, data);
		h.LoadProgramNoTerm({overlap, SW(reg::a1, 0, reg::a0)});
		h.WriteU32(data, 42);
		psxRegs.pc = start;
		ASSERT_TRUE(PineStep::Begin(BREAKPOINT_IOP, split));
		const s32 remainder = psxInt.ExecuteBlock(8);
		ASSERT_TRUE(PineStep::Stopped());
		ASSERT_TRUE(PineStep::Pending(BREAKPOINT_IOP));
		EXPECT_EQ(remainder, 0);
		EXPECT_EQ(PineStep::Get().slot, UINT32_MAX);
		EXPECT_EQ(PineStep::Successor(), target);
		EXPECT_EQ(psxRegs.pc, start + 4);
		EXPECT_EQ(psxRegs.GPR.n.a1, start + 8);
		EXPECT_EQ(h.ReadU32(data), 42u);

		psxInt.Reset();
		ASSERT_TRUE(PineStep::Begin(BREAKPOINT_IOP, into));
		EXPECT_EQ(psxInt.ExecuteBlock(remainder), -8);
		ASSERT_TRUE(PineStep::Stopped());
		EXPECT_FALSE(PineStep::Pending(BREAKPOINT_IOP));
		EXPECT_FALSE(iopIsDelaySlot);
		EXPECT_EQ(PineStep::Get().pc, start);
		EXPECT_EQ(PineStep::Get().slot, start + 4);
		EXPECT_EQ(psxRegs.pc, target);
		EXPECT_EQ(h.ReadU32(data), start + 8);
	}

	TEST_F(PineIntSlot, IOPBothArmsMatchPairClockAndCarry)
	{
		for (const u32 branch : {J(start), BNE(reg::zero, reg::zero, 2)})
		{
			for (const u32 ratio : {0u, 8u})
			{
				psxHu32(HW_ICFG) = (saved_icfg & ~8u) | ratio;
				u32 carry = 0;
				s32 remainder = 0;
				for (bool suspend : {false, true})
				{
					JitTestHarness h(JitTestHarness::Mode::InterpOnly);
					h.LoadProgram({branch, inc, inc});
					psxRegs.pc = start;
					psxRegs.cycle = 0xffffffffu;
					psxRegs.iopCycleEECarry = 121;
					ASSERT_TRUE(PineStep::Begin(BREAKPOINT_IOP, suspend ? split : into));
					s32 budget = psxInt.ExecuteBlock(1);
					if (suspend)
					{
						ASSERT_TRUE(PineStep::Pending(BREAKPOINT_IOP));
						EXPECT_LT(budget, 0);
						EXPECT_EQ(psxRegs.GPR.n.v0, 0u);
						ASSERT_TRUE(PineStep::Begin(BREAKPOINT_IOP, into));
						budget = psxInt.ExecuteBlock(budget);
						EXPECT_EQ(budget, remainder);
						EXPECT_EQ(psxRegs.iopCycleEECarry, carry);
					}
					else
					{
						remainder = budget;
						carry = psxRegs.iopCycleEECarry;
					}
					ASSERT_TRUE(PineStep::Stopped());
					EXPECT_FALSE(PineStep::Pending(BREAKPOINT_IOP));
					EXPECT_EQ(PineStep::Get().slot, start + 4);
					EXPECT_EQ(psxRegs.pc, branch == J(start) ? start : start + 8);
					EXPECT_EQ(psxRegs.GPR.n.v0, 1u);
					EXPECT_EQ(psxRegs.cycle, 0x100000001ull);
					PineStep::Reset();
				}
			}
		}
	}

	TEST_F(PineIntSlot, IOPExceptionsRetainBranchEpc)
	{
		for (const u32 branch : {J(target), BNE(reg::zero, reg::zero, 2)})
		{
			JitTestHarness h(JitTestHarness::Mode::InterpOnly);
			h.LoadProgram({branch, SYSCALL_()});
			psxRegs.pc = start;
			ASSERT_TRUE(PineStep::Begin(BREAKPOINT_IOP, split));
			const s32 remainder = psxInt.ExecuteBlock(16);
			ASSERT_TRUE(PineStep::Pending(BREAKPOINT_IOP));
			EXPECT_FALSE(iopIsDelaySlot); // it is set only while the slot runs
			EXPECT_FALSE(PineStep::Get().exception);
			ASSERT_TRUE(PineStep::Begin(BREAKPOINT_IOP, into));
			psxInt.ExecuteBlock(remainder);
			ASSERT_TRUE(PineStep::Stopped());
			EXPECT_FALSE(PineStep::Pending(BREAKPOINT_IOP));
			EXPECT_FALSE(iopIsDelaySlot);
			EXPECT_TRUE(PineStep::Get().exception);
			EXPECT_EQ(PineStep::Get().slot, start + 4);
			EXPECT_EQ(PineStep::Get().epc, start);
			EXPECT_EQ(PineStep::Get().cause & 0x8000007f, 0x80000020u);
			EXPECT_EQ(psxRegs.pc, 0x80000080u);
			PineStep::Reset();
		}
	}
}
