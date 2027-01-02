// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/GamePanels.h"

namespace GamePanels
{
	/// Hitman: Blood Money (SLUS-21108). Values stored in Points[] and Crowd[].
	inline constexpr u32 HITMAN_FLAGS = 0; // bitfield of HITMAN_HAS_*
	inline constexpr u32 HITMAN_TENSION = 1; // 0..1000 threat/alert bar
	inline constexpr u32 HITMAN_DISGUISE = 2; // 0..1000 disguise/suspicion bar
	inline constexpr u32 HITMAN_VISIBILITY = 3; // 0..1000 visibility/cover bar
	inline constexpr u32 HITMAN_LEVEL = 4; // 0..12 mission index from ZLevelLinking, or -1
	inline constexpr u32 HITMAN_WITNESSES = 5; // active witnesses count
	inline constexpr u32 HITMAN_TARGETS_ALIVE = 6; // living targets on CIngameMap
	inline constexpr u32 HITMAN_TARGETS_TOTAL = 7; // total targets (living + eliminated) on CIngameMap
	inline constexpr u32 HITMAN_OBJ_DONE = 8; // completed non-hidden objectives
	inline constexpr u32 HITMAN_OBJ_TOTAL = 9;
	inline constexpr u32 HITMAN_WEAPON_NAME = 10, HITMAN_WEAPON_NAME_WORDS = 6; // 23 ASCII chars, 4 per s32
	inline constexpr u32 HITMAN_RATING = 16; // (eViolence << 4) | eNoise, 0..6 each (0 = Silent Assassin)
	inline constexpr u32 HITMAN_FLOOR = 17; // (levelIndex << 8) | (floorIndex + 1), triggers map floorplan reload
	inline constexpr u32 HITMAN_FLOOR_NAME = 18, HITMAN_FLOOR_NAME_WORDS = 6; // 23 ASCII chars from SMapGroup::szName
	static_assert(HITMAN_FLOOR_NAME + HITMAN_FLOOR_NAME_WORDS <= POINT_COUNT);

	inline constexpr u32 HITMAN_HAS_COMPASS = 1u << 0;
	inline constexpr u32 HITMAN_HAS_WEAPON = 1u << 1;
	inline constexpr u32 HITMAN_HAS_BULLETS = 1u << 2;
	inline constexpr u32 HITMAN_M13_ONLY_HEALTH = 1u << 3;

	/// Each live radar mark in Crowd[]: word 0 = (right_dm << 16) | (ahead_dm & 0xffff),
	/// word 1 = (facing_deg << 10) | (floor_rel << 6) | icon_type (CMapObject::EIconType 0..29).
	inline constexpr u32 HITMAN_MARK_SIZE = 2;
} // namespace GamePanels
