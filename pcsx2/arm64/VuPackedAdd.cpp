// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "arm64/VuPackedAdd.h"

#include "arm64/vuaot/VuAotDecode.h"

#include "common/Assertions.h"

#include <algorithm>

using namespace vuaot;

namespace
{
	constexpr u32 kIBit = 1u << 31, kEBit = 1u << 30; // of the upper word

	bool IsPackLimit(u32 word) { return ((word >> 23) & 0xff) == 0x96; }
	bool LoadsPackLimit(u32 upper, u32 lower) { return (upper & kIBit) && IsPackLimit(lower); }
	bool IsLimitOp(const UpperInst& u) { return u.op == UOp::MAXi || u.op == UOp::MINIi; }

	bool HasBranch(u32 upper, u32 lower)
	{
		// (the branches are among the lower ops with 01 in the top bits)
		return !(upper & kIBit) && (lower >> 30) == 1 && DecodeLowerRef(lower).isBranch();
	}

	bool IsSum(const UpperInst& u)
	{
		return !u.isAcc && (u.kind == FmacKind::Add || u.kind == FmacKind::Sub || u.kind == FmacKind::Madd || u.kind == FmacKind::Msub);
	}

	// The VF register an upper op writes, 0 for none.
	u32 UpperDest(const UpperInst& u)
	{
		switch (u.cls)
		{
			case UClass::FmacA:
			case UClass::FmacC:
			case UClass::FmacD:
			case UClass::Opmsub:
				return u.isAcc ? 0 : u.fd;
			case UClass::Fmac2:
				return u.ft;
			default:
				return 0;
		}
	}

	u32 LowerDest(const LowerInst& l)
	{
		switch (l.op)
		{
			case LOp::LQ:
			case LOp::LQI:
			case LOp::LQD:
			case LOp::MOVE:
			case LOp::MR32:
			case LOp::MFIR:
			case LOp::MFP:
			case LOp::RGET:
			case LOp::RNEXT:
				return l.ft;
			default:
				return 0;
		}
	}
} // namespace

void VuPackedAdd::Finder::Reset()
{
	for (const Node& n : nodes_)
		at_[n.pair * Ways + n.way] = 0;
	nodes_.clear();
	followed_ = 0;
	anyLimit_ = false;
	solved_ = false;
}

u16 VuPackedAdd::Finder::NodeAt(const Block& b, u32 pair, Way way)
{
	pair &= b.memPairs - 1;
	u16& at = at_[pair * Ways + way];
	if (!at)
	{
		nodes_.push_back({pair, way, {0, 0}});
		at = static_cast<u16>(nodes_.size());
		solved_ = false;
	}
	return at;
}

// Finds all the code the nodes lead to. Most programs load no packing limit,
// and for them this is all there is to do, so it looks at the I, E and branch
// bits alone. (It may go on past an op the VU does not have; Solve stops there.)
void VuPackedAdd::Finder::Follow(const Block& b)
{
	for (; followed_ < nodes_.size(); followed_++)
	{
		const u32 pair = nodes_[followed_].pair;
		const Way way = nodes_[followed_].way;
		const u32 lower = b.micro[pair * 2], upper = b.micro[pair * 2 + 1];
		if (b.readMark)
			b.readMark[pair * 2] = b.readMark[pair * 2 + 1] = 1;
		anyLimit_ |= LoadsPackLimit(upper, lower);
		u16 next[2] = {};
		if (way == Plain)
		{
			next[0] = NodeAt(b, pair + 1, (upper & kEBit) ? Last : HasBranch(upper, lower) ? Slot : Plain);
		}
		else if (way == Slot && !HasBranch(upper, lower))
		{
			// (where a branch in a delay slot leads is known only at run time,
			// and so is a JR's target)
			const LowerInst branch = DecodeLower(b.micro[((pair - 1) & (b.memPairs - 1)) * 2]);
			const Way then = (upper & kEBit) ? Last : Plain;
			if (!branch.isJump())
				next[0] = NodeAt(b, pair + static_cast<u32>(branch.imm11), then);
			if (branch.isCondBranch())
				next[1] = NodeAt(b, pair + 1, then);
		}
		std::copy_n(next, 2, nodes_[followed_].next);
	}
}

// Liveness, backwards over the nodes until nothing changes.
void VuPackedAdd::Finder::Solve(const Block& b)
{
	for (bool changed = !solved_; changed;)
	{
		changed = false;
		for (size_t i = nodes_.size(); i-- > 0;)
		{
			Node& n = nodes_[i];
			const UpperInst& u = DecodeUpperRef(b.micro[n.pair * 2 + 1]);
			if (u.cls == UClass::Bad)
				continue;
			const u32 lower = b.micro[n.pair * 2];
			Lanes after[2];
			bool readAfter = false;
			for (const u16 k : n.next)
			{
				if (!k)
					continue;
				after[0].Add(nodes_[k - 1].limited[0]);
				after[1].Add(nodes_[k - 1].limited[1]);
				readAfter |= nodes_[k - 1].readsLimit;
			}
			if (u.iBit)
			{
				after[0] = after[1] = after[IsPackLimit(lower)];
				readAfter = false;
			}
			for (Lanes& l : after)
			{
				if (!u.iBit)
				{
					const LowerInst& low = DecodeLowerRef(lower);
					l.Remove(LowerDest(low), low.mask);
				}
				l.Remove(UpperDest(u), u.mask);
			}
			if (IsLimitOp(u) && u.mask)
			{
				after[1].Add(u.fs, u.mask);
				readAfter = true;
			}
			if (!(after[0] == n.limited[0]) || !(after[1] == n.limited[1]) || readAfter != n.readsLimit)
			{
				n.limited[0] = after[0];
				n.limited[1] = after[1];
				n.readsLimit = readAfter;
				changed = true;
			}
		}
	}
	solved_ = true;
}

bool VuPackedAdd::Finder::Find(const Block& b)
{
	pxAssert(b.memPairs <= kMaxPairs);
	adds_.clear();
	const auto word = [&](u32 i, u32 half) { return b.micro[((b.startPair + i) & (b.memPairs - 1)) * 2 + half]; };

	// The I words alone: whether I holds a packing limit anywhere in the block,
	// and whether it does at the end.
	bool inBlock = b.packLimit, atEnd = b.packLimit;
	for (u32 i = 0; i < b.pairs; i++)
	{
		if (word(i, 1) & kIBit)
		{
			atEnd = IsPackLimit(word(i, 0));
			inBlock |= atEnd;
		}
	}

	// The code after the block.
	const u16* next = nullptr;
	const u32 last = b.pairs - 1;
	if (!b.inDelaySlot && DecodeUpperRef(word(last, 1)).cls != UClass::Bad)
	{
		Way way = Plain;
		if (last > 0)
			way = (word(last - 1, 1) & kEBit) ? Last : HasBranch(word(last - 1, 1), word(last - 1, 0)) ? Slot : Plain;
		const u16 at = NodeAt(b, b.startPair + last, way);
		Follow(b);
		next = nodes_[at - 1].next;
	}
	if (!inBlock && !anyLimit_)
		return false;
	Solve(b);
	Lanes limitedAfter;
	bool readAfter = false;
	for (u32 k = 0; next && k < 2; k++)
	{
		if (!next[k])
			continue;
		limitedAfter.Add(nodes_[next[k] - 1].limited[atEnd]);
		readAfter |= nodes_[next[k] - 1].readsLimit;
	}
	if (!inBlock && limitedAfter == Lanes{})
		return false;

	// The sum each lane holds: 1 + its index in the block, or 0.
	u16 sum[32][4] = {};
	const auto setLanes = [&](u32 reg, u32 mask, u16 value) {
		for (u32 l = 0; l < 4; l++)
			if (mask & (8u >> l))
				sum[reg][l] = value;
	};
	const auto limited = [&](u32 reg, u32 mask) {
		for (u32 l = 0; l < 4; l++)
			if ((mask & (8u >> l)) && sum[reg][l])
				adds_.push_back(sum[reg][l] - 1u);
	};
	bool packLimit = b.packLimit;
	for (u32 i = 0; i < b.pairs; i++)
	{
		const UpperInst& u = DecodeUpperRef(word(i, 1));
		if (packLimit && IsLimitOp(u))
			limited(u.fs, u.mask);
		// Where both halves write a register the upper one's lanes stay.
		if (!u.iBit)
		{
			const LowerInst& l = DecodeLowerRef(word(i, 0));
			setLanes(LowerDest(l), l.mask, 0);
		}
		else
			packLimit = IsPackLimit(word(i, 0));
		if (const u32 reg = UpperDest(u))
			setLanes(reg, u.mask, IsSum(u) ? static_cast<u16>(i + 1) : 0);
	}
	for (u32 reg = 1; reg < 32; reg++)
		limited(reg, limitedAfter.Get(reg));
	std::sort(adds_.begin(), adds_.end());
	adds_.erase(std::unique(adds_.begin(), adds_.end()), adds_.end());

	// The successors are compiled apart for a packing limit in I only where one
	// of them reads it.
	return atEnd && readAfter;
}
