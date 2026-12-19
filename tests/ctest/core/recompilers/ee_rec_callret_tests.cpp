// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// Call pairs on the host stack. A guest call (JAL, JALR with rd $ra, a taken
// BxxAL, SYSCALL) pushes {return pc, host landing} on the EE thread's stack
// and transfers with BL; JR $ra and ERET pop the top pair and RET to its
// landing when its key is the target, and otherwise go to ReturnMiss, which
// may cut the stack back to a deeper pair.
//
// Two things are checked: guest behaviour against the interpreter, and the
// depth of the pair stack. The depth is read at event tests: the harness
// event hook runs at a fixed distance below the stack pointer the recompiled
// code had when it entered the event stub, so the hook's frame address,
// against the stack's base, gives the number of pairs on the stack.
//
// Most tests run twice: with every block tail an event test (every return
// then reaches its target through the dispatcher, and the stack is sampled
// everywhere) and with event tests 4096 cycles apart, where returns take
// their landings and ReturnMiss runs as in a game.

#include "harness/EeRecTestHarness.h"

#include "Config.h"
#include "R5900.h"
#include "arm64/iR5900-arm64.h"
#include "ee_divtrace.h"

#include <gtest/gtest.h>

#include "fmt/format.h"

#include <algorithm>
#include <string>
#include <vector>

using namespace recompiler_tests;
using namespace mips;
using namespace mips::ee;

extern void (*g_eeHarnessEventTestHook)();
extern void recEeSetHarnessEventSpacing(u32 cycles);
extern void recEeRequestCodeReset();
extern void recEeResetAtNextCompile();
extern s32 recEeExecuteBlock(s32 cycles, u32 park_pc);
extern void recEeReturnMissCounts(u64* jr_misses, u64* eret_misses, u64* found_below, u64* deepest_reset_bytes);
extern void recEeResetReturnMissCounts();

namespace
{
constexpr u32 kProgramPc = RecompilerTestEnvironment::kProgramPc;
constexpr u32 kPark = RecompilerTestEnvironment::kParkingPc;

constexpr u32 kFuncA = kProgramPc + 0x100;
constexpr u32 kFuncB = kProgramPc + 0x200;
constexpr u32 kFuncC = kProgramPc + 0x300;
constexpr u32 kThread2 = kProgramPc + 0x400;
constexpr u32 kVector = 0x80000180;
constexpr u32 kCp0Epc = 14;
constexpr u32 kPairBytes = 16;
constexpr u32 kDepthBoundPairs = 16 * 1024 / kPairBytes;

// Harness event spacing: an event test at every block tail, or one every
// 4096 guest cycles.
constexpr u32 kEveryTail = 1;
constexpr u32 kSparse = 4096;

u16 Hi(u32 v) { return static_cast<u16>(v >> 16); }
u16 Lo(u32 v) { return static_cast<u16>(v & 0xFFFF); }

// ---- Pair stack depth at event tests ----

struct Sample
{
	u32 pc;
	s64 raw; // stack base minus the hook's frame address
};

std::vector<Sample> s_samples;
void (*s_action)() = nullptr;
u32 s_actionPc = 0;

void RecordHostStack()
{
	const s64 raw = static_cast<s64>(_cpuRegistersPack.eeHostStackBase) -
		static_cast<s64>(reinterpret_cast<uptr>(__builtin_frame_address(0)));
	s_samples.push_back({cpuRegs.pc, raw});
	if (s_action && cpuRegs.pc == s_actionPc)
	{
		void (*action)() = s_action;
		s_action = nullptr;
		action();
	}
}

// The hook's distance below the stack pointer, measured on an empty stack.
s64 s_emptyRaw = -1;

s64 EmptyRaw()
{
	if (s_emptyRaw >= 0)
		return s_emptyRaw;
	EeRecTestHarness h;
	h.LoadProgramNoTerm({
		BEQ(reg::zero, reg::zero, 1),
		NOP,
		J(kPark),
		NOP,
	});
	s_samples.clear();
	g_eeHarnessEventTestHook = RecordHostStack;
	h.RunJitNoDiff();
	g_eeHarnessEventTestHook = nullptr;
	EXPECT_FALSE(s_samples.empty());
	s_emptyRaw = s_samples.empty() ? 0 : s_samples.front().raw;
	return s_emptyRaw;
}

// Pairs on the stack at sample i. Negative: the stack pointer was above the
// base.
s64 Depth(const Sample& s)
{
	const s64 d = s.raw - EmptyRaw();
	EXPECT_EQ(d % kPairBytes, 0) << "pc 0x" << std::hex << s.pc;
	return d / static_cast<s64>(kPairBytes);
}

s64 MinDepth()
{
	s64 m = INT64_MAX;
	for (const Sample& s : s_samples)
		m = std::min(m, Depth(s));
	return m;
}

s64 MaxDepth()
{
	s64 m = INT64_MIN;
	for (const Sample& s : s_samples)
		m = std::max(m, Depth(s));
	return m;
}

s64 FinalDepth()
{
	EXPECT_FALSE(s_samples.empty());
	return s_samples.empty() ? -1 : Depth(s_samples.back());
}

// Hooks the sampler and sets the event spacing for one test.
// What the ReturnMiss stubs and the event stub's reset path saw since the
// last PairWatch: a return that takes its pair never reaches ReturnMiss.
struct Misses
{
	u64 jr = 0, eret = 0, found = 0, deepest_reset = 0;
};

Misses CountMisses()
{
	Misses m;
	recEeReturnMissCounts(&m.jr, &m.eret, &m.found, &m.deepest_reset);
	return m;
}

void ExpectMisses(u64 jr, u64 eret, u64 found)
{
	const Misses m = CountMisses();
	EXPECT_EQ(m.jr, jr) << "JR $ra misses";
	EXPECT_EQ(m.eret, eret) << "ERET misses";
	EXPECT_EQ(m.found, found) << "misses that found their pair further down";
}

class PairWatch
{
public:
	explicit PairWatch(u32 spacing)
	{
		EmptyRaw();
		recEeResetReturnMissCounts();
		s_samples.clear();
		s_action = nullptr;
		g_eeHarnessEventTestHook = RecordHostStack;
		recEeSetHarnessEventSpacing(spacing);
	}
	~PairWatch()
	{
		if (::testing::Test::HasFailure())
		{
			std::string trace;
			for (const Sample& s : s_samples)
				trace += fmt::format(" {:x}:{}", s.pc, (s.raw - s_emptyRaw) / static_cast<s64>(kPairBytes));
			ADD_FAILURE() << "event tests (pc:depth):" << trace;
		}
		g_eeHarnessEventTestHook = nullptr;
		recEeSetHarnessEventSpacing(0); // the harness's own default
		s_action = nullptr;
	}
};

// Installs a kernel handler at the common exception vector and puts the
// environment's `jr ra; nop` back afterwards.
class KernelHandler
{
public:
	KernelHandler(EeRecTestHarness& h, const std::vector<u32>& words)
		: h_(h)
		, size_(words.size())
	{
		for (size_t i = 0; i < words.size(); i++)
			h_.WriteU32(kVector + static_cast<u32>(i * 4), words[i]);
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

void WriteWords(EeRecTestHarness& h, u32 addr, const std::vector<u32>& words)
{
	for (size_t i = 0; i < words.size(); i++)
		h.WriteU32(addr + static_cast<u32>(i * 4), words[i]);
}

const char* SpacingName(const ::testing::TestParamInfo<u32>& info)
{
	return info.param == kEveryTail ? "EveryTail" : "Sparse";
}

class EeRecCallPairs : public ::testing::TestWithParam<u32>
{
protected:
	bool Sparse() const { return GetParam() != kEveryTail; }
	// With an event test at every block tail every return reaches its target
	// through the dispatcher and never compares; misses are counted only when
	// returns run as in a game.
	void ExpectMissesIfSparse(u64 jr, u64 eret, u64 found) const
	{
		if (Sparse())
			ExpectMisses(jr, eret, found);
	}
};

} // namespace

INSTANTIATE_TEST_SUITE_P(Events, EeRecCallPairs, ::testing::Values(kEveryTail, kSparse), SpacingName);

TEST_P(EeRecCallPairs, JalRoundTrip)
{
	PairWatch watch(GetParam());
	EeRecTestHarness h;
	h.LoadProgramNoTerm({
		ADDIU(reg::v0, reg::zero, 1),
		JAL(kFuncA),
		NOP,
		ADDIU(reg::v1, reg::zero, 9),
		J(kPark),
		NOP,
	});
	WriteWords(h, kFuncA, {ADDIU(reg::v0, reg::v0, 10), JR(reg::ra), NOP});
	h.Run();
	h.ExpectGpr64(reg::v0, 11ull);
	h.ExpectGpr64(reg::v1, 9ull);
	EXPECT_EQ(FinalDepth(), 0);
	EXPECT_GE(MinDepth(), 0);
	ExpectMissesIfSparse(0, 0, 0);
}

// The delay slot of a JAL may itself write $ra. The pair's key must still be
// the return pc its landing is linked to, not what $ra holds after the slot.
// The first pass jumps straight to main+16 so that block is compiled and the
// landing links to it; the second pass calls A, whose return goes to $ra =
// main+24 and must not take the pair (its landing would run main+16).
TEST_P(EeRecCallPairs, JalWhoseDelaySlotWritesRa)
{
	PairWatch watch(GetParam());
	EeRecTestHarness h;
	h.LoadProgramNoTerm({
		BEQ(reg::s1, reg::zero, 3), // first pass: -> main+16
		NOP,
		JAL(kFuncA), // main+8
		ADDIU(reg::ra, reg::ra, 8), // $ra = main+24
		ADDIU(reg::v1, reg::v1, 7), // main+16: the landing's block
		ADDIU(reg::v1, reg::v1, 2),
		ADDIU(reg::v0, reg::v0, 1), // main+24
		J(kPark),
		NOP,
	});
	WriteWords(h, kFuncA, {ADDIU(reg::v0, reg::v0, 10), JR(reg::ra), NOP});
	h.Run();
	h.ExpectGpr64(reg::v1, 9ull);
	h.ExpectGpr64(reg::v0, 1ull);

	h.SetGpr64(reg::s1, 1);
	h.SetGpr64(reg::v0, 0);
	h.SetGpr64(reg::v1, 0);
	h.Run(EeRecTestHarness::RunMode::PreserveCache);
	h.ExpectGpr64(reg::v0, 11ull);
	h.ExpectGpr64(reg::v1, 0ull);
	EXPECT_GE(MinDepth(), 0);
	EXPECT_EQ(FinalDepth(), 0); // the missed pair is dropped
	ExpectMissesIfSparse(1, 0, 0); // A's return goes past main+8: its pair must not match
}

// The pair a call pushes holds the return pc and a landing in code memory.
TEST(EeRecCallPairsStack, CallPushesReturnPcAndLanding)
{
	PairWatch watch(kEveryTail);
	EeRecTestHarness h;
	h.LoadProgramNoTerm({
		JAL(kFuncA),
		NOP,
		J(kPark),
		NOP,
	});
	WriteWords(h, kFuncA, {BEQ(reg::zero, reg::zero, 1), NOP, JR(reg::ra), NOP});
	struct Seen
	{
		bool set = false;
		u64 key = 0, landing = 0;
	};
	static Seen seen;
	seen = {};
	s_actionPc = kFuncA + 8;
	s_action = [] {
		const u64* pair = reinterpret_cast<const u64*>(_cpuRegistersPack.eeHostStackBase - kPairBytes);
		seen = {true, pair[0], pair[1]};
	};
	h.Run();
	ASSERT_TRUE(seen.set);
	EXPECT_EQ(static_cast<u32>(seen.key), kProgramPc + 8);
	EXPECT_NE(seen.landing, 0ull);
	EXPECT_EQ(MaxDepth(), 1);
	EXPECT_EQ(FinalDepth(), 0);
}

TEST_P(EeRecCallPairs, NestedCallsPopInOrder)
{
	PairWatch watch(GetParam());
	EeRecTestHarness h;
	h.LoadProgramNoTerm({
		ADDIU(reg::v0, reg::zero, 1),
		JAL(kFuncA),
		NOP,
		ADDIU(reg::v1, reg::zero, 9),
		J(kPark),
		NOP,
	});
	WriteWords(h, kFuncA, {
		OR(reg::t3, reg::ra, reg::zero), // save ra
		JAL(kFuncB),
		NOP,
		OR(reg::ra, reg::t3, reg::zero), // restore ra
		JR(reg::ra),
		ADDIU(reg::v0, reg::v0, 10),
	});
	WriteWords(h, kFuncB, {JR(reg::ra), ADDIU(reg::v0, reg::v0, 100)});
	h.Run();
	h.ExpectGpr64(reg::v0, 111ull);
	h.ExpectGpr64(reg::v1, 9ull);
	EXPECT_EQ(FinalDepth(), 0);
	EXPECT_GE(MinDepth(), 0);
	ExpectMissesIfSparse(0, 0, 0);
}

// A clobbers $ra with the parking address: the top pair's key (main+12) no
// longer matches and nothing below it does, so the return misses and must
// still land at park — main's post-call code must not run.
TEST_P(EeRecCallPairs, MismatchedReturnMisses)
{
	PairWatch watch(GetParam());
	EeRecTestHarness h;
	h.LoadProgramNoTerm({
		JAL(kFuncA),
		NOP,
		ADDIU(reg::v1, reg::zero, 7), // reached only if A "returned" here
		J(kPark),
		NOP,
	});
	WriteWords(h, kFuncA, {
		LUI(reg::ra, Hi(kPark)),
		ORI(reg::ra, reg::ra, Lo(kPark)),
		JR(reg::ra),
		NOP,
	});
	h.Run();
	h.ExpectGpr64(reg::v1, 0ull);
	EXPECT_EQ(FinalDepth(), 0); // a JR miss that finds nothing drops the top pair
	EXPECT_GE(MinDepth(), 0);
	ExpectMissesIfSparse(1, 0, 0);
}

// B returns straight to main's return pc, past A (a longjmp, or the BIOS's
// handler trampoline). With returns taking their pairs, ReturnMiss finds
// main's pair one level down and cuts the stack back to it.
TEST_P(EeRecCallPairs, ReturnPastAFrameCutsBackToTheDeeperPair)
{
	PairWatch watch(GetParam());
	EeRecTestHarness h;
	h.LoadProgramNoTerm({
		JAL(kFuncA),
		NOP,
		ADDIU(reg::v1, reg::zero, 9),
		J(kPark),
		NOP,
	});
	WriteWords(h, kFuncA, {
		OR(reg::t3, reg::ra, reg::zero),
		JAL(kFuncB),
		NOP,
		ADDIU(reg::v1, reg::zero, 99), // A's continuation: never runs
		J(kPark),
		NOP,
	});
	WriteWords(h, kFuncB, {OR(reg::ra, reg::t3, reg::zero), JR(reg::ra), NOP});
	h.Run();
	h.ExpectGpr64(reg::v1, 9ull);
	EXPECT_GE(MinDepth(), 0);
	if (Sparse())
		EXPECT_EQ(FinalDepth(), 0);
	else
		EXPECT_LE(FinalDepth(), 1); // B's pop met an event: main's pair is left
	ExpectMissesIfSparse(1, 0, 1);
}

TEST_P(EeRecCallPairs, Bc1tSlotClearsCondition)
{
	PairWatch watch(GetParam());
	for (const u32 slot : {C_F_S(0, 0), CTC1(reg::zero, 31)})
	{
		SCOPED_TRACE(slot);
		EeRecTestHarness h;
		h.EnableCop1();
		h.SetFcr31(1u << 23);
		h.LoadProgramNoTerm({
			BC1T(2),
			slot,
			ADDIU(reg::v0, reg::zero, 1),
			J(kPark),
			NOP,
		});
		h.Run();
		h.ExpectGpr64(reg::v0, 0);
	}
}

TEST_P(EeRecCallPairs, JalrSlotOverwritesLink)
{
	PairWatch watch(GetParam());
	EeRecTestHarness h;
	h.SetGpr64(reg::t0, kFuncA);
	h.SetGpr64(reg::a0, 17);
	h.SetGpr64(reg::a1, 25);
	h.LoadProgramNoTerm({JALR(reg::ra, reg::t0), ADDU(reg::ra, reg::a0, reg::a1)});
	WriteWords(h, kFuncA, {ADDIU(reg::v0, reg::zero, 1), J(kPark), NOP});
	h.Run();
	h.ExpectGpr64(reg::v0, 1);
	h.ExpectGpr64(reg::ra, 42);
}

TEST_P(EeRecCallPairs, JalrSlotReadsLinkInPackedAdd)
{
	PairWatch watch(GetParam());
	EeRecTestHarness h;
	h.SetGpr64(reg::t0, kPark);
	h.LoadProgramNoTerm({JALR(reg::t1, reg::t0), PADDW(reg::v0, reg::t1, reg::zero)});
	h.Run();
	h.ExpectGpr64(reg::v0, kProgramPc + 8);
}

TEST_P(EeRecCallPairs, JalrSlotLoadsFromLink)
{
	PairWatch watch(GetParam());
	EeRecTestHarness h;
	h.EnableCop1();
	h.SetGpr64(reg::t0, kPark);
	h.SetGpr64(reg::t1, kProgramPc + 12);
	h.LoadProgramNoTerm({JALR(reg::t1, reg::t0), LWC1(2, 0, reg::t1), 0x3f800000, 0x40000000});
	h.Run();
	EXPECT_EQ(h.GetFprBitsInterp(2), 0x3f800000u);
	EXPECT_EQ(h.GetFprBitsJit(2), 0x3f800000u);
}

TEST_P(EeRecCallPairs, JalrRd31RoundTrip)
{
	PairWatch watch(GetParam());
	EeRecTestHarness h;
	h.SetGpr64(reg::t0, kFuncA);
	h.LoadProgramNoTerm({
		JALR(reg::ra, reg::t0),
		NOP,
		ADDIU(reg::v1, reg::zero, 9),
		J(kPark),
		NOP,
	});
	WriteWords(h, kFuncA, {ADDIU(reg::v0, reg::v0, 10), JR(reg::ra), NOP});
	h.Run();
	h.ExpectGpr64(reg::v0, 10ull);
	h.ExpectGpr64(reg::v1, 9ull);
	EXPECT_EQ(FinalDepth(), 0);
	EXPECT_GE(MinDepth(), 0);
	ExpectMissesIfSparse(0, 0, 0);
}

// JALR linking into another register is not a call: nothing is pushed, and
// the callee's JR t1 is a plain jump.
TEST_P(EeRecCallPairs, JalrOtherLinkRegisterPushesNothing)
{
	PairWatch watch(GetParam());
	EeRecTestHarness h;
	h.SetGpr64(reg::t0, kFuncA);
	h.LoadProgramNoTerm({
		JALR(reg::t1, reg::t0),
		NOP,
		ADDIU(reg::v1, reg::zero, 9),
		J(kPark),
		NOP,
	});
	WriteWords(h, kFuncA, {ADDIU(reg::v0, reg::v0, 10), JR(reg::t1), NOP});
	h.Run();
	h.ExpectGpr64(reg::v0, 10ull);
	h.ExpectGpr64(reg::v1, 9ull);
	EXPECT_EQ(MaxDepth(), 0);
	EXPECT_EQ(MinDepth(), 0);
	ExpectMissesIfSparse(0, 0, 0);
}

// A tail call (A jumps to B, which returns to A's caller) pushes nothing; B's
// return takes main's pair.
TEST_P(EeRecCallPairs, TailCallReturnsThroughTheCallersPair)
{
	PairWatch watch(GetParam());
	EeRecTestHarness h;
	h.LoadProgramNoTerm({
		JAL(kFuncA),
		NOP,
		ADDIU(reg::v1, reg::zero, 9),
		J(kPark),
		NOP,
	});
	WriteWords(h, kFuncA, {ADDIU(reg::v0, reg::v0, 1), J(kFuncB), NOP});
	WriteWords(h, kFuncB, {ADDIU(reg::v0, reg::v0, 10), JR(reg::ra), NOP});
	h.Run();
	h.ExpectGpr64(reg::v0, 11ull);
	h.ExpectGpr64(reg::v1, 9ull);
	if (!Sparse())
		EXPECT_EQ(MaxDepth(), 1);
	EXPECT_EQ(FinalDepth(), 0);
	ExpectMissesIfSparse(0, 0, 0);
}

// A taken BGEZAL is a call; a not-taken BLTZAL still links but transfers
// nothing and pushes nothing.
TEST_P(EeRecCallPairs, BranchAndLinkTakenIsACall)
{
	PairWatch watch(GetParam());
	EeRecTestHarness h;
	h.LoadProgramNoTerm({
		BLTZAL(reg::zero, 0x7F), // not taken
		NOP,
		BGEZAL(reg::zero, (kFuncA - (kProgramPc + 12)) / 4),
		NOP,
		ADDIU(reg::v1, reg::zero, 9),
		J(kPark),
		NOP,
	});
	WriteWords(h, kFuncA, {BEQ(reg::zero, reg::zero, 1), NOP, ADDIU(reg::v0, reg::v0, 10), JR(reg::ra), NOP});
	h.Run();
	h.ExpectGpr64(reg::v0, 10ull);
	h.ExpectGpr64(reg::v1, 9ull);
	EXPECT_EQ(FinalDepth(), 0);
	if (!Sparse())
		EXPECT_EQ(MaxDepth(), 1); // inside A
	ExpectMissesIfSparse(0, 0, 0);
}

// SYSCALL pushes (pc + 4, landing); the kernel's ERET to EPC + 4 takes it.
TEST_P(EeRecCallPairs, SyscallPairIsTakenByTheKernelsEret)
{
	PairWatch watch(GetParam());
	EeRecTestHarness h;
	h.EnableCop0();
	KernelHandler kernel(h, {
		BEQ(reg::zero, reg::zero, 1), // an event test inside the kernel
		NOP,
		MFC0(reg::k0, kCp0Epc),
		ADDIU(reg::k0, reg::k0, 4),
		MTC0(reg::k0, kCp0Epc),
		ERET,
	});
	h.LoadProgramNoTerm({
		ADDIU(reg::v1, reg::zero, 0x2F), // GetThreadId: raises the exception
		SYSCALL_(),
		ADDIU(reg::v0, reg::zero, 5),
		J(kPark),
		NOP,
	});
	h.Run();
	h.ExpectGpr64(reg::v0, 5ull);
	EXPECT_EQ(FinalDepth(), 0);
	EXPECT_GE(MinDepth(), 0);
	if (!Sparse())
		EXPECT_EQ(MaxDepth(), 1); // in the kernel
	ExpectMissesIfSparse(0, 0, 0);
}

// A system call the interpreter finishes without raising an exception pops
// its own pair.
TEST_P(EeRecCallPairs, SyscallTheInterpreterFinishesPopsItsPair)
{
	PairWatch watch(GetParam());
	struct SkipFlushCache
	{
		SkipFlushCache() { ee_divtrace::g_skip_flushcache_syscall = true; }
		~SkipFlushCache() { ee_divtrace::g_skip_flushcache_syscall = false; }
	} skip;
	EeRecTestHarness h;
	h.SetGpr64(reg::t0, 0x64); // FlushCache, in a register so the call is not folded
	h.LoadProgramNoTerm({
		DADDU(reg::v1, reg::t0, reg::zero),
		SYSCALL_(),
		ADDIU(reg::v0, reg::zero, 5),
		BEQ(reg::zero, reg::zero, 1),
		NOP,
		J(kPark),
		NOP,
	});
	h.Run();
	h.ExpectGpr64(reg::v0, 5ull);
	EXPECT_EQ(MaxDepth(), 0);
	EXPECT_EQ(MinDepth(), 0);
	ExpectMissesIfSparse(0, 0, 0);
}

// Two guest threads switched by system calls whose kernel handler ERETs to
// whatever $k1 names. Thread 1 (main, then A) is inside a call when it
// switches; thread 2 calls and returns, then switches back. Thread 2's
// pairs are not thread 1's: its ERET misses and takes nothing, and the
// switch back finds thread 1's SYSCALL pair under thread 2's.
TEST_P(EeRecCallPairs, GuestThreadSwitchThroughTheKernel)
{
	PairWatch watch(GetParam());
	EeRecTestHarness h;
	h.EnableCop0();
	KernelHandler kernel(h, {MTC0(reg::k1, kCp0Epc), NOP, ERET});
	const u32 a_resume = kFuncA + 12;
	h.SetGpr64(reg::v1, 0x2F); // GetThreadId: the interpreter raises the exception
	h.LoadProgramNoTerm({
		JAL(kFuncA),
		NOP,
		ADDIU(reg::s3, reg::s3, 1),
		J(kPark),
		NOP,
	});
	WriteWords(h, kFuncA, {
		LUI(reg::k1, Hi(kThread2)),
		ORI(reg::k1, reg::k1, Lo(kThread2)),
		SYSCALL_(), // switch to thread 2
		ADDIU(reg::s4, reg::zero, 4), // a_resume
		JR(reg::ra),
		NOP,
	});
	WriteWords(h, kThread2, {
		OR(reg::t9, reg::ra, reg::zero), // thread 2 keeps thread 1's $ra
		JAL(kFuncC),
		NOP,
		ADDIU(reg::s5, reg::zero, 5),
		OR(reg::ra, reg::t9, reg::zero),
		LUI(reg::k1, Hi(a_resume)),
		ORI(reg::k1, reg::k1, Lo(a_resume)),
		SYSCALL_(), // switch back to thread 1
		NOP,
		J(kPark), // never resumed
		NOP,
	});
	WriteWords(h, kFuncC, {ADDIU(reg::s6, reg::zero, 6), JR(reg::ra), NOP});
	h.Run();
	h.ExpectGpr64(reg::s6, 6ull);
	h.ExpectGpr64(reg::s5, 5ull);
	h.ExpectGpr64(reg::s4, 4ull);
	h.ExpectGpr64(reg::s3, 1ull);
	EXPECT_GE(MinDepth(), 0);
	if (Sparse())
		EXPECT_EQ(FinalDepth(), 0);
	else
		EXPECT_LE(FinalDepth(), 2);
	// Both ERETs miss the top pair; the second finds thread 1's SYSCALL pair.
	ExpectMissesIfSparse(0, 2, 1);
}

// A recursion deeper than the stack's bound. The event stub empties the
// stack when sp passes the bound; the returns past that point miss and
// dispatch. The guest result is the same either way.
TEST_P(EeRecCallPairs, RecursionPastTheDepthBound)
{
	constexpr u32 kLevels = kDepthBoundPairs + 100;
	PairWatch watch(GetParam());
	EeRecTestHarness h;
	h.SetBudget(1 << 19, 64 * 1024);
	h.SetGpr64(reg::sp, 0x00180000);
	h.SetGpr64(reg::a0, kLevels);
	h.LoadProgramNoTerm({
		JAL(kFuncA),
		NOP,
		ADDIU(reg::v1, reg::zero, 9),
		J(kPark),
		NOP,
	});
	WriteWords(h, kFuncA, {
		ADDIU(reg::sp, reg::sp, -16),
		SD(reg::ra, 0, reg::sp),
		ADDIU(reg::a0, reg::a0, -1),
		BEQ(reg::a0, reg::zero, 3), // -> +28
		NOP,
		JAL(kFuncA),
		NOP,
		LD(reg::ra, 0, reg::sp), // +28
		ADDIU(reg::v0, reg::v0, 1),
		JR(reg::ra),
		ADDIU(reg::sp, reg::sp, 16),
	});
	h.Run();
	h.ExpectGpr64(reg::v0, kLevels);
	h.ExpectGpr64(reg::v1, 9ull);
	h.ExpectGpr64(reg::sp, 0x00180000ull);
	EXPECT_GE(MinDepth(), 0);
	if (!Sparse())
	{
		// Every call tail is an event test, so the bound holds at each one.
		EXPECT_LE(MaxDepth(), static_cast<s64>(kDepthBoundPairs));
		EXPECT_GE(MaxDepth(), static_cast<s64>(kDepthBoundPairs) - 1);
	}
	EXPECT_EQ(FinalDepth(), 0);
}

// Guest code rewrites the block a live pair's landing is linked to. The
// return takes the pair; the landing's link was redirected by the clear, so
// the new code runs.
TEST_P(EeRecCallPairs, CodeClearedUnderALivePair)
{
	PairWatch watch(GetParam());
	EeRecTestHarness h;
	const u32 ret_block = kProgramPc + 12;
	h.SetGpr64(reg::t0, ADDIU(reg::v1, reg::v1, 100)); // the replacement word
	h.SetGpr64(reg::t1, ret_block);
	h.SetGpr64(reg::t2, 1);
	h.LoadProgramNoTerm({
		ADDIU(reg::s0, reg::zero, 2),
		JAL(kFuncA), // +4
		NOP,
		ADDIU(reg::v1, reg::v1, 1), // +12, rewritten on the second call
		ADDIU(reg::s0, reg::s0, -1),
		BNE(reg::s0, reg::zero, -5), // -> +4
		NOP,
		J(kPark),
		NOP,
	});
	WriteWords(h, kFuncA, {
		BEQ(reg::s0, reg::t2, 3), // second call: rewrite
		NOP,
		JR(reg::ra),
		NOP,
		SW(reg::t0, 0, reg::t1), // +16
		JR(reg::ra),
		NOP,
	});
	h.TrackMemWindow(ret_block, 4);
	h.Run();
	h.ExpectGpr64(reg::v1, 101ull);
	EXPECT_GE(MinDepth(), 0);
	EXPECT_EQ(FinalDepth(), 0);
	ExpectMissesIfSparse(0, 0, 0);
}

// The stack is empty when a JR $ra pops, and then its event check fires:
// the pop took the sentinel. The event stub
// must put sp back on the base before it calls C, or the next pop reads the
// C caller's frame. Repeated, so a stub that let sp climb would climb.
TEST(EeRecCallPairsStack, EmptyStackReturnFollowedByAnEventTest)
{
	PairWatch watch(kEveryTail);
	EeRecTestHarness h;
	const u32 x = kProgramPc + 0x40;
	const u32 y = kProgramPc + 0x80;
	const u32 z = kProgramPc + 0xC0;
	h.LoadProgramNoTerm({
		BEQ(reg::zero, reg::zero, 1),
		NOP,
		LUI(reg::ra, Hi(x)),
		ORI(reg::ra, reg::ra, Lo(x)),
		JR(reg::ra),
		NOP,
	});
	WriteWords(h, x, {LUI(reg::ra, Hi(y)), ORI(reg::ra, reg::ra, Lo(y)), JR(reg::ra), NOP});
	WriteWords(h, y, {LUI(reg::ra, Hi(z)), ORI(reg::ra, reg::ra, Lo(z)), JR(reg::ra), NOP});
	WriteWords(h, z, {JAL(kFuncA), NOP, ADDIU(reg::v1, reg::zero, 9), J(kPark), NOP});
	WriteWords(h, kFuncA, {ADDIU(reg::v0, reg::v0, 10), JR(reg::ra), NOP});
	h.Run();
	h.ExpectGpr64(reg::v0, 10ull);
	h.ExpectGpr64(reg::v1, 9ull);
	ASSERT_GE(s_samples.size(), 5u);
	for (const Sample& s : s_samples)
		EXPECT_GE(Depth(s), 0) << "sp above the base at the event test at 0x" << std::hex << s.pc;
	EXPECT_EQ(FinalDepth(), 0);
}

namespace
{
// main calls A (twice when `calls` is 2); A's blocks end in event tests with
// A's pair on the stack, the first at kAt; A then returns. With every block
// tail an event test, an exit requested at kAt is taken at the next one,
// still inside A.
constexpr u32 kAt = kFuncA + 12;

void LoadCallWithEventInside(EeRecTestHarness& h, int calls = 1)
{
	if (calls == 1)
		h.LoadProgramNoTerm({JAL(kFuncA), NOP, ADDIU(reg::v1, reg::zero, 9), J(kPark), NOP});
	else
		h.LoadProgramNoTerm({JAL(kFuncA), NOP, JAL(kFuncA), NOP, ADDIU(reg::v1, reg::zero, 9), J(kPark), NOP});
	WriteWords(h, kFuncA, {
		ADDIU(reg::v0, reg::v0, 10),
		BEQ(reg::zero, reg::zero, 1),
		NOP,
		ADDIU(reg::v0, reg::v0, 100), // kAt
		BEQ(reg::zero, reg::zero, 1),
		NOP,
		ADDIU(reg::v0, reg::v0, 1000),
		BEQ(reg::zero, reg::zero, 1),
		NOP,
		JR(reg::ra),
		NOP,
	});
}

void ExpectCallWithEventInsideFinished(const EeRecTestHarness& h)
{
	h.ExpectGpr64(reg::v0, 1110ull);
	h.ExpectGpr64(reg::v1, 9ull);
}

// Resumes recompiled code from the current guest state, as the VM does after
// an exit.
void ResumeJit()
{
	Cpu = &recCpu;
	recEeExecuteBlock(8192, kPark);
	Cpu = &intCpu;
}
} // namespace

// The event test resets the code region in place (a fastmem fault thunk asks
// for that) while A's pair is on the stack. Its landing is gone with the
// code: the stack must be empty at every event test after the reset, and A's
// return must dispatch.
static size_t s_resetAt = 0;

static void ExpectEmptyAfterTheReset()
{
	ASSERT_GT(s_samples.size(), s_resetAt + 1) << "no event test after the reset";
	for (size_t i = s_resetAt + 1; i < s_samples.size(); i++)
		EXPECT_EQ(Depth(s_samples[i]), 0) << "event test " << i << " at 0x" << std::hex << s_samples[i].pc;
}

TEST(EeRecCallPairsStack, CodeRegionResetInTheEventTestEmptiesTheStack)
{
	PairWatch watch(kEveryTail);
	// Start from an empty code region, so the blocks compiled after the reset
	// land on the old landing's bytes.
	recCpu.Reset();
	EeRecTestHarness h;
	LoadCallWithEventInside(h);
	s_actionPc = kAt;
	s_action = [] {
		s_resetAt = s_samples.size() - 1;
		recEeRequestCodeReset();
	};
	h.Run();
	ExpectCallWithEventInsideFinished(h);
	EXPECT_EQ(s_action, nullptr) << "the reset was never requested";
	EXPECT_EQ(Depth(s_samples[s_resetAt]), 1);
	ExpectEmptyAfterTheReset();
}

// The same reset made by recRecompile when the cache is full: the block at
// kAt is compiled after it, under A's pair.
TEST(EeRecCallPairsStack, CodeRegionResetAtACompileEmptiesTheStack)
{
	PairWatch watch(kEveryTail);
	recCpu.Reset(); // as above
	EeRecTestHarness h;
	LoadCallWithEventInside(h);
	s_actionPc = kAt;
	s_action = [] {
		s_resetAt = s_samples.size() - 1;
		recEeResetAtNextCompile();
	};
	h.Run();
	ExpectCallWithEventInsideFinished(h);
	EXPECT_EQ(s_action, nullptr) << "the reset was never requested";
	EXPECT_EQ(Depth(s_samples[s_resetAt]), 1);
	ExpectEmptyAfterTheReset();
}

// Stop: an exit request taken by the event test while A's pair is on the
// stack leaves recompiled code through the longjmp. The next entry starts
// with an empty stack, and A's return finds no pair and dispatches.
TEST(EeRecCallPairsStack, StopWithAPairLiveThenResume)
{
	PairWatch watch(kEveryTail);
	EeRecTestHarness h;
	LoadCallWithEventInside(h);
	s_actionPc = kAt;
	s_action = [] { recCpu.ExitExecution(); }; // taken at the next event test
	h.RunJitNoDiff();
	ASSERT_EQ(s_action, nullptr);
	ASSERT_NE(cpuRegs.pc, kPark) << "the exit was not taken";
	const s64 depth_at_exit = FinalDepth();
	EXPECT_EQ(depth_at_exit, 1);

	recEeSetHarnessEventSpacing(kSparse);
	s_samples.clear();
	ResumeJit();
	EXPECT_EQ(cpuRegs.pc, kPark);
	EXPECT_EQ(cpuRegs.GPR.n.v0.UD[0], 1110ull);
	EXPECT_EQ(cpuRegs.GPR.n.v1.UD[0], 9ull);
	EXPECT_EQ(FinalDepth(), 0);
}

// Pause: two exits and two resumes, each exit inside a call with its pair
// live (the second inside main's second call to A, after the first resume).
TEST(EeRecCallPairsStack, PauseTwiceWithPairsLive)
{
	PairWatch watch(kEveryTail);
	EeRecTestHarness h;
	LoadCallWithEventInside(h, 2);
	s_actionPc = kAt;
	s_action = [] { recCpu.ExitExecution(); };
	h.RunJitNoDiff();
	ASSERT_EQ(s_action, nullptr);
	ASSERT_NE(cpuRegs.pc, kPark);
	EXPECT_EQ(FinalDepth(), 1);

	s_actionPc = kAt;
	s_action = [] { recCpu.ExitExecution(); };
	s_samples.clear();
	ResumeJit();
	ASSERT_EQ(s_action, nullptr);
	ASSERT_NE(cpuRegs.pc, kPark);
	EXPECT_EQ(FinalDepth(), 1);

	recEeSetHarnessEventSpacing(kSparse);
	s_samples.clear();
	ResumeJit();
	EXPECT_EQ(cpuRegs.pc, kPark);
	EXPECT_EQ(cpuRegs.GPR.n.v0.UD[0], 2220ull);
	EXPECT_EQ(cpuRegs.GPR.n.v1.UD[0], 9ull);
	EXPECT_EQ(FinalDepth(), 0);
}

// Savestate load: an exit with A's pair live, then the recompiler is reset
// and different code and registers are put in place, as a load does. The
// loaded state returns to the pc the old pair's key names, into code that is
// no longer what the old landing linked to. The new entry's empty stack
// means the return dispatches and runs the new code.
TEST(EeRecCallPairsStack, SavestateLoadWithAPairLive)
{
	PairWatch watch(kEveryTail);
	EeRecTestHarness h;
	LoadCallWithEventInside(h);
	s_actionPc = kAt;
	s_action = [] { recCpu.ExitExecution(); };
	h.RunJitNoDiff();
	ASSERT_NE(cpuRegs.pc, kPark);
	ASSERT_EQ(FinalDepth(), 1);

	// The "loaded" state: different code at main's return pc, and a return
	// to it from kFuncB.
	recCpu.Reset();
	h.WriteU32(kProgramPc + 8, ADDIU(reg::v1, reg::zero, 77));
	WriteWords(h, kFuncB, {JR(reg::ra), NOP});
	cpuRegs.pc = kFuncB;
	cpuRegs.GPR.n.ra.UD[0] = kProgramPc + 8;
	cpuRegs.GPR.n.v1.UD[0] = 0;

	recEeSetHarnessEventSpacing(kSparse);
	s_samples.clear();
	ResumeJit();
	EXPECT_EQ(cpuRegs.pc, kPark);
	EXPECT_EQ(cpuRegs.GPR.n.v1.UD[0], 77ull);
	EXPECT_EQ(FinalDepth(), 0);
}

// BGEZAL on a register, its delay slot hoisted ahead of the branch (it writes
// neither the condition nor $ra), taken: a call. BLTZAL on the same register,
// not taken: no transfer and no pair.
TEST_P(EeRecCallPairs, BranchAndLinkOnARegisterWithItsDelaySlotSwapped)
{
	PairWatch watch(GetParam());
	EeRecTestHarness h;
	h.SetGpr64(reg::t0, 5);
	h.LoadProgramNoTerm({
		BLTZAL(reg::t0, 0x7F), // not taken
		ADDIU(reg::v1, reg::v1, 1),
		BGEZAL(reg::t0, (kFuncA - (kProgramPc + 12)) / 4),
		ADDIU(reg::v1, reg::v1, 2), // swappable delay slot
		ADDIU(reg::v1, reg::v1, 4),
		J(kPark),
		NOP,
	});
	WriteWords(h, kFuncA, {BEQ(reg::zero, reg::zero, 1), NOP, ADDIU(reg::v0, reg::v0, 10), JR(reg::ra), NOP});
	h.Run();
	h.ExpectGpr64(reg::v0, 10ull);
	h.ExpectGpr64(reg::v1, 7ull);
	EXPECT_EQ(FinalDepth(), 0);
	if (!Sparse())
		EXPECT_EQ(MaxDepth(), 1);
	ExpectMissesIfSparse(0, 0, 0);
}

// The branch-likely forms: BGEZALL taken (its delay slot runs) is a call;
// BLTZALL not taken skips its delay slot and pushes nothing.
TEST_P(EeRecCallPairs, BranchAndLinkLikely)
{
	PairWatch watch(GetParam());
	EeRecTestHarness h;
	h.SetGpr64(reg::t0, 5);
	h.LoadProgramNoTerm({
		BLTZALL(reg::t0, 0x7F), // not taken: the slot is skipped
		ADDIU(reg::v1, reg::v1, 100),
		BGEZALL(reg::t0, (kFuncA - (kProgramPc + 12)) / 4),
		ADDIU(reg::v1, reg::v1, 1),
		ADDIU(reg::v1, reg::v1, 4),
		J(kPark),
		NOP,
	});
	WriteWords(h, kFuncA, {BEQ(reg::zero, reg::zero, 1), NOP, ADDIU(reg::v0, reg::v0, 10), JR(reg::ra), NOP});
	h.Run();
	h.ExpectGpr64(reg::v0, 10ull);
	h.ExpectGpr64(reg::v1, 5ull);
	EXPECT_EQ(FinalDepth(), 0);
	if (!Sparse())
		EXPECT_EQ(MaxDepth(), 1);
	ExpectMissesIfSparse(0, 0, 0);
}

// JALR's delay slot writes $ra, so the key is built with a mov: it must be
// the link (main+8), not what $ra holds after the slot (main+16). A's
// return goes to main+16 and must miss.
TEST_P(EeRecCallPairs, JalrWhoseDelaySlotWritesRa)
{
	PairWatch watch(GetParam());
	EeRecTestHarness h;
	h.SetGpr64(reg::t0, kFuncA);
	h.LoadProgramNoTerm({
		JALR(reg::ra, reg::t0),
		ADDIU(reg::ra, reg::ra, 8), // $ra = main+16
		ADDIU(reg::v1, reg::zero, 7), // main+8: skipped
		ADDIU(reg::v1, reg::v1, 2), // main+12: skipped
		ADDIU(reg::v0, reg::v0, 1), // main+16
		J(kPark),
		NOP,
	});
	WriteWords(h, kFuncA, {ADDIU(reg::v0, reg::v0, 10), JR(reg::ra), NOP});
	h.Run();
	h.ExpectGpr64(reg::v0, 11ull);
	h.ExpectGpr64(reg::v1, 0ull);
	EXPECT_EQ(FinalDepth(), 0); // the missed pair is dropped
	ExpectMissesIfSparse(1, 0, 0);
}

// A SYSCALL in a branch's delay slot returns to the branch, not to its own
// pc + 4, so it pushes no pair. The kernel here sends the thread to $k1.
TEST_P(EeRecCallPairs, SyscallInADelaySlotPushesNothing)
{
	PairWatch watch(GetParam());
	EeRecTestHarness h;
	h.EnableCop0();
	KernelHandler kernel(h, {MTC0(reg::k1, kCp0Epc), NOP, ERET});
	const u32 resume = kProgramPc + 0x40;
	h.SetGpr64(reg::v1, 0x2F); // GetThreadId: the interpreter raises the exception
	h.SetGpr64(reg::k1, resume);
	h.LoadProgramNoTerm({
		BEQ(reg::zero, reg::zero, 3),
		SYSCALL_(),
	});
	WriteWords(h, resume, {ADDIU(reg::v0, reg::v0, 5), J(kPark), NOP});
	h.Run();
	h.ExpectGpr64(reg::v0, 5ull);
	EXPECT_EQ(MaxDepth(), 0);
	EXPECT_EQ(FinalDepth(), 0);
	ExpectMissesIfSparse(0, 1, 0); // the ERET finds no pair and takes nothing
}

// A call to its own return address (the "branch-and-link to read the pc"
// idiom) never returns through JR $ra, so it must leave no pair. Five times
// each through BGEZAL $zero and JAL.
TEST_P(EeRecCallPairs, CallToItsOwnReturnAddressLeavesNoPair)
{
	PairWatch watch(GetParam());
	EeRecTestHarness h;
	h.LoadProgramNoTerm({
		ADDIU(reg::s0, reg::zero, 5),
		BGEZAL(reg::zero, 1), // +4: target +12, the link
		NOP,
		JAL(kProgramPc + 20), // +12: target +20, the link
		NOP,
		ADDIU(reg::s0, reg::s0, -1), // +20
		BNE(reg::s0, reg::zero, -6), // -> +4
		NOP,
		J(kPark),
		NOP,
	});
	h.Run();
	h.ExpectGpr64(reg::s0, 0ull);
	h.ExpectGpr64(reg::ra, static_cast<u64>(kProgramPc + 20));
	EXPECT_EQ(MaxDepth(), 0);
	EXPECT_EQ(FinalDepth(), 0);
	ExpectMissesIfSparse(0, 0, 0);
}

namespace
{
// main calls F, which calls itself until it is `levels` deep (main's pair at
// the bottom), then returns straight to main's return pc. ReturnMiss scans up
// to eight pairs below the top one: main's pair is found at 9 levels and not
// at 10.
void LoadDeepReturnToMain(EeRecTestHarness& h, u32 levels)
{
	const u32 main_ret = kProgramPc + 16;
	h.SetGpr64(reg::a0, levels);
	h.SetGpr64(reg::t3, main_ret);
	h.LoadProgramNoTerm({
		NOP,
		NOP,
		JAL(kFuncA), // +8
		NOP,
		ADDIU(reg::v1, reg::zero, 9), // +16, main_ret
		J(kPark),
		NOP,
	});
	WriteWords(h, kFuncA, {
		ADDIU(reg::a0, reg::a0, -1),
		BEQ(reg::a0, reg::zero, 3), // -> +20
		NOP,
		JAL(kFuncA),
		NOP,
		OR(reg::ra, reg::t3, reg::zero), // +20: deepest level
		JR(reg::ra),
		NOP,
	});
}
} // namespace

TEST(EeRecCallPairsStack, ReturnMissFindsAPairEightBelowTheTop)
{
	PairWatch watch(kSparse);
	EeRecTestHarness h;
	LoadDeepReturnToMain(h, 9);
	h.Run();
	h.ExpectGpr64(reg::v1, 9ull);
	ExpectMisses(1, 0, 1);
	EXPECT_EQ(FinalDepth(), 0);
}

TEST(EeRecCallPairsStack, ReturnMissDoesNotLookNineBelowTheTop)
{
	PairWatch watch(kSparse);
	EeRecTestHarness h;
	LoadDeepReturnToMain(h, 10);
	h.Run();
	h.ExpectGpr64(reg::v1, 9ull);
	ExpectMisses(1, 0, 0);
	EXPECT_EQ(FinalDepth(), 9); // the miss found nothing and dropped the top pair
}

// Code in kseg0, where a link and a pin can hold the address sign-extended
// (the callee rebuilds $ra with LUI, which sign-extends). Keys and targets are
// compared in 32 bits, so the return still takes its pair.
TEST_P(EeRecCallPairs, CallAndReturnInKseg0)
{
	PairWatch watch(GetParam());
	EeRecTestHarness h;
	constexpr u32 k = 0x80000000u | (kProgramPc + 0x500);
	constexpr u32 kf = k + 0x40;
	h.SetGpr64(reg::t0, static_cast<u64>(static_cast<s64>(static_cast<s32>(k))));
	h.SetGpr64(reg::t1, kPark);
	h.LoadProgramNoTerm({JR(reg::t0), NOP});
	WriteWords(h, k, {
		JAL(kf),
		NOP,
		ADDIU(reg::v1, reg::zero, 9), // k + 8
		JR(reg::t1),
		NOP,
	});
	WriteWords(h, kf, {
		LUI(reg::ra, Hi(k + 8)), // sign-extended
		ORI(reg::ra, reg::ra, Lo(k + 8)),
		BEQ(reg::zero, reg::zero, 1),
		NOP,
		JR(reg::ra),
		NOP,
	});
	h.Run();
	h.ExpectGpr64(reg::v1, 9ull);
	h.ExpectGpr64(reg::ra, static_cast<u64>(static_cast<s64>(static_cast<s32>(k + 8))));
	EXPECT_EQ(FinalDepth(), 0);
	ExpectMissesIfSparse(0, 0, 0);
}

// The depth bound holds only where an event test fires. With event tests at
// the real horizon (eeWaitCycles, 3,072 cycles) and a recursion that pushes a
// pair every few cycles, the stack goes past 16 KB between two tests; the stub
// then empties it. Every call block charges at least a cycle, so the deepest
// it can get is 16 KB plus 3,072 pairs.
TEST(EeRecCallPairsStack, DeepestStackBetweenEventTests)
{
	constexpr u32 kHorizon = 3072;
	constexpr u32 kLevels = 3 * kDepthBoundPairs;
	PairWatch watch(kHorizon);
	EeRecTestHarness h;
	h.SetBudget(1 << 20, 256 * 1024);
	h.SetGpr64(reg::sp, 0x00180000);
	h.SetGpr64(reg::a0, kLevels);
	h.LoadProgramNoTerm({JAL(kFuncA), NOP, ADDIU(reg::v1, reg::zero, 9), J(kPark), NOP});
	WriteWords(h, kFuncA, {
		ADDIU(reg::sp, reg::sp, -16),
		SD(reg::ra, 0, reg::sp),
		ADDIU(reg::a0, reg::a0, -1),
		BEQ(reg::a0, reg::zero, 3), // -> +28
		NOP,
		JAL(kFuncA),
		NOP,
		LD(reg::ra, 0, reg::sp), // +28
		ADDIU(reg::v0, reg::v0, 1),
		JR(reg::ra),
		ADDIU(reg::sp, reg::sp, 16),
	});
	h.Run();
	h.ExpectGpr64(reg::v0, kLevels);
	h.ExpectGpr64(reg::v1, 9ull);
	const Misses m = CountMisses();
	RecordProperty("deepest_reset_bytes", std::to_string(m.deepest_reset));
	EXPECT_GT(m.deepest_reset, u64{16 * 1024}) << "the stack never passed the bound between two event tests";
	EXPECT_LE(m.deepest_reset, u64{16 * 1024} + u64{kHorizon} * kPairBytes);
	EXPECT_EQ(FinalDepth(), 0);
}

// The two in-place resets with returns running as in a game: after the reset
// A's return finds an empty stack and must miss, not take its old pair.
TEST(EeRecCallPairsStack, CodeRegionResetInTheEventTestSparse)
{
	PairWatch watch(kEveryTail);
	recCpu.Reset();
	EeRecTestHarness h;
	LoadCallWithEventInside(h);
	s_actionPc = kAt;
	s_action = [] {
		recEeRequestCodeReset();
		recEeSetHarnessEventSpacing(kSparse);
	};
	h.Run();
	ExpectCallWithEventInsideFinished(h);
	EXPECT_EQ(s_action, nullptr) << "the reset was never requested";
	ExpectMisses(1, 0, 0);
	EXPECT_EQ(FinalDepth(), 0);
}

TEST(EeRecCallPairsStack, CodeRegionResetAtACompileSparse)
{
	PairWatch watch(kEveryTail);
	recCpu.Reset();
	EeRecTestHarness h;
	LoadCallWithEventInside(h);
	s_actionPc = kAt;
	s_action = [] {
		recEeResetAtNextCompile();
		recEeSetHarnessEventSpacing(kSparse);
	};
	h.Run();
	ExpectCallWithEventInsideFinished(h);
	EXPECT_EQ(s_action, nullptr) << "the reset was never requested";
	ExpectMisses(1, 0, 0);
	EXPECT_EQ(FinalDepth(), 0);
}

// Call sites take a pair's key from $ra's pin; the pin must be there.
TEST(EeRecCallPairsStack, RaIsPinnedWhereTheKeyIsTaken)
{
	const vixl::aarch64::Register* pin = armEEPinForGPR(31);
	ASSERT_NE(pin, nullptr);
	EXPECT_EQ(pin->GetCode(), REEPIN_RA.GetCode());
}
