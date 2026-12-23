// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// A host disc read that is not done when the emulated drive wants the sector: the ISO layer says so instead of
// blocking, the right sector arrives in the end, and the drive looks again later instead of stopping the emulation.
// A host disc read that fails: the ISO layer says so however much of the sector it had, and the drive ends the game's
// command with an error and tells the player, and the search for a disc's second layer finds none.

#include "CDVD/CDVD.h"
#include "CDVD/CDVDcommon.h"
#include "CDVD/IsoFileFormats.h"
#include "CDVD/ThreadedFileReader.h"
#include "Common.h"
#include "ImGui/ImGuiManager.h"
#include "IopHw.h"
#include "IopMem.h"
#include "R3000A.h"

#include "common/Console.h"
#include "common/ScopedGuard.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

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

namespace
{
	// An image in memory whose chunks end in the middle of a sector, one of which can be unreadable. Its last sector
	// is short, as in a compressed file whose length is not a whole number of sectors.
	class UnevenReader final : public ThreadedFileReader
	{
	public:
		static constexpr u32 CHUNK_BYTES = 3072;
		static constexpr u32 LAST_SECTOR_BYTES = 1048;
		static constexpr u64 IMAGE_BYTES = static_cast<u64>(SECTORS - 1) * 2048 + LAST_SECTOR_BYTES;

		explicit UnevenReader(std::atomic<s64>& bad_chunk)
			: m_bad_chunk(bad_chunk)
		{
		}
		~UnevenReader() override { Close(); }

		u32 GetBlockCount() const override { return SECTORS; }

	protected:
		bool Open2(std::string, Error*) override { return true; }
		void Close2() override {}

		Chunk ChunkForOffset(u64 offset) override
		{
			if (offset >= IMAGE_BYTES)
				return {-1, 0, 0};
			return {static_cast<s64>(offset / CHUNK_BYTES), offset / CHUNK_BYTES * CHUNK_BYTES, CHUNK_BYTES};
		}

		int ReadChunk(void* dst, s64 chunk) override
		{
			if (chunk < 0)
				return -1;
			if (chunk == m_bad_chunk.load())
				return 0;
			const u64 start = static_cast<u64>(chunk) * CHUNK_BYTES;
			const u32 length = static_cast<u32>(std::min<u64>(IMAGE_BYTES - start, CHUNK_BYTES));
			for (u32 i = 0; i < length; i++)
			{
				const u64 offset = start + i;
				static_cast<u8*>(dst)[i] = SectorByte(static_cast<u32>(offset / 2048));
				if (offset >= 16 * 2048 + 1 && offset < 16 * 2048 + 6)
					static_cast<u8*>(dst)[i] = "CD001"[offset - (16 * 2048 + 1)];
			}
			return static_cast<int>(length);
		}

	private:
		std::atomic<s64>& m_bad_chunk;
	};

	class FailedRead : public ::testing::Test
	{
	protected:
		// SPLIT_SECTOR starts in one chunk and ends in the next.
		static constexpr u32 SPLIT_SECTOR = 1000;
		static constexpr s64 CHUNK_OF_ITS_TAIL = (static_cast<s64>(SPLIT_SECTOR) * 2048 + 2047) / UnevenReader::CHUNK_BYTES;

		void SetUp() override
		{
			ASSERT_NE(static_cast<s64>(SPLIT_SECTOR) * 2048 / UnevenReader::CHUNK_BYTES, CHUNK_OF_ITS_TAIL);
			ASSERT_TRUE(m_iso.Open(std::make_unique<UnevenReader>(m_bad_chunk), "uneven.iso", nullptr));
		}
		void TearDown() override { m_iso.Close(); }

		int Read(u32 lsn)
		{
			m_iso.BeginRead2(lsn);
			int ret;
			for (int i = 0; (ret = m_iso.FinishRead3(m_sector, CDVD_MODE_2048)) == -2 && i < 5000; i++)
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			return ret;
		}

		std::atomic<s64> m_bad_chunk{-1};
		InputIsoFile m_iso;
		u8 m_sector[2456] = {};
	};
} // namespace

TEST_F(FailedRead, ASectorWithOnlyItsHeadInTheCacheIsAnErrorAndCanBeRetried)
{
	m_bad_chunk = CHUNK_OF_ITS_TAIL;
	ASSERT_EQ(Read(SPLIT_SECTOR - 1), 0); // brings the split sector's head into the cache
	EXPECT_EQ(Read(SPLIT_SECTOR), -1);
	EXPECT_EQ(Read(SPLIT_SECTOR), -1);

	m_bad_chunk = -1;
	EXPECT_EQ(Read(SPLIT_SECTOR), 0);
	for (const u32 i : {0u, 1023u, 1024u, 2047u})
		EXPECT_EQ(m_sector[i], SectorByte(SPLIT_SECTOR)) << "byte " << i;
}

TEST_F(FailedRead, ASynchronousReadWithOnlyItsHeadInTheCacheIsAnError)
{
	m_bad_chunk = CHUNK_OF_ITS_TAIL;
	ASSERT_EQ(Read(SPLIT_SECTOR - 1), 0);
	EXPECT_LT(m_iso.ReadSync(m_sector, SPLIT_SECTOR), 0);
}

// The converter to CHD relies on this count for the last sector of a GZ.
TEST_F(FailedRead, AShortLastSectorIsNotAnError)
{
	for (const char* const cache : {"empty", "filled"})
	{
		std::memset(m_sector, 0, sizeof(m_sector));
		EXPECT_EQ(m_iso.ReadSync(m_sector, SECTORS - 1), static_cast<int>(UnevenReader::LAST_SECTOR_BYTES)) << "cache " << cache;
		const u8* const data = m_sector + m_iso.GetBlockOffset();
		EXPECT_EQ(data[0], SectorByte(SECTORS - 1)) << "cache " << cache;
		EXPECT_EQ(data[UnevenReader::LAST_SECTOR_BYTES - 1], SectorByte(SECTORS - 1)) << "cache " << cache;
		EXPECT_EQ(data[UnevenReader::LAST_SECTOR_BYTES], 0) << "cache " << cache;
	}
	EXPECT_EQ(Read(SECTORS - 1), 0);
}

namespace
{
	// A disc of two layers in memory, with one sector that can be made to fail or to lie past the end of the image.
	class TwoLayerReader final : public ThreadedFileReader
	{
	public:
		static constexpr u32 LAYER1 = 1000;

		~TwoLayerReader() override { Close(); }

		u32 GetBlockCount() const override { return SECTORS; }

		std::atomic<s64> bad_sector{-1};
		std::atomic<s64> missing_sector{-1};

	protected:
		bool Open2(std::string, Error*) override { return true; }
		void Close2() override {}

		Chunk ChunkForOffset(u64 offset) override
		{
			const s64 lsn = static_cast<s64>(offset / 2048);
			if (lsn >= SECTORS || lsn == missing_sector.load())
				return {-1, 0, 0};
			return {lsn, static_cast<u64>(lsn) * 2048, 2048};
		}

		int ReadChunk(void* dst, s64 lsn) override
		{
			if (lsn == bad_sector.load())
				return 0;
			u8* const sector = static_cast<u8*>(dst);
			std::memset(sector, 0, 2048);
			if (lsn == 16 || lsn == LAYER1)
			{
				std::memcpy(sector, "\1CD001", 6);
				std::memcpy(sector + 80, &LAYER1, sizeof(LAYER1)); // the volume's sectors
			}
			return 2048;
		}
	};

	class LayerSearch : public ::testing::Test
	{
	protected:
		struct Disc
		{
			Disc()
			{
				auto owned = std::make_unique<TwoLayerReader>();
				reader = owned.get();
				EXPECT_TRUE(iso.Open(std::move(owned), "layers.iso", nullptr));
			}
			~Disc() { iso.Close(); }

			InputIsoFile iso;
			TwoLayerReader* reader;
		};

		// A search leaves the descriptors it read on the stack, where the next one puts its own.
		s32 SearchAfterAGoodDisc()
		{
			const s32 good = SearchLayer1Start(m_good.iso);
			const s32 found = SearchLayer1Start(m_disc.iso);
			EXPECT_EQ(good, static_cast<s32>(TwoLayerReader::LAYER1));
			return found;
		}

		Disc m_good;
		Disc m_disc;
	};
} // namespace

TEST_F(LayerSearch, TheSecondLayerIsFound)
{
	EXPECT_EQ(SearchAfterAGoodDisc(), static_cast<s32>(TwoLayerReader::LAYER1));
}

TEST_F(LayerSearch, ADiscWhoseFirstDescriptorCannotBeReadHasOneLayer)
{
	m_disc.reader->bad_sector = 16;
	EXPECT_EQ(SearchAfterAGoodDisc(), -1);
	m_disc.reader->bad_sector = -1;
	m_disc.reader->missing_sector = 16;
	EXPECT_EQ(SearchAfterAGoodDisc(), -1);
}

TEST_F(LayerSearch, ADiscWithNothingAfterItsFirstLayerHasOneLayer)
{
	m_disc.reader->missing_sector = TwoLayerReader::LAYER1;
	EXPECT_EQ(SearchAfterAGoodDisc(), -1);
	m_disc.reader->missing_sector = -1;
	m_disc.reader->bad_sector = TwoLayerReader::LAYER1;
	EXPECT_EQ(SearchAfterAGoodDisc(), -1);
}

// The search for the type of an image reads the first descriptor, too.
TEST(ImageType, AnImageThatEndsBeforeItsDescriptorIsNotTakenForTheOneBeforeIt)
{
	for (const s64 missing_sector : {-1, 16})
	{
		auto reader = std::make_unique<TwoLayerReader>();
		reader->missing_sector = missing_sector;
		InputIsoFile iso;
		ASSERT_TRUE(iso.Open(std::move(reader), "type.iso", nullptr));
		// An image of no known type is said to be an audio CD.
		EXPECT_EQ(iso.GetType() == ISOTYPE_AUDIO, missing_sector == 16) << "missing sector " << missing_sector;
		iso.Close();
	}
}

namespace
{
	std::vector<std::string> s_osd_messages;

	// The emulated drive with a mounted image whose reads answer s_host_result.
	class DriveTest : public ::testing::Test
	{
	protected:
		static inline int s_host_result;
		static inline int s_looks;

		void SetUp() override
		{
			s_host_result = 0;
			s_looks = 0;
			s_osd_messages.clear();
			ImGuiManager::SetOSDMessageHook(
				[](std::string_view, std::string_view text, float) { s_osd_messages.emplace_back(text); });

			m_saved_iop = iopMem;
			m_saved_cpu = psxCpu;
			iopMem = m_iop_block.get();
			psxCpu = &psxInt;

			m_saved_api = CDVD;
			m_saved_source = CDVDsys_GetSourceType();
			m_saved_file = CDVDsys_GetFile(CDVD_SourceType::Iso);
			m_saved_drive = cdvd;
			m_saved_regs = psxRegs;
			m_api = CDVDapi_NoDisc;
			m_api.getBuffer = [](u8* buffer) -> s32 {
				s_looks++;
				if (s_host_result == 0)
					std::memset(buffer, 0x5a, 2048);
				return s_host_result;
			};
			m_api.readTrack = [](u32, int) -> s32 { return 0; };
			CDVDsys_SetFile(CDVD_SourceType::Iso, "/games/Some Game (Disc 1).chd");
			CDVDsys_ChangeSource(CDVD_SourceType::Iso);
			CDVD = &m_api;

			cdvdReset();
			cdvd = {};
			psxRegs = {};
		}

		void TearDown() override
		{
			CDVDsys_ChangeSource(m_saved_source);
			CDVDsys_SetFile(CDVD_SourceType::Iso, m_saved_file);
			CDVD = m_saved_api;
			iopMem = m_saved_iop;
			psxCpu = m_saved_cpu;
			psxRegs = m_saved_regs;
			cdvd = m_saved_drive;
			ImGuiManager::SetOSDMessageHook(nullptr);
		}

	private:
		const std::unique_ptr<IopVM_MemoryAllocMess> m_iop_block = std::make_unique<IopVM_MemoryAllocMess>();
		CDVD_API m_api;
		decltype(iopMem) m_saved_iop;
		decltype(psxCpu) m_saved_cpu;
		const CDVD_API* m_saved_api;
		CDVD_SourceType m_saved_source;
		std::string m_saved_file;
		cdvdStruct m_saved_drive;
		psxRegisters m_saved_regs;
	};

	class CdvdLateRead : public DriveTest
	{
	};

	class CdvdFailedRead : public DriveTest
	{
	protected:
		static constexpr u8 RETRIES = 3;
		static constexpr u32 SECTOR = 100;

		void SetUp() override
		{
			DriveTest::SetUp();
			cdvd.Ready = 0x40; // Drive ready
			cdvd.DiscType = CDVD_TYPE_PS2DVD;
			cdvd.Status = 0x0A; // Paused
			cdvd.Spinning = true;
			cdvd.Speed = 4;
			cdvd.MaxSector = 1000;
		}

		// What a game does to read one sector: acknowledge the last interrupt, set up the DMA, send the command.
		void SendReadCommand(u8 sector = SECTOR)
		{
			cdvdWrite(0x08, 0xff);
			psxHu32(HW_ISTAT) = 0;
			HW_DMA3_MADR = 0x10000;
			HW_DMA3_BCR = (1 << 16) | 512;
			HW_DMA3_CHCR = 0x01000000;
			for (const u8 param : {sector, u8(0), u8(0), u8(0), u8(1), u8(0), u8(0), u8(0), RETRIES, u8(3), u8(0)})
				cdvdWrite(0x05, param);
			cdvdWrite(0x04, 0x06);
			s_looks = 0;
		}

		// Runs the drive's own events, soonest first, until it interrupts the IOP or schedules nothing more.
		void RunUntilInterruptOrSilence()
		{
			for (int i = 0; i < 1000 && !CommandComplete(); i++)
			{
				const bool ready = psxRegs.interrupt & (1 << IopEvt_CdvdSectorReady);
				if (ready)
				{
					psxRegs.interrupt &= ~(1 << IopEvt_CdvdSectorReady);
					cdvdSectorReady();
				}
				if (psxRegs.interrupt & (1 << IopEvt_CdvdRead))
				{
					psxRegs.interrupt &= ~(1 << IopEvt_CdvdRead);
					cdvdReadInterrupt();
				}
				else if (!ready)
					return;
			}
		}

		static bool CommandComplete() { return cdvdRead(0x08) & 1; }
	};
} // namespace

TEST_F(CdvdLateRead, TheDriveLooksAgainLaterAndThenDeliversTheSector)
{
	s_host_result = -2;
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
}

TEST_F(CdvdFailedRead, TheGameGetsAnErrorAfterTheLastRetry)
{
	s_host_result = -1;
	SendReadCommand();
	RunUntilInterruptOrSilence();
	EXPECT_EQ(s_looks, 1 + RETRIES);
	EXPECT_TRUE(CommandComplete()) << "the game is never told that its read ended";
	EXPECT_NE(psxHu32(HW_ISTAT) & (1 << 2), 0u);
	EXPECT_EQ(cdvdRead(0x05) & 0xC1, 0x41); // ready, error, not busy
	EXPECT_EQ(cdvdRead(0x06), 0x30); // a problem during the read
	EXPECT_EQ(cdvdRead(0x0A), 0x0A); // paused
	EXPECT_EQ(cdvd.Reading, 0);
	EXPECT_EQ(psxRegs.interrupt & ((1 << IopEvt_CdvdRead) | (1 << IopEvt_CdvdSectorReady)), 0u);
}

TEST_F(CdvdFailedRead, TheGameCanReadTheSectorAgainAfterTheError)
{
	s_host_result = -1;
	SendReadCommand();
	RunUntilInterruptOrSilence();
	ASSERT_TRUE(CommandComplete());

	s_host_result = 0;
	SendReadCommand();
	RunUntilInterruptOrSilence();
	EXPECT_TRUE(CommandComplete());
	EXPECT_EQ(cdvdRead(0x05) & 0xC1, 0x40); // ready, no error
	EXPECT_EQ(cdvd.CurrentSector, SECTOR + 1);
	EXPECT_EQ(iopMem->Main[0x10000], 0x5a);
}

TEST_F(CdvdFailedRead, ABreakDuringTheRetriesIsAnAbortNotAReadError)
{
	s_host_result = -1;
	SendReadCommand();
	while (cdvd.CurrentRetryCnt < RETRIES)
	{
		ASSERT_NE(psxRegs.interrupt & (1 << IopEvt_CdvdRead), 0u);
		psxRegs.interrupt &= ~(1 << IopEvt_CdvdRead);
		cdvdReadInterrupt();
	}
	cdvdWrite(0x07, 0);
	RunUntilInterruptOrSilence();
	EXPECT_TRUE(CommandComplete());
	EXPECT_EQ(cdvdRead(0x06), 0x01);
	EXPECT_TRUE(s_osd_messages.empty());
}

// A game may ask for a bad sector again at every frame.
TEST_F(CdvdFailedRead, TheLogNamesABadSectorOnceUntilAnotherOneFails)
{
	static std::vector<std::string> s_errors;
	s_errors.clear();
	Log::SetHostOutputLevel(LOGLEVEL_ERROR,
		[](LOGLEVEL, ConsoleColors, std::string_view message) { s_errors.emplace_back(message); });
	const ScopedGuard restore = [] { Log::SetHostOutputLevel(LOGLEVEL_NONE, nullptr); };

	s_host_result = -1;
	const auto fail = [this](u8 sector) {
		SendReadCommand(sector);
		RunUntilInterruptOrSilence();
		EXPECT_TRUE(CommandComplete());
	};
	fail(100);
	EXPECT_EQ(s_errors.size(), 2u); // it tries again, and it gives up
	for (int i = 0; i < 5; i++)
		fail(100);
	EXPECT_EQ(s_errors.size(), 2u);
	fail(101);
	ASSERT_EQ(s_errors.size(), 4u);
	for (int line = 0; line < 4; line++)
		EXPECT_NE(s_errors[line].find(line < 2 ? "sector = 100" : "sector = 101"), std::string::npos) << s_errors[line];

	// The next game starts with a reset. It may read the same sector of another disc.
	const cdvdStruct drive = cdvd;
	cdvdReset();
	cdvd = drive;
	fail(101);
	EXPECT_EQ(s_errors.size(), 6u);
}

TEST_F(CdvdFailedRead, ThePlayerIsToldOnceWhichImageIsBad)
{
	s_host_result = -1;
	for (int i = 0; i < 3; i++)
	{
		SendReadCommand();
		RunUntilInterruptOrSilence();
	}
	ASSERT_EQ(s_osd_messages.size(), 1u);
	EXPECT_NE(s_osd_messages[0].find("Some Game (Disc 1).chd"), std::string::npos) << s_osd_messages[0];
	EXPECT_EQ(s_osd_messages[0].find("/games"), std::string::npos) << s_osd_messages[0];
}
