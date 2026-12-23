// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// VIF1 UNPACK swept over format, data position in its 64-bit unit, mode, mask,
// CL/WL (skipping and filling), NUM, unsigned flag, and the data ending the
// DMA transfer or not, driven through VIF1transfer as a DMA would. The unpack
// dynarec (MTVU off and on) and the C unpacker are each compared with an oracle
// that applies the console's rules (vif_console_tests.cpp holds the captured
// cases they come from):
//
//  - S writes x to all lanes; V2 (x, y, x, w), w = y when y lies in x's 64-bit
//    unit of the stream, else 0; V3's W is the next component-sized field when
//    it lies in the 64-bit unit of the element's last byte, else 0; V4-5
//    decodes RGBA5551.
//  - A filling write holds (a, b, a, b) from the next, unconsumed element, b
//    zeroed when it starts the next 64-bit unit; S (a, a, a, a); V4-5 decoded.
//    When that element would begin past the end of the transfer, the fill reads
//    as if it began 2 components (V2, V4), 1 (V3, S) or 2 bytes (V4-5) before
//    the end of the data; padding in the data's last word is read as data.
//  - Modes: 1 adds the row, 2 adds and sets it, 3 sets it; V4-5 never adds and
//    in modes 2 and 3 sets it. Row/column lanes write the register and leave
//    the row; a protected lane writes nothing and in mode 3 sets its row. MASK
//    applies only with the m bit. The column for write cycles past 3 is C3.
//
// A second sweep, on both VIFs, is about where the vectors land: an unpack that
// reaches the end of VU data memory goes on at its start.

#include "harness/RecompilerTestEnvironment.h"

#include "Common.h"
#include "Hw.h"
#include "MTVU.h"
#include "VUmicro.h"
#include "Vif.h"
#include "Vif_Dma.h"
#include "Vif_Dynarec.h"
#include "Vif_Unpack.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>
#include <gtest/gtest.h>

namespace {

using Quad = std::array<u32, 4>;

constexpr u32 kSentinel = 0xDEADBEEFu;
constexpr u32 kDestQw = 0x100;
constexpr u32 kQws = 32; // compared from kDestQw
constexpr u8 kPad = 0x5C;
constexpr std::array<u32, 4> kRow = {0x10000001u, 0x20000002u, 0x30000003u, 0x40000004u};
constexpr std::array<u32, 4> kCol = {0xC1000001u, 0xC1000002u, 0xC1000003u, 0xC1000004u};

u32 Sx(u32 v, u32 bits, bool usn)
{
	v &= (bits == 32) ? 0xFFFFFFFFu : ((1u << bits) - 1);
	if (!usn && bits < 32 && (v & (1u << (bits - 1))))
		v |= ~((1u << bits) - 1);
	return v;
}

// The console's rules over one transfer of `words` (stream byte 0 at the start of
// a quadword).
struct Oracle
{
	std::vector<u8> bytes;
	Quad row = kRow, col = kCol;
	u32 cl = 1, wl = 1, mode = 0, mask = 0;
	std::array<Quad, 1024> mem;

	explicit Oracle(const std::vector<u32>& words)
	{
		bytes.resize(words.size() * 4);
		std::memcpy(bytes.data(), words.data(), bytes.size());
		for (Quad& q : mem)
			q = {kSentinel, kSentinel, kSentinel, kSentinel};
	}

	u32 Rd(u32 at, u32 size, bool usn) const
	{
		EXPECT_LE(at + size, bytes.size()) << "the oracle read past the transfer";
		u32 v = 0;
		for (u32 i = 0; i < size && at + i < bytes.size(); i++)
			v |= static_cast<u32>(bytes[at + i]) << (8 * i);
		return Sx(v, size * 8, usn);
	}

	Quad Element(u32 b, u32 vn, u32 vl, bool usn) const
	{
		if (vl == 3)
		{
			const u32 d = Rd(b, 2, true);
			return {(d & 0x1f) << 3, ((d >> 5) & 0x1f) << 3, ((d >> 10) & 0x1f) << 3, ((d >> 15) & 1) << 7};
		}
		const u32 cs = 4 >> vl;
		auto c = [&](u32 k) { return Rd(b + k * cs, cs, usn); };
		switch (vn)
		{
			case 0: return {c(0), c(0), c(0), c(0)};
			case 1: return {c(0), c(1), c(0), (b / 8 == (b + cs) / 8) ? c(1) : 0u};
			case 2:
			{
				const u32 next = b + 3 * cs;
				return {c(0), c(1), c(2), (next / 8 == (next - 1) / 8) ? c(3) : 0u};
			}
			default: return {c(0), c(1), c(2), c(3)};
		}
	}

	Quad Fill(u32 b, u32 vn, u32 vl, bool usn) const
	{
		const u32 cs = (vl == 3) ? 2 : 4 >> vl;
		if (b >= bytes.size()) // past the end of the transfer: read back from the end of the data
			b -= (vl == 3) ? 2 : (vn & 1) ? 2 * cs : cs;
		if (vl == 3)
			return Element(b, vn, vl, usn);
		const u32 a = Rd(b, cs, usn);
		if (vn == 0)
			return {a, a, a, a};
		const u32 bb = (b / 8 == (b + cs) / 8 && b + cs < bytes.size()) ? Rd(b + cs, cs, usn) : 0u;
		return {a, bb, a, bb};
	}

	void Write(u32 qw, const Quad& v, u32 cyc, bool m, bool v45)
	{
		const u32 c3 = std::min(cyc, 3u);
		Quad& d = mem[qw & 0x3ff];
		for (u32 l = 0; l < 4; l++)
		{
			const u32 t = m ? (mask >> (c3 * 8 + 2 * l)) & 3 : 0;
			if (t == 0)
			{
				if (v45)
				{
					if (mode >= 2)
						row[l] = v[l];
					d[l] = v[l];
				}
				else if (mode == 1)
					d[l] = v[l] + row[l];
				else if (mode == 2)
					d[l] = row[l] = row[l] + v[l];
				else if (mode == 3)
					d[l] = row[l] = v[l];
				else
					d[l] = v[l];
			}
			else if (t == 1)
				d[l] = row[l];
			else if (t == 2)
				d[l] = col[c3];
			else if (mode == 3)
				row[l] = v[l];
		}
	}

	void Run()
	{
		const u32 n = static_cast<u32>(bytes.size() / 4);
		auto word = [&](u32 i) { u32 w; std::memcpy(&w, &bytes[i * 4], 4); return w; };
		for (u32 i = 0; i < n;)
		{
			const u32 code = word(i);
			const u32 cmd = (code >> 24) & 0x7f;
			if (cmd == 0x01) { cl = code & 0xff; wl = (code >> 8) & 0xff; i++; }
			else if (cmd == 0x05) { mode = code & 3; i++; }
			else if (cmd == 0x20) { mask = word(i + 1); i += 2; }
			else if (cmd == 0x30) { for (u32 k = 0; k < 4; k++) row[k] = word(i + 1 + k); i += 5; }
			else if (cmd == 0x31) { for (u32 k = 0; k < 4; k++) col[k] = word(i + 1 + k); i += 5; }
			else if (cmd >= 0x60) i = Unpack(i, code);
			else i++;
		}
	}

	u32 Unpack(u32 i, u32 code)
	{
		const u32 cmd = (code >> 24) & 0x7f;
		const bool m = (cmd >> 4) & 1;
		const u32 vn = (cmd >> 2) & 3, vl = cmd & 3;
		const u32 num = ((code >> 16) & 0xff) ? ((code >> 16) & 0xff) : 256;
		const u32 addr = code & 0x3ff;
		const bool usn = (code >> 14) & 1;
		const u32 w = wl ? wl : 256;
		const u32 es = (vl == 3) ? 2 : (4 >> vl) * (vn + 1);
		const bool v45 = vl == 3;
		u32 b = 4 * (i + 1);
		u32 n;
		if (cl < w)
		{
			for (u32 k = 0; k < num; k++)
			{
				const u32 cyc = k % w;
				if (cyc < cl)
				{
					Write(addr + k, Element(b, vn, vl, usn), cyc, m, v45);
					b += es;
				}
				else
					Write(addr + k, Fill(b, vn, vl, usn), cyc, m, v45);
			}
			n = cl * (num / w) + std::min(num % w, cl);
		}
		else
		{
			for (u32 k = 0; k < num; k++)
			{
				const u32 cyc = k % w;
				Write(addr + (k / w) * cl + cyc, Element(b, vn, vl, usn), cyc, m, v45);
				b += es;
			}
			n = num;
		}
		return i + 1 + (n * es + 3) / 4;
	}
};

constexpr u32 StCycl(u32 cl, u32 wl) { return 0x01000000u | (wl << 8) | cl; }
constexpr u32 StMod(u32 mode) { return 0x05000000u | mode; }

struct SweepCase
{
	u32 upk, vn_vl_m;
	u32 mode, mask, cl, wl, num, usn;
	bool m, end, odd;
};

// One transfer: setup codes, NOPs so the data starts at an even or odd word (or,
// when the data ends the transfer, so it ends on a quadword boundary), the UNPACK
// code, the data with its last word padded with kPad, and, when the transfer goes
// on, recognisable words after it.
std::vector<u32> BuildTransfer(const SweepCase& c)
{
	std::vector<u32> w = {StCycl(c.cl, c.wl), StMod(c.mode), 0x20000000u, c.mask,
		0x30000000u, kRow[0], kRow[1], kRow[2], kRow[3], 0x31000000u, kCol[0], kCol[1], kCol[2], kCol[3]};
	const u32 vn = (c.upk >> 2) & 3, vl = c.upk & 3;
	const u32 es = (vl == 3) ? 2 : (4 >> vl) * (vn + 1);
	const u32 n = (c.cl < c.wl) ? c.cl * (c.num / c.wl) + std::min(c.num % c.wl, c.cl) : c.num;
	const u32 data_words = (n * es + 3) / 4;
	if (c.end)
	{
		while ((w.size() + 1 + data_words) % 4)
			w.push_back(0);
	}
	else
	{
		while ((w.size() + 1) % 2 != (c.odd ? 1u : 0u))
			w.push_back(0);
	}
	w.push_back(0x60000000u | ((c.m ? 1u : 0u) << 28) | (c.upk << 24) | ((c.num & 0xff) << 16) | (c.usn << 14) | kDestQw);
	std::vector<u8> data(data_words * 4, kPad);
	for (u32 k = 0; k < n * es; k++)
		data[k] = static_cast<u8>((k * 37 + c.upk * 11 + c.num) ^ 0x8C);
	for (u32 k = 0; k < data_words; k++)
	{
		u32 v;
		std::memcpy(&v, &data[k * 4], 4);
		w.push_back(v);
	}
	if (!c.end)
	{
		for (u32 k = 0; k < 2; k++)
			w.push_back(0x00005670u + k); // NOP with an immediate
		while (w.size() % 4)
			w.push_back(0);
	}
	return w;
}

class VifUnpackSweep : public ::testing::Test
{
protected:
	void SetUp() override
	{
		ASSERT_TRUE(recompiler_tests::RecompilerTestEnvironment::IsReady());
		vu1Thread.WaitVU();
		m_vu_thread = EmuConfig.Speedhacks.vuThread;
		m_rec_vu1 = EmuConfig.Cpu.Recompiler.EnableVU1;
		m_vif1_cycles = g_vif1Cycles;
		m_vif1 = vif1;
		std::memcpy(&m_vif1_regs, &vif1Regs, sizeof(VIFregisters));
		m_mem1 = std::make_unique<u8[]>(VU1_MEMSIZE);
		std::memcpy(m_mem1.get(), VU1.Mem, VU1_MEMSIZE);
		m_vif0_cycles = g_vif0Cycles;
		m_vif0 = vif0;
		std::memcpy(&m_vif0_regs, &vif0Regs, sizeof(VIFregisters));
		m_vu_mem[0] = VU0.Mem;
		m_vu_mem[1] = VU1.Mem;
	}

	void TearDown() override
	{
		vu1Thread.WaitVU();
		VU0.Mem = m_vu_mem[0];
		VU1.Mem = m_vu_mem[1];
		g_vif0Cycles = m_vif0_cycles;
		vif0 = m_vif0;
		std::memcpy(&vif0Regs, &m_vif0_regs, sizeof(VIFregisters));
		resetNewVif(0);
		g_vif_test_c_unpack = false;
		EmuConfig.Speedhacks.vuThread = m_vu_thread;
		EmuConfig.Cpu.Recompiler.EnableVU1 = m_rec_vu1;
		vu1Thread.Reset();
		g_vif1Cycles = m_vif1_cycles;
		vif1 = m_vif1;
		std::memcpy(&vif1Regs, &m_vif1_regs, sizeof(VIFregisters));
		std::memcpy(VU1.Mem, m_mem1.get(), VU1_MEMSIZE);
		resetNewVif(1);
	}

	// Runs one case in one arm; returns the first difference from the oracle, or "".
	static std::string Run(const SweepCase& c, const std::vector<u32>& words, const Oracle& o, bool mtvu, bool c_unpack)
	{
		vu1Thread.WaitVU();
		EmuConfig.Cpu.Recompiler.EnableVU1 = true;
		EmuConfig.Speedhacks.vuThread = mtvu;
		vu1Thread.Reset();
		vif1Reset();
		for (u32 i = kDestQw * 4; i < (kDestQw + kQws) * 4; i++)
			reinterpret_cast<u32*>(VU1.Mem)[i] = kSentinel;
		g_vif_test_c_unpack = c_unpack;
		std::vector<u32> buf = words;
		buf.resize(buf.size() + 8, 0xAAAA0000u); // memory after the transfer, not part of it
		const bool ok = VIF1transfer(buf.data(), static_cast<int>(words.size()), true);
		vu1Thread.WaitVU();
		g_vif_test_c_unpack = false;
		if (!ok || vif1.cmd != 0)
			return "the transfer did not complete the UNPACK";
		char line[160];
		for (u32 k = 0; k < kQws; k++)
		{
			Quad got;
			std::memcpy(got.data(), VU1.Mem + (kDestQw + k) * 16, 16);
			const Quad& want = o.mem[kDestQw + k];
			for (u32 l = 0; l < 4; l++)
			{
				if (got[l] != want[l])
				{
					std::snprintf(line, sizeof(line), "qw %03X.%c got %08X oracle %08X", kDestQw + k, "xyzw"[l], got[l], want[l]);
					return line;
				}
			}
		}
		for (u32 l = 0; l < 4; l++)
		{
			const u32 r = vifRead32<1>(VIF1_ROW0 + l * 0x10);
			if (r != o.row[l])
			{
				std::snprintf(line, sizeof(line), "R%u got %08X oracle %08X", l, r, o.row[l]);
				return line;
			}
		}
		return {};
	}

	bool m_vu_thread = false;
	bool m_rec_vu1 = false;
	u32 m_vif1_cycles = 0;
	vifStruct m_vif1{};
	VIFregisters m_vif1_regs{};
	std::unique_ptr<u8[]> m_mem1;
	u32 m_vif0_cycles = 0;
	vifStruct m_vif0{};
	VIFregisters m_vif0_regs{};
	u8* m_vu_mem[2] = {};
};

TEST_F(VifUnpackSweep, SplitMaximumPayload)
{
	EmuConfig.Speedhacks.vuThread = false;
	g_vif_test_c_unpack = true;
	vif1Reset();
	alignas(16) std::array<u32, 4 + 1024> words = {StCycl(1, 1), 0, 0, 0x6C000000};
	for (u32 i = 4; i < words.size(); i++)
		words[i] = i;
	ASSERT_TRUE(VIF1transfer(words.data(), 1024, true));
	ASSERT_EQ(nVif[1].bSize, 4080u);
	ASSERT_TRUE(VIF1transfer(words.data() + 1024, 4, true));
	EXPECT_EQ(nVif[1].bSize, 0u);
	EXPECT_EQ(vif1.cmd, 0);
	EXPECT_EQ(std::memcmp(VU1.Mem, words.data() + 4, 4096), 0);
}

TEST_F(VifUnpackSweep, RejectPayloadInTailPadding)
{
	vif1Reset();
	vif1Regs.cycle.cl = vif1Regs.cycle.wl = 1;
	vif1Regs.num = 1;
	vif1.cmd = 0x6C;
	vif1.pass = 1;
	vif1.tag.size = 2;
	vif1.vifpacketsize = 1;
	nVif[1].bSize = 4096;
	nVif[1].buffer[4096] = kPad;
	const u32 word = 0;
	EXPECT_EQ((nVifUnpack<1, false>(reinterpret_cast<const u8*>(&word))), 1);
	EXPECT_EQ(nVif[1].buffer[4096], kPad);
	EXPECT_EQ(nVif[1].bSize, 0u);
	EXPECT_EQ(vif1.pass, 0);
	EXPECT_EQ(vif1.cmd, 0);
	EXPECT_EQ(vif1.tag.size, 0u);
	EXPECT_EQ(vif1Regs.num, 0u);
}

TEST_F(VifUnpackSweep, EveryPathMatchesTheRules)
{
	static constexpr u32 kFormats[] = {0x0, 0x1, 0x2, 0x4, 0x5, 0x6, 0x8, 0x9, 0xa, 0xc, 0xd, 0xe, 0xf};
	static constexpr u32 kCycles[][2] = {{1, 1}, {2, 1}, {1, 2}, {2, 3}, {3, 4}};
	static constexpr u32 kNums[] = {1, 2, 3, 5, 8};
	struct MaskMix { bool m; u32 mask; };
	static constexpr MaskMix kMasks[] = {{false, 0}, {false, 0xE4B11B4Eu}, {true, 0xE4B11B4Eu}};

	u32 cases = 0, runs = 0, failures = 0;
	for (u32 upk : kFormats)
	for (const auto& cyc : kCycles)
	for (u32 num : kNums)
	for (u32 mode = 0; mode < 4; mode++)
	for (const MaskMix& mm : kMasks)
	for (const bool end : {false, true})
	for (const bool odd : {false, true})
	{
		if (end && odd)
			continue; // where data ending on a quadword starts follows from its size
		const SweepCase c{upk, 0, mode, mm.mask, cyc[0], cyc[1], num, (cases & 1u), mm.m, end, odd};
		const std::vector<u32> words = BuildTransfer(c);
		Oracle o(words);
		o.Run();
		cases++;
		for (const bool c_unpack : {false, true})
		{
			for (const bool mtvu : {false, true})
			{
				if (c_unpack && mtvu)
					continue;
				runs++;
				const std::string bad = Run(c, words, o, mtvu, c_unpack);
				if (bad.empty())
					continue;
				if (++failures <= 40)
				{
					ADD_FAILURE() << "upk " << std::hex << upk << std::dec << " CL/WL " << cyc[0] << "/" << cyc[1] << " NUM " << num
								  << " mode " << mode << (mm.m ? " m" : "") << " MASK " << std::hex << mm.mask << std::dec
								  << " usn " << c.usn << (end ? " ends the transfer" : odd ? " odd start" : " even start")
								  << (c_unpack ? " (C unpacker" : " (dynarec") << (mtvu ? ", MTVU on)" : ")") << ": " << bad;
				}
			}
		}
	}
	std::printf("@VIFSWEEP@ %u cases, %u runs, %u differ from the oracle\n", cases, runs, failures);
	EXPECT_EQ(failures, 0u);
}

// NUM 0 writes 256 vectors, and with CL larger than WL they lie up to CL quadwords
// apart. VU data memory is at the front of a larger buffer here, so that a write past
// its end shows. Each shape starts where its last vector still fits, one quadword
// later, and near the end of the memory.
TEST_F(VifUnpackSweep, LongUnpacksWrapAtTheEndOfVuMemory)
{
	static constexpr u32 kBufferQws = 0x4000;
	static constexpr u32 kCycles[][2] = {{1, 1}, {2, 1}, {4, 1}, {3, 2}, {8, 5}, {32, 1}};
	alignas(16) static std::array<Quad, kBufferQws> got;
	std::array<Quad, kBufferQws> want;
	for (const u32 idx : {0u, 1u})
	for (const auto& cyc : kCycles)
	for (const u32 num : {255u, 256u})
	{
		const u32 mem_qws = idx ? 0x400 : 0x100;
		const u32 reach = num + ((num - 1) / cyc[1]) * (cyc[0] - cyc[1]);
		const u32 last_fit = (reach <= mem_qws) ? mem_qws - reach : 0;
		for (const u32 start : {last_fit, last_fit + 1, mem_qws - 5})
		{
			std::vector<u32> words = {StCycl(cyc[0], cyc[1]), StMod(0), 0, 0x6C000000u | ((num & 0xff) << 16) | start};
			want.fill({kSentinel, kSentinel, kSentinel, kSentinel});
			for (u32 k = 0; k < num; k++)
			{
				const Quad v = {k, k ^ 0x100u, k ^ 0x200u, k ^ 0x300u};
				words.insert(words.end(), v.begin(), v.end());
				want[(start + (k / cyc[1]) * cyc[0] + k % cyc[1]) % mem_qws] = v;
			}
			for (const bool c_unpack : {false, true})
			for (const bool mtvu : {false, true})
			{
				if (mtvu && (!idx || c_unpack))
					continue;
				vu1Thread.WaitVU();
				EmuConfig.Cpu.Recompiler.EnableVU1 = true;
				EmuConfig.Speedhacks.vuThread = mtvu;
				vu1Thread.Reset();
				idx ? vif1Reset() : vif0Reset();
				got.fill({kSentinel, kSentinel, kSentinel, kSentinel});
				vuRegs[idx].Mem = reinterpret_cast<u8*>(got.data());
				g_vif_test_c_unpack = c_unpack;
				const int size = static_cast<int>(words.size());
				const bool ok = idx ? VIF1transfer(words.data(), size, true) : VIF0transfer(words.data(), size, true);
				vu1Thread.WaitVU();
				g_vif_test_c_unpack = false;
				vuRegs[idx].Mem = m_vu_mem[idx];
				SCOPED_TRACE(testing::Message() << "VIF" << idx << " CL/WL " << cyc[0] << "/" << cyc[1] << " NUM " << num << " at quadword "
												<< start << (c_unpack ? ", C unpacker" : ", dynarec") << (mtvu ? ", MTVU on" : ""));
				EXPECT_TRUE(ok);
				u32 outside = 0, inside = 0;
				for (u32 q = 0; q < kBufferQws; q++)
					(q < mem_qws ? inside : outside) += got[q] != want[q];
				EXPECT_EQ(outside, 0u) << "quadwords written past the end of VU memory";
				EXPECT_EQ(inside, 0u) << "quadwords of VU memory that are not what the unpack writes";
			}
		}
	}
}

} // namespace
