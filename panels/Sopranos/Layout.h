// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// What Points holds in The Sopranos. The bars are in thousandths.
	enum SopranosValue : u32
	{
		SOPRANOS_HEALTH,
		SOPRANOS_HEALTH_FLASHES, // this moment, as it does when there is little of it
		SOPRANOS_RESPECT,
		SOPRANOS_RESPECT_FLASHES,
		SOPRANOS_STARS,
		SOPRANOS_HAS_GUN,
		SOPRANOS_ROUNDS, // or -1 when the game says nothing of them
		SOPRANOS_FOE, // or -1 without one
		SOPRANOS_FOE_FLASHES,
		SOPRANOS_MONEY,
	};
}
