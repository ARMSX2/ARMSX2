// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// GSLocalMemory::GetStartBlockAddress and GetEndBlockAddress give the first and last block of a rectangle. Callers
// compare them to tell whether two areas share memory, so no block of the rectangle may lie outside them. The depth
// formats and the 16S formats do not number their blocks in reading order: the block in a corner of the rectangle
// is then neither the first nor the last.

#include "GS/GSLocalMemory.h"
#include "GS/GSUtil.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <memory>
#include <random>

namespace
{
	constexpr u32 FORMATS[] = {PSMCT32, PSMCT24, PSMCT16, PSMCT16S, PSMT8, PSMT4, PSMT8H, PSMT4HL, PSMT4HH, PSMZ32, PSMZ24, PSMZ16, PSMZ16S};

	/// The lowest and highest block the rectangle touches, by looking at each one.
	std::pair<u32, u32> TrueRange(u32 bp, u32 bw, u32 psm, const GSVector4i& r)
	{
		const GSLocalMemory::psm_t& p = GSLocalMemory::m_psm[psm];
		u32 lo = ~0u, hi = 0;
		for (int y = r.y & ~(p.bs.y - 1); y < r.w; y += p.bs.y)
		{
			for (int x = r.x & ~(p.bs.x - 1); x < r.z; x += p.bs.x)
			{
				const u32 b = p.info.bn(x, y, bp, bw);
				lo = std::min(lo, b);
				hi = std::max(hi, b);
			}
		}
		return {lo, hi};
	}

	class GSBlockRange : public ::testing::Test
	{
	protected:
		std::unique_ptr<GSLocalMemory> m_mem = std::make_unique<GSLocalMemory>(); ///< its constructor fills m_psm
	};

	bool OnPageCorner(u32 psm, int x, int y)
	{
		const GSVector2i& pgs = GSLocalMemory::m_psm[psm].pgs;
		return (x & (pgs.x - 1)) == 0 && (y & (pgs.y - 1)) == 0;
	}
} // namespace

TEST_F(GSBlockRange, HoldsEveryBlockOfTheRectangle)
{
	std::mt19937 rng(5);
	for (const u32 psm : FORMATS)
	{
		const GSVector2i& pgs = GSLocalMemory::m_psm[psm].pgs;
		int outside = 0, loose = 0;
		for (int i = 0; i < 4000; i++)
		{
			// Narrower than a page now and then, which puts every row of pages in the same memory.
			const u32 bw = (i % 5 == 0) ? static_cast<u32>(rng() % 2) : 2 * (1 + static_cast<u32>(rng() % 5));
			// Off a page's edge now and then, as textures are.
			const u32 bp = 0x800 + static_cast<u32>(rng() % 32) * 32 + ((i % 4 == 0) ? static_cast<u32>(rng() % 32) : 0);
			const int w = std::max(static_cast<int>(bw) * 64, 64);
			const int x = static_cast<int>(rng() % w), y = static_cast<int>(rng() % (pgs.y * 3));
			const GSVector4i r(x, y, x + 1 + static_cast<int>(rng() % (w - x)), y + 1 + static_cast<int>(rng() % (pgs.y * 2)));
			const auto [lo, hi] = TrueRange(bp, bw, psm, r);
			const u32 start = GSLocalMemory::GetStartBlockAddress(bp, bw, psm, r);
			const u32 end = GSLocalMemory::GetEndBlockAddress(bp, bw, psm, r);
			outside += start > lo || end < hi;
			// A corner on a page's own corner is rounded to the whole page, and so are a depth format with its base off a
			// page and page rows on the same memory. Any other is exact.
			const bool folded = static_cast<int>(bw) * 64 < pgs.x && (r.y / pgs.y) != ((r.w - 1) / pgs.y);
			if (folded || (GSLocalMemory::m_psm[psm].depth && (bp & 31)))
				loose += (start | 31) < lo || (end & ~31u) > hi;
			else
				loose += (!OnPageCorner(psm, r.x, r.y) && start < lo) || (!OnPageCorner(psm, r.z, r.w) && end > hi);
		}
		EXPECT_EQ(outside, 0) << GSUtil::GetPSMName(psm) << ": blocks outside the range, of 4000 rectangles";
		EXPECT_EQ(loose, 0) << GSUtil::GetPSMName(psm) << ": range wider than the blocks, of 4000 rectangles";
	}
}

// The last page of memory: the blocks of one page never wrap when the base is on a page.
TEST_F(GSBlockRange, HoldsInTheLastPageOfMemory)
{
	for (const u32 psm : FORMATS)
	{
		const GSLocalMemory::psm_t& p = GSLocalMemory::m_psm[psm];
		const GSVector4i r(p.bs.x, p.bs.y, p.pgs.x - 1, p.pgs.y - 1);
		const auto [lo, hi] = TrueRange(GS_MAX_BLOCKS - 32, 2, psm, r);
		EXPECT_EQ(GSLocalMemory::GetStartBlockAddress(GS_MAX_BLOCKS - 32, 2, psm, r), lo) << GSUtil::GetPSMName(psm);
		EXPECT_EQ(GSLocalMemory::GetEndBlockAddress(GS_MAX_BLOCKS - 32, 2, psm, r), hi) << GSUtil::GetPSMName(psm);
	}
}

// One whole page from a base one block into a page ends on the first block of the next.
TEST_F(GSBlockRange, HoldsAWholePageFromAnyBase)
{
	for (const u32 psm : FORMATS)
	{
		const GSVector2i& pgs = GSLocalMemory::m_psm[psm].pgs;
		const GSVector4i r(0, 0, pgs.x, pgs.y);
		for (u32 bp = 0x800; bp < 0x820; bp++)
		{
			const auto [lo, hi] = TrueRange(bp, 2, psm, r);
			EXPECT_LE(GSLocalMemory::GetStartBlockAddress(bp, 2, psm, r), lo) << GSUtil::GetPSMName(psm) << " base " << bp;
			EXPECT_GE(GSLocalMemory::GetEndBlockAddress(bp, 2, psm, r), hi) << GSUtil::GetPSMName(psm) << " base " << bp;
		}
	}
}
