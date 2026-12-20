// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "SPU2/spu2.h"

#include <gtest/gtest.h>

using Mode = LimiterModeType;

TEST(SPU2VolumeSlot, NormalPlayAtAnyNominalSpeedUsesTheStandardVolume)
{
	EXPECT_TRUE(SPU2::UsesStandardVolume(Mode::Nominal, 1.0f));
	EXPECT_TRUE(SPU2::UsesStandardVolume(Mode::Nominal, 1.001f)); // synced to the host refresh
	EXPECT_TRUE(SPU2::UsesStandardVolume(Mode::Nominal, 0.9f)); // a 90% speed limit
	EXPECT_TRUE(SPU2::UsesStandardVolume(Mode::Nominal, 2.0f)); // a 200% speed limit
}

TEST(SPU2VolumeSlot, TurboSlowMotionUnlimitedAndFastBootUseTheFastForwardVolume)
{
	EXPECT_FALSE(SPU2::UsesStandardVolume(Mode::Turbo, 2.0f));
	EXPECT_FALSE(SPU2::UsesStandardVolume(Mode::Turbo, 1.0f)); // turbo set to 100%
	EXPECT_FALSE(SPU2::UsesStandardVolume(Mode::Slomo, 0.5f));
	EXPECT_FALSE(SPU2::UsesStandardVolume(Mode::Slomo, 1.0f)); // slow motion set to 100%
	EXPECT_FALSE(SPU2::UsesStandardVolume(Mode::Unlimited, 0.0f));
	EXPECT_FALSE(SPU2::UsesStandardVolume(Mode::Nominal, 0.0f)); // fast boot
}

TEST(SPU2VolumeSlot, AModeChangeAtTheSameSpeedStillMovesTheSlot)
{
	// What UpdateTargetSpeed compares when the target speed does not change.
	const auto moves = [](Mode from, Mode to, float speed) {
		return SPU2::UsesStandardVolume(from, speed) != SPU2::UsesStandardVolume(to, speed);
	};
	EXPECT_TRUE(moves(Mode::Nominal, Mode::Turbo, 2.0f)); // Speed Limit 200%, then Turbo x2
	EXPECT_TRUE(moves(Mode::Turbo, Mode::Nominal, 2.0f));
	EXPECT_TRUE(moves(Mode::Nominal, Mode::Slomo, 1.0f));
	EXPECT_TRUE(moves(Mode::Nominal, Mode::Turbo, 1.0f));
	EXPECT_FALSE(moves(Mode::Turbo, Mode::Unlimited, 0.0f));
}
