// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Frame generation from the player's Lossless.dll to the window, on the fake Vulkan driver. The DLL is one the test
// writes, with shaders that do nothing.

#include "FrameGenerationTest.h"

#include "dxbc_translate.h"

#include <array>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <map>
#include <thread>

namespace
{
	constexpr u32 kShaderCapability = 1;

	/// A SPIR-V module that declares these capabilities and has nothing else.
	std::vector<u32> Spirv(std::initializer_list<u32> capabilities)
	{
		std::vector<u32> words = {0x07230203, 0x00010300, 0, 1, 0};
		for (const u32 capability : capabilities)
			words.insert(words.end(), {(2u << 16) | 17u, capability});
		return words;
	}
} // namespace

bool armsx2::dxbc::translate_compute(const void*, std::size_t, std::vector<std::uint32_t>& out)
{
	out = Spirv({kShaderCapability});
	return true;
}

namespace
{
	using FakeVulkan::state;

	/// A DLL whose RCDATA resources are these.
	std::vector<u8> DllWith(const std::map<u32, std::vector<u8>>& resources)
	{
		constexpr u32 pe = 0x40, optional_header = pe + 24, optional_size = 240;
		constexpr u32 section = optional_header + optional_size, raw = 0x200, rva = 0x1000;
		std::vector<u8> out(raw);
		const auto put = [&out](size_t at, auto value) {
			if (out.size() < at + sizeof(value))
				out.resize(at + sizeof(value));
			std::memcpy(&out[at], &value, sizeof(value));
		};
		constexpr u32 subdirectory = 0x80000000;
		const auto directory = [&](u32 at, u32 entries) { put(raw + at + 14, static_cast<u16>(entries)); };
		const auto entry = [&](u32 at, u32 index, u32 id, u32 target) {
			put(raw + at + 16 + index * 8, id);
			put(raw + at + 20 + index * 8, target);
		};

		// The type, its names, and for each name a language and where its data is; then the data.
		const u32 count = static_cast<u32>(resources.size());
		constexpr u32 names = 24;
		const u32 languages = names + 16 + count * 8;
		constexpr u32 language_size = 24 + 16;
		u32 data = languages + count * language_size;
		directory(0, 1);
		entry(0, 0, 10, names | subdirectory);
		directory(names, count);
		u32 i = 0;
		for (const auto& [id, bytes] : resources)
		{
			const u32 language = languages + i * language_size;
			entry(names, i++, id, language | subdirectory);
			directory(language, 1);
			entry(language, 0, 0x409, language + 24);
			put(raw + language + 24, rva + data);
			put(raw + language + 28, static_cast<u32>(bytes.size()));
			out.resize(std::max<size_t>(out.size(), raw + data));
			out.insert(out.end(), bytes.begin(), bytes.end());
			data += static_cast<u32>(bytes.size());
		}

		put(0, static_cast<u16>(0x5A4D));
		put(0x3C, pe);
		put(pe, 0x00004550u);
		put(pe + 6, static_cast<u16>(1));
		put(pe + 20, static_cast<u16>(optional_size));
		put(optional_header, static_cast<u16>(0x020B));
		put(optional_header + 112 + 2 * 8, rva);
		put(section + 8, data);
		put(section + 12, rva);
		put(section + 16, data);
		put(section + 20, raw);
		return out;
	}

	/// The shaders of LSFG 3.1, from 255 on, and those of LSFG 4.
	std::vector<u32> Lsfg31Ids()
	{
		std::vector<u32> ids = {255, 256};
		for (u32 id = 280; id <= 302; id++)
			ids.push_back(id);
		return ids;
	}

	class VkFrameGenerationPasses : public VkFrameGeneration
	{
	protected:
		void SetUp() override
		{
			VkFrameGeneration::SetUp();
			m_cache = std::filesystem::path(::testing::TempDir()) / ("frame_generation_test." + std::to_string(getpid()));
			std::filesystem::create_directories(m_cache);
			EmuFolders::Cache = m_cache.string();
		}

		void TearDown() override
		{
			VkFrameGeneration::TearDown();
			GSConfig.LsfgModel = 0;
			EmuFolders::Cache = m_old_cache;
			std::filesystem::remove_all(m_cache);
		}

		/// Both models, as D3D11 shaders. That is what Lossless Scaling 3.3 and later ships.
		std::vector<u8> Dll() override
		{
			std::vector<u8> dxbc(64);
			std::memcpy(dxbc.data(), "DXBC", 4);
			std::map<u32, std::vector<u8>> resources;
			for (const u32 id : Lsfg31Ids())
				resources[id] = dxbc;
			for (u32 id = 401; id <= 432; id++)
				resources[id] = dxbc;
			return DllWith(resources);
		}

		/// As on Android, where a window's swap chain has three images or more.
		static FakeVulkan::Gpu Phone()
		{
			FakeVulkan::Gpu gpu = Plain();
			gpu.min_images = 3;
			return gpu;
		}

		/// Presents at a game's pace, which the pacer needs to see, until a present has this many pictures.
		void PresentUntil(size_t pictures)
		{
			for (int i = 0; i < 100; i++)
			{
				if (PacedPictures() == pictures)
					return;
			}
			FAIL() << "No present had " << pictures << " pictures.";
		}

		size_t PacedPictures()
		{
			std::this_thread::sleep_for(std::chrono::milliseconds(5));
			return Pictures();
		}

		std::filesystem::path m_cache;

	private:
		const std::string m_old_cache = EmuFolders::Cache;
	};

	/// Each multiplier with each model.
	class VkFrameGenerationModel : public VkFrameGenerationPasses, public ::testing::WithParamInterface<std::tuple<u32, u8>>
	{
	};
	INSTANTIATE_TEST_SUITE_P(, VkFrameGenerationModel, ::testing::Combine(::testing::Values(2u, 3u, 4u), ::testing::Values(0, 1)),
		[](const auto& info) {
			return "x" + std::to_string(std::get<0>(info.param)) + (std::get<1>(info.param) ? "Lsfg4" : "Lsfg31");
		});
} // namespace

TEST_P(VkFrameGenerationModel, MakesThePicturesItIsAskedFor)
{
	const auto [multiplier, model] = GetParam();
	GSConfig.LsfgModel = model;
	ASSERT_NO_FATAL_FAILURE(OpenOnWindow(true, multiplier, Phone()));
	ASSERT_NO_FATAL_FAILURE(PresentUntil(multiplier));
	for (int i = 0; i < 20; i++)
		EXPECT_EQ(PacedPictures(), multiplier);
	EXPECT_EQ(state.signalled_twice, 0u);
	EXPECT_EQ(state.timeouts, 0u);
	EXPECT_LE(state.held_images.size(), 1u);
}

// The GPU falls a few pictures behind while the window has room for all of the generated ones in one present and for fewer
// in the next. The descriptor sets of the pictures the GPU still has to make are left alone.
TEST_P(VkFrameGenerationModel, WritesNoDescriptorSetTheGpuStillUses)
{
	const auto [multiplier, model] = GetParam();
	GSConfig.LsfgModel = model;
	ASSERT_NO_FATAL_FAILURE(OpenOnWindow(true, multiplier, Phone()));
	ASSERT_NO_FATAL_FAILURE(PresentUntil(multiplier));
	state.gpu_finishes = false;
	for (int i = 0; i < 4; i++)
	{
		// After five presents the device itself would wait for the GPU.
		for (const auto& rooms : {std::array{3u, 3u, 1u, 3u, 2u}, {2u, 2u, 2u, 1u, 2u}, {3u, 1u, 3u, 3u, 1u}})
		{
			state.unfinished.clear();
			for (const u32 room : rooms)
			{
				state.free_images = std::min(multiplier - 1, room);
				EXPECT_EQ(PacedPictures(), std::min(multiplier - 1, room) + 1);
			}
		}
	}
	EXPECT_EQ(state.writes_in_use, 0u);
}

// A driver may give a window more images than frame generation has descriptor sets for.
TEST_P(VkFrameGenerationModel, RunsOnASwapChainWithManyImages)
{
	const auto [multiplier, model] = GetParam();
	GSConfig.LsfgModel = model;
	FakeVulkan::Gpu gpu = Phone();
	gpu.min_images = 12;
	ASSERT_NO_FATAL_FAILURE(OpenOnWindow(true, multiplier, gpu));
	ASSERT_NO_FATAL_FAILURE(PresentUntil(multiplier));
	state.gpu_finishes = false;
	for (int i = 0; i < 30; i++)
		EXPECT_EQ(PacedPictures(), multiplier);
	EXPECT_EQ(state.writes_in_use, 0u);
	EXPECT_EQ(state.signalled_twice, 0u);
}
