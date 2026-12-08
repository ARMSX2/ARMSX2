// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "common/MemorySettingsInterface.h"

#include <gtest/gtest.h>

TEST(MemorySettingsInterface, SetKeyValueListMakesASectionItDoesNotHave)
{
	// As the INI form does: the section's lines are the list, whether or not it had any before.
	MemorySettingsInterface si;
	si.SetKeyValueList("New", {{"a", "1"}, {"b", "2"}});
	EXPECT_EQ(si.GetStringValue("New", "a"), "1");
	EXPECT_EQ(si.GetStringValue("New", "b"), "2");

	si.SetKeyValueList("New", {{"c", "3"}});
	EXPECT_EQ(si.GetKeyValueList("New").size(), 1u);
	EXPECT_EQ(si.GetStringValue("New", "c"), "3");
}
