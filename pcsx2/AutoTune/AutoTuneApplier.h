// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Carries out what AutoTuneController asks for, on the CPU thread, and ties the pieces to the VM.
//
// Two layers:
//
//   AutoTuneApplier  does the actions: puts a trial value in the in-memory trial layer and applies the
//                    settings, moves a kept value into the game's settings file, takes a trial back, says
//                    so on screen. It reaches the VM only through AutoTuneEnv, so a test can run it
//                    against a fake.
//   the AutoTune::   functions below are what VMManager calls. They own the one real applier, poll the
//                    sampler once per frame, read the lever state off the running VM, run the controller
//                    and write the trace.
//
// A trial lives in a MemorySettingsInterface installed as LAYER_AUTOTUNE, above the game's file. Settings
// are applied with VMManager::ApplySettings(), which rebuilds EmuConfig from the layers, so the trial
// survives it. A kept value goes into the game's own settings file and is removed from the trial layer.

#pragma once

#include "AutoTune/AutoTuneController.h"
#include "AutoTune/AutoTuneSampler.h"
#include "AutoTune/AutoTuneStore.h"
#include "EECycleRate.h"
#include "IopThread/IopThreadMode.h"

#include "common/MemorySettingsInterface.h"

#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace GameDatabaseSchema
{
	struct GameEntry;
}


/// Everything the applier needs from the VM.
class AutoTuneEnv
{
public:
	virtual ~AutoTuneEnv() = default;

	/// Rebuilds the configuration from the settings layers (VMManager::ApplySettings).
	virtual void ApplySettings() = 0;

	/// Loads the game's settings file, lets `edit` change it, and saves it. False when the game has no
	/// settings file name (no CRC) or the file could not be read or saved; `edit` may then not have run.
	virtual bool EditGameFile(const std::function<void(SettingsInterface&)>& edit) = 0;

	/// Re-reads the game's file into the game layer and applies the settings.
	virtual void ReloadGameSettings() = 0;

	/// Held while the trial layer is written, if it is installed where other threads read it.
	virtual std::unique_lock<std::mutex> LockSettings() { return {}; }

	virtual void ShowMessage(const std::string& text) = 0;
	virtual void Log(const std::string& text) = 0;
	virtual void NotifyCommitted(const char* section, const char* key, const std::string& value) = 0;

	/// Puts the display scale (AutoTuneLever::DisplayScale) in effect for now, without saving it; -1 hands the
	/// output surface back to the saved setting. A host with no such setting never gets asked.
	virtual void SetDisplayScale(int value) { (void)value; }
};

class AutoTuneApplier
{
public:
	explicit AutoTuneApplier(AutoTuneEnv& env);

	/// The in-memory layer a trial is written to. Install it as LAYER_AUTOTUNE.
	SettingsInterface* TrialLayer() { return &m_trial_layer; }

	/// A new game or session: drops any trial (without applying) and takes the steps earlier sessions
	/// found useless, which the controller is told about through AutoTuneLeverState::rejected.
	void Begin(std::vector<AutoTuneRejection> persisted_rejections);

	/// The session is over: drops any trial without applying anything.
	void End();

	void Execute(const AutoTuneAction& action);

	/// Takes back the trial in flight, if any, without remembering it as a failure. With `apply` the settings
	/// are applied again so the VM stops using it; without, the caller is about to apply them anyway.
	void CancelTrial(bool apply);

	bool CancelGovernorTrial();
	bool TrialActive() const { return m_trial_active; }
	const std::vector<AutoTuneRejection>& Rejections() const { return m_rejected; }

private:
	void StartTrial(const AutoTuneAction& action);
	void Keep(const AutoTuneAction& action);
	void Revert(const AutoTuneAction& action);
	void RestoreTrialKey();

	AutoTuneEnv& m_env;
	MemorySettingsInterface m_trial_layer;
	std::vector<AutoTuneRejection> m_rejected;

	void ReleaseDisplayScale();

	bool m_trial_active = false;
	AutoTuneLever m_trial_lever = AutoTuneLever::Count;
	double m_trial_value = 0.0;
	// The display scale is a host setting, not a key in the trial layer, so the host has to be handed the surface
	// back when the trial ends. True from the moment the host was given a value until it was handed back; a saved
	// keep leaves it true, because the host ends its own override then and End() only makes sure it did.
	bool m_display_scale_held = false;
	// A display scale that was kept but could not be saved (no settings file for the game): it holds for this
	// session only, and a later trial that is undone goes back to it rather than to the saved setting.
	std::optional<int> m_display_scale_session;
	// What the trial layer held under the trial's key before the trial, so a revert puts it back.
	std::optional<std::string> m_trial_previous;
};

namespace AutoTune
{
	/// The output surface of a host that can make it smaller than the screen: the Android app's "Display Resolution
	/// (HW scaler)", which lives in the app and not in the settings files. Auto-tune offers the display scale lever
	/// (AutoTuneLever::DisplayScale) only when a host has registered this, once at start-up, before any VM exists;
	/// null on every other frontend.
	struct DisplayScaler
	{
		/// The setting in effect now, a trial included: 0 = the surface is the size of the screen, N = its short
		/// side is held to 448 * N. Cheap and callable from the CPU thread; read once per half second.
		int (*get)();
		/// The short side of the surface before the setting shrinks it, in pixels; 0 when not known yet.
		int (*base_short_side)();
		/// Puts `value` in effect for now without saving it, and -1 hands the surface back to the saved setting.
		/// Returns at once (CPU thread) and `get` answers with `value` from then on, though the surface itself
		/// may take a moment to follow.
		///
		/// A trial that is kept and saved is not ended by a set(-1): the host is told through g_on_committed
		/// (the key is KeyForLever(AutoTuneLever::DisplayScale)), and ends the override itself once it holds the
		/// saved value, so the surface does not step back to the old size in between.
		void (*set)(int value);
	};
	extern const DisplayScaler* g_display_scaler;

	/// Set by a host that keeps its own copy of the per-game settings; null (nothing to tell) otherwise. Auto-tune
	/// calls it when it has moved one setting into the game's own settings file (section and key as in the file,
	/// value as text), on the CPU thread. The Android app regenerates that file from its own store and drops what
	/// it does not know, so it writes the key back to its store here. Set once at start-up, before any VM exists.
	extern void (*g_on_committed)(const char* section, const char* key, std::string_view value);

	/// True while auto-tune is applying settings itself (a trial, an undo, a keep, a reset). Each apply would
	/// show the game database's hints (a recommended blending level, AA1) and the unsafe settings warning
	/// again, and a convergence is several applies in a row, so those stay quiet. A settings change by the
	/// player still shows them. CPU thread.
	bool IsApplyingSettings();

	/// Marks the settings applies made while it is alive as auto-tune's own. Nests.
	class ApplyScope
	{
	public:
		ApplyScope();
		~ApplyScope();
		ApplyScope(const ApplyScope&) = delete;
		ApplyScope& operator=(const ApplyScope&) = delete;
	};

	/// Settings the game database fixes for this game, in the terms the controller uses.
	struct GameDbForced
	{
		bool ee_governor = false; // any EE cycle rate entry: the governor moves the cycle rate
		bool download_mode = false;
		int min_blending = 0;
	};
	GameDbForced ForcedByGameDb(const GameDatabaseSchema::GameEntry* entry);

	/// The live EE cycle-rate governor as a lever. Both read the governor's own resolver (EECycleRate::GetGovernorStatus),
	/// so auto-tune and the governor cannot disagree about whether it runs. CPU thread.
	///
	/// Available: the governor would run in this game if asked, and a trial of it would change something. That
	/// needs nothing suspending it (hardcore mode, a cycle skip, a limiter off normal speed, host-vsync
	/// pacing) and room to lower the player's rate (the floor is under it). It also excludes a global switch
	/// that is already on but held off by a pinned rate: the trial would write the same "on", leave the
	/// configuration unchanged, and the sampler would never be told to start.
	/// Enabled: the governor is asked for in this game and nothing pins the rate.
	bool GovernorAvailableFrom(const EECycleRate::GovernorStatus& status, bool dynamic_setting);
	bool EeGovernorAvailable();
	bool EeGovernorEnabled();

	/// Whether a finished trial says anything about its lever. Only the governor can fail to be tried: it acts
	/// by lowering the EE rate, and if it never did during the trial the game was measured with a governor that
	/// had not touched it (the game was not overloaded, or had not yet warmed up). That is not "did not help",
	/// which the per-game file remembers for good; a later session may find the game overloaded.
	bool TrialWasMeasured(AutoTuneLever lever, uint32_t governor_transitions_at_start, uint32_t governor_transitions_now);

	// What VMManager calls, on the CPU thread.
	void OnVMStarted();
	/// The VM is shutting down: the trial layer is emptied and removed.
	void OnVMShutdown();
	void OnGameChanged();
	/// A savestate was loaded or the VM was reset: the scene is not the one being measured.
	void OnSceneChanged();
	void OnResumed();
	/// VMManager::ApplySettings() finished. Applies auto-tune did itself are told apart from the rest.
	void OnSettingsApplied();

	/// Drop only a governor trial. The caller refreshes its switch from the remaining layers.
	bool CancelGovernorTrial();
	/// Once per frame, at vsync start.
	void OnVSync();

	/// One tuner at a time. The thread placement controller (Placement/PlacementRuntime.h) changed the plan: the windows
	/// around it mean nothing, as after someone else's settings change, and after a `structural` switch for as long as
	/// placement settles it. CPU thread.
	void OnPlacementChanged(bool structural);
	/// A change of auto-tune's own is being prepared, applied, measured or settled (AutoTuneController::Measuring). The
	/// placement controller starts nothing meanwhile, and auto-tune in turn treats the windows of a placement trial as
	/// unusable. CPU thread.
	bool IsMeasuring();
	/// Auto-tune is off, or leaves the EE cycle rate to the governor (AutoTuneController::LeavesTheRateToTheGovernor).
	/// CPU thread.
	bool LeavesTheRateToTheGovernor();
	/// A trial of auto-tune's is applied and being settled or measured. CPU thread.
	bool TrialInFlight();
	/// Auto-tune is on and running for the game in the VM. CPU thread.
	bool IsActive();
	/// Diagnoses this session (AutoTuneController::Diagnoses). CPU thread.
	uint32_t Diagnoses();

	/// The CRC in the names of a game's own files: the disc's or, for a disc that has none, that of the program that runs
	/// (`elf_crc`). An arcade game's is 0.
	u32 GameFileCRC(u32 disc_crc, u32 elf_crc, bool arcade);
	/// GameFileCRC() of the game in the VM.
	u32 RunningGameFileCRC();

	/// Loads the running game's settings file, lets `edit` change it and saves it; false when the game has no file
	/// name (no CRC), or the file could not be read, which leaves it alone, or not be saved. CPU thread.
	bool EditRunningGameFile(const std::function<void(SettingsInterface&)>& edit);

	// The per-game record: any thread, no VM needed.

	/// Puts back what auto-tune changed in this game's settings file (except keys the player has changed since)
	/// and forgets what it learned, and deletes the thread placement's record for the game. When the game is the one
	/// running, the change is applied on the CPU thread.
	ResetResult ResetForGame(const std::string& serial, u32 crc);

	/// What auto-tune changed and tried for the game, then what the thread placement keeps for it.
	std::vector<std::string> DescribeForGame(const std::string& serial, u32 crc);
} // namespace AutoTune
