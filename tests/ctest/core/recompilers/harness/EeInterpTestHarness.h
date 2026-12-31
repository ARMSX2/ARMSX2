// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "MipsEncode.h"
#include "RecompilerTestEnvironment.h"
#include "StateSnapshot.h"
#include "VuEncode.h"

#include "Counters.h"
#include "R5900.h"
#include "common/FPControl.h"

#include <functional>
#include <vector>

// Runs a program in the EE step interpreter and in the cached interpreter, with an empty block cache and again with a
// full one, and compares the registers, the memory windows, cpuRegs.cycle and Count.
namespace recompiler_tests {
constexpr u32 kProgPc = RecompilerTestEnvironment::kProgramPc;
constexpr u32 kScratch = RecompilerTestEnvironment::kScratchAddr;
constexpr u32 kParkingPc = RecompilerTestEnvironment::kParkingPc;
constexpr u32 kTlbVector = 0x80000000;
constexpr u32 kCommonVector = 0x80000180;
constexpr u32 kUnmapped = 0x40000000;

constexpr u32 kCp0Count = 9;
constexpr u32 kCp0Status = 12;
constexpr u32 kCp0Cause = 13;
constexpr u32 kCp0Epc = 14;
constexpr u32 kCp0Config = 16;

constexpr u32 kStatusCu0 = 1u << 28;
constexpr u32 kStatusCu1 = 1u << 29;
constexpr u32 kStatusCu2 = 1u << 30;
constexpr u32 kConfigBase = 0x440u;
constexpr u32 kConfigDie = 1u << 18;
constexpr u32 kRcnt0 = 0x10000000u;

constexpr s16 Off(u32 from, u32 to)
{
	return static_cast<s16>(static_cast<s32>(to) - static_cast<s32>(from) - 1);
}

// Runs the EE on the cached interpreter for the scope, at the normal cycle rate and without wait loop detection.
struct ScopedInterpCacheEnv
{
	ScopedInterpCacheEnv();
	~ScopedInterpCacheEnv();

private:
	bool enable_ee;
	bool enable_cache;
	bool wait_loop;
	s8 cycle_rate;
	bool fpu_full_mode;
	R5900cpu* saved_cpu;
	FPControlRegister saved_fpcr;
	bool saved_divtrace;
	std::vector<Counter> saved_counters;
};

// Puts `words` at an exception vector for the scope. Afterwards the vector returns to $ra again, as the environment left it.
class ScopedVectorHandler
{
public:
	ScopedVectorHandler(u32 vector_addr, const std::vector<u32>& words);
	~ScopedVectorHandler();

private:
	u32 vector_addr_;
	size_t size_;
};

// False when the cached interpreter would step instead, so that no test passes without the block cache.
bool IsBlockCacheActive(u32 probe_pc);
void LoadWords(u32 base_pc, const std::vector<u32>& words);
void LoadVuProgram(u32 vu_index, const std::vector<vu::VuOp>& ops);
void ResetAndSeedBase(u32 entry_pc);
// At rate 0, because rates 2 and 3 keep up to 24 of the counter back and would hand it to the next pass.
void DrainBlockCycles();
void ResetTimer0();

// Body words with issue stalls between them, so every prefix total differs from the word count.
void PushAluRun(std::vector<u32>& prog, u32 n);

struct RunResult
{
	EeSnapshot stepped;
	EeSnapshot cold;
	EeSnapshot warm;
};

void AssertSnapshotsEqual(const char* label, const EeSnapshot& got, const EeSnapshot& want);

// `seed_fn` runs once, before the state that all three passes start from is taken; `per_pass_fn` runs before each pass.
RunResult RunAndCompare(u32 entry_pc, const std::vector<u32>& prog, const std::function<void()>& seed_fn = {},
	const std::function<void()>& per_pass_fn = {}, const std::vector<MemWindow>& mem_windows = {}, u32 max_iters = 8192);

u32 RunCachedAndReturnV0(u32 entry_pc);

// The data of a loop under test: it waits for the event to lower the word at + 4 from 2 to 1. The word at + 8 is 0.
constexpr u32 kSpinData = kScratch;

// An event test that logs the whole EE state every `period` cycles, and at fire_at writes the word that ends the loop.
struct EventHook
{
	static inline std::vector<EeSnapshot>* log = nullptr;
	static inline u64 fire_at = 0;
	static inline u64 period = 0;
	static inline bool fired = false;
	static inline bool rearm_now = false; // every third call is due again at once
	static inline u32 calls = 0;
	static inline void (*on_fire)() = nullptr; // runs last in the call that fires

	CpuEventTestFn saved = g_eventTestShared;
	EventHook() { g_eventTestShared = &Run; }
	~EventHook() { g_eventTestShared = saved; }
	static void Run();
};

struct EventRun
{
	std::vector<EeSnapshot> events[3];
	u64 skips = 0;
};

// RunAndCompare with an event `distance` cycles ahead. Checks every event test: laps skipped across one show there first.
EventRun RunAndCompareEvents(const char* label, const std::vector<u32>& prog, u64 distance, u64 period, bool die,
	const std::function<void()>& extra = {}, u32 entry_pc = kProgPc, const std::vector<MemWindow>& mem_windows = {});

} // namespace recompiler_tests
