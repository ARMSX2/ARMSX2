// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "harness/EeRecTestHarness.h"
#include "harness/JitTestHarness.h"

#include "Catalog/Json.h"
#include "Config.h"
#include "DebugTools/Breakpoints.h"
#include "DebugTools/PineMachine.h"
#include "DebugTools/SymbolGuardian.h"
#include "EeFpuFormat.h"
#include "IopMem.h"
#include "Memory.h"
#include "R3000A.h"
#include "R5900.h"
#include "VMManager.h"
#include "arm64/iR3000A-arm64.h"
#include "common/StringUtil.h"

#include "fmt/format.h"
#include <gtest/gtest.h>

extern s32 recEeExecuteBlock(s32 cycles, u32 park_pc);
extern u32 recEeBlockGuestSize(u32 pc_query);

namespace
{
	using namespace recompiler_tests;
	using namespace mips;
	constexpr u32 start = RecompilerTestEnvironment::kProgramPc;
	constexpr u32 target = start + 0x10000;
	constexpr u32 park = RecompilerTestEnvironment::kParkingPc;

	struct Engine
	{
		const char* name;
		bool main;
		bool jit;
	};

	std::string Raw(std::initializer_list<u32> words)
	{
		return StringUtil::EncodeHex(reinterpret_cast<const u8*>(words.begin()), static_cast<int>(words.size() * 4));
	}

	class PineDispatch : public ::testing::TestWithParam<Engine>
	{
	protected:
		const bool main = GetParam().main;
		const bool jit = GetParam().jit;
		const char* cpu = main ? "ee" : "iop";
		const VMState old_state = VMManager::GetState();
		const FPControlRegister fpcr = FPControlRegister::GetCurrent();
		R5900cpu* const old_cpu = Cpu;
		const bool old_slot = iopIsDelaySlot;
		EeRecTestHarness ee_harness;
		JitTestHarness iop_harness{!main && jit ? JitTestHarness::Mode::JitOnly : JitTestHarness::Mode::InterpOnly};
		SymbolGuardian& symbols = main ? R5900SymbolGuardian : R3000SymbolGuardian;
		ccc::SymbolSourceHandle source;
		u32 sequence = 0;

		void SetUp() override
		{
			FPControlRegister::SetCurrent(EmuConfig.Cpu.FPUFPCR);
			Cpu = main && jit ? &recCpu : &intCpu;
			eeFprSyncSlotFormat();
			iopIsDelaySlot = false;
			psxRegs.pc = park;
			cpuRegs.pc = park;
			VMManager::Internal::SetStateForTests(VMState::Paused);
			PineDebug::Reset();
			PineDebug::AdoptPausedVM();
		}

		void TearDown() override
		{
			PineDebug::Reset();
			if (source.valid())
			{
				symbols.ReadWrite([&](ccc::SymbolDatabase& db) {
					db.destroy_symbols_from_source(source, true);
					db.symbol_sources.mark_symbol_for_destruction(source, &db);
					db.destroy_marked_symbols();
				});
			}
			VMManager::Internal::SetStateForTests(old_state);
			Cpu = old_cpu;
			iopIsDelaySlot = old_slot;
			FPControlRegister::SetCurrent(fpcr);
		}

		u32& Pc() { return main ? cpuRegs.pc : psxRegs.pc; }
		u32 Reg(u32 index) { return main ? cpuRegs.GPR.r[index].UL[0] : psxRegs.GPR.r[index]; }

		void Load(u32 pc, std::initializer_list<u32> words)
		{
			if (main)
			{
				recCpu.Clear(pc, static_cast<u32>(words.size()));
				for (u32 word : words)
				{
					memWrite32(pc, word);
					pc += 4;
				}
			}
			else
			{
				psxRec.Clear(pc, static_cast<u32>(words.size()));
				iop_harness.LoadProgramAt(pc, words);
			}
		}

		void Warm(u32 pc)
		{
			if (!jit)
				return;
			if (main)
				EXPECT_GT(recEeBlockGuestSize(pc), 0u);
			else
				EXPECT_GT(g_iopCodeCov[pc >> kIopCovShift], 0u);
		}

		void ExecuteGuest()
		{
			// The usual EE harness reseeds PC and RA, which would erase a redirect.
			if (!main)
				iop_harness.RunResume();
			else if (jit)
				recEeExecuteBlock(8192, park);
			else
			{
				for (u32 i = 0; i < 64 && Pc() != park && !CBreakPoints::GetPineTriggered(); ++i)
					intCpu.Step();
			}
		}

		void Dispatch()
		{
			VMManager::Internal::SetStateForTests(VMState::Running);
			PineDebug::OnPauseChanged(false);
			ExecuteGuest();
			VMManager::Internal::SetStateForTests(VMState::Paused);
			PineDebug::OnPauseChanged(true);
			PineDebug::AdoptPausedVM();
			EXPECT_EQ(Pc(), park);
		}

		void Run(u32 pc)
		{
			Pc() = pc;
			Dispatch();
			Warm(pc);
		}

		std::string Send(const std::string& fields, const char* error = nullptr)
		{
			rapidjson::Document state, reply;
			if (!Catalog::ParseJson(PineDebug::Describe(true), &state) || !state.HasMember("at"))
			{
				ADD_FAILURE() << "missing stop";
				return {};
			}
			const auto request = fmt::format(R"({{"at":"{}",{}}})", state["at"].GetString(), fields);
			const auto text = PineDebug::Execute(request, true);
			if (!Catalog::ParseJson(text, &reply) || !reply.HasMember("ok"))
			{
				ADD_FAILURE() << request << " -> " << text;
				return {};
			}
			EXPECT_EQ(reply["ok"].GetBool(), !error) << request << " -> " << text;
			if (error)
				EXPECT_TRUE(reply.HasMember("error") && reply["error"] == error) << text;
			return reply.HasMember("bytes") ? reply["bytes"].GetString() : std::string();
		}

		void Edit(const std::string& fields, const char* error = nullptr)
		{
			Send(fmt::format(R"("n":{},{})", ++sequence, fields), error);
		}

		std::string Span(u32 pc, const std::string& before, const std::string& after)
		{
			return fmt::format(R"([["{}.ram","{:08x}",{}],"{}","{}"])", cpu, pc, before.size() / 2, before, after);
		}

		void Write(u32 pc, const std::string& before, const std::string& after)
		{
			Edit(R"("op":"write","writes":[)" + Span(pc, before, after) + "]");
		}
	};

	INSTANTIATE_TEST_SUITE_P(Pine, PineDispatch, ::testing::Values(
		Engine{"EeInterpreter", true, false}, Engine{"EeArm64", true, true},
		Engine{"IopInterpreter", false, false}, Engine{"IopArm64", false, true}),
		[](const ::testing::TestParamInfo<Engine>& param) { return param.param.name; });

	TEST_P(PineDispatch, CancelTemporaryThenHitPersistentAtSameAddress)
	{
		const auto id = main ? BREAKPOINT_EE : BREAKPOINT_IOP;
		const auto point = fmt::format(R"("op":"breakpoint","cpu":"{}","addr":"{:08x}")", cpu, start + 4);
		const auto add = point + R"(,"action":"add")";
#ifndef PCSX2_DEVBUILD
		if (!jit)
		{
			Edit(add, "unsupported");
			return;
		}
#endif
		Load(start, {ADDIU(reg::v0, reg::v0, 1), ADDIU(reg::v1, reg::v1, 1), J(park), NOP});
		Run(start);
		Pc() = start;
		Edit(add + R"(,"temporary":true)");
		ASSERT_TRUE(CBreakPoints::IsTempBreakPoint(id, start + 4));

		// Run-to uses the same temporary point and removes it on any pause.
		VMManager::Internal::SetStateForTests(VMState::Running);
		PineDebug::OnPauseChanged(false);
		VMManager::Internal::SetStateForTests(VMState::Paused);
		PineDebug::OnPauseChanged(true);
		PineDebug::AdoptPausedVM();
		ASSERT_FALSE(CBreakPoints::IsTempBreakPoint(id, start + 4));
		ASSERT_FALSE(CBreakPoints::IsPineBreakpoint(id, start + 4));
		Edit(add);
		ASSERT_TRUE(CBreakPoints::IsPineBreakpoint(id, start + 4));

		// The test environment has no audio stream or host pause loop.
		VMManager::Internal::SetStateForTests(VMState::Shutdown);
		PineDebug::OnPauseChanged(false);
		ExecuteGuest();
		EXPECT_TRUE(CBreakPoints::GetPineTriggered());
		EXPECT_EQ(CBreakPoints::GetBreakpointTriggeredCpu(), id);
		EXPECT_EQ(Pc(), start + 4);
		EXPECT_EQ(Reg(reg::v0), 2u);
		EXPECT_EQ(Reg(reg::v1), 1u);
		VMManager::Internal::SetStateForTests(VMState::Paused);
		PineDebug::OnPauseChanged(true);
		EXPECT_TRUE(PineDebug::OwnsPause());
		EXPECT_TRUE(CBreakPoints::IsPineBreakpoint(id, start + 4));
		EXPECT_FALSE(CBreakPoints::IsTempBreakPoint(id, start + 4));
		Edit(point + R"(,"action":"remove")");
	}

	TEST_P(PineDispatch, RedirectSkipsWarmSentinel)
	{
		Load(start, {ADDIU(reg::v0, reg::v0, 1), J(park), NOP});
		Load(target, {ADDIU(reg::v1, reg::v1, 1), J(park), NOP});
		Run(start);
		Run(target);
		ASSERT_EQ(Reg(reg::v0), 1u);
		ASSERT_EQ(Reg(reg::v1), 1u);
		Pc() = start;
		Edit(fmt::format(R"("op":"setPC","cpu":"{}","expected":"{:08x}","value":"{:08x}")", cpu, start, target));
		Warm(start);
		Warm(target);
		Dispatch();
		EXPECT_EQ(Reg(reg::v0), 1u);
		EXPECT_EQ(Reg(reg::v1), 2u);
	}

	TEST_P(PineDispatch, FirstInstructionConsumesEditedRegister)
	{
		Load(start, {main ? ee::POR(reg::t0, reg::a0, reg::zero) : OR(reg::t0, reg::a0, reg::zero), J(park), NOP});
		constexpr u64 low = 0x8877665544332211ull;
		constexpr u64 high = 0xffeeddccbbaa9988ull;
		auto seed = [&](u32 index, u64 value) {
			if (main)
				ee_harness.SetGpr128(index, value, high);
			else
				iop_harness.SetGpr(index, static_cast<u32>(value));
		};
		auto read = [&](u32 index) {
			return main ? fmt::format("{:016x}{:016x}", cpuRegs.GPR.r[index].UD[1], cpuRegs.GPR.r[index].UD[0]) :
				fmt::format("{:08x}", psxRegs.GPR.r[index]);
		};
		auto set = [&](u32 index, const std::string& from, const std::string& to, const char* error = nullptr) {
			Edit(fmt::format(R"("op":"setRegister","cpu":"{}","index":{},"expected":"{}","value":"{}")",
				cpu, index, from, to), error);
		};
		seed(reg::a0, low);
		seed(reg::v1, low + 1);
		seed(reg::a1, low + 2);
		const auto left = read(reg::v1);
		const auto right = read(reg::a1);
		const auto before = read(reg::a0);
		Run(start);
		ASSERT_EQ(read(reg::t0), before);
		const std::string zero(before.size(), '0');
		Pc() = start;
		set(reg::zero, zero, before, "invalid");
		set(reg::a0, zero, before, "mismatch");
		EXPECT_EQ(read(reg::zero), zero);
		EXPECT_EQ(read(reg::a0), before);

		auto consume = [&](const std::string& from, const std::string& to) {
			Pc() = start;
			set(reg::a0, from, to);
			Warm(start);
			Dispatch();
			EXPECT_EQ(read(reg::t0), to);
			EXPECT_EQ(read(reg::a0), to);
			EXPECT_EQ(read(reg::v1), left);
			EXPECT_EQ(read(reg::a1), right);
		};
		if (main)
		{
			const std::string bottom = "ffeeddccbbaa9988fedcba9876543210";
			const std::string top = "8123456789abcdeffedcba9876543210";
			consume(before, bottom);
			consume(bottom, top);
			consume(top, "81234567deadbeeffedcba9876543210");
		}
		else
			consume(before, "fedcba98");
	}

	TEST_P(PineDispatch, WarmTwoCallersThroughNopsStubAndGuardedRestore)
	{
		constexpr u32 first = ADDIU(reg::v0, reg::v0, 1);
		constexpr u32 second = ADDIU(reg::v1, reg::v1, 1);
		Load(start, {JAL(target), NOP, JAL(target), NOP, ADDIU(reg::a2, reg::a2, 1), J(park), NOP});
		Load(target, {first, second, ADDIU(reg::a1, reg::a1, 1), JR(reg::ra), NOP});
		const auto original = Raw({first, second});
		const auto nops = Raw({NOP, NOP});
		const auto stub = Raw({JR(reg::ra), NOP});
		auto check = [&](u32 head, u32 body, u32 returns) {
			Run(start);
			Warm(target);
			EXPECT_EQ(Reg(reg::v0), head);
			EXPECT_EQ(Reg(reg::v1), head);
			EXPECT_EQ(Reg(reg::a1), body);
			EXPECT_EQ(Reg(reg::a2), returns);
			EXPECT_EQ(Reg(reg::ra), start + 16);
		};
		check(2, 2, 1);
		check(4, 4, 2);
		Write(target, original, nops);
		const u32 edit = sequence;
		check(4, 6, 3);
		Edit(fmt::format(R"("op":"undo","edit":{})", edit), "conflict");
		Write(target, nops, original);
		check(6, 8, 4);
		Write(target, original, stub);
		check(6, 8, 5);
		check(6, 8, 6);
		Write(target, stub, original);
		check(8, 10, 7);
	}

	TEST_P(PineDispatch, RepeatedBranchWordMovesItsDestination)
	{
		Load(start, {J(park), NOP, J(park), NOP,
			J(park), ADDIU(reg::v0, reg::v0, 1), J(park), ADDIU(reg::v1, reg::v1, 1)});
		Run(start);
		Run(start + 8);
		ASSERT_EQ(Reg(reg::v0), 0u);
		ASSERT_EQ(Reg(reg::v1), 0u);
		const auto assemble = fmt::format(R"("op":"assemble","cpu":"{}","addr":"{:08x}","lines":)", cpu, start);
		Send(assemble + R"(["beq zero, zero, 0x100000"])", "invalid");
		if (!main)
			Send(assemble + R"(["daddiu v0, zero, 1"])", "invalid");
		const auto branch = Send(assemble + R"(["beq zero, zero, 0x10010"])");
		ASSERT_EQ(branch, Raw({BEQ(reg::zero, reg::zero, 3)}));
		const auto pair = branch + Raw({NOP});
		Write(start, Raw({J(park), NOP, J(park), NOP}), pair + pair);
		Run(start);
		EXPECT_EQ(Reg(reg::v0), 1u);
		EXPECT_EQ(Reg(reg::v1), 0u);
		Run(start + 8);
		EXPECT_EQ(Reg(reg::v0), 1u);
		EXPECT_EQ(Reg(reg::v1), 1u);
	}

	TEST_P(PineDispatch, SymbolicSecondLineAndFinalWordConflict)
	{
		symbols.ReadWrite([&](ccc::SymbolDatabase& db) {
			auto origin = db.get_symbol_source("PineDispatchFixture");
			ASSERT_TRUE(origin.success());
			source = *origin;
			auto fn = db.functions.create_symbol("dispatchGoal", target, source);
			ASSERT_TRUE(fn.success());
		});
		constexpr u32 first = ADDIU(reg::v0, reg::v0, 1);
		Load(start, {first, NOP, NOP, J(park), NOP});
		Load(target, {ADDIU(reg::a0, reg::a0, 1), J(park), NOP});
		Run(start);
		ASSERT_EQ(Reg(reg::v0), 1u);

		const auto assemble = fmt::format(R"("op":"assemble","cpu":"{}","addr":"{:08x}","lines":["addiu v0, v0, 4","j dispatchGoal",)", cpu, start);
		EXPECT_TRUE(Send(assemble + R"("bad.op"])", "invalid").empty());
		const auto bytes = Send(assemble + R"("addiu v1, v1, 5"])");
		ASSERT_EQ(bytes, Raw({ADDIU(reg::v0, reg::v0, 4), J(target), ADDIU(reg::v1, reg::v1, 5)}));
		const auto batch = [&](u32 last) {
			return R"("op":"write","writes":[)" + Span(start, Raw({first, NOP}), bytes.substr(0, 16)) + "," +
				Span(start + 8, Raw({last}), bytes.substr(16)) + "]";
		};
		Edit(batch(first), "mismatch");
		Run(start);
		EXPECT_EQ(Reg(reg::v0), 2u);
		EXPECT_EQ(Reg(reg::v1), 0u);
		EXPECT_EQ(Reg(reg::a0), 0u);
		Edit(batch(NOP));
		Run(start);
		EXPECT_EQ(Reg(reg::v0), 6u);
		EXPECT_EQ(Reg(reg::v1), 5u);
		EXPECT_EQ(Reg(reg::a0), 1u);
	}
}
