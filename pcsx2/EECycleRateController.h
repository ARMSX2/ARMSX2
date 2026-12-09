// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The decision half of the dynamic EE cycle-rate governor.
//
// This class is pure: no clock, no VM, no globals, no EmuConfig, no logging. It is
// fed one completed window sample plus the eligibility answer for that window, and
// returns at most one selector step. Time arrives only as the target-time length of
// the windows it is given, so the hysteresis rules can be tested from a fixed array
// of samples.
//
// Bounds: the configured selector is the baseline and the upper bound. The
// governor only underclocks, by at most EECycleRatePolicy::max_steps_down steps, and
// never past the -3 end of the selector range.

#pragma once

#include "common/Pcsx2Defs.h"

// One completed sampling window, as measured on the CPU thread at the frame
// boundary. All the ratios are dimensionless; "target" is the frame deadline the
// limiter is pacing to, so a ratio of 1.0 means the work exactly filled its budget.
struct EECycleRateWindowSample
{
	// False means the sampler could not measure this window - the limiter was not
	// a nominal sleep-based one, execution was interrupted, a counter wrapped. An
	// invalid window clears both dwell counters and cannot cause a transition.
	bool valid = false;

	// Frames the window covers. Zero is treated as invalid: there is nothing to
	// take a percentile of.
	u32 frames = 0;

	// Window length measured in target (deadline) time, not wall time. This is the
	// only clock the controller has: warm-up, cooldown and the downshift inhibit are
	// all measured by summing this across valid windows.
	double target_seconds = 0.0;

	// p90 across the window's frames of (active wall time / target frame time).
	// Active wall time runs from the limiter's post-sleep return to the next frame
	// boundary, so it excludes the limiter sleep itself.
	float p90_active_ratio = 0;

	// Fraction of the window's frames whose active wall time exceeded target.
	float late_ratio = 0;

	// The game's speed over the window: its target time over the wall time it took (1.0 is real time). 0 when not
	// known, which counts as slow: a downshift then rests on the four gates alone.
	float speed_ratio = 0;

	// (Sum of active wall time - time blocked on the GS or VU1 threads) / sum of
	// target time. This is the "the EE thread is the cost" signal: a GS-bound frame
	// burns wall time without the EE having anything to give back.
	float own_time_ratio = 0;

	// CPU thread's own CPU time over the window / sum of target time. Cross-check
	// against preemption and host thermal throttling, which look like deadline
	// pressure but are not fixed by underclocking the guest.
	float cpu_time_ratio = 0;

	// Time blocked on the GS or VU1 threads / active wall time. Its own ceiling, so
	// a VU1 or GS bottleneck is not answered by slowing the EE down.
	float blocked_ratio = 0;

	// blocked_ratio split by what the EE thread waited on. gs + vu1 equals blocked_ratio:
	// a wait the frame cannot hold is clamped to the frame, the GS share first. The
	// controller does not read these; a trace and other consumers of the window do.
	float gs_wait_ratio = 0;
	float vu1_wait_ratio = 0;
};

// The answer to "may the governor act at all right now", resolved by the caller
// after every settings, game-database and lifecycle mutation is complete.
struct EECycleRateEligibility
{
	bool enabled = false;

	// No suspending condition: nominal sleep-based limiter, EECycleSkip == 0, not
	// hardcore mode, not a GS dump replay, not frame-advancing.
	bool eligible = false;

	// The configured selector. The floor is max(-3, baseline - max_steps_down) and
	// the ceiling is the baseline itself.
	s8 baseline = 0;

	// The governor is the last resort. Another tuner has something left to try or is measuring (the thread
	// placement controller has an untried switch, a trial, a second look or a settle; auto-tune has a lever left
	// or is measuring one other than the governor): the governor counts nothing and takes no step, and a rate it
	// had lowered goes back to the baseline, unless a trial is in flight (`trial_in_flight`), which the change would
	// land inside.
	bool others_first = false;
	bool trial_in_flight = false;
};

enum class EECycleRateDecision : u8
{
	None,
	StepDown,
	StepUp,
	// Go to the baseline now, in one act. Not one step: a two-step-down controller
	// that loses eligibility restores the baseline directly.
	RestoreBaseline,
};

// Tuning constants, in one place so a trace and a test can name the same numbers.
struct EECycleRatePolicy
{
	// Target-time one window covers. The controller never reads this (it only sees the
	// per-window target_seconds); it is here so the sampler, traces and tests share it.
	// 500 ms is 30 frames at 60 Hz and 25 at 50 Hz.
	double window_seconds = 0.5;

	// Target-time to sit out after a lifecycle reset, covering boot, state load and
	// JIT warm-up.
	double warmup_seconds = 2.0;

	// Target-time to sit out after any transition, covering the EE and microVU0
	// cache rebuild the transition costs.
	double cooldown_seconds = 2.0;

	// A downshift needs all five of these, together, in downshift_dwell windows in a row: 5 s of game time, so a
	// stream or load hitch of 1 to 3 s, or the dip a single missed deadline makes, is not a reason. Any other window
	// starts the count again. The speed is the placement controller's line for slow.
	float overload_p90 = 0.95f;
	float overload_late = 0.20f;
	float min_own_time = 0.70f;
	float max_blocked = 0.25f;
	float slow_speed = 0.95f;
	u32 downshift_dwell = 10;

	// An upshift needs no late frame and a p90 that leaves a margin once the EE does the step's extra work: p90
	// times the step's work ratio (UpshiftWorkRatio: 1.25 from -1 to 0) at most upshift_p90, in upshift_dwell
	// windows in a row (30 s of game time; any other window starts the count again). A step up taken back by a step
	// down within twice its stretch doubles the stretch the next upshift needs (30, 60, 120, 240 s); past backoff_cap
	// times there is no step up until the next lifecycle reset, and the game stays at the lower rate.
	float upshift_p90 = 0.85f;
	u32 upshift_dwell = 60;
	u32 backoff_cap = 8;

	// After a downshift's cooldown, the next effectiveness_windows valid windows must
	// show a mean p90 at or below the pre-downshift p90 scaled by
	// (1 - effectiveness_margin), or the step is given back. Giving it back also
	// inhibits downshifts for ineffective_hold_seconds, doubled for each step given back (30, 60, 120, 240 s; past
	// backoff_cap times, no step down until the next lifecycle reset), which stops a walk to the floor, and a game
	// alternating, when the bottleneck is somewhere the EE selector cannot reach.
	float effectiveness_margin = 0.05f;
	u32 effectiveness_windows = 2;
	double ineffective_hold_seconds = 30.0;

	u32 max_steps_down = 2;
};

class EECycleRateController
{
public:
	enum class State : u8
	{
		// Not running: dynamic mode off, or suspended, or never started.
		Disabled,
		// Sitting out warmup_seconds of target time after a lifecycle reset.
		Warmup,
		// Classifying windows and counting dwell.
		Observe,
		// Sitting out cooldown_seconds of target time after a transition.
		Cooldown,
	};

	// How much more EE work a frame holds one step up from `selector`: the cycles charged per block at the two rates
	// (Interpreter.cpp, recompiler: 4/32 at 0, 5/32 at -1, 7/32 at -2, 9/32 at -3). 1 at or above 0.
	static float UpshiftWorkRatio(s8 selector);

	// Diagnostics only. A copy, so a caller can publish it without holding a
	// reference into controller state.
	struct Snapshot
	{
		State state;
		s8 baseline;
		s8 effective;
		u32 overload_dwell;
		u32 headroom_dwell;
		// Target-time accumulated in the current timed state (warm-up or cooldown).
		// Zero in Observe and Disabled.
		double clock_seconds;
		// Target-time still owed on the downshift inhibit. Not a state: it drains
		// through Observe and Cooldown alike, so an upshift taken while it is
		// running cannot shorten it.
		double downshift_inhibit_seconds;
		float last_p90;
		u32 transitions;
		u32 ineffective_count;
	};

	explicit EECycleRateController(const EECycleRatePolicy& policy = {});

	// Lifecycle reset: VM init, reset, shutdown, save-state load, settings apply,
	// limiter-mode change. Clears every counter, believes the baseline is applied,
	// and starts warm-up. The caller is expected to restore the baseline itself at
	// the same seam; the controller does not emit a decision from here.
	void Reset(s8 baseline);

	// A pause or a resume: the window in progress spans time the guest did not run, and the caller restores the
	// baseline. Like Reset, except that the backoff stays (the next upshift's stretch, the downshift inhibit and how
	// it grows): it was learned about the game, which a pause does not change. A state load, a reset or another game
	// is a Reset.
	void Restart(s8 baseline);

	EECycleRateDecision Update(const EECycleRateWindowSample& sample, const EECycleRateEligibility& eligibility);

	// The integration reports what it actually applied. The controller updates its
	// belief optimistically when it returns a decision, so this is the correction
	// channel for a request that was dropped, clamped or coalesced.
	void OnApplied(s8 new_effective);

	// What the controller believes is applied.
	s8 GetEffective() const { return m_effective; }

	s8 GetBaseline() const { return m_baseline; }

	// Lowest selector this baseline allows: max(-3, baseline - max_steps_down).
	s8 GetFloor() const;

	State GetState() const { return m_state; }

	const EECycleRatePolicy& GetPolicy() const { return m_policy; }

	Snapshot GetSnapshot() const;

	// Whether a window is measurable at all. Exposed so a trace writer can label a
	// rejected window without duplicating the rules.
	static bool IsSampleUsable(const EECycleRateWindowSample& sample);

private:
	void ClearDwell();
	void ClearEffectiveness();
	void EnterWarmup();
	void EnterObserve();
	EECycleRateDecision GoToBaseline(State next_state);
	EECycleRateDecision UndoIneffectiveStep();

	EECycleRatePolicy m_policy;

	State m_state = State::Disabled;
	s8 m_baseline = 0;
	s8 m_effective = 0;

	u32 m_overload_dwell = 0;
	u32 m_headroom_dwell = 0;

	double m_clock_seconds = 0.0;

	// Armed by a downshift, evaluated once the cooldown expires.
	bool m_effectiveness_armed = false;
	float m_pre_downshift_p90 = 0;
	u32 m_effectiveness_seen = 0;
	double m_effectiveness_p90_sum = 0.0;

	// Target-time still owed before another downshift may be considered. Set by an
	// ineffective verdict, drained by every usable window in any state.
	double m_downshift_inhibit_seconds = 0.0;

	// Backoff: the next upshift's dwell is upshift_dwell times m_upshift_factor, and the next ineffective step's
	// inhibit ineffective_hold_seconds times m_inhibit_factor. m_up_since counts target time since the last step up
	// (negative: none yet).
	u32 m_upshift_factor = 1;
	u32 m_inhibit_factor = 1;
	double m_up_since = -1.0;

	float m_last_p90 = 0;
	u32 m_transitions = 0;
	u32 m_ineffective_count = 0;
};
