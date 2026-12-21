// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// What the EE reads from the DMAC, VIF1 and GIF registers while a VIF1 or GIF
// transfer runs, and in which order the GIF grants its paths, checked against
// an SCPH-30001. The transfers are the console probe's: VIF1 chains of CNT tags
// with TTE set whose upper words carry MARK and UNPACK V4-32, a normal-mode VIF1
// stream, path 3 IMAGE and PACKED packets, path 2 DIRECT through VIF1 and a
// path 1 kick. Each test kicks a transfer with a CHCR write and then steps the
// EE clock one cycle at a time, running the event test when it is due and
// reading registers through the EE's memory path at every step, as the
// console's sampler did.

#include "harness/RecompilerTestEnvironment.h"

#include "Common.h"
#include "Counters.h"
#include "Gif.h"
#include "Gif_Unit.h"
#include "Hardware.h"
#include "IopHw.h"
#include "MTVU.h"
#include "Memory.h"
#include "R3000A.h"
#include "R5900.h"
#include "SaveState.h"
#include "VMManager.h"
#include "VUmicro.h"
#include "Vif.h"
#include "Vif_Dma.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>
#include <gtest/gtest.h>

using namespace recompiler_tests;

namespace {

constexpr u32 kChainBase = 0x00180000; // physical EE RAM the transfers read
constexpr u32 kChainBytes = 0x00080000;
constexpr u32 kVifStatFqcShift = 24;
constexpr u32 kGifStatP3Q = 1u << 6;
constexpr u32 kGifStatP2Q = 1u << 7;
constexpr u32 kGifStatP1Q = 1u << 8;

constexpr u32 TagLo(u32 qwc, u32 id) { return qwc | (id << 28); }
constexpr u32 kTagCnt = 1, kTagEnd = 7;
constexpr u32 VifMark(u32 v) { return 0x07000000u | (v & 0xFFFF); }
constexpr u32 VifUnpackV4_32(u32 num, u32 addr) { return 0x6C000000u | ((num & 0xFF) << 16) | (addr & 0x3FF); }
constexpr u32 VifDirect(u32 qwc) { return 0x50000000u | (qwc & 0xFFFF); }
constexpr u32 kVifNop = 0;

// One sample: the EE clock relative to the kick and the registers read then.
struct Sample
{
	u32 t;
	u32 d1_madr, d1_qwc, d1_tadr, d1_chcr;
	u32 d2_madr, d2_qwc, d2_chcr;
	u32 vif1_stat, gif_stat;
};

class DmaConsole : public ::testing::Test
{
protected:
	void SetUp() override
	{
		ASSERT_TRUE(RecompilerTestEnvironment::IsReady());
		vu1Thread.WaitVU();
		m_cpu = std::make_unique<cpuRegisters>(cpuRegs);
		m_psx = std::make_unique<psxRegisters>(psxRegs);
		m_eeHw = std::make_unique<u8[]>(Ps2MemSize::Hardware);
		std::memcpy(m_eeHw.get(), eeHw, Ps2MemSize::Hardware);
		m_iopHw = std::make_unique<u8[]>(Ps2MemSize::IopHardware);
		std::memcpy(m_iopHw.get(), iopHw, Ps2MemSize::IopHardware);
		std::memcpy(m_counters, counters, sizeof(counters));
		m_ram = std::make_unique<u8[]>(kChainBytes);
		std::memcpy(m_ram.get(), eeMem->Main + kChainBase, kChainBytes);
		m_vu1mem = std::make_unique<u8[]>(VU1_MEMSIZE);
		std::memcpy(m_vu1mem.get(), VU1.Mem, VU1_MEMSIZE);
		m_vif1 = vif1;
		m_vif1_cycles = g_vif1Cycles;
		m_gif = gif;
		m_oph = EmuConfig.Gamefixes.OPHFlagHack;
		m_vpuStat = VU0.VI[REG_VPU_STAT].UL;
		m_eesCycle = EEsCycle;
		m_eeoCycle = EEoCycle;
		m_iopEventAction = iopEventAction;
		m_nextStart = nextStartCounter;
		m_nextDelta = nextDeltaCounter;
		m_vuThread = EmuConfig.Speedhacks.vuThread;
		m_vu1Instant = EmuConfig.Speedhacks.vu1Instant;
		m_vmState = VMManager::GetState();
		Quiet();
	}

	// A quiet machine: nothing pending, the IOP far ahead, no counter due, VU1
	// idle, MTVU off, VIF1 and the GIF reset, the transfer area zeroed.
	void Quiet()
	{
		EmuConfig.Speedhacks.vuThread = false;
		EmuConfig.Speedhacks.vu1Instant = false;
		vu1Thread.Reset();
		cpuRegs.cycle = 0x100000;
		cpuRegs.lastCOP0Cycle = cpuRegs.cycle;
		cpuRegs.lastEventCycle = cpuRegs.cycle;
		cpuRegs.nextEventCycle = cpuRegs.cycle + 1000;
		cpuRegs.interrupt = 0;
		cpuRegs.dmastall = 0;
		cpuRegs.CP0.n.Status.val = 0;
		EEoCycle = cpuRegs.cycle;
		EEsCycle = -1000000;
		iopEventAction = false;
		nextStartCounter = cpuRegs.cycle;
		nextDeltaCounter = 0x7FFFFFFF;
		psxRegs.interrupt = 0;
		psxHu32(HW_ICTRL) = 0;
		psHu32(INTC_STAT) = 0;
		psHu32(INTC_MASK) = 0;
		psHu32(DMAC_STAT) = 0;
		psHu32(DMAC_CTRL) = 1; // DMAE, cycle stealing off
		psHu32(DMAC_ENABLEW) = 0;
		psHu32(DMAC_ENABLER) = 0;
		psHu32(DMAC_PCR) = 0;
		psHu32(DMAC_STADR) = 0;
		VU0.VI[REG_VPU_STAT].UL = 0;
		vif1Reset();
		vif1Regs.cycle.cl = 1; // STCYCL 1,1, as the probe set it
		vif1Regs.cycle.wl = 1;
		gifUnit.Reset();
		gif = {};
		gif_fifo.init();
		std::memset(&vif1ch, 0, sizeof(DMACh));
		std::memset(&gifch, 0, sizeof(DMACh));
		std::memset(eeMem->Main + kChainBase, 0, kChainBytes);
		gif_test_hooks::g_gs_packet_sink = &m_packets;
		VMManager::Internal::SetStateForTests(VMState::Running);
	}

	void TearDown() override
	{
		gif_test_hooks::g_gs_packet_sink = nullptr;
		VMManager::Internal::SetStateForTests(m_vmState);
		gifUnit.Reset();
		gif_fifo.init();
		gif = m_gif;
		EmuConfig.Gamefixes.OPHFlagHack = m_oph;
		vif1 = m_vif1;
		g_vif1Cycles = m_vif1_cycles;
		resetNewVif(1);
		EmuConfig.Speedhacks.vuThread = m_vuThread;
		EmuConfig.Speedhacks.vu1Instant = m_vu1Instant;
		vu1Thread.Reset();
		cpuRegs = *m_cpu;
		psxRegs = *m_psx;
		std::memcpy(eeHw, m_eeHw.get(), Ps2MemSize::Hardware);
		std::memcpy(iopHw, m_iopHw.get(), Ps2MemSize::IopHardware);
		std::memcpy(counters, m_counters, sizeof(counters));
		std::memcpy(eeMem->Main + kChainBase, m_ram.get(), kChainBytes);
		std::memcpy(VU1.Mem, m_vu1mem.get(), VU1_MEMSIZE);
		VU0.VI[REG_VPU_STAT].UL = m_vpuStat;
		EEsCycle = m_eesCycle;
		EEoCycle = m_eeoCycle;
		iopEventAction = m_iopEventAction;
		nextStartCounter = m_nextStart;
		nextDeltaCounter = m_nextDelta;
	}

	// ---- building transfers in EE RAM (qword index from kChainBase) ----

	static u32* Qw(u32 qw) { return reinterpret_cast<u32*>(eeMem->Main + kChainBase + qw * 16); }
	static u32 Addr(u32 qw) { return kChainBase + qw * 16; }

	// A VIF1 chain of `tags` CNT tags (the last END), each followed by q data
	// qwords: the tag's upper words carry MARK k and UNPACK V4-32 of the q
	// qwords, or two VIF NOPs and q qwords of NOPs. Returns its length in qwords.
	static u32 BuildVifChain(u32 first_qw, u32 tags, u32 q, bool nop_data)
	{
		u32 at = first_qw;
		for (u32 k = 0; k < tags; k++)
		{
			u32* t = Qw(at);
			t[0] = TagLo(q, k + 1 == tags ? kTagEnd : kTagCnt);
			t[1] = 0;
			t[2] = nop_data ? kVifNop : VifMark(k);
			t[3] = nop_data ? kVifNop : VifUnpackV4_32(q, (k * q) & 0x3FF);
			at++;
			for (u32 i = 0; i < q; i++, at++)
				for (u32 w = 0; w < 4; w++)
					Qw(at)[w] = nop_data ? kVifNop : ((k << 16) | (i << 2) | w);
		}
		return at - first_qw;
	}

	// A GIF packet: one tag of `nloop` (IMAGE: qwords; PACKED: A+D writes of
	// RGBAQ) with EOP set, then its data. Returns its length in qwords.
	static u32 BuildGifPacket(u32 first_qw, u32 nloop, bool image)
	{
		u32* t = Qw(first_qw);
		t[0] = nloop | (1u << 15);
		t[1] = image ? (2u << 26) : ((1u << 28) /* NREG 1 */ | (0u << 26) /* PACKED */);
		t[2] = image ? 0 : 0xE; // A+D
		t[3] = 0;
		for (u32 i = 0; i < nloop; i++)
		{
			u32* d = Qw(first_qw + 1 + i);
			d[0] = 0x80808080u + i;
			d[1] = image ? 0x01010101u : 0;
			d[2] = image ? i : 0x01; // A+D address RGBAQ
			d[3] = 0;
		}
		return 1 + nloop;
	}

	// ---- kicking ----

	static void KickVifChain(u32 first_qw)
	{
		memWrite32(D1_TADR, Addr(first_qw));
		memWrite32(D1_QWC, 0);
		memWrite32(D1_CHCR, 0x145); // DIR from memory, chain, TTE, STR
	}
	static void KickVifNormal(u32 first_qw, u32 qwc)
	{
		memWrite32(D1_MADR, Addr(first_qw));
		memWrite32(D1_QWC, qwc);
		memWrite32(D1_CHCR, 0x101); // DIR from memory, normal, STR
	}
	static void KickGifNormal(u32 first_qw, u32 qwc)
	{
		memWrite32(D2_MADR, Addr(first_qw));
		memWrite32(D2_QWC, qwc);
		memWrite32(D2_CHCR, 0x101);
	}

	// ---- running ----

	static Sample Read(u32 t)
	{
		Sample s;
		s.t = t;
		s.d1_madr = memRead32(D1_MADR);
		s.d1_qwc = memRead32(D1_QWC);
		s.d1_tadr = memRead32(D1_TADR);
		s.d1_chcr = memRead32(D1_CHCR);
		s.d2_madr = memRead32(D2_MADR);
		s.d2_qwc = memRead32(D2_QWC);
		s.d2_chcr = memRead32(D2_CHCR);
		s.vif1_stat = memRead32(VIF1_STAT);
		s.gif_stat = memRead32(GIF_STAT);
		return s;
	}

	// Advance the EE clock one cycle; run the event test when it is due.
	static void Step()
	{
		cpuRegs.cycle++;
		if (static_cast<s64>(cpuRegs.cycle - cpuRegs.nextEventCycle) >= 0)
			_cpuEventTest_Shared();
	}

	// Samples from the cycle of the kick (t = 0) until `done` holds, then 64
	// more cycles; at most `limit` cycles. `at` runs before each sample.
	std::vector<Sample> Run(u64 kick, u32 limit, const std::function<bool(const Sample&)>& done,
		const std::function<void(u32)>& at = nullptr)
	{
		std::vector<Sample> out;
		u32 tail = 0;
		bool finished = false;
		for (;;)
		{
			const u32 t = static_cast<u32>(cpuRegs.cycle - kick);
			if (at)
				at(t);
			out.push_back(Read(t));
			if (!finished && done(out.back()))
				finished = true;
			if (finished && ++tail > 64)
				break;
			if (t >= limit)
			{
				ADD_FAILURE() << "transfer still running after " << limit << " cycles";
				break;
			}
			Step();
		}
		return out;
	}

	static bool Str(u32 chcr) { return (chcr & 0x100) != 0; }

	// The cycle of the first sample at which `chcr` STR reads clear.
	static u32 EndOf(const std::vector<Sample>& s, u32 Sample::*chcr)
	{
		for (const Sample& x : s)
			if (!Str(x.*chcr))
				return x.t;
		return ~0u;
	}

	std::vector<gif_test_hooks::GsPacket> m_packets;

private:
	std::unique_ptr<cpuRegisters> m_cpu;
	std::unique_ptr<psxRegisters> m_psx;
	std::unique_ptr<u8[]> m_eeHw, m_iopHw, m_ram, m_vu1mem;
	Counter m_counters[4];
	vifStruct m_vif1{};
	u32 m_vif1_cycles = 0;
	gifStruct m_gif{};
	bool m_oph = false;
	u32 m_vpuStat = 0;
	s32 m_eesCycle = 0;
	u64 m_eeoCycle = 0;
	bool m_iopEventAction = false;
	u64 m_nextStart = 0;
	s32 m_nextDelta = 0;
	bool m_vuThread = false;
	bool m_vu1Instant = false;
	VMState m_vmState = VMState::Shutdown;
};

// The OPH game fix synthesizes a six-read sequence, independent of the
// transfer tests below. Its next register value is part of the saved state.
class GifDmaState final : public SaveStateBase
{
public:
	GifDmaState(VmStateBuffer& buffer, bool saving)
		: SaveStateBase(buffer)
		, m_saving(saving)
	{
	}

	using SaveStateBase::gifDmaFreeze;
	bool IsSaving() const override { return m_saving; }

	void FreezeMem(void* data, int size) override
	{
		PrepBlock(size);
		ASSERT_TRUE(IsOkay());
		if (IsSaving())
			std::memcpy(m_memory.data() + m_idx, data, size);
		else
			std::memcpy(data, m_memory.data() + m_idx, size);
		m_idx += size;
	}

private:
	bool m_saving;
};

TEST_F(DmaConsole, GifStatRestoresOphSequence)
{
	EmuConfig.Gamefixes.OPHFlagHack = true;
	EXPECT_EQ(memRead32(GIF_STAT), 0u);
	SaveStateBase::VmStateBuffer block;
	ASSERT_TRUE(GifDmaState(block, true).gifDmaFreeze());
	ASSERT_EQ(block.size(), 32 + 28 + sizeof(GIF_Fifo));

	for (unsigned pass = 0; pass < 2; pass++)
	{
		EXPECT_EQ(memRead32(GIF_STAT), 0x600u);
		ASSERT_TRUE(GifDmaState(block, false).gifDmaFreeze());
		for (u32 expected : {0x600u, 0u, 0xa00u, 0u, 0xe00u, 0u})
			EXPECT_EQ(memRead32(GIF_STAT), expected);
	}
}

TEST_F(DmaConsole, GifStatStartsOphSequenceOnResetAndLegacyLoad)
{
	EmuConfig.Gamefixes.OPHFlagHack = true;
	EXPECT_EQ(memRead32(GIF_STAT), 0u);
	SaveStateBase::VmStateBuffer block;
	ASSERT_TRUE(GifDmaState(block, true).gifDmaFreeze());
	ASSERT_EQ(block.size(), 32 + 28 + sizeof(GIF_Fifo));

	// The old GIFdma format left the last three bytes of gifStruct as padding.
	std::memset(block.data() + 32 + 25, 0, 3);
	ASSERT_TRUE(GifDmaState(block, false).gifDmaFreeze());
	EXPECT_EQ(memRead32(GIF_STAT), 0u);
	gif_fifo.init();
	EXPECT_EQ(memRead32(GIF_STAT), 0u);
}

std::string Hex(u32 v)
{
	char b[16];
	std::snprintf(b, sizeof(b), "0x%x", v);
	return b;
}

// ---------------------------------------------------------------------------
//  VIF1_STAT.FQC during a transfer from memory
// ---------------------------------------------------------------------------

// Console: FQC reads 0 throughout a chain whose tags carry UNPACK data, 0 to 2
// with VIF NOP data; the VIF keeps up and the FIFO stays nearly empty.
TEST_F(DmaConsole, Vif1FqcStaysNearEmptyDuringAChain)
{
	for (const bool nop : {false, true})
	{
		Quiet();
		BuildVifChain(0, 32, 8, nop);
		const u64 kick = cpuRegs.cycle;
		KickVifChain(0);
		const auto s = Run(kick, 200000, [](const Sample& x) { return !Str(x.d1_chcr); });
		u32 worst = 0;
		for (const Sample& x : s)
			worst = std::max(worst, (x.vif1_stat >> kVifStatFqcShift) & 0x1F);
		EXPECT_LE(worst, nop ? 2u : 0u) << (nop ? "NOP data" : "UNPACK data") << ": the largest FQC read";
		ASSERT_NE(EndOf(s, &Sample::d1_chcr), ~0u) << "the chain never ended";
		if (!nop)
		{
			EXPECT_EQ(memRead32(VIF1_MARK), 31u) << "the VIF read every tag's MARK";
			EXPECT_EQ(reinterpret_cast<const u32*>(VU1.Mem)[((31 * 8 + 7) & 0x3FF) * 4 + 2], (31u << 16) | (7u << 2) | 2u)
				<< "the last tag's data reached VU1 memory";
		}
	}
}

// Console: in normal mode FQC reads 0 as well (0 to 1 with cycle stealing on).
TEST_F(DmaConsole, Vif1FqcStaysNearEmptyInNormalMode)
{
	u32 at = 0;
	for (u32 b = 0; b < 8; b++)
	{
		u32* c = Qw(at++);
		c[0] = kVifNop;
		c[1] = kVifNop;
		c[2] = kVifNop;
		c[3] = VifUnpackV4_32(0 /* 256 */, (b * 256) & 0x3FF);
		at += 256;
	}
	const u64 kick = cpuRegs.cycle;
	KickVifNormal(0, at);
	const auto s = Run(kick, 200000, [](const Sample& x) { return !Str(x.d1_chcr); });
	u32 worst = 0;
	for (const Sample& x : s)
		worst = std::max(worst, (x.vif1_stat >> kVifStatFqcShift) & 0x1F);
	EXPECT_LE(worst, 1u) << "the largest FQC read during the transfer";
	ASSERT_NE(EndOf(s, &Sample::d1_chcr), ~0u) << "the transfer never ended";
	EXPECT_EQ(memRead32(D1_QWC), 0u);
}

// ---------------------------------------------------------------------------
//  GIF_STAT P2Q and P3Q while a path waits
// ---------------------------------------------------------------------------

// A path 2 DIRECT packet of `nloop` IMAGE qwords through a VIF1 normal-mode
// transfer at `first_qw`. Returns the transfer's length in qwords.
u32 BuildDirect(u32 first_qw, u32 nloop)
{
	u32* c = reinterpret_cast<u32*>(eeMem->Main + kChainBase + first_qw * 16);
	c[0] = kVifNop;
	c[1] = kVifNop;
	c[2] = kVifNop;
	c[3] = VifDirect(1 + nloop);
	u32* t = c + 4;
	t[0] = nloop | (1u << 15);
	t[1] = 2u << 26; // IMAGE
	t[2] = 0;
	t[3] = 0;
	for (u32 i = 0; i < nloop; i++)
		for (u32 w = 0; w < 4; w++)
			c[8 + i * 4 + w] = 0x40000000u | (i << 2) | w;
	return 2 + nloop;
}

// Console: path 3 sends a 2048-qword IMAGE with IMT=0; a path 2 DIRECT kicked
// meanwhile waits for the end of path 3's packet, and GIF_STAT never shows P2Q.
TEST_F(DmaConsole, AWaitingPath2DoesNotSetP2Q)
{
	const u32 p3 = BuildGifPacket(0, 2048, true);
	const u32 p2 = BuildDirect(4096, 9);
	const u64 kick = cpuRegs.cycle;
	KickGifNormal(0, p3);
	bool kicked = false;
	const auto s = Run(kick, 400000,
		[&](const Sample& x) { return kicked && !Str(x.d1_chcr) && !Str(x.d2_chcr); },
		[&](u32 t) { if (t == 100) { KickVifNormal(4096, p2); kicked = true; } });
	u32 acc = 0;
	for (const Sample& x : s)
		acc |= x.gif_stat;
	EXPECT_EQ(acc & kGifStatP2Q, 0u) << "GIF_STAT read P2Q set while path 2 waited";
	EXPECT_EQ(acc & kGifStatP3Q, 0u) << "GIF_STAT read P3Q set";
	// Path 3's packet went to the GS before any of path 2's.
	ASSERT_FALSE(m_packets.empty());
	u32 last3 = 0, first2 = ~0u;
	for (u32 i = 0; i < m_packets.size(); i++)
	{
		if (m_packets[i].path == GIF_PATH_3)
			last3 = i;
		if (m_packets[i].path == GIF_PATH_2 && first2 == ~0u)
			first2 = i;
	}
	EXPECT_NE(first2, ~0u) << "path 2 never sent its packet";
	EXPECT_LT(last3, first2) << "path 2 got in before path 3's packet ended";
}

// Console: a path 3 packet of 9 qwords kicked while path 2 holds the GIF
// waits for path 2's packet to end; GIF_STAT never shows P3Q, and FQC holds
// the waiting packet's 9 qwords. Here path 2 holds the GIF across two VIF1
// transfers: the first ends inside the DIRECT packet.
TEST_F(DmaConsole, AWaitingPath3DoesNotSetP3Q)
{
	const u32 p2 = BuildDirect(0, 2048);
	const u32 split = 1024;
	const u32 p3 = BuildGifPacket(4096, 8, true);
	const u64 kick = cpuRegs.cycle;
	KickVifNormal(0, split);
	u32 phase = 0;
	u32 fqc_waiting = 0;
	const auto s = Run(kick, 400000,
		[&](const Sample& x) { return phase == 3 && !Str(x.d1_chcr) && !Str(x.d2_chcr); },
		[&](u32 t) {
			if (phase == 0 && !Str(memRead32(D1_CHCR)))
			{
				KickGifNormal(4096, p3);
				phase = 1;
			}
			else if (phase == 1)
			{
				fqc_waiting = (memRead32(GIF_STAT) >> 24) & 0x1F;
				phase = 2;
			}
			else if (phase == 2 && t > 2000)
			{
				KickVifNormal(split, p2 - split);
				phase = 3;
			}
		});
	u32 acc = 0;
	for (const Sample& x : s)
		acc |= x.gif_stat;
	EXPECT_EQ(acc & kGifStatP3Q, 0u) << "GIF_STAT read P3Q set while path 3 waited";
	EXPECT_EQ(acc & kGifStatP2Q, 0u) << "GIF_STAT read P2Q set";
	EXPECT_EQ(fqc_waiting, 9u) << "FQC while path 3 waits";
	u32 first3 = ~0u, last2 = 0;
	for (u32 i = 0; i < m_packets.size(); i++)
	{
		if (m_packets[i].path == GIF_PATH_2)
			last2 = i;
		if (m_packets[i].path == GIF_PATH_3 && first3 == ~0u)
			first3 = i;
	}
	EXPECT_NE(first3, ~0u) << "path 3 never sent its packet";
	EXPECT_LT(last2, first3) << "path 3 got in before path 2's packet ended";
}

} // namespace
