// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "Input/InputManager.h"

class SettingsInterface;

namespace Pad
{
	/// Map the first recognized controller on a new fullscreen installation.
	class FirstPad
	{
	public:
		static void SettingsMade(SettingsInterface& si);

		/// Consume the pending mapping only for a recognized controller. Respect edits made while waiting.
		static bool ControllerConnected(SettingsInterface& si, const InputManager::GenericInputBindingMapping& buttons);

		/// CPU thread, outside the settings lock.
		static void TryMap(SettingsInterface& si, std::string_view identifier);
	};
}
