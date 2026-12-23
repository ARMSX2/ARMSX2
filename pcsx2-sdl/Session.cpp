// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "Session.h"

#include "pcsx2/Config.h"
#include "pcsx2/VMManager.h"

#include "common/SettingsInterface.h"

void SDLFrontend::ApplyFrontendSettings(SettingsInterface& si)
{
	// These override anything the INI might have for fields that don't make sense without a desktop:
	//  - Vulkan renderer (only one with VK_KHR_display direct-display path).
	//  - Fullscreen always (no window manager to support windowed mode).
	//  - SDL gamepad input (no Qt-coupled keyboard input layer).
	si.SetBoolValue("InputSources", "SDL", true);
	// Don't disable user-set values they may have customised — only fill
	// in missing defaults for first-run.
	if (!si.ContainsValue("EmuCore/GS", "Renderer"))
		si.SetIntValue("EmuCore/GS", "Renderer", static_cast<int>(GSRendererType::VK));
	if (!si.ContainsValue("EmuCore/GS", "FullscreenMode"))
		si.SetBoolValue("EmuCore/GS", "FullscreenMode", true);
}

void SDLFrontend::ResetSettings(SettingsInterface& si, bool folders, bool core, bool controllers, bool hotkeys, bool ui)
{
	VMManager::SetDefaultSettings(si, folders, core, controllers, hotkeys, ui);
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

bool SDLFrontend::StopRequest::Take(bool by_default)
{
	const Answer answer = m_answer.exchange(Answer::None);
	return (answer == Answer::None) ? by_default : (answer == Answer::Save);
}
