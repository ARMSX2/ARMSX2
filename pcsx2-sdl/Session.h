// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// What the SDL frontend decides without a window, a thread or a running game: its settings, what a start boots, and
// whether a stop leaves a resume state or waits, and what it tells the player then. Main.cpp does the rest. The tests
// compile this file too.

#pragma once

#include "pcsx2/Input/InputManager.h"

#include <atomic>
#include <chrono>

class SettingsInterface;
struct VMBootParameters;

namespace SDLFrontend
{
	/// Writes the settings this frontend needs over the ones in `si`.
	void ApplyFrontendSettings(SettingsInterface& si);

	/// Puts the chosen groups of settings back to this frontend's defaults. The defaults of the controllers and hotkeys are
	/// keys of a keyboard, which nothing here reads. So the hotkeys stay, and the first pad gets the buttons of `controller`
	/// (GetGenericBindingMapping), which opens the pause menu then (Pad::MapControllerWithPauseMenu). When `controller` is
	/// empty, every pad keeps its type and buttons.
	void ResetSettings(SettingsInterface& si, bool folders, bool core, bool controllers, bool hotkeys, bool ui,
		const InputManager::GenericInputBindingMapping& controller = {});

	/// The buttons of the first pad on settings that this frontend has made, because there was no usable file. The default ones
	/// are keys of a keyboard, which nothing here reads, so the first controller gives it its own and opens the pause menu.
	/// The settings are marked until then, so a later start that finds the file does it too.
	class FirstPad
	{
	public:
		/// Marks `si`, which holds the defaults. A file without the mark is the player's or a firmware's, and no controller
		/// changes it.
		static void SettingsMade(SettingsInterface& si);

		/// CPU thread, holding the settings lock: a controller was connected, and `buttons` is its GetGenericBindingMapping, empty
		/// when SDL does not know its layout. The first one with a known layout ends the wait: it is mapped, unless the buttons of
		/// the pad are no longer the default ones. Returns whether it was mapped, which has to be saved.
		static bool ControllerConnected(SettingsInterface& si, const InputManager::GenericInputBindingMapping& buttons);
	};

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
		/// answered for, which is one that ends the whole program (a signal or the Quit Application hotkey). `has_game`: a
		/// game runs, which a later start can resume. The BIOS alone leaves no state.
		bool Take(bool by_default, bool has_game);

	private:
		enum class Answer
		{
			None,
			Save,
			DontSave,
		};
		std::atomic<Answer> m_answer{Answer::None};
	};

	/// Holds back a stop while the game writes a memory card, so that its save is not cut short. CPU thread.
	class CardWait
	{
	public:
		using Clock = std::chrono::steady_clock;

		/// A game that goes on writing for longer is stopped all the same: a firmware may end the program by force.
		static constexpr std::chrono::seconds LIMIT{15};

		enum class State
		{
			/// Nothing holds the stop back.
			None,
			/// The game runs and gets on with its save.
			Saving,
			/// The game was paused in the middle of its save. The stop follows once it has been resumed and has saved.
			Paused,
		};

		/// Asked at every frame once the game is to stop. `writing` is MemcardBusy::IsWriting(), not IsBusy(): a firmware gives
		/// the program a few seconds to end, and the resume state is written after the wait. `running`: the game runs, not
		/// paused. `waits_for_resume`: a pause holds the stop until the player resumes the game, whether he paused it before or
		/// during the wait. Without it nothing waits for a paused game: it does not get on with its save.
		State Update(bool writing, bool running, bool waits_for_resume, Clock::time_point now);

		State GetState() const { return m_state; }

	private:
		State m_state = State::None;
		Clock::time_point m_since; // when the game last began to run in the Saving state
	};

	/// GS thread, when `state` is a new one: tells the player what a stop waits for, over the game and over an open window of
	/// Big Picture. None takes back what was said, as the game closes.
	void ShowCardWait(CardWait::State state);
} // namespace SDLFrontend
