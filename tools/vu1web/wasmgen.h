// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once
#include "ctx.h"
#include "vuaot/VuAotPipe.h"
#include <map>
#include <memory>
#include <vector>

namespace gen
{
using Targets = std::map<u32, std::vector<u32>>; // where a JR or JALR was seen to go, by its address

struct Config
{
	bool flagHack = true;
	bool fast = false; // plain products and sums, without the PS2's last-bit rules
	u32 round = 3; // of those, FPRoundMode: nearest, down, up or chop
	u32 ctx = 0, mem = 0; // addresses in the shared memory
	u32 explore = 6000; // blocks to look at, before the equal ones become one
	u32 maxNodes = 1500;
	u32 maxBytes = 90000; // of one function: the optimizing compiler takes no more than 100000
	u32 recip = 0; // EeFpuModel::Kept::g_recip
	bool stopAtD = false, stopAtT = false; // of a pair with such a bit: a block with one is left to the caller
	const Targets* targets = nullptr;
	u32 sharedPages = 0; // the maximum of a shared memory, or 0 for one of our own
};

enum DivStep : u8
{
	kDivAtOnce = 1, // the flags go to every instance before the pair
	kDivAll = 2, // and replace them
	kDivInStall = 4, // they land later in this block
	kDivLand = 8, // they land in the instances whose bit (16 << k) is clear
};

struct Node
{
	u32 pc = 0;
	bool stickySet = false, endStickySet = false;
	vuaot::PipeState entry;
	vuaot::BlockResult br;
	bool fallback = false;
	std::vector<u8> div; // per pair, what the divider's flags do there: DivStep
	u32 drain = 0; // an E bit waits for Q and P
	u32 takenCycles = 0, fallCycles = 0; // of the block that follows, as entered from here
	u8 sOrder[4] = {0, 1, 2, 3}, mOrder[4] = {0, 1, 2, 3}, cOrder[4] = {0, 1, 2, 3};
	u8 remap = 0, qLane = 0, pLane = 0;
	int taken = -1, fall = -1;
	int takenPiece = -1, fallPiece = -1; // where the program is split: the function, << 16, and the door the block is entered at
	struct Jump
	{
		u32 pc;
		int to;
		u32 cycles;
		int piece = -1;
	};
	int link = -1; // of a BAL in the delay slot of a branch that was taken
	bool delayed = false; // the pair before was a branch: only its block leads here
	std::vector<Jump> jumps; // the known targets of a JR or JALR
	std::vector<int> over; // successors it reaches over the switch at the top
};

struct NodeEnd // what the driver needs of a node once the code is made
{
	u32 pc;
	bool stickySet, endStickySet, fallback;
	vuaot::PipeState entry, end;
	u32 jumpPC; // of the JR or JALR it ends in, or ~0
};

struct Result
{
	std::vector<u8> wasm;
	std::vector<s32> numbers; // addresses and immediates the code reads from here: programs that differ only in them get the same code
	std::vector<NodeEnd> nodes;
	std::vector<u8> readMask; // one byte per micro memory word
	u32 explored = 0, pieces = 1, largest = 0, pairs = 0, fmacs = 0, loops = 0, irreducible = 0;
};

Result Translate(const u8* micro, u32 pc, const vuaot::PipeState& entry, bool stickySet, const Config& cfg);
} // namespace gen
