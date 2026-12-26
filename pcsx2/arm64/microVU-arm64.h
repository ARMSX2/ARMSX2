// SPDX-FileCopyrightText: 2026 yaps2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

//#define mVUlogProg // Dumps MicroPrograms to \logs\*.html
//#define mVUprofileProg // Shows opcode statistics in console

#include <deque>
#include <algorithm>
#include <memory>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <arm_neon.h>
#include <cstring>
#include "Common.h"
#include "VU.h"
#include "MTVU.h"
#include "GS.h"
#include "Gif_Unit.h"
#include "iR5900-arm64.h"
#include "EECycleRate.h"
#include "VuPackedAdd.h"
#include "vuaot/VuAotKernels.h"
#include "R5900OpcodeTables.h"
#include "common/Perf.h"

#include "microVU_Misc-arm64.h"
#include "VuFmacFlags-arm64.h"
#include "EeFpuModelCall-arm64.h"
#include "VuEfuModel.h"
#include "VuMulBand.h"
#include "microVU_Persist-arm64.h"
#include "microVU_ChunkStore-arm64.h"
#include "microVU_JumpTable-arm64.h"
#include "vuaot/VuAotMvuTrace.h"

#ifndef XXH_versionNumber
#define XXH_STATIC_LINKING_ONLY 1
#define XXH_INLINE_ALL 1
#include "xxhash.h"
#endif

// Bump on any change to the arm64 mVU emitter that invalidates previously-cached
// (in-process or on-disk) program identity. Mixed into every contentHash so
// stale artifacts can't be reused after a codegen shape change.
//
// History:
//   1 — initial options sentinel (codegen constexprs + clamp modes
//       + speedhacks + FPCR).
//   2 — mixed in helper-table layout hash so the on-disk cache
//       invalidates atomically when the helper ABI shape changes.
//   3 — dropped helperTableLayoutHash from the options sentinel
//       (sentinel layout shrank; every contentHash changes).
//   5 — mVUclamp2 sign-preserving clamp selects a 2-row bounds table
//       (single-lane clamps only lane 0, x86 parity); sign-mode
//       emissions change shape (AX-02).
//   6 — lane-indexed FMUL broadcast fold made unconditional (AX-14):
//       broadcast-multiply emission changed shape (scratch Dup + 4-lane
//       FMUL -> by-element FMUL on the raw source reg); the experiment's
//       sentinel byte was retired in the same change.
//   7 — condEvilBranch ported (conditional branch in a branch delay slot
//       now emits the badBranch/evilBranch target-select sequence that
//       the arm64 port had dropped — MGS2 VU0 solver hang); pre-fix
//       payloads compiled the broken shape and must not be rehydrated.
//   8 — hot microVU scalars (divFlag/branch/cycles/…) moved adjacent to
//       the flag block and addressed as [gprMVUFlag, #imm] via
//       mVUfieldMem instead of per-site absolute materialization; every
//       block that touches them changes shape, and payloads bake the
//       field offsets, which the move changed.
//   9 — IBcc condition carry (doBranchCondCarry): the condition computes
//       into a pool temp and condBranch's tail Cmps it directly instead
//       of reloading mVU.branch with Ldrsh; conditional-branch blocks
//       change shape.
//  10 — inline jump-cache probe in normJumpCompile: JR/JALR tails probe
//       jc.prog vs prog.quick[].prog inline and Br to the cached
//       hostEntry on a hit, only falling into mVUbackupRegs + the
//       mVUcompileJIT C call on a miss; indirect-jump blocks change
//       shape.
//  11 — resume-aware dispatch (VE-07): mVUtestCycles' budget-break exit
//       BLs copyPLStateResume (new stub id) which additionally parks the
//       breaking block's hostEntry in mVU.resumeEntry; the next dispatch
//       consumes it and skips mVUlookupProg. Block insn count is
//       unchanged but the recorded stub fixup id is new.
//  12 — exit-stub gprF re-save removed (VE-03): the two defensive
//       compile-failed guards (normJumpCompile null-return, condBranch
//       badBranch null jumpAddr) now emit a 5-insn inline flag backup
//       before jumping to exitFunct; blocks carrying those guards change
//       shape.
//  13 — VU0 spin-wait fast-forward (mVUemitSpinFF): blocks matching the
//       all-NOP VI-branch spin shapes gain a head sequence (VI compare +
//       conditional mVU.cycles zeroing ahead of mVUtestCycles) that
//       consumes the whole remaining grant while the spin holds; spin
//       blocks change shape.
//  14 — mVUsetupFlags omits status-flag register self-moves at block links
//       (getFlagReg(i) == gprF[i], so an identity ring phase was emitting
//       up to four no-op ORRs; vixl keeps Mov(Wd,Wd) because the 32-bit
//       move clears bits 63:32); pre-elision link shapes must not be
//       rehydrated.
//  15 — E-bit flag validity (mVU.needFlagFinalize): a block reaching a
//       program end now emits its tail FMAC's flag writes instead of
//       eliding them, so mVUendProgram finalises a written ring instance;
//       every block ending in an E-bit changes shape.
//  16 — mVUupdateFlags packs sign+zero with one SLI/AND/ADDV against a
//       mVUglob-resident weight vector instead of two literal-pool movemask
//       chains, and folds AND_XYZW/SHIFT_XYZW into that vector. Every
//       flag-writing FMAC changes shape, and the emitted [x25, #imm] weight
//       offsets only exist in mVUglob layouts carrying macWeights.
//  17 — MADD/MSUB and the A-forms drop the mVUclamp3 on the product ahead
//       of the accumulate; only shapes compiled under vuClampMode:2 change.
//  18 — RSQRT's zero path ORs its D/I into divFlag instead of assigning over
//       it, so the sign test's I survives. Only RSQRT changes shape.
//  19 — the console-exact VU models. Every divide-unit block changes shape at
//       any mode: the zero-divisor Q is built with one MVNI, the zero tests
//       read the exponent field, and the denormal flush is emitted only where
//       the unit's own FPCR clears FZ. So does every FMAC: macWeights gains a
//       variant dimension, moving every weight load's [x25, #imm], and the I
//       immediate is stored unclamped. At vuClampMode 4 a flag-writing multiply
//       adds its MAC U predicate ahead of the operand clamp, every FMAC adds
//       MAC O and the 0x7FFFFFFF substitution it feeds (so a flag-dead FMAC
//       changes shape too), ADD and SUB mask their operands through the guard
//       mask, and the divide unit and all thirteen EFU ops become out-of-line
//       model calls.
//  20 — the zero-divisor Q is 0x7FFFFFFF from vuClampMode 3 and maxvals below,
//       so DIV and RSQRT carry the signbit/maxvals pair again at modes 0-2.
//  21 — an operand clamp reads the register a clone-write copy was about to
//       fill and the copy goes, so a clamped FMAC on a cached VF is a word
//       shorter.
//  22 — the clamp bounds are register-resident: every mVUclamp1 drops its two
//       Ldrs, the block gains an Ldp at its entry, and q25/q26 leave the VF
//       pool in micro mode as well, moving what the allocator hands out.
//  23 — the EE FPU / EFU model calls reach their target through a stub in
//       mVU.cache instead of spilling at the site, so every block carrying
//       one is 22 instructions shorter and records a stub fixup id.
//  24 — ILW and ILWR add their lane offset to the address at the width
//       mVUaddrFix answered in, so VU0's window onto VU1's registers no
//       longer loses the top half of its offset.
//  25 — VU1's data memory is a fixed distance from gprVUState, so a VU1 load
//       or store drops its VURegs::Mem load and carries the distance in its
//       own displacement; a constant address off vi00 drops the whole chain.
//  26 — LQD and SQD off a vi00 base take the same pre-decrement as every
//       other base, so on VU1 they lose the fixed address the else-clause
//       answered and gain the step and mVUaddrFix.
//  27 — ILW and ILWR read the lane their dest field's two-bit code names
//       rather than the first bit set in it, so every multi-lane field but
//       xy, xz, yzw and xyzw carries a different offset.
//  28 — a VU1 program ending on the E bit under MTVU branches to an exit
//       entry that raises the interrupt, so each of those ends loses the
//       four instructions an absolute call to mVUEBit took.
//  29 — no emitted shape changes; the options sentinel now records
//       THREAD_VU1, and the bump evicts the caches recorded while it could
//       not tell an MTVU run from a run without it.
//  30 — CLIP packs its six comparison results with one UZP1 and a weighted
//       ADDV instead of moving each lane to a GPR, so the op loses nine
//       instructions and mVUglob gains the weight vector they read.
//  31 — block-start VF preloads are queued and emitted together, so a pair
//       one VF apart loads with one Ldp and the VI preloads no longer sit
//       between them.
//  32 — a three-lane partial write keeps its own slot and takes the one lane
//       it did not write from the other cached copy, one Ins in place of the
//       two mVUmergeRegs emitted in the other direction.
//  33 — the block-link flag queue reorder opens with whichever whole-vector
//       shuffle gets the most lanes right rather than always a copy, and an
//       identity reorder no longer loads and stores the queue unchanged.
//  34 — the single-lane result clamp chains both bounds through the scratch
//       and writes lane 0 once, dropping the writeback between them.
//  35 — the sign-preserving clamp's two bounds sit next to each other in
//       mVUglob, so the row it selects arrives in one Ldp rather than a load
//       in front of each min.
//  36 — an FMAC body takes the clone-write fold for every operand it clamps
//       before it emits any of the clamps, so the second and third operand's
//       copies fold as well as the first's.
//  37 — the accumulator copy a two-step FMAC makes for its own accumulate is
//       offered to that fold too, which takes it wherever the step's clamp
//       rewrites every lane of it.
//  38 — mVUtestCycles' budget-break exit is one shared stub reached by B,
//       carrying the block pointer and the resume PC, instead of the block
//       pointer, a call and mVUendProgram(0) inline in every block.
//  39+ — not recorded here; `git log -L` on the constant below lists every bump.
static constexpr u32 kMvuCompilerAbiVersion = 80;

// Hash/equality functors for XXH128_hash_t — let std::unordered_map<XXH128_hash_t, …>
// work without a wrapping struct. low64 already carries the well-mixed half of
// the xxh3 output, so XORing in high64 is plenty for the bucket index; the map
// resolves collisions by ::operator== on the full 128 bits.
struct MvuContentHashHash
{
	size_t operator()(const XXH128_hash_t& h) const noexcept
	{
		return static_cast<size_t>(h.low64 ^ h.high64);
	}
};

struct MvuContentHashEq
{
	bool operator()(const XXH128_hash_t& a, const XXH128_hash_t& b) const noexcept
	{
		return a.low64 == b.low64 && a.high64 == b.high64;
	}
};

// Forward declarations
class microBlockManager;

//------------------------------------------------------------------
// IR structures — platform-independent, kept in sync with x86/microVU_IR.h.
//------------------------------------------------------------------

struct regCycleInfo
{
	u8 x : 4;
	u8 y : 4;
	u8 z : 4;
	u8 w : 4;
};

union alignas(16) microRegInfo
{
	struct
	{
		union
		{
			struct
			{
				u8 needExactMatch;
				u8 flagInfo;
				u8 q;
				u8 p;
				u8 xgkick;
				u8 viBackUp;
				u8 blockType;
				u8 r : 7;
				// The I register holds a packing limit that the code from here
				// on reads (VuPackedAdd.h).
				u8 packLimit : 1;
			};
			u64 quick64[1];
			u32 quick32[2];
		};

		u32 xgkickcycles;
		u8 unused;
		u8 vi15v;
		u16 vi15;

		struct
		{
			u8 VI[16];
			regCycleInfo VF[32];
		};
	};

	u128 full128[96 / sizeof(u128)];
	u64  full64[96 / sizeof(u64)];
	u32  full32[96 / sizeof(u32)];
};

static_assert(sizeof(microRegInfo) == 96, "microRegInfo was not 96 bytes");

struct microProgram;
struct MvuPersistLog;
struct microJumpCache
{
	microJumpCache() : prog(NULL), x86ptrStart(NULL), hostEntry(NULL) {}
	microProgram* prog;
	void* x86ptrStart; // Code entry point (name kept for struct compatibility)
	// Generalised "host entry" pointer. For JIT-emitted blocks this
	// mirrors x86ptrStart (the rec-cache slot the block was compiled
	// into). The indirection is retained for the persisted-JIT program
	// cache: hydrated blocks point hostEntry at the reloaded code
	// without disturbing the rec-cache bookkeeping. The dispatcher and
	// block-linking paths BR through hostEntry; x86ptrStart stays a
	// debugging/perf-attribution hint.
	void* hostEntry;
};

// A JR/JALR target one block reached, and the program the target resolved to
// (microBlock::jumpTargets).
struct microJumpTarget
{
	microProgram* prog;
	u32 pc;
};

// mVUdetectSpinLoop's answer for a block, memoized in microBlock::spinState.
// Asked for the first time by mVUspinBounce, on the block a cycle-budget
// break parked. A block's encoding cannot change under it — a micro-memory
// write invalidates the block along with the answer — so the memo is as
// durable as the compiled code.
enum microBlockSpin : u8
{
	mVUspinUnknown = 0,
	mVUspinNo,
	mVUspinYes,
};

struct alignas(16) microBlock
{
	microRegInfo    pState;
	microRegInfo    pStateEnd;
	u8*             x86ptrStart; // Code entry point (name kept for struct compatibility)
	void*           hostEntry;   // see microJumpCache::hostEntry
	// The jump table of the code this block runs, if it ends in a JR or JALR.
	// It belongs to the code, not to the block: every copy of a VU1 chunk
	// placed at another root uses the table of the code it was compiled as.
	// An entry depends only on the absolute target, the program at the
	// target and pStateEnd, which every copy shares. microVU frees its tables
	// when it resets (microVU::jumpTables).
	microJumpCache* jumpCache;
	u8              spinState;   // microBlockSpin
	u8              spinExitOnEq;
	u8              spinViA;
	u8              spinViB;
	u32             extent;      // mVUBlockExtent: host and guest length, for the crash post-mortem
	// VU1, the VU AOT tier's view of a block a dispatch or a JR/JALR slow path
	// has entered (null until then): the routine it is the root of
	// (mVUChunkHead), the head's serial when this copy was last checked
	// against the head's tiered bodies, and what the check found
	// (mVUtierState).
	void*           tierHead;
	u32             tierSerial;
	u32             tierState;
	// VU1, the targets this block's JR or JALR reached when the jump table
	// missed, by pc (null until the first). The table is shared by every copy
	// of the code, so this is where a copy's own targets are kept, for the VU
	// AOT tier's harvest. A copy that hits an entry another copy of the same
	// program wrote for the same target does not record it.
	std::vector<microJumpTarget>* jumpTargets;
};

// A block mVUcompile has emitted up to the branch it ends in, while the blocks the branch leads to are
// compiled behind it. They are kept on a stack of microVU's own (microVU::openBlocks): a program
// chains hundreds of blocks, each of which can be compiled once for every rotation of the flag queue,
// and that is deeper than a thread's stack.
struct microOpenBlock
{
	microBlock* block; // null when vu-aot emitted the code: nothing is recorded about it
	u8* entry;
	u32 startPC;
	u32 guestPairs;

	// The block the code runs straight into, entered in the state mVUregs holds. Compiled first.
	bool follows;
	u32 followPC;

	// condBranch, when neither path was compiled: the taken path. The label is there while it is
	// linked to and not bound.
	bool taken;
	bool takenDone; // takenEntry is known
	u32 takenPC;
	void* takenEntry;
	microRegInfo takenState;
	std::optional<vixl::aarch64::Label> takenLabel;
};

// microBlock::tierState.
enum mVUtierState : u32
{
	mVUtierNone = 0,  // the copy runs microVU's code: its runs count towards a tier-up
	mVUtierDeclined,  // the tier built no region for this routine: nothing to ask for
	mVUtierCovered,   // the block is a node of another routine's tiered body, placed here
	mVUtierBody,      // + the id of the tiered body of its own routine that the copy runs
};
static_assert(sizeof(microBlock) == 256, "microBlock grew");

// How much code a block's compile produced, packed into one word so it fits
// microBlock's padding: bits 0-19 the host bytes from x86ptrStart to where the
// compile left the cursor, in 4-byte units (up to 4 MiB); bits 20-30 the guest
// instruction pairs, minus one (1 to 2048). 0 means not recorded: vu-aot placed
// the code, or the compile produced more than the field holds. Only the crash
// post-mortem reads it (RecCrashReport-arm64.h).
//
// The host span includes every block compiled inside this one's compile: the
// not-taken path of a branch is compiled in place, before the jump for the taken
// path, so a block's span can hold other blocks whole. The innermost block whose
// span holds a pc is the one running it.
namespace mVUBlockExtent
{
	static constexpr u32 kHostUnits = 0xfffff;
	static constexpr u32 kPairsShift = 20;
	static constexpr u32 kPairsMask = 0x7ff;
	static constexpr u32 kMask = 0x7fffffff; // bit 31 is free (the program cache's records use it)

	static inline u32 Make(size_t host_bytes, u32 guest_pairs)
	{
		const size_t units = (host_bytes + 3) / 4;
		if (units == 0 || units > kHostUnits || guest_pairs == 0 || guest_pairs > kPairsMask + 1)
			return 0;
		return static_cast<u32>(units) | ((guest_pairs - 1) << kPairsShift);
	}
	static inline u32 HostBytes(u32 extent) { return (extent & kHostUnits) * 4; }
	static inline u32 GuestPairs(u32 extent) { return extent ? ((extent >> kPairsShift) & kPairsMask) + 1 : 0; }
} // namespace mVUBlockExtent

struct microTempRegInfo
{
	regCycleInfo VF[2];
	u8 VFreg[2];
	u8 VI;
	u8 VIreg;
	u8 q;
	u8 p;
	u8 r;
	u8 xgkick;
};

struct microVFreg
{
	u8 reg;
	u8 x;
	u8 y;
	u8 z;
	u8 w;
};

struct microVIreg
{
	u8 reg;
	u8 used;
};

struct microConstInfo
{
	u8  isValid;
	u32 regValue;
};

struct microUpperOp
{
	bool eBit;
	bool iBit;
	bool mBit;
	bool tBit;
	bool dBit;
	bool packedAdd; // the add takes the PS2's adder at every clamp mode (VuPackedAdd.h)
	microVFreg VF_write;
	microVFreg VF_read[2];
};

struct microLowerOp
{
	microVFreg VF_write;
	microVFreg VF_read[2];
	microVIreg VI_write;
	microVIreg VI_read[2];
	microConstInfo constJump;
	u32  branch;
	u32  kickcycles;
	bool badBranch;
	bool evilBranch;
	bool isNOP;
	bool isFSSET;
	bool noWriteVF;
	bool backupVI;
	bool memReadIs;
	bool memReadIt;
	bool readFlags;
	bool isMemWrite;
	bool isKick;
};

struct microFlagInst
{
	bool doFlag;
	bool doNonSticky;
	u8   write;
	u8   lastWrite;
	u8   read;
};

struct microFlagCycles
{
	int xStatus[4];
	int xMac[4];
	int xClip[4];
	int cycles;
};

struct microOp
{
	u8   stall;
	bool isBadOp;
	bool isEOB;
	bool isBdelay;
	bool swapOps;
	bool backupVF;
	bool doXGKICK;
	u32  XGKICKPC;
	bool doDivFlag;
	int  readQ;
	int  writeQ;
	int  readP;
	int  writeP;
	microFlagInst sFlag;
	microFlagInst mFlag;
	microFlagInst cFlag;
	microUpperOp  uOp;
	microLowerOp  lOp;
};

template <u32 pSize>
struct microIR
{
	microBlock       block;
	microBlock*      pBlock;
	microTempRegInfo regsTemp;
	microOp          info[pSize / 2];
	microConstInfo   constReg[16];
	u8  branch;
	u32 cycles;
	u32 count;
	u32 curPC;
	u32 startPC;
	u32 sFlagHack;
};

//------------------------------------------------------------------
// Program/Block Management Structures (from x86/microVU.h)
//------------------------------------------------------------------

struct microBlockLink
{
	microBlock block;
	microBlockLink* next;
};

struct microBlockLinkRef
{
	microBlock* pBlock;
	u64 quick;
};

struct microRange
{
	s32 start;
	s32 end;
};

// One micro-memory word compared through a mask: `addr` in bytes, `kept` the
// bits the compiled code depends on.
struct microKeptBits
{
	u32 addr;
	u32 kept;
};

#define mProgSize (0x4000 / 4)
static_assert(sizeof(microJumpCache) * (mProgSize / 2) == mVUJumpTable::kBytes, "mVUJumpTable::kBytes follows the jump cache");
struct microProgram
{
	// Micro memory as it was when the program was created. Code compiled later
	// from other bytes puts those in (mVUcacheProg). Over `ranges` it is what
	// the program was compiled from.
	u32                data [mProgSize];
	microBlockManager* block[mProgSize / 2];
	std::deque<microRange>* ranges;
	u32 startPC;
	int idx;
	// Content-keyed identity for in-process dedup and on-disk cache lookup.
	// Computed in mVUcreateProg over the live microMem snapshot the
	// program was created from, mixed with kMvuCompilerAbiVersion + the per-VU
	// options sentinel + VU index. Stable across processes for a given VU
	// program + config combo, so on-disk cache artifacts can be keyed by it. Set
	// once at create and not updated thereafter — re-caches via mVUsetupRange
	// don't shift identity (contentMap relies on a stable key).
	XXH128_hash_t contentHash;
	bool          contentHashValid;
	// The image had a program before, which took in another image's code
	// (microVU::mvuLostImages). This one leaves such code to a program it suits
	// better, if there is one: see mVUprogForEntry.
	bool          keepsImage;

	// Count of mVU.prog.prog[] deque slots holding a (non-owning) pointer
	// to this microProgram. Bumped on each push_front, decremented at eviction.
	// The single owner is mVU.prog.contentMap[contentHash]; per-PC deques are
	// non-owning references. Single-threaded per VU, so plain s32.
	s32           refcount;

	// Recorded block-graph snapshot (chunks + fixups) for this program, built
	// by the emit-time recorder in microVU_Persist-arm64.inl. Null when
	// recording is disabled or nothing was recorded. Owned here; freed via
	// mVUPersist::OnProgramDeleted from mVUdeleteProg. (microProgram is
	// memset-constructed in mVUcreateProg, so a raw pointer is the right shape.)
	MvuPersistLog* persist;

	// Words of `ranges` that are partly read at run time (the lower-op
	// immediates under the IbitHack gamefix), sorted by address. The rest of
	// each word is compiled in: when a range's bytes differ from `data`,
	// mVUcmpProg compares that range again with only the bits in `kept` of these
	// words. Null for a program with none.
	std::vector<microKeptBits>* keptBits;
};

typedef std::deque<microProgram*> microProgramList;

struct microProgramQuick
{
	microBlockManager* block;
	microProgram*      prog;
};

struct microProgManager
{
	microIR<mProgSize> IRinfo;
	microProgramList*  prog [mProgSize/2];
	microProgramQuick  quick[mProgSize/2];
	microProgram*      cur;
	int                total;
	int                isSame;
	int                cleared;
	u32                curFrame;
	u8*                x86ptr;   // Code cache write cursor (name kept for compat)
	u8*                x86start; // Start of rec-cache
	u8*                x86end;   // Reset threshold — mVUcacheSafeZone MB below the physical rec-region end
	// What the dispatcher exit compares x86ptr against: x86end, or null once
	// the programs' memory or the placement slots have reached their bound
	// (set by mVUcloseCodeCache). Either way the exit calls mVUcleanUp, which
	// resets.
	u8*                x86exitAt;
	microRegInfo       lpState;
	// One bit per quick[] slot that holds a program: bit (i % 64) of word
	// (i / 64) is set iff quick[i].prog != NULL. mVUclear runs on every
	// micro-memory write and walks these bits instead of the 2048-slot array,
	// since a game holds only a handful of programs. Set by mVUquickInstall,
	// cleared where a slot is nulled (mVUclear, mVUreset). Any new writer of
	// quick[].prog must keep it in step: a set slot with no bit survives every
	// later write to its program's code.
	u64                quickOcc[mProgSize / 2 / 64];
};

// Safe-Zone (megabytes): the gap between prog.x86end (mVUcleanUp's
// "Program cache limit reached" reset threshold) and the physical end of
// the rec region. Emission is only bounds-checked at dispatcher exit, so
// the zone must absorb the worst-case burst between two checks — the
// initial compile session plus every mid-execution JR/JALR mVUcompileJIT
// session. x86 reserves 3 MB for its raw emitter; arm64 emission is fatter
// (fixed-width instructions, literal pools, veneers), so reserve more.
// Unlike x86, the vixl buffer physically ends at the region end, giving a
// hard backstop if a pathological burst exceeds even this.
static const uint mVUcacheSafeZone = 8;

//------------------------------------------------------------------
// Profiler (shared, platform-independent)
//------------------------------------------------------------------
#include "x86/microVU_Profiler.h"

//------------------------------------------------------------------
// Forward declarations for helpers used by regalloc
//------------------------------------------------------------------
void mVUloadReg(const a64::VRegister& reg, const void* ptr, int xyzw);
void mVUloadReg(const a64::VRegister& reg, const a64::Register& base, int64_t off, int xyzw);
void mVUloadMem(const a64::VRegister& reg, const a64::Register& base, int xyzw);
void mVUsaveReg(const a64::VRegister& reg, const void* ptr, int xyzw, bool modXYZW);
void mVUsaveReg(const a64::VRegister& reg, const a64::Register& base, int64_t off, int xyzw, bool modXYZW);
void mVUmergeRegs(const a64::VRegister& dest, const a64::VRegister& src, int xyzw, bool modXYZW = false);
void mVUunpack_xyzw(const a64::VRegister& dstreg, const a64::VRegister& srcreg, int xyzw);

//------------------------------------------------------------------
// ARM64 Register Allocator
//------------------------------------------------------------------
#include "microVU_IR-arm64.h"

//------------------------------------------------------------------
// microVU Main Structure
//------------------------------------------------------------------

// The EE FPU / EFU model seam (EeFpuModelCall-arm64.h), emitted once per
// target and reached by a bl.
enum : int
{
	mVUModelStubDivide,
	mVUModelStubSqrtBits,
	mVUModelStubRecipSqrt,
	mVUModelStubMulShortTailBand,
	mVUModelStubEfuSum,
	mVUModelStubEfuSquareSum,
	mVUModelStubEfuRecipSquareSum,
	mVUModelStubEfuLength,
	mVUModelStubEfuRecipLength,
	mVUModelStubEfuRecip,
	mVUModelStubEfuSqrt,
	mVUModelStubEfuRecipSqrt,
	mVUModelStubEfuSin,
	mVUModelStubEfuExp,
	mVUModelStubEfuAtan,
	mVUModelStubEfuAtanRatio,
	mVUModelStubCount
};

EeFpuModelCallee mVUModelStubTarget(int stub, int vuIndex);

// What a slot of a placement holds.
enum mVUChunkSlotKind : u8
{
	mVUslotBlock,   // the block object of a block of the chunk
	mVUslotLink,    // the entry of a block outside the chunk
	mVUslotZero,    // 0; the code that runs fills it (a region's bail target)
	mVUslotProgram, // the microProgram the placement belongs to
};

// One slot of a placement. The chunk's code numbers its slots from 0.
struct mVUChunkSlot
{
	u8 kind;
	// A block of the chunk: the slot holds this block object. Null otherwise.
	microBlock* block;
	// A link: the slot holds the entry of this block, which is outside the
	// chunk and was found at `targetPC` with the state `key`.
	microBlock* target;
	u32 targetPC;
	microRegInfo key;
};

// Compile-time state of the chunk an outermost mVUcompile is emitting (VU1).
struct mVUChunkEpisode
{
	// A block the chunk registered, with the entry stub it got.
	struct Block
	{
		microBlock* block;
		u8* stub;
		u32 startPC;
		u8* body; // where the stub ends
		// Where links inside the chunk enter: the body, or in a block with a
		// call of a hand-written loop in front (mVUemitLoopCall) what follows
		// that call. The loop's own branches do not pay for it.
		u8* linked;
	};
	// First slot of the placement the compile itself runs as.
	u32 slotBase;
	std::vector<Block> blocks;
	std::vector<mVUChunkSlot> slots;

	// What the chunk store needs to know about the compile.
	//
	// One byte per micro-memory word: set when the compiler decoded the word
	// or tested it (mVUreadWord, mVUmarkRead). A word iPC only passed over is
	// not marked.
	u8 readMark[mProgSize];
	// Bits of a word the emitted code reads from micro memory when it runs.
	struct RuntimeBits
	{
		u32 word;
		u32 bits;
	};
	std::vector<RuntimeBits> runtimeBits;
	// The mVUsetupRange calls, in order.
	struct Range
	{
		s32 pc;
		bool isStart;
	};
	std::vector<Range> ranges;
	// The mVUaddKeptBits calls, in order.
	std::vector<microKeptBits> keptBits;
	// An outermost compile is running and is noting the above.
	bool recording;
	// The store may be asked before compiling.
	bool lookup;
	// The compile emitted, or will emit, code the store cannot describe.
	bool unstorable;
	// The VU AOT tier is building a routine's regions: what the compile emits
	// becomes a tiered body.
	bool tiered;
	// The compile ran on past the last pair of micro memory to pair 0.
	bool wrapped;
	// The code leaves sticky STATUS bits out (mVUemitLoopCall).
	bool droppedSticky;
	// The immediates of the FSAND, FSEQ and FSOR it compiled, OR'd.
	u32 statusImm;
	u8* codeStart;
};

// A compiled chunk as the store keeps it. Offsets are from the root.
struct mVUChunkBody
{
	struct Word
	{
		s32 off; // in words
		u32 value;
		u32 mask;
	};
	struct Block
	{
		s32 pairOff;
		u32 slot;
		u8* stub; // the entry stub in the chunk's code
		u8* body; // the code after the stub
		microJumpCache* jumpCache; // ends in a JR or JALR: the code's table, which every placement's block uses
		microRegInfo pState;
		microRegInfo pStateEnd;
	};
	struct Link
	{
		s32 pairOff;
		u32 slot;
		microRegInfo key;
	};
	struct Range
	{
		s32 off; // in bytes
		bool isStart;
	};
	// A word of the ranges compared through a mask (microProgram::keptBits).
	struct KeptBits
	{
		s32 off; // in bytes
		u32 kept;
	};
	struct DataSlot
	{
		u32 slot;
		u8 kind; // mVUslotZero or mVUslotProgram
	};
	std::vector<Word> reads;
	std::vector<Block> blocks;
	std::vector<Link> links;
	std::vector<DataSlot> dataSlots;
	std::vector<Range> ranges;
	std::vector<KeptBits> keptBits;
	// The lowest and highest word it reads, compiles, branches to or ranges over.
	s32 lo;
	s32 hi;
	u32 slotCount;
	u32 codeBytes;
	u32 statusImm;

	// A tiered body: the VU AOT tier's regions for the routine and the blocks
	// microVU compiled around them. `id` numbers the head's tiered bodies.
	bool tiered = false;
	u32 id = 0;
	// The tier built no region from this root over these words: nothing to
	// place, and no reason to ask again.
	bool declined = false;
	// Its code leaves the sticky byte of STATUS out, in the tier's regions or
	// in a hand-written loop: placed only while no reader of it is known.
	bool droppedSticky = false;
	// The JR/JALR targets its regions take as direct edges: the jumping
	// block's distance from the root in bytes -> the targets' distances,
	// ascending.
	std::map<u32, std::vector<u32>> targets;

	// For the disk pack (microVU_ChunkPack-arm64.inl). Where the code starts;
	// every host address in it, when `packable`: a copy loaded in another
	// process can be patched to run there. `inPack`: the pack holds it.
	u8* code = nullptr;
	std::vector<mVUPersist::PersistFixup> fixups;
	bool packable = false;
	bool inPack = false;
};

// One routine: a root block (its entry state and its first pair) and the
// bodies compiled from it. A body carries its own read set, so routines that
// begin alike and go on differently share a head.
struct mVUChunkHead
{
	microRegInfo rootState;
	std::vector<std::unique_ptr<mVUChunkBody>> plain;
	// Newest last. A copy of the routine runs the newest one that matches it.
	std::vector<std::unique_ptr<mVUChunkBody>> tiered;

	// The VU AOT tier's count of the routine's runs, over every copy
	// (microVU_VuAot-arm64.inl). `serial` moves when a tiered body or a
	// finished job arrives: a copy whose block holds another serial takes the
	// slow path once to be checked against it. runs[0] counts entries of
	// copies on microVU's code, runs[1] of copies on a tiered body; a count
	// reaching next[] sends that entry to the slow path.
	u32 serial = 1;
	u32 runs[2] = {};
	u32 next[2] = {};
	u32 jumpRuns = 0;
	// The jump count at which the JR/JALR slow path may ask for a job again.
	u32 nextJump = 0;
	// A job is queued or running.
	bool outstanding = false;
	// Jobs dropped, discarded or not placed.
	u32 attempts = 0;
	// Tiered bodies built after the first, for jump targets it did not hold.
	u32 retiers = 0;
	u32 runsAtTier = 0;
	u64 missesSeen = 0;
	u32 emptyChecks = 0;
	bool settled = false;
	u32 nextBodyId = 0;
	// Finished jobs (VuAotJob), oldest first, each waiting for a copy of the
	// variant of the routine it compiled to be entered. Routines that begin
	// alike and go on differently share the head, and a game can run them in
	// turn many times a frame.
	std::vector<std::shared_ptr<void>> jobs;
	// The disk pack held a tiered body for a copy of the routine that could
	// not be placed (microVU_ChunkPack-arm64.inl): the copy asks for its
	// regions at its first counted run, not after the usual number.
	bool tieredInPack = false;
};

// Emptied by every reset (mVUchunkStoreClear). The options sentinel changes
// only at a reset, so every body was compiled under the options in force.
struct mVUChunkStoreData
{
	std::vector<std::unique_ptr<mVUChunkHead>> heads;
	// mVUchunkRootHash -> index into heads.
	std::unordered_multimap<u64, u32> index;
	u64 codeBytes = 0;
	u64 plainBodies = 0;
	u64 tieredBodies = 0;
	u64 tieredCodeBytes = 0;
	std::vector<microBlock*> scratchTargets;
	// The tiered body the last build episode produced, until the tier takes it.
	std::unique_ptr<mVUChunkBody> built;
	// The root block of the copy being moved onto a tiered body (mVUchunkReAimCopy).
	microBlock* placingRoot = nullptr;
	// The disk pack (microVU_ChunkPack-arm64.inl): the root hashes whose
	// records have been asked for since the store was last emptied.
	std::unordered_set<u64> packAsked;
	// Stats::episodes and Stats::hits when the store was last emptied.
	u64 episodesAtClear = 0;
	u64 hitsAtClear = 0;
	std::vector<u8> scratchRecord;
	std::vector<std::vector<u8>> scratchRecords;
};

// Slots the array holds, and the count at which the next dispatcher exit
// resets the recompiler, as it does when the code cache fills. A placement
// has to start below 2^21 (the width of its field in microVU::place); the
// threshold leaves room under that for what one dispatch can add.
static constexpr u32 mVUplaceSlotCapacity = 3u << 20;
static constexpr u32 mVUplaceSlotResetAt = 1u << 20;

// The heap memory a VU's programs and blocks hold (microVU::progBytes) at
// which the next dispatcher exit resets the recompiler. A program built from
// chunk store placements costs a few KiB of code, so the code cache no longer
// bounds how many programs there are; this does. A program is 32 KiB and a
// block 288 bytes; OutRun 2006's programs average about 21 blocks, 38 KiB in
// all, so 192 MiB is about 5,200 of them. Compiling every program, the 56 MiB
// code cache filled at 3,830 to 3,900 of them, holding about 144 MiB of
// programs and 56 MiB of code: the bound keeps more programs in no more
// memory.
static constexpr u64 mVUprogBytesResetAt = 192ull << 20;
// What one block costs in progBytes: its link in the block list and its
// entry in the quick lookup.
static constexpr u64 mVUblockBytes = sizeof(microBlockLink) + sizeof(microBlockLinkRef);

struct microVU
{
	alignas(16) u32 statFlag[4];
	alignas(16) u32 macFlag [4];
	alignas(16) u32 clipFlag[4];
	alignas(16) u32 neonCTemp[4];      // Backup used in mVUclamp2()
	alignas(16) u32 neonBackup[32][4]; // Backup for q0~q31

	// Hot JIT-runtime scalars. Kept directly after the flag arrays so
	// emitted code reaches them with a single [gprMVUFlag, #imm] Ldr/Str
	// (see mVUfieldMem below); anything placed after `prog` sits several
	// hundred KB from the x24 pin and falls out of immediate range.
	u32 code;
	u32 divFlag;
	u32 VIbackup;
	u32 VIxgkick;
	u32 branch;
	u32 badBranch;
	u32 evilBranch;
	u32 evilevilBranch;
	u32 p;
	u32 q;
	u32 totalCycles;
	s32 cycles;
	// VU1: the placement now running. A chunk is the blocks one outermost
	// mVUcompile emits; a placement is that code entered for one address.
	// Bits 0-10 are the placement's root as a pair index (address / 8): the
	// code holds every micro-memory address as a distance from it. Bits 11-31
	// are the index of the placement's first slot in placeSlots. Each entry
	// stub writes this word. See mVUemitRootStub.
	u32 place;
	// VU1 under the IbitHack gamefix: the micro memory of the placement now
	// running, from its root (Micro + root * 8). The code reads its run-time
	// immediates at a distance from it. Each entry stub writes it after
	// `place`.
	u8* placeMicro;

	// Resume-aware dispatch (VE-07). A cycle-budget break re-enters the very
	// block that broke (mVUtestCycles saves that block's own pState/TPC), so
	// its early-exit path parks the block's hostEntry here (mVU.cycleBreak,
	// [gprMVUFlag, #imm] — keep this field in the pin window above `prog`).
	// recMicroVUx::Execute consumes it once (std::exchange) and enters
	// startFunctResume, skipping mVUlookupProg entirely. Disarmed by anything
	// that can change what a fresh lookup would resolve: SetStartPC (fresh
	// kick selects a new quick slot), mVUclear (any micro-mem write, same
	// contract as the lpState zero), mVUreset (pointer would dangle).
	void* resumeEntry;
	// The block resumeEntry came out of, parked by the same break, so the
	// dispatch can reach its spin memo without a lookup. Valid exactly while
	// resumeEntry is.
	microBlock* resumeBlock;

	// VU1: what the code of a chunk needs that differs between placements,
	// one 8-byte slot each: the block object a cycle-budget break parks, and
	// the entry of each block outside the chunk that the chunk branches to.
	// The code loads slot (place >> 11) + n. Kept in the pin window.
	u64* placeSlots;
	// VU1: budget bails VU AOT regions have taken, counted by their own code:
	// [0] at an entry from microVU, [1] at a loop head.
	u64 vuAotBails[2];

	u32 index;
	u32 cop2;
	u32 vuMemSize;
	u32 microMemSize;
	u32 progSize;
	u32 progMemMask;
	u32 cacheSize;

	// Cached hash of every codegen-affecting build-time constexpr + runtime
	// option (clamp modes, FPCRs, speedhacks, gamefixes). Rebuilt at mVUinit /
	// mVUreset and mixed into every program's contentHash so configs that
	// change emit (e.g. flipping a clamp bit) produce a distinct content key.
	XXH128_hash_t optionsSentinel;
	bool          optionsSentinelValid;

	// Owning index keyed by content hash. Every live microProgram is
	// referenced exactly once from here; per-startPC deques (prog.prog[]) and
	// quick slots (prog.quick[]) hold non-owning pointers tracked via
	// microProgram::refcount. Cross-startPC dedup happens by hash lookup:
	// searches that hit this map short-circuit the per-PC deque walk and reuse
	// the existing object across all startPCs whose microMem hashes to the
	// same key. Lives on microVU (not microProgManager) because mVUinit memsets
	// the prog manager — std::unordered_map can't survive that.
	std::unordered_map<XXH128_hash_t, microProgram*, MvuContentHashHash, MvuContentHashEq> mvuContentMap;

	// Ownership parking lot for programs evicted from mvuContentMap after
	// their content drifted from the anchor image (see the drift check in
	// mVUcacheProg). Still referenced (non-owning) by per-PC deques / quick
	// slots until freed alongside the map at mVUreset / mVUclose. Lives on
	// microVU for the same memset reason as the map above.
	std::vector<microProgram*> mvuOrphanedProgs;

	// The images those programs were created for.
	std::unordered_set<XXH128_hash_t, MvuContentHashHash, MvuContentHashEq> mvuLostImages;

	microProgManager               prog;
	microProfiler                  profiler;
	std::unique_ptr<microRegAlloc> regAlloc;
	// Persistent vixl MacroAssembler for the per-VU code cache. Constructed
	// once per mVUreset over [prog.x86start, physical rec end); cursor advances
	// across all subsequent block compiles. Avoids per-dispatch MacroAssembler
	// construction/teardown, which is measurable on in-order cores.
	std::unique_ptr<vixl::aarch64::MacroAssembler> jitAsm;
	std::FILE*                     logFile;

	u8* cache;
	u8* startFunct;
	// Resume entry (VE-07): (x0 = block hostEntry, w1 = cycles). Same
	// callee-save prolog as startFunct, stores cycles/totalCycles, then
	// joins startFunct's post-lookup tail with x0 as the block to enter.
	u8* startFunctResume;
	u8* exitFunct;
	// VU1 only: exitFunct with the E-bit interrupt raise in front of it.
	u8* exitFunctEBit;
	u8* startFunctXG;
	u8* exitFunctXG;
	u8* waitMTVU;
	u8* copyPLState;
	// The whole of mVUtestCycles' budget-break exit, entered by B with
	// x0 = &pBlock->pState (== the microBlock) and w1 = the block's start
	// PC. It copies the state and additionally parks the breaking block's
	// hostEntry in resumeEntry. The M-bit end site keeps plain copyPLState:
	// it saves pStateEnd and resumes at the *branch target*, which a fresh
	// lookup must resolve. See mVUGenerateCycleBreak in microVU-arm64.cpp.
	u8* cycleBreak;
	// Per-VU SFLAGc + micro_flag tail helpers BL'd by mVUendProgram /
	// mVUsetupBranch emit. See mVUGenerateEndProgramFlagsHelper in
	// microVU-arm64.cpp — each exit thunk's inline shrinks from ~20 insns
	// to one mov+bl pair.
	u8* endProgramFlagsA; // non-Ebit exits (isEbit == 0 || isEbit == 3)
	u8* endProgramFlagsB; // Ebit exits (isEbit && isEbit != 3)
	u8* resumePtrXG;

	// mVUModelStubTarget entries.
	u8* modelStubs[mVUModelStubCount];

	// Compile-time only (never read by emitted code): pool GPR index holding
	// the live IBcc condition value between the branch op and condBranch's
	// tail Cmp, or -1. The mVU.branch memory store stays authoritative
	// (bad/evil-branch continuations read it cross-block); the carry just
	// skips the tail's Ldrsh reload. Cleared by anything emitted in between
	// that can clobber a caller-saved pool reg at runtime or recycle the
	// slot at compile time (XGKICK's C call, end-program emission, the
	// divtrace per-op hook).
	int branchCondCarryGpr;
	// With the carry: the value is IBEQ/IBNE's raw XOR of two VIs, whose upper
	// halves can be dirty, so the tail tests its low 16 bits (Tst #0xffff)
	// rather than comparing the whole register with zero. Their conditions
	// read only Z, which the two set alike for the low halfword.
	bool branchCondCarryLow16;

	// Compile-time only (never read by emitted code, so it stays out of the
	// mVUfieldMem pin window above): set during pass 1 when this block, or a block
	// its lookahead reaches, ends the program (E-bit). mVUendProgram finalises the
	// flags into VI[REG_*_FLAG], so the tail FMAC's flag writes must be emitted -
	// mVUsetFlags' forcing loop reads this alongside __Mac/__Status.
	//
	// Deliberately not mVUregs.needExactMatch |= 7 (what upstream x86 does): that
	// also persists into the successor's pState, forcing exact-match block lookup
	// and the mVUsetupFlags reorder at every such link. Correctness only needs the
	// flags computed, not the pipeline pinned, so pinning it buys nothing here and
	// costs a reorder at every edge that reaches a program end.
	bool needFlagFinalize;

	// Compile-time only: the chunk being compiled. compileRoot is the address
	// the outermost mVUcompile started at.
	u32 compileRoot;
	u32 compileDepth;
	mVUChunkEpisode chunk;
	// Finds the packed adds of the blocks the outermost mVUcompile compiles.
	VuPackedAdd::Finder packedAdds;

	// VU1: the storage behind placeSlots and how many slots are handed out.
	// Slots are not freed one by one; mVUreset starts again from zero.
	std::unique_ptr<u64[]> placeSlotStore;
	u32 placeSlotsUsed;
	// Bytes of the programs (sizeof(microProgram) each) and blocks
	// (mVUblockBytes each) this VU holds now. mVUcleanUp resets the
	// recompiler when it reaches mVUprogBytesResetAt.
	u64 progBytes;
	// VU1: the chunk store.
	std::unique_ptr<mVUChunkStoreData> chunkStore;
	// Every jump table this VU's code uses (microBlock::jumpCache). Code and
	// block objects that name a table go when the code cache resets, so the
	// tables go there too (mVUreset, mVUclose), and nowhere else.
	std::vector<void*> jumpTables;
	// Compile-time only: the first openCount are the blocks whose successors are being compiled, in
	// the order they were opened. The rest are kept for reuse. They do not move, as the assembler
	// holds the address of a label that is not bound yet.
	std::vector<std::unique_ptr<microOpenBlock>> openBlocks;
	size_t openCount = 0;

	microOpenBlock& lastOpenBlock() { return *openBlocks[openCount - 1]; }

	VURegs& regs() const { return ::vuRegs[index]; }

	__fi REG_VI& getVI(uint reg) const { return regs().VI[reg]; }
	__fi VECTOR& getVF(uint reg) const { return regs().VF[reg]; }
	__fi VIFregisters& getVifRegs() const
	{
		return (index && THREAD_VU1) ? vu1Thread.vifRegs : regs().GetVifRegs();
	}

	// Inline static-NEON 96-byte equality compare. Returns 0 if equal, non-zero
	// otherwise. Layout-locked to microRegInfo (96 B / 16-byte aligned); see
	// static_assert below.
	__fi u32 compareState(microRegInfo* lhs, microRegInfo* rhs) const {
		const u32* a = reinterpret_cast<const u32*>(lhs);
		const u32* b = reinterpret_cast<const u32*>(rhs);
		uint32x4_t c0 = vceqq_u32(vld1q_u32(a +  0), vld1q_u32(b +  0));
		uint32x4_t c1 = vceqq_u32(vld1q_u32(a +  4), vld1q_u32(b +  4));
		if (vminvq_u32(vandq_u32(c0, c1)) == 0)
			return 1;
		uint32x4_t c2 = vceqq_u32(vld1q_u32(a +  8), vld1q_u32(b +  8));
		uint32x4_t c3 = vceqq_u32(vld1q_u32(a + 12), vld1q_u32(b + 12));
		uint32x4_t c4 = vceqq_u32(vld1q_u32(a + 16), vld1q_u32(b + 16));
		uint32x4_t c5 = vceqq_u32(vld1q_u32(a + 20), vld1q_u32(b + 20));
		uint32x4_t a23 = vandq_u32(c2, c3);
		uint32x4_t a45 = vandq_u32(c4, c5);
		return (vminvq_u32(vandq_u32(a23, a45)) == 0) ? 1 : 0;
	}
};

// A new, empty jump table for a block of code `mVU` is compiling or loading.
// microVU owns it until its next reset.
__fi static microJumpCache* mVUnewJumpTable(microVU& mVU)
{
	void* const table = mVUJumpTable::Alloc();
	mVU.jumpTables.push_back(table);
	return static_cast<microJumpCache*>(table);
}

// Hands back every jump table `mVU` holds. Only once nothing can run the
// code or use the block objects that name them.
__fi static void mVUfreeJumpTables(microVU& mVU)
{
	for (void* table : mVU.jumpTables)
		mVUJumpTable::Free(table);
	mVU.jumpTables.clear();
}

// The micro-memory word at `idx`, noted as read by the compile in progress.
__fi static u32* mVUreadWord(microVU& mVU, u32 idx)
{
	mVU.chunk.readMark[idx] = 1;
	return &reinterpret_cast<u32*>(mVU.regs().Micro)[idx];
}

// Notes the word at iPC as read: mVU.code is about to be decoded.
__fi static void mVUmarkRead(microVU& mVU)
{
	mVU.chunk.readMark[mVU.prog.IRinfo.curPC] = 1;
}

// MemOperand for one of the hot microVU scalars (the code..cycles block
// right after the flag arrays), addressed off the gprMVUFlag (x24) pin the
// same way mVUglobMem rides gprMVUglob. Micro mode only: cop2 macro ops
// emit inline in EE blocks, where x24 holds the EE recompiler's &VU0 pin.
__fi static a64::MemOperand mVUfieldMem(mV, const void* addr)
{
	pxAssert(!mVU.cop2);
	const ptrdiff_t off = reinterpret_cast<const u8*>(addr) - reinterpret_cast<const u8*>(&mVU.macFlag[0]);
	pxAssert(off > 0 && off <= 16380 && (off & 3) == 0);
	return a64::MemOperand(gprMVUFlag, off);
}

// Ldr/Str a hot microVU scalar. In cop2 macro mode x24 is not ours (see
// mVUfieldMem), so shared emit bodies (DIV/SQRT/RSQRT divFlag traffic) fall
// back to the absolute-address path there.
__fi static void mVUldrField(mV, const a64::CPURegister& reg, const void* addr)
{
	if (mVU.cop2)
		armLoadPtr(reg, addr);
	else
		armAsm->Ldr(reg, mVUfieldMem(mVU, addr));
}

__fi static void mVUstrField(mV, const a64::CPURegister& reg, const void* addr)
{
	if (mVU.cop2)
		armStorePtr(reg, addr);
	else
		armAsm->Str(reg, mVUfieldMem(mVU, addr));
}

// Drop the IBcc condition carry (see microVU::branchCondCarryGpr). Called
// from every emission site between the branch op and condBranch's tail that
// either emits a C call (XGKICK, end-program helpers) or hands control to a
// trap handler (divtrace) — after those, the pool temp's value can't be
// trusted, so the tail falls back to the Ldrsh reload.
__fi static void mVUclearBranchCondCarry(mV)
{
	mVU.branchCondCarryGpr = -1;
	mVU.branchCondCarryLow16 = false;
}

//------------------------------------------------------------------
// Block Manager (from x86/microVU.h — platform-independent)
//------------------------------------------------------------------

class microBlockManager
{
private:
	microBlockLink *qBlockList, *qBlockEnd;
	microBlockLink *fBlockList, *fBlockEnd;
	std::vector<microBlockLinkRef> quickLookup;
	int qListI, fListI;

public:
	inline int getFullListCount() const { return fListI; }
	inline int getBlockCount() const { return qListI + fListI; }
#ifdef PCSX2_RECOMPILER_TESTS
	// Test probe (mvu_block_list_tests): the number of links a walk from the
	// head of the full-compare list reaches, and whether fBlockEnd is the
	// last of them.
	int testWalkFullList(bool& endIsLast) const
	{
		int count = 0;
		const microBlockLink* last = nullptr;
		for (const microBlockLink* linkI = fBlockList; linkI != nullptr; linkI = linkI->next)
		{
			last = linkI;
			count++;
		}
		endIsLast = (last == fBlockEnd);
		return count;
	}
#endif
	// Every block, quick list then full list, in registration order.
	template <typename F>
	void forEachBlock(F&& f)
	{
		for (microBlockLink* l = qBlockList; l; l = l->next)
			f(l->block);
		for (microBlockLink* l = fBlockList; l; l = l->next)
			f(l->block);
	}
	// Every block in the order a search that needs no exact match tries them:
	// registration order, both lists together (vu-aot's background jobs search
	// a copy of the graph by the same rules).
	template <typename F>
	void forEachInSearchOrder(F&& f)
	{
		for (const microBlockLinkRef& ref : quickLookup)
			f(*ref.pBlock);
	}
	microBlockManager()
	{
		qListI = fListI = 0;
		qBlockEnd = qBlockList = nullptr;
		fBlockEnd = fBlockList = nullptr;
	}
	~microBlockManager() { reset(); }
	void reset()
	{
		// (jump tables are microVU's: see microBlock::jumpCache)
		for (microBlockLink* linkI = qBlockList; linkI != nullptr;)
		{
			microBlockLink* freeI = linkI;
			delete linkI->block.jumpTargets;
			linkI = linkI->next;
			_aligned_free(freeI);
		}
		for (microBlockLink* linkI = fBlockList; linkI != nullptr;)
		{
			microBlockLink* freeI = linkI;
			delete linkI->block.jumpTargets;
			linkI = linkI->next;
			_aligned_free(freeI);
		}
		qListI = fListI = 0;
		qBlockEnd = qBlockList = nullptr;
		fBlockEnd = fBlockList = nullptr;
		quickLookup.clear();
	};
	microBlock* add(microVU& mVU, microBlock* pBlock)
	{
		microBlock* thisBlock = search(mVU, &pBlock->pState);
		if (!thisBlock)
		{
			u8 fullCmp = pBlock->pState.needExactMatch;
			if (fullCmp)
				fListI++;
			else
				qListI++;

			microBlockLink*& blockList = fullCmp ? fBlockList : qBlockList;
			microBlockLink*& blockEnd  = fullCmp ? fBlockEnd  : qBlockEnd;
			microBlockLink*  newBlock  = (microBlockLink*)_aligned_malloc(sizeof(microBlockLink), 32);
			mVU.progBytes += mVUblockBytes;
			newBlock->block.jumpCache  = nullptr;
			newBlock->next             = nullptr;

			if (blockEnd)
			{
				blockEnd->next = newBlock;
				blockEnd       = newBlock;
			}
			else
			{
				blockEnd = blockList = newBlock;
			}

			std::memcpy(&newBlock->block, pBlock, sizeof(microBlock));
			// A block gets its spin memo from mVUspinBounce, never from
			// whatever the caller's microBlock was holding: the allocation
			// can be a freed block's, and the IR copy carries no answer.
			newBlock->block.spinState = mVUspinUnknown;
			// ... and its place in the VU AOT tier's count from the slow path
			// that first enters it.
			newBlock->block.tierHead = nullptr;
			newBlock->block.tierSerial = 0;
			newBlock->block.tierState = 0;
			// ... and its jump targets from its own jumps.
			newBlock->block.jumpTargets = nullptr;
			thisBlock = &newBlock->block;

			quickLookup.push_back({&newBlock->block, pBlock->pState.quick64[0]});
		}
		return thisBlock;
	}
	__ri microBlock* search(microVU& mVU, microRegInfo* pState)
	{
		if (pState->needExactMatch)
		{
			microBlockLink* prevI = nullptr;
			for (microBlockLink* linkI = fBlockList; linkI != nullptr; prevI = linkI, linkI = linkI->next)
			{
				if (mVU.compareState(pState, &linkI->block.pState) == 0)
				{
					if (linkI != fBlockList)
					{
						prevI->next = linkI->next;
						// Moving the last link to the front leaves its
						// predecessor last. add() appends at fBlockEnd; left
						// pointing at the new head, it would cut off every
						// link behind the head.
						if (linkI == fBlockEnd)
							fBlockEnd = prevI;
						linkI->next = fBlockList;
						fBlockList = linkI;
					}
					return &linkI->block;
				}
			}
		}
		else
		{
			const u64 quick64 = pState->quick64[0];
			for (const microBlockLinkRef& ref : quickLookup)
			{
				if (mVUsFlagHack)
				{
					if ((ref.quick & ~0x3002) != (quick64 & ~0x3002)) continue;
				}
				else if (ref.quick != quick64) continue;

				if (doConstProp && (ref.pBlock->pState.vi15 != pState->vi15))  continue;
				if (doConstProp && (ref.pBlock->pState.vi15v != pState->vi15v)) continue;
				return ref.pBlock;
			}
		}
		return nullptr;
	}
	void printInfo(int pc, bool printQuick)
	{
		int listI = printQuick ? qListI : fListI;
		if (listI < 7)
			return;
		microBlockLink* linkI = printQuick ? qBlockList : fBlockList;
		for (int i = 0; i <= listI; i++)
		{
			u32 viCRC = 0, vfCRC = 0, crc = 0, z = sizeof(microRegInfo) / 4;
			for (u32 j = 0; j < 4;  j++) viCRC -= ((u32*)linkI->block.pState.VI)[j];
			for (u32 j = 0; j < 32; j++) vfCRC -= linkI->block.pState.VF[j].x + (linkI->block.pState.VF[j].y << 8) + (linkI->block.pState.VF[j].z << 16) + (linkI->block.pState.VF[j].w << 24);
			for (u32 j = 0; j < z;  j++) crc   -= ((u32*)&linkI->block.pState)[j];
			DevCon.WriteLn(Color_Green,
				"[%04x][Block #%d][crc=%08x][q=%02d][p=%02d][xgkick=%d][vi15=%04x][vi15v=%d][viBackup=%02d]"
				"[flags=%02x][exactMatch=%x][blockType=%d][viCRC=%08x][vfCRC=%08x]",
				pc, i, crc, linkI->block.pState.q,
				linkI->block.pState.p, linkI->block.pState.xgkick, linkI->block.pState.vi15, linkI->block.pState.vi15v,
				linkI->block.pState.viBackUp, linkI->block.pState.flagInfo, linkI->block.pState.needExactMatch,
				linkI->block.pState.blockType, viCRC, vfCRC);
			linkI = linkI->next;
		}
	}
};

//------------------------------------------------------------------
// Globals and Prototypes
//------------------------------------------------------------------

alignas(16) extern microVU microVU0;
alignas(16) extern microVU microVU1;

extern void DumpVUState(u32 n, u32 pc);

extern void mVUclear(mV, u32, u32);
extern void mVUreset(microVU& mVU);
extern void* mVUblockFetch(microVU& mVU, u32 startPC, uptr pState);
extern void* mVUcompile(microVU& mVU, u32 startPC, uptr pState);
_mVUt extern void* mVUcompileJIT(u32 startPC, uptr ptr);

extern void mVUcleanUpVU0();
extern void mVUcleanUpVU1();
mVUop(mVUopU);
mVUop(mVUopL);

extern void mVUcacheProg(microVU& mVU, microProgram& prog);
extern void mVUdeleteProg(microVU& mVU, microProgram*& prog);
_mVUt extern void* mVUsearchProg(u32 startPC, uptr pState);
extern void* mVUexecuteVU0(u32 startPC, u32 cycles);
extern void* mVUexecuteVU1(u32 startPC, u32 cycles);

// Non-template lookup-only entry points called from the dispatcher's inline
// fast path. Mirror mVUexecute's hot-path body (cycle field set + maskedPC
// + mVUlookupProg) but return nullptr on cache miss instead of falling
// through to compile; the dispatcher then BLs mVUexecuteVUx for the slow
// path.
extern void* mVUlookupProg_VU0(u32 startPC, u32 cycles);
extern void* mVUlookupProg_VU1(u32 startPC, u32 cycles);

// vu-aot live tier (microVU_VuAot-arm64.inl). With EnableVUAot off the
// dispatcher calls the plain lookup above, the compile hooks are never handed
// out, and only the sticky tripwire and mVUvuAotLoopsOn do anything.
//   - mVUvuAotSyncConfig(): decides, from the config, whether the tier runs.
//     Called at init and at every reset, before the dispatchers are emitted.
//   - mVUlookupProgTier_VU1: mVUlookupProg_VU1 plus the run counter; the
//     dispatcher calls it instead when the tier is on.
//   - mVUvuAotUpToDate: whether the tier has nothing newer to place for a block
//     it is about to enter. True with the tier off.
//   - mVUvuAotAfterSearch: the slow path's chance to tier a routine up, and
//     to move the copy it entered onto a tiered body.
//   - mVUvuAotAfterJump: the same for a JR/JALR the jump cache did not know.
//   - mVUvuAotLiveHooks: the region hook, handed out while the tier builds
//     a routine's regions (mVUvuAotBuilding) and at no other time.
extern void  mVUvuAotSyncConfig(microVU& mVU);
extern bool  mVUvuAotEnabled();
// Whether microVU0 emits the sticky tripwire's hook on VU1's STATUS quadword of its register window
// (mVUaddrFix): the config wants the tier or allows the hand-written loops. Latched at VU0's last
// init or reset.
extern bool  mVUvuAotVU0WindowHook();
extern bool  mVUvuAotPending();
extern void* mVUlookupProgTier_VU1(u32 startPC, u32 cycles);
extern bool  mVUvuAotUpToDate(const microBlock& block);
extern void* mVUvuAotAfterSearch(microVU& mVU, u32 startPC, uptr pState, void* result);
extern void* mVUvuAotAfterJump(microVU& mVU, u32 startPC, uptr pState, void* result);
extern void  mVUvuAotLiveHooks(microVU& mVU, vuaot::VuAotRegionHook& region, void*& regionUser);
extern bool  mVUvuAotBuilding(microVU& mVU);
// The run count at which a routine's head first takes the slow path.
extern u32   mVUvuAotTierUpRuns();
// Whether a body may be placed now: one that leaves the sticky byte of STATUS
// out only while the tripwire is armed.
extern bool  mVUvuAotBodyAllowed(bool droppedSticky);
// A body was placed for a copy of its routine, or code that leaves the sticky
// byte out was emitted.
extern void  mVUvuAotOnBodyPlaced(microVU& mVU, bool droppedSticky);
// Whether blocks compiled now may call the hand-written loops
// (vuaot/VuAotKernels.h): the config is one they are written for, with the
// tier on or off, and no reader of the sticky bits is known.
extern bool  mVUvuAotLoopsOn();
// A tiered body, or the tier's "no region" mark, came back from the disk pack
// for `head`'s routine: files it as the tier files one it built.
extern void  mVUvuAotOnBodyLoaded(microVU& mVU, mVUChunkHead& head, std::unique_ptr<mVUChunkBody> body);
extern void  mVUvuAotOnJumpMiss(microVU& mVU);
extern void  mVUvuAotOnBail();
extern void  mVUvuAotOnClose(microVU& mVU);
// The sticky-STATUS tripwire: a sticky reader microVU has just compiled (FSAND, FSEQ
// or FSOR with `imm12`), a program being created over the micro image in memory, and VU1's run
// entry, where the regions that dropped the sticky byte are rebuilt once the tripwire has gone off.
extern void  mVUvuAotOnStatusReader(microVU& mVU, u32 imm12);
extern void  mVUvuAotOnNewProgram(microVU& mVU);
extern void  mVUvuAotRebuildIfDue();
// The run that opens and closes a compile of VU1 code: the tier drops its
// per-compile analysis state when the outermost one ends.
extern void  mVUvuAotCompileBegin(microVU& mVU);
extern void  mVUvuAotCompileEnd(microVU& mVU);

// Content-hash plumbing (xxhash3-128 program identity).
//   - mVUbuildOptionsSentinel populates mVU.optionsSentinel from the current
//     codegen-affecting config snapshot. Call at init / reset.
//   - mVUcomputeProgramHash returns the 128-bit content hash of all of micro
//     memory as it is now.
extern void          mVUbuildOptionsSentinel(microVU& mVU);
extern XXH128_hash_t mVUcomputeProgramHash(microVU& mVU);

typedef void (*mVUrecCall)(u32, u32);
typedef void (*mVUrecCallResume)(void*, u32);
typedef void (*mVUrecCallXG)(void);

// Out-of-line definition — needs complete microVU type and globals
inline void microRegAlloc::writeVIBackup(const a64::Register& reg)
{
	microVU& mVU = (index ? microVU1 : microVU0);
	mVUstrField(mVU, reg.W(), &mVU.VIbackup);
}

template <typename T>
void makeUnique(T& v)
{
	v.erase(unique(v.begin(), v.end()), v.end());
}

template <typename T>
void sortVector(T& v)
{
	sort(v.begin(), v.end());
}

// Block entry-point lookup — if not found, compile directly (do NOT call mVUblockFetch — that causes infinite recursion)
__fi void* mVUentryGet(microVU& mVU, microBlockManager* block, u32 startPC, uptr pState)
{
	microBlock* pBlock = block->search(mVU, (microRegInfo*)pState);
	if (pBlock)
		return pBlock->hostEntry;
	return mVUcompile(mVU, startPC, pState);
}

//------------------------------------------------------------------
void mVUGenerateModelStubs(microVU& mVU);

__fi static void mVUemitModelCall(microVU& mVU, int stub)
{
	pxAssert(stub >= 0 && stub < mVUModelStubCount);
	pxAssert(mVU.modelStubs[stub]); // generated with the dispatchers, at every reset
	armEmitCall(mVU.modelStubs[stub]);
}

// ARM64 helper .inl files + shared analysis/tables
//------------------------------------------------------------------
#include "microVU_Clamp-arm64.inl"
#include "microVU_Misc-arm64.inl"
#include "microVU_Alloc-arm64.inl"
#include "microVU_Flags-arm64.inl"
#include "x86/microVU_Analyze.inl"
// Forward declarations for stubs defined in Branch .inl but referenced by Lower .inl
static void mVUdivSet(mV);
static void mVU_XGKICK_DELAY(mV);
static void mVU_XGKICK_SYNC(mV, bool);

#include "microVU_Upper-arm64.inl"
#include "microVU_Lower-arm64.inl"
#include "x86/microVU_Tables.inl"
#include "microVU_Branch-arm64.inl"
#include "microVU_ChunkStore-arm64.inl"
#include "microVU_Compile-arm64.inl"
