// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Where the emulation threads run and how many of them there are, chosen as one pure function of three
// things: the processors this process may use now, what each thread of the running game needs, and what
// the game database or the renderer rules out. No I/O, no clock, no globals, so a test describes a device
// and a game and checks the answer.
//
// The answer is a ranked list of plans, best first. The ranking only orders what to try; whoever
// applies a plan keeps it or undoes it on what the device then measures. A plan's masks follow from its
// structure (StandingMasks): what is ranked is the structure, never where a thread runs. Trials that moved
// threads between classes won nothing anywhere they were measured and lost every time on the RG 55G1, at
// 48 to 70% more processor time.
//
// Terms used below:
//   allowed set   the processors of the process's cpuset now, which is what the kernel will grant. A
//                 taskset pin from whoever launched the app is not a bound and is not part of it. Nothing
//                 outside it is ever seen, so nothing outside it is ever chosen.
//   class         processors of about the same speed, derived from their capacities (DeriveClasses).
//   hot thread    EE, GS front, GS back, VU1, IOP: the threads that run all frame. The IOP thread
//                 is counted as busy while its idle watch spins (WaitGroup::IOPForWork).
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
	/// on the IOP are not here: they never sleep by design.
	enum class WaitGroup : u8
	{
		EEOnGS, // the EE waiting for the GS thread to answer a read of GS memory
		GSForWork, // the GS front thread waiting for packets, and for VU1's XGKICK
		VU1ForWork, // the VU1 thread waiting for work
		GSBack, // the GS back thread waiting for work and for queue space
		FrameLimiter, // the EE thread waiting out the rest of the frame at full speed
		IOPForWork, // the IOP thread, idle, watching for the EE to give it work
	};
	inline constexpr size_t kWaitGroupCount = 6;

	enum class Wait : u8
	{
		Spin,
		Sleep,
	};

	/// How late a wait group's sleeping waits ran again over a window, ms (WaitPolicy.h, NoteOversleep): in all, and the
	/// largest single one.
	struct Oversleep
	{
		double total_ms = 0;
		double largest_ms = 0;
	};

	/// A wait group's waits over a window (WaitPolicy.h, NoteCaught and NoteOversleep): those whose spin found their work
	/// before they slept, and those that slept because the group sleeps.
	struct WaitCounts
	{
		u64 caught = 0;
		u64 slept = 0;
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
		/// Seconds per frame the thread spun, by wait group (WaitGroup order), the last entry in no group. 0 for a thread
		/// the plan it was measured under did not have.
		std::array<double, kWaitGroupCount + 1> spin{};
	};

	/// What the game needs, measured over a window under the plan in effect (RankSwitches' `current`).
	struct Demand
	{
		std::array<ThreadDemand, kThreadCount> threads{}; // indexed by Thread
		/// Fraction of the frame the EE spent waiting on each of these threads.
		double ee_wait_share_gs = 0;
		double ee_wait_share_vu1 = 0;
		double ee_wait_share_iop = 0;
		/// Whether the three shares were measured in the window. Without them the prime arbiter has nothing to check a
		/// thread's work lead against, and the window does not count toward a move.
		bool ee_waits_measured = true;
		double frame_seconds = 0; // the frame time observed in the window
		double budget_seconds = 0; // the frame the game has to make (1/59.94 s, 1/50 s)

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

		bool operator==(const Limits&) const = default;
	};

	struct Plan
	{
		/// Per thread (indexed by Thread), the class or union of classes it may run on, never a single processor
		/// unless the allowed set is one processor. 0 for a thread the plan does not have (GS back without the split,
		/// VU1 or IOP on the EE thread). The prime processor (below) is taken out of these when the plan has one:
		/// ProcessorMasks gives what each thread is actually allowed.
		std::array<u64, kThreadCount> masks{};
		bool iop_thread = false;
		bool gs_split = false;
		bool vu1_thread = false;
		/// Audio callback, compile workers, cache writer.
		u64 helper_mask = 0;
		/// Indexed by WaitGroup. A group whose thread the plan does not have is Spin.
		std::array<Wait, kWaitGroupCount> waits{};
		/// The prime processor (PrimeOf), given alone to `prime_owner`, the one single-processor mask a plan may have;
		/// every other thread is kept off it. 0: no prime. Whether a plan has one is a rule (FitPrime), not a choice
		/// the ranking makes.
		u64 prime = 0;
		Thread prime_owner = Thread::EE;

		u64 Mask(Thread t) const { return masks[static_cast<size_t>(t)]; }
		Wait WaitOf(WaitGroup g) const { return waits[static_cast<size_t>(g)]; }
		bool Has(Thread t) const { return Mask(t) != 0; }

		bool operator==(const Plan&) const = default;
	};

	struct Score
	{
		double frame_seconds = 0; // predicted frame time
	};

	struct Candidate
	{
		Plan plan;
		Score score;
	};

	/// A processor is the prime when it is the only one at the top capacity of the fastest class, the class has three
	/// or more processors, and the prime is at least this much faster than the next of them: the SD865 (1024 against
	/// 871) and the Duo with all eight allowed (1024 against 878). A Dimensity 8300 (1024 against 996) and the Duo's
	/// foreground cpuset (cpu3-6, four alike) have none.
	inline constexpr double kPrimeCoreRatio = 1.10;

	struct PrimeSplit
	{
		u64 prime = 0; ///< one bit; 0 when the allowed set has no prime
		u64 rest = 0; ///< the fastest class without the prime
		double rest_speed = 0; ///< the next capacity of the class over the prime's
	};
	PrimeSplit PrimeOf(const HostView& host);

	/// The threads that may own the prime: the ones the frame can wait on.
	bool IsPrimeContender(Thread t);

	/// Whether `plan` gives the prime to a thread. With the fastest class exactly as full of hot threads as it has processors
	/// (four on the SD865's four big cores: the GS split on), the kernel does not keep the busiest thread on the
	/// prime; it trades it among them about a hundred times a second, and Spider-Man 3 then loses 16 to 21% of its
	/// headroom. With fewer, the kernel's own balancing already puts the busiest thread there and pinning one cost
	/// frame rate (EE on the prime without the split: -10.5% God of War II, -21.5% Ratchet & Clank UYA uncapped).
	///
	/// With the GS split it applies wherever the class holds the frame threads, fewer than its processors included. On
	/// the Duo with all eight cores (four frame threads on five fast ones) the kernel gave cpu7 mostly to the EE; the back
	/// thread, the standing owner, alone on it ran Spider-Man 3 2.3 to 2.4% faster with the limiter off. Which thread
	/// owns it stays the arbiter's to decide (PlacementController): on the SD865 with the split, Ratchet & Clank UYA ran
	/// at 146 to 148 fps uncapped with the EE on the prime, where the arbiter puts it, and 128 with the back thread there.
	bool PrimeApplies(const Plan& plan, const PrimeSplit& split);

	/// `plan` with its prime set or cleared by the rule above. The owner is the plan's own if it may own the prime,
	/// else `owner`, else the standing choice: the GS back thread when the split is on (the GS-limited scenes the split
	/// is for), the EE otherwise.
	Plan FitPrime(Plan plan, const PrimeSplit& split, std::optional<Thread> owner = std::nullopt);

	/// What each thread may run on under `plan`, indexed by Thread: its mask, with the prime taken out, and the prime
	/// alone for its owner. 0 for a thread the plan does not have.
	std::array<u64, kThreadCount> ProcessorMasks(const Plan& plan);

	/// Each contender's work per frame from `demand` (measured under `plan`), in seconds on the prime: the owner ran
	/// there, every other thread on the rest of the class at rest_speed. 0 for a thread that cannot own the prime.
	std::array<double, kThreadCount> PrimeWork(const Plan& plan, const Demand& demand, const PrimeSplit& split);

	/// The plan for a game with no measurements yet: EE and GS on the fastest classes (the fewest of them that
	/// hold two processors), the VU1 thread beside them wherever the allowed set has two processors, the IOP thread and
	/// the GS split only where forced, every wait spinning. An IOP thread goes beside the others where the fastest classes have a
	/// processor no other frame thread needs, else on the slower classes where they hold two processors or more, else
	/// beside the others. Where the threads for the fastest classes outnumber their
	/// processors (EE, GS and VU1 on the RG 55G1's two A78s) they get the whole allowed set instead; with the GS split
	/// that happens only by the player's On (PlanAllowedBy). Helpers go where the hot threads are not; where every class
	/// holds one, on the slower classes (with the IOP thread), and on the whole set only where there is one class.
	///
	/// The IOP thread starts off on every layout, two fast cores included: on the RG 55G1 it cost 34 to 37% more CPU per
	/// frame for under 1% frame rate. The placement controller turns it on below full speed when the EE is saturated.
	Plan StandingLayout(const HostView& host, const Limits& limits);

	/// `plan` with the masks and the helpers' mask the standing layout gives its structure on `classes`, and no prime:
	/// every plan the planner offers has them. A stored plan is read through this.
	Plan StandingMasks(const Plan& plan, const std::vector<ProcessorClass>& classes);

	/// Whether `plan`'s structure is one `limits` allow on the processors of `classes`: each thread forced On or Off as
	/// forced, and under Auto no GS split where its frame threads (EE, GS front, GS back, and VU1 where the plan has its
	/// thread) outnumber the processors of the fastest classes the standing layout gives them (the fewest that hold two
	/// processors). There they would run on the whole allowed set, the overflow on the slow classes: on the RG 55G1 (two
	/// A78s, six A55s) the split ran Sly 3 at 71 to 78% speed against 97 to 98% on four first boots, and God of War II
	/// measured +0.5% and -0.9%. The player's On still turns the split on. The one check of a plan's structure: a trial
	/// (RankSwitches) and the plans offered (RankPlans) keep it through IsValid, and a stored plan that fails it is not
	/// applied (PlacementRuntime).
	bool PlanAllowedBy(const Plan& plan, const Limits& limits, const std::vector<ProcessorClass>& classes);

	/// Every rule a plan must keep, independent of demand: masks inside the allowed set and made of whole
	/// classes, the limits kept (PlanAllowedBy), no thread on the EE thread's single processor, waits of absent threads at
	/// Spin, and a prime only where the rule gives one, owned by a contender the plan has.
	bool IsValid(const Plan& plan, const HostView& host, const Limits& limits);

	/// The valid plans, the standing layout first and the rest by how few structural changes (IOP thread, GS split, VU1
	/// thread) they make from it. Every wait spins in all of them, and every plan has the standing masks of its structure
	/// (StandingMasks) and the prime the rule gives it (FitPrime), owned by `current`'s owner where it has one: which thread
	/// owns the prime is the placement controller's arbiter's to change, from the work it measures. `current` is the plan
	/// in effect. A choice forced On that no valid plan can hold (an IOP thread when the allowed set is one processor) is
	/// treated as Off.
	std::vector<Plan> RankPlans(const HostView& host, const Limits& limits, const std::optional<Plan>& current);

	/// The plans one structural switch (the IOP thread or the VU1 thread turned on, the GS split turned on or off, and with
	/// `iop_off` the IOP thread turned off) away from `current`, the plan the demand was measured under, lower predicted
	/// frame time first. Each is `current` with one thread added or removed: every thread that exists in both keeps its
	/// waits, a removed thread's work goes where the model puts it, and every thread gets the standing mask of the new
	/// structure, where it keeps the rules (IsValid, and a frame's threads where one processor carries them). The helper mask and the prime follow. At most one plan
	/// per switch. Under Auto the split is no switch where its frame threads outnumber the fast processors (PlanAllowedBy).
	std::vector<Candidate> RankSwitches(const HostView& host, const Demand& demand, const Limits& limits, const Plan& current, bool iop_off = false);
} // namespace Placement
