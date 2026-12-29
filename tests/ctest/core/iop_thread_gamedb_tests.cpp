// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The game database entries that name the IOP thread, read from the real files: bin/resources/GameIndex.yaml with
// the ARMSX2 overlay (bin/resources-overlay/armsx2_overrides.yaml) on top, the way a build that ships the overlay
// (Android, iOS, ARM64 Linux) loads them.
//
// God of War, God of War II, Shadow of the Colossus and Gran Turismo 4 carry iopThread: 1, so they start with the IOP
// thread on where the player left it on Auto, and the placement controller is free from there; the player's Off, for
// every game or for this one, turns it off (Placement::DecideThread). No title carries backThread: 1 any more: Spider-Man
// 3, Sly 3 and Ratchet & Clank: Up Your Arsenal had it, and the thread placement turns the split on by measurement.
//
// Every retail serial of the four titles is listed here by hand. The demos and trials are left out on purpose.
// Add a serial to the list when GameIndex.yaml gains a retail release of one of these games.

#include <gtest/gtest.h>

#include "Config.h"
#include "GameDatabase.h"
#include "IopThread/IopThreadMode.h"
#include "PerGameOverrides.h"
#include "Placement/PlacementRuntime.h"

#include "common/MemorySettingsInterface.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <string>
#include <vector>

namespace
{
	namespace fs = std::filesystem;

	// Retail releases of God of War, in the order GameIndex.yaml lists them by region.
	const std::vector<const char*> kGodOfWar = {
		"SCUS-97399", "SCES-51533", "SCES-53133", "SCAJ-30010", "SCKA-30002", "SCKA-30003",
		"SLPM-66167", "SLPM-67010", "SLPM-67011", "SLPM-67012"};

	// God of War II keeps its upstream mvuFlag: 0 in the overlay, because an overlay speedHacks list replaces the upstream one.
	const std::vector<const char*> kGodOfWarII = {
		"SCUS-97481", "SCES-54206", "SCAJ-20190", "SCAJ-30011", "SCKA-30006", "SCKA-30007",
		"SLPM-67013", "SLPM-67017"};

	// Shadow of the Colossus, including the two Korean releases ("Wander and the Colossus" in the database).
	const std::vector<const char*> kShadowOfTheColossus = {
		"SCUS-97472", "SCES-53326", "SCPS-15097", "SCPS-19320", "SCPS-19335", "SCKA-20061", "SCKA-20106"};

	// The titles that had backThread: 1 (Spider-Man 3, Sly 3, Ratchet & Clank: Up Your Arsenal), and Gran Turismo 4.
	const std::vector<const char*> kHadTheSplit = {
		"SLUS-21552", "SLUS-21617", "SLES-54723", "SLES-54724", "SLKA-25385", "SLPS-25823",
		"SCUS-97464", "SCES-53409", "SCKA-20063", "SCKA-20111", "SCUS-97353", "SCES-52456"};
	const std::vector<const char*> kGranTurismo4 = {
		"SCUS-97328", "SCUS-97563", "SCUS-90682", "SCUS-97436", "SCES-51719", "SCPS-17001", "SCPS-19252",
		"SCAJ-30006", "SCAJ-30007", "SCAJ-30008", "SCCS-60002", "SCKA-30001", "SCKA-30004", "PBPX-95601"};

	// What the real files give a serial. The database loads once per process, from EmuFolders::Resources, so the files are
	// copied into one folder where the loader looks for them, and the folder is set before the first lookup.
	class IopThreadGameDb : public ::testing::Test
	{
	public:
		static void SetUpTestSuite()
		{
			s_dir = fs::temp_directory_path() / ("armsx2-iop-gamedb-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
			fs::create_directories(s_dir);
			fs::copy_file(ARMSX2_GAMEINDEX_YAML, s_dir / "GameIndex.yaml");
			fs::copy_file(ARMSX2_GAMEDB_OVERLAY_YAML, s_dir / "armsx2_overrides.yaml");

			s_previous_resources = EmuFolders::Resources;
			EmuFolders::Resources = s_dir.string();
			GameDatabase::ensureLoaded();
		}

		static void TearDownTestSuite()
		{
			EmuFolders::Resources = s_previous_resources;
			std::error_code ignored;
			fs::remove_all(s_dir, ignored);
		}

	protected:
		static const GameDatabaseSchema::GameEntry* Entry(const char* serial)
		{
			return GameDatabase::findGame(serial);
		}

		static std::vector<const char*> AllSerials()
		{
			std::vector<const char*> all;
			for (const auto* list : {&kGodOfWar, &kGodOfWarII, &kShadowOfTheColossus, &kGranTurismo4})
				all.insert(all.end(), list->begin(), list->end());
			return all;
		}

		static std::optional<int> SpeedHackValue(const GameDatabaseSchema::GameEntry& entry, SpeedHack hack)
		{
			for (const auto& [id, value] : entry.speedHacks)
			{
				if (id == hack)
					return value;
			}
			return std::nullopt;
		}

		static IopThread::HostCpuInfo Host(bool arm64, u32 total_cores, u32 performance_cores)
		{
			IopThread::HostCpuInfo host;
			host.is_arm64 = arm64;
			host.total_cores = total_cores;
			host.performance_cores = performance_cores;
			return host;
		}

		inline static fs::path s_dir;
		inline static std::string s_previous_resources;
	};
} // namespace

TEST_F(IopThreadGameDb, EveryRetailSerialOfTheFourTitlesIsInTheDatabase)
{
	// If GameIndex.yaml renames or drops one, this says which, instead of a null entry further down.
	for (const char* serial : AllSerials())
		EXPECT_NE(Entry(serial), nullptr) << serial;
}

TEST_F(IopThreadGameDb, EveryRetailReleaseOfTheFourTitlesHasTheIopThreadOn)
{
	for (const char* serial : AllSerials())
	{
		const GameDatabaseSchema::GameEntry* entry = Entry(serial);
		ASSERT_NE(entry, nullptr) << serial;
		EXPECT_EQ(SpeedHackValue(*entry, SpeedHack::IOPThread), std::optional<int>(1)) << serial;
		EXPECT_EQ(Placement::ReadGameDbStructure(entry).iop_thread, std::optional<bool>(true)) << serial;
	}
}

TEST_F(IopThreadGameDb, NoTitleAsksForTheSplit)
{
	for (const auto* list : {&kGodOfWar, &kGodOfWarII, &kShadowOfTheColossus, &kGranTurismo4, &kHadTheSplit})
	{
		for (const char* serial : *list)
		{
			const GameDatabaseSchema::GameEntry* entry = Entry(serial);
			ASSERT_NE(entry, nullptr) << serial;
			for (const auto& [id, value] : entry->gsHWFixes)
				EXPECT_NE(id, GameDatabaseSchema::GSHWFixId::BackThread) << serial;
		}
	}
}

TEST_F(IopThreadGameDb, TheTitlesThatHadTheSplitKeepTheirUpstreamGraphicsFixes)
{
	// The overlay's gsHWFixes replaces upstream's, so each entry still restates them: Spider-Man 3 five keys, Sly 3 one,
	// Up Your Arsenal six.
	for (const char* serial : kHadTheSplit)
	{
		const GameDatabaseSchema::GameEntry* entry = Entry(serial);
		ASSERT_NE(entry, nullptr) << serial;
		EXPECT_FALSE(entry->gsHWFixes.empty()) << serial;
	}
}

TEST_F(IopThreadGameDb, GodOfWarIIKeepsItsUpstreamMvuFlag)
{
	for (const char* serial : kGodOfWarII)
	{
		const GameDatabaseSchema::GameEntry* entry = Entry(serial);
		ASSERT_NE(entry, nullptr) << serial;
		EXPECT_EQ(SpeedHackValue(*entry, SpeedHack::MVUFlag), std::optional<int>(0)) << serial;
	}
}

TEST_F(IopThreadGameDb, GodOfWarHasDynamicPacingOn)
{
	// Set in the overlay: a speedHacks list there replaces the one in GameIndex.yaml.
	for (const auto* list : {&kGodOfWar, &kGodOfWarII})
	{
		for (const char* serial : *list)
		{
			const GameDatabaseSchema::GameEntry* entry = Entry(serial);
			ASSERT_NE(entry, nullptr) << serial;
			EXPECT_EQ(SpeedHackValue(*entry, SpeedHack::DynamicPacing), std::optional<int>(1)) << serial;
		}
	}
}

TEST_F(IopThreadGameDb, TheKoreanBigHitReleaseKeepsItsUpstreamGraphicsFixes)
{
	// SCKA-20106's overlay entry names only speedHacks, so upstream's gsHWFixes for it stay.
	const GameDatabaseSchema::GameEntry* entry = Entry("SCKA-20106");
	ASSERT_NE(entry, nullptr);
	EXPECT_FALSE(entry->gsHWFixes.empty());
	const std::vector<std::pair<SpeedHack, int>> named = {{SpeedHack::IOPThread, 1}, {SpeedHack::DynamicPacing, 1}};
	EXPECT_EQ(entry->speedHacks, named);
}

TEST_F(IopThreadGameDb, TheEntryStartsTheThreadOnUnderAutoAndThePlayersOffBeatsIt)
{
	for (const char* serial : kGodOfWar)
	{
		const GameDatabaseSchema::GameEntry* entry = Entry(serial);
		ASSERT_NE(entry, nullptr) << serial;
		const Placement::GameDbStructure db = Placement::ReadGameDbStructure(entry);

		for (const std::optional<ThreadSetting> global : {std::optional<ThreadSetting>(), std::optional(ThreadSetting::Auto)})
		{
			Placement::ThreadChoiceInputs in;
			in.global = global;
			in.database = db.iop_thread;
			const Placement::ThreadDecision d = Placement::DecideThread(in);
			EXPECT_EQ(d.limit, Placement::Choice::Free) << serial << ": the controller is free after the start";
			EXPECT_TRUE(d.start) << serial;
			EXPECT_EQ(d.source, Placement::ChoiceSource::Database) << serial;
		}

		// The player's Off, for every game or for this one, turns it off in case of problems.
		Placement::ThreadChoiceInputs global_off;
		global_off.global = ThreadSetting::Off;
		global_off.database = db.iop_thread;
		EXPECT_EQ(Placement::DecideThread(global_off).limit, Placement::Choice::Off) << serial;
		EXPECT_EQ(Placement::DecideThread(global_off).source, Placement::ChoiceSource::PlayerGlobal) << serial;

		Placement::ThreadChoiceInputs game_off;
		game_off.game = ThreadSetting::Off;
		game_off.global = ThreadSetting::On;
		game_off.database = db.iop_thread;
		const Placement::ThreadDecision d = Placement::DecideThread(game_off);
		EXPECT_EQ(d.limit, Placement::Choice::Off) << serial;
		EXPECT_EQ(d.source, Placement::ChoiceSource::PlayerGame) << serial;
		EXPECT_TRUE(d.over_database) << serial;
	}
}

TEST_F(IopThreadGameDb, TheHostRulesStillApplyWhenThePlacementTriesTheThread)
{
	const GameDatabaseSchema::GameEntry* entry = Entry("SCUS-97399");
	ASSERT_NE(entry, nullptr);

	// The placement turns the thread on in the configuration the VM runs with; the database's apply leaves it alone.
	Pcsx2Config config;
	config.Speedhacks.iopThread = false;
	entry->applyGameFixes(config, true, {}, GameDatabaseSchema::ApplyMode::Hypothetical);
	EXPECT_FALSE(config.Speedhacks.iopThread) << "Placement::ResolveStructure sets it, not applyGameFixes";
	config.Speedhacks.iopThread = true;

	// A host that can run it: Threaded.
	EXPECT_EQ(IopThread::ResolveMode(config, Host(true, 8, 2), {}), IopThreadMode::Threaded); // RG 55G1
	EXPECT_EQ(IopThread::ResolveMode(config, Host(true, 8, 4), {}), IopThreadMode::Threaded); // SD865
	// Hosts that cannot.
	EXPECT_EQ(IopThread::ResolveMode(config, Host(true, 2, 2), {}), IopThreadMode::Off); // fewer cores than threads
	EXPECT_EQ(IopThread::ResolveMode(config, Host(true, 8, 1), {}), IopThreadMode::Off); // one fast core
	EXPECT_EQ(IopThread::ResolveMode(config, Host(false, 16, 8), {}), IopThreadMode::Off); // not ARM64
}
