// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The placement a game keeps, in a file of its own per game: placement/<serial>_<CRC>.ini in the cache folder, beside
// the other per-game data the emulator makes for itself (the GS pipeline packs). It is not in the game's settings file,
// which holds the player's choices and which the settings screens save whole from their own copy, delete, and export.
// Only this store reads and writes it, under its own lock. One record per processor layout, so a cache folder copied to
// another device, or the same device with a different set of processors allowed (the Duo's five of eight), starts from
// that layout's own plan or from none:
//
//   [Placement]
//   Placement.1024x4_611x4 = iop=0 split=0 vu1=1 ee=1 gs=1 gsback=0 vu1m=1 iopm=0 helpers=2 waits=ssssss
//   PlacementRejected.1024x4_611x4.0 = iop=1 split=0 vu1=1 ee=1 gs=1 gsback=0 vu1m=1 iopm=2 helpers=2 waits=ssssss
//   PlacementSleep.1024x4_611x4 = ssssSs:2/900/0/0,310,655 sSssss:0/12/3/0,0,0:off
//
// PlacementSleep.<layout> is the game's late frames on that layout, carried across boots (PlacementController::SleepCounts):
// for each set of sleeping waits tried, its waits in WaitGroup order, its windows with a late frame its waits overslept
// enough to have made / its windows / its looks that missed their saving / its window count at each of its last three
// such late frames, and its verdict where it has one (off: no plan with all of those groups asleep is tried or kept, and a
// kept plan that has them is read with them spinning). A line of an earlier form, which began with the windows with every
// wait spinning and counted late frames by another rule, does not read and is replaced at the next write. The PlacementSpinLate, PlacementSleepProbe, PlacementSleepOff and PlacementSleepStays lines of earlier test
// builds are not read, nor is a PlacementNoVerdict line.
//
// PlacementForced.<layout>.<iop><split><vu1> is the plan kept while some of the three threads were forced: each is 1
// (forced on), 0 (forced off) or x (free). It applies only while the same threads are forced the same way:
//
//   PlacementForced.1024x4_611x4.xx0 = iop=0 split=1 vu1=0 ee=1 gs=1 gsback=1 vu1m=0 iopm=0 helpers=2 waits=ssssss
//
// PlacementUndecided.<layout>.<iop|split|vu1> = <sessions>/<looks>/<sum of their gains, %> from <iop><split><vu1> is a
// switch that came to no verdict in that many earlier sessions, tried from that structure: "2/3/9.75 from 001". Its
// looks decide it after the second such session (PlacementController).
//
// PlacementIopWork.<layout> = 2.80 is written with a plan the full-speed trial kept with the IOP thread off: the IOP's
// work its looks measured with the thread on, ms a frame on the fastest class. The guard that turns the thread back on
// acts only within that much of the frame (PlacementController::GuardIopOff); without the line it never acts.
//
// The key names the layout: the capacities of the cpuset's processors, largest first, as capacity x count. A mask
// is written by class, as a bitset of class indices (bit 0 the fastest class of that layout), never by processor
// number, so the record survives a different numbering of the same layout. Wait groups are s (spin) or S (sleep) in
// WaitGroup order; a record of five letters is from before the IOP thread's group and reads it as spin. A kept plan
// is read with the standing masks of its structure (StandingMasks); a loss whose masks are not those was a trial of
// where threads run, which nothing makes now, and is not read: kept, it would refuse its whole structure.
//
// Reading or writing it never touches a setting the recompilers or the renderer watch. "Reset auto-tune for this game"
// deletes the file (AutoTune::ResetForGame). Placement lines earlier builds wrote into a game's settings file, in its
// [AutoTune] section, are not read.

#pragma once

#include "Placement/Placement.h"
#include "Placement/PlacementController.h"

#include <functional>
#include <optional>
#include <string>
#include <vector>

class SettingsInterface;

namespace Placement
{
	/// The section of the record file the lines are in.
	inline constexpr const char* kRecordSection = "Placement";

	/// The file the record of the game `serial`/`crc` is kept in.
	std::string RecordFilePath(const std::string& serial, u32 crc);
	/// Calls `read` with the file's lines, under the store's lock; with none when there is no file. Any thread.
	void ReadRecordFile(const std::string& path, const std::function<void(const SettingsInterface&)>& read);
	/// Deletes the file. Whether there was one. Any thread.
	bool DeleteRecordFile(const std::string& path);

	/// The record's writes are queued and done later on a thread that may wait on the file system, so the CPU thread
	/// never does: the sampler thread does them once a window, and ThreadObserver::Stop the rest after it.
	///
	/// Queues an edit of the file: at the flush it is loaded (an empty one when there is none), edited and saved. `edit`
	/// runs on the flushing thread, so it holds copies, not references. Any thread.
	void QueueRecordEdit(std::string path, std::function<void(SettingsInterface&)> edit);
	/// Queues the deletion of the file, after the writes queued before it. Any thread.
	void QueueRecordDelete(std::string path);
	/// Does the queued writes in order, one load and save for a run of edits of one file. Logs a file it cannot save.
	void FlushRecordWrites();

	/// The layout's name in the record: "1024x4_611x4". Processors without a capacity reading count as 0.
	std::string LayoutSignature(const HostView& host);

	std::string EncodePlan(const Plan& plan, const std::vector<ProcessorClass>& classes);
	/// Empty when the text does not parse or names a class the layout does not have.
	std::optional<Plan> DecodePlan(const std::string& text, const std::vector<ProcessorClass>& classes);

	/// A plan kept while `limits` forced one or more threads.
	struct ForcedPlan
	{
		Limits limits;
		Plan plan;
	};

	struct StoredRecord
	{
		/// Auto's plan.
		std::optional<Plan> kept;
		/// One for each set of forced threads a plan was kept under.
		std::vector<ForcedPlan> kept_forced;
		std::vector<Plan> rejected;
		SleepCounts sleeps;
		/// Switches that came to no verdict in earlier sessions.
		std::vector<UndecidedSwitch> undecided;
		/// The IOP's work per frame stored with a kept IOP-off, seconds (ControllerAction::iop_work).
		std::optional<double> iop_work;
	};

	StoredRecord ReadStoredRecord(const SettingsInterface& si, const std::string& signature, const std::vector<ProcessorClass>& classes);
	/// The record's plan that applies while `limits` hold: the one kept under the same forced threads, else Auto's. Empty
	/// when it has neither, or they do not allow it (PlanAllowedBy).
	std::optional<Plan> StoredPlanFor(const StoredRecord& record, const Limits& limits, const std::vector<ProcessorClass>& classes);
	/// Writes the record's kept plans, and the IOP's work kept with Auto's.
	void WriteKeptPlans(SettingsInterface& si, const std::string& signature, const std::vector<ProcessorClass>& classes, const StoredRecord& record);
	/// With `iop_work`, the PlacementIopWork line too.
	void WriteKeptPlan(SettingsInterface& si, const std::string& signature, const std::vector<ProcessorClass>& classes, const Plan& plan,
		std::optional<double> iop_work = {});
	/// Writes the layout's sleep counts, replacing what it held.
	void WriteSleepCounts(SettingsInterface& si, const std::string& signature, const SleepCounts& counts);
	/// Writes the switch's line, replacing the one for the same thread.
	void WriteUndecided(SettingsInterface& si, const std::string& signature, const UndecidedSwitch& entry);
	void RemoveUndecided(SettingsInterface& si, const std::string& signature, Thread thread);
	/// Idempotent.
	void AddRejectedPlan(SettingsInterface& si, const std::string& signature, const std::vector<ProcessorClass>& classes, const Plan& plan);
	/// Removes the loss that reads back as `plan` with its standing masks and no prime; nothing when there is none.
	void RemoveRejectedPlan(SettingsInterface& si, const std::string& signature, const std::vector<ProcessorClass>& classes, const Plan& plan);

	/// One line per layout with a kept plan, for the per-game auto-tune list: the structure, in words.
	std::vector<std::string> DescribeStoredPlans(const SettingsInterface& si);
} // namespace Placement
