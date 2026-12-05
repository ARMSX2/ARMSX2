// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// Guest call and return shapes the recompiler's return prediction must get
// right whatever its mechanism: links rewritten in a delay slot, branch-and-
// link on a register and in its likely form, a call to its own return
// address, a SYSCALL in a delay slot, code in kseg0, a return straight past
// several frames, a recursion deep enough to overflow any prediction store,
// and two guest threads switched by the kernel. Each runs against the
// interpreter with the harness's default event spacing.

#include "harness/EeRecTestHarness.h"

#include "R5900.h"

#include <gtest/gtest.h>

using namespace recompiler_tests;
using namespace mips;
using namespace mips::ee;

namespace
{
constexpr u32 kProgramPc = RecompilerTestEnvironment::kProgramPc;
constexpr u32 kPark = RecompilerTestEnvironment::kParkingPc;
constexpr u32 kFuncA = kProgramPc + 0x100;
constexpr u32 kFuncC = kProgramPc + 0x300;
constexpr u32 kThread2 = kProgramPc + 0x400;
constexpr u32 kVector = 0x80000180;
constexpr u32 kCp0Epc = 14;

u16 Hi(u32 v) { return static_cast<u16>(v >> 16); }
u16 Lo(u32 v) { return static_cast<u16>(v & 0xFFFF); }

void WriteWords(EeRecTestHarness& h, u32 addr, const std::vector<u32>& words)
{
	for (size_t i = 0; i < words.size(); i++)
		h.WriteU32(addr + static_cast<u32>(i * 4), words[i]);
}

// A kernel handler at the common exception vector; the environment's
// `jr ra; nop` is put back afterwards.
class KernelHandler
{
public:
	KernelHandler(EeRecTestHarness& h, const std::vector<u32>& words)
		: h_(h)
		, size_(words.size())
	{
		WriteWords(h_, kVector, words);
	}
	~KernelHandler()
	{
		h_.WriteU32(kVector + 0, JR(reg::ra));
		h_.WriteU32(kVector + 4, NOP);
		for (size_t i = 2; i < size_; i++)
			h_.WriteU32(kVector + static_cast<u32>(i * 4), NOP);
	}

private:
	EeRecTestHarness& h_;
	size_t size_;
};
} // namespace

// JAL's delay slot moves $ra on by 8: A returns past main+8.
TEST(EeRecCallReturnShapes, JalWhoseDelaySlotWritesRa)
{
	EeRecTestHarness h;
	h.LoadProgramNoTerm({
		JAL(kFuncA),
		ADDIU(reg::ra, reg::ra, 8),
		ADDIU(reg::v1, reg::zero, 7), // skipped
		ADDIU(reg::v1, reg::v1, 2), // skipped
		ADDIU(reg::v0, reg::v0, 1),
		J(kPark),
		NOP,
	});
	WriteWords(h, kFuncA, {ADDIU(reg::v0, reg::v0, 10), JR(reg::ra), NOP});
	h.Run();
	h.ExpectGpr64(reg::v0, 11ull);
	h.ExpectGpr64(reg::v1, 0ull);
}

TEST(EeRecCallReturnShapes, JalrWhoseDelaySlotWritesRa)
{
	EeRecTestHarness h;
	h.SetGpr64(reg::t0, kFuncA);
	h.LoadProgramNoTerm({
		JALR(reg::ra, reg::t0),
		ADDIU(reg::ra, reg::ra, 8),
		ADDIU(reg::v1, reg::zero, 7), // skipped
		ADDIU(reg::v1, reg::v1, 2), // skipped
		ADDIU(reg::v0, reg::v0, 1),
		J(kPark),
		NOP,
	});
	WriteWords(h, kFuncA, {ADDIU(reg::v0, reg::v0, 10), JR(reg::ra), NOP});
	h.Run();
	h.ExpectGpr64(reg::v0, 11ull);
	h.ExpectGpr64(reg::v1, 0ull);
}

// BLTZAL not taken and BGEZAL taken on a register, each with a delay slot
// the recompiler can hoist ahead of the branch.
TEST(EeRecCallReturnShapes, BranchAndLinkOnARegister)
{
	EeRecTestHarness h;
	h.SetGpr64(reg::t0, 5);
	h.LoadProgramNoTerm({
		BLTZAL(reg::t0, 0x7F),
		ADDIU(reg::v1, reg::v1, 1),
		BGEZAL(reg::t0, (kFuncA - (kProgramPc + 12)) / 4),
		ADDIU(reg::v1, reg::v1, 2),
		ADDIU(reg::v1, reg::v1, 4),
		J(kPark),
		NOP,
	});
	WriteWords(h, kFuncA, {ADDIU(reg::v0, reg::v0, 10), JR(reg::ra), NOP});
	h.Run();
	h.ExpectGpr64(reg::v0, 10ull);
	h.ExpectGpr64(reg::v1, 7ull);
}

TEST(EeRecCallReturnShapes, BranchAndLinkLikely)
{
	EeRecTestHarness h;
	h.SetGpr64(reg::t0, 5);
	h.LoadProgramNoTerm({
		BLTZALL(reg::t0, 0x7F), // not taken: its slot is skipped
		ADDIU(reg::v1, reg::v1, 100),
		BGEZALL(reg::t0, (kFuncA - (kProgramPc + 12)) / 4),
		ADDIU(reg::v1, reg::v1, 1),
		ADDIU(reg::v1, reg::v1, 4),
		J(kPark),
		NOP,
	});
	WriteWords(h, kFuncA, {ADDIU(reg::v0, reg::v0, 10), JR(reg::ra), NOP});
	h.Run();
	h.ExpectGpr64(reg::v0, 10ull);
	h.ExpectGpr64(reg::v1, 5ull);
}

// A branch-and-link and a JAL whose target is their own return address, to
// read the pc, in a loop.
TEST(EeRecCallReturnShapes, CallToItsOwnReturnAddress)
{
	EeRecTestHarness h;
	h.LoadProgramNoTerm({
		ADDIU(reg::s0, reg::zero, 5),
		BGEZAL(reg::zero, 1),
		NOP,
		JAL(kProgramPc + 20),
		NOP,
		ADDIU(reg::s0, reg::s0, -1),
		BNE(reg::s0, reg::zero, -6),
		NOP,
		J(kPark),
		NOP,
	});
	h.Run();
	h.ExpectGpr64(reg::s0, 0ull);
	h.ExpectGpr64(reg::ra, static_cast<u64>(kProgramPc + 20));
}

TEST(EeRecCallReturnShapes, SyscallInADelaySlot)
{
	EeRecTestHarness h;
	h.EnableCop0();
	KernelHandler kernel(h, {MTC0(reg::k1, kCp0Epc), NOP, ERET});
	const u32 resume = kProgramPc + 0x40;
	h.SetGpr64(reg::v1, 0x2F);
	h.SetGpr64(reg::k1, resume);
	h.LoadProgramNoTerm({BEQ(reg::zero, reg::zero, 3), SYSCALL_()});
	WriteWords(h, resume, {ADDIU(reg::v0, reg::v0, 5), J(kPark), NOP});
	h.Run();
	h.ExpectGpr64(reg::v0, 5ull);
}

TEST(EeRecCallReturnShapes, CallAndReturnInKseg0)
{
	EeRecTestHarness h;
	constexpr u32 k = 0x80000000u | (kProgramPc + 0x500);
	h.SetGpr64(reg::t0, static_cast<u64>(static_cast<s64>(static_cast<s32>(k))));
	h.SetGpr64(reg::t1, kPark);
	h.LoadProgramNoTerm({JR(reg::t0), NOP});
	WriteWords(h, k, {JAL(k + 0x40), NOP, ADDIU(reg::v1, reg::zero, 9), JR(reg::t1), NOP});
	WriteWords(h, k + 0x40, {LUI(reg::ra, Hi(k + 8)), ORI(reg::ra, reg::ra, Lo(k + 8)), JR(reg::ra), NOP});
	h.Run();
	h.ExpectGpr64(reg::v1, 9ull);
}

// main calls F, which recurses ten levels and then returns straight to
// main's return pc.
TEST(EeRecCallReturnShapes, ReturnPastTenFrames)
{
	EeRecTestHarness h;
	h.SetGpr64(reg::a0, 10);
	h.SetGpr64(reg::t3, kProgramPc + 8);
	h.LoadProgramNoTerm({JAL(kFuncA), NOP, ADDIU(reg::v1, reg::zero, 9), J(kPark), NOP});
	WriteWords(h, kFuncA, {
		ADDIU(reg::a0, reg::a0, -1),
		BEQ(reg::a0, reg::zero, 3),
		NOP,
		JAL(kFuncA),
		NOP,
		OR(reg::ra, reg::t3, reg::zero),
		JR(reg::ra),
		NOP,
	});
	h.Run();
	h.ExpectGpr64(reg::v1, 9ull);
}

// A recursion 5,000 calls deep that returns level by level.
TEST(EeRecCallReturnShapes, DeepRecursion)
{
	constexpr u32 kLevels = 5000;
	EeRecTestHarness h;
	h.SetBudget(1 << 20, 256 * 1024);
	h.SetGpr64(reg::sp, 0x00180000);
	h.SetGpr64(reg::a0, kLevels);
	h.LoadProgramNoTerm({JAL(kFuncA), NOP, ADDIU(reg::v1, reg::zero, 9), J(kPark), NOP});
	WriteWords(h, kFuncA, {
		ADDIU(reg::sp, reg::sp, -16),
		SD(reg::ra, 0, reg::sp),
		ADDIU(reg::a0, reg::a0, -1),
		BEQ(reg::a0, reg::zero, 3),
		NOP,
		JAL(kFuncA),
		NOP,
		LD(reg::ra, 0, reg::sp),
		ADDIU(reg::v0, reg::v0, 1),
		JR(reg::ra),
		ADDIU(reg::sp, reg::sp, 16),
	});
	h.Run();
	h.ExpectGpr64(reg::v0, kLevels);
	h.ExpectGpr64(reg::v1, 9ull);
	h.ExpectGpr64(reg::sp, 0x00180000ull);
}

// Thread 1 switches to thread 2 from inside a call through a SYSCALL whose
// kernel handler ERETs to $k1; thread 2 calls, returns and switches back.
TEST(EeRecCallReturnShapes, GuestThreadSwitchThroughTheKernel)
{
	EeRecTestHarness h;
	h.EnableCop0();
	KernelHandler kernel(h, {MTC0(reg::k1, kCp0Epc), NOP, ERET});
	const u32 a_resume = kFuncA + 12;
	h.SetGpr64(reg::v1, 0x2F);
	h.LoadProgramNoTerm({JAL(kFuncA), NOP, ADDIU(reg::s3, reg::s3, 1), J(kPark), NOP});
	WriteWords(h, kFuncA, {
		LUI(reg::k1, Hi(kThread2)),
		ORI(reg::k1, reg::k1, Lo(kThread2)),
		SYSCALL_(),
		ADDIU(reg::s4, reg::zero, 4),
		JR(reg::ra),
		NOP,
	});
	WriteWords(h, kThread2, {
		OR(reg::t9, reg::ra, reg::zero),
		JAL(kFuncC),
		NOP,
		ADDIU(reg::s5, reg::zero, 5),
		OR(reg::ra, reg::t9, reg::zero),
		LUI(reg::k1, Hi(a_resume)),
		ORI(reg::k1, reg::k1, Lo(a_resume)),
		SYSCALL_(),
		NOP,
		J(kPark),
		NOP,
	});
	WriteWords(h, kFuncC, {ADDIU(reg::s6, reg::zero, 6), JR(reg::ra), NOP});
	h.Run();
	h.ExpectGpr64(reg::s6, 6ull);
	h.ExpectGpr64(reg::s5, 5ull);
	h.ExpectGpr64(reg::s4, 4ull);
	h.ExpectGpr64(reg::s3, 1ull);
}
