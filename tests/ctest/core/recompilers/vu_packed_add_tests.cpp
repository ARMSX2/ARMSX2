// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// Adds that pack an integer into a float take the PS2's adder at every clamp
// mode (VuPackedAdd.h).
//
// A program adds a small number to 2^23, so the low byte of the sum's word is
// the number, and limits the sum with MINIi or MAXi. For a number a hair below
// zero the PS2 returns 2^23, low byte 0. A round-toward-zero add returns the
// float below it, low byte 255: black turns white. Below vuClampMode 4 the
// recompilers add with the host's adder, so these sums, and only these, get
// the guard bits.
//
// What is under test is which adds get them: the limit can come before the
// add in the block (a pipelined loop) or in another block, its constant can
// be loaded blocks earlier, and code kept from one program must not be used
// for another whose limit differs.

#include "harness/RecompilerTestEnvironment.h"
#include "harness/VuTestHarness.h"

#include "Config.h"
#include "VU.h"
#include "VUmicro.h"
#include "arm64/microVU_Persist-arm64.h"
#include "arm64/microVU_ChunkStore-arm64.h"

#include "vu_packed_add_programs.h"

#include <gtest/gtest.h>

#include <cstring>
#include <string>
#include <vector>

namespace recompiler_tests
{
using namespace packed;

namespace
{
BaseVUmicroCPU& Jit(int vu) { return vu ? static_cast<BaseVUmicroCPU&>(CpuMicroVU1) : static_cast<BaseVUmicroCPU&>(CpuMicroVU0); }

constexpr char kLane[4] = {'x', 'y', 'z', 'w'};
constexpr u32 kLaneMask[4] = {mask::x, mask::y, mask::z, mask::w};

struct ScopedIbitHack
{
	const bool prev = EmuConfig.Gamefixes.IbitHack;
	explicit ScopedIbitHack(bool on) { EmuConfig.Gamefixes.IbitHack = on; }
	~ScopedIbitHack() { EmuConfig.Gamefixes.IbitHack = prev; }
};

// One way to write 2^23 + x. `scalar`: x comes from one place for every lane
// (a broadcast lane, I or Q).
struct AddForm
{
	const char* name;
	bool scalar;
	std::vector<VuOp> (*build)(u32 field, u32 number);
};

std::vector<VuOp> WithAcc(u32 op) { return {U(VADDAx_U(mask::xyzw, 31, 0)), U(op)}; }
u32 Neg(u32 word) { return word ^ 0x80000000u; }

const AddForm kForms[] = {
	{"ADD", false, [](u32 f, u32) { return std::vector<VuOp>{U(VADD_U(f, 7, 31, 6))}; }},
	{"ADD, bias second", false, [](u32 f, u32) { return std::vector<VuOp>{U(VADD_U(f, 7, 6, 31))}; }},
	{"ADD in place", false, [](u32 f, u32) { return std::vector<VuOp>{U(VMAX_U(mask::xyzw, 7, 6, 6)), U(VADD_U(f, 7, 7, 31))}; }},
	{"SUB", false, [](u32 f, u32) { return std::vector<VuOp>{U(VSUB_U(f, 7, 31, 16))}; }},
	{"MADD", false, [](u32 f, u32) { return WithAcc(VMADD_U(f, 7, 30, 6)); }},
	{"MSUB", false, [](u32 f, u32) { return WithAcc(VMSUB_U(f, 7, 30, 16)); }},
	{"ADDx", true, [](u32 f, u32 n) { return std::vector<VuOp>{LoadI(n), U(VMINIi_U(mask::x, 9, 0)), U(VADDx_U(f, 7, 31, 9))}; }},
	{"SUBx", true, [](u32 f, u32 n) { return std::vector<VuOp>{LoadI(Neg(n)), U(VMAXi_U(mask::x, 9, 0)), U(VSUBx_U(f, 7, 31, 9))}; }},
	{"MADDx", true, [](u32 f, u32 n) { return std::vector<VuOp>{LoadI(n), U(VMINIi_U(mask::x, 9, 0)), U(VADDAx_U(mask::xyzw, 31, 0)), U(VMADDx_U(f, 7, 30, 9))}; }},
	{"MSUBx", true, [](u32 f, u32 n) { return std::vector<VuOp>{LoadI(Neg(n)), U(VMAXi_U(mask::x, 9, 0)), U(VADDAx_U(mask::xyzw, 31, 0)), U(VMSUBx_U(f, 7, 30, 9))}; }},
	{"ADDi", true, [](u32 f, u32 n) { return std::vector<VuOp>{LoadI(n), U(VADDi_U(f, 7, 31))}; }},
	{"SUBi", true, [](u32 f, u32 n) { return std::vector<VuOp>{LoadI(Neg(n)), U(VSUBi_U(f, 7, 31))}; }},
	{"MADDi", true, [](u32 f, u32 n) { return std::vector<VuOp>{LoadI(n, VADDAx_U(mask::xyzw, 31, 0)), U(VMADDi_U(f, 7, 30))}; }},
	{"MSUBi", true, [](u32 f, u32 n) { return std::vector<VuOp>{LoadI(Neg(n), VADDAx_U(mask::xyzw, 31, 0)), U(VMSUBi_U(f, 7, 30))}; }},
	{"ADDq", true, [](u32 f, u32) { return std::vector<VuOp>{U(VADDq_U(f, 7, 31))}; }},
	{"SUBq", true, [](u32 f, u32) { return std::vector<VuOp>{U(VSUBq_U(f, 7, 31))}; }},
	{"MADDq", true, [](u32 f, u32) { return WithAcc(VMADDq_U(f, 7, 30)); }},
	{"MSUBq", true, [](u32 f, u32) { return WithAcc(VMSUBq_U(f, 7, 30)); }},
};

// Host code bytes microVU emits for `prog`, from an empty code cache.
u64 EmittedBytes(int vu, const std::vector<VuOp>& prog)
{
	VuTestHarness h(vu);
	SeedPacked(h);
	h.LoadProgram(prog);
	h.RunNoDiff();
	RecompilerTestEnvironment::ResetVuBlockCache(vu);
	const u64 before = mVUPersist::GetStats(vu).emittedCodeBytes;
	h.RunJitPreserveBlockCache();
	return mVUPersist::GetStats(vu).emittedCodeBytes - before;
}

void PokeLower(int vu, u32 pair, u32 word)
{
	std::memcpy(vuRegs[vu].Micro + pair * 8, &word, sizeof(word));
	Jit(vu).Clear(pair * 8, 8);
}
} // namespace

// Every add form, dest field, limit, clamp mode and VU, for the four numbers.
TEST(VuPackedAdd, EveryAddFormGivesTheConsolesWord)
{
	static const u32 kFields[] = {mask::xyzw, mask::xyz, mask::y | mask::w, mask::x, mask::y, mask::z, mask::w};
	for (int vu = 0; vu < 2; vu++)
		for (int mode = 0; mode < 4; mode++)
			for (const AddForm& form : kForms)
				for (int n = 0; n < (form.scalar ? 4 : 1); n++)
					for (const u32 field : kFields)
						for (const bool useMax : {false, true})
						{
							SCOPED_TRACE(::testing::Message() << "VU" << vu << " clamp mode " << mode << " " << form.name
								<< " field " << std::hex << (field >> 21) << std::dec << " number " << n << (useMax ? " MAXi" : " MINIi"));
							VuTestHarness h(vu);
							h.SetVuClampMode(mode);
							SeedPacked(h);
							h.SetVfBits(7, 0, 0, 0, 0);
							const bool subQ = std::strcmp(form.name, "SUBq") == 0 || std::strcmp(form.name, "MSUBq") == 0;
							h.SetQ(subQ ? Neg(kColour[n]) : kColour[n]);
							std::vector<VuOp> p = form.build(field, kColour[n]);
							p.push_back(LoadI(kLimit));
							p.push_back(U(useMax ? VMAXi_U(mask::xyzw, 8, 7) : VMINIi_U(mask::xyzw, 8, 7)));
							p.push_back(EBit(Nop()));
							h.LoadProgram(p);
							h.Run();
							for (int l = 0; l < 4; l++)
							{
								if (!(field & kLaneMask[l]))
									continue;
								const u32 want = kSum[form.scalar ? n : l];
								EXPECT_EQ(h.GetVfBitsInterp(7, kLane[l]), want) << "interpreter, lane " << kLane[l];
								EXPECT_EQ(h.GetVfBitsJit(7, kLane[l]), want) << "lane " << kLane[l];
							}
							if (HasFailure())
								return;
						}
}

// The loops, with every number of passes that enters and leaves differently.
TEST(VuPackedAdd, LoopsMatchTheInterpreter)
{
	for (int vu = 0; vu < 2; vu++)
		for (int mode = 0; mode < 4; mode++)
			for (const u32 passes : {1u, 2u, 3u, 9u})
				for (int shape = 0; shape < 4; shape++)
				{
					SCOPED_TRACE(::testing::Message() << "VU" << vu << " clamp mode " << mode << " passes " << passes << " shape " << shape);
					VuTestHarness h(vu);
					h.SetVuClampMode(mode);
					SeedPacked(h);
					switch (shape)
					{
						case 0: h.LoadProgram(PipelinedLoop(passes)); break;
						case 1: h.LoadProgram(PipelinedLoop(passes, 0x4B00007Fu, true)); break;
						case 2: h.LoadProgram(ConstantFromAnEarlierBlock(passes)); break;
						// The first pass's own word meets no packing limit and
						// is not compared: it is gone after the second pass.
						default: h.LoadProgram(ConstantFromTheEndOfTheLoop(passes + 1)); break;
					}
					h.Run();
				}
}

// The words of the pipelined loop, so the diff above cannot pass with two
// engines that are both wrong: 0 for the numbers down to -0.5, 255 for -0.6,
// and 100 stays 100.
TEST(VuPackedAdd, PipelinedLoopStoresTheConsolesWords)
{
	VuTestHarness h(1);
	SeedPacked(h);
	h.LoadProgram(PipelinedLoop(4));
	h.RunNoDiff();
	for (u32 i = 0; i < 4; i++)
	{
		for (u32 l = 0; l < 4; l++)
		{
			u32 want;
			if (i == 0)
				want = kSum[(l + 2) & 3];
			else
				want = l == 2 ? 0x4B000064u : kSum[(i - 1 + l) & 3];
			EXPECT_EQ(h.GetMemU32Jit(0x200 + i * 16 + l * 4), want) << "vertex " << i << " lane " << kLane[l];
		}
	}
}

// The limit is on one side of a conditional branch, the other one overwrites
// the sum first.
TEST(VuPackedAdd, LimitOnEitherSideOfABranch)
{
	for (int vu = 0; vu < 2; vu++)
		for (const bool onTaken : {false, true})
			for (const bool taken : {false, true})
			{
				SCOPED_TRACE(::testing::Message() << "VU" << vu << " limit on the " << (onTaken ? "taken" : "fall-through") << " side, " << (taken ? "taken" : "not taken"));
				const VuOp limit = U(VMINIi_U(mask::xyzw, 8, 7)), other = U(VMUL_U(mask::xyzw, 7, 30, 30));
				VuTestHarness h(vu);
				SeedPacked(h);
				h.SetVi(vi::vi4, taken ? 0 : 1);
				h.LoadProgram({
					U(VADD_U(mask::xyzw, 7, 31, 6)),            // 0
					L(VIBEQ_L(vi::vi4, vi::vi0, 6 - 1 - 1)),    // 1
					U(VMAX_U(mask::xyzw, 10, 7, 7)),            // 2: the sum itself
					LoadI(kLimit),                              // 3
					EBit(onTaken ? other : limit),              // 4
					Nop(),                                      // 5
					LoadI(kLimit),                              // 6
					EBit(onTaken ? limit : other),              // 7
				});
				h.Run();
				EXPECT_EQ(h.GetVfBitsJit(10, 'x'), kBias);
			}
}

// Shapes one step outside the rule get the code they got before it: the same
// number of bytes as with a limit that packs nothing. The shape inside the
// rule gets more.
TEST(VuPackedAdd, OtherSumsKeepTheHostsAdder)
{
	const auto withLimit = [](std::vector<VuOp> p, u32 limit) {
		p.push_back(LoadI(limit));
		p.push_back(U(VMINIi_U(mask::xyzw, 8, 7)));
		p.push_back(EBit(Nop()));
		return p;
	};
	struct Shape
	{
		const char* name;
		std::vector<VuOp> ops;
	};
	const VuOp add = U(VADD_U(mask::xyzw, 7, 31, 6));
	const Shape other[] = {
		{"a product", {U(VMUL_U(mask::xyzw, 7, 31, 30))}},
		{"a load", {L(VLQ_L(mask::xyzw, 7, vi::vi0, 0x10))}},
		{"a sum in ACC", {U(VADDA_U(mask::xyzw, 31, 6)), U(VMUL_U(mask::xyzw, 7, 31, 30))}},
		{"a sum in another register", {U(VADD_U(mask::xyzw, 9, 31, 6))}},
		{"a sum overwritten by the upper half", {add, U(VMAX_U(mask::xyzw, 7, 6, 6))}},
		{"a sum overwritten by the lower half", {add, L(VMOVE_L(mask::xyzw, 7, 6))}},
	};
	for (int vu = 0; vu < 2; vu++)
	{
		SCOPED_TRACE(::testing::Message() << "VU" << vu);
		const u64 plain = EmittedBytes(vu, withLimit({add}, kPlain));
		EXPECT_EQ(EmittedBytes(vu, withLimit({add}, 0x4A8000FFu)), plain) << "limit at 2^22";
		EXPECT_EQ(EmittedBytes(vu, withLimit({add}, 0x4B8000FFu)), plain) << "limit at 2^24";
		EXPECT_GT(EmittedBytes(vu, withLimit({add}, kLimit)), plain);
		EXPECT_GT(EmittedBytes(vu, withLimit({add}, 0x4B7FFFFFu)), plain);
		for (const Shape& s : other)
			EXPECT_EQ(EmittedBytes(vu, withLimit(s.ops, kLimit)), EmittedBytes(vu, withLimit(s.ops, kPlain))) << s.name;
		// The limit reads y alone, the sum is in x.
		const std::vector<VuOp> otherLane = {U(VADD_U(mask::x, 7, 31, 6)), LoadI(kLimit), U(VMINIi_U(mask::y, 8, 7)), EBit(Nop())};
		const std::vector<VuOp> otherLanePlain = {U(VADD_U(mask::x, 7, 31, 6)), LoadI(kPlain), U(VMINIi_U(mask::y, 8, 7)), EBit(Nop())};
		EXPECT_EQ(EmittedBytes(vu, otherLane), EmittedBytes(vu, otherLanePlain));
		EXPECT_EQ(EmittedBytes(vu, PipelinedLoop(3, 0x4A8000FFu)), EmittedBytes(vu, PipelinedLoop(3, kPlain)));
		EXPECT_GT(EmittedBytes(vu, PipelinedLoop(3)), EmittedBytes(vu, PipelinedLoop(3, kPlain)));

		// Under IbitHack the constant is read when the block runs: any I
		// word gives one code.
		const ScopedIbitHack hack(true);
		EXPECT_EQ(EmittedBytes(vu, PipelinedLoop(3)), EmittedBytes(vu, PipelinedLoop(3, kPlain)));
	}
}

// Two programs that are the same in the add's block and differ in the
// constant of the limit in the block after it, one after the other in the
// same code cache.
TEST(VuPackedAdd, ProgramsThatDifferInTheNextBlocksLimit)
{
	constexpr u32 kAdd = 4, kNext = 8, kLoad = kNext + 6; // pairs
	// Ahead of the constant, more flag writers than microVU's flag analysis
	// looks past: that reads the next block's words too.
	const VuOp mul = U(VMUL_U(mask::xyzw, 12, 30, 30));
	const std::vector<VuOp> prog = {
		U(VMUL_U(mask::xyzw, 7, 31, 6)),      // 0: another way into the next block
		L(VB_L(kNext - 1 - 1)),               // 1
		Nop(),                                // 2
		Nop(),                                // 3
		U(VADD_U(mask::xyzw, 7, 31, 6)),      // 4
		L(VB_L(kNext - 5 - 1)),               // 5
		Nop(),                                // 6
		Nop(),                                // 7
		mul, mul, mul, mul, mul, mul,         // 8
		LoadI(kLimit),                        // 14
		U(VMINIi_U(mask::xyzw, 8, 7)),        // 15
		EBit(Nop()),                          // 16
	};
	for (int vu = 0; vu < 2; vu++)
		// With `nextFirst` the next block is compiled first, through the other
		// way in, and the code kept for the add does not hold it.
		for (const bool nextFirst : {false, true})
			for (const u32 first : {kLimit, kPlain})
			{
				SCOPED_TRACE(::testing::Message() << "VU" << vu << (nextFirst ? " next block first" : "") << std::hex << " limit " << first << " first");
				VuTestHarness h(vu);
				SeedPacked(h);
				h.LoadProgram(prog);
				h.RunNoDiff();
				RecompilerTestEnvironment::ResetVuBlockCache(vu);
				for (int turn = 0; turn < 4; turn++)
				{
					const u32 limit = ((turn & 1) != 0) == (first == kLimit) ? kPlain : kLimit;
					PokeLower(vu, kLoad, limit);
					if (nextFirst)
					{
						h.SetStartPc(0);
						h.RunJitPreserveBlockCache();
					}
					h.SetStartPc(kAdd * 8);
					h.RunJitPreserveBlockCache();
					EXPECT_EQ(h.GetVfBitsJit(7, 'y'), limit == kLimit ? kBias : kSumTowardZero) << "turn " << turn;
				}
			}
}

// The same for a constant in a block before the add's.
TEST(VuPackedAdd, ProgramsThatDifferInAnEarlierBlocksConstant)
{
	for (int vu = 0; vu < 2; vu++)
	{
		SCOPED_TRACE(::testing::Message() << "VU" << vu);
		VuTestHarness h(vu);
		SeedPacked(h);
		h.LoadProgram(ConstantFromAnEarlierBlock(2));
		h.RunNoDiff();
		RecompilerTestEnvironment::ResetVuBlockCache(vu);
		for (int turn = 0; turn < 4; turn++)
		{
			const u32 limit = (turn & 1) ? kPlain : kLimit;
			PokeLower(vu, 0, limit);
			h.RunJitPreserveBlockCache();
			EXPECT_EQ(h.GetVfBitsJit(7, 'x'), limit == kLimit ? kBias : kSumTowardZero) << "turn " << turn;
		}
	}
}

// VU0's code from a saved program.
TEST(VuPackedAdd, SavedProgramKeepsTheAdder)
{
	const std::vector<VuOp> prog = PipelinedLoop(4);
	mVUPersist::SetRecordingEnabled(true);
	{
		VuTestHarness h(0);
		SeedPacked(h);
		h.LoadProgram(prog);
		h.Run();
		h.RunJitPreserveBlockCache();
		std::vector<u8> image;
		ASSERT_TRUE(mVUPersist::TestSerializeNewestProgram(0, image));
		// Another program first, so the saved one lands somewhere else.
		{
			VuTestHarness pad(0);
			pad.LoadProgram({U(VMAX_U(mask::xyzw, 8, 7, 7)), EBit(Nop())});
			pad.Run();
			pad.RunJitPreserveBlockCache();
		}
		h.LoadProgram(prog);
		CpuMicroVU0.Clear(0, VU0_PROGSIZE);
		const u64 compiles = mVUPersist::GetBlockCompileCount(0);
		ASSERT_TRUE(mVUPersist::TestHydrate(0, image.data(), image.size()));
		EXPECT_TRUE(mVUPersist::TestVerifyHydratedCode(0, image.data(), image.size()));
		h.RunJitPreserveBlockCache();
		EXPECT_EQ(mVUPersist::GetBlockCompileCount(0), compiles) << "the saved program was compiled again";
		for (const auto& d : DiffVu(h.JitSnapshot(), h.InterpSnapshot(), VuDiffMode::PipelinePermissive, {REG_STATUS_FLAG}))
			ADD_FAILURE() << d;
	}
	mVUPersist::SetRecordingEnabled(false);
	RecompilerTestEnvironment::ResetVuBlockCache(0);
}

} // namespace recompiler_tests
