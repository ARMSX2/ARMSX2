// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "Placement/PlacementScore.h"

#include <algorithm>

namespace
{
	using namespace Placement;

	constexpr size_t Idx(Thread t) { return static_cast<size_t>(t); }

	using PerThread = std::array<double, kThreadCount>;

	struct Model
	{
		PerThread time{}; // seconds per frame, before any waiting on another thread
		PerThread busy{}; // processor time per frame of the work: `time` without the slowdown of sharing processors
		std::array<bool, kThreadCount> spinning{};
		std::vector<double> factor; // per class: how much slower a thread there runs for sharing it
		std::array<int, kThreadCount> single_class{}; // the class of a thread confined to one, else -1
	};

	double Budget(const Demand& d)
	{
		return d.budget_seconds > 0 ? d.budget_seconds : d.frame_seconds;
	}

	PerThread FoldWork(const Plan& plan, const Demand& d, const Plan& measured_on)
	{
		PerThread w{};
		w[Idx(Thread::EE)] = d[Thread::EE].work;
		(plan.iop_thread ? w[Idx(Thread::IOP)] : w[Idx(Thread::EE)]) += d[Thread::IOP].work;
		(plan.vu1_thread ? w[Idx(Thread::VU1)] : w[Idx(Thread::EE)]) += d[Thread::VU1].work;
		const double gs = d[Thread::GSFront].work + d[Thread::GSBack].work;
		if (plan.gs_split)
		{
			const double back_share = (measured_on.gs_split && gs > 0) ? d[Thread::GSBack].work / gs : 0.5;
			w[Idx(Thread::GSBack)] = gs * back_share;
			w[Idx(Thread::GSFront)] = gs - w[Idx(Thread::GSBack)];
		}
		else
		{
			w[Idx(Thread::GSFront)] = gs;
		}
		return w;
	}

	bool Spins(const Plan& plan, Thread t)
	{
		switch (t)
		{
			case Thread::EE:
				return plan.WaitOf(WaitGroup::EEOnGS) == Wait::Spin || plan.WaitOf(WaitGroup::FrameLimiter) == Wait::Spin;
			case Thread::GSFront:
				return plan.WaitOf(WaitGroup::GSForWork) == Wait::Spin;
			case Thread::GSBack:
				return plan.WaitOf(WaitGroup::GSBack) == Wait::Spin;
			case Thread::VU1:
				return plan.WaitOf(WaitGroup::VU1ForWork) == Wait::Spin;
			case Thread::IOP:
				return plan.WaitOf(WaitGroup::IOPForWork) == Wait::Spin;
		}
		return true;
	}

	Model Run(const Plan& plan, const std::vector<ProcessorClass>& classes, const Demand& d, const Plan& measured_on,
		const std::vector<double>& foreign)
	{
		const size_t n = classes.size();
		const PerThread work = FoldWork(plan, d, measured_on);
		const double budget = Budget(d);

		Model m;
		m.factor.assign(n, 1.0);
		std::vector<double> load(n, 0.0);
		std::array<std::vector<size_t>, kThreadCount> spans; // classes in the mask, fastest first
		std::array<int, kThreadCount> placed{};
		std::array<size_t, kThreadCount> order{};
		size_t present = 0;
		for (size_t i = 0; i < kThreadCount; i++)
		{
			m.single_class[i] = -1;
			placed[i] = -1;
			if (!plan.masks[i])
				continue;
			for (size_t c = 0; c < n; c++)
			{
				if (classes[c].mask & plan.masks[i])
					spans[i].push_back(c);
			}
			m.spinning[i] = Spins(plan, static_cast<Thread>(i));
			order[present++] = i;
		}
		// Confined threads first, then the floating ones, busiest first.
		std::stable_sort(order.begin(), order.begin() + present, [&](size_t a, size_t b) {
			const bool fa = spans[a].size() > 1, fb = spans[b].size() > 1;
			return fa != fb ? !fa : (fa && work[a] > work[b]);
		});

		auto weight = [&](size_t i, size_t c) {
			return m.spinning[i] ? 1.0 : std::min(1.0, work[i] / classes[c].speed / budget);
		};
		auto available = [&](size_t c) { return std::max(classes[c].count - foreign[c], 0.5); };

		for (size_t k = 0; k < present; k++)
		{
			const size_t i = order[k];
			const size_t fastest = spans[i].front();
			if (spans[i].size() == 1)
			{
				m.single_class[i] = static_cast<int>(fastest);
				placed[i] = static_cast<int>(fastest);
				load[fastest] += weight(i, fastest);
			}
			else if (load[fastest] + weight(i, fastest) <= available(fastest))
			{
				placed[i] = static_cast<int>(fastest);
				load[fastest] += weight(i, fastest);
			}
			else
			{
				const double w = weight(i, spans[i].back());
				for (size_t c : spans[i])
					load[c] += w;
			}
		}

		for (size_t c = 0; c < n; c++)
			m.factor[c] = std::max(1.0, load[c] / available(c));

		for (size_t k = 0; k < present; k++)
		{
			const size_t i = order[k];
			if (placed[i] >= 0)
			{
				m.busy[i] = work[i] / classes[placed[i]].speed;
				m.time[i] = m.busy[i] * m.factor[placed[i]];
			}
			else
			{
				double factor = 1.0;
				for (size_t c : spans[i])
					factor = std::max(factor, m.factor[c]);
				m.busy[i] = work[i] / classes[spans[i].back()].speed;
				m.time[i] = m.busy[i] * factor;
			}
		}
		return m;
	}

	/// Processors per class taken by other programs: ready time of our confined threads that the plan in effect
	/// does not explain by our own threads sharing the class.
	std::vector<double> ForeignLoad(const std::vector<ProcessorClass>& classes, const Demand& d, const Plan& measured_on,
		const Model& base)
	{
		const double frame = d.frame_seconds > 0 ? d.frame_seconds : Budget(d);
		std::vector<double> ready(classes.size(), 0.0);
		for (size_t i = 0; i < kThreadCount; i++)
		{
			const int c = base.single_class[i];
			if (!measured_on.masks[i] || c < 0)
				continue;
			ready[c] += d.threads[i].ready - frame * (1.0 - 1.0 / base.factor[c]);
		}
		std::vector<double> foreign(classes.size(), 0.0);
		for (size_t c = 0; c < classes.size(); c++)
			foreign[c] = std::clamp(ready[c] / frame, 0.0, static_cast<double>(classes[c].count));
		return foreign;
	}

	/// The part of a thread's time the EE waits through, from the share of the frame the EE waited on it under the
	/// plan in effect. A thread that did not exist then ran on the EE thread, so all of it.
	double SerialPart(Thread t, double share, const Demand& d, const Plan& measured_on, const Model& base)
	{
		const double then = base.time[Idx(t)] + (t == Thread::GSFront ? base.time[Idx(Thread::GSBack)] : 0.0);
		if (!measured_on.Has(t) || then <= 0)
			return 1.0;
		const double frame = d.frame_seconds > 0 ? d.frame_seconds : Budget(d);
		return std::clamp(share * frame / then, 0.0, 1.0);
	}
} // namespace

std::array<double, Placement::kThreadCount> Placement::PlanWork(const Plan& plan, const Demand& demand, const Plan& measured_on)
{
	return FoldWork(plan, demand, measured_on);
}

Placement::Score Placement::ScorePlan(const Plan& plan, const std::vector<ProcessorClass>& classes, const Demand& demand,
	const Plan& measured_on)
{
	const std::vector<double> none(classes.size(), 0.0);
	const Model base = Run(measured_on, classes, demand, measured_on, none);
	const std::vector<double> foreign = ForeignLoad(classes, demand, measured_on, base);
	const Model m = Run(plan, classes, demand, measured_on, foreign);

	double ee = m.time[Idx(Thread::EE)];
	const struct
	{
		Thread thread;
		double share;
	} waited[] = {
		{Thread::GSFront, demand.ee_wait_share_gs},
		{Thread::VU1, demand.ee_wait_share_vu1},
		{Thread::IOP, demand.ee_wait_share_iop},
	};
	for (const auto& w : waited)
	{
		if (!plan.Has(w.thread))
			continue;
		// A wait on the GS (a readback, a drain) lasts until both halves of a split GS are done.
		const double waited_time = m.time[Idx(w.thread)] + (w.thread == Thread::GSFront ? m.time[Idx(Thread::GSBack)] : 0.0);
		ee += SerialPart(w.thread, w.share, demand, measured_on, base) * waited_time;
	}

	Score score;
	score.frame_seconds = ee;
	for (size_t i = 0; i < kThreadCount; i++)
		score.frame_seconds = std::max(score.frame_seconds, m.time[i]);

	const double frame = std::max(score.frame_seconds, Budget(demand));
	for (size_t i = 0; i < kThreadCount; i++)
	{
		if (!plan.masks[i])
			continue;
		// Sharing a processor stretches a thread's frame, not its processor time: `busy`, not `time`.
		if (!measured_on.masks[i])
		{
			score.cpu_seconds += m.spinning[i] ? frame : m.busy[i];
			continue;
		}
		double cpu = m.busy[i];
		const std::array<double, kWaitGroupCount + 1>& spin = demand.threads[i].spin;
		for (size_t g = 0; g < spin.size(); g++)
		{
			if (g == kWaitGroupCount || plan.waits[g] == Wait::Spin)
				cpu += spin[g];
		}
		score.cpu_seconds += cpu;
	}
	return score;
}
