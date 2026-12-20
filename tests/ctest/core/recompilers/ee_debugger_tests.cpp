// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "harness/EeRecTestHarness.h"
#include "DebugTools/Breakpoints.h"
#include "DebugTools/PineRetire.h"
#include "DebugTools/PineStep.h"
#include "Memory.h"
#include "vtlb.h"
#include "R5900.h"

#include <array>
#include <cstring>
#include <gtest/gtest.h>

using namespace recompiler_tests;
using namespace mips;

namespace
{
	constexpr u32 start = RecompilerTestEnvironment::kProgramPc;
	constexpr u32 data = 0x00140000;
	constexpr u32 di = 0x42000039;
	constexpr u32 eie = 1u << 16;
	constexpr u32 kernel = (1u << 28) | eie; // CU0 enabled, interrupts gated by IE=0.
	constexpr u32 user = kernel | 0x10;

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
		h.LoadProgram({di, SW(reg::a1, 0, reg::a0), NOP});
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

	TEST_F(EeDebugger, DiRefusesStandaloneCompiledStepWithoutEffects)
	{
		EeRecTestHarness h;
		h.SetCp0(12, kernel);
		h.SetGpr64(reg::a0, data);
		h.SetGpr64(reg::a1, 77);
		memWrite32(data, 44);
		h.LoadProgram({di, SW(reg::a1, 0, reg::a0), NOP});
		cpuRegs.pc = start;
		std::array<u8, sizeof(cpuRegs)> before;
		std::memcpy(before.data(), &cpuRegs, before.size());
		Cpu = &recCpu;
		for (auto kind : {PineStep::Kind::Into, PineStep::Kind::Over})
		{
			EXPECT_FALSE(PineStep::Begin(BREAKPOINT_EE, kind));
			EXPECT_FALSE(PineStep::Active(BREAKPOINT_EE));
			EXPECT_FALSE(PineStep::Stopped());
			EXPECT_EQ(std::memcmp(before.data(), &cpuRegs, before.size()), 0);
			EXPECT_EQ(memRead32(data), 44u);
		}
		// The same step request at the ordinary successor must be admissible.
		cpuRegs.pc = start + 4;
		EXPECT_TRUE(PineStep::Begin(BREAKPOINT_EE, PineStep::Kind::Into));
		PineStep::Reset();
		Cpu = &intCpu;
	}

	// Characterize the current engines separately. A console probe is needed
	// to settle when the EIE change and its privilege check take effect.
	static const cpuRegisters& RunDi(EeRecTestHarness& h, bool jit)
	{
		if (jit)
		{
			h.RunJitNoDiff();
			return h.JitSnapshot().regs;
		}
		h.RunInterpOnly();
		return h.InterpSnapshot().regs;
	}

	TEST_F(EeDebugger, DiOrdinarySuccessorHonorsPrivilege)
	{
		for (u32 status : {kernel, user, user | (1u << 17)}) // EDI permits DI in user mode.
		{
			SCOPED_TRACE(status);
			EeRecTestHarness h;
			h.SetCp0(12, status);
			h.LoadProgram({di, ADDIU(reg::v0, reg::v0, 1), MFC0(reg::v1, 12)});
			h.Run();
			const u32 expected = status == user ? status : status & ~eie;
			h.ExpectGpr64(reg::v0, 1);
			h.ExpectGpr64(reg::v1, expected);
			EXPECT_EQ(h.GetCp0Interp(12), expected);
			EXPECT_EQ(h.GetCp0Jit(12), expected);
		}
	}

	TEST_F(EeDebugger, DiStatusReadObservesDelayedCompiledClear)
	{
		for (bool jit : {false, true})
		{
			SCOPED_TRACE(jit);
			EeRecTestHarness h;
			h.SetCp0(12, kernel);
			h.LoadProgram({di, MFC0(reg::v0, 12), MFC0(reg::v1, 12)});
			const auto& regs = RunDi(h, jit);
			EXPECT_EQ(regs.GPR.n.v0.UL[0], jit ? kernel : kernel & ~eie);
			EXPECT_EQ(regs.GPR.n.v1.UL[0], kernel & ~eie);
			EXPECT_EQ(regs.CP0.n.Status.val, kernel & ~eie);
		}
	}

	TEST_F(EeDebugger, DiJumpDispatchesBeforeCompiledClear)
	{
		for (bool jit : {false, true})
		{
			SCOPED_TRACE(jit);
			EeRecTestHarness h;
			h.SetCp0(12, kernel);
			h.LoadProgram({di, J(start + 16), ADDIU(reg::v0, reg::v0, 1),
				ADDIU(reg::v0, reg::v0, 10), MFC0(reg::v1, 12)});
			const auto& regs = RunDi(h, jit);
			EXPECT_EQ(regs.GPR.n.v0.UL[0], 1u);
			const u32 expected = jit ? kernel : kernel & ~eie;
			EXPECT_EQ(regs.GPR.n.v1.UL[0], expected);
			EXPECT_EQ(regs.CP0.n.Status.val, expected);
		}
	}

	TEST_F(EeDebugger, DiConditionalSuccessorsCheckBothPathsAndAnnulment)
	{
		for (bool jit : {false, true})
		{
			SCOPED_TRACE(jit);
			for (bool branch_likely : {false, true})
			{
				SCOPED_TRACE(branch_likely);
				for (bool taken : {false, true})
				{
					SCOPED_TRACE(taken);
					EeRecTestHarness h;
					h.SetCp0(12, kernel);
					h.SetGpr64(reg::a0, 1);
					h.SetGpr64(reg::a1, taken ? 1 : 2);
					const u32 branch = branch_likely ? ee::BEQL(reg::a0, reg::a1, 2) : BEQ(reg::a0, reg::a1, 2);
					h.LoadProgram({di, branch, ADDIU(reg::v0, reg::v0, 1),
						ADDIU(reg::v0, reg::v0, 10), MFC0(reg::v1, 12)});
					const auto& regs = RunDi(h, jit);
					EXPECT_EQ(regs.GPR.n.v0.UL[0], taken ? 1u : (branch_likely ? 10u : 11u));
					// Only the normal branch's inline fallthrough reaches the compiled clear.
					const u32 expected = jit && (taken || branch_likely) ? kernel : kernel & ~eie;
					EXPECT_EQ(regs.GPR.n.v1.UL[0], expected);
					EXPECT_EQ(regs.CP0.n.Status.val, expected);
				}
			}
		}
	}

	TEST_F(EeDebugger, DiUntakenBranchPreservesStatusUnderObservation)
	{
		constexpr PineRetire::Range watch[] = {{data, 4}};
		u32 baseline = 0;
		for (bool observe : {false, true})
		{
			SCOPED_TRACE(observe);
			EeRecTestHarness h;
			h.SetCp0(12, kernel);
			h.SetGpr64(reg::a0, data);
			h.WriteU32(data, 0);
			h.LoadProgram({di, BEQ(reg::a0, reg::zero, 2), ADDIU(reg::v0, reg::v0, 1),
				ADDIU(reg::v0, reg::v0, 10), MFC0(reg::v1, 12), SW(reg::v1, 0, reg::a0)});
			if (observe)
				ASSERT_TRUE(PineRetire::Begin(watch, false, false));
			recCpu.Reset();
			h.RunJitNoDiff();
			if (observe)
			{
				const auto events = PineRetire::Events();
				EXPECT_EQ(events.size(), 1u);
				if (!events.empty())
					EXPECT_EQ(events.front().after, baseline);
				PineRetire::Reset();
			}
			else
			{
				baseline = h.GetGprJit(reg::v1);
				EXPECT_EQ(baseline, kernel & ~eie);
			}
			EXPECT_EQ(h.GetGprJit(reg::v0), 11u);
			EXPECT_EQ(h.GetGprJit(reg::v1), baseline);
			EXPECT_EQ(h.GetCp0Jit(12), baseline);
			EXPECT_EQ(memRead32(data), baseline);
		}
	}

	static void CheckDiBranchStore(bool constant, bool taken)
	{
		SCOPED_TRACE(constant);
		SCOPED_TRACE(taken);
		constexpr PineRetire::Range watch[] = {{data, 4}};
		const u32 operand = taken ? 0 : 1;
		const u32 setup = constant ? ADDIU(reg::a1, reg::zero, operand) : NOP;
		u32 baseline = 0;
		for (bool observe : {false, true})
		{
			SCOPED_TRACE(observe);
			EeRecTestHarness h;
			h.SetCp0(12, kernel);
			h.SetGpr64(reg::a0, data);
			h.SetGpr64(reg::a1, constant ? 42 : operand);
			h.WriteU32(data, 77);
			h.LoadProgram({setup, di, BEQ(reg::a1, reg::zero, 2), SW(reg::a1, 0, reg::a0),
				ADDIU(reg::v0, reg::v0, 10), MFC0(reg::v1, 12)});
			if (observe)
				ASSERT_TRUE(PineRetire::Begin(watch, false, false));
			recCpu.Reset();
			h.RunJitNoDiff();
			if (observe)
			{
				const auto events = PineRetire::Events();
				EXPECT_EQ(events.size(), 1u);
				if (!events.empty())
				{
					const auto& event = events.front();
					EXPECT_TRUE(event.slot);
					EXPECT_EQ(event.pc, start + 12);
					EXPECT_EQ(event.successor, taken ? start + 20 : start + 16);
					EXPECT_EQ(event.before, 77u);
					EXPECT_EQ(event.after, operand);
				}
				PineRetire::Reset();
			}
			else
			{
				baseline = h.GetGprJit(reg::v1);
				EXPECT_EQ(baseline, taken ? kernel : kernel & ~eie);
			}
			EXPECT_EQ(h.GetGprJit(reg::v0), taken ? 0u : 10u);
			EXPECT_EQ(h.GetGprJit(reg::v1), baseline);
			EXPECT_EQ(h.GetCp0Jit(12), baseline);
			EXPECT_EQ(memRead32(data), operand);
		}
	}

	TEST_F(EeDebugger, DiBranchStoreRetiresOnceUnderObservation)
	{
		for (bool constant : {false, true})
			for (bool taken : {false, true})
				CheckDiBranchStore(constant, taken);
	}

	TEST_F(EeDebugger, DiBreakTestsPrivilegeAfterCompiledExceptionEntry)
	{
		for (bool jit : {false, true})
		{
			SCOPED_TRACE(jit);
			for (u32 status : {kernel, user})
			{
				SCOPED_TRACE(status);
				EeRecTestHarness h;
				h.SetCp0(12, status);
				h.LoadProgram({di, BREAK, ADDIU(reg::v0, reg::v0, 1)});
				// Sample Status in the harness exception vector's JR ra slot.
				const u32 old = memRead32(0x184);
				h.WriteU32(0x184, MFC0(reg::v1, 12));
				const auto& regs = RunDi(h, jit);
				h.WriteU32(0x184, old);
				const u32 expected = (jit || status == kernel ? status & ~eie : status) | 2u; // EXL
				EXPECT_EQ(regs.CP0.n.Cause & 0x8000007fu, 0x24u);
				EXPECT_EQ(regs.CP0.n.EPC, start + 4);
				EXPECT_EQ(regs.GPR.n.v0.UL[0], 0u);
				EXPECT_EQ(regs.GPR.n.v1.UL[0], expected);
				EXPECT_EQ(regs.CP0.n.Status.val, expected);
			}
		}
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
