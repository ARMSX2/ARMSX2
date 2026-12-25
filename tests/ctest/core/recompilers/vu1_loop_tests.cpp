// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// The call of a hand-written VU1 loop (vuaot/VuAotKernels.h) in the code microVU and vu-aot compile.
//
// The tests add a loop of their own to the table. Each runs a program with the table empty, for what the
// compiled loop does, and then with the loop in it. The results have to be the same but for the sticky
// bits of STATUS, and the count of the routine's runs says whether it ran. microVU runs the program with
// the tier off; with the tier on it is run until vu-aot's region has it.

#if defined(_M_ARM64) || defined(__aarch64__)

#include "harness/RecompilerTestEnvironment.h"
#include "harness/VuTestHarness.h"
#include "vu1_loop_program.h"

#include "Config.h"
#include "VU.h"
#include "VUmicro.h"
#include "arm64/microVU_ChunkStore-arm64.h"
#include "arm64/microVU_Persist-arm64.h"
#include "arm64/microVU_ProgCache-arm64.h"
#include "arm64/vuaot/VuAotLive.h"
#include "common/Path.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <random>
#include <string>
#include <vector>

#include <unistd.h>

#if defined(__linux__)
#include <spawn.h>
#include <sys/wait.h>
extern char** environ;
#endif

namespace recompiler_tests {

using namespace vu;
using namespace vu1_loop;
namespace kernels = vuaot::kernels;

namespace {

constexpr u32 kMicroBytes = 0x4000;
constexpr u32 kTierRuns = 6;
constexpr u32 kList = 0x3c0; // in VU1 memory
constexpr u32 kPlentyOfCycles = 3000000;
constexpr u32 kStride = 3;
constexpr u32 kSticky = 0xfc0;

struct Visit
{
	u32 half, passes, in, out;
};

// In place, apart and the other way round, at both halves, short and long.
const std::vector<Visit> kVisits = {
	{0, 40, 0x59, 0x50},
	{1, 3, 0x109, 0x100},
	{1, 81, 0x109, 0x100},
	{0, 10, 0x200, 0x240},
	{0, 9, 0x200, 0x240},
	{1, 33, 0x2a0, 0x220},
	{1, 1, 0x10, 0x40},
	{1, 12, 0x19, 0x10},
};
// The routine runs in those of ten passes or more, and leaves two or three.
constexpr u32 kVisitsRun = 5;
constexpr u32 kPassesRun = 38 + 78 + 8 + 30 + 10;
// Ten passes or more, and refused: the output is one vertex ahead of the input.
const Visit kRefused = {1, 20, 0x100, 0x103};

struct Outcome
{
	VuSnapshot end;
	std::vector<VuSnapshot> stops; // where the budget ran out
	kernels::Stats loops;          // over this run
};

class Vu1Loop : public ::testing::Test
{
protected:
	VuTestHarness h{1};
	const Pcsx2Config saved = EmuConfig;
	std::vector<VuOp> pairs;
	u32 head[2] = {};
	u32 base = 0;

	void SetUp() override
	{
		vuaot::live::ResetStickyTripwire();
		vuaot::live::SetTierUpRuns(kTierRuns);
		vuaot::live::SetSynchronous(true);
		h.LoadProgram({EBitNopPair()});
		Tier(false);
		UseTableOf(BuildVisits());
	}

	void TearDown() override
	{
		kernels::TestResetTable();
		vuaot::live::SetTripwireMutation(0);
		vuaot::live::ResetStickyTripwire();
		vuaot::live::SetTierUpRuns(vuaot::live::kTierUpRuns);
		vuaot::live::SetSynchronous(false);
		EmuConfig = saved;
		ResetVus();
	}

	static void ResetVus()
	{
		RecompilerTestEnvironment::ResetVuBlockCache(0);
		RecompilerTestEnvironment::ResetVuBlockCache(1);
	}
	static void Tier(bool on)
	{
		EmuConfig.Cpu.Recompiler.EnableVUAot = on;
		ResetVus();
	}

	static VURegs& Vu() { return vuRegs[1]; }
	static void WritePair(u32 addr, const VuOp& op)
	{
		std::memcpy(Vu().Micro + (addr & (kMicroBytes - 8)), &op.lower, 4);
		std::memcpy(Vu().Micro + (addr & (kMicroBytes - 8)) + 4, &op.upper, 4);
	}

	// All of micro memory: filler that differs with `seed`, and the program at `at`.
	void Upload(const Program& p, u32 at = 0, u32 seed = 1)
	{
		pairs = p.pairs;
		base = at;
		head[0] = at / 8 + p.head[0], head[1] = at / 8 + p.head[1];
		for (u32 n = 0; n < kMicroBytes / 8; n++)
			WritePair(n * 8, {VIADDIU_L(vi::vi13, vi::vi0, (seed * 37 + n * 5) & 0x3FF), VNOP_U()});
		for (size_t n = 0; n < pairs.size(); n++)
			WritePair(at + static_cast<u32>(n) * 8, pairs[n]);
		CpuMicroVU1.Clear(0, kMicroBytes);
	}

	// An ordinary draw, and one vertex far from either end of the longest visit that divides by zero: nothing
	// else sets that sticky bit.
	VuSnapshot SeedZeroDivisor()
	{
		Seed(kVisits);
		for (const u32 row : {kLoop.matrix[0], kLoop.matrix[1], kLoop.translate})
			Vu().VF[row].F[3] = 0;
		Vu().VF[kLoop.matrix[2]].F[3] = 1.0f;
		Vu().ACC.F[3] = 1.0f;
		for (u32 q = 0; q < kList; q++)
			Vu().Mem[q * 16 + 8] |= 1;
		std::memset(Vu().Mem + (kVisits[2].in + 40 * kStride) * 16 + 8, 0, 4);
		return Take();
	}

	// An ordinary draw's registers and memory, and the list of visits.
	VuSnapshot Seed(const std::vector<Visit>& visits, u32 seed = 20261224)
	{
		std::mt19937 rng{seed};
		const auto number = [&] { return std::bit_cast<float>(static_cast<u32>((rng() & 0x807FFFFF) | (120 + rng() % 16) << 23)); };
		VuSnapshot::ZeroGlobals(1);
		for (u32 r = 1; r < 32; r++)
			for (u32 lane = 0; lane < 4; lane++)
				Vu().VF[r].F[lane] = number();
		for (u32 lane = 0; lane < 4; lane++)
			Vu().ACC.F[lane] = number();
		for (u32 w = 0; w < kMemBytes / 4; w++)
		{
			const u32 word = static_cast<u32>(static_cast<s32>(static_cast<u32>(rng())) >> 16);
			std::memcpy(Vu().Mem + w * 4, &word, 4);
		}
		for (size_t n = 0; n <= visits.size(); n++)
		{
			u32 entry[4] = {};
			if (n < visits.size())
			{
				const Visit& v = visits[n];
				entry[0] = head[v.half], entry[1] = v.in, entry[2] = v.out, entry[3] = v.passes;
			}
			std::memcpy(Vu().Mem + (kList + n) * 16, entry, 16);
		}
		Vu().VI[kListVi].UL = kList;
		Vu().VI[kLoop.viStride].UL = kStride;
		Vu().VI[vi::vi15].UL = 0xffff;
		return Take();
	}

	static VuSnapshot Take() { return VuSnapshot::Capture(1, {VuMemWindow{0, std::vector<u8>(kMemBytes)}}); }
	static bool Busy() { return (vuRegs[0].VI[REG_VPU_STAT].UL & 0x100) != 0; }

	// Runs the program from `start` to its end, with `budget` cycles in the first dispatch and `later` in the
	// others (0: `budget` too). `atStop` is called at the first stop.
	Outcome Run(const VuSnapshot& start, u32 budget = kPlentyOfCycles, u32 later = 0, const std::function<void()>& atStop = {})
	{
		Outcome out;
		start.Restore();
		Vu().VI[REG_TPC].UL = base / 8;
		Vu().start_pc = base;
		CpuMicroVU1.SetStartPC(base);
		vuRegs[0].VI[REG_VPU_STAT].UL |= 0x100;
		Vu().VI[REG_VPU_STAT].UL = vuRegs[0].VI[REG_VPU_STAT].UL;
		const kernels::Stats before = kernels::GetStats();
		for (u32 n = 0; n < 100000 && Busy(); n++)
		{
			CpuMicroVU1.Execute(n && later ? later : budget);
			if (!Busy())
				break;
			if (out.stops.empty() && atStop)
				atStop();
			out.stops.push_back(Take());
		}
		EXPECT_FALSE(Busy());
		out.end = Take();
		const kernels::Stats after = kernels::GetStats();
		out.loops = {after.runs - before.runs, after.passes - before.passes, after.refused - before.refused};
		return out;
	}

	// As often as the tier needs to have its region in place, and once more.
	Outcome Settle(const VuSnapshot& start, u32 budget = kPlentyOfCycles)
	{
		if (EmuConfig.Cpu.Recompiler.EnableVUAot)
			for (u32 n = 0; n < kTierRuns + 2; n++)
				Run(start, budget);
		return Run(start, budget);
	}

	// What microVU does with no loop in the table.
	Outcome Reference(const VuSnapshot& start, u32 budget = kPlentyOfCycles, u32 later = 0)
	{
		const bool tier = EmuConfig.Cpu.Recompiler.EnableVUAot;
		vuaot::live::TripStickyForTest();
		Tier(false);
		const Outcome out = Run(start, budget, later);
		EXPECT_EQ(out.loops.runs + out.loops.refused, 0u);
		vuaot::live::ResetStickyTripwire();
		Tier(tier);
		return out;
	}

	// `exact`: the sticky bits too.
	static std::string Diff(const VuSnapshot& a, const VuSnapshot& b, bool exact = false, bool flags = true)
	{
		std::string out;
		std::vector<int> skip = {REG_STATUS_FLAG};
		if (!flags)
			skip.insert(skip.end(), {REG_MAC_FLAG, REG_CLIP_FLAG});
		for (const std::string& d : DiffVu(a, b, VuDiffMode::PipelinePermissive, skip))
			out += d + "\n";
		if (flags && ((a.regs.VI[REG_STATUS_FLAG].UL ^ b.regs.VI[REG_STATUS_FLAG].UL) & (exact ? 0xfff : kStatusNow)))
			out += "STATUS\n";
		if (a.regs.cycle != b.regs.cycle)
			out += "cycles " + std::to_string(a.regs.cycle) + " and " + std::to_string(b.regs.cycle) + "\n";
		return out;
	}
	static std::string Diff(const Outcome& a, const Outcome& b, bool exact = false)
	{
		std::string out = Diff(a.end, b.end, exact);
		if (a.stops.size() != b.stops.size())
			return out + "stops " + std::to_string(a.stops.size()) + " and " + std::to_string(b.stops.size()) + "\n";
		for (size_t n = 0; n < a.stops.size() && out.empty(); n++)
			// (a region hands over the flag instances the block it stops at can still see, and no others)
			if (const std::string d = Diff(a.stops[n], b.stops[n], false, false); !d.empty())
				out += "stop " + std::to_string(n) + ": " + d;
		return out;
	}

	// The program with the visits above: the routine runs in all it can.
	void ExpectRuns(const Outcome& reference, const Outcome& got)
	{
		EXPECT_EQ(Diff(reference, got), "");
		EXPECT_EQ(got.loops.runs, kVisitsRun);
		EXPECT_EQ(got.loops.passes, kPassesRun);
		EXPECT_EQ(got.loops.refused, 0u);
	}
	// A program the routine is kept away from.
	void ExpectDoesNotRun(const Outcome& reference, const Outcome& got, bool exact = false)
	{
		EXPECT_EQ(Diff(reference, got, exact), "");
		EXPECT_EQ(got.loops.runs + got.loops.refused, 0u);
	}

	// Both compilers. The tier's own counters say that its region ran the program.
	void ForBoth(const std::function<void()>& test)
	{
		for (const bool tier : {false, true})
		{
			SCOPED_TRACE(tier ? "vu-aot" : "microVU");
			vuaot::live::ResetStickyTripwire();
			Tier(tier);
			test();
		}
	}
};

using Vu1LoopTest = Vu1Loop;

} // namespace

TEST_F(Vu1LoopTest, TheRoutineRunsInFrontOfTheLoop)
{
	std::vector<Visit> visits = kVisits;
	visits.push_back(kRefused);
	for (const ReadFirst first : {ReadFirst::Mac, ReadFirst::Status})
	{
		const Program p = BuildVisits(kDivideBeforeEntry, first);
		UseTableOf(p);
		ForBoth([&] {
			Upload(p);
			const VuSnapshot start = Seed(visits);
			const Outcome reference = Reference(start);
			const u64 regions = vuaot::live::GetStats().regions;
			const Outcome got = Settle(start);
			EXPECT_EQ(Diff(reference, got), "");
			EXPECT_EQ(got.loops.runs, kVisitsRun);
			EXPECT_EQ(got.loops.passes, kPassesRun);
			// (and again where the visit goes on into code compiled before, from outside it)
			EXPECT_GE(got.loops.refused, 1u);
			EXPECT_EQ(vuaot::live::GetStats().regions > regions, EmuConfig.Cpu.Recompiler.EnableVUAot);
		});
	}
}

// Many lists of visits, the same code. The second and later lists run on what the first compiled.
TEST_F(Vu1LoopTest, AnyVisits)
{
	std::mt19937 rng{7};
	const auto below = [&](u32 n) { return static_cast<u32>(rng()) % n; };
	ForBoth([&] {
		Upload(BuildVisits());
		std::vector<VuSnapshot> starts;
		std::vector<Outcome> references;
		for (u32 n = 0; n < 60; n++)
		{
			std::vector<Visit> visits;
			for (u32 v = 0; v < 6; v++)
			{
				const u32 passes = 1 + below(v ? 40 : 90);
				const u32 out = below(kList - kStride * (passes + 4) - 32);
				visits.push_back({below(2), passes, out + (below(3) ? 3 * kStride : below(32)), out});
			}
			starts.push_back(Seed(visits, n));
		}
		for (const VuSnapshot& s : starts)
			references.push_back(Reference(s));
		u64 runs = 0;
		Settle(starts[0]);
		for (size_t n = 0; n < starts.size(); n++)
		{
			const Outcome got = Run(starts[n]);
			ASSERT_EQ(Diff(references[n], got), "") << "list " << n;
			runs += got.loops.runs;
		}
		EXPECT_GT(runs, starts.size() * 2);
	});
}

// Budgets that end everywhere in the program, inside visits too: the program stops at the same pairs
// with the same registers.
TEST_F(Vu1LoopTest, ABudgetThatEndsInsideAVisit)
{
	ForBoth([&] {
		Upload(BuildVisits());
		const VuSnapshot start = Seed(kVisits);
		const bool tier = EmuConfig.Cpu.Recompiler.EnableVUAot;
		std::vector<Outcome> references;
		std::vector<u32> budgets = {1, 9, 10, 11, 99, 100, 101, 110, 111, 121};
		for (u32 b = 130; b < 2600; b += 61)
			budgets.push_back(b);
		vuaot::live::TripStickyForTest();
		Tier(false);
		for (const u32 b : budgets)
			references.push_back(Run(start, b));
		vuaot::live::ResetStickyTripwire();
		Tier(tier);
		u64 runs = 0, stops = 0;
		Settle(start);
		for (size_t n = 0; n < budgets.size(); n++)
		{
			const Outcome got = Run(start, budgets[n]);
			ASSERT_EQ(Diff(references[n], got), "") << "budget " << budgets[n];
			runs += got.loops.runs;
			stops += got.stops.size();
		}
		EXPECT_GT(runs, 100u);
		EXPECT_GT(stops, 500u);
	});
}

// A visit the budget cut goes on with the routine: a dispatch enters the loop too.
TEST_F(Vu1LoopTest, TheRestOfAVisitAfterAStop)
{
	ForBoth([&] {
		Upload(BuildVisits());
		const VuSnapshot start = Seed({kVisits[2]});
		u32 rests = 0;
		for (u32 budget = 100; budget < 700; budget += 25)
		{
			const Outcome reference = Reference(start, budget, kPlentyOfCycles);
			Settle(start);
			const Outcome got = Run(start, budget, kPlentyOfCycles);
			EXPECT_EQ(Diff(reference, got), "") << budget;
			ASSERT_EQ(got.stops.size(), 1u);
			const u32 left = got.stops[0].regs.VI[kLoop.viCount].UL;
			ASSERT_GE(left, kernels::kVertexLoopMinPasses);
			EXPECT_EQ(got.loops.runs, 1u) << budget;
			EXPECT_EQ(got.loops.passes, (left - kernels::kVertexLoopTail) & ~1u) << budget;
			rests += got.loops.runs;
		}
		EXPECT_GT(rests, 20u);
	});
}

// What is still in flight when the loop is entered decides whether the routine applies, and which half
// of the Q pair it reads.
TEST_F(Vu1LoopTest, WhatIsInFlightAtTheEntry)
{
	struct Case
	{
		const char* what;
		u32 lower;
		bool runs;
	};
	const Case cases[] = {
		{"nothing", kLowerNop, true},
		{"a divide", kDivideBeforeEntry, true},
		{"a square root", VSQRT_L(vf::vf1, 0), true},
		{"a reciprocal square root, which lands too late", VRSQRT_L(vf::vf0, 3, vf::vf1, 1), false},
		{"an EFU result", VELENG_L(vf::vf1), false},
		{"an XGKICK", VXGKICK_L(vi::vi0), false},
	};
	for (const Case& c : cases)
	{
		SCOPED_TRACE(c.what);
		ForBoth([&] {
			Upload(BuildVisits(c.lower));
			VuSnapshot start = Seed(kVisits);
			// (what the XGKICK sends: an empty packet)
			static constexpr u32 kEmptyTag[4] = {0x8000, 0, 0, 0};
			std::memcpy(Vu().Mem, kEmptyTag, 16);
			start = Take();
			const Outcome reference = Reference(start);
			const Outcome got = Settle(start);
			if (c.runs)
				ExpectRuns(reference, got);
			else
			{
				// (microVU's code can come to a call a pass later, with nothing in flight any more)
				EXPECT_EQ(Diff(reference, got), "");
				EXPECT_LT(got.loops.passes, kPassesRun);
			}
		});
	}
}

// ... and the rule by itself.
TEST_F(Vu1LoopTest, RunArgument)
{
	const Program p = BuildVisits();
	Upload(p);
	kernels::LoopEntry loop[2];
	kernels::PairRange read;
	for (u32 half = 0; half < 2; half++)
	{
		ASSERT_TRUE(kernels::FindLoop(reinterpret_cast<const u32*>(Vu().Micro), kMicroBytes / 8, p.head[half], kPassPairs, loop[half], read));
		EXPECT_EQ(read.first, p.head[0]);
		EXPECT_EQ(read.end, p.head[0] + kLoopPairs);
		EXPECT_EQ(loop[half].start, half);
	}
	kernels::LoopEntry none;
	EXPECT_FALSE(kernels::FindLoop(reinterpret_cast<const u32*>(Vu().Micro), kMicroBytes / 8, p.head[0], kPassPairs - 1, none, read));
	EXPECT_EQ(read.end, 0u);
	const auto runs = [&](const kernels::BlockState& s) { return kernels::RunArgument(loop[0], s) >= 0; };
	EXPECT_TRUE(runs({0, 0, 0, false}));
	EXPECT_TRUE(runs({7, 0, 0, false}));
	EXPECT_FALSE(runs({8, 0, 0, false}));
	EXPECT_FALSE(runs({0, 1, 0, false}));
	EXPECT_FALSE(runs({0, 0, 1, false}));
	EXPECT_FALSE(runs({0, 0, 0, true}));
	EXPECT_NE(kernels::RunArgument(loop[0], {0, 0, 0, false}), kernels::RunArgument(loop[0], {1, 0, 0, false}));
	EXPECT_NE(kernels::RunArgument(loop[0], {0, 0, 0, false}), kernels::RunArgument(loop[1], {0, 0, 0, false}));
}

// The routine is written for clamp mode 1, the default FPCR and no gamefix that changes the loop.
TEST_F(Vu1LoopTest, OnlyUnderTheConfigTheRoutineIsWrittenFor)
{
	struct Case
	{
		const char* what;
		std::function<void()> set;
		bool runs;
	};
	auto& rec = EmuConfig.Cpu.Recompiler;
	auto& fix = EmuConfig.Gamefixes;
	const auto clamp = [&](bool overflow, bool extra, bool sign, bool exact) {
		rec.vu1Overflow = overflow, rec.vu1ExtraOverflow = extra, rec.vu1SignOverflow = sign, rec.vu1ExactMode = exact;
	};
	const Case cases[] = {
		{"clamp mode 0", [&] { clamp(false, false, false, false); }, false},
		{"clamp mode 1", [&] { clamp(true, false, false, false); }, true},
		{"clamp mode 2", [&] { clamp(true, true, false, false); }, false},
		{"clamp mode 3", [&] { clamp(true, true, true, false); }, false},
		{"clamp mode 4", [&] { clamp(true, true, true, true); }, false},
		{"IbitHack", [&] { fix.IbitHack = true; }, false},
		{"XgKickHack", [&] { fix.XgKickHack = true; }, false},
		{"VUOverflowHack", [&] { fix.VUOverflowHack = true; }, false},
		{"VuAddSubHack", [&] { fix.VuAddSubHack = true; }, false},
		{"VUSyncHack", [&] { fix.VUSyncHack = true; }, false},
		{"FullVU0SyncHack", [&] { fix.FullVU0SyncHack = true; }, false},
		{"rounding to nearest", [&] { EmuConfig.Cpu.VU1FPCR.SetRoundMode(FPRoundMode::Nearest); }, false},
		{"denormals kept", [&] { EmuConfig.Cpu.VU1FPCR.SetFlushToZero(false); }, false},
		{"flag hack off", [&] { EmuConfig.Speedhacks.vuFlagHack = false; }, true},
	};
	const Pcsx2Config config = EmuConfig;
	for (const Case& c : cases)
	{
		SCOPED_TRACE(c.what);
		EmuConfig = config;
		c.set();
		ForBoth([&] {
			Upload(BuildVisits());
			const VuSnapshot start = Seed(kVisits);
			const Outcome reference = Reference(start);
			const Outcome got = Settle(start);
			if (c.runs)
				ExpectRuns(reference, got);
			else
				ExpectDoesNotRun(reference, got);
		});
	}
}

// The table's words go past the block that is entered, here also past the last pair the program can reach.
// A program that differs only there is another program, and code compiled for one is not used for the other.
TEST_F(Vu1LoopTest, AProgramThatDiffersOutsideTheEntryBlock)
{
	Program p = BuildVisits();
	p.pairs.push_back({VIADDIU_L(vi::vi12, vi::vi0, 0x55), VNOP_U()}); // never reached
	UseTableOf(p, 1);
	struct Case
	{
		const char* what;
		u32 pair;
		VuOp op;
	};
	const Case cases[] = {
		{"the other half", p.head[1] + 7, {VMOVE_L(mask::xyzw, vf::vf26, vf::vf1), p.pairs[p.head[1] + 7].upper}},
		{"an exit", p.head[0] + kPassPairs + 2, {VFMAND_L(vi::vi3, vi::vi0), VNOP_U()}},
		{"a pair that is never reached", p.head[0] + kLoopPairs, {VIADDIU_L(vi::vi12, vi::vi0, 0x56), VNOP_U()}},
	};
	for (const Case& c : cases)
	{
		SCOPED_TRACE(c.what);
		Program other = p;
		other.pairs[c.pair] = c.op;
		ForBoth([&] {
			for (const bool otherFirst : {false, true})
			{
				SCOPED_TRACE(otherFirst ? "it first" : "the table's first");
				Upload(p);
				const VuSnapshot start = Seed(kVisits);
				const Outcome reference = Reference(start);
				Upload(other);
				const Outcome otherReference = Reference(start);
				for (u32 round = 0; round < 3; round++)
					for (const bool mine : {!otherFirst, otherFirst})
					{
						// Only the words that differ are written, as a game patches its code.
						WritePair(c.pair * 8, mine ? p.pairs[c.pair] : c.op);
						CpuMicroVU1.Clear(c.pair * 8, 8);
						const Outcome got = Settle(start);
						if (mine)
							ExpectRuns(reference, got);
						else
							ExpectDoesNotRun(otherReference, got);
					}
			}
		});
	}
}

// A loop of one block that has the length of the table's and starts with the same pair as its second half. The words
// around it are not its business: it is not compiled again when they change.
TEST_F(Vu1LoopTest, ABlockThatOnlyStartsLikeTheLoop)
{
	const Program loop = BuildVisits();
	Program p{std::vector<VuOp>(kPassPairs + 2, {kLowerNop, VNOP_U()}), {}};
	p.pairs[0] = loop.pairs[loop.head[1]];
	p.pairs[kPassPairs - 2].lower = VIBNE_L(kLoop.viCount, vi::vi0, 1 - static_cast<s32>(kPassPairs));
	p.pairs[kPassPairs] = EBit(p.pairs[kPassPairs]);
	ForBoth([&] {
		Upload(p, 0x400);
		const VuSnapshot start = Seed({});
		Settle(start);
		const u64 before = mVUPersist::GetBlockCompileCount(1);
		Upload(p, 0x400, 2);
		const Outcome got = Run(start);
		EXPECT_EQ(mVUPersist::GetBlockCompileCount(1), before) << "compiled again";
		EXPECT_EQ(got.loops.runs + got.loops.refused, 0u);
	});
}

// The same program at other addresses: microVU's code and the tier's body are placed there and not compiled again.
TEST_F(Vu1LoopTest, AtAnotherAddress)
{
	ForBoth([&] {
		const Program p = BuildVisits();
		Upload(p, 0x400);
		const VuSnapshot home = Seed(kVisits);
		ExpectRuns(Reference(home), Settle(home));
		for (const u32 at : {0x1000u, 0x2238u, kMicroBytes - static_cast<u32>(p.pairs.size()) * 8})
		{
			SCOPED_TRACE(at);
			Upload(p, at, at);
			const VuSnapshot start = Seed(kVisits);
			const u64 before = mVUPersist::GetBlockCompileCount(1);
			const Outcome got = Run(start);
			EXPECT_EQ(mVUPersist::GetBlockCompileCount(1), before) << "compiled again";
			EXPECT_EQ(got.loops.runs, kVisitsRun);
			EXPECT_EQ(got.loops.passes, kPassesRun);
			ExpectRuns(Reference(start), Settle(start));
			Upload(p, 0x400);
			Settle(home);
		}
	});
}

// The sticky bits. A program that reads them is compiled without the routine.
TEST_F(Vu1LoopTest, AProgramThatReadsStickyBits)
{
	const Program p = BuildVisits(kDivideBeforeEntry, ReadFirst::Mac, VFSAND_L(vi::vi11, kSticky));
	UseTableOf(p);
	EmuConfig.Speedhacks.vuFlagHack = false;
	ForBoth([&] {
		Upload(p);
		const VuSnapshot start = SeedZeroDivisor();
		const Outcome reference = Reference(start);
		EXPECT_NE(reference.end.regs.VI[vi::vi11].UL & 0x800, 0u);
		ExpectDoesNotRun(reference, Settle(start), true);
		EXPECT_TRUE(vuaot::live::StickyTripped());
	});
}

// A reader that shows up after the loop has run with the routine: from the next run on STATUS is exact, whether
// the reader is a VU1 program or VU0, which sees VU1's registers in its memory.
TEST_F(Vu1LoopTest, AReaderOfStickyBitsThatShowsUpLater)
{
	Program reader;
	reader.pairs = {EBit({VFSAND_L(vi::vi11, kSticky), VNOP_U()}), {kLowerNop, VNOP_U()}};
	EmuConfig.Speedhacks.vuFlagHack = false;
	for (const bool vu0 : {false, true})
	{
		SCOPED_TRACE(vu0 ? "VU0" : "a VU1 program");
		ForBoth([&] {
			const Program p = BuildVisits();
			Upload(p);
			const VuSnapshot start = SeedZeroDivisor();
			const Outcome reference = Reference(start);
			const Outcome before = Settle(start);
			ExpectRuns(reference, before);
			EXPECT_NE(Diff(reference, before, true), "") << "nothing to see in the sticky bits";
			EXPECT_FALSE(vuaot::live::StickyTripped());
			if (vu0)
			{
				VuTestHarness h0(0);
				h0.SetVi(vi::vi1, 0x400 + 48); // VU1's VI[16], STATUS
				h0.LoadProgram({VuOp{VILW_L(mask::x, vi::vi5, vi::vi1, 0), VNOP_U()}, EBitNopPair()});
				// (the harness runs the interpreter too, which is not to be the one that notices)
				vuaot::live::SetTripwireMutation(vuaot::live::TripMask(vuaot::live::kTripMutOutside));
				h0.RunNoDiff();
				vuaot::live::SetTripwireMutation(0);
				EXPECT_FALSE(vuaot::live::StickyTripped());
				h0.RunJitPreserveBlockCache();
			}
			else
			{
				Upload(reader);
				Run(start);
				Upload(p);
			}
			EXPECT_TRUE(vuaot::live::StickyTripped());
			ExpectDoesNotRun(reference, Run(start), true);
			ExpectDoesNotRun(reference, Settle(start), true);
		});
	}
}

// ... or that shows up while a program is stopped before the loop: VU1 is not reset then, but the code of the loop
// that is there is not put in the program's way any more.
TEST_F(Vu1LoopTest, AReaderOfStickyBitsWhileAProgramIsStopped)
{
	EmuConfig.Speedhacks.vuFlagHack = false;
	const Program p = BuildVisits();
	Upload(p, 0x400);
	ExpectRuns(Reference(Seed(kVisits)), Settle(Seed(kVisits)));
	Upload(p, 0x1000, 2);
	const VuSnapshot start = SeedZeroDivisor();
	const Outcome reference = Reference(start, 1, kPlentyOfCycles);
	Upload(p, 0x400);
	Settle(Seed(kVisits));
	Upload(p, 0x1000, 2);
	const Outcome got = Run(start, 1, kPlentyOfCycles, [] { vuaot::live::TripStickyForTest(); });
	EXPECT_EQ(got.stops.size(), 1u);
	ExpectDoesNotRun(reference, got, true);
}

// Code kept by the program cache.
class Vu1LoopSaved : public Vu1Loop
{
protected:
	std::string root, savedCache;

	void SetUp() override
	{
		Vu1Loop::SetUp();
		mVUPersist::SetRecordingEnabled(true);
		char tmpl[] = "/tmp/vu1_loop_XXXXXX";
		ASSERT_NE(::mkdtemp(tmpl), nullptr);
		root = tmpl;
		savedCache = EmuFolders::Cache;
	}
	void TearDown() override
	{
		CloseSession();
		mVUPersist::TestOverrideBuildId(false, 0, 0);
		mVUPersist::SetRecordingEnabled(false);
		std::error_code ec;
		std::filesystem::remove_all(root, ec);
		Vu1Loop::TearDown();
	}

	void OpenSession(const std::string& dir)
	{
		EmuFolders::Cache = dir;
		EmuConfig.Cpu.Recompiler.EnableVUProgramCache = true;
		mVUProgCache::ResetForTest(1);
		mVUProgCache::TestReinitFromLiveSentinel(1);
		ASSERT_TRUE(mVUProgCache::GetStats(1).enabled);
		mVUProgCache::TestWaitForPreload(1);
	}
	void CloseSession()
	{
		mVUProgCache::ResetForTest(1); // (writes the pack)
		EmuFolders::Cache = savedCache;
		EmuConfig.Cpu.Recompiler.EnableVUProgramCache = false;
		ResetVus();
	}

	// One session that runs the program. `compiles`: the blocks it had to compile.
	Outcome Session(const VuSnapshot& start, u64& compiles, bool settle)
	{
		OpenSession(root);
		const u64 before = mVUPersist::GetBlockCompileCount(1);
		const Outcome out = settle ? Settle(start) : Run(start);
		compiles = mVUPersist::GetBlockCompileCount(1) - before;
		return out;
	}
};

TEST_F(Vu1LoopSaved, ANewSessionRunsTheSavedCall)
{
	ForBoth([&] {
		Upload(BuildVisits());
		const VuSnapshot start = Seed(kVisits);
		const Outcome reference = Reference(start);
		u64 compiles = 0;
		ExpectRuns(reference, Session(start, compiles, true));
		EXPECT_GT(compiles, 0u);
		EXPECT_EQ(mVUChunkStore::GetStats().packUnpackable, 0u);
		CloseSession();

		ExpectRuns(reference, Session(start, compiles, false));
		EXPECT_EQ(compiles, 0u) << "a saved body was compiled again";
		CloseSession();
	});
}

// A build with another table does not use it, also where nothing but the table says that the build is another one.
TEST_F(Vu1LoopSaved, NotAfterTheTableChanged)
{
	ForBoth([&] {
		mVUPersist::TestOverrideBuildId(true, 1, 2);
		const Program p = BuildVisits();
		UseTableOf(p);
		Upload(p);
		const VuSnapshot start = Seed(kVisits);
		const Outcome reference = Reference(start);
		u64 compiles = 0;
		ExpectRuns(reference, Session(start, compiles, true));
		CloseSession();

		// Index 0 is now a loop with other registers, and this program's loop is not in the table.
		Program other = p;
		other.pairs[p.head[0]].lower = VISUBIU_L(vi::vi10, vi::vi10, 1);
		UseTableOf(other);
		ExpectDoesNotRun(reference, Session(start, compiles, true));
		EXPECT_GT(compiles, 0u);
		EXPECT_EQ(mVUProgCache::GetStats(1).otherFormat, 1u);
		EXPECT_EQ(mVUProgCache::GetStats(1).loadedRecords, 0u);
		CloseSession();

		// The pack is the new table's now.
		UseTableOf(p);
		ExpectRuns(reference, Session(start, compiles, true));
		EXPECT_GT(compiles, 0u);
		CloseSession();
	});
}

// A session that starts with a reader of the sticky bits, on code a session without one saved.
TEST_F(Vu1LoopSaved, NotWithAReaderOfStickyBits)
{
	Program reader;
	reader.pairs = {EBit({VFSAND_L(vi::vi11, kSticky), VNOP_U()}), {kLowerNop, VNOP_U()}};
	ForBoth([&] {
		const Program p = BuildVisits();
		Upload(p);
		const VuSnapshot start = Seed(kVisits);
		const Outcome reference = Reference(start);
		u64 compiles = 0;
		ExpectRuns(reference, Session(start, compiles, true));
		CloseSession();

		OpenSession(root);
		Upload(reader);
		Run(start);
		Upload(p);
		ExpectDoesNotRun(reference, Settle(start), true);
		CloseSession();

		// And the other way round: saved without the call, which a later session may still use.
		vuaot::live::ResetStickyTripwire();
		EXPECT_EQ(Diff(reference, Session(start, compiles, true)), "");
		CloseSession();
	});
}

// A reader that shows up in a session that compiled nothing: the saved call is taken out all the same.
TEST_F(Vu1LoopSaved, AReaderOfStickyBitsAfterTheSavedCallRan)
{
	EmuConfig.Speedhacks.vuFlagHack = false;
	Program reader;
	reader.pairs = {EBit({VFSAND_L(vi::vi11, kSticky), VNOP_U()}), {kLowerNop, VNOP_U()}};
	ForBoth([&] {
		const Program p = BuildVisits();
		Upload(p);
		const VuSnapshot start = SeedZeroDivisor();
		const Outcome reference = Reference(start);
		u64 compiles = 0;
		ExpectRuns(reference, Session(start, compiles, true));
		CloseSession();
		ExpectRuns(reference, Session(start, compiles, false));
		EXPECT_EQ(compiles, 0u);
		Upload(reader);
		Run(start);
		Upload(p);
		ExpectDoesNotRun(reference, Run(start), true);
		CloseSession();
	});
}

constexpr char kChildEnv[] = "VU1_LOOP_CHILD_ROOT";

TEST_F(Vu1LoopSaved, CrossProcessChildWritesAPack)
{
	const char* const dir = std::getenv(kChildEnv);
	if (!dir)
		GTEST_SKIP() << "run by ASavedCallFromAnotherProcess";
	EmuConfig.Cpu.Recompiler.EnableVUAot = true;
	ResetVus();
	Upload(BuildVisits());
	const VuSnapshot start = Seed(kVisits);
	OpenSession(dir);
	EXPECT_EQ(Settle(start).loops.runs, kVisitsRun);
	u64 image = 0, data = 0;
	mVUPersist::TestGetRegionBases(image, data);
	std::FILE* const f = std::fopen(Path::Combine(dir, "image").c_str(), "wb");
	ASSERT_NE(f, nullptr);
	std::fwrite(&image, sizeof(image), 1, f);
	std::fclose(f);
}

TEST_F(Vu1LoopSaved, ASavedCallFromAnotherProcess)
{
#ifndef __linux__
	GTEST_SKIP() << "spawns this test binary through /proc/self/exe";
#else
	std::vector<std::string> store;
	for (char** e = environ; *e; e++)
		if (std::strncmp(*e, "GTEST_", 6) != 0)
			store.emplace_back(*e);
	store.push_back(std::string(kChildEnv) + "=" + root);
	std::vector<char*> envp;
	for (std::string& e : store)
		envp.push_back(e.data());
	envp.push_back(nullptr);
	std::string exe = "/proc/self/exe", filter = "--gtest_filter=Vu1LoopSaved.CrossProcessChildWritesAPack";
	char* argv[] = {exe.data(), filter.data(), nullptr};
	pid_t pid = 0;
	ASSERT_EQ(posix_spawn(&pid, exe.c_str(), nullptr, nullptr, argv, envp.data()), 0);
	int status = 0;
	ASSERT_EQ(waitpid(pid, &status, 0), pid);
	ASSERT_TRUE(WIFEXITED(status) && WEXITSTATUS(status) == 0) << "the child failed, status " << status;

	u64 theirs = 0, image = 0, data = 0;
	std::FILE* const f = std::fopen(Path::Combine(root, "image").c_str(), "rb");
	ASSERT_NE(f, nullptr);
	ASSERT_EQ(std::fread(&theirs, sizeof(theirs), 1, f), 1u);
	std::fclose(f);
	mVUPersist::TestGetRegionBases(image, data);
	if (image == theirs)
		GTEST_SKIP() << "both processes have the image at the same address: nothing to show";

	ForBoth([&] {
		Upload(BuildVisits());
		const VuSnapshot start = Seed(kVisits);
		const Outcome reference = Reference(start);
		u64 compiles = 0;
		ExpectRuns(reference, Session(start, compiles, false));
		EXPECT_EQ(compiles, 0u) << "a saved body was compiled again";
		CloseSession();
	});
#endif
}

} // namespace recompiler_tests

#endif
