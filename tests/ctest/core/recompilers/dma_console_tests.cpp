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
//
// The last parts, EE stores to the FIFO of VIF1 or VIF0 while it waits, were not
// captured. They follow from the FIFOs' 16 and 8 quadwords: a store goes into the
// FIFO and the EE runs on, and once the FIFO is full a store waits for room.

#include "harness/RecompilerTestEnvironment.h"
#include "harness/VuEncode.h"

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
#include "arm64/vuaot/VuAotLive.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <functional>
#include <future>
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

struct ScopedEeTimingHack
{
	const bool saved = EmuConfig.Gamefixes.EETimingHack;
	ScopedEeTimingHack() { EmuConfig.Gamefixes.EETimingHack = true; }
	~ScopedEeTimingHack() { EmuConfig.Gamefixes.EETimingHack = saved; }
};

// EETimingHack shortens DMA retries to 8 cycles. A transfer held by a queued SIGNAL keeps its 128 cycles, because
// only the EE can end that wait.
TEST_F(DmaConsole, EeTimingHackDoesNotHurryAWaitForASignal)
{
	const ScopedEeTimingHack hack;
	const auto retry = [](void (*interrupt)(), u32 mfd, int event, bool signal) {
		dmacRegs.ctrl.MFD = mfd;
		gifUnit.gsSIGNAL.queued = signal;
		gifRegs.stat.PSE = !signal;
		vif1ch.chcr.DIR = 1;
		vif1.cmd = 0x50; // DIRECT
		cpuRegs.interrupt = 0;
		interrupt();
		EXPECT_EQ(cpuRegs.interrupt, 1u << event);
		return cpuRegs.eCycle[event];
	};
	EXPECT_EQ(retry(vif1Interrupt, MFD_RESERVED, DMAC_VIF1, true), 128u);
	EXPECT_EQ(retry(vif1Interrupt, MFD_VIF1, DMAC_MFIFO_VIF, true), 128u);
	EXPECT_EQ(retry(gifInterrupt, MFD_RESERVED, DMAC_GIF, true), 128u);
	EXPECT_EQ(retry(gifInterrupt, MFD_GIF, DMAC_MFIFO_GIF, true), 128u);
	EXPECT_EQ(retry(vif1Interrupt, MFD_RESERVED, DMAC_VIF1, false), 8u);
	EXPECT_EQ(retry(vif1Interrupt, MFD_VIF1, DMAC_MFIFO_VIF, false), 8u);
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

// ---------------------------------------------------------------------------
//  EE stores to the VIF1 FIFO while VIF1 waits
// ---------------------------------------------------------------------------

constexpr u32 VifItop(u32 v) { return 0x04000000u | v; }
constexpr u32 kFlushE = 0x10000000u, kFlush = 0x11000000u, kFlushA = 0x13000000u;
constexpr u32 kMaskPath3 = 0x06008000u, kMaskPath3Off = 0x06000000u;
constexpr u32 kVifStatVew = 1u << 2, kVifStatVgw = 1u << 3;
constexpr u32 kVu1Busy = 0x100, kVu1TStop = 0x400;

// VU1 programs, by their address in instruction pairs. kWork counts its runs in
// vi2 after a loop of some thousand cycles. kNext, which starts where kWork ends,
// leaves 0x10 + vi2 in vi3. kKick sends the GIF packet at quadword kKickQw by
// path 1. kStop stops on its T bit.
constexpr u32 kWork = 0, kNext = 11, kKick = 16, kStop = 24, kPatch = 64;
constexpr u32 kKickQw = 0x3F0;

constexpr u32 MsCal(u32 pc) { return 0x14000000u | pc; }
constexpr u32 MsCalf(u32 pc) { return 0x15000000u | pc; }
constexpr u32 kMsCnt = 0x17000000u;
constexpr u32 Mpg(u32 pairs, u32 pc) { return 0x4A000000u | ((pairs & 0xFF) << 16) | pc; }

using Quad = std::array<u32, 4>;

// Who runs VU1's programs.
enum class Vu1
{
	Interpreter,
	MicroVu,
	AheadOfTime,
	Thread, // microVU on the VU1 thread
};
constexpr Vu1 kEveryVu1[] = {Vu1::Interpreter, Vu1::MicroVu, Vu1::AheadOfTime, Vu1::Thread};

const char* Name(Vu1 v)
{
	switch (v)
	{
		case Vu1::Interpreter: return "interpreter";
		case Vu1::MicroVu: return "microVU";
		case Vu1::AheadOfTime: return "ahead-of-time compiler";
		default: return "microVU on the VU1 thread";
	}
}

class Vif1Fifo : public DmaConsole
{
protected:
	void SetUp() override
	{
		DmaConsole::SetUp();
		m_cpu_vu1 = CpuVU1;
		m_rec_vu1 = EmuConfig.Cpu.Recompiler.EnableVU1;
		m_aot = EmuConfig.Cpu.Recompiler.EnableVUAot;
		m_instant_dma = EmuConfig.Gamefixes.InstantDMAHack;
		m_dma_busy = EmuConfig.Gamefixes.DMABusyHack;
		m_fbrst = VU0.VI[REG_FBRST].UL;
		m_vu1 = std::make_unique<u8[]>(sizeof(VURegs));
		std::memcpy(m_vu1.get(), &VU1, sizeof(VURegs));
		m_micro1 = std::make_unique<u8[]>(VU1_PROGSIZE);
		std::memcpy(m_micro1.get(), VU1.Micro, VU1_PROGSIZE);
	}

	void TearDown() override
	{
		vu1Thread.WaitVU();
		vu1Thread.Get_MTVUChanges();
		vuaot::live::SetTierUpRuns(vuaot::live::kTierUpRuns);
		vuaot::live::SetSynchronous(false);
		CpuVU1 = m_cpu_vu1;
		EmuConfig.Cpu.Recompiler.EnableVU1 = m_rec_vu1;
		EmuConfig.Cpu.Recompiler.EnableVUAot = m_aot;
		EmuConfig.Gamefixes.InstantDMAHack = m_instant_dma;
		EmuConfig.Gamefixes.DMABusyHack = m_dma_busy;
		VU0.VI[REG_FBRST].UL = m_fbrst;
		std::memcpy(VU1.Micro, m_micro1.get(), VU1_PROGSIZE);
		std::memcpy(&VU1, m_vu1.get(), sizeof(VURegs));
		gifUnit.gifPath[GIF_PATH_1].mtvu.fakePackets = 0;
		gifUnit.gifPath[GIF_PATH_1].mtvu.gsPackQueue.reset();
		RecompilerTestEnvironment::ResetVuBlockCache(1);
		DmaConsole::TearDown();
	}

	// A quiet machine with the programs in VU1 and `who` to run them.
	void Begin(Vu1 who)
	{
		using namespace vu;
		vu1Thread.WaitVU();
		Quiet();
		gifUnit.gifPath[GIF_PATH_1].mtvu.fakePackets = 0;
		gifUnit.gifPath[GIF_PATH_1].mtvu.gsPackQueue.reset();
		m_packets.clear();
		EmuConfig.Cpu.Recompiler.EnableVU1 = who != Vu1::Interpreter;
		EmuConfig.Cpu.Recompiler.EnableVUAot = who == Vu1::AheadOfTime;
		vuaot::live::SetSynchronous(who == Vu1::AheadOfTime);
		vuaot::live::SetTierUpRuns(who == Vu1::AheadOfTime ? 2 : vuaot::live::kTierUpRuns);
		EmuConfig.Speedhacks.vuThread = who == Vu1::Thread;
		EmuConfig.Gamefixes.InstantDMAHack = false;
		EmuConfig.Gamefixes.DMABusyHack = false;
		CpuVU1 = (who == Vu1::Interpreter) ? static_cast<BaseVUmicroCPU*>(&CpuIntVU1) : &CpuMicroVU1;
		VU0.VI[REG_FBRST].UL = 0;

		const auto lower = [](u32 op) { return VuOp{op, VNOP_U()}; };
		std::vector<VuOp> p(VU1_PROGSIZE / 8, NopPair());
		p[kWork + 0] = lower(VIADDIU_L(vi::vi1, vi::vi0, 1000));
		// The branch may read vi1 as it was some pairs before, so the loop starts clear of the write above.
		p[kWork + 5] = lower(VISUBIU_L(vi::vi1, vi::vi1, 1));
		p[kWork + 6] = lower(VIBNE_L(vi::vi1, vi::vi0, -2)); // back to kWork + 5
		p[kWork + 8] = lower(VIADDIU_L(vi::vi2, vi::vi2, 1));
		p[kWork + 9] = EBitNopPair();
		p[kNext + 0] = lower(VIADDIU_L(vi::vi3, vi::vi2, 0x10));
		p[kNext + 1] = EBitNopPair();
		p[kKick + 0] = lower(VIADDIU_L(vi::vi4, vi::vi0, kKickQw));
		p[kKick + 1] = lower(VXGKICK_L(vi::vi4));
		p[kKick + 2] = EBitNopPair();
		p[kStop + 0] = TBit(NopPair());
		p[kStop + 2] = EBitNopPair();
		for (u32 i = 0; i < p.size(); i++)
		{
			std::memcpy(VU1.Micro + i * 8, &p[i].lower, 4);
			std::memcpy(VU1.Micro + i * 8 + 4, &p[i].upper, 4);
		}
		ClearVu1();
		const u32 packet[8] = {1u | (1u << 15), 1u << 28, 0xE, 0, 0x80808080u, 0, 0x01, 0}; // one A+D write of RGBAQ
		std::memcpy(VU1.Mem + kKickQw * 16, packet, sizeof(packet));
		RecompilerTestEnvironment::ResetVuBlockCache(1);
	}

	static void ClearVu1()
	{
		std::memset(VU1.VI, 0, sizeof(VU1.VI));
	}

	// Runs `act`, which must end. If it has not within 5 seconds, what VIF1 waits for
	// is ended from here, so that the test fails and does not hang.
	static void Ends(const char* what, const std::function<void()>& act)
	{
		std::promise<void> finished;
		std::future<bool> stuck = std::async(std::launch::async, [done = finished.get_future()]() {
			if (done.wait_for(std::chrono::seconds(5)) == std::future_status::ready)
				return false;
			gifUnit.Reset();
			do
			{
				VU0.VI[REG_VPU_STAT].UL = 0;
				vif0.waitforvu = vif1.waitforvu = false;
				vif1Regs.stat.VGW = false;
				vif0ch.chcr.STR = vif1ch.chcr.STR = gifch.chcr.STR = false;
				spr0ch.chcr.STR = spr1ch.chcr.STR = false;
			} while (done.wait_for(std::chrono::microseconds(10)) != std::future_status::ready);
			return true;
		});
		act();
		finished.set_value();
		ASSERT_FALSE(stuck.get()) << what << " did not end";
	}

	// One EE store of a quadword to VIF1's FIFO, or to VIF0's.
	static void Store(const Quad& qw, u32 fifo = VIF1_FIFO)
	{
		Ends("the EE's store to the FIFO", [&qw, fifo]() {
			alignas(16) mem128_t v;
			std::memcpy(&v, qw.data(), sizeof(v));
			memWrite128(fifo, v);
		});
	}

	static void Store(const std::vector<Quad>& qws, u32 fifo = VIF1_FIFO)
	{
		for (const Quad& qw : qws)
			ASSERT_NO_FATAL_FAILURE(Store(qw, fifo));
	}

	static u32 VpuStat() { return VU0.VI[REG_VPU_STAT].UL; }
	static u32 Fqc() { return (memRead32(VIF1_STAT) >> kVifStatFqcShift) & 0x1F; }
	static u32 Vi(u32 reg)
	{
		vu1Thread.WaitVU();
		return VU1.VI[reg].UL;
	}

	// Steps the clock until `done` holds.
	static void RunUntil(const std::function<bool()>& done, u32 limit = 100000)
	{
		for (u32 i = 0; !done(); i++)
		{
			ASSERT_LT(i, limit) << "VIF1_STAT " << std::hex << memRead32(VIF1_STAT) << " MARK " << memRead32(VIF1_MARK)
								<< " VPU_STAT " << VpuStat() << " GIF_STAT " << memRead32(GIF_STAT);
			Step();
		}
	}
	// Until MARK reads `mark`, VIF1's FIFO is empty and VU1 is idle.
	static void RunUntilMark(u32 mark)
	{
		RunUntil([mark]() { return memRead32(VIF1_MARK) == mark && Fqc() == 0 && !(VpuStat() & kVu1Busy); });
	}

private:
	BaseVUmicroCPU* m_cpu_vu1 = nullptr;
	bool m_rec_vu1 = true;
	bool m_aot = false;
	bool m_instant_dma = false;
	bool m_dma_busy = false;
	u32 m_fbrst = 0;
	std::unique_ptr<u8[]> m_vu1, m_micro1;
};

// Every command that waits for VU1, stored while VU1 runs a program. The store
// ends, VIF1 waits (STAT.VEW) with the quadwords in the FIFO (STAT.FQC), and when
// the program is over the command and all that follows it run in order.
TEST_F(Vif1Fifo, CommandsWaitForVu1InTheFifo)
{
	const vu::VuOp nop = vu::NopPair();
	const Quad patch = {0x81234567u, nop.upper, 0x89ABCDEFu, nop.upper};
	struct Case
	{
		const char* name;
		u32 command;
		bool starts_next; // it starts kNext
	};
	const Case cases[] = {
		{"MSCAL", MsCal(kNext), true},
		{"MSCALF", MsCalf(kNext), true},
		{"MSCNT", kMsCnt, true},
		{"FLUSHE", kFlushE, false},
		{"FLUSH", kFlush, false},
		{"FLUSHA", kFlushA, false},
		{"MPG", Mpg(2, kPatch), false},
	};
	for (const Vu1 who : kEveryVu1)
	{
		Begin(who);
		const u64 tier_ups = vuaot::live::GetStats().tierUps;
		for (const Case& c : cases)
		{
			SCOPED_TRACE(testing::Message() << c.name << ", " << Name(who));
			ClearVu1();
			ASSERT_NO_FATAL_FAILURE(Store({kVifNop, kVifNop, kVifNop, MsCal(kWork)}));
			ASSERT_NE(VpuStat() & kVu1Busy, 0u) << "VU1 is not running";
			const bool mpg = c.command == Mpg(2, kPatch);
			ASSERT_NO_FATAL_FAILURE(Store({
				mpg ? Quad{VifMark(1), c.command, patch[0], patch[1]} : Quad{VifMark(1), c.command, VifItop(0x155), kVifNop},
				mpg ? Quad{patch[2], patch[3], VifMark(2), kVifNop} : Quad{kVifNop, kVifNop, VifMark(2), kVifNop},
				Quad{VifMark(3), kVifNop, kVifNop, kVifNop},
			}));
			EXPECT_EQ(memRead32(VIF1_MARK), 1u) << "VIF1 went past a command that waits";
			EXPECT_EQ(memRead32(VIF1_STAT) & kVifStatVew, kVifStatVew);
			EXPECT_EQ(Fqc(), 3u);

			ASSERT_NO_FATAL_FAILURE(RunUntil([]() { return memRead32(VIF1_MARK) != 1; }));
			if (!c.starts_next)
				EXPECT_EQ(VpuStat() & kVu1Busy, 0u) << "VIF1 went on while VU1 ran";
			ASSERT_NO_FATAL_FAILURE(RunUntilMark(3));
			EXPECT_EQ(memRead32(VIF1_STAT) & (kVifStatVew | kVifStatVgw), 0u);
			EXPECT_EQ(Vi(2), 1u) << "runs of the first program";
			EXPECT_EQ(Vi(3), c.starts_next ? 0x11u : 0u) << "the second program";
			if (mpg)
				EXPECT_EQ(std::memcmp(VU1.Micro + kPatch * 8, patch.data(), 16), 0) << "the MPG's data";
			else
				EXPECT_EQ(memRead32(VIF1_ITOPS), 0x155u) << "the command after it";
			memWrite32(VIF1_MARK, 0);
			ASSERT_NO_FATAL_FAILURE(Store({VifItop(0), VifMark(0), kVifNop, kVifNop}));
		}
		if (who == Vu1::AheadOfTime)
			EXPECT_GT(vuaot::live::GetStats().tierUps, tier_ups) << "no program was compiled ahead of time";
	}
}

// Commands that wait for the GIF, stored while path 3 sends an image: FLUSHA and
// DIRECT wait for the image itself, FLUSH and MSCALF for the packet VU1 kicked,
// which waits for the image.
TEST_F(Vif1Fifo, CommandsWaitForTheGifInTheFifo)
{
	struct Case
	{
		const char* name;
		u32 command;
		bool kick; // VU1 has kicked a packet
	};
	const Case cases[] = {
		{"FLUSHA", kFlushA, false},
		{"DIRECT", VifDirect(2), false},
		{"FLUSH", kFlush, true},
		{"MSCALF", MsCalf(kNext), true},
	};
	for (const Vu1 who : {Vu1::Interpreter, Vu1::MicroVu, Vu1::AheadOfTime})
	{
		for (const Case& c : cases)
		{
			SCOPED_TRACE(testing::Message() << c.name << ", " << Name(who));
			Begin(who);
			KickGifNormal(0, BuildGifPacket(0, 2048, true));
			ASSERT_NO_FATAL_FAILURE(RunUntil([]() { return (memRead32(GIF_STAT) & (3u << 10)) == (3u << 10); }));
			if (c.kick)
			{
				ASSERT_NO_FATAL_FAILURE(Store({kVifNop, kVifNop, kVifNop, MsCal(kKick)}));
				ASSERT_NO_FATAL_FAILURE(RunUntil([]() { return !(VpuStat() & kVu1Busy); }));
			}
			const bool direct = c.command == VifDirect(2);
			ASSERT_NO_FATAL_FAILURE(Store({
				Quad{VifMark(1), VifItop(0x155), kVifNop, c.command},
				direct ? Quad{1u | (1u << 15), 1u << 28, 0xE, 0} : Quad{},
				direct ? Quad{0x80808080u, 0, 0x01, 0} : Quad{},
				Quad{VifMark(2), kVifNop, kVifNop, kVifNop},
			}));
			EXPECT_EQ(memRead32(VIF1_MARK), 1u) << "VIF1 went past a command that waits";
			EXPECT_EQ(memRead32(VIF1_STAT) & kVifStatVgw, kVifStatVgw);
			EXPECT_EQ(Fqc(), direct ? 3u : 4u); // VIF1 has read the DIRECT itself, which ends its quadword

			ASSERT_NO_FATAL_FAILURE(RunUntil([]() { return memRead32(VIF1_MARK) == 2; }));
			// The packet VIF1 waited for has gone to the GS, and with DIRECT its own after that.
			ASSERT_FALSE(m_packets.empty()) << "VIF1 went on before the packet it waits for was sent";
			EXPECT_EQ(m_packets[0].path, static_cast<u32>(c.kick ? GIF_PATH_1 : GIF_PATH_3));
			if (direct)
			{
				ASSERT_EQ(m_packets.size(), 2u);
				EXPECT_EQ(m_packets[1].path, static_cast<u32>(GIF_PATH_2));
				EXPECT_EQ(m_packets[1].size, 32u);
			}
			ASSERT_NO_FATAL_FAILURE(RunUntil([]() { return !Str(memRead32(D2_CHCR)); }));
			ASSERT_NO_FATAL_FAILURE(RunUntilMark(2));
			EXPECT_EQ(memRead32(VIF1_STAT) & (kVifStatVew | kVifStatVgw), 0u);
			EXPECT_EQ(Vi(3), c.command == MsCalf(kNext) ? 0x10u : 0u);
			u32 bytes[3] = {};
			for (const gif_test_hooks::GsPacket& p : m_packets)
				bytes[p.path] += p.size;
			EXPECT_EQ(bytes[GIF_PATH_1], c.kick ? 32u : 0u);
			EXPECT_EQ(bytes[GIF_PATH_2], direct ? 32u : 0u);
			EXPECT_EQ(bytes[GIF_PATH_3], 2049u * 16);
		}
	}
}

// The EE stores more than the FIFO holds while VU1 runs a program: a microprogram
// of 512 pairs behind a FLUSHE, by a loop that stores 8 quadwords a turn. The stores
// past the 16th wait for VU1, so the EE's clock gets to the end of the program, and
// nothing is lost.
TEST_F(Vif1Fifo, StoresToAFullFifoWaitAndLoseNothing)
{
	constexpr u32 kPairs = 512;
	constexpr u32 kAt = 1024; // clear of the programs
	std::vector<u32> code(kPairs * 2);
	for (u32 i = 0; i < kPairs; i++)
	{
		code[i * 2] = 0x80000000u | i;
		code[i * 2 + 1] = vu::NopPair().upper;
	}
	std::vector<Quad> stores = {{VifMark(1), kFlushE, kVifNop, Mpg(256, kAt)}};
	for (u32 half = 0; half < 2; half++)
	{
		for (u32 i = 0; i < 256 * 2; i += 4)
		{
			Quad q;
			std::memcpy(q.data(), &code[half * 512 + i], 16);
			stores.push_back(q);
		}
		stores.push_back(half ? Quad{VifMark(2), 0, 0, 0} : Quad{0, 0, 0, Mpg(256, kAt + 256)});
	}
	for (const Vu1 who : kEveryVu1)
	{
		SCOPED_TRACE(Name(who));
		Begin(who);
		// The length the VU1 thread's launch goes by is that of the programs before it.
		ASSERT_NO_FATAL_FAILURE(Store({kVifNop, kVifNop, kVifNop, MsCal(kWork)}));
		ASSERT_NO_FATAL_FAILURE(RunUntil([]() { return !(VpuStat() & kVu1Busy); }));
		vu1Thread.WaitVU();
		ASSERT_NO_FATAL_FAILURE(Store({kVifNop, kVifNop, kVifNop, MsCal(kWork)}));
		ASSERT_NE(VpuStat() & kVu1Busy, 0u) << "VU1 is not running";
		const u64 start = cpuRegs.cycle;
		// A VU1 thread's program is over for the EE at an event, elsewhere after the loop's passes.
		const u64 program = (who == Vu1::Thread) ? cpuGetCycles(VU_MTVU_BUSY) : 2000;
		ASSERT_NO_FATAL_FAILURE(Store(std::vector<Quad>(stores.begin(), stores.begin() + 16)));
		EXPECT_EQ(cpuRegs.cycle, start) << "a store waited though the FIFO had room";
		EXPECT_EQ(Fqc(), 16u);
		ASSERT_NO_FATAL_FAILURE(Store(stores[16]));
		if (who != Vu1::Thread)
			EXPECT_GE(cpuRegs.cycle, start + program) << "the store did not wait for room";
		for (u32 i = 17; i < stores.size(); i++)
		{
			ASSERT_NO_FATAL_FAILURE(Store(stores[i]));
			if (i % 8 == 7)
				Step();
		}
		EXPECT_GE(cpuRegs.cycle, start + program) << "the stores did not wait though the FIFO was full";
		ASSERT_NO_FATAL_FAILURE(RunUntilMark(2));
		vu1Thread.WaitVU();
		EXPECT_EQ(std::memcmp(VU1.Micro + kAt * 8, code.data(), kPairs * 8), 0) << "the microprogram";
		EXPECT_EQ(Vi(2), 2u) << "runs of the first program";
	}
}

// The same while path 3 sends the longest packet a GIF tag can give: two UNPACKs of
// 256 quadwords behind a FLUSHA. The wait ends before the EE has stored so much that
// something is lost.
TEST_F(Vif1Fifo, StoresLoseNothingWhileALongPacketIsSent)
{
	std::vector<Quad> data(512);
	for (u32 i = 0; i < data.size(); i++)
		data[i] = {i, ~i, i << 16, 0x3F800000u};
	std::vector<Quad> stores = {{VifMark(1), kFlushA, kVifNop, VifUnpackV4_32(256, 0)}};
	stores.insert(stores.end(), data.begin(), data.begin() + 256);
	stores.push_back({kVifNop, kVifNop, kVifNop, VifUnpackV4_32(256, 256)});
	stores.insert(stores.end(), data.begin() + 256, data.end());
	stores.push_back({VifMark(2), kVifNop, kVifNop, kVifNop});

	Begin(Vu1::MicroVu);
	KickGifNormal(0, BuildGifPacket(0, 0x7FFF, true));
	const u64 start = cpuRegs.cycle;
	for (u32 i = 0; i < stores.size(); i++)
	{
		ASSERT_NO_FATAL_FAILURE(Store(stores[i]));
		if (i % 8 == 7)
			Step();
	}
	EXPECT_GE(cpuRegs.cycle, start + 0x7FFF) << "the stores did not wait for the packet";
	ASSERT_NO_FATAL_FAILURE(RunUntilMark(2));
	EXPECT_EQ(std::memcmp(VU1.Mem, data.data(), data.size() * 16), 0);
}

// VIF1 waits for good and the EE goes on storing, which would hang the console. The
// stores end, and what they add beyond 255 quadwords is lost.
TEST_F(Vif1Fifo, StoresToAFifoThatNeverEmptiesEnd)
{
	Begin(Vu1::MicroVu);
	std::memset(eeHw + 0x6000, 0x5A, 16); // the page after VIF1's FIFO
	VU0.VI[REG_FBRST].UL = 0x800; // a T bit stops VU1
	ASSERT_NO_FATAL_FAILURE(Store({kVifNop, kVifNop, kVifNop, MsCal(kStop)}));
	ASSERT_NO_FATAL_FAILURE(RunUntil([]() { return (VpuStat() & kVu1TStop) != 0; }));
	ASSERT_NO_FATAL_FAILURE(Store({kFlushE, VifMark(1), kVifNop, kVifNop}));
	for (u32 i = 2; i <= 400; i++)
	{
		ASSERT_NO_FATAL_FAILURE(Store({VifMark(i), kVifNop, kVifNop, kVifNop}));
		Step();
	}
	EXPECT_EQ(Fqc(), 16u);
	for (u32 i = 0; i < 16; i++)
		EXPECT_EQ(eeHw[0x6000 + i], 0x5A);
	vu1ResetRegs();
	ASSERT_NO_FATAL_FAILURE(RunUntilMark(255));
}

// A T bit stops VU1 until the EE restarts it, which the EE can do because its store
// has ended.
TEST_F(Vif1Fifo, AStoppedVu1DoesNotHoldTheEe)
{
	for (const Vu1 who : {Vu1::Interpreter, Vu1::MicroVu, Vu1::AheadOfTime})
	{
		SCOPED_TRACE(Name(who));
		Begin(who);
		VU0.VI[REG_FBRST].UL = 0x800; // a T bit stops VU1
		ASSERT_NO_FATAL_FAILURE(Store({kVifNop, kVifNop, kVifNop, MsCal(kStop)}));
		ASSERT_NO_FATAL_FAILURE(RunUntil([]() { return (VpuStat() & kVu1TStop) != 0; }));
		ASSERT_NO_FATAL_FAILURE(Store({VifMark(1), MsCal(kNext), VifMark(2), kVifNop}));
		for (u32 i = 0; i < 5000; i++)
			Step();
		EXPECT_EQ(memRead32(VIF1_MARK), 1u) << "VIF1 went on though VU1 is stopped";
		EXPECT_EQ(Fqc(), 1u);
		vu1ResetRegs(); // the EE writes RS1 to VU0's FBRST
		ASSERT_NO_FATAL_FAILURE(RunUntilMark(2));
		EXPECT_EQ(Vi(3), 0x10u);
	}
}

// A command waits for VU1 and for path 3 at once. The GIF's DMA ends all the same,
// so that an EE which waits for it can restart VU1.
TEST_F(Vif1Fifo, AWaitForVu1DoesNotHoldTheGifsDma)
{
	for (const Vu1 who : kEveryVu1)
	for (const bool stop : {false, true})
	for (const bool instant_dma : {false, true})
	{
		if (stop && who == Vu1::Thread)
			continue; // it does not stop on a T bit
		SCOPED_TRACE(testing::Message() << Name(who) << (stop ? ", VU1 is stopped" : ", VU1 runs")
										<< (instant_dma ? ", instant DMA" : ""));
		Begin(who);
		EmuConfig.Gamefixes.InstantDMAHack = instant_dma;
		VU0.VI[REG_FBRST].UL = 0x800; // a T bit stops VU1
		if (stop)
		{
			ASSERT_NO_FATAL_FAILURE(Store({kVifNop, kVifNop, kVifNop, MsCal(kStop)}));
			ASSERT_NO_FATAL_FAILURE(RunUntil([]() { return (VpuStat() & kVu1TStop) != 0; }));
		}
		else
		{
			// The VU1 thread's launch goes by the length of the programs before it.
			ASSERT_NO_FATAL_FAILURE(Store({kVifNop, kVifNop, kVifNop, MsCal(kWork)}));
			ASSERT_NO_FATAL_FAILURE(RunUntil([]() { return !(VpuStat() & kVu1Busy); }));
			vu1Thread.WaitVU();
			ASSERT_NO_FATAL_FAILURE(Store({kVifNop, kVifNop, kVifNop, MsCal(kWork)}));
		}
		KickGifNormal(0, BuildGifPacket(0, 128, true));
		ASSERT_NO_FATAL_FAILURE(Store({VifMark(1), kFlushA, VifMark(2), kVifNop}));
		EXPECT_EQ(memRead32(VIF1_STAT) & kVifStatVew, kVifStatVew);
		EXPECT_TRUE(Str(memRead32(D2_CHCR)));

		ASSERT_NO_FATAL_FAILURE(Ends("the GIF's DMA", []() {
			for (u32 i = 0; i < 1500 && Str(memRead32(D2_CHCR)); i++)
				Step();
		}));
		EXPECT_FALSE(Str(memRead32(D2_CHCR))) << "the GIF's DMA waits for VU1";
		if (stop || !instant_dma) // the VU1 thread's event does not keep to its time with instant DMA
			EXPECT_NE(VpuStat() & (kVu1Busy | kVu1TStop), 0u);
		if (stop)
		{
			EXPECT_EQ(memRead32(VIF1_MARK), 1u);
			vu1ResetRegs(); // the EE writes RS1 to VU0's FBRST
		}
		ASSERT_NO_FATAL_FAILURE(RunUntilMark(2));
		EXPECT_EQ(memRead32(VIF1_STAT) & (kVifStatVew | kVifStatVgw), 0u);
	}
}

// A DIRECT waits for the EE to acknowledge a SIGNAL, with the GIF's DMA on and
// instant DMA. The EE runs on and can do that.
TEST_F(Vif1Fifo, AWaitForASignalDoesNotHoldTheEe)
{
	Begin(Vu1::MicroVu);
	EmuConfig.Gamefixes.InstantDMAHack = true;
	gifUnit.gsSIGNAL.queued = true;
	KickGifNormal(0, BuildGifPacket(0, 128, true));
	ASSERT_NO_FATAL_FAILURE(Store({Quad{VifMark(1), kVifNop, kVifNop, VifDirect(2)}, Quad{1u | (1u << 15), 1u << 28, 0xE, 0},
		Quad{0x80808080u, 0, 0x01, 0}, Quad{VifMark(2), kVifNop, kVifNop, kVifNop}}));
	ASSERT_NO_FATAL_FAILURE(Ends("the event test", []() {
		for (u32 i = 0; i < 1000; i++)
			Step();
	}));
	EXPECT_EQ(memRead32(VIF1_MARK), 1u);
	EXPECT_EQ(Fqc(), 3u);
	gifUnit.gsSIGNAL.queued = false;
	gifUnit.Execute(false, true);
	ASSERT_NO_FATAL_FAILURE(RunUntilMark(2));
	ASSERT_NO_FATAL_FAILURE(RunUntil([]() { return !Str(memRead32(D2_CHCR)); }));
	u32 bytes[3] = {};
	for (const gif_test_hooks::GsPacket& p : m_packets)
		bytes[p.path] += p.size;
	EXPECT_EQ(bytes[GIF_PATH_2], 32u);
	EXPECT_EQ(bytes[GIF_PATH_3], 129u * 16);
}

// Two commands in the FIFO each wait for the program before them.
TEST_F(Vif1Fifo, CommandsWaitOneAfterTheOther)
{
	for (const Vu1 who : kEveryVu1)
	{
		SCOPED_TRACE(Name(who));
		Begin(who);
		ASSERT_NO_FATAL_FAILURE(Store({kVifNop, kVifNop, kVifNop, MsCal(kWork)}));
		ASSERT_NO_FATAL_FAILURE(Store({
			Quad{VifMark(1), MsCal(kWork), VifMark(2), VifItop(0x155)},
			Quad{kFlushE, MsCal(kNext), VifMark(3), VifItop(0x2AA)},
		}));
		EXPECT_EQ(Fqc(), 2u);
		ASSERT_NO_FATAL_FAILURE(RunUntil([]() { return memRead32(VIF1_MARK) != 1; }));
		EXPECT_EQ(memRead32(VIF1_MARK), 2u);
		EXPECT_EQ(memRead32(VIF1_ITOPS), 0x155u);
		EXPECT_EQ(Fqc(), 1u);
		ASSERT_NO_FATAL_FAILURE(RunUntilMark(3));
		EXPECT_EQ(memRead32(VIF1_ITOPS), 0x2AAu);
		EXPECT_EQ(Vi(2), 2u);
		EXPECT_EQ(Vi(3), 0x12u);
	}
}

// A DMA transfer started while the FIFO holds data comes after that data, whether
// VIF1 waits for VU1 or for the GIF. The one from the MFIFO is stopped until the
// wait is over.
TEST_F(Vif1Fifo, ADmaComesAfterWhatTheFifoHolds)
{
	for (const Vu1 who : kEveryVu1)
	for (const bool gif_wait : {false, true})
	for (const char* const mode : {"normal", "chain", "MFIFO"})
	{
		const bool chain = mode[0] != 'n';
		const bool mfifo = mode[0] == 'M';
		SCOPED_TRACE(testing::Message() << Name(who) << ", " << mode << (gif_wait ? ", waits for the GIF" : ", waits for VU1"));
		Begin(who);
		u32* const q = Qw(0);
		q[0] = TagLo(1, kTagEnd);
		q[2] = VifMark(3); // the tag's upper words go to VIF1 in chain mode only
		q[4] = VifMark(4);
		if (gif_wait)
		{
			KickGifNormal(64, BuildGifPacket(64, 2048, true));
			ASSERT_NO_FATAL_FAILURE(RunUntil([]() { return (memRead32(GIF_STAT) & (3u << 10)) == (3u << 10); }));
		}
		else
			ASSERT_NO_FATAL_FAILURE(Store({kVifNop, kVifNop, kVifNop, MsCal(kWork)}));
		ASSERT_NO_FATAL_FAILURE(Store({
			Quad{VifMark(1), gif_wait ? kFlushA : MsCal(kNext), VifMark(2), kVifNop},
			Quad{kVifNop, kVifNop, kVifNop, VifItop(0x155)},
		}));
		if (mfifo)
		{
			memWrite32(DMAC_RBOR, Addr(0));
			memWrite32(DMAC_RBSR, 0x3F0);
			spr0ch.madr = Addr(2);
			memWrite32(DMAC_CTRL, 1 | (2 << 2));
		}
		if (chain)
			KickVifChain(0);
		else
			KickVifNormal(1, 1);
		if (mfifo)
		{
			memWrite32(VIF1_FBRST, 4);
			ASSERT_NO_FATAL_FAILURE(RunUntil([]() { return !Str(memRead32(D2_CHCR)) && !(VpuStat() & kVu1Busy); }));
			for (u32 i = 0; i < 1000; i++)
				Step();
			EXPECT_EQ(memRead32(VIF1_MARK), 1u) << "VIF1 took data though it is stopped";
			EXPECT_EQ(Fqc(), 2u);
			memWrite32(VIF1_FBRST, 8);
		}
		std::vector<u32> marks;
		ASSERT_NO_FATAL_FAILURE(RunUntil([&marks]() {
			const u32 mark = memRead32(VIF1_MARK);
			if (marks.empty() || marks.back() != mark)
				marks.push_back(mark);
			return !Str(memRead32(D1_CHCR)) && !(VpuStat() & kVu1Busy);
		}));
		EXPECT_EQ(marks.front(), 1u);
		EXPECT_EQ(marks.back(), 4u);
		EXPECT_TRUE(std::is_sorted(marks.begin(), marks.end()));
		EXPECT_EQ(memRead32(VIF1_ITOPS), 0x155u) << "the last word the FIFO held";
		EXPECT_EQ(Vi(3), gif_wait ? 0u : 0x11u);
		EXPECT_EQ(Fqc(), 0u);
		EXPECT_EQ(memRead32(D1_QWC), 0u);
		EXPECT_EQ(memRead32(D1_MADR), Addr(2));
		EXPECT_EQ(memRead32(DMAC_STAT) & 2u, 2u) << "the transfer's end";
	}
}

// A command with the i bit stops VIF1 in the middle of what the FIFO holds, with a
// DMA on. The interrupt comes, and after FBRST.STC the rest of the FIFO, then the
// DMA's data. MARK interrupts but does not stop VIF1.
TEST_F(Vif1Fifo, AnInterruptInTheFifoKeepsWhatFollowsIt)
{
	for (const Vu1 who : kEveryVu1)
	for (const bool mark : {false, true})
	for (const char* const mode : {"normal", "chain", "MFIFO"})
	{
		const bool mfifo = mode[0] == 'M';
		SCOPED_TRACE(testing::Message() << Name(who) << ", " << mode << (mark ? ", MARK" : ", ITOP"));
		Begin(who);
		u32* const q = Qw(0);
		q[0] = TagLo(1, kTagEnd);
		q[4] = VifMark(4);
		ASSERT_NO_FATAL_FAILURE(Store({kVifNop, kVifNop, kVifNop, MsCal(kWork)}));
		ASSERT_NO_FATAL_FAILURE(Store({
			Quad{VifMark(1), kFlushE, VifItop(0x155), 0x80000000u | (mark ? VifMark(2) : VifItop(0x2AA))},
			Quad{VifMark(3), kVifNop, kVifNop, VifItop(0x3C3)},
		}));
		if (mfifo)
		{
			memWrite32(DMAC_RBOR, Addr(0));
			memWrite32(DMAC_RBSR, 0x3F0);
			spr0ch.madr = Addr(2);
			memWrite32(DMAC_CTRL, 1 | (2 << 2));
		}
		if (mode[0] == 'n')
			KickVifNormal(1, 1);
		else
			KickVifChain(0);
		std::vector<u32> marks;
		const auto watch = [&marks]() {
			const u32 mark = memRead32(VIF1_MARK);
			if (marks.empty() || marks.back() != mark)
				marks.push_back(mark);
			return false;
		};
		ASSERT_NO_FATAL_FAILURE(RunUntil([&watch]() { return watch() || (memRead32(INTC_STAT) & (1u << INTC_VIF1)); }));
		if (!mark)
		{
			for (u32 i = 0; i < 1000; i++)
				Step();
			EXPECT_EQ(memRead32(VIF1_ITOPS), 0x2AAu);
			EXPECT_EQ(memRead32(VIF1_MARK), 1u) << "VIF1 went on though it is stopped";
			memWrite32(VIF1_FBRST, 8);
		}
		ASSERT_NO_FATAL_FAILURE(RunUntil([&watch]() { return watch() || !Str(memRead32(D1_CHCR)); }));
		// The FIFO's last quadword and the DMA's data can come in one step, which does not show MARK 3.
		EXPECT_EQ(marks.front(), 1u);
		EXPECT_EQ(marks.back(), 4u);
		EXPECT_TRUE(std::is_sorted(marks.begin(), marks.end())) << "the DMA's data came before the FIFO's";
		EXPECT_EQ(memRead32(VIF1_ITOPS), 0x3C3u) << "the last word the FIFO held";
		EXPECT_EQ(Fqc(), 0u);
		EXPECT_EQ(memRead32(D1_MADR), Addr(2));
	}
}

// With a DMA on, VIF1 breaks off after a DIRECT. That is no wait: the rest of the
// FIFO and the DMA's data come while VU1 is busy.
TEST_F(Vif1Fifo, ADirectInTheFifoDoesNotWaitForVu1)
{
	for (const Vu1 who : {Vu1::Interpreter, Vu1::MicroVu, Vu1::AheadOfTime})
	{
		SCOPED_TRACE(Name(who));
		Begin(who);
		Qw(1)[0] = VifMark(4);
		ASSERT_NO_FATAL_FAILURE(Store({kVifNop, kVifNop, kVifNop, MsCal(kWork)}));
		ASSERT_NO_FATAL_FAILURE(Store({Quad{VifMark(1), MsCal(kWork), kVifNop, VifDirect(2)},
			Quad{1u | (1u << 15), 1u << 28, 0xE, 0}, Quad{0x80808080u, 0, 0x01, 0}, Quad{VifMark(2), kVifNop, kVifNop, kVifNop}}));
		KickVifNormal(1, 1);
		ASSERT_NO_FATAL_FAILURE(RunUntil([]() { return !Str(memRead32(D1_CHCR)); }));
		EXPECT_EQ(memRead32(VIF1_MARK), 4u);
		EXPECT_NE(VpuStat() & kVu1Busy, 0u) << "the DMA waited for VU1";
		ASSERT_EQ(m_packets.size(), 1u);
		EXPECT_EQ(m_packets[0].path, static_cast<u32>(GIF_PATH_2));
		ASSERT_NO_FATAL_FAILURE(RunUntilMark(4));
		EXPECT_EQ(Vi(2), 2u);
	}
}

// FBRST.RST empties the FIFO. FBRST.STP keeps what it holds until FBRST.STC.
TEST_F(Vif1Fifo, ResetEmptiesTheFifoAndStopKeepsIt)
{
	for (const Vu1 who : kEveryVu1)
	{
		SCOPED_TRACE(Name(who));
		for (const bool reset : {true, false})
		{
			SCOPED_TRACE(reset ? "reset" : "stop");
			Begin(who);
			ASSERT_NO_FATAL_FAILURE(Store({kVifNop, kVifNop, kVifNop, MsCal(kWork)}));
			ASSERT_NO_FATAL_FAILURE(Store({VifMark(1), MsCal(kNext), VifMark(2), kVifNop}));
			EXPECT_EQ(Fqc(), 1u);
			memWrite32(VIF1_FBRST, reset ? 1 : 4);
			for (u32 i = 0; i < 20000; i++)
				Step();
			EXPECT_EQ(memRead32(VIF1_MARK), 1u);
			EXPECT_EQ(Vi(2), 1u);
			EXPECT_EQ(Vi(3), 0u);
			EXPECT_EQ(Fqc(), reset ? 0u : 1u);
			EXPECT_EQ(memRead32(DMAC_STAT) & 2u, 0u) << "the end of a DMA that never ran";
			if (reset)
				ASSERT_NO_FATAL_FAILURE(Store({kVifNop, MsCal(kNext), VifMark(2), kVifNop}));
			else
				memWrite32(VIF1_FBRST, 8);
			ASSERT_NO_FATAL_FAILURE(RunUntilMark(2));
			EXPECT_EQ(Vi(3), 0x11u);
		}
	}
}

// A command with the i bit that waits is kept too.
TEST_F(Vif1Fifo, AnInterruptingCommandWaitsAndRuns)
{
	for (const Vu1 who : kEveryVu1)
	{
		SCOPED_TRACE(Name(who));
		Begin(who);
		ASSERT_NO_FATAL_FAILURE(Store({kVifNop, kVifNop, kVifNop, MsCal(kWork)}));
		ASSERT_NO_FATAL_FAILURE(Store({VifMark(1), kVifNop, kVifNop, 0x80000000u | MsCal(kNext)}));
		EXPECT_EQ(Fqc(), 1u);
		ASSERT_NO_FATAL_FAILURE(RunUntil([]() { return Fqc() == 0 && !(VpuStat() & kVu1Busy); }));
		EXPECT_EQ(memRead32(VIF1_STAT) & kVifStatVew, 0u);
		EXPECT_EQ(Vi(3), 0x11u);
	}
}

// D1's registers hold where its DMA goes on, also while it is stopped. A store to the FIFO, taken whole or in part,
// does not move them, and the next DMA sends all of its data.
TEST_F(Vif1Fifo, AStoreDoesNotMoveAStoppedDma)
{
	for (const Vu1 who : kEveryVu1)
	{
		SCOPED_TRACE(Name(who));
		Begin(who);
		u32* const q = Qw(0);
		q[0] = VifItop(0x2AA);
		q[1] = VifMark(3);
		memWrite32(D1_MADR, Addr(8));
		memWrite32(D1_QWC, 3);
		ASSERT_NO_FATAL_FAILURE(Store({kVifNop, kVifNop, kVifNop, MsCal(kWork)}));
		ASSERT_NO_FATAL_FAILURE(Store({VifMark(1), kFlushE, VifItop(0x155), VifMark(2)}));
		EXPECT_EQ(Fqc(), 1u);
		ASSERT_NO_FATAL_FAILURE(RunUntilMark(2));
		EXPECT_EQ(memRead32(D1_MADR), Addr(8));
		EXPECT_EQ(memRead32(D1_QWC), 3u);

		KickVifNormal(0, 1);
		ASSERT_NO_FATAL_FAILURE(RunUntil([]() { return !Str(memRead32(D1_CHCR)); }));
		EXPECT_EQ(memRead32(VIF1_MARK), 3u);
		EXPECT_EQ(memRead32(VIF1_ITOPS), 0x2AAu) << "the DMA's first word was skipped";
	}
}

// The same for a DMA that was stopped inside a quadword, by an i bit: started again it goes on behind that word.
TEST_F(Vif1Fifo, AStoreDoesNotMoveADmaStoppedInsideAQuadword)
{
	for (const Vu1 who : kEveryVu1)
	{
		SCOPED_TRACE(Name(who));
		Begin(who);
		const u32 data[8] = {VifMark(1), 0x80000000u | VifItop(0x111), VifItop(0x2AA), VifMark(5), VifMark(6), kVifNop, kVifNop, kVifNop};
		std::memcpy(Qw(0), data, sizeof(data));
		KickVifNormal(0, 2);
		ASSERT_NO_FATAL_FAILURE(RunUntil([]() { return (memRead32(INTC_STAT) & (1u << INTC_VIF1)) != 0; }));
		EXPECT_EQ(memRead32(VIF1_ITOPS), 0x111u);
		memWrite32(D1_CHCR, 0x001); // STR off
		memWrite32(VIF1_FBRST, 8);
		ASSERT_NO_FATAL_FAILURE(Store({kVifNop, kVifNop, kVifNop, MsCal(kWork)}));
		ASSERT_NO_FATAL_FAILURE(Store({VifMark(2), kVifNop, kVifNop, kFlushE}));
		ASSERT_NO_FATAL_FAILURE(Store({VifItop(0x155), VifMark(4), kVifNop, kVifNop}));
		ASSERT_NO_FATAL_FAILURE(RunUntilMark(4));
		EXPECT_EQ(memRead32(VIF1_ITOPS), 0x155u);

		memWrite32(D1_CHCR, 0x101);
		std::vector<u32> marks;
		ASSERT_NO_FATAL_FAILURE(RunUntil([&marks]() {
			marks.push_back(memRead32(VIF1_MARK));
			return !Str(memRead32(D1_CHCR));
		}));
		EXPECT_EQ(marks.back(), 6u);
		EXPECT_EQ(memRead32(VIF1_ITOPS), 0x2AAu) << "the word behind the i bit was skipped";
		EXPECT_EQ(memRead32(D1_MADR), Addr(2));
		EXPECT_EQ(memRead32(D1_QWC), 0u);
	}
}

// A command with the i bit stopped VIF1, the EE turned D1 off and cancels the stop. VIF1 goes on with the rest of the
// FIFO, which no DMA does for it.
TEST_F(Vif1Fifo, CancellingAStopGoesOnWithTheFifoWithoutADma)
{
	for (const Vu1 who : kEveryVu1)
	{
		SCOPED_TRACE(Name(who));
		Begin(who);
		Qw(1)[0] = VifMark(9);
		ASSERT_NO_FATAL_FAILURE(Store({kVifNop, kVifNop, kVifNop, MsCal(kWork)}));
		ASSERT_NO_FATAL_FAILURE(Store({
			Quad{VifMark(1), kFlushE, VifItop(0x155), 0x80000000u | VifItop(0x2AA)},
			Quad{VifMark(2), MsCal(kNext), kVifNop, VifMark(3)},
		}));
		KickVifNormal(1, 1);
		ASSERT_NO_FATAL_FAILURE(RunUntil([]() { return (memRead32(INTC_STAT) & (1u << INTC_VIF1)) != 0; }));
		memWrite32(D1_CHCR, 0x001); // STR off
		for (u32 i = 0; i < 1000; i++)
			Step();
		EXPECT_EQ(memRead32(VIF1_MARK), 1u) << "VIF1 went on though it is stopped";
		EXPECT_EQ(Fqc(), 1u);
		memWrite32(VIF1_FBRST, 8);
		ASSERT_NO_FATAL_FAILURE(RunUntilMark(3));
		EXPECT_EQ(Vi(3), 0x11u);
		for (u32 i = 0; i < 1000; i++)
			Step();
		EXPECT_EQ(memRead32(VIF1_MARK), 3u) << "the DMA ran though D1 is off";
	}
}

// VIF1 takes what its FIFO holds without the DMAC: with the DMAC off, or suspended by D_ENABLEW, too.
TEST_F(Vif1Fifo, TheFifoGoesOnWithTheDmacOff)
{
	for (const Vu1 who : kEveryVu1)
	for (const bool suspended : {false, true})
	for (const bool dma : {false, true})
	{
		SCOPED_TRACE(testing::Message() << Name(who) << (suspended ? ", suspended" : ", off") << (dma ? ", D1 is started" : ""));
		Begin(who);
		Qw(1)[0] = VifMark(9);
		if (suspended)
			memWrite32(DMAC_ENABLEW, 1u << 16);
		else
			memWrite32(DMAC_CTRL, 0);
		ASSERT_NO_FATAL_FAILURE(Store({kVifNop, kVifNop, kVifNop, MsCal(kWork)}));
		ASSERT_NO_FATAL_FAILURE(Store({VifMark(1), MsCal(kNext), VifItop(0x155), kFlushE}));
		ASSERT_NO_FATAL_FAILURE(Store({VifMark(2), kVifNop, kVifNop, kVifNop}));
		EXPECT_EQ(Fqc(), 2u);
		if (dma)
			KickVifNormal(1, 1);
		else
		{
			ASSERT_NO_FATAL_FAILURE(RunUntilMark(2));
			EXPECT_EQ(memRead32(VIF1_ITOPS), 0x155u);
			EXPECT_EQ(Vi(3), 0x11u);
		}
		for (u32 i = 0; i < 10000; i++)
			Step();
		EXPECT_NE(memRead32(VIF1_MARK), 9u) << "D1 sent its data";
		if (suspended)
			memWrite32(DMAC_ENABLEW, 0);
		else
			memWrite32(DMAC_CTRL, 1);
		if (dma)
		{
			ASSERT_NO_FATAL_FAILURE(RunUntil([]() { return !Str(memRead32(D1_CHCR)); }));
			EXPECT_EQ(memRead32(VIF1_MARK), 9u);
			EXPECT_EQ(memRead32(VIF1_ITOPS), 0x155u);
			EXPECT_EQ(Vi(3), 0x11u);
		}
	}
}

// The DMA busy fix ends a running DMA inside the EE's store to one of the channel's registers, so that the store
// counts. With data in the FIFO that VIF1 cannot take in the meantime the DMA cannot end. The store ends and, as on the
// console while STR is set, changes nothing.
TEST_F(Vif1Fifo, AStoreToABusyD1EndsWhileVif1CannotGoOn)
{
	enum class Wait
	{
		None, // VU1 runs a program, which the fix ends too
		Stopped,
		Interrupt,
		Gif,
		Vu1Stop,
	};
	struct Case
	{
		const char* name;
		Wait wait;
	};
	for (const Vu1 who : kEveryVu1)
	for (const Case& c : {Case{"nothing", Wait::None}, Case{"FBRST.STC after STP", Wait::Stopped}, Case{"FBRST.STC after an i bit", Wait::Interrupt},
			 Case{"the GIF", Wait::Gif}, Case{"a stopped VU1", Wait::Vu1Stop}})
	{
		if (who == Vu1::Thread && c.wait == Wait::Vu1Stop)
			continue; // it does not stop on a T bit
		const bool ends = c.wait == Wait::None;
		SCOPED_TRACE(testing::Message() << Name(who) << ", waits for " << c.name);
		Begin(who);
		EmuConfig.Gamefixes.DMABusyHack = true;
		Qw(1)[0] = VifMark(4);
		if (c.wait == Wait::Gif)
		{
			KickGifNormal(64, BuildGifPacket(64, 2048, true));
			ASSERT_NO_FATAL_FAILURE(RunUntil([]() { return (memRead32(GIF_STAT) & (3u << 10)) == (3u << 10); }));
		}
		else if (c.wait == Wait::Vu1Stop)
		{
			VU0.VI[REG_FBRST].UL = 0x800; // a T bit stops VU1
			ASSERT_NO_FATAL_FAILURE(Store({kVifNop, kVifNop, kVifNop, MsCal(kStop)}));
			ASSERT_NO_FATAL_FAILURE(RunUntil([]() { return (VpuStat() & kVu1TStop) != 0; }));
		}
		else
			ASSERT_NO_FATAL_FAILURE(Store({kVifNop, kVifNop, kVifNop, MsCal(kWork)}));
		ASSERT_NO_FATAL_FAILURE(Store({VifMark(1), c.wait == Wait::Gif ? kFlushA : kFlushE,
			(c.wait == Wait::Interrupt ? 0x80000000u : 0u) | VifItop(0x155), VifMark(2)}));
		ASSERT_NO_FATAL_FAILURE(Store({0x80000000u | VifMark(3), kVifNop, kVifNop, VifItop(0x3C3)}));
		if (c.wait == Wait::Stopped)
		{
			memWrite32(VIF1_FBRST, 4);
			ASSERT_NO_FATAL_FAILURE(RunUntil([]() { return !(VpuStat() & kVu1Busy); }));
		}
		KickVifNormal(1, 1);

		ASSERT_NO_FATAL_FAILURE(Ends("the EE's store to D1_TADR", []() { memWrite32(D1_TADR, Addr(32)); }));
		EXPECT_EQ(Str(memRead32(D1_CHCR)), !ends);
		EXPECT_EQ(memRead32(D1_TADR), ends ? Addr(32) : 0u);
		if (c.wait == Wait::Stopped)
			memWrite32(VIF1_FBRST, 8);
		else if (c.wait == Wait::Vu1Stop)
			vu1ResetRegs(); // the EE writes RS1 to VU0's FBRST
		else if (c.wait == Wait::Interrupt)
		{
			ASSERT_NO_FATAL_FAILURE(RunUntil([]() { return (memRead32(INTC_STAT) & (1u << INTC_VIF1)) != 0; }));
			EXPECT_EQ(memRead32(VIF1_MARK), 1u);
			ASSERT_NO_FATAL_FAILURE(Ends("the EE's store to D1_TADR", []() { memWrite32(D1_TADR, Addr(32)); }));
			EXPECT_TRUE(Str(memRead32(D1_CHCR)));
			memWrite32(VIF1_FBRST, 8);
		}
		ASSERT_NO_FATAL_FAILURE(RunUntil([]() { return !Str(memRead32(D1_CHCR)); }));
		EXPECT_EQ(memRead32(VIF1_MARK), 4u);
		EXPECT_EQ(memRead32(VIF1_ITOPS), 0x3C3u) << "the last word the FIFO held";
		EXPECT_EQ(Fqc(), 0u);
		EXPECT_EQ(memRead32(D1_MADR), Addr(2));
	}
}

// The same with the FIFO empty: what VIF1 cannot take in the meantime is the DMA's own data, behind an MSCAL.
TEST_F(Vif1Fifo, AStoreToABusyD1EndsWhileItsOwnDataWaits)
{
	enum class Wait
	{
		None, // VU1 runs a program, which the fix ends too
		Stopped,
		Gif,
		Vu1Stop,
	};
	for (const Vu1 who : kEveryVu1)
	for (const Wait wait : {Wait::None, Wait::Stopped, Wait::Gif, Wait::Vu1Stop})
	{
		if (who == Vu1::Thread && wait == Wait::Vu1Stop)
			continue; // it does not stop on a T bit
		SCOPED_TRACE(testing::Message() << Name(who) << ", wait " << static_cast<int>(wait));
		Begin(who);
		EmuConfig.Gamefixes.DMABusyHack = true;
		VU0.VI[REG_FBRST].UL = 0x800; // a T bit stops VU1
		u32* const q = Qw(0);
		q[0] = TagLo(2, kTagEnd);
		q[2] = MsCal(wait == Wait::Vu1Stop ? kStop : kWork);
		q[3] = wait == Wait::Gif ? kFlushA : kFlushE;
		q[4] = VifMark(1);
		q[5] = MsCal(kNext);
		q[8] = VifItop(0x155);
		q[11] = VifMark(2);
		if (wait == Wait::Gif)
		{
			KickGifNormal(64, BuildGifPacket(64, 2048, true));
			ASSERT_NO_FATAL_FAILURE(RunUntil([]() { return (memRead32(GIF_STAT) & (3u << 10)) == (3u << 10); }));
		}
		if (wait == Wait::Stopped)
			memWrite32(VIF1_FBRST, 4);
		KickVifChain(0);

		const u64 start = cpuRegs.cycle;
		ASSERT_NO_FATAL_FAILURE(Ends("the EE's store to D1_TADR", []() { memWrite32(D1_TADR, Addr(32)); }));
		const bool ends = wait == Wait::None;
		EXPECT_EQ(Str(memRead32(D1_CHCR)), !ends);
		EXPECT_EQ(memRead32(D1_TADR), ends ? Addr(32) : Addr(0));
		EXPECT_EQ(memRead32(VIF1_MARK), ends ? 2u : 0u);
		EXPECT_EQ(cpuRegs.cycle, start) << "the store cost time";

		for (u32 i = 0; i < 1000 && wait != Wait::Gif; i++)
			Step();
		EXPECT_EQ(Str(memRead32(D1_CHCR)), !ends);
		if (wait == Wait::Stopped)
			memWrite32(VIF1_FBRST, 8);
		else if (wait == Wait::Vu1Stop)
			vu1ResetRegs(); // the EE writes RS1 to VU0's FBRST
		ASSERT_NO_FATAL_FAILURE(RunUntil([]() { return !Str(memRead32(D1_CHCR)) && !(VpuStat() & kVu1Busy); }));
		EXPECT_EQ(memRead32(VIF1_MARK), 2u);
		EXPECT_EQ(memRead32(VIF1_ITOPS), 0x155u);
		EXPECT_EQ(Vi(2), wait == Wait::Vu1Stop ? 0u : 1u);
		EXPECT_EQ(Vi(3), wait == Wait::Vu1Stop ? 0x10u : 0x11u);
	}
}

// D1 waits at a REFS tag until the stall address is past its data. The store ends, and D1 goes on when the address moves,
// which it looks for by itself.
TEST_F(Vif1Fifo, AStoreToABusyD1EndsWhileTheDmaWaitsForTheStallAddress)
{
	Begin(Vu1::MicroVu);
	EmuConfig.Gamefixes.DMABusyHack = true;
	constexpr u32 kTagRefs = 4;
	Qw(0)[0] = TagLo(1, kTagRefs);
	Qw(0)[1] = Addr(4);
	Qw(1)[0] = TagLo(0, kTagEnd);
	Qw(4)[0] = VifMark(6);
	memWrite32(DMAC_CTRL, 1 | (1 << 6)); // VIF1 is the drain
	memWrite32(DMAC_STADR, Addr(4));
	KickVifChain(0);
	ASSERT_NO_FATAL_FAILURE(Ends("the EE's store to D1_TADR", []() { memWrite32(D1_TADR, Addr(32)); }));
	EXPECT_TRUE(Str(memRead32(D1_CHCR)));
	EXPECT_EQ(memRead32(D1_TADR), Addr(0));
	for (u32 i = 0; i < 1000; i++)
		Step();
	EXPECT_EQ(memRead32(VIF1_MARK), 0u);
	memWrite32(DMAC_STADR, Addr(5));
	ASSERT_NO_FATAL_FAILURE(RunUntil([]() { return !Str(memRead32(D1_CHCR)); }));
	EXPECT_EQ(memRead32(VIF1_MARK), 6u);
}

// With the MFIFO on, VIF1's DMA has an event of its own. The store that ends the DMA takes that one back too, so that the
// end of the DMA interrupts once.
TEST_F(Vif1Fifo, ABusyD1InTheMfifoInterruptsOnce)
{
	Begin(Vu1::MicroVu);
	EmuConfig.Gamefixes.DMABusyHack = true;
	Qw(0)[0] = TagLo(1, kTagCnt);
	Qw(1)[0] = VifMark(1);
	Qw(2)[0] = TagLo(1, kTagEnd);
	Qw(3)[0] = VifMark(2);
	memWrite32(DMAC_CTRL, 1 | (MFD_VIF1 << 2));
	memWrite32(DMAC_RBOR, Addr(0));
	memWrite32(DMAC_RBSR, 0xFF0);
	memWrite32(D8_MADR, Addr(4)); // where the scratchpad's DMA has written to
	KickVifChain(0);
	ASSERT_TRUE(Str(memRead32(D1_CHCR)));
	ASSERT_NO_FATAL_FAILURE(Ends("the EE's store to D1_TADR", []() { memWrite32(D1_TADR, Addr(32)); }));
	EXPECT_FALSE(Str(memRead32(D1_CHCR)));
	EXPECT_EQ(memRead32(D1_TADR), Addr(32));
	EXPECT_EQ(memRead32(VIF1_MARK), 2u);
	EXPECT_NE(memRead32(DMAC_STAT) & (1u << DMAC_VIF1), 0u);
	memWrite32(DMAC_STAT, 1u << DMAC_VIF1); // the EE has seen it
	for (u32 i = 0; i < 1000; i++)
		Step();
	EXPECT_EQ(memRead32(DMAC_STAT) & (1u << DMAC_VIF1), 0u) << "the end of the DMA interrupted again";
}

// What the GIF or its DMA waits for.
enum class D2Wait
{
	None,
	Mask, // VIF1 has masked path 3
	Path2, // path 2 is in the middle of a packet
	Pause, // GIF_CTRL.PSE
	StallAddress,
	Mfifo, // the ring has no data
	Vif1, // VIF1 waits for the end of path 3's packet, and goes on before the next one
};

// Tests that write to the scratchpad.
class Vif1FifoBusySpr : public Vif1Fifo
{
protected:
	void SetUp() override
	{
		Vif1Fifo::SetUp();
		std::memcpy(m_scratch, eeMem->Scratch, sizeof(m_scratch));
	}
	void TearDown() override
	{
		std::memcpy(eeMem->Scratch, m_scratch, sizeof(m_scratch));
		Vif1Fifo::TearDown();
	}

private:
	u8 m_scratch[Ps2MemSize::Scratch];
};

class Vif1FifoBusyD2 : public Vif1FifoBusySpr, public ::testing::WithParamInterface<D2Wait>
{
};

// A store to a running D2 ends too while the GIF cannot take the DMA's data. It changes nothing, and the DMA goes on after
// the wait. If nothing is in the way, the DMA ends within the store, and the store counts.
TEST_P(Vif1FifoBusyD2, AStoreEndsWhileTheGifWaits)
{
	const D2Wait wait = GetParam();
	Begin(Vu1::MicroVu);
	EmuConfig.Gamefixes.DMABusyHack = true;

	// A chain of two packets of 24 quadwords, which is more than the GIF's FIFO holds.
	constexpr u32 kTagRefs = 4, kPath2 = 128, kSplit = 64;
	const bool refs = wait == D2Wait::StallAddress;
	const u32 first = refs ? 64 : 1, last = refs ? 1 : 25;
	Qw(0)[0] = TagLo(BuildGifPacket(first, 23, true), refs ? kTagRefs : kTagCnt);
	Qw(0)[1] = Addr(first);
	Qw(last)[0] = TagLo(BuildGifPacket(last + 1, 23, true), kTagEnd);

	if (wait == D2Wait::Mask)
		ASSERT_NO_FATAL_FAILURE(Store({kVifNop, kVifNop, kVifNop, kMaskPath3}));
	else if (wait == D2Wait::Path2)
	{
		BuildDirect(kPath2, 2 * kSplit);
		KickVifNormal(kPath2, kSplit);
		ASSERT_NO_FATAL_FAILURE(RunUntil([]() { return !Str(memRead32(D1_CHCR)); }));
	}
	else if (wait == D2Wait::Pause)
		memWrite32(GIF_CTRL, 8);
	else if (wait == D2Wait::StallAddress)
	{
		memWrite32(DMAC_CTRL, 1 | (STD_GIF << 6));
		memWrite32(DMAC_STADR, Addr(first));
	}
	else if (wait == D2Wait::Mfifo)
	{
		std::memcpy(eeMem->Scratch, Qw(0), 50 * 16);
		std::memset(Qw(0), 0, 50 * 16);
		memWrite32(DMAC_CTRL, 1 | (MFD_GIF << 2));
		memWrite32(DMAC_RBOR, Addr(0));
		memWrite32(DMAC_RBSR, 0xFF0);
		memWrite32(D8_MADR, Addr(0));
		memWrite32(D8_SADR, 0);
	}
	memWrite32(D2_TADR, Addr(0));
	memWrite32(D2_QWC, 0);
	memWrite32(D2_CHCR, 0x105); // chain, STR
	if (wait == D2Wait::Vif1)
		ASSERT_NO_FATAL_FAILURE(Store({kFlushA, kMaskPath3, kVifNop, kVifNop}));
	ASSERT_TRUE(Str(memRead32(D2_CHCR)));

	const u64 start = cpuRegs.cycle;
	ASSERT_NO_FATAL_FAILURE(Ends("the EE's store to D2_TADR", []() { memWrite32(D2_TADR, Addr(256)); }));
	EXPECT_EQ(cpuRegs.cycle, start) << "the store cost time";
	const bool ends = wait == D2Wait::None;
	EXPECT_EQ(Str(memRead32(D2_CHCR)), !ends);
	EXPECT_EQ(memRead32(D2_TADR) == Addr(256), ends);
	for (u32 i = 0; i < 1000; i++)
		Step();
	EXPECT_EQ(Str(memRead32(D2_CHCR)), !ends);
	EXPECT_EQ((memRead32(DMAC_STAT) & (1u << DMAC_GIF)) != 0, ends);

	if (wait == D2Wait::Mask || wait == D2Wait::Vif1)
		ASSERT_NO_FATAL_FAILURE(Store({kVifNop, kVifNop, kVifNop, kMaskPath3Off}));
	else if (wait == D2Wait::Path2)
		KickVifNormal(kPath2 + kSplit, kSplit + 2);
	else if (wait == D2Wait::Pause)
		memWrite32(GIF_CTRL, 0);
	else if (wait == D2Wait::StallAddress)
		memWrite32(DMAC_STADR, Addr(first + 24));
	else if (wait == D2Wait::Mfifo)
	{
		memWrite32(D8_QWC, 50);
		memWrite32(D8_CHCR, 0x100);
	}
	ASSERT_NO_FATAL_FAILURE(RunUntil([]() { return !Str(memRead32(D2_CHCR)) && gif_fifo.fifoSize == 0; }));
	EXPECT_NE(memRead32(DMAC_STAT) & (1u << DMAC_GIF), 0u);
	u32 sent = 0;
	for (const gif_test_hooks::GsPacket& p : m_packets)
		sent += p.path == GIF_PATH_3 ? p.size : 0;
	EXPECT_EQ(sent, 48u * 16);
}

std::string D2WaitName(const ::testing::TestParamInfo<D2Wait>& info)
{
	static constexpr const char* kNames[] = {"None", "Mask", "Path2", "Pause", "StallAddress", "Mfifo", "Vif1"};
	return kNames[static_cast<u32>(info.param)];
}

INSTANTIATE_TEST_SUITE_P(Waits, Vif1FifoBusyD2,
	::testing::Values(D2Wait::None, D2Wait::Mask, D2Wait::Path2, D2Wait::Pause, D2Wait::StallAddress, D2Wait::Mfifo, D2Wait::Vif1),
	D2WaitName);

// The same for the scratchpad's channels. They wait for nothing, but at an address without memory they never go on.
TEST_F(Vif1FifoBusySpr, AStoreToABusyScratchpadChannelEndsAtAnAddressWithoutMemory)
{
	constexpr u32 kNowhere = 0x13000000;
	struct Channel
	{
		const char* name;
		u32 chcr, madr, qwc;
	};
	for (const Channel& d : {Channel{"D8", D8_CHCR, D8_MADR, D8_QWC}, Channel{"D9", D9_CHCR, D9_MADR, D9_QWC}})
	{
		SCOPED_TRACE(d.name);
		Begin(Vu1::MicroVu);
		EmuConfig.Gamefixes.DMABusyHack = true;
		memWrite32(d.madr, kNowhere);
		memWrite32(d.qwc, 4);
		memWrite32(d.chcr, 0x100);
		ASSERT_TRUE(Str(memRead32(d.chcr)));
		ASSERT_NO_FATAL_FAILURE(Ends("the EE's store to QWC", [&d]() { memWrite32(d.qwc, 7); }));
		EXPECT_TRUE(Str(memRead32(d.chcr)));
		EXPECT_EQ(memRead32(d.qwc), 4u);
		EXPECT_EQ(memRead32(d.madr), kNowhere);
		memWrite32(d.chcr, 0);
	}
}

// A chain that has all it needs ends within the store, also over tags without data.
TEST_F(Vif1FifoBusySpr, AStoreToABusyScratchpadChannelEndsItsChain)
{
	for (const bool to : {false, true})
	{
		SCOPED_TRACE(to ? "to the scratchpad" : "from the scratchpad");
		Begin(Vu1::MicroVu);
		EmuConfig.Gamefixes.DMABusyHack = true;
		std::memset(eeMem->Scratch, 0, Ps2MemSize::Scratch);
		u32* const q = to ? Qw(0) : reinterpret_cast<u32*>(eeMem->Scratch);
		// Without data, without data, two quadwords, without data, one quadword.
		const u32 tags[][2] = {{0, 0}, {1, 0}, {2, 2}, {5, 0}, {6, 1}};
		for (u32 i = 0; i < 5; i++)
		{
			q[tags[i][0] * 4] = TagLo(tags[i][1], i == 4 ? kTagEnd : kTagCnt);
			q[tags[i][0] * 4 + 1] = to ? 0 : Addr(0x100 + tags[i][0]);
		}
		q[3 * 4] = 0x33;
		q[4 * 4] = 0x44;
		q[7 * 4] = 0x77;
		const u32 chcr = to ? D9_CHCR : D8_CHCR;
		const u32 qwc = to ? D9_QWC : D8_QWC;
		memWrite32(to ? D9_SADR : D8_SADR, 0);
		memWrite32(qwc, 0);
		if (to)
			memWrite32(D9_TADR, Addr(0));
		memWrite32(chcr, 0x104);
		ASSERT_TRUE(Str(memRead32(chcr)));
		ASSERT_NO_FATAL_FAILURE(Ends("the EE's store to QWC", [qwc]() { memWrite32(qwc, 7); }));
		EXPECT_FALSE(Str(memRead32(chcr)));
		EXPECT_EQ(memRead32(qwc), 7u);
		const u32* const at = to ? reinterpret_cast<const u32*>(eeMem->Scratch) : nullptr;
		EXPECT_EQ(to ? at[0] : Qw(0x102)[0], 0x33u);
		EXPECT_EQ(to ? at[4] : Qw(0x103)[0], 0x44u);
		EXPECT_EQ(to ? at[8] : Qw(0x106)[0], 0x77u);
	}
}

// With STAT.FDR set FQC counts what the GS sends, whatever the EE stored before.
TEST_F(Vif1Fifo, FqcCountsTheGsDataWhileTheDirectionIsReversed)
{
	Begin(Vu1::MicroVu);
	ASSERT_NO_FATAL_FAILURE(Store({kVifNop, kVifNop, kVifNop, MsCal(kWork)}));
	ASSERT_NO_FATAL_FAILURE(Store({kFlushE, VifMark(2), kVifNop, kVifNop}));
	vif1.GSLastDownloadSize = 5;
	memWrite32(VIF1_STAT, 1u << 23); // FDR
	EXPECT_EQ(Fqc(), 5u);
	ASSERT_NO_FATAL_FAILURE(RunUntil([]() { return memRead32(VIF1_MARK) == 2; }));
	EXPECT_EQ(Fqc(), 5u);
}

// What the FIFO holds is in a save state: the EE's hardware registers and VIF1's
// state are what a state keeps of it.
TEST_F(Vif1Fifo, ASaveStateKeepsWhatTheFifoHolds)
{
	Begin(Vu1::MicroVu);
	ASSERT_NO_FATAL_FAILURE(Store({kVifNop, kVifNop, kVifNop, MsCal(kWork)}));
	ASSERT_NO_FATAL_FAILURE(Store({Quad{VifMark(1), MsCal(kNext), VifItop(0x155), kVifNop}, Quad{VifMark(2), 0, 0, 0}}));
	const std::vector<u8> hw(eeHw, eeHw + Ps2MemSize::Hardware);
	const vifStruct vif = vif1;
	const cpuRegisters cpu = cpuRegs;
	std::memset(eeHw, 0, Ps2MemSize::Hardware);
	vif1Reset();
	std::memcpy(eeHw, hw.data(), hw.size());
	vif1 = vif;
	cpuRegs = cpu;
	EXPECT_EQ(Fqc(), 2u);
	ASSERT_NO_FATAL_FAILURE(RunUntilMark(2));
	EXPECT_EQ(memRead32(VIF1_ITOPS), 0x155u);
	EXPECT_EQ(Vi(3), 0x11u);
}

// ---------------------------------------------------------------------------
//  EE stores to the VIF0 FIFO while VIF0 waits for VU0
// ---------------------------------------------------------------------------

constexpr u32 kVu0Busy = 0x1, kVu0TStop = 0x4;
constexpr u32 kIBit = 0x80000000u;

// VIF0's FIFO holds 8 quadwords. VU0 has VU1's programs, run by the interpreter or by microVU.
class Vif0Fifo : public Vif1Fifo
{
protected:
	void SetUp() override
	{
		Vif1Fifo::SetUp();
		m_cpu_vu0 = CpuVU0;
		m_vif0 = vif0;
		m_vu0 = std::make_unique<u8[]>(sizeof(VURegs));
		std::memcpy(m_vu0.get(), &VU0, sizeof(VURegs));
		m_micro0 = std::make_unique<u8[]>(VU0_PROGSIZE);
		std::memcpy(m_micro0.get(), VU0.Micro, VU0_PROGSIZE);
	}

	void TearDown() override
	{
		CpuVU0 = m_cpu_vu0;
		vif0 = m_vif0;
		resetNewVif(0);
		std::memcpy(VU0.Micro, m_micro0.get(), VU0_PROGSIZE);
		std::memcpy(&VU0, m_vu0.get(), sizeof(VURegs));
		RecompilerTestEnvironment::ResetVuBlockCache(0);
		Vif1Fifo::TearDown();
	}

	void BeginVu0(bool interpreter)
	{
		Begin(Vu1::Interpreter);
		vif0Reset();
		std::memset(&vif0ch, 0, sizeof(DMACh));
		CpuVU0 = interpreter ? static_cast<BaseVUmicroCPU*>(&CpuIntVU0) : &CpuMicroVU0;
		std::memcpy(VU0.Micro, VU1.Micro, VU0_PROGSIZE);
		std::memset(VU0.VI, 0, sizeof(VU0.VI));
		RecompilerTestEnvironment::ResetVuBlockCache(0);
	}

	static void Store0(const std::vector<Quad>& qws) { Store(qws, VIF0_FIFO); }
	// VU0 is in kWork.
	static void StartWork()
	{
		ASSERT_NO_FATAL_FAILURE(Store0({{kVifNop, kVifNop, kVifNop, MsCal(kWork)}}));
		ASSERT_NE(VpuStat() & kVu0Busy, 0u) << "VU0 is not running";
	}
	static u32 Fqc0() { return (memRead32(VIF0_STAT) >> kVifStatFqcShift) & 0xF; }
	static void Kick0(bool chain, u32 first_qw, u32 qwc)
	{
		memWrite32(chain ? D0_TADR : D0_MADR, Addr(first_qw));
		memWrite32(D0_QWC, qwc);
		memWrite32(D0_CHCR, chain ? 0x145 : 0x101);
	}
	static void Steps(u32 n)
	{
		for (u32 i = 0; i < n; i++)
			Step();
	}
	static void RunUntilMark0(u32 mark)
	{
		RunUntil([mark]() { return memRead32(VIF0_MARK) == mark && Fqc0() == 0 && !(VpuStat() & kVu0Busy); });
	}

private:
	BaseVUmicroCPU* m_cpu_vu0 = nullptr;
	vifStruct m_vif0{};
	std::unique_ptr<u8[]> m_vu0, m_micro0;
};

// Every command that waits for VU0, stored while VU0 runs a program. The store ends, VIF0 waits with the quadwords in
// the FIFO, and when the program is over the command and all that follows it run in order.
TEST_F(Vif0Fifo, CommandsWaitForVu0InTheFifo)
{
	const u32 nop = vu::NopPair().upper;
	const Quad patch = {0x81234567u, nop, 0x89ABCDEFu, nop};
	const u32 mpg = Mpg(2, kPatch);
	for (const bool interpreter : {true, false})
	for (const u32 command : {MsCal(kNext), MsCalf(kNext), kMsCnt, kFlushE, mpg})
	{
		SCOPED_TRACE(testing::Message() << (interpreter ? "interpreter, " : "microVU, ") << std::hex << command);
		BeginVu0(interpreter);
		const bool starts_next = command != kFlushE && command != mpg;
		ASSERT_NO_FATAL_FAILURE(StartWork());
		ASSERT_NO_FATAL_FAILURE(Store0({
			command == mpg ? Quad{VifMark(1), command, patch[0], patch[1]} : Quad{VifMark(1), command, VifItop(0x55), kVifNop},
			command == mpg ? Quad{patch[2], patch[3], VifMark(2), kVifNop} : Quad{kVifNop, kVifNop, VifMark(2), kVifNop},
			Quad{VifMark(3), kVifNop, kVifNop, kVifNop},
		}));
		EXPECT_EQ(memRead32(VIF0_MARK), 1u) << "VIF0 went past a command that waits";
		EXPECT_EQ(memRead32(VIF0_STAT) & kVifStatVew, kVifStatVew);
		EXPECT_EQ(Fqc0(), 3u);

		ASSERT_NO_FATAL_FAILURE(RunUntil([]() { return memRead32(VIF0_MARK) != 1; }));
		EXPECT_EQ(VU0.VI[2].UL, 1u) << "VIF0 went on while VU0 ran";
		ASSERT_NO_FATAL_FAILURE(RunUntilMark0(3));
		EXPECT_EQ(memRead32(VIF0_STAT) & kVifStatVew, 0u);
		EXPECT_EQ(VU0.VI[2].UL, 1u) << "runs of the first program";
		EXPECT_EQ(VU0.VI[3].UL, starts_next ? 0x11u : 0u) << "the second program";
		if (command == mpg)
			EXPECT_EQ(std::memcmp(VU0.Micro + kPatch * 8, patch.data(), 16), 0) << "the MPG's data";
		else
			EXPECT_EQ(memRead32(VIF0_ITOPS), 0x55u) << "the command after it";
	}
}

// MSCALF on VIF0 waits for the GIF too.
TEST_F(Vif0Fifo, MscalfWaitsForTheGifInTheFifo)
{
	for (const bool interpreter : {true, false})
	{
		SCOPED_TRACE(interpreter ? "interpreter" : "microVU");
		BeginVu0(interpreter);
		KickGifNormal(0, BuildGifPacket(0, 2048, true));
		ASSERT_NO_FATAL_FAILURE(RunUntil([]() { return (memRead32(GIF_STAT) & (3u << 10)) == (3u << 10); }));
		ASSERT_NO_FATAL_FAILURE(Store({kVifNop, kVifNop, kVifNop, MsCal(kKick)})); // VU1 kicks a packet, which waits
		ASSERT_NO_FATAL_FAILURE(RunUntil([]() { return !(VpuStat() & kVu1Busy); }));
		ASSERT_NO_FATAL_FAILURE(Store0({{VifMark(1), MsCalf(kNext), VifMark(2), kVifNop}}));
		EXPECT_EQ(memRead32(VIF0_MARK), 1u) << "VIF0 went past a command that waits";
		EXPECT_EQ(Fqc0(), 1u);
		ASSERT_NO_FATAL_FAILURE(RunUntilMark0(2));
		EXPECT_EQ(VU0.VI[3].UL, 0x10u);
		ASSERT_NO_FATAL_FAILURE(RunUntil([]() { return !Str(memRead32(D2_CHCR)); }));
	}
}

// The EE stores more than the FIFO holds: a microprogram of 256 pairs behind a FLUSHE. The stores past the 8th wait for
// VU0, so the EE's clock gets to the end of the program, and nothing is lost.
TEST_F(Vif0Fifo, StoresToAFullFifoWaitAndLoseNothing)
{
	constexpr u32 kPairs = 256, kAt = 128;
	std::vector<Quad> stores = {{VifMark(1), kFlushE, kVifNop, Mpg(kPairs, kAt)}};
	for (u32 i = 0; i < kPairs; i += 2)
		stores.push_back({0x80000000u | i, vu::NopPair().upper, 0x80000001u | i, vu::NopPair().upper});
	stores.push_back({VifMark(2), kVifNop, kVifNop, kVifNop});
	for (const bool interpreter : {true, false})
	{
		SCOPED_TRACE(interpreter ? "interpreter" : "microVU");
		BeginVu0(interpreter);
		ASSERT_NO_FATAL_FAILURE(StartWork());
		const u64 start = cpuRegs.cycle;
		ASSERT_NO_FATAL_FAILURE(Store0(std::vector<Quad>(stores.begin(), stores.begin() + 8)));
		EXPECT_EQ(cpuRegs.cycle, start) << "a store waited though the FIFO had room";
		EXPECT_EQ(Fqc0(), 8u);
		ASSERT_NO_FATAL_FAILURE(Store0({stores[8]}));
		EXPECT_GT(cpuRegs.cycle, start) << "the store did not wait for room";
		EXPECT_EQ(Fqc0(), 8u);
		ASSERT_NO_FATAL_FAILURE(Store0(std::vector<Quad>(stores.begin() + 9, stores.end())));
		EXPECT_GE(cpuRegs.cycle, start + 2000) << "the stores did not wait though the FIFO was full";
		ASSERT_NO_FATAL_FAILURE(RunUntilMark0(2));
		EXPECT_EQ(std::memcmp(VU0.Micro + kAt * 8, &stores[1], kPairs * 8), 0) << "the microprogram";
		EXPECT_EQ(VU0.VI[2].UL, 1u) << "runs of the program";
	}
}

// A T bit stops VU0 until the EE restarts it, which the EE can do because its store has ended. Instant DMA does not make
// the event test run for ever.
TEST_F(Vif0Fifo, AStoppedVu0DoesNotHoldTheEe)
{
	for (const bool interpreter : {true, false})
	for (const bool instant_dma : {false, true})
	{
		SCOPED_TRACE(testing::Message() << (interpreter ? "interpreter" : "microVU") << (instant_dma ? ", instant DMA" : ""));
		BeginVu0(interpreter);
		EmuConfig.Gamefixes.InstantDMAHack = instant_dma;
		VU0.VI[REG_FBRST].UL = 0x8; // a T bit stops VU0
		ASSERT_NO_FATAL_FAILURE(Store0({{kVifNop, kVifNop, kVifNop, MsCal(kStop)}}));
		ASSERT_NO_FATAL_FAILURE(RunUntil([]() { return (VpuStat() & kVu0TStop) != 0; }));
		ASSERT_NO_FATAL_FAILURE(Store0({{VifMark(1), MsCal(kNext), VifMark(2), kVifNop}}));
		ASSERT_NO_FATAL_FAILURE(Ends("the event test", []() { Steps(5000); }));
		EXPECT_EQ(memRead32(VIF0_MARK), 1u) << "VIF0 went on though VU0 is stopped";
		EXPECT_EQ(Fqc0(), 1u);
		vu0ResetRegs(); // the EE writes RS0 to VU0's FBRST
		ASSERT_NO_FATAL_FAILURE(RunUntilMark0(2));
		EXPECT_EQ(VU0.VI[3].UL, 0x10u);
	}
}

// A store does not move D0's registers, and a DMA started while the FIFO holds data comes after that data.
TEST_F(Vif0Fifo, ADmaComesAfterWhatTheFifoHolds)
{
	for (const bool interpreter : {true, false})
	for (const bool chain : {false, true})
	{
		SCOPED_TRACE(testing::Message() << (interpreter ? "interpreter" : "microVU") << (chain ? ", chain" : ", normal"));
		BeginVu0(interpreter);
		u32* const q = Qw(0);
		q[0] = TagLo(1, kTagEnd);
		q[2] = VifMark(3); // the tag's upper words go to VIF0 in chain mode only
		q[4] = VifMark(4);
		memWrite32(D0_MADR, Addr(8));
		memWrite32(D0_QWC, 3);
		ASSERT_NO_FATAL_FAILURE(StartWork());
		ASSERT_NO_FATAL_FAILURE(Store0({
			Quad{VifMark(1), MsCal(kNext), VifMark(2), kVifNop},
			Quad{kVifNop, kVifNop, kVifNop, VifItop(0x55)},
		}));
		EXPECT_EQ(memRead32(D0_MADR), Addr(8));
		EXPECT_EQ(memRead32(D0_QWC), 3u);
		Kick0(chain, chain ? 0 : 1, chain ? 0 : 1);
		std::vector<u32> marks;
		ASSERT_NO_FATAL_FAILURE(RunUntil([&marks]() {
			marks.push_back(memRead32(VIF0_MARK));
			return !Str(memRead32(D0_CHCR)) && !(VpuStat() & kVu0Busy);
		}));
		EXPECT_EQ(marks.front(), 1u);
		EXPECT_EQ(marks.back(), 4u);
		EXPECT_TRUE(std::is_sorted(marks.begin(), marks.end()));
		EXPECT_EQ(memRead32(VIF0_ITOPS), 0x55u) << "the last word the FIFO held";
		EXPECT_EQ(VU0.VI[3].UL, 0x11u);
		EXPECT_EQ(Fqc0(), 0u);
		EXPECT_EQ(memRead32(D0_QWC), 0u);
		EXPECT_EQ(memRead32(D0_MADR), Addr(2));
		EXPECT_EQ(memRead32(DMAC_STAT) & 1u, 1u) << "the transfer's end";
	}
}

// While D0 is on FQC still counts what waits in the FIFO, though a chain starts with QWC 0. VIF0 waits for VU0, or the EE
// has stopped it, or a command with the i bit does so in front of the last two quadwords.
TEST_F(Vif0Fifo, FqcCountsWhatWaitsWhileD0IsOn)
{
	enum class Case { Waits, Stopped, Interrupt };
	for (const bool interpreter : {true, false})
	for (const bool chain : {false, true})
	for (const Case c : {Case::Waits, Case::Stopped, Case::Interrupt})
	{
		SCOPED_TRACE(testing::Message() << (interpreter ? "interpreter" : "microVU") << (chain ? ", chain" : ", normal")
										<< ", case " << static_cast<int>(c));
		BeginVu0(interpreter);
		u32* const q = Qw(0);
		q[0] = TagLo(1, kTagEnd);
		q[4] = VifMark(3);
		ASSERT_NO_FATAL_FAILURE(StartWork());
		ASSERT_NO_FATAL_FAILURE(Store0({
			Quad{kFlushE, kVifNop, kVifNop, c == Case::Interrupt ? kIBit | kVifNop : kVifNop},
			Quad{VifMark(1), kVifNop, kVifNop, kVifNop},
			Quad{VifMark(2), kVifNop, kVifNop, kVifNop},
		}));
		if (c == Case::Stopped)
			memWrite32(VIF0_FBRST, 4);
		EXPECT_EQ(Fqc0(), 3u);
		Kick0(chain, chain ? 0 : 1, chain ? 0 : 1);
		u32 lowest = 8;
		for (u32 i = 0; i < 20000 && memRead32(VIF0_MARK) == 0; i++)
		{
			lowest = std::min(lowest, Fqc0());
			Step();
		}
		EXPECT_GE(lowest, c == Case::Interrupt ? 2u : 3u);
		EXPECT_EQ(memRead32(VIF0_MARK) == 0, c != Case::Waits);
		if (c != Case::Waits)
			memWrite32(VIF0_FBRST, 8);
		ASSERT_NO_FATAL_FAILURE(RunUntil([]() { return !Str(memRead32(D0_CHCR)); }));
		EXPECT_EQ(memRead32(VIF0_MARK), 3u);
		EXPECT_EQ(Fqc0(), 0u);
	}
}

// A command with the i bit stops VIF0 in the middle of what the FIFO holds, with a DMA on. After FBRST.STC the rest of
// the FIFO comes, with the DMA's data after it, or alone if the EE has turned D0 off. MARK interrupts and does not stop
// VIF0.
TEST_F(Vif0Fifo, AnInterruptInTheFifoKeepsWhatFollowsIt)
{
	enum class Case { Itop, Mark, DmaOff };
	for (const bool interpreter : {true, false})
	for (const Case c : {Case::Itop, Case::Mark, Case::DmaOff})
	{
		SCOPED_TRACE(testing::Message() << (interpreter ? "interpreter" : "microVU") << ", case " << static_cast<int>(c));
		BeginVu0(interpreter);
		Qw(1)[0] = VifMark(4);
		ASSERT_NO_FATAL_FAILURE(StartWork());
		ASSERT_NO_FATAL_FAILURE(Store0({
			Quad{VifMark(1), kFlushE, VifItop(0x55), kIBit | (c == Case::Mark ? VifMark(2) : VifItop(0xAA))},
			Quad{VifMark(3), kVifNop, kVifNop, VifItop(0xC3)},
		}));
		Kick0(false, 1, 1);
		std::vector<u32> marks;
		const auto watch = [&marks]() {
			marks.push_back(memRead32(VIF0_MARK));
			return (memRead32(INTC_STAT) & (1u << INTC_VIF0)) != 0;
		};
		ASSERT_NO_FATAL_FAILURE(RunUntil(watch));
		if (c != Case::Mark)
		{
			if (c == Case::DmaOff)
				memWrite32(D0_CHCR, 0x001); // STR off
			Steps(1000);
			EXPECT_EQ(memRead32(VIF0_ITOPS), 0xAAu);
			EXPECT_EQ(memRead32(VIF0_MARK), 1u) << "VIF0 went on though it is stopped";
			EXPECT_EQ(Fqc0(), 1u);
			memWrite32(VIF0_FBRST, 8);
		}
		ASSERT_NO_FATAL_FAILURE(RunUntil([&watch]() { return watch(), !Str(memRead32(D0_CHCR)) && Fqc0() == 0; }));
		EXPECT_EQ(memRead32(VIF0_MARK), c == Case::DmaOff ? 3u : 4u);
		EXPECT_TRUE(std::is_sorted(marks.begin(), marks.end())) << "the DMA's data came before the FIFO's";
		EXPECT_EQ(memRead32(VIF0_ITOPS), 0xC3u) << "the last word the FIFO held";
	}
}

// FBRST.RST empties the FIFO. FBRST.STP keeps what it holds until FBRST.STC.
TEST_F(Vif0Fifo, ResetEmptiesTheFifoAndStopKeepsIt)
{
	for (const bool interpreter : {true, false})
	for (const bool reset : {true, false})
	{
		SCOPED_TRACE(testing::Message() << (interpreter ? "interpreter" : "microVU") << (reset ? ", reset" : ", stop"));
		BeginVu0(interpreter);
		ASSERT_NO_FATAL_FAILURE(StartWork());
		ASSERT_NO_FATAL_FAILURE(Store0({Quad{VifMark(1), kFlushE, kVifNop, kVifNop}, Quad{MsCal(kNext), VifMark(2), kVifNop, kVifNop}}));
		memWrite32(VIF0_FBRST, reset ? 1 : 4);
		Steps(20000);
		EXPECT_EQ(memRead32(VIF0_MARK), 1u);
		EXPECT_EQ(VU0.VI[2].UL, 1u);
		EXPECT_EQ(VU0.VI[3].UL, 0u);
		EXPECT_EQ(Fqc0(), reset ? 0u : 2u);
		if (reset)
			ASSERT_NO_FATAL_FAILURE(Store0({{kVifNop, MsCal(kNext), VifMark(2), kVifNop}}));
		else
			memWrite32(VIF0_FBRST, 8);
		ASSERT_NO_FATAL_FAILURE(RunUntilMark0(2));
		EXPECT_EQ(VU0.VI[3].UL, 0x11u);
	}
}

// VIF0 takes what its FIFO holds without the DMAC. A DMA started meanwhile waits for the DMAC.
TEST_F(Vif0Fifo, TheFifoGoesOnWithTheDmacOff)
{
	for (const bool interpreter : {true, false})
	for (const bool dma : {false, true})
	{
		SCOPED_TRACE(testing::Message() << (interpreter ? "interpreter" : "microVU") << (dma ? ", D0 is started" : ""));
		BeginVu0(interpreter);
		Qw(1)[0] = VifMark(9);
		memWrite32(DMAC_CTRL, 0);
		ASSERT_NO_FATAL_FAILURE(StartWork());
		ASSERT_NO_FATAL_FAILURE(Store0({{VifMark(1), MsCal(kNext), VifItop(0x55), VifMark(2)}}));
		if (dma)
			Kick0(false, 1, 1);
		else
			ASSERT_NO_FATAL_FAILURE(RunUntilMark0(2));
		Steps(10000);
		EXPECT_NE(memRead32(VIF0_MARK), 9u) << "D0 sent its data";
		memWrite32(DMAC_CTRL, 1);
		ASSERT_NO_FATAL_FAILURE(RunUntilMark0(dma ? 9 : 2));
		EXPECT_EQ(memRead32(VIF0_ITOPS), 0x55u);
		EXPECT_EQ(VU0.VI[3].UL, 0x11u);
	}
}

// With the DMA busy fix a store to a register of a running D0 ends too while VIF0 waits, with data in the FIFO or
// without. It changes nothing, and the DMA goes on after the wait.
TEST_F(Vif0Fifo, AStoreToABusyD0EndsWhileVif0Waits)
{
	for (const bool interpreter : {true, false})
	for (const bool fifo : {false, true})
	for (const bool stopped : {false, true})
	{
		SCOPED_TRACE(testing::Message() << (interpreter ? "interpreter" : "microVU") << (fifo ? ", FIFO" : "") << (stopped ? ", VU0 is stopped" : ""));
		BeginVu0(interpreter);
		EmuConfig.Gamefixes.DMABusyHack = true;
		VU0.VI[REG_FBRST].UL = 0x8; // a T bit stops VU0
		u32* const q = Qw(0);
		q[0] = TagLo(1, kTagEnd);
		q[4] = kFlushE;
		q[5] = MsCal(kNext);
		q[6] = VifMark(3);
		ASSERT_NO_FATAL_FAILURE(Store0({{kVifNop, kVifNop, kVifNop, MsCal(stopped ? kStop : kWork)}}));
		if (stopped)
			ASSERT_NO_FATAL_FAILURE(RunUntil([]() { return (VpuStat() & kVu0TStop) != 0; }));
		if (fifo)
			ASSERT_NO_FATAL_FAILURE(Store0({{kFlushE, VifItop(0x55), kVifNop, kVifNop}}));
		Kick0(true, 0, 0);
		ASSERT_NO_FATAL_FAILURE(Ends("the EE's store to D0_TADR", []() { memWrite32(D0_TADR, Addr(32)); }));
		EXPECT_TRUE(Str(memRead32(D0_CHCR)));
		EXPECT_EQ(memRead32(D0_TADR), Addr(0));
		if (stopped)
			vu0ResetRegs(); // the EE writes RS0 to VU0's FBRST
		ASSERT_NO_FATAL_FAILURE(RunUntil([]() { return !Str(memRead32(D0_CHCR)); }));
		ASSERT_NO_FATAL_FAILURE(RunUntilMark0(3));
		EXPECT_EQ(memRead32(VIF0_ITOPS), fifo ? 0x55u : 0u);
		EXPECT_EQ(VU0.VI[3].UL, stopped ? 0x10u : 0x11u);
	}
}

} // namespace
