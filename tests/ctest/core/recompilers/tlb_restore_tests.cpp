// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "Cache.h"
#include "Config.h"
#include "COP0.h"
#include "Memory.h"
#include "R5900.h"

#include <algorithm>
#include <array>
#include <gtest/gtest.h>

#if defined(__linux__) && !defined(__ANDROID__)
#include <sys/uio.h>
#include <unistd.h>
#endif

namespace
{
constexpr u32 VBase = 0x41000000;
constexpr u32 PBase = 0x00400000;

tlbs MakePair(u32 index)
{
	tlbs t{};
	t.EntryHi.UL = VBase + index * 0x2000;
	t.EntryLo0.PFN = (PBase >> 12) + index * 2;
	t.EntryLo1.PFN = t.EntryLo0.PFN + 1;
	t.EntryLo0.V = t.EntryLo1.V = 1;
	t.EntryLo0.C = 3;
	t.EntryLo1.C = 2;
	return t;
}

void CheckPages(bool fastmem)
{
	bool complete = true;
	for (u32 page = 0; page < 4; page++)
	{
		const u32 addr = VBase + page * 0x1000;
		u32 value = 0;
		const bool mapped = vtlb_memSafeReadBytes(addr, &value, sizeof(value));
		EXPECT_TRUE(mapped) << page;
		EXPECT_EQ(value, 0x12340000u + page);
		if (fastmem)
		{
			uptr host = vtlb_private::vtlbdata.fastmem_base + addr;
			complete &= vtlb_ResolveFastmemMapping(&host);
		}
	}

	if (fastmem)
	{
		// All four guest pages must be present to form a single 16 KiB host page.
		ASSERT_TRUE(complete);
		const uptr base = vtlb_private::vtlbdata.fastmem_base + VBase;
		for (u32 page = 0; page < 4; page++)
			EXPECT_EQ(*reinterpret_cast<const u32*>(base + page * 0x1000), 0x12340000u + page);
	}
}

void CheckRestore(bool native, bool fastmem)
{
	if (fastmem && vtlb_FastmemAreaUnavailable())
		GTEST_SKIP() << "No fastmem reservation";

	const auto saved_tlb = std::to_array(tlb);
	const auto saved_cache = cachedTlbs;
	const auto saved_rec = EmuConfig.Cpu.Recompiler;
	EmuConfig.Cpu.Recompiler.EnableEE = true;
	EmuConfig.Cpu.Recompiler.EnableFastmem = fastmem;

	u32 saved_words[4];
	for (u32 i = 0; i < 4; i++)
	{
		const u32 addr = PBase + i * 0x1000;
		saved_words[i] = memRead32(addr);
		memWrite32(addr, 0x12340000u + i);
	}

	// Slot 1 moves to slot 0. Slot 2 stays put and must remain cached.
	tlbs previous[48]{};
	previous[1] = MakePair(0);
	previous[2] = MakePair(2);
	MapTLB(previous[1], 1);
	MapTLB(previous[2], 2);
	std::fill_n(tlb, std::size(tlb), tlbs{});
	for (u32 i = 0; i < 3; i++)
		tlb[i] = MakePair(i);

	// Native states supply the new cache. Legacy states leave the old one.
	cachedTlbs = {};
	cachedTlbs.count = native ? 3 : 2;
	for (u32 i = 0; i < cachedTlbs.count; i++)
	{
		const tlbs& t = native ? tlb[i] : previous[i + 1];
		cachedTlbs.PFN0s[i] = t.PFN0();
		cachedTlbs.PFN1s[i] = t.PFN1();
		cachedTlbs.PageMasks[i] = 0xfff;
		cachedTlbs.CacheEnabled0[i] = ~0u;
	}

	for (int pass = 0; pass < 2; pass++)
	{
		SCOPED_TRACE(pass);
		RestoreTLBMappings(previous);
		CheckPages(fastmem);
		EXPECT_EQ(cachedTlbs.count, 3u);
		for (u32 i = 0; i < 3; i++)
		{
			EXPECT_EQ(cachedTlbs.PFN0s[i], tlb[i].PFN0());
			EXPECT_EQ(cachedTlbs.PFN1s[i], tlb[i].PFN1());
			EXPECT_EQ(cachedTlbs.PageMasks[i], 0xfffu);
			EXPECT_EQ(cachedTlbs.CacheEnabled0[i], ~0u);
			EXPECT_EQ(cachedTlbs.CacheEnabled1[i], 0u);
		}
		std::copy_n(tlb, std::size(tlb), previous);
	}

	for (int i = 0; i < 3; i++)
		UnmapTLB(tlb[i], i);
	for (u32 i = 0; i < 4; i++)
		memWrite32(PBase + i * 0x1000, saved_words[i]);
	std::copy(saved_tlb.begin(), saved_tlb.end(), tlb);
	cachedTlbs = saved_cache;
	EmuConfig.Cpu.Recompiler = saved_rec;
}

TEST(TlbRestore, NativeCache) { CheckRestore(true, false); }
TEST(TlbRestore, LegacyCache) { CheckRestore(false, false); }
TEST(TlbRestore, NativeCacheFastmem) { CheckRestore(true, true); }
TEST(TlbRestore, LegacyCacheFastmem) { CheckRestore(false, true); }

#if defined(__linux__) && !defined(__ANDROID__)
class FastmemProtection : public testing::Test
{
protected:
	const decltype(EmuConfig.Cpu.Recompiler) saved = EmuConfig.Cpu.Recompiler;

	void SetUp() override
	{
		if (vtlb_FastmemAreaUnavailable())
			GTEST_SKIP() << "No fastmem reservation";
		EmuConfig.Cpu.Recompiler.EnableEE = true;
		EmuConfig.Cpu.Recompiler.EnableFastmem = true;
		vtlb_VMap(VBase, PBase, __pagesize);
	}

	void TearDown() override
	{
		if (!vtlb_FastmemAreaUnavailable())
		{
			vtlb_VMapUnmap(VBase, __pagesize);
			const auto mode = mmap_GetRamPageInfo(PBase) == ProtMode_Write ? PageAccess_ReadOnly() : PageAccess_ReadWrite();
			vtlb_UpdateFastmemProtection(PBase, __pagesize, mode);
		}
		EmuConfig.Cpu.Recompiler = saved;
	}

	// Ask the kernel to check access without invoking the emulator's fault handler.
	static bool Readable()
	{
		u8 byte;
		iovec local{&byte, 1};
		iovec remote{reinterpret_cast<void*>(vtlb_private::vtlbdata.fastmem_base + VBase), 1};
		return process_vm_readv(getpid(), &local, 1, &remote, 1, 0) == 1;
	}
};

TEST_F(FastmemProtection, RemapDropsOldBacking)
{
	ASSERT_TRUE(Readable());
	vtlb_VMap(VBase, PBase + __pagesize, __pagesize);
	ASSERT_TRUE(Readable());
	vtlb_UpdateFastmemProtection(PBase, __pagesize, PageAccess_None());
	EXPECT_TRUE(Readable());
}

TEST_F(FastmemProtection, PartialHostPageStaysInaccessible)
{
	constexpr u32 part = vtlb_private::VTLB_PAGE_SIZE;
	if (__pagesize == part)
		GTEST_SKIP() << "One guest page per host page";

	ASSERT_TRUE(Readable());
	for (u32 at = 0; at < __pagesize; at += part)
	{
		SCOPED_TRACE(at);
		vtlb_VMapUnmap(VBase + at, part);
		vtlb_UpdateFastmemProtection(PBase, __pagesize, PageAccess_ReadOnly());
		EXPECT_FALSE(Readable());
		vtlb_VMap(VBase + at, PBase + at, part);
		EXPECT_TRUE(Readable());
		vtlb_UpdateFastmemProtection(PBase, __pagesize, PageAccess_None());
		EXPECT_FALSE(Readable());
		vtlb_UpdateFastmemProtection(PBase, __pagesize, PageAccess_ReadOnly());
		EXPECT_TRUE(Readable());
	}
}
#endif

TEST(TlbRestore, CacheLookupIsIndependentOfSlotOrder)
{
	const auto saved_cache = cachedTlbs;
	const auto saved_rec = EmuConfig.Cpu.Recompiler;
	const u32 saved_config = cpuRegs.CP0.n.Config;
	EmuConfig.Cpu.Recompiler.EnableEE = false;
	EmuConfig.Cpu.Recompiler.EnableEECache = true;
	cpuRegs.CP0.n.Config |= 1u << 16;

	// A restore can move a cached pair between a group of four and the scalar tail.
	// The two halves map independent pages. Only the first half is cached here.
	constexpr u32 address = PBase + 0x1000;
	u32* const ram = reinterpret_cast<u32*>(vtlb_GetPhyPtr(address));
	const u32 saved_word = *ram;
	for (const int slot : {4, 0})
	{
		SCOPED_TRACE(slot);
		cachedTlbs = {};
		cachedTlbs.count = 5;
		cachedTlbs.PageMasks[slot] = 0xfff;
		cachedTlbs.CacheEnabled0[slot] = ~0u;
		cachedTlbs.PFN0s[slot] = PBase;
		cachedTlbs.PFN1s[slot] = PBase + 0x2000;
		resetCache();
		*ram = 0;
		memWrite32(address, 1);
		EXPECT_EQ(*ram, 1u); // The gap must go straight to RAM.

		cachedTlbs.PFN0s[slot] = address;
		cachedTlbs.PFN1s[slot] = PBase;
		resetCache();
		*ram = 0;
		memWrite32(address, 2);
		EXPECT_EQ(memRead32(address), 2u);
		EXPECT_EQ(*ram, 0u); // The first half must stay cached even above the second.
	}
	resetCache();
	*ram = saved_word;
	cachedTlbs = saved_cache;
	cpuRegs.CP0.n.Config = saved_config;
	EmuConfig.Cpu.Recompiler = saved_rec;
}
} // namespace
