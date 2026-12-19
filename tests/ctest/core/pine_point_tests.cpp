// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "DebugTools/PinePoint.h"
#include "MemoryTypes.h"
#include "R3000A.h"

#include <cstring>

#include <gtest/gtest.h>

namespace
{
	class PinePointTest : public ::testing::Test
	{
	protected:
		static constexpr u32 pc = 0x401000;
		static constexpr u32 data = 0x4040;

		void TearDown() override
		{
			PinePoint::Reset();
			for (const auto cpu : DEBUG_CPUS)
			{
				CBreakPoints::RemovePinePoint(cpu, pc, 0, false);
				CBreakPoints::RemovePinePoint(cpu, pc + 4, 0, false);
				CBreakPoints::RemovePinePoint(cpu, data, data + 4, false);
				CBreakPoints::RemovePinePoint(cpu, data + 2, data + 6, false);
			}
		}
	};

	TEST_F(PinePointTest, ListingTemporaryPointsDoesNotMixProcessors)
	{
		for (const auto cpu : DEBUG_CPUS)
			ASSERT_TRUE(CBreakPoints::AddPinePoint(cpu, pc, 0, MEMCHECK_INVALID, false));
		for (const auto cpu : DEBUG_CPUS)
		{
			const auto points = CBreakPoints::GetBreakpoints(cpu, true);
			ASSERT_EQ(points.size(), 1u);
			EXPECT_EQ(points.front().cpu, cpu);
		}
	}

	TEST_F(PinePointTest, ExhaustedPointsCannotAcceptStaleHits)
	{
		for (const auto cpu : DEBUG_CPUS)
		{
			ASSERT_TRUE(CBreakPoints::AddPinePoint(cpu, pc, 0, MEMCHECK_INVALID, false, {}, 1));
			ASSERT_TRUE(CBreakPoints::AddPinePoint(cpu, data, data + 4, MEMCHECK_READ, false, {}, 1));
			EXPECT_TRUE(CBreakPoints::HandleBreakpointHit(cpu, pc));
			EXPECT_TRUE(CBreakPoints::HandleMemCheckHit(cpu, data, data + 4));
			CBreakPoints::DisableExpiredPinePoints();
			EXPECT_FALSE(CBreakPoints::HandleBreakpointHit(cpu, pc));
			EXPECT_FALSE(CBreakPoints::HandleMemCheckHit(cpu, data, data + 4));
			EXPECT_EQ(CBreakPoints::GetBreakpoints(cpu, false).front().totalHits, 1u);
			EXPECT_EQ(CBreakPoints::GetMemChecks(cpu).front().totalHits, 1u);
		}
	}

	TEST_F(PinePointTest, InvalidTargetOrConditionDoesNotChangeExistingPoints)
	{
		for (const auto cpu : DEBUG_CPUS)
		{
			ASSERT_TRUE(CBreakPoints::AddPinePoint(cpu, data, data + 4, MEMCHECK_WRITE, false));
			EXPECT_FALSE(CBreakPoints::AddPinePoint(cpu, data + 2, data + 6, MEMCHECK_WRITE, false));
			EXPECT_FALSE(CBreakPoints::AddPinePoint(cpu, pc, 0, MEMCHECK_INVALID, false, "1 / 0"));
			EXPECT_EQ(CBreakPoints::GetMemChecks(cpu).size(), 1u);
		}
	}

	TEST_F(PinePointTest, ExecutionPolicyRearmsAndRetargetsAtomically)
	{
		for (const auto cpu : DEBUG_CPUS)
		{
			PinePoint::Reset();
			const PinePoint::Target old{pc, 0, false};
			PinePoint::Options options{true, true, true, "probe", "{{x}} {pc} {1 + 2 * 3}"};
			ASSERT_TRUE(CBreakPoints::AddPinePoint(cpu, pc, 0, MEMCHECK_INVALID, false, {}, 2, options));
			for (int i = 0; i < 3; i++)
				EXPECT_FALSE(CBreakPoints::HandleBreakpointHit(cpu, pc));
			const auto points = CBreakPoints::GetBreakpoints(cpu, false);
			ASSERT_EQ(points.size(), 1u);
			EXPECT_FALSE(points.front().enabled);
			EXPECT_EQ(points.front().description, "probe");
			EXPECT_EQ(points.front().totalHits, 2u);
			EXPECT_EQ(points.front().hitsSinceEnabled, 2u);
			ASSERT_EQ(PinePoint::Rows().size(), 2u);
			const auto& row = PinePoint::Rows().back();
			EXPECT_EQ(row.cpu, cpu);
			EXPECT_EQ(row.pc, pc);
			EXPECT_EQ(row.total, 2u);
			ASSERT_EQ(row.values.size(), 2u);
			EXPECT_EQ(row.values[0], pc);
			EXPECT_EQ(row.values[1], 7u);
			ASSERT_TRUE(CBreakPoints::AddPinePoint(cpu, pc, 0, MEMCHECK_INVALID, false, {}, 2, options, &old));
			EXPECT_FALSE(CBreakPoints::HandleBreakpointHit(cpu, pc));
			const auto rearmed = CBreakPoints::GetBreakpoints(cpu, false);
			EXPECT_EQ(rearmed.front().totalHits, 3u);
			EXPECT_EQ(rearmed.front().hitsSinceEnabled, 1u);
			options.format = "{pc";
			EXPECT_FALSE(CBreakPoints::AddPinePoint(cpu, pc + 4, 0, MEMCHECK_INVALID, false, {}, 2, options, &old));
			EXPECT_TRUE(CBreakPoints::IsPineBreakpoint(cpu, pc));
			EXPECT_FALSE(CBreakPoints::IsPineBreakpoint(cpu, pc + 4));
			options.format = {};
			ASSERT_TRUE(CBreakPoints::AddPinePoint(cpu, pc + 4, 0, MEMCHECK_INVALID, false, {}, 2, options, &old));
			EXPECT_FALSE(CBreakPoints::IsPineBreakpoint(cpu, pc));
			EXPECT_EQ(CBreakPoints::GetBreakpoints(cpu, false).front().totalHits, 0u);
		}
	}

	TEST_F(PinePointTest, DisabledWatchesRetainMetadataAndClipAtTheLimit)
	{
		for (const auto cpu : DEBUG_CPUS)
		{
			PinePoint::Reset();
			const PinePoint::Target old{data, data + 4, false};
			PinePoint::Options options{false, true, true, "watch", "{pc}"};
			ASSERT_TRUE(CBreakPoints::AddPinePoint(cpu, data, data + 4, MEMCHECK_WRITE, false, {}, 2, options));
			auto hit = [cpu] {
				return CBreakPoints::HandleMemCheckHit(cpu, data, data + 4, pc + 4, data + 2, 2, MEMCHECK_WRITE);
			};
			EXPECT_FALSE(hit());
			EXPECT_TRUE(PinePoint::Rows().empty());
			EXPECT_EQ(CBreakPoints::GetMemChecks(cpu).front().description, "watch");
			options.enabled = true;
			ASSERT_TRUE(CBreakPoints::AddPinePoint(cpu, data, data + 4, MEMCHECK_WRITE, false, {}, 2, options, &old));
			for (int i = 0; i < 3; i++)
				EXPECT_FALSE(hit());
			EXPECT_EQ(CBreakPoints::GetMemChecks(cpu).front().result, MEMCHECK_IGNORE);
			ASSERT_EQ(PinePoint::Rows().size(), 2u);
			const auto& row = PinePoint::Rows().back();
			EXPECT_EQ(row.access, MEMCHECK_WRITE);
			EXPECT_EQ(row.address, data + 2);
			EXPECT_EQ(row.size, 2u);
			ASSERT_EQ(row.values.size(), 1u);
			EXPECT_EQ(row.values[0], pc + 4);
			options.resume = false;
			ASSERT_TRUE(CBreakPoints::AddPinePoint(cpu, data, data + 4, MEMCHECK_WRITE, false, {}, 2, options, &old));
			EXPECT_TRUE(hit());
			EXPECT_EQ(CBreakPoints::GetMemChecks(cpu).front().totalHits, 3u);
			EXPECT_EQ(CBreakPoints::GetMemChecks(cpu).front().hitsSinceEnabled, 1u);
			EXPECT_FALSE(CBreakPoints::AddPinePoint(cpu, data + 2, data + 6, MEMCHECK_WRITE, false, "1/0", 2, options, &old));
			EXPECT_EQ(CBreakPoints::GetMemChecks(cpu).front().start, data);
			ASSERT_TRUE(CBreakPoints::AddPinePoint(cpu, data + 2, data + 6, MEMCHECK_WRITE, false, {}, 2, options, &old));
			EXPECT_EQ(CBreakPoints::GetMemChecks(cpu).front().totalHits, 0u);
		}
	}

	TEST_F(PinePointTest, PredicateFaultStopsWithoutCountingOrLoggingEnabled)
	{
		auto& cpu = DebugInterface::get(BREAKPOINT_IOP);
		const u32 saved = psxRegs.GPR.r[2];
		psxRegs.GPR.r[2] = 1;
		const PinePoint::Options options{true, false, true, {}, {}};
		const bool added = CBreakPoints::AddPinePoint(BREAKPOINT_IOP, pc, 0, MEMCHECK_INVALID, false,
			"4 / r2 == 2", 0, options);
		EXPECT_FALSE(CBreakPoints::HandleBreakpointHit(BREAKPOINT_IOP, pc));
		psxRegs.GPR.r[2] = 2;
		EXPECT_FALSE(CBreakPoints::HandleBreakpointHit(BREAKPOINT_IOP, pc));
		psxRegs.GPR.r[2] = 0;
		EXPECT_TRUE(CBreakPoints::HandleBreakpointHit(BREAKPOINT_IOP, pc));
		psxRegs.GPR.r[2] = saved;
		ASSERT_TRUE(added);
		EXPECT_TRUE(PinePoint::PredicateFault());
		ASSERT_EQ(PinePoint::Rows().size(), 1u);
		EXPECT_TRUE(PinePoint::Rows()[0].predicateFault);
		EXPECT_EQ(PinePoint::Rows()[0].total, 1u);
		for (const char* bad : {"{", "}", "{}", "{[0x1f801000]}", "{1 / 0}", "{guest_symbol}",
				 "{1}{2}{3}{4}{5}{6}{7}{8}{9}"})
			EXPECT_FALSE(PinePoint::ValidFormat(cpu, bad)) << bad;
	}

	TEST_F(PinePointTest, MappedLogOperandsAreCapturedAtHitAndHardwareReadsFault)
	{
		auto* const saved = iopMem;
		const u32 saved_sp = psxRegs.GPR.r[29];
		iopMem = new IopVM_MemoryAllocMess;
		psxRegs.GPR.r[29] = data;
		const u32 word = 0x12345678;
		std::memcpy(iopMem->Main + data, &word, sizeof(word));
		const PinePoint::Options options{true, true, true, {}, "{{x}} {pc} {ra} {[sp,4]}"};
		const bool added = CBreakPoints::AddPinePoint(BREAKPOINT_IOP, pc, 0, MEMCHECK_INVALID, false,
			"pc == 401000", 0, options);
		EXPECT_FALSE(CBreakPoints::HandleBreakpointHit(BREAKPOINT_IOP, pc));
		psxRegs.GPR.r[29] = 0x1f801000;
		EXPECT_TRUE(CBreakPoints::HandleBreakpointHit(BREAKPOINT_IOP, pc));
		psxRegs.GPR.r[29] = saved_sp;
		delete iopMem;
		iopMem = saved;
		ASSERT_TRUE(added);
		ASSERT_EQ(PinePoint::Rows().size(), 2u);
		ASSERT_EQ(PinePoint::Rows()[0].values.size(), 3u);
		EXPECT_EQ(PinePoint::Rows()[0].values[2], word);
		EXPECT_TRUE(PinePoint::Rows()[1].predicateFault);
		ASSERT_EQ(PinePoint::Rows()[1].values.size(), 3u);
		EXPECT_FALSE(PinePoint::Rows()[1].values[2]);
	}

	TEST_F(PinePointTest, UnlimitedLoggingRetainsABoundedPrefix)
	{
		const PinePoint::Options options{true, true, true, {}, {}};
		ASSERT_TRUE(CBreakPoints::AddPinePoint(BREAKPOINT_EE, pc, 0, MEMCHECK_INVALID, false, {}, 0, options));
		for (int i = 0; i < 70; i++)
			EXPECT_FALSE(CBreakPoints::HandleBreakpointHit(BREAKPOINT_EE, pc));
		ASSERT_EQ(PinePoint::Rows().size(), 64u);
		EXPECT_EQ(PinePoint::Rows().front().seq, 1u);
		EXPECT_EQ(PinePoint::Rows().back().seq, 64u);
		EXPECT_EQ(PinePoint::Dropped(), 6u);
		EXPECT_EQ(CBreakPoints::GetBreakpoints(BREAKPOINT_EE, false).front().totalHits, 70u);
		PinePoint::Reset();
		EXPECT_TRUE(PinePoint::Rows().empty());
		EXPECT_EQ(PinePoint::Dropped(), 0u);
	}
} // namespace
