// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The texts with a count in them, on a host with no plural translations of its own.

#include "Host.h"

#include "fmt/format.h"

#include <gtest/gtest.h>

TEST(HostPlural, TheWordsAfterTheNumberStay)
{
	EXPECT_EQ(fmt::format(TRANSLATE_PLURAL_FS("Achievements", "You have unlocked {} of %n achievements", "Achievement popup", 50), 3),
		"You have unlocked 3 of 50 achievements");
	EXPECT_EQ(TRANSLATE_PLURAL_STR("Hotkeys", "You cannot pause until another %n second(s) have passed.", "", 7),
		"You cannot pause until another 7 second(s) have passed.");
}

TEST(HostPlural, TheNumberAtTheStartOrTheEnd)
{
	EXPECT_EQ(TRANSLATE_PLURAL_STR("Test", "%n points", "", 400), "400 points");
	EXPECT_EQ(TRANSLATE_PLURAL_STR("Test", "points: %n", "", 400), "points: 400");
	EXPECT_EQ(TRANSLATE_PLURAL_STR("Test", "no number", "", 400), "no number");
}

TEST(HostPlural, EachPlaceGetsTheNumber)
{
	EXPECT_EQ(TRANSLATE_PLURAL_STR("Test", "of %n files, %n are new", "", 12), "of 12 files, 12 are new");
}
