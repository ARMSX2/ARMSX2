// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The console's hard disk: what a game writes is what the image gets, wherever in the FIFO the transfer starts.

#include "HardDiskTestSupport.h"

#include "IopMem.h"
#include "R3000A.h"

#include <gtest/gtest.h>

#include <cstring>
#include <memory>
#include <string>
#include <vector>

using namespace HardDiskTest;

namespace
{
	constexpr u32 kBuffer = 0x20000;

	class HardDisk : public ::testing::Test
	{
	protected:
		void SetUp() override
		{
			iopMem = m_iop_block.get();
			psxCpu = &psxInt;
			std::memset(&dev9, 0, sizeof(dev9));
			dev9.ata = m_ata.get();
			EmuConfig.DEV9.HddEnable = true;
			ASSERT_TRUE(CreateImage(m_path));
			ASSERT_EQ(m_ata->Open(m_path), 0);
		}

		void TearDown() override
		{
			CloseDisk();
			FileSystem::DeleteFilePath(m_path.c_str());
			iopMem = m_saved_iop;
			psxCpu = m_saved_cpu;
			psxRegs = *m_saved_regs;
			dev9 = *m_saved_dev9;
			EmuConfig.DEV9 = m_saved_config;
		}

		// Everything written is in the image once the disk is closed.
		void CloseDisk() { m_ata->Close(); }

		const std::string m_path = ::testing::TempDir() + "hard_disk_test.raw";

	private:
		const std::unique_ptr<IopVM_MemoryAllocMess> m_iop_block = std::make_unique<IopVM_MemoryAllocMess>();
		const std::unique_ptr<dev9Struct> m_saved_dev9 = std::make_unique<dev9Struct>(dev9);
		const std::unique_ptr<psxRegisters> m_saved_regs = std::make_unique<psxRegisters>(psxRegs);
		const std::unique_ptr<ATA> m_ata = std::make_unique<ATA>();
		const Pcsx2Config::DEV9Options m_saved_config = EmuConfig.DEV9;
		decltype(iopMem) const m_saved_iop = iopMem;
		decltype(psxCpu) const m_saved_cpu = psxCpu;
	};
} // namespace

// The FIFO is a ring of 16 sectors, so a transfer that starts inside it goes on at its start.
TEST_F(HardDisk, AWriteThatWrapsInTheFifoReachesTheImageWhole)
{
	constexpr u32 count = SPD_DBUF_AVAIL_MAX;
	u8 seed = kImageSeed;
	u32 sector = 100;
	for (const int fifo_position : {0, 512, 4096})
	{
		const std::vector<u8> data = Data(++seed, count);
		std::memcpy(&iopMem->Main[kBuffer], data.data(), data.size());

		sector += count * 2;
		StartTransfer(true, sector, count);
		dev9.fifo_bytes_read = fifo_position;
		dev9.fifo_bytes_write = fifo_position;
		Dma(true, kBuffer, count);
		EXPECT_EQ(DEV9read16(ATA_R_STATUS) & (ATA_STAT_BUSY | ATA_STAT_DRQ), 0) << "the disk waits for more";
	}

	CloseDisk();
	for (; seed != kImageSeed; seed--, sector -= count * 2)
	{
		EXPECT_EQ(ReadImage(m_path, sector, count), Data(seed, count)) << "write " << seed - kImageSeed;
		EXPECT_EQ(ReadImage(m_path, sector + count, count), Data(kImageSeed, count, sector + count));
	}
}
