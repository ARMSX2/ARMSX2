// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// Lane w of VOPMULA / VOPMSUB is fs.w * I, scored against the console in COP2
// macro mode and in VU0 and VU1 microprograms, at every vuClampMode. The micro
// rows include the I-bit timing: an op on the I-bit pair itself reads the old I.

#include "harness/EeRecTestHarness.h"
#include "harness/MipsEncode.h"
#include "harness/VuTestHarness.h"

#include "VU.h"

#include <gtest/gtest.h>

#include <cstdio>
#include <iterator>
#include <string>
#include <vector>

#include "autocases_vuopi.h"

using namespace console_vuopi;

namespace recompiler_tests
{
namespace {

constexpr u32 kFs[4] = {0x40000000u, 0x40400000u, 0x40A00000u, 0x40E00000u};  // 2, 3, 5, 7
constexpr u32 kFt[4] = {0x41300000u, 0x41500000u, 0x41880000u, 0x41980000u};  // 11, 13, 17, 19
constexpr u32 kAcc[4] = {0x42C80000u, 0x43480000u, 0x43960000u, 0x43C80000u}; // 100, 200, 300, 400
constexpr u32 kSentinel = 0x5EED5EEDu;
constexpr int kModes = 5;

enum { kValue = 1, kMac = 2, kStat = 4, kIEnd = 8 };
const char* kColName[] = {"value", "mac", "stat", "i_end"};
constexpr u8 kColBit[] = {kValue, kMac, kStat, kIEnd};

int PopCount(u8 v) { return __builtin_popcount(v); }

const char* OpName(u8 op)
{
	switch (op)
	{
		case VOPI_OPMULA: return "opmula";
		case VOPI_OPMSUB: return "opmsub";
		case VOPI_MULI:   return "muli";
		default:          return "mula";
	}
}

// One column-miss set per engine, at one mode.
struct Got
{
	u8 interp, jit;
};

// ---------------------------------------------------------------- macro

// The probe's sequence: VADDA seeds ACC from vf3 and a zero vf7, the status
// flag is cleared, then the op. CTC2 wrote I and Q; here they are seeded.
Got RunMacro(const VuOpiMacroCase& c, int mode)
{
	using namespace mips;
	using namespace mips::ee;
	EeRecTestHarness h;
	h.EnableVu0Capture();
	h.ExpectVu0Divergence();
	h.SetVu0ClampMode(mode);
	h.SeedVu0VfBits(1, kFs[0], kFs[1], kFs[2], kFs[3]);
	h.SeedVu0VfBits(2, kFt[0], kFt[1], kFt[2], kFt[3]);
	h.SeedVu0VfBits(3, kAcc[0], kAcc[1], kAcc[2], kAcc[3]);
	h.SeedVu0VfBits(7, 0, 0, 0, 0);
	h.SeedVu0VfBits(4, 0x44444444u, 0x44444444u, 0x44444444u, 0x44444444u);
	h.SeedVu0Vi(REG_I, c.i);
	h.SeedVu0Vi(REG_Q, c.q);
	u32 op = 0;
	switch (c.op)
	{
		case VOPI_OPMULA: op = VOPMULA_C2(0xF, 1, 2); break;
		case VOPI_OPMSUB: op = VOPMSUB_C2(0xF, 4, 1, 2); break;
		default:          op = VMULA_C2(0xF, 1, 2); break;
	}
	h.LoadProgram({VADDA_C2(0xF, 3, 7), CTC2(0, REG_STATUS_FLAG), op});
	h.Run();

	static const char kLane[4] = {'x', 'y', 'z', 'w'};
	Got g{};
	for (int jit = 0; jit < 2; ++jit)
	{
		u8 m = 0;
		for (int l = 0; l < 4; ++l)
		{
			const u32 out = c.op == VOPI_OPMSUB
				? (jit ? h.GetVu0VfBitsJit(4, kLane[l]) : h.GetVu0VfBitsInterp(4, kLane[l]))
				: (jit ? h.GetVu0AccBitsJit(kLane[l]) : h.GetVu0AccBitsInterp(kLane[l]));
			if (out != c.out[l])
				m |= kValue;
		}
		const u32 mac = (jit ? h.GetVu0ViJit(REG_MAC_FLAG) : h.GetVu0ViInterp(REG_MAC_FLAG)) & 0xFFFFu;
		if (mac != c.mac)
			m |= kMac;
		(jit ? g.jit : g.interp) = m;
	}
	return g;
}

// ---------------------------------------------------------------- micro

constexpr u32 kLowerNop = 0x8000033Cu;
constexpr u32 kT = 12; // the op's pair in the timeline

vu::VuOp Nop() { return vu::VuOp{kLowerNop, vu::VNOP_U()}; }

// The program the console ran for the row, pair for pair.
std::vector<vu::VuOp> MicroProgram(const VuOpiMicroCase& c)
{
	using namespace vu;
	std::vector<VuOp> p;
	static constexpr u32 kLoads[][2] = {{1, 0}, {2, 1}, {3, 2}, {7, 3}, {4, 4}, {5, 4}}; // vf, quadword
	for (const auto& ld : kLoads)
		p.push_back(VuOp{VLQ_L(mask::xyzw, ld[0], 0, static_cast<s16>(ld[1])), VNOP_U()});
	p.insert(p.end(), 8, Nop());
	p.push_back(VuOp{kLowerNop, VADDA_U(mask::xyzw, 3, 7)});
	p.insert(p.end(), 8, Nop());

	std::vector<VuOp> tl(kT + 29, Nop());
	if (c.has_old)
		tl[0] = IBit(VuOp{c.i_old, VNOP_U()});
	switch (c.op)
	{
		case VOPI_OPMULA: tl[kT].upper = VOPMULA_U(mask::xyzw, 1, 2); break;
		case VOPI_OPMSUB: tl[kT].upper = VOPMSUB_U(mask::xyzw, 4, 1, 2); break;
		case VOPI_MULI:   tl[kT].upper = VMULi_U(mask::xyzw, 4, 1); break;
		default:          tl[kT].upper = VMULA_U(mask::xyzw, 1, 2); break;
	}
	if (c.has_new)
	{
		tl[kT + c.d].lower = c.i_new;
		tl[kT + c.d].upper |= bits::I;
	}
	tl[kT + 9].lower = VFMOR_L(1, 0);
	tl[kT + 10].lower = VFSAND_L(2, 0xFFF);
	if (c.op == VOPI_OPMULA || c.op == VOPI_MULA)
		tl[kT + 11].upper = VMADDw_U(mask::xyzw, 4, 7, 0);
	tl[kT + 12].upper = VADDi_U(mask::xyzw, 5, 0);
	tl[kT + 21].lower = VSQ_L(mask::xyzw, 4, 0, 10);
	tl[kT + 22].lower = VSQ_L(mask::xyzw, 5, 0, 12);
	tl[kT + 23].lower = VISW_L(mask::x, 1, 0, 11);
	tl[kT + 24].lower = VISW_L(mask::y, 2, 0, 11);
	tl[kT + 25].lower = VIADDIU_L(3, 0, 0x1234);
	tl[kT + 27].lower = VISW_L(mask::w, 3, 0, 11);
	tl[kT + 28].upper |= bits::E;
	p.insert(p.end(), tl.begin(), tl.end());
	return p;
}

u32 Fnv1a(const std::vector<vu::VuOp>& p)
{
	u32 h = 0x811C9DC5u;
	for (const vu::VuOp& op : p)
	{
		for (u32 w : {op.lower, op.upper})
		{
			for (int k = 0; k < 4; ++k)
			{
				h ^= (w >> (8 * k)) & 0xFFu;
				h *= 0x01000193u;
			}
		}
	}
	return h;
}

Got RunMicro(const VuOpiMicroCase& c, int mode)
{
	VuTestHarness h(c.vu);
	h.SetVuClampMode(mode);
	for (u32 q = 0; q < 16; ++q)
		h.WriteMemU128(q * 16, kSentinel, kSentinel, kSentinel, kSentinel);
	h.WriteMemU128(0, kFs[0], kFs[1], kFs[2], kFs[3]);
	h.WriteMemU128(16, kFt[0], kFt[1], kFt[2], kFt[3]);
	h.WriteMemU128(32, kAcc[0], kAcc[1], kAcc[2], kAcc[3]);
	h.WriteMemU128(48, 0, 0, 0, 0);
	h.TrackMemWindow(0, 256);
	h.SetVi(REG_I, c.i_entry);
	h.LoadProgram(MicroProgram(c));
	h.RunNoDiff();

	Got g{};
	for (int jit = 0; jit < 2; ++jit)
	{
		const auto rd = [&](u32 q, u32 l) { return jit ? h.GetMemU32Jit(q * 16 + l * 4) : h.GetMemU32Interp(q * 16 + l * 4); };
		EXPECT_EQ(rd(11, 3), 0x1234u) << (jit ? "[jit]" : "[interp]") << " the program did not reach its last store";
		u8 m = 0;
		for (u32 l = 0; l < 4; ++l)
		{
			if (rd(10, l) != c.out[l])
				m |= kValue;
		}
		if ((rd(11, 0) & 0xFFFFu) != c.mac)
			m |= kMac;
		if ((rd(11, 1) & 0xFFFFu) != c.stat)
			m |= kStat;
		if (rd(12, 0) != c.i_end)
			m |= kIEnd;
		(jit ? g.jit : g.interp) = m;
	}
	return g;
}

// ---------------------------------------------------------------- scoring

// What this tree does not reproduce, by engine (0 interp, 1 jit) and row, one
// column set per vuClampMode. Not console data: regenerate from
// DISABLED_DumpKnownMisses below. No entry is the OP w lane's multiplicand:
// OPMSUB's stat is the MADD family's missing product sticky, the exp-255 rows
// are the operand-magnitude class (an ACC readback of 7FFFFFFF, MSUB's
// saturated product, MULi 5 * 1e38, ADDi 0 + 0x7F800000 in i_end).
struct Known
{
	u8 jit, row;
	u8 cols[kModes];
};

constexpr Known kMicroKnown[] = {
	{1,   7, {7, 7, 7, 7, 1}},
	{1,   8, {7, 15, 15, 15, 9}},
	{1,  19, {4, 4, 4, 4, 4}},
	{1,  20, {4, 4, 4, 4, 4}},
	{1,  22, {4, 4, 4, 4, 4}},
	{1,  26, {7, 7, 7, 7, 7}},
	{1,  27, {7, 15, 15, 15, 15}},
	{1,  45, {7, 7, 7, 7, 1}},
	{1,  46, {7, 15, 15, 15, 8}},
	{1,  65, {0, 8, 8, 8, 8}},
	{1,  83, {7, 7, 7, 7, 1}},
	{1,  84, {7, 15, 15, 15, 9}},
	{1,  95, {4, 4, 4, 4, 4}},
	{1,  96, {4, 4, 4, 4, 4}},
	{1,  98, {4, 4, 4, 4, 4}},
	{1, 102, {7, 7, 7, 7, 7}},
	{1, 103, {7, 15, 15, 15, 15}},
	{1, 121, {7, 7, 7, 7, 1}},
	{1, 122, {7, 15, 15, 15, 8}},
	{1, 141, {0, 8, 8, 8, 8}},
};

u8 KnownCols(const Known* k, size_t n, int mode, int jit, int row)
{
	for (size_t i = 0; i < n; ++i)
	{
		if (k[i].jit == jit && k[i].row == row)
			return k[i].cols[mode];
	}
	return 0;
}

template <typename Case, typename RunFn, typename NameFn>
void Score(const Case* cases, int count, const Known* known, size_t known_count, RunFn run, NameFn name)
{
	int expected = 0, missed = 0;
	for (size_t i = 0; i < known_count; ++i)
		for (int mode = 0; mode < kModes; ++mode)
			expected += PopCount(known[i].cols[mode]);
	for (int mode = 0; mode < kModes; ++mode)
	{
		for (int i = 0; i < count; ++i)
		{
			const Got g = run(cases[i], mode);
			for (int jit = 0; jit < 2; ++jit)
			{
				const u8 got = jit ? g.jit : g.interp;
				const u8 want = KnownCols(known, known_count, mode, jit, i);
				missed += PopCount(got);
				for (int col = 0; col < 4; ++col)
				{
					SCOPED_TRACE(::testing::Message() << "vuClampMode " << mode << " row " << i << " ["
													  << (jit ? "jit" : "interp") << "] " << kColName[col] << ": " << name(cases[i]));
					if (want & kColBit[col])
						EXPECT_TRUE(got & kColBit[col]) << "now matches the console: regenerate the known misses";
					else
						EXPECT_FALSE(got & kColBit[col]) << "new divergence from the console";
				}
			}
		}
	}
	EXPECT_EQ(missed, expected);
}

std::string MicroName(const VuOpiMicroCase& c)
{
	static const char* kKind[] = {"value", "timing", "old-only", "no-ibit"};
	char buf[96];
	std::snprintf(buf, sizeof(buf), "vu%d %s %s I_old %08X I_new %08X d %+d", c.vu, OpName(c.op), kKind[c.kind],
		c.i_old, c.i_new, c.d);
	return buf;
}

} // namespace

TEST(VuOpWLaneConsole, MacroMatchesConsole)
{
	Score(kVuOpiMacroCases, kVuOpiMacroCaseCount, nullptr, 0, RunMacro,
		[](const VuOpiMacroCase& c) { return std::string(c.what); });
}

TEST(VuOpWLaneConsole, MicroMatchesConsole)
{
	Score(kVuOpiMicroCases, kVuOpiMicroCaseCount, kMicroKnown, std::size(kMicroKnown), RunMicro, MicroName);
}

TEST(VuOpWLaneConsole, MicroProgramsAreTheMeasuredOnes)
{
	for (int i = 0; i < kVuOpiMicroCaseCount; ++i)
	{
		const VuOpiMicroCase& c = kVuOpiMicroCases[i];
		const std::vector<vu::VuOp> p = MicroProgram(c);
		EXPECT_EQ(p.size(), c.npairs) << MicroName(c);
		EXPECT_EQ(Fnv1a(p), c.prog_hash) << MicroName(c);
	}
}

// The rows separate what they are scored on: lane w moves with I and with the
// I-bit's position, xyz and the MULA control do not.
TEST(VuOpWLaneConsole, ConsoleRowsSeparate)
{
	const auto find = [](u8 vu, u8 op, u8 kind, int d) -> const VuOpiMicroCase& {
		for (const VuOpiMicroCase& c : kVuOpiMicroCases)
			if (c.vu == vu && c.op == op && c.kind == kind && c.d == d)
				return c;
		ADD_FAILURE() << "no row";
		return kVuOpiMicroCases[0];
	};
	for (u8 vu : {0, 1})
	{
		for (u8 op : {VOPI_OPMULA, VOPI_OPMSUB})
		{
			const VuOpiMicroCase& before = find(vu, op, VOPI_TIMING, -1);
			const VuOpiMicroCase& same = find(vu, op, VOPI_TIMING, 0);
			EXPECT_NE(before.out[3], same.out[3]) << "vu" << int(vu) << " " << OpName(op);
			for (int l = 0; l < 3; ++l)
				EXPECT_EQ(before.out[l], same.out[l]);
		}
	}
	// Macro rows come in Q pairs, six I values per op, I = 0 first.
	int w_moved = 0;
	for (int i = 0; i < kVuOpiMacroCaseCount; i += 2)
	{
		const VuOpiMacroCase& c = kVuOpiMacroCases[i];
		const VuOpiMacroCase& q = kVuOpiMacroCases[i + 1];
		const VuOpiMacroCase& i0 = kVuOpiMacroCases[i - i % 12];
		ASSERT_EQ(c.i, q.i);
		ASSERT_NE(c.q, q.q);
		ASSERT_EQ(i0.i, 0u);
		for (int l = 0; l < 4; ++l)
			EXPECT_EQ(c.out[l], q.out[l]) << c.what << ": Q moved lane " << l;
		for (int l = 0; l < 3; ++l)
			EXPECT_EQ(c.out[l], i0.out[l]) << c.what << ": I moved lane " << l;
		if (c.op != VOPI_MULA && c.i != 0)
			w_moved += c.out[3] != i0.out[3];
	}
	EXPECT_EQ(w_moved, 10) << "a nonzero I left lane w where I = 0 put it";
}

// Prints kMicroKnown, and the macro rows' misses (none today).
TEST(VuOpWLaneConsole, DISABLED_DumpKnownMisses)
{
	const auto dump = [](const char* name, auto cases, int count, auto run) {
		std::vector<Got> got[kModes];
		for (int mode = 0; mode < kModes; ++mode)
			for (int i = 0; i < count; ++i)
				got[mode].push_back(run(cases[i], mode));
		std::printf("constexpr Known %s[] = {\n", name);
		int total = 0;
		for (int jit = 0; jit < 2; ++jit)
		{
			for (int i = 0; i < count; ++i)
			{
				u8 m[kModes];
				bool any = false;
				for (int mode = 0; mode < kModes; ++mode)
				{
					m[mode] = jit ? got[mode][i].jit : got[mode][i].interp;
					any |= m[mode] != 0;
					total += PopCount(m[mode]);
				}
				if (any)
					std::printf("\t{%d, %3d, {%u, %u, %u, %u, %u}},\n", jit, i, m[0], m[1], m[2], m[3], m[4]);
			}
		}
		std::printf("}; // %d column misses\n", total);
	};
	dump("kMacroKnown", kVuOpiMacroCases, kVuOpiMacroCaseCount, RunMacro);
	dump("kMicroKnown", kVuOpiMicroCases, kVuOpiMicroCaseCount, RunMicro);
}

} // namespace recompiler_tests
