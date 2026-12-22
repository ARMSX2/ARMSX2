// SPDX-FileCopyrightText: 2026 yaps2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// The vu-aot headers name things (Ft, Fs, X, Y ...) microVU's headers define as
// macros, so they come first.
#include "vuaot/VuAotBackground.h"
#include "vuaot/VuAotLive.h"
#include "vuaot/VuAotRegion.h"

#include "microVU-arm64.h"
#include "arm64/RecCrashReport-arm64.h"

#include "microVU_ProgCache-arm64.h"
#include "arm64/iCore-arm64.h"
#include "vtlb.h"
#include "common/AlignedMalloc.h"
#include "common/FileSystem.h"
#include "common/Path.h"
#include "common/Perf.h"
#include "common/StringUtil.h"
#include "SaveState.h"
#include "VU1Trace.h"
#include "vu_capture.h"

// Program-cache telemetry. Uncomment and rebuild to enable; off in
// shipped builds. Same pattern as mVUlogProg / mVUprofileProg in microVU.h.
//#define mVUcacheTrace

#include <atomic>
#include <bit>
#include <cfloat>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#ifdef mVUcacheTrace
#include <algorithm>
#include <limits>
#include <utility>
#include <vector>
#endif

#include "fmt/format.h"

//------------------------------------------------------------------
// Micro VU - Globals
//------------------------------------------------------------------

alignas(16) microVU microVU0;
alignas(16) microVU microVU1;

// See iR5900-arm64.h. Written on the EE thread only: every VU0 path that arms
// or disarms it runs there.
u32 mVU0ParkedSpin = 0;

//------------------------------------------------------------------
// Micro VU - Program-cache range overlap helper
//
// Returns true iff any compiled range in `prog->ranges` overlaps the byte
// interval [addr, addr+size). Used by both the cache-trace telemetry path
// (mVUCacheTraceObserveClear) and the range-aware mVUclear fast path.
//------------------------------------------------------------------

static __fi bool mVUProgRangesOverlap(const microProgram* prog, u32 addr, u32 size)
{
	// Conservative on unknown coverage: a program with no recorded ranges
	// must never be able to dodge invalidation. (In practice unreachable —
	// programs are only quick-cached after their first compile records a
	// range, and hydration restores ranges — but the failure mode of a
	// wrong answer here is a stale block executing silently.)
	if (!prog || !prog->ranges || prog->ranges->empty())
		return true;
	const s32 lo = static_cast<s32>(addr);
	const s32 hi = static_cast<s32>(addr + size);
	for (const auto& r : *prog->ranges)
	{
		if (r.start < hi && r.end > lo)
			return true;
	}
	return false;
}

//------------------------------------------------------------------
// Micro VU - Program-cache instrumentation (mVUcacheTrace)
//
// Enabled by uncommenting `#define mVUcacheTrace` near the top of this file.
// Tracks program-creation/clear/reset counts, deque-walk lengths, and per-VU
// dup histograms via mVUrangesHash — same machinery as x86 mVUprintUniqueRatio.
// Dumped on mVUreset and mVUclose; per-window counters reset after each dump,
// lifetime counters (resets, programs_created) persist. When the define is
// commented out (the default), every helper and call site below compiles to
// nothing.
//------------------------------------------------------------------

#ifdef mVUcacheTrace
u64 mVUrangesHash(microVU& mVU, microProgram& prog);

namespace
{
	struct mVUCacheTrace
	{
		u64 programs_created       = 0;
		u64 reset_calls            = 0;
		u64 clear_calls            = 0;
		u64 clear_real             = 0;
		u64 clear_quick_nuked      = 0;
		u64 clear_quick_would_keep = 0;
		u64 search_walks           = 0;
		u64 search_walk_total      = 0;
		u64 search_walk_max        = 0;
		u64 search_walk_min        = std::numeric_limits<u64>::max();
		u64 search_matches         = 0;
		u64 search_match_pos_total = 0;
	};

	alignas(64) mVUCacheTrace g_mVUCacheTrace[2];

	__fi void mVUCacheTraceObserveWalk(u32 vuIdx, u64 iterations, bool matched, u64 matchPos)
	{
		auto& t = g_mVUCacheTrace[vuIdx & 1];
		++t.search_walks;
		t.search_walk_total += iterations;
		if (iterations > t.search_walk_max)
			t.search_walk_max = iterations;
		if (iterations < t.search_walk_min)
			t.search_walk_min = iterations;
		if (matched)
		{
			++t.search_matches;
			t.search_match_pos_total += matchPos;
		}
	}

	void mVUCacheTraceObserveClear(microVU& mVU, u32 addr, u32 size, bool wasRealClear)
	{
		auto& t = g_mVUCacheTrace[mVU.index & 1];
		++t.clear_calls;
		if (!wasRealClear)
			return;
		++t.clear_real;
		for (u32 i = 0; i < (mVU.progSize / 2); i++)
		{
			const microProgram* p = mVU.prog.quick[i].prog;
			if (!p)
				continue;
			++t.clear_quick_nuked;
			if (!mVUProgRangesOverlap(p, addr, size))
				++t.clear_quick_would_keep;
		}
	}

	void mVUCacheTraceDump(microVU& mVU, const char* tag)
	{
		auto& t = g_mVUCacheTrace[mVU.index & 1];
		u32 dequeSlots = 0;
		u32 dequeProgs = 0;
		u32 maxBucket  = 0;
		for (u32 i = 0; i < (mVU.progSize / 2); i++)
		{
			const microProgramList* list = mVU.prog.prog[i];
			if (!list || list->empty())
				continue;
			++dequeSlots;
			const u32 sz = static_cast<u32>(list->size());
			dequeProgs += sz;
			if (sz > maxBucket)
				maxBucket = sz;
		}
		const u64 walkAvg  = t.search_walks   ? (t.search_walk_total      / t.search_walks)   : 0;
		const u64 matchAvg = t.search_matches ? (t.search_match_pos_total / t.search_matches) : 0;
		const u64 walkMin  = (t.search_walk_min == std::numeric_limits<u64>::max()) ? 0 : t.search_walk_min;
		const ConsoleColors color = mVU.index ? Color_Orange : Color_Magenta;
		DevCon.WriteLn(color,
			"mVU%u trace [%s]: created=%llu resets=%llu clears=%llu (real=%llu nuked=%llu wouldKeep=%llu) "
			"walks=%llu walkLen(min/avg/max)=%llu/%llu/%llu matches=%llu matchPosAvg=%llu "
			"liveSlots=%u liveProgs=%u maxBucket=%u",
			mVU.index, tag,
			(unsigned long long)t.programs_created,
			(unsigned long long)t.reset_calls,
			(unsigned long long)t.clear_calls,
			(unsigned long long)t.clear_real,
			(unsigned long long)t.clear_quick_nuked,
			(unsigned long long)t.clear_quick_would_keep,
			(unsigned long long)t.search_walks,
			(unsigned long long)walkMin,
			(unsigned long long)walkAvg,
			(unsigned long long)t.search_walk_max,
			(unsigned long long)t.search_matches,
			(unsigned long long)matchAvg,
			dequeSlots, dequeProgs, maxBucket);

		std::vector<u64> v;
		v.reserve(dequeProgs);
		for (u32 pc = 0; pc < (mVU.progSize / 2); pc++)
		{
			microProgramList* list = mVU.prog.prog[pc];
			if (!list)
				continue;
			for (auto it = list->begin(); it != list->end(); ++it)
				v.push_back(mVUrangesHash(mVU, *it[0]));
		}
		const u32 total = static_cast<u32>(v.size());
		std::sort(v.begin(), v.end());
		v.erase(std::unique(v.begin(), v.end()), v.end());
		if (total)
		{
			DevCon.WriteLn(color,
				"mVU%u trace [%s]: dup ratio %u unique / %u total [%3.1f%% dup]",
				mVU.index, tag,
				static_cast<u32>(v.size()), total,
				100.0 - (double)v.size() / (double)total * 100.0);
		}
	}

	void mVUCacheTraceResetWindow(u32 vuIdx)
	{
		auto& t = g_mVUCacheTrace[vuIdx & 1];
		const u64 keep_resets  = t.reset_calls;
		const u64 keep_created = t.programs_created;
		t = mVUCacheTrace{};
		t.reset_calls      = keep_resets;
		t.programs_created = keep_created;
	}
}
#endif // mVUcacheTrace

//------------------------------------------------------------------
// Micro VU - Content-hash plumbing (xxhash3-128 program identity)
//
// Builds two hashes:
//
//   mVU.optionsSentinel     — 128-bit hash of every codegen-affecting build-time
//                             constexpr (doRegAlloc / noFlagOpts / doSFlagInsts
//                             / doMFlagInsts / doCFlagInsts / doBranchInDelaySlot
//                             / doConstProp / doJumpCaching / doJumpAsSameProgram
//                             / doDBitHandling / doWholeProgCompare) plus the
//                             runtime knobs the arm64 emitter branches on (VU0/1
//                             clamp modes, FPCR bitmasks, vuFlagHack, EECycleRate
//                             / EECycleSkip, IbitHack, VUSyncHack /
//                             FullVU0SyncHack, VuAddSubHack, VUOverflowHack).
//                             Rebuilt at init and reset.
//
//   prog.contentHash        — 128-bit hash of (kMvuCompilerAbiVersion |
//                             optionsSentinel | VU index | whole microMem image
//                             as cached on prog.data). Computed by mVUcacheProg
//                             after data is filled. This is the cross-process
//                             identity used as the on-disk cache key and the
//                             in-process contentMap key.
//
// contentHash is only *populated* here — it is not yet wired into the search
// fast path, because under doWholeProgCompare=false (the default) the bytes
// outside the recorded ranges are stale and short-circuiting on the whole-image
// hash would over-restrict matches. The contentMap consumes the hash with
// whole-image semantics.
//------------------------------------------------------------------

void mVUbuildOptionsSentinel(microVU& mVU)
{
	// 64-byte fixed-layout snapshot. Order is load-bearing for stability across
	// rebuilds: changing it bumps the ABI version (kMvuCompilerAbiVersion).
	struct alignas(8) Snapshot
	{
		u32 abiVersion;
		u32 vuIndex; // 0/1 — guards against accidentally sharing sentinels across VUs

		// Build-time constexprs (microVU_Misc.h). One byte each, packed.
		u8  doRegAlloc_;
		u8  noFlagOpts_;
		u8  doSFlagInsts_;
		u8  doMFlagInsts_;
		u8  doCFlagInsts_;
		u8  doBranchInDelaySlot_;
		u8  doConstProp_;
		u8  doJumpCaching_;
		u8  doJumpAsSameProgram_;
		u8  doDBitHandling_;
		u8  doWholeProgCompare_;
		u8  pad0;

		// Clamp modes (Cpu.Recompiler.vu{0,1}{Overflow,ExtraOverflow,SignOverflow,ExactMode}).
		u8  vu0Overflow;
		u8  vu0ExtraOverflow;
		u8  vu0SignOverflow;
		u8  vu0ExactMode;
		u8  vu1Overflow;
		u8  vu1ExtraOverflow;
		u8  vu1SignOverflow;
		u8  vu1ExactMode;

		// Speedhacks / Gamefixes that gate emit shape.
		u8  vuFlagHack;
		s8  EECycleRate;
		u8  EECycleSkip;
		u8  IbitHack;
		u8  VUSyncHack;
		u8  FullVU0SyncHack;
		u8  VuAddSubHack;
		u8  VUOverflowHack;

		// FPCR bitmasks. mVU emits MSR FPCR loads that pick between EE / VU0 /
		// VU1 FPCRs based on the configured rounding/flush bits.
		u32 fpuFpcr;
		u32 vu0Fpcr;
		u32 vu1Fpcr;
		// mVUPersist emit-time recording (the persisted-JIT program cache).
		// Recording changes emitted code forms (fixed-shape MOVZ/MOVK runs for recorded addresses), so a
		// recording-enabled cache must never be matched against a recording-
		// disabled run. This field reclaims a zeroed reserved byte, so the
		// recording-OFF sentinel is bit-identical to the pre-recording one.
		u8  progCacheRecording;
		// THREAD_VU1, not Speedhacks.vuThread, which is only half of it: the
		// emitters pick a program end's interrupt raise, a D-bit check's FBRST
		// address and VU0's VU1-register sync off the composite.
		u8  threadVU1;
		// XgKickHack, which swaps a VI store for a whole cycle-by-cycle
		// XGKICK sync at each kick and at every program end.
		u8  xgKickHack;
		// VU0 only: the vu-aot tripwire's hook in VU0's register-window access
		// (mVUaddrFix). 0 when the tier is not wanted.
		u8  vu0WindowHook;
		// Reserved tail so adding a future option byte doesn't shift downstream
		// fields. Reclaim bytes with 0 == "feature off / old behavior" so the
		// off-state sentinel stays bit-identical (no wholesale eviction for
		// users who never enable the feature); a reclaimed byte whose zero
		// state is NOT emission-identical needs a kMvuCompilerAbiVersion bump
		// in the same commit.
		u8  reserved[8];
	};
	static_assert(sizeof(Snapshot) == 64, "options sentinel layout drifted — bump kMvuCompilerAbiVersion");

	Snapshot s = {};
	s.abiVersion = kMvuCompilerAbiVersion;
	s.vuIndex    = mVU.index;

	s.doRegAlloc_           = doRegAlloc           ? 1 : 0;
	s.noFlagOpts_           = noFlagOpts           ? 1 : 0;
	s.doSFlagInsts_         = doSFlagInsts         ? 1 : 0;
	s.doMFlagInsts_         = doMFlagInsts         ? 1 : 0;
	s.doCFlagInsts_         = doCFlagInsts         ? 1 : 0;
	s.doBranchInDelaySlot_  = doBranchInDelaySlot  ? 1 : 0;
	s.doConstProp_          = doConstProp          ? 1 : 0;
	s.doJumpCaching_        = doJumpCaching        ? 1 : 0;
	s.doJumpAsSameProgram_  = doJumpAsSameProgram  ? 1 : 0;
	s.doDBitHandling_       = doDBitHandling       ? 1 : 0;
	s.doWholeProgCompare_   = doWholeProgCompare   ? 1 : 0;

	s.vu0Overflow      = EmuConfig.Cpu.Recompiler.vu0Overflow      ? 1 : 0;
	s.vu0ExtraOverflow = EmuConfig.Cpu.Recompiler.vu0ExtraOverflow ? 1 : 0;
	s.vu0SignOverflow  = EmuConfig.Cpu.Recompiler.vu0SignOverflow  ? 1 : 0;
	s.vu0ExactMode     = EmuConfig.Cpu.Recompiler.vu0ExactMode     ? 1 : 0;
	s.vu1Overflow      = EmuConfig.Cpu.Recompiler.vu1Overflow      ? 1 : 0;
	s.vu1ExtraOverflow = EmuConfig.Cpu.Recompiler.vu1ExtraOverflow ? 1 : 0;
	s.vu1SignOverflow  = EmuConfig.Cpu.Recompiler.vu1SignOverflow  ? 1 : 0;
	s.vu1ExactMode     = EmuConfig.Cpu.Recompiler.vu1ExactMode     ? 1 : 0;

	s.vuFlagHack      = EmuConfig.Speedhacks.vuFlagHack ? 1 : 0;
	// VU0 only. mVUtestCycles applies the EE nominal-rate adjustment for VU0
	// alone; baking the rate into VU1's sentinel would change every VU1 program
	// identity (and evict the on-disk VU1 cache) whenever the EE speedhack changes.
	s.EECycleRate     = (mVU.index == 0) ? static_cast<s8>(EECycleRate::GetEffective()) : 0;
	s.EECycleSkip     = static_cast<u8>(EmuConfig.Speedhacks.EECycleSkip);
	s.IbitHack        = EmuConfig.Gamefixes.IbitHack         ? 1 : 0;
	s.VUSyncHack      = EmuConfig.Gamefixes.VUSyncHack       ? 1 : 0;
	s.FullVU0SyncHack = EmuConfig.Gamefixes.FullVU0SyncHack  ? 1 : 0;
	s.VuAddSubHack    = EmuConfig.Gamefixes.VuAddSubHack     ? 1 : 0;
	s.VUOverflowHack  = EmuConfig.Gamefixes.VUOverflowHack   ? 1 : 0;

	s.fpuFpcr = EmuConfig.Cpu.FPUFPCR.bitmask;
	s.vu0Fpcr = EmuConfig.Cpu.VU0FPCR.bitmask;
	s.vu1Fpcr = EmuConfig.Cpu.VU1FPCR.bitmask;

	s.progCacheRecording = mVUPersist::IsRecordingEnabled() ? 1 : 0;
	s.threadVU1          = THREAD_VU1 ? 1 : 0;
	s.xgKickHack         = EmuConfig.Gamefixes.XgKickHack ? 1 : 0;
	s.vu0WindowHook      = (mVU.index == 0 && mVUvuAotVU0WindowHook()) ? 1 : 0;

	mVU.optionsSentinel      = XXH3_128bits(&s, sizeof(s));
	mVU.optionsSentinelValid = true;
}

XXH128_hash_t mVUcomputeProgramHash(microVU& mVU)
{
	if (!mVU.optionsSentinelValid)
		mVUbuildOptionsSentinel(mVU);

	// Streaming hash: ABI | sentinel | VU index | whole microMem snapshot.
	// Total input is 16 KB + ~28 B for VU1, 4 KB + ~28 B for VU0 — single shot
	// would force a temporary buffer; streaming lets us fold the prologue
	// without allocation.
	XXH3_state_t state;
	XXH3_128bits_reset(&state);

	const u32 abi = kMvuCompilerAbiVersion;
	XXH3_128bits_update(&state, &abi, sizeof(abi));
	XXH3_128bits_update(&state, &mVU.optionsSentinel, sizeof(mVU.optionsSentinel));

	const u8 idx = static_cast<u8>(mVU.index);
	XXH3_128bits_update(&state, &idx, sizeof(idx));

	XXH3_128bits_update(&state, mVU.regs().Micro, mVU.microMemSize);

	return XXH3_128bits_digest(&state);
}

//------------------------------------------------------------------
// Micro VU - contentMap helpers
//
// The contentMap is the single owner of every live microProgram. Per-startPC
// deques and quick slots are non-owning references whose lifetimes are bounded
// by mVUreset / explicit eviction. These helpers keep the map / refcount /
// deque invariants in one place so mVUsearchProg / mVUcreateProg don't open-
// code the bookkeeping.
//------------------------------------------------------------------

// Insert `prog` into the contentMap. Caller must have set `prog->contentHash`
// + `contentHashValid` already (mVUcreateProg does this immediately after
// computing the hash). Asserts the entry is unique: emplace on the unordered_map
// is a no-op if the hash already maps a program, which would silently drop the
// new prog while leaving the stale one in place.
static __fi void mVUcontentMapInsert(microVU& mVU, microProgram* prog)
{
	[[maybe_unused]] const bool inserted = mVU.mvuContentMap.emplace(prog->contentHash, prog).second;
	pxAssert(inserted);
}

// Push `prog` onto the front of `list` if not already present; bump refcount
// once per insertion. Idempotent — re-finding via contentMap shouldn't grow
// the deque past a single entry per program-per-PC.
static __fi void mVUdequePushUnique(microProgramList* list, microProgram* prog)
{
	for (microProgram* p : *list)
	{
		if (p == prog)
			return;
	}
	list->push_front(prog);
	++prog->refcount;
}

// Puts `prog` at the front of `list`, whether or not it is in it already.
static __fi void mVUdequeToFront(microProgramList* list, microProgram* prog)
{
	const auto it = std::find(list->begin(), list->end(), prog);
	if (it != list->end())
		list->erase(it);
	else
		++prog->refcount;
	list->push_front(prog);
}

//------------------------------------------------------------------
// Micro VU - Main Functions
//------------------------------------------------------------------

void mVUinit(microVU& mVU, uint vuIndex)
{
	std::memset(&mVU.prog, 0, sizeof(mVU.prog));

	mVU.index        =  vuIndex;
	mVU.cop2         =  0;
	mVU.place        =  0;
	mVU.placeMicro   =  nullptr;
	mVU.vuAotBails[0] = mVU.vuAotBails[1] = 0;
	mVU.compileRoot  =  0;
	mVU.compileDepth =  0;
	mVU.compileFallsThrough = false;
	mVU.chunk = {};
	// Untouched pages of the slot array cost nothing.
	if (vuIndex && !mVU.placeSlotStore)
		mVU.placeSlotStore.reset(new u64[mVUplaceSlotCapacity]);
	mVU.placeSlots     = mVU.placeSlotStore.get();
	mVU.placeSlotsUsed = 0;
	if (vuIndex && !mVU.chunkStore)
		mVU.chunkStore = std::make_unique<mVUChunkStoreData>();
	mVUchunkStoreClear(mVU);
	mVU.vuMemSize    = (mVU.index ? 0x4000 : 0x1000);
	mVU.microMemSize = (mVU.index ? 0x4000 : 0x1000);
	mVU.progSize     = (mVU.index ? 0x4000 : 0x1000) / 4;
	mVU.progMemMask  =  mVU.progSize-1;
	mVU.cache        = vuIndex ? SysMemory::GetVU1Rec() : SysMemory::GetVU0Rec();
	mVU.prog.x86end  = (vuIndex ? SysMemory::GetVU1RecEnd() : SysMemory::GetVU0RecEnd()) - (mVUcacheSafeZone * _1mb);

	// Nothing is generated in the region yet; the first mVUreset emits the
	// dispatchers. Pointers kept from a previous CPU thread session would aim
	// into code memory that was released and mapped again zero-filled at the
	// same address (Android ends the session with every game). mVUreset reads
	// a null startFunct as "this VU has no dispatcher".
	mVU.startFunct       = nullptr;
	mVU.startFunctResume = nullptr;
	mVU.startFunctXG     = nullptr;
	mVU.resumeEntry      = nullptr;
	mVU.resumeBlock      = nullptr;

	mVU.regAlloc.reset(new microRegAlloc(mVU.index));

	// Recording follows the config (UseVUProgramCache) and must be set before
	// the sentinel bakes the recording byte. At boot this runs before settings
	// load, so it typically latches off; the first mVUreset corrects it.
	// No-op under the test-manual override.
	mVUPersist::SyncRecordingFromConfig(EmuConfig.Cpu.Recompiler.UseVUProgramCache());

	// vu-aot live tier: whether it runs follows the config (VU1 only). Re-synced
	// at every reset, before the dispatchers are emitted.
	mVUvuAotSyncConfig(mVU);

	// Seed options sentinel from current config snapshot. Reset will rebuild it
	// in case the user toggled clamp / FPCR / speedhack settings since init.
	mVUbuildOptionsSentinel(mVU);

	// The on-disk program cache is not opened here: at boot this runs before
	// settings load, so it would be opened (or left closed) for the default
	// configuration. The first mVUreset opens it with the loaded settings;
	// every later reset re-checks them.
}

//------------------------------------------------------------------
// ARM64 Stub Dispatchers
//------------------------------------------------------------------

// Real dispatchers that enter/exit JIT blocks properly.
// Matches x86 mVUdispatcherAB pattern: save callee regs, call execute
// (returns block ptr), load VU state, jump to block, exit saves state
// and calls cleanup.

// Emit: ldr x9, [addr]; msr FPCR, x9 — switches FPCR to the value stored at
// `addr`. Called at dispatcher entry to force the VU's FPCR before JIT blocks
// run, and at exit to restore the EE's FPCR.
static void mVUemitLoadFPCR(const u64* addr)
{
	armAsm->Ldr(a64::x8, reinterpret_cast<u64>(addr)); // literal-pool load
	armAsm->Ldr(a64::x9, a64::MemOperand(a64::x8));
	armAsm->Msr(a64::FPCR, a64::x9);
}

// Mirrors x86 microVU_Execute.inl:mvuNeedsFPCRUpdate. The MTVU thread starts
// with a stale FPCR so we always reload there; otherwise reload is only
// needed when the configured EE/VU rounding modes differ.
static bool mvuNeedsFPCRUpdate(mV)
{
	if (isVU1 && THREAD_VU1)
		return true;

	return EmuConfig.Cpu.FPUFPCR.bitmask != (isVU0 ? EmuConfig.Cpu.VU0FPCR.bitmask : EmuConfig.Cpu.VU1FPCR.bitmask);
}

static void mVUdispatcherAB(mV)
{
	const auto emitCalleeSaveProlog = []() {
		// Save callee-saved GPRs and LR
		armAsm->Stp(a64::x29, a64::x30, a64::MemOperand(a64::sp, -16, a64::PreIndex));
		armAsm->Stp(a64::x19, a64::x20, a64::MemOperand(a64::sp, -16, a64::PreIndex));
		armAsm->Stp(a64::x21, a64::x22, a64::MemOperand(a64::sp, -16, a64::PreIndex));
		armAsm->Stp(a64::x23, a64::x24, a64::MemOperand(a64::sp, -16, a64::PreIndex));
		armAsm->Stp(a64::x25, a64::x26, a64::MemOperand(a64::sp, -16, a64::PreIndex));
		armAsm->Stp(a64::x27, a64::x28, a64::MemOperand(a64::sp, -16, a64::PreIndex));
		// Save callee-saved NEON (d8-d15)
		armAsm->Stp(a64::d8,  a64::d9,  a64::MemOperand(a64::sp, -16, a64::PreIndex));
		armAsm->Stp(a64::d10, a64::d11, a64::MemOperand(a64::sp, -16, a64::PreIndex));
		armAsm->Stp(a64::d12, a64::d13, a64::MemOperand(a64::sp, -16, a64::PreIndex));
		armAsm->Stp(a64::d14, a64::d15, a64::MemOperand(a64::sp, -16, a64::PreIndex));
	};

	mVU.startFunct = armStartBlock();

	emitCalleeSaveProlog();

	// Inline mVUlookupProg fast path: stash w0/w1 into callee-saved
	// w26/w27, BL the lookup-only wrapper (mVUlookupProg_VU0/1) which
	// does the cycle setup + lookup but not the slow path. If the
	// lookup returns nullptr, fall through to the full mVUexecuteVU0/1
	// BL with the original args restored from w26/w27. This adds one
	// BL on the rare miss path (the slow path re-runs the cycle setup
	// harmlessly) and keeps the hit-path callee body to just the
	// lookup; the BL count on the hit path is unchanged.
	//
	// Returns compiled block entry point in x0; x0 may be nullptr if
	// the slow path's compile failed (cbz exitLabel below catches it).
	armAsm->Mov(a64::w26, a64::w0);  // stash startPC
	armAsm->Mov(a64::w27, a64::w1);  // stash cycles

	armEmitCall(isVU1 ? (mVUvuAotEnabled() ? (void*)mVUlookupProgTier_VU1 : (void*)mVUlookupProg_VU1)
	                  : (void*)mVUlookupProg_VU0);

	a64::Label gotHostEntry;
	armAsm->Cbnz(a64::x0, &gotHostEntry);

	// Miss: restore args and run the full slow path.
	armAsm->Mov(a64::w0, a64::w26);
	armAsm->Mov(a64::w1, a64::w27);
	armEmitCall(isVU1 ? (void*)mVUexecuteVU1 : (void*)mVUexecuteVU0);

	armAsm->Bind(&gotHostEntry);
	// x0 holds the block pointer; we keep it there until the Br below.
	// FPCR setup, gprVUState pin, and the flag/PQ loads emit no calls and
	// don't touch x0, so it survives across them.
	//
	// NOTE (VE-04): no s8/s9 clamp-const parking here. The EE dispatcher's
	// convention (s8=+FLT_MAX / s9=-FLT_MAX for iCOP2/iFPU scalar clamps)
	// only serves code emitted into EE blocks; nothing emitted by the
	// microVU_*.inl universe reads s8/s9 (micro clamps go through the
	// x25-pinned mVUglob constants), so re-parking them per dispatch was
	// two dead literal loads. The EE's parked values are protected across
	// the dispatch by this stub's d8/d9 save/restore pairs, not by any
	// reload.

	// Pin gprVUState (x19) = &mVU.regs(). All subsequent regs() field accesses
	// (here in the dispatcher and in compiled blocks) use [gprVUState, #off]
	// instead of paying address-materialization tax. Address is constant
	// per-VU (= &vuRegs[mVU.index]), so we set this once per dispatch and
	// never re-pin. Survives armEmitCall (callee-saved).
	//
	// VE-03: all three pins come from the stub's literal pool (1 insn each)
	// instead of movz/movk chains (3 each) — this stub is regenerated per
	// process, so baking the addresses as data is safe.
	armAsm->Ldr(gprVUState, reinterpret_cast<u64>(&mVU.regs()));

	// Pin gprMVUFlag (x24) = &mVU.macFlag[0]. Reaches statFlag / macFlag /
	// clipFlag / neonCTemp / neonBackup via signed [+/-imm12] (see
	// microVU_Misc-arm64.h). Lets every flag-touching FMAC drop the 3-insn
	// abs-addr materialization down to a single ldr/str.
	armAsm->Ldr(gprMVUFlag, reinterpret_cast<u64>(&mVU.macFlag[0]));

	// Pin gprMVUglob (x25) = &mVUglob. Every clamp / FTOI / ITOF / EATAN /
	// SQRT et al. constant load goes via [gprMVUglob, #imm12] instead of
	// materializing the global's absolute address.
	armAsm->Ldr(gprMVUglob, reinterpret_cast<u64>(&mVUglob));

	// Pin gprVUMem (x29) = VU.Mem, the data memory every LQ/SQ/ILW/ISW
	// addresses, so a load or store with its byte index in hand is one
	// [x29, index] access. The prolog saved the caller's x29; C calls out of
	// a block preserve it (callee-saved).
	armAsm->Ldr(gprVUMem, mVUstateMem(offsetof(VURegs, Mem)));

	// Load VU-specific FPCR (round-toward-zero + FZ/DaZ) — only when needed.
	// PS2 VU float ops require this rounding mode; the gating skips the
	// reload when EE and VU FPCR configs already match (the default).
	if (mvuNeedsFPCRUpdate(mVU))
		mVUemitLoadFPCR(isVU0 ? &EmuConfig.Cpu.VU0FPCR.bitmask : &EmuConfig.Cpu.VU1FPCR.bitmask);

	// Load macro/clip flags from VU state into microVU shadow copies, and the
	// status flag instances into callee-saved GPRs. VE-03: the three micro_*
	// fields are consecutive alignas(16) u32[4] arrays (48 contiguous bytes),
	// and the mac/clip shadows are adjacent in `microVU` in the same order —
	// so the whole marshalling runs off one base add: a q-pair copy plus two
	// w-pair loads (was 2x Ldr/Str q + 4x Ldr w).
	static_assert(offsetof(VURegs, micro_clipflags) == offsetof(VURegs, micro_macflags) + 16,
		"flag marshalling loads mac+clip as one q-pair");
	static_assert(offsetof(VURegs, micro_statusflags) == offsetof(VURegs, micro_macflags) + 32,
		"flag marshalling loads status off the mac base");
	pxAssert(reinterpret_cast<const u8*>(&mVU.clipFlag[0]) ==
			 reinterpret_cast<const u8*>(&mVU.macFlag[0]) + 16);
	armAsm->Add(a64::x8, gprVUState, offsetof(VURegs, micro_macflags));
	armAsm->Ldp(a64::q0, a64::q1, a64::MemOperand(a64::x8));
	armAsm->Stp(a64::q0, a64::q1, a64::MemOperand(gprMVUFlag));
	armAsm->Ldp(gprF0, gprF1, a64::MemOperand(a64::x8, 32));
	armAsm->Ldp(gprF2, gprF3, a64::MemOperand(a64::x8, 40));

	// Load P/Q into qmmPQ: [0]=Q, [1]=pending_q, [2]=P, [3]=pending_p.
	// Zip1 packs lane 0 of two s-loads; the s-load zeroes lanes 1-3, so the
	// upper lanes end up zero for VU0 — matching x86's MOVSSZX-based pack
	// (nothing reads or stores lanes 2/3 on VU0; P is VU1-only).
	armAsm->Ldr(a64::s0, mVUstateMem(offsetof(VURegs, VI) + REG_Q * sizeof(REG_VI)));
	armAsm->Ldr(a64::s1, mVUstateMem(offsetof(VURegs, pending_q)));
	if (isVU1)
	{
		armAsm->Ldr(a64::s2, mVUstateMem(offsetof(VURegs, VI) + REG_P * sizeof(REG_VI)));
		armAsm->Ldr(a64::s3, mVUstateMem(offsetof(VURegs, pending_p)));
		armAsm->Zip1(a64::q0.V4S(), a64::q0.V4S(), a64::q1.V4S()); // [Q, pending_q, 0, 0]
		armAsm->Zip1(a64::q2.V4S(), a64::q2.V4S(), a64::q3.V4S()); // [P, pending_p, 0, 0]
		armAsm->Zip1(qmmPQ.V2D(), a64::q0.V2D(), a64::q2.V2D());
	}
	else
	{
		armAsm->Zip1(qmmPQ.V4S(), a64::q0.V4S(), a64::q1.V4S());
	}

	// Jump to compiled block (address still in x0 from mVUexecuteVU return).
	// Safety: if block ptr is NULL, fall through to exit path
	a64::Label exitLabel;
	armAsm->Cbz(a64::x0, &exitLabel);
	armAsm->Br(a64::x0);

	// A VU1 program that ends on the E bit raises the MTVU interrupt and then
	// leaves, so the raise sits here rather than at each end: the branch such
	// an end already emitted to reach exitFunct carries it, in place of an
	// absolute call. Nothing falls in -- the dispatch above ends in a Br.
	if (isVU1)
	{
		mVU.exitFunctEBit = armGetCurrentCodePointer();
		armEmitCall((void*)mVUEBit);
	}

	// === Exit path === (blocks jump here when done)
	armAsm->Bind(&exitLabel);
	mVU.exitFunct = armGetCurrentCodePointer();

	// Restore EE FPCR before returning to C++ (mVUcleanUp + caller) — same
	// gating as the entry path.
	if (mvuNeedsFPCRUpdate(mVU))
		mVUemitLoadFPCR(&EmuConfig.Cpu.FPUFPCR.bitmask);

	// VE-03: no status-flag re-save here. Every real block exit BLs
	// endProgramFlagsA/B before jumping to exitFunct — helper A stores
	// gprF0..3 into micro_statusflags, helper B broadcasts AND mirrors the
	// broadcast back into gprF0..3 — so the re-save x86 carries in its exit
	// dispatcher was pure redundancy on this port. The only exitFunct
	// entries that bypass the helpers are (a) the null-block Cbz above,
	// where gprF still hold the values the entry marshalling just loaded,
	// and (b) the two defensive compile-failed guards in
	// microVU_Branch-arm64.inl, which now emit their own full flag backup
	// inline (mVUcompileFailedFlagBackup).

	// mVUcleanUp logic inlined in this exit stub. The C++ helper (mVUcleanUpVU0/1)
	// is only called on the rare bounds-violation path (program cache exhausted,
	// or the programs' memory or the placement slots at their bound → reset). Cycle accounting and the EE-cycle-skip math (the common cost)
	// are emitted inline so dispatch costs no `bl` on the hot path.
	//
	// 1) Cycle accounting (always — both the normal and the reset path; see
	//    below for why it must run before the bounds branch).
	// 2) Cache-bounds check (rare false): if out-of-range, tail to C++ which
	//    runs mVUreset + EE-skip math + profiler.Print() (but NOT the cycle
	//    accounting — that was already banked in step 1).
	// 3) EE cycle skip math (inline; default EECycleSkip=0 short-circuits at
	//    the first cbz). VU1+THREAD_VU1 skips the math (matches C++).
	// 4) profiler.Print() is __fi {} in default builds → elided.
	//
	// gprVUState (x19) stays pinned to &mVU.regs() across this whole stub.
	a64::Label cleanUpReturn, cleanUpResetTail, eeSkipDone;

	// (1) Cycle accounting — runs on BOTH paths (normal and reset), so it MUST
	// precede the cache-bounds branch below. Unlike stock x86 and the
	// pre-transplant line (whose C++ mVUcleanUp still carries this math), this
	// backend inlined it here and trimmed
	// it out of the helper — so if it ran only on the in-range path, a
	// cache-exhaustion exit would drop the VU cycle credit entirely, leaving
	// regs().cycle up to totalCycles below the EE clock and detonating the next
	// _vu0run/_vu1run (s64)(cpuRegs.cycle - VU.cycle) sync. Running before the
	// branch banks exactly one cycle update on each path (the helper adds none)
	// and hands the helper's EE-skip the correct consumed count in mVU.cycles.
	armAsm->Ldr(a64::w10, mVUfieldMem(mVU, &mVU.totalCycles));
	armAsm->Ldr(a64::w9,  mVUfieldMem(mVU, &mVU.cycles));
	armAsm->Cmp(a64::w9, 0);
	armAsm->Csel(a64::w9, a64::w9, a64::wzr, a64::gt);          // max(0, cycles)
	armAsm->Sub(a64::w9, a64::w10, a64::w9);                    // totalCycles - max(0,c)
	armAsm->Str(a64::w9, mVUfieldMem(mVU, &mVU.cycles));
	// VURegs::cycle is u64 (matching cpuRegs.cycle); the add MUST be 64-bit or
	// the carry is dropped once the low 32 bits wrap (~every 14s of EE time),
	// leaving VU0.cycle ~4 billion below the EE clock and detonating every
	// _vu0run (s64)(cpuRegs.cycle - VU0.cycle) sync. x86 mVUcleanUp does the same
	// u64 += s32 cycle add; a 32-bit add is only correct when cycle fields
	// are u32 (prior to widening to u64). w9 holds the consumed
	// cycle count (s32, non-negative here) — sign-extend into the 64-bit add.
	armAsm->Ldr(a64::x10, mVUstateMem(offsetof(VURegs, cycle)));
	armAsm->Add(a64::x10, a64::x10, a64::Operand(a64::w9, a64::SXTW));
	armAsm->Str(a64::x10, mVUstateMem(offsetof(VURegs, cycle)));

	// (2) Cache-bounds check: out-of-range → reset tail. The cycle accounting
	// (1) above has already banked regs().cycle and left the consumed count in
	// mVU.cycles, so the C++ mVUcleanUp on the reset tail only needs mVUreset +
	// EE-skip (it carries no cycle math of its own). x86ptr / x86start / x86end
	// are three consecutive 8-byte fields in microProgManager.
	static_assert(offsetof(microProgManager, x86start) == offsetof(microProgManager, x86ptr) + 8,
		"inline bounds check expects x86ptr/x86start/x86end adjacent");
	static_assert(offsetof(microProgManager, x86exitAt) == offsetof(microProgManager, x86ptr) + 24,
		"inline bounds check expects x86ptr/x86start/x86end/x86exitAt adjacent");
	armAsm->Ldr(a64::x8, reinterpret_cast<u64>(&mVU.prog.x86ptr)); // literal-pool load
	armAsm->Ldr(a64::x9,  a64::MemOperand(a64::x8));            // x86ptr
	armAsm->Ldr(a64::x10, a64::MemOperand(a64::x8, 8));         // x86start
	armAsm->Cmp(a64::x9, a64::x10);
	armAsm->B(&cleanUpResetTail, a64::lt);
	// x86end, or null when the programs' memory or the placement slots are
	// at their bound (microProgManager::x86exitAt).
	armAsm->Ldr(a64::x10, a64::MemOperand(a64::x8, 24));        // x86exitAt
	armAsm->Cmp(a64::x9, a64::x10);
	armAsm->B(&cleanUpResetTail, a64::ge);

	// (3) EE cycle skip math (inline). Equivalent C++ (mVUcleanUp body):
	//     u32 cycles_passed = std::min(mVU.cycles, 3000) * EECycleSkip;
	//     if (cycles_passed > 0) {
	//         cpuRegs.cycle += cycles_passed;   // u64 += u32
	//         VU0.cycle     += cycles_passed;   // u64 += u32
	//     }
	// Both arms of the C++ if (`!vuIndex` and `else`) collapse to the same
	// arithmetic effect (VU0.cycle += cycles_passed) because
	//   VU0.cycle = (cpuRegs.cycle + cycles_passed) + (VU0.cycle - cpuRegs.cycle)
	//             = VU0.cycle + cycles_passed.
	// The 64-bit add is preserved here so the long-running cpuRegs.cycle
	// counter doesn't lose the carry across its low-32-bit boundary
	// (cpuRegs.cycle wraps low-32 every ~14 s of EE time at 1.0×).
	//
	// VU1+THREAD_VU1 skips the math entirely — MTVU runs the dispatcher on
	// the VU1 thread, where touching cpuRegs.cycle is wrong (matches C++).
	armAsm->Ldr(a64::x8, reinterpret_cast<u64>(&EmuConfig.Speedhacks.EECycleSkip)); // literal
	armAsm->Ldrb(a64::w11, a64::MemOperand(a64::x8));
	armAsm->Cbz(a64::w11, &eeSkipDone);                         // EECycleSkip == 0 → skip

	if (isVU1)
	{
		// THREAD_VU1 = REC_VU1 && Speedhacks.vuThread.
		// EnableVU1 = bit 3 of EmuConfig.Cpu.Recompiler.bitset.
		// vuThread  = bit 4 of EmuConfig.Speedhacks.bitset.
		a64::Label vu1DoEEAdjust;
		armMoveAddressToReg(a64::x8, &EmuConfig.Cpu.Recompiler.bitset);
		armAsm->Ldr(a64::w10, a64::MemOperand(a64::x8));
		armAsm->Tbz(a64::w10, 3, &vu1DoEEAdjust);                // !EnableVU1 → !THREAD_VU1
		armMoveAddressToReg(a64::x8, &EmuConfig.Speedhacks.bitset);
		armAsm->Ldr(a64::w10, a64::MemOperand(a64::x8));
		armAsm->Tbnz(a64::w10, 4, &eeSkipDone);                  // vuThread → THREAD_VU1, skip
		armAsm->Bind(&vu1DoEEAdjust);
	}

	// cycles_passed = min(mVU.cycles, 3000) * EECycleSkip (w11)
	armAsm->Ldr(a64::w9, mVUfieldMem(mVU, &mVU.cycles));         // post-update
	armAsm->Mov(a64::w10, 3000);
	armAsm->Cmp(a64::w9, a64::w10);
	armAsm->Csel(a64::w9, a64::w9, a64::w10, a64::lt);            // min(cycles, 3000)
	armAsm->Mul(a64::w9, a64::w9, a64::w11);                      // * EECycleSkip; W-write zeroes top of x9
	armAsm->Cbz(a64::w9, &eeSkipDone);                            // cycles_passed == 0 → skip

	// cpuRegs.cycle (u64) += cycles_passed (zero-extended in x9 by the Mul).
	armMoveAddressToReg(a64::x8, &cpuRegs.cycle);
	armAsm->Ldr(a64::x10, a64::MemOperand(a64::x8));
	armAsm->Add(a64::x10, a64::x10, a64::x9);
	armAsm->Str(a64::x10, a64::MemOperand(a64::x8));

	// VU0.cycle (u64) += cycles_passed.
	if (isVU0)
	{
		// gprVUState already points at &VU0; piggyback off the pin.
		armAsm->Ldr(a64::x10, mVUstateMem(offsetof(VURegs, cycle)));
		armAsm->Add(a64::x10, a64::x10, a64::x9);
		armAsm->Str(a64::x10, mVUstateMem(offsetof(VURegs, cycle)));
	}
	else
	{
		// VU1 dispatcher: gprVUState points at &VU1, so address &VU0 directly.
		armMoveAddressToReg(a64::x8, &VU0.cycle);
		armAsm->Ldr(a64::x10, a64::MemOperand(a64::x8));
		armAsm->Add(a64::x10, a64::x10, a64::x9);
		armAsm->Str(a64::x10, a64::MemOperand(a64::x8));
	}

	armAsm->Bind(&eeSkipDone);
	armAsm->B(&cleanUpReturn);

	// Rare reset tail (≪0.01% of dispatches). The inline cycle accounting (1)
	// already ran before the bounds branch, so the VU cycle credit is banked and
	// mVU.cycles holds the consumed count. The C++ helper does the bounds check +
	// mVUreset + EE-skip math (reading that consumed count) + profiler.Print() —
	// it carries no regs().cycle bump of its own. Only the inline EE-skip (3) is
	// skipped on this path, so cycle accounting runs exactly once (inline) and
	// EE-skip runs exactly once (C++). No double-count.
	armAsm->Bind(&cleanUpResetTail);
	armEmitCall(isVU1 ? (void*)mVUcleanUpVU1 : (void*)mVUcleanUpVU0);

	armAsm->Bind(&cleanUpReturn);

	// Restore callee-saved NEON
	armAsm->Ldp(a64::d14, a64::d15, a64::MemOperand(a64::sp, 16, a64::PostIndex));
	armAsm->Ldp(a64::d12, a64::d13, a64::MemOperand(a64::sp, 16, a64::PostIndex));
	armAsm->Ldp(a64::d10, a64::d11, a64::MemOperand(a64::sp, 16, a64::PostIndex));
	armAsm->Ldp(a64::d8,  a64::d9,  a64::MemOperand(a64::sp, 16, a64::PostIndex));
	// Restore callee-saved GPRs and LR
	armAsm->Ldp(a64::x27, a64::x28, a64::MemOperand(a64::sp, 16, a64::PostIndex));
	armAsm->Ldp(a64::x25, a64::x26, a64::MemOperand(a64::sp, 16, a64::PostIndex));
	armAsm->Ldp(a64::x23, a64::x24, a64::MemOperand(a64::sp, 16, a64::PostIndex));
	armAsm->Ldp(a64::x21, a64::x22, a64::MemOperand(a64::sp, 16, a64::PostIndex));
	armAsm->Ldp(a64::x19, a64::x20, a64::MemOperand(a64::sp, 16, a64::PostIndex));
	armAsm->Ldp(a64::x29, a64::x30, a64::MemOperand(a64::sp, 16, a64::PostIndex));

	armAsm->Ret();

	// === Resume entry (VE-07) === (x0 = block hostEntry, w1 = cycles)
	// A cycle-budget break re-enters the exact block that broke; Execute
	// hands that parked hostEntry straight in, skipping the lookup BL. Only
	// the mVUlookupProg_VUx wrapper's work needs replicating here: the
	// cycles/totalCycles stores (mVUtestCycles reads mVU.cycles). Program
	// bookkeeping (prog.cur/isSame/quick) is untouched — the previous
	// dispatch resolved the same program and nothing ran in between (any
	// event that could change the resolution disarms; see microVU struct).
	mVU.startFunctResume = armGetCurrentCodePointer();

	emitCalleeSaveProlog();

	// (offsetof on microVU is non-standard-layout UB — assert adjacency at
	// generation time instead.)
	pxAssert(reinterpret_cast<const u8*>(&mVU.cycles) ==
			 reinterpret_cast<const u8*>(&mVU.totalCycles) + 4);
	armAsm->Ldr(a64::x8, reinterpret_cast<u64>(&mVU.totalCycles)); // literal-pool load
	armAsm->Stp(a64::w1, a64::w1, a64::MemOperand(a64::x8));

	armAsm->B(&gotHostEntry);

	u8* end = armEndBlock();

	Perf::any.Register(mVU.startFunct, static_cast<u32>(end - mVU.startFunct),
		mVU.index ? "VU1StartFunc" : "VU0StartFunc");
}

static void mVUdispatcherCD(mV)
{
	// XGkick resume dispatcher: a bare Ret. The resume-from-XGKICK-break path
	// that this would jump into is #if-0'd out upstream (resumePtrXG is only
	// written from that dead block), so there are no callers and the stub never
	// needs to restore state or jump anywhere.
	mVU.startFunctXG = armStartBlock();
	armAsm->Ret();
	u8* end = armEndBlock();
	mVU.exitFunctXG = end;

	Perf::any.Register(mVU.startFunctXG, static_cast<u32>(end - mVU.startFunctXG),
		mVU.index ? "VU1StartFuncXG" : "VU0StartFuncXG");
}

static void mVUGenerateWaitMTVU(mV)
{
	mVU.waitMTVU = armStartBlock();

	// Sync the async VU1 worker before VU0/COP2 reads VU1's register space (the
	// `addr & 0x400` seam in mVUaddrFix, reached under MTVU). x86's stub does the
	// same save-call-restore around mVUwaitMTVU (microVU_Execute.inl); a bare Ret
	// here silently skipped vu1Thread.WaitVU(), racing the VU1 thread. mVUaddrFix
	// also calls this thunk, without MTVU, for an access to VU1's STATUS
	// quadword, which mVUwaitMTVU reports to the vu-aot tier. The address
	// (gprT1, x9) is passed to the C function in w0.
	//
	// This thunk is reached via BL from inside a compiled VU/COP2 block whose
	// register allocator is NOT flushed at the seam, so it must be transparent:
	// preserve everything the AAPCS call to mVUwaitMTVU can clobber that may be
	// live there, which is every caller-saved register but x18. Callee-saved
	// state survives the C call automatically (x19-x28 = gprVUState/flags/mVUglob
	// + the VI pool's x26-x28; x29). What we must save:
	//   * q0-q27  — the full VF allocation pool; any subset may be live, and the
	//               C call only preserves the low 64 bits of q8-q15 (d8-d15), so
	//               those must be spilled in full to keep the VF upper lanes.
	//   * q28     — PQ (mVUbackupRegs treats it as live across every C call).
	//   * x0-x17  — x9 is gprT1 and holds the fixed-up address, used after the
	//               call; x14/x15 are the caller-saved half of the VI GPR pool;
	//               in COP2 macro mode x11-x13 are EE pins and x0-x7 cached EE
	//               GPRs (a macro op that cannot reach this call evicts only the
	//               part of the cache it touches); x8, x10, x16 and x17 are
	//               scratch, saved to keep one contiguous window.
	//   * x30     — the inner BL overwrites LR; without restoring it, ret returns
	//               into this thunk and walks sp into the thread's guard page.
	// The COP2 seam's EE-pin flush/reload around the MTVU call is redundant for
	// the pins (x11-x13 are saved here) but cheap next to the wait.
	constexpr int kGprBytes  = 20 * 8;                 // x0-x17, x30, one pad word
	constexpr int kNeonBytes = 29 * 16;                // q0-q28
	constexpr int kFrame     = kGprBytes + kNeonBytes; // 0x270, 16-byte aligned

	armAsm->Sub(a64::sp, a64::sp, kFrame);
	// GPRs first (STP x has a ±504 signed offset limit; keep it near sp).
	for (int i = 0; i < 18; i += 2)
		armAsm->Stp(armXRegister(i), armXRegister(i + 1), a64::MemOperand(a64::sp, i * 8));
	armAsm->Str(a64::x30, a64::MemOperand(a64::sp, 18 * 8));
	for (int i = 0; i < 28; i += 2)
		armAsm->Stp(armQRegister(i), armQRegister(i + 1), a64::MemOperand(a64::sp, kGprBytes + i * 16));
	armAsm->Str(qmmPQ, a64::MemOperand(a64::sp, kGprBytes + 28 * 16));

	armAsm->Mov(a64::w0, a64::w9);
	armEmitCall((void*)mVUwaitMTVU);

	for (int i = 0; i < 18; i += 2)
		armAsm->Ldp(armXRegister(i), armXRegister(i + 1), a64::MemOperand(a64::sp, i * 8));
	armAsm->Ldr(a64::x30, a64::MemOperand(a64::sp, 18 * 8));
	for (int i = 0; i < 28; i += 2)
		armAsm->Ldp(armQRegister(i), armQRegister(i + 1), a64::MemOperand(a64::sp, kGprBytes + i * 16));
	armAsm->Ldr(qmmPQ, a64::MemOperand(a64::sp, kGprBytes + 28 * 16));
	armAsm->Add(a64::sp, a64::sp, kFrame);

	armAsm->Ret();
	armEndBlock();
}

static void mVUGenerateCopyPipelineState(mV)
{
	// x0 = source pointer to microRegInfo (96 bytes)
	// Copy 96 bytes (6 x 16-byte loads) to mVU.prog.lpState
	const a64::Register src = a64::x0;

	mVU.copyPLState = armStartBlock();
	armMoveAddressToReg(a64::x1, &mVU.prog.lpState);

	// 96 bytes = 6 x LDR/STR Q or 3 x LDP/STP Q
	armAsm->Ldp(a64::q0, a64::q1, a64::MemOperand(src, 0));
	armAsm->Ldp(a64::q2, a64::q3, a64::MemOperand(src, 32));
	armAsm->Ldp(a64::q4, a64::q5, a64::MemOperand(src, 64));

	armAsm->Stp(a64::q0, a64::q1, a64::MemOperand(a64::x1, 0));
	armAsm->Stp(a64::q2, a64::q3, a64::MemOperand(a64::x1, 32));
	armAsm->Stp(a64::q4, a64::q5, a64::MemOperand(a64::x1, 64));
	armAsm->Ret();
	armEndBlock();
}

// Emit the two SFLAGc + microflag tail helpers used by mVUendProgram.
// Each exit thunk calls one of these helpers with a single mov+bl pair
// rather than inlining the full STATUS-denorm + micro_flag
// backup-or-broadcast sequence, keeping per-thunk code size small.
//
// ABI:
//   Input  : w11 (gprT3) = caller-evaluated getFlagReg(fStatus) value
//   Clobbers: x8, w9 (gprT1), w11, q0/v0, q1/v1
//   Reads  : pinned x19 (gprVUState), x24 (gprMVUFlag), w20..w23 (gprF0..3)
//   Returns via ret using LR set by the bl at the caller
static void mVUGenerateEndProgramFlagsHelper(mV)
{
	auto emitSFLAGc = [&]() {
		// Mirrors mVUallocSFLAGc body byte-for-byte but with reg=w9, regT=w11
		armAsm->Mov(a64::w9, 0);
		auto setBit = [&](int bitTest, int bitSet) {
			armAsm->Tst(a64::w11, bitTest);
			a64::Label skip;
			armAsm->B(&skip, a64::eq);
			armAsm->Orr(a64::w9, a64::w9, bitSet);
			armAsm->Bind(&skip);
		};
		setBit(0x0f00, 0x0001); // Z  bit
		setBit(0xf000, 0x0002); // S  bit
		setBit(0x000f, 0x0040); // ZS bit
		setBit(0x00f0, 0x0080); // SS bit
		armAsm->And(a64::w11, a64::w11, 0xffff0000u);
		armAsm->Lsr(a64::w11, a64::w11, 14);
		armAsm->Orr(a64::w9, a64::w9, a64::w11);
		armAsm->Str(a64::w9,
			mVUstateMem(offsetof(VURegs, VI) + REG_STATUS_FLAG * sizeof(REG_VI)));
	};

	// Helper A — non-Ebit (isEbit == 0 || isEbit == 3): backup all 4 flag
	// instances into micro_*flags[] for block-link restore. VE-03: paired
	// copies off one base add — the exact store-side mirror of the
	// dispatcher's entry marshalling (see mVUdispatcherAB for the layout
	// static_asserts). Additionally clobbers x8/q1 vs the old shape; both
	// are free at every call site (allocator flushed, q0 already clobbered).
	mVU.endProgramFlagsA = armStartBlock();
	{
		emitSFLAGc();
		armAsm->Add(a64::x8, gprVUState, offsetof(VURegs, micro_macflags));
		armAsm->Ldp(a64::q0, a64::q1, a64::MemOperand(gprMVUFlag));
		armAsm->Stp(a64::q0, a64::q1, a64::MemOperand(a64::x8));
		armAsm->Stp(gprF0, gprF1, a64::MemOperand(a64::x8, 32));
		armAsm->Stp(gprF2, gprF3, a64::MemOperand(a64::x8, 40));
		armAsm->Ret();
	}
	armEndBlock();

	// Helper B — Ebit (isEbit && isEbit != 3): broadcast the just-stored
	// MAC/CLIP/STATUS values across all 4 instances. The caller must have
	// already stored MAC_FLAG and CLIP_FLAG to VURegs before calling
	// (per-callsite, because fMac/fClip vary). Broadcast happens before
	// SFLAGc because SFLAGc destroys w11.
	mVU.endProgramFlagsB = armStartBlock();
	{
		armAsm->Ldr(a64::w9,
			mVUstateMem(offsetof(VURegs, VI) + REG_CLIP_FLAG * sizeof(REG_VI)));
		armAsm->Dup(a64::q0.V4S(), a64::w9);
		armAsm->Str(a64::q0, mVUstateMem(offsetof(VURegs, micro_clipflags)));
		armAsm->Ldr(a64::w9,
			mVUstateMem(offsetof(VURegs, VI) + REG_MAC_FLAG * sizeof(REG_VI)));
		armAsm->Dup(a64::q0.V4S(), a64::w9);
		armAsm->Str(a64::q0, mVUstateMem(offsetof(VURegs, micro_macflags)));
		armAsm->Dup(a64::q0.V4S(), a64::w11);
		armAsm->Str(a64::q0, mVUstateMem(offsetof(VURegs, micro_statusflags)));

		// Mirror the status broadcast into the pipeline registers gprF0..3 too.
		// Load-bearing for the isEbit==2 callers (mVUendProgram(2) falls
		// through and keeps executing in the same block): the continuation
		// must see gprF uniform == the broadcast, exactly as if freshly
		// marshalled. Also keeps gprF authoritative for any later exit path
		// (e.g. the defensive compile-failed backups) — micro_statusflags
		// and gprF must never disagree after an E-bit broadcast. (gprF0..3
		// are callee-saved w20..w23, so they survive the intervening mVUTBit
		// C-call to exitFunct.) Must precede emitSFLAGc(), which destroys w11.
		//
		// (Historical: this mirror originally also protected the broadcast
		// from the shared exitFunct's unconditional gprF re-save, removed in
		// VE-03 as redundant.)
		armAsm->Mov(gprF0, a64::w11);
		armAsm->Mov(gprF1, a64::w11);
		armAsm->Mov(gprF2, a64::w11);
		armAsm->Mov(gprF3, a64::w11);

		emitSFLAGc();
		armAsm->Ret();
	}
	armEndBlock();
}

// The invariant tail of mVUtestCycles' budget-break exit. Every block carried
// its own copy of these -- 22 instructions in a VU1 block, 18 in a VU0 one --
// on a path taken only when the block's first cycle test fails. What varies
// from block to block stays at the call site, in the four registers below, so
// the emitter keeps picking the flag instances the way mVUendProgram does.
//
//   x0  = &pBlock->pState (== the microBlock)
//   w1  = the block's start PC
//   w9  = the MAC flag value to finalise    (mVUallocMFLAGa)
//   w10 = the CLIP flag value to finalise   (mVUallocCFLAGa)
//   w11 = the status value endProgramFlagsA denormalises (getFlagReg)
//
// Entered by B and left through mVUexitEBit, so it may clobber anything the
// exit path may. It must not touch w9/w10/w11 before storing them.
static void mVUGenerateCycleBreak(mV)
{
	mVU.cycleBreak = armStartBlock();

	// The state this block entered with becomes lpState, and its hostEntry is
	// parked so the next dispatch re-enters here without a lookup: the copy
	// just made lpState == this block's pState and TPC below gets its PC, so
	// a lookup could only resolve back to this block (VE-07).
	static_assert(offsetof(microBlock, pState) == 0,
		"the cycle break derives the microBlock from &pState");
	armMoveAddressToReg(a64::x2, &mVU.prog.lpState);
	armAsm->Ldp(a64::q0, a64::q1, a64::MemOperand(a64::x0, 0));
	armAsm->Ldp(a64::q2, a64::q3, a64::MemOperand(a64::x0, 32));
	armAsm->Ldp(a64::q4, a64::q5, a64::MemOperand(a64::x0, 64));
	armAsm->Stp(a64::q0, a64::q1, a64::MemOperand(a64::x2, 0));
	armAsm->Stp(a64::q2, a64::q3, a64::MemOperand(a64::x2, 32));
	armAsm->Stp(a64::q4, a64::q5, a64::MemOperand(a64::x2, 64));
	armAsm->Ldr(a64::x3, a64::MemOperand(a64::x0, offsetof(microBlock, hostEntry)));
	armAsm->Str(a64::x3, mVUfieldMem(mVU, &mVU.resumeEntry));
	armAsm->Str(a64::x0, mVUfieldMem(mVU, &mVU.resumeBlock));

	// mVUendProgram's P/Q save at qInst == pInst == 0, which is what isEbit
	// 0 gives every block: Ext-4 then Ext-12 leaves qmmPQ as it was.
	armAsm->Str(a64::SRegister(qmmPQ.GetCode()),
		mVUstateMem(offsetof(VURegs, VI) + REG_Q * sizeof(REG_VI)));
	armAsm->Ext(qmmPQ.V16B(), qmmPQ.V16B(), qmmPQ.V16B(), 4);
	armAsm->Str(a64::SRegister(qmmPQ.GetCode()), mVUstateMem(offsetof(VURegs, pending_q)));
	armAsm->Ext(qmmPQ.V16B(), qmmPQ.V16B(), qmmPQ.V16B(), 12);
	if (isVU1)
	{
		armAsm->Add(a64::x8, gprVUState, offsetof(VURegs, VI) + REG_P * sizeof(REG_VI));
		armAsm->St1(qmmPQ.V4S(), 2, a64::MemOperand(a64::x8));
		armAsm->Add(a64::x8, gprVUState, offsetof(VURegs, pending_p));
		armAsm->St1(qmmPQ.V4S(), 3, a64::MemOperand(a64::x8));
	}

	armAsm->Str(gprT1, mVUstateMem(offsetof(VURegs, VI) + REG_MAC_FLAG * sizeof(REG_VI)));
	armAsm->Str(gprT2, mVUstateMem(offsetof(VURegs, VI) + REG_CLIP_FLAG * sizeof(REG_VI)));
	armEmitCall(mVU.endProgramFlagsA);

	// Save TPC. endProgramFlagsA leaves w1 alone.
	armAsm->Add(a64::x8, gprVUState, offsetof(VURegs, VI) + REG_TPC * sizeof(REG_VI));
	armAsm->Str(a64::w1, a64::MemOperand(a64::x8));

	armEmitJmp(mVUexitEBit(mVU));
	armEndBlock();
}

EeFpuModelCallee mVUModelStubTarget(int stub, int vuIndex)
{
	using namespace EeFpuModelFrame;
	switch (stub)
	{
		case mVUModelStubDivide:            return {reinterpret_cast<const void*>(&EeFpuModel::Divide), kVecNone};
		case mVUModelStubSqrtBits:          return {reinterpret_cast<const void*>(&EeFpuModel::SqrtBits), kVecSqrt};
		case mVUModelStubRecipSqrt:         return {reinterpret_cast<const void*>(&EeFpuModel::RecipSqrt), kVecSqrt};
		case mVUModelStubMulShortTailBand:
			return {reinterpret_cast<const void*>(
				vuIndex ? &vuMulShortTailBandVu1 : &vuMulShortTailBandVu0), kVecNone};
		case mVUModelStubEfuSum:            return {reinterpret_cast<const void*>(&VuEfuModel::Sum), kVecPoly};
		case mVUModelStubEfuSquareSum:      return {reinterpret_cast<const void*>(&VuEfuModel::SquareSum), kVecPoly};
		case mVUModelStubEfuRecipSquareSum: return {reinterpret_cast<const void*>(&VuEfuModel::RecipSquareSum), kVecPoly};
		case mVUModelStubEfuLength:         return {reinterpret_cast<const void*>(&VuEfuModel::Length), kVecPoly};
		case mVUModelStubEfuRecipLength:    return {reinterpret_cast<const void*>(&VuEfuModel::RecipLength), kVecPoly};
		case mVUModelStubEfuRecip:          return {reinterpret_cast<const void*>(&VuEfuModel::Recip), kVecNone};
		case mVUModelStubEfuSqrt:           return {reinterpret_cast<const void*>(&VuEfuModel::Sqrt), kVecSqrt};
		case mVUModelStubEfuRecipSqrt:      return {reinterpret_cast<const void*>(&VuEfuModel::RecipSqrt), kVecSqrt};
		case mVUModelStubEfuSin:            return {reinterpret_cast<const void*>(&VuEfuModel::Sin), kVecPoly};
		case mVUModelStubEfuExp:            return {reinterpret_cast<const void*>(&VuEfuModel::Exp), kVecPoly};
		case mVUModelStubEfuAtan:           return {reinterpret_cast<const void*>(&VuEfuModel::Atan), kVecPoly};
		case mVUModelStubEfuAtanRatio:      return {reinterpret_cast<const void*>(&VuEfuModel::AtanRatio), kVecPoly};
		default: break;
	}
	pxFail("unknown model stub");
	return {nullptr, 8};
}

void mVUGenerateModelStubs(mV)
{
	for (int i = 0; i < mVUModelStubCount; i++)
	{
		mVU.modelStubs[i] = armStartBlock();
		armDynGenEeFpuModelStub(mVUModelStubTarget(i, mVU.index));
		armEndBlock();
	}
}

// Resets Rec Data
void mVUreset(microVU& mVU, bool resetReserve, bool vu1Idle)
{
	EECycleRate::NoteVuReset(mVU.index);

#ifdef mVUcacheTrace
	mVUCacheTraceDump(mVU, "pre-reset");
	++g_mVUCacheTrace[mVU.index & 1].reset_calls;
#endif

	// Persisted-JIT recording follows UseVUProgramCache (EnableVUProgramCache, or
	// EnableVUAot, which turns the cache on). It must be synced here, before
	// mVUbuildOptionsSentinel bakes the recording byte and before any program
	// compiles: InitializeCPUProviders runs before settings load, so a one-shot
	// enable there would latch the default (off) and never correct, leaving the
	// disk cache writing entries with no payloads. The disk Init below re-syncs
	// on the same reset. No-op under the test-manual override (the
	// recompiler-test harness drives recording itself).
	mVUPersist::SyncRecordingFromConfig(EmuConfig.Cpu.Recompiler.UseVUProgramCache());

	// vu-aot live tier: re-read the config now, because the VU1 dispatcher
	// emitted below calls the counting lookup only while the tier is on. This
	// reset also frees every program, and with it the tier's state for them.
	mVUvuAotSyncConfig(mVU);

	// Rebuild options sentinel before any program rebuilds — config may have
	// changed since the last init/reset (clamp flips, FPCR edits, speedhack
	// toggles, gamefix overrides). New programs created after this reset will
	// hash against the up-to-date sentinel.
	mVUbuildOptionsSentinel(mVU);

	// Re-enter the disk-cache init: a no-op when already up (or when the
	// cache is off: neither EnableVUProgramCache nor EnableVUAot is set), but the
	// activation point when the user toggled the cache or vu-aot on — settings
	// changes funnel through ClearCPUExecutionCaches → this reset.
	mVUProgCache::Init(mVU);

	if (THREAD_VU1 && !vu1Idle)
	{
		DevCon.Warning("mVU Reset");
		// MTVU switched on during gameplay: finish the running VU1 program here.
		// Only a microVU1 with a dispatcher can be running one. At VM init the
		// busy bit can be left over from the previous VM (vuMemReset clears it
		// later, in SysMemory::Reset), and after a CPU thread session ended
		// microVU1's code memory is zeroes until VU1's own reset, which comes
		// after VU0's: calling into it was the SIGILL at the region's start.
		if (VU0.VI[REG_VPU_STAT].UL & 0x100)
		{
			if (CpuVU1 != &CpuMicroVU1 || microVU1.startFunct)
				CpuVU1->Execute(vu1RunCycles);
			else
				DevCon.Warning("mVU Reset: VU1 marked busy with no microVU1 dispatcher, not run");
		}
		VU0.VI[REG_VPU_STAT].UL &= ~0x100;
	}

	// Set up the code cache for vixl emission. Capacity deliberately runs
	// mVUcacheSafeZone past prog.x86end, i.e. to the PHYSICAL end of the rec
	// region: x86end is only the mVUcleanUp reset threshold, and the safe
	// zone beyond it exists so an in-flight compile session can overshoot
	// the threshold and still emit — the bounds check runs at dispatcher
	// exit, after the session (matching x86, where the raw emitter does
	// exactly this). Binding capacity at x86end instead makes vixl abort
	// (CodeBuffer::Grow on an unmanaged buffer) the moment the cache fills,
	// turning every cache exhaustion into a SIGABRT with the reset path
	// unreachable (SM8650 OutRun 2006 core dumps, 2026-07-02).
	const size_t cacheCapacity =
		static_cast<size_t>(mVU.prog.x86end - mVU.cache) + (mVUcacheSafeZone * _1mb);
	armSetAsmPtr(mVU.cache, cacheCapacity, nullptr);

	mVUdispatcherAB(mVU);
	mVUdispatcherCD(mVU);
	mVUGenerateWaitMTVU(mVU);
	mVUGenerateCopyPipelineState(mVU);
	mVUGenerateEndProgramFlagsHelper(mVU);
	mVUGenerateCycleBreak(mVU);
	mVUGenerateModelStubs(mVU);

	mVU.regs().nextBlockCycles = 0;
	memset(&mVU.prog.lpState, 0, sizeof(mVU.prog.lpState));
	// The parked resume points into the code cache we just tore down. Note
	// mVUreset can run at dispatcher exit (mVUcleanUp's cache-exhaustion
	// tail) AFTER the exiting block armed it — this null must win (VE-07).
	mVU.resumeEntry = nullptr;
	mVU.resumeBlock = nullptr;
	// Every placement goes with the programs freed below, and the chunk
	// store's entries with the code cache.
	mVU.placeSlotsUsed = 0;
	if (mVU.index)
		mVUchunkStoreDumpStats(mVU, "reset");
	mVUchunkStoreClear(mVU);
	if (!mVU.index)
		mVU0ParkedSpin = 0;
	mVU.branchCondCarryGpr = -1;
	mVU.branchCondCarryLow16 = false;
	mVU.profiler.Reset(mVU.index);

	// Program Variables
	mVU.prog.cleared  =  1;
	mVU.prog.isSame   = -1;
	mVU.prog.cur      = NULL;
	mVU.prog.total    =  0;
	mVU.prog.curFrame =  0;

	// Setup Dynarec Cache Limits for Each Program
	// Note: armAsm is null between blocks, so use armGetAsmPtr() directly
	mVU.prog.x86start = armGetAsmPtr();
	mVU.prog.x86ptr   = mVU.prog.x86start;
	mVU.prog.x86exitAt = mVU.prog.x86end;

	// Build the persistent MacroAssembler over the post-dispatcher region
	// of the code cache. From here on, mVUopenCodeCache binds armAsm to
	// this MA instead of allocating a fresh one per dispatch. Capacity runs
	// to the physical rec-region end, mVUcacheSafeZone past the x86end reset
	// threshold, for the same reason as cacheCapacity above — a session that
	// overshoots x86end must complete so mVUcleanUp can reset afterward.
	// mVUopenCodeCache's armAsmCapacity mirrors this value.
	{
		namespace a64 = vixl::aarch64;
		const size_t blockCacheCapacity =
			static_cast<size_t>(mVU.prog.x86end - mVU.prog.x86start) + (mVUcacheSafeZone * _1mb);
		// iOS dual-map W^X: the MA's buffer is the WRITABLE alias of x86start.
		// mVUopenCodeCache keeps armAsmPtr = x86start (RX), so cursor math,
		// recorded block entries, and icache flushes all stay in execute
		// space — only the byte stores land in the alias. Identity elsewhere.
		mVU.jitAsm = std::make_unique<a64::MacroAssembler>(
			static_cast<vixl::byte*>(armGetWritableCodePtr(mVU.prog.x86start)), blockCacheCapacity);
		mVU.jitAsm->SetCPUFeatures(armBaselineCPUFeatures());
		mVU.jitAsm->GetScratchVRegisterList()->Remove(31);
		mVU.jitAsm->GetScratchRegisterList()->Remove(RSCRATCHADDR.GetCode());
	}

	// Checkpoint the live programs to the program cache before we free
	// them: the next load of each comes from RAM, and the cache's writer
	// puts them on disk for later sessions. SaveAllPrograms stores only
	// programs that grew since they were stored, so calling it on every
	// reset is cheap.
	// Then, if the title or the sentinel changed, the cache moves to that
	// pack: these programs belong to the old one.
	//
	// A cache that is up but no longer wanted (setting turned off, or opened at
	// boot under the default configuration) is closed instead of saved: its
	// writer and preload threads stop, so a settings change that deletes its
	// files finds nothing using them.
	if (EmuConfig.Cpu.Recompiler.UseVUProgramCache())
	{
		// (VU1 has no program images: the chunk store wrote its bodies as it gained them)
		if (!mVU.index)
			mVUProgCache::SaveAllPrograms(mVU);
		mVUProgCache::Rekey(mVU);
	}
	else
		mVUProgCache::Close(mVU);

	// Single ownership lives in mVU.mvuContentMap. Free each program
	// exactly once via the map iteration; per-PC deques and quick slots are
	// non-owning references and just get cleared. Drift-evicted programs
	// were moved out of the map into the orphan parking lot — free those too.
	for (auto& entry : mVU.mvuContentMap)
	{
		microProgram* prog = entry.second;
		mVUdeleteProg(mVU, prog);
	}
	mVU.mvuContentMap.clear();
	for (microProgram*& prog : mVU.mvuOrphanedProgs)
		mVUdeleteProg(mVU, prog);
	mVU.mvuOrphanedProgs.clear();
	mVU.mvuLostImages.clear();
	mVUfreeJumpTables(mVU);

	for (u32 i = 0; i < (mVU.progSize / 2); i++)
	{
		if (!mVU.prog.prog[i])
		{
			mVU.prog.prog[i] = new std::deque<microProgram*>();
			continue;
		}
		mVU.prog.prog[i]->clear();
		mVU.prog.quick[i].block = NULL;
		mVU.prog.quick[i].prog = NULL;
	}
	std::memset(mVU.prog.quickOcc, 0, sizeof(mVU.prog.quickOcc));

#ifdef mVUcacheTrace
	mVUCacheTraceResetWindow(mVU.index);
#endif
}

// Free Allocated Resources
void mVUclose(microVU& mVU)
{
#ifdef mVUcacheTrace
	mVUCacheTraceDump(mVU, "shutdown");
#endif

	// Final checkpoint of live programs to the cache before we let
	// the contentMap go. Mirrors the mVUreset path; harmless if nothing
	// new has been added since the last reset.
	if (!mVU.index)
		mVUProgCache::SaveAllPrograms(mVU);
	mVUProgCache::Close(mVU);
	mVUvuAotOnClose(mVU);
	if (mVU.index)
		mVUchunkStoreDumpStats(mVU, "close");
	mVUchunkStoreClear(mVU);

	// Same ownership rule as mVUreset: free via contentMap (plus the
	// drift-evicted orphans), then drop the per-PC deque shells.
	for (auto& entry : mVU.mvuContentMap)
	{
		microProgram* prog = entry.second;
		mVUdeleteProg(mVU, prog);
	}
	mVU.mvuContentMap.clear();
	for (microProgram*& prog : mVU.mvuOrphanedProgs)
		mVUdeleteProg(mVU, prog);
	mVU.mvuOrphanedProgs.clear();
	mVU.mvuLostImages.clear();
	mVUfreeJumpTables(mVU);

	for (u32 i = 0; i < (mVU.progSize / 2); i++)
	{
		if (!mVU.prog.prog[i])
			continue;
		safe_delete(mVU.prog.prog[i]);
	}
}

// quick[slot] takes a program. The one place a slot goes from empty to
// occupied: it also sets the slot's bit in prog.quickOcc, which mVUclear walks
// in place of the whole array.
static __fi void mVUquickInstall(microVU& mVU, u32 slot, microProgram* prog)
{
	mVU.prog.quick[slot].prog = prog;
	mVU.prog.quickOcc[slot >> 6] |= u64(1) << (slot & 63);
}

// Clears Block Data in specified range
__fi void mVUclear(mV, u32 addr, u32 size)
{
	// Disarm the parked resume on ANY micro-mem write — same unconditional
	// contract as the lpState zero below. A mid-run write to the running
	// program's code must force the next dispatch through the full
	// search-resolve (program identity may have changed); the resume
	// shortcut would re-enter stale code. The parked spin rides the
	// same resume, so it goes with it.
	mVU.resumeEntry = nullptr;
	if (!mVU.index)
		mVU0ParkedSpin = 0;

#ifdef mVUcacheTrace
	mVUCacheTraceObserveClear(mVU, addr, size, /*wasRealClear=*/!mVU.prog.cleared);
#endif

	if (doWholeProgCompare)
	{
		// Whole-program compare — every program cares about every byte in
		// microMem, so any overlap check is moot. Fall back to the original
		// unconditional invalidate.
		if (!mVU.prog.cleared)
		{
			mVU.prog.cleared = 1;
			std::memset(&mVU.prog.lpState, 0, sizeof(mVU.prog.lpState));
			for (u32 w = 0; w < (mVU.progSize / 2 + 63) / 64; w++)
			{
				for (u64 bits = mVU.prog.quickOcc[w]; bits; bits &= bits - 1)
				{
					microProgramQuick& q = mVU.prog.quick[w * 64 + std::countr_zero(bits)];
					q.block = NULL;
					q.prog  = NULL;
				}
				mVU.prog.quickOcc[w] = 0;
			}
		}
		return;
	}

	// Range-aware path: only invalidate quick[i] whose cached program has a
	// compiled range overlapping [addr, addr+size). Programs whose ranges are
	// disjoint from the touched bytes stay quick-cached, skipping the per-PC
	// deque walk on the next dispatch.
	//
	// Only occupied slots are visited (prog.quickOcc): a game holds a handful
	// out of 2048, and this runs on every micro-memory write. A bit with no
	// program behind it (not reachable while every installer goes through
	// mVUquickInstall) reads as "overlaps" in mVUProgRangesOverlap and is
	// dropped here.
	for (u32 w = 0; w < (mVU.progSize / 2 + 63) / 64; w++)
	{
		u64 keep = mVU.prog.quickOcc[w];
		for (u64 bits = keep; bits; bits &= bits - 1)
		{
			const u32 bit = std::countr_zero(bits);
			microProgramQuick& q = mVU.prog.quick[w * 64 + bit];
			if (mVUProgRangesOverlap(q.prog, addr, size))
			{
				q.block = NULL;
				q.prog  = NULL;
				keep &= ~(u64(1) << bit);
			}
		}
		mVU.prog.quickOcc[w] = keep;
	}

	// Drop the carried entry-search key on ANY micro-mem write — x86's
	// contract, NOT "any write that invalidated something". A mid-program
	// cycle-budget break parks a live resume key here (copyPLState); if the
	// game abandons that program — uploads fresh code to a region no cached
	// program covers (range scan above invalidates nothing) and MSCALs it —
	// a surviving key becomes the fresh program's entry-block search key.
	// blockType!=0 in that key (break landed on a branch-delay mini-block, or
	// a poisoned savestate thaw) truncates the entry compile to a
	// ONE-INSTRUCTION program-ending block (endCount = blockType ? 1 : ...) —
	// the Crash Twinsanity wedge signature, reproduced offline via vurunner
	// PCSX2_VU_POISON_LPSTATE_BLOCKTYPE=1. Zeroing when already zero is a
	// no-op, so unconditional is a strict-superset-safe translation of x86's
	// !cleared-latched memset (their latch is equivalent to per-write zeroing
	// under full-nuke semantics; our range-survivor world voids the latch).
	//
	// Do NOT set prog.cleared here, and do NOT latch the memset on it.
	// cleared==1 is consumed by the emitted E-bit end helpers
	// (mVU{0,1}clearlpStateJIT) as "lpState is already zero, skip the
	// zeroing" — an invariant only the full-nuke paths (doWholeProgCompare
	// above, mVUreset) can guarantee, because they null EVERY quick slot and
	// so force the next dispatch through a search-resolve that resets
	// cleared=0 before any block runs. With range-survivors alive, quick-hit
	// dispatches never reset cleared, the latch goes stale, and every E-bit
	// end skips its mandatory lpState zero — leaking mid-program resume keys
	// (blockType / flag instances / xgkickcycles / VI stall info) into the
	// entry-block search key of the next freshly dispatched program.
	// vuJITFreeze also serializes a leaked key into savestates. Pinned by
	// mvu_lpstate_invariant_tests.cpp.
	std::memset(&mVU.prog.lpState, 0, sizeof(mVU.prog.lpState));
}

//------------------------------------------------------------------
// Micro VU - Private Functions
//------------------------------------------------------------------

__ri void mVUdeleteProg(microVU& mVU, microProgram*& prog)
{
	for (u32 i = 0; i < (mVU.progSize / 2); i++)
	{
		if (prog->block[i])
			mVU.progBytes -= prog->block[i]->getBlockCount() * mVUblockBytes;
		safe_delete(prog->block[i]);
	}
	mVU.progBytes -= sizeof(microProgram);
	safe_delete(prog->ranges);
	safe_delete(prog->keptBits);
	mVUPersist::OnProgramDeleted(*prog);
	safe_aligned_free(prog);
}

__ri microProgram* mVUcreateProg(microVU& mVU, int startPC, const XXH128_hash_t& contentHash)
{
#ifdef mVUcacheTrace
	++g_mVUCacheTrace[mVU.index & 1].programs_created;
#endif

	microProgram* prog = (microProgram*)_aligned_malloc(sizeof(microProgram), 64);
	memset(prog, 0, sizeof(microProgram));
	mVU.progBytes += sizeof(microProgram);
	prog->idx = mVU.prog.total++;
	prog->ranges = new std::deque<microRange>();
	prog->startPC = startPC;
	prog->refcount = 0; // Caller increments when pushing into a per-PC deque.
	memcpy(prog->data, mVU.regs().Micro, mVU.microMemSize);

	// Anchor the program's content identity and register it in the per-VU
	// contentMap. Callers pass the hash they already computed from live
	// microMem this dispatch (no micro-mem write can intervene — same
	// thread), so the 16 KB image isn't hashed a second time on a full miss.
	// Done here (not in mVUcacheProg) so the hash is set even under
	// !doWholeProgCompare where mVUcacheProg fires only later from
	// mVUsetupRange. The hash stays stable for the program's lifetime —
	// subsequent re-caches don't shift the contentMap key.
	prog->contentHash      = contentHash;
	prog->contentHashValid = true;
	prog->keepsImage       = mVU.mvuLostImages.contains(contentHash);
	mVUcontentMapInsert(mVU, prog);

	double cacheSize = (double)((uptr)mVU.prog.x86end - (uptr)mVU.prog.x86start);
	double cacheUsed = ((double)((uptr)mVU.prog.x86ptr - (uptr)mVU.prog.x86start)) / (double)_1mb;
	double cachePerc = ((double)((uptr)mVU.prog.x86ptr - (uptr)mVU.prog.x86start)) / cacheSize * 100;
	ConsoleColors c = mVU.index ? Color_Orange : Color_Magenta;
	DevCon.WriteLn(c, "microVU%d: Cached Prog = [%03d] [PC=%04x] [List=%02d] (Cache=%3.3f%%) [%3.1fmb]",
		mVU.index, prog->idx, startPC * 8, mVU.prog.prog[startPC]->size() + 1, cachePerc, cacheUsed);
	return prog;
}

// Evict a program whose content has drifted from its anchor image out of the
// hash-keyed identity layer. The contentMap owns its programs, so ownership
// moves to mVU.mvuOrphanedProgs (freed alongside the map at mVUreset /
// mVUclose); per-PC deque and quick references keep working — the program
// stays a valid compile of its ranges, it just can no longer be served by
// whole-image hash identity. contentHashValid=false also gates the persist /
// on-disk ProgCache recording off (both check it before saving), so a drifted
// program can't poison the disk cache under its stale anchor hash either.
static __ri void mVUcontentMapEvict(microVU& mVU, microProgram& prog)
{
	auto it = mVU.mvuContentMap.find(prog.contentHash);
	if (it != mVU.mvuContentMap.end() && it->second == &prog)
	{
		mVU.mvuContentMap.erase(it);
		mVU.mvuOrphanedProgs.push_back(&prog);
		mVU.mvuLostImages.insert(prog.contentHash);
	}
	prog.contentHashValid = false;
}

__ri void mVUcacheProg(microVU& mVU, microProgram& prog)
{
	// The bytes the program was just compiled from. They are its image's own,
	// unless micro memory was written after the program was created and the
	// compile reached what changed. Then the program is a mixed compile that
	// stands for no single image, and the contentMap must stop serving it for
	// the image it was created for: a hash hit there is not confirmed by a
	// compare. Pinned by mvu_contentmap_drift_tests.cpp.
	const u32 start = doWholeProgCompare ? 0 : mVUrange.start;
	const u32 size = (doWholeProgCompare ? mVU.microMemSize : mVUrange.end) - start;
	u8* const image = reinterpret_cast<u8*>(prog.data) + start;
	const u8* const live = mVU.regs().Micro + start;
	if (memcmp(image, live, size))
	{
		memcpy(image, live, size);
		if (prog.contentHashValid)
			mVUcontentMapEvict(mVU, prog);
	}
	mVUdumpProg(mVU, prog);
}

u64 mVUrangesHash(microVU& mVU, microProgram& prog)
{
	union
	{
		u64 v64;
		u32 v32[2];
	} hash = {0};

	std::deque<microRange>::const_iterator it(prog.ranges->begin());
	for (; it != prog.ranges->end(); ++it)
	{
		if ((it[0].start < 0) || (it[0].end < 0))
		{
			DevCon.Error("microVU%d: Negative Range![%d][%d]", mVU.index, it[0].start, it[0].end);
		}
		for (int i = it[0].start / 4; i < it[0].end / 4; i++)
		{
			hash.v32[0] -= prog.data[i];
			hash.v32[1] ^= prog.data[i];
		}
	}
	return hash.v64;
}

// A range whose bytes differ from the compare image can still match when the
// difference is only in the run-time bits of its kept-bit words. Compares the
// range again in pieces, each kept-bit word through its mask, and on a match
// takes the live bytes into the image, so the next compare of the range is one
// memcmp again.
static bool mVUcmpKeptRange(microVU& mVU, microProgram& prog, const microRange& range)
{
	const u8* const live = mVU.regs().Micro;
	u8* const image = reinterpret_cast<u8*>(prog.data);
	const u32 start = static_cast<u32>(range.start);
	const u32 end = static_cast<u32>(range.end);
	const std::vector<microKeptBits>& words = *prog.keptBits;
	u32 pos = start;
	for (auto it = std::lower_bound(words.begin(), words.end(), start,
			 [](const microKeptBits& w, u32 a) { return w.addr < a; });
		 it != words.end() && it->addr + 4 <= end; ++it)
	{
		u32 a, b;
		std::memcpy(&a, live + it->addr, sizeof(a));
		std::memcpy(&b, image + it->addr, sizeof(b));
		if (memcmp(image + pos, live + pos, it->addr - pos) || ((a ^ b) & it->kept))
			return false;
		pos = it->addr + 4;
	}
	if (memcmp(image + pos, live + pos, end - pos))
		return false;
	std::memcpy(image + start, live + start, end - start);
	return true;
}

__fi bool mVUcmpProg(microVU& mVU, microProgram& prog)
{
	if (doWholeProgCompare)
	{
		if (memcmp((u8*)prog.data, mVU.regs().Micro, mVU.microMemSize))
			return false;
	}
	else
	{
		for (const auto& range : *prog.ranges)
		{
#if defined(PCSX2_DEVBUILD) || defined(_DEBUG)
			if ((range.start < 0) || (range.end < 0))
				DevCon.Error("microVU%d: Negative Range![%d][%d]", mVU.index, range.start, range.end);
#endif
			auto cmpOffset = [&](void* x) { return (u8*)x + range.start; };

			if (memcmp(cmpOffset(prog.data), cmpOffset(mVU.regs().Micro), (range.end - range.start)) &&
				(!prog.keptBits || !mVUcmpKeptRange(mVU, prog, range)))
				return false;
		}
	}
	mVU.prog.cleared = 0;
	mVU.prog.cur = &prog;
	mVU.prog.isSame = doWholeProgCompare ? 1 : -1;
	return true;
}

// The block of `prog` for (startPC, pState), or null.
static __fi const microBlock* mVUfindEntry(microVU& mVU, const microProgram& prog, u32 startPC, uptr pState)
{
	microBlockManager* const blocks = prog.block[startPC / 8];
	return blocks ? blocks->search(mVU, (microRegInfo*)pState) : nullptr;
}

// Whether entering `block` leaves its program as it is: the program has it and,
// for VU1, the VU AOT tier has nothing newer to place over it.
static __fi bool mVUentryReady(microVU& mVU, const microBlock* block)
{
	return block && (!mVU.index || mVUvuAotUpToDate(*block));
}

// `prog` matches micro memory over its own ranges, but an entry at
// (startPC, pState) would make it take in code: `entry`, its block there, is not
// ready (mVUentryReady). Returns the program to use: `prog`, or another that
// suits the entry better.
//
// A program's ranges cover only what was compiled into it, so one that holds
// little more than a routine the game keeps resident matches every image the
// game swaps in around that routine. Code of another image ties it to that
// image: it no longer matches the one it was created for, which gets a new
// program. Once is harmless, and the program goes on to learn more of the
// routine. But the new program can go the same way, and the next: God of War II
// made 400 programs of 80 images every ten seconds, until the placement slots
// ran out and the whole code cache was reset.
//
// So the second program of an image takes in only code that is known to be right
// for its own image too. For other code this looks for another program of `list`
// that matches and has the entry, then for the program created for exactly the
// image in micro memory. If there is neither, the code goes into `prog` as ever.
static __ri microProgram* mVUprogForEntry(microVU& mVU, const microProgramList& list, microProgram& prog, u32 startPC, uptr pState, const microBlock* entry)
{
	if (!mVU.index || !prog.keepsImage || mVUchunkFitsImage(mVU, prog, startPC, *reinterpret_cast<const microRegInfo*>(pState), entry != nullptr))
		return &prog;

	for (microProgram* const p : list)
	{
		if (p != &prog && mVUentryReady(mVU, mVUfindEntry(mVU, *p, startPC, pState)) && mVUcmpProg(mVU, *p))
			return p;
	}
	const auto it = mVU.mvuContentMap.find(mVUcomputeProgramHash(mVU));
	return it != mVU.mvuContentMap.end() ? it->second : &prog;
}

// Makes `prog` the program of `slot` and returns its entry for
// (startPC, pState), compiled now if it has none.
static void* mVUenterProg(microVU& mVU, u32 slot, microProgram* prog, u32 startPC, uptr pState)
{
	mVU.prog.isSame = -1;
	mVU.prog.cur = prog;
	mVUdequeToFront(mVU.prog.prog[slot], prog);
	mVUquickInstall(mVU, slot, prog);
	mVU.prog.quick[slot].block = prog->block[startPC / 8];
	return mVUblockFetch(mVU, startPC, pState);
}

// Searches for Cached Micro Program and sets prog.cur to it
_mVUt __fi void* mVUsearchProg(u32 startPC, uptr pState)
{
	microVU& mVU = mVUx;
	const u32 slot = mVU.regs().start_pc / 8;
	microProgramQuick& quick = mVU.prog.quick[slot];
	microProgramList*  list  = mVU.prog.prog [slot];

	if (!quick.prog)
	{
		// Per-PC deque walk first. mVUcmpProg's range compare is the same
		// program identity upstream x86 (and AetherSX2) dispatch on, and the
		// MRU reordering below keeps the working set at the front — so games
		// that cycle a small set of programs at one PC resolve in a couple of
		// early-exit memcmps and never pay the whole-microMem hash below.

#ifdef mVUcacheTrace
		u64 walkIters = 0;
#endif
		for (auto it = list->begin(); it != list->end(); ++it)
		{
#ifdef mVUcacheTrace
			++walkIters;
#endif
			bool b = mVUcmpProg(mVU, *it[0]);

			if (b)
			{
#ifdef mVUcacheTrace
				mVUCacheTraceObserveWalk(mVU.index, walkIters, /*matched=*/true, /*matchPos=*/walkIters - 1);
#endif
				microProgram* const prog = *it;
				const microBlock* const entry = mVUfindEntry(mVU, *prog, startPC, pState);
				if (!mVUentryReady(mVU, entry))
				{
					if (microProgram* const other = mVUprogForEntry(mVU, *list, *prog, startPC, pState, entry); other != prog)
						return mVUenterProg(mVU, slot, other, startPC, pState);
				}
				quick.block = prog->block[startPC / 8];
				mVUquickInstall(mVU, slot, prog);
				list->erase(it);
				list->push_front(prog);
				return entry ? entry->hostEntry : mVUblockFetch(mVU, startPC, pState);
			}
		}

#ifdef mVUcacheTrace
		mVUCacheTraceObserveWalk(mVU.index, walkIters, /*matched=*/false, /*matchPos=*/0);
#endif
		// Deque miss — only now pay the whole-microMem hash. It keys the
		// cross-PC contentMap (identical microMem dispatched from a different
		// startPC shares one compiled program instead of recompiling) and the
		// on-disk program cache. Trusts the 128-bit xxh3 hash as the identity
		// (no memcmp confirm — collision odds are astronomical and the
		// on-disk cache uses the same key).
		const XXH128_hash_t liveHash = mVUcomputeProgramHash(mVU);
		auto cmIt = mVU.mvuContentMap.find(liveHash);
		if (cmIt != mVU.mvuContentMap.end())
		{
			microProgram* shared = cmIt->second;
			mVUdequePushUnique(list, shared);
			mVU.prog.cleared = 0;
			mVU.prog.isSame  = 1;
			mVU.prog.cur     = shared;
			mVUquickInstall(mVU, slot, shared);
			quick.block      = shared->block[startPC / 8];
			if (quick.block == nullptr)
			{
				// First time this startPC is compiled for the shared program
				// — drop through to mVUblockFetch to build the block.
				void* entryPoint = mVUblockFetch(mVU, startPC, pState);
				return entryPoint;
			}
			return mVUentryGet(mVU, quick.block, startPC, pState);
		}

		// Full in-process miss (per-PC deque + contentMap) — this PC needs a
		// program. VU0 tries hydrating the block graph from the on-disk cache
		// before compiling from scratch. A VU1 program has no image: the
		// chunk store brings its code back routine by routine as it compiles.
		if constexpr (vuIndex == 1)
			mVUvuAotOnNewProgram(mVU);
		if (microProgram* hydrated = (vuIndex == 0) ? mVUProgCache::TryLoadProgram(mVU, liveHash) : nullptr)
		{
			// Same install sequence as the contentMap-hit path above —
			// HydrateProgram registered the program in the contentMap, so
			// from here on it is indistinguishable from a shared program.
			mVUdequePushUnique(list, hydrated);
			mVU.prog.cleared = 0;
			mVU.prog.isSame  = 1;
			mVU.prog.cur     = hydrated;
			mVUquickInstall(mVU, slot, hydrated);
			quick.block      = hydrated->block[startPC / 8];
			if (quick.block == nullptr)
			{
				// The image carried no block for this entry PC — compile it
				// into the hydrated program (the recorder attaches it to the
				// rebuilt persist log as a growth chunk).
				void* entryPoint = mVUblockFetch(mVU, startPC, pState);
				return entryPoint;
			}
			return mVUentryGet(mVU, quick.block, startPC, pState);
		}

		mVU.prog.cleared = 0;
		mVU.prog.isSame  = 1;
		mVU.prog.cur     = mVUcreateProg(mVU, mVU.regs().start_pc/8, liveHash);
		void* entryPoint = mVUblockFetch(mVU,  startPC, pState);
		quick.block      = mVU.prog.cur->block[startPC/8];
		mVUquickInstall(mVU, slot, mVU.prog.cur);
		// Count this deque insertion in the program's refcount.
		// contentMap owns the program; per-PC deques are non-owning refs.
		list->push_front(mVU.prog.cur);
		++mVU.prog.cur->refcount;
		return entryPoint;
	}

	const microBlock* const entry = mVUfindEntry(mVU, *quick.prog, startPC, pState);
	if (!mVUentryReady(mVU, entry))
	{
		if (microProgram* const other = mVUprogForEntry(mVU, *list, *quick.prog, startPC, pState, entry); other != quick.prog)
			return mVUenterProg(mVU, slot, other, startPC, pState);
	}
	mVU.prog.isSame = -1;
	mVU.prog.cur = quick.prog;
	quick.block = mVU.prog.cur->block[startPC / 8];
	return entry ? entry->hostEntry : mVUblockFetch(mVU, startPC, pState);
}

// Read-only fast path: returns the cached block entry on a pure cache hit,
// or nullptr if any compilation, allocation, or full-list comparison is
// required. When nullptr, the caller must open the code cache and call
// mVUsearchProg. Mirrors the bookkeeping mVUsearchProg's hot path performs
// (mVU.prog.cur, quick.block, isSame) so downstream consumers don't see
// stale state on hit. Saves ~12% of CPU thread time by skipping the
// per-dispatch MacroAssembler ctor/dtor + BeginCodeWrite/EndCodeWrite +
// FlushInstructionCache wrapper that mVUopenCodeCache/mVUcloseCodeCache pay.
_mVUt __fi void* mVUlookupProg(u32 startPC, uptr pState)
{
	microVU& mVU = mVUx;
	microProgramQuick& quick = mVU.prog.quick[mVU.regs().start_pc / 8];

	if (!quick.prog)
		return nullptr;

	microBlockManager* block = quick.prog->block[startPC / 8];
	if (!block)
		return nullptr;

	microBlock* pBlock = block->search(mVU, (microRegInfo*)pState);
	if (!pBlock)
		return nullptr;

	mVU.prog.isSame = -1;
	mVU.prog.cur = quick.prog;
	quick.block = block;
	return pBlock->hostEntry;
}

//------------------------------------------------------------------
// Execution Functions
//------------------------------------------------------------------

_mVUt void* mVUexecute(u32 startPC, u32 cycles)
{
	microVU& mVU = mVUx;
	u32 vuLimit = vuIndex ? 0x3ff8 : 0xff8;
	if (startPC > vuLimit + 7)
	{
		DevCon.Warning("microVU%x Warning: startPC = 0x%x, cycles = 0x%x", vuIndex, startPC, cycles);
	}

	mVU.cycles = cycles;
	mVU.totalCycles = cycles;

#ifdef PCSX2_RECOMPILER_TESTS
	// Live-game capture probe — no-op unless PCSX2_VU_CAPTURE_DIR is set.
	// Snapshots microcode + VU memory + entry register state so the
	// program can be replayed in pcsx2-vurunner without booting a game.
	vu_capture::MaybeCapture(static_cast<int>(vuIndex), startPC & vuLimit, cycles,
		mVU.regs().Micro, mVU.microMemSize,
		mVU.regs().Mem, mVU.microMemSize,
		mVU.regs());
#endif

	const u32 maskedPC = startPC & vuLimit;
	const uptr pState = (uptr)&mVU.prog.lpState;

	// A VU1 dispatch the vu-aot tier asked to look at (it returned null from its
	// counting lookup) goes to the full search without a second lookup that
	// would hit.
	void* result = (vuIndex == 1 && mVUvuAotPending()) ? nullptr : mVUlookupProg<vuIndex>(maskedPC, pState);
	if (!result)
	{
		mVUopenCodeCache(mVU);
		if constexpr (vuIndex == 1)
		{
			// The entry state this dispatch searched with. A compile in the
			// search copies the entry state of every block it compiles into
			// lpState, so lpState no longer holds it afterwards.
			alignas(16) microRegInfo key;
			std::memcpy(&key, &mVU.prog.lpState, sizeof(key));
			result = mVUsearchProg<vuIndex>(maskedPC, pState);
			result = mVUvuAotAfterSearch(mVU, maskedPC, (uptr)&key, result);
		}
		else
			result = mVUsearchProg<vuIndex>(maskedPC, pState);
		mVUcloseCodeCache(mVU);
	}

	if (!result)
	{
		DevCon.Error("microVU%d: mVUexecute got NULL block! startPC=0x%04x", vuIndex, startPC);
	}
	// Upper bound is the PHYSICAL end of the rec region (x86end + safe
	// zone), not the x86end reset threshold: a compile session is allowed
	// to overshoot x86end into the safe zone, and blocks landing there must
	// still execute this once — mVUcleanUp resets the cache at this
	// execution's dispatcher exit.
	else if ((u8*)result < mVU.prog.x86start ||
			 (u8*)result >= mVU.prog.x86end + (mVUcacheSafeZone * _1mb))
	{
		DevCon.Error("microVU%d: Block pointer %p OUTSIDE code cache [%p-%p]! startPC=0x%04x",
			vuIndex, result, mVU.prog.x86start, mVU.prog.x86end, startPC);
		result = nullptr;
	}

	return result;
}

_mVUt void mVUcleanUp()
{
	microVU& mVU = mVUx;

	// Cycle accounting (mVU.cycles update + regs().cycle bump) is emitted
	// inline in the dispatcher exit stub — see mVUdispatcherAB; it is not
	// repeated here. The stub runs it BEFORE branching to this reset tail, so
	// even on the cache-exhaustion path regs().cycle is already banked and
	// mVU.cycles below holds the consumed count (not the raw remaining budget).

	// x86ptr is updated in mVUexecute after compilation.
	if ((mVU.prog.x86ptr < mVU.prog.x86start) || (mVU.prog.x86ptr >= mVU.prog.x86end))
	{
		Console.WriteLn(vuIndex ? Color_Orange : Color_Magenta, "microVU%d: Program cache limit reached.", mVU.index);
		mVUreset(mVU, false);
	}
	else if (mVU.placeSlotsUsed >= mVUplaceSlotResetAt)
	{
		Console.WriteLn(Color_Orange, "microVU%d: Placement slot limit reached.", mVU.index);
		mVUreset(mVU, false);
	}
	else if (mVU.progBytes >= mVUprogBytesResetAt)
	{
		Console.WriteLn(vuIndex ? Color_Orange : Color_Magenta, "microVU%d: Program memory limit reached (%d programs).",
			mVU.index, mVU.prog.total);
		mVUreset(mVU, false);
	}
	else
		mVU.prog.x86exitAt = mVU.prog.x86end;

	if (!vuIndex || !THREAD_VU1)
	{
		u32 cycles_passed = std::min(mVU.cycles, 3000) * EmuConfig.Speedhacks.EECycleSkip;
		if (cycles_passed > 0)
		{
			s64 vu0_offset = VU0.cycle - cpuRegs.cycle;
			cpuRegs.cycle += cycles_passed;

			if (!vuIndex)
				VU0.cycle = cpuRegs.cycle + vu0_offset;
			else
				VU0.cycle += cycles_passed;
		}
	}
	mVU.profiler.Print();
}

void* mVUexecuteVU0(u32 startPC, u32 cycles) { return mVUexecute<0>(startPC, cycles); }
void* mVUexecuteVU1(u32 startPC, u32 cycles) { return mVUexecute<1>(startPC, cycles); }
void mVUcleanUpVU0() { mVUcleanUp<0>(); }
void mVUcleanUpVU1() { mVUcleanUp<1>(); }

// Non-template entry points callable from the dispatcher BL. They
// mirror mVUexecute's hot-path body (cycle field set + maskedPC +
// cache lookup) without the slow-path compile fallback. Return
// nullptr on miss; the dispatcher then BLs mVUexecuteVUx for the
// full slow path (which re-runs the cycle set + maskedPC harmlessly
// and then mVUopenCodeCache + mVUsearchProg). Cache hits skip the
// slow-path BL entirely.
//
// Skipping the bounds check that mVUexecute does on its result is
// safe: mVUlookupProg always returns either nullptr or a
// pBlock->hostEntry from a block emitted into the post-dispatcher
// region of the same code cache. The bounds check in mVUexecute
// only fires when the slow-path mVUsearchProg returns an
// out-of-cache pointer; that path still runs through mVUexecute
// here unchanged.
void* mVUlookupProg_VU0(u32 startPC, u32 cycles)
{
	microVU0.cycles      = cycles;
	microVU0.totalCycles = cycles;
	const u32 maskedPC = startPC & 0xff8;
#ifdef PCSX2_RECOMPILER_TESTS
	// The capture probe in mVUexecute only sees a program-cache miss: the
	// dispatcher calls this wrapper first and jumps straight to the compiled
	// block on a hit, which on a settled scene is a handful of dispatches out
	// of thousands. Capturing here sees every dispatch, a miss twice, which
	// reservoir sampling makes harmless.
	vu_capture::MaybeCapture(0, maskedPC, cycles,
		microVU0.regs().Micro, microVU0.microMemSize,
		microVU0.regs().Mem, microVU0.microMemSize,
		microVU0.regs());
#endif
	return mVUlookupProg<0>(maskedPC, (uptr)&microVU0.prog.lpState);
}
void* mVUlookupProg_VU1(u32 startPC, u32 cycles)
{
	microVU1.cycles      = cycles;
	microVU1.totalCycles = cycles;
	const u32 maskedPC = startPC & 0x3ff8;
#ifdef PCSX2_RECOMPILER_TESTS
	vu_capture::MaybeCapture(1, maskedPC, cycles,
		microVU1.regs().Micro, microVU1.microMemSize,
		microVU1.regs().Mem, microVU1.microMemSize,
		microVU1.regs());
#endif
	return mVUlookupProg<1>(maskedPC, (uptr)&microVU1.prog.lpState);
}

#ifdef PCSX2_RECOMPILER_TESTS
// Exposed for the vu_capture replay harness (VuReplay::DumpJitAsm) so it
// doesn't have to include microVU-arm64.h (which has __fi defs that can't
// safely be cross-TU'd). Returns the program-cache range currently in use
// by the named VU.
namespace vu_capture_internal
{
	void GetCompiledRange(int vu_index, const u8** out_start, const u8** out_end)
	{
		const microVU& mVU = (vu_index == 0) ? microVU0 : microVU1;
		*out_start = mVU.prog.x86start;
		*out_end = mVU.prog.x86ptr;
	}
}

// Geometry hooks for the cache-exhaustion regression test
// (mvu_cache_exhaustion_tests.cpp). Same cross-TU pattern as
// vu_capture_internal above.
namespace mvu_test_hooks
{
	// Shrinks prog.x86end — mVUcleanUp's reset threshold — to sit
	// `bytes_after_start` past prog.x86start, so a test can exhaust the code
	// cache with dozens of programs instead of 64 MB worth. The patched value
	// survives mVUreset (only mVUinit derives x86end from SysMemory). Callers
	// must reset the VU block cache after BOTH hooks so the vixl buffer
	// capacity derived from x86end is rebound.
	void ShrinkCacheForTest(int vu_index, size_t bytes_after_start)
	{
		microVU& mVU = vu_index ? microVU1 : microVU0;
		mVU.prog.x86end = mVU.prog.x86start + bytes_after_start;
	}

	// Restores the production geometry (mirrors mVUinit).
	void RestoreCacheGeometry(int vu_index)
	{
		microVU& mVU = vu_index ? microVU1 : microVU0;
		mVU.prog.x86end = (vu_index ? SysMemory::GetVU1RecEnd() : SysMemory::GetVU0RecEnd()) - (mVUcacheSafeZone * _1mb);
	}

	// lpState-protocol probe for mvu_lpstate_invariant_tests.cpp: true iff the
	// VU's carried block-search key (mVU.prog.lpState) is the all-zero state.
	// The protocol contract is "zero after every completed E-bit program";
	// a nonzero value at that point is a leaked mid-program resume key.
	bool LpStateIsZero(int vu_index)
	{
		const microVU& mVU = vu_index ? microVU1 : microVU0;
		const u8* p = reinterpret_cast<const u8*>(&mVU.prog.lpState);
		for (size_t i = 0; i < sizeof(mVU.prog.lpState); ++i)
		{
			if (p[i])
				return false;
		}
		return true;
	}

	// Companion probes for the same test: the cleared latch and quick[] slot
	// occupancy, so the test can assert each step of the invalidation
	// choreography actually took the intended path (survivor vs nuked).
	u32 GetProgCleared(int vu_index)
	{
		const microVU& mVU = vu_index ? microVU1 : microVU0;
		return mVU.prog.cleared;
	}

	bool QuickSlotOccupied(int vu_index, u32 start_pc_bytes)
	{
		const microVU& mVU = vu_index ? microVU1 : microVU0;
		return mVU.prog.quick[(start_pc_bytes / 8) % (mVU.progSize / 2)].prog != nullptr;
	}

	// The per-slot rule the original full-scan mVUclear applied: the slot is
	// dropped iff it holds a program and that program's compiled ranges
	// overlap [addr, addr+size). mvu_clear_occupied_tests.cpp compares what
	// mVUclear actually dropped against this, slot by slot.
	bool QuickSlotWouldDrop(int vu_index, u32 start_pc_bytes, u32 addr, u32 size)
	{
		const microVU& mVU = vu_index ? microVU1 : microVU0;
		const microProgram* p = mVU.prog.quick[(start_pc_bytes / 8) % (mVU.progSize / 2)].prog;
		return p && mVUProgRangesOverlap(p, addr, size);
	}

	u32 QuickSlotCount(int vu_index)
	{
		const microVU& mVU = vu_index ? microVU1 : microVU0;
		u32 n = 0;
		for (u32 i = 0; i < (mVU.progSize / 2); i++)
			n += mVU.prog.quick[i].prog != nullptr;
		return n;
	}

	// The occupancy bitmap mVUclear walks (prog.quickOcc) agrees with the
	// array: bit i is set exactly when quick[i].prog is non-null, for every
	// slot, and no bit is set past the last slot.
	bool QuickOccupancyMatchesScan(int vu_index)
	{
		const microVU& mVU = vu_index ? microVU1 : microVU0;
		const u32 slots = mVU.progSize / 2;
		for (u32 i = 0; i < slots; i++)
		{
			const bool bit = (mVU.prog.quickOcc[i >> 6] >> (i & 63)) & 1;
			if (bit != (mVU.prog.quick[i].prog != nullptr))
				return false;
		}
		for (u32 w = (slots + 63) / 64; w < sizeof(mVU.prog.quickOcc) / sizeof(mVU.prog.quickOcc[0]); w++)
		{
			if (mVU.prog.quickOcc[w])
				return false;
		}
		return true;
	}

	// Offline live-wedge repro knob (vurunner env PCSX2_VU_POISON_LPSTATE_BLOCKTYPE):
	// plants a nonzero blockType into the carried block-search key right before a
	// replay dispatch, presenting the entry block the way a live-carried
	// mid-program resume key (or a savestate-thawed lpState) would — the entry
	// compile then goes through the delay-slot/one-instruction paths
	// (endCount = blockType ? 1 : ...) instead of the normal whole-program scan.
	void PoisonLpStateBlockType(int vu_index, u32 block_type)
	{
		microVU& mVU = vu_index ? microVU1 : microVU0;
		mVU.prog.lpState.blockType = static_cast<u8>(block_type);
	}

	// Resume-dispatch probes (mvu_resume_dispatch_tests.cpp, VE-07).
	void* GetResumeEntry(int vu_index)
	{
		const microVU& mVU = vu_index ? microVU1 : microVU0;
		return mVU.resumeEntry;
	}

	// The oracle for the parked resume: what the full production lookup
	// would resolve for the VU's current TPC + carried lpState. Runs the
	// REAL read-only fast path (mVUlookupProg_VUx). Side effects (cycles
	// stores, prog.cur/isSame/quick refresh) are the same idempotent
	// bookkeeping a real dispatch performs for the same program.
	void* ResolveLookupEntry(int vu_index)
	{
		const u32 tpc_bytes = vuRegs[vu_index & 1].VI[REG_TPC].UL << 3;
		return vu_index ? mVUlookupProg_VU1(tpc_bytes, 0)
		                : mVUlookupProg_VU0(tpc_bytes, 0);
	}
}
#endif

//------------------------------------------------------------------
// Block Fetch / Compile
//------------------------------------------------------------------

void* mVUblockFetch(microVU& mVU, u32 startPC, uptr pState)
{
	pxAssert((startPC & 7) == 0);
	pxAssert(startPC <= mVU.microMemSize - 8);
	startPC &= mVU.microMemSize - 8;

	blockCreate(startPC / 8);
	return mVUentryGet(mVU, mVUblocks[startPC / 8], startPC, pState);
}

//------------------------------------------------------------------
// recMicroVU0 / recMicroVU1
//------------------------------------------------------------------

recMicroVU0 CpuMicroVU0;
recMicroVU1 CpuMicroVU1;

recMicroVU0::recMicroVU0() { m_Idx = 0; IsInterpreter = false; }
recMicroVU1::recMicroVU1() { m_Idx = 1; IsInterpreter = false; }

void recMicroVU0::Reserve()
{
	mVUinit(microVU0, 0);
}
void recMicroVU1::Reserve()
{
	mVUinit(microVU1, 1);
	vu1Thread.Open();
}

void recMicroVU0::Shutdown()
{
	mVUclose(microVU0);
}
void recMicroVU1::Shutdown()
{
	// Reserve opened the VU thread, so it is closed here. Left to vu1Thread's static destructor, the thread exited
	// during static destruction, when statics of other files that its exit uses could already be destroyed.
	if (vu1Thread.IsOpen())
	{
		vu1Thread.WaitVU();
		vu1Thread.Close();
	}
	mVUclose(microVU1);
}

void recMicroVU0::Reset()
{
	mVUreset(microVU0, true);
}

void recMicroVU0::Step()
{
}

void recMicroVU1::Reset()
{
	vu1Thread.WaitVU();
	vu1Thread.Get_MTVUChanges();
	mVUreset(microVU1, true);
}

void recMicroVU0::SetStartPC(u32 startPC)
{
	// Fresh kick: a parked resume must never survive it. The kick selects
	// the quick slot by start_pc and enters at the kicked PC, neither of
	// which the resume path consults (VE-07).
	microVU0.resumeEntry = nullptr;
	mVU0ParkedSpin = 0;
	VU0.start_pc = startPC;
}

#ifdef PCSX2_RECOMPILER_TESTS
namespace mvu_test_hooks
{
	bool g_spinBounceEnabled = true;
	bool g_parkedSyncEnabled = true;
	u64 g_spinBounces[2] = {};
	u64 g_vu0Executes = 0;

	void SetSpinBounceEnabled(bool enabled)
	{
		g_spinBounceEnabled = enabled;
		if (!enabled)
			mVU0ParkedSpin = 0;
	}
	u64 GetSpinBounceCount(int vu_index) { return g_spinBounces[vu_index & 1]; }

	// The COP2 sync stub's copy of the bounce (mVU0ParkedSpin). Off, the
	// stub always calls into C++.
	void SetParkedSyncEnabled(bool enabled)
	{
		g_parkedSyncEnabled = enabled;
		if (!enabled)
			mVU0ParkedSpin = 0;
	}
	u32 GetParkedSpinWord() { return mVU0ParkedSpin; }
	u64 GetVu0ExecuteCount() { return g_vu0Executes; }

	// Writes a memo into the IR block the next compile is copied from — a
	// memo that would bounce every dispatch — so a test can see whether a
	// freshly installed block inherits one.
	void PoisonIrBlockSpinMemo(int vu_index)
	{
		microVU& mVU = vu_index ? microVU1 : microVU0;
		mVU.prog.IRinfo.block.spinState = mVUspinYes;
		mVU.prog.IRinfo.block.spinExitOnEq = 0;
		mVU.prog.IRinfo.block.spinViA = 0;
		mVU.prog.IRinfo.block.spinViB = 0;
	}

	// A standalone microBlockManager for mvu_block_list_tests.cpp. Every
	// block needs an exact match, so it lives on the full-compare list; `key`
	// tells blocks apart (it rides in pState, which the exact compare reads).
	static microBlock BlockListProbeBlock(u32 key)
	{
		microBlock b;
		std::memset(&b, 0, sizeof(b));
		b.pState.needExactMatch = 1;
		b.pState.xgkickcycles = key;
		return b;
	}
	// (the blocks are added through microVU0, which counts them in progBytes)
	static void BlockListUncount(microBlockManager* m) { microVU0.progBytes -= m->getBlockCount() * mVUblockBytes; }
	void* BlockListCreate() { return new microBlockManager(); }
	void BlockListDestroy(void* bm)
	{
		BlockListUncount(static_cast<microBlockManager*>(bm));
		delete static_cast<microBlockManager*>(bm);
	}
	void BlockListReset(void* bm)
	{
		BlockListUncount(static_cast<microBlockManager*>(bm));
		static_cast<microBlockManager*>(bm)->reset();
	}
	const void* BlockListAdd(void* bm, u32 key)
	{
		microBlock b = BlockListProbeBlock(key);
		return static_cast<microBlockManager*>(bm)->add(microVU0, &b);
	}
	const void* BlockListSearch(void* bm, u32 key)
	{
		microBlock b = BlockListProbeBlock(key);
		return static_cast<microBlockManager*>(bm)->search(microVU0, &b.pState);
	}
	u32 BlockListAddedCount(void* bm)
	{
		return static_cast<u32>(static_cast<microBlockManager*>(bm)->getFullListCount());
	}
	u32 BlockListWalkLength(void* bm, bool* end_is_last)
	{
		return static_cast<u32>(static_cast<microBlockManager*>(bm)->testWalkFullList(*end_is_last));
	}
} // namespace mvu_test_hooks
#endif

// A VU0 spin bounce, without entering the recompiler.
//
// mVUemitSpinFF zeroes the cycle budget at the head of a recognized spin
// block while the spin holds, so the block breaks in front of its first
// instruction and writes back exactly what the previous break wrote: the
// same pState into lpState, the same hostEntry into resumeEntry, the same
// flag instances, the same Q, the same TPC. Only the cycle counters move,
// and reaching them costs the dispatch, the entry marshalling, the head,
// the break stub and the exit stub.
//
// The parked resume is what makes the question answerable from here: the
// break parks the block alongside its entry, and mVUclear disarms both on any
// micro-memory write, so the block's encoding is still the one the compiler
// read. The detector runs once per block and its answer is memoized there,
// rather than re-derived, which would put a guest micro-memory read on every
// bounce.
//
// Left to the recompiler under the VU sync gamefixes: their break site also
// stores the block's own cycle count into nextBlockCycles, which the
// encoding does not carry.
static bool mVUspinBounce(microVU& mVU, u32 cycles)
{
#ifdef PCSX2_RECOMPILER_TESTS
	if (!mvu_test_hooks::g_spinBounceEnabled)
		return false;
#endif
	microBlock* const blk = mVU.resumeBlock;
	if (!mVU.resumeEntry || !blk)
		return false;
	if (EmuConfig.Gamefixes.VUSyncHack || EmuConfig.Gamefixes.FullVU0SyncHack)
		return false;

	if (blk->spinState == mVUspinUnknown)
	{
		const mVUSpinLoop spin = mVUdetectSpinLoop(mVU, mVU.regs().VI[REG_TPC].UL << 3);
		blk->spinExitOnEq = spin.exitOnEq;
		blk->spinViA = static_cast<u8>(spin.viA);
		blk->spinViB = static_cast<u8>(spin.viB);
		blk->spinState = spin.found ? mVUspinYes : mVUspinNo;
	}
	if (blk->spinState != mVUspinYes)
		return false;

	const u32 a = mVU.regs().VI[blk->spinViA].US[0];
	const u32 b = blk->spinViB ? mVU.regs().VI[blk->spinViB].US[0] : 0u;
	if (blk->spinExitOnEq ? (a == b) : (a != b))
		return false; // the loop's exit condition holds — run it for real

	// What the break's exit stub banks. The zeroed budget makes the whole
	// grant the consumed count, which is what the EE skip is scaled from.
	// mVU.cycles/totalCycles are not carried: both dispatch entries set them
	// before anything reads them.
	mVU.regs().cycle += cycles;

	if (const u32 skip = EmuConfig.Speedhacks.EECycleSkip)
	{
		const u32 passed = (cycles < 3000u ? cycles : 3000u) * skip;
		cpuRegs.cycle += passed;
		VU0.cycle += passed;
	}

#ifdef PCSX2_RECOMPILER_TESTS
	mvu_test_hooks::g_spinBounces[mVU.index]++;
#endif
	return true;
}

// Publishes the parked spin for the EE's COP2 sync stub, which then
// answers the next syncs itself while the loop holds: the same test of the
// two VI registers mVUspinBounce makes, and the same VU0.cycle advance.
//
// Armed only when mVUspinBounce would bounce the next dispatch for any VI
// values: VU0 runs on this recompiler, a resume is parked on a block known
// to be a spin, recording and the VU sync gamefixes are off, and the EE cycle
// skip is zero (the stub does not scale the EE clock). Everything but the VI
// values is fixed until a disarm: the next Execute, a kick, a micro-memory
// write, or a recompiler reset (taken on every settings change, savestate
// load and recording toggle).
//
// The memo is consulted, never computed, here: the first bounce on a block
// stays in mVUspinBounce, which runs the detector at the TPC the dispatch sees.
static void mVU0ArmParkedSpin()
{
	// The encoding needs every VI offset nonzero (zero means disarmed, and vi0
	// as the second operand), even (bit 0 is the exit sense) and 16 bits wide.
	static_assert(offsetof(VURegs, VI) != 0 && offsetof(VURegs, VI) % 2 == 0 && sizeof(REG_VI) % 2 == 0 &&
					  offsetof(VURegs, VI) + 32 * sizeof(REG_VI) <= 0x10000,
		"mVU0ParkedSpin packs VI byte offsets into 16-bit fields");

	mVU0ParkedSpin = 0;
#ifdef PCSX2_RECOMPILER_TESTS
	if (!mvu_test_hooks::g_spinBounceEnabled || !mvu_test_hooks::g_parkedSyncEnabled)
		return;
#endif
	const microBlock* const blk = microVU0.resumeBlock;
	if (CpuVU0 != &CpuMicroVU0 || !microVU0.resumeEntry || !blk || blk->spinState != mVUspinYes)
		return;
	if (EmuConfig.Speedhacks.EECycleSkip)
		return;
	if (EmuConfig.Gamefixes.VUSyncHack || EmuConfig.Gamefixes.FullVU0SyncHack)
		return;

	const u32 offA = static_cast<u32>(offsetof(VURegs, VI) + blk->spinViA * sizeof(REG_VI));
	const u32 offB = blk->spinViB ? static_cast<u32>(offsetof(VURegs, VI) + blk->spinViB * sizeof(REG_VI)) : 0u;
	mVU0ParkedSpin = offA | (blk->spinExitOnEq ? 1u : 0u) | (offB << 16);
}

void recMicroVU0::Execute(u32 cycles)
{
	// Whatever runs below can move the parked block; re-armed on the way out.
	mVU0ParkedSpin = 0;
#ifdef PCSX2_RECOMPILER_TESTS
	mvu_test_hooks::g_vu0Executes++;
#endif

	VU0.flags &= ~VUFLAG_MFLAGSET;

	if (!(VU0.VI[REG_VPU_STAT].UL & 1))
		return;

	if (!mVUspinBounce(microVU0, cycles))
	{
		VU0.VI[REG_TPC].UL <<= 3;

		// Resume fast path (VE-07): a preceding cycle-budget break parked the
		// breaking block's hostEntry (mVU.cycleBreak); re-enter it directly,
		// skipping mVUlookupProg. Consume-once: every other exit kind (E-bit,
		// T/D/M-bit) leaves the slot empty and takes the full path.
		void* const resume = std::exchange(microVU0.resumeEntry, nullptr);
		if (resume)
			((mVUrecCallResume)microVU0.startFunctResume)(resume, cycles);
		else
			((mVUrecCall)microVU0.startFunct)(VU0.VI[REG_TPC].UL, cycles);
		VU0.VI[REG_TPC].UL >>= 3;
	}

	if (microVU0.regs().flags & 0x4)
	{
		microVU0.regs().flags &= ~0x4;
		hwIntcIrq(6);
	}

	mVU0ArmParkedSpin();
}

void recMicroVU1::SetStartPC(u32 startPC)
{
	// Fresh kick disarms the parked resume — see recMicroVU0::SetStartPC.
	microVU1.resumeEntry = nullptr;
	VU1.start_pc = startPC;
}

void recMicroVU1::Step()
{
}

#ifdef PCSX2_RECOMPILER_TESTS
namespace mvu_test_hooks
{
	// Dispatches of VU1 that ended on a cycle-budget break (a program cut short and parked to
	// resume), counted in every test build.
	static std::atomic<u64> g_vu1Stops{0};
	u64 GetVu1Stops() { return g_vu1Stops.load(std::memory_order_relaxed); }

	ProgramMemory GetProgramMemory(u32 vu)
	{
		const microVU& mVU = vu ? microVU1 : microVU0;
		ProgramMemory m;
		m.bytes = mVU.progBytes;
		m.programs = mVU.mvuContentMap.size() + mVU.mvuOrphanedProgs.size();
		m.resetAt = mVUprogBytesResetAt;
		m.programBytes = sizeof(microProgram);
		m.blockBytes = mVUblockBytes;
		return m;
	}
} // namespace mvu_test_hooks
#endif

#if defined(PCSX2_RECOMPILER_TESTS) && defined(__linux__)
#include <linux/perf_event.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace mvu_test_hooks
{
	// In-game VU1 retired-instruction count (pcsx2-eerunner --count-vu1-ins):
	// user-mode instructions the thread that runs VU1 retires between entering
	// and leaving recMicroVU1::Execute, summed: the dispatch, the program, any
	// compile it triggers (a tier-up included) and the exit, but not the MTVU
	// thread's idle spinning. Each dispatch includes a fixed overhead from the
	// two counter reads. Linux, test builds; a counter that cannot be opened
	// counts 0.
	static std::atomic<bool> g_vu1InsCount{false};
	static std::atomic<u64> g_vu1Ins{0}, g_vu1InsDispatches{0};

	void EnableVu1InstructionCount(bool on) { g_vu1InsCount.store(on, std::memory_order_relaxed); }
	void GetVu1InstructionCount(u64& instructions, u64& dispatches)
	{
		instructions = g_vu1Ins.load(std::memory_order_relaxed);
		dispatches = g_vu1InsDispatches.load(std::memory_order_relaxed);
	}

	static u64 ReadThreadInstructions()
	{
		static thread_local int fd = -2;
		if (fd == -2)
		{
			perf_event_attr attr = {};
			attr.type = PERF_TYPE_HARDWARE;
			attr.size = sizeof(attr);
			attr.config = PERF_COUNT_HW_INSTRUCTIONS;
			attr.exclude_kernel = 1;
			attr.exclude_hv = 1;
			fd = static_cast<int>(syscall(SYS_perf_event_open, &attr, 0, -1, -1, 0));
		}
		u64 v = 0;
		if (fd < 0 || read(fd, &v, sizeof(v)) != static_cast<ssize_t>(sizeof(v)))
			return 0;
		return v;
	}
} // namespace mvu_test_hooks
#endif

void recMicroVU1::Execute(u32 cycles)
{
	if (!THREAD_VU1)
	{
		if (!(VU0.VI[REG_VPU_STAT].UL & 0x100))
			return;
	}
	// vu-aot: after the tripwire has gone off, regions built without the sticky byte of STATUS are
	// rebuilt: nothing of VU1's is running here, on any thread, so the reset is safe.
	mVUvuAotRebuildIfDue();
	VU1.VI[REG_TPC].UL <<= 3;
#ifdef PCSX2_RECOMPILER_TESTS
	vu1_trace::Entry* trace = vu1_trace::g_enabled.load(std::memory_order_relaxed)
		? vu1_trace::begin('r', VU1.VI[REG_TPC].UL, cycles)
		: nullptr;
#if defined(__linux__)
	const bool countIns = mvu_test_hooks::g_vu1InsCount.load(std::memory_order_relaxed);
	const u64 ins0 = countIns ? mvu_test_hooks::ReadThreadInstructions() : 0;
#endif
#endif
	// Resume fast path — see recMicroVU0::Execute (VE-07).
	void* const resume = std::exchange(microVU1.resumeEntry, nullptr);
	if (resume)
		((mVUrecCallResume)microVU1.startFunctResume)(resume, cycles);
	else
		((mVUrecCall)microVU1.startFunct)(VU1.VI[REG_TPC].UL, cycles);
	VU1.VI[REG_TPC].UL >>= 3;
#ifdef PCSX2_RECOMPILER_TESTS
	if (microVU1.resumeEntry)
		mvu_test_hooks::g_vu1Stops.fetch_add(1, std::memory_order_relaxed);
	vu1_trace::finish(trace);
#if defined(__linux__)
	if (countIns)
	{
		mvu_test_hooks::g_vu1Ins.fetch_add(mvu_test_hooks::ReadThreadInstructions() - ins0, std::memory_order_relaxed);
		mvu_test_hooks::g_vu1InsDispatches.fetch_add(1, std::memory_order_relaxed);
	}
#endif
#endif

	if (microVU1.regs().flags & 0x4 && !THREAD_VU1)
	{
		microVU1.regs().flags &= ~0x4;
		hwIntcIrq(7);
	}
}

void recMicroVU0::Clear(u32 addr, u32 size)
{
	mVUclear(microVU0, addr, size);
}
void recMicroVU1::Clear(u32 addr, u32 size)
{
	mVUclear(microVU1, addr, size);
}

void recMicroVU1::ResumeXGkick()
{
	if (!(VU0.VI[REG_VPU_STAT].UL & 0x100))
		return;
	((mVUrecCallXG)microVU1.startFunctXG)();
}

//------------------------------------------------------------------
// COP2 Macro-Mode State Helpers
//------------------------------------------------------------------
// Ports x86 setupMacroOp / endMacroOp's microVU0-state work (microVU_Macro.inl
// lines 26, 33-36, 42-58, 84, 102-103). Lives here because microVU0 + its
// regAlloc/prog/code/cop2 fields are only fully visible inside microVU-arm64.cpp
// (microVU_Lower-arm64.inl is #include'd from microVU-arm64.h with file-local
// static emitters — including them in iCOP2-arm64.cpp would require pulling
// in the full header context).
//
// setupMacroOp_arm64 / endMacroOp_arm64 in iCOP2-arm64.cpp call into these
// after the existing sync + flag denorm/norm work; mode bits and eeinstInfo
// (g_pCurInstInfo->info) come from the caller.

void mVUmacroSetupCOP2State(int mode, u32 eeinstInfo)
{
	microVU0.regAlloc->reset(true);
	microVU0.cop2 = 1;
	microVU0.prog.IRinfo.curPC = 0;
	microVU0.code = cpuRegs.code;
	std::memset(&microVU0.prog.IRinfo.info[0], 0, sizeof(microVU0.prog.IRinfo.info[0]));

	if ((mode & 0x08) && (!CHECK_VU_FLAGHACK || (eeinstInfo & EEINST_COP2_CLIP_FLAG)))
	{
		microVU0.prog.IRinfo.info[0].cFlag.write     = 0xff;
		microVU0.prog.IRinfo.info[0].cFlag.lastWrite = 0xff;
	}
	if ((mode & 0x10) && (!CHECK_VU_FLAGHACK || (eeinstInfo & EEINST_COP2_STATUS_FLAG)))
	{
		microVU0.prog.IRinfo.info[0].sFlag.doFlag      = true;
		microVU0.prog.IRinfo.info[0].sFlag.doNonSticky = true;
		microVU0.prog.IRinfo.info[0].sFlag.write       = 0;
		microVU0.prog.IRinfo.info[0].sFlag.lastWrite   = 0;
	}
	if ((mode & 0x10) && (!CHECK_VU_FLAGHACK || (eeinstInfo & EEINST_COP2_MAC_FLAG)))
	{
		microVU0.prog.IRinfo.info[0].mFlag.doFlag = true;
		microVU0.prog.IRinfo.info[0].mFlag.write  = 0xff;
	}
}

void mVUmacroEndCOP2State()
{
	// regAlloc writebacks happened inside the per-op adapter (while x19 still
	// held &VU0). The only cleanup needed here is clearing the map state.
	microVU0.cop2 = 0;
	microVU0.regAlloc->reset(false);
}

#ifdef PCSX2_RECOMPILER_TESTS
// EE-SRA 3 Arm C invariant probe: is host GPR `hostreg` in the VI allocation
// pool under the given mode? Macro-mode (cop2) COP2 lower ops emit INLINE in
// EE blocks — no dispatcher save wraps them — so the cop2 pool must exclude
// x26/x27, which host the REEPIN_V1/REEPIN_A0 EE pin mirrors. Today's 12
// macro-routed ops allocate at most two VI slots (first-fit lands on x14/x15),
// so a violation is LATENT until an emitter grows a third allocation; this
// probe pins the invariant directly instead of waiting for that. reset() is
// data-only (no emission), and the trailing reset(false) restores the
// micro-mode pool, mirroring mVUmacroEndCOP2State.
bool mVUTestProbe_VIPoolUsable(int hostreg, bool cop2mode)
{
	microVU0.regAlloc->reset(cop2mode);
	const bool usable = microVU0.regAlloc->isUsableGPR(hostreg);
	microVU0.regAlloc->reset(false);
	return usable;
}

// SL-13 twin: is host NEON reg q<hostreg> in the VF allocation pool under
// cop2mode? Macro mode must exclude q25/q26 (EE clamp-constant broadcasts).
bool mVUTestProbe_NeonPoolUsable(int hostreg, bool cop2mode)
{
	microVU0.regAlloc->reset(cop2mode);
	const bool usable = microVU0.regAlloc->isUsableNeon(hostreg);
	microVU0.regAlloc->reset(false);
	return usable;
}

// waitMTVU stub-shape probe: returns the emitted VU1-sync thunk entry
// (mVU.waitMTVU, generated once by mVUgenerateDispatchers) for VU `index`.
// mVUaddrFix branches to this thunk when VU0/COP2 touches VU1 register space
// under MTVU; a bare Ret here makes vu1Thread.WaitVU() a silent no-op (a data
// race). Tests scan the emitted words to assert it actually calls out.
const u8* mVUTestProbe_WaitMTVUStub(int index)
{
	return (index ? microVU1 : microVU0).waitMTVU;
}

// The options sentinel the on-disk program cache keys its entries on, rebuilt
// from the config as it stands now. Tests flip one setting and read it back to
// see whether that setting reaches the key.
void mVUTestProbe_OptionsSentinel(int index, u64& lo, u64& hi)
{
	microVU& mVU = index ? microVU1 : microVU0;
	mVUbuildOptionsSentinel(mVU);
	lo = mVU.optionsSentinel.low64;
	hi = mVU.optionsSentinel.high64;
}

int mVUTestProbe_ModelStubCount()
{
	return mVUModelStubCount;
}

const u8* mVUTestProbe_ModelStub(int index, int stub)
{
	if (stub < 0 || stub >= mVUModelStubCount)
		return nullptr;
	return (index ? microVU1 : microVU0).modelStubs[stub];
}

const void* mVUTestProbe_ModelStubTarget(int index, int stub)
{
	if (stub < 0 || stub >= mVUModelStubCount)
		return nullptr;
	return mVUModelStubTarget(stub, index).fn;
}

int mVUTestProbe_ModelStubVecEnd(int index, int stub)
{
	if (stub < 0 || stub >= mVUModelStubCount)
		return -1;
	return mVUModelStubTarget(stub, index).vecEnd;
}
#endif

// COP2 macro-mode emit adapters. The 12 mVU_* emitters in microVU_Lower-arm64.inl
// are file-static (the .inl is #include'd here), so iR5900Misc-arm64.cpp can't
// take their address. Each adapter runs the standard pass1+pass2 dispatch x86
// uses in REC_COP2_mVU0 (microVU_Macro.inl:127-133): when mode bit 0x04 is set,
// run pass1 (analyze) first, then pass2 (codegen) unless the analysis flagged
// the op as NOP; otherwise run pass2 directly.
//
// gprVUState (x19) bridging: the mVU emitters address VURegs via x19 = &VU0,
// but the EE recompiler pins x19 to RFASTMEMBASE for the whole block. We
// rebase x19 = RVU0 (x24, which the EE rec already loaded with &VU0) before
// the mVU emit, then reload x19 from vtlbdata.fastmem_base afterward so any
// subsequent fastmem ldr/str in the EE block keeps working.
// Ceiling of the per-op VF footprint of the 12 macro-routed emitters: a
// fresh reset(cop2mode) allocates NEON first-fit from Q0 (no preload in
// macro mode), and the routed ops are all 1-VF + 1-2-VI class, so Q0-Q3 is
// generous. mVUmacroEmitEpilogue asserts the actual watermark against this
// so a deeper future op fails loudly in Devel instead of silently
// clobbering a cached EE value the narrowed eviction kept live.
static constexpr int kMacroVFEvictHighWater = 4;

static void mVUmacroEmitPrologue(bool mayEmitCCall)
{
	// Evict the slice of the EE register cache the mVU emit can actually
	// touch. The cop2-mode mVU pools are VI = {x14, x15, x28} (reset(true)
	// gates out x26/x27 — EE pin homes) and VF = Q0.. first-fit (see
	// kMacroVFEvictHighWater); the EE-allocatable GPRs are {x0-x7, x14,
	// x15, x28}, so x0-x7 and the NEON slots above the watermark stay
	// cached across the macro op. The EE recompiler keeps GPR/NEON values
	// cached across instruction boundaries and there is no cross-allocator
	// coordination on arm64 (clearRegCOP2/clearGPRCOP2 are stubs), so
	// everything the emit CAN touch must be freed+written-back here.
	//
	// Exception: when the op can emit a C call (mVUaddrFix's waitMTVU seam
	// on the VU0-reads-VU1-regs path, memory-class ops under THREAD_VU1),
	// the callee clobbers the full caller-saved set — x0-x7 included — so
	// fall back to the old full eviction.
	if (mayEmitCCall)
	{
		_freeArm64GPRregs();
		_freeNEONregs();
	}
	else
	{
		_freeArm64GPR(14);
		_freeArm64GPR(15);
		_freeArm64GPR(28);
		for (int i = 0; i < kMacroVFEvictHighWater; i++)
			_freeNEONreg(i);
	}

	armAsm->Mov(gprVUState, RVU0);
}

static void mVUmacroEmitEpilogue()
{
	// Tripwire for the narrowed eviction above: every NEON slot the emit
	// allocated must be inside the evicted window. (The VI side is
	// structurally pool-limited to {x14, x15, x28} — pinned by
	// EeVu0Cop2Macro.MacroModeVIPoolExcludesEEPinHosts.)
	pxAssertMsg(microVU0.regAlloc->getNeonWatermark() <= kMacroVFEvictHighWater,
		"COP2 macro emit allocated past the narrowed EE-cache eviction window");

	if (CHECK_FASTMEM)
	{
		armMoveAddressToReg(RSCRATCHADDR, &vtlb_private::vtlbdata.fastmem_base);
		armAsm->Ldr(RFASTMEMBASE, a64::MemOperand(RSCRATCHADDR));
	}
}

// mayEmitCCall: memory-class ops route addresses through mVUaddrFix, whose
// VU0-reads-VU1-regs path emits the waitMTVU call under THREAD_VU1 — the
// prologue must full-evict for those (see mVUmacroEmitPrologue). Reg-class
// ops emit no calls.
#define MVU_MACRO_EMIT_ADAPTER(opname, mayEmitCCall)                   \
	void mVUmacroEmit_##opname(int mode)                               \
	{                                                                  \
		mVUmacroEmitPrologue(mayEmitCCall);                            \
		if (mode & 0x04)                                               \
		{                                                              \
			mVU_##opname(microVU0, 0);                                 \
			if (!microVU0.prog.IRinfo.info[0].lOp.isNOP)               \
				mVU_##opname(microVU0, 1);                             \
		}                                                              \
		else                                                           \
		{                                                              \
			mVU_##opname(microVU0, 1);                                 \
		}                                                              \
		/* Writebacks MUST happen while x19 still holds &VU0 — the    \
		 * epilogue restores x19 to RFASTMEMBASE and any later store  \
		 * via mVUstateMem would land in fastmem garbage.             \
		 * Arm64 regAlloc has no x86-style cross-op VI preservation,  \
		 * so flushAll vs flushPartialForCOP2 is correctness-required.*/ \
		microVU0.regAlloc->flushAll(true);                             \
		mVUmacroEmitEpilogue();                                        \
	}

MVU_MACRO_EMIT_ADAPTER(LQI,   THREAD_VU1)
MVU_MACRO_EMIT_ADAPTER(SQI,   THREAD_VU1)
MVU_MACRO_EMIT_ADAPTER(LQD,   THREAD_VU1)
MVU_MACRO_EMIT_ADAPTER(SQD,   THREAD_VU1)
MVU_MACRO_EMIT_ADAPTER(MTIR,  false)
MVU_MACRO_EMIT_ADAPTER(MFIR,  false)
MVU_MACRO_EMIT_ADAPTER(ILWR,  THREAD_VU1)
MVU_MACRO_EMIT_ADAPTER(ISWR,  THREAD_VU1)
MVU_MACRO_EMIT_ADAPTER(RNEXT, false)
MVU_MACRO_EMIT_ADAPTER(RGET,  false)
MVU_MACRO_EMIT_ADAPTER(RINIT, false)
MVU_MACRO_EMIT_ADAPTER(RXOR,  false)

#undef MVU_MACRO_EMIT_ADAPTER

//------------------------------------------------------------------
// On-disk program cache implementation — single-TU inclusion to share the
// mVU header context. See microVU_ProgCache-arm64.inl for the rationale.
//------------------------------------------------------------------
#include "microVU_ProgCache-arm64.inl"

//------------------------------------------------------------------
// Persisted-JIT relocation recorder + block-graph serializer — same
// single-TU inclusion pattern (needs mVUcreateProg / mVUcomputeProgramHash
// and the TU-local mVUopenCodeCache / mVUcloseCodeCache).
//------------------------------------------------------------------
#include "microVU_Persist-arm64.inl"

//------------------------------------------------------------------
// The VU1 chunk store's records in the pack: needs the fixup forms and the
// patcher above.
//------------------------------------------------------------------
#include "microVU_ChunkPack-arm64.inl"

//------------------------------------------------------------------
// vu-aot live tier — tier-up policy and the glue between microVU's
// program/block manager and vu-aot's regions. Same single-TU inclusion
// pattern (it needs microVU's program and block types, mVUblockFetch and the
// code-cache open/close that are TU-local).
//------------------------------------------------------------------
#include "vuaot/microVU_VuAot-arm64.inl"

//------------------------------------------------------------------
// Save State
//------------------------------------------------------------------

bool SaveStateBase::vuJITFreeze()
{
	if (IsSaving())
		vu1Thread.WaitVU();

	Freeze(microVU0.prog.lpState);
	Freeze(microVU1.prog.lpState);
	return IsOkay();
}

//------------------------------------------------------------------
// Crash post-mortem (RecCrashReport-arm64.h)
//------------------------------------------------------------------
// RecCrashReport-arm64.cpp, the post-mortem, is the only caller of this, and it
// is Linux only -- as is VuBlockScan, the model these readers fill in. So this
// is Linux only too; the declarations stay for every platform.
#if defined(__linux__)

uptr RecCrashReport::VuBlocksStart(int vu)
{
	return reinterpret_cast<uptr>((vu ? microVU1 : microVU0).prog.x86start);
}

// The block running a host pc, from the extent each compile records
// (microBlock::extent): the innermost block of the program being run whose
// extent holds the pc; failing that, of any other program of this VU; failing
// that, the nearest entry below the pc in the program being run. The window
// comes from the program named. Reads microVU's program and block lists, on
// the thread that builds them, which was running microVU code and not
// changing them.
namespace
{
	template <typename F>
	void ForEachVuBlock(const microProgram& prog, F&& f)
	{
		for (u32 i = 0; i < mProgSize / 2; i++)
		{
			microBlockManager* const manager = prog.block[i];
			if (!manager)
				continue;
			manager->forEachBlock([&](const microBlock& block) {
				RecCrashReport::VuBlock b;
				b.host_start = reinterpret_cast<uptr>(block.x86ptrStart);
				b.host_size = mVUBlockExtent::HostBytes(block.extent);
				b.guest_pc = static_cast<u16>(i * 8);
				b.guest_pairs = static_cast<u16>(mVUBlockExtent::GuestPairs(block.extent));
				if (b.host_start)
					f(b);
			});
		}
	}

	// The block's words from the program's copy of micro memory. The copy holds
	// the program's ranges, [start, end) in bytes; an end of -1 is a range still
	// open, not copied yet.
	void CopyProgramCode(const microProgram& prog, RecCrashReport::VuHit* hit)
	{
		hit->program_code_mask = 0;
		if (!prog.ranges)
			return;
		for (u32 i = 0; i < RecCrashReport::kMaxCodeWords; i++)
		{
			const u32 addr = hit->block.guest_pc + i * 4u;
			if (addr / 4 >= mProgSize)
				break;
			for (const microRange& r : *prog.ranges)
			{
				if (r.end >= 0 && static_cast<s64>(addr) >= r.start && static_cast<s64>(addr) + 4 <= r.end)
				{
					hit->program_code[i] = prog.data[addr / 4];
					hit->program_code_mask |= 1u << i;
					break;
				}
			}
		}
	}

	void ScanVuProgram(const microProgram& prog, uptr host_pc, RecCrashReport::VuHit* hit)
	{
		RecCrashReport::VuBlockScan scan(host_pc);
		ForEachVuBlock(prog, [&](const RecCrashReport::VuBlock& b) { scan.Add(b); });
		hit->program = prog.idx;
		hit->program_start = prog.startPC;
		hit->found = scan.Best(&hit->block);
		hit->contains = scan.Contains();
		scan.FillWindow(hit);
		if (hit->found)
			CopyProgramCode(prog, hit);
	}

	bool VuProgramContains(const microProgram& prog, uptr host_pc)
	{
		bool contains = false;
		ForEachVuBlock(prog, [&](const RecCrashReport::VuBlock& b) {
			if (b.host_size && host_pc - b.host_start < b.host_size)
				contains = true;
		});
		return contains;
	}
} // namespace

void RecCrashReport::FindVuBlock(int vu, uptr host_pc, VuHit* hit)
{
	microVU& mVU = vu ? microVU1 : microVU0;
	const microProgram* const cur = mVU.prog.cur;
	if (cur)
	{
		hit->current_program = cur->idx;
		ScanVuProgram(*cur, host_pc, hit);
		if (hit->contains)
			return;
	}

	// Code of another program: a link into a program that is not the current
	// one, or a current program that was not updated.
	for (u32 i = 0; i < mProgSize / 2; i++)
	{
		const microProgramList* const list = mVU.prog.prog[i];
		if (!list)
			continue;
		for (const microProgram* prog : *list)
		{
			if (prog && prog != cur && VuProgramContains(*prog, host_pc))
			{
				*hit = VuHit{};
				hit->current_program = cur ? cur->idx : -1;
				ScanVuProgram(*prog, host_pc, hit);
				return;
			}
		}
	}
}

#endif // defined(__linux__)
