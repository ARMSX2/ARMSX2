// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// The host code the COP2 macro FMAC emitters produce, as a listing.
//
// A change meant for one vuClampMode has to leave the code every other mode
// emits exactly as it was. That is a claim about bytes, which no value test
// can make: two different instruction sequences can give the same answers on
// every operand a test thinks of. So this prints the compiled block of every
// FMAC form, at every dest mask shape and destination aliasing the emitters
// treat differently, at modes 0 to 4. Run it on two builds with
// --gtest_also_run_disabled_tests and diff the COP2-EMIT lines.
//
// The block is the whole hot block: the op, the flag-run close, the VF cache
// writeback and the block tail. Bodies emitted into the cold arena are not
// part of it, and neither are the dispatchers. The divide unit's ops have a
// listing of their own, in the same form.

#include "harness/EeRecTestHarness.h"
#include "harness/MipsEncode.h"
#include "harness/RecompilerTestEnvironment.h"

#include "R5900.h"

#include <gtest/gtest.h>

#include <cstdio>
#include <string>
#include <vector>

extern bool recEeBlockHostInfo(u32 pc_query, uptr* fnptr, u32* host_size, uptr* lut_fnptr);

namespace recompiler_tests {

using namespace mips;
using namespace mips::ee;

namespace {

struct Form
{
	const char* name;
	bool special2; // result in ACC; the fd field carries the index's upper bits
	u32 index;     // SPECIAL1 funct, or SPECIAL2 table index
};

const Form kForms[] = {
	{"ADDx", false, 0x00}, {"ADDy", false, 0x01}, {"ADDz", false, 0x02}, {"ADDw", false, 0x03},
	{"SUBx", false, 0x04}, {"SUBy", false, 0x05}, {"SUBz", false, 0x06}, {"SUBw", false, 0x07},
	{"MADDx", false, 0x08}, {"MADDy", false, 0x09}, {"MADDz", false, 0x0A}, {"MADDw", false, 0x0B},
	{"MSUBx", false, 0x0C}, {"MSUBy", false, 0x0D}, {"MSUBz", false, 0x0E}, {"MSUBw", false, 0x0F},
	{"MULx", false, 0x18}, {"MULy", false, 0x19}, {"MULz", false, 0x1A}, {"MULw", false, 0x1B},
	{"MULq", false, 0x1C}, {"MULi", false, 0x1E},
	{"ADDq", false, 0x20}, {"MADDq", false, 0x21}, {"ADDi", false, 0x22}, {"MADDi", false, 0x23},
	{"SUBq", false, 0x24}, {"MSUBq", false, 0x25}, {"SUBi", false, 0x26}, {"MSUBi", false, 0x27},
	{"ADD", false, 0x28}, {"MADD", false, 0x29}, {"MUL", false, 0x2A}, {"SUB", false, 0x2C},
	{"MSUB", false, 0x2D}, {"OPMSUB", false, 0x2E},
	{"ADDAx", true, 0x00}, {"ADDAy", true, 0x01}, {"ADDAz", true, 0x02}, {"ADDAw", true, 0x03},
	{"SUBAx", true, 0x04}, {"SUBAy", true, 0x05}, {"SUBAz", true, 0x06}, {"SUBAw", true, 0x07},
	{"MADDAx", true, 0x08}, {"MADDAy", true, 0x09}, {"MADDAz", true, 0x0A}, {"MADDAw", true, 0x0B},
	{"MSUBAx", true, 0x0C}, {"MSUBAy", true, 0x0D}, {"MSUBAz", true, 0x0E}, {"MSUBAw", true, 0x0F},
	{"MULAx", true, 0x18}, {"MULAy", true, 0x19}, {"MULAz", true, 0x1A}, {"MULAw", true, 0x1B},
	{"MULAq", true, 0x1C}, {"MULAi", true, 0x1E},
	{"ADDAq", true, 0x20}, {"MADDAq", true, 0x21}, {"ADDAi", true, 0x22}, {"MADDAi", true, 0x23},
	{"SUBAq", true, 0x24}, {"MSUBAq", true, 0x25}, {"SUBAi", true, 0x26}, {"MSUBAi", true, 0x27},
	{"ADDA", true, 0x28}, {"MADDA", true, 0x29}, {"MULA", true, 0x2A}, {"SUBA", true, 0x2C},
	{"MSUBA", true, 0x2D}, {"OPMULA", true, 0x2E},
};

// Register shapes: fd apart from both sources, fd on fs, fd on ft, fs on ft,
// and VF0 as fs or as ft.
struct Regs
{
	const char* name;
	u32 fd, fs, ft;
};
const Regs kRegs[] = {{"apart", 3, 1, 2}, {"fd=fs", 1, 1, 2}, {"fd=ft", 2, 1, 2}, {"fs=ft", 3, 1, 1},
	{"fs=vf0", 3, 0, 2}, {"ft=vf0", 3, 1, 0}};

// Full, one lane at each end, three lanes, a split pair and an adjacent one.
constexpr u32 kMasks[] = {0xF, 0x8, 0x1, 0xE, 0x5, 0xC};

// What comes before the op in the block: nothing; a full write of its
// destination (VADD, or VADDA for ACC), which leaves it resident and dirty in
// the VF cache; a full write of Fs, so a source is already resident; or the
// same op once before, so two of them share the block.
enum Prefix { kCold, kWarm, kSrcWarm, kTwice };
const char* const kPrefixName[] = {"cold", "warm", "srcwarm", "twice"};

u32 Encode(const Form& f, u32 mask, const Regs& r)
{
	if (f.special2)
		return COP2_FMAC(mask, f.index >> 2, r.fs, r.ft, 0x3Cu | (f.index & 3u));
	return COP2_FMAC(mask, r.fd, r.fs, r.ft, f.index);
}

std::string BlockWords()
{
	uptr fn = 0, lut = 0;
	u32 size = 0;
	if (!recEeBlockHostInfo(RecompilerTestEnvironment::kProgramPc, &fn, &size, &lut))
		return "no-block";
	std::string out;
	const u32* code = reinterpret_cast<const u32*>(fn);
	char buf[12];
	for (u32 i = 0; i < size / 4; i++)
	{
		std::snprintf(buf, sizeof(buf), "%08x ", code[i]);
		out += buf;
	}
	return out;
}

void Emit(int mode, const Form& f, u32 mask, const Regs& r, Prefix prefix)
{
	// From an empty code region, so every block is compiled at the same host
	// address in every build. A block that lands elsewhere has other
	// PC-relative words, and a branch to a dispatcher can need a veneer.
	recCpu.Reset();
	EeRecTestHarness h;
	h.SetVu0ClampMode(mode);
	h.EnableVu0Capture();
	h.EnableCop1();
	std::vector<u32> prog;
	if (prefix == kWarm)
		prog.push_back(f.special2 ? COP2_FMAC(0xF, 0x28 >> 2, 5, 6, 0x3C) : VADD_C2(0xF, r.fd, 5, 6));
	else if (prefix == kSrcWarm && r.fs != 0)
		prog.push_back(VADD_C2(0xF, r.fs, 5, 6));
	else if (prefix == kTwice)
		prog.push_back(Encode(f, mask, r));
	prog.push_back(Encode(f, mask, r));
	h.LoadProgram(prog);
	h.RunJitNoDiff();
	std::printf("COP2-EMIT mode%d %s mask%X %s %s %s\n", mode, f.name, mask, r.name,
		kPrefixName[prefix], BlockWords().c_str());
}

} // namespace

namespace {

// The divide unit's three ops at every pair of lanes, with Fs and Ft apart and
// the same register, cold and with Fs just written by an FMAC (so the block
// writes the VF cache back before the op reads the lanes from memory).
void EmitDivUnit(int mode, const char* name, u32 word, const char* regs, Prefix prefix)
{
	recCpu.Reset();
	EeRecTestHarness h;
	h.SetVu0ClampMode(mode);
	h.EnableVu0Capture();
	h.EnableCop1();
	std::vector<u32> prog;
	if (prefix == kSrcWarm)
		prog.push_back(VADD_C2(0xF, 1, 5, 6));
	prog.push_back(word);
	h.LoadProgram(prog);
	h.RunJitNoDiff();
	std::printf("COP2-EMIT mode%d %s mask0 %s %s %s\n", mode, name, regs, kPrefixName[prefix],
		BlockWords().c_str());
}

} // namespace

TEST(EeVu0Cop2EmitListing, DISABLED_DumpEveryDivideUnitForm)
{
	for (int mode = 0; mode <= 4; mode++)
	{
		for (u32 fsf = 0; fsf < 4; fsf++)
		{
			for (u32 ftf = 0; ftf < 4; ftf++)
			{
				const std::string lanes = std::string(1, "xyzw"[fsf]) + "xyzw"[ftf];
				for (Prefix prefix : {kCold, kSrcWarm})
				{
					for (u32 ft : {2u, 1u})
					{
						const char* regs = ft == 1 ? "fs=ft" : "apart";
						EmitDivUnit(mode, ("DIV" + lanes).c_str(), VDIV_C2(fsf, ftf, 1, ft), regs, prefix);
						EmitDivUnit(mode, ("RSQRT" + lanes).c_str(), VRSQRT_C2(fsf, ftf, 1, ft), regs, prefix);
					}
				}
			}
			const std::string lane(1, "xyzw"[fsf]);
			for (Prefix prefix : {kCold, kSrcWarm})
				EmitDivUnit(mode, ("SQRT" + lane).c_str(), VSQRT_C2(fsf, 1), "ft", prefix);
		}
	}
}

TEST(EeVu0Cop2EmitListing, DISABLED_DumpEveryFmacForm)
{
	for (int mode = 0; mode <= 4; mode++)
	{
		for (const Form& f : kForms)
		{
			for (u32 mask : kMasks)
			{
				for (const Regs& r : kRegs)
				{
					// The fd field of a SPECIAL2 op is its index, so only the
					// source shapes differ there.
					if (f.special2 && r.fd != 3)
						continue;
					for (Prefix prefix : {kCold, kWarm, kSrcWarm, kTwice})
						Emit(mode, f, mask, r, prefix);
				}
			}
		}
	}
}

} // namespace recompiler_tests
