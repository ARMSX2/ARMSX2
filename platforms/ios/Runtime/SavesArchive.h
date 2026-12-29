// SavesArchive.h — every memory card and save state in one zip, and back
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "SIO/Memcard/MemcardBackup.h"

#include "common/FileSystem.h"
#include "common/Path.h"
#include "common/ZipHelpers.h"

#include "fmt/format.h"

#include <algorithm>
#include <array>
#include <filesystem>
#include <functional>
#include <map>
#include <utime.h>

/// The layout of the Android app's backup (BackupManager.kt), so either app reads the other's. That one also
/// holds settings and sign-ins; only these two folders are ever written or read here.
namespace SavesArchive
{
	inline constexpr const char* MANIFEST_NAME = "armsx2-backup.json";
	inline constexpr std::string_view MANIFEST = R"({"schemaVersion":1,"package":"ios"})";
	inline constexpr std::string_view CARDS = "files/memcards/";
	inline constexpr std::string_view STATES = "files/sstates/";
	inline constexpr int STATE_SLOTS = 8;

	enum class Status
	{
		Done,
		Stopped,
		Empty,
		NotABackup,
		Damaged,
		NoSpace,
		WriteFailed,
	};

	struct Result
	{
		Status status = Status::Done;
		int cards = 0;
		int states = 0;
		/// Empty or damaged, so left out.
		int damaged = 0;
		/// Could not be written, though there is space.
		int failed = 0;
		/// States left out because their game has no free slot.
		int no_slot = 0;
	};

	struct Watcher
	{
		/// In bytes.
		std::function<void(u64 done, u64 total)> progress;
		std::function<bool()> stopped;
		u64 total = 0;
	};

	/// "SLUS-21137 (ABCDEF01).02.p2s", and the older Auto-save, which is the only .backup players see.
	inline bool IsState(std::string_view name)
	{
		return name.find(").") != std::string_view::npos && (name.ends_with(".p2s") || name.ends_with(").autosave.p2s.backup"));
	}

	/// Whether iOS has a row for a state. The Android app also keeps "autosave.2" and "resume".
	inline bool IsShown(std::string_view name)
	{
		const std::string_view kind = name.substr(name.find(").") + 2);
		return kind.starts_with("autosave.p2s") || (kind.size() == 6 && kind <= "10.p2s");
	}

	/// The names FileMcd_GetAvailableCards() lists.
	inline bool IsCard(std::string_view name)
	{
		return std::ranges::any_of(std::array{".ps2", ".mcr", ".mcd", ".bin", ".mc2", ".conquestcard"},
			[name](const char* extension) { return name.ends_with(extension); });
	}

	/// A new card, all 0xFF until a game formats it. Slot 2 often keeps one.
	inline bool IsBlank(const std::string& card_path)
	{
		const auto file = FileSystem::OpenManagedCFile(card_path.c_str(), "rb");
		return file && std::fgetc(file.get()) == 0xff;
	}

	/// Asked after a failed write, to tell a full device from a file that is refused.
	inline bool IsFull(std::string_view folder, u64 needed)
	{
		std::error_code error;
		return std::filesystem::space(folder, error).available < needed;
	}

	/// A state that was cut off while it was written left only its .backup. The next start of its game does the same.
	inline void Recover(const std::string& states_dir)
	{
		FileSystem::FindResultsArray found;
		FileSystem::FindFiles(states_dir.c_str(), "*.p2s.backup", FILESYSTEM_FIND_FILES, &found);
		for (const FILESYSTEM_FIND_DATA& file : found)
		{
			const std::string path(Path::StripExtension(file.FileName));
			if (!FileSystem::FileExists(path.c_str()))
				FileSystem::RenamePath(file.FileName.c_str(), path.c_str());
		}
	}

	inline Result Write(const std::string& zip_path, const MemcardBackup::Store& store, const std::vector<std::string>& cards,
		const std::string& states_dir, u64 free_bytes, Watcher watcher)
	{
		if (watcher.stopped())
			return {Status::Stopped};
		Recover(states_dir);
		Result result;
		u64 needed = 0;
		std::map<std::string, std::string> files;
		FileSystem::FindResultsArray found;
		for (const std::string& card : cards)
		{
			const std::string path = store.CardPath(card);
			if (MemcardBackup::Verify(path) != MemcardBackup::Health::Good)
			{
				result.damaged += !IsBlank(path);
				continue;
			}
			if (!FileSystem::DirectoryExists(path.c_str()))
			{
				files.emplace(fmt::format("{}{}", CARDS, card), path);
				needed += FileSystem::GetPathFileSize(path.c_str());
				continue;
			}
			FileSystem::FindFiles(path.c_str(), "*", FILESYSTEM_FIND_FILES | FILESYSTEM_FIND_RECURSIVE |
				FILESYSTEM_FIND_RELATIVE_PATHS | FILESYSTEM_FIND_HIDDEN_FILES, &found);
			for (const FILESYSTEM_FIND_DATA& file : found)
			{
				files.emplace(fmt::format("{}{}/{}", CARDS, card, file.FileName), Path::Combine(path, file.FileName));
				needed += file.Size;
			}
		}
		if (!states_dir.empty())
			FileSystem::FindFiles(states_dir.c_str(), "*", FILESYSTEM_FIND_FILES, &found);
		else
			found.clear();
		for (const FILESYSTEM_FIND_DATA& file : found)
		{
			const std::string name(Path::GetFileName(file.FileName));
			if (!IsState(name))
				continue;
			files.emplace(fmt::format("{}{}", STATES, name), file.FileName);
			needed += file.Size;
		}
		if (files.empty() || needed > free_bytes)
		{
			result.status = files.empty() ? Status::Empty : Status::NoSpace;
			return result;
		}

		zip_error_t ze = {};
		auto zip = zip_open_managed(zip_path.c_str(), ZIP_CREATE | ZIP_TRUNCATE, &ze);
		if (!zip)
			return {Status::WriteFailed};
		const auto add = [&zip](const std::string& name, zip_source_t* source) {
			const zip_int64_t index = source ? zip_file_add(zip.get(), name.c_str(), source, ZIP_FL_ENC_UTF_8) : -1;
			if (index < 0)
				zip_source_free(source);
			// A state is compressed already.
			return index >= 0 && (!name.starts_with(STATES) || zip_set_file_compression(zip.get(), index, ZIP_CM_STORE, 0) == 0);
		};
		bool ok = add(MANIFEST_NAME, zip_source_buffer(zip.get(), MANIFEST.data(), MANIFEST.size(), 0));
		for (const auto& [name, path] : files)
			ok = ok && add(name, zip_source_file(zip.get(), path.c_str(), 0, 0));

		watcher.total = needed;
		zip_register_progress_callback_with_state(zip.get(), 0.001, [](zip_t*, double fraction, void* w) {
			const Watcher& watcher = *static_cast<Watcher*>(w);
			watcher.progress(static_cast<u64>(fraction * watcher.total), watcher.total);
		}, nullptr, &watcher);
		zip_register_cancel_callback_with_state(zip.get(), [](zip_t*, void* w) {
			return static_cast<Watcher*>(w)->stopped() ? 1 : 0;
		}, nullptr, &watcher);
		// The files are read here, one after the other, into a temporary file next to zip_path.
		if (ok && zip_close(zip.get()) == 0)
		{
			zip.release();
			return result;
		}
		const bool stopped = zip_error_code_zip(zip_get_error(zip.get())) == ZIP_ER_CANCELLED;
		zip_discard(zip.release());
		return {stopped ? Status::Stopped : IsFull(Path::GetDirectory(zip_path), needed) ? Status::NoSpace : Status::WriteFailed};
	}

	/// Puts back every card and state it can, each unpacked in full to `staging` first. A card the player has
	/// is snapshotted by `store` before it is replaced. A state the player has always stays: one from the
	/// backup that differs goes to a free slot of its game.
	inline Result Restore(const std::string& zip_path, MemcardBackup::Store& store, const std::string& states_dir,
		const std::string& staging, u64 free_bytes, const Watcher& watcher)
	{
		if (watcher.stopped())
			return {Status::Stopped};
		Recover(states_dir);
		zip_error_t ze = {};
		auto zip = zip_open_managed(zip_path.c_str(), ZIP_RDONLY, &ze);
		if (!zip || zip_name_locate(zip.get(), MANIFEST_NAME, 0) < 0)
			return {Status::NotABackup};

		u64 total = 0, needed = 0, done = 0;
		std::map<std::string, std::vector<zip_stat_t>, std::less<>> cards;
		std::map<std::string, zip_stat_t, std::less<>> states;
		for (zip_int64_t i = 0; i < zip_get_num_entries(zip.get(), 0); i++)
		{
			zip_stat_t stat = {};
			if (zip_stat_index(zip.get(), i, 0, &stat) != 0 || !stat.name)
				continue;
			const std::string_view name(stat.name);
			const bool is_card = name.starts_with(CARDS);
			if ((!is_card && !name.starts_with(STATES)) || name.ends_with('/'))
				continue;
			const std::string_view path = name.substr(is_card ? CARDS.size() : STATES.size());
			for (const char* unsafe : {"//", "/./", "/../"})
			{
				if (fmt::format("/{}/", path).find(unsafe) != std::string::npos)
					return {Status::NotABackup};
			}
			if (const std::string_view card = path.substr(0, path.find('/')); is_card && IsCard(card))
				cards[std::string(card)].push_back(stat);
			else if (!is_card && IsState(path) && path.find('/') == std::string_view::npos)
				states.emplace(path, stat);
			else
				continue;
			total += stat.size;
			// The card that is replaced is copied too.
			needed += is_card ? stat.size * 2 : stat.size;
		}
		if (needed > free_bytes)
			return {Status::NoSpace};

		std::vector<u8> buffer(1024 * 1024);
		const auto unpack = [&](const zip_stat_t& stat, const std::string& path) {
			auto entry = zip_fopen_index_managed(zip.get(), stat.index, 0);
			if (!entry)
				return Status::Damaged;
			FileSystem::EnsureDirectoryExists(std::string(Path::GetDirectory(path)).c_str(), true);
			FileSystem::ManagedCFilePtr out = FileSystem::OpenManagedCFile(path.c_str(), "wb");
			if (!out)
				return Status::WriteFailed;
			u64 size = 0;
			zip_int64_t got;
			// libzip checks the contents once they are read to their end.
			while ((got = zip_fread(entry.get(), buffer.data(), buffer.size())) > 0)
			{
				if (watcher.stopped())
					return Status::Stopped;
				size += got;
				if (size > stat.size)
					return Status::Damaged;
				if (std::fwrite(buffer.data(), 1, got, out.get()) != static_cast<size_t>(got))
					return Status::WriteFailed;
				done += got;
				watcher.progress(done, total);
			}
			if (got < 0 || size != stat.size)
				return Status::Damaged;
			if (std::fclose(out.release()) != 0)
				return Status::WriteFailed;
			// A .mc2 or .bin card older than what a killed session left next to it is overwritten with that.
			if (path.ends_with(".mc2") || path.ends_with(".bin"))
				return Status::Done;
			const utimbuf times = {stat.mtime, stat.mtime};
			utime(path.c_str(), &times);
			return Status::Done;
		};
		const auto same = [](const std::string& a, const std::string& b) {
			std::string hash_a, hash_b;
			return MemcardBackup::HashCard(a, &hash_a) && MemcardBackup::HashCard(b, &hash_b) && hash_a == hash_b;
		};

		Result result;
		// One that cannot be put back never stops the rest, unless the device is full.
		const auto count = [&](Status status, int& restored) {
			if (status == Status::WriteFailed && !IsFull(staging, 128 * 1024 * 1024))
				result.failed++;
			else if (status == Status::Damaged)
				result.damaged++;
			else if (status == Status::Done)
				restored++;
			else
				result.status = status == Status::WriteFailed ? Status::NoSpace : status;
			return result.status == Status::Done;
		};
		for (const auto& [card, entries] : cards)
		{
			const std::string staged = Path::Combine(staging, card);
			Status status = Status::Done;
			for (size_t i = 0; i < entries.size() && status == Status::Done; i++)
				status = unpack(entries[i], Path::Combine(staging, std::string_view(entries[i].name).substr(CARDS.size())));
			if (status == Status::Done && MemcardBackup::Verify(staged) != MemcardBackup::Health::Good)
				status = Status::Damaged;
			if (status == Status::Done && !same(store.CardPath(card), staged) && !store.Replace(card, staged, watcher.stopped).ok)
				status = watcher.stopped() ? Status::Stopped : Status::WriteFailed;
			if (!count(status, result.cards))
				return result;
		}
		for (const auto& [name, stat] : states)
		{
			const std::string staged = Path::Combine(staging, name);
			Status status = unpack(stat, staged);
			bool settled = status != Status::Done;
			for (int slot = IsShown(name) ? 0 : 1; slot <= STATE_SLOTS && !settled; slot++)
			{
				const std::string target = slot == 0 ? name : fmt::format("{}{:02d}.p2s", name.substr(0, name.find(").") + 2), slot);
				const std::string path = Path::Combine(states_dir, target);
				if (FileSystem::FileExists(path.c_str()))
				{
					settled = same(path, staged);
				}
				// A slot the backup has a state for is kept for that one.
				else if (slot == 0 || !states.contains(target))
				{
					settled = true;
					if (!FileSystem::RenamePath(staged.c_str(), path.c_str()))
						status = Status::WriteFailed;
				}
			}
			if (!settled)
				result.no_slot++;
			else if (!count(status, result.states))
				return result;
		}
		return result;
	}
} // namespace SavesArchive
