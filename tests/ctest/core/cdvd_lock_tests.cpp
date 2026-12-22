// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The core has one disc reader. A running game holds the CDVD lock and reads its disc through it, and everything
// that identifies another image (the game list, the achievement hash, the image verifier) uses the same reader. They
// have to agree on what an image holds, whatever form it is kept in, and may not take a sector that could not be read
// for a good one.

#include "Achievements.h"
#include "CDVD/CDVDcommon.h"
#include "CDVD/ChdWriter.h"
#include "CDVD/IsoHasher.h"
#include "CDVD/IsoReader.h"
#include "Config.h"
#include "Elfheader.h"
#include "GameList.h"
#include "Host.h"
#include "VMManager.h"

#include "common/Error.h"
#include "common/FileSystem.h"
#include "common/MemorySettingsInterface.h"
#include "common/Path.h"
#include "common/ProgressCallback.h"

#include <gtest/gtest.h>
#include <zlib.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <future>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace std::chrono_literals;

namespace
{
	constexpr u32 SECTOR = IsoReader::SECTOR_SIZE;
	constexpr u32 ROOT_LSN = 18;
	constexpr u32 CNF_LSN = 19;
	constexpr u32 ELF_LSN = 20;
	constexpr u32 IMAGE_SECTORS = 32;

	std::vector<u8> MakeElf(u32 entry_point)
	{
		std::vector<u8> elf(256);
		ELF_HEADER header = {};
		std::memcpy(header.e_ident, "\177ELF", 4);
		header.e_type = 2;
		header.e_machine = 8;
		header.e_entry = entry_point;
		std::memcpy(elf.data(), &header, sizeof(header));
		return elf;
	}

	void AddDirectoryEntry(u8* directory, size_t* pos, const std::string& name, u32 lsn, u32 length, u8 flags)
	{
		IsoReader::ISODirectoryEntry entry = {};
		entry.entry_length = static_cast<u8>((sizeof(entry) + name.size() + 1) & ~size_t{1});
		entry.location_le = lsn;
		entry.length_le = length;
		entry.flags = static_cast<IsoReader::ISODirectoryEntryFlags>(flags);
		entry.filename_length = static_cast<u8>(name.size());
		std::memcpy(directory + *pos, &entry, sizeof(entry));
		std::memcpy(directory + *pos + sizeof(entry), name.data(), name.size());
		*pos += entry.entry_length;
	}

	// The smallest disc image the core identifies: SYSTEM.CNF and the ELF it names.
	std::vector<u8> MakeImage(const std::string& elf_name, u32 entry_point)
	{
		std::vector<u8> image(IMAGE_SECTORS * SECTOR);
		const std::string cnf = "BOOT2 = cdrom0:\\" + elf_name + ";1\r\nVER = 1.00\r\nVMODE = NTSC\r\n";
		const std::vector<u8> elf = MakeElf(entry_point);

		IsoReader::ISOPrimaryVolumeDescriptor pvd = {};
		pvd.header.type_code = 1;
		std::memcpy(pvd.header.standard_identifier, "CD001", 5);
		pvd.header.version = 1;
		pvd.total_sectors_le = IMAGE_SECTORS;
		pvd.block_size_le = SECTOR;
		size_t pos = 0;
		AddDirectoryEntry(pvd.root_directory_entry, &pos, std::string(1, '\0'), ROOT_LSN, SECTOR,
			IsoReader::ISODirectoryEntryFlag_Directory);
		std::memcpy(&image[16 * SECTOR], &pvd, sizeof(pvd));

		u8* root = &image[ROOT_LSN * SECTOR];
		pos = 0;
		AddDirectoryEntry(root, &pos, std::string(1, '\0'), ROOT_LSN, SECTOR, IsoReader::ISODirectoryEntryFlag_Directory);
		AddDirectoryEntry(root, &pos, std::string(1, '\1'), ROOT_LSN, SECTOR, IsoReader::ISODirectoryEntryFlag_Directory);
		AddDirectoryEntry(root, &pos, "SYSTEM.CNF;1", CNF_LSN, static_cast<u32>(cnf.size()), 0);
		AddDirectoryEntry(root, &pos, elf_name + ";1", ELF_LSN, static_cast<u32>(elf.size()), 0);

		std::memcpy(&image[CNF_LSN * SECTOR], cnf.data(), cnf.size());
		std::memcpy(&image[ELF_LSN * SECTOR], elf.data(), elf.size());
		return image;
	}

	// The image as a CSO in which one sector cannot be read: its data claims to be compressed and is not.
	std::vector<u8> MakeCsoWithABadSector(std::vector<u8> image, u32 bad_sector)
	{
		std::memset(&image[bad_sector * SECTOR], 0xff, SECTOR);
		const u32 sectors = static_cast<u32>(image.size() / SECTOR);
		const u32 data_start = 24 + (sectors + 1) * sizeof(u32);
		std::vector<u8> cso(data_start);
		const u32 header_size = 24;
		const u64 total_bytes = image.size();
		const u32 frame_size = SECTOR;
		std::memcpy(&cso[0], "CISO", 4);
		std::memcpy(&cso[4], &header_size, sizeof(header_size));
		std::memcpy(&cso[8], &total_bytes, sizeof(total_bytes));
		std::memcpy(&cso[16], &frame_size, sizeof(frame_size));
		cso[20] = 1; // version
		for (u32 i = 0; i <= sectors; i++)
		{
			const u32 entry = (data_start + i * SECTOR) | (i == bad_sector ? 0u : 0x80000000u); // the top bit: not compressed
			std::memcpy(&cso[24 + i * sizeof(entry)], &entry, sizeof(entry));
		}
		cso.insert(cso.end(), image.begin(), image.end());
		return cso;
	}

	void WriteGzip(const std::string& path, const std::vector<u8>& data)
	{
		const gzFile gz = gzopen(path.c_str(), "wb");
		ASSERT_NE(gz, nullptr);
		EXPECT_EQ(gzwrite(gz, data.data(), static_cast<unsigned>(data.size())), static_cast<int>(data.size()));
		ASSERT_EQ(gzclose(gz), Z_OK);
	}

	MemorySettingsInterface& BaseSettings()
	{
		// The process keeps one base layer, and it can be set only once.
		static MemorySettingsInterface s_base;
		if (!Host::Internal::GetBaseSettingsLayer())
			Host::Internal::SetBaseSettingsLayer(&s_base);
		return s_base;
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
			for (const std::string& dir : {m_games, EmuFolders::Cache, EmuFolders::Settings})
				ASSERT_TRUE(FileSystem::CreateDirectoryPath(dir.c_str(), true));

			MemorySettingsInterface& base = BaseSettings();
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
			BaseSettings().SetStringList("GameList", "Paths", {});
			GameList::Refresh(true);
			EmuFolders::Cache = m_old_cache;
			EmuFolders::Settings = m_old_settings;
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

		std::string m_root, m_games, m_played, m_other;

	private:
		std::string m_old_cache, m_old_settings;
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

	// Edits a game as soon as a scan has something to say, which is before it has looked at any file.
	class EditDuringScan final : public QuietProgress
	{
	public:
		explicit EditDuringScan(std::string path)
			: m_path(std::move(path))
		{
		}

		void SetStatusText(const char* text) override
		{
			if (!std::exchange(m_edited, true))
				GameList::SaveCustomTitleForPath(m_path, "My Title");
		}

	private:
		std::string m_path;
		bool m_edited = false;
	};
} // namespace

TEST_F(CdvdLock, ATitleEditDuringAScanIsKeptAndLosesNoGameFromTheCache)
{
	GameList::Refresh(true);
	const std::vector<u8> image = MakeImage("SLUS_999.03", 0x300000);
	const std::string added = Path::Combine(m_games, "Added.iso");
	ASSERT_TRUE(FileSystem::WriteBinaryFile(added.c_str(), image.data(), image.size()));

	EditDuringScan progress(m_played);
	GameList::Refresh(false, false, &progress);
	EXPECT_EQ(Listed(m_played).title, "My Title");

	// From the cache alone.
	GameList::Refresh(false, true);
	EXPECT_EQ(Listed(m_played).title, "My Title");
	EXPECT_EQ(Listed(m_other).serial, "SLUS-99902");
	EXPECT_EQ(Listed(added).serial, "SLUS-99903");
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
