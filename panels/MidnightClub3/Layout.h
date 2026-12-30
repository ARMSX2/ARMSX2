// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// Midnight Club 3 has markers and a table like Need for Speed, and its map is a square of ROAD_MAP as well. Event is the
	/// game's own number of the kind of race: 1 to 3 is driving around, 4 to 6 has checkpoints in any order, and 7 to 9, 18, 21
	/// and 22 in their order. Dial is the speed at the end of the dial. Clip and Magazine are bottles of nitrous, and Nitrous is what
	/// is left of the one that is being used. Boost is in thousandths, of the slipstream or with Turbo of the start with spinning
	/// wheels. Style is the special move, from 1: zone, agro and roar, with Special for how many of them he has, up to 5,
	/// Adrenaline for how much of the next, and Raging for 1 and what is left of the one that is being used. Condition is in
	/// percent, and the table has no gaps. Gate is the number of the next checkpoint, from 0, or in a race with any order how many
	/// are behind him, which have a bit each in Beaten and Unexplored. The numbers "course" have a row for each checkpoint: its
	/// place, east and north, 1 for the finish of a race without laps, and 0. Those of "places" have the place of what waits for him
	/// in the city, a MidnightClubPlace, and 1 for the race of a club that his car is made for. "signs" is a row of cells with the
	/// signs of the last three, and of a club's race for his car and for others. Where he drives alone for a time to beat, in
	/// GoldTime, the points from BOARD_AT on have the time of each lap in place of a table, or 0.
	enum class MidnightClubPlace : s32
	{
		CityRace,
		Hookman,
		ClubRace,
		Garage,
		Tournament,
		Transport,
	};
}
