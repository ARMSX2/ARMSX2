// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// A state load runs UpdateVSyncRate(true) to rebuild the vsync timings (RetimeVSyncForTest here, which leaves out the
// frame-rate report that needs a GS). With the timings unchanged it must leave the hsync and vsync counters as the
// state had them: the scanline in progress can carry the hSyncError a vsync start added (rcntUpdate_vSync), and
// moving its start pushed every later scanline back by that much.

#include "Counters.h"
#include "R5900.h"

#include <gtest/gtest.h>

TEST(RcntVSyncRate, RebuildingTheSameTimingsLeavesTheCountersAlone)
{
	rcntInit();
	RetimeVSyncForTest();
	hsyncCounter.deltaCycles += 82; // the NTSC hSyncError, carried by the scanline a vsync start fell in
	const SyncCounter h = hsyncCounter;
	const SyncCounter v = vsyncCounter;

	RetimeVSyncForTest();

	EXPECT_EQ(hsyncCounter.startCycle, h.startCycle);
	EXPECT_EQ(hsyncCounter.deltaCycles, h.deltaCycles);
	EXPECT_EQ(vsyncCounter.startCycle, v.startCycle);
	EXPECT_EQ(vsyncCounter.deltaCycles, v.deltaCycles);
}
