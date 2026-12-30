// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	// In Final Fantasy X Points holds this for each of Members characters, the ones who fight first, and then what a fight or the
	// place has. Selected is the one whose command is being chosen, or -1. East and North are his place on the floor in the
	// unit of the picture "floor", and Facing is where he looks on it. Scene stands for the floor, or is 0 without a map.
	enum FantasyMember : u32
	{
		FANTASY_NAME, // FANTASY_NAME_SIZE * 4 characters in Latin-1, four to a value with the first lowest
		FANTASY_HEALTH = 2, // with the overdrive in percent from bit 17, the sphere levels from bit 24 and FANTASY_FRONT
		FANTASY_HEALTH_CAP, // with the bits of the FantasyEffect from Scan on from bit 17
		FANTASY_MAGIC, // left (high half) and at most (low half)
		FANTASY_STATES, // a bit for each FantasyEffect before Scan, and from bit 25 whose face it is
		FANTASY_MEMBER_SIZE,
	};
	inline constexpr u32 FANTASY_NAME_SIZE = 2;
	inline constexpr u32 FANTASY_PARTY = 7;
	inline constexpr s32 FANTASY_MOST_HEALTH = 99999, FANTASY_MOST_MAGIC = 9999;

	/// Whose face a character has, from 1: the seven of the party in the game's own order, a guest, and the ten aeons, for
	/// which the game has one picture. Then comes the one it shows of Rikku until the party knows her.
	inline constexpr u32 FANTASY_CHARACTERS = 18, FANTASY_RIKKU = 7, FANTASY_MASKED = 19;

	/// Set for a character who fights now.
	inline constexpr u32 FANTASY_FRONT = 1u << 31;

	/// What can be the matter with a character, in the game's own order. Its fight has them in three groups.
	enum class FantasyEffect : u32
	{
		Down,
		Zombie,
		Petrified,
		Poison,
		PowerBreak,
		MagicBreak,
		ArmorBreak,
		MentalBreak,
		Confused,
		Berserk,
		Provoked,
		Threatened,
		Sleep, // from here on for some turns only
		Silence,
		Darkness,
		Shell,
		Protect,
		Reflect,
		NulTide,
		NulBlaze,
		NulShock,
		NulFrost,
		Regen,
		Haste,
		Slow,
		Scan, // from here on what the third group has
		DistilPower,
		DistilMana,
		DistilSpeed,
		Nameless, // the game has nothing here
		DistilAbility,
		Shield,
		Boost,
		Eject,
		AutoLife,
		Curse,
		Defend,
		Guard,
		Sentinel,
		Doom,
	};
	inline constexpr u32 FANTASY_STATE_COUNT = static_cast<u32>(FantasyEffect::Scan);

	/// Outside a fight, the name of the place, like that of a character, and then Nearby marks of the game's small map. A mark
	/// has its colour in the four highest bits, the number of one in the game's own list, then its FantasyMark in two, and then
	/// its place in two signed numbers of 13 bits, to the east and to the north, in units of FANTASY_MARK_UNIT.
	inline constexpr u32 FANTASY_REST = FANTASY_PARTY * FANTASY_MEMBER_SIZE;
	inline constexpr u32 FANTASY_PLACE_SIZE = 8;
	inline constexpr u32 FANTASY_MARKS = FANTASY_REST + FANTASY_PLACE_SIZE;
	inline constexpr s32 FANTASY_MARK_UNIT = 8;

	enum class FantasyMark : u32
	{
		Square,
		Disc,
		Goal, // waits on the rim of the map when it is farther away
	};

	/// In a fight, two turns to a value with the earlier one in the lower half, FANTASY_TURNS in all: 0 for none, whose face it
	/// is, or FANTASY_ENEMY with what the game has on its mark for this enemy: a FantasyBadge (from bit 8), the number on it
	/// (from bit 4, 0 is A or 1) and which of the names after the turns it has (FANTASY_NAMELESS for none of them). A name can be
	/// empty: International in Japanese has names in letters that the reader does not know.
	inline constexpr u32 FANTASY_TURNS = 12;
	inline constexpr u32 FANTASY_ENEMY = 1 << 15;
	inline constexpr u32 FANTASY_NAMELESS = 15;
	inline constexpr u32 FANTASY_FOES = FANTASY_REST + FANTASY_TURNS / 2;
	inline constexpr u32 FANTASY_FOE_COUNT = 4;
	inline constexpr u32 FANTASY_FOE_SIZE = 4;

	enum class FantasyBadge : u32
	{
		Plain,
		Letter, // one of several, or of any that are no boss
		Boss,
		BossPart, // with a number
		Fighter, // a human one
	};
}
