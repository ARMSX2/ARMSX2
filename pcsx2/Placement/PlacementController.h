// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Tries the planner's ranked plans on the running game and keeps what the device shows is better. Pure: no clock,
// no I/O, no globals; time exists only as the seconds each window carries. The caller (PlacementRuntime) feeds one
// window every half second with the context of the moment and carries out at most one action per call. Tests
// replay recorded and scripted windows through it.
//
// States:
//   settling   after boot, a state load, a scene break, someone else's settings change, or any plan change: the
//              windows of the hitch are not measured.
//   watching   the last baseline_windows usable windows are the baseline any trial is judged against.
//   trial      a plan is applied; after its settle, measure_windows windows are measured and it is kept or undone.
//   held       an AutoTune measurement or the debug socket owns the measurements: no trial starts, and one in flight
//              is cancelled. A settle in progress runs on through a hold. The EE governor holds nobody.
//
// Who goes first below full speed (HasTurn): the switches, while placement has a look to run now. After each pair of looks
// that ends in a verdict, auto-tune (when it runs) has the turn until it has diagnosed the game once and measured the
// lever it chose, if any, for at most yield_seconds: one lever trial between two of placement's. While one is untried
// for this game and layout and no backoff or noisy baseline holds it back, auto-tune starts no lever trial, for at most
// TurnSeconds of play; a pair of looks once started keeps the turn to its verdict, past that allowance. During a backoff
// or a wait for a quieter baseline auto-tune may run a lever trial, and placement's next look waits for its verdict
// (held). The EE governor is the last resort: auto-tune's lever for it and the governor itself wait until the controller
// is done trying (DoneTrying) and auto-tune has nothing left.
//
// A cancelled trial (held, a scene break, someone else's settings change, the limiter's target, renderer stalls, the
// game's own work moving), a void look and two looks that disagree are not remembered as a loss; no trial starts for
// a backoff that doubles with each of them, and a plan that reaches max_cancels of them is not tried again that
// session.
//
// A switch that comes to no verdict in a session (a void or cancelled look, two looks that disagree, gains too small to
// keep on) is remembered with the session (UndecidedSwitch): how many sessions, and the number and sum of the gains of
// its looks that counted. Void and cancelled looks count the session and carry no gain. At its door in a session after
// the second such session, with pooled_min_looks counted looks or more, it is decided from those looks without a trial:
// kept, in one switch, where their mean clears structural_bar, otherwise remembered as not helping. A verdict removes its
// line. With fewer looks it is tried again, each session still bounded by max_cancels and the backoff, so sessions whose
// looks were all void or cancelled bring it to no verdict. After twice pooled_min_looks sessions still without them there
// is no verdict: the switch is left as it stands, its line stays, and it is not tried on that layout again.
//
// The IOP thread for a saturated EE is a rule, not a trial (IopRule): the IOP thread always takes work off the EE
// thread. Below full speed, at the door a structural trial would take, with the EE thread at saturated_share or more
// and the IOP thread off, it is turned on in one switch and stored as the game's plan for this layout at once (a Keep
// with no looks), before any other switch. A loss of it the record holds is dropped, and the plan it replaces is
// remembered as a loss, as the plan a kept trial beat is: a thread the rule turned on is never tried off (free, below).
// Where the EE is not the saturated thread the IOP thread is a trial like the others, in its place in the order.
// The rule also turns back on, the same way, the IOP thread the free stage's trial kept off (GuardIopOff): the first time
// a settled window, at any speed, has the EE's serial path over the frame budget by no more than the IOP's work. The
// serial path is the EE's work with the IOP's, its waits on the GS, VU1 and IOP threads (Demand::ee_wait_share_*) and
// its time ready without a processor. The EE's share alone cannot see this: God of War II on the RG 55G1 with the
// thread off is late in 63 of 374 windows with the EE at 0.82 of the frame, under saturated_share. Its serial path, as
// the controller reads it, was over the frame in 12 of them, by at most 1.4 ms against the IOP's 2.6 to 3.5 ms, and in
// none of its 311 windows on time; Shadow of the Colossus and Burnout 3 there stay under 11 ms of it. Turning the thread
// on takes the IOP's work off that path and nothing else, so a window still over the frame without it is slow for
// another reason and is left to the other rules: the same game on the software renderer read a serial path of 73 ms,
// 63 ms of it waiting on the GS thread, with 2.8 ms of IOP work. The IOP's work is what the trial's looks measured with
// the thread on, the larger of the two, kept with the keep and stored with the plan (StoredRecord::iop_work); a kept
// IOP-off without that figure (stored by an earlier build) is never turned back on this way.
//
// Two kinds of trial, by what the change costs. Neither moves a thread to another class of processor: the masks are
// the standing layout's for the structure (Placement.h).
//   structural  one of the IOP thread, the GS split and the VU1 thread switched (a hitch: recompiler caches or the
//               renderer). The trial plan is the plan in effect with that one thread added or removed (RankSwitches):
//               every other thread keeps its mask and its waits. Never two at once, and never at full speed but for the
//               free stage's look at the IOP thread off (below). Only after a state load or scene break, or once the
//               game has been under below_speed_pct for below_windows windows in a row, whatever the threads' shares. A
//               saturated thread (saturated_share, by its time on a processor) under full_speed_pct for most of the last
//               slow_span_seconds opens the door too; from a baseline above below_speed_pct, where there may not be the
//               bar to gain, the trial is kept when it reaches full speed and the baseline did not, on two looks. Each
//               switch not yet tried or remembered is tried once: first the one that relieves the thread with the larger
//               share (the IOP thread for the EE, the split for the GS), then the one for the other, then the ranked
//               order. Here the IOP and VU1 threads are never tried off (RankSwitches), and the split is not tried off
//               while the GS is saturated. Under Auto the split is not
//               tried where its frame threads outnumber the fast processors (Placement.h, PlanAllowedBy): on the RG
//               55G1's two A78s it ran Sly 3 at 71 to 78% speed against 97 to 98%. Where the GS is the fuller thread
//               there, the switch for the EE (the IOP thread) comes first. Every switch gets two looks (the plan
//               before, a new baseline, the same trial), unless the first is a plain loss. A second look whose baseline is at
//               full speed is not run: the pair ends there with no verdict and counts as a cancel. A look wins when the median
//               frame rate beats its baseline by more than the larger of structural_bar and twice that baseline's own
//               window-to-window spread, and shows no gain at no_gain_share of that bar or less. A win on either look keeps
//               the switch when neither look lost by more than its bar (a gain of at least minus the bar): two wins, or a
//               win and a tie. Two looks with no gain remember it as not helping. A look whose median frame rate over
//               plain_loss_windows windows or more is under its baseline's by plain_loss_factor times its bar is a plain
//               loss: it ends there, before its measure_windows, and on the first look it alone remembers the switch as
//               not helping, with no second look. Anything else (a win beside a look that lost by more than its bar, gains
//               under the bar) is inconclusive: undone, not remembered, and tried again after the cancel backoff below.
//               Each look is bracketed: its baseline, the trial, and the baseline after the undo (which is the next
//               look's or the next trial's baseline, so it costs no extra time). When the two baselines are within the
//               look's bar of each other the look counts as measured against the one before. When they differ by more, the
//               scene moved under the trial, and the look counts only if the trial beat the baseline after as well (by
//               the bar; from a baseline at below_speed_pct or more, by reaching full speed where that baseline did
//               not, since a trial at full speed cannot show the bar), or was under it as well by more than the bar. It
//               then counts with the smaller of its two gains, and is a plain loss only against both; a first look
//               that won this way keeps the switch only beside a second win, not a tie, and its second look is judged
//               as the trial was against the baseline after. Otherwise (the
//               trial between the two baselines, or within the bar of either) the look is void, neither a loss nor a
//               win, and counts as a cancel. On Spider-Man 3 on the SD865 the split's first look reached full speed
//               from 93% while the night scene lightened around it: void on the baselines alone in 4 of 7 first boots,
//               it beat the baseline after as well (96 to 97%) in 3 of them. A loss is remembered only once the
//               baseline after the look that decided it is in. A keep
//               has no baseline after it; the game's own work per frame (GuestLoad) guards it instead: a trial window
//               whose guest load is off its baseline's by more than guest_margin (or twice the baseline's spread of
//               it) does not count, and a trial with measure_windows such windows is cancelled.
//   free        at full speed with headroom (no late frame for headroom_windows) while the limiter holds the game at
//               real time: one more wait group asleep at a time, for less processor time, the same group the first
//               choice for free_streak windows in a row. Every group of the plan in effect that still spins is offered,
//               after a keep too, and none whose sleep is ruled off. What a group's sleep saves is what it spins, less
//               what its wake-ups cost:
//               - The frame limiter's wait adds no wake-up by sleeping: spinning, it already sleeps to within 1 to 2 ms
//                 of the deadline. Its spin is its saving, and it goes to sleep on that alone, with no look, once it
//                 is sleep_bar of the process CPU time per frame. It is offered first.
//               - A wait for work turns each spin that caught its work into a kernel wake-up, paid mostly by the
//                 thread that posts: its spin promises up to four times what its sleep saves. Offered largest spin
//                 first, from cpu_bar of the CPU time, it gets a look, kept when process CPU time per frame (the
//                 stretch's total over its frames) falls by cpu_bar and the longest frame per window rises by no more
//                 than twice the baseline's spread of it, or longest_frame_slack_ms if that is more. A look that misses
//                 is not tried again that session and counts for its set of sleeping waits (SleepCounts); look_misses
//                 of them rule it off as not helping.
//               A late frame does not undo a sleeping trial: it is counted, as below.
//               Once no sleep is left to offer, the IOP thread is offered off where the game database started it under
//               Auto (iopThread: 1, ControllerContext::iop_database_start) and no loss without it is remembered: no
//               verdict on this layout put or kept it on (a kept trial of it, the IOP rule, a look at it off that
//               lost). The entry is there so that low-end devices start those games with it; on a fast one it is pure
//               cost: on the SD865 God of War II and Shadow of the Colossus run at full speed with headroom and the
//               thread cost 3.8 and 5.2 ms of CPU per frame. After the sleeps, because a spinning wait (the limiter's,
//               the EE's on the GS) absorbs the time the IOP's work takes on the EE thread, so only with them asleep
//               does a look measure what turning it off saves. It is a structural switch, a hitch each way, judged on
//               processor time (JudgeOnCpu): a look wins when the process's CPU per frame falls by cpu_bar and every
//               window it measured was at full speed with no late frame, as the door's were; anything else loses. Two
//               looks, each at the door, unless the first is a plain loss; a window short of the door while the second
//               waits for it ends the pair with no verdict. Two wins keep it off and store it so; two losses or a plain
//               loss remember it as not helping, and the thread stays on; one of each is inconclusive, a cancel. A keep
//               costs three hitches (off, back on for the second look's baseline, off), a loss four or, plain, two: the
//               least that gives a verdict two looks with the thread on between them, as the structural switches have,
//               except a loss the first look shows plainly. A look has no baseline after it: at full speed the frame
//               rate cannot show the scene moving, and the game's own work per frame (GuestLoad) guards each window.
//               Its looks pool no gain (UndecidedSwitch), and it is not given the extra sessions a switch short of
//               counted looks gets: after two sessions without a verdict it is left on and not tried again on that
//               layout, at most 16 hitches per game and layout. A keep changes the thread set and starts the sleeps'
//               baselines over, as any plan change does. The looks can fall in a light stretch: a keep is undone by the
//               IOP rule (above) in the first window of a heavy one that the IOP's work puts over the frame, and the
//               thread is then never tried off again there.
//
// Sleeping waits are judged by their own wake-ups, counted per game and layout across boots (SleepCounts): for each set
// of sleeping waits, its paced, settled windows, and how many of them had a late frame its waits could have made by
// oversleeping past what they oversleep in this session's windows without one (ControllerWindow::overslept,
// oversleep_floor_ms). Until a verdict a sleep is undecided, and a kept undecided sleep is on: a boot starts with it,
// and a counted late frame only counts. When verdict_min_windows windows asleep and its last kOffLateFrames counted
// late frames within (kOffLateFrames - 1) x off_every_windows windows of each other call for it, its waits spin for a
// spin look first (spin_look_windows): off for good only when windows with a late frame were clearly fewer spinning
// than asleep just before; otherwise the sleep stays and its recent counted late frames are cleared. look_misses looks
// that missed their saving rule a sleep off too. No plan with all of a ruled-off sleep's groups asleep is then tried or
// kept. The verdict holds until the record is reset.
//
// Speed is read against real time (ReadWindowSpeed). With no limit, a turbo or fast-forward target or a nominal speed
// over 100%, a game at or above real time is at full speed: no structural trial, and no free trial either,
// since its frame rate floats. Below real time it is below full speed as usual. A change between a paced and an
// unpaced limiter cancels a trial in flight (not remembered) and starts the baseline again.
//
// A window in which the renderer stalled on pipeline compiles (and the one after it) counts for nothing: on a first
// boot the compiles can outlast the boot's settle. A baseline whose spread would put a structural trial's bar over
// bar_cap_factor times the nominal one is doubled once, with the trial's measurement; still that noisy, the trial is
// skipped without remembering anything.
//
// A plan that did worse is remembered as a loss and not tried again. A structural loss is remembered by its
// structure: the same switch is not tried again with other masks. A kept structural switch remembers the plan it beat
// as a loss too, so the switch is not tried in reverse.
//
// The prime processor (Placement.h, PrimeApplies) is not tried. Its standing owner is FitPrime's: the GS back thread
// with the split, else the EE. Work is with spin removed, in seconds on the prime. Three rules decide who has it:
//   - The standing owner wins close calls. Another thread is wanted only while its work leads the standing owner's by
//     prime_margin of the frame. In Spider-Man 3 on the Duo the EE is busier than the back thread by 1.7% of the frame
//     (by far more in the window after the game's ELF starts, while it loads), and the back thread on the prime runs
//     4.9% faster.
//   - Nothing moves at full speed. Once the game has held full speed (paced, at full_speed_pct or more) for
//     headroom_windows windows in a row, the prime stays with whichever thread has it, until a window falls below full
//     speed or a disturbance (a state load, a reset, a new ELF, a settings or layout change) restarts the count. On the
//     Duo, Spider-Man 3's boot gave the EE the prime and the game held full speed before the state load: without the
//     restart the EE kept the prime through the load and into gameplay, for 36 s to over a minute. Ratchet & Clank: Up
//     Your Arsenal at full speed on the SD865 has the EE ahead by 8 to 12%, at the margin, and comparing work alone
//     traded the prime 14 to 22 times a minute and decided the limiter's sleep later. With the SD865's big cores at
//     0.83 / 0.96 GHz the game holds full speed only with the EE on the prime; giving the prime back to the back thread
//     at full speed dropped it to 89% and traded the prime 14 times a minute (58.5 fps against 59.95 kept).
//   - Work and waits must agree. A thread's lead counts only if the frame waits on it, by the EE's waits
//     (Demand::ee_wait_share_*): the EE while it waits on no thread by prime_margin of the window, VU1 or the GS front
//     while the EE waits on it the most, by prime_margin. A window without the waits does not count. In Spider-Man 3's
//     last stretch on the SD865, VU1 does more work than the back thread by over the margin while the EE waits on the
//     GS, and the back thread on the prime runs 6 to 7% faster. In Ratchet & Clank uncapped the EE leads by 20 to 29%
//     and waits on nothing, and takes it (146 to 148 fps against 128).
// The prime moves to the wanted thread after prime_windows windows in a row: to another thread, and back. Not during a
// trial, between the two looks of a pair, in the window a disturbance arrived in, or while held. After a change of owner
// the baseline is taken again, and its windows open no door to a structural trial: a slowdown the new owner brings is
// measured on a baseline of its own first.

#pragma once

#include "Placement/Placement.h"

#include <optional>
#include <string>
#include <vector>

namespace Placement
{
	struct ControllerPolicy
	{
		/// Settle after a mask or wait change: the partial window it lands in.
		double settle_seconds = 1.0;
		/// Settle after a structural change, and after boot or a state load: AutoTune's heavy settle, which covers
		/// the recompilers refilling and a renderer reopen (1.5 to 2.5 s on the MQ65).
		double settle_heavy_seconds = 6.0;

		uint32_t baseline_windows = 4;
		uint32_t measure_windows = 4;

		/// Under this speed a window is slow; this many slow windows in a row (2 s) open the door to a structural trial.
		double below_speed_pct = 95.0;
		/// A frame thread on a processor for this share of the frame or more is saturated. A saturated EE or GS thread just
		/// under full speed over slow_span_seconds opens the door to a structural trial, and no switch that adds work to
		/// a saturated thread is tried. Time waiting for a processor is not counted: a thread runnable but starved needs a
		/// processor, which no thread count gives it. Under below_speed_pct the door opens whatever the shares, which then
		/// only order the trials.
		double saturated_share = 0.85;
		/// Over the last slow_span_seconds of windows, slow_span_share of them under full_speed_pct and slow_span_share of
		/// them with a saturated frame thread, in a window whose frame thread is saturated, also open the door: a game at 93
		/// to 99% has a shortfall a switch can close. Counted over the span, not in a row: God of War II on the RG 55G1
		/// played 45 s at 93 to 99% with the EE at 85 to 93%, crossing 99% every few windows (77% of them under it) and
		/// with one window in six reading the EE at under 40% (the thread's time arriving in lumps), and no door opened.
		/// Sly 3 there, at 99.5% with the GS saturated, dips under 99% in at most 57% of any 20 s.
		double slow_span_seconds = 20.0;
		double slow_span_share = 0.75;
		uint32_t below_windows = 4;
		/// A window at this speed with no late frame counts toward headroom; this many in a row (5 s) is full speed
		/// with headroom, where only free changes are tried.
		double full_speed_pct = 99.0;
		uint32_t headroom_windows = 10;

		/// The bar on the measured frame rate of a structural trial, on each of two looks. On master's profiled build the
		/// IOP thread was worth +3.7% to God of War II on the RG 55G1, ahead in 5 of 5 pairs; a 5% bar threw it away.
		double spread_factor = 2.0;
		double structural_bar = 0.03;
		/// A look shows no gain when it gains no more than this share of its bar; between that and the bar it is a gain too
		/// small to keep on, and not a loss. Only two looks with no gain are a loss. A quarter of the bar is at most half the
		/// baseline's own spread (the bar is twice it, or 3%), so a look under it is within the noise of nothing: the GS
		/// split on games it does nothing for measured -0.1 to +0.4%. Every clean look of the IOP thread on NFS Hot Pursuit
		/// 2 on the MQ65 gained 2 to 12%, against bars of 3 to 6%: over a quarter of the bar each time.
		double no_gain_share = 0.25;
		/// A structural look whose median frame rate, over plain_loss_windows windows of its measurement or more, is under
		/// its baseline's by plain_loss_factor times its bar or more is a plain loss: it ends there, and on a first look it
		/// is the verdict once the baseline after it holds, with no second look. Three bars are at least six of the
		/// baseline's spreads. Of 241 first looks, most on the MQ65 and the SD865, 11 lost by three bars or more, and the 7 of
		/// those that had a second look lost 11 to 22% on it; the split on Sly 3 on the RG 55G1 lost 20% (seven bars) on
		/// both. Three windows, because one window, however far off, cannot move the median of three.
		double plain_loss_factor = 3.0;
		uint32_t plain_loss_windows = 3;
		/// A structural trial whose bar would be over this many times structural_bar is not run on that baseline. The baseline is doubled once, and the trial's measurement with it; if the bar is
		/// still over, the trial is skipped and nothing is remembered, so a calmer scene or a later boot can try it.
		double bar_cap_factor = 2.0;

		/// A window in which the renderer stalled on pipelines it did not have for more than this share of the window,
		/// and the window after it (the stall's frames land in either), is the renderer's hitch: it is not in a baseline
		/// or a measurement and a late frame in it is not a sleeping wait's. Under 2% of a window cannot move its frame
		/// rate by the smallest bar.
		double compile_stall_share = 0.02;
		/// A window of a structural trial's measurement whose longest frame is over this many times the baseline's frame
		/// is a hitch the same way, and so is the window after it: one stall of unknown cause inside a 2 s look turned
		/// +15% into -27% on the MQ65 (God of War II, the IOP thread). Not applied to free trials or to a look at the IOP
		/// thread off at full speed, whose longest frame is part of the verdict.
		double hitch_frame_factor = 4.0;

		/// A free candidate must be the model's choice for this many windows in a row.
		uint32_t free_streak = 4;
		/// Bars on a free change at full speed: a look's (cpu_bar), and the limiter's spin, which goes to sleep with no look
		/// (sleep_bar). Over 28 looks of the limiter's sleep on the Duo and the RG 477V its spin before the look matched
		/// what the look measured, 0.98 of it at the median, the rest within the looks' own 1.5 to 3 points of noise, so
		/// its bar need not cover that noise as cpu_bar does. 1% of the CPU time is a spin of 0.15 to 0.35 ms a frame on
		/// those devices, a limiter that reaches its deadline with little more slack than a few wake-ups take.
		double cpu_bar = 0.03;
		double sleep_bar = 0.01;
		/// Looks at a wait for work's sleep that missed, for the same set of sleeping waits across boots, before it is ruled
		/// off as not helping. One look decided it for good, and went wrong in 4 of 31 first boots on the Android round.
		uint32_t look_misses = 3;
		/// The least a free change's longest frame per window may rise; more where the baseline's window maxima spread
		/// more (twice their spread, as spread_factor does for the frame rate).
		double longest_frame_slack_ms = 1.0;
		/// The sleep verdict (SleepCounts). Off needs this many windows asleep, so a burst in the first minutes of a game
		/// decides nothing, and the last kOffLateFrames counted late frames one in off_every_windows (5 min of play) apart
		/// or closer on average. Three, so one coincidence does not decide; the last three, so a sleep that turns bad in a
		/// new scene is ruled off however long it was clean before. A stutter the sleep makes more often than once in 5 min
		/// is one a player sees as a pattern; rarer, it is lost among the game's own late and long frames (Spider-Man 3 on
		/// the Duo has them at 103, 138, 173 and 199 s of its night scene) and the system's, which spinning does not
		/// prevent either.
		uint32_t verdict_min_windows = 300;
		uint32_t off_every_windows = 600;
		/// The counts are handed out to store at every event and every this many counted windows (10 s) besides: what a
		/// boot counted after the last of them is lost when it ends.
		uint32_t counts_save_windows = 20;
		/// A late window counts against a sleep only for what its waits overslept past their usual. Each sleeping
		/// group's oversleep in one of the game's frames (OversleptInFrame) is set against its figures in the last
		/// oversleep_windows settled windows without a late frame under the same sleeping waits: this session's only,
		/// started over when the sleeping waits change. The window counts when what the groups overslept past each
		/// one's largest there comes to at least this floor, and the plan's oversleep past its median there is at least
		/// what the window's longest frame is over the usual one (the median of the last usual_windows settled windows
		/// without a late frame): with less, the frame would have been no longer than usual without it. Until there are
		/// oversleep_min_windows such windows nothing counts, except that a set which has had twice that many windows
		/// under it and still lacks them is judged by its whole oversleep in a frame, against this floor and the
		/// frame's excess. A sleep that made every window late would build no usual, and the limiter's sleep has no
		/// look to catch it otherwise.
		/// What a set of waits oversleeps in an ordinary window, its tail included, is paid in every window under it
		/// and did not make one late. On the RG 477V the limiter asleep alone oversleeps 0.7 to 1.1 ms a frame at the
		/// median and 3.7 to 4.7 at the 99th percentile, and 5.8 ms at the median with the GS thread's wait for work
		/// asleep too: a fixed 1 ms would count about every second late window there, whatever made it late. Over the
		/// Duo's and the RG 477V's window records, a late window with a frame of the usual length counts in at most
		/// 0.8% of them, and one where the limiter woke 8 ms later than it did in 94%. Against the largest of 20
		/// windows, counting from 4, up to 2.8% counted; against each group's second largest of the 80, up to 1.7%.
		double oversleep_floor_ms = 1.0;
		uint32_t oversleep_windows = 80;
		uint32_t oversleep_min_windows = 16;
		uint32_t usual_windows = 20;
		/// The spin look before a sleep is ruled off for late frames: the plan with those waits spinning, for as many
		/// windows as the stretch asleep just before it that it is compared with. That stretch is the last
		/// spin_look_windows windows asleep, longer where they hold fewer than spin_look_late windows with a late frame
		/// (the shortest one that holds them, up to spin_look_max_windows); the look waits until the set has had that
		/// many since its waits last changed or its last look. Off for good when, of the late windows in the two, so
		/// many fell asleep that a fair coin would put that many on one side less often than spin_look_alpha. Every
		/// late window counts, not only the counted ones. God of War II on the RG 55G1 at 98 to 99% speed misses a
		/// vsync in 16 to 25% of its windows asleep and as often spinning, and the oversleep figure cannot tell its
		/// slips from the sleep's: on the counts alone it lost its sleep in the second boot. Over 200 windows each, a
		/// game late in 16% of them either way is ruled off in 0.2% of looks, a sleep that doubles that to 32% in 77%,
		/// one from 25% to 50% in 97%. Eight late windows asleep and none spinning is the least that rules off.
		uint32_t spin_look_windows = 200;
		uint32_t spin_look_max_windows = 600;
		uint32_t spin_look_late = 12;
		double spin_look_alpha = 0.005;

		/// Another thread takes the prime processor from its standing owner when its work leads the standing owner's by
		/// this share of the frame (10 percentage points of a core), and the EE's waits on it are this share of the window
		/// (or, for the EE, all under it), for this many windows in a row; the prime goes back after as many windows
		/// without that. On Spider-Man 3 on the SD865 the difference between the GS back and VU1 threads' work spreads 0.4
		/// to 1.3% of the frame window to window and sits at -8 to +15% scene to scene: a tenth of the frame is eight
		/// spreads, and a scene's own lead.
		double prime_margin = 0.10;
		uint32_t prime_windows = 3;

		/// A trial cut short (another tuner, a scene break, a settings change, the limiter's target, renderer stalls)
		/// measured nothing. No trial starts for cancel_backoff_seconds after the first cancel of a session, doubled
		/// after each further one, and a plan cancelled max_cancels times is not tried again that session. A structural
		/// trial costs two hitches, so cancelled switches cost a session at most 2 x max_cancels x 3 of them.
		double cancel_backoff_seconds = 30.0;
		uint32_t max_cancels = 2;

		/// A trial window whose game work per frame (GuestLoad) is off the baseline's median by more than this, or by
		/// more than spread_factor times the baseline's own spread of it, is the game doing something else and does not
		/// count. The same margin auto-tune's check that the scene held uses (AutoTunePolicy::scene_shift_fraction).
		double guest_margin = 0.10;

		/// After each pair of looks that ends in a verdict, with auto-tune running, no structural trial starts and the turn
		/// is auto-tune's until it has diagnosed the game once (and measured the lever it chose, if any), for at most this
		/// long: its 6 s settle after a switch and its 2 s slow streak, and slack.
		double yield_seconds = 10.0;

		/// A switch without a verdict in two sessions is decided from its pooled looks only with at least this many of
		/// them. With fewer it is tried again; after twice this many sessions still without them it is left as it stands
		/// and not tried again on that layout until the record is reset. A session whose looks were all void or
		/// cancelled tries a switch at most max_cancels times, one look and two hitches each, so the bound is 16 hitches
		/// per switch, game and layout. Spider-Man 3's split on the SD865 had only void looks in 7 of 48 sessions in the
		/// records: four such sessions in a row at that rate is about 1 in 2,000, two (the old bound) 1 in 50.
		uint32_t pooled_min_looks = 2;

	};

	/// How long the placement controller may hold auto-tune back, and keep the EE governor waiting, on one game and layout
	/// (PlacementController::HasTurn): each of the three switches tried on two looks, each look the slow streak that opens
	/// the door, a doubled baseline, the heavy settle, a doubled measurement and the heavy settle after the undo, plus the
	/// boot's settle. With the default policy, (2 + 4 + 6 + 4 + 6) x 2 x 3 + 6 = 138 s of play.
	double TurnSeconds(const ControllerPolicy& policy);

	enum class TrialKind : u8
	{
		Structural,
		Free,
	};
	const char* TrialKindName(TrialKind kind);

	/// A window's speed as the controller reads it. 100% is the game's real-time rate (its nominal frame rate), whatever
	/// the frame limiter aims for: below that the game is below full speed, at or above it the game is at full speed.
	struct WindowSpeed
	{
		/// False while the limiter holds the game under real time (slow motion, a nominal speed under 100%): the
		/// window cannot show whether the game would make real time.
		bool readable = false;
		/// The limiter holds the game at real time, so at full speed the frame rate is fixed and the processor time per
		/// frame of two plans can be compared. False with no limit, at a turbo or fast-forward target or a nominal speed
		/// over 100%: there the frame rate floats with the plan and only the frame rate can be compared.
		bool paced = false;
		double speed_pct = 0;
		double fps = 0;
		/// The frame the game has to make for real time.
		double budget_seconds = 0;
	};

	/// The limiter aims at real time while its target is within this band: sync to host moves a target of 1 inside it
	/// to the display's rate, and 100% is then the target.
	inline constexpr double kPacedTargetLow = 0.95;
	inline constexpr double kPacedTargetHigh = 1.05;

	/// A thread's share of the frame: `work` is its time on a processor (work with spin removed, at the speed of the
	/// processors of its mask), `waiting` the time it was ready to run and had none. Only `work` says a thread is full:
	/// on the RG 55G1, with three frame threads on two cores, the GS thread was 55% work and 33% waiting.
	struct FrameShare
	{
		double work = 0;
		double waiting = 0;
	};

	/// Each thread's share of the frame under `plan`; `demand` was measured under `plan`. 0 for a thread the plan does not
	/// have.
	std::array<FrameShare, kThreadCount> FrameShares(const Plan& plan, const std::vector<ProcessorClass>& classes, const Demand& demand);

	/// `console_speed_pct` is PerformanceMetrics' speed (percent of the console's frame rate), `target_speed` the
	/// limiter's (VMManager::GetTargetSpeed(): a multiple of the console's speed, 0 with no limit), `frame_rate` the
	/// console's frame rate.
	WindowSpeed ReadWindowSpeed(double console_speed_pct, double target_speed, double frame_rate);

	/// What the game itself asked for per frame, counted where the work is handed out: the same whatever threads the
	/// host runs it on, so a change of it is the scene and not the plan. 0 where the window had none.
	struct GuestLoad
	{
		/// GS primitives drawn (GSState's count, before the renderer).
		double gs_prims = 0;
		/// VU1 microprograms started (each MSCAL, MSCALF or MSCNT the VIF hands VU1), with the VU1 thread or without.
		double vu1_programs = 0;
	};

	struct ControllerWindow
	{
		/// False while the window cannot say anything about steady play (paused, frame advance, a dump, a limiter
		/// holding the game under real time).
		bool usable = false;
		/// The limiter holds the game at real time (WindowSpeed::paced). Free trials, judged on processor time per frame,
		/// run only on paced windows; a late frame means something only there.
		bool paced = true;
		double seconds = 0.5;
		/// Percent of real time (WindowSpeed::speed_pct).
		double speed_pct = 100.0;
		double fps = 0;
		/// Any frame in the window the limiter saw late.
		bool late = false;
		/// The longest frame in the window, ms; 0 when not known.
		double longest_frame_ms = 0;
		/// For each wait group, how late its sleeping waits ran again over the window: in all and the largest one
		/// (WaitPolicy.h, NoteOversleep). Empty when not measured.
		std::optional<std::array<Oversleep, kWaitGroupCount>> overslept;
		/// Time the renderer's thread spent stalled waiting for pipelines it did not have (GSCompileStats), ms.
		double compile_stall_ms = 0;
		/// The EE cycle rate in effect was under the player's (the governor had lowered it). A trial whose baseline or
		/// measurement had such a window is a statement about another rate than the one a later boot starts at: a
		/// loss there is not remembered past the session.
		bool ee_rate_lowered = false;
		/// The EE cycle rate changed during the window (the governor stepped, or gave a rate back): the window is a
		/// hitch, as a renderer stall is, and so is the one after it.
		bool ee_rate_changed = false;
		/// Processor time of the whole process per frame, ms, and the frames that figure is over (0: not known, counted
		/// as one window). A stretch of windows is judged on its total time over its total frames: the kernel's counters
		/// can deliver a busy thread's time in lumps, which leaves most windows low and a few high.
		std::optional<double> cpu_ms_per_frame;
		double cpu_frames = 0;
		/// The demand measured in this window under the plan in effect; empty when it could not be built.
		std::optional<Demand> demand;
		/// The game's own work per frame over the window; empty when not counted.
		std::optional<GuestLoad> guest;
	};

	/// What the controller is told each call. It keeps none of it.
	struct ControllerContext
	{
		HostView host;
		/// What may be chosen: the game database's forced values and the "may use" switches.
		Limits limits;
		/// The plan the applier has in effect now (empty before the first plan).
		std::optional<Plan> in_effect;
		/// Wait policies can be set. While they cannot, no plan that changes a wait is tried.
		bool waits_settable = false;
		/// The IOP thread is Auto's and the game database starts it on (iopThread: 1): at full speed it may be tried off.
		bool iop_database_start = false;
		/// Someone else owns the measurements now: an AutoTune measurement, the debug socket.
		bool held = false;
		/// Auto-tune runs, and the number of diagnoses it has made this session (AutoTuneController::Diagnoses).
		bool lever_tuner = false;
		uint32_t lever_diagnoses = 0;
	};

	enum class Disturbance : u8
	{
		SceneBreak, // a state load, a reset, an ELF change
		SettingsChange, // someone else applied settings
		LayoutChange, // the allowed set changed: what was learned about the old one does not apply
	};

	/// Paced, settled windows, and how many of them had a late frame the sleeping waits overslept enough to have made.
	struct LateCount
	{
		uint32_t late = 0;
		uint32_t windows = 0;
		bool operator==(const LateCount&) const = default;
	};

	enum class SleepVerdict : u8
	{
		Undecided,
		Off, // no plan with all of its groups asleep is tried or kept
	};

	/// A sleep is ruled off on its last this many counted late frames (ControllerPolicy::off_every_windows).
	inline constexpr size_t kOffLateFrames = 3;

	/// One set of sleeping waits (a plan's waits): its windows, its verdict, the looks at it that missed their saving, and
	/// its window count at each of its last kOffLateFrames counted late frames, oldest first (0 where there were fewer).
	struct SleepEntry
	{
		std::array<Wait, kWaitGroupCount> waits{};
		LateCount asleep;
		SleepVerdict verdict = SleepVerdict::Undecided;
		uint32_t misses = 0;
		std::array<uint32_t, kOffLateFrames> recent{};
		bool operator==(const SleepEntry&) const = default;
	};

	/// The game's late frames under each set of sleeping waits on a layout, carried across boots.
	struct SleepCounts
	{
		std::vector<SleepEntry> sleeps;
		bool operator==(const SleepCounts&) const = default;
	};

	/// The verdict the entry's counts give (Undecided where they are not enough).
	SleepVerdict JudgeSleep(const ControllerPolicy& policy, const SleepEntry& entry);

	/// "the frame limiter's wait asleep: ruled off, 3 late in 900 windows", one part per entry, with its looks that missed
	/// where it has any; "none judged" when there is nothing.
	std::string DescribeSleepCounts(const SleepCounts& counts);

	/// A structural switch that came to no verdict in an earlier session: a void or cancelled look, two looks that
	/// disagree, or gains too small to keep on. Kept per game, layout and switch (PlacementStore), with the looks that
	/// counted (not void, not cancelled): their number and the sum of their gains.
	struct UndecidedSwitch
	{
		/// The structure the switch was tried from.
		bool from_iop = false;
		bool from_split = false;
		bool from_vu1 = false;
		/// The thread switched: Thread::IOP, Thread::GSBack (the split) or Thread::VU1.
		Thread thread = Thread::IOP;
		uint32_t sessions = 0;
		uint32_t looks = 0;
		/// Sum of the looks' gains, as fractions of the baseline's frame rate.
		double gain_sum = 0;
		bool operator==(const UndecidedSwitch&) const = default;
	};

	/// A change to the record's undecided switches: `entry` written, or with `erase` its switch removed.
	struct UndecidedWrite
	{
		UndecidedSwitch entry;
		bool erase = false;
	};

	struct ControllerAction
	{
		enum class Kind : u8
		{
			None,
			StartTrial, // apply `plan`
			Keep, // `plan` stays (applied first where it is not in effect: the IOP rule); store it as the game's plan for this layout
			Undo, // apply `plan` (the plan before the trial); `remembered` says whether the tried plan is now a loss
			Prime, // apply `plan`: the plan in effect with the prime processor given to another thread; not a trial, not stored
			Remember, // nothing to apply: `tried`, undone earlier, is now a loss (persisted when `remembered`)
		};

		Kind kind = Kind::None;
		TrialKind trial = TrialKind::Structural;
		Plan plan;
		/// Undo: the plan that was tried.
		Plan tried;
		/// Undo: the tried plan is remembered as a loss (persisted).
		bool remembered = false;
		/// Keep of a structural switch, or by the IOP rule: the plan it beat or replaced, remembered as a loss (persisted).
		std::optional<Plan> beaten;
		/// `plan` is the game's plan for this layout from now on: a Keep, or a kept sleeping wait put back to spinning.
		bool store = false;
		/// Keep by the IOP rule: losses of its structure the record held, to remove from it.
		std::vector<Plan> dropped;
		/// Keep of the IOP thread off: the IOP's work per frame its looks measured with the thread on, in seconds on the
		/// fastest class; stored with the plan (StoredRecord::iop_work).
		std::optional<double> iop_work;
		/// Switches without a verdict, as the record should now hold them.
		std::vector<UndecidedWrite> undecided;
		/// The sleep counts as the record should now hold them; empty when there is nothing new to store.
		std::optional<SleepCounts> sleep_counts;
		/// The figure the trial is judged on (frame rate, or ms of CPU per frame for a free change), before and during,
		/// and the bar the relative change had to clear.
		double before = 0;
		double after = 0;
		double bar = 0;
		/// Free trials: the longest frame per window, median before and during, ms.
		double longest_before = 0;
		double longest_after = 0;
		/// One line for the log.
		std::string reason;
	};

	class PlacementController
	{
	public:
		enum class State : u8
		{
			Settling,
			Watching,
			Trial,
			Held,
		};
		static const char* StateName(State state);

		explicit PlacementController(const ControllerPolicy& policy = ControllerPolicy());

		const ControllerPolicy& GetPolicy() const { return m_policy; }

		/// A new session on `in_effect`, with the losses already remembered for this game and layout. `sleeps` is what the
		/// record holds of the game's late frames, `undecided` its switches that came to no verdict in earlier sessions,
		/// `iop_work` the IOP's work stored with a kept IOP-off (ControllerAction::iop_work).
		void Begin(const Plan& in_effect, std::vector<Plan> rejected, SleepCounts sleeps = {}, std::vector<UndecidedSwitch> undecided = {},
			std::optional<double> iop_work = {});

		/// One window. At most one action; the caller carries it out before the next call.
		ControllerAction OnWindow(const ControllerWindow& window, const ControllerContext& context);

		/// Something outside changed the situation. Returns an Undo when a trial was in flight (not remembered).
		std::optional<ControllerAction> OnDisturbance(Disturbance kind);

		/// The plan in effect changed by someone else (a settings apply replanned): the controller's view follows it.
		void NotePlanInEffect(const Plan& plan);

		State GetState() const { return m_state; }
		bool TrialActive() const { return m_state == State::Trial; }
		/// A trial is in flight: what AutoTune holds for.
		bool Busy() const { return m_state == State::Trial; }
		/// The placement controller goes first: a trial is in flight, a second look or a bracket is due, or the game is below
		/// full speed (under below_speed_pct, or under full_speed_pct with a saturated frame thread) with a switch not yet
		/// tried or remembered for this game and layout (or the IOP rule not yet applied), no cancel backoff running and no
		/// wait for a quieter baseline. Adding a thread costs the game no accuracy, so meanwhile auto-tune starts no lever
		/// trial. Bounded: outside a pair of looks, for at most TurnSeconds of play since Begin.
		bool HasTurn() const;
		/// Nothing left for the EE governor to wait for: no trial, no second look or bracket due, no settle, and no switch it would try
		/// now, or its turn used up. The governor is the last resort (EECycleRateEligibility::others_first).
		bool DoneTrying() const;
		const Plan& Current() const { return m_current; }
		std::optional<Plan> TrialPlan() const { return m_trial ? std::optional<Plan>(m_trial->plan) : std::nullopt; }
		const std::vector<Plan>& Rejected() const { return m_rejected; }

		/// The state for the debug socket and the log, as one JSON object.
		std::string DescribeJson() const;

		/// Whether `plan` is remembered as a loss: the same plan, or a loss with the same structure where that
		/// structure differs from `current` (a structural switch is not retried with other masks).
		static bool IsRejected(const Plan& plan, const Plan& current, const std::vector<Plan>& rejected);
		/// Number of IOP thread, GS split, VU1 thread choices that differ.
		static int StructuralDistance(const Plan& a, const Plan& b);
		/// Thread masks and wait groups that differ (the helper mask follows the masks and is not counted).
		static int FreeDistance(const Plan& a, const Plan& b);
		/// The same plan apart from who owns the prime: the prime is the rule's, so a stored plan, which has none, is
		/// the same plan as the one in effect with one.
		static bool SamePlan(const Plan& a, const Plan& b);

	private:
		struct Summary
		{
			double median = 0;
			double spread = 0; // window-to-window spread, relative to the median
		};
		static Summary Summarize(const std::vector<double>& values);

		/// A switch the controller would try now, in the order it would try them (SwitchOrder).
		struct SwitchChoice
		{
			Plan plan;
			/// Tried for the fuller or the other thread's relief, not only by the ranked order; and whether for the EE.
			bool relief = false;
			bool for_ee = false;
			/// Why the fuller thread's own switch is not this one (remembered as a loss, given up, does not fit).
			std::string fuller_note;
		};
		/// The switches not yet tried or remembered, that move no work onto a saturated thread, in trial order.
		std::vector<SwitchChoice> SwitchOrder(const ControllerContext& ctx, const Demand& d, const std::array<FrameShare, kThreadCount>& share) const;

		struct Trial
		{
			TrialKind kind = TrialKind::Structural;
			Plan plan;
			Plan before;
			double settle_left = 0;
			std::vector<double> base_fps;
			std::vector<double> base_cpu;
			std::vector<double> base_cpu_frames;
			std::vector<double> base_longest;
			std::vector<double> fps;
			std::vector<double> cpu;
			std::vector<double> cpu_frames;
			std::vector<double> longest;
			bool late = false;
			/// Windows to measure (doubled after a noisy baseline), and the stalled windows passed over so far.
			uint32_t measure = 0;
			uint32_t stalled = 0;
			/// A structural trial from a baseline above below_speed_pct, where the bar may be more than there is to gain: kept when
			/// it reaches full_speed_pct and the baseline did not, on both looks.
			bool to_full_speed = false;
			std::vector<double> base_speed;
			/// A window of the baseline, or of the measurement, ran with the EE cycle rate under the player's.
			bool base_lowered = false;
			bool lowered = false;
			std::vector<double> speed;
			/// The baseline's guest load, and the trial windows passed over for a guest load off it.
			std::vector<GuestLoad> base_guest;
			uint32_t moved = 0;
			/// A second look: what the first measured.
			struct Look
			{
				double gain = 0;
				double bar = 0;
				bool win = false;
				bool no_gain = false;
				/// It won though the scene moved under it: the switch is kept only on a second win.
				bool scene_moved = false;
			};
			std::optional<Look> first_look;
			/// The IOP thread off at full speed: judged on processor time per frame (JudgeOnCpu), and the IOP's work at
			/// its looks' doors, the larger.
			bool on_cpu = false;
			double iop_work = 0;
		};

		/// A switch whose first look was valid, to be tried again once a new baseline is in.
		struct SecondLook
		{
			TrialKind kind = TrialKind::Structural;
			Plan plan;
			double gain = 0;
			double bar = 0;
			bool to_full_speed = false;
			bool win = false;
			bool no_gain = false;
			bool scene_moved = false;
			/// The IOP thread off: `gain` is the fall of the CPU per frame, and the look waits for the free stage's door.
			bool on_cpu = false;
			double iop_work = 0;
		};

		/// A look undone and waiting for the baseline after it: the look counts when that baseline is within the look's
		/// bar of the one before it, or when the trial beat both baselines or was under both by more than the bar.
		struct Bracket
		{
			TrialKind kind = TrialKind::Structural;
			Plan plan;
			Plan before_plan;
			double before = 0; // the baseline's median frame rate before the look
			/// The trial's median frame rate and speed.
			double trial = 0;
			double trial_speed = 0;
			double bar = 0;
			uint32_t look = 1;
			bool win = false;
			bool no_gain = false;
			/// Look 2: what look 1 said.
			bool first_win = false;
			bool first_no_gain = false;
			double gain = 0;
			double look_bar = 0;
			bool to_full_speed = false;
			/// Look 1 was a plain loss (PlainLoss): once the bracket holds it is the verdict.
			bool plain = false;
			/// A loss (two looks with no gain, or a plain loss): how it is remembered once the bracket holds, and what the line
			/// adds.
			bool forget_for_good = true;
			std::string note;
		};

		void ClearHistory();
		/// A pair of looks has its verdict: auto-tune's turn begins, where it runs.
		void PairEnded();
		ControllerAction Step(const ControllerWindow& window, const ControllerContext& ctx);
		/// A look at the switch from `from` to `tried` came to no verdict: the session counts, and a valid look's gain.
		void PoolLook(const Plan& from, const Plan& tried, std::optional<double> gain);
		/// The switch has its verdict: its line goes.
		void PoolErase(const Plan& from, const Plan& tried);
		/// The pool of the switch to `tried` from the plan in effect, where it is ready to decide: two earlier sessions came
		/// to no verdict on it with pooled_min_looks counted looks, or twice that many sessions without them (two for the
		/// IOP thread off, whose looks never count).
		const UndecidedSwitch* PooledEnough(const Plan& tried) const;
		/// The switch decided from its pool: kept where the looks' mean clears structural_bar, else remembered.
		ControllerAction DecidePooled(const Plan& tried, const UndecidedSwitch& u);
		/// A trial, a look or a pair of looks of `plan` came to no verdict: the backoff, and the session's count for
		/// the plan. Returns what the log line adds.
		std::string NoteCancel(const Plan& plan);
		/// `g` is off the baseline `base` by more than the guest margin; `what` says which and by how much.
		bool GuestMoved(const GuestLoad& g, const std::vector<GuestLoad>& base, std::string* what) const;
		/// A bracket due is dropped (a hold, a break): it says nothing, and counts as a cancel.
		void DropBracket();
		/// The trial in flight undone with no verdict and nothing noted: what it measured was another layout's.
		ControllerAction DropTrial(std::string reason);
		/// The plan in effect with the IOP thread added, where the EE thread is saturated, the IOP thread is off and may
		/// be switched, and the rule has not fired yet this session; empty otherwise.
		std::optional<Plan> IopRule(const ControllerContext& ctx, const Demand& d, const std::array<FrameShare, kThreadCount>& share) const;
		/// The plan in effect with the IOP thread added, as a trial of it would be, where it may be switched; empty otherwise.
		std::optional<Plan> IopOn(const ControllerContext& ctx, const Demand& d) const;
		/// The IOP rule for a kept IOP-off (the header's): the thread back on when the EE's serial path is over the frame by
		/// no more than the IOP's work (m_iop_work); never without that figure.
		std::optional<ControllerAction> GuardIopOff(const ControllerWindow& w, const ControllerContext& ctx);
		/// The rule fires: `plan` applied and stored, the record's losses of its structure dropped, the plan it replaces a
		/// loss. `why` opens the line.
		ControllerAction ApplyIopRule(const Plan& plan, const std::string& why);
		/// The plan in effect with the IOP thread off, where the game database started it (ControllerContext), no loss
		/// without it is remembered or given up for the session, and the EE thread can carry its work; empty otherwise.
		std::optional<Plan> IopOff(const ControllerContext& ctx, const Demand& d) const;
		/// The baseline's processor time per frame holds still enough to show a saving of cpu_bar.
		bool CpuLookFits() const;
		void EnterSettle(double seconds);
		ControllerAction Watch(const ControllerWindow& w, const ControllerContext& ctx);
		/// The span door (slow_span_seconds): the span is full, slow_span_share of it short of full speed and with a
		/// saturated frame thread, and this window's thread saturated.
		bool ShortOverTheSpan(bool saturated_now) const;
		/// "in 80% of the last 20 s", for the trial's line.
		std::string SpanText() const;
		ControllerAction StepTrial(const ControllerWindow& w, const ControllerContext& ctx, bool hitch);
		/// Whether the baseline in hand is too noisy to judge a structural trial of `plan` against. True with `out` empty
		/// while a doubled baseline fills; true with a reason in `out` when the trial is skipped.
		bool BaselineTooNoisy(const Plan& plan, ControllerAction* out);
		size_t BaselineLength() const;
		/// The structural trial's windows measured so far are under its baseline by plain_loss_factor times its bar or more.
		bool PlainLoss(const Trial& t) const;
		ControllerAction Judge();
		/// A look at the IOP thread off is over: judged on CPU per frame with full speed held.
		ControllerAction JudgeOnCpu();
		/// A structural trial is kept: `keep` with the plan it beat, now a loss.
		ControllerAction KeepStructural(ControllerAction keep);
		ControllerAction StartTrial(TrialKind kind, const Plan& plan, std::string why);
		enum class Forget : u8
		{
			Nothing, // undone before a second look: tried again after a new baseline
			Cancelled, // cut short before its verdict: tried again after a backoff, at most max_cancels times a session
			Session, // not tried again this session (it did not take effect)
			Loss, // remembered for good
		};
		ControllerAction UndoTrial(Forget forget, std::string reason);
		/// The trial in flight saw the EE cycle rate under the player's: a loss is for this session only, and says so.
		bool OffBase() const;
		Forget LossOrSession() const;
		std::string OffBaseNote() const;
		/// The most each of the plan's sleeping waits can have overslept in one of the game's frames in this window,
		/// ms: the group's largest single oversleep, plus its average over the vsyncs of one frame; 0 for a group that
		/// spins.
		std::array<double, kWaitGroupCount> OversleptInFrame(const ControllerWindow& w, const Plan& plan) const;
		/// The sleeping waits overslept `in_frame` past their usual (oversleep_floor_ms), and enough past it to have
		/// made a frame `excess` ms over the usual one. A set still without a usual after twice oversleep_min_windows
		/// windows is judged by its whole oversleep.
		bool OversleptPastUsual(const std::array<double, kWaitGroupCount>& in_frame, double excess) const;
		/// The counts would rule the sleep in effect off: a spin look starts, where it can.
		std::optional<ControllerAction> GuardSleep();
		/// A window of the spin look; its end.
		ControllerAction StepSpinLook(const ControllerWindow& w, bool hitch);
		/// `off`: the verdict (ruled off, or the sleep stays with its recent counted late frames cleared); empty: the
		/// look decided nothing.
		ControllerAction EndSpinLook(std::optional<bool> off, std::string why);
		/// The entry for `waits`, made where there is none.
		SleepEntry& EntryFor(const std::array<Wait, kWaitGroupCount>& waits);
		std::string CountsText(const SleepEntry& e) const;
		/// `plan` has asleep all the groups of a sleep ruled off.
		bool SleepRuledOff(const Plan& plan) const;
		/// The prime arbiter, once a window outside a trial.
		std::optional<ControllerAction> ArbitratePrime(const ControllerWindow& w, const ControllerContext& ctx);
		void ResetPrimeArbiter();

		ControllerPolicy m_policy;
		State m_state = State::Settling;
		double m_settle_left = 0;
		double m_clock = 0; // usable seconds since Begin
		Plan m_current;
		std::optional<Trial> m_trial;
		std::vector<Plan> m_rejected;
		/// Whether the last usable window was paced; empty before the first.
		std::optional<bool> m_paced;
		/// The last usable window had a renderer stall: this one is part of the same hitch.
		bool m_stall_last = false;
		/// The baseline was too noisy to judge a trial against and is being doubled.
		bool m_long_baseline = false;
		/// Structural losses and session-only refusals (a trial that did not take effect).
		std::vector<Plan> m_session_rejected;
		/// The late-frame counts (as the record holds them, updated as this session goes) and the counted windows since they
		/// were last handed out to store.
		SleepCounts m_counts;
		uint32_t m_counts_unsaved = 0;
		/// The wait groups whose look missed this session: not offered again until the next boot, whatever else sleeps.
		std::array<bool, kWaitGroupCount> m_missed{};
		/// Trials cancelled this session, by plan; how many trials were cancelled in all; no trial starts before
		/// m_backoff_until (m_clock seconds).
		std::vector<std::pair<Plan, uint32_t>> m_cancels;
		uint32_t m_cancel_count = 0;
		double m_backoff_until = 0;
		/// The longest frame of the last counted windows without a late frame.
		std::vector<double> m_usual_longest;
		/// The waits of the last counted window, and OversleptInFrame of the last counted windows without a late frame
		/// under them.
		std::array<Wait, kWaitGroupCount> m_usual_waits{};
		std::vector<std::array<double, kWaitGroupCount>> m_usual_overslept;
		/// Windows counted under m_usual_waits since m_usual_overslept last started over, late ones included.
		uint32_t m_usual_measured = 0;
		/// The last counted windows under m_usual_waits while they sleep (1 where one was late), and their game work,
		/// since the waits changed or the last spin look: the stretch a spin look is compared with.
		std::vector<double> m_asleep_late;
		std::vector<GuestLoad> m_asleep_guest;
		/// The spin look in flight: the plan it puts back or rules off, what is left of its settle, the stretch asleep
		/// it is compared with (its length, late windows and game work), and what it has counted.
		struct SpinLook
		{
			Plan asleep;
			double settle_left = 0;
			uint32_t length = 0;
			uint32_t late_asleep = 0;
			std::vector<GuestLoad> guest_asleep;
			uint32_t windows = 0;
			uint32_t late = 0;
			uint32_t stalled = 0;
			std::vector<GuestLoad> guest;
		};
		std::optional<SpinLook> m_spin_look;
		std::optional<SecondLook> m_second_look;
		std::optional<Bracket> m_bracket;

		/// The turn (HasTurn): seconds of it left since Begin, and what the last usable window said.
		double m_turn_left = 0;
		bool m_slow_now = false;
		bool m_saturated_now = false;
		bool m_untried = false;
		/// The last door found the baseline too noisy to judge a switch against: nothing runs until a calmer one.
		bool m_quiet_wait = false;
		/// The IOP rule fired this session: it fires once, so a VM that does not start the thread is not asked again.
		bool m_iop_rule = false;
		/// The IOP's work per frame a kept IOP-off's looks measured with the thread on (ControllerAction::iop_work).
		std::optional<double> m_iop_work;
		/// What the last window's context said of auto-tune; and the turn auto-tune has after a pair of looks ended in a
		/// verdict (yield_seconds): what is left of it, auto-tune's diagnosis count when it began, and whether auto-tune
		/// has held placement since.
		bool m_lever_tuner = false;
		uint32_t m_lever_diagnoses = 0;
		struct Yield
		{
			double left = 0;
			uint32_t diagnoses = 0;
			bool held = false;
		};
		std::optional<Yield> m_yield;

		/// Switches without a verdict: as the record holds them, updated as this session goes; which of them this
		/// session has counted; and the writes for the next action to carry.
		std::vector<UndecidedSwitch> m_undecided;
		std::vector<Thread> m_undecided_counted;
		std::vector<UndecidedWrite> m_undecided_writes;

		// Watching: the last windows, and the streaks.
		std::vector<double> m_hist_fps;
		std::vector<double> m_hist_speed;
		std::vector<double> m_hist_cpu;
		std::vector<double> m_hist_cpu_frames;
		std::vector<double> m_hist_longest;
		std::vector<double> m_hist_lowered; // 1 where the window ran under the player's EE cycle rate
		std::vector<GuestLoad> m_hist_guest;
		uint32_t m_slow_streak = 0;
		/// The last slow_span_seconds of windows: each one's length, whether it was under full_speed_pct, and whether a frame
		/// thread was saturated in it.
		struct SpanWindow
		{
			double seconds = 0;
			bool short_of_full = false;
			bool saturated = false;
		};
		std::vector<SpanWindow> m_span;
		uint32_t m_headroom_streak = 0;
		/// Set by a boot or a scene break; a structural trial may follow while the game is below full speed.
		bool m_opportunity = false;
		std::optional<Plan> m_streak_plan;
		uint32_t m_streak = 0;
		std::string m_last_reason;

		// The prime arbiter: the thread wanted on the prime other than its owner, and its streak; and the windows in a row
		// it saw at full speed.
		std::optional<Thread> m_prime_challenger;
		uint32_t m_prime_streak = 0;
		uint32_t m_prime_full = 0;
		/// Windows of the baseline after a prime change still to come: they count toward no door.
		uint32_t m_fresh_left = 0;
		/// A disturbance arrived since the last window: that window was measured before it.
		bool m_disturbed = false;
	};
} // namespace Placement
