// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Ties the placement controller (PlacementController.h) to the running VM, whether auto-tune is on or off. It
// changes no setting the player can see.
//
//   ResolveStructure  at every settings load, after the game database: decides the IOP thread, the GS split and the
//                     VU1 thread in the configuration the VM runs with (never in a settings file), from the stored
//                     plan or the controller's choice, inside what is allowed. With nothing stored and nothing tried
//                     the VU1 thread under Auto starts as the host's default; the IOP thread and the split start off.
//   OnVSync           once a window: builds the demand and the window, runs the controller, carries out its action.
//                     A wait or prime change is applied at once; a structural one through a settings apply, which takes the
//                     same road a settings change by the player takes (recompiler reset, IOP thread start or stop,
//                     renderer reopen).
//
// Who decides each of the three threads (DecideThread), strongest first: something that makes the thread impossible
// here (not ARM64, PS1 mode, a renderer or download mode that cannot split, too few processors) forces it off; then the
// player's On or Off for the game; then a game database entry that turns the thread off, which is there for correctness
// (mtvu: 0, iopThread: 0); then the player's global On or Off; then Auto, where the controller chooses by measurement.
// Auto starts from the host's default, or on where a database entry turns the thread on, which is there for speed
// (iopThread: 1: the game starts with the thread on without waiting for the controller, which is free from there). At
// full speed with headroom the controller tries that thread off, judged on processor time per frame (the free stage,
// PlacementController.h): on the SD865 God of War II and Shadow of the Colossus run at full speed and it cost them 3.8 and
// 5.2 ms of CPU per frame. Kept off, the game's stored plan for the layout has it off; if the game later falls below full
// speed with the EE saturated, or the EE's serial path (its work and its waits on the other threads) is over the frame,
// the IOP rule turns it back on and it is never tried off again there. A game's own Auto stands over the global choice
// but not over the database. The database's backThread is not read. A forced thread is never the subject of a trial,
// and a stored plan that disagrees with a forced thread is not applied (the record is kept; it applies again under
// Auto). A plan kept while a thread is forced is stored twice: as Auto's plan, with that thread as the record had it
// (PlanToStore), and as it was measured, for the next time the same threads are forced the same way (PlacementForced,
// PlacementStore.h). When the player changes what is forced during a game, the stored plan for the new choice takes
// the place of the one in effect. Auto never runs the split where its frame threads outnumber the fast processors (the
// RG 55G1's two A78s; Placement.h, PlanAllowedBy): it is never tried there, and a stored plan with it on is kept in
// the record and not applied, as against a forced thread. The player's On runs it anywhere.
//
// One tuner at a time: while auto-tune or the EE rate governor is measuring, or the debug socket says hold, the
// controller holds; while the controller has a trial in flight, auto-tune treats its windows as unusable. A plan
// change is a disturbance to both.
//
// CPU thread, except where it says otherwise.

#pragma once

#include "Placement/Placement.h"
#include "Placement/PlacementController.h"

#include "Config.h"

#include <optional>
#include <string>

struct Pcsx2Config;
namespace GameDatabaseSchema
{
	struct GameEntry;
}

namespace Placement
{
	struct StoredRecord;

	/// Who decided one of the three threads.
	enum class ChoiceSource : u8
	{
		Impossible, // this host, VM or renderer cannot have it: off
		PlayerGame, // the player's choice in the game's settings
		PlayerGlobal, // the player's global choice
		Database, // a game database entry that forces it
		Chosen, // Auto: the thread placement chooses
	};
	const char* ChoiceSourceText(ChoiceSource source);

	struct ThreadChoiceInputs
	{
		bool impossible = false;
		/// The game's settings file; empty where it has no key.
		std::optional<ThreadSetting> game;
		/// The base settings; empty is Auto.
		std::optional<ThreadSetting> global;
		/// A database entry that forces the thread on or off.
		std::optional<bool> database;
		/// What the thread starts as under Auto with nothing stored: the host's default. Only the VU1 thread has one.
		bool host_default = false;
	};

	struct ThreadDecision
	{
		/// On and Off are forced: the controller never switches the thread. Free is Auto.
		Choice limit = Choice::Free;
		/// The value the VM starts with where no stored plan applies.
		bool start = false;
		ChoiceSource source = ChoiceSource::Chosen;
		/// The player's choice is not what the database entry would force.
		bool over_database = false;
	};

	/// The precedence for one thread, as the comment at the top of this file gives it.
	ThreadDecision DecideThread(const ThreadChoiceInputs& in);

	/// The three decisions in effect, for the placement's log line and problem reports: "IOP thread on (player, this
	/// game), GS split auto (chosen), VU1 thread on (game database)".
	struct ThreadDecisions
	{
		ThreadDecision iop;
		ThreadDecision split;
		ThreadDecision vu1;
	};
	std::string DescribeDecisions(const ThreadDecisions& d);

	/// What a Keep stores as the game's plan for its layout, which applies under Auto: `kept`, except that each thread
	/// whose choice is forced (On or Off in `limits`) is as `earlier` has it, the record's plan or, where the record has
	/// none, the structure Auto starts from. A forced choice is the player's or the database's, not a measurement. The
	/// masks are the standing ones of the structure stored (StandingMasks) and a thread it leaves out has its waits
	/// spinning.
	Plan PlanToStore(const Plan& kept, const Limits& limits, const Plan& earlier, const std::vector<ProcessorClass>& classes);

	/// Takes `plan`, kept while `limits` held, into the record: as Auto's plan (PlanToStore; `auto_start` is the structure
	/// Auto starts from) and, where `limits` force a thread, as the plan for those limits.
	void RememberKept(StoredRecord& record, const Plan& plan, const Limits& limits, const Plan& auto_start, const std::vector<ProcessorClass>& classes);

	/// What a game's database entry says: mtvu and iopThread, either way (an entry that turns a thread off forces it; one
	/// that turns it on is Auto's start). backThread is not read: the controller turns the split on by measurement. Empty
	/// for a game with no entry.
	struct GameDbStructure
	{
		std::optional<bool> iop_thread;
		std::optional<bool> vu1_thread;
	};
	GameDbStructure ReadGameDbStructure(const GameDatabaseSchema::GameEntry* game);

	/// At every settings load, after the game database, with the settings lock held. Sets the three threads in
	/// `config` (Speedhacks.vuThread, Speedhacks.iopThread, GS.BackThread) from the loaded choices.
	void ResolveStructure(Pcsx2Config& config);

	void OnVMStarted();
	void OnVMShutdown();
	/// A state load, a reset or an ELF change.
	void OnSceneChanged();
	/// VMManager::ApplySettings() finished; the controller's own applies are told apart from the rest.
	void OnSettingsApplied();
	void OnVSync();

	/// A placement trial is in flight. Auto-tune holds its own measurements meanwhile.
	bool ControllerBusy();

	/// The placement controller goes first (PlacementController::HasTurn): the EE governor lowers nothing and auto-tune
	/// starts no lever trial meanwhile. CPU thread.
	bool HasTurn();

	/// The placement controller has nothing left the EE governor must wait for (PlacementController::DoneTrying), or is
	/// not running. CPU thread.
	bool DoneTrying();

	/// "Reset auto-tune for this game" removed the record: the stored plan and what the controller learned go, and the
	/// record file is deleted again behind the writes queued before (QueueRecordDelete). CPU thread.
	void ForgetStoredRecord();

	/// The debug socket: hold freezes the controller (a trial in flight is undone), run lets it go, and so does the end of
	/// the VM. Any thread.
	void SetDebugHold(bool hold);
	/// The controller's state, the plan in effect and the stored record, as one JSON object. Any thread.
	std::string DescribeControllerJson();

#ifdef PCSX2_RECOMPILER_TESTS
	/// Tests only: puts `plan` in effect as the start of a trial does.
	void ApplyPlanForTests(const Plan& plan);
#endif
} // namespace Placement
