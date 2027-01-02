// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "Arcade/AcGameFile.h"
#include "Arcade/ArcadeFiles.h"
#include "CDVD/CDVD.h"
#include "Elfheader.h"
#include "GameList.h"
#include "Host.h"
#include "INISettingsInterface.h"
#include "VMManager.h"

#include "common/Assertions.h"
#include "common/Console.h"
#include "common/FileSystem.h"
#include "common/Error.h"
#include "common/HTTPDownloader.h"
#include "common/HeterogeneousContainers.h"
#include "common/Path.h"
#include "common/ProgressCallback.h"
#include "common/ScopedGuard.h"
#include "common/StringUtil.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <string_view>
#include <utility>

#ifdef _WIN32
#include "common/RedtapeWindows.h"
#endif

namespace GameList
{
	enum : u32
	{
		GAME_LIST_CACHE_SIGNATURE = 0x45434C47,
		GAME_LIST_CACHE_VERSION = 34,


		PLAYED_TIME_SERIAL_LENGTH = 32,
		PLAYED_TIME_LAST_TIME_LENGTH = 20, // uint64
		PLAYED_TIME_TOTAL_TIME_LENGTH = 20, // uint64
		PLAYED_TIME_LINE_LENGTH = PLAYED_TIME_SERIAL_LENGTH + 1 + PLAYED_TIME_LAST_TIME_LENGTH + 1 + PLAYED_TIME_TOTAL_TIME_LENGTH,
	};

	// A scan takes a file from the cache only while its modification time is the one it was scanned with. No file has this one.
	static constexpr std::time_t MARKED_FOR_NEXT_SCAN = -1;

	struct PlayedTimeEntry
	{
		std::time_t last_played_time;
		std::time_t total_played_time;
	};

	using CacheMap = UnorderedStringMap<Entry>;
	using PlayedTimeMap = UnorderedStringMap<PlayedTimeEntry>;

	static bool IsScannableFilename(const std::string_view path);

	static bool GetIsoSerialAndCRC(const std::string& path, s32* disc_type, std::string* serial, u32* crc);
	static Region ParseDatabaseRegion(const std::string_view db_region);
	static bool GetElfListEntry(const std::string& path, GameList::Entry* entry);
	static bool GetArcadeListEntry(const std::string& path, GameList::Entry* entry);
	static bool GetIsoListEntry(const std::string& path, GameList::Entry* entry);

	static void SetDefaultTitleAndRegion(GameList::Entry* entry);
	static void ApplyCustomTitleAndRegion(GameList::Entry* entry);
	static void UpdateCustomTitleAndRegion(const std::string& path, std::unique_ptr<INISettingsInterface> custom_attributes_ini);

	static GameList::Entry* FindListedOrCachedEntry(const std::string& path);
	static void MarkForNextScan(const std::string& path);
	static bool GetGameListEntryFromCache(const std::string& path, GameList::Entry* entry);
	static void ScanDirectory(const char* path, bool recursive, bool only_cache, const std::vector<std::string>& excluded_paths,
		const PlayedTimeMap& played_time_map, ProgressCallback* progress);
	static bool AddFileFromCache(const std::string& path, std::time_t timestamp, bool only_cache, const PlayedTimeMap& played_time_map);
	static bool ScanFile(std::string path, std::time_t timestamp, std::unique_lock<std::recursive_mutex>& lock,
		const PlayedTimeMap& played_time_map);

	static void LoadCache();
	static bool LoadEntriesFromCache(std::FILE* stream);
	static bool OpenCacheForWriting();
	static bool WriteEntryToCache(const GameList::Entry* entry);
	static void CloseCacheFileStream();
	static void DeleteCacheFile();
	static void RewriteCacheFile();

	static std::string GetPlayedTimeFile();
	static bool ParsePlayedTimeLine(char* line, std::string& serial, PlayedTimeEntry& entry);
	static std::string MakePlayedTimeLine(const std::string& serial, const PlayedTimeEntry& entry);
	static PlayedTimeMap LoadPlayedTimeMap(const std::string& path);
	static std::optional<PlayedTimeEntry> UpdatePlayedTimeFile(
		const std::string& path, const std::string& serial, std::time_t last_time, std::time_t add_time);

	static std::string GetCustomPropertiesFile();
	static std::unique_ptr<INISettingsInterface> LoadCustomProperties(bool* readable = nullptr);
	static void ReadCustomProperties();

	static std::string EncodeIniKey(const std::string_view& input);
} // namespace GameList

static std::vector<GameList::Entry> s_entries;
static std::recursive_mutex s_mutex; // guards everything here
static GameList::CacheMap s_cache_map; // the cached entries a scan has not come to yet, or never came to because it was cancelled
static std::FILE* s_cache_write_stream = nullptr;
static std::unique_ptr<INISettingsInterface> s_custom_attributes_ini; // the player's titles and regions: read when a scan starts, replaced by every edit

const char* GameList::EntryTypeToString(EntryType type, bool translate)
{
	static constexpr std::array<const char*, static_cast<int>(EntryType::Count)> names = {
		TRANSLATE_NOOP("GameList", "PS2 Disc"),
		TRANSLATE_NOOP("GameList", "PS1 Disc"),
		TRANSLATE_NOOP("GameList", "ELF"),
		TRANSLATE_NOOP("GameList", "Invalid"),
		TRANSLATE_NOOP("GameList", "Arcade"),
	};

	const char* name = names.at(static_cast<int>(type));
	if (translate)
		name = TRANSLATE("GameList", name);

	return name;
}

const char* GameList::RegionToString(Region region, bool translate)
{
	static constexpr std::array<const char*, static_cast<int>(Region::Count)> names = {
		TRANSLATE_NOOP("GameList", "NTSC-B"),
		TRANSLATE_NOOP("GameList", "NTSC-C"),
		TRANSLATE_NOOP("GameList", "NTSC-HK"),
		TRANSLATE_NOOP("GameList", "NTSC-J"),
		TRANSLATE_NOOP("GameList", "NTSC-K"),
		TRANSLATE_NOOP("GameList", "NTSC-T"),
		TRANSLATE_NOOP("GameList", "NTSC-U"),
		TRANSLATE_NOOP("GameList", "Other"),
		TRANSLATE_NOOP("GameList", "PAL-A"),
		TRANSLATE_NOOP("GameList", "PAL-AF"),
		TRANSLATE_NOOP("GameList", "PAL-AU"),
		TRANSLATE_NOOP("GameList", "PAL-BE"),
		TRANSLATE_NOOP("GameList", "PAL-E"),
		TRANSLATE_NOOP("GameList", "PAL-F"),
		TRANSLATE_NOOP("GameList", "PAL-FI"),
		TRANSLATE_NOOP("GameList", "PAL-G"),
		TRANSLATE_NOOP("GameList", "PAL-GR"),
		TRANSLATE_NOOP("GameList", "PAL-I"),
		TRANSLATE_NOOP("GameList", "PAL-IN"),
		TRANSLATE_NOOP("GameList", "PAL-M"),
		TRANSLATE_NOOP("GameList", "PAL-NL"),
		TRANSLATE_NOOP("GameList", "PAL-NO"),
		TRANSLATE_NOOP("GameList", "PAL-P"),
		TRANSLATE_NOOP("GameList", "PAL-PL"),
		TRANSLATE_NOOP("GameList", "PAL-R"),
		TRANSLATE_NOOP("GameList", "PAL-S"),
		TRANSLATE_NOOP("GameList", "PAL-SC"),
		TRANSLATE_NOOP("GameList", "PAL-SW"),
		TRANSLATE_NOOP("GameList", "PAL-SWI"),
		TRANSLATE_NOOP("GameList", "PAL-UK"),
	};

	const char* name = names.at(static_cast<int>(region));
	if (translate)
		name = TRANSLATE("GameList", name);

	return name;
}

const char* GameList::RegionToFlagFilename(Region region)
{
	static constexpr std::array<const char*, static_cast<int>(Region::Count)> flag_names = {
		"br",  // NTSC-B
		"cn",  // NTSC-C
		"hk",  // NTSC-HK
		"jp",  // NTSC-J
		"kr",  // NTSC-K
		"tw",  // NTSC-T
		"us",  // NTSC-U
		"Other",  // Other
		"au",  // PAL-A
		"za",  // PAL-AF
		"at",  // PAL-AU
		"be",  // PAL-BE
		"eu",  // PAL-E
		"fr",  // PAL-F
		"fi",  // PAL-FI
		"de",  // PAL-G
		"gr",  // PAL-GR
		"it",  // PAL-I
		"in",  // PAL-IN
		"eu",  // PAL-M
		"nl",  // PAL-NL
		"no",  // PAL-NO
		"pt",  // PAL-P
		"pl",  // PAL-PL
		"ru",  // PAL-R
		"es",  // PAL-S
		"scn",  // PAL-SC
		"se",  // PAL-SW
		"ch",  // PAL-SWI
		"gb",  // PAL-UK
	};

	return flag_names.at(static_cast<int>(region));
}

const char* GameList::EntryCompatibilityRatingToString(CompatibilityRating rating, bool translate)
{
	const char* name = "";
	switch (rating)
	{
		case CompatibilityRating::Unknown:
			name = TRANSLATE_NOOP("GameList", "Unknown");
			break;
		case CompatibilityRating::Nothing:
			name = TRANSLATE_NOOP("GameList", "Nothing");
			break;
		case CompatibilityRating::Intro:
			name = TRANSLATE_NOOP("GameList", "Intro");
			break;
		case CompatibilityRating::Menu:
			name = TRANSLATE_NOOP("GameList", "Menu");
			break;
		case CompatibilityRating::InGame:
			name = TRANSLATE_NOOP("GameList", "In-Game");
			break;
		case CompatibilityRating::Playable:
			name = TRANSLATE_NOOP("GameList", "Playable");
			break;
		case CompatibilityRating::Perfect:
			name = TRANSLATE_NOOP("GameList", "Perfect");
			break;
		default:
			return "";
	}

	if (translate)
		name = TRANSLATE("GameList", name);

	return name;
}

bool GameList::IsScannableFilename(const std::string_view path)
{
	// Scan the image itself once. A cue sheet is an alias for a sibling image.
	if (StringUtil::EndsWithNoCase(path, ".cue"))
		return false;
	return VMManager::IsDiscFileName(path) || VMManager::IsElfFileName(path) || VMManager::IsArcadeGameFileName(path);
}

void GameList::FillBootParametersForEntry(VMBootParameters* params, const Entry* entry)
{
	if (entry->type == GameList::EntryType::PS1Disc || entry->type == GameList::EntryType::PS2Disc)
	{
		params->filename = entry->path;
		params->source_type = CDVD_SourceType::Iso;
		params->elf_override.clear();
	}
	else if (entry->type == GameList::EntryType::ELF)
	{
		params->filename = VMManager::GetDiscOverrideFromGameSettings(entry->path);
		params->source_type = params->filename.empty() ? CDVD_SourceType::NoDisc : CDVD_SourceType::Iso;
		params->elf_override = entry->path;
	}
	else if (entry->type == GameList::EntryType::Arcade)
	{
		// The .acgame names the board's files itself. A source type would take the boot away from the arcade
		// branch of VMManager::Initialize, which only looks at the file name when none is given.
		params->filename = entry->path;
		params->source_type.reset();
		params->elf_override.clear();
	}
	else
	{
		params->filename.clear();
		params->source_type = CDVD_SourceType::NoDisc;
		params->elf_override.clear();
	}
}

bool GameList::GetIsoSerialAndCRC(const std::string& path, s32* disc_type, std::string* serial, u32* crc)
{
	Error error;

	// This isn't great, we really want to make it all thread-local...
	CDVD = &CDVDapi_Iso;
	if (!CDVD->open(path, &error))
	{
		Console.Error(fmt::format("(GameList::GetIsoSerialAndCRC) CDVD open of '{}' failed: {}", path, error.GetDescription()));
		return false;
	}

	// TODO: we could include the version in the game list?
	*disc_type = DoCDVDdetectDiskType();
	cdvdGetDiscInfo(serial, nullptr, nullptr, nullptr, crc, nullptr);
	DoCDVDclose();
	return true;
}

bool GameList::GetElfListEntry(const std::string& path, GameList::Entry* entry)
{
	ElfObject eo;
	if (!eo.OpenFile(path, false, nullptr))
	{
		Console.Error("Failed to parse ELF '%s'", path.c_str());
		return false;
	}

	entry->path = path;
	entry->serial.clear();
	entry->title = Path::GetFileTitle(path);
	entry->region = Region::Other;
	entry->type = EntryType::ELF;
	entry->compatibility_rating = CompatibilityRating::Unknown;
	entry->crc = eo.GetCRC();
	entry->total_size = eo.GetSize();

	std::string disc_path(VMManager::GetDiscOverrideFromGameSettings(path));
	if (!disc_path.empty())
	{
		s32 disc_type;
		u32 disc_crc;
		if (GetIsoSerialAndCRC(disc_path, &disc_type, &entry->serial, &disc_crc))
		{
			// use serial/region/compat info from the db
			if (const GameDatabaseSchema::GameEntry* db_entry = GameDatabase::findGame(entry->serial))
			{
				entry->compatibility_rating = db_entry->compat;
				entry->region = ParseDatabaseRegion(db_entry->region);
			}
		}
	}

	return true;
}

bool GameList::GetArcadeListEntry(const std::string& path, GameList::Entry* entry)
{
	FILESYSTEM_STAT_DATA sd;
	if (!FileSystem::StatFile(path.c_str(), &sd))
		return false;

	const std::optional<Arcade::AcGameInfo> game =
		VMManager::IsArcadeGameFileName(path) ? Arcade::ReadAcGameInfo(path) : Arcade::ReadLooseImageInfo(path);
	if (!game.has_value())
	{
		// A file that is no arcade game is cached as invalid, so it is not read again on every scan.
		entry->type = EntryType::Invalid;
		entry->path = path;
		entry->total_size = 0;
		entry->compatibility_rating = CompatibilityRating::Unknown;
		entry->title.clear();
		entry->region = Region::Other;
		return true;
	}

	entry->type = EntryType::Arcade;
	entry->path = path;
	entry->serial = game->gameid;
	entry->crc = 0;
	entry->compatibility_rating = CompatibilityRating::Unknown;
	entry->region = Region::Other;

	const GameDatabaseSchema::GameEntry* db_entry = GameDatabase::findGame(game->gameid);
	if (db_entry)
	{
		entry->compatibility_rating = db_entry->compat;
		entry->region = ParseDatabaseRegion(db_entry->region);
	}
	if (!game->name.empty())
	{
		entry->title = game->name;
	}
	else if (db_entry && !db_entry->name.empty())
	{
		entry->title = db_entry->name;
		entry->title_sort = db_entry->name_sort;
		entry->title_en = db_entry->name_en;
	}
	else
	{
		entry->title = Path::GetFileTitle(path);
	}

	// A game's size is its media image's, 0 when that is missing. It is still listed, and booting it says what
	// is missing.
	FILESYSTEM_STAT_DATA media_stat;
	entry->total_size = FileSystem::StatFile(game->media_path.c_str(), &media_stat) ? static_cast<u64>(media_stat.Size) : 0;
	return true;
}

GameList::Region GameList::ParseDatabaseRegion(const std::string_view db_region)
{
	// clang-format off
						////// NTSC //////
						//////////////////
	if (db_region.starts_with("NTSC-B"))
		return Region::NTSC_B;
	else if (db_region.starts_with("NTSC-C"))
		return Region::NTSC_C;
	else if (db_region.starts_with("NTSC-HK"))
		return Region::NTSC_HK;
	else if (db_region.starts_with("NTSC-J"))
		return Region::NTSC_J;
	else if (db_region.starts_with("NTSC-K"))
		return Region::NTSC_K;
	else if (db_region.starts_with("NTSC-T"))
		return Region::NTSC_T;
	else if (db_region.starts_with("NTSC-U"))
		return Region::NTSC_U;
						////// PAL //////
						//////////////////
	else if (db_region.starts_with("PAL-AF"))
		return Region::PAL_AF;
	else if (db_region.starts_with("PAL-AU"))
		return Region::PAL_AU;
	else if (db_region.starts_with("PAL-A"))
		return Region::PAL_A;
	else if (db_region.starts_with("PAL-BE"))
		return Region::PAL_BE;
	else if (db_region.starts_with("PAL-E"))
		return Region::PAL_E;
	else if (db_region.starts_with("PAL-FI"))
		return Region::PAL_FI;
	else if (db_region.starts_with("PAL-F"))
		return Region::PAL_F;
	else if (db_region.starts_with("PAL-GR"))
		return Region::PAL_GR;
	else if (db_region.starts_with("PAL-G"))
		return Region::PAL_G;
	else if (db_region.starts_with("PAL-IN"))
		return Region::PAL_IN;
	else if (db_region.starts_with("PAL-I"))
		return Region::PAL_I;
	else if (db_region.starts_with("PAL-M"))
		return Region::PAL_M;
	else if (db_region.starts_with("PAL-NL"))
		return Region::PAL_NL;
	else if (db_region.starts_with("PAL-NO"))
		return Region::PAL_NO;
	else if (db_region.starts_with("PAL-PL"))
		return Region::PAL_PL;
	else if (db_region.starts_with("PAL-P"))
		return Region::PAL_P;
	else if (db_region.starts_with("PAL-R"))
		return Region::PAL_R;
	else if (db_region.starts_with("PAL-SC"))
		return Region::PAL_SC;
	else if (db_region.starts_with("PAL-SWI"))
		return Region::PAL_SWI;
	else if (db_region.starts_with("PAL-SW"))
		return Region::PAL_SW;
	else if (db_region.starts_with("PAL-S"))
		return Region::PAL_S;
	else if (db_region.starts_with("PAL-UK"))
		return Region::PAL_UK;
	else
		return Region::Other;
	// clang-format on
}

bool GameList::GetIsoListEntry(const std::string& path, GameList::Entry* entry)
{
	FILESYSTEM_STAT_DATA sd;
	if (!FileSystem::StatFile(path.c_str(), &sd))
		return false;

	s32 disc_type;
	if (!GetIsoSerialAndCRC(path, &disc_type, &entry->serial, &entry->crc))
		return false;

	switch (disc_type)
	{
		case CDVD_TYPE_PSCD:
		case CDVD_TYPE_PSCDDA:
			entry->type = EntryType::PS1Disc;
			break;

		case CDVD_TYPE_PS2CD:
		case CDVD_TYPE_PS2CDDA:
		case CDVD_TYPE_PS2DVD:
			entry->type = EntryType::PS2Disc;
			break;

		case CDVD_TYPE_ILLEGAL:
		default:
		{
			// Create empty invalid entry, so we don't repeatedly scan it every time.
			entry->type = EntryType::Invalid;
			entry->path = path;
			entry->total_size = 0;
			entry->compatibility_rating = CompatibilityRating::Unknown;
			entry->title.clear();
			entry->region = Region::Other;
			return true;
		}
	}

	entry->path = path;
	entry->total_size = sd.Size;
	entry->compatibility_rating = CompatibilityRating::Unknown;

	if (const GameDatabaseSchema::GameEntry* db_entry = GameDatabase::findGame(entry->serial))
	{
		entry->title = std::move(db_entry->name);
		entry->title_sort = std::move(db_entry->name_sort);
		entry->title_en = std::move(db_entry->name_en);
		entry->compatibility_rating = db_entry->compat;
		entry->region = ParseDatabaseRegion(db_entry->region);
	}
	else
	{
		entry->title = Path::GetFileTitle(path);
		entry->region = Region::Other;
	}

	return true;
}

bool GameList::PopulateEntryFromPath(const std::string& path, GameList::Entry* entry)
{
	if (VMManager::IsElfFileName(path.c_str()))
		return GetElfListEntry(path, entry);
	else if (VMManager::IsArcadeGameFileName(path) || !Arcade::LooseImageGameId(path).empty())
		return GetArcadeListEntry(path, entry);
	else
		return GetIsoListEntry(path, entry);
}

bool GameList::IdentifyPath(const std::string& path, GameList::Entry* entry)
{
	// A disc image is read through the one CDVD, which a game reads its own disc through: opening another image there
	// closes the game's. An ELF is read from its own file, and through the CDVD only when the player gave it a disc.
	if (VMManager::IsElfFileName(path) && VMManager::GetDiscOverrideFromGameSettings(path).empty())
		return PopulateEntryFromPath(path, entry);

	const VMState state = VMManager::GetState();
	const bool game_keeps_disc = (state != VMState::Shutdown && state != VMState::Stopping);
	if (!cdvdLock(nullptr, game_keeps_disc ? std::chrono::milliseconds::zero() : CDVD_LOCK_WAIT))
		return false;
	ScopedGuard unlock_cdvd = &cdvdUnlock;

	return PopulateEntryFromPath(path, entry);
}

bool GameList::GetGameListEntryFromCache(const std::string& path, GameList::Entry* entry)
{
	auto iter = s_cache_map.find(path);
	if (iter == s_cache_map.end())
		return false;

	*entry = std::move(iter->second);
	s_cache_map.erase(iter);
	return true;
}

static bool ReadString(std::FILE* stream, std::string* dest)
{
	u32 size;
	if (std::fread(&size, sizeof(size), 1, stream) != 1)
		return false;

	dest->resize(size);
	if (size > 0 && std::fread(dest->data(), size, 1, stream) != 1)
		return false;

	return true;
}

static bool ReadU8(std::FILE* stream, u8* dest)
{
	return std::fread(dest, sizeof(u8), 1, stream) > 0;
}

static bool ReadU32(std::FILE* stream, u32* dest)
{
	return std::fread(dest, sizeof(u32), 1, stream) > 0;
}

static bool ReadU64(std::FILE* stream, u64* dest)
{
	return std::fread(dest, sizeof(u64), 1, stream) > 0;
}

static bool WriteString(std::FILE* stream, const std::string& str)
{
	const u32 size = static_cast<u32>(str.size());
	return (std::fwrite(&size, sizeof(size), 1, stream) > 0 && (size == 0 || std::fwrite(str.data(), size, 1, stream) > 0));
}

static bool WriteU8(std::FILE* stream, u8 dest)
{
	return std::fwrite(&dest, sizeof(u8), 1, stream) > 0;
}

static bool WriteU32(std::FILE* stream, u32 dest)
{
	return std::fwrite(&dest, sizeof(u32), 1, stream) > 0;
}

static bool WriteU64(std::FILE* stream, u64 dest)
{
	return std::fwrite(&dest, sizeof(u64), 1, stream) > 0;
}

bool GameList::LoadEntriesFromCache(std::FILE* stream)
{
	u32 file_signature, file_version;
	s64 start_pos, file_size;
	if (!ReadU32(stream, &file_signature) || !ReadU32(stream, &file_version) || file_signature != GAME_LIST_CACHE_SIGNATURE ||
		file_version != GAME_LIST_CACHE_VERSION || (start_pos = FileSystem::FTell64(stream)) < 0 ||
		FileSystem::FSeek64(stream, 0, SEEK_END) != 0 || (file_size = FileSystem::FTell64(stream)) < 0 ||
		FileSystem::FSeek64(stream, start_pos, SEEK_SET) != 0)
	{
		Console.Warning("Game list cache is corrupted");
		return false;
	}

	while (FileSystem::FTell64(stream) != file_size)
	{
		std::string path;
		GameList::Entry ge;

		u8 type;
		u8 region;
		u8 compatibility_rating;
		u64 last_modified_time;

		if (!ReadString(stream, &path) || !ReadString(stream, &ge.serial) || !ReadString(stream, &ge.title) || !ReadString(stream, &ge.title_sort) ||
			!ReadString(stream, &ge.title_en) || !ReadU8(stream, &type) || !ReadU8(stream, &region) || !ReadU64(stream, &ge.total_size) ||
			!ReadU64(stream, &last_modified_time) || !ReadU32(stream, &ge.crc) || !ReadU8(stream, &compatibility_rating) ||
			region >= static_cast<u8>(Region::Count) || type >= static_cast<u8>(EntryType::Count) ||
			compatibility_rating > static_cast<u8>(CompatibilityRating::Perfect))
		{
			Console.Warning("Game list cache entry is corrupted");
			return false;
		}

		ge.path = path;
		ge.region = static_cast<Region>(region);
		ge.type = static_cast<EntryType>(type);
		ge.compatibility_rating = static_cast<CompatibilityRating>(compatibility_rating);
		ge.last_modified_time = static_cast<std::time_t>(last_modified_time);

		auto iter = s_cache_map.find(ge.path);
		if (iter != s_cache_map.end())
			iter->second = std::move(ge);
		else
			s_cache_map.emplace(std::move(path), std::move(ge));
	}

	return true;
}

static std::string GetCacheFilename()
{
	return Path::Combine(EmuFolders::Cache, "gamelist.cache");
}

void GameList::LoadCache()
{
	const std::string cache_filename(GetCacheFilename());
	auto stream = FileSystem::OpenManagedCFile(cache_filename.c_str(), "rb");
	if (!stream)
		return;

	if (!LoadEntriesFromCache(stream.get()))
	{
		Console.Warning("Deleting corrupted cache file '%s'", cache_filename.c_str());
		stream.reset();
		s_cache_map.clear();
		DeleteCacheFile();
		return;
	}
}

bool GameList::OpenCacheForWriting()
{
	const std::string cache_filename(GetCacheFilename());
	if (cache_filename.empty())
		return false;

	pxAssert(!s_cache_write_stream);
	s_cache_write_stream = FileSystem::OpenCFile(cache_filename.c_str(), "r+b");
	if (s_cache_write_stream)
	{
		// check the header
		u32 signature, version;
		if (ReadU32(s_cache_write_stream, &signature) && signature == GAME_LIST_CACHE_SIGNATURE &&
			ReadU32(s_cache_write_stream, &version) && version == GAME_LIST_CACHE_VERSION &&
			FileSystem::FSeek64(s_cache_write_stream, 0, SEEK_END) == 0)
		{
			return true;
		}

		std::fclose(s_cache_write_stream);
	}

	Console.WriteLn("Creating new game list cache file: '%s'", cache_filename.c_str());

	s_cache_write_stream = FileSystem::OpenCFile(cache_filename.c_str(), "w+b");
	if (!s_cache_write_stream)
		return false;


	// new cache file, write header
	if (!WriteU32(s_cache_write_stream, GAME_LIST_CACHE_SIGNATURE) || !WriteU32(s_cache_write_stream, GAME_LIST_CACHE_VERSION))
	{
		Console.Error("Failed to write game list cache header");
		std::fclose(s_cache_write_stream);
		s_cache_write_stream = nullptr;
		FileSystem::DeleteFilePath(cache_filename.c_str());
		return false;
	}

	return true;
}

bool GameList::WriteEntryToCache(const Entry* entry)
{
	bool result = true;
	result &= WriteString(s_cache_write_stream, entry->path);
	result &= WriteString(s_cache_write_stream, entry->serial);
	result &= WriteString(s_cache_write_stream, entry->title);
	result &= WriteString(s_cache_write_stream, entry->title_sort);
	result &= WriteString(s_cache_write_stream, entry->title_en);
	result &= WriteU8(s_cache_write_stream, static_cast<u8>(entry->type));
	result &= WriteU8(s_cache_write_stream, static_cast<u8>(entry->region));
	result &= WriteU64(s_cache_write_stream, entry->total_size);
	result &= WriteU64(s_cache_write_stream, static_cast<u64>(entry->last_modified_time));
	result &= WriteU32(s_cache_write_stream, entry->crc);
	result &= WriteU8(s_cache_write_stream, static_cast<u8>(entry->compatibility_rating));

	// flush after each entry, that way we don't end up with a corrupted file if we crash scanning.
	if (result)
		result = (std::fflush(s_cache_write_stream) == 0);

	return result;
}

void GameList::CloseCacheFileStream()
{
	if (!s_cache_write_stream)
		return;

	std::fclose(s_cache_write_stream);
	s_cache_write_stream = nullptr;
}

void GameList::DeleteCacheFile()
{
	pxAssert(!s_cache_write_stream);

	const std::string cache_filename(GetCacheFilename());
	if (cache_filename.empty() || !FileSystem::FileExists(cache_filename.c_str()))
		return;

	if (FileSystem::DeleteFilePath(cache_filename.c_str()))
		Console.WriteLn("Deleted game list cache '%s'", cache_filename.c_str());
	else
		Console.Warning("Failed to delete game list cache '%s'", cache_filename.c_str());
}

void GameList::RewriteCacheFile()
{
	CloseCacheFileStream();
	DeleteCacheFile();

	if (OpenCacheForWriting())
	{
		for (const GameList::Entry& entry : s_entries)
			WriteEntryToCache(&entry);
		for (const auto& [path, entry] : s_cache_map)
			WriteEntryToCache(&entry);

		CloseCacheFileStream();
	}
}

static bool IsPathExcluded(const std::vector<std::string>& excluded_paths, const std::string& path)
{
	return std::find_if(excluded_paths.begin(), excluded_paths.end(), [&path](const std::string& entry) { return !entry.empty() && path.starts_with(entry); }) != excluded_paths.end();
}

void GameList::ScanDirectory(const char* path, bool recursive, bool only_cache, const std::vector<std::string>& excluded_paths,
	const PlayedTimeMap& played_time_map, ProgressCallback* progress)
{
	Console.WriteLn("Scanning %s%s", path, recursive ? " (recursively)" : "");

	progress->PushState();

	if (recursive)
		progress->SetStatusText(
			fmt::format(TRANSLATE_FS("GameList", "Scanning directory {} (recursively)..."), path).c_str());
	else
		progress->SetStatusText(
			fmt::format(TRANSLATE_FS("GameList", "Scanning directory {}..."), path).c_str());

	FileSystem::FindResultsArray files;
	FileSystem::FindFiles(path, "*",
		recursive ? (FILESYSTEM_FIND_FILES | FILESYSTEM_FIND_HIDDEN_FILES | FILESYSTEM_FIND_RECURSIVE) :
					(FILESYSTEM_FIND_FILES | FILESYSTEM_FIND_HIDDEN_FILES),
		&files, progress);

	u32 files_scanned = 0;
	progress->SetProgressRange(static_cast<u32>(files.size()));
	progress->SetProgressValue(0);

	// An arcade game's boot program, image and dongle are parts of a game, not discs or ELFs of their own. The one
	// exception is the image of a game with no .acgame, which is the game.
	const Arcade::SetClaims arcade_claims(files);

	for (FILESYSTEM_FIND_DATA& ffd : files)
	{
		files_scanned++;

		if (progress->IsCancelled() || !GameList::IsScannableFilename(ffd.FileName) || IsPathExcluded(excluded_paths, ffd.FileName) ||
			(arcade_claims.Owns(ffd.FileName) && !arcade_claims.IsLooseImage(ffd.FileName)))
		{
			continue;
		}

		std::unique_lock lock(s_mutex);
		if (GetEntryForPath(ffd.FileName.c_str()) || AddFileFromCache(ffd.FileName, ffd.ModificationTime, only_cache, played_time_map) ||
			only_cache)
		{
			continue;
		}

		const std::string_view filename = Path::GetFileName(ffd.FileName);
		progress->SetStatusText(fmt::format(TRANSLATE_FS("GameList", "Scanning {}..."), filename.data()).c_str());
		ScanFile(std::move(ffd.FileName), ffd.ModificationTime, lock, played_time_map);
		progress->SetProgressValue(files_scanned);
	}

	progress->SetProgressValue(files_scanned);
	progress->PopState();
}

bool GameList::AddFileFromCache(const std::string& path, std::time_t timestamp, bool only_cache, const PlayedTimeMap& played_time_map)
{
	Entry entry;
	if (!GetGameListEntryFromCache(path, &entry))
		return false;

	// A marked entry is out of date, but without a scan it is all there is. It stays marked.
	const bool marked = (entry.last_modified_time == MARKED_FOR_NEXT_SCAN);
	if (entry.last_modified_time != timestamp && !(only_cache && marked))
		return false;

	// Skip over invalid entries.
	if (entry.type == EntryType::Invalid)
		return true;

	auto iter = played_time_map.find(entry.serial);
	if (iter != played_time_map.end())
	{
		entry.last_played_time = iter->second.last_played_time;
		entry.total_played_time = iter->second.total_played_time;
	}

	// The cached title and region can be the ones a scan found, not the player's.
	ApplyCustomTitleAndRegion(&entry);

	s_entries.push_back(std::move(entry));
	return true;
}

bool GameList::ScanFile(std::string path, std::time_t timestamp, std::unique_lock<std::recursive_mutex>& lock,
	const PlayedTimeMap& played_time_map)
{
	// don't block UI while scanning
	lock.unlock();

	DevCon.WriteLn("Scanning '%s'...", path.c_str());

	Entry entry;
	if (!PopulateEntryFromPath(path, &entry))
		return false;

	entry.last_modified_time = timestamp;

	lock.lock();

	s_cache_map.erase(entry.path); // out of date now

	if (s_cache_write_stream || OpenCacheForWriting())
	{
		if (!WriteEntryToCache(&entry))
			Console.Warning("Failed to write entry '%s' to cache", entry.path.c_str());
	}

	if (entry.type == EntryType::Invalid)
	{
		// don't add invalid entries to list
		return true;
	}

	const auto iter = played_time_map.find(entry.serial);
	if (iter != played_time_map.end())
	{
		entry.last_played_time = iter->second.last_played_time;
		entry.total_played_time = iter->second.total_played_time;
	}

	ApplyCustomTitleAndRegion(&entry);

	// remove if present
	auto it = std::find_if(
		s_entries.begin(), s_entries.end(), [&entry](const Entry& existing_entry) { return (existing_entry.path == entry.path); });
	if (it != s_entries.end())
		s_entries.erase(it);

	s_entries.push_back(std::move(entry));
	return true;
}

std::unique_lock<std::recursive_mutex> GameList::GetLock()
{
	return std::unique_lock<std::recursive_mutex>(s_mutex);
}

const GameList::Entry* GameList::GetEntryByIndex(u32 index)
{
	return (index < s_entries.size()) ? &s_entries[index] : nullptr;
}

const GameList::Entry* GameList::GetEntryForPath(const char* path)
{
	const size_t path_length = std::strlen(path);
	for (const Entry& entry : s_entries)
	{
		if (entry.path.size() == path_length && StringUtil::Strcasecmp(entry.path.c_str(), path) == 0)
			return &entry;
	}

	return nullptr;
}

const GameList::Entry* GameList::GetEntryByCRC(u32 crc)
{
	for (const Entry& entry : s_entries)
	{
		if (entry.crc == crc)
			return &entry;
	}

	return nullptr;
}

const GameList::Entry* GameList::GetEntryBySerialAndCRC(const std::string_view serial, u32 crc)
{
	for (const Entry& entry : s_entries)
	{
		if (entry.crc == crc && StringUtil::compareNoCase(entry.serial, serial))
			return &entry;
	}

	return nullptr;
}

u32 GameList::GetEntryCount()
{
	return static_cast<u32>(s_entries.size());
}

void GameList::Refresh(bool invalidate_cache, bool only_cache, ProgressCallback* progress /* = nullptr */)
{
	if (!progress)
		progress = ProgressCallback::NullProgressCallback;

	Error cdvd_lock_error;
	if (!cdvdLock(&cdvd_lock_error))
	{
		progress->DisplayError(cdvd_lock_error.GetDescription().c_str());
		return;
	}

	ScopedGuard unlock_cdvd = &cdvdUnlock;

	// don't delete the old entries, since the frontend might still access them
	std::vector<Entry> old_entries;
	{
		std::unique_lock lock(s_mutex);
		s_cache_map.clear();
		if (invalidate_cache)
			DeleteCacheFile();
		else
			LoadCache();

		ReadCustomProperties();
		old_entries.swap(s_entries);
	}

	const std::vector<std::string> excluded_paths(Host::GetBaseStringListSetting("GameList", "ExcludedPaths"));
	const std::vector<std::string> dirs(Host::GetBaseStringListSetting("GameList", "Paths"));
	const std::vector<std::string> recursive_dirs(Host::GetBaseStringListSetting("GameList", "RecursivePaths"));
	const PlayedTimeMap played_time(LoadPlayedTimeMap(GetPlayedTimeFile()));

	if (!dirs.empty() || !recursive_dirs.empty())
	{
		progress->SetProgressRange(static_cast<u32>(dirs.size() + recursive_dirs.size()));
		progress->SetProgressValue(0);

		// we manually count it here, because otherwise pop state updates it itself
		int directory_counter = 0;
		for (const std::string& dir : dirs)
		{
			if (progress->IsCancelled())
				break;

			ScanDirectory(dir.c_str(), false, only_cache, excluded_paths, played_time, progress);
			progress->SetProgressValue(++directory_counter);
		}
		for (const std::string& dir : recursive_dirs)
		{
			if (progress->IsCancelled())
				break;

			ScanDirectory(dir.c_str(), true, only_cache, excluded_paths, played_time, progress);
			progress->SetProgressValue(++directory_counter);
		}
	}

	// don't need unused cache entries, except those of the games a cancelled scan did not reach: an edit writes the cache
	// anew from the list and these
	std::unique_lock lock(s_mutex);
	CloseCacheFileStream();
	if (!progress->IsCancelled())
		s_cache_map.clear();
}

GameList::Entry* GameList::FindListedOrCachedEntry(const std::string& path)
{
	const auto listed = std::find_if(s_entries.begin(), s_entries.end(), [&path](const Entry& entry) { return entry.path == path; });
	if (listed != s_entries.end())
		return &*listed;

	const auto cached = s_cache_map.find(path);
	return (cached != s_cache_map.end()) ? &cached->second : nullptr;
}

void GameList::MarkForNextScan(const std::string& path)
{
	std::unique_lock lock(s_mutex);

	Entry* const entry = FindListedOrCachedEntry(path);
	if (!entry)
		return;

	entry->last_modified_time = MARKED_FOR_NEXT_SCAN;
	RewriteCacheFile();
}

bool GameList::RescanPath(const std::string& path)
{
	FILESYSTEM_STAT_DATA sd;
	if (!FileSystem::StatFile(path.c_str(), &sd) || IsPathExcluded(Host::GetBaseStringListSetting("GameList", "ExcludedPaths"), path))
		return true;

	// No wait: this runs on the thread that draws the menus.
	Error error;
	if (!cdvdLock(&error))
	{
		Console.Error(fmt::format("(GameList::RescanPath) Cannot scan '{}': {}", path, error.GetDescription()));
		MarkForNextScan(path);
		return false;
	}
	ScopedGuard unlock_cdvd = &cdvdUnlock;

	std::unique_lock lock(s_mutex);

	const PlayedTimeMap played_time(LoadPlayedTimeMap(GetPlayedTimeFile()));
	ReadCustomProperties();

	// re-scan!
	if (!ScanFile(path, sd.ModificationTime, lock, played_time))
		return true;

	// update cache.. this is far from ideal, but since everything's variable length, all we can do.
	RewriteCacheFile();
	return true;
}

std::string GameList::Entry::GetSaveStateSerial() const
{
	return (type == EntryType::ELF && serial.empty()) ? std::string(Path::GetFileTitle(path)) : serial;
}

bool GameList::GetSerialAndCRCForFilename(const char* filename, std::string* serial, u32* crc)
{
	{
		// A background refresh can replace the entries during a library launch.
		// Release the list lock before waiting for the disc lock below.
		auto lock = GetLock();
		if (const GameList::Entry* entry = GetEntryForPath(filename); entry)
		{
			*serial = entry->GetSaveStateSerial();
			*crc = entry->crc;
			return true;
		}
	}

	// Just scan it.. hopefully it'll come back okay.
	Error error;
	if (!cdvdLock(&error, CDVD_LOCK_WAIT))
	{
		Console.Error(fmt::format("(GameList::GetSerialAndCRCForFilename) Cannot scan '{}': {}", filename, error.GetDescription()));
		return false;
	}
	ScopedGuard unlock_cdvd = &cdvdUnlock;

	GameList::Entry temp_entry;
	if (GameList::PopulateEntryFromPath(filename, &temp_entry))
	{
		*serial = temp_entry.GetSaveStateSerial();
		*crc = temp_entry.crc;
		return true;
	}

	return false;
}

std::string GameList::GetPlayedTimeFile()
{
	return Path::Combine(EmuFolders::Settings, "playtime.dat");
}

bool GameList::ParsePlayedTimeLine(char* line, std::string& serial, PlayedTimeEntry& entry)
{
	size_t len = std::strlen(line);
	if (len != (PLAYED_TIME_LINE_LENGTH + 1)) // \n
	{
		Console.Warning("(ParsePlayedTimeLine) Malformed line: '%s'", line);
		return false;
	}

	const std::string_view serial_tok(StringUtil::StripWhitespace(std::string_view(line, PLAYED_TIME_SERIAL_LENGTH)));
	const std::string_view total_played_time_tok(
		StringUtil::StripWhitespace(std::string_view(line + PLAYED_TIME_SERIAL_LENGTH + 1, PLAYED_TIME_LAST_TIME_LENGTH)));
	const std::string_view last_played_time_tok(StringUtil::StripWhitespace(
		std::string_view(line + PLAYED_TIME_SERIAL_LENGTH + 1 + PLAYED_TIME_LAST_TIME_LENGTH + 1, PLAYED_TIME_TOTAL_TIME_LENGTH)));

	const std::optional<u64> total_played_time(StringUtil::FromChars<u64>(total_played_time_tok));
	const std::optional<u64> last_played_time(StringUtil::FromChars<u64>(last_played_time_tok));
	if (serial_tok.empty() || !last_played_time.has_value() || !total_played_time.has_value())
	{
		Console.Warning("(ParsePlayedTimeLine) Malformed line: '%s'", line);
		return false;
	}

	serial = serial_tok;
	entry.last_played_time = static_cast<std::time_t>(last_played_time.value());
	entry.total_played_time = static_cast<std::time_t>(total_played_time.value());
	return true;
}

std::string GameList::MakePlayedTimeLine(const std::string& serial, const PlayedTimeEntry& entry)
{
	return fmt::format("{:<{}} {:<{}} {:<{}}\n", serial, static_cast<unsigned>(PLAYED_TIME_SERIAL_LENGTH), entry.total_played_time,
		static_cast<unsigned>(PLAYED_TIME_TOTAL_TIME_LENGTH), entry.last_played_time, static_cast<unsigned>(PLAYED_TIME_LAST_TIME_LENGTH));
}

GameList::PlayedTimeMap GameList::LoadPlayedTimeMap(const std::string& path)
{
	PlayedTimeMap ret;

	// Use write mode here, even though we're not writing, so we can lock the file from other updates.
	auto fp = FileSystem::OpenManagedCFile(path.c_str(), "r+b");

#ifdef _WIN32
	// On Windows, the file is implicitly locked.
	while (!fp && GetLastError() == ERROR_SHARING_VIOLATION)
	{
		Sleep(10);
		fp = FileSystem::OpenManagedCFile(path.c_str(), "r+b");
	}
#endif

	if (fp)
	{
#ifndef _WIN32
		FileSystem::POSIXLock flock(fp.get());
#endif

		char line[256];
		while (std::fgets(line, sizeof(line), fp.get()))
		{
			std::string serial;
			PlayedTimeEntry entry;
			if (!ParsePlayedTimeLine(line, serial, entry))
				continue;

			if (ret.find(serial) != ret.end())
			{
				Console.Warning("(LoadPlayedTimeMap) Duplicate entry: '%s'", serial.c_str());
				continue;
			}

			ret.emplace(std::move(serial), entry);
		}
	}

	return ret;
}

std::optional<GameList::PlayedTimeEntry> GameList::UpdatePlayedTimeFile(
	const std::string& path, const std::string& serial, std::time_t last_time, std::time_t add_time)
{
	const PlayedTimeEntry new_entry{last_time, add_time};

	auto fp = FileSystem::OpenManagedCFile(path.c_str(), "r+b");

#ifdef _WIN32
	// On Windows, the file is implicitly locked.
	while (!fp && GetLastError() == ERROR_SHARING_VIOLATION)
	{
		Sleep(10);
		fp = FileSystem::OpenManagedCFile(path.c_str(), "r+b");
	}
#endif

	// Doesn't exist? Create it.
	if (!fp && errno == ENOENT)
		fp = FileSystem::OpenManagedCFile(path.c_str(), "w+b");

	if (!fp)
	{
		Console.Error("Failed to open '%s' for update.", path.c_str());
		return std::nullopt;
	}

#ifndef _WIN32
	FileSystem::POSIXLock flock(fp.get());
#endif

	for (;;)
	{
		char line[256];
		const s64 line_pos = FileSystem::FTell64(fp.get());
		if (!std::fgets(line, sizeof(line), fp.get()))
			break;

		std::string line_serial;
		PlayedTimeEntry line_entry;
		if (!ParsePlayedTimeLine(line, line_serial, line_entry))
			continue;

		if (line_serial != serial)
			continue;

		// found it!
		line_entry.last_played_time = (last_time != 0) ? last_time : 0;
		line_entry.total_played_time = (last_time != 0) ? (line_entry.total_played_time + add_time) : 0;

		std::string new_line(MakePlayedTimeLine(serial, line_entry));
		if (FileSystem::FSeek64(fp.get(), line_pos, SEEK_SET) != 0 || std::fwrite(new_line.data(), new_line.length(), 1, fp.get()) != 1 ||
			std::fflush(fp.get()) != 0)
		{
			Console.Error("Failed to update '%s'.", path.c_str());
			return std::nullopt;
		}

		return line_entry;
	}

	if (std::ferror(fp.get()))
		return std::nullopt;

	if (last_time != 0)
	{
		// new entry.
		std::string new_line(MakePlayedTimeLine(serial, new_entry));
		if (FileSystem::FSeek64(fp.get(), 0, SEEK_END) != 0 || std::fwrite(new_line.data(), new_line.length(), 1, fp.get()) != 1 ||
			std::fflush(fp.get()) != 0)
		{
			Console.Error("Failed to write '%s'.", path.c_str());
			return std::nullopt;
		}
	}

	return new_entry;
}

void GameList::AddPlayedTimeForSerial(const std::string& serial, std::time_t last_time, std::time_t add_time)
{
	if (serial.empty())
		return;

	const auto updated = UpdatePlayedTimeFile(GetPlayedTimeFile(), serial, last_time, add_time);
	if (!updated)
		return;
	const PlayedTimeEntry& pt = *updated;
	Console.WriteLn("Add %u seconds play time to %s -> now %u", static_cast<unsigned>(add_time), serial.c_str(),
		static_cast<unsigned>(pt.total_played_time));

	std::unique_lock<std::recursive_mutex> lock(s_mutex);
	for (GameList::Entry& entry : s_entries)
	{
		if (entry.serial != serial)
			continue;

		entry.last_played_time = pt.last_played_time;
		entry.total_played_time = pt.total_played_time;
	}
}

bool GameList::ClearPlayedTimeForSerial(const std::string& serial)
{
	if (serial.empty() || !UpdatePlayedTimeFile(GetPlayedTimeFile(), serial, 0, 0))
		return false;

	std::unique_lock<std::recursive_mutex> lock(s_mutex);
	for (GameList::Entry& entry : s_entries)
	{
		if (entry.serial != serial)
			continue;

		entry.last_played_time = 0;
		entry.total_played_time = 0;
	}
	return true;
}

void GameList::EnumeratePlayedTime(const std::function<void(const std::string&, std::time_t, std::time_t)>& visit)
{
	for (const auto& [serial, time] : LoadPlayedTimeMap(GetPlayedTimeFile()))
	{
		if (time.total_played_time || time.last_played_time)
			visit(serial, time.total_played_time, time.last_played_time);
	}
}

std::time_t GameList::GetPlayedTimeForSerial(const std::string& serial)
{
	const PlayedTimeMap played_time(LoadPlayedTimeMap(GetPlayedTimeFile()));
	const auto it = played_time.find(serial);
	return (it != played_time.end()) ? it->second.total_played_time : 0;
}

std::time_t GameList::GetCachedPlayedTimeForSerial(const std::string& serial)
{
	if (serial.empty())
		return 0;

	std::unique_lock<std::recursive_mutex> lock(s_mutex);
	for (GameList::Entry& entry : s_entries)
	{
		if (entry.serial == serial)
			return entry.total_played_time;
	}

	return 0;
}

std::string GameList::FormatTimestamp(std::time_t timestamp)
{
	std::string ret;

	if (timestamp == 0)
	{
		ret = TRANSLATE_STR("GameList", "Never");
	}
	else
	{
		struct tm ctime = {};
		struct tm ttime = {};
		const std::time_t ctimestamp = std::time(nullptr);
#ifdef _MSC_VER
		localtime_s(&ctime, &ctimestamp);
		localtime_s(&ttime, &timestamp);
#else
		localtime_r(&ctimestamp, &ctime);
		localtime_r(&timestamp, &ttime);
#endif

		if (ctime.tm_year == ttime.tm_year && ctime.tm_yday == ttime.tm_yday)
		{
			ret = TRANSLATE_STR("GameList", "Today");
		}
		else if ((ctime.tm_year == ttime.tm_year && ctime.tm_yday == (ttime.tm_yday + 1)) ||
				 (ctime.tm_yday == 0 && (ctime.tm_year - 1) == ttime.tm_year))
		{
			ret = TRANSLATE_STR("GameList", "Yesterday");
		}
		else
		{
#ifdef _WIN32
			wchar_t buf[128];
			std::wcsftime(buf, std::size(buf), L"%x", &ttime);
			ret = StringUtil::WideStringToUTF8String(buf);
#else
			char buf[128];
			std::strftime(buf, std::size(buf), "%x", &ttime);
			ret.assign(buf);
#endif
		}
	}

	return ret;
}

std::string GameList::FormatTimespan(const std::time_t timespan, const bool long_format)
{
	const u32 hours = static_cast<u32>(timespan / 3600);
	const u32 minutes = static_cast<u32>((timespan % 3600) / 60);
	const u32 seconds = static_cast<u32>((timespan % 3600) % 60);

	std::string ret;
	if (!long_format)
	{
		if (hours >= 100)
			ret = fmt::format(TRANSLATE_FS("GameList", "{}h {}m"), hours, minutes);
		else if (hours > 0)
			ret = fmt::format(TRANSLATE_FS("GameList", "{}h {}m {}s"), hours, minutes, seconds);
		else if (minutes > 0)
			ret = fmt::format(TRANSLATE_FS("GameList", "{}m {}s"), minutes, seconds);
		else if (seconds > 0)
			ret = fmt::format(TRANSLATE_FS("GameList", "{}s"), seconds);
		else
			ret = "None";
	}
	else
	{
		if (hours > 0)
			ret.assign(TRANSLATE_PLURAL_STR("GameList", "%n hours", "", hours));
		else if (minutes > 0)
			ret.assign(TRANSLATE_PLURAL_STR("GameList", "%n minutes", "", minutes));
		else
			ret.assign(TRANSLATE_PLURAL_STR("GameList", "%n seconds", "", seconds));
	}

	return ret;
}

std::string GameList::GetCoverImagePathForEntry(const Entry* entry)
{
	static const char* extensions[] = {".jpg", ".jpeg", ".png", ".webp"};

	// TODO(Stenzek): Port to filesystem...

	std::string cover_path;
	for (const char* extension : extensions)
	{

		// Prioritize file title since users can change these (e.g. for modded games)
		const std::string_view file_title(Path::GetFileTitle(entry->path));
		if (!file_title.empty() && entry->title != file_title)
		{
			std::string cover_filename = fmt::format("{}{}", file_title, extension);
			Path::SanitizeFileName(&cover_filename);

			cover_path = Path::Combine(EmuFolders::Covers, cover_filename);
			if (FileSystem::FileExists(cover_path.c_str()))
				return cover_path;
		}

		// Lookup by serial (most specific)
		if (!entry->serial.empty())
		{
			const std::string cover_filename(entry->serial + extension);
			cover_path = Path::Combine(EmuFolders::Covers, cover_filename);
			if (FileSystem::FileExists(cover_path.c_str()))
				return cover_path;
		}

		// Last resort, check the game title
		if (!entry->title.empty())
		{
			std::string cover_filename = fmt::format("{}{}", entry->title, extension);
			Path::SanitizeFileName(&cover_filename);

			cover_path = Path::Combine(EmuFolders::Covers, cover_filename);
			if (FileSystem::FileExists(cover_path.c_str()))
				return cover_path;
		}
		// EN title too
		if (!entry->title_en.empty())
		{
			std::string cover_filename = fmt::format("{}{}", entry->title_en, extension);
			Path::SanitizeFileName(&cover_filename);

			cover_path = Path::Combine(EmuFolders::Covers, cover_filename);
			if (FileSystem::FileExists(cover_path.c_str()))
				return cover_path;
		}
	}

	cover_path.clear();
	return cover_path;
}

std::string GameList::GetNewCoverImagePathForEntry(const Entry* entry, const char* new_filename, bool use_serial)
{
	// GetCoverImagePathForEntry() looks for lower case extensions.
	const std::string extension = StringUtil::toLower(Path::GetExtension(new_filename));
	if (extension.empty())
		return {};

	const std::string existing_filename = GetCoverImagePathForEntry(entry);
	if (!existing_filename.empty())
	{
		const std::string_view existing_extension = Path::GetExtension(existing_filename);
		if (!existing_extension.empty() && existing_extension == extension)
			return existing_filename;
	}

	// A game without a serial, such as an .elf, goes by its title.
	const bool by_serial = use_serial && !entry->serial.empty();
	std::string cover_filename = fmt::format("{}.{}", by_serial ? entry->serial : entry->title, extension);
	Path::SanitizeFileName(&cover_filename);
	return Path::Combine(EmuFolders::Covers, cover_filename);
}

bool GameList::DownloadCovers(const std::vector<std::string>& url_templates, bool use_serial, ProgressCallback* progress,
	std::function<void(const Entry*, std::string)> save_callback)
{
	if (!progress)
		progress = ProgressCallback::NullProgressCallback;

	bool has_title = false;
	bool has_file_title = false;
	bool has_serial = false;
	for (const std::string& url_template : url_templates)
	{
		if (!has_title && url_template.find("${title}") != std::string::npos)
			has_title = true;
		if (!has_file_title && url_template.find("${filetitle}") != std::string::npos)
			has_file_title = true;
		if (!has_serial && url_template.find("${serial}") != std::string::npos)
			has_serial = true;
	}
	if (!has_title && !has_file_title && !has_serial)
	{
		progress->DisplayError("URL template must contain at least one of ${title}, ${filetitle}, or ${serial}.");
		return false;
	}

	if (!FileSystem::CreateDirectoryPath(EmuFolders::Covers.c_str(), false))
	{
		progress->DisplayError(fmt::format("Failed to create covers directory: {}", EmuFolders::Covers).c_str());
		return false;
	}

	std::vector<std::pair<std::string, std::string>> download_urls;
	{
		std::unique_lock lock(s_mutex);
		for (const GameList::Entry& entry : s_entries)
		{
			const std::string existing_path(GetCoverImagePathForEntry(&entry));
			if (!existing_path.empty())
				continue;

			for (const std::string& url_template : url_templates)
			{
				std::string url(url_template);
				if (has_title)
					StringUtil::ReplaceAll(&url, "${title}", Path::URLEncode(entry.title));
				if (has_file_title)
					StringUtil::ReplaceAll(&url, "${filetitle}", Path::URLEncode(Path::GetFileTitle(entry.path)));
				if (has_serial)
					StringUtil::ReplaceAll(&url, "${serial}", Path::URLEncode(entry.serial));

				download_urls.emplace_back(entry.path, std::move(url));
			}
		}
	}
	if (download_urls.empty())
	{
		progress->DisplayError("No URLs to download enumerated.");
		return false;
	}

	std::unique_ptr<HTTPDownloader> downloader(HTTPDownloader::Create(Host::GetHTTPUserAgent()));
	if (!downloader)
	{
		progress->DisplayError("Failed to create HTTP downloader.");
		return false;
	}

	progress->SetCancellable(true);
	progress->SetProgressRange(static_cast<u32>(download_urls.size()));

	for (auto& [entry_path, url] : download_urls)
	{
		if (progress->IsCancelled())
			break;

		// make sure it didn't get done already
		{
			std::unique_lock lock(s_mutex);
			const GameList::Entry* entry = GetEntryForPath(entry_path.c_str());
			if (!entry || !GetCoverImagePathForEntry(entry).empty())
			{
				progress->IncrementProgressValue();
				continue;
			}

			progress->SetStatusText(fmt::format(TRANSLATE_FS("GameList", "Downloading cover for {0} [{1}]..."), entry->title, entry->serial).c_str());
		}

		// we could actually do a few in parallel here...
		std::string filename = Path::URLDecode(url);
		downloader->CreateRequest(
			std::move(url), [use_serial, &save_callback, entry_path = std::move(entry_path), filename = std::move(filename)](
								s32 status_code, const std::string& content_type, HTTPDownloader::Request::Data data) {
				if (status_code != HTTPDownloader::HTTP_STATUS_OK || data.empty())
					return;

				std::unique_lock lock(s_mutex);
				const GameList::Entry* entry = GetEntryForPath(entry_path.c_str());
				if (!entry || !GetCoverImagePathForEntry(entry).empty())
					return;

				// prefer the content type from the response for the extension
				// otherwise, if it's missing, and the request didn't have an extension.. fall back to jpegs.
				std::string template_filename;
				std::string content_type_extension(HTTPDownloader::GetExtensionForContentType(content_type));

				// don't treat the domain name as an extension..
				const std::string::size_type last_slash = filename.find('/');
				const std::string::size_type last_dot = filename.find('.');
				if (!content_type_extension.empty())
					template_filename = fmt::format("cover.{}", content_type_extension);
				else if (last_slash != std::string::npos && last_dot != std::string::npos && last_dot > last_slash)
					template_filename = Path::GetFileName(filename);
				else
					template_filename = "cover.jpg";

				std::string write_path(GetNewCoverImagePathForEntry(entry, template_filename.c_str(), use_serial));
				if (write_path.empty())
					return;

				if (FileSystem::WriteBinaryFile(write_path.c_str(), data.data(), data.size()) && save_callback)
					save_callback(entry, std::move(write_path));
			});
		downloader->WaitForAllRequests();
		progress->IncrementProgressValue();
	}

	return true;
}

std::string GameList::GetCustomPropertiesFile()
{
	return Path::Combine(EmuFolders::Settings, "custom_properties.ini");
}

std::unique_ptr<INISettingsInterface> GameList::LoadCustomProperties(bool* readable)
{
	auto ini = std::make_unique<INISettingsInterface>(GetCustomPropertiesFile());
	const bool loaded = ini->Reload(); // when the file cannot be read, a save leaves it alone
	if (readable)
		*readable = loaded;
	return ini;
}

// For a scan. The games keep the titles and regions they have while the file cannot be read.
void GameList::ReadCustomProperties()
{
	bool readable;
	std::unique_ptr<INISettingsInterface> ini = LoadCustomProperties(&readable);
	if (readable || !s_custom_attributes_ini)
		s_custom_attributes_ini = std::move(ini);
}

void GameList::CheckCustomAttributesForPath(const std::string& path, bool& has_custom_title, bool& has_custom_region)
{
	INISettingsInterface names(GetCustomPropertiesFile());
	if (names.Load())
	{
		has_custom_title = names.ContainsValue(EncodeIniKey(path).c_str(), "Title");
		has_custom_region = names.ContainsValue(EncodeIniKey(path).c_str(), "Region");
	}
}

// The title and region a scan gives the game when the player has set none. A disc's own are in the database under
// the serial the entry already has, so no disc is read.
void GameList::SetDefaultTitleAndRegion(GameList::Entry* entry)
{
	if (entry->IsArcade())
	{
		// The .acgame file names the game.
		Entry scanned;
		if (GetArcadeListEntry(entry->path, &scanned) && scanned.IsArcade())
		{
			entry->title = std::move(scanned.title);
			entry->region = scanned.region;
		}
		return;
	}

	const GameDatabaseSchema::GameEntry* db_entry = GameDatabase::findGame(entry->serial);
	entry->title = (db_entry && entry->IsDisc()) ? db_entry->name : std::string(Path::GetFileTitle(entry->path));
	entry->region = db_entry ? ParseDatabaseRegion(db_entry->region) : Region::Other;
}

void GameList::ApplyCustomTitleAndRegion(GameList::Entry* entry)
{
	const std::string section = EncodeIniKey(entry->path);
	auto custom_title = s_custom_attributes_ini->GetOptionalStringValue(section.c_str(), "Title");
	entry->title_is_custom = custom_title.has_value();
	if (custom_title)
		entry->title = std::move(custom_title.value());

	const auto custom_region = s_custom_attributes_ini->GetOptionalIntValue(section.c_str(), "Region");
	if (custom_region && custom_region.value() >= 0 && custom_region.value() < static_cast<int>(Region::Count))
		entry->region = static_cast<Region>(custom_region.value());
}

void GameList::UpdateCustomTitleAndRegion(const std::string& path, std::unique_ptr<INISettingsInterface> custom_attributes_ini)
{
	std::unique_lock lock(s_mutex);

	// A scan that has yet to list the game takes the edit from here.
	s_custom_attributes_ini = std::move(custom_attributes_ini);

	Entry* const entry = FindListedOrCachedEntry(path);
	if (!entry)
		return;

	SetDefaultTitleAndRegion(entry);
	ApplyCustomTitleAndRegion(entry);

	// update cache.. this is far from ideal, but since everything's variable length, all we can do.
	RewriteCacheFile();
}

bool GameList::SaveCustomTitleForPath(const std::string& path, const std::string& custom_title, Error* error)
{
	std::unique_ptr<INISettingsInterface> names = LoadCustomProperties();

	if (!custom_title.empty())
	{
		names->SetStringValue(EncodeIniKey(path).c_str(), "Title", custom_title.c_str());
	}
	else
	{
		names->DeleteValue(EncodeIniKey(path).c_str(), "Title");
	}

	if (!names->Save(error))
		return false;

	UpdateCustomTitleAndRegion(path, std::move(names));
	return true;
}

bool GameList::SaveCustomRegionForPath(const std::string& path, int custom_region, Error* error)
{
	std::unique_ptr<INISettingsInterface> names = LoadCustomProperties();

	if (custom_region >= 0)
	{
		names->SetIntValue(EncodeIniKey(path).c_str(), "Region", custom_region);
	}
	else
	{
		names->DeleteValue(EncodeIniKey(path).c_str(), "Region");
	}

	if (!names->Save(error))
		return false;

	UpdateCustomTitleAndRegion(path, std::move(names));
	return true;
}

std::string GameList::GetCustomTitleForPath(const std::string& path, bool* is_custom)
{
	std::string ret;

	std::unique_lock lock(s_mutex);
	const GameList::Entry* entry = GetEntryForPath(path.c_str());
	if (entry)
	{
		ret = entry->title;
	}
	if (is_custom)
		*is_custom = entry && entry->title_is_custom;

	return ret;
}

static std::string GameList::EncodeIniKey(const std::string_view& input)
{
	std::string out;
	out.reserve(input.size());

	for (char c : input)
	{
		if (c == '[')
			out += "{{";
		else if (c == ']')
			out += "}}";
		else
			out += c;
	}

	return out;
}
