// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "Catalog/Json.h"
#include "DebugTools/PineMachine.h"
#include "DebugTools/PinePoint.h"
#include "IopMem.h"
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
				CBreakPoints::RemovePinePoint(cpu, data, 0, false);
				CBreakPoints::RemovePinePoint(cpu, data + 4, data + 8, false);
			}
		}
	};

	TEST_F(PinePointTest, ProfileStagesPoliciesAndLeavesEachPointRemovable)
	{
		for (const auto cpu : DEBUG_CPUS)
		{
			PinePoint::Definition rows[2]{};
			rows[0].start = data;
			rows[0].maxHits = 2;
			rows[0].condition = "1 + 1";
			rows[0].options = {true, true, true, "step", "at {pc}"};
			rows[1].start = data + 4;
			rows[1].end = data + 8;
			rows[1].access = MEMCHECK_WRITE;
			rows[1].options.enabled = false;
			ASSERT_TRUE(CBreakPoints::ArmPinePoints(cpu, rows));
			const auto points = CBreakPoints::GetBreakpoints(cpu, true);
			const auto checks = CBreakPoints::GetMemChecks(cpu);
			ASSERT_EQ(points.size(), 1u);
			ASSERT_EQ(checks.size(), 1u);
			EXPECT_TRUE(points[0].pine && points[0].hasCond && points[0].continueOnHit);
			EXPECT_EQ(points[0].maxHits, 2u);
			EXPECT_EQ(points[0].logFormat, "at {pc}");
			EXPECT_TRUE(checks[0].pine);
			EXPECT_EQ(checks[0].result, MEMCHECK_IGNORE);
			CBreakPoints::RemovePinePoint(cpu, data, 0, false);
			EXPECT_TRUE(CBreakPoints::GetBreakpoints(cpu, true).empty());
			EXPECT_EQ(CBreakPoints::GetMemChecks(cpu).size(), 1u);
			CBreakPoints::RemovePinePoint(cpu, data + 4, data + 8, false);
		}
	}

	TEST_F(PinePointTest, ProfileRejectsLateErrorsOverlapAndOccupiedOtherProcessor)
	{
		PinePoint::Definition rows[2]{};
		rows[0].start = data;
		rows[0].end = data + 4;
		rows[0].access = MEMCHECK_READWRITE;
		rows[1].start = pc;
		rows[1].condition = "1 / 0";
		EXPECT_FALSE(CBreakPoints::ArmPinePoints(BREAKPOINT_EE, rows));
		rows[1].condition = {};
		rows[1].options.log = true;
		rows[1].options.format = "{";
		EXPECT_FALSE(CBreakPoints::ArmPinePoints(BREAKPOINT_EE, rows));
		rows[1].options = {};
		rows[1].start = data;
		EXPECT_FALSE(CBreakPoints::ArmPinePoints(BREAKPOINT_EE, rows));
		rows[1].start = pc;
		EXPECT_TRUE(CBreakPoints::GetBreakpoints(BREAKPOINT_EE, true).empty());
		EXPECT_TRUE(CBreakPoints::GetMemChecks(BREAKPOINT_EE).empty());

		ASSERT_TRUE(CBreakPoints::AddPinePoint(BREAKPOINT_IOP, data, data + 4, MEMCHECK_READ, false));
		EXPECT_FALSE(CBreakPoints::ArmPinePoints(BREAKPOINT_EE, rows));
		EXPECT_EQ(CBreakPoints::GetMemChecks(BREAKPOINT_IOP).size(), 1u);
		CBreakPoints::RemovePinePoint(BREAKPOINT_IOP, data, data + 4, false);
		ASSERT_TRUE(CBreakPoints::ArmPinePoints(BREAKPOINT_EE, rows));
	}

	TEST_F(PinePointTest, ProfileSchemaOnlyAllowsGuardedAdditions)
	{
		const std::string hash(64, 'a');
		const auto execute = R"({"addr":"00004000","sha256":")" + hash + R"(","enabled":true})";
		const auto watch = R"({"range":["ee.ram","00004004",4],"access":"write","change":true,"sha256":")" + hash + R"("})";
		const auto valid = [&](const std::string& rows) {
			const auto body = R"({"op":"armProfile","at":"1.2","cpu":"ee","serial":"GAME","crc":"12345678","guard":")" +
				hash + R"(","elfSha256":")" + hash + R"(","points":[)" + rows + "]}";
			rapidjson::Document request;
			return Catalog::ParseJson(body, &request) && PineDebug::ValidRequest(request);
		};
		EXPECT_TRUE(valid(execute + "," + watch));
		EXPECT_FALSE(valid(""));
		EXPECT_FALSE(valid(R"({"addr":"00004000"})"));
		for (const auto* extra : {R"("temporary":true,"continue":true)", R"("action":"remove")", R"("n":1)",
				 R"("enabled":0)", R"("cpu":"iop")", R"("condition":"a\nb")", R"("format":"{pc}")"})
			EXPECT_FALSE(valid(R"({"addr":"00004000","sha256":")" + hash + "\"," + extra + "}")) << extra;
		EXPECT_FALSE(valid(R"({"range":["iop.ram","00004004",4],"access":"read","sha256":")" + hash + R"("})"));
		EXPECT_FALSE(valid(R"({"range":["ee.ram","00004004",4],"access":"both","change":true,"sha256":")" + hash + R"("})"));
		std::string many = execute;
		for (u32 i = 0; i < 16; i++)
			many += "," + execute;
		EXPECT_FALSE(valid(many));
	}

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
		const auto* old_map = psxMemRLUT;
		const uptr pages[128] = {reinterpret_cast<uptr>(iopMem->Main)};
		psxMemRLUT = pages;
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
		psxMemRLUT = old_map;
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
