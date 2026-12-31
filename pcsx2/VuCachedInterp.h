// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Pcsx2Defs.h"

namespace VuCachedInterp
{
	struct Stats
	{
		u64 cacheHits = 0;
		u64 cacheMisses = 0;
		u64 blockCompiles = 0;
		u64 scalarFallbacks = 0;
		u64 invalidations = 0;
		u64 stickyFmacs = 0;
	};

	void Reset(u32 vuIndex);
	void Clear(u32 vuIndex, u32 addr, u32 size);
	void Execute(u32 vuIndex, u32 maxCycles, u64 startCycles, bool* mtvuRunning = nullptr);
	void ForgetVu0Run();
	void SettleVu0();

	Stats GetStats(u32 vuIndex);
	void ResetStats(u32 vuIndex);
	void SetEnabled(bool enabled);
	bool IsEnabled();
#ifdef PCSX2_RECOMPILER_TESTS
	size_t GetCachedBlockCountForTest(u32 vuIndex);
	size_t GetBlockPrepareFtCountForTest(u32 vuIndex, u32 startPC);
#endif
} // namespace VuCachedInterp
