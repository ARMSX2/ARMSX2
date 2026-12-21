// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// What the VU0 macro operations that read a float word do with the words
// vuClampMode 3 writes at the top of the range.
//
// At vuClampMode 3 an add, multiply or multiply-add whose result is at or
// above 2^128 in magnitude writes the console's word
// (vu0_macro_range_level_console_tests.cpp): anything up to 0x7FFFFFFF, which
// the host reads as an infinity or a NaN. Below mode 3 the same operations
// write a word no larger than 0x7F7FFFFF in magnitude. Each case here runs one
// producer and then, in the same block, one consumer of its result, and reads
// back what the consumer leaves: its destination's four words, Q and the
// divide unit's STATUS bits, the clip flag, or the words QMFC2 and SQC2 move.
//
// The interpreter is the reference. Its divide unit matches the console's
// capture on every row, exponent 255 included
// (vu_divunit_console_conformance_tests.cpp). Its MAX and MINI order words as
// sign-magnitude integers, which is what the console does with exponent-255
// words. CLIP compares words as integers, and FTOI, ABS, the moves and the
// transfers read them as bits.
//
// The producer's result is, across five lane layouts, each of 0x7FFFFFFF,
// 0xFFFFFFFF, 0x7F800000, 0xFF800001 and 3.0 in each lane.

#include "harness/EeRecTestHarness.h"
#include "harness/MipsEncode.h"
#include "harness/RecompilerTestEnvironment.h"

#include "VU.h"

#include <gtest/gtest.h>

#include <cstdio>
#include <string>
#include <vector>

namespace recompiler_tests {

using namespace mips;
using namespace mips::ee;

namespace {

// The five words the producers write, and half of each: the add doubles it as
// Fs + Ft, the multiply as Fs * 2.0, the multiply-add as ACC + Fs * 1.0.
constexpr int kWordCount = 5;
constexpr u32 kWords[kWordCount] = {0x7FFFFFFFu, 0xFFFFFFFFu, 0x7F800000u, 0xFF800001u, 0x40400000u};
constexpr u32 kHalves[kWordCount] = {0x7F7FFFFFu, 0xFF7FFFFFu, 0x7F000000u, 0xFF000001u, 0x3FC00000u};

// Layout k puts word (k + lane) % 5 in each lane, so over the five layouts
// each word reaches each lane once.
constexpr int kLayouts = kWordCount;
u32 LaneOf(const u32 (&table)[kWordCount], int layout, int lane)
{
	return table[(layout + lane) % kWordCount];
}

// vf3 is the producer's result. vf6 holds ordinary numbers of both signs for
// the consumers that take a second operand. vf4 and vf5 are destinations and
// start as a sentinel, so a lane a consumer does not write shows.
constexpr u32 kVfA = 1, kVfB = 2, kVfP = 3, kVfD = 4, kVfE = 5, kVfO = 6;
constexpr u32 kOrdinary[4] = {0x40000000u, 0xBF000000u, 0x3F800000u, 0xC0800000u}; // 2, -0.5, 1, -4
constexpr u32 kSentinel = 0x12345678u;
constexpr u32 kOldP = 0x3F800000u;
constexpr u32 kI = 0x7F7FFFFFu;

enum Producer { kAdd, kMul, kMadd };
const char* const kProducerName[] = {"ADD", "MUL", "MADD"};
constexpr u32 kProducerMasks[] = {0xF, 0x6};

u32 ProducerWord(Producer p, u32 mask)
{
	switch (p)
	{
		case kAdd: return VADD_C2(mask, kVfP, kVfA, kVfB);
		case kMul: return VMUL_C2(mask, kVfP, kVfA, kVfB);
		default: return VMADD_C2(mask, kVfP, kVfA, kVfB);
	}
}

// The consumers' encodings the shared encoder does not have. `n` picks the
// fraction: 0, 4, 12, 15.
constexpr u32 VFTOIn_C2(int n, u32 mask, u32 ft, u32 fs) { return COP2_FMAC(mask, 0x05, fs, ft, 0x3Cu | n); }
constexpr u32 VITOFn_C2(int n, u32 mask, u32 ft, u32 fs) { return COP2_FMAC(mask, 0x04, fs, ft, 0x3Cu | n); }
constexpr u32 VABS_C2(u32 mask, u32 ft, u32 fs) { return COP2_FMAC(mask, 0x07, fs, ft, 0x3D); }
constexpr u32 VMR32_C2(u32 mask, u32 ft, u32 fs) { return COP2_SPEC2(mask, ft, fs, 0x0C, 0x3D); }
constexpr u32 VMAXbc_C2(u32 mask, u32 fd, u32 fs, u32 ft, int bc) { return COP2_FMAC(mask, fd, fs, ft, 0x10u + bc); }
constexpr u32 VMINIbc_C2(u32 mask, u32 fd, u32 fs, u32 ft, int bc) { return COP2_FMAC(mask, fd, fs, ft, 0x14u + bc); }
constexpr u32 VMAXi_C2(u32 mask, u32 fd, u32 fs) { return COP2_FMAC(mask, fd, fs, 0, 0x1D); }
constexpr u32 VMINIi_C2(u32 mask, u32 fd, u32 fs) { return COP2_FMAC(mask, fd, fs, 0, 0x1F); }

// What a consumer writes, and so what is compared.
enum : u32
{
	kOutD = 1u,     // vf4
	kOutE = 2u,     // vf5
	kOutQ = 4u,     // Q and the divide unit's STATUS bits
	kOutClip = 8u,  // the clip flag
	kOutMoves = 16u // vf3 through QMFC2, and through SQC2 and LQ
};

// STATUS D and I and their stickies, the divide unit's bits.
constexpr u32 kDivUnitStatus = 0xC30u;

// Where a Q consumer's operands come from, for the record.
struct Src
{
	u32 vf;
	int lane;
};

struct Consumer
{
	std::string name;
	std::vector<u32> words;
	u32 outs;
	// Lane-wise consumers: output lane l reads vf3 lane (l + rot) % 4, or lane
	// bc of vf3 for every l when bc >= 0.
	int rot = 0;
	int bc = -1;
	// Q consumers: the operands, by register and lane. b.vf is 0 for VSQRT.
	Src a{0, 0}, b{0, 0};
};

std::string Dest(u32 mask)
{
	std::string s;
	for (int l = 0; l < 4; l++)
		if (mask & (8u >> l))
			s += "xyzw"[l];
	return s;
}

constexpr u32 kConsumerMasks[] = {0xF, 0xA, 0x5, 0x1};

std::vector<Consumer> Consumers()
{
	static const char* const kFrac[] = {"0", "4", "12", "15"};
	std::vector<Consumer> v;
	for (u32 m : kConsumerMasks)
	{
		const std::string dot = "." + Dest(m);
		for (int n = 0; n < 4; n++)
		{
			v.push_back({std::string("FTOI") + kFrac[n] + dot, {VFTOIn_C2(n, m, kVfD, kVfP)}, kOutD});
			v.push_back({std::string("FTOI") + kFrac[n] + "+ITOF" + kFrac[n] + dot,
				{VFTOIn_C2(n, 0xF, kVfD, kVfP), VITOFn_C2(n, m, kVfE, kVfD)}, kOutD | kOutE});
		}
		v.push_back({"ABS" + dot, {VABS_C2(m, kVfD, kVfP)}, kOutD});
		v.push_back({"MOVE" + dot, {VMOVE_C2(m, kVfD, kVfP)}, kOutD});
		Consumer mr32{"MR32" + dot, {VMR32_C2(m, kVfD, kVfP)}, kOutD};
		mr32.rot = 1;
		v.push_back(mr32);
		v.push_back({"MAX" + dot, {VMAX_C2(m, kVfD, kVfP, kVfO)}, kOutD});
		v.push_back({"MINI" + dot, {VMINI_C2(m, kVfD, kVfP, kVfO)}, kOutD});
		v.push_back({"MAXi" + dot, {VMAXi_C2(m, kVfD, kVfP)}, kOutD});
		v.push_back({"MINIi" + dot, {VMINIi_C2(m, kVfD, kVfP)}, kOutD});
		for (int bc = 0; bc < 4; bc++)
		{
			const std::string b(1, "xyzw"[bc]);
			v.push_back({"MAX" + b + dot + " fs=vf3", {VMAXbc_C2(m, kVfD, kVfP, kVfO, bc)}, kOutD});
			v.push_back({"MINI" + b + dot + " fs=vf3", {VMINIbc_C2(m, kVfD, kVfP, kVfO, bc)}, kOutD});
			Consumer mx{"MAX" + b + dot + " ft=vf3", {VMAXbc_C2(m, kVfD, kVfO, kVfP, bc)}, kOutD};
			Consumer mn{"MINI" + b + dot + " ft=vf3", {VMINIbc_C2(m, kVfD, kVfO, kVfP, bc)}, kOutD};
			mx.bc = mn.bc = bc;
			v.push_back(mx);
			v.push_back(mn);
		}
	}
	for (int f = 0; f < 4; f++)
	{
		const int g = (f + 1) % 4;
		const std::string x(1, "xyzw"[f]), y(1, "xyzw"[g]);
		auto q = [&](const std::string& name, u32 word, Src a, Src b) {
			Consumer c{name, {word}, kOutQ};
			c.a = a;
			c.b = b;
			v.push_back(c);
		};
		q("DIV vf3." + x + "/vf6." + x, VDIV_C2(f, f, kVfP, kVfO), {kVfP, f}, {kVfO, f});
		q("DIV vf6." + x + "/vf3." + x, VDIV_C2(f, f, kVfO, kVfP), {kVfO, f}, {kVfP, f});
		q("DIV vf3." + x + "/vf3." + y, VDIV_C2(f, g, kVfP, kVfP), {kVfP, f}, {kVfP, g});
		q("SQRT vf3." + x, VSQRT_C2(f, kVfP), {kVfP, f}, {0, 0});
		q("RSQRT vf3." + x + "/vf6." + x, VRSQRT_C2(f, f, kVfP, kVfO), {kVfP, f}, {kVfO, f});
		q("RSQRT vf6." + x + "/vf3." + x, VRSQRT_C2(f, f, kVfO, kVfP), {kVfO, f}, {kVfP, f});
		q("RSQRT vf3." + x + "/vf3." + y, VRSQRT_C2(f, g, kVfP, kVfP), {kVfP, f}, {kVfP, g});
	}
	v.push_back({"CLIP vf3 against vf3.w", {VCLIP_C2(kVfP, kVfP)}, kOutClip});
	v.push_back({"CLIP vf6 against vf3.w", {VCLIP_C2(kVfP, kVfO)}, kOutClip});
	v.push_back({"CLIP vf3 against vf6.w", {VCLIP_C2(kVfO, kVfP)}, kOutClip});
	v.push_back({"QMFC2 and SQC2", {}, kOutMoves});
	return v;
}

// The GPRs the program's tail reads everything into.
constexpr u32 rQ = reg::t0, rStat = reg::t1, rClip = reg::t2, rP = reg::t3, rD = reg::t4, rE = reg::t5,
			  rBase = reg::t6, rStored = reg::t7;

std::vector<u32> Program(Producer p, u32 pmask, const Consumer& c)
{
	std::vector<u32> prog;
	prog.push_back(ProducerWord(p, pmask));
	prog.insert(prog.end(), c.words.begin(), c.words.end());
	prog.push_back(CFC2(rQ, REG_Q));
	prog.push_back(CFC2(rStat, REG_STATUS_FLAG));
	prog.push_back(CFC2(rClip, REG_CLIP_FLAG));
	prog.push_back(QMFC2(rP, kVfP));
	prog.push_back(QMFC2(rD, kVfD));
	prog.push_back(QMFC2(rE, kVfE));
	prog.push_back(LUI(rBase, static_cast<u16>(RecompilerTestEnvironment::kScratchAddr >> 16)));
	prog.push_back(SQC2(kVfP, rBase, 0));
	prog.push_back(LQ(rStored, 0, rBase));
	return prog;
}

void Seed(EeRecTestHarness& h, Producer p, int layout)
{
	u32 half[4];
	for (int l = 0; l < 4; l++)
		half[l] = LaneOf(kHalves, layout, l);
	h.SeedVu0VfBits(kVfA, half[0], half[1], half[2], half[3]);
	if (p == kAdd)
		h.SeedVu0VfBits(kVfB, half[0], half[1], half[2], half[3]);
	else
	{
		const u32 b = (p == kMul) ? 0x40000000u : 0x3F800000u;
		h.SeedVu0VfBits(kVfB, b, b, b, b);
	}
	h.SeedVu0AccBits(half[0], half[1], half[2], half[3]);
	h.SeedVu0VfBits(kVfP, kOldP, kOldP, kOldP, kOldP);
	h.SeedVu0VfBits(kVfD, kSentinel, kSentinel, kSentinel, kSentinel);
	h.SeedVu0VfBits(kVfE, kSentinel, kSentinel, kSentinel, kSentinel);
	h.SeedVu0VfBits(kVfO, kOrdinary[0], kOrdinary[1], kOrdinary[2], kOrdinary[3]);
	h.SeedVu0Vi(REG_I, kI);
}

struct Outcome
{
	u32 q, stat, clip;
	u32 p[4], d[4], e[4], stored[4];
};

void Quad(u32 (&out)[4], u64 lo, u64 hi)
{
	out[0] = static_cast<u32>(lo);
	out[1] = static_cast<u32>(lo >> 32);
	out[2] = static_cast<u32>(hi);
	out[3] = static_cast<u32>(hi >> 32);
}

// mode < 0 runs the interpreter.
Outcome RunCase(Producer p, u32 pmask, int layout, const Consumer& c, int mode)
{
	EeRecTestHarness h;
	if (mode >= 0)
		h.SetVu0ClampMode(mode);
	h.EnableVu0Capture();
	h.EnableCop1();
	Seed(h, p, layout);
	h.LoadProgram(Program(p, pmask, c));
	Outcome o{};
	if (mode < 0)
	{
		h.RunInterpOnly();
		o.q = h.GetGprInterp(rQ);
		o.stat = h.GetGprInterp(rStat);
		o.clip = h.GetGprInterp(rClip);
		Quad(o.p, h.GetGpr64Interp(rP), h.GetGprUpper64Interp(rP));
		Quad(o.d, h.GetGpr64Interp(rD), h.GetGprUpper64Interp(rD));
		Quad(o.e, h.GetGpr64Interp(rE), h.GetGprUpper64Interp(rE));
		Quad(o.stored, h.GetGpr64Interp(rStored), h.GetGprUpper64Interp(rStored));
	}
	else
	{
		h.RunJitNoDiff();
		o.q = h.GetGprJit(rQ);
		o.stat = h.GetGprJit(rStat);
		o.clip = h.GetGprJit(rClip);
		Quad(o.p, h.GetGpr64Jit(rP), h.GetGprUpper64Jit(rP));
		Quad(o.d, h.GetGpr64Jit(rD), h.GetGprUpper64Jit(rD));
		Quad(o.e, h.GetGpr64Jit(rE), h.GetGprUpper64Jit(rE));
		Quad(o.stored, h.GetGpr64Jit(rStored), h.GetGprUpper64Jit(rStored));
	}
	return o;
}

// The consumer's outputs where `got` differs from `want`, as text; empty when
// they agree.
std::string Differences(const Consumer& c, const Outcome& want, const Outcome& got)
{
	std::string s;
	char buf[96];
	auto quad = [&](const char* name, const u32 (&w)[4], const u32 (&g)[4]) {
		for (int l = 0; l < 4; l++)
		{
			if (w[l] == g[l])
				continue;
			std::snprintf(buf, sizeof(buf), " %s.%c want %08X got %08X", name, "xyzw"[l], w[l], g[l]);
			s += buf;
		}
	};
	if (c.outs & kOutD)
		quad("vf4", want.d, got.d);
	if (c.outs & kOutE)
		quad("vf5", want.e, got.e);
	if (c.outs & kOutQ)
	{
		if (want.q != got.q)
		{
			std::snprintf(buf, sizeof(buf), " Q want %08X got %08X", want.q, got.q);
			s += buf;
		}
		if ((want.stat ^ got.stat) & kDivUnitStatus)
		{
			std::snprintf(buf, sizeof(buf), " STATUS D/I want %03X got %03X", want.stat & kDivUnitStatus,
				got.stat & kDivUnitStatus);
			s += buf;
		}
	}
	if (c.outs & kOutClip)
	{
		if (want.clip != got.clip)
		{
			std::snprintf(buf, sizeof(buf), " CLIP want %06X got %06X", want.clip, got.clip);
			s += buf;
		}
	}
	if (c.outs & kOutMoves)
	{
		quad("QMFC2", want.p, got.p);
		quad("SQC2", want.stored, got.stored);
	}
	return s;
}

std::string CaseName(const Consumer& c, Producer p, u32 pmask, int layout)
{
	char buf[64];
	std::snprintf(buf, sizeof(buf), "%s.%s layout %d, then ", kProducerName[p], Dest(pmask).c_str(), layout);
	return buf + c.name;
}

u32 SrcWord(const Src& s, const Outcome& interp)
{
	return s.vf == kVfP ? interp.p[s.lane] : kOrdinary[s.lane];
}

// Whether a divide-unit op reads a word in exponent 255.
bool ReadsTheTopBinade(const Consumer& c, const Outcome& interp)
{
	auto top = [](u32 w) { return (w & 0x7F800000u) == 0x7F800000u; };
	return top(SrcWord(c.a, interp)) || (c.b.vf != 0 && top(SrcWord(c.b, interp)));
}

} // namespace

// The producers write the words the cases are built around, at mode 3 as in
// the interpreter. Unwritten lanes keep vf3's old word.
TEST(Vu0MacroRangeLevelConsumers, TheProducersWriteTheTopOfTheRange)
{
	const Consumer none{"nothing", {}, kOutMoves};
	for (Producer p : {kAdd, kMul, kMadd})
	{
		for (u32 pmask : kProducerMasks)
		{
			for (int layout = 0; layout < kLayouts; layout++)
			{
				SCOPED_TRACE(CaseName(none, p, pmask, layout));
				const Outcome want = RunCase(p, pmask, layout, none, -1);
				const Outcome got = RunCase(p, pmask, layout, none, 3);
				for (int l = 0; l < 4; l++)
				{
					const u32 expect = (pmask & (8u >> l)) ? LaneOf(kWords, layout, l) : kOldP;
					EXPECT_EQ(want.p[l], expect) << "interpreter lane " << "xyzw"[l];
					EXPECT_EQ(got.p[l], expect) << "mode 3 lane " << "xyzw"[l];
				}
			}
		}
	}
}

// Every consumer at mode 3 against the interpreter. The divide unit keeps the
// host's divide and root for operands below exponent 255, as the modes below
// do, and those differ from the unit's recurrence in the last bit
// (VuDivUnitConsole counts them). Where a divide-unit op reads no exponent-255
// word, its Q is held to mode 2's instead.
TEST(Vu0MacroRangeLevelConsumers, EveryConsumerMatchesTheInterpreterAtModeThree)
{
	std::vector<std::string> diffs;
	int cases = 0, topBinadeQ = 0;
	for (const Consumer& c : Consumers())
	{
		for (Producer p : {kAdd, kMul, kMadd})
		{
			for (u32 pmask : kProducerMasks)
			{
				for (int layout = 0; layout < kLayouts; layout++)
				{
					Outcome want = RunCase(p, pmask, layout, c, -1);
					if (c.outs & kOutQ)
					{
						if (ReadsTheTopBinade(c, want))
							topBinadeQ++;
						else
							want.q = RunCase(p, pmask, layout, c, 2).q;
					}
					const Outcome got = RunCase(p, pmask, layout, c, 3);
					const std::string d = Differences(c, want, got);
					if (!d.empty())
						diffs.push_back(CaseName(c, p, pmask, layout) + ":" + d);
					cases++;
				}
			}
		}
	}
	// 156 consumers, 3 producers, 2 producer masks, 5 layouts. Of the 840
	// divide-unit cases, the ones that read an exponent-255 word: 72 for each
	// of the five forms with one operand from vf3, 99 for each of the two with
	// both.
	EXPECT_EQ(cases, 4680);
	EXPECT_EQ(topBinadeQ, 558);
	EXPECT_EQ(diffs.size(), 0u);
	for (size_t i = 0; i < diffs.size() && i < 40; i++)
		ADD_FAILURE() << diffs[i];
}

// For the record: each case at modes 2 and 3 beside the interpreter, one line
// per output lane (or per Q, or per clip flag), with the vf3 words it read.
TEST(Vu0MacroRangeLevelConsumers, DISABLED_PrintModesTwoAndThree)
{
	for (const Consumer& c : Consumers())
	{
		for (Producer p : {kAdd, kMul, kMadd})
		{
			for (u32 pmask : kProducerMasks)
			{
				for (int layout = 0; layout < kLayouts; layout++)
				{
					const Outcome in = RunCase(p, pmask, layout, c, -1);
					const Outcome in2 = RunCase(p, pmask, layout, c, -1);
					const Outcome m2 = RunCase(p, pmask, layout, c, 2);
					const Outcome m3 = RunCase(p, pmask, layout, c, 3);
					const bool d2 = !Differences(c, in, m2).empty();
					const bool d3 = !Differences(c, in, m3).empty();
					const bool stable = Differences(c, in, in2).empty();
					const std::string head = CaseName(c, p, pmask, layout);
					if (c.outs & (kOutD | kOutE))
					{
						const u32 m = (c.words.back() >> 21) & 0xFu;
						for (int l = 0; l < 4; l++)
						{
							if (!(m & (8u >> l)))
								continue;
							const int src = c.bc >= 0 ? c.bc : (l + c.rot) % 4;
							const bool e = (c.outs & kOutE) != 0;
							std::printf("L3C-LANE|%s|%s|%c|in %08X|interp %08X|mode2 %08X|mode3 %08X|%s%s%s\n",
								c.name.c_str(), head.c_str(), "xyzw"[l], in.p[src], e ? in.e[l] : in.d[l],
								e ? m2.e[l] : m2.d[l], e ? m3.e[l] : m3.d[l], d2 ? "M2" : "", d3 ? "M3" : "",
								stable ? "" : "UNSTABLE");
						}
					}
					if (c.outs & kOutQ)
					{
						std::printf("L3C-Q|%s|%s|in %08X %08X|interp %08X %03X|mode2 %08X %03X|mode3 %08X %03X|%s%s%s\n",
							c.name.c_str(), head.c_str(), SrcWord(c.a, in), c.b.vf ? SrcWord(c.b, in) : 0u, in.q,
							in.stat & kDivUnitStatus, m2.q, m2.stat & kDivUnitStatus, m3.q, m3.stat & kDivUnitStatus,
							d2 ? "M2" : "", d3 ? "M3" : "", stable ? "" : "UNSTABLE");
					}
					if (c.outs & kOutClip)
					{
						std::printf("L3C-CLIP|%s|%s|in %08X %08X %08X %08X|interp %06X|mode2 %06X|mode3 %06X|%s%s%s\n",
							c.name.c_str(), head.c_str(), in.p[0], in.p[1], in.p[2], in.p[3], in.clip, m2.clip,
							m3.clip, d2 ? "M2" : "", d3 ? "M3" : "", stable ? "" : "UNSTABLE");
					}
					if (c.outs & kOutMoves)
					{
						for (int l = 0; l < 4; l++)
						{
							std::printf("L3C-MOVE|%s|%s|%c|interp %08X %08X|mode2 %08X %08X|mode3 %08X %08X|%s%s%s\n",
								c.name.c_str(), head.c_str(), "xyzw"[l], in.p[l], in.stored[l], m2.p[l],
								m2.stored[l], m3.p[l], m3.stored[l], d2 ? "M2" : "", d3 ? "M3" : "",
								stable ? "" : "UNSTABLE");
						}
					}
				}
			}
		}
	}
}

} // namespace recompiler_tests
