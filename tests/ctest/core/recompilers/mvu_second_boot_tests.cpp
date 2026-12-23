// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// A second VM boot in the same process, with MTVU on.
//
// VPU_STAT lives in vuState, which outlives the VM: the next boot's vuMemReset
// (SysMemory::Reset) zeroes it, but VM init runs ClearCPUExecutionCaches before
// SysMemory::Reset. So a VM stopped while VU1 was busy (bit 0x100) leaves the
// bit set for the next boot's cache clear.
//
// On Android every game runs in its own CPU thread session: CPUThreadShutdown
// shuts the recompilers down and releases the code memory, and the next boot
// maps it again, zero-filled, at the same address. Until VU1's own reset, the
// last step of the cache clear, microVU1 has no dispatcher, so nothing in the
// clear may run VU1 on the strength of the stale bit. The zero bytes decode as
// UDF: SIGILL at the start of the microVU1 code region (field reports, 2026-11).
//
// The first two tests run that sequence in a child process: session one leaves
// VU1 busy, the test environment is shut down the way CPUThreadShutdown does it
// (recompilers, then SysMemory::Release), and session two is brought up the way
// CPUThreadInitialize and VMManager::Initialize do it, calling the production
// VMManager::Internal::ClearCPUExecutionCaches before SysMemory::Reset. A
// signal guard turns a fault into a test failure and reports where in the
// microVU1 region it landed. The third test is a VU1 that really is mid-run
// when MTVU is switched on: vif1MtvuChanged finishes its program.
//
// The child is this binary run again (a threadsafe death test), not a forked
// copy of the process. CpuMicroVU1.Shutdown joins the VU1 thread, and a forked
// copy has no VU1 thread to join, so there the join can wait forever.

#include "harness/RecompilerTestEnvironment.h"
#include "harness/VuTestHarness.h"

#include "Config.h"
#include "MTVU.h"
#include "Memory.h"
#include "R3000A.h"
#include "R5900.h"
#include "VMManager.h"
#include "VU.h"
#include "VUmicro.h"

#include <cstring>
#include <gtest/gtest.h>

#if defined(__linux__)
#include <csetjmp>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#endif

namespace mvu_test_hooks
{
	void* GetResumeEntry(int vu_index);
} // namespace mvu_test_hooks

namespace mVUPersist
{
	void SetRecordingEnabled(bool enabled);
	bool IsRecordingEnabled();
} // namespace mVUPersist

namespace recompiler_tests {

using namespace vu;

namespace {

inline VuOp LowerOnly(u32 lower) { return VuOp{lower, VNOP_U()}; }

// Multi-block loop, so a starved dispatch breaks mid-program (same program as
// mvu_resume_dispatch_tests.cpp). vi5 counts iterations (ends at 4), vi2 gets
// 0x55 at the E-bit end.
void LoadLoopProgram(VuTestHarness& h)
{
	h.SetVfBits(1, 0x3F800000u, 0x3F800000u, 0x3F800000u, 0x3F800000u);
	h.SetVi(vi::vi5, 0);
	h.LoadProgram({
		LowerOnly(VIADDIU_L(vi::vi1, vi::vi0, 4)),
		VuOp{VIADDIU_L(vi::vi5, vi::vi5, 1),
			VADD_U(mask::xyzw, vf::vf1, vf::vf1, vf::vf0)},
		LowerOnly(VIADDI_L(vi::vi1, vi::vi1, -1)),
		LowerOnly(0),
		LowerOnly(0),
		LowerOnly(VIBNE_L(vi::vi1, vi::vi0, -5)),
		LowerOnly(VIADDIU_L(vi::vi4, vi::vi0, 0xAA)),
		EBit(LowerOnly(VIADDIU_L(vi::vi2, vi::vi0, 0x55))),
	});
}

// What vu1ExecMicro / VU_Thread::ExecuteVU leave behind: TPC set, VU1 busy.
void SeedVu1Dispatch(u32 start_pc_bytes)
{
	vuRegs[1].VI[REG_TPC].UL = start_pc_bytes / 8u;
	CpuMicroVU1.SetStartPC(start_pc_bytes);
	vuRegs[0].VI[REG_VPU_STAT].UL |= 0x100u;
	vuRegs[1].VI[REG_VPU_STAT].UL = vuRegs[0].VI[REG_VPU_STAT].UL;
}

bool Vu1Busy()
{
	return (vuRegs[0].VI[REG_VPU_STAT].UL & 0x100u) != 0;
}

class RecordingOffScope
{
	bool m_prev;

public:
	RecordingOffScope()
		: m_prev(mVUPersist::IsRecordingEnabled())
	{
		mVUPersist::SetRecordingEnabled(false);
	}
	~RecordingOffScope() { mVUPersist::SetRecordingEnabled(m_prev); }
};

#if defined(__linux__)
// Turns SIGILL / SIGSEGV / SIGBUS raised inside Run() into a return value, so
// the unfixed code fails the test instead of killing the test binary. The
// previous handlers (the fastmem fault handler among them) are put back.
class FaultGuard
{
public:
	struct Result
	{
		int signal = 0;
		uptr address = 0;
	};

	template <typename F>
	static Result Run(F&& fn)
	{
		struct sigaction sa = {};
		sa.sa_sigaction = &Handler;
		sa.sa_flags = SA_SIGINFO;
		sigemptyset(&sa.sa_mask);
		struct sigaction old_ill, old_segv, old_bus;
		sigaction(SIGILL, &sa, &old_ill);
		sigaction(SIGSEGV, &sa, &old_segv);
		sigaction(SIGBUS, &sa, &old_bus);

		s_signal = 0;
		s_address = 0;
		if (sigsetjmp(s_jmp, 1) == 0)
			fn();

		sigaction(SIGILL, &old_ill, nullptr);
		sigaction(SIGSEGV, &old_segv, nullptr);
		sigaction(SIGBUS, &old_bus, nullptr);
		return Result{s_signal, s_address};
	}

private:
	static void Handler(int sig, siginfo_t* info, void*)
	{
		s_signal = sig;
		s_address = reinterpret_cast<uptr>(info->si_addr);
		siglongjmp(s_jmp, 1);
	}

	static inline sigjmp_buf s_jmp;
	static inline volatile sig_atomic_t s_signal = 0;
	static inline volatile uptr s_address = 0;
};

// What the child says about a failed check goes to stderr: gtest prints a
// child's stderr when its exit code is not the expected one.
bool Check(bool ok, const char* failure)
{
	if (!ok)
		std::fprintf(stderr, "%s\n", failure);
	return ok;
}

// Session one: VU1's dispatcher generated under the session's MTVU setting, the
// loop program loaded and marked running. With parked_resume, a starved
// dispatch also breaks it at its first block, which parks a resume entry; the
// next Execute then enters through startFunctResume instead of startFunct.
bool LeaveVu1Busy(bool mtvu, bool parked_resume)
{
	EmuConfig.Speedhacks.vuThread = mtvu;
	CpuMicroVU1.Reset();

	VuTestHarness h(1);
	LoadLoopProgram(h);
	SeedVu1Dispatch(0);
	if (parked_resume)
	{
		CpuMicroVU1.Execute(0);
		if (!mvu_test_hooks::GetResumeEntry(1))
			return false;
	}
	return Vu1Busy();
}

// Session one, then the end of the CPU thread session the way
// CPUThreadShutdown does it, then a second session the way
// CPUThreadInitialize + VMManager::Initialize bring one up. Releasing and
// re-mapping the code memory leaves the rest of the generated code (the VIF
// unpackers, cached thunks) pointing at zeroes, so this runs in a child
// process. Returns the child's exit code.
int SecondBoot(bool mtvu_session_one, bool parked_resume)
{
	if (!Check(LeaveVu1Busy(mtvu_session_one, parked_resume), "precondition: session one must end with VU1 busy"))
		return EXIT_FAILURE;

	// The loop program as session one loaded it, for session two to run.
	u8 program[0x100];
	std::memcpy(program, vuRegs[1].Micro, sizeof(program));

	// CPUThreadShutdown: ShutdownCPUProviders, then SysMemory::Release.
	RecompilerTestEnvironment::Shutdown();
	if (!Check(Vu1Busy(), "precondition: VPU_STAT outlives the released VM memory"))
		return EXIT_FAILURE;

	// CPUThreadInitialize: SysMemory::Allocate, then InitializeCPUProviders.
	if (!Check(SysMemory::Allocate(), "SysMemory::Allocate failed for the second session"))
		return EXIT_FAILURE;
	recCpu.Reserve();
	psxRec.Reserve();
	CpuMicroVU0.Reserve();
	CpuMicroVU1.Reserve();

	// VMManager::Initialize with every recompiler and MTVU on:
	// UpdateCPUImplementations, ClearCPUExecutionCaches, SysMemory::Reset.
	EmuConfig.Speedhacks.vuThread = true;
	Cpu = &recCpu;
	psxCpu = &psxRec;
	CpuVU0 = &CpuMicroVU0;
	CpuVU1 = &CpuMicroVU1;
	const FaultGuard::Result fault = FaultGuard::Run([] { VMManager::Internal::ClearCPUExecutionCaches(); });
	if (fault.signal != 0)
	{
		std::fprintf(stderr,
			"the second boot's ClearCPUExecutionCaches faulted with signal %d at microVU1 code region +0x%zx (address 0x%zx)\n",
			fault.signal, fault.address - reinterpret_cast<uptr>(SysMemory::GetVU1Rec()), fault.address);
		return EXIT_FAILURE;
	}

	SysMemory::Reset();
	const bool busy_cleared = Check(!Vu1Busy(), "the stale VU1-busy bit must not survive the memory reset");

	// The new session's VU1 runs a program to its end. (On MTVU the end does
	// not clear VU0's busy bit; the VU_MTVU_BUSY event does, so read the
	// program's own results.)
	std::memcpy(vuRegs[1].Micro, program, sizeof(program));
	for (int i = 0; i < 4; i++)
		vuRegs[1].VF[1].UL[i] = 0x3F800000u;
	SeedVu1Dispatch(0);
	CpuMicroVU1.Execute(4096);
	const bool program_ran = Check((vuRegs[1].VI[vi::vi5].UL & 0xFFFFu) == 4u && (vuRegs[1].VI[vi::vi2].UL & 0xFFFFu) == 0x55u,
		"the second session's VU1 did not run a program to its end");
	return (busy_cleared && program_ran) ? EXIT_SUCCESS : EXIT_FAILURE;
}

#endif // __linux__

} // namespace

#if defined(__linux__)
// Session one on MTVU, VU1 marked busy (the MTVU busy window, Instant VU1 off),
// no resume parked: a dispatch enters at startFunct, the region's first byte.
// Unfixed, this faults at +0x0, the field reports' first address.
TEST(MvuSecondBoot, StaleMtvuBusyBitDoesNotCallIntoReleasedCode)
{
	ASSERT_TRUE(RecompilerTestEnvironment::IsReady());
	ASSERT_TRUE(EmuConfig.Cpu.Recompiler.EnableVU0 && EmuConfig.Cpu.Recompiler.EnableVU1);
	RecordingOffScope recording_off;
	GTEST_FLAG_SET(death_test_style, "threadsafe");
	EXPECT_EXIT(std::_Exit(SecondBoot(/*mtvu_session_one=*/true, /*parked_resume=*/false)),
		::testing::ExitedWithCode(EXIT_SUCCESS), "");
}

// Session one without MTVU, VU1 stopped mid-program on its cycle budget with a
// resume parked: a dispatch enters at startFunctResume. With MTVU off and the
// EE and VU1 FPCRs equal (the defaults) the dispatcher emits no FPCR switches,
// which puts startFunctResume at +0x1b4, the field reports' second address
// (+0x1cc when the dispatcher was built with MTVU on).
TEST(MvuSecondBoot, StaleParkedVu1ResumeDoesNotCallIntoReleasedCode)
{
	ASSERT_TRUE(RecompilerTestEnvironment::IsReady());
	ASSERT_TRUE(EmuConfig.Cpu.Recompiler.EnableVU0 && EmuConfig.Cpu.Recompiler.EnableVU1);
	RecordingOffScope recording_off;
	GTEST_FLAG_SET(death_test_style, "threadsafe");
	EXPECT_EXIT(std::_Exit(SecondBoot(/*mtvu_session_one=*/false, /*parked_resume=*/true)),
		::testing::ExitedWithCode(EXIT_SUCCESS), "");
}

#endif // __linux__

// A VU1 program mid-run without MTVU, then MTVU switched on. A settings change
// calls vif1MtvuChanged before it clears the code caches, and that runs the
// program to its end.
TEST(MvuSecondBoot, MtvuSwitchedOnMidProgramStillFinishesVu1)
{
	ASSERT_TRUE(RecompilerTestEnvironment::IsReady());
	RecordingOffScope recording_off;
	BaseVUmicroCPU* const prev_vu1 = CpuVU1;
	CpuVU1 = &CpuMicroVU1;

	EmuConfig.Speedhacks.vuThread = false;
	CpuMicroVU1.Reset();
	VuTestHarness h(1);
	LoadLoopProgram(h);
	SeedVu1Dispatch(0);
	CpuMicroVU1.Execute(1);
	ASSERT_TRUE(Vu1Busy()) << "precondition: the starved dispatch must break mid-program";
	ASSERT_NE(vuRegs[1].VI[vi::vi5].UL & 0xFFFFu, 4u) << "precondition: the loop has not finished";

	EmuConfig.Speedhacks.vuThread = true;
	vif1MtvuChanged(/*was_mtvu=*/false);
	EXPECT_FALSE(Vu1Busy());
	EXPECT_EQ(vuRegs[1].VI[vi::vi5].UL & 0xFFFFu, 4u) << "the switch did not finish the running VU1 program";
	EXPECT_EQ(vuRegs[1].VI[vi::vi2].UL & 0xFFFFu, 0x55u);

	// With VU1 idle there is nothing to finish: the program must not run again.
	vuRegs[1].VI[REG_TPC].UL = 0;
	vuRegs[1].VI[vi::vi2].UL = 0;
	vif1MtvuChanged(/*was_mtvu=*/false);
	EXPECT_EQ(vuRegs[1].VI[vi::vi2].UL & 0xFFFFu, 0u) << "the switch ran an idle VU1";

	// A program that never ends is stopped: with MTVU on nothing else clears busy, and VIF1 would wait for good.
	EmuConfig.Speedhacks.vuThread = false;
	h.LoadProgram({LowerOnly(VIBEQ_L(vi::vi0, vi::vi0, -1)), NopPair(), EBitNopPair()});
	CpuMicroVU1.Reset();
	SeedVu1Dispatch(0);
	CpuMicroVU1.Execute(1);
	EXPECT_TRUE(Vu1Busy()) << "precondition: the loop must still run";
	EmuConfig.Speedhacks.vuThread = true;
	vif1MtvuChanged(/*was_mtvu=*/false);
	EXPECT_FALSE(Vu1Busy()) << "the switch left VU1 busy";

	vu1Thread.WaitVU();
	EmuConfig.Speedhacks.vuThread = false;
	CpuMicroVU0.Reset();
	CpuMicroVU1.Reset();
	CpuVU1 = prev_vu1;
}

} // namespace recompiler_tests
