// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// In Metal Gear Solid 2 Points holds GEAR_SIZE values each for the weapon and for the item he uses instead: the name, up to
	/// GEAR_NAME characters in ASCII, four to a value with the first lowest, and how many he has (high half) and can carry (low
	/// half, 0 where the game shows no such count). Then come up to MOST_OTHERS more gauges, OTHER_SIZE values each: the name, how
	/// full it is, in thousandths, and the colours of its empty and of its full end, 0xRRGGBB.
	inline constexpr u32 GEAR_SIZE = 4;
	inline constexpr u32 GEAR_NAME = 12;
	inline constexpr u32 OTHERS_AT = 2 * GEAR_SIZE;
	inline constexpr u32 OTHER_SIZE = GEAR_SIZE + 2;
	inline constexpr u32 MOST_OTHERS = 3;

	/// After these come Nearby marks on the radar and then Doors walls, BLIP_SIZE values each. A place on the radar is how far it
	/// is from its middle to the right (from bit 21) and down (from bit 10), both signed numbers of 11 bits in RADAR_STEP of the
	/// game's unit. The first value of a mark has its place, what it stands for (from bit 0: 0 for the player, 1 for one who has
	/// noticed nothing, 2 for one who fights, 3 for one who looks for him) and BlipLook. The second one has its field of view:
	/// where that looks (from bit 0, 4096 for a full turn, 0 is down on the radar and 1024 to the right), its angle (from bit 12, 16 for a full turn) and how far it goes (from bit 18, in RADAR_STEP). The two values of
	/// a wall have its ends, and the first one WallLook.
	inline constexpr u32 BLIPS_AT = OTHERS_AT + MOST_OTHERS * OTHER_SIZE;
	inline constexpr u32 BLIP_SIZE = 2;
	inline constexpr u32 MOST_BLIPS = 14;
	inline constexpr s32 RADAR_STEP = 10;

	enum BlipLook : u32
	{
		BLIP_FOUND = 4, // by a sensor
		BLIP_ALWAYS = 8, // it is on the radar whatever the state
		BLIP_ELSEWHERE = 16, // on another floor
		BLIP_NOISE = 32, // it can be heard
		BLIP_SEES = 64, // its field of view shows
		BLIP_AWAY = 128, // it is further away, in the direction of this place on the ellipse that just fits into the radar
	};

	enum WallLook : u32
	{
		WALL_LOCKED = 1,
		WALL_ELSEWHERE = 2,
	};

	/// What the radar of Metal Gear Solid 2 has on it, the bits of Radar.
	enum RadarShows : u32
	{
		RADAR_ON = 1, // it is on the game's screen, if only with the word for the phase
		RADAR_WALLS = 2,
		RADAR_MARKS = 4,
	};

	/// The states of alarm of Metal Gear Solid 2, in the game's own numbers. The radar works in the first and in Caution.
	enum class AlertPhase : s32
	{
		None,
		Alert,
		Evasion,
		Caution,
		Jammed,
	};
}
