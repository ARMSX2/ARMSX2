// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "harness/EeRecTestHarness.h"
#include "harness/JitTestHarness.h"

#include "DebugTools/Breakpoints.h"
#include "DebugTools/PineStep.h"
#include "IopMem.h"
#include "Memory.h"
#include "R5900.h"

#include <array>
#include <cstring>

using namespace recompiler_tests;
using namespace mips;

namespace
{
	constexpr u32 start = RecompilerTestEnvironment::kProgramPc;
	constexpr u32 park = RecompilerTestEnvironment::kParkingPc;
	constexpr u32 inc = ADDIU(reg::v0, reg::v0, 1);
	constexpr auto into = PineStep::Kind::Into;

	// A verified running thread and a stack that can grow by one page.
	struct RunningThread
	{
		static constexpr u32 table = 0x18ff8;
		static constexpr u32 sp = 0x8f00;
		std::array<u8, 0x6000> kernel;
		std::array<EEInternalThread, 256> threads;
		u8* ram;

		explicit RunningThread(bool iop = false)
			: ram(iop ? iopMem->Main : eeMem->Main)
		{
			std::memcpy(kernel.data(), ram, sizeof(kernel));
			std::memcpy(threads.data(), ram + table, sizeof(threads));
			std::memset(ram, 0, sizeof(kernel));
			auto write = [this](u32 at, u32 value) { std::memcpy(ram + at, &value, 4); };
			if (iop)
			{
				psxRegs.GPR.n.sp = sp;
				write(0x108, 0x100);
				std::memcpy(ram + 0x10c, "thbase\0", 8);
				write(0x120, 0x2000);
				write(0x2000, 0x3c020000);
				write(0x2004, 0x34421000);
				write(0x2008, 0x03e00008);
				write(0x142c, 0x3000);
				write(0x3008, 0x00017f01);
				write(0x300c, 0x00010001);
				write(0x3010, 0x8100);
				write(0x3038, start);
				write(0x303c, 0x8000);
				write(0x3040, 0x1000);
			}
			else
			{
				cpuRegs.GPR.n.sp.UD[0] = sp;
				cpuRegs.CP0.n.Status.val = 0x10;
				write(0x4000, ThreadListInstructions[0]);
				write(0x4014, 0x3c028002);
				write(0x4018, 0x24429000);
				std::memset(ram + table, 0, sizeof(threads));
				EEInternalThread t{};
				t.status = static_cast<int>(ThreadStatus::THS_RUN);
				t.entry = start;
				t.stackMem = 0x8000;
				t.stackSize = 0x1000;
				std::memcpy(ram + table + sizeof(t), &t, sizeof(t));
			}
		}

		~RunningThread()
		{
			std::memcpy(ram, kernel.data(), sizeof(kernel));
			std::memcpy(ram + table, threads.data(), sizeof(threads));
		}
	};

	// The inner and outer calls return to the same PC with the same
	// stack pointer. Only the outer return should finish the step.
	constexpr std::initializer_list<u32> recursive = {
		JAL(start + 24), ADDIU(reg::a0, reg::a0, -1),
		ADDIU(reg::v1, reg::v1, 1), JR(reg::ra), inc, NOP,
		BNE(reg::a0, reg::zero, -7), NOP, JR(reg::ra), inc};

	class PineStepEE : public ::testing::Test
	{
	protected:
		void TearDown() override
		{
			PineStep::Reset();
			recCpu.Reset();
		}

		static void Run(EeRecTestHarness& h, bool jit)
		{
			cpuRegs.pc = start;
			cpuRegs.GPR.n.ra.UD[0] = park;
			ASSERT_TRUE(PineStep::Begin(BREAKPOINT_EE, into));
			if (jit)
				h.RunJitNoDiff();
			else
				intCpu.Step();
			ASSERT_TRUE(PineStep::Stopped());
			EXPECT_FALSE(PineStep::Get().uncertain);
			EXPECT_EQ(PineStep::Get().after, cpuRegs.pc);
			EXPECT_EQ(PineStep::Get().pc, start);
		}
	};

	TEST_F(PineStepEE, OrdinaryStopsBeforeNextInstruction)
	{
		for (bool jit : {false, true})
		{
			EeRecTestHarness h;
			h.LoadProgram({inc, inc});
			Run(h, jit);
			EXPECT_EQ(cpuRegs.pc, start + 4);
			EXPECT_EQ(cpuRegs.GPR.n.v0.UL[0], 1u);
			EXPECT_EQ(PineStep::Get().slot, UINT32_MAX);
			EXPECT_EQ(PineStep::Get().word, inc);
			PineStep::Reset();
		}
	}

	TEST_F(PineStepEE, ExecutedSlotAndAnnulledSlotHaveDistinctEvidence)
	{
		for (bool jit : {false, true})
		{
			for (u32 op : {4u, 5u, 20u, 21u})
			{
				EeRecTestHarness h;
				// Taken and fallthrough have the same successor.
				h.LoadProgram({IType(op, reg::zero, reg::zero, 1), inc, inc});
				Run(h, jit);
				EXPECT_EQ(cpuRegs.pc, start + 8);
				EXPECT_EQ(PineStep::Get().slot, op == 21 ? UINT32_MAX : start + 4);
				EXPECT_EQ(cpuRegs.GPR.n.v0.UL[0], op == 21 ? 0u : 1u);
				PineStep::Reset();
			}
		}
	}

	TEST_F(PineStepEE, IndirectCallLatchesBeforeLink)
	{
		for (bool jit : {false, true})
		{
			EeRecTestHarness h;
			h.SetGpr64(reg::a1, start + 12);
			cpuRegs.GPR.n.a1.UD[1] = 0x1122334455667788ull;
			h.LoadProgramNoTerm({JALR(reg::a1, reg::a1), inc, NOP, J(park), NOP});
			Run(h, jit);
			const auto& step = PineStep::Get();
			EXPECT_EQ(step.after, start + 12);
			EXPECT_EQ(step.link_reg, reg::a1);
			EXPECT_EQ(step.link_before.lo, start + 12);
			EXPECT_EQ(step.link_after.lo, start + 8);
			EXPECT_EQ(step.link_after.hi, 0x1122334455667788ull);
			EXPECT_EQ(step.slot, start + 4);
			PineStep::Reset();
		}
	}

	TEST_F(PineStepEE, ExceptionInSlotPreservesBranchEpc)
	{
		for (bool jit : {false, true})
		{
			EeRecTestHarness h;
			h.LoadProgramNoTerm({J(park), SYSCALL_()});
			memWrite32(0x180, JR(reg::ra));
			memWrite32(0x184, NOP);
			Run(h, jit);
			const auto& step = PineStep::Get();
			EXPECT_TRUE(step.exception);
			EXPECT_EQ(step.slot, start + 4);
			EXPECT_EQ(step.after, 0x80000180u);
			EXPECT_EQ(step.epc, start);
			EXPECT_EQ(step.cause & 0x8000007f, 0x80000020u);
			PineStep::Reset();
		}
	}

	TEST_F(PineStepEE, RefusesInvalidRegisterTargetsBeforeExecution)
	{
		EeRecTestHarness h;
		h.SetGpr64(reg::a1, start + 1);
		h.LoadProgramNoTerm({JALR(reg::a1, reg::a1), inc});
		cpuRegs.pc = start;
		EXPECT_FALSE(PineStep::Begin(BREAKPOINT_EE, into));
		PineStep::Reset();
		h.SetCp0(12, 2);
		h.SetCp0(14, start + 1);
		h.LoadProgram({0x42000018}); // ERET
		EXPECT_FALSE(PineStep::Begin(BREAKPOINT_EE, into));
		EXPECT_EQ(cpuRegs.pc, start);
	}

	TEST_F(PineStepEE, RejectsNestedBranchesAndUnprovedCaller)
	{
		EeRecTestHarness h;
		h.LoadProgramNoTerm({J(park), J(park), NOP});
		cpuRegs.pc = start;
		EXPECT_FALSE(PineStep::Begin(BREAKPOINT_EE, into));
		PineStep::Reset();
		h.LoadProgram({inc});
		EXPECT_FALSE(PineStep::Begin(BREAKPOINT_EE, PineStep::Kind::Out, start + 8, 0x123400, start));
	}

	TEST_F(PineStepEE, EnableInterruptsAndExceptionReturn)
	{
		for (bool jit : {false, true})
		{
			EeRecTestHarness h;
			h.LoadProgram({0x42000038, inc}); // EI
			Run(h, jit);
			EXPECT_EQ(cpuRegs.pc, start + 4);
			EXPECT_TRUE(cpuRegs.CP0.n.Status.b.EIE);
			EXPECT_EQ(cpuRegs.GPR.n.v0.UL[0], 0u);
			PineStep::Reset();
			recCpu.Reset();
			h.SetCp0(12, 2);
			h.SetCp0(14, start + 8);
			h.LoadProgram({0x42000018, inc, inc}); // ERET
			Run(h, jit);
			EXPECT_EQ(cpuRegs.pc, start + 8);
			EXPECT_FALSE(cpuRegs.CP0.n.Status.b.EXL);
			EXPECT_EQ(cpuRegs.GPR.n.v0.UL[0], 0u);
			EXPECT_FALSE(PineStep::Get().exception);
			EXPECT_EQ(PineStep::Get().slot, UINT32_MAX);
			PineStep::Reset();
		}
	}

	TEST_F(PineStepEE, InterpreterCanStepStandaloneDisableInterrupts)
	{
		EeRecTestHarness h;
		h.SetCp0(12, 1u << 16);
		h.LoadProgram({0x42000039, inc}); // DI
		Run(h, false);
		EXPECT_EQ(cpuRegs.pc, start + 4);
		EXPECT_FALSE(cpuRegs.CP0.n.Status.b.EIE);
		EXPECT_EQ(cpuRegs.GPR.n.v0.UL[0], 0u);
	}

	TEST_F(PineStepEE, OneSelfLoopStopsWithSlotCommitted)
	{
		for (bool jit : {false, true})
		{
			EeRecTestHarness h;
			h.LoadProgramNoTerm({J(start), inc});
			Run(h, jit);
			EXPECT_EQ(cpuRegs.pc, start);
			EXPECT_EQ(cpuRegs.GPR.n.v0.UL[0], 1u);
			EXPECT_EQ(PineStep::Get().slot, start + 4);
			PineStep::Reset();
		}
	}

	TEST_F(PineStepEE, ChangedCallsiteDoesNotAuthorizeStepOut)
	{
		EeRecTestHarness h;
		RunningThread running;
		h.LoadProgramNoTerm({JR(reg::ra), inc});
		cpuRegs.pc = start;
		h.SetGpr64(reg::ra, park);
		memWrite32(park - 8, JAL(start));
		memWrite32(park - 4, NOP);
		ASSERT_TRUE(PineStep::Begin(BREAKPOINT_EE, PineStep::Kind::Out, park, RunningThread::sp, start));
		memWrite32(park - 8, NOP);
		h.RunJitNoDiff();
		ASSERT_TRUE(PineStep::Stopped());
		EXPECT_TRUE(PineStep::Get().uncertain);
		EXPECT_EQ(cpuRegs.pc, start);
		EXPECT_EQ(cpuRegs.GPR.n.v0.UL[0], 0u);
	}

	TEST_F(PineStepEE, InterruptBetweenFalseBranchAndSlot)
	{
		EeRecTestHarness h;
		h.LoadProgram({BNE(reg::zero, reg::zero, 2), inc, inc});
		cpuRegs.pc = start;
		ASSERT_TRUE(PineStep::Begin(BREAKPOINT_EE, into));
		const auto saved = g_eventTestShared;
		g_eventTestShared = [] { cpuException(0x400, 0); };
		intCpu.Step();
		g_eventTestShared = saved;
		ASSERT_TRUE(PineStep::Stopped());
		EXPECT_TRUE(PineStep::Get().exception);
		EXPECT_EQ(PineStep::Get().epc, start + 4);
		EXPECT_EQ(PineStep::Get().slot, UINT32_MAX);
		EXPECT_EQ(cpuRegs.pc, 0x80000200u);
		EXPECT_EQ(cpuRegs.GPR.n.v0.UL[0], 0u);
	}

	TEST_F(PineStepEE, StepOverCountsActualRecursion)
	{
		for (bool jit : {false, true})
		{
			EeRecTestHarness h;
			RunningThread running;
			h.SetGpr64(reg::a0, 2);
			h.LoadProgramNoTerm(recursive);
			cpuRegs.pc = start;
			ASSERT_TRUE(PineStep::Begin(BREAKPOINT_EE, PineStep::Kind::Over));
			if (jit)
				h.RunJitNoDiff();
			else
				for (u32 i = 0; i < 16 && !PineStep::Stopped(); ++i)
					intCpu.Step();
			ASSERT_TRUE(PineStep::Stopped());
			EXPECT_FALSE(PineStep::Get().uncertain);
			EXPECT_EQ(cpuRegs.pc, start + 8);
			EXPECT_EQ(cpuRegs.GPR.n.v0.UL[0], 2u);
			EXPECT_EQ(cpuRegs.GPR.n.v1.UL[0], 1u);
			PineStep::Reset();
		}
	}

	TEST_F(PineStepEE, StepOutChecksCallerAndRestoredStack)
	{
		for (bool damaged : {false, true})
		{
			EeRecTestHarness h;
			RunningThread running;
			h.LoadProgramNoTerm({JR(reg::ra), damaged ? ADDIU(reg::sp, reg::sp, -16) : NOP});
			cpuRegs.pc = start;
			h.SetGpr64(reg::ra, park);
			memWrite32(park - 8, JAL(start));
			memWrite32(park - 4, NOP);
			ASSERT_TRUE(PineStep::Begin(BREAKPOINT_EE, PineStep::Kind::Out, park, RunningThread::sp, start));
			h.RunJitNoDiff();
			ASSERT_TRUE(PineStep::Stopped());
			EXPECT_EQ(PineStep::Get().uncertain, damaged);
			EXPECT_EQ(PineStep::Get().after, park);
			PineStep::Reset();
		}
	}

	TEST_F(PineStepEE, CalleeBreakpointWinsOverStep)
	{
		EeRecTestHarness h;
		RunningThread running;
		h.LoadProgramNoTerm({JAL(start + 16), NOP, J(park), NOP, JR(reg::ra), inc});
		cpuRegs.pc = start;
		ASSERT_TRUE(PineStep::Begin(BREAKPOINT_EE, PineStep::Kind::Over));
		ASSERT_TRUE(CBreakPoints::AddPinePoint(BREAKPOINT_EE, start + 16, 0, MEMCHECK_INVALID, false));
		h.RunJitNoDiff();
		EXPECT_TRUE(CBreakPoints::GetPineTriggered());
		EXPECT_EQ(cpuRegs.pc, start + 16);
		EXPECT_EQ(cpuRegs.GPR.n.v0.UL[0], 0u);
		EXPECT_FALSE(PineStep::Stopped());
		CBreakPoints::RemovePinePoint(BREAKPOINT_EE, start + 16, 0, false);
		CBreakPoints::SetBreakpointTriggered(false);
	}

	class PineStepIOP : public ::testing::Test
	{
	protected:
		void TearDown() override
		{
			PineStep::Reset();
			psxRec.Reset();
		}
	};

	TEST_F(PineStepIOP, RefusesInvalidRegisterTarget)
	{
		JitTestHarness h(JitTestHarness::Mode::JitOnly);
		h.SetGpr(reg::a1, start + 1);
		h.LoadProgramNoTerm({JR(reg::a1), inc});
		psxRegs.pc = start;
		EXPECT_FALSE(PineStep::Begin(BREAKPOINT_IOP, into));
		EXPECT_EQ(psxRegs.pc, start);
	}

	TEST_F(PineStepIOP, ChangedInstructionOrSlotStopsBeforeFirstDispatch)
	{
		for (bool slot : {false, true})
		{
			JitTestHarness h(JitTestHarness::Mode::JitOnly);
			h.LoadProgramNoTerm({J(park), inc});
			psxRegs.pc = start;
			ASSERT_TRUE(PineStep::Begin(BREAKPOINT_IOP, into));
			h.WriteU32(start + (slot ? 4 : 0), ADDIU(reg::v1, reg::v1, 1));
			h.Run();
			ASSERT_TRUE(PineStep::Stopped());
			EXPECT_TRUE(PineStep::Get().uncertain);
			EXPECT_EQ(psxRegs.pc, start);
			EXPECT_EQ(psxRegs.GPR.n.v1, 0u);
			PineStep::Reset();
		}
	}

	TEST_F(PineStepIOP, SelfLoopAndIndirectCall)
	{
		for (auto mode : {JitTestHarness::Mode::InterpOnly, JitTestHarness::Mode::JitOnly})
		{
			for (bool call : {false, true})
			{
				JitTestHarness h(mode);
				h.SetGpr(reg::a1, start + 12);
				h.LoadProgramNoTerm({call ? JALR(reg::a1, reg::a1) : J(start), inc, NOP, J(park), NOP});
				psxRegs.pc = start;
				ASSERT_TRUE(PineStep::Begin(BREAKPOINT_IOP, into));
				h.Run();
				ASSERT_TRUE(PineStep::Stopped());
				EXPECT_EQ(psxRegs.pc, call ? start + 12 : start);
				EXPECT_EQ(PineStep::Get().slot, start + 4);
				EXPECT_EQ(psxRegs.GPR.n.v0, 1u);
				if (call)
				{
					EXPECT_EQ(PineStep::Get().link_reg, reg::a1);
					EXPECT_EQ(PineStep::Get().link_before.lo, start + 12);
					EXPECT_EQ(PineStep::Get().link_after.lo, start + 8);
				}
				PineStep::Reset();
			}
		}
	}

	TEST_F(PineStepIOP, OrdinaryAndBothBranchPaths)
	{
		for (auto mode : {JitTestHarness::Mode::InterpOnly, JitTestHarness::Mode::JitOnly})
		{
			for (u32 op : {inc, BEQ(reg::zero, reg::zero, 2), BNE(reg::zero, reg::zero, 2)})
			{
				JitTestHarness h(mode);
				h.LoadProgram({op, inc, inc, inc});
				psxRegs.pc = start;
				ASSERT_TRUE(PineStep::Begin(BREAKPOINT_IOP, into));
				h.Run();
				ASSERT_TRUE(PineStep::Stopped());
				const auto& step = PineStep::Get();
				EXPECT_EQ(step.pc, start);
				EXPECT_EQ(step.word, op);
				EXPECT_EQ(step.slot, op == inc ? UINT32_MAX : start + 4);
				EXPECT_EQ(step.after, start + (op == inc ? 4 : (op >> 26) == 4 ? 12 : 8));
				EXPECT_EQ(step.after, psxRegs.pc);
				EXPECT_EQ(psxRegs.GPR.n.v0, 1u);
				PineStep::Reset();
			}
		}
	}

	TEST_F(PineStepIOP, StepOverCountsActualRecursion)
	{
		for (auto mode : {JitTestHarness::Mode::InterpOnly, JitTestHarness::Mode::JitOnly})
		{
			JitTestHarness h(mode);
			RunningThread running(true);
			h.SetGpr(reg::a0, 2);
			h.LoadProgramNoTerm(recursive);
			psxRegs.pc = start;
			ASSERT_TRUE(PineStep::Begin(BREAKPOINT_IOP, PineStep::Kind::Over));
			h.Run();
			ASSERT_TRUE(PineStep::Stopped());
			EXPECT_FALSE(PineStep::Get().uncertain);
			EXPECT_EQ(psxRegs.pc, start + 8);
			EXPECT_EQ(psxRegs.GPR.n.v0, 2u);
			EXPECT_EQ(psxRegs.GPR.n.v1, 1u);
			PineStep::Reset();
		}
	}

	TEST_F(PineStepIOP, StepOutRejectsThreadChange)
	{
		for (bool changed : {false, true})
		{
			JitTestHarness h(JitTestHarness::Mode::JitOnly);
			RunningThread running(true);
			h.LoadProgramNoTerm({JR(reg::ra), inc});
			h.WriteU32(park - 8, JAL(start));
			h.WriteU32(park - 4, NOP);
			psxRegs.pc = start;
			h.SetGpr(reg::ra, park);
			ASSERT_TRUE(PineStep::Begin(BREAKPOINT_IOP, PineStep::Kind::Out, park, RunningThread::sp, start));
			if (changed)
				h.WriteU32(0x3008, 0x00027f01);
			h.Run();
			ASSERT_TRUE(PineStep::Stopped());
			EXPECT_EQ(PineStep::Get().uncertain, changed);
			EXPECT_EQ(PineStep::Get().after, changed ? start : park);
			EXPECT_EQ(psxRegs.GPR.n.v0, changed ? 0u : 1u);
			PineStep::Reset();
		}
	}

	TEST_F(PineStepEE, StepOutRejectsPlausibleWrongCallerBeforeMotion)
	{
		EeRecTestHarness h;
		RunningThread running;
		h.LoadProgramNoTerm({JR(reg::ra), inc});
		cpuRegs.pc = start;
		h.SetGpr64(reg::ra, park);
		auto reject = [&](u32 call, u32 slot, u32 caller, u32 sp) {
			memWrite32(caller - 8, call);
			memWrite32(caller - 4, slot);
			EXPECT_FALSE(PineStep::Begin(BREAKPOINT_EE, PineStep::Kind::Out, caller, sp, start));
			EXPECT_FALSE(PineStep::Active(BREAKPOINT_EE));
			EXPECT_EQ(cpuRegs.pc, start);
			EXPECT_EQ(cpuRegs.GPR.n.v0.UL[0], 0u);
			PineStep::Reset();
		};
		reject(JAL(start + 16), NOP, park, RunningThread::sp);
		reject(JAL(start), NOP, park - 16, RunningThread::sp);
		reject(JAL(start), J(park), park, RunningThread::sp);
		reject(JALR(reg::ra, reg::t9) | 64, NOP, park, RunningThread::sp);
		reject(JAL(start), NOP, park, RunningThread::sp + 16);
	}

	TEST_F(PineStepIOP, StepOutRejectsDamagedSavedReturnBeforeMotion)
	{
		JitTestHarness h(JitTestHarness::Mode::JitOnly);
		RunningThread running(true);
		h.LoadProgramNoTerm({LW(reg::ra, 12, reg::sp), NOP, JR(reg::ra), ADDIU(reg::sp, reg::sp, 16)});
		h.WriteU32(start - 8, ADDIU(reg::sp, reg::sp, -16));
		h.WriteU32(start - 4, SW(reg::ra, 12, reg::sp));
		h.WriteU32(park - 8, JAL(start - 8));
		h.WriteU32(park - 4, NOP);
		h.WriteU32(park - 24, JAL(start - 8));
		h.WriteU32(park - 20, NOP);
		h.SetGpr(reg::ra, park);
		psxRegs.pc = start;
		h.WriteU32(RunningThread::sp + 12, park - 16);
		EXPECT_FALSE(PineStep::Begin(BREAKPOINT_IOP, PineStep::Kind::Out, park - 16, RunningThread::sp + 16, start - 8));
		EXPECT_FALSE(PineStep::Active(BREAKPOINT_IOP));
		EXPECT_EQ(psxRegs.pc, start);
		EXPECT_EQ(psxRegs.GPR.n.ra, park);
	}

	TEST_F(PineStepEE, StepOutChecksSavedLinkAndIndirectCaller)
	{
		for (bool jit : {false, true})
		{
			EeRecTestHarness h;
			RunningThread running;
			h.LoadProgramNoTerm({LW(reg::ra, 12, reg::sp), inc, JR(reg::ra), ADDIU(reg::sp, reg::sp, 16)});
			memWrite32(start - 8, ADDIU(reg::sp, reg::sp, -16));
			memWrite32(start - 4, SW(reg::ra, 12, reg::sp));
			memWrite32(park - 8, JALR(reg::ra, reg::t9));
			memWrite32(park - 4, ADDIU(reg::t9, reg::zero, 0));
			h.SetGpr64(reg::ra, park);
			cpuRegs.pc = start;
			const auto begin = [] {
				return PineStep::Begin(BREAKPOINT_EE, PineStep::Kind::Out, park, RunningThread::sp + 16, start - 8);
			};
			memWrite32(RunningThread::sp + 12, park - 16);
			EXPECT_FALSE(begin());
			memWrite32(RunningThread::sp + 12, park);
			ASSERT_TRUE(begin());
			if (jit)
				h.RunJitNoDiff();
			else
				for (u32 i = 0; i < 8 && !PineStep::Stopped(); ++i)
					intCpu.Step();
			ASSERT_TRUE(PineStep::Stopped());
			EXPECT_FALSE(PineStep::Get().uncertain);
			EXPECT_EQ(cpuRegs.pc, park);
			EXPECT_EQ(cpuRegs.GPR.n.v0.UL[0], 1u);
			EXPECT_EQ(cpuRegs.GPR.n.sp.UL[0], RunningThread::sp + 16);
			PineStep::Reset();
		}
	}

	TEST_F(PineStepIOP, StepOutRechecksSavedLinkAfterNestedCall)
	{
		for (auto mode : {JitTestHarness::Mode::InterpOnly, JitTestHarness::Mode::JitOnly})
		{
			for (bool changed : {false, true})
			{
				JitTestHarness h(mode);
				RunningThread running(true);
				h.LoadProgramNoTerm({LW(reg::ra, 12, reg::sp), inc, JR(reg::ra), ADDIU(reg::sp, reg::sp, 16)});
				h.WriteU32(start - 16, ADDIU(reg::sp, reg::sp, -16));
				h.WriteU32(start - 12, SW(reg::ra, 12, reg::sp));
				h.WriteU32(start - 8, JAL(start + 64));
				h.WriteU32(start - 4, NOP);
				h.WriteU32(park - 8, JAL(start - 16));
				h.WriteU32(park - 4, NOP);
				h.WriteU32(RunningThread::sp + 12, park);
				psxRegs.pc = start;
				h.SetGpr(reg::ra, start);
				h.SetRa(start);
				ASSERT_TRUE(PineStep::Begin(BREAKPOINT_IOP, PineStep::Kind::Out, park, RunningThread::sp + 16, start - 16));
				if (changed)
					h.WriteU32(RunningThread::sp + 12, park - 16);
				h.Run();
				ASSERT_TRUE(PineStep::Stopped());
				EXPECT_EQ(PineStep::Get().uncertain, changed);
				EXPECT_EQ(psxRegs.pc, changed ? start : park);
				EXPECT_EQ(psxRegs.GPR.n.v0, changed ? 0u : 1u);
				EXPECT_EQ(psxRegs.GPR.n.sp, RunningThread::sp + (changed ? 0 : 16));
				PineStep::Reset();
			}
		}
	}

	TEST_F(PineStepIOP, FaultingSlotDoesNotJumpToBranchTarget)
	{
		for (auto mode : {JitTestHarness::Mode::InterpOnly, JitTestHarness::Mode::JitOnly})
		{
			JitTestHarness h(mode);
			h.LoadProgramNoTerm({J(park), SYSCALL_()});
			h.WriteU32(0x80, JR(reg::ra));
			h.WriteU32(0x84, NOP);
			psxRegs.pc = start;
			ASSERT_TRUE(PineStep::Begin(BREAKPOINT_IOP, into));
			h.Run();
			ASSERT_TRUE(PineStep::Stopped());
			const auto& step = PineStep::Get();
			EXPECT_TRUE(step.exception);
			EXPECT_EQ(step.after, 0x80000080u);
			EXPECT_EQ(psxRegs.pc, step.after);
			EXPECT_EQ(step.slot, start + 4);
			EXPECT_EQ(step.epc, start);
			EXPECT_EQ(step.cause & 0x8000007f, 0x80000020u);
			PineStep::Reset();
		}
	}
}
