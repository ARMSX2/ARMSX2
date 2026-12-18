// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Global settings < GameDB < per-game settings.
//
// The middle of that used to be the end of it: the database wrote into EmuConfig
// after the whole settings read, so a value the player set for one game was quietly
// replaced. What decides it now is whether the per-game file holds the key, since
// every settings screen deletes the key rather than writing a value for "use the
// global setting".
//
// That rule only holds while the key tables stay complete. A knob nobody mapped is a
// setting that silently goes back to being overridden, and it looks like nothing —
// no warning, no failure, just the old bug for that one setting. Hence the drift
// guards below, which are the real reason this file exists.

#include <gtest/gtest.h>

#include <cstdlib>

#include "AutoTune/AutoTuneApplier.h"
#include "Config.h"
#include "Counters.h"
#include "EECycleRate.h"
#include "EECycleRateSampler.h"
#include "Common.h"
#include "GS.h"
#include "GSPace.h"
#include "Gif.h"
#include "Gif_Unit.h"
#include "Host.h"
#include "Input/InputManager.h"
#include "LayeredSettingsInterface.h"
#include "Memory.h"
#include "Vif_Dma.h"
#include "R5900.h"
#include "R3000A.h"
#include "SaveState.h"
#include "SPU2/spu2.h"
#include "ps2/HwInternal.h"
#include "VUmicro.h"
#include "GameDatabase.h"
#include "IopThread/IopThreadMode.h"
#include "IopThread/IopThreadVm.h"
#include "PerGameOverrides.h"
#include "VMManager.h"

#include "common/MemorySettingsInterface.h"
#include "common/SettingsWrapper.h"

extern EE_intProcessStatus eeRunInterruptScan;

namespace
{

// Stands in for a per-game INI. Same class the reference configurations are built
// with, so values compare the way they will be stored.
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

	const MemorySettingsInterface& Get() const { return m_si; }
	PerGameOverrides Overrides() const { return ComputePerGameOverrides(m_si); }

private:
	MemorySettingsInterface m_si;
};

} // namespace

// ---------------------------------------------------------------- provenance

TEST(SettingsPrecedence, AnEmptyFileClaimsNothing)
{
	const PerGameOverrides ov = GameFile().Overrides();
	EXPECT_FALSE(ov.Any());
	EXPECT_EQ(ov.gs_fixes, 0u);
	EXPECT_EQ(ov.gs_hacks, 0u);
	EXPECT_EQ(ov.core, 0u);
	EXPECT_EQ(ov.speedhacks, 0u);
	EXPECT_TRUE(ov.gamefixes.none());
}

TEST(SettingsPrecedence, EveryGamefixKeyClaimsItsOwnFixAndNoOther)
{
	for (u32 i = GamefixId_FIRST; i < GamefixId_COUNT; i++)
	{
		const GamefixId id = static_cast<GamefixId>(i);
		const char* key = PerGameOverrideKeys::ForGamefix(id);
		ASSERT_NE(key, nullptr) << "gamefix " << i;

		GameFile file;
		file.Set("EmuCore/Gamefixes", key, false);
		const PerGameOverrides ov = file.Overrides();

		EXPECT_EQ(ov.gamefixes.count(), 1u) << key;
		EXPECT_TRUE(ov.Has(id)) << key;
		EXPECT_EQ(ov.core, 0u) << key;
		EXPECT_EQ(ov.speedhacks, 0u) << key;
	}
}

// mtvu and iopThread are weighed by the thread placement, where a game's own On or Off beats them and its Auto does
// not. No key claims them, so no screen offers to switch them off.
static bool IsThreadEntry(SpeedHack hack)
{
	return hack == SpeedHack::MTVU || hack == SpeedHack::IOPThread;
}

TEST(SettingsPrecedence, EverySpeedhackKeyClaimsItsOwnHackAndNoOther)
{
	for (u32 i = 0; i < static_cast<u32>(SpeedHack::MaxCount); i++)
	{
		const SpeedHack hack = static_cast<SpeedHack>(i);
		if (IsThreadEntry(hack))
			continue;
		const char* key = PerGameOverrideKeys::ForSpeedHack(hack);
		ASSERT_NE(key, nullptr) << "speedhack " << i;

		GameFile file;
		file.Set("EmuCore/Speedhacks", key, 1);
		const PerGameOverrides ov = file.Overrides();

		EXPECT_EQ(ov.speedhacks, 1u << i) << key;
		EXPECT_TRUE(ov.gamefixes.none()) << key;
		EXPECT_EQ(ov.core, 0u) << key;
	}
}

TEST(SettingsPrecedence, TheThreadChoicesClaimNoDatabaseEntry)
{
	for (const ThreadSetting choice : {ThreadSetting::Auto, ThreadSetting::On, ThreadSetting::Off})
	{
		GameFile file;
		file.Set("EmuCore/Speedhacks", "VU1ThreadChoice", static_cast<int>(choice));
		file.Set("EmuCore/Speedhacks", "IOPThreadChoice", static_cast<int>(choice));
		EXPECT_FALSE(file.Overrides().Any()) << static_cast<int>(choice);
	}
	EXPECT_EQ(PerGameOverrideKeys::ForSpeedHack(SpeedHack::MTVU), nullptr);
	EXPECT_EQ(PerGameOverrideKeys::ForSpeedHack(SpeedHack::IOPThread), nullptr);
	EXPECT_FALSE(PerGameOverrideKeys::ClaimsAGameDBSetting("EmuCore/Speedhacks", "VU1ThreadChoice"));
	EXPECT_FALSE(PerGameOverrideKeys::ClaimsAGameDBSetting("EmuCore/Speedhacks", "IOPThreadChoice"));
	for (const auto& [section, key] : PerGameOverrideKeys::AllClaimingKeys())
	{
		ASSERT_NE(key, nullptr) << section;
		EXPECT_STRNE(key, "VU1ThreadChoice");
		EXPECT_STRNE(key, "IOPThreadChoice");
	}
}

TEST(SettingsPrecedence, AnEntrysThreadSettingsAreNotListedAsClaimable)
{
	GameDatabaseSchema::GameEntry entry;
	entry.speedHacks.emplace_back(SpeedHack::MTVU, 0);
	entry.speedHacks.emplace_back(SpeedHack::IOPThread, 0);
	entry.speedHacks.emplace_back(SpeedHack::MVUFlag, 0);

	const std::vector<GameDatabaseSchema::GameEntry::ClaimableSetting> listed = entry.claimableSettings();
	ASSERT_EQ(listed.size(), 1u);
	EXPECT_EQ(listed[0].name, "mvuFlag");
}

// A clamp mode is one picker over three or four keys. The screens write and delete
// them together, so any one of them present has to claim the whole mode — otherwise
// the database rewrites the other bits and the player gets a mode they never chose.
TEST(SettingsPrecedence, AnyOneKeyOfAClampModeClaimsTheWholeMode)
{
	for (u32 i = 0; i < static_cast<u32>(CoreGameDBKnob::MaxCount); i++)
	{
		const CoreGameDBKnob knob = static_cast<CoreGameDBKnob>(i);
		const PerGameOverrideKeys::CoreKnobKeys keys = PerGameOverrideKeys::ForCoreKnob(knob);
		ASSERT_NE(keys.section, nullptr) << "knob " << i;
		ASSERT_GT(keys.count, 0u) << "knob " << i;

		for (u32 k = 0; k < keys.count; k++)
		{
			GameFile file;
			file.Set(keys.section, keys.keys[k], true);
			const PerGameOverrides ov = file.Overrides();

			EXPECT_EQ(ov.core, 1u << i) << keys.keys[k];
			EXPECT_TRUE(ov.gamefixes.none()) << keys.keys[k];
			EXPECT_EQ(ov.speedhacks, 0u) << keys.keys[k];
		}
	}
}

TEST(SettingsPrecedence, AGraphicsKeyClaimsItsFixAndItsLegacyHackBit)
{
	GameFile file;
	file.Set("EmuCore/GS", "UserHacks_align_sprite_X", true);
	const PerGameOverrides ov = file.Overrides();

	EXPECT_TRUE(ov.Has(GameDatabaseSchema::GSHWFixId::AlignSprite));
	// The narrower mask matters too: MaskUserHacks() strips an unclaimed hack before
	// the database is ever consulted, so without this bit the value is already gone.
	EXPECT_EQ(ov.gs_hacks, 1u << static_cast<u32>(GSUserHackOverride::AlignSprite));
}

// Mipmapping was never a "user hack", so it has no bit in the legacy mask. It still
// has to be claimable, because it is one of the settings people actually change.
TEST(SettingsPrecedence, ASettingThatWasNeverAUserHackIsStillClaimable)
{
	GameFile file;
	file.Set("EmuCore/GS", "hw_mipmap", false);
	const PerGameOverrides ov = file.Overrides();

	EXPECT_TRUE(ov.Has(GameDatabaseSchema::GSHWFixId::Mipmap));
	EXPECT_EQ(ov.gs_hacks, 0u);
}

// One control, two database fixes. The database clamps the blend level from both
// ends, so claiming the setting has to silence both or the player still gets moved.
TEST(SettingsPrecedence, TheBlendingSettingClaimsBothOfItsClamps)
{
	GameFile file;
	file.Set("EmuCore/GS", "accurate_blending_unit", 2);
	const PerGameOverrides ov = file.Overrides();

	EXPECT_TRUE(ov.Has(GameDatabaseSchema::GSHWFixId::MinimumBlendingLevel));
	EXPECT_TRUE(ov.Has(GameDatabaseSchema::GSHWFixId::MaximumBlendingLevel));
}

// ---------------------------------------------------------------- drift guards

TEST(SettingsPrecedenceDrift, EveryGamefixHasASettingsKey)
{
	for (u32 i = GamefixId_FIRST; i < GamefixId_COUNT; i++)
	{
		const char* key = PerGameOverrideKeys::ForGamefix(static_cast<GamefixId>(i));
		ASSERT_NE(key, nullptr) << "gamefix " << i << " has no settings key, so it can never be claimed";
		EXPECT_STRNE(key, "") << "gamefix " << i;
	}
}

TEST(SettingsPrecedenceDrift, EverySpeedhackButTheThreadEntriesHasASettingsKey)
{
	for (u32 i = 0; i < static_cast<u32>(SpeedHack::MaxCount); i++)
	{
		const SpeedHack hack = static_cast<SpeedHack>(i);
		const char* key = PerGameOverrideKeys::ForSpeedHack(hack);
		if (IsThreadEntry(hack))
			EXPECT_EQ(key, nullptr) << "speedhack " << i;
		else
			ASSERT_NE(key, nullptr) << "speedhack " << i << " has no settings key, so it can never be claimed";
	}
}

// The six exceptions are deliberate and are the whole list: three renderer routine
// selectors with no setting and no UI, and three that only raise a recommendation and
// write no config field. Anything else reaching this list is a setting that has gone
// back to being silently overridden.
TEST(SettingsPrecedenceDrift, OnlyTheSixUnsettableGraphicsFixesAndTheUnreadBackThreadLackAKey)
{
	using GSHWFixId = GameDatabaseSchema::GSHWFixId;
	static constexpr GSHWFixId kExpected[] = {
		// Not read at all: the thread placement turns the split on by measurement.
		GSHWFixId::BackThread,
		GSHWFixId::RecommendedBlendingLevel,
		GSHWFixId::RecommendedAccurateAlphaTest,
		GSHWFixId::RecommendedHWAA1,
		GSHWFixId::GetSkipCount,
		GSHWFixId::BeforeDraw,
		GSHWFixId::MoveHandler,
	};

	for (u32 i = 0; i < static_cast<u32>(GSHWFixId::Count); i++)
	{
		const GSHWFixId id = static_cast<GSHWFixId>(i);
		if (PerGameOverrideKeys::ForGSHWFix(id) != nullptr)
			continue;

		bool expected = false;
		for (const GSHWFixId allowed : kExpected)
			expected |= (allowed == id);

		EXPECT_TRUE(expected) << "GS hardware fix " << i << " has no settings key, so the player cannot claim it";
	}
}

TEST(SettingsPrecedenceDrift, EveryMappedKeyIsRecognisedAsAClaim)
{
	for (u32 i = GamefixId_FIRST; i < GamefixId_COUNT; i++)
	{
		EXPECT_TRUE(PerGameOverrideKeys::ClaimsAGameDBSetting(
			"EmuCore/Gamefixes", PerGameOverrideKeys::ForGamefix(static_cast<GamefixId>(i))))
			<< "gamefix " << i;
	}

	for (u32 i = 0; i < static_cast<u32>(SpeedHack::MaxCount); i++)
	{
		if (const char* key = PerGameOverrideKeys::ForSpeedHack(static_cast<SpeedHack>(i)))
			EXPECT_TRUE(PerGameOverrideKeys::ClaimsAGameDBSetting("EmuCore/Speedhacks", key)) << "speedhack " << i;
	}

	for (u32 i = 0; i < static_cast<u32>(CoreGameDBKnob::MaxCount); i++)
	{
		const PerGameOverrideKeys::CoreKnobKeys keys = PerGameOverrideKeys::ForCoreKnob(static_cast<CoreGameDBKnob>(i));
		for (u32 k = 0; k < keys.count; k++)
			EXPECT_TRUE(PerGameOverrideKeys::ClaimsAGameDBSetting(keys.section, keys.keys[k])) << keys.keys[k];
	}

	EXPECT_FALSE(PerGameOverrideKeys::ClaimsAGameDBSetting("EmuCore/GS", "Renderer"));
	EXPECT_FALSE(PerGameOverrideKeys::ClaimsAGameDBSetting("EmuCore", "EnableCheats"));
}

// ---------------------------------------------------------------- the apply side

TEST(SettingsPrecedenceApply, DynamicPacingIsPerGameAndResolvedBeforeTheElf)
{
	ASSERT_EQ(Pcsx2Config::SpeedhackOptions::ParseSpeedHackName("dynamicPacing"), SpeedHack::DynamicPacing);
	GameDatabaseSchema::GameEntry verified, ordinary;
	verified.speedHacks.emplace_back(SpeedHack::DynamicPacing, 1);
	MemorySettingsInterface file;
	Pcsx2Config config;
	EXPECT_FALSE(config.Speedhacks.DynamicPacing);

	// Reuse the config to catch a value left behind by a preceding game.
	const auto check = [&](const GameDatabaseSchema::GameEntry& game, bool expected) {
		config.Speedhacks.DynamicPacing = GameDatabase::ResolveDynamicPacing(&game, &file, true);
		EXPECT_EQ(config.Speedhacks.DynamicPacing, expected);
		game.applyGameFixes(config, true, ComputePerGameOverrides(file), GameDatabaseSchema::ApplyMode::Hypothetical);
		EXPECT_EQ(config.Speedhacks.DynamicPacing, expected);
	};

	check(verified, true);
	EXPECT_FALSE(GameDatabase::ResolveDynamicPacing(&verified, nullptr, false));
	file.SetBoolValue("EmuCore/Speedhacks", "DynamicPacing", false);
	check(verified, false);
	Pcsx2Config::ClearConfiguration(&file);
	check(verified, true);
	check(ordinary, false);
	file.SetBoolValue("EmuCore/Speedhacks", "DynamicPacing", true);
	check(ordinary, true);
	EXPECT_TRUE(GameDatabase::ResolveDynamicPacing(nullptr, &file, false));
	Pcsx2Config::ClearConfiguration(&file);
	check(ordinary, false);
	EXPECT_FALSE(GameDatabase::ResolveDynamicPacing(nullptr, nullptr, true));
}

TEST(SettingsPrecedenceApply, GlobalSettingsCannotTurnOnDynamicPacing)
{
	MemorySettingsInterface global, file;
	global.SetBoolValue("EmuCore/Speedhacks", "DynamicPacing", true);
	Pcsx2Config::CopyConfiguration(&file, global, std::string_view());
	EXPECT_FALSE(file.ContainsValue("EmuCore/Speedhacks", "DynamicPacing"));
}

#if defined(__linux__) && GTEST_HAS_DEATH_TEST && defined(PCSX2_RECOMPILER_TESTS)
static int CheckTurboHold()
{
	VMManager::Internal::SetStateForTests(VMState::Running);
	EmuConfig.EmulationSpeed.NominalScalar = EmuConfig.EmulationSpeed.TurboScalar = 1.0f;
	VMManager::Internal::SetLimiterForTests(LimiterModeType::Nominal, 1.0f);
	for (const HotkeyInfo* key : InputManager::GetHotkeyList())
	{
		if (std::string_view(key->name) != "HoldTurbo")
			continue;
		key->handler(1);
		if (VMManager::GetLimiterMode() != LimiterModeType::Turbo)
			return 1;
		key->handler(-1); // A longer chord took over.
		if (VMManager::GetLimiterMode() != LimiterModeType::Nominal)
			return 2;
		key->handler(1);
		VMManager::SetLimiterMode(LimiterModeType::Turbo);
		key->handler(0);
		if (VMManager::GetLimiterMode() != LimiterModeType::Turbo)
			return 3;
		VMManager::Internal::SetLimiterForTests(LimiterModeType::Unlimited, 0.0f);
		key->handler(1);
		key->handler(0);
		return VMManager::GetLimiterMode() == LimiterModeType::Unlimited ? 0 : 4;
	}
	return 5;
}

TEST(SettingsPrecedenceApply, TurboHoldHonorsCancellationAndNewerChoices)
{
	EXPECT_EXIT(std::_Exit(CheckTurboHold()), ::testing::ExitedWithCode(0), "");
}

static int CheckTurboBindings()
{
	MemorySettingsInterface base;
	LayeredSettingsInterface settings;
	settings.SetLayer(LayeredSettingsInterface::LAYER_BASE, &base);
	base.SetStringList("Hotkeys", "HoldTurbo", {"Pointer-0/Button3", "Pointer-0/Button4"});
	const auto reload = [&]() { InputManager::ReloadBindings(settings, settings, settings, false, false); };
	const auto press = [](u32 button, bool down) {
		InputManager::InvokeEvents(InputManager::MakePointerButtonKey(0, button), down ? 1.0f : 0.0f);
	};
	VMManager::Internal::SetStateForTests(VMState::Running);
	VMManager::Internal::SetLimiterForTests(LimiterModeType::Nominal, 1.0f);
	reload();
	press(3, true);
	press(4, true);
	press(3, false);
	if (VMManager::GetLimiterMode() != LimiterModeType::Turbo)
		return 1;
	reload();
	press(4, false);
	if (VMManager::GetLimiterMode() != LimiterModeType::Nominal)
		return 2;
	// Focus was lost before the first button's release arrived.
	press(3, true);
	VMManager::Internal::CancelTurboHold();
	press(4, true);
	if (VMManager::GetLimiterMode() != LimiterModeType::Turbo)
		return 3;
	press(4, false);
	if (VMManager::GetLimiterMode() != LimiterModeType::Nominal)
		return 4;
	press(3, false);
	press(3, true);
	base.DeleteValue("Hotkeys", "HoldTurbo");
	reload();
	return VMManager::GetLimiterMode() == LimiterModeType::Nominal ? 0 : 5;
}

TEST(SettingsPrecedenceApply, TurboHoldTracksOverlappingBindingsAndRemaps)
{
	EXPECT_EXIT(std::_Exit(CheckTurboBindings()), ::testing::ExitedWithCode(0), "");
}

TEST(SettingsPrecedenceApply, ReapplyingTurboPicksUpANewCeiling)
{
	EXPECT_EXIT({
		VMManager::Internal::SetLimiterForTests(LimiterModeType::Turbo, 2.0f);
		EmuConfig.EmulationSpeed.TurboScalar = 3.0f;
		VMManager::SetLimiterMode(LimiterModeType::Turbo);
		std::_Exit(VMManager::GetTargetSpeed() == 3.0f ? 0 : 1);
	}, ::testing::ExitedWithCode(0), "");
}

static int CheckFastForwardGraphics()
{
	VMManager::Internal::SetStateForTests(VMState::Initializing);
	auto& gs = EmuConfig.GS;
	gs.VsyncEnable = gs.DisableMailboxPresentation = true;
	gs.LsfgEnabled = gs.UserHacks_AlignSpriteX = true;
	gs.UpscaleMultiplier = 3.0f;
	const auto matches = [&](bool fast) {
		const auto options = VMManager::GetEffectiveGSOptions();
		return options.UpscaleMultiplier == (fast ? 1.0f : gs.UpscaleMultiplier) &&
			options.LsfgEnabled == !fast && options.UserHacks_AlignSpriteX &&
			VMManager::GetEffectiveVSyncMode() == (fast ? GSVSyncMode::Disabled : GSVSyncMode::FIFO);
	};
	VMManager::Internal::SetLimiterForTests(LimiterModeType::Unlimited, 0.0f); // Runner
	if (!matches(false))
		return 1;
	VMManager::Internal::SetLimiterForTests(LimiterModeType::Nominal, 0.0f, true); // Fast boot
	if (!matches(false))
		return 2;
	VMManager::Internal::SetLimiterForTests(LimiterModeType::Unlimited, 0.0f, true);
	if (!matches(true) || !VMManager::ShouldAllowPresentThrottle() || gs.UpscaleMultiplier != 3.0f)
		return 3;
	VMManager::Internal::SetStateForTests(VMState::Running);
	gs.UpscaleMultiplier = 1.5f;
	EmuConfig.EmulationSpeed.NominalScalar = EmuConfig.EmulationSpeed.TurboScalar = 2.0f;
	VMManager::SetLimiterMode(LimiterModeType::Turbo);
	if (!matches(true) || VMManager::GetTargetSpeed() != 2.0f)
		return 4;
	VMManager::SetLimiterMode(LimiterModeType::Nominal);
	if (!matches(false) || VMManager::GetTargetSpeed() != 2.0f)
		return 5;
	gs.UpscaleMultiplier = 0.5f;
	VMManager::SetLimiterMode(LimiterModeType::Turbo);
	if (!matches(true))
		return 6;
	EmuConfig.EmulationSpeed.TurboScalar = 1.0f;
	VMManager::UpdateTargetSpeed();
	return matches(false) && gs.UpscaleMultiplier == 0.5f ? 0 : 7;
}

TEST(SettingsPrecedenceApply, FastForwardUsesTemporaryGraphicsOnlyForExplicitFastModes)
{
	EXPECT_EXIT(std::_Exit(CheckFastForwardGraphics()), ::testing::ExitedWithCode(0), "");
}

TEST(SettingsPrecedenceApply, TurboSpeedEditsPreserveNormalVolume)
{
	EXPECT_EXIT({
		VMManager::Internal::SetLimiterForTests(LimiterModeType::Nominal, 1.0f);
		EmuConfig.SPU2.Backend = AudioBackend::Null;
		EmuConfig.SPU2.StandardVolume = 75;
		EmuConfig.SPU2.FastForwardVolume = 20;
		EmuConfig.EmulationSpeed.TurboScalar = 2.0f;
		// Create just the output stream, without booting the sound processor.
		Pcsx2Config old_config = EmuConfig;
		old_config.SPU2.DriverName = "old";
		SPU2::CheckForConfigChanges(old_config);
		VMManager::SetLimiterMode(LimiterModeType::Turbo);
		if (SPU2::GetOutputVolume() != 20)
			std::_Exit(1);
		VMManager::SetLimiterMode(LimiterModeType::Unlimited);
		VMManager::SetLimiterMode(LimiterModeType::Nominal);
		std::_Exit(SPU2::GetOutputVolume() == 75 ? 0 : 2);
	}, ::testing::ExitedWithCode(0), "");
}

// These tests replace the VM's settings layer and processor state in a child process.
static int CheckPacingGovernor(bool saved)
{
	VMManager::Internal::SetLimiterForTests(LimiterModeType::Nominal, 1.0f);
	VMManager::Internal::SetStateForTests(VMState::Running);
	MemorySettingsInterface game;
	{
		auto lock = Host::GetSettingsLock();
		Host::Internal::SetGameSettingsLayer(&game, lock);
	}
	constexpr const char* section = "EmuCore/Speedhacks";
	EmuConfig.Speedhacks.DynamicPacing = false;
	EmuConfig.Speedhacks.DynamicEECycleRate = saved;
	EmuConfig.PerGameClaimsDynamicEECycleRate = saved;
	GSPace::OnBoot();
	if (saved)
		AutoTune::Commit(game, AutoTuneLever::EeGovernor, 1, 0.12);
	if (!AutoTune::EeGovernorAvailable())
		return 1;
	game.SetBoolValue(section, "DynamicPacing", true);
	VMManager::ApplyDynamicPacing();
	if (AutoTune::EeGovernorAvailable() || AutoTune::EeGovernorEnabled())
		return 2;
	if (EmuConfig.Speedhacks.DynamicEECycleRate != saved || AutoTune::ReadChanges(game).size() != static_cast<size_t>(saved))
		return 3;
	game.SetBoolValue(section, "DynamicPacing", false);
	VMManager::ApplyDynamicPacing();
	if (!AutoTune::EeGovernorAvailable() || AutoTune::EeGovernorEnabled() != saved)
		return 4;
	if (saved)
	{
		game.SetBoolValue(section, "DynamicPacing", true);
		game.DeleteValue("AutoTune", "Change.0");
		VMManager::ApplyDynamicPacing();
		if (!EECycleRate::GetGovernorStatus().active)
			return 5;
		AutoTune::Commit(game, AutoTuneLever::EeGovernor, 1, 0.12);
		VMManager::ApplyDynamicPacing();
		if (EECycleRate::GetGovernorStatus().active)
			return 6;
	}
	return 0;
}

TEST(SettingsPrecedenceApply, DynamicPacingBlocksNewGovernorTrials)
{
	EXPECT_EXIT(std::_Exit(CheckPacingGovernor(false)), ::testing::ExitedWithCode(0), "");
}

TEST(SettingsPrecedenceApply, DynamicPacingHonorsOnlyManualGovernorOptIn)
{
	EXPECT_EXIT(std::_Exit(CheckPacingGovernor(true)), ::testing::ExitedWithCode(0), "");
}

static int CheckGovernorWindows()
{
	VMManager::Internal::SetLimiterForTests(LimiterModeType::Nominal, 1.0f);
	VMManager::Internal::SetStateForTests(VMState::Running);
	MemorySettingsInterface game;
	{
		auto lock = Host::GetSettingsLock();
		Host::Internal::SetGameSettingsLayer(&game, lock);
	}
	Cpu = &intCpu;
	CpuVU0 = &CpuIntVU0;
	EmuConfig.Speedhacks.DynamicPacing = false;
	EmuConfig.Speedhacks.DynamicEECycleRate = true;
	EmuConfig.PerGameClaimsDynamicEECycleRate = false;
	EmuConfig.Speedhacks.EECycleRate = 3;
	EECycleRate::SyncToConfigured();
	GSPace::OnBoot();
	EECycleRateSampler::OnVMStart();

	constexpr const char* section = "EmuCore/Speedhacks";
	game.SetBoolValue(section, "DynamicPacing", true);
	VMManager::ApplyDynamicPacing();
	if (AutoTune::EeGovernorEnabled() || EECycleRate::GetConfigured() != 3)
		return 1; // Inherited global.
	game.SetBoolValue(section, "DynamicEECycleRate", true);
	VMManager::ApplyDynamicPacing();

	auto check_reset = []() {
		EECycleRateSampler::LastWindow window;
		EECycleRateSampler::OnSegmentThrottled(1, 1, false, EECycleRateLateness::OnTime);
		EECycleRateSampler::OnSegmentThrottled(1, 10000000000ull, true, EECycleRateLateness::OnTime);
		if (!EECycleRateSampler::GetLastWindow(&window) || !EECycleRate::ApplyEffective(2, "test"))
			return false;
		VMManager::ApplyDynamicPacing();
		return EECycleRate::GetEffective() == 3 && !EECycleRateSampler::GetLastWindow(&window);
	};

	game.SetBoolValue(section, "DynamicPacing", false);
	if (!check_reset())
		return 2;
	game.SetBoolValue(section, "DynamicPacing", true);
	if (!check_reset())
		return 3;
	AutoTune::Commit(game, AutoTuneLever::EeGovernor, 1, 0.12);
	if (!check_reset() || AutoTune::EeGovernorEnabled())
		return 4;
	return 0;
}

TEST(SettingsPrecedenceApply, DynamicPacingRestoresTheGovernorRateAndClearsWindows)
{
	EXPECT_EXIT(std::_Exit(CheckGovernorWindows()), ::testing::ExitedWithCode(0), "");
}

static int CheckPacingRestarts()
{
	VMManager::Internal::SetLimiterForTests(LimiterModeType::Nominal, 1.0f);
	EmuConfig.Speedhacks.DynamicPacing = true;
	GSPace::OnBoot();
	if (!GSPace::PacingOn() || !GSPace::ChainSubmitEnabled())
		return 1;

	GSPace::OnStateLoaded();
	if (!GSPace::PacingOn() || !GSPace::ChainSubmitEnabled())
		return 2;

	EmuConfig.Speedhacks.DynamicPacing = false;
	GSPace::OnBoot();
	if (GSPace::PacingOn() || GSPace::ChainSubmitEnabled())
		return 3;

	GSPace::OnStateLoaded();
	return (!GSPace::PacingOn() && !GSPace::ChainSubmitEnabled()) ? 0 : 4;
}

static int CheckPacingDeadlines(bool timing_hack)
{
	VMManager::Internal::SetLimiterForTests(LimiterModeType::Nominal, 1.0f);
	VMManager::Internal::SetStateForTests(VMState::Paused);
	EmuConfig.Speedhacks.DynamicPacing = false;
	EmuConfig.Gamefixes.EETimingHack = timing_hack;
	GSPace::OnBoot();
	cpuRegs.cycle = 0x100001234ull;
	constexpr s32 poll = 153754;
	constexpr EE_EventType signals[] = {DMAC_VIF1, DMAC_GIF, DMAC_GIF_UNIT};
	auto queued = [](EE_EventType n, u32 delay) {
		return (cpuRegs.interrupt & (1u << n)) && cpuRegs.sCycle[n] == cpuRegs.cycle && cpuRegs.eCycle[n] == delay;
	};
	// Ordinary game events must keep the game's timing fix, even on these same channels.
	for (EE_EventType n : signals)
	{
		cpuRegs.nextEventCycle = cpuRegs.cycle + poll * 2;
		psxRegs.iopCycleEE = 500;
		CPU_INT(n, poll);
		if (!queued(n, timing_hack ? 8 : poll) || cpuRegs.nextEventCycle != cpuRegs.cycle + (timing_hack ? 8 : poll) ||
			psxRegs.iopCycleEE != (timing_hack ? 0 : 500))
			return 1;
		cpuClearInt(n);
	}
	EmuConfig.Speedhacks.DynamicPacing = true;
	GSPace::OnSettingsChanged();
	CPU_INT(DMAC_GIF, poll);
	if (!queued(DMAC_GIF, timing_hack ? 8 : poll))
		return 10;
	cpuClearInt(DMAC_GIF);
	psxRegs.iopCycleEE = 500;
	cpuRegs.nextEventCycle = cpuRegs.cycle + poll * 2;
	GSPace::SeedHoldsForTest();
	for (EE_EventType n : signals)
	{
		if (!queued(n, poll) || !(cpuRegs.dmastall & (1u << n)) || cpuRegs.nextEventCycle != cpuRegs.cycle + poll ||
			psxRegs.iopCycleEE != 500)
			return 2;
	}

	cpuRegs.cycle += poll;
	cpuRegs.nextEventCycle = cpuRegs.cycle + 73;
	for (EE_EventType n : signals)
	{
		cpuClearInt(n);
		const bool held = n == DMAC_VIF1 ? GSPace::HoldD1End() : n == DMAC_GIF ? GSPace::HoldD2End() : GSPace::FinishPoll();
		if (!held || !queued(n, poll) || !(cpuRegs.dmastall & (1u << n)) ||
			cpuRegs.nextEventCycle != cpuRegs.cycle + 73 || psxRegs.iopCycleEE != 500)
			return 3;
	}

	// Releasing one channel schedules FINISH behind it. An early poll must
	// preserve even the final 1-3 cycles without requesting a same-cycle scan.
	cpuRegs.nextEventCycle = cpuRegs.cycle + poll;
	GSPace::OnHeldChannelWrite(DMAC_VIF1, false);
	if (!queued(DMAC_GIF_UNIT, 120) || cpuRegs.nextEventCycle != cpuRegs.cycle + 120 || psxRegs.iopCycleEE != 500)
		return 4;
	const u64 due = cpuRegs.cycle + 120;
	eeRunInterruptScan = INT_RUNNING;
	for (s32 remaining : {64, 3, 2, 1})
	{
		cpuRegs.cycle = due - remaining;
		cpuRegs.nextEventCycle = due + 100;
		cpuClearInt(DMAC_GIF_UNIT);
		if (!GSPace::FinishPoll() || !queued(DMAC_GIF_UNIT, remaining) || cpuRegs.nextEventCycle != due ||
			eeRunInterruptScan != INT_RUNNING || psxRegs.iopCycleEE != (remaining <= 28 ? 0 : 500))
			return 5;
	}
	cpuRegs.cycle = due;
	cpuClearInt(DMAC_GIF_UNIT);
	if (GSPace::FinishPoll())
		return 6;
	CPU_INT(DMAC_VIF0, 2);
	if (eeRunInterruptScan != INT_REQ_LOOP || !queued(DMAC_VIF0, 0))
		return 7;
	eeRunInterruptScan = INT_NOT_RUNNING;
	cpuClearInt(DMAC_VIF0);

	GSPace::SeedHoldsForTest();
	cpuRegs.nextEventCycle = cpuRegs.cycle + poll;
	EmuConfig.Speedhacks.DynamicPacing = false;
	GSPace::OnSettingsChanged();
	if (!queued(DMAC_VIF1, 4) || !queued(DMAC_GIF, 4) || !queued(DMAC_GIF_UNIT, 120) ||
		cpuRegs.nextEventCycle != cpuRegs.cycle + 4 || GSPace::HeldSignalsForTest())
		return 8;
	gsWrite32(GS_CSR, 1u << 9);
	return (cpuRegs.interrupt & (1u << DMAC_GIF_UNIT)) ? 9 : 0;
}

TEST(SettingsPrecedenceApply, PacingPollsKeepTheirDeadlinesWithEeTimingHack)
{
	EXPECT_EXIT(std::_Exit(CheckPacingDeadlines(true)), ::testing::ExitedWithCode(0), "");
}

TEST(SettingsPrecedenceApply, PacingPollsKeepTheirDeadlinesWithoutEeTimingHack)
{
	EXPECT_EXIT(std::_Exit(CheckPacingDeadlines(false)), ::testing::ExitedWithCode(0), "");
}

static int CheckHeldQueue()
{
	VMManager::Internal::SetLimiterForTests(LimiterModeType::Nominal, 1.0f);
	VMManager::Internal::SetStateForTests(VMState::Paused);
	VMManager::UpdateTargetSpeed();
	EmuConfig.Speedhacks.DynamicPacing = true;
	EmuConfig.GS.VsyncQueueSize = 2;
	GSPace::OnBoot();
	GSPace::SeedHoldsForTest();
	if (!GSPace::PacingOn())
		return 1;
	EmuConfig.GS.VsyncQueueSize = 0;
	if (!GSPace::QueueStop(0))
		return 5;
	EmuConfig.GS.VsyncQueueSize = 2;
	for (int field = 1; field <= 8; field++)
	{
		GSPace::OnVSyncStart(cpuRegs.cycle);
		if (GSPace::QueueStop(field - 1))
			return 2;
	}
	GSPace::OnVSyncStart(cpuRegs.cycle);
	if (!GSPace::QueueStop(1) || !GSPace::QueueStop(8))
		return 3;
	return GSPace::HeldSignalsForTest() == 7 ? 0 : 4;
}

TEST(SettingsPrecedenceApply, HeldCompletionBoundsGraphicsQueue)
{
	EXPECT_EXIT(std::_Exit(CheckHeldQueue()), ::testing::ExitedWithCode(0), "");
}

static int CheckQueueAfterLastMark(int limit)
{
	VMManager::Internal::SetLimiterForTests(LimiterModeType::Nominal, 1.0f);
	EmuConfig.Speedhacks.DynamicPacing = true;
	EmuConfig.GS.VsyncQueueSize = limit;
	EmuConfig.Gamefixes.OPHFlagHack = false;
	GSPace::OnBoot();
	GSPace::SeedD2DelayForTest(true);
	GSPace::OnD2Start();
	cpuRegs.CP0.n.Status.val = 0x10401;
	u32 stat = 0;
	if (!GSPace::GifStatRead(0, &stat))
		return 1;

	// The worker retired the last mark but stopped consuming vsyncs.
	GSPace::GSOnMark(1);
	for (int queued = 0; queued < 8; ++queued)
	{
		GSPace::OnVSyncStart(cpuRegs.cycle);
		GSPace::OnLimiterDone();
		if (GSPace::QueueStop(queued))
			return 2;
	}
	GSPace::OnVSyncStart(cpuRegs.cycle);
	return GSPace::QueueStop(8) ? 0 : 3;
}

TEST(SettingsPrecedenceApply, RecentGraphicsActivityStillBoundsVsyncsAfterTheLastMark)
{
	for (int limit : {2, 3})
		EXPECT_EXIT(std::_Exit(CheckQueueAfterLastMark(limit)), ::testing::ExitedWithCode(0), "");
}

static int CheckExpiredMarkHistory()
{
	VMManager::Internal::SetLimiterForTests(LimiterModeType::Nominal, 1.0f);
	EmuConfig.Speedhacks.DynamicPacing = true;
	EmuConfig.GS.VsyncQueueSize = 2;
	GSPace::OnBoot();
	// The latest transfer has overwritten the oldest mark's slot.
	GSPace::SeedD2DelayForTest(true, 8193);
	GSPace::OnD2Start();
	u32 stat = 0;
	if (GSPace::GifStatRead(0, &stat) || !GSPace::QueueStop(1))
		return 1;
	GSPace::OnStateLoaded();
	return GSPace::QueueStop(1) ? 2 : 0;
}

TEST(SettingsPrecedenceApply, OverwrittenMarkHistoryStopsTheQueueWithoutFakingBusy)
{
	EXPECT_EXIT(std::_Exit(CheckExpiredMarkHistory()), ::testing::ExitedWithCode(0), "");
}

static int CheckOverlappingTransfers(bool graphics, bool vif_first)
{
	VMManager::Internal::SetLimiterForTests(LimiterModeType::Nominal, 1.0f);
	VMManager::Internal::SetStateForTests(VMState::Paused);
	VMManager::UpdateTargetSpeed();
	EmuConfig.Speedhacks.DynamicPacing = true;
	GSPace::OnBoot();
	GSPace::SeedD2DelayForTest(graphics);
	cpuRegs.CP0.n.Status.val = 0x10401;
	constexpr u32 bit = 1u << DMAC_GIF;
	psHu32(DMAC_STAT) = bit << 16;
	gifRegs.stat.M3P = 1;
	gifch.chcr.STR = true;
	gifch.qwc = 33;
	gif.gspath3done = false;
	GSPace::OnD2Start();
	if (vif_first)
	{
		vif1ch.chcr.STR = true;
		GSPace::OnD1Start();
		if (!gifch.chcr.STR || gifch.qwc != 33 || (psHu32(DMAC_STAT) & bit))
			return 1;
	}

	// The transfer has now reached its ordinary interrupt handler.
	gifch.qwc = 0;
	gif.gspath3done = true;
	gifInterrupt();
	if (!vif_first)
	{
		// With no competing VIF1 work, the ordinary hold must still apply.
		if (!gifch.chcr.STR || !(cpuRegs.interrupt & bit) || !(cpuRegs.dmastall & bit) ||
			GSPace::HeldSignalsForTest() != 2 || (psHu32(DMAC_STAT) & bit))
			return 2;
		vif1ch.chcr.STR = true;
		GSPace::OnD1Start();
	}
	if (gifch.chcr.STR || !(psHu32(DMAC_STAT) & bit) || GSPace::HeldSignalsForTest())
		return 3;
	if (((cpuRegs.interrupt | cpuRegs.dmastall) & bit) || !vif1ch.chcr.STR || !gifRegs.stat.M3P)
		return 4;
	psHu32(DMAC_STAT) = 0;
	gifInterrupt();
	return (psHu32(DMAC_STAT) & bit) ? 5 : 0;
}

TEST(SettingsPrecedenceApply, GifCompletionDuringVif1BypassesProcessorDelay)
{
	EXPECT_EXIT(std::_Exit(CheckOverlappingTransfers(false, true)), ::testing::ExitedWithCode(0), "");
}

TEST(SettingsPrecedenceApply, GifCompletionDuringVif1BypassesGraphicsDelay)
{
	EXPECT_EXIT(std::_Exit(CheckOverlappingTransfers(true, true)), ::testing::ExitedWithCode(0), "");
}

TEST(SettingsPrecedenceApply, StartingVif1ReleasesDelayedGifCompletion)
{
	EXPECT_EXIT(std::_Exit(CheckOverlappingTransfers(false, false)), ::testing::ExitedWithCode(0), "");
	EXPECT_EXIT(std::_Exit(CheckOverlappingTransfers(true, false)), ::testing::ExitedWithCode(0), "");
}

static int CheckLivePacing()
{
	VMManager::Internal::SetLimiterForTests(LimiterModeType::Nominal, 1.0f);
	VMManager::Internal::SetStateForTests(VMState::Paused);
	MemorySettingsInterface game;
	{
		auto lock = Host::GetSettingsLock();
		Host::Internal::SetGameSettingsLayer(&game, lock);
	}
	EmuConfig.Speedhacks.DynamicPacing = false;
	GSPace::OnBoot();
	game.SetBoolValue("EmuCore/Speedhacks", "DynamicPacing", true);
	VMManager::ApplyDynamicPacing();
	if (!GSPace::ChainSubmitEnabled() || !GSPace::PacingOn())
		return 1;

	// Both channels have reached their final poll. FINISH shares the mark.
	vif1.done = true;
	gif.gspath3done = true;
	vif1ch.chcr.STR = true;
	gifch.chcr.STR = true;
	GSIMR.FINISHMSK = true;
	CSRreg.FINISH = false;
	psHu32(DMAC_STAT) = 0;
	GSPace::SeedHoldsForTest();
	GSPace::OnSettingsChanged();
	if (GSPace::HeldSignalsForTest() != 7)
		return 2;
	game.SetBoolValue("EmuCore/Speedhacks", "DynamicPacing", false);
	VMManager::ApplyDynamicPacing();
	if (GSPace::PacingOn() || GSPace::ChainSubmitEnabled() || GSPace::HeldSignalsForTest())
		return 3;
	const u32 events = (1u << DMAC_VIF1) | (1u << DMAC_GIF) | (1u << DMAC_GIF_UNIT);
	if ((cpuRegs.interrupt & events) != events || (cpuRegs.dmastall & events) || !gifUnit.gsFINISH.gsFINISHPending)
		return 4;
	const u32 channels = (1u << DMAC_VIF1) | (1u << DMAC_GIF);
	if ((psHu32(DMAC_STAT) & channels) || CSRreg.FINISH ||
		cpuRegs.eCycle[DMAC_VIF1] >= cpuRegs.eCycle[DMAC_GIF_UNIT] ||
		cpuRegs.eCycle[DMAC_GIF] >= cpuRegs.eCycle[DMAC_GIF_UNIT])
		return 5;

	// Dispatch like TESTINT, which consumes the event before calling the handler.
	cpuRegs.interrupt &= ~(1u << DMAC_VIF1);
	vif1Interrupt();
	cpuRegs.interrupt &= ~(1u << DMAC_GIF);
	gifInterrupt();
	if ((psHu32(DMAC_STAT) & channels) != channels || vif1ch.chcr.STR || gifch.chcr.STR || CSRreg.FINISH)
		return 10;
	// The guest can acknowledge a previous FINISH between release and delivery.
	gsWrite32(GS_CSR, 2);
	cpuClearInt(DMAC_GIF_UNIT);
	Gif_FinishIRQEvent();
	if (!CSRreg.FINISH || gifUnit.gsFINISH.gsFINISHPending || (cpuRegs.interrupt & events))
		return 11;
	CSRreg.FINISH = false;
	psHu32(DMAC_STAT) = 0;
	VMManager::ApplyDynamicPacing();
	Gif_FinishIRQEvent();
	if (CSRreg.FINISH || psHu32(DMAC_STAT) || (cpuRegs.interrupt & events))
		return 12;
	GSPace::OnStateLoaded();
	if (GSPace::ChainSubmitEnabled())
		return 6;

	VMManager::Internal::SetLimiterForTests(LimiterModeType::Turbo, 2.0f);
	game.SetBoolValue("EmuCore/Speedhacks", "DynamicPacing", true);
	VMManager::ApplyDynamicPacing();
	if (VMManager::GetLimiterMode() != LimiterModeType::Turbo || GSPace::ChainSubmitEnabled() || GSPace::PacingOn())
		return 7;
	GSPace::OnStateLoaded();
	if (GSPace::ChainSubmitEnabled() || GSPace::PacingOn())
		return 13;
	VMManager::Internal::SetLimiterForTests(LimiterModeType::Nominal, 1.0f);
	GSPace::OnStateLoaded();
	if (!GSPace::ChainSubmitEnabled())
		return 8;
	game.DeleteValue("EmuCore/Speedhacks", "DynamicPacing");
	VMManager::ApplyDynamicPacing();
	return (!GSPace::ChainSubmitEnabled() && VMManager::GetState() == VMState::Paused) ? 0 : 9;
}

enum class HeldFinishCase { Load, ResetGs, ResetGif, ResetAfterRelease };

static int CheckHeldFinish(HeldFinishCase action)
{
	VMManager::Internal::SetLimiterForTests(LimiterModeType::Nominal, 1.0f);
	VMManager::Internal::SetStateForTests(VMState::Paused);
	EmuConfig.Speedhacks.DynamicPacing = true;
	GSPace::OnBoot();
	CSRreg.Reset();
	GSIMR.reset();
	gsWrite32(GS_IMR, 0);
	psHu32(INTC_STAT) = 0;
	psHu32(INTC_MASK) = 0;
	GSPace::SeedHoldsForTest();
	if (!gifUnit.gsFINISH.gsFINISHPending || GSPace::HeldSignalsForTest() != 7)
		return 1;

	const bool reset = action != HeldFinishCase::Load;
	if (action == HeldFinishCase::ResetAfterRelease)
	{
		EmuConfig.Speedhacks.DynamicPacing = false;
		GSPace::OnSettingsChanged();
		if (!(cpuRegs.interrupt & (1u << DMAC_GIF_UNIT)) || !gifUnit.gsFINISH.gsFINISHPending)
			return 10;
	}
	if (action == HeldFinishCase::ResetGs || action == HeldFinishCase::ResetAfterRelease)
		gsWrite32(GS_CSR, 1u << 9);
	else if (action == HeldFinishCase::ResetGif)
		hwWrite32<3>(GIF_CTRL, 1);
	else
	{
		gsWrite32(GS_CSR, 2);
		// Round-trip the queued event, status and pending latch while held.
		SaveStateBase::VmStateBuffer buffer;
		memSavingState save(buffer);
		save.Freeze(cpuRegs);
		save.Freeze(gifUnit.gsFINISH);
		if (!save.gsFreeze())
			return 2;
		cpuClearInt(DMAC_GIF_UNIT);
		gifUnit.gsFINISH.Reset();
		GSIMR.reset();
		memLoadingState load(buffer);
		load.Freeze(cpuRegs);
		load.Freeze(gifUnit.gsFINISH);
		if (!load.gsFreeze())
			return 3;
		GSPace::OnStateLoaded();
		if (!(cpuRegs.interrupt & (1u << DMAC_GIF_UNIT)))
			return 4;
	}

	if (reset && ((cpuRegs.interrupt | cpuRegs.dmastall) & (1u << DMAC_GIF_UNIT)))
		return 9;
	EmuConfig.Speedhacks.DynamicPacing = false;
	GSPace::OnSettingsChanged();
	if (action == HeldFinishCase::ResetAfterRelease)
	{
		// A new FINISH must wait for GIF drain, free of the old poll.
		if (gifUnit.gsFINISH.gsFINISHPending)
			return 12;
		gsWrite32(GS_IMR, 0);
		alignas(16) u8 packet[16] = {};
		packet[8] = GIF_A_D_REG_FINISH;
		Gif_HandlerAD(packet);
		if ((cpuRegs.interrupt & (1u << DMAC_GIF_UNIT)) || CSRreg.FINISH)
			return 13;
	}
	const bool expect_delivery = !reset || action == HeldFinishCase::ResetAfterRelease;
	if (gifUnit.gsFINISH.gsFINISHPending != expect_delivery || CSRreg.FINISH || GSPace::HeldSignalsForTest())
		return 5;

	constexpr u32 gs = 1u << INTC_GS;
	cpuClearInt(DMAC_GIF_UNIT);
	Gif_FinishIRQEvent();
	if (gifUnit.gsFINISH.gsFINISHPending || CSRreg.FINISH != expect_delivery ||
		((psHu32(INTC_STAT) & gs) != 0) != expect_delivery)
		return 6;
	psHu32(INTC_STAT) = 0;
	Gif_FinishIRQEvent();
	if (psHu32(INTC_STAT) & gs)
		return 7;
	gsWrite32(GS_CSR, 2);
	Gif_FinishIRQEvent();
	return (CSRreg.FINISH || (psHu32(INTC_STAT) & gs)) ? 8 : 0;
}

TEST(SettingsPrecedenceApply, HeldFinishSurvivesAcknowledgementAndStateLoad)
{
	EXPECT_EXIT(std::_Exit(CheckHeldFinish(HeldFinishCase::Load)), ::testing::ExitedWithCode(0), "");
}

TEST(SettingsPrecedenceApply, DisablingPacingAfterGsResetDoesNotReviveFinish)
{
	EXPECT_EXIT(std::_Exit(CheckHeldFinish(HeldFinishCase::ResetGs)), ::testing::ExitedWithCode(0), "");
}

TEST(SettingsPrecedenceApply, DisablingPacingAfterGifResetDoesNotReviveFinish)
{
	EXPECT_EXIT(std::_Exit(CheckHeldFinish(HeldFinishCase::ResetGif)), ::testing::ExitedWithCode(0), "");
}

TEST(SettingsPrecedenceApply, ResetAfterDisablingPacingCancelsOnlyTheOldPoll)
{
	EXPECT_EXIT(std::_Exit(CheckHeldFinish(HeldFinishCase::ResetAfterRelease)), ::testing::ExitedWithCode(0), "");
}

TEST(SettingsPrecedenceApply, DynamicPacingChangesWithoutRestart)
{
	EXPECT_EXIT(std::_Exit(CheckLivePacing()), ::testing::ExitedWithCode(0), "");
}

TEST(SettingsPrecedenceApply, DynamicPacingReadsTheNewGameOnBoot)
{
	EXPECT_EXIT(std::_Exit(CheckPacingRestarts()), ::testing::ExitedWithCode(0), "");
}

static int CheckReplacedSchedule(bool loaded)
{
	VMManager::Internal::SetLimiterForTests(LimiterModeType::Nominal, 1.0f);
	VMManager::Internal::SetStateForTests(loaded ? VMState::Paused : VMState::Resetting);
	EmuConfig.Speedhacks.DynamicPacing = true;
	GSPace::OnBoot();
	GSPace::SeedHoldsForTest();
	if (GSPace::HeldSignalsForTest() != 7)
		return 1;

	// A reset starts empty. A loaded state can already have its own DMA
	// events and deadlines. Neither belongs to the old holds.
	constexpr u32 mask = (1u << DMAC_VIF1) | (1u << DMAC_GIF) | (1u << DMAC_GIF_UNIT);
	const u32 events = loaded ? mask : 0;
	cpuRegs.interrupt = cpuRegs.dmastall = events;
	for (const auto sig : {DMAC_VIF1, DMAC_GIF, DMAC_GIF_UNIT})
	{
		cpuRegs.sCycle[sig] = 0;
		cpuRegs.eCycle[sig] = loaded ? 5000 + sig : 0;
	}

	// Force the timing callback to stand aside, as when a new video mode
	// brings the game within the range of host refresh synchronization.
	VMManager::SetPacedByFrontend(true);
	ResetVSyncRate();
	if (loaded)
		GSPace::OnStateLoaded();
	else
		GSPace::OnBoot();

	if ((cpuRegs.interrupt & mask) != events)
		return 2;
	if ((cpuRegs.dmastall & mask) != events)
		return 3;
	for (const auto sig : {DMAC_VIF1, DMAC_GIF, DMAC_GIF_UNIT})
	{
		if (cpuRegs.sCycle[sig] != 0 || cpuRegs.eCycle[sig] != (loaded ? 5000 + sig : 0))
			return 4;
	}
	return !GSPace::PacingOn() && !GSPace::HeldSignalsForTest() ? 0 : 5;
}

TEST(SettingsPrecedenceApply, TimingChangeOnLoadPreservesRestoredEvents)
{
	EXPECT_EXIT(std::_Exit(CheckReplacedSchedule(true)), ::testing::ExitedWithCode(0), "");
}

TEST(SettingsPrecedenceApply, TimingChangeOnResetLeavesChannelsIdle)
{
	EXPECT_EXIT(std::_Exit(CheckReplacedSchedule(false)), ::testing::ExitedWithCode(0), "");
}

static int CheckLiveVideoReset()
{
	VMManager::Internal::SetLimiterForTests(LimiterModeType::Nominal, 1.0f);
	VMManager::Internal::SetStateForTests(VMState::Paused);
	EmuConfig.Speedhacks.DynamicPacing = true;
	GSPace::OnBoot();
	GSPace::SeedHoldsForTest();
	const u32 d1 = cpuRegs.eCycle[DMAC_VIF1];
	const u32 d2 = cpuRegs.eCycle[DMAC_GIF];
	gsSetVideoMode(GS_VideoMode::PAL);
	if (GSPace::HeldSignalsForTest() != 7)
		return 1;

	// CSR.RESET cancels FINISH, but the live DMA channel polls survive.
	gsWrite32(GS_CSR, 1u << 9);
	constexpr u32 channels = (1u << DMAC_VIF1) | (1u << DMAC_GIF);
	if (GSPace::HeldSignalsForTest() != 3 || (cpuRegs.interrupt & cpuRegs.dmastall & channels) != channels)
		return 2;
	return cpuRegs.eCycle[DMAC_VIF1] == d1 && cpuRegs.eCycle[DMAC_GIF] == d2 ? 0 : 3;
}

TEST(SettingsPrecedenceApply, LiveVideoChangeAndGsResetKeepChannelPolls)
{
	EXPECT_EXIT(std::_Exit(CheckLiveVideoReset()), ::testing::ExitedWithCode(0), "");
}

static int CheckPacingLimiter()
{
	VMManager::Internal::SetLimiterForTests(LimiterModeType::Nominal, 1.0f);
	EmuConfig.Speedhacks.DynamicPacing = true;
	GSPace::OnBoot();
	GSPace::SeedHoldsForTest();
	VMManager::SetPacedByFrontend(true);
	GSPace::OnVSyncStart(cpuRegs.cycle);
	if (!GSPace::Active() || GSPace::PacingOn() || GSPace::ChainSubmitEnabled() || GSPace::HeldSignalsForTest())
		return 1;
	const u32 events = (1u << DMAC_VIF1) | (1u << DMAC_GIF) | (1u << DMAC_GIF_UNIT);
	if ((cpuRegs.interrupt & events) != events || (cpuRegs.dmastall & events))
		return 2;
	VMManager::SetPacedByFrontend(false);
	for (float speed : {0.0f, 0.5f, 1.5f})
	{
		VMManager::Internal::SetLimiterForTests(LimiterModeType::Nominal, speed);
		GSPace::OnVSyncStart(cpuRegs.cycle);
		if (GSPace::PacingOn())
			return 3;
	}
	VMManager::Internal::SetLimiterForTests(LimiterModeType::Nominal, 1.0f);
	GSPace::OnVSyncStart(cpuRegs.cycle);
	return GSPace::PacingOn() && GSPace::ChainSubmitEnabled() && !GSPace::HeldSignalsForTest() ? 0 : 4;
}

TEST(SettingsPrecedenceApply, PacingRequiresTheNominalGuestLimiter)
{
	EXPECT_EXIT(std::_Exit(CheckPacingLimiter()), ::testing::ExitedWithCode(0), "");
}
#endif

TEST(SettingsPrecedenceApply, AnUnclaimedCoreKnobStillTakesTheDatabaseValue)
{
	GameDatabaseSchema::GameEntry entry;
	entry.eeClampMode = static_cast<GameDatabaseSchema::ClampMode>(3);
	entry.gameFixes.push_back(Fix_EETiming);
	entry.speedHacks.emplace_back(SpeedHack::MVUFlag, 0);

	Pcsx2Config config;
	config.Cpu.Recompiler.SetEEClampMode(1);
	config.Gamefixes.Set(Fix_EETiming, false);
	config.Speedhacks.vuFlagHack = true;

	entry.applyGameFixes(config, true, {}, GameDatabaseSchema::ApplyMode::Hypothetical);

	EXPECT_EQ(config.Cpu.Recompiler.GetEEClampMode(), 3u);
	EXPECT_TRUE(config.Gamefixes.Get(Fix_EETiming));
	EXPECT_FALSE(config.Speedhacks.vuFlagHack);
}

TEST(SettingsPrecedenceApply, AClaimedCoreKnobKeepsThePlayersValue)
{
	GameDatabaseSchema::GameEntry entry;
	entry.eeClampMode = static_cast<GameDatabaseSchema::ClampMode>(3);
	entry.gameFixes.push_back(Fix_EETiming);
	entry.speedHacks.emplace_back(SpeedHack::MVUFlag, 0);

	const PerGameOverrides ov = GameFile()
									.Set("EmuCore/CPU/Recompiler", "fpuFullMode", false)
									.Set("EmuCore/Gamefixes", "EETimingHack", false)
									.Set("EmuCore/Speedhacks", "vuFlagHack", true)
									.Overrides();

	Pcsx2Config config;
	config.Cpu.Recompiler.SetEEClampMode(1);
	config.Gamefixes.Set(Fix_EETiming, false);
	config.Speedhacks.vuFlagHack = true;

	entry.applyGameFixes(config, true, ov, GameDatabaseSchema::ApplyMode::Hypothetical);

	EXPECT_EQ(config.Cpu.Recompiler.GetEEClampMode(), 1u);
	EXPECT_FALSE(config.Gamefixes.Get(Fix_EETiming));
	EXPECT_TRUE(config.Speedhacks.vuFlagHack);
}

// Claiming one setting must not cost the game every other fix it had. That was the
// whole failing of the two all-or-nothing switches this replaces.
TEST(SettingsPrecedenceApply, ClaimingOneKnobLeavesTheRestOfTheEntryAlone)
{
	GameDatabaseSchema::GameEntry entry;
	entry.eeClampMode = static_cast<GameDatabaseSchema::ClampMode>(3);
	entry.vu1ClampMode = static_cast<GameDatabaseSchema::ClampMode>(2);
	entry.gameFixes.push_back(Fix_EETiming);

	const PerGameOverrides ov = GameFile().Set("EmuCore/CPU/Recompiler", "fpuOverflow", true).Overrides();

	Pcsx2Config config;
	config.Cpu.Recompiler.SetEEClampMode(1);
	config.Cpu.Recompiler.vu1Overflow = false;
	config.Cpu.Recompiler.vu1ExtraOverflow = false;
	config.Cpu.Recompiler.vu1SignOverflow = false;
	config.Gamefixes.Set(Fix_EETiming, false);

	entry.applyGameFixes(config, true, ov, GameDatabaseSchema::ApplyMode::Hypothetical);

	EXPECT_EQ(config.Cpu.Recompiler.GetEEClampMode(), 1u) << "the claimed one";
	EXPECT_TRUE(config.Cpu.Recompiler.vu1Overflow) << "an unclaimed one";
	EXPECT_TRUE(config.Cpu.Recompiler.vu1ExtraOverflow) << "an unclaimed one";
	EXPECT_TRUE(config.Gamefixes.Get(Fix_EETiming)) << "an unclaimed one";
}

TEST(SettingsPrecedenceApply, AClaimedGraphicsFixKeepsThePlayersValue)
{
	GameDatabaseSchema::GameEntry entry;
	entry.gsHWFixes.emplace_back(GameDatabaseSchema::GSHWFixId::Mipmap, 1);
	entry.gsHWFixes.emplace_back(GameDatabaseSchema::GSHWFixId::TextureInsideRT, 1);

	Pcsx2Config::GSOptions gs;
	gs.HWMipmap = false;
	gs.UserHacks_TextureInsideRt = GSTextureInRtMode::Disabled;

	const PerGameOverrides ov = GameFile().Set("EmuCore/GS", "hw_mipmap", false).Overrides();
	entry.applyGSHardwareFixes(gs, ov, GameDatabaseSchema::ApplyMode::Hypothetical);

	EXPECT_FALSE(gs.HWMipmap) << "claimed, so the database stands aside";
	EXPECT_EQ(gs.UserHacks_TextureInsideRt, GSTextureInRtMode::InsideTargets) << "unclaimed, so it still applies";
}

// backThread is not read: the thread placement turns the split on by measurement. An entry turns nothing on or off.
TEST(SettingsPrecedenceApply, TheDatabasesBackThreadTurnsNothingOn)
{
	GameDatabaseSchema::GameEntry entry;
	entry.gsHWFixes.emplace_back(GameDatabaseSchema::GSHWFixId::BackThread, 1);

	Pcsx2Config::GSOptions gs;
	gs.BackThread = false;
	entry.applyGSHardwareFixes(gs, {}, GameDatabaseSchema::ApplyMode::Hypothetical);
	EXPECT_FALSE(gs.BackThread);
	EXPECT_TRUE(GameDatabaseSchema::GameEntry::configMatchesHWFix(gs, GameDatabaseSchema::GSHWFixId::BackThread, 1))
		<< "it sets nothing, so a player's setting overrides nothing";
}

TEST(SettingsPrecedenceApply, TheDatabaseNeverTurnsAPlayersBackThreadOff)
{
	GameDatabaseSchema::GameEntry entry;
	entry.gsHWFixes.emplace_back(GameDatabaseSchema::GSHWFixId::BackThread, 0);

	Pcsx2Config::GSOptions gs;
	gs.BackThread = true;
	entry.applyGSHardwareFixes(gs, {}, GameDatabaseSchema::ApplyMode::Hypothetical);
	EXPECT_TRUE(gs.BackThread);
}

// mtvu and iopThread belong to the thread placement (Placement::DecideThread weighs them against the player's choice), so
// the database's apply leaves both threads alone and still applies the entry's other speed hacks.
TEST(SettingsPrecedenceApply, TheDatabasesThreadEntriesAreLeftToThePlacementAndTheOtherSpeedHacksApply)
{
	for (const int value : {0, 1})
	{
		GameDatabaseSchema::GameEntry entry;
		entry.speedHacks.emplace_back(SpeedHack::MVUFlag, 0);
		entry.speedHacks.emplace_back(SpeedHack::IOPThread, value);
		entry.speedHacks.emplace_back(SpeedHack::MTVU, value);

		for (const bool before : {false, true})
		{
			Pcsx2Config config;
			config.Speedhacks.iopThread = before;
			config.Speedhacks.vuThread = before;
			config.Speedhacks.vuFlagHack = true;
			entry.applyGameFixes(config, true, {}, GameDatabaseSchema::ApplyMode::Hypothetical);

			EXPECT_EQ(config.Speedhacks.iopThread, before) << "entry " << value;
			EXPECT_EQ(config.Speedhacks.vuThread, before) << "entry " << value;
			EXPECT_FALSE(config.Speedhacks.vuFlagHack) << "the entry's other speed hack still applies";
		}
	}
}

// ---------------------------------------------------------------- the copy filter

namespace
{

// Everything CopyConfiguration would write, as key counts per section.
size_t CountKeys(const MemorySettingsInterface& si, const char* section)
{
	return si.GetKeyValueList(section).size();
}

} // namespace

TEST(SettingsCopyFilter, CopyingAnUntouchedConfigurationWritesNothing)
{
	MemorySettingsInterface source;
	{
		Pcsx2Config defaults;
		SettingsSaveWrapper wrapper(source);
		defaults.LoadSaveCore(wrapper);
	}

	MemorySettingsInterface dest;
	Pcsx2Config::CopyConfiguration(&dest, source, std::string_view());

	EXPECT_EQ(CountKeys(dest, "EmuCore/GS"), 0u);
	EXPECT_EQ(CountKeys(dest, "EmuCore/Gamefixes"), 0u);
	EXPECT_EQ(CountKeys(dest, "EmuCore/Speedhacks"), 0u);
	EXPECT_EQ(CountKeys(dest, "EmuCore/CPU/Recompiler"), 0u);
	EXPECT_TRUE(dest.IsEmpty()) << "a copy of stock settings is not a set of decisions";
}

// The other half of the filter, and the one that keeps the copy button from
// suppressing fixes: a value the database is going to set anyway is not a decision,
// so writing it down would only create a claim against the fix it agrees with.
//
// Driven through the wrapper rather than CopyConfiguration because building the real
// second reference means loading the game database off disk, which a unit test has no
// business doing. The reference here is what a database entry would have produced.
TEST(SettingsCopyFilter, AValueTheDatabaseWouldSetAnywayIsNotWritten)
{
	MemorySettingsInterface defaults_si;
	{
		Pcsx2Config defaults;
		SettingsSaveWrapper wrapper(defaults_si);
		defaults.LoadSaveCore(wrapper);
	}

	MemorySettingsInterface database_si;
	{
		// Stands in for a game whose entry carries `gameFixes: [EETiming]`.
		Pcsx2Config database;
		database.Gamefixes.Set(Fix_EETiming, true);
		SettingsSaveWrapper wrapper(database_si);
		database.LoadSaveCore(wrapper);
	}

	// The player turned the same fix on globally, and separately turned another one on
	// that the database says nothing about.
	Pcsx2Config source;
	source.Gamefixes.Set(Fix_EETiming, true);
	source.Gamefixes.Set(Fix_XGKick, true);

	MemorySettingsInterface dest;
	{
		SettingsSaveDeviationsWrapper wrapper(dest, {&defaults_si, &database_si});
		source.LoadSaveCore(wrapper);
	}

	EXPECT_FALSE(dest.ContainsValue("EmuCore/Gamefixes", "EETimingHack"))
		<< "the database sets this one, so claiming it would suppress the fix it agrees with";
	EXPECT_TRUE(dest.ContainsValue("EmuCore/Gamefixes", "XgKickHack"))
		<< "the database says nothing about this one, so it is a real decision";
	EXPECT_EQ(CountKeys(dest, "EmuCore/Gamefixes"), 1u);
}

TEST(SettingsCopyFilter, OnlyTheChangedValueIsWritten)
{
	MemorySettingsInterface source;
	{
		Pcsx2Config config;
		config.Gamefixes.Set(Fix_EETiming, true);
		SettingsSaveWrapper wrapper(source);
		config.LoadSaveCore(wrapper);
	}

	MemorySettingsInterface dest;
	Pcsx2Config::CopyConfiguration(&dest, source, std::string_view());

	EXPECT_EQ(CountKeys(dest, "EmuCore/Gamefixes"), 1u);
	EXPECT_TRUE(dest.ContainsValue("EmuCore/Gamefixes", "EETimingHack"));
	EXPECT_EQ(CountKeys(dest, "EmuCore/GS"), 0u);
}
