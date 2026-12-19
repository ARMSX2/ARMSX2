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

#include <cstdlib>
#include <cstring>
#include <sys/mman.h>

namespace
{
	enum class Write
	{
		Identical,
		AliasByte,
		Dma,
		Neighbor,
		OtherPage,
		TrackingReset,
		WrongValue,
	};

	// Install the real fault handler in a child so these tests leave the test
	// process's mappings, protection table and signal handlers untouched.
	int Exercise(Write kind)
	{
		if (!PageFaultHandler::Install())
			return 1;
		void* const memory = mmap(nullptr, sizeof(EEVM_MemoryAllocMess), PROT_READ | PROT_WRITE,
			MAP_ANONYMOUS | MAP_PRIVATE, -1, 0);
		if (memory == MAP_FAILED)
			return 2;
		eeMem = new (memory) EEVM_MemoryAllocMess;
		Cpu = &intCpu;
		EmuConfig.Cpu.Recompiler.EnableEE = false;
		EmuConfig.Cpu.Recompiler.EnableFastmem = false;
		EmuConfig.Cpu.Recompiler.EnableEECache = false;
		EmuConfig.Speedhacks.vuThread = false;
		IopThread::s_mode = IopThreadMode::Off;

		using namespace vtlb_private;
		const uptr base = reinterpret_cast<uptr>(eeMem->Main);
		VTLBVirtual pages[]{VTLBVirtual::fromPointer(base, 0), VTLBVirtual::fromPointer(base, VTLB_PAGE_SIZE)};
		vtlbdata.vmap = pages;
		vtlbdata.pmap[0] = VTLBPhysical::fromPointer(eeMem->Main);
		constexpr u32 addr = 0x10;
		constexpr u32 value = 0x01020304;
		std::memcpy(eeMem->Main + addr, &value, sizeof(value));
		if (PineOrder::Arm(1, value) || PineOrder::Arm(Ps2MemSize::ExposedRam, value) ||
			PineOrder::Arm(addr, value + 1) || !PineOrder::Arm(addr, value) || PineOrder::Arm(addr, value))
			return 3;
		PineOrder::OnLoad(addr + 4, 0x1000, value, 1);
		if (PineOrder::Result().observed || PineOrder::Result().gap)
			return 4;

		switch (kind)
		{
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
		}

		const u32 loaded = vtlb_memRead<mem32_t>(VTLB_PAGE_SIZE + addr);
		if (loaded != value)
			return 5;
		PineOrder::OnLoad(addr, 0x1004, kind == Write::WrongValue ? loaded + 1 : loaded, 2);
		// Later stores and loads must not alter the first observation.
		vtlb_memWrite<mem32_t>(addr, value + 1);
		PineOrder::OnLoad(addr, 0x1008, value + 1, 3);
		const auto result = PineOrder::Result();
		if (!result.armed || !result.observed || result.pc != 0x1004 || result.cycle != 2 ||
			result.value != value || result.addr != addr || result.pageSize != __pagesize)
			return 6;
		if (result.clean != (kind == Write::OtherPage) || result.clean == result.gap)
			return 7;
		PineOrder::Reset();
		if (PineOrder::Result().armed || mmap_GetRamPageInfo(addr) != ProtMode_None)
			return 8;
		if (!PineOrder::Arm(addr, value + 1))
			return 9;
		PineOrder::Reset();
		vtlb_memWrite<mem32_t>(addr, 0);
		if (mmap_GetRamPageInfo(addr) != ProtMode_None)
			return 10;
		EmuConfig.Cpu.Recompiler.EnableEECache = true;
		if (PineOrder::Supported() || PineOrder::Arm(addr, 0))
			return 11;
		return 0;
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

	TEST(PineOrder, TrackingResetAndWrongValueBreakProof)
	{
		GTEST_FLAG_SET(death_test_style, "threadsafe");
		EXPECT_EXIT(std::_Exit(Exercise(Write::TrackingReset)), ::testing::ExitedWithCode(0), "");
		EXPECT_EXIT(std::_Exit(Exercise(Write::WrongValue)), ::testing::ExitedWithCode(0), "");
	}
} // namespace
#else
TEST(PineOrder, UnavailableOnUnsupportedHosts)
{
	EXPECT_FALSE(PineOrder::Supported());
}
#endif
