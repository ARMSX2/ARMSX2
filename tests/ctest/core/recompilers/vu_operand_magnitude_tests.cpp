// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// Console rows microVU misses at vuClampMode 4 because an exponent-255 word, an
// ordinary binade on the VU, is an Inf or a NaN to the host single.
// One row per sub-shape (VuMagShape), COP2 macro and VU0/VU1 micro. The COP2
// macro path gives the console's answer on every row: its range check sends
// each such lane to the exact model, which microVU does not have.
//
// kKnownBad is what each engine misses today, nothing for the macro path.
// KnownMissesOnly holds it in both directions; DISABLED_JitMatchesConsole
// asserts the console's answer and prints the table to regenerate it from.
//
// The microprogram seeds ACC with the probe's VADDA but cannot clear the status
// flag after it, so micro STATUS is the console's plus the seed's sticky Z and S.

#include "harness/EeRecTestHarness.h"
#include "harness/MipsEncode.h"
#include "harness/VuTestHarness.h"

#include "Config.h"
#include "VU.h"

#include <gtest/gtest.h>

#include <cstdio>
#include <iterator>
#include <string>

#include "autocases_vuident_magnitude.h"

namespace recompiler_tests
{
namespace {

using namespace console_vuident_magnitude;

constexpr u32 kFs = 1, kFt = 2, kAccSrc = 3, kFd = 4, kZero = 7;
constexpr u32 kLowerNop = 0x8000033Cu;
constexpr int kMode = 4;

enum Engine { kMacro, kVu0, kVu1, kEngineCount };
const char* kEngineName[] = {"macro", "vu0", "vu1"};

// A miss mask: lanes x..w in bits 3..0, then MAC and STATUS.
enum : u8 { kMacBit = 0x10, kStatBit = 0x20 };

struct Obs
{
	u32 w[4];
	u32 mac, stat;
};

struct Pair
{
	Obs interp, jit;
};

u32 Exp(u32 w) { return (w >> 23) & 0xFFu; }
bool Top(u32 w) { return Exp(w) == 0xFFu; }

u32 LaneMac(u32 lanes)
{
	u32 m = 0;
	for (int n = 0; n < 4; ++n)
		m |= (lanes & 0xFu) << (4 * n);
	return m;
}

u32 Body(u8 funct, s8 sub, u32 mask)
{
	const u32 mid = sub >= 0 ? static_cast<u32>(sub) : kFd;
	return (mask << 21) | (kFt << 16) | (kFs << 11) | (mid << 6) | funct;
}

// The probe read an A-form's ACC back as ACC + 0 * 1, which turns -0 into +0.
u32 Readback(s8 sub, u32 w) { return (sub >= 0 && w == 0x80000000u) ? 0 : w; }

// The probe's program: fs vf1, ft vf2, ACC = vf3 + vf7 (zero), fd vf4.
template <typename C>
Pair RunRow(Engine e, const C& c, u32 mask)
{
	Pair p{};
	if (e == kMacro)
	{
		using namespace mips::ee;
		EeRecTestHarness h;
		h.EnableVu0Capture();
		h.ExpectVu0Divergence(); // each engine is scored against the console on its own
		h.SetVu0ClampMode(kMode);
		EXPECT_TRUE(CHECK_VU_EXACT(0)) << "vuClampMode 4 is not in effect";
		h.SeedVu0VfBits(kFs, c.fs[0], c.fs[1], c.fs[2], c.fs[3]);
		h.SeedVu0VfBits(kFt, c.ft[0], c.ft[1], c.ft[2], c.ft[3]);
		h.SeedVu0VfBits(kAccSrc, c.acc[0], c.acc[1], c.acc[2], c.acc[3]);
		h.SeedVu0VfBits(kZero, 0, 0, 0, 0);
		h.SeedVu0VfBits(kFd, 0xDEADBEEFu, 0xDEADBEEFu, 0xDEADBEEFu, 0xDEADBEEFu);
		h.SeedVu0Vi(REG_Q, c.q);
		h.SeedVu0Vi(REG_I, c.i);
		h.LoadProgram({CTC2(0, REG_STATUS_FLAG), COP2_FMAC(0xF, 10, kAccSrc, kZero, 0x3C), CTC2(0, REG_STATUS_FLAG),
			(0x12u << 26) | (1u << 25) | Body(c.funct, c.sub, mask)});
		h.Run();
		static const char kLane[4] = {'x', 'y', 'z', 'w'};
		for (int l = 0; l < 4; ++l)
		{
			p.interp.w[l] = c.sub >= 0 ? h.GetVu0AccBitsInterp(kLane[l]) : h.GetVu0VfBitsInterp(kFd, kLane[l]);
			p.jit.w[l] = c.sub >= 0 ? h.GetVu0AccBitsJit(kLane[l]) : h.GetVu0VfBitsJit(kFd, kLane[l]);
		}
		p.interp.mac = h.GetVu0ViInterp(REG_MAC_FLAG) & 0xFFFFu;
		p.jit.mac = h.GetVu0ViJit(REG_MAC_FLAG) & 0xFFFFu;
		p.interp.stat = h.GetVu0ViInterp(REG_STATUS_FLAG) & 0xFFFu;
		p.jit.stat = h.GetVu0ViJit(REG_STATUS_FLAG) & 0xFFFu;
		return p;
	}
	using namespace vu;
	const int index = e - kVu0;
	VuTestHarness h(index);
	h.SetVuClampMode(kMode);
	EXPECT_TRUE(CHECK_VU_EXACT(index)) << "vuClampMode 4 is not in effect";
	h.SetVfBits(kFs, c.fs[0], c.fs[1], c.fs[2], c.fs[3]);
	h.SetVfBits(kFt, c.ft[0], c.ft[1], c.ft[2], c.ft[3]);
	h.SetVfBits(kAccSrc, c.acc[0], c.acc[1], c.acc[2], c.acc[3]);
	h.SetVfBits(kZero, 0, 0, 0, 0);
	h.SetVfBits(kFd, 0xDEADBEEFu, 0xDEADBEEFu, 0xDEADBEEFu, 0xDEADBEEFu);
	h.SetQ(c.q);
	h.SetVi(REG_I, c.i);
	const VuOp nop{kLowerNop, VNOP_U()};
	h.LoadProgram({VuOp{kLowerNop, VADDA_U(mask::xyzw, kAccSrc, kZero)}, VuOp{kLowerNop, Body(c.funct, c.sub, mask)},
		nop, nop, nop, nop, EBit(nop)});
	h.RunNoDiff();
	const VuSnapshot& si = h.InterpSnapshot();
	const VuSnapshot& sj = h.JitSnapshot();
	for (int l = 0; l < 4; ++l)
	{
		p.interp.w[l] = c.sub >= 0 ? si.regs.ACC.UL[l] : si.regs.VF[kFd].UL[l];
		p.jit.w[l] = c.sub >= 0 ? sj.regs.ACC.UL[l] : sj.regs.VF[kFd].UL[l];
	}
	p.interp.mac = h.GetViInterp(REG_MAC_FLAG) & 0xFFFFu;
	p.jit.mac = h.GetViJit(REG_MAC_FLAG) & 0xFFFFu;
	p.interp.stat = h.GetViInterp(REG_STATUS_FLAG) & 0xFFFu;
	p.jit.stat = h.GetViJit(REG_STATUS_FLAG) & 0xFFFu;
	return p;
}

u32 ExpectedStat(Engine e, const VuMagCase& c)
{
	u32 s = c.stat & 0xFFFu;
	if (e == kMacro)
		return s;
	for (u32 a : c.acc)
		s |= Exp(a) == 0 ? 0x040u : (a >> 31) ? 0x080u : 0u;
	return s;
}

u8 Misses(Engine e, const VuMagCase& c, const Obs& o)
{
	u8 m = 0;
	for (int l = 0; l < 4; ++l)
	{
		if (Readback(c.sub, o.w[l]) != c.out[l])
			m |= 8 >> l;
	}
	if (o.mac != c.mac)
		m |= kMacBit;
	if (o.stat != ExpectedStat(e, c))
		m |= kStatBit;
	return m;
}

// Lane l's two operands.
void Operands(const VuMagCase& c, int l, u32& a, u32& b)
{
	a = c.fs[l];
	switch (c.op[std::char_traits<char>::length(c.op) - 1])
	{
		case 'x': b = c.ft[0]; return;
		case 'y': b = c.ft[1]; return;
		case 'z': b = c.ft[2]; return;
		case 'w': b = c.ft[3]; return;
		case 'i': b = c.i; return;
		case 'q': b = c.q; return;
		default: b = c.ft[l]; return;
	}
}

// The exact product's binade is 255 or more.
bool ProductTop(u32 a, u32 b)
{
	if (Exp(a) == 0 || Exp(b) == 0)
		return false;
	const u64 m = static_cast<u64>(0x800000u | (a & 0x7FFFFFu)) * (0x800000u | (b & 0x7FFFFFu));
	return Exp(a) + Exp(b) + (m >> 47) >= 382;
}

// The exponent-255 word each shape is about, on one of its lanes.
bool HasTopWord(int shape, u32 a, u32 b, u32 acc, u32 out)
{
	const bool op = Top(a) || Top(b);
	switch (shape)
	{
		case kAddBothTop: return Top(a) && Top(b) && !Top(out);
		case kAddNearFinite: return Top(a) != Top(b) && Exp(Top(a) ? b : a) > 230 && !Top(out);
		case kAddNearTop: return Top(a) != Top(b) && Exp(Top(a) ? b : a) > 230 && Top(out);
		case kAddToTop:
		case kMulToTop: return !op && Top(out);
		case kMulTopFinite: return op && !Top(out);
		case kMulTopTop: return op && Top(out);
		case kMaddCancel: return op;
		case kMaddProdTopAccTop: return ProductTop(a, b) && Top(acc);
		case kMaddProdTopAccFinite: return ProductTop(a, b) && !Top(acc);
		case kMaddMultTopAccFinite: return op && !ProductTop(a, b) && !Top(acc);
		case kMaddMultTopAccTop: return op && !ProductTop(a, b) && Top(acc);
		case kMaddAccTopProdNear: return !op && Top(acc);
		case kMaddToTop: return !op && !Top(acc) && Top(out);
		default: return false;
	}
}

// What the JIT misses today, per row and engine: regenerate from
// DISABLED_JitMatchesConsole, which prints it whole. Clearing a bit is how a fix
// lands.
constexpr u8 kKnownBad[][kEngineCount] = {
	{0x00, 0x3F, 0x3F}, // AddBothTop
	{0x00, 0x0F, 0x0F}, // AddNearFinite
	{0x00, 0x0F, 0x0F}, // AddNearTop
	{0x00, 0x0F, 0x0F}, // AddToTop
	{0x00, 0x0F, 0x0F}, // MulTopFinite
	{0x00, 0x0C, 0x0C}, // MulTopTop
	{0x00, 0x04, 0x04}, // MulToTop
	{0x00, 0x3F, 0x3F}, // MaddCancel
	{0x00, 0x3F, 0x3F}, // MaddProdTopAccTop
	{0x00, 0x3F, 0x3F}, // MaddProdTopAccFinite
	{0x00, 0x0F, 0x0F}, // MaddMultTopAccFinite
	{0x00, 0x07, 0x07}, // MaddMultTopAccTop
	{0x00, 0x0F, 0x0F}, // MaddAccTopProdNear
	{0x00, 0x0F, 0x0F}, // MaddToTop
};

const char* kColName[] = {"lane x", "lane y", "lane z", "lane w", "MAC", "STATUS"};
constexpr u8 kColBit[] = {8, 4, 2, 1, kMacBit, kStatBit};

std::string Describe(Engine e, const VuMagCase& c)
{
	char buf[96];
	std::snprintf(buf, sizeof(buf), "%s row %u %s (%s)", kEngineName[e], c.row, c.op, kVuMagShapeName[c.shape]);
	return buf;
}

} // namespace

TEST(VuOperandMagnitudeConsole, OneRowPerShape)
{
	ASSERT_EQ(std::size(kVuMagCases), static_cast<size_t>(kVuMagShapeCount));
	ASSERT_EQ(std::size(kKnownBad), std::size(kVuMagCases));
	for (int s = 0; s < kVuMagShapeCount; ++s)
	{
		const VuMagCase& c = kVuMagCases[s];
		SCOPED_TRACE(Describe(kMacro, c));
		EXPECT_EQ(c.shape, s);
		ASSERT_NE(c.lanes, 0);
		for (int l = 0; l < 4; ++l)
		{
			if (!(c.lanes & (8 >> l)))
				continue;
			u32 a, b;
			Operands(c, l, a, b);
			EXPECT_TRUE(HasTopWord(c.shape, a, b, c.acc[l], c.out[l])) << "lane " << "xyzw"[l];
		}
		for (int e = 0; e < kEngineCount; ++e)
		{
			if (e != kMacro)
				EXPECT_NE(kKnownBad[s][e] & c.lanes, 0) << kEngineName[e] << ": no miss on the row's own lanes";
		}
	}
}

TEST(VuOperandMagnitudeConsole, KnownMissesOnly)
{
	for (int e = 0; e < kEngineCount; ++e)
	{
		for (size_t r = 0; r < std::size(kVuMagCases); ++r)
		{
			const VuMagCase& c = kVuMagCases[r];
			SCOPED_TRACE(Describe(static_cast<Engine>(e), c));
			const Pair p = RunRow(static_cast<Engine>(e), c, 0xF);
			EXPECT_EQ(Misses(static_cast<Engine>(e), c, p.interp), 0) << "the interpreter no longer matches the console";
			const u8 got = Misses(static_cast<Engine>(e), c, p.jit);
			for (int col = 0; col < 6; ++col)
			{
				SCOPED_TRACE(kColName[col]);
				if (kKnownBad[r][e] & kColBit[col])
					EXPECT_TRUE(got & kColBit[col]) << "now matches the console: regenerate kKnownBad";
				else
					EXPECT_FALSE(got & kColBit[col]) << "new divergence from the console";
			}
		}
	}
}

TEST(VuOperandMagnitudeConsole, DISABLED_JitMatchesConsole)
{
	std::printf("constexpr u8 kKnownBad[][kEngineCount] = {\n");
	for (size_t r = 0; r < std::size(kVuMagCases); ++r)
	{
		const VuMagCase& c = kVuMagCases[r];
		u8 got[kEngineCount];
		for (int e = 0; e < kEngineCount; ++e)
		{
			SCOPED_TRACE(Describe(static_cast<Engine>(e), c));
			const Pair p = RunRow(static_cast<Engine>(e), c, 0xF);
			got[e] = Misses(static_cast<Engine>(e), c, p.jit);
			for (int l = 0; l < 4; ++l)
				EXPECT_EQ(Readback(c.sub, p.jit.w[l]), c.out[l]) << "lane " << "xyzw"[l] << ": needs the wide FMAC";
			EXPECT_EQ(p.jit.mac, c.mac) << "needs the wide FMAC";
			EXPECT_EQ(p.jit.stat, ExpectedStat(static_cast<Engine>(e), c)) << "needs the wide FMAC";
		}
		std::printf("\t{0x%02X, 0x%02X, 0x%02X}, // %s\n", got[0], got[1], got[2], kVuMagShapeName[c.shape]);
	}
	std::printf("};\n");
}

// microVU clamps a single-lane dest field's operands in lane 0 only
// (mVUclamp2's single-lane row). OPMULA and OPMSUB multiply in the lanes they
// read and rotate after, so with .y, .z or .w the live lane is not clamped and
// a host NaN reaches the product. The console's word needs no wide arithmetic:
// the .xyzw field and the COP2 macro path both give it.

namespace {

enum OpCol : u8 { kOpWord = 1, kOpMac = 2, kOpStat = 4 };

// vs the console's lane word and lane MAC, and the interpreter's STATUS (the
// capture ran .xyzw).
u8 OpLaneMisses(const VuOpLaneCase& c, const Obs& o, const Obs& interp)
{
	const u32 lane = 8u >> c.lane;
	u8 m = 0;
	if (Readback(c.sub, o.w[c.lane]) != c.out[c.lane])
		m |= kOpWord;
	if (o.mac != (c.mac & LaneMac(lane)))
		m |= kOpMac;
	if (o.stat != interp.stat)
		m |= kOpStat;
	return m;
}

// Per case, VU0 then VU1, at vuClampMode 4.
constexpr u8 kOpLaneKnownBad[][2] = {
	{0x7, 0x7}, // OPMULA.y
	{0x1, 0x1}, // OPMSUB.y
};

} // namespace

TEST(VuOpSingleLaneClamp, KnownMissesOnly)
{
	ASSERT_EQ(std::size(kOpLaneKnownBad), std::size(kVuOpLaneCases));
	for (size_t k = 0; k < std::size(kVuOpLaneCases); ++k)
	{
		const VuOpLaneCase& c = kVuOpLaneCases[k];
		const u32 lane = 8u >> c.lane;
		const u32 a = c.fs[(c.lane + 1) % 3], b = c.ft[(c.lane + 2) % 3];
		SCOPED_TRACE(::testing::Message() << "row " << c.row << " " << c.op << "." << "xyzw"[c.lane]);
		ASSERT_LT(c.lane, 3) << "lane w reads I";
		EXPECT_TRUE((Top(a) && Exp(b) == 0) || (Top(b) && Exp(a) == 0)) << "the lane is not exponent 255 times zero";
		EXPECT_FALSE(Top(c.out[c.lane]));

		const Pair macro = RunRow(kMacro, c, lane);
		EXPECT_EQ(Readback(c.sub, macro.interp.w[c.lane]), c.out[c.lane]) << "macro interpreter";
		EXPECT_EQ(Readback(c.sub, macro.jit.w[c.lane]), c.out[c.lane]) << "macro JIT";
		for (int vu = 0; vu < 2; ++vu)
		{
			SCOPED_TRACE(vu ? "vu1" : "vu0");
			const Engine e = vu ? kVu1 : kVu0;
			const Pair full = RunRow(e, c, 0xF);
			EXPECT_EQ(Readback(c.sub, full.jit.w[c.lane]), c.out[c.lane]) << ".xyzw JIT";
			const Pair p = RunRow(e, c, lane);
			EXPECT_EQ(OpLaneMisses(c, p.interp, p.interp), 0) << "the interpreter no longer matches the console";
			const u8 got = OpLaneMisses(c, p.jit, p.interp);
			for (u8 col : {kOpWord, kOpMac, kOpStat})
			{
				SCOPED_TRACE(col == kOpWord ? "word" : col == kOpMac ? "MAC" : "STATUS");
				if (kOpLaneKnownBad[k][vu] & col)
					EXPECT_TRUE(got & col) << "now matches the console: regenerate kOpLaneKnownBad";
				else
					EXPECT_FALSE(got & col) << "new divergence from the console";
			}
		}
	}
}

TEST(VuOpSingleLaneClamp, DISABLED_MicroMatchesConsole)
{
	for (const VuOpLaneCase& c : kVuOpLaneCases)
	{
		const u32 lane = 8u >> c.lane;
		std::printf("\t{");
		for (int vu = 0; vu < 2; ++vu)
		{
			SCOPED_TRACE(::testing::Message() << (vu ? "vu1" : "vu0") << " row " << c.row << " " << c.op << "."
				<< "xyzw"[c.lane]);
			const Pair p = RunRow(vu ? kVu1 : kVu0, c, lane);
			EXPECT_EQ(Readback(c.sub, p.jit.w[c.lane]), c.out[c.lane]) << "the live lane is not clamped";
			EXPECT_EQ(p.jit.mac, c.mac & LaneMac(lane));
			EXPECT_EQ(p.jit.stat, p.interp.stat);
			std::printf("0x%X%s", OpLaneMisses(c, p.jit, p.interp), vu ? "" : ", ");
		}
		std::printf("}, // %s.%c\n", c.op, "xyzw"[c.lane]);
	}
}

} // namespace recompiler_tests
