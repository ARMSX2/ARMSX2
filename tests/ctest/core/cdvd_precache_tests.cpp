// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Disc precaching's read (CDVDPrecache in pcsx2/CDVD/ThreadedFileReader.h): it reads the whole file in chunks,
// reports progress, stops when cancelled, and refuses up front only an image that cannot fit at all. And one disc
// reader that uses it, the ISO one, end to end.

#include "pcsx2/CDVD/FlatFileReader.h"
#include "pcsx2/CDVD/ThreadedFileReader.h"

#include "common/Error.h"
#include "common/HostSys.h"
#include "common/ProgressCallback.h"

#include <gtest/gtest.h>

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <vector>

namespace
{
	// Records the last progress value; cancels once the value reaches `cancel_at`.
	class RecordingProgress final : public BaseProgressCallback
	{
	public:
		explicit RecordingProgress(u32 cancel_at = 1000)
			: m_cancel_at(cancel_at)
		{
		}

		void SetProgressValue(u32 value) override
		{
			BaseProgressCallback::SetProgressValue(value);
			last_value = value;
			if (value >= m_cancel_at)
				m_cancelled = true;
		}

		void SetTitle(const char*) override {}
		void DisplayError(const char*) override {}
		void DisplayWarning(const char*) override {}
		void DisplayInformation(const char*) override {}
		void DisplayDebugMessage(const char*) override {}
		void ModalError(const char*) override {}
		bool ModalConfirmation(const char*) override { return false; }
		void ModalInformation(const char*) override {}

		u32 last_value = 0;

	private:
		u32 m_cancel_at;
	};

	// A file two and a half 32 MB chunks long, so the read takes a partial last chunk.
	class CdvdPrecacheTest : public ::testing::Test
	{
	protected:
		static constexpr size_t FILE_SIZE = 80 * 1024 * 1024 + 12345;

		void SetUp() override
		{
			m_path = std::filesystem::temp_directory_path() /
					 ("cdvd_precache_test_" + std::to_string(reinterpret_cast<uintptr_t>(this)) + ".bin");
			m_data.resize(FILE_SIZE);
			for (size_t i = 0; i < FILE_SIZE; i++)
				m_data[i] = static_cast<u8>((i * 2654435761u) >> 13);
			std::FILE* fp = std::fopen(m_path.string().c_str(), "wb");
			ASSERT_NE(fp, nullptr);
			ASSERT_EQ(std::fwrite(m_data.data(), 1, m_data.size(), fp), m_data.size());
			std::fclose(fp);
			m_fp = std::fopen(m_path.string().c_str(), "rb");
			ASSERT_NE(m_fp, nullptr);
			// Leave the position away from the start: the read must seek back itself.
			std::fseek(m_fp, 4096, SEEK_SET);
		}

		void TearDown() override
		{
			if (m_fp)
				std::fclose(m_fp);
			std::filesystem::remove(m_path);
		}

		std::filesystem::path m_path;
		std::vector<u8> m_data;
		std::FILE* m_fp = nullptr;
	};
} // namespace

TEST_F(CdvdPrecacheTest, ReadsTheWholeFileAndReachesFullProgress)
{
	RecordingProgress progress;
	Error error;
	const std::unique_ptr<u8[]> buffer = CDVDPrecache::ReadFile(m_fp, FILE_SIZE, &progress, 0, FILE_SIZE, &error);
	ASSERT_NE(buffer, nullptr) << error.GetDescription();
	EXPECT_EQ(std::memcmp(buffer.get(), m_data.data(), FILE_SIZE), 0);
	EXPECT_EQ(progress.last_value, 100u);
}

TEST_F(CdvdPrecacheTest, ProgressCountsFromTheBaseWhenThisFileIsPartOfALargerSet)
{
	// A CHD and its parent: this file is the second half of the bytes being precached.
	RecordingProgress progress;
	const std::unique_ptr<u8[]> buffer = CDVDPrecache::ReadFile(m_fp, FILE_SIZE, &progress, FILE_SIZE, FILE_SIZE * 2, nullptr);
	ASSERT_NE(buffer, nullptr);
	EXPECT_EQ(progress.last_value, 100u);
}

TEST_F(CdvdPrecacheTest, ACancelledReadReturnsNothing)
{
	RecordingProgress progress(/*cancel_at=*/30);
	EXPECT_EQ(CDVDPrecache::ReadFile(m_fp, FILE_SIZE, &progress, 0, FILE_SIZE, nullptr), nullptr);
	EXPECT_LT(progress.last_value, 100u);
}

TEST_F(CdvdPrecacheTest, AReadPastTheEndOfTheFileFails)
{
	RecordingProgress progress;
	Error error;
	EXPECT_EQ(CDVDPrecache::ReadFile(m_fp, FILE_SIZE + 1, &progress, 0, FILE_SIZE + 1, &error), nullptr);
	EXPECT_TRUE(error.IsValid());
}

TEST_F(CdvdPrecacheTest, AnIsoReadsTheSameSectorsAfterItIsPrecached)
{
	FlatFileReader reader;
	ASSERT_TRUE(reader.Open(m_path.string(), nullptr));
	RecordingProgress progress;
	Error error;
	ASSERT_TRUE(reader.Precache(&progress, &error)) << error.GetDescription();
	EXPECT_EQ(progress.last_value, 100u);

	// Sectors at the start, across a chunk boundary of the precache read, and at the end of the image.
	const u32 sectors = static_cast<u32>(FILE_SIZE / 2048);
	for (const u32 sector : {0u, (32u * 1024 * 1024) / 2048 - 1, sectors - 2})
	{
		std::vector<u8> got(2 * 2048);
		ASSERT_EQ(reader.ReadSync(got.data(), sector, 2), 2 * 2048) << "sector " << sector;
		EXPECT_EQ(std::memcmp(got.data(), m_data.data() + static_cast<size_t>(sector) * 2048, got.size()), 0)
			<< "sector " << sector;
	}
	reader.Close();
}

TEST(CdvdPrecacheSize, AnImageUpToHalfOfPhysicalMemoryIsAllowed)
{
	const u64 physical = GetPhysicalMemory();
	ASSERT_GT(physical, 0u);
	EXPECT_TRUE(CDVDPrecache::CheckSize(physical / 2, nullptr));
	EXPECT_TRUE(CDVDPrecache::CheckSize(64 * 1024 * 1024, nullptr));
}

TEST(CdvdPrecacheSize, AnImageOverHalfOfPhysicalMemoryIsRefused)
{
	const u64 physical = GetPhysicalMemory();
	ASSERT_GT(physical, 0u);
	Error error;
	EXPECT_FALSE(CDVDPrecache::CheckSize(physical / 2 + 1, &error));
	EXPECT_TRUE(error.IsValid());
}
