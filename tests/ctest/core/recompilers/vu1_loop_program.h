// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

// A loop that vuaot::kernels::FastForwardVertexLoop runs, in our own allocation of its registers, and two
// programs around it: one that enters it once, and one that enters it for every entry of a list.

#include "harness/VuTestHarness.h"

#include "arm64/vuaot/VuAotKernels.h"

#include <gtest/gtest.h>

#include <bit>
#include <cstring>
#include <random>
#include <vector>

namespace recompiler_tests::vu1_loop {

using namespace vu;
using vuaot::kernels::VertexLoop;

constexpr u32 kMemBytes = 0x4000;
constexpr u32 kMemQwords = kMemBytes / 16;

constexpr VertexLoop kLoop = {
	.matrix = {12, 13, 14}, .translate = 15,
	.pos = 17, .clip = {18, 19}, .rawUv = 20, .uv = {21, 22}, .screen = 23, .stq = 24,
	.viIn = 6, .viOut = 7, .viStride = 8, .viCount = 9,
	.passCycles = 10,
};
constexpr u32 kRawPos = 16, kFixed = 25;
constexpr u32 kLowerNop = 0x8000033C; // MOVE vf0, vf0

constexpr u32 kPassPairs = 10;
constexpr u32 kExitPairs = 10;
constexpr u32 kLoopPairs = 2 * (kPassPairs + kExitPairs);
constexpr u32 kStatusNow = 0x3f; // STATUS without its sticky bits
constexpr u32 kEntryVi = vi::vi5; // the loop is entered as a game resumes it: by a register jump, to either half
constexpr u32 kListVi = vi::vi14; // Visits: the next entry of the list

enum class Entry
{
	DivideInFlight, // the pair before the loop starts a divide
	NoDivide,       // no divide since the program started
};

// What the code after the loop reads first: the four values MAC or STATUS has in the four cycles
// after the last pass.
enum class ReadFirst
{
	Mac,
	Status,
};

struct Program
{
	std::vector<VuOp> pairs;
	u32 head[2]; // the pairs the loop's two halves start at
};

// One pass. The divide is in the last pair, so its flags and its quotient both arrive in the
// next pass, the quotient in the cycle that reads it.
inline void PushPass(std::vector<VuOp>& p, u32 block, s16 branch)
{
	const VertexLoop& l = kLoop;
	const u32 mine = block, other = block ^ 1;
	p.push_back({VISUBIU_L(l.viCount, l.viCount, 1), VFTOI4_U(mask::xyz, kFixed, l.screen)});
	p.push_back({VLQ_L(mask::x | mask::y, l.rawUv, l.viIn, 1), VITOF12_U(mask::x | mask::y, l.uv[mine], l.rawUv)});
	p.push_back({VIADD_L(l.viIn, l.viIn, l.viStride), VNOP_U()});
	p.push_back({VLQ_L(mask::xyz, kRawPos, l.viIn, 0), VMADDAx_U(mask::xyzw, l.matrix[0], l.pos)});
	p.push_back({VSQ_L(mask::xyz, l.stq, l.viOut, 1), VMADDAy_U(mask::xyzw, l.matrix[1], l.pos)});
	p.push_back({VIADD_L(l.viOut, l.viOut, l.viStride), VMADDz_U(mask::xyzw, l.clip[mine], l.matrix[2], l.pos)});
	p.push_back({VSQ_L(mask::xyz, kFixed, l.viOut, 0), VMULq_U(mask::xyz, l.screen, l.clip[other])});
	p.push_back({kLowerNop, VITOF4_U(mask::xyz, l.pos, kRawPos)});
	p.push_back({VIBNE_L(l.viCount, vi::vi0, branch), VADDAx_U(mask::xyzw, l.translate, vf::vf0)});
	p.push_back({VDIV_L(vf::vf0, 3, l.clip[mine], 3), VMULq_U(mask::xyz, l.stq, l.uv[other])});
}

inline void PushFlagReads(std::vector<VuOp>& p, ReadFirst first)
{
	const auto mac = [&](u32 to) {
		for (u32 n = 0; n < 4; n++)
			p.push_back({VFMAND_L(to + n, vi::vi15), VNOP_U()});
	};
	const auto status = [&](u32 to) {
		for (u32 n = 0; n < 4; n++)
			p.push_back({VFSAND_L(to + n, kStatusNow), VNOP_U()});
	};
	if (first == ReadFirst::Mac)
		mac(vi::vi1), status(vi::vi10);
	else
		status(vi::vi1), mac(vi::vi10);
}

// The loop, with its exits: the reads of the flags, then the two pairs `leave` pushes.
template <typename Leave>
void PushLoop(Program& p, ReadFirst first, const Leave& leave)
{
	const auto exit = [&] {
		PushFlagReads(p.pairs, first);
		leave(p.pairs);
	};
	constexpr u32 kBranchPair = 8; // in a pass
	// Half 0 jumps over its exit to half 1, and half 1 goes back to it.
	p.head[0] = static_cast<u32>(p.pairs.size());
	p.head[1] = p.head[0] + kPassPairs + kExitPairs;
	PushPass(p.pairs, 0, static_cast<s16>(kPassPairs + kExitPairs - kBranchPair - 1));
	exit();
	EXPECT_EQ(p.pairs.size(), p.head[1]);
	PushPass(p.pairs, 1, static_cast<s16>(-static_cast<s32>(kPassPairs + kExitPairs + kBranchPair + 1)));
	exit();
}

// Enters the loop once, at the pair in kEntryVi.
inline Program Build(Entry entry, ReadFirst first)
{
	Program p;
	p.pairs.push_back({VJR_L(kEntryVi), VNOP_U()});
	p.pairs.push_back({entry == Entry::DivideInFlight ? VDIV_L(vf::vf0, 3, vf::vf1, 3) : kLowerNop, VNOP_U()});
	PushLoop(p, first, [](std::vector<VuOp>& pairs) {
		pairs.push_back(EBit({kLowerNop, VNOP_U()}));
		pairs.push_back({kLowerNop, VNOP_U()});
	});
	p.pairs.pop_back(); // LoadProgram adds the pair after the last E bit
	return p;
}

// Enters the loop for every quadword of the list at kListVi in VU1 memory: the pair to enter at, the input,
// the output and the number of passes. A quadword with a 0 in front ends the list and the program.
// `beforeEntry` is the lower instruction in the delay slot of the jump into the loop, and `last` the one
// in the program's last pair but one.
constexpr u32 kDivideBeforeEntry = VDIV_L(vf::vf0, 3, vf::vf1, 3);
inline Program BuildVisits(u32 beforeEntry = kDivideBeforeEntry, ReadFirst first = ReadFirst::Mac, u32 last = kLowerNop)
{
	Program p;
	const auto push = [&](u32 lower) { p.pairs.push_back({lower, VNOP_U()}); };
	push(VILW_L(mask::x, kEntryVi, kListVi, 0));
	push(VILW_L(mask::y, kLoop.viIn, kListVi, 0));
	push(VILW_L(mask::z, kLoop.viOut, kListVi, 0));
	push(VILW_L(mask::w, kLoop.viCount, kListVi, 0));
	push(VIADDIU_L(kListVi, kListVi, 1));
	push(kLowerNop);
	push(VIBEQ_L(kEntryVi, vi::vi0, 3)); // to the end
	push(kLowerNop);
	push(VJR_L(kEntryVi));
	push(beforeEntry);
	p.pairs.push_back(EBit({last, VNOP_U()}));
	push(kLowerNop);
	PushLoop(p, first, [](std::vector<VuOp>& pairs) {
		pairs.push_back({VB_L(static_cast<s16>(-static_cast<s32>(pairs.size()) - 1)), VNOP_U()});
		pairs.push_back({kLowerNop, VNOP_U()});
	});
	return p;
}

// Makes the loop of `p` the only one in the table. Its words are those of the loop and of the `more` pairs
// after it.
inline void UseTableOf(const Program& p, u32 more = 0)
{
	std::vector<u32> words;
	for (size_t n = p.head[0]; n < p.head[0] + kLoopPairs + more; n++)
	{
		words.push_back(p.pairs[n].lower);
		words.push_back(p.pairs[n].upper);
	}
	vuaot::kernels::TestResetTable(false);
	vuaot::kernels::TestAddVertexLoop(words.data(), kLoopPairs + more, {0, kPassPairs + kExitPairs}, kPassPairs, kLoop);
}

} // namespace recompiler_tests::vu1_loop
