// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The placement controller (pcsx2/Placement/PlacementController.h), by replaying scripted windows. Nothing here
// touches a thread or the VM: the controller has no clock, so a test is a list of windows and the actions that
// come back.

#include <gtest/gtest.h>

#include "Placement/HostView.h"
#include "Placement/Placement.h"
#include "Placement/PlacementController.h"
#include "Placement/PlacementRuntime.h"
#include "Placement/PlacementStore.h"
#include "GameDatabase.h"

#include "common/MemorySettingsInterface.h"
#include "fmt/format.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>
#include <optional>
#include <tuple>
#include <vector>

using namespace Placement;

namespace
{
	using Kind = ControllerAction::Kind;
	constexpr size_t Idx(Thread t) { return static_cast<size_t>(t); }

	// SD865: 4 A55 (cpu0-3), 3 A77 (cpu4-6), the A77 prime (cpu7). Two classes: 0xF0, then 0x0F.
	const std::vector<u32> kSd865 = {284, 284, 284, 284, 871, 871, 871, 1024};
	// Retroid Duo: 3 A520 (cpu0-2, an estimate), 4 A720 (cpu3-6) and the A720 prime (cpu7) as read off the device. Two
	// classes: 0xF8, then 0x07.
	const std::vector<u32> kDuo = {280, 280, 280, 854, 854, 854, 854, 1024};

	HostView View(const std::vector<u32>& capacity, std::optional<u64> bound = std::nullopt)
	{
		return MakeHostView(bound, capacity, static_cast<u32>(capacity.size()));
	}

	Limits Fixed(bool iop, bool split, bool vu1)
	{
		const auto c = [](bool on) { return on ? Choice::On : Choice::Off; };
		return {c(iop), c(split), c(vu1)};
	}

	// A slow game whose GS thread is saturated (27 ms of the fastest core in a 30 ms frame) and whose EE needs 8.
	Demand SlowGsDemand()
	{
		Demand d;
		d[Thread::EE].work = 0.008;
		d[Thread::GSFront].work = 0.027;
		d[Thread::VU1].work = 0.004;
		d.ee_wait_share_gs = 0.3;
		d.frame_seconds = 0.030;
		d.budget_seconds = 1.0 / 59.94;
		return d;
	}

	// A light game at full speed.
	Demand LightDemand()
	{
		Demand d;
		d[Thread::EE].work = 0.004;
		d[Thread::GSFront].work = 0.003;
		d[Thread::VU1].work = 0.002;
		// The rest of the frame mostly in spinning waits: 4 to 8 ms per thread, against 40 ms of process CPU.
		d[Thread::EE].spin[static_cast<size_t>(WaitGroup::FrameLimiter)] = 0.008;
		d[Thread::GSFront].spin[static_cast<size_t>(WaitGroup::GSForWork)] = 0.006;
		d[Thread::VU1].spin[static_cast<size_t>(WaitGroup::VU1ForWork)] = 0.004;
		d.frame_seconds = 1.0 / 59.94;
		d.budget_seconds = 1.0 / 59.94;
		return d;
	}

	// The same game with the limiter not spinning: only the waits for work are offered, each on a look.
	Demand LookedDemand()
	{
		Demand d = LightDemand();
		d[Thread::EE].spin[static_cast<size_t>(WaitGroup::FrameLimiter)] = 0;
		return d;
	}

	struct Rig
	{
		HostView host = View(kSd865);
		Limits limits = Fixed(false, false, true);
		PlacementController ctl;
		Plan in_effect;
		bool held = false;
		bool waits = true;
		/// The IOP thread is Auto's and the game database starts it on.
		bool iop_database_start = false;
		/// Auto-tune runs, and how many diagnoses it has made.
		bool lever_tuner = false;
		uint32_t diagnoses = 0;
		/// The EE cycle rate is under the player's in the next window.
		std::function<bool()> rate_lowered = [] { return false; };
		/// The limiter holds the game at real time (false: no limit, a turbo target, fast-forward).
		bool paced = true;
		std::vector<ControllerAction> log;
		/// The sleep counts the controller last handed out.
		std::optional<SleepCounts> counts;
		/// The record's switches without a verdict: given to Begin, and kept as the actions write them.
		std::vector<UndecidedSwitch> pool;
		/// The IOP's work the record stores with a kept IOP-off: given to Begin.
		std::optional<double> iop_work;
		/// What the game measures under the plan in effect.
		std::function<double(const Plan&)> fps_of = [](const Plan&) { return 36.0; };
		std::function<double(const Plan&)> cpu_of = [](const Plan&) { return 40.0; };
		/// Whether the window's processor time per frame is measured.
		std::function<bool(const Plan&)> cpu_known = [](const Plan&) { return true; };
		std::function<bool(const Plan&)> late_of = [](const Plan&) { return false; };
		/// The renderer's pipeline stall in the window, ms; called after fps_of for the same window.
		std::function<double()> stall_of = [] { return 0.0; };
		/// The longest frame in the window, ms; empty: the mean frame.
		std::function<double(const Plan&)> longest_of;
		/// The game's own work per frame in the window; empty: not counted.
		std::function<std::optional<GuestLoad>(const Plan&)> guest_of;
		/// How late each wait group's sleeping waits ran again in the window; empty: on time.
		std::function<std::array<Oversleep, kWaitGroupCount>(const Plan&)> overslept_of;
		Demand demand = SlowGsDemand();

		void Begin(const Plan& plan, std::vector<Plan> rejected = {})
		{
			in_effect = plan;
			ctl.Begin(plan, std::move(rejected), {}, pool, iop_work);
		}

		ControllerWindow Window() const
		{
			ControllerWindow w;
			w.usable = true;
			w.paced = paced;
			w.seconds = 0.5;
			w.fps = fps_of(in_effect);
			w.speed_pct = w.fps / 59.94 * 100.0;
			w.late = late_of(in_effect);
			w.compile_stall_ms = stall_of();
			w.longest_frame_ms = longest_of ? longest_of(in_effect) : 1000.0 / w.fps;
			if (cpu_known(in_effect))
				w.cpu_ms_per_frame = cpu_of(in_effect);
			w.demand = demand;
			w.ee_rate_lowered = rate_lowered();
			if (guest_of)
				w.guest = guest_of(in_effect);
			w.overslept = overslept_of ? overslept_of(in_effect) : std::array<Oversleep, kWaitGroupCount>{};
			return w;
		}

		ControllerAction Feed()
		{
			ControllerContext ctx;
			ctx.host = host;
			ctx.limits = limits;
			ctx.in_effect = in_effect;
			ctx.waits_settable = waits;
			ctx.iop_database_start = iop_database_start;
			ctx.held = held;
			ctx.lever_tuner = lever_tuner;
			ctx.lever_diagnoses = diagnoses;
			const ControllerAction a = ctl.OnWindow(Window(), ctx);
			Carry(a);
			return a;
		}

		void Carry(const ControllerAction& a)
		{
			if (a.kind == Kind::StartTrial || a.kind == Kind::Undo || a.kind == Kind::Prime || a.kind == Kind::Keep)
				in_effect = a.plan;
			for (const UndecidedWrite& w : a.undecided)
			{
				pool.erase(std::remove_if(pool.begin(), pool.end(), [&](const UndecidedSwitch& u) { return u.thread == w.entry.thread; }), pool.end());
				if (!w.erase)
					pool.push_back(w.entry);
			}
			if (a.sleep_counts)
				counts = a.sleep_counts;
			if (a.kind != Kind::None)
				log.push_back(a);
		}

		// Feeds `seconds` of windows; the first action that came back, or None.
		ControllerAction FeedFor(double seconds)
		{
			ControllerAction first;
			for (double t = 0; t < seconds - 1e-9; t += 0.5)
			{
				const ControllerAction a = Feed();
				if (first.kind == Kind::None && a.kind != Kind::None)
					first = a;
			}
			return first;
		}

		// Feeds until a switch's verdict: kept, remembered as a loss (now or once a bracket holds), or no verdict (two
		// looks that disagree, a void look). That action, or None.
		ControllerAction FeedUntilVerdict(double max_seconds = 120.0)
		{
			for (double t = 0; t < max_seconds - 1e-9; t += 0.5)
			{
				const ControllerAction a = Feed();
				if (a.kind == Kind::Keep || a.kind == Kind::Remember || (a.kind == Kind::Undo && a.remembered) ||
					a.reason.find("inconclusive") != std::string::npos || a.reason.find("is void") != std::string::npos)
					return a;
			}
			return {};
		}

		ControllerAction FeedUntilAction(double max_seconds = 60.0)
		{
			for (double t = 0; t < max_seconds - 1e-9; t += 0.5)
			{
				const ControllerAction a = Feed();
				if (a.kind != Kind::None)
					return a;
			}
			return {};
		}

		size_t Count(Kind kind, std::optional<TrialKind> trial = std::nullopt) const
		{
			size_t n = 0;
			for (const ControllerAction& a : log)
				n += a.kind == kind && (!trial || a.trial == *trial);
			return n;
		}
	};

	bool GsOnFastCores(const Plan& p)
	{
		return p.Mask(Thread::GSFront) == 0xF0;
	}

	/// The counts' entry for `plan`'s sleeping waits; null where there is none.
	const SleepEntry* EntryOf(const SleepCounts& c, const Plan& plan)
	{
		for (const SleepEntry& e : c.sleeps)
		{
			if (e.waits == plan.waits)
				return &e;
		}
		return nullptr;
	}
} // namespace

namespace
{
	// A slow game on the standing layout whose structural trials all gain 8%. `base(k)` is the frame rate of window k
	// (counted from Begin, 12 windows of boot settle first) under the standing layout.
	struct NoisyStart
	{
		Rig rig;
		Plan standing;
		int k = 0;

		explicit NoisyStart(std::function<double(int)> base)
		{
			rig.limits = {};
			standing = StandingLayout(rig.host, rig.limits);
			rig.fps_of = [this, base](const Plan& p) {
				const double f = base(k++);
				return PlacementController::StructuralDistance(p, standing) ? 43.2 : f;
			};
			rig.Begin(standing);
		}

		// Feeds until an action or a None that says something; the reasons of the Nones on the way go to `notes`.
		ControllerAction Next(std::vector<std::string>* notes = nullptr, double max_seconds = 60.0)
		{
			for (double t = 0; t < max_seconds - 1e-9; t += 0.5)
			{
				const ControllerAction a = rig.Feed();
				if (a.kind != Kind::None)
					return a;
				if (!a.reason.empty() && notes)
					notes->push_back(a.reason);
			}
			return {};
		}
	};
} // namespace

TEST(PlacementController, WindowsWithARendererStallAreNotInTheBaseline)
{
	// NFS HP2 and Shadow of the Colossus on the MQ65, first boot of a build: the renderer compiled pipelines for 6 to 8 s
	// after the state load, past the boot's settle, and the windows of those stalls (frames of 105 to 170 ms, 48 to 53%
	// speed against 66%) made the baseline's spread and bars of 12.7% and 23.4%. A window with a stall, and the one after
	// it, are not the plan's: the baseline is the clean windows, and the bar is the nominal 3%.
	NoisyStart s([](int k) {
		static const double after_settle[] = {28.8, 44.0, 30.0, 42.0};
		return (k >= 12 && k < 16) ? after_settle[k - 12] : 40.0;
	});
	s.rig.stall_of = [&] { return (s.k == 13 || s.k == 15) ? 120.0 : 0.0; }; // windows 12 and 14

	const ControllerAction start = s.Next();
	ASSERT_EQ(start.kind, Kind::StartTrial);
	EXPECT_EQ(start.trial, TrialKind::Structural);
	EXPECT_DOUBLE_EQ(start.before, 40.0) << "the baseline holds no stalled window";
	EXPECT_NE(start.reason.find("after a break"), std::string::npos) << "the boot's door stays open past the stalls";

	const ControllerAction look = s.Next();
	ASSERT_EQ(look.kind, Kind::Undo) << look.reason;
	EXPECT_FALSE(look.remembered) << "a second look";
	EXPECT_DOUBLE_EQ(look.bar, s.rig.ctl.GetPolicy().structural_bar);
	ASSERT_EQ(s.Next().kind, Kind::StartTrial);
	const ControllerAction keep = s.Next();
	ASSERT_EQ(keep.kind, Kind::Keep) << keep.reason;
}

TEST(PlacementController, AStallDuringATrialIsNotMeasuredAndManyCancelIt)
{
	NoisyStart s([](int) { return 40.0; });
	const ControllerAction start = s.Next();
	ASSERT_EQ(start.kind, Kind::StartTrial);
	// Past the trial's settle every window stalls: nothing is measured, and after as many skipped windows as a trial
	// measures it is cancelled, not remembered.
	s.rig.stall_of = [] { return 120.0; };
	const ControllerAction undo = s.Next();
	ASSERT_EQ(undo.kind, Kind::Undo);
	EXPECT_FALSE(undo.remembered);
	EXPECT_TRUE(s.rig.ctl.Rejected().empty());
}

TEST(PlacementController, ANoisyBaselineIsDoubledOnceAndTheTrialWithIt)
{
	// Two windows of real noise right after the settle (a scene change, no stall): over four windows the bar would be
	// 31%, which no switch can clear. Over eight it is calm again; the trial is measured over eight windows too.
	NoisyStart s([](int k) { return k == 12 ? 31.7 : k == 13 ? 48.3 : 40.0; });
	const ControllerAction start = s.Next();
	ASSERT_EQ(start.kind, Kind::StartTrial);
	EXPECT_EQ(s.k, 20) << "12 windows of settle, then a baseline of 8";

	const ControllerPolicy& policy = s.rig.ctl.GetPolicy();
	const int settle = static_cast<int>(policy.settle_heavy_seconds / 0.5);
	const int measure = static_cast<int>(2 * policy.measure_windows);
	const ControllerAction look = s.Next();
	ASSERT_EQ(look.kind, Kind::Undo) << look.reason;
	EXPECT_FALSE(look.remembered) << "a second look";
	EXPECT_EQ(s.k, 20 + settle + measure);
	EXPECT_DOUBLE_EQ(look.bar, policy.structural_bar);
}

TEST(PlacementController, ABaselineTooNoisyEvenDoubledSkipsTheTrialAndRemembersNothing)
{
	// A scene whose frame rate swings 12% window to window: no trial is run against it and nothing is stored, so a calmer
	// scene can try it.
	bool calm = false;
	NoisyStart s([&](int k) { return calm ? 40.0 : (k % 2 ? 44.8 : 35.2); });
	std::vector<std::string> notes;
	EXPECT_EQ(s.Next(&notes, 60.0).kind, Kind::None);
	EXPECT_EQ(s.rig.Count(Kind::StartTrial), 0u);
	EXPECT_TRUE(s.rig.ctl.Rejected().empty());
	ASSERT_FALSE(notes.empty());
	EXPECT_NE(notes.front().find("not tried"), std::string::npos) << notes.front();

	calm = true;
	const ControllerAction start = s.Next();
	ASSERT_EQ(start.kind, Kind::StartTrial);
	EXPECT_EQ(start.trial, TrialKind::Structural);
}


TEST(PlacementController, TheBarRisesWithTheBaselinesOwnSpread)
{
	// A baseline that wanders by about 1.5% between windows needs a gain over 4.4% to count, not the 3% of a calm one.
	// +4% twice is under that bar but well over a quarter of it: no verdict, not a loss.
	int n = 0;
	NoisyStart s([](int) { return 40.0; });
	s.rig.fps_of = [&](const Plan& p) {
		const double wobble = (n++ % 2) ? 1.015 : 0.985;
		return (PlacementController::StructuralDistance(p, s.standing) ? 41.6 : 40.0) * wobble; // +4%
	};
	ASSERT_EQ(s.Next().kind, Kind::StartTrial);
	const ControllerAction undo = s.Next();
	ASSERT_EQ(undo.kind, Kind::Undo) << undo.reason;
	EXPECT_FALSE(undo.remembered) << "a second look first";
	EXPECT_GT(undo.bar, s.rig.ctl.GetPolicy().structural_bar);
	EXPECT_LT(undo.bar, s.rig.ctl.GetPolicy().bar_cap_factor * s.rig.ctl.GetPolicy().structural_bar);
	const ControllerAction verdict = s.rig.FeedUntilVerdict();
	EXPECT_EQ(verdict.kind, Kind::None) << verdict.reason;
	EXPECT_NE(verdict.reason.find("inconclusive"), std::string::npos) << verdict.reason;
	EXPECT_TRUE(s.rig.ctl.Rejected().empty());
}

TEST(PlacementController, ARejectedPlanIsNotTriedAgain)
{
	Rig rig;
	rig.limits = {};
	const Plan standing = StandingLayout(rig.host, rig.limits);
	rig.Begin(standing);
	const ControllerAction start = rig.FeedUntilAction();
	ASSERT_EQ(start.kind, Kind::StartTrial);
	ASSERT_EQ(rig.FeedUntilVerdict().kind, Kind::Remember);

	rig.FeedFor(120.0);
	EXPECT_EQ(std::count_if(rig.log.begin(), rig.log.end(), [&](const ControllerAction& a) { return a.kind == Kind::StartTrial && a.plan == start.plan; }), 2)
		<< "two looks, and a plan remembered as a loss does not come round again";

	// And a later session that reads the loss from the record does not try it either.
	Rig again;
	again.limits = {};
	again.Begin(standing, {start.plan});
	again.FeedFor(120.0);
	for (const ControllerAction& a : again.log)
		EXPECT_FALSE(a.kind == Kind::StartTrial && a.plan == start.plan);
}

TEST(PlacementController, AFreeTrialNeedsTheModelToPreferItForAStreak)
{
	// At full speed the model prefers a sleeping wait, but the demand disappears every other window: the streak never
	// reaches four, and nothing is tried.
	Rig rig;
	rig.demand = LightDemand();
	rig.fps_of = [](const Plan&) { return 59.94; };
	rig.Begin(StandingLayout(rig.host, rig.limits));
	rig.FeedFor(6.0);
	for (int i = 0; i < 80; i++)
	{
		ControllerContext ctx;
		ctx.host = rig.host;
		ctx.limits = rig.limits;
		ctx.in_effect = rig.in_effect;
		ctx.waits_settable = true;
		ControllerWindow w = rig.Window();
		if (i % 2)
			w.demand->threads = {}; // nothing to tell the plans apart
		rig.Carry(rig.ctl.OnWindow(w, ctx));
	}
	EXPECT_EQ(rig.Count(Kind::StartTrial), 0u);
}

// ---- structure ----

TEST(PlacementController, AStructuralTrialIsRefusedAtFullSpeed)
{
	Rig rig;
	rig.limits = {}; // every structural choice free
	rig.demand = LightDemand();
	rig.fps_of = [](const Plan&) { return 59.94; };
	rig.Begin(StandingLayout(rig.host, rig.limits));
	rig.FeedFor(120.0);
	EXPECT_EQ(rig.Count(Kind::StartTrial, TrialKind::Structural), 0u);
	for (const ControllerAction& a : rig.log)
		EXPECT_EQ(PlacementController::StructuralDistance(a.plan, StandingLayout(rig.host, rig.limits)), 0) << a.reason;

	// A state load at full speed opens the door, and it stays shut.
	rig.ctl.OnDisturbance(Disturbance::SceneBreak);
	rig.FeedFor(30.0);
	EXPECT_EQ(rig.Count(Kind::StartTrial, TrialKind::Structural), 0u);
}

TEST(PlacementController, AStructuralTrialComesAtAStateLoadAndChangesOneThingOnly)
{
	Rig rig;
	rig.limits = {};
	const Plan standing = StandingLayout(rig.host, rig.limits);
	// Fast enough while it watches, slow after the state load.
	bool loaded = false;
	rig.fps_of = [&](const Plan&) { return loaded ? 40.0 : 59.94; };
	rig.demand = LightDemand();
	rig.Begin(standing);
	rig.held = true; // nothing tried while it plays at full speed
	rig.FeedFor(20.0);
	rig.held = false;
	rig.Feed();
	ASSERT_TRUE(rig.log.empty());

	loaded = true;
	rig.demand = SlowGsDemand();
	EXPECT_FALSE(rig.ctl.OnDisturbance(Disturbance::SceneBreak).has_value());
	// Six seconds of settle, then the four windows of the baseline.
	EXPECT_EQ(rig.FeedFor(6.0).kind, Kind::None);
	const ControllerAction start = rig.FeedUntilAction(2.0);
	ASSERT_EQ(start.kind, Kind::StartTrial);
	EXPECT_EQ(start.trial, TrialKind::Structural);
	EXPECT_EQ(PlacementController::StructuralDistance(start.plan, standing), 1) << "never two at once";
	EXPECT_NE(start.reason.find("after a break"), std::string::npos) << start.reason;
}

TEST(PlacementController, AStructuralTrialSettlesForTheHitchAndNeedsThreePercent)
{
	Rig rig;
	rig.limits = {};
	const Plan standing = StandingLayout(rig.host, rig.limits);
	// The structural change gains 2.5%, under its 3% bar.
	rig.fps_of = [&](const Plan& p) { return PlacementController::StructuralDistance(p, standing) ? 36.9 : 36.0; };
	rig.Begin(standing);
	const ControllerAction start = rig.FeedUntilAction();
	ASSERT_EQ(start.kind, Kind::StartTrial);
	ASSERT_EQ(start.trial, TrialKind::Structural);

	// 6 s of settle and 4 windows of measurement; a look under the bar gets a second, and two such looks are not a keep.
	// Over a quarter of the bar they are not a loss either.
	EXPECT_EQ(rig.FeedFor(6.0).kind, Kind::None);
	const ControllerAction undo = rig.FeedUntilAction(2.0);
	ASSERT_EQ(undo.kind, Kind::Undo);
	EXPECT_FALSE(undo.remembered);
	EXPECT_DOUBLE_EQ(undo.bar, rig.ctl.GetPolicy().structural_bar);
	const ControllerAction verdict = rig.FeedUntilVerdict();
	EXPECT_EQ(verdict.kind, Kind::None) << verdict.reason;
	EXPECT_NE(verdict.reason.find("inconclusive"), std::string::npos) << verdict.reason;
	EXPECT_TRUE(rig.ctl.Rejected().empty());

	// The same switch is not tried again with other masks.
	rig.FeedFor(120.0);
	for (const ControllerAction& a : rig.log)
	{
		if (a.kind == Kind::StartTrial && a.trial == TrialKind::Structural && a.plan != start.plan)
		{
			EXPECT_FALSE(a.plan.iop_thread == start.plan.iop_thread && a.plan.gs_split == start.plan.gs_split &&
						 a.plan.vu1_thread == start.plan.vu1_thread)
				<< "a structural loss is remembered by its structure";
		}
	}
}

namespace
{
	// A structural trial on a slow game whose gain is `first`, then `second` at the next look; the actions, in order.
	std::vector<ControllerAction> TwoLooks(double first, double second)
	{
		Rig rig;
		rig.limits = {};
		const Plan standing = StandingLayout(rig.host, rig.limits);
		int looks = 0;
		rig.fps_of = [&](const Plan& p) {
			if (PlacementController::StructuralDistance(p, standing) == 0)
				return 40.0;
			return 40.0 * (1.0 + (looks <= 1 ? first : second));
		};
		rig.Begin(standing);
		std::vector<ControllerAction> out;
		for (int i = 0; i < 6; i++)
		{
			const ControllerAction a = rig.FeedUntilAction();
			if (a.kind == Kind::None)
				break;
			if (a.kind == Kind::StartTrial)
			{
				if (a.trial != TrialKind::Structural)
					break;
				looks++;
			}
			out.push_back(a);
			if (a.kind == Kind::Keep)
				break;
			if (looks == 2 && a.kind == Kind::Undo)
			{
				// The verdict of two looks waits for the baseline after the second.
				out.push_back(rig.FeedUntilVerdict());
				break;
			}
		}
		return out;
	}
} // namespace

TEST(PlacementController, AStructuralGainIsKeptWhenTwoLooksBothClearThreePercent)
{
	// God of War II on the RG 55G1, master's IOP thread: +3.7% median over five pairs, ahead in 5 of 5. A 5% bar threw it
	// away. Two looks each over 3% keep it.
	std::vector<ControllerAction> a = TwoLooks(0.037, 0.037);
	ASSERT_EQ(a.size(), 4u);
	EXPECT_EQ(a[0].kind, Kind::StartTrial);
	EXPECT_EQ(a[1].kind, Kind::Undo) << "back to the baseline for a second look";
	EXPECT_FALSE(a[1].remembered);
	EXPECT_EQ(a[2].kind, Kind::StartTrial);
	EXPECT_EQ(a[2].plan, a[0].plan) << "the same trial again";
	ASSERT_EQ(a[3].kind, Kind::Keep) << a[3].reason;
	EXPECT_DOUBLE_EQ(a[3].bar, 0.03);
	EXPECT_NEAR(a[3].after / a[3].before - 1.0, 0.037, 1e-9);
}

TEST(PlacementController, AWinAndALookThatDidNotLoseKeepTheSwitch)
{
	// Spider-Man 3's night scene on the SD865: the split's first look reached full speed, the second landed in a heavier
	// stretch 16 s later and tied (-0.5 to +0.4%). NFS Hot Pursuit 2 on the MQ65: +4.6 to +10.9%, then +0.0 to +3.1%. One
	// look that wins and one that does not lose by more than its bar keep the switch, at the end of the second look,
	// whichever came first.
	for (const auto& [first, second] : {std::pair{0.08, 0.01}, std::pair{0.01, 0.08}, std::pair{0.025, 0.10}, std::pair{0.08, -0.02},
			 std::pair{-0.02, 0.08}, std::pair{0.035, 0.02}})
	{
		std::vector<ControllerAction> a = TwoLooks(first, second);
		ASSERT_EQ(a.size(), 4u) << first << " " << second;
		EXPECT_EQ(a[1].kind, Kind::Undo);
		EXPECT_FALSE(a[1].remembered) << "every first look is looked at again";
		EXPECT_EQ(a[2].kind, Kind::StartTrial);
		EXPECT_EQ(a[2].plan, a[0].plan);
		ASSERT_EQ(a[3].kind, Kind::Keep) << first << " " << second << ": " << a[3].reason;
		EXPECT_EQ(a[3].plan, a[0].plan);
		EXPECT_TRUE(a[3].store);
		ASSERT_TRUE(a[3].beaten.has_value()) << "the plan it beat is a loss, as for two wins";
	}

	// A look that lost by more than its bar beside a win: inconclusive, undone and not remembered.
	for (const auto& [first, second] : {std::pair{0.08, -0.05}, std::pair{-0.05, 0.08}})
	{
		std::vector<ControllerAction> a = TwoLooks(first, second);
		ASSERT_EQ(a.size(), 5u) << first << " " << second;
		ASSERT_EQ(a[3].kind, Kind::Undo) << a[3].reason;
		EXPECT_FALSE(a[3].remembered) << a[3].reason;
		EXPECT_EQ(a[4].kind, Kind::None);
		EXPECT_NE(a[4].reason.find("inconclusive"), std::string::npos) << a[4].reason;
	}

	// Clear twice, kept.
	std::vector<ControllerAction> a = TwoLooks(0.08, 0.08);
	ASSERT_EQ(a.size(), 4u);
	EXPECT_EQ(a[3].kind, Kind::Keep);
}

TEST(PlacementController, ALossNeedsTwoLooksThatAgree)
{
	// -6% twice (two bars, under a plain loss), each against a baseline that held around it: remembered, once the
	// baseline after the second look is in.
	std::vector<ControllerAction> a = TwoLooks(-0.06, -0.06);
	ASSERT_EQ(a.size(), 5u);
	EXPECT_EQ(a[1].kind, Kind::Undo);
	EXPECT_FALSE(a[1].remembered) << "a first look under the bar is looked at again";
	EXPECT_EQ(a[2].kind, Kind::StartTrial);
	EXPECT_EQ(a[3].kind, Kind::Undo);
	EXPECT_FALSE(a[3].remembered) << "not before the baseline after it";
	ASSERT_EQ(a[4].kind, Kind::Remember) << a[4].reason;
	EXPECT_TRUE(a[4].remembered);
	EXPECT_EQ(a[4].tried, a[0].plan);
	EXPECT_NE(a[4].reason.find("no gain on two looks"), std::string::npos) << a[4].reason;
}


TEST(PlacementController, ALossNeedsTwoLooksThatEachShowNoGain)
{
	// NFS Hot Pursuit 2 on the MQ65 stored the IOP thread as not helping on two looks of +4.0% each, against bars raised to
	// 4.0% and 5.9% by the game's own swings; every clean look of it gained 2 to 12%. A look under its bar but over a
	// quarter of it is a gain too small to keep on, not a loss: two of them, or one beside a look with no gain, are no
	// verdict, and nothing is remembered.
	for (const auto& [first, second] : {std::pair{0.02, 0.025}, std::pair{0.02, -0.05}, std::pair{0.01, -0.01}})
	{
		std::vector<ControllerAction> a = TwoLooks(first, second);
		ASSERT_EQ(a.size(), 5u) << first << " " << second;
		EXPECT_EQ(a[3].kind, Kind::Undo);
		EXPECT_FALSE(a[3].remembered);
		EXPECT_EQ(a[4].kind, Kind::None) << first << " " << second << ": " << a[4].reason;
		EXPECT_NE(a[4].reason.find("inconclusive"), std::string::npos) << a[4].reason;
	}

	// Under a quarter of the 3% bar both times (+0.5%, then -1%): no gain, remembered.
	std::vector<ControllerAction> a = TwoLooks(0.005, -0.01);
	ASSERT_EQ(a.size(), 5u);
	ASSERT_EQ(a[4].kind, Kind::Remember) << a[4].reason;
	EXPECT_TRUE(a[4].remembered);
}

namespace
{
	// One session of a slow game on the standing layout, every switch free, starting from the record's switches without
	// a verdict: the n-th structural look gains gains[n] (the last again after that). With `moved`, the game's own work
	// moves in every trial window, so each trial is cancelled. The session ends at the first verdict or no verdict, or the
	// first cancel.
	struct Session
	{
		std::vector<ControllerAction> log;
		std::vector<UndecidedSwitch> pool;
		Plan standing;
	};

	Session RunSession(std::vector<UndecidedSwitch> pool, std::vector<double> gains, bool moved = false)
	{
		Rig rig;
		rig.limits = {};
		const Plan standing = StandingLayout(rig.host, rig.limits);
		size_t looks = 0;
		rig.fps_of = [&](const Plan& p) {
			if (PlacementController::StructuralDistance(p, standing) == 0)
				return 40.0;
			return 40.0 * (1.0 + gains[std::min(std::max<size_t>(looks, 1), gains.size()) - 1]);
		};
		if (moved)
		{
			rig.guest_of = [&](const Plan&) {
				const bool trial = rig.ctl.GetState() == PlacementController::State::Trial;
				return std::optional<GuestLoad>(GuestLoad{trial ? 13000.0 : 10000.0, 120.0});
			};
		}
		rig.pool = std::move(pool);
		rig.Begin(standing);
		for (double t = 0; t < 120.0; t += 0.5)
		{
			const ControllerAction a = rig.Feed();
			if (a.kind == Kind::StartTrial && a.trial == TrialKind::Structural)
				looks++;
			if (a.kind == Kind::Keep || a.kind == Kind::Remember || a.reason.find("inconclusive") != std::string::npos ||
				a.reason.find("is void") != std::string::npos || a.reason.find("cancelled") != std::string::npos)
				break;
		}
		return {rig.log, rig.pool, standing};
	}

	size_t Trials(const std::vector<ControllerAction>& log)
	{
		return std::count_if(log.begin(), log.end(), [](const ControllerAction& a) { return a.kind == Kind::StartTrial; });
	}
} // namespace

TEST(PlacementUndecided, ASwitchWithoutAVerdictIsDecidedFromThePooledLooksAfterTwoSessions)
{
	// NFS Hot Pursuit 2 on the MQ65: its IOP thread trials came to no verdict boot after boot, and each boot paid for them
	// again with 211 to 262 ms frames. Here a look of +10% and one of -3.5% against a 3% bar (a win beside a loss is no
	// verdict), two sessions running: the third session decides from the four looks, +3.25% on average, over the 3%
	// floor: kept in one switch, no trial.
	const Session s1 = RunSession({}, {0.10, -0.035});
	ASSERT_EQ(s1.pool.size(), 1u);
	EXPECT_EQ(s1.pool[0].sessions, 1u);
	EXPECT_EQ(s1.pool[0].looks, 2u);
	EXPECT_NEAR(s1.pool[0].gain_sum, 0.065, 1e-6);
	EXPECT_EQ(Trials(s1.log), 2u);

	const Session s2 = RunSession(s1.pool, {0.10, -0.035});
	ASSERT_EQ(s2.pool.size(), 1u);
	EXPECT_EQ(s2.pool[0].sessions, 2u);
	EXPECT_EQ(s2.pool[0].looks, 4u);
	EXPECT_EQ(Trials(s2.log), 2u) << "a second session still looks";

	const Session s3 = RunSession(s2.pool, {0.10, -0.035});
	ASSERT_FALSE(s3.log.empty());
	const ControllerAction& keep = s3.log.front();
	ASSERT_EQ(keep.kind, Kind::Keep) << keep.reason;
	EXPECT_TRUE(keep.store);
	EXPECT_EQ(PlacementController::StructuralDistance(keep.plan, s3.standing), 1);
	ASSERT_TRUE(keep.beaten.has_value());
	EXPECT_EQ(Trials(s3.log), 0u);
	EXPECT_TRUE(s3.pool.empty()) << "decided: the line goes";
}

TEST(PlacementUndecided, PooledLooksUnderTheFloorAreRememberedAsNotHelping)
{
	const Session s1 = RunSession({}, {0.02, 0.015});
	const Session s2 = RunSession(s1.pool, {0.02, 0.015});
	ASSERT_EQ(s2.pool.size(), 1u);
	EXPECT_EQ(s2.pool[0].sessions, 2u);
	const Session s3 = RunSession(s2.pool, {0.02, 0.015});
	ASSERT_FALSE(s3.log.empty());
	const ControllerAction& verdict = s3.log.front();
	ASSERT_EQ(verdict.kind, Kind::Remember) << verdict.reason;
	EXPECT_TRUE(verdict.remembered);
	EXPECT_EQ(PlacementController::StructuralDistance(verdict.tried, s3.standing), 1);
	EXPECT_EQ(Trials(s3.log), 0u);
	EXPECT_TRUE(s3.pool.empty());
}

TEST(PlacementUndecided, ACancelledTrialCountsTheSessionAndCarriesNoGain)
{
	// Each session's trial is cancelled (the game's own work moved): no look counts, but the sessions do.
	const Session s1 = RunSession({}, {0.08}, true);
	ASSERT_EQ(s1.pool.size(), 1u);
	EXPECT_EQ(s1.pool[0].sessions, 1u);
	EXPECT_EQ(s1.pool[0].looks, 0u);
	const Session s2 = RunSession(s1.pool, {0.08}, true);
	ASSERT_EQ(s2.pool.size(), 1u);
	EXPECT_EQ(s2.pool[0].sessions, 2u);
	EXPECT_EQ(s2.pool[0].looks, 0u);
}

namespace
{
	// A session from the record's `pool` on a slow game whose every structural look gains 8%: the reasons said, the
	// actions, and the pool at the end.
	struct Door
	{
		std::vector<std::string> reasons;
		std::vector<ControllerAction> log;
		std::vector<UndecidedSwitch> pool;
		Plan standing;
	};

	Door RunDoor(std::vector<UndecidedSwitch> pool, double seconds)
	{
		// The IOP thread held off, so the split is only ever tried from the standing structure.
		Rig rig;
		rig.limits = {Choice::Off, Choice::Free, Choice::Free};
		const Plan standing = StandingLayout(rig.host, rig.limits);
		rig.fps_of = [&](const Plan& p) { return PlacementController::StructuralDistance(p, standing) ? 43.2 : 40.0; };
		rig.pool = std::move(pool);
		rig.Begin(standing);
		Door d;
		for (double t = 0; t < seconds; t += 0.5)
		{
			const ControllerAction a = rig.Feed();
			if (!a.reason.empty())
				d.reasons.push_back(a.reason);
		}
		d.log = rig.log;
		d.pool = rig.pool;
		d.standing = standing;
		return d;
	}
} // namespace

TEST(PlacementUndecided, SessionsWithoutTwoCountedLooksTryTheSwitchAgain)
{
	// Spider-Man 3 on the SD865, chain r3: the first boot voided both looks at the split, the second boot voided its one
	// look, each time with the baseline after it at full speed; the record then held 2 sessions and no look, and the
	// third boot would have left the split as it stands for good. Sessions whose looks were all void or cancelled bring
	// a switch to no verdict: with fewer than two counted looks it is tried again in the next session.
	for (const uint32_t sessions : {2u, 3u})
	{
		for (const uint32_t looks : {0u, 1u})
		{
			UndecidedSwitch u;
			u.thread = Thread::GSBack;
			u.from_vu1 = true;
			u.sessions = sessions;
			u.looks = looks;
			u.gain_sum = looks ? 0.075 : 0.0;
			const Door d = RunDoor({u}, 120.0);
			for (const std::string& r : d.reasons)
				EXPECT_EQ(r.find("left as it stands"), std::string::npos) << sessions << " sessions, " << looks << " look(s): " << r;
			const auto tried = std::find_if(d.log.begin(), d.log.end(), [](const ControllerAction& a) { return a.kind == Kind::StartTrial && a.plan.gs_split; });
			EXPECT_NE(tried, d.log.end()) << sessions << " sessions, " << looks << " look(s): the split is tried again";
		}
	}
}

TEST(PlacementUndecided, FourSessionsWithFewerThanTwoCountedLooksLeaveTheSwitchAsItStands)
{
	// After twice pooled_min_looks sessions still without two counted looks, the switch is left as it stands: its line
	// stays, it is not stored as a loss and it is not tried again on that layout.
	UndecidedSwitch u;
	u.thread = Thread::GSBack;
	u.from_vu1 = true;
	u.sessions = 4;
	u.looks = 0;
	for (const uint32_t looks : {0u, 1u})
	{
		u.looks = looks;
		u.gain_sum = looks ? 0.075 : 0.0;
		Rig probe;
		probe.limits = {Choice::Off, Choice::Free, Choice::Free};
		const Plan standing = StandingLayout(probe.host, probe.limits);
		ASSERT_EQ(standing.vu1_thread, u.from_vu1);
		ASSERT_EQ(standing.iop_thread, u.from_iop);
		ASSERT_EQ(standing.gs_split, u.from_split);

		for (int boot = 5; boot <= 6; boot++)
		{
			const Door d = RunDoor({u}, 120.0);
			const auto said = std::find_if(d.reasons.begin(), d.reasons.end(),
				[](const std::string& r) { return r.find("left as it stands") != std::string::npos; });
			ASSERT_NE(said, d.reasons.end()) << looks << " look(s), boot " << boot;
			EXPECT_NE(said->find("split"), std::string::npos) << *said;
			for (const ControllerAction& a : d.log)
			{
				EXPECT_FALSE(a.kind == Kind::Remember && a.tried.gs_split) << a.reason;
				EXPECT_FALSE(a.kind == Kind::Undo && a.remembered && a.tried.gs_split) << a.reason;
				EXPECT_FALSE(a.kind == Kind::StartTrial && a.plan.gs_split) << "not tried again: " << a.reason;
				EXPECT_FALSE(a.kind == Kind::Keep && a.plan.gs_split) << a.reason;
			}
			const auto line = std::find_if(d.pool.begin(), d.pool.end(), [](const UndecidedSwitch& x) { return x.thread == Thread::GSBack; });
			ASSERT_NE(line, d.pool.end()) << "the line stays: undecided, not a loss";
			EXPECT_EQ(*line, u) << "and it is not counted again";
		}
	}
}

TEST(PlacementUndecided, AVerdictRemovesTheSwitchsLine)
{
	const Session s1 = RunSession({}, {0.10, -0.035});
	ASSERT_EQ(s1.pool.size(), 1u);
	const Session s2 = RunSession(s1.pool, {0.05, 0.05});
	ASSERT_FALSE(s2.log.empty());
	EXPECT_EQ(s2.log.back().kind, Kind::Keep) << s2.log.back().reason;
	EXPECT_EQ(Trials(s2.log), 2u);
	EXPECT_TRUE(s2.pool.empty());
}

namespace
{
	// A slow game whose GS split gains nothing and whose IOP thread gains 8%: the split is tried first and remembered
	// as not helping after its two looks. Returns the rig just after that verdict.
	struct AfterAPair
	{
		Rig rig;
		explicit AfterAPair(bool lever_tuner)
		{
			rig.limits = {};
			rig.lever_tuner = lever_tuner;
			const Plan standing = StandingLayout(rig.host, rig.limits);
			rig.fps_of = [standing](const Plan& p) { return p.iop_thread ? 43.2 : 40.0; };
			rig.Begin(standing);
			const ControllerAction verdict = rig.FeedUntilVerdict();
			EXPECT_EQ(verdict.kind, Kind::Remember) << verdict.reason;
			EXPECT_TRUE(verdict.tried.gs_split) << verdict.reason;
		}

		// Seconds until the next trial starts, up to `max_seconds`; -1 if none.
		double UntilTrial(double max_seconds)
		{
			for (double t = 0; t < max_seconds - 1e-9; t += 0.5)
			{
				if (rig.Feed().kind == Kind::StartTrial)
					return t;
			}
			return -1;
		}
	};
} // namespace

TEST(PlacementTurn, AfterEachPairOfLooksAutoTuneGetsOneLeverTrialFirst)
{
	// NFS Hot Pursuit 2: placement ran pair after pair and auto-tune's +40% lever waited until 137 to 183 s. Now after
	// each finished pair placement gives up the turn until auto-tune has diagnosed the game once: a lever trial (it holds
	// placement while it measures) or nothing to try.
	AfterAPair lever(true);
	EXPECT_FALSE(lever.rig.ctl.HasTurn());
	EXPECT_EQ(lever.UntilTrial(3.0), -1) << "auto-tune has not looked yet";
	lever.rig.diagnoses++;
	lever.rig.held = true; // its lever trial
	lever.rig.FeedFor(8.0);
	lever.rig.held = false;
	const double after_lever = lever.UntilTrial(20.0);
	EXPECT_GE(after_lever, 0) << "then placement's next pair";
	EXPECT_TRUE(lever.rig.in_effect.iop_thread);

	// Auto-tune found nothing to try: placement goes on at once.
	AfterAPair nothing(true);
	nothing.rig.FeedFor(1.0);
	nothing.rig.diagnoses++;
	const double after_nothing = nothing.UntilTrial(20.0);
	EXPECT_GE(after_nothing, 0);

	// Without auto-tune nothing changes; and auto-tune that never looks holds placement up for yield_seconds at most.
	AfterAPair alone(false);
	const double without = alone.UntilTrial(20.0);
	ASSERT_GE(without, 0);
	EXPECT_LE(after_nothing + 1.0, without + 3.0);
	AfterAPair silent(true);
	const double capped = silent.UntilTrial(30.0);
	EXPECT_GE(capped, silent.rig.ctl.GetPolicy().yield_seconds - 0.5);
	EXPECT_LE(capped, silent.rig.ctl.GetPolicy().yield_seconds + 3.0);
}

TEST(PlacementController, AStructuralSwitchTheVmRefusedIsAbandonedForTheSession)
{
	Rig rig;
	rig.limits = {};
	const Plan standing = StandingLayout(rig.host, rig.limits);
	rig.Begin(standing);
	const ControllerAction start = rig.FeedUntilAction();
	ASSERT_EQ(start.trial, TrialKind::Structural);
	rig.in_effect = standing; // the applier could not hold the plan: the thread did not start
	rig.FeedFor(6.0);
	const ControllerAction undo = rig.FeedUntilAction(1.0);
	ASSERT_EQ(undo.kind, Kind::Undo);
	EXPECT_FALSE(undo.remembered) << "not written to the record: it says nothing about the game";
	EXPECT_NE(undo.reason.find("did not take effect"), std::string::npos);
}

namespace
{
	// MQ65: 4 A53 (cpu0-3, capacity 611), 4 A73 (cpu4-7, 1024). Layout 1024x4_611x4.
	const std::vector<u32> kMq65 = {611, 611, 611, 611, 1024, 1024, 1024, 1024};

	// Need for Speed: Hot Pursuit 2 on the MQ65 at 67% speed, as measured with today's placement: work with spin removed,
	// ms per second on the A73s, EE 625, GS 825, VU1 499 (half of VU1's samples on the A53s, so counted at their speed
	// for that half); the IOP thread's work on the A53s is about 200 ms per second, 122 in A73 seconds.
	Demand NfsHp2Demand()
	{
		const double fps = 41.0;
		Demand d;
		d[Thread::EE].work = 0.625 / fps;
		d[Thread::GSFront].work = 0.825 / fps;
		d[Thread::GSFront].ready = 0.027 / fps; // 82.5% of the frame on a processor, 2.7% waiting for one
		d[Thread::VU1].work = 0.499 * (0.5 + 0.5 * 611.0 / 1024.0) / fps;
		d[Thread::IOP].work = 0.122 / fps;
		d.ee_wait_share_gs = 0.25;
		d.ee_wait_share_vu1 = 0.05;
		d.ee_wait_share_iop = 0.15;
		d.frame_seconds = 1.0 / fps;
		d.budget_seconds = 1.0 / 59.94;
		return d;
	}

	// Every thread that `before` and `after` both have keeps its mask, and no frame thread is on the A53s alone. The IOP
	// thread is the exception: it is on the fast cores only while one is free, so a frame thread more or less can move it.
	void ExpectOnlyTheSwitchMoved(const Plan& before, const Plan& after, const std::string& why)
	{
		ASSERT_EQ(PlacementController::StructuralDistance(before, after), 1) << why;
		for (size_t i = 0; i < kThreadCount; i++)
		{
			if (before.masks[i] && after.masks[i] && i != Idx(Thread::IOP))
				EXPECT_EQ(after.masks[i], before.masks[i]) << "thread " << i << " moved in the trial of a switch: " << why;
		}
		if (after.iop_thread)
		{
			const bool fast_free = 3 + after.gs_split + after.vu1_thread <= 4;
			EXPECT_EQ(after.Mask(Thread::IOP), fast_free ? 0xF0u : 0x0Fu) << why;
		}
		for (Thread t : {Thread::EE, Thread::GSFront, Thread::GSBack, Thread::VU1})
			EXPECT_NE(after.Mask(t), 0x0Fu) << "a frame thread on the A53s: " << why;
	}
} // namespace

TEST(PlacementSwitch, OnTheMq65ATrialOfTheSplitKeepsEveryOtherThreadWhereItIs)
{
	// NFS HP2 kept the IOP thread; the split's trial then also put VU1 on the A53s and the IOP thread on the A73s, lost
	// 5.5%, and the split was stored as a loss. The split with the IOP thread on the A53s, set by hand, measured +5.5%.
	// The IOP thread is on the fourth A73 while one is free; the split takes it, and the IOP thread goes to the A53s.
	Rig rig;
	rig.host = View(kMq65);
	rig.limits = {};
	const auto demand = [] { return NfsHp2Demand(); };
	rig.demand = demand();
	rig.fps_of = [](const Plan&) { return 41.0; };
	const Plan iop_on = StandingLayout(rig.host, Fixed(true, false, true));
	ASSERT_EQ(iop_on.Mask(Thread::IOP), 0xF0u);
	ASSERT_EQ(iop_on.Mask(Thread::VU1), 0xF0u);
	rig.Begin(iop_on);
	rig.FeedFor(120.0);

	bool split_tried = false;
	for (const ControllerAction& a : rig.log)
	{
		if (a.kind != Kind::StartTrial || a.trial != TrialKind::Structural)
			continue;
		ExpectOnlyTheSwitchMoved(iop_on, a.plan, a.reason);
		if (a.plan.gs_split)
		{
			split_tried = true;
			EXPECT_EQ(a.plan.Mask(Thread::IOP), 0x0Fu) << a.reason;
			EXPECT_NE(a.plan.Mask(Thread::GSBack) & 0xF0u, 0u) << "the back thread where one processor carries it: " << a.reason;
		}
	}
	EXPECT_TRUE(split_tried);

	// From the standing plan the same: every switch it tries moves nothing else.
	Rig plain;
	plain.host = rig.host;
	plain.limits = {};
	plain.demand = demand();
	plain.fps_of = [](const Plan&) { return 41.0; };
	const Plan standing = StandingLayout(plain.host, plain.limits);
	plain.Begin(standing);
	plain.FeedFor(120.0);
	EXPECT_GE(plain.Count(Kind::StartTrial, TrialKind::Structural), 1u);
	for (const ControllerAction& a : plain.log)
	{
		if (a.kind == Kind::StartTrial && a.trial == TrialKind::Structural)
			ExpectOnlyTheSwitchMoved(standing, a.plan, a.reason);
	}
}

TEST(PlacementSwitch, EachSwitchTheControllerCanTryAddsOrRemovesOneThreadAndNothingElse)
{
	// The planner's list of switches, on the MQ65, the SD865 and the RG 55G1, from the standing layouts with and without
	// the IOP thread.
	for (const std::vector<u32>* caps : {&kMq65, &kSd865})
	{
		const HostView host = View(*caps);
		for (const bool iop : {false, true})
		{
			Plan current = StandingLayout(host, Fixed(iop, false, true));
			current.waits[static_cast<size_t>(WaitGroup::GSForWork)] = Wait::Sleep;
			const std::vector<Candidate> switches = RankSwitches(host, NfsHp2Demand(), {}, current);
			ASSERT_FALSE(switches.empty());
			for (const Candidate& c : switches)
			{
				ExpectOnlyTheSwitchMoved(current, c.plan, "planner");
				EXPECT_EQ(c.plan.WaitOf(WaitGroup::GSForWork), Wait::Sleep) << "a wait of a thread in both is kept";
				EXPECT_TRUE(IsValid(c.plan, host, {}));
			}
		}
	}
}

namespace
{
	// Work per frame in seconds from ms of work per second at `fps`.
	double At(double ms_per_s, double fps)
	{
		return ms_per_s / 1000.0 / fps;
	}

	Demand Shape(double fps, double ee, double gs, double gsback, double vu1, double iop)
	{
		Demand d;
		d[Thread::EE].work = At(ee, fps);
		d[Thread::GSFront].work = At(gs, fps);
		d[Thread::GSBack].work = At(gsback, fps);
		d[Thread::VU1].work = At(vu1, fps);
		d[Thread::IOP].work = At(iop, fps);
		d.ee_wait_share_gs = 0.2;
		d.frame_seconds = 1.0 / fps;
		d.budget_seconds = 1.0 / 59.94;
		return d;
	}

	bool HasSwitch(const std::vector<Candidate>& list, const std::function<bool(const Plan&)>& is)
	{
		for (const Candidate& c : list)
		{
			if (is(c.plan))
				return true;
		}
		return false;
	}
} // namespace

namespace
{
	// The first structural switch on a slow game of this shape (a trial, or the IOP rule's keep), measured on the standing
	// layout with every switch free.
	// Work and ready time in ms per second, as the window records give them.
	struct Measured
	{
		double fps;
		double ee, ee_ready, gs, gs_ready, vu1;
	};
	ControllerAction FirstTrialOn(const std::vector<u32>& caps, const Measured& m)
	{
		Rig rig;
		rig.host = View(caps);
		rig.limits = {};
		rig.demand = Shape(m.fps, m.ee, m.gs, 0, m.vu1, 0);
		rig.demand[Thread::EE].ready = At(m.ee_ready, m.fps);
		rig.demand[Thread::GSFront].ready = At(m.gs_ready, m.fps);
		rig.fps_of = [&](const Plan&) { return m.fps; };
		rig.Begin(StandingLayout(rig.host, rig.limits));
		for (double t = 0; t < 30.0; t += 0.5)
		{
			const ControllerAction a = rig.Feed();
			if (a.kind == Kind::StartTrial || a.kind == Kind::Keep)
				return a;
		}
		return {};
	}
} // namespace

// The shapes are the medians of the window records of the held first-boot runs (IOP thread off, split off).

TEST(PlacementBottleneck, GodOfWarIiOnTheMq65GetsTheIopThreadFirst)
{
	// EE 948 ms/s of work and 40 of waiting for a processor: 99% of the frame. GS 72%. The IOP thread won +9 to +19%.
	// The EE is saturated: the IOP thread by the rule, no trial.
	const ControllerAction a = FirstTrialOn(kMq65, {43.3, 948, 40, 711, 7, 707});
	ASSERT_EQ(a.kind, Kind::Keep) << a.reason;
	EXPECT_TRUE(a.plan.iop_thread);
	EXPECT_FALSE(a.plan.gs_split);
	EXPECT_NE(a.reason.find("the IOP thread relieves it"), std::string::npos) << a.reason;
}

TEST(PlacementBottleneck, SpiderMan3AtNightOnTheSd865TriesTheSplitFirst)
{
	// GS 902 ms/s, EE 569: the GS thread is 90% of the frame at 92.6% speed. The split won +11%.
	const ControllerAction a = FirstTrialOn(kSd865, {55.5, 569, 0, 902, 0, 664});
	ASSERT_EQ(a.kind, Kind::StartTrial);
	EXPECT_TRUE(a.plan.gs_split);
	EXPECT_FALSE(a.plan.iop_thread);
	EXPECT_NE(a.reason.find("the GS is saturated"), std::string::npos) << a.reason;
}

namespace
{
	// Every structural trial started over `seconds` on a slow game of this shape, from the standing layout, with every
	// switch free and every plan measuring `m.fps`: each trial loses and is remembered. `rejected` is what the record
	// holds from earlier boots; `out_rejected` gets what it holds after.
	std::vector<Plan> StructuralTrials(const std::vector<u32>& caps, const Measured& m, double seconds,
		std::vector<Plan> rejected = {}, std::vector<Plan>* out_rejected = nullptr)
	{
		Rig rig;
		rig.host = View(caps);
		rig.limits = {};
		rig.demand = Shape(m.fps, m.ee, m.gs, 0, m.vu1, 0);
		rig.demand[Thread::EE].ready = At(m.ee_ready, m.fps);
		rig.demand[Thread::GSFront].ready = At(m.gs_ready, m.fps);
		rig.fps_of = [&](const Plan&) { return m.fps; };
		rig.Begin(StandingLayout(rig.host, rig.limits), std::move(rejected));
		rig.FeedFor(seconds);
		std::vector<Plan> trials;
		for (const ControllerAction& a : rig.log)
		{
			if (a.kind == Kind::StartTrial && a.trial == TrialKind::Structural)
				trials.push_back(a.plan);
		}
		if (out_rejected)
			*out_rejected = rig.ctl.Rejected();
		return trials;
	}

	// The plans in the order they were first tried (each switch has two looks).
	std::vector<Plan> Distinct(const std::vector<Plan>& trials)
	{
		std::vector<Plan> out;
		for (const Plan& p : trials)
		{
			if (std::find(out.begin(), out.end(), p) == out.end())
				out.push_back(p);
		}
		return out;
	}
} // namespace

TEST(PlacementBottleneck, NfsHotPursuit2OnTheMq65TriesTheSplitThenTheIopThread)
{
	// GS 842 ms/s of work and 21 waiting for a processor, EE 660 and 14, at 68% speed. Neither thread is at the 0.85 line,
	// and the IOP thread is worth +5 to +8% here (+5.5% by hand; the split alone -0.7%). Below full speed the line only
	// orders the switches: the GS is the larger share, so the split first, then the IOP thread.
	const std::vector<Plan> trials = Distinct(StructuralTrials(kMq65, {40.76, 660, 14, 842, 21, 347}, 120.0));
	ASSERT_GE(trials.size(), 2u);
	EXPECT_TRUE(trials[0].gs_split && !trials[0].iop_thread);
	EXPECT_TRUE(trials[1].iop_thread && !trials[1].gs_split);
}

namespace
{
	// The RG 476H (Unisoc T820) as its log names it, 1024x1_869x3_336x4: the A76 prime, three A76s, four A55s.
	const std::vector<u32> kRg476h = {336, 336, 336, 336, 869, 869, 869, 1024};
	// God of War II there at 88% speed: the EE thread 98% of the frame, the GS 77%.
	const Measured kGow2Rg476h{52.7, 980, 10, 770, 0, 650};
} // namespace

TEST(PlacementBottleneck, GodOfWarIiOnTheRg476hGetsTheIopThreadFirst)
{
	const ControllerAction a = FirstTrialOn(kRg476h, kGow2Rg476h);
	ASSERT_EQ(a.kind, Kind::Keep) << a.reason;
	EXPECT_TRUE(a.plan.iop_thread) << a.reason;
	EXPECT_FALSE(a.plan.gs_split) << a.reason;
	EXPECT_NE(a.reason.find("the IOP thread relieves it"), std::string::npos) << a.reason;
}

TEST(PlacementBottleneck, WhenTheFullerThreadsSwitchIsRememberedTheLineSaysSo)
{
	// Spider-Man 3 at night on the SD865, the GS 90% of the frame and the EE 57%: the split comes first, unless the record
	// holds it as a loss; then the IOP thread does, and the line says why.
	const Measured night{55.5, 569, 0, 902, 0, 664};
	const HostView host = View(kSd865);
	const Plan standing = StandingLayout(host, {});
	Plan split_lost = standing;
	split_lost.gs_split = true;
	split_lost = StandingMasks(split_lost, DeriveClasses(host));
	const std::vector<Plan> trials = StructuralTrials(kSd865, night, 30.0, {split_lost});
	ASSERT_FALSE(trials.empty());
	EXPECT_TRUE(trials[0].iop_thread && !trials[0].gs_split);

	Rig rig;
	rig.host = host;
	rig.limits = {};
	rig.demand = Shape(night.fps, night.ee, night.gs, 0, night.vu1, 0);
	rig.fps_of = [&](const Plan&) { return night.fps; };
	rig.Begin(standing, {split_lost});
	const ControllerAction a = rig.FeedUntilAction(30.0);
	ASSERT_EQ(a.kind, Kind::StartTrial);
	EXPECT_NE(a.reason.find("the GS thread is the fuller; the split is remembered as not helping"), std::string::npos) << a.reason;
}

TEST(PlacementBottleneck, ShadowOfTheColossusOnTheMq65IsEeBoundByTheMeasurement)
{
	// At 66.7% speed (20 internal frames a second, not its full rate): EE 915 + 10 (93%), GS 743 + 22 (77%). The EE is
	// full, so the IOP thread goes on by the rule. (Tried, it measured +1.9% and +1.4%, under the bar.)
	const ControllerAction a = FirstTrialOn(kMq65, {40.0, 915, 10, 743, 22, 475});
	ASSERT_EQ(a.kind, Kind::Keep) << a.reason;
	EXPECT_TRUE(a.plan.iop_thread);
}

TEST(PlacementBottleneck, AThreadWaitingForAProcessorIsNotSaturatedByTheWait)
{
	// God of War II on the RG 55G1 with EE, GS and VU1 on the two A78s: GS 550 ms/s of work and 330 waiting for a
	// processor, which the controller read as 88% of the frame. A thread's share of the frame is its time on a processor;
	// the wait is beside it, and no thread count gives it a processor.
	const std::vector<u32> caps = {280, 280, 280, 280, 280, 280, 1024, 1024};
	const ControllerAction a = FirstTrialOn(caps, {57.6, 620, 190, 550, 330, 580});
	EXPECT_EQ(a.kind, Kind::None) << a.reason;

	const Plan plan = StandingLayout(View(caps), {});
	Demand d = Shape(57.6, 620, 550, 0, 580, 0);
	d[Thread::GSFront].ready = At(330, 57.6);
	const std::array<FrameShare, kThreadCount> share = FrameShares(plan, DeriveClasses(View(caps)), d);
	EXPECT_NEAR(share[Idx(Thread::GSFront)].work, 0.55, 1e-9);
	EXPECT_NEAR(share[Idx(Thread::GSFront)].waiting, 0.33, 1e-9);
	EXPECT_NEAR(share[Idx(Thread::EE)].work, 0.62, 1e-9);
	EXPECT_EQ(share[Idx(Thread::EE)].waiting, 0.0);
}

TEST(PlacementBottleneck, ASlowGameLimitedElsewhereTriesEachSwitchOnceAndNeverAgain)
{
	// 60% speed with the EE and the GS each under half the frame: something else (the GPU, the pacing) is the limit. Each
	// switch gets its two looks and is lost; then nothing more this session, nor on a later boot from the same record.
	const Measured slow{35.96, 450, 5, 480, 5, 300};
	std::vector<Plan> record;
	const std::vector<Plan> all = StructuralTrials(kMq65, slow, 600.0, {}, &record);
	EXPECT_EQ(all.size(), 4u);
	const std::vector<Plan> trials = Distinct(all);
	ASSERT_EQ(trials.size(), 2u);
	EXPECT_TRUE(trials[0].gs_split) << "the GS is the larger share";
	EXPECT_TRUE(trials[1].iop_thread);
	for (size_t i = 0; i < trials.size(); i++)
	{
		for (size_t j = i + 1; j < trials.size(); j++)
			EXPECT_NE(trials[i], trials[j]);
	}
	EXPECT_TRUE(StructuralTrials(kMq65, slow, 600.0, record).empty()) << "a later boot tries nothing";
}

namespace
{
	// The RG 55G1: six A55s and two A78s.
	const std::vector<u32> kRg55g1 = {280, 280, 280, 280, 280, 280, 1024, 1024};

	// God of War II on the RG 55G1 ran at 98% with the IOP thread on: without it, a game a little short of full speed
	// with a saturated EE (940 ms/s of work and 20 of waiting for a processor). `with_switch` is its frame rate with the
	// switch. With `gs`, the GS is the saturated thread instead and the split the only free switch, on the MQ65: Auto
	// does not run the split on the RG 55G1 (Sly3OnTheRg55g1NeverTriesTheSplit).
	struct ShortOfFullSpeed
	{
		Rig rig;
		explicit ShortOfFullSpeed(double with_switch, bool gs = false)
		{
			rig.host = View(gs ? kMq65 : kRg55g1);
			rig.limits = gs ? Limits{Choice::Off, Choice::Free, Choice::Off} : Limits{Choice::Free, Choice::Off, Choice::Off};
			rig.demand = gs ? Shape(58.1, 600, 940, 0, 0, 0) : Shape(58.1, 940, 600, 0, 0, 0);
			rig.demand[gs ? Thread::GSFront : Thread::EE].ready = At(20, 58.1);
			rig.fps_of = [with_switch](const Plan& p) { return (p.iop_thread || p.gs_split) ? with_switch : 58.1; }; // 96.9%
			rig.Begin(StandingLayout(rig.host, Fixed(false, false, false)));
		}
	};
} // namespace

namespace
{
	// Window records from the RG 55G1: speed (percent of real time) and the saturated thread's share of the frame
	// (percent), one per 0.5 s window. God of War II, round 4's first boot, 17 to 62 s after the load: the EE at 85 to
	// 93%, with about one window in six reading under 40% (the thread's time arriving in lumps).
	const std::vector<std::pair<double, double>> kGow2Round4 = {
		{87.8, 84}, {94.7, 93}, {93.3, 90}, {98.1, 39}, {97.0, 91}, {95.6, 37}, {98.0, 92}, {98.4, 93}, {98.4, 88}, {96.5, 87},
		{100.1, 39}, {96.3, 91}, {96.5, 87}, {96.5, 89}, {101.4, 89}, {101.4, 89}, {98.9, 89}, {96.8, 92}, {99.7, 90}, {96.3, 91},
		{94.5, 90}, {96.1, 91}, {94.4, 89}, {92.9, 90}, {95.7, 92}, {97.9, 91}, {101.7, 88}, {98.6, 90}, {99.8, 89}, {97.6, 38},
		{96.6, 89}, {100.6, 89}, {101.6, 90}, {99.9, 90}, {101.4, 87}, {98.2, 89}, {99.8, 91}, {99.5, 89}, {93.1, 87}, {101.2, 92},
		{92.7, 90}, {97.9, 93}, {93.1, 88}, {96.0, 39}, {94.3, 90}, {96.6, 90}, {100.3, 93}, {99.2, 92}, {98.3, 87}, {95.9, 39},
		{96.5, 91}, {100.7, 88}, {98.4, 89}, {102.3, 87}, {99.6, 87}, {97.8, 86}, {100.7, 91}, {96.2, 88}, {96.9, 91}, {95.5, 37},
		{95.4, 38}, {97.1, 90}, {93.2, 89}, {93.0, 85}, {95.6, 87}, {96.7, 89}, {96.2, 87}, {97.7, 90}, {97.8, 92}, {96.9, 39},
		{98.9, 91}, {97.0, 89}, {97.0, 39}, {97.6, 38}, {98.0, 89}, {98.0, 92}, {98.6, 87}, {98.1, 91}, {97.8, 88}, {100.0, 38},
		{93.3, 39}, {97.7, 39}, {95.2, 92}, {96.0, 88}, {94.6, 89}, {94.1, 89}, {98.4, 39}, {98.3, 89}, {96.5, 90}, {99.2, 92},
	};
	// Sly 3, 90 to 125 s into a long run: at full speed in all but name (99.5% median) with the GS at 87 to 99%.
	const std::vector<std::pair<double, double>> kSly3TouchesTheLine = {
		{98.9, 95}, {98.4, 95}, {99.3, 95}, {101.7, 94}, {95.7, 96}, {102.3, 96}, {99.2, 92}, {95.9, 96}, {102.5, 95}, {99.5, 93},
		{97.6, 98}, {101.2, 93}, {94.2, 95}, {100.8, 97}, {98.8, 98}, {99.5, 95}, {95.6, 99}, {102.2, 98}, {99.8, 95}, {97.9, 97},
		{98.7, 98}, {99.9, 97}, {98.8, 95}, {98.6, 98}, {98.9, 98}, {99.0, 98}, {98.7, 97}, {98.4, 97}, {97.8, 97}, {99.9, 97},
		{103.5, 97}, {97.8, 95}, {93.9, 95}, {99.4, 98}, {102.2, 98}, {98.1, 94}, {96.6, 94}, {101.2, 98}, {102.7, 95}, {96.9, 95},
		{98.9, 95}, {95.5, 93}, {102.2, 95}, {96.7, 95}, {98.5, 94}, {97.1, 96}, {100.7, 94}, {96.2, 92}, {99.2, 96}, {100.6, 97},
		{101.7, 95}, {101.3, 97}, {101.4, 95}, {99.5, 95}, {101.0, 94}, {94.5, 93}, {94.5, 96}, {100.5, 99}, {102.9, 97}, {101.7, 95},
		{100.5, 94}, {98.8, 91}, {94.5, 93}, {89.6, 87}, {96.1, 96}, {99.9, 97}, {101.4, 95}, {100.3, 93}, {97.3, 98}, {101.0, 95},
	};

	// The record on the RG 55G1, repeated: the frame rate is the record's speed, and the saturated thread's share is
	// the record's under the plan in effect, from window `start` on. The switch, once on, takes the game to full speed.
	// With `gs` the record is replayed on the MQ65, where the split is a switch. All actions.
	std::vector<ControllerAction> Replay(const std::vector<std::pair<double, double>>& record, bool gs, double seconds, size_t start = 0)
	{
		Rig rig;
		rig.host = View(gs ? kMq65 : kRg55g1);
		rig.limits = gs ? Limits{Choice::Off, Choice::Free, Choice::Off} : Limits{Choice::Free, Choice::Off, Choice::Off};
		const Plan standing = StandingLayout(rig.host, Fixed(false, false, false));
		size_t k = start;
		rig.fps_of = [&](const Plan& p) {
			const std::pair<double, double> w = record[k % record.size()];
			const double fps = (p.iop_thread || p.gs_split) ? 59.94 : w.first / 100.0 * 59.94;
			const double other = 600.0;
			const double full = w.second * 10.0;
			rig.demand = gs ? Shape(fps, other, full, 0, 0, 0) : Shape(fps, full, other, 0, 0, 0);
			k++;
			return fps;
		};
		rig.Begin(standing);
		rig.FeedFor(seconds);
		return rig.log;
	}
} // namespace

TEST(PlacementBottleneck, AGameThatKeepsCrossingTheLineWithASaturatedEeGetsTheIopRuleOverTheSpan)
{
	// God of War II on the RG 55G1, round 4: 240 s at 93 to 99% with the EE at 85 to 93% and no door, because the game
	// never stayed under 95% for 2 s nor under 99% with the EE full for 10 s in a row. Counted over the span, the IOP rule
	// fires: once the span has filled, in one switch, and nothing else is tried. The replay starts where the first
	// baseline after the boot's settle is over 95%, as it was on the device: no door "after a break".
	const std::vector<ControllerAction> log = Replay(kGow2Round4, false, 60.0, 10);
	ASSERT_FALSE(log.empty());
	const ControllerAction& keep = log.front();
	ASSERT_EQ(keep.kind, Kind::Keep) << keep.reason;
	EXPECT_TRUE(keep.plan.iop_thread);
	EXPECT_TRUE(keep.store);
	EXPECT_NE(keep.reason.find("of the last 20 s"), std::string::npos) << keep.reason;
	EXPECT_EQ(std::count_if(log.begin(), log.end(), [](const ControllerAction& a) { return a.kind == Kind::StartTrial; }), 0);
}

TEST(PlacementBottleneck, AGameThatOnlyTouchesTheLineOpensNoDoor)
{
	// Sly 3's record on the RG 55G1, at 99.5% with the GS saturated, dips under 99% in at most 57% of any 20 s: no trial
	// where the split is a switch. Nor a game at full speed that drops under 99% for a few seconds now and then.
	for (const ControllerAction& a : Replay(kSly3TouchesTheLine, true, 240.0))
		EXPECT_NE(a.kind, Kind::StartTrial) << a.reason;

	std::vector<std::pair<double, double>> dips(80, {100.2, 92});
	for (size_t i = 0; i < dips.size(); i += 16)
		for (size_t j = i; j < i + 6 && j < dips.size(); j++)
			dips[j] = {97.5, 92}; // 3 s under 99% every 8 s: 37% of the span
	for (const ControllerAction& a : Replay(dips, false, 240.0))
		EXPECT_NE(a.kind, Kind::Keep) << a.reason;
	for (const ControllerAction& a : Replay(dips, true, 240.0))
		EXPECT_NE(a.kind, Kind::StartTrial) << a.reason;
}

TEST(PlacementBottleneck, AGameAFewPercentShortWithASaturatedEeGetsTheIopThreadOverTheSpan)
{
	// At 96.9% the 2 s under 95% never comes. The span under 99% with the EE full does: the IOP thread goes on by the
	// rule, in one switch, stored.
	ShortOfFullSpeed g(59.9);
	const ControllerPolicy& policy = g.rig.ctl.GetPolicy();
	EXPECT_EQ(g.rig.FeedFor(policy.settle_heavy_seconds + policy.slow_span_seconds - 1.0).kind, Kind::None);
	const ControllerAction keep = g.rig.FeedUntilAction(2.0);
	ASSERT_EQ(keep.kind, Kind::Keep) << keep.reason;
	EXPECT_TRUE(keep.plan.iop_thread);
	EXPECT_NE(keep.reason.find("in 100% of the last 20 s"), std::string::npos) << keep.reason;
	g.rig.FeedFor(120.0);
	EXPECT_EQ(g.rig.Count(Kind::StartTrial), 0u);
}

TEST(PlacementBottleneck, AGameAFewPercentShortWithASaturatedGsTriesTheSplitOverTheSpan)
{
	// The same with the GS full and the split: +3.1% to 99.9%, full speed, which the baseline did not reach; on a second
	// look it is kept.
	ShortOfFullSpeed g(59.9, true);
	const ControllerPolicy& policy = g.rig.ctl.GetPolicy();
	EXPECT_EQ(g.rig.FeedFor(policy.settle_heavy_seconds + policy.slow_span_seconds - 1.0).kind, Kind::None);
	const ControllerAction start = g.rig.FeedUntilAction(2.0);
	ASSERT_EQ(start.kind, Kind::StartTrial);
	EXPECT_EQ(start.trial, TrialKind::Structural);
	EXPECT_TRUE(start.plan.gs_split);
	EXPECT_NE(start.reason.find("of the last 20 s"), std::string::npos) << start.reason;

	const ControllerAction first = g.rig.FeedUntilAction();
	ASSERT_EQ(first.kind, Kind::Undo) << first.reason;
	EXPECT_FALSE(first.remembered) << "a second look first";
	ASSERT_EQ(g.rig.FeedUntilAction().plan, start.plan);
	const ControllerAction keep = g.rig.FeedUntilAction();
	ASSERT_EQ(keep.kind, Kind::Keep) << keep.reason;
	EXPECT_TRUE(keep.plan.gs_split);
}

TEST(PlacementBottleneck, AGameAFewPercentShortIsNotKeptOnAGainThatLeavesItShort)
{
	// The split, +1.4% to 98.3%: not full speed, so not kept; a gain over a quarter of the bar, so not a loss either.
	ShortOfFullSpeed g(58.9, true);
	const ControllerAction start = g.rig.FeedUntilAction(30.0);
	ASSERT_EQ(start.kind, Kind::StartTrial);
	ASSERT_EQ(start.trial, TrialKind::Structural) << start.reason;
	EXPECT_TRUE(start.plan.gs_split);
	const ControllerAction undo = g.rig.FeedUntilAction();
	ASSERT_EQ(undo.kind, Kind::Undo);
	EXPECT_FALSE(undo.remembered) << undo.reason;
	EXPECT_NE(undo.reason.find("not full speed"), std::string::npos) << undo.reason;
	const ControllerAction verdict = g.rig.FeedUntilVerdict();
	EXPECT_EQ(verdict.kind, Kind::None) << verdict.reason;
	EXPECT_NE(verdict.reason.find("inconclusive"), std::string::npos) << verdict.reason;
	EXPECT_FALSE(g.rig.in_effect.gs_split);
	EXPECT_TRUE(g.rig.ctl.Rejected().empty());
}

TEST(PlacementBottleneck, Sly3OnTheRg55g1NeverTriesTheSplit)
{
	// Sly 3's first boots on the RG 55G1: 98% speed for most of 20 s, the GS thread 98% of the frame and the EE 41%. The
	// split ran the game at 71 to 78% on four first boots there: EE, GS front and GS back are three frame threads for two
	// A78s. Under Auto it is not a switch on this device. The door opens as before and the IOP thread, the switch for the
	// other thread, is tried instead; its line says why the split is not.
	Rig rig;
	rig.host = View(kRg55g1);
	rig.limits = {};
	rig.demand = Shape(58.7, 410, 980, 0, 800, 0);
	rig.fps_of = [](const Plan&) { return 58.7; };
	rig.Begin(StandingLayout(rig.host, rig.limits));
	rig.FeedFor(180.0);
	std::optional<ControllerAction> first;
	for (const ControllerAction& a : rig.log)
	{
		EXPECT_FALSE(a.plan.gs_split) << a.reason;
		if (!first && a.kind == Kind::StartTrial && a.trial == TrialKind::Structural)
			first = a;
	}
	ASSERT_TRUE(first.has_value());
	EXPECT_TRUE(first->plan.iop_thread) << first->reason;
	EXPECT_NE(first->reason.find("the GS thread is the fuller; the split is not possible or does not fit here"), std::string::npos) << first->reason;

	// The same game with the VU1 thread off: EE, GS front and GS back are still three.
	Rig no_vu1;
	no_vu1.host = rig.host;
	no_vu1.limits = {Choice::Free, Choice::Free, Choice::Off};
	no_vu1.demand = Shape(58.7, 410, 980, 0, 0, 0);
	no_vu1.fps_of = rig.fps_of;
	no_vu1.Begin(StandingLayout(no_vu1.host, no_vu1.limits));
	no_vu1.FeedFor(180.0);
	for (const ControllerAction& a : no_vu1.log)
		EXPECT_FALSE(a.plan.gs_split) << a.reason;
}

namespace
{
	// Sly 3 on the RG 55G1: at 98% speed with the GS saturated the split runs the game at 78%, -20%, about seven times
	// the look's 3% bar. The tests below run that look on the MQ65, where the split is a switch.
	constexpr double kSly3Split = 58.1 * 0.78 / 0.98;
} // namespace

TEST(PlacementLook, APlainLossEndsTheLookAndIsTheVerdictOnceTheBaselineAfterItHolds)
{
	// On the device the split's first look read 97.9% -> 78.0% speed, its second look ran another 8 s at 77%, and then
	// it was remembered as not helping. A look under its baseline by three bars or more over three windows after its
	// settle ends there; once the baseline after it holds, that is the verdict, with no second look.
	ShortOfFullSpeed g(kSly3Split, true);
	const ControllerPolicy& policy = g.rig.ctl.GetPolicy();
	const ControllerAction start = g.rig.FeedUntilAction(30.0);
	ASSERT_EQ(start.kind, Kind::StartTrial) << start.reason;
	ASSERT_EQ(start.trial, TrialKind::Structural);
	ASSERT_TRUE(start.plan.gs_split);

	EXPECT_EQ(g.rig.FeedFor(policy.settle_heavy_seconds).kind, Kind::None);
	const ControllerAction undo = g.rig.FeedUntilAction(1.5);
	ASSERT_EQ(undo.kind, Kind::Undo) << "ended after three windows, not " << policy.measure_windows;
	EXPECT_FALSE(undo.remembered) << "not before the baseline after it";
	EXPECT_NE(undo.reason.find("a plain loss"), std::string::npos) << undo.reason;
	EXPECT_FALSE(g.rig.in_effect.gs_split);

	const ControllerAction verdict = g.rig.FeedUntilVerdict();
	ASSERT_EQ(verdict.kind, Kind::Remember) << verdict.reason;
	EXPECT_TRUE(verdict.remembered);
	EXPECT_EQ(verdict.tried, start.plan);
	EXPECT_NE(verdict.reason.find("remembered as not helping"), std::string::npos) << verdict.reason;
	ASSERT_EQ(g.rig.ctl.Rejected().size(), 1u);
	EXPECT_EQ(g.rig.ctl.Rejected()[0], start.plan);
	EXPECT_TRUE(g.rig.pool.empty()) << "a verdict leaves no line for the switch";

	g.rig.FeedFor(120.0);
	EXPECT_EQ(g.rig.Count(Kind::StartTrial), 1u) << "no second look, and the split is not tried again";
}

TEST(PlacementLook, APlainLossIsVoidWhenTheBaselineAfterItMovedToTheTrial)
{
	// The same look, but without the split the game runs at 47.0 fps in the baseline after it, within the bar of the
	// trial's 46.2: the scene got heavier under the trial, and that alone may explain the loss. The look is void, as any
	// such look is, and nothing is remembered.
	ShortOfFullSpeed g(kSly3Split, true);
	bool moved = false;
	g.rig.fps_of = [&](const Plan& p) { return p.gs_split ? kSly3Split : moved ? 47.0 : 58.1; };
	const ControllerAction start = g.rig.FeedUntilAction(30.0);
	ASSERT_EQ(start.kind, Kind::StartTrial) << start.reason;
	ASSERT_TRUE(start.plan.gs_split);
	EXPECT_EQ(g.rig.FeedFor(6.0).kind, Kind::None);
	const ControllerAction undo = g.rig.FeedUntilAction(1.5);
	ASSERT_EQ(undo.kind, Kind::Undo) << "ended after three windows";
	moved = true;

	const ControllerAction verdict = g.rig.FeedUntilVerdict();
	EXPECT_EQ(verdict.kind, Kind::None) << verdict.reason;
	EXPECT_NE(verdict.reason.find("is void"), std::string::npos) << verdict.reason;
	EXPECT_TRUE(g.rig.ctl.Rejected().empty());
	EXPECT_EQ(g.rig.Count(Kind::Remember), 0u);
	ASSERT_EQ(g.rig.pool.size(), 1u) << "the session counts, as for any void look";
	EXPECT_EQ(g.rig.pool[0].looks, 0u) << "with no gain";
}

TEST(PlacementLook, ALossUnderThreeBarsStillGetsItsSecondLook)
{
	// Just over its 3% bar (-4%), and just under three bars (-8%): the two-look rule as before. A second look follows the
	// first, and two looks with no gain remember the switch.
	for (const double loss : {-0.04, -0.08})
	{
		std::vector<ControllerAction> a = TwoLooks(loss, loss);
		ASSERT_EQ(a.size(), 5u) << loss;
		EXPECT_EQ(a[1].kind, Kind::Undo);
		EXPECT_FALSE(a[1].remembered);
		EXPECT_EQ(a[1].reason.find("a plain loss"), std::string::npos) << a[1].reason;
		EXPECT_EQ(a[2].kind, Kind::StartTrial) << loss << ": " << a[2].reason;
		EXPECT_EQ(a[2].plan, a[0].plan) << "the second look";
		ASSERT_EQ(a[4].kind, Kind::Remember) << a[4].reason;
		EXPECT_NE(a[4].reason.find("no gain on two looks"), std::string::npos) << a[4].reason;
	}
}

TEST(PlacementLook, OneWindowThatDipsDoesNotEndALook)
{
	// The split changes nothing but for one of the first three windows after the settle, at 78% speed. The look is judged
	// early on the median of at least three windows, which one window, however low, cannot move: the look runs its four
	// windows, shows no gain, and gets its second look.
	for (int dip = 0; dip < 3; dip++)
	{
		ShortOfFullSpeed g(58.1, true);
		int split_windows = 0;
		g.rig.fps_of = [&](const Plan& p) {
			if (!p.gs_split)
				return 58.1;
			return split_windows++ == 12 + dip ? kSly3Split : 58.1; // 12 windows of settle first
		};
		const ControllerAction start = g.rig.FeedUntilAction(30.0);
		ASSERT_EQ(start.kind, Kind::StartTrial) << start.reason;
		ASSERT_TRUE(start.plan.gs_split);
		EXPECT_EQ(g.rig.FeedFor(6.0 + 1.5).kind, Kind::None) << "window " << dip + 1 << " dipped";
		const ControllerAction undo = g.rig.FeedUntilAction(0.5);
		ASSERT_EQ(undo.kind, Kind::Undo) << dip;
		EXPECT_FALSE(undo.remembered);
		EXPECT_NE(undo.reason.find("no gain on the first look"), std::string::npos) << undo.reason;
		const ControllerAction second = g.rig.FeedUntilAction();
		ASSERT_EQ(second.kind, Kind::StartTrial) << second.reason;
		EXPECT_EQ(second.plan, start.plan);
	}
}

TEST(PlacementLook, APlainLossEndsTheLookOfEachSwitch)
{
	// The IOP thread, the split and the VU1 thread, each the only switch the game allows, each -20% on a slow game.
	for (const Limits& limits : {Limits{Choice::Free, Choice::Off, Choice::Off}, Limits{Choice::Off, Choice::Free, Choice::Off},
			 Limits{Choice::Off, Choice::Off, Choice::Free}})
	{
		Rig rig;
		rig.limits = limits;
		const Plan standing = StandingLayout(rig.host, Fixed(false, false, false));
		rig.fps_of = [&](const Plan& p) { return PlacementController::StructuralDistance(p, standing) ? 28.8 : 36.0; };
		rig.Begin(standing);
		const ControllerAction start = rig.FeedUntilAction();
		ASSERT_EQ(start.kind, Kind::StartTrial) << start.reason;
		ASSERT_EQ(start.trial, TrialKind::Structural);
		const bool switched = (limits.iop_thread == Choice::Free && start.plan.iop_thread) || (limits.gs_split == Choice::Free && start.plan.gs_split) ||
		                      (limits.vu1_thread == Choice::Free && start.plan.vu1_thread);
		EXPECT_TRUE(switched) << start.reason;
		EXPECT_EQ(rig.FeedFor(6.0).kind, Kind::None);
		const ControllerAction undo = rig.FeedUntilAction(1.5);
		ASSERT_EQ(undo.kind, Kind::Undo) << start.reason;
		const ControllerAction verdict = rig.FeedUntilVerdict();
		ASSERT_EQ(verdict.kind, Kind::Remember) << verdict.reason;
		EXPECT_TRUE(verdict.remembered);
		EXPECT_EQ(rig.Count(Kind::StartTrial), 1u) << start.reason;
	}
}

namespace
{
	// A slow game whose scene moves under the first structural look: without the switch it runs at `before` fps until
	// that look is undone and at `after` from then on, with the switch at `trial`.
	struct MovedUnderTheLook
	{
		Rig rig;
		Plan standing;
		bool undone = false;
		ControllerAction start;
		/// The trial's frame rate once the first look is undone; 0: as on the first look.
		double second_trial = 0;

		MovedUnderTheLook(double before, double trial, double after)
		{
			rig.limits = {};
			standing = StandingLayout(rig.host, rig.limits);
			rig.fps_of = [this, before, trial, after](const Plan& p) {
				if (PlacementController::StructuralDistance(p, standing))
					return (undone && second_trial > 0) ? second_trial : trial;
				return undone ? after : before;
			};
			rig.Begin(standing);
		}

		// Runs the first look to its undo, then what the baseline after it brings: the first action, or a None that says
		// something.
		ControllerAction FirstLook()
		{
			start = rig.FeedUntilAction();
			EXPECT_EQ(start.kind, Kind::StartTrial) << start.reason;
			const ControllerAction undo = rig.FeedUntilAction();
			EXPECT_EQ(undo.kind, Kind::Undo) << undo.reason;
			EXPECT_FALSE(undo.remembered) << undo.reason;
			undone = true;
			for (double t = 0; t < 30.0; t += 0.5)
			{
				const ControllerAction a = rig.Feed();
				if (a.kind != Kind::None || !a.reason.empty())
					return a;
			}
			return {};
		}
	};
} // namespace

TEST(PlacementBracket, AFirstLookOverBothBaselinesIsAWinAndStartsTheSecondLook)
{
	// Spider-Man 3 on the SD865, the night scene: the split's first look ran the game at full speed from 93.6% (56.09 ->
	// 60.03 fps), and the baseline after it read 58.27 fps (97.2%), 3.9% off the one before, over the 3% bar. The scene
	// lightened under the trial, but not to full speed: the trial beat both baselines. Against the one after, which is
	// over below_speed_pct, a trial at full speed cannot show the bar, so it is judged as a look from it would be, on
	// reaching full speed. A win; the second look follows and keeps the split.
	{
		MovedUnderTheLook s(56.09, 60.03, 58.27);
		const ControllerAction said = s.FirstLook();
		EXPECT_EQ(said.kind, Kind::None);
		EXPECT_EQ(said.reason.find("is void"), std::string::npos) << said.reason;
		EXPECT_NE(said.reason.find("look 1 of 2 counts"), std::string::npos) << said.reason;
		const ControllerAction second = s.rig.FeedUntilAction();
		ASSERT_EQ(second.kind, Kind::StartTrial) << second.reason;
		EXPECT_EQ(second.plan, s.start.plan) << "the second look";
		EXPECT_NE(second.reason.find("reached full speed"), std::string::npos) << "judged as against the baseline after: " << second.reason;
		const ControllerAction keep = s.rig.FeedUntilAction();
		ASSERT_EQ(keep.kind, Kind::Keep) << keep.reason;
		EXPECT_EQ(keep.plan, s.start.plan);
		EXPECT_TRUE(s.rig.pool.empty()) << "a verdict leaves no line for the switch";
	}
	// Below below_speed_pct both times: +15% and +4.5%, both over the bar.
	{
		MovedUnderTheLook s(40.0, 46.0, 44.0);
		const ControllerAction said = s.FirstLook();
		EXPECT_NE(said.reason.find("look 1 of 2 counts"), std::string::npos) << said.reason;
		const ControllerAction second = s.rig.FeedUntilAction();
		ASSERT_EQ(second.kind, Kind::StartTrial) << second.reason;
		EXPECT_NE(second.reason.find("+4.5%"), std::string::npos) << second.reason;
		EXPECT_EQ(s.rig.FeedUntilAction().kind, Kind::Keep);
	}
}

TEST(PlacementBracket, AWinTheSceneMovedUnderIsKeptOnlyOnASecondWin)
{
	// God of War II's split on the MQ65 (verify9): 49.68 -> 51.47 fps, +3.6% over a 3% bar, and the baseline after it fell
	// to 46.95. The trial beat both, but clean looks of the split at that moment gained 1.7 to 2.7%, and every pair of it
	// ended as not helping. A first win the scene moved under keeps the switch only beside a second win: a tie (+1.0%)
	// leaves the pair inconclusive.
	{
		MovedUnderTheLook s(49.68, 51.47, 46.95);
		s.second_trial = 47.4;
		const ControllerAction said = s.FirstLook();
		EXPECT_NE(said.reason.find("look 1 of 2 counts"), std::string::npos) << said.reason;
		ASSERT_EQ(s.rig.FeedUntilAction().kind, Kind::StartTrial);
		const ControllerAction undo = s.rig.FeedUntilAction();
		ASSERT_EQ(undo.kind, Kind::Undo) << "not kept on a tie: " << undo.reason;
		const ControllerAction verdict = s.rig.FeedUntilVerdict();
		EXPECT_EQ(verdict.kind, Kind::None) << verdict.reason;
		EXPECT_NE(verdict.reason.find("inconclusive"), std::string::npos) << verdict.reason;
		EXPECT_EQ(s.rig.Count(Kind::Keep), 0u);
	}
	// A second win (+4.4%) keeps it.
	{
		MovedUnderTheLook s(49.68, 51.47, 46.95);
		s.second_trial = 49.0;
		s.FirstLook();
		ASSERT_EQ(s.rig.FeedUntilAction().kind, Kind::StartTrial);
		const ControllerAction keep = s.rig.FeedUntilAction();
		ASSERT_EQ(keep.kind, Kind::Keep) << keep.reason;
		EXPECT_NE(keep.reason.find("on two looks"), std::string::npos) << keep.reason;
	}
	// Spider-Man 3's split at full speed, with the baseline after it at 97.6%: 2.6% over it, under the bar. The second look
	// starts from that baseline and is judged as the trial was against it, on reaching full speed, so a trial at full
	// speed wins it, and the split is kept.
	{
		MovedUnderTheLook s(56.09, 60.03, 58.5);
		const ControllerAction said = s.FirstLook();
		EXPECT_NE(said.reason.find("look 1 of 2 counts"), std::string::npos) << said.reason;
		ASSERT_EQ(s.rig.FeedUntilAction().kind, Kind::StartTrial);
		const ControllerAction keep = s.rig.FeedUntilAction();
		ASSERT_EQ(keep.kind, Kind::Keep) << keep.reason;
	}
}

TEST(PlacementBracket, AFirstLookUnderBothBaselinesIsALoss)
{
	// Sly 3's split on the RG 55G1 (run here on the MQ65): -20% on its first look, and the game 10% slower in the baseline
	// after it. The trial is still 11.6% under that baseline, 3.9 times the bar: a plain loss against both, which no
	// move of the scene explains. It is the verdict.
	{
		ShortOfFullSpeed g(kSly3Split, true);
		bool moved = false;
		g.rig.fps_of = [&](const Plan& p) { return p.gs_split ? kSly3Split : moved ? 52.3 : 58.1; };
		const ControllerAction start = g.rig.FeedUntilAction(30.0);
		ASSERT_EQ(start.kind, Kind::StartTrial) << start.reason;
		ASSERT_TRUE(start.plan.gs_split);
		const ControllerAction undo = g.rig.FeedUntilAction();
		ASSERT_EQ(undo.kind, Kind::Undo) << undo.reason;
		moved = true;
		const ControllerAction verdict = g.rig.FeedUntilVerdict();
		ASSERT_EQ(verdict.kind, Kind::Remember) << verdict.reason;
		EXPECT_TRUE(verdict.remembered);
		EXPECT_EQ(verdict.tried, start.plan);
		EXPECT_NE(verdict.reason.find("was under both"), std::string::npos) << verdict.reason;
		EXPECT_EQ(g.rig.Count(Kind::StartTrial), 1u) << "no second look";
	}
	// -15% against the baseline before, a plain loss there, but only -8.1% (2.7 bars) against the one after: a loss
	// against both, a plain one against only one. It counts as a first look with no gain, and the second look follows.
	{
		MovedUnderTheLook s(40.0, 34.0, 37.0);
		const ControllerAction said = s.FirstLook();
		EXPECT_EQ(said.kind, Kind::None);
		EXPECT_NE(said.reason.find("look 1 of 2 counts"), std::string::npos) << said.reason;
		const ControllerAction second = s.rig.FeedUntilAction();
		ASSERT_EQ(second.kind, Kind::StartTrial) << second.reason;
		EXPECT_EQ(second.plan, s.start.plan);
		EXPECT_NE(second.reason.find("-8.1%"), std::string::npos) << second.reason;
		const ControllerAction undo = s.rig.FeedUntilAction();
		ASSERT_EQ(undo.kind, Kind::Undo) << undo.reason;
		const ControllerAction verdict = s.rig.FeedUntilVerdict();
		ASSERT_EQ(verdict.kind, Kind::Remember) << verdict.reason;
		EXPECT_NE(verdict.reason.find("no gain on two looks"), std::string::npos) << verdict.reason;
	}
}

TEST(PlacementBracket, ATrialBetweenItsTwoBaselinesIsVoid)
{
	// +5% over the baseline before and -4.5% under the one after, or -7.5% and +8.8%: a scene that moved from one to the
	// other could have run the trial's frame rate without the switch.
	for (const auto& [before, trial, after] : {std::tuple{40.0, 42.0, 44.0}, std::tuple{40.0, 37.0, 34.0}})
	{
		MovedUnderTheLook s(before, trial, after);
		const ControllerAction said = s.FirstLook();
		EXPECT_EQ(said.kind, Kind::None) << trial;
		EXPECT_NE(said.reason.find("is void"), std::string::npos) << said.reason;
		EXPECT_TRUE(s.rig.ctl.Rejected().empty());
		ASSERT_EQ(s.rig.pool.size(), 1u) << "the session counts";
		EXPECT_EQ(s.rig.pool[0].looks, 0u) << "with no look";
	}
}

TEST(PlacementBracket, ATrialWithinTheBarOfEitherBaselineIsVoid)
{
	// +15% over the baseline before, but +2.2% over the one after; -15% under the one before (a plain loss there), but
	// -1.4% under the one after. And the split on Spider-Man 3 at full speed (59.99 fps) from 56.27, with the baseline
	// after it at full speed too (59.96): a trial at full speed does not beat a baseline at full speed.
	for (const auto& [before, trial, after] : {std::tuple{40.0, 46.0, 45.0}, std::tuple{40.0, 34.0, 34.5}, std::tuple{56.27, 59.99, 59.96}})
	{
		MovedUnderTheLook s(before, trial, after);
		const ControllerAction said = s.FirstLook();
		EXPECT_EQ(said.kind, Kind::None) << trial;
		EXPECT_NE(said.reason.find("is void"), std::string::npos) << said.reason;
		EXPECT_TRUE(s.rig.ctl.Rejected().empty());
		EXPECT_EQ(s.rig.Count(Kind::StartTrial), 1u) << "no second look";
	}
}

TEST(PlacementBottleneck, ASwitchThatLoadsTheSaturatedThreadIsNotTried)
{
	// God of War II on the RG 55G1, second boot, the IOP thread on and the split stored as a loss: at 90% speed with the
	// EE thread at 86 to 89% of the frame and the GS thread at 93 to 96%, "IOP thread off" was tried, which puts the IOP's
	// work on the saturated EE thread. It lost (+1.8%, and -1.2% over two looks) and paid a 150 to 164 ms frame at each
	// of its four switches. A switch that moves work onto a saturated thread is not tried.
	Rig rig;
	rig.host = View(kRg55g1);
	rig.limits = {};
	rig.demand = Shape(54.6, 880, 900, 0, 500, 60);
	rig.fps_of = [](const Plan&) { return 54.6; };
	const Plan iop_on = StandingLayout(rig.host, {Choice::On, Choice::Off, Choice::Free});
	ASSERT_TRUE(iop_on.iop_thread);
	Plan split_lost = iop_on;
	split_lost.gs_split = true;
	rig.Begin(iop_on, {split_lost});
	rig.FeedFor(120.0);
	for (const ControllerAction& a : rig.log)
	{
		if (a.kind != Kind::StartTrial)
			continue;
		EXPECT_TRUE(a.plan.iop_thread) << a.reason;
		EXPECT_TRUE(a.plan.vu1_thread) << a.reason;
	}
}

TEST(PlacementBottleneck, AShortfallWithoutASaturatedThreadOpensNothing)
{
	ShortOfFullSpeed g(59.9);
	g.rig.demand = Shape(58.1, 700, 600, 0, 0, 0); // EE 70%, GS 60%
	g.rig.FeedFor(60.0);
	EXPECT_EQ(g.rig.Count(Kind::StartTrial, TrialKind::Structural), 0u);
}

TEST(PlacementController, AKeptSwitchIsNotUndoneByATrialOfThePlanItBeat)
{
	// NFS Hot Pursuit 2 on the MQ65, every first boot: the IOP thread was kept at 35 s, the game stayed under 95%, and at 53
	// to 70 s "IOP thread off", the plan it had just beaten, was tried again: 8 s slower and a 230 ms frame. The plan a
	// kept switch beat is remembered as a loss, here and in the record.
	Rig rig;
	rig.host = View(kMq65);
	rig.limits = {};
	rig.demand = Shape(41.0, 740, 600, 0, 400, 60); // the EE 80% of the frame with the IOP work on it: a trial, not the rule
	rig.fps_of = [](const Plan& p) { return p.iop_thread ? 44.0 : 41.0; };
	const Plan standing = StandingLayout(rig.host, rig.limits);
	ASSERT_FALSE(standing.iop_thread);
	rig.Begin(standing);
	const ControllerAction start = rig.FeedUntilAction();
	ASSERT_EQ(start.kind, Kind::StartTrial);
	ASSERT_TRUE(start.plan.iop_thread) << start.reason;
	ASSERT_EQ(rig.FeedUntilAction().kind, Kind::Undo) << "a second look";
	ASSERT_EQ(rig.FeedUntilAction().kind, Kind::StartTrial);
	const ControllerAction keep = rig.FeedUntilAction();
	ASSERT_EQ(keep.kind, Kind::Keep) << keep.reason;
	ASSERT_TRUE(keep.beaten.has_value());
	EXPECT_TRUE(PlacementController::SamePlan(*keep.beaten, standing));

	rig.FeedFor(180.0);
	for (const ControllerAction& a : rig.log)
	{
		if (a.kind == Kind::StartTrial)
			EXPECT_TRUE(a.plan.iop_thread) << "the switch just kept was tried in reverse: " << a.reason;
	}
}

TEST(PlacementSwitch, TheIopAndVu1ThreadsAreNeverOfferedOff)
{
	// "VU1 thread off" lost every time it was tried, on every device (NFS Hot Pursuit 2 -4 to -21%, God of War II on the
	// RG 55G1 -17 and -18%, Spider-Man 3 -8 to -10%, up to -69% on the MQ65), and was never kept. Turning the IOP thread
	// off only puts its work back on the EE thread. Neither is a switch, on a heavy game or a light one where the EE
	// thread could carry the work.
	const HostView mq65 = View(kMq65);
	const Plan gow2 = StandingLayout(mq65, Fixed(true, false, true));
	for (const Demand& d : {Shape(49.74, 929, 810, 0, 791, 311), Shape(40.0, 300, 300, 0, 200, 100)})
	{
		const std::vector<Candidate> list = RankSwitches(mq65, d, {}, gow2);
		EXPECT_FALSE(HasSwitch(list, [](const Plan& p) { return !p.vu1_thread; }));
		EXPECT_FALSE(HasSwitch(list, [](const Plan& p) { return !p.iop_thread; }));
		EXPECT_TRUE(HasSwitch(list, [](const Plan& p) { return p.gs_split; }));
	}

	// The VU1 thread on, where the standing plan has it off, is still a switch.
	const Plan no_vu1 = StandingLayout(mq65, Fixed(false, false, false));
	EXPECT_TRUE(HasSwitch(RankSwitches(mq65, Shape(40.0, 300, 300, 0, 200, 100), {}, no_vu1), [](const Plan& p) { return p.vu1_thread; }));
}

TEST(PlacementSwitch, TheSplitIsTurnedOffOnlyWhereTheGsThreadCanCarryBoth)
{
	// Spider-Man 3 on the SD865 with the split: GS 405 and GS back 685 cannot go back on one thread.
	const HostView sd865 = View(kSd865);
	const Plan sm3 = StandingLayout(sd865, Fixed(false, true, true));
	EXPECT_FALSE(HasSwitch(RankSwitches(sd865, Shape(56.0, 685, 405, 685, 768, 0), {}, sm3), [](const Plan& p) { return !p.gs_split; }));
}

TEST(PlacementSwitch, TheIopThreadGoesOnlyWhereOneProcessorOfItsClassCarriesIt)
{
	// The IOP's work measured on the EE thread: 700 ms of A73 work a second is 1170 on an A53. With the split the four A73s
	// hold four frame threads, the IOP thread's standing place is the A53s, and it may not go there alone: not offered;
	// 200 may. Without the split an A73 is free and the IOP thread goes there whatever its work.
	const HostView mq65 = View(kMq65);
	const Plan split = StandingLayout(mq65, Fixed(false, true, true));
	ASSERT_FALSE(split.iop_thread);
	const auto on_a53s = [](const Plan& p) { return p.iop_thread && p.Mask(Thread::IOP) == 0x0F; };
	Demand d = Shape(40.0, 500, 300, 300, 400, 700);
	EXPECT_FALSE(HasSwitch(RankSwitches(mq65, d, {}, split), [](const Plan& p) { return p.iop_thread; })) << "its standing class only";
	d[Thread::IOP].work = At(200, 40.0);
	EXPECT_TRUE(HasSwitch(RankSwitches(mq65, d, {}, split), on_a53s));

	const Plan standing = StandingLayout(mq65, Fixed(false, false, true));
	d = Shape(40.0, 500, 600, 0, 400, 700);
	EXPECT_TRUE(HasSwitch(RankSwitches(mq65, d, {}, standing), [](const Plan& p) { return p.iop_thread && p.Mask(Thread::IOP) == 0xF0; }));
}

TEST(PlacementController, ASleepIsTriedOnlyWhereTheGroupSpinsEnoughToClearTheBar)
{
	// Spider-Man 3 on the SD865 at full speed: the GS back and VU1-for-work groups of busy threads spin a fraction of a
	// millisecond a frame against 50 ms of process CPU, so sleeping them cannot save 3%; trying them brought six visible
	// stutters in three runs. A group spinning 2.4 ms (4.8%) is tried.
	Rig rig;
	rig.limits = Fixed(false, true, true);
	rig.fps_of = [](const Plan&) { return 59.94; };
	rig.cpu_of = [](const Plan&) { return 50.0; };
	rig.demand = Shape(59.94, 685, 405, 685, 768, 0);
	rig.demand[Thread::GSBack].spin[static_cast<size_t>(WaitGroup::GSBack)] = 0.0004;
	rig.demand[Thread::VU1].spin[static_cast<size_t>(WaitGroup::VU1ForWork)] = 0.0006;
	rig.demand[Thread::GSFront].spin[static_cast<size_t>(WaitGroup::GSForWork)] = 0.0024;
	rig.Begin(StandingLayout(rig.host, rig.limits));
	rig.FeedFor(60.0);
	ASSERT_GE(rig.Count(Kind::StartTrial, TrialKind::Free), 1u);
	for (const ControllerAction& a : rig.log)
	{
		if (a.kind != Kind::StartTrial)
			continue;
		EXPECT_EQ(a.plan.WaitOf(WaitGroup::GSBack), Wait::Spin) << a.reason;
		EXPECT_EQ(a.plan.WaitOf(WaitGroup::VU1ForWork), Wait::Spin) << a.reason;
		EXPECT_EQ(a.plan.WaitOf(WaitGroup::GSForWork), Wait::Sleep) << a.reason;
	}
}

// ---- no trial moves a thread to another class ----

namespace
{
	// The RG 55G1: six A55s (cpu0-5) and two A78s (cpu6-7).
	const std::vector<u32> kRg55g1Caps = {439, 439, 439, 439, 439, 439, 1024, 1024};
} // namespace

TEST(PlacementController, AtFullSpeedNoTrialMovesAThreadToAnotherClass)
{
	// Burnout 3 and Shadow of the Colossus on the RG 55G1 at full speed: EE, GS and VU1 were on the two A78s, so the model
	// saw VU1 or the GS thread on the A55s as a saving, and the free trials that moved them there cost +48 to +70% CPU each,
	// 14 of 14 lost. Only wait groups are tried now. The three threads outnumber the A78s and run on the whole set.
	Rig rig;
	rig.host = View(kRg55g1Caps);
	rig.limits = Fixed(false, false, true);
	rig.fps_of = [](const Plan&) { return 59.94; };
	rig.cpu_of = [](const Plan&) { return 34.0; };
	rig.demand = Shape(59.94, 520, 470, 0, 380, 0);
	rig.demand[Thread::EE].spin[static_cast<size_t>(WaitGroup::FrameLimiter)] = At(150, 59.94);
	rig.demand[Thread::GSFront].spin[static_cast<size_t>(WaitGroup::GSForWork)] = At(250, 59.94);
	rig.demand[Thread::VU1].spin[static_cast<size_t>(WaitGroup::VU1ForWork)] = At(300, 59.94);
	const Plan standing = StandingLayout(rig.host, rig.limits);
	ASSERT_EQ(standing.Mask(Thread::VU1), 0xFFu);
	rig.Begin(standing);
	rig.FeedFor(240.0);
	for (const ControllerAction& a : rig.log)
	{
		if (a.kind == Kind::StartTrial)
			EXPECT_EQ(a.plan.masks, standing.masks) << a.reason;
	}
}

TEST(PlacementController, BelowFullSpeedNoTrialMovesAThreadToAnotherClass)
{
	// A slow game on a plan with the GS thread on the little cores, the structure fixed: nothing is tried.
	Rig rig;
	Plan slow = StandingLayout(rig.host, rig.limits);
	slow.masks[Idx(Thread::GSFront)] = 0x0F;
	slow.helper_mask = 0xFF;
	rig.fps_of = [](const Plan& p) { return GsOnFastCores(p) ? 45.0 : 36.0; };
	rig.Begin(slow);
	rig.FeedFor(120.0);
	EXPECT_EQ(rig.Count(Kind::StartTrial), 0u);
}

// ---- full speed: free changes ----

TEST(PlacementController, AtFullSpeedTheLimiterSleepsOnItsSpinAndEachWaitForWorkGetsALook)
{
	// The limiter spins 8 ms of 40 a frame: kept asleep with no look. Then the GS thread's wait for work (6 ms) and the
	// VU1 thread's (4 ms) are offered in turn, largest first, each on a look, each kept for its saving.
	Rig rig;
	rig.demand = LightDemand();
	rig.fps_of = [](const Plan&) { return 59.94; };
	rig.cpu_of = [](const Plan& p) {
		double cpu = 40.0;
		for (Wait w : p.waits)
			cpu -= (w == Wait::Sleep) ? 4.0 : 0.0;
		return cpu;
	};
	const Plan standing = StandingLayout(rig.host, rig.limits);
	rig.Begin(standing);

	const ControllerAction limiter = rig.FeedUntilAction();
	ASSERT_EQ(limiter.kind, Kind::Keep) << limiter.reason;
	EXPECT_EQ(limiter.trial, TrialKind::Free);
	EXPECT_TRUE(limiter.store);
	EXPECT_EQ(PlacementController::FreeDistance(limiter.plan, standing), 1) << "one change at a time";
	EXPECT_EQ(limiter.plan.WaitOf(WaitGroup::FrameLimiter), Wait::Sleep);
	EXPECT_NE(limiter.reason.find("with no look"), std::string::npos) << limiter.reason;
	EXPECT_NEAR(limiter.before - limiter.after, 8.0, 1e-9) << "its spin is its saving";

	for (const WaitGroup group : {WaitGroup::GSForWork, WaitGroup::VU1ForWork})
	{
		const ControllerAction start = rig.FeedUntilAction();
		ASSERT_EQ(start.kind, Kind::StartTrial) << start.reason;
		EXPECT_EQ(start.trial, TrialKind::Free);
		EXPECT_EQ(start.plan.WaitOf(group), Wait::Sleep) << start.reason;
		EXPECT_EQ(PlacementController::FreeDistance(start.plan, rig.ctl.TrialPlan().value()), 0);
		EXPECT_EQ(PlacementController::FreeDistance(start.plan, rig.ctl.Current()), 1) << "one change at a time";
		const ControllerAction keep = rig.FeedUntilAction();
		ASSERT_EQ(keep.kind, Kind::Keep) << keep.reason;
		EXPECT_LT(keep.after, keep.before);
	}
	EXPECT_EQ(rig.in_effect.WaitOf(WaitGroup::FrameLimiter), Wait::Sleep) << "the earlier keeps stay";
	EXPECT_EQ(rig.in_effect.WaitOf(WaitGroup::GSForWork), Wait::Sleep);
}

TEST(PlacementController, NoFreeTrialBelowFullSpeed)
{
	// A free trial is judged on processor time per frame at a frame rate the limiter holds fixed. Below full speed the
	// frame rate floats with the plan and there is no fixed rate to compare at, so none is tried: only after headroom
	// windows at full speed with no late frame. (The free trials in the RG 476H log ran in a stretch at full speed.)
	for (const double fps : {49.0, 54.5, 58.9})
	{
		Rig rig;
		rig.limits = Fixed(false, false, true);
		rig.demand = LightDemand();
		rig.fps_of = [fps](const Plan&) { return fps; };
		rig.Begin(StandingLayout(rig.host, rig.limits));
		rig.FeedFor(300.0);
		EXPECT_EQ(rig.Count(Kind::StartTrial, TrialKind::Free), 0u) << fps << " fps";
		EXPECT_EQ(rig.Count(Kind::Keep, TrialKind::Free), 0u) << fps << " fps";
	}
	Rig full;
	full.limits = Fixed(false, false, true);
	full.demand = LightDemand();
	full.fps_of = [](const Plan&) { return 59.94; };
	full.Begin(StandingLayout(full.host, full.limits));
	full.FeedFor(60.0);
	EXPECT_GE(full.Count(Kind::StartTrial, TrialKind::Free), 1u) << "the same game at full speed tries one";
}

TEST(PlacementController, ALookThatMissesIsTriedAgainNextBootAndThreeRuleItOff)
{
	// God of War II on the Duo: one look at the limiter's sleep read -2.3% against the 3% bar and was stored as not
	// helping; three other boots of the scene kept it at -4.6 to -7.2%. A look at a wait for work that misses is no
	// verdict: undone, not tried again that boot, counted for its set of sleeping waits, and tried again at the next. The
	// third look that misses rules it off.
	SleepCounts counts;
	for (int boot = 1; boot <= 4; boot++)
	{
		Rig rig;
		rig.demand = LookedDemand();
		rig.demand[Thread::VU1].spin = {};
		rig.fps_of = [](const Plan&) { return 59.94; };
		rig.cpu_of = [](const Plan&) { return 40.0; }; // the spin says less, the device says the same
		const Plan standing = StandingLayout(rig.host, rig.limits);
		rig.in_effect = standing;
		rig.ctl.Begin(standing, {}, counts, {});
		rig.FeedFor(300.0);
		const size_t looks = rig.Count(Kind::StartTrial, TrialKind::Free);
		if (boot <= 3)
		{
			ASSERT_EQ(looks, 1u) << "boot " << boot << ": one look a boot";
			const auto undo = std::find_if(rig.log.begin(), rig.log.end(), [](const ControllerAction& a) { return a.kind == Kind::Undo; });
			ASSERT_NE(undo, rig.log.end());
			EXPECT_FALSE(undo->remembered) << "not a loss: " << undo->reason;
			ASSERT_TRUE(undo->sleep_counts.has_value());
			counts = *undo->sleep_counts;
			Plan gs = standing;
			gs.waits[static_cast<size_t>(WaitGroup::GSForWork)] = Wait::Sleep;
			ASSERT_NE(EntryOf(counts, gs), nullptr);
			EXPECT_EQ(EntryOf(counts, gs)->misses, static_cast<uint32_t>(boot));
			EXPECT_EQ(EntryOf(counts, gs)->verdict, boot < 3 ? SleepVerdict::Undecided : SleepVerdict::Off) << undo->reason;
			EXPECT_NE(undo->reason.find(boot < 3 ? "tried again at the next boot" : "not helping"), std::string::npos) << undo->reason;
		}
		else
			EXPECT_EQ(looks, 0u) << "ruled off after three looks";
		EXPECT_TRUE(rig.ctl.Rejected().empty());
	}
}

TEST(PlacementController, AGroupWhoseLookMissedIsNotLookedAtAgainThatBootWhateverElseSleeps)
{
	// The GS thread's look misses while the limiter has no spin to offer; later the limiter's spin clears its bar and it
	// goes to sleep. The plan in effect is then another, but the GS thread's wait is not looked at again until the next
	// boot.
	Rig rig;
	rig.demand = LookedDemand();
	rig.demand[Thread::VU1].spin = {};
	rig.fps_of = [](const Plan&) { return 59.94; };
	rig.cpu_of = [](const Plan& p) { return p.WaitOf(WaitGroup::FrameLimiter) == Wait::Sleep ? 32.0 : 40.0; };
	rig.Begin(StandingLayout(rig.host, rig.limits));
	const ControllerAction look = rig.FeedUntilAction();
	ASSERT_EQ(look.kind, Kind::StartTrial) << look.reason;
	ASSERT_EQ(look.plan.WaitOf(WaitGroup::GSForWork), Wait::Sleep);
	ASSERT_EQ(rig.FeedUntilAction().kind, Kind::Undo);

	rig.demand[Thread::EE].spin[static_cast<size_t>(WaitGroup::FrameLimiter)] = 0.008;
	rig.FeedFor(300.0);
	EXPECT_EQ(rig.in_effect.WaitOf(WaitGroup::FrameLimiter), Wait::Sleep) << "the limiter went to sleep";
	size_t gs_looks = 0;
	for (const ControllerAction& a : rig.log)
		gs_looks += a.kind == Kind::StartTrial && a.plan.WaitOf(WaitGroup::GSForWork) == Wait::Sleep;
	EXPECT_EQ(gs_looks, 1u);
}

TEST(PlacementController, ALookThatMeasuredNoProcessorTimeIsNotAMiss)
{
	// A look whose windows carried no processor time measured nothing: undone, not counted against the sleep, and
	// tried again after the cancel backoff in the same boot.
	Rig rig;
	rig.demand = LookedDemand();
	rig.demand[Thread::VU1].spin = {};
	rig.fps_of = [](const Plan&) { return 59.94; };
	rig.cpu_known = [](const Plan& p) { return p.WaitOf(WaitGroup::GSForWork) == Wait::Spin; };
	rig.Begin(StandingLayout(rig.host, rig.limits));
	ASSERT_EQ(rig.FeedUntilAction().kind, Kind::StartTrial);
	const ControllerAction undo = rig.FeedUntilAction();
	ASSERT_EQ(undo.kind, Kind::Undo) << undo.reason;
	EXPECT_FALSE(undo.remembered);
	EXPECT_EQ(undo.reason.find("without the saving"), std::string::npos) << undo.reason;
	for (const SleepEntry& e : rig.counts.value_or(SleepCounts{}).sleeps)
		EXPECT_EQ(e.misses, 0u) << undo.reason;
	rig.FeedFor(120.0);
	EXPECT_GE(rig.Count(Kind::StartTrial, TrialKind::Free), 2u) << "tried again that boot";
}

TEST(PlacementController, AFreeTrialUndoneForItsLongestFrameSaysSoAndNamesTheChange)
{
	// Burnout 3 on the RG 55G1 and Spider-Man 3 on the SD865: "undone: CPU 34.34 -> 32.08 ms per frame (-6.6%, needs -3%),
	// longest frame 19.38 -> 21.25 ms" reads like a pass. The saving cleared its bar; the longest frame rose over its
	// 1 ms slack. The line says that, and names what was tried.
	Rig rig;
	rig.demand = LookedDemand();
	rig.fps_of = [](const Plan&) { return 59.94; };
	const auto sleeps = [](const Plan& p) {
		return std::any_of(p.waits.begin(), p.waits.end(), [](Wait w) { return w == Wait::Sleep; });
	};
	rig.cpu_of = [&](const Plan& p) { return sleeps(p) ? 36.0 : 40.0; };
	rig.longest_of = [&](const Plan& p) { return sleeps(p) ? 19.0 : 16.7; };
	rig.Begin(StandingLayout(rig.host, rig.limits));
	ASSERT_EQ(rig.FeedUntilAction().kind, Kind::StartTrial);
	const ControllerAction undo = rig.FeedUntilAction();
	ASSERT_EQ(undo.kind, Kind::Undo);
	EXPECT_EQ(undo.reason.find("needs"), std::string::npos) << undo.reason;
	EXPECT_NE(undo.reason.find("longest frame"), std::string::npos) << undo.reason;
	EXPECT_NE(undo.reason.find("over the 1.0 ms allowed"), std::string::npos) << undo.reason;
	EXPECT_NE(undo.reason.find("tried: "), std::string::npos) << undo.reason;
	EXPECT_NE(undo.reason.find("asleep"), std::string::npos) << undo.reason;
}

TEST(PlacementController, AFreeTrialsLongestFrameAllowanceFollowsTheBaselinesOwnSpread)
{
	// Spider-Man 3 on the SD865 runs 30 ms frames whose longest frame per window moves by a millisecond or more on its
	// own. A sleep that saved 5.5% of the CPU was rejected for good for 30.28 -> 31.86 ms against a fixed 1.0 ms. The
	// allowance is now twice the baseline's own spread of the window maxima, as the frame-rate bar is, with 1.0 ms as
	// the floor.
	const auto sleeps = [](const Plan& p) {
		return std::any_of(p.waits.begin(), p.waits.end(), [](Wait w) { return w == Wait::Sleep; });
	};
	const auto run = [&](std::vector<double> spinning, double rise) {
		Rig rig;
		rig.demand = LookedDemand();
		rig.fps_of = [](const Plan&) { return 59.94; };
		rig.cpu_of = [&](const Plan& p) { return sleeps(p) ? 38.7 : 40.9; };
		size_t k = 0;
		rig.longest_of = [&, spinning, rise](const Plan& p) { return spinning[k++ % spinning.size()] + (sleeps(p) ? rise : 0.0); };
		rig.Begin(StandingLayout(rig.host, rig.limits));
		EXPECT_EQ(rig.FeedUntilAction().kind, Kind::StartTrial);
		return rig.FeedUntilAction();
	};

	// Maxima spreading 29 to 32 ms: about 1.5 ms of spread, so an allowance of about 3 ms. A rise of 1.6 ms is kept.
	const ControllerAction wide = run({29.0, 31.0, 30.0, 32.0, 29.5, 31.5}, 1.6);
	EXPECT_EQ(wide.kind, Kind::Keep) << wide.reason;

	// Maxima that hold within a tenth of a millisecond: the floor of 1.0 ms stands, and the same rise is undone.
	const ControllerAction calm = run({30.2, 30.3, 30.25, 30.3}, 1.6);
	ASSERT_EQ(calm.kind, Kind::Undo) << calm.reason;
	EXPECT_NE(calm.reason.find("over the 1.0 ms allowed"), std::string::npos) << calm.reason;
}

TEST(PlacementController, AStructuralUndoNamesTheSwitch)
{
	Rig rig;
	rig.limits = {};
	rig.Begin(StandingLayout(rig.host, rig.limits));
	const ControllerAction start = rig.FeedUntilAction();
	ASSERT_EQ(start.kind, Kind::StartTrial);
	const ControllerAction undo = rig.FeedUntilAction();
	ASSERT_EQ(undo.kind, Kind::Undo);
	const char* name = start.plan.iop_thread ? "tried: the IOP thread on" : start.plan.gs_split ? "tried: the GS split on" : "tried: the VU1 thread off";
	EXPECT_NE(undo.reason.find(name), std::string::npos) << undo.reason;
}

namespace
{
	// A kept limiter sleep that saves 10% of the process's CPU, on a game at full speed.
	Plan LimiterAsleep(Rig& rig)
	{
		rig.demand = LightDemand();
		rig.demand[Thread::GSFront].spin = {};
		rig.demand[Thread::VU1].spin = {};
		rig.fps_of = [](const Plan&) { return 59.94; };
		rig.cpu_of = [](const Plan& p) { return p.WaitOf(WaitGroup::FrameLimiter) == Wait::Sleep ? 36.0 : 40.0; };
		Plan p = StandingLayout(rig.host, rig.limits);
		p.waits[static_cast<size_t>(WaitGroup::FrameLimiter)] = Wait::Sleep;
		return p;
	}

	void BeginOn(Rig& rig, const Plan& plan, const SleepCounts& counts)
	{
		rig.in_effect = plan;
		rig.ctl.Begin(plan, {}, counts, rig.pool);
	}

	/// The limiter's oversleep in a 0.5 s window at 60 fps: 0.05 ms at each of its other 59 waits, the way a sleep to
	/// the deadline at 1 us of timer slack wakes, and `largest` at one.
	std::array<Oversleep, kWaitGroupCount> LimiterOverslept(double largest)
	{
		std::array<Oversleep, kWaitGroupCount> o{};
		Oversleep& l = o[static_cast<size_t>(WaitGroup::FrameLimiter)];
		l.largest_ms = std::max(largest, 0.05);
		l.total_ms = 59 * 0.05 + largest;
		return o;
	}

	/// The limiter's oversleep as LimiterOverslept, and the GS thread's wait for work's: `gs_largest` at one of its
	/// waits, 84 ms over the window in all, the way its thousands of sleeps a window wake on the RG 477V.
	std::array<Oversleep, kWaitGroupCount> GsAndLimiterOverslept(double limiter_largest, double gs_largest)
	{
		std::array<Oversleep, kWaitGroupCount> o = LimiterOverslept(limiter_largest);
		Oversleep& g = o[static_cast<size_t>(WaitGroup::GSForWork)];
		g.largest_ms = gs_largest;
		g.total_ms = 84.0;
		return o;
	}

	Plan WithGsAsleep(Plan p)
	{
		p.waits[static_cast<size_t>(WaitGroup::GSForWork)] = Wait::Sleep;
		return p;
	}
} // namespace

TEST(PlacementController, ALateWindowCountsAgainstASleepOnlyWhereItsWaitsOversleptTheFramesExcess)
{
	// Spider-Man 3 at 30 fps, its usual longest frame 31.5 ms, two vsyncs to a frame. A late window counts against the
	// limiter's sleep only when the limiter overslept in one frame at least what the longest frame is over the usual one,
	// and at least 1 ms. Counting drops nothing and says nothing.
	struct Case
	{
		double longest;
		double largest;
		bool counted;
		const char* what;
	};
	const Case cases[] = {
		{46.0, 0.0, false, "the Duo at 103 s: the game's 46 ms frame, the limiter on time"},
		{31.5, 0.0, false, "the SD865 at 104 s: late with a frame of the usual length, the limiter on time"},
		{46.0, 8.0, false, "8 ms overslept cannot have made a frame 14.5 ms over the usual"},
		{46.0, 15.0, true, "15 ms overslept covers the 14.5 ms"},
		{31.5, 0.6, false, "under the floor"},
		{33.0, 1.5, true, "1.5 ms overslept covers a frame 1.5 ms over the usual"},
	};
	for (const Case& c : cases)
	{
		Rig rig;
		const Plan asleep = LimiterAsleep(rig);
		double longest = 31.5;
		bool late_now = false;
		double largest = 0;
		rig.longest_of = [&](const Plan&) { return longest; };
		rig.late_of = [&](const Plan&) { return std::exchange(late_now, false); };
		rig.overslept_of = [&](const Plan&) { return LimiterOverslept(std::exchange(largest, 0.0)); };
		BeginOn(rig, asleep, {});
		rig.FeedFor(30.0);
		late_now = true;
		longest = c.longest;
		largest = c.largest;
		const ControllerAction a = rig.Feed();
		EXPECT_EQ(a.kind, Kind::None) << c.what << ": " << a.reason;
		EXPECT_TRUE(a.reason.empty()) << c.what << ": " << a.reason;
		longest = 31.5;
		rig.FeedFor(15.0);
		ASSERT_TRUE(rig.counts.has_value()) << c.what;
		const SleepEntry* e = EntryOf(*rig.counts, asleep);
		ASSERT_NE(e, nullptr) << c.what;
		EXPECT_EQ(e->asleep.late, c.counted ? 1u : 0u) << c.what;
		EXPECT_GE(e->asleep.windows, 60u) << c.what;
		EXPECT_EQ(rig.in_effect.waits, asleep.waits) << c.what << ": a count drops nothing";
		EXPECT_TRUE(rig.log.empty()) << c.what << ": " << rig.log.front().reason;
	}
}

TEST(PlacementController, ASleepIsBlamedForALateFrameOnlyForWhatItOversleptPastItsOwnUsual)
{
	// God of War II on the RG 477V with the limiter and the GS thread's wait for work asleep, at 60 fps: the GS wait's
	// wake-ups put the plan's oversleep in a frame at 5.6 to 6.3 ms in every window. A late window with a frame of the
	// usual length and 6.3 ms of oversleep is that set's ordinary: not counted. The limiter waking 8 ms late in one is
	// not ordinary: counted.
	Rig rig;
	const Plan asleep = WithGsAsleep(LimiterAsleep(rig));
	static constexpr double gs_cycle[] = {2.6, 3.0, 2.8, 3.2, 2.9, 3.3};
	size_t k = 0;
	bool late_now = false;
	double gs_largest = 0, limiter_largest = 0;
	rig.late_of = [&](const Plan&) { return std::exchange(late_now, false); };
	rig.overslept_of = [&](const Plan&) {
		const double gs = gs_largest > 0 ? std::exchange(gs_largest, 0.0) : gs_cycle[k++ % std::size(gs_cycle)];
		return GsAndLimiterOverslept(std::exchange(limiter_largest, 0.0), gs);
	};
	BeginOn(rig, asleep, {});
	rig.FeedFor(30.0);
	late_now = true;
	gs_largest = 3.35;
	rig.Feed();
	rig.FeedFor(15.0);
	ASSERT_TRUE(rig.counts.has_value());
	ASSERT_NE(EntryOf(*rig.counts, asleep), nullptr);
	EXPECT_EQ(EntryOf(*rig.counts, asleep)->asleep.late, 0u) << "6.3 ms is what this set oversleeps in any window";

	late_now = true;
	limiter_largest = 8.0;
	rig.Feed();
	rig.FeedFor(15.0);
	EXPECT_EQ(EntryOf(*rig.counts, asleep)->asleep.late, 1u) << "the limiter 8 ms late is past the set's usual";
	EXPECT_EQ(rig.in_effect.waits, asleep.waits) << "a count drops nothing";
	EXPECT_TRUE(rig.log.empty()) << rig.log.front().reason;
}

TEST(PlacementController, NothingCountsAgainstASleepBeforeItsUsualOversleepIsKnown)
{
	// 1 s after the boot's settle the sleeping waits have too few ordinary windows to say what they usually oversleep:
	// a late window then counts nothing, however late they woke (the limiter 15 ms late under a 46 ms frame). The same
	// late window counts once they have them.
	Rig rig;
	const Plan asleep = LimiterAsleep(rig);
	double longest = 31.5;
	bool late_now = false;
	double largest = 0;
	rig.longest_of = [&](const Plan&) { return longest; };
	rig.late_of = [&](const Plan&) { return std::exchange(late_now, false); };
	rig.overslept_of = [&](const Plan&) { return LimiterOverslept(std::exchange(largest, 0.0)); };
	BeginOn(rig, asleep, {});
	rig.FeedFor(ControllerPolicy{}.settle_heavy_seconds + 1.0);
	late_now = true;
	longest = 46.0;
	largest = 15.0;
	rig.Feed();
	longest = 31.5;
	rig.FeedFor(30.0);
	ASSERT_TRUE(rig.counts.has_value());
	ASSERT_NE(EntryOf(*rig.counts, asleep), nullptr);
	EXPECT_EQ(EntryOf(*rig.counts, asleep)->asleep.late, 0u);

	late_now = true;
	longest = 46.0;
	largest = 15.0;
	rig.Feed();
	longest = 31.5;
	rig.FeedFor(15.0);
	EXPECT_EQ(EntryOf(*rig.counts, asleep)->asleep.late, 1u);
}

TEST(PlacementController, EachSetOfSleepingWaitsIsJudgedAgainstItsOwnUsualOversleep)
{
	// With the GS thread's wait for work asleep beside it the limiter wakes 2.4 to 3 ms late in every window; asleep
	// alone, 0.1 to 0.3 ms. A change of the sleeping waits starts the usual over: with both asleep a late window with
	// the limiter 3 ms late is ordinary, and once the limiter sleeps alone again, 2 ms late is far past its usual and
	// counts, though the set before it reached 3 ms 20 s earlier.
	Rig rig;
	const Plan limiter = LimiterAsleep(rig);
	const Plan both = WithGsAsleep(limiter);
	static constexpr double alone_cycle[] = {0.1, 0.3, 0.2};
	static constexpr double both_cycle[] = {2.4, 2.8, 2.6, 3.0};
	size_t k = 0;
	bool late_now = false;
	double largest = 0;
	rig.late_of = [&](const Plan&) { return std::exchange(late_now, false); };
	rig.overslept_of = [&](const Plan& p) {
		const bool gs = p.WaitOf(WaitGroup::GSForWork) == Wait::Sleep;
		const double usual = gs ? both_cycle[k++ % std::size(both_cycle)] : alone_cycle[k++ % std::size(alone_cycle)];
		const double l = largest > 0 ? std::exchange(largest, 0.0) : usual;
		return gs ? GsAndLimiterOverslept(l, 2.0) : LimiterOverslept(l);
	};
	BeginOn(rig, limiter, {});
	rig.FeedFor(30.0);
	rig.in_effect = both;
	rig.FeedFor(30.0);
	late_now = true;
	largest = 3.0;
	rig.Feed();
	rig.FeedFor(5.0);
	rig.in_effect = limiter;
	rig.FeedFor(20.0);
	late_now = true;
	largest = 2.0;
	rig.Feed();
	rig.FeedFor(15.0);
	ASSERT_TRUE(rig.counts.has_value());
	ASSERT_NE(EntryOf(*rig.counts, both), nullptr);
	ASSERT_NE(EntryOf(*rig.counts, limiter), nullptr);
	EXPECT_EQ(EntryOf(*rig.counts, both)->asleep.late, 0u) << "3 ms is what the limiter oversleeps beside the GS sleep";
	EXPECT_EQ(EntryOf(*rig.counts, limiter)->asleep.late, 1u) << "2 ms is far past what it oversleeps alone";
	EXPECT_TRUE(rig.log.empty()) << rig.log.front().reason;
}

TEST(PlacementController, ASleepUnderWhichEveryWindowIsLateIsJudgedByItsWholeOversleep)
{
	// The limiter 3 ms late into every frame and every window late while it sleeps, the frames of the usual length: the
	// set has no window without a late frame to learn its usual from. After twice the windows the usual needs it is
	// judged by its whole oversleep, and ruled off after its spin look, where no window is late.
	Rig rig;
	const Plan asleep = LimiterAsleep(rig);
	rig.late_of = [](const Plan& p) { return p.WaitOf(WaitGroup::FrameLimiter) == Wait::Sleep; };
	rig.overslept_of = [](const Plan&) { return LimiterOverslept(3.0); };
	BeginOn(rig, asleep, {});
	std::optional<ControllerAction> off;
	size_t lines = 0;
	for (double t = 0; t < 600.0 && !off; t += 0.5)
	{
		const ControllerAction a = rig.Feed();
		lines += !a.reason.empty();
		const SleepEntry* e = a.sleep_counts ? EntryOf(*a.sleep_counts, asleep) : nullptr;
		if (e && e->verdict == SleepVerdict::Off)
			off = a;
	}
	ASSERT_TRUE(off.has_value());
	EXPECT_EQ(lines, 2u) << "two lines, the spin look's and the verdict's";
	EXPECT_EQ(off->plan.WaitOf(WaitGroup::FrameLimiter), Wait::Spin);
	const SleepEntry& e = *EntryOf(*off->sleep_counts, asleep);
	const uint32_t wait = 2 * ControllerPolicy{}.oversleep_min_windows;
	EXPECT_EQ(e.asleep.late, e.asleep.windows - wait) << "nothing counted in the first " << wait << " windows";
	EXPECT_EQ(rig.in_effect.WaitOf(WaitGroup::FrameLimiter), Wait::Spin);
}

namespace
{
	/// God of War II on the RG 55G1 at 98 to 99% speed: a window in five misses a vsync with a frame of the usual
	/// length, asleep and (where `spin_late`) spinning alike. Asleep, the limiter wakes 15 ms late into one of those
	/// windows in ten: counted, three in 75 s. Feeds until the controller spins the limiter to compare (that action),
	/// or 600 s.
	std::optional<ControllerAction> FeedUntilSpinLook(Rig& rig, bool spin_late, int& k, bool& late)
	{
		rig.late_of = [&k, &late, spin_late](const Plan& p) {
			const bool asleep = p.WaitOf(WaitGroup::FrameLimiter) == Wait::Sleep;
			return late = (++k % 5 == 0) && (asleep || spin_late);
		};
		rig.overslept_of = [&k, &late](const Plan& p) {
			const bool asleep = p.WaitOf(WaitGroup::FrameLimiter) == Wait::Sleep;
			return LimiterOverslept(asleep && late && k % 50 == 0 ? 15.0 : 0.0);
		};
		for (double t = 0; t < 600.0; t += 0.5)
		{
			const ControllerAction a = rig.Feed();
			if (a.kind == Kind::Undo && a.plan.WaitOf(WaitGroup::FrameLimiter) == Wait::Spin)
				return std::nullopt; // ruled off without a look
			if (a.kind == Kind::StartTrial && a.plan.WaitOf(WaitGroup::FrameLimiter) == Wait::Spin)
				return a;
		}
		return std::nullopt;
	}
} // namespace

TEST(PlacementController, ASleepIsNotRuledOffForLateFramesSpinningHasAsOften)
{
	// The counts would rule the limiter's sleep off, but spinning it in the same stretch of game misses vsyncs as
	// often: the sleep stays, its recent counted late frames are cleared and its windows kept.
	Rig rig;
	const Plan asleep = LimiterAsleep(rig);
	int k = 0;
	bool late = false;
	BeginOn(rig, asleep, {});
	const std::optional<ControllerAction> look = FeedUntilSpinLook(rig, true, k, late);
	ASSERT_TRUE(look.has_value()) << "a spin look before any rule-off";
	ASSERT_TRUE(look->sleep_counts.has_value());
	const uint32_t windows = EntryOf(*look->sleep_counts, asleep)->asleep.windows;
	const ControllerAction end = rig.FeedUntilAction(400.0);
	EXPECT_EQ(end.kind, Kind::Undo) << end.reason;
	EXPECT_EQ(end.plan.WaitOf(WaitGroup::FrameLimiter), Wait::Sleep) << end.reason;
	ASSERT_TRUE(end.sleep_counts.has_value()) << end.reason;
	const SleepEntry& e = *EntryOf(*end.sleep_counts, asleep);
	EXPECT_EQ(e.verdict, SleepVerdict::Undecided);
	EXPECT_EQ(e.recent, (std::array<uint32_t, kOffLateFrames>{})) << "the recent counted late frames are cleared";
	EXPECT_EQ(e.asleep.windows, windows) << "the look's windows count toward no sleep, and the sleep's are kept";
	rig.FeedFor(30.0);
	EXPECT_EQ(rig.in_effect.WaitOf(WaitGroup::FrameLimiter), Wait::Sleep);
}

TEST(PlacementController, ASleepIsRuledOffForLateFramesAfterASpinLookWithFewer)
{
	// The same game, late only while the limiter sleeps: the spin look has no late window, and the sleep is ruled off.
	Rig rig;
	const Plan asleep = LimiterAsleep(rig);
	int k = 0;
	bool late = false;
	BeginOn(rig, asleep, {});
	const std::optional<ControllerAction> look = FeedUntilSpinLook(rig, false, k, late);
	ASSERT_TRUE(look.has_value()) << "a spin look before any rule-off";
	const ControllerAction end = rig.FeedUntilAction(400.0);
	EXPECT_EQ(end.kind, Kind::Undo) << end.reason;
	EXPECT_EQ(end.plan.WaitOf(WaitGroup::FrameLimiter), Wait::Spin) << end.reason;
	EXPECT_TRUE(end.store);
	ASSERT_TRUE(end.sleep_counts.has_value());
	EXPECT_EQ(EntryOf(*end.sleep_counts, asleep)->verdict, SleepVerdict::Off);
	EXPECT_NE(end.reason.find("off for good"), std::string::npos) << end.reason;
	rig.FeedFor(60.0);
	EXPECT_EQ(rig.in_effect.WaitOf(WaitGroup::FrameLimiter), Wait::Spin);
}

TEST(PlacementController, AVoidedSpinLookDecidesNothing)
{
	// A state load during the spin look: the sleep is put back, and its counts stay as they were.
	Rig rig;
	const Plan asleep = LimiterAsleep(rig);
	int k = 0;
	bool late = false;
	BeginOn(rig, asleep, {});
	const std::optional<ControllerAction> look = FeedUntilSpinLook(rig, false, k, late);
	ASSERT_TRUE(look.has_value()) << "a spin look before any rule-off";
	const SleepEntry before = *EntryOf(*look->sleep_counts, asleep);
	rig.FeedFor(20.0);
	const std::optional<ControllerAction> cut = rig.ctl.OnDisturbance(Disturbance::SceneBreak);
	ASSERT_TRUE(cut.has_value());
	rig.Carry(*cut);
	EXPECT_EQ(cut->kind, Kind::Undo) << cut->reason;
	EXPECT_EQ(rig.in_effect.WaitOf(WaitGroup::FrameLimiter), Wait::Sleep) << cut->reason;
	ASSERT_TRUE(cut->sleep_counts.has_value());
	const SleepEntry& after = *EntryOf(*cut->sleep_counts, asleep);
	EXPECT_EQ(after.verdict, SleepVerdict::Undecided);
	EXPECT_EQ(after.recent, before.recent) << "nothing decided";
	EXPECT_EQ(after.asleep, before.asleep);
}

TEST(PlacementController, ASleepIsRuledOffOnThreeCountedLateFramesAtLeastOnceInFiveMinutes)
{
	// A late frame the limiter's oversleep covers in one window in 40 under the sleep: ruled off once it has 300 windows
	// and three such frames, in one line, and not tried again on this boot or the next.
	Rig rig;
	const Plan asleep = LimiterAsleep(rig);
	int k = 0;
	bool late = false;
	rig.late_of = [&](const Plan& p) { return late = p.WaitOf(WaitGroup::FrameLimiter) == Wait::Sleep && ++k % 40 == 0; };
	rig.longest_of = [&](const Plan&) { return late ? 46.0 : 31.5; };
	rig.overslept_of = [&](const Plan&) { return LimiterOverslept(late ? 15.0 : 0.0); };
	BeginOn(rig, asleep, {});
	std::optional<ControllerAction> off;
	size_t lines = 0;
	for (double t = 0; t < 1500.0 && !off; t += 0.5)
	{
		const ControllerAction a = rig.Feed();
		lines += !a.reason.empty();
		const SleepEntry* e = a.sleep_counts ? EntryOf(*a.sleep_counts, asleep) : nullptr;
		if (e && e->verdict == SleepVerdict::Off)
			off = a;
	}
	ASSERT_TRUE(off.has_value());
	EXPECT_EQ(lines, 2u) << "two lines, the spin look's and the verdict's";
	EXPECT_EQ(off->kind, Kind::Undo) << off->reason;
	const SleepEntry& e = *EntryOf(*off->sleep_counts, asleep);
	EXPECT_GE(e.asleep.late, 3u);
	EXPECT_GE(e.asleep.windows, 300u);
	EXPECT_TRUE(off->store);
	EXPECT_EQ(off->plan.WaitOf(WaitGroup::FrameLimiter), Wait::Spin);
	EXPECT_NE(off->reason.find("off for good"), std::string::npos) << off->reason;

	// Off for good: not tried again, on this boot or the next.
	const size_t before = rig.log.size();
	rig.FeedFor(300.0);
	for (size_t i = before; i < rig.log.size(); i++)
		EXPECT_FALSE(rig.log[i].kind == Kind::StartTrial && rig.log[i].plan.WaitOf(WaitGroup::FrameLimiter) == Wait::Sleep) << rig.log[i].reason;
	EXPECT_EQ(rig.in_effect.WaitOf(WaitGroup::FrameLimiter), Wait::Spin);
	Rig next;
	LimiterAsleep(next);
	BeginOn(next, StandingLayout(next.host, next.limits), *off->sleep_counts);
	next.FeedFor(300.0);
	for (const ControllerAction& a : next.log)
		EXPECT_FALSE(a.kind == Kind::StartTrial && a.plan.WaitOf(WaitGroup::FrameLimiter) == Wait::Sleep) << a.reason;

	// Counted late frames rarer than once in 5 min of play rule nothing off.
	Rig rare;
	LimiterAsleep(rare);
	k = 0;
	rare.late_of = [&](const Plan& p) { return late = p.WaitOf(WaitGroup::FrameLimiter) == Wait::Sleep && ++k % 700 == 0; };
	rare.longest_of = [&](const Plan&) { return late ? 46.0 : 31.5; };
	rare.overslept_of = [&](const Plan&) { return LimiterOverslept(late ? 15.0 : 0.0); };
	BeginOn(rare, asleep, {});
	rare.FeedFor(3000.0);
	EXPECT_TRUE(rare.log.empty()) << rare.log.front().reason;
	ASSERT_TRUE(rare.counts.has_value());
	EXPECT_GE(EntryOf(*rare.counts, asleep)->asleep.late, 8u);
	EXPECT_EQ(EntryOf(*rare.counts, asleep)->verdict, SleepVerdict::Undecided);
}

TEST(PlacementController, ASleepThatTurnsBadAfterALongCleanRecordIsRuledOffOnItsRecentLateFrames)
{
	// 20 hours of clean play asleep on a layout, then a scene where the limiter oversleeps into a late frame every 30
	// s. A rate over the whole record would need some 270 of them, over two hours of stutter: the last three counted
	// late frames call the spin look, which decides, within minutes (the look needs a stretch asleep with 12 late
	// windows, here its longest, 600 windows).
	Rig rig;
	const Plan asleep = LimiterAsleep(rig);
	SleepCounts record;
	record.sleeps.push_back({asleep.waits, {0, 144000}, SleepVerdict::Undecided});
	int k = 0;
	bool late = false;
	rig.late_of = [&](const Plan& p) { return late = p.WaitOf(WaitGroup::FrameLimiter) == Wait::Sleep && ++k % 60 == 0; };
	rig.longest_of = [&](const Plan&) { return late ? 46.0 : 31.5; };
	rig.overslept_of = [&](const Plan&) { return LimiterOverslept(late ? 15.0 : 0.0); };
	BeginOn(rig, asleep, record);
	rig.FeedFor(900.0);
	ASSERT_TRUE(rig.counts.has_value());
	EXPECT_EQ(EntryOf(*rig.counts, asleep)->verdict, SleepVerdict::Off);
	EXPECT_EQ(rig.in_effect.WaitOf(WaitGroup::FrameLimiter), Wait::Spin);
	EXPECT_LE(EntryOf(*rig.counts, asleep)->asleep.late, 12u) << "within its first dozen counted late frames";
}

TEST(PlacementController, TheLogSaysOneLinePerVerdictNeverOnePerWindow)
{
	// Spider-Man 3's night scene on the SD865 runs at 96% with the limiter asleep, and every window is late: a line per late
	// window was 101 to 136 lines a boot. Here the limiter, rarely due to sleep below full speed, wakes on time: nothing is
	// counted and nothing is said.
	Rig rig;
	const Plan asleep = LimiterAsleep(rig);
	rig.late_of = [](const Plan&) { return true; };
	rig.fps_of = [](const Plan&) { return 57.5; };
	rig.longest_of = [](const Plan&) { return 33.4; };
	BeginOn(rig, asleep, {});
	size_t said = 0;
	for (double t = 0; t < 600.0; t += 0.5)
		said += !rig.Feed().reason.empty();
	EXPECT_EQ(said, 0u);
	EXPECT_EQ(rig.in_effect.waits, asleep.waits);
	ASSERT_TRUE(rig.counts.has_value());
	EXPECT_EQ(EntryOf(*rig.counts, asleep)->asleep.late, 0u);
	EXPECT_GE(EntryOf(*rig.counts, asleep)->asleep.windows, 1100u);

	// The same scene with every late frame overslept, and none while the limiter spins: two lines, the spin look's and
	// the verdict's, and nothing after them.
	Rig off;
	LimiterAsleep(off);
	off.late_of = [](const Plan& p) { return p.WaitOf(WaitGroup::FrameLimiter) == Wait::Sleep; };
	off.fps_of = [](const Plan&) { return 57.5; };
	off.longest_of = [](const Plan&) { return 33.4; };
	off.overslept_of = [](const Plan&) { return LimiterOverslept(4.0); };
	BeginOn(off, asleep, {});
	said = 0;
	for (double t = 0; t < 600.0; t += 0.5)
		said += !off.Feed().reason.empty();
	EXPECT_EQ(said, 2u);
	EXPECT_EQ(off.in_effect.WaitOf(WaitGroup::FrameLimiter), Wait::Spin);
}

TEST(PlacementController, TheCountsAreCarriedAcrossBootsAndABootStartsWithItsUndecidedSleepOn)
{
	// Burnout 3 on the RG 55G1, chain c2: the sleep kept in the first boot, nothing late in the second, a 30.7 ms frame (21
	// ms usual) 12 s into the third, made by a screenshot with the limiter on time. The counts go on from the earlier
	// boots, every boot starts asleep, and the screenshot's frame is not the sleep's.
	Rig first;
	const Plan asleep = LimiterAsleep(first);
	first.Begin(StandingLayout(first.host, first.limits));
	std::optional<Plan> kept;
	for (double t = 0; t < 120.0; t += 0.5)
	{
		const ControllerAction a = first.Feed();
		if (a.kind == Kind::Keep)
			kept = a.plan;
	}
	ASSERT_TRUE(kept.has_value());
	ASSERT_EQ(kept->waits, asleep.waits);
	ASSERT_TRUE(first.counts.has_value());

	Rig second;
	LimiterAsleep(second);
	BeginOn(second, *kept, *first.counts);
	const uint32_t before = EntryOf(*first.counts, asleep)->asleep.windows;
	second.FeedFor(90.0);
	EXPECT_TRUE(second.log.empty());
	ASSERT_TRUE(second.counts.has_value());
	EXPECT_GE(EntryOf(*second.counts, asleep)->asleep.windows, before + 160u) << "the asleep count goes on from the record";

	Rig third;
	LimiterAsleep(third);
	BeginOn(third, *kept, *second.counts);
	int k = 0;
	third.late_of = [&](const Plan&) { return ++k == 25; };
	third.longest_of = [&](const Plan&) { return k == 25 ? 30.7 : 20.5; };
	third.FeedFor(90.0);
	EXPECT_TRUE(third.log.empty());
	EXPECT_EQ(third.in_effect.WaitOf(WaitGroup::FrameLimiter), Wait::Sleep);
	EXPECT_EQ(EntryOf(*third.counts, asleep)->asleep.late, 0u);
}

TEST(PlacementController, AKeptSleepCarriesTheCountsToStore)
{
	// The limiter's, kept with no look, and a wait for work's, kept on its look, whose windows are the sleep's.
	Rig rig;
	rig.demand = LightDemand();
	rig.demand[Thread::VU1].spin = {};
	rig.fps_of = [](const Plan&) { return 59.94; };
	rig.cpu_of = [](const Plan& p) { return p.WaitOf(WaitGroup::GSForWork) == Wait::Sleep ? 30.0 : 40.0; };
	rig.Begin(StandingLayout(rig.host, rig.limits));
	rig.FeedFor(120.0);
	std::vector<ControllerAction> keeps;
	for (const ControllerAction& a : rig.log)
	{
		if (a.kind == Kind::Keep)
			keeps.push_back(a);
	}
	ASSERT_EQ(keeps.size(), 2u);
	ASSERT_EQ(keeps[0].plan.WaitOf(WaitGroup::FrameLimiter), Wait::Sleep);
	ASSERT_EQ(keeps[1].plan.WaitOf(WaitGroup::GSForWork), Wait::Sleep);
	for (const ControllerAction& keep : keeps)
	{
		ASSERT_TRUE(keep.sleep_counts.has_value()) << keep.reason;
		ASSERT_NE(EntryOf(*keep.sleep_counts, keep.plan), nullptr) << keep.reason;
	}
	EXPECT_GT(EntryOf(*keeps[1].sleep_counts, keeps[1].plan)->asleep.windows, 0u) << "the look's windows are the sleep's";
}

TEST(PlacementController, AStoredSleepingWaitSurvivesTheHitchOfABootOrAStateLoad)
{
	// God of War II on the SD865 booted on its stored plan with the GS-for-work group asleep, and the boot hitch a
	// second later threw it away. The hitch's late frames are not counted, however late its waits woke.
	Rig rig;
	rig.demand = LookedDemand();
	rig.demand[Thread::VU1].spin = {};
	rig.fps_of = [](const Plan&) { return 59.94; };
	bool hitch = true;
	rig.late_of = [&](const Plan&) { return hitch; };
	rig.longest_of = [&](const Plan&) { return hitch ? 60.0 : 17.0; };
	rig.overslept_of = [&](const Plan&) {
		std::array<Oversleep, kWaitGroupCount> o{};
		o[static_cast<size_t>(WaitGroup::GSForWork)] = hitch ? Oversleep{80.0, 45.0} : Oversleep{3.0, 0.1};
		return o;
	};
	Plan stored = StandingLayout(rig.host, rig.limits);
	stored.waits[static_cast<size_t>(WaitGroup::GSForWork)] = Wait::Sleep;
	rig.Begin(stored);
	rig.FeedFor(rig.ctl.GetPolicy().settle_heavy_seconds);
	hitch = false;
	rig.FeedFor(15.0);

	// A state load: the same.
	hitch = true;
	rig.ctl.OnDisturbance(Disturbance::SceneBreak);
	rig.FeedFor(rig.ctl.GetPolicy().settle_heavy_seconds);
	hitch = false;
	rig.FeedFor(15.0);
	EXPECT_TRUE(rig.log.empty()) << rig.log.front().reason;
	EXPECT_EQ(rig.in_effect.waits, stored.waits);
	ASSERT_TRUE(rig.counts.has_value());
	EXPECT_EQ(EntryOf(*rig.counts, stored)->asleep.late, 0u);
	EXPECT_LE(EntryOf(*rig.counts, stored)->asleep.windows, 60u) << "the settles' windows are not counted";
}

TEST(PlacementController, AStructuralKeepStoresTheSleepItRanWith)
{
	// Spider-Man 3 on the SD865: a split kept while the limiter's sleep was set aside after a late frame was stored with the
	// limiter spinning, and the next boot started without the sleep. A kept undecided sleep stays in every plan the
	// controller keeps, whatever late frames came under it.
	Rig rig;
	rig.limits = {};
	Plan start = StandingLayout(rig.host, rig.limits);
	start.waits[static_cast<size_t>(WaitGroup::FrameLimiter)] = Wait::Sleep;
	rig.fps_of = [](const Plan& p) { return p.gs_split ? 43.2 : 36.0; };
	rig.late_of = [](const Plan&) { return true; };
	rig.longest_of = [](const Plan& p) { return p.gs_split ? 25.0 : 30.0; };
	rig.overslept_of = [](const Plan&) { return LimiterOverslept(0.0); };
	BeginOn(rig, start, {});
	const ControllerAction keep = rig.FeedUntilVerdict();
	ASSERT_EQ(keep.kind, Kind::Keep) << keep.reason;
	EXPECT_TRUE(keep.store);
	EXPECT_TRUE(keep.plan.gs_split);
	EXPECT_EQ(keep.plan.WaitOf(WaitGroup::FrameLimiter), Wait::Sleep) << "stored with the sleep";
	for (const ControllerAction& a : rig.log)
		EXPECT_FALSE(a.store && a.plan.WaitOf(WaitGroup::FrameLimiter) == Wait::Spin) << a.reason;
}

TEST(PlacementController, NoWaitChangeIsTriedWhileWaitsCannotBeSet)
{
	Rig rig;
	rig.waits = false;
	rig.demand = LightDemand();
	rig.fps_of = [](const Plan&) { return 59.94; };
	rig.Begin(StandingLayout(rig.host, rig.limits));
	rig.FeedFor(60.0);
	for (const ControllerAction& a : rig.log)
		EXPECT_EQ(a.plan.waits, StandingLayout(rig.host, rig.limits).waits);
}

// ---- the limiter's target ----

TEST(PlacementPacing, SpeedIsReadAgainstRealTimeWhateverTheLimiterAimsFor)
{
	constexpr double ntsc = 59.94;

	WindowSpeed s = ReadWindowSpeed(100.0, 1.0, ntsc);
	EXPECT_TRUE(s.readable);
	EXPECT_TRUE(s.paced);
	EXPECT_NEAR(s.speed_pct, 100.0, 1e-9);
	EXPECT_NEAR(s.fps, ntsc, 1e-9);
	EXPECT_NEAR(s.budget_seconds, 1.0 / ntsc, 1e-12);

	// NominalScalar 10, the way the device runs measured "limiter off": the game at 115% of real time is above it, not
	// at 11.5% of a target it can never reach.
	s = ReadWindowSpeed(115.0, 10.0, ntsc);
	EXPECT_TRUE(s.readable);
	EXPECT_FALSE(s.paced);
	EXPECT_NEAR(s.speed_pct, 115.0, 1e-9);
	EXPECT_NEAR(s.fps, 1.15 * ntsc, 1e-9);
	EXPECT_NEAR(s.budget_seconds, 1.0 / ntsc, 1e-12) << "the frame for real time, not for ten times it";

	// No limit (the unlimited limiter mode, a fast boot) and fast-forward (the turbo target).
	for (const double target : {0.0, 2.0})
	{
		s = ReadWindowSpeed(130.0, target, ntsc);
		EXPECT_TRUE(s.readable) << target;
		EXPECT_FALSE(s.paced) << target;
		EXPECT_NEAR(s.speed_pct, 130.0, 1e-9) << target;
		EXPECT_NEAR(s.budget_seconds, 1.0 / ntsc, 1e-12) << target;
	}
	s = ReadWindowSpeed(80.0, 2.0, ntsc);
	EXPECT_NEAR(s.speed_pct, 80.0, 1e-9) << "fast-forward on a game that cannot make real time";

	// Sync to host moves a target of 1 to the display's rate: on that target is real time.
	s = ReadWindowSpeed(100.1, 1.001, ntsc);
	EXPECT_TRUE(s.paced);
	EXPECT_NEAR(s.speed_pct, 100.0, 1e-9);
	EXPECT_NEAR(s.budget_seconds, 1.0 / (ntsc * 1.001), 1e-12);

	// Slow motion holds the game under real time: nothing to read.
	EXPECT_FALSE(ReadWindowSpeed(50.0, 0.5, ntsc).readable);
}

TEST(PlacementController, WithTheLimiterOffAGameAboveRealTimeGetsNoTrial)
{
	// Spider-Man 3 on the SD865 with the limiter off ran at 100 to 120% of real time and the controller ran four
	// structural trials. A game above real time is at full speed; its frame rate floats, so no free trial either.
	Rig rig;
	rig.limits = {};
	rig.paced = false;
	rig.demand = LightDemand();
	rig.fps_of = [](const Plan&) { return 69.0; }; // 115%
	rig.late_of = [](const Plan&) { return true; }; // against a target of 10x every frame is late
	rig.Begin(StandingLayout(rig.host, rig.limits));
	rig.FeedFor(120.0);
	rig.ctl.OnDisturbance(Disturbance::SceneBreak);
	rig.FeedFor(60.0);
	EXPECT_EQ(rig.Count(Kind::StartTrial), 0u);

	// Without the late frames it would have headroom; still nothing, since processor time per frame at a floating
	// frame rate says nothing.
	rig.late_of = [](const Plan&) { return false; };
	rig.FeedFor(120.0);
	EXPECT_EQ(rig.Count(Kind::StartTrial), 0u);
}

TEST(PlacementController, WithTheLimiterOffAGameBelowRealTimeIsBelowFullSpeed)
{
	Rig rig;
	rig.limits = {};
	rig.paced = false;
	rig.fps_of = [](const Plan&) { return 40.0; }; // 67%
	rig.Begin(StandingLayout(rig.host, rig.limits));
	const ControllerAction start = rig.FeedUntilAction();
	ASSERT_EQ(start.kind, Kind::StartTrial);
	EXPECT_EQ(start.trial, TrialKind::Structural);
}

TEST(PlacementController, AChangeOfTheLimitersTargetCancelsATrialAndStartsTheBaselineAgain)
{
	// The player holds fast-forward during a free trial at full speed: the trial is cancelled, not remembered, and nothing
	// is tried while the limiter is off.
	Rig rig;
	rig.demand = LookedDemand();
	rig.fps_of = [](const Plan&) { return 59.94; };
	rig.Begin(StandingLayout(rig.host, rig.limits));
	const ControllerAction start = rig.FeedUntilAction();
	ASSERT_EQ(start.kind, Kind::StartTrial);
	ASSERT_EQ(start.trial, TrialKind::Free);

	rig.paced = false;
	rig.fps_of = [](const Plan&) { return 150.0; };
	const ControllerAction undo = rig.Feed();
	ASSERT_EQ(undo.kind, Kind::Undo);
	EXPECT_FALSE(undo.remembered);
	EXPECT_TRUE(rig.ctl.Rejected().empty());
	EXPECT_EQ(rig.FeedFor(30.0).kind, Kind::None);

	// Let go: after a fresh baseline the same trial may run again.
	rig.paced = true;
	rig.fps_of = [](const Plan&) { return 59.94; };
	const ControllerAction again = rig.FeedUntilAction();
	ASSERT_EQ(again.kind, Kind::StartTrial);
	EXPECT_EQ(again.plan, start.plan);
}

TEST(PlacementController, WithTheLimiterOffALateFrameDoesNotUndoAKeptSleep)
{
	Rig rig;
	rig.demand = LightDemand();
	rig.fps_of = [](const Plan&) { return 59.94; };
	Plan stored = StandingLayout(rig.host, rig.limits);
	stored.waits[static_cast<size_t>(WaitGroup::GSForWork)] = Wait::Sleep;
	rig.Begin(stored);
	rig.FeedFor(10.0);
	rig.paced = false;
	rig.fps_of = [](const Plan&) { return 120.0; };
	rig.late_of = [](const Plan&) { return true; };
	rig.FeedFor(30.0);
	for (const ControllerAction& a : rig.log)
		EXPECT_NE(a.kind, Kind::Undo) << a.reason;
	EXPECT_EQ(rig.in_effect.waits, stored.waits);
}

// ---- one tuner at a time ----

TEST(PlacementController, AnAutoTuneTrialHoldsTheController)
{
	Rig rig;
	rig.limits = {};
	rig.Begin(StandingLayout(rig.host, rig.limits));
	rig.held = true;
	rig.FeedFor(60.0);
	EXPECT_TRUE(rig.log.empty());
	EXPECT_EQ(rig.ctl.GetState(), PlacementController::State::Held);

	// Let go, it starts over with fresh windows and tries.
	rig.held = false;
	EXPECT_EQ(rig.FeedUntilAction().kind, Kind::StartTrial);

	// Held in the middle of its own trial: undone, and not held against the plan.
	rig.held = true;
	const ControllerAction undo = rig.Feed();
	ASSERT_EQ(undo.kind, Kind::Undo);
	EXPECT_FALSE(undo.remembered);
	EXPECT_TRUE(rig.ctl.Rejected().empty());
}

TEST(PlacementController, ATrialCancelledAtOnceBacksOffAndIsNotTriedAThirdTime)
{
	// God of War II on the RG 476H: every trial was cancelled half a second after it started, and the same switch was
	// tried again 3.5 s later, fifteen times in two minutes, each a renderer reopen and back. Here something holds the
	// controller on the window after each trial starts, for ten minutes.
	Rig rig;
	rig.limits = {};
	rig.Begin(StandingLayout(rig.host, rig.limits));
	const ControllerPolicy& policy = rig.ctl.GetPolicy();
	std::vector<double> starts;
	double t = 0;
	for (; t < 600.0; t += 0.5)
	{
		rig.held = rig.ctl.GetState() == PlacementController::State::Trial;
		const ControllerAction a = rig.Feed();
		if (a.kind == Kind::StartTrial)
			starts.push_back(t);
		if (a.kind == Kind::Undo)
			EXPECT_FALSE(a.remembered) << a.reason;
	}
	rig.held = false;
	// Each plan is cancelled at most twice, and there are at most three switches.
	EXPECT_LE(starts.size(), 2u * 3u);
	EXPECT_GE(starts.size(), 2u);
	for (size_t i = 1; i < starts.size(); i++)
		EXPECT_GE(starts[i] - starts[i - 1], policy.cancel_backoff_seconds) << "trial " << i;
	for (const ControllerAction& a : rig.log)
	{
		if (a.kind != Kind::StartTrial)
			continue;
		const size_t same = std::count_if(rig.log.begin(), rig.log.end(), [&](const ControllerAction& b) {
			return b.kind == Kind::StartTrial && PlacementController::SamePlan(a.plan, b.plan);
		});
		EXPECT_LE(same, policy.max_cancels) << a.reason;
	}
	EXPECT_TRUE(rig.ctl.Rejected().empty()) << "a cancelled trial is not a loss";
}

TEST(PlacementController, ASettleRunsOnThroughAHold)
{
	// A trial undone by a hold settles for the switch back; a hold of one window does not cut that short.
	Rig rig;
	rig.limits = {};
	rig.Begin(StandingLayout(rig.host, rig.limits));
	const ControllerPolicy& policy = rig.ctl.GetPolicy();
	rig.FeedFor(policy.settle_heavy_seconds - 0.5);
	rig.held = true;
	rig.Feed();
	rig.held = false;
	EXPECT_EQ(rig.ctl.GetState(), PlacementController::State::Held);
	rig.Feed();
	EXPECT_EQ(rig.ctl.GetState(), PlacementController::State::Watching) << "the boot's settle was over";

	ASSERT_EQ(rig.FeedUntilAction().kind, Kind::StartTrial);
	rig.held = true;
	ASSERT_EQ(rig.Feed().kind, Kind::Undo);
	rig.Feed();
	rig.held = false;
	rig.Feed();
	EXPECT_EQ(rig.ctl.GetState(), PlacementController::State::Settling) << "the switch back is still settling";
}

TEST(PlacementController, ALossMeasuredUnderAGovernorsRateIsNotRemembered)
{
	// The governor had lowered the EE cycle rate for the baseline; the switch's settings apply gave it back, so the trial
	// ran at the player's rate. Measured against a baseline at another rate, the loss is not a statement about the
	// switch at the rate a later boot starts at: not stored, and not tried again this session.
	Rig rig;
	rig.limits = {};
	rig.rate_lowered = [&] { return rig.ctl.GetState() != PlacementController::State::Trial; };
	rig.Begin(StandingLayout(rig.host, rig.limits));
	const ControllerAction start = rig.FeedUntilAction();
	ASSERT_EQ(start.kind, Kind::StartTrial);
	const ControllerAction undo = rig.FeedUntilVerdict();
	ASSERT_EQ(undo.kind, Kind::Remember);
	EXPECT_FALSE(undo.remembered) << undo.reason;
	EXPECT_NE(undo.reason.find("under the player's"), std::string::npos) << undo.reason;
	EXPECT_TRUE(rig.ctl.Rejected().empty());
	rig.FeedFor(300.0);
	EXPECT_EQ(std::count_if(rig.log.begin(), rig.log.end(), [&](const ControllerAction& a) { return a.kind == Kind::StartTrial && a.plan == start.plan; }), 2)
		<< "its two looks, and not again this session";

	// At the player's rate throughout the same loss is remembered.
	Rig base;
	base.limits = {};
	base.Begin(StandingLayout(base.host, base.limits));
	ASSERT_EQ(base.FeedUntilAction().kind, Kind::StartTrial);
	const ControllerAction lost = base.FeedUntilVerdict();
	ASSERT_EQ(lost.kind, Kind::Remember);
	EXPECT_TRUE(lost.remembered) << lost.reason;
}

TEST(PlacementController, SomeoneElsesSettingsChangeCancelsATrial)
{
	Rig rig;
	rig.limits = {};
	rig.Begin(StandingLayout(rig.host, rig.limits));
	ASSERT_EQ(rig.FeedUntilAction().kind, Kind::StartTrial);
	const std::optional<ControllerAction> undo = rig.ctl.OnDisturbance(Disturbance::SettingsChange);
	ASSERT_TRUE(undo.has_value());
	EXPECT_EQ(undo->kind, Kind::Undo);
	EXPECT_FALSE(undo->remembered);
	EXPECT_EQ(rig.ctl.GetState(), PlacementController::State::Settling);
}

TEST(PlacementController, UnusableWindowsCountForNothing)
{
	Rig rig;
	rig.limits = {};
	rig.Begin(StandingLayout(rig.host, rig.limits));
	ControllerContext ctx;
	ctx.host = rig.host;
	ctx.limits = rig.limits;
	ControllerWindow w = rig.Window();
	w.usable = false;
	for (int i = 0; i < 200; i++)
		EXPECT_EQ(rig.ctl.OnWindow(w, ctx).kind, Kind::None);
	EXPECT_EQ(rig.ctl.GetState(), PlacementController::State::Settling);
}

// ---- who decides a thread ----

TEST(PlacementChoice, ThePrecedenceTable)
{
	using S = ThreadSetting;
	using Src = ChoiceSource;
	constexpr std::optional<S> none;
	constexpr std::optional<bool> no_entry;
	struct Row
	{
		const char* what;
		bool impossible;
		std::optional<S> game;
		std::optional<S> global;
		std::optional<bool> database;
		bool host_default;
		Choice limit;
		bool start;
		Src source;
		bool over_database;
	};
	const Row rows[] = {
		// what                                     imposs game     global   db        host   limit         start  source            over
		{"impossible beats everything",              true,  S::On,   S::On,   true,     true,  Choice::Off,  false, Src::Impossible,  false},
		{"the game's On beats the global Off",       false, S::On,   S::Off,  no_entry, false, Choice::On,   true,  Src::PlayerGame,  false},
		{"the game's Off beats the global On",       false, S::Off,  S::On,   no_entry, true,  Choice::Off,  false, Src::PlayerGame,  false},
		{"the game's Auto beats the global On",      false, S::Auto, S::On,   no_entry, false, Choice::Free, false, Src::Chosen,      false},
		{"the game's Auto, then the database",       false, S::Auto, S::On,   false,    true,  Choice::Off,  false, Src::Database,    false},
		{"no game key: the global On",               false, none,    S::On,   no_entry, false, Choice::On,   true,  Src::PlayerGlobal,false},
		{"the global Off beats a database On",       false, none,    S::Off,  true,     false, Choice::Off,  false, Src::PlayerGlobal,true},
		{"the global On and a database On",          false, none,    S::On,   true,     false, Choice::On,   true,  Src::PlayerGlobal,false},
		{"the database Off beats the global On",     false, none,    S::On,   false,    true,  Choice::Off,  false, Src::Database,    false},
		{"the game's Auto, then a database On",      false, S::Auto, S::Off,  true,     false, Choice::Free, true,  Src::Database,    false},
		{"the game's On beats a database Off",       false, S::On,   S::Off,  false,    false, Choice::On,   true,  Src::PlayerGame,  true},
		{"the game's Off beats a database On",       false, S::Off,  S::On,   true,     true,  Choice::Off,  false, Src::PlayerGame,  true},
		{"the game's Off agrees with the database",  false, S::Off,  none,    false,    true,  Choice::Off,  false, Src::PlayerGame,  false},
		{"Auto: the database forces off",            false, none,    S::Auto, false,    true,  Choice::Off,  false, Src::Database,    false},
		{"Auto: a database On is the start",         false, none,    none,    true,     false, Choice::Free, true,  Src::Database,    false},
		{"Auto: the host's default, on",             false, none,    none,    no_entry, true,  Choice::Free, true,  Src::Chosen,      false},
		{"Auto: the host's default, off",            false, none,    none,    no_entry, false, Choice::Free, false, Src::Chosen,      false},
	};
	for (const Row& r : rows)
	{
		ThreadChoiceInputs in;
		in.impossible = r.impossible;
		in.game = r.game;
		in.global = r.global;
		in.database = r.database;
		in.host_default = r.host_default;
		const ThreadDecision d = DecideThread(in);
		EXPECT_EQ(d.limit, r.limit) << r.what;
		EXPECT_EQ(d.start, r.start) << r.what;
		EXPECT_EQ(d.source, r.source) << r.what;
		EXPECT_EQ(d.over_database, r.over_database) << r.what;
	}
}

TEST(PlacementChoice, TheLogLineSaysWhoDecidedEachThread)
{
	ThreadDecisions d;
	d.iop = {Choice::On, true, ChoiceSource::PlayerGame, true};
	d.split = {Choice::Free, false, ChoiceSource::Chosen, false};
	d.vu1 = {Choice::On, true, ChoiceSource::Database, false};
	EXPECT_EQ(DescribeDecisions(d), "IOP thread on (player, this game), GS split auto (chosen), VU1 thread on (game database)");
	d.iop = {Choice::Off, false, ChoiceSource::Impossible, false};
	d.vu1 = {Choice::Off, false, ChoiceSource::PlayerGlobal, false};
	EXPECT_EQ(DescribeDecisions(d), "IOP thread off (not possible here), GS split auto (chosen), VU1 thread off (player)");
	d.iop = {Choice::Free, true, ChoiceSource::Database, false};
	EXPECT_EQ(DescribeDecisions(d), "IOP thread auto, starts on (game database), GS split auto (chosen), VU1 thread off (player)");
}

TEST(PlacementChoice, AStoredPlanIsAllowedOnlyWhereNoForcedThreadDisagrees)
{
	Plan p;
	p.iop_thread = true;
	p.gs_split = false;
	p.vu1_thread = true;
	const std::vector<ProcessorClass> classes = DeriveClasses(View(kSd865));
	EXPECT_TRUE(PlanAllowedBy(p, {}, classes));
	EXPECT_TRUE(PlanAllowedBy(p, Fixed(true, false, true), classes));
	EXPECT_FALSE(PlanAllowedBy(p, {Choice::Off, Choice::Free, Choice::Free}, classes)) << "the IOP thread is forced off";
	EXPECT_FALSE(PlanAllowedBy(p, {Choice::Free, Choice::On, Choice::Free}, classes)) << "the split is forced on";
	EXPECT_FALSE(PlanAllowedBy(p, {Choice::Free, Choice::Free, Choice::Off}, classes)) << "the VU1 thread is forced off";
}

TEST(PlacementChoice, AStoredSplitIsNotAppliedUnderAutoOnTheRg55g1)
{
	// A plan stored with the split on (an older build tried and kept it, or the player had it On) is kept in the record
	// but not applied under Auto on the RG 55G1, where the split's frame threads outnumber the two A78s. The player's On
	// applies it. On the SD865 Auto applies it as before.
	const std::vector<ProcessorClass> rg55g1 = DeriveClasses(View({439, 439, 439, 439, 439, 439, 1024, 1024}));
	const std::vector<ProcessorClass> sd865 = DeriveClasses(View(kSd865));
	for (const bool vu1 : {true, false})
	{
		for (const bool iop : {false, true})
		{
			Plan stored;
			stored.iop_thread = iop;
			stored.gs_split = true;
			stored.vu1_thread = vu1;
			stored = StandingMasks(stored, rg55g1);
			EXPECT_FALSE(PlanAllowedBy(stored, {}, rg55g1)) << "VU1 thread " << vu1 << ", IOP thread " << iop;
			EXPECT_TRUE(PlanAllowedBy(stored, {Choice::Free, Choice::On, Choice::Free}, rg55g1)) << "VU1 thread " << vu1 << ", IOP thread " << iop;
			EXPECT_TRUE(PlanAllowedBy(StandingMasks(stored, sd865), {}, sd865)) << "VU1 thread " << vu1 << ", IOP thread " << iop;
		}
	}
	Plan off;
	off.vu1_thread = true;
	EXPECT_TRUE(PlanAllowedBy(StandingMasks(off, rg55g1), {}, rg55g1));
}

// A thread the player or the database forces is never the subject of a structural trial; the others still are.
TEST(PlacementChoice, AForcedThreadIsNeverSwitchedByATrial)
{
	for (const Choice forced : {Choice::On, Choice::Off})
	{
		Rig rig;
		rig.limits = {forced, Choice::Free, Choice::Free};
		const Plan standing = StandingLayout(rig.host, rig.limits);
		ASSERT_EQ(standing.iop_thread, forced == Choice::On);
		rig.fps_of = [](const Plan&) { return 36.0; };
		rig.Begin(standing);
		for (int i = 0; i < 4; i++)
		{
			rig.ctl.OnDisturbance(Disturbance::SceneBreak);
			rig.FeedFor(40.0);
		}
		EXPECT_GT(rig.Count(Kind::StartTrial, TrialKind::Structural), 0u) << "the free threads are still tried";
		for (const ControllerAction& a : rig.log)
			EXPECT_EQ(a.plan.iop_thread, forced == Choice::On) << a.reason;
	}
}

TEST(PlacementChoice, AKeepStoresOnlyTheThreadsAutoChooses)
{
	// The player forced the VU1 thread off and the limiter's sleep was kept. The stored plan applies under Auto, so the
	// VU1 thread stays as the record had it; the IOP thread, which Auto chose, and the sleep are stored as kept.
	const HostView host = View(kSd865);
	const std::vector<ProcessorClass> classes = DeriveClasses(host);
	const Limits vu1_off = {Choice::Free, Choice::Free, Choice::Off};
	Plan kept = StandingLayout(host, Fixed(true, false, false));
	kept.waits[static_cast<size_t>(WaitGroup::FrameLimiter)] = Wait::Sleep;
	const Plan earlier = StandingMasks(StandingLayout(host, Fixed(false, false, true)), classes);

	const Plan stored = PlanToStore(kept, vu1_off, earlier, classes);
	EXPECT_TRUE(stored.iop_thread) << "chosen by Auto";
	EXPECT_FALSE(stored.gs_split);
	EXPECT_TRUE(stored.vu1_thread) << "forced: the record's";
	EXPECT_EQ(stored.WaitOf(WaitGroup::FrameLimiter), Wait::Sleep);
	EXPECT_EQ(stored, StandingMasks(stored, classes)) << "the masks are the standing ones of what is stored";

	// Forced on with its wait asleep, against a record that had it off: off, and its wait spins.
	Plan on = StandingLayout(host, Fixed(false, false, true));
	on.waits[static_cast<size_t>(WaitGroup::VU1ForWork)] = Wait::Sleep;
	const Plan off_earlier = StandingMasks(StandingLayout(host, Fixed(false, false, false)), classes);
	const Plan stored_on = PlanToStore(on, {Choice::Free, Choice::Free, Choice::On}, off_earlier, classes);
	EXPECT_FALSE(stored_on.vu1_thread);
	EXPECT_EQ(stored_on.WaitOf(WaitGroup::VU1ForWork), Wait::Spin);

	// Nothing forced: the plan as kept, in the form the record reads back.
	EXPECT_EQ(PlanToStore(kept, {}, earlier, classes), StandingMasks(kept, classes));
}

namespace
{
	/// The record as the next start of the game reads it from the file.
	StoredRecord NextStart(const StoredRecord& record, const HostView& host)
	{
		const std::vector<ProcessorClass> classes = DeriveClasses(host);
		MemorySettingsInterface file;
		WriteKeptPlans(file, LayoutSignature(host), classes, record);
		return ReadStoredRecord(file, LayoutSignature(host), classes);
	}

	/// The three threads a stored plan starts the game with, "iop split vu1"; "none" where none applies.
	std::string StartsWith(const StoredRecord& record, const Limits& limits, const HostView& host)
	{
		const std::optional<Plan> p = StoredPlanFor(record, limits, DeriveClasses(host));
		return p ? fmt::format("{:d}{:d}{:d}", p->iop_thread, p->gs_split, p->vu1_thread) : "none";
	}
} // namespace

TEST(PlacementChoice, APlanKeptWhileAThreadIsForcedAppliesAtTheNextStartWithTheSameChoice)
{
	// The player turned the VU1 thread off. The controller tries the split, which wins, and keeps it.
	Rig rig;
	rig.limits = {Choice::Free, Choice::Free, Choice::Off};
	rig.fps_of = [](const Plan& p) { return p.gs_split ? 48.0 : 36.0; };
	rig.Begin(StandingLayout(rig.host, rig.limits));
	const ControllerAction keep = rig.FeedUntilVerdict(180.0);
	ASSERT_EQ(keep.kind, Kind::Keep) << keep.reason;
	ASSERT_TRUE(keep.plan.gs_split);
	ASSERT_FALSE(keep.plan.vu1_thread);

	const std::vector<ProcessorClass> classes = DeriveClasses(rig.host);
	Plan auto_start;
	auto_start.vu1_thread = true;
	StoredRecord record;
	RememberKept(record, keep.plan, rig.limits, auto_start, classes);
	EXPECT_EQ(StoredPlanFor(record, rig.limits, classes), StandingMasks(keep.plan, classes)) << "in the same session";

	record = NextStart(record, rig.host);
	EXPECT_EQ(StoredPlanFor(record, rig.limits, classes), StandingMasks(keep.plan, classes)) << "at the next start";

	// The forced thread stays out of every other choice's plan.
	EXPECT_EQ(StartsWith(record, {}, rig.host), "011") << "Auto: the split, with the VU1 thread as Auto starts it";
	EXPECT_EQ(StartsWith(record, {Choice::Free, Choice::Free, Choice::On}, rig.host), "011");
	EXPECT_EQ(StartsWith(record, {Choice::Free, Choice::Off, Choice::Off}, rig.host), "none") << "the split is off as well";
}

TEST(PlacementChoice, EachSetOfForcedThreadsKeepsAPlanOfItsOwn)
{
	const HostView host = View(kSd865);
	const std::vector<ProcessorClass> classes = DeriveClasses(host);
	const Limits none, vu1_off{Choice::Free, Choice::Free, Choice::Off}, iop_on{Choice::On, Choice::Free, Choice::Free},
		both{Choice::On, Choice::Free, Choice::Off};
	Plan auto_start;
	auto_start.vu1_thread = true;
	StoredRecord record;
	const auto keep = [&](const Limits& limits, bool iop, bool split, bool vu1) {
		RememberKept(record, StandingLayout(host, Fixed(iop, split, vu1)), limits, auto_start, classes);
		EXPECT_EQ(StartsWith(record, limits, host), fmt::format("{:d}{:d}{:d}", iop, split, vu1)) << "in the same session";
		record = NextStart(record, host);
	};
	keep(vu1_off, false, true, false);
	keep(iop_on, true, false, true);
	keep(both, true, true, false);
	EXPECT_EQ(StartsWith(record, vu1_off, host), "010");
	EXPECT_EQ(StartsWith(record, iop_on, host), "101");
	EXPECT_EQ(StartsWith(record, both, host), "110");
	EXPECT_EQ(StartsWith(record, none, host), "011") << "the split as last kept, the forced threads as Auto starts them";

	// Kept again under one of them: that one is replaced, and Auto's own plan changes no other.
	keep(vu1_off, true, false, false);
	keep(none, false, false, true);
	EXPECT_EQ(StartsWith(record, vu1_off, host), "100");
	EXPECT_EQ(StartsWith(record, iop_on, host), "101");
	EXPECT_EQ(StartsWith(record, both, host), "110");
	EXPECT_EQ(StartsWith(record, none, host), "001");

	// A choice nothing was kept under starts from Auto's plan where that has the thread as forced.
	EXPECT_EQ(StartsWith(record, {Choice::Off, Choice::Free, Choice::Free}, host), "001");
	EXPECT_EQ(StartsWith(record, {Choice::Free, Choice::On, Choice::Free}, host), "none");
}

// --- the prime processor ---

namespace
{
	// Work per frame in seconds from a thread's work in ms per second at 59.94 frames a second.
	double PerFrame(double ms_per_s)
	{
		return ms_per_s / 1000.0 / 59.94;
	}

	Demand FrameDemand(double ee, double gs, double gsback, double vu1)
	{
		Demand d;
		d[Thread::EE].work = PerFrame(ee);
		d[Thread::GSFront].work = PerFrame(gs);
		d[Thread::GSBack].work = PerFrame(gsback);
		d[Thread::VU1].work = PerFrame(vu1);
		d.frame_seconds = 1.0 / 59.94;
		d.budget_seconds = 1.0 / 59.94;
		return d;
	}

	// The SD865 with the GS split on, the limiter off and the game at real time, the EE waiting on nothing: the controller
	// has nothing to try, and the arbiter judges by work and waits (not at full speed: the limiter does not pace it).
	Rig SplitRig()
	{
		Rig rig;
		rig.limits = Fixed(false, true, true);
		rig.paced = false;
		rig.fps_of = [](const Plan&) { return 59.94; };
		rig.late_of = [](const Plan&) { return true; }; // a late frame now and then: no free trial starts
		return rig;
	}

	// `d` with the EE's waits on the GS and VU1 threads, shares of the window.
	Demand Waiting(Demand d, double gs, double vu1)
	{
		d.ee_wait_share_gs = gs;
		d.ee_wait_share_vu1 = vu1;
		return d;
	}

	// The SD865 with the IOP thread on and no split: EE, GS, VU1 and IOP fill the four big cores, so the prime is given and
	// its standing owner is the EE.
	Rig IopRig()
	{
		Rig rig = SplitRig();
		rig.limits = Fixed(true, false, true);
		return rig;
	}

	// Work given in ms a second on the prime, as the demand model reports it under `plan`: the prime's owner's as it is,
	// every other contender's as its longer time on the rest of the class, which PrimeWork scales back.
	Demand PrimeDemand(const Plan& plan, double rest, double ee, double gs, double gsback, double vu1)
	{
		const auto at = [&](Thread t, double w) { return plan.prime_owner == t ? w : w / rest; };
		return FrameDemand(at(Thread::EE, ee), at(Thread::GSFront, gs), at(Thread::GSBack, gsback), at(Thread::VU1, vu1));
	}

	std::vector<ControllerAction> PrimeActions(const Rig& rig)
	{
		std::vector<ControllerAction> out;
		for (const ControllerAction& a : rig.log)
		{
			if (a.kind == Kind::Prime)
				out.push_back(a);
		}
		return out;
	}
} // namespace

TEST(PlacementPrime, OnSpiderMan3sShapeTheGsBackThreadHasThePrime)
{
	// Spider-Man 3 on the SD865 with the split, as today's placement ran it (GS back alone on cpu7): work with spin
	// removed, ms per second, EE 685, GS 405, GS back 685, VU1 768. Counted where each ran, on the prime the back
	// thread's 685 is the most; VU1's 768 on an A77 is 653 on the prime.
	Rig rig = SplitRig();
	const Plan standing = StandingLayout(rig.host, rig.limits);
	ASSERT_EQ(standing.prime, 0x80u);
	EXPECT_EQ(standing.prime_owner, Thread::GSBack) << "with the split, the standing layout gives the back thread the prime";
	rig.demand = FrameDemand(685, 405, 685, 768);
	rig.Begin(standing);
	rig.FeedFor(30.0);
	EXPECT_TRUE(PrimeActions(rig).empty());
	EXPECT_EQ(rig.in_effect.prime_owner, Thread::GSBack);
	const std::array<u64, kThreadCount> masks = ProcessorMasks(rig.in_effect);
	EXPECT_EQ(masks[Idx(Thread::GSBack)], 0x80u);
	for (Thread t : {Thread::EE, Thread::GSFront, Thread::VU1})
		EXPECT_EQ(masks[Idx(t)], 0x70u) << "the others share the rest of the big cores";
}

TEST(PlacementPrime, OnUyasShapeTheEeTakesThePrimeAfterThreeWindows)
{
	// Ratchet & Clank: Up Your Arsenal on the SD865 with the split: EE 414, GS 220, GS back 352, VU1 276 ms per second,
	// as measured with the EE on the prime. Under the standing layout (the back thread on the prime) the demand model
	// reports the EE's A77 time, 414 / 0.85, and the back thread's prime time, 352 x 0.85: the EE leads the back thread
	// by over a tenth of the frame and waits on nothing, takes the prime at the third window and keeps it.
	Rig rig = SplitRig();
	const double rest = 871.0 / 1024.0;
	rig.demand = FrameDemand(414 / rest, 220 / rest, 352 * rest, 276 / rest);
	rig.Begin(StandingLayout(rig.host, rig.limits));
	EXPECT_EQ(rig.Feed().kind, Kind::None);
	EXPECT_EQ(rig.Feed().kind, Kind::None);
	EXPECT_EQ(rig.Feed().kind, Kind::Prime);
	rig.FeedFor(30.0);
	const std::vector<ControllerAction> prime = PrimeActions(rig);
	ASSERT_EQ(prime.size(), 1u);
	EXPECT_EQ(prime[0].plan.prime_owner, Thread::EE);
	EXPECT_EQ(rig.in_effect.prime_owner, Thread::EE);
	EXPECT_EQ(ProcessorMasks(rig.in_effect)[Idx(Thread::EE)], 0x80u);
	EXPECT_EQ(ProcessorMasks(rig.in_effect)[Idx(Thread::GSBack)], 0x70u);
}

TEST(PlacementPrime, OnTheDuoWithTheSplitTheArbiterMovesThePrimeOffTheBackThread)
{
	// The Duo with all eight cores and the split: four frame threads on five fast cores, the prime given and the back
	// thread its standing owner. Which thread should own it depends on the game, so the arbiter moves it as on the
	// SD865: the EE's 900 ms a second on an A720 at 854 is 751 on the prime, 251 above the back thread's 500.
	Rig rig = SplitRig();
	rig.host = View(kDuo);
	rig.demand = FrameDemand(900, 300, 500, 400);
	const Plan standing = StandingLayout(rig.host, rig.limits);
	ASSERT_EQ(standing.prime, 0x80u);
	ASSERT_EQ(standing.prime_owner, Thread::GSBack);
	rig.Begin(standing);
	rig.FeedFor(30.0);
	ASSERT_EQ(PrimeActions(rig).size(), 1u);
	EXPECT_EQ(rig.in_effect.prime_owner, Thread::EE);
	const std::array<u64, kThreadCount> masks = ProcessorMasks(rig.in_effect);
	EXPECT_EQ(masks[Idx(Thread::EE)], 0x80u);
	for (const Thread t : {Thread::GSFront, Thread::GSBack, Thread::VU1})
		EXPECT_EQ(masks[Idx(t)], 0x78u);
}

TEST(PlacementPrime, OnTheDuoTheEesLoadWindowLeavesThePrimeWithTheBackThread)
{
	// Spider-Man 3 on the Duo with the split: in the first window after the game's ELF starts the EE is loading (12 ms of
	// work a frame against the back thread's 0.3) and leads by 70% of the frame; in gameplay it leads by 2%, and the back
	// thread on the prime is the faster placement. One window over the margin moves nothing, and a lead under it leaves
	// the standing owner where it is.
	Rig rig = SplitRig();
	rig.host = View(kDuo);
	const double rest = 854.0 / 1024.0;
	rig.Begin(StandingLayout(rig.host, rig.limits));
	ASSERT_EQ(rig.in_effect.prime_owner, Thread::GSBack);
	rig.demand = PrimeDemand(rig.in_effect, rest, 400, 300, 380, 350);
	rig.FeedFor(5.0);
	ASSERT_TRUE(rig.ctl.OnDisturbance(Disturbance::SceneBreak) == std::nullopt); // the ELF starts
	rig.Feed(); // the window the break arrived in
	rig.demand = PrimeDemand(rig.in_effect, rest, 720, 100, 20, 50);
	rig.Feed();
	rig.demand = PrimeDemand(rig.in_effect, rest, 520, 300, 500, 450);
	rig.FeedFor(60.0);
	EXPECT_TRUE(PrimeActions(rig).empty()) << PrimeActions(rig).front().reason;
	EXPECT_EQ(rig.in_effect.prime_owner, Thread::GSBack);
}

TEST(PlacementPrime, ThePrimeGoesBackToTheStandingOwnerAfterThreeWindowsWithoutTheLead)
{
	// The SD865 with the split: the EE leads the back thread by 15% of the frame and takes the prime at the third window.
	// Its lead then falls to 2%: three windows later the back thread has the prime again.
	Rig rig = SplitRig();
	const double rest = 871.0 / 1024.0;
	rig.Begin(StandingLayout(rig.host, rig.limits));
	const auto feed = [&](double ee, double gsback) {
		rig.demand = PrimeDemand(rig.in_effect, rest, ee, 300, gsback, 300);
		return rig.Feed().kind;
	};
	EXPECT_EQ(feed(650, 500), Kind::None);
	EXPECT_EQ(feed(650, 500), Kind::None);
	EXPECT_EQ(feed(650, 500), Kind::Prime);
	ASSERT_EQ(rig.in_effect.prime_owner, Thread::EE);
	EXPECT_EQ(feed(520, 500), Kind::None);
	EXPECT_EQ(feed(520, 500), Kind::None);
	EXPECT_EQ(feed(520, 500), Kind::Prime);
	EXPECT_EQ(rig.in_effect.prime_owner, Thread::GSBack);
	EXPECT_EQ(ProcessorMasks(rig.in_effect)[Idx(Thread::GSBack)], 0x80u);
}

TEST(PlacementPrime, WithoutTheSplitTheStandingOwnerIsTheEeAndAVu1ThreadOverTheMarginTakesThePrime)
{
	// The SD865 with the IOP thread on and no split: the EE is the standing owner. VU1 leading it by 15% of the frame, with
	// the EE waiting on VU1, takes the prime at the third window; at 5% the prime goes back to the EE three windows later.
	Rig rig = IopRig();
	const double rest = 871.0 / 1024.0;
	rig.Begin(StandingLayout(rig.host, rig.limits));
	ASSERT_EQ(rig.in_effect.prime, 0x80u);
	ASSERT_EQ(rig.in_effect.prime_owner, Thread::EE);
	const auto feed = [&](double ee, double vu1) {
		rig.demand = Waiting(PrimeDemand(rig.in_effect, rest, ee, 300, 0, vu1), 0.0, 0.2); // the EE waits on VU1
		return rig.Feed().kind;
	};
	EXPECT_EQ(feed(500, 650), Kind::None);
	EXPECT_EQ(feed(500, 650), Kind::None);
	EXPECT_EQ(feed(500, 650), Kind::Prime);
	EXPECT_EQ(rig.in_effect.prime_owner, Thread::VU1);
	EXPECT_EQ(feed(500, 550), Kind::None);
	EXPECT_EQ(feed(500, 550), Kind::None);
	EXPECT_EQ(feed(500, 550), Kind::Prime);
	EXPECT_EQ(rig.in_effect.prime_owner, Thread::EE);
}

TEST(PlacementPrime, AtFullSpeedALeadHoveringAtTheMarginMovesNothing)
{
	// Ratchet & Clank at full speed on the SD865 has the EE ahead of the back thread by 8 to 12% of the frame, at the
	// margin, and the EE's waits read nothing at full speed (it sleeps in the limiter). Comparing work alone, the prime
	// traded 14 to 22 times a minute there and the limiter's sleep was decided later. Once the game has been at full
	// speed for headroom_windows windows nothing moves the prime off the standing owner.
	Rig rig = SplitRig();
	rig.paced = true;
	const double rest = 871.0 / 1024.0;
	rig.Begin(StandingLayout(rig.host, rig.limits));
	for (uint32_t i = 0; i < rig.ctl.GetPolicy().headroom_windows; i++)
	{
		rig.demand = PrimeDemand(rig.in_effect, rest, 520, 300, 500, 300);
		rig.Feed();
	}
	static constexpr double kLead[] = {12, 11, 10.5, 9, 8, 11.5, 12, 10, 9.5, 8.5, 11, 10.5, 12, 9, 10, 11};
	for (size_t i = 0; i < 240; i++)
	{
		rig.demand = PrimeDemand(rig.in_effect, rest, 500 + 10 * kLead[i % std::size(kLead)], 300, 500, 300);
		rig.Feed();
	}
	EXPECT_TRUE(PrimeActions(rig).empty()) << PrimeActions(rig).size() << " moves; " << PrimeActions(rig).front().reason;
	EXPECT_EQ(rig.in_effect.prime_owner, Thread::GSBack);
}

TEST(PlacementPrime, AtTheEdgeTheEeKeepsThePrimeOnceTheGameHoldsFullSpeed)
{
	// Ratchet & Clank on the SD865 with the big cores at 0.83 / 0.96 GHz: full speed only with the EE on the prime, 89%
	// with the back thread there. Below full speed the EE, 23% ahead and waiting on nothing, takes the prime. Once the
	// game has held full speed for headroom_windows windows the prime does not move: given back at full speed it cost the
	// game its full speed and traded 14 times a minute.
	Rig rig = SplitRig();
	rig.paced = true;
	rig.fps_of = [](const Plan& p) { return p.prime_owner == Thread::EE ? 59.94 : 53.6; };
	const double rest = 871.0 / 1024.0;
	rig.Begin(StandingLayout(rig.host, rig.limits));
	for (int i = 0; i < 240; i++)
	{
		rig.demand = PrimeDemand(rig.in_effect, rest, 730, 300, 500, 300);
		rig.Feed();
	}
	ASSERT_EQ(PrimeActions(rig).size(), 1u) << PrimeActions(rig).back().reason;
	EXPECT_EQ(rig.in_effect.prime_owner, Thread::EE);
}

TEST(PlacementPrime, OnTheDuoTheBackThreadGetsThePrimeBackBeforeTheCountAndKeepsIt)
{
	// Spider-Man 3 on the Duo, limiter on: the EE, loading below full speed, leads by 70% of the frame and takes cpu7. In
	// gameplay at full speed it leads by 2%: the close call goes to the back thread before the headroom count, and from
	// the count on nothing moves, the EE ahead by 20% included.
	Rig rig = SplitRig();
	rig.host = View(kDuo);
	rig.paced = true;
	double fps = 40.0;
	rig.fps_of = [&](const Plan&) { return fps; };
	const double rest = 854.0 / 1024.0;
	rig.Begin(StandingLayout(rig.host, rig.limits));
	const auto feed = [&](double ee, double gsback) {
		rig.demand = PrimeDemand(rig.in_effect, rest, ee, 300, gsback, 300);
		return rig.Feed().kind;
	};
	EXPECT_EQ(feed(720, 20), Kind::None);
	EXPECT_EQ(feed(720, 20), Kind::None);
	EXPECT_EQ(feed(720, 20), Kind::Prime);
	ASSERT_EQ(rig.in_effect.prime_owner, Thread::EE);
	fps = 59.94;
	EXPECT_EQ(feed(520, 500), Kind::None);
	EXPECT_EQ(feed(520, 500), Kind::None);
	EXPECT_EQ(feed(520, 500), Kind::Prime);
	ASSERT_EQ(rig.in_effect.prime_owner, Thread::GSBack);
	for (uint32_t i = 3; i < rig.ctl.GetPolicy().headroom_windows; i++)
		EXPECT_EQ(feed(520, 500), Kind::None);
	for (int i = 0; i < 120; i++)
		EXPECT_EQ(feed(700, 500), Kind::None) << "window " << i;
	EXPECT_EQ(rig.in_effect.prime_owner, Thread::GSBack);
}

TEST(PlacementPrime, AWindowBelowFullSpeedRestartsTheCount)
{
	// The EE takes the prime below full speed and keeps its lead while the game reaches full speed and holds it for the
	// headroom count. Its lead then falls under the margin: nothing moves. One window under full speed restarts the count
	// and the rules apply again: three windows later the back thread has the prime.
	Rig rig = SplitRig();
	rig.paced = true;
	double fps = 50.0;
	rig.fps_of = [&](const Plan&) { return fps; };
	const double rest = 871.0 / 1024.0;
	rig.Begin(StandingLayout(rig.host, rig.limits));
	const auto feed = [&](double ee) {
		rig.demand = PrimeDemand(rig.in_effect, rest, ee, 300, 500, 300);
		return rig.Feed().kind;
	};
	for (int i = 0; i < 3; i++)
		feed(700);
	ASSERT_EQ(rig.in_effect.prime_owner, Thread::EE);
	fps = 59.94;
	for (uint32_t i = 0; i < rig.ctl.GetPolicy().headroom_windows; i++)
		EXPECT_EQ(feed(700), Kind::None);
	for (int i = 0; i < 40; i++)
		EXPECT_EQ(feed(520), Kind::None) << "full-speed window " << i;
	fps = 50.0;
	EXPECT_EQ(feed(520), Kind::None);
	EXPECT_EQ(feed(520), Kind::None);
	EXPECT_EQ(feed(520), Kind::Prime);
	EXPECT_EQ(rig.in_effect.prime_owner, Thread::GSBack);
}

TEST(PlacementPrime, AStateLoadRestartsTheCount)
{
	// Spider-Man 3 on the Duo, limiter on, first boot: the boot gives the EE cpu7 and the game holds full speed before
	// the state load. Gameplay after the load stays at full speed with the EE's lead under the margin. The load restarts
	// the count, so the close call gives the back thread the prime before the count completes again.
	Rig rig = SplitRig();
	rig.host = View(kDuo);
	rig.paced = true;
	double fps = 40.0;
	rig.fps_of = [&](const Plan&) { return fps; };
	const double rest = 854.0 / 1024.0;
	rig.Begin(StandingLayout(rig.host, rig.limits));
	const auto feed = [&](double ee, double gsback) {
		rig.demand = PrimeDemand(rig.in_effect, rest, ee, 300, gsback, 300);
		return rig.Feed().kind;
	};
	for (int i = 0; i < 3; i++)
		feed(720, 20);
	ASSERT_EQ(rig.in_effect.prime_owner, Thread::EE);
	fps = 59.94;
	for (uint32_t i = 0; i < rig.ctl.GetPolicy().headroom_windows + 4; i++)
		EXPECT_EQ(feed(720, 20), Kind::None);
	ASSERT_EQ(rig.in_effect.prime_owner, Thread::EE);
	rig.ctl.OnDisturbance(Disturbance::SceneBreak);
	feed(520, 500); // the window the load arrived in
	EXPECT_EQ(feed(520, 500), Kind::None);
	EXPECT_EQ(feed(520, 500), Kind::None);
	EXPECT_EQ(feed(520, 500), Kind::Prime);
	EXPECT_EQ(rig.in_effect.prime_owner, Thread::GSBack);
}

TEST(PlacementPrime, AVu1ThreadOverTheMarginTakesThePrimeOnlyWhileTheEeWaitsOnIt)
{
	// Spider-Man 3's last stretch on the SD865: VU1 does more work than the back thread by over a tenth of the frame, but
	// the EE waits on the GS (12 to 22% of the window) and never on VU1; the back thread on the prime ran 6 to 7% faster
	// than VU1 there. VU1 is given the prime only while the EE waits on it the most, by the margin.
	Rig rig = SplitRig();
	const double rest = 871.0 / 1024.0;
	rig.Begin(StandingLayout(rig.host, rig.limits));
	for (int i = 0; i < 20; i++)
	{
		rig.demand = Waiting(PrimeDemand(rig.in_effect, rest, 500, 300, 500, 620), 0.22, 0.0);
		rig.Feed();
	}
	EXPECT_TRUE(PrimeActions(rig).empty()) << PrimeActions(rig).front().reason;
	for (int i = 0; i < 3; i++)
	{
		rig.demand = Waiting(PrimeDemand(rig.in_effect, rest, 500, 300, 500, 620), 0.05, 0.2);
		rig.Feed();
	}
	EXPECT_EQ(rig.in_effect.prime_owner, Thread::VU1);
}

TEST(PlacementPrime, AnEeOverTheMarginThatWaitsOnTheGsDoesNotKeepThePrime)
{
	// Spider-Man 3 on the Duo: with the EE on cpu7 it waits on the GS a quarter of the window (25.4%), with the back
	// thread there almost never (0.2%), and the back thread on cpu7 is 4.9% faster. The EE is given the prime only while
	// all its waits are under the margin, however far its work reads ahead.
	Rig rig = SplitRig();
	rig.host = View(kDuo);
	const double rest = 854.0 / 1024.0;
	Plan ee = StandingLayout(rig.host, rig.limits);
	ee.prime_owner = Thread::EE;
	rig.Begin(ee);
	const auto feed = [&] {
		rig.demand = Waiting(PrimeDemand(rig.in_effect, rest, 620, 300, 500, 300), 0.254, 0.0);
		return rig.Feed().kind;
	};
	EXPECT_EQ(feed(), Kind::None);
	EXPECT_EQ(feed(), Kind::None);
	EXPECT_EQ(feed(), Kind::Prime);
	EXPECT_EQ(rig.in_effect.prime_owner, Thread::GSBack);
	EXPECT_EQ(ProcessorMasks(rig.in_effect)[Idx(Thread::GSBack)], 0x80u);
}

TEST(PlacementPrime, AWindowWithoutTheEesWaitsDoesNotCount)
{
	// The EE 20% ahead takes the prime in the third window whose waits were measured, not before.
	Rig rig = SplitRig();
	const double rest = 871.0 / 1024.0;
	rig.Begin(StandingLayout(rig.host, rig.limits));
	const auto feed = [&](bool measured) {
		rig.demand = PrimeDemand(rig.in_effect, rest, 700, 300, 500, 300);
		rig.demand.ee_waits_measured = measured;
		return rig.Feed().kind;
	};
	for (int i = 0; i < 10; i++)
		EXPECT_EQ(feed(false), Kind::None);
	EXPECT_EQ(feed(true), Kind::None);
	EXPECT_EQ(feed(false), Kind::None);
	EXPECT_EQ(feed(true), Kind::None);
	EXPECT_EQ(feed(true), Kind::Prime);
	EXPECT_EQ(rig.in_effect.prime_owner, Thread::EE);
}

TEST(PlacementPrime, AChallengerTakesThePrimeOnlyAboveTheMarginForThreeWindowsInARow)
{
	// Work is in ms per second, so the margin, 10% of the frame, is 100.
	Rig rig = SplitRig();
	rig.demand = FrameDemand(500, 300, 600, 400);
	rig.Begin(StandingLayout(rig.host, rig.limits));
	rig.FeedFor(5.0);
	ASSERT_TRUE(PrimeActions(rig).empty()) << "the back thread is the busiest and was named";

	// VU1 on an A77 at 0.85, the EE waiting on it: 760 is 646 on the prime, 46 above the owner: under the margin, for good.
	rig.demand = Waiting(FrameDemand(500, 300, 600, 760), 0.0, 0.2);
	rig.FeedFor(10.0);
	EXPECT_TRUE(PrimeActions(rig).empty());

	// 880 is 748 on the prime, 148 above: two windows of it and then one under the margin start the streak over.
	rig.demand = Waiting(FrameDemand(500, 300, 600, 880), 0.0, 0.2);
	EXPECT_EQ(rig.Feed().kind, Kind::None);
	EXPECT_EQ(rig.Feed().kind, Kind::None);
	rig.demand = Waiting(FrameDemand(500, 300, 600, 760), 0.0, 0.2);
	EXPECT_EQ(rig.Feed().kind, Kind::None);
	rig.demand = Waiting(FrameDemand(500, 300, 600, 880), 0.0, 0.2);
	EXPECT_EQ(rig.Feed().kind, Kind::None);
	EXPECT_EQ(rig.Feed().kind, Kind::None);
	const ControllerAction third = rig.Feed();
	EXPECT_EQ(third.kind, Kind::Prime);
	EXPECT_EQ(third.plan.prime_owner, Thread::VU1);
}

TEST(PlacementPrime, AChallengerAsBusyAsTheStandingOwnerNeverTakesThePrime)
{
	// Spider-Man 3 on the SD865, a third boot: a first window that gave the prime to the VU1 thread on 11.34 against the GS
	// back thread's 11.27 ms of work a frame ran the game at 94% for 2 s and set off an IOP thread trial with 370 to
	// 529 ms frames. VU1 812 ms a second on an A77 is 690 on the prime, against the back thread's 685: the standing owner
	// keeps it.
	Rig rig = SplitRig();
	rig.demand = FrameDemand(685, 405, 685, 812);
	rig.Begin(StandingLayout(rig.host, rig.limits));
	rig.FeedFor(30.0);
	EXPECT_TRUE(PrimeActions(rig).empty()) << rig.log.front().reason;
	EXPECT_EQ(rig.in_effect.prime_owner, Thread::GSBack);
}

TEST(PlacementPrime, AStructuralTrialAfterAPrimeChangeWaitsForAFreshBaseline)
{
	// A game at full speed whose prime changes hands (the EE well above the back thread, past the margin) and which runs
	// at 94% under the new owner. The windows right after the change are its settle and a fresh baseline; only then do
	// slow windows count toward a structural trial.
	Rig rig = SplitRig();
	rig.limits = {Choice::Free, Choice::On, Choice::On};
	rig.fps_of = [](const Plan& p) { return p.prime_owner == Thread::EE ? 56.3 : 59.94; };
	rig.demand = FrameDemand(500, 300, 600, 400);
	rig.Begin(StandingLayout(rig.host, rig.limits));
	rig.FeedFor(20.0);
	ASSERT_TRUE(rig.log.empty()) << rig.log.front().reason;

	rig.demand = FrameDemand(900, 300, 600, 400); // the EE 900 on an A77, 765 on the prime: 165 above, for three windows
	double at = -1, trial = -1;
	for (double t = 0; t < 30.0; t += 0.5)
	{
		const ControllerAction a = rig.Feed();
		if (a.kind == Kind::Prime)
			at = t;
		// The EE is 90% of the frame: the IOP rule's switch, at the door a trial would take.
		if ((a.kind == Kind::StartTrial || a.kind == Kind::Keep) && trial < 0)
			trial = t;
	}
	ASSERT_GE(at, 0.0);
	ASSERT_GE(trial, 0.0) << "the game is slow under the new owner: a switch comes in the end";
	const ControllerPolicy& policy = rig.ctl.GetPolicy();
	const double fresh = policy.settle_seconds + policy.baseline_windows * 0.5;
	EXPECT_GE(trial - at, fresh + policy.below_windows * 0.5 - 1e-9) << "a fresh baseline, then the slow streak";
}

TEST(PlacementPrime, ThePrimeDoesNotMoveDuringATrialOrWhileHeld)
{
	Rig rig = SplitRig();
	rig.demand = FrameDemand(500, 300, 600, 400);
	rig.Begin(StandingLayout(rig.host, rig.limits));
	rig.FeedFor(5.0);
	rig.held = true;
	rig.demand = FrameDemand(900, 300, 400, 400);
	rig.FeedFor(10.0);
	EXPECT_TRUE(PrimeActions(rig).empty());
	rig.held = false;
	rig.FeedFor(5.0);
	EXPECT_EQ(rig.in_effect.prime_owner, Thread::EE);
}

namespace
{
	// The SD865 with the split and the VU1 thread on, the IOP thread free, a slow game whose GS back thread is the busiest
	// of the prime's contenders: the structural trial the controller runs is the IOP thread's.
	Rig SlowSplitRig()
	{
		Rig rig;
		rig.limits = {Choice::Free, Choice::On, Choice::On};
		rig.fps_of = [](const Plan&) { return 48.0; };
		rig.demand = FrameDemand(500, 300, 600, 400);
		rig.Begin(StandingLayout(rig.host, rig.limits));
		return rig;
	}
} // namespace

TEST(PlacementPrime, TheWindowADisturbanceArrivesInGivesThePrimeToNobody)
{
	// A state load cancels an IOP thread trial. The window it arrives in was measured under the trial, and the caller
	// may still report the trial's plan as in effect: the arbiter does not name an owner from it, or it would put the
	// undone plan back in effect with the prime moved.
	Rig rig = SlowSplitRig();
	const ControllerAction start = rig.FeedUntilAction();
	ASSERT_EQ(start.kind, Kind::StartTrial);
	ASSERT_TRUE(start.plan.iop_thread);
	ASSERT_NE(start.plan.prime, 0u);
	rig.FeedFor(1.0);

	const std::optional<ControllerAction> undo = rig.ctl.OnDisturbance(Disturbance::SceneBreak);
	ASSERT_TRUE(undo && undo->kind == Kind::Undo);
	ASSERT_FALSE(undo->plan.iop_thread);
	rig.demand = FrameDemand(900, 300, 400, 400); // the EE far above the owner, past the margin
	rig.ctl.NotePlanInEffect(start.plan);
	const ControllerAction same_window = rig.Feed();
	EXPECT_NE(same_window.kind, Kind::Prime) << same_window.reason;

	// From the next window on, the plan in effect is the one before the trial, and so is any owner change.
	rig.Carry(*undo);
	rig.FeedFor(5.0);
	for (const ControllerAction& a : PrimeActions(rig))
		EXPECT_FALSE(a.plan.iop_thread) << a.reason;
}

TEST(PlacementPrime, ThePrimeDoesNotMoveBetweenTheTwoLooksOfASwitch)
{
	// The second look starts from the plan before the first, owner included: an owner change between them would be
	// measured with the switch.
	Rig rig = SlowSplitRig();
	rig.fps_of = [](const Plan& p) { return p.iop_thread ? 48.0 * 1.08 : 48.0; };
	const ControllerAction first = rig.FeedUntilAction();
	ASSERT_EQ(first.kind, Kind::StartTrial);
	const ControllerAction undone = rig.FeedUntilAction();
	ASSERT_EQ(undone.kind, Kind::Undo) << undone.reason;

	// VU1 880 ms a second on an A77 is 748 on the prime, 148 above the back thread's 600, the EE waiting on VU1: over the
	// margin every window.
	rig.demand = Waiting(FrameDemand(500, 300, 600, 880), 0.0, 0.2);
	const ControllerAction second = rig.FeedUntilAction(60.0);
	EXPECT_EQ(second.kind, Kind::StartTrial) << second.reason;
	EXPECT_TRUE(PrimeActions(rig).empty()) << PrimeActions(rig).front().reason;
	EXPECT_EQ(second.plan.prime_owner, first.plan.prime_owner);
}

TEST(PlacementController, ASecondLookIsNotRunAtFullSpeed)
{
	// The split's first look from 96.9% reaches full speed. By the baseline after it the game is at 99.3% without the
	// split, within the look's bar of the baseline before it, so the look counts; but a structural switch is never
	// tried at full speed, a second look included. The pair ends with no verdict, as a cancelled look does.
	ShortOfFullSpeed g(59.9, true);
	const ControllerAction start = g.rig.FeedUntilAction(30.0);
	ASSERT_EQ(start.kind, Kind::StartTrial);
	ASSERT_TRUE(start.plan.gs_split);
	const ControllerAction first = g.rig.FeedUntilAction();
	ASSERT_EQ(first.kind, Kind::Undo) << first.reason;
	g.rig.fps_of = [](const Plan& p) { return p.gs_split ? 59.9 : 59.5; };

	g.rig.FeedFor(60.0);
	EXPECT_EQ(g.rig.Count(Kind::StartTrial, TrialKind::Structural), 1u) << g.rig.log.back().reason;
	EXPECT_EQ(g.rig.Count(Kind::Keep), 0u);
	EXPECT_FALSE(g.rig.ctl.HasTurn());
}

TEST(PlacementPrime, AStoredPlanHasNoPrimeAndIsStillTheSamePlan)
{
	// The store writes masks by class, so a kept or rejected plan comes back without its prime. A rejected plan
	// still matches the plan in effect with one.
	const HostView host = View(kSd865);
	const Plan standing = StandingLayout(host, Fixed(false, true, true));
	Plan stored = standing;
	stored.prime = 0;
	EXPECT_TRUE(PlacementController::SamePlan(stored, standing));
	EXPECT_TRUE(PlacementController::IsRejected(standing, standing, {stored}));
	EXPECT_EQ(FitPrime(stored, PrimeOf(host)), standing);
}

// --- the game database ---

TEST(PlacementGameDb, TheThreadEntriesForceAndBackThreadIsNotRead)
{
	// iopThread: 1 is read (DecideThread makes it Auto's start). backThread: 1 is not read: the controller turns the split
	// on by measurement.
	GameDatabaseSchema::GameEntry entry;
	entry.speedHacks.emplace_back(SpeedHack::IOPThread, 1);
	entry.gsHWFixes.emplace_back(GameDatabaseSchema::GSHWFixId::BackThread, 1);
	GameDbStructure db = ReadGameDbStructure(&entry);
	EXPECT_EQ(db.iop_thread, std::optional<bool>(true));
	EXPECT_FALSE(db.vu1_thread.has_value());

	GameDatabaseSchema::GameEntry off;
	off.speedHacks.emplace_back(SpeedHack::IOPThread, 0);
	off.speedHacks.emplace_back(SpeedHack::MTVU, 0);
	db = ReadGameDbStructure(&off);
	ASSERT_TRUE(db.iop_thread.has_value());
	EXPECT_FALSE(*db.iop_thread) << "an entry that keeps a title off the IOP thread stays forced";
	ASSERT_TRUE(db.vu1_thread.has_value());
	EXPECT_FALSE(*db.vu1_thread);

	EXPECT_FALSE(ReadGameDbStructure(nullptr).iop_thread.has_value());
}

TEST(PlacementGameDb, AtFullSpeedNothingIsTurnedOn)
{
	Rig rig;
	rig.limits = {};
	rig.demand = LightDemand();
	rig.fps_of = [](const Plan&) { return 59.94; };
	rig.Begin(StandingLayout(rig.host, rig.limits));
	rig.FeedFor(60.0);
	EXPECT_EQ(rig.Count(Kind::StartTrial, TrialKind::Structural), 0u);
	EXPECT_FALSE(rig.in_effect.iop_thread);
	EXPECT_FALSE(rig.in_effect.gs_split);
}

namespace
{
	// The IOP thread's switches in a log: actions that changed whether it runs, starting from `start`.
	size_t IopSwitches(const std::vector<ControllerAction>& log, bool start)
	{
		size_t n = 0;
		bool on = start;
		for (const ControllerAction& a : log)
		{
			if (a.kind == Kind::None || a.kind == Kind::Remember)
				continue;
			if (a.plan.iop_thread != on)
			{
				n++;
				on = a.plan.iop_thread;
			}
		}
		return n;
	}

} // namespace

namespace
{
	// God of War II on the RG 476H in a fight (the owner's log, IOP thread on Auto): the EE thread 98 to 99% of the
	// frame. The IOP thread's first look measured +7.5%; its second 54.26 -> 49.79 fps, and the baseline after the undo
	// was 47.54: the scene got heavier during the second look. `heavier` is the frame rate of each plan from then on.
	struct OwnersFight
	{
		Rig rig;

		OwnersFight()
		{
			rig.host = View({336, 336, 336, 336, 869, 869, 869, 1024});
			rig.limits = {};
			rig.demand = Shape(52.7, 980, 770, 0, 650, 0);
			rig.fps_of = [this](const Plan& p) {
				switch (rig.Count(Kind::StartTrial))
				{
					case 0:
						return 54.0;
					case 1:
						return p.iop_thread ? 58.05 : 54.26; // +7.5%; the baseline after it held
					case 2:
						return p.iop_thread ? 49.79 : 47.54; // -8.2% against 54.26, and the scene heavier after it
					default:
						return p.iop_thread ? 51.5 : 47.54; // in the heavier scene the IOP thread is worth +8.3%
				}
			};
			rig.Begin(StandingLayout(rig.host, rig.limits));
		}
	};
} // namespace

namespace
{
	// The owner's fight with the GS saturated instead (GS 98% of the frame, EE 30%): the split relieves the GS, and its
	// second look is void in the same way.
	struct GsFight
	{
		Rig rig;

		GsFight()
		{
			rig.host = View({336, 336, 336, 336, 869, 869, 869, 1024});
			rig.limits = Fixed(false, false, true);
			rig.limits.gs_split = Choice::Free;
			rig.demand = Shape(52.7, 300, 980, 0, 650, 0);
			rig.fps_of = [this](const Plan& p) {
				switch (rig.Count(Kind::StartTrial))
				{
					case 0:
						return 54.0;
					case 1:
						return p.gs_split ? 58.05 : 54.26;
					case 2:
						return p.gs_split ? 49.79 : 47.54;
					default:
						return p.gs_split ? 51.5 : 47.54;
				}
			};
			rig.Begin(StandingLayout(rig.host, rig.limits));
		}
	};
} // namespace

TEST(PlacementController, ALookWhoseBaselineMovedAroundItIsVoid)
{
	GsFight f;
	const ControllerAction first = f.rig.FeedUntilAction();
	ASSERT_EQ(first.kind, Kind::StartTrial);
	ASSERT_TRUE(first.plan.gs_split) << first.reason;
	const ControllerAction look1 = f.rig.FeedUntilAction();
	ASSERT_EQ(look1.kind, Kind::Undo);
	ASSERT_EQ(f.rig.FeedUntilAction().kind, Kind::StartTrial) << "the bracket of the first look held: a second look";
	const ControllerAction look2 = f.rig.FeedUntilAction();
	ASSERT_EQ(look2.kind, Kind::Undo) << look2.reason;
	EXPECT_FALSE(look2.remembered) << look2.reason;

	// 54.26 / 49.79 / 47.54: the baseline moved 12.4% around the second look, over its bar. Void: no loss, no win, and
	// tried again after the backoff.
	const ControllerAction verdict = f.rig.FeedUntilVerdict();
	EXPECT_EQ(verdict.kind, Kind::None) << verdict.reason;
	EXPECT_NE(verdict.reason.find("is void"), std::string::npos) << verdict.reason;
	EXPECT_NE(verdict.reason.find("54.26 -> 47.54"), std::string::npos) << verdict.reason;
	EXPECT_TRUE(f.rig.ctl.Rejected().empty());
	EXPECT_FALSE(f.rig.in_effect.gs_split);
}

TEST(PlacementController, AVoidLookOrTwoLooksThatDisagreeAreBoundedPerSession)
{
	// The scene gets 12% heavier during every second look: +7.5%, then -8.2%, then a baseline that moved. Each pair is
	// void, at most max_cancels of them, then the switch is given up for the session and nothing is remembered.
	GsFight f;
	f.rig.fps_of = [&](const Plan& p) {
		const size_t s = f.rig.Count(Kind::StartTrial);
		const double base = 54.0 * std::pow(0.88, static_cast<double>(s / 2));
		if (!p.gs_split)
			return base;
		return (s % 2) ? base * 1.075 : 54.0 * std::pow(0.88, static_cast<double>((s - 1) / 2)) * 0.918;
	};
	f.rig.FeedFor(600.0);
	const size_t split_starts = std::count_if(f.rig.log.begin(), f.rig.log.end(),
		[](const ControllerAction& a) { return a.kind == Kind::StartTrial && a.plan.gs_split; });
	EXPECT_EQ(split_starts, 2u * f.rig.ctl.GetPolicy().max_cancels) << "two looks a try, max_cancels tries";
	EXPECT_TRUE(f.rig.ctl.Rejected().empty());
}

TEST(PlacementController, ATrialWindowWhoseGameWorkMovedDoesNotCount)
{
	// The trial's windows draw 30% more GS primitives a frame than the baseline's: the game is doing something else, so
	// those windows say nothing about the switch. After as many as a look measures, the trial is cancelled, not a loss.
	Rig rig;
	rig.limits = {};
	const Plan standing = StandingLayout(rig.host, rig.limits);
	rig.fps_of = [&](const Plan& p) { return PlacementController::StructuralDistance(p, standing) ? 38.0 : 40.0; };
	rig.guest_of = [&](const Plan&) {
		const bool trial = rig.ctl.GetState() == PlacementController::State::Trial;
		return std::optional<GuestLoad>(GuestLoad{trial ? 13000.0 : 10000.0, 120.0});
	};
	rig.Begin(standing);
	ASSERT_EQ(rig.FeedUntilAction().kind, Kind::StartTrial);
	const ControllerAction undo = rig.FeedUntilAction();
	ASSERT_EQ(undo.kind, Kind::Undo);
	EXPECT_FALSE(undo.remembered);
	EXPECT_NE(undo.reason.find("the game's own work moved (GS primitives 13000 a frame against 10000"), std::string::npos) << undo.reason;
	EXPECT_TRUE(rig.ctl.Rejected().empty());

	// The same guest load as the baseline's (within 10%), and the -5% look counts.
	Rig calm;
	calm.limits = {};
	calm.fps_of = rig.fps_of;
	calm.guest_of = [&](const Plan&) {
		const bool trial = calm.ctl.GetState() == PlacementController::State::Trial;
		return std::optional<GuestLoad>(GuestLoad{trial ? 10800.0 : 10000.0, 120.0});
	};
	calm.Begin(standing);
	ASSERT_EQ(calm.FeedUntilAction().kind, Kind::StartTrial);
	const ControllerAction look = calm.FeedUntilAction();
	ASSERT_EQ(look.kind, Kind::Undo);
	EXPECT_NE(look.reason.find("no gain on the first look"), std::string::npos) << look.reason;
}

TEST(PlacementController, ASwitchBackingOffGivesUpTheTurn)
{
	// The split's second look is void and the split waits out its backoff. Nothing of placement's runs meanwhile, so
	// auto-tune may run a lever trial: the turn is given up until the split's next look, and placement is not done
	// trying either, so the EE governor still waits.
	GsFight f;
	ASSERT_EQ(f.rig.FeedUntilVerdict().kind, Kind::None);
	size_t windows = 0, turn = 0;
	bool tried_again = false;
	for (double t = 0; t < 120.0; t += 0.5)
	{
		const ControllerAction a = f.rig.Feed();
		if (a.kind == Kind::StartTrial)
		{
			EXPECT_TRUE(a.plan.gs_split);
			EXPECT_TRUE(f.rig.ctl.HasTurn()) << "a look in flight has it";
			tried_again = true;
			break;
		}
		windows++;
		turn += f.rig.ctl.HasTurn();
		EXPECT_FALSE(f.rig.ctl.DoneTrying());
	}
	EXPECT_TRUE(tried_again);
	EXPECT_GT(windows, 50u) << "the backoff ran";
	EXPECT_LE(turn, 1u) << "the window that opens the next look at most";
}

TEST(PlacementController, APairOfLooksOnceStartedKeepsTheTurnPastItsAllowance)
{
	// Spider-Man 3 on the SD865, a second boot: placement's 138 s allowance ran out before the night scene gave it a
	// switch to try, and auto-tune began a download-mode trial with the split's second look due. A pair of looks, once
	// started, has the turn until its verdict.
	Rig rig;
	rig.limits = {};
	const Plan standing = StandingLayout(rig.host, rig.limits);
	rig.fps_of = [&](const Plan& p) { return PlacementController::StructuralDistance(p, standing) ? 41.6 : 40.0; };
	rig.Begin(standing);
	rig.held = true;
	rig.FeedFor(TurnSeconds(rig.ctl.GetPolicy()) + 10.0);
	rig.held = false;
	ASSERT_EQ(rig.FeedUntilAction().kind, Kind::StartTrial);
	ASSERT_EQ(rig.FeedUntilAction().kind, Kind::Undo) << "the first look";
	size_t windows = 0, turn = 0;
	for (double t = 0; t < 60.0; t += 0.5)
	{
		const ControllerAction a = rig.Feed();
		if (a.kind == Kind::Keep)
			break;
		windows++;
		turn += rig.ctl.HasTurn();
	}
	EXPECT_EQ(rig.log.back().kind, Kind::Keep) << rig.log.back().reason;
	EXPECT_EQ(turn, windows);
}

TEST(PlacementController, WaitingForAQuietBaselineGivesUpTheTurn)
{
	// A scene whose frame rate swings 12% window to window: no look is run against it. Auto-tune may go meanwhile.
	bool calm = false;
	NoisyStart s([&](int k) { return calm ? 40.0 : (k % 2 ? 44.8 : 35.2); });
	std::vector<std::string> notes;
	EXPECT_EQ(s.Next(&notes, 30.0).kind, Kind::None);
	ASSERT_FALSE(notes.empty());
	size_t turn = 0;
	for (int i = 0; i < 20; i++)
	{
		s.rig.Feed();
		turn += s.rig.ctl.HasTurn();
	}
	EXPECT_EQ(turn, 0u);
	EXPECT_FALSE(s.rig.ctl.DoneTrying()) << "the switch is still to try";

	calm = true;
	ASSERT_EQ(s.Next().kind, Kind::StartTrial);
	EXPECT_TRUE(s.rig.ctl.HasTurn());
}

TEST(PlacementController, TheOwnersFightTurnsTheIopThreadOnOnceAndAStateLoadLeavesItOn)
{
	// The owner's log: its looks at the IOP thread came to +7.5%, then a void second look as the scene got heavier. Now
	// no look is taken: on at the first slowdown, stored, and a state load or a heavier scene does not turn it off.
	OwnersFight f;
	const ControllerAction a = f.rig.FeedUntilAction();
	ASSERT_EQ(a.kind, Kind::Keep) << a.reason;
	EXPECT_TRUE(a.plan.iop_thread);
	EXPECT_TRUE(a.store);
	EXPECT_NE(a.reason.find("the EE thread is 98% of the frame: the IOP thread relieves it, so it is turned on and stored without a trial"),
		std::string::npos)
		<< a.reason;
	f.rig.FeedFor(30.0);
	if (std::optional<ControllerAction> d = f.rig.ctl.OnDisturbance(Disturbance::SceneBreak))
		f.rig.Carry(*d);
	f.rig.FeedFor(300.0);
	EXPECT_TRUE(f.rig.in_effect.iop_thread);
	EXPECT_EQ(IopSwitches(f.rig.log, false), 1u);
}

TEST(PlacementController, AFreeTrialIsJudgedOnItsTotalCpuNotTheMedianWindow)
{
	// The RG 476H kept a sleep on "CPU 34.89 -> 12.08 ms per frame (-65.4%)" while its threads were busy about 3.6
	// cores: some 60 ms a frame. Processor time that reaches the counters in lumps reads low in most half-second
	// windows and very high in a few; the median window then shows a saving the process never made. Here the trial
	// costs what the baseline costs, 60 ms a frame, but three windows in four read 12 and the fourth 204.
	Rig rig;
	rig.demand = LookedDemand();
	rig.fps_of = [](const Plan&) { return 59.94; };
	int k = 0;
	rig.cpu_of = [&](const Plan& p) {
		if (p.waits == StandingLayout(rig.host, rig.limits).waits)
			return 60.0;
		return (++k % 4 == 0) ? 204.0 : 12.0;
	};
	rig.Begin(StandingLayout(rig.host, rig.limits));
	const ControllerAction start = rig.FeedUntilAction();
	ASSERT_EQ(start.kind, Kind::StartTrial);
	ASSERT_EQ(start.trial, TrialKind::Free);
	const ControllerAction verdict = rig.FeedUntilAction();
	EXPECT_EQ(verdict.kind, Kind::Undo) << verdict.reason;
	EXPECT_NEAR(verdict.after, 60.0, 1e-9) << verdict.reason;
	EXPECT_NE(verdict.reason.find("3.6 -> 3.6 processors busy"), std::string::npos) << "readable against the performance log: " << verdict.reason;
}

TEST(PlacementController, AFreeTrialNeedsABaselineWhoseCpuHolds)
{
	// The RG 476H kept a sleep on "CPU 34.89 -> 12.08 ms per frame (-65.4%)", the window it started on reading 14.35: a
	// baseline whose processor time per frame swings that much cannot show a 3% saving, and no trial is started on it.
	Rig rig;
	rig.demand = LightDemand();
	rig.fps_of = [](const Plan&) { return 59.94; };
	int k = 0;
	static const double swing[] = {14.35, 34.89, 45.0, 38.0};
	rig.cpu_of = [&](const Plan&) { return swing[k++ % 4]; };
	rig.Begin(StandingLayout(rig.host, rig.limits));
	rig.FeedFor(120.0);
	EXPECT_EQ(rig.Count(Kind::StartTrial), 0u);
}

namespace
{
	// God of War II on the MQ65, first boot r1a of the device check: 44 fps without the IOP thread, 50 to 54 with it. Inside
	// the second look a stall of unknown cause: four half-second windows at 36, 14, 34 and 40 fps whose longest frames were
	// 108, 92, 49 and 42 ms. `first` is the gain the first look measures.
	struct StallInSecondLook
	{
		Rig rig;
		int measured = 0; // windows of the second look past its settle
		explicit StallInSecondLook(double first)
		{
			rig.host = View(kMq65);
			rig.limits = {};
			rig.demand = Shape(44.0, 800, 711, 0, 707, 0); // the EE at 80% here, so the IOP thread is a trial
			static const double fps[] = {36, 14, 34, 40};
			static const double longest[] = {108, 92, 49, 42};
			const auto in_second_measure = [this] {
				const std::optional<Plan> t = rig.ctl.TrialPlan();
				return t && rig.Count(Kind::StartTrial) == 2 && rig.ctl.DescribeJson().find("\"settle_left\":0.00") != std::string::npos;
			};
			rig.fps_of = [this, first, in_second_measure](const Plan& p) {
				if (!p.iop_thread)
					return 44.0;
				if (rig.Count(Kind::StartTrial) == 1)
					return 44.0 * (1.0 + first);
				if (in_second_measure() && measured < 4)
					return fps[measured++];
				return 51.0;
			};
			rig.longest_of = [this, in_second_measure](const Plan& p) {
				if (p.iop_thread && in_second_measure() && measured >= 1 && measured <= 4)
					return longest[measured - 1];
				return 1000.0 / rig.fps_of(p) * 0 + 22.0;
			};
			rig.Begin(StandingLayout(rig.host, rig.limits));
		}
	};
} // namespace

TEST(PlacementController, AStallInsideASecondLookDoesNotDecideIt)
{
	// The device check stored the IOP thread as a loss on this (+14.9%, then -27.2%), and every later boot ran 12.6% under
	// master. With a first look of +7%, the stall's windows (frames over four times the baseline's) and the window after
	// each are passed over, the look reads the IOP thread's own frame rate, and it is kept.
	StallInSecondLook g(0.07);
	const ControllerAction start = g.rig.FeedUntilAction();
	ASSERT_EQ(start.kind, Kind::StartTrial);
	ASSERT_TRUE(start.plan.iop_thread);
	const ControllerAction verdict = g.rig.FeedUntilVerdict();
	ASSERT_EQ(verdict.kind, Kind::Keep) << verdict.reason;
	EXPECT_TRUE(verdict.plan.iop_thread);
	EXPECT_EQ(g.measured, 4) << "the stall happened inside the second look";
	EXPECT_TRUE(g.rig.ctl.Rejected().size() == 1 && !g.rig.ctl.Rejected()[0].iop_thread) << "only the plan it beat";
}

TEST(PlacementController, AFirstLookFarOverTheBarIsNotKeptAlone)
{
	// God of War II on the RG 55G1: the split's first look was +14.2%, nearly five bars, and it was kept on that look; the
	// boot then ran 56.3 fps against master's 58.4. Every switch needs two looks that agree: here the second is -3.5%, so
	// there is no verdict and nothing is kept or remembered.
	std::vector<ControllerAction> a = TwoLooks(0.142, -0.035);
	ASSERT_EQ(a.size(), 5u);
	EXPECT_EQ(a[0].kind, Kind::StartTrial);
	EXPECT_EQ(a[1].kind, Kind::Undo) << a[1].reason;
	EXPECT_FALSE(a[1].remembered);
	EXPECT_EQ(a[2].kind, Kind::StartTrial);
	EXPECT_EQ(a[3].kind, Kind::Undo) << a[3].reason;
	EXPECT_EQ(a[4].kind, Kind::None);
	EXPECT_NE(a[4].reason.find("inconclusive"), std::string::npos) << a[4].reason;

	// Two such looks keep it, on the second.
	a = TwoLooks(0.142, 0.142);
	ASSERT_EQ(a.size(), 4u);
	EXPECT_EQ(a[3].kind, Kind::Keep) << a[3].reason;
}

TEST(PlacementController, ALayoutChangeCancelsATrialInFlightAndStoresNothing)
{
	// The processors the process may use changed during a trial: what the trial measured was the old layout's. It is
	// undone with no verdict, nothing remembered, stored or counted, whatever the switch; the new layout's own record
	// then starts the controller over.
	const auto check = [](Rig& rig, const char* what) {
		const Plan before = rig.in_effect;
		const ControllerAction start = rig.FeedUntilAction();
		ASSERT_EQ(start.kind, Kind::StartTrial) << what;
		rig.FeedFor(3.0);
		const std::optional<ControllerAction> a = rig.ctl.OnDisturbance(Disturbance::LayoutChange);
		ASSERT_TRUE(a.has_value()) << what;
		EXPECT_EQ(a->kind, Kind::Undo) << what << ": " << a->reason;
		EXPECT_TRUE(PlacementController::SamePlan(a->plan, before)) << what << ": back to the plan before the trial";
		EXPECT_FALSE(a->remembered) << what;
		EXPECT_FALSE(a->store) << what;
		EXPECT_TRUE(rig.ctl.Rejected().empty()) << what;
	};
	OwnersFight iop; // the IOP thread with the EE at 80%, a trial
	iop.rig.demand = Shape(52.7, 800, 600, 0, 650, 0);
	check(iop.rig, "IOP thread");
	GsFight split; // the split for a saturated GS
	check(split.rig, "GS split");
}

namespace
{
	// The owner's fight on the RG 476H (God of War II, IOP thread on Auto): the EE thread 98% of the frame, 79 to 90% speed,
	// the scene swinging between 47.5 and 54 fps every 2 s. The IOP thread is worth +3.6% wherever the scene is.
	struct SwingingFight
	{
		Rig rig;
		int k = 0;
		SwingingFight()
		{
			rig.host = View({336, 336, 336, 336, 869, 869, 869, 1024});
			rig.limits = {};
			rig.demand = Shape(52.7, 980, 770, 0, 650, 0);
			rig.fps_of = [this](const Plan& p) {
				static const double swing[] = {54.0, 47.5, 52.1, 49.8, 53.9, 51.0};
				const double f = swing[(k++ / 4) % 6];
				return p.iop_thread ? f * 1.036 : f;
			};
			rig.Begin(StandingLayout(rig.host, rig.limits));
		}
	};
} // namespace

TEST(PlacementIopRule, ASaturatedEeBelowFullSpeedGetsTheIopThreadInOneSwitchAndStoresIt)
{
	SwingingFight f;
	f.rig.FeedFor(300.0);
	ASSERT_FALSE(f.rig.log.empty());
	const ControllerAction& first = f.rig.log.front();
	EXPECT_EQ(first.kind, Kind::Keep) << first.reason;
	EXPECT_TRUE(first.plan.iop_thread) << first.reason;
	EXPECT_TRUE(first.store);
	EXPECT_EQ(IopSwitches(f.rig.log, false), 1u) << "one switch: no looks, no baseline after, no round trip";
	EXPECT_TRUE(f.rig.in_effect.iop_thread);
	for (const ControllerAction& a : f.rig.log)
	{
		EXPECT_FALSE(a.kind == Kind::StartTrial && a.plan.iop_thread && !a.plan.gs_split && a.plan.vu1_thread) << "no trial of it: " << a.reason;
		EXPECT_FALSE(a.remembered && a.tried.iop_thread && !a.plan.iop_thread) << "never stored as not helping: " << a.reason;
	}
	for (const Plan& r : f.rig.ctl.Rejected())
		EXPECT_FALSE(r.iop_thread && !r.gs_split) << "the IOP thread is not a loss";
}

TEST(PlacementIopRule, ALaterBootStartsWithItOnAndTriesNothingAboutIt)
{
	SwingingFight first;
	first.rig.FeedFor(120.0);
	ASSERT_TRUE(first.rig.in_effect.iop_thread);
	const Plan stored = first.rig.in_effect;

	// Below full speed, with the EE saturated or not, and at full speed with headroom.
	for (const int shape : {0, 1, 2})
	{
		SwingingFight later;
		if (shape == 1)
			later.rig.demand = Shape(40.76, 660, 842, 0, 347, 300); // the GS fuller
		if (shape == 2)
		{
			later.rig.demand = LightDemand();
			later.rig.fps_of = [](const Plan&) { return 59.94; };
		}
		later.rig.Begin(stored, first.rig.ctl.Rejected());
		later.rig.FeedFor(300.0);
		EXPECT_EQ(IopSwitches(later.rig.log, true), 0u) << "shape " << shape;
		EXPECT_TRUE(later.rig.in_effect.iop_thread) << "shape " << shape;
	}
}

TEST(PlacementIopRule, AStoredLossOfTheIopThreadFromAnOlderBuildDoesNotBlockIt)
{
	SwingingFight f;
	Plan iop_lost = f.rig.in_effect;
	iop_lost.iop_thread = true;
	iop_lost = StandingMasks(iop_lost, DeriveClasses(f.rig.host));
	f.rig.Begin(f.rig.in_effect, {iop_lost});
	f.rig.FeedFor(60.0);
	ASSERT_FALSE(f.rig.log.empty());
	EXPECT_EQ(f.rig.log.front().kind, Kind::Keep) << f.rig.log.front().reason;
	EXPECT_TRUE(f.rig.log.front().plan.iop_thread);
	EXPECT_TRUE(f.rig.in_effect.iop_thread);
	for (const Plan& r : f.rig.ctl.Rejected())
		EXPECT_FALSE(r.iop_thread && !r.gs_split) << "the old loss is dropped";
}

TEST(PlacementIopRule, ThePlayersOffOrADatabaseOffStopsIt)
{
	SwingingFight f;
	f.rig.limits.iop_thread = Choice::Off;
	f.rig.FeedFor(300.0);
	EXPECT_EQ(IopSwitches(f.rig.log, false), 0u);
	EXPECT_FALSE(f.rig.in_effect.iop_thread);
}

TEST(PlacementIopRule, WithTheGsFullerTheIopThreadIsStillATrial)
{
	// NFS Hot Pursuit 2 on the MQ65: GS 842 ms/s, EE 660 (66%). The IOP thread measured +5 to +8% there; it is tried,
	// after the split, with looks.
	const std::vector<Plan> trials = Distinct(StructuralTrials(kMq65, {40.76, 660, 14, 842, 21, 347}, 120.0));
	ASSERT_GE(trials.size(), 2u);
	EXPECT_TRUE(trials[0].gs_split && !trials[0].iop_thread);
	EXPECT_TRUE(trials[1].iop_thread && !trials[1].gs_split);
}

TEST(PlacementController, TheBootLineNamesTheSleepVerdictsTheRecordHolds)
{
	// The record cannot be read from a shell on Android: the boot line says what a boot started from.
	Plan limiter, gs;
	limiter.waits[static_cast<size_t>(WaitGroup::FrameLimiter)] = Wait::Sleep;
	gs.waits[static_cast<size_t>(WaitGroup::GSForWork)] = Wait::Sleep;
	SleepCounts c;
	EXPECT_EQ(DescribeSleepCounts(c), "none judged");
	c.sleeps.push_back({limiter.waits, {3, 900}, SleepVerdict::Off});
	c.sleeps.push_back({gs.waits, {1, 20}, SleepVerdict::Undecided});
	EXPECT_EQ(DescribeSleepCounts(c), "the frame limiter's wait asleep: ruled off, 3 late in 900 windows; "
	                                  "the GS thread's wait for work asleep: undecided, 1 late in 20 windows");
}

// ---- the sleep verdicts replayed from the device chains ----

namespace
{
	// One title on one device: the CPU per frame with the limiter spinning and asleep, the usual longest frame, the
	// boots of a chain (seconds each), the longest frame of a window the limiter saw late at second `t` of boot `b` (0:
	// not late), spinning or asleep, and the limiter's largest oversleep in the window at that second (0: on time).
	struct DeviceChain
	{
		double cpu_spin = 0, cpu_sleep = 0;
		double usual_ms = 0;
		std::vector<double> boots;
		std::function<double(size_t b, double t, bool asleep)> late_ms;
		std::function<double(size_t b, double t)> overslept_ms = [](size_t, double) { return 0.0; };
	};

	struct BootOutcome
	{
		bool start_asleep = false;
		double asleep_s = 0;
		std::string events;
		SleepCounts counts;
	};

	bool LimiterSleeps(const Plan& p)
	{
		return p.WaitOf(WaitGroup::FrameLimiter) == Wait::Sleep;
	}

	std::vector<BootOutcome> ReplayChain(const DeviceChain& c)
	{
		std::optional<Plan> kept;
		SleepCounts counts;
		std::vector<BootOutcome> out;
		for (size_t b = 0; b < c.boots.size(); b++)
		{
			Rig rig;
			rig.demand = LightDemand();
			// Only the limiter spins enough to be offered, as on the Duo's later boots.
			rig.demand[Thread::GSFront].spin = {};
			rig.demand[Thread::VU1].spin = {};
			rig.fps_of = [](const Plan&) { return 59.94; };
			rig.cpu_of = [&](const Plan& p) { return LimiterSleeps(p) ? c.cpu_sleep : c.cpu_spin; };
			double t = 0;
			rig.late_of = [&](const Plan& p) { return c.late_ms(b, t, LimiterSleeps(p)) > 0; };
			rig.longest_of = [&](const Plan& p) {
				const double l = c.late_ms(b, t, LimiterSleeps(p));
				return l > 0 ? l : c.usual_ms;
			};
			rig.overslept_of = [&](const Plan& p) { return LimiterOverslept(LimiterSleeps(p) ? c.overslept_ms(b, t) : 0.0); };
			const Plan start = kept.value_or(StandingLayout(rig.host, rig.limits));
			rig.in_effect = start;
			rig.ctl.Begin(start, {}, counts, {});
			BootOutcome o;
			o.start_asleep = LimiterSleeps(start);
			for (t = 0; t < c.boots[b] - 1e-9; t += 0.5)
			{
				const ControllerAction a = rig.Feed();
				o.asleep_s += LimiterSleeps(rig.in_effect) ? 0.5 : 0.0;
				if (a.sleep_counts)
					counts = *a.sleep_counts;
				if (a.kind == Kind::Keep || (a.kind == Kind::Undo && a.store))
					kept = a.plan;
				if (!a.reason.empty())
					o.events += fmt::format("      {:6.1f} {}\n", t, a.reason);
			}
			o.counts = counts;
			out.push_back(o);
		}
		return out;
	}

	std::string Describe(const char* name, const std::vector<BootOutcome>& boots)
	{
		std::string s = fmt::format("{}\n", name);
		for (size_t b = 0; b < boots.size(); b++)
		{
			const BootOutcome& o = boots[b];
			s += fmt::format("  boot {:2}: starts {}, limiter asleep {:.0f} s; at the end {}\n{}", b + 1, o.start_asleep ? "asleep" : "spinning",
				o.asleep_s, DescribeSleepCounts(o.counts), o.events);
		}
		return s;
	}

	SleepVerdict LimiterVerdict(const BootOutcome& o)
	{
		for (const SleepEntry& e : o.counts.sleeps)
		{
			if (e.waits[static_cast<size_t>(WaitGroup::FrameLimiter)] == Wait::Sleep)
				return e.verdict;
		}
		return SleepVerdict::Undecided;
	}

	uint32_t LimiterLate(const BootOutcome& o)
	{
		for (const SleepEntry& e : o.counts.sleeps)
		{
			if (e.waits[static_cast<size_t>(WaitGroup::FrameLimiter)] == Wait::Sleep)
				return e.asleep.late;
		}
		return 0;
	}
} // namespace

TEST(PlacementDeviceChains, Burnout3OnTheRg55g1KeepsItsSleep)
{
	// Chain c2: the sleep kept in the first boot (120 s), the later boots 90 s; in the third, a 30.7 ms frame 12 s in
	// (21 ms usual, 60 fps), made by the harness's screenshot with the limiter on time. Then the same chain with that frame
	// in every boot, asleep or spinning, as a player's notifications would make it.
	DeviceChain c;
	c.cpu_spin = 38.2;
	c.cpu_sleep = 36.0;
	c.usual_ms = 20.5;
	c.boots = {120, 90, 90, 90, 90, 90, 90, 90, 90, 90};
	c.late_ms = [](size_t b, double t, bool) { return b == 2 && t == 12.0 ? 30.7 : 0.0; };
	const std::vector<BootOutcome> once = ReplayChain(c);
	std::printf("%s", Describe("Burnout 3, RG 55G1, chain c2", once).c_str());
	c.late_ms = [](size_t, double t, bool) { return t == 12.0 ? 30.7 : 0.0; };
	const std::vector<BootOutcome> every = ReplayChain(c);
	std::printf("%s", Describe("Burnout 3, RG 55G1, chain c2 with the screenshot's frame in every boot", every).c_str());
	for (const std::vector<BootOutcome>* chain : {&once, &every})
	{
		for (size_t b = 1; b < chain->size(); b++)
		{
			EXPECT_TRUE((*chain)[b].start_asleep) << "boot " << b + 1;
			EXPECT_GE((*chain)[b].asleep_s, 89.5) << "boot " << b + 1;
			EXPECT_EQ(LimiterLate((*chain)[b]), 0u) << "boot " << b + 1;
			EXPECT_TRUE((*chain)[b].events.empty()) << "boot " << b + 1 << ": " << (*chain)[b].events;
		}
	}
}

TEST(PlacementDeviceChains, SpiderMan3OnTheDuo)
{
	// The night scene's frame 103 s in is late whatever the waits (master: 45 to 72 ms in 8 of 8 runs; the branch with
	// every wait spinning too): 46 ms against the usual 31.5 (30 fps). Chain c1's first boot had a 64 ms frame there
	// instead. 128.5 s (57 to 67 ms) and 195 s (144 ms) are late too. The EE thread's time off a processor in the 103 s
	// window is 7.2 to 8.5 ms a vsync on the device, raised by the game's own stall with the limiter asleep or spinning,
	// and the limiter itself woke on time: nothing here is the sleep's. First boot 300 s, later ones 165 s, to 20 boots.
	for (const bool c1 : {true, false})
	{
		DeviceChain c;
		c.cpu_spin = 38.4;
		c.cpu_sleep = 36.5;
		c.usual_ms = 31.5;
		c.boots = std::vector<double>(20, 165.0);
		c.boots[0] = 300.0;
		c.late_ms = [c1](size_t b, double t, bool) {
			if (t == 103.0)
				return (c1 && b == 0) ? 64.4 : 46.0;
			if (t == 128.5)
				return 62.0;
			if (t == 195.0)
				return 144.0;
			return 0.0;
		};
		const std::vector<BootOutcome> chain = ReplayChain(c);
		std::printf("%s", Describe(c1 ? "Spider-Man 3, Duo, chain c1" : "Spider-Man 3, Duo, chains c2 and c3", chain).c_str());
		for (size_t b = 1; b < chain.size(); b++)
		{
			EXPECT_TRUE(chain[b].start_asleep) << "boot " << b + 1;
			EXPECT_NE(LimiterVerdict(chain[b]), SleepVerdict::Off) << "boot " << b + 1;
			EXPECT_GE(chain[b].asleep_s, 164.5) << "boot " << b + 1;
		}
		for (const SleepEntry& e : chain.back().counts.sleeps)
			EXPECT_EQ(e.asleep.late, 0u) << "the 103 s frame is the game's: the limiter woke on time";
	}
}

TEST(PlacementDeviceChains, SpiderMan3OnTheSd865)
{
	// The SD865's kernel has no schedstat. At 104 s the limiter saw a late frame whose longest presented frame was the
	// usual 32 to 35 ms; from 125 s the night scene runs at 96% and nearly every window is late, asleep or spinning. The
	// limiter wakes on time: four boots, nothing counted, nothing said about the sleep after its keep.
	DeviceChain c;
	c.cpu_spin = 30.0;
	c.cpu_sleep = 28.8;
	c.usual_ms = 33.4;
	c.boots = {240, 174, 174, 174};
	c.late_ms = [](size_t, double t, bool) { return (t == 104.0 || (t >= 125.0 && t < 200.0)) ? 34.0 : 0.0; };
	const std::vector<BootOutcome> chain = ReplayChain(c);
	std::printf("%s", Describe("Spider-Man 3, SD865", chain).c_str());
	for (size_t b = 1; b < chain.size(); b++)
	{
		EXPECT_TRUE(chain[b].start_asleep) << "boot " << b + 1;
		EXPECT_GE(chain[b].asleep_s, 173.5) << "boot " << b + 1;
		EXPECT_EQ(LimiterLate(chain[b]), 0u) << "boot " << b + 1;
		EXPECT_TRUE(chain[b].events.empty()) << "boot " << b + 1 << ": " << chain[b].events;
	}
}

TEST(PlacementDeviceChains, ShadowOfTheColossusOnTheRg55g1)
{
	// Chain c1: the sleep kept in the first boot (120 s), a 51 ms frame at 57.5 s under it (35.5 usual, 30 fps); the later
	// boots 90 s. The device record has that frame only under the sleep: here it comes in every boot and only asleep, the
	// case most against the sleep. The limiter woke on time.
	DeviceChain c;
	c.cpu_spin = 34.3;
	c.cpu_sleep = 31.0;
	c.usual_ms = 35.5;
	c.boots = std::vector<double>(20, 90.0);
	c.boots[0] = 120.0;
	c.late_ms = [](size_t, double t, bool asleep) { return asleep && t == 57.5 ? 51.0 : 0.0; };
	const std::vector<BootOutcome> chain = ReplayChain(c);
	std::printf("%s", Describe("Shadow of the Colossus, RG 55G1, chain c1", chain).c_str());
	for (size_t b = 1; b < chain.size(); b++)
	{
		EXPECT_TRUE(chain[b].start_asleep) << "boot " << b + 1;
		EXPECT_GE(chain[b].asleep_s, 89.5) << "boot " << b + 1;
		EXPECT_EQ(LimiterLate(chain[b]), 0u) << "boot " << b + 1;
	}
}

TEST(PlacementDeviceChains, ASleepThatOversleepsIntoLateFramesIsRuledOff)
{
	// The same Shadow of the Colossus chain where the limiter's waits wake 18 ms late at that moment and every 5 s
	// after it (a woken EE waiting out another thread's time slice): the 51 ms frames are now the sleep's. Ruled off
	// once the windows, the rate and a spin look allow, and every boot after it starts spinning. The spin look needs a
	// stretch asleep holding a dozen late windows and as long a look within one boot, so the moment repeats and the
	// later boots run 240 s.
	DeviceChain c;
	c.cpu_spin = 34.3;
	c.cpu_sleep = 31.0;
	c.usual_ms = 35.5;
	c.boots = std::vector<double>(20, 240.0);
	c.boots[0] = 120.0;
	const auto moment = [](double t) { return t >= 57.5 && std::fmod(t - 57.5, 5.0) == 0.0; };
	c.late_ms = [moment](size_t, double t, bool asleep) { return asleep && moment(t) ? 51.0 : 0.0; };
	c.overslept_ms = [moment](size_t, double t) { return moment(t) ? 18.0 : 0.0; };
	const std::vector<BootOutcome> chain = ReplayChain(c);
	std::printf("%s", Describe("Shadow of the Colossus, RG 55G1, chain c1, the limiter oversleeping at 57.5 s", chain).c_str());
	size_t off_boot = 0;
	for (size_t b = 0; b < chain.size() && !off_boot; b++)
		off_boot = LimiterVerdict(chain[b]) == SleepVerdict::Off ? b + 1 : 0;
	ASSERT_NE(off_boot, 0u) << "ruled off within 20 boots";
	EXPECT_GE(LimiterLate(chain[off_boot - 1]), 3u) << "not before three counted frames";
	for (size_t b = off_boot; b < chain.size(); b++)
	{
		EXPECT_FALSE(chain[b].start_asleep) << "boot " << b + 1;
		EXPECT_EQ(chain[b].asleep_s, 0.0) << "boot " << b + 1;
	}
}

// ---- the free sleeps replayed from the Android round's first boots ----

namespace
{
	// A title at full speed, from the window records before its first free trial: the process's processor time a frame
	// with every wait spinning, the limiter's and the GS thread's spin a frame, and what each one's sleep did on the
	// device: the share of the processor time it saved, and how much it raised the longest frame.
	struct FreeChain
	{
		double cpu_ms = 0;
		double limiter_spin_ms = 0;
		double gs_spin_ms = 0;
		double limiter_saves = 0;
		double gs_saves = 0;
		double longest_ms = 16.7;
		double limiter_longest_rise_ms = 0;
		/// The plan the first boot starts from (a record an earlier build left); empty: the standing layout.
		std::optional<Plan> start;
	};

	struct FreeBoot
	{
		std::string lines;
		Plan end;
		double limiter_asleep_s = 0;
		SleepCounts counts;
	};

	std::vector<FreeBoot> ReplayFree(const FreeChain& c, int boots, double seconds)
	{
		std::optional<Plan> kept = c.start;
		SleepCounts counts;
		std::vector<FreeBoot> out;
		for (int b = 0; b < boots; b++)
		{
			Rig rig;
			rig.demand = LightDemand();
			for (ThreadDemand& t : rig.demand.threads)
				t.spin = {};
			rig.demand[Thread::EE].spin[static_cast<size_t>(WaitGroup::FrameLimiter)] = c.limiter_spin_ms * 1e-3;
			rig.demand[Thread::GSFront].spin[static_cast<size_t>(WaitGroup::GSForWork)] = c.gs_spin_ms * 1e-3;
			rig.fps_of = [](const Plan&) { return 59.94; };
			rig.cpu_of = [&](const Plan& p) {
				double cpu = c.cpu_ms;
				cpu *= p.WaitOf(WaitGroup::FrameLimiter) == Wait::Sleep ? 1.0 - c.limiter_saves : 1.0;
				cpu *= p.WaitOf(WaitGroup::GSForWork) == Wait::Sleep ? 1.0 - c.gs_saves : 1.0;
				return cpu;
			};
			rig.longest_of = [&](const Plan& p) {
				return c.longest_ms + (p.WaitOf(WaitGroup::FrameLimiter) == Wait::Sleep ? c.limiter_longest_rise_ms : 0.0);
			};
			const Plan start = kept.value_or(StandingLayout(rig.host, rig.limits));
			rig.in_effect = start;
			rig.ctl.Begin(start, {}, counts, {});
			FreeBoot o;
			for (double t = 0; t < seconds - 1e-9; t += 0.5)
			{
				const ControllerAction a = rig.Feed();
				o.limiter_asleep_s += rig.in_effect.WaitOf(WaitGroup::FrameLimiter) == Wait::Sleep ? 0.5 : 0.0;
				if (a.kind == Kind::Keep || (a.kind == Kind::Undo && a.store))
					kept = a.plan;
				if (!a.reason.empty())
					o.lines += fmt::format("      {:6.1f} {}\n", t, a.reason);
			}
			if (rig.counts)
				counts = *rig.counts;
			o.end = rig.in_effect;
			o.counts = counts;
			out.push_back(o);
		}
		return out;
	}

	void ExpectTheLimiterAsleep(const char* name, const std::vector<FreeBoot>& boots, double first_boot_s)
	{
		std::printf("%s\n", name);
		for (size_t b = 0; b < boots.size(); b++)
		{
			std::printf("  boot %zu: limiter asleep %.0f s; %s\n%s", b + 1, boots[b].limiter_asleep_s, DescribeSleepCounts(boots[b].counts).c_str(),
				boots[b].lines.c_str());
			EXPECT_EQ(boots[b].end.WaitOf(WaitGroup::FrameLimiter), Wait::Sleep) << name << ", boot " << b + 1;
			EXPECT_GE(boots[b].limiter_asleep_s, b == 0 ? first_boot_s : 89.5) << name << ", boot " << b + 1;
		}
	}
} // namespace

TEST(PlacementFreeChains, GodOfWarIiOnTheDuo)
{
	// Chain r3: the limiter spins 1.41 ms of 28.56 a frame (4.9%); its one look read -2.3% and was stored as not helping,
	// so every later boot spun. The other chains' looks measured -4.6 to -7.2%. The GS thread's wait for work spins 1.20
	// ms and its sleep saved 2.2%. Now the limiter sleeps on its spin, and the GS look misses without a verdict.
	FreeChain c;
	c.cpu_ms = 28.56;
	c.limiter_spin_ms = 1.41;
	c.gs_spin_ms = 1.20;
	c.limiter_saves = 0.049;
	c.gs_saves = 0.022;
	const std::vector<FreeBoot> boots = ReplayFree(c, 3, 90.0);
	ExpectTheLimiterAsleep("God of War II, Duo, chain r3", boots, 75.0);
	EXPECT_EQ(boots.back().end.WaitOf(WaitGroup::GSForWork), Wait::Spin);
	EXPECT_NE(DescribeSleepCounts(boots.back().counts).find("3 look(s) without the saving"), std::string::npos)
		<< DescribeSleepCounts(boots.back().counts);
}

TEST(PlacementFreeChains, GodOfWarIiOnTheRg477vTuned)
{
	// Chain t1: the limiter's sleep saved 8.5% and was undone for the longest frame, 16.98 -> 18.15 ms against the 1.0 ms
	// allowed. Its spin, 1.63 ms of 18.33 a frame, predicts that saving; the longest frame is not a verdict on it (its own
	// late frames are, through its oversleep). The GS thread's look read -3.0%, under the bar.
	FreeChain c;
	c.cpu_ms = 18.33;
	c.limiter_spin_ms = 1.63;
	c.gs_spin_ms = 2.30;
	c.limiter_saves = 0.085;
	c.gs_saves = 0.029;
	c.longest_ms = 16.98;
	c.limiter_longest_rise_ms = 1.17;
	ExpectTheLimiterAsleep("God of War II, RG 477V, chain t1", ReplayFree(c, 2, 90.0), 75.0);
}

TEST(PlacementFreeChains, Sly3OnTheRg477vTuned)
{
	// Chain t2: the limiter's sleep saved 8.0% and was undone for the longest frame, 17.22 -> 18.22 ms. The GS thread's
	// wait for work spins 0.38 ms of 16.33 (2.3%), under the look's bar: not offered.
	FreeChain c;
	c.cpu_ms = 16.33;
	c.limiter_spin_ms = 1.46;
	c.gs_spin_ms = 0.38;
	c.limiter_saves = 0.080;
	c.longest_ms = 17.22;
	c.limiter_longest_rise_ms = 1.00;
	const std::vector<FreeBoot> boots = ReplayFree(c, 2, 90.0);
	ExpectTheLimiterAsleep("Sly 3, RG 477V, chain t2", boots, 75.0);
	EXPECT_EQ(boots[0].lines.find("trying a free change"), std::string::npos) << boots[0].lines;
}

TEST(PlacementFreeChains, GodOfWarIiOnTheRg477vAfterTheGsSleepWasKept)
{
	// Chain r2: the GS thread's look was kept at -3.1% first, and the limiter's sleep, worth -6.7 to -9.1% in the other
	// chains, was never offered after it. Every group that still spins is offered after a keep: from a fresh record the
	// limiter first and then the GS look, and from r2's record, with the GS thread asleep, the limiter.
	FreeChain c;
	c.cpu_ms = 18.44;
	c.limiter_spin_ms = 1.66;
	c.gs_spin_ms = 2.30;
	c.limiter_saves = 0.091;
	c.gs_saves = 0.031;
	const std::vector<FreeBoot> fresh = ReplayFree(c, 2, 90.0);
	ExpectTheLimiterAsleep("God of War II, RG 477V, chain r2 from a fresh record", fresh, 75.0);
	EXPECT_EQ(fresh.back().end.WaitOf(WaitGroup::GSForWork), Wait::Sleep);

	Rig probe;
	Plan gs = StandingLayout(probe.host, probe.limits);
	gs.waits[static_cast<size_t>(WaitGroup::GSForWork)] = Wait::Sleep;
	c.start = gs;
	const std::vector<FreeBoot> r2 = ReplayFree(c, 2, 90.0);
	ExpectTheLimiterAsleep("God of War II, RG 477V, chain r2 from its record", r2, 75.0);
	EXPECT_EQ(r2.back().end.WaitOf(WaitGroup::GSForWork), Wait::Sleep);
}

// ---- full speed: the IOP thread the game database started ----

namespace
{
	// God of War II on the SD865 at full speed with headroom, its IOP thread on under Auto from its game database entry
	// (iopThread: 1). On the device the thread cost 3.8 ms of the process's CPU per frame. The EE thread can carry the
	// IOP's work in the frame. With the IOP thread on the game runs at full speed on 20 ms of CPU per frame; `fps_off`
	// and `cpu_off` are what it measures with the thread off.
	struct DatabaseIop
	{
		Rig rig;
		Plan start;

		DatabaseIop(double fps_off, double cpu_off)
		{
			rig.limits = {Choice::Free, Choice::Off, Choice::On};
			rig.iop_database_start = true;
			rig.demand = Shape(59.94, 500, 450, 0, 350, 120);
			rig.fps_of = [fps_off](const Plan& p) { return p.iop_thread ? 59.94 : fps_off; };
			rig.cpu_of = [cpu_off](const Plan& p) { return p.iop_thread ? 20.0 : cpu_off; };
			start = StandingLayout(rig.host, Fixed(true, false, true));
			rig.Begin(start);
		}
	};
} // namespace

TEST(PlacementSwitch, TheIopThreadIsOfferedOffOnlyOnRequestAndWhereTheEeThreadCarriesItsWork)
{
	// The free stage asks for it. Below full speed nothing does: RankSwitches leaves it out by default.
	const HostView mq65 = View(kMq65);
	const Plan gow2 = StandingLayout(mq65, Fixed(true, false, true));
	const auto off = [](const Plan& p) { return !p.iop_thread; };
	EXPECT_FALSE(HasSwitch(RankSwitches(mq65, Shape(40.0, 300, 300, 0, 200, 100), {}, gow2), off));
	EXPECT_TRUE(HasSwitch(RankSwitches(mq65, Shape(40.0, 300, 300, 0, 200, 100), {}, gow2, true), off));
	// 929 ms a second of EE work and 311 of the IOP's do not fit in one processor's second.
	EXPECT_FALSE(HasSwitch(RankSwitches(mq65, Shape(49.74, 929, 810, 0, 791, 311), {}, gow2, true), off));
}

TEST(PlacementDatabaseIop, AtFullSpeedTheDatabasesIopThreadIsTriedOffAndKeptForItsCpu)
{
	// The limiter spins 2 ms a frame and goes to sleep first, with no look. Then the IOP thread off, judged on CPU per
	// frame: 18 -> 14.5 ms, the game at full speed on both looks. Kept and stored on the second look, after three hitches
	// (off, back on for the baseline before the second look, off), and not tried back on.
	DatabaseIop f(59.94, 16.5);
	f.rig.demand[Thread::EE].spin[static_cast<size_t>(WaitGroup::FrameLimiter)] = At(120, 59.94);
	f.rig.cpu_of = [](const Plan& p) {
		return 20.0 - (p.WaitOf(WaitGroup::FrameLimiter) == Wait::Sleep ? 2.0 : 0.0) - (p.iop_thread ? 0.0 : 3.5);
	};
	const ControllerAction limiter = f.rig.FeedUntilAction();
	ASSERT_EQ(limiter.kind, Kind::Keep) << limiter.reason;
	EXPECT_EQ(limiter.trial, TrialKind::Free) << "the sleeps come first";

	const ControllerAction start = f.rig.FeedUntilAction();
	ASSERT_EQ(start.kind, Kind::StartTrial) << start.reason;
	EXPECT_EQ(start.trial, TrialKind::Structural);
	EXPECT_FALSE(start.plan.iop_thread);
	EXPECT_EQ(PlacementController::StructuralDistance(start.plan, f.start), 1) << start.reason;
	EXPECT_EQ(start.plan.WaitOf(WaitGroup::FrameLimiter), Wait::Sleep) << "the other waits stay as they are";
	const ControllerAction between = f.rig.FeedUntilAction();
	ASSERT_EQ(between.kind, Kind::Undo) << between.reason;
	EXPECT_TRUE(between.plan.iop_thread);
	EXPECT_FALSE(between.remembered);
	const ControllerAction second = f.rig.FeedUntilAction();
	ASSERT_EQ(second.kind, Kind::StartTrial) << second.reason;
	EXPECT_FALSE(second.plan.iop_thread);
	const ControllerAction keep = f.rig.FeedUntilAction();
	ASSERT_EQ(keep.kind, Kind::Keep) << keep.reason;
	EXPECT_TRUE(keep.store);
	EXPECT_FALSE(keep.plan.iop_thread);
	EXPECT_NEAR(keep.before, 18.0, 1e-9) << keep.reason;
	EXPECT_NEAR(keep.after, 14.5, 1e-9) << keep.reason;
	ASSERT_TRUE(keep.beaten.has_value());
	EXPECT_TRUE(keep.beaten->iop_thread);
	EXPECT_EQ(IopSwitches(f.rig.log, true), 3u);

	f.rig.FeedFor(300.0);
	EXPECT_FALSE(f.rig.in_effect.iop_thread);
	EXPECT_EQ(f.rig.Count(Kind::StartTrial, TrialKind::Structural), 2u);
}

TEST(PlacementDatabaseIop, OffThatLosesFullSpeedOrSavesTooLittleIsRememberedAndTheThreadStaysOn)
{
	// Short of full speed on both looks (97.6%), or plainly (87%) on the first, which then needs no second; at full speed
	// on 2% less CPU, under the 3% bar; or a late 80 ms frame in each window, which at full speed is the player's
	// stutter, not a hitch to pass over. The thread goes back on and is not tried off again on this layout, this session
	// or the next.
	struct Case
	{
		const char* what;
		double fps_off;
		double cpu_off;
		size_t hitches;
		bool stutter = false;
	};
	for (const Case& c : {Case{"short of full speed", 58.5, 16.5, 4}, Case{"a plain loss", 52.0, 16.5, 2},
			 Case{"too little saved", 59.94, 19.6, 4}, Case{"a late frame", 59.94, 16.5, 4, true}})
	{
		DatabaseIop f(c.fps_off, c.cpu_off);
		if (c.stutter)
		{
			f.rig.late_of = [](const Plan& p) { return !p.iop_thread; };
			f.rig.longest_of = [](const Plan& p) { return p.iop_thread ? 16.7 : 80.0; };
		}
		const ControllerAction verdict = f.rig.FeedUntilVerdict(180.0);
		ASSERT_EQ(verdict.kind, Kind::Undo) << c.what << ": " << verdict.reason;
		EXPECT_TRUE(verdict.remembered) << c.what << ": " << verdict.reason;
		EXPECT_TRUE(verdict.plan.iop_thread) << c.what;
		EXPECT_EQ(IopSwitches(f.rig.log, true), c.hitches) << c.what;
		f.rig.FeedFor(300.0);
		EXPECT_TRUE(f.rig.in_effect.iop_thread) << c.what;
		EXPECT_EQ(IopSwitches(f.rig.log, true), c.hitches) << c.what << ": tried again";

		DatabaseIop next(c.fps_off, c.cpu_off);
		next.rig.Begin(next.start, f.rig.ctl.Rejected());
		next.rig.FeedFor(300.0);
		EXPECT_EQ(next.rig.Count(Kind::StartTrial), 0u) << c.what << ": tried again at the next boot";
	}
}

TEST(PlacementDatabaseIop, AnIopThreadThePlayerOrAVerdictTurnedOnIsNeverTriedOff)
{
	// The player's On.
	{
		DatabaseIop f(59.94, 16.5);
		f.rig.limits.iop_thread = Choice::On;
		f.rig.Begin(f.start);
		f.rig.FeedFor(300.0);
		EXPECT_EQ(f.rig.Count(Kind::StartTrial), 0u) << "the player's On";
	}
	// A stored plan a verdict kept with the thread on: the record holds the plan without it as a loss (the plan a kept
	// trial of it beat, or the one the IOP rule replaced).
	{
		DatabaseIop f(59.94, 16.5);
		f.rig.Begin(f.start, {StandingLayout(f.rig.host, Fixed(false, false, true))});
		f.rig.FeedFor(300.0);
		EXPECT_EQ(f.rig.Count(Kind::StartTrial), 0u) << "a kept plan";
	}
	// On without the database's start: the IOP rule's, or a game the database does not list.
	{
		DatabaseIop f(59.94, 16.5);
		f.rig.iop_database_start = false;
		f.rig.FeedFor(300.0);
		EXPECT_EQ(f.rig.Count(Kind::StartTrial), 0u) << "not the database's";
	}
}

TEST(PlacementDatabaseIop, BelowFullSpeedOrWithoutHeadroomTheIopThreadIsNotTriedOff)
{
	{
		DatabaseIop f(59.94, 16.5);
		f.rig.fps_of = [](const Plan&) { return 55.7; }; // 93%
		f.rig.FeedFor(300.0);
		for (const ControllerAction& a : f.rig.log)
			EXPECT_FALSE(a.kind == Kind::StartTrial && !a.plan.iop_thread) << a.reason;
	}
	{
		// At full speed with a late frame every 4 s: no headroom.
		DatabaseIop f(59.94, 16.5);
		int k = 0;
		f.rig.late_of = [&k](const Plan&) { return ++k % 8 == 0; };
		f.rig.FeedFor(300.0);
		EXPECT_EQ(f.rig.Count(Kind::StartTrial), 0u);
	}
}

TEST(PlacementDatabaseIop, AfterAKeptOffTheIopRuleTurnsItBackOnForGood)
{
	DatabaseIop f(59.94, 16.5);
	ASSERT_EQ(f.rig.FeedUntilVerdict(180.0).kind, Kind::Keep);
	ASSERT_FALSE(f.rig.in_effect.iop_thread);

	// A heavier scene: 50 fps with the EE thread 90% of the frame. The rule turns the thread on and stores it, as today.
	f.rig.demand = Shape(50.0, 900, 450, 0, 350, 120);
	f.rig.fps_of = [](const Plan& p) { return p.iop_thread ? 59.94 : 50.0; };
	const ControllerAction rule = f.rig.FeedUntilAction();
	ASSERT_EQ(rule.kind, Kind::Keep) << rule.reason;
	EXPECT_TRUE(rule.plan.iop_thread);
	EXPECT_TRUE(rule.store);
	EXPECT_NE(rule.reason.find("without a trial"), std::string::npos) << rule.reason;

	// Back at full speed with headroom: it is not tried off again, this session or the next.
	f.rig.demand = Shape(59.94, 500, 450, 0, 350, 120);
	f.rig.FeedFor(300.0);
	EXPECT_TRUE(f.rig.in_effect.iop_thread);
	EXPECT_EQ(f.rig.Count(Kind::StartTrial), 2u) << "the two looks before the keep only";

	DatabaseIop next(59.94, 16.5);
	next.rig.Begin(next.start, f.rig.ctl.Rejected());
	next.rig.FeedFor(300.0);
	EXPECT_EQ(next.rig.Count(Kind::StartTrial), 0u);
}

TEST(PlacementDatabaseIop, AnIopOffSwitchThatNeverDecidesIsLeftOnAfterTwoSessions)
{
	// Every pair wins its first look and loses its second (97.6% speed): inconclusive, tried again after the backoff, two
	// pairs a session. Its looks are judged on CPU and pool no gain, so after two such sessions the switch is left on and
	// not tried again on that layout: at most 16 hitches per game and layout, not the 32 that four sessions would cost.
	DatabaseIop f(59.94, 16.5);
	f.rig.fps_of = [&f](const Plan& p) { return (p.iop_thread || f.rig.Count(Kind::StartTrial) % 2 == 1) ? 59.94 : 58.5; };
	std::vector<size_t> trials;
	for (int session = 0; session < 4; session++)
	{
		if (session > 0)
			f.rig.Begin(f.start, f.rig.ctl.Rejected());
		const size_t before = f.rig.Count(Kind::StartTrial);
		f.rig.FeedFor(300.0);
		trials.push_back(f.rig.Count(Kind::StartTrial) - before);
	}
	EXPECT_EQ(trials[0], 4u);
	EXPECT_EQ(trials[1], 4u);
	EXPECT_EQ(trials[2], 0u) << "left on after two sessions without a verdict";
	EXPECT_EQ(trials[3], 0u);
	EXPECT_LE(IopSwitches(f.rig.log, true), 16u);
	EXPECT_TRUE(f.rig.in_effect.iop_thread);
}

namespace
{
	// God of War II's heavy stretch on the RG 55G1 with the IOP thread off, as the window records give it: 99.4% speed,
	// the EE thread's work 13.9 ms a frame with the IOP's in it (0.83 of the frame), 2.5 ms waiting on the GS and VU1
	// threads and 0.6 ms for a processor, so its serial path, 17.0 ms, is over the 16.68 ms frame.
	void HeavyOff(Rig& rig)
	{
		rig.demand = Shape(59.6, 710, 450, 0, 350, 120);
		rig.demand.ee_wait_share_gs = 0.12;
		rig.demand.ee_wait_share_vu1 = 0.03;
		rig.demand[Thread::EE].ready = 0.0006;
		rig.fps_of = [](const Plan& p) { return p.iop_thread ? 59.94 : 59.6; };
		rig.late_of = [](const Plan& p) { return !p.iop_thread; };
	}

	// God of War II on the software renderer with the IOP thread off, as pgo19's training read it at 13.3 s: 21.6% speed,
	// the EE thread's work 9.84 ms a frame with the IOP's 2.8 ms in it, 62.51 ms waiting on the GS thread and 0.6 ms for a
	// processor, so its serial path is 72.95 ms. The GS thread is what is slow.
	void SoftwareOff(Rig& rig)
	{
		const double fps = 59.94 * 0.216;
		rig.demand = Shape(fps, 7.04 * fps, 950, 0, 350, 2.8 * fps);
		rig.demand.ee_wait_share_gs = 0.06251 * fps;
		rig.demand[Thread::EE].ready = 0.0006;
		rig.fps_of = [fps](const Plan&) { return fps; };
		rig.late_of = [](const Plan&) { return true; };
	}
} // namespace

TEST(PlacementDatabaseIop, AKeptOffIsTurnedBackOnForGoodTheFirstTimeTheEesSerialPathIsOverTheFrame)
{
	DatabaseIop f(59.94, 16.5);
	ASSERT_EQ(f.rig.FeedUntilVerdict(180.0).kind, Kind::Keep);
	ASSERT_FALSE(f.rig.in_effect.iop_thread);
	const Plan off = f.rig.in_effect;
	// The light stretch the looks saw: the EE's work with the IOP's, 0.62 of the frame, and 0.2 waiting. Nothing changes.
	f.rig.FeedFor(60.0);
	ASSERT_FALSE(f.rig.in_effect.iop_thread);

	HeavyOff(f.rig);
	const ControllerAction on = f.rig.FeedUntilAction(0.5);
	ASSERT_EQ(on.kind, Kind::Keep) << "the first window over the frame: " << on.reason;
	EXPECT_TRUE(on.plan.iop_thread);
	EXPECT_TRUE(on.store);
	EXPECT_EQ(PlacementController::StructuralDistance(on.plan, off), 1);
	EXPECT_EQ(on.plan.waits, off.waits);
	ASSERT_TRUE(on.beaten.has_value());
	EXPECT_FALSE(on.beaten->iop_thread) << "the off plan is the loss";
	EXPECT_EQ(on.dropped.size(), 1u) << "the keep's loss of the plan with the thread on goes";
	EXPECT_NE(on.reason.find("serial path is 17.04"), std::string::npos) << on.reason;
	EXPECT_NE(on.reason.find("over it by no more than the IOP's 2.00 ms of work"), std::string::npos)
		<< "0.36 ms over, and the looks measured 2.00 ms of IOP work: " << on.reason;
	EXPECT_EQ(IopSwitches(f.rig.log, true), 4u) << "the keep's three, and one back on";

	// Light again, at full speed with headroom: the thread is not tried off again, this session or the next.
	f.rig.demand = Shape(59.94, 500, 450, 0, 350, 120);
	f.rig.fps_of = [](const Plan&) { return 59.94; };
	f.rig.late_of = [](const Plan&) { return false; };
	f.rig.FeedFor(300.0);
	EXPECT_TRUE(f.rig.in_effect.iop_thread);
	EXPECT_EQ(IopSwitches(f.rig.log, true), 4u);

	DatabaseIop next(59.94, 16.5);
	next.rig.Begin(next.start, f.rig.ctl.Rejected());
	next.rig.FeedFor(300.0);
	EXPECT_EQ(next.rig.Count(Kind::StartTrial), 0u);
}

TEST(PlacementDatabaseIop, AKeptOffStaysOffWhileTheEesSerialPathFitsTheFrame)
{
	// Late windows that are not the EE's: at 99.2% speed it works 13.9 ms a frame with the IOP's, waits 1.7 ms on the GS
	// thread and 0.5 ms for a processor, 16.1 ms of the 16.68 ms frame. The thread stays off.
	DatabaseIop f(59.94, 16.5);
	ASSERT_EQ(f.rig.FeedUntilVerdict(180.0).kind, Kind::Keep);
	f.rig.demand = Shape(59.5, 710, 450, 0, 350, 120);
	f.rig.demand.ee_wait_share_gs = 0.10;
	f.rig.demand[Thread::EE].ready = 0.0005;
	int k = 0;
	f.rig.fps_of = [](const Plan&) { return 59.5; };
	f.rig.late_of = [&k](const Plan&) { return ++k % 4 == 0; };
	f.rig.FeedFor(300.0);
	EXPECT_FALSE(f.rig.in_effect.iop_thread);
	EXPECT_EQ(IopSwitches(f.rig.log, true), 3u) << "the keep's three only";
}

TEST(PlacementDatabaseIop, AKeptOffStaysOffWhereTheEeIsOverTheFrameByMoreThanTheIopsWork)
{
	// The looks measured 2.8 ms of IOP work with the thread on. The software renderer's session is 56 ms over the frame:
	// the thread on could take 2.8 ms of that off at most. No switch and nothing stored; the guard still acts in a window
	// the IOP's work does put over the frame.
	DatabaseIop f(59.94, 16.5);
	f.rig.demand[Thread::IOP].work = 0.0028;
	ASSERT_EQ(f.rig.FeedUntilVerdict(180.0).kind, Kind::Keep);
	ASSERT_FALSE(f.rig.in_effect.iop_thread);
	const size_t kept = f.rig.log.size();

	SoftwareOff(f.rig);
	f.rig.FeedFor(60.0);
	EXPECT_FALSE(f.rig.in_effect.iop_thread);
	EXPECT_EQ(IopSwitches(f.rig.log, true), 3u) << "the keep's three only";
	for (size_t i = kept; i < f.rig.log.size(); i++)
		EXPECT_FALSE(f.rig.log[i].store) << f.rig.log[i].reason;
	EXPECT_TRUE(std::none_of(f.rig.ctl.Rejected().begin(), f.rig.ctl.Rejected().end(), [](const Plan& p) { return !p.iop_thread; }))
		<< "the off plan is not remembered as a loss";

	HeavyOff(f.rig);
	f.rig.FeedFor(5.0);
	EXPECT_TRUE(f.rig.in_effect.iop_thread) << "0.36 ms over the frame";
}

TEST(PlacementDatabaseIop, TheIopsWorkIsStoredWithTheKeptOffAndALaterBootsGuardUsesIt)
{
	// The looks measured 2.8 ms of IOP work with the thread on: the keep carries it and the record holds it with the plan.
	DatabaseIop f(59.94, 16.5);
	f.rig.demand[Thread::IOP].work = 0.0028;
	const ControllerAction keep = f.rig.FeedUntilVerdict(180.0);
	ASSERT_EQ(keep.kind, Kind::Keep) << keep.reason;
	ASSERT_TRUE(keep.iop_work.has_value());
	EXPECT_NEAR(*keep.iop_work, 0.0028, 1e-12);
	ASSERT_TRUE(keep.beaten.has_value());

	const std::vector<ProcessorClass> classes = DeriveClasses(f.rig.host);
	const std::string sig = LayoutSignature(f.rig.host);
	MemorySettingsInterface si;
	WriteKeptPlan(si, sig, classes, keep.plan, keep.iop_work);
	AddRejectedPlan(si, sig, classes, *keep.beaten);
	const StoredRecord record = ReadStoredRecord(si, sig, classes);
	ASSERT_TRUE(record.kept.has_value());
	EXPECT_FALSE(record.kept->iop_thread);
	ASSERT_TRUE(record.iop_work.has_value());
	EXPECT_NEAR(*record.iop_work, 0.0028, 1e-9);

	// A later boot from the record. The software renderer's session stays off. A heavy window 2.4 ms over the frame is
	// within the stored 2.8 ms, though not within the 2.0 ms of IOP work this window's demand reads: on.
	const auto heavier = [](Rig& rig) {
		HeavyOff(rig);
		rig.demand.ee_wait_share_gs = 0.24;
	};
	{
		DatabaseIop next(59.94, 16.5);
		next.rig.iop_work = record.iop_work;
		next.rig.Begin(*record.kept, record.rejected);
		SoftwareOff(next.rig);
		next.rig.FeedFor(60.0);
		EXPECT_FALSE(next.rig.in_effect.iop_thread);
		EXPECT_EQ(next.rig.Count(Kind::Keep), 0u);
		heavier(next.rig);
		const ControllerAction on = next.rig.FeedUntilAction(5.0);
		ASSERT_EQ(on.kind, Kind::Keep) << on.reason;
		EXPECT_TRUE(on.plan.iop_thread);
		EXPECT_TRUE(on.store);
		EXPECT_NE(on.reason.find("serial path is 19.06"), std::string::npos) << on.reason;
		EXPECT_NE(on.reason.find("the IOP's 2.80 ms of work"), std::string::npos) << on.reason;
	}
	// A record an earlier build stored, with no figure: the guard does not act, in that window or in God of War II's
	// heavy stretch.
	{
		DatabaseIop old(59.94, 16.5);
		old.rig.Begin(*record.kept, record.rejected);
		heavier(old.rig);
		old.rig.FeedFor(30.0);
		HeavyOff(old.rig);
		old.rig.FeedFor(30.0);
		EXPECT_FALSE(old.rig.in_effect.iop_thread);
		EXPECT_EQ(old.rig.Count(Kind::Keep), 0u);
	}
}

TEST(PlacementDatabaseIop, OnlyTheFullSpeedTrialsKeepIsTurnedBackOnThisWay)
{
	// The thread off by Auto's own choice (no database start) or by the player's Off, the EE's serial path over the frame
	// as in God of War II's heavy stretch: no switch. (The IOP rule proper still turns Auto's thread on where the EE is
	// saturated below full speed.)
	for (const Choice choice : {Choice::Free, Choice::Off})
	{
		DatabaseIop f(59.94, 16.5);
		f.rig.iop_database_start = false;
		f.rig.limits.iop_thread = choice;
		f.rig.Begin(StandingLayout(f.rig.host, Fixed(false, false, true)));
		ASSERT_FALSE(f.rig.in_effect.iop_thread);
		HeavyOff(f.rig);
		f.rig.FeedFor(60.0);
		EXPECT_FALSE(f.rig.in_effect.iop_thread) << (choice == Choice::Free ? "Auto's choice" : "the player's Off");
		EXPECT_EQ(f.rig.Count(Kind::Keep), 0u);
	}
}
