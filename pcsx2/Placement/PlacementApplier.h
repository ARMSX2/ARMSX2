// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

// The one place that sets where the emulation threads run. ApplyPlan takes the host view (the cpuset bound and
// each processor's capacity), the structural choices in effect as Limits and the plan in effect; it asks the planner
// (Placement.h) and puts the first plan's masks on the EE, GS front, GS back, VU1 and IOP threads, on the threads that
// follow one of them (FollowThread), and on every other thread of the process (the helpers). The debug socket's forced
// masks (ThreadObserver) still win over the plan.
//
// It plans again when a VM boots, when settings are applied, when the IOP or GS back thread starts or stops, and
// when the cpuset bound changes; it puts the plan back on a thread whose mask something else changed. Both of
// the last two are seen by the observation sampler once a window. It runs whether AutoTune is on or off.

#include "Placement/Placement.h"

#include <array>
#include <optional>
#include <string>

namespace Placement
{
	/// The mask each of the five threads gets under a plan, indexed by Thread. A thread the plan does not have can
	/// still exist: the VU1 thread with MTVU off sleeps, and the IOP thread in Lockstep runs in turns with the EE.
	/// Either does its work in turn with the EE thread, so it gets the EE's mask.
	std::array<u64, kThreadCount> ThreadMasks(const Plan& plan);

	/// The mask a thread that follows each of the five gets under a plan (FollowThread), indexed by the leader: the
	/// leader's (ThreadMasks), except that a follower of the prime's owner gets the rest of the owner's class.
	std::array<u64, kThreadCount> FollowerMasks(const Plan& plan);

	enum class Check : u8
	{
		Keep,
		Reapply, // a thread's mask moved inside an unchanged bound: put the plan back on it
		Replan, // the bound changed: the plan was made for other processors
	};

	/// What to do after a window. `planned_bound` is the cpuset the plan was made for and `bound` the one read now,
	/// each empty when it could not be read. `requested` is, per thread, the mask the plan set (0 for a thread that was
	/// not there); `observed` is what the kernel reports now (empty when not read). Android resets every mask to the
	/// whole cpuset when it moves an app between cpusets, and moves it back without changing the bound when the app
	/// returns to the foreground: a mask with a processor outside the one set is a Reapply. A mask that reads as part of
	/// the one set is not: the kernel reports a thread's mask without the processors core_ctl has paused (the RG 55G1
	/// read a set 0x3f back as 0x2f, 0x1f, 0x0f), and setting it again would change nothing.
	Check CheckPlan(const std::optional<u64>& planned_bound, const std::optional<u64>& bound,
		const std::array<u64, kThreadCount>& requested, const std::array<std::optional<u64>, kThreadCount>& observed);

	/// The plan on one line: each thread's mask, the helpers' mask, the three structural bits and the bound.
	std::string DescribePlan(const Plan& plan, const std::optional<u64>& bound);

	/// Who decided the three threads (Placement::DescribeDecisions), added to the plan's log line and to ActivePlanText.
	void SetDecisionsText(const std::string& text);

	/// The structural choices in effect, as forced values: the IOP thread is On while a concurrent IOP thread runs, the
	/// split while the GS back thread runs, the VU1 thread with MTVU. The settings are read as the CPU thread last
	/// published them (Activate, PublishSettings), never on the thread that asks.
	Limits LimitsInEffect();

	/// The only function that sets the masks of the EE, GS front, GS back, VU1, IOP and helper threads. Returns the
	/// plan it applied, which is the planner's first; an empty host view applies nothing and returns `current`.
	Plan ApplyPlan(const HostView& host, const Limits& limits, const std::optional<Plan>& current);

	/// The plan the placement controller wants (PlacementRuntime). While it is valid for the processors and the threads
	/// that exist, it is the plan applied, at every re-plan; otherwise the planner's first plan is, until the threads
	/// it needs exist (an IOP thread that is starting, a GS back thread that waits for the renderer to reopen). Empty:
	/// the planner's first plan. Applied at once when it is valid now.
	void SetDesiredPlan(const std::optional<Plan>& plan);

	/// The plan in effect and the host view it was made for; empty before a plan.
	std::optional<Plan> PlanInEffect();
	std::optional<HostView> HostViewInEffect();

	/// Both from one reading. The sampler plans again when it reads a new cpuset, which can fall between two separate
	/// reads, and a plan made for other processors can have a thread on none of the host view's: a reader that takes a
	/// plan with its processors takes them from here.
	struct PlanOnHost
	{
		Plan plan;
		HostView host;
	};
	std::optional<PlanOnHost> PlanOnHostInEffect();

	/// Puts the plan's wait groups in effect (WaitPolicy.h). A policy the debug socket forces stays in effect over it.
	void ApplyWaits(const Plan& plan);

	/// Each processor's capacity (ReadCpuCapacities), read once per VM at its first use and then the same table for the
	/// runtime, the applier and the sampler until Deactivate: a processor whose reading changes meanwhile cannot put
	/// them on different layouts.
	std::vector<u32> CapacitiesForVm();

	/// VM boot: reads the host view and the limits in effect and applies a plan. From then on until Deactivate the
	/// placement keeps itself current. Deactivate drops the plan and puts every thread back on the whole cpuset.
	void Activate();
	void Deactivate();

	/// Plans again with the inputs of now and the plan in effect as `current`. Nothing happens while no VM runs.
	void Replan();
	/// The CPU thread, after it applied settings or reset the VM: publishes the VU1 thread setting and the IOP thread's
	/// mode for LimitsInEffect, then plans again.
	void PublishSettings();

	/// Once a window, from the observation sampler: the cpuset file's bound and each thread's mask as the kernel reports
	/// them, empty where not read this window. On a `full` window the bound is read and the helpers' mask is put on
	/// threads that are new since the last scan. Where the file gave nothing the bound is the probe's, taken only with
	/// `probe`: a move between cpusets moves the threads' masks too, so the sampler asks for it when a mask moved.
	/// Re-plans or re-applies per CheckPlan. Returns the bound it used, empty when none was read.
	std::optional<u64> OnWindow(const std::optional<u64>& file_bound, const std::array<std::optional<u64>, kThreadCount>& observed,
		bool full = true, bool probe = true);

	/// The bound the plan would be made for now: the cpuset file's, or the probe's on the calling thread where the file
	/// gives nothing (HostView.h, ChooseBound), with `capacity` the processors' capacities.
	std::optional<u64> ReadBound(const std::vector<u32>& capacity);

	/// While paused the UI can share the frame threads' processors, including the prime.
	constexpr u64 HelperMaskForPlan(const Plan& plan, std::optional<u64> bound, bool paused)
	{
		if (paused)
			return bound.value_or(~u64(0));
		const u64 rest = plan.helper_mask & ~plan.prime;
		return rest ? rest : plan.helper_mask;
	}

	/// Reapply the current mask after a pause transition or a change to the debug override.
	void PlaceHelpers();

	/// The helpers' mask in effect, 0 before a plan.
	u64 HelperMask();
	/// For a thread that places itself when it starts: the helpers' mask, or the whole cpuset before a plan.
	void PlaceCallingThreadAsHelper();

	/// A thread whose work a frame thread waits for follows that thread's mask, and is not a helper: a software
	/// renderer worker follows the GS front thread, the disc reader the EE thread (the EE sleeps on every read it
	/// cannot find read ahead: 34 to 36 ms in Sly 3 on the RG 477V with the reader on the little cores). Called on the
	/// thread itself; before a plan it keeps the mask it has.
	void FollowThread(Thread leader);
	void UnfollowThread();

	/// A frame thread about to wait for work a helper has already started (a pipeline a compile worker is building) lends
	/// it its own mask for the wait, so the wait lasts what the work takes on the frame thread's processors, not on the
	/// helpers'. ReturnHelper puts it back on the helpers' mask. Lend returns false and changes nothing before a plan.
	bool LendCallingThreadsMask(u32 tid);
	void ReturnHelper(u32 tid);

	class ScopedFollower
	{
	public:
		explicit ScopedFollower(Thread leader) { FollowThread(leader); }
		~ScopedFollower() { UnfollowThread(); }
		ScopedFollower(const ScopedFollower&) = delete;
		ScopedFollower& operator=(const ScopedFollower&) = delete;
	};

	/// The cpuset bound the plan in effect was made for; empty before a plan or when it could not be read.
	std::optional<u64> PlannedBound();

	/// The plan in effect as DescribePlan writes it, or "none". For the problem report.
	std::string ActivePlanText();
} // namespace Placement
