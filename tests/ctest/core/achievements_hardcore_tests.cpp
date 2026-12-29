// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Whether a boot turns hardcore mode on, by the server the achievements client talks to. A server on this device
// is a proxy that keeps unlocks while the player is offline, and it cannot get a hardcore unlock accepted.

#include "Achievements.h"
#include "Config.h"
#include "Host.h"
#include "StubHostTasks.h"

#include "common/FileSystem.h"
#include "common/MemorySettingsInterface.h"
#include "common/Path.h"

#include <gtest/gtest.h>

namespace
{
	// A signed-in player with hardcore on. No test server exists: the sign-in request goes nowhere and is
	// still under way while the test looks.
	class HardcoreByServer : public testing::Test
	{
	protected:
		void SetUp() override
		{
			static MemorySettingsInterface s_secrets;
			if (!Host::Internal::GetSecretsSettingsLayer())
				Host::Internal::SetSecretsSettingsLayer(&s_secrets);
			Host::Internal::GetSecretsSettingsLayer()->SetStringValue("Achievements", "Token", "Token");
			StubHost::BaseSettings().SetStringValue("Achievements", "Username", "User");

			m_old_cache = EmuFolders::Cache;
			m_old_options = EmuConfig.Achievements;
			EmuFolders::Cache = Path::Combine(testing::TempDir(), "achievements_hardcore_tests");
			ASSERT_TRUE(FileSystem::EnsureDirectoryExists(EmuFolders::Cache.c_str(), true));
			EmuConfig.Achievements.Enabled = true;
			EmuConfig.Achievements.HardcoreMode = true;
		}

		void TearDown() override
		{
			Achievements::Shutdown(false);
			FileSystem::RecursiveDeleteDirectory(EmuFolders::Cache.c_str());
			EmuFolders::Cache = m_old_cache;
			EmuConfig.Achievements = m_old_options;
			StubHost::BaseSettings().DeleteValue("Achievements", "Username");
			StubHost::BaseSettings().DeleteValue("Achievements", "Host");
			Host::Internal::GetSecretsSettingsLayer()->DeleteValue("Achievements", "Token");
		}

		// Whether a game started with `server` named in the settings runs in hardcore.
		static bool BootsInHardcore(const char* server)
		{
			StubHost::BaseSettings().SetStringValue("Achievements", "Host", server);
			Achievements::Shutdown(false);
			EXPECT_TRUE(Achievements::Initialize());
			Achievements::ResetHardcoreMode(true);
			return Achievements::IsHardcoreModeActive();
		}

	private:
		std::string m_old_cache;
		Pcsx2Config::AchievementsOptions m_old_options;
	};
} // namespace

TEST_F(HardcoreByServer, OffWithAServerOnThisDevice)
{
	EXPECT_FALSE(BootsInHardcore("http://127.0.0.1:1"));
	EXPECT_FALSE(BootsInHardcore("http://localhost:1"));
	EXPECT_FALSE(BootsInHardcore("http://LOCALHOST:1/"));
	EXPECT_FALSE(BootsInHardcore("127.0.0.1"));
	// The choice itself is the player's and stays.
	EXPECT_TRUE(EmuConfig.Achievements.HardcoreMode);
}

// The names here have a scheme no downloader knows, so no request leaves the machine.
TEST_F(HardcoreByServer, OnWithAServerElsewhere)
{
	EXPECT_TRUE(BootsInHardcore("nowhere://server"));
	EXPECT_TRUE(BootsInHardcore("nowhere://localhost.server"));
	EXPECT_TRUE(BootsInHardcore("nowhere://server/localhost"));
}

TEST_F(HardcoreByServer, ComesBackOnceTheServerOnThisDeviceIsGone)
{
	EXPECT_FALSE(BootsInHardcore("http://127.0.0.1:1"));
	EXPECT_TRUE(BootsInHardcore("nowhere://server"));
}

TEST_F(HardcoreByServer, OffWhenThePlayerHasItOff)
{
	EmuConfig.Achievements.HardcoreMode = false;
	EXPECT_FALSE(BootsInHardcore("nowhere://server"));
}
