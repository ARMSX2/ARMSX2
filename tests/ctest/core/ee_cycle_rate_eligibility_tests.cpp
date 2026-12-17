// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Who gets to decide the EE cycle rate, and when the dynamic governor is allowed to
// touch it at all.
//
// A claim on the rate is KEY PRESENCE, never value equality. A per-game EECycleRate of 0
// and a global EECycleRate of 0 are the same integer but different statements: "this game
// runs at stock timing" versus "nobody chose". Comparing the numbers would let the
// governor underclock a game the player had already pinned.
//
// EECycleRate::ResolveEligibility() takes a plain input struct because hardcore mode, the
// limiter, a GS dump replay and frame-advance are global runtime state that a unit test
// could only reach by standing up a VM.

#include "EECycleRate.h"

#include "Config.h"
#include "GameDatabase.h"
#include "PerGameOverrides.h"
#include "VMManager.h"

#include "common/MemorySettingsInterface.h"

#include <gtest/gtest.h>

namespace
{

	using Inputs = EECycleRate::EligibilityInputs;
	using Reasons = EECycleRate::EligibilityReasons;

	// A VM running normally with nothing suspending the governor, and nobody claiming
	// the rate. Every test below starts here and changes the one thing it is about, so
	// a failure names the field that caused it.
	Inputs Healthy()
	{
		Inputs in;
		in.dynamic_setting = false;
		in.pergame_claims_dynamic = false;
		in.pergame_claims_rate = false;
		in.gamedb_set_rate = false;
		in.configured = 0;

		in.hardcore = false;
		in.ee_cycle_skip = 0;
		in.limiter_nominal = true;
		in.paced_by_host_vsync = false;
		in.gs_dump_replay = false;
		in.frame_advancing = false;
		in.vm_running = true;
		return in;
	}

	// Stands in for a per-game INI, same class the real overrides are computed from.
	class GameFile
	{
	public:
		GameFile& Set(const char* section, const char* key, int value)
		{
			m_si.SetIntValue(section, key, value);
			return *this;
		}

		GameFile& Set(const char* section, const char* key, bool value)
		{
			m_si.SetBoolValue(section, key, value);
			return *this;
		}

		PerGameOverrides Overrides() const { return ComputePerGameOverrides(m_si); }

	private:
		MemorySettingsInterface m_si;
	};

	// The two claim bits as the real settings path derives them: from what the file
	// holds, not from what the values turned out to be.
	void ApplyClaims(Inputs& in, const PerGameOverrides& ov)
	{
		in.pergame_claims_rate = ov.Has(SpeedHack::EECycleRate);
		in.pergame_claims_dynamic = ov.Has(SpeedHack::DynamicEECycleRate);
	}

} // namespace

TEST(EECycleRateEligibility, DynamicPacingKeepsTheBaselineUnlessThePlayerOptsIn)
{
	Inputs in = Healthy();
	in.dynamic_pacing = true;
	for (bool database : {false, true})
	{
		in.gamedb_set_rate = database;
		in.pergame_claims_rate = !database;
		in.configured = database ? -1 : 3;
		for (bool setting : {false, true})
		{
			in.dynamic_setting = setting;
			for (bool manual : {false, true})
			{
				in.pergame_claims_dynamic = manual;
				const auto e = EECycleRate::ResolveEligibility(in);
				EXPECT_EQ(e.baseline, in.configured);
				EXPECT_EQ(e.enabled, setting && manual);
				EXPECT_EQ(e.eligible, setting && manual);
			}
		}
	}
}

TEST(EECycleRateEligibility, AMissingKeyLeavesTheGovernorOff)
{
	const EECycleRateEligibility e = EECycleRate::ResolveEligibility(Healthy());

	EXPECT_FALSE(e.enabled);
	EXPECT_TRUE(e.eligible) << "nothing is suspending it; it was simply never asked for";
	EXPECT_EQ(e.baseline, 0);
}

TEST(EECycleRateEligibility, TheGlobalSwitchDecidesWhenNobodyClaimsTheRate)
{
	Inputs in = Healthy();
	in.dynamic_setting = true;

	const EECycleRateEligibility e = EECycleRate::ResolveEligibility(in);

	EXPECT_TRUE(e.enabled);
	EXPECT_TRUE(e.eligible);
}

TEST(EECycleRateEligibility, AGameDatabaseRateKeepsTheSelectorFixed)
{
	Inputs in = Healthy();
	in.dynamic_setting = true;
	in.gamedb_set_rate = true;
	in.configured = -1;

	Reasons why;
	const EECycleRateEligibility e = EECycleRate::ResolveEligibility(in, &why);

	EXPECT_FALSE(e.enabled) << "the database staked a compatibility claim on this game's timing";
	EXPECT_STREQ(why.enabled, "the game database sets this game's cycle rate");
	EXPECT_TRUE(e.eligible) << "fixed is not the same as suspended";
	EXPECT_EQ(e.baseline, -1);
}

// The whole reason provenance is tracked separately rather than inferred. A per-game
// key holding the same number as the global setting is still a decision, and a value
// comparison cannot see it.
TEST(EECycleRateEligibility, APerGameRateEqualToTheGlobalOneIsStillAClaim)
{
	Inputs in = Healthy();
	in.dynamic_setting = true;
	in.configured = 0; // and the global EECycleRate is 0 as well

	ApplyClaims(in, GameFile().Set("EmuCore/Speedhacks", "EECycleRate", 0).Overrides());
	ASSERT_TRUE(in.pergame_claims_rate) << "presence, not value, is what makes it a claim";

	Reasons why;
	const EECycleRateEligibility e = EECycleRate::ResolveEligibility(in, &why);

	EXPECT_FALSE(e.enabled);
	EXPECT_STREQ(why.enabled, "the per-game file sets this game's cycle rate");
}

TEST(EECycleRateEligibility, APerGameDynamicKeyOutranksAFixedRateClaim)
{
	Inputs in = Healthy();
	// Global off, and the player pinned a rate for this game as well — both of which
	// would say no on their own. The per-game dynamic key beats both, because it is
	// this player answering this question for this game.
	in.dynamic_setting = true;
	in.configured = -1;
	in.gamedb_set_rate = true;

	ApplyClaims(in, GameFile()
						.Set("EmuCore/Speedhacks", "EECycleRate", -1)
						.Set("EmuCore/Speedhacks", "DynamicEECycleRate", true)
						.Overrides());

	const EECycleRateEligibility e = EECycleRate::ResolveEligibility(in);

	EXPECT_TRUE(e.enabled);
	EXPECT_EQ(e.baseline, -1) << "the resolved per-game rate is the baseline, and the ceiling";
}

TEST(EECycleRateEligibility, APerGameDynamicFalseBeatsTheGlobalTrue)
{
	Inputs in = Healthy();
	in.dynamic_setting = false; // what the per-game file resolved to
	ApplyClaims(in, GameFile().Set("EmuCore/Speedhacks", "DynamicEECycleRate", false).Overrides());

	Reasons why;
	const EECycleRateEligibility e = EECycleRate::ResolveEligibility(in, &why);

	EXPECT_FALSE(e.enabled);
	EXPECT_STREQ(why.enabled, "the per-game key opts this game out");
}

TEST(EECycleRateEligibility, TheBaselineIsAlwaysTheConfiguredSelector)
{
	for (int rate = Pcsx2Config::SpeedhackOptions::MIN_EE_CYCLE_RATE;
		rate <= Pcsx2Config::SpeedhackOptions::MAX_EE_CYCLE_RATE; rate++)
	{
		Inputs in = Healthy();
		in.configured = static_cast<s8>(rate);
		EXPECT_EQ(EECycleRate::ResolveEligibility(in).baseline, rate);
	}
}

// Opting a game in or out writes the per-game file, and what the governor does afterwards
// depends on WHICH keys that write leaves behind. These tests feed the resolver the files
// the possible writes produce, plus the half-written file that defeats an opt-in. There is
// no shared writer to test (each frontend writes through its own settings layer), so this
// is the contract they all have to satisfy.

TEST(EECycleRatePerGameKeys, AnOptInBesideAnExplicitRateTurnsTheGovernorOnForThatGame)
{
	Inputs in = Healthy();
	in.dynamic_setting = true; // the per-game key resolved to on
	in.configured = 0;

	ApplyClaims(in, GameFile()
						.Set("EmuCore/Speedhacks", "EECycleRate", 0)
						.Set("EmuCore/Speedhacks", "DynamicEECycleRate", true)
						.Overrides());

	Reasons why;
	const EECycleRateEligibility e = EECycleRate::ResolveEligibility(in, &why);

	EXPECT_TRUE(e.enabled);
	EXPECT_STREQ(why.enabled, "the per-game key opts this game in");
	EXPECT_EQ(e.baseline, 0);
}

TEST(EECycleRatePerGameKeys, AnOptOutBesideAnExplicitRateKeepsThatRateEvenWithTheGovernorOnGlobally)
{
	Inputs in = Healthy();
	in.dynamic_setting = false; // the per-game key resolved to off, over a global true
	in.configured = -1;

	ApplyClaims(in, GameFile()
						.Set("EmuCore/Speedhacks", "EECycleRate", -1)
						.Set("EmuCore/Speedhacks", "DynamicEECycleRate", false)
						.Overrides());

	Reasons why;
	const EECycleRateEligibility e = EECycleRate::ResolveEligibility(in, &why);

	EXPECT_FALSE(e.enabled);
	EXPECT_STREQ(why.enabled, "the per-game key opts this game out");
	EXPECT_EQ(e.baseline, -1);
}

TEST(EECycleRatePerGameKeys, ANeitherKeyFileLeavesBothQuestionsToTheGlobalSettings)
{
	Inputs in = Healthy();
	in.dynamic_setting = true; // whatever the global control says

	ApplyClaims(in, GameFile().Overrides());
	ASSERT_FALSE(in.pergame_claims_rate);
	ASSERT_FALSE(in.pergame_claims_dynamic);

	Reasons why;
	const EECycleRateEligibility e = EECycleRate::ResolveEligibility(in, &why);

	EXPECT_TRUE(e.enabled);
	EXPECT_STREQ(why.enabled, "on globally, and nothing claims this game's rate");
}

// The half-written file that defeats an opt-in: a writer that turns the governor on by
// writing only the rate leaves a fixed-rate claim behind, which turns the governor off for
// that game, so the opt-in silently does nothing.
TEST(EECycleRatePerGameKeys, WritingOnlyTheRateWouldSilentlyTurnTheGovernorOff)
{
	Inputs in = Healthy();
	in.dynamic_setting = true;
	in.configured = 0;

	ApplyClaims(in, GameFile().Set("EmuCore/Speedhacks", "EECycleRate", 0).Overrides());

	Reasons why;
	const EECycleRateEligibility e = EECycleRate::ResolveEligibility(in, &why);

	EXPECT_FALSE(e.enabled) << "which is why an opt-in writes the governor key, and leaves the rate alone";
	EXPECT_STREQ(why.enabled, "the per-game file sets this game's cycle rate");
}

// An opt-in that writes only the governor key. The baseline is the rate that resolves
// without this file, global setting included, and the governor's ceiling follows it.
TEST(EECycleRatePerGameKeys, WritingOnlyTheGovernorKeyLeavesTheBaselineToTheResolvedRate)
{
	Inputs in = Healthy();
	in.dynamic_setting = true;
	in.configured = 2; // the rate the file does not set, inherited from the layers below it

	ApplyClaims(in, GameFile().Set("EmuCore/Speedhacks", "DynamicEECycleRate", true).Overrides());

	const EECycleRateEligibility e = EECycleRate::ResolveEligibility(in);

	EXPECT_TRUE(e.enabled);
	EXPECT_EQ(e.baseline, 2) << "an overclock nobody picked for this game, and the governor's ceiling";
}

TEST(EECycleRateGovernorStatus, ActiveMeansAskedForAndNothingSuspendingIt)
{
	Inputs in = Healthy();
	in.dynamic_setting = true;
	in.configured = 0;

	const EECycleRate::GovernorStatus on = EECycleRate::ResolveGovernorStatus(in, -1);
	EXPECT_TRUE(on.enabled);
	EXPECT_TRUE(on.eligible);
	EXPECT_TRUE(on.active);
	EXPECT_EQ(on.configured, 0);
	EXPECT_EQ(on.effective, -1);
	EXPECT_EQ(on.floor, -2);
	EXPECT_STREQ(on.enabled_reason, "on globally, and nothing claims this game's rate");
	EXPECT_STREQ(on.eligible_reason, "nothing is suspending it");

	in.limiter_nominal = false; // turbo
	const EECycleRate::GovernorStatus turbo = EECycleRate::ResolveGovernorStatus(in, 0);
	EXPECT_TRUE(turbo.enabled);
	EXPECT_FALSE(turbo.eligible);
	EXPECT_FALSE(turbo.active);
	EXPECT_STREQ(turbo.eligible_reason, "the limiter is not at normal speed");

	in.limiter_nominal = true;
	in.dynamic_setting = false;
	const EECycleRate::GovernorStatus off = EECycleRate::ResolveGovernorStatus(in, 0);
	EXPECT_FALSE(off.enabled);
	EXPECT_TRUE(off.eligible);
	EXPECT_FALSE(off.active);
}

TEST(EECycleRateGovernorStatus, TheFloorFollowsTheConfiguredRateAndNeverPassesTheSelectorsEnd)
{
	Inputs in = Healthy();
	in.dynamic_setting = true;

	in.configured = 3;
	EXPECT_EQ(EECycleRate::ResolveGovernorStatus(in, 3).floor, 1);

	in.configured = -2;
	EXPECT_EQ(EECycleRate::ResolveGovernorStatus(in, -2).floor, -3);

	in.configured = -3;
	EXPECT_EQ(EECycleRate::ResolveGovernorStatus(in, -3).floor, -3);
}

TEST(EECycleRateEligibility, HardcoreModeSuspendsTheGovernor)
{
	Inputs in = Healthy();
	in.dynamic_setting = true;
	in.hardcore = true;

	Reasons why;
	const EECycleRateEligibility e = EECycleRate::ResolveEligibility(in, &why);

	EXPECT_FALSE(e.eligible);
	EXPECT_STREQ(why.eligible, "hardcore mode forbids underclocking");
}

TEST(EECycleRateEligibility, ANonzeroCycleSkipSuspendsTheGovernor)
{
	Inputs in = Healthy();
	in.dynamic_setting = true;
	in.ee_cycle_skip = 1;

	Reasons why;
	const EECycleRateEligibility e = EECycleRate::ResolveEligibility(in, &why);

	EXPECT_TRUE(e.enabled) << "the setting is still on; it is the moment that is wrong";
	EXPECT_FALSE(e.eligible);
	EXPECT_STREQ(why.eligible, "EE cycle skip is not zero");
}

TEST(EECycleRateEligibility, AnythingButTheNormalLimiterSuspendsTheGovernor)
{
	Inputs in = Healthy();
	in.dynamic_setting = true;
	in.limiter_nominal = false; // turbo, slow motion or unlimited

	EXPECT_FALSE(EECycleRate::ResolveEligibility(in).eligible);
}

TEST(EECycleRateEligibility, HostVSyncPacingSuspendsTheGovernor)
{
	Inputs in = Healthy();
	in.dynamic_setting = true;
	in.paced_by_host_vsync = true;

	Reasons why;
	EXPECT_FALSE(EECycleRate::ResolveEligibility(in, &why).eligible);
	EXPECT_STREQ(why.eligible, "pacing comes from host vsync, not the limiter");
}

TEST(EECycleRateEligibility, AGSDumpReplaySuspendsTheGovernor)
{
	Inputs in = Healthy();
	in.dynamic_setting = true;
	in.gs_dump_replay = true;

	EXPECT_FALSE(EECycleRate::ResolveEligibility(in).eligible);
}

TEST(EECycleRateEligibility, AFrameAdvanceSuspendsTheGovernor)
{
	Inputs in = Healthy();
	in.dynamic_setting = true;
	in.frame_advancing = true;

	EXPECT_FALSE(EECycleRate::ResolveEligibility(in).eligible);
}

TEST(EECycleRateEligibility, NoRunningVMSuspendsTheGovernor)
{
	Inputs in = Healthy();
	in.dynamic_setting = true;
	in.vm_running = false;

	Reasons why;
	EXPECT_FALSE(EECycleRate::ResolveEligibility(in, &why).eligible);
	EXPECT_STREQ(why.eligible, "no VM is running");
}

TEST(EECycleRateProvenance, ADatabaseCycleRateIsRecordedWhenItLands)
{
	GameDatabaseSchema::GameEntry entry;
	entry.speedHacks.emplace_back(SpeedHack::EECycleRate, -1);

	Pcsx2Config config;
	ASSERT_FALSE(config.GameDBSetEECycleRate);

	entry.applyGameFixes(config, true, {}, GameDatabaseSchema::ApplyMode::Hypothetical);

	EXPECT_EQ(config.Speedhacks.EECycleRate, -1);
	EXPECT_TRUE(config.GameDBSetEECycleRate);
}

// The flag has to follow the value. When the player has claimed the rate the database
// stands aside, so there is no database claim to record and the governor is free to act
// on the per-game dynamic key.
TEST(EECycleRateProvenance, AClaimedCycleRateLeavesNoDatabaseClaimBehind)
{
	GameDatabaseSchema::GameEntry entry;
	entry.speedHacks.emplace_back(SpeedHack::EECycleRate, -1);

	const PerGameOverrides ov = GameFile().Set("EmuCore/Speedhacks", "EECycleRate", 0).Overrides();

	Pcsx2Config config;
	config.Speedhacks.EECycleRate = 0;

	entry.applyGameFixes(config, true, ov, GameDatabaseSchema::ApplyMode::Hypothetical);

	EXPECT_EQ(config.Speedhacks.EECycleRate, 0);
	EXPECT_FALSE(config.GameDBSetEECycleRate);
}

TEST(EECycleRateProvenance, ADatabaseEntryWithoutACycleRateRecordsNothing)
{
	GameDatabaseSchema::GameEntry entry;
	entry.speedHacks.emplace_back(SpeedHack::MVUFlag, 0);

	Pcsx2Config config;
	config.Speedhacks.vuFlagHack = true;
	entry.applyGameFixes(config, true, {}, GameDatabaseSchema::ApplyMode::Hypothetical);

	EXPECT_FALSE(config.Speedhacks.vuFlagHack);
	EXPECT_FALSE(config.GameDBSetEECycleRate);
}

TEST(EECycleRateProvenance, TheDynamicKeyClaimsItselfAndNotTheRate)
{
	const PerGameOverrides ov = GameFile().Set("EmuCore/Speedhacks", "DynamicEECycleRate", true).Overrides();

	EXPECT_TRUE(ov.Has(SpeedHack::DynamicEECycleRate));
	EXPECT_FALSE(ov.Has(SpeedHack::EECycleRate)) << "opting in to the governor is not pinning a rate";
}

TEST(EECycleRateSettings, HardcoreModeForcesTheGovernorOffAlongWithTheUnderclock)
{
	Pcsx2Config::SpeedhackOptions hacks;
	hacks.DynamicEECycleRate = true;
	hacks.EECycleRate = -2;
	hacks.EECycleSkip = 2;

	hacks.ClampForHardcoreMode();

	EXPECT_FALSE(hacks.DynamicEECycleRate) << "the governor only ever underclocks, and does it unasked";
	EXPECT_EQ(hacks.EECycleRate, 0);
	EXPECT_EQ(hacks.EECycleSkip, 0);
}

TEST(EECycleRateSettings, HardcoreModeStillAllowsOverclocking)
{
	Pcsx2Config::SpeedhackOptions hacks;
	hacks.EECycleRate = 2;

	hacks.ClampForHardcoreMode();

	EXPECT_EQ(hacks.EECycleRate, 2);
}

// CheckForCPUConfigChanges() asks SpeedhackOptions::operator== before it discards the EE
// and microVU code caches. A trace file path changes no generated code, so it must not be
// part of that answer; otherwise switching the trace on recompiles everything and the
// trace's first windows measure the reset it caused.
TEST(EECycleRateSettings, ATracePathChangeIsNotACPUConfigChange)
{
	Pcsx2Config::SpeedhackOptions before;
	Pcsx2Config::SpeedhackOptions after = before;
	after.DynamicEECycleRateTrace = "/tmp/ee-cycle-rate.csv";

	EXPECT_TRUE(before == after);
}

TEST(EECycleRateSettings, TheGovernorSwitchItselfIsACPUConfigChange)
{
	Pcsx2Config::SpeedhackOptions before;
	Pcsx2Config::SpeedhackOptions after = before;
	after.DynamicEECycleRate = !before.DynamicEECycleRate;

	EXPECT_FALSE(before == after) << "turning the governor on changes what the effective selector may become";
}

TEST(EECycleRateSettings, TheGovernorIsOffInAStockConfiguration)
{
	const Pcsx2Config::SpeedhackOptions stock;

	EXPECT_FALSE(stock.DynamicEECycleRate);
	EXPECT_TRUE(stock.DynamicEECycleRateTrace.empty());
	EXPECT_FALSE(Pcsx2Config::SpeedhackOptions().DisableAll().DynamicEECycleRate);
}

TEST(EECycleRateSwitch, TurningTheGovernorOnOrOffKeepsTheCodeCaches)
{
	// Auto-tune's governor trial turns DynamicEECycleRate on and off. Each switch went through the full CPU settings
	// change, which throws away the EE, IOP and VU code: a 267 to 280 ms frame on the MQ65. No recompiled code reads the
	// setting. The EE charges and microVU0's cycle test are built from the effective rate and its window
	// [GetFloor(), GetConfigured()], neither of which the setting moves, and the governor changes the effective rate
	// itself while the game runs (EECycleRate::ApplyEffective).
	const Pcsx2Config before;
	Pcsx2Config after = before;
	after.Speedhacks.DynamicEECycleRate = !before.Speedhacks.DynamicEECycleRate;
	EXPECT_FALSE(VMManager::CpuChangeResetsCodeCaches(before, after));
	EXPECT_FALSE(VMManager::CpuChangeResetsCodeCaches(after, before));

	// With the IOP thread in the same apply: still no reset.
	Pcsx2Config both = after;
	both.Speedhacks.iopThread = !before.Speedhacks.iopThread;
	EXPECT_FALSE(VMManager::CpuChangeResetsCodeCaches(before, both));

	// The rate itself is baked into the code: a change of it still resets.
	Pcsx2Config rate = after;
	rate.Speedhacks.EECycleRate = static_cast<s8>(before.Speedhacks.EECycleRate - 1);
	EXPECT_TRUE(VMManager::CpuChangeResetsCodeCaches(before, rate));
}

TEST(EECycleRateSwitch, ChangingOnlyDynamicPacingKeepsTheCodeCaches)
{
	Pcsx2Config before;
	Pcsx2Config paced = before;
	paced.Speedhacks.DynamicPacing = true;
	EXPECT_FALSE(VMManager::CpuChangeResetsCodeCaches(before, paced));
	EXPECT_FALSE(VMManager::CpuChangeResetsCodeCaches(paced, before));
}

TEST(EECycleRateSwitch, ChangingOnlyTheGovernorSourceKeepsTheCodeCaches)
{
	Pcsx2Config saved;
	saved.Speedhacks.DynamicPacing = true;
	saved.Speedhacks.DynamicEECycleRate = true;
	Pcsx2Config manual = saved;
	manual.PerGameClaimsDynamicEECycleRate = true;
	EXPECT_FALSE(VMManager::CpuChangeResetsCodeCaches(saved, manual));
	EXPECT_FALSE(VMManager::CpuChangeResetsCodeCaches(manual, saved));
}
