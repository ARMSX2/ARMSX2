// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The placement record (pcsx2/Placement/PlacementStore.h): a plan by class, per processor layout, in a file of its own
// per game, which nothing else writes and auto-tune's reset deletes.

#include <gtest/gtest.h>

#include "AutoTune/AutoTuneApplier.h"
#include "AutoTune/AutoTuneStore.h"
#include "Config.h"
#include "INISettingsInterface.h"
#include "Placement/HostView.h"
#include "Placement/Placement.h"
#include "Placement/PlacementStore.h"
#include "Placement/ThreadObserver.h"
#include "VMManager.h"
#include "storage_out.h"

#include "common/FileSystem.h"
#include "common/MemorySettingsInterface.h"
#include "common/Path.h"

#include <algorithm>
#include <chrono>
#include <clocale>
#include <filesystem>
#include <optional>
#include <vector>

using namespace Placement;

namespace
{
	constexpr size_t Idx(Thread t) { return static_cast<size_t>(t); }

	// SD865: 4 A55 (cpu0-3), 3 A77 (cpu4-6), the A77 prime (cpu7). Two classes: 0xF0, then 0x0F.
	const std::vector<u32> kSd865 = {284, 284, 284, 284, 871, 871, 871, 1024};
	// Retroid Duo: 3 A520, 4 A720, the prime. The foreground cpuset is cpu3-7.
	const std::vector<u32> kDuo = {429, 429, 429, 854, 854, 854, 854, 1024};

	HostView View(const std::vector<u32>& capacity, std::optional<u64> bound = std::nullopt)
	{
		return MakeHostView(bound, capacity, static_cast<u32>(capacity.size()));
	}

	Limits Fixed(bool iop, bool split, bool vu1)
	{
		const auto c = [](bool on) { return on ? Choice::On : Choice::Off; };
		return {c(iop), c(split), c(vu1)};
	}

	// The standing layout with the GS front thread on the little cores.
	Plan GsOnLittleCores(const HostView& host, const Limits& limits)
	{
		Plan plan = StandingLayout(host, limits);
		plan.masks[Idx(Thread::GSFront)] = 0x0F;
		return plan;
	}

	// The standing layout with the GS thread's wait asleep: a loss of a free trial.
	Plan GsSleeping(const HostView& host, const Limits& limits)
	{
		Plan plan = StandingLayout(host, limits);
		plan.waits[static_cast<size_t>(WaitGroup::GSForWork)] = Wait::Sleep;
		return plan;
	}
} // namespace

TEST(PlacementStore, APlanSurvivesTheRecordByClassNotByProcessor)
{
	const HostView host = View(kSd865);
	const std::vector<ProcessorClass> classes = DeriveClasses(host);
	const Plan plan = GsOnLittleCores(host, Fixed(false, false, true));
	const std::string text = EncodePlan(plan, classes);
	EXPECT_EQ(text.find("0xf"), std::string::npos) << "masks are class bitsets: " << text;
	const std::optional<Plan> back = DecodePlan(text, classes);
	ASSERT_TRUE(back.has_value());
	EXPECT_EQ(*back, plan);

	EXPECT_FALSE(DecodePlan("iop=1 split=0", classes).has_value()) << "a line missing fields is refused";
	EXPECT_FALSE(DecodePlan(text + " gs=4", classes).has_value()) << "a class the layout does not have is refused";
}

TEST(PlacementStore, TheStoredPlanIsThePlanAtTheSecondBoot)
{
	// First boot keeps a plan; the second reads it back for the same game and layout, and it is valid there.
	MemorySettingsInterface game;
	const HostView host = View(kSd865);
	const std::vector<ProcessorClass> classes = DeriveClasses(host);
	const std::string sig = LayoutSignature(host);
	Plan kept = StandingLayout(host, Fixed(true, false, true));
	kept.waits[static_cast<size_t>(WaitGroup::FrameLimiter)] = Wait::Sleep;
	WriteKeptPlan(game, sig, classes, kept);
	AddRejectedPlan(game, sig, classes, GsSleeping(host, Fixed(false, false, true)));
	AddRejectedPlan(game, sig, classes, GsSleeping(host, Fixed(false, false, true)));

	const StoredRecord record = ReadStoredRecord(game, sig, classes);
	ASSERT_TRUE(record.kept.has_value());
	EXPECT_EQ(*record.kept, StandingMasks(kept, classes)) << "the plan without the prime, which the rule gives";
	EXPECT_TRUE(IsValid(*record.kept, host, Fixed(true, false, true)));
	EXPECT_EQ(record.rejected.size(), 1u) << "a loss is written once";
}

TEST(PlacementStore, AnotherProcessorLayoutDoesNotReuseTheRecord)
{
	// The Duo with all eight processors, then in the foreground cpuset of five.
	const HostView all = View(kDuo);
	const HostView five = View(kDuo, 0xF8);
	ASSERT_NE(LayoutSignature(all), LayoutSignature(five));
	EXPECT_EQ(LayoutSignature(five), "1024x1_854x4");

	MemorySettingsInterface game;
	WriteKeptPlan(game, LayoutSignature(all), DeriveClasses(all), StandingLayout(all, Fixed(false, false, true)));
	EXPECT_FALSE(ReadStoredRecord(game, LayoutSignature(five), DeriveClasses(five)).kept.has_value());
	EXPECT_TRUE(ReadStoredRecord(game, LayoutSignature(all), DeriveClasses(all)).kept.has_value());
}

TEST(PlacementStore, AKeptPlanTakesTheStandingMasksAndALossOfAMaskTrialIsNotRead)
{
	// A record written while the controller still tried masks: a kept plan with the GS on the little cores, a loss of the
	// same kind, and a structural loss. The kept plan comes back with the standing masks of its structure; the mask loss
	// is dropped, since it would refuse its whole structure; the structural loss stays.
	const HostView host = View(kSd865);
	const std::vector<ProcessorClass> classes = DeriveClasses(host);
	const std::string sig = LayoutSignature(host);
	MemorySettingsInterface game;
	Plan kept = GsOnLittleCores(host, Fixed(false, false, true));
	kept.waits[static_cast<size_t>(WaitGroup::GSForWork)] = Wait::Sleep;
	kept.prime = 0;
	WriteKeptPlan(game, sig, classes, kept);
	Plan mask_loss = GsOnLittleCores(host, Fixed(true, false, true));
	mask_loss.prime = 0;
	AddRejectedPlan(game, sig, classes, mask_loss);
	Plan structural_loss = StandingLayout(host, Fixed(false, true, true));
	structural_loss.prime = 0;
	AddRejectedPlan(game, sig, classes, structural_loss);

	const StoredRecord record = ReadStoredRecord(game, sig, classes);
	ASSERT_TRUE(record.kept.has_value());
	const Plan standing = StandingLayout(host, Fixed(false, false, true));
	EXPECT_EQ(record.kept->masks, standing.masks);
	EXPECT_EQ(record.kept->helper_mask, standing.helper_mask);
	EXPECT_EQ(record.kept->waits, kept.waits);
	ASSERT_EQ(record.rejected.size(), 1u);
	EXPECT_TRUE(record.rejected[0].gs_split);
}

TEST(PlacementStore, ARecordFromBeforeTheIopThreadsWaitGroupReadsItAsSpinning)
{
	// Five wait letters: written before WaitGroup::IOPForWork. The plan reads back with that group spinning, and is
	// written again with six.
	const HostView host = View(kSd865);
	const std::vector<ProcessorClass> classes = DeriveClasses(host);
	const std::optional<Plan> old = DecodePlan("iop=1 split=0 vu1=1 ee=1 gs=1 gsback=0 vu1m=1 iopm=2 helpers=2 waits=sssSs", classes);
	ASSERT_TRUE(old.has_value());
	EXPECT_EQ(old->WaitOf(WaitGroup::GSBack), Wait::Sleep);
	EXPECT_EQ(old->WaitOf(WaitGroup::IOPForWork), Wait::Spin);
	EXPECT_NE(EncodePlan(*old, classes).find("waits=sssSss"), std::string::npos);
	EXPECT_FALSE(DecodePlan("iop=1 split=0 vu1=1 ee=1 gs=1 gsback=0 vu1m=1 iopm=2 helpers=2 waits=ssss", classes).has_value());
}

TEST(PlacementStore, ALossOfTheIopThreadOnTheSlowCoresDoesNotBlockItOnAFreeFastCore)
{
	// Builds before the IOP thread joined the frame threads on a free fast processor stored "IOP thread on" with the IOP
	// thread on the little cores (on the RG 476H, likely one of the "2 plan(s) known not to help"). That is not the
	// standing plan for the structure any more: the loss is dropped when read, and the switch can be tried as it is now.
	const HostView host = View(kSd865);
	const std::vector<ProcessorClass> classes = DeriveClasses(host);
	const std::string sig = LayoutSignature(host);
	Plan old_iop_on = StandingMasks(StandingLayout(host, Fixed(true, false, true)), classes);
	ASSERT_EQ(old_iop_on.Mask(Thread::IOP), 0xF0u);
	old_iop_on.masks[static_cast<size_t>(Thread::IOP)] = 0x0F;
	MemorySettingsInterface game;
	AddRejectedPlan(game, sig, classes, old_iop_on);
	EXPECT_TRUE(ReadStoredRecord(game, sig, classes).rejected.empty());

	// A loss of the plan as it is now stays.
	MemorySettingsInterface now;
	AddRejectedPlan(now, sig, classes, StandingMasks(StandingLayout(host, Fixed(true, false, true)), classes));
	EXPECT_EQ(ReadStoredRecord(now, sig, classes).rejected.size(), 1u);
}

TEST(PlacementStore, ARecordOfLossesOnlyIsDescribedSoTheResetIsOffered)
{
	// The three frontends offer "Reset auto-tune for this game" only where the record has a line to show. A game whose
	// record holds only placement losses (God of War II on the RG 476H: "2 plan(s) known not to help", nothing kept)
	// showed none, so the reset that removes them was not offered.
	const HostView host = View(kSd865);
	const std::vector<ProcessorClass> classes = DeriveClasses(host);
	const std::string sig = LayoutSignature(host);
	MemorySettingsInterface game;
	AddRejectedPlan(game, sig, classes, StandingMasks(StandingLayout(host, Fixed(true, false, true)), classes));
	AddRejectedPlan(game, sig, classes, StandingMasks(StandingLayout(host, Fixed(false, true, true)), classes));
	const std::vector<std::string> lines = DescribeStoredPlans(game);
	ASSERT_EQ(lines.size(), 1u);
	EXPECT_NE(lines[0].find(sig), std::string::npos) << lines[0];
	EXPECT_NE(lines[0].find("2 plan(s) tried without benefit"), std::string::npos) << lines[0];
}

TEST(PlacementStore, APlanKeptUnderForcedThreadsHasALineThatNamesThem)
{
	const HostView host = View(kSd865);
	const std::vector<ProcessorClass> classes = DeriveClasses(host);
	const std::string sig = LayoutSignature(host);
	const Limits limits{Choice::On, Choice::Free, Choice::Off};
	Plan forced = StandingMasks(StandingLayout(host, Fixed(true, true, false)), classes);
	forced.waits[static_cast<size_t>(WaitGroup::FrameLimiter)] = Wait::Sleep;
	StoredRecord record;
	record.kept = StandingMasks(StandingLayout(host, Fixed(false, true, true)), classes);
	record.kept_forced.push_back({limits, forced});
	MemorySettingsInterface game;
	WriteKeptPlans(game, sig, classes, record);
	std::string line;
	ASSERT_TRUE(game.GetStringValue(kRecordSection, ("PlacementForced." + sig + ".1x0").c_str(), &line));
	EXPECT_EQ(line, EncodePlan(forced, classes));

	// Lines that name no forced thread, or not in this way, or another layout's.
	for (const char* name : {"xxx", "1x", "1x02", "1x2", "--0"})
		game.SetStringValue(kRecordSection, ("PlacementForced." + sig + "." + name).c_str(), line.c_str());
	game.SetStringValue(kRecordSection, "PlacementForced.100x8.xx0", line.c_str());
	StoredRecord read = ReadStoredRecord(game, sig, classes);
	EXPECT_EQ(read.kept, record.kept);
	ASSERT_EQ(read.kept_forced.size(), 1u);
	EXPECT_EQ(read.kept_forced[0].limits, limits);
	EXPECT_EQ(read.kept_forced[0].plan, forced);

	// A sleep ruled off since is read as spinning here too.
	SleepCounts counts;
	SleepEntry off;
	off.waits[static_cast<size_t>(WaitGroup::FrameLimiter)] = Wait::Sleep;
	off.verdict = SleepVerdict::Off;
	counts.sleeps.push_back(off);
	WriteSleepCounts(game, sig, counts);
	read = ReadStoredRecord(game, sig, classes);
	ASSERT_EQ(read.kept_forced.size(), 1u);
	EXPECT_EQ(read.kept_forced[0].plan.WaitOf(WaitGroup::FrameLimiter), Wait::Spin);
}

TEST(PlacementStore, TheIopRuleRemovesALossOfItsStructureAndLeavesTheRest)
{
	// The IOP thread for a saturated EE is stored on, and a loss of it an older build stored goes from the record. An
	// older build's PlacementNoVerdict line is not read and lists nothing.
	const HostView host = View(kSd865);
	const std::vector<ProcessorClass> classes = DeriveClasses(host);
	const std::string sig = LayoutSignature(host);
	MemorySettingsInterface game;
	const Plan iop = StandingMasks(StandingLayout(host, Fixed(true, false, true)), classes);
	const Plan split = StandingMasks(StandingLayout(host, Fixed(false, true, true)), classes);
	AddRejectedPlan(game, sig, classes, split);
	AddRejectedPlan(game, sig, classes, iop);
	game.SetUIntValue(kRecordSection, ("PlacementNoVerdict." + sig).c_str(), 1);
	RemoveRejectedPlan(game, sig, classes, iop);
	StoredRecord r = ReadStoredRecord(game, sig, classes);
	ASSERT_EQ(r.rejected.size(), 1u);
	EXPECT_EQ(r.rejected[0], split);
	RemoveRejectedPlan(game, sig, classes, iop);
	EXPECT_EQ(ReadStoredRecord(game, sig, classes).rejected.size(), 1u) << "nothing to remove";
	const std::vector<std::string> lines = DescribeStoredPlans(game);
	ASSERT_EQ(lines.size(), 1u);
	EXPECT_NE(lines[0].find("1 plan(s) tried without benefit"), std::string::npos) << lines[0];
}

TEST(PlacementStore, TheIopRuleRemovesALossThatCarriesAPrime)
{
	// A loss remembered in this session is the trial's plan, with the prime the rule gave it (the SD865 with the split:
	// four threads on the four fast cores); its line reads back with none.
	const HostView host = View(kSd865);
	const std::vector<ProcessorClass> classes = DeriveClasses(host);
	const std::string sig = LayoutSignature(host);
	MemorySettingsInterface game;
	const Plan iop = RankPlans(host, Fixed(true, true, true), std::nullopt).front();
	ASSERT_NE(iop.prime, 0u);
	AddRejectedPlan(game, sig, classes, iop);
	ASSERT_EQ(ReadStoredRecord(game, sig, classes).rejected.size(), 1u);
	RemoveRejectedPlan(game, sig, classes, iop);
	EXPECT_TRUE(ReadStoredRecord(game, sig, classes).rejected.empty());
}

TEST(PlacementStore, ASwitchWithoutAVerdictReadsUnderALocaleWithACommaDecimalSeparator)
{
	// Qt sets the locale from the environment. The line is written with a '.', whatever the locale.
	const char* comma[] = {"de_DE.UTF-8", "de_DE.utf8", "de_DE", "fr_FR.UTF-8", "fr_FR.utf8"};
	const std::string before = std::setlocale(LC_NUMERIC, nullptr);
	const char* set = nullptr;
	for (const char* name : comma)
	{
		if (std::setlocale(LC_NUMERIC, name))
		{
			set = name;
			break;
		}
	}
	if (!set)
		GTEST_SKIP() << "no locale with a comma decimal separator here";
	const HostView host = View(kSd865);
	const std::string sig = LayoutSignature(host);
	MemorySettingsInterface game;
	const UndecidedSwitch iop{false, false, true, Thread::IOP, 2, 3, 0.0975};
	WriteUndecided(game, sig, iop);
	const StoredRecord r = ReadStoredRecord(game, sig, DeriveClasses(host));
	std::setlocale(LC_NUMERIC, before.c_str());
	ASSERT_EQ(r.undecided.size(), 1u) << "under " << set;
	EXPECT_EQ(r.undecided[0].looks, 3u);
	EXPECT_NEAR(r.undecided[0].gain_sum, 0.0975, 1e-9);
}

TEST(PlacementStore, ASwitchWithoutAVerdictIsStoredPerLayoutAndSwitch)
{
	const HostView host = View(kSd865);
	const std::vector<ProcessorClass> classes = DeriveClasses(host);
	const std::string sig = LayoutSignature(host);
	MemorySettingsInterface game;
	UndecidedSwitch iop{false, false, true, Thread::IOP, 2, 3, 0.0975};
	const UndecidedSwitch split{true, false, true, Thread::GSBack, 1, 0, 0.0};
	WriteUndecided(game, sig, iop);
	WriteUndecided(game, sig, split);
	StoredRecord r = ReadStoredRecord(game, sig, classes);
	ASSERT_EQ(r.undecided.size(), 2u);
	const auto find = [&](const StoredRecord& rec, Thread t) {
		return std::find_if(rec.undecided.begin(), rec.undecided.end(), [&](const UndecidedSwitch& u) { return u.thread == t; });
	};
	ASSERT_NE(find(r, Thread::IOP), r.undecided.end());
	const UndecidedSwitch read = *find(r, Thread::IOP);
	EXPECT_EQ(read.sessions, 2u);
	EXPECT_EQ(read.looks, 3u);
	EXPECT_NEAR(read.gain_sum, 0.0975, 1e-9);
	EXPECT_TRUE(!read.from_iop && !read.from_split && read.from_vu1);
	EXPECT_EQ(*find(r, Thread::GSBack), split);

	// One line per switch: written again, it replaces.
	iop.sessions = 3;
	WriteUndecided(game, sig, iop);
	r = ReadStoredRecord(game, sig, classes);
	EXPECT_EQ(r.undecided.size(), 2u);
	EXPECT_EQ(find(r, Thread::IOP)->sessions, 3u);

	// Another layout's record does not read it; a malformed line is not read.
	EXPECT_TRUE(ReadStoredRecord(game, LayoutSignature(View(kDuo)), DeriveClasses(View(kDuo))).undecided.empty());
	game.SetStringValue(kRecordSection, ("PlacementUndecided." + sig + ".vu1").c_str(), "2/x/1.00 from 001");
	EXPECT_EQ(ReadStoredRecord(game, sig, classes).undecided.size(), 2u);
	game.DeleteValue(kRecordSection, ("PlacementUndecided." + sig + ".vu1").c_str());

	RemoveUndecided(game, sig, Thread::GSBack);
	r = ReadStoredRecord(game, sig, classes);
	ASSERT_EQ(r.undecided.size(), 1u);
	EXPECT_EQ(r.undecided[0].thread, Thread::IOP);

	// Listed, so the reset is offered.
	const std::vector<std::string> lines = DescribeStoredPlans(game);
	ASSERT_EQ(lines.size(), 1u);
	EXPECT_NE(lines[0].find("1 switch(es) without a verdict yet"), std::string::npos) << lines[0];
}

TEST(PlacementStore, TheSleepCountsAreOneLinePerLayout)
{
	const HostView host = View(kSd865);
	const std::vector<ProcessorClass> classes = DeriveClasses(host);
	const std::string sig = LayoutSignature(host);
	MemorySettingsInterface game;
	Plan limiter = StandingLayout(host, Fixed(false, false, true));
	limiter.waits[static_cast<size_t>(WaitGroup::FrameLimiter)] = Wait::Sleep;
	const Plan gs = GsSleeping(host, Fixed(false, false, true));

	SleepCounts counts;
	counts.sleeps.push_back({limiter.waits, {3, 900}, SleepVerdict::Undecided});
	counts.sleeps.push_back({gs.waits, {0, 12}, SleepVerdict::Off, 3});
	counts.sleeps[0].recent = {120, 480, 900};
	WriteSleepCounts(game, sig, counts);
	EXPECT_EQ(game.GetStringValue(kRecordSection, ("PlacementSleep." + sig).c_str()), "ssssSs:3/900/0/120,480,900 sSssss:0/12/3/0,0,0:off");
	EXPECT_EQ(ReadStoredRecord(game, sig, classes).sleeps, counts);
	EXPECT_EQ(ReadStoredRecord(game, LayoutSignature(View(kDuo)), DeriveClasses(View(kDuo))).sleeps, SleepCounts{})
		<< "another layout's counts are its own";

	// A kept plan with a sleep ruled off (written before the verdict) is read with that group spinning; other sleeps stay.
	counts.sleeps[0].verdict = SleepVerdict::Off;
	WriteSleepCounts(game, sig, counts);
	Plan kept = limiter;
	kept.waits[static_cast<size_t>(WaitGroup::VU1ForWork)] = Wait::Sleep;
	WriteKeptPlan(game, sig, classes, kept);
	const StoredRecord r = ReadStoredRecord(game, sig, classes);
	EXPECT_EQ(r.sleeps, counts);
	ASSERT_TRUE(r.kept.has_value());
	EXPECT_EQ(r.kept->WaitOf(WaitGroup::FrameLimiter), Wait::Spin);
	EXPECT_EQ(r.kept->WaitOf(WaitGroup::VU1ForWork), Wait::Sleep);

	// A malformed line is not read at all, and neither is one of the earlier form, which began with the spinning count
	// and the stretch and counted late frames by another rule; the lines of earlier builds are not read.
	for (const char* bad : {"2/400 512 ssssSs:3/900 sSssss:0/350:stays", "2/400 0 ssssSs:3/900", "ssssSs:3/900", "ssssSs:3/900/0", "ssssSs:3",
			 "ssssSx:3/900/0/0,0,0", "ssssss:0/9/0/0,0,0", "ssssSs:3/900/0/0,0,0:maybe", "ssssSs:3/900/0/0,0,0:stays", "ssssSs:9/4/0/0,0,0",
			 "ssssSs:3/900/x/0,0,0", "ssssSs:3/900/0/0,0", "ssssSs:3/900/0/0,0,0,0", "ssssSs:3/900/0/1,2,x"})
	{
		game.SetStringValue(kRecordSection, ("PlacementSleep." + sig).c_str(), bad);
		EXPECT_EQ(ReadStoredRecord(game, sig, classes).sleeps, SleepCounts{}) << bad;
	}
	game.DeleteValue(kRecordSection, ("PlacementSleep." + sig).c_str());
	game.SetStringValue(kRecordSection, ("PlacementSpinLate." + sig).c_str(), "6/63");
	game.SetStringValue(kRecordSection, ("PlacementSleepOff." + sig).c_str(), "ssssSs");
	EXPECT_EQ(ReadStoredRecord(game, sig, classes).sleeps, SleepCounts{});
	EXPECT_EQ(ReadStoredRecord(game, sig, classes).kept->WaitOf(WaitGroup::FrameLimiter), Wait::Sleep);
}

// ---- the record's file ----

namespace
{
	// Points the game settings and cache folders at a scratch directory for the length of a test.
	class ScratchFolders
	{
	public:
		ScratchFolders()
			: m_settings(EmuFolders::GameSettings)
			, m_cache(EmuFolders::Cache)
			, m_dir(std::filesystem::temp_directory_path() /
					("placement_record_test_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())))
		{
			std::filesystem::create_directories(m_dir / "gamesettings");
			std::filesystem::create_directories(m_dir / "cache");
			EmuFolders::GameSettings = (m_dir / "gamesettings").string();
			EmuFolders::Cache = (m_dir / "cache").string();
		}

		~ScratchFolders()
		{
			EmuFolders::GameSettings = m_settings;
			EmuFolders::Cache = m_cache;
			std::filesystem::remove_all(m_dir);
		}

	private:
		std::string m_settings;
		std::string m_cache;
		std::filesystem::path m_dir;
	};

	constexpr u32 kCrc = 0x2F123FD8;
	constexpr const char* kSerial = "SCUS-97481";
} // namespace

TEST(PlacementRecordFile, TheRecordIsAFileOfItsOwnInTheCacheFolder)
{
	ScratchFolders folders;
	const std::string path = RecordFilePath(kSerial, kCrc);
	EXPECT_NE(path, VMManager::GetGameSettingsPath(kSerial, kCrc)) << "not the player's settings file";
	EXPECT_EQ(path.rfind(EmuFolders::Cache, 0), 0u) << path;
	EXPECT_NE(path.find("SCUS-97481_2F123FD8"), std::string::npos) << path;
}

// The Qt game properties dialog keeps its own copy of the game's settings file and saves it whole; "Clear per-game
// configuration" deletes it. Neither touches the record.
TEST(PlacementRecordFile, SavingOrDeletingTheGamesSettingsKeepsTheRecord)
{
	ScratchFolders folders;
	const HostView host = View(kSd865);
	const std::vector<ProcessorClass> classes = DeriveClasses(host);
	const std::string sig = LayoutSignature(host);
	const std::string settings_path = VMManager::GetGameSettingsPath(kSerial, kCrc);
	{
		INISettingsInterface ini(settings_path);
		ini.SetBoolValue("EmuCore", "EnableCheats", true);
		ASSERT_TRUE(ini.Save());
	}
	INISettingsInterface dialog(settings_path);
	ASSERT_TRUE(dialog.Load());

	QueueRecordEdit(RecordFilePath(kSerial, kCrc), [&](SettingsInterface& si) {
		WriteKeptPlan(si, sig, classes, StandingLayout(host, Fixed(true, false, true)));
	});
	FlushRecordWrites();

	dialog.SetBoolValue("EmuCore", "EnableCheats", false);
	ASSERT_TRUE(dialog.Save());
	const auto kept = [&]() {
		bool found = false;
		ReadRecordFile(RecordFilePath(kSerial, kCrc), [&](const SettingsInterface& si) {
			found = ReadStoredRecord(si, sig, classes).kept.has_value();
		});
		return found;
	};
	EXPECT_TRUE(kept()) << "the dialog's save";

	ASSERT_TRUE(FileSystem::DeleteFilePath(settings_path.c_str()));
	EXPECT_TRUE(kept()) << "the game's settings cleared";
}

TEST(PlacementRecordFile, TheGamesAutoTuneListShowsTheRecordAndItsResetDeletesIt)
{
	ScratchFolders folders;
	const HostView host = View(kSd865);
	const std::vector<ProcessorClass> classes = DeriveClasses(host);
	const std::string sig = LayoutSignature(host);
	const std::string path = RecordFilePath(kSerial, kCrc);
	QueueRecordEdit(path, [&](SettingsInterface& si) {
		WriteKeptPlan(si, sig, classes, StandingLayout(host, Fixed(true, false, true)));
	});
	FlushRecordWrites();

	const std::vector<std::string> lines = AutoTune::DescribeForGame(kSerial, kCrc);
	ASSERT_EQ(lines.size(), 1u) << "the game has no settings file, only the record";
	EXPECT_NE(lines[0].find(sig), std::string::npos) << lines[0];

	EXPECT_TRUE(AutoTune::ResetForGame(kSerial, kCrc).had_record);
	EXPECT_FALSE(FileSystem::FileExists(path.c_str()));
	EXPECT_TRUE(AutoTune::DescribeForGame(kSerial, kCrc).empty());
	EXPECT_FALSE(AutoTune::ResetForGame(kSerial, kCrc).had_record);
}

// The CPU thread queues the record's writes and a thread that may wait on the file system does them.
TEST(PlacementRecordFile, AWriteIsQueuedAndReachesTheFileAtTheFlush)
{
	ScratchFolders folders;
	const HostView host = View(kSd865);
	const std::vector<ProcessorClass> classes = DeriveClasses(host);
	const std::string sig = LayoutSignature(host);
	const std::string path = RecordFilePath(kSerial, kCrc);
	const Plan kept = StandingMasks(StandingLayout(host, Fixed(true, false, true)), classes);
	const UndecidedSwitch split{true, false, true, Thread::GSBack, 1, 1, 0.04};
	QueueRecordEdit(path, [=](SettingsInterface& si) { WriteKeptPlan(si, sig, classes, kept); });
	QueueRecordEdit(path, [=](SettingsInterface& si) { WriteUndecided(si, sig, split); });
	EXPECT_FALSE(FileSystem::FileExists(path.c_str())) << "written before the flush";

	FlushRecordWrites();
	StoredRecord r;
	ReadRecordFile(path, [&](const SettingsInterface& si) { r = ReadStoredRecord(si, sig, classes); });
	ASSERT_TRUE(r.kept.has_value());
	EXPECT_EQ(*r.kept, kept);
	ASSERT_EQ(r.undecided.size(), 1u);
	EXPECT_EQ(r.undecided[0].thread, Thread::GSBack);
}

TEST(PlacementRecordFile, ARecordThatCannotBeReadIsNotReplaced)
{
	ScratchFolders folders;
	const HostView host = View(kSd865);
	const std::vector<ProcessorClass> classes = DeriveClasses(host);
	const std::string sig = LayoutSignature(host);
	const std::string path = RecordFilePath(kSerial, kCrc);
	const Plan kept = StandingMasks(StandingLayout(host, Fixed(true, false, true)), classes);
	QueueRecordEdit(path, [=](SettingsInterface& si) { WriteKeptPlan(si, sig, classes, kept); });
	FlushRecordWrites();

	std::filesystem::permissions(path, std::filesystem::perms::none);
	if (FileSystem::ReadFileToString(path.c_str()).has_value())
		GTEST_SKIP() << "this user may read every file";
	const UndecidedSwitch split{true, false, true, Thread::GSBack, 1, 1, 0.04};
	QueueRecordEdit(path, [=](SettingsInterface& si) { WriteUndecided(si, sig, split); });
	FlushRecordWrites();

	std::filesystem::permissions(path, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write);
	StoredRecord r;
	ReadRecordFile(path, [&](const SettingsInterface& si) { r = ReadStoredRecord(si, sig, classes); });
	EXPECT_TRUE(r.kept.has_value());
	EXPECT_TRUE(r.undecided.empty());
}

TEST(PlacementRecordFile, ARecordOnACardThatIsTakenOutIsNotReplaced)
{
	const HostView host = View(kSd865);
	const std::vector<ProcessorClass> classes = DeriveClasses(host);
	const std::string sig = LayoutSignature(host);
	const Plan kept = StandingMasks(StandingLayout(host, Fixed(true, false, true)), classes);
	const UndecidedSwitch split{true, false, true, Thread::GSBack, 1, 1, 0.04};
	for (const StorageOut how : TakenOut::Ways())
	{
		SCOPED_TRACE(StorageOutName(how));
		ScratchFolders folders;
		const std::string path = RecordFilePath(kSerial, kCrc);
		QueueRecordEdit(path, [=](SettingsInterface& si) { WriteKeptPlan(si, sig, classes, kept); });
		FlushRecordWrites();
		QueueRecordEdit(path, [=](SettingsInterface& si) { WriteUndecided(si, sig, split); });
		{
			TakenOut out(std::string(Path::GetDirectory(EmuFolders::Cache)), how);
			FlushRecordWrites();
			EXPECT_FALSE(out.SomethingWasMade());
		}
		QueueRecordEdit(path, [=](SettingsInterface& si) { WriteUndecided(si, sig, split); });
		FlushRecordWrites();
		StoredRecord r;
		ReadRecordFile(path, [&](const SettingsInterface& si) { r = ReadStoredRecord(si, sig, classes); });
		EXPECT_TRUE(r.kept.has_value());
		EXPECT_EQ(r.undecided.size(), 1u);
	}
}

// The VM's last writes are queued before the observer stops; its stop does them.
TEST(PlacementRecordFile, TheObserversStopDoesTheWritesStillQueued)
{
	ScratchFolders folders;
	const HostView host = View(kSd865);
	const std::vector<ProcessorClass> classes = DeriveClasses(host);
	const std::string sig = LayoutSignature(host);
	const std::string path = RecordFilePath(kSerial, kCrc);
	const Plan kept = StandingMasks(StandingLayout(host, Fixed(true, false, true)), classes);
	QueueRecordEdit(path, [=](SettingsInterface& si) { WriteKeptPlan(si, sig, classes, kept); });
	EXPECT_FALSE(FileSystem::FileExists(path.c_str())) << "written before the stop";
	ThreadObserver::Stop();
	bool found = false;
	ReadRecordFile(path, [&](const SettingsInterface& si) { found = ReadStoredRecord(si, sig, classes).kept.has_value(); });
	EXPECT_TRUE(found);
}

// "Reset auto-tune for this game" for the running game: the CPU thread forgets the record and queues the file's deletion
// behind the writes it queued from the record before. None of those survives; what it learns after is a new record.
TEST(PlacementRecordFile, ADeleteQueuedBehindWritesLeavesNoneOfThem)
{
	ScratchFolders folders;
	const HostView host = View(kSd865);
	const std::vector<ProcessorClass> classes = DeriveClasses(host);
	const std::string sig = LayoutSignature(host);
	const std::string path = RecordFilePath(kSerial, kCrc);
	const Plan kept = StandingMasks(StandingLayout(host, Fixed(true, false, true)), classes);
	const UndecidedSwitch split{true, false, true, Thread::GSBack, 1, 1, 0.04};
	QueueRecordEdit(path, [=](SettingsInterface& si) { WriteKeptPlan(si, sig, classes, kept); });
	QueueRecordDelete(path);
	FlushRecordWrites();
	EXPECT_FALSE(FileSystem::FileExists(path.c_str())) << "a write from before the reset";

	QueueRecordEdit(path, [=](SettingsInterface& si) { WriteKeptPlan(si, sig, classes, kept); });
	QueueRecordDelete(path);
	QueueRecordEdit(path, [=](SettingsInterface& si) { WriteUndecided(si, sig, split); });
	FlushRecordWrites();
	StoredRecord r;
	ReadRecordFile(path, [&](const SettingsInterface& si) { r = ReadStoredRecord(si, sig, classes); });
	EXPECT_FALSE(r.kept.has_value()) << "a write from before the reset";
	EXPECT_EQ(r.undecided.size(), 1u) << "a write from after it";
}

// Auto-tune's record stays in the game's settings file. Lines of the placement record that earlier builds wrote there
// are not read, and go the next time auto-tune writes its own.
TEST(PlacementRecordFile, PlacementLinesInTheGamesSettingsAreDroppedNotRead)
{
	MemorySettingsInterface game;
	game.SetStringValue(AutoTune::kStoreSection, "Version", "3");
	game.SetStringValue(AutoTune::kStoreSection, "Placement.1024x1_871x3_284x4", "iop=1 split=0 vu1=1 ee=1 gs=1 gsback=0 vu1m=1 iopm=1 helpers=2 waits=ssssss");
	EXPECT_TRUE(AutoTune::Describe(game).empty());
	AutoTune::RecordRejected(game, {AutoTuneLever::Blending, 0.0});
	const std::vector<std::pair<std::string, std::string>> lines = game.GetKeyValueList(AutoTune::kStoreSection);
	ASSERT_EQ(lines.size(), 1u);
	EXPECT_EQ(lines[0].first, "Rejected.0");
}
