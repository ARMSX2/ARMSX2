// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// When the Vulkan device waits for the frame before ahead of a present (GSDeviceVK::IsGPUBehind): while at least 5 of the
// last 8 presents of a new picture found the submission of the picture before them unfinished. Each such present shifts
// in one bit, set for unfinished (GSDeviceVK::JudgePresent); a present of the same picture again shifts in nothing and
// never waits.

#include "GS/Renderers/Vulkan/GSDeviceVK.h"

#include <gtest/gtest.h>

TEST(GSVulkanPresentWait, RingExpansionKeepsSubmittedBuffersInOrder)
{
	for (u32 at = 0; at < GSDeviceVK::DEFAULT_COMMAND_BUFFERS; ++at)
	{
		GSDeviceVK::CommandRing ring;
		std::array<u64, GSDeviceVK::NUM_COMMAND_BUFFERS> fences{};
		u32 index = 0;
		u64 completed = 0;
		for (u64 submit = 1; submit <= 48; ++submit)
		{
			const bool pacing = (submit >= 7 + at && submit < 22) || submit >= 33;
			if (pacing)
				ring.Expand([] { return true; });
			fences[index] = submit;
			const u32 next = ring.Next(index);
			const u64 wait = ring.ReuseAfter(submit + 1, fences[next], pacing);
			completed = std::max(completed, wait);
			EXPECT_GE(completed, fences[next]);
			EXPECT_LT(completed, submit);
			EXPECT_LE(submit - completed, pacing ? 5u : 2u);
			if (submit == 20 || submit == 48)
				EXPECT_EQ(submit - completed, 5u);

			// Fence scans begin at the oldest slot after the current one.
			u64 observed = completed;
			for (u32 slot = next; slot != index; slot = ring.Next(slot))
			{
				if (fences[slot] > completed)
					EXPECT_EQ(fences[slot], ++observed);
			}
			EXPECT_EQ(observed + 1, submit);
			index = next;
		}
	}
}

TEST(GSVulkanPresentWait, FailedExpansionStaysOnTheOriginalRing)
{
	GSDeviceVK::CommandRing ring;
	int calls = 0;
	for (int i = 0; i < 10; ++i)
		ring.Expand([&] { return ++calls > 1; });
	EXPECT_EQ(calls, 1);
	EXPECT_EQ(ring.Next(2), 0u);
	EXPECT_EQ(ring.ReuseAfter(9, 6, true), 6u);
}

namespace
{
u32 Present(u32 history, bool unfinished)
{
	return GSDeviceVK::JudgePresent(history, true, unfinished, false).unfinished_presents;
}

u32 Repeat(u32 history, bool unfinished)
{
	return GSDeviceVK::JudgePresent(history, false, unfinished, false).unfinished_presents;
}
} // namespace

TEST(GSVulkanPresentWait, ARepeatNeitherCountsNorWaitsWhileTheGPUIsBehind)
{
	const auto repeat = GSDeviceVK::JudgePresent(0xFFu, false, true, false);
	EXPECT_FALSE(repeat.counts);
	EXPECT_FALSE(repeat.waits);
	EXPECT_EQ(repeat.unfinished_presents, 0xFFu);

	const auto picture = GSDeviceVK::JudgePresent(0xFFu, true, true, false);
	EXPECT_TRUE(picture.counts);
	EXPECT_TRUE(picture.waits);
}

TEST(GSVulkanPresentWait, APictureWhosePredecessorIsDoneDoesNotWait)
{
	EXPECT_FALSE(GSDeviceVK::JudgePresent(0xFFu, true, false, false).waits);
	// Done because a pacing-chain wait finished it: counted as behind, no wait.
	const auto chained = GSDeviceVK::JudgePresent(0x0Fu, true, false, true);
	EXPECT_FALSE(chained.waits);
	EXPECT_EQ(chained.unfinished_presents, 0x1Fu);
}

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

TEST(GSVulkanPresentWait, AGameThatDrawsEverySecondFieldIsNotBehindWhileItsPicturesFitTwoFields)
{
	// The game changes a display register on every field, so every field is presented: the picture, then the same picture
	// again right after it, before the GPU can have finished it. Each picture takes the GPU longer than a field and less
	// than two, so it is done when the next one is presented, except one picture in four that runs late.
	u32 history = 0;
	for (int i = 0; i < 64; i++)
	{
		history = Present(history, i % 4 == 3);
		EXPECT_FALSE(GSDeviceVK::IsGPUBehind(history)) << "picture " << i;
		history = Repeat(history, true);
		EXPECT_FALSE(GSDeviceVK::IsGPUBehind(history)) << "repeat of picture " << i;
	}
}

TEST(GSVulkanPresentWait, PicturesTheGPUDoesNotFinishInTimeStartItThroughTheirRepeats)
{
	u32 history = 0;
	for (int i = 1; i <= 16; i++)
	{
		history = Present(history, true);
		EXPECT_EQ(GSDeviceVK::IsGPUBehind(history), i >= 5) << "picture " << i;
		history = Repeat(history, false);
		EXPECT_EQ(GSDeviceVK::IsGPUBehind(history), i >= 5) << "repeat of picture " << i;
	}
}

TEST(GSVulkanPresentWait, OnlyTheLastEightPresentsCount)
{
	EXPECT_FALSE(GSDeviceVK::IsGPUBehind(0xFFFFFF0Fu));
	EXPECT_TRUE(GSDeviceVK::IsGPUBehind(0x0000001Fu));
	EXPECT_TRUE(GSDeviceVK::IsGPUBehind(0x000000F1u));
}
