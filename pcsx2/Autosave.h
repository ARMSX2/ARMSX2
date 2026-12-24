// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "Catalog/FileOps.h"

#include "common/Pcsx2Types.h"

#include <ctime>
#include <functional>
#include <string>
#include <vector>

// Autosaves: save states the emulator writes by itself, kept as a short rotating history.
//
// Files, in EmuFolders::Savestates, for the running game:
//
//   {serial} ({CRC}).autosave.p2s          the newest (VMManager::SAVESTATE_SLOT_AUTOSAVE, -2)
//   {serial} ({CRC}).autosave.N.p2s        older ones, N = 2..KEEP_MAX
//   {serial} ({CRC}).autosave.p2s.new      transient: a new one while it is being written. libzip builds
//                                          it in a further file, "<that name>.xxxxxx.part". After a crash
//                                          it is put in place as the newest if it is complete.
//   {serial} ({CRC}).autosave.N.p2s.drop   transient: the oldest, set aside while the others move, so a
//                                          move that fails loses nothing. After a crash it is put back if
//                                          its slot is empty, else deleted by the next save.
//
// Every new autosave moves the existing ones one place older and drops the oldest past the keep count.
// They move only once the new one is complete. Writing it takes a second or more on a phone, and a
// program that is ended in that time leaves every earlier autosave under its own name. Only an interim
// one, from an app that went out of sight and came back, is replaced instead (Session).
//
// These are separate from numbered slots 1-10 and from the resume state
// ({serial} ({CRC}).resume.p2s, EmuCore/SaveStateOnShutdown), which this code never touches and which
// does not count against the keep limit. AutosaveOnShutdown writes into the rotation, not the resume
// state; with both enabled a shutdown writes both.
//
// Settings, in [EmuCore]:
//   AutosaveIntervalMinutes   0 = off (default), else save every N minutes of running time
//   AutosaveKeep              how many to keep, 1-5, default 3
//   AutosaveOnShutdown        also save when the game is closed, default off
//
// Threading: everything that writes (SaveNow, OnPollInput, OnShutdown) runs on the CPU thread and
// blocks it until the file is written. A host on another thread marshals with
// Host::RunOnCPUThread(..., /*block=*/true). The List functions only read the folder and can be
// called from any thread; during a save they may see the files mid-rotation.
//
// The interval timer runs once per frame from VMManager::Internal::PollInputOnCPUThread, right after
// the hotkeys are polled, which is where a hotkey save state is taken.
//
// Load an autosave with VMManager::LoadState(entry.path); its thumbnail is
// SaveState_ReadScreenshot(entry.path, ...). Nothing saves into a chosen autosave file, and
// VMManager::DeleteSaveStates() does not touch them.
namespace Autosave
{
	constexpr int KEEP_MIN = 1;
	constexpr int KEEP_MAX = 5;
	constexpr int KEEP_DEFAULT = 3;

	/// After a save was refused because the memory card was written to recently, try again after
	/// this long rather than waiting for a whole interval.
	constexpr int RETRY_WHEN_BUSY_SECONDS = 30;

	/// The file name of the n-th newest autosave beside `newest`, n = 1 being `newest` itself and
	/// 2..KEEP_MAX the older ones ("... (CRC).autosave.3.p2s"). Returns `newest` for n <= 1.
	std::string FileNameAt(const std::string& newest, int n);

	/// Makes room for one new autosave, and puts everything back if it does not get there.
	///
	///   Rotation rotation(newest, keep);
	///   if (!rotation.Begin()) { ... nothing was changed ... }
	///   put the new file at `newest`
	///   if (it is there) rotation.Commit(); else rotation.Rollback();
	///
	/// Begin() moves every existing autosave one place older. The one that would pass `keep` is not
	/// deleted but renamed to "<its name>.drop" until Commit(), which deletes it and any autosave past
	/// `keep` (left from a larger setting), so a save that fails loses nothing.
	/// Rollback() deletes whatever is at `newest` and moves everything back; the destructor does the
	/// same if neither was called. A step of Begin() that fails undoes the steps before it and returns
	/// false.
	///
	/// With keep == 1 there is no history: Begin() sets the current autosave aside as .drop in the
	/// same way, so a failed save still leaves the previous autosave in place.
	class Rotation
	{
	public:
		Rotation(std::string newest, int keep, Catalog::FileOps& ops = Catalog::GetRealFileOps());
		~Rotation();

		Rotation(const Rotation&) = delete;
		Rotation& operator=(const Rotation&) = delete;

		bool Begin();
		void Commit();
		void Rollback();

		bool IsOpen() const { return m_open; }

	private:
		struct Move
		{
			std::string from;
			std::string to;
		};

		bool MoveFile(const std::string& from, const std::string& to);
		void Undo(bool remove_new_newest);

		std::string m_newest;
		int m_keep;
		Catalog::FileOps& m_ops;
		std::vector<Move> m_moves;
		bool m_open = false;
	};

	enum class SaveResult
	{
		Saved,
		/// No game with a name to save under (BIOS menu), no VM, or one that waits for the reset after a save
		/// state that failed part way.
		NoGame,
		/// The game wrote to the memory card in the last few seconds. Nothing was changed; try again.
		CardBusy,
		/// A file could not be moved. The previous autosaves are where they were, and the new one is
		/// deleted, or was not written if the file is a complete one that a crash left.
		RotationFailed,
		/// The state could not be written. Nothing was changed.
		SaveFailed,
	};

	/// Writes one autosave and then rotates it into place. `save` writes the state to the path it is
	/// given and returns false, with a reason, if it could not. The result is Saved only if `save`
	/// returned true and the file exists afterwards. What a crash left is put in place first, as List()
	/// does. This is the whole of SaveNow() apart from reading the VM, kept separate so the failure
	/// paths can be tested without one.
	/// With `replace_newest` the new one goes over the newest in one step and the older ones stay where they are.
	SaveResult RotatedSave(const std::string& newest, int keep,
		const std::function<bool(const std::string& path, std::string* error)>& save, std::string* error = nullptr,
		Catalog::FileOps& ops = Catalog::GetRealFileOps(), bool replace_newest = false);

	/// The autosaves that one run of a game writes, by RotatedSave().
	class Session
	{
	public:
		/// `frame` is the game's frame count. If it is still that of the last autosave, nothing has run since and
		/// that one is left as it is. Loading a state brings the state's own frame count.
		///
		/// An `interim` autosave is for a phone app that goes out of sight, where it can be ended without notice. If
		/// the player comes back and plays on, the next autosave takes its place. It is kept on top of `keep`, up to
		/// KEEP_MAX. So however often he looks at another app, the autosaves from before stay.
		SaveResult Save(const std::string& newest, int keep, bool interim, u32 frame,
			const std::function<bool(const std::string& path, std::string* error)>& save, std::string* error = nullptr,
			Catalog::FileOps& ops = Catalog::GetRealFileOps());

		/// The run is over. An interim autosave that was its last one stays.
		void End() { *this = {}; }

	private:
		std::string m_newest; // what the last autosave was saved as, empty before the first
		u32 m_frame = 0;
		bool m_interim = false;
	};

	/// The keep count from the settings, clamped to KEEP_MIN..KEEP_MAX.
	int ConfiguredKeep();

	/// Saves an autosave of the running game now, keeping `keep` (clamped to 1-5). CPU thread only;
	/// blocks until written. Refuses with CardBusy while the game is writing its memory card, the
	/// same rule as every other save state. `error`, if given, gets a reason on failure. For `interim` see
	/// Session::Save().
	SaveResult SaveNow(int keep, std::string* error = nullptr, bool interim = false);

	/// Called by the VM: once per frame on the CPU thread; runs the interval timer.
	void OnPollInput();
	/// Called by VMManager::Shutdown: saves if AutosaveOnShutdown is set, and resets the timer.
	void OnShutdown(bool discard = false);

	/// Counts running time and says when an interval has passed. Separate from the clock so it can
	/// be tested. Time the emulator did not run (paused, a long stall) does not count: a gap larger
	/// than MAX_COUNTED_GAP_SECONDS between two calls is ignored.
	class IntervalTimer
	{
	public:
		static constexpr double MAX_COUNTED_GAP_SECONDS = 2.0;

		/// `seconds` is the time since the previous call. Returns true when a save is due. With an
		/// interval of 0 the timer is off and never due.
		bool Advance(double seconds, int interval_minutes);

		/// Tells the timer how the save it asked for went. Saved or failed: wait a whole interval.
		/// CardBusy: due again after RETRY_WHEN_BUSY_SECONDS.
		void OnResult(SaveResult result, int interval_minutes);

		void Reset() { m_elapsed = 0.0; }
		double Elapsed() const { return m_elapsed; }

	private:
		double m_elapsed = 0.0;
	};

	struct Entry
	{
		/// 1 = the newest, 2..5 older. The Nth entry of an autosave is "Autosave N" in the UIs.
		int index = 0;
		std::string path;
		std::time_t modified = 0;
		s64 size = 0;
	};

	/// The autosaves that exist beside `newest` (see FileNameAt), newest first. This is rotation
	/// order, not sorted by time stamp: the file at index 1 is the newest autosave. What a crash left is
	/// put in place first, unless this process is writing an autosave: a ".drop" file whose slot is empty,
	/// and a complete ".new" file, for which the others move one place older. There can be one more than the
	/// keep count then, until the next save. It deletes nothing.
	std::vector<Entry> List(const std::string& newest);

	/// The autosaves of any game, for the game list.
	std::vector<Entry> List(const char* game_serial, u32 game_crc);

	/// The autosaves of the running game. Empty when there is no VM or the game has no name.
	std::vector<Entry> ListForRunningGame();

	/// Puts back what List() puts back, for every game with autosaves in `folder`: for a host that
	/// reads the folder itself.
	void RecoverFolder(const std::string& folder);
} // namespace Autosave
