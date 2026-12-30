// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// Okami. Health and Capacity are the solar energy, OKAMI_SUN for each sun, Magic and MagicCap the ink, OKAMI_INK_POT for each
	/// pot, and Stamina and StaminaCap what is in the astral pouches, OKAMI_POUCH for each. Experience is the praise, Orbs are the
	/// stray beads, Special the demon fangs, and Powers has a bit for each technique of the brush, in the order of the pictures
	/// "strokes" and "plates". Held and Equipped are the divine instruments, from 1, or 0, and Weapons the numbers of the OKAMI_IN_USE
	/// artifacts in use, 8 bits each. Scene is the number of a map, or 0. East and North are in the game's own unit, and Indoors says
	/// that the wolf has no place on this map. Chapter is the name of the place, from 1, or 0. In a dungeon RoomsShown says whether
	/// its map has been found, and Room is the number of the part of it that the wolf is in, or -1.
	inline constexpr s32 OKAMI_SUN = 300, OKAMI_INK_POT = 0x3c00, OKAMI_POUCH = 200;
	inline constexpr u32 OKAMI_TECHNIQUES = 15;
	inline constexpr u32 OKAMI_IN_USE = 3;

	/// Points has the Nearby marks on the map first: an OkamiMark (from bit 28 on), then x and z, 14 bits each, in
	/// OKAMI_MARK_UNIT of the game's units.
	enum class OkamiMark : u32
	{
		Goal,
		Done, // a goal that is reached
		Mirror, // where the game can be saved
		GreatMirror,
		Spring,
		Cat,
		Lock, // a door of a dungeon that is locked
	};
	inline constexpr u32 OKAMI_MARKS = 16;
	inline constexpr float OKAMI_MARK_UNIT = 4;

	/// Then which parts of a dungeon the wolf has been in, a bit for each number that "area" has for a part, and then the Goals: which text
	/// of the picture "goals" says what there is to do.
	inline constexpr u32 OKAMI_SEEN_AT = OKAMI_MARKS;
	inline constexpr u32 OKAMI_GOALS_AT = OKAMI_SEEN_AT + 2;
	inline constexpr u32 OKAMI_GOALS = 5;

	/// And a bit for each of the places with a name that the wolf has been to and can go to now, by the second number that "ways" has for
	/// each way out of a place. The first one is the name's.
	inline constexpr u32 OKAMI_BEEN_AT = OKAMI_GOALS_AT + OKAMI_GOALS;

	/// How many parts the map of a dungeon has at most.
	inline constexpr u32 OKAMI_PARTS = 9;

	/// The picture "names" has a row for the name of each item and then of each place, and "goals" one for each goal with its title
	/// and its text. There are three characters to a number, and '\n' ends a line.
	inline constexpr u32 OKAMI_ITEMS = 0xd0, OKAMI_PLACES = 0x39, OKAMI_NAME_PARTS = 12;
	inline constexpr u32 OKAMI_GOAL_TEXTS = 0x5b, OKAMI_TEXT_PARTS = 330;
	inline constexpr u32 OKAMI_ICONS = 78, OKAMI_ICON_COLUMNS = 10, OKAMI_TECHNIQUE_COLUMNS = 5;
	inline constexpr int OKAMI_LETTER = 40, OKAMI_LETTER_COLUMNS = 16;
}
