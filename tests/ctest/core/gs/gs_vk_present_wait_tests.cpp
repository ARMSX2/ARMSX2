// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// When the Vulkan device waits for the frame before ahead of a present (GSDeviceVK::IsGPUBehind): while at least 5 of the
// last 8 presents found the submission of the present before them unfinished. Each present shifts in one bit, set for
// unfinished.

#include "GS/Renderers/Vulkan/GSDeviceVK.h"

#include <gtest/gtest.h>

namespace
{
u32 Present(u32 history, bool unfinished)
{
	return (history << 1) | (unfinished ? 1u : 0u);
}
} // namespace

TEST(GSVulkanPresentWait, StartsAtTheFifthUnfinishedPresentInARow)
{
	u32 history = 0;
	for (int i = 1; i <= 40; i++)
	{
		history = Present(history, true);
		EXPECT_EQ(GSDeviceVK::IsGPUBehind(history), i >= 5) << "present " << i;
	}
}

TEST(GSVulkanPresentWait, EndsAtTheFourthFinishedPresentInARow)
{
	u32 history = ~0u;
	for (int i = 1; i <= 40; i++)
	{
		history = Present(history, false);
		EXPECT_EQ(GSDeviceVK::IsGPUBehind(history), i < 4) << "present " << i;
	}
}

TEST(GSVulkanPresentWait, AHeavyFrameAndALightOneInTurnDoNotStartIt)
{
	// A 30 fps game presented at every vblank: the repeat finds the drawn frame unfinished, the drawn frame finds the
	// repeat finished.
	u32 history = 0;
	for (int i = 0; i < 40; i++)
	{
		history = Present(history, (i & 1) == 0);
		EXPECT_FALSE(GSDeviceVK::IsGPUBehind(history)) << "present " << i;
	}
}

TEST(GSVulkanPresentWait, OnlyTheLastEightPresentsCount)
{
	EXPECT_FALSE(GSDeviceVK::IsGPUBehind(0xFFFFFF0Fu));
	EXPECT_TRUE(GSDeviceVK::IsGPUBehind(0x0000001Fu));
	EXPECT_TRUE(GSDeviceVK::IsGPUBehind(0x000000F1u));
}
