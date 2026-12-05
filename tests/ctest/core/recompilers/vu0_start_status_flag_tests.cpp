// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// A VU0 start (vu0ExecMicro) copies the STATUS register into the status-flag
// instances the program reads first. The recompiler keeps the instances
// denormalized (mVUallocSFLAGd's layout: sticky Z S in bits 3-4, current Z S
// in 11-12, current U O I D in 16-19, sticky U O I D in 22-25); the
// interpreter reads STATUS as it is. A program whose first instruction reads
// the status flag (FSAND) must see the same bits on both, and the sticky bits
// STATUS held at the start must still be in STATUS after the program.

#include "harness/EeRecTestHarness.h"
#include "harness/MicroVu0Scope.h"

#include "R5900.h"
#include "VU.h"
#include "VUmicro.h"

#include <cstring>
#include <vector>

#include <gtest/gtest.h>

namespace recompiler_tests {

namespace {

constexpr u32 kVuBase = 0x300;
constexpr u32 kLowerNop = 0x8000033Cu;

struct StatusSeen
{
	u32 first_read; // vi1 = STATUS & 0xFFF at the program's first pair
	u32 after; // STATUS after the program
};

// Starts `body` (its first pair is an FSAND into vi1) with STATUS = `status`
// and runs it to its end.
StatusSeen StartAndReadStatus(u32 status, bool micro, const std::vector<vu::VuOp>& body)
{
	EeRecTestHarness h;
	h.EnableVu0Capture();
	std::vector<vu::VuOp> prog = body;
	prog.push_back(vu::EBitNopPair());
	prog.push_back(vu::NopPair());
	for (size_t i = 0; i < prog.size(); i++)
	{
		std::memcpy(vuRegs[0].Micro + kVuBase + i * 8 + 0, &prog[i].lower, 4);
		std::memcpy(vuRegs[0].Micro + kVuBase + i * 8 + 4, &prog[i].upper, 4);
	}
	if (micro)
		CpuMicroVU0.Clear(kVuBase, static_cast<u32>(prog.size() * 8));
	vuRegs[0].VI[1].UL = 0;
	vuRegs[0].VI[REG_VPU_STAT].UL &= ~0xFFu;
	vuRegs[0].VI[REG_STATUS_FLAG].UL = status;
	vu0ExecMicro(kVuBase / 8);
	if (vuRegs[0].VI[REG_VPU_STAT].UL & 1)
		vu0Finish();
	return {vuRegs[0].VI[1].UL & 0xFFF, vuRegs[0].VI[REG_STATUS_FLAG].UL & 0xFFF};
}

std::vector<u32> StatusCases()
{
	// Every current and sticky bit, one at a time, then all of them.
	std::vector<u32> cases;
	for (u32 bit = 0; bit < 12; bit++)
		cases.push_back(1u << bit);
	cases.push_back(0xFFF);
	cases.push_back(0x041);
	return cases;
}

} // namespace

TEST(Vu0StartStatusFlag, FirstReadSeesStatusOnBothVuEngines)
{
	const std::vector<vu::VuOp> body = {vu::VuOp{vu::VFSAND_L(vu::vi::vi1, 0xFFF), vu::VNOP_U()}};
	for (u32 status : StatusCases())
	{
		SCOPED_TRACE(status);
		const StatusSeen interp = StartAndReadStatus(status, false, body);
		StatusSeen micro;
		{
			ScopedMicroVu0 vu0;
			micro = StartAndReadStatus(status, true, body);
		}
		EXPECT_EQ(interp.first_read, status) << "interpreter: FSAND reads STATUS as it was set";
		EXPECT_EQ(micro.first_read, interp.first_read) << "microVU: the start's status instances must hold STATUS";
	}
}

TEST(Vu0StartStatusFlag, StickyBitsSurviveAFlagSettingProgram)
{
	// VADD.x vf1 = vf0 + vf0 sets the current flags from its result and ORs
	// them into the sticky ones the start gave the program.
	const std::vector<vu::VuOp> body = {
		vu::VuOp{vu::VFSAND_L(vu::vi::vi1, 0xFFF), vu::VNOP_U()},
		vu::VuOp{kLowerNop, vu::VADD_U(0x8, 1, 0, 0)},
		vu::NopPair(),
		vu::NopPair(),
		vu::NopPair(),
		vu::NopPair(),
	};
	for (u32 status : StatusCases())
	{
		SCOPED_TRACE(status);
		const StatusSeen interp = StartAndReadStatus(status, false, body);
		StatusSeen micro;
		{
			ScopedMicroVu0 vu0;
			micro = StartAndReadStatus(status, true, body);
		}
		EXPECT_EQ(interp.after & status & 0xFC0, status & 0xFC0) << "interpreter: sticky bits set at the start stay set";
		EXPECT_EQ(micro.after, interp.after) << "microVU: STATUS after the program";
	}
}

} // namespace recompiler_tests
