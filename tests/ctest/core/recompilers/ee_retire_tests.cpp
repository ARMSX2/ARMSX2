// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "harness/EeRecTestHarness.h"
#include "Config.h"
#include "DebugTools/BiosDebugData.h"
#include "DebugTools/Breakpoints.h"
#include "DebugTools/PineOrder.h"
#include "DebugTools/PineRetire.h"
#include "Memory.h"
#include "R5900.h"
#include "vtlb.h"

#include <array>
#include <cstring>
#include <gtest/gtest.h>

using namespace recompiler_tests;
using namespace mips;

namespace
{
	constexpr u32 start = RecompilerTestEnvironment::kProgramPc;
	constexpr u32 data = 0x00140000;
	constexpr u32 park = RecompilerTestEnvironment::kParkingPc;
	constexpr PineRetire::Range ranges[] = {{data, 8}, {data, 4}};

	class EeRetire : public ::testing::Test
	{
	protected:
		void TearDown() override
		{
			PineRetire::GuardFetch(UINT32_MAX);
			PineRetire::GuardCode(nullptr);
			PineRetire::Reset();
			recCpu.Reset();
		}
	};

#if defined(__linux__) && !defined(__ANDROID__) && defined(ARCH_ARM64)
	struct OrderGuard
	{
		const decltype(EmuConfig.Cpu.Recompiler) previous = EmuConfig.Cpu.Recompiler;
		decltype(Cpu) cpu = Cpu;

		explicit OrderGuard(bool fastmem = false)
		{
			Cpu = &recCpu;
			EmuConfig.Cpu.Recompiler.EnableEE = true;
			EmuConfig.Cpu.Recompiler.EnableEECache = false;
			EmuConfig.Cpu.Recompiler.EnableFastmem = fastmem;
			vtlb_ResetFastmem();
			mmap_ResetBlockTracking();
			recCpu.Reset();
		}

		~OrderGuard()
		{
			PineOrder::Reset();
			PineRetire::Reset();
			mmap_ResetBlockTracking();
			EmuConfig.Cpu.Recompiler = previous;
			vtlb_ResetFastmem();
			recCpu.Reset();
			Cpu = cpu;
		}
	};

	void ExerciseStores(bool fastmem)
	{
		OrderGuard guard(fastmem);
		constexpr u32 word = 0x11223344;
		constexpr PineRetire::Range watch[] = {{data + 32, 4}};
		for (u32 overlap : {0u, 1u, 2u})
		{
			EeRecTestHarness h;
			Cpu = &recCpu;
			h.SetGpr64(reg::a0, data);
			h.SetGpr64(reg::a1, data | 0x80000000u);
			h.SetGpr128(reg::s0, 0x5566778811223344ull, 0x123456789abcdef0ull);
			h.LoadProgram({SB(reg::s0, 0, reg::a1), SH(reg::s0, 2, reg::a0),
				SW(reg::s0, overlap == 1 ? 32 : 4, reg::a1), mips::ee::SD(reg::s0, 8, reg::a0),
				mips::ee::SQ(reg::s0, overlap == 2 ? 32 : 16, reg::a1), LW(reg::v0, 32, reg::a0)});
			memWrite32(data + 32, word);
			ASSERT_TRUE(PineOrder::Arm(data + 32, word));
			ASSERT_TRUE(PineRetire::Begin(watch, false, true));
			recCpu.Reset();
			h.RunJitNoDiff();
			const auto result = PineOrder::Result();
			ASSERT_TRUE(result.observed);
			EXPECT_EQ(result.pc, start + 20);
			EXPECT_EQ(result.loaded, word);
			EXPECT_EQ(h.GetGprJit(reg::v0), word);
			EXPECT_EQ(h.GetGpr64Jit(reg::s0), 0x5566778811223344ull);
			EXPECT_EQ(memRead8(data), 0x44u);
			EXPECT_EQ(memRead16(data + 2), 0x3344u);
			EXPECT_EQ(memRead64(data + 8), 0x5566778811223344ull);
			EXPECT_EQ(memRead64(data + (overlap == 2 ? 40 : 24)), 0x123456789abcdef0ull);
			EXPECT_EQ(result.clean, overlap == 0) << result.reason;
			EXPECT_EQ(result.gap, overlap != 0);
			EXPECT_EQ(CHECK_FASTMEM, fastmem);
			EXPECT_EQ(result.fastmem, fastmem);
			EXPECT_EQ(result.aliases != 0, fastmem);
			if (fastmem)
				EXPECT_TRUE(vtlb_IsFaultingPC(start + 4));
			if (overlap)
			{
				EXPECT_STREQ(result.reason, "pageWrite");
				EXPECT_EQ(result.faultOffset, data + 32);
			}
			PineOrder::Reset();
			PineRetire::Reset();
		}
	}

	TEST_F(EeRetire, SoftmemStoresProveOnlyDisjointWrites)
	{
		ExerciseStores(false);
	}

	TEST_F(EeRetire, FastmemStoresBackpatchOnlyForGuardedPage)
	{
		ExerciseStores(true);
	}

	TEST_F(EeRetire, FastmemGuardCoversAlreadyCompiledAndBackpatchedStores)
	{
		OrderGuard guard(true);
		EeRecTestHarness h;
		h.SetGpr64(reg::a0, data);
		h.SetGpr64(reg::a1, data + __pagesize);
		h.LoadProgram({SW(reg::zero, 4, reg::a0), SW(reg::zero, 4, reg::a1), LW(reg::v0, 0, reg::a0)});
		memWrite32(data, 9);
		ASSERT_TRUE(PineRetire::Begin(ranges, false, true));
		h.RunJitNoDiff();
		EXPECT_FALSE(vtlb_IsFaultingPC(start + 4));
		for (int pass = 0; pass < 2; pass++)
		{
			Cpu = &recCpu;
			memWrite32(data + 4, 7);
			memWrite32(data + __pagesize + 4, 11);
			ASSERT_TRUE(PineOrder::Arm(data, 9));
			h.RunJitNoDiff(EeRecTestHarness::RunMode::PreserveCache);
			const auto result = PineOrder::Result();
			EXPECT_TRUE(result.clean) << result.reason;
			EXPECT_EQ(result.pc, start + 8);
			EXPECT_TRUE(vtlb_IsFaultingPC(start + 4));
			EXPECT_FALSE(vtlb_IsFaultingPC(start + 8));
			EXPECT_EQ(memRead32(data + 4), 0u);
			EXPECT_EQ(memRead32(data + __pagesize + 4), 0u);
			PineOrder::Reset();
		}
	}

	void ExerciseCode(bool fastmem)
	{
		OrderGuard guard(fastmem);
		EeRecTestHarness h;
		constexpr PineRetire::Range watch[] = {{start + 0x800, 4}};
		memWrite32(start + 0x800, 9);
		h.SetGpr64(reg::a0, start);
		h.SetGpr64(reg::a1, ADDIU(reg::v0, reg::zero, 2));
		// Execute a block, change its first instruction, then call it again.
		h.LoadProgramNoTerm({JAL(start + 32), NOP, SW(reg::a1, 32, reg::a0), NOP,
			JAL(start + 32), NOP, J(park), LW(reg::v1, 0x800, reg::a0),
			ADDIU(reg::v0, reg::zero, 1), JR(reg::ra), NOP});
		ASSERT_TRUE(PineOrder::Arm(start + 0x800, 9));
		ASSERT_TRUE(PineRetire::Begin(watch, false, true));
		h.RunJitNoDiff();
		EXPECT_EQ(h.GetGprJit(reg::v0), 2u);
		EXPECT_EQ(h.GetGprJit(reg::v1), 9u);
		const auto result = PineOrder::Result();
		EXPECT_TRUE(result.observed);
		EXPECT_TRUE(result.clean) << result.reason;
		EXPECT_FALSE(result.gap);
	}

	TEST_F(EeRetire, SoftmemCodeSharingGuardedPageChecksItsOwnInstructions)
	{
		ExerciseCode(false);
	}

	TEST_F(EeRetire, FastmemCodeSharingGuardedPageChecksItsOwnInstructions)
	{
		ExerciseCode(true);
	}

	TEST_F(EeRetire, SoftmemPreviouslyCompiledDirectStoreStillFaults)
	{
		OrderGuard guard;
		EeRecTestHarness h;
		h.SetGpr64(reg::a0, data);
		h.LoadProgram({SW(reg::zero, 4, reg::a0), LW(reg::v0, 0, reg::a0)});
		memWrite32(data, 9);
		ASSERT_TRUE(PineRetire::Begin(ranges, false, true));
		h.RunJitNoDiff();
		Cpu = &recCpu;
		ASSERT_TRUE(PineOrder::Arm(data, 9));
		h.RunJitNoDiff(EeRecTestHarness::RunMode::PreserveCache);
		const auto result = PineOrder::Result();
		EXPECT_TRUE(result.observed);
		EXPECT_FALSE(result.clean);
		EXPECT_STREQ(result.reason, "pageWrite");
		EXPECT_EQ(result.faultOffset, data + 4);
	}

	TEST_F(EeRetire, SoftmemGuardRejectsForeignMapsAndYieldsToCodeProtection)
	{
		OrderGuard guard;
		EmuConfig.Cpu.Recompiler.EnableFastmem = true;
		EXPECT_FALSE(PineOrder::Supported());
		EmuConfig.Cpu.Recompiler.EnableFastmem = false;
		auto& map = vtlb_private::vtlbdata.vmap;
		auto* const owned = map;
		map = owned + 1;
		EXPECT_FALSE(PineOrder::Supported());
		map = owned;
		memWrite32(data, 9);
		ASSERT_TRUE(PineOrder::Arm(data, 9));
		Cpu = &intCpu;
		EmuConfig.Cpu.Recompiler.EnableEE = false;
		EXPECT_TRUE(PineOrder::Result().gap);
		PineOrder::Reset();
		Cpu = &recCpu;
		EmuConfig.Cpu.Recompiler.EnableEE = true;
		ASSERT_TRUE(PineOrder::Arm(data, 9));
		mmap_MarkCountedRamPage(data);
		PineOrder::OnLoad(data, start, 9, 1);
		EXPECT_TRUE(PineOrder::Result().gap);
		EXPECT_FALSE(PineOrder::Result().clean);
		EXPECT_EQ(mmap_GetRamPageInfo(data), ProtMode_Write);
		PineOrder::Reset();
		EXPECT_EQ(mmap_GetRamPageInfo(data), ProtMode_Write);
		EXPECT_FALSE(PineOrder::Arm(data, 9));
	}
#endif

	TEST_F(EeRetire, FirstCommittedStoreStopsBeforeNextInstruction)
	{
		EeRecTestHarness h;
		h.SetGpr64(reg::a0, data - 4);
		h.SetGpr64(reg::a1, 0x12345678);
		memWrite32(data, 7);
		h.LoadProgram({ADDIU(reg::a0, reg::a0, 4), SW(reg::a1, 0, reg::a0),
			ADDIU(reg::a1, reg::a1, 1), SW(reg::a1, 0, reg::a0)});
		ASSERT_TRUE(PineRetire::Begin(ranges, true, false));
		h.RunJitNoDiff();
		ASSERT_TRUE(PineRetire::Stopped());
		ASSERT_EQ(PineRetire::Events().size(), 1u);
		const auto& e = PineRetire::Events().front();
		EXPECT_FALSE(e.load);
		EXPECT_FALSE(e.slot);
		EXPECT_EQ(e.pc, start + 4);
		EXPECT_EQ(e.word, SW(reg::a1, 0, reg::a0));
		EXPECT_EQ(e.successor, start + 8);
		EXPECT_EQ(e.va, data);
		EXPECT_EQ(e.addr, data);
		EXPECT_EQ(e.before, 7u);
		EXPECT_EQ(e.after, 0x12345678u);
		EXPECT_EQ(e.cycle, h.JitSnapshot().regs.cycle);
		EXPECT_EQ(h.JitSnapshot().regs.pc, e.successor);
		EXPECT_EQ(h.GetGprJit(reg::a1), 0x12345678u);
		EXPECT_EQ(memRead32(data), e.after);
	}

	TEST_F(EeRetire, SameValueStoreThroughMappedPageAndLoadToBase)
	{
		constexpr u32 alias = 0x00640000;
		for (bool jit : {false, true})
		{
			EeRecTestHarness h;
			memWrite32(data, 0x89abcdef);
			h.SetGpr64(reg::a0, alias + 4);
			h.SetGpr64(reg::a1, 0x89abcdef);
			h.LoadProgram({SW(reg::a1, -4, reg::a0), LW(reg::zero, -4, reg::a0),
				LW(reg::a0, -4, reg::a0)});
			ASSERT_TRUE(PineRetire::Begin(ranges, false, true));
			vtlb_VMap(alias, data, 4096);
			if (jit)
				h.RunJitNoDiff();
			else
				h.RunInterpOnly();
			vtlb_VMap(alias, alias, 4096);
			PineRetire::End();
			ASSERT_EQ(PineRetire::Events().size(), 3u);
			for (u32 i = 0; i < 3; i++)
			{
				const auto& e = PineRetire::Events()[i];
				EXPECT_EQ(e.load, i != 0);
				EXPECT_EQ(e.pc, start + 4 * i);
				EXPECT_EQ(e.va, alias);
				EXPECT_EQ(e.addr, data);
				EXPECT_EQ(e.before, 0x89abcdefu);
				EXPECT_EQ(e.after, 0x89abcdefu);
			}
			EXPECT_EQ(h.GetGpr64Jit(reg::a0), 0xffffffff89abcdefull);
		}
	}

	TEST_F(EeRetire, TakenAndUntakenStoreSlotsReportActualSuccessor)
	{
		for (bool jit : {false, true})
		{
			for (u32 taken : {0u, 1u})
			{
				EeRecTestHarness h;
				h.SetGpr64(reg::a0, data);
				h.SetGpr64(reg::a1, taken);
				memWrite32(data, 9);
				h.LoadProgram({BNE(reg::a1, reg::zero, 2), SW(reg::a1, 0, reg::a0),
					ADDIU(reg::v0, reg::zero, 1), NOP});
				ASSERT_TRUE(PineRetire::Begin(ranges, false, false));
				if (jit)
					h.RunJitNoDiff();
				else
					h.RunInterpOnly();
				PineRetire::End();
				ASSERT_EQ(PineRetire::Events().size(), 1u);
				const auto& e = PineRetire::Events().front();
				EXPECT_TRUE(e.slot);
				EXPECT_EQ(e.pc, start + 4);
				EXPECT_EQ(e.successor, start + 8 + taken * 4);
				EXPECT_EQ(e.before, 9u);
				EXPECT_EQ(e.after, taken);
				EXPECT_EQ(h.GetGprJit(reg::v0), 1u - taken);
			}
		}
	}

	TEST_F(EeRetire, StopAfterIndirectBranchSlotUsesLatchedTarget)
	{
		EeRecTestHarness h;
		h.SetGpr64(reg::a0, data);
		h.SetGpr64(reg::a1, start + 12);
		h.LoadProgram({JALR(reg::a1, reg::a1), SW(reg::a1, 0, reg::a0),
			ADDIU(reg::v0, reg::zero, 7), J(park), NOP});
		ASSERT_TRUE(PineRetire::Begin(ranges, true, false));
		h.RunJitNoDiff();
		ASSERT_TRUE(PineRetire::Stopped());
		ASSERT_EQ(PineRetire::Events().size(), 1u);
		const auto& e = PineRetire::Events().front();
		EXPECT_TRUE(e.slot);
		EXPECT_EQ(e.after, start + 8);
		EXPECT_EQ(e.successor, start + 12);
		EXPECT_EQ(h.JitSnapshot().regs.pc, e.successor);
		EXPECT_EQ(memRead32(data), start + 8);
		EXPECT_EQ(h.GetGprJit(reg::v0), 0u);
	}

	TEST_F(EeRetire, AnnulledStoreNeverAppearsAndLoadsNeverStop)
	{
		EeRecTestHarness h;
		memWrite32(data, 99);
		h.SetGpr64(reg::a0, data);
		h.LoadProgram({IType(0x15, reg::zero, reg::zero, 1), SW(reg::zero, 0, reg::a0),
			LW(reg::v0, 0, reg::a0), SW(reg::v0, 4, reg::a0)});
		ASSERT_TRUE(PineRetire::Begin(ranges, true, true));
		h.RunJitNoDiff();
		ASSERT_TRUE(PineRetire::Stopped());
		ASSERT_EQ(PineRetire::Events().size(), 2u);
		EXPECT_TRUE(PineRetire::Events()[0].load);
		EXPECT_EQ(PineRetire::Events()[0].after, 99u);
		EXPECT_EQ(PineRetire::Events()[1].id, 1u);
		EXPECT_EQ(PineRetire::Events()[1].addr, data + 4);
		EXPECT_EQ(h.JitSnapshot().regs.pc, start + 16);
	}

	TEST_F(EeRetire, FilteredStoresAndOverlappingRangesHaveOneOccurrence)
	{
		EeRecTestHarness h;
		h.SetGpr64(reg::a0, data - 8);
		h.SetGpr64(reg::t0, 4);
		h.LoadProgram({SW(reg::t0, 0, reg::a0), ADDIU(reg::a0, reg::a0, 4),
			ADDIU(reg::t0, reg::t0, -1), BNE(reg::t0, reg::zero, -4), NOP});
		ASSERT_TRUE(PineRetire::Begin(ranges, false, false));
		h.RunJitNoDiff();
		const auto counts = PineRetire::GetCounts();
		EXPECT_EQ(counts.seen, 4u);
		EXPECT_EQ(counts.filtered, 2u);
		EXPECT_EQ(counts.retained, 2u);
		EXPECT_EQ(counts.lost, 0u);
		ASSERT_EQ(PineRetire::Events().size(), 2u);
		EXPECT_EQ(PineRetire::Events()[0].id, 3u);
		EXPECT_EQ(PineRetire::Events()[1].id, 4u);
	}

	TEST_F(EeRetire, InterpreterRejectsUnalignedException)
	{
		EeRecTestHarness h;
		h.SetGpr64(reg::a0, data + 1);
		h.LoadProgram({SW(reg::zero, 0, reg::a0)});
		ASSERT_TRUE(PineRetire::Begin(ranges, true, false));
		cpuRegs.pc = start;
		intCpu.Step();
		EXPECT_FALSE(PineRetire::Stopped());
		EXPECT_TRUE(PineRetire::Events().empty());
		EXPECT_EQ(PineRetire::GetCounts().seen, 0u);
	}

	TEST_F(EeRetire, StepAtSelfLoopSkipsOnceAndReturnsToBranch)
	{
		EeRecTestHarness h;
		h.LoadProgramNoTerm({J(start), ADDIU(reg::a0, reg::a0, 1)});
		ASSERT_TRUE(CBreakPoints::AddPinePoint(BREAKPOINT_EE, start, 0, MEMCHECK_INVALID, true));
		CBreakPoints::SetSkipFirst(BREAKPOINT_EE, start);
		h.RunJitNoDiff();
		EXPECT_TRUE(CBreakPoints::GetPineTriggered());
		EXPECT_EQ(h.JitSnapshot().regs.pc, start);
		EXPECT_EQ(h.GetGprJit(reg::a0), 1u);
		CBreakPoints::RemovePinePoint(BREAKPOINT_EE, start, 0, true);
		CBreakPoints::SetBreakpointTriggered(false);
		CBreakPoints::SetSkipFirst(BREAKPOINT_EE, 0);
	}

	TEST_F(EeRetire, TlbMissInStoreSlotNeverReportsRetirement)
	{
		for (bool jit : {false, true})
		{
			EeRecTestHarness h;
			h.SetGpr64(reg::a0, 0x40000000u);
			h.LoadProgram({BEQ(reg::zero, reg::zero, 2), SW(reg::zero, 0, reg::a0),
				ADDIU(reg::v0, reg::zero, 7), ADDIU(reg::v1, reg::zero, 9)});
			ASSERT_TRUE(PineRetire::Begin(ranges, true, true));
			if (jit)
			{
				const bool fastmem = EmuConfig.Cpu.Recompiler.EnableFastmem;
				EmuConfig.Cpu.Recompiler.EnableFastmem = false;
				h.RunJitNoDiff();
				EmuConfig.Cpu.Recompiler.EnableFastmem = fastmem;
				// The recompiler reports the miss and continues. Even when
				// the handler returns, the store has no RAM backing.
				EXPECT_EQ(h.GetGprJit(reg::v1), 9u);
			}
			else
			{
				h.RunInterpOnly();
				EXPECT_EQ(h.GetCp0Interp(13) & 0x800000ffu, 0x8000000cu);
				EXPECT_EQ(h.GetCp0Interp(14), start);
				EXPECT_EQ(h.GetCp0Interp(8), 0x40000000u);
				EXPECT_EQ(h.GetGprInterp(reg::v1), 0u);
			}
			EXPECT_EQ(h.GetGprJit(reg::v0), 0u);
			EXPECT_FALSE(PineRetire::Stopped());
			EXPECT_TRUE(PineRetire::Events().empty());
			EXPECT_EQ(PineRetire::GetCounts().seen, 0u);
			PineRetire::End();
		}
	}

	struct UserThread
	{
		static constexpr u32 table = 0x18ff8;
		static constexpr u32 sp = 0x123f00;
		std::array<u8, 0x5018> kernel;
		std::array<EEInternalThread, 256> threads;

		explicit UserThread(EeRecTestHarness& h)
		{
			std::memcpy(kernel.data(), eeMem->Main, sizeof(kernel));
			std::memcpy(threads.data(), eeMem->Main + table, sizeof(threads));
			std::memset(eeMem->Main, 0, sizeof(kernel));
			std::memset(eeMem->Main + table, 0, sizeof(threads));
			memWrite32(0x4000, ThreadListInstructions[0]);
			memWrite32(0x4014, 0x3c028002);
			memWrite32(0x4018, 0x24429000);
			h.SetCp0(12, 0x10); // user mode
			h.SetGpr64(reg::sp, sp);
			h.SetGpr64(reg::a0, data);
			Switch(7);
		}

		void Switch(u32 tid)
		{
			std::memset(eeMem->Main + table, 0, sizeof(threads));
			EEInternalThread current{};
			current.status = static_cast<int>(ThreadStatus::THS_RUN);
			current.entry = start;
			current.stackMem = 0x120000;
			current.stackSize = 0x4000;
			std::memcpy(eeMem->Main + table + tid * sizeof(current), &current, sizeof(current));
		}

		~UserThread()
		{
			std::memcpy(eeMem->Main, kernel.data(), sizeof(kernel));
			std::memcpy(eeMem->Main + table, threads.data(), sizeof(threads));
		}
	};

	TEST_F(EeRetire, UnrelatedSavedFrameDoesNotInvalidateActiveCall)
	{
		for (bool jit : {false, true})
		{
			EeRecTestHarness h;
			UserThread thread(h);
			EEInternalThread other{};
			other.status = static_cast<int>(ThreadStatus::THS_READY);
			other.entry = start + 0x100;
			other.stackMem = 0x160000;
			other.stackSize = 0x1000;
			other.regCtx = 0x190000; // Outside its declared stack.
			std::memcpy(eeMem->Main + UserThread::table + 2 * sizeof(other), &other, sizeof(other));
			const u32 add = ADDIU(reg::v0, reg::v0, 1);
			h.LoadProgramNoTerm({JAL(start + 12), NOP, NOP, LW(reg::v0, 0, reg::a0),
				add, SW(reg::v0, 0, reg::a0), J(park), NOP});
			ASSERT_TRUE(PineRetire::Begin(ranges, true, true, true));
			if (jit)
				h.RunJitNoDiff();
			else
				h.RunInterpOnly();
			PineRetire::End();
			const auto events = PineRetire::Events();
			ASSERT_EQ(events.size(), 3u);
			EXPECT_EQ(events[0].kind, PineRetire::Kind::Call);
			EXPECT_EQ(events[2].prior_word, add);
			for (const auto& e : events.subspan(1))
			{
				EXPECT_EQ(e.kind, PineRetire::Kind::Access);
				EXPECT_EQ(e.thread, 7u);
				EXPECT_EQ(e.caller, start);
				EXPECT_EQ(e.context, 1u);
				EXPECT_EQ(e.reason, nullptr);
			}
		}
	}

	TEST_F(EeRetire, ExceptionHandlerDoesNotInheritScheduledThread)
	{
		for (bool jit : {false, true})
		{
			EeRecTestHarness h;
			UserThread thread(h);
			h.SetCp0(12, 0x12); // EXL with KSU still set to user mode
			h.SetCp0(13, 0x400);
			h.SetCp0(14, start + 0x80);
			h.LoadProgramNoTerm({JAL(start + 12), NOP, NOP, LW(reg::v0, 0, reg::a0),
				ADDIU(reg::v0, reg::v0, 1), SW(reg::v0, 0, reg::a0), J(park), NOP});
			ASSERT_TRUE(PineRetire::Begin(ranges, true, true, true));
			if (jit)
				h.RunJitNoDiff();
			else
				h.RunInterpOnly();
			PineRetire::End();
			const auto events = PineRetire::Events();
			ASSERT_EQ(events.size(), 3u);
			EXPECT_EQ(events[0].kind, PineRetire::Kind::Gap);
			for (const auto& e : events.subspan(1))
			{
				EXPECT_EQ(e.kind, PineRetire::Kind::Access);
				EXPECT_EQ(e.status, 0x12u);
				EXPECT_EQ(e.cause, 0x400u);
				EXPECT_EQ(e.epc, start + 0x80);
				EXPECT_EQ(e.sp, UserThread::sp);
				EXPECT_EQ(e.observed, 7u);
				EXPECT_EQ(e.stack, 0x120000u);
				EXPECT_EQ(e.size, 0x4000u);
				EXPECT_EQ(e.invalid, UINT32_MAX);
				EXPECT_STREQ(e.reason, "exception-handler");
				EXPECT_EQ(e.thread, UINT32_MAX);
				EXPECT_EQ(e.caller, UINT32_MAX);
				EXPECT_EQ(e.context, 0u);
				EXPECT_EQ(e.prior_word, 0u);
			}
		}
	}

	TEST_F(EeRetire, AccessExplainsCurrentFailureDuringOneGap)
	{
		EeRecTestHarness h;
		UserThread thread(h);
		const u32 store = SW(reg::zero, 0, reg::a0);
		h.LoadProgram({store, store, store, store, store});
		ASSERT_TRUE(PineRetire::Begin(ranges, false, false, true));
		cpuRegs.pc = start;
		h.SetGpr64(reg::sp, 0x11fff0);
		intCpu.Step();
		h.SetGpr64(reg::sp, UserThread::sp);
		memWrite32(UserThread::table + 8, 1); // Idle and user thread both running.
		intCpu.Step();
		memWrite32(UserThread::table + 8, 0xff);
		intCpu.Step();
		memWrite32(UserThread::table + 8, 0);
		memWrite32(0x4000, 0);
		intCpu.Step();
		memWrite32(0x4000, ThreadListInstructions[0]);
		intCpu.Step();
		const auto events = PineRetire::Events();
		ASSERT_EQ(events.size(), 6u);
		EXPECT_EQ(events[0].kind, PineRetire::Kind::Gap);
		EXPECT_STREQ(events[1].reason, "outside-stack");
		EXPECT_EQ(events[1].sp, 0x11fff0u);
		EXPECT_EQ(events[1].observed, 7u);
		EXPECT_STREQ(events[2].reason, "multiple-running");
		EXPECT_EQ(events[2].observed, UINT32_MAX);
		EXPECT_STREQ(events[3].reason, "invalid-record");
		EXPECT_EQ(events[3].invalid, 0u);
		EXPECT_EQ(events[3].observed, 7u);
		EXPECT_STREQ(events[4].reason, "changed-table");
		EXPECT_EQ(events[4].observed, UINT32_MAX);
		EXPECT_EQ(events[4].invalid, UINT32_MAX);
		EXPECT_EQ(events[5].reason, nullptr);
		EXPECT_EQ(events[5].thread, 7u);
		EXPECT_EQ(events[5].caller, UINT32_MAX);
		EXPECT_EQ(events[5].invalid, UINT32_MAX);
	}

	TEST_F(EeRetire, OnlyExecutedAdjacentAddiuCanPrecedeStore)
	{
		for (bool jit : {false, true})
		{
			EeRecTestHarness h;
			UserThread thread(h);
			const u32 addiu = ADDIU(reg::a1, reg::a1, 1);
			const u32 store = SW(reg::a1, 0, reg::a0);
			h.LoadProgramNoTerm({addiu, store, BEQ(reg::zero, reg::zero, 2), NOP, addiu, store,
				BEQ(reg::zero, reg::zero, 1), addiu, store, J(park), NOP});
			ASSERT_TRUE(PineRetire::Begin(ranges, false, false, true));
			if (jit)
				h.RunJitNoDiff();
			else
				h.RunInterpOnly();
			PineRetire::End();
			const auto e = PineRetire::Events();
			ASSERT_GE(e.size(), 3u);
			EXPECT_EQ(e[0].prior_word, addiu);
			EXPECT_EQ(e[1].prior_word, 0u);
			EXPECT_EQ(e[2].prior_word, 0u);
		}

		// A debugger can observe distinct threads at consecutive addresses.
		EeRecTestHarness h;
		UserThread thread(h);
		h.LoadProgram({ADDIU(reg::a1, reg::a1, 1), SW(reg::a1, 0, reg::a0)});
		ASSERT_TRUE(PineRetire::Begin(ranges, false, false, true));
		cpuRegs.pc = start;
		intCpu.Step();
		thread.Switch(8);
		intCpu.Step();
		ASSERT_FALSE(PineRetire::Events().empty());
		const auto& store = PineRetire::Events().back();
		EXPECT_EQ(store.kind, PineRetire::Kind::Access);
		EXPECT_EQ(store.thread, 8u);
		EXPECT_EQ(store.prior_word, 0u);
	}

	TEST_F(EeRetire, CallsAndReturnsBracketTheirExecutedSlots)
	{
		for (bool jit : {false, true})
		{
			EeRecTestHarness h;
			UserThread thread(h);
			h.SetGpr64(reg::a1, start + 40);
			const u32 store = SW(reg::a1, 0, reg::a0);
			h.LoadProgramNoTerm({JAL(start + 20), store, store, J(park), NOP,
				JALR(reg::a1, reg::a1), store, JR(reg::ra), store, NOP,
				store, JR(reg::a1), store});
			ASSERT_TRUE(PineRetire::Begin(ranges, false, false, true));
			if (jit)
				h.RunJitNoDiff();
			else
				h.RunInterpOnly();
			PineRetire::End();
			const auto e = PineRetire::Events();
			ASSERT_GE(e.size(), 10u);
			EXPECT_EQ(e[0].parent, 0u);
			EXPECT_EQ(e[1].kind, PineRetire::Kind::Call);
			EXPECT_EQ(e[1].thread, 7u);
			EXPECT_EQ(e[1].target, start + 20);
			EXPECT_EQ(e[1].link, start + 8);
			EXPECT_EQ(e[1].sp, UserThread::sp);
			EXPECT_EQ(e[2].parent, 2u);
			EXPECT_EQ(e[2].after, start + 28);
			EXPECT_EQ(e[3].kind, PineRetire::Kind::Call);
			EXPECT_EQ(e[3].pc, start + 20);
			EXPECT_EQ(e[3].word, JALR(reg::a1, reg::a1));
			EXPECT_EQ(e[3].target, start + 40);
			EXPECT_EQ(e[3].link, start + 28);
			EXPECT_EQ(e[3].parent, 2u);
			EXPECT_EQ(e[4].parent, 4u);
			EXPECT_EQ(e[4].caller, start + 20);
			EXPECT_EQ(e[4].context, e[1].context);
			EXPECT_TRUE(e[5].slot);
			EXPECT_EQ(e[5].parent, 4u);
			EXPECT_EQ(e[6].kind, PineRetire::Kind::Return);
			EXPECT_EQ(e[6].parent, 4u);
			EXPECT_EQ(e[6].target, e[3].link);
			EXPECT_EQ(e[7].parent, 2u);
			EXPECT_EQ(e[8].kind, PineRetire::Kind::Return);
			EXPECT_EQ(e[8].parent, 2u);
			EXPECT_EQ(e[9].parent, 0u);
			EXPECT_EQ(e[9].id, 6u);
			EXPECT_EQ(PineRetire::GetCounts().seen, e.size());
		}
	}

	TEST_F(EeRetire, ThreadChangesAndExceptionsInvalidateCaller)
	{
		for (u32 reason : {0u, 1u, 2u, 3u})
		{
			EeRecTestHarness h;
			UserThread thread(h);
			h.LoadProgram({JAL(start + 12), NOP, NOP, SW(reg::zero, 0, reg::a0)});
			ASSERT_TRUE(PineRetire::Begin(ranges, false, false, true));
			cpuRegs.pc = start;
			intCpu.Step();
			if (reason == 0)
				thread.Switch(8);
			else if (reason == 1)
			{
				cpuException(0x400, 0);
				cpuRegs.pc = start + 12;
				h.SetCp0(12, 0x10);
			}
			else if (reason == 2)
				memWrite32(0x4000, 0);
			else
				h.SetCp0(12, 0); // kernel
			intCpu.Step();
			PineRetire::End();
			const auto e = PineRetire::Events();
			ASSERT_EQ(e.size(), 3u);
			EXPECT_EQ(e[0].kind, PineRetire::Kind::Call);
			EXPECT_EQ(e[1].kind, PineRetire::Kind::Gap);
			EXPECT_NE(e[1].reason, nullptr);
			EXPECT_EQ(e[2].kind, PineRetire::Kind::Access);
			EXPECT_EQ(e[2].parent, 0u);
			EXPECT_EQ(e[2].caller, UINT32_MAX);
			EXPECT_EQ(e[2].thread, reason < 2 ? (reason == 0 ? 8u : 7u) : UINT32_MAX);
			EXPECT_NE(e[0].context, e[2].context);
		}
	}

	TEST_F(EeRetire, UnverifiedThreadDoesNotDiscloseCaller)
	{
		EeRecTestHarness h;
		UserThread thread(h);
		memWrite32(0x4000, 0);
		h.LoadProgramNoTerm({JAL(start + 12), NOP, NOP, SW(reg::zero, 0, reg::a0), J(park), NOP});
		ASSERT_TRUE(PineRetire::Begin(ranges, true, false, true));
		h.RunJitNoDiff();
		ASSERT_TRUE(PineRetire::Stopped());
		const auto e = PineRetire::Events();
		ASSERT_EQ(e.size(), 2u);
		EXPECT_EQ(e[0].kind, PineRetire::Kind::Gap);
		EXPECT_EQ(e[1].kind, PineRetire::Kind::Access);
		EXPECT_EQ(e[1].parent, 0u);
		EXPECT_EQ(e[1].thread, UINT32_MAX);
	}

	TEST_F(EeRetire, StackOverflowAndMismatchedReturnsLoseContinuity)
	{
		for (bool overflow : {false, true})
		{
			EeRecTestHarness h;
			UserThread thread(h);
			std::vector<u32> program;
			const u32 calls = overflow ? 33 : 1;
			for (u32 i = 0; i < calls; i++)
				program.insert(program.end(), {JAL(start + 12 * (i + 1)), NOP, NOP});
			if (!overflow)
			{
				h.SetGpr64(reg::a1, start + 20);
				program.insert(program.end(), {JR(reg::a1), NOP});
			}
			program.insert(program.end(), {SW(reg::zero, 0, reg::a0), J(park), NOP});
			h.LoadProgramNoTerm(program);
			ASSERT_TRUE(PineRetire::Begin(ranges, true, false, true));
			h.RunJitNoDiff();
			PineRetire::End();
			ASSERT_TRUE(PineRetire::Stopped());
			const auto e = PineRetire::Events();
			ASSERT_GE(e.size(), 3u);
			EXPECT_EQ(e.front().kind, PineRetire::Kind::Call);
			EXPECT_EQ(e[e.size() - 2].kind, PineRetire::Kind::Gap);
			EXPECT_EQ(e.back().kind, PineRetire::Kind::Access);
			EXPECT_EQ(e.back().parent, 0u);
		}
	}

	TEST_F(EeRetire, GuardRejectsDelaySlotBeforeLink)
	{
		for (bool jit : {false, true})
		{
			EeRecTestHarness h;
			h.LoadProgramNoTerm({JAL(park), ADDIU(reg::v0, reg::zero, 1)});
			PineRetire::GuardFetch(start + 4);
			PineRetire::Reset();
			if (jit)
				h.RunJitNoDiff();
			else
			{
				cpuRegs.pc = start;
				cpuRegs.GPR.n.ra.UD[0] = park;
				intCpu.Step();
			}
			ASSERT_TRUE(PineRetire::GuardTripped());
			EXPECT_EQ(cpuRegs.pc, start);
			EXPECT_EQ(cpuRegs.GPR.n.ra.UL[0], park);
			EXPECT_EQ(cpuRegs.GPR.n.v0.UL[0], 0u);
			PineRetire::GuardFetch(UINT32_MAX);
		}
	}

	TEST_F(EeRetire, GuardRejectsCachedAndUncachedAliases)
	{
		for (u32 segment : {0x80000000u, 0xa0000000u})
		{
			EeRecTestHarness h;
			h.SetGpr64(reg::a0, segment | data);
			h.LoadProgramNoTerm({JR(reg::a0), NOP});
			memWrite32(data, ADDIU(reg::v0, reg::zero, 9));
			memWrite32(data + 4, JR(reg::ra));
			memWrite32(data + 8, NOP);
			PineRetire::GuardFetch(data);
			recCpu.Reset();
			h.RunJitNoDiff();
			ASSERT_TRUE(PineRetire::GuardTripped());
			EXPECT_EQ(h.JitSnapshot().regs.pc, segment | data);
			EXPECT_EQ(h.GetGprJit(reg::v0), 0u);
			PineRetire::GuardFetch(UINT32_MAX);
		}
	}

	TEST_F(EeRetire, GuardRejectsNewMappingOnWarmDispatch)
	{
		EeRecTestHarness h;
		h.LoadProgram({ADDIU(reg::v0, reg::v0, 1)});
		PineRetire::GuardFetch(data);
		h.RunJitNoDiff();
		ASSERT_FALSE(PineRetire::GuardTripped());
		EXPECT_EQ(h.GetGprJit(reg::v0), 1u);
		memWrite32(data, ADDIU(reg::v0, reg::v0, 1));
		memWrite32(data + 4, JR(reg::ra));
		memWrite32(data + 8, NOP);
		vtlb_VMap(start, data, 4096);
		h.RunJitNoDiff(EeRecTestHarness::RunMode::PreserveCache);
		vtlb_VMap(start, start, 4096);
		EXPECT_TRUE(PineRetire::GuardTripped());
		EXPECT_EQ(h.JitSnapshot().regs.pc, start);
		EXPECT_EQ(h.GetGprJit(reg::v0), 1u);
	}

	TEST_F(EeRetire, CodeGuardRechecksAfterWriteBeforeNextInstruction)
	{
		for (bool jit : {false, true})
		{
			EeRecTestHarness h;
			h.SetGpr64(reg::a0, data);
			h.LoadProgram({SW(reg::zero, 0, reg::a0), ADDIU(reg::v0, reg::zero, 99)});
			memWrite32(data, 17);
			PineRetire::GuardCode([] { return memRead32(data) == 17; });
			PineRetire::End();
			if (jit)
				h.RunJitNoDiff();
			else
			{
				cpuRegs.pc = start;
				intCpu.Step();
				ASSERT_FALSE(PineRetire::GuardTripped());
				intCpu.Step();
			}
			ASSERT_TRUE(PineRetire::GuardTripped());
			EXPECT_EQ(memRead32(data), 0u);
			EXPECT_EQ(cpuRegs.pc, start + 4);
			EXPECT_EQ(cpuRegs.GPR.n.v0.UL[0], 0u);
			PineRetire::GuardCode(nullptr);
		}
	}
}
