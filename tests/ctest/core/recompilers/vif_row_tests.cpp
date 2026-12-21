// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// The VIF row (R0-R3) and column (C0-C3) registers of both VIFs.
//
// Only VIFcodes set them: STROW and STCOL write all four words, and UNPACK in
// modes 2 and 3 moves the rows. The console ignores EE stores to them, and to
// MODE, CYCLE and MASK. The expected values in the EeStoresTo* tests are what
// an SCPH-30001 wrote and read back for the same command streams and stores
// (two byte-identical runs).
//
// With MTVU on there are two copies of VIF1's rows and columns: vif1 on the EE
// thread and vu1Thread.vif on the VU1 thread, which runs VIF1's unpacks. Every
// test runs with MTVU off and on.

#include "harness/RecompilerTestEnvironment.h"

#include "Common.h"
#include "Hw.h"
#include "MTVU.h"
#include "Memory.h"
#include "SaveState.h"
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
constexpr u32 kStMask = 0x20000000u;
constexpr u32 kStRow = 0x30000000u;
constexpr u32 kStCol = 0x31000000u;

// UNPACK V4-32 of `num` quadwords to VU data memory quadword `qw`; `masked` sets the m bit.
constexpr u32 UnpackV4_32(u32 qw, u32 num = 1, bool masked = false)
{
	return (masked ? 0x7C000000u : 0x6C000000u) | (num << 16) | qw;
}

// VU data memory is filled with this before each arm, as the console probe did.
constexpr u32 kSentinel = 0xDEADBEEFu;

// Values the console probe used.
constexpr Quad kEeRowStores = {0xE0000010u, 0xE0000020u, 0xE0000030u, 0xE0000040u};
constexpr Quad kEeColStores = {0xEC000010u, 0xEC000020u, 0xEC000030u, 0xEC000040u};
constexpr Quad kD0 = {0x100u, 0x200u, 0x300u, 0x400u};
constexpr Quad kD1 = {0x1000u, 0x2000u, 0x3000u, 0x4000u};
// MASK cycle 0: x row, y column, z data, w protected.
constexpr u32 kMaskRowColDataProt = 0xC9u;

struct VifSetup
{
	u32 idx;
	u32 dest_qw; // where the unpacks write
	Quad strow;
	Quad stcol;
};

constexpr VifSetup kVif0 = {0, 0x40, {0x0A000001u, 0x0A000002u, 0x0A000003u, 0x0A000004u},
	{0x0C000001u, 0x0C000002u, 0x0C000003u, 0x0C000004u}};
constexpr VifSetup kVif1 = {1, 0x100, {0x10000001u, 0x20000002u, 0x30000003u, 0x40000004u},
	{0xC1000001u, 0xC1000002u, 0xC1000003u, 0xC1000004u}};

u32 RowAddr(u32 idx, u32 i) { return (idx ? VIF1_ROW0 : VIF0_ROW0) + i * 0x10; }
u32 ColAddr(u32 idx, u32 i) { return (idx ? VIF1_COL0 : VIF0_COL0) + i * 0x10; }

// STCYCL 1/1, STMOD 0, STMASK 0, STROW and STCOL with the VIF's own values.
std::vector<u32> Prologue(const VifSetup& v)
{
	return {StCycl(1, 1), StMod(0), kStMask, 0,
		kStRow, v.strow[0], v.strow[1], v.strow[2], v.strow[3],
		kStCol, v.stcol[0], v.stcol[1], v.stcol[2], v.stcol[3]};
}

// What a test reads back after a VIF1 stream: VU1 data memory quadwords 0-3 and
// the row and column registers as the EE sees them.
struct Outcome
{
	std::array<u32, 16> mem{};
	Quad row{};
	Quad col{};
};

// A save-state stream over a plain buffer that exposes the VIF1 and MTVU
// blocks alone, in the order a full save state has them.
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

class VifRows : public ::testing::Test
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

	// Starts one arm: both VIFs and both copies of the registers at power-on
	// state, VU data memory filled with the sentinel, and the unpack dynarec
	// emptied, since a block compiled with MTVU off writes its rows to vif1 and
	// one compiled with MTVU on to the VU1 thread's copy.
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

	static void Feed(u32 idx, std::vector<u32> stream)
	{
		const int size = static_cast<int>(stream.size());
		ASSERT_TRUE(idx ? VIF1transfer(stream.data(), size, /*TTE=*/true) : VIF0transfer(stream.data(), size, /*TTE=*/true));
		ASSERT_EQ((idx ? vif1 : vif0).cmd, 0) << "the stream ended inside a VIF command";
	}

	static void Feed(std::vector<u32> stream) { Feed(1, std::move(stream)); }

	static Quad MemQw(u32 idx, u32 qw)
	{
		vu1Thread.WaitVU();
		Quad q;
		std::memcpy(q.data(), (idx ? VU1.Mem : VU0.Mem) + qw * 16, 16);
		return q;
	}

	// Rows and columns read with EE loads, the way the console probe read them.
	static void ExpectRowsAndCols(const VifSetup& v, const Quad& row, const Quad& col)
	{
		for (u32 i = 0; i < 4; i++)
		{
			EXPECT_EQ(memRead32(RowAddr(v.idx, i)), row[i]) << "VIF" << v.idx << " R" << i;
			EXPECT_EQ(memRead32(ColAddr(v.idx, i)), col[i]) << "VIF" << v.idx << " C" << i;
		}
	}

	static void ExpectQwEq(u32 idx, u32 qw, const Quad& v)
	{
		const Quad got = MemQw(idx, qw);
		for (u32 i = 0; i < 4; i++)
			EXPECT_EQ(got[i], v[i]) << "VU" << idx << " mem qw " << std::hex << qw << " lane " << "XYZW"[i];
	}

	static Outcome Read()
	{
		vu1Thread.WaitVU();
		Outcome out;
		std::memcpy(out.mem.data(), VU1.Mem, sizeof(out.mem));
		for (u32 i = 0; i < 4; i++)
		{
			out.row[i] = vifRead32<1>(VIF1_ROW0 + i * 0x10);
			out.col[i] = vifRead32<1>(VIF1_COL0 + i * 0x10);
		}
		return out;
	}

	static void ExpectSame(const Outcome& off, const Outcome& on)
	{
		for (u32 i = 0; i < 16; i++)
			EXPECT_EQ(off.mem[i], on.mem[i]) << "VU1 mem qw " << i / 4 << " lane " << "XYZW"[i & 3];
		for (u32 i = 0; i < 4; i++)
		{
			EXPECT_EQ(off.row[i], on.row[i]) << "R" << i;
			EXPECT_EQ(off.col[i], on.col[i]) << "C" << i;
		}
	}

	static void ExpectQw(const Outcome& o, u32 qw, Quad v)
	{
		for (u32 i = 0; i < 4; i++)
			EXPECT_EQ(o.mem[qw * 4 + i], v[i]) << "VU1 mem qw " << qw << " lane " << "XYZW"[i];
	}

	static void ExpectRow(const Outcome& o, Quad v)
	{
		for (u32 i = 0; i < 4; i++)
			EXPECT_EQ(o.row[i], v[i]) << "R" << i;
	}

	// VIF1: STROW (1,2,3,4), then a mode 2 (difference) UNPACK of (10,20,30,40)
	// to qw 0, which leaves the rows at (11,22,33,44).
	static void AdvanceRows()
	{
		Feed({StCycl(1, 1), kStRow, 1, 2, 3, 4, StMod(2), UnpackV4_32(0), 10, 20, 30, 40});

		// With MTVU on the unpack has to have run on the VU1 thread, leaving the
		// two copies apart; otherwise both arms run the same code and every
		// comparison here passes without testing anything.
		vu1Thread.WaitVU();
		const u128 ee = vif1.MaskRow;
		const u128 vu = vu1Thread.vif.MaskRow;
		const bool mtvu = EmuConfig.Speedhacks.vuThread;
		for (u32 i = 0; i < 4; i++)
		{
			EXPECT_EQ(ee._u32[i], mtvu ? i + 1 : 11 * (i + 1)) << "vif1 R" << i;
			if (mtvu)
				EXPECT_EQ(vu._u32[i], 11 * (i + 1)) << "VU1 thread R" << i;
		}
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

// EE stores to all of R0-R3 and C0-C3 of one VIF, then a mode 1 (offset)
// unpack and a masked unpack. The registers read back the STROW and STCOL
// values and both unpacks use them. The other VIF's registers do not change.
TEST_F(VifRows, EeStoresToRowAndColumnAreIgnored)
{
	struct Case
	{
		VifSetup v;
		VifSetup other;
		Quad offset_qw; // the console's mode 1 result: D0 + STROW
		Quad masked_qw; // the console's masked result: STROW x, STCOL C0, D1 z, sentinel w
	};
	const Case cases[] = {
		{kVif1, kVif0, {0x10000101u, 0x20000202u, 0x30000303u, 0x40000404u}, {0x10000001u, 0xC1000001u, 0x00003000u, kSentinel}},
		{kVif0, kVif1, {0x0A000101u, 0x0A000202u, 0x0A000303u, 0x0A000404u}, {0x0A000001u, 0x0C000001u, 0x00003000u, kSentinel}},
	};
	for (const Case& c : cases)
	{
		for (const bool mtvu : {false, true})
		{
			SCOPED_TRACE(testing::Message() << "VIF" << c.v.idx << (mtvu ? ", MTVU on" : ", MTVU off"));
			BeginArm(mtvu);
			Feed(c.other.idx, Prologue(c.other));
			Feed(c.v.idx, Prologue(c.v));

			for (u32 i = 0; i < 4; i++)
			{
				memWrite32(RowAddr(c.v.idx, i), kEeRowStores[i]);
				memWrite32(ColAddr(c.v.idx, i), kEeColStores[i]);
			}
			ExpectRowsAndCols(c.v, c.v.strow, c.v.stcol);
			ExpectRowsAndCols(c.other, c.other.strow, c.other.stcol);

			const u32 d = c.v.dest_qw;
			Feed(c.v.idx, {StMod(1), UnpackV4_32(d), kD0[0], kD0[1], kD0[2], kD0[3],
							  StMod(0), kStMask, kMaskRowColDataProt,
							  UnpackV4_32(d + 1, 1, true), kD1[0], kD1[1], kD1[2], kD1[3]});
			ExpectQwEq(c.v.idx, d, c.offset_qw);
			ExpectQwEq(c.v.idx, d + 1, c.masked_qw);
			ExpectRowsAndCols(c.v, c.v.strow, c.v.stcol);
			ExpectRowsAndCols(c.other, c.other.strow, c.other.stcol);
		}
	}
}

// EE stores to R0-R3, then a mode 2 (difference) unpack: it starts from the
// STROW row, and the rows it leaves are STROW + D0.
TEST_F(VifRows, EeStoresToRowLeaveDifferenceModeOnStrow)
{
	struct Case
	{
		VifSetup v;
		Quad result; // the console's rows and written quadword
	};
	const Case cases[] = {
		{kVif1, {0x10000101u, 0x20000202u, 0x30000303u, 0x40000404u}},
		{kVif0, {0x0A000101u, 0x0A000202u, 0x0A000303u, 0x0A000404u}},
	};
	for (const Case& c : cases)
	{
		for (const bool mtvu : {false, true})
		{
			SCOPED_TRACE(testing::Message() << "VIF" << c.v.idx << (mtvu ? ", MTVU on" : ", MTVU off"));
			BeginArm(mtvu);
			Feed(c.v.idx, Prologue(c.v));
			for (u32 i = 0; i < 4; i++)
				memWrite32(RowAddr(c.v.idx, i), kEeRowStores[i]);
			ExpectRowsAndCols(c.v, c.v.strow, c.v.stcol);

			Feed(c.v.idx, {StMod(2), UnpackV4_32(c.v.dest_qw), kD0[0], kD0[1], kD0[2], kD0[3]});
			ExpectQwEq(c.v.idx, c.v.dest_qw, c.result);
			ExpectRowsAndCols(c.v, c.result, c.v.stcol);
		}
	}
}

// EE stores of MODE 1, CYCLE CL 2 WL 4 and MASK 0x55, then a masked unpack of
// two quadwords. The registers read back what STMOD, STCYCL and STMASK set
// (mode 0, CL 1 WL 1, MASK 0) and the unpack writes the data unchanged.
TEST_F(VifRows, EeStoresToModeCycleMaskAreIgnored)
{
	for (const VifSetup& v : {kVif1, kVif0})
	{
		const u32 mode = v.idx ? VIF1_MODE : VIF0_MODE;
		const u32 cycle = v.idx ? VIF1_CYCLE : VIF0_CYCLE;
		const u32 mask = v.idx ? VIF1_MASK : VIF0_MASK;
		auto expect_regs = [&]() {
			EXPECT_EQ(memRead32(mode), 0u) << "VIF" << v.idx << " MODE";
			EXPECT_EQ(memRead32(cycle), 0x101u) << "VIF" << v.idx << " CYCLE";
			EXPECT_EQ(memRead32(mask), 0u) << "VIF" << v.idx << " MASK";
		};
		for (const bool mtvu : {false, true})
		{
			SCOPED_TRACE(testing::Message() << "VIF" << v.idx << (mtvu ? ", MTVU on" : ", MTVU off"));
			BeginArm(mtvu);
			Feed(v.idx, Prologue(v));
			memWrite32(mode, 1);
			memWrite32(cycle, 0x0402);
			memWrite32(mask, 0x55);
			expect_regs();

			Feed(v.idx, {UnpackV4_32(v.dest_qw, 2, true), kD0[0], kD0[1], kD0[2], kD0[3], kD1[0], kD1[1], kD1[2], kD1[3]});
			ExpectQwEq(v.idx, v.dest_qw, kD0);
			ExpectQwEq(v.idx, v.dest_qw + 1, kD1);
			expect_regs();
			ExpectRowsAndCols(v, v.strow, v.stcol);
		}
	}
}

TEST_F(VifRows, InlineMaskUpdatesLeaveNoWorkerCommandsBeforeStateLoad)
{
	BeginArm(false);
	ASSERT_FALSE(EmuConfig.Speedhacks.vuThread);
	Feed(Prologue(kVif1));
	EXPECT_TRUE(vu1Thread.IsDone());
	ExpectRowsAndCols(kVif1, kVif1.strow, kVif1.stcol);

	for (const auto command : {kStRow, kStCol})
	{
		std::array<u32, 3> first{command, 1, 2};
		std::array<u32, 2> last{3, 4};
		VIF1transfer(first.data(), 3, true);
		EXPECT_TRUE(vu1Thread.IsDone());
		VIF1transfer(last.data(), 2, true);
		EXPECT_TRUE(vu1Thread.IsDone());
		ASSERT_EQ(vif1.cmd, 0);
	}
	EmuConfig.Speedhacks.vuThread = true;
	vif1MtvuChanged(false);
	vu1Thread.WaitVU();
	for (u32 i = 0; i < 4; ++i)
	{
		EXPECT_EQ(vu1Thread.vif.MaskRow._u32[i], i + 1);
		EXPECT_EQ(vu1Thread.vif.MaskCol._u32[i], i + 1);
	}
}

// STROW after a mode 2 unpack sets all four rows, and the next mode 2 unpack
// adds to them, with MTVU off and on.
TEST_F(VifRows, StrowAfterDifferenceModeUnpack)
{
	auto run = [](bool mtvu) {
		BeginArm(mtvu);
		AdvanceRows();
		Feed({kStRow, 5, 6, 7, 8, UnpackV4_32(1), 1, 1, 1, 1});
		return Read();
	};
	const Outcome off = run(false);
	const Outcome on = run(true);

	ExpectQw(off, 1, {6, 7, 8, 9});
	ExpectRow(off, {6, 7, 8, 9});
	ExpectSame(off, on);
}

// A save state taken after a mode 2 unpack, loaded, and the stream carried on:
// the rows the unpack made survive the round trip.
TEST_F(VifRows, SaveLoadRoundTripKeepsAdvancedRows)
{
	auto run = [](bool mtvu) {
		BeginArm(mtvu);
		AdvanceRows();

		// Saving and loading drain VU1 first (VMManager pauses, PreLoadPrep).
		vu1Thread.WaitVU();
		SaveStateBase::VmStateBuffer block;
		{
			VifMtvuBlocks saver(block, true);
			EXPECT_TRUE(saver.FreezeBoth());
		}

		// Something else runs between the save and the load.
		Feed({kStRow, 0xDEAD0000u, 0xDEAD0001u, 0xDEAD0002u, 0xDEAD0003u});

		vu1Thread.WaitVU();
		{
			VifMtvuBlocks loader(block, false);
			EXPECT_TRUE(loader.FreezeBoth());
		}

		Feed({UnpackV4_32(1), 1, 1, 1, 1});
		return Read();
	};
	const Outcome off = run(false);
	const Outcome on = run(true);

	ExpectQw(off, 1, {12, 23, 34, 45});
	ExpectRow(off, {12, 23, 34, 45});
	ExpectSame(off, on);
}

// MTVU switched on or off between two unpacks, as a settings change does: the
// second unpack starts from the rows the first one made.
TEST_F(VifRows, SwitchingMtvuCarriesTheAdvancedRows)
{
	auto run = [](bool mtvu_before, bool mtvu_after) {
		BeginArm(mtvu_before);
		AdvanceRows();
		vu1Thread.WaitVU();
		EmuConfig.Speedhacks.vuThread = mtvu_after;
		vif1MtvuChanged(mtvu_before);
		dVifReset(1); // As ClearCPUExecutionCaches does after the hook in the settings path.
		Feed({UnpackV4_32(1), 1, 1, 1, 1});
		return Read();
	};
	const Outcome off = run(false, false);
	ExpectQw(off, 1, {12, 23, 34, 45});
	ExpectRow(off, {12, 23, 34, 45});
	{
		SCOPED_TRACE("MTVU switched on");
		ExpectSame(off, run(false, true));
	}
	{
		SCOPED_TRACE("MTVU switched off");
		ExpectSame(off, run(true, false));
	}
}

} // namespace
