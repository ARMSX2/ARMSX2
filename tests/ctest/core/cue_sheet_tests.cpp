// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "CDVD/IsoFileFormats.h"
#include "VMManager.h"
#include "common/Error.h"
#include "common/FileSystem.h"

#include <gtest/gtest.h>

#include <cstring>
#include <filesystem>
#include <random>

namespace
{
	class CueSheet : public testing::Test
	{
	protected:
		std::filesystem::path dir;
		std::string cue;
		static constexpr const char* track = "  TRACK 01 MODE2/2352\r\n    INDEX 01 00:00:00\r\n";

		void SetUp() override
		{
			const auto path = std::filesystem::temp_directory_path() / ("cue-" + std::to_string(std::random_device{}()));
			ASSERT_TRUE(std::filesystem::create_directory(path));
			dir = path;
			cue = (dir / "Game.CUE").string();
		}

		void TearDown() override
		{
			if (!dir.empty())
				std::filesystem::remove_all(dir);
		}

		void Image(const char* name, u8 id, size_t size = 2352)
		{
			std::vector<u8> data(32 * size);
			data[0] = id;
			std::memcpy(&data[16 * size + (size == 2352 ? 25 : 1)], "CD001", 5);
			ASSERT_TRUE(FileSystem::WriteBinaryFile((dir / name).string().c_str(), data.data(), data.size()));
		}

		void CheckSector(std::string sheet, u8 id)
		{
			ASSERT_TRUE(FileSystem::WriteStringToFile(cue.c_str(), sheet + track));
			InputIsoFile iso;
			Error error;
			ASSERT_TRUE(iso.Open(cue, &error)) << error.GetDescription();
			EXPECT_EQ(iso.GetFilename(), cue);
			EXPECT_EQ(iso.GetBlockCount(), 32u);
			u8 data[CD_FRAMESIZE_RAW] = {};
			ASSERT_GT(iso.ReadSync(data, 0), 0);
			EXPECT_EQ(data[0], id);
		}
	};

	TEST_F(CueSheet, DiscPickerAndSibling)
	{
		EXPECT_TRUE(VMManager::IsDiscFileName(cue));
		EXPECT_TRUE(VMManager::IsLoadableFileName(cue));
		Image("Game.bin", 7);
		Image("Real Track.BIN", 9);
		CheckSector("\xef\xbb\xbfREM example\r\n file\t\"real track.bin\" binary\r\n", 9);
	}

	TEST_F(CueSheet, ExactSpellingWinsButFallbackMustBeUnique)
	{
		Image("Disc.bin", 1);
		if (std::filesystem::exists(dir / "disc.bin"))
			GTEST_SKIP() << "Case-insensitive filesystem";
		Image("DISC.bin", 2);
		CheckSector("FILE Disc.bin BINARY\n", 1);
		ASSERT_TRUE(FileSystem::WriteStringToFile(cue.c_str(), std::string("FILE disc.bin BINARY\n") + track));
		InputIsoFile iso;
		EXPECT_FALSE(iso.Open(cue, nullptr));
	}

	TEST_F(CueSheet, InvalidSheetClosesPreviousImage)
	{
		Image("Game.bin", 7);
		Image("Wrong.bin", 8, 2048);
		const std::string file = "FILE Game.bin BINARY\n";
		const std::string good = file + track;
		for (const std::string& sheet : std::vector<std::string>{
				 "FILE missing.bin BINARY\n" + std::string(track), "FILE Wrong.bin BINARY\n" + std::string(track),
				 "FILE ./Game.bin BINARY\n" + std::string(track), "FILE ..\\Game.bin BINARY\n" + std::string(track),
				 "FILE Game.bin WAVE\n" + std::string(track), file, good + good, good + "TRACK 02 AUDIO\n",
				 file + "TRACK 01 MODE2/2352\nINDEX 01 00:02:00\n", good + '\0' + good, good + std::string(65536, ' ')})
		{
			SCOPED_TRACE(sheet.substr(0, 100));
			ASSERT_TRUE(FileSystem::WriteStringToFile(cue.c_str(), sheet));
			InputIsoFile iso;
			ASSERT_TRUE(iso.Open((dir / "Game.bin").string(), nullptr));
			Error error;
			EXPECT_FALSE(iso.Open(cue, &error));
			EXPECT_FALSE(iso.IsOpened());
			EXPECT_FALSE(error.GetDescription().empty());
		}
	}

#ifndef _WIN32
	TEST_F(CueSheet, ExactNameNeedsNoDirectoryListing)
	{
		namespace fs = std::filesystem;
		Image("Game.bin", 9);
		ASSERT_TRUE(FileSystem::WriteStringToFile(cue.c_str(), std::string("FILE Game.bin BINARY\n") + track));
		fs::permissions(dir, fs::perms::owner_exec);
		std::error_code ec;
		fs::directory_iterator probe(dir, ec);
		InputIsoFile iso;
		const bool opened = iso.Open(cue, nullptr);
		fs::permissions(dir, fs::perms::owner_all);
		if (!ec)
			GTEST_SKIP() << "Process can list execute-only directories";
		EXPECT_TRUE(opened);
	}

	TEST_F(CueSheet, SymlinkCannotRedirectTrack)
	{
		Image("Other.bin", 9);
		std::filesystem::create_symlink("Other.bin", dir / "Game.bin");
		ASSERT_TRUE(FileSystem::WriteStringToFile(cue.c_str(), std::string("FILE Game.bin BINARY\n") + track));
		InputIsoFile iso;
		EXPECT_FALSE(iso.Open(cue, nullptr));
	}
#endif

	TEST_F(CueSheet, CookedData)
	{
		Image("Data.iso", 3, 2048);
		ASSERT_TRUE(FileSystem::WriteStringToFile(cue.c_str(), "FILE Data.iso BINARY\nTRACK 01 MODE1/2048\nINDEX 01 00:00:00\n"));
		InputIsoFile iso;
		ASSERT_TRUE(iso.Open(cue, nullptr));
		EXPECT_EQ(iso.GetBlockSize(), 2048u);
	}
} // namespace
