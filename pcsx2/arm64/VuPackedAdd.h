// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

// Which adds of a VU microprogram pack an integer into a float.
//
// A program that wants a small integer in a word adds it to 2^23 (the low bits
// of the sum's word are then the integer) and limits the sum with MINIi or
// MAXi, whose I constant is 2^23 plus the largest value. The PS2's adder keeps
// one bit below the sum's last, so it gives 2^23 for anything down to half
// below it. The host's round-toward-zero add gives the float below 2^23, and a
// low byte of 255 where the console has 0.
//
// Below vuClampMode 4 the recompilers use the host's adder. An ADD, SUB, MADD
// or MSUB whose result such a limit reads gets the guard bits
// (armEmitVuGuardMask) at every clamp mode. "Such a limit" is a MAXi or MINIi
// while I holds a word with exponent field 0x96, 2^23 up to 2^24.
//
// microVU and vu-aot both ask a Finder about each block at the end of its first
// pass, so the two compile a block alike.

#include "common/Pcsx2Defs.h"

#include <array>
#include <vector>

namespace VuPackedAdd
{
	struct Block
	{
		const u32* micro; // micro memory
		u32 memPairs;     // its size in instruction pairs, a power of two
		u32 startPair;
		u32 pairs;        // the block's length
		// A block of one pair that runs in a delay slot (microRegInfo::blockType):
		// what comes after it is not the next pair.
		bool inDelaySlot;
		// microRegInfo::packLimit as the block is entered: I holds a packing limit.
		bool packLimit;
		// One byte for every word of micro memory. Find sets the words past the
		// block its answers depend on, each when it first reads it after a Reset.
		// The same array for every Find between two Resets. May be null.
		u8* readMark;
	};

	class Finder
	{
	public:
		// Finds the block's adds that pack an integer; Adds() has their indices in
		// the block, in order, until the next Find. Returns packLimit for the
		// block's successors.
		//
		// A sum is followed past the block along B, BAL and the IBxx, on both
		// sides, up to the program's end or a JR. microVU compiles all of that
		// code into the same program as the block, so its words are in the
		// program's compare ranges.
		bool Find(const Block& block);
		const std::vector<u32>& Adds() const { return adds_; }

		// To be called when micro memory may have changed since the last Find, or
		// for another readMark.
		void Reset();

	private:
		// Lanes of the VF registers, four bits a register.
		struct Lanes
		{
			u64 bits[2] = {};

			static u32 Shift(u32 reg) { return (reg & 15) * 4; }
			u32 Get(u32 reg) const { return (bits[reg >> 4] >> Shift(reg)) & 0xf; }
			void Add(u32 reg, u32 mask) { bits[reg >> 4] |= u64{mask} << Shift(reg); }
			void Remove(u32 reg, u32 mask) { bits[reg >> 4] &= ~(u64{mask} << Shift(reg)); }
			void Add(const Lanes& o) { bits[0] |= o.bits[0], bits[1] |= o.bits[1]; }
			bool operator==(const Lanes&) const = default;
		};

		// How the VU comes to a pair, which decides where it goes on.
		enum Way : u32
		{
			Plain,
			Slot, // it is the delay slot of the branch in the pair before
			Last, // the program ends after it
			Ways,
		};

		// What the code from a pair on does.
		struct Node
		{
			u32 pair;
			Way way;
			u16 next[2]; // nodes_ index + 1 of where the VU goes on, 0 for none
			Lanes limited[2]; // the lanes a packing limit reads, without and with one in I now
			bool readsLimit = false; // a MAXi or MINIi reads the I there is now
		};

		u16 NodeAt(const Block& block, u32 pair, Way way);
		void Follow(const Block& block);
		void Solve(const Block& block);

		static constexpr u32 kMaxPairs = 2048;

		std::array<u16, kMaxPairs * Ways> at_ = {}; // nodes_ index + 1, 0 for none
		std::vector<Node> nodes_;
		std::vector<u32> adds_;
		u32 followed_ = 0;      // nodes_ whose next is known
		bool anyLimit_ = false; // a pair in nodes_ loads a packing limit
		bool solved_ = false;   // limited and readsLimit are right for all of nodes_
	};
} // namespace VuPackedAdd
