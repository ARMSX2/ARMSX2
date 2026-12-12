// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The readback kick's in-pass spacing (GSDeviceVK::ReadbackKickSpacing): in a frame near a readback, the Vulkan device
// ends the pass and submits every eighth of the previous frame's draws, never closer than READBACK_KICK_DRAWS. An idle
// vsync presents with no draws; if it reset the spacing to the floor, the frame after it would be cut into passes of 64
// draws (The Getaway records about 7,800 a frame).

#include "GS/Renderers/Vulkan/GSDeviceVK.h"

#include <gtest/gtest.h>

namespace
{
constexpr u32 kFloor = GSDeviceVK::READBACK_KICK_DRAWS;
} // namespace

TEST(GSVulkanReadbackKick, TheSpacingIsAnEighthOfTheLastFrame)
{
	EXPECT_EQ(GSDeviceVK::ReadbackKickSpacing(kFloor, 7830), 978u);
	EXPECT_EQ(GSDeviceVK::ReadbackKickSpacing(kFloor, 8 * 1024), 1024u);
	EXPECT_EQ(GSDeviceVK::ReadbackKickSpacing(978, 8 * 1024 + 7), 1024u);
}

TEST(GSVulkanReadbackKick, AShortFrameKicksNoCloserThanTheFloor)
{
	EXPECT_EQ(kFloor, 64u);
	EXPECT_EQ(GSDeviceVK::ReadbackKickSpacing(978, 1), kFloor);
	EXPECT_EQ(GSDeviceVK::ReadbackKickSpacing(978, 8 * kFloor - 1), kFloor);
	EXPECT_EQ(GSDeviceVK::ReadbackKickSpacing(978, 8 * kFloor + 8), kFloor + 1);
}

TEST(GSVulkanReadbackKick, APresentWithNoDrawsKeepsTheSpacing)
{
	EXPECT_EQ(GSDeviceVK::ReadbackKickSpacing(978, 0), 978u);
	EXPECT_EQ(GSDeviceVK::ReadbackKickSpacing(kFloor, 0), kFloor);
}

TEST(GSVulkanReadbackKick, TheLargestFrameDoesNotWrap)
{
	EXPECT_EQ(GSDeviceVK::ReadbackKickSpacing(kFloor, 0xFFFFFFFFu), 0xFFFFFFFFu / 8);
}

static_assert(GSDeviceVK::ReadbackKickSpacing(GSDeviceVK::READBACK_KICK_DRAWS, 0) == GSDeviceVK::READBACK_KICK_DRAWS);
