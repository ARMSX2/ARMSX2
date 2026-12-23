// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// What the EE sees when a VU1 program ends under MTVU.
//
// Under MTVU the VU1 thread runs the programs and the EE thread owns VPU_STAT.
// When the EE applies a program's end (Get_MTVUChanges: every event test,
// twice per launch, vif1VUFinish):
//   - a T-bit stop sets VPU_STAT 0x400 and raises the VU1 interrupt;
//   - an E-bit end clears the VU1 half of VPU_STAT, with Instant VU1 on.
// So an E end clears a T stop left by an earlier program. With Instant VU1
// off a launch sets VPU_STAT 0x100 and schedules its own end from the average
// cycles of the last four programs; with the EE cycle skip on, a launch also
// charges the EE that average.
//
// These run real programs on the VU1 thread and pin what the guest can see:
// VPU_STAT after each kind of end, VIF1 FLUSHE and MSCAL stalling on
// VPU_STAT & 0x500, the cycles a launch charges, and that a save state or an
// MTVU switch taken just after a program ended keeps its end. The last tests
// end a program through each of VU1's compilers (microVU and the
// ahead-of-time tier) and check the EE learns of it.

#if defined(_M_ARM64) || defined(__aarch64__)

#include "harness/RecompilerTestEnvironment.h"
#include "harness/VuEncode.h"
#include "harness/VuTestHarness.h"

#include "Common.h"
#include "Config.h"
#include "Gif_Unit.h"
#include "Hw.h"
#include "MTVU.h"
#include "R5900.h"
#include "SaveState.h"
#include "VU.h"
#include "VUmicro.h"
#include "Vif.h"
#include "Vif_Dma.h"
#include "arm64/vuaot/VuAotLive.h"

#include <atomic>
#include <cstring>
#include <memory>
#include <thread>
#include <utility>
#include <vector>
#include <gtest/gtest.h>

// In pcsx2/arm64/microVU-arm64.cpp, for the tests.
namespace mvu_test_hooks
{
	void ShrinkCacheForTest(int vu_index, size_t bytes_after_start);
	void RestoreCacheGeometry(int vu_index);
} // namespace mvu_test_hooks

namespace vu_capture_internal
{
	void GetCompiledRange(int vu_index, const u8** out_start, const u8** out_end);
} // namespace vu_capture_internal

namespace recompiler_tests {

using namespace vu;

namespace {

constexpr u32 kVu1Bits = 0xFF00;
constexpr u32 kTStop = 0x400;
constexpr u32 kBusy = 0x100;
constexpr u32 kFbrstTe1 = 0x800; // FBRST: a T bit stops VU1
constexpr int kIntcVu1 = 7;

inline VuOp L(u32 lower) { return VuOp{lower, VNOP_U()}; }

// Program start addresses, in instruction pairs.
constexpr u32 kShort = 0; // ends on the E bit at once
constexpr u32 kLong = 4;  // a 30,000-pass loop, then the E bit
constexpr u32 kT = 12;    // a T bit, then the E bit (reached only when FBRST does not stop on T)

std::vector<VuOp> Programs()
{
	std::vector<VuOp> p(16, NopPair());
	p[kShort + 0] = EBitNopPair();
	p[kLong + 0] = L(VIADDIU_L(vi::vi1, vi::vi0, 30000));
	p[kLong + 1] = L(VISUBIU_L(vi::vi1, vi::vi1, 1));
	p[kLong + 2] = L(VIBNE_L(vi::vi1, vi::vi0, -2)); // back to kLong + 1
	p[kLong + 4] = EBitNopPair();
	p[kT + 0] = TBit(NopPair());
	p[kT + 2] = EBitNopPair();
	return p;
}

// A save-state stream over a plain buffer that holds only the MTVU block.
class MtvuBlock final : public SaveStateBase
{
public:
	MtvuBlock(VmStateBuffer& buf, bool saving)
		: SaveStateBase(buf)
		, m_saving(saving)
	{
	}

	void FreezeMem(void* data, int size) override
	{
		if (!size)
			return;
		if (m_saving)
		{
			if (static_cast<u32>(m_idx + size) > m_memory.size())
				m_memory.resize(static_cast<u32>(m_idx + size));
			std::memcpy(&m_memory[m_idx], data, size);
		}
		else
		{
			ASSERT_LE(static_cast<u32>(m_idx + size), m_memory.size());
			std::memcpy(data, &m_memory[m_idx], size);
		}
		m_idx += size;
	}

	bool IsSaving() const override { return m_saving; }

	bool Mtvu() { return mtvuFreeze(); }

private:
	bool m_saving;
};

u32& VpuStat() { return VU0.VI[REG_VPU_STAT].UL; }

// Takes microVU1's place and holds the next program at its start: the VU1
// thread waits in Execute until Finish, or until this object goes away, and
// then runs the program to its end. What a test does before that comes before
// the end, however long either thread is kept off the CPU.
//
// A run asked for by the test's own thread, or by a program on its way out, is
// counted and not made.
class HeldVu1 final : public BaseVUmicroCPU
{
public:
	HeldVu1()
	{
		m_Idx = 1;
		vu1Thread.WaitVU();
		CpuVU1 = this;
	}
	~HeldVu1() override
	{
		Finish();
		CpuVU1 = &CpuMicroVU1;
	}

	void Finish()
	{
		m_go.Post();
		vu1Thread.WaitVU();
	}
	u32 StrayRuns() const { return m_stray_runs; }

	const char* GetShortName() const override { return "heldVU1"; }
	const char* GetLongName() const override { return "microVU1, held"; }
	void Shutdown() override {}
	void Reset() override { CpuMicroVU1.Reset(); }
	void SetStartPC(u32 startPC) override { CpuMicroVU1.SetStartPC(startPC); }
	void Step() override {}
	void Clear(u32 addr, u32 size) override { CpuMicroVU1.Clear(addr, size); }
	void Execute(u32 cycles) override
	{
		if (std::this_thread::get_id() == m_test_thread || m_running)
		{
			m_stray_runs++;
			return;
		}
		m_running = true;
		if (std::exchange(m_hold, false))
			m_go.Wait();
		CpuMicroVU1.Execute(cycles);
		m_running = false;
	}

private:
	const std::thread::id m_test_thread = std::this_thread::get_id();
	Threading::KernelSemaphore m_go;
	std::atomic<u32> m_stray_runs{0};
	bool m_hold = true, m_running = false; // VU1 thread
};

class MtvuEnd : public ::testing::Test
{
protected:
	void SetUp() override
	{
		ASSERT_TRUE(RecompilerTestEnvironment::IsReady());
		ASSERT_TRUE(vu1Thread.IsOpen());
		vu1Thread.WaitVU();

		m_vu_thread = EmuConfig.Speedhacks.vuThread;
		m_rec_vu1 = EmuConfig.Cpu.Recompiler.EnableVU1;
		m_instant = EmuConfig.Speedhacks.vu1Instant;
		m_skip = EmuConfig.Speedhacks.EECycleSkip;
		m_cpu_vu1 = CpuVU1;
		m_vpu_stat = VpuStat();
		m_fbrst = VU0.VI[REG_FBRST].UL;
		m_intc_stat = psHu32(INTC_STAT);
		m_intc_mask = psHu32(INTC_MASK);
		std::memcpy(&m_cpu, &cpuRegs, sizeof(cpuRegs));
		m_vu0_cycle = VU0.cycle;
		m_vif1 = vif1;
		std::memcpy(&m_vif1_regs, &vif1Regs, sizeof(VIFregisters));
		m_micro1 = std::make_unique<u8[]>(VU1_PROGSIZE);
		std::memcpy(m_micro1.get(), VU1.Micro, VU1_PROGSIZE);
		m_vu1 = std::make_unique<u8[]>(sizeof(VURegs));
		std::memcpy(m_vu1.get(), &VU1, sizeof(VURegs));
		m_gif_stat = gifUnit.stat._u32;

		EmuConfig.Cpu.Recompiler.EnableVU1 = true;
		EmuConfig.Speedhacks.vuThread = true;
		EmuConfig.Speedhacks.vu1Instant = true;
		EmuConfig.Speedhacks.EECycleSkip = 0;
		CpuVU1 = &CpuMicroVU1;
		RecompilerTestEnvironment::ResetVuBlockCache(1);
		vu1Thread.Reset();
		vif1Reset();
		VpuStat() &= ~kVu1Bits;
		VU0.VI[REG_FBRST].UL &= ~kVu1Bits;
		psHu32(INTC_STAT) = 0;
		psHu32(INTC_MASK) = 0;
		std::memset(VU1.VI, 0, sizeof(VU1.VI));
		// No GS thread here: with PSE set a launch queues path 1's fake packet
		// for MTGS without sending it.
		gifUnit.stat.PSE = 1;

		const std::vector<VuOp> prog = Programs();
		std::vector<u32> words;
		for (const VuOp& op : prog)
		{
			words.push_back(op.lower);
			words.push_back(op.upper);
		}
		vu1Thread.WriteMicroMem(0, words.data(), static_cast<u32>(words.size() * sizeof(u32)));
		vu1Thread.WaitVU();
	}

	void TearDown() override
	{
		vu1Thread.WaitVU();
		vu1Thread.Get_MTVUChanges();
		EmuConfig.Speedhacks.vuThread = m_vu_thread;
		EmuConfig.Cpu.Recompiler.EnableVU1 = m_rec_vu1;
		EmuConfig.Speedhacks.vu1Instant = m_instant;
		EmuConfig.Speedhacks.EECycleSkip = m_skip;
		CpuVU1 = m_cpu_vu1;
		vu1Thread.Reset();
		VpuStat() = m_vpu_stat;
		VU0.VI[REG_FBRST].UL = m_fbrst;
		psHu32(INTC_STAT) = m_intc_stat;
		psHu32(INTC_MASK) = m_intc_mask;
		std::memcpy(&cpuRegs, &m_cpu, sizeof(cpuRegs));
		VU0.cycle = m_vu0_cycle;
		vif1 = m_vif1;
		std::memcpy(&vif1Regs, &m_vif1_regs, sizeof(VIFregisters));
		std::memcpy(VU1.Micro, m_micro1.get(), VU1_PROGSIZE);
		std::memcpy(&VU1, m_vu1.get(), sizeof(VURegs));
		gifUnit.stat._u32 = m_gif_stat;
		gifUnit.gifPath[GIF_PATH_1].mtvu.fakePackets = 0;
		gifUnit.gifPath[GIF_PATH_1].mtvu.gsPackQueue.reset();
		RecompilerTestEnvironment::ResetVuBlockCache(1);
	}

	// A program end the EE has not applied yet: the VU1 thread ran it, and no
	// Get_MTVUChanges has been called since. Held, because the launch itself
	// looks once more after it has started the VU1 thread.
	static void RunToEnd(u32 pc)
	{
		HeldVu1 held;
		vu1ExecMicro(pc);
	}

	// A T stop of an earlier program, applied: VPU_STAT 0x400 and the VU1 interrupt.
	void TStopApplied()
	{
		VU0.VI[REG_FBRST].UL |= kFbrstTe1;
		RunToEnd(kT);
		vu1Thread.Get_MTVUChanges();
		ASSERT_EQ(VpuStat() & kVu1Bits, kTStop) << "the T stop was not applied";
		ASSERT_NE(psHu32(INTC_STAT) & (1u << kIntcVu1), 0u) << "the T stop raised no VU1 interrupt";
	}

	// A VIF1 command word through VIF1transfer: true if VIF1 stalled waiting for VU1.
	static bool Vif1StallsOn(u32 code)
	{
		vif1Reset();
		// A channel that is running, as in a DMA: the stall then ends the transfer.
		const u32 chcr = vif1ch.chcr._u32;
		vif1ch.chcr.STR = true;
		u32 word = code;
		VIF1transfer(&word, 1, /*TTE=*/true);
		const bool stalled = vif1.waitforvu;
		vif1ch.chcr._u32 = chcr;
		vif1Reset();
		return stalled;
	}

	bool m_vu_thread = false;
	bool m_rec_vu1 = true;
	bool m_instant = true;
	u8 m_skip = 0;
	u32 m_gif_stat = 0;
	BaseVUmicroCPU* m_cpu_vu1 = nullptr;
	u32 m_vpu_stat = 0, m_fbrst = 0, m_intc_stat = 0, m_intc_mask = 0;
	cpuRegisters m_cpu{};
	u64 m_vu0_cycle = 0;
	vifStruct m_vif1{};
	VIFregisters m_vif1_regs{};
	std::unique_ptr<u8[]> m_micro1;
	std::unique_ptr<u8[]> m_vu1;
};

constexpr u32 kFlushE = 0x10000000u;
constexpr u32 MsCal(u32 pc) { return 0x14000000u | pc; }

// An E end with nothing stopped leaves VPU_STAT's VU1 half clear, and VIF1
// does not wait for VU1.
TEST_F(MtvuEnd, EEndsLeaveVpuStatClear)
{
	for (int i = 0; i < 8; i++)
	{
		vu1ExecMicro(i & 1 ? kShort : kLong);
		if (i & 2)
			vu1Thread.WaitVU();
		vu1Thread.Get_MTVUChanges();
		EXPECT_EQ(VpuStat() & kVu1Bits, 0u) << "launch " << i;
	}
	vu1Thread.WaitVU();
	vu1Thread.Get_MTVUChanges();
	EXPECT_EQ(VpuStat() & kVu1Bits, 0u);
	EXPECT_FALSE(Vif1StallsOn(kFlushE));
}

// A T stop, once applied, holds until something ends or restarts VU1: FLUSHE
// and MSCAL stall on it, however often the EE looks.
TEST_F(MtvuEnd, AnAppliedTStopStallsFlushEAndMscal)
{
	TStopApplied();
	for (int i = 0; i < 4; i++)
		vu1Thread.Get_MTVUChanges();
	EXPECT_EQ(VpuStat() & kVu1Bits, kTStop);
	EXPECT_TRUE(Vif1StallsOn(kFlushE)) << "FLUSHE ran past a T stop";
	EXPECT_EQ(VpuStat() & kVu1Bits, kTStop);
	EXPECT_TRUE(Vif1StallsOn(MsCal(kShort))) << "MSCAL ran past a T stop";
}

// Review case: the T stop of an earlier program is applied at the next launch
// (the launch clears VPU_STAT's VU1 half, then applies what the VU1 thread
// flagged), and that later program's E end, applied after it, clears it.
TEST_F(MtvuEnd, ALaterEEndClearsATStopLeftByAnEarlierProgram)
{
	VU0.VI[REG_FBRST].UL |= kFbrstTe1;
	RunToEnd(kT); // the T stop, not applied
	ASSERT_EQ(VpuStat() & kVu1Bits, 0u);
	{
		HeldVu1 held;
		vu1ExecMicro(kShort); // applies the T stop on its way in
		EXPECT_EQ(VpuStat() & kVu1Bits, kTStop) << "the launch did not apply the earlier T stop";
		EXPECT_NE(psHu32(INTC_STAT) & (1u << kIntcVu1), 0u);
	}
	vu1Thread.Get_MTVUChanges();
	EXPECT_EQ(VpuStat() & kVu1Bits, 0u) << "the later program's E end left the T stop set";
	EXPECT_FALSE(Vif1StallsOn(kFlushE)) << "FLUSHE waits on a T stop a later program's end cleared";
}

// The same, with the T stop applied by an event test before the next launch:
// the launch clears it, and the E end keeps it clear.
TEST_F(MtvuEnd, ALaunchAfterAnAppliedTStopClearsIt)
{
	TStopApplied();
	vu1ExecMicro(kShort);
	EXPECT_EQ(VpuStat() & kVu1Bits, 0u);
	vu1Thread.WaitVU();
	vu1Thread.Get_MTVUChanges();
	EXPECT_EQ(VpuStat() & kVu1Bits, 0u);
}

// E ends taken in while VPU_STAT was clear do not clear a T stop applied after them.
TEST_F(MtvuEnd, EEndsBeforeATStopDoNotClearIt)
{
	for (int i = 0; i < 4; i++)
		RunToEnd(kShort);
	vu1Thread.Get_MTVUChanges();
	RunToEnd(kShort); // not applied before the T stop
	TStopApplied();
	vu1Thread.Get_MTVUChanges();
	EXPECT_EQ(VpuStat() & kVu1Bits, kTStop) << "an E end from before the T stop cleared it";
}

// With Instant VU1 off a launch sets VPU_STAT busy and schedules the end from
// the average of the last four programs' cycles; the E end does not clear busy.
TEST_F(MtvuEnd, InstantOffSchedulesTheEndFromTheLastFourPrograms)
{
	for (int i = 0; i < 4; i++)
		RunToEnd(kLong);
	vu1Thread.Get_MTVUChanges();
	EmuConfig.Speedhacks.vu1Instant = false;
	u32 before = 0;
	for (auto& c : vu1Thread.vuCycles)
		before += c.load();
	before = std::max(before >> 2, 4u);
	cpuRegs.interrupt &= ~(1u << VU_MTVU_BUSY);
	const u32 cycle0 = cpuRegs.cycle;
	{
		// The average the launch reads does not hold the program it launches.
		HeldVu1 held;
		vu1ExecMicro(kShort);
	}
	EXPECT_EQ(cpuRegs.cycle, cycle0) << "a launch charged the EE with the cycle skip off";
	EXPECT_EQ(VpuStat() & kVu1Bits, kBusy);
	ASSERT_NE(cpuRegs.interrupt & (1u << VU_MTVU_BUSY), 0u) << "no end scheduled";
	EXPECT_EQ(cpuRegs.eCycle[VU_MTVU_BUSY], before);
	vu1Thread.Get_MTVUChanges();
	EXPECT_EQ(VpuStat() & kVu1Bits, kBusy) << "the E end cleared busy with Instant VU1 off";
	EXPECT_TRUE(Vif1StallsOn(kFlushE));
}

// Instant VU1 switched on while a launch made with it off is still busy: the
// E ends from before that launch do not clear busy; the launched program's
// own end does.
TEST_F(MtvuEnd, InstantOnWhileBusyWaitsForTheProgramsOwnEnd)
{
	for (int i = 0; i < 4; i++)
		RunToEnd(kShort);
	vu1Thread.Get_MTVUChanges(); // taken in with VPU_STAT clear
	EmuConfig.Speedhacks.vu1Instant = false;
	{
		HeldVu1 held;
		vu1ExecMicro(kShort);
		ASSERT_EQ(VpuStat() & kVu1Bits, kBusy);
		EmuConfig.Speedhacks.vu1Instant = true;
		vu1Thread.Get_MTVUChanges();
		EXPECT_EQ(VpuStat() & kVu1Bits, kBusy) << "an end from before the launch cleared busy";
	}
	vu1Thread.Get_MTVUChanges();
	EXPECT_EQ(VpuStat() & kVu1Bits, 0u) << "the program's own end did not clear busy";
}

// With Instant VU1 off, busy stays set from a launch to its scheduled end, and
// the program is the VU1 thread's. A microVU reset in that time (the EE cycle
// rate and a full VU0 code cache reset VU0, a settings change resets both VUs)
// starts nothing on VU1 and leaves busy to its event.
TEST_F(MtvuEnd, AResetWhileVu1IsBusyLeavesVu1Alone)
{
	EmuConfig.Speedhacks.vu1Instant = false;
	HeldVu1 vu1;
	vu1ExecMicro(kShort);
	ASSERT_EQ(VpuStat() & kVu1Bits, kBusy);
	CpuMicroVU0.Reset();
	EXPECT_EQ(vu1.StrayRuns(), 0u) << "VU0's reset ran VU1 beside the VU1 thread";
	EXPECT_EQ(VpuStat() & kVu1Bits, kBusy) << "VU0's reset ended VU1's busy time";

	vu1.Finish();
	VpuStat() |= kBusy;
	CpuVU1->Reset();
	EXPECT_EQ(vu1.StrayRuns(), 0u) << "VU1's reset ran VU1 after its program had ended";
	EXPECT_EQ(VpuStat() & kVu1Bits, kBusy) << "VU1's reset ended VU1's busy time";
}

// A program that leaves VU1's code cache full resets it from the VU1 thread, on
// its way out. That starts nothing on VU1 either, and leaves the EE's VPU_STAT alone.
TEST_F(MtvuEnd, AProgramThatFillsTheCodeCacheRunsOnce)
{
	struct Geometry
	{
		~Geometry() { mvu_test_hooks::RestoreCacheGeometry(1); }
	} restore; // TearDown resets VU1, which takes the restored size

	mvu_test_hooks::ShrinkCacheForTest(1, 16); // any program fills it
	RecompilerTestEnvironment::ResetVuBlockCache(1);
	EmuConfig.Speedhacks.vu1Instant = false;
	HeldVu1 vu1;
	vu1ExecMicro(kShort);
	ASSERT_EQ(VpuStat() & kVu1Bits, kBusy);
	const u32 ends = vu1Thread.m_ato_ends.load();
	vu1.Finish();
	EXPECT_EQ(vu1Thread.m_ato_ends.load(), ends + 1);
	const u8 *start = nullptr, *end = nullptr;
	vu_capture_internal::GetCompiledRange(1, &start, &end);
	EXPECT_EQ(start, end) << "the full cache was not reset, so this shows nothing";
	EXPECT_EQ(vu1.StrayRuns(), 0u) << "the reset ran VU1 inside the program's own exit";
	EXPECT_EQ(VpuStat() & kVu1Bits, kBusy) << "the VU1 thread changed VPU_STAT";
}

// With the EE cycle skip on, a launch charges the EE the average of the last
// four programs (at most 3000) times the skip; with it off, nothing.
TEST_F(MtvuEnd, CycleSkipChargesTheLastFourProgramsAverage)
{
	for (int i = 0; i < 4; i++)
		RunToEnd(kShort);
	u32 before = 0;
	for (auto& c : vu1Thread.vuCycles)
		before += c.load();
	before = std::min(std::max(before >> 2, 4u), 3000u);
	const u32 cycle0 = cpuRegs.cycle;
	vu1ExecMicro(kShort);
	EXPECT_EQ(cpuRegs.cycle, cycle0);

	EmuConfig.Speedhacks.EECycleSkip = 2;
	const u32 cycle1 = cpuRegs.cycle;
	vu1ExecMicro(kShort);
	vu1Thread.WaitVU();
	EXPECT_EQ(cpuRegs.cycle - cycle1, 2 * before);
}

// A save state taken after a program ended, before the EE applied the end,
// keeps the end: loaded, the next Get_MTVUChanges applies it.
TEST_F(MtvuEnd, ASaveStateKeepsAnEndNotYetApplied)
{
	VU0.VI[REG_FBRST].UL |= kFbrstTe1;
	RunToEnd(kT);
	{
		HeldVu1 held;
		vu1ExecMicro(kShort);
		ASSERT_EQ(VpuStat() & kVu1Bits, kTStop) << "the launch did not apply the earlier T stop";
	}

	SaveStateBase::VmStateBuffer block;
	{
		MtvuBlock saver(block, true);
		ASSERT_TRUE(saver.Mtvu());
	}
	vu1Thread.Get_MTVUChanges();
	EXPECT_EQ(VpuStat() & kVu1Bits, 0u);

	VpuStat() |= kTStop; // the VU registers' own block would restore this
	{
		MtvuBlock loader(block, false);
		ASSERT_TRUE(loader.Mtvu());
	}
	EXPECT_EQ(VpuStat() & kVu1Bits, kTStop);
	vu1Thread.Get_MTVUChanges();
	EXPECT_EQ(VpuStat() & kVu1Bits, 0u) << "the loaded state lost the program's end";
}

// The control: a save state with no end pending loads with the T stop held.
TEST_F(MtvuEnd, ASaveStateWithNoEndPendingKeepsTheTStop)
{
	TStopApplied();
	SaveStateBase::VmStateBuffer block;
	{
		MtvuBlock saver(block, true);
		ASSERT_TRUE(saver.Mtvu());
	}
	{
		MtvuBlock loader(block, false);
		ASSERT_TRUE(loader.Mtvu());
	}
	vu1Thread.Get_MTVUChanges();
	EXPECT_EQ(VpuStat() & kVu1Bits, kTStop);
}

// MTVU switched off as a settings change does it (WaitVU, then the switch
// hook) just after a program ended: its end is not lost, and once applied the
// T stop it followed is clear.
TEST_F(MtvuEnd, SwitchingMtvuOffKeepsAnEndNotYetApplied)
{
	VU0.VI[REG_FBRST].UL |= kFbrstTe1;
	RunToEnd(kT);
	{
		HeldVu1 held;
		vu1ExecMicro(kShort);
		ASSERT_EQ(VpuStat() & kVu1Bits, kTStop) << "the launch did not apply the earlier T stop";
	}
	EmuConfig.Speedhacks.vuThread = false;
	vif1MtvuChanged(true);
	vu1Thread.Get_MTVUChanges(); // as vif1VUFinish calls it with MTVU off
	EXPECT_EQ(VpuStat() & kVu1Bits, 0u);
	EmuConfig.Speedhacks.vuThread = true;
	vif1MtvuChanged(false);
}

// E ends the EE took in under MTVU do not reach VU1 state set after MTVU was
// switched off, or after it was switched back on.
TEST_F(MtvuEnd, EndsFromBeforeASwitchDoNotClearLaterState)
{
	for (int i = 0; i < 4; i++)
		RunToEnd(kShort);
	vu1Thread.Get_MTVUChanges(); // taken in with VPU_STAT clear
	EmuConfig.Speedhacks.vuThread = false;
	vif1MtvuChanged(true);
	VpuStat() |= kBusy; // as a launch without MTVU sets it
	vu1Thread.Get_MTVUChanges();
	EXPECT_EQ(VpuStat() & kVu1Bits, kBusy) << "an MTVU end cleared VU1 busy after MTVU was off";
	VpuStat() &= ~kVu1Bits;
	EmuConfig.Speedhacks.vuThread = true;
	vif1MtvuChanged(false);
	VpuStat() |= kTStop; // left by the plain recompiler
	vu1Thread.Get_MTVUChanges();
	EXPECT_EQ(VpuStat() & kVu1Bits, kTStop) << "an end from before the switches cleared a later T stop";
}

// ---------------------------------------------------------------------------
// The E end through each compiler. These run VU1 on the test thread through
// the harness, with MTVU on, so the compiled code takes the MTVU exits.
// ---------------------------------------------------------------------------

std::vector<VuOp> CountedLoop()
{
	std::vector<VuOp> p;
	p.push_back(L(VIADDIU_L(vi::vi1, vi::vi0, 10)));
	p.push_back(VuOp{0x8000033c, VADD_U(mask::xyzw, vf::vf3, vf::vf3, vf::vf4)});
	p.push_back(VuOp{VISUBIU_L(vi::vi1, vi::vi1, 1), VMUL_U(mask::xyzw, vf::vf5, vf::vf3, vf::vf4)});
	p.push_back(L(VIBNE_L(vi::vi1, vi::vi0, -3)));
	p.push_back(NopPair());
	p.push_back(EBitNopPair());
	return p;
}

void TStopViaFlag()
{
	vu1Thread.mtvuInterrupts.store(VU_Thread::InterruptFlagVUTBit);
	vu1Thread.Get_MTVUChanges();
}

class MtvuEndCompiled : public ::testing::Test
{
protected:
	void SetUp() override
	{
		ASSERT_TRUE(RecompilerTestEnvironment::IsReady());
		vu1Thread.WaitVU();
		m_vu_thread = EmuConfig.Speedhacks.vuThread;
		m_rec_vu1 = EmuConfig.Cpu.Recompiler.EnableVU1;
		m_instant = EmuConfig.Speedhacks.vu1Instant;
		m_aot = EmuConfig.Cpu.Recompiler.EnableVUAot;
		m_vpu_stat = VpuStat();
		m_intc_stat = psHu32(INTC_STAT);
		m_intc_mask = psHu32(INTC_MASK);
		EmuConfig.Cpu.Recompiler.EnableVU1 = true;
		EmuConfig.Speedhacks.vuThread = true;
		psHu32(INTC_MASK) = 0;
		vu1Thread.Reset();
		RecompilerTestEnvironment::ResetVuBlockCache(1);
	}

	void TearDown() override
	{
		vuaot::live::SetTierUpRuns(vuaot::live::kTierUpRuns);
		vuaot::live::SetSynchronous(false);
		EmuConfig.Speedhacks.vuThread = m_vu_thread;
		EmuConfig.Cpu.Recompiler.EnableVU1 = m_rec_vu1;
		EmuConfig.Speedhacks.vu1Instant = m_instant;
		EmuConfig.Cpu.Recompiler.EnableVUAot = m_aot;
		vu1Thread.Reset();
		VpuStat() = m_vpu_stat;
		psHu32(INTC_STAT) = m_intc_stat;
		psHu32(INTC_MASK) = m_intc_mask;
		RecompilerTestEnvironment::ResetVuBlockCache(1);
	}

	// Runs the loop `runs` times through the harness (the first run compiles;
	// with the tier on, later runs tier up). Before each run the EE has applied
	// a T stop; with Instant VU1 on the EE's next look after the E end clears
	// VPU_STAT's VU1 half, with it off the end leaves VPU_STAT alone.
	void CheckEveryRun(u32 runs)
	{
		VuTestHarness h(1);
		h.SetVf(3, 1.0f, 2.0f, 3.0f, 4.0f);
		h.SetVf(4, 0.5f, 0.25f, 1.5f, 1.0f);
		h.LoadProgram(CountedLoop());
		h.RunNoDiff();
		for (u32 i = 0; i < runs; i++)
		{
			SCOPED_TRACE(i);
			for (bool instant : {true, false})
			{
				EmuConfig.Speedhacks.vu1Instant = instant;
				vu1Thread.Get_MTVUChanges();
				TStopViaFlag();
				ASSERT_EQ(VpuStat() & kVu1Bits, kTStop);
				vu1Thread.Get_MTVUChanges();
				EXPECT_EQ(VpuStat() & kVu1Bits, kTStop) << "cleared with no program run";
				// The harness marks VU1 running before it enters the program.
				h.RunJitPreserveBlockCache();
				vu1Thread.Get_MTVUChanges();
				if (instant)
					EXPECT_EQ(VpuStat() & kVu1Bits, 0u) << "the E end did not reach the EE";
				else
					EXPECT_NE(VpuStat() & kVu1Bits, 0u) << "the E end cleared VPU_STAT with Instant VU1 off";
				VpuStat() &= ~kVu1Bits;
			}
		}
	}

	bool m_vu_thread = false, m_rec_vu1 = true, m_instant = true, m_aot = false;
	u32 m_vpu_stat = 0, m_intc_stat = 0, m_intc_mask = 0;
};

TEST_F(MtvuEndCompiled, MicroVuEEndReachesTheEe)
{
	EmuConfig.Cpu.Recompiler.EnableVUAot = false;
	CheckEveryRun(4);
}

TEST_F(MtvuEndCompiled, AheadOfTimeEEndReachesTheEe)
{
	EmuConfig.Cpu.Recompiler.EnableVUAot = true;
	vuaot::live::SetSynchronous(true);
	vuaot::live::SetTierUpRuns(2);
	const vuaot::live::Stats before = vuaot::live::GetStats();
	CheckEveryRun(6);
	const vuaot::live::Stats after = vuaot::live::GetStats();
	EXPECT_EQ(after.tierUps - before.tierUps, 1u) << "the program never tiered up, so the tier's E exit did not run";
	EXPECT_GE(after.regions - before.regions, 1u);
}

} // namespace

} // namespace recompiler_tests

#endif
