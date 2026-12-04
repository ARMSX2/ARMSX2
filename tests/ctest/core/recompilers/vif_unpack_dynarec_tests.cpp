// SPDX-FileCopyrightText: 2026 yaps2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// VIF unpack differential tests: the unpack dynarec and the C unpacker against
// a scalar oracle.
//
// The VIF UNPACK command streams packed vertex data into VU memory, expanding
// it to quadwords on the way and optionally masking, offsetting or skipping
// individual lanes. Two implementations run it on arm64:
//
//   VifUnpackNEON_Dynarec (Vif_Dynarec.cpp): the fast path. Compiles one
//       routine per (format, mask, mode, cycle, position) combination with the
//       whole num-loop unrolled inside it. Reached via dVifUnpack<idx>().
//   The C unpacker (Vif_Unpack.cpp, _nVifUnpack): what an unpack runs when it
//       would pass the end of VU memory, or without executable memory.
//
// The oracle below is a third, written out from the console's rules (checked
// against hardware captures in vif_console_tests.cpp): V2's W is y when y lies
// in x's 64-bit unit of the stream, else 0; V3's W is the next component-sized
// field when it lies in the 64-bit unit of the element's last byte, else 0; a
// filling write holds (a, b, a, b) from the next element; V4-5 never adds the
// row and in modes 2 and 3 sets it; mode 3 sets a protected lane's row.

// Vif_Dynarec.h pulls in Vif_HashBucket.h, which uses pxFailRel/DevCon without
// including their headers itself — so these have to come first.
#include "common/Assertions.h"
#include "common/Console.h"
#include "common/Pcsx2Types.h"

#include "Vif.h"
#include "Vif_Dma.h"
#include "Vif_Dynarec.h"
#include "Vif_Unpack.h"
#include "VU.h"

#include "harness/RecompilerTestEnvironment.h"

#include <gtest/gtest.h>

#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

// UNPACK command bytes are 0b0110_0000 | (vn << 2) | vl, with bit 4 (0x10)
// selecting the masked variant. These are the vn/vl halves; MakeCmd adds the
// 0x60 base and the mask bit.
enum UpkFormat : u8
{
	S_32  = 0x00, S_16  = 0x01, S_8  = 0x02,
	V2_32 = 0x04, V2_16 = 0x05, V2_8 = 0x06,
	V3_32 = 0x08, V3_16 = 0x09, V3_8 = 0x0a,
	V4_32 = 0x0c, V4_16 = 0x0d, V4_8 = 0x0e, V4_5 = 0x0f,
};

constexpr u8 MakeCmd(UpkFormat fmt, bool masked)
{
	return static_cast<u8>(0x60 | fmt | (masked ? 0x10 : 0x00));
}

constexpr u32 VuMemSize(int idx) { return idx ? 0x4000u : 0x1000u; }

u8* VuMem(int idx) { return reinterpret_cast<u8*>(vuRegs[idx].Mem); }

// Mirrors the static getVUptr in Vif_Unpack.cpp.
u32* VuPtr(int idx, u32 offset)
{
	return reinterpret_cast<u32*>(VuMem(idx) + (offset & (idx ? 0x3ff0 : 0xff0)));
}

vifStruct& Vif(int idx) { return idx ? vif1 : vif0; }
VIFregisters& VifRegs(int idx) { return idx ? vif1Regs : vif0Regs; }

// A non-zero, non-repeating fill so that lanes the unpack is supposed to leave
// alone (write-protect masks, skipped cycles) are distinguishable from lanes it
// zeroed or wrote. A zero fill would hide exactly those bugs.
void FillVuMemPattern(int idx)
{
	u8* mem = VuMem(idx);
	const u32 size = VuMemSize(idx);
	for (u32 i = 0; i < size; i += 4)
	{
		const u32 word = 0xA5A50000u ^ (i * 2654435761u);
		std::memcpy(mem + i, &word, sizeof(word));
	}
}

struct UnpackCase
{
	const char* name;
	int idx;             // 0 = VIF0 (4 KB VU mem), 1 = VIF1 (16 KB)
	UpkFormat fmt;
	bool masked;
	u8 usn;              // unsigned flag; only meaningful for the 8/16-bit formats
	u32 num;             // quadwords to write (1..256)
	u8 cl, wl;           // CYCLE register: cl < wl fills, cl > wl skips
	u32 mode;            // MODE register: 0 normal, 1 offset, 2 difference, 3 set-row
	u32 mask;            // MASK register: 2 bits per lane per cycle
	u32 addr;            // tag.addr, the VU-memory write cursor
	u8 start_aligned;
};

// Row/col seeds. Distinct, non-zero and not equal to each other so a test can
// tell "took the row" from "took the col" from "kept the data".
constexpr u32 kRow[4] = {0x11111111u, 0x22222222u, 0x33333333u, 0x44444444u};
constexpr u32 kCol[4] = {0x55555555u, 0x66666666u, 0x77777777u, 0x78888888u};

void SeedVifState(const UnpackCase& c)
{
	vifStruct& vif = Vif(c.idx);
	VIFregisters& regs = VifRegs(c.idx);

	vif.cmd = MakeCmd(c.fmt, c.masked);
	vif.usn = c.usn;
	vif.cl = 0; // _nVifUnpackLoop asserts this
	vif.tag.addr = c.addr;
	vif.start_aligned = c.start_aligned;

	for (int i = 0; i < 4; i++)
	{
		vif.MaskRow._u32[i] = kRow[i];
		vif.MaskCol._u32[i] = kCol[i];
	}

	regs.num = c.num;
	regs.cycle.cl = c.cl;
	regs.cycle.wl = c.wl;
	regs.mode = c.mode;
	regs.mask = c.mask;

	// Guest-visible row/col mirrors. The unpack paths read vif.MaskRow/MaskCol
	// rather than these, but keep them consistent so the state is realistic.
	regs.r0 = kRow[0]; regs.r1 = kRow[1]; regs.r2 = kRow[2]; regs.r3 = kRow[3];
	regs.c0 = kCol[0]; regs.c1 = kCol[1]; regs.c2 = kCol[2]; regs.c3 = kCol[3];
}

// isFill as nVifUnpack computes it before dispatching (Vif_Unpack.cpp).
bool ComputeIsFill(const UnpackCase& c)
{
	const uint wl = c.wl ? c.wl : 256;
	return c.cl < wl;
}

u32 OracleComp(const u8* p, u32 vl, bool usn)
{
	if (vl == 0)
	{
		u32 v;
		std::memcpy(&v, p, 4);
		return v;
	}
	if (vl == 1)
	{
		u16 v;
		std::memcpy(&v, p, 2);
		return usn ? v : static_cast<u32>(static_cast<s32>(static_cast<s16>(v)));
	}
	return usn ? *p : static_cast<u32>(static_cast<s32>(static_cast<s8>(*p)));
}

// The four values of one write before mode and mask. `pos` is the source's
// byte position in its 64-bit unit of the stream.
void OracleValues(u32* v, const u8* src, u32 upk, bool usn, u32 pos, bool fill)
{
	const u32 vl = upk & 3, vn = (upk >> 2) & 3, cs = 4 >> vl;
	if (vl == 3)
	{
		u16 d;
		std::memcpy(&d, src, 2);
		v[0] = (d & 0x1f) << 3;
		v[1] = ((d >> 5) & 0x1f) << 3;
		v[2] = ((d >> 10) & 0x1f) << 3;
		v[3] = ((d >> 15) & 1) << 7;
		return;
	}
	const u32 x = OracleComp(src, vl, usn);
	const bool y_in_unit = (pos + cs) < 8;
	if (vn == 0)
	{
		v[0] = v[1] = v[2] = v[3] = x;
	}
	else if (fill)
	{
		const u32 b = y_in_unit ? OracleComp(src + cs, vl, usn) : 0;
		v[0] = x; v[1] = b; v[2] = x; v[3] = b;
	}
	else if (vn == 1)
	{
		const u32 y = OracleComp(src + cs, vl, usn);
		v[0] = x; v[1] = y; v[2] = x; v[3] = y_in_unit ? y : 0;
	}
	else if (vn == 2)
	{
		v[0] = x;
		v[1] = OracleComp(src + cs, vl, usn);
		v[2] = OracleComp(src + 2 * cs, vl, usn);
		v[3] = ((pos + 3 * cs) & 7) ? OracleComp(src + 3 * cs, vl, usn) : 0;
	}
	else
	{
		for (u32 l = 0; l < 4; l++)
			v[l] = OracleComp(src + l * cs, vl, usn);
	}
}

// _nVifUnpackLoop's addressing with the oracle's values, mode and mask.
void ReferenceUnpack(const UnpackCase& c, const u8* data)
{
	vifStruct& vif = Vif(c.idx);
	VIFregisters& regs = VifRegs(c.idx);

	const bool isFill = ComputeIsFill(c);
	const bool usn = !!vif.usn;
	const u32 upk = vif.cmd & 0x0f;
	const bool doMask = !!(vif.cmd & 0x10);
	const bool v45 = upk == 0x0f;
	const u32 mode = regs.mode & 3;
	const u8 vSize = nVifT[upk];
	const int skipSize = (regs.cycle.cl - regs.cycle.wl) * 16;
	const u8* const start = data;

	do
	{
		u32 v[4];
		const u32 pos = ((c.start_aligned & 1) * 4 + static_cast<u32>(data - start)) & 7;
		OracleValues(v, data, upk, usn, pos, isFill && vif.cl >= regs.cycle.cl);

		u32* dest = VuPtr(c.idx, vif.tag.addr);
		const u32 cyc = std::min(vif.cl, 3);
		for (u32 l = 0; l < 4; l++)
		{
			const u32 t = doMask ? (regs.mask >> (cyc * 8 + l * 2)) & 3 : 0;
			u32& row = vif.MaskRow._u32[l];
			switch (t)
			{
				case 0:
					if (v45)
					{
						if (mode >= 2)
							row = v[l];
						dest[l] = v[l];
					}
					else if (mode == 1)
						dest[l] = v[l] + row;
					else if (mode == 2)
						dest[l] = row = row + v[l];
					else if (mode == 3)
						dest[l] = row = v[l];
					else
						dest[l] = v[l];
					break;
				case 1: dest[l] = row; break;
				case 2: dest[l] = vif.MaskCol._u32[cyc]; break;
				default:
					if (mode == 3)
						row = v[l];
					break;
			}
		}

		vif.tag.addr += 16;
		--regs.num;
		++vif.cl;

		if (isFill)
		{
			if (vif.cl <= regs.cycle.cl)
				data += vSize;
			else if (vif.cl == regs.cycle.wl)
				vif.cl = 0;
		}
		else
		{
			data += vSize;
			if (vif.cl >= regs.cycle.wl)
			{
				vif.tag.addr += skipSize;
				vif.cl = 0;
			}
		}
	} while (regs.num);
}

// Deterministic source bytes. Values are spread across the full range so that
// sign-extension bugs in the 8/16-bit formats change the result.
std::vector<u8> MakeSourceData(size_t bytes)
{
	std::vector<u8> data(bytes + 64, 0); // slack: V3 reads can overrun the last element
	for (size_t i = 0; i < data.size(); i++)
		data[i] = static_cast<u8>((i * 37) ^ 0x8Cu);
	return data;
}

struct RunResult
{
	std::vector<u8> mem;
	u128 row;
};

enum class Path { Reference, CUnpacker, Dynarec };

RunResult RunPath(const UnpackCase& c, const std::vector<u8>& data, Path path)
{
	FillVuMemPattern(c.idx);
	SeedVifState(c);

	const bool isFill = ComputeIsFill(c);
	switch (path)
	{
		case Path::Reference:
			ReferenceUnpack(c, data.data());
			break;
		case Path::CUnpacker:
			_nVifUnpack(c.idx, data.data(), VifRegs(c.idx).mode, isFill);
			break;
		case Path::Dynarec:
			// Recompile from scratch so each case exercises dVifCompile rather
			// than inheriting a block another case happened to key-match.
			//
			// resetNewVif, not dVifReset: only the former assigns nVif[idx].idx,
			// and VifUnpackNEON_Dynarec::SetMasks/writeBackRow resolve MTVU_VifX
			// through it. Left at its zero-initialized value, a VIF1 unpack reads
			// VIF0's row/col registers.
			resetNewVif(c.idx);
			if (c.idx)
				dVifUnpack<1>(data.data(), isFill);
			else
				dVifUnpack<0>(data.data(), isFill);
			break;
	}

	RunResult out;
	out.mem.resize(VuMemSize(c.idx));
	std::memcpy(out.mem.data(), VuMem(c.idx), out.mem.size());
	out.row = Vif(c.idx).MaskRow;
	return out;
}

// Compares VU memory word by word.
void ExpectMemEqual(const UnpackCase& c, const RunResult& expected, const RunResult& actual, const char* what)
{
	ASSERT_EQ(expected.mem.size(), actual.mem.size());

	const u32* e = reinterpret_cast<const u32*>(expected.mem.data());
	const u32* a = reinterpret_cast<const u32*>(actual.mem.data());
	const size_t words = expected.mem.size() / 4;

	int reported = 0;
	for (size_t i = 0; i < words; i++)
	{
		if (e[i] == a[i])
			continue;
		if (++reported > 8)
		{
			ADD_FAILURE() << what << ": more divergent words beyond the first 8";
			return;
		}
		ADD_FAILURE() << what << ": VU" << c.idx << " mem word " << i
					  << " (qw " << (i / 4) << " lane " << "XYZW"[i & 3] << ")"
					  << " expected 0x" << std::hex << e[i] << " got 0x" << a[i] << std::dec;
	}
}

// ---------------------------------------------------------------------------

// Sets nVif[idx].idx, which the dynarec resolves the VIF's registers through.
void EnsureVifUnpackReady()
{
	static bool ready = false;
	if (ready)
		return;
	resetNewVif(0);
	resetNewVif(1);
	ready = true;
}

class VifUnpackTest : public ::testing::TestWithParam<UnpackCase>
{
protected:
	void SetUp() override
	{
		ASSERT_TRUE(recompiler_tests::RecompilerTestEnvironment::IsReady())
			<< "RecompilerTestEnvironment must be initialized by main()";
		EnsureVifUnpackReady();
	}
};

TEST_P(VifUnpackTest, BothPathsMatchTheOracle)
{
	const UnpackCase& c = GetParam();

	const u8 vSize = nVifT[MakeCmd(c.fmt, c.masked) & 0x0f];
	ASSERT_GT(vSize, 0) << "format has no source-size entry";
	const std::vector<u8> data = MakeSourceData(static_cast<size_t>(c.num) * vSize);

	const RunResult expected = RunPath(c, data, Path::Reference);
	const RunResult cpath = RunPath(c, data, Path::CUnpacker);
	const RunResult dyn = RunPath(c, data, Path::Dynarec);

	ExpectMemEqual(c, expected, cpath, "C unpacker");
	ExpectMemEqual(c, expected, dyn, "dynarec (VifUnpackNEON_Dynarec)");

	// MODE 2 and 3 write the row register back; 0 and 1 must leave it alone.
	// Checked for every case so an unintended write-back is caught too.
	for (int i = 0; i < 4; i++)
	{
		EXPECT_EQ(expected.row._u32[i], dyn.row._u32[i])
			<< "dynarec MaskRow lane " << i << " after mode " << c.mode;
		EXPECT_EQ(expected.row._u32[i], cpath.row._u32[i])
			<< "C unpacker MaskRow lane " << i << " after mode " << c.mode;
	}
}

// The case list is organised by the failure each group would catch, not by
// enumerating the cross product — a full sweep of format x mask x mode x cycle
// is thousands of combinations that mostly re-test the same lane logic.
const UnpackCase kCases[] = {
	// 1. Per-format data expansion, unmasked, mode 0. This is where sign vs zero
	//    extension (usn), V2's v1v0v1v0 duplication and V4_5's RGBA5551 bit
	//    spreading live. Both signedness values for every sub-32-bit format.
	{"S32",         1, S_32,  false, 0, 4, 1, 1, 0, 0, 0x000, 0},
	{"S16_signed",  1, S_16,  false, 0, 4, 1, 1, 0, 0, 0x000, 0},
	{"S16_unsigned",1, S_16,  false, 1, 4, 1, 1, 0, 0, 0x000, 0},
	{"S8_signed",   1, S_8,   false, 0, 4, 1, 1, 0, 0, 0x000, 0},
	{"S8_unsigned", 1, S_8,   false, 1, 4, 1, 1, 0, 0, 0x000, 0},
	{"V2_32",       1, V2_32, false, 0, 4, 1, 1, 0, 0, 0x000, 0},
	{"V2_16_signed",1, V2_16, false, 0, 4, 1, 1, 0, 0, 0x000, 0},
	{"V2_16_uns",   1, V2_16, false, 1, 4, 1, 1, 0, 0, 0x000, 0},
	{"V2_8_signed", 1, V2_8,  false, 0, 4, 1, 1, 0, 0, 0x000, 0},
	{"V2_8_uns",    1, V2_8,  false, 1, 4, 1, 1, 0, 0, 0x000, 0},
	{"V3_32",       1, V3_32, false, 0, 4, 1, 1, 0, 0, 0x000, 0},
	{"V3_16_signed",1, V3_16, false, 0, 4, 1, 1, 0, 0, 0x000, 0},
	{"V3_8_signed", 1, V3_8,  false, 0, 4, 1, 1, 0, 0, 0x000, 0},
	// V3's W lane depends on the element's position in its 64-bit unit: the
	// pattern repeats every 2 (V3-32), 4 (V3-16) and 8 (V3-8) elements, from
	// either parity of the data's first word.
	{"V3_32_odd",   1, V3_32, false, 0, 4, 1, 1, 0, 0, 0x000, 1},
	{"V3_16_even",  1, V3_16, false, 0, 8, 1, 1, 0, 0, 0x000, 0},
	{"V3_16_odd",   1, V3_16, false, 1, 8, 1, 1, 0, 0, 0x000, 1},
	{"V3_8_even",   1, V3_8,  false, 0, 16, 1, 1, 0, 0, 0x000, 0},
	{"V3_8_odd",    1, V3_8,  false, 1, 16, 1, 1, 0, 0, 0x000, 3},
	{"V2_32_odd",   1, V2_32, false, 0, 4, 1, 1, 0, 0, 0x000, 1},
	{"V4_32",       1, V4_32, false, 0, 4, 1, 1, 0, 0, 0x000, 0},
	{"V4_16_signed",1, V4_16, false, 0, 4, 1, 1, 0, 0, 0x000, 0},
	{"V4_16_uns",   1, V4_16, false, 1, 4, 1, 1, 0, 0, 0x000, 0},
	{"V4_8_signed", 1, V4_8,  false, 0, 4, 1, 1, 0, 0, 0x000, 0},
	{"V4_8_uns",    1, V4_8,  false, 1, 4, 1, 1, 0, 0, 0x000, 0},
	{"V4_5",        1, V4_5,  false, 0, 4, 1, 1, 0, 0, 0x000, 0},

	// 2. Masking. mask is 2 bits per lane per cycle: 0 data, 1 row, 2 col,
	//    3 write-protect. The col case must index by cycle, and write-protect
	//    must leave the fill pattern intact — both are easy to get wrong in a
	//    lane-merge transcription.
	{"mask_all_data",    1, V4_32, true, 0, 4, 1, 1, 0, 0x00000000u, 0x000, 0},
	{"mask_all_row",     1, V4_32, true, 0, 4, 1, 1, 0, 0x55555555u, 0x000, 0},
	{"mask_all_col",     1, V4_32, true, 0, 4, 1, 1, 0, 0xAAAAAAAAu, 0x000, 0},
	{"mask_all_protect", 1, V4_32, true, 0, 4, 1, 1, 0, 0xFFFFFFFFu, 0x000, 0},
	// One of each code in x/y/z/w, and a different arrangement per cycle so a
	// generator that ignored the cycle index would be caught.
	{"mask_mixed",       1, V4_32, true, 0, 8, 1, 1, 0, 0xE4B11B4Eu, 0x000, 0},
	{"mask_mixed_4cyc",  1, V4_32, true, 0, 8, 4, 4, 0, 0x1B4EE4B1u, 0x000, 0},
	{"mask_mixed_v4_8",  1, V4_8,  true, 1, 8, 1, 1, 0, 0xE4B11B4Eu, 0x000, 0},

	// 3. MODE. 1 adds the row, 2 adds and writes the row back, 3 replaces the
	//    row with the data. Also crossed with masking, since doMaskWrite folds
	//    the mode merge and the mask merge into one lane computation.
	{"mode1_offset",       1, V4_32, false, 0, 4, 1, 1, 1, 0, 0x000, 0},
	{"mode2_difference",   1, V4_32, false, 0, 4, 1, 1, 2, 0, 0x000, 0},
	{"mode3_setrow",       1, V4_32, false, 0, 4, 1, 1, 3, 0, 0x000, 0},
	{"mode1_masked",       1, V4_32, true,  0, 8, 1, 1, 1, 0xE4B11B4Eu, 0x000, 0},
	{"mode2_masked",       1, V4_32, true,  0, 8, 1, 1, 2, 0xE4B11B4Eu, 0x000, 0},
	{"mode3_masked",       1, V4_32, true,  0, 8, 1, 1, 3, 0xE4B11B4Eu, 0x000, 0},
	{"mode1_s32",          1, S_32,  false, 0, 4, 1, 1, 1, 0, 0x000, 0},
	{"mode2_v4_8",         1, V4_8,  false, 1, 4, 1, 1, 2, 0, 0x000, 0},

	// 4. CYCLE. cl > wl skips forward in VU memory between write blocks; cl < wl
	//    repeats source data to fill. Both change the addressing arithmetic the
	//    dynarec bakes into its unrolled loop.
	{"skip_2_1",   1, V4_32, false, 0, 8,  2, 1, 0, 0, 0x000, 0},
	{"skip_4_2",   1, V4_32, false, 0, 8,  4, 2, 0, 0, 0x000, 0},
	{"skip_4_3",   1, V4_32, false, 0, 9,  4, 3, 0, 0, 0x000, 0},
	{"fill_1_2",   1, V4_32, false, 0, 8,  1, 2, 0, 0, 0x000, 0},
	{"fill_2_4",   1, V4_32, false, 0, 8,  2, 4, 0, 0, 0x000, 0},
	{"fill_masked",1, V4_32, true,  0, 8,  1, 2, 0, 0xE4B11B4Eu, 0x000, 0},
	{"skip_masked",1, V4_32, true,  0, 8,  4, 2, 0, 0xE4B11B4Eu, 0x000, 0},
	{"fill_v4_8",  1, V4_8,  false, 1, 8,  1, 2, 0, 0, 0x000, 0},

	// 5. num boundaries. num is a u8 field where 0 means 256, and wl=0 likewise
	//    means 256 (the KH2 case dVifUnpack comments on).
	{"num_1",      1, V4_32, false, 0, 1,   1, 1, 0, 0, 0x000, 0},
	{"num_255",    1, V4_32, false, 0, 255, 1, 1, 0, 0, 0x000, 0},
	{"num_256",    1, V4_32, false, 0, 256, 1, 1, 0, 0, 0x000, 0},
	{"wl_0_is_256",1, V4_32, false, 0, 8,   1, 0, 0, 0, 0x000, 0},

	// 6. Non-zero write cursors, including one that wraps the VU1 address mask.
	{"addr_offset",   1, V4_32, false, 0, 8, 1, 1, 0, 0, 0x120, 0},
	{"addr_high",     1, V4_32, false, 0, 8, 1, 1, 0, 0, 0x3000, 0},

	// 7. VIF0, whose VU memory is a quarter the size and uses a different
	//    address mask. Nothing else in the suite touches idx 0.
	{"vif0_v4_32",  0, V4_32, false, 0, 4, 1, 1, 0, 0, 0x000, 0},
	{"vif0_masked", 0, V4_32, true,  0, 4, 1, 1, 0, 0xE4B11B4Eu, 0x000, 0},
	{"vif0_mode2",  0, V4_32, false, 0, 4, 1, 1, 2, 0, 0x000, 0},
	{"vif0_skip",   0, V4_32, false, 0, 8, 2, 1, 0, 0, 0x000, 0},

	// 8. Every write-lane subset, one case each.
	//
	//    The dynarec does not store a masked quadword with one instruction. It
	//    selects, from a sixteen-way switch, a hand-written sequence that touches
	//    only the lanes this cycle actually writes — and those sequences differ
	//    in kind, not just in offset: a full-width store for X+Y, a 64-bit lane
	//    store for Z+W, per-lane stores with hand-computed byte offsets for the
	//    scattered subsets, and a post-indexed pair for Y+Z. Each one is an
	//    independent opportunity to name the wrong lane or the wrong offset.
	//
	//    The subset is chosen by which lanes carry the write-protect code, so a
	//    mask naming three protected lanes reaches the single-lane store. The
	//    cases already above happen to land only on the three-lane subsets;
	//    these reach the other ten. Protected lanes must come back holding the
	//    fill pattern and written lanes the unpacked data, so a sequence that
	//    stores to a neighbouring lane fails on both halves at once.
	{"write_x",  1, V4_32, true, 0, 4, 1, 1, 0, 0xFCFCFCFCu, 0x000, 0},
	{"write_y",  1, V4_32, true, 0, 4, 1, 1, 0, 0xF3F3F3F3u, 0x000, 0},
	{"write_z",  1, V4_32, true, 0, 4, 1, 1, 0, 0xCFCFCFCFu, 0x000, 0},
	{"write_w",  1, V4_32, true, 0, 4, 1, 1, 0, 0x3F3F3F3Fu, 0x000, 0},
	{"write_xy", 1, V4_32, true, 0, 4, 1, 1, 0, 0xF0F0F0F0u, 0x000, 0},
	{"write_xz", 1, V4_32, true, 0, 4, 1, 1, 0, 0xCCCCCCCCu, 0x000, 0},
	{"write_xw", 1, V4_32, true, 0, 4, 1, 1, 0, 0x3C3C3C3Cu, 0x000, 0},
	{"write_yz", 1, V4_32, true, 0, 4, 1, 1, 0, 0xC3C3C3C3u, 0x000, 0},
	{"write_yw", 1, V4_32, true, 0, 4, 1, 1, 0, 0x33333333u, 0x000, 0},
	{"write_zw", 1, V4_32, true, 0, 4, 1, 1, 0, 0x0F0F0F0Fu, 0x000, 0},

	// The same selector again with a mode active, because doMaskWrite folds the
	// mode merge and the mask merge into one lane computation before choosing
	// the store: with lanes protected, the mode merge runs on a partial lane set
	// rather than the whole register, which is a different code path from the
	// unmasked mode cases in group 3.
	{"write_yz_mode1", 1, V4_32, true, 0, 4, 1, 1, 1, 0xC3C3C3C3u, 0x000, 0},
	{"write_x_mode2",  1, V4_32, true, 0, 4, 1, 1, 2, 0xFCFCFCFCu, 0x000, 0},
};

INSTANTIATE_TEST_SUITE_P(
	VifUnpack, VifUnpackTest, ::testing::ValuesIn(kCases),
	[](const ::testing::TestParamInfo<UnpackCase>& info) { return std::string(info.param.name); });

// ---------------------------------------------------------------------------

// V2_32 data starting at an odd word straddles 64-bit units, and the console
// then writes 0 in W.
TEST(VifUnpackAligned, AlignedV2_32ZeroesWLane)
{
	ASSERT_TRUE(recompiler_tests::RecompilerTestEnvironment::IsReady());
	EnsureVifUnpackReady();

	UnpackCase c{"aligned_v2_32", 1, V2_32, false, 0, 4, 1, 1, 0, 0, 0x000, /*start_aligned=*/1};
	const std::vector<u8> data = MakeSourceData(static_cast<size_t>(c.num) * nVifT[V2_32]);

	const RunResult dyn = RunPath(c, data, Path::Dynarec);

	const u32* qw = reinterpret_cast<const u32*>(dyn.mem.data());
	for (u32 i = 0; i < c.num; i++)
	{
		EXPECT_EQ(0u, qw[i * 4 + 3]) << "aligned V2_32 quadword " << i << " W lane should be zeroed";
		// X/Y must still carry data — guards against the whole write being lost.
		EXPECT_NE(0u, qw[i * 4 + 0] | qw[i * 4 + 1]) << "quadword " << i << " lost its data";
	}
}

// dVifUnpack falls back to _nVifUnpack when the write would run past the end of
// VU memory, rather than letting the compiled routine scribble out of bounds.
// The fallback is a plain branch, but it is the only thing standing between an
// oversized transfer and memory corruption, so it is worth pinning.
TEST(VifUnpackWrap, OversizedTransferFallsBackToInterpreter)
{
	ASSERT_TRUE(recompiler_tests::RecompilerTestEnvironment::IsReady());
	EnsureVifUnpackReady();

	// 64 quadwords starting 16 bytes from the end of VU1 memory: the block
	// length far exceeds what remains, so the bounds check must reject it.
	UnpackCase c{"wrap", 1, V4_32, false, 0, 64, 1, 1, 0, 0, 0x3FF0, 0};
	const std::vector<u8> data = MakeSourceData(static_cast<size_t>(c.num) * nVifT[V4_32]);

	const RunResult expected = RunPath(c, data, Path::Reference);
	const RunResult dyn = RunPath(c, data, Path::Dynarec);

	// Taking the fallback means the result is the interpreter's, which is what
	// the oracle models — including the address wrap back to the start.
	ExpectMemEqual(c, expected, dyn, "dynarec wrap fallback");
}

// MASK applies only with the UNPACK m bit set, filling writes included, so a
// fill without it must not key its compiled block on whatever MASK holds:
// the second unpack below, MASK changed, reuses the first one's block.
TEST(VifUnpackKey, AFillWithoutTheMBitIgnoresMask)
{
	ASSERT_TRUE(recompiler_tests::RecompilerTestEnvironment::IsReady());
	EnsureVifUnpackReady();

	UnpackCase c{"fill_nomask", 1, V4_32, false, 0, 8, 1, 2, 0, 0x12345678u, 0x000, 0};
	const std::vector<u8> data = MakeSourceData(static_cast<size_t>(c.num) * nVifT[V4_32]);

	FillVuMemPattern(c.idx);
	SeedVifState(c);
	resetNewVif(c.idx);
	dVifUnpack<1>(data.data(), ComputeIsFill(c));
	const uptr after_first = reinterpret_cast<uptr>(nVif[c.idx].recWritePtr);

	c.mask = 0x9ABCDEF0u;
	SeedVifState(c);
	dVifUnpack<1>(data.data(), ComputeIsFill(c));
	EXPECT_EQ(reinterpret_cast<uptr>(nVif[c.idx].recWritePtr), after_first) << "the fill compiled a second block for another MASK";
}

// A cycle whose four lanes are all write-protected has nothing to store, and the
// compiler drops the whole body for it rather than emitting a store of no lanes.
// The differential case above (mask_all_protect) would pass either way, since a
// generator that wrote something wrong and an oracle that wrote nothing only have
// to agree with each other — and here they cannot, because the oracle writes
// nothing at all. So this asserts the absolute fact instead: VU memory comes back
// byte-identical to the fill pattern.
//
// It also pins the guard behind it. The store selector has a case for "no lanes"
// that only logs an error, and it is reachable only if this skip stops working.
TEST(VifUnpackMask, FullyProtectedBlockWritesNothing)
{
	ASSERT_TRUE(recompiler_tests::RecompilerTestEnvironment::IsReady());
	EnsureVifUnpackReady();

	UnpackCase c{"all_protect", 1, V4_32, true, 0, 8, 1, 1, 0, 0xFFFFFFFFu, 0x000, 0};
	const std::vector<u8> data = MakeSourceData(static_cast<size_t>(c.num) * nVifT[V4_32]);

	// The pattern RunPath seeds before it dispatches, to compare against.
	FillVuMemPattern(c.idx);
	std::vector<u8> untouched(VuMemSize(c.idx));
	std::memcpy(untouched.data(), VuMem(c.idx), untouched.size());

	const RunResult dyn = RunPath(c, data, Path::Dynarec);

	ASSERT_EQ(untouched.size(), dyn.mem.size());
	EXPECT_EQ(0, std::memcmp(untouched.data(), dyn.mem.data(), untouched.size()))
		<< "a fully write-protected unpack must leave VU memory alone";
}

// ---------------------------------------------------------------------------
// The shape of a straight copy.
//
// An unmasked V4-32 unpack with no mode is `ldr q; str q` per row and nothing
// else, so adjacent rows go out as `ldp q; stp q`. The differential cases above
// cannot see the difference — a pair that names the wrong register or the wrong
// offset would move the same bytes to the same place or fail there, and these
// counts say which of the two happened. They also pin the cases that must NOT
// pair: a skip leaves a gap between destinations, a fill repeats a source, and
// a masked or mode-carrying unpack has a lane merge between the load and the
// store.

constexpr u32 kLdpQ = 0xAD400000u; // ldp q,q,[Rn,#imm7*16]
constexpr u32 kStpQ = 0xAD000000u; // stp q,q,[Rn,#imm7*16]
constexpr u32 kLdrQ = 0x3DC00000u; // ldr q,[Rn,#imm12*16]
constexpr u32 kStrQ = 0x3D800000u; // str q,[Rn,#imm12*16]
constexpr u32 kAddX = 0x91000000u; // add Xd,Xn,#imm12
constexpr u32 kRet  = 0xD65F03C0u;

bool IsPairForm(u32 w) { return (w & 0xFFC00000u) == kLdpQ || (w & 0xFFC00000u) == kStpQ; }

// The signed quadword-scaled offset a pair form carries, in bytes.
s32 PairOffset(u32 w)
{
	const s32 imm7 = static_cast<s32>((w >> 15) & 0x7F);
	return ((imm7 & 0x40) ? imm7 - 128 : imm7) * 16;
}

struct RoutineShape
{
	std::vector<u32> words;
	u32 ldp = 0, stp = 0, ldr = 0, str = 0, add = 0, ret = 0;
};

// Compiles `c` into a freshly reset VIF recompiler and reads back the routine.
// dVifCompile writes at nVif[idx].recWritePtr and leaves it just past the code;
// armStartBlock aligns the entry to 16 bytes first, which is the only thing
// between the two pointers besides the routine.
RoutineShape CompileAndDecode(const UnpackCase& c, const std::vector<u8>& data)
{
	FillVuMemPattern(c.idx);
	SeedVifState(c);
	resetNewVif(c.idx);

	const uptr before = reinterpret_cast<uptr>(nVif[c.idx].recWritePtr);
	if (c.idx)
		dVifUnpack<1>(data.data(), ComputeIsFill(c));
	else
		dVifUnpack<0>(data.data(), ComputeIsFill(c));
	const uptr after = reinterpret_cast<uptr>(nVif[c.idx].recWritePtr);

	RoutineShape s;
	const uptr start = (before + 15) & ~static_cast<uptr>(15);
	EXPECT_GT(after, start) << "nothing was compiled";
	if (after <= start)
		return s;

	s.words.resize((after - start) / 4);
	std::memcpy(s.words.data(), reinterpret_cast<const void*>(start), s.words.size() * 4);

	for (u32 w : s.words)
	{
		if ((w & 0xFFC00000u) == kLdpQ) s.ldp++;
		else if ((w & 0xFFC00000u) == kStpQ) s.stp++;
		else if ((w & 0xFFC00000u) == kLdrQ) s.ldr++;
		else if ((w & 0xFFC00000u) == kStrQ) s.str++;
		else if ((w & 0xFF800000u) == kAddX) s.add++;
		else if (w == kRet) s.ret++;
	}
	return s;
}

RoutineShape CompileAndDecode(const UnpackCase& c)
{
	return CompileAndDecode(c, MakeSourceData(static_cast<size_t>(c.num) * nVifT[c.fmt]));
}

TEST(VifUnpackCopyShape, AdjacentRowsPairUp)
{
	ASSERT_TRUE(recompiler_tests::RecompilerTestEnvironment::IsReady());
	EnsureVifUnpackReady();

	const RoutineShape s = CompileAndDecode({"pair8", 1, V4_32, false, 0, 8, 1, 1, 0, 0, 0x000, 0});

	EXPECT_EQ(4u, s.ldp);
	EXPECT_EQ(4u, s.stp);
	EXPECT_EQ(0u, s.ldr) << "a contiguous row was left on the single form";
	EXPECT_EQ(0u, s.str);
	EXPECT_EQ(1u, s.ret);
	EXPECT_EQ(9u, s.words.size()) << "the routine carries something besides the copy";
}

TEST(VifUnpackCopyShape, AnOddRowCountLeavesTheLastOneSingle)
{
	ASSERT_TRUE(recompiler_tests::RecompilerTestEnvironment::IsReady());
	EnsureVifUnpackReady();

	const RoutineShape s = CompileAndDecode({"pair5", 1, V4_32, false, 0, 5, 1, 1, 0, 0, 0x000, 0});

	EXPECT_EQ(2u, s.ldp);
	EXPECT_EQ(2u, s.stp);
	EXPECT_EQ(1u, s.ldr);
	EXPECT_EQ(1u, s.str);
	EXPECT_EQ(7u, s.words.size());
}

TEST(VifUnpackCopyShape, ASkipLeavesEveryRowSingle)
{
	ASSERT_TRUE(recompiler_tests::RecompilerTestEnvironment::IsReady());
	EnsureVifUnpackReady();

	// cl=2, wl=1: one written row per write block, the next 16 bytes skipped.
	// No two destinations are adjacent, so nothing may pair.
	const RoutineShape s = CompileAndDecode({"skip", 1, V4_32, false, 0, 4, 2, 1, 0, 0, 0x000, 0});

	EXPECT_EQ(0u, s.ldp) << "rows either side of a skip were paired";
	EXPECT_EQ(0u, s.stp);
	EXPECT_EQ(4u, s.ldr);
	EXPECT_EQ(4u, s.str);
}

TEST(VifUnpackCopyShape, AFillIsNotACopyRow)
{
	ASSERT_TRUE(recompiler_tests::RecompilerTestEnvironment::IsReady());
	EnsureVifUnpackReady();

	// cl=2, wl=4: two rows read new data, two are filling writes. The data rows
	// (dst,src) are (0,0) (16,16) (64,32) (80,48) and pair up. A filling write
	// is not a copy (it holds two components of the next element twice): a
	// 64-bit load, a duplicate and a single quadword store.
	const RoutineShape s = CompileAndDecode({"fill", 1, V4_32, false, 0, 8, 2, 4, 0, 0, 0x000, 0});

	EXPECT_EQ(2u, s.ldp);
	EXPECT_EQ(2u, s.stp);
	EXPECT_EQ(0u, s.ldr) << "a filling write loaded a whole quadword";
	EXPECT_EQ(4u, s.str);
}

TEST(VifUnpackCopyShape, TheBaseStepsWhenTheOffsetLeavesThePairFormsReach)
{
	ASSERT_TRUE(recompiler_tests::RecompilerTestEnvironment::IsReady());
	EnsureVifUnpackReady();

	// 256 rows span 4096 bytes, four times the ±1008 a pair form reaches.
	const RoutineShape s = CompileAndDecode({"long", 1, V4_32, false, 0, 256, 1, 1, 0, 0, 0x000, 0});

	EXPECT_EQ(128u, s.ldp);
	EXPECT_EQ(128u, s.stp);
	EXPECT_EQ(0u, s.ldr);
	EXPECT_EQ(0u, s.str);
	EXPECT_EQ(6u, s.add) << "each base is stepped three times over 4096 bytes";

	for (size_t i = 0; i < s.words.size(); i++)
	{
		if (!IsPairForm(s.words[i]))
			continue;
		EXPECT_LE(std::abs(PairOffset(s.words[i])), 1008)
			<< "pair form at word " << i << " carries an offset the encoding cannot hold";
	}
}

TEST(VifUnpackCopyShape, AMaskOrAModeKeepsTheSingleForm)
{
	ASSERT_TRUE(recompiler_tests::RecompilerTestEnvironment::IsReady());
	EnsureVifUnpackReady();

	// A masked unpack merges lanes between the load and the store, and a mode
	// adds the row register to them; neither is a copy.
	const RoutineShape masked = CompileAndDecode({"masked", 1, V4_32, true, 0, 8, 1, 1, 0, 0xE4B11B4Eu, 0x000, 0});
	EXPECT_EQ(0u, masked.ldp);
	EXPECT_EQ(0u, masked.stp);

	const RoutineShape mode1 = CompileAndDecode({"mode1", 1, V4_32, false, 0, 8, 1, 1, 1, 0, 0x000, 0});
	EXPECT_EQ(0u, mode1.ldp);
	EXPECT_EQ(0u, mode1.stp);
}

} // namespace
