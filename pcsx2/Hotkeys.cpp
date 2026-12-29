// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "Achievements.h"
#include "Arcade/ArcadeInput.h"
#include "GS.h"
#include "Host.h"
#include "IconsFontAwesome.h"
#include "ImGui/FullscreenUI.h"
#include "ImGui/ImGuiOverlays.h"
#include "Input/InputManager.h"
#include "IopThread/IopThreadVm.h"
#include "Recording/InputRecording.h"
#include "SPU2/spu2.h"
#include "VMManager.h"
#include "DEV9/ACCardReader.h"
#include "SIO/Memcard/MemoryCardFile.h"

#include "common/Assertions.h"
#include "common/Error.h"
#include "common/FileSystem.h"
#include "common/Path.h"
#include "common/Timer.h"

static std::optional<LimiterModeType> s_limiter_mode_prior_to_hold_interaction;

void VMManager::Internal::ResetVMHotkeyState()
{
	if (s_limiter_mode_prior_to_hold_interaction)
		InputManager::ClearTurboBindings();
	s_limiter_mode_prior_to_hold_interaction.reset();
}

void VMManager::Internal::CancelTurboHold()
{
	if (s_limiter_mode_prior_to_hold_interaction && HasValidVM())
		SetLimiterMode(*s_limiter_mode_prior_to_hold_interaction);
}

static void HotkeyAdjustTargetSpeed(double delta)
{
	const double min_speed = Achievements::IsHardcoreModeActive() ? 1.0 : 0.1;
	EmuConfig.EmulationSpeed.NominalScalar = std::max(min_speed, EmuConfig.EmulationSpeed.NominalScalar + delta);
	if (VMManager::GetLimiterMode() != LimiterModeType::Nominal)
		VMManager::SetLimiterMode(LimiterModeType::Nominal);
	else
		VMManager::UpdateTargetSpeed();

	Host::AddIconOSDMessage("SpeedChanged", ICON_FA_CLOCK,
		fmt::format(TRANSLATE_FS("Hotkeys", "Target speed set to {:.0f}%."),
			std::round(EmuConfig.EmulationSpeed.NominalScalar * 100.0)),
		Host::OSD_QUICK_DURATION);
}

static void HotkeyAdjustVolume(const s32 delta)
{
	if (!VMManager::HasValidVM())
		return;

	// The volume and the mute setting are changed on the audio stream the IOP thread writes.
	IopThread::VmHold iop_hold(IopThread::HoldKind::Emulation);

	// Volume-adjusting hotkeys override mute toggle hotkey. EmuConfig.SPU2.OutputMuted overrides hotkeys.
	if (!SPU2::SetOutputMuted(false))
	{
		Host::AddIconOSDMessage("VolumeChanged", ICON_FA_VOLUME_XMARK, TRANSLATE_STR("Hotkeys_Volume", "Volume: Muted in Settings"));
		return;
	}

	const s32 current_volume = static_cast<s32>(SPU2::GetOutputVolume());
	const s32 maximum_volume = static_cast<s32>(Pcsx2Config::SPU2Options::MAX_VOLUME);
	const s32 new_volume = std::clamp(current_volume + delta, 0, maximum_volume);

	if (current_volume != new_volume)
		SPU2::SetOutputVolume(static_cast<u32>(new_volume));

	if (new_volume > 0 && new_volume < maximum_volume)
	{
		Host::AddIconOSDMessage("VolumeChanged", new_volume < 100 ? ICON_FA_VOLUME_LOW : ICON_FA_VOLUME_HIGH,
			fmt::format(TRANSLATE_FS("Hotkeys_Volume", "Volume: {} to {}%"), delta < 0 ? TRANSLATE_STR("Hotkeys_Volume", "Decreased") : TRANSLATE_STR("Hotkeys_Volume", "Increased"), new_volume));
	}
	else
	{
		Host::AddIconOSDMessage("VolumeChanged", delta < 0 ? ICON_FA_VOLUME_OFF : ICON_FA_VOLUME_HIGH,
			fmt::format(TRANSLATE_FS("Hotkeys_Volume", "Volume: {} {}% Reached"), delta < 0 ? TRANSLATE_STR("Hotkeys_Volume", "Minimum") : TRANSLATE_STR("Hotkeys_Volume", "Maximum"), new_volume));
	}
}

static void HotkeyToggleMute()
{
	if (!VMManager::HasValidVM())
		return;

	// See HotkeyAdjustVolume.
	IopThread::VmHold iop_hold(IopThread::HoldKind::Emulation);

	// Attempt to toggle output muting. EmuConfig.SPU2.OutputMuted overrides hotkeys.
	if (SPU2::SetOutputMuted(!SPU2::IsOutputMuted()))
	{
		if (SPU2::IsOutputMuted())
			Host::AddIconOSDMessage("VolumeChanged", ICON_FA_VOLUME_XMARK, TRANSLATE_STR("Hotkeys_Volume", "Volume: Muted"));
		else
		{
			const u32 current_volume = SPU2::GetOutputVolume();
			Host::AddIconOSDMessage("VolumeChanged", current_volume < 100 ? (current_volume == 0 ? ICON_FA_VOLUME_OFF : ICON_FA_VOLUME_LOW) : ICON_FA_VOLUME_HIGH,
				fmt::format(TRANSLATE_FS("Hotkeys_Volume", "Volume: Unmuted to {}%"), current_volume));
		}
	}
	else
		Host::AddIconOSDMessage("VolumeChanged", ICON_FA_VOLUME_XMARK, TRANSLATE_STR("Hotkeys_Volume", "Volume: Muted in Settings"));
}

static void HotkeyLoadStateSlot(s32 slot)
{
	// Can reapply settings and thus binds, therefore must be deferred.
	Host::RunOnCPUThread([slot]() {
		// A slot that is being written has no file yet.
		VMManager::WaitForSaveStateFlush();
		if (!VMManager::HasSaveStateInSlot(VMManager::GetDiscSerial().c_str(), VMManager::GetDiscCRC(), slot))
		{
			Host::AddIconOSDMessage("LoadStateFromSlot", ICON_FA_TRIANGLE_EXCLAMATION,
				fmt::format(TRANSLATE_FS("Hotkeys", "No save state found in slot {}."), slot), Host::OSD_INFO_DURATION);
			return;
		}

		Error error;
		if (!VMManager::LoadStateFromSlot(slot, false, &error))
			FullscreenUI::ReportStateLoadError(error.GetDescription(), slot, false);
	});
}

static void HotkeySaveStateSlot(s32 slot)
{
	VMManager::SaveStateToSlot(slot, true, [slot](const std::string& error) {
		FullscreenUI::ReportStateSaveError(error, slot);
	});
}

// Arcade cards: cycle the pre-selected card through the card images in the game's
// card folder and put it on a reader. CPU thread.
static bool CardReaderIsNative(const ACCardReader::Status& st)
{
	if (st.backend == ACCardReader::Backend::Native)
		return true;
	Host::AddIconOSDMessage("CardReader", ICON_FA_ID_CARD,
		st.backend == ACCardReader::Backend::External ?
			TRANSLATE_STR("Hotkeys", "This card reader is connected to an external reader: insert cards from that program.") :
			TRANSLATE_STR("Hotkeys", "This game has no emulated card reader."),
		Host::OSD_QUICK_DURATION);
	return false;
}

// index of the reader's pre-selected card in this game's cards, or cards.size() when it is not one of them.
static size_t PreselectedIndex(u32 slot, const ACCardReader::Status& st, const std::vector<std::string>& cards)
{
	const std::string pre = ACCardReader::GetPreselectedCard(slot);
	size_t i = 0;
	while (i < cards.size() && Path::Combine(st.card_dir, cards[i]) != pre)
		i++;
	return i;
}

static void HotkeySelectCard(u32 slot, int delta)
{
	const ACCardReader::Status st = ACCardReader::GetStatus();
	if (!CardReaderIsNative(st))
		return;
	const std::vector<std::string> cards = ACCardReader::ListCards(st.card_dir);
	if (cards.empty())
	{
		Host::AddIconOSDMessage("CardReader", ICON_FA_ID_CARD,
			fmt::format(TRANSLATE_FS("Hotkeys", "No cards in {}."), st.card_dir), Host::OSD_QUICK_DURATION);
		return;
	}
	const size_t pre = PreselectedIndex(slot, st, cards);
	const size_t index = (pre == cards.size()) ? 0 : (pre + cards.size() + delta) % cards.size();
	ACCardReader::SetPreselectedCard(slot, Path::Combine(st.card_dir, cards[index]));
	Host::AddIconOSDMessage("CardReader", ICON_FA_ID_CARD,
		fmt::format(TRANSLATE_FS("Hotkeys", "Pre-selected card {} for card reader {}."), cards[index], slot + 1), Host::OSD_QUICK_DURATION);
}

// IC readers: the second card stacked on the pre-selected one (skill inheritance) cycles through this
// game's other cards, then back to none.
static void HotkeySelectSecondCard(u32 slot)
{
	const ACCardReader::Status st = ACCardReader::GetStatus();
	if (!CardReaderIsNative(st))
		return;
	const ACCardReader::ReaderInfo* info = ACCardReader::GetReaderInfo(st.serial);
	const std::vector<std::string> cards = ACCardReader::ListCards(st.card_dir);
	const size_t first = PreselectedIndex(slot, st, cards);
	if (!info || info->media != ACCardReader::Media::IC || first == cards.size())
		return;
	const std::string second = ACCardReader::GetPreselectedCard(slot, 1);
	size_t i = 0;
	while (i < cards.size() && Path::Combine(st.card_dir, cards[i]) != second)
		i++;
	i = (i == cards.size()) ? 0 : i + 1; // none -> first card of the folder; last -> none
	if (i == first)
		i++;
	ACCardReader::SetPreselectedCard(slot, (i < cards.size()) ? Path::Combine(st.card_dir, cards[i]) : std::string(), 1);
	Host::AddIconOSDMessage("CardReader", ICON_FA_ID_CARD,
		(i < cards.size()) ? fmt::format(TRANSLATE_FS("Hotkeys", "Pre-selected {} as the second card for card reader {}."), cards[i], slot + 1) :
		                     fmt::format(TRANSLATE_FS("Hotkeys", "No second card for card reader {}."), slot + 1),
		Host::OSD_QUICK_DURATION);
}

static void HotkeyInsertCard(u32 slot)
{
	const ACCardReader::Status st = ACCardReader::GetStatus();
	if (!CardReaderIsNative(st))
		return;
	const std::vector<std::string> cards = ACCardReader::ListCards(st.card_dir);
	if (PreselectedIndex(slot, st, cards) == cards.size())
		HotkeySelectCard(slot, 0); // pre-selects the first card, or reports empty folder
	if (cards.empty())
		return;
	// The pre-selected card, and the second card stacked on it if that one is also this game's.
	std::vector<std::string> paths = ACCardReader::GetPreselectedCards(slot);
	if (paths.size() > 1 && std::find(cards.begin(), cards.end(), Path::GetFileName(paths[1])) == cards.end())
		paths.pop_back();
	std::string names(Path::GetFileName(paths[0]));
	if (paths.size() > 1)
		names = fmt::format("{} + {}", names, Path::GetFileName(paths[1]));
	const bool inserted = ACCardReader::InsertCard(slot, paths);
	Host::AddIconOSDMessage("CardReader", ICON_FA_ID_CARD,
		fmt::format(inserted ? TRANSLATE_FS("Hotkeys", "Inserted {} into card reader {}.") :
			TRANSLATE_FS("Hotkeys", "Could not insert {} into card reader {}."), names, slot + 1),
		Host::OSD_QUICK_DURATION);
}

static void HotkeyEjectCard(u32 slot)
{
	if (!CardReaderIsNative(ACCardReader::GetStatus()))
		return;
	const bool removed = ACCardReader::EjectCard(slot);
	Host::AddIconOSDMessage("CardReader", ICON_FA_ID_CARD,
		fmt::format(removed ? TRANSLATE_FS("Hotkeys", "Removed the card from card reader {}.") :
			TRANSLATE_FS("Hotkeys", "Card reader {} is locked: the card cannot be removed now."), slot + 1),
		Host::OSD_QUICK_DURATION);
}

static bool CanPause()
{
	static constexpr const float PAUSE_INTERVAL = 3.0f;
	static Common::Timer::Value s_last_pause_time = 0;

	if (!Achievements::IsHardcoreModeActive() || VMManager::GetState() == VMState::Paused)
		return true;

	const Common::Timer::Value time = Common::Timer::GetCurrentValue();
	const float delta = static_cast<float>(Common::Timer::ConvertValueToSeconds(time - s_last_pause_time));
	if (delta < PAUSE_INTERVAL)
	{
		Host::AddIconOSDMessage("PauseCooldown", ICON_FA_CLOCK,
			TRANSLATE_PLURAL_STR("Hotkeys", "You cannot pause until another %n second(s) have passed.",
				"", static_cast<int>(std::ceil(PAUSE_INTERVAL - delta))),
			Host::OSD_QUICK_DURATION);
		return false;
	}

	Host::RemoveKeyedOSDMessage("PauseCooldown");
	s_last_pause_time = time;

	return true;
}

static bool UseSavestateSelector()
{
	return EmuConfig.UseSavestateSelector;
}

BEGIN_HOTKEY_LIST(g_common_hotkeys)
DEFINE_HOTKEY("ToggleFullscreen", TRANSLATE_NOOP("Hotkeys", "Navigation"), TRANSLATE_NOOP("Hotkeys", "Toggle Fullscreen"),
	[](s32 pressed) {
		if (!pressed)
			Host::SetFullscreen(!Host::IsFullscreen());
	})
DEFINE_HOTKEY("OpenPauseMenu", TRANSLATE_NOOP("Hotkeys", "Navigation"), TRANSLATE_NOOP("Hotkeys", "Open Pause Menu"),
	[](s32 pressed) {
		if (!pressed && VMManager::HasValidVM() && CanPause())
			FullscreenUI::OpenPauseMenu();
	})
DEFINE_HOTKEY("QuitApplication", TRANSLATE_NOOP("Hotkeys", "Navigation"), TRANSLATE_NOOP("Hotkeys", "Quit Application"),
	[](s32 pressed) {
		if (!pressed)
			Host::RequestExitApplication(true);
	})
DEFINE_HOTKEY("OpenAchievementsList", TRANSLATE_NOOP("Hotkeys", "Navigation"),
	TRANSLATE_NOOP("Hotkeys", "Open Achievements List"), [](s32 pressed) {
		if (!pressed && CanPause())
			FullscreenUI::OpenAchievementsWindow();
	})
DEFINE_HOTKEY("OpenLeaderboardsList", TRANSLATE_NOOP("Hotkeys", "Navigation"),
	TRANSLATE_NOOP("Hotkeys", "Open Leaderboards List"), [](s32 pressed) {
		if (!pressed && CanPause())
			FullscreenUI::OpenLeaderboardsWindow();
	})
DEFINE_HOTKEY(
	"TogglePause", TRANSLATE_NOOP("Hotkeys", "Speed"), TRANSLATE_NOOP("Hotkeys", "Toggle Pause"), [](s32 pressed) {
		if (!pressed && VMManager::HasValidVM() && CanPause())
			VMManager::SetPaused(VMManager::GetState() != VMState::Paused);
	})
DEFINE_HOTKEY(
	"FrameAdvance", TRANSLATE_NOOP("Hotkeys", "Speed"), TRANSLATE_NOOP("Hotkeys", "Frame Advance"), [](s32 pressed) {
		if (!pressed && VMManager::HasValidVM())
			VMManager::FrameAdvance(1);
	})
DEFINE_HOTKEY("ToggleFrameLimit", TRANSLATE_NOOP("Hotkeys", "Speed"), TRANSLATE_NOOP("Hotkeys", "Toggle Frame Limit"),
	[](s32 pressed) {
		if (!pressed && VMManager::HasValidVM())
		{
			VMManager::SetLimiterMode((VMManager::GetLimiterMode() != LimiterModeType::Unlimited) ?
										  LimiterModeType::Unlimited :
										  LimiterModeType::Nominal);
		}
	})
DEFINE_HOTKEY("ToggleTurbo", TRANSLATE_NOOP("Hotkeys", "Speed"),
	TRANSLATE_NOOP("Hotkeys", "Toggle Turbo / Fast Forward"), [](s32 pressed) {
		if (!pressed && VMManager::HasValidVM())
		{
			VMManager::SetLimiterMode(
				(VMManager::GetLimiterMode() != LimiterModeType::Turbo) ? LimiterModeType::Turbo : LimiterModeType::Nominal);
		}
	})
DEFINE_HOTKEY("HoldTurbo", TRANSLATE_NOOP("Hotkeys", "Speed"),
	TRANSLATE_NOOP("Hotkeys", "Turbo / Fast Forward (Hold)"), [](s32 pressed) {
		if (pressed <= 0)
		{
			VMManager::Internal::CancelTurboHold();
			return;
		}
		const LimiterModeType previous = VMManager::GetLimiterMode();
		if (VMManager::GetState() != VMState::Running || s_limiter_mode_prior_to_hold_interaction ||
			previous == LimiterModeType::Unlimited)
			return;
		VMManager::SetLimiterMode(previous == LimiterModeType::Turbo ? LimiterModeType::Nominal : LimiterModeType::Turbo);
		s_limiter_mode_prior_to_hold_interaction = previous;
	})
DEFINE_HOTKEY("ToggleSlowMotion", TRANSLATE_NOOP("Hotkeys", "Speed"), TRANSLATE_NOOP("Hotkeys", "Toggle Slow Motion"),
	[](s32 pressed) {
		if (!pressed && VMManager::HasValidVM())
		{
			VMManager::SetLimiterMode(
				(VMManager::GetLimiterMode() != LimiterModeType::Slomo) ? LimiterModeType::Slomo : LimiterModeType::Nominal);
		}
	})
DEFINE_HOTKEY("IncreaseSpeed", TRANSLATE_NOOP("Hotkeys", "Speed"), TRANSLATE_NOOP("Hotkeys", "Increase Target Speed"),
	[](s32 pressed) {
		if (!pressed && VMManager::HasValidVM())
			HotkeyAdjustTargetSpeed(0.1);
	})
DEFINE_HOTKEY("DecreaseSpeed", TRANSLATE_NOOP("Hotkeys", "Speed"), TRANSLATE_NOOP("Hotkeys", "Decrease Target Speed"),
	[](s32 pressed) {
		if (!pressed && VMManager::HasValidVM())
			HotkeyAdjustTargetSpeed(-0.1);
	})
DEFINE_HOTKEY("ShutdownVM", TRANSLATE_NOOP("Hotkeys", "System"), TRANSLATE_NOOP("Hotkeys", "Shut Down Virtual Machine"),
	[](s32 pressed) {
		if (!pressed && VMManager::HasValidVM())
			Host::RequestVMShutdown(true, true, EmuConfig.SaveStateOnShutdown);
	})
DEFINE_HOTKEY("ResetVM", TRANSLATE_NOOP("Hotkeys", "System"), TRANSLATE_NOOP("Hotkeys", "Reset Virtual Machine"),
	[](s32 pressed) {
		if (!pressed && VMManager::HasValidVM())
			VMManager::RequestReset();
	})
DEFINE_HOTKEY("ReloadPatches", TRANSLATE_NOOP("Hotkeys", "System"), TRANSLATE_NOOP("Hotkeys", "Reload Patches"),
	[](s32 pressed) {
		if (!pressed && VMManager::HasValidVM())
		{
			Host::RunOnCPUThread([]() {
				Host::AddKeyedOSDMessage("ReloadPatchHotkey", "Reloading Patches...");
				VMManager::ReloadPatches(true, false, true, true);
			});
		}
	})
DEFINE_HOTKEY("SwapMemCards", TRANSLATE_NOOP("Hotkeys", "System"),
	TRANSLATE_NOOP("Hotkeys", "Swap Memory Cards"), [](s32 pressed) {
		if (!pressed && VMManager::HasValidVM())
			Host::RunOnCPUThread([]() {
				// Swapping the cards reads and writes the state the IOP's SIO2 code uses.
				IopThread::VmHold iop_hold(IopThread::HoldKind::Emulation);
				FileMcd_Swap();
			});
	})
DEFINE_HOTKEY("ArcadeCoinP1", TRANSLATE_NOOP("Hotkeys", "System"), TRANSLATE_NOOP("Hotkeys", "Arcade: Insert Coin (Player 1)"),
	[](s32 pressed) {
		if (pressed > 0)
			ArcadeInput::InsertCoin(0);
	})
DEFINE_HOTKEY("ArcadeCoinP2", TRANSLATE_NOOP("Hotkeys", "System"), TRANSLATE_NOOP("Hotkeys", "Arcade: Insert Coin (Player 2)"),
	[](s32 pressed) {
		if (pressed > 0)
			ArcadeInput::InsertCoin(1);
	})
DEFINE_HOTKEY("ArcadeService", TRANSLATE_NOOP("Hotkeys", "System"), TRANSLATE_NOOP("Hotkeys", "Arcade: Service Button (Hold)"),
	[](s32 pressed) {
		ArcadeInput::SetService(pressed > 0);
	})
DEFINE_HOTKEY("ArcadeTest", TRANSLATE_NOOP("Hotkeys", "System"), TRANSLATE_NOOP("Hotkeys", "Arcade: Toggle Test Switch"),
	[](s32 pressed) {
		if (pressed > 0)
			ArcadeInput::ToggleTest();
	})
DEFINE_HOTKEY("InputRecToggleMode", TRANSLATE_NOOP("Hotkeys", "System"),
	TRANSLATE_NOOP("Hotkeys", "Toggle Input Recording Mode"), [](s32 pressed) {
		if (!pressed && VMManager::HasValidVM())
			g_InputRecording.getControls().toggleRecordMode();
	})
DEFINE_HOTKEY("PreviousSaveStateSlot", TRANSLATE_NOOP("Hotkeys", "Save States"),
	TRANSLATE_NOOP("Hotkeys", "Select Previous Save Slot"), [](s32 pressed) {
		if (!pressed && VMManager::HasValidVM())
			SaveStateSelectorUI::SelectPreviousSlot(UseSavestateSelector());
	})
DEFINE_HOTKEY("NextSaveStateSlot", TRANSLATE_NOOP("Hotkeys", "Save States"),
	TRANSLATE_NOOP("Hotkeys", "Select Next Save Slot"), [](s32 pressed) {
		if (!pressed && VMManager::HasValidVM())
			SaveStateSelectorUI::SelectNextSlot(UseSavestateSelector());
	})
DEFINE_HOTKEY("SaveStateToSlot", TRANSLATE_NOOP("Hotkeys", "Save States"),
	TRANSLATE_NOOP("Hotkeys", "Save State To Selected Slot"), [](s32 pressed) {
		if (!pressed && VMManager::HasValidVM())
			SaveStateSelectorUI::SaveCurrentSlot();
	})
DEFINE_HOTKEY("LoadStateFromSlot", TRANSLATE_NOOP("Hotkeys", "Save States"),
	TRANSLATE_NOOP("Hotkeys", "Load State From Selected Slot"), [](s32 pressed) {
		if (!pressed && VMManager::HasValidVM())
			SaveStateSelectorUI::LoadCurrentSlot();
	})
DEFINE_HOTKEY("LoadBackupStateFromSlot", TRANSLATE_NOOP("Hotkeys", "Save States"),
	TRANSLATE_NOOP("Hotkeys", "Load Backup State From Selected Slot"), [](s32 pressed) {
		if (!pressed && VMManager::HasValidVM())
			SaveStateSelectorUI::LoadCurrentBackupSlot();
	})
DEFINE_HOTKEY("SaveStateAndSelectNextSlot", TRANSLATE_NOOP("Hotkeys", "Save States"),
	TRANSLATE_NOOP("Hotkeys", "Save State and Select Next Slot"), [](s32 pressed) {
		if (!pressed && VMManager::HasValidVM())
		{
			SaveStateSelectorUI::SaveCurrentSlot();
			SaveStateSelectorUI::SelectNextSlot(false);
		}
	})
DEFINE_HOTKEY("SelectNextSlotAndSaveState", TRANSLATE_NOOP("Hotkeys", "Save States"),
	TRANSLATE_NOOP("Hotkeys", "Select Next Slot and Save State"), [](s32 pressed) {
		if (!pressed && VMManager::HasValidVM())
		{
			SaveStateSelectorUI::SelectNextSlot(false);
			SaveStateSelectorUI::SaveCurrentSlot();
		}
	})

#define DEFINE_HOTKEY_SAVESTATE_X(slotnum, title) \
	DEFINE_HOTKEY("SaveStateToSlot" #slotnum, "Save States", title, [](s32 pressed) { \
		if (!pressed) \
			HotkeySaveStateSlot(slotnum); \
	})
#define DEFINE_HOTKEY_LOADSTATE_X(slotnum, title) \
	DEFINE_HOTKEY("LoadStateFromSlot" #slotnum, "Save States", title, [](s32 pressed) { \
		if (!pressed) \
			HotkeyLoadStateSlot(slotnum); \
	})
DEFINE_HOTKEY_SAVESTATE_X(1, TRANSLATE_NOOP("Hotkeys", "Save State To Slot 1"))
DEFINE_HOTKEY_LOADSTATE_X(1, TRANSLATE_NOOP("Hotkeys", "Load State From Slot 1"))
DEFINE_HOTKEY_SAVESTATE_X(2, TRANSLATE_NOOP("Hotkeys", "Save State To Slot 2"))
DEFINE_HOTKEY_LOADSTATE_X(2, TRANSLATE_NOOP("Hotkeys", "Load State From Slot 2"))
DEFINE_HOTKEY_SAVESTATE_X(3, TRANSLATE_NOOP("Hotkeys", "Save State To Slot 3"))
DEFINE_HOTKEY_LOADSTATE_X(3, TRANSLATE_NOOP("Hotkeys", "Load State From Slot 3"))
DEFINE_HOTKEY_SAVESTATE_X(4, TRANSLATE_NOOP("Hotkeys", "Save State To Slot 4"))
DEFINE_HOTKEY_LOADSTATE_X(4, TRANSLATE_NOOP("Hotkeys", "Load State From Slot 4"))
DEFINE_HOTKEY_SAVESTATE_X(5, TRANSLATE_NOOP("Hotkeys", "Save State To Slot 5"))
DEFINE_HOTKEY_LOADSTATE_X(5, TRANSLATE_NOOP("Hotkeys", "Load State From Slot 5"))
DEFINE_HOTKEY_SAVESTATE_X(6, TRANSLATE_NOOP("Hotkeys", "Save State To Slot 6"))
DEFINE_HOTKEY_LOADSTATE_X(6, TRANSLATE_NOOP("Hotkeys", "Load State From Slot 6"))
DEFINE_HOTKEY_SAVESTATE_X(7, TRANSLATE_NOOP("Hotkeys", "Save State To Slot 7"))
DEFINE_HOTKEY_LOADSTATE_X(7, TRANSLATE_NOOP("Hotkeys", "Load State From Slot 7"))
DEFINE_HOTKEY_SAVESTATE_X(8, TRANSLATE_NOOP("Hotkeys", "Save State To Slot 8"))
DEFINE_HOTKEY_LOADSTATE_X(8, TRANSLATE_NOOP("Hotkeys", "Load State From Slot 8"))
DEFINE_HOTKEY_SAVESTATE_X(9, TRANSLATE_NOOP("Hotkeys", "Save State To Slot 9"))
DEFINE_HOTKEY_LOADSTATE_X(9, TRANSLATE_NOOP("Hotkeys", "Load State From Slot 9"))
DEFINE_HOTKEY_SAVESTATE_X(10, TRANSLATE_NOOP("Hotkeys", "Save State To Slot 10"))
DEFINE_HOTKEY_LOADSTATE_X(10, TRANSLATE_NOOP("Hotkeys", "Load State From Slot 10"))
#undef DEFINE_HOTKEY_SAVESTATE_X
#undef DEFINE_HOTKEY_LOADSTATE_X

#define DEFINE_HOTKEY_CARD(name, title, call) \
	DEFINE_HOTKEY(name, TRANSLATE_NOOP("Hotkeys", "Card Reader"), title, [](s32 pressed) { \
		if (!pressed && VMManager::HasValidVM()) \
			Host::RunOnCPUThread([]() { call; }); \
	})
DEFINE_HOTKEY_CARD("SelectPreviousCard", TRANSLATE_NOOP("Hotkeys", "Pre-select Previous Card (Reader 1)"), HotkeySelectCard(0, -1))
DEFINE_HOTKEY_CARD("SelectPreviousCard2", TRANSLATE_NOOP("Hotkeys", "Pre-select Previous Card (Reader 2)"), HotkeySelectCard(1, -1))
DEFINE_HOTKEY_CARD("SelectNextCard", TRANSLATE_NOOP("Hotkeys", "Pre-select Next Card (Reader 1)"), HotkeySelectCard(0, 1))
DEFINE_HOTKEY_CARD("SelectNextCard2", TRANSLATE_NOOP("Hotkeys", "Pre-select Next Card (Reader 2)"), HotkeySelectCard(1, 1))
DEFINE_HOTKEY_CARD("SelectNextSecondCard", TRANSLATE_NOOP("Hotkeys", "Pre-select Next Second Card (Reader 1)"), HotkeySelectSecondCard(0))
DEFINE_HOTKEY_CARD("SelectNextSecondCard2", TRANSLATE_NOOP("Hotkeys", "Pre-select Next Second Card (Reader 2)"), HotkeySelectSecondCard(1))
DEFINE_HOTKEY_CARD("InsertSelectedCard", TRANSLATE_NOOP("Hotkeys", "Insert Pre-selected Card (Reader 1)"), HotkeyInsertCard(0))
DEFINE_HOTKEY_CARD("InsertSelectedCard2", TRANSLATE_NOOP("Hotkeys", "Insert Pre-selected Card (Reader 2)"), HotkeyInsertCard(1))
DEFINE_HOTKEY_CARD("EjectCard", TRANSLATE_NOOP("Hotkeys", "Remove Card (Reader 1)"), HotkeyEjectCard(0))
DEFINE_HOTKEY_CARD("EjectCard2", TRANSLATE_NOOP("Hotkeys", "Remove Card (Reader 2)"), HotkeyEjectCard(1))
#undef DEFINE_HOTKEY_CARD

DEFINE_HOTKEY("Mute", TRANSLATE_NOOP("Hotkeys", "Audio"), TRANSLATE_NOOP("Hotkeys", "Toggle Mute"), [](s32 pressed) {
	if (!pressed && VMManager::HasValidVM())
		HotkeyToggleMute();
})
DEFINE_HOTKEY("IncreaseVolume", TRANSLATE_NOOP("Hotkeys", "Audio"), TRANSLATE_NOOP("Hotkeys", "Increase Volume"),
	[](s32 pressed) {
		if (!pressed && VMManager::HasValidVM())
			HotkeyAdjustVolume(5);
	})
DEFINE_HOTKEY("DecreaseVolume", TRANSLATE_NOOP("Hotkeys", "Audio"), TRANSLATE_NOOP("Hotkeys", "Decrease Volume"),
	[](s32 pressed) {
		if (!pressed && VMManager::HasValidVM())
			HotkeyAdjustVolume(-5);
	})
DEFINE_HOTKEY("ToggleMouseLock", TRANSLATE_NOOP("Hotkeys", "System"), TRANSLATE_NOOP("Hotkeys", "Toggle Mouse Lock"),
	[](s32 pressed) {
		if (!pressed)
			Host::SetMouseLock(!Host::GetBoolSettingValue("EmuCore", "EnableMouseLock"));
	})
END_HOTKEY_LIST()
