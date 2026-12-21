// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// An exponent-255 VU word comes through an add or sub unchanged against an
// operand at exponent 230 or below, and through a multiply by +-1.0, where the
// host has only Inf or NaN for it. A randomized differential of every ADD, SUB
// and MUL form and OPMULA, COP2 macro and VU0/VU1 micro, JIT against the
// interpreter, at vuClampMode 4.
//
// Dimensions, crossed per case:
//   form        ADD, SUB, MUL with bc, i, q and the A-forms; OPMULA
//   dest field  every non-empty mask
//   role        the exponent-255 word as fs or as the ft side
//   other side  +-0, denormals, exponent 1..230 with 230 itself, +-1.0
//   near miss   exponent 231..254 against it, 1.0 one ULP either way, 2.0,
//               0.5 (the pass-through must not fire)
//   mantissa    of the exponent-255 word, including ones that fire the
//               multiplier's deficit predicate when it is ft
//   registers   fs == ft, fd == fs, fd == ft
//   status      cleared, or (macro) carrying random sticky bits
//   mode        4 in both; macro mode 3, where the range check passes the
//               word through, and macro modes 0-2, where it stays bounded
//
// At mode 4 a pass-through lane asserts the interpreter's word, which is also
// checked against the law above. A near-miss lane asserts only that the JIT did
// not pass the operand through where the interpreter does not. Lanes of finite
// operands that neither overflow nor underflow assert the interpreter's word,
// and a case whose written lanes are all of these two kinds asserts MAC and
// STATUS.

#include "harness/EeRecTestHarness.h"
#include "harness/MipsEncode.h"
#include "harness/VuTestHarness.h"

#include "VU.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <iterator>
#include <string>

#include "autocases_vuident_passthru.h"

namespace recompiler_tests
{
namespace {

enum FtKind { kBcX = 0, kBcY, kBcZ, kBcW, kVec, kI, kQ, kOp };
enum Kind { kAdd, kSub, kMul };

struct Form
{
	const char* name;
	u32 funct;
	int sub; // the fd field of the 0x3C-0x3F table, -1 for a primary op
	Kind kind;
	int ft;
	bool acc() const { return sub >= 0; }
};

// In the order of VuPassForm.
const Form kForms[] = {
	{"ADD", 0x28, -1, kAdd, kVec},
	{"ADDx", 0x00, -1, kAdd, kBcX}, {"ADDy", 0x01, -1, kAdd, kBcY},
	{"ADDz", 0x02, -1, kAdd, kBcZ}, {"ADDw", 0x03, -1, kAdd, kBcW},
	{"ADDi", 0x22, -1, kAdd, kI}, {"ADDq", 0x20, -1, kAdd, kQ},
	{"ADDA", 0x3C, 10, kAdd, kVec},
	{"ADDAx", 0x3C, 0, kAdd, kBcX}, {"ADDAy", 0x3D, 0, kAdd, kBcY},
	{"ADDAz", 0x3E, 0, kAdd, kBcZ}, {"ADDAw", 0x3F, 0, kAdd, kBcW},
	{"ADDAi", 0x3E, 8, kAdd, kI}, {"ADDAq", 0x3C, 8, kAdd, kQ},
	{"SUB", 0x2C, -1, kSub, kVec},
	{"SUBx", 0x04, -1, kSub, kBcX}, {"SUBy", 0x05, -1, kSub, kBcY},
	{"SUBz", 0x06, -1, kSub, kBcZ}, {"SUBw", 0x07, -1, kSub, kBcW},
	{"SUBi", 0x26, -1, kSub, kI}, {"SUBq", 0x24, -1, kSub, kQ},
	{"SUBA", 0x3C, 11, kSub, kVec},
	{"SUBAx", 0x3C, 1, kSub, kBcX}, {"SUBAy", 0x3D, 1, kSub, kBcY},
	{"SUBAz", 0x3E, 1, kSub, kBcZ}, {"SUBAw", 0x3F, 1, kSub, kBcW},
	{"SUBAi", 0x3E, 9, kSub, kI}, {"SUBAq", 0x3C, 9, kSub, kQ},
	{"MUL", 0x2A, -1, kMul, kVec},
	{"MULx", 0x18, -1, kMul, kBcX}, {"MULy", 0x19, -1, kMul, kBcY},
	{"MULz", 0x1A, -1, kMul, kBcZ}, {"MULw", 0x1B, -1, kMul, kBcW},
	{"MULi", 0x1E, -1, kMul, kI}, {"MULq", 0x1C, -1, kMul, kQ},
	{"MULA", 0x3E, 10, kMul, kVec},
	{"MULAx", 0x3C, 6, kMul, kBcX}, {"MULAy", 0x3D, 6, kMul, kBcY},
	{"MULAz", 0x3E, 6, kMul, kBcZ}, {"MULAw", 0x3F, 6, kMul, kBcW},
	{"MULAi", 0x3E, 7, kMul, kI}, {"MULAq", 0x3C, 7, kMul, kQ},
	{"OPMULA", 0x3E, 11, kMul, kOp},
};
constexpr int kFormCount = static_cast<int>(std::size(kForms));

constexpr u32 kSign = 0x80000000u;
constexpr u32 kOne = 0x3F800000u;

// xorshift, so the stream is the same on every standard library
struct Rng
{
	u32 s;
	u32 Next()
	{
		s ^= s << 13;
		s ^= s >> 17;
		s ^= s << 5;
		return s;
	}
	u32 Below(u32 n) { return Next() % n; }
	bool Chance(u32 percent) { return Below(100) < percent; }
	u32 Sign() { return Next() & kSign; }
};

u32 Exp(u32 w) { return (w >> 23) & 0xFFu; }
bool Top(u32 w) { return Exp(w) == 0xFFu; }
u32 WithExp(u32 e, u32 m) { return (e << 23) | (m & 0x7FFFFFu); }

// The multiplier's deficit predicate on ft's mantissa (eeMulDefectiveFt).
bool Defective(u32 ft)
{
	const u32 m = ft & 0x7FFFFFu;
	const u32 hi = (m >> 12) & 0xFu;
	return (m & 0x2AAu) != 0 || (((m >> 11) & 1u) != 0) != (hi >= 8 && hi <= 13);
}

u32 TopWord(Rng& r)
{
	static constexpr u32 kMant[] = {0, 1, 2, 0x400000u, 0x7FFFFFu, 0x7FFFFEu, 0x7FFFFDu, 0x008000u, 0x00D800u};
	const u32 m = r.Chance(50) ? kMant[r.Below(std::size(kMant))] : r.Next();
	return r.Sign() | WithExp(0xFF, m);
}

// What an add passes an exponent-255 word through against.
u32 Low(Rng& r)
{
	switch (r.Below(6))
	{
		case 0: return r.Sign();
		case 1: return r.Sign() | (1u + r.Below(0x7FFFFF)); // denormal
		case 2: return r.Sign() | WithExp(230, r.Next());
		case 3: return r.Sign() | WithExp(1, r.Next());
		default: return r.Sign() | WithExp(1 + r.Below(230), r.Next());
	}
}

u32 LowNearMiss(Rng& r)
{
	const u32 e = r.Chance(40) ? 231 : r.Chance(30) ? 254 : 231 + r.Below(24);
	return r.Sign() | WithExp(e, r.Next());
}

u32 OneNearMiss(Rng& r)
{
	static constexpr u32 kNear[] = {0x3F800001u, 0x3F7FFFFFu, 0x40000000u, 0x3F000000u, 0x3FC00000u};
	return r.Sign() | kNear[r.Below(std::size(kNear))];
}

// Finite words whose sums and products neither overflow nor underflow.
u32 Mid(Rng& r) { return r.Sign() | WithExp(70 + r.Below(110), r.Next()); }

enum Class { kPass, kNear, kExact, kOther };

// The console's word where the lane passes its exponent-255 operand through.
bool PassWord(Kind k, u32 a, u32 b, u32& w)
{
	if (k != kMul)
	{
		if (Top(a) && Exp(b) <= 230)
			w = a;
		else if (Top(b) && Exp(a) <= 230)
			w = k == kSub ? b ^ kSign : b;
		else
			return false;
		return true;
	}
	const auto one = [](u32 v) { return (v & ~kSign) == kOne; };
	if (Top(a) && one(b))
		w = a ^ (b & kSign);
	else if (Top(b) && one(a))
		w = (b ^ (a & kSign)) - (Defective(b) ? 1u : 0u);
	else
		return false;
	return true;
}

// The word a wider predicate would have passed through.
u32 NearWord(Kind k, u32 a, u32 b)
{
	const u32 x = Top(a) ? a : b;
	if (k == kMul)
		return (x & ~kSign) | ((a ^ b) & kSign);
	return (k == kSub && !Top(a)) ? x ^ kSign : x;
}

Class Classify(Kind k, u32 a, u32 b)
{
	u32 w;
	if (PassWord(k, a, b, w))
		return kPass;
	if (Top(a) != Top(b))
	{
		// A host NaN with bit 22 set, or an Inf, can come out of the host
		// arithmetic unchanged; neither tells a pass-through apart.
		const u32 x = Top(a) ? a : b, o = Top(a) ? b : a;
		const bool quiet = (x & 0x400000u) || !(x & 0x7FFFFFu);
		if (!quiet && (k != kMul ? Exp(o) > 230 : Exp(o) != 0))
			return kNear;
		return kOther;
	}
	const auto mid = [](u32 v) { return Exp(v) >= 70 && Exp(v) < 180; };
	if (mid(a) && mid(b))
		return kExact;
	return kOther;
}

struct Case
{
	const Form* form;
	u32 mask; // bit 3 = x
	u32 fd, fs, ft;
	u32 vfs[4], vft[4], vfd[4], acc[4], i, q, status;
};

bool Writes(u32 mask, int lane) { return (mask >> (3 - lane)) & 1u; }

// Lane l's two operands.
void Pair(const Case& c, int l, u32& a, u32& b)
{
	switch (c.form->ft)
	{
		case kVec: a = c.vfs[l]; b = c.vft[l]; return;
		case kI: a = c.vfs[l]; b = c.i; return;
		case kQ: a = c.vfs[l]; b = c.q; return;
		case kOp:
			a = std::array<u32, 4>{c.vfs[1], c.vfs[2], c.vfs[0], c.vfs[3]}[l];
			b = std::array<u32, 4>{c.vft[2], c.vft[0], c.vft[1], c.i}[l];
			return;
		default: a = c.vfs[l]; b = c.vft[c.form->ft]; return;
	}
}

// One lane's operands: a pass-through, a near miss, or an exact pair. `fixed`
// is the shared b side of a broadcast, i or q form, or nullptr.
void MakeLane(Rng& r, Kind k, const u32* fixed, u32& a, u32& b)
{
	const u32 pick = r.Below(100);
	const auto other = [&](bool near) {
		if (k == kMul)
			return near ? OneNearMiss(r) : (r.Sign() | kOne);
		return near ? LowNearMiss(r) : Low(r);
	};
	if (fixed)
	{
		b = *fixed;
		if (Top(b))
			a = pick < 70 ? other(false) : pick < 90 ? other(true) : TopWord(r);
		else if (pick < 80)
			a = TopWord(r);
		else
			a = Mid(r);
		return;
	}
	if (pick < 50)
	{
		const u32 x = TopWord(r), o = other(false);
		r.Chance(50) ? (a = x, b = o) : (a = o, b = x);
	}
	else if (pick < 72)
	{
		const u32 x = TopWord(r), o = other(true);
		r.Chance(50) ? (a = x, b = o) : (a = o, b = x);
	}
	else
	{
		a = Mid(r);
		b = Mid(r);
	}
}

Case Make(Rng& r, bool micro, int formIndex)
{
	Case c{};
	c.form = &kForms[formIndex];
	c.mask = 1u + r.Below(15);
	const Kind k = c.form->kind;
	for (int l = 0; l < 4; ++l)
	{
		c.vfs[l] = Mid(r);
		c.vft[l] = Mid(r);
		c.vfd[l] = Mid(r);
		c.acc[l] = Mid(r);
	}
	c.i = Mid(r);
	c.q = Mid(r);
	c.status = (micro || r.Chance(50)) ? 0 : (r.Next() & 0xFC0u);

	c.fs = 1 + r.Below(31);
	do
		c.ft = 1 + r.Below(31);
	while (c.ft == c.fs);
	const bool sameReg = c.form->ft != kI && c.form->ft != kQ && r.Chance(15);

	const int ftk = c.form->ft;
	if (ftk == kVec || ftk == kOp)
	{
		for (int l = 0; l < 4; ++l)
		{
			u32 a, b;
			MakeLane(r, k, nullptr, a, b);
			if (ftk == kVec)
			{
				c.vfs[l] = a;
				c.vft[l] = b;
				continue;
			}
			static constexpr int kFsLane[4] = {1, 2, 0, 3};
			static constexpr int kFtLane[4] = {2, 0, 1, -1};
			c.vfs[kFsLane[l]] = a;
			if (kFtLane[l] < 0)
				c.i = b;
			else
				c.vft[kFtLane[l]] = b;
		}
	}
	else
	{
		u32 b;
		const u32 pick = r.Below(100);
		if (pick < 50)
			b = TopWord(r);
		else if (pick < 85)
			b = k == kMul ? (r.Sign() | kOne) : Low(r);
		else
			b = k == kMul ? OneNearMiss(r) : LowNearMiss(r);
		for (int l = 0; l < 4; ++l)
		{
			u32 a, bb;
			MakeLane(r, k, &b, a, bb);
			c.vfs[l] = a;
		}
		if (ftk == kI)
			c.i = b;
		else if (ftk == kQ)
			c.q = b;
		else
			c.vft[ftk] = b;
	}
	if (sameReg)
	{
		c.ft = c.fs;
		std::copy(std::begin(c.vfs), std::end(c.vfs), std::begin(c.vft));
	}

	if (!c.form->acc())
	{
		const u32 k2 = r.Below(4);
		c.fd = k2 == 0 ? c.fs : k2 == 1 ? c.ft : 1 + r.Below(31);
	}
	return c;
}

u32 Word(const Case& c)
{
	const u32 ft = (c.form->ft == kI || c.form->ft == kQ) ? 0 : c.ft;
	const u32 mid = c.form->acc() ? static_cast<u32>(c.form->sub) : c.fd;
	return (c.mask << 21) | (ft << 16) | (c.fs << 11) | (mid << 6) | c.form->funct;
}

struct Obs
{
	u32 w[4];
	u32 mac, stat;
};

struct Pair2
{
	Obs interp, jit;
};

void RunMacro(const Case& c, int mode, Pair2& o)
{
	EeRecTestHarness h;
	h.EnableVu0Capture();
	h.ExpectVu0Divergence();
	h.SetVu0ClampMode(mode);
	if (c.fd != c.fs && c.fd != c.ft && !c.form->acc())
		h.SeedVu0VfBits(c.fd, c.vfd[0], c.vfd[1], c.vfd[2], c.vfd[3]);
	h.SeedVu0AccBits(c.acc[0], c.acc[1], c.acc[2], c.acc[3]);
	h.SeedVu0Vi(REG_I, c.i);
	h.SeedVu0Vi(REG_Q, c.q);
	h.SeedVu0Vi(REG_STATUS_FLAG, c.status);
	h.SeedVu0VfBits(c.fs, c.vfs[0], c.vfs[1], c.vfs[2], c.vfs[3]);
	if (c.ft != c.fs)
		h.SeedVu0VfBits(c.ft, c.vft[0], c.vft[1], c.vft[2], c.vft[3]);
	h.LoadProgram({(0x12u << 26) | (1u << 25) | Word(c)});
	h.Run();
	static const char kLane[4] = {'x', 'y', 'z', 'w'};
	for (int l = 0; l < 4; ++l)
	{
		o.interp.w[l] = c.form->acc() ? h.GetVu0AccBitsInterp(kLane[l]) : h.GetVu0VfBitsInterp(c.fd, kLane[l]);
		o.jit.w[l] = c.form->acc() ? h.GetVu0AccBitsJit(kLane[l]) : h.GetVu0VfBitsJit(c.fd, kLane[l]);
	}
	o.interp.mac = h.GetVu0ViInterp(REG_MAC_FLAG) & 0xFFFFu;
	o.jit.mac = h.GetVu0ViJit(REG_MAC_FLAG) & 0xFFFFu;
	o.interp.stat = h.GetVu0ViInterp(REG_STATUS_FLAG) & 0xFFFu;
	o.jit.stat = h.GetVu0ViJit(REG_STATUS_FLAG) & 0xFFFu;
}

constexpr u32 kLowerNop = 0x8000033Cu;

void RunMicro(int vu, const Case& c, int mode, Pair2& o)
{
	using namespace vu;
	VuTestHarness h(vu);
	h.SetVuClampMode(mode);
	if (c.fd != c.fs && c.fd != c.ft && !c.form->acc())
		h.SetVfBits(c.fd, c.vfd[0], c.vfd[1], c.vfd[2], c.vfd[3]);
	h.SetVfBits(c.fs, c.vfs[0], c.vfs[1], c.vfs[2], c.vfs[3]);
	if (c.ft != c.fs)
		h.SetVfBits(c.ft, c.vft[0], c.vft[1], c.vft[2], c.vft[3]);
	h.SetAccBits(c.acc[0], c.acc[1], c.acc[2], c.acc[3]);
	h.SetQ(c.q);
	h.SetVi(REG_I, c.i);
	h.SetVi(REG_STATUS_FLAG, c.status);
	const VuOp nop{kLowerNop, VNOP_U()};
	h.LoadProgram({VuOp{kLowerNop, Word(c)}, nop, nop, nop, nop, EBit(nop)});
	h.RunNoDiff();
	const VuSnapshot& si = h.InterpSnapshot();
	const VuSnapshot& sj = h.JitSnapshot();
	for (int l = 0; l < 4; ++l)
	{
		o.interp.w[l] = c.form->acc() ? si.regs.ACC.UL[l] : si.regs.VF[c.fd].UL[l];
		o.jit.w[l] = c.form->acc() ? sj.regs.ACC.UL[l] : sj.regs.VF[c.fd].UL[l];
	}
	o.interp.mac = h.GetViInterp(REG_MAC_FLAG) & 0xFFFFu;
	o.jit.mac = h.GetViJit(REG_MAC_FLAG) & 0xFFFFu;
	o.interp.stat = h.GetViInterp(REG_STATUS_FLAG) & 0xFFFu;
	o.jit.stat = h.GetViJit(REG_STATUS_FLAG) & 0xFFFu;
}

std::string Describe(const Case& c, int mode, const char* engine)
{
	char buf[384];
	std::snprintf(buf, sizeof(buf),
		"%s mode %d %s.%X fd=%u fs=%u ft=%u fs=(%08X %08X %08X %08X) ft=(%08X %08X %08X %08X) "
		"i=%08X q=%08X status=%03X",
		engine, mode, c.form->name, c.mask, c.fd, c.fs, c.ft, c.vfs[0], c.vfs[1], c.vfs[2], c.vfs[3],
		c.vft[0], c.vft[1], c.vft[2], c.vft[3], c.i, c.q, c.status);
	return buf;
}

struct Tally
{
	int pass[kFormCount] = {};
	int near = 0, exact = 0, deficit = 0, flagsChecked = 0;
};

// Mode 4 asserts every lane class. With `passes` and below mode 4, which is
// macro mode 3, a pass-through lane asserts the interpreter's word and the
// other classes go unchecked: the guard mask and the deficit are mode 4's.
// Without it the word is bounded to +-FLT_MAX, so a pass-through lane must
// come out different.
template <typename RunFn>
void Check(const Case& c, int mode, bool passes, const char* engine, RunFn run, Tally& t)
{
	Pair2 o{};
	run(c, mode, o);
	SCOPED_TRACE(Describe(c, mode, engine));
	SCOPED_TRACE(::testing::Message() << std::hex << "interp " << o.interp.w[0] << " " << o.interp.w[1] << " "
		<< o.interp.w[2] << " " << o.interp.w[3] << " jit " << o.jit.w[0] << " " << o.jit.w[1] << " "
		<< o.jit.w[2] << " " << o.jit.w[3]);
	const bool exact = mode == 4;
	bool flags = true;
	for (int l = 0; l < 4; ++l)
	{
		SCOPED_TRACE(::testing::Message() << "lane " << "xyzw"[l]);
		if (!Writes(c.mask, l))
		{
			EXPECT_EQ(o.jit.w[l], o.interp.w[l]) << "unwritten lane";
			continue;
		}
		u32 a, b, w = 0;
		Pair(c, l, a, b);
		switch (Classify(c.form->kind, a, b))
		{
			case kPass:
				PassWord(c.form->kind, a, b, w);
				EXPECT_EQ(o.interp.w[l], w) << "the interpreter no longer passes the operand through";
				t.pass[c.form - kForms]++;
				if (!passes)
				{
					EXPECT_NE(o.jit.w[l], o.interp.w[l]) << "passed the operand through where the word is bounded";
					flags = false;
					break;
				}
				EXPECT_EQ(o.jit.w[l], o.interp.w[l]) << "JIT did not pass the operand through";
				if (!exact)
				{
					flags = false;
					break;
				}
				t.deficit += w != NearWord(c.form->kind, a, b);
				break;
			case kNear:
				if (exact && o.interp.w[l] != NearWord(c.form->kind, a, b))
					EXPECT_NE(o.jit.w[l], NearWord(c.form->kind, a, b)) << "passed through a near miss";
				flags = false;
				t.near++;
				break;
			case kExact:
				if (exact)
					EXPECT_EQ(o.jit.w[l], o.interp.w[l]);
				else
					flags = false;
				t.exact++;
				break;
			default:
				flags = false;
				break;
		}
	}
	if (flags && exact)
	{
		EXPECT_EQ(o.jit.mac, o.interp.mac);
		EXPECT_EQ(o.jit.stat, o.interp.stat);
		t.flagsChecked++;
	}
}

void ExpectLive(const Tally& t, int perForm)
{
	for (int f = 0; f < kFormCount; ++f)
		EXPECT_GE(t.pass[f], perForm) << kForms[f].name << ": too few pass-through lanes";
	EXPECT_GE(t.near, perForm * kFormCount / 3);
	EXPECT_GE(t.exact, perForm * kFormCount / 3);
	EXPECT_GE(t.deficit, perForm);
	EXPECT_GE(t.flagsChecked, perForm * kFormCount / 4);
}

constexpr int kCasesPerForm = 60;

template <typename RunFn>
void Sweep(u32 seed, bool micro, int mode, const char* engine, RunFn run, int casesPerForm, Tally& t)
{
	Rng r{seed};
	for (int f = 0; f < kFormCount; ++f)
	{
		for (int k = 0; k < casesPerForm; ++k)
			Check(Make(r, micro, f), mode, mode == 4 || (!micro && mode == 3), engine, run, t);
	}
}

} // namespace

TEST(VuPassThrough, MacroMatchesInterpreter)
{
	Tally t;
	Sweep(0x9A550000u, false, 4, "macro", RunMacro, kCasesPerForm, t);
	ExpectLive(t, kCasesPerForm / 2);
}

TEST(VuPassThrough, MacroModeThreePassesTheWordThrough)
{
	Tally t;
	Sweep(0x9A550013u, false, 3, "macro", RunMacro, kCasesPerForm / 6, t);
	for (int f = 0; f < kFormCount; ++f)
		EXPECT_GE(t.pass[f], 2) << kForms[f].name;
}

TEST(VuPassThrough, MacroBelowMode3BoundsTheWord)
{
	for (int mode = 0; mode <= 2; ++mode)
	{
		Tally t;
		Sweep(0x9A550010u + static_cast<u32>(mode), false, mode, "macro", RunMacro, kCasesPerForm / 6, t);
		for (int f = 0; f < kFormCount; ++f)
			EXPECT_GE(t.pass[f], 2) << kForms[f].name << " mode " << mode;
	}
}

TEST(VuPassThrough, MicroMatchesInterpreter)
{
	for (int vu = 0; vu < 2; ++vu)
	{
		Tally t;
		const auto run = [vu](const Case& c, int m, Pair2& o) { RunMicro(vu, c, m, o); };
		Sweep(0xB0550000u + static_cast<u32>(vu), true, 4, vu ? "vu1" : "vu0", run, kCasesPerForm, t);
		SCOPED_TRACE(::testing::Message() << "vu" << vu);
		ExpectLive(t, kCasesPerForm / 2);
	}
}

// ---------------------------------------------------------------- console

namespace {

using namespace console_vuident_passthru;

// The probe's registers: fs vf1, ft vf2, ACC seeded from vf3 + vf7, fd vf4.
Case ConsoleCase(const VuPassCase& v)
{
	Case c{};
	c.form = &kForms[v.form];
	c.mask = 0xF;
	c.fd = 4;
	c.fs = 1;
	c.ft = 2;
	return c;
}

void RunConsoleMacro(const VuPassCase& v, Pair2& o)
{
	using namespace mips;
	using namespace mips::ee;
	const Case c = ConsoleCase(v);
	EeRecTestHarness h;
	h.EnableVu0Capture();
	h.ExpectVu0Divergence();
	h.SetVu0ClampMode(4);
	h.SeedVu0VfBits(1, v.fs[0], v.fs[1], v.fs[2], v.fs[3]);
	h.SeedVu0VfBits(2, v.ft[0], v.ft[1], v.ft[2], v.ft[3]);
	h.SeedVu0VfBits(3, v.acc[0], v.acc[1], v.acc[2], v.acc[3]);
	h.SeedVu0VfBits(7, 0, 0, 0, 0);
	h.SeedVu0VfBits(4, 0xDEADBEEFu, 0xDEADBEEFu, 0xDEADBEEFu, 0xDEADBEEFu);
	h.SeedVu0Vi(REG_Q, v.q);
	h.SeedVu0Vi(REG_I, v.i);
	const u32 seed = COP2_FMAC(0xF, 10, 3, 7, 0x3C); // VADDA.xyzw ACC, vf3, vf7
	h.LoadProgram({CTC2(0, REG_STATUS_FLAG), seed, CTC2(0, REG_STATUS_FLAG), (0x12u << 26) | (1u << 25) | Word(c)});
	h.Run();
	static const char kLane[4] = {'x', 'y', 'z', 'w'};
	for (int l = 0; l < 4; ++l)
	{
		o.interp.w[l] = c.form->acc() ? h.GetVu0AccBitsInterp(kLane[l]) : h.GetVu0VfBitsInterp(4, kLane[l]);
		o.jit.w[l] = c.form->acc() ? h.GetVu0AccBitsJit(kLane[l]) : h.GetVu0VfBitsJit(4, kLane[l]);
	}
	o.interp.mac = h.GetVu0ViInterp(REG_MAC_FLAG) & 0xFFFFu;
	o.jit.mac = h.GetVu0ViJit(REG_MAC_FLAG) & 0xFFFFu;
	o.interp.stat = h.GetVu0ViInterp(REG_STATUS_FLAG) & 0xFFFu;
	o.jit.stat = h.GetVu0ViJit(REG_STATUS_FLAG) & 0xFFFu;
}

void RunConsoleMicro(int vu, const VuPassCase& v, Pair2& o)
{
	using namespace vu;
	const Case c = ConsoleCase(v);
	VuTestHarness h(vu);
	h.SetVuClampMode(4);
	h.SetVfBits(1, v.fs[0], v.fs[1], v.fs[2], v.fs[3]);
	h.SetVfBits(2, v.ft[0], v.ft[1], v.ft[2], v.ft[3]);
	h.SetVfBits(3, v.acc[0], v.acc[1], v.acc[2], v.acc[3]);
	h.SetVfBits(7, 0, 0, 0, 0);
	h.SetVfBits(4, 0xDEADBEEFu, 0xDEADBEEFu, 0xDEADBEEFu, 0xDEADBEEFu);
	h.SetQ(v.q);
	h.SetVi(REG_I, v.i);
	const VuOp nop{kLowerNop, VNOP_U()};
	h.LoadProgram({VuOp{kLowerNop, VADDA_U(mask::xyzw, 3, 7)}, VuOp{kLowerNop, Word(c)}, nop, nop, nop, nop, EBit(nop)});
	h.RunNoDiff();
	for (int l = 0; l < 4; ++l)
	{
		o.interp.w[l] = c.form->acc() ? h.InterpSnapshot().regs.ACC.UL[l] : h.InterpSnapshot().regs.VF[4].UL[l];
		o.jit.w[l] = c.form->acc() ? h.JitSnapshot().regs.ACC.UL[l] : h.JitSnapshot().regs.VF[4].UL[l];
	}
	o.interp.mac = h.GetViInterp(REG_MAC_FLAG) & 0xFFFFu;
	o.jit.mac = h.GetViJit(REG_MAC_FLAG) & 0xFFFFu;
}

// MAC bit of lane l (x = 0) in nibble n: 0 Z, 1 S, 2 U, 3 O.
u32 MacBit(int n, int l) { return 1u << (4 * n + 3 - l); }
u32 LaneMac(int l) { return MacBit(0, l) | MacBit(1, l) | MacBit(2, l) | MacBit(3, l); }

// Every pass-through lane's word and MAC bits, both engines; a row that passes
// through in all four lanes also has its whole MAC and, in macro mode, its
// status. Returns the lanes the JIT was checked on.
int ScoreConsole(const VuPassCase& v, const Pair2& o, bool status)
{
	int lanes = 0;
	for (int jit = 0; jit < 2; ++jit)
	{
		const Obs& e = jit ? o.jit : o.interp;
		SCOPED_TRACE(jit ? "jit" : "interp");
		for (int l = 0; l < 4; ++l)
		{
			if (!(v.lanes & (8 >> l)))
				continue;
			EXPECT_EQ(e.w[l], v.out[l]) << "lane " << "xyzw"[l];
			EXPECT_EQ(e.mac & LaneMac(l), v.mac & LaneMac(l)) << "lane " << "xyzw"[l];
			lanes += jit;
		}
		if (v.lanes == 0xF)
		{
			EXPECT_EQ(e.mac, v.mac);
			if (status)
				EXPECT_EQ(e.stat, v.stat & 0xFFFu);
		}
	}
	return lanes;
}

} // namespace

TEST(VuPassThroughConsole, FormsMatchTheCapture)
{
	ASSERT_EQ(kFormCount, VP_OPMULA + 1);
	EXPECT_STREQ(kForms[VP_ADDq].name, "ADDq");
	EXPECT_STREQ(kForms[VP_SUBAi].name, "SUBAi");
	EXPECT_STREQ(kForms[VP_MULAw].name, "MULAw");
	EXPECT_STREQ(kForms[VP_MULq].name, "MULq");
}

TEST(VuPassThroughConsole, MacroMatchesConsole)
{
	int lanes = 0;
	for (const VuPassCase& v : kVuPassCases)
	{
		SCOPED_TRACE(::testing::Message() << "macro row " << v.row << " " << kForms[v.form].name);
		Pair2 o{};
		RunConsoleMacro(v, o);
		lanes += ScoreConsole(v, o, true);
	}
	EXPECT_EQ(lanes, kVuPassLanes);
}

TEST(VuPassThroughConsole, MicroMatchesConsole)
{
	for (int vu = 0; vu < 2; ++vu)
	{
		int lanes = 0;
		for (const VuPassCase& v : kVuPassCases)
		{
			SCOPED_TRACE(::testing::Message() << "vu" << vu << " row " << v.row << " " << kForms[v.form].name);
			Pair2 o{};
			RunConsoleMicro(vu, v, o);
			lanes += ScoreConsole(v, o, false);
		}
		EXPECT_EQ(lanes, kVuPassLanes) << "vu" << vu;
	}
}

} // namespace recompiler_tests
