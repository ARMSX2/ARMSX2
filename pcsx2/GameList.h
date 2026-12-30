// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GameDatabase.h"

#include "common/Pcsx2Defs.h"

#include <ctime>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

class Error;
class ProgressCallback;

struct VMBootParameters;

namespace GameList
{
	enum class EntryType
	{
		PS2Disc,
		PS1Disc,
		ELF,
		Invalid,
		Arcade, // A Namco System 246/256 game (serial = its game ID, CRC 0): an .acgame, or a loose image with the ID in its name. Start it with ArcadeSetup::Service::Prepare().
		Count
	};

	enum class Region
	{
		NTSC_B,
		NTSC_C,
		NTSC_HK,
		NTSC_J,
		NTSC_K,
		NTSC_T,
		NTSC_U,
		Other,
		PAL_A,
		PAL_AU,
		PAL_AF,
		PAL_BE,
		PAL_E,
		PAL_F,
		PAL_FI,
		PAL_G,
		PAL_GR,
		PAL_I,
		PAL_IN,
		PAL_M,
		PAL_NL,
		PAL_NO,
		PAL_P,
		PAL_PL,
		PAL_R,
		PAL_S,
		PAL_SC,
		PAL_SW,
		PAL_SWI,
		PAL_UK,
		Count
	};

	using CompatibilityRating = GameDatabaseSchema::Compatibility;
	static constexpr u32 CompatibilityRatingCount = static_cast<u32>(GameDatabaseSchema::Compatibility::Perfect) + 1u;

	struct Entry
	{
		EntryType type = EntryType::PS2Disc;
		Region region = Region::Other;

		std::string path;
		std::string serial;
		std::string title;
		std::string title_sort;
		std::string title_en;
		bool title_is_custom = false; // the player gave the title; not in the cache
		u64 total_size = 0;
		std::time_t last_modified_time = 0;
		std::time_t last_played_time = 0;
		std::time_t total_played_time = 0;

		const std::string& GetTitle(bool force_en = false) const
		{
			return title_en.empty() || !force_en || title_is_custom ? title : title_en;
		}
		const std::string& GetTitleSort(bool force_en = false) const
		{
			// If there's a separate EN title, then title_sort is in the wrong language and we can't use it
			if (force_en && !title_en.empty())
				return GetTitle(force_en);
			return title_sort.empty() ? title : title_sort;
		}

		u32 crc = 0;

		CompatibilityRating compatibility_rating = CompatibilityRating::Unknown;

		__fi bool IsDisc() const { return (type == EntryType::PS1Disc || type == EntryType::PS2Disc); }
		__fi bool IsArcade() const { return type == EntryType::Arcade; }

		/// The serial in the names of this game's save states. A program file without a disc has no serial of its own: a
		/// running one goes by its file name.
		std::string GetSaveStateSerial() const;
	};

	const char* EntryTypeToString(EntryType type, bool translate);
	const char* RegionToString(Region region, bool translate);
	const char* RegionToFlagFilename(Region region);
	const char* EntryCompatibilityRatingToString(CompatibilityRating rating, bool translate);

	/// Fills in boot parameters (iso or elf) based on the game list entry.
	void FillBootParametersForEntry(VMBootParameters* params, const Entry* entry);

	/// Populates a game list entry struct with information from the iso/elf.
	/// Do *not* call while the system is running, it will mess with CDVD state. Hold the CDVD lock for a disc image.
	bool PopulateEntryFromPath(const std::string& path, GameList::Entry* entry);

	/// PopulateEntryFromPath() for a caller that does not hold the CDVD lock, which must not be the CPU thread or one that
	/// draws. Takes the lock for a file that is read through the disc reader. A game that is booting or running keeps it, so
	/// that fails at once then. Otherwise waits up to CDVD_LOCK_WAIT for another image that is being read, or for a game
	/// that is closing.
	bool IdentifyPath(const std::string& path, GameList::Entry* entry);

	// Game list access. It's the caller's responsibility to hold the lock while manipulating the entry in any way.
	std::unique_lock<std::recursive_mutex> GetLock();
	const Entry* GetEntryByIndex(u32 index);
	const Entry* GetEntryForPath(const char* path);
	const Entry* GetEntryByCRC(u32 crc);
	const Entry* GetEntryBySerialAndCRC(const std::string_view serial, u32 crc);
	u32 GetEntryCount();

	/// Populates the game list with files in the configured directories.
	/// If invalidate_cache is set, all files will be re-scanned.
	/// If only_cache is set, no new files will be scanned, only those present in the cache.
	void Refresh(bool invalidate_cache, bool only_cache = false, ProgressCallback* progress = nullptr);

	/// Re-scans a single entry in the game list. Returns false while something else reads a disc: a running game, or a scan.
	/// The next scan then reads the file again, though it has not changed. A file that is gone or excluded has nothing to scan,
	/// which is no failure.
	bool RescanPath(const std::string& path);

	/// Looks up the serial (GetSaveStateSerial) and CRC for a game in the most efficient manner possible (i.e. cache or scan).
	/// A scan waits for the CDVD lock, so the caller must not hold it.
	bool GetSerialAndCRCForFilename(const char* filename, std::string* serial, u32* crc);

	/// Add played time for the specified serial.
	void AddPlayedTimeForSerial(const std::string& serial, std::time_t last_time, std::time_t add_time);
	bool ClearPlayedTimeForSerial(const std::string& serial);

	/// Reads the history once, including games outside the scanned directories.
	void EnumeratePlayedTime(const std::function<void(const std::string& serial, std::time_t total, std::time_t last)>& visit);

	/// Returns the total time played for a game. Requires the game to be scanned in the list.
	std::time_t GetCachedPlayedTimeForSerial(const std::string& serial);

	/// Returns the total time played for a game, read from the played-time file.
	std::time_t GetPlayedTimeForSerial(const std::string& serial);

	/// Formats a timestamp to something human readable (e.g. Today, Yesterday, 10/11/12).
	std::string FormatTimestamp(std::time_t timestamp);

	/// Formats a timespan to something human readable (e.g. 1h2m3s or 1 hour).
	std::string FormatTimespan(const std::time_t timespan, const bool long_format = false);

	std::string GetCoverImagePathForEntry(const Entry* entry);
	std::string GetNewCoverImagePathForEntry(const Entry* entry, const char* new_filename, bool use_serial = false);

	/// Downloads covers using the specified URL templates. By default, covers are saved by title, but this can be changed with
	/// the use_serial parameter. save_callback optionall takes the entry and the path the new cover is saved to.
	bool DownloadCovers(const std::vector<std::string>& url_templates, bool use_serial = false, ProgressCallback* progress = nullptr,
		std::function<void(const Entry*, std::string)> save_callback = {});

	// Custom properties support. Saving one changes the listed game and the cache, and reads no disc. During a full rescan
	// neither has a game that the scan has yet to come to; the scan lists that game with what was saved.
	void CheckCustomAttributesForPath(const std::string& path, bool& has_custom_title, bool& has_custom_region);
	/// False when the edit could not be saved. The game keeps the title and region it had.
	bool SaveCustomTitleForPath(const std::string& path, const std::string& custom_title, Error* error = nullptr);
	bool SaveCustomRegionForPath(const std::string& path, int custom_region, Error* error = nullptr);
	/// The game's title in the list, or nothing when it is not listed. `is_custom` says whether the player gave it.
	std::string GetCustomTitleForPath(const std::string& path, bool* is_custom = nullptr);
} // namespace GameList
