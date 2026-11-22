// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Where the IOP thread runs, and whether it is offered at all.
//
// Three groups:
//   1. The performance tier: which processors count as the fast ones. The tables are the cpu_capacity
//      values read off real devices (SD865, MQ65, Dimensity 8300, M2 Max), so the masks in these
//      tests are the masks those devices produce. The RK3562 and SD662 tables are written from their
//      known topology (a cluster of four equal A53s, and four A73 beside four A53).
//   2. ResolveMode fed from those masks, so the core-count rule is checked against what a device's
//      topology yields and not against a count typed into the test.
//   3. The IOP thread's own handle, the game database's GS split rule, and the default.

#include <gtest/gtest.h>

#include "Config.h"
#include "IopThread/IopPlacement.h"
#include "IopThread/IopThreadMode.h"
#include "IopThreadTestSupport.h"
#include "VMManager.h"

#include <algorithm>
#include <bit>
#include <vector>

namespace
{
	using IopThread::CpuCapacity;
	using IopThread::HostCpuInfo;
	using IopThread::MakeHostInfo;
	using IopThread::PerformanceMask;

	// n processors numbered from `first`, all with the same capacity.
	void Add(std::vector<CpuCapacity>& cpus, u32 first, u32 count, u32 capacity)
	{
		for (u32 i = 0; i < count; i++)
			cpus.push_back({first + i, capacity, true});
	}

	std::vector<CpuCapacity> Sd865()
	{
		std::vector<CpuCapacity> cpus;
		Add(cpus, 0, 4, 284); // A55
		Add(cpus, 4, 3, 871); // A77
		Add(cpus, 7, 1, 1024); // A77 prime
		return cpus;
	}

	std::vector<CpuCapacity> Mq65()
	{
		std::vector<CpuCapacity> cpus;
		Add(cpus, 0, 4, 611); // A53
		Add(cpus, 4, 4, 1024); // A73
		return cpus;
	}

	std::vector<CpuCapacity> Dimensity8300()
	{
		std::vector<CpuCapacity> cpus;
		Add(cpus, 0, 4, 221); // A510
		Add(cpus, 4, 3, 996); // A715
		Add(cpus, 7, 1, 1024); // A715 prime
		return cpus;
	}

	std::vector<CpuCapacity> M2Max()
	{
		std::vector<CpuCapacity> cpus;
		Add(cpus, 0, 4, 561); // efficiency
		Add(cpus, 4, 8, 1024); // performance
		return cpus;
	}

	std::vector<CpuCapacity> Rk3562()
	{
		std::vector<CpuCapacity> cpus;
		Add(cpus, 0, 4, 1024); // 4 x A53 in one cluster
		return cpus;
	}

	std::vector<CpuCapacity> Sd662()
	{
		std::vector<CpuCapacity> cpus;
		Add(cpus, 0, 4, 400); // A53
		Add(cpus, 4, 4, 1024); // A73
		return cpus;
	}

	// The RG 55G1: two Cortex-A78 (cpu6-7) and six Cortex-A55 (cpu0-5).
	std::vector<CpuCapacity> Rg55g1()
	{
		std::vector<CpuCapacity> cpus;
		Add(cpus, 0, 6, 280); // A55
		Add(cpus, 6, 2, 1024); // A78
		return cpus;
	}

	Pcsx2Config Requested(bool lockstep, bool mtvu)
	{
		Pcsx2Config config;
		config.Speedhacks.iopThread = true;
		config.Speedhacks.iopThreadLockstep = lockstep;
		config.Speedhacks.vuThread = mtvu;
		return config;
	}

	IopThreadMode ResolveFor(const std::vector<CpuCapacity>& cpus, bool lockstep, bool mtvu)
	{
		const HostCpuInfo host = MakeHostInfo(true, static_cast<u32>(cpus.size()), PerformanceMask(cpus));
		return IopThread::ResolveMode(Requested(lockstep, mtvu), host, {});
	}
} // namespace

TEST(IopThreadPerformanceMask, TheSd865TierIsTheFourBigCores)
{
	// The three A77 are at 0.85 of the prime core, the A55 at 0.28.
	EXPECT_EQ(PerformanceMask(Sd865()), 0xF0u);
}

TEST(IopThreadPerformanceMask, TheMq65TierIsTheFourGoldCores)
{
	EXPECT_EQ(PerformanceMask(Mq65()), 0xF0u);
}

TEST(IopThreadPerformanceMask, TheDimensity8300TierIsTheFourBigCores)
{
	EXPECT_EQ(PerformanceMask(Dimensity8300()), 0xF0u);
}

TEST(IopThreadPerformanceMask, TheM2MaxTierIsTheEightPerformanceCores)
{
	EXPECT_EQ(PerformanceMask(M2Max()), 0xFF0u);
}

TEST(IopThreadPerformanceMask, AClusterOfIdenticalCoresIsAllTier)
{
	// The RK3562 has nothing slower to keep away from, so every core is in the tier.
	EXPECT_EQ(PerformanceMask(Rk3562()), 0xFu);
}

TEST(IopThreadPerformanceMask, TheCutIsAtThreeQuartersOfTheFastestCore)
{
	std::vector<CpuCapacity> cpus;
	Add(cpus, 0, 1, 1024);
	Add(cpus, 1, 1, 768); // exactly 0.75 x 1024: in
	Add(cpus, 2, 1, 767); // one below: out
	EXPECT_EQ(PerformanceMask(cpus), 0x3u);
}

TEST(IopThreadPerformanceMask, AMidTierBelowThePrimeCoreStaysInUntilItFallsUnderTheCut)
{
	// A715 at 855 beside an X3 at 1024 is 0.83; an A510 at 280 is 0.27.
	std::vector<CpuCapacity> cpus;
	Add(cpus, 0, 3, 280);
	Add(cpus, 3, 4, 855);
	Add(cpus, 7, 1, 1024);
	EXPECT_EQ(PerformanceMask(cpus), 0xF8u);
}

TEST(IopThreadPerformanceMask, TheBitIsTheProcessorNumberAndNotThePositionInTheList)
{
	// Linux ids need not be contiguous or in order: a core can be offline, or numbered by cluster.
	std::vector<CpuCapacity> cpus = {{9, 1024, true}, {2, 300, true}, {5, 1000, true}, {0, 290, true}};
	EXPECT_EQ(PerformanceMask(cpus), (1ull << 9) | (1ull << 5));
}

TEST(IopThreadPerformanceMask, TheSecondThreadOfACoreIsNeverCounted)
{
	std::vector<CpuCapacity> cpus = {{0, 1024, true}, {1, 1024, false}, {2, 1024, true}, {3, 1024, false}};
	EXPECT_EQ(PerformanceMask(cpus), 0x5u);
}

TEST(IopThreadPerformanceMask, CoresThatCannotBeReadGiveNoTier)
{
	// All-zero capacities mean "cannot tell the clusters apart": the caller must not confine anything.
	std::vector<CpuCapacity> cpus;
	Add(cpus, 0, 8, 0);
	EXPECT_EQ(PerformanceMask(cpus), 0u);
	EXPECT_EQ(PerformanceMask({}), 0u);
}

TEST(IopThreadPerformanceMask, AProcessorWithNoReadingIsNotInTheTier)
{
	std::vector<CpuCapacity> cpus;
	Add(cpus, 0, 3, 1024);
	Add(cpus, 3, 1, 0);
	EXPECT_EQ(PerformanceMask(cpus), 0x7u);
}

TEST(IopThreadHostInfo, TheCountIsTheNumberOfBitsInTheMask)
{
	const HostCpuInfo host = MakeHostInfo(true, 12, 0xFF0);
	EXPECT_EQ(host.performance_cores, 8u);
	EXPECT_EQ(host.total_cores, 12u);
	EXPECT_TRUE(host.is_arm64);
	EXPECT_EQ(MakeHostInfo(true, 8, 0).performance_cores, 0u);
	EXPECT_FALSE(MakeHostInfo(false, 8, 0xF0).is_arm64);
}

TEST(IopThreadResolveFromMask, TheBigCoreDevicesAreOn)
{
	for (const bool mtvu : {true, false})
	{
		EXPECT_EQ(ResolveFor(Sd865(), false, mtvu), IopThreadMode::Threaded);
		EXPECT_EQ(ResolveFor(Mq65(), false, mtvu), IopThreadMode::Threaded);
		EXPECT_EQ(ResolveFor(Dimensity8300(), false, mtvu), IopThreadMode::Threaded);
		EXPECT_EQ(ResolveFor(M2Max(), false, mtvu), IopThreadMode::Threaded);
		EXPECT_EQ(ResolveFor(Sd662(), false, mtvu), IopThreadMode::Threaded);
	}
}

TEST(IopThreadResolveFromMask, FourEqualCoresLeaveNoSpareCoreAndResolveOff)
{
	// The RK3562: the tier is all four cores, which is enough for the threads and leaves none for the
	// OS, the GS back thread and the audio callback.
	EXPECT_EQ(PerformanceMask(Rk3562()), 0xFu);
	EXPECT_EQ(ResolveFor(Rk3562(), false, true), IopThreadMode::Off);
	EXPECT_EQ(ResolveFor(Rk3562(), false, false), IopThreadMode::Off);
}

TEST(IopThreadResolveFromMask, TheRk3562StillRunsLockstep)
{
	EXPECT_EQ(ResolveFor(Rk3562(), true, true), IopThreadMode::Lockstep);
}

TEST(IopThreadResolveFromMask, ADeviceWithFewerFastCoresThanThreadsIsStillThreaded)
{
	// Three fast cores and five slow ones: a tier of three cannot hold the EE, the GS, the VU1 thread and the IOP, so
	// the planner puts the IOP thread on the slow ones. Eight cores leave two for the rest.
	std::vector<CpuCapacity> cpus;
	Add(cpus, 0, 5, 300);
	Add(cpus, 5, 3, 1024);
	EXPECT_EQ(PerformanceMask(cpus), 0xE0u);
	EXPECT_EQ(ResolveFor(cpus, false, true), IopThreadMode::Threaded);
	EXPECT_EQ(ResolveFor(cpus, false, false), IopThreadMode::Threaded);
}

TEST(IopThreadResolveFromMask, TheRg55g1HasTwoBigCoresAndIsThreadedWithTheIopThreadOnTheLittleOnes)
{
	const std::vector<CpuCapacity> cpus = Rg55g1();
	EXPECT_EQ(PerformanceMask(cpus), 0xC0u);
	for (const bool mtvu : {true, false})
	{
		EXPECT_EQ(ResolveFor(cpus, false, mtvu), IopThreadMode::Threaded);
		// The planner puts the thread on the little ones, which is what makes Threaded safe there
		// (placement_planner_tests.cpp).
	}
}

TEST(IopThreadResolveFromMask, AHostWithTwoBigAndTwoLittleCoresStillHasNoCoreToSpare)
{
	std::vector<CpuCapacity> cpus;
	Add(cpus, 0, 2, 280);
	Add(cpus, 2, 2, 1024);
	EXPECT_EQ(ResolveFor(cpus, false, false), IopThreadMode::Off);
}

TEST(IopThreadResolveFromMask, ADeviceWhoseCoresCannotBeReadIsOffForThreadedAndOnForLockstep)
{
	std::vector<CpuCapacity> cpus;
	Add(cpus, 0, 8, 0);
	EXPECT_EQ(ResolveFor(cpus, false, true), IopThreadMode::Off);
	EXPECT_EQ(ResolveFor(cpus, true, true), IopThreadMode::Lockstep);
}

TEST(IopThreadResolveFromMask, TheRealHostIsDescribedByItsOwnMask)
{
	const HostCpuInfo host = IopThread::CurrentHostInfo();
	EXPECT_EQ(host.performance_cores, static_cast<u32>(std::popcount(VMManager::Internal::GetPerformanceCoreMask())));
	EXPECT_EQ(host.performance_cores, VMManager::Internal::GetPerformanceCoreCount());
}

namespace
{
	// The CPU the test may pin to: one the process is allowed to run on.
	int AllowedCpu()
	{
		const u64 mask = Threading::ThreadHandle::GetForCallingThread().GetAffinity();
		return mask ? std::countr_zero(mask) : -1;
	}
} // namespace

TEST(IopThreadHandle, ARunningThreadHasAHandleThatCanBePlaced)
{
	iopt::SettingsGuard guard;
	EXPECT_FALSE(static_cast<bool>(IopThread::g_thread.GetThreadHandle()));

	iopt::StartLockstep();
	ASSERT_TRUE(IopThread::g_thread.IsRunning());
	const Threading::ThreadHandle& handle = IopThread::g_thread.GetThreadHandle();
	ASSERT_TRUE(static_cast<bool>(handle));

	const int cpu = AllowedCpu();
	if (cpu < 0)
		GTEST_SKIP() << "this platform cannot read thread affinities";
	// The thread was created by this one, so it began with this thread's mask.
	const u64 before = handle.GetAffinity();
	EXPECT_NE(before, 0u);

	ASSERT_TRUE(handle.SetAffinity(1ull << cpu));
	EXPECT_EQ(handle.GetAffinity(), 1ull << cpu);
	// Putting it back to "any" must not leave it on the one core.
	ASSERT_TRUE(handle.SetAffinity(before));
	EXPECT_EQ(handle.GetAffinity(), before);

	IopThread::StopThread();
	EXPECT_FALSE(static_cast<bool>(IopThread::g_thread.GetThreadHandle()));
}

TEST(IopThreadHandle, TheStartCountChangesWithEveryStart)
{
	iopt::SettingsGuard guard;
	const u32 never = IopThread::g_thread.StartCount();

	iopt::StartLockstep();
	const u32 first = IopThread::g_thread.StartCount();
	EXPECT_NE(first, never);

	IopThread::StopThread();
	iopt::StartLockstep();
	const u32 second = IopThread::g_thread.StartCount();
	EXPECT_NE(second, first);
	IopThread::StopThread();
}

// ---------------------------------------------------------------- the GS split and the IOP thread

TEST(IopThreadGsSplit, FourPerformanceCoresSplitWithoutAnIopThread)
{
	// EE, VU1, GS front and GS back, and a slower core left over.
	EXPECT_TRUE(IopThread::GsSplitFits(4, 8, false));
	EXPECT_TRUE(IopThread::GsSplitFits(5, 8, false));
	EXPECT_FALSE(IopThread::GsSplitFits(3, 8, false));
}

TEST(IopThreadGsSplit, AConcurrentIopThreadNeedsAFifthPerformanceCore)
{
	// The measured result: four big cores and the IOP thread, the split was slower than one GS thread.
	EXPECT_FALSE(IopThread::GsSplitFits(4, 8, true)); // SD865, MQ65, Dimensity 8300
	EXPECT_TRUE(IopThread::GsSplitFits(5, 8, true));
	EXPECT_TRUE(IopThread::GsSplitFits(8, 12, true)); // M2 Max
	EXPECT_FALSE(IopThread::GsSplitFits(2, 8, true)); // RG 55G1
}

TEST(IopThreadGsSplit, ATierThatIsEveryProcessorHasNothingSlowerToKeepTheRestOn)
{
	EXPECT_FALSE(IopThread::GsSplitFits(8, 8, false));
	EXPECT_FALSE(IopThread::GsSplitFits(8, 8, true));
	EXPECT_FALSE(IopThread::GsSplitFits(4, 4, false));
}

TEST(IopThreadGsSplit, ASettingThatNeverRunsCostsNoCore)
{
	// An x86 Linux hybrid with four P-cores and E-cores, the IOP thread setting on (a player turned it on, or the game
	// database did): ResolveMode gives Off on x86, and the split keeps the four-core answer. CanSplitGS feeds the helper
	// this ResolveMode answer.
	IopThread::HostCpuInfo x86_hybrid;
	x86_hybrid.is_arm64 = false;
	x86_hybrid.total_cores = 12;
	x86_hybrid.performance_cores = 4;
	Pcsx2Config config;
	config.Speedhacks.iopThread = true;
	const bool threaded = IopThread::ResolveMode(config, x86_hybrid, {}) == IopThreadMode::Threaded;
	EXPECT_FALSE(threaded);
	EXPECT_TRUE(IopThread::GsSplitFits(x86_hybrid.performance_cores, x86_hybrid.total_cores, threaded));

	// The same four fast cores on an ARM64 phone that does run the thread: no split.
	IopThread::HostCpuInfo arm_phone = x86_hybrid;
	arm_phone.is_arm64 = true;
	arm_phone.total_cores = 8;
	const bool arm_threaded = IopThread::ResolveMode(config, arm_phone, {}) == IopThreadMode::Threaded;
	EXPECT_TRUE(arm_threaded);
	EXPECT_FALSE(IopThread::GsSplitFits(arm_phone.performance_cores, arm_phone.total_cores, arm_threaded));

	// And one that cannot run it (one fast core): not Threaded, and too few cores for the split either way.
	IopThread::HostCpuInfo one_fast = arm_phone;
	one_fast.performance_cores = 1;
	EXPECT_NE(IopThread::ResolveMode(config, one_fast, {}), IopThreadMode::Threaded);
}

// ---------------------------------------------------------------- the IOP thread default and the ordered pin

namespace
{
	// The MQ65 with cpu6 and cpu7 offline, as the study simulated the RG 55G1: cpu0-3 are A53 and cpu4-5 are A73. Offline
	// processors are not in the table, so it holds six.
	std::vector<IopThread::CpuCapacity> Mq65TwoFast()
	{
		std::vector<CpuCapacity> cpus;
		Add(cpus, 0, 4, 611); // A53
		Add(cpus, 4, 2, 1024); // A73
		return cpus;
	}

	// The MQ65 with cpu7 offline.
	std::vector<IopThread::CpuCapacity> Mq65ThreeFast()
	{
		std::vector<CpuCapacity> cpus;
		Add(cpus, 0, 4, 611); // A53
		Add(cpus, 4, 3, 1024); // A73
		return cpus;
	}

	// One fast core and seven slow ones.
	std::vector<IopThread::CpuCapacity> OneFastCore()
	{
		std::vector<CpuCapacity> cpus;
		Add(cpus, 0, 7, 280);
		Add(cpus, 7, 1, 1024);
		return cpus;
	}

	// Eight cores of one speed.
	std::vector<IopThread::CpuCapacity> Uniform8()
	{
		std::vector<CpuCapacity> cpus;
		Add(cpus, 0, 8, 1024);
		return cpus;
	}

	HostCpuInfo HostOf(bool arm64, u32 total_cores, u32 performance_cores)
	{
		HostCpuInfo host;
		host.is_arm64 = arm64;
		host.total_cores = total_cores;
		host.performance_cores = performance_cores;
		return host;
	}

	bool DefaultOnFor(const std::vector<CpuCapacity>& cpus, bool mtvu)
	{
		return IopThread::DefaultOnForHost(MakeHostInfo(true, static_cast<u32>(cpus.size()), PerformanceMask(cpus)), mtvu);
	}
} // namespace

TEST(IopThreadDefaultOn, TheRuleIsTwoOrThreeFastCores)
{
	EXPECT_EQ(IopThread::kMinPerformanceCores, 2u);
	EXPECT_EQ(IopThread::kMaxDefaultOnPerformanceCores, 3u);

	// One tier size at a time, on a host with cores to spare and MTVU on or off.
	for (const bool mtvu : {true, false})
	{
		EXPECT_FALSE(IopThread::DefaultOnForHost(MakeHostInfo(true, 8, 0), mtvu)) << "unreadable tier, mtvu " << mtvu;
		EXPECT_FALSE(IopThread::DefaultOnForHost(HostOf(true, 8, 1), mtvu)) << "one fast core, mtvu " << mtvu;
		EXPECT_TRUE(IopThread::DefaultOnForHost(HostOf(true, 8, 2), mtvu)) << "two fast cores, mtvu " << mtvu;
		EXPECT_TRUE(IopThread::DefaultOnForHost(HostOf(true, 8, 3), mtvu)) << "three fast cores, mtvu " << mtvu;
		EXPECT_FALSE(IopThread::DefaultOnForHost(HostOf(true, 8, 4), mtvu)) << "four fast cores, mtvu " << mtvu;
		EXPECT_FALSE(IopThread::DefaultOnForHost(HostOf(true, 12, 8), mtvu)) << "eight fast cores, mtvu " << mtvu;
	}
}

TEST(IopThreadDefaultOn, AHostThatCannotRunTheThreadNeverGetsItOn)
{
	// Two fast cores each, but ResolveMode would say Off, so the setting does not start on.
	EXPECT_FALSE(IopThread::DefaultOnForHost(HostOf(false, 12, 2), true)); // not ARM64
	EXPECT_FALSE(IopThread::DefaultOnForHost(HostOf(true, 4, 2), false)); // 3 threads need 5 cores
	EXPECT_FALSE(IopThread::DefaultOnForHost(HostOf(true, 5, 2), true)); // 4 threads need 6 cores
	EXPECT_TRUE(IopThread::DefaultOnForHost(HostOf(true, 5, 2), false));
	EXPECT_TRUE(IopThread::DefaultOnForHost(HostOf(true, 6, 2), true));
}

TEST(IopThreadDefaultOn, TheDevicesTheDecisionWasMadeOn)
{
	// On: two fast cores. The RG 55G1 (2 A78 + 6 A55), and the MQ65 with two fast cores online, where it was measured.
	EXPECT_TRUE(DefaultOnFor(Rg55g1(), true));
	EXPECT_TRUE(DefaultOnFor(Rg55g1(), false));
	EXPECT_TRUE(DefaultOnFor(Mq65TwoFast(), true));
	EXPECT_TRUE(DefaultOnFor(Mq65TwoFast(), false));
	// On: three fast cores (not measured; included by decision).
	EXPECT_TRUE(DefaultOnFor(Mq65ThreeFast(), true));

	// Off: four or more fast cores. The thread gained nothing there in the games measured (they are GS-bound) and takes
	// a fast core.
	EXPECT_FALSE(DefaultOnFor(Mq65(), true)); // MQ65 with all cores
	EXPECT_FALSE(DefaultOnFor(Sd865(), true));
	EXPECT_FALSE(DefaultOnFor(Dimensity8300(), true));
	EXPECT_FALSE(DefaultOnFor(Sd662(), true));
	EXPECT_FALSE(DefaultOnFor(M2Max(), true));
	EXPECT_FALSE(DefaultOnFor(Rk3562(), false)); // four cores of one speed: the tier is four, and four is too few cores anyway

	// Off: one fast core, and eight alike cores (a tier of eight).
	EXPECT_FALSE(DefaultOnFor(OneFastCore(), true));
	EXPECT_FALSE(DefaultOnFor(Uniform8(), true));
}

TEST(IopThreadDefaultOn, ItAgreesWithResolveModeWhereItSaysOn)
{
	// Wherever the rule says on, ResolveMode really gives Threaded with the setting on: the default never asks for a thread
	// the host would refuse.
	const std::vector<std::vector<CpuCapacity>> devices = {
		Rg55g1(), Mq65TwoFast(), Mq65ThreeFast(), Mq65(), Sd865(), Dimensity8300(), Sd662(), M2Max(), Rk3562(), OneFastCore(), Uniform8()};
	for (const auto& cpus : devices)
	{
		for (const bool mtvu : {true, false})
		{
			if (DefaultOnFor(cpus, mtvu))
				EXPECT_EQ(ResolveFor(cpus, false, mtvu), IopThreadMode::Threaded) << cpus.size() << " cores, mtvu " << mtvu;
		}
	}
}
