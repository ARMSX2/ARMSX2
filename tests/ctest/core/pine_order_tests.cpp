// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "DebugTools/PineOrder.h"

#include <gtest/gtest.h>

#if defined(__linux__) && !defined(__ANDROID__)
#include "Config.h"
#include "Common.h"
#include "IopThread/IopThreadMode.h"
#include "vtlb.h"

#include "common/HostSys.h"

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <sys/mman.h>
#include <sys/uio.h>
#include <thread>
#include <unistd.h>

namespace
{
#ifdef ARCH_ARM64
	enum class FastWrite
	{
		Identical, Worker, Disjoint, LostProtection, Remap, Remove, Mode, Code, Reset,
		TransientPermission, WrongVirtualPage, WrongFastmemPage, ForeignArena, Partial, WritableHole, Untracked,
	};

	int FastExercise(FastWrite kind)
	{
		SysMemory::ReserveMemory();
		if (!SysMemory::IsAllocated() || !SysMemory::HasCodeMemory())
			return 1;
		eeMem = new (SysMemory::GetEEMem()) EEVM_MemoryAllocMess;
		Cpu = &recCpu;
		EmuConfig.Cpu.Recompiler.EnableEE = true;
		EmuConfig.Cpu.Recompiler.EnableFastmem = true;
		EmuConfig.Cpu.Recompiler.EnableEECache = false;
		EmuConfig.Speedhacks.vuThread = false;
		IopThread::s_mode = IopThreadMode::Off;
		if (!vtlb_Core_Alloc())
			return 2;
		const u32 offset = __pagesize;
		constexpr u32 alias = 0x40000000;
		constexpr u32 value = 42;
		const u32 addr = offset + 16;
		vtlb_MapBlock(eeMem->Main, 0, 2 * __pagesize);
		vtlb_VMap(0, 0, 2 * __pagesize);
		vtlb_VMap(alias, offset, __pagesize);
		const uptr base = vtlb_private::vtlbdata.fastmem_base;
		auto* const first = reinterpret_cast<volatile u32*>(base + addr);
		auto* const other = reinterpret_cast<volatile u32*>(base + alias + 16);
		*first = value;
		if (kind == FastWrite::Partial || kind == FastWrite::WritableHole)
		{
			if (__pagesize == vtlb_private::VTLB_PAGE_SIZE)
				return 0;
			constexpr u32 partial = 0x50000000;
			vtlb_VMap(partial, offset, vtlb_private::VTLB_PAGE_SIZE);
			void* const ptr = reinterpret_cast<void*>(base + partial);
			if (kind == FastWrite::WritableHole)
			{
				if (mprotect(ptr, __pagesize, PROT_READ | PROT_WRITE))
					return 18;
				return PineOrder::Arm(addr, value) ? 19 : 0;
			}
			// A protection update must leave the unbacked fastmem range
			// inaccessible. Probe without taking a fatal host fault.
			u32 copy;
			iovec local{&copy, sizeof(copy)}, remote{ptr, sizeof(copy)};
			for (const auto mode : {PageAccess_ReadOnly(), PageAccess_ReadWrite()})
			{
				vtlb_UpdateFastmemProtection(offset, __pagesize, mode);
				if (process_vm_readv(getpid(), &local, 1, &remote, 1, 0) != -1 || errno != EFAULT)
					return 20;
			}
		}
		if (kind == FastWrite::Untracked)
		{
			vtlb_VMapUnmap(alias, __pagesize);
			vtlb_VMapUnmap(offset, __pagesize);
			return PineOrder::Arm(addr, value) ? 10 : 0;
		}
		if (kind == FastWrite::ForeignArena)
		{
			vtlb_private::vtlbdata.fastmem_base += __pagesize;
			return PineOrder::Supported() || PineOrder::Arm(addr, value) ? 11 : 0;
		}
		if (kind == FastWrite::WrongVirtualPage || kind == FastWrite::WrongFastmemPage)
		{
			auto* const map = vtlb_private::vtlbdata.vmap;
			const u32 at = kind == FastWrite::WrongVirtualPage ? alias : 0;
			map[at >> vtlb_private::VTLB_PAGE_BITS] = vtlb_private::VTLBVirtual::fromPointer(
				reinterpret_cast<uptr>(eeMem->Main + (at ? 0 : offset)), at);
			return PineOrder::Arm(addr, value) ? 12 : 0;
		}
		if (*other != value || !PineOrder::Arm(addr, value))
			return 3;
		if (!PineOrder::Result().fastmem || PineOrder::Result().aliases != 2)
			return 13;
		switch (kind)
		{
			case FastWrite::Untracked:
			case FastWrite::WritableHole:
			case FastWrite::ForeignArena:
			case FastWrite::WrongVirtualPage:
			case FastWrite::WrongFastmemPage:
				return 14;
			case FastWrite::Partial:
				break;
			case FastWrite::TransientPermission:
				vtlb_UpdateFastmemProtection(offset, __pagesize, PageAccess_ReadWrite());
				*other = value;
				vtlb_UpdateFastmemProtection(offset, __pagesize, PageAccess_ReadOnly());
				break;
			case FastWrite::Identical:
				*other = value;
				// The same host page is now writable. A repeated report
				// cannot be fixed by retrying the same instruction.
				if (PageFaultHandler::HandlePageFault(nullptr, reinterpret_cast<void*>(base + alias + 16), true) !=
					PageFaultHandler::HandlerResult::ExecuteNextHandler)
					return 16;
				break;
			case FastWrite::Worker:
				std::thread([other] { other[1] = 5; }).join();
				break;
			case FastWrite::Disjoint:
				vtlb_memWrite<mem32_t>(alias + 20, 7);
				if (first[1] != 7)
					return 4;
				break;
			case FastWrite::LostProtection:
				if (mprotect(reinterpret_cast<void*>(base + alias), __pagesize, PROT_READ | PROT_WRITE))
					return 5;
				break;
			case FastWrite::Remap:
				vtlb_VMap(alias, 0, __pagesize);
				vtlb_VMap(alias, offset, __pagesize);
				break;
			case FastWrite::Remove:
				vtlb_VMapUnmap(alias, __pagesize);
				vtlb_VMap(alias, offset, __pagesize);
				break;
			case FastWrite::Mode:
				EmuConfig.Cpu.Recompiler.EnableFastmem = false;
				if (PageFaultHandler::HandlePageFault(nullptr, reinterpret_cast<void*>(base + alias + 16), true) !=
					PageFaultHandler::HandlerResult::ContinueExecution)
					return 15;
				*other = value;
				break;
			case FastWrite::Code:
				mmap_MarkCountedRamPage(addr);
				break;
			case FastWrite::Reset:
				PineOrder::Reset();
				break;
		}
		PineOrder::OnLoad(addr, 0x100, *first, 7);
		const auto result = PineOrder::Result();
		if (kind != FastWrite::Reset && (!result.observed || result.loaded != value ||
			result.clean != (kind == FastWrite::Disjoint || kind == FastWrite::Partial) || result.gap == result.clean))
			return 6;
		if ((kind == FastWrite::Identical && result.faultOffset != addr) ||
			(kind == FastWrite::Worker && result.faultOffset != addr + 4))
			return 7;
		PineOrder::Reset();
		EmuConfig.Cpu.Recompiler.EnableFastmem = true;
		if (kind == FastWrite::Code)
		{
			if (mmap_GetRamPageInfo(addr) != ProtMode_Write)
				return 8;
			mmap_ResetBlockTracking();
		}
		*other = 3;
		*first = 4;
		if (*other != 4 || !PineOrder::Arm(addr, 4))
			return 9;
		if (kind == FastWrite::Remap)
		{
			// A permission change on the old backing must not lift protection
			// on a guest address that has since moved off it.
			vtlb_UpdateFastmemProtection(0, __pagesize, PageAccess_ReadWrite());
			*other = 4;
			if (PineOrder::Result().faultOffset != addr)
				return 17;
		}
		PineOrder::Reset();
		return 0;
	}

	TEST(PineOrder, FastmemAliasesAndThreads)
	{
		GTEST_FLAG_SET(death_test_style, "threadsafe");
		EXPECT_EXIT(std::_Exit(FastExercise(FastWrite::Identical)), ::testing::ExitedWithCode(0), "");
		EXPECT_EXIT(std::_Exit(FastExercise(FastWrite::Worker)), ::testing::ExitedWithCode(0), "");
		EXPECT_EXIT(std::_Exit(FastExercise(FastWrite::Disjoint)), ::testing::ExitedWithCode(0), "");
	}

	TEST(PineOrder, FastmemMappingChangesAndOwnership)
	{
		GTEST_FLAG_SET(death_test_style, "threadsafe");
		EXPECT_EXIT(std::_Exit(FastExercise(FastWrite::LostProtection)), ::testing::ExitedWithCode(0), "");
		EXPECT_EXIT(std::_Exit(FastExercise(FastWrite::Remap)), ::testing::ExitedWithCode(0), "");
		EXPECT_EXIT(std::_Exit(FastExercise(FastWrite::Remove)), ::testing::ExitedWithCode(0), "");
		EXPECT_EXIT(std::_Exit(FastExercise(FastWrite::Mode)), ::testing::ExitedWithCode(0), "");
		EXPECT_EXIT(std::_Exit(FastExercise(FastWrite::Code)), ::testing::ExitedWithCode(0), "");
		EXPECT_EXIT(std::_Exit(FastExercise(FastWrite::Reset)), ::testing::ExitedWithCode(0), "");
		EXPECT_EXIT(std::_Exit(FastExercise(FastWrite::TransientPermission)), ::testing::ExitedWithCode(0), "");
	}

	TEST(PineOrder, FastmemWindowMatchesGuestMapInBothDirections)
	{
		GTEST_FLAG_SET(death_test_style, "threadsafe");
		EXPECT_EXIT(std::_Exit(FastExercise(FastWrite::WrongVirtualPage)), ::testing::ExitedWithCode(0), "");
		EXPECT_EXIT(std::_Exit(FastExercise(FastWrite::WrongFastmemPage)), ::testing::ExitedWithCode(0), "");
		EXPECT_EXIT(std::_Exit(FastExercise(FastWrite::ForeignArena)), ::testing::ExitedWithCode(0), "");
		EXPECT_EXIT(std::_Exit(FastExercise(FastWrite::Partial)), ::testing::ExitedWithCode(0), "");
		EXPECT_EXIT(std::_Exit(FastExercise(FastWrite::WritableHole)), ::testing::ExitedWithCode(0), "");
		EXPECT_EXIT(std::_Exit(FastExercise(FastWrite::Untracked)), ::testing::ExitedWithCode(0), "");
	}
#endif

	enum class Write
	{
		Identical,
		AliasByte,
		Dma,
		Neighbor,
		OtherPage,
		TrackingReset,
		WrongValue,
		Disjoint,
		WideOverlap,
		UnknownAfterDisjoint,
		CrossPage,
		OtherThread,
		AliasBeforeArm,
		AliasAfterArm,
		TransientVirtualAlias,
		TransientPhysicalAlias,
		ProtectionLost,
		ModeChange,
	};

	// Install the real fault handler in a child so these tests leave the test
	// process's mappings, protection table and signal handlers untouched.
	int Exercise(Write kind)
	{
		if (!PageFaultHandler::Install())
			return 1;
		SysMemory::ReserveMemory();
		if (!SysMemory::IsAllocated())
			return 2;
		eeMem = new (SysMemory::GetEEMem()) EEVM_MemoryAllocMess;
		Cpu = &intCpu;
		EmuConfig.Cpu.Recompiler.EnableEE = false;
		EmuConfig.Cpu.Recompiler.EnableFastmem = false;
		EmuConfig.Cpu.Recompiler.EnableEECache = false;
		EmuConfig.Speedhacks.vuThread = false;
		IopThread::s_mode = IopThreadMode::Off;

		using namespace vtlb_private;
		// Check a nonzero file offset too. Both virtual pages alias this host page.
		const u32 offset = kind == Write::Disjoint || kind == Write::WideOverlap || kind == Write::UnknownAfterDisjoint ?
			__pagesize : 0;
		const uptr base = reinterpret_cast<uptr>(eeMem->Main + offset);
		vtlbdata.vmap = reinterpret_cast<VTLBVirtual*>(SysMemory::GetVTLBVirtualMap());
		vtlbdata.vmap[0] = VTLBVirtual::fromPointer(base, 0);
		vtlbdata.vmap[1] = VTLBVirtual::fromPointer(base, VTLB_PAGE_SIZE);
		vtlbdata.pmap[offset >> VTLB_PAGE_BITS] = VTLBPhysical::fromPointer(eeMem->Main + offset);
		constexpr u32 addr = 0x10;
		constexpr u32 value = 0x01020304;
		const u32 physical = offset + addr;
		std::memcpy(eeMem->Main + physical, &value, sizeof(value));
		const auto alias = [] {
			const int fd = static_cast<int>(reinterpret_cast<intptr_t>(SysMemory::GetDataFileHandle()));
			return mmap(nullptr, __pagesize, PROT_READ | PROT_WRITE, MAP_SHARED, fd, HostMemoryMap::EEmemOffset);
		};
		if (kind == Write::AliasBeforeArm)
		{
			void* extra = alias();
			if (extra == MAP_FAILED || PineOrder::Arm(physical, value))
				return 17;
			return munmap(extra, __pagesize);
		}
		if (PineOrder::Arm(1, value) || PineOrder::Arm(Ps2MemSize::ExposedRam, value) ||
			PineOrder::Arm(physical, value + 1) || !PineOrder::Arm(physical, value) || PineOrder::Arm(physical, value))
			return 3;
		PineOrder::OnLoad(physical + 4, 0x1000, value, 1);
		if (PineOrder::Result().observed || PineOrder::Result().gap)
			return 4;

		switch (kind)
		{
			case Write::AliasBeforeArm:
				return 18;
			case Write::AliasAfterArm:
			{
				void* extra = alias();
				if (extra == MAP_FAILED)
					return 19;
				std::memcpy(static_cast<u8*>(extra) + addr, &value, sizeof(value));
				PineOrder::OnLoad(physical, 0x1004, value, 2);
				if (munmap(extra, __pagesize) != 0)
					return 20;
				break;
			}
			case Write::TransientVirtualAlias:
			case Write::TransientPhysicalAlias:
			{
				void* extra = alias();
				if (extra == MAP_FAILED)
					return 22;
				const auto map = [kind](void* buffer) {
					if (kind == Write::TransientVirtualAlias)
						vtlb_VMapBuffer(VTLB_PAGE_SIZE, buffer, VTLB_PAGE_SIZE);
					else
					{
						vtlb_MapBlock(buffer, 0, VTLB_PAGE_SIZE);
						vtlb_VMap(VTLB_PAGE_SIZE, 0, VTLB_PAGE_SIZE);
					}
				};
				map(extra);
				vtlb_memWrite<mem32_t>(VTLB_PAGE_SIZE + addr, value);
				map(eeMem->Main);
				if (munmap(extra, __pagesize) != 0)
					return 23;
				break;
			}
			case Write::ProtectionLost:
				if (mprotect(eeMem->Main, __pagesize, PROT_READ | PROT_WRITE) != 0)
					return 21;
				break;
			case Write::Identical:
				vtlb_memWrite<mem32_t>(addr, value);
				break;
			case Write::AliasByte:
				vtlb_memWrite<mem8_t>(VTLB_PAGE_SIZE + addr + 2, 0xff);
				vtlb_memWrite<mem8_t>(VTLB_PAGE_SIZE + addr + 2, 2);
				break;
			case Write::Dma:
			{
				const u32 block[4]{value, 2, 3, 4};
				std::memcpy(dmaGetAddr(addr, true), block, sizeof(block));
				break;
			}
			case Write::Neighbor:
				eeMem->Main[__pagesize - 1] = 0xff;
				break;
			case Write::OtherPage:
				eeMem->Main[__pagesize] = 0xff;
				break;
			case Write::TrackingReset:
				mmap_ResetBlockTracking();
				break;
			case Write::WrongValue:
				break;
			case Write::ModeChange:
				EmuConfig.Cpu.Recompiler.EnableEECache = true;
				if (!PineOrder::Result().gap)
					return 14;
				EmuConfig.Cpu.Recompiler.EnableEECache = false;
				break;
			case Write::CrossPage:
			{
				alignas(16) const u32 block[4]{1, 2, 3, 4};
				vtlb_memWrite128(VTLB_PAGE_SIZE - 8, r128_load(block));
				break;
			}
			case Write::OtherThread:
				std::thread([] { vtlb_memWrite<mem32_t>(addr + 4, 1); }).join();
				break;
			case Write::Disjoint:
			case Write::WideOverlap:
			case Write::UnknownAfterDisjoint:
			{
				alignas(16) const u32 block[4]{42, 17, value, 9};
				vtlb_memWrite128(0, r128_load(block));
				vtlb_memWrite<mem32_t>(VTLB_PAGE_SIZE + addr + 4, 0x11223344);
				vtlb_memWrite<mem64_t>(addr + 8, 0x1122334455667788ULL);
				vtlb_memWrite<mem16_t>(VTLB_PAGE_SIZE + addr + 16, 0x1234);
				vtlb_memWrite<mem8_t>(addr + 18, 0xab);
				if (std::memcmp(eeMem->Main + offset, block, sizeof(block)) ||
					vtlb_memRead<mem32_t>(addr + 4) != 0x11223344 ||
					vtlb_memRead<mem64_t>(addr + 8) != 0x1122334455667788ULL ||
					vtlb_memRead<mem16_t>(addr + 16) != 0x1234 || vtlb_memRead<mem8_t>(addr + 18) != 0xab)
					return 12;
				if (PineOrder::Result().gap)
					return 13;
				if (kind == Write::WideOverlap)
					vtlb_memWrite128(VTLB_PAGE_SIZE + addr - 8, r128_load(block));
				if (kind == Write::UnknownAfterDisjoint)
					eeMem->Main[physical + 20] = 1;
				break;
			}
		}

		const u32 loaded = vtlb_memRead<mem32_t>(VTLB_PAGE_SIZE + addr);
		if (loaded != value)
			return 5;
		PineOrder::OnLoad(physical, 0x1004, kind == Write::WrongValue ? loaded + 1 : loaded, 2);
		// Later stores and loads must not alter the first observation.
		vtlb_memWrite<mem32_t>(addr, value + 1);
		PineOrder::OnLoad(physical, 0x1008, value + 1, 3);
		const auto result = PineOrder::Result();
		if (!result.armed || !result.observed || result.pc != 0x1004 || result.cycle != 2 ||
			result.value != value || result.addr != physical || result.pageSize != __pagesize)
			return 6;
		if (result.clean != (kind == Write::OtherPage || kind == Write::Disjoint) || result.clean == result.gap)
			return 7;
		const char* const reason = result.clean ? "" :
			(kind == Write::TrackingReset || kind == Write::AliasAfterArm || kind == Write::ProtectionLost ||
				kind == Write::TransientVirtualAlias || kind == Write::TransientPhysicalAlias) ? "guardLost" :
			kind == Write::WrongValue ? "valueMismatch" :
			kind == Write::ModeChange ? "modeChanged" : "pageWrite";
		if (std::strcmp(result.reason, reason) ||
			(result.faultOffset != UINT32_MAX) != (std::strcmp(reason, "pageWrite") == 0))
			return 15;
		if ((kind == Write::AliasByte && result.faultOffset != physical + 2) ||
			(kind == Write::UnknownAfterDisjoint && result.faultOffset != physical + 20) ||
			(kind == Write::Neighbor && result.faultOffset != __pagesize - 1))
			return 16;
		PineOrder::Reset();
		if (PineOrder::Result().armed || mmap_GetRamPageInfo(physical) != ProtMode_None)
			return 8;
		if (!PineOrder::Arm(physical, value + 1))
			return 9;
		PineOrder::Reset();
		vtlb_memWrite<mem32_t>(addr, 0);
		if (mmap_GetRamPageInfo(physical) != ProtMode_None)
			return 10;
		EmuConfig.Cpu.Recompiler.EnableEECache = true;
		if (PineOrder::Supported() || PineOrder::Arm(physical, 0))
			return 11;
		return 0;
	}

	TEST(PineOrder, TransientForeignMappingsBreakProofEvenAfterRestoration)
	{
		GTEST_FLAG_SET(death_test_style, "threadsafe");
		EXPECT_EXIT(std::_Exit(Exercise(Write::TransientVirtualAlias)), ::testing::ExitedWithCode(0), "");
		EXPECT_EXIT(std::_Exit(Exercise(Write::TransientPhysicalAlias)), ::testing::ExitedWithCode(0), "");
	}

	TEST(PineOrder, UnknownMappingsAndLostHostProtectionCannotProveOrder)
	{
		GTEST_FLAG_SET(death_test_style, "threadsafe");
		EXPECT_EXIT(std::_Exit(Exercise(Write::AliasBeforeArm)), ::testing::ExitedWithCode(0), "");
		EXPECT_EXIT(std::_Exit(Exercise(Write::AliasAfterArm)), ::testing::ExitedWithCode(0), "");
		EXPECT_EXIT(std::_Exit(Exercise(Write::ProtectionLost)), ::testing::ExitedWithCode(0), "");
	}

	TEST(PineOrder, IdenticalStoreAndRestoredAliasStillBreakProof)
	{
		GTEST_FLAG_SET(death_test_style, "threadsafe");
		EXPECT_EXIT(std::_Exit(Exercise(Write::Identical)), ::testing::ExitedWithCode(0), "");
		EXPECT_EXIT(std::_Exit(Exercise(Write::AliasByte)), ::testing::ExitedWithCode(0), "");
	}

	TEST(PineOrder, DirectDmaAndUnrelatedWriteOnSamePageBreakProof)
	{
		GTEST_FLAG_SET(death_test_style, "threadsafe");
		EXPECT_EXIT(std::_Exit(Exercise(Write::Dma)), ::testing::ExitedWithCode(0), "");
		EXPECT_EXIT(std::_Exit(Exercise(Write::Neighbor)), ::testing::ExitedWithCode(0), "");
	}

	TEST(PineOrder, FirstMatchingLoadSurvivesOtherPageWrites)
	{
		GTEST_FLAG_SET(death_test_style, "threadsafe");
		EXPECT_EXIT(std::_Exit(Exercise(Write::OtherPage)), ::testing::ExitedWithCode(0), "");
	}

	TEST(PineOrder, OnlyDisjointTypedStoresMayShareTheGuardedPage)
	{
		GTEST_FLAG_SET(death_test_style, "threadsafe");
		EXPECT_EXIT(std::_Exit(Exercise(Write::Disjoint)), ::testing::ExitedWithCode(0), "");
		EXPECT_EXIT(std::_Exit(Exercise(Write::WideOverlap)), ::testing::ExitedWithCode(0), "");
		EXPECT_EXIT(std::_Exit(Exercise(Write::UnknownAfterDisjoint)), ::testing::ExitedWithCode(0), "");
	}

	TEST(PineOrder, CrossPageAndNonOwnerStoresStillFault)
	{
		GTEST_FLAG_SET(death_test_style, "threadsafe");
		EXPECT_EXIT(std::_Exit(Exercise(Write::CrossPage)), ::testing::ExitedWithCode(0), "");
		EXPECT_EXIT(std::_Exit(Exercise(Write::OtherThread)), ::testing::ExitedWithCode(0), "");
	}

	TEST(PineOrder, TrackingResetAndWrongValueBreakProof)
	{
		GTEST_FLAG_SET(death_test_style, "threadsafe");
		EXPECT_EXIT(std::_Exit(Exercise(Write::TrackingReset)), ::testing::ExitedWithCode(0), "");
		EXPECT_EXIT(std::_Exit(Exercise(Write::WrongValue)), ::testing::ExitedWithCode(0), "");
		EXPECT_EXIT(std::_Exit(Exercise(Write::ModeChange)), ::testing::ExitedWithCode(0), "");
	}
} // namespace
#else
TEST(PineOrder, UnavailableOnUnsupportedHosts)
{
	EXPECT_FALSE(PineOrder::Supported());
}
#endif
