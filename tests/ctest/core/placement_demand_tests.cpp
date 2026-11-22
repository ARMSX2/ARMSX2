// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// What the placement planner is told each thread needs (pcsx2/Placement/PlacementDemand.h), built from scripted
// window records: work without spin, by the class it ran on; the IOP's and VU1's work while they run on the EE
// thread; little-core speed corrected from the emulator's own throughput.

#include <gtest/gtest.h>

#include "Placement/HostView.h"
#include "Placement/Placement.h"
#include "Placement/PlacementDemand.h"
#include "Placement/PlacementScore.h"

#include <optional>
#include <vector>

using namespace Placement;

namespace
{
	constexpr size_t Idx(Thread t) { return static_cast<size_t>(t); }

	// SD865: 4 A55 (cpu0-3), 3 A77 (cpu4-6), the A77 prime (cpu7). Two classes: 0xF0, then 0x0F.
	const std::vector<u32> kSd865 = {284, 284, 284, 284, 871, 871, 871, 1024};

	HostView View(const std::vector<u32>& capacity)
	{
		return MakeHostView(std::nullopt, capacity, static_cast<u32>(capacity.size()));
	}
	ThreadWindow Ran(double cpu_ms, double spin_ms, u64 mask)
	{
		ThreadWindow t;
		t.present = true;
		t.cpu_ms = cpu_ms;
		t.spin_ms = spin_ms;
		for (size_t cpu = 0; cpu < kMaxProcessors; cpu++)
		{
			if (mask & (u64{1} << cpu))
				t.cpu_samples[cpu] = 10;
		}
		t.confined = true;
		return t;
	}

	Plan Sd865Plan(bool iop, bool vu1)
	{
		Plan p;
		p.masks[Idx(Thread::EE)] = 0xF0;
		p.masks[Idx(Thread::GSFront)] = 0xF0;
		p.masks[Idx(Thread::VU1)] = vu1 ? 0xF0 : 0;
		p.masks[Idx(Thread::IOP)] = iop ? 0x0F : 0;
		p.iop_thread = iop;
		p.vu1_thread = vu1;
		p.helper_mask = 0x0F;
		return p;
	}

	DemandWindow Thirty()
	{
		DemandWindow w;
		w.seconds = 0.5;
		w.frames = 30;
		w.budget_seconds = 1.0 / 59.94;
		return w;
	}
} // namespace

TEST(PlacementDemand, WorkIsCpuTimeWithoutSpinInFastestCoreSeconds)
{
	DemandModel model;
	const std::vector<ProcessorClass> classes = DeriveClasses(View(kSd865));
	model.Reset(classes);

	DemandWindow w = Thirty();
	w.threads[Idx(Thread::EE)] = Ran(300.0, 60.0, 0xF0); // 240 ms of work on the big cores
	w.threads[Idx(Thread::GSFront)] = Ran(150.0, 0.0, 0x0F); // 150 ms on the little ones
	w.threads[Idx(Thread::VU1)] = Ran(90.0, 30.0, 0xF0);
	const std::optional<Demand> d = model.Observe(w, Sd865Plan(false, true));
	ASSERT_TRUE(d.has_value());
	EXPECT_NEAR(d->threads[Idx(Thread::EE)].work, 0.240 / 30, 1e-9);
	EXPECT_NEAR(d->threads[Idx(Thread::GSFront)].work, 0.150 * classes[1].speed / 30, 1e-9);
	EXPECT_NEAR(d->threads[Idx(Thread::VU1)].work, 0.060 / 30, 1e-9);
	EXPECT_NEAR(d->frame_seconds, 0.5 / 30, 1e-12);
}

TEST(PlacementDemand, TheIopOnTheEeThreadIsUnknownUntilItHasHadAThreadOfItsOwn)
{
	DemandModel model;
	model.Reset(DeriveClasses(View(kSd865)));

	DemandWindow inline_iop = Thirty();
	inline_iop.threads[Idx(Thread::EE)] = Ran(300.0, 0.0, 0xF0);
	inline_iop.iop_cycles = 1'000'000;
	std::optional<Demand> d = model.Observe(inline_iop, Sd865Plan(false, true));
	ASSERT_TRUE(d.has_value());
	EXPECT_FALSE(d->threads[Idx(Thread::IOP)].known);
	EXPECT_EQ(d->threads[Idx(Thread::IOP)].work, 0.0) << "unknown, not zero: it stays in the EE's figure";
	EXPECT_NEAR(d->threads[Idx(Thread::EE)].work, 0.300 / 30, 1e-9);

	// A plan that gives the IOP a thread only ties with the one in effect.
	const HostView host = View(kSd865);
	const Plan off = Sd865Plan(false, true);
	Plan on = off;
	on.iop_thread = true;
	on.masks[Idx(Thread::IOP)] = 0xF0;
	const std::vector<ProcessorClass> classes = DeriveClasses(host);
	Demand shaped = *d;
	shaped[Thread::GSFront].work = 0.002;
	EXPECT_DOUBLE_EQ(ScorePlan(on, classes, shaped, off).frame_seconds, ScorePlan(off, classes, shaped, off).frame_seconds);

	// With its own thread: 60 ms of IOP work on the big cores for 1M cycles.
	DemandWindow threaded = Thirty();
	threaded.threads[Idx(Thread::EE)] = Ran(240.0, 0.0, 0xF0);
	threaded.threads[Idx(Thread::IOP)] = Ran(60.0, 0.0, 0xF0);
	threaded.iop_cycles = 1'000'000;
	model.Observe(threaded, Sd865Plan(true, true));
	ASSERT_TRUE(model.Learned().iop_cost_per_cycle.has_value());
	EXPECT_NEAR(*model.Learned().iop_cost_per_cycle, 0.060 / 1'000'000, 1e-15);

	// Back on the EE thread: the learned cost is taken out of the EE's figure.
	d = model.Observe(inline_iop, Sd865Plan(false, true));
	EXPECT_TRUE(d->threads[Idx(Thread::IOP)].known);
	EXPECT_NEAR(d->threads[Idx(Thread::IOP)].work, 0.060 / 30, 1e-9);
	EXPECT_NEAR(d->threads[Idx(Thread::EE)].work, 0.240 / 30, 1e-9);
}

TEST(PlacementDemand, ALittleCoresSpeedIsCorrectedFromTheEmulatorsOwnThroughput)
{
	DemandModel model;
	const std::vector<ProcessorClass> classes = DeriveClasses(View(kSd865));
	model.Reset(classes);
	EXPECT_NEAR(model.Learned().class_speed[1], 284.0 / 1024.0, 1e-9) << "starts at the capacity ratio";

	// VU1 runs 2M cycles in 100 ms on a big core and in 500 ms on a little one: a fifth of the speed.
	Plan big = Sd865Plan(false, true);
	Plan little = big;
	little.masks[Idx(Thread::VU1)] = 0x0F;
	for (int i = 0; i < 20; i++)
	{
		DemandWindow w = Thirty();
		w.threads[Idx(Thread::EE)] = Ran(100.0, 0.0, 0xF0);
		const bool on_little = i % 2;
		w.threads[Idx(Thread::VU1)] = Ran(on_little ? 500.0 : 100.0, 0.0, on_little ? 0x0F : 0xF0);
		w.vu1_cycles = 2'000'000;
		model.Observe(w, on_little ? little : big);
	}
	EXPECT_TRUE(model.Learned().class_speed_measured[1]);
	EXPECT_NEAR(model.Learned().class_speed[1], 0.2, 0.02);
}


TEST(PlacementDemand, AWindowWhoseMaskSpannedClassesTeachesNoClassSpeed)
{
	// The same windows, but VU1's mask spanned both classes and its one sample a window happened to land where it ran:
	// one moment says nothing about the whole window, so the little class keeps its capacity ratio.
	DemandModel model;
	const std::vector<ProcessorClass> classes = DeriveClasses(View(kSd865));
	model.Reset(classes);
	Plan floating = Sd865Plan(false, true);
	floating.masks[Idx(Thread::VU1)] = 0xFF;
	for (int i = 0; i < 20; i++)
	{
		DemandWindow w = Thirty();
		w.threads[Idx(Thread::EE)] = Ran(100.0, 0.0, 0xF0);
		const bool on_little = i % 2;
		w.threads[Idx(Thread::VU1)] = Ran(on_little ? 500.0 : 100.0, 0.0, on_little ? 0x0F : 0xF0);
		w.threads[Idx(Thread::VU1)].confined = false;
		w.vu1_cycles = 2'000'000;
		model.Observe(w, floating);
	}
	EXPECT_FALSE(model.Learned().class_speed_measured[1]);
	EXPECT_NEAR(model.Learned().class_speed[1], 284.0 / 1024.0, 1e-9);
}

TEST(PlacementDemand, SpinIsKeptByWaitGroupForEachThreadThePlanHas)
{
	DemandModel model;
	model.Reset(DeriveClasses(View(kSd865)));
	DemandWindow w = Thirty();
	w.threads[Idx(Thread::EE)] = Ran(300.0, 60.0, 0xF0);
	w.threads[Idx(Thread::EE)].spin_by_group_ms[static_cast<size_t>(WaitGroup::FrameLimiter)] = 45.0;
	w.threads[Idx(Thread::EE)].spin_by_group_ms[kWaitGroupCount] = 15.0; // in no group: the waits on the IOP
	w.threads[Idx(Thread::GSFront)] = Ran(150.0, 30.0, 0xF0);
	w.threads[Idx(Thread::GSFront)].spin_by_group_ms[static_cast<size_t>(WaitGroup::GSForWork)] = 30.0;
	const std::optional<Demand> d = model.Observe(w, Sd865Plan(false, false));
	ASSERT_TRUE(d.has_value());
	EXPECT_NEAR((*d)[Thread::EE].spin[static_cast<size_t>(WaitGroup::FrameLimiter)], 0.045 / 30, 1e-12);
	EXPECT_NEAR((*d)[Thread::EE].spin[kWaitGroupCount], 0.015 / 30, 1e-12);
	EXPECT_NEAR((*d)[Thread::GSFront].spin[static_cast<size_t>(WaitGroup::GSForWork)], 0.030 / 30, 1e-12);
	EXPECT_EQ((*d)[Thread::VU1].spin[static_cast<size_t>(WaitGroup::VU1ForWork)], 0.0) << "the plan has no VU1 thread";
}

TEST(PlacementDemand, TheModelsProcessorTimeForThePlanInEffectIsTheGamesWorkAndSpin)
{
	// The SD865, every wait spinning: the model said 66.73 ms of CPU per frame for every game (four threads, each busy
	// the whole frame) where the devices measured 24 to 50. Its figure for the plan in effect is now the work and the
	// spin measured, and a group set to sleep takes its spin off.
	const HostView host = View(kSd865);
	const std::vector<ProcessorClass> classes = DeriveClasses(host);
	const Plan plan = Sd865Plan(false, true);
	const auto game = [&](double ee_ms, double gs_ms, double vu1_ms, double gs_spin_ms) {
		DemandModel model;
		model.Reset(classes);
		DemandWindow w = Thirty();
		w.threads[Idx(Thread::EE)] = Ran(ee_ms, 0.0, 0xF0);
		w.threads[Idx(Thread::GSFront)] = Ran(gs_ms + gs_spin_ms, gs_spin_ms, 0xF0);
		w.threads[Idx(Thread::GSFront)].spin_by_group_ms[static_cast<size_t>(WaitGroup::GSForWork)] = gs_spin_ms;
		w.threads[Idx(Thread::VU1)] = Ran(vu1_ms, 0.0, 0xF0);
		return *model.Observe(w, plan);
	};
	const Demand light = game(120.0, 90.0, 60.0, 30.0);
	const Demand heavy = game(240.0, 210.0, 150.0, 60.0);
	const double light_cpu = ScorePlan(plan, classes, light, plan).cpu_seconds;
	const double heavy_cpu = ScorePlan(plan, classes, heavy, plan).cpu_seconds;
	EXPECT_NEAR(light_cpu, (0.120 + 0.090 + 0.060 + 0.030) / 30, 1e-9);
	EXPECT_NEAR(heavy_cpu, (0.240 + 0.210 + 0.150 + 0.060) / 30, 1e-9);

	Plan asleep = plan;
	asleep.waits[static_cast<size_t>(WaitGroup::GSForWork)] = Wait::Sleep;
	EXPECT_NEAR(ScorePlan(asleep, classes, light, plan).cpu_seconds, light_cpu - 0.030 / 30, 1e-9);
}

TEST(PlacementDemand, ThreadsSharingTooFewProcessorsCostNoMoreProcessorTimeThanTheyUsed)
{
	// The RG 55G1: EE, GS and VU1 spinning on its two A78s. The model's processor time came out 20 to 26% over what the
	// process measured (42.5 against 34.4 ms per frame on Burnout 3), because it counted the slowdown of three threads
	// sharing two processors as processor time; sharing stretches a thread's wall time, not its processor time. It also
	// made a sleeping wait there look like a saving of its whole share of that slowdown.
	const HostView host = View({439, 439, 439, 439, 439, 439, 1024, 1024});
	const std::vector<ProcessorClass> classes = DeriveClasses(host);
	Plan plan;
	plan.masks[Idx(Thread::EE)] = 0xC0;
	plan.masks[Idx(Thread::GSFront)] = 0xC0;
	plan.masks[Idx(Thread::VU1)] = 0xC0;
	plan.vu1_thread = true;
	plan.helper_mask = 0x3F;
	DemandModel model;
	model.Reset(classes);
	DemandWindow w = Thirty();
	w.threads[Idx(Thread::EE)] = Ran(180.0, 40.0, 0xC0);
	w.threads[Idx(Thread::EE)].spin_by_group_ms[static_cast<size_t>(WaitGroup::FrameLimiter)] = 40.0;
	w.threads[Idx(Thread::GSFront)] = Ran(160.0, 50.0, 0xC0);
	w.threads[Idx(Thread::GSFront)].spin_by_group_ms[static_cast<size_t>(WaitGroup::GSForWork)] = 50.0;
	w.threads[Idx(Thread::VU1)] = Ran(120.0, 40.0, 0xC0);
	w.threads[Idx(Thread::VU1)].spin_by_group_ms[static_cast<size_t>(WaitGroup::VU1ForWork)] = 40.0;
	const Demand d = *model.Observe(w, plan);
	const double measured = (0.180 + 0.160 + 0.120) / 30;
	EXPECT_NEAR(ScorePlan(plan, classes, d, plan).cpu_seconds, measured, 1e-9);

	Plan asleep = plan;
	asleep.waits[static_cast<size_t>(WaitGroup::GSForWork)] = Wait::Sleep;
	EXPECT_NEAR(ScorePlan(asleep, classes, d, plan).cpu_seconds, measured - 0.050 / 30, 1e-9) << "a sleep saves its spin, no more";
}
