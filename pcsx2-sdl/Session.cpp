// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "Session.h"

#include "pcsx2/Config.h"
#include "pcsx2/Host.h"
#include "pcsx2/ImGui/FullscreenUI.h"
#include "pcsx2/ImGui/ImGuiFullscreen.h"
#include "pcsx2/MTGS.h"
#include "pcsx2/SIO/Pad/Pad.h"
#include "pcsx2/VMManager.h"

#include "common/MemorySettingsInterface.h"

#include "IconsPromptFont.h"

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

void SDLFrontend::ApplyFrontendSettings(SettingsInterface& si)
{
	// Pads are read through SDL and nothing else here, for the game and for the menus, so it cannot be turned off.
	si.SetBoolValue("InputSources", "SDL", true);
}

void SDLFrontend::ResetSettings(SettingsInterface& si, bool folders, bool core, bool controllers, bool hotkeys, bool ui,
	const InputManager::GenericInputBindingMapping& controller)
{
	MemorySettingsInterface old;
	Pad::CopyConfiguration(&old, si, true, true, true);

	VMManager::SetDefaultSettings(si, folders, core, controllers, hotkeys, ui);

	Pad::CopyConfiguration(&si, old, false, false, true);
	if (controllers && !Pad::MapControllerWithPauseMenu(si, 0, controller))
	{
		// The type of a port says which buttons and settings it has. By default only the first port has any.
		for (u32 port = 0; port < Pad::NUM_CONTROLLER_PORTS; port++)
		{
			const std::string section = Pad::GetConfigSection(port);
			si.CopyStringValue(old, section.c_str(), "Type");
			if (const Pad::ControllerInfo* const info = Pad::GetConfigControllerType(si, section.c_str(), port))
			{
				for (const SettingInfo& setting : info->settings)
					setting.SetDefaultValue(&si, section.c_str(), setting.name);
			}
		}
		Pad::CopyConfiguration(&si, old, false, true, false);
	}
}

// In [UI]. A reset of the controllers clears the sections of the pads.
static constexpr const char* FIRST_PAD_WAITS = "FirstPadWaitsForController";

// The buttons and macros of the first pad.
static std::vector<std::pair<std::string, std::string>> GetFirstPadBindings(const SettingsInterface& si)
{
	MemorySettingsInterface bindings;
	Pad::CopyConfiguration(&bindings, si, false, true, false);
	std::vector<std::pair<std::string, std::string>> list = bindings.GetKeyValueList(Pad::GetConfigSection(0).c_str());
	std::sort(list.begin(), list.end());
	return list;
}

void SDLFrontend::FirstPad::SettingsMade(SettingsInterface& si)
{
	si.SetBoolValue("UI", FIRST_PAD_WAITS, true);
}

bool SDLFrontend::FirstPad::ControllerConnected(SettingsInterface& si, const InputManager::GenericInputBindingMapping& buttons)
{
	if (buttons.empty() || !si.GetBoolValue("UI", FIRST_PAD_WAITS, false))
		return false;

	si.DeleteValue("UI", FIRST_PAD_WAITS);
	MemorySettingsInterface defaults;
	Pad::SetDefaultControllerConfig(defaults);
	return GetFirstPadBindings(si) == GetFirstPadBindings(defaults) && Pad::MapControllerWithPauseMenu(si, 0, buttons);
}

SDLFrontend::StartMode SDLFrontend::ChooseStart(const VMBootParameters& params, bool big_picture)
{
	if (!params.filename.empty() || params.source_type.has_value())
		return StartMode::Boot;
	if (!params.save_state.empty())
		return StartMode::StateWithoutDisc;

	return big_picture ? StartMode::BigPicture : StartMode::Nothing;
}

bool SDLFrontend::AsksToResume(const VMBootParameters& params)
{
	return !params.filename.empty() && !params.source_type.has_value() && params.save_state.empty();
}

void SDLFrontend::StopRequest::Ask(bool save_state)
{
	Answer expected = Answer::None;
	m_answer.compare_exchange_strong(expected, save_state ? Answer::Save : Answer::DontSave);
}

bool SDLFrontend::StopRequest::Take(bool by_default, bool has_game)
{
	const Answer answer = m_answer.exchange(Answer::None);
	return has_game && ((answer == Answer::None) ? by_default : (answer == Answer::Save));
}

SDLFrontend::CardWait::State SDLFrontend::CardWait::Update(bool writing, bool running, bool waits_for_resume, Clock::time_point now)
{
	if (running && m_state != State::Saving)
		m_since = now;

	if (writing && running && now - m_since < LIMIT)
		m_state = State::Saving;
	else if (writing && !running && waits_for_resume)
		m_state = State::Paused;
	else
		m_state = State::None;
	return m_state;
}

// Whether the last toast of ShowCardWait() has not been taken back. GS thread.
static bool s_card_wait_toast = false;

void SDLFrontend::ShowCardWait(CardWait::State state)
{
	static constexpr const char* KEY = "StopWaitsForMemoryCard";

	if (std::exchange(s_card_wait_toast, false))
		ImGuiFullscreen::ClearToast();
	if (state == CardWait::State::None)
	{
		Host::RemoveKeyedOSDMessage(KEY);
		return;
	}

	const bool saving = (state == CardWait::State::Saving);
	const char* const message = saving ?
		"The game is saving to the memory card. It closes when that is done." :
		"The game is paused while it saves to the memory card. Resume it, and it closes when that is done.";
	// A paused game waits for the player, however long he takes. The next state takes the message back.
	const float duration = saving ? Host::OSD_WARNING_DURATION : 24.0f * 3600.0f;
	Host::AddIconOSDMessage(KEY, ICON_PF_MEMORY_CARD, message, duration);

	// Big Picture draws toasts over its open windows, but no messages.
	if (FullscreenUI::HasActiveWindow())
	{
		ImGuiFullscreen::ShowToast(ICON_PF_MEMORY_CARD, message, duration);
		s_card_wait_toast = true;
	}

	// Until Big Picture has been opened once, nothing is presented while a game is paused. One frame would not do: a
	// message fades in.
	if (state == CardWait::State::Paused)
		MTGS::SetRunIdle(true);
}
