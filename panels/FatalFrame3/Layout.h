// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// Fatal Frame III. Pilot is who is played: 0 is Rei, 1 Miku and 2 Kei. Storey is the floor of the map: five of the manor from the lowest
	/// on, then three of the house, or -1. East and North are in tenths of the map's dots, and North grows downwards. Room is the number
	/// of the room in the game's table, or -1. Held is the film in the camera, from 0, or -1.
	/// Points has how each room is on the map, two bits each: 1 is known, 2 is where one has been. Then the same for the doors: 1 is open and
	/// 2 is closed. Then how many there are of each thing, a byte each. The first of each value is lowest.
	inline constexpr u32 TORMENTED_FLOORS = 8, TORMENTED_ROOMS = 125, TORMENTED_ROOMS_AT = 0;
	inline constexpr u32 TORMENTED_DOORS = 96, TORMENTED_DOORS_AT = TORMENTED_ROOMS_AT + (TORMENTED_ROOMS + 15) / 16;
	inline constexpr u32 TORMENTED_THINGS = 69, TORMENTED_THINGS_AT = TORMENTED_DOORS_AT + TORMENTED_DOORS / 16;
	/// The numbers of the doors in the house begin at 300. Here all are in one row.
	constexpr u32 TormentedDoor(u32 number) { return number >= 300 ? number - 220 : number < 80 ? number : TORMENTED_DOORS; }

	/// The kinds of signs that the numbers "marks" have for the map, each with this many rooms that it touches.
	enum TormentedSign : s32
	{
		TORMENTED_DOOR,
		TORMENTED_SAVE_POINT,
		TORMENTED_EXIT,
	};
	inline constexpr u32 TORMENTED_SIGN_ROOMS = 4;
	/// "names" has a row for each place, then for each room and then for each thing, with three letters to a number, by their places in the picture "letters".
	/// That has 21 of them in a row. "things" has the pictures of the things.
	inline constexpr u32 TORMENTED_PLACES = 19, TORMENTED_NAME_PARTS = 10;
	inline constexpr int TORMENTED_LETTER = 72, TORMENTED_THING = 96, TORMENTED_THING_COLUMNS = 12;
}
