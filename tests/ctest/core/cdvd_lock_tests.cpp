// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The core has one disc reader. A running game holds the CDVD lock and reads its disc through it, and everything
// that identifies another image (the game list, the achievement hash, the image verifier) uses the same reader. They
// have to agree on what an image holds, whatever form it is kept in, and may not take a sector that could not be read
// for a good one.

#include "Achievements.h"
#include "CDVD/BlockdumpFileReader.h"
#include "CDVD/CDVD.h"
#include "CDVD/CDVDcommon.h"
#include "CDVD/ChdWriter.h"
#include "CDVD/CsoFileReader.h"
#include "CDVD/IsoFileFormats.h"
#include "CDVD/IsoHasher.h"
#include "CDVD/IsoReader.h"
#include "Config.h"
#include "DiscImageTestSupport.h"
#include "GameList.h"
#include "Host.h"
#include "INISettingsInterface.h"
#include "StubHostTasks.h"
#include "VMManager.h"
#include "storage_out.h"

#include "common/ByteSwap.h"
#include "common/Error.h"
#include "common/FileSystem.h"
#include "common/MD5Digest.h"
#include "common/Path.h"
#include "common/ProgressCallback.h"
#include "common/SettingsInterface.h"

#include <fmt/format.h>
#include <gtest/gtest.h>
#include <lz4.h>
#include <zlib.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <functional>
#include <future>
#include <iterator>
#include <optional>
#include <random>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace std::chrono_literals;
using namespace DiscImageTest;

namespace
{
	constexpr u32 RAW_SECTOR = 2352;
	constexpr u32 RAW_DATA = 24; // where a raw sector's 2048 bytes of data start
	constexpr u8 RAW_REST = 0x5a; // what a raw sector holds before and after them

	// A CD image keeps some of each raw sector, with or without the 96 bytes of subchannel that follow it on the disc.
	struct CdLayout
	{
		u32 first; // the first byte of the raw sector that the image has
		u32 last; // one past the last one it has
		u32 subchannel;
	};
	constexpr CdLayout CD_LAYOUTS[] = {{RAW_DATA, RAW_DATA + SECTOR, 0}, {16, RAW_SECTOR, 0}, {0, RAW_SECTOR, 0}, {0, RAW_SECTOR, 96}};

	// The image's sectors as the disc reader gives them out in full: what the layout does not keep reads as zero.
	std::vector<u8> MakeRawSectors(std::vector<u8> image, const CdLayout& layout)
	{
		// The disc is taken for a CD when the root directory's size is there in both byte orders.
		const u32 root_size_be = ByteSwap(SECTOR);
		std::memcpy(&image[16 * SECTOR + offsetof(IsoReader::ISOPrimaryVolumeDescriptor, root_directory_entry) +
						   offsetof(IsoReader::ISODirectoryEntry, length_be)],
			&root_size_be, sizeof(root_size_be));

		const u32 sectors = static_cast<u32>(image.size() / SECTOR);
		std::vector<u8> raw(sectors * RAW_SECTOR);
		for (u32 lsn = 0; lsn < sectors; lsn++)
		{
			u8* const sector = &raw[lsn * RAW_SECTOR];
			std::memset(sector + layout.first, RAW_REST, layout.last - layout.first);
			std::memcpy(sector + RAW_DATA, &image[lsn * SECTOR], SECTOR);
		}
		return raw;
	}

	std::vector<u8> MakeCdImage(const std::vector<u8>& raw, const CdLayout& layout)
	{
		std::vector<u8> image;
		for (size_t pos = 0; pos < raw.size(); pos += RAW_SECTOR)
		{
			image.insert(image.end(), &raw[pos] + layout.first, &raw[pos] + layout.last);
			image.insert(image.end(), layout.subchannel, 0x77);
		}
		return image;
	}

	enum class Codec
	{
		Stored,
		Deflate, // CSO
		LZ4, // ZSO
	};

	struct CsoForm
	{
		Codec codec = Codec::Stored;
		u32 frame_size = SECTOR;
		u8 index_shift = 0;
		bool fill_last = false; // the last frame is filled up to a whole one
	};

	std::vector<u8> Compress(const std::vector<u8>& data, Codec codec)
	{
		std::vector<u8> out(data.size() * 2 + 64);
		if (codec == Codec::LZ4)
		{
			out.resize(LZ4_compress_default(reinterpret_cast<const char*>(data.data()), reinterpret_cast<char*>(out.data()),
				static_cast<int>(data.size()), static_cast<int>(out.size())));
			return out;
		}
		z_stream stream = {};
		EXPECT_EQ(deflateInit2(&stream, Z_BEST_SPEED, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY), Z_OK);
		stream.next_in = const_cast<u8*>(data.data());
		stream.avail_in = static_cast<uInt>(data.size());
		stream.next_out = out.data();
		stream.avail_out = static_cast<uInt>(out.size());
		EXPECT_EQ(deflate(&stream, Z_FINISH), Z_STREAM_END);
		out.resize(stream.total_out);
		deflateEnd(&stream);
		return out;
	}

	constexpr u32 CSO_HEADER_SIZE = 24;
	constexpr u32 CSO_STORED = 0x80000000; // in an index entry: the frame is not compressed

	std::vector<u8> MakeCso(const std::vector<u8>& image, const CsoForm& form)
	{
		const u64 total_bytes = image.size();
		const u32 frames = static_cast<u32>((total_bytes + form.frame_size - 1) / form.frame_size);
		std::vector<u8> cso(CSO_HEADER_SIZE + (frames + 1) * sizeof(u32));
		std::memcpy(&cso[0], (form.codec == Codec::LZ4) ? "ZISO" : "CISO", 4);
		std::memcpy(&cso[4], &CSO_HEADER_SIZE, sizeof(CSO_HEADER_SIZE));
		std::memcpy(&cso[8], &total_bytes, sizeof(total_bytes));
		std::memcpy(&cso[16], &form.frame_size, sizeof(form.frame_size));
		cso[20] = 1; // version
		cso[21] = form.index_shift;
		for (u32 i = 0; i <= frames; i++)
		{
			const size_t alignment = size_t{1} << form.index_shift;
			cso.resize((cso.size() + alignment - 1) / alignment * alignment, 0x99);
			const u32 entry = static_cast<u32>(cso.size() >> form.index_shift) | (form.codec == Codec::Stored ? CSO_STORED : 0);
			std::memcpy(&cso[CSO_HEADER_SIZE + i * sizeof(entry)], &entry, sizeof(entry));
			if (i == frames)
				break;

			const size_t start = static_cast<size_t>(i) * form.frame_size;
			std::vector<u8> frame(image.begin() + start, image.begin() + std::min(image.size(), start + form.frame_size));
			if (form.fill_last)
				frame.resize(form.frame_size, 0xcc);
			if (form.codec != Codec::Stored)
				frame = Compress(frame, form.codec);
			cso.insert(cso.end(), frame.begin(), frame.end());
		}
		return cso;
	}

	// The image as a CSO in which one sector cannot be read: its data claims to be compressed and is not.
	std::vector<u8> MakeCsoWithABadSector(std::vector<u8> image, u32 bad_sector)
	{
		std::memset(&image[bad_sector * SECTOR], 0xff, SECTOR);
		std::vector<u8> cso = MakeCso(image, {});
		cso[CSO_HEADER_SIZE + bad_sector * sizeof(u32) + 3] &= 0x7f; // CSO_STORED
		return cso;
	}

	// Gives the last frame other data than the image has there.
	void ReplaceLastFrame(std::vector<u8>& cso, u32 frames, u8 index_shift, const std::vector<u8>& data)
	{
		u8* const entries = &cso[CSO_HEADER_SIZE + (frames - 1) * sizeof(u32)];
		u32 start;
		std::memcpy(&start, entries, sizeof(start));
		const size_t start_byte = static_cast<size_t>(start) << index_shift;
		const u32 end = static_cast<u32>((start_byte + data.size()) >> index_shift);
		std::memcpy(entries + sizeof(u32), &end, sizeof(end));
		cso.resize(start_byte);
		cso.insert(cso.end(), data.begin(), data.end());
	}

	// The same data as `deflated` in `size` bytes: blocks that hold nothing are put before it.
	std::vector<u8> PadDeflate(const std::vector<u8>& deflated, size_t size)
	{
		static constexpr u8 FIVE[] = {0x00, 0x00, 0x00, 0xff, 0xff}; // an empty stored block
		static constexpr u8 SIX[] = {0x02, 0x00, 0x00, 0x00, 0xff, 0xff}; // an empty compressed one and an empty stored one
		std::vector<u8> out;
		if (size < deflated.size() + std::size(FIVE) * std::size(SIX))
		{
			ADD_FAILURE() << deflated.size() << " bytes cannot be padded to " << size;
			return out;
		}
		size_t left = size - deflated.size();
		for (; left % std::size(FIVE) != 0; left -= std::size(SIX))
			out.insert(out.end(), std::begin(SIX), std::end(SIX));
		for (; left != 0; left -= std::size(FIVE))
			out.insert(out.end(), std::begin(FIVE), std::end(FIVE));
		out.insert(out.end(), deflated.begin(), deflated.end());
		return out;
	}

	// Data that does not get smaller when it is compressed.
	void AddNoise(std::vector<u8>& image, u32 sectors)
	{
		std::minstd_rand random(1);
		for (u32 i = 0; i < sectors * SECTOR; i++)
			image.push_back(static_cast<u8>(random() >> 8));
	}

	void WriteGzip(const std::string& path, const std::vector<u8>& data)
	{
		const gzFile gz = gzopen(path.c_str(), "wb");
		ASSERT_NE(gz, nullptr);
		EXPECT_EQ(gzwrite(gz, data.data(), static_cast<unsigned>(data.size())), static_cast<int>(data.size()));
		ASSERT_EQ(gzclose(gz), Z_OK);
	}

	class CdvdLock : public ::testing::Test
	{
	protected:
		void SetUp() override
		{
			m_root = Path::Combine(testing::TempDir(), "cdvd_lock");
			std::error_code ec;
			std::filesystem::remove_all(m_root, ec);
			m_games = Path::Combine(m_root, "games");
			m_old_cache = std::exchange(EmuFolders::Cache, Path::Combine(m_root, "cache"));
			m_old_settings = std::exchange(EmuFolders::Settings, Path::Combine(m_root, "settings"));
			m_old_game_settings = std::exchange(EmuFolders::GameSettings, Path::Combine(m_root, "gamesettings"));
			for (const std::string& dir : {m_games, EmuFolders::Cache, EmuFolders::Settings, EmuFolders::GameSettings})
				ASSERT_TRUE(FileSystem::CreateDirectoryPath(dir.c_str(), true));

			SettingsInterface& base = StubHost::BaseSettings();
			base.SetStringList("GameList", "Paths", {m_games});
			base.SetStringList("GameList", "RecursivePaths", {});
			base.SetStringList("GameList", "ExcludedPaths", {});

			m_played = Path::Combine(m_games, "Played.iso");
			m_other = Path::Combine(m_games, "Other.iso");
			const std::vector<u8> played = MakeImage("SLUS_999.01", 0x100000);
			const std::vector<u8> other = MakeImage("SLUS_999.02", 0x200000);
			ASSERT_TRUE(FileSystem::WriteBinaryFile(m_played.c_str(), played.data(), played.size()));
			ASSERT_TRUE(FileSystem::WriteBinaryFile(m_other.c_str(), other.data(), other.size()));
		}

		void TearDown() override
		{
			if (m_playing)
				StopPlaying();
			StubHost::BaseSettings().SetStringList("GameList", "Paths", {});
			GameList::Refresh(true);
			EmuFolders::Cache = m_old_cache;
			EmuFolders::Settings = m_old_settings;
			EmuFolders::GameSettings = m_old_game_settings;
			std::error_code ec;
			std::filesystem::remove_all(m_root, ec);
		}

		// What a boot does with the disc, and what the game's shutdown does.
		void StartPlaying()
		{
			ASSERT_TRUE(cdvdLock());
			m_playing = true;
			CDVDsys_SetFile(CDVD_SourceType::Iso, m_played);
			CDVDsys_ChangeSource(CDVD_SourceType::Iso);
			ASSERT_TRUE(DoCDVDopen(nullptr));
			ASSERT_TRUE(GameReadsItsDisc());
		}

		void StopPlaying()
		{
			CDVDsys_ClearFiles();
			DoCDVDclose();
			cdvdUnlock();
#ifdef PCSX2_RECOMPILER_TESTS
			VMManager::Internal::SetStateForTests(VMState::Shutdown);
#endif
			m_playing = false;
		}

		static bool GameReadsItsDisc()
		{
			u8 sector[SECTOR] = {};
			return DoCDVDreadSector(sector, CNF_LSN, CDVD_MODE_2048) == 0 &&
				   std::string(reinterpret_cast<const char*>(sector), 27) == "BOOT2 = cdrom0:\\SLUS_999.01";
		}

		static GameList::Entry Listed(const std::string& path)
		{
			auto lock = GameList::GetLock();
			const GameList::Entry* entry = GameList::GetEntryForPath(path.c_str());
			return entry ? *entry : GameList::Entry();
		}

		// Looks a file up as a menu does, on a thread of its own. The entry is empty when it could not.
		static std::future<GameList::Entry> Identify(const std::string& path)
		{
			return std::async(std::launch::async, [path] {
				GameList::Entry entry;
				return GameList::IdentifyPath(path, &entry) ? entry : GameList::Entry();
			});
		}

		// The wait for the disc reader is CDVD_LOCK_WAIT, five seconds.
		static bool IsRefusedAtOnce(const std::string& path)
		{
			std::future<GameList::Entry> found = Identify(path);
			const bool at_once = found.wait_for(2s) == std::future_status::ready;
			return found.get().path.empty() && at_once;
		}

		std::string m_root, m_games, m_played, m_other;

	private:
		std::string m_old_cache, m_old_settings, m_old_game_settings;
		bool m_playing = false;
	};

	// Menus run on another thread than the game.
	template <typename T>
	auto OnAnotherThread(T function)
	{
		return std::async(std::launch::async, std::move(function)).get();
	}
} // namespace

TEST_F(CdvdLock, ATitleOrRegionEditLeavesTheRunningGamesDiscOpen)
{
	GameList::Refresh(true);
	ASSERT_EQ(Listed(m_played).serial, "SLUS-99901");
	StartPlaying();

	OnAnotherThread([this] { GameList::SaveCustomTitleForPath(m_played, "My Title"); });
	EXPECT_TRUE(GameReadsItsDisc());
	OnAnotherThread([this] { GameList::SaveCustomRegionForPath(m_played, static_cast<int>(GameList::Region::PAL_E)); });
	EXPECT_TRUE(GameReadsItsDisc());

	EXPECT_EQ(Listed(m_played).title, "My Title");
	EXPECT_EQ(Listed(m_played).region, GameList::Region::PAL_E);
	EXPECT_EQ(Listed(m_played).serial, "SLUS-99901");
}

TEST_F(CdvdLock, ATitleAndRegionEditIsKeptInTheCacheAndCanBeUndone)
{
	GameList::Refresh(true);
	const GameList::Entry scanned = Listed(m_played);
	EXPECT_EQ(scanned.title, "Played");

	GameList::SaveCustomTitleForPath(m_played, "My Title");
	GameList::SaveCustomRegionForPath(m_played, static_cast<int>(GameList::Region::PAL_E));
	GameList::Refresh(false, true);
	EXPECT_EQ(Listed(m_played).title, "My Title");
	EXPECT_EQ(Listed(m_played).region, GameList::Region::PAL_E);
	EXPECT_EQ(Listed(m_other).title, "Other");

	// Each is undone by itself.
	GameList::SaveCustomTitleForPath(m_played, "");
	EXPECT_EQ(Listed(m_played).title, scanned.title);
	EXPECT_EQ(Listed(m_played).region, GameList::Region::PAL_E);
	GameList::SaveCustomRegionForPath(m_played, -1);
	GameList::Refresh(false, true);
	EXPECT_EQ(Listed(m_played).title, scanned.title);
	EXPECT_EQ(Listed(m_played).region, scanned.region);
	EXPECT_EQ(Listed(m_played).crc, scanned.crc);
}

namespace
{
	// Shows nothing, and keeps the errors.
	class QuietProgress : public BaseProgressCallback
	{
	public:
		void SetTitle(const char* title) override {}
		void DisplayError(const char* message) override {}
		void DisplayWarning(const char* message) override {}
		void DisplayInformation(const char* message) override {}
		void DisplayDebugMessage(const char* message) override {}
		void ModalError(const char* message) override { errors.emplace_back(message); }
		bool ModalConfirmation(const char* message) override { return false; }
		void ModalInformation(const char* message) override {}

		std::vector<std::string> errors;
	};

	// Calls `edit` as soon as a scan has something to say, which is before it has looked at any file.
	class EditDuringScan final : public QuietProgress
	{
	public:
		explicit EditDuringScan(std::function<void()> edit)
			: m_edit(std::move(edit))
		{
		}

		void SetStatusText(const char* text) override
		{
			if (m_edit)
				std::exchange(m_edit, nullptr)();
		}

	private:
		std::function<void()> m_edit;
	};
} // namespace

TEST_F(CdvdLock, ATitleEditDuringAScanIsKeptAndLosesNoGameFromTheCache)
{
	GameList::Refresh(true);
	const std::vector<u8> image = MakeImage("SLUS_999.03", 0x300000);
	const std::string added = Path::Combine(m_games, "Added.iso");
	ASSERT_TRUE(FileSystem::WriteBinaryFile(added.c_str(), image.data(), image.size()));

	EditDuringScan progress([this] { GameList::SaveCustomTitleForPath(m_played, "My Title"); });
	GameList::Refresh(false, false, &progress);
	EXPECT_EQ(Listed(m_played).title, "My Title");

	// From the cache alone.
	GameList::Refresh(false, true);
	EXPECT_EQ(Listed(m_played).title, "My Title");
	EXPECT_EQ(Listed(m_other).serial, "SLUS-99902");
	EXPECT_EQ(Listed(added).serial, "SLUS-99903");
}

// "Rescan All Games" empties the cache first, so the scan reads every file again.
TEST_F(CdvdLock, ATitleOrRegionEditDuringAFullRescanIsShownWhenItEnds)
{
	GameList::Refresh(true);
	GameList::SaveCustomTitleForPath(m_other, "Old Title");

	EditDuringScan progress([this] {
		GameList::SaveCustomTitleForPath(m_played, "My Title");
		GameList::SaveCustomRegionForPath(m_played, static_cast<int>(GameList::Region::PAL_E));
		GameList::SaveCustomTitleForPath(m_other, "");
	});
	GameList::Refresh(true, false, &progress);
	EXPECT_EQ(Listed(m_played).title, "My Title");
	EXPECT_EQ(Listed(m_played).region, GameList::Region::PAL_E);
	EXPECT_EQ(Listed(m_other).title, "Other");
}

TEST_F(CdvdLock, ARescanOfOneGameReadsItsTitleFromTheSettingsFile)
{
	GameList::Refresh(true);
	INISettingsInterface titles(Path::Combine(EmuFolders::Settings, "custom_properties.ini"));
	titles.SetStringValue(m_other.c_str(), "Title", "My Title");
	ASSERT_TRUE(titles.Save());

	EXPECT_TRUE(GameList::RescanPath(m_other));
	EXPECT_EQ(Listed(m_other).title, "My Title");
}

TEST_F(CdvdLock, ATitleOrRegionEditDoesNotReplaceATitlesFileThatCannotBeRead)
{
	GameList::Refresh(true);
	GameList::SaveCustomTitleForPath(m_other, "My Other Title");
	const std::string titles = Path::Combine(EmuFolders::Settings, "custom_properties.ini");

	std::filesystem::permissions(titles, std::filesystem::perms::none);
	if (FileSystem::ReadFileToString(titles.c_str()).has_value())
		GTEST_SKIP() << "this user may read every file";
	Error title_error, region_error;
	EXPECT_FALSE(GameList::SaveCustomTitleForPath(m_played, "My Title", &title_error));
	EXPECT_FALSE(GameList::SaveCustomRegionForPath(m_played, static_cast<int>(GameList::Region::PAL_E), &region_error));
	EXPECT_FALSE(title_error.GetDescription().empty()) << "what the player is told";
	EXPECT_FALSE(region_error.GetDescription().empty()) << "what the player is told";
	EXPECT_EQ(Listed(m_played).title, "Played") << "shown as if it had been saved";
	std::filesystem::permissions(titles, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write);

	GameList::Refresh(true);
	EXPECT_EQ(Listed(m_other).title, "My Other Title");
	EXPECT_TRUE(GameList::SaveCustomTitleForPath(m_played, "My Title"));
	EXPECT_EQ(Listed(m_played).title, "My Title");
}

TEST_F(CdvdLock, TitlesAndRegionsOnACardThatIsTakenOutAreNotLost)
{
	const std::string card = Path::Combine(m_root, "card");
	EmuFolders::Settings = Path::Combine(card, "settings");
	ASSERT_TRUE(FileSystem::CreateDirectoryPath(EmuFolders::Settings.c_str(), true));
	GameList::Refresh(true);
	ASSERT_TRUE(GameList::SaveCustomTitleForPath(m_other, "My Other Title"));
	for (const StorageOut how : TakenOut::Ways())
	{
		SCOPED_TRACE(StorageOutName(how));
		{
			TakenOut out(card, how);
			Error error;
			EXPECT_FALSE(GameList::SaveCustomTitleForPath(m_played, "My Title", &error));
			EXPECT_TRUE(error.IsValid()) << "what the player is told";
			GameList::Refresh(true);
			EXPECT_EQ(Listed(m_other).title, "My Other Title") << "the games are on another card";
			EXPECT_FALSE(out.SomethingWasMade());
		}
		EXPECT_TRUE(GameList::SaveCustomTitleForPath(m_played, "My Title"));
		GameList::Refresh(true);
		EXPECT_EQ(Listed(m_other).title, "My Other Title");
		EXPECT_EQ(Listed(m_played).title, "My Title");
		EXPECT_TRUE(GameList::SaveCustomTitleForPath(m_played, ""));
	}
}

TEST_F(CdvdLock, ACustomTitleAndRegionOutliveAFullRescanAndARestart)
{
	GameList::Refresh(true);
	const GameList::Entry scanned = Listed(m_played);
	GameList::SaveCustomTitleForPath(m_played, "My Title");
	GameList::SaveCustomRegionForPath(m_played, static_cast<int>(GameList::Region::PAL_E));

	GameList::Refresh(true);
	EXPECT_EQ(Listed(m_played).title, "My Title");
	EXPECT_EQ(Listed(m_played).region, GameList::Region::PAL_E);

	// What the next start does: the list comes from the cache.
	GameList::Refresh(false, true);
	EXPECT_EQ(Listed(m_played).title, "My Title");
	EXPECT_EQ(Listed(m_played).region, GameList::Region::PAL_E);
	EXPECT_EQ(Listed(m_other).title, "Other");

	GameList::SaveCustomTitleForPath(m_played, "");
	GameList::SaveCustomRegionForPath(m_played, -1);
	GameList::Refresh(false, true);
	EXPECT_EQ(Listed(m_played).title, scanned.title);
	EXPECT_EQ(Listed(m_played).region, scanned.region);
}

TEST_F(CdvdLock, ATitleChangedOrRemovedDuringAScanDoesNotComeBack)
{
	GameList::Refresh(true);
	GameList::SaveCustomTitleForPath(m_played, "Old Title");
	GameList::SaveCustomTitleForPath(m_other, "Old Title");

	EditDuringScan progress([this] {
		GameList::SaveCustomTitleForPath(m_played, "My Title");
		GameList::SaveCustomTitleForPath(m_other, "");
	});
	GameList::Refresh(false, false, &progress);
	EXPECT_EQ(Listed(m_played).title, "My Title");
	EXPECT_EQ(Listed(m_other).title, "Other");

	GameList::Refresh(false, true);
	EXPECT_EQ(Listed(m_played).title, "My Title");
	EXPECT_EQ(Listed(m_other).title, "Other");
}

// The settings file cannot hold a '[' in the name of a section, so the game is under another name there.
TEST_F(CdvdLock, ACustomTitleIsFoundForAFileWithBracketsInItsName)
{
	const std::vector<u8> image = MakeImage("SLUS_999.03", 0x300000);
	const std::string path = Path::Combine(m_games, "Game [Disc 1].iso");
	ASSERT_TRUE(FileSystem::WriteBinaryFile(path.c_str(), image.data(), image.size()));
	GameList::Refresh(true);

	GameList::SaveCustomTitleForPath(path, "My Title");
	EXPECT_EQ(Listed(path).title, "My Title");
	EXPECT_EQ(GameList::GetCustomTitleForPath(path), "My Title");
}

namespace
{
	// A cache file as the released versions write it. Each of these games has an English title of its own.
	class CacheFile
	{
	public:
		CacheFile()
		{
			Add(u32{0x45434C47}); // the signature
			Add(u32{34}); // the version
		}

		void AddGame(const std::string& path, const char* serial, const char* title, const char* title_en)
		{
			FILESYSTEM_STAT_DATA sd;
			ASSERT_TRUE(FileSystem::StatFile(path.c_str(), &sd));
			for (const std::string& text : {path, std::string(serial), std::string(title), std::string("Sorted"), std::string(title_en)})
			{
				Add(static_cast<u32>(text.size()));
				m_data.insert(m_data.end(), text.begin(), text.end());
			}
			Add(static_cast<u8>(GameList::EntryType::PS2Disc));
			Add(static_cast<u8>(GameList::Region::NTSC_J));
			Add(static_cast<u64>(sd.Size));
			Add(static_cast<u64>(sd.ModificationTime));
			Add(u32{0x12345678}); // the CRC
			Add(u8{0}); // the compatibility rating
		}

		void Write() const
		{
			const std::string path = Path::Combine(EmuFolders::Cache, "gamelist.cache");
			ASSERT_TRUE(FileSystem::WriteBinaryFile(path.c_str(), m_data.data(), m_data.size()));
		}

	private:
		template <typename T>
		void Add(T value)
		{
			const u8* const bytes = reinterpret_cast<const u8*>(&value);
			m_data.insert(m_data.end(), bytes, bytes + sizeof(value));
		}

		std::vector<u8> m_data;
	};

	// Stops a scan as soon as it has listed so many games.
	class CancelScan final : public QuietProgress
	{
	public:
		explicit CancelScan(u32 games)
			: m_games(games)
		{
		}

		bool IsCancelled() const override { return GameList::GetEntryCount() >= m_games; }

	private:
		u32 m_games;
	};
} // namespace

TEST_F(CdvdLock, ACustomTitleIsShownAlsoWhereEnglishTitlesArePreferred)
{
	CacheFile cache;
	cache.AddGame(m_played, "SLPS-99901", "Original", "English");
	cache.Write();
	GameList::Refresh(false, true);
	EXPECT_EQ(Listed(m_played).GetTitle(false), "Original");
	EXPECT_EQ(Listed(m_played).GetTitle(true), "English");
	EXPECT_EQ(Listed(m_played).GetTitleSort(false), "Sorted");
	EXPECT_EQ(Listed(m_played).GetTitleSort(true), "English");

	GameList::SaveCustomTitleForPath(m_played, "My Title");
	for (const char* when : {"after the edit", "from the cache"})
	{
		EXPECT_EQ(Listed(m_played).GetTitle(false), "My Title") << when;
		EXPECT_EQ(Listed(m_played).GetTitle(true), "My Title") << when;
		EXPECT_EQ(Listed(m_played).GetTitleSort(true), "My Title") << when << ", in the place of the title it shows";
		EXPECT_EQ(Listed(m_played).title_en, "English") << when;
		GameList::Refresh(false, true);
	}

	// A custom region alone changes no title.
	GameList::SaveCustomTitleForPath(m_played, "");
	GameList::SaveCustomRegionForPath(m_played, static_cast<int>(GameList::Region::PAL_E));
	EXPECT_EQ(Listed(m_played).GetTitle(true), "English");
	GameList::Refresh(false, true);
	EXPECT_EQ(Listed(m_played).GetTitle(true), "English");
}

TEST_F(CdvdLock, AnEditAfterACancelledScanLosesNoGameFromTheCache)
{
	GameList::Refresh(true);
	CancelScan cancel(1);
	GameList::Refresh(false, false, &cancel);
	ASSERT_EQ(GameList::GetEntryCount(), 1u);
	GameList::SaveCustomTitleForPath(GameList::GetEntryByIndex(0)->path, "My Title");

	// From the cache alone.
	GameList::Refresh(false, true);
	EXPECT_EQ(Listed(m_played).serial, "SLUS-99901");
	EXPECT_EQ(Listed(m_other).serial, "SLUS-99902");
}

TEST_F(CdvdLock, ATitleRemovedAfterACancelledScanDoesNotComeBack)
{
	GameList::Refresh(true);
	GameList::SaveCustomTitleForPath(m_played, "Old Title");
	CancelScan cancel(0);
	GameList::Refresh(false, false, &cancel);
	ASSERT_EQ(GameList::GetEntryCount(), 0u);
	GameList::SaveCustomTitleForPath(m_played, "");

	GameList::Refresh(false, true);
	EXPECT_EQ(Listed(m_played).title, "Played");
}

TEST_F(CdvdLock, WhatACancelledScanLeftIsNotTakenForAFileThatIsReadAgain)
{
	for (const bool one_game : {true, false})
	{
		CacheFile cache;
		cache.AddGame(m_other, "SLUS-00000", "Outdated", "");
		cache.Write();
		CancelScan cancel(0);
		GameList::Refresh(false, false, &cancel);

		if (one_game)
			EXPECT_TRUE(GameList::RescanPath(m_other));
		else
			GameList::Refresh(true);
		EXPECT_EQ(Listed(m_other).serial, "SLUS-99902") << one_game;
		GameList::Refresh(false, true);
		EXPECT_EQ(Listed(m_other).serial, "SLUS-99902") << one_game;
	}
}

TEST_F(CdvdLock, ARescanIsRefusedWhileAGameHasTheDiscReader)
{
	StartPlaying();
	EXPECT_FALSE(OnAnotherThread([this] { return GameList::RescanPath(m_other); }));
	EXPECT_TRUE(GameReadsItsDisc());

	StopPlaying();
	EXPECT_TRUE(OnAnotherThread([this] { return GameList::RescanPath(m_other); }));
	EXPECT_EQ(Listed(m_other).serial, "SLUS-99902");
}

// An ELF is listed with the serial of the disc its settings name.
class CdvdLockElf : public CdvdLock
{
protected:
	void SetUp() override
	{
		CdvdLock::SetUp();
		m_elf = Path::Combine(m_games, "Homebrew.elf");
		const std::vector<u8> elf = MakeElf(0x300000);
		ASSERT_TRUE(FileSystem::WriteBinaryFile(m_elf.c_str(), elf.data(), elf.size()));
		SetDisc(m_played);
		GameList::Refresh(true);
		ASSERT_EQ(Listed(m_elf).type, GameList::EntryType::ELF);
		ASSERT_EQ(Listed(m_elf).serial, "SLUS-99901");
	}

	void SetDisc(const std::string& path)
	{
		INISettingsInterface settings(VMManager::GetGameSettingsPath({}, cdvdGetElfCRC(m_elf)));
		settings.SetStringValue("EmuCore", "DiscPath", path.c_str());
		ASSERT_TRUE(settings.Save());
	}

	std::string m_elf;
};

TEST_F(CdvdLockElf, ADiscChosenDuringAGameIsReadByTheNextScan)
{
	StartPlaying();
	SetDisc(m_other);
	EXPECT_FALSE(OnAnotherThread([this] { return GameList::RescanPath(m_elf); }));
	EXPECT_TRUE(GameReadsItsDisc());
	EXPECT_EQ(Listed(m_elf).serial, "SLUS-99901");
	StopPlaying();

	GameList::Refresh(false);
	EXPECT_EQ(Listed(m_elf).serial, "SLUS-99902");
	EXPECT_EQ(Listed(m_played).serial, "SLUS-99901");

	// And it is kept: from the cache alone.
	GameList::Refresh(false, true);
	EXPECT_EQ(Listed(m_elf).serial, "SLUS-99902");
}

// A start with -batch does not scan: its list is what the cache holds.
TEST_F(CdvdLockElf, AGameThatWaitsForTheNextScanIsListedFromTheCacheUntilThen)
{
	StartPlaying();
	SetDisc(m_other);
	EXPECT_FALSE(OnAnotherThread([this] { return GameList::RescanPath(m_elf); }));
	StopPlaying();

	GameList::Refresh(false, true);
	EXPECT_EQ(Listed(m_elf).serial, "SLUS-99901");

	// The edit writes the listed games to the cache. The game still waits for its scan.
	GameList::SaveCustomTitleForPath(m_played, "My Title");
	GameList::Refresh(false);
	EXPECT_EQ(Listed(m_elf).serial, "SLUS-99902");
}

TEST_F(CdvdLockElf, ADiscChosenDuringAScanIsReadByThatScan)
{
	EditDuringScan progress([this] {
		SetDisc(m_other);
		EXPECT_FALSE(OnAnotherThread([this] { return GameList::RescanPath(m_elf); }));
	});
	GameList::Refresh(false, false, &progress);
	EXPECT_EQ(Listed(m_elf).serial, "SLUS-99902");
	EXPECT_EQ(Listed(m_other).serial, "SLUS-99902");
}

TEST_F(CdvdLock, AnAchievementHashWaitsForTheDiscReader)
{
	const std::string expected = Achievements::GetGameHashForImage(m_other);
	ASSERT_EQ(expected.size(), 32u);
	StartPlaying();

	std::future<std::string> hash =
		std::async(std::launch::async, [this] { return Achievements::GetGameHashForImage(m_other); });
	EXPECT_EQ(hash.wait_for(200ms), std::future_status::timeout);
	EXPECT_TRUE(GameReadsItsDisc());

	StopPlaying();
	EXPECT_EQ(hash.get(), expected);
}

TEST_F(CdvdLock, LookingUpAnUnlistedImageWaitsForTheDiscReader)
{
	StartPlaying();

	std::string serial;
	u32 crc = 0;
	std::future<bool> found = std::async(std::launch::async,
		[&] { return GameList::GetSerialAndCRCForFilename(m_other.c_str(), &serial, &crc); });
	EXPECT_EQ(found.wait_for(200ms), std::future_status::timeout);
	EXPECT_TRUE(GameReadsItsDisc());

	StopPlaying();
	EXPECT_TRUE(found.get());
	EXPECT_EQ(serial, "SLUS-99902");
	EXPECT_NE(crc, 0u);
}

TEST_F(CdvdLock, IdentifyingAnImageWaitsForAnotherThatIsBeingRead)
{
	ASSERT_TRUE(cdvdLock());
	std::future<GameList::Entry> found = Identify(m_other);
	EXPECT_EQ(found.wait_for(200ms), std::future_status::timeout);

	cdvdUnlock();
	const GameList::Entry entry = found.get();
	EXPECT_EQ(entry.serial, "SLUS-99902");
	EXPECT_NE(entry.crc, 0u);
	EXPECT_EQ(entry.title, "Other");

	// It lets go of the lock again.
	EXPECT_EQ(Identify(m_played).get().serial, "SLUS-99901");
}

#ifdef PCSX2_RECOMPILER_TESTS
TEST_F(CdvdLock, IdentifyingAnImageIsRefusedAtOnceWhileAGameRuns)
{
	StartPlaying();
	for (const VMState state : {VMState::Running, VMState::Paused})
	{
		VMManager::Internal::SetStateForTests(state);
		EXPECT_TRUE(IsRefusedAtOnce(m_other)) << "state " << static_cast<int>(state);
		EXPECT_TRUE(GameReadsItsDisc());
	}
}

TEST_F(CdvdLock, IdentifyingAnImageIsRefusedAtOnceWhileAGameBoots)
{
	StartPlaying();
	VMManager::Internal::SetStateForTests(VMState::Initializing);
	EXPECT_TRUE(IsRefusedAtOnce(m_other));
	EXPECT_TRUE(GameReadsItsDisc());
}

TEST_F(CdvdLock, IdentifyingAnImageWaitsForAGameThatIsClosing)
{
	StartPlaying();
	VMManager::Internal::SetStateForTests(VMState::Stopping);
	std::future<GameList::Entry> found = Identify(m_other);
	EXPECT_EQ(found.wait_for(200ms), std::future_status::timeout);
	EXPECT_TRUE(GameReadsItsDisc());

	StopPlaying();
	EXPECT_EQ(found.get().serial, "SLUS-99902");
}

TEST_F(CdvdLock, AnElfNeedsTheDiscReaderOnlyForADiscOfItsOwn)
{
	const std::string path = Path::Combine(m_games, "Homebrew.elf");
	const std::vector<u8> elf = MakeElf(0x300000);
	ASSERT_TRUE(FileSystem::WriteBinaryFile(path.c_str(), elf.data(), elf.size()));
	StartPlaying();
	VMManager::Internal::SetStateForTests(VMState::Running);

	const u32 crc = Identify(path).get().crc;
	EXPECT_NE(crc, 0u);
	EXPECT_TRUE(GameReadsItsDisc());

	// The player pairs it with a disc.
	const std::string ini = VMManager::GetGameSettingsPath(std::string_view(), crc);
	ASSERT_TRUE(FileSystem::WriteStringToFile(ini.c_str(), "[EmuCore]\nDiscPath = " + m_other + "\n"));
	EXPECT_TRUE(IsRefusedAtOnce(path));
	EXPECT_TRUE(GameReadsItsDisc());

	StopPlaying();
	EXPECT_EQ(Identify(path).get().serial, "SLUS-99902");
}
#endif

TEST_F(CdvdLock, ABootWaitsForAnImageThatIsBeingIdentified)
{
	std::promise<void> reading;
	std::thread probe([&reading] {
		const bool locked = cdvdLock();
		reading.set_value();
		std::this_thread::sleep_for(200ms);
		if (locked)
			cdvdUnlock();
	});
	reading.get_future().wait();

	// A missing file ends the boot right after it has the disc reader.
	VMBootParameters params;
	params.filename = Path::Combine(m_games, "Missing.iso");
	params.source_type = CDVD_SourceType::Iso;
	Error error;
	EXPECT_EQ(VMManager::Initialize(params, &error), VMBootResult::StartupFailure);
	probe.join();
	EXPECT_NE(error.GetDescription().find("Missing.iso"), std::string::npos) << error.GetDescription();
}

TEST_F(CdvdLock, TheImageVerifierClosesItsImageBeforeItLetsGo)
{
	IsoHasher hasher;
	Error error;
	ASSERT_TRUE(hasher.Open(m_other, &error)) << error.GetDescription();

	// A boot that waits for the lock opens its disc as soon as the lock is free.
	static bool s_free_at_close;
	s_free_at_close = false;
	CDVD_API api = CDVDapi_Iso;
	api.close = [] {
		s_free_at_close |= OnAnotherThread([] {
			const bool locked = cdvdLock();
			if (locked)
				cdvdUnlock();
			return locked;
		});
		CDVDapi_Iso.close();
	};
	CDVD = &api;
	hasher.Close();
	CDVD = &CDVDapi_NoDisc;
	EXPECT_FALSE(s_free_at_close);
}

namespace
{
	// What the image verifier finds in an image.
	struct Verified
	{
		u32 sectors = 0;
		std::string hash;
		std::vector<std::string> errors;
	};

	Verified Verify(const std::string& path)
	{
		IsoHasher hasher;
		Error error;
		EXPECT_TRUE(hasher.Open(path, &error)) << error.GetDescription();
		if (hasher.GetTrackCount() != 1)
			return {};
		QuietProgress progress;
		hasher.ComputeHashes(&progress);
		return {hasher.GetTracks()[0].sectors, hasher.GetTracks()[0].hash, std::move(progress.errors)};
	}

	std::string Md5(const std::vector<u8>& data)
	{
		MD5Digest md5;
		md5.Update(data.data(), static_cast<u32>(data.size()));
		u8 digest[16];
		md5.Final(digest);
		std::string text;
		for (const u8 byte : digest)
			text += fmt::format("{:02x}", byte);
		return text;
	}
} // namespace

// Nero puts 150 sectors of its own before the disc's first.
TEST_F(CdvdLock, ANeroImageHoldsTheSameDiscAsAPlainOne)
{
	const std::vector<u8> plain = MakeImage("SLUS_999.02", 0x200000); // m_other
	std::vector<u8> nero(150 * SECTOR);
	nero.insert(nero.end(), plain.begin(), plain.end());
	const std::string flat = Path::Combine(m_games, "Nero.iso");
	const std::string packed = Path::Combine(m_games, "Nero.gz");
	ASSERT_TRUE(FileSystem::WriteBinaryFile(flat.c_str(), nero.data(), nero.size()));
	WriteGzip(packed, nero);

	const Verified expected = Verify(m_other);
	EXPECT_EQ(expected.sectors, IMAGE_SECTORS);
	EXPECT_EQ(expected.hash.size(), 32u);
	for (const std::string& path : {flat, packed})
	{
		const Verified found = Verify(path);
		EXPECT_EQ(found.sectors, IMAGE_SECTORS) << path;
		EXPECT_EQ(found.hash, expected.hash) << path;
		EXPECT_TRUE(found.errors.empty()) << path;

		const std::string chd = path + ".chd";
		const ChdWriter::Result converted = ChdWriter::ConvertImage(path, chd, {}, nullptr);
		EXPECT_TRUE(converted.ok) << path << ": " << converted.error;
		if (converted.ok)
			EXPECT_EQ(Verify(chd).hash, expected.hash) << path;
	}
}

// A dual-layer disc has a second volume where its first one ends.
TEST_F(CdvdLock, TheSecondLayerIsFoundInEveryFormOfTheImage)
{
	const std::vector<u8> one = MakeImage("SLUS_999.07", 0x700000);
	std::vector<u8> two = one;
	two.insert(two.end(), one.begin() + 16 * SECTOR, one.end());
	for (const auto& [disc, layers] : {std::pair(one, 1), std::pair(two, 2)})
	{
		std::vector<u8> nero(150 * SECTOR);
		nero.insert(nero.end(), disc.begin(), disc.end());
		const std::string flat = Path::Combine(m_games, fmt::format("{} layers.iso", layers));
		const std::string flat_nero = Path::Combine(m_games, fmt::format("{} layers Nero.iso", layers));
		const std::string packed_nero = Path::Combine(m_games, fmt::format("{} layers Nero.gz", layers));
		ASSERT_TRUE(FileSystem::WriteBinaryFile(flat.c_str(), disc.data(), disc.size()));
		ASSERT_TRUE(FileSystem::WriteBinaryFile(flat_nero.c_str(), nero.data(), nero.size()));
		WriteGzip(packed_nero, nero);
		for (const std::string& path : {flat, flat_nero, packed_nero})
		{
			ASSERT_TRUE(cdvdLock());
			CDVDsys_SetFile(CDVD_SourceType::Iso, path);
			CDVDsys_ChangeSource(CDVD_SourceType::Iso);
			EXPECT_TRUE(DoCDVDopen(nullptr)) << path;
			s32 dual = -1;
			u32 layer1 = 0;
			EXPECT_EQ(CDVD->getDualInfo(&dual, &layer1), 0) << path;
			EXPECT_EQ(dual, layers - 1) << path;
			EXPECT_EQ(layer1, IMAGE_SECTORS) << path;
			DoCDVDclose();
			cdvdUnlock();
		}
	}
}

// A mounted disc of two layers whose file changes while it is open.
class SecondLayer : public CdvdLock
{
protected:
	// Far enough from the start that it is not read ahead when the image is opened.
	static constexpr u32 LAYER1 = 1024;

	void SetUp() override
	{
		CdvdLock::SetUp();
		m_image = MakeImage("SLUS_999.07", 0x700000);
		std::memcpy(&m_image[16 * SECTOR + offsetof(IsoReader::ISOPrimaryVolumeDescriptor, total_sectors_le)], &LAYER1, sizeof(LAYER1));
		m_image.resize(2 * LAYER1 * SECTOR);
		std::memcpy(&m_image[LAYER1 * SECTOR], &m_image[16 * SECTOR], SECTOR);
		m_path = Path::Combine(m_games, "2 layers.iso");
		ASSERT_TRUE(FileSystem::WriteBinaryFile(m_path.c_str(), m_image.data(), m_image.size()));
		ASSERT_TRUE(cdvdLock());
		CDVDsys_ChangeSource(CDVD_SourceType::Iso);
		ASSERT_TRUE(CDVD->open(m_path, nullptr));
	}

	void TearDown() override
	{
		DoCDVDclose();
		cdvdUnlock();
		CdvdLock::TearDown();
	}

	// The first sectors of the image are what the file holds from now on.
	void WriteFile(u32 sectors)
	{
		{
			const auto file = FileSystem::OpenManagedCFile(m_path.c_str(), "r+b");
			ASSERT_NE(file, nullptr);
			ASSERT_EQ(std::fwrite(m_image.data(), SECTOR, sectors, file.get()), sectors);
		}
		std::filesystem::resize_file(m_path, sectors * SECTOR);

		// The reader's cache is small: these sectors take the place of all that it has.
		u8 sector[SECTOR];
		for (u32 lsn = 17; lsn < LAYER1; lsn += 32)
			EXPECT_EQ(DoCDVDreadSector(sector, lsn, CDVD_MODE_2048), 0);
	}

	static int Layers()
	{
		s32 dual = -1;
		u32 layer1 = 0;
		EXPECT_EQ(CDVD->getDualInfo(&dual, &layer1), 0);
		EXPECT_EQ(layer1, (dual == 1) ? LAYER1 : (2 * LAYER1));
		return dual + 1;
	}

	std::vector<u8> m_image;
	std::string m_path;
};

TEST_F(SecondLayer, IsLookedForAgainWhenItCouldNotBeRead)
{
	WriteFile(LAYER1);
	EXPECT_EQ(Layers(), 1);
	EXPECT_EQ(Layers(), 1);
	WriteFile(2 * LAYER1);
	EXPECT_EQ(Layers(), 2);
}

// The drive asks at every seek.
TEST_F(SecondLayer, IsNotLookedForAgainWhenItWasFound)
{
	EXPECT_EQ(Layers(), 2);
	WriteFile(LAYER1);
	EXPECT_EQ(Layers(), 2);
}

TEST_F(SecondLayer, IsNotLookedForAgainWhenThereWasNone)
{
	std::vector<u8> descriptor(SECTOR);
	std::swap_ranges(descriptor.begin(), descriptor.end(), &m_image[LAYER1 * SECTOR]);
	WriteFile(2 * LAYER1);
	EXPECT_EQ(Layers(), 1);

	std::swap_ranges(descriptor.begin(), descriptor.end(), &m_image[LAYER1 * SECTOR]);
	WriteFile(2 * LAYER1);
	EXPECT_EQ(Layers(), 1);
}

TEST_F(CdvdLock, ACdSectorReadFillsWhatItsModeAsksForAndNoMore)
{
	struct
	{
		int mode;
		u32 first, length;
	} constexpr READS[] = {
		{CDVD_MODE_2352, 0, 2352}, {CDVD_MODE_2340, 12, 2340}, {CDVD_MODE_2328, 24, 2328}, {CDVD_MODE_2048, 24, 2048}};

	const std::string path = Path::Combine(m_games, "Layout.bin");
	for (const CdLayout& layout : CD_LAYOUTS)
	{
		const u32 kept = layout.last - layout.first + layout.subchannel;
		const std::vector<u8> raw = MakeRawSectors(MakeImage("SLUS_999.06", 0x600000), layout);
		const std::vector<u8> image = MakeCdImage(raw, layout);
		ASSERT_TRUE(FileSystem::WriteBinaryFile(path.c_str(), image.data(), image.size()));

		ASSERT_TRUE(cdvdLock());
		CDVDsys_SetFile(CDVD_SourceType::Iso, path);
		CDVDsys_ChangeSource(CDVD_SourceType::Iso);
		EXPECT_TRUE(DoCDVDopen(nullptr)) << kept;
		for (const auto& read : READS)
		{
			std::vector<u8> sector(CD_FRAMESIZE_RAW + 64, 0xee);
			EXPECT_EQ(DoCDVDreadSector(sector.data(), ELF_LSN, read.mode), 0) << kept << " mode " << read.mode;
			EXPECT_EQ(std::memcmp(sector.data(), &raw[ELF_LSN * RAW_SECTOR + read.first], read.length), 0)
				<< kept << " mode " << read.mode;
			EXPECT_TRUE(std::all_of(sector.begin() + read.length, sector.end(), [](u8 byte) { return byte == 0xee; }))
				<< "written past the end: " << kept << " mode " << read.mode;
		}
		DoCDVDclose();
		cdvdUnlock();
	}
}

TEST_F(CdvdLock, TheImageVerifierHashesTheRawSectorsOfEveryCdLayout)
{
	const std::string path = Path::Combine(m_games, "Layout.bin");
	for (const CdLayout& layout : CD_LAYOUTS)
	{
		const u32 kept = layout.last - layout.first + layout.subchannel;
		const std::vector<u8> raw = MakeRawSectors(MakeImage("SLUS_999.06", 0x600000), layout);
		const std::vector<u8> image = MakeCdImage(raw, layout);
		ASSERT_TRUE(FileSystem::WriteBinaryFile(path.c_str(), image.data(), image.size()));

		const Verified found = Verify(path);
		EXPECT_EQ(found.sectors, IMAGE_SECTORS) << kept;
		EXPECT_EQ(found.hash, Md5(raw)) << kept;
		EXPECT_TRUE(found.errors.empty()) << kept;
	}
}

// Reads of the disc are dumped to a file, as with "Save CDVD Block Dump" in the desktop app.
class BlockDump : public CdvdLock
{
protected:
	void SetUp() override
	{
		CdvdLock::SetUp();
		m_dumps = Path::Combine(m_root, "dumps");
		m_old_folder = std::exchange(EmuConfig.CurrentBlockdump, m_dumps);
	}

	void TearDown() override
	{
		EmuConfig.CurrentBlockdump = m_old_folder;
		CdvdLock::TearDown();
	}

	// Calls `read` with dumping on. Gives back the path of the dump.
	std::string Dump(const std::function<void()>& read)
	{
		std::error_code ec;
		std::filesystem::remove_all(m_dumps, ec);
		EXPECT_TRUE(FileSystem::CreateDirectoryPath(m_dumps.c_str(), true));
		EmuConfig.CdvdDumpBlocks = true;
		read();
		EmuConfig.CdvdDumpBlocks = false;
		FileSystem::FindResultsArray found;
		EXPECT_TRUE(FileSystem::FindFiles(m_dumps.c_str(), "*.dump", FILESYSTEM_FIND_FILES, &found));
		return found.empty() ? std::string() : found[0].FileName;
	}

	static constexpr size_t HEADER = 16;

private:
	std::string m_dumps, m_old_folder;
};

// The dump of a CD has room for the subchannel, which the disc reader does not give out.
TEST_F(BlockDump, ACdSectorIsTheRawSectorAndZerosWhateverModeItIsReadIn)
{
	const CdLayout& layout = CD_LAYOUTS[std::size(CD_LAYOUTS) - 1];
	const std::vector<u8> raw = MakeRawSectors(MakeImage("SLUS_999.06", 0x600000), layout);
	const std::vector<u8> image = MakeCdImage(raw, layout);
	const std::string path = Path::Combine(m_games, "Layout.bin");
	ASSERT_TRUE(FileSystem::WriteBinaryFile(path.c_str(), image.data(), image.size()));

	for (const int mode : {CDVD_MODE_2048, CDVD_MODE_2328, CDVD_MODE_2340, CDVD_MODE_2352})
	{
		SCOPED_TRACE(fmt::format("mode {}", mode));
		const std::string file = Dump([&] {
			ASSERT_TRUE(cdvdLock());
			CDVDsys_SetFile(CDVD_SourceType::Iso, path);
			CDVDsys_ChangeSource(CDVD_SourceType::Iso);
			EXPECT_TRUE(DoCDVDopen(nullptr));
			std::vector<u8> sector(CD_FRAMESIZE_RAW, 0xee);
			EXPECT_EQ(DoCDVDreadSector(sector.data(), CNF_LSN, mode), 0);
			EXPECT_EQ(DoCDVDreadTrack(ELF_LSN, mode), 0);
			s32 result;
			while ((result = DoCDVDgetBuffer(sector.data())) == -2)
				std::this_thread::sleep_for(1ms);
			EXPECT_EQ(result, 0);
			DoCDVDclose();
			cdvdUnlock();
		});

		const std::optional<std::vector<u8>> dump = FileSystem::ReadBinaryFile(file.c_str());
		ASSERT_TRUE(dump.has_value());
		constexpr size_t ENTRY = sizeof(u32) + CD_FRAMESIZE_RAW; // the sector's number and the sector
		ASSERT_EQ(dump->size(), HEADER + 2 * ENTRY);
		for (const u32 lsn : {CNF_LSN, ELF_LSN})
		{
			const u8* const entry = &(*dump)[HEADER + (lsn - CNF_LSN) * ENTRY];
			u32 number;
			std::memcpy(&number, entry, sizeof(number));
			EXPECT_EQ(number, lsn);
			EXPECT_EQ(std::memcmp(entry + sizeof(u32), &raw[lsn * RAW_SECTOR], RAW_SECTOR), 0) << "sector " << lsn;
			EXPECT_TRUE(std::all_of(entry + sizeof(u32) + RAW_SECTOR, entry + ENTRY, [](u8 byte) { return byte == 0; }))
				<< "sector " << lsn;
		}
	}
}

TEST_F(BlockDump, TheDumpOfAWholeDvdIsTheSameDisc)
{
	Verified original;
	const std::string file = Dump([&] { original = Verify(m_other); });
	const Verified dumped = Verify(file);
	EXPECT_EQ(dumped.sectors, IMAGE_SECTORS);
	EXPECT_EQ(dumped.hash.size(), 32u);
	EXPECT_EQ(dumped.hash, original.hash);
	EXPECT_EQ(dumped.errors, std::vector<std::string>());
}

TEST_F(BlockDump, TheDiscEndsAfterItsLastSector)
{
	// The size comes from the header: this dump holds none of its sectors yet.
	const u32 header[HEADER / sizeof(u32)] = {0x32564442 /* BDV2 */, SECTOR, IMAGE_SECTORS, 0};
	const std::string path = Path::Combine(m_games, "Empty.dump");
	ASSERT_TRUE(FileSystem::WriteBinaryFile(path.c_str(), header, sizeof(header)));

	BlockdumpFileReader reader;
	ASSERT_TRUE(reader.Open(path, nullptr));
	EXPECT_EQ(reader.ChunkForOffset(IMAGE_SECTORS * SECTOR - 1).chunkID, IMAGE_SECTORS - 1);
	EXPECT_EQ(reader.ChunkForOffset(IMAGE_SECTORS * SECTOR).chunkID, -1);
	EXPECT_EQ(reader.ChunkForOffset((IMAGE_SECTORS + 150) * SECTOR).chunkID, -1);
	reader.Close();
}

TEST_F(CdvdLock, ASectorThatCannotBeReadIsAnErrorInEveryMode)
{
	const std::string damaged = Path::Combine(m_games, "Damaged.cso");
	const std::vector<u8> cso = MakeCsoWithABadSector(MakeImage("SLUS_999.04", 0x400000), 25);
	ASSERT_TRUE(FileSystem::WriteBinaryFile(damaged.c_str(), cso.data(), cso.size()));

	ASSERT_TRUE(cdvdLock());
	CDVDsys_SetFile(CDVD_SourceType::Iso, damaged);
	CDVDsys_ChangeSource(CDVD_SourceType::Iso);
	Error error;
	EXPECT_TRUE(DoCDVDopen(&error)) << error.GetDescription();
	for (const int mode : {CDVD_MODE_2048, CDVD_MODE_2328, CDVD_MODE_2340, CDVD_MODE_2352})
	{
		u8 sector[2352];
		EXPECT_EQ(DoCDVDreadSector(sector, 24, mode), 0) << "mode " << mode;
		EXPECT_EQ(DoCDVDreadSector(sector, 25, mode), -1) << "mode " << mode;
		EXPECT_EQ(DoCDVDreadSector(sector, 26, mode), 0) << "mode " << mode;
	}
	DoCDVDclose();
	cdvdUnlock();
}

// A CSO or ZSO is made of frames, and the disc need not end where one does: a CD image with raw sectors hardly ever
// does. The last frame may then be stored short or filled up to a whole one.
TEST_F(CdvdLock, ACompressedImageIsReadToItsEndWhateverItsLastFrameHolds)
{
	// Long enough that the last sector is not read ahead while the image is opened.
	constexpr u32 SECTORS = 403;
	std::vector<u8> disc = MakeImage("SLUS_999.08", 0x800000);
	for (u32 i = static_cast<u32>(disc.size()); i < SECTORS * SECTOR; i++)
		disc.push_back(static_cast<u8>((i / SECTOR) * 7 + (i % 64)));
	const CdLayout& raw = CD_LAYOUTS[2];

	for (const auto& [image, sector_size] : {std::pair(disc, SECTOR), std::pair(MakeCdImage(MakeRawSectors(disc, raw), raw), RAW_SECTOR)})
	for (const Codec codec : {Codec::Stored, Codec::Deflate, Codec::LZ4})
	for (const u32 frame_size : {2048u, 16384u})
	for (const u8 index_shift : {0, 5})
	for (const bool fill_last : {false, true})
	for (const bool precache : {false, true})
	{
		SCOPED_TRACE(fmt::format("sectors of {}, codec {}, frames of {}, index shift {}, last frame {}, {}", sector_size,
			static_cast<int>(codec), frame_size, index_shift, fill_last ? "filled up" : "short", precache ? "from memory" : "from the file"));
		const std::string path = Path::Combine(m_games, (codec == Codec::LZ4) ? "Frames.zso" : "Frames.cso");
		const std::vector<u8> packed = MakeCso(image, {codec, frame_size, index_shift, fill_last});
		ASSERT_TRUE(FileSystem::WriteBinaryFile(path.c_str(), packed.data(), packed.size()));

		InputIsoFile iso;
		Error error;
		ASSERT_TRUE(iso.Open(path, &error)) << error.GetDescription();
		ASSERT_EQ(iso.GetBlockCount(), SECTORS);
		ASSERT_EQ(iso.GetBlockSize(), sector_size);
		QuietProgress progress;
		if (precache)
			ASSERT_TRUE(iso.Precache(&progress, &error)) << error.GetDescription();

		// The last sector first, before anything near it is in the reader's cache, and then all of them.
		std::vector<u32> bad, overrun;
		for (u32 i = 0; i <= SECTORS; i++)
		{
			const u32 lsn = (i == 0) ? (SECTORS - 1) : (i - 1);
			std::vector<u8> buffer(iso.GetBlockOffset() + sector_size + 16384, 0xee);
			u8* const sector = &buffer[iso.GetBlockOffset()];
			if (iso.ReadSync(buffer.data(), lsn) != static_cast<int>(sector_size) ||
				std::memcmp(sector, &image[static_cast<size_t>(lsn) * sector_size], sector_size) != 0)
				bad.push_back(lsn);
			if (!std::all_of(sector + sector_size, buffer.data() + buffer.size(), [](u8 byte) { return byte == 0xee; }))
				overrun.push_back(lsn);
		}
		EXPECT_EQ(bad, std::vector<u32>()) << "not read";
		EXPECT_EQ(overrun, std::vector<u32>()) << "written past the end";
	}
}

TEST_F(CdvdLock, ACompressedImageWithAShortLastFrameVerifiesAndConverts)
{
	std::vector<u8> image = MakeImage("SLUS_999.08", 0x800000);
	image.resize(image.size() + 3 * SECTOR, 0x44);
	const std::string plain = Path::Combine(m_games, "Frames.iso");
	const std::string packed = Path::Combine(m_games, "Frames.cso");
	const std::vector<u8> cso = MakeCso(image, {Codec::Deflate, 16384});
	ASSERT_TRUE(FileSystem::WriteBinaryFile(plain.c_str(), image.data(), image.size()));
	ASSERT_TRUE(FileSystem::WriteBinaryFile(packed.c_str(), cso.data(), cso.size()));

	const Verified found = Verify(packed);
	EXPECT_EQ(found.sectors, IMAGE_SECTORS + 3);
	EXPECT_EQ(found.hash, Verify(plain).hash);
	EXPECT_EQ(found.errors, std::vector<std::string>());

	const std::string chd = Path::Combine(m_games, "Frames.chd");
	const ChdWriter::Result converted = ChdWriter::ConvertImage(packed, chd, {}, nullptr);
	ASSERT_TRUE(converted.ok) << converted.error;
	EXPECT_EQ(Verify(chd).hash, Verify(plain).hash);
}

// The file says how long a frame's compressed data is. The reader's buffer holds 256 KB, or the most that a frame can take
// and the alignment of the index when that is more.
TEST_F(CdvdLock, ACompressedFrameThatDoesNotFitTheReadersBufferIsAnError)
{
	struct
	{
		u32 frame_size;
		u8 index_shift;
		u32 buffer_size;
	} constexpr FORMS[] = {{2048, 0, 256 * 1024}, {2048, 5, 256 * 1024}, {1024 * 1024, 5, 1024 * 1024 + 4128 + 32}};

	const std::string path = Path::Combine(m_games, "Long frame.cso");
	for (const auto& form : FORMS)
	for (const bool fits : {true, false})
	for (const bool precache : {false, true})
	{
		SCOPED_TRACE(fmt::format("frames of {}, index shift {}, {}, {}", form.frame_size, form.index_shift,
			fits ? "fits" : "does not fit", precache ? "from memory" : "from the file"));
		std::vector<u8> image = MakeImage("SLUS_999.09", 0x900000);
		const u32 frames = std::max<u32>(image.size() / form.frame_size, 1) + 1;
		AddNoise(image, (frames * form.frame_size - image.size()) / SECTOR);
		const u32 sectors = static_cast<u32>(image.size() / SECTOR);
		const std::vector<u8> last_frame(image.end() - form.frame_size, image.end());
		std::vector<u8> cso = MakeCso(image, {Codec::Deflate, form.frame_size, form.index_shift});
		ReplaceLastFrame(cso, frames, form.index_shift,
			PadDeflate(Compress(last_frame, Codec::Deflate), form.buffer_size + (fits ? 0 : (1 << form.index_shift))));
		ASSERT_TRUE(FileSystem::WriteBinaryFile(path.c_str(), cso.data(), cso.size()));

		InputIsoFile iso;
		Error error;
		ASSERT_TRUE(iso.Open(path, &error)) << error.GetDescription();
		QuietProgress progress;
		if (precache)
			ASSERT_TRUE(iso.Precache(&progress, &error)) << error.GetDescription();
		u8 sector[CD_FRAMESIZE_RAW + 24];
		EXPECT_EQ(iso.ReadSync(sector, sectors - 1), fits ? static_cast<int>(SECTOR) : -1);
		if (fits)
			EXPECT_EQ(std::memcmp(sector + iso.GetBlockOffset(), &image[(sectors - 1) * SECTOR], SECTOR), 0);
		EXPECT_EQ(iso.ReadSync(sector, CNF_LSN), static_cast<int>(SECTOR));
	}
}

// Where a frame ends is where the next one starts. A wrong entry loses the frame that starts there, and not the one
// before it, whatever length that one seems to have.
TEST_F(CdvdLock, AWrongIndexEntryLosesOnlyTheFrameThatStartsThere)
{
	constexpr u32 SECTORS = 403;
	constexpr u32 WRONG = 50; // most of the file follows it
	std::vector<u8> image = MakeImage("SLUS_999.09", 0x900000);
	AddNoise(image, SECTORS - IMAGE_SECTORS);

	for (const Codec codec : {Codec::Deflate, Codec::LZ4})
	for (const u32 entry : {WRONG, SECTORS}) // the last one is only an end
	for (const u32 value : {0u, 100u, 600000u, 0x7fffffffu})
	for (const bool precache : {false, true})
	{
		SCOPED_TRACE(fmt::format("codec {}, entry {} is {}, {}", static_cast<int>(codec), entry, value,
			precache ? "from memory" : "from the file"));
		const std::string path = Path::Combine(m_games, (codec == Codec::LZ4) ? "Wrong index.zso" : "Wrong index.cso");
		std::vector<u8> packed = MakeCso(image, {codec});
		std::memcpy(&packed[CSO_HEADER_SIZE + entry * sizeof(value)], &value, sizeof(value));
		ASSERT_TRUE(FileSystem::WriteBinaryFile(path.c_str(), packed.data(), packed.size()));

		InputIsoFile iso;
		Error error;
		ASSERT_TRUE(iso.Open(path, &error)) << error.GetDescription();
		QuietProgress progress;
		if (precache)
			ASSERT_TRUE(iso.Precache(&progress, &error)) << error.GetDescription();
		std::vector<u32> bad;
		for (u32 lsn = 0; lsn < SECTORS; lsn++)
		{
			u8 sector[CD_FRAMESIZE_RAW + 24];
			if (iso.ReadSync(sector, lsn) != static_cast<int>(SECTOR) ||
				std::memcmp(sector + iso.GetBlockOffset(), &image[lsn * SECTOR], SECTOR) != 0)
				bad.push_back(lsn);
		}
		EXPECT_EQ(bad, (entry == SECTORS) ? std::vector<u32>() : std::vector<u32>{WRONG});
	}
}

TEST_F(CdvdLock, AZsoFrameThatHoldsLessThanItsSectorsIsAnError)
{
	std::vector<u8> image = MakeImage("SLUS_999.09", 0x900000);
	AddNoise(image, IMAGE_SECTORS);
	const u32 last = static_cast<u32>(image.size() / SECTOR) - 1;
	for (const u32 missing : {1u, SECTOR / 2})
	{
		const std::string path = Path::Combine(m_games, fmt::format("Short by {}.zso", missing));
		std::vector<u8> zso = MakeCso(image, {Codec::LZ4});
		ReplaceLastFrame(zso, last + 1, 0, Compress({&image[last * SECTOR], &image[last * SECTOR] + SECTOR - missing}, Codec::LZ4));
		ASSERT_TRUE(FileSystem::WriteBinaryFile(path.c_str(), zso.data(), zso.size()));

		const Verified found = Verify(path);
		EXPECT_EQ(found.hash, "") << missing;
		EXPECT_EQ(found.errors, std::vector<std::string>{fmt::format("Read error at LSN {}", last)}) << missing;
		EXPECT_FALSE(ChdWriter::ConvertImage(path, path + ".chd", {}, nullptr).ok) << missing;
	}
}

// The header says how much memory the index and a frame take, so it is checked before any is taken. Each case changes one of
// its fields and nothing else.
TEST_F(CdvdLock, ACompressedImageWithADamagedHeaderIsRefused)
{
	constexpr size_t TOTAL_BYTES = 8, FRAME_SIZE = 16, INDEX_SHIFT = 21;
	const std::string opened, wrong_size = "The image size in the CSO header does not fit the file.",
							  too_large = "The frame size or the alignment in the CSO header is too large.";
	const std::vector<u8> image = MakeImage("SLUS_999.11", 0xb00000);
	const u64 total_bytes = image.size();
	const std::string path = Path::Combine(m_games, "Header.cso");
	const auto open = [&path](std::vector<u8> cso, size_t field, const auto& value, u64 file_size = 0) {
		std::memcpy(&cso[field], &value, sizeof(value));
		EXPECT_TRUE(FileSystem::WriteBinaryFile(path.c_str(), cso.data(), cso.size()));
		if (file_size != 0)
			std::filesystem::resize_file(path, file_size);
		CsoFileReader reader;
		Error error;
		EXPECT_NE(reader.Open(path, &error), error.IsValid());
		reader.Close();
		return error.GetDescription();
	};

	for (const Codec codec : {Codec::Deflate, Codec::LZ4})
	{
		SCOPED_TRACE(static_cast<int>(codec));
		const std::vector<u8> cso = MakeCso(image, {codec});
		EXPECT_EQ(open(cso, TOTAL_BYTES, total_bytes), opened);
		for (const u32 bit : {43u, 54u, 63u})
			EXPECT_EQ(open(cso, TOTAL_BYTES, total_bytes | (u64{1} << bit)), wrong_size) << "bit " << bit;
		for (const u32 frame_size : {1u << 27, 1u << 31})
			EXPECT_EQ(open(cso, FRAME_SIZE, frame_size), too_large) << "frames of " << frame_size;
		EXPECT_EQ(open(cso, INDEX_SHIFT, u8{26}), opened);
		for (const u8 index_shift : {27, 32, 64})
			EXPECT_EQ(open(cso, INDEX_SHIFT, index_shift), too_large) << "index shift " << static_cast<u32>(index_shift);

		// A long file has room for the index of a much larger image.
		constexpr u64 LARGEST = u64{1} << 35, LONG_FILE = 160 * 1024 * 1024;
		EXPECT_EQ(open(cso, TOTAL_BYTES, LARGEST, LONG_FILE), opened);
		EXPECT_EQ(open(cso, TOTAL_BYTES, LARGEST + 1, LONG_FILE), wrong_size);
		EXPECT_EQ(open(cso, TOTAL_BYTES, total_bytes | (LARGEST << 1), LONG_FILE), wrong_size);

		// A file that was cut off opens as long as its index is whole.
		std::vector<u8> cut(cso.begin(), cso.begin() + CSO_HEADER_SIZE + (IMAGE_SECTORS + 1) * sizeof(u32));
		EXPECT_EQ(open(cut, TOTAL_BYTES, total_bytes), opened);
		EXPECT_EQ(open(cut, TOTAL_BYTES, total_bytes + 1), wrong_size);
		cut.pop_back();
		EXPECT_EQ(open(cut, TOTAL_BYTES, total_bytes), wrong_size);
	}
}

TEST_F(CdvdLock, ACompressedImageWithUnusuallyLongFramesIsRead)
{
	std::vector<u8> image = MakeImage("SLUS_999.11", 0xb00000);
	AddNoise(image, 500);
	const u32 sectors = static_cast<u32>(image.size() / SECTOR);
	for (const Codec codec : {Codec::Stored, Codec::Deflate, Codec::LZ4})
	for (const u32 frame_size : {128u * 1024, 1024u * 1024, 64u * 1024 * 1024})
	for (const u8 index_shift : {0, 16})
	{
		SCOPED_TRACE(fmt::format("codec {}, frames of {}, index shift {}", static_cast<int>(codec), frame_size, index_shift));
		const std::string path = Path::Combine(m_games, (codec == Codec::LZ4) ? "Long frames.zso" : "Long frames.cso");
		const std::vector<u8> packed = MakeCso(image, {codec, frame_size, index_shift});
		ASSERT_TRUE(FileSystem::WriteBinaryFile(path.c_str(), packed.data(), packed.size()));

		InputIsoFile iso;
		Error error;
		ASSERT_TRUE(iso.Open(path, &error)) << error.GetDescription();
		ASSERT_EQ(iso.GetBlockCount(), sectors);
		for (const u32 lsn : {sectors - 1, CNF_LSN, sectors / 2})
		{
			u8 sector[CD_FRAMESIZE_RAW + 24];
			EXPECT_EQ(iso.ReadSync(sector, lsn), static_cast<int>(SECTOR)) << lsn;
			EXPECT_EQ(std::memcmp(sector + iso.GetBlockOffset(), &image[lsn * SECTOR], SECTOR), 0) << lsn;
		}
	}
}

TEST_F(CdvdLock, AnImageWhoseExecutableCannotBeReadIsListedWithoutACRC)
{
	const std::string damaged = Path::Combine(m_games, "Damaged.cso");
	const std::vector<u8> cso = MakeCsoWithABadSector(MakeImage("SLUS_999.04", 0x400000), ELF_LSN);
	ASSERT_TRUE(FileSystem::WriteBinaryFile(damaged.c_str(), cso.data(), cso.size()));

	GameList::Refresh(true);
	EXPECT_EQ(Listed(damaged).serial, "SLUS-99904");
	EXPECT_EQ(Listed(damaged).crc, 0u);
}

TEST_F(CdvdLock, TheImageVerifierNamesASectorThatCannotBeRead)
{
	const std::string damaged = Path::Combine(m_games, "Damaged.cso");
	const std::vector<u8> cso = MakeCsoWithABadSector(MakeImage("SLUS_999.04", 0x400000), 25);
	ASSERT_TRUE(FileSystem::WriteBinaryFile(damaged.c_str(), cso.data(), cso.size()));

	const Verified found = Verify(damaged);
	EXPECT_EQ(found.hash, "");
	EXPECT_EQ(found.errors, std::vector<std::string>{"Read error at LSN 25"});
}

// The last sector of a GZ is short when the file in it does not end on a whole one. That is not a failed read, and the
// missing part reads as zero, as it does after a conversion to CHD.
TEST_F(CdvdLock, AShortLastSectorEndsInZeros)
{
	std::vector<u8> image = MakeImage("SLUS_999.05", 0x500000);
	std::memset(&image[(IMAGE_SECTORS - 2) * SECTOR], 0x11, SECTOR);
	std::memset(&image[(IMAGE_SECTORS - 1) * SECTOR], 0x22, SECTOR);
	image.resize(image.size() - 1000);
	const std::string packed = Path::Combine(m_games, "Short.gz");
	WriteGzip(packed, image);
	image.resize(IMAGE_SECTORS * SECTOR);
	const std::string padded = Path::Combine(m_games, "Padded.iso");
	ASSERT_TRUE(FileSystem::WriteBinaryFile(padded.c_str(), image.data(), image.size()));

	GameList::Refresh(true);
	EXPECT_EQ(Listed(packed).serial, "SLUS-99905");
	EXPECT_NE(Listed(packed).crc, 0u);

	const Verified found = Verify(packed);
	EXPECT_EQ(found.sectors, IMAGE_SECTORS);
	EXPECT_EQ(found.hash, Verify(padded).hash);
	EXPECT_TRUE(found.errors.empty());

	ASSERT_TRUE(cdvdLock());
	CDVDsys_SetFile(CDVD_SourceType::Iso, packed);
	CDVDsys_ChangeSource(CDVD_SourceType::Iso);
	EXPECT_TRUE(DoCDVDopen(nullptr));
	for (const int mode : {CDVD_MODE_2048, CDVD_MODE_2328, CDVD_MODE_2340, CDVD_MODE_2352})
	{
		std::vector<u8> sector(2352);
		EXPECT_EQ(DoCDVDreadSector(sector.data(), IMAGE_SECTORS - 2, mode), 0) << "mode " << mode;
		EXPECT_EQ(DoCDVDreadSector(sector.data(), IMAGE_SECTORS - 1, mode), 0) << "mode " << mode;
		EXPECT_EQ(std::count(sector.begin(), sector.end(), 0x22), SECTOR - 1000) << "mode " << mode;
		EXPECT_EQ(std::count(sector.begin(), sector.end(), 0x11), 0) << "mode " << mode;
	}
	DoCDVDclose();
	cdvdUnlock();
}
