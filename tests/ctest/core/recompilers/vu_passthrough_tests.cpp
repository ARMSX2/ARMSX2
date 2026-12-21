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

#include "autocases_vuident_maddpass.h"
#include "autocases_vuident_passthru.h"

namespace recompiler_tests
{
namespace {

enum FtKind { kBcX = 0, kBcY, kBcZ, kBcW, kVec, kI, kQ, kOp };
enum Kind { kAdd, kSub, kMul, kMadd, kMsub };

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

// ---------------------------------------------------------------- MADD family

// An exponent-255 ACC plus or minus a product at exponent 230 or below is ACC.
// The product's exponent is e_a + e_b - 127 + carry, read off the words, so a
// zero, a flushed product and an exponent-255 multiplicand against a small one
// all qualify. Randomized differential of every MADD, MSUB, MADDA and MSUBA
// form and OPMSUB, COP2 macro and VU0/VU1 micro.
//
// Dimensions, crossed per case:
//   form        MADD, MSUB with bc, i, q and the A-forms; OPMSUB
//   dest field  every non-empty mask
//   ACC         exponent 255 (Inf- and NaN-looking mantissas included), or
//               finite
//   product     a zero or denormal multiplicand, an underflowing product,
//               exponent 1..229, exponent 230 by either carry, an exponent-255
//               multiplicand against one at 101 or 102
//   near miss   exponent 231 by either carry, 232..254, and past 255
//   registers   fs == ft, fd == fs, fd == ft
//   status      cleared, or (macro) carrying random sticky bits
//
// microVU has no product sticky (the multiply stage's ZSUO nibble in the
// status sticky field), so its STATUS is asserted to be the interpreter's
// without the bits only the product sets. The COP2 macro path sets them at
// mode 4, and its STATUS is asserted to be the interpreter's.

namespace {

// In the order of VuMaddPassForm.
const Form kMaddForms[] = {
	{"MADD", 0x29, -1, kMadd, kVec},
	{"MADDx", 0x08, -1, kMadd, kBcX}, {"MADDy", 0x09, -1, kMadd, kBcY},
	{"MADDz", 0x0A, -1, kMadd, kBcZ}, {"MADDw", 0x0B, -1, kMadd, kBcW},
	{"MADDi", 0x23, -1, kMadd, kI}, {"MADDq", 0x21, -1, kMadd, kQ},
	{"MADDA", 0x3D, 10, kMadd, kVec},
	{"MADDAx", 0x3C, 2, kMadd, kBcX}, {"MADDAy", 0x3D, 2, kMadd, kBcY},
	{"MADDAz", 0x3E, 2, kMadd, kBcZ}, {"MADDAw", 0x3F, 2, kMadd, kBcW},
	{"MADDAi", 0x3F, 8, kMadd, kI}, {"MADDAq", 0x3D, 8, kMadd, kQ},
	{"MSUB", 0x2D, -1, kMsub, kVec},
	{"MSUBx", 0x0C, -1, kMsub, kBcX}, {"MSUBy", 0x0D, -1, kMsub, kBcY},
	{"MSUBz", 0x0E, -1, kMsub, kBcZ}, {"MSUBw", 0x0F, -1, kMsub, kBcW},
	{"MSUBi", 0x27, -1, kMsub, kI}, {"MSUBq", 0x25, -1, kMsub, kQ},
	{"MSUBA", 0x3D, 11, kMsub, kVec},
	{"MSUBAx", 0x3C, 3, kMsub, kBcX}, {"MSUBAy", 0x3D, 3, kMsub, kBcY},
	{"MSUBAz", 0x3E, 3, kMsub, kBcZ}, {"MSUBAw", 0x3F, 3, kMsub, kBcW},
	{"MSUBAi", 0x3F, 9, kMsub, kI}, {"MSUBAq", 0x3D, 9, kMsub, kQ},
	{"OPMSUB", 0x2E, -1, kMsub, kOp},
};
constexpr int kMaddFormCount = static_cast<int>(std::size(kMaddForms));

u32 Carry(u32 a, u32 b)
{
	const u64 ma = 0x800000u | (a & 0x7FFFFFu), mb = 0x800000u | (b & 0x7FFFFFu);
	return static_cast<u32>((ma * mb) >> 47);
}

// e_a + e_b + carry: the product's exponent plus 127.
int ProductSum(u32 a, u32 b) { return static_cast<int>(Exp(a) + Exp(b) + Carry(a, b)); }

bool MaddPass(u32 acc, u32 a, u32 b) { return Top(acc) && ProductSum(a, b) <= 357; }

// The multiply stage's sticky nibble (vuProductSticky): Z 1, S 2, U 4, O 8.
u32 ProductSticky(u32 a, u32 b)
{
	const u32 sign = ((a ^ b) >> 31) << 1;
	if (Exp(a) == 0 || Exp(b) == 0)
		return sign | 1u;
	const int e = ProductSum(a, b) - 127;
	if (e <= 0)
		return sign | 5u;
	return e >= 256 ? sign | 8u : sign;
}

// A host Inf or quiet NaN can come out of the host arithmetic unchanged.
bool HostQuiet(u32 x) { return (x & 0x400000u) || !(x & 0x7FFFFFu); }

u32 AtExp(Rng& r, int e)
{
	static constexpr u32 kMant[] = {0, 0x7FFFFFu, 0x400000u, 1};
	const u32 m = r.Chance(40) ? kMant[r.Below(std::size(kMant))] : r.Next();
	return r.Sign() | WithExp(static_cast<u32>(e), m);
}

u32 Zeroish(Rng& r) { return r.Chance(50) ? r.Sign() : (r.Sign() | (1u + r.Below(0x7FFFFF))); }

// A multiplicand for `b` whose product lands near exponent sum `s`; a sum out
// of reach gives a zero or an exponent-255 word instead. On the 230/231 edge
// the mantissa is 0 or all ones, so the carry is 0 or (b's mantissa != 0).
u32 Toward(Rng& r, int s, u32 b)
{
	const int e = s - static_cast<int>(Exp(b));
	if (e < 1)
		return Zeroish(r);
	if (e > 254)
		return TopWord(r);
	if (s >= 356 && s <= 358)
		return r.Sign() | WithExp(static_cast<u32>(e), r.Chance(50) ? 0x7FFFFFu : 0);
	return AtExp(r, e);
}

int SumFor(Rng& r, int pick)
{
	if (pick < 10) return 2 + static_cast<int>(r.Below(124));   // underflows
	if (pick < 35) return 127 + static_cast<int>(r.Below(230)); // exponent 1..229
	if (pick < 60) return 356 + static_cast<int>(r.Below(3));   // 230/231 by carry
	if (pick < 75) return 359 + static_cast<int>(r.Below(23));  // 232..254
	return 382 + static_cast<int>(r.Below(120));                // past 255
}

void MakeMaddLane(Rng& r, const u32* fixed, u32& acc, u32& a, u32& b)
{
	const u32 pick = r.Below(100);
	acc = pick < 70 ? TopWord(r) : pick < 80 ? AtExp(r, 254) : Mid(r);
	const u32 kind = r.Below(100);
	if (fixed)
	{
		b = *fixed;
		if (pick >= 80 && Exp(b) >= 1 && Exp(b) < 255)
			a = Toward(r, 167 + static_cast<int>(r.Below(160)), b);
		else if (kind < 15)
			a = Zeroish(r);
		else if (kind < 25)
			a = TopWord(r);
		else if (kind < 35)
			a = Mid(r);
		else
			a = Toward(r, SumFor(r, static_cast<int>(r.Below(100))), b);
		return;
	}
	if (pick >= 80)
	{
		a = Mid(r);
		b = Mid(r);
	}
	else if (kind < 15)
	{
		a = Zeroish(r);
		b = r.Chance(40) ? TopWord(r) : AtExp(r, 1 + static_cast<int>(r.Below(254)));
	}
	else if (kind < 30)
	{
		a = TopWord(r);
		b = AtExp(r, r.Chance(50) ? 101 + static_cast<int>(r.Below(2)) : 1 + static_cast<int>(r.Below(110)));
	}
	else if (kind < 40)
	{
		a = Mid(r);
		b = Mid(r);
	}
	else
	{
		const int s = SumFor(r, static_cast<int>(r.Below(100)));
		const int lo = std::max(1, s - 254), hi = std::min(254, s - 1);
		const int ea = lo + static_cast<int>(r.Below(static_cast<u32>(std::max(1, hi - lo + 1))));
		a = (s >= 356 && s <= 358) ? r.Sign() | WithExp(static_cast<u32>(ea), r.Chance(70) ? 0x7FFFFFu : 0) : AtExp(r, ea);
		b = Toward(r, s, a);
	}
	if (r.Chance(50))
		std::swap(a, b);
}

Case MakeMadd(Rng& r, bool micro, int formIndex)
{
	Case c{};
	c.form = &kMaddForms[formIndex];
	c.mask = 1u + r.Below(15);
	for (int l = 0; l < 4; ++l)
	{
		c.vfs[l] = Mid(r);
		c.vft[l] = Mid(r);
		c.vfd[l] = Mid(r);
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
			MakeMaddLane(r, nullptr, c.acc[l], a, b);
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
		const u32 pick = r.Below(100);
		const u32 b = pick < 15 ? Zeroish(r) : pick < 35 ? TopWord(r) : pick < 50 ? AtExp(r, 1 + static_cast<int>(r.Below(101)))
			: AtExp(r, 1 + static_cast<int>(r.Below(254)));
		for (int l = 0; l < 4; ++l)
		{
			u32 a, bb;
			MakeMaddLane(r, &b, c.acc[l], a, bb);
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

enum MaddClass { kmPass, kmNear, kmExact, kmOther };

MaddClass ClassifyMadd(u32 acc, u32 a, u32 b)
{
	if (MaddPass(acc, a, b))
		return kmPass;
	if (Top(acc))
		return HostQuiet(acc) ? kmOther : kmNear;
	if (Top(a) || Top(b) || Exp(acc) < 70 || Exp(acc) >= 180)
		return kmOther;
	if (Exp(a) == 0 || Exp(b) == 0)
		return kmExact;
	const int e = ProductSum(a, b) - 127;
	return (e >= 40 && e <= 200) ? kmExact : kmOther;
}

struct MaddTally
{
	int pass[kMaddFormCount] = {};
	int near = 0, exact = 0, flagsChecked = 0, stickyGap = 0;
	int zeroOp = 0, underflow = 0, edge230 = 0, edge231 = 0, topOperand = 0;
};

template <typename RunFn>
void CheckMadd(const Case& c, int mode, bool passes, bool stickyGap, const char* engine, RunFn run,
	MaddTally& t)
{
	Pair2 o{};
	run(c, mode, o);
	SCOPED_TRACE(Describe(c, mode, engine));
	SCOPED_TRACE(::testing::Message() << std::hex << "acc " << c.acc[0] << " " << c.acc[1] << " " << c.acc[2]
		<< " " << c.acc[3] << " interp " << o.interp.w[0] << " " << o.interp.w[1] << " " << o.interp.w[2] << " "
		<< o.interp.w[3] << " jit " << o.jit.w[0] << " " << o.jit.w[1] << " " << o.jit.w[2] << " " << o.jit.w[3]);
	const bool exact = mode == 4;
	bool flags = true;
	u32 product = 0;
	for (int l = 0; l < 4; ++l)
	{
		SCOPED_TRACE(::testing::Message() << "lane " << "xyzw"[l]);
		if (!Writes(c.mask, l))
		{
			EXPECT_EQ(o.jit.w[l], o.interp.w[l]) << "unwritten lane";
			continue;
		}
		u32 a, b;
		Pair(c, l, a, b);
		const u32 acc = c.acc[l];
		product |= ProductSticky(a, b);
		const int s = ProductSum(a, b);
		switch (ClassifyMadd(acc, a, b))
		{
			case kmPass:
				EXPECT_EQ(o.interp.w[l], acc) << "the interpreter no longer returns ACC";
				t.pass[c.form - kMaddForms]++;
				t.zeroOp += Exp(a) == 0 || Exp(b) == 0;
				t.underflow += Exp(a) != 0 && Exp(b) != 0 && s <= 127;
				t.edge230 += s == 357 && Carry(a, b);
				t.topOperand += Top(a) || Top(b);
				if (!passes)
				{
					if (!HostQuiet(acc))
						EXPECT_NE(o.jit.w[l], o.interp.w[l]) << "returned ACC where the word is bounded";
					flags = false;
					break;
				}
				EXPECT_EQ(o.jit.w[l], o.interp.w[l]) << "JIT did not return ACC";
				flags = flags && exact;
				break;
			case kmNear:
				if (exact && o.interp.w[l] != acc)
					EXPECT_NE(o.jit.w[l], acc) << "returned ACC on a near miss";
				t.edge231 += s == 358 && Carry(a, b);
				flags = false;
				t.near++;
				break;
			case kmExact:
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
		const u32 only = product & ~((o.interp.stat & 0xFu) | ((c.status >> 6) & 0xFu));
		EXPECT_EQ(o.jit.mac, o.interp.mac);
		EXPECT_EQ(o.jit.stat, o.interp.stat & ~(stickyGap ? only << 6 : 0u)) << "product sticky " << only;
		t.flagsChecked++;
		t.stickyGap += only != 0;
	}
}

void ExpectMaddLive(const MaddTally& t, int perForm)
{
	for (int f = 0; f < kMaddFormCount; ++f)
		EXPECT_GE(t.pass[f], perForm) << kMaddForms[f].name << ": too few pass-through lanes";
	EXPECT_GE(t.near, perForm * kMaddFormCount / 3);
	EXPECT_GE(t.exact, perForm * kMaddFormCount / 8);
	EXPECT_GE(t.flagsChecked, perForm * kMaddFormCount / 4);
	EXPECT_GE(t.stickyGap, perForm);
	EXPECT_GE(t.zeroOp, perForm * kMaddFormCount / 4);
	EXPECT_GE(t.underflow, perForm);
	EXPECT_GE(t.edge230, perForm / 2);
	EXPECT_GE(t.edge231, perForm / 4);
	EXPECT_GE(t.topOperand, perForm * 2);
}

template <typename RunFn>
void SweepMadd(u32 seed, bool micro, int mode, const char* engine, RunFn run, int casesPerForm, MaddTally& t)
{
	Rng r{seed};
	for (int f = 0; f < kMaddFormCount; ++f)
	{
		for (int k = 0; k < casesPerForm; ++k)
			CheckMadd(MakeMadd(r, micro, f), mode, mode == 4 || (!micro && mode == 3), micro, engine, run, t);
	}
}

} // namespace

TEST(VuMaddPassThrough, MacroMatchesInterpreter)
{
	MaddTally t;
	SweepMadd(0x3ADD0000u, false, 4, "macro", RunMacro, kCasesPerForm, t);
	ExpectMaddLive(t, kCasesPerForm / 2);
}

TEST(VuMaddPassThrough, MacroModeThreeReturnsAcc)
{
	MaddTally t;
	SweepMadd(0x3ADD0013u, false, 3, "macro", RunMacro, kCasesPerForm / 6, t);
	for (int f = 0; f < kMaddFormCount; ++f)
		EXPECT_GE(t.pass[f], 2) << kMaddForms[f].name;
}

// Macro mode 3 is MacroModeThreeReturnsAcc's.
TEST(VuMaddPassThrough, BelowMode4BoundsTheWord)
{
	for (int mode = 0; mode <= 3; ++mode)
	{
		for (int e = 0; e < 3; ++e)
		{
			if (e == 0 && mode == 3)
				continue;
			MaddTally t;
			const auto micro = [e](const Case& c, int m, Pair2& o) { RunMicro(e - 1, c, m, o); };
			if (e == 0)
				SweepMadd(0x3ADD0010u + static_cast<u32>(mode), false, mode, "macro", RunMacro, kCasesPerForm / 6, t);
			else
				SweepMadd(0x3ADD0020u + static_cast<u32>(mode * 2 + e), true, mode, e == 1 ? "vu0" : "vu1", micro,
					kCasesPerForm / 6, t);
			for (int f = 0; f < kMaddFormCount; ++f)
				EXPECT_GE(t.pass[f], 2) << kMaddForms[f].name << " mode " << mode << " engine " << e;
		}
	}
}

TEST(VuMaddPassThrough, MicroMatchesInterpreter)
{
	for (int vu = 0; vu < 2; ++vu)
	{
		MaddTally t;
		const auto run = [vu](const Case& c, int m, Pair2& o) { RunMicro(vu, c, m, o); };
		SweepMadd(0x3BDD0000u + static_cast<u32>(vu), true, 4, vu ? "vu1" : "vu0", run, kCasesPerForm, t);
		SCOPED_TRACE(::testing::Message() << "vu" << vu);
		ExpectMaddLive(t, kCasesPerForm / 2);
	}
}


// ---------------------------------------------------------------- console

namespace {

using namespace console_vuident_passthru;

// The probe's registers: fs vf1, ft vf2, ACC seeded from vf3 + vf7, fd vf4.
Case ConsoleCase(const VuPassCase& v, const Form* form)
{
	Case c{};
	c.form = form ? form : &kForms[v.form];
	c.mask = 0xF;
	c.fd = 4;
	c.fs = 1;
	c.ft = 2;
	return c;
}

void RunConsoleMacro(const VuPassCase& v, Pair2& o, const Form* form = nullptr)
{
	using namespace mips;
	using namespace mips::ee;
	const Case c = ConsoleCase(v, form);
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

void RunConsoleMicro(int vu, const VuPassCase& v, Pair2& o, const Form* form = nullptr)
{
	using namespace vu;
	const Case c = ConsoleCase(v, form);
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

namespace {

using namespace console_vuident_maddpass;

// The VuPassCase fields the console runners read.
VuPassCase AsPassCase(const VuMaddPassCase& v)
{
	VuPassCase p{};
	p.row = v.row;
	p.lanes = v.lanes;
	std::copy(std::begin(v.fs), std::end(v.fs), std::begin(p.fs));
	std::copy(std::begin(v.ft), std::end(v.ft), std::begin(p.ft));
	std::copy(std::begin(v.acc), std::end(v.acc), std::begin(p.acc));
	std::copy(std::begin(v.out), std::end(v.out), std::begin(p.out));
	p.q = v.q;
	p.i = v.i;
	p.mac = v.mac;
	p.stat = v.stat;
	return p;
}

// Each row through the console runners above, with the form swapped in.
template <typename RunFn>
void RunMaddConsole(const VuMaddPassCase& v, RunFn run, Pair2& o)
{
	const VuPassCase p = AsPassCase(v);
	run(p, &kMaddForms[v.form], o);
}

// Every pass-through lane's word and MAC bits, both engines. A row that passes
// in all four lanes also has its whole MAC and, in macro mode, its STATUS, the
// console's for both. Returns the lanes the JIT was checked on.
int ScoreMaddConsole(const VuMaddPassCase& v, const Pair2& o, bool status, int& gaps)
{
	const Form& f = kMaddForms[v.form];
	Case c{};
	c.form = &f;
	std::copy(std::begin(v.fs), std::end(v.fs), std::begin(c.vfs));
	std::copy(std::begin(v.ft), std::end(v.ft), std::begin(c.vft));
	c.i = v.i;
	c.q = v.q;
	u32 product = 0;
	for (int l = 0; l < 4; ++l)
	{
		u32 a, b;
		Pair(c, l, a, b);
		product |= ProductSticky(a, b);
		EXPECT_EQ(MaddPass(v.acc[l], a, b), ((v.lanes >> (3 - l)) & 1u) != 0) << "lane " << "xyzw"[l];
	}
	const u32 only = product & ~(v.stat & 0xFu);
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
				EXPECT_EQ(e.stat, v.stat & 0xFFFu) << "product sticky " << only;
		}
	}
	gaps += v.lanes == 0xF && only != 0;
	return lanes;
}

} // namespace

TEST(VuMaddPassThroughConsole, FormsMatchTheCapture)
{
	ASSERT_EQ(kMaddFormCount, VM_OPMSUB + 1);
	EXPECT_STREQ(kMaddForms[VM_MADDq].name, "MADDq");
	EXPECT_STREQ(kMaddForms[VM_MADDAi].name, "MADDAi");
	EXPECT_STREQ(kMaddForms[VM_MSUBAw].name, "MSUBAw");
	EXPECT_STREQ(kMaddForms[VM_MSUBq].name, "MSUBq");
}

TEST(VuMaddPassThroughConsole, MacroMatchesConsole)
{
	int lanes = 0, gaps = 0;
	for (const VuMaddPassCase& v : kVuMaddPassCases)
	{
		SCOPED_TRACE(::testing::Message() << "macro row " << v.row << " " << kMaddForms[v.form].name);
		Pair2 o{};
		RunMaddConsole(v, [](const VuPassCase& p, const Form* f, Pair2& out) { RunConsoleMacro(p, out, f); }, o);
		lanes += ScoreMaddConsole(v, o, true, gaps);
	}
	EXPECT_EQ(lanes, kVuMaddPassLanes);
	EXPECT_GE(gaps, 10) << "rows whose STATUS needs the product sticky";
}

TEST(VuMaddPassThroughConsole, MicroMatchesConsole)
{
	for (int vu = 0; vu < 2; ++vu)
	{
		int lanes = 0, gaps = 0;
		for (const VuMaddPassCase& v : kVuMaddPassCases)
		{
			SCOPED_TRACE(::testing::Message() << "vu" << vu << " row " << v.row << " " << kMaddForms[v.form].name);
			Pair2 o{};
			RunMaddConsole(v, [vu](const VuPassCase& p, const Form* f, Pair2& out) { RunConsoleMicro(vu, p, out, f); }, o);
			lanes += ScoreMaddConsole(v, o, false, gaps);
		}
		EXPECT_EQ(lanes, kVuMaddPassLanes) << "vu" << vu;
	}
}

} // namespace recompiler_tests
