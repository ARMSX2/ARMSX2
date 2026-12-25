// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

// VU1 loops written by hand in NEON. A routine runs in front of the compiled code of a block that
// enters its loop, on the state microVU keeps between blocks, and takes the loop some whole passes
// further. The compiled block then goes on as if the loop had been entered that much later.
//
// To add a loop: write its routine, and add a line to the table in VuAotKernels.cpp.
//
// The compiled loop always runs the last passes, because a routine does not compute flags.

#include "common/Pcsx2Defs.h"

struct VURegs;

namespace vuaot::kernels
{
	// The vertex loop: every pass loads a vertex, transforms one, divides it by w and stores one, and
	// a vertex spends four passes in the loop. The loop is two halves that differ in the registers
	// that hold the transformed vertex. Each half is a block that ends in a branch to the other, and
	// a visit can start at either.
	//
	// By vertex, with M the rows of the matrix and T the row added to them:
	//
	//   pass k      raw.xyz = mem[in + stride]; rawUv.xy = mem[in + 1]; in += stride
	//               pos.xyz = ITOF4(raw)
	//   pass k + 1  uv.xy = ITOF12(rawUv)                (uv.z is not written in the loop)
	//               ACC += M[0] * pos.x; ACC += M[1] * pos.y; clip = M[2] * pos.z + ACC
	//               ACC = T + VF0.x
	//               Q = VF0.w / clip.w                   (read from the next pass on)
	//   pass k + 2  screen.xyz = clip * Q; stq.xyz = uv * Q
	//   pass k + 3  mem[out + 1].xyz = stq; out += stride; mem[out].xyz = FTOI4(screen)
	//
	// The count goes down by one a pass, and the loop ends when it is zero.
	struct VertexLoop
	{
		// VF registers
		u8 matrix[3];
		u8 translate;
		u8 pos;
		u8 clip[2]; // half 0 writes [0] and reads [1], half 1 the other way round
		u8 rawUv;
		u8 uv[2]; // as clip
		u8 screen;
		u8 stq;
		// VI registers
		u8 viIn;
		u8 viOut;
		u8 viStride;
		u8 viCount;
		// Cycles of a pass that the loop itself branched to.
		u8 passCycles;
	};

	// Passes FastForwardVertexLoop leaves to the compiled loop, at least. One pass writes every
	// register the routine leaves alone, and MAC and STATUS for the four cycles after the loop. But
	// a divide sets the I and D bits of STATUS in the pass after its own, and the routine does not say
	// what its last divide would have set: that takes a second pass.
	static constexpr u32 kVertexLoopTail = 2;
	// A visit with fewer passes than this is not worth the call.
	static constexpr u32 kVertexLoopMinPasses = kVertexLoopTail + 8;

	// Called where the block of half `half` is about to run. Takes the loop an even number of passes
	// further, so that the same block still comes next, and returns that number. Returns 0, having
	// changed nothing, where it does not apply:
	// - too few passes or cycles
	// - a stride of 0 or 1, or a negative one
	// - vertices that wrap in VU1 memory
	// - output that overlaps the input, unless it is three or more vertices behind. A loop that works
	//   in place has its output pointer exactly three behind, as long as a vertex is in the loop.
	// - an exponent of 255 in the translation, in ACC or in the position to be transformed first
	//
	// `cycles` is what is left of the budget once the block has taken what it needs. All the passes
	// of the visit have to fit, so that the program does not stop before the last ones have
	// rebuilt the flags.
	//
	// `q` is the lane of microVU's Q pair that the block's multiplies read: the pending one if the block
	// is entered with a divide in flight that lands before the first of them, the current one if it is
	// entered with none. The block must not be entered with a longer divide or root in flight, an
	// EFU result or an XGKICK.
	//
	// The results are microVU's, bit for bit, at VU1 clamp mode 1 (vu1Overflow alone) with VU1's FPCR
	// in the host's, when that rounds toward zero and flushes denormals, and when no add of the loop is
	// one that takes the PS2's adder (VuPackedAdd.h). The caller checks this.
	//
	// It does not write the flags, the divide flag, the register the raw position is loaded into, the one
	// the fixed point position is stored from, or the clip and uv registers the next pass writes.
	u32 FastForwardVertexLoop(VURegs& vu, const VertexLoop& loop, u32 half, s32 cycles, float* q);

	// The table of loops that have a routine.
	//
	// microVU and vu-aot ask it about every block they compile for VU1. Where a block starts one of the
	// loops, by the words in micro memory, they put a call of Run in front of the block's code. The call
	// is on the ways in from outside the loop, not on the loop's own branches, and only a visit of at
	// least LoopEntry::minPasses passes makes it.
	//
	// A routine is written for VU1 clamp mode 1, the default FPCR and no gamefix that changes the loop's
	// instructions or its cycles (mVUvuAotLoopsOn checks these), and it leaves the sticky bits of STATUS
	// as they were. So it only runs while no reader of those bits is known (VuAotLive.h, StickyTripped).

	// A block that starts a loop of the table.
	struct LoopEntry
	{
		u32 loop;    // its index in the table
		u32 start;   // which of the loop's starts the block is
		u32 viCount; // the VI register with the passes left
		u32 minPasses;
		u32 passCycles;
	};
	// Pairs of micro memory, from `first` up to `end`.
	struct PairRange
	{
		u32 first = 0, end = 0;
	};
	// Whether the block of `pairs` pairs at `pair` starts a loop of the table. A loop's words are on both
	// sides of the block: `read` becomes the pairs the answer depends on besides the block's own, also
	// where the answer is no. It is empty unless the block itself is one of the loop's. Most blocks have
	// another length, and cost a comparison.
	bool FindLoop(const u32* micro, u32 memPairs, u32 pair, u32 pairs, LoopEntry& out, PairRange& read);

	// What the first pass over the block found (microRegInfo and microOp).
	struct BlockState
	{
		u32 q, p, xgkick; // cycles a divide or root, an EFU result and an XGKICK are still in flight at its entry
		bool packedAdds; // one of its adds takes the PS2's adder, or I holds a packing limit at its entry
	};
	// The argument that has Run run the loop in front of this block, or -1 where the routine does not
	// apply to a block entered in this state.
	s32 RunArgument(const LoopEntry& entry, const BlockState& block);

	// Takes the loop as far as its routine can and returns the cycles that took, 0 if it changed nothing.
	// `cycles` and `q` are FastForwardVertexLoop's, except that `q` points at both lanes of the Q pair.
	s32 Run(u32 argument, VURegs& vu, s32 cycles, float* q);

	// Changes with the table. Saved code names a loop by its index and has its registers compiled in.
	u64 TableStamp();
	// When this file was compiled. Saved code calls into it.
	const char* CompiledAt();

	struct Stats
	{
		u64 runs = 0;    // visits a routine took further
		u64 passes = 0;  // the passes it took them
		u64 refused = 0; // calls that changed nothing
	};
	Stats GetStats();

#ifdef PCSX2_RECOMPILER_TESTS
	// Adds the `pairs` pairs at `words` to the table as a vertex loop whose halves start at the two pairs
	// `starts`. VU1 must be idle, and what it compiled before does not call the routine.
	void TestAddVertexLoop(const u32* words, u32 pairs, const u32 (&starts)[2], u32 blockPairs, const VertexLoop& loop);
	// Leaves only the shipped loops, or no loop at all.
	void TestResetTable(bool shipped = true);
#endif
} // namespace vuaot::kernels
