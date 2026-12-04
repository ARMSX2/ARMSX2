// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// The ring between the EE thread and the VU1 thread under MTVU.
//
// The EE thread writes VIF1 unpacks into a 16 MB ring and the VU1 thread runs
// them in order. These tests feed difference-mode (mode 2) unpacks, where each
// quadword adds to the row registers, so the VU1 thread's rows at the end are
// the sum of every quadword fed: a record lost, run twice or overwritten
// before it was read leaves a different sum.
//
// They pin that the VU1 thread runs every record however the ring is
// published and woken: over several laps of the ring with no wake-up from the
// EE side except a full ring, with wake-ups at arbitrary points, with program
// launches between the unpacks, with items of every size (so laps end at
// different places), after a save state load resets the ring, and that the
// paths that need a drained ring (WaitVU, a save state, switching MTVU off)
// see every record queued before them.

#include "harness/RecompilerTestEnvironment.h"
#include "harness/VuEncode.h"

#include "Common.h"
#include "MTVU.h"
#include "SaveState.h"
#include "VUmicro.h"
#include "Vif.h"
#include "Vif_Dma.h"
#include "Vif_Dynarec.h"

#include <array>
#include <chrono>
#include <cstring>
#include <memory>
#include <thread>
#include <vector>
#include <gtest/gtest.h>

namespace {

using Quad = std::array<u32, 4>;

constexpr u32 StCycl(u32 cl, u32 wl) { return 0x01000000u | (wl << 8) | cl; }
constexpr u32 StMod(u32 mode) { return 0x05000000u | mode; }
constexpr u32 kStMask = 0x20000000u;
constexpr u32 kStRow = 0x30000000u;
constexpr u32 Mscal(u32 pair) { return 0x14000000u | pair; }

// UNPACK V4-32 of `num` quadwords (1 to 255) to VU1 data memory quadword `qw`.
constexpr u32 UnpackV4_32(u32 qw, u32 num) { return 0x6C000000u | (num << 16) | qw; }

// One record: 128 quadwords, 2 KB of payload, so a lap of the ring is about
// 7,500 records.
constexpr u32 kNum = 128;
constexpr u32 kRingBytes = 16u * 1024 * 1024;
constexpr u32 kRecordsPerLap = kRingBytes / (kNum * 16);

// The launch test's program counts its runs in VU1 data memory quadword
// kCounterQw (x, 16 bits) after a loop of kLoops turns, long enough that the
// EE fills the ring while the VU1 thread is inside a program.
constexpr u32 kCounterQw = 1000;
constexpr u32 kLoops = 20000;

std::vector<u32> CounterProgram()
{
	using namespace vu;
	const VuOp lnop = NopPair();
	const std::vector<VuOp> pairs = {
		{VIADDIU_L(2, 0, kLoops), VNOP_U()},
		{VIADDI_L(2, 2, -1), VNOP_U()}, // loop:
		lnop,
		{VIBNE_L(2, 0, -3), VNOP_U()}, // to loop
		lnop,
		{VILW_L(mask::x, 1, 0, kCounterQw), VNOP_U()},
		lnop,
		lnop,
		lnop,
		{VIADDIU_L(1, 1, 1), VNOP_U()},
		EBit(VuOp{VISW_L(mask::x, 1, 0, kCounterQw), VNOP_U()}),
		lnop,
	};
	std::vector<u32> words;
	for (const VuOp& p : pairs)
	{
		words.push_back(p.lower);
		words.push_back(p.upper);
	}
	return words;
}

// A save-state stream over a plain buffer that holds the VIF1 and MTVU blocks.
class VifMtvuBlocks final : public SaveStateBase
{
public:
	VifMtvuBlocks(VmStateBuffer& buf, bool saving)
		: SaveStateBase(buf)
		, m_saving(saving)
	{
	}

	bool FreezeBoth() { return vif1Freeze() && mtvuFreeze(); }

	void FreezeMem(void* data, int size) override
	{
		if (!size)
			return;
		if (m_saving)
		{
			if (static_cast<u32>(m_idx + size) > m_memory.size())
				m_memory.resize(static_cast<u32>(m_idx + size));
			std::memcpy(&m_memory[m_idx], data, size);
		}
		else
		{
			ASSERT_LE(static_cast<u32>(m_idx + size), m_memory.size());
			std::memcpy(data, &m_memory[m_idx], size);
		}
		m_idx += size;
	}

	bool IsSaving() const override { return m_saving; }

private:
	bool m_saving;
};

class MtvuRing : public ::testing::Test
{
protected:
	void SetUp() override
	{
		ASSERT_TRUE(recompiler_tests::RecompilerTestEnvironment::IsReady());
		ASSERT_TRUE(vu1Thread.IsOpen());
		vu1Thread.WaitVU();

		m_vu_thread = EmuConfig.Speedhacks.vuThread;
		m_rec_vu1 = EmuConfig.Cpu.Recompiler.EnableVU1;
		m_vu1_instant = EmuConfig.Speedhacks.vu1Instant;
		m_micro1 = std::make_unique<u8[]>(VU1_PROGSIZE);
		std::memcpy(m_micro1.get(), VU1.Micro, VU1_PROGSIZE);
		m_vif1 = vif1;
		std::memcpy(&m_vif1_regs, &vif1Regs, sizeof(VIFregisters));
		m_vif1_cycles = g_vif1Cycles;
		m_mem1 = std::make_unique<u8[]>(VU1_MEMSIZE);
		std::memcpy(m_mem1.get(), VU1.Mem, VU1_MEMSIZE);

		static bool unpackers_ready = false;
		if (!unpackers_ready)
		{
			VifUnpackSSE_Init();
			unpackers_ready = true;
		}

		EmuConfig.Cpu.Recompiler.EnableVU1 = true;
		EmuConfig.Speedhacks.vuThread = true;
		// A launch must not mark VU1 busy, or the next MSCAL would stall the stream; and a busy
		// bit left by an earlier test would hold every launch in the queue.
		EmuConfig.Speedhacks.vu1Instant = true;
		m_vpu_stat = VU0.VI[REG_VPU_STAT].UL;
		VU0.VI[REG_VPU_STAT].UL &= ~0xFF00u;
		// Under MTVU the VU1 thread runs the microVU recompiler, as VMManager sets it up.
		m_cpu_vu1 = CpuVU1;
		CpuVU1 = &CpuMicroVU1;
		vu1Thread.Reset();
		vif1Reset();
		resetNewVif(1);
		Feed({StCycl(1, 1), StMod(2), kStMask, 0, kStRow, 0, 0, 0, 0});
		m_sum = {};
		m_record = 0;
		vu1Thread.WaitVU();
	}

	void TearDown() override
	{
		vu1Thread.WaitVU();
		EmuConfig.Speedhacks.vuThread = m_vu_thread;
		EmuConfig.Cpu.Recompiler.EnableVU1 = m_rec_vu1;
		EmuConfig.Speedhacks.vu1Instant = m_vu1_instant;
		VU0.VI[REG_VPU_STAT].UL = m_vpu_stat;
		CpuVU1 = m_cpu_vu1;
		vu1Thread.Reset();
		vif1 = m_vif1;
		std::memcpy(&vif1Regs, &m_vif1_regs, sizeof(VIFregisters));
		g_vif1Cycles = m_vif1_cycles;
		std::memcpy(VU1.Mem, m_mem1.get(), VU1_MEMSIZE);
		for (u32 off = 0; off < VU1_PROGSIZE; off += 0x800)
			vu1Thread.WriteMicroMem(off, m_micro1.get() + off, 0x800);
		vu1Thread.WaitVU();
		resetNewVif(1);
	}

	static void Feed(std::vector<u32> stream)
	{
		ASSERT_TRUE(VIF1transfer(stream.data(), static_cast<int>(stream.size()), /*TTE=*/true));
		ASSERT_EQ(vif1.cmd, 0) << "the stream ended inside a VIF command";
	}

	// Lets the VU1 thread run out its spin and go to sleep on an empty ring.
	static void LetVuThreadSleep()
	{
		vu1Thread.WaitVU();
		std::this_thread::sleep_for(std::chrono::milliseconds(2));
	}

	// Feeds `records` unpacks in one transfer, with nothing that notifies the
	// VU1 thread, and adds their data to the expected rows.
	void FeedRecords(u32 records)
	{
		std::vector<u32> stream;
		stream.reserve(records * (1 + kNum * 4));
		for (u32 r = 0; r < records; r++, m_record++)
		{
			stream.push_back(UnpackV4_32((m_record * kNum) & 0x3FF, kNum));
			for (u32 q = 0; q < kNum; q++)
			{
				for (u32 lane = 0; lane < 4; lane++)
				{
					const u32 v = m_record * 0x9E3779B1u + q * 0x85EBCA77u + lane * 0x27D4EB2Fu;
					stream.push_back(v);
					m_sum[lane] += v;
				}
			}
		}
		Feed(std::move(stream));
	}

	// Appends one unpack of `num` quadwords (1 to 255) to `stream`, to VU1
	// data memory below quadword 960, and adds its data to the expected rows.
	void AppendUnpack(std::vector<u32>& stream, u32 num)
	{
		const u32 dest = (m_record * 37u) % (960u - num);
		stream.push_back(UnpackV4_32(dest, num));
		for (u32 q = 0; q < num; q++)
		{
			for (u32 lane = 0; lane < 4; lane++)
			{
				const u32 v = m_record * 0x9E3779B1u + q * 0x85EBCA77u + lane * 0x27D4EB2Fu;
				stream.push_back(v);
				m_sum[lane] += v;
			}
		}
		m_last_qw = dest + num - 1;
		m_record++;
	}

	void ExpectRowsAreTheSum(const char* what)
	{
		ASSERT_TRUE(vu1Thread.IsDone()) << what << ": the ring is not drained";
		for (u32 lane = 0; lane < 4; lane++)
			EXPECT_EQ(vu1Thread.vif.MaskRow._u32[lane], m_sum[lane]) << what << ": R" << lane << " after " << m_record << " records";
		for (u32 lane = 0; lane < 4; lane++)
			EXPECT_EQ(reinterpret_cast<const u32*>(VU1.Mem + m_last_qw * 16)[lane], m_sum[lane]) << what << ": VU1 mem lane " << lane;
	}

	// After a drain: every record ran, in order, once.
	void ExpectAllRan(const char* what)
	{
		ASSERT_TRUE(vu1Thread.IsDone()) << what << ": the ring is not drained";
		for (u32 lane = 0; lane < 4; lane++)
			EXPECT_EQ(vu1Thread.vif.MaskRow._u32[lane], m_sum[lane]) << what << ": R" << lane << " after " << m_record << " records";
		// The last quadword written holds the final rows.
		const u32 last_qw = ((m_record - 1) * kNum + kNum - 1) & 0x3FF;
		for (u32 lane = 0; lane < 4; lane++)
			EXPECT_EQ(reinterpret_cast<const u32*>(VU1.Mem + last_qw * 16)[lane], m_sum[lane]) << what << ": VU1 mem lane " << lane;
	}

	Quad m_sum{};
	u32 m_record = 0;
	u32 m_last_qw = 0;
	bool m_vu1_instant = false;
	u32 m_vpu_stat = 0;
	BaseVUmicroCPU* m_cpu_vu1 = nullptr;
	std::unique_ptr<u8[]> m_micro1;

	bool m_vu_thread = false;
	bool m_rec_vu1 = true;
	vifStruct m_vif1{};
	VIFregisters m_vif1_regs{};
	u32 m_vif1_cycles = 0;
	std::unique_ptr<u8[]> m_mem1;
};

// Four laps of the ring fed to a sleeping VU1 thread with no notify: the only
// wake-ups are the EE side's own when the ring is full. Every record runs.
TEST_F(MtvuRing, FourLapsWithNoNotifyAllRun)
{
	LetVuThreadSleep();
	for (u32 chunk = 0; chunk < 4 * kRecordsPerLap / 64 + 1; chunk++)
		FeedRecords(64);
	vu1Thread.WaitVU();
	ExpectAllRan("after four laps");
}

// Four laps with wake-ups, drains and pauses at arbitrary points, so the VU1
// thread is caught asleep, spinning, mid-batch and at the wrap.
TEST_F(MtvuRing, FourLapsWithWakeupsAtArbitraryPointsAllRun)
{
	u32 rng = 0x12345678u;
	auto next = [&rng]() {
		rng ^= rng << 13;
		rng ^= rng >> 17;
		rng ^= rng << 5;
		return rng;
	};
	u32 drains = 0;
	while (m_record < 4 * kRecordsPerLap)
	{
		FeedRecords(1 + next() % 96);
		const u32 roll = next() % 64;
		if (roll < 16)
			vu1Thread.FlushKick();
		else if (roll < 20)
			std::this_thread::sleep_for(std::chrono::microseconds(200));
		else if (roll < 22)
		{
			vu1Thread.WaitVU();
			ExpectAllRan("at a WaitVU between transfers");
			ASSERT_FALSE(HasFailure());
			drains++;
		}
	}
	vu1Thread.WaitVU();
	ExpectAllRan("after four laps");
	EXPECT_GT(drains, 0u);
}

// Records queued without a notify, then a save state: saving drains the VU1
// thread first, and the rows it saves include every record.
TEST_F(MtvuRing, SaveStateSeesEveryQueuedRecord)
{
	LetVuThreadSleep();
	FeedRecords(200);
	SaveStateBase::VmStateBuffer block;
	{
		VifMtvuBlocks saver(block, true);
		ASSERT_TRUE(saver.FreezeBoth());
	}
	ExpectAllRan("after the save");

	// Load it back over different rows: the loaded rows are the saved sum.
	vu1Thread.WaitVU();
	std::memset(&vif1.MaskRow, 0xEE, sizeof(vif1.MaskRow));
	std::memset(&vu1Thread.vif.MaskRow, 0xEE, sizeof(vu1Thread.vif.MaskRow));
	{
		VifMtvuBlocks loader(block, false);
		ASSERT_TRUE(loader.FreezeBoth());
	}
	for (u32 lane = 0; lane < 4; lane++)
		EXPECT_EQ(vu1Thread.vif.MaskRow._u32[lane], m_sum[lane]) << "loaded R" << lane;
}

// Records queued without a notify, then MTVU switched off as a settings change
// does it (WaitVU, then the switch hook): the EE side's rows include every
// record.
TEST_F(MtvuRing, SwitchingMtvuOffSeesEveryQueuedRecord)
{
	LetVuThreadSleep();
	FeedRecords(200);
	vu1Thread.WaitVU();
	EmuConfig.Speedhacks.vuThread = false;
	vif1MtvuChanged(true);
	for (u32 lane = 0; lane < 4; lane++)
		EXPECT_EQ(vif1.MaskRow._u32[lane], m_sum[lane]) << "R" << lane;
	EmuConfig.Speedhacks.vuThread = true;
}

// Unpacks with program launches (MSCAL) between them over three laps: each
// launch makes the VU1 thread publish its read position before the program
// and run a loop long enough that the EE fills the ring while VU1 is inside
// it. Every unpack runs once, in order, and the program runs once per launch.
TEST_F(MtvuRing, UnpacksAndProgramLaunchesOverThreeLapsAllRun)
{
	const std::vector<u32> prog = CounterProgram();
	vu1Thread.WriteMicroMem(0, prog.data(), static_cast<u32>(prog.size() * 4));
	const u32 zero[4] = {};
	vu1Thread.WriteDataMem(kCounterQw * 16, zero, sizeof(zero));
	LetVuThreadSleep();

	u32 rng = 0x2545F491u;
	auto next = [&rng]() {
		rng ^= rng << 13;
		rng ^= rng >> 17;
		rng ^= rng << 5;
		return rng;
	};
	u32 launches = 0;
	u64 bytes = 0;
	while (bytes < 3ull * kRingBytes)
	{
		std::vector<u32> stream;
		for (u32 i = 0; i < 32; i++)
		{
			const u32 num = 1 + next() % 255;
			AppendUnpack(stream, num);
			bytes += num * 16 + 64;
			if (next() % 4 == 0)
			{
				stream.push_back(Mscal(0));
				launches++;
			}
		}
		Feed(std::move(stream));
		ASSERT_FALSE(HasFailure());
	}
	vu1Thread.WaitVU();
	ExpectRowsAreTheSum("after three laps with launches");
	EXPECT_EQ(*reinterpret_cast<const u32*>(VU1.Mem + kCounterQw * 16) & 0xFFFFu, launches & 0xFFFFu)
		<< "the program did not run once per launch";
	EXPECT_GT(launches, 1000u);
}

// Items of every size over four laps, so laps end at different places and
// runs of small items cross the VU1 thread's 256 KB publication step: unpacks
// of 1 to 255 quadwords, micro memory writes (MPG) of 1 to 256 instruction
// pairs and 4-byte data memory writes. Every item lands, in order.
TEST_F(MtvuRing, ItemsOfEverySizeOverFourLapsAllLand)
{
	LetVuThreadSleep();
	// Micro memory from byte 0x800 on and data memory quadwords 960 on are
	// written only by the micro and data items; the unpacks stay below 960.
	std::vector<u8> micro(VU1.Micro, VU1.Micro + VU1_PROGSIZE);
	std::vector<u32> data(64 * 4);
	std::memcpy(data.data(), VU1.Mem + 960 * 16, data.size() * 4);

	u32 rng = 0x9E3779B9u;
	auto next = [&rng]() {
		rng ^= rng << 13;
		rng ^= rng >> 17;
		rng ^= rng << 5;
		return rng;
	};
	u64 bytes = 0;
	u32 items = 0;
	while (bytes < 4ull * kRingBytes)
	{
		std::vector<u32> stream;
		const u32 kind = next() % 8;
		if (kind < 4)
		{
			// A run of unpacks, small ones half the time.
			const u32 n = 1 + next() % 64;
			for (u32 i = 0; i < n; i++)
			{
				const u32 num = (kind < 2) ? 1 + next() % 4 : 1 + next() % 255;
				AppendUnpack(stream, num);
				bytes += num * 16 + 64;
			}
			items += n;
			Feed(std::move(stream));
			ASSERT_FALSE(HasFailure());
		}
		else if (kind < 6)
		{
			const u32 pairs = 1 + next() % 256;
			const u32 addr = 0x800 + 8 * (next() % ((VU1_PROGSIZE - 0x800) / 8 - pairs + 1));
			std::vector<u32> w(pairs * 2);
			for (u32& x : w)
				x = next();
			vu1Thread.WriteMicroMem(addr, w.data(), pairs * 8);
			std::memcpy(&micro[addr], w.data(), pairs * 8);
			bytes += pairs * 8 + 12;
			items++;
		}
		else
		{
			const u32 n = 1 + next() % 512;
			for (u32 i = 0; i < n; i++)
			{
				const u32 word = next() % data.size();
				const u32 v = next();
				vu1Thread.WriteDataMem(960 * 16 + word * 4, &v, 4);
				data[word] = v;
			}
			bytes += n * 16;
			items += n;
		}
	}
	vu1Thread.WaitVU();
	ExpectRowsAreTheSum("after four laps of mixed items");
	EXPECT_EQ(std::memcmp(VU1.Micro + 0x800, micro.data() + 0x800, VU1_PROGSIZE - 0x800), 0) << "micro memory writes lost or reordered";
	EXPECT_EQ(std::memcmp(VU1.Mem + 960 * 16, data.data(), data.size() * 4), 0) << "data memory writes lost or reordered";
	EXPECT_GT(items, 20000u);
}

// A save state load resets the ring (both positions and the EE's copy of the
// read position) after the ring has been used; two laps fed afterwards with
// no notify all run, on top of the rows the save state carried.
TEST_F(MtvuRing, FeedAfterASaveStateLoadAllRuns)
{
	LetVuThreadSleep();
	for (u32 chunk = 0; chunk < 3 * kRecordsPerLap / 2 / 64; chunk++)
		FeedRecords(64);
	SaveStateBase::VmStateBuffer block;
	{
		VifMtvuBlocks saver(block, true);
		ASSERT_TRUE(saver.FreezeBoth());
	}
	ExpectAllRan("after the save");
	const Quad saved = m_sum;

	// Move the ring on past the save, then load: the positions go back to 0.
	for (u32 chunk = 0; chunk < kRecordsPerLap / 3 / 64; chunk++)
		FeedRecords(64);
	vu1Thread.WaitVU();
	{
		VifMtvuBlocks loader(block, false);
		ASSERT_TRUE(loader.FreezeBoth());
	}
	m_sum = saved;

	LetVuThreadSleep();
	for (u32 chunk = 0; chunk < 2 * kRecordsPerLap / 64 + 1; chunk++)
		FeedRecords(64);
	vu1Thread.WaitVU();
	ExpectAllRan("two laps after the load");
}

// The EE keeps a copy of the VU1 thread's read position and reloads it only
// when the copy shows too little room. A copy taken in one lap can be taken
// for one in the next, and only the 4096-word margin of the space check makes
// the writer reload it before it laps the reader. This builds that case with
// data writes of known sizes (a data write is 3 + size / 4 words of ring) and
// a VU1 thread that is never woken except by the EE's own full-ring wait:
//  - lap 1 ends 2 words short of the ring end, and the copy is taken there;
//  - lap 2 is written in 1000-word items, so it ends 302 words earlier;
//  - lap 3's first item lands where lap 2's first item is still unread.
// Lap 2's first item carries a marker; it must reach VU1 memory.
TEST_F(MtvuRing, ACopyOfTheReadPositionFromAnEarlierLapIsReloaded)
{
	constexpr u32 kRingWords = kRingBytes / 4;
	constexpr u32 kItemWords = 1000; // 3 words of header and 997 of data
	constexpr u32 kDataBytes = (kItemWords - 3) * 4;
	constexpr u32 kMarkerAddr = 0x2000; // bytes; every other item writes at 0
	std::vector<u32> filler(kDataBytes / 4, 0x0F0F0F0Fu);
	std::vector<u32> marker(kDataBytes / 4, 0xA5A51234u);

	vu1Thread.WaitVU();
	std::memset(VU1.Mem + kMarkerAddr, 0, kDataBytes);
	vu1Thread.Reset(); // both positions and the EE's copy at 0
	LetVuThreadSleep();

	// Lap 1: 1000-word items, then small ones, to 2 words short of the end.
	u32 w = 0;
	while (w + kItemWords <= kRingWords - 2)
	{
		vu1Thread.WriteDataMem(0, filler.data(), kDataBytes);
		w += kItemWords;
	}
	while (kRingWords - 2 - w >= 8)
	{
		vu1Thread.WriteDataMem(0, filler.data(), 4); // 4 words
		w += 4;
	}
	const u32 last = kRingWords - 2 - w; // 4 to 7 words
	vu1Thread.WriteDataMem(0, filler.data(), (last - 3) * 4);
	// Drain it, so the copy the wrap loads is the end of lap 1.
	vu1Thread.WaitVU();

	// Lap 2: the first item (it wraps the ring) carries the marker.
	vu1Thread.WriteDataMem(kMarkerAddr, marker.data(), kDataBytes);
	for (u32 i = 1; i < kRingWords / kItemWords; i++)
		vu1Thread.WriteDataMem(0, filler.data(), kDataBytes);
	// Lap 3: wraps, and its first item goes where lap 2's first item is.
	vu1Thread.WriteDataMem(0, filler.data(), kDataBytes);
	vu1Thread.WriteDataMem(0, filler.data(), kDataBytes);

	vu1Thread.WaitVU();
	ASSERT_TRUE(vu1Thread.IsDone());
	EXPECT_EQ(std::memcmp(VU1.Mem + kMarkerAddr, marker.data(), kDataBytes), 0)
		<< "the first item of a lap was overwritten before the VU1 thread read it";
}

} // namespace
