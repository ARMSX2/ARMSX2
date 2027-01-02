// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "Config.h"
#include "GameList.h"
#include "common/ScopedGuard.h"

#include <chrono>
#include <filesystem>
#include <gtest/gtest.h>

TEST(GameListHistory, ResetOnlyTheSelectedSerialWithoutScanning)
{
	namespace fs = std::filesystem;
	const auto root = fs::temp_directory_path() /
		("armsx2-history-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
	ASSERT_TRUE(fs::create_directory(root));
	const auto previous = EmuFolders::Settings;
	const ScopedGuard restore([&]() {
		EmuFolders::Settings = previous;
		fs::remove_all(root);
	});
	EmuFolders::Settings = root.string();
	GameList::AddPlayedTimeForSerial("TEST-00001", 100, 8);
	GameList::AddPlayedTimeForSerial("TEST-00002", 200, 3);
	GameList::AddPlayedTimeForSerial("TEST-00002", 300, 4);
	ASSERT_TRUE(GameList::ClearPlayedTimeForSerial("TEST-00001"));
	EXPECT_EQ(GameList::GetPlayedTimeForSerial("TEST-00001"), 0);
	int count = 0;
	GameList::EnumeratePlayedTime([&](const std::string& serial, std::time_t total, std::time_t last) {
		count++;
		EXPECT_EQ(serial, "TEST-00002");
		EXPECT_EQ(total, 7);
		EXPECT_EQ(last, 300);
	});
	EXPECT_EQ(count, 1);
	EmuFolders::Settings = (root / "missing").string();
	EXPECT_FALSE(GameList::ClearPlayedTimeForSerial("TEST-00002"));
}
