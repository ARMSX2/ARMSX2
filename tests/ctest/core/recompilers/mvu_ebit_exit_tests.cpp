// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// The E-bit program end under MTVU.
//
// A VU1 microprogram that ends on the E bit has to count the end
// (VU_Thread::CountVU1End) on its way out, or the EE side never learns the
// program finished. The recompiler emits that count only when MTVU is on,
// and every other test in this suite runs with vuThread pinned off — where the
// count is not emitted at all and its absence changes no architectural state,
// so no JIT-vs-interp diff here can reach it. This runs a VU1 E-bit program
// with MTVU on and reads the count back, and again with MTVU off, where the
// same program must leave it alone. mtvu_end_tests checks what the EE does
// with the count.

#include "harness/RecompilerTestEnvironment.h"
#include "harness/VuTestHarness.h"
#include "harness/VuEncode.h"

#include "Config.h"
#include "MTVU.h"

#include <gtest/gtest.h>

#include <atomic>

namespace recompiler_tests {

using namespace vu;

namespace {

inline VuOp UpperOnly(u32 upper)
{
	return IBit(VuOp{VLitZero(), upper});
}

// Runs a two-pair VU1 program ending on the E bit and answers how many ends
// the JIT pass counted. The first run is what compiles the program; the
// count is taken after it so only the JIT's own pass is read back.
u32 EbitRunEnds(bool mtvu)
{
	const bool savedThread = EmuConfig.Speedhacks.vuThread;
	EmuConfig.Speedhacks.vuThread = mtvu;

	VuTestHarness h(1);
	h.SetVf(1, 1.5f, -2.25f, 3.0f, 0.0625f);
	h.SetVf(2, 4.0f, 0.5f, -1.0f, 8.0f);
	h.LoadProgram({
		UpperOnly(VADD_U(mask::xyzw, vf::vf4, vf::vf1, vf::vf2)),
		UpperOnly(bits::E | VMUL_U(mask::xyzw, vf::vf5, vf::vf1, vf::vf2)),
	});
	h.RunNoDiff();

	const u32 before = vu1Thread.m_ato_ends.load(std::memory_order_relaxed);
	h.RunJitPreserveBlockCache();
	const u32 counted = vu1Thread.m_ato_ends.load(std::memory_order_relaxed) - before;

	EmuConfig.Speedhacks.vuThread = savedThread;
	return counted;
}

} // namespace

TEST(MvuEbitExit, Vu1ProgramEndIsCounted)
{
	ASSERT_TRUE(RecompilerTestEnvironment::IsReady());

	const u32 withMtvu = EbitRunEnds(true);
	const u32 withoutMtvu = EbitRunEnds(false);

	EXPECT_EQ(withMtvu, 1u)
		<< "the E-bit end was not counted once: under MTVU the EE never learns "
		   "the microprogram finished.";

	// MTVU is the switch, and nothing else in the run counts an end — without
	// this arm a stray count anywhere would satisfy the one above.
	EXPECT_EQ(withoutMtvu, 0u) << "an E-bit end was counted with MTVU off.";
	EXPECT_EQ(vu1Thread.mtvuInterrupts.load(std::memory_order_relaxed) & VU_Thread::InterruptFlagVUEBit, 0u)
		<< "an E-bit end still raises the flag the EE tests on every event test.";
}

} // namespace recompiler_tests
