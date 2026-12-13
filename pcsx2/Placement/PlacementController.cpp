// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "Placement/PlacementController.h"
#include "Placement/PlacementApplier.h"
#include "Placement/PlacementScore.h"

#include "fmt/format.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <type_traits>

namespace Placement
{
	namespace
	{
		double Median(std::vector<double> v)
		{
			if (v.empty())
				return 0;
			std::sort(v.begin(), v.end());
			const size_t n = v.size();
			return (n % 2) ? v[n / 2] : 0.5 * (v[n / 2 - 1] + v[n / 2]);
		}

		template <typename T>
		void PushBounded(std::vector<T>& v, const std::type_identity_t<T>& x, size_t n)
		{
			v.push_back(x);
			if (v.size() > n)
				v.erase(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(v.size() - n));
		}

		/// Processor time per frame over a stretch of windows: their total time over their total frames. A window with no
		/// frame count weighs as one.
		double TotalPerFrame(const std::vector<double>& per_frame, const std::vector<double>& frames)
		{
			double time = 0, count = 0;
			for (size_t i = 0; i < per_frame.size(); i++)
			{
				const double f = (i < frames.size() && frames[i] > 0) ? frames[i] : 1.0;
				time += per_frame[i] * f;
				count += f;
			}
			return count > 0 ? time / count : 0.0;
		}

		bool HasSleep(const Plan& plan)
		{
			return std::any_of(plan.waits.begin(), plan.waits.end(), [](Wait w) { return w == Wait::Sleep; });
		}

		Plan AllSpin(Plan plan)
		{
			plan.waits.fill(Wait::Spin);
			return plan;
		}

		bool SameStructure(const Plan& a, const Plan& b)
		{
			return a.iop_thread == b.iop_thread && a.gs_split == b.gs_split && a.vu1_thread == b.vu1_thread;
		}

		std::string PlanText(const Plan& plan)
		{
			std::string waits;
			for (Wait w : plan.waits)
				waits += (w == Wait::Spin) ? 's' : 'S';
			// The plan alone: the cpuset it was made for is the applier's to say.
			std::string text = DescribePlan(plan, std::nullopt);
			if (const size_t cut = text.find("; cpuset "); cut != std::string::npos)
				text.resize(cut);
			return text + "; waits " + waits;
		}

		/// What `tried` changes from `before`, in words: "the IOP thread on", "the frame limiter's wait asleep".
		std::string ChangeText(const Plan& before, const Plan& tried)
		{
			static constexpr std::array<const char*, kWaitGroupCount> groups = {"the EE's wait on the GS", "the GS thread's wait for work",
				"the VU1 thread's wait for work", "the GS back thread's waits", "the frame limiter's wait", "the IOP thread's watch for work"};
			std::string text;
			const auto add = [&](std::string part) { text += (text.empty() ? "" : ", ") + part; };
			if (before.iop_thread != tried.iop_thread)
				add(tried.iop_thread ? "the IOP thread on" : "the IOP thread off");
			if (before.gs_split != tried.gs_split)
				add(tried.gs_split ? "the GS split on" : "the GS split off");
			if (before.vu1_thread != tried.vu1_thread)
				add(tried.vu1_thread ? "the VU1 thread on" : "the VU1 thread off");
			for (size_t g = 0; g < kWaitGroupCount; g++)
			{
				if (before.waits[g] != tried.waits[g])
					add(fmt::format("{} {}", groups[g], tried.waits[g] == Wait::Sleep ? "asleep" : "spinning"));
			}
			return text.empty() ? std::string("the same plan") : text;
		}

		/// The switch from `from` to `to`, one thread apart; empty otherwise.
		std::optional<UndecidedSwitch> SwitchBetween(const Plan& from, const Plan& to)
		{
			if (PlacementController::StructuralDistance(from, to) != 1)
				return std::nullopt;
			UndecidedSwitch u;
			u.from_iop = from.iop_thread;
			u.from_split = from.gs_split;
			u.from_vu1 = from.vu1_thread;
			u.thread = from.iop_thread != to.iop_thread ? Thread::IOP : from.gs_split != to.gs_split ? Thread::GSBack : Thread::VU1;
			return u;
		}

		bool SameSwitch(const UndecidedSwitch& a, const UndecidedSwitch& b)
		{
			return a.thread == b.thread && a.from_iop == b.from_iop && a.from_split == b.from_split && a.from_vu1 == b.from_vu1;
		}

		const char* LookText(bool win, bool no_gain)
		{
			return win ? "a gain" : no_gain ? "no gain" : "a gain under the bar";
		}

		const char* DisturbanceName(Disturbance d)
		{
			switch (d)
			{
				case Disturbance::SceneBreak:
					return "scene break";
				case Disturbance::SettingsChange:
					return "settings change";
				case Disturbance::LayoutChange:
					return "processor layout change";
			}
			return "?";
		}

		/// Whether the frame waits on `t`, by the EE's waits: on the EE when it waits on no thread by `margin` of the window,
		/// on VU1 or the GS when the EE waits on it the most and by `margin`.
		bool FrameWaitsOn(Thread t, const Demand& d, double margin)
		{
			const double gs = d.ee_wait_share_gs, vu1 = d.ee_wait_share_vu1, iop = d.ee_wait_share_iop;
			switch (t)
			{
				case Thread::EE:
					return gs < margin && vu1 < margin && iop < margin;
				case Thread::VU1:
					return vu1 >= margin && vu1 >= gs && vu1 >= iop;
				case Thread::GSFront:
				case Thread::GSBack:
					return gs >= margin && gs >= vu1 && gs >= iop;
				case Thread::IOP:
					return false;
			}
			return false;
		}
	} // namespace

	WindowSpeed ReadWindowSpeed(double console_speed_pct, double target_speed, double frame_rate)
	{
		WindowSpeed s;
		s.paced = target_speed >= kPacedTargetLow && target_speed <= kPacedTargetHigh;
		s.readable = s.paced || target_speed == 0 || target_speed > kPacedTargetHigh;
		// On a paced limiter real time is its target (sync to host may have moved it off 1); otherwise the console's rate.
		const double real_time = s.paced ? target_speed : 1.0;
		s.speed_pct = console_speed_pct / real_time;
		s.fps = console_speed_pct / 100.0 * frame_rate;
		s.budget_seconds = frame_rate > 0 ? 1.0 / (frame_rate * real_time) : 0.0;
		return s;
	}

	std::array<FrameShare, kThreadCount> FrameShares(const Plan& plan, const std::vector<ProcessorClass>& classes, const Demand& demand)
	{
		std::array<FrameShare, kThreadCount> share{};
		const double frame = demand.frame_seconds > 0 ? demand.frame_seconds : demand.budget_seconds;
		if (frame <= 0)
			return share;
		const std::array<double, kThreadCount> work = PlanWork(plan, demand, plan);
		for (size_t i = 0; i < kThreadCount; i++)
		{
			const u64 mask = plan.masks[i];
			if (!mask)
				continue;
			double speed = 0;
			for (const ProcessorClass& c : classes)
				speed = (c.mask & mask) ? std::max(speed, c.speed) : speed;
			if (speed > 0)
				share[i] = {work[i] / speed / frame, demand.threads[i].ready / frame};
		}
		return share;
	}

	double TurnSeconds(const ControllerPolicy& p)
	{
		constexpr double window = 0.5; // the caller's window
		const double look = p.below_windows * window + 2.0 * p.baseline_windows * window + p.settle_heavy_seconds +
		                    2.0 * p.measure_windows * window + p.settle_heavy_seconds;
		return look * 2.0 * 3.0 + p.settle_heavy_seconds;
	}

	const char* TrialKindName(TrialKind kind)
	{
		switch (kind)
		{
			case TrialKind::Structural:
				return "structural";
			case TrialKind::Free:
				return "free";
		}
		return "?";
	}

	const char* PlacementController::StateName(State state)
	{
		switch (state)
		{
			case State::Settling:
				return "settling";
			case State::Watching:
				return "watching";
			case State::Trial:
				return "trial";
			case State::Held:
				return "held";
		}
		return "?";
	}

	PlacementController::PlacementController(const ControllerPolicy& policy)
		: m_policy(policy)
	{
	}

	int PlacementController::StructuralDistance(const Plan& a, const Plan& b)
	{
		return (a.iop_thread != b.iop_thread) + (a.gs_split != b.gs_split) + (a.vu1_thread != b.vu1_thread);
	}

	int PlacementController::FreeDistance(const Plan& a, const Plan& b)
	{
		int d = 0;
		for (size_t i = 0; i < kThreadCount; i++)
			d += a.masks[i] != b.masks[i];
		for (size_t g = 0; g < kWaitGroupCount; g++)
			d += a.waits[g] != b.waits[g];
		return d;
	}

	bool PlacementController::SamePlan(const Plan& a, const Plan& b)
	{
		Plan x = a, y = b;
		x.prime = y.prime = 0;
		x.prime_owner = y.prime_owner = Thread::EE;
		return x == y;
	}

	bool PlacementController::IsRejected(const Plan& plan, const Plan& current, const std::vector<Plan>& rejected)
	{
		for (const Plan& r : rejected)
		{
			if (SamePlan(r, plan))
				return true;
			if (!SameStructure(r, current) && SameStructure(r, plan))
				return true;
		}
		return false;
	}

	PlacementController::Summary PlacementController::Summarize(const std::vector<double>& values)
	{
		Summary s;
		s.median = Median(values);
		if (values.size() < 2 || s.median <= 0)
			return s;
		// 1.4826 times the median absolute deviation is a standard deviation for a normal spread and ignores a hitch.
		std::vector<double> dev;
		for (double v : values)
			dev.push_back(std::fabs(v - s.median));
		s.spread = 1.4826 * Median(dev) / s.median;
		return s;
	}

	void PlacementController::Begin(const Plan& in_effect, std::vector<Plan> rejected, SleepCounts sleeps, std::vector<UndecidedSwitch> undecided,
		std::optional<double> iop_work)
	{
		m_iop_work = iop_work;
		m_undecided = std::move(undecided);
		m_undecided_counted.clear();
		m_undecided_writes.clear();
		m_current = in_effect;
		m_rejected = std::move(rejected);
		m_session_rejected.clear();
		m_cancels.clear();
		m_cancel_count = 0;
		m_backoff_until = 0;
		m_turn_left = TurnSeconds(m_policy);
		m_slow_now = m_saturated_now = m_untried = false;
		m_counts = std::move(sleeps);
		m_counts_unsaved = 0;
		m_missed.fill(false);
		m_usual_longest.clear();
		m_usual_overslept.clear();
		m_usual_measured = 0;
		m_asleep_late.clear();
		m_asleep_guest.clear();
		m_spin_look.reset();
		m_trial.reset();
		m_second_look.reset();
		m_bracket.reset();
		m_quiet_wait = false;
		m_iop_rule = false;
		m_yield.reset();
		m_clock = 0;
		m_paced.reset();
		m_stall_last = false;
		m_last_reason.clear();
		m_opportunity = true;
		m_fresh_left = 0;
		m_disturbed = false;
		m_prime_full = 0;
		ResetPrimeArbiter();
		EnterSettle(m_policy.settle_heavy_seconds);
	}

	void PlacementController::ResetPrimeArbiter()
	{
		m_prime_challenger.reset();
		m_prime_streak = 0;
	}

	void PlacementController::ClearHistory()
	{
		m_hist_fps.clear();
		m_hist_speed.clear();
		m_hist_cpu.clear();
		m_hist_cpu_frames.clear();
		m_hist_longest.clear();
		m_hist_lowered.clear();
		m_hist_guest.clear();
		m_slow_streak = 0;
		m_span.clear();
		m_headroom_streak = 0;
		m_streak_plan.reset();
		m_streak = 0;
		m_long_baseline = false;
	}

	size_t PlacementController::BaselineLength() const
	{
		return m_policy.baseline_windows * (m_long_baseline ? 2 : 1);
	}

	bool PlacementController::BaselineTooNoisy(const Plan& plan, ControllerAction* out)
	{
		const double floor = m_policy.structural_bar;
		const Summary b = Summarize(m_hist_fps);
		const double bar = std::max(floor, m_policy.spread_factor * b.spread);
		if (bar <= m_policy.bar_cap_factor * floor)
			return false;
		if (!m_long_baseline)
		{
			m_long_baseline = true;
			return true;
		}
		out->reason = fmt::format("not tried: the frame rate spreads {:.1f}% over {} windows, a bar of {:.1f}% against {:.1f}%: structural change {}",
			b.spread * 100.0, m_hist_fps.size(), bar * 100.0, floor * 100.0, PlanText(plan));
		m_last_reason = out->reason;
		m_long_baseline = false;
		m_quiet_wait = true;
		m_slow_streak = 0;
		m_span.clear();
		m_streak_plan.reset();
		m_streak = 0;
		return true;
	}

	void PlacementController::EnterSettle(double seconds)
	{
		m_state = State::Settling;
		m_settle_left = seconds;
		ClearHistory();
	}

	void PlacementController::NotePlanInEffect(const Plan& plan)
	{
		if (m_trial)
			return;
		if (StructuralDistance(plan, m_current) != 0)
			ResetPrimeArbiter();
		m_current = plan;
	}

	std::optional<ControllerAction> PlacementController::OnDisturbance(Disturbance kind)
	{
		std::optional<ControllerAction> out;
		if (m_trial && kind == Disturbance::LayoutChange)
			out = DropTrial(fmt::format("trial cancelled by a {}; nothing is stored", DisturbanceName(kind)));
		else if (m_trial)
			out = UndoTrial(Forget::Cancelled, fmt::format("trial cancelled by a {}", DisturbanceName(kind)));
		else if (m_spin_look && kind == Disturbance::LayoutChange)
			m_spin_look.reset(); // the plan it would put back is the old layout's
		else if (m_spin_look)
			out = EndSpinLook(std::nullopt, fmt::format("a {}", DisturbanceName(kind)));
		DropBracket(); // the baseline after the look would be another scene's
		m_second_look.reset(); // what it measured was another scene
		m_yield.reset();
		if (kind == Disturbance::SceneBreak || kind == Disturbance::LayoutChange)
		{
			m_opportunity = true;
			m_fresh_left = 0;
			m_quiet_wait = false;
		}
		ResetPrimeArbiter();
		// The windows in a row at full speed end here: an owner the prime stayed with in the scene before is not kept in
		// this one for it. The window of a state load never reaches the count, so it would not restart it otherwise.
		m_prime_full = 0;
		m_disturbed = true;
		EnterSettle(m_policy.settle_heavy_seconds);
		if (kind == Disturbance::LayoutChange)
			m_undecided_writes.clear(); // nothing of the old layout's is stored
		else if (!m_undecided_writes.empty())
		{
			if (!out)
				out = ControllerAction{};
			out->undecided = std::move(m_undecided_writes);
			m_undecided_writes.clear();
		}
		return out;
	}

	ControllerAction PlacementController::StartTrial(TrialKind kind, const Plan& plan, std::string why)
	{
		Trial t;
		t.kind = kind;
		t.plan = plan;
		t.before = m_current;
		t.settle_left = (kind == TrialKind::Structural) ? m_policy.settle_heavy_seconds : m_policy.settle_seconds;
		t.base_fps = m_hist_fps;
		t.base_cpu = m_hist_cpu;
		t.base_cpu_frames = m_hist_cpu_frames;
		t.base_longest = m_hist_longest;
		t.base_speed = m_hist_speed;
		t.base_guest = m_hist_guest;
		t.base_lowered = std::any_of(m_hist_lowered.begin(), m_hist_lowered.end(), [](double x) { return x != 0; });
		t.to_full_speed = kind == TrialKind::Structural && Median(m_hist_speed) >= m_policy.below_speed_pct;
		t.measure = m_policy.measure_windows * (m_long_baseline ? 2 : 1);
		m_long_baseline = false;
		m_quiet_wait = false;
		m_trial = std::move(t);
		m_state = State::Trial;
		m_streak_plan.reset();
		m_streak = 0;

		ControllerAction a;
		a.kind = ControllerAction::Kind::StartTrial;
		a.trial = kind;
		a.plan = plan;
		a.before = (kind == TrialKind::Free) ? TotalPerFrame(m_trial->base_cpu, m_trial->base_cpu_frames) : Median(m_trial->base_fps);
		a.reason = fmt::format("trying a {} change ({}): {}", TrialKindName(kind), why, PlanText(plan));
		m_last_reason = a.reason;
		return a;
	}

	ControllerAction PlacementController::UndoTrial(Forget forget, std::string reason)
	{
		ControllerAction a;
		a.kind = ControllerAction::Kind::Undo;
		a.trial = m_trial->kind;
		a.plan = m_trial->before;
		a.tried = m_trial->plan;
		a.remembered = forget == Forget::Loss;
		if (forget == Forget::Loss)
			m_rejected.push_back(m_trial->plan);
		else if (forget == Forget::Session)
			m_session_rejected.push_back(m_trial->plan);
		else if (forget == Forget::Cancelled)
		{
			reason += NoteCancel(m_trial->plan);
			PoolLook(m_trial->before, m_trial->plan, std::nullopt);
		}
		a.reason = fmt::format("{}; tried: {}", reason, ChangeText(m_trial->before, m_trial->plan));
		m_last_reason = a.reason;

		const bool heavy = m_trial->kind == TrialKind::Structural;
		m_current = m_trial->before;
		m_trial.reset();
		EnterSettle(heavy ? m_policy.settle_heavy_seconds : m_policy.settle_seconds);
		return a;
	}

	ControllerAction PlacementController::DropTrial(std::string reason)
	{
		ControllerAction a;
		a.kind = ControllerAction::Kind::Undo;
		a.trial = m_trial->kind;
		a.plan = m_trial->before;
		a.tried = m_trial->plan;
		a.reason = fmt::format("{}; tried: {}", reason, ChangeText(m_trial->before, m_trial->plan));
		m_last_reason = a.reason;
		m_current = m_trial->before;
		m_trial.reset();
		return a;
	}

	std::string PlacementController::NoteCancel(const Plan& plan)
	{
		// Nothing was measured to a verdict, so the plan may be tried again, but not at once: what cut it short may well
		// do so again, and each look at a switch costs two hitches. A plan with max_cancels of these is not tried again
		// this session.
		const auto same = [&](const std::pair<Plan, uint32_t>& c) { return SamePlan(c.first, plan); };
		auto it = std::find_if(m_cancels.begin(), m_cancels.end(), same);
		if (it == m_cancels.end())
			it = m_cancels.insert(m_cancels.end(), {plan, 0});
		const bool last = ++it->second >= m_policy.max_cancels;
		if (last)
			m_session_rejected.push_back(plan);
		const double wait = m_policy.cancel_backoff_seconds * std::pow(2.0, static_cast<double>(std::min<uint32_t>(m_cancel_count, 8)));
		m_cancel_count++;
		m_backoff_until = m_clock + wait;
		return last ? fmt::format("; {} times without a verdict, not tried again this session", it->second) :
		              fmt::format("; no trial for {:.0f} s", wait);
	}

	void PlacementController::DropBracket()
	{
		if (!m_bracket)
			return;
		const Bracket br = *m_bracket;
		m_bracket.reset();
		m_last_reason = "the baseline after a look was cut short; the look is void" + NoteCancel(br.plan);
		PoolLook(br.before_plan, br.plan, std::nullopt);
	}

	void PlacementController::PoolLook(const Plan& from, const Plan& tried, std::optional<double> gain)
	{
		const std::optional<UndecidedSwitch> key = SwitchBetween(from, tried);
		if (!key)
			return;
		auto it = std::find_if(m_undecided.begin(), m_undecided.end(), [&](const UndecidedSwitch& u) { return u.thread == key->thread; });
		const auto counted = [&] { return std::find(m_undecided_counted.begin(), m_undecided_counted.end(), key->thread) != m_undecided_counted.end(); };
		if (it == m_undecided.end())
			it = m_undecided.insert(m_undecided.end(), *key);
		else if (!SameSwitch(*it, *key))
		{
			// The line is about the switch from another structure: this one starts over.
			*it = *key;
			m_undecided_counted.erase(std::remove(m_undecided_counted.begin(), m_undecided_counted.end(), key->thread), m_undecided_counted.end());
		}
		if (!counted())
		{
			it->sessions++;
			m_undecided_counted.push_back(key->thread);
		}
		if (gain)
		{
			it->looks++;
			it->gain_sum += *gain;
		}
		m_undecided_writes.push_back({*it, false});
	}

	void PlacementController::PoolErase(const Plan& from, const Plan& tried)
	{
		const std::optional<UndecidedSwitch> key = SwitchBetween(from, tried);
		if (!key)
			return;
		const auto it = std::find_if(m_undecided.begin(), m_undecided.end(), [&](const UndecidedSwitch& u) { return SameSwitch(u, *key); });
		if (it == m_undecided.end())
			return;
		m_undecided_writes.push_back({*it, true});
		m_undecided.erase(it);
	}

	const UndecidedSwitch* PlacementController::PooledEnough(const Plan& tried) const
	{
		const std::optional<UndecidedSwitch> key = SwitchBetween(m_current, tried);
		if (!key)
			return nullptr;
		const auto it = std::find_if(m_undecided.begin(), m_undecided.end(), [&](const UndecidedSwitch& u) { return SameSwitch(u, *key); });
		if (it == m_undecided.end())
			return nullptr;
		const bool this_session = std::find(m_undecided_counted.begin(), m_undecided_counted.end(), key->thread) != m_undecided_counted.end();
		const uint32_t earlier = it->sessions - (this_session ? 1u : 0u);
		// Void and cancelled looks carry no gain: a switch short of looks is tried again until twice the sessions. Not the
		// IOP thread off: its looks are judged on CPU and never carry a gain, so waiting for them would only double its
		// hitches; it keeps the two sessions.
		const bool iop_off = key->thread == Thread::IOP && key->from_iop;
		const bool enough = (it->looks >= m_policy.pooled_min_looks || iop_off) ? earlier >= 2 : earlier >= 2 * m_policy.pooled_min_looks;
		return enough ? &*it : nullptr;
	}

	ControllerAction PlacementController::DecidePooled(const Plan& tried, const UndecidedSwitch& u)
	{
		const double mean = u.looks ? u.gain_sum / u.looks : 0.0;
		const std::string what = fmt::format("{} sessions without a verdict, {} look(s) averaging {:+.1f}%", u.sessions, u.looks, mean * 100.0);
		ControllerAction a;
		a.trial = TrialKind::Structural;
		if (u.looks < m_policy.pooled_min_looks)
		{
			// Too few looks to say anything: not a loss. The line stays, so every later session ends here too and the
			// switch is not tried again on this layout until the record is reset.
			a.reason = fmt::format("{}, under the {} needed for a verdict: left as it stands and not tried again on this layout until "
			                       "the auto-tune record is reset; tried: {}",
				what, m_policy.pooled_min_looks, ChangeText(m_current, tried));
			m_session_rejected.push_back(tried);
		}
		else if (mean >= m_policy.structural_bar)
		{
			a.kind = ControllerAction::Kind::Keep;
			a.plan = tried;
			a.store = true;
			a.beaten = m_current;
			a.reason = fmt::format("{}, over the {:.0f}% floor: kept without another look; {}", what, m_policy.structural_bar * 100.0,
				ChangeText(m_current, tried));
			m_rejected.push_back(m_current);
			PoolErase(m_current, tried);
			ResetPrimeArbiter();
			m_current = tried;
			EnterSettle(m_policy.settle_heavy_seconds);
		}
		else
		{
			a.kind = ControllerAction::Kind::Remember;
			a.plan = m_current;
			a.tried = tried;
			a.remembered = true;
			a.reason = fmt::format("{}, under the {:.0f}% floor: remembered as not helping; tried: {}", what, m_policy.structural_bar * 100.0,
				ChangeText(m_current, tried));
			m_rejected.push_back(tried);
			PoolErase(m_current, tried);
		}
		m_last_reason = a.reason;
		return a;
	}

	bool PlacementController::GuestMoved(const GuestLoad& g, const std::vector<GuestLoad>& base, std::string* what) const
	{
		const auto check = [&](double now, auto field, const char* name) {
			std::vector<double> v;
			for (const GuestLoad& b : base)
				v.push_back(b.*field);
			const Summary s = Summarize(v);
			if (s.median <= 0)
				return false;
			const double margin = std::max(m_policy.guest_margin, m_policy.spread_factor * s.spread);
			if (std::fabs(now / s.median - 1.0) <= margin)
				return false;
			*what = fmt::format("{} {:.0f} a frame against {:.0f}, over {:.0f}%", name, now, s.median, margin * 100.0);
			return true;
		};
		return check(g.gs_prims, &GuestLoad::gs_prims, "GS primitives") || check(g.vu1_programs, &GuestLoad::vu1_programs, "VU1 programs");
	}

	void PlacementController::PairEnded()
	{
		if (m_lever_tuner)
			m_yield = Yield{m_policy.yield_seconds, m_lever_diagnoses, false};
	}

	bool PlacementController::HasTurn() const
	{
		// A pair of looks once started is finished, whatever the allowance.
		if (m_trial || m_second_look || m_bracket)
			return true;
		// After a pair's verdict, auto-tune's turn.
		if (m_yield)
			return false;
		// Otherwise only with a look to run now: not while a switch backs off or the baseline is too noisy to judge one.
		return m_turn_left > 0 && m_slow_now && m_untried && m_clock >= m_backoff_until && !m_quiet_wait;
	}

	bool PlacementController::DoneTrying() const
	{
		if (m_trial || m_second_look || m_bracket || m_state == State::Settling)
			return false;
		return !m_untried || m_turn_left <= 0;
	}

	SleepVerdict JudgeSleep(const ControllerPolicy& policy, const SleepEntry& entry)
	{
		const uint32_t oldest = entry.recent.front();
		const uint32_t newest = entry.recent.back();
		if (entry.asleep.windows >= policy.verdict_min_windows && oldest != 0 &&
			newest - oldest <= (kOffLateFrames - 1) * policy.off_every_windows)
			return SleepVerdict::Off;
		return SleepVerdict::Undecided;
	}

	std::string DescribeSleepCounts(const SleepCounts& counts)
	{
		std::string text;
		for (const SleepEntry& e : counts.sleeps)
		{
			Plan spin, asleep;
			asleep.waits = e.waits;
			text += fmt::format("{}{}: {}, {} late in {} windows{}", text.empty() ? "" : "; ", ChangeText(spin, asleep),
				e.verdict == SleepVerdict::Off ? "ruled off" : "undecided", e.asleep.late, e.asleep.windows,
				e.misses ? fmt::format(", {} look(s) without the saving", e.misses) : std::string());
		}
		return text.empty() ? std::string("none judged") : text;
	}

	SleepEntry& PlacementController::EntryFor(const std::array<Wait, kWaitGroupCount>& waits)
	{
		for (SleepEntry& e : m_counts.sleeps)
		{
			if (e.waits == waits)
				return e;
		}
		SleepEntry& e = m_counts.sleeps.emplace_back();
		e.waits = waits;
		return e;
	}

	std::string PlacementController::CountsText(const SleepEntry& e) const
	{
		return fmt::format("{} late in {} windows asleep", e.asleep.late, e.asleep.windows);
	}

	bool PlacementController::SleepRuledOff(const Plan& plan) const
	{
		return std::any_of(m_counts.sleeps.begin(), m_counts.sleeps.end(), [&](const SleepEntry& e) {
			if (e.verdict != SleepVerdict::Off)
				return false;
			bool any = false;
			for (size_t g = 0; g < kWaitGroupCount; g++)
			{
				if (e.waits[g] != Wait::Sleep)
					continue;
				if (plan.waits[g] != Wait::Sleep)
					return false;
				any = true;
			}
			return any;
		});
	}

	std::array<double, kWaitGroupCount> PlacementController::OversleptInFrame(const ControllerWindow& w, const Plan& plan) const
	{
		// The largest single oversleep could have landed in any one frame, and the rest of the window's spread over its
		// vsyncs; a frame of the game's spans this many vsyncs (two at 30 fps).
		std::array<double, kWaitGroupCount> ms{};
		if (!w.overslept || w.fps <= 0 || w.seconds <= 0)
			return ms;
		const double vsyncs = w.fps * w.seconds;
		const double vsync_ms = 1e3 / w.fps;
		const double paces = m_usual_longest.size() >= 4 ? std::max(1.0, std::round(Median(m_usual_longest) / vsync_ms)) : 1.0;
		for (size_t g = 0; g < kWaitGroupCount; g++)
		{
			if (plan.waits[g] == Wait::Sleep)
				ms[g] = (*w.overslept)[g].largest_ms + paces * (*w.overslept)[g].total_ms / vsyncs;
		}
		return ms;
	}

	bool PlacementController::OversleptPastUsual(const std::array<double, kWaitGroupCount>& in_frame, double excess) const
	{
		const double total = std::accumulate(in_frame.begin(), in_frame.end(), 0.0);
		if (m_usual_overslept.size() < m_policy.oversleep_min_windows)
		{
			// Too few windows without a late frame to know the usual. A set that has had twice that many windows and
			// still lacks them is judged by its whole oversleep until it has them: a sleep that makes every window late
			// builds no usual.
			return m_usual_measured >= 2 * m_policy.oversleep_min_windows && total >= std::max(m_policy.oversleep_floor_ms, excess);
		}
		// Past the usual: each group's oversleep over the most it overslept in an ordinary window, for the floor; the
		// plan's over its median, for the frame's excess.
		double past_largest = 0;
		for (size_t g = 0; g < kWaitGroupCount; g++)
		{
			double largest = 0;
			for (const std::array<double, kWaitGroupCount>& u : m_usual_overslept)
				largest = std::max(largest, u[g]);
			past_largest += std::max(0.0, in_frame[g] - largest);
		}
		std::vector<double> usual;
		for (const std::array<double, kWaitGroupCount>& u : m_usual_overslept)
			usual.push_back(std::accumulate(u.begin(), u.end(), 0.0));
		return past_largest >= m_policy.oversleep_floor_ms && total - Median(std::move(usual)) >= excess;
	}

	std::optional<ControllerAction> PlacementController::GuardSleep()
	{
		if (!HasSleep(m_current))
			return std::nullopt;
		const auto it = std::find_if(m_counts.sleeps.begin(), m_counts.sleeps.end(), [&](const SleepEntry& e) { return e.waits == m_current.waits; });
		if (it == m_counts.sleeps.end() || it->verdict != SleepVerdict::Undecided || JudgeSleep(m_policy, *it) != SleepVerdict::Off)
			return std::nullopt;
		// Not while a look waits for its second or its baseline after.
		if (m_second_look || m_bracket || m_asleep_late.size() < m_policy.spin_look_windows)
			return std::nullopt;
		// The stretch asleep to compare with: the last spin_look_windows windows, or back to the spin_look_late-th late
		// window, up to spin_look_max_windows; the look waits for the set to have had that many.
		size_t length = 0;
		uint32_t late = 0;
		while (length < m_asleep_late.size() && (length < m_policy.spin_look_windows || late < m_policy.spin_look_late))
			late += m_asleep_late[m_asleep_late.size() - ++length] != 0 ? 1 : 0;
		if (late < m_policy.spin_look_late && length < m_policy.spin_look_max_windows)
			return std::nullopt;
		SpinLook look;
		look.asleep = m_current;
		look.settle_left = m_policy.settle_seconds;
		look.length = static_cast<uint32_t>(length);
		look.late_asleep = late;
		look.guest_asleep = m_asleep_guest;
		ControllerAction a;
		a.trial = TrialKind::Free;
		a.kind = ControllerAction::Kind::StartTrial;
		a.plan = AllSpin(m_current);
		a.sleep_counts = m_counts;
		a.reason = fmt::format("the sleeping waits overslept into late frames, {}: spinning them for {} windows to compare, "
							   "{} of the last {} windows asleep late; tried: {}",
			CountsText(*it), length, late, length, ChangeText(m_current, a.plan));
		m_last_reason = a.reason;
		m_current = a.plan;
		m_spin_look = std::move(look);
		return a;
	}

	ControllerAction PlacementController::StepSpinLook(const ControllerWindow& w, bool hitch)
	{
		SpinLook& s = *m_spin_look;
		if (s.settle_left > 1e-9)
		{
			s.settle_left -= w.seconds;
			return {};
		}
		if (hitch)
		{
			if (++s.stalled > s.length / 4)
				return EndSpinLook(std::nullopt, "the renderer kept stalling on pipeline compiles");
			return {};
		}
		s.windows++;
		s.late += w.late ? 1 : 0;
		if (w.guest)
			s.guest.push_back(*w.guest);
		if (s.windows < s.length)
			return {};
		// The game's work over the look against the stretch asleep: another scene says nothing about the sleep.
		std::string what;
		if (!s.guest.empty() && !s.guest_asleep.empty())
		{
			std::vector<double> prims, programs;
			for (const GuestLoad& g : s.guest)
			{
				prims.push_back(g.gs_prims);
				programs.push_back(g.vu1_programs);
			}
			GuestLoad median;
			median.gs_prims = Median(std::move(prims));
			median.vu1_programs = Median(std::move(programs));
			if (GuestMoved(median, s.guest_asleep, &what))
				return EndSpinLook(std::nullopt, fmt::format("the game's own work moved ({})", what));
		}
		// Of the late windows in the two stretches, how often a fair coin puts at least the sleep's on its side.
		const uint32_t total = s.late_asleep + s.late;
		double chance = 0;
		for (uint32_t k = s.late_asleep; k <= total; k++)
			chance += std::exp(std::lgamma(total + 1.0) - std::lgamma(k + 1.0) - std::lgamma(total - k + 1.0) - total * std::log(2.0));
		const bool off = s.late_asleep > s.late && chance < m_policy.spin_look_alpha;
		return EndSpinLook(off, fmt::format("{} of {} windows late asleep, {} spinning (by chance {:.2g}%)", s.late_asleep, s.length,
									s.late, std::min(chance, 1.0) * 100.0));
	}

	ControllerAction PlacementController::EndSpinLook(std::optional<bool> off, std::string why)
	{
		const SpinLook look = std::move(*m_spin_look);
		m_spin_look.reset();
		m_asleep_late.clear();
		m_asleep_guest.clear();
		SleepEntry& e = EntryFor(look.asleep.waits);
		ControllerAction a;
		a.trial = TrialKind::Free;
		a.kind = ControllerAction::Kind::Undo;
		if (off && *off)
		{
			e.verdict = SleepVerdict::Off;
			a.plan = AllSpin(look.asleep);
			a.tried = look.asleep;
			a.store = true;
			a.reason = fmt::format("the sleeping waits overslept into late frames, {}, and spinning was late less often, {}: "
								   "they stay off for good; tried: {}",
				CountsText(e), why, ChangeText(a.plan, a.tried));
		}
		else
		{
			if (off)
				e.recent.fill(0);
			a.plan = look.asleep;
			a.tried = AllSpin(look.asleep);
			a.reason = off ? fmt::format("the sleeping waits stay: spinning was late as often, {}; their recent late frames are cleared", why) :
			                 fmt::format("spin look cancelled: {}; nothing decided", why);
		}
		a.sleep_counts = m_counts;
		m_last_reason = a.reason;
		m_current = a.plan;
		EnterSettle(m_policy.settle_seconds);
		return a;
	}

	ControllerAction PlacementController::OnWindow(const ControllerWindow& window, const ControllerContext& ctx)
	{
		ControllerAction a = Step(window, ctx);
		m_disturbed = false;
		a.undecided = std::move(m_undecided_writes);
		m_undecided_writes.clear();
		// The counts go to the record with every event, and every counts_save_windows besides once a sleep has been tried.
		if (!a.sleep_counts && !m_counts.sleeps.empty() && m_counts_unsaved >= m_policy.counts_save_windows)
			a.sleep_counts = m_counts;
		if (a.sleep_counts)
			m_counts_unsaved = 0;
		return a;
	}

	ControllerAction PlacementController::Step(const ControllerWindow& window, const ControllerContext& ctx)
	{
		if (!window.usable)
			return {};
		m_clock += window.seconds;

		// A late frame is one that missed the limiter's deadline. Without a limit, or at a turbo target the game cannot
		// make, that says nothing about the plan.
		ControllerWindow w = window;
		w.late = w.late && w.paced;
		const bool pacing_changed = m_paced.has_value() && *m_paced != w.paced;
		m_paced = w.paced;
		// A frame far longer than the baseline's inside a structural look is a stall the plan did not make. Not in a look at
		// the IOP thread off: at full speed a long frame is a late one, part of its verdict as of a free look's.
		const double base_fps = (m_trial && m_trial->kind == TrialKind::Structural && !m_trial->on_cpu) ? Median(m_trial->base_fps) : 0.0;
		const bool long_frame = base_fps > 0 && w.longest_frame_ms > m_policy.hitch_frame_factor * 1000.0 / base_fps;
		const bool stalled = w.compile_stall_ms > m_policy.compile_stall_share * w.seconds * 1e3 || w.ee_rate_changed || long_frame;
		const bool hitch = stalled || m_stall_last;
		m_stall_last = stalled;

		if (!m_trial && ctx.in_effect)
		{
			if (StructuralDistance(*ctx.in_effect, m_current) != 0)
				ResetPrimeArbiter();
			m_current = *ctx.in_effect;
		}

		// A spin look's windows judge the sleep alone: they count toward no sleep, start nothing and arbitrate nothing.
		if (m_spin_look)
		{
			if (ctx.held)
				return EndSpinLook(std::nullopt, "another tuner is measuring");
			if (pacing_changed)
				return EndSpinLook(std::nullopt, "the frame limiter's target changed");
			return StepSpinLook(w, hitch);
		}

		// Auto-tune's turn after a pair: over once it has held placement and let go (its lever trial), once it has
		// diagnosed without holding (nothing to try), or after yield_seconds.
		m_lever_tuner = ctx.lever_tuner;
		m_lever_diagnoses = ctx.lever_diagnoses;
		if (m_yield)
		{
			if (!ctx.lever_tuner)
				m_yield.reset();
			else if (ctx.held)
				m_yield->held = true;
			else if (m_yield->held || ctx.lever_diagnoses != m_yield->diagnoses || (m_yield->left -= w.seconds) <= 1e-9)
				m_yield.reset();
		}

		// The turn, from this window: below full speed, and a switch left to try. Counted down while it is held.
		if (w.demand)
		{
			const std::array<FrameShare, kThreadCount> share = FrameShares(m_current, DeriveClasses(ctx.host), *w.demand);
			m_saturated_now = share[static_cast<size_t>(Thread::EE)].work >= m_policy.saturated_share ||
			                  share[static_cast<size_t>(Thread::GSFront)].work >= m_policy.saturated_share;
			if (!m_trial)
			{
				const Demand& d = *w.demand;
				const std::vector<SwitchChoice> order = SwitchOrder(ctx, d, share);
				m_untried = !order.empty() || IopRule(ctx, d, share).has_value();
			}
		}
		m_slow_now = w.speed_pct < m_policy.below_speed_pct || (w.speed_pct < m_policy.full_speed_pct && m_saturated_now);
		if (HasTurn() && !(m_trial && m_trial->kind == TrialKind::Free))
			m_turn_left = std::max(0.0, m_turn_left - w.seconds);

		if (ctx.held)
		{
			if (m_trial)
				return UndoTrial(Forget::Cancelled, "trial cancelled: another tuner is measuring");
			if (m_state != State::Held)
			{
				DropBracket();
				// A settle in progress runs on while held: the hitch it waits out is passing all the same.
				if (m_state != State::Settling)
					m_settle_left = 0;
				m_state = State::Held;
				ClearHistory();
			}
			m_settle_left = std::max(0.0, m_settle_left - w.seconds);
			return {};
		}
		if (m_state == State::Held)
		{
			// What the other tuner did is a settings change of its own and arrives as one; the windows are fresh. What is
			// left of a settle that began before the hold is waited out first.
			m_state = (m_settle_left > 1e-9) ? State::Settling : State::Watching;
			ClearHistory();
		}

		if (pacing_changed)
		{
			// Frame rate and processor time per frame mean other things on either side of the change.
			DropBracket();
			m_second_look.reset();
			if (m_trial)
				return UndoTrial(Forget::Cancelled, "trial cancelled: the frame limiter's target changed");
			if (m_state == State::Settling)
				m_settle_left = std::max(m_settle_left, m_policy.settle_seconds);
			else
				EnterSettle(m_policy.settle_seconds);
		}

		// The late frames the sleeping waits made, over settled windows only: a hitch's late frames are nobody's. A
		// late window counts against the sleep when its waits overslept in a frame past their usual in this session's
		// windows without a late frame, by oversleep_floor_ms and by what the longest frame is over the usual one
		// (ControllerPolicy).
		const bool measuring = m_state == State::Watching || (m_state == State::Trial && m_trial->settle_left <= 1e-9);
		bool counted = false;
		const Plan& plan = m_trial ? m_trial->plan : m_current;
		if (w.paced && !hitch && measuring)
		{
			if (plan.waits != m_usual_waits)
			{
				m_usual_waits = plan.waits;
				m_usual_overslept.clear();
				m_usual_measured = 0;
				m_asleep_late.clear();
				m_asleep_guest.clear();
			}
			const std::array<double, kWaitGroupCount> in_frame = OversleptInFrame(w, plan);
			if (HasSleep(plan))
			{
				const double usual = m_usual_longest.size() >= 4 ? Median(m_usual_longest) : 0.0;
				const double excess = (usual > 0 && w.longest_frame_ms > 0) ? std::max(0.0, w.longest_frame_ms - usual) : 0.0;
				counted = w.late && OversleptPastUsual(in_frame, excess);
				PushBounded(m_asleep_late, w.late ? 1.0 : 0.0, m_policy.spin_look_max_windows);
				if (w.guest)
					PushBounded(m_asleep_guest, *w.guest, m_policy.spin_look_max_windows);
				SleepEntry& e = EntryFor(plan.waits);
				e.asleep.windows++;
				if (counted)
				{
					e.asleep.late++;
					std::rotate(e.recent.begin(), e.recent.begin() + 1, e.recent.end());
					e.recent.back() = e.asleep.windows;
				}
				m_counts_unsaved++;
			}
			if (!w.late && w.longest_frame_ms > 0)
				PushBounded(m_usual_longest, w.longest_frame_ms, m_policy.usual_windows);
			if (!w.late)
				PushBounded(m_usual_overslept, in_frame, m_policy.oversleep_windows);
			m_usual_measured++;
		}

		if (!m_trial && !hitch)
		{
			// A late frame while settling is the hitch being settled (a boot, a state load, a structural switch), not
			// the sleeping wait's doing.
			if (m_state == State::Watching)
			{
				if (std::optional<ControllerAction> a = GuardIopOff(w, ctx))
					return *a;
				if (std::optional<ControllerAction> a = GuardSleep())
					return *a;
			}
			// Not between the two looks of a pair: the second starts from the plan before the first, owner included. Not in
			// the window a disturbance arrived in either: it was measured before the disturbance (under the trial it undid).
			if (!m_second_look && !m_bracket && !m_disturbed)
			{
				if (std::optional<ControllerAction> a = ArbitratePrime(w, ctx))
					return *a;
			}
		}

		switch (m_state)
		{
			case State::Settling:
				m_settle_left -= w.seconds;
				if (m_settle_left <= 1e-9)
				{
					m_state = State::Watching;
					ClearHistory();
				}
				return {};
			case State::Trial:
				return StepTrial(w, ctx, hitch);
			case State::Watching:
				return hitch ? ControllerAction{} : Watch(w, ctx);
			case State::Held:
				break;
		}
		return {};
	}

	std::vector<PlacementController::SwitchChoice> PlacementController::SwitchOrder(const ControllerContext& ctx, const Demand& d,
		const std::array<FrameShare, kThreadCount>& share) const
	{
		// The plan in effect with one thread added or removed: a trial of a switch moves nothing else, so what it measures
		// is the switch's. First the switch that relieves the thread with the larger share (the IOP thread for the EE, the
		// split for the GS), then the one for the other thread, then the ranked order. Each is tried once: a loss is
		// remembered, and so is the plan a kept switch beat.
		const double ee_share = share[static_cast<size_t>(Thread::EE)].work;
		const double gs_share = share[static_cast<size_t>(Thread::GSFront)].work;
		const bool gs_full = gs_share >= m_policy.saturated_share;
		const bool ee_first = ee_share >= gs_share;
		const std::vector<Candidate> switches = RankSwitches(ctx.host, d, ctx.limits, m_current);
		const auto relieves_ee = [&](const Plan& p) { return p.iop_thread && !m_current.iop_thread; };
		const auto relieves_gs = [&](const Plan& p) { return p.gs_split && !m_current.gs_split; };
		// The split off puts the back thread's work on the GS front: not tried while that thread is saturated. (The IOP and
		// VU1 threads are never switched off: RankSwitches.)
		const auto loads_saturated = [&](const Plan& p) { return gs_full && m_current.gs_split && !p.gs_split; };
		const auto refused = [&](const Plan& p) {
			return IsRejected(p, m_current, m_rejected) || IsRejected(p, m_current, m_session_rejected) ||
			       (m_bracket && SamePlan(m_bracket->plan, p));
		};
		// Why the switch for the fuller thread is not first, when it is not: said on the trial's line.
		std::string fuller_note;
		{
			const auto fuller_switch = [&](const Plan& p) { return ee_first ? relieves_ee(p) : relieves_gs(p); };
			const char* name = ee_first ? "the IOP thread" : "the split";
			const auto it = std::find_if(switches.begin(), switches.end(), [&](const Candidate& c) { return fuller_switch(c.plan); });
			if ((ee_first && m_current.iop_thread) || (!ee_first && m_current.gs_split))
				fuller_note = fmt::format("{} is on already", name);
			else if (it == switches.end())
				fuller_note = fmt::format("{} is not possible or does not fit here", name);
			else if (IsRejected(it->plan, m_current, m_rejected))
				fuller_note = fmt::format("{} is remembered as not helping", name);
			else if (IsRejected(it->plan, m_current, m_session_rejected))
				fuller_note = fmt::format("{} is given up for this session", name);
		}
		std::vector<SwitchChoice> out;
		enum class Pass { Fuller, Other, Any };
		for (const Pass pass : {Pass::Fuller, Pass::Other, Pass::Any})
		{
			for (const Candidate& c : switches)
			{
				const bool fuller = ee_first ? relieves_ee(c.plan) : relieves_gs(c.plan);
				const bool other = ee_first ? relieves_gs(c.plan) : relieves_ee(c.plan);
				if (refused(c.plan) || loads_saturated(c.plan) || (pass == Pass::Fuller && !fuller) || (pass == Pass::Other && !other))
					continue;
				if (!ctx.waits_settable && c.plan.waits != m_current.waits)
					continue;
				if (std::any_of(out.begin(), out.end(), [&](const SwitchChoice& x) { return x.plan == c.plan; }))
					continue;
				SwitchChoice sc;
				sc.plan = c.plan;
				sc.relief = pass != Pass::Any;
				sc.for_ee = sc.relief && relieves_ee(c.plan);
				if (pass != Pass::Fuller)
					sc.fuller_note = fuller_note;
				out.push_back(sc);
			}
		}
		return out;
	}

	std::optional<Plan> PlacementController::IopRule(const ControllerContext& ctx, const Demand& d, const std::array<FrameShare, kThreadCount>& share) const
	{
		if (m_iop_rule || m_current.iop_thread || share[static_cast<size_t>(Thread::EE)].work < m_policy.saturated_share)
			return std::nullopt;
		return IopOn(ctx, d);
	}

	std::optional<Plan> PlacementController::IopOn(const ControllerContext& ctx, const Demand& d) const
	{
		// The same switch a trial would make (the plan in effect with the IOP thread added, where it fits), whatever the
		// record says of it: the rule is not a measurement, and a loss of it is not evidence against it.
		for (const Candidate& c : RankSwitches(ctx.host, d, ctx.limits, m_current))
		{
			if (c.plan.iop_thread && StructuralDistance(c.plan, m_current) == 1 && (ctx.waits_settable || c.plan.waits == m_current.waits))
				return c.plan;
		}
		return std::nullopt;
	}

	std::optional<ControllerAction> PlacementController::GuardIopOff(const ControllerWindow& w, const ControllerContext& ctx)
	{
		// Only the full-speed trial turns off a thread the database starts under Auto (IopOff), so this is its keep.
		if (!ctx.iop_database_start || m_current.iop_thread || !m_iop_work || !w.demand || w.demand->budget_seconds <= 0)
			return std::nullopt;
		// The EE's serial path: its work, the IOP's with it, what it waits through on the GS, VU1 and IOP threads, and its
		// time ready without a processor. The thread on takes the IOP's work off it and nothing else, so a path over the
		// frame by more than that is slow for another reason (on the software renderer, the GS thread): the thread stays
		// off and the other rules see to it. The IOP's figure is in seconds on the fastest class, as the EE's work is: the
		// EE thread's mask always holds that class (WithMasks).
		const Demand& d = *w.demand;
		const double frame = d.frame_seconds > 0 ? d.frame_seconds : d.budget_seconds;
		const double work = FrameShares(m_current, DeriveClasses(ctx.host), d)[static_cast<size_t>(Thread::EE)].work * frame;
		const double waits = (d.ee_wait_share_gs + d.ee_wait_share_vu1 + d.ee_wait_share_iop) * frame + d[Thread::EE].ready;
		if (work + waits <= d.budget_seconds || work + waits > d.budget_seconds + *m_iop_work)
			return std::nullopt;
		const std::optional<Plan> on = IopOn(ctx, d);
		if (!on)
			return std::nullopt;
		return ApplyIopRule(*on, fmt::format("with the IOP thread off the EE's serial path is {:.2f} ms of the {:.2f} ms frame "
											 "({:.2f} ms of work, {:.2f} ms waiting on the other threads and for a processor), "
											 "over it by no more than the IOP's {:.2f} ms of work",
									 (work + waits) * 1e3, d.budget_seconds * 1e3, work * 1e3, waits * 1e3, *m_iop_work * 1e3));
	}

	std::optional<Plan> PlacementController::IopOff(const ControllerContext& ctx, const Demand& d) const
	{
		// Until a verdict on this layout: a loss without the IOP thread, in the record or this session's, is a verdict that
		// put or kept the thread on (a kept trial of it, the IOP rule, a look at it off that lost) or gave it up for this
		// session.
		const auto without = [](const Plan& p) { return !p.iop_thread; };
		if (!ctx.iop_database_start || !m_current.iop_thread || std::any_of(m_rejected.begin(), m_rejected.end(), without) ||
			std::any_of(m_session_rejected.begin(), m_session_rejected.end(), without))
			return std::nullopt;
		for (const Candidate& c : RankSwitches(ctx.host, d, ctx.limits, m_current, true))
		{
			if (!c.plan.iop_thread)
				return c.plan;
		}
		return std::nullopt;
	}

	bool PlacementController::CpuLookFits() const
	{
		// A baseline whose processor time per frame spreads more than the bar allows cannot show a look's saving of cpu_bar.
		return std::max(m_policy.cpu_bar, m_policy.spread_factor * Summarize(m_hist_cpu).spread) <= m_policy.bar_cap_factor * m_policy.cpu_bar;
	}

	ControllerAction PlacementController::ApplyIopRule(const Plan& plan, const std::string& why)
	{
		ControllerAction a;
		a.kind = ControllerAction::Kind::Keep;
		a.trial = TrialKind::Structural;
		a.plan = plan;
		a.store = true;
		// A loss of this structure in the record, from a trial an older build made, goes.
		const auto same_structure = [&](const Plan& p) { return StructuralDistance(p, plan) == 0; };
		for (const Plan& r : m_rejected)
		{
			if (same_structure(r))
				a.dropped.push_back(r);
		}
		m_rejected.erase(std::remove_if(m_rejected.begin(), m_rejected.end(), same_structure), m_rejected.end());
		m_session_rejected.erase(std::remove_if(m_session_rejected.begin(), m_session_rejected.end(), same_structure), m_session_rejected.end());
		// The plan it replaces is a loss, as the plan a kept trial beat is: the thread the rule turned on is never tried
		// off (IopOff).
		a.beaten = m_current;
		m_rejected.push_back(m_current);
		a.reason = fmt::format("{}: the IOP thread relieves it, so it is turned on and stored without a trial{}; {}", why,
			a.dropped.empty() ? "" : fmt::format(" (the record's {} loss(es) of it dropped)", a.dropped.size()), ChangeText(m_current, plan));
		m_last_reason = a.reason;
		m_iop_rule = true;
		PoolErase(m_current, plan);
		ResetPrimeArbiter();
		m_current = plan;
		EnterSettle(m_policy.settle_heavy_seconds);
		return a;
	}

	bool PlacementController::ShortOverTheSpan(bool saturated_now) const
	{
		// Only on a window whose own shares say saturated: they are the ones the rule and the trial order read.
		if (!saturated_now)
			return false;
		double total = 0, short_of_full = 0, saturated = 0;
		for (const SpanWindow& x : m_span)
		{
			total += x.seconds;
			short_of_full += x.short_of_full ? x.seconds : 0.0;
			saturated += x.saturated ? x.seconds : 0.0;
		}
		return total >= m_policy.slow_span_seconds - 1e-9 && short_of_full >= m_policy.slow_span_share * total - 1e-9 &&
		       saturated >= m_policy.slow_span_share * total - 1e-9;
	}

	std::string PlacementController::SpanText() const
	{
		double total = 0, short_of_full = 0;
		for (const SpanWindow& x : m_span)
		{
			total += x.seconds;
			short_of_full += x.short_of_full ? x.seconds : 0.0;
		}
		return fmt::format(" in {:.0f}% of the last {:.0f} s", total > 0 ? 100.0 * short_of_full / total : 0.0, total);
	}

	ControllerAction PlacementController::Watch(const ControllerWindow& w, const ControllerContext& ctx)
	{
		const size_t n = BaselineLength();
		PushBounded(m_hist_fps, w.fps, n);
		PushBounded(m_hist_speed, w.speed_pct, n);
		if (w.cpu_ms_per_frame)
		{
			PushBounded(m_hist_cpu, *w.cpu_ms_per_frame, n);
			PushBounded(m_hist_cpu_frames, w.cpu_frames, n);
		}
		PushBounded(m_hist_longest, w.longest_frame_ms, n);
		PushBounded(m_hist_lowered, w.ee_rate_lowered ? 1.0 : 0.0, n);
		if (w.guest)
		{
			m_hist_guest.push_back(*w.guest);
			if (m_hist_guest.size() > n)
				m_hist_guest.erase(m_hist_guest.begin(), m_hist_guest.begin() + static_cast<std::ptrdiff_t>(m_hist_guest.size() - n));
		}
		m_slow_streak = (w.speed_pct < m_policy.below_speed_pct) ? m_slow_streak + 1 : 0;
		bool saturated_now = false;
		if (w.demand)
		{
			const std::array<FrameShare, kThreadCount> share = FrameShares(m_current, DeriveClasses(ctx.host), *w.demand);
			const bool full = share[static_cast<size_t>(Thread::EE)].work >= m_policy.saturated_share ||
			                  share[static_cast<size_t>(Thread::GSFront)].work >= m_policy.saturated_share;
			saturated_now = full;
		}
		m_span.push_back({w.seconds, w.speed_pct < m_policy.full_speed_pct, saturated_now});
		double span_seconds = 0;
		for (const SpanWindow& x : m_span)
			span_seconds += x.seconds;
		while (!m_span.empty() && span_seconds - m_span.front().seconds >= m_policy.slow_span_seconds - 1e-9)
		{
			span_seconds -= m_span.front().seconds;
			m_span.erase(m_span.begin());
		}
		if (m_fresh_left > 0)
		{
			// The baseline after a prime change: its windows open no door, not even a break's.
			m_fresh_left--;
			m_slow_streak = 0;
			m_span.clear();
			m_opportunity = false;
		}
		// Headroom needs a paced limiter: free trials compare processor time per frame at a fixed frame rate.
		m_headroom_streak = (w.paced && w.speed_pct >= m_policy.full_speed_pct && !w.late) ? m_headroom_streak + 1 : 0;

		if (m_hist_fps.size() < n)
			return {};
		if (m_bracket)
		{
			// The baseline after a look. Within the look's bar of the baseline before it, the look counts as Judge measured
			// it. Further off, the scene moved under the trial, and the look counts only where that move cannot explain
			// it: the trial beat the baseline after too, or was under it too by more than the bar.
			Bracket br = *m_bracket;
			m_bracket.reset();
			const double after = Median(m_hist_fps);
			const double moved = br.before > 0 ? after / br.before - 1.0 : 0.0;
			std::string around = fmt::format("the baseline held around {} ({:.2f} -> {:.2f} fps)", br.look == 1 ? "it" : "the second", br.before, after);
			const bool scene_moved = std::fabs(moved) > br.bar;
			if (scene_moved)
			{
				// Against the baseline after, Judge's test of a look from it: from below_speed_pct or more, where a trial
				// at full speed cannot show the bar, reaching full speed where that baseline did not.
				const double after_speed = Median(m_hist_speed);
				const double gain_after = after > 0 ? br.trial / after - 1.0 : 0.0;
				const bool beat_after = (after_speed >= m_policy.below_speed_pct) ?
				                            (br.trial_speed >= m_policy.full_speed_pct && after_speed < m_policy.full_speed_pct) :
				                            gain_after > br.bar;
				const bool won = br.win && beat_after;
				const bool lost = br.gain < -br.bar && gain_after < -br.bar;
				if (!won && !lost)
				{
					const std::string what = fmt::format("look {} of {} is void: the baseline moved {:.2f} -> {:.2f} fps around it ({:+.1f}%, bar {:.1f}%) "
														 "and the trial's {:.2f} fps did not clear both, so the scene's change may explain it; neither a loss nor a win",
						br.look, 2, br.before, after, moved * 100.0, br.bar * 100.0, br.trial);
					ControllerAction a;
					a.reason = fmt::format("{}{}; tried: {}", what, NoteCancel(br.plan), ChangeText(br.before_plan, br.plan));
					m_last_reason = a.reason;
					PoolLook(br.before_plan, br.plan, std::nullopt);
					return a;
				}
				// It counts with the smaller of its two gains, the part the move cannot explain; a plain loss only if it
				// is one against both.
				around = fmt::format("the baseline moved {:.2f} -> {:.2f} fps around {} ({:+.1f}%, bar {:.1f}%), but the trial's {:.2f} fps {} both "
									 "({:+.1f}% and {:+.1f}%)",
					br.before, after, br.look == 1 ? "it" : "the second", moved * 100.0, br.bar * 100.0, br.trial, won ? "beat" : "was under",
					br.gain * 100.0, gain_after * 100.0);
				br.gain = won ? std::min(br.gain, gain_after) : std::max(br.gain, gain_after);
				br.plain = br.plain && br.gain <= -m_policy.plain_loss_factor * br.bar;
				// The second look's baseline is the one the move left: it is judged as the trial was against it.
				if (won)
					br.to_full_speed = after_speed >= m_policy.below_speed_pct;
			}
			// The look counted: its gain goes to the switch's pool unless this is its verdict. A loss is two looks with no
			// gain, or a plain loss on the first.
			const bool loss = br.plain || (br.look == 2 && br.no_gain && br.first_no_gain);
			if (loss && br.forget_for_good)
				PoolErase(br.before_plan, br.plan);
			else
				PoolLook(br.before_plan, br.plan, br.gain);
			if (br.look == 1 && !br.plain)
			{
				m_second_look = SecondLook{br.kind, br.plan, br.gain, br.look_bar, br.to_full_speed, br.win, br.no_gain, scene_moved && br.win};
				if (scene_moved)
				{
					// Said, since nothing else would say the look counted; the second look starts at the next window.
					ControllerAction a;
					a.reason = fmt::format("look 1 of 2 counts: {}; a second look follows; tried: {}", around, ChangeText(br.before_plan, br.plan));
					m_last_reason = a.reason;
					return a;
				}
			}
			else if (!loss)
			{
				// Not two looks with no gain (a win beside a look that did not lose was kept before the bracket): a win beside a
				// look that lost by more than its bar, or gains under the bar. Not remembered either way; tried again after
				// the backoff.
				const std::string what = fmt::format("inconclusive: {} the first time, {} the second, so nothing is remembered{}",
					LookText(br.first_win, br.first_no_gain), LookText(br.win, br.no_gain), scene_moved ? "; " + around : std::string());
				PairEnded();
				ControllerAction a;
				a.reason = fmt::format("{}{}; tried: {}", what, NoteCancel(br.plan), ChangeText(br.before_plan, br.plan));
				m_last_reason = a.reason;
				return a;
			}
			else
			{
				PairEnded();
				ControllerAction a;
				a.kind = ControllerAction::Kind::Remember;
				a.trial = br.kind;
				a.plan = m_current;
				a.tried = br.plan;
				a.remembered = br.forget_for_good;
				(br.forget_for_good ? m_rejected : m_session_rejected).push_back(br.plan);
				a.before = br.before;
				a.after = after;
				a.bar = br.bar;
				a.reason = fmt::format("{}: {}, and {}{}; tried: {}", br.forget_for_good ? "remembered as not helping" : "given up for this session",
					br.plain ? "a plain loss on the first look" : "no gain on two looks", around, br.note, ChangeText(br.before_plan, br.plan));
				m_last_reason = a.reason;
				return a;
			}
		}
		if (m_clock < m_backoff_until)
			return {}; // a trial was cancelled lately
		if (m_second_look && m_second_look->on_cpu)
		{
			// The IOP thread off is looked at only at the free stage's door, its second look too. A window short of the
			// door on the way to it (under full speed, a late frame) ends the pair with no verdict.
			const SecondLook look = *m_second_look;
			const bool door = m_headroom_streak >= m_policy.headroom_windows;
			if (!door && w.speed_pct >= m_policy.full_speed_pct && !w.late)
				return {};
			m_second_look.reset();
			if (door && m_hist_cpu.size() >= n && CpuLookFits())
			{
				ControllerAction a = StartTrial(look.kind, look.plan, fmt::format("a second look: CPU per frame {:+.1f}% the first time", -look.gain * 100.0));
				m_trial->on_cpu = true;
				m_trial->iop_work = std::max(look.iop_work, w.demand ? (*w.demand)[Thread::IOP].work : 0.0);
				m_trial->first_look = Trial::Look{look.gain, look.bar, look.win, look.no_gain};
				return a;
			}
			PairEnded();
			ControllerAction a;
			a.reason = fmt::format("no second look: {}{}; tried: {}",
				door ? std::string("the processor time per frame spreads too much") : fmt::format("the game left full speed ({:.1f}%{})", w.speed_pct, w.late ? ", a late frame" : ""),
				NoteCancel(look.plan), ChangeText(m_current, look.plan));
			m_last_reason = a.reason;
			return a;
		}
		if (m_second_look)
		{
			SecondLook look = *m_second_look;
			m_second_look.reset();
			if (Median(m_hist_speed) >= m_policy.full_speed_pct)
			{
				// A structural switch is never tried at full speed, a second look included: the pair ends with no verdict,
				// as a cancelled look does. The first look's gain is in the switch's pool.
				PairEnded();
				ControllerAction a;
				a.reason = fmt::format("no second look: the game is at {:.1f}% speed without the switch{}; tried: {}", Median(m_hist_speed),
					NoteCancel(look.plan), ChangeText(m_current, look.plan));
				m_last_reason = a.reason;
				return a;
			}
			if (!IsRejected(look.plan, m_current, m_rejected))
			{
				ControllerAction skip;
				if (BaselineTooNoisy(look.plan, &skip))
				{
					if (m_long_baseline)
						m_second_look = look;
					return skip;
				}
				ControllerAction a = StartTrial(look.kind, look.plan,
					look.to_full_speed ? std::string(look.win ? "a second look: it reached full speed the first time" :
																"a second look: it did not reach full speed the first time") :
										 fmt::format("a second look: {:+.1f}% against a bar of {:.1f}% the first time", look.gain * 100.0, look.bar * 100.0));
				m_trial->first_look = Trial::Look{look.gain, look.bar, look.win, look.no_gain, look.scene_moved};
				m_trial->to_full_speed = look.to_full_speed;
				return a;
			}
		}
		if (!w.demand)
			return {};

		const bool headroom = m_headroom_streak >= m_policy.headroom_windows;
		const double speed = Median(m_hist_speed);
		const bool opportunity = m_opportunity;
		m_opportunity = false; // the door a break opens lasts for its first baseline
		if (!headroom && speed >= m_policy.full_speed_pct)
			return {}; // at full speed with a late frame lately: nothing to gain, nothing to economise

		const Demand& d = *w.demand;
		const auto streak = [&](const Plan& p) {
			if (m_streak_plan && *m_streak_plan == p)
				m_streak++;
			else
			{
				m_streak_plan = p;
				m_streak = 1;
			}
			return m_streak >= m_policy.free_streak;
		};

		if (!headroom)
		{
			if (m_yield)
				return {}; // auto-tune's turn after a pair
			// A structural change only where its hitch is paid for: a break, or a game that has been slow for a while. Under
			// below_speed_pct any switch not yet tried may help, whatever the threads' shares: the shares only order the
			// trials (NFS Hot Pursuit 2 on the MQ65, GS 84% and EE 66% of the frame, gained 5 to 8% from the IOP thread).
			// The shortfall just under full speed counts only with a saturated thread, over the span (m_span).
			const std::array<FrameShare, kThreadCount> share = FrameShares(m_current, DeriveClasses(ctx.host), d);
			const double ee_share = share[static_cast<size_t>(Thread::EE)].work;
			const double gs_share = share[static_cast<size_t>(Thread::GSFront)].work;
			const bool ee_full = ee_share >= m_policy.saturated_share;
			const bool gs_full = gs_share >= m_policy.saturated_share;
			const bool shortfall = ShortOverTheSpan(ee_full || gs_full);
			if ((opportunity && speed < m_policy.below_speed_pct) || m_slow_streak >= m_policy.below_windows || shortfall)
			{
				if (const std::optional<Plan> rule = IopRule(ctx, d, share))
				{
					return ApplyIopRule(*rule, fmt::format("{:.0f}% speed{}; the EE thread is {:.0f}% of the frame", speed,
						opportunity ? " after a break" : (m_slow_streak >= m_policy.below_windows ? " for 2 s" : SpanText()), ee_share * 100.0));
				}
				for (const SwitchChoice& sc : SwitchOrder(ctx, d, share))
				{
					// Two earlier sessions came to no verdict on it: their looks decide it, with no trial.
					if (const UndecidedSwitch* u = PooledEnough(sc.plan))
						return DecidePooled(sc.plan, *u);
					ControllerAction skip;
					if (BaselineTooNoisy(sc.plan, &skip))
					{
						if (m_long_baseline)
							m_opportunity = opportunity; // the door stays open for the longer baseline
						return skip;
					}
					std::string why;
					if (sc.relief && sc.for_ee)
						why = ee_full ? ": the EE is saturated, the IOP thread relieves it" : ": the IOP thread, for the EE";
					else if (sc.relief)
						why = gs_full ? ": the GS is saturated, the split relieves it" : ": the split, for the GS";
					if (!sc.fuller_note.empty())
						why += fmt::format(" ({} thread is the fuller; {})", ee_share >= gs_share ? "the EE" : "the GS", sc.fuller_note);
					ControllerAction a = StartTrial(TrialKind::Structural, sc.plan,
						fmt::format("{:.0f}% speed{}; the EE thread is {:.0f}% of the frame, the GS thread {:.0f}%, waiting for a processor {:.0f}% and {:.0f}%{}", speed,
							opportunity ? " after a break" : (m_slow_streak >= m_policy.below_windows ? " for 2 s" : SpanText()), ee_share * 100.0, gs_share * 100.0,
							share[static_cast<size_t>(Thread::EE)].waiting * 100.0, share[static_cast<size_t>(Thread::GSFront)].waiting * 100.0, why));
					return a;
				}
			}

			return {};
		}

		// Full speed with headroom: one more wait group asleep at a time, for less processor time (the header's "free").
		if (m_hist_cpu.size() < n || !ctx.waits_settable)
			return {};
		const double cpu_ms = TotalPerFrame(m_hist_cpu, m_hist_cpu_frames);
		const bool look_fits = CpuLookFits();
		constexpr size_t limiter = static_cast<size_t>(WaitGroup::FrameLimiter);
		// The groups that still spin and what each spins a frame, the limiter first, then the largest spin first.
		std::vector<std::pair<size_t, double>> spinning;
		for (size_t g = 0; g < kWaitGroupCount; g++)
		{
			if (m_current.waits[g] != Wait::Spin)
				continue;
			double spin = 0;
			for (const ThreadDemand& t : d.threads)
				spin += t.spin[g];
			spinning.emplace_back(g, spin * 1e3);
		}
		std::stable_sort(spinning.begin(), spinning.end(), [](const auto& a, const auto& b) {
			return (a.first == limiter) != (b.first == limiter) ? a.first == limiter : a.second > b.second;
		});
		// A sleep is refused by its verdict (SleepCounts), by a look at its group that missed this session, or by the
		// session's other refusals (cancelled too often, did not take effect); a loss an earlier build stored after one look
		// is not a verdict.
		std::optional<Plan> offer;
		double offer_spin = 0;
		for (const auto& [g, spin] : spinning)
		{
			Plan p = m_current;
			p.waits[g] = Wait::Sleep;
			if (m_missed[g] || IsRejected(p, m_current, m_session_rejected) || SleepRuledOff(p) ||
				spin < (g == limiter ? m_policy.sleep_bar : m_policy.cpu_bar) * cpu_ms || (g != limiter && !look_fits))
				continue;
			offer = p;
			offer_spin = spin;
			break;
		}
		// No sleep left to offer: the IOP thread the game database started, off. After the sleeps, so that a wait that would
		// spin away the slack the IOP's work takes on the EE thread is asleep and the look measures the real saving.
		if (!offer && look_fits)
			offer = IopOff(ctx, d);
		if (!offer)
		{
			m_streak_plan.reset();
			m_streak = 0;
			return {};
		}
		if (!streak(*offer))
			return {};
		if (offer->iop_thread != m_current.iop_thread)
		{
			if (const UndecidedSwitch* u = PooledEnough(*offer))
				return DecidePooled(*offer, *u);
			ControllerAction a = StartTrial(TrialKind::Structural, *offer,
				fmt::format("at full speed, for processor time: the IOP thread the game database started, off; {:.2f} ms of processor time "
							"a frame, {:.2f} ms of it the IOP's work",
					cpu_ms, d[Thread::IOP].work * 1e3));
			m_trial->on_cpu = true;
			m_trial->iop_work = d[Thread::IOP].work;
			a.before = cpu_ms;
			return a;
		}
		const std::string spins = fmt::format("it spins {:.2f} ms of the {:.2f} ms of processor time a frame ({:.1f}%)", offer_spin, cpu_ms,
			cpu_ms > 0 ? 100.0 * offer_spin / cpu_ms : 0.0);
		if (offer->waits[limiter] == m_current.waits[limiter])
			return StartTrial(TrialKind::Free, *offer, fmt::format("{}: {}", ChangeText(m_current, *offer), spins));

		// The limiter: its spin is what its sleep saves, with no look.
		ControllerAction a;
		a.kind = ControllerAction::Kind::Keep;
		a.trial = TrialKind::Free;
		a.plan = *offer;
		a.store = true;
		a.before = cpu_ms;
		a.after = cpu_ms - offer_spin;
		a.bar = m_policy.sleep_bar;
		EntryFor(offer->waits);
		a.sleep_counts = m_counts;
		a.reason = fmt::format("kept {} with no look: {}, all of which its sleep saves", ChangeText(m_current, *offer), spins);
		m_last_reason = a.reason;
		m_current = *offer;
		m_streak_plan.reset();
		m_streak = 0;
		EnterSettle(m_policy.settle_seconds);
		return a;
	}

	std::optional<ControllerAction> PlacementController::ArbitratePrime(const ControllerWindow& w, const ControllerContext& ctx)
	{
		if (!w.demand || m_current.prime == 0)
			return std::nullopt;
		// The controller's full-speed test, counted here: the settle after a move does not restart it. Once the game has
		// held full speed for headroom_windows windows nothing moves the prime, until a window falls below full speed or a
		// disturbance (OnDisturbance) restarts the count.
		m_prime_full = (w.paced && w.speed_pct >= m_policy.full_speed_pct) ? m_prime_full + 1 : 0;
		if (m_prime_full >= m_policy.headroom_windows)
		{
			m_prime_challenger.reset();
			m_prime_streak = 0;
			return std::nullopt;
		}
		const PrimeSplit split = PrimeOf(ctx.host);
		if (split.prime != m_current.prime)
			return std::nullopt;
		const std::array<double, kThreadCount> work = PrimeWork(m_current, *w.demand, split);
		size_t best = kThreadCount;
		for (size_t i = 0; i < kThreadCount; i++)
		{
			if (work[i] > 0 && (best == kThreadCount || work[i] > work[best]))
				best = i;
		}
		if (best == kThreadCount)
			return std::nullopt;
		const Thread owner = m_current.prime_owner;
		const double frame = w.demand->frame_seconds > 0 ? w.demand->frame_seconds : w.demand->budget_seconds;

		// The standing owner is wanted on the prime unless the busiest thread leads it by the margin and the frame waits on
		// that thread. The prime moves to the wanted thread after prime_windows windows in a row.
		if (!w.demand->ee_waits_measured)
			return std::nullopt;
		Plan unowned = m_current;
		unowned.prime = 0;
		const Thread standing = FitPrime(unowned, split).prime_owner;
		const bool leads = work[best] >= work[static_cast<size_t>(standing)] + m_policy.prime_margin * frame;
		const bool waited_on = FrameWaitsOn(static_cast<Thread>(best), *w.demand, m_policy.prime_margin);
		const Thread wanted = leads && waited_on ? static_cast<Thread>(best) : standing;
		if (wanted == owner)
		{
			m_prime_challenger.reset();
			m_prime_streak = 0;
			return std::nullopt;
		}
		m_prime_streak = (m_prime_challenger == wanted) ? m_prime_streak + 1 : 1;
		m_prime_challenger = wanted;
		if (m_prime_streak < m_policy.prime_windows)
			return std::nullopt;

		static constexpr std::array<const char*, kThreadCount> names = {"EE", "GS", "GS back", "VU1", "IOP"};
		ControllerAction a;
		a.kind = ControllerAction::Kind::Prime;
		a.plan = m_current;
		a.plan.prime_owner = wanted;
		a.before = work[static_cast<size_t>(owner)] * 1e3;
		a.after = work[static_cast<size_t>(wanted)] * 1e3;
		a.reason = fmt::format("the prime processor goes to the {} thread: {:.2f} ms of work a frame on it against the {} thread's {:.2f}",
			names[static_cast<size_t>(wanted)], a.after, names[static_cast<size_t>(owner)], a.before);
		m_last_reason = a.reason;
		m_current = a.plan;
		m_prime_challenger.reset();
		m_prime_streak = 0;
		// The baseline was measured with the other owner. A heavy settle in progress keeps its length. A slowdown the new
		// owner brings is not a door until a baseline under it is in.
		if (m_state == State::Settling)
			m_settle_left = std::max(m_settle_left, m_policy.settle_seconds);
		else
			EnterSettle(m_policy.settle_seconds);
		m_fresh_left = static_cast<uint32_t>(BaselineLength());
		return a;
	}

	ControllerAction PlacementController::StepTrial(const ControllerWindow& w, const ControllerContext& ctx, bool hitch)
	{
		Trial& t = *m_trial;
		if (t.settle_left > 1e-9)
		{
			t.settle_left -= w.seconds;
			return {};
		}

		// The plan asked for is not the one running: a structural switch the VM refused (the renderer, the IOP mode).
		if (ctx.in_effect && !SamePlan(*ctx.in_effect, t.plan))
			return UndoTrial(Forget::Session, "the plan did not take effect; abandoned for this session");

		if (hitch)
		{
			if (++t.stalled >= t.measure)
				return UndoTrial(Forget::Cancelled, "trial cancelled: the renderer kept stalling on pipeline compiles");
			return {};
		}
		std::string what;
		if (w.guest && !t.base_guest.empty() && GuestMoved(*w.guest, t.base_guest, &what))
		{
			// The game is doing other work than in the baseline: the window says nothing about the plan.
			if (++t.moved >= t.measure)
				return UndoTrial(Forget::Cancelled, fmt::format("trial cancelled: the game's own work moved ({}) in {} windows", what, t.moved));
			return {};
		}
		t.fps.push_back(w.fps);
		t.speed.push_back(w.speed_pct);
		if (w.cpu_ms_per_frame)
		{
			t.cpu.push_back(*w.cpu_ms_per_frame);
			t.cpu_frames.push_back(w.cpu_frames);
		}
		t.longest.push_back(w.longest_frame_ms);
		t.lowered |= w.ee_rate_lowered;
		// A late frame under a sleeping trial is counted for the sleep's verdict instead (SleepCounts); the IOP thread off
		// keeps the sleeps its baseline had, so there it is the switch's.
		t.late |= w.late && (t.on_cpu || !HasSleep(t.plan));
		// A structural look that is plainly losing is judged now: the rest of it would cost the player more of the same.
		const bool plain = t.kind == TrialKind::Structural && t.fps.size() >= m_policy.plain_loss_windows && PlainLoss(t);
		if (t.fps.size() < t.measure && !plain)
			return {};
		return t.on_cpu ? JudgeOnCpu() : Judge();
	}

	bool PlacementController::PlainLoss(const Trial& t) const
	{
		// The look's bar (Judge), against the median of the windows measured so far.
		const Summary b = Summarize(t.base_fps);
		const double bar = std::max(m_policy.structural_bar, m_policy.spread_factor * b.spread);
		return b.median > 0 && Median(t.fps) / b.median - 1.0 <= -m_policy.plain_loss_factor * bar;
	}

	ControllerAction PlacementController::Judge()
	{
		Trial& t = *m_trial;
		ControllerAction keep;
		keep.kind = ControllerAction::Kind::Keep;
		keep.trial = t.kind;
		keep.plan = t.plan;
		keep.store = true;

		if (t.kind == TrialKind::Free)
		{
			const double before = TotalPerFrame(t.base_cpu, t.base_cpu_frames);
			const double after = TotalPerFrame(t.cpu, t.cpu_frames);
			const double lb = Median(t.base_longest);
			const double la = Median(t.longest);
			const bool have = before > 0 && after > 0 && t.cpu.size() * 2 >= t.fps.size();
			const double fall = have ? 1.0 - after / before : 0.0;
			const double rise = la - lb;
			// The longest frame may rise by twice the baseline's own spread of it, as the frame-rate bar allows twice the
			// spread of the rate, and by longest_frame_slack_ms at least.
			const Summary ls = Summarize(t.base_longest);
			const double allowed = std::max(m_policy.longest_frame_slack_ms, m_policy.spread_factor * ls.spread * ls.median);
			// The same figures as processors kept busy, which can be read against the thread usage of the performance log.
			const std::string busy = fmt::format("{:.1f} -> {:.1f} processors busy", before * Median(t.base_fps) * 1e-3, after * Median(t.fps) * 1e-3);
			if (have && fall >= m_policy.cpu_bar && rise <= allowed && !t.late)
			{
				keep.before = before;
				keep.after = after;
				keep.bar = m_policy.cpu_bar;
				keep.longest_before = lb;
				keep.longest_after = la;
				keep.reason = fmt::format("kept: CPU {:.2f} -> {:.2f} ms per frame ({:+.1f}%, {}), longest frame {:.2f} -> {:.2f} ms",
					before, after, -fall * 100.0, busy, lb, la);
				if (HasSleep(t.plan))
					keep.sleep_counts = m_counts;
				m_last_reason = keep.reason;
				m_current = t.plan;
				m_trial.reset();
				m_state = State::Watching;
				ClearHistory();
				return keep;
			}
			// A look with no processor time measured says nothing: cancelled, as a look cut short is.
			if (!have)
				return UndoTrial(Forget::Cancelled, "trial cancelled: no processor time measured");
			std::string why;
			if (fall < m_policy.cpu_bar)
				why = fmt::format("undone: CPU {:.2f} -> {:.2f} ms per frame ({:+.1f}%, needs -{:.0f}%, {}), longest frame {:.2f} -> {:.2f} ms",
					before, after, -fall * 100.0, m_policy.cpu_bar * 100.0, busy, lb, la);
			else if (rise > allowed)
				why = fmt::format("undone for the longest frame: {:.2f} -> {:.2f} ms, over the {:.1f} ms allowed (CPU {:.2f} -> {:.2f} ms per frame, {:+.1f}%)",
					lb, la, allowed, before, after, -fall * 100.0);
			else
				why = fmt::format("undone for a late frame (CPU {:.2f} -> {:.2f} ms per frame, {:+.1f}%)", before, after, -fall * 100.0);
			// A look that missed is no verdict: not tried again this session, and counted for its set of sleeping waits, which
			// look_misses of them rule off as not helping.
			for (size_t g = 0; g < kWaitGroupCount; g++)
				m_missed[g] = m_missed[g] || t.plan.waits[g] != t.before.waits[g];
			SleepEntry& e = EntryFor(t.plan.waits);
			if (!OffBase())
				e.misses++;
			if (e.misses >= m_policy.look_misses)
				e.verdict = SleepVerdict::Off;
			why += e.verdict == SleepVerdict::Off ? fmt::format("; {} looks without the saving: not helping, not tried again", e.misses) :
			                                        fmt::format("; look {} of {} without the saving: tried again at the next boot", e.misses, m_policy.look_misses);
			ControllerAction a = UndoTrial(Forget::Session, std::move(why) + OffBaseNote());
			a.sleep_counts = m_counts;
			a.before = before;
			a.after = after;
			a.bar = m_policy.cpu_bar;
			a.longest_before = lb;
			a.longest_after = la;
			return a;
		}

		const Summary b = Summarize(t.base_fps);
		const Summary m = Summarize(t.fps);
		// A look wins when it clears the larger of structural_bar and twice its baseline's spread; from a baseline above
		// below_speed_pct, where there may not be the bar to gain, when it brings the game to full speed and the baseline
		// did not reach it over as many windows.
		const double bar = std::max(m_policy.structural_bar, m_policy.spread_factor * b.spread);
		const double gain = b.median > 0 ? m.median / b.median - 1.0 : 0.0;
		const double sb = Median(t.base_speed);
		const double sm = Median(t.speed);
		const bool win = t.to_full_speed ? (sm >= m_policy.full_speed_pct && sb < m_policy.full_speed_pct) : gain > bar;
		const bool no_gain = !win && gain <= m_policy.no_gain_share * bar;
		const std::string figures = t.to_full_speed ? fmt::format("{:.1f}% to {:.1f}% speed{}", sb, sm, win ? ", full speed" : ", not full speed") :
		                                              fmt::format("{:.2f} -> {:.2f} fps ({:+.1f}%, bar {:.1f}%)", b.median, m.median, gain * 100.0, bar * 100.0);
		const auto undo = [&](Forget forget, std::string reason) {
			ControllerAction a = UndoTrial(forget, std::move(reason));
			a.before = b.median;
			a.after = m.median;
			a.bar = bar;
			return a;
		};
		// The baseline after the undo closes the look's bracket (Watch).
		Bracket br;
		br.kind = t.kind;
		br.plan = t.plan;
		br.before_plan = t.before;
		br.before = b.median;
		br.trial = m.median;
		br.trial_speed = sm;
		br.bar = bar;
		br.win = win;
		br.no_gain = no_gain;
		br.gain = gain;
		br.look_bar = bar;
		br.to_full_speed = t.to_full_speed;

		if (!t.first_look && PlainLoss(t))
		{
			// A plain loss: a second look could not turn it into a gain. It is the verdict once the baseline after it holds.
			br.look = 1;
			br.plain = true;
			br.forget_for_good = LossOrSession() == Forget::Loss;
			br.note = OffBaseNote();
			ControllerAction a = undo(Forget::Nothing, fmt::format("the {} change measured {}: a plain loss on the first look, {:.1f} times its bar of {:.1f}%, "
															 "over {} of its {} windows; the verdict waits for the baseline after it",
														   TrialKindName(t.kind), figures, -gain / bar, bar * 100.0, t.fps.size(), t.measure));
			m_bracket = br;
			return a;
		}
		if (!t.first_look)
		{
			br.look = 1;
			ControllerAction a = undo(Forget::Nothing, fmt::format("the {} change measured {}: {} on the first look; a second look after a new baseline, "
															 "which also checks that the scene held",
														   TrialKindName(t.kind), figures, LookText(win, no_gain)));
			m_bracket = br;
			return a;
		}
		const Trial::Look first = *t.first_look;
		const std::string first_text = fmt::format(" and {} the first time", LookText(first.win, first.no_gain));
		// Kept on a win and a look that did not lose by more than its bar: two looks 16 s apart can land on either side of
		// a heavier stretch of the scene, and a tie there says the switch did not help then, not that it costs anything.
		// A first win the scene moved under is confirmed only by a second win: beside a tie it may be the move's own.
		if ((win || (first.win && !first.scene_moved)) && gain >= -bar && first.gain >= -first.bar)
		{
			keep.before = b.median;
			keep.after = m.median;
			keep.bar = t.to_full_speed ? 0.0 : bar;
			const char* looks = (win && first.win) ? "on two looks" : "on one look, and no loss on the other";
			keep.reason = t.to_full_speed ?
			                  fmt::format("kept the {} change: {:.1f}% to {:.1f}% speed, {}, {} the first time; full speed {}", TrialKindName(t.kind),
								  sb, sm, win ? "full speed" : "not full speed", LookText(first.win, first.no_gain), looks) :
			                  fmt::format("kept the {} change: {:.2f} -> {:.2f} fps ({:+.1f}%, bar {:.1f}%, {:+.1f}% against {:.1f}% the first time): a gain {}",
								  TrialKindName(t.kind), b.median, m.median, gain * 100.0, bar * 100.0, first.gain * 100.0, first.bar * 100.0, looks);
			return KeepStructural(std::move(keep));
		}
		// A loss, or no verdict: either way it waits for the baseline after this look.
		br.look = 2;
		br.first_win = first.win;
		br.first_no_gain = first.no_gain;
		br.forget_for_good = LossOrSession() == Forget::Loss;
		br.note = OffBaseNote();
		ControllerAction a = undo(Forget::Nothing, fmt::format("undid the {} change: {} on the second look{}; the verdict waits for the baseline after it",
													   TrialKindName(t.kind), figures, first_text));
		m_bracket = br;
		return a;
	}

	ControllerAction PlacementController::JudgeOnCpu()
	{
		// A look at the IOP thread off wins when the process's CPU per frame falls by cpu_bar, as a free look's must, and every
		// window it measured was at full speed without a late frame, as the door's were. Anything else is a loss. It has no
		// baseline after it: at full speed the frame rate cannot show the scene moving, and the game's own work per frame
		// (GuestLoad) guards each window instead.
		Trial& t = *m_trial;
		const double before = TotalPerFrame(t.base_cpu, t.base_cpu_frames);
		const double after = TotalPerFrame(t.cpu, t.cpu_frames);
		const bool have = before > 0 && after > 0 && t.cpu.size() * 2 >= t.fps.size();
		const double fall = have ? 1.0 - after / before : 0.0;
		const double slowest = t.speed.empty() ? 0.0 : *std::min_element(t.speed.begin(), t.speed.end());
		const bool held = !t.late && slowest >= m_policy.full_speed_pct;
		if (!have && held)
			return UndoTrial(Forget::Cancelled, "trial cancelled: no processor time measured");
		const bool win = held && fall >= m_policy.cpu_bar;
		const std::string figures = fmt::format("CPU {:.2f} -> {:.2f} ms per frame ({:+.1f}%, needs -{:.0f}%), {}", before, after, -fall * 100.0,
			m_policy.cpu_bar * 100.0, held ? std::string("full speed held") : t.late ? std::string("a late frame") : fmt::format("down to {:.1f}% speed", slowest));
		const auto undo = [&](Forget forget, std::string reason) {
			ControllerAction a = UndoTrial(forget, std::move(reason));
			a.before = before;
			a.after = after;
			a.bar = m_policy.cpu_bar;
			return a;
		};
		const auto loss = [&](const std::string& what) {
			const Forget forget = LossOrSession();
			if (forget == Forget::Loss)
				PoolErase(t.before, t.plan);
			else
				PoolLook(t.before, t.plan, std::nullopt);
			PairEnded();
			return undo(forget, fmt::format("{}: the IOP thread off measured {}{}", forget == Forget::Loss ? "remembered as not helping" : "given up for this session",
									what, OffBaseNote()));
		};
		if (!t.first_look)
		{
			if (PlainLoss(t))
				return loss(fmt::format("{}: a plain loss on the first look", figures));
			// The session counts for the switch (UndecidedSwitch), with no gain: its looks are judged on CPU, not frame rate.
			PoolLook(t.before, t.plan, std::nullopt);
			m_second_look = SecondLook{t.kind, t.plan, fall, m_policy.cpu_bar, false, win, !win};
			m_second_look->on_cpu = true;
			m_second_look->iop_work = t.iop_work;
			return undo(Forget::Nothing, fmt::format("the IOP thread off measured {}: {} on the first look; a second look at the next door", figures,
											 win ? "a win" : "a loss"));
		}
		const bool first_win = t.first_look->win;
		if (win && first_win)
		{
			ControllerAction keep;
			keep.kind = ControllerAction::Kind::Keep;
			keep.trial = t.kind;
			keep.plan = t.plan;
			keep.store = true;
			keep.before = before;
			keep.after = after;
			keep.bar = m_policy.cpu_bar;
			keep.reason = fmt::format("kept the IOP thread off: {}, and {:+.1f}% the first time", figures, -t.first_look->gain * 100.0);
			if (t.iop_work > 0)
				keep.iop_work = m_iop_work = t.iop_work;
			return KeepStructural(std::move(keep));
		}
		if (!win && !first_win)
			return loss(fmt::format("{} on the second look, and a loss the first time", figures));
		PairEnded();
		return undo(Forget::Cancelled, fmt::format("inconclusive: the IOP thread off measured {} on the second look, and {} the first time", figures,
										   first_win ? "a win" : "a loss"));
	}

	bool PlacementController::OffBase() const
	{
		return m_trial && (m_trial->base_lowered || m_trial->lowered);
	}

	PlacementController::Forget PlacementController::LossOrSession() const
	{
		return OffBase() ? Forget::Session : Forget::Loss;
	}

	std::string PlacementController::OffBaseNote() const
	{
		return OffBase() ? std::string("; measured with the EE cycle rate under the player's, so not remembered past this session") : std::string();
	}

	ControllerAction PlacementController::KeepStructural(ControllerAction keep)
	{
		// The plan the switch beat is a loss: trying it again would be the switch in reverse, which was just measured.
		keep.beaten = m_trial->before;
		PairEnded();
		m_rejected.push_back(m_trial->before);
		PoolErase(m_trial->before, m_trial->plan);
		m_last_reason = keep.reason;
		m_current = m_trial->plan;
		m_trial.reset();
		m_state = State::Watching;
		ClearHistory();
		return keep;
	}

	std::string PlacementController::DescribeJson() const
	{
		std::string rejected;
		for (const Plan& r : m_rejected)
			rejected += fmt::format("{}\"{}\"", rejected.empty() ? "" : ",", PlanText(r));
		std::string trial = "null";
		if (m_trial)
		{
			trial = fmt::format("{{\"kind\":\"{}\",\"plan\":\"{}\",\"settle_left\":{:.2f},\"baseline_fps\":{:.2f},\"baseline_cpu_ms\":{:.3f},"
								"\"measured\":{},\"fps\":{:.2f},\"cpu_ms\":{:.3f}}}",
				TrialKindName(m_trial->kind), PlanText(m_trial->plan), std::max(m_trial->settle_left, 0.0), Median(m_trial->base_fps),
				Median(m_trial->base_cpu), m_trial->fps.size(), Median(m_trial->fps), Median(m_trial->cpu));
		}
		return fmt::format("{{\"state\":\"{}\",\"clock_s\":{:.1f},\"plan\":\"{}\",\"trial\":{},\"baseline_fps\":{:.2f},\"baseline_cpu_ms\":{:.3f},"
						   "\"slow_streak\":{},\"headroom_streak\":{},\"bracket\":{},\"iop_rule\":{},\"turn\":{},\"turn_left_s\":{:.1f},\"rejected\":[{}],\"last\":\"{}\"}}",
			StateName(m_state), m_clock, PlanText(m_current), trial, Median(m_hist_fps), Median(m_hist_cpu), m_slow_streak,
			m_headroom_streak, m_bracket ? "true" : "false", m_iop_rule ? "true" : "false", HasTurn() ? "true" : "false", m_turn_left, rejected, m_last_reason);
	}
} // namespace Placement
