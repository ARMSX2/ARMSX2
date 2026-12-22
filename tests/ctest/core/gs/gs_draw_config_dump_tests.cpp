// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The text file a draw's backend configuration is dumped to (GSHWDrawConfig::DumpConfig): two draws
// whose selectors differ must not read the same.

#include "GS/Renderers/Common/GSDevice.h"

#include "common/FileSystem.h"
#include "common/Path.h"

#include <gtest/gtest.h>

#include <bit>
#include <cstring>
#include <memory>
#include <string>

namespace
{
	std::unique_ptr<GSHWDrawConfig> BlankConfig()
	{
		// The renderer clears the block the same way before a draw fills it in.
		auto conf = std::make_unique<GSHWDrawConfig>();
		std::memset(static_cast<void*>(conf.get()), 0, sizeof(GSHWDrawConfig));
		return conf;
	}

	std::string Dump(const GSHWDrawConfig& conf)
	{
		const std::string path = Path::Combine(::testing::TempDir(), "gs_draw_config_dump.txt");
		GSHWDrawConfig::DumpConfig(path, conf);
		std::string text = FileSystem::ReadFileToString(path.c_str()).value_or("");
		FileSystem::DeleteFilePath(path.c_str());
		return text;
	}
} // namespace

TEST(GSDrawConfigDump, TheColourFormatIsPrintedWithItsOwnNumber)
{
	auto conf = BlankConfig();
	conf->ps.dst_fmt = 1;
	conf->ps.depth_fmt = 3;
	const std::string text = Dump(*conf);
	EXPECT_NE(text.find("dst_fmt: 24bit (1)"), std::string::npos) << text;
	EXPECT_NE(text.find("depth_fmt: RGBA (3)"), std::string::npos) << text;
}

TEST(GSDrawConfigDump, EveryPixelShaderSelectorBitShows)
{
	const std::string blank = Dump(*BlankConfig());

	// The fields are packed without gaps, so every bit up to the last field's is in use.
	GSHWDrawConfig::PSSelector last;
	last.depth_at_pixel = 1;
	ASSERT_NE(last.key_hi, 0u);
	const int bits = 64 + std::countr_zero(last.key_hi) + 1;
	for (int bit = 0; bit < bits; bit++)
	{
		auto conf = BlankConfig();
		(bit < 64 ? conf->ps.key_lo : conf->ps.key_hi) = 1ull << (bit & 63);
		EXPECT_TRUE(Dump(*conf) != blank) << "bit " << bit;
	}
}

TEST(GSDrawConfigDump, EveryOtherSelectorBitShows)
{
	const std::string blank = Dump(*BlankConfig());

	GSHWDrawConfig::VSSelector last;
	last.sprite_ramp = 1;
	for (int bit = 0; (1u << bit) <= last.key; bit++)
	{
		auto conf = BlankConfig();
		conf->vs.key = static_cast<u16>(1u << bit);
		EXPECT_TRUE(Dump(*conf) != blank) << "vertex shader bit " << bit;
	}
	// The top bit of the depth selector and the top two of the colour mask are unused.
	for (int bit = 0; bit < 7; bit++)
	{
		auto conf = BlankConfig();
		conf->depth.key = static_cast<u8>(1u << bit);
		EXPECT_TRUE(Dump(*conf) != blank) << "depth bit " << bit;
	}
	for (int bit = 0; bit < 6; bit++)
	{
		auto conf = BlankConfig();
		conf->colormask.key = static_cast<u8>(1u << bit);
		EXPECT_TRUE(Dump(*conf) != blank) << "colour mask bit " << bit;
	}
	for (int bit = 0; bit < 7; bit++)
	{
		auto conf = BlankConfig();
		conf->sampler.key = static_cast<u8>(1u << bit);
		EXPECT_TRUE(Dump(*conf) != blank) << "sampler bit " << bit;
	}
}
