// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include <gtest/gtest.h>

#include "GS/Renderers/Vulkan/VKPanelPolicy.h"

namespace
{
	struct PanelQueueTest : testing::Test
	{
		PanelSync::PanelRequest request;
		PanelSync::PanelQueue queue;
		bool fifo = false, eligible = true, recovering = false;
		bool create = true, restore = true, withdraw = false;
		unsigned images = 3, returned = 6, maximum = 0;
		unsigned attempts = 0, restores = 0;

		bool Update()
		{
			return queue.Update(request, recovering, eligible, maximum,
				[&] { return PanelSync::PanelQueue::Matches(fifo, images); },
				[&](bool panel) {
					fifo = panel;
					images = panel ? returned : 3;
					if (!panel)
					{
						restores++;
						return restore;
					}
					attempts++;
					if (withdraw)
						request.Invalidate();
					return create;
				});
		}

		bool Ready() const { return PanelSync::PanelRequest::Ready(request.Read()); }
	};
}

TEST_F(PanelQueueTest, OrdinaryAndAlreadySufficient)
{
	ASSERT_TRUE(Update());
	EXPECT_EQ(attempts, 0u);
	request.Set(request.Read(), true);
	fifo = true;
	images = 5;
	ASSERT_TRUE(Update());
	EXPECT_TRUE(Ready());
	request.Invalidate();
	ASSERT_TRUE(Update());
	EXPECT_EQ(attempts + restores, 0u);
}

TEST_F(PanelQueueTest, RequiresBothModeAndImageCount)
{
	for (const bool strict : {false, true})
	{
		fifo = strict;
		images = strict ? 4 : 6;
		request.Set(request.Read(), true);
		ASSERT_TRUE(Update());
		EXPECT_TRUE(Ready());
		ASSERT_TRUE(Update());
		request.Invalidate();
		ASSERT_TRUE(Update());
	}
	EXPECT_EQ(attempts, 2u);
	EXPECT_EQ(restores, 2u);
}

TEST_F(PanelQueueTest, RejectsCapAndInterpolation)
{
	maximum = 4;
	request.Set(request.Read(), true);
	ASSERT_TRUE(Update());
	EXPECT_FALSE(Ready());
	EXPECT_EQ(attempts, 0u);
	maximum = 5;
	request.Set(request.Read(), true);
	ASSERT_TRUE(Update());
	EXPECT_TRUE(Ready());
	eligible = false;
	ASSERT_TRUE(Update());
	EXPECT_FALSE(Ready());
	EXPECT_EQ(restores, 1u);
}

TEST_F(PanelQueueTest, FailedPrefetchPrecedesOptionalRebuild)
{
	request.Set(request.Read(), true);
	recovering = true;
	ASSERT_TRUE(Update());
	EXPECT_FALSE(Ready());
	EXPECT_EQ(attempts, 0u);
	EXPECT_FALSE(PanelSync::PanelRequest::Wanted(request.Read()));
}

TEST_F(PanelQueueTest, WithdrawalDuringCreationRestoresWithoutConfirming)
{
	withdraw = true;
	request.Set(request.Read(), true);
	ASSERT_TRUE(Update());
	EXPECT_FALSE(Ready());
	EXPECT_EQ(restores, 1u);
}

TEST_F(PanelQueueTest, FailureOrShortEnumerationRestoresOnce)
{
	for (const bool succeeds : {false, true})
	{
		queue = {};
		create = succeeds;
		returned = 4;
		for (unsigned i = 0; i < 3; i++)
		{
			request.Set(request.Read(), true);
			ASSERT_TRUE(Update());
			EXPECT_FALSE(Ready());
		}
	}
	EXPECT_EQ(attempts, 2u);
	EXPECT_EQ(restores, 2u);
}

TEST_F(PanelQueueTest, RecoveryFailureRequiresDroppingSurface)
{
	create = restore = false;
	request.Set(request.Read(), true);
	EXPECT_FALSE(Update());
	EXPECT_FALSE(Ready());
	EXPECT_EQ(restores, 1u);
}

TEST_F(PanelQueueTest, FreshTicketReusesTheVerifiedQueue)
{
	request.Set(request.Read(), true);
	ASSERT_TRUE(Update());
	ASSERT_TRUE(Ready());
	request.Invalidate();
	request.Set(request.Read(), true);
	ASSERT_TRUE(Update());
	EXPECT_TRUE(Ready());
	EXPECT_EQ(attempts, 1u);
	EXPECT_EQ(restores, 0u);
}

TEST_F(PanelQueueTest, PrefetchFailureWithdrawsBeforeRecovery)
{
	request.Set(request.Read(), true);
	ASSERT_TRUE(Update());
	ASSERT_TRUE(Ready());
	recovering = true;
	ASSERT_TRUE(Update());
	EXPECT_FALSE(Ready());
	EXPECT_EQ(attempts, 1u);
	EXPECT_EQ(restores, 0u);
}
