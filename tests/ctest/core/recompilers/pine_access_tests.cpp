// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "harness/EeRecTestHarness.h"
#include "harness/JitTestHarness.h"

#include "DebugTools/PinePoint.h"
#include "IopMem.h"
#include "IopThread/IopThreadMode.h"
#include "Memory.h"
#include "R5900.h"
#include "vtlb.h"

using namespace recompiler_tests;
using namespace mips;

namespace
{
	constexpr u32 pc = RecompilerTestEnvironment::kProgramPc;
	constexpr u32 park = RecompilerTestEnvironment::kParkingPc;
	constexpr u32 data = RecompilerTestEnvironment::kScratchAddr;

	struct Watch
	{
		BreakPointCpu cpu;
		u32 start, end;

		Watch(BreakPointCpu cpu_, u32 start_, u32 size, MemCheckCondition access, PinePoint::Options options = {})
			: cpu(cpu_), start(start_), end(start_ + size)
		{
			PinePoint::Reset();
			EXPECT_TRUE(CBreakPoints::AddPinePoint(cpu, start, end, access, false, {}, 0, options));
			if (cpu == BREAKPOINT_EE)
				recCpu.Reset();
			else
				psxRec.Reset();
		}

		~Watch()
		{
			CBreakPoints::RemovePinePoint(cpu, start, end, false);
			CBreakPoints::SetBreakpointTriggered(false);
			CBreakPoints::SetSkipFirst(cpu, 0);
			PinePoint::Reset();
			if (cpu == BREAKPOINT_EE)
				recCpu.Reset();
			else
				psxRec.Reset();
		}
	};

	TEST(PineAccess, LinkSuppliesEEBaseBeforeSlot)
	{
		for (bool indirect : {false, true})
		{
			const u32 base = indirect ? reg::a1 : reg::ra;
			EeRecTestHarness h;
			h.SetGpr64(reg::a0, pc + 12);
			h.SetGpr64(reg::a1, data);
			h.LoadProgramNoTerm({indirect ? JALR(base, reg::a0) : JAL(pc + 12),
				LW(reg::v0, 0, base), NOP, J(park), NOP});
			Watch watch(BREAKPOINT_EE, pc + 8, 4, MEMCHECK_READ);
			h.RunJitNoDiff();
			EXPECT_TRUE(CBreakPoints::GetPineTriggered());
			EXPECT_EQ(CBreakPoints::GetTriggeredAddress(), pc + 8);
			EXPECT_EQ(cpuRegs.pc, pc);
			EXPECT_EQ(h.GetGprJit(base), indirect ? data : park);
		}
	}

	TEST(PineAccess, EEFallthroughSlotLogsOnce)
	{
		EeRecTestHarness h;
		h.SetGpr64(reg::a0, data);
		h.LoadProgram({BNE(reg::zero, reg::zero, 1), SW(reg::v0, 0, reg::a0), NOP});
		cpuRegs.pc = pc;
		Watch watch(BREAKPOINT_EE, data, 4, MEMCHECK_WRITE, {true, true, true, {}, {}});
		intCpu.Step();
		if (cpuRegs.pc == pc + 4)
			intCpu.Step();
		ASSERT_EQ(PinePoint::Rows().size(), 1u);
		EXPECT_EQ(PinePoint::Rows()[0].pc, pc + 4);
	}

	constexpr PinePoint::Options changed{true, false, false, {}, {}, true};

	void RunEE(EeRecTestHarness& h, bool jit, u32 limit)
	{
		if (jit)
			h.RunJitNoDiff();
		else
		{
			cpuRegs.pc = pc;
			for (u32 i = 0; i < limit && !CBreakPoints::GetPineTriggered(); i++)
				intCpu.Step();
		}
	}

	TEST(PineAccess, EEChangeChecksOnlyWatchedBytesAfterTheStore)
	{
		for (bool jit : {false, true})
		{
			EeRecTestHarness h;
			constexpr u32 alias = 0x80000000u + data;
			h.SetGpr64(reg::a0, alias);
			h.SetGpr64(reg::a1, 0x99223344);
			h.SetGpr64(reg::a2, 0x99220044);
			memWrite32(data, 0x11223344);
			h.LoadProgram({SW(reg::a1, 0, reg::a0), SW(reg::a1, 0, reg::a0),
				SW(reg::a2, 0, reg::a0), ADDIU(reg::v0, reg::zero, 1)});
			Watch watch(BREAKPOINT_EE, data + 1, 1, MEMCHECK_WRITE, changed);
			RunEE(h, jit, 4);
			ASSERT_TRUE(CBreakPoints::GetPineTriggered());
			EXPECT_TRUE(PinePoint::Committed());
			EXPECT_EQ(cpuRegs.pc, pc + 12);
			EXPECT_EQ(cpuRegs.GPR.n.v0.UL[0], 0u);
			EXPECT_EQ(memRead32(data), 0x99220044u);
			const auto* hit = PinePoint::Trigger();
			ASSERT_NE(hit, nullptr);
			EXPECT_EQ(hit->pc, pc + 8);
			EXPECT_EQ(hit->va, alias);
			EXPECT_EQ(hit->address, data);
			EXPECT_EQ(hit->size, 4u);
			EXPECT_EQ(hit->before[1], 0x33);
			EXPECT_EQ(hit->after[1], 0);
			EXPECT_EQ(hit->total, 1u);
			EXPECT_TRUE(PinePoint::Rows().empty());
		}
	}

	TEST(PineAccess, EEChangeInLinkSlotStopsAfterTargetSelection)
	{
		for (bool jit : {false, true})
		{
			constexpr u32 target = pc + 0x1000;
			EeRecTestHarness h;
			h.SetGpr64(reg::a1, 99);
			memWrite32(target, 1);
			h.LoadProgramNoTerm({JAL(pc + 12), SW(reg::a1, 0xff8, reg::ra), NOP, J(park), NOP});
			Watch watch(BREAKPOINT_EE, target, 4, MEMCHECK_WRITE, changed);
			RunEE(h, jit, 1);
			ASSERT_TRUE(PinePoint::Committed());
			EXPECT_EQ(cpuRegs.pc, pc + 12);
			EXPECT_EQ(PinePoint::Trigger()->pc, pc + 4);
			EXPECT_EQ(cpuRegs.GPR.n.ra.UL[0], pc + 8);
			EXPECT_EQ(memRead32(target), 99u);
		}
	}

	TEST(PineAccess, EEAnnulledStoreNeverCommitsAndMergedStoreReportsOnlyItsBytes)
	{
		for (bool jit : {false, true})
		{
			constexpr u32 alias = 0x00640000;
			EeRecTestHarness h;
			h.SetGpr64(reg::a0, alias);
			h.SetGpr64(reg::a1, 0xaabbccdd);
			memWrite32(data, 0);
			h.LoadProgram({IType(0x15, reg::zero, reg::zero, 1), SW(reg::a1, 0, reg::a0),
				IType(0x2a, reg::a0, reg::a1, 1), NOP});
			Watch watch(BREAKPOINT_EE, data + 1, 1, MEMCHECK_WRITE, changed);
			vtlb_VMap(alias, data, 4096);
			RunEE(h, jit, 2);
			vtlb_VMap(alias, alias, 4096);
			ASSERT_TRUE(PinePoint::Committed());
			const auto& hit = *PinePoint::Trigger();
			EXPECT_EQ(hit.pc, pc + 8);
			EXPECT_EQ(hit.address, data);
			EXPECT_EQ(hit.size, 2u);
			EXPECT_EQ(hit.va, alias);
			EXPECT_EQ(hit.before[1], 0);
			EXPECT_EQ(hit.after[1], 0xaa);
			EXPECT_EQ(memRead32(data), 0xaabbu);
		}
	}

	TEST(PineAccess, IOPStoreInSlotStopsBeforeTheNextInstruction)
	{
		for (const auto mode : {JitTestHarness::Mode::InterpOnly, JitTestHarness::Mode::JitOnly})
		{
			for (u32 taken : {0u, 1u})
			{
				JitTestHarness h(mode);
				h.SetGpr(reg::a0, data);
				h.SetGpr(reg::a1, taken);
				h.SetGpr(reg::v0, 7);
				h.WriteU32(data, 0);
				h.LoadProgram({BNE(reg::a1, reg::zero, 2), SW(reg::v0, 0, reg::a0), ADDIU(reg::v1, reg::zero, 1)});
				Watch watch(BREAKPOINT_IOP, data, 1, MEMCHECK_WRITE, changed);
				h.Run();
				ASSERT_TRUE(PinePoint::Committed());
				EXPECT_EQ(PinePoint::Trigger()->pc, pc + 4);
				EXPECT_EQ(psxRegs.pc, pc + (taken ? 12 : 8));
				EXPECT_EQ(h.ReadU32(data), 7u);
				EXPECT_EQ(h.GetGprJit(reg::v1), 0u);
			}
		}
	}

	TEST(PineAccess, IOPPartialWritesThroughAliasLogOnceOnResume)
	{
		for (const auto mode : {JitTestHarness::Mode::InterpOnly, JitTestHarness::Mode::JitOnly})
		{
			JitTestHarness h(mode);
			constexpr u32 alias = 0xa0000000u + data;
			h.SetGpr(reg::a0, alias);
			h.SetGpr(reg::v0, 0xaabbccdd);
			h.WriteU32(data, 0);
			h.LoadProgram({SWL(reg::v0, 1, reg::a0), SWR(reg::v0, 3, reg::a0), SWR(reg::v0, 3, reg::a0)});
			Watch watch(BREAKPOINT_IOP, data + 3, 1, MEMCHECK_WRITE, {true, true, true, {}, "{pc}", true});
			CBreakPoints::SetSkipFirst(BREAKPOINT_IOP, pc + 4);
			h.Run();
			EXPECT_FALSE(CBreakPoints::GetPineTriggered());
			ASSERT_EQ(PinePoint::Rows().size(), 1u);
			const auto& hit = PinePoint::Rows().front();
			EXPECT_TRUE(hit.committed);
			EXPECT_EQ(hit.pc, pc + 4);
			EXPECT_EQ(hit.address, data + 3);
			EXPECT_EQ(hit.va, alias + 3);
			EXPECT_EQ(hit.size, 1u);
			EXPECT_EQ(hit.before[0], 0);
			EXPECT_EQ(hit.after[0], 0xdd);
			EXPECT_EQ(h.ReadU32(data), 0xdd00aabbu);
		}
	}

	TEST(PineAccess, UnavailableOrCancelledWritesNeverReportAChange)
	{
		EXPECT_FALSE(CBreakPoints::AddPinePoint(BREAKPOINT_EE, data, data + 4, MEMCHECK_READ, false, {}, 0, changed));
		const bool saved = EmuConfig.Cpu.Recompiler.EnableEECache;
		EmuConfig.Cpu.Recompiler.EnableEECache = true;
		EXPECT_FALSE(PinePoint::SupportsChange(BREAKPOINT_EE));
		EXPECT_FALSE(CBreakPoints::AddPinePoint(BREAKPOINT_EE, data, data + 4, MEMCHECK_WRITE, false, {}, 0, changed));
		EmuConfig.Cpu.Recompiler.EnableEECache = saved;
		Watch watch(BREAKPOINT_EE, data, 4, MEMCHECK_WRITE, changed);
		memWrite32(data, 0);
		PinePoint::PrepareEE(pc, SW(reg::a1, 0, reg::a0), data);
		ASSERT_TRUE(PinePoint::Pending(BREAKPOINT_EE));
		PinePoint::Cancel(BREAKPOINT_EE);
		memWrite32(data, 1);
		EXPECT_FALSE(CBreakPoints::CommitPineChanges(BREAKPOINT_EE));
		EXPECT_FALSE(CBreakPoints::GetPineTriggered());
	}

	TEST(PineAccess, AlignedQuadwordChangesTwoDisjointRanges)
	{
		for (bool jit : {false, true})
		{
			EeRecTestHarness h;
			h.SetGpr64(reg::a0, data);
			h.SetGpr128(reg::a1, 0x01, 0xff00000000000000ULL);
			memWrite64(data, 0);
			memWrite64(data + 8, 0);
			h.LoadProgram({IType(0x1f, reg::a0, reg::a1, 9), NOP}); // SQ rounds down.
			constexpr PinePoint::Options log{true, true, true, {}, {}, true};
			Watch low(BREAKPOINT_EE, data, 1, MEMCHECK_WRITE, log);
			Watch high(BREAKPOINT_EE, data + 15, 1, MEMCHECK_WRITE, log);
			RunEE(h, jit, 1);
			ASSERT_EQ(PinePoint::Rows().size(), 2u);
			EXPECT_EQ(PinePoint::Rows()[0].start, data);
			EXPECT_EQ(PinePoint::Rows()[1].start, data + 15);
			for (const auto& row : PinePoint::Rows())
			{
				EXPECT_TRUE(row.committed);
				EXPECT_EQ(row.address, data);
				EXPECT_EQ(row.va, data);
				EXPECT_EQ(row.size, 16u);
				EXPECT_EQ(row.after.front(), 1);
				EXPECT_EQ(row.after.back(), 0xff);
			}
			EXPECT_FALSE(CBreakPoints::GetPineTriggered());
		}
	}

	TEST(PineAccess, UnmappedSlotCannotReportAChange)
	{
		for (bool jit : {false, true})
		{
			EeRecTestHarness h;
			h.SetGpr64(reg::a0, 0x40000000u);
			h.LoadProgram({BEQ(reg::zero, reg::zero, 2), SW(reg::zero, 0, reg::a0), NOP, NOP});
			Watch watch(BREAKPOINT_EE, data, 4, MEMCHECK_WRITE, changed);
			const bool fastmem = EmuConfig.Cpu.Recompiler.EnableFastmem;
			EmuConfig.Cpu.Recompiler.EnableFastmem = false;
			RunEE(h, jit, 1);
			EmuConfig.Cpu.Recompiler.EnableFastmem = fastmem;
			EXPECT_FALSE(CBreakPoints::GetPineTriggered());
			EXPECT_FALSE(PinePoint::Pending(BREAKPOINT_EE));
			EXPECT_EQ(PinePoint::Trigger(), nullptr);
			EXPECT_EQ(CBreakPoints::GetMemChecks(BREAKPOINT_EE).front().totalHits, 0u);
		}
	}

	TEST(PineAccess, DisabledChangeWatchLeavesOrdinaryStoreAlone)
	{
		EeRecTestHarness h;
		h.SetGpr64(reg::a0, data);
		h.SetGpr64(reg::a1, 77);
		memWrite32(data, 44);
		h.LoadProgram({SW(reg::a1, 0, reg::a0), ADDIU(reg::v0, reg::zero, 1)});
		Watch watch(BREAKPOINT_EE, data, 4, MEMCHECK_WRITE, {false, true, false, {}, {}, true});
		EXPECT_FALSE(CBreakPoints::HasPineChanges(BREAKPOINT_EE));
		h.RunJitNoDiff();
		EXPECT_EQ(memRead32(data), 77u);
		EXPECT_EQ(h.GetGprJit(reg::v0), 1u);
		EXPECT_TRUE(PinePoint::Rows().empty());
		EXPECT_EQ(PinePoint::Trigger(), nullptr);
	}

	TEST(PineAccess, IOPMirrorResolvesToPhysicalWord)
	{
		for (const auto mode : {JitTestHarness::Mode::InterpOnly, JitTestHarness::Mode::JitOnly})
		{
			JitTestHarness h(mode);
			constexpr u32 alias = 0x80600000u + data;
			h.SetGpr(reg::a0, alias);
			h.SetGpr(reg::a1, 0x01020304);
			h.WriteU32(data, 4);
			h.LoadProgram({SW(reg::a1, 0, reg::a0), NOP});
			Watch watch(BREAKPOINT_IOP, data + 1, 3, MEMCHECK_WRITE, changed);
			h.Run();
			ASSERT_TRUE(PinePoint::Committed());
			EXPECT_EQ(PinePoint::Trigger()->va, alias);
			EXPECT_EQ(PinePoint::Trigger()->address, data);
			EXPECT_EQ(h.ReadU32(data), 0x01020304u);
		}
	}

	TEST(PineAccess, IncompatibleModesFailBeforeInstallingAnything)
	{
		const auto mode = IopThread::GetMode();
		IopThread::s_mode = IopThreadMode::Threaded;
		for (const auto cpu : DEBUG_CPUS)
		{
			EXPECT_FALSE(PinePoint::SupportsChange(cpu));
			EXPECT_FALSE(CBreakPoints::AddPinePoint(cpu, data, data + 4, MEMCHECK_WRITE, false, {}, 0, changed));
			EXPECT_FALSE(CBreakPoints::HasPineChanges(cpu));
		}
		IopThread::s_mode = mode;
		for (const auto cpu : DEBUG_CPUS)
		{
			EXPECT_FALSE(CBreakPoints::AddPinePoint(cpu, data, data + 4, MEMCHECK_READWRITE, false, {}, 0, changed));
			EXPECT_FALSE(CBreakPoints::AddPinePoint(cpu, pc, 0, MEMCHECK_INVALID, false, {}, 0, changed));
			EXPECT_FALSE(CBreakPoints::HasPineChanges(cpu));
		}
	}

	TEST(PineAccess, ProspectiveStopCancelsIOPChangeUntilResumedStore)
	{
		for (const auto mode : {JitTestHarness::Mode::InterpOnly, JitTestHarness::Mode::JitOnly})
		{
			JitTestHarness h(mode);
			h.SetGpr(reg::a0, data);
			h.SetGpr(reg::a1, 0x01020304);
			h.WriteU32(data, 0);
			h.LoadProgram({SW(reg::a1, 0, reg::a0), NOP});
			Watch change(BREAKPOINT_IOP, data, 1, MEMCHECK_WRITE, changed);
			Watch ordinary(BREAKPOINT_IOP, data + 3, 1, MEMCHECK_WRITE);
			h.Run();
			ASSERT_TRUE(CBreakPoints::GetPineTriggered());
			EXPECT_FALSE(PinePoint::Committed());
			EXPECT_FALSE(PinePoint::Pending(BREAKPOINT_IOP));
			EXPECT_EQ(psxRegs.pc, pc);
			EXPECT_EQ(h.ReadU32(data), 0u);

			CBreakPoints::SetBreakpointTriggered(false);
			CBreakPoints::SetSkipFirst(BREAKPOINT_IOP, pc);
			h.RunResume();
			ASSERT_TRUE(PinePoint::Committed());
			EXPECT_EQ(psxRegs.pc, pc + 4);
			EXPECT_EQ(h.ReadU32(data), 0x01020304u);
		}
	}
} // namespace
