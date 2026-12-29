// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// Devices that write IOP RAM themselves, some of them long after the DMA was started: the IOP runs the code they
// wrote, not what it had compiled from the bytes before.
//
// Each test compiles a small program, has the device write another one over it, and runs the address again.

#include "harness/JitTestHarness.h"

#include "CDVD/CDVD.h"
#include "CDVD/CDVDcommon.h"
#include "CDVD/CDVD_internal.h"
#include "Common.h"
#include "Config.h"
#include "DEV9/ATA/ATA.h"
#include "DEV9/DEV9.h"
#include "IopDma.h"
#include "IopHw.h"
#include "IopMem.h"
#include "R3000A.h"
#include "SPU2/defs.h"
#include "SPU2/spu2.h"

#include "common/ScopedGuard.h"

#include <gtest/gtest.h>

#include <array>
#include <cstring>
#include <memory>
#include <vector>

using namespace recompiler_tests;
using namespace mips;

namespace
{
	constexpr u32 kProgram = 0x00014200;
	constexpr u32 kReadDma = 0x01000200; // CHCR: started, device to memory

	// `return value;`
	std::array<u32, 3> Program(u16 value) { return {ADDIU(reg::v0, reg::zero, value), JR(reg::ra), NOP}; }

	class IopSmcDevice : public ::testing::Test
	{
	protected:
		void SetUp() override
		{
			std::memcpy(m_iop_hw, iopHw, sizeof(iopHw));
			const auto old = Program(100);
			m_h.LoadProgramAt(kProgram, old.data(), old.size());
			m_h.SetPc(kProgram);
			m_h.Run();
			ASSERT_EQ(m_h.GetGprJit(reg::v0), 100u);
		}

		void TearDown() override
		{
			std::memcpy(iopHw, m_iop_hw, sizeof(iopHw));
			RecompilerTestEnvironment::HoldCounters();
		}

		u32 RunProgram()
		{
			// The device's completion, and the sound's next update, are not part of the test.
			psxRegs.interrupt = 0;
			RecompilerTestEnvironment::HoldCounters();
			m_h.SetPc(kProgram);
			m_h.SetRa(RecompilerTestEnvironment::kParkingPc);
			m_h.RunResume();
			return m_h.GetGprJit(reg::v0);
		}

		JitTestHarness m_h;
		u8 m_iop_hw[Ps2MemSize::IopHardware];
	};
} // namespace

TEST_F(IopSmcDevice, AHardDiskReadThatArrivesInPiecesReplacesCompiledCode)
{
	const auto saved_dev9 = std::make_unique<dev9Struct>(dev9);
	const auto saved_config = EmuConfig.DEV9;
	ScopedGuard restore = [&]() {
		dev9 = *saved_dev9;
		EmuConfig.DEV9 = saved_config;
	};
	EmuConfig.DEV9.HddEnable = true;
	std::memset(&dev9, 0, sizeof(dev9));
	ATA ata;
	dev9.ata = &ata;
	dev9.xfr_ctrl = SPD_XFR_DMAEN;

	// Two sectors. The second has the program in its second half, and the end of the FIFO's ring in the middle.
	constexpr int kRing = SPD_DBUF_AVAIL_MAX * 512;
	constexpr int kInTransfer = 768;
	const auto code = Program(200);
	std::memcpy(dev9.fifo, code.data(), sizeof(code));
	dev9.fifo_bytes_read = kRing - kInTransfer;
	dev9.fifo_bytes_write = dev9.fifo_bytes_read + 512;

	psxDma8(kProgram - kInTransfer, (2 << 16) | (512 / 4), kReadDma);
	ASSERT_EQ(dev9.dma_iop_transfered, 512);
	EXPECT_EQ(RunProgram(), 100u) << "the program has not arrived yet";

	dev9.fifo_bytes_write += 512;
	DEV9runFIFO();
	ASSERT_EQ(dev9.dma_iop_transfered, 1024);
	EXPECT_EQ(RunProgram(), 200u);
}

TEST_F(IopSmcDevice, ASoundMemoryReadThatArrivesAfterItsStartReplacesCompiledCode)
{
	// The read runs over the end of sound memory and goes on at its start, so it is copied in two parts. The program
	// is the first thing in it, then the last.
	constexpr u32 kWords = 16;
	constexpr u32 kSoundMemory = 0x100000; // halfwords
	constexpr u32 kFrom = kSoundMemory - kWords; // half of the read is before the end
	V_Core& core = Cores[0];
	const auto saved_core = std::make_unique<std::array<u8, sizeof(V_Core)>>();
	std::memcpy(saved_core->data(), static_cast<void*>(&core), sizeof(core));
	const std::vector<s16> saved_mem(GetMemPtr(0), GetMemPtr(0) + kSoundMemory);
	const u64 saved_clock = lClocks;
	ScopedGuard restore = [&]() {
		std::memcpy(static_cast<void*>(&core), saved_core->data(), sizeof(core));
		std::memcpy(GetMemPtr(0), saved_mem.data(), kSoundMemory * sizeof(s16));
		lClocks = saved_clock;
	};

	u16 value = 100;
	for (const u32 word : {0u, kWords - 3})
	{
		SCOPED_TRACE(testing::Message() << "program at word " << word);
		const u16 old_value = value;
		value += 100;
		const auto code = Program(value);
		std::memcpy(GetMemPtr((kFrom + word * 2) % kSoundMemory), code.data(), sizeof(code));

		lClocks = psxRegs.cycle; // nothing to mix
		core.DMAICounter = 0;
		core.TSA = kFrom;
		HW_DMA4_MADR = kProgram - word * 4;
		psxDma4(HW_DMA4_MADR, (1 << 16) | kWords, kReadDma);
		ASSERT_EQ(core.ReadSize, kWords * 2);
		EXPECT_EQ(RunProgram(), old_value) << "the program has not arrived yet";

		core.FinishDMAread();
		ASSERT_EQ(core.ReadSize, 0u);
		EXPECT_EQ(RunProgram(), value);
	}
}

TEST_F(IopSmcDevice, ADiscsTableOfContentsReplacesCompiledCode)
{
	const cdvdStruct saved_drive = cdvd;
	const CDVD_API* const saved_api = CDVD;
	ScopedGuard restore = [&]() {
		cdvd = saved_drive;
		CDVD = saved_api;
	};

	// A DVD's table is one 2048 byte sector. The program is the last thing in it.
	CDVD_API api = CDVDapi_NoDisc;
	api.getTOC = [](void* toc) -> s32 {
		const auto code = Program(200);
		std::memset(toc, 0, 2048);
		std::memcpy(static_cast<u8*>(toc) + 2048 - sizeof(code), code.data(), sizeof(code));
		return 0;
	};
	CDVD = &api;
	cdvd.Ready = CDVD_DRIVE_READY;
	cdvd.DiscType = CDVD_TYPE_PS2DVD;
	cdvd.Status = CDVD_STATUS_PAUSE;
	cdvd.NCMDParamCnt = 1;
	HW_DMA3_MADR = kProgram + sizeof(Program(0)) - 2048;

	cdvdWrite(0x04, N_CD_GET_TOC);
	ASSERT_EQ(iopMemRead32(kProgram), Program(200)[0]);
	EXPECT_EQ(RunProgram(), 200u);
}
