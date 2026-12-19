// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GS/Renderers/HW/GSTextureReplacements.h"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace
{
	class GSTextureReplacementLoader : public ::testing::Test
	{
	protected:
		const std::filesystem::path path = std::filesystem::temp_directory_path() /
			("armsx2-loader-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
		GSTextureReplacements::ReplacementTexture texture{};

		void TearDown() override { std::filesystem::remove(path); }

		bool Load(const char* name, const std::vector<u8>& data)
		{
			std::ofstream file(path, std::ios::binary);
			file.write(reinterpret_cast<const char*>(data.data()), data.size());
			file.close();
			EXPECT_TRUE(file.good());
			return GSTextureReplacements::GetLoader(name)(path.string(), &texture, true);
		}
	};

	// Two rows of two RGBA pixels, with an explicit byte pitch.
	std::vector<u8> DDS(u32 pitch)
	{
		const u32 header[32] = {
			0x20534444, 124, 0x8100f, 2, 2, pitch, 0, 0,
			0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
			32, 0x41, 0, 32, 0xff, 0xff00, 0xff0000, 0xff000000, 0x1000};
		const auto* bytes = reinterpret_cast<const u8*>(header);
		std::vector<u8> data(bytes, bytes + sizeof(header));
		data.resize(sizeof(header) + 24, 42);
		return data;
	}

	TEST_F(GSTextureReplacementLoader, ChecksDDSRowSizeAndTotalBeforeReading)
	{
		EXPECT_FALSE(Load("x.dds", DDS(4)));
		EXPECT_FALSE(Load("x.dds", DDS(0x80000008)));
		EXPECT_FALSE(Load("x.dds", DDS(16))); // truncated
		ASSERT_TRUE(Load("x.dds", DDS(12)));
		EXPECT_EQ(texture.pitch, 12u);
		EXPECT_EQ(texture.data.size(), 24u);
	}

	TEST_F(GSTextureReplacementLoader, RejectsOversizedPNGBeforeChangingTexture)
	{
		// Header of a 32768-square RGBA image, ending before the first row.
		EXPECT_FALSE(Load("x.png", {
			137, 80, 78, 71, 13, 10, 26, 10, 0, 0, 0, 13, 73, 72, 68, 82,
			0, 0, 128, 0, 0, 0, 128, 0, 8, 6, 0, 0, 0, 196, 124, 163,
			127, 0, 0, 0, 9, 73, 68, 65, 84}));
		EXPECT_EQ(texture.width, 0u);
	}

	TEST_F(GSTextureReplacementLoader, PNGColorAndReadFailures)
	{
		// Single-pixel grayscale and RGB images.
		EXPECT_FALSE(Load("x.png", {
			137, 80, 78, 71, 13, 10, 26, 10, 0, 0, 0, 13, 73, 72, 68, 82,
			0, 0, 0, 1, 0, 0, 0, 1, 8, 0, 0, 0, 0, 58, 126, 155,
			85, 0, 0, 0, 10, 73, 68, 65, 84, 120, 156, 99, 168, 6, 0, 0,
			125, 0, 124, 16, 29, 180, 108, 0, 0, 0, 0, 73, 69, 78, 68, 174,
			66, 96, 130}));
		std::vector<u8> rgb = {
			137, 80, 78, 71, 13, 10, 26, 10, 0, 0, 0, 13, 73, 72, 68, 82,
			0, 0, 0, 1, 0, 0, 0, 1, 8, 2, 0, 0, 0, 144, 119, 83,
			222, 0, 0, 0, 12, 73, 68, 65, 84, 120, 156, 99, 224, 18, 145, 3,
			0, 0, 104, 0, 61, 84, 8, 163, 247, 0, 0, 0, 0, 73, 69, 78,
			68, 174, 66, 96, 130};
		ASSERT_TRUE(Load("x.png", rgb));
		EXPECT_EQ(texture.data, (std::vector<u8>{10, 20, 30, 0x80}));
		rgb.resize(43);
		EXPECT_FALSE(Load("x.png", rgb));
	}

	TEST_F(GSTextureReplacementLoader, PNGPreservesAlpha)
	{
		const std::vector<u8> pixel{1, 2, 3, 44};
		ASSERT_TRUE(GSTextureReplacements::SavePNGImage(path.string(), 1, 1, pixel.data(), 4));
		ASSERT_TRUE(GSTextureReplacements::GetLoader("x.png")(path.string(), &texture, true));
		EXPECT_EQ(texture.data, pixel);
	}

#ifdef __linux__
	TEST_F(GSTextureReplacementLoader, InvalidPNGDimensionsCloseTheFile)
	{
		const u8 pixel[4] = {};
		for (int i = 0; i < 2; ++i)
			EXPECT_FALSE(GSTextureReplacements::SavePNGImage(path.string(), 0, 1, pixel, 4));
		for (const auto& entry : std::filesystem::directory_iterator("/proc/self/fd"))
		{
			std::error_code error;
			EXPECT_NE(std::filesystem::read_symlink(entry, error), path);
		}
	}
#endif
} // namespace
