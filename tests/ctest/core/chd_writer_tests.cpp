// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "pcsx2/CDVD/ChdWriter.h"

#include "libchdr/chd.h"

#include <gtest/gtest.h>

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <random>
#include <vector>

namespace
{
	// 3 MB of sectors: random data, zero padding and a repeated block, ending in a partial hunk.
	std::vector<u8> MakeImage()
	{
		std::vector<u8> image(1536 * 2048 + 3 * 2048);
		std::mt19937 rng(1234);
		for (size_t i = 0; i < image.size() / 3; i++)
			image[i] = static_cast<u8>(rng());
		for (size_t i = image.size() / 3; i < image.size() / 2; i++)
			image[i] = static_cast<u8>(i / 512);
		std::memcpy(&image[image.size() - 65536], &image[0], 65536);
		return image;
	}

	ChdWriter::ReadFn Reader(const std::vector<u8>& image)
	{
		return [&image](u64 offset, void* dst, u32 len) {
			if (offset + len > image.size())
				return false;
			std::memcpy(dst, &image[offset], len);
			return true;
		};
	}

	std::string TempPath(const char* name)
	{
		return (std::filesystem::temp_directory_path() / name).string();
	}

	std::vector<u8> ReadBack(const std::string& path, u64 bytes)
	{
		chd_file* chd = nullptr;
		EXPECT_EQ(chd_open(path.c_str(), CHD_OPEN_READ, nullptr, &chd), CHDERR_NONE);
		if (!chd)
			return {};
		const chd_header* header = chd_get_header(chd);
		std::vector<u8> data(static_cast<size_t>(header->hunkcount) * header->hunkbytes);
		for (u32 i = 0; i < header->hunkcount; i++)
			EXPECT_EQ(chd_read(chd, i, &data[static_cast<size_t>(i) * header->hunkbytes]), CHDERR_NONE);
		chd_close(chd);
		data.resize(bytes);
		return data;
	}

	void RoundTrip(ChdWriter::Compression compression, u32 hunk_bytes)
	{
		const std::vector<u8> image = MakeImage();
		const std::string path = TempPath("chd_writer_test.chd");
		std::remove(path.c_str());
		ChdWriter::Options options;
		options.compression = compression;
		options.hunk_bytes = hunk_bytes;
		options.threads = 3;
		const ChdWriter::Result result = ChdWriter::Convert(path, image.size(), Reader(image), options, nullptr);
		ASSERT_TRUE(result.ok) << result.error;
		EXPECT_LT(result.output_bytes, image.size());
		EXPECT_EQ(result.raw_sha1, ChdWriter::ComputeSha1(image.data(), image.size()));
		EXPECT_EQ(ReadBack(path, image.size()), image);
		EXPECT_FALSE(std::filesystem::exists(path + ".part"));
		std::remove(path.c_str());
	}
} // namespace

TEST(ChdWriter, Sha1KnownAnswer)
{
	const ChdWriter::Sha1 abc = ChdWriter::ComputeSha1("abc", 3);
	const u8 expected[20] = {0xa9, 0x99, 0x3e, 0x36, 0x47, 0x06, 0x81, 0x6a, 0xba, 0x3e, 0x25, 0x71, 0x78, 0x50, 0xc2,
		0x6c, 0x9c, 0xd0, 0xd8, 0x9d};
	EXPECT_EQ(std::memcmp(abc.data(), expected, 20), 0);
}

TEST(ChdWriter, FastLoadingRoundTrip)
{
	RoundTrip(ChdWriter::Compression::FastLoading, 0);
}

TEST(ChdWriter, SmallestRoundTrip)
{
	RoundTrip(ChdWriter::Compression::Smallest, 0);
}

TEST(ChdWriter, SectorSizedHunksRoundTrip)
{
	RoundTrip(ChdWriter::Compression::FastLoading, 2048);
}

TEST(ChdWriter, CancelLeavesNothing)
{
	const std::vector<u8> image = MakeImage();
	const std::string path = TempPath("chd_writer_cancel.chd");
	std::remove(path.c_str());
	const ChdWriter::Result result = ChdWriter::Convert(path, image.size(), Reader(image), {},
		[](ChdWriter::Phase, u64, u64) { return false; });
	EXPECT_FALSE(result.ok);
	EXPECT_TRUE(result.cancelled);
	EXPECT_FALSE(std::filesystem::exists(path));
	EXPECT_FALSE(std::filesystem::exists(path + ".part"));
}

TEST(ChdWriter, ReadErrorLeavesNothing)
{
	const std::string path = TempPath("chd_writer_readerror.chd");
	std::remove(path.c_str());
	const ChdWriter::Result result = ChdWriter::Convert(path, 4 * 1024 * 1024,
		[](u64, void*, u32) { return false; }, {}, nullptr);
	EXPECT_FALSE(result.ok);
	EXPECT_FALSE(std::filesystem::exists(path));
	EXPECT_FALSE(std::filesystem::exists(path + ".part"));
}

TEST(ChdWriter, VerifyRejectsAChangedFile)
{
	const std::vector<u8> image = MakeImage();
	const std::string path = TempPath("chd_writer_corrupt.chd");
	std::remove(path.c_str());
	ChdWriter::Result result = ChdWriter::Convert(path, image.size(), Reader(image), {}, nullptr);
	ASSERT_TRUE(result.ok) << result.error;

	// Flip one byte inside the hunk data, past the 141-byte header and metadata.
	std::FILE* fp = std::fopen(path.c_str(), "r+b");
	ASSERT_NE(fp, nullptr);
	std::fseek(fp, 4096, SEEK_SET);
	const int byte = std::fgetc(fp);
	std::fseek(fp, 4096, SEEK_SET);
	std::fputc(byte ^ 0xFF, fp);
	std::fclose(fp);

	std::string error;
	EXPECT_FALSE(ChdWriter::Verify(path, result.raw_sha1, nullptr, &error));
	EXPECT_FALSE(error.empty());
	std::remove(path.c_str());
}

TEST(ChdWriter, EstimateIsNearTheResult)
{
	const std::vector<u8> image = MakeImage();
	const std::string path = TempPath("chd_writer_estimate.chd");
	std::remove(path.c_str());
	const u64 estimate = ChdWriter::EstimateSize(image.size(), Reader(image), {});
	const ChdWriter::Result result = ChdWriter::Convert(path, image.size(), Reader(image), {}, nullptr);
	ASSERT_TRUE(result.ok) << result.error;
	EXPECT_GT(estimate, result.output_bytes / 2);
	EXPECT_LT(estimate, result.output_bytes * 2);
	std::remove(path.c_str());
}
