// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Reads what a game shows on its own gauges (health, speed, map position) out of its memory, for a panel on a
// second screen. Each game is a folder in panels/ with its reader and its pictures (see Panel.h), its page and their
// tests, and a Panel.def that names its discs. The readers only read: every address is a constant of the identified program,
// pointers are checked before use, and a frame whose values do not hold together is reported as invalid instead of
// drawn. ReplacedDisplay is the one thing here that writes to a game.

#pragma once

#include "common/Pcsx2Defs.h"

#include <array>
#include <span>
#include <string_view>
#include <vector>

namespace GamePanels
{
	// The app finds the pages of Game by name.
	enum class Game : s32
	{
		None,
#define PANEL(name, page) name,
#define DISC(name, serial, crc)
#include "GamePanels/PanelList.h"
#undef PANEL
#undef DISC
	};

	// The values of one sample. A game fills the ones it has; the rest stay 0.
	enum Field : u32
	{
#define FIELD(name) name,
#include "GamePanels/Fields.inc"
#undef FIELD
	};

	/// What an event has on the game's own display.
	enum RaceDisplay : s32
	{
		SHOWS_RANK = 1,
		SHOWS_LAP = 2,
		SHOWS_CLOCK = 4,
		SHOWS_LAST = 8,
		SHOWS_BEST = 16,
		SHOWS_POINTS = 32, // for which the drivers are ranked in place of their times
		SHOWS_SPEEDS = 64, // or for the sum of their speeds at some places
	};

	inline constexpr s32 NEUTRAL = -1;

	/// Stands for a time that has not been set yet, and for a distance there is no sense in giving.
	inline constexpr s32 NO_TIME = -1;
	inline constexpr s32 NO_GAP = INT32_MIN;

	/// Points holds this many positions around the player, each two signed 16-bit offsets (x high, y low). In a race it
	/// holds two values for each of Nearby cars, the player's first: the position on the track map, in hundredths of
	/// its pixels from its centre, and how far the car is ahead of the player.
	inline constexpr u32 POINT_COUNT = 64;

	/// After them, what only games with very many marks have. In Drakengard they are Nearby soldiers of the mission: each has its place
	/// on the map in 32767ths from the upper left corner, to the right in the upper 16 bits and down in the 15 below, and the lowest bit
	/// says whether it is a target. In Manhunt 2 there are Nearby marks of the radar, with MANHUNT_MARK_SIZE numbers each.
	inline constexpr u32 Crowd = Points + POINT_COUNT;
	inline constexpr u32 CROWD_COUNT = 384;
	inline constexpr u32 FRAME_SIZE = Crowd + CROWD_COUNT;
	using Frame = std::array<s32, FRAME_SIZE>;

	/// In a Grand Theft Auto game Points holds MARKER_SIZE values for each of Nearby markers of the game's radar instead,
	/// the ones to draw on top first: the position on the map in decimetres (east high, north low), and the colour (the
	/// upper 24 bits), MARKER_NEAR and the number of the game's icon. A marker without an icon has MARKER_PLAIN there, with
	/// its size (0 to 15, in the game's own unit) in the four bits below and its MarkerForm in the last two.
	inline constexpr u32 MARKER_SIZE = 2;
	inline constexpr u32 MARKER_COUNT = POINT_COUNT / MARKER_SIZE;

	/// Stands for Turned where that is in tenths of a degree, while a film runs or it cannot be told. The map stays as it was then.
	inline constexpr s32 KEEPS_TURN = 3600;

	/// Set for a marker that shows only while it is on the map. The others wait on the rim, in their direction.
	inline constexpr u32 MARKER_NEAR = 0x80;

	/// Set for a marker without an icon. The numbers of the icons are smaller than this.
	inline constexpr u32 MARKER_PLAIN = 0x40;

	/// The form of a marker without an icon: a triangle when what it marks is higher up or lower down than the player.
	enum class MarkerForm : u32
	{
		Square,
		Above,
		Below,
	};

	/// The panel for a disc whose own program is running, or None. The checksum tells revisions of a disc apart.
	Game Identify(std::string_view serial, u32 crc);

	/// The same for a disc whose checksum is not known but that has the serial of a supported one: the panel of the program in main
	/// memory if it is a copy of a supported program that was altered elsewhere, such as in its texts. None for another revision,
	/// and also as long as the program is not in memory yet.
	Game IdentifyCopy(std::string_view serial, std::span<const u8> memory);

	/// The names of Game, in its order.
	std::span<const char* const> GameNames();

	/// Reads one frame from main memory. Valid is 0 while the game has no player to show. In hardcore mode the whole
	/// frame stays empty, as if the game had no panel. Where the scenes of a game lie side by side, a player close to the
	/// border stays in the last one, so that its pictures are not loaded again at every step over it.
	Frame Sample(Game game, std::span<const u8> memory, bool hardcore, s32 last_scene = 0);

	/// The items of a game's own display that the panel can draw in their place. A set of them has a bit for each.
	enum class Item : u32
	{
		Map,
		Speed, // with the gear and the revs
		Rank,
		Lap,
		Times,
		Health,
		Stamina,
		Weapon,
		Foe, // the bar of the one he fights
		Money,
		Adrenaline,
		HeroPoints,
		Wanted,
		Clock,
		Ammunition,
		Heat,
		Energy,
		Magic,
		Rage,
		Size,
		Goal,
		Camouflage,
		Party,
		Compass,
		Turns, // the order in which everyone in a fight acts
		Altitude,
		Score,
		Style,
		Crew,
		Other, // something that no page draws, so that what goes with it stays too
	};

	constexpr u32 Bit(Item item) { return 1u << static_cast<u32>(item); }

	/// Takes items of a game's own display off its screen while the panel draws them, and puts them back. It writes to the
	/// game's memory between two of its instructions, so all of it belongs on the emulator thread. Which items can go,
	/// and how, is in the file of the game. An item that cannot stays on both screens.
	class OwnDisplay
	{
	public:
		bool HasWork(u32 items) const { return items || !m_taken.empty() || m_look_for_marks; }

		/// Once per field. Takes off those of `items` that are on the screen, but only while there are gauges to read, and
		/// puts back what it has taken off and the panel no longer draws. In hardcore mode the game keeps everything.
		/// Returns whether it wrote to memory, which it does only when something changes. For a player without the panel it
		/// does nothing at all.
		bool Update(Game game, std::span<u8> memory, u32 items, bool hardcore);

		/// Puts everything back, for a state that has to be the same as without the panel, or because the game goes on without
		/// one. The next Update takes it off again.
		void PutBack(Game game, std::span<u8> memory) { Update(game, memory, 0, false); }

		/// What was taken off before belongs to another state of the game. The new one can have been saved with items off.
		void OnStateLoaded()
		{
			m_taken.clear();
			m_look_for_marks = true;
		}

	private:
		/// A word that was written to and still hides something, with what it takes to put it back when the game cannot be asked.
		struct Taken
		{
			u32 items, address, bits, hidden, shown;
			u32 proof, proven; // see Switch
		};
		std::vector<Taken> m_taken;
		bool m_look_for_marks = false; // whether the marked words of a state that was loaded are still to be looked at
	};
} // namespace GamePanels
