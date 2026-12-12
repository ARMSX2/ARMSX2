// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "Placement/PlacementDemand.h"
#include "Placement/PlacementApplier.h"

#include <algorithm>

namespace Placement
{
	namespace
	{
		constexpr size_t Idx(Thread t) { return static_cast<size_t>(t); }

		double Average(const std::optional<double>& old, double value, double weight)
		{
			return old ? *old + (value - *old) * weight : value;
		}

		double Median(std::vector<double> v)
		{
			std::sort(v.begin(), v.end());
			const size_t n = v.size();
			return (n % 2) ? v[n / 2] : 0.5 * (v[n / 2 - 1] + v[n / 2]);
		}
	} // namespace

	void DemandModel::Reset(const std::vector<ProcessorClass>& classes, bool keep_costs)
	{
		m_classes = classes;
		const std::optional<double> iop = keep_costs ? m_learned.iop_cost_per_cycle : std::nullopt;
		const std::optional<double> vu1 = keep_costs ? m_learned.vu1_cost_per_cycle : std::nullopt;
		m_learned = {};
		m_learned.iop_cost_per_cycle = iop;
		m_learned.vu1_cost_per_cycle = vu1;
		for (const ProcessorClass& c : m_classes)
		{
			m_learned.class_speed.push_back(c.speed);
			m_learned.class_speed_measured.push_back(false);
		}
		for (auto& per_class : m_throughput)
			per_class.assign(m_classes.size(), std::nullopt);
	}

	std::vector<ProcessorClass> DemandModel::CorrectedClasses() const
	{
		std::vector<ProcessorClass> out = m_classes;
		for (size_t c = 0; c < out.size() && c < m_learned.class_speed.size(); c++)
			out[c].speed = m_learned.class_speed[c];
		return out;
	}

	std::vector<double> DemandModel::SharesOf(const ThreadWindow& t, u64 mask) const
	{
		std::vector<double> shares(m_classes.size(), 0.0);
		double total = 0;
		for (size_t c = 0; c < m_classes.size(); c++)
		{
			for (size_t cpu = 0; cpu < kMaxProcessors; cpu++)
			{
				if (m_classes[c].mask & (u64{1} << cpu))
					shares[c] += t.cpu_samples[cpu];
			}
			total += shares[c];
		}
		if (total > 0)
		{
			for (double& s : shares)
				s /= total;
			return shares;
		}
		// No sample landed in the allowed set: take the fastest class the thread may use.
		for (size_t c = 0; c < m_classes.size(); c++)
		{
			if (m_classes[c].mask & mask)
			{
				shares[c] = 1.0;
				return shares;
			}
		}
		if (!shares.empty())
			shares[0] = 1.0;
		return shares;
	}

	void DemandModel::LearnThroughput(size_t thread, const std::vector<double>& shares, double work_s, u64 cycles)
	{
		if (work_s <= 0 || cycles == 0 || m_classes.size() < 2)
			return;
		const auto top = std::max_element(shares.begin(), shares.end());
		if (top == shares.end() || *top < kOneClassShare)
			return;
		const size_t c = static_cast<size_t>(top - shares.begin());
		m_throughput[thread][c] = Average(m_throughput[thread][c], static_cast<double>(cycles) / work_s, kAverageWeight);

		// Each slower class's speed is the median, over the threads measured on it and on the fastest class, of the
		// ratio of their throughputs there.
		for (size_t k = 1; k < m_classes.size(); k++)
		{
			std::vector<double> ratios;
			for (size_t t = 0; t < kThreadCount; t++)
			{
				if (m_throughput[t][0] && m_throughput[t][k] && *m_throughput[t][0] > 0)
					ratios.push_back(*m_throughput[t][k] / *m_throughput[t][0]);
			}
			if (ratios.empty())
				continue;
			const double ceiling = kMaxSpeedOfNextClass * m_learned.class_speed[k - 1];
			m_learned.class_speed[k] = std::clamp(Median(ratios), 0.01, ceiling);
			m_learned.class_speed_measured[k] = true;
		}
	}

	std::optional<Demand> DemandModel::Observe(const DemandWindow& w, const Plan& in_effect)
	{
		if (m_classes.empty() || w.frames <= 0 || w.seconds <= 0 || !w.threads[Idx(Thread::EE)].present ||
			!w.threads[Idx(Thread::EE)].cpu_ms)
			return std::nullopt;

		const std::array<u64, kThreadCount> masks = ThreadMasks(in_effect);
		std::array<double, kThreadCount> fast{}; // seconds of fastest-class work over the window
		std::array<double, kThreadCount> raw{}; // seconds of work where it ran
		std::array<std::vector<double>, kThreadCount> shares;
		for (size_t i = 0; i < kThreadCount; i++)
		{
			const ThreadWindow& t = w.threads[i];
			if (!t.present || !t.cpu_ms)
				continue;
			raw[i] = std::max(*t.cpu_ms - t.spin_ms, 0.0) / 1000.0;
			shares[i] = SharesOf(t, masks[i]);
			double speed = 0;
			for (size_t c = 0; c < m_classes.size(); c++)
				speed += shares[i][c] * m_learned.class_speed[c];
			fast[i] = raw[i] * speed;
		}

		const auto learn = [&](size_t i, u64 cycles) {
			if (w.threads[i].confined)
				LearnThroughput(i, shares[i], raw[i], cycles);
		};
		learn(Idx(Thread::EE), w.ee_cycles);

		Demand d;
		// The IOP and VU1: their own thread's work, and what one second of it per cycle costs; or, on the EE thread, the
		// learned cost times their cycles, taken out of the EE's work.
		const auto fold = [&](Thread t, bool own_thread, u64 cycles, std::optional<double>& cost) {
			const size_t i = Idx(t);
			if (own_thread)
			{
				d[t].work = fast[i];
				d[t].known = true;
				if (fast[i] > 0 && cycles > 0)
					cost = Average(cost, fast[i] / static_cast<double>(cycles), kAverageWeight);
				learn(i, cycles);
				return;
			}
			// The thread may exist without running (MTVU off) or in turns with the EE (Lockstep): what it did is the EE's.
			fast[Idx(Thread::EE)] += fast[i];
			if (!cost)
			{
				d[t].work = 0;
				d[t].known = false;
				return;
			}
			const double estimate = std::min(*cost * static_cast<double>(cycles), fast[Idx(Thread::EE)]);
			d[t].work = estimate;
			d[t].known = true;
			fast[Idx(Thread::EE)] -= estimate;
		};
		fold(Thread::IOP, in_effect.iop_thread, w.iop_cycles, m_learned.iop_cost_per_cycle);
		fold(Thread::VU1, in_effect.vu1_thread, w.vu1_cycles, m_learned.vu1_cost_per_cycle);

		d[Thread::EE].work = fast[Idx(Thread::EE)];
		d[Thread::GSFront].work = fast[Idx(Thread::GSFront)];
		d[Thread::GSBack].work = in_effect.gs_split ? fast[Idx(Thread::GSBack)] : 0.0;
		if (!in_effect.gs_split)
			d[Thread::GSFront].work += fast[Idx(Thread::GSBack)];

		for (size_t i = 0; i < kThreadCount; i++)
		{
			d.threads[i].work /= w.frames;
			const ThreadWindow& t = w.threads[i];
			d.threads[i].ready = (t.present && t.runq_ms) ? *t.runq_ms / 1000.0 / w.frames : 0.0;
			if (t.present && masks[i])
			{
				for (size_t g = 0; g < t.spin_by_group_ms.size(); g++)
					d.threads[i].spin[g] = t.spin_by_group_ms[g] / 1000.0 / w.frames;
			}
		}

		d.ee_wait_share_gs = w.ee_wait_gs.value_or(0.0);
		d.ee_wait_share_vu1 = w.ee_wait_vu1.value_or(0.0);
		d.ee_wait_share_iop = w.ee_wait_iop.value_or(0.0);
		d.ee_waits_measured = w.ee_wait_gs && w.ee_wait_vu1 && w.ee_wait_iop;
		d.frame_seconds = w.seconds / w.frames;
		d.budget_seconds = w.budget_seconds;
		return d;
	}
} // namespace Placement
