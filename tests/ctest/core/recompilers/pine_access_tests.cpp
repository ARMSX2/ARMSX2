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

	PinePoint::Options AfterAccess(bool resume = false)
	{
		PinePoint::Options options{};
		options.log = options.resume = resume;
		options.afterAccess = true;
		return options;
	}

	TEST(PineAccess, EEReadStopsAfterUpdatingItsBase)
	{
		for (bool jit : {false, true})
		{
			EeRecTestHarness h;
			constexpr u32 alias = 0x80000000u + data;
			h.SetGpr64(reg::a0, alias);
			memWrite32(data, 0x12cdef90);
			h.LoadProgram({LW(reg::a0, 0, reg::a0), ADDIU(reg::v0, reg::zero, 1)});
			Watch watch(BREAKPOINT_EE, data + 3, 1, MEMCHECK_READ, AfterAccess());
			RunEE(h, jit, 2);
			ASSERT_TRUE(PinePoint::Committed());
			EXPECT_EQ(cpuRegs.pc, pc + 4);
			EXPECT_EQ(cpuRegs.GPR.n.a0.UL[0], 0x12cdef90u);
			EXPECT_EQ(cpuRegs.GPR.n.v0.UL[0], 0u);
			const auto& hit = *PinePoint::Trigger();
			EXPECT_EQ(hit.pc, pc);
			EXPECT_EQ(hit.va, alias);
			EXPECT_EQ(hit.address, data);
			EXPECT_EQ(hit.access, MEMCHECK_READ);
			EXPECT_EQ(hit.size, 4u);
			EXPECT_EQ(hit.before[0], 0x90);
			EXPECT_EQ(hit.before[3], 0x12);
			EXPECT_EQ(hit.word, LW(reg::a0, 0, reg::a0));
			EXPECT_EQ(hit.successor, pc + 4);
			EXPECT_EQ(hit.registerSize, 8u);
			EXPECT_EQ(hit.registerBytes[0], 0x90);
			EXPECT_EQ(hit.registerBytes[3], 0x12);
			EXPECT_EQ(hit.after, hit.before);
		}
	}

	TEST(PineAccess, EEReadWriteLogsIdenticalStoresAndPartialReads)
	{
		for (bool jit : {false, true})
		{
			EeRecTestHarness h;
			h.SetGpr64(reg::a0, data);
			h.SetGpr64(reg::v0, 0x11223344);
			memWrite32(data, 0x11223344);
			h.LoadProgram({SW(reg::v0, 0, reg::a0), IType(0x22, reg::a0, reg::v1, 1), SW(reg::zero, 0, reg::a0)});
			Watch watch(BREAKPOINT_EE, data + 1, 1, MEMCHECK_READWRITE, AfterAccess(true));
			RunEE(h, jit, 3);
			const auto rows = PinePoint::Rows();
			ASSERT_EQ(rows.size(), 3u);
			EXPECT_TRUE(rows[0].committed);
			EXPECT_EQ(rows[0].access, MEMCHECK_WRITE);
			EXPECT_EQ(rows[0].before, rows[0].after);
			EXPECT_TRUE(rows[1].committed);
			EXPECT_EQ(rows[1].access, MEMCHECK_READ);
			EXPECT_EQ(rows[1].size, 2u);
			EXPECT_EQ(rows[1].before[0], 0x44);
			EXPECT_EQ(rows[1].before[1], 0x33);
			EXPECT_TRUE(rows[2].committed);
			EXPECT_EQ(rows[2].access, MEMCHECK_WRITE);
			EXPECT_EQ(rows[2].before[0], 0x44);
			EXPECT_EQ(rows[2].after[0], 0);
		}
	}

	TEST(PineAccess, IOPReadStopsAtSlotSuccessor)
	{
		for (const auto mode : {JitTestHarness::Mode::InterpOnly, JitTestHarness::Mode::JitOnly})
		{
			JitTestHarness h(mode);
			constexpr u32 alias = 0x80600000u + data;
			h.SetGpr(reg::a0, alias);
			h.WriteU32(data, 0x12345678);
			h.LoadProgram({BEQ(reg::zero, reg::zero, 2), LW(reg::v0, 0, reg::a0), NOP, ADDIU(reg::v1, reg::zero, 1)});
			Watch watch(BREAKPOINT_IOP, data, 1, MEMCHECK_READ, AfterAccess());
			h.Run();
			ASSERT_TRUE(PinePoint::Committed());
			const auto& hit = *PinePoint::Trigger();
			EXPECT_EQ(hit.access, MEMCHECK_READ);
			EXPECT_EQ(hit.va, alias);
			EXPECT_EQ(hit.address, data);
			EXPECT_EQ(hit.pc, pc + 4);
			EXPECT_EQ(hit.before[0], 0x78);
			EXPECT_EQ(hit.word, LW(reg::v0, 0, reg::a0));
			EXPECT_EQ(hit.successor, pc + 12);
			EXPECT_EQ(hit.registerSize, 4u);
			EXPECT_EQ(hit.registerBytes[0], 0x78);
			EXPECT_EQ(hit.after, hit.before);
			EXPECT_EQ(psxRegs.pc, pc + 12);
			EXPECT_EQ(psxRegs.GPR.n.v0, 0x12345678u);
			EXPECT_EQ(psxRegs.GPR.n.v1, 0u);
		}
	}

	TEST(PineAccess, IOPReadWriteIncludesIdenticalStore)
	{
		for (const auto mode : {JitTestHarness::Mode::InterpOnly, JitTestHarness::Mode::JitOnly})
		{
			JitTestHarness h(mode);
			h.SetGpr(reg::a0, data);
			h.WriteU32(data, 0x11000000);
			h.LoadProgram({LW(reg::v0, 0, reg::a0), NOP, SW(reg::v0, 0, reg::a0)});
			Watch watch(BREAKPOINT_IOP, data + 3, 1, MEMCHECK_READWRITE, AfterAccess(true));
			h.Run();
			const auto rows = PinePoint::Rows();
			ASSERT_EQ(rows.size(), 2u);
			EXPECT_TRUE(rows[0].committed);
			EXPECT_EQ(rows[0].access, MEMCHECK_READ);
			EXPECT_EQ(rows[0].before[3], 0x11);
			EXPECT_TRUE(rows[1].committed);
			EXPECT_EQ(rows[1].access, MEMCHECK_WRITE);
			EXPECT_EQ(rows[1].before[3], 0x11);
			EXPECT_EQ(rows[1].after, rows[1].before);
		}
	}

	TEST(PineAccess, CancelledReadCannotCommit)
	{
		Watch watch(BREAKPOINT_EE, data, 4, MEMCHECK_READ, AfterAccess());
		PinePoint::PrepareEE(pc, LW(reg::v0, 0, reg::a0), data);
		ASSERT_TRUE(PinePoint::Pending(BREAKPOINT_EE));
		PinePoint::Cancel(BREAKPOINT_EE);
		EXPECT_FALSE(CBreakPoints::CommitPineChanges(BREAKPOINT_EE));
		EXPECT_EQ(PinePoint::Trigger(), nullptr);
	}

	TEST(PineAccess, EEReadInAnnulledAndTakenSlots)
	{
		for (bool jit : {false, true})
		{
			EeRecTestHarness h;
			h.SetGpr64(reg::a0, data);
			memWrite32(data, 0x12345678);
			h.LoadProgram({IType(0x15, reg::zero, reg::zero, 1), LW(reg::v0, 0, reg::a0),
				BEQ(reg::zero, reg::zero, 2), LW(reg::v1, 0, reg::a0), NOP, NOP});
			Watch watch(BREAKPOINT_EE, data, 4, MEMCHECK_READ, AfterAccess());
			RunEE(h, jit, 3);
			ASSERT_TRUE(PinePoint::Committed());
			EXPECT_EQ(PinePoint::Trigger()->pc, pc + 12);
			EXPECT_EQ(PinePoint::Trigger()->successor, pc + 20);
			EXPECT_EQ(cpuRegs.pc, pc + 20);
			EXPECT_EQ(cpuRegs.GPR.n.v0.UL[0], 0u);
			EXPECT_EQ(cpuRegs.GPR.n.v1.UL[0], 0x12345678u);
		}
	}

	TEST(PineAccess, EERemappedQuadReadCapturesAllLanes)
	{
		for (bool jit : {false, true})
		{
			EeRecTestHarness h;
			constexpr u32 alias = 0x00640000;
			memWrite64(data, 0x1234);
			memWrite64(data + 8, 0x8899aabbccddeeffULL);
			h.SetGpr64(reg::a0, alias);
			h.LoadProgram({IType(0x1e, reg::a0, reg::a1, 9), NOP});
			Watch watch(BREAKPOINT_EE, data + 15, 1, MEMCHECK_READ, AfterAccess());
			vtlb_VMap(alias, data, 4096);
			RunEE(h, jit, 1);
			vtlb_VMap(alias, alias, 4096);
			ASSERT_TRUE(PinePoint::Committed());
			const auto& hit = *PinePoint::Trigger();
			EXPECT_EQ(hit.va, alias);
			EXPECT_EQ(hit.address, data);
			EXPECT_EQ(hit.size, 16u);
			EXPECT_EQ(hit.registerSize, 16u);
			EXPECT_EQ(hit.registerBytes, hit.before);
			EXPECT_EQ(hit.registerBytes.front(), 0x34);
			EXPECT_EQ(hit.registerBytes.back(), 0x88);
		}
	}

	TEST(PineAccess, IOPPartialReadResumesPastProspectiveStop)
	{
		for (const auto mode : {JitTestHarness::Mode::InterpOnly, JitTestHarness::Mode::JitOnly})
		{
			JitTestHarness h(mode);
			h.SetGpr(reg::a0, data);
			h.SetGpr(reg::v0, 0xaabbccdd);
			h.WriteU32(data, 0x11223344);
			h.LoadProgram({IType(0x26, reg::a0, reg::v0, 1), NOP});
			Watch after(BREAKPOINT_IOP, data + 3, 1, MEMCHECK_READ, AfterAccess());
			Watch before(BREAKPOINT_IOP, data + 1, 1, MEMCHECK_READ);
			h.Run();
			ASSERT_TRUE(CBreakPoints::GetPineTriggered());
			EXPECT_FALSE(PinePoint::Committed());
			EXPECT_FALSE(PinePoint::Pending(BREAKPOINT_IOP));
			EXPECT_EQ(psxRegs.pc, pc);
			CBreakPoints::SetBreakpointTriggered(false);
			CBreakPoints::SetSkipFirst(BREAKPOINT_IOP, pc);
			h.RunResume();
			ASSERT_TRUE(PinePoint::Committed());
			const auto& hit = *PinePoint::Trigger();
			EXPECT_EQ(hit.va, data + 1);
			EXPECT_EQ(hit.size, 3u);
			EXPECT_EQ(hit.before[0], 0x33);
			EXPECT_EQ(hit.before[2], 0x11);
			EXPECT_EQ(hit.registerBytes[3], 0xaa);
			EXPECT_EQ(psxRegs.GPR.n.v0, 0xaa112233u);
		}
	}

	TEST(PineAccess, UncertainReadForcesStopWithoutCommittedBytes)
	{
		for (u32 conflict : {0u, 1u, 2u, 3u})
		{
			EeRecTestHarness h;
			h.SetGpr64(reg::v0, conflict == 0 ? 9 : 5);
			memWrite32(data, 5);
			Watch watch(BREAKPOINT_EE, data, 4, MEMCHECK_READ, AfterAccess(true));
			PinePoint::PrepareEE(pc, LW(reg::v0, 0, reg::a0), data + (conflict == 1));
			ASSERT_TRUE(PinePoint::Pending(BREAKPOINT_EE));
			if (conflict == 2)
				memWrite32(data, 42);
			if (conflict == 3)
				vtlb_VMap(data, data + 4096, 4096);
			const bool stop = CBreakPoints::CommitPineChanges(BREAKPOINT_EE);
			if (conflict == 3)
				vtlb_VMap(data, data, 4096);
			ASSERT_TRUE(stop);
			ASSERT_NE(PinePoint::Trigger(), nullptr);
			const auto& hit = *PinePoint::Trigger();
			EXPECT_TRUE(hit.accessFault);
			EXPECT_FALSE(hit.predicateFault);
			EXPECT_FALSE(hit.committed);
			EXPECT_EQ(hit.total, 0u);
			EXPECT_EQ(hit.registerSize, 0u);
			EXPECT_EQ(hit.before[0], 0);
			EXPECT_EQ(hit.after[0], 0);
		}
	}

	TEST(PineAccess, IsolatedIOPWriteCannotProveIdenticalStore)
	{
		JitTestHarness h(JitTestHarness::Mode::InterpOnly);
		h.SetGpr(reg::a0, data);
		h.SetGpr(reg::v0, 7);
		h.WriteU32(data, 7);
		Watch watch(BREAKPOINT_IOP, data, 1, MEMCHECK_WRITE, AfterAccess());
		const auto status = psxRegs.CP0.n.Status;
		psxRegs.CP0.n.Status |= 0x10000;
		PinePoint::Stage(BREAKPOINT_IOP, pc, SW(reg::v0, 0, reg::a0), data, data, 4, MEMCHECK_WRITE);
		psxRegs.CP0.n.Status = status;
		ASSERT_TRUE(CBreakPoints::CommitPineChanges(BREAKPOINT_IOP));
		EXPECT_TRUE(PinePoint::Trigger()->accessFault);
		EXPECT_FALSE(PinePoint::Committed());
	}

	TEST(PineAccess, RejectsIncompatibleAfterAccessPolicy)
	{
		for (const auto cpu : DEBUG_CPUS)
		{
			auto options = AfterAccess();
			EXPECT_FALSE(CBreakPoints::AddPinePoint(cpu, pc, 0, MEMCHECK_INVALID, false, {}, 0, options));
			options.change = true;
			EXPECT_FALSE(CBreakPoints::AddPinePoint(cpu, data, data + 1, MEMCHECK_WRITE, false, {}, 0, options));
			EXPECT_FALSE(CBreakPoints::HasPineChanges(cpu));
		}
	}

	TEST(PineAccess, ReplacingPolicyDiscardsStagedRead)
	{
		Watch watch(BREAKPOINT_EE, data, 4, MEMCHECK_READ, AfterAccess());
		PinePoint::PrepareEE(pc, LW(reg::v0, 0, reg::a0), data);
		ASSERT_TRUE(PinePoint::Pending(BREAKPOINT_EE));
		const PinePoint::Target previous{data, data + 4, false};
		ASSERT_TRUE(CBreakPoints::AddPinePoint(BREAKPOINT_EE, data, data + 4, MEMCHECK_READ, false,
			{}, 0, AfterAccess(true), &previous));
		EXPECT_FALSE(PinePoint::Pending(BREAKPOINT_EE));
		EXPECT_FALSE(CBreakPoints::CommitPineChanges(BREAKPOINT_EE));
		EXPECT_TRUE(PinePoint::Rows().empty());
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
