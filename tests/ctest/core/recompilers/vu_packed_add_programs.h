// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

// Programs that pack an integer into a float: add a small number to 2^23, so
// that the low bits of the sum's word are the integer, then limit the sum
// with a constant above 2^23 (VuPackedAdd.h). Shared by the microVU tests
// (vu_packed_add_tests.cpp) and the vu-aot ones (vuaot_lowering_tests.cpp).

#include "harness/VuTestHarness.h"

#include <vector>

namespace recompiler_tests::packed
{
using namespace vu;

constexpr u32 kBias = 0x4B000000u;  // 2^23
constexpr u32 kLimit = 0x4B0000FFu; // 2^23 + 255
constexpr u32 kPlain = 0x437F8000u; // 255.5, a limit that packs nothing

// The numbers added to 2^23 and the word of each sum. The PS2's adder keeps
// one bit below the sum's last, so it takes everything down to -0.5 for 0. A
// round-toward-zero add steps down for each of them.
constexpr u32 kColour[4] = {0xB58637BDu, 0xBE800000u, 0xBECCCCCDu, 0xBF19999Au}; // -1e-6, -0.25, -0.4, -0.6
constexpr u32 kSum[4] = {kBias, kBias, kBias, 0x4AFFFFFFu};
constexpr u32 kSumTowardZero = 0x4AFFFFFFu;

constexpr u32 kLowerNop = 0x8000033Cu;
inline VuOp L(u32 lower) { return VuOp{lower, VNOP_U()}; }
inline VuOp U(u32 upper) { return VuOp{kLowerNop, upper}; }
inline VuOp P(u32 lower, u32 upper) { return VuOp{lower, upper}; }
inline VuOp Nop() { return U(VNOP_U()); }
// `upper` in the pair that loads I. It still sees the I from before.
inline VuOp LoadI(u32 value, u32 upper = VNOP_U()) { return IBit(VuOp{value, upper}); }

// vf31 = 2^23, vf30 = 1.0, vf6 = the four numbers, vf16 = the same with the
// sign changed, vf5 = vf6 in another lane order; memory at 0x100 has a
// number a quadword for the loops.
inline void SeedPacked(VuTestHarness& h)
{
	h.SetVfBits(31, kBias, kBias, kBias, kBias);
	h.SetVf(30, 1.0f, 1.0f, 1.0f, 1.0f);
	h.SetVfBits(6, kColour[0], kColour[1], kColour[2], kColour[3]);
	h.SetVfBits(16, kColour[0] ^ 0x80000000u, kColour[1] ^ 0x80000000u, kColour[2] ^ 0x80000000u, kColour[3] ^ 0x80000000u);
	h.SetVfBits(5, kColour[2], kColour[3], kColour[0], kColour[1]);
	// The interpreter puts the sign of a MADD's or MSUB's product in the sticky
	// bits of STATUS, as the console does; the recompilers leave it out.
	h.IgnoreViInDiff(REG_STATUS_FLAG);
	h.TrackMemWindow(0x100, 0x200);
	for (u32 i = 0; i < 0x20; i++)
	{
		if (i < 0x10)
			h.WriteMemU128(0x100 + i * 16, kColour[i & 3], kColour[(i + 1) & 3], 0x42C80000u, kColour[(i + 3) & 3]);
		else
			h.WriteMemU128(0x100 + i * 16, 0, 0, 0, 0);
	}
}

// The pipelined loop: the first number is packed ahead of the loop, and each
// pass limits and stores the word the pass before it packed. The add comes
// after the limit in the loop's block, and the add ahead of the loop has its
// limit in another block. Nothing limits the last pass's word.
inline std::vector<VuOp> PipelinedLoop(u32 passes, u32 limit = kLimit, bool useMax = false)
{
	return {
		L(VIADDIU_L(vi::vi1, vi::vi0, static_cast<u16>(passes))),              // 0
		L(VIADDIU_L(vi::vi2, vi::vi0, 0x10)),                                  // 1
		P(VIADDIU_L(vi::vi3, vi::vi0, 0x20), VADDAx_U(mask::xyzw, 31, 0)),     // 2
		U(VMADD_U(mask::xyzw, 7, 30, 5)),                                      // 3: the first number
		L(VLQI_L(mask::xyzw, 6, vi::vi2)),                                     // 4
		LoadI(limit, VNOP_U()),                                                // 5: loop head
		P(VISUBIU_L(vi::vi1, vi::vi1, 1), useMax ? VMAXi_U(mask::xyzw, 8, 7) : VMINIi_U(mask::xyzw, 8, 7)), // 6
		U(VADDAx_U(mask::xyzw, 31, 0)),                                        // 7
		U(VMADD_U(mask::xyzw, 7, 30, 6)),                                      // 8: the next pass's number
		P(VLQI_L(mask::xyzw, 6, vi::vi2), VNOP_U()),                           // 9
		L(VIBNE_L(vi::vi1, vi::vi0, 5 - 10 - 1)),                              // 10
		L(VSQI_L(mask::xyzw, 8, vi::vi3)),                                     // 11: delay slot
		EBit(Nop()),                                                           // 12
	};
}

// The limit's constant is loaded once, two blocks before the add, and the
// loop is entered by a taken branch. Its block is the target of nothing else.
inline std::vector<VuOp> ConstantFromAnEarlierBlock(u32 passes, u32 limit = kLimit)
{
	return {
		LoadI(limit),                                                          // 0
		L(VIADDIU_L(vi::vi1, vi::vi0, static_cast<u16>(passes))),              // 1
		L(VIADDIU_L(vi::vi2, vi::vi0, 0x10)),                                  // 2
		L(VIADDIU_L(vi::vi3, vi::vi0, 0x20)),                                  // 3
		L(VIBEQ_L(vi::vi0, vi::vi0, 8 - 4 - 1)),                               // 4: always taken
		Nop(),                                                                 // 5
		L(VB_L(15 - 6 - 1)),                                                   // 6
		Nop(),                                                                 // 7
		P(VLQI_L(mask::xyzw, 6, vi::vi2), VADDAx_U(mask::xyzw, 31, 0)),        // 8: loop head
		L(VISUBIU_L(vi::vi1, vi::vi1, 1)),                                     // 9
		U(VMADD_U(mask::xyzw, 7, 30, 6)),                                      // 10
		Nop(),                                                                 // 11
		U(VMINIi_U(mask::xyzw, 8, 7)),                                         // 12
		L(VIBNE_L(vi::vi1, vi::vi0, 8 - 13 - 1)),                              // 13
		L(VSQI_L(mask::xyzw, 8, vi::vi3)),                                     // 14: delay slot
		EBit(Nop()),                                                           // 15
	};
}

// I holds two constants in turn: the loop's last pair loads the next pass's
// limit, after the other constant was used. The first pass limits with what
// was loaded ahead of the loop, which packs nothing.
inline std::vector<VuOp> ConstantFromTheEndOfTheLoop(u32 passes, u32 limit = kLimit)
{
	return {
		L(VIADDIU_L(vi::vi1, vi::vi0, static_cast<u16>(passes))),              // 0
		L(VIADDIU_L(vi::vi2, vi::vi0, 0x10)),                                  // 1
		L(VIADDIU_L(vi::vi3, vi::vi0, 0x20)),                                  // 2
		LoadI(kPlain),                                                         // 3
		P(VLQI_L(mask::xyzw, 6, vi::vi2), VADDAx_U(mask::xyzw, 31, 0)),        // 4: loop head
		L(VISUBIU_L(vi::vi1, vi::vi1, 1)),                                     // 5
		U(VMADD_U(mask::xyzw, 7, 30, 6)),                                      // 6
		U(VMINIi_U(mask::xyzw, 8, 7)),                                         // 7
		LoadI(kPlain),                                                         // 8
		U(VMINIi_U(mask::xyzw, 9, 6)),                                         // 9
		L(VIBNE_L(vi::vi1, vi::vi0, 4 - 10 - 1)),                              // 10
		LoadI(limit),                                                          // 11: delay slot
		EBit(L(VSQI_L(mask::xyzw, 8, vi::vi3))),                               // 12
	};
}
} // namespace recompiler_tests::packed
