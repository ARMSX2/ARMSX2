// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// Moves between the IOP's registers and the GTE, the PS1's geometry
// coprocessor. The recompiler calls the interpreter's functions for them, so
// what it knows about a register at compile time has to follow the call.

#include "harness/JitTestHarness.h"

#include <gtest/gtest.h>

using namespace recompiler_tests;
using namespace mips;

namespace
{
	constexpr u32 kGteData = 6; // RGBC, a plain 32-bit data register.
	constexpr u32 kGteControl = 5; // TRX
	constexpr u32 kValue = 0x00C0FFEEu;
} // namespace

TEST(IopGte, MoveFromReplacesAConstant)
{
	struct Move
	{
		const char* name;
		u32 to, from;
	};
	for (const Move& move : {Move{"MFC2", ee::MTC2(reg::a0, kGteData), ee::MFC2(reg::v0, kGteData)},
			 Move{"CFC2", ee::CTC2(reg::a0, kGteControl), ee::CFC2(reg::v0, kGteControl)}})
	{
		SCOPED_TRACE(move.name);
		JitTestHarness h;
		h.SetGpr(reg::a0, kValue);
		h.LoadProgram({
			move.to,
			LUI(reg::v0, 0x1234),
			move.from,
			ADDU(reg::v1, reg::v0, reg::zero),
		});
		h.Run();
		EXPECT_EQ(h.GetGprJit(reg::v0), kValue);
		EXPECT_EQ(h.GetGprJit(reg::v1), kValue);
	}
}

// A constant is in memory by the time the interpreter's function reads it.
TEST(IopGte, MoveToTakesAConstant)
{
	JitTestHarness h;
	h.LoadProgram({
		LUI(reg::v0, 0x1234),
		ee::MTC2(reg::v0, kGteData),
		ADDU(reg::v1, reg::v0, reg::zero),
		ee::MFC2(reg::a1, kGteData),
	});
	h.Run();
	EXPECT_EQ(h.GetGprJit(reg::v1), 0x12340000u);
	EXPECT_EQ(h.GetGprJit(reg::a1), 0x12340000u);
}

TEST(IopGte, MoveFromToZeroWritesNothing)
{
	JitTestHarness h;
	h.SetGpr(reg::a0, kValue);
	h.LoadProgram({
		ee::MTC2(reg::a0, kGteData),
		ee::MFC2(reg::zero, kGteData),
		ADDIU(reg::v0, reg::zero, 5),
	});
	h.Run();
	EXPECT_EQ(h.GetGprJit(reg::v0), 5u);
}
