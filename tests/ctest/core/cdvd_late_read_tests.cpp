// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// A host disc read that is not done when the emulated drive wants the sector: the ISO layer says so instead of
// blocking, the right sector arrives in the end, and the drive looks again later instead of stopping the emulation.

#include "CDVD/CDVD.h"
#include "CDVD/CDVDcommon.h"
#include "CDVD/IsoFileFormats.h"
#include "CDVD/ThreadedFileReader.h"
#include "Common.h"
#include "IopHw.h"
#include "IopMem.h"
#include "R3000A.h"

#include <gtest/gtest.h>

#include <chrono>
#include <condition_variable>
#include <cstring>
#include <memory>
#include <mutex>
#include <thread>

namespace
{
	constexpr u32 SECTORS = 4096;
	constexpr u32 CHUNK = 16; // sectors

	struct Gate
	{
		std::mutex mutex;
		std::condition_variable changed;
		bool open = true;
		bool fail = false;

		void Set(bool is_open, bool is_fail = false)
		{
			{
				std::lock_guard lock(mutex);
				open = is_open;
				fail = is_fail;
			}
			changed.notify_all();
		}
	};

	u8 SectorByte(u32 lsn) { return static_cast<u8>(lsn * 7 + (lsn >> 8) + 1); }

	// An image in memory whose reads stop at a gate.
	class GatedReader final : public ThreadedFileReader
	{
	public:
		explicit GatedReader(Gate& gate)
			: m_gate(gate)
		{
		}
		~GatedReader() override { Close(); }

		u32 GetBlockCount() const override { return SECTORS; }

	protected:
		bool Open2(std::string, Error*) override { return true; }
		void Close2() override {}

		Chunk ChunkForOffset(u64 offset) override
		{
			const u64 size = CHUNK * 2048;
			if (offset >= static_cast<u64>(SECTORS) * 2048)
				return {-1, 0, 0};
			return {static_cast<s64>(offset / size), offset / size * size, static_cast<u32>(size)};
		}

		int ReadChunk(void* dst, s64 chunk) override
		{
			std::unique_lock lock(m_gate.mutex);
			m_gate.changed.wait(lock, [this]() { return m_gate.open; });
			if (m_gate.fail)
				return 0;
			for (u32 i = 0; i < CHUNK; i++)
			{
				const u32 lsn = static_cast<u32>(chunk) * CHUNK + i;
				u8* sector = static_cast<u8*>(dst) + i * 2048;
				std::memset(sector, SectorByte(lsn), 2048);
				if (lsn == 16)
					std::memcpy(sector + 1, "CD001", 5);
			}
			return CHUNK * 2048;
		}

	private:
		Gate& m_gate;
	};

	class LateRead : public ::testing::Test
	{
	protected:
		void SetUp() override { ASSERT_TRUE(m_iso.Open(std::make_unique<GatedReader>(m_gate), "gated.iso", nullptr)); }
		void TearDown() override
		{
			m_gate.Set(true);
			m_iso.Close();
		}

		int Poll() { return m_iso.FinishRead3(m_sector, CDVD_MODE_2048); }

		int PollUntilDone()
		{
			int ret;
			for (int i = 0; (ret = Poll()) == -2 && i < 5000; i++)
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			return ret;
		}

		void ExpectSector(u32 lsn)
		{
			for (const u32 i : {0u, 1023u, 2047u})
				EXPECT_EQ(m_sector[i], SectorByte(lsn)) << "sector " << lsn << " byte " << i;
		}

		Gate m_gate;
		InputIsoFile m_iso;
		u8 m_sector[2352] = {};
	};
} // namespace

TEST_F(LateRead, ASectorTheHostHasIsThereAtTheFirstLook)
{
	m_iso.BeginRead2(1000);
	EXPECT_EQ(PollUntilDone(), 0);
	ExpectSector(1000);
	m_iso.BeginRead2(1001);
	EXPECT_EQ(Poll(), 0);
	ExpectSector(1001);
}

TEST_F(LateRead, ALateSectorIsReportedNotWaitedFor)
{
	m_gate.Set(false);
	m_iso.BeginRead2(1000);
	EXPECT_EQ(Poll(), -2);
	EXPECT_EQ(Poll(), -2);
	m_gate.Set(true);
	EXPECT_EQ(PollUntilDone(), 0);
	ExpectSector(1000);
}

TEST_F(LateRead, ASectorAskedForDuringALateReadIsTheOneThatArrives)
{
	m_gate.Set(false);
	m_iso.BeginRead2(1000);
	EXPECT_EQ(Poll(), -2);
	m_iso.BeginRead2(3000);
	EXPECT_EQ(Poll(), -2);
	m_gate.Set(true);
	EXPECT_EQ(PollUntilDone(), 0);
	ExpectSector(3000);
}

TEST_F(LateRead, ACachedSectorAskedForDuringALateReadIsNotOverwrittenByIt)
{
	m_iso.BeginRead2(1000);
	ASSERT_EQ(PollUntilDone(), 0);
	// Let the read-ahead run out, so the next read is the one at the gate.
	std::this_thread::sleep_for(std::chrono::milliseconds(50));
	m_gate.Set(false);
	m_iso.BeginRead2(3000);
	EXPECT_EQ(Poll(), -2);
	m_iso.BeginRead2(1001);
	m_gate.Set(true);
	EXPECT_EQ(PollUntilDone(), 0);
	ExpectSector(1001);
	std::this_thread::sleep_for(std::chrono::milliseconds(20));
	m_iso.BeginRead2(1001);
	EXPECT_EQ(PollUntilDone(), 0);
	ExpectSector(1001);
}

TEST_F(LateRead, ASynchronousReadDuringALateOneLosesNeither)
{
	m_gate.Set(false);
	m_iso.BeginRead2(1000);
	EXPECT_EQ(Poll(), -2);
	std::thread opener([this]() {
		std::this_thread::sleep_for(std::chrono::milliseconds(20));
		m_gate.Set(true);
	});
	u8 other[2456] = {};
	EXPECT_GT(m_iso.ReadSync(other, 2000), 0);
	opener.join();
	EXPECT_EQ(other[m_iso.GetBlockOffset()], SectorByte(2000));
	EXPECT_EQ(PollUntilDone(), 0);
	ExpectSector(1000);
}

TEST_F(LateRead, AFailedLateReadIsAnErrorAndCanBeRetried)
{
	m_gate.Set(false);
	m_iso.BeginRead2(1000);
	EXPECT_EQ(Poll(), -2);
	m_gate.Set(true, true);
	EXPECT_EQ(PollUntilDone(), -1);
	m_gate.Set(true);
	m_iso.BeginRead2(1000);
	EXPECT_EQ(PollUntilDone(), 0);
	ExpectSector(1000);
}

TEST(CdvdLateRead, TheDriveLooksAgainLaterAndThenDeliversTheSector)
{
	static int s_host_result;
	static int s_looks;
	s_host_result = -2;
	s_looks = 0;
	CDVD_API api = CDVDapi_NoDisc;
	api.getBuffer = [](u8* buffer) -> s32 {
		s_looks++;
		if (s_host_result == 0)
			std::memset(buffer, 0x5a, 2048);
		return s_host_result;
	};
	api.readTrack = [](u32, int) -> s32 { return 0; };

	const auto iop_block = std::make_unique<IopVM_MemoryAllocMess>();
	auto* const saved_iop = iopMem;
	auto* const saved_cpu = psxCpu;
	iopMem = iop_block.get();
	psxCpu = &psxInt;

	const CDVD_API* saved_api = CDVD;
	const auto saved_drive = cdvd;
	const auto saved_regs = psxRegs;
	CDVD = &api;
	cdvd = {};
	psxRegs = {};
	cdvd.BlockSize = 2048;
	cdvd.ReadTime = 5000;
	cdvd.Reading = 1;
	cdvd.SeekCompleted = 1;
	cdvd.CurrentSector = 100;
	cdvd.SeekToSector = 100;
	cdvd.MaxSector = 1000;
	cdvd.SectorCnt = 2;
	cdvd.nextSectorsBuffered = 2;
	HW_DMA3_MADR = 0x10000;
	HW_DMA3_BCR = (2 << 16) | 512;
	HW_DMA3_CHCR = 0x01000000;

	cdvdReadInterrupt();
	EXPECT_EQ(s_looks, 1);
	EXPECT_EQ(cdvd.CurrentSector, 100u);
	EXPECT_EQ(cdvd.SectorCnt, 2);
	EXPECT_EQ(cdvd.ReadErr, 0);
	EXPECT_NE(cdvd.Reading, 0);
	EXPECT_NE(psxRegs.interrupt & (1 << IopEvt_CdvdRead), 0u);
	EXPECT_EQ(psxRegs.eCycle[IopEvt_CdvdRead], 5000);

	s_host_result = 0;
	cdvdReadInterrupt();
	EXPECT_EQ(s_looks, 2);
	EXPECT_EQ(cdvd.CurrentSector, 101u);
	EXPECT_EQ(cdvd.SectorCnt, 1);
	EXPECT_EQ(iopMem->Main[0x10000], 0x5a);

	iopMem = saved_iop;
	psxCpu = saved_cpu;
	psxRegs = saved_regs;
	cdvd = saved_drive;
	CDVD = saved_api;
}
