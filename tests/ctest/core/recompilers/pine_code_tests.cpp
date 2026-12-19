// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "harness/EeRecTestHarness.h"
#include "DebugTools/PineCode.h"
#include "Memory.h"
#include "vtlb.h"
#include "R5900.h"

#include <array>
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
