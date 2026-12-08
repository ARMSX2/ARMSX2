// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// A GPU lost while frame generation ran keeps frame generation off on that GPU and driver build,
// through the device reopen that follows and after the app restarts. Without the verdict the
// reopened device runs it again, loses the GPU again within seconds and the app aborts, and every
// later game start does the same until the user finds the setting.

#include "GS/Renderers/Vulkan/GSLsfg.h"

#include "Config.h"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <string>

namespace
{
	// Points the cache folder, where the verdict is kept, at a scratch directory for one test.
	class LsfgDeviceLost : public ::testing::Test
	{
	protected:
		void SetUp() override
		{
			m_saved = EmuFolders::Cache;
			m_dir = std::filesystem::temp_directory_path() /
					("lsfg_device_lost_test_" +
						std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
			std::filesystem::create_directories(m_dir);
			EmuFolders::Cache = m_dir.string();
		}

		void TearDown() override
		{
			GSLsfg::NoteRendererCapability(false, false, std::string());
			EmuFolders::Cache = m_saved;
			std::filesystem::remove_all(m_dir);
		}

	private:
		std::string m_saved;
		std::filesystem::path m_dir;
	};

	constexpr const char* kGpu = "Mali-G57 v1.r44p1-malisx2.0.6.2";
} // namespace

TEST_F(LsfgDeviceLost, NothingRecordedOnAFreshDevice)
{
	GSLsfg::NoteRendererCapability(true, true, kGpu);
	EXPECT_FALSE(GSLsfg::LostDeviceOnThisGpu());
}

TEST_F(LsfgDeviceLost, VerdictHoldsForTheReopenedDevice)
{
	GSLsfg::NoteRendererCapability(true, true, kGpu);
	GSLsfg::NoteDeviceLost();
	EXPECT_TRUE(GSLsfg::LostDeviceOnThisGpu());

	// The reopen creates a new device on the same GPU and driver.
	GSLsfg::NoteRendererCapability(true, true, kGpu);
	EXPECT_TRUE(GSLsfg::LostDeviceOnThisGpu());
}

TEST_F(LsfgDeviceLost, VerdictHoldsForTheReopenedDeviceWhenItCannotBeWritten)
{
	EmuFolders::Cache += "/missing"; // no such folder, so the write fails
	GSLsfg::NoteRendererCapability(true, true, kGpu);
	GSLsfg::NoteDeviceLost();
	GSLsfg::NoteRendererCapability(true, true, kGpu); // the reopened device
	EXPECT_TRUE(GSLsfg::LostDeviceOnThisGpu());
}

TEST_F(LsfgDeviceLost, VerdictSurvivesARestart)
{
	GSLsfg::NoteRendererCapability(true, true, kGpu);
	GSLsfg::NoteDeviceLost();

	// A new process starts with nothing in memory; the first device it creates reads the file.
	GSLsfg::NoteRendererCapability(false, false, std::string());
	EXPECT_FALSE(GSLsfg::LostDeviceOnThisGpu());
	GSLsfg::NoteRendererCapability(true, true, kGpu);
	EXPECT_TRUE(GSLsfg::LostDeviceOnThisGpu());
}

TEST_F(LsfgDeviceLost, AnotherDriverBuildGetsAFreshTry)
{
	GSLsfg::NoteRendererCapability(true, true, kGpu);
	GSLsfg::NoteDeviceLost();

	GSLsfg::NoteRendererCapability(true, true, "Mali-G57 v1.r44p1-malisx2.0.6.3");
	EXPECT_FALSE(GSLsfg::LostDeviceOnThisGpu());
}

TEST_F(LsfgDeviceLost, SwitchingItBackOnGivesAFreshTry)
{
	GSLsfg::NoteRendererCapability(true, true, kGpu);
	GSLsfg::NoteDeviceLost();

	GSLsfg::ForgetDeviceLost();
	EXPECT_FALSE(GSLsfg::LostDeviceOnThisGpu());
	GSLsfg::NoteRendererCapability(true, true, kGpu);
	EXPECT_FALSE(GSLsfg::LostDeviceOnThisGpu());
}

TEST_F(LsfgDeviceLost, SwitchingItBackOnWorksBeforeAnyDeviceExists)
{
	GSLsfg::NoteRendererCapability(true, true, kGpu);
	GSLsfg::NoteDeviceLost();

	// The settings screen after a restart: no game has run, so no device id is known yet.
	GSLsfg::NoteRendererCapability(false, false, std::string());
	GSLsfg::ForgetDeviceLost();
	GSLsfg::NoteRendererCapability(true, true, kGpu);
	EXPECT_FALSE(GSLsfg::LostDeviceOnThisGpu());
}
