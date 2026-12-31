// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// The EE cached interpreter: COP2 macro ops, and waiting for a running VU0 program.

#include "harness/EeInterpTestHarness.h"
#include "harness/VuEncode.h"
#include "harness/VuInterpTestHarness.h"

#include "Config.h"
#include "Memory.h"
#include "R5900.h"
#include "VU.h"
#include "VUmicro.h"
#include "common/FPControl.h"
#include "no-jit-improvements.h"
#include "vtlb.h"

#include <gtest/gtest.h>

#include <cstring>
#include <memory>
#include <random>
#include <vector>

using namespace recompiler_tests;
using namespace mips;
using namespace mips::ee;

// Random runs of COP2 multiplies, adds and multiply-adds with other ops, flag reads, flag writes and a store into the
// code between them: all of VU0 must end as the step interpreter leaves it, and so must every flag read.
TEST(EeInterpVu0, FmacChainsKeepEveryFlag)
{
	const ScopedInterpCacheEnv env;
	const ScopedVus vus;
	std::mt19937 rng(0x6C0F2AC5);
	const auto below = [&rng](u32 n) { return static_cast<u32>(rng() % n); };
	const auto operand = [&]() -> u32 {
		static constexpr u32 edges[] = {0x00000000u, 0x00000001u, 0x007FFFFFu, 0x00800000u, 0x00800001u, 0x0C000000u, 0x1F800000u,
			0x3F800000u, 0x3F7FFFFFu, 0x3F8002AAu, 0x5F800000u, 0x7EFFFFFFu, 0x7F000000u, 0x7F7FFFFFu, 0x7F800000u, 0x7FFFFFFFu};
		const u32 sign = below(2) << 31;
		switch (below(4))
		{
			case 0: return sign | edges[below(std::size(edges))];
			case 1: return sign | rng() >> 1;
			default: return sign | (0x3C000000u + (rng() & 0x07FFFFFFu)); // near enough to each other to cancel
		}
	};
	// ADD, SUB, MADD, MSUB and MUL with a lane of ft or all of it, OPMULA and OPMSUB. MAX and MINI leave the flags alone.
	static constexpr u32 fmacs[] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F,
		0x18, 0x19, 0x1A, 0x1B, 0x28, 0x29, 0x2A, 0x2C, 0x2D, 0x2E};
	static constexpr u32 quiet[] = {0x10, 0x15, 0x2B, 0x2F};
	const auto vf = [&below]() { return below(8); };
	const auto mask = [&below]() { return below(2) ? 0xFu : below(16); };

	const auto cleared = std::make_unique<VURegs>(vuRegs[0]);
	const auto seeded = std::make_unique<VURegs>();
	std::unique_ptr<VURegs> start[4];
	for (const bool chop : {true, false})
	{
		const FPControlRegisterBackup fpcr(chop ? EmuConfig.Cpu.FPUFPCR : FPControlRegister::GetDefault());
		for (u32 round = 0; round < 400; ++round)
		{
			std::vector<u32> prog = {LUI(reg::a0, kScratch >> 16), LUI(reg::a3, kProgPc >> 16), ORI(reg::a3, reg::a3, kProgPc & 0xFFFFu)};
			s16 slot = 0;
			for (u32 n = 0; n < 60; ++n)
			{
				switch (below(16))
				{
					case 0:
					case 1:
						prog.push_back(CFC2(reg::t0, REG_STATUS_FLAG + below(3)));
						prog.push_back(SW(reg::t0, slot, reg::a0));
						slot += 4;
						break;
					case 2: prog.push_back(CTC2(reg::zero, REG_STATUS_FLAG)); break;
					case 3: prog.push_back(VCLIP_C2(vf(), vf())); break;
					case 4: prog.push_back(VDIV_C2(below(4), below(4), vf(), vf())); break;
					case 5: prog.push_back(COP2_FMAC(mask(), 1 + below(7), vf(), vf(), quiet[below(std::size(quiet))])); break;
					case 6: prog.push_back(VFTOI4_C2(mask(), 1 + below(7), vf())); break;
					case 7: prog.push_back(ADDU(reg::t1, reg::t1, reg::a0)); break;
					case 8: prog.push_back(SQC2(vf(), reg::a0, 0x200)); break;
					case 9:
						prog.push_back(SW(reg::zero, static_cast<s16>(4 * (prog.size() + 2 + below(2))), reg::a3));
						prog.insert(prog.end(), {NOP, NOP, NOP});
						break;
					case 10: prog.insert(prog.end(), {BEQ(reg::zero, reg::zero, 2), NOP, NOP}); break;
					default:
					{
						const u32 op = fmacs[below(std::size(fmacs))];
						if (below(2))
							prog.push_back(COP2_FMAC(mask(), op >> 2, vf(), vf(), 0x3Cu | (op & 3u)));
						else
							prog.push_back(COP2_FMAC(mask(), vf(), vf(), vf(), op));
						break;
					}
				}
			}
			prog.insert(prog.end(), {JR(reg::ra), NOP});

			*seeded = *cleared;
			for (u32 r = 1; r < 8; ++r)
			{
				for (u32& lane : seeded->VF[r].UL)
					lane = operand();
			}
			for (u32& lane : seeded->ACC.UL)
				lane = operand();
			seeded->VI[REG_I].UL = operand();

			u32 pass = 0;
			RunAndCompare(
				kProgPc, prog, {},
				[&]() {
					start[pass++] = std::make_unique<VURegs>(vuRegs[0]);
					vuRegs[0] = *seeded;
					LoadWords(kProgPc, prog);
				},
				{{kScratch, std::vector<u8>(0x210)}});
			start[pass] = std::make_unique<VURegs>(vuRegs[0]);
			// Each pass starts by keeping what the one before it left.
			const VURegs& want = *start[1];
			for (const VURegs* got : {start[2].get(), start[3].get()})
			{
				EXPECT_EQ(std::memcmp(got->VF, want.VF, sizeof(want.VF)), 0) << "VF, round " << round;
				EXPECT_EQ(std::memcmp(&got->ACC, &want.ACC, sizeof(want.ACC)), 0) << "ACC, round " << round;
				EXPECT_EQ(std::memcmp(got->VI, want.VI, sizeof(want.VI)), 0) << "VI, round " << round;
				EXPECT_EQ(got->macflag, want.macflag) << "round " << round;
				EXPECT_EQ(got->statusflag, want.statusflag) << "round " << round;
				EXPECT_EQ(got->clipflag, want.clipflag) << "round " << round;
			}
			if (::testing::Test::HasFailure())
				break;
		}
	}
}

// The EE polls vf11 for a result of a running VU0 program, then writes the next input to vf1. VU0 takes its own input from vf1 seven cycles after the pair that computes vf11. A VF result leaves the pipe four
// cycles after its pair, and an EE that saw it at once would write vf1 too early.
TEST(EeInterpVu0, AReadWaitsForAVfResultInThePipe)
{
	const ScopedInterpCacheEnv env;
	const ScopedVus vus;

	std::vector<vu::VuOp> micro(16, vu::NopPair());
	micro.push_back(vu::VuOp{vu::NopPair().lower, vu::VADD_U(vu::mask::xyzw, 11, 2, 2)});
	micro.insert(micro.end(), 6, vu::NopPair());
	micro.push_back(vu::VuOp{vu::VMOVE_L(vu::mask::xyzw, 10, 1), vu::VNOP_U()});
	micro.insert(micro.end(), 8, vu::NopPair());
	micro.push_back(vu::EBitNopPair());
	micro.push_back(vu::NopPair());
	LoadVuProgram(0, micro);
	for (u32 k = 0; k < 4; ++k)
	{
		vuRegs[0].VF[1].F[k] = 3.0f;
		vuRegs[0].VF[2].F[k] = 1.0f;
		vuRegs[0].VF[11].F[k] = 0.0f;
	}
	const auto vu0_pre = std::make_unique<VURegs>(vuRegs[0]);

	for (const bool defer : {false, true})
	{
		g_vu0MemUsesHandler = defer;
		// Each lead has the poll meet the result at another point in the pipe.
		for (u32 lead = 0; lead < 8; ++lead)
		{
			std::vector<u32> prog = {VCALLMS(0)};
			PushAluRun(prog, lead);
			const u32 poll = static_cast<u32>(prog.size());
			prog.insert(prog.end(), {
				QMFC2(reg::t0, 11),
				NOP,
				BEQ(reg::t0, reg::zero, Off(poll + 2, poll)),
				NOP,
				NOP, NOP, NOP, NOP,
				QMTC2(reg::zero, 1),
				QMFC2_I(reg::s0, 10),
				JR(reg::ra),
				NOP,
			});
			const RunResult res = RunAndCompare(kProgPc, prog, {}, [&vu0_pre]() {
				ScopedVus::ResetInterpreters();
				vuRegs[0] = *vu0_pre;
			});
			EXPECT_EQ(res.stepped.regs.GPR.n.s0.UL[0], 0x40400000u) << "lead " << lead << ", deferred syncs " << defer;
		}
	}
}

TEST(EeInterpVu0, AReadSeesThePairsThatRunWhileItWaits)
{
	const ScopedInterpCacheEnv env;
	const ScopedVus vus;

	// Pair 0 computes vf11, which leaves the pipe four cycles later. Pair 2 overwrites it with a VMOVE before that.
	const std::vector<vu::VuOp> micro = {
		vu::VuOp{vu::NopPair().lower, vu::VADD_U(vu::mask::xyzw, 11, 2, 2)},
		vu::NopPair(),
		vu::VuOp{vu::VMOVE_L(vu::mask::xyzw, 11, 3), vu::VNOP_U()},
		vu::NopPair(),
		vu::NopPair(),
		vu::EBitNopPair(),
		vu::NopPair(),
	};

	auto seed_vu0_running = [&]() {
		CpuIntVU0.Reset();
		LoadVuProgram(0, micro);
		vuRegs[0].VI[REG_TPC].UL = 0;
		vuRegs[0].VI[REG_VPU_STAT].UL = 1;
		vuRegs[0].flags = 0;
		vuRegs[0].ebit = 0;
		vuRegs[0].branch = 0;
		vuRegs[0].takedelaybranch = false;
		vuRegs[0].cycle = 100;
		for (u32 k = 0; k < 4; ++k)
		{
			vuRegs[0].VF[2].F[k] = 1.0f;
			vuRegs[0].VF[3].F[k] = 7.0f;
			vuRegs[0].VF[11].F[k] = 0.0f;
		}
	};

	// At cycle 105, when the first result is there, the uncached interpreter has the 7.0f of pair 2.
	seed_vu0_running();
	while (vuRegs[0].cycle < 105)
		vu0Exec(&vuRegs[0]);
	const u32 stepped_vf11_x = vuRegs[0].VF[11].UL[0];
	ASSERT_EQ(stepped_vf11_x, 0x40E00000u);

	for (const bool defer : {false, true})
	{
		g_vu0MemUsesHandler = defer;
		for (const u64 old_cycle : {u64{101}, u64{102}})
		{
			seed_vu0_running();
			cpuRegs.cycle = old_cycle;
			vu0SyncForTransfer(11, false);
			EXPECT_EQ(cpuRegs.cycle, 105u) << "defer=" << defer << " old_cycle=" << old_cycle;
			EXPECT_EQ(vuRegs[0].VF[11].UL[0], stepped_vf11_x)
				<< "the read missed pair 2 (defer=" << defer
				<< ", old_cycle=" << old_cycle << ")";
		}
	}
}

// SQC2 to a page with code, but not to the code's own lines, while VU0 runs and the sync has used up the block's cycles.
TEST(EeInterpVu0, AStoreBesideCodeWhileVu0Runs)
{
	const ScopedInterpCacheEnv env;
	const ScopedVus vus;
	g_vu0MemUsesHandler = true;

	std::vector<vu::VuOp> micro(500, vu::NopPair());
	micro.push_back(vu::EBitNopPair());
	micro.push_back(vu::NopPair());
	LoadVuProgram(0, micro);
	const auto start = std::make_unique<VURegs>(vuRegs[0]);

	const u32 beside = kProgPc + 0xE00;
	std::vector<u32> prog = {
		LUI(reg::a2, beside >> 16),
		ORI(reg::a2, reg::a2, beside & 0xFFFF),
		ADDIU(reg::s0, reg::zero, 1500),
	};
	const u32 top = static_cast<u32>(prog.size());
	PushAluRun(prog, 24);
	const std::vector<u32> tail = {
		SQC2(1, reg::a2, 0),
		BNE(reg::s0, reg::zero, 3),
		NOP,
		NOP,
		NOP,
		QMTC2(reg::zero, 5),
		ANDI(reg::t0, reg::s0, 7),
		BNE(reg::t0, reg::zero, 3),
		NOP,
		VCALLMS(0),
		NOP,
		ADDIU(reg::s0, reg::s0, -1),
	};
	prog.insert(prog.end(), tail.begin(), tail.end());
	const u32 back = static_cast<u32>(prog.size());
	prog.insert(prog.end(), {BNE(reg::s0, reg::zero, Off(back, top)), NOP, JR(reg::ra), NOP});

	RunAndCompareEvents("sqc2 beside code", prog, 1u << 30, 400, true, [&] {
		ScopedVus::ResetInterpreters();
		vuRegs[0] = *start;
	});
}
