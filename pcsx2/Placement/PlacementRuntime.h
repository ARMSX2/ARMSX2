// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Ties the placement controller (PlacementController.h) to the running VM, whether auto-tune is on or off. It
// changes no setting the player can see.
//
//   ResolveStructure  at every settings load, after the game database: decides the IOP thread, the GS split and the
//                     VU1 thread in the configuration the VM runs with (never in a settings file), from the stored
//                     plan or the controller's choice, inside what is allowed. With nothing stored and nothing tried
//                     a thread under Auto starts as the host's default.
//   OnVSync           once a window: builds the demand and the window, runs the controller, carries out its action.
//                     A mask change is applied at once; a structural one through a settings apply, which takes the
//                     same road a settings change by the player takes (recompiler reset, IOP thread start or stop,
//                     renderer reopen).
//
// Who decides each of the three threads (DecideThread), strongest first: something that makes the thread impossible here
// (not ARM64, PS1 mode, a renderer or download mode that cannot split, too few processors) forces it off; then the
// player's choice for the game; then the player's global choice; then a game database entry that forces it (mtvu, and
// iopThread: 0); then Auto, where the controller chooses. The database's iopThread: 1 and backThread: 1 are hints
// (ReadGameDbStructure): the structural change the controller tries first when the game is below full speed; nothing
// is turned on at boot for one. A forced thread is never the subject of a trial, and a stored plan that disagrees with
// a forced thread is not applied (the record is kept; it applies again under Auto).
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
		/// The game's settings file; empty where it has no key, and the global choice then applies.
		std::optional<ThreadSetting> game;
		/// The base settings; empty is Auto.
		std::optional<ThreadSetting> global;
		/// A database entry that forces the thread on or off.
		std::optional<bool> database;
		/// The database hints that the thread helps this game.
		bool hint = false;
		/// What the thread starts as under Auto with nothing stored: the host's default.
		bool host_default = false;
		/// No controller runs (a GS dump replay), so under Auto a hint starts the thread on.
		bool hint_starts_on = false;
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

	/// The plan's three threads are each what the limits allow.
	bool PlanAllowedBy(const Plan& plan, const Limits& limits);

	/// What a game's database entry says about the structure. A value it forces: mtvu either way, iopThread: 0. What it
	/// hints at: iopThread: 1, and backThread: 1 on a host that can split (`can_split`); a hint is tried first when the
	/// game runs below full speed and turns nothing on at boot. Empty for a game with no entry.
	struct GameDbStructure
	{
		std::optional<bool> iop_thread;
		std::optional<bool> vu1_thread;
		StructureHints hints;
	};
	GameDbStructure ReadGameDbStructure(const GameDatabaseSchema::GameEntry* game, bool can_split);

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

	/// "Reset auto-tune for this game" removed the record: the stored plan and what the controller learned go.
	void ForgetStoredRecord();

	/// The debug socket: hold freezes the controller (a trial in flight is undone), run lets it go. Any thread.
	void SetDebugHold(bool hold);
	/// The controller's state, the plan in effect and the stored record, as one JSON object. Any thread.
	std::string DescribeControllerJson();
} // namespace Placement
