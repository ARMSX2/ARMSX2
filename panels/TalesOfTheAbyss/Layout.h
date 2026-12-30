// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// Where the party of Tales of the Abyss is.
	enum AbyssWhere : s32
	{
		ABYSS_WORLD = 1,
		ABYSS_TOWN, // or in a dungeon, or any place with a name
		ABYSS_FIGHT,
	};

	/// In Tales of the Abyss Points starts with this for each of Members.
	enum AbyssMember : u32
	{
		ABYSS_HEALTH, // left (high half) and at most
		ABYSS_TECH, // the same for TP
		ABYSS_NEXT, // how many points of experience the next level takes, or 0
		ABYSS_STATES, // a bit for each AbyssState, who it is (from ABYSS_WHO_SHIFT, 1 is Luke), the level, and the overlimit in percent
		ABYSS_MEMBER_SIZE,
	};
	inline constexpr u32 ABYSS_PARTY = 7;
	inline constexpr u32 ABYSS_WHO_SHIFT = 12, ABYSS_LEVEL_SHIFT = 16, ABYSS_LIMIT_SHIFT = 24;
	inline constexpr u32 ABYSS_SHORT_HAIR = 8; // who it is after Luke has cut his hair, which gives him another picture

	/// What is the matter with somebody, in the order in which the game shows it in a fight. The picture "states" has a sign for
	/// each in this order, ABYSS_STATE_SIDE pixels wide. Who has fallen has no HP.
	enum class AbyssState : u32
	{
		Seal,
		Weak,
		Virus,
		Paralysis,
		Poison,
		Stone,
		Burden,
		Attack,
		Defence,
		FonicDefence,
		FonicAttack,
		Speed,
		Count,
	};
	inline constexpr u32 ABYSS_STATE_SIDE = 22;

	/// Then how many there are of the items that are of use in a fight, four to a value with the first lowest: the numbers 1 to 20
	/// of the game, then 40 to 43.
	inline constexpr u32 ABYSS_ITEMS_AT = ABYSS_PARTY * ABYSS_MEMBER_SIZE;
	inline constexpr u32 ABYSS_ITEMS = 24, ABYSS_FIRST_ITEMS = 20, ABYSS_SECOND_ITEM = 40;
	inline constexpr u32 ABYSS_REST = ABYSS_ITEMS_AT + ABYSS_ITEMS / 4;

	/// The rest goes by AbyssPlace. Outside of a fight it is the name of the place, in ASCII, four characters to a value with the
	/// first lowest, up to a 0 or to the end; a bit for each row of the picture "places" that the map of the game shows; and what
	/// the party cooked last: the number of the recipe, who cooked, whether it can cook again, and from bit ABYSS_LARDER_SHIFT on
	/// a bit for each of the ingredients that it has, by their order in the picture "recipes". Then where the ship that flies
	/// stands on the map, like East (from bit 16) and North, or 0 without one.
	inline constexpr u32 ABYSS_NAME_AT = ABYSS_REST, ABYSS_NAME_SIZE = 12;
	inline constexpr u32 ABYSS_MARKS_AT = ABYSS_NAME_AT + ABYSS_NAME_SIZE, ABYSS_MARK_WORDS = 2;
	inline constexpr u32 ABYSS_COOK_AT = ABYSS_MARKS_AT + ABYSS_MARK_WORDS;
	inline constexpr u32 ABYSS_COOK_SHIFT = 8, ABYSS_LARDER_SHIFT = 16, ABYSS_INGREDIENTS = 4;
	inline constexpr s32 ABYSS_SATED = 1 << 12;
	inline constexpr u32 ABYSS_SHIP_AT = ABYSS_COOK_AT + 1;

	/// In a fight it is the artes of Selected: four for the button alone and with a direction (up, down, to the side), and four for
	/// the right stick (up, down, left, right). Each has its number, from ABYSS_CHANGED_SHIFT on the one that it becomes in a
	/// field of fonons, once the player has seen that, what it costs, and who does it. Then comes the foe that Selected aims at: its
	/// name like that of a place, and an AbyssFoe.
	inline constexpr u32 ABYSS_ARTES_AT = ABYSS_REST, ABYSS_ARTES = 8;
	inline constexpr u32 ABYSS_CHANGED_SHIFT = 10, ABYSS_COST_SHIFT = 20, ABYSS_BY_SHIFT = 28;
	inline constexpr u32 ABYSS_FOE_NAME_AT = ABYSS_ARTES_AT + ABYSS_ARTES, ABYSS_FOE_NAME_SIZE = 9;
	inline constexpr u32 ABYSS_FOE_AT = ABYSS_FOE_NAME_AT + ABYSS_FOE_NAME_SIZE;
	enum AbyssFoe : u32
	{
		ABYSS_FOE_LEFT, // its HP, and the most of them, or 0 for both as long as the game keeps them to itself
		ABYSS_FOE_MOST,
		ABYSS_FOE_KNOWN, // two bits for each element: 1 for one that it is weak against, 2 for one that it resists, 0 when not known
		ABYSS_FOE_SIZE,
	};
	inline constexpr u32 ABYSS_ELEMENTS = 6; // earth, water, fire, wind, light and dark
}
