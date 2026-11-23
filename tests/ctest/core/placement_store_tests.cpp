// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The placement record in a game's settings (pcsx2/Placement/PlacementStore.h): a plan by class, per processor
// layout, next to auto-tune's lines, cleared by auto-tune's reset.

#include <gtest/gtest.h>

#include "AutoTune/AutoTuneStore.h"
#include "Placement/HostView.h"
#include "Placement/Placement.h"
#include "Placement/PlacementStore.h"

#include "common/MemorySettingsInterface.h"

#include <algorithm>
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
	EXPECT_EQ(AutoTune::ReadStoreVersion(game), AutoTune::kStoreVersion);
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

TEST(PlacementStore, AutoTunesOwnLinesLeaveThePlacementRecordAlone)
{
	MemorySettingsInterface game;
	const HostView host = View(kSd865);
	const std::vector<ProcessorClass> classes = DeriveClasses(host);
	const std::string sig = LayoutSignature(host);
	WriteKeptPlan(game, sig, classes, StandingLayout(host, Fixed(false, false, true)));

	AutoTune::Commit(game, AutoTuneLever::Resolution, 2.0, 0.1);
	AutoTune::RecordRejected(game, {AutoTuneLever::Blending, 0.0});
	EXPECT_TRUE(ReadStoredRecord(game, sig, classes).kept.has_value());

	// Reset auto-tune for this game clears it with the rest.
	const AutoTune::ResetResult r = AutoTune::Reset(game);
	EXPECT_TRUE(r.had_record);
	EXPECT_FALSE(ReadStoredRecord(game, sig, classes).kept.has_value());
	EXPECT_TRUE(game.GetKeyValueList(AutoTune::kStoreSection).empty());

	// A record with only placement lines is a record too.
	WriteKeptPlan(game, sig, classes, StandingLayout(host, Fixed(false, false, true)));
	EXPECT_TRUE(AutoTune::Reset(game).had_record);
}

TEST(PlacementStore, ARecordWithoutAVersionIsVersionOne)
{
	MemorySettingsInterface game;
	EXPECT_EQ(AutoTune::ReadStoreVersion(game), 0) << "no record at all";
	AutoTune::RecordRejected(game, {AutoTuneLever::Blending, 0.0});
	game.DeleteValue(AutoTune::kStoreSection, AutoTune::kStoreVersionKey);
	EXPECT_EQ(AutoTune::ReadStoreVersion(game), 1) << "what an earlier build wrote";
	AutoTune::Commit(game, AutoTuneLever::Resolution, 2.0, 0.1);
	EXPECT_EQ(AutoTune::ReadStoreVersion(game), AutoTune::kStoreVersion) << "any write sets it";
	EXPECT_EQ(AutoTune::ReadRejected(game).size(), 1u) << "and reads the old lines as they were";
}

TEST(PlacementStore, LossesStoredByAVersionTwoRecordAreDropped)
{
	// Version 2 builds tried a structural switch with other masks moved in the same trial (on the MQ65, frame threads on
	// the A53s) and stored the loss against the switch. Those losses are not read, and go when the record is next written,
	// whoever writes it. The kept plan stays.
	const HostView host = View(kSd865);
	const std::vector<ProcessorClass> classes = DeriveClasses(host);
	const std::string sig = LayoutSignature(host);
	const Plan kept = StandingLayout(host, Fixed(true, false, true));
	const Plan lost = StandingLayout(host, Fixed(false, true, true));
	const auto v2_record = [&] {
		MemorySettingsInterface game;
		WriteKeptPlan(game, sig, classes, kept);
		AddRejectedPlan(game, sig, classes, lost);
		game.SetIntValue(AutoTune::kStoreSection, AutoTune::kStoreVersionKey, 2);
		return game;
	};

	MemorySettingsInterface game = v2_record();
	StoredRecord record = ReadStoredRecord(game, sig, classes);
	ASSERT_TRUE(record.kept.has_value());
	EXPECT_EQ(*record.kept, StandingMasks(kept, classes)) << "the plan without the prime, which the rule gives";
	EXPECT_TRUE(record.rejected.empty()) << "a version 2 loss is not read";

	// A placement write upgrades the record without the old losses.
	AddRejectedPlan(game, sig, classes, GsSleeping(host, Fixed(false, false, true)));
	EXPECT_EQ(AutoTune::ReadStoreVersion(game), AutoTune::kStoreVersion);
	record = ReadStoredRecord(game, sig, classes);
	ASSERT_EQ(record.rejected.size(), 1u);
	EXPECT_EQ(record.rejected[0], GsSleeping(host, Fixed(false, false, true)));

	// So does one of auto-tune's own writes.
	MemorySettingsInterface other = v2_record();
	AutoTune::RecordRejected(other, {AutoTuneLever::Blending, 0.0});
	EXPECT_EQ(AutoTune::ReadStoreVersion(other), AutoTune::kStoreVersion);
	EXPECT_TRUE(ReadStoredRecord(other, sig, classes).rejected.empty());
	EXPECT_TRUE(ReadStoredRecord(other, sig, classes).kept.has_value());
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
	const std::vector<std::string> lines = AutoTune::Describe(game);
	ASSERT_EQ(lines.size(), 1u);
	EXPECT_NE(lines[0].find(sig), std::string::npos) << lines[0];
	EXPECT_NE(lines[0].find("2 plan(s) tried without benefit"), std::string::npos) << lines[0];

	// And the reset removes them with the rest of the section.
	EXPECT_TRUE(AutoTune::Reset(game).had_record);
	EXPECT_TRUE(ReadStoredRecord(game, sig, classes).rejected.empty());
	EXPECT_TRUE(AutoTune::Describe(game).empty());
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
	game.SetUIntValue(AutoTune::kStoreSection, ("PlacementNoVerdict." + sig).c_str(), 1);
	RemoveRejectedPlan(game, sig, classes, iop);
	StoredRecord r = ReadStoredRecord(game, sig, classes);
	ASSERT_EQ(r.rejected.size(), 1u);
	EXPECT_EQ(r.rejected[0], split);
	RemoveRejectedPlan(game, sig, classes, iop);
	EXPECT_EQ(ReadStoredRecord(game, sig, classes).rejected.size(), 1u) << "nothing to remove";
	const std::vector<std::string> lines = AutoTune::Describe(game);
	ASSERT_EQ(lines.size(), 1u);
	EXPECT_NE(lines[0].find("1 plan(s) tried without benefit"), std::string::npos) << lines[0];
}

TEST(PlacementStore, TheSpinningLateFrameRateIsStoredBesideTheKeptPlan)
{
	const HostView host = View(kSd865);
	const std::vector<ProcessorClass> classes = DeriveClasses(host);
	const std::string sig = LayoutSignature(host);
	MemorySettingsInterface game;
	const Plan sleeping = StandingMasks(GsSleeping(host, Fixed(false, false, true)), classes);
	WriteKeptPlan(game, sig, classes, sleeping);
	WriteSpinLate(game, sig, 6, 63);
	const StoredRecord r = ReadStoredRecord(game, sig, classes);
	ASSERT_TRUE(r.kept.has_value()) << "the plan line is unchanged, so a build without the rate still reads it";
	EXPECT_EQ(*r.kept, sleeping);
	EXPECT_EQ(r.spin_late, 6u);
	EXPECT_EQ(r.spin_windows, 63u);

	// A malformed value is not read.
	game.SetStringValue(AutoTune::kStoreSection, ("PlacementSpinLate." + sig).c_str(), "7/5");
	EXPECT_EQ(ReadStoredRecord(game, sig, classes).spin_windows, 0u);
}

TEST(PlacementStore, ASwitchWithoutAVerdictIsStoredPerLayoutAndSwitchAndTheResetClearsIt)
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
	game.SetStringValue(AutoTune::kStoreSection, ("PlacementUndecided." + sig + ".vu1").c_str(), "2/x/1.00 from 001");
	EXPECT_EQ(ReadStoredRecord(game, sig, classes).undecided.size(), 2u);
	game.DeleteValue(AutoTune::kStoreSection, ("PlacementUndecided." + sig + ".vu1").c_str());

	RemoveUndecided(game, sig, Thread::GSBack);
	r = ReadStoredRecord(game, sig, classes);
	ASSERT_EQ(r.undecided.size(), 1u);
	EXPECT_EQ(r.undecided[0].thread, Thread::IOP);

	// Listed, so the reset is offered, and removed by it with the rest of the section.
	const std::vector<std::string> lines = AutoTune::Describe(game);
	ASSERT_EQ(lines.size(), 1u);
	EXPECT_NE(lines[0].find("1 switch(es) without a verdict yet"), std::string::npos) << lines[0];
	EXPECT_TRUE(AutoTune::Reset(game).had_record);
	EXPECT_TRUE(ReadStoredRecord(game, sig, classes).undecided.empty());
}

TEST(PlacementStore, ADroppedSleepsCountsAreStoredUntilTheVerdictAndTheResetClearsThem)
{
	const HostView host = View(kSd865);
	const std::vector<ProcessorClass> classes = DeriveClasses(host);
	const std::string sig = LayoutSignature(host);
	MemorySettingsInterface game;
	SleepProbeState probe;
	probe.plan = StandingLayout(host, Fixed(false, false, true));
	probe.plan.waits[static_cast<size_t>(WaitGroup::FrameLimiter)] = Wait::Sleep;
	probe.kept = true;
	probe.spin = SpinLate{0, 133};
	probe.sleep_late = 1;
	probe.sleep_windows = 178;
	WriteKeptPlan(game, sig, classes, StandingLayout(host, Fixed(false, false, true)));
	WriteSleepProbe(game, sig, classes, probe);
	StoredRecord r = ReadStoredRecord(game, sig, classes);
	ASSERT_TRUE(r.sleep_probe.has_value());
	EXPECT_EQ(*r.sleep_probe, probe);
	EXPECT_FALSE(ReadStoredRecord(game, LayoutSignature(View(kDuo)), DeriveClasses(View(kDuo))).sleep_probe.has_value());

	// Written again, it replaces; the verdict removes it.
	probe.spin.windows = 153;
	WriteSleepProbe(game, sig, classes, probe);
	EXPECT_EQ(ReadStoredRecord(game, sig, classes).sleep_probe->spin.windows, 153u);
	RemoveSleepProbe(game, sig);
	EXPECT_FALSE(ReadStoredRecord(game, sig, classes).sleep_probe.has_value());

	// A malformed line is not read.
	for (const char* bad : {"0/133/1/178 kept", "0/133/2/1 kept iop=0", "0/133/1 kept iop=0", "x/133/1/178 trial iop=0", "0/133/1/178 maybe iop=0"})
	{
		game.SetStringValue(AutoTune::kStoreSection, ("PlacementSleepProbe." + sig).c_str(), bad);
		EXPECT_FALSE(ReadStoredRecord(game, sig, classes).sleep_probe.has_value()) << bad;
	}

	WriteSleepProbe(game, sig, classes, probe);
	EXPECT_TRUE(AutoTune::Reset(game).had_record);
	EXPECT_FALSE(ReadStoredRecord(game, sig, classes).sleep_probe.has_value());
}

TEST(PlacementStore, ASleepRuledOffIsStoredForTheLayoutAndTheKeptPlanIsReadWithoutIt)
{
	const HostView host = View(kSd865);
	const std::vector<ProcessorClass> classes = DeriveClasses(host);
	const std::string sig = LayoutSignature(host);
	MemorySettingsInterface game;
	Plan limiter = StandingLayout(host, Fixed(false, false, true));
	limiter.waits[static_cast<size_t>(WaitGroup::FrameLimiter)] = Wait::Sleep;
	SleepVerdicts verdicts;
	verdicts.off.push_back(limiter.waits);
	verdicts.off.push_back(GsSleeping(host, Fixed(false, false, true)).waits);
	WriteSleepVerdicts(game, sig, verdicts);
	EXPECT_EQ(ReadStoredRecord(game, sig, classes).sleep_verdicts, verdicts);
	EXPECT_TRUE(ReadStoredRecord(game, LayoutSignature(View(kDuo)), DeriveClasses(View(kDuo))).sleep_verdicts.off.empty())
		<< "another layout's verdicts are its own";

	// A kept plan that has a ruled-off sleep (written before the verdict) is read with that group spinning; other sleeps
	// stay.
	Plan kept = limiter;
	kept.waits[static_cast<size_t>(WaitGroup::VU1ForWork)] = Wait::Sleep;
	WriteKeptPlan(game, sig, classes, kept);
	const StoredRecord r = ReadStoredRecord(game, sig, classes);
	ASSERT_TRUE(r.kept.has_value());
	EXPECT_EQ(r.kept->WaitOf(WaitGroup::FrameLimiter), Wait::Spin);
	EXPECT_EQ(r.kept->WaitOf(WaitGroup::VU1ForWork), Wait::Sleep);

	// Written again, it replaces; an empty set removes the line; a malformed entry is not read.
	verdicts.off.pop_back();
	WriteSleepVerdicts(game, sig, verdicts);
	EXPECT_EQ(ReadStoredRecord(game, sig, classes).sleep_verdicts, verdicts);
	WriteSleepVerdicts(game, sig, SleepVerdicts{});
	EXPECT_FALSE(game.ContainsValue(AutoTune::kStoreSection, ("PlacementSleepOff." + sig).c_str()));
	for (const char* bad : {"ssssSx", "ssss", "ssssSs ssss"})
	{
		game.SetStringValue(AutoTune::kStoreSection, ("PlacementSleepOff." + sig).c_str(), bad);
		EXPECT_TRUE(ReadStoredRecord(game, sig, classes).sleep_verdicts.off.empty()) << bad;
	}

	// The reset clears them.
	WriteSleepVerdicts(game, sig, verdicts);
	EXPECT_TRUE(AutoTune::Reset(game).had_record);
	EXPECT_TRUE(ReadStoredRecord(game, sig, classes).sleep_verdicts.off.empty());
}

TEST(PlacementStore, ASleepJudgedToStayIsStoredForTheLayout)
{
	const HostView host = View(kSd865);
	const std::vector<ProcessorClass> classes = DeriveClasses(host);
	const std::string sig = LayoutSignature(host);
	MemorySettingsInterface game;
	Plan limiter = StandingLayout(host, Fixed(false, false, true));
	limiter.waits[static_cast<size_t>(WaitGroup::FrameLimiter)] = Wait::Sleep;
	SleepVerdicts verdicts;
	verdicts.stays.push_back(limiter.waits);
	verdicts.off.push_back(GsSleeping(host, Fixed(false, false, true)).waits);
	WriteSleepVerdicts(game, sig, verdicts);
	EXPECT_EQ(ReadStoredRecord(game, sig, classes).sleep_verdicts, verdicts);
	EXPECT_TRUE(ReadStoredRecord(game, LayoutSignature(View(kDuo)), DeriveClasses(View(kDuo))).sleep_verdicts.stays.empty());

	// A kept plan with a sleep judged to stay is read as written.
	WriteKeptPlan(game, sig, classes, limiter);
	EXPECT_EQ(ReadStoredRecord(game, sig, classes).kept->WaitOf(WaitGroup::FrameLimiter), Wait::Sleep);

	verdicts.stays.clear();
	WriteSleepVerdicts(game, sig, verdicts);
	EXPECT_FALSE(game.ContainsValue(AutoTune::kStoreSection, ("PlacementSleepStays." + sig).c_str()));
	EXPECT_EQ(ReadStoredRecord(game, sig, classes).sleep_verdicts, verdicts);

	verdicts.stays.push_back(limiter.waits);
	WriteSleepVerdicts(game, sig, verdicts);
	EXPECT_TRUE(AutoTune::Reset(game).had_record);
	EXPECT_EQ(ReadStoredRecord(game, sig, classes).sleep_verdicts, SleepVerdicts{});
}
