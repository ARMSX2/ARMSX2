// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Which motor levels go on to Android's vibrators, which are told only what is new.

#include "Input/AndroidNativeRumble.h"

#include <gtest/gtest.h>

TEST(RumbleRelay, ALevelIsSentWhenItChanges)
{
	RumbleRelay relay;
	EXPECT_FALSE(relay.Set(0, 0.0f, 0.0f, 100.0)) << "the motors are off to begin with";
	EXPECT_TRUE(relay.Set(0, 0.5f, 0.0f, 100.0));
	EXPECT_FALSE(relay.Set(0, 0.5f, 0.0f, 100.016));
	EXPECT_TRUE(relay.Set(0, 0.5f, 1.0f, 100.033));
	EXPECT_TRUE(relay.Set(0, 0.0f, 0.0f, 100.05));
	EXPECT_FALSE(relay.Set(0, 0.0f, 0.0f, 100.066));
}

TEST(RumbleRelay, EachPadHasItsOwnLevels)
{
	RumbleRelay relay;
	EXPECT_TRUE(relay.Set(0, 0.5f, 0.0f, 100.0));
	EXPECT_TRUE(relay.Set(1, 0.5f, 0.0f, 100.0));
	EXPECT_FALSE(relay.Set(0, 0.5f, 0.0f, 100.016));
}
