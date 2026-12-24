// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "Autosave.h"

#include "Config.h"
#include "Counters.h"
#include "GSDumpReplayer.h"
#include "Host.h"
#include "SIO/Sio.h"
#include "SaveState.h"
#include "VMManager.h"
#include "DebugTools/PineMachine.h"

#include "common/Assertions.h"
#include "common/Console.h"
#include "common/FileSystem.h"
#include "common/Path.h"
#include "common/ScopedGuard.h"

#include "IconsFontAwesome.h"
#include "fmt/format.h"

#include <algorithm>
#include <chrono>
#include <mutex>
#include <string_view>
#include <utility>

namespace Autosave
{
	std::string FileNameAt(const std::string& newest, int n)
	{
		if (n <= 1 || !newest.ends_with(".p2s"))
			return newest;
		return fmt::format("{}.{}.p2s", std::string_view(newest).substr(0, newest.size() - 4), n);
	}

	namespace
	{
		// While an autosave is written or a rotation is open, a complete .new and a .drop with an empty
		// slot are how that looks, not a crash. Begin() holds the mutex while it moves files, and List()
		// recovers only when none is open, so neither sees the other half way.
		std::mutex s_rotation_mutex;
		int s_open_rotations = 0; // guarded by s_rotation_mutex

		// Restores "<slot>.drop" files left by a run that was cut short. A .drop whose slot is empty goes
		// back to the slot (with keep == 1 it may be the only autosave). If the slot is filled, the .drop
		// is stale; [remove_stale] deletes it.
		void RecoverSetAside(const std::string& newest, Catalog::FileOps& ops, bool remove_stale)
		{
			for (int n = KEEP_MIN; n <= KEEP_MAX; n++)
			{
				const std::string slot = FileNameAt(newest, n);
				if (n > 1 && slot == newest)
					break; // not a .p2s name, so there are no numbered neighbours
				const std::string drop = slot + ".drop";
				if (!ops.Exists(drop))
					continue;

				if (!ops.Exists(slot))
				{
					if (!ops.Rename(drop, slot))
						Console.Error("Autosave: could not put '%s' back as '%s'", drop.c_str(), slot.c_str());
				}
				else if (remove_stale)
				{
					ops.Remove(drop);
				}
			}
		}

		// Puts a ".new" in place that is a complete state: the run ended before it got there. The autosaves up to
		// the first empty slot move one place older, and with no slot empty the oldest becomes a .drop. This can be
		// cut short after any step too: each file then has a name from which the next call goes on.
		// Returns false if a complete one is still at ".new".
		bool PlaceFinished(const std::string& newest, Catalog::FileOps& ops)
		{
			const std::string written = newest + ".new";
			if (FileNameAt(newest, 2) == newest || !ops.Exists(written) || !SaveState_IsIntact(written))
				return true;

			int empty = 1;
			while (empty <= KEEP_MAX && ops.Exists(FileNameAt(newest, empty)))
				empty++;
			for (int n = empty; n > 1; n--)
			{
				if (!ops.Rename(FileNameAt(newest, n - 1), n > KEEP_MAX ? FileNameAt(newest, KEEP_MAX) + ".drop" : FileNameAt(newest, n)))
					return false;
			}
			if (ops.Rename(written, newest))
				return true;

			if (empty > 1)
				ops.Rename(FileNameAt(newest, 2), newest);
			return false;
		}

		// Deletes what libzip was building when an earlier run ended during an autosave.
		void DeleteUnfinished(const std::string& newest, Catalog::FileOps& ops)
		{
			FileSystem::FindResultsArray unfinished;
			FileSystem::FindFiles(std::string(Path::GetDirectory(newest)).c_str(),
				fmt::format("{}.*.part", Path::GetFileName(newest)).c_str(), FILESYSTEM_FIND_FILES, &unfinished);
			for (const FILESYSTEM_FIND_DATA& file : unfinished)
				ops.Remove(file.FileName);
		}
	} // namespace

	Rotation::Rotation(std::string newest, int keep, Catalog::FileOps& ops)
		: m_newest(std::move(newest))
		, m_keep(std::clamp(keep, KEEP_MIN, KEEP_MAX))
		, m_ops(ops)
	{
	}

	Rotation::~Rotation()
	{
		if (m_open)
			Rollback();
	}

	bool Rotation::MoveFile(const std::string& from, const std::string& to)
	{
		if (!m_ops.Rename(from, to))
		{
			Console.Error("Autosave: could not rename '%s' to '%s'", from.c_str(), to.c_str());
			return false;
		}
		m_moves.push_back({from, to});
		return true;
	}

	bool Rotation::Begin()
	{
		if (m_open)
			return true;
		// Only a name ending in .p2s has older neighbours to move to; anything else would be
		// renamed onto itself.
		if (m_newest.empty() || FileNameAt(m_newest, 2) == m_newest)
			return false;

		std::lock_guard lock(s_rotation_mutex);

		// Files set aside by a run that was cut short: put back where nothing took their place, else
		// deleted, since they would be in the way of this run's own.
		RecoverSetAside(m_newest, m_ops, true);

		m_moves.clear();
		m_open = true;
		s_open_rotations++;

		if (!m_ops.Exists(m_newest))
			return true;

		const std::string oldest = FileNameAt(m_newest, m_keep);
		const std::string drop = oldest + ".drop";

		bool ok = true;
		if (m_keep == 1)
		{
			ok = MoveFile(m_newest, drop);
		}
		else
		{
			if (m_ops.Exists(oldest))
				ok = MoveFile(oldest, drop);
			for (int n = m_keep - 1; ok && n >= 2; n--)
			{
				const std::string from = FileNameAt(m_newest, n);
				if (m_ops.Exists(from))
					ok = MoveFile(from, FileNameAt(m_newest, n + 1));
			}
			if (ok)
				ok = MoveFile(m_newest, FileNameAt(m_newest, 2));
		}

		if (!ok)
		{
			// Whatever sits at the newest name is still the original unless it was moved.
			Undo(false);
			m_open = false;
			s_open_rotations--;
			return false;
		}
		return true;
	}

	void Rotation::Commit()
	{
		if (!m_open)
			return;

		std::lock_guard lock(s_rotation_mutex);
		const std::string drop = FileNameAt(m_newest, m_keep) + ".drop";
		if (m_ops.Exists(drop))
			m_ops.Remove(drop);

		// Autosaves past the keep count are left from a larger setting.
		for (int n = m_keep + 1; n <= KEEP_MAX; n++)
		{
			const std::string extra = FileNameAt(m_newest, n);
			if (m_ops.Exists(extra))
				m_ops.Remove(extra);
		}

		m_moves.clear();
		m_open = false;
		s_open_rotations--;
	}

	void Rotation::Rollback()
	{
		if (!m_open)
			return;
		std::lock_guard lock(s_rotation_mutex);
		Undo(true);
		m_open = false;
		s_open_rotations--;
	}

	void Rotation::Undo(bool remove_new_newest)
	{
		// A file at the newest name after Begin() is the new one, and must go before the old newest
		// can come back. After a failed Begin() it is still the original, unless it had already been
		// moved.
		bool newest_was_moved = false;
		for (const Move& move : m_moves)
			newest_was_moved = newest_was_moved || (move.from == m_newest);
		if ((remove_new_newest || newest_was_moved) && m_ops.Exists(m_newest))
			m_ops.Remove(m_newest);

		for (auto it = m_moves.rbegin(); it != m_moves.rend(); ++it)
		{
			if (!m_ops.Rename(it->to, it->from))
				Console.Error("Autosave: could not put '%s' back as '%s'", it->to.c_str(), it->from.c_str());
		}
		m_moves.clear();
	}

	SaveResult RotatedSave(const std::string& newest, int keep,
		const std::function<bool(const std::string& path, std::string* error)>& save, std::string* error,
		Catalog::FileOps& ops, bool replace_newest)
	{
		if (newest.empty())
			return SaveResult::NoGame;

		// First what a run that was cut short left, as this save can fail too.
		{
			std::lock_guard lock(s_rotation_mutex);
			RecoverSetAside(newest, ops, true);
			if (!PlaceFinished(newest, ops))
			{
				if (error)
					*error = "The older autosaves could not be moved to make room.";
				return SaveResult::RotationFailed;
			}
			s_open_rotations++;
		}
		const ScopedGuard closed([]() {
			std::lock_guard lock(s_rotation_mutex);
			s_open_rotations--;
		});
		DeleteUnfinished(newest, ops);

		// The program can be ended while this is written, so until it is complete the others stay.
		const std::string written = newest + ".new";
		std::string save_error;
		if (!save(written, &save_error) || !ops.Exists(written))
		{
			ops.Remove(written);
			if (error)
				*error = save_error.empty() ? std::string("The save state was not written.") : std::move(save_error);
			return SaveResult::SaveFailed;
		}

		Rotation rotation(newest, keep, ops);
		if ((!replace_newest && !rotation.Begin()) || !ops.Rename(written, newest))
		{
			rotation.Rollback();
			ops.Remove(written);
			if (error)
				*error = "The older autosaves could not be moved to make room.";
			return SaveResult::RotationFailed;
		}

		rotation.Commit();
		return SaveResult::Saved;
	}

	SaveResult Session::Save(const std::string& newest, int keep, bool interim, u32 frame,
		const std::function<bool(const std::string& path, std::string* error)>& save, std::string* error,
		Catalog::FileOps& ops)
	{
		const bool same_game = (newest == m_newest);
		if (same_game && frame == m_frame && ops.Exists(newest))
		{
			// An interim one lasts once an autosave that lasts is asked for.
			m_interim = m_interim && interim;
			return SaveResult::Saved;
		}

		const SaveResult result =
			RotatedSave(newest, interim ? std::clamp(keep, KEEP_MIN, KEEP_MAX) + 1 : keep, save, error, ops, same_game && m_interim);
		if (result == SaveResult::Saved)
		{
			m_newest = newest;
			m_frame = frame;
			m_interim = interim;
		}
		return result;
	}

	int ConfiguredKeep()
	{
		return std::clamp<int>(EmuConfig.AutosaveKeep, KEEP_MIN, KEEP_MAX);
	}

	static Session s_session; // CPU thread only

	static SaveResult SaveRunningGame(int keep, bool interim, std::string* error)
	{
		if (PineDebug::Dirty() || GSDumpReplayer::IsReplayingDump() || SaveState_IsPartlyLoaded())
			return SaveResult::NoGame;

		const std::string newest = VMManager::GetSaveStateFileName(
			VMManager::GetDiscSerial().c_str(), VMManager::GetDiscCRC(), VMManager::SAVESTATE_SLOT_AUTOSAVE);
		if (newest.empty())
			return SaveResult::NoGame;

		// VMManager::SaveState() refuses too, but does not say that this is why.
		if (MemcardBusy::IsBusy())
		{
			if (error)
				*error = "The memory card is busy.";
			return SaveResult::CardBusy;
		}

		return s_session.Save(
			newest, keep, interim, g_FrameCount,
			[](const std::string& path, std::string* save_error) {
				std::string reason;
				// Not SaveStateToSlot(): that shows "Saving state to slot -2...", writes to the slot's own
				// file and keeps a .backup of the one it replaces.
				VMManager::SaveState(path.c_str(), false, false, [&reason](const std::string& e) { reason = e; });
				if (reason.empty())
					return true;
				*save_error = std::move(reason);
				return false;
			},
			error);
	}

	SaveResult SaveNow(int keep, std::string* error, bool interim)
	{
		pxAssertMsg(VMManager::Internal::IsOnCPUThread(), "Autosave::SaveNow() off the CPU thread; use Host::RunOnCPUThread()");
		if (!VMManager::HasValidVM())
			return SaveResult::NoGame;
		return SaveRunningGame(keep, interim, error);
	}

	bool IntervalTimer::Advance(double seconds, int interval_minutes)
	{
		if (interval_minutes <= 0)
		{
			m_elapsed = 0.0;
			return false;
		}
		// A gap this long was a pause or a stall, not play time.
		if (seconds > 0.0 && seconds <= MAX_COUNTED_GAP_SECONDS)
			m_elapsed += seconds;
		return m_elapsed >= static_cast<double>(interval_minutes) * 60.0;
	}

	void IntervalTimer::OnResult(SaveResult result, int interval_minutes)
	{
		if (result == SaveResult::CardBusy)
		{
			const double interval_seconds = static_cast<double>(std::max(interval_minutes, 0)) * 60.0;
			m_elapsed = std::max(0.0, interval_seconds - RETRY_WHEN_BUSY_SECONDS);
		}
		else
		{
			m_elapsed = 0.0;
		}
	}

	namespace
	{
		IntervalTimer s_timer;
		std::chrono::steady_clock::time_point s_last_tick;
		bool s_have_tick = false;
		// Set once the VM has run a frame, so a shutdown after a failed boot does not try to freeze
		// a machine that never started.
		bool s_vm_ran = false;

		void ReportFailure(const std::string& error)
		{
			Console.Warning("Autosave failed: %s", error.c_str());
			Host::AddIconOSDMessage("AutosaveFailed", ICON_FA_TRIANGLE_EXCLAMATION,
				fmt::format(TRANSLATE_FS("Autosave", "Autosave failed: {}"), error), Host::OSD_WARNING_DURATION);
		}
	} // namespace

	void OnPollInput()
	{
		s_vm_ran = true;

		const auto now = std::chrono::steady_clock::now();
		const double seconds = s_have_tick ? std::chrono::duration<double>(now - s_last_tick).count() : 0.0;
		s_last_tick = now;
		s_have_tick = true;

		const int interval = EmuConfig.AutosaveIntervalMinutes;
		if (!s_timer.Advance(seconds, interval))
			return;

		std::string error;
		const SaveResult result = SaveRunningGame(ConfiguredKeep(), false, &error);
		s_timer.OnResult(result, interval);
		// The time spent writing is not play time.
		s_last_tick = std::chrono::steady_clock::now();

		switch (result)
		{
			case SaveResult::Saved:
				Host::AddIconOSDMessage("AutosaveSaved", ICON_FA_FLOPPY_DISK, TRANSLATE_STR("Autosave", "Autosaved."),
					Host::OSD_QUICK_DURATION);
				break;
			case SaveResult::RotationFailed:
			case SaveResult::SaveFailed:
				ReportFailure(error);
				break;
			case SaveResult::CardBusy:
				DevCon.WriteLn("Autosave: the memory card is busy, trying again in %d seconds", RETRY_WHEN_BUSY_SECONDS);
				break;
			case SaveResult::NoGame:
				break;
		}
	}

	void OnShutdown(bool discard)
	{
		const ScopedGuard ended([]() { s_session.End(); });
		const bool ran = std::exchange(s_vm_ran, false);
		s_timer.Reset();
		s_have_tick = false;

		if (discard || !ran || !EmuConfig.AutosaveOnShutdown)
			return;

		std::string error;
		const SaveResult result = SaveRunningGame(ConfiguredKeep(), false, &error);
		if (result == SaveResult::Saved)
			Console.WriteLn("Autosave: saved on shutdown");
		else if (result == SaveResult::CardBusy)
			Console.Warning("Autosave: not saved on shutdown, the memory card is busy");
		else if (result != SaveResult::NoGame)
			ReportFailure(error);
	}

	std::vector<Entry> List(const std::string& newest)
	{
		std::vector<Entry> entries;
		if (newest.empty())
			return entries;

		{
			std::lock_guard lock(s_rotation_mutex);
			if (s_open_rotations == 0)
			{
				RecoverSetAside(newest, Catalog::GetRealFileOps(), false);
				PlaceFinished(newest, Catalog::GetRealFileOps());
			}
		}

		for (int n = 1; n <= KEEP_MAX; n++)
		{
			const std::string path = FileNameAt(newest, n);
			if (n > 1 && path == newest)
				break; // not a .p2s name, so there are no numbered neighbours

			FILESYSTEM_STAT_DATA stat;
			if (!FileSystem::StatFile(path.c_str(), &stat) || (stat.Attributes & FILESYSTEM_FILE_ATTRIBUTE_DIRECTORY))
				continue;

			Entry entry;
			entry.index = n;
			entry.path = path;
			entry.modified = stat.ModificationTime;
			entry.size = stat.Size;
			entries.push_back(std::move(entry));
		}
		return entries;
	}

	std::vector<Entry> List(const char* game_serial, u32 game_crc)
	{
		return List(VMManager::GetSaveStateFileName(game_serial, game_crc, VMManager::SAVESTATE_SLOT_AUTOSAVE));
	}

	std::vector<Entry> ListForRunningGame()
	{
		if (!VMManager::HasValidVM())
			return {};
		return List(VMManager::GetDiscSerial().c_str(), VMManager::GetDiscCRC());
	}

	void RecoverFolder(const std::string& folder)
	{
		FileSystem::FindResultsArray files;
		FileSystem::FindFiles(folder.c_str(), "*.autosave*.p2s.*", FILESYSTEM_FIND_FILES, &files);
		for (const FILESYSTEM_FIND_DATA& file : files)
			List(file.FileName.substr(0, file.FileName.rfind(".autosave")) + ".autosave.p2s");
	}
} // namespace Autosave
