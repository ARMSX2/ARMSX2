// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// Where the player of Valkyrie Profile 2 is.
	enum Vp2Place : s32
	{
		VP2_FIELD = 1, // a town or the map of the world
		VP2_DUNGEON,
		VP2_FIGHT,
	};

	/// How many lines the pictures "people", "effects", "places", "items", "skills", "attacks" and "foes" of Valkyrie Profile 2 have, which hold
	/// the game's names by its own numbers, and behind the attacks the spells: three numbers and then a text, three characters to a number with the first lowest.
	inline constexpr u32 VP2_PEOPLE = 57, VP2_EFFECTS = 88, VP2_ROOMS = 469, VP2_ITEMS = 704, VP2_SKILLS = 51, VP2_ATTACKS = 304, VP2_SPELLS = 24, VP2_FOE_NAMES = 640;

	/// In Valkyrie Profile 2 Points starts with this for each of Members, in the order of their buttons.
	enum Vp2Member : u32
	{
		VP2_HEALTH, // left
		VP2_HEALTH_CAP,
		VP2_NEXT, // the points of experience that are missing for the next level
		VP2_WHO, // the number of the name, the level (from bit VP2_LEVEL_SHIFT), the button (from VP2_BUTTON_SHIFT), the ailments (from VP2_ILL_SHIFT), a bit each
		VP2_MEMBER_SIZE,
	};
	inline constexpr u32 VP2_PARTY = 4;
	inline constexpr u32 VP2_LEVEL_SHIFT = 8, VP2_BUTTON_SHIFT = 16, VP2_ILL_SHIFT = 24;

	/// Then what the sealstones do that the party holds, and what those do that work on this room: the number of the effect, a byte
	/// each, 0 for none. A stone has one or two effects.
	inline constexpr u32 VP2_HELD_AT = VP2_PARTY * VP2_MEMBER_SIZE;
	inline constexpr u32 VP2_HELD = 8;
	inline constexpr u32 VP2_AROUND_AT = VP2_HELD_AT + VP2_HELD / 4;
	inline constexpr u32 VP2_AROUND = 16;

	/// The rest goes by where he is. In a dungeon it starts with a bit for each room of the map that he has been in, in the order of
	/// the picture "rooms". Then come Nearby foes in his room, two values each: the left edge (high half) and the feet, and the width
	/// (high half) and the height, all in the room's unit.
	inline constexpr u32 VP2_REST = VP2_AROUND_AT + VP2_AROUND / 4;
	inline constexpr u32 VP2_MAP_ROOMS = 64;
	inline constexpr u32 VP2_BODIES_AT = VP2_REST + VP2_MAP_ROOMS / 32;
	inline constexpr u32 VP2_BODIES = 12;

	/// In a fight it starts with two values for each of Members: where he stands, across (high half) and down the battlefield in its own
	/// unit, and which way he looks, in degrees clockwise from the upper edge.
	inline constexpr u32 VP2_STANDS_AT = VP2_REST;
	/// Then comes this for each of Nearby.
	inline constexpr u32 VP2_FOES_AT = VP2_STANDS_AT + VP2_PARTY * 2;
	inline constexpr u32 VP2_FOES = 8;
	enum Vp2Foe : u32
	{
		VP2_FOE_AT, // as for the party
		VP2_FOE_LOOKS, // which way, and how wide what he sees is, in degrees (from bit 9)
		VP2_FOE_REACH, // how far he sees (high half) and from where on
		VP2_FOE_WHO, // the number of the name and what is left of his health, of 1000 (high half)
		VP2_FOE_SIZE,
	};
	static_assert(VP2_FOES_AT + VP2_FOES * VP2_FOE_SIZE <= 64);
}
