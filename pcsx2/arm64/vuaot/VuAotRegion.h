// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

// vu-aot regions. A region replaces microVU's per-block framing for a set of
// microVU blocks (graph nodes) that link to each other, so state can stay in host
// registers across their links.
//
// When microVU starts compiling a block, the region hook (VuAotMvuTrace.h) asks
// this tier to take it. The tier follows microVU's compile order (depth first,
// not-taken before taken) and collects every block that the lowering supports and
// that ends in a branch, a conditional branch, a JR/JALR or a program end (an E bit,
// alone or on B/BAL). Those are the region's nodes, each registered in microVU's block
// manager under its own key, as microVU would have. Everything else the walk reaches
// is an exit: a block that ends another way, needs a check at run time (T/D/M bits, a
// branch in a delay slot), or is already compiled.
//
// Each variable has one home for the whole region (HomeMap): the busiest VF/ACC
// registers in NEON registers, the busiest VI and flag words in general registers,
// the rest in microVU's boundary locations. The cycle counter and the VU1 memory
// base sit in registers too. Links are direct branches.
//
// Every boundary keeps microVU's contract, so microVU can take over at any of them:
// the node's entry stub (its hostEntry) loads the homes from microVU's boundary
// locations. A link to an exit stores them and goes to microVU's block for that exit.
// Where the region tests the cycle budget (its entries and loop heads), a shortfall goes
// to microVU's own code for the same block, which makes the break.

#include "VuAotLower.h"
#include "VuAotMvuTrace.h"

#include <cstdio>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace vuaot
{
	class RegionTier
	{
	public:
		RegionTier(u32 vuIndex, const u8* micro)
			: vu_(vuIndex)
			, micro_(micro)
		{
		}

		// The region hook: true when a region rooted at `block` was emitted.
		bool OnCompile(const MvuBlockTrace& block, const MvuEmitEnv& env, std::string* why);

		// Drops the first-pass port and its per-slot history (about 240 KB). The live
		// tier calls it when a compile session ends, so the long-lived tier holds no
		// analysis state between sessions.
		void ResetAnalyzer() { an_.reset(); }

		u32 Compiles() const { return compiles_; }
		u32 Regions() const { return regions_; }
		u32 Nodes() const { return nodes_; }
		u32 Exits() const { return exits_; }
		u64 Bytes() const { return bytes_; }
		// Variant merging: nodes that share another node's code (their own entry stub and bail
		// record only), and the code classes that have more than one node.
		u32 Merged() const { return merged_; }
		u32 WMemHomes() const { return wMemHomes_; } // vector homes whose w lane stayed in memory (HomeMap::wMem), per map
		u32 MergeClasses() const { return mergeClasses_; }
		// Sticky STATUS accumulation: regions that use it, regions that could have but
		// whose status chains the lowering cannot carry (FSSET kills), and the status
		// updates accumulated instead of packed.
		u32 AccRegions() const { return accRegions_; }
		u32 AccNonLinear() const { return accNonLinear_; }
		u32 AccAccumulated() const { return accAccumulated_; }
		// Regions with candidates where the accumulators would cost more than they save.
		u32 AccUnprofitable() const { return accUnprofitable_; }
		// Regions that dropped the sticky byte (dropSticky), and those that kept it
		// because one of their own nodes reads it.
		u32 StickyDropped() const { return stickyDropped_; }
		u32 StickyReaderImages() const { return stickyReaderImages_; }
		// Status readers (FSAND/FSEQ/FSOR) in the regions' code, and those whose mask
		// selects a sticky bit (bits 6-11).
		u32 StatusReaders() const { return statusReaders_; }
		u32 StickyReaders() const { return stickyReaders_; }
		// ... of which read the sticky I / D bits (STATUS bits 10-11), the ones a divide sets.
		u32 StickyDivReaders() const { return stickyDivReaders_; }
		// Hand-off points (a link into a loop head, whose bail runs microVU's block) and the
		// ring instances (of twelve) they leave out, summed.
		u32 HandoffEdges() const { return handoffEdges_; }
		u32 HandoffRingsDead() const { return handoffRingsDead_; }
		const std::map<std::string, u32>& Declined() const { return declined_; }

		// Build only the first `maxRegions` regions (bisecting); -1 = all.
		s32 maxRegions = -1;
		// Print each region's nodes, homes and code.
		bool dump = false;
		// Homes: 0 = every variable in microVU's boundary location (links
		// only); otherwise at most this many NEON homes.
		s32 maxVHomes = 14;
		s32 maxGHomes = 6;
		// List-schedule node bodies for in-order cores.
		bool schedule = true;
		// Each loop keeps its own homes (live ranges split at loop boundaries).
		bool splitHomes = true;
		// A vector home whose w lane the region never writes keeps that lane in
		// microVU's location (HomeMap::wMem).
		bool wMemHomes = true;
		// Sticky STATUS accumulation (LowerEnv::stickyAcc) in regions that have
		// status updates it can take. Costs two vector homes and one general home.
		bool stickyAcc = true;
		// ... even where the static estimate says they would not pay (tests, A/B).
		bool accAlways = false;
		// Flag-ring instances at a hand-off to microVU (a bail at a loop head):
		// only the instances microVU's code for the block can still see are
		// handed over exactly. Off: all twelve.
		bool handoffLiveness = true;
		// A region none of whose nodes reads a sticky STATUS bit (FSAND/FSEQ/FSOR with a mask
		// that selects bits 6-11) drops the sticky byte from its STATUS updates, whatever the
		// flag hack (BuildOptions::dropSticky), and a divide's flags drop the sticky I / D bits.
		// A caller that knows of a reader outside the region turns this off.
		// The STATUS a program leaves can then differ from microVU's in bits 6-7 (the sticky zero
		// and sign bits) and 10-11 (the sticky invalid and divide-by-zero bits). The live tier
		// switches this off for the rest of the session when a program does read them (the
		// tripwire, microVU_VuAot-arm64.inl).
		bool dropSticky = true;
		int dropStickyMutation = 0; // test only: LowerEnv::dropStickyMutation
		// Test only: break the hand-off rule (handoffLiveness) on purpose, to show the tests notice.
		enum class HandoffMutation : u8
		{
			None,
			IgnoreReads, // an instance the block reads counts as dead if the block also writes it
			AllDead,     // every ring instance is dead at a hand-off
		};
		HandoffMutation handoffMutation = HandoffMutation::None;
		// Variant merging. microVU compiles a block once per pipeline state it is entered with,
		// and the region keeps every variant as a node of its own (registered in microVU's block
		// manager where and when microVU would register it, with its own entry). Variants with the
		// same IR, the same cycle count and successors that are themselves the same emit no body of
		// their own: the entry stub runs the body of the first node of the class. Loop heads
		// (budget checkpoints) and JR/JALR blocks with run-time targets never share, because their
		// code names their own microVU block (a budget bail resumes microVU's code for that block;
		// the jump tail uses its jump cache).
		bool merge = true;
		// Test only: merge on the IR alone, ignoring where the links go (wrong on purpose, to
		// show the tests notice).
		bool mergeIgnoreLinksMutation = false;
		// Recorded JR/JALR targets: block start PC of the jump -> target PCs
		// seen at run time. A region dispatches these directly; any other
		// target goes through microVU's jump cache.
		std::map<u32, std::vector<u32>> jumpTargets;

		// Analysis only: count each node's executions and keep its code split
		// by the IR operation that emitted it; PrintProfile() writes both.
		bool profile = false;
		void PrintProfile(FILE* out) const;

	private:
		struct ProfSeg
		{
			const u8* start;
			const u8* end;
			std::string tag; // IR op name, "head", "tail"
		};
		struct ProfNode
		{
			u32 pc = 0;
			std::unique_ptr<u64> count;
			std::vector<ProfSeg> segs;
		};
		std::vector<ProfNode> prof_;
		u32 vu_;
		const u8* micro_;
		std::unique_ptr<PipeAnalyzer> an_;
		u32 compiles_ = 0, regions_ = 0, nodes_ = 0, exits_ = 0;
		u32 accRegions_ = 0, accNonLinear_ = 0, accAccumulated_ = 0, accUnprofitable_ = 0;
		u32 handoffEdges_ = 0, handoffRingsDead_ = 0;
		u32 statusReaders_ = 0, stickyReaders_ = 0, stickyDivReaders_ = 0;
		u32 stickyDropped_ = 0, stickyReaderImages_ = 0;

	public:
		// Whether a micro image (VU `vu`'s, 4 or 16 KB) has a sticky STATUS reader. The live
		// tier runs it on the image a program is created from.
		static bool MicroReadsSticky(const u8* micro, u32 vu);

	private:
		u64 bytes_ = 0;
		u32 merged_ = 0, mergeClasses_ = 0;
		u32 wMemHomes_ = 0;
		std::map<std::string, u32> declined_;

		friend class RegionBuilder;
		bool Decline(const std::string& why, std::string* out);
	};
} // namespace vuaot
