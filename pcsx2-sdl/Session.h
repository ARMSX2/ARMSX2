// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// What the SDL frontend decides without a window, a thread or a running game: its settings, what a start boots, and
// whether a stop leaves a resume state. Main.cpp does the rest. The tests compile this file too.

#pragma once

#include <atomic>

class SettingsInterface;
struct VMBootParameters;

namespace SDLFrontend
{
	/// Writes the settings this frontend needs over the ones in `si`.
	void ApplyFrontendSettings(SettingsInterface& si);

	/// Puts the chosen groups of settings back to this frontend's defaults.
	void ResetSettings(SettingsInterface& si, bool folders, bool core, bool controllers, bool hotkeys, bool ui);

	enum class StartMode
	{
		/// Boot what the command line names.
		Boot,
		/// Open Big Picture, where the player picks a game.
		BigPicture,
		/// Refuse: a state file does not hold the disc its game goes on reading.
		StateWithoutDisc,
		/// The command line names nothing to boot, and Big Picture is turned off.
		Nothing,
	};

	/// What to do with the parsed command line. `big_picture`: Big Picture may open when there is nothing to boot.
	StartMode ChooseStart(const VMBootParameters& params, bool big_picture);

	/// Whether the player is asked about the game's resume state before `params` boots: only for a disc or program file
	/// started without a state of its own.
	bool AsksToResume(const VMBootParameters& params);

	/// Whether the game that is being stopped leaves a resume state.
	class StopRequest
	{
	public:
		/// Any thread, before it stops the VM. The first answer counts until Take().
		void Ask(bool save_state);

		/// CPU thread, as it shuts the VM down. `by_default` is EmuCore/SaveStateOnShutdown: it decides a stop that nobody
		/// answered for, which is one that ends the whole program (a signal or the Quit Application hotkey).
		bool Take(bool by_default);

	private:
		enum class Answer
		{
			None,
			Save,
			DontSave,
		};
		std::atomic<Answer> m_answer{Answer::None};
	};
} // namespace SDLFrontend
