// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "EeInterpTestHarness.h"

#include "Config.h"
#include "EECycleRate.h"
#include "Hw.h"
#include "Memory.h"
#include "R3000A.h"
#include "VUmicro.h"
#include "ee_divtrace.h"
#include "no-jit-improvements.h"
#include "vtlb.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstring>
#include <sstream>

namespace recompiler_tests {
using namespace mips;
using namespace mips::ee;

ScopedInterpCacheEnv::ScopedInterpCacheEnv()
	: enable_ee(EmuConfig.Cpu.Recompiler.EnableEE)
	, enable_cache(EmuConfig.Cpu.Recompiler.EnableEECache)
	, wait_loop(EmuConfig.Speedhacks.WaitLoop)
	, cycle_rate(EmuConfig.Speedhacks.EECycleRate)
	, fpu_full_mode(EmuConfig.Cpu.Recompiler.fpuFullMode)
	, saved_cpu(Cpu)
	, saved_fpcr(FPControlRegister::GetCurrent())
	, saved_divtrace(ee_divtrace::g_enabled.load(std::memory_order_relaxed))
	, saved_counters(counters, counters + std::size(counters))
{
	EmuConfig.Cpu.Recompiler.EnableEE = false;
	EmuConfig.Cpu.Recompiler.EnableEECache = false;
	EmuConfig.Speedhacks.WaitLoop = false;
	EmuConfig.Speedhacks.EECycleRate = 0;
	EECycleRate::SyncToConfigured();
	Cpu = &intCpu;
	FPControlRegister::SetCurrent(EmuConfig.Cpu.FPUFPCR);
	ee_divtrace::g_enabled.store(false, std::memory_order_relaxed);
}

ScopedInterpCacheEnv::~ScopedInterpCacheEnv()
{
	ee_divtrace::g_enabled.store(saved_divtrace, std::memory_order_relaxed);
	ee_divtrace::Reset();
	FPControlRegister::SetCurrent(saved_fpcr);
	EmuConfig.Cpu.Recompiler.fpuFullMode = fpu_full_mode;
	eeFprSyncSlotFormat();
	Cpu = saved_cpu;
	EmuConfig.Speedhacks.EECycleRate = cycle_rate;
	EECycleRate::SyncToConfigured();
	EmuConfig.Speedhacks.WaitLoop = wait_loop;
	EmuConfig.Cpu.Recompiler.EnableEECache = enable_cache;
	EmuConfig.Cpu.Recompiler.EnableEE = enable_ee;
	std::copy(saved_counters.begin(), saved_counters.end(), counters);
	RecompilerTestEnvironment::HoldCounters();
	intCpu.Reset(); // drops the cycles that rates 2 and 3 keep back
}

ScopedVectorHandler::ScopedVectorHandler(u32 vector_addr, const std::vector<u32>& words)
	: vector_addr_(vector_addr)
	, size_(words.size())
{
	LoadWords(vector_addr_, words);
}

ScopedVectorHandler::~ScopedVectorHandler()
{
	std::vector<u32> words(std::max<size_t>(size_, 2), NOP);
	words[0] = JR(reg::ra);
	LoadWords(vector_addr_, words);
}

bool IsBlockCacheActive(u32 probe_pc)
{
	return NoJITImprovements::IsCacheEnabledForTest() &&
		NoJITImprovements::LookupOrBuildEEBlock(probe_pc) != nullptr;
}

void LoadWords(u32 base_pc, const std::vector<u32>& words)
{
	for (size_t i = 0; i < words.size(); ++i)
		memWrite32(base_pc + static_cast<u32>(i * 4), words[i]);
}

void LoadVuProgram(u32 vu_index, const std::vector<vu::VuOp>& ops)
{
	for (size_t i = 0; i < ops.size(); ++i)
	{
		std::memcpy(vuRegs[vu_index].Micro + i * 8, &ops[i].lower, 4);
		std::memcpy(vuRegs[vu_index].Micro + i * 8 + 4, &ops[i].upper, 4);
	}
	(vu_index ? static_cast<BaseVUmicroCPU&>(CpuIntVU1) : CpuIntVU0).Clear(0, static_cast<u32>(ops.size() * 8));
}

void ResetAndSeedBase(u32 entry_pc)
{
	std::memset(&cpuRegs, 0, sizeof(cpuRegs));
	std::memset(&fpuRegs, 0, sizeof(fpuRegs));
	fpuRegs.fprc[0] = 0x00002e30;
	cpuRegs.CP0.n.Status.val = kStatusCu0 | kStatusCu1 | kStatusCu2;
	cpuRegs.CP0.n.Config = kConfigBase | kConfigDie;
	cpuRegs.GPR.n.ra.UD[0] = static_cast<s64>(static_cast<s32>(kParkingPc));
	cpuRegs.pc = entry_pc;
	cpuRegs.branch = 0;
	psxRegs.pc = kParkingPc;
	RecompilerTestEnvironment::HoldCounters();
	eeFprSyncSlotFormat();
}

void DrainBlockCycles()
{
	const s8 rate = EmuConfig.Speedhacks.EECycleRate;
	EmuConfig.Speedhacks.EECycleRate = 0;
	EECycleRate::SyncToConfigured();
	intUpdateCPUCycles();
	EmuConfig.Speedhacks.EECycleRate = rate;
	EECycleRate::SyncToConfigured();
}

void ResetTimer0()
{
	rcntInit();
	mem32_t v = 0;
	rcntWrite32<0x00>(RCNT0_COUNT, v);
	v = 0x81; // CLKS=bus/16, CUE=1
	rcntWrite32<0x00>(RCNT0_MODE, v);
	RecompilerTestEnvironment::HoldCounters();
}

void PushAluRun(std::vector<u32>& prog, u32 n)
{
	for (u32 k = 0; k < n; ++k)
	{
		switch (k % 4)
		{
			case 0: prog.push_back(ADDIU(reg::t2, reg::t2, static_cast<s16>(k + 1))); break;
			case 1: prog.push_back(ADDU(reg::t3, reg::t3, reg::t2)); break;
			case 2: prog.push_back(XOR(reg::t4, reg::t4, reg::t3)); break;
			default: prog.push_back(SLL(reg::t5, reg::t4, 1)); break;
		}
	}
}

void AssertSnapshotsEqual(const char* label, const EeSnapshot& got, const EeSnapshot& want)
{
	EXPECT_EQ(got.regs.pc, kParkingPc) << label << ": did not reach the end";
	const auto diffs = DiffEe(got, want);
	if (!diffs.empty())
	{
		std::ostringstream ss;
		ss << label << ": " << diffs.size() << " differences\n";
		for (const auto& d : diffs)
			ss << "  " << d << "\n";
		ADD_FAILURE() << ss.str();
	}
	EXPECT_EQ(got.regs.cycle, want.regs.cycle) << label << ": cpuRegs.cycle";
	EXPECT_EQ(got.regs.CP0.n.Count, want.regs.CP0.n.Count) << label << ": Count";
}

RunResult RunAndCompare(u32 entry_pc, const std::vector<u32>& prog, const std::function<void()>& seed_fn,
	const std::function<void()>& per_pass_fn, const std::vector<MemWindow>& mem_windows, u32 max_iters)
{
	LoadWords(entry_pc, prog);
	intCpu.Reset();

	EXPECT_TRUE(IsBlockCacheActive(entry_pc))
		<< "the EE block cache is off";

	ResetAndSeedBase(entry_pc);
	if (seed_fn)
		seed_fn();
	const EeSnapshot pre = EeSnapshot::Capture(mem_windows);

	RunResult res{};

	// The step interpreter.
	intCpu.Reset();
	DrainBlockCycles();
	pre.Restore();
	if (per_pass_fn)
		per_pass_fn();
	u32 steps = 0;
	while (cpuRegs.pc != kParkingPc && steps < max_iters)
	{
		intCpu.Step();
		++steps;
	}
	EXPECT_EQ(cpuRegs.pc, kParkingPc) << "the step interpreter did not reach the end";
	res.stepped = EeSnapshot::Capture(mem_windows);

	// The cached interpreter, which has to build its blocks.
	intCpu.Reset();
	DrainBlockCycles();
	pre.Restore();
	if (per_pass_fn)
		per_pass_fn();
	const u64 cold_iters = intEeExecuteCachedForTest(kParkingPc, max_iters);
	EXPECT_LT(cold_iters, max_iters) << "the cached interpreter did not reach the end";
	res.cold = EeSnapshot::Capture(mem_windows);

	// And again with those blocks.
	DrainBlockCycles();
	pre.Restore();
	if (per_pass_fn)
		per_pass_fn();
	const u64 warm_iters = intEeExecuteCachedForTest(kParkingPc, max_iters);
	EXPECT_LT(warm_iters, max_iters) << "the cached interpreter did not reach the end again";
	res.warm = EeSnapshot::Capture(mem_windows);

	AssertSnapshotsEqual("cached, first run", res.cold, res.stepped);
	AssertSnapshotsEqual("cached, second run", res.warm, res.stepped);
	return res;
}

u32 RunCachedAndReturnV0(u32 entry_pc)
{
	DrainBlockCycles();
	ResetAndSeedBase(entry_pc);
	const u64 iters = intEeExecuteCachedForTest(kParkingPc, 128);
	EXPECT_LT(iters, 128u);
	EXPECT_EQ(cpuRegs.pc, kParkingPc);
	return cpuRegs.GPR.n.v0.UL[0];
}

void EventHook::Run()
{
	log->push_back(EeSnapshot::Capture({}));
	const bool fires = !fired && cpuRegs.cycle >= fire_at;
	if (fires)
	{
		memWrite32(kSpinData + 4, 1);
		fired = true;
	}
	u64 next = cpuRegs.cycle + period;
	if (!fired && next > fire_at)
		next = fire_at;
	if (++calls % 3 == 0 && rearm_now)
		next = cpuRegs.cycle;
	cpuRegs.nextEventCycle = next;
	if (fires && on_fire)
		on_fire();
}

EventRun RunAndCompareEvents(const char* label, const std::vector<u32>& prog, u64 distance, u64 period, bool die,
	const std::function<void()>& extra, u32 entry_pc, const std::vector<MemWindow>& mem_windows)
{
	EventRun run;
	EventHook hook;
	EventHook::fire_at = distance;
	EventHook::period = period;
	u32 pass = 0;
	const u64 skips_before = NoJITImprovements::GetSpinSkipCountForTest();
	RunAndCompare(
		entry_pc, prog,
		[&]() {
			cpuRegs.CP0.n.Config = kConfigBase | (die ? kConfigDie : 0u);
			cpuRegs.nextEventCycle = std::min(distance, period);
		},
		[&]() {
			memWrite32(kSpinData + 4, 2);
			memWrite32(kSpinData + 8, 0);
			if (extra)
				extra();
			EventHook::fired = false;
			EventHook::calls = 0;
			EventHook::log = &run.events[pass++];
		},
		mem_windows, 1u << 18);
	run.skips = NoJITImprovements::GetSpinSkipCountForTest() - skips_before;

	for (u32 p = 1; p < 3; ++p)
	{
		const std::vector<EeSnapshot>& got = run.events[p];
		const std::vector<EeSnapshot>& want = run.events[0];
		EXPECT_EQ(got.size(), want.size()) << label << " N=" << distance << ": event test count, pass " << p;
		for (size_t i = 0; i < std::min(got.size(), want.size()); ++i)
		{
			const auto diffs = DiffEe(got[i], want[i]);
			EXPECT_TRUE(diffs.empty()) << label << " N=" << distance << ": pass " << p << " event " << i << ": "
									   << (diffs.empty() ? "" : diffs[0]);
			EXPECT_EQ(got[i].regs.cycle, want[i].regs.cycle) << label << " N=" << distance << ": pass " << p
															   << " event " << i;
			if (!diffs.empty() || got[i].regs.cycle != want[i].regs.cycle)
				break;
		}
	}
	return run;
}

} // namespace recompiler_tests
