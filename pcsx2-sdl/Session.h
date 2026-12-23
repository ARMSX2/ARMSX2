// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// What the SDL frontend decides without a window, a thread or a running game: its settings, what a start boots, and
// whether a stop leaves a resume state. Main.cpp does the rest. The tests compile this file too.

#pragma once

class SettingsInterface;
struct VMBootParameters;

namespace SDLFrontend
{
	/// Writes the settings this frontend needs over the ones in `si`.
	void ApplyFrontendSettings(SettingsInterface& si);

	/// Puts the chosen groups of settings back to their defaults. Returns whether it did.
	bool ResetSettings(SettingsInterface& si, bool folders, bool core, bool controllers, bool hotkeys, bool ui);

	enum class StartMode
	{
		/// Boot what the command line names.
		Boot,
		/// Open Big Picture, where the player picks a game.
		BigPicture,
		/// The command line names nothing to boot, and Big Picture is turned off.
		Nothing,
	};

	/// What to do with the parsed command line. `big_picture`: Big Picture may open when there is nothing to boot.
	StartMode ChooseStart(const VMBootParameters& params, bool big_picture);

	/// Whether the game that is being stopped leaves a resume state.
	class StopRequest
	{
	public:
		/// Any thread, before it stops the VM.
		void Ask(bool save_state);

		/// CPU thread, as it shuts the VM down. `by_default` is EmuCore/SaveStateOnShutdown.
		bool Take(bool by_default);
	};
} // namespace SDLFrontend
