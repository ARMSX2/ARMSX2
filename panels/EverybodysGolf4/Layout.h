// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// What Points holds in Everybody's Golf 4.
	inline constexpr u32 EVERYBODYS_GOLF_PLAYERS = 2, EVERYBODYS_GOLF_CLUBS = 14, EVERYBODYS_GOLF_PUTTER = 13;
	enum EverybodysGolfValue : u32
	{
		EVERYBODYS_GOLF_PARTS, // what the game shows now, a EverybodysGolfPart each
		EVERYBODYS_GOLF_HOLE,
		EVERYBODYS_GOLF_PAR,
		EVERYBODYS_GOLF_HANDICAP, // of the hole, or 0
		EVERYBODYS_GOLF_LENGTH, // in yards
		EVERYBODYS_GOLF_WIND, // in metres a second
		EVERYBODYS_GOLF_WIND_ANGLE, // where it blows to on the screen, in tenths of a degree clockwise from ahead
		EVERYBODYS_GOLF_HEIGHT, // the game's own text of up to 8 letters, in two values
		EVERYBODYS_GOLF_CLUB = EVERYBODYS_GOLF_HEIGHT + 2, // from the 1 wood on, with EVERYBODYS_GOLF_PUTTER last
		EVERYBODYS_GOLF_RANGE, // in yards, or in metres (US: feet) for the putter
		EVERYBODYS_GOLF_LEFT, // to the hole, in a EverybodysGolfUnit
		EVERYBODYS_GOLF_LEFT_UNIT,
		EVERYBODYS_GOLF_FLIGHT, // how far the ball has come, in hundredths of a yard, or of a metre (US: foot) for the putter
		EVERYBODYS_GOLF_PLAYERS_FIRST, // a EverybodysGolfPlayerValue each
	};

	enum EverybodysGolfPart : s32
	{
		EVERYBODYS_GOLF_HAS_HOLE = 1,
		EVERYBODYS_GOLF_HAS_HEIGHT = 2,
		EVERYBODYS_GOLF_HAS_WIND = 4,
		EVERYBODYS_GOLF_WIND_IS_SECRET = 8, // the game has a question mark for its speed
		EVERYBODYS_GOLF_HAS_CLUB = 0x10,
		EVERYBODYS_GOLF_HAS_LEFT = 0x20,
		EVERYBODYS_GOLF_HAS_FLIGHT = 0x40,
		EVERYBODYS_GOLF_HAS_PLAYERS = 0x80,
	};

	enum EverybodysGolfUnit : s32
	{
		EVERYBODYS_GOLF_YARDS,
		EVERYBODYS_GOLF_YARD_TENTHS,
		EVERYBODYS_GOLF_METRES,
		EVERYBODYS_GOLF_METRE_TENTHS,
		EVERYBODYS_GOLF_CENTIMETRES,
		EVERYBODYS_GOLF_FEET,
		EVERYBODYS_GOLF_FOOT_TENTHS,
	};

	enum EverybodysGolfPlayerValue : u32
	{
		EVERYBODYS_GOLF_LOOK, // 0, or a EverybodysGolfLook each
		EVERYBODYS_GOLF_SCORE, // the holes he is up in a match, or the strokes above par
		EVERYBODYS_GOLF_STROKES, // on this hole, with the one he is about to play, or 0
		EVERYBODYS_GOLF_POINTS,
		EVERYBODYS_GOLF_RANK, // in a tournament, or 0
		EVERYBODYS_GOLF_PLAYER_VALUES,
	};

	enum EverybodysGolfLook : s32
	{
		EVERYBODYS_GOLF_IS_SHOWN = 1,
		EVERYBODYS_GOLF_IS_NOW = 2, // it is his turn
		EVERYBODYS_GOLF_IS_IN = 4, // he is done with the hole
		EVERYBODYS_GOLF_IS_MATCH = 8,
		EVERYBODYS_GOLF_HAS_POINTS = 0x10,
	};
}
