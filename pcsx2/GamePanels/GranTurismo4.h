// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanelArt.h"
#include "GamePanels/GuestMemory.h"

namespace GamePanels
{
	bool ReadGranTurismo4(const Memory& m, Frame& f);

	/// Finds the outline of the track that is loaded. Each track has its own, so there is no checksum to know it by, and
	/// the game's description of the picture has to hold together instead.
	bool FindGranTurismo4Outline(std::span<const u8> memory, Texture& texture);
} // namespace GamePanels
