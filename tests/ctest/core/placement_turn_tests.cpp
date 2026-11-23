// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Who goes first on a slow game: the thread placement controller, the EE cycle-rate governor and auto-tune, run
// together the way the runtime wires them (PlacementRuntime, EECycleRateSampler, AutoTuneApplier). Each controller is
// pure; the rig below plays the VM between them: it applies what each asks for and tells the others what the
// runtime tells them.

#include <gtest/gtest.h>

#include "AutoTune/AutoTuneController.h"
#include "EECycleRateController.h"
#include "Placement/HostView.h"
#include "Placement/PlacementApplier.h"
#include "Placement/Placement.h"
#include "Placement/PlacementController.h"

#include <algorithm>
#include <string>
#include <vector>

using namespace Placement;

namespace
{
	using Kind = ControllerAction::Kind;

	// MQ65: 4 A53 (cpu0-3), 4 A73 (cpu4-7).
	const std::vector<u32> kMq65 = {611, 611, 611, 611, 1024, 1024, 1024, 1024};

	double At(double ms_per_s, double fps) { return ms_per_s / 1000.0 / fps; }

	// The runtime's rules between the three, as PlacementRuntime::OnVSync, EECycleRateSampler::CloseWindow and
	// AutoTune::OnVSync apply them.
	bool AutoTuneMeasuring(const AutoTuneController& at)
	{
		return at.Measuring();
	}

	// A game at 80% speed with its EE thread full (God of War II's shape on the MQ65: EE 95% of the frame). The IOP
	// thread is worth +12%; each step the governor takes down the EE cycle rate is worth +8%. Below 95% the EE misses
	// its deadline on 40% of its frames.
	struct Game
	{
		HostView host = MakeHostView(std::nullopt, kMq65, 8);
		Limits limits{};
		PlacementController placement;
		EECycleRateController governor;
		AutoTuneController autotune;

		bool autotune_on = false;
		bool governor_on = false; // DynamicEECycleRate
		/// Auto-tune's record says the governor did not help this game: it has no lever to try.
		bool governor_rejected = false;
		s8 rate = 0; // the EE cycle rate in effect; the player's is 0
		Plan in_effect;
		double clock = 0;

		bool placement_disturbed = false;
		/// The debug socket holds the placement controller.
		bool debug_hold = false;
		bool autotune_disturbed = false;

		struct Event
		{
			double t;
			std::string what;
		};
		std::vector<Event> log;
		/// Windows in which the governor moved the rate while a placement trial or its baseline was running.
		int rate_moves_in_placement = 0;

		Game()
		{
			in_effect = StandingLayout(host, Limits{Choice::Off, Choice::Off, Choice::On});
			placement.Begin(in_effect, {});
			governor.Reset(0);
		}

		double Speed() const
		{
			const double fps = 47.95 * (in_effect.iop_thread ? 1.12 : 1.0) * (1.0 + 0.08 * -rate);
			return fps / 59.94 * 100.0;
		}

		void Note(const std::string& what) { log.push_back({clock, what}); }

		// Settings applied that change the CPU configuration: the governor starts over at the player's rate.
		void CpuSettingsApplied()
		{
			rate = 0;
			governor.Reset(0);
		}

		void PlacementApplies(const Plan& plan)
		{
			const bool cpu = plan.iop_thread != in_effect.iop_thread || plan.vu1_thread != in_effect.vu1_thread;
			const bool structural = PlacementController::StructuralDistance(plan, in_effect) != 0;
			in_effect = plan;
			// A structural change goes through ApplySettings, and the IOP or VU1 thread resets the governor with the EE's
			// code caches. A mask, wait or prime change leaves it alone. Auto-tune is told either way.
			(void)structural;
			if (cpu)
				CpuSettingsApplied();
			autotune_disturbed = true;
		}

		void AutoTuneApplies(bool governor_now)
		{
			const bool changed = governor_now != governor_on;
			governor_on = governor_now;
			if (changed)
				CpuSettingsApplied();
			placement_disturbed = true;
		}

		void Step()
		{
			clock += 0.5;
			const double speed = Speed();
			const bool slow = speed < 95.0;

			// The governor's window: half a second of the game's time is longer on the wall below full speed, but one
			// window a step is close enough here.
			if (governor_on)
			{
				EECycleRateWindowSample s;
				s.valid = true;
				s.frames = 30;
				s.target_seconds = 0.5 * speed / 100.0;
				s.p90_active_ratio = static_cast<float>(100.0 / speed);
				s.late_ratio = slow ? 0.4f : 0.0f;
				s.own_time_ratio = 0.9f;
				s.cpu_time_ratio = 1.0f;
				s.blocked_ratio = 0.05f;
				EECycleRateEligibility e;
				e.enabled = true;
				e.eligible = true;
				e.baseline = 0;
				e.trial_in_flight = placement.Busy() || (autotune_on && autotune.TrialActive());
				e.others_first = !placement.DoneTrying() || (autotune_on && !autotune.LeavesTheRateToTheGovernor());
				// A placement trial, or the windows of its turn, which are its baselines.
				const bool in_placement = placement.GetState() == PlacementController::State::Trial || placement.HasTurn();
				const EECycleRateDecision d = governor.Update(s, e);
				if (d != EECycleRateDecision::None)
				{
					rate = governor.GetEffective();
					Note("governor: rate " + std::to_string(rate));
					rate_moves_in_placement += in_placement;
				}
			}

			if (autotune_on)
			{
				if (autotune_disturbed)
				{
					if (std::optional<AutoTuneAction> a = autotune.OnDisturbance(AutoTuneDisturbance::SettingsChange); a && a->kind == AutoTuneAction::Kind::Revert)
						AutoTuneApplies(false);
					autotune_disturbed = false;
				}
				AutoTuneWindow w;
				w.usable = !placement.Busy();
				w.seconds = 0.5;
				w.speed_pct = speed;
				w.late_frame_ratio = slow ? 0.3 : 0.0;
				w.ee_pct = 99.0;
				w.mtgs_pct = 71.0;
				w.ee_ms = 19.0;
				w.mtgs_ms = 14.0;
				w.ee_wait_gs_ratio = 0.05;
				w.ee_wait_vu1_ratio = 0.02;
				w.ee_wait_iop_ratio = 0.0;
				AutoTuneLeverState st;
				st.ee_governor_on = governor_on;
				st.ee_governor_eligible = true;
				st.placement_first = placement.HasTurn();
				st.placement_done = placement.DoneTrying();
				if (governor_rejected)
					st.rejected.push_back({AutoTuneLever::EeGovernor, 1.0});
				const AutoTuneAction a = autotune.OnWindow(w, st);
				if (a.kind == AutoTuneAction::Kind::StartTrial && a.lever == AutoTuneLever::EeGovernor)
				{
					Note("auto-tune: trying the governor");
					AutoTuneApplies(true);
				}
				else if (a.kind == AutoTuneAction::Kind::Revert && a.lever == AutoTuneLever::EeGovernor)
				{
					Note("auto-tune: governor undone");
					AutoTuneApplies(false);
				}
				else if (a.kind == AutoTuneAction::Kind::Keep)
				{
					Note("auto-tune: governor kept");
					placement_disturbed = true;
				}
			}

			if (placement_disturbed)
			{
				if (std::optional<ControllerAction> a = placement.OnDisturbance(Disturbance::SettingsChange))
					PlacementApplies(a->plan);
				placement_disturbed = false;
			}
			Demand d;
			const double fps = speed * 59.94 / 100.0;
			d[Thread::EE].work = At(950, fps);
			d[Thread::GSFront].work = At(710, fps);
			d[Thread::VU1].work = At(700, fps);
			d[Thread::IOP].work = At(120, fps);
			d.ee_wait_share_gs = 0.05;
			d.frame_seconds = 1.0 / fps;
			d.budget_seconds = 1.0 / 59.94;
			ControllerWindow w;
			w.usable = true;
			w.seconds = 0.5;
			w.speed_pct = speed;
			w.fps = fps;
			w.cpu_ms_per_frame = 40.0;
			w.longest_frame_ms = 1000.0 / fps;
			w.demand = d;
			ControllerContext ctx;
			ctx.host = host;
			ctx.limits = limits;
			ctx.in_effect = in_effect;
			ctx.waits_settable = true;
			ctx.held = debug_hold || (autotune_on && AutoTuneMeasuring(autotune));
			const ControllerAction a = placement.OnWindow(w, ctx);
			if (a.kind != Kind::None)
				Note("placement: " + a.reason);
			if (a.kind == Kind::StartTrial || a.kind == Kind::Undo || a.kind == Kind::Prime)
				PlacementApplies(a.plan);
		}

		void Run(double seconds)
		{
			for (double t = 0; t < seconds - 1e-9; t += 0.5)
				Step();
		}

		std::string Log() const
		{
			std::string out;
			for (const Event& e : log)
				out += std::to_string(e.t) + " " + e.what + "\n";
			return out;
		}

		bool IopTrialJudged() const
		{
			for (const Event& e : log)
			{
				if (e.what.find("placement: kept the structural change") == 0 && in_effect.iop_thread)
					return true;
				if (e.what.find("placement: undid the structural change") == 0 && e.what.find("the IOP thread on") != std::string::npos)
					return true;
			}
			return false;
		}
	};
} // namespace

TEST(PlacementTurn, WithTheGovernorOnAnOverloadedGameTheIopThreadIsTriedFirst)
{
	// A second boot of a game whose record has the governor on (auto-tune kept it), and nothing stored for placement.
	Game g;
	g.governor_on = true;
	g.Run(120.0);
	EXPECT_TRUE(g.IopTrialJudged()) << g.Log();
	EXPECT_TRUE(g.in_effect.iop_thread) << g.Log();
	EXPECT_EQ(g.rate_moves_in_placement, 0) << g.Log();
	EXPECT_LT(g.rate, 0) << "with every switch tried, the governor acts as before\n" << g.Log();
}

TEST(PlacementTurn, WithAutoTuneOnTheIopThreadIsTriedBeforeTheGovernor)
{
	// A first boot with auto-tune on: nothing stored, the governor off until auto-tune tries it.
	Game g;
	g.autotune_on = true;
	g.Run(180.0);
	EXPECT_TRUE(g.IopTrialJudged()) << g.Log();
	EXPECT_TRUE(g.in_effect.iop_thread) << g.Log();
	EXPECT_EQ(g.rate_moves_in_placement, 0) << g.Log();
	EXPECT_TRUE(g.governor_on) << "then auto-tune tries the governor, and keeps it\n" << g.Log();
	EXPECT_LT(g.rate, 0) << g.Log();
}

TEST(PlacementTurn, AutoTuneWatchingDoesNotCancelAPlacementTrialBySettlingAfterIt)
{
	// Auto-tune on with nothing left to try for an EE-bound game: it watches. A placement trial is a settings change to
	// it, and the windows after it are a settle of someone else's change, not a measurement of its own.
	Game g;
	g.autotune_on = true;
	g.governor_rejected = true;
	g.Run(120.0);
	EXPECT_TRUE(g.IopTrialJudged()) << g.Log();
	EXPECT_TRUE(g.in_effect.iop_thread) << g.Log();
	EXPECT_EQ(g.log.end(), std::find_if(g.log.begin(), g.log.end(), [](const Game::Event& e) {
		return e.what.find("another tuner is measuring") != std::string::npos;
	})) << g.Log();
}

TEST(PlacementTurn, ARateTheGovernorLoweredIsGivenBackBeforeTheBaseline)
{
	// No switch may be tried at first (the player forced all three), so the governor lowers the rate. Then a switch
	// becomes free (a new layout, the player's Auto): the governor gives the rate back before placement takes its
	// baseline, so the switch is measured at the player's rate, where a later boot starts.
	Game g;
	g.governor_on = true;
	g.limits = Limits{Choice::Off, Choice::Off, Choice::On};
	g.Run(30.0);
	ASSERT_LT(g.rate, 0) << g.Log();
	g.limits = {};
	g.placement.Begin(g.in_effect, {});
	g.log.clear();
	g.Run(20.0);
	ASSERT_FALSE(g.log.empty());
	EXPECT_EQ(g.log.front().what, "governor: rate 0") << g.Log();
	const auto trial = std::find_if(g.log.begin(), g.log.end(), [](const Game::Event& e) { return e.what.find("placement: trying") == 0; });
	ASSERT_NE(trial, g.log.end()) << g.Log();
	EXPECT_NE(trial->what.find("IOP thread on"), std::string::npos) << g.Log();
	EXPECT_LE(g.rate_moves_in_placement, 1) << "the give-back only\n" << g.Log();
}

TEST(PlacementTurn, TheTurnIsBounded)
{
	// The placement controller is held all along (the debug socket), so its switches stay untried. It keeps the
	// governor waiting for TurnSeconds of play, and no longer: then it is done trying for this session.
	Game g;
	g.governor_on = true;
	g.debug_hold = true;
	const double turn = TurnSeconds(g.placement.GetPolicy());
	g.Run(turn + 20.0);
	const auto step = std::find_if(g.log.begin(), g.log.end(), [](const Game::Event& e) { return e.what == "governor: rate -1"; });
	ASSERT_NE(step, g.log.end()) << g.Log();
	EXPECT_GE(step->t, turn) << g.Log();
	// Then the governor's own sustained overload: 10 windows of 0.4 s of game time each at 80% speed.
	EXPECT_LE(step->t, turn + 10.0) << g.Log();
	EXPECT_FALSE(g.placement.HasTurn());
}

TEST(PlacementTurn, TheGovernorWaitsForPlacementAndAutoTuneAndHoldsNeither)
{
	// The owner's rule: the cycle rate is the last resort. With auto-tune on and the governor already on (its per-game
	// key), the rate stays at the player's until placement has tried its switches and auto-tune has nothing left;
	// neither of them is cancelled or held by the governor on the way.
	Game g;
	g.autotune_on = true;
	g.governor_on = true;
	double first_rate_move = -1;
	double placement_done = -1;
	double autotune_done = -1;
	for (double t = 0; t < 240.0; t += 0.5)
	{
		const s8 before = g.rate;
		g.Step();
		if (placement_done < 0 && g.placement.DoneTrying())
			placement_done = g.clock;
		if (autotune_done < 0 && g.autotune.LeavesTheRateToTheGovernor())
			autotune_done = g.clock;
		if (first_rate_move < 0 && g.rate != before)
			first_rate_move = g.clock;
	}
	EXPECT_TRUE(g.in_effect.iop_thread) << g.Log();
	ASSERT_GT(first_rate_move, 0) << "the governor acts in the end\n" << g.Log();
	EXPECT_GT(first_rate_move, placement_done) << g.Log();
	EXPECT_GT(first_rate_move, autotune_done) << g.Log();
	for (const Game::Event& e : g.log)
		EXPECT_EQ(e.what.find("another tuner is measuring"), std::string::npos) << g.Log();
}

namespace
{
	// NFS Hot Pursuit 2 on the MQ65, first boot with auto-tune on: 67% speed, the EE thread 66% of the frame, the GS
	// thread 84%, nothing stored. The GS split costs 3%, the IOP thread gains 6%, and the download mode Asynchronous
	// takes the game to full speed: the GS thread waits for a readback once a frame until then.
	struct Nfs
	{
		HostView host = MakeHostView(std::nullopt, kMq65, 8);
		PlacementController placement;
		AutoTuneController autotune;
		Plan in_effect;
		int download = AutoTuneDownloadMode::Accurate;
		std::vector<AutoTuneRejection> rejected;
		double clock = 0;
		double lever_at = -1;
		bool placement_disturbed = false;
		bool structure_changed = false;

		Nfs()
		{
			in_effect = StandingLayout(host, {});
			placement.Begin(in_effect, {});
		}

		double Fps() const
		{
			if (download != AutoTuneDownloadMode::Accurate)
				return 59.94;
			return 40.4 * (in_effect.gs_split ? 0.97 : 1.0) * (in_effect.iop_thread ? 1.06 : 1.0);
		}

		void Step()
		{
			clock += 0.5;
			const double fps = Fps();
			const double speed = fps / 59.94 * 100.0;

			if (structure_changed)
			{
				if (std::optional<AutoTuneAction> a = autotune.OnDisturbance(AutoTuneDisturbance::StructureChange); a && a->kind == AutoTuneAction::Kind::Revert)
				{
					download = AutoTuneDownloadMode::Accurate;
					placement_disturbed = true;
				}
				structure_changed = false;
			}
			AutoTuneWindow aw;
			aw.usable = !placement.Busy();
			aw.seconds = 0.5;
			aw.speed_pct = speed;
			aw.late_frame_ratio = speed < 95.0 ? 0.9 : 0.0;
			aw.ee_pct = in_effect.iop_thread ? 56.5 : 66.5;
			aw.mtgs_pct = 84.0;
			aw.mtvu_pct = 37.0;
			aw.gpu_pct = 37.0;
			aw.has_gpu_timer = true;
			aw.ee_ms = 16.0;
			aw.mtgs_ms = 20.4;
			aw.gpu_ms = 18.0;
			aw.ee_wait_gs_ratio = in_effect.iop_thread ? 0.29 : 0.15;
			aw.ee_wait_vu1_ratio = 0.0;
			aw.ee_wait_iop_ratio = 0.0;
			aw.gpu_waits_per_frame = download == AutoTuneDownloadMode::Accurate ? 1.0 : 0.0;
			AutoTuneLeverState st;
			st.download_mode = download;
			st.rejected = rejected;
			st.placement_first = placement.HasTurn();
			st.placement_done = placement.DoneTrying();
			const AutoTuneAction a = autotune.OnWindow(aw, st);
			if (a.kind == AutoTuneAction::Kind::StartTrial && a.lever == AutoTuneLever::DownloadMode)
			{
				if (lever_at < 0)
					lever_at = clock;
				download = static_cast<int>(a.value);
				placement_disturbed = true;
			}
			else if (a.kind == AutoTuneAction::Kind::Revert && a.lever == AutoTuneLever::DownloadMode)
			{
				download = AutoTuneDownloadMode::Accurate;
				if (a.measured)
					rejected.push_back({a.lever, a.value});
				placement_disturbed = true;
			}

			if (placement_disturbed)
			{
				if (std::optional<ControllerAction> pa = placement.OnDisturbance(Disturbance::SettingsChange))
					in_effect = pa->plan;
				placement_disturbed = false;
			}
			Demand d;
			d[Thread::EE].work = 0.66 / fps * (in_effect.iop_thread ? 0.85 : 1.0);
			d[Thread::GSFront].work = 0.84 / fps;
			d[Thread::VU1].work = 0.37 / fps;
			d[Thread::IOP].work = in_effect.iop_thread ? 0.10 / fps : 0.0;
			d.ee_wait_share_gs = 0.15;
			d.frame_seconds = 1.0 / fps;
			d.budget_seconds = 1.0 / 59.94;
			ControllerWindow w;
			w.usable = true;
			w.seconds = 0.5;
			w.speed_pct = speed;
			w.fps = fps;
			w.cpu_ms_per_frame = 40.0;
			w.longest_frame_ms = 1000.0 / fps;
			w.demand = d;
			ControllerContext ctx;
			ctx.host = host;
			ctx.in_effect = in_effect;
			ctx.waits_settable = true;
			ctx.held = autotune.Measuring();
			ctx.lever_tuner = true;
			ctx.lever_diagnoses = autotune.Diagnoses();
			const ControllerAction pa = placement.OnWindow(w, ctx);
			if (pa.kind == Kind::StartTrial || pa.kind == Kind::Undo || pa.kind == Kind::Keep)
			{
				structure_changed = PlacementController::StructuralDistance(pa.plan, in_effect) != 0;
				in_effect = pa.plan;
			}
		}
	};
} // namespace

TEST(PlacementTurn, NfsHotPursuit2GetsItsDownloadModeAfterThePairInFront)
{
	// The ROCKNIX check had this lever at 137 and 183 s (master: 15 to 38 s). Now the GS thread's wait on the GPU names
	// the stall with the IOP thread off, and auto-tune's turn comes after the first pair of looks.
	Nfs g;
	for (double t = 0; t < 120.0 && g.lever_at < 0; t += 0.5)
		g.Step();
	// The split's pair has its verdict at 40 s; auto-tune's four bad windows and four of baseline follow: 44 s.
	ASSERT_GT(g.lever_at, 0);
	EXPECT_NEAR(g.lever_at, 44.0, 1.0);
}
