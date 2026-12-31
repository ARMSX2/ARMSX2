// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The decisions of the placement applier (pcsx2/Placement/PlacementApplier.h) that do not touch a thread: which mask
// each thread is given under a plan, when a window re-applies or re-plans, and what the applier asks for under a
// cpuset. ApplyPlan itself sets the masks of the process's threads, so it is not called here; the exceptions, on Linux,
// are the tests of threads a frame thread waits on: the disc reader, and a compile worker running a job the GS needs.

#include <gtest/gtest.h>

#include "CDVD/FlatFileReader.h"
#include "GS/GSCompileQueue.h"
#include "Placement/HostView.h"
#include "Placement/Placement.h"
#include "Placement/PlacementApplier.h"
#include "Placement/ThreadObserver.h"

#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <optional>
#include <string>
#include <thread>
#include <vector>

using namespace Placement;

namespace
{
	constexpr size_t Idx(Thread t) { return static_cast<size_t>(t); }

	// Retroid Duo: 3 A520 (cpu0-2), 4 A720 (cpu3-6), an A720 prime (cpu7), the table the planner tests use. In the
	// foreground Android gives the app the cpuset cpu3-7.
	const std::vector<u32> kDuoCapacity = {280, 280, 280, 878, 878, 878, 878, 1024};
	constexpr u64 kDuoForeground = 0xF8;

	// RG 477V (Dimensity 8300): 4 A520 (cpu0-3), 3 A715 (cpu4-6), an A715 prime (cpu7).
	const std::vector<u32> kRg477vCapacity = {280, 280, 280, 280, 855, 855, 855, 1024};

	std::array<u64, kThreadCount> Granted(u64 ee, u64 gs, u64 gsback, u64 vu1, u64 iop)
	{
		return {ee, gs, gsback, vu1, iop};
	}

	std::array<std::optional<u64>, kThreadCount> Observed(u64 ee, u64 gs, u64 gsback, u64 vu1, u64 iop)
	{
		const auto o = [](u64 m) { return m ? std::optional<u64>(m) : std::nullopt; };
		return {o(ee), o(gs), o(gsback), o(vu1), o(iop)};
	}
} // namespace

TEST(PlacementApplier, AThreadThePlanDoesNotHaveFollowsTheEe)
{
	// MTVU off and the IOP thread in Lockstep: both threads exist, and both do their work in turn with the EE thread.
	Plan plan;
	plan.masks[Idx(Thread::EE)] = 0xF0;
	plan.masks[Idx(Thread::GSFront)] = 0xF0;
	const std::array<u64, kThreadCount> masks = ThreadMasks(plan);
	EXPECT_EQ(masks[Idx(Thread::VU1)], 0xF0u);
	EXPECT_EQ(masks[Idx(Thread::IOP)], 0xF0u);
	EXPECT_EQ(masks[Idx(Thread::GSBack)], 0xF0u);
	EXPECT_EQ(masks[Idx(Thread::GSFront)], 0xF0u);

	plan.masks[Idx(Thread::IOP)] = 0x0F;
	EXPECT_EQ(ThreadMasks(plan)[Idx(Thread::IOP)], 0x0Fu);
}

TEST(PlacementApplier, AFollowerOfThePrimesOwnerRunsOnTheRestOfItsClass)
{
	// The SD865 with the split: EE, GS, GS back and VU1 fill the four big cores and one of them owns cpu7 alone. The
	// disc reader and the decompressor follow the EE, the software renderer's workers the GS thread; none of them shares
	// the prime with its owner.
	const HostView host = MakeHostView(std::nullopt, {284, 284, 284, 284, 871, 871, 871, 1024}, 8);
	Limits split;
	split.gs_split = Choice::On;
	split.vu1_thread = Choice::On;
	for (const Thread owner : {Thread::EE, Thread::GSFront, Thread::GSBack})
	{
		Plan unowned = RankPlans(host, split, std::nullopt).front();
		unowned.prime = 0;
		const Plan plan = FitPrime(unowned, PrimeOf(host), owner);
		ASSERT_EQ(plan.prime, 0x80u);
		ASSERT_EQ(plan.prime_owner, owner);
		const std::array<u64, kThreadCount> masks = FollowerMasks(plan);
		EXPECT_EQ(masks[Idx(owner)], 0x70u) << "the owner's followers";
		for (const Thread t : {Thread::EE, Thread::GSFront})
			EXPECT_EQ(masks[Idx(t)] & 0x80u, 0u);
	}

	// Without a prime a follower has its leader's mask.
	const Plan plain = RankPlans(host, {}, std::nullopt).front();
	ASSERT_EQ(plain.prime, 0u);
	EXPECT_EQ(FollowerMasks(plain), ThreadMasks(plain));
}

TEST(PlacementApplier, PausedHelpersCanUseTheFullCpusetAndResumeOffThePrime)
{
	Plan plan;
	plan.helper_mask = 0x0F;
	EXPECT_EQ(HelperMaskForPlan(plan, 0xFF, false), 0x0Fu);
	EXPECT_EQ(HelperMaskForPlan(plan, 0xFF, true), 0xFFu);
	EXPECT_EQ(HelperMaskForPlan(plan, 0x0F, true), 0x0Fu);
	EXPECT_EQ(HelperMaskForPlan(plan, std::nullopt, true), ~u64(0));
	EXPECT_EQ(HelperMaskForPlan(plan, 0xFF, false), 0x0Fu);
	plan.helper_mask = 0xF8;
	plan.prime = 0x80;
	EXPECT_EQ(HelperMaskForPlan(plan, 0xF8, true), 0xF8u);
	EXPECT_EQ(HelperMaskForPlan(plan, 0xF8, false), 0x78u);
}

TEST(PlacementApplier, ANothingMovedWindowKeepsThePlan)
{
	const auto granted = Granted(0xF0, 0xF0, 0, 0xF0, 0x0F);
	EXPECT_EQ(CheckPlan(u64{0xFF}, u64{0xFF}, granted, Observed(0xF0, 0xF0, 0, 0xF0, 0x0F)), Check::Keep);
}

TEST(PlacementApplier, TheRg477vComingBackFromTheBackgroundGetsThePlanAgain)
{
	// Measured on the RG 477V: in the background the app's cpuset is cpu0-3; back in the foreground every thread's
	// mask reads cpu0-7 and the placement this replaced never set them again, so the IOP thread ran on the big cores.
	// The plan in the foreground: EE, GS and VU1 on the big cores, IOP on the little ones.
	const auto granted = Granted(0xF0, 0xF0, 0, 0xF0, 0x0F);

	// The window in the background sees the bound change: the plan was made for other processors.
	EXPECT_EQ(CheckPlan(u64{0xFF}, u64{0x0F}, granted, Observed(0x0F, 0x0F, 0, 0x0F, 0x0F)), Check::Replan);

	// The window back in the foreground sees it change again, from the background plan's bound.
	const auto background = Granted(0x0F, 0x0F, 0, 0x0F, 0x0F);
	EXPECT_EQ(CheckPlan(u64{0x0F}, u64{0xFF}, background, Observed(0xFF, 0xFF, 0, 0xFF, 0xFF)), Check::Replan);

	// A trip shorter than a window is seen only in the masks: the bound is the planned one and every mask is the
	// whole cpuset. The plan is still valid inside the bound, so it is put back.
	EXPECT_EQ(CheckPlan(u64{0xFF}, u64{0xFF}, granted, Observed(0xFF, 0xFF, 0, 0xFF, 0xFF)), Check::Reapply);
	// One thread is enough.
	EXPECT_EQ(CheckPlan(u64{0xFF}, u64{0xFF}, granted, Observed(0xF0, 0xF0, 0, 0xF0, 0xFF)), Check::Reapply);
}

TEST(PlacementApplier, AProcessorCoreCtlPausedIsNotAMovedMask)
{
	// Measured on the RG 55G1: a mask of cpu0-5 set on a thread read back as 0x2f, 0x1f and 0x0f as core_ctl paused
	// little cores, and as 0x3f again when it let them go. Every one of those is the plan still in place; setting it
	// again changes nothing, so it is not put back. A processor outside the mask set is.
	const auto requested = Granted(0xC0, 0xC0, 0, 0xC0, 0x3F);
	for (const u64 iop : {u64{0x3F}, u64{0x2F}, u64{0x1F}, u64{0x0F}})
		EXPECT_EQ(CheckPlan(u64{0xFF}, u64{0xFF}, requested, Observed(0xC0, 0xC0, 0, 0x80, iop)), Check::Keep) << iop;
	EXPECT_EQ(CheckPlan(u64{0xFF}, u64{0xFF}, requested, Observed(0xC0, 0xC0, 0, 0xC0, 0x7F)), Check::Reapply);
}

TEST(PlacementApplier, AnUnreadableBoundIsNotAChangeButMovedMasksStillAre)
{
	// If the cpuset cannot be read from inside the app, the plan is made for every processor and only the masks say
	// whether something moved.
	const auto granted = Granted(0xF0, 0xF0, 0, 0xF0, 0x0F);
	EXPECT_EQ(CheckPlan(std::nullopt, std::nullopt, granted, Observed(0xF0, 0xF0, 0, 0xF0, 0x0F)), Check::Keep);
	EXPECT_EQ(CheckPlan(std::nullopt, std::nullopt, granted, Observed(0xFF, 0xF0, 0, 0xF0, 0x0F)), Check::Reapply);
	// A bound that becomes readable is a change.
	EXPECT_EQ(CheckPlan(std::nullopt, u64{0xF8}, granted, Observed(0xF0, 0xF0, 0, 0xF0, 0x0F)), Check::Replan);
}

TEST(PlacementApplier, AThreadThatIsNotThereOrWasNotReadIsNotCompared)
{
	// No GS back thread when the plan was applied (granted 0), and one that has started since: its mask is its
	// registration's business. A thread whose status could not be read says nothing.
	const auto granted = Granted(0xF0, 0xF0, 0, 0xF0, 0x0F);
	EXPECT_EQ(CheckPlan(u64{0xFF}, u64{0xFF}, granted, Observed(0xF0, 0xF0, 0xFF, 0xF0, 0)), Check::Keep);
}

TEST(PlacementApplier, OnTheDuoEveryMaskTheApplierAsksForIsInsideTheForegroundCpuset)
{
	// Measured on the Duo: the foreground cpuset is cpu3-7, and the placement this replaced asked for cpu0-2 for the
	// IOP thread, which the kernel refused without a word. The plan is made from the cpuset, so under every structure
	// the settings and game database can give, every mask the applier sets is inside it, and none is one processor
	// but the prime (cpu7), which only its owner may use.
	const HostView host = MakeHostView(kDuoForeground, kDuoCapacity, 8);
	for (const Choice iop : {Choice::On, Choice::Off})
	{
		for (const Choice split : {Choice::On, Choice::Off})
		{
			for (const Choice vu1 : {Choice::On, Choice::Off})
			{
				const Limits limits{iop, split, vu1};
				const std::vector<Plan> ranked = RankPlans(host, limits, std::nullopt);
				ASSERT_FALSE(ranked.empty());
				const Plan& plan = ranked.front();
				EXPECT_EQ(plan.iop_thread, iop == Choice::On);
				EXPECT_EQ(plan.gs_split, split == Choice::On);
				EXPECT_EQ(plan.vu1_thread, vu1 == Choice::On);
				const std::array<u64, kThreadCount> masks = ThreadMasks(plan);
				for (size_t t = 0; t < kThreadCount; t++)
				{
					const u64 mask = masks[t];
					EXPECT_NE(mask, 0u);
					EXPECT_EQ(mask & ~kDuoForeground, 0u);
					if (plan.prime && mask == plan.prime)
						EXPECT_TRUE(static_cast<Thread>(t) == plan.prime_owner || !plan.Has(static_cast<Thread>(t)));
					else
						EXPECT_GE(std::popcount(mask), 2);
				}
				EXPECT_NE(plan.helper_mask, 0u);
				EXPECT_EQ(plan.helper_mask & ~kDuoForeground, 0u);
			}
		}
	}
}

TEST(PlacementApplier, TheRg477vInTheBackgroundIsPlannedOnTheLittleCores)
{
	const HostView host = MakeHostView(u64{0x0F}, kRg477vCapacity, 8);
	const Limits limits{Choice::Off, Choice::Off, Choice::On};
	const Plan plan = RankPlans(host, limits, std::nullopt).front();
	for (const u64 mask : ThreadMasks(plan))
		EXPECT_EQ(mask, 0x0Fu);
}

TEST(PlacementApplier, ThePlanLineNamesEveryMaskAndTheBound)
{
	Plan plan;
	plan.masks[Idx(Thread::EE)] = 0xF0;
	plan.masks[Idx(Thread::GSFront)] = 0xF0;
	plan.masks[Idx(Thread::VU1)] = 0xF0;
	plan.masks[Idx(Thread::IOP)] = 0x0F;
	plan.vu1_thread = true;
	plan.iop_thread = true;
	plan.helper_mask = 0x0F;
	EXPECT_EQ(DescribePlan(plan, u64{0xFF}),
		"EE 0xf0 GS 0xf0 GSBack - VU1 0xf0 IOP 0xf helpers 0xf; IOP thread on, GS split off, VU1 thread on; cpuset 0xff");
	EXPECT_EQ(DescribePlan(plan, std::nullopt).substr(DescribePlan(plan, std::nullopt).rfind(';')), "; cpuset unread");
}

#if defined(__linux__)
namespace
{
	u32 TaskNamed(const std::string& name)
	{
		for (const u32 tid : ListTasks())
		{
			std::ifstream comm("/proc/self/task/" + std::to_string(tid) + "/comm");
			std::string line;
			if (std::getline(comm, line) && line == name)
				return tid;
		}
		return 0;
	}
} // namespace

TEST(PlacementApplier, AThreadThatRegistersAfterAVmEndedGetsTheWholeSetNotTheLastPlansMask)
{
	// The last VM's plan put the IOP thread on one processor. Between VMs (Android recreates the CPU thread per game, and
	// the IOP thread starts before the next plan) a thread that registers is not put back on it.
	const u64 whole = GetAffinity(MainThreadId());
	ASSERT_NE(whole & ~u64{1}, 0u) << "needs two processors";
	ThreadObserver::SetThreadMask(ThreadObserver::Role::IOP, 1);
	ThreadObserver::Stop();
	u64 got = 0;
	std::thread t([&] {
		ThreadObserver::RegisterCallingThread(ThreadObserver::Role::IOP);
		got = GetAffinity(CurrentThreadId());
		ThreadObserver::UnregisterCallingThread(ThreadObserver::Role::IOP);
	});
	t.join();
	EXPECT_EQ(got, whole);
}

namespace
{
	u32 WaitForDiscReader()
	{
		u32 tid = 0;
		for (int i = 0; i < 400 && tid == 0; i++)
		{
			tid = TaskNamed("ISO Decompress");
			if (tid == 0)
				std::this_thread::sleep_for(std::chrono::milliseconds(5));
		}
		return tid;
	}
} // namespace

TEST(PlacementApplier, TheDiscReaderRunsWhereTheEeThreadDoesAndIsNotAHelper)
{
	// The EE thread sleeps on the disc reader during a read (Sly 3 on the RG 477V: 34 to 36 ms, with the reader on the
	// little cores). On a host with one class the EE's mask and the helpers' are the same and this shows nothing.
	Activate();
	const std::optional<Plan> plan = PlanInEffect();
	ASSERT_TRUE(plan.has_value());
	const u64 ee = ThreadMasks(*plan)[Idx(Thread::EE)];
	{
		FlatFileReader reader;
		const u32 tid = WaitForDiscReader();
		ASSERT_NE(tid, 0u);
		PlaceHelpers();
		EXPECT_EQ(GetAffinity(tid) & ~ee, 0u);
		EXPECT_NE(GetAffinity(tid) & ee, 0u);
		if (HelperMask() & ~ee)
			EXPECT_EQ(GetAffinity(tid) & HelperMask() & ~ee, 0u);
	}
	Deactivate();
}

TEST(PlacementApplier, ADiscReaderThatNothingInTheGameWaitsForIsAHelper)
{
	Activate();
	const std::string path = testing::TempDir() + "background_reader.iso";
	std::ofstream(path, std::ios::binary) << std::string(64 * 2048, 'x');
	{
		FlatFileReader reader;
		reader.RunInBackground();
		ASSERT_TRUE(reader.Open(path, nullptr));
		const u32 tid = WaitForDiscReader();
		ASSERT_NE(tid, 0u);
		std::array<u8, 2048> sector;
		EXPECT_EQ(reader.ReadSync(sector.data(), 0, 1), 2048);
		for (int i = 0; i < 400 && GetAffinity(tid) != HelperMask(); i++)
			std::this_thread::sleep_for(std::chrono::milliseconds(5));
		EXPECT_EQ(GetAffinity(tid), HelperMask());
		PlaceHelpers();
		EXPECT_EQ(GetAffinity(tid), HelperMask());
		reader.Close();
	}
	Deactivate();
	std::remove(path.c_str());
}

TEST(PlacementApplier, ACompileWorkerTheGsThreadWaitsForRunsOnTheGsThreadsProcessorsForTheWait)
{
	// The GS thread waits for a pipeline a worker has started (GSDeviceVK::TakePrecompiledTFXPipeline): for that wait the
	// worker runs where the waiter does, and goes back to the helpers after it.
	Activate();
	const std::optional<Plan> plan = PlanInEffect();
	ASSERT_TRUE(plan.has_value());
	const u64 frame = ThreadMasks(*plan)[Idx(Thread::GSFront)];
	const u64 helpers = HelperMask();
	{
		GSCompileQueue queue;
		queue.Start(1, "lend test");
		std::atomic<u32> worker{0};
		std::atomic<bool> release{false};
		const GSCompileQueue::Ticket ticket = queue.Submit(GSCompileQueue::Priority::Now, [&]() {
			worker.store(CurrentThreadId());
			while (!release.load())
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
		});
		for (int i = 0; i < 1000 && worker.load() == 0; i++)
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		ASSERT_NE(worker.load(), 0u);
		EXPECT_EQ(GetAffinity(worker.load()) & ~helpers, 0u);

		std::thread waiter([&]() {
			SetAffinity(CurrentThreadId(), frame);
			queue.Finish(ticket);
		});
		u64 during = 0;
		for (int i = 0; i < 1000; i++)
		{
			during = GetAffinity(worker.load());
			if ((during & ~frame) == 0)
				break;
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		release.store(true);
		waiter.join();
		EXPECT_EQ(during & ~frame, 0u);
		EXPECT_EQ(GetAffinity(worker.load()) & ~helpers, 0u);
		queue.Stop();
	}
	Deactivate();
}
#endif
