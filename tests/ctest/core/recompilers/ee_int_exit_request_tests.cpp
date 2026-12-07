// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// Cpu->ExitExecution on the EE interpreter. Hosts ask the CPU thread to leave
// Cpu->Execute() from other threads (a pause or a stop from the UI), and also
// when the CPU thread is not inside Execute() at all. The request is a flag
// that the interpreter takes in the event test after its next branch, as the
// recompiler takes its own at its next event test. The requesting thread
// returns at once.
//
// Each test runs in a child process: a request that jumps to the
// interpreter's exit point from another thread, or from outside Execute(),
// runs on a stack frame that is not its own and takes the process down.

#include "harness/EeRecTestHarness.h"

#include "R3000A.h"
#include "R5900.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <thread>
#include <vector>
#include <unistd.h>

using namespace recompiler_tests;
using namespace mips;

namespace {

constexpr u32 kProgramPc = RecompilerTestEnvironment::kProgramPc;

// The child's exit codes.
enum : int
{
	kPassed = 0,
	kLeftExecuteOnAnotherThread = 2,
	kRequestDidNotReturn = 3,
	kWrongGuestState = 4,
};

// A loop with no end of its own; v0 counts the instructions it has run
// before the branch, kLoopBody in each pass. The body is long so that the
// event test after the branch takes a small share of the time: a request made
// at a random moment then almost never lands inside it.
constexpr u32 kLoopBody = 1000;

void LoadEndlessLoop(EeRecTestHarness& h)
{
	std::vector<u32> program(kLoopBody, ADDIU(reg::v0, reg::v0, 1));
	program.push_back(BEQ(reg::zero, reg::zero, -static_cast<s16>(kLoopBody + 1)));
	program.push_back(NOP);
	h.LoadProgramNoTerm(program);
	cpuRegs.GPR.n.v0.UD[0] = 0;
	cpuRegs.pc = kProgramPc;
	cpuRegs.branch = 0;
	psxRegs.pc = RecompilerTestEnvironment::kParkingPc;
}

u64 LoopCount()
{
	return *static_cast<volatile u64*>(&cpuRegs.GPR.n.v0.UD[0]);
}

// The CPU thread runs the interpreter; a second thread asks it to stop once
// the loop is running, and asks again every millisecond until it has, as the
// Android pause and stop calls do. Every call must return to its caller.
int RequestFromAnotherThread()
{
	alarm(10); // a request that is never taken kills the child here

	EeRecTestHarness h;
	LoadEndlessLoop(h);

	const std::thread::id cpu_thread = std::this_thread::get_id();
	std::atomic<bool> cpu_left{false};
	std::atomic<int> requests_made{0};
	std::atomic<int> requests_returned{0};
	std::thread requester([&] {
		while (LoopCount() < 10 * kLoopBody)
			;
		while (!cpu_left.load(std::memory_order_acquire))
		{
			requests_made.fetch_add(1, std::memory_order_relaxed);
			intCpu.ExitExecution();
			requests_returned.fetch_add(1, std::memory_order_relaxed);
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
	});

	intCpu.Execute();

	if (std::this_thread::get_id() != cpu_thread)
		return kLeftExecuteOnAnotherThread;
	cpu_left.store(true, std::memory_order_release);
	requester.join();
	if (requests_returned.load() != requests_made.load())
		return kRequestDidNotReturn;
	if (LoopCount() < 10 * kLoopBody || cpuRegs.pc != kProgramPc || cpuRegs.branch != 0)
		return kWrongGuestState;
	return kPassed;
}

// A request made while the CPU thread is outside Execute() stays set, and the
// next Execute() takes it at its first event test, after one pass of the loop.
int RequestOutsideExecute()
{
	alarm(10);

	EeRecTestHarness h;
	LoadEndlessLoop(h);

	intCpu.ExitExecution();
	intCpu.Execute();

	if (LoopCount() != kLoopBody || cpuRegs.pc != kProgramPc || cpuRegs.branch != 0)
		return kWrongGuestState;
	return kPassed;
}

} // namespace

TEST(EeIntExitRequest, FromAnotherThreadLeavesExecuteOnTheCpuThread)
{
	GTEST_FLAG_SET(death_test_style, "threadsafe");
	EXPECT_EXIT(std::_Exit(RequestFromAnotherThread()), ::testing::ExitedWithCode(kPassed), "");
}

TEST(EeIntExitRequest, OutsideExecuteIsTakenAtTheFirstEventTest)
{
	GTEST_FLAG_SET(death_test_style, "threadsafe");
	EXPECT_EXIT(std::_Exit(RequestOutsideExecute()), ::testing::ExitedWithCode(kPassed), "");
}
