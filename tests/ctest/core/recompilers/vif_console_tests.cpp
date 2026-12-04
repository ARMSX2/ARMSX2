// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// VIF behaviour checked against an SCPH-30001. The expected values are what
// the console did with the same command streams (two byte-identical runs).
//
// Both VIFs, MTVU off and on (VIF1's unpacks then run on the VU1 thread).

#include "harness/RecompilerTestEnvironment.h"

#include "Common.h"
#include "Hw.h"
#include "MTVU.h"
#include "Memory.h"
#include "VUmicro.h"
#include "Vif.h"
#include "Vif_Dma.h"
#include "Vif_Dynarec.h"

#include <array>
#include <cstring>
#include <memory>
#include <vector>
#include <gtest/gtest.h>

namespace {

using Quad = std::array<u32, 4>;

constexpr u32 StCycl(u32 cl, u32 wl) { return 0x01000000u | (wl << 8) | cl; }
constexpr u32 StMod(u32 mode) { return 0x05000000u | mode; }
constexpr u32 Mark(u32 v) { return 0x07000000u | v; }
constexpr u32 kStMask = 0x20000000u;
constexpr u32 kStRow = 0x30000000u;
constexpr u32 kStCol = 0x31000000u;
constexpr u32 kSentinel = 0xDEADBEEFu;

struct VifSetup
{
	u32 idx;
	u32 dest_qw;
	Quad strow;
	Quad stcol;
};

constexpr VifSetup kVif0 = {0, 0x40, {0x0A000001u, 0x0A000002u, 0x0A000003u, 0x0A000004u},
	{0x0C000001u, 0x0C000002u, 0x0C000003u, 0x0C000004u}};
constexpr VifSetup kVif1 = {1, 0x100, {0x10000001u, 0x20000002u, 0x30000003u, 0x40000004u},
	{0xC1000001u, 0xC1000002u, 0xC1000003u, 0xC1000004u}};

class VifConsole : public ::testing::Test
{
protected:
	void SetUp() override
	{
		ASSERT_TRUE(recompiler_tests::RecompilerTestEnvironment::IsReady());
		ASSERT_TRUE(vu1Thread.IsOpen());
		vu1Thread.WaitVU();

		m_vu_thread = EmuConfig.Speedhacks.vuThread;
		m_rec_vu1 = EmuConfig.Cpu.Recompiler.EnableVU1;
		m_vif0 = vif0;
		m_vif1 = vif1;
		std::memcpy(&m_vif0_regs, &vif0Regs, sizeof(VIFregisters));
		std::memcpy(&m_vif1_regs, &vif1Regs, sizeof(VIFregisters));
		m_vif0_cycles = g_vif0Cycles;
		m_vif1_cycles = g_vif1Cycles;
		m_mem0 = std::make_unique<u8[]>(VU0_MEMSIZE);
		m_mem1 = std::make_unique<u8[]>(VU1_MEMSIZE);
		std::memcpy(m_mem0.get(), VU0.Mem, VU0_MEMSIZE);
		std::memcpy(m_mem1.get(), VU1.Mem, VU1_MEMSIZE);

		static bool unpackers_ready = false;
		if (!unpackers_ready)
		{
			VifUnpackSSE_Init();
			unpackers_ready = true;
		}
	}

	void TearDown() override
	{
		vu1Thread.WaitVU();
		EmuConfig.Speedhacks.vuThread = m_vu_thread;
		EmuConfig.Cpu.Recompiler.EnableVU1 = m_rec_vu1;
		vu1Thread.Reset();
		vif0 = m_vif0;
		vif1 = m_vif1;
		std::memcpy(&vif0Regs, &m_vif0_regs, sizeof(VIFregisters));
		std::memcpy(&vif1Regs, &m_vif1_regs, sizeof(VIFregisters));
		g_vif0Cycles = m_vif0_cycles;
		g_vif1Cycles = m_vif1_cycles;
		std::memcpy(VU0.Mem, m_mem0.get(), VU0_MEMSIZE);
		std::memcpy(VU1.Mem, m_mem1.get(), VU1_MEMSIZE);
		resetNewVif(0);
		resetNewVif(1);
	}

	// Both VIFs and both copies of VIF1's registers at power-on state, VU data
	// memory filled with the sentinel, the unpack dynarec emptied.
	static void BeginArm(bool mtvu)
	{
		vu1Thread.WaitVU();
		EmuConfig.Cpu.Recompiler.EnableVU1 = true;
		EmuConfig.Speedhacks.vuThread = mtvu;
		vu1Thread.Reset();
		vif0Reset();
		vif1Reset();
		for (u32 i = 0; i < VU0_MEMSIZE / 4; i++)
			reinterpret_cast<u32*>(VU0.Mem)[i] = kSentinel;
		for (u32 i = 0; i < VU1_MEMSIZE / 4; i++)
			reinterpret_cast<u32*>(VU1.Mem)[i] = kSentinel;
	}

	// One DMA transfer of `words` to the VIF. `after` follows it in memory but
	// is not part of the transfer.
	static void Transfer(u32 idx, std::vector<u32> words, std::vector<u32> after = {})
	{
		const int size = static_cast<int>(words.size());
		words.insert(words.end(), after.begin(), after.end());
		words.resize(words.size() + 8, 0);
		ASSERT_TRUE(idx ? VIF1transfer(words.data(), size, /*TTE=*/true) : VIF0transfer(words.data(), size, /*TTE=*/true));
	}

	static Quad Rows(u32 idx)
	{
		vu1Thread.WaitVU();
		Quad q;
		for (u32 i = 0; i < 4; i++)
			q[i] = idx ? vifRead32<1>(VIF1_ROW0 + i * 0x10) : vifRead32<0>(VIF0_ROW0 + i * 0x10);
		return q;
	}

	static Quad Cols(u32 idx)
	{
		vu1Thread.WaitVU();
		Quad q;
		for (u32 i = 0; i < 4; i++)
			q[i] = idx ? vifRead32<1>(VIF1_COL0 + i * 0x10) : vifRead32<0>(VIF0_COL0 + i * 0x10);
		return q;
	}

	static Quad MemQw(u32 idx, u32 qw)
	{
		vu1Thread.WaitVU();
		Quad q;
		std::memcpy(q.data(), (idx ? VU1.Mem : VU0.Mem) + qw * 16, 16);
		return q;
	}

	static void ExpectQuad(const Quad& got, const Quad& want, const char* what)
	{
		for (u32 i = 0; i < 4; i++)
			EXPECT_EQ(got[i], want[i]) << what << " " << i << std::hex << " got 0x" << got[i] << " console 0x" << want[i];
	}

	bool m_vu_thread = false;
	bool m_rec_vu1 = true;
	vifStruct m_vif0{};
	vifStruct m_vif1{};
	VIFregisters m_vif0_regs{};
	VIFregisters m_vif1_regs{};
	u32 m_vif0_cycles = 0;
	u32 m_vif1_cycles = 0;
	std::unique_ptr<u8[]> m_mem0;
	std::unique_ptr<u8[]> m_mem1;
};

// FBRST.RST clears STAT, MRK included, and keeps R0-R3, C0-C3, MODE, CYCLE,
// MASK and MARK. The next unpack uses the mode and row in force.
TEST_F(VifConsole, ResetClearsMarkDetect)
{
	for (const VifSetup& v : {kVif0, kVif1})
	{
		for (const bool mtvu : {false, true})
		{
			SCOPED_TRACE(testing::Message() << "VIF" << v.idx << (mtvu ? ", MTVU on" : ", MTVU off"));
			BeginArm(mtvu);
			const u32 stat = v.idx ? VIF1_STAT : VIF0_STAT;
			Transfer(v.idx, {StCycl(2, 1), StMod(1), kStMask, 0x12345678u,
								kStRow, v.strow[0], v.strow[1], v.strow[2], v.strow[3],
								kStCol, v.stcol[0], v.stcol[1], v.stcol[2], v.stcol[3], Mark(0x4321), 0});
			// The harness transfers without the DMA, which leaves STAT.VPS set: only MRK is compared
			// around the reset.
			EXPECT_EQ(memRead32(stat) & 0x40u, 0x40u) << "STAT.MRK before the reset";

			memWrite32(v.idx ? VIF1_FBRST : VIF0_FBRST, 1);
			EXPECT_EQ(memRead32(stat), 0u) << "STAT after the reset";
			EXPECT_EQ(memRead32(v.idx ? VIF1_MARK : VIF0_MARK), 0x4321u);
			EXPECT_EQ(memRead32(v.idx ? VIF1_CYCLE : VIF0_CYCLE), 0x102u);
			EXPECT_EQ(memRead32(v.idx ? VIF1_MODE : VIF0_MODE), 1u);
			EXPECT_EQ(memRead32(v.idx ? VIF1_MASK : VIF0_MASK), 0x12345678u);
			ExpectQuad(Rows(v.idx), v.strow, "R");
			ExpectQuad(Cols(v.idx), v.stcol, "C");

			Transfer(v.idx, {0, 0, 0x6C010000u | v.dest_qw, 0x100, 0x200, 0x300, 0x400, 0});
			EXPECT_EQ(memRead32(stat) & 0x40u, 0u) << "STAT.MRK after the unpack";
			ExpectQuad(MemQw(v.idx, v.dest_qw), {v.strow[0] + 0x100, v.strow[1] + 0x200, v.strow[2] + 0x300, v.strow[3] + 0x400}, "qw");
		}
	}
}

} // namespace
