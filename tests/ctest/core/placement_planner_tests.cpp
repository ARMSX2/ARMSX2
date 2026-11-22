// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Thread placement over the processors the process may use, on described devices. The capacity table is the one
// iop_thread_placement_tests.cpp reads off the SD865.

#include <gtest/gtest.h>

#include "IopThread/IopPlacement.h"

#include <bit>
#include <vector>

namespace
{
	struct Group
	{
		u32 first;
		u32 count;
		u32 capacity;
	};

	struct Device
	{
		const char* name;
		std::vector<Group> groups;
	};

	const Device kSd865{"SD865", {{0, 4, 284}, {4, 3, 871}, {7, 1, 1024}}}; // 4 A55, 3 A77, A77 prime

	std::vector<IopThread::CpuCapacity> TodaysTable(const Device& device)
	{
		std::vector<IopThread::CpuCapacity> cpus;
		for (const Group& g : device.groups)
		{
			for (u32 i = 0; i < g.count; i++)
				cpus.push_back({g.first + i, g.capacity, true});
		}
		return cpus;
	}

	int Count(u64 mask) { return std::popcount(mask); }
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// The IOP thread and the EE thread on one processor

namespace
{
	/// What the kernel does with a mask a thread asks for under a cpuset: the part inside the cpuset, or, when the two
	/// do not meet, nothing (sched_setaffinity fails) and the thread keeps the mask it inherited from the thread that
	/// created it.
	u64 Granted(u64 requested, u64 cpuset, u64 inherited)
	{
		const u64 inside = requested & cpuset;
		return inside ? inside : inherited;
	}
} // namespace

TEST(PlacementIopThread, TodaysPlacementPutsTheIopThreadOnTheEesCoreWhenConfinedToTheBigCores)
{
	// The SD865 with the app in a cpuset of cpu4-7 and thread pinning on (its device INI). Today's code sees all eight
	// processors: the EE thread takes the first of the ordered list (cpu7, the prime) and the IOP thread asks for the
	// slow cores, which the cpuset refuses. Measured under ROCKNIX: Cpus_allowed_list 7 for both threads,
	// both on cpu7 in every sample, God of War II at 41% and Shadow of the Colossus at 26% of full speed.
	//
	// This records today's behaviour: it holds now, and it is the case a placement that reads the allowed set must
	// never produce.
	const std::vector<IopThread::CpuCapacity> cpus = TodaysTable(kSd865);
	const u64 cpuset = 0xF0;
	const std::vector<u32> order = IopThread::OrderProcessors(cpus);
	const IopThread::OrderedPlan pin = IopThread::PlanOrdered(order.size(), true, true);
	const u64 ee = u64{1} << order[pin.ee];
	const u64 tier = IopThread::PerformanceMask(cpus);
	const u64 iop_request = IopThread::SlowCoresMask(tier, 0xFF, true);

	const u64 ee_granted = Granted(ee, cpuset, cpuset);
	const u64 iop_granted = Granted(iop_request, cpuset, ee_granted);
	EXPECT_EQ(ee_granted, 0x80u);
	EXPECT_EQ(iop_granted, ee_granted) << "today the IOP thread shares the EE thread's single processor";
	EXPECT_EQ(Count(iop_granted), 1);
}
