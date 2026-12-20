// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "harness/EeRecTestHarness.h"

#include "Catalog/Json.h"
#include "Config.h"
#include "DebugTools/PineEntry.h"
#include "DebugTools/PineInspect.h"
#include "DebugTools/PineMachine.h"
#include "EeFpuFormat.h"
#include "R3000A.h"
#include "R5900.h"
#include "VMManager.h"
#include "VU.h"
#include "vtlb.h"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fmt/format.h>
#include <gtest/gtest.h>

#if GTEST_HAS_DEATH_TEST
extern s32 recEeExecuteBlock(s32 cycles, u32 park_pc);
extern u32 recEeBlockGuestSize(u32 pc_query);

namespace
{
	using namespace recompiler_tests;
	using namespace mips;
	constexpr u32 start = RecompilerTestEnvironment::kProgramPc;
	constexpr u32 park = RecompilerTestEnvironment::kParkingPc;

	struct Control
	{
		const char* group;
		u32 index;
		u32 original;
		u32 changed;
	};

	struct Runner
	{
		EeRecTestHarness ee;
		const bool jit;
		u32 sequence = 0;

		explicit Runner(bool compiled) : jit(compiled)
		{
			Cpu = jit ? &recCpu : &intCpu;
			eeFprSyncSlotFormat();
			ee.EnableCop0();
			iopIsDelaySlot = false;
			psxRegs.pc = cpuRegs.pc = park;
			VMManager::Internal::SetStateForTests(VMState::Paused);
			PineDebug::Reset();
			PineDebug::AdoptPausedVM();
			Cpu->Reset();
		}

		void Warm() const
		{
			if (jit)
				EXPECT_GT(recEeBlockGuestSize(start), 0u);
		}

		// Run the same entry repeatedly. Only the debugger can invalidate it
		// between the warm run and the first consumer of a register edit.
		u64 Run() const
		{
			cpuRegs.pc = start;
			cpuRegs.GPR.n.v0.UD[0] = UINT64_MAX;
			const u64 before = cpuRegs.cycle;
			VMManager::Internal::SetStateForTests(VMState::Running);
			PineDebug::OnPauseChanged(false);
			if (jit)
				recEeExecuteBlock(8192, park);
			else
			{
				for (u32 i = 0; i < 64 && cpuRegs.pc != park; ++i)
					intCpu.Step();
			}
			VMManager::Internal::SetStateForTests(VMState::Paused);
			PineDebug::OnPauseChanged(true);
			PineDebug::AdoptPausedVM();
			EXPECT_EQ(cpuRegs.pc, park);
			Warm();
			return cpuRegs.cycle - before;
		}

		void Send(const std::string& fields, const char* error)
		{
			rapidjson::Document state, reply;
			ASSERT_TRUE(Catalog::ParseJson(PineDebug::Describe(true), &state) && state.HasMember("at"));
			const auto request = fmt::format(R"({{"at":"{}","n":{},{}}})", state["at"].GetString(), ++sequence, fields);
			std::array<u8, sizeof(cpuRegs)> cpu;
			std::array<u8, sizeof(fpuRegs)> fpu;
			std::array<u8, sizeof(VU0)> vu;
			if (error)
			{
				std::memcpy(cpu.data(), &cpuRegs, cpu.size());
				std::memcpy(fpu.data(), &fpuRegs, fpu.size());
				std::memcpy(vu.data(), &VU0, vu.size());
			}
			const auto text = PineDebug::Execute(request, true);
			SCOPED_TRACE(request + " -> " + text);
			ASSERT_TRUE(Catalog::ParseJson(text, &reply) && reply.HasMember("ok"));
			ASSERT_EQ(reply["ok"].GetBool(), !error);
			EXPECT_EQ(cpuRegs.pc, park);
			if (error)
			{
				EXPECT_TRUE(reply.HasMember("error") && reply["error"] == error);
				EXPECT_TRUE(reply.HasMember("effect") && reply["effect"] == "none");
				EXPECT_TRUE(reply.HasMember("at") && reply["at"] == state["at"]);
				EXPECT_EQ(std::memcmp(cpu.data(), &cpuRegs, cpu.size()), 0);
				EXPECT_EQ(std::memcmp(fpu.data(), &fpuRegs, fpu.size()), 0);
				EXPECT_EQ(std::memcmp(vu.data(), &VU0, vu.size()), 0);
				Warm();
			}
			else if (reply.HasMember("edit"))
				EXPECT_EQ(reply["edit"].GetUint(), sequence);
		}

		void Set(const Control& reg, const char* error = nullptr)
		{
			Send(fmt::format(R"("op":"setRegister","cpu":"ee","group":"{}","index":{},"expected":"{:08x}","value":"{:08x}")",
				reg.group, reg.index, reg.original, reg.changed), error);
		}

		void Undo(u32 id, const char* error = nullptr)
		{
			Send(fmt::format(R"("op":"undo","edit":{})", id), error);
		}

		// Undo is valid while paused. A run expires it, so the reverse edit
		// after consumption must independently match the new value.
		void Exercise(Control reg, auto inspect, auto consume)
		{
			ASSERT_NO_FATAL_FAILURE(Set(reg));
			inspect(reg.changed);
			ASSERT_NO_FATAL_FAILURE(Undo(sequence));
			inspect(reg.original);
			consume(reg.original);

			ASSERT_NO_FATAL_FAILURE(Set(reg));
			inspect(reg.changed);
			consume(reg.changed);
			ASSERT_NO_FATAL_FAILURE(Undo(sequence, "conflict"));
			ASSERT_NO_FATAL_FAILURE(Set({reg.group, reg.index, reg.changed, reg.original}));
			inspect(reg.original);
			consume(reg.original);
		}
	};

	// Runner registration and storage isolation are process-wide.
	void OnRunner(void (*check)(Runner&))
	{
		GTEST_FLAG_SET(death_test_style, "threadsafe");
		EXPECT_EXIT(
			{
				PineDebug::Entry::ConfigureRunner(false);
				EmuConfig.HostFs = EmuConfig.DEV9.EthEnable = EmuConfig.DEV9.HddEnable = false;
				EmuConfig.AutosaveOnShutdown = false;
				EmuConfig.AutosaveIntervalMinutes = 0;
				for (auto& card : EmuConfig.Mcd)
					card.Enabled = false;
				EmuConfig.Speedhacks.WaitLoop = false;
				FPControlRegister::SetCurrent(EmuConfig.Cpu.FPUFPCR);
				g_eventTestShared = [] {};
				for (bool jit : {false, true})
				{
					SCOPED_TRACE(jit ? "ARM64" : "interpreter");
					Runner runner(jit);
					check(runner);
				}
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

	TEST(PineControlProof, ConfigRepricesTheNextBlock)
	{
		OnRunner([](Runner& r) {
			constexpr Control config{"CP0", 16, 0x10440, 0x50440};
			cpuRegs.CP0.n.Config = config.original;
			r.ee.LoadProgramNoTerm({MFC0(reg::v0, 16), ADDIU(reg::a0, reg::a0, 1),
				ADDIU(reg::a0, reg::a0, 1), J(park), NOP});
			const u64 baseline = r.Run();
			ASSERT_GT(baseline, 0u);
			EXPECT_EQ(cpuRegs.GPR.n.v0.UD[0], config.original);
			r.Set({"CP0", 16, config.original, config.original ^ 0x10000}, "unsafe");
			r.Set({"CP0", 16, config.changed, config.original}, "mismatch");
			r.Exercise(config, [&](u32 expected) {
				EXPECT_EQ(cpuRegs.CP0.n.Config, expected);
				if (r.jit)
					EXPECT_EQ(recEeBlockGuestSize(start), 0u);
			}, [&](u32 expected) {
				const u64 elapsed = r.Run();
				EXPECT_EQ(cpuRegs.GPR.n.v0.UD[0], expected);
				EXPECT_EQ(elapsed * (expected == config.changed ? 2 : 1), baseline);
			});
		});
	}

	TEST(PineControlProof, EretUsesTheEditedReturnAddress)
	{
		OnRunner([](Runner& r) {
			constexpr u32 original = 0x20000;
			constexpr u32 changed = 0x30000;
			constexpr u32 physical = 0x50000;
			constexpr u32 size = 0x4000;
			r.ee.LoadProgramNoTerm({ee::ERET, ADDIU(reg::v1, reg::zero, 1), J(park), NOP});
			// The identity mapping at the edited address would produce 99.
			for (u32 addr : {original, changed, physical})
			{
				r.ee.WriteU32(addr, ADDIU(reg::v0, reg::zero, addr == original ? 11 : addr == physical ? 22 : 99));
				r.ee.WriteU32(addr + 4, J(park));
				r.ee.WriteU32(addr + 8, NOP);
			}
			for (u32 index : {14u, 30u})
			{
				SCOPED_TRACE(index);
				const Control saved{"CP0", index, original, changed};
				const u32 other = index == 14 ? 30 : 14;
				const u32 level = index == 14 ? 2 : 4;
				cpuRegs.CP0.r[index] = original;
				cpuRegs.CP0.r[other] = park;
				const auto consume = [&](u32 expected) {
					cpuRegs.CP0.n.Status.val |= level;
					r.Run();
					EXPECT_EQ(cpuRegs.GPR.n.v0.UD[0], expected == original ? 11u : 22u);
					EXPECT_EQ(cpuRegs.GPR.n.v1.UD[0], 0u);
					EXPECT_EQ(cpuRegs.CP0.n.Status.val & level, 0u);
					EXPECT_EQ(cpuRegs.CP0.r[other], park);
				};
				consume(original);
				r.Set({"CP0", index, original, changed + 2}, "unmapped");
				r.Set({"CP0", index, original, 0x10000000}, "unmapped");
				cpuRegs.IsDelaySlot = 1;
				r.Set(saved, "unsupported");
				cpuRegs.IsDelaySlot = 0;
				vtlb_VMapUnmap(changed, size);
				r.Set(saved, "unmapped");
				vtlb_VMap(changed, physical, size);
				r.Set({"CP0", 10, 0, changed}, "unsupported"); // EntryHi
				ASSERT_EQ(PineDebug::TranslateRam(BREAKPOINT_EE, changed, 4), physical);

				r.Set(saved);
				const u32 edit = r.sequence;
				vtlb_VMapUnmap(original, size);
				r.Undo(edit, "unmapped");
				vtlb_VMap(original, original, size);
				r.Undo(edit);
				r.Exercise(saved, [&](u32 expected) {
					r.Warm();
					EXPECT_EQ(cpuRegs.CP0.r[index], expected);
					EXPECT_EQ(cpuRegs.CP0.r[other], park);
				}, consume);
			}
			vtlb_VMap(changed, changed, size);
		});
	}

	TEST(PineControlProof, Cfc1AndBranchSeeTheSameFlags)
	{
		OnRunner([](Runner& r) {
			// CTC1 can store bits that CFC1 hides. Both edits must preserve them.
			constexpr Control flags{"FCR", 31, 0x80000080, 0x8083c0f8};
			r.ee.EnableCop1();
			r.ee.SetFcr31(flags.original);
			r.ee.LoadProgramNoTerm({ee::CFC1(reg::v0, 31), ee::BC1T(2), ADDIU(reg::v1, reg::zero, 1),
				ADDIU(reg::v1, reg::zero, 2), J(park), NOP});
			const auto consume = [&](u32 expected) {
				cpuRegs.GPR.n.v1.UD[0] = 0;
				r.Run();
				const bool taken = expected == flags.changed;
				EXPECT_EQ(cpuRegs.GPR.n.v0.UD[0], taken ? 0x0183c079u : 0x01000001u);
				EXPECT_EQ(cpuRegs.GPR.n.v1.UD[0], taken ? 1u : 2u);
				EXPECT_EQ(fpuRegs.fprc[31], expected);
			};
			consume(flags.original);
			r.Set({"FCR", 31, flags.original, flags.changed ^ 0x80}, "unsafe");
			r.Exercise(flags, [&](u32 expected) {
				r.Warm();
				EXPECT_EQ(fpuRegs.fprc[31], expected);
			}, consume);
		});
	}

	TEST(PineControlProof, Cfc2ReadsIdleVectorControls)
	{
		OnRunner([](Runner& r) {
			constexpr Control controls[] = {
				{"VU0i", REG_Q, 0x3f800000, 0xc0200000},
				{"VU0i", REG_STATUS_FLAG, 0, 0xc0},
				{"VU0i", REG_CLIP_FLAG, 0, 0x123456},
				{"VU0i", REG_CMSAR0, 0, 0x4321},
				{"VU0i", REG_R, 0x3f800000, 0x3f923456},
			};
			r.ee.EnableVu0Capture();
			r.ee.EnableCop1();
			VU0.fmaccount = VU0.ialucount = VU0.VIBackupCycles = 0;
			VU0.fdiv.enable = VU0.efu.enable = 0;
			VU0.q.UL = VU0.VI[REG_Q].UL = VU0.VI[REG_R].UL = 0x3f800000;
			r.ee.LoadProgramNoTerm({ee::CFC2(reg::v0, REG_Q), ee::CFC2(reg::v1, REG_STATUS_FLAG),
				ee::CFC2(reg::a0, REG_CLIP_FLAG), ee::CFC2(reg::a1, REG_CMSAR0), ee::CFC2(reg::a2, REG_R), J(park), NOP});
			const auto read = [&](u32 index, u32 value) {
				// CFC2 R writes only the low word and returns the mantissa.
				for (u32 i = reg::v1; i <= reg::a2; ++i)
					cpuRegs.GPR.r[i].UD[0] = UINT64_MAX;
				r.Run();
				for (u32 i = 0; i < std::size(controls); ++i)
				{
					const auto& reg = controls[i];
					const u32 word = index == reg.index ? value : reg.original;
					const u64 guest = reg.index == REG_R ? (0xffffffff00000000ULL | (word & 0x7fffff)) :
						static_cast<u64>(static_cast<s64>(static_cast<s32>(word)));
					EXPECT_EQ(cpuRegs.GPR.r[mips::reg::v0 + i].UD[0], guest) << reg.index;
				}
			};
			read(0, 0);
			VU0.pending_q = 1;
			r.Set(controls[0], "unsupported");
			VU0.pending_q = 0;
			VU0.micro_clipflags[2] = 1;
			r.Set(controls[2], "unsupported");
			VU0.micro_clipflags[2] = 0;
			r.Set({"VU0i", REG_STATUS_FLAG, 0, 1}, "unsafe");
			r.Set({"VU0i", REG_CMSAR1, 0, 1}, "unsupported");

			r.Set(controls[0]);
			const u32 edit = r.sequence;
			VU0.fdiv.enable = 1;
			r.Undo(edit, "unsupported");
			VU0.fdiv.enable = 0;
			r.Undo(edit);
			read(0, 0);

			for (const Control& control : controls)
			{
				SCOPED_TRACE(control.index);
				r.Exercise(control, [&](u32 expected) {
					r.Warm();
					EXPECT_EQ(VU0.VI[control.index].UL, expected);
					EXPECT_EQ(VU0.q.UL, VU0.VI[REG_Q].UL);
					EXPECT_EQ(VU0.statusflag, VU0.VI[REG_STATUS_FLAG].UL);
					EXPECT_EQ(VU0.clipflag, VU0.VI[REG_CLIP_FLAG].UL);
					for (u32 lane : VU0.micro_statusflags)
						EXPECT_EQ(lane, VU0.statusflag ? 0x18u : 0u);
					for (u32 lane : VU0.micro_clipflags)
						EXPECT_EQ(lane, VU0.clipflag);
					EXPECT_EQ(VU0.VI[REG_VPU_STAT].UL, 0u);
				}, [&](u32 expected) { read(control.index, expected); });
			}
		});
	}
} // namespace
#endif
