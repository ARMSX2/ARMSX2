// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// What Points has in The Return of the King.
	enum KingValue : u32
	{
		KING_HERO, // Gandalf, Aragorn, Gimli, Sam, Legolas, Frodo, Pippin, Merry, Faramir
		KING_WEAPON, // a staff, Aragorn's sword, an axe, a bow, another sword, and those of Sam, Faramir, Merry and Pippin, or -1
		KING_HEALTH, // in thousandths, like the next two
		KING_MOMENTUM, // how much of the ring is full, for hitting without being hit
		KING_EXPERIENCE, // how much of the way to the next level is done
		KING_ARROWS, // or whatever else he can throw or shoot, or -1
		KING_POINTS, // or -1
		KING_NEEDED, // for the next level, or -1
		KING_VALUES,
	};
}
