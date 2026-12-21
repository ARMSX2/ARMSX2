// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// VU0 macro FMAC results at the top of the range, at vuClampMode 3 and 4.
//
// A PS2 float has no infinity and no NaN: exponent 255 holds ordinary numbers
// up to 0x7FFFFFFF. The host reads those words as infinities and NaNs, so a
// plain add, subtract or multiply that meets one, or that overflows, returns
// something the console never does. At vuClampMode 3 the recompiler runs the
// plain operation, tests the written lanes of the result (and the product of
// a multiply-add) for a magnitude at or above 0x7F7FFFFF, and on a hit puts
// the exact model's word, the interpreter's, in the lanes that failed. On every
// in-range row below the host value under the default rounding and flush
// settings is the console's, so all the values here are. That is a claim about
// these rows, not every in-range input: the adder's guard bits and the
// multiplier's deficit still differ in the last bit, as at the modes below,
// and a lane that does not hit keeps the host's word whatever its neighbours
// do.
//
// autocases_vu0range.h is the console's answer for 130 macro add, subtract,
// multiply, multiply-add and multiply-subtract rows at and near the top of the
// range. The value words are asserted in all four lanes, written or not, and
// the MAC and STATUS flags in their sign and zero bits. The overflow and
// underflow bits are not modelled at this mode and are not asserted.
//
// At vuClampMode 4 the same check runs after mode 4's own in-range
// arithmetic, and a lane that hits also takes the model's MAC O bit and, for
// a multiply-add, the sticky bits its product sets. There the console rows are
// asserted in every bit of MAC and STATUS, with the few rows where an
// in-range lane differs listed below with the reason.
//
// The rows after the console table have no console answer. They are scored
// against the interpreter, which matches the console on every range row there
// is, or against its multiply-accumulate model where the console has not been
// asked.

#include "harness/EeRecTestHarness.h"
#include "harness/MipsEncode.h"

#include "EeFpuModel.h"
#include "VU.h"

#include <gtest/gtest.h>

#include <cstdio>
#include <random>
#include <vector>

#include "autocases_vu0range.h"

// iCOP2-arm64.cpp: how many times the exact path has run.
u32 cop2TestRangeExactCalls();

using namespace console_vu0range;

namespace recompiler_tests {

using namespace mips;
using namespace mips::ee;

namespace {

constexpr int kMode = 3;
constexpr int kExactMode = 4;

// MAC: Z in bits 0-3, S in 4-7. STATUS: Z, S and their stickies ZS, SS.
constexpr u32 kMacSignZero = 0x00FFu;
constexpr u32 kStatSignZero = 0x00C3u;

// A multiply-add's multiply stage sets the sticky bits on its own, from the
// product: a zero or negative product leaves ZS or SS set whatever the sum
// is. No mode of the recompiler models that stage's flags, so on those rows
// only the current Z and S are asserted. Rows 46, 77, 82 and 83 of the table are
// where it shows.
constexpr u32 kStatSignZeroCurrent = 0x0003u;

bool MultiplyAccumulates(u32 word)
{
	u32 index = word & 0x3Fu;
	if (index >= 0x3Cu)
		index = (((word >> 6) & 0x1Fu) << 2) | (index & 3u);
	return (index >= 0x08u && index <= 0x0Fu) || index == 0x21u || index == 0x23u || index == 0x25u ||
		   index == 0x27u || index == 0x29u || index == 0x2Du;
}

u32 StatMask(const Vu0RangeCase& c)
{
	return MultiplyAccumulates(c.word) ? kStatSignZeroCurrent : kStatSignZero;
}

constexpr u32 VSUBA_C2(u32 m, u32 fs, u32 ft) { return COP2_FMAC(m, 0x2C >> 2, fs, ft, 0x3C); }
constexpr u32 VADDA_C2(u32 m, u32 fs, u32 ft) { return COP2_FMAC(m, 0x28 >> 2, fs, ft, 0x3C); }

struct Observed
{
	u32 out[4];
	u32 mac, stat;
};

// Runs the probe's sequence for one row on the recompiler. The flags are
// read with CFC2 right after the instruction, as the probe reads them, which
// matters where a VMADD follows to bring ACC out.
Observed RunRow(const Vu0RangeCase& c, int mode)
{
	EeRecTestHarness h;
	h.SetVu0ClampMode(mode);
	h.EnableVu0Capture();
	h.EnableCop1();
	h.SeedVu0VfBits(1, c.a[0], c.a[1], c.a[2], c.a[3]);
	h.SeedVu0VfBits(2, c.b[0], c.b[1], c.b[2], c.b[3]);
	h.SeedVu0VfBits(3, c.acc, c.acc, c.acc, c.acc);
	h.SeedVu0VfBits(4, c.a[0], c.a[1], c.a[2], c.a[3]);
	h.SeedVu0VfBits(5, c.b[0], c.b[1], c.b[2], c.b[3]);
	h.SeedVu0VfBits(6, 0x12345678u, 0x12345678u, 0x12345678u, 0x12345678u);
	h.SeedVu0VfBits(10, 0x3F800000u, 0x3F800000u, 0x3F800000u, 0x3F800000u);
	h.SeedVu0VfBits(11, 0x80000000u, 0x80000000u, 0x80000000u, 0x80000000u);
	h.SeedVu0VfBits(12, 0, 0, 0, 0);
	if (c.seq == VR_I)
		h.SeedVu0Vi(REG_I, c.acc);
	if (c.seq == VR_Q)
		h.SeedVu0Vi(REG_Q, c.acc);

	std::vector<u32> p;
	if (c.seq == VR_RANGE)
	{
		p.push_back(CTC2(0, REG_STATUS_FLAG));
		p.push_back(VADDA_C2(0xF, 3, 12));
	}
	else
	{
		p.push_back(VSUBA_C2(0xF, 0, 0));
		p.push_back(CTC2(0, REG_STATUS_FLAG));
	}
	p.push_back(c.word);
	p.push_back(CFC2(reg::t0, REG_MAC_FLAG));
	p.push_back(CFC2(reg::t1, REG_STATUS_FLAG));
	if (c.seq == VR_MULA || c.seq == VR_VA)
		p.push_back(VMADD_C2(0xF, 6, 11, 10));
	h.LoadProgram(p);
	h.RunJitNoDiff();

	const u32 reg = (c.seq == VR_RANGE) ? 4 : (c.seq == VR_MASK || c.seq == VR_MULA || c.seq == VR_VA) ? 6 : 3;
	Observed o{};
	for (int l = 0; l < 4; l++)
		o.out[l] = h.GetVu0VfBitsJit(reg, "xyzw"[l]);
	o.mac = h.GetGprJit(reg::t0) & 0xFFFFu;
	o.stat = h.GetGprJit(reg::t1) & 0xFFFFu;
	return o;
}

int ValueMisses(const Vu0RangeCase& c, const Observed& o)
{
	int n = 0;
	for (int l = 0; l < 4; l++)
		n += o.out[l] != c.out[l];
	return n;
}

bool SignZeroMiss(const Vu0RangeCase& c, const Observed& o)
{
	return ((o.mac ^ c.mac) & kMacSignZero) || ((o.stat ^ c.stat) & StatMask(c));
}

bool OverUnderMiss(const Vu0RangeCase& c, const Observed& o)
{
	return ((o.mac ^ c.mac) & ~kMacSignZero & 0xFFFFu) || ((o.stat ^ c.stat) & 0x030Cu);
}

} // namespace

TEST(Vu0MacroRangeLevelConsole, LevelThreeMatchesConsole)
{
	ASSERT_GT(kVu0RangeCaseCount, 0);
	for (int i = 0; i < kVu0RangeCaseCount; i++)
	{
		const Vu0RangeCase& c = kVu0RangeCases[i];
		SCOPED_TRACE(c.what);
		const Observed o = RunRow(c, kMode);
		for (int l = 0; l < 4; l++)
		{
			EXPECT_EQ(o.out[l], c.out[l]) << "lane " << "xyzw"[l] << std::hex
				<< " console 0x" << c.out[l] << " recompiler 0x" << o.out[l];
		}
		EXPECT_EQ(o.mac & kMacSignZero, c.mac & kMacSignZero) << std::hex << "MAC console 0x" << c.mac << " recompiler 0x" << o.mac;
		EXPECT_EQ(o.stat & StatMask(c), c.stat & StatMask(c)) << std::hex << "STATUS console 0x" << c.stat << " recompiler 0x" << o.stat;
	}
}

namespace {

// The rows where mode 4 still differs from the console, and the bits it is
// allowed to differ in. Every one is a lane that does not reach the top of the
// range, so it keeps mode 4's in-range arithmetic, which models neither of
// these. The excused bits must still differ, so that a model of either trips
// the test rather than leaving the allowance standing.
struct Excused
{
	int row;
	u32 mac, stat;
	const char* why;
};

constexpr u32 kMacU = 0x0F00u;
constexpr u32 kStatU = 0x0104u;       // U and US
constexpr u32 kStatProduct = 0x01C0u; // ZS, SS, US

const Excused kExcused[] = {
	{40, kMacU, kStatU, "an add that underflows: mode 4 has no U for the adder"},
	{41, kMacU, kStatU, "an add that underflows: mode 4 has no U for the adder"},
	{42, kMacU, kStatU, "a subtract that underflows: mode 4 has no U for the adder"},
	{43, kMacU, kStatU, "a subtract that underflows: mode 4 has no U for the adder"},
	{71, kMacU, kStatU, "an add that underflows: mode 4 has no U for the adder"},
	{46, 0, kStatProduct, "a multiply-add's product underflows: the multiply stage's sticky bits"},
	{47, 0, kStatProduct, "a multiply-add's product underflows: the multiply stage's sticky bits"},
	{82, 0, kStatProduct, "a multiply-add's product underflows: the multiply stage's sticky bits"},
	{83, 0, kStatProduct, "a multiply-subtract's product underflows: the multiply stage's sticky bits"},
};

const Excused* ExcusedRow(int row)
{
	for (const Excused& e : kExcused)
		if (e.row == row)
			return &e;
	return nullptr;
}

} // namespace

// Every console row at mode 4: the four words, all of MAC and all of STATUS,
// apart from the bits kExcused names on its rows.
TEST(Vu0MacroRangeLevelConsole, LevelFourMatchesConsole)
{
	ASSERT_GT(kVu0RangeCaseCount, 0);
	for (int i = 0; i < kVu0RangeCaseCount; i++)
	{
		const Vu0RangeCase& c = kVu0RangeCases[i];
		SCOPED_TRACE(c.what);
		const Observed o = RunRow(c, kExactMode);
		for (int l = 0; l < 4; l++)
		{
			EXPECT_EQ(o.out[l], c.out[l]) << "lane " << "xyzw"[l] << std::hex
				<< " console 0x" << c.out[l] << " recompiler 0x" << o.out[l];
		}
		const Excused* e = ExcusedRow(i);
		const u32 macSkip = e ? e->mac : 0u, statSkip = e ? e->stat : 0u;
		EXPECT_EQ(o.mac & ~macSkip, c.mac & ~macSkip) << std::hex << "MAC console 0x" << c.mac << " recompiler 0x" << o.mac;
		EXPECT_EQ(o.stat & ~statSkip, c.stat & ~statSkip) << std::hex << "STATUS console 0x" << c.stat << " recompiler 0x" << o.stat;
		if (e)
		{
			SCOPED_TRACE(e->why);
			EXPECT_NE(((o.mac ^ c.mac) & macSkip) | ((o.stat ^ c.stat) & statSkip), 0u)
				<< "an excused row now matches the console: take it out of kExcused";
		}
	}
}

// Multiply-add and multiply-subtract with an ordinary accumulator and a
// product that overflows. The host product saturates at FLT_MAX, an ordinary
// number, and the accumulate can pull the sum back into range, so the result
// alone shows nothing. The expected words are MODEL-DERIVED, not captured:
// EeFpuModel::MulAccumulate, whose rule is that an overflowing product ends
// the instruction saturated without reading the accumulator. Every console row
// with an overflowing product has an accumulator of zero or exponent 255.
// At mode 4 MAC and STATUS are the interpreter's too, O and the product's
// sticky bits included.
TEST(Vu0MacroRangeLevelConsole, ProductOverflowWithAnOrdinaryAccumulatorFollowsTheModel)
{
	struct Case
	{
		bool sub;
		u32 acc, fs, ft;
	};
	const Case kCases[] = {
		{false, 0xFF7FFFFFu, 0x7F7FFFFFu, 0x40800000u}, // -FLT_MAX + FLT_MAX*4
		{false, 0xFF7FFFFFu, 0x7F7FFFFFu, 0x40000000u}, // -FLT_MAX + FLT_MAX*2, product 7FFFFFFF in range
		{false, 0xFF000000u, 0x7F000000u, 0x40800000u}, // -2^127 + 2^127*4
		{false, 0xFF000000u, 0x7F000000u, 0x40400000u}, // -2^127 + 2^127*3, product in exponent 255
		{true, 0x7F7FFFFFu, 0x7F7FFFFFu, 0x40800000u},  // FLT_MAX - FLT_MAX*4
		{true, 0x7F000000u, 0x7F000000u, 0x40000000u},  // 2^127 - 2^127*2
	};
	for (const Case& k : kCases)
	{
		const u32 want = EeFpuModel::MulAccumulate(k.acc, k.fs, k.ft, k.sub).result.bits;
		const Vu0RangeCase c = {VR_RANGE, k.sub ? VMSUB_C2(0xF, 4, 1, 2) : VMADD_C2(0xF, 4, 1, 2), 0xF,
			{k.fs, k.fs, k.fs, k.fs}, {k.ft, k.ft, k.ft, k.ft}, k.acc, {want, want, want, want}, 0, 0, "model"};
		SCOPED_TRACE(::testing::Message() << (k.sub ? "VMSUB" : "VMADD") << std::hex << " acc 0x" << k.acc
										  << " fs 0x" << k.fs << " ft 0x" << k.ft << " model 0x" << want);
		// The flags the model gives, as the interpreter writes them: the
		// sequence's VADDA of acc + 0 first, then the instruction, whose
		// product adds its own sticky bits.
		const EeFpuModel::Accumulate m = EeFpuModel::MulAccumulate(k.acc, k.fs, k.ft, k.sub);
		const u32 seed = ((k.acc >> 31) ? 0x2u : 0u) | ((k.acc & 0x7FFFFFFFu) ? 0u : 0x1u);
		const u32 cause = ((m.result.bits >> 31) ? 0x2u : 0u) |
			(m.result.overflow ? 0x8u : m.result.underflow ? 0x5u : (m.result.bits & 0x7FFFFFFFu) ? 0u : 0x1u);
		const u32 product = ((m.product.bits >> 31) ? 0x2u : 0u) |
			(m.product.overflow ? 0x8u : m.product.underflow ? 0x5u : (m.product.bits & 0x7FFFFFFFu) ? 0u : 0x1u);
		u32 wantMac = 0;
		for (int b = 0; b < 4; b++)
			wantMac |= (cause & (1u << b)) ? (0xFu << (4 * b)) : 0u;
		const u32 wantStat = cause | ((seed | cause | product) << 6);
		for (int mode : {kMode, kExactMode})
		{
			SCOPED_TRACE(::testing::Message() << "vuClampMode " << mode);
			const Observed o = RunRow(c, mode);
			for (int l = 0; l < 4; l++)
				EXPECT_EQ(o.out[l], want) << "lane " << "xyzw"[l];
			const u32 s = (want >> 31) ? 0xF0u : 0u;
			const u32 z = (want & 0x7FFFFFFFu) ? 0u : 0x0Fu;
			EXPECT_EQ(o.mac & kMacSignZero, s | z);
			if (mode == kExactMode)
			{
				EXPECT_EQ(o.mac, wantMac) << std::hex << "MAC model 0x" << wantMac << " recompiler 0x" << o.mac;
				EXPECT_EQ(o.stat, wantStat) << std::hex << "STATUS model 0x" << wantStat << " recompiler 0x" << o.stat;
			}
		}
	}
}

namespace {

// Lanes that hit and one that does not, per operand: x meets 2^128, y a NaN
// pattern, z the most negative word, w only small exact numbers. Q and I are
// exponent-255 words.
constexpr u32 kFsLanes[4] = {0x7F800000u, 0x3F800000u, 0xFFFFFFFFu, 0x40000000u};
constexpr u32 kFtLanes[4] = {0x3F800000u, 0x7FC00000u, 0x40000000u, 0x3F000000u};
constexpr u32 kAccLanes[4] = {0xFF800000u, 0x3F800000u, 0x7F7FFFFFu, 0x40400000u};
constexpr u32 kQ = 0x7F800001u;
constexpr u32 kI = 0xFF800000u;

struct Op
{
	const char* name;
	bool special2;
	u32 index;
};

const Op kOps[] = {
	{"ADD", false, 0x28}, {"SUB", false, 0x2C}, {"MUL", false, 0x2A}, {"MADD", false, 0x29}, {"MSUB", false, 0x2D},
	{"ADDx", false, 0x00}, {"SUBy", false, 0x05}, {"MULz", false, 0x1A}, {"MADDw", false, 0x0B},
	{"MSUBx", false, 0x0C}, {"MADDy", false, 0x09}, {"MSUBw", false, 0x0F},
	{"ADDq", false, 0x20}, {"SUBi", false, 0x26}, {"MULq", false, 0x1C}, {"MULi", false, 0x1E},
	{"MADDq", false, 0x21}, {"MADDi", false, 0x23}, {"MSUBq", false, 0x25}, {"MSUBi", false, 0x27},
	{"OPMSUB", false, 0x2E},
	{"ADDA", true, 0x28}, {"SUBA", true, 0x2C}, {"MULA", true, 0x2A}, {"MADDA", true, 0x29}, {"MSUBA", true, 0x2D},
	{"ADDAy", true, 0x01}, {"SUBAz", true, 0x06}, {"MULAx", true, 0x18}, {"MADDAw", true, 0x0B},
	{"MADDAx", true, 0x08}, {"MSUBAy", true, 0x0D},
	{"ADDAi", true, 0x22}, {"SUBAq", true, 0x24}, {"MULAq", true, 0x1C}, {"MULAi", true, 0x1E},
	{"MADDAq", true, 0x21}, {"MADDAi", true, 0x23}, {"MSUBAq", true, 0x25}, {"MSUBAi", true, 0x27},
	{"OPMULA", true, 0x2E},
};

u32 Encode(const Op& op, u32 mask, u32 fd, u32 fs, u32 ft)
{
	if (op.special2)
		return COP2_FMAC(mask, op.index >> 2, fs, ft, 0x3Cu | (op.index & 3u));
	return COP2_FMAC(mask, fd, fs, ft, op.index);
}

// What a form computes, by its opcode index as kOps gives it.
enum class FmacKind { Add, Sub, Mul, MAdd, MSub };

FmacKind KindOf(const Op& op)
{
	const u32 i = op.index;
	if (i == 0x2E)
		return op.special2 ? FmacKind::Mul : FmacKind::MSub;
	if (i == 0x28 || i == 0x20 || i == 0x22 || i < 0x04) return FmacKind::Add;
	if (i == 0x2C || i == 0x24 || i == 0x26 || (i >= 0x04 && i < 0x08)) return FmacKind::Sub;
	if (i == 0x29 || i == 0x21 || i == 0x23 || (i >= 0x08 && i < 0x0C)) return FmacKind::MAdd;
	if (i == 0x2D || i == 0x25 || i == 0x27 || (i >= 0x0C && i < 0x10)) return FmacKind::MSub;
	return FmacKind::Mul;
}

void SeedLanes(EeRecTestHarness& h)
{
	h.SeedVu0VfBits(1, kFsLanes[0], kFsLanes[1], kFsLanes[2], kFsLanes[3]);
	h.SeedVu0VfBits(2, kFtLanes[0], kFtLanes[1], kFtLanes[2], kFtLanes[3]);
	h.SeedVu0VfBits(3, 0x12345678u, 0x12345678u, 0x12345678u, 0x12345678u);
	h.SeedVu0AccBits(kAccLanes[0], kAccLanes[1], kAccLanes[2], kAccLanes[3]);
	h.SeedVu0Vi(REG_Q, kQ);
	h.SeedVu0Vi(REG_I, kI);
}

// Values of vf1-vf6 and ACC, and the MAC's sign and zero bits, against the
// interpreter. At mode 4 all of MAC and STATUS as well: the seeded lanes that do
// not hit hold small exact numbers, where mode 4's in-range flags are the
// interpreter's.
void ExpectSameAsInterpreter(const EeRecTestHarness& h, int mode, u32 statSkip = 0)
{
	for (u32 vf = 1; vf <= 6; vf++)
	{
		for (char l : {'x', 'y', 'z', 'w'})
		{
			EXPECT_EQ(h.GetVu0VfBitsJit(vf, l), h.GetVu0VfBitsInterp(vf, l))
				<< "vf" << vf << "." << l << std::hex << " interpreter 0x" << h.GetVu0VfBitsInterp(vf, l)
				<< " recompiler 0x" << h.GetVu0VfBitsJit(vf, l);
		}
	}
	for (char l : {'x', 'y', 'z', 'w'})
	{
		EXPECT_EQ(h.GetVu0AccBitsJit(l), h.GetVu0AccBitsInterp(l))
			<< "ACC." << l << std::hex << " interpreter 0x" << h.GetVu0AccBitsInterp(l)
			<< " recompiler 0x" << h.GetVu0AccBitsJit(l);
	}
	EXPECT_EQ(h.GetVu0ViJit(REG_MAC_FLAG) & kMacSignZero, h.GetVu0ViInterp(REG_MAC_FLAG) & kMacSignZero);
	if (mode == kExactMode)
	{
		EXPECT_EQ(h.GetVu0ViJit(REG_MAC_FLAG) & 0xFFFFu, h.GetVu0ViInterp(REG_MAC_FLAG) & 0xFFFFu) << "MAC";
		EXPECT_EQ(h.GetVu0ViJit(REG_STATUS_FLAG) & 0xFFFFu & ~statSkip,
			h.GetVu0ViInterp(REG_STATUS_FLAG) & 0xFFFFu & ~statSkip) << "STATUS";
	}
}

} // namespace

// Every form, with the destination apart from its sources and on top of each
// of them, at a full mask and at partial ones. A destination that is also a
// source must still be read whole when the exact path runs.
TEST(Vu0MacroRangeLevelConsole, EveryFormAnyDestinationAnyMask)
{
	struct Regs
	{
		const char* name;
		u32 fd, fs, ft;
	};
	const Regs kRegs[] = {{"apart", 3, 1, 2}, {"fd=fs", 1, 1, 2}, {"fd=ft", 2, 1, 2}};
	for (int mode : {kMode, kExactMode})
	{
		for (const Op& op : kOps)
		{
			for (u32 mask : {0xFu, 0xEu, 0xAu, 0x4u, 0x1u})
			{
				for (const Regs& r : kRegs)
				{
					if (op.special2 && r.fd != 3)
						continue;
					SCOPED_TRACE(::testing::Message() << "vuClampMode " << mode << " " << op.name << " mask 0x"
													  << std::hex << mask << " " << r.name);
					EeRecTestHarness h;
					h.SetVu0ClampMode(mode);
					h.EnableVu0Capture();
					h.EnableCop1();
					h.ExpectVu0Divergence();
					SeedLanes(h);
					h.LoadProgram({Encode(op, mask, r.fd, r.fs, r.ft)});
					h.Run();
					// A multiply-add's product sets sticky bits of its own, which
					// mode 4 takes from the model on a lane that hits only:
					// OPMSUB's lane w, a zero product, does not hit.
					const FmacKind k = KindOf(op);
					const bool acc = k == FmacKind::MAdd || k == FmacKind::MSub;
					ExpectSameAsInterpreter(h, mode, acc ? kStatProduct : 0u);
				}
			}
		}
	}
}

// A lane the instruction does not write never sends it to the exact path, and
// keeps its old word. Lanes x, y and z of the seeded operands all hit; w does
// not. The controls write one of the hitting lanes and must run it once.
TEST(Vu0MacroRangeLevelConsole, AnUnwrittenLaneNeverRunsTheExactPath)
{
	struct Row
	{
		const char* name;
		u32 word;
		u32 calls;
	};
	const Row kRows[] = {
		{"ADD.w", VADD_C2(0x1, 3, 1, 2), 0},
		{"MUL.w", VMUL_C2(0x1, 3, 1, 2), 0},
		{"MADD.w", VMADD_C2(0x1, 3, 1, 2), 0},
		{"SUBA.w", COP2_FMAC(0x1, 0x2C >> 2, 1, 2, 0x3C), 0},
		{"MSUBA.w", COP2_FMAC(0x1, 0x2D >> 2, 1, 2, 0x3D), 0},
		{"ADD nothing", VADD_C2(0x0, 3, 1, 2), 0},
		{"ADD.xw", VADD_C2(0x9, 3, 1, 2), 1},
		{"MUL.zw", VMUL_C2(0x3, 3, 1, 2), 1},
		{"MADD.y", VMADD_C2(0x4, 3, 1, 2), 1},
	};
	for (int mode : {kMode, kExactMode})
	{
		for (const Row& r : kRows)
		{
			SCOPED_TRACE(::testing::Message() << "vuClampMode " << mode << " " << r.name);
			EeRecTestHarness h;
			h.SetVu0ClampMode(mode);
			h.EnableVu0Capture();
			h.EnableCop1();
			SeedLanes(h);
			h.LoadProgram({r.word});
			const u32 before = cop2TestRangeExactCalls();
			h.RunJitNoDiff();
			EXPECT_EQ(cop2TestRangeExactCalls() - before, r.calls);
			const u32 mask = (r.word >> 21) & 0xFu;
			const bool toAcc = (r.word & 0x3Cu) == 0x3Cu;
			for (int l = 0; l < 4; l++)
			{
				if (mask & (8u >> l))
					continue;
				const char lane = "xyzw"[l];
				if (toAcc)
					EXPECT_EQ(h.GetVu0AccBitsJit(lane), kAccLanes[l]) << "ACC." << lane;
				else
					EXPECT_EQ(h.GetVu0VfBitsJit(3, lane), 0x12345678u) << "vf3." << lane;
			}
		}
	}
}

// A lane that does not hit keeps the plain host word, whatever its neighbours
// do. Lane y of each instruction is an ordinary case where the exact model and
// the host differ in the last bit: 1.0 - 2^-30 chops to 3F7FFFFF on the host,
// and the VU's adder drops the operand 30 places down to give 3F800000. Lane
// x hits (2^128 against 1.0) in the first run and not in the second, and y
// must be the same word in both.
TEST(Vu0MacroRangeLevelConsole, ALaneThatDoesNotHitKeepsTheHostWord)
{
	struct Row
	{
		const char* name;
		u32 word;
		u32 accY; // ACC.y, read by the multiply-add rows
		u32 fsY, ftY;
	};
	const Row kRows[] = {
		{"SUB.xy", VSUB_C2(0xC, 3, 1, 2), 0, 0x3F800000u, 0x30800000u},
		{"ADD.xy", VADD_C2(0xC, 3, 1, 2), 0, 0x3F800000u, 0xB0800000u},
		{"MADD.xy", VMADD_C2(0xC, 3, 1, 2), 0x3F800000u, 0x30800000u, 0xBF800000u},
		{"MSUB.xy", VMSUB_C2(0xC, 3, 1, 2), 0x3F800000u, 0x30800000u, 0x3F800000u},
	};
	for (const Row& r : kRows)
	{
		SCOPED_TRACE(r.name);
		u32 y[2] = {};
		for (int hit = 0; hit < 2; hit++)
		{
			EeRecTestHarness h;
			h.SetVu0ClampMode(kMode);
			h.EnableVu0Capture();
			h.EnableCop1();
			h.SeedVu0VfBits(1, hit ? 0x7F800000u : 0x3F800000u, r.fsY, 0x3F800000u, 0x3F800000u);
			h.SeedVu0VfBits(2, 0x3F800000u, r.ftY, 0x3F800000u, 0x3F800000u);
			h.SeedVu0VfBits(3, 0x12345678u, 0x12345678u, 0x12345678u, 0x12345678u);
			h.SeedVu0AccBits(0, r.accY, 0, 0);
			h.LoadProgram({r.word});
			const u32 before = cop2TestRangeExactCalls();
			h.RunJitNoDiff();
			EXPECT_EQ(cop2TestRangeExactCalls() - before, static_cast<u32>(hit)) << "hit " << hit;
			y[hit] = h.GetVu0VfBitsJit(3, 'y');
			if (hit)
				EXPECT_EQ(h.GetVu0VfBitsJit(3, 'x') & 0x7F800000u, 0x7F800000u) << "x is the model's word";
		}
		EXPECT_EQ(y[1], y[0]);
		EXPECT_EQ(y[0], 0x3F7FFFFFu) << "the plain host word";
	}
}

// At mode 4 a lane that does not hit keeps mode 4's own word and flags,
// whatever its neighbours do. Lane y of each instruction is a case where mode
// 4's in-range flags differ from the model's: an add or subtract, or the
// accumulate of a multiply-add, that underflows, where the model raises U and
// mode 4 does not. The multiply's U is modelled at mode 4, so its lane y is the
// same either way and checks that the predicate survives the cold call. Lane x
// hits (2^128 against 1.0) in the first run and is 2.0 in the second, raising
// no flag of its own in either but MSUB's sign; lane y's word, MAC and STATUS
// must be the same in both, and mode 4's.
TEST(Vu0MacroRangeLevelConsole, LevelFourLaneThatDoesNotHitKeepsItsWordAndFlags)
{
	struct Row
	{
		const char* name;
		u32 word;
		u32 accY, fsY, ftY;
		u32 wantY, wantMac, wantStat; // mode 4's, lane x writing no flag
		bool modelDiffers;            // the interpreter's lane y flags differ from them
	};
	const Row kRows[] = {
		{"ADD.xy", VADD_C2(0xC, 3, 1, 2), 0, 0x00800000u, 0x80800001u, 0x80000000u, 0x0044u, 0x00C3u, true},
		{"SUB.xy", VSUB_C2(0xC, 3, 1, 2), 0, 0x00800000u, 0x00800001u, 0x80000000u, 0x0044u, 0x00C3u, true},
		{"MADD.xy", VMADD_C2(0xC, 3, 1, 2), 0x00800000u, 0x80800001u, 0x3F800000u, 0x80000000u, 0x0044u, 0x00C3u, true},
		{"MSUB.xy", VMSUB_C2(0xC, 3, 1, 2), 0x00800000u, 0x00800001u, 0x3F800000u, 0x80000000u, 0x00C4u, 0x00C3u, true},
		{"MUL.xy", VMUL_C2(0xC, 3, 1, 2), 0, 0x00800000u, 0x3F000000u, 0x00000000u, 0x0404u, 0x0145u, false},
	};
	for (const Row& r : kRows)
	{
		SCOPED_TRACE(r.name);
		for (int hit = 0; hit < 2; hit++)
		{
			SCOPED_TRACE(::testing::Message() << "hit " << hit);
			EeRecTestHarness h;
			h.SetVu0ClampMode(kExactMode);
			h.EnableVu0Capture();
			h.EnableCop1();
			h.ExpectVu0Divergence();
			h.SeedVu0VfBits(1, hit ? 0x7F800000u : 0x40000000u, r.fsY, 0x3F800000u, 0x3F800000u);
			h.SeedVu0VfBits(2, 0x3F800000u, r.ftY, 0x3F800000u, 0x3F800000u);
			h.SeedVu0VfBits(3, 0x12345678u, 0x12345678u, 0x12345678u, 0x12345678u);
			h.SeedVu0AccBits(0, r.accY, 0, 0);
			h.LoadProgram({CTC2(0, REG_STATUS_FLAG), r.word});
			const u32 before = cop2TestRangeExactCalls();
			h.Run();
			EXPECT_EQ(cop2TestRangeExactCalls() - before, static_cast<u32>(hit));
			EXPECT_EQ(h.GetVu0VfBitsJit(3, 'y'), r.wantY);
			EXPECT_EQ(h.GetVu0ViJit(REG_MAC_FLAG) & 0xFFFFu, r.wantMac);
			EXPECT_EQ(h.GetVu0ViJit(REG_STATUS_FLAG) & 0xFFFFu, r.wantStat);
			EXPECT_EQ(h.GetVu0VfBitsJit(3, 'x'), h.GetVu0VfBitsInterp(3, 'x')) << "lane x is the model's";
			const bool differs = (h.GetVu0ViInterp(REG_MAC_FLAG) & 0xFFFFu) != r.wantMac ||
								 (h.GetVu0ViInterp(REG_STATUS_FLAG) & 0xFFFFu) != r.wantStat;
			EXPECT_EQ(differs, r.modelDiffers) << "the row no longer tells the two apart";
		}
	}
}

// Several of them in one block, each reading what the one before wrote, with
// exponent-255 words flowing from one to the next.
TEST(Vu0MacroRangeLevelConsole, ARunOfThemInOneBlock)
{
	for (int mode : {kMode, kExactMode})
	{
		SCOPED_TRACE(::testing::Message() << "vuClampMode " << mode);
		EeRecTestHarness h;
		h.SetVu0ClampMode(mode);
		h.EnableVu0Capture();
		h.EnableCop1();
		h.ExpectVu0Divergence();
		SeedLanes(h);
		h.LoadProgram({
			VADD_C2(0xF, 3, 1, 2),
			VMUL_C2(0xE, 4, 3, 2),
			VMADDx_C2(0xF, 5, 4, 1),
			VSUBw_C2(0x1, 3, 3, 5),
			COP2_FMAC(0xF, 0x19 >> 2, 5, 2, 0x3Cu | (0x19 & 3u)), // VMULAy ACC, vf5, vf2y
			VMSUB_C2(0xC, 6, 3, 4),
			VMADD_C2(0xF, 4, 4, 4),
			VSUB_C2(0xF, 3, 3, 3),
		});
		h.Run();
		ExpectSameAsInterpreter(h, mode);
	}
}

namespace {

// The operands lane `l` of a form reads, by its opcode index as kOps gives it.
void LaneOperands(const Op& op, const u32 (&fs)[4], const u32 (&ft)[4], u32 q, u32 i, int l, u32& a, u32& b)
{
	const u32 x = op.index;
	if (x == 0x2E)
	{
		static constexpr int kRotFs[4] = {1, 2, 0, 3}, kRotFt[4] = {2, 0, 1, -1};
		a = fs[kRotFs[l]];
		b = kRotFt[l] < 0 ? 0u : ft[kRotFt[l]];
		return;
	}
	a = fs[l];
	if (x >= 0x28)
		b = ft[l];
	else if (x == 0x1C || x == 0x20 || x == 0x21 || x == 0x24 || x == 0x25)
		b = q;
	else if (x == 0x1E || x == 0x22 || x == 0x23 || x == 0x26 || x == 0x27)
		b = i;
	else
		b = ft[x & 3];
}

// Words for the stream below: the top of the range at both signs, and ordinary,
// tiny and zero words, where mode 4's in-range models (the guard mask, the
// deficit, the multiply's U) and its gaps (the adder's U, a product's sticky
// bits) are.
u32 StreamWord(std::mt19937& rng)
{
	const u32 sign = (rng() & 1u) << 31;
	std::uniform_int_distribution<u32> m(0, 0x7FFFFFu);
	switch (rng() % 12u)
	{
		case 0: return sign | 0x7F800000u | (rng() % 4u == 0 ? 0u : m(rng));
		case 1: return sign | 0x7FFFFFFFu;
		case 2: return sign | 0x7F7FFFFFu;
		case 3: return sign | (254u << 23) | m(rng);
		case 4: return sign | ((1u + rng() % 24u) << 23) | m(rng);
		case 5: return sign | (rng() % 2u ? 0u : m(rng)); // zero or a denormal
		case 6: return sign | 0x3F800000u;
		default:
		{
			std::uniform_int_distribution<u32> e(100, 160);
			return sign | (e(rng) << 23) | m(rng);
		}
	}
}

bool TopOfRange(u32 w)
{
	return (w & 0x7F800000u) == 0x7F800000u || (w & 0x7FFFFFFFu) >= 0x7F7FFFFFu;
}

} // namespace

// Every form at mode 4 over a random stream, printed for comparing two builds
// rather than asserted. Each line has the case, the recompiler's words in the
// destination and ACC, its MAC and STATUS and how often the exact path ran,
// the interpreter's same, and per lane whether anything the lane reads or
// writes, or a multiply-add's product, is at the top of the range. Two builds
// whose mode 4 differs only there agree on every lane that has none of that.
TEST(Vu0MacroRangeLevelConsole, DISABLED_PrintModeFourStream)
{
	std::mt19937 rng(0x4E4A11u);
	constexpr int kPerForm = 120;
	int line = 0;
	for (int n = 0; n < kPerForm; n++)
	{
		for (const Op& op : kOps)
		{
			u32 vf[3][4], acc[4];
			for (auto& reg : vf)
				for (u32& w : reg)
					w = StreamWord(rng);
			for (u32& w : acc)
				w = StreamWord(rng);
			const u32 q = StreamWord(rng), iw = StreamWord(rng);
			const u32 mask = rng() & 0xFu;
			u32 fd = 3, fs = 1, ft = 2;
			switch (rng() % 4u)
			{
				case 0: break;
				case 1: fd = op.special2 ? 3 : 1; break;
				case 2: fd = op.special2 ? 3 : 2; break;
				default: ft = 1; break;
			}
			EeRecTestHarness h;
			h.SetVu0ClampMode(kExactMode);
			h.EnableVu0Capture();
			h.EnableCop1();
			h.ExpectVu0Divergence();
			h.SeedVu0VfBits(1, vf[0][0], vf[0][1], vf[0][2], vf[0][3]);
			h.SeedVu0VfBits(2, vf[1][0], vf[1][1], vf[1][2], vf[1][3]);
			h.SeedVu0VfBits(3, vf[2][0], vf[2][1], vf[2][2], vf[2][3]);
			h.SeedVu0AccBits(acc[0], acc[1], acc[2], acc[3]);
			h.SeedVu0Vi(REG_Q, q);
			h.SeedVu0Vi(REG_I, iw);
			h.LoadProgram({CTC2(0, REG_STATUS_FLAG), Encode(op, mask, fd, fs, ft)});
			const u32 before = cop2TestRangeExactCalls();
			h.Run();
			const u32 calls = cop2TestRangeExactCalls() - before;

			const u32* sfs = vf[fs - 1];
			const u32* sft = vf[ft - 1];
			const u32 fsw[4] = {sfs[0], sfs[1], sfs[2], sfs[3]}, ftw[4] = {sft[0], sft[1], sft[2], sft[3]};
			const FmacKind kind = KindOf(op);
			char top[5] = "....";
			for (int l = 0; l < 4; l++)
			{
				u32 a, b;
				LaneOperands(op, fsw, ftw, q, iw, l, a, b);
				const u32 out = op.special2 ? h.GetVu0AccBitsInterp("xyzw"[l]) : h.GetVu0VfBitsInterp(fd, "xyzw"[l]);
				bool t = TopOfRange(a) || TopOfRange(b) || TopOfRange(out);
				if (kind == FmacKind::MAdd || kind == FmacKind::MSub)
					t = t || TopOfRange(acc[l]) || TopOfRange(EeFpuModel::Mul(a, b).bits);
				top[l] = t ? 'T' : '.';
			}
			std::printf("M4STREAM %d %s m%X d%u s%u t%u jit", line++, op.name, mask, fd, fs, ft);
			for (char l : {'x', 'y', 'z', 'w'})
				std::printf(" %08X", h.GetVu0VfBitsJit(fd, l));
			for (char l : {'x', 'y', 'z', 'w'})
				std::printf(" %08X", h.GetVu0AccBitsJit(l));
			std::printf(" mac %04X stat %04X calls %u interp", h.GetVu0ViJit(REG_MAC_FLAG) & 0xFFFFu,
				h.GetVu0ViJit(REG_STATUS_FLAG) & 0xFFFFu, calls);
			for (char l : {'x', 'y', 'z', 'w'})
				std::printf(" %08X", h.GetVu0VfBitsInterp(fd, l));
			for (char l : {'x', 'y', 'z', 'w'})
				std::printf(" %08X", h.GetVu0AccBitsInterp(l));
			std::printf(" mac %04X stat %04X top %s\n", h.GetVu0ViInterp(REG_MAC_FLAG) & 0xFFFFu,
				h.GetVu0ViInterp(REG_STATUS_FLAG) & 0xFFFFu, top);
		}
	}
}

// Each row's score at every mode, for the record. Not an assertion.
TEST(Vu0MacroRangeLevelConsole, DISABLED_ScorePerMode)
{
	for (int mode = 0; mode <= 4; mode++)
	{
		int valueRows = 0, valueWords = 0, signZeroRows = 0, overUnderRows = 0;
		for (int i = 0; i < kVu0RangeCaseCount; i++)
		{
			const Vu0RangeCase& c = kVu0RangeCases[i];
			const Observed o = RunRow(c, mode);
			const int vm = ValueMisses(c, o);
			valueRows += vm != 0;
			valueWords += vm;
			signZeroRows += SignZeroMiss(c, o);
			overUnderRows += OverUnderMiss(c, o);
			std::printf("VU0RANGE-ROW mode%d %s out %08X %08X %08X %08X / %08X %08X %08X %08X mac %04X/%04X stat %04X/%04X%s%s%s\n",
				mode, c.what, c.out[0], c.out[1], c.out[2], c.out[3], o.out[0], o.out[1], o.out[2], o.out[3],
				c.mac, o.mac, c.stat, o.stat, vm ? " VALUE" : "", SignZeroMiss(c, o) ? " SZ" : "",
				OverUnderMiss(c, o) ? " OU" : "");
		}
		std::printf("VU0RANGE-SCORE mode%d rows %d value-rows-wrong %d value-words-wrong %d sign-zero-flag-rows-wrong %d over-under-flag-rows-wrong %d\n",
			mode, kVu0RangeCaseCount, valueRows, valueWords, signZeroRows, overUnderRows);
	}
}

} // namespace recompiler_tests
