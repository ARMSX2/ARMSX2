// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// Programs whose blocks lead into each other for longer than a thread's stack is deep.
//
// microVU compiles a block and then the blocks its branch leads to, so one compile goes as far as
// the program does. A block is compiled again for each state it is entered in, chiefly the four
// rotations of the flag queue: The Getaway's 200 or so branches make a chain of 759 blocks. Each
// test compiles such a program on a thread with the stack the emulator gives it, in a child
// process, so that running off the stack fails the test alone.

#include "harness/VuTestHarness.h"

#include "VMManager.h"
#include "VU.h"
#include "VUmicro.h"
#include "arm64/vuaot/VuAotMvuTrace.h"
#include "arm64/vuaot/VuAotRegion.h"

#include "common/Threading.h"

#include <gtest/gtest.h>

#include <cstdlib>
#include <string>
#include <vector>

namespace recompiler_tests {

using namespace vu;

namespace {

constexpr u32 kNopLower = 0x8000033C; // MOVE vf0, vf0
constexpr u32 kMemPairs = 0x4000 / 8;

// The stack of a std::thread on macOS and iOS: the iOS app's CPU thread and VU AOT's worker are such.
constexpr u32 kSmallestDefaultStack = 512 * 1024;

inline VuOp Lower(u32 lower) { return VuOp{lower, VNOP_U()}; }

s16 Offset(size_t from, size_t to)
{
	return static_cast<s16>(static_cast<s32>(to) - static_cast<s32>(from) - 1);
}

// `levels` blocks, each ending in a branch that is not taken and goes to the end. Every block writes
// the MAC flag, and the program can start over with the flag queue moved on by one.
std::vector<VuOp> NotTakenChain(u32 levels)
{
	const size_t end = levels * 2 + 2;
	std::vector<VuOp> p;
	for (u32 i = 0; i < levels; i++)
	{
		p.push_back(VuOp{VIBNE_L(vi::vi0, vi::vi0, Offset(p.size(), end)), VADDx_U(0xF, 1, 0, 0)});
		p.push_back(Lower(VIADDIU_L(vi::vi1, vi::vi1, 1)));
	}
	p.push_back(Lower(VIBNE_L(vi::vi2, vi::vi0, Offset(p.size(), 0))));
	p.push_back(VuOp{kNopLower, VADDx_U(0xF, 2, 0, 0)});
	for (u32 i = 0; i < 4; i++)
		p.push_back(Lower(kNopLower));
	p.push_back(Lower(VFMAND_L(vi::vi3, vi::vi4)));
	p.push_back(EBit(Lower(kNopLower)));
	return p;
}

// `levels` blocks, each ending in a branch that is taken, past a program end.
std::vector<VuOp> TakenChain(u32 levels)
{
	std::vector<VuOp> p;
	for (u32 i = 0; i < levels; i++)
	{
		p.push_back(Lower(VIBEQ_L(vi::vi0, vi::vi0, 3)));
		p.push_back(Lower(VIADDIU_L(vi::vi1, vi::vi1, 1)));
		p.push_back(EBit(Lower(kNopLower)));
		p.push_back(Lower(kNopLower));
	}
	p.push_back(EBit(Lower(kNopLower)));
	return p;
}

// `levels` blocks, each ending in an unconditional branch over a pair (to the next pair it is a NOP).
std::vector<VuOp> UnconditionalChain(u32 levels)
{
	std::vector<VuOp> p;
	for (u32 i = 0; i < levels; i++)
	{
		p.push_back(Lower(VB_L(2)));
		p.push_back(Lower(VIADDIU_L(vi::vi1, vi::vi1, 1)));
		p.push_back(Lower(kNopLower));
	}
	p.push_back(EBit(Lower(kNopLower)));
	return p;
}

// Runs `program` on VU1 in both engines, on a thread with `stackBytes` of stack. Returns the exit
// code for the child process: 0 when they agree, vi1 counted `levels` and at least `minBlocks`
// blocks were compiled.
int CompileOnThread(u32 stackBytes, std::vector<VuOp> program, u32 levels, u32 minBlocks)
{
	if (program.size() >= kMemPairs)
		return 2;
	static u32 blocks;
	blocks = 0;
	vuaot::g_mvuBlockHook = [](const vuaot::MvuBlockTrace&, void*) { blocks++; };
	Threading::Thread thread;
	thread.SetStackSize(stackBytes);
	const bool started = thread.Start([&] {
		VuTestHarness h(1);
		h.LoadProgram(std::move(program));
		h.Run();
		EXPECT_EQ(h.GetViJit(vi::vi1), levels);
	});
	if (!started)
		return 3;
	thread.Join();
	vuaot::g_mvuBlockHook = nullptr;
	EXPECT_GE(blocks, minBlocks);
	return ::testing::Test::HasFailure() ? 1 : 0;
}

// The same with VU AOT compiling the whole program as one region.
int CompileRegionOnThread(u32 stackBytes, std::vector<VuOp> program, u32 levels)
{
	static vuaot::RegionTier* tier;
	vuaot::RegionTier region(1, vuRegs[1].Micro);
	tier = &region;
	vuaot::g_vuAotRegionHook = [](const vuaot::MvuBlockTrace& b, const vuaot::MvuEmitEnv& env, void*) {
		return tier->OnCompile(b, env, nullptr);
	};
	const int rc = CompileOnThread(stackBytes, std::move(program), levels, 1);
	vuaot::g_vuAotRegionHook = nullptr;
	EXPECT_GE(region.Nodes(), levels);
	return ::testing::Test::HasFailure() ? 1 : rc;
}

// (The child runs this binary afresh: a forked one would write its code into the parent's code memory.)
struct MvuDeepChain : ::testing::Test
{
	const std::string style = GTEST_FLAG_GET(death_test_style);
	MvuDeepChain() { GTEST_FLAG_SET(death_test_style, "threadsafe"); }
	~MvuDeepChain() override { GTEST_FLAG_SET(death_test_style, style); }
};

} // namespace

TEST_F(MvuDeepChain, NotTakenBranchesFitTheEmulatorThreadsStack)
{
	EXPECT_EXIT(std::_Exit(CompileOnThread(VMManager::EMU_THREAD_STACK_SIZE, NotTakenChain(1000), 1000, 4000)),
		::testing::ExitedWithCode(0), "");
}

TEST_F(MvuDeepChain, TakenBranchesFitASmallStack)
{
	EXPECT_EXIT(std::_Exit(CompileOnThread(kSmallestDefaultStack, TakenChain(500), 500, 1000)),
		::testing::ExitedWithCode(0), "");
}

TEST_F(MvuDeepChain, UnconditionalBranchesFitASmallStack)
{
	EXPECT_EXIT(std::_Exit(CompileOnThread(kSmallestDefaultStack, UnconditionalChain(650), 650, 650)),
		::testing::ExitedWithCode(0), "");
}

TEST_F(MvuDeepChain, AnAheadOfTimeRegionFitsASmallStack)
{
	EXPECT_EXIT(std::_Exit(CompileRegionOnThread(kSmallestDefaultStack, NotTakenChain(1000), 1000)),
		::testing::ExitedWithCode(0), "");
}

} // namespace recompiler_tests
