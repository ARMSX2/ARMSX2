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

TEST(RumbleRelay, AHeldLevelIsSentAgainBeforeAndroidEndsIt)
{
	// Android ends a vibration three seconds after it was sent (RUMBLE_MS in NativeApp.java).
	RumbleRelay relay;
	double sent = 100.0;
	ASSERT_TRUE(relay.Set(0, 0.5f, 1.0f, sent));
	int again = 0;
	for (double now = sent; now < 110.0; now += 1.0 / 60.0)
	{
		if (relay.Set(0, 0.5f, 1.0f, now))
		{
			EXPECT_GE(now - sent, 1.0) << "sent more often than needed";
			sent = now;
			again++;
		}
		ASSERT_LT(now - sent, 2.9) << "silent at " << now - 100.0 << " s";
	}
	EXPECT_GE(again, 3);
}

TEST(RumbleRelay, AMotorThatIsOffIsNotSentAgain)
{
	RumbleRelay relay;
	EXPECT_TRUE(relay.Set(0, 0.5f, 0.0f, 100.0));
	EXPECT_TRUE(relay.Set(0, 0.0f, 0.0f, 101.0));
	EXPECT_FALSE(relay.Set(0, 0.0f, 0.0f, 110.0));
}

TEST(RumbleRelay, APauseStopsTheMotorsAndTheNextPollStartsThemAgain)
{
	RumbleRelay relay;
	ASSERT_TRUE(relay.Set(0, 0.5f, 0.0f, 100.0));
	ASSERT_TRUE(relay.Set(1, 0.0f, 1.0f, 100.0));
	EXPECT_TRUE(relay.Stop(0));
	EXPECT_TRUE(relay.Stop(1));
	EXPECT_FALSE(relay.Stop(0)) << "stopped already";
	EXPECT_FALSE(relay.Stop(2)) << "never ran";
	// The game holds the levels it had before the pause.
	EXPECT_TRUE(relay.Set(0, 0.5f, 0.0f, 100.5));
	EXPECT_TRUE(relay.Set(1, 0.0f, 1.0f, 100.5));
}

TEST(RumbleRelay, AGameThatTurnsTheMotorOffAfterAPauseSendsNothing)
{
	RumbleRelay relay;
	ASSERT_TRUE(relay.Set(0, 0.5f, 0.0f, 100.0));
	ASSERT_TRUE(relay.Stop(0));
	EXPECT_FALSE(relay.Set(0, 0.0f, 0.0f, 101.0));
}
