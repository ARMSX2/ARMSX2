// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "harness/RecompilerTestEnvironment.h"

#include "common/Assertions.h"
#include "common/Console.h"
#include "DebugTools/Debug.h"
#include "DebugTools/PineEntry.h"
#include "DebugTools/PineTrace.h"
#include "Hw.h"
#include "IopMem.h"
#include "IopThread/IopThreadMode.h"
#include "Memory.h"
#include "R3000A.h"
#include "R5900.h"
#include "R5900OpcodeTables.h"
#include "VMManager.h"
#include "VU.h"
#include "Vif.h"
#include "Vif_Dma.h"
#include "Vif_Dynarec.h"
#include "Vif_Unpack.h"
#include "ps2/HwInternal.h"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <gtest/gtest.h>
#include <initializer_list>

#if defined(PCSX2_DEVBUILD) && GTEST_HAS_DEATH_TEST
namespace
{
	using namespace PineTrace;

	void CheckEvent(size_t index, std::string_view name, std::string_view text)
	{
		ASSERT_LT(index, Events().size());
		const auto& event = Events()[index];
		ASSERT_LT(event.channel, Channels().size());
		EXPECT_EQ(name, Channels()[event.channel].name);
		EXPECT_EQ(event.sequence, index + 1);
		EXPECT_EQ(text, event.text);
		EXPECT_TRUE(event.cpu_thread);
		EXPECT_EQ(Counts()[event.channel].redacted, 0u);
		EXPECT_EQ(Counts()[event.channel].dropped, 0u);
		EXPECT_EQ(Counts()[event.channel].truncated, 0u);
	}

	void CheckSelection(std::string_view source, void (*exercise)(), std::initializer_list<std::string_view> expected)
	{
		SCOPED_TRACE(source);
		const std::string_view selection[]{source};
		ASSERT_TRUE(Begin(selection, 8));
		exercise();
		End();
		EXPECT_FALSE(Active());
		ASSERT_EQ(Events().size(), expected.size());
		size_t index = 0;
		for (const auto& text : expected)
			CheckEvent(index++, source, text);
		for (size_t i = 0; i < Counts().size(); ++i)
		{
			const bool selected = source == Channels()[i].name;
			EXPECT_EQ(Counts()[i].selected, selected);
			EXPECT_EQ(Counts()[i].seen, selected ? expected.size() : 0u);
		}
	}

	void MaskedUnpack()
	{
		// One masked V4-32 vector. X takes the row, Y takes the column.
		alignas(16) const u32 input[4] = {1, 2, 3, 4};
		vif0.cmd = 0x7c;
		vif0.usn = 0;
		vif0.cl = 0;
		vif0.tag.addr = 0;
		vif0.start_aligned = 0;
		vif0.MaskRow._u32[0] = 11;
		vif0.MaskCol._u32[0] = 22;
		vif0Regs.num = 1;
		vif0Regs.cycle.cl = 1;
		vif0Regs.cycle.wl = 1;
		vif0Regs.mode = 0;
		vif0Regs.mask = 0x09;
		resetNewVif(0);
		constexpr std::string_view names[]{"ee.mskpath3"};
		for (bool cached : {false, true})
		{
			std::memset(vuRegs[0].Mem, 0, sizeof(input));
			ASSERT_TRUE(Begin(names, 16));
			dVifUnpack<0>(reinterpret_cast<const u8*>(input), false);
			End();
			const std::array<u32, 4> expected{11, 22, 3, 4};
			EXPECT_EQ(std::memcmp(vuRegs[0].Mem, expected.data(), sizeof(input)), 0);
			EXPECT_FALSE(TraceActive(EE.MSKPATH3));
			EXPECT_EQ(Counts()[4].seen, cached ? 0u : 1u);
			EXPECT_EQ(Counts()[17].seen, 0u);
			ASSERT_EQ(Events().size(), cached ? 0u : 1u);
			if (!cached)
			{
				CheckEvent(0, "ee.mskpath3", "Moving row");
				EXPECT_FALSE(Events()[0].has_context);
			}
		}
	}

	void RunCacheAndTlb()
	{
		cpuRegs.CP0.n.Index = 1;
		cpuRegs.CP0.n.PageMask = 0;
		cpuRegs.CP0.n.EntryHi = 0;
		cpuRegs.CP0.n.EntryLo0 = cpuRegs.CP0.n.EntryLo1 = 0;
		tlb[1].EntryHi.UL = 0x20000;
		tlb[1].PageMask.Mask = 0;
		cpuRegs.code = 0x42000001;
		R5900::Interpreter::OpcodeImpl::COP0::TLBR();
		cpuRegs.code = 0xbc160040; // CACHE DXIN, 64(zero)
		R5900::Interpreter::OpcodeImpl::CACHE();
		EXPECT_EQ(cpuRegs.CP0.n.EntryHi, 0x20000u);
	}

	void CacheAndTlb()
	{
		constexpr std::string_view names[]{"ee.cache"};
		EmuConfig.Cpu.Recompiler.EnableEECache = false;
		EXPECT_FALSE(Begin(names, 4));
		EmuConfig.Cpu.Recompiler.EnableEECache = true;
		Cpu = &recCpu;
		EXPECT_FALSE(Begin(names, 4));
		Cpu = &intCpu;
		CheckSelection("ee.cop0", RunCacheAndTlb, {"COP0_TLBR 1:0,0,0,0"});
		EXPECT_FALSE(TraceActive(EE.COP0));
		CheckSelection("ee.cache", RunCacheAndTlb, {"CACHE DXIN addr 40, index 1, way 0, flag 0"});
		EXPECT_FALSE(TraceActive(EE.Cache));
	}

	void RunHardwareAndMemory()
	{
		// The first address past the extended DMA controller register zone.
		constexpr u32 unknown = 0x1000f600;
		psHu32(unknown) = 0x1234;
		EXPECT_EQ(hwRead32<0xf>(unknown), 0x1234u);
		EXPECT_EQ(hwRead32<0x2>(IPU_BP), 0u);
		EXPECT_EQ(iopMemRead8(0x11000000), 0u);
		iopMemWrite32(0x1f801820, 0x30000007);
		EXPECT_EQ(iopMemRead32(0x1f801820), 0x30000007u);
	}

	void HardwareAndMemory()
	{
		CheckSelection("ee.unknownhw", RunHardwareAndMemory, {"HwRead32 @ 0x1000F600/Unknown -> 0x00001234"});
		EXPECT_FALSE(TraceActive(EE.UnknownHw));
		CheckSelection("ee.ipu", RunHardwareAndMemory, {"read32: IPU_BP=0x00000000"});
		EXPECT_FALSE(TraceActive(EE.IPU));
		CheckSelection("iop.memory", RunHardwareAndMemory, {"err lb 11000000"});
		EXPECT_FALSE(TraceActive(IOP.Memory));
		CheckSelection("iop.mdec", RunHardwareAndMemory, {"mdec0 write 30000007", "mdec0 read 30000007"});
		EXPECT_FALSE(TraceActive(IOP.MDEC));
	}

	void Exercise(void (*run)())
	{
		VMManager::Internal::SetStateForTests(VMState::Paused);
		PineDebug::Entry::ConfigureRunner(false);
		EmuConfig.Trace.Enabled = false;
		EmuConfig.HostFs = EmuConfig.DEV9.EthEnable = EmuConfig.DEV9.HddEnable = false;
		EmuConfig.AutosaveOnShutdown = false;
		EmuConfig.AutosaveIntervalMinutes = 0;
		for (auto& card : EmuConfig.Mcd)
			card.Enabled = false;
		IopThread::s_mode = IopThreadMode::Off;
		Cpu = &intCpu;
		psxCpu = &psxInt;
		run();
		const auto* result = ::testing::UnitTest::GetInstance()->current_test_info()->result();
		for (int i = 0; i < result->total_part_count(); ++i)
		{
			const auto& part = result->GetTestPartResult(i);
			if (part.failed())
				std::fprintf(stderr, "line %d %s\n", part.line_number(), part.message());
		}
		std::_Exit(::testing::Test::HasFailure() ? 1 : 0);
	}

	TEST(PineTraceProof, RowMaskIsObservedOnlyOnCompilation)
	{
		GTEST_FLAG_SET(death_test_style, "threadsafe");
		EXPECT_EXIT(Exercise(MaskedUnpack), ::testing::ExitedWithCode(0), "");
	}

	TEST(PineTraceProof, CacheInvalidateAndTlbRead)
	{
		GTEST_FLAG_SET(death_test_style, "threadsafe");
		EXPECT_EXIT(Exercise(CacheAndTlb), ::testing::ExitedWithCode(0), "");
	}

	TEST(PineTraceProof, ReadsAndWritesReachHardwareHandlers)
	{
		GTEST_FLAG_SET(death_test_style, "threadsafe");
		EXPECT_EXIT(Exercise(HardwareAndMemory), ::testing::ExitedWithCode(0), "");
	}
}
#endif
