// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "Placement/PlacementApplier.h"
#include "Placement/HostView.h"
#include "Placement/ThreadObserver.h"
#include "Placement/WaitPolicy.h"

#include "IopThread/IopThread.h"
#include "PerformanceMetrics.h"
#include "IopThread/IopThreadVm.h"
#include "Config.h"
#ifdef __ANDROID__
#include "VMManager.h"
#endif

#include "common/Console.h"

#include "fmt/format.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <mutex>
#include <unordered_map>

static_assert(static_cast<size_t>(ThreadObserver::Role::Count) == Placement::kThreadCount);
static_assert(static_cast<size_t>(ThreadObserver::Role::IOP) == static_cast<size_t>(Placement::Thread::IOP));
static_assert(static_cast<size_t>(ThreadObserver::Role::GSBack) == static_cast<size_t>(Placement::Thread::GSBack));

namespace Placement
{
	namespace
	{
		constexpr size_t Idx(Thread t) { return static_cast<size_t>(t); }

		std::string MaskText(u64 mask)
		{
			return mask ? fmt::format("0x{:x}", mask) : std::string("-");
		}

		// Everything below is guarded by s_mutex. Lock order: s_mutex, then ThreadObserver's own locks, or s_mutex, then
		// s_view_mutex. The sampler holds s_mutex across system calls (the cpuset probe, the task scan, setting masks).
		std::recursive_mutex s_mutex;
		bool s_active = false;
		std::vector<u32> s_capacity; // per processor: CapacitiesForVm
		CgroupMounts s_mounts;
		std::optional<Plan> s_plan;
		std::optional<Plan> s_desired;
		std::optional<HostView> s_host;
		std::optional<u64> s_planned_bound;
		// Per thread, the mask the plan set on it, 0 for a thread that was not there.
		std::array<u64, kThreadCount> s_granted = {};
		std::string s_plan_text;
		std::string s_decisions_text;
		bool s_reapply_logged = false; // the first put-back under a plan is logged, the rest are not
		// The structural settings LimitsInEffect reads, as the CPU thread last published them (PublishSettings): the IOP
		// and GS back threads re-plan at their start and exit while the CPU thread may be loading settings.
		std::atomic<bool> s_vu1_thread{false};
		std::atomic<bool> s_iop_threaded{false};

		// A copy of the plan, its host view and its text for the CPU thread's reads once a window (PlanInEffect,
		// HostViewInEffect, ActivePlanText), which take only s_view_mutex: it is held for copies alone, never across a
		// system call, so the EE thread never waits on the sampler's system calls. Written with s_mutex held.
		std::mutex s_view_mutex;
		std::optional<Plan> s_view_plan;
		std::optional<HostView> s_view_host;
		std::string s_view_text = "none";

		// The capacities of the VM's processors, read at its first use (CapacitiesForVm); empty between VMs.
		std::mutex s_vm_capacity_mutex;
		std::optional<std::vector<u32>> s_vm_capacity;

		void PublishViewLocked()
		{
			std::string text = s_plan_text.empty() ? (s_decisions_text.empty() ? std::string("none") : fmt::format("none; {}", s_decisions_text)) :
			                                          (s_decisions_text.empty() ? s_plan_text : fmt::format("{}; {}", s_plan_text, s_decisions_text));
			std::unique_lock lock(s_view_mutex);
			s_view_plan = s_plan;
			s_view_host = s_plan ? s_host : std::nullopt;
			s_view_text = std::move(text);
		}

		// Helper threads already on the helpers' mask in effect, so a window only touches threads that are new. Sorted.
		// The lister and both lists keep their storage, so a window that finds no new thread allocates nothing.
		u64 s_helpers_placed_mask = 0;
		std::vector<u32> s_helpers_placed;
		std::vector<u32> s_helpers_seen;
		TaskLister s_tasks;

		bool HelperPlaced(u32 tid)
		{
			return std::binary_search(s_helpers_placed.begin(), s_helpers_placed.end(), tid);
		}
		// Threads that follow a frame thread's mask (FollowThread), by thread id.
		std::unordered_map<u32, Thread> s_followers;

		u64 HelperMaskLocked()
		{
			if (const u64 forced = ThreadObserver::ForcedHelperMask())
				return forced;
			if (!s_plan)
				return 0;
#ifdef __ANDROID__
			const bool paused = VMManager::GetState() == VMState::Paused;
#else
			constexpr bool paused = false;
#endif
			return HelperMaskForPlan(*s_plan, s_planned_bound, paused);
		}

		// The mask a follower of `leader` gets: the leader's forced mask, or FollowerMasks; 0 before a plan.
		u64 FollowerMaskLocked(Thread leader)
		{
			if (!s_plan)
				return 0;
			return ThreadObserver::ForcedMask(static_cast<ThreadObserver::Role>(leader)).value_or(FollowerMasks(*s_plan)[Idx(leader)]);
		}

		void PlaceFollowersLocked()
		{
			for (const auto& [tid, leader] : s_followers)
			{
				if (const u64 mask = FollowerMaskLocked(leader))
					SetAffinity(tid, mask);
			}
		}

		// Every thread of the process other than the five and the followers is a helper. With `all`, every one of
		// them is set again; otherwise only those not yet placed under the mask in effect.
		void PlaceHelpersLocked(bool all)
		{
			const u64 mask = HelperMaskLocked();
			if (mask == 0)
				return;
			if (all || mask != s_helpers_placed_mask)
			{
				s_helpers_placed.clear();
				s_helpers_placed_mask = mask;
			}
			const std::array<u32, kThreadCount> hot = ThreadObserver::RegisteredThreads();
			s_helpers_seen.clear();
			for (const u32 tid : s_tasks.List())
			{
				if (std::find(hot.begin(), hot.end(), tid) != hot.end() || s_followers.count(tid))
					continue;
				s_helpers_seen.push_back(tid);
				if (!HelperPlaced(tid))
					SetAffinity(tid, mask);
			}
			// Every helper seen is placed now; threads that exited drop out, so a reused thread id is placed again.
			std::sort(s_helpers_seen.begin(), s_helpers_seen.end());
			s_helpers_placed.swap(s_helpers_seen);
		}

		// Android's performance hint session is given the threads the plan has: the ones that run all frame.
		void HintThreadsLocked(const Plan& plan)
		{
			const std::array<u32, kThreadCount> tids = ThreadObserver::RegisteredThreads();
			std::vector<int32_t> hinted;
			for (size_t i = 0; i < kThreadCount; i++)
			{
				if (tids[i] != 0 && plan.masks[i] != 0)
					hinted.push_back(static_cast<int32_t>(tids[i]));
			}
			PerformanceMetrics::AdpfSetThreads(hinted);
		}

		void ApplyMasksLocked(const Plan& plan)
		{
			const std::array<u64, kThreadCount> masks = ThreadMasks(plan);
			for (size_t i = 0; i < kThreadCount; i++)
				s_granted[i] = ThreadObserver::SetThreadMask(static_cast<ThreadObserver::Role>(i), masks[i]) ? masks[i] : 0;
			PlaceFollowersLocked();
			PlaceHelpersLocked(true);
			HintThreadsLocked(plan);
		}

		void TakePlanLocked(const Plan& plan)
		{
			const bool changed = !s_plan || *s_plan != plan;
			s_plan = plan;
			ApplyMasksLocked(plan);
			ApplyWaits(plan);
			if (changed)
			{
				s_plan_text = DescribePlan(plan, s_planned_bound);
				s_reapply_logged = false;
				Console.WriteLn("Placement: %s; %s", s_plan_text.c_str(), s_decisions_text.c_str());
			}
			PublishViewLocked();
		}

		// The cpuset file, or where it gives nothing, the probe on the calling thread (ChooseBound). Under s_mutex, so a
		// probe never runs while the applier sets that thread's mask.
		std::optional<u64> ReadBoundLocked(const std::optional<u64>& file, const std::vector<u32>& capacity)
		{
			return ChooseBound(file, file ? std::nullopt : ProbeBoundByAffinity(), capacity);
		}

		HostView ReadHostViewLocked(std::optional<u64>* bound)
		{
			*bound = ReadBoundLocked(ReadCpusetBound(s_mounts).cpus, s_capacity);
			return MakeHostView(*bound, s_capacity, ConfiguredProcessorCount());
		}

		void ReplanLocked()
		{
			if (!s_active)
				return;
			std::optional<u64> bound;
			const HostView host = ReadHostViewLocked(&bound);
			s_planned_bound = bound;
			s_host = host;
			const Limits limits = LimitsInEffect();
			// A desired plan from the store carries no prime: the rule gives it one for this host, owned as it was.
			const std::optional<Thread> owner = (s_plan && s_plan->prime) ? std::optional<Thread>(s_plan->prime_owner) : std::nullopt;
			const std::optional<Plan> desired = s_desired ? std::optional<Plan>(FitPrime(*s_desired, PrimeOf(host), owner)) : std::nullopt;
			if (desired && IsValid(*desired, host, limits))
				TakePlanLocked(*desired);
			else
				ApplyPlan(host, limits, s_plan);
			PublishViewLocked(); // the host view, where no plan was taken
		}
	} // namespace

	std::array<u64, kThreadCount> ThreadMasks(const Plan& plan)
	{
		std::array<u64, kThreadCount> masks = ProcessorMasks(plan);
		const u64 ee = masks[Idx(Thread::EE)];
		for (u64& mask : masks)
		{
			if (mask == 0)
				mask = ee;
		}
		return masks;
	}

	std::array<u64, kThreadCount> FollowerMasks(const Plan& plan)
	{
		// The prime is its owner's alone: a follower of the owner gets the rest of the owner's class.
		std::array<u64, kThreadCount> masks = ThreadMasks(plan);
		const u64 rest = plan.Mask(plan.prime_owner) & ~plan.prime;
		for (u64& mask : masks)
		{
			if (plan.prime != 0 && mask == plan.prime && rest != 0)
				mask = rest;
		}
		return masks;
	}

	Check CheckPlan(const std::optional<u64>& planned_bound, const std::optional<u64>& bound,
		const std::array<u64, kThreadCount>& requested, const std::array<std::optional<u64>, kThreadCount>& observed)
	{
		// An unreadable bound is no evidence of a change: the thread masks then say whether anything moved.
		if (bound && bound != planned_bound)
			return Check::Replan;
		for (size_t i = 0; i < kThreadCount; i++)
		{
			if (requested[i] != 0 && observed[i] && (*observed[i] == 0 || (*observed[i] & ~requested[i]) != 0))
				return Check::Reapply;
		}
		return Check::Keep;
	}

	std::string DescribePlan(const Plan& plan, const std::optional<u64>& bound)
	{
		static constexpr std::array<const char*, kThreadCount> names = {"EE", "GS", "GSBack", "VU1", "IOP"};
		const std::array<u64, kThreadCount> masks = ProcessorMasks(plan);
		return fmt::format("EE {} GS {} GSBack {} VU1 {} IOP {} helpers {}; IOP thread {}, GS split {}, VU1 thread {}{}{}; cpuset {}",
			MaskText(masks[Idx(Thread::EE)]), MaskText(masks[Idx(Thread::GSFront)]), MaskText(masks[Idx(Thread::GSBack)]),
			MaskText(masks[Idx(Thread::VU1)]), MaskText(masks[Idx(Thread::IOP)]), MaskText(plan.helper_mask),
			plan.iop_thread ? "on" : "off", plan.gs_split ? "on" : "off", plan.vu1_thread ? "on" : "off",
			plan.prime ? ", prime " : "", plan.prime ? names[Idx(plan.prime_owner)] : "",
			bound ? MaskText(*bound) : std::string("unread"));
	}

	Limits LimitsInEffect()
	{
		const auto forced = [](bool on) { return on ? Choice::On : Choice::Off; };
		Limits limits;
		limits.iop_thread = forced(ThreadObserver::IsRegistered(ThreadObserver::Role::IOP) && s_iop_threaded.load(std::memory_order_acquire));
		limits.gs_split = forced(ThreadObserver::IsRegistered(ThreadObserver::Role::GSBack));
		limits.vu1_thread = forced(s_vu1_thread.load(std::memory_order_acquire));
		return limits;
	}

	void PublishSettings()
	{
		s_vu1_thread.store(EmuConfig.Speedhacks.vuThread, std::memory_order_release);
		s_iop_threaded.store(IopThread::g_thread.Mode() == IopThreadMode::Threaded, std::memory_order_release);
		Replan();
	}

	Plan ApplyPlan(const HostView& host, const Limits& limits, const std::optional<Plan>& current)
	{
		std::unique_lock lock(s_mutex);
		const std::vector<Plan> ranked = RankPlans(host, limits, current);
		if (ranked.empty())
			return current.value_or(Plan{});

		const Plan plan = ranked.front();
		TakePlanLocked(plan);
		return plan;
	}

	void SetDesiredPlan(const std::optional<Plan>& plan)
	{
		std::unique_lock lock(s_mutex);
		s_desired = plan;
		ReplanLocked();
	}

	std::optional<Plan> PlanInEffect()
	{
		std::unique_lock lock(s_view_mutex);
		return s_view_plan;
	}

	std::optional<HostView> HostViewInEffect()
	{
		std::unique_lock lock(s_view_mutex);
		return s_view_host;
	}

	std::optional<PlanOnHost> PlanOnHostInEffect()
	{
		std::unique_lock lock(s_view_mutex);
		if (!s_view_plan || !s_view_host)
			return std::nullopt;
		return PlanOnHost{*s_view_plan, *s_view_host};
	}

	void ApplyWaits(const Plan& plan)
	{
		for (size_t g = 0; g < kWaitGroupCount; g++)
			SetWaitPolicy(static_cast<WaitGroup>(g), plan.waits[g]);
	}

	std::vector<u32> CapacitiesForVm()
	{
		std::unique_lock lock(s_vm_capacity_mutex);
		if (!s_vm_capacity)
			s_vm_capacity = ReadCpuCapacities();
		return *s_vm_capacity;
	}

	void Activate()
	{
		s_vu1_thread.store(EmuConfig.Speedhacks.vuThread, std::memory_order_release);
		s_iop_threaded.store(IopThread::g_thread.Mode() == IopThreadMode::Threaded, std::memory_order_release);
		std::unique_lock lock(s_mutex);
		s_capacity = CapacitiesForVm();
		s_mounts = ReadCgroupMounts();
		s_plan.reset();
		s_active = true;
		PublishViewLocked();
		ReplanLocked();
	}

	void Deactivate()
	{
		std::unique_lock lock(s_mutex);
		// Every thread back on the whole cpuset: the CPU and GS threads and the UI outlive the VM.
		if (s_plan)
		{
			for (const u32 tid : ListTasks())
				SetAffinity(tid, ~u64(0));
		}
		s_active = false;
		s_plan.reset();
		s_desired.reset();
		s_host.reset();
		s_planned_bound.reset();
		s_granted = {};
		s_plan_text.clear();
		s_helpers_placed.clear();
		s_helpers_placed_mask = 0;
		PublishViewLocked();
		std::unique_lock capacity_lock(s_vm_capacity_mutex);
		s_vm_capacity.reset();
	}

	void Replan()
	{
		std::unique_lock lock(s_mutex);
		ReplanLocked();
	}

	std::optional<u64> ReadBound(const std::vector<u32>& capacity)
	{
		std::unique_lock lock(s_mutex);
		return ReadBoundLocked(ReadCpusetBound(ReadCgroupMounts()).cpus, capacity);
	}

	std::optional<u64> OnWindow(const std::optional<u64>& file_bound, const std::array<std::optional<u64>, kThreadCount>& observed,
		bool full, bool probe)
	{
		std::unique_lock lock(s_mutex);
		if (!s_active || !s_plan)
			return file_bound;
		// Only a full window reads the bound; where the file gives nothing, the probe stands in for it when asked.
		const std::optional<u64> bound = (full && (file_bound || probe)) ? ReadBoundLocked(file_bound, s_capacity) : std::nullopt;
		const bool scan_helpers = full;

		// A forced thread is the debug socket's; it is not compared with the plan.
		std::array<u64, kThreadCount> granted = s_granted;
		for (size_t i = 0; i < kThreadCount; i++)
		{
			if (ThreadObserver::ForcedMask(static_cast<ThreadObserver::Role>(i)))
				granted[i] = 0;
		}
		switch (CheckPlan(s_planned_bound, bound, granted, observed))
		{
			case Check::Replan:
				ReplanLocked();
				return bound;
			case Check::Reapply:
				if (!s_reapply_logged)
					Console.WriteLn("Placement: a thread's mask moved inside the same cpuset; the plan is put back.");
				s_reapply_logged = true;
				ApplyMasksLocked(*s_plan);
				return bound;
			case Check::Keep:
				if (scan_helpers)
					PlaceHelpersLocked(false);
				return bound;
		}
		return bound;
	}

	void PlaceHelpers()
	{
		std::unique_lock lock(s_mutex);
		PlaceHelpersLocked(true);
	}

	u64 HelperMask()
	{
		std::unique_lock lock(s_mutex);
		return HelperMaskLocked();
	}

	void PlaceCallingThreadAsHelper()
	{
		std::unique_lock lock(s_mutex);
		const u32 tid = CurrentThreadId();
		if (tid == 0)
			return;
		// Before a plan there is no helpers' mask, and the thread still must not keep a mask it inherited: the cpuset.
		const u64 mask = HelperMaskLocked();
		SetAffinity(tid, mask ? mask : ~u64(0));
		if (mask != 0 && mask == s_helpers_placed_mask && !HelperPlaced(tid))
			s_helpers_placed.insert(std::upper_bound(s_helpers_placed.begin(), s_helpers_placed.end(), tid), tid);
	}

	bool LendCallingThreadsMask(u32 tid)
	{
		std::unique_lock lock(s_mutex);
		if (!s_plan || tid == 0 || s_followers.count(tid))
			return false;
		const u64 mask = GetAffinity(CurrentThreadId());
		return mask != 0 && SetAffinity(tid, mask);
	}

	void ReturnHelper(u32 tid)
	{
		std::unique_lock lock(s_mutex);
		const u64 mask = HelperMaskLocked();
		if (tid != 0 && mask != 0)
			SetAffinity(tid, mask);
	}

	void FollowThread(Thread leader)
	{
		std::unique_lock lock(s_mutex);
		const u32 tid = CurrentThreadId();
		if (tid == 0)
			return;
		s_followers[tid] = leader;
		if (const auto it = std::lower_bound(s_helpers_placed.begin(), s_helpers_placed.end(), tid); it != s_helpers_placed.end() && *it == tid)
			s_helpers_placed.erase(it);
		if (const u64 mask = FollowerMaskLocked(leader))
			SetAffinity(tid, mask);
	}

	void UnfollowThread()
	{
		std::unique_lock lock(s_mutex);
		s_followers.erase(CurrentThreadId());
	}

	std::optional<u64> PlannedBound()
	{
		std::unique_lock lock(s_mutex);
		return s_plan ? s_planned_bound : std::nullopt;
	}

	std::string ActivePlanText()
	{
		std::unique_lock lock(s_view_mutex);
		return s_view_text;
	}

	void SetDecisionsText(const std::string& text)
	{
		std::unique_lock lock(s_mutex);
		s_decisions_text = text;
		PublishViewLocked();
	}
} // namespace Placement
