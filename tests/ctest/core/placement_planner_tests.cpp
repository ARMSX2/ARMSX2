// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The placement planner (pcsx2/Placement) over described devices.
//
// The capacity tables are the ones iop_thread_placement_tests.cpp reads off the devices (SD865, MQ65, Dimensity 8300 as
// in the RG 477V, RG 55G1, M2 Max, RK3562). The Retroid Duo and the Nova were not read: their tables are written from
// the clocks of their core types and say so where they are defined.
//
// Groups:
//   1. Classes: how the allowed set is cut into classes, and that nothing outside it is seen.
//   2. Every candidate of every case is valid, and every wait in them spins.
//   3. The first candidate, per device and cpuset, and against master's defaults.
//   4. The IOP thread confined with the EE thread to one processor: the case the old placement produced, which the
//      plan's masks cannot.
//   5. A measured fact the switches' ranking has to reproduce.
//   6. The GS split under Auto only where the fast classes hold its frame threads.
//   7. Nothing ranked against a plan made for another cpuset, as after the app comes back from the background.

#include <gtest/gtest.h>

#include "Config.h"
#include "IopThread/IopPlacement.h"
#include "IopThread/IopThreadMode.h"
#include "Placement/Placement.h"
#include "Placement/PlacementApplier.h"
#include "Placement/PlacementScore.h"

#include <algorithm>
#include <bit>
#include <optional>
#include <string>
#include <vector>

namespace
{
	using namespace Placement;

	struct Group
	{
		u32 first;
		u32 count;
		u32 capacity;
	};

	struct Device
	{
		const char* name;
		std::vector<Group> groups;
	};

	const Device kSd865{"SD865", {{0, 4, 284}, {4, 3, 871}, {7, 1, 1024}}}; // 4 A55, 3 A77, A77 prime
	const Device kMq65{"MQ65", {{0, 4, 611}, {4, 4, 1024}}}; // 4 A53, 4 A73
	const Device kRg477v{"RG477V", {{0, 4, 221}, {4, 3, 996}, {7, 1, 1024}}}; // Dimensity 8300: 4 A510, 3 A715, A715 prime
	const Device kRg55g1{"RG55G1", {{0, 6, 280}, {6, 2, 1024}}}; // 6 A55, 2 A78
	const Device kM2Max{"M2Max", {{0, 4, 561}, {4, 8, 1024}}};
	const Device kRk3562{"RK3562", {{0, 4, 1024}}};
	// Retroid Duo: 3 A520 (cpu0-2), 4 A720 at 2.40 GHz (cpu3-6), an A720 prime at 2.80 GHz (cpu7). Not read off the
	// device: the gold cores are the prime's core type at 2.40/2.80 of its clock, the A520 an estimate.
	const Device kDuo{"Duo", {{0, 3, 280}, {3, 4, 878}, {7, 1, 1024}}};
	// Retroid Nova, Snapdragon 8 Gen 2: 3 A510 (cpu0-2), 4 A715/A710 (cpu3-6), an X3 prime (cpu7). Not read off the
	// device: the middle cores are taken within 25% of the prime, as the IopPlacement comment expects of such parts.
	const Device kNova{"Nova", {{0, 3, 325}, {3, 4, 870}, {7, 1, 1024}}};
	const Device kOne{"one processor", {{0, 1, 1024}}};

	constexpr u64 kAll = ~0ull;

	HostView View(const Device& device, u64 allowed = kAll)
	{
		HostView view;
		for (const Group& g : device.groups)
		{
			for (u32 i = 0; i < g.count; i++)
			{
				if (allowed >> (g.first + i) & 1)
					view.processors.push_back({g.first + i, g.capacity});
			}
		}
		return view;
	}

	std::vector<IopThread::CpuCapacity> TodaysTable(const Device& device)
	{
		std::vector<IopThread::CpuCapacity> cpus;
		for (const Group& g : device.groups)
		{
			for (u32 i = 0; i < g.count; i++)
				cpus.push_back({g.first + i, g.capacity, true});
		}
		return cpus;
	}

	u64 AllowedOf(const HostView& view)
	{
		u64 mask = 0;
		for (const Processor& p : view.processors)
			mask |= u64{1} << p.id;
		return mask;
	}

	int Count(u64 mask) { return std::popcount(mask); }

	double Ms(double ms) { return ms / 1000.0; }

	constexpr double kNtscFrame = 1.0 / 59.94;

	// God of War II's shape: the EE thread is the limit and VU1 is close behind.
	Demand EeLimited()
	{
		Demand d;
		d[Thread::EE].work = Ms(19);
		d[Thread::IOP].work = Ms(2.5);
		d[Thread::VU1].work = Ms(13);
		d[Thread::GSFront].work = Ms(9);
		d.ee_wait_share_gs = 0.03;
		d.ee_wait_share_vu1 = 0.08;
		d.ee_wait_share_iop = 0.05;
		d.frame_seconds = Ms(21);
		d.budget_seconds = kNtscFrame;
		return d;
	}

	// Sly 3's shape: the GS thread is the limit and the EE waits on it.
	Demand GsLimited()
	{
		Demand d;
		d[Thread::EE].work = Ms(9);
		d[Thread::IOP].work = Ms(1.5);
		d[Thread::VU1].work = Ms(6);
		d[Thread::GSFront].work = Ms(21);
		d.ee_wait_share_gs = 0.35;
		d.ee_wait_share_vu1 = 0.02;
		d.ee_wait_share_iop = 0.02;
		d.frame_seconds = Ms(21);
		d.budget_seconds = kNtscFrame;
		return d;
	}

	// A light title at full speed with time to spare.
	Demand Light()
	{
		Demand d;
		d[Thread::EE].work = Ms(7);
		d[Thread::IOP].work = Ms(1);
		d[Thread::VU1].work = Ms(5);
		d[Thread::GSFront].work = Ms(6);
		d.ee_wait_share_gs = 0.05;
		d.ee_wait_share_vu1 = 0.05;
		d.ee_wait_share_iop = 0.01;
		d.frame_seconds = kNtscFrame;
		d.budget_seconds = kNtscFrame;
		return d;
	}

	struct Case
	{
		std::string name;
		HostView view;
	};

	// A case with a processor list names a cpuset: the processors the kernel will grant. The planner reads nothing else
	// as a bound on where threads may run.
	std::vector<Case> Cases()
	{
		return {
			{"SD865", View(kSd865)},
			{"MQ65", View(kMq65)},
			{"RG477V", View(kRg477v)},
			{"RG55G1", View(kRg55g1)},
			{"Duo", View(kDuo)},
			{"Nova", View(kNova)},
			{"M2Max", View(kM2Max)},
			{"RK3562", View(kRk3562)},
			{"Duo cpu3-7", View(kDuo, 0xF8)},
			{"SD865 cpu5-6", View(kSd865, 0x60)},
			{"SD865 cpu4-7", View(kSd865, 0xF0)},
			{"RG55G1 cpu6-7", View(kRg55g1, 0xC0)},
			{"one processor", View(kOne)},
		};
	}

	bool AllSpin(const Plan& plan)
	{
		for (Wait w : plan.waits)
		{
			if (w != Wait::Spin)
				return false;
		}
		return true;
	}

	Plan First(const HostView& view, const std::optional<Plan>& current = std::nullopt, const Limits& limits = {})
	{
		const std::vector<Plan> list = RankPlans(view, limits, current);
		EXPECT_FALSE(list.empty());
		return list.empty() ? Plan{} : list.front();
	}
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// 1. Classes

TEST(PlacementClasses, TheSd865IsTheFourBigCoresThenTheFourLittleOnes)
{
	const std::vector<ProcessorClass> classes = DeriveClasses(View(kSd865));
	ASSERT_EQ(classes.size(), 2u);
	EXPECT_EQ(classes[0].mask, 0xF0u);
	EXPECT_EQ(classes[0].count, 4u);
	EXPECT_DOUBLE_EQ(classes[0].speed, 1.0);
	EXPECT_EQ(classes[1].mask, 0x0Fu);
	EXPECT_DOUBLE_EQ(classes[1].speed, 284.0 / 1024.0);
}

TEST(PlacementClasses, TheCutIsAtThreeQuartersOfTheClassesFastestProcessor)
{
	HostView view;
	view.processors = {{0, 1024}, {1, 768}, {2, 767}, {3, 576}, {4, 575}};
	const std::vector<ProcessorClass> classes = DeriveClasses(view);
	ASSERT_EQ(classes.size(), 3u);
	EXPECT_EQ(classes[0].mask, 0x3u); // 768 is 0.75 of 1024: in
	EXPECT_EQ(classes[1].mask, 0xCu); // 576 is 0.75 of 767: in
	EXPECT_EQ(classes[2].mask, 0x10u);
}

TEST(PlacementClasses, OnlyTheAllowedSetIsSeen)
{
	// In a cpuset of cpu5-6 the SD865 is one class of two gold cores, and they are the fastest there is.
	const std::vector<ProcessorClass> classes = DeriveClasses(View(kSd865, 0x60));
	ASSERT_EQ(classes.size(), 1u);
	EXPECT_EQ(classes[0].mask, 0x60u);
	EXPECT_DOUBLE_EQ(classes[0].speed, 1.0);
}

TEST(PlacementClasses, ProcessorsThatCannotBeReadAreOneClass)
{
	HostView view;
	view.processors = {{0, 0}, {1, 0}, {2, 0}, {3, 0}};
	const std::vector<ProcessorClass> classes = DeriveClasses(view);
	ASSERT_EQ(classes.size(), 1u);
	EXPECT_EQ(classes[0].mask, 0xFu);
}

TEST(PlacementClasses, AProcessorWithNoReadingAmongReadingsIsNeverUsed)
{
	HostView view;
	view.processors = {{0, 1024}, {1, 1024}, {2, 0}};
	const std::vector<ProcessorClass> classes = DeriveClasses(view);
	ASSERT_EQ(classes.size(), 1u);
	EXPECT_EQ(classes[0].mask, 0x3u);
}

// ---------------------------------------------------------------------------------------------------------------------
// 2. Validity

TEST(PlacementValidity, EveryCandidateOfEveryCaseIsValid)
{
	for (const Case& c : Cases())
	{
		const u64 allowed = AllowedOf(c.view);
		const std::vector<ProcessorClass> classes = DeriveClasses(c.view);
		const std::vector<Plan> list = RankPlans(c.view, {}, std::nullopt);
		ASSERT_FALSE(list.empty()) << c.name;
		for (const Plan& p : list)
		{
			EXPECT_TRUE(IsValid(p, c.view, {})) << c.name;
			for (u64 mask : p.masks)
			{
				EXPECT_EQ(mask & ~allowed, 0u) << c.name;
				if (mask)
					EXPECT_TRUE(Count(mask) >= 2 || Count(allowed) == 1) << c.name;
			}
			EXPECT_NE(p.helper_mask, 0u) << c.name;
			EXPECT_EQ(p.helper_mask & ~allowed, 0u) << c.name;
			for (const ProcessorClass& cls : classes)
			{
				for (u64 mask : p.masks)
					EXPECT_TRUE((mask & cls.mask) == 0 || (mask & cls.mask) == cls.mask) << c.name << ": a mask splits a class";
			}
			// The IOP thread is never confined to the EE thread's one processor.
			if (p.iop_thread)
				EXPECT_FALSE(p.Mask(Thread::IOP) == p.Mask(Thread::EE) && Count(p.Mask(Thread::EE)) == 1) << c.name;
			EXPECT_TRUE(AllSpin(p)) << c.name;
		}
	}
}

TEST(PlacementValidity, EveryCandidateHasTheStandingMasksOfItsStructure)
{
	// Moving a thread to another class of processor won nothing anywhere it was tried with the limiter on and lost 14 of
	// 14 trials on the RG 55G1 (VU1 or the GS thread on its A55s, +48 to +70% CPU). A plan's masks are the standing
	// layout's for its structure; only the structure and the waits are ranked.
	const Demand shapes[] = {EeLimited(), GsLimited(), Light()};
	for (const Case& c : Cases())
	{
		const auto standing_masks = [&](const Plan& p) {
			Limits forced;
			forced.iop_thread = p.iop_thread ? Choice::On : Choice::Off;
			forced.gs_split = p.gs_split ? Choice::On : Choice::Off;
			forced.vu1_thread = p.vu1_thread ? Choice::On : Choice::Off;
			const Plan s = StandingLayout(c.view, forced);
			return s.masks == p.masks && s.helper_mask == p.helper_mask;
		};
		for (const Plan& p : RankPlans(c.view, {}, std::nullopt))
			EXPECT_TRUE(standing_masks(p)) << c.name << ": " << DescribePlan(p, std::nullopt);
		for (const Demand& shape : shapes)
		{
			for (const Candidate& cand : RankSwitches(c.view, shape, {}, StandingLayout(c.view, {})))
				EXPECT_TRUE(standing_masks(cand.plan)) << c.name << ", switch: " << DescribePlan(cand.plan, std::nullopt);
		}
	}
}

TEST(PlacementValidity, AMaskOutsideTheAllowedSetIsInvalid)
{
	const HostView view = View(kSd865, 0xF0);
	Plan plan = StandingLayout(view, {});
	ASSERT_TRUE(IsValid(plan, view, {}));
	plan.masks[static_cast<size_t>(Thread::VU1)] = 0x0F; // the little cores, which the cpuset refuses
	EXPECT_FALSE(IsValid(plan, view, {}));
}

TEST(PlacementValidity, ASingleProcessorMaskIsInvalidWhenMoreAreAllowed)
{
	const HostView view = View(kSd865);
	Plan plan = StandingLayout(view, {});
	plan.masks[static_cast<size_t>(Thread::EE)] = 0x80; // the prime core alone, which the system could pause
	EXPECT_FALSE(IsValid(plan, view, {}));
}

TEST(PlacementValidity, AMaskThatSplitsAClassIsInvalid)
{
	const HostView view = View(kSd865);
	Plan plan = StandingLayout(view, {});
	plan.masks[static_cast<size_t>(Thread::GSFront)] = 0x60;
	EXPECT_FALSE(IsValid(plan, view, {}));
}

TEST(PlacementValidity, ForcedValuesAreKept)
{
	const HostView view = View(kSd865);
	const Limits split_on{Choice::Free, Choice::On, Choice::Free};
	const Limits no_iop{Choice::Off, Choice::Free, Choice::Free};
	const Limits no_vu1{Choice::Free, Choice::Free, Choice::Off};
	for (const Plan& p : RankPlans(view, split_on, std::nullopt))
		EXPECT_TRUE(p.gs_split);
	for (const Plan& p : RankPlans(view, no_iop, std::nullopt))
		EXPECT_FALSE(p.iop_thread);
	for (const Plan& p : RankPlans(view, no_vu1, std::nullopt))
		EXPECT_FALSE(p.vu1_thread);
	EXPECT_TRUE(StandingLayout(view, split_on).gs_split);
}

TEST(PlacementValidity, AForcedThreadThatCanOnlyShareTheEesProcessorIsLeftOff)
{
	const HostView view = View(kOne);
	const Limits all_on{Choice::On, Choice::On, Choice::On};
	const std::vector<Plan> list = RankPlans(view, all_on, std::nullopt);
	ASSERT_EQ(list.size(), 1u);
	EXPECT_FALSE(list[0].iop_thread);
	EXPECT_FALSE(list[0].gs_split);
	EXPECT_FALSE(list[0].vu1_thread);
}

// ---------------------------------------------------------------------------------------------------------------------
// 3. The first candidate

namespace
{
	struct Standing
	{
		const char* name;
		u64 hot; // EE, GS front and VU1
		bool vu1;
		bool iop;
		u64 iop_mask;
		u64 helpers;
	};
} // namespace

TEST(PlacementStanding, TheFirstCandidateWithoutDemandIsTheStandingLayout)
{
	const Standing expected[] = {
		{"SD865", 0xF0, true, false, 0, 0x0F},
		{"MQ65", 0xF0, true, false, 0, 0x0F},
		{"RG477V", 0xF0, true, false, 0, 0x0F},
		{"RG55G1", 0xFF, true, false, 0, 0x3F},
		{"Duo", 0xF8, true, false, 0, 0x07},
		{"Nova", 0xF8, true, false, 0, 0x07},
		{"M2Max", 0xFF0, true, false, 0, 0x0F},
		{"RK3562", 0x0F, true, false, 0, 0x0F},
		{"Duo cpu3-7", 0xF8, true, false, 0, 0xF8},
		{"SD865 cpu5-6", 0x60, true, false, 0, 0x60},
		{"SD865 cpu4-7", 0xF0, true, false, 0, 0xF0},
		{"RG55G1 cpu6-7", 0xC0, true, false, 0, 0xC0},
		{"one processor", 0x01, false, false, 0, 0x01},
	};
	const std::vector<Case> cases = Cases();
	ASSERT_EQ(cases.size(), std::size(expected));
	for (size_t i = 0; i < cases.size(); i++)
	{
		const Standing& e = expected[i];
		ASSERT_EQ(cases[i].name, e.name);
		const Plan first = First(cases[i].view);
		EXPECT_EQ(first, StandingLayout(cases[i].view, {})) << e.name;
		EXPECT_EQ(first.Mask(Thread::EE), e.hot) << e.name;
		EXPECT_EQ(first.Mask(Thread::GSFront), e.hot) << e.name;
		EXPECT_EQ(first.vu1_thread, e.vu1) << e.name;
		EXPECT_EQ(first.Mask(Thread::VU1), e.vu1 ? e.hot : 0) << e.name;
		EXPECT_EQ(first.iop_thread, e.iop) << e.name;
		EXPECT_EQ(first.Mask(Thread::IOP), e.iop_mask) << e.name;
		EXPECT_FALSE(first.gs_split) << e.name;
		EXPECT_EQ(first.helper_mask, e.helpers) << e.name;
		EXPECT_TRUE(AllSpin(first)) << e.name;
	}
}

TEST(PlacementStanding, WithEveryClassHoldingAHotThreadTheHelpersShareTheSlowerClass)
{
	// The SD865 with the IOP thread on (God of War II, Shadow of the Colossus): EE, GS and VU1 on the A77s and the prime,
	// and the IOP thread on the fourth fast processor; with the split it is the fifth frame thread and goes on the A55s.
	// The helpers stay on the A55s, not on the big cores beside the frame's threads.
	const auto on = [](bool iop, bool split) {
		Limits l;
		l.iop_thread = iop ? Choice::On : Choice::Off;
		l.gs_split = split ? Choice::On : Choice::Off;
		l.vu1_thread = Choice::On;
		return l;
	};
	for (const Device* device : {&kSd865, &kMq65})
	{
		for (const bool split : {false, true})
		{
			const Plan plan = StandingLayout(View(*device), on(true, split));
			ASSERT_TRUE(plan.iop_thread);
			EXPECT_EQ(plan.Mask(Thread::IOP), split ? 0x0Fu : 0xF0u) << device->name << (split ? " with the split" : "");
			EXPECT_EQ(plan.helper_mask, 0x0Fu) << device->name << (split ? " with the split" : "");
		}
	}
	// With one class there is nowhere slower: the helpers take the whole set.
	const Plan one = StandingLayout(View(kRk3562), on(true, false));
	EXPECT_EQ(one.helper_mask, 0x0Fu);
}

TEST(PlacementStanding, TheIopThreadStartsOffOnEveryLayout)
{
	// With nothing stored the IOP thread is off on every layout, two fast cores included: on the RG 55G1 (two A78s, six
	// A55s) it cost 34 to 37% more CPU per frame for +0.7% and 0.0% frame rate in five forced pairs each of God of War II
	// and Shadow of the Colossus. A saturated EE below full speed is what turns it on (PlacementController). The VU1
	// thread is on with three processors or more, the GS split off.
	for (const Device* device : {&kSd865, &kMq65, &kRg477v, &kRg55g1, &kDuo, &kNova, &kM2Max, &kRk3562})
	{
		const std::vector<IopThread::CpuCapacity> cpus = TodaysTable(*device);
		const Plan standing = StandingLayout(View(*device), {});
		EXPECT_FALSE(standing.iop_thread) << device->name;
		EXPECT_EQ(standing.vu1_thread, cpus.size() >= 3) << device->name;
		EXPECT_FALSE(standing.gs_split) << device->name;
		// The fast class is today's performance tier, unless it has fewer processors than the frame threads (the RG
		// 55G1's two A78s against EE, GS and VU1): then the whole set.
		const u64 fast = IopThread::PerformanceMask(cpus);
		EXPECT_EQ(standing.Mask(Thread::EE), Count(fast) >= 3 ? fast : AllowedOf(View(*device))) << device->name;
	}
	// The MQ65 with two of its A73s online, where the old two-or-three-fast-cores rule was measured.
	EXPECT_FALSE(StandingLayout(View(kMq65, 0x3F), {}).iop_thread);
}

TEST(PlacementStanding, AClassIsNeverGivenMoreFrameThreadsThanItHasProcessors)
{
	// Where the frame threads outnumber the fast classes' processors they are not confined there: they get the whole
	// allowed set, as master leaves them. Confined, EE, GS and VU1 on the RG 55G1's two A78s each waited 190 to 330 ms of
	// every second for a processor (unconfined by hand 15 to 36) and God of War II ran at 57.6 fps against 58.4. The
	// prime rule applies only where they fit: a class exactly as full as it has processors, or with the split one no
	// fuller (the Duo and the Nova, four frame threads on five fast cores).
	const Device kOnePlusTwo{"1+2+4", {{0, 4, 300}, {4, 2, 870}, {6, 1, 1024}}};
	struct Row
	{
		const char* name;
		HostView view;
		u64 frame[3]; // the EE's, GS's and VU1's mask with 2, 3 and 4 frame threads
		u64 helpers[3];
		u64 prime[3];
	};
	const Row rows[] = {
		{"SD865", View(kSd865), {0xF0, 0xF0, 0xF0}, {0x0F, 0x0F, 0x0F}, {0, 0, 0x80}},
		{"MQ65", View(kMq65), {0xF0, 0xF0, 0xF0}, {0x0F, 0x0F, 0x0F}, {0, 0, 0}},
		{"MQ65 cpu0-5", View(kMq65, 0x3F), {0x30, 0x3F, 0x3F}, {0x0F, 0x0F, 0x0F}, {0, 0, 0}},
		{"RG477V", View(kRg477v), {0xF0, 0xF0, 0xF0}, {0x0F, 0x0F, 0x0F}, {0, 0, 0}},
		{"RG55G1", View(kRg55g1), {0xC0, 0xFF, 0xFF}, {0x3F, 0x3F, 0x3F}, {0, 0, 0}},
		{"Duo", View(kDuo), {0xF8, 0xF8, 0xF8}, {0x07, 0x07, 0x07}, {0, 0, 0x80}},
		{"Duo cpu3-7", View(kDuo, 0xF8), {0xF8, 0xF8, 0xF8}, {0xF8, 0xF8, 0xF8}, {0, 0, 0x80}},
		{"Nova", View(kNova), {0xF8, 0xF8, 0xF8}, {0x07, 0x07, 0x07}, {0, 0, 0x80}},
		{"M2Max", View(kM2Max), {0xFF0, 0xFF0, 0xFF0}, {0x0F, 0x0F, 0x0F}, {0, 0, 0}},
		{"RK3562", View(kRk3562), {0x0F, 0x0F, 0x0F}, {0x0F, 0x0F, 0x0F}, {0, 0, 0}},
		{"1+2+4", View(kOnePlusTwo), {0x70, 0x70, 0x7F}, {0x0F, 0x0F, 0x0F}, {0, 0x40, 0}},
	};
	for (const Row& r : rows)
	{
		for (int hot = 2; hot <= 4; hot++)
		{
			Limits limits;
			limits.iop_thread = Choice::Off;
			limits.vu1_thread = hot >= 3 ? Choice::On : Choice::Off;
			limits.gs_split = hot >= 4 ? Choice::On : Choice::Off;
			const Plan plan = StandingLayout(r.view, limits);
			const std::string what = std::string(r.name) + ", " + std::to_string(hot) + " frame threads";
			EXPECT_EQ(plan.Mask(Thread::EE), r.frame[hot - 2]) << what;
			EXPECT_EQ(plan.Mask(Thread::GSFront), r.frame[hot - 2]) << what;
			EXPECT_EQ(plan.Mask(Thread::VU1), hot >= 3 ? r.frame[hot - 2] : 0) << what;
			EXPECT_EQ(plan.Mask(Thread::GSBack), hot >= 4 ? r.frame[hot - 2] : 0) << what;
			EXPECT_EQ(plan.helper_mask, r.helpers[hot - 2]) << what;
			EXPECT_EQ(plan.prime, r.prime[hot - 2]) << what;
			EXPECT_TRUE(IsValid(plan, r.view, limits)) << what;
			// Every plan the planner offers has the same masks for the same structure.
			for (const Plan& p : RankPlans(r.view, limits, std::nullopt))
			{
				if (p.vu1_thread == plan.vu1_thread && p.gs_split == plan.gs_split && !p.iop_thread)
					EXPECT_EQ(p.Mask(Thread::EE), r.frame[hot - 2]) << what;
			}
		}
	}
}

TEST(PlacementStanding, TheIopThreadJoinsTheFrameThreadsWhereAFastProcessorIsFree)
{
	// The IOP thread goes on the fast classes where the frame threads, the IOP thread counted, are no more than their
	// processors; else on the slow classes (two processors or more), as before. On the RG 476H the IOP thread on the
	// A55s ran at 83% of a core beside the helpers while one A76 had no frame thread.
	const Device kRg476h{"RG476H", {{0, 4, 336}, {4, 3, 869}, {7, 1, 1024}}};
	struct Row
	{
		const char* name;
		HostView view;
		u64 iop[3]; // the IOP thread's mask with 2, 3 and 4 other frame threads (EE, GS; with VU1; with the split too)
		u64 frame[3];
	};
	const Row rows[] = {
		{"RG476H", View(kRg476h), {0xF0, 0xF0, 0x0F}, {0xF0, 0xF0, 0xF0}},
		{"MQ65", View(kMq65), {0xF0, 0xF0, 0x0F}, {0xF0, 0xF0, 0xF0}},
		{"SD865", View(kSd865), {0xF0, 0xF0, 0x0F}, {0xF0, 0xF0, 0xF0}},
		// Two A78s: EE and GS fill them, and with VU1 the frame threads are on the whole set already; the IOP thread stays
		// on the A55s with the helpers.
		{"RG55G1", View(kRg55g1), {0x3F, 0x3F, 0x3F}, {0xC0, 0xFF, 0xFF}},
		{"Duo", View(kDuo), {0xF8, 0xF8, 0xF8}, {0xF8, 0xF8, 0xF8}},
	};
	for (const Row& r : rows)
	{
		for (int hot = 2; hot <= 4; hot++)
		{
			Limits limits;
			limits.iop_thread = Choice::On;
			limits.vu1_thread = hot >= 3 ? Choice::On : Choice::Off;
			limits.gs_split = hot >= 4 ? Choice::On : Choice::Off;
			const Plan plan = StandingLayout(r.view, limits);
			const std::string what = std::string(r.name) + ", " + std::to_string(hot) + " other frame threads";
			ASSERT_TRUE(plan.iop_thread) << what;
			EXPECT_EQ(plan.Mask(Thread::IOP), r.iop[hot - 2]) << what;
			EXPECT_EQ(plan.Mask(Thread::EE), r.frame[hot - 2]) << what;
			EXPECT_TRUE(IsValid(plan, r.view, limits)) << what;
		}
	}
}

TEST(PlacementStanding, WithoutDemandTheRestFollowByHowLittleTheyChange)
{
	const std::vector<Plan> list = RankPlans(View(kSd865), {}, std::nullopt);
	ASSERT_GE(list.size(), 2u);
	const Plan& standing = list[0];
	auto structural = [&](const Plan& p) {
		return (p.iop_thread != standing.iop_thread) + (p.gs_split != standing.gs_split) + (p.vu1_thread != standing.vu1_thread);
	};
	for (size_t i = 1; i < list.size(); i++)
		EXPECT_LE(structural(list[i - 1]), structural(list[i]));
}

// ---------------------------------------------------------------------------------------------------------------------
// 4. The IOP thread and the EE thread on one processor

namespace
{
	/// What the kernel does with a mask a thread asks for under a cpuset: the part inside the cpuset, or, when the two
	/// do not meet, nothing (sched_setaffinity fails) and the thread keeps the mask it inherited from the thread that
	/// created it.
	u64 Granted(u64 requested, u64 cpuset, u64 inherited)
	{
		const u64 inside = requested & cpuset;
		return inside ? inside : inherited;
	}
} // namespace

TEST(PlacementIopThread, UnderACpusetOfTheBigCoresTheIopThreadNeverLandsOnTheEesProcessor)
{
	// The SD865 with the app in a cpuset of cpu4-7, MTVU and the IOP thread on. The placement this replaced saw all
	// eight processors: it pinned the EE thread to cpu7, the first of its ordered list, and asked for the slow cores for
	// the IOP thread, which the cpuset refused, so the IOP thread kept the EE's cpu7. Measured under ROCKNIX:
	// Cpus_allowed_list 7 for both threads, both on cpu7 in every sample, God of War II at 41% and Shadow of the
	// Colossus at 26% of full speed.
	//
	// The plan is made from the cpuset, so every mask the applier asks for lies inside it and the kernel grants it as
	// asked; and the one mask of one processor is the prime's (four hot threads on the four big cores), which no other
	// thread may use, so the collapse cannot happen.
	const u64 cpuset = 0xF0;
	const Limits in_effect{Choice::On, Choice::Off, Choice::On};
	const Plan plan = First(View(kSd865, cpuset), std::nullopt, in_effect);
	const std::array<u64, kThreadCount> masks = ThreadMasks(plan);
	ASSERT_EQ(plan.prime, 0x80u);
	for (size_t t = 0; t < kThreadCount; t++)
	{
		EXPECT_EQ(Granted(masks[t], cpuset, cpuset), masks[t]) << "thread " << t;
		if (static_cast<Thread>(t) == plan.prime_owner)
			EXPECT_EQ(masks[t], plan.prime) << "thread " << t;
		else if (plan.Has(static_cast<Thread>(t))) // a thread the plan does not have takes turns with the EE, on its mask
		{
			EXPECT_GE(Count(masks[t]), 2) << "thread " << t;
			EXPECT_EQ(masks[t] & plan.prime, 0u) << "thread " << t << " may use the prime";
		}
	}
	const u64 ee = Granted(masks[static_cast<size_t>(Thread::EE)], cpuset, cpuset);
	const u64 iop = Granted(masks[static_cast<size_t>(Thread::IOP)], cpuset, ee);
	EXPECT_NE(iop, ee & (~ee + 1)) << "the IOP thread shares the EE thread's single processor";
	EXPECT_EQ(Granted(plan.helper_mask, cpuset, cpuset), plan.helper_mask);
}

TEST(PlacementIopThread, ThePlannerNeverPutsTheIopThreadOnTheEesProcessor)
{
	const HostView view = View(kSd865, 0xF0);
	for (const Plan& p : RankPlans(view, {}, std::nullopt))
	{
		if (!p.iop_thread)
			continue;
		// What it asks for is inside the cpuset, so the kernel grants it as asked.
		EXPECT_EQ(p.Mask(Thread::IOP) & ~u64{0xF0}, 0u);
		EXPECT_GE(Count(p.Mask(Thread::IOP)), 2);
		EXPECT_GE(Count(p.Mask(Thread::EE)), 2);
	}
	// The game database forces the IOP thread on for God of War II and Shadow of the Colossus.
	const Limits forced{Choice::On, Choice::Free, Choice::Free};
	const Plan first = First(view, std::nullopt, forced);
	EXPECT_TRUE(first.iop_thread);
	EXPECT_EQ(first.Mask(Thread::IOP), 0xF0u);
	EXPECT_EQ(first.Mask(Thread::EE), 0xF0u);
}

// ---------------------------------------------------------------------------------------------------------------------
// 5. A measured fact

TEST(PlacementMeasured, TheSplitWithTheIopThreadOffGainsOnAGsLimitedScene)
{
	// SD865, Sly 3, the IOP thread off and the split on: 16.72 to 12.78 ms.
	const HostView view = View(kSd865);
	const Plan standing = StandingLayout(view, {});
	const std::vector<Candidate> list = RankSwitches(view, GsLimited(), {}, standing);
	ASSERT_FALSE(list.empty());
	const Plan& first = list.front().plan;
	EXPECT_TRUE(first.gs_split);
	EXPECT_FALSE(first.iop_thread);
	EXPECT_LT(list.front().score.frame_seconds, ScorePlan(standing, DeriveClasses(view), GsLimited(), standing).frame_seconds);
}

// ---------------------------------------------------------------------------------------------------------------------
// 6. The GS split under Auto

namespace
{
	Limits Structure(bool iop, bool split, bool vu1)
	{
		const auto c = [](bool on) { return on ? Choice::On : Choice::Off; };
		return {c(iop), c(split), c(vu1)};
	}

	size_t SplitPlans(const std::vector<Plan>& plans)
	{
		return static_cast<size_t>(std::count_if(plans.begin(), plans.end(), [](const Plan& p) { return p.gs_split; }));
	}

	bool OffersSplit(const std::vector<Candidate>& list)
	{
		return std::any_of(list.begin(), list.end(), [](const Candidate& c) { return c.plan.gs_split; });
	}
} // namespace

TEST(PlacementSplit, UnderAutoTheRg55g1NeverTriesTheSplit)
{
	// The RG 55G1 has two A78s. EE, GS front and GS back are three frame threads, so with the split they get the whole
	// allowed set and the overflow runs on the A55s. The split never helped there: Sly 3 fell from 97 to 98% speed to 71 to
	// 78% on four first boots, and God of War II measured +0.5% and -0.9%. Under Auto it is no switch from any plan, no plan
	// offered and no valid plan, with the VU1 thread on and off, in the whole set and in a cpuset of the two A78s.
	const Demand shapes[] = {EeLimited(), GsLimited(), Light()};
	for (const HostView& view : {View(kRg55g1), View(kRg55g1, 0xC0)})
	{
		const std::string name = Count(AllowedOf(view)) == 2 ? "RG55G1 cpu6-7" : "RG55G1";
		for (const bool vu1 : {true, false})
		{
			for (const bool iop : {false, true})
			{
				const Plan current = StandingLayout(view, Structure(iop, false, vu1));
				for (const Demand& shape : shapes)
					EXPECT_FALSE(OffersSplit(RankSwitches(view, shape, {}, current))) << name << ", VU1 thread " << vu1 << ", IOP thread " << iop;
			}
			EXPECT_EQ(SplitPlans(RankPlans(view, {Choice::Free, Choice::Free, vu1 ? Choice::On : Choice::Off}, std::nullopt)), 0u) << name;
			Plan split;
			split.gs_split = true;
			split.vu1_thread = vu1;
			split = StandingMasks(split, DeriveClasses(view));
			EXPECT_FALSE(IsValid(split, view, {})) << name << ", VU1 thread " << vu1;
		}
		EXPECT_EQ(SplitPlans(RankPlans(view, {}, std::nullopt)), 0u) << name;
		EXPECT_FALSE(StandingLayout(view, {}).gs_split) << name;
	}
}

TEST(PlacementSplit, ThePlayersOnStillTurnsTheSplitOnOnTheRg55g1)
{
	const HostView view = View(kRg55g1);
	for (const Choice vu1 : {Choice::Free, Choice::On, Choice::Off})
	{
		const Limits on{Choice::Free, Choice::On, vu1};
		const Plan standing = StandingLayout(view, on);
		EXPECT_TRUE(standing.gs_split);
		EXPECT_TRUE(IsValid(standing, view, on));
		const std::vector<Plan> list = RankPlans(view, on, std::nullopt);
		ASSERT_FALSE(list.empty());
		EXPECT_EQ(list.front(), standing);
		EXPECT_EQ(SplitPlans(list), list.size());
	}
}

TEST(PlacementSplit, WhereTheFastClassesHoldItsFrameThreadsTheSplitIsOfferedAsBefore)
{
	// Four frame threads (EE, GS front, GS back, VU1) on four fast processors or more: the SD865 (prime and three A77s),
	// the RG 476H (prime and three A76s), the RG 477V (four A715s), the MQ65 (four A73s), the Duo (prime and four A720s).
	const Device kRg476h{"RG476H", {{0, 4, 336}, {4, 3, 869}, {7, 1, 1024}}};
	for (const Device* device : {&kSd865, &kRg476h, &kRg477v, &kMq65, &kDuo})
	{
		const HostView view = View(*device);
		for (const bool vu1 : {true, false})
		{
			for (const bool iop : {false, true})
			{
				const Plan current = StandingLayout(view, Structure(iop, false, vu1));
				EXPECT_TRUE(OffersSplit(RankSwitches(view, GsLimited(), {}, current))) << device->name << ", VU1 thread " << vu1 << ", IOP thread " << iop;
			}
		}
		EXPECT_EQ(SplitPlans(RankPlans(view, {}, std::nullopt)), 4u) << device->name;
	}

	// Three fast processors: the split fits without the VU1 thread and not with it.
	const Device kOnePlusTwo{"1+2+4", {{0, 4, 300}, {4, 2, 870}, {6, 1, 1024}}};
	const HostView view = View(kOnePlusTwo);
	EXPECT_TRUE(OffersSplit(RankSwitches(view, GsLimited(), {}, StandingLayout(view, Structure(false, false, false)))));
	EXPECT_FALSE(OffersSplit(RankSwitches(view, GsLimited(), {}, StandingLayout(view, Structure(false, false, true)))));
	for (const Plan& p : RankPlans(view, {}, std::nullopt))
		EXPECT_FALSE(p.gs_split && p.vu1_thread);
	EXPECT_EQ(SplitPlans(RankPlans(view, {}, std::nullopt)), 2u);
}

// --- the prime processor ---

TEST(PlacementPrime, OnlyAPartWithOneClearlyFasterCoreInItsBigClassHasAPrime)
{
	EXPECT_EQ(PrimeOf(View(kSd865)).prime, 0x80u);
	EXPECT_NEAR(PrimeOf(View(kSd865)).rest_speed, 871.0 / 1024.0, 1e-9);
	EXPECT_EQ(PrimeOf(View(kSd865)).rest, 0x70u);
	EXPECT_EQ(PrimeOf(View(kDuo)).prime, 0x80u);
	// Dimensity 8300: its prime is 3% over the other three. The Duo's foreground cpuset without cpu7: four alike.
	for (const HostView& view : {View(kRg477v), View(kDuo, 0x78), View(kMq65), View(kRg55g1), View(kM2Max), View(kRk3562),
			 View(kSd865, 0x70), View(kSd865, 0xC0)})
	{
		EXPECT_EQ(PrimeOf(view).prime, 0u);
		// Under every structure no plan has a prime and no mask is one processor.
		for (const Choice iop : {Choice::On, Choice::Off})
		{
			for (const Choice split : {Choice::On, Choice::Off})
			{
				const Limits limits{iop, split, Choice::On};
				for (const Plan& p : RankPlans(view, limits, std::nullopt))
				{
					EXPECT_EQ(p.prime, 0u);
					for (const u64 mask : ThreadMasks(p))
						EXPECT_TRUE(Count(mask) >= 2 || Count(AllowedOf(view)) < 2);
				}
			}
		}
	}
}

TEST(PlacementPrime, WithTheSplitTheBigClassIsFullAndTheBackThreadHasThePrime)
{
	// Four hot threads on the SD865's four big cores: the kernel trades the busiest among them, so the prime is given.
	const Plan plan = StandingLayout(View(kSd865), {Choice::Off, Choice::On, Choice::On});
	ASSERT_EQ(plan.prime, 0x80u);
	EXPECT_EQ(plan.prime_owner, Thread::GSBack);
	const std::array<u64, kThreadCount> masks = ThreadMasks(plan);
	EXPECT_EQ(masks[static_cast<size_t>(Thread::GSBack)], 0x80u);
	for (Thread t : {Thread::EE, Thread::GSFront, Thread::VU1})
		EXPECT_EQ(masks[static_cast<size_t>(t)], 0x70u);
	EXPECT_EQ(plan.helper_mask & 0x80u, 0u);
	EXPECT_TRUE(IsValid(plan, View(kSd865), {Choice::Off, Choice::On, Choice::On}));
	// A plan that gives the prime to a thread it does not have, or gives one where the rule gives none, is invalid.
	Plan wrong = plan;
	wrong.prime_owner = Thread::IOP;
	EXPECT_FALSE(IsValid(wrong, View(kSd865), {Choice::Off, Choice::On, Choice::On}));
	Plan three = StandingLayout(View(kSd865), {Choice::Off, Choice::Off, Choice::On});
	three.prime = 0x80;
	EXPECT_FALSE(IsValid(three, View(kSd865), {Choice::Off, Choice::Off, Choice::On}));
}

TEST(PlacementPrime, AThreeThreadLoadKeepsAllThreeOffEachOthersProcessor)
{
	// EE, GS and VU1 on the SD865, no split: three threads on four big cores, where the kernel already keeps each on a
	// processor of its own and gives the busiest the prime. Pinning one there instead cost 10.5% (God of War II) and
	// 21.5% (UYA) uncapped. So no plan for three has a prime, and every plan with one leaves its owner's processor to
	// it alone.
	const HostView view = View(kSd865);
	const Limits three{Choice::Off, Choice::Off, Choice::On};
	const Plan plan = RankPlans(view, three, std::nullopt).front();
	EXPECT_EQ(plan.prime, 0u);
	for (Thread t : {Thread::EE, Thread::GSFront, Thread::VU1})
		EXPECT_EQ(ThreadMasks(plan)[static_cast<size_t>(t)], 0xF0u);
	for (const Limits& limits : {Limits{Choice::Free, Choice::Free, Choice::Free}, Limits{Choice::On, Choice::On, Choice::On}})
	{
		for (const Plan& p : RankPlans(view, limits, std::nullopt))
		{
			if (!p.prime)
				continue;
			const std::array<u64, kThreadCount> masks = ProcessorMasks(p);
			for (size_t t = 0; t < kThreadCount; t++)
			{
				if (static_cast<Thread>(t) != p.prime_owner && masks[t])
					EXPECT_EQ(masks[t] & p.prime, 0u);
			}
		}
	}
}

// --- the prime with the GS split ---

TEST(PlacementPrime, WithTheSplitTheBackThreadHasThePrimeWhereverTheBigClassHoldsTheFrameThreads)
{
	// The Duo and the Nova with all eight cores allowed: four frame threads on five fast cores, a class with room. With the
	// split the prime is given all the same, the back thread its standing owner. On the Duo the kernel otherwise gave
	// cpu7 mostly to the EE, and the back thread alone on it ran Spider-Man 3 2.3 to 2.4% faster with the limiter off.
	// The Duo's foreground cpuset, cpu3-7, is one class with the prime in it.
	const Limits split = Structure(false, true, true);
	struct Row
	{
		const char* name;
		HostView view;
		u64 helpers; // without the prime, as the applier gives them
	};
	const Row rows[] = {
		{"Duo", View(kDuo), 0x07},
		{"Nova", View(kNova), 0x07},
		{"Duo cpu3-7", View(kDuo, 0xF8), 0x78},
	};
	for (const Row& r : rows)
	{
		const Plan plan = StandingLayout(r.view, split);
		ASSERT_EQ(plan.prime, 0x80u) << r.name;
		EXPECT_EQ(plan.prime_owner, Thread::GSBack) << r.name;
		const std::array<u64, kThreadCount> masks = ThreadMasks(plan);
		EXPECT_EQ(masks[static_cast<size_t>(Thread::GSBack)], 0x80u) << r.name;
		for (const Thread t : {Thread::EE, Thread::GSFront, Thread::VU1})
			EXPECT_EQ(masks[static_cast<size_t>(t)], 0x78u) << r.name;
		EXPECT_EQ(plan.helper_mask & ~plan.prime, r.helpers) << r.name;
		EXPECT_TRUE(IsValid(plan, r.view, split)) << r.name;
		// Every plan the planner offers with the split, fewer frame threads included, gives it to the back thread first.
		for (const Plan& p : RankPlans(r.view, {}, std::nullopt))
		{
			if (!p.gs_split)
				continue;
			EXPECT_EQ(p.prime, 0x80u) << r.name;
			EXPECT_EQ(p.prime_owner, Thread::GSBack) << r.name;
		}
	}
}

TEST(PlacementPrime, WithTheSplitAndTheIopThreadTheDuoIsAsBefore)
{
	// Five frame threads on the Duo's five fast processors: the class is exactly full, the back thread has the prime.
	const HostView view = View(kDuo);
	const Limits limits = Structure(true, true, true);
	const Plan plan = StandingLayout(view, limits);
	ASSERT_EQ(plan.prime, 0x80u);
	EXPECT_EQ(plan.prime_owner, Thread::GSBack);
	const std::array<u64, kThreadCount> masks = ThreadMasks(plan);
	EXPECT_EQ(masks[static_cast<size_t>(Thread::GSBack)], 0x80u);
	for (const Thread t : {Thread::EE, Thread::GSFront, Thread::VU1, Thread::IOP})
		EXPECT_EQ(masks[static_cast<size_t>(t)], 0x78u);
	EXPECT_EQ(plan.helper_mask, 0x07u);
}

TEST(PlacementPrime, WithoutAPrimeTheSplitReservesNothing)
{
	// No prime, no processor alone: the RG 477V (cpu7 3% faster than cpu4-6), the MQ65 and the Duo in cpu3-6 (four alike).
	// On the RG 477V the back thread alone on cpu7 took it from VU1, Sly 3's busiest thread, and Sly 3 ran 2.8% slower
	// with the limiter off.
	struct Row
	{
		const char* name;
		HostView view;
		u64 fast;
	};
	const Row rows[] = {
		{"RG477V", View(kRg477v), 0xF0},
		{"MQ65", View(kMq65), 0xF0},
		{"Duo cpu3-6", View(kDuo, 0x78), 0x78},
	};
	for (const Row& r : rows)
	{
		for (const bool iop : {false, true})
		{
			const Limits limits = Structure(iop, true, true);
			const Plan plan = StandingLayout(r.view, limits);
			ASSERT_TRUE(plan.gs_split) << r.name;
			EXPECT_EQ(plan.prime, 0u) << r.name;
			const std::array<u64, kThreadCount> masks = ThreadMasks(plan);
			for (const Thread t : {Thread::EE, Thread::GSFront, Thread::GSBack, Thread::VU1})
				EXPECT_EQ(masks[static_cast<size_t>(t)], r.fast) << r.name;
			EXPECT_EQ(ProcessorMasks(plan), plan.masks) << r.name << ": nothing is taken out of any mask";
		}
	}
}

TEST(PlacementPrime, OnTheSd865WithTheSplitAndTheVu1ThreadTheMasksAreMasters)
{
	// Four frame threads fill the four big cores: the prime rule applied before, and the masks are the same, the arbiter's
	// owners included. With the IOP thread on it goes to the little cores, as before.
	const HostView view = View(kSd865);
	for (const bool iop : {false, true})
	{
		const Limits limits = Structure(iop, true, true);
		for (const Thread owner : {Thread::GSBack, Thread::EE, Thread::GSFront, Thread::VU1})
		{
			Plan current = StandingLayout(view, limits);
			current.prime_owner = owner;
			const Plan plan = RankPlans(view, limits, current).front();
			ASSERT_EQ(plan.prime, 0x80u);
			EXPECT_EQ(plan.prime_owner, owner);
			const std::array<u64, kThreadCount> masks = ProcessorMasks(plan);
			for (const Thread t : {Thread::EE, Thread::GSFront, Thread::GSBack, Thread::VU1})
				EXPECT_EQ(masks[static_cast<size_t>(t)], t == owner ? 0x80u : 0x70u);
			EXPECT_EQ(masks[static_cast<size_t>(Thread::IOP)], iop ? 0x0Fu : 0u);
			EXPECT_EQ(plan.helper_mask, 0x0Fu);
		}
	}
}

TEST(PlacementPrime, OnTheSd865WithTheSplitAndNoVu1ThreadTheBackThreadHasThePrime)
{
	// Three frame threads on four big cores: with the split the prime is given, where before it was nobody's.
	const HostView view = View(kSd865);
	const Plan plan = StandingLayout(view, Structure(false, true, false));
	ASSERT_EQ(plan.prime, 0x80u);
	EXPECT_EQ(plan.prime_owner, Thread::GSBack);
	const std::array<u64, kThreadCount> masks = ProcessorMasks(plan);
	EXPECT_EQ(masks[static_cast<size_t>(Thread::GSBack)], 0x80u);
	EXPECT_EQ(masks[static_cast<size_t>(Thread::EE)], 0x70u);
	EXPECT_EQ(masks[static_cast<size_t>(Thread::GSFront)], 0x70u);
}

// ---------------------------------------------------------------------------------------------------------------------
// 7. A plan made for another cpuset

TEST(PlacementOtherCpuset, NoSwitchIsRankedAgainstAPlanForOtherProcessors)
{
	// A OnePlus 7 Pro (SD855: four A55, three A76, an A76 prime) back from the background: the plan in effect had been
	// made again for all eight processors, its frame threads on the big cores, while the classes it was judged with were
	// still those of the background's cpuset, cpu0-3. Scoring the switches against it found no class for the EE thread
	// and read an empty list: the app closed. Nothing is ranked against such a plan; on its own processors it still is.
	const Device sd855{"SD855", {{0, 4, 378}, {4, 3, 871}, {7, 1, 1024}}};
	const Plan whole = StandingLayout(View(sd855), {});
	ASSERT_EQ(whole.Mask(Thread::EE) & 0x0Fu, 0u);
	const Demand shapes[] = {EeLimited(), GsLimited(), Light()};
	for (const Demand& shape : shapes)
		EXPECT_TRUE(RankSwitches(View(sd855, 0x0F), shape, {}, whole).empty());
	EXPECT_FALSE(RankSwitches(View(sd855), GsLimited(), {}, whole).empty());
}
