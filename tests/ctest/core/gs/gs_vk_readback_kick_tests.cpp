// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The readback kick's in-pass spacing (GSDeviceVK::ReadbackKickSpacing): in a frame near a readback, the Vulkan device
// ends the pass and submits every N draws, N = sqrt(D * k / w) for D draws a frame, k the GS thread's time for one kick
// and w the readback wait owed to each draw unfinished at the read. The cases are The Getaway's measured cells: about
// 7,830 draws a frame, a kick of 0.11 ms (RG 476H) or 0.39 ms (Retroid Pocket Duo), and 359 draws unfinished at the read
// waiting 1.15 ms and 0.18 ms. The Punisher draws about 170 a frame and its reads wait on no unfinished draws.

#include "GS/Renderers/Vulkan/GSDeviceVK.h"

#include <gtest/gtest.h>

namespace
{
constexpr u32 kFloor = GSDeviceVK::READBACK_KICK_DRAWS;
constexpr u32 kNone = GSDeviceVK::READBACK_KICK_NONE;

// The device's moving sums for reads that each waited wait_ns on draws unfinished draws.
u32 Spacing(u32 frame_draws, u64 kick_ns, u64 wait_ns, u64 draws)
{
	return GSDeviceVK::ReadbackKickSpacing(frame_draws, kick_ns, wait_ns, draws * 256);
}
} // namespace

TEST(GSVulkanReadbackKick, BeforeAKickIsTimedTheSpacingIsAnEighthOfTheFrame)
{
	EXPECT_EQ(Spacing(7830, 0, 1'150'000, 359), 978u);
	EXPECT_EQ(Spacing(7830, 0, 0, 0), 978u);
	EXPECT_EQ(Spacing(170, 0, 0, 0), kFloor);
}

TEST(GSVulkanReadbackKick, TheSpacingBalancesKicksAgainstTheWaitPerDraw)
{
	// sqrt(7830 * 110000 / (1150000 / 359)) = 518.5
	EXPECT_EQ(Spacing(7830, 110'000, 1'150'000, 359), 518u);
	// A kick that costs more spaces the kicks further apart: sqrt(7830 * 392000 / (180000 / 359)) = 2474.2
	EXPECT_EQ(Spacing(7830, 392'000, 180'000, 359), 2474u);
	// Only the ratio of the moving sums counts.
	EXPECT_EQ(Spacing(7830, 110'000, 8 * 1'150'000, 8 * 359), 518u);
}

TEST(GSVulkanReadbackKick, NoWaitOwedToDrawsMeansNoInPassKick)
{
	EXPECT_EQ(Spacing(170, 400'000, 0, 4), kNone);
	EXPECT_EQ(Spacing(7830, 110'000, 0, 0), kNone);
}

TEST(GSVulkanReadbackKick, ASpacingOfAWholeFrameOrMoreMeansNoInPassKick)
{
	// sqrt(170 * 400000 / 1000) = 260.8 draws, more than the frame holds.
	EXPECT_EQ(Spacing(170, 400'000, 1'000 * 1000, 1000), kNone);
	// Just under the frame: one kick a frame still pays.
	EXPECT_EQ(Spacing(7830, 1'000'000, 128'000, 1000), 7821u);
	EXPECT_EQ(Spacing(7830, 1'000'000, 127'000, 1000), kNone);
}

TEST(GSVulkanReadbackKick, CheapKicksAndCostlyWaitsStopAtTheFloor)
{
	EXPECT_EQ(kFloor, 64u);
	// sqrt(7830 * 5000 / 100000) = 19.8
	EXPECT_EQ(Spacing(7830, 5'000, 100'000 * 64, 64), kFloor);
}

TEST(GSVulkanReadbackKick, LargeValuesDoNotWrap)
{
	EXPECT_EQ(Spacing(0xFFFFFFFFu, 0, 0, 0), 0xFFFFFFFFu / 8);
	EXPECT_EQ(Spacing(0xFFFFFFFFu, 1'000'000'000ull, 1, 0xFFFFFFFFull), kNone);
	EXPECT_EQ(Spacing(0xFFFFFFFFu, 1, 1'000'000'000'000ull, 1), kFloor);
}

// Frames whose presents wait for the GPU are submitted in parts (GSDeviceVK::PresentKick).
TEST(GSVulkanPresentKick, ArmsOnRepeatedHeldPresentsAndStaysArmedOnceTheyStop)
{
	GSDeviceVK::PresentKick kick;
	// Every other present held, as with a new picture every other field.
	for (int i = 0; i < 7; i++)
		kick.NotePresent(i % 2 ? 22'000'000 : 100'000, 4000);
	EXPECT_FALSE(kick.Armed());
	kick.NotePresent(22'000'000, 4000);
	EXPECT_TRUE(kick.Armed());
	for (int i = 0; i < 1000; i++)
		kick.NotePresent(100'000, i % 2 ? 4600 : 3400);
	EXPECT_TRUE(kick.Armed());
	kick.NotePresent(100'000, 1500);
	EXPECT_FALSE(kick.Armed());
}

TEST(GSVulkanPresentKick, AStrayHeldPresentDoesNotArm)
{
	GSDeviceVK::PresentKick kick;
	for (int i = 0; i < 1000; i++)
		kick.NotePresent(i % 16 == 0 ? 22'000'000 : 100'000, 4000);
	EXPECT_FALSE(kick.Armed());
}
