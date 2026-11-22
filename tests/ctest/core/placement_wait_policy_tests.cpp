// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The wait policy store (Placement/WaitPolicy.h).

#include <gtest/gtest.h>

#include "Placement/WaitPolicy.h"

using namespace Placement;

namespace
{
	class WaitPolicyTest : public ::testing::Test
	{
	protected:
		void TearDown() override { ResetWaitPolicy(); }
	};
} // namespace

TEST_F(WaitPolicyTest, EveryGroupStartsAtSpin)
{
	for (size_t g = 0; g < kWaitGroupCount; g++)
	{
		EXPECT_TRUE(WaitSpins(static_cast<WaitGroup>(g)));
		EXPECT_EQ(GetWaitPolicy(static_cast<WaitGroup>(g)), Wait::Spin);
	}
}

TEST_F(WaitPolicyTest, OneGroupSleepsAlone)
{
	SetWaitPolicy(WaitGroup::FrameLimiter, Wait::Sleep);
	for (size_t g = 0; g < kWaitGroupCount; g++)
	{
		const WaitGroup group = static_cast<WaitGroup>(g);
		EXPECT_EQ(WaitSpins(group), group != WaitGroup::FrameLimiter) << WaitGroupName(group);
	}
	SetWaitPolicy(WaitGroup::FrameLimiter, Wait::Spin);
	EXPECT_TRUE(WaitSpins(WaitGroup::FrameLimiter));
}

TEST_F(WaitPolicyTest, ResetPutsEveryGroupBackToSpin)
{
	for (size_t g = 0; g < kWaitGroupCount; g++)
		SetWaitPolicy(static_cast<WaitGroup>(g), Wait::Sleep);
	ResetWaitPolicy();
	for (size_t g = 0; g < kWaitGroupCount; g++)
		EXPECT_TRUE(WaitSpins(static_cast<WaitGroup>(g)));
}

TEST_F(WaitPolicyTest, NamesRoundTrip)
{
	for (size_t g = 0; g < kWaitGroupCount; g++)
	{
		const WaitGroup group = static_cast<WaitGroup>(g);
		EXPECT_EQ(ParseWaitGroup(WaitGroupName(group)), group);
	}
	EXPECT_EQ(ParseWaitGroup("limiter"), WaitGroup::FrameLimiter);
	EXPECT_EQ(ParseWaitGroup("all"), std::nullopt);
	EXPECT_EQ(ParseWaitGroup(""), std::nullopt);
}
