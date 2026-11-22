// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "Placement/Placement.h"
#include "Placement/PlacementScore.h"

#include <array>

#include <algorithm>
#include <bit>

namespace
{
	using namespace Placement;

	constexpr size_t Idx(Thread t) { return static_cast<size_t>(t); }

	int Count(u64 mask) { return std::popcount(mask); }

	u64 AllowedMask(const std::vector<ProcessorClass>& classes)
	{
		u64 all = 0;
		for (const ProcessorClass& c : classes)
			all |= c.mask;
		return all;
	}

	/// The three masks a thread can be given. Fast: the fewest classes, fastest first, that hold two processors
	/// (all of them if the allowed set has fewer). Slow: the rest. All: the whole allowed set, the kernel's choice.
	struct Sets
	{
		u64 fast = 0;
		u64 slow = 0;
		u64 all = 0;
	};

	Sets MakeSets(const std::vector<ProcessorClass>& classes)
	{
		Sets sets;
		sets.all = AllowedMask(classes);
		for (const ProcessorClass& c : classes)
		{
			if (Count(sets.fast) >= 2)
				break;
			sets.fast |= c.mask;
		}
		sets.slow = sets.all & ~sets.fast;
		return sets;
	}

	bool IsUnionOfClasses(u64 mask, const std::vector<ProcessorClass>& classes)
	{
		u64 covered = 0;
		for (const ProcessorClass& c : classes)
		{
			if ((mask & c.mask) == c.mask)
				covered |= c.mask;
			else if (mask & c.mask)
				return false;
		}
		return covered == mask;
	}

	/// A mask a thread may be given: made of whole classes, and two processors or more unless the allowed set is one.
	bool IsUsableMask(u64 mask, const std::vector<ProcessorClass>& classes)
	{
		const u64 all = AllowedMask(classes);
		return mask != 0 && IsUnionOfClasses(mask, classes) && (Count(mask) >= 2 || Count(all) == 1);
	}

	/// A structural thread cannot be held when the only processor it could have is the EE thread's.
	Limits Effective(const Limits& limits, const std::vector<ProcessorClass>& classes)
	{
		Limits eff = limits;
		if (Count(AllowedMask(classes)) <= 1)
		{
			eff.iop_thread = eff.iop_thread == Choice::On ? Choice::Off : eff.iop_thread;
			eff.gs_split = eff.gs_split == Choice::On ? Choice::Off : eff.gs_split;
			eff.vu1_thread = eff.vu1_thread == Choice::On ? Choice::Off : eff.vu1_thread;
		}
		return eff;
	}

	bool Permits(Choice choice, bool on)
	{
		return choice == Choice::Free || (choice == Choice::On) == on;
	}

	/// Classes no hot thread may use. Failing that, the slower classes (all but the fastest) that hold fewer hot threads
	/// than processors, or all the slower classes when none does: the helpers share a slow class with the IOP thread
	/// rather than sit beside the frame's threads on the fast one. With one class, or if what is found is one processor
	/// of several, the whole allowed set.
	u64 HelperMask(const Plan& plan, const std::vector<ProcessorClass>& classes)
	{
		u64 used = 0;
		for (u64 mask : plan.masks)
			used |= mask;

		u64 helpers = 0;
		for (const ProcessorClass& c : classes)
		{
			if (!(c.mask & used))
				helpers |= c.mask;
		}
		if (helpers == 0)
		{
			u64 slower = 0;
			for (size_t k = 1; k < classes.size(); k++)
			{
				const ProcessorClass& c = classes[k];
				slower |= c.mask;
				u32 threads = 0;
				for (u64 mask : plan.masks)
					threads += (mask & c.mask) ? 1 : 0;
				if (threads < c.count)
					helpers |= c.mask;
			}
			if (helpers == 0)
				helpers = slower;
		}
		const u64 all = AllowedMask(classes);
		if (helpers == 0 || (Count(helpers) == 1 && Count(all) > 1))
			helpers = all;
		return helpers;
	}

	bool GroupPresent(const Plan& plan, WaitGroup g)
	{
		if (g == WaitGroup::GSBack)
			return plan.gs_split;
		if (g == WaitGroup::VU1ForWork)
			return plan.vu1_thread;
		if (g == WaitGroup::IOPForWork)
			return plan.iop_thread;
		return true;
	}

	struct Distance
	{
		int structural = 0;
		int masks = 0;
		int waits = 0;
		int floating = 0; // threads whose mask spans classes: where the kernel puts them is not known
	};

	Distance DistanceBetween(const Plan& a, const Plan& b, const std::vector<ProcessorClass>& classes)
	{
		Distance d;
		for (u64 mask : a.masks)
		{
			int spanned = 0;
			for (const ProcessorClass& c : classes)
				spanned += (mask & c.mask) != 0;
			d.floating += spanned > 1;
		}
		d.structural = (a.iop_thread != b.iop_thread) + (a.gs_split != b.gs_split) + (a.vu1_thread != b.vu1_thread);
		for (size_t i = 0; i < kThreadCount; i++)
			d.masks += a.masks[i] != b.masks[i];
		d.masks += a.helper_mask != b.helper_mask;
		for (size_t i = 0; i < kWaitGroupCount; i++)
			d.waits += a.waits[i] != b.waits[i];
		return d;
	}

	bool Closer(const Distance& a, const Distance& b)
	{
		// A mask change is free and a floating thread is where the kernel's choice was measured to go wrong (the
		// RG 55G1's GS thread spent 37 to 39% of its cycles on the A55s), so between plans the model cannot tell
		// apart, fewer floating threads wins before fewer mask changes.
		if (a.structural != b.structural)
			return a.structural < b.structural;
		if (a.floating != b.floating)
			return a.floating < b.floating;
		if (a.masks != b.masks)
			return a.masks < b.masks;
		return a.waits < b.waits;
	}

	/// The masks any thread but the EE may be given: the fast classes, the slow ones, the whole set; none empty or
	/// equal to another.
	std::vector<u64> Menu(const Sets& sets)
	{
		std::vector<u64> menu = {sets.fast};
		if (sets.slow)
			menu.push_back(sets.slow);
		if (sets.all != sets.fast)
			menu.push_back(sets.all);
		return menu;
	}

	/// Every plan worth scoring, each once, in a fixed order: structure, then masks, then waits. Invalid ones are
	/// dropped later.
	std::vector<Plan> Enumerate(const std::vector<ProcessorClass>& classes, bool with_sleep)
	{
		// The EE thread is never put on the slow classes alone. A set that is empty or equal to another is left out.
		const Sets sets = MakeSets(classes);
		std::vector<u64> ee_menu = {sets.fast};
		if (sets.all != sets.fast)
			ee_menu.push_back(sets.all);
		const std::vector<u64> menu = Menu(sets);

		std::vector<Plan> plans;
		for (int bits = 0; bits < 8; bits++)
		{
			const bool iop = bits & 1;
			const bool split = bits & 2;
			const bool vu1 = bits & 4;
			const std::vector<u64> none = {0};
			// Indexed by Thread.
			const std::array<const std::vector<u64>*, kThreadCount> options = {
				&ee_menu, &menu, split ? &menu : &none, vu1 ? &menu : &none, iop ? &menu : &none};
			size_t combinations = 1;
			for (const std::vector<u64>* o : options)
				combinations *= o->size();

			for (size_t n = 0; n < combinations; n++)
			{
				Plan plan;
				plan.iop_thread = iop;
				plan.gs_split = split;
				plan.vu1_thread = vu1;
				for (size_t t = 0, k = n; t < kThreadCount; k /= options[t]->size(), t++)
					plan.masks[t] = (*options[t])[k % options[t]->size()];
				plan.helper_mask = HelperMask(plan, classes);

				plans.push_back(plan);
				if (!with_sleep)
					continue;

				// One group sleeping at a time, then all of them. A group whose thread the plan lacks stays Spin.
				Plan all_sleep = plan;
				for (size_t g = 0; g < kWaitGroupCount; g++)
				{
					if (!GroupPresent(plan, static_cast<WaitGroup>(g)))
						continue;
					Plan one = plan;
					one.waits[g] = Wait::Sleep;
					plans.push_back(one);
					all_sleep.waits[g] = Wait::Sleep;
				}
				plans.push_back(all_sleep);
			}
		}

		return plans;
	}

	bool IsValidFor(const Plan& plan, const std::vector<ProcessorClass>& classes, const Limits& limits)
	{
		if (classes.empty())
			return false;
		const Limits eff = Effective(limits, classes);
		const u64 all = AllowedMask(classes);

		if (plan.Has(Thread::GSBack) != plan.gs_split || plan.Has(Thread::VU1) != plan.vu1_thread ||
			plan.Has(Thread::IOP) != plan.iop_thread)
			return false;
		if (!plan.Has(Thread::EE) || !plan.Has(Thread::GSFront))
			return false;
		if (!Permits(eff.iop_thread, plan.iop_thread) || !Permits(eff.gs_split, plan.gs_split) ||
			!Permits(eff.vu1_thread, plan.vu1_thread))
			return false;

		for (u64 mask : plan.masks)
		{
			if (mask != 0 && ((mask & ~all) || !IsUsableMask(mask, classes)))
				return false;
		}
		if ((plan.helper_mask & ~all) || !IsUsableMask(plan.helper_mask, classes))
			return false;

		// A thread of its own that can only run on the EE thread's one processor takes turns with the EE on it.
		// Confined to cpu4-7 on the SD865 today, the IOP thread lands on the EE's cpu7 and the game runs at 26
		// to 41% speed.
		const u64 ee = plan.Mask(Thread::EE);
		for (Thread t : {Thread::GSBack, Thread::VU1, Thread::IOP})
		{
			if (plan.Has(t) && plan.Mask(t) == ee && Count(ee) == 1)
				return false;
		}

		for (size_t g = 0; g < kWaitGroupCount; g++)
		{
			if (!GroupPresent(plan, static_cast<WaitGroup>(g)) && plan.waits[g] != Wait::Spin)
				return false;
		}
		return true;
	}

	/// Whether each thread is where one processor can carry it (RankPlans). Without demand, the four threads of a frame
	/// go on the fast classes only. With it, a thread's work under the plan, at the speed of the fastest class in its
	/// mask, must fit in the frame the game makes now: on the slower classes for any thread, and on the fastest class too
	/// for a thread that takes over the work of one the plan turns off (VU1's or the IOP's onto the EE, the GS back's
	/// onto the GS front), since one processor then runs both.
	bool Carries(const Plan& plan, const std::vector<ProcessorClass>& classes, const std::optional<Demand>& demand,
		const Plan& measured_on)
	{
		const u64 fast = MakeSets(classes).fast;
		const u64 fastest = classes.front().mask;
		std::array<double, kThreadCount> work{};
		std::array<double, kThreadCount> before{}; // under the plan the demand was measured on
		if (demand)
		{
			work = PlanWork(plan, *demand, measured_on);
			before = PlanWork(measured_on, *demand, measured_on);
			// How a split never measured would divide the GS work is a guess: each half is held to the whole of it.
			if (plan.gs_split && !measured_on.gs_split)
			{
				const double gs = (*demand)[Thread::GSFront].work + (*demand)[Thread::GSBack].work;
				work[static_cast<size_t>(Thread::GSFront)] = work[static_cast<size_t>(Thread::GSBack)] = gs;
			}
		}
		const double frame = demand ? (demand->frame_seconds > 0 ? demand->frame_seconds : demand->budget_seconds) : 0.0;
		for (Thread t : {Thread::EE, Thread::GSFront, Thread::GSBack, Thread::VU1, Thread::IOP})
		{
			const u64 mask = plan.Mask(t);
			if (!mask)
				continue;
			if (!demand)
			{
				if (t != Thread::IOP && (mask & ~fast))
					return false;
				continue;
			}
			const size_t i = static_cast<size_t>(t);
			const bool takes_over = measured_on.Has(t) && work[i] > before[i] * (1.0 + 1e-9) + 1e-12;
			if ((mask & fastest) && !takes_over)
				continue;
			double speed = 0;
			for (const ProcessorClass& c : classes)
				speed = (c.mask & mask) ? std::max(speed, c.speed) : speed;
			if (speed <= 0 || (frame > 0 && work[i] / speed > frame))
				return false;
		}
		return true;
	}

	/// A prime the plan has must be the one the rule gives, owned by a contender whose mask holds it.
	bool PrimeIsValid(const Plan& plan, const PrimeSplit& split)
	{
		if (plan.prime == 0)
			return true;
		return plan.prime == split.prime && PrimeApplies(plan, split) && IsPrimeContender(plan.prime_owner) &&
		       (plan.Mask(plan.prime_owner) & split.prime);
	}

	Plan StandingFor(const std::vector<ProcessorClass>& classes, const Limits& limits)
	{
		const Limits eff = Effective(limits, classes);
		const Sets sets = MakeSets(classes);
		const int allowed = Count(sets.all);

		Plan plan;
		plan.vu1_thread = eff.vu1_thread == Choice::On || (eff.vu1_thread == Choice::Free && allowed >= 2);
		plan.gs_split = eff.gs_split == Choice::On;
		const int hot = 2 + plan.vu1_thread + plan.gs_split;
		const bool slow_free = Count(sets.slow) >= 2;
		plan.iop_thread = eff.iop_thread == Choice::On || (eff.iop_thread == Choice::Free && hot > Count(sets.fast) && slow_free);

		plan.masks[Idx(Thread::EE)] = sets.fast;
		plan.masks[Idx(Thread::GSFront)] = sets.fast;
		plan.masks[Idx(Thread::GSBack)] = plan.gs_split ? sets.fast : 0;
		plan.masks[Idx(Thread::VU1)] = plan.vu1_thread ? sets.fast : 0;
		plan.masks[Idx(Thread::IOP)] = plan.iop_thread ? (slow_free ? sets.slow : sets.fast) : 0;
		plan.helper_mask = HelperMask(plan, classes);
		return plan;
	}
} // namespace

Placement::PrimeSplit Placement::PrimeOf(const HostView& host)
{
	PrimeSplit split;
	const std::vector<ProcessorClass> classes = DeriveClasses(host);
	if (classes.empty() || classes.front().count < 3)
		return split;
	const u64 fast = classes.front().mask;
	u32 top = 0;
	for (const Processor& p : host.processors)
		top = (p.id < 64 && (fast >> p.id & 1)) ? std::max(top, p.capacity) : top;
	u64 at_top = 0;
	u32 second = 0;
	for (const Processor& p : host.processors)
	{
		if (p.id >= 64 || !(fast >> p.id & 1))
			continue;
		if (p.capacity == top)
			at_top |= u64{1} << p.id;
		else
			second = std::max(second, p.capacity);
	}
	if (Count(at_top) != 1 || second == 0 || static_cast<double>(top) < static_cast<double>(second) * kPrimeCoreRatio)
		return split;
	split.prime = at_top;
	split.rest = fast & ~at_top;
	split.rest_speed = static_cast<double>(second) / static_cast<double>(top);
	return split;
}

bool Placement::IsPrimeContender(Thread t)
{
	return t == Thread::EE || t == Thread::GSFront || t == Thread::GSBack || t == Thread::VU1;
}

bool Placement::PrimeApplies(const Plan& plan, const PrimeSplit& split)
{
	if (split.prime == 0)
		return false;
	int on_fast = 0;
	for (u64 mask : plan.masks)
		on_fast += (mask & split.prime) != 0;
	return on_fast >= Count(split.prime | split.rest);
}

Placement::Plan Placement::FitPrime(Plan plan, const PrimeSplit& split, std::optional<Thread> owner)
{
	const auto eligible = [&](Thread t) { return IsPrimeContender(t) && (plan.Mask(t) & split.prime); };
	if (!PrimeApplies(plan, split))
	{
		plan.prime = 0;
		plan.prime_owner = Thread::EE;
		return plan;
	}
	std::optional<Thread> chosen;
	if (plan.prime == split.prime && eligible(plan.prime_owner))
		chosen = plan.prime_owner;
	else if (owner && eligible(*owner))
		chosen = owner;
	else
	{
		for (Thread t : {Thread::GSBack, Thread::EE, Thread::VU1, Thread::GSFront})
		{
			if (eligible(t))
			{
				chosen = t;
				break;
			}
		}
	}
	plan.prime = chosen ? split.prime : 0;
	plan.prime_owner = chosen.value_or(Thread::EE);
	return plan;
}

std::array<u64, Placement::kThreadCount> Placement::ProcessorMasks(const Plan& plan)
{
	std::array<u64, kThreadCount> masks = plan.masks;
	if (plan.prime == 0)
		return masks;
	for (size_t i = 0; i < kThreadCount; i++)
	{
		if (masks[i] == 0)
			continue;
		if (static_cast<Thread>(i) == plan.prime_owner)
			masks[i] = plan.prime;
		else if (masks[i] & ~plan.prime)
			masks[i] &= ~plan.prime;
	}
	return masks;
}

std::array<double, Placement::kThreadCount> Placement::PrimeWork(const Plan& plan, const Demand& demand, const PrimeSplit& split)
{
	std::array<double, kThreadCount> work{};
	for (size_t i = 0; i < kThreadCount; i++)
	{
		const Thread t = static_cast<Thread>(i);
		if (!IsPrimeContender(t) || !plan.Has(t) || !(plan.Mask(t) & split.prime))
			continue;
		// The demand is in seconds on the fastest class, which counts the prime and the rest alike; a thread kept on
		// the rest ran slower than the prime by rest_speed.
		const bool on_rest = plan.prime != 0 && t != plan.prime_owner;
		work[i] = demand[t].work * (on_rest ? split.rest_speed : 1.0);
	}
	return work;
}

std::vector<Placement::ProcessorClass> Placement::DeriveClasses(const HostView& host)
{
	std::vector<Processor> cpus;
	bool any_reading = false;
	for (const Processor& cpu : host.processors)
	{
		if (cpu.id < 64)
		{
			cpus.push_back(cpu);
			any_reading |= cpu.capacity != 0;
		}
	}
	std::vector<ProcessorClass> classes;
	if (cpus.empty())
		return classes;

	if (!any_reading)
	{
		ProcessorClass one;
		for (const Processor& cpu : cpus)
			one.mask |= u64{1} << cpu.id;
		one.count = static_cast<u32>(Count(one.mask));
		one.speed = 1.0;
		classes.push_back(one);
		return classes;
	}

	std::erase_if(cpus, [](const Processor& cpu) { return cpu.capacity == 0; });
	std::stable_sort(cpus.begin(), cpus.end(), [](const Processor& a, const Processor& b) {
		return a.capacity != b.capacity ? a.capacity > b.capacity : a.id < b.id;
	});

	const double top = cpus.front().capacity;
	for (size_t i = 0; i < cpus.size();)
	{
		const double head = cpus[i].capacity;
		ProcessorClass c;
		c.speed = head / top;
		for (; i < cpus.size() && cpus[i].capacity >= head * kClassRatio; i++)
			c.mask |= u64{1} << cpus[i].id;
		c.count = static_cast<u32>(Count(c.mask));
		classes.push_back(c);
	}
	return classes;
}

Placement::Plan Placement::StandingLayout(const HostView& host, const Limits& limits)
{
	return FitPrime(StandingFor(DeriveClasses(host), limits), PrimeOf(host));
}

bool Placement::IsValid(const Plan& plan, const HostView& host, const Limits& limits)
{
	return IsValidFor(plan, DeriveClasses(host), limits) && PrimeIsValid(plan, PrimeOf(host));
}

std::vector<Placement::Candidate> Placement::RankPlans(const HostView& host, const std::optional<Demand>& demand,
	const Limits& limits, const std::optional<Plan>& current)
{
	const std::vector<ProcessorClass> classes = DeriveClasses(host);
	std::vector<Candidate> out;
	if (classes.empty())
		return out;

	const PrimeSplit split = PrimeOf(host);
	const std::optional<Thread> owner = (current && current->prime) ? std::optional<Thread>(current->prime_owner) : std::nullopt;
	const Plan standing = FitPrime(StandingFor(classes, limits), split, owner);
	const Plan measured_on = current.value_or(standing);
	// Without demand there is nothing to measure a change against, so the reference is the standing layout.
	const Plan& reference = demand ? measured_on : standing;
	const bool with_sleep = demand && demand->regime == Regime::FullSpeedWithHeadroom;

	struct Entry
	{
		Candidate candidate;
		Distance distance;
	};
	std::vector<Entry> entries;
	for (const Plan& plan : Enumerate(classes, with_sleep))
	{
		if (!IsValidFor(plan, classes, limits) || !Carries(plan, classes, demand, measured_on))
			continue;
		Entry e;
		e.candidate.plan = FitPrime(plan, split, owner);
		if (demand)
			e.candidate.score = ScorePlan(e.candidate.plan, classes, *demand, measured_on);
		e.distance = DistanceBetween(e.candidate.plan, reference, classes);
		entries.push_back(e);
	}

	const double budget = demand ? demand->budget_seconds : 0;
	std::stable_sort(entries.begin(), entries.end(), [&](const Entry& a, const Entry& b) {
		if (a.candidate.score && b.candidate.score)
		{
			const Score& sa = *a.candidate.score;
			const Score& sb = *b.candidate.score;
			if (with_sleep)
			{
				const bool ta = sa.frame_seconds <= budget;
				const bool tb = sb.frame_seconds <= budget;
				if (ta != tb)
					return ta;
				// Two plans that both make the frame differ only in what they cost, and processor time is saved only
				// through masks and waits: a plan that keeps the IOP thread, GS split and VU1 thread as they are comes
				// before one that changes them. A structural change at full speed is made only to make the frame.
				if (ta && a.distance.structural != b.distance.structural)
					return a.distance.structural < b.distance.structural;
				if (ta && sa.cpu_seconds != sb.cpu_seconds)
					return sa.cpu_seconds < sb.cpu_seconds;
				if (ta)
					return Closer(a.distance, b.distance);
			}
			if (sa.frame_seconds != sb.frame_seconds)
				return sa.frame_seconds < sb.frame_seconds;
		}
		return Closer(a.distance, b.distance);
	});

	out.reserve(entries.size());
	for (Entry& e : entries)
		out.push_back(std::move(e.candidate));
	return out;
}

std::vector<Placement::Candidate> Placement::RankSwitches(const HostView& host, const Demand& demand, const Limits& limits,
	const Plan& current)
{
	const std::vector<ProcessorClass> classes = DeriveClasses(host);
	std::vector<Candidate> out;
	if (classes.empty())
		return out;
	const PrimeSplit split = PrimeOf(host);
	const std::optional<Thread> owner = current.prime ? std::optional<Thread>(current.prime_owner) : std::nullopt;
	const std::vector<u64> menu = Menu(MakeSets(classes));

	struct Entry
	{
		Candidate candidate;
		Distance distance;
	};
	std::vector<Entry> entries;
	const struct
	{
		Thread thread;
		WaitGroup group;
		bool Plan::*on;
	} switches[] = {
		{Thread::IOP, WaitGroup::IOPForWork, &Plan::iop_thread},
		{Thread::GSBack, WaitGroup::GSBack, &Plan::gs_split},
		{Thread::VU1, WaitGroup::VU1ForWork, &Plan::vu1_thread},
	};
	for (const auto& sw : switches)
	{
		Plan base = current;
		base.prime = 0;
		base.prime_owner = Thread::EE;
		base.*sw.on = !(current.*sw.on);
		base.waits[static_cast<size_t>(sw.group)] = Wait::Spin;
		const std::vector<u64> masks = (base.*sw.on) ? menu : std::vector<u64>{0};
		for (u64 mask : masks)
		{
			Plan plan = base;
			plan.masks[Idx(sw.thread)] = mask;
			plan.helper_mask = HelperMask(plan, classes);
			if (!IsValidFor(plan, classes, limits) || !Carries(plan, classes, demand, current))
				continue;
			Entry e;
			e.candidate.plan = FitPrime(plan, split, owner);
			e.candidate.score = ScorePlan(e.candidate.plan, classes, demand, current);
			e.distance = DistanceBetween(e.candidate.plan, current, classes);
			entries.push_back(e);
		}
	}
	std::stable_sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
		if (a.candidate.score->frame_seconds != b.candidate.score->frame_seconds)
			return a.candidate.score->frame_seconds < b.candidate.score->frame_seconds;
		return Closer(a.distance, b.distance);
	});
	out.reserve(entries.size());
	for (Entry& e : entries)
		out.push_back(std::move(e.candidate));
	return out;
}
