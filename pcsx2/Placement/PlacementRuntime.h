// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Ties the placement controller (PlacementController.h) to the running VM, whether auto-tune is on or off. It
// changes no setting the player can see.
//
//   ResolveStructure  at every settings load, after the game database: decides the IOP thread, the GS split and the
//                     VU1 thread in the configuration the VM runs with (never in a settings file), from the stored
//                     plan or the controller's choice, inside what is allowed. With nothing stored and nothing tried
//                     the configuration is left as the settings and the game database made it.
//   OnVSync           once a window: builds the demand and the window, runs the controller, carries out its action.
//                     A mask change is applied at once; a structural one through a settings apply, which takes the
//                     same road a settings change by the player takes (recompiler reset, IOP thread start or stop,
//                     renderer reopen).
//
// What may be chosen: the game database's mtvu value and an iopThread: 0 are forced. Its iopThread: 1 and backThread: 1
// are hints (ReadGameDbStructure): the structural change the controller tries first when the game is below full speed;
// nothing is turned on at boot for one, and a stored plan still applies at boot. Each "may use" switch (MTVU, IOP thread,
// GS multi-threading) is a limit only where the player moved it off its default for this host: off there means the
// controller never turns that thread on. A switch at its default says nothing, since the default is the host's
// choice and not the player's (the IOP thread and GS multi-threading start off on most devices).
//
// One tuner at a time: while auto-tune or the EE rate governor is measuring, or the debug socket says hold, the
// controller holds; while the controller has a trial in flight, auto-tune treats its windows as unusable. A plan
// change is a disturbance to both.
//
// CPU thread, except where it says otherwise.

#pragma once

#include "Placement/Placement.h"
#include "Placement/PlacementController.h"

#include <optional>
#include <string>

struct Pcsx2Config;
class SettingsInterface;
namespace GameDatabaseSchema
{
	struct GameEntry;
}

namespace Placement
{
	/// Whether the player's "may use" switch limits the controller: Off only where the player turned a thread off that
	/// this host would have on.
	Choice MayUse(bool setting, bool host_default);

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

	/// At every settings load, after the game database, with the settings lock held (`si` is the layered settings).
	void ResolveStructure(Pcsx2Config& config, const SettingsInterface& si);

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
