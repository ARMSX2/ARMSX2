// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// In a build that compiles the resources in (ARMSX2_EMBED_RESOURCES), the compiled-in copy is the one
// the core reads, whatever the resources folder holds. A copy on disk can be stale or empty. On
// Android, after an app update, some phones read the rewritten shader files back empty until a
// reboot, and every game then failed to create the GS device. patches.zip was never rewritten, so an
// updated app kept the patches of the version that was installed first.

#include <gtest/gtest.h>

#include "Config.h"
#include "EmbeddedResources.h"
#include "GS/Renderers/Common/GSDevice.h"
#include "Host.h"
#include "Patch.h"

#include "common/FileSystem.h"

#include <zip.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>

namespace
{
	namespace fs = std::filesystem;

	class EmbeddedResourcesTest : public ::testing::Test
	{
	protected:
		void SetUp() override
		{
			m_dir = fs::temp_directory_path() /
					("armsx2-embedded-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
			fs::create_directories(m_dir / "shaders" / "vulkan");
			fs::create_directories(m_dir / "patches");
			m_previous = EmuFolders::Resources;
			m_previous_patches = EmuFolders::Patches;
			EmuFolders::Resources = m_dir.string();
			EmuFolders::Patches = (m_dir / "patches").string();
		}

		void TearDown() override
		{
			EmuFolders::Resources = m_previous;
			EmuFolders::Patches = m_previous_patches;
			std::error_code ignored;
			fs::remove_all(m_dir, ignored);
		}

		void WriteResource(const char* name, const std::string& text)
		{
			std::ofstream(m_dir / name, std::ios::binary) << text;
		}

		// A patches.zip in the resources folder that holds one file.
		void WritePatchesZip(const char* name, const std::string& text)
		{
			zip_t* zip = zip_open((m_dir / "patches.zip").string().c_str(), ZIP_CREATE | ZIP_TRUNCATE, nullptr);
			ASSERT_NE(zip, nullptr);
			zip_source_t* source = zip_source_buffer(zip, text.data(), text.size(), 0);
			ASSERT_GE(zip_file_add(zip, name, source, 0), 0);
			ASSERT_EQ(zip_close(zip), 0);
		}

		fs::path m_dir;
		std::string m_previous;
		std::string m_previous_patches;
	};
} // namespace

TEST_F(EmbeddedResourcesTest, ShaderComesFromTheBinaryNotTheResourcesFolder)
{
#ifndef ARMSX2_EMBEDDED_RESOURCES
	GTEST_SKIP() << "this build reads shaders from the resources folder only";
#else
	const std::optional<std::string> shipped = FileSystem::ReadFileToString(ARMSX2_SOURCE_CONVERT_GLSL);
	ASSERT_TRUE(shipped.has_value());
	ASSERT_FALSE(shipped->empty());

	WriteResource("shaders/vulkan/convert.glsl", "");
	EXPECT_EQ(GSDevice::ReadShaderSource("shaders/vulkan/convert.glsl"), shipped);

	WriteResource("shaders/vulkan/convert.glsl", "// an older build's copy\n");
	EXPECT_EQ(GSDevice::ReadShaderSource("shaders/vulkan/convert.glsl"), shipped);
#endif
}

TEST_F(EmbeddedResourcesTest, PatchesComeFromTheBinaryNotTheResourcesFolder)
{
#ifndef ARMSX2_EMBEDDED_RESOURCES
	GTEST_SKIP() << "this build reads patches.zip from the resources folder only";
#else
	if (!::EmbeddedResources::Read("patches.zip").has_value())
		GTEST_SKIP() << "this build has no patches.zip compiled in";

	WritePatchesZip("SLUS-20312_BB3D833A.pnach", "[From an older build]\npatch=1,EE,00100000,word,00000000\n");

	const std::vector<Patch::PatchInfo> patches = Patch::GetPatchInfo("SLUS-20312", 0xBB3D833A, false, false, nullptr);
	const auto has = [&patches](const char* name) {
		return std::any_of(patches.begin(), patches.end(), [name](const Patch::PatchInfo& p) { return p.name == name; });
	};
	EXPECT_FALSE(has("From an older build"));
	EXPECT_TRUE(has("Widescreen 16:9"));
#endif
}

// What the Android app's patch screen lists: the same archive the core applies patches from.
TEST_F(EmbeddedResourcesTest, BundledPnachFilesAreFoundByTheStartOfTheirName)
{
	const std::string text = "gametitle=Test\n[A patch]\npatch=1,EE,00100000,word,00000000\n";
	std::string prefix = "TEST-00001_";
	std::string expected = "TEST-00001_12345678.pnach";
#ifdef ARMSX2_EMBEDDED_RESOURCES
	if (::EmbeddedResources::Read("patches.zip").has_value())
	{
		prefix = "slus-20312_";
		expected = "SLUS-20312_BB3D833A.pnach";
	}
#endif
	WritePatchesZip("TEST-00001_12345678.pnach", text);

	const std::vector<std::pair<std::string, std::string>> files = Patch::GetBundledPnachFiles(prefix);
	ASSERT_EQ(files.size(), 1u);
	EXPECT_EQ(files[0].first, expected);
	EXPECT_NE(files[0].second.find("\n["), std::string::npos);

	EXPECT_TRUE(Patch::GetBundledPnachFiles("TEST-00002_").empty());
	EXPECT_TRUE(Patch::GetBundledPnachFiles("").empty());
}

// The settings pages list a game's patches on their own threads, Big Picture with the settings lock held, while the CPU
// thread reloads the running game's. The archive is one open file, and it can be read by one thread at a time.
TEST_F(EmbeddedResourcesTest, TwoThreadsReadTheBundledPatchesAtOnce)
{
	const char* serial = "TEST-00003";
	u32 crc = 0x12345678;
#ifdef ARMSX2_EMBEDDED_RESOURCES
	if (::EmbeddedResources::Read("patches.zip").has_value())
	{
		serial = "SLUS-20312";
		crc = 0xBB3D833A;
	}
#endif
	// Big enough that unpacking it takes longer than listing it, and does not pack down to nothing.
	std::string text = "gametitle=Test\n// ";
	for (u32 i = 0; i < 40000; i++)
		text += std::to_string(i * 2654435761u);
	text += "\n[A patch]\npatch=1,EE,00100000,word,00000000\n[Another]\npatch=1,EE,00100004,word,00000000\n";
	WritePatchesZip("TEST-00003_12345678.pnach", text);

	const size_t patches = Patch::GetPatchInfo(serial, crc, false, false, nullptr).size();
	ASSERT_GE(patches, 1u);

	constexpr int ROUNDS = 100;
	std::atomic<int> ready{0};
	std::atomic<int> wrong{0};
	const auto read = [&](bool holds_settings_lock) {
		ready.fetch_add(1);
		while (ready.load() != 2)
			std::this_thread::yield();
		for (int i = 0; i < ROUNDS; i++)
		{
			std::unique_lock<std::mutex> lock;
			if (holds_settings_lock)
				lock = Host::GetSettingsLock();
			wrong.fetch_add(Patch::GetPatchInfo(serial, crc, false, false, nullptr).size() != patches);
		}
	};
	std::thread page(read, true);
	read(false);
	page.join();
	EXPECT_EQ(wrong.load(), 0) << "of " << 2 * ROUNDS << " reads";
}
