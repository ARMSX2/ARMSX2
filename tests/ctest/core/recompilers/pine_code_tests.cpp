// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "harness/EeRecTestHarness.h"
#include "DebugTools/PineCode.h"
#include "DebugTools/PineEntry.h"
#include "DebugTools/PineTrace.h"
#include "IopThread/IopThreadMode.h"
#include "VMManager.h"
#include "Memory.h"
#include "vtlb.h"
#include "R5900.h"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <gtest/gtest.h>

using namespace recompiler_tests;
using namespace mips;

namespace
{
	constexpr u32 start = RecompilerTestEnvironment::kProgramPc;
	constexpr u32 park = RecompilerTestEnvironment::kParkingPc;
	constexpr u32 target = start + 0x10000;

	class EeCode : public ::testing::Test
	{
	protected:
		void TearDown() override
		{
			PineCode::Reset();
			Cpu = &intCpu;
			recCpu.Reset();
		}
	};

#if defined(PCSX2_DEVBUILD) && GTEST_HAS_DEATH_TEST
	void TraceIssuePaths()
	{
		VMManager::Internal::SetStateForTests(VMState::Paused);
		PineDebug::Entry::ConfigureRunner(false);
		EmuConfig.HostFs = EmuConfig.DEV9.EthEnable = EmuConfig.DEV9.HddEnable = false;
		EmuConfig.AutosaveOnShutdown = false;
		EmuConfig.AutosaveIntervalMinutes = 0;
		for (auto& card : EmuConfig.Mcd)
			card.Enabled = false;
		IopThread::s_mode = IopThreadMode::Off;
		constexpr std::string_view names[]{"ee.r5900", "ee.cop1"};
		for (const bool jit : {false, true})
		{
			SCOPED_TRACE(jit);
			EeRecTestHarness h;
			h.LoadProgramNoTerm({ADDIU(reg::a0, reg::zero, 1), ee::BEQL(reg::a0, reg::zero, 1),
				ee::MTC1(reg::zero, 1), ee::MTC1(reg::a0, 2), JR(reg::ra), ADDIU(reg::v0, reg::a0, 2)});
			ASSERT_TRUE(PineTrace::Begin(names));
			if (jit)
				h.RunJitNoDiff();
			else
				h.RunInterpOnly();
			PineTrace::End();
			const auto events = PineTrace::Events();
			const u32 offsets[] = {0, 4, 12, 16, 20};
			ASSERT_GE(events.size(), std::size(offsets));
			for (size_t i = 0; i < std::size(offsets); ++i)
			{
				EXPECT_EQ(events[i].pc, start + offsets[i]);
				EXPECT_STREQ(PineTrace::Channels()[events[i].channel].name, i == 2 ? "ee.cop1" : "ee.r5900");
			}
			// Linked blocks may run the harness's parking loop until the next event check.
			ASSERT_EQ((events.size() - std::size(offsets)) % 2, 0u);
			char jump[48];
			std::snprintf(jump, sizeof(jump), "instruction %08x J", J(park));
			for (size_t i = std::size(offsets); i < events.size(); ++i)
			{
				const bool slot = (i - std::size(offsets)) % 2;
				ASSERT_EQ(events[i].pc, slot ? park + 4 : park);
				ASSERT_STREQ(events[i].text, slot ? "instruction 00000000 SLL" : jump);
				ASSERT_STREQ(PineTrace::Channels()[events[i].channel].name, "ee.r5900");
			}
			EXPECT_EQ(h.GetGprJit(reg::v0), 3u);
			PineTrace::Reset();
		}
	}

	TEST_F(EeCode, InstructionTraceSkipsAnnulledSlotAndIncludesReturnSlot)
	{
		GTEST_FLAG_SET(death_test_style, "threadsafe");
		EXPECT_EXIT(
			{
				TraceIssuePaths();
				const auto* result = ::testing::UnitTest::GetInstance()->current_test_info()->result();
				for (int i = 0; i < result->total_part_count(); ++i)
				{
					const auto& part = result->GetTestPartResult(i);
					if (part.failed())
						std::fprintf(stderr, "line %d %s\n", part.line_number(), part.message());
				}
				std::_Exit(::testing::Test::HasFailure() ? 1 : 0);
			},
			::testing::ExitedWithCode(0), "");
	}
#endif

	TEST_F(EeCode, WarmDirectPredecessorSurvivesEditAndUndoThroughAlias)
	{
		EeRecTestHarness h;
		const u32 caller = ADDIU(reg::a2, reg::a2, 1);
		h.LoadProgramNoTerm({caller, J(target), NOP});
		memWrite32(target + 4, JR(reg::ra));
		memWrite32(target + 8, NOP);
		recCpu.Clear(target, 3);

		u32 predecessor = 0, previous = 0;
		for (u32 pass = 0; pass < 4; ++pass)
		{
			const u32 value = pass == 2 ? 13 : 7;
			const u32 word = ADDIU(reg::v0, reg::zero, value);
			if (pass != 1)
			{
				// Pass one reuses both sites. Subsequent edits target only
				// the callee page, through a second virtual mapping.
				Cpu = &recCpu;
				memWrite32(target | 0x80000000u, word);
				recCpu.Clear(target, 1);
				Cpu = &intCpu;
			}
			h.SetGpr64(reg::v0, 0);
			const PineCode::Word plan[] = {{start, caller}, {target, word}};
			ASSERT_TRUE(PineCode::Begin(plan));
			h.RunJitNoDiff(pass ? EeRecTestHarness::RunMode::PreserveCache : EeRecTestHarness::RunMode::FreshCache);
			ASSERT_FALSE(PineCode::Gap()) << PineCode::Reason();
			const auto events = PineCode::Events();
			ASSERT_EQ(events.size(), 2u);
			EXPECT_EQ(h.GetGprJit(reg::v0), value);
			EXPECT_EQ(h.GetGprJit(reg::a2), pass + 1);
			for (const auto& e : events)
			{
				EXPECT_TRUE(e.compiled);
				EXPECT_FALSE(e.slot);
				EXPECT_TRUE(e.dispatched);
				EXPECT_TRUE(e.completed);
				EXPECT_EQ(e.visits, 1u);
				EXPECT_EQ(e.successor, e.pc + 4);
				EXPECT_EQ(e.word, e.expected);
				EXPECT_NE(e.translation, 0u);
			}
			EXPECT_EQ(events[0].pc, start);
			EXPECT_EQ(events[1].pc, target);
			EXPECT_EQ(events[1].word, word);
			if (!pass)
				predecessor = events[0].translation;
			EXPECT_EQ(events[0].translation, predecessor);
			if (pass == 1)
				EXPECT_EQ(events[1].translation, previous);
			else
				EXPECT_NE(events[1].translation, previous);
			previous = events[1].translation;
			PineCode::Reset();
		}
	}

	TEST_F(EeCode, ValidatesBothOriginalsAndExactlyOneReturnPair)
	{
		EeRecTestHarness h;
		h.LoadProgram({NOP});
		memWrite32(target - 4, NOP);
		const auto bytes = [](const auto& array) {
			return std::span<const u8>(reinterpret_cast<const u8*>(array.data()), sizeof(array));
		};
		const std::array<u32, 2> original = {ADDU(2, 4, 5), ee::DSLL(3, 2, 1)};
		const std::array<u32, 2> stub = {JR(reg::ra), NOP};
		const std::array<u32, 2> zero{};
		EXPECT_TRUE(PineCode::ValidateEdit(target, bytes(original), bytes(stub)));
		EXPECT_TRUE(PineCode::ValidateEdit(target, bytes(original), bytes(zero)));
		EXPECT_TRUE(PineCode::ValidateEdit(target, bytes(zero), bytes(original)));
		EXPECT_FALSE(PineCode::ValidateEdit(target + 1, bytes(original), bytes(stub)));
		EXPECT_FALSE(PineCode::ValidateEdit(target, bytes(original).first(4), bytes(stub).first(4)));
		EXPECT_FALSE(PineCode::ValidateEdit(target, bytes(original), bytes(stub).first(4)));
		EXPECT_FALSE(PineCode::ValidateEdit(UINT32_MAX - 3, bytes(original), bytes(stub)));
		for (u32 bad : {J(target), JR(3), SYSCALL_(), ADD(2, 4, 5), ADDI(2, 4, 5), MTHI(4),
				SW(2, 4, 0), LW(2, 4, 0), LUI(2, 1) | (1u << 21), ADDU(2, 4, 5) | 64u})
		{
			const std::array<u32, 2> unsafe = {NOP, bad};
			EXPECT_FALSE(PineCode::ValidateEdit(target, bytes(unsafe), bytes(stub)));
			EXPECT_FALSE(PineCode::ValidateEdit(target, bytes(unsafe), bytes(zero)));
			EXPECT_FALSE(PineCode::ValidateEdit(target, bytes(original), bytes(unsafe)));
		}
		const std::array<u32, 2> effect = {JR(reg::ra), ADDIU(reg::v0, reg::zero, 1)};
		EXPECT_FALSE(PineCode::ValidateEdit(target, bytes(original), bytes(effect)));
		for (u32 preceding : {J(park), BEQ(2, 3, 2), JR(reg::ra), 0x42000039u})
		{
			memWrite32(target - 4, preceding);
			EXPECT_FALSE(PineCode::ValidateEdit(target, bytes(original), bytes(stub)));
		}
		memWrite32(target - 4, NOP);
	}

	TEST_F(EeCode, TwoWarmCallersThroughNopsStubAndUndo)
	{
		for (bool jit : {false, true})
		{
			SCOPED_TRACE(jit);
			EeRecTestHarness h;
			constexpr u32 caller = ADDIU(reg::a2, reg::zero, 1);
			h.LoadProgramNoTerm({caller, JAL(target), NOP, JAL(target), NOP, J(park), NOP});
			memWrite32(target - 4, NOP);
			memWrite32(target + 8, ADDIU(reg::a1, reg::a1, 1));
			memWrite32(target + 12, JR(reg::ra));
			memWrite32(target + 16, NOP);
			recCpu.Clear(target, 5);
			u32 predecessor = 0, previous = 0;
			for (u32 pass = 0; pass < 6; pass++)
			{
				SCOPED_TRACE(pass);
				const bool stub = pass == 3 || pass == 4;
				const bool original = !stub && pass != 1;
				const u32 first = stub ? JR(reg::ra) : original ? ADDU(reg::v0, reg::v0, reg::a2) : NOP;
				const u32 second = original ? ee::DADDU(reg::v1, reg::v1, reg::a2) : NOP;
				if (pass != 4)
				{
					Cpu = jit ? &recCpu : &intCpu;
					memWrite32(target | 0x80000000u, first);
					memWrite32((target + 4) | 0x80000000u, second);
					recCpu.Clear(target, 2);
					Cpu = &intCpu;
				}
				h.SetGpr64(reg::v0, 0);
				h.SetGpr64(reg::v1, 0);
				h.SetGpr64(reg::a1, 0);
				const PineCode::Word plan[] = {{start, caller}, {target, first}, {target + 4, second}};
				ASSERT_TRUE(PineCode::Begin(plan));
				if (jit)
					h.RunJitNoDiff(pass ? EeRecTestHarness::RunMode::PreserveCache : EeRecTestHarness::RunMode::FreshCache);
				else
					h.RunInterpOnly();
				ASSERT_FALSE(PineCode::Gap()) << PineCode::Reason();
				const auto events = PineCode::Events();
				ASSERT_EQ(events.size(), 3u);
				EXPECT_EQ(h.GetGprJit(reg::v0), original ? 2u : 0u);
				EXPECT_EQ(h.GetGprJit(reg::v1), original ? 2u : 0u);
				EXPECT_EQ(h.GetGprJit(reg::a1), stub ? 0u : 2u);
				EXPECT_EQ(h.GetGprJit(reg::ra), start + 20);
				for (u32 i = 0; i < 3; i++)
				{
					const auto& e = events[i];
					EXPECT_TRUE(e.dispatched && e.completed);
					EXPECT_EQ(e.visits, i ? 2u : 1u);
					EXPECT_EQ(e.word, plan[i].word);
					EXPECT_EQ(e.pc, plan[i].addr);
					EXPECT_EQ(e.successor, stub && i ? start + 12 : e.pc + 4);
					EXPECT_EQ(e.slot, stub && i == 2);
					EXPECT_EQ(e.returnAddress, stub && i == 1 ? start + 12 : 0u);
					EXPECT_EQ(e.compiled, jit);
					EXPECT_EQ(e.translation != 0, jit);
				}
				if (!pass)
					predecessor = events[0].translation;
				EXPECT_EQ(events[0].translation, predecessor);
				if (jit)
					EXPECT_EQ(events[1].translation == previous, pass == 4);
				previous = events[1].translation;
				PineCode::Reset();
			}
		}
	}

	TEST_F(EeCode, StandaloneSlotEntryStopsBeforeBody)
	{
		for (bool jit : {false, true})
		{
			EeRecTestHarness h;
			h.LoadProgramNoTerm({J(target + 4), NOP});
			memWrite32(target - 4, NOP);
			memWrite32(target, JR(reg::ra));
			memWrite32(target + 4, NOP);
			memWrite32(target + 8, ADDIU(reg::v0, reg::zero, 99));
			memWrite32(target + 12, J(park));
			memWrite32(target + 16, NOP);
			recCpu.Clear(target, 5);
			const PineCode::Word plan[] = {{target, JR(reg::ra)}, {target + 4, NOP}};
			ASSERT_TRUE(PineCode::Begin(plan));
			if (jit)
				h.RunJitNoDiff();
			else
			{
				cpuRegs.pc = start;
				intCpu.Step();
				intCpu.Step();
			}
			EXPECT_STREQ(PineCode::Reason(), "slot-entry");
			EXPECT_FALSE(PineCode::Events()[0].completed);
			EXPECT_FALSE(PineCode::Events()[1].completed);
			EXPECT_EQ(cpuRegs.GPR.n.v0.UL[0], 0u);
			PineCode::Reset();
		}
	}

	TEST_F(EeCode, RejectsIncompletePairAndBadReturnTargets)
	{
		EeRecTestHarness h;
		h.LoadProgram({NOP});
		memWrite32(target - 4, NOP);
		memWrite32(target, JR(reg::ra));
		memWrite32(target + 4, NOP);
		const PineCode::Word pair[] = {{target, JR(reg::ra)}, {target + 4, NOP}};
		const PineCode::Word split[] = {{target, JR(reg::ra)}, {start, NOP}, {target + 4, NOP}};
		const PineCode::Word duplicate[] = {{target, JR(reg::ra)}, {target + 4, NOP}, {target + 4, NOP}};
		EXPECT_FALSE(PineCode::Begin({pair, 1}));
		EXPECT_FALSE(PineCode::Begin(split));
		EXPECT_FALSE(PineCode::Begin(duplicate));
		memWrite32(target - 4, J(park));
		EXPECT_FALSE(PineCode::Begin(pair));
		memWrite32(target - 4, NOP);
		memWrite32(target + 4, ADDIU(2, 2, 1));
		EXPECT_FALSE(PineCode::Begin(pair));
		memWrite32(target + 4, NOP);
		for (u32 ra : {target, target + 4, target | 0x80000000u, park + 1, 0x10000000u})
		{
			ASSERT_TRUE(PineCode::Begin(pair));
			h.SetGpr64(reg::ra, ra);
			EXPECT_FALSE(PineCode::Internal::Issue(target, JR(reg::ra), false, 0));
			EXPECT_STREQ(PineCode::Reason(), "return-address");
			EXPECT_FALSE(PineCode::Events()[0].dispatched);
			PineCode::Reset();
		}
		h.SetGpr64(reg::ra, park);
		ASSERT_TRUE(PineCode::Begin(pair));
		EXPECT_FALSE(PineCode::Internal::Issue(target, JR(reg::ra), true, 0));
		EXPECT_STREQ(PineCode::Reason(), "stub-entry");
		PineCode::Reset();
		ASSERT_TRUE(PineCode::Begin(pair));
		memWrite32(target + 4, ADDIU(2, 2, 1));
		EXPECT_FALSE(PineCode::Internal::Issue(target, JR(reg::ra), false, 0));
		EXPECT_STREQ(PineCode::Reason(), "slot-word");
		EXPECT_FALSE(PineCode::Events()[0].dispatched);
	}

	TEST_F(EeCode, BothDispatchesAndVerifiedSuccessorRequiredForEveryVisit)
	{
		EeRecTestHarness h;
		h.LoadProgram({NOP, JR(reg::ra), NOP});
		const PineCode::Word pair[] = {{start + 4, JR(reg::ra)}, {start + 8, NOP}};
		for (u32 failure = 0; failure < 4; ++failure)
		{
			ASSERT_TRUE(PineCode::Begin(pair));
			EXPECT_FALSE(PineCode::Events()[0].completed);
			for (u32 visit = 0; visit < 2; ++visit)
			{
				h.SetGpr64(reg::ra, park);
				ASSERT_TRUE(PineCode::Internal::Issue(start + 4, JR(reg::ra), false, 0));
				EXPECT_TRUE(PineCode::Gap());
				if (!visit || failure)
				{
					ASSERT_TRUE(PineCode::Internal::Issue(start + 8, NOP, true, 0));
					EXPECT_TRUE(PineCode::Gap());
				}
				if (visit && failure == 1)
					PineCode::Internal::Cancel();
				if (visit && failure == 2)
					h.SetGpr64(reg::ra, target);
				cpuRegs.pc = visit && failure == 3 ? target : park;
				PineCode::Internal::Finish();
				EXPECT_EQ(PineCode::Gap(), visit != 0);
				for (const auto& e : PineCode::Events())
				{
					EXPECT_EQ(e.visits, 1u);
					EXPECT_EQ(e.successor, park);
				}
			}
			EXPECT_STREQ(PineCode::Reason(), failure == 0 ? "incomplete" : failure == 1 ? "exception" : "successor");
			PineCode::Reset();
		}
	}

	TEST_F(EeCode, ActualUpperAliasAndRepeatedVisits)
	{
		for (bool jit : {false, true})
		{
			EeRecTestHarness h;
			constexpr u32 alias = target | 0x80000000u;
			const u32 word = ADDIU(reg::a1, reg::a1, -1);
			h.SetGpr64(reg::a0, alias);
			h.SetGpr64(reg::a1, 3);
			h.LoadProgramNoTerm({JR(reg::a0), NOP});
			memWrite32(target, word);
			memWrite32(target + 4, BNE(reg::a1, reg::zero, -2));
			memWrite32(target + 8, NOP);
			memWrite32(target + 12, JR(reg::ra));
			memWrite32(target + 16, NOP);
			recCpu.Clear(target, 5);
			const PineCode::Word plan[] = {{target, word}};
			ASSERT_TRUE(PineCode::Begin(plan));
			if (jit)
				h.RunJitNoDiff();
			else
				h.RunInterpOnly();
			ASSERT_FALSE(PineCode::Gap()) << PineCode::Reason();
			ASSERT_EQ(PineCode::Events().size(), 1u);
			const auto& e = PineCode::Events().front();
			EXPECT_TRUE(e.completed);
			EXPECT_EQ(e.pc, alias);
			EXPECT_EQ(e.addr, target);
			EXPECT_EQ(e.visits, 3u);
			EXPECT_EQ(e.word, word);
			EXPECT_EQ(e.successor, alias + 4);
			EXPECT_EQ(e.compiled, jit);
			EXPECT_EQ(e.translation != 0, jit);
			EXPECT_EQ(h.GetGprJit(reg::a1), 0u);
			PineCode::Reset();
		}
	}

	TEST_F(EeCode, TakenFallthroughAndAnnulledSlots)
	{
		for (bool jit : {false, true})
		{
			for (u32 path : {0u, 1u, 2u})
			{
				EeRecTestHarness h;
				const u32 slot = ADDIU(reg::v0, reg::zero, 9);
				const u32 branch = path == 2 ? ee::BNEL(reg::a0, reg::zero, 2) : BNE(reg::a0, reg::zero, 2);
				h.SetGpr64(reg::a0, path == 1);
				h.LoadProgramNoTerm({branch, slot, NOP, J(park), NOP});
				const PineCode::Word plan[] = {{start + 4, slot}, {start + 16, NOP}};
				ASSERT_TRUE(PineCode::Begin(plan));
				if (jit)
					h.RunJitNoDiff();
				else
					h.RunInterpOnly();
				ASSERT_FALSE(PineCode::Gap()) << PineCode::Reason();
				const auto events = PineCode::Events();
				ASSERT_EQ(events.size(), 2u);
				EXPECT_EQ(events[0].dispatched, path != 2);
				EXPECT_EQ(events[0].completed, path != 2);
				EXPECT_EQ(events[0].visits, path != 2 ? 1u : 0u);
				EXPECT_EQ(h.GetGprJit(reg::v0), path != 2 ? 9u : 0u);
				if (path != 2)
				{
					EXPECT_TRUE(events[0].slot);
					EXPECT_EQ(events[0].successor, start + (path == 1 ? 12 : 8));
				}
				EXPECT_TRUE(events[1].completed);
				EXPECT_TRUE(events[1].slot);
				EXPECT_EQ(events[1].successor, park);
				PineCode::Reset();
			}
		}
	}

	TEST_F(EeCode, StaleCompiledLiteralFailsEvenWhenRamMatchesTheEdit)
	{
		EeRecTestHarness h;
		mmap_ResetBlockTracking();
		recCpu.Reset();
		const u32 original = ADDIU(reg::v0, reg::zero, 3);
		const u32 changed = ADDIU(reg::v0, reg::zero, 5);
		const PineCode::Word before[] = {{start, original}};
		const PineCode::Word after[] = {{start, changed}};
		h.LoadProgram({original});
		ASSERT_TRUE(PineCode::Begin(before));
		h.RunJitNoDiff();
		ASSERT_EQ(h.GetGprJit(reg::v0), 3u);
		const u32 site = PineCode::Events().front().translation;
		ASSERT_NE(site, 0u);
		PineCode::Reset();

		// Deliberately omit recCpu.Clear. The harness leaves the interpreter
		// as the owner, so this write cannot clear the old recompiled block.
		ASSERT_EQ(Cpu, &intCpu);
		memWrite32(start, changed);
		ASSERT_TRUE(PineCode::Begin(after));
		h.SetGpr64(reg::v0, 0);
		h.RunJitNoDiff(EeRecTestHarness::RunMode::PreserveCache);
		const auto& e = PineCode::Events().front();
		EXPECT_EQ(e.translation, site);
		EXPECT_EQ(e.word, original);
		EXPECT_EQ(e.expected, changed);
		EXPECT_FALSE(e.completed);
		EXPECT_STREQ(PineCode::Reason(), "word");
		EXPECT_EQ(h.GetGprJit(reg::v0), 0u);
	}

	TEST_F(EeCode, WarmAliasCannotMoveToAnotherApprovedWord)
	{
		EeRecTestHarness h;
		constexpr u32 alias = target | 0x80000000u;
		constexpr u32 other = target + 0x10000;
		const u32 word = ADDIU(reg::v0, reg::zero, 5);
		const PineCode::Word plan[] = {{target, word}, {other, word}};
		for (u32 addr : {target, other})
		{
			memWrite32(addr, word);
			memWrite32(addr + 4, JR(reg::ra));
			memWrite32(addr + 8, NOP);
			recCpu.Clear(addr, 3);
		}
		h.LoadProgramNoTerm({JR(reg::a0), NOP});
		h.SetGpr64(reg::a0, alias);
		ASSERT_TRUE(PineCode::Begin(plan));
		h.RunJitNoDiff();
		ASSERT_TRUE(PineCode::Events()[0].completed);
		ASSERT_FALSE(PineCode::Events()[1].completed);
		h.SetGpr64(reg::v0, 0);
		vtlb_VMap(alias, other, 4096);
		h.RunJitNoDiff(EeRecTestHarness::RunMode::PreserveCache);
		vtlb_VMap(alias, target, 4096);
		EXPECT_STREQ(PineCode::Reason(), "mapping");
		EXPECT_FALSE(PineCode::Events()[1].completed);
		EXPECT_EQ(h.GetGprJit(reg::v0), 0u);
	}

	TEST_F(EeCode, EveryVisitMustReachItsSuccessor)
	{
		EeRecTestHarness h;
		h.LoadProgram({NOP});
		const PineCode::Word plan[] = {{start, NOP}};
		ASSERT_TRUE(PineCode::Begin(plan));
		for (u32 next : {start + 4, target})
		{
			ASSERT_TRUE(PineCode::Internal::Issue(start, NOP, false, 0));
			cpuRegs.pc = next;
			PineCode::Internal::Finish();
		}
		EXPECT_STREQ(PineCode::Reason(), "successor");
		EXPECT_EQ(PineCode::Events().front().visits, 1u);
	}

	TEST_F(EeCode, ChangedWordStopsBeforeItRuns)
	{
		for (bool jit : {false, true})
		{
			EeRecTestHarness h;
			const u32 word = ADDIU(reg::v0, reg::zero, 9);
			h.LoadProgram({word});
			const PineCode::Word plan[] = {{start, word}};
			ASSERT_TRUE(PineCode::Begin(plan));
			memWrite32(start, ADDIU(reg::v0, reg::zero, 17));
			if (jit)
				h.RunJitNoDiff();
			else
			{
				cpuRegs.pc = start;
				intCpu.Step();
			}
			EXPECT_TRUE(PineCode::Gap());
			EXPECT_EQ(cpuRegs.GPR.n.v0.UL[0], 0u);
			ASSERT_EQ(PineCode::Events().size(), 1u);
			EXPECT_FALSE(PineCode::Events().front().completed);
			EXPECT_EQ(PineCode::Events().front().visits, 0u);
			PineCode::Reset();
		}
	}

	TEST_F(EeCode, InterruptedDispatchCannotComplete)
	{
		EeRecTestHarness h;
		h.LoadProgram({NOP});
		const PineCode::Word plan[] = {{start, NOP}};
		ASSERT_TRUE(PineCode::Begin(plan));
		ASSERT_TRUE(PineCode::Internal::Issue(start, NOP, false, 0));
		ASSERT_EQ(PineCode::Events().size(), 1u);
		EXPECT_TRUE(PineCode::Events().front().dispatched);
		EXPECT_FALSE(PineCode::Events().front().completed);
		EXPECT_TRUE(PineCode::Gap());
		cpuException(0x400, 0);
		PineCode::Internal::Finish();
		EXPECT_TRUE(PineCode::Gap());
		EXPECT_STREQ(PineCode::Reason(), "exception");
		EXPECT_FALSE(PineCode::Events().front().completed);
	}

	TEST_F(EeCode, OnlyBoundedUniqueApprovedWordsCanArm)
	{
		EeRecTestHarness h;
		h.LoadProgram({NOP, J(park), NOP});
		const PineCode::Word duplicate[] = {{start, NOP}, {start, NOP}};
		const PineCode::Word unaligned[] = {{start + 1, NOP}};
		const PineCode::Word wrong[] = {{start, ADDIU(reg::v0, reg::zero, 1)}};
		const PineCode::Word control[] = {{start + 4, J(park)}};
		const PineCode::Word valid[] = {{start, NOP}};
		const std::array<PineCode::Word, 65> oversized{};
		EXPECT_FALSE(PineCode::Begin({}));
		EXPECT_FALSE(PineCode::Begin(oversized));
		EXPECT_FALSE(PineCode::Begin(duplicate));
		EXPECT_FALSE(PineCode::Begin(unaligned));
		EXPECT_FALSE(PineCode::Begin(wrong));
		EXPECT_FALSE(PineCode::Begin(control));
		ASSERT_TRUE(PineCode::Begin(valid));
		EXPECT_FALSE(PineCode::Begin(valid));
		EXPECT_FALSE(PineCode::Events().front().completed);
	}
} // namespace
