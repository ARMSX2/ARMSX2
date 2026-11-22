// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The load model that orders the planner's candidates, kept apart so it can be replaced. It has no fitted
// constants and no per-device costs: only the classes' capacity ratios and the measured demand.
//
// Per plan:
//   1. Each thread's work. Work of a thread the plan does not have moves to the thread that then runs it:
//      the IOP's and VU1's to the EE, the GS back's to the GS front. Turning the split on divides the GS work
//      in the proportion last measured with the split on, or in half when it never was.
//   2. Where it runs. A thread confined to one class runs there. A thread whose mask spans classes gets the
//      fastest of them if a processor there is still free after the threads confined to it and the busier
//      floating threads; otherwise it is taken to run at the slowest class's speed and to load every class in
//      its mask, since the kernel may put it anywhere in it.
//   3. How full each class is. A spinning thread takes a whole processor; a thread whose waits all sleep
//      takes its share of the frame. Time other programs took on a class (ready time the plan in effect does
//      not explain) is taken off that class's processors. A class holding more than its processors slows
//      every thread in it by that ratio: five spinning threads on four fast cores run at 4/5 speed.
//   4. The frame. The EE thread's time plus the part of the GS, VU1 and IOP threads' time it waits through
//      (from its measured wait shares; all of it for a thread that has not been measured on its own), or the
//      slowest other thread, whichever is longer. A wait on the GS counts both halves of a split GS: a
//      readback or a drain lasts until the back thread is done too.
//   5. Processor time: a thread's work at the speed of where it runs, without the slowdown of sharing a class (that
//      stretches its frame, not its processor time), plus the spin measured in its wait groups that still spin under
//      the plan and in its waits that are in no group. A group set to sleep costs nothing more. A thread the
//      measurement did not have is busy for the whole frame if it spins, for its work if it sleeps.

#pragma once

#include "Placement/Placement.h"

#include <vector>

namespace Placement
{
	/// Step 1 alone: each thread's work per frame under `plan`, in seconds on the fastest class.
	std::array<double, kThreadCount> PlanWork(const Plan& plan, const Demand& demand, const Plan& measured_on);

	/// `classes` are DeriveClasses of the allowed set; `measured_on` is the plan the demand was measured under.
	Score ScorePlan(const Plan& plan, const std::vector<ProcessorClass>& classes, const Demand& demand, const Plan& measured_on);
} // namespace Placement
