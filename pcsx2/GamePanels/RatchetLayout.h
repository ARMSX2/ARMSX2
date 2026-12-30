// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// In Ratchet & Clank Points holds this many values for each of Weapons weapons instead, in the order of the game's
	/// menu: the rounds it has left (high half) and at most (low half, 0 for one that needs none), and then its number in
	/// the game (from bit 16), its version (from bit 8, the first is 1) and how far it is to the next one in percent (100
	/// at the last). East and North are the player's place on the area's map there, in hundredths of its pixels from its
	/// centre, and Facing counts from the map's top.
	inline constexpr u32 GUN_SIZE = 2;
}
