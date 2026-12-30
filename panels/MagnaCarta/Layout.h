// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// In Magna Carta Points begins with two numbers for each member of the party: who it is, by the game's own number, from bit 8 on the
	/// level, from bit 16 on the experience for the next level in percent, and MAGNA_FIGHTS; and then health, with the most of it in the high
	/// half. After them there is the name of the place, four letters to a value with the first lowest. Then it has what the small map shows,
	/// two numbers for each: its place like East (high half) and North, and what it is with its direction like Facing from bit 8 on.
	/// In a fight there is more about each of those who fight, in the same order and in place of the map: the element of the skill that is
	/// chosen, from 1 on, with bits of MagnaSkill; the name of the skill and that of the style.
	inline constexpr u32 MAGNA_MEMBERS = 11, MAGNA_PERSON_SIZE = 2;
	inline constexpr u32 MAGNA_TEXT_AT = MAGNA_MEMBERS * MAGNA_PERSON_SIZE, MAGNA_TEXT_SIZE = 6;
	inline constexpr u32 MAGNA_MARK_AT = MAGNA_TEXT_AT + MAGNA_TEXT_SIZE, MAGNA_MARK_SIZE = 2, MAGNA_MARKS = 18, MAGNA_KINDS = 9;
	inline constexpr u32 MAGNA_FIGHTS = 1 << 24; // is one of the up to three who fight
	inline constexpr u32 MAGNA_FIGHTERS = 3, MAGNA_FIGHTER_AT = MAGNA_MARK_AT, MAGNA_FIGHTER_SIZE = 11, MAGNA_NAME_SIZE = 5;
	enum MagnaSkill : s32
	{
		MAGNA_CROSS = 1 << 4, // the first of its three buttons is cross and not circle, and in the next two bits the others
		MAGNA_KNOWN = 1 << 7, // the game shows which buttons they are
		MAGNA_CHOSEN = 1 << 8, // the one that the player moves
	};
	inline constexpr u32 MAGNA_ELEMENTS = 8, MAGNA_FACES = 13;
	inline constexpr std::string_view MAGNA_LETTERS = " !\"#$%&'()*+,-./0123456789:;<=>?@ABCDEFGHIJKLMNOPQRSTUVWXYZ[\\]^_`abcdefghijklmnopqrstuvwxyz{|}~";
}
