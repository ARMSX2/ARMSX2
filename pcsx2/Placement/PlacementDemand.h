// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// What the running game needs from each thread, built from one window of measurements: the planner's Demand.
// Pure: no clock, no I/O, no globals. The caller (PlacementRuntime) gathers a DemandWindow from the thread
// observer, the EE wait tally and the emulated cycle counters, and keeps one DemandModel per VM.
//
// Work is a thread's CPU time minus the time it spent spinning in waits. It is converted to seconds on the fastest
// class of the allowed set by the classes the thread actually ran on: a second on a class of speed 0.4 is 0.4 s of
// fastest-class work.
//
// Class speed starts as the capacity ratio. Capacity understates how slow a little core is on this work (an A55 is
// 5.2x slower than the SD865's prime on branchy code, against 3.6x by capacity), so it is corrected from the
// emulator's own throughput, emulated cycles per second of work, whenever a thread with a cycle count (EE, VU1, IOP)
// has been measured on two classes. The GS threads have no cycle count and do not take part.
//
// The IOP's and VU1's work while they run on the EE thread is not measurable on its own: it is in the EE's CPU time.
// It is estimated from their emulated cycles and the host time per cycle learned while each had a thread of its
// own, and taken out of the EE's figure. Before that cost has ever been measured it is unknown: the work stays in
// the EE's figure and the thread's own figure is 0 with `known` false, so a plan that gives it a thread changes
// nothing in the model and only ties (the planner's rule for a thread never measured on its own).

#pragma once

#include "Placement/Placement.h"

#include <array>
#include <optional>
#include <vector>

namespace Placement
{
	/// The most processors a window counts samples on, and the most classes the model tracks.
	inline constexpr size_t kMaxProcessors = 64;
	inline constexpr size_t kMaxClasses = 8;

	/// One thread over one window.
	struct ThreadWindow
	{
		bool present = false;
		/// Milliseconds over the window; empty when it could not be read.
		std::optional<double> cpu_ms;
		double spin_ms = 0;
		/// The same spin time by wait group (Placement::WaitGroup order), then the spin in no group.
		std::array<double, kWaitGroupCount + 1> spin_by_group_ms{};
		std::optional<double> runq_ms;
		/// Samples of the processor the thread last ran on, by processor number. A thread confined to one class has one
		/// sample on each processor of its mask: the class is known, the processor inside it is the kernel's.
		std::array<u16, kMaxProcessors> cpu_samples{};
		/// The thread's mask kept it inside one class for the whole window, so where it ran is known exactly. A thread
		/// whose mask spans classes has one sample a window, which says where it was at one moment.
		bool confined = false;
	};

	/// One window, as the runtime gathers it.
	struct DemandWindow
	{
		std::array<ThreadWindow, kThreadCount> threads{}; // indexed by Thread
		double seconds = 0; // wall time of the window
		double frames = 0; // frames presented in it
		double budget_seconds = 0; // the frame the game has to make
		/// The EE's shares of its time spent waiting on the GS, VU1 and the IOP thread; empty when not measured.
		std::optional<double> ee_wait_gs;
		std::optional<double> ee_wait_vu1;
		std::optional<double> ee_wait_iop;
		/// Emulated cycles over the window.
		u64 ee_cycles = 0;
		u64 vu1_cycles = 0;
		u64 iop_cycles = 0;
		Regime regime = Regime::BelowFullSpeed;
	};

	/// What the model has learned, for the record and the debug socket.
	struct DemandLearned
	{
		/// Per class of the allowed set, fastest first: speed relative to the first class. Starts at the capacity ratio.
		std::vector<double> class_speed;
		/// Whether class_speed[c] has been corrected from throughput.
		std::vector<bool> class_speed_measured;
		/// Host seconds on the fastest class per emulated cycle, learned while the thread had its own thread.
		std::optional<double> iop_cost_per_cycle;
		std::optional<double> vu1_cost_per_cycle;
	};

	class DemandModel
	{
	public:
		/// The share of a thread's samples on one class above which a window counts as "ran on that class" for the
		/// throughput correction. Only a confined window counts at all: one sample says nothing about a whole window.
		static constexpr double kOneClassShare = 0.9;
		/// Weight of a new window in the running averages (throughput, cost per cycle).
		static constexpr double kAverageWeight = 0.2;
		/// A class is never corrected above this fraction of the next faster class's speed: the planner derives
		/// its classes from capacities with kClassRatio, and a correction must not merge two classes.
		static constexpr double kMaxSpeedOfNextClass = 0.74;

		/// A new VM, or a new allowed set: forget what was learned about classes. Cost per cycle is kept across a
		/// layout change (it is in fastest-class seconds); `keep_costs` false forgets that too.
		void Reset(const std::vector<ProcessorClass>& classes, bool keep_costs = true);

		/// One window measured under `in_effect`. Empty when the window cannot give a figure (no frames, no EE).
		std::optional<Demand> Observe(const DemandWindow& window, const Plan& in_effect);

		const DemandLearned& Learned() const { return m_learned; }
		const std::vector<ProcessorClass>& Classes() const { return m_classes; }

		/// The classes with the learned speeds in place of the capacity ratios.
		std::vector<ProcessorClass> CorrectedClasses() const;

	private:
		/// Fraction of a thread's samples on each class; all on the fastest class of its mask when there are none.
		std::vector<double> SharesOf(const ThreadWindow& t, u64 mask) const;
		void LearnThroughput(size_t thread, const std::vector<double>& shares, double work_s, u64 cycles);

		std::vector<ProcessorClass> m_classes;
		DemandLearned m_learned;
		/// Per thread with a cycle count (EE, VU1, IOP) and class: cycles per second of raw work, running average.
		std::array<std::vector<std::optional<double>>, kThreadCount> m_throughput;
	};
} // namespace Placement
