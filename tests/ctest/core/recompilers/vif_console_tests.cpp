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

#include "vif_console_cases.h"

#include <array>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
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
constexpr u32 kEveryCase = ~0u;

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

	}

	void TearDown() override
	{
		vu1Thread.WaitVU();
		g_vif_test_c_unpack = false;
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

	// Runs one console case and returns a line per word that differs from the
	// console: the 16 quadwords at the case's destination, and R0-R3/C0-C3.
	static std::vector<std::string> RunConsoleCase(const vif_console::Case& c, bool mtvu, bool c_unpack)
	{
		using namespace vif_console;
		BeginArm(mtvu);
		g_vif_test_c_unpack = c_unpack;
		for (u32 s = c.first_step; s < c.first_step + c.steps; s++)
		{
			const Step& st = kSteps[s];
			switch (st.op)
			{
				case kPacket:
				case kPacketThenGap:
				{
					std::vector<u32> words(&kPool[st.a], &kPool[st.a] + st.words);
					std::vector<u32> after;
					if (st.op == kPacketThenGap)
						after.assign(&kPool[st.a + st.words], &kPool[st.a + st.words] + 4);
					Transfer(st.vif, std::move(words), std::move(after));
					break;
				}
				case kStore:
					memWrite32(st.a, st.b);
					break;
				case kFbrst:
					memWrite32(st.vif ? VIF1_FBRST : VIF0_FBRST, st.a);
					break;
			}
		}
		vu1Thread.WaitVU();
		g_vif_test_c_unpack = false;

		std::vector<std::string> bad;
		char line[96];
		const u32 base = c.vif ? 0x100 : 0x40;
		const u8* mem = c.vif ? VU1.Mem : VU0.Mem;
		for (u32 k = 0; k < 16; k++)
		{
			Quad want = {kSentinel, kSentinel, kSentinel, kSentinel};
			for (u32 q = c.first_qw; q < c.first_qw + c.qws; q++)
			{
				if (kQws[q].qw == k)
					std::memcpy(want.data(), kQws[q].v, 16);
			}
			Quad got;
			std::memcpy(got.data(), mem + (base + k) * 16, 16);
			for (u32 l = 0; l < 4; l++)
			{
				if (got[l] == want[l])
					continue;
				std::snprintf(line, sizeof(line), "qw %03X.%c emulator %08X console %08X", base + k, "xyzw"[l], got[l], want[l]);
				bad.emplace_back(line);
			}
		}
		const Quad row = Rows(c.vif);
		const Quad col = Cols(c.vif);
		for (u32 l = 0; l < 4; l++)
		{
			if (row[l] != c.row[l])
			{
				std::snprintf(line, sizeof(line), "R%u emulator %08X console %08X", l, row[l], c.row[l]);
				bad.emplace_back(line);
			}
			if (col[l] != c.col[l])
			{
				std::snprintf(line, sizeof(line), "C%u emulator %08X console %08X", l, col[l], c.col[l]);
				bad.emplace_back(line);
			}
		}
		return bad;
	}

	// Runs every console case that exercises one of `rules` and none of
	// `skip`, in every arm: the unpack dynarec and the C unpacker, and for
	// VIF1 each with MTVU off and on. `skip_c` adds rules the C unpacker does
	// not have yet, `skip_mtvu` rules MTVU does not.
	static void RunConsoleCases(u32 rules, u32 skip, u32 skip_c = 0, u32 skip_mtvu = 0)
	{
		u32 ran = 0;
		for (const vif_console::Case& c : vif_console::kCases)
		{
			if ((rules != kEveryCase && !(c.exercises & rules)) || (c.exercises & skip))
				continue;
			for (const bool c_unpack : {false, true})
			{
				for (const bool mtvu : {false, true})
				{
					if ((mtvu && !c.vif) || (c_unpack && (c.exercises & skip_c)) || (mtvu && (c.exercises & skip_mtvu)))
						continue;
					const std::vector<std::string> bad = RunConsoleCase(c, mtvu, c_unpack);
					ran++;
					for (const std::string& b : bad)
					{
						ADD_FAILURE() << c.name << " (VIF" << int(c.vif) << (c_unpack ? ", C unpacker" : ", dynarec")
									  << (mtvu ? ", MTVU on" : "") << "): " << b;
					}
				}
			}
		}
		EXPECT_GT(ran, 0u) << "no case ran";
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

// STROW and STCOL whose data is split across two DMA transfers. While the VIF
// waits for the rest NUM reads 1, and the data words land two at a time: R0
// and R1 (C0 and C1) once both have arrived, then R2 and R3. A lone first or
// third word waits for its partner.
TEST_F(VifConsole, RowAndColumnDataLandsInPairs)
{
	constexpr Quad kB2 = {0x50000005u, 0x60000006u, 0x70000007u, 0x80000008u};
	struct Case
	{
		const char* name;
		bool col;
		u32 lead_nops; // NOPs before the STROW/STCOL code in the first transfer
		u32 first_words; // words of the first transfer, padded to a quadword with NOPs
		Quad at_gap; // the register set at the gap; the other set keeps its STROW/STCOL values
	};
	const Case cases[] = {
		{"strow-p0", false, 0, 4, {kB2[0], kB2[1], 0x30000003u, 0x40000004u}},
		{"strow-p2", false, 2, 4, {0x10000001u, 0x20000002u, 0x30000003u, 0x40000004u}},
		{"strow-p3", false, 3, 4, {0x10000001u, 0x20000002u, 0x30000003u, 0x40000004u}},
		{"strow-split", false, 1, 4, {kB2[0], kB2[1], 0x30000003u, 0x40000004u}},
		{"stcol-p1", true, 1, 4, {kB2[0], kB2[1], 0xC1000003u, 0xC1000004u}},
		{"stcol-p0", true, 0, 4, {kB2[0], kB2[1], 0xC1000003u, 0xC1000004u}},
		{"stcol-split", true, 2, 4, {0xC1000001u, 0xC1000002u, 0xC1000003u, 0xC1000004u}},
	};
	for (const VifSetup& v : {kVif1, kVif0})
	{
		for (const Case& c : cases)
		{
			for (const bool mtvu : {false, true})
			{
				SCOPED_TRACE(testing::Message() << c.name << ", VIF" << v.idx << (mtvu ? ", MTVU on" : ", MTVU off"));
				BeginArm(mtvu);
				const Quad& own = c.col ? v.stcol : v.strow;
				Quad at_gap = c.at_gap;
				for (u32 i = 0; i < 4; i++)
				{
					if (at_gap[i] != kB2[i])
						at_gap[i] = own[i];
				}
				Transfer(v.idx, {StCycl(1, 1), StMod(0), kStMask, 0,
									kStRow, v.strow[0], v.strow[1], v.strow[2], v.strow[3],
									kStCol, v.stcol[0], v.stcol[1], v.stcol[2], v.stcol[3], 0, 0});

				// A row moved by a difference-mode unpack before the STROW keeps
				// its moved value until its own pair arrives.
				std::vector<u32> words(c.lead_nops, 0);
				words.push_back(c.col ? kStCol : kStRow);
				for (u32 i = 0; words.size() < c.first_words; i++)
					words.push_back(kB2[i]);
				const u32 sent = static_cast<u32>(words.size()) - c.lead_nops - 1;
				Transfer(v.idx, words);
				EXPECT_EQ(memRead32(v.idx ? VIF1_NUM : VIF0_NUM), 1u) << "NUM while waiting";
				ExpectQuad(c.col ? Cols(v.idx) : Rows(v.idx), at_gap, c.col ? "C at the gap" : "R at the gap");
				ExpectQuad(c.col ? Rows(v.idx) : Cols(v.idx), c.col ? v.strow : v.stcol, c.col ? "R at the gap" : "C at the gap");

				std::vector<u32> rest(kB2.begin() + sent, kB2.end());
				while (rest.size() % 4)
					rest.push_back(0);
				Transfer(v.idx, rest);
				EXPECT_EQ(memRead32(v.idx ? VIF1_NUM : VIF0_NUM), 0u) << "NUM after";
				ExpectQuad(c.col ? Cols(v.idx) : Rows(v.idx), kB2, "after");
				ExpectQuad(c.col ? Rows(v.idx) : Cols(v.idx), c.col ? v.strow : v.stcol, "other set after");
			}
		}
	}
}

// Under MTVU, an unpack in difference mode moves VIF1's rows on the VU1
// thread. A STROW split after its first pair then shows R0 and R1 new and R2
// and R3 as the unpack left them.
TEST_F(VifConsole, RowPairsKeepRowsAnUnpackMoved)
{
	for (const VifSetup& v : {kVif1, kVif0})
	{
		for (const bool mtvu : {false, true})
		{
			SCOPED_TRACE(testing::Message() << "VIF" << v.idx << (mtvu ? ", MTVU on" : ", MTVU off"));
			BeginArm(mtvu);
			Transfer(v.idx, {StCycl(1, 1), StMod(2), kStRow, 1, 2, 3, 4, 0x6C010000u | v.dest_qw, 10, 20, 30, 40, 0});
			Transfer(v.idx, {0, kStRow, 0x55, 0x66});
			ExpectQuad(Rows(v.idx), {0x55, 0x66, 33, 44}, "R at the gap");
			Transfer(v.idx, {0x77, 0x88, 0, 0});
			ExpectQuad(Rows(v.idx), {0x55, 0x66, 0x77, 0x88}, "R after");
		}
	}
}

// A STROW whose first pair lands before the rest of its data does not wait
// for the VU1 thread. The difference-mode unpack before it is still queued, not
// run (nothing has woken the VU1 thread), so a wait would have run it: its
// destination must still hold the sentinel after the first transfer. In ring
// order the pair lands after the unpack moved the rows, and changes only R0
// and R1.
TEST_F(VifConsole, SplitRowDoesNotWaitForTheVu1Thread)
{
	BeginArm(true);
	Transfer(1, {StCycl(1, 1), StMod(2), kStRow, 1, 2, 3, 4, 0x6C010000u | kVif1.dest_qw, 10, 20, 30, 40, 0, 0, 0, 0});
	Transfer(1, {0, kStRow, 0x55, 0x66});
	EXPECT_EQ(reinterpret_cast<const volatile u32*>(VU1.Mem)[kVif1.dest_qw * 4], kSentinel)
		<< "the EE thread waited for the VU1 thread at the gap";
	Transfer(1, {0x77, 0x88, 0, 0});
	ExpectQuad(MemQw(1, kVif1.dest_qw), {11, 22, 33, 44}, "qw");
	ExpectQuad(Rows(1), {0x55, 0x66, 0x77, 0x88}, "R after");

	BeginArm(true);
	Transfer(1, {StCycl(1, 1), StMod(2), kStRow, 1, 2, 3, 4, 0x6C010000u | kVif1.dest_qw, 10, 20, 30, 40, 0, 0, 0, 0});
	Transfer(1, {0, kStRow, 0x55, 0x66});
	ExpectQuad(Rows(1), {0x55, 0x66, 33, 44}, "R at the gap");
}

// A save state from a build that wrote each STROW word as it arrived, taken
// with the first word of a pair in and its partner still to come: the held
// word is not in the state (bSize 0), the register has it.
TEST_F(VifConsole, StateFromAnOlderBuildMidStrowKeepsItsFirstWord)
{
	for (const bool mtvu : {false, true})
	{
		SCOPED_TRACE(mtvu ? "MTVU on" : "MTVU off");
		BeginArm(mtvu);
		Transfer(1, {StCycl(1, 1), StMod(0), kStRow, 1, 2, 3, 4});
		Transfer(1, {0, 0, kStRow, 0x55});
		// What that build's state held at this point.
		vu1Thread.WaitVU();
		std::memset(nVif[1].buffer, 0xEE, 16);
		nVif[1].bSize = 0;
		vif1.MaskRow._u32[0] = 0x55;
		vu1Thread.WriteRow(vif1);
		Transfer(1, {0x66, 0x77, 0x88, 0});
		ExpectQuad(Rows(1), {0x55, 0x66, 0x77, 0x88}, "R after");
	}
}

// FBRST.RST while a STROW or an UNPACK waits for the rest of its data
// abandons it: the words that had arrived are not taken as the start of the
// next command's data. (What the console does with the abandoned words was not
// captured; an UNPACK in mode 0 after the reset writing exactly its own data
// holds whatever it is.)
TEST_F(VifConsole, ResetAbandonsDataThatWasWaiting)
{
	for (const VifSetup& v : {kVif1, kVif0})
	{
		for (const bool split_unpack : {false, true})
		{
			for (const bool mtvu : {false, true})
			{
				SCOPED_TRACE(testing::Message() << "VIF" << v.idx << (split_unpack ? ", split UNPACK" : ", split STROW")
												<< (mtvu ? ", MTVU on" : ", MTVU off"));
				BeginArm(mtvu);
				Transfer(v.idx, {StCycl(1, 1), StMod(0), 0, 0});
				if (split_unpack)
					Transfer(v.idx, {0, 0x6C020000u | v.dest_qw, 0xAAAA0001u, 0xAAAA0002u});
				else
					Transfer(v.idx, {0, 0, kStRow, 0xAAAA0001u});
				memWrite32(v.idx ? VIF1_FBRST : VIF0_FBRST, 1);
				Transfer(v.idx, {0, 0, 0, 0x6C010000u | v.dest_qw, 0x100, 0x200, 0x300, 0x400});
				ExpectQuad(MemQw(v.idx, v.dest_qw), {0x100, 0x200, 0x300, 0x400}, "qw");
			}
		}
	}
}

// V4-5 never adds the row. In modes 2 and 3 the console writes the value and
// sets the row to it; mode 1 writes the value and leaves the row.
TEST_F(VifConsole, V45SetsTheRowInModes2And3)
{
	using namespace vif_console;
	RunConsoleCases(kV45, kM3P | kFILL | kV3N | kEND, kV23, kPAST);
}

// In mode 3 the console sets the row of a write-protected lane to the value,
// though it does not write the lane. Row- and column-masked lanes leave their
// rows.
TEST_F(VifConsole, Mode3SetsTheRowOfAProtectedLane)
{
	using namespace vif_console;
	RunConsoleCases(kM3P, kFILL | kV3N | kEND, kV23, kPAST);
}

// An unpack reads up to two stream words past its data (V3's W lane, a
// fill's next element). Under MTVU they travel with the data to the VU1
// thread. When the data ends the DMA transfer, the console's fill reads the
// end of the data again, not the memory after the transfer.
TEST_F(VifConsole, WordsAfterTheDataReachTheVu1Thread)
{
	using namespace vif_console;
	RunConsoleCases(kPAST | kEND, kFILL | kV3N, kV23);
}

// A filling write (CL < WL) holds (a, b, a, b) from the next, unconsumed
// element: a its first component, b its second when that lies in the same
// 64-bit unit of the stream, else 0 (S: a in all four lanes). Mode and mask
// apply to it as to data. After data that ends the DMA transfer it reads the
// end of the data again.
TEST_F(VifConsole, FillWritesHoldThePairOfTheNextElement)
{
	using namespace vif_console;
	RunConsoleCases(kFILL, kV3N, kV23);
}

// V2 writes (x, y, x, w): w is y when y lies in x's 64-bit unit of the stream,
// else 0. V3's W is the next component-sized field of the stream when it lies
// in the 64-bit unit of the element's last byte, else 0. For V3-16 and V3-8
// the pattern repeats every four and eight elements.
TEST_F(VifConsole, V2AndV3WLaneFollowTheStreamsUnits)
{
	using namespace vif_console;
	RunConsoleCases(kV3N | kV23, 0);
}

// Every captured case, in every arm.
TEST_F(VifConsole, EveryCapturedCase)
{
	RunConsoleCases(kEveryCase, 0);
}

} // namespace
