// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The set of stream rings the device cleans before each submit (GS/Renderers/Common/GSStreamRingRegistry.h).
// A ring joins it when it is created and leaves when it is destroyed, so a ring added anywhere (the run machine's
// index and table rings were not in the device's hand-written list) is covered without anyone listing it.

#include "GS/Renderers/Common/GSStreamRingRegistry.h"

#include <gtest/gtest.h>

#include <vector>

namespace
{
	struct FakeRing
	{
		int id;
		int flushes = 0;
	};

	std::vector<int> Visit(const GSStreamRingRegistry<FakeRing>& reg)
	{
		std::vector<int> ids;
		reg.ForEach([&](FakeRing& r) { ids.push_back(r.id); });
		return ids;
	}
} // namespace

TEST(GSStreamRingRegistry, EveryAddedRingIsVisitedOnce)
{
	GSStreamRingRegistry<FakeRing> reg;
	FakeRing a{1}, b{2}, c{3};
	reg.Add(&a);
	reg.Add(&b);
	reg.Add(&c);
	reg.Add(&b); // a second Create of the same ring
	EXPECT_EQ(Visit(reg), (std::vector<int>{1, 2, 3}));
	reg.ForEach([](FakeRing& r) { r.flushes++; });
	EXPECT_EQ(a.flushes, 1);
	EXPECT_EQ(b.flushes, 1);
	EXPECT_EQ(c.flushes, 1);
}

TEST(GSStreamRingRegistry, RemovedRingIsNotVisited)
{
	GSStreamRingRegistry<FakeRing> reg;
	FakeRing a{1}, b{2};
	reg.Add(&a);
	reg.Add(&b);
	reg.Remove(&a);
	reg.Remove(&a); // a destructor after Destroy
	EXPECT_EQ(Visit(reg), (std::vector<int>{2}));
	EXPECT_EQ(reg.Size(), 1u);
}
