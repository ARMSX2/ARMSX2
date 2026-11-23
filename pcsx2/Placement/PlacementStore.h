// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The placement a game keeps, stored in the game's own settings file next to auto-tune's record, in its
// `[AutoTune]` section. One record per processor layout, so a settings folder copied to another device, or the
// same device with a different set of processors allowed (the Duo's five of eight), starts from that layout's own
// plan or from none:
//
//   [AutoTune]
//   Version = 3
//   Placement.1024x4_611x4 = iop=0 split=0 vu1=1 ee=1 gs=1 gsback=0 vu1m=1 iopm=0 helpers=2 waits=ssssss
//   PlacementRejected.1024x4_611x4.0 = iop=1 split=0 vu1=1 ee=1 gs=1 gsback=0 vu1m=1 iopm=2 helpers=2 waits=ssssss
//   PlacementSpinLate.1024x4_611x4 = 6/63
//
// PlacementSpinLate is the game's own late-frame rate while every wait spun (late windows / windows), stored with a
// kept sleeping wait: a later boot that starts asleep judges a late frame against it from its first window. It has its
// own key because a plan line with a field it does not know is not read.
// A PlacementNoVerdict line, which an earlier build wrote, is not read.
//
// PlacementSleepProbe.<layout> = <spin late>/<spin windows>/<asleep late>/<asleep windows> <kept|trial> <plan> is a sleeping
// wait dropped for a late frame whose verdict still waits for enough windows of spinning, with the counts so far: the next
// boot goes on counting from them (PlacementController::SleepProbeState). The verdict removes it.
//
// PlacementSleepOff.<layout> = ssssSs ... is the waits of each plan whose sleep a late-frame verdict ruled off, in
// WaitGroup order: no plan with all of an entry's groups asleep is tried or kept on that layout again
// (PlacementController::SleepVerdicts), and a kept plan that has them is read with them spinning.
// PlacementSleepStays.<layout> is the same for sleeps whose late frames the count said were the game's: a plan with no
// other group asleep is not dropped for a late frame again.
//
// PlacementUndecided.<layout>.<iop|split|vu1> = <sessions>/<looks>/<sum of their gains, %> from <iop><split><vu1> is a
// switch that came to no verdict in that many earlier sessions, tried from that structure: "2/3/9.75 from 001". Its
// looks decide it after the second such session (PlacementController).
//
// The key names the layout: the capacities of the cpuset's processors, largest first, as capacity x count. A mask
// is written by class, as a bitset of class indices (bit 0 the fastest class of that layout), never by processor
// number, so the record survives a different numbering of the same layout. Wait groups are s (spin) or S (sleep) in
// WaitGroup order; a record of five letters is from before the IOP thread's group and reads it as spin. The losses of
// a version 2 record are not read (AutoTune::kStoreVersion). A kept plan is read with the standing masks of its
// structure (StandingMasks); a loss whose masks are not those was a trial of where threads run, which nothing makes
// now, and is not read: kept, it would refuse its whole structure.
//
// Nothing here is in EmuCore: reading or writing it never touches a setting the recompilers or the renderer watch.
// "Reset auto-tune for this game" removes the whole section, these lines with it.

#pragma once

#include "Placement/Placement.h"
#include "Placement/PlacementController.h"

#include <optional>
#include <string>
#include <vector>

class SettingsInterface;

namespace Placement
{
	/// The layout's name in the record: "1024x4_611x4". Processors without a capacity reading count as 0.
	std::string LayoutSignature(const HostView& host);

	std::string EncodePlan(const Plan& plan, const std::vector<ProcessorClass>& classes);
	/// Empty when the text does not parse or names a class the layout does not have.
	std::optional<Plan> DecodePlan(const std::string& text, const std::vector<ProcessorClass>& classes);

	struct StoredRecord
	{
		std::optional<Plan> kept;
		std::vector<Plan> rejected;
		/// Late windows and windows while every wait spun.
		u32 spin_late = 0;
		u32 spin_windows = 0;
		/// Switches that came to no verdict in earlier sessions.
		std::vector<UndecidedSwitch> undecided;
		/// A dropped sleep still waiting for its verdict.
		std::optional<SleepProbeState> sleep_probe;
		SleepVerdicts sleep_verdicts;
	};

	StoredRecord ReadStoredRecord(const SettingsInterface& si, const std::string& signature, const std::vector<ProcessorClass>& classes);
	void WriteKeptPlan(SettingsInterface& si, const std::string& signature, const std::vector<ProcessorClass>& classes, const Plan& plan);
	void WriteSpinLate(SettingsInterface& si, const std::string& signature, u32 late, u32 windows);
	void WriteSleepProbe(SettingsInterface& si, const std::string& signature, const std::vector<ProcessorClass>& classes, const SleepProbeState& probe);
	void RemoveSleepProbe(SettingsInterface& si, const std::string& signature);
	/// Writes the layout's sleep verdicts, replacing what it held.
	void WriteSleepVerdicts(SettingsInterface& si, const std::string& signature, const SleepVerdicts& verdicts);
	/// Writes the switch's line, replacing the one for the same thread.
	void WriteUndecided(SettingsInterface& si, const std::string& signature, const UndecidedSwitch& entry);
	void RemoveUndecided(SettingsInterface& si, const std::string& signature, Thread thread);
	/// Idempotent.
	void AddRejectedPlan(SettingsInterface& si, const std::string& signature, const std::vector<ProcessorClass>& classes, const Plan& plan);
	/// Removes the loss that reads back as `plan`; nothing when there is none.
	void RemoveRejectedPlan(SettingsInterface& si, const std::string& signature, const std::vector<ProcessorClass>& classes, const Plan& plan);

	/// Removes every layout's stored losses (AutoTune::kStoreVersion: version 2's are not evidence).
	void DropStoredLosses(SettingsInterface& si);

	/// One line per layout with a kept plan, for the per-game auto-tune list: the structure, in words.
	std::vector<std::string> DescribeStoredPlans(const SettingsInterface& si);
} // namespace Placement
