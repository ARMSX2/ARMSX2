// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Where the emulation threads run, how many of them there are, and whether their waits spin, chosen
// as one pure function of three things: the processors this process may use now, what each thread
// of the running game needs, and what the game database or the renderer rules out. No I/O, no
// clock, no globals, so a test describes a device and a game and checks the answer.
//
// The answer is a ranked list of plans, best first. The ranking only orders what to try; whoever
// applies a plan keeps it or undoes it on what the device then measures.
//
// Terms used below:
//   allowed set   the processors of the process's cpuset now, which is what the kernel will grant. A
//                 taskset pin from whoever launched the app is not a bound and is not part of it. Nothing
//                 outside it is ever seen, so nothing outside it is ever chosen.
//   class         processors of about the same speed, derived from their capacities (DeriveClasses).
//   hot thread    EE, GS front, GS back, VU1, IOP: the threads that run all frame. The IOP thread
//                 never sleeps while it waits for the EE, so it is always counted as busy.
//   helper thread audio callback, compile workers, cache writer: placed off the hot threads' cores.
//   demand        per thread, the seconds of work in a frame with spinning taken out, in seconds on
//                 the fastest class of the allowed set.

#pragma once

#include "common/Pcsx2Types.h"

#include <array>
#include <cstddef>
#include <optional>
#include <vector>

namespace Placement
{
	enum class Thread : u8
	{
		EE,
		GSFront,
		GSBack,
		VU1,
		IOP,
	};
	inline constexpr size_t kThreadCount = 5;

	/// Wait sites grouped by who waits for what. Each group spins or sleeps on its own. The EE's waits
	/// on the IOP are not here: they never sleep by design, which is why the IOP thread counts as busy.
	enum class WaitGroup : u8
	{
		EEOnGS, // the EE waiting for the GS thread to drain or make room
		GSForWork, // the GS front thread waiting for packets, and for VU1's XGKICK
		VU1ForWork, // the VU1 thread waiting for work
		GSBack, // the GS back thread waiting for work and for queue space
		FrameLimiter, // the EE thread waiting out the rest of the frame at full speed
	};
	inline constexpr size_t kWaitGroupCount = 5;

	enum class Wait : u8
	{
		Spin,
		Sleep,
	};

	struct Processor
	{
		u32 id = 0; // the OS's number; the mask bit. Ids of 64 and above are not used.
		u32 capacity = 0; // cpu_capacity or any reading proportional to speed; only ratios matter
	};

	/// The processors the kernel will grant the process now (its cpuset), each with its capacity.
	struct HostView
	{
		std::vector<Processor> processors;
	};

	/// A processor joins a class when its capacity is at least this fraction of the class's fastest
	/// member. The same cut as today's performance tier ("within 25% of the fastest"), applied again
	/// to what is left, so a 1+3+4 part gives two classes (the prime with the three big cores, then
	/// the little ones) and a part whose cores are alike gives one.
	inline constexpr double kClassRatio = 0.75;

	struct ProcessorClass
	{
		u64 mask = 0;
		u32 count = 0;
		double speed = 0; // the class's fastest capacity over the fastest allowed capacity: 1.0 for the first class
	};

	/// The classes of the allowed set, fastest first. When no allowed processor has a reading the cores cannot be
	/// told apart and they form one class. When some do, a processor without a reading is in no class and is never
	/// used. Empty only for an empty allowed set.
	std::vector<ProcessorClass> DeriveClasses(const HostView& host);

	enum class Regime : u8
	{
		BelowFullSpeed,
		FullSpeedWithHeadroom,
	};

	struct ThreadDemand
	{
		/// Seconds of work per frame with spinning removed, in seconds on the fastest allowed class. For the
		/// IOP and VU1 this is their work wherever it ran: when the plan it was measured under had no IOP or
		/// VU1 thread, it is the time the EE thread spent running them, and the EE's own figure excludes it.
		/// For the GS back thread it is 0 when the plan had no split.
		double work = 0;
		/// Seconds per frame the thread was ready to run and had no processor.
		double ready = 0;
		/// False for the IOP or VU1 while it runs on the EE thread and its cost has never been measured on a thread of
		/// its own: `work` is then 0 and the work is in the EE's figure, so giving it a thread only ties.
		bool known = true;
	};

	/// What the game needs, measured over a window under `measured_on` (RankPlans' `current`).
	struct Demand
	{
		std::array<ThreadDemand, kThreadCount> threads{}; // indexed by Thread
		/// Fraction of the frame the EE spent waiting on each of these threads.
		double ee_wait_share_gs = 0;
		double ee_wait_share_vu1 = 0;
		double ee_wait_share_iop = 0;
		double frame_seconds = 0; // the frame time observed in the window
		double budget_seconds = 0; // the frame the game has to make (1/59.94 s, 1/50 s)
		Regime regime = Regime::BelowFullSpeed;

		ThreadDemand& operator[](Thread t) { return threads[static_cast<size_t>(t)]; }
		const ThreadDemand& operator[](Thread t) const { return threads[static_cast<size_t>(t)]; }
	};

	/// What the game database, the renderer or a "may use" switch allows for one structural choice.
	enum class Choice : u8
	{
		Free,
		On,
		Off,
	};

	struct Limits
	{
		Choice iop_thread = Choice::Free;
		Choice gs_split = Choice::Free;
		Choice vu1_thread = Choice::Free;
	};

	struct Plan
	{
		/// Per thread (indexed by Thread), the processors it may run on: always a whole class or a union of
		/// classes, never a single processor unless the allowed set is one processor. 0 for a thread the plan
		/// does not have (GS back without the split, VU1 or IOP on the EE thread).
		std::array<u64, kThreadCount> masks{};
		bool iop_thread = false;
		bool gs_split = false;
		bool vu1_thread = false;
		/// Audio callback, compile workers, cache writer.
		u64 helper_mask = 0;
		/// Indexed by WaitGroup. A group whose thread the plan does not have is Spin.
		std::array<Wait, kWaitGroupCount> waits{};

		u64 Mask(Thread t) const { return masks[static_cast<size_t>(t)]; }
		Wait WaitOf(WaitGroup g) const { return waits[static_cast<size_t>(g)]; }
		bool Has(Thread t) const { return Mask(t) != 0; }

		bool operator==(const Plan&) const = default;
	};

	struct Score
	{
		double frame_seconds = 0; // predicted frame time
		double cpu_seconds = 0; // predicted processor time per frame, spinning included
	};

	struct Candidate
	{
		Plan plan;
		/// Absent when there was no demand to score with.
		std::optional<Score> score;
	};

	/// The plan for a game with no measurements yet: EE and GS on the fastest classes (the fewest of them that
	/// hold two processors), the VU1 thread beside them wherever the allowed set has two processors, the IOP on its
	/// own thread only where the hot threads outnumber those fast processors and a slower class of two or more is
	/// free for it, the GS split only where forced, every wait spinning. Helpers go where the hot threads are not.
	///
	/// The IOP rule is today's measured default in other words. Where the EE thread has a fast processor to itself
	/// the IOP's work runs at full speed on it, and an IOP thread on a slow core never beat that (SD865, lags up
	/// to 196608 cycles). Where EE, GS and VU1 already share too few fast processors, moving the IOP's work to an
	/// idle slow core gained 3 to 15% (MQ65 with two fast cores online).
	Plan StandingLayout(const HostView& host, const Limits& limits);

	/// Every rule a plan must keep, independent of demand: masks inside the allowed set and made of whole
	/// classes, the limits kept, no thread on the EE thread's single processor, waits of absent threads at Spin.
	bool IsValid(const Plan& plan, const HostView& host, const Limits& limits);

	/// The valid plans, best first.
	///
	/// Without demand the standing layout comes first and the rest follow by how little they change from it.
	/// With demand each plan is scored (PlacementScore.h). Below full speed: lower predicted frame time first,
	/// and every wait spins. At full speed with headroom: plans predicted to make the frame first, then plans that
	/// keep the IOP thread, GS split and VU1 thread of `current`, then lower processor time; only here do plans with
	/// sleeping waits appear. Processor time is saved only through masks and waits, never by a structural change.
	/// Ties go to the plan with fewer structural changes (IOP thread, GS split, VU1 thread) from `current`, then
	/// fewer threads whose mask spans classes, then fewer mask changes, then fewer wait changes.
	///
	/// `current` is the plan in effect, which the demand was measured under; absent, the standing layout.
	/// A choice forced On that no valid plan can hold (an IOP thread when the allowed set is one processor) is
	/// treated as Off.
	std::vector<Candidate> RankPlans(const HostView& host, const std::optional<Demand>& demand, const Limits& limits,
		const std::optional<Plan>& current);
} // namespace Placement
