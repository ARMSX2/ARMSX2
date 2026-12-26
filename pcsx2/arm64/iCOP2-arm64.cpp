// SPDX-FileCopyrightText: 2026 yaps2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// ARM64 native COP2 (VU0 macro mode) codegen using NEON.
// VF registers and ACC stay in q16-q20 across consecutive macro ops (the
// residency cache below) and are written back to VU0 at its seams. A run of
// FMACs gathers MAC and STATUS in q21/q22 and writes them once, inline
// (cop2FlagRunClose).

#include "arm64/iR5900-arm64.h"
#include "arm64/VuFmacFlags-arm64.h"
#include "arm64/EeFpuModelCall-arm64.h"

#include "VUmicro.h" // CpuVU0 — VE-08 thin sync helpers
#include "VuMulBand.h"

#include "common/Assertions.h"

namespace a64 = vixl::aarch64;

// ========================================================================
//  COP2 instruction field decoding (VU encoding within EE instruction)
// ========================================================================
// VU fields reuse EE instruction bit positions:
//   _Ft_ = bits 20-16 (same as _Rt_)
//   _Fs_ = bits 15-11 (same as _Rd_)
//   _Fd_ = bits 10-6  (same as _Sa_)
//   dest = bits 24-21  (XYZW write mask)

#define _Ft_cop2  _Rt_
#define _Fs_cop2  _Rd_
#define _Fd_cop2  _Sa_

#define _X_cop2  ((cpuRegs.code >> 24) & 0x1)
#define _Y_cop2  ((cpuRegs.code >> 23) & 0x1)
#define _Z_cop2  ((cpuRegs.code >> 22) & 0x1)
#define _W_cop2  ((cpuRegs.code >> 21) & 0x1)
#define _XYZW_cop2 ((cpuRegs.code >> 21) & 0xF)

// Broadcast field for bc variants (bits 1-0 of function code)
#define _bc_cop2 (cpuRegs.code & 0x3)

// Fsf/Ftf fields for scalar source selection
#define _Fsf_cop2 ((cpuRegs.code >> 21) & 0x3)
#define _Ftf_cop2 ((cpuRegs.code >> 23) & 0x3)

// ========================================================================
//  NEON scratch register assignments for COP2
// ========================================================================
// q30 (RQSCRATCH)  = fs operand / result
// q31 (RQSCRATCH2) = ft operand
// q29 (RQSCRATCH3) = dest mask / ACC / temp

// ========================================================================
//  Dest field mask table — 16 entries for each XYZW combination
// ========================================================================
// Each entry is a 128-bit mask: lane = 0xFFFFFFFF if written, 0 if not.
// XYZW is 4 bits: X=bit3, Y=bit2, Z=bit1, W=bit0
// Lane order in NEON: [0]=x, [1]=y, [2]=z, [3]=w
alignas(16) static const u32 s_cop2DestMasks[16][4] = {
	{0x00000000, 0x00000000, 0x00000000, 0x00000000}, // 0000
	{0x00000000, 0x00000000, 0x00000000, 0xFFFFFFFF}, // 000W
	{0x00000000, 0x00000000, 0xFFFFFFFF, 0x00000000}, // 00Z0
	{0x00000000, 0x00000000, 0xFFFFFFFF, 0xFFFFFFFF}, // 00ZW
	{0x00000000, 0xFFFFFFFF, 0x00000000, 0x00000000}, // 0Y00
	{0x00000000, 0xFFFFFFFF, 0x00000000, 0xFFFFFFFF}, // 0Y0W
	{0x00000000, 0xFFFFFFFF, 0xFFFFFFFF, 0x00000000}, // 0YZ0
	{0x00000000, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF}, // 0YZW
	{0xFFFFFFFF, 0x00000000, 0x00000000, 0x00000000}, // X000
	{0xFFFFFFFF, 0x00000000, 0x00000000, 0xFFFFFFFF}, // X00W
	{0xFFFFFFFF, 0x00000000, 0xFFFFFFFF, 0x00000000}, // X0Z0
	{0xFFFFFFFF, 0x00000000, 0xFFFFFFFF, 0xFFFFFFFF}, // X0ZW
	{0xFFFFFFFF, 0xFFFFFFFF, 0x00000000, 0x00000000}, // XY00
	{0xFFFFFFFF, 0xFFFFFFFF, 0x00000000, 0xFFFFFFFF}, // XY0W
	{0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0x00000000}, // XYZ0
	{0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF}, // XYZW
};

// ========================================================================
//  VF register load/store helpers
// ========================================================================

// ========================================================================
//  EP-2b: compile-time VF/ACC residency cache for hand-rolled COP2 macro ops
// ========================================================================
// The hand-rolled macro FMAC bodies used to round-trip every operand and
// result through VU0 memory (2 q-loads + 1-2 q-stores per op). Consecutive
// COP2 macro ops in a block reuse a small set of VF registers plus ACC, so a
// tiny compile-time cache keeps them resident in q16..q20 and the op bodies
// compute 3-operand NEON straight from the cache registers.
//
// Register choice: q16-q20 and q23-q24 have no fixed user in EE-block
// emission context (q21/q22 = the COP2 flag run, cop2FlagRunClose;
// q0-q7 = allocator temp/FPR first-fit + vtlb data + mVU macro window,
// q8/q9 = pinned FPU clamp constants, q10-q15 = allocator GPR-quad/FPR homes,
// q25/q26 = SL-13 clamp-constant broadcasts (cop2EnsureClampConsts below),
// q27/q28 = VOPMULA/VCLIP + flag-body scratch, q29-q31 = per-op scratch).
// They are caller-saved and NOT preserved by the fastmem fault thunk (which
// only saves allocator-tracked regs), so the cache must never survive any op
// that can reach a C call or a fastmem access — which the seam policy below
// guarantees. The one structural overlap is the EE allocator's FPR/FPACC/TEMP
// *fallback* range (first-fit reaches q16+ only when q0-q15 minus q8/q9 are
// all live): cop2VfCacheClaimSlot() evicts any allocator residency from the
// claimed host reg before use.
//
// Seam policy (who kills the cache):
//  - recompileNextInstruction flushes the cache for every op that is NOT a
//    cache-aware hand-rolled COP2 op (cop2OpPreservesVfCache) — covers the
//    mVU-reuse wrappers, transfers, VDIV-family raw lane reads, VCALLMS,
//    LQC2/SQC2, MMI/FPU, branches, everything unknown.
//  - iFlushCall flushes (covers the conditional-VU0-sync C calls inside
//    whitelisted ops — emitted BEFORE the runtime Tbz, so the writebacks sit
//    on the unconditional path — and every block tail, which all run
//    iFlushCall(FLUSH_EVERYTHING)).
//  - SetBranchImm/SetBranchImmCall/SetBranchReg snapshot the compile-time
//    state around their body and restore it: each branch fork's tail emits
//    its own writebacks (the values stay register-resident along both
//    runtime paths), and the sibling fork re-emits its own.
//  - SaveBranchState/LoadBranchState snapshot/restore the state so a
//    per-fork delay-slot COP2 op can't leak residency into the other fork.
//
// Dirty values are written back on eviction, flush, and fork tails. VF0 is
// never written by the dest-mask paths (hardware read-only), so its slot is
// always clean and the frequent VF0 operand loads become cache hits.

// Cop2VfCacheState is declared in iR5900-arm64.h (branch emitters snapshot it).
static constexpr int kCop2VfCacheSlots = 5;
static constexpr int kCop2VfCacheFirstQ = 16; // q16..q20
static constexpr int kCop2VfCacheACC = 32;    // pseudo VF index for ACC
static_assert(std::size(Cop2VfCacheState{}.slot) == kCop2VfCacheSlots);

static Cop2VfCacheState s_cop2VfCache;

static a64::VRegister cop2VfSlotReg(int slot)
{
	return a64::VRegister(kCop2VfCacheFirstQ + slot, 128);
}

static a64::MemOperand cop2VfHome(int vf)
{
	return (vf == kCop2VfCacheACC) ? armVU0Mem(&VU0.ACC) : armVU0Mem(&VU0.VF[vf]);
}

void cop2VfCacheReset()
{
	for (auto& s : s_cop2VfCache.slot)
	{
		s.vf = -1;
		s.dirty = false;
		s.lastUse = 0;
	}
	s_cop2VfCache.tick = 0;
	s_cop2VfCache.flagRunOpen = false;
}

Cop2VfCacheState cop2VfCacheGetState()
{
	return s_cop2VfCache;
}

void cop2VfCacheSetState(const Cop2VfCacheState& state)
{
	s_cop2VfCache = state;
}

// Emit writebacks for dirty slots WITHOUT touching compile-time state.
// Used by flush; fork tails get the same effect via GetState/SetState
// around the destructive flush inside iFlushCall.
static void cop2VfCacheEmitWritebacks()
{
	for (int i = 0; i < kCop2VfCacheSlots; i++)
	{
		if (s_cop2VfCache.slot[i].vf >= 0 && s_cop2VfCache.slot[i].dirty)
			armAsm->Str(cop2VfSlotReg(i), cop2VfHome(s_cop2VfCache.slot[i].vf));
	}
}

void cop2VfCacheFlush()
{
	cop2VfCacheEmitWritebacks();
	for (auto& s : s_cop2VfCache.slot)
	{
		s.vf = -1;
		s.dirty = false;
	}
}

static int cop2VfCacheLookup(int vf)
{
	for (int i = 0; i < kCop2VfCacheSlots; i++)
	{
		if (s_cop2VfCache.slot[i].vf == vf)
		{
			s_cop2VfCache.slot[i].lastUse = ++s_cop2VfCache.tick;
			return i;
		}
	}
	return -1;
}

// Claim a slot for `vf`: reuse its existing slot, else evict the LRU victim
// (emitting the victim's writeback if dirty) and detach any EE-allocator
// residency from the host reg (the FPR/FPACC/TEMP fallback range overlaps —
// see the header comment). fill=true loads the current memory value into the
// slot; full-overwrite writers pass fill=false.
static int cop2VfCacheClaimSlot(int vf, bool fill)
{
	int slot = cop2VfCacheLookup(vf);
	if (slot < 0)
	{
		slot = 0;
		for (int i = 1; i < kCop2VfCacheSlots; i++)
		{
			if (s_cop2VfCache.slot[i].vf < 0)
			{
				slot = i;
				break;
			}
			if (s_cop2VfCache.slot[slot].vf >= 0 &&
				s_cop2VfCache.slot[i].lastUse < s_cop2VfCache.slot[slot].lastUse)
				slot = i;
		}

		if (s_cop2VfCache.slot[slot].vf >= 0 && s_cop2VfCache.slot[slot].dirty)
			armAsm->Str(cop2VfSlotReg(slot), cop2VfHome(s_cop2VfCache.slot[slot].vf));

		// Structural guard: evict any allocator residency from the host reg
		// (writes back a live FPR/temp if the fallback path ever placed one
		// here; a no-op in practice).
		_freeNEONreg(kCop2VfCacheFirstQ + slot);

		s_cop2VfCache.slot[slot].vf = static_cast<s8>(vf);
		s_cop2VfCache.slot[slot].dirty = false;
		s_cop2VfCache.slot[slot].lastUse = ++s_cop2VfCache.tick;
		if (fill)
			armAsm->Ldr(cop2VfSlotReg(slot), cop2VfHome(vf));
	}
	return slot;
}

// Fetch VF[vf] (or ACC via kCop2VfCacheACC) as a READ-ONLY operand register.
// Cache hit: the resident slot reg, no emission. Miss: allocates a slot and
// loads it (same 1-insn cost as the old direct Ldr; later uses are free).
// Callers must NEVER write the returned register — compute 3-operand into
// scratch instead.
static a64::VRegister cop2GetVF(int vf)
{
	return cop2VfSlotReg(cop2VfCacheClaimSlot(vf, true));
}

static a64::VRegister cop2GetACC()
{
	return cop2GetVF(kCop2VfCacheACC);
}

// Copy VF[vf] into `qreg` for bodies that must mutate the value in place
// (saturated FTOI, VMOVE): cache hit costs a Mov instead of a Ldr; a miss
// loads memory directly WITHOUT claiming a slot, so the cost never exceeds
// the old direct load.
static void cop2LoadVFViaCache(const a64::VRegister& qreg, int vf)
{
	const int slot = cop2VfCacheLookup(vf);
	if (slot >= 0)
	{
		if (qreg.GetCode() != cop2VfSlotReg(slot).GetCode())
			armAsm->Mov(qreg.V16B(), cop2VfSlotReg(slot).V16B());
	}
	else
		armAsm->Ldr(qreg, cop2VfHome(vf));
}

// ========================================================================
//  Dest field masking
// ========================================================================

// Apply dest mask: merge 'result' in RQSCRATCH into VU0.VF[fdReg], writing
// only the lanes selected by `xyzw`. The variants without an explicit `xyzw`
// read it from the instruction (_XYZW_cop2); the explicit ones are for the
// bodies that compute into a register other than RQSCRATCH.
// Map a single-bit dest mask to its vector lane / VF.UL index:
// bit3=x→lane0, bit2=y→lane1, bit1=z→lane2, bit0=w→lane3.
static __fi int cop2SingleLaneFromMask(int xyzw)
{
	switch (xyzw)
	{
		case 0x8: return 0; // x
		case 0x4: return 1; // y
		case 0x2: return 2; // z
		case 0x1: return 3; // w
		default:  return -1;
	}
}

// Store one 32-bit lane of `result` into base[lane]. Lane 0 is a plain Str
// of the S view (imm-offset addressing works). Lanes 1-3 use ST1 {Vt.S}[i],
// which — like LD1R (see armLd1rVU0) — silently drops an immediate offset
// outside Debug builds, so the address is materialized with a single ADD
// (VURegs fields are within imm12 of RVU0).
static void cop2StoreSingleLane(const a64::VRegister& result, const void* base, int lane)
{
	if (lane == 0)
	{
		armAsm->Str(result.S(), armVU0Mem(base));
		return;
	}
	const ptrdiff_t off = reinterpret_cast<const u8*>(base) - reinterpret_cast<const u8*>(&VU0) + lane * 4;
	armAsm->Add(RSCRATCHADDR, RVU0, off);
	armAsm->St1(result.V4S(), lane, a64::MemOperand(RSCRATCHADDR));
}

// Pick the register an op should compute its (to-be-clamped) result into: for
// a full-mask write to a non-zero fd, that is fd's cache slot itself — claimed
// no-fill up front so the arithmetic lands in place and the dest-mask step
// emits NOTHING (a singleton write costs exactly the old direct store, paid at
// the next seam's writeback). Everything else computes into RQSCRATCH.
// Invariant: call this AFTER fetching the op's cache operands; the ≤4 distinct
// claims per op (fs, ft, ACC, fd) never evict each other with 5 slots.
static a64::VRegister cop2ResultReg(int fdReg, int xyzw)
{
	if (xyzw == 0xF && fdReg != 0)
		return cop2VfSlotReg(cop2VfCacheClaimSlot(fdReg, /*fill=*/false));
	return RQSCRATCH;
}

static a64::VRegister cop2ResultRegACC(int xyzw)
{
	if (xyzw == 0xF)
		return cop2VfSlotReg(cop2VfCacheClaimSlot(kCop2VfCacheACC, /*fill=*/false));
	return RQSCRATCH;
}

// Write the (clamped) result in `result` into VF[fd] under the dest mask,
// cache-aware: the value lands in (or merges into) fd's cache slot instead of
// memory, marked dirty for writeback at the next seam. When `result` came
// from cop2ResultReg it already IS the slot — the full-mask path then only
// marks dirty. Single-lane writes to an UNCACHED fd stay write-through —
// allocating (fill load + Ins) would cost more than today's 1-2 insn lane
// store.
static void cop2ApplyDestMaskExplicit(int fdReg, int xyzw,
	const a64::VRegister& result = RQSCRATCH)
{
	if (xyzw == 0 || fdReg == 0)
		return; // VF0 is hardware read-only; all dest-mask writes drop

	if (xyzw == 0xF)
	{
		const int slot = cop2VfCacheClaimSlot(fdReg, /*fill=*/false);
		if (result.GetCode() != cop2VfSlotReg(slot).GetCode())
			armAsm->Mov(cop2VfSlotReg(slot).V16B(), result.V16B());
		s_cop2VfCache.slot[slot].dirty = true;
		return;
	}

	// Single-lane fast path: one lane insert into a cached fd, or the 1-2 insn
	// direct lane store when uncached.
	const int lane = cop2SingleLaneFromMask(xyzw);
	if (lane >= 0)
	{
		const int slot = cop2VfCacheLookup(fdReg);
		if (slot >= 0)
		{
			armAsm->Ins(cop2VfSlotReg(slot).V4S(), lane, result.V4S(), lane);
			s_cop2VfCache.slot[slot].dirty = true;
			return;
		}
		cop2StoreSingleLane(result, &VU0.VF[fdReg], lane);
		return;
	}

	// Partial mask: when fd is RESIDENT, merge into the cached value and keep
	// the merge in the slot (hit: 3 insns vs the old 4, plus dirty
	// coalescing). When fd is NOT cached, stay write-through — allocating
	// here costs an extra insn (fill + merge + Mov + deferred store) over the
	// old load/merge/store shape.
	const int slot = cop2VfCacheLookup(fdReg);
	armAsm->Ldr(RQSCRATCH2, armCpuRegMem(&_cpuRegistersPack.cop2Rec.destMasks[xyzw]));
	if (slot >= 0)
	{
		armAsm->Bsl(RQSCRATCH2.V16B(), result.V16B(), cop2VfSlotReg(slot).V16B());
		armAsm->Mov(cop2VfSlotReg(slot).V16B(), RQSCRATCH2.V16B());
		s_cop2VfCache.slot[slot].dirty = true;
		return;
	}
	armAsm->Ldr(RQSCRATCH3, armVU0Mem(&VU0.VF[fdReg]));
	armAsm->Bsl(RQSCRATCH2.V16B(), result.V16B(), RQSCRATCH3.V16B());
	armAsm->Str(RQSCRATCH2, armVU0Mem(&VU0.VF[fdReg]));
}

static void cop2ApplyDestMask(int fdReg)
{
	cop2ApplyDestMaskExplicit(fdReg, _XYZW_cop2);
}

static void cop2ApplyDestMaskACCExplicit(const a64::VRegister& result, int xyzw)
{
	if (xyzw == 0)
		return;

	if (xyzw == 0xF)
	{
		const int slot = cop2VfCacheClaimSlot(kCop2VfCacheACC, /*fill=*/false);
		if (result.GetCode() != cop2VfSlotReg(slot).GetCode())
			armAsm->Mov(cop2VfSlotReg(slot).V16B(), result.V16B());
		s_cop2VfCache.slot[slot].dirty = true;
		return;
	}

	// Single-lane fast path — mirrors cop2ApplyDestMaskExplicit.
	const int lane = cop2SingleLaneFromMask(xyzw);
	if (lane >= 0)
	{
		const int slot = cop2VfCacheLookup(kCop2VfCacheACC);
		if (slot >= 0)
		{
			armAsm->Ins(cop2VfSlotReg(slot).V4S(), lane, result.V4S(), lane);
			s_cop2VfCache.slot[slot].dirty = true;
			return;
		}
		cop2StoreSingleLane(result, &VU0.ACC, lane);
		return;
	}

	// Partial mask — same resident-only policy as the VF variant above.
	const int slot = cop2VfCacheLookup(kCop2VfCacheACC);
	armAsm->Ldr(RQSCRATCH2, armCpuRegMem(&_cpuRegistersPack.cop2Rec.destMasks[xyzw]));
	if (slot >= 0)
	{
		armAsm->Bsl(RQSCRATCH2.V16B(), result.V16B(), cop2VfSlotReg(slot).V16B());
		armAsm->Mov(cop2VfSlotReg(slot).V16B(), RQSCRATCH2.V16B());
		s_cop2VfCache.slot[slot].dirty = true;
		return;
	}
	armAsm->Ldr(RQSCRATCH3, armVU0Mem(&VU0.ACC));
	armAsm->Bsl(RQSCRATCH2.V16B(), result.V16B(), RQSCRATCH3.V16B());
	armAsm->Str(RQSCRATCH2, armVU0Mem(&VU0.ACC));
}

static void cop2ApplyDestMaskACC(const a64::VRegister& result)
{
	cop2ApplyDestMaskACCExplicit(result, _XYZW_cop2);
}

// COP2 accesses VU0 memory, not cpuRegs GPRs — no EE register flush needed.

// ========================================================================
//  PS2 VU float clamping
// ========================================================================
// PS2 VU has no infinities — overflow clamps to ±FLT_MAX (0x7f7fffff).
// NEON FPCR has FZ=1 (denormals flushed to zero), so only post-op clamping is needed.
// FMINNM/FMAXNM match x86 MINPS/MAXPS semantics: NaN → non-NaN operand.
//
// FPCR.FZ here is measured, not assumed: a real boot logs FPCR = 0x1c00000
// inside the EE dispatcher -- FZ set and RMode = ChopZero, from
// EmuConfig.Cpu.FPUFPCR, whose default is DAZ+FTZ+ChopZero (Pcsx2Config.cpp
// DEFAULT_FPU_FP_CONTROL_REGISTER). The recompiler test harness runs FPCR = 0
// instead (RecompilerTestEnvironment.cpp mirrors CPUThreadInitialize and stops
// before the VM applies FPUFPCR), so denormals survive there and not in a
// default game.
//
// That is not a licence to depend on the hardware: DenormalsAreZero is a
// per-unit user setting (EmuCore/CPU: FPU/VU0/VU1.DenormalsAreZero), so FZ can
// be off in production too. Modelling the FZ-off case in software is deferred
// to the pending COP2 U/O redesign; the DISABLED tripwires in
// vu_sticky_console_conformance_tests.cpp record what it owes.

// VCLIP clip-bit weights, one per comparison, in the halfword order the UZP1
// in recCOP2_VCLIP leaves them: the four +component comparisons ([+x@bit0,
// +y@bit2, +z@bit4]) and then the four -component ones ([-x@bit1, -y@bit3,
// -z@bit5]). The w lane is not a clip result, so its weight is zero in both
// halves. The six weights are distinct powers of two, so the horizontal Addv
// that collapses them is the OR the bit layout wants.
alignas(16) static const u16 s_cop2ClipWeights[8] = {1, 4, 16, 0, 2, 8, 32, 0};

// The COP2 emitters reach the constants above — plus the denormalized
// status-flag scratch — through _cpuRegistersPack.cop2Rec with single
// [RSTATE, #imm] accesses (see EeCop2RecState, R5900.h) instead of a 3-insn
// absolute-address materialization per use. Q-form LDR needs a 16-aligned
// offset; the whole block must sit inside the 32-bit unsigned-imm12 window.
static_assert(offsetof(cpuRegistersPack, cop2Rec) % 16 == 0);
static_assert(offsetof(cpuRegistersPack, cop2Rec) + sizeof(EeCop2RecState) <= 16380,
	"EeCop2RecState must stay within W-imm12 reach of RSTATE");

// (Re)write the pack copies of the COP2 rec constants. Called from
// recResetRaw, so the harnesses that reset the rec before compiling are
// covered too.
void cop2RecWritePackConstants()
{
	EeCop2RecState& st = _cpuRegistersPack.cop2Rec;
	for (int d = 0; d < 32; d++)
		st.guardShift[d] = static_cast<s8>(d < 2 ? -32 : d < 25 ? d - 33 : 0);
	st.mulScale[0] = -0x1p-48f;
	st.mulScale[1] = -0x1p-31f;
	memcpy(st.destMasks, s_cop2DestMasks, sizeof(st.destMasks));
	memcpy(st.clipWeights, s_cop2ClipWeights, sizeof(st.clipWeights));
	// cop2FlagRunClose: halfwords 0-3 test the MAC copy's Z, S, U and O
	// nibbles into STATUS bits 0-3 (current), halfwords 4-7 the sticky copy's
	// into bits 6-9 (ZS, SS, US, OS).
	static constexpr u16 kNibbleMask[8] = {0x000F, 0x00F0, 0x0F00, 0xF000, 0x000F, 0x00F0, 0x0F00, 0xF000};
	static constexpr u16 kNibbleWeights[8] = {0x001, 0x002, 0x004, 0x008, 0x040, 0x080, 0x100, 0x200};
	memcpy(st.flagNibbleMask, kNibbleMask, sizeof(st.flagNibbleMask));
	memcpy(st.flagNibbleWeights, kNibbleWeights, sizeof(st.flagNibbleWeights));
	st.denormStatusFlag = 0;
}

// =========================================================================
//  SL-13: clamp-constant broadcast residency (q25/q26)
// =========================================================================
// The clamp bounds live register-resident: q25 = maxFloat.4S (+FLT_MAX per
// lane), q26 = minFloat.4S (-FLT_MAX per lane). Both are excluded from the
// EE NEON allocator pool (NEON_RESERVED_COP2_CLAMPMAX/MIN, iCore-arm64.cpp)
// and from the COP2 macro-mode mVU pool (microRegAlloc::reset(cop2mode)), so
// no EE-block emission can clobber them. Re-materialization is 2 Dups from
// the pinned s8 = +FLT_MAX / s9 = -FLT_MAX callee-saved scalars
// (_DynGen_EnterRecompiledCode) — no memory access, and the sources survive
// every C call by AAPCS64.
//
// Compile-time validity discipline (s_cop2ClampConstsValid):
//  - false at block start; the first clamp site emits the 2 Dups.
//  - iFlushCall (ANY flushtype — every real C-call seam) invalidates: the
//    callee may clobber caller-saved q25/q26. The next clamp site re-Dups.
//  - The VPU_STAT-conditional sync seams do NOT invalidate: the shared sync
//    stubs re-Dup unconditionally on their taken path after the C calls
//    (always sound — q25/q26 can hold nothing else), and their fast path
//    touches no NEON.
//  - Fastmem sites do NOT invalidate: vtlbGetLiveRegisterMasks ORs q25/q26
//    into the recorded fpr_bitmask while valid, so a backpatched slowmem
//    thunk save/restores them around its C call like any live register.
//  - The mVU-reuse macro wrappers do NOT invalidate: their pool excludes
//    q25/q26 under cop2mode and they emit no C calls.
//  - Branch forks and superblock side exits snapshot/restore the flag via
//    BranchCompileState (iR5900-arm64.cpp).
// Establishment must stay on unconditionally-executed emission paths — never
// emit the Dups inside a runtime-conditional arm (a post-merge site compiled
// valid would be wrong on the arm that skipped them). All current clamp
// sites are straight-line within their op bodies.

static bool s_cop2ClampConstsValid = false;

#ifdef PCSX2_RECOMPILER_TESTS
u32 g_cop2ClampConstEstablishCount = 0;
#endif

bool cop2ClampConstsValid()
{
	return s_cop2ClampConstsValid;
}

void cop2ClampConstsSetValid(bool valid)
{
	s_cop2ClampConstsValid = valid;
}

void cop2ClampConstsInvalidate()
{
	s_cop2ClampConstsValid = false;
}

static void cop2EnsureClampConsts()
{
	if (s_cop2ClampConstsValid)
		return;
	armAsm->Dup(a64::v25.V4S(), a64::v8.V4S(), 0); // +FLT_MAX broadcast
	armAsm->Dup(a64::v26.V4S(), a64::v9.V4S(), 0); // -FLT_MAX broadcast
	s_cop2ClampConstsValid = true;
#ifdef PCSX2_RECOMPILER_TESTS
	g_cop2ClampConstEstablishCount++;
#endif
}

// Clamp the result register to [-FLT_MAX, +FLT_MAX] (removes infinities and
// NaNs). FMINNM/FMAXNM match x86 MINPS/MAXPS semantics: NaN → non-NaN operand.
static void cop2ClampResultReg(const a64::VRegister& result)
{
	cop2EnsureClampConsts();
	armAsm->Fminnm(result.V4S(), result.V4S(), a64::v25.V4S()); // clamp to +FLT_MAX
	armAsm->Fmaxnm(result.V4S(), result.V4S(), a64::v26.V4S()); // clamp to -FLT_MAX
}

// The same bounds for an operand on its way into the FMAC, where the pair above
// is the wrong shape: FMINNM answers a NaN with its other operand, so every
// exponent-255 word came out +FLT_MAX and a negative one arrived having lost
// its sign. The VU has no NaN -- that word is an ordinary number a binade above
// FLT_MAX -- so what is bounded here is the magnitude.
//
// -max * 0xFFFFFFFF is where the lost sign showed: a product of two negatives,
// which the console saturates at +0x7FFFFFFF and a sign-losing clamp turns
// negative. Moving the magnitude down a binade is still the trade the emitters
// make for having no top binade to hold it in.
//
// The two integer minimums are microVU's mVUclamp2, whose bounds are these same
// two registers read as words: SMIN against +FLT_MAX bounds the positives and
// leaves every negative alone, UMIN against -FLT_MAX bounds the negatives and
// leaves every positive alone. A denormal comes through where the float pair
// flushed it, which is what the arithmetic's own FZ does to it anyway.
//
// `dst` may be `src`.
static void cop2ClampOperandInto(const a64::VRegister& dst, const a64::VRegister& src)
{
	cop2EnsureClampConsts();
	armAsm->Smin(dst.V4S(), src.V4S(), a64::v25.V4S());
	armAsm->Umin(dst.V4S(), dst.V4S(), a64::v26.V4S());
}

// At vuClampMode 2, bound both multiplicands of every product, as microVU's
// mVUclamp3 does. Zero times an exponent-255 word is zero on the VU but NaN on
// the host. Adder operands stay unbounded (see recCOP2_VSUB), and unlike
// microVU's mode 2 the bound keeps the sign. Modes 3 and 4 bound nothing and
// take the top of the range through their range check (cop2RangeChecked).
static bool cop2ClampProducts()
{
	return CHECK_VU_EXTRA_OVERFLOW(0);
}

// `src` bounded into `dst` when cop2ClampProducts() asks for it, else `src`.
static a64::VRegister cop2ProductOperand(const a64::VRegister& dst, const a64::VRegister& src)
{
	if (!cop2ClampProducts())
		return src;
	cop2ClampOperandInto(dst, src);
	return dst;
}

static void cop2ClampResult()
{
	cop2ClampResultReg(RQSCRATCH);
}

// Defined with the flag update below.
static bool cop2StatusFlagLive();
static bool cop2MacFlagLive();

// The arithmetic of vuClampMode 0 to 2: the plain host op. Modes 3 and 4 run
// theirs in cop2EmitRangeFmac.
static void cop2EmitAdd(const a64::VRegister& dst, const a64::VRegister& a, const a64::VRegister& b)
{
	armAsm->Fadd(dst.V4S(), a.V4S(), b.V4S());
}

static void cop2EmitSub(const a64::VRegister& dst, const a64::VRegister& a, const a64::VRegister& b)
{
	armAsm->Fsub(dst.V4S(), a.V4S(), b.V4S());
}

static void cop2EmitMul(const a64::VRegister& dst, const a64::VRegister& a, const a64::VRegister& b)
{
	armAsm->Fmul(dst.V4S(), a.V4S(), b.V4S());
}

// ========================================================================
//  The adder's guard bits
// ========================================================================
// armEmitVuGuardMask (VuFmacFlags-arm64.h) carries the rule; here it stands
// between the operands and the add, which is what makes the sum the
// interpreter's chopped exact one. vuClampMode 4, from cop2EmitExactRangeFmac.
//
// q27/q28/q29 hold the masks and q23/q24 hold the table. The caller has
// evicted any allocator fallback in those two slots.
//
// `cancel` is the subtract forms' rule that equal VU words give +0. The host
// subtract gives a NaN for an exponent-255 pair and -0 under round toward
// minus infinity, so the lanes the compare finds equal are cleared. MSUB
// passes false, since its rounded product cannot establish operand equality.
static void cop2EmitGuardedAddSub(const a64::VRegister& dst, const a64::VRegister& a,
	const a64::VRegister& b, bool issub, bool cancel)
{
	const a64::VRegister sel = a64::VRegister(27, 128);
	const a64::VRegister mask = a64::VRegister(28, 128);
	const a64::VRegister tmp = RQSCRATCH3;
	for (const a64::VRegister& r : {dst, a, b})
		pxAssert(r.GetCode() < 27 || r.GetCode() > 29);

	const auto& shift = _cpuRegistersPack.cop2Rec.guardShift;
	armAsm->Ldr(a64::q23, armCpuRegMem(&shift[0]));
	armAsm->Ldr(a64::q24, armCpuRegMem(&shift[16]));
	armEmitVuGuardMask(sel, tmp, a, b, mask, a64::v23, a64::v24);
	if (!issub)
	{
		armAsm->Fadd(dst.V4S(), sel.V4S(), tmp.V4S());
		return;
	}
	if (cancel)
		armAsm->Cmeq(mask.V4S(), sel.V4S(), tmp.V4S());
	armAsm->Fsub(dst.V4S(), sel.V4S(), tmp.V4S());
	if (cancel)
		armAsm->Bic(dst.V16B(), dst.V16B(), mask.V16B());
}

// The multiplier's one-ULP deficit (armEmitVuDefectiveMul), on every product a
// COP2 macro op forms at vuClampMode 4, from cop2EmitExactRangeFmac. The model
// wants two scratch registers: RQSCRATCH3 and `u`, which the caller names.

#ifdef PCSX2_RECOMPILER_TESTS
static u32 s_cop2MulBandCalls = 0;
u32 cop2TestMulBandCalls()
{
	return s_cop2MulBandCalls;
}
#endif

// The COP2 macro path keeps its operands in the recompiler's own state, which
// the pinned base register addresses with a plain offset. VuMulBand.h explains
// why microVU needs a separate area.
//
// A product at the host maximum of either sign is an overflow, or a product in
// exponent 255, that the host's chop stopped there. The range check after the
// multiply sends every such lane to the exact model, so it has to reach the
// check as it is: one step lower it would pass as an ordinary number. The
// helper decides each lane on its own, so it is given every lane and those
// are put back.
static EEFPU_MODEL_CALL void cop2MulShortTailBand()
{
	EeCop2RecState& st = _cpuRegistersPack.cop2Rec;
	u32 top[4];
	for (int i = 0; i < 4; i++)
		top[i] = st.bandProduct[i];
	vuMulShortTailBandLanes(st.bandFs, st.bandFt, st.bandProduct);
	for (int i = 0; i < 4; i++)
	{
		if ((top[i] & 0x7FFFFFFFu) == 0x7F7FFFFFu)
			st.bandProduct[i] = top[i];
	}
#ifdef PCSX2_RECOMPILER_TESTS
	s_cop2MulBandCalls++;
#endif
}

// The model seam is the same at every site (EeFpuModelCall-arm64.h), so it is
// emitted once with the dispatchers and each site is left with a bl.
enum : int
{
	kCop2ModelStubDivide,
	kCop2ModelStubSqrtBits,
	kCop2ModelStubRecipSqrt,
	kCop2ModelStubMulShortTailBand,
	kCop2ModelStubCount
};
static const u8* s_cop2ModelStubs[kCop2ModelStubCount];

static EeFpuModelCallee cop2ModelCallee(int kind)
{
	using namespace EeFpuModelFrame;
	switch (kind)
	{
		case kCop2ModelStubDivide:
			return {reinterpret_cast<const void*>(&EeFpuModel::Divide), kVecNone};
		case kCop2ModelStubSqrtBits:
			return {reinterpret_cast<const void*>(&EeFpuModel::SqrtBits), kVecSqrt};
		case kCop2ModelStubRecipSqrt:
			return {reinterpret_cast<const void*>(&EeFpuModel::RecipSqrt), kVecSqrt};
		case kCop2ModelStubMulShortTailBand:
			return {reinterpret_cast<const void*>(&cop2MulShortTailBand), kVecNone};
		default: break;
	}
	pxFail("unknown model stub");
	return {nullptr, 8};
}

static void cop2RangeForgetStubs();

void cop2DynGenModelStubs()
{
	for (int kind = 0; kind < kCop2ModelStubCount; kind++)
		s_cop2ModelStubs[kind] = armDynGenEeFpuModelStub(cop2ModelCallee(kind));
	cop2RangeForgetStubs();
}

static void cop2EmitMulWithResidue(const a64::VRegister& dst, const a64::VRegister& a,
	const a64::VRegister& b, const a64::VRegister& u)
{
	const a64::MemOperand bandFs = armCpuRegMem(&_cpuRegistersPack.cop2Rec.bandFs);
	const a64::MemOperand bandFt = armCpuRegMem(&_cpuRegistersPack.cop2Rec.bandFt);
	const a64::MemOperand bandProduct = armCpuRegMem(&_cpuRegistersPack.cop2Rec.bandProduct);
	const a64::VRegister& t = RQSCRATCH3;

	// The range check reads both operands after the multiply, so the product
	// never sits in an operand's register here.
	pxAssert(!dst.Is(a) && !dst.Is(b));

	armEmitVuDefectiveMul(dst, a, b, t, u, false, &RWARG2);

	// The condition below only has to avoid false negatives: eeMulOneUlpLow
	// checks the tail itself, so a lane sent to it unnecessarily comes back
	// unchanged. A lane the model already decremented has a residue of exactly
	// one ULP, which the exponent difference rejects.
	armAsm->Mov(t.V16B(), dst.V16B());
	armAsm->Fmls(t.V4S(), a.V4S(), b.V4S());

	armAsm->Shl(t.V4S(), t.V4S(), 1);
	armAsm->Ushr(t.V4S(), t.V4S(), 24);       // the residue's exponent
	armAsm->Shl(u.V4S(), dst.V4S(), 1);
	armAsm->Ushr(u.V4S(), u.V4S(), 24);       // the product's
	armAsm->Uqsub(u.V4S(), u.V4S(), t.V4S());
	armAsm->Ushr(u.V4S(), u.V4S(), 5);        // exponents at least 32 apart
	armAsm->Umin(u.V4S(), u.V4S(), t.V4S());  // and the residue is not zero
	armAsm->Umaxv(u.S(), u.V4S());
	armAsm->Fmov(RWARG1, u.S());
	armAsm->Orr(RWARG1, RWARG1, RWARG2); // plus the lanes the exponent test cut

	// The words saved here are the ones the multiply consumed, which are not
	// always VU0.VF[fs] and VU0.VF[ft]: callers pass broadcast lanes, VI[REG_Q],
	// VI[REG_I] and the rotated operands of the OP instructions. For most forms
	// there is no architectural register the helper could read instead. A lane
	// with an exponent-255 operand has an infinity or a NaN for a product, and
	// a lane that overflowed has the host maximum; the helper leaves both alone
	// (cop2MulShortTailBand), so they reach the range check as they are.
	a64::Label done;
	armAsm->Cbz(RWARG1, &done);
	armAsm->Str(a, bandFs);
	armAsm->Str(b, bandFt);
	armAsm->Str(dst, bandProduct);
	armEmitCall(s_cop2ModelStubs[kCop2ModelStubMulShortTailBand]);
	armAsm->Ldr(dst, bandProduct);
	armAsm->Bind(&done);
}

static void cop2EmitDefectiveMul(const a64::VRegister& dst, const a64::VRegister& a,
	const a64::VRegister& b, const a64::VRegister& pass)
{
	const auto& fpcr = EmuConfig.Cpu.FPUFPCR;
	if (fpcr.GetRoundMode() != FPRoundMode::ChopZero || !fpcr.GetFlushToZero())
	{
		cop2EmitMulWithResidue(dst, a, b, pass);
		return;
	}

	pxAssert(!dst.Is(a) && !dst.Is(b));
	armAsm->Ldr(a64::d24, armCpuRegMem(&_cpuRegistersPack.cop2Rec.mulScale));
	armEmitVuDefectiveMul(dst, a, b, RQSCRATCH3, pass, a64::v23, a64::v24);
	armAsm->Uminv(pass.S(), pass.V4S());
	armAsm->Fmov(RWARG1, pass.S());

	// The band helper expects the residue test's product, including the
	// exponent floor. Even an unwritten lane can select that helper for
	// the whole vector, so test and recompute all four together.
	recEmitColdIslandCbz(RWARG1, [dst, a, b, pass]() {
		cop2EmitMulWithResidue(dst, a, b, pass);
	});
}

// ========================================================================
//  vuClampMode 3 and 4: the host op, checked, and the exact model on a hit
// ========================================================================
// A PS2 float has no infinity and no NaN; exponent 255 holds ordinary numbers
// up to 0x7FFFFFFF. Every input at the top of the range shows in the result of
// the host add, subtract and multiply: an exponent-255 operand makes it an
// infinity or a NaN, and an overflow makes it FLT_MAX. Away from the top,
// under chop and flush-to-zero, the plain host word was the console's on every
// in-range row the console has been asked about; the last-bit differences of
// the adder's guard bits and the multiplier's deficit stay at mode 3, as at the
// modes below. So from mode 3 the FMAC bodies run the host op on the words as
// they are, with no operand or result clamp, and test the written lanes of the
// result for a magnitude at or above FLT_MAX. A multiply-add rounds twice, and
// a product that overflowed to FLT_MAX can be pulled back into range by the
// accumulator, so its product is tested too. A hit branches to the cold arena,
// which runs the instruction through the model the interpreter uses
// (EeFpuModel) on the words the host op read and puts the model's word in the
// lanes that failed the test, leaving the others as the host op wrote them.
// The flag update and the dest-mask write that follow read the result from
// there. At mode 3 MAC and STATUS carry sign and zero only, as at the modes
// below.
//
// Mode 4 runs the same check after its own in-range arithmetic: the adder's
// guard mask, the multiplier's deficit and the multiply's MAC U predicate
// (cop2EmitExactRangeFmac). A lane that hits takes the model's word, its MAC O
// bit, and for a multiply-add the sticky bits the model's product sets. A
// lane that does not hit keeps what that arithmetic wrote, and an overflow is
// never left to it. An overflowing lane always hits: its host result is FLT_MAX
// or an infinity, the deficit never moves a product that is not exact, and the
// short-tail band leaves the host maximum alone (cop2MulShortTailBand).
//
// The cold call passes its words through the pack: Fs in bandFs, Ft in bandFt,
// ACC in deficitPark, and the result comes back in bandProduct, with the
// model's overflow in bandFs and a multiply-add product's sticky bits in
// bandFt. Mode 4's multiply deficit uses the same four fields on the fast
// path, and is done with them before the check.
static bool cop2RangeChecked()
{
	return CHECK_VU_SIGN_OVERFLOW(0);
}

enum class Cop2RangeOp : u8
{
	Add,
	Sub,
	Mul,
	MAdd,
	MSub,
	Count
};

#ifdef PCSX2_RECOMPILER_TESTS
static u32 s_cop2RangeExactCalls = 0;
u32 cop2TestRangeExactCalls()
{
	return s_cop2RangeExactCalls;
}
#endif

// A multiply-add's product sets sticky bits of its own (VU_STAT_UPDATE's
// extraSticky), as MAC bits in the lane's own position, so that the flag run's
// OR over lanes stays a sum: Z for a zero, S for its sign, U and Z for an
// underflow, O for an overflow.
static __fi u32 cop2ProductStickyLane(const EeFpuModel::Result& p, int lane)
{
	const u32 bit = 1u << (3 - lane);
	u32 m = (p.bits >> 31) ? bit << 4 : 0;
	if (p.overflow)
		m |= bit << 12;
	else if (p.underflow)
		m |= bit | (bit << 8);
	else if ((p.bits & 0x7FFFFFFFu) == 0)
		m |= bit;
	return m;
}

// All four lanes of the instruction, by the interpreter's arithmetic. The cold
// body keeps the lanes that failed the range test. Besides the word, each lane
// leaves its overflow as a lane mask in bandFs and, for a multiply-add, its
// product's sticky bits in bandFt; mode 3 reads neither.
template <Cop2RangeOp Op>
static EEFPU_MODEL_CALL void cop2RangeExactLanes()
{
	EeCop2RecState& st = _cpuRegistersPack.cop2Rec;
	for (int i = 0; i < 4; i++)
	{
		const u32 fs = st.bandFs[i], ft = st.bandFt[i];
		EeFpuModel::Result r;
		u32 sticky = 0;
		if constexpr (Op == Cop2RangeOp::Add || Op == Cop2RangeOp::Sub)
		{
			r = EeFpuModel::AddSub(fs, ft, Op == Cop2RangeOp::Sub);
		}
		else if constexpr (Op == Cop2RangeOp::Mul)
		{
			r = EeFpuModel::Mul(fs, ft);
		}
		else
		{
			const EeFpuModel::Accumulate m = EeFpuModel::MulAccumulate(st.deficitPark[i], fs, ft, Op == Cop2RangeOp::MSub);
			r = m.result;
			sticky = cop2ProductStickyLane(m.product, i);
		}
		st.bandProduct[i] = r.bits;
		st.bandFs[i] = r.overflow ? 0xFFFFFFFFu : 0u;
		st.bandFt[i] = sticky;
	}
#ifdef PCSX2_RECOMPILER_TESTS
	s_cop2RangeExactCalls++;
#endif
}

static EeFpuModelCallee cop2RangeCallee(Cop2RangeOp op)
{
	using namespace EeFpuModelFrame;
	switch (op)
	{
		case Cop2RangeOp::Add: return {reinterpret_cast<const void*>(&cop2RangeExactLanes<Cop2RangeOp::Add>), kVecPoly};
		case Cop2RangeOp::Sub: return {reinterpret_cast<const void*>(&cop2RangeExactLanes<Cop2RangeOp::Sub>), kVecPoly};
		case Cop2RangeOp::Mul: return {reinterpret_cast<const void*>(&cop2RangeExactLanes<Cop2RangeOp::Mul>), kVecPoly};
		case Cop2RangeOp::MAdd: return {reinterpret_cast<const void*>(&cop2RangeExactLanes<Cop2RangeOp::MAdd>), kVecPoly};
		case Cop2RangeOp::MSub: return {reinterpret_cast<const void*>(&cop2RangeExactLanes<Cop2RangeOp::MSub>), kVecPoly};
		default: break;
	}
	pxFail("unknown range op");
	return {nullptr, 8};
}

#ifdef PCSX2_RECOMPILER_TESTS
int cop2TestGetRangeCalleeCount()
{
	return static_cast<int>(Cop2RangeOp::Count);
}
const void* cop2TestGetRangeCallee(int kind)
{
	return cop2RangeCallee(static_cast<Cop2RangeOp>(kind)).fn;
}
int cop2TestGetRangeCalleeVecEnd(int kind)
{
	return cop2RangeCallee(static_cast<Cop2RangeOp>(kind)).vecEnd;
}
#endif

// The stubs live in the cold arena, generated by the first cold body that
// calls each one after a reset (cop2DynGenModelStubs forgets them), so the
// dispatcher region and every block that follows it keep their addresses.
static const u8* s_cop2RangeStubs[static_cast<int>(Cop2RangeOp::Count)];

static void cop2RangeForgetStubs()
{
	for (const u8*& stub : s_cop2RangeStubs)
		stub = nullptr;
}

#ifdef PCSX2_RECOMPILER_TESTS
// Null until a cold body has made it since the last reset.
const u8* cop2TestGetRangeStub(int kind)
{
	return s_cop2RangeStubs[kind];
}
#endif

static const u8* cop2RangeStub(Cop2RangeOp op)
{
	const u8*& stub = s_cop2RangeStubs[static_cast<int>(op)];
	if (!stub)
	{
		a64::Label over;
		armAsm->B(&over);
		stub = armDynGenEeFpuModelStub(cop2RangeCallee(op));
		armAsm->Bind(&over);
	}
	return stub;
}

static bool cop2RangeAccumulates(Cop2RangeOp op)
{
	return op == Cop2RangeOp::MAdd || op == Cop2RangeOp::MSub;
}

// The cold body: the words the host op read, out through the pack, the model,
// and its words into the lanes of `out` that `pass` has clear. The call spares
// q8-q31, so `pass` and `out` are still what the fast path left.
static void cop2EmitRangeExactCall(Cop2RangeOp op, const a64::VRegister& a, const a64::VRegister& b,
	const a64::VRegister& acc, const a64::VRegister& out, const a64::VRegister& pass,
	const a64::VRegister& tmp)
{
	EeCop2RecState& st = _cpuRegistersPack.cop2Rec;
	armAsm->Str(a, armCpuRegMem(&st.bandFs));
	armAsm->Str(b, armCpuRegMem(&st.bandFt));
	if (cop2RangeAccumulates(op))
		armAsm->Str(acc, armCpuRegMem(&st.deficitPark));
	armEmitCall(cop2RangeStub(op));
	armAsm->Ldr(tmp, armCpuRegMem(&st.bandProduct));
	armAsm->Bif(out.V16B(), tmp.V16B(), pass.V16B());
}

// The OP ops' rotated operands, into a pair of registers the caller names:
//
//     fsRot = (fs.y, fs.z, fs.x, fs.w)
//     ftRot = (ft.z, ft.x, ft.y, I)
//
// Lane w's second multiplicand is the I register, not ft.w.
static void cop2EmitOpRotate(const a64::VRegister& fs, const a64::VRegister& ft,
	const a64::VRegister& fsRot, const a64::VRegister& ftRot)
{
	armAsm->Ext(fsRot.V16B(), fs.V16B(), fs.V16B(), 4);  // [y,z,w,x]
	armAsm->Ins(fsRot.V4S(), 2, fs.V4S(), 0);            // [y,z,x,x]
	armAsm->Ins(fsRot.V4S(), 3, fs.V4S(), 3);            // [y,z,x,w]

	armAsm->Ext(ftRot.V16B(), ft.V16B(), ft.V16B(), 8);  // [z,w,x,y]
	armAsm->Ins(ftRot.V4S(), 1, ft.V4S(), 0);            // [z,x,x,y]
	armAsm->Ins(ftRot.V4S(), 2, ft.V4S(), 1);            // [z,x,y,y]
	// LD1 (single lane) drops an immediate offset, as LD1R does.
	armAsm->Add(RSCRATCHADDR, RVU0, static_cast<int64_t>(
		reinterpret_cast<const u8*>(&VU0.VI[REG_I]) - reinterpret_cast<const u8*>(&VU0)));
	armAsm->Ld1(ftRot.V4S(), 3, a64::MemOperand(RSCRATCHADDR)); // [z,x,y,I]
}

// The test's verdict, `ok` (all ones in a lane whose result is below FLT_MAX),
// reduced over the written lanes to a branch into the cold arena. One lane is
// read out on its own; several have the others forced to pass before the
// minimum, which goes to `p` so that `ok` survives for the cold body.
static void cop2EmitRangeBranch(int xyzw, const a64::VRegister& ok, const a64::VRegister& p,
	std::function<void()> cold)
{
	const int lane = cop2SingleLaneFromMask(xyzw);
	if (lane >= 0)
	{
		armAsm->Umov(RWARG1, ok.V4S(), lane);
	}
	else
	{
		if (xyzw != 0xF)
		{
			armAsm->Ldr(p, armCpuRegMem(&_cpuRegistersPack.cop2Rec.destMasks[xyzw ^ 0xF]));
			armAsm->Orr(ok.V16B(), ok.V16B(), p.V16B());
		}
		armAsm->Uminv(p.S(), ok.V4S());
		armAsm->Fmov(RWARG1, p.S());
	}
	recEmitColdIslandCbz(RWARG1, std::move(cold));
}

// What the flag update after a checked FMAC reads: the result's register, and
// at mode 4 the multiply's exact-zero predicate (MAC U) and the MAC O
// predicate, NoVReg where the op or the mode has none.
struct Cop2RangeResult
{
	a64::VRegister out;
	a64::VRegister exactZero = a64::NoVReg;
	a64::VRegister overflow = a64::NoVReg;
};

static void cop2EmitRangeFlagUpdate(int xyzw, const Cop2RangeResult& r);
static a64::VRegister cop2EmitMulExactZero(int xyzw, const a64::VRegister& a, const a64::VRegister& b);
static Cop2RangeResult cop2EmitExactRangeFmac(Cop2RangeOp op, const a64::VRegister& rd, const a64::VRegister& a,
	const a64::VRegister& b, const a64::VRegister& acc, int xyzw, const a64::VRegister& rotFs,
	const a64::VRegister& rotFt);

// The checked FMAC: `a` op `b`, or acc +/- a * b, into `rd`. The result's
// register is `rd` unless `rd` is also a source, which the cold body still has
// to read after the host op: then the result goes to a scratch register and
// the caller's dest-mask write moves it.
//
// `rotFs` and `rotFt` are given by the OP forms, whose `a` and `b` are the
// rotation of those two (cop2RangeOpRotate). Mode 4 needs the rotated pair's
// registers for its own arithmetic and builds it again in the cold body.
//
// At mode 3, q27 holds the product and then the test's minimum, and q29 the
// per-lane pass mask, which the cold body reads. The sources and `rd` are
// cache slots, RQSCRATCH or RQSCRATCH2, and q28 only as a rotated OP operand,
// whose destination is never a source; a result moved off `rd` goes to q28.
static Cop2RangeResult cop2EmitRangeFmac(Cop2RangeOp op, const a64::VRegister& rd, const a64::VRegister& a,
	const a64::VRegister& b, const a64::VRegister& acc, int xyzw,
	const a64::VRegister& rotFs = a64::NoVReg, const a64::VRegister& rotFt = a64::NoVReg)
{
	if (CHECK_VU_EXACT(0))
		return cop2EmitExactRangeFmac(op, rd, a, b, acc, xyzw, rotFs, rotFt);

	const a64::VRegister p = a64::VRegister(27, 128);
	const a64::VRegister ok = RQSCRATCH3;
	const bool accumulates = cop2RangeAccumulates(op);
	for (const a64::VRegister& r : {rd, a, b})
		pxAssert(!r.Is(p) && !r.Is(ok));
	pxAssert(!accumulates || (!acc.Is(p) && !acc.Is(ok)));

	a64::VRegister out = rd;
	if (rd.Is(a) || rd.Is(b) || (accumulates && rd.Is(acc)))
		out = a64::VRegister(28, 128);
	pxAssert(out.Is(rd) || (!a.Is(out) && !b.Is(out) && !acc.Is(out)));

	// Nothing written, nothing to compute: the flag update clears MAC without
	// reading a result.
	if (xyzw == 0)
		return {out};

	cop2EnsureClampConsts();
	const a64::VRegister max = a64::v25;
	switch (op)
	{
		case Cop2RangeOp::Add: armAsm->Fadd(out.V4S(), a.V4S(), b.V4S()); break;
		case Cop2RangeOp::Sub: armAsm->Fsub(out.V4S(), a.V4S(), b.V4S()); break;
		case Cop2RangeOp::Mul: armAsm->Fmul(out.V4S(), a.V4S(), b.V4S()); break;
		default: armAsm->Fmul(p.V4S(), a.V4S(), b.V4S()); break;
	}

	// FACGT is true where |result| < FLT_MAX, and false for an infinity, a NaN
	// and FLT_MAX itself.
	if (accumulates)
	{
		armAsm->Facgt(ok.V4S(), max.V4S(), p.V4S());
		if (op == Cop2RangeOp::MAdd)
			armAsm->Fadd(out.V4S(), acc.V4S(), p.V4S());
		else
			armAsm->Fsub(out.V4S(), acc.V4S(), p.V4S());
		armAsm->Facgt(p.V4S(), max.V4S(), out.V4S());
		armAsm->And(ok.V16B(), ok.V16B(), p.V16B());
	}
	else
	{
		armAsm->Facgt(ok.V4S(), max.V4S(), out.V4S());
	}

	cop2EmitRangeBranch(xyzw, ok, p, [op, a, b, acc, out, ok, p]() { cop2EmitRangeExactCall(op, a, b, acc, out, ok, p); });
	return {out};
}

// Mode 4's form of the checked FMAC. The arithmetic is the exact in-range one,
// on the words as they are: the guard-masked add or subtract
// (cop2EmitGuardedAddSub), the multiply with its deficit
// (cop2EmitDefectiveMul), and for a multiply-add both in turn. Each of them
// shows the top of the range as an infinity, a NaN or FLT_MAX, as the plain op
// does. A multiply-add's product is tested before the accumulate and a lane
// that fails is made a NaN there, so that the one test on the sum sees it.
//
// A lane that hits takes the model's word, and in place of the pass mask the
// cold body leaves the complement of the model's overflow, so that after the
// join the inverted mask is the MAC O predicate: zero in every lane that did
// not hit, since a lane that overflows always does. A hit lane's U is zero:
// no top-of-range operand or overflow gives a result below 2^-126, and a
// multiply's exact-zero predicate already reads the zero operands that make
// its product zero. Z and S are read off the word.
//
// A multiply-add's multiply stage sets sticky bits of its own from the product
// (VU_STAT_UPDATE's extraSticky): SS for its sign, ZS for a zero, US and ZS for
// an underflow, OS for an overflow. They go straight into the flag run's OR
// (q21), which is opened here if this op starts the run: from the product the
// host formed in a lane whose product is in range, where that product's sign
// and zero are the model's and an underflow is a zero of nonzero operands,
// and from the model in a lane that hits.
//
// Registers: q27 is the deficit's scratch and then an exact-zero predicate;
// q28 the product's sticky bits or its test, then the minimum and the cold
// body's scratch; q29 the product test, then the pass mask and then the O
// predicate. A result moved off `rd`
// goes to RQSCRATCH, which no source of these forms is. The guard mask takes
// q27 to q29 for itself, so the OP forms' rotated pair, in RQSCRATCH2 and q28,
// does not live past the arithmetic and the cold body rotates Fs and Ft again.
static Cop2RangeResult cop2EmitExactRangeFmac(Cop2RangeOp op, const a64::VRegister& rd, const a64::VRegister& a,
	const a64::VRegister& b, const a64::VRegister& acc, int xyzw, const a64::VRegister& rotFs,
	const a64::VRegister& rotFt)
{
	const a64::VRegister q27 = a64::VRegister(27, 128);
	const a64::VRegister q28 = a64::VRegister(28, 128);
	const a64::VRegister ok = RQSCRATCH3;
	const bool accumulates = cop2RangeAccumulates(op);
	const bool rotated = rotFs.IsValid();
	for (const a64::VRegister& r : {rd, a, b})
		pxAssert(!r.Is(q27) && !r.Is(ok) && (rotated || !r.Is(q28)));
	pxAssert(!accumulates || (!acc.Is(q27) && !acc.Is(q28) && !acc.Is(ok)));

	Cop2RangeResult res{rd};
	if (rd.Is(a) || rd.Is(b) || (accumulates && rd.Is(acc)))
		res.out = RQSCRATCH;
	const a64::VRegister out = res.out;
	pxAssert(out.Is(rd) || (!a.Is(out) && !b.Is(out) && !acc.Is(out)));

	if (xyzw == 0)
		return res;

	const bool flagsLive = cop2StatusFlagLive() || cop2MacFlagLive();
	const bool productSticky = accumulates && cop2StatusFlagLive();
	// q23/q24 are outside the VF cache and the flag run. As for the cache,
	// evict any fallback FPR allocation before taking them as scratch.
	_freeNEONreg(23);
	_freeNEONreg(24);
	const a64::VRegister all = a64::VRegister(NEON_RESERVED_COP2_FLAGRUN_ALL, 128);
	if (productSticky && !s_cop2VfCache.flagRunOpen)
	{
		armAsm->Movi(all.V2D(), 0);
		s_cop2VfCache.flagRunOpen = true;
	}

	cop2EnsureClampConsts();
	const a64::VRegister max = a64::v25;
	if (op == Cop2RangeOp::Add || op == Cop2RangeOp::Sub)
	{
		// The equal-operand cancel of the subtract forms keeps x - x at +0
		// under every rounding mode.
		cop2EmitGuardedAddSub(out, a, b, op == Cop2RangeOp::Sub, op == Cop2RangeOp::Sub);
	}
	else
	{
		cop2EmitDefectiveMul(out, a, b, q27);
		if (op == Cop2RangeOp::Mul)
			res.exactZero = cop2EmitMulExactZero(xyzw, a, b);
	}
	if (accumulates)
	{
		if (productSticky)
		{
			u128 weights;
			for (int lane = 0; lane < 4; lane++)
				weights._u32[lane] = armPackLaneWeight(lane, static_cast<u32>(xyzw), /*reverse=*/true, 0, true, false);
			armEmitVuMulExactZero(q27, a, b, ok);
			armEmitPackSignZeroLanes(out, ok, q28, ok,
				[&](const a64::VRegister& w) { armLoadConstant128(w, &weights); }, q27);
			armAsm->Facgt(ok.V4S(), max.V4S(), out.V4S());
			armAsm->And(q28.V16B(), q28.V16B(), ok.V16B());
			armAsm->Orr(all.V16B(), all.V16B(), q28.V16B());
			armAsm->Orn(out.V16B(), out.V16B(), ok.V16B());
		}
		else
		{
			armAsm->Facgt(q28.V4S(), max.V4S(), out.V4S());
			armAsm->Orn(out.V16B(), out.V16B(), q28.V16B());
		}
		cop2EmitGuardedAddSub(out, acc, out, op == Cop2RangeOp::MSub, false);
	}
	armAsm->Facgt(ok.V4S(), max.V4S(), out.V4S());

	const a64::VRegister uz = res.exactZero;
	cop2EmitRangeBranch(xyzw, ok, q28,
		[op, a, b, acc, out, ok, q27, q28, rotated, rotFs, rotFt, xyzw, flagsLive, productSticky, all, uz]() {
			EeCop2RecState& st = _cpuRegistersPack.cop2Rec;
			a64::VRegister fa = a, fb = b;
			if (rotated)
			{
				cop2EmitOpRotate(rotFs, rotFt, RQSCRATCH2, q28);
				fa = RQSCRATCH2;
				fb = q28;
			}
			cop2EmitRangeExactCall(op, fa, fb, acc, out, ok, q28);
			if (productSticky)
			{
				// Only the written lanes that hit: `ok` has the unwritten ones
				// forced to pass except where one lane was read on its own.
				pxAssert(!uz.IsValid());
				armAsm->Ldr(q28, armCpuRegMem(&st.bandFt));
				if (cop2SingleLaneFromMask(xyzw) >= 0)
				{
					armAsm->Ldr(q27, armCpuRegMem(&st.destMasks[xyzw]));
					armAsm->And(q28.V16B(), q28.V16B(), q27.V16B());
				}
				armAsm->Bic(q28.V16B(), q28.V16B(), ok.V16B());
				armAsm->Orr(all.V16B(), all.V16B(), q28.V16B());
			}
			if (flagsLive)
			{
				armAsm->Ldr(q28, armCpuRegMem(&st.bandFs));
				armAsm->Orn(ok.V16B(), ok.V16B(), q28.V16B());
			}
		});

	if (flagsLive)
	{
		armAsm->Mvn(ok.V16B(), ok.V16B());
		res.overflow = ok;
	}
	return res;
}

// ========================================================================
//  PS2 VU integer-comparison MAX/MINI
// ========================================================================
// PS2 VMAX/VMINI use signed integer comparison on float bit patterns,
// NOT IEEE FMAX/FMIN. This handles NaN and negative values correctly:
//   fp_max(a,b) = both_neg ? min_s32(a,b) : max_s32(a,b)
// Implemented as: selection = CMGT(a,b) XOR both_neg_mask, then BSL.
//
// Operands `a` and `b` are READ-ONLY (cache regs or scratch copies) and must
// not alias RQSCRATCH/RQSCRATCH3.
// Result: RQSCRATCH = fp_max(a, b) or fp_min(a, b)
// Clobbers: RQSCRATCH, RQSCRATCH3; a and b preserved (which also removes the
// old reload-of-a before the BSL — the selector no longer destroys it).

static void cop2EmitIntegerMax(const a64::VRegister& a, const a64::VRegister& b)
{
	armAsm->And(RQSCRATCH3.V16B(), a.V16B(), b.V16B());                  // both_neg test
	armAsm->Sshr(RQSCRATCH3.V4S(), RQSCRATCH3.V4S(), 31);                // broadcast sign → mask
	armAsm->Cmgt(RQSCRATCH.V4S(), a.V4S(), b.V4S());                     // a > b (signed int)
	armAsm->Eor(RQSCRATCH.V16B(), RQSCRATCH.V16B(), RQSCRATCH3.V16B());  // selection = CMGT XOR both_neg
	armAsm->Bsl(RQSCRATCH.V16B(), a.V16B(), b.V16B());                   // sel ? a : b
}

static void cop2EmitIntegerMin(const a64::VRegister& a, const a64::VRegister& b)
{
	// Same as max but BSL operands swapped: sel ? b : a
	armAsm->And(RQSCRATCH3.V16B(), a.V16B(), b.V16B());
	armAsm->Sshr(RQSCRATCH3.V4S(), RQSCRATCH3.V4S(), 31);
	armAsm->Cmgt(RQSCRATCH.V4S(), a.V4S(), b.V4S());
	armAsm->Eor(RQSCRATCH.V16B(), RQSCRATCH.V16B(), RQSCRATCH3.V16B());
	armAsm->Bsl(RQSCRATCH.V16B(), b.V16B(), a.V16B());                   // sel ? b : a
}

// ========================================================================
//  MAC/Status flags
// ========================================================================
// VU0.VI[REG_STATUS_FLAG] holds the normalized status word:
//   bit 0 Z, 1 S, 2 U, 3 O, 4 I, 5 D (current)
//   bit 6 ZS, 7 SS, 8 US, 9 OS, 10 IS, 11 DS (sticky)
// VU0.VI[REG_MAC_FLAG] the last FMAC's per-lane bits: Z at 0-3, S at 4-7, U at
// 8-11, O at 12-15, lane x in the top bit of each nibble.
//
// An FMAC clears the current Z/S/U/O, sets them from its MAC, ORs its MAC into
// the sticky ZS/SS/US/OS and leaves I, D and their stickies alone (x86
// mVUupdateFlags' 0xfffc00ff clear on the denormalized word). So after a run
// of FMACs, STATUS is a function of STATUS before the run, the last FMAC's MAC
// and the OR of every FMAC's MAC. The recompiler keeps the last two in
// registers for the length of the run and writes MAC and STATUS when the run
// closes (cop2FlagRunClose). Exact at every point that can see them, in every
// configuration; with the flag hack on its liveness still decides which FMACs
// take part at all.
//
// The divide-unit ops write current and sticky I/D through the denormalized
// word in _cpuRegistersPack.cop2Rec.denormStatusFlag:
//   Bits 0-3:   Zero sticky per lane (ZS)
//   Bits 4-7:   Sign sticky per lane (SS)
//   Bits 8-11:  Zero current per lane (Z)
//   Bits 12-15: Sign current per lane (S)
//   Bits 16+:   D/I/O/U flags
// Plain shared slot (not thread_local): COP2/VU0 macro mode runs only on the EE
// thread (VU0 is lockstep with the EE; MTVU offloads VU1 only).

// Status-flag liveness for the hand-rolled COP2 macro path (bc3729c93). With
// vuFlagHack on, an FMAC takes part in the flag run only when the pass found a
// later reader of its status or MAC; with the hack off, or when analysis info
// is missing, always.
static bool cop2StatusFlagLive()
{
	// CHECK_VU_FLAGHACK (microVU_Misc-arm64.h) expands to this; inlined here to
	// avoid pulling a microVU header into the COP2 codegen TU.
	return !EmuConfig.Speedhacks.vuFlagHack || !g_pCurInstInfo || (g_pCurInstInfo->info & EEINST_COP2_STATUS_FLAG);
}

// Compile-time forwarding token: true when the emitted code just stored the
// current denormalized status value AND that value is still live in RWSCRATCH
// (w8), so the normalize that follows in the same divide-unit op may skip its
// Ldr of cop2Rec.denormStatusFlag. Set only by cop2EmitSyncFDiv.
static bool s_cop2DenormInScratch = false;

// Emit code to denormalize status flag from VU0.VI[REG_STATUS_FLAG]
// into the cop2Rec.denormStatusFlag scratch (mVUallocSFLAGd).
// Denormalized = ((norm >> 3) & 0x18) | ((norm << 11) & 0x1800) | ((norm << 14) & 0x3cf0000)
static void cop2EmitDenormalizeStatusFlag()
{
	// Load normalized status flag
	armAsm->Ldr(RWSCRATCH, armVU0Mem(&VU0.VI[REG_STATUS_FLAG]));

	// tmp2 = norm
	const a64::Register tmp1 = a64::w1;
	const a64::Register tmp2 = a64::w2;
	armAsm->Mov(tmp2, RWSCRATCH);

	// reg = (norm >> 3) & 0x18
	armAsm->Lsr(RWSCRATCH, tmp2, 3);
	armAsm->And(RWSCRATCH, RWSCRATCH, 0x18);

	// tmp1 = (norm << 11) & 0x1800
	armAsm->Lsl(tmp1, tmp2, 11);
	armAsm->And(tmp1, tmp1, 0x1800);
	armAsm->Orr(RWSCRATCH, RWSCRATCH, tmp1);

	// tmp2 = (norm << 14) & 0x3cf0000
	armAsm->Lsl(tmp2, tmp2, 14);
	armAsm->Mov(a64::w3, 0x3cf0000);
	armAsm->And(tmp2, tmp2, a64::w3);
	armAsm->Orr(RWSCRATCH, RWSCRATCH, tmp2);

	// Store denormalized flag
	armAsm->Str(RWSCRATCH, armCpuRegMem(&_cpuRegistersPack.cop2Rec.denormStatusFlag));
}

// Emit code to normalize status flag from the cop2Rec.denormStatusFlag
// scratch back to VU0.VI[REG_STATUS_FLAG] — a full port of x86
// mVUallocSFLAGc, and a FULL REPLACE of VI: every normalized field derives
// from the denormalized value. Current Z/S come from denorm bits 8-15, sticky
// ZS/SS from denorm bits 0-7, and the whole D/I/O/U block (norm bits 2-5
// current + 8-11 sticky) rides denorm bits 16+ shifted down by 14.
//
// Current D/I (denorm bits 18-19) belong to the divide unit and current
// Z/S/U/O to the FMACs, as on the console: a divide's result stays in the
// current field across later FMACs, here and in the interpreter's SYNCMSFLAGS.
// Pinned by EeVu0Cop2MacroLazyStatus.DivCurrentDIBitsSurviveFmac.
static void cop2EmitNormalizeStatusFlag()
{
	// Load denormalized flag — unless the RMW just stored it and the value
	// still sits in RWSCRATCH (s_cop2DenormInScratch).
	if (!s_cop2DenormInScratch)
		armAsm->Ldr(RWSCRATCH, armCpuRegMem(&_cpuRegistersPack.cop2Rec.denormStatusFlag));
	s_cop2DenormInScratch = false;

	const a64::Register result = a64::w1;

	// Z bit (norm bit 0): any current zero lane (denorm bits 8-11)
	armAsm->Tst(RWSCRATCH, 0x0f00);
	armAsm->Cset(result, a64::ne);

	// S bit (norm bit 1): any current sign lane (denorm bits 12-15)
	armAsm->Tst(RWSCRATCH, 0xf000);
	armAsm->Cset(a64::w2, a64::ne);
	armAsm->Orr(result, result, a64::Operand(a64::w2, a64::LSL, 1));

	// ZS bit (norm bit 6): any sticky zero lane (denorm bits 0-3)
	armAsm->Tst(RWSCRATCH, 0x000f);
	armAsm->Cset(a64::w2, a64::ne);
	armAsm->Orr(result, result, a64::Operand(a64::w2, a64::LSL, 6));

	// SS bit (norm bit 7): any sticky sign lane (denorm bits 4-7)
	armAsm->Tst(RWSCRATCH, 0x00f0);
	armAsm->Cset(a64::w2, a64::ne);
	armAsm->Orr(result, result, a64::Operand(a64::w2, a64::LSL, 7));

	// D/I/O/U current + sticky: denorm bits 16-27 -> norm bits 2-13 (the
	// meaningful ones land in norm 2-5 and 8-11).
	armAsm->And(a64::w2, RWSCRATCH, 0xffff0000);
	armAsm->Orr(result, result, a64::Operand(a64::w2, a64::LSR, 14));

	armAsm->Str(result, armVU0Mem(&VU0.VI[REG_STATUS_FLAG]));
}


// MAC-flag liveness, same contract as cop2StatusFlagLive(): with vuFlagHack on,
// COP2FlagHackPass marks only the MAC writes a later CFC2 can observe — the
// last write before a CFC2 of REG_MAC_FLAG, and the last write in the block
// (CommitAllFlags).
static bool cop2MacFlagLive()
{
	return !EmuConfig.Speedhacks.vuFlagHack || !g_pCurInstInfo || (g_pCurInstInfo->info & EEINST_COP2_MAC_FLAG);
}

// ------------------------------------------------------------------------
//  The flag run
// ------------------------------------------------------------------------
// q22 holds the last FMAC's MAC as four weighted lanes (their sum is the MAC
// value), q21 the OR of every FMAC's lanes since the run opened. Lanes of one
// FMAC carry disjoint bits, so a sum over lanes is an OR, and so is the sum
// over q21's.

static const a64::VRegister s_flagRunAll = a64::VRegister(NEON_RESERVED_COP2_FLAGRUN_ALL, 128);
static const a64::VRegister s_flagRunLast = a64::VRegister(NEON_RESERVED_COP2_FLAGRUN_LAST, 128);

// Write the run to VU0 and close it:
//   MAC    = sum(q22)
//   STATUS = STATUS & ~0xF00F (current Z/S/U/O; bits 12-15 are never set)
//          | nibble-any(MAC) at bits 0-3 | nibble-any(sum(q21)) at bits 6-9
// The nibble tests run on eight halfwords at once: four copies of MAC, four
// of the sticky OR, CMTST against each nibble, AND with the STATUS bit each
// one sets, ADDV. 16 instructions; q21 and q22 are the only registers.
void cop2FlagRunClose()
{
	if (!s_cop2VfCache.flagRunOpen)
		return;
	s_cop2VfCache.flagRunOpen = false;

	const a64::VRegister all = s_flagRunAll;
	const a64::VRegister last = s_flagRunLast;
	const a64::VRegister allS(all.GetCode(), 32), lastS(last.GetCode(), 32);
	const a64::VRegister allH(all.GetCode(), 16), lastH(last.GetCode(), 16);

	armAsm->Addv(lastS, last.V4S()); // MAC
	armAsm->Addv(allS, all.V4S());   // OR of every MAC of the run
	armAsm->Str(lastS, armVU0Mem(&VU0.VI[REG_MAC_FLAG]));
	armAsm->Dup(last.V4H(), last.V8H(), 0);
	armAsm->Dup(all.V4H(), all.V8H(), 0);
	armAsm->Mov(last.V2D(), 1, all.V2D(), 0); // [MAC x4, sticky OR x4]
	armAsm->Ldr(all, armCpuRegMem(&_cpuRegistersPack.cop2Rec.flagNibbleMask));
	armAsm->Cmtst(last.V8H(), last.V8H(), all.V8H());
	armAsm->Ldr(all, armCpuRegMem(&_cpuRegistersPack.cop2Rec.flagNibbleWeights));
	armAsm->And(last.V16B(), last.V16B(), all.V16B());
	armAsm->Addv(lastH, last.V8H());
	armAsm->Ldr(allH, armVU0Mem(&VU0.VI[REG_STATUS_FLAG]));
	armAsm->Bic(all.V4H(), 0x0F, 0);
	armAsm->Bic(all.V4H(), 0xF0, 8);
	armAsm->Orr(all.V8B(), all.V8B(), last.V8B());
	armAsm->Str(allS, armVU0Mem(&VU0.VI[REG_STATUS_FLAG]));
}

// Instructions that read or write MAC or STATUS other than through the run, or
// that may start a VU0 program (which loads them): the run is written before
// them. The rest of the seams (every C call, every exit) close it through
// iFlushCall and the VU0 sync seam.
bool cop2FlagRunClosesBefore(u32 code)
{
	switch (code >> 26)
	{
		case 050: // SB
		case 051: // SH
		case 052: // SWL
		case 053: // SW
		case 054: // SDL
		case 055: // SDR
		case 056: // SWR
		case 077: // SD
			// A store to D0_CHCR or a VIF0 register can start VU0 through
			// VIF0, and vu0ExecMicro runs it at once. COP2MicroFinishPass
			// treats the same stores as VU0 starters.
			return true;
		case 022:
			break;
		default:
			return false;
	}

	const u32 rs = (code >> 21) & 0x1F;
	const u32 rd = (code >> 11) & 0x1F;
	if (rs == 002 || rs == 006) // CFC2, CTC2
		return rd == REG_STATUS_FLAG || rd == REG_MAC_FLAG || rd == REG_FBRST || rd == REG_CMSAR1;
	if (!(rs & 0x10))
		return false;
	if ((code & 0x3E) == 0x38) // VCALLMS, VCALLMSR
		return true;
	// VDIV, VSQRT, VRSQRT (not VWAITQ): their own STATUS update.
	return (code & 0x3C) == 0x3C && ((code >> 6) & 0x1F) == 14 && (code & 3) != 3;
}

u32 cop2FlagRunLiveNeonMask()
{
	return s_cop2VfCache.flagRunOpen ?
		((1u << NEON_RESERVED_COP2_FLAGRUN_ALL) | (1u << NEON_RESERVED_COP2_FLAGRUN_LAST)) : 0u;
}

// An FMAC's flag work: its MAC lanes into q22 (the packing the per-op update
// used to do, minus the horizontal add) and into q21's OR. Nothing is written
// to VU0 here; see cop2FlagRunClose.
//
// An empty dest mask is NOT a silent op. Every lane takes VU_MACx_CLEAR, so
// MAC reads back 0 and the STATUS cause nibble empties while the stickies
// stand — console case VUSTICKY_EMPTY_DEST_MASK_SILENT, which the interpreter
// and x86 match: its lanes are all zero.
//
// The weight vector carries the PS2 MAC bit order (bit0=W, bit3=X — the
// reverse of NEON lane order) and the XYZW dest mask, so neither costs an
// instruction. `result` (RQSCRATCH or a VF-cache slot) is only read.
// `exactZero` is cop2EmitMulExactZero's predicate, or NoVReg where the op has
// no U model; it is clobbered. `overflow` is the same for MAC O, and is only
// read. Uses RQSCRATCH2 as a temporary.
static void cop2EmitFlagUpdate(int xyzw, const a64::VRegister& result = RQSCRATCH,
	const a64::VRegister& exactZero = a64::NoVReg,
	const a64::VRegister& overflow = a64::NoVReg)
{
	if (!cop2StatusFlagLive() && !cop2MacFlagLive())
		return;

	const a64::VRegister all = s_flagRunAll;
	const a64::VRegister last = s_flagRunLast;

	if (xyzw == 0)
	{
		armAsm->Movi(last.V2D(), 0);
	}
	else
	{
		const bool doUnderflow = exactZero.IsValid();
		const bool doOverflow = overflow.IsValid();
		u128 weights;
		for (int lane = 0; lane < 4; lane++)
			weights._u32[lane] = armPackLaneWeight(lane, static_cast<u32>(xyzw), /*reverse=*/true, 0,
				doUnderflow, doOverflow);
		armEmitPackSignZeroLanes(result, RQSCRATCH2, last, RQSCRATCH2,
			[&](const a64::VRegister& w) { armLoadConstant128(w, &weights); }, exactZero, overflow);
	}

	if (s_cop2VfCache.flagRunOpen)
		armAsm->Orr(all.V16B(), all.V16B(), last.V16B());
	else
		armAsm->Mov(all.V16B(), last.V16B());
	s_cop2VfCache.flagRunOpen = true;
}

static void cop2EmitRangeFlagUpdate(int xyzw, const Cop2RangeResult& r)
{
	cop2EmitFlagUpdate(xyzw, r.out, r.exactZero, r.overflow);
}

// The MAC U bit of a multiply, as the per-lane predicate cop2EmitFlagUpdate
// takes (armEmitVuMulExactZero). vuClampMode 4, from cop2EmitExactRangeFmac,
// after the multiply: the result never sits in a source's register there, so
// both operands are still live. The predicate lands in q27, which nothing
// between here and the flag update touches.
static a64::VRegister cop2EmitMulExactZero(int xyzw, const a64::VRegister& a,
	const a64::VRegister& b)
{
	if (xyzw == 0)
		return a64::NoVReg;
	if (!cop2StatusFlagLive() && !cop2MacFlagLive())
		return a64::NoVReg;

	const a64::VRegister dst = a64::VRegister(27, 128);
	armEmitVuMulExactZero(dst, a, b, RQSCRATCH3);
	return dst;
}

// ========================================================================
//  COP2 Macro Mode Setup/Teardown
// ========================================================================
// ARM64 setupMacroOp/endMacroOp (see microVU_Macro.inl for the x86 version).
// Mode flags: 0x01=read Q, 0x02=write Q, 0x10=update status/MAC flags.

// cop2EmitConditionalSync is declared in iR5900-arm64.h (callable from
// recVTLB-arm64.cpp for LQC2/SQC2); definition is later in this file.

void setupMacroOp_arm64(int mode)
{
	// VU0 sync is gated on EEINST analysis (EEINST_COP2_SYNC_VU0 / FINISH_VU0).
	// In the common case where the analysis says no sync is needed, this emits
	// zero instructions (per-op recXXX gates sync via COP2_Interlock /
	// mVUSyncVU0 / mVUFinishVU0).
	cop2EmitConditionalSync(false, _vu0FinishMicro);

	// mode & 0x10 (the op updates MAC and STATUS): nothing to set up. The op's
	// cop2EmitFlagUpdate joins the flag run.

	if (mode & 0x01) // Q register will be read — load into RQSCRATCH3
	{
		// Q is loaded per-instruction by the Q-variant ops (ADDq etc.)
		// No global load needed here — the Q-variant ops load Q inline.
	}

	// microVU0 state setup so mVU-reuse wrappers (REC_COP2_mVU0_ARM64) can
	// drive mVU_LQI/SQI/MFIR/MTIR/... directly from macro-mode dispatch.
	// Hand-rolled arithmetic ops (recCOP2_VADDx etc.) don't read this state,
	// so unconditional setup is a cheap no-op cost for them.
	mVUmacroSetupCOP2State(mode, g_pCurInstInfo ? g_pCurInstInfo->info : 0u);
}

void endMacroOp_arm64(int mode)
{
	if (mode & 0x02) // Q register was written
	{
		// DIV/SQRT/RSQRT write Q inline — no global store needed here.
	}

	// microVU0 state teardown — flushPartialForCOP2 + cop2=0 + regAlloc reset.
	mVUmacroEndCOP2State();
}

// Macro for COP2 arithmetic ops that go through the setup/teardown pipeline.
// opFunc emits the actual NEON arithmetic + flag update.
#define REC_COP2_ARM64(f, mode) \
	void recCOP2_V##f() \
	{ \
		setupMacroOp_arm64(mode); \
		cop2Op_##f(); \
		endMacroOp_arm64(mode); \
	}

// ========================================================================
//  COP2 Transfer ops: QMFC2, QMTC2, CFC2, CTC2
// ========================================================================
// These move data between EE GPRs and VU0 registers.
// VU0 sync is conditional on VU0 actually running (VPU_STAT bit 0).
// Sync is skipped in the common case where VU0 micro isn't executing.

extern void _vu0FinishMicro();
extern void _vu0WaitMicro();

// Every COP2 sync site calls vu0SyncThin (VU0.cpp), the interpreter's
// vu0Sync minus its wrapper. The emitted site (cop2EmitConditionalSync) has
// already
//   (a) checked VPU_STAT bit 0 (Tbz — kills the VU0-idle calls before they
//       get here; the generic _vu0run re-check is dropped), and
//   (b) flushed the absolute cpuRegs.cycle (armFlushCycleDelta).
// EE rec is running by construction — only rec-emitted code reaches these —
// so _vu0run's interp-only intUpdateCPUCycles probe is dead here too.
//
// A sync runs VU0 exactly to the EE's clock: a negative delta runs nothing,
// any other runs exactly the delta, 0 included, and an M-bit does not cut the
// run short. VU0 never runs past the EE's clock: a VU0 program waiting on a
// register the EE writes would spend cycles beyond it in its wait loop before
// the write that follows, and see the write late. Nor does it stop short at an
// M-bit: the EE's next write would land before VU0 used the value it replaces.
// Pinned by EeVu0SyncThin.* and EeVu0WaitRelease.*.

// SL-2: seam preparation for the conditional VU0 sync below — the retain
// variant of iFlushCall(FLUSH_FREE_XMM). The C call sits behind the runtime
// VPU_STAT check (VU0 idle in the steady state), so evicting the whole
// caller-saved allocator on the UNCONDITIONAL path would throw away residency
// the common path never has to lose:
//
//  - GPR/FPRC entries (incl. the loop-resident pins and block-resident
//    FCR31): KEPT mapped with NO writeback (S4-2). The shared sync stub
//    raw-preserves the caller-saved pool registers around the C calls, so
//    the values survive both paths in-register. Sound for the same reason
//    the old writeback-keep + reload was: the VU0-sync callees
//    (vu0SyncThin/_vu0FinishMicro/_vu0WaitMicro →
//    CpuVU0->Execute) have no path that reads OR writes EE GPRs or fprc —
//    stale canonical memory during the call is unobservable.
//  - TEMP / PCWRITEBACK entries are freed (transient, no reloadable home).
//  - NEON: same free policy as FLUSH_FREE_XMM — 128-bit classes can't ride a
//    C call and the macro body that follows wants the file to itself. The VF
//    compile cache (q16-q20) dies at any C seam.
static void cop2FlushForConditionalSync()
{
	cop2FlagRunClose(); // the VU0 program that may run reads and writes MAC/STATUS
	cop2VfCacheFlush();

	for (int i = 0; i < NUM_ARM_NEON_REGS; i++)
	{
		if (arm64neon[i].inuse)
			_freeNEONreg(i);
	}

	for (int i = 0; i < NUM_ARM_GPR_REGS; i++)
	{
		if (!arm64gprs[i].inuse || armIsCalleeSavedRegister(i))
			continue;
		if (arm64gprs[i].type == ARM64TYPE_GPR || arm64gprs[i].type == ARM64TYPE_FPRC)
			continue; // retained — the sync stub raw-preserves the pool regs
		_freeArm64GPR(i); // TEMP / PCWRITEBACK
	}
}

// =========================================================================
//  S4-2: shared DynGen VU0-sync stubs
// =========================================================================
// The seam body (VPU_STAT gate + cycle flush/reload + pin flush/reload +
// the C calls) used to be re-emitted inline at EVERY analysis-marked COP2
// site — 15-25 insns each, the fattest per-site byte carrier in COP2-dense
// hot blocks (S4 icache ledger). AetherSX2 4248 emits it ONCE per recResetEE
// and BLs to it from a 3-insn site (mVUmacroEmitCOP2_0/1 → the 0x2a506d8
// stub family); this is that shape. Per-site cost is now Add-cycles + BL.
//
// Contract (site side): emitted only after cop2FlushForConditionalSync(),
// with retained GPR/FPRC entries still mapped in the caller-saved pool regs.
// Clobbers x8 and x16/x17 (like any BL); preserves everything else on both
// paths. Relies on the EE-block pinned bases (RSTATE, RECCYCLE, x24=&VU0)
// being live — callable only from EE recompiled code.
//
// Fast path (VPU_STAT bit 0 clear — VU0 idle): Ldr + Tbnz + Ret.
// Sync path: raw-save LR + the caller-saved EE int-allocator pool regs
// (x4-x7/x14/x15 — where retained GPR/FPRC values live), publish the
// absolute cycle, flush the lazy-dirty caller-saved pins, run the sync
// callee(s), re-derive the cycle delta, reload pins, restore, Ret.

enum : int
{
	kCop2SyncStubSyncFinish, // vu0SyncThin + _vu0FinishMicro (interlocked op)
	kCop2SyncStubSyncWait, // vu0SyncThin + _vu0WaitMicro (interlocked QMTC2/CTC2)
	kCop2SyncStubSyncExact, // vu0SyncThin (non-interlocked op, or interlocked with no wait)
	kCop2SyncStubFinish, // _vu0FinishMicro (finish-only)
	kCop2SyncStubCount
};
static const u8* s_cop2SyncStubs[kCop2SyncStubCount];

// Parked-spin bounce, exact-sync stub only (the "parked" tail below).
//
// A VU0 program can sit in a NOP-only wait loop on a VI register the EE
// writes. For a sync that finds it still there, all recMicroVU0::Execute does
// is mVUspinBounce: VU0.cycle += delta.
// While mVU0ParkedSpin is armed, the stub answers that here, before touching
// the stack or the pins, instead of paying for the pin flush and reload, the
// register saves and two C calls.
//
// It has to leave behind exactly what the C++ path does, step for step:
//   vu0SyncThin: publishes cpuRegs.cycle (the slow path's
//     armFlushCycleDelta) and does nothing more when the s32 delta is
//     negative.
//   recMicroVU0::Execute: clears VUFLAG_MFLAGSET, bounces (VU0.cycle +=
//     delta), raises the VU0 interrupt if flags bit 2 is set.
// Arming guarantees the bounce's other preconditions (see mVU0ArmParkedSpin),
// so what is left to test per sync is the loop condition, which reads the
// two VI registers the EE writes, and the interrupt bit, which sends the
// sync to C++. Neither cpuRegs.cycle nor nextEventCycle changes, so RECCYCLE
// stays valid and the pins were never touched.
//
// In:  x8 = VPU_STAT (bit 0 set). Clobbers x8, x16, x17 and NZCV, as any BL
// may. Branches to `slow` with nothing but cpuRegs.cycle written (the slow
// path writes the same value again), and to `parked` with the verdict made.
static void cop2EmitParkedSpinTest(a64::Label* slow, a64::Label* parked)
{
	a64::Label viBIsZero;
	armMoveAddressToReg(a64::x17, &mVU0ParkedSpin);
	armAsm->Ldr(a64::w16, a64::MemOperand(a64::x17));
	armAsm->Cbz(a64::w16, slow);

	// The loop condition, 16 bits per operand like the guest's IBEQ/IBNE (and
	// mVUspinBounce's US[0] reads): CTC2 can leave an upper half dirty.
	armAsm->And(a64::w17, a64::w16, 0xfffe);
	armAsm->Ldrh(a64::w17, a64::MemOperand(RVU0, a64::x17));
	armAsm->Lsr(a64::w8, a64::w16, 16);
	armAsm->Cbz(a64::w8, &viBIsZero); // vi0 operand: w8 is already the 0 it reads
	armAsm->Ldrh(a64::w8, a64::MemOperand(RVU0, a64::x8));
	armAsm->Bind(&viBIsZero);
	armAsm->Cmp(a64::w17, a64::w8);
	armAsm->Cset(a64::w17, a64::eq);
	// bit 0 = (equal) XOR (exits on equal): clear exactly when the exit
	// condition holds, and the loop leaves — VU0 has real work to run.
	armAsm->Eor(a64::w17, a64::w17, a64::w16);
	armAsm->Tbz(a64::w17, 0, slow);

	// A pending VU0 interrupt is raised by Execute; leave it to C++.
	armAsm->Ldr(a64::w17, armVU0Mem(&VU0.flags));
	static_assert(VUFLAG_INTCINTERRUPT == (1u << 2));
	armAsm->Tbz(a64::w17, 2, parked);
}

// The verdict half: w17 = VU0.flags. Ends in Ret.
static void cop2EmitParkedSpinBounce()
{
	a64::Label negative;
	armFlushCycleDelta(a64::x16); // x16 = cpuRegs.cycle, published
	armAsm->Ldr(a64::x8, armVU0Mem(&VU0.cycle));
	armAsm->Sub(a64::w16, a64::w16, a64::w8); // (s32)(cpuRegs.cycle - VU0.cycle)
	armAsm->Tbnz(a64::w16, 31, &negative);
	armAsm->Add(a64::x8, a64::x8, a64::Operand(a64::w16, a64::UXTW));
	armAsm->Str(a64::x8, armVU0Mem(&VU0.cycle));
	armAsm->And(a64::w17, a64::w17, ~static_cast<u32>(VUFLAG_MFLAGSET));
	armAsm->Str(a64::w17, armVU0Mem(&VU0.flags));
	armAsm->Bind(&negative);
	armAsm->Ret();
}

static const u8* cop2DynGenOneSyncStub(void (*syncFn)(), void (*finishFn)(), bool parkedSpin = false)
{
	const u8* start = armGetCurrentCodePointer();

	a64::Label doSync, parked;
	armAsm->Ldr(RWSCRATCH, armVU0Mem(&VU0.VI[REG_VPU_STAT]));
	armAsm->Tbnz(RWSCRATCH, 0, &doSync);
	armAsm->Ret();

	armAsm->Bind(&doSync);
	a64::Label slow;
	if (parkedSpin)
		cop2EmitParkedSpinTest(&slow, &parked);
	armAsm->Bind(&slow);
	armAsm->Stp(a64::x4, a64::x5, a64::MemOperand(a64::sp, -64, a64::PreIndex));
	armAsm->Stp(a64::x6, a64::x7, a64::MemOperand(a64::sp, 16));
	armAsm->Stp(a64::x14, a64::x15, a64::MemOperand(a64::sp, 32));
	armAsm->Str(a64::x30, a64::MemOperand(a64::sp, 48));

	// Publish the absolute cycle before the sync — the callees read
	// cpuRegs.cycle to determine how many VU0 micro cycles to run — and
	// flush the lazy-dirty caller-saved pins before the first call clobbers
	// them (pairs with the reloads below).
	armFlushCycleDelta();
	armFlushEEClobberedPins();

	if (syncFn)
		armEmitCall((void*)syncFn);
	if (finishFn)
		armEmitCall((void*)finishFn);

	// Re-derive the cycle delta (the callees advance cpuRegs.cycle and can
	// reschedule nextEventCycle) and restore the caller-saved pins. The
	// callees write VU state, not EE GPRs.
	armReloadCycleDelta();
	armReloadEEClobberedPins();

	// SL-13: the callees (and any VU0 micro they ran) clobber caller-saved
	// q25/q26 — re-materialize the clamp-constant broadcasts so sites whose
	// compile-time validity rides through this seam stay correct. Always
	// sound: q25/q26 are pool-reserved and can hold nothing else, and the
	// s8/s9 sources are callee-saved (low 64 bits). The fast path above
	// touches no NEON, so validity rides it untouched. Pinned by
	// EeVu0Cop2ClampResidency.SyncStubsReDupClampConsts.
	armAsm->Dup(a64::v25.V4S(), a64::v8.V4S(), 0);
	armAsm->Dup(a64::v26.V4S(), a64::v9.V4S(), 0);

	armAsm->Ldr(a64::x30, a64::MemOperand(a64::sp, 48));
	armAsm->Ldp(a64::x14, a64::x15, a64::MemOperand(a64::sp, 32));
	armAsm->Ldp(a64::x6, a64::x7, a64::MemOperand(a64::sp, 16));
	armAsm->Ldp(a64::x4, a64::x5, a64::MemOperand(a64::sp, 64, a64::PostIndex));
	armAsm->Ret();

	// Out of line, after the slow path's Ret, so the stub still reads as
	// "idle Ret, then the sync path up to its Ret" (SyncStubsReDupClampConsts).
	if (parkedSpin)
	{
		armAsm->Bind(&parked);
		cop2EmitParkedSpinBounce();
	}

	return start;
}

void cop2DynGenSyncStubs()
{
	s_cop2SyncStubs[kCop2SyncStubSyncFinish] = cop2DynGenOneSyncStub(vu0SyncThin, _vu0FinishMicro);
	s_cop2SyncStubs[kCop2SyncStubSyncWait] = cop2DynGenOneSyncStub(vu0SyncThin, _vu0WaitMicro);
	s_cop2SyncStubs[kCop2SyncStubSyncExact] = cop2DynGenOneSyncStub(vu0SyncThin, nullptr, /*parkedSpin=*/true);
	s_cop2SyncStubs[kCop2SyncStubFinish] = cop2DynGenOneSyncStub(nullptr, _vu0FinishMicro);
}

#ifdef PCSX2_RECOMPILER_TESTS
// SL-13 pin surface: emitted sync-stub code ranges, so tests can assert the
// taken path re-materializes the q25/q26 clamp broadcasts (the seam-survival
// invariant is emission-level — end-to-end runs only catch it when the C
// path happens to clobber q25/q26). Kind indexes follow emission order; the
// end of stub k is the start of stub k+1 (contiguous emission), and the last
// stub is bounded by the dispatcher's Perf-registered range — tests scan to
// the final Ret instead.
int cop2TestGetSyncStubCount()
{
	return kCop2SyncStubCount;
}
const u8* cop2TestGetSyncStub(int kind)
{
	return (kind >= 0 && kind < kCop2SyncStubCount) ? s_cop2SyncStubs[kind] : nullptr;
}

int cop2TestGetModelStubCount()
{
	return kCop2ModelStubCount;
}
const u8* cop2TestGetModelStub(int kind)
{
	return (kind >= 0 && kind < kCop2ModelStubCount) ? s_cop2ModelStubs[kind] : nullptr;
}
const void* cop2TestGetModelStubTarget(int kind)
{
	return (kind >= 0 && kind < kCop2ModelStubCount) ? cop2ModelCallee(kind).fn : nullptr;
}
int cop2TestGetModelStubVecEnd(int kind)
{
	return (kind >= 0 && kind < kCop2ModelStubCount) ? cop2ModelCallee(kind).vecEnd : -1;
}
#endif

// Emit conditional VU0 sync: uses EEINST analysis flags when available,
// falls back to runtime VPU_STAT check otherwise.
// Implements the COP2_Interlock + mVUSyncVU0/mVUFinishVU0 sync protocol.
void cop2EmitConditionalSync(bool interlock, void (*finishFunc)())
{
	// Handle interlock (bit 0 set): COP2_Interlock pattern
	if (interlock)
	{
		// Interlock requires sync — check if analysis says VU0 could be running
		if (g_pCurInstInfo->info & EEINST_COP2_SYNC_VU0)
		{
			// SL-2 retain seam: keep GPR/FPRC mapped, free NEON/temps — see
			// the helper.
			cop2FlushForConditionalSync();

			// Apply block cycles to RECCYCLE (the pinned cycle delta).
			const u32 cycles = scaleblockcycles_clear(EeChargeForm::AddImm12);
			if (cycles != 0)
				armAsm->Add(RECCYCLE, RECCYCLE, cycles);
			recEeNoteChargeSite(EeChargeSite::Cop2SyncInterlock);

			int stub = kCop2SyncStubSyncExact;
			if (finishFunc == &_vu0FinishMicro)
				stub = kCop2SyncStubSyncFinish;
			else if (finishFunc == &_vu0WaitMicro)
				stub = kCop2SyncStubSyncWait;
			else
				pxAssert(!finishFunc);
			armEmitCall(s_cop2SyncStubs[stub]);
		}
		// else: analysis says no VU0 program between COP2 ops, safe to skip
		return;
	}

	// Non-interlock: check analysis flags for sync/finish
	const bool needsSync = (g_pCurInstInfo->info & EEINST_COP2_SYNC_VU0) != 0;
	const bool needsFinish = (g_pCurInstInfo->info & EEINST_COP2_FINISH_VU0) != 0;

	if (!needsSync && !needsFinish)
		return; // Analysis says no sync needed

	// SL-2 retain seam — see the interlock branch above.
	cop2FlushForConditionalSync();

	const u32 cycles = scaleblockcycles_clear(EeChargeForm::AddImm12);
	if (cycles != 0)
		armAsm->Add(RECCYCLE, RECCYCLE, cycles);
	recEeNoteChargeSite(EeChargeSite::Cop2SyncPlain);

	armEmitCall(s_cop2SyncStubs[needsSync ? kCop2SyncStubSyncExact : kCop2SyncStubFinish]);
}

namespace R5900 {
namespace Dynarec {
namespace OpcodeImpl {

// QMFC2: cpuRegs.GPR[rt] = VU0.VF[fs] (128-bit copy, VF → EE GPR)
//
// S4-1: allocator-routed, no block-wide flush (x86 recQMFC2 / AetherSX2
// recQMFC2 shape — aether's transfer ops emit no flush at all in the
// no-sync path; the only remaining flush point is the analysis-gated sync
// seam inside cop2EmitConditionalSync). The old unconditional
// iFlushCall(FLUSH_EVERYTHING) here was ~half the emitted bytes of every
// COP2-heavy physics block (S4b: 23% of the #1 UYA block was q-class
// GPR<->memory round-trips these seams forced).
void recCOP2_QMFC2()
{
	cop2EmitConditionalSync(cpuRegs.code & 1, _vu0FinishMicro);

	if (_Rt_ == 0) return;

	if (EEINST_USEDTEST(_Rt_))
	{
		// rt is read again later: claim a NEON quad MODE_WRITE (frees any
		// scalar slot / const without a pointless writeback — the full 128
		// bits are overwritten) and load VF straight into it. The value
		// stays q-resident for following MMI/QMTC2 consumers.
		const int qd = _allocGPRtoNEONreg(_Rt_, MODE_WRITE);
		armAsm->Ldr(armQRegister(qd), armVU0Mem(&VU0.VF[_Rd_]));
	}
	else
	{
		// Dead-after dest: store straight to the canonical image instead of
		// occupying a quad slot (mirrors x86 _allocIfUsedGPRtoXMM's miss path).
		_deleteEEreg128(_Rt_);
		armAsm->Ldr(RQSCRATCH, armVU0Mem(&VU0.VF[_Rd_]));
		armStoreEEGPRQuad(RQSCRATCH, _Rt_);
	}
}

// QMTC2: VU0.VF[fs] = cpuRegs.GPR[rt] (128-bit copy, EE GPR → VF)
//
// S4-1: no block-wide flush (see recCOP2_QMFC2). Source policy mirrors x86
// recQMTC2: force a quad FILL only when the newest rt lives where a raw
// memory read can't see it (dirty const / dirty scalar slot — the fill path
// materializes the const or Ins-merges the slot); otherwise serve from an
// already-resident quad (an MMI result costs zero extra loads), and on a
// clean miss read memory + merge the lazy pin WITHOUT claiming a slot —
// a fresh alloc for a once-read source costs more (deferred writeback +
// eviction pressure in q10-q15) than the 2-3-insn memory shape. Measured:
// unconditional alloc grew several UYA physics blocks up to +120 B.
void recCOP2_QMTC2()
{
	cop2EmitConditionalSync(cpuRegs.code & 1, _vu0WaitMicro);

	if (_Rd_ == 0) return; // VF[0] is read-only

	int qs;
	if (GPR_IS_DIRTY_CONST(_Rt_) || _hasArm64GPR(ARM64TYPE_GPR, _Rt_, MODE_WRITE))
		qs = _allocGPRtoNEONreg(_Rt_, MODE_READ);
	else
		qs = _checkNEONreg(NEONTYPE_GPRREG, _Rt_, MODE_READ);
	if (qs >= 0)
	{
		armAsm->Str(armQRegister(qs), armVU0Mem(&VU0.VF[_Rd_]));
		return;
	}

	if (_Rt_ == 0)
	{
		armAsm->Movi(RQSCRATCH.V2D(), 0);
	}
	else
	{
		// Covers the clean-const case too: a non-dirty const is by definition
		// already flushed, so canonical memory is current for the lower 64
		// (and the upper 64 only ever live in memory).
		armAsm->Ldr(RQSCRATCH, armCpuRegMem(&cpuRegs.GPR.r[_Rt_]));
		armMergeEEResidentIntoQuad(RQSCRATCH, _Rt_); // lazy-dirty pin merge
	}
	armAsm->Str(RQSCRATCH, armVU0Mem(&VU0.VF[_Rd_]));
}

// CFC2: cpuRegs.GPR[rt] = sign_extend_32_to_64(VU0.VI[fs])
//
// S4-1: no block-wide flush (see recCOP2_QMFC2). The general path was
// already allocator-coherent via the dest helpers; only the REG_R partial
// write needs an explicit per-register flush.
void recCOP2_CFC2()
{
	cop2EmitConditionalSync(cpuRegs.code & 1, _vu0FinishMicro);

	if (_Rt_ == 0) return;

	if (_Rd_ == REG_R)
	{
		// REG_R: mask to 23 bits, write only UL[0]. This is a PARTIAL lower-64
		// write (UL[1] untouched), which the full-width dest helper can't
		// model; flush rt's residency with writeback (the untouched UL[1] /
		// UD[1] bytes must be current in memory) so the raw pin-aware store
		// merges into current bytes. NOTE: preserving UL[1] is the interp
		// contract our tests pin — x86 recCFC2 zero-extends the full 64 bits
		// here instead, a known upstream divergence we deliberately don't copy.
		_deleteEEreg(_Rt_, 1);
		armAsm->Ldr(RWSCRATCH, armVU0Mem(&VU0.VI[REG_R]));
		armAsm->And(RWSCRATCH, RWSCRATCH, 0x7FFFFF);
		armStoreEERegPtr(RWSCRATCH, &cpuRegs.GPR.r[_Rt_].UL[0]);
	}
	else
	{
		// General VI: rt = sign_extend_32_to_64(VI[fs]). _eeGetGPRDestReg
		// kills const/NEON residency (NEON with writeback, so UD[1] stays
		// current) and resolves pin/resident-slot/memory.
		armAsm->Ldr(RWSCRATCH, armVU0Mem(&VU0.VI[_Rd_]));
		const a64::Register dst = _eeGetGPRDestReg(_Rt_, RXSCRATCH);
		armAsm->Sxtw(dst, RWSCRATCH);
		_eeStoreGPRDestReg(_Rt_, dst);
	}
}

// CTC2: cpuRegs.GPR[rt] → VU0.VI[fs] (with special-case registers)
// _Fs_ is known at compile time, so dispatch happens at compile time.
// FBRST and CMSAR1 fall back to interpreter (complex side effects).
// CTC2() is in global namespace (VU0.cpp), referenced via ::CTC2.

void recCOP2_CTC2()
{
	const int fs = _Rd_; // _Fs_ in VU encoding = _Rd_ in EE encoding

	// The VU0 sync is a property of the INSTRUCTION, not of its destination, so
	// it must be emitted before any "this register is read-only" early return.
	// x86 recCTC2 runs COP2_Interlock(1) before its `if (!_Rd_) return`, and the
	// interpreter runs vu0Sync() + _vu0WaitMicro() before its own `_Fs_ == 0`
	// check. Writing the read-only vi00 is a standard "wait until VU0 finishes"
	// barrier idiom (Xenosaga Episode I uses it throughout its transform setup),
	// so returning early without emitting the interlock silently deletes the
	// barrier: the EE then races ahead of the micro program and consumes a
	// half-computed transform. Symptom was a massively zoomed-in scene.
	if (fs == 0)
	{
		// vi00 is hardwired read-only, so there is nothing to write — but the
		// interlock still applies. Matches x86, which returns after
		// COP2_Interlock(1) and therefore skips the non-interlock sync below.
		if (cpuRegs.code & 1)
			cop2EmitConditionalSync(true, _vu0WaitMicro);
		return;
	}

	// FBRST and CMSAR1 have complex side effects — use interpreter (::CTC2 does
	// its own vu0Sync/_vu0WaitMicro, so the sync is covered on that path).
	if (fs == REG_FBRST || fs == REG_CMSAR1)
	{
		recCall(::CTC2);
		return;
	}

	// For all other cases: conditional sync, then inline write. S4-1: no
	// block-wide flush — the body reads rt coherently via _eeMoveGPRtoR
	// (const/scalar/quad/pin aware) and writes only VU0 state; its raw w1/w2/
	// w3/w9 scratch is outside the EE allocator pool by the GE-M2 carve-out.
	cop2EmitConditionalSync(cpuRegs.code & 1, _vu0WaitMicro);

	// Read-only registers — the sync above is the whole effect; no write. (x86
	// likewise falls through to its switch and breaks, after the sync.)
	if (fs == REG_MAC_FLAG || fs == REG_TPC || fs == REG_VPU_STAT)
		return;

	// Load source value from cpuRegs.GPR[rt].UL[0]
	if (GPR_IS_CONST1(_Rt_))
	{
		armAsm->Mov(RWSCRATCH, g_cpuConstRegs[_Rt_].UL[0]);
	}
	else
	{
		// Coherent move into RWSCRATCH (pin mirror / resident slot / memory);
		// the per-fs masking below is RWSCRATCH-based.
		_eeMoveGPRtoR(RWSCRATCH, _Rt_);
	}

	if (fs == REG_R)
	{
		// REG_R: (value & 0x7FFFFF) | 0x3F800000
		armAsm->And(RWSCRATCH, RWSCRATCH, 0x7FFFFF);
		armAsm->Orr(RWSCRATCH, RWSCRATCH, 0x3F800000);
		armAsm->Str(RWSCRATCH, armVU0Mem(&VU0.VI[REG_R]));
	}
	else if (fs == REG_CLIP_FLAG)
	{
		// REG_CLIP_FLAG: 24 bits wide, written to both clipflag and VI.
		armAsm->And(RWSCRATCH, RWSCRATCH, 0xFFFFFF);
		armAsm->Str(RWSCRATCH, armVU0Mem(&VU0.clipflag));
		armAsm->Str(RWSCRATCH, armVU0Mem(&VU0.VI[REG_CLIP_FLAG]));
	}
	else if (fs == REG_CMSAR0)
	{
		// A microprogram start address, so 16 bits wide. Masked rather than
		// stored narrow: the upper half reads back as zero whatever it held.
		armAsm->And(RWSCRATCH, RWSCRATCH, 0xFFFF);
		armAsm->Str(RWSCRATCH, armVU0Mem(&VU0.VI[REG_CMSAR0]));
	}
	else if (fs == REG_STATUS_FLAG)
	{
		// STATUS_FLAG: take only the 0xFC0 field from the GPR, preserve the
		// low-6 sticky bits in VI[STATUS], then denormalize the result
		// (mVUallocSFLAGd) and broadcast it into all four lanes of
		// micro_statusflags — microVU reads that array for flag sync, so a raw
		// 32-bit overwrite of VI[STATUS] alone leaves it stale and corrupts VU
		// flag state. RWSCRATCH = GPR[_Rt_].UL[0] here (== 0 for _Rt_==0, so
		// the RMW degrades to STATUS &= 0x3F).
		armAsm->And(RWSCRATCH, RWSCRATCH, 0xFC0); // masked field from GPR

		armAsm->Ldr(RWARG2, armVU0Mem(&VU0.VI[REG_STATUS_FLAG]));
		armAsm->And(RWARG2, RWARG2, 0x3F);        // preserve sticky bits 0-5
		armAsm->Orr(RWARG2, RWARG2, RWSCRATCH);   // RWARG2 = new normalized STATUS
		armAsm->Str(RWARG2, armVU0Mem(&VU0.VI[REG_STATUS_FLAG]));

		// Denormalize the new STATUS (in RWARG2) into RWSCRATCH:
		//   denorm = ((s>>3)&0x18) | ((s<<11)&0x1800) | ((s<<14)&0x3cf0000)
		armAsm->Lsr(RWSCRATCH, RWARG2, 3);
		armAsm->And(RWSCRATCH, RWSCRATCH, 0x18);
		armAsm->Lsl(a64::w2, RWARG2, 11);
		armAsm->And(a64::w2, a64::w2, 0x1800);
		armAsm->Orr(RWSCRATCH, RWSCRATCH, a64::w2);
		armAsm->Lsl(a64::w3, RWARG2, 14);
		armAsm->Mov(a64::w9, 0x3cf0000); // not a valid logical-imm; materialize (w9: reserved scratch — w4 is allocatable)
		armAsm->And(a64::w3, a64::w3, a64::w9);
		armAsm->Orr(RWSCRATCH, RWSCRATCH, a64::w3);

		// Broadcast the denormalized value into all 4 lanes of micro_statusflags.
		armAsm->Dup(RQSCRATCH.V4S(), RWSCRATCH);
		armAsm->Str(RQSCRATCH, armVU0Mem(&VU0.micro_statusflags));
	}
	else if (fs < REG_STATUS_FLAG)
	{
		// Integer VIs (1-15) are physically 16-bit; the micro JIT reads/writes
		// them as 16-bit, so a 32-bit store would leave stale upper bits that a
		// later CFC2 (.UL) reads back. Store only the low 16 bits, as the
		// shared interpreter CTC2 does.
		armAsm->Strh(RWSCRATCH, armVU0Mem(&VU0.VI[fs]));
	}
	else
	{
		// Control VIs (>= REG_STATUS_FLAG) reaching the default: full 32-bit.
		armAsm->Str(RWSCRATCH, armVU0Mem(&VU0.VI[fs]));
	}
}

// ========================================================================
//  COP2 Integer ops: IADD, ISUB, IADDI, IAND, IOR
// ========================================================================
// 16-bit VI register operations. VU field encoding:
//   _Id_ = _Sa_ & 0xF (destination VI), _Is_ = _Rd_ & 0xF, _It_ = _Rt_ & 0xF

#define _Id_cop2 (_Sa_ & 0xF)
#define _Is_cop2 (_Rd_ & 0xF)
#define _It_cop2 (_Rt_ & 0xF)

// IADD: VI[id] = VI[is] + VI[it]
void recCOP2_VIADD()
{
	cop2EmitConditionalSync(false, _vu0FinishMicro);
	if (_Id_cop2 == 0) return;

	armAsm->Ldrsh(RWSCRATCH, armVU0Mem(&VU0.VI[_Is_cop2]));
	armAsm->Ldrsh(RWARG2, armVU0Mem(&VU0.VI[_It_cop2]));
	armAsm->Add(RWSCRATCH, RWSCRATCH, RWARG2);
	armAsm->Strh(RWSCRATCH, armVU0Mem(&VU0.VI[_Id_cop2]));
}

// ISUB: VI[id] = VI[is] - VI[it]
void recCOP2_VISUB()
{
	cop2EmitConditionalSync(false, _vu0FinishMicro);
	if (_Id_cop2 == 0) return;

	armAsm->Ldrsh(RWSCRATCH, armVU0Mem(&VU0.VI[_Is_cop2]));
	armAsm->Ldrsh(RWARG2, armVU0Mem(&VU0.VI[_It_cop2]));
	armAsm->Sub(RWSCRATCH, RWSCRATCH, RWARG2);
	armAsm->Strh(RWSCRATCH, armVU0Mem(&VU0.VI[_Id_cop2]));
}

// IADDI: VI[it] = VI[is] + sign_ext_5bit_imm
void recCOP2_VIADDI()
{
	cop2EmitConditionalSync(false, _vu0FinishMicro);
	if (_It_cop2 == 0) return;

	// 5-bit immediate at bits 10-6, sign-extended
	s16 imm = ((_Sa_ & 0x1F));
	imm = ((imm & 0x10) ? (s16)(0xFFF0 | imm) : imm);

	armAsm->Ldrsh(RWSCRATCH, armVU0Mem(&VU0.VI[_Is_cop2]));
	armAsm->Add(RWSCRATCH, RWSCRATCH, imm);
	armAsm->Strh(RWSCRATCH, armVU0Mem(&VU0.VI[_It_cop2]));
}

// IAND: VI[id] = VI[is] & VI[it]
void recCOP2_VIAND()
{
	cop2EmitConditionalSync(false, _vu0FinishMicro);
	if (_Id_cop2 == 0) return;

	armAsm->Ldrh(RWSCRATCH, armVU0Mem(&VU0.VI[_Is_cop2]));
	armAsm->Ldrh(RWARG2, armVU0Mem(&VU0.VI[_It_cop2]));
	armAsm->And(RWSCRATCH, RWSCRATCH, RWARG2);
	armAsm->Strh(RWSCRATCH, armVU0Mem(&VU0.VI[_Id_cop2]));
}

// IOR: VI[id] = VI[is] | VI[it]
void recCOP2_VIOR()
{
	cop2EmitConditionalSync(false, _vu0FinishMicro);
	if (_Id_cop2 == 0) return;

	armAsm->Ldrh(RWSCRATCH, armVU0Mem(&VU0.VI[_Is_cop2]));
	armAsm->Ldrh(RWARG2, armVU0Mem(&VU0.VI[_It_cop2]));
	armAsm->Orr(RWSCRATCH, RWSCRATCH, RWARG2);
	armAsm->Strh(RWSCRATCH, armVU0Mem(&VU0.VI[_Id_cop2]));
}

// ========================================================================
//  SIMPLE template: VMOVE, VMR32, VNOP, VWAITQ, VABS
// ========================================================================

// VMOVE: VF[ft] = VF[fs] (masked by dest)
void recCOP2_VMOVE()
{
	cop2EmitConditionalSync(false, _vu0FinishMicro);
	if (_Ft_cop2 == 0) return; // VF0 is read-only

	const int xyzw = _XYZW_cop2;
	if (xyzw == 0) return;

	// VMOVE fx,fx moves a value onto itself — architecturally a no-op for any
	// dest mask. It must ALSO bail here for cache correctness: cop2ResultReg
	// claims ft no-fill, and with fs == ft the ViaCache lookup below would hit
	// that just-claimed (uninitialized) slot and skip the load.
	if (_Fs_cop2 == _Ft_cop2) return;

	const a64::VRegister src = cop2GetVF(_Fs_cop2);
	const a64::VRegister rd = cop2ResultReg(_Ft_cop2, _XYZW_cop2);
	if (rd.GetCode() != src.GetCode())
		armAsm->Mov(rd.V16B(), src.V16B());
	cop2ApplyDestMaskExplicit(_Ft_cop2, _XYZW_cop2, rd);
}

// VMR32: rotate VF[fs] lanes right by one, store to VF[ft] (masked)
// x=y, y=z, z=w, w=x (rotate left in element order)
void recCOP2_VMR32()
{
	cop2EmitConditionalSync(false, _vu0FinishMicro);
	if (_Ft_cop2 == 0) return;

	const int xyzw = _XYZW_cop2;
	if (xyzw == 0) return;

	const a64::VRegister fs = cop2GetVF(_Fs_cop2);
	const a64::VRegister rd = cop2ResultReg(_Ft_cop2, _XYZW_cop2);
	// EXT rotates: target lane order is [y,z,w,x] from [x,y,z,w]
	// That's a left rotation by 1 lane = EXT #4 (4 bytes)
	armAsm->Ext(rd.V16B(), fs.V16B(), fs.V16B(), 4);
	cop2ApplyDestMaskExplicit(_Ft_cop2, _XYZW_cop2, rd);
}

// VNOP: no operation. Still consumes the analysis sync mark: x86 syncs every
// COP2-CO special op in the recCOP2_SPEC1 dispatch wrapper, and the
// COP2MicroFinishPass clears its pending state when it places the mark — an
// op that drops it leaves the rest of the block unsynced.
void recCOP2_VNOP()
{
	cop2EmitConditionalSync(false, _vu0FinishMicro);
}

// VWAITQ: wait for Q register (no-op in macro mode; sync mark as VNOP)
void recCOP2_VWAITQ()
{
	cop2EmitConditionalSync(false, _vu0FinishMicro);
}

// VABS: VF[ft] = abs(VF[fs]) (masked)
void recCOP2_VABS()
{
	cop2EmitConditionalSync(false, _vu0FinishMicro);
	if (_Ft_cop2 == 0) return;

	const int xyzw = _XYZW_cop2;
	if (xyzw == 0) return;

	const a64::VRegister src = cop2GetVF(_Fs_cop2);
	const a64::VRegister rd = cop2ResultReg(_Ft_cop2, _XYZW_cop2);
	armAsm->Fabs(rd.V4S(), src.V4S());
	cop2ApplyDestMaskExplicit(_Ft_cop2, _XYZW_cop2, rd);
}

// ========================================================================
//  VEC_ARITH template: VADD, VSUB, VMUL
//  Pattern: VF[fd] = VF[fs] OP VF[ft] (masked by dest)
// ========================================================================

// The checked FMAC of vuClampMode 3 and 4 (cop2EmitRangeFmac) with its flag
// update and its write, to VF[fd] and to ACC. Fs and Ft are read before the
// destination is claimed, as everywhere in this file.
static void cop2RangeToVF(Cop2RangeOp op, const a64::VRegister& a, const a64::VRegister& b)
{
	const a64::VRegister acc = cop2RangeAccumulates(op) ? cop2GetACC() : a64::NoVReg;
	const a64::VRegister rd = cop2ResultReg(_Fd_cop2, _XYZW_cop2);
	const Cop2RangeResult r = cop2EmitRangeFmac(op, rd, a, b, acc, _XYZW_cop2);
	cop2EmitRangeFlagUpdate(_XYZW_cop2, r);
	cop2ApplyDestMaskExplicit(_Fd_cop2, _XYZW_cop2, r.out);
}

static void cop2RangeToACC(Cop2RangeOp op, const a64::VRegister& a, const a64::VRegister& b)
{
	const a64::VRegister acc = cop2RangeAccumulates(op) ? cop2GetACC() : a64::NoVReg;
	const a64::VRegister rd = cop2ResultRegACC(_XYZW_cop2);
	const Cop2RangeResult r = cop2EmitRangeFmac(op, rd, a, b, acc, _XYZW_cop2);
	cop2EmitRangeFlagUpdate(_XYZW_cop2, r);
	cop2ApplyDestMaskACC(r.out);
}

void recCOP2_VADD()
{
	if (_Fd_cop2 == 0 && _XYZW_cop2 == 0) return;
	setupMacroOp_arm64(0x110);

	const a64::VRegister fs = cop2GetVF(_Fs_cop2);
	const a64::VRegister ft = cop2GetVF(_Ft_cop2);
	if (cop2RangeChecked())
	{
		cop2RangeToVF(Cop2RangeOp::Add, fs, ft);
		endMacroOp_arm64(0x110);
		return;
	}
	const a64::VRegister rd = cop2ResultReg(_Fd_cop2, _XYZW_cop2);
	cop2EmitAdd(rd, fs, ft);
	cop2ClampResultReg(rd);
	cop2EmitFlagUpdate(_XYZW_cop2, rd);
	cop2ApplyDestMaskExplicit(_Fd_cop2, _XYZW_cop2, rd);

	endMacroOp_arm64(0x110);
}

void recCOP2_VSUB()
{
	if (_Fd_cop2 == 0 && _XYZW_cop2 == 0) return;
	setupMacroOp_arm64(0x110);

	// NB: claim the operand slots (cop2GetVF) BEFORE the result slot
	// (cop2ResultReg). A full-mask cop2ResultReg claims _Fd's VF-cache slot
	// with fill=false — resident but unloaded; if it runs first and _Fd
	// aliases _Fs/_Ft, the subsequent cop2GetVF finds that empty slot and
	// hands back garbage instead of the operand (OutRun 2006 cars-through-
	// floor, 2026-07-20). VADD/VMUL already load operands first; keep VSUB
	// in the same order, per-branch.
	// mVU_SUB's row is (_XYZW_PS) ? (cFs | cFt) : 0, deliberately not carried
	// here: clamping an exp-0xFF operand moves it a whole binade, which costs
	// more than the NaN it avoids. For max - 2^128 the console returns
	// 0x7F7FFFFE, unclamped operands give 0x7F7FFFFF and clamped ones give
	// zero. This stays at x86's answer's expense until the operands can be held
	// at their real magnitude.
	a64::VRegister rd;
	if (_Fs_cop2 == _Ft_cop2)
	{
		// PS2 x - x is exactly +0 in every lane: VU floats have no inf/NaN,
		// so exp-FF bit patterns are valid huge numbers that cancel. A host
		// Fsub would give NaN - NaN = NaN and the result clamp would turn
		// that into +FLT_MAX (True Crime NYC black-world, 2026-07-20).
		// Mirrors microVU_Upper's (_Ft_ == _Fs_) opCase1 short-circuit —
		// non-broadcast only, matching x86 ("Don't do this with BC's!").
		rd = cop2ResultReg(_Fd_cop2, _XYZW_cop2);
		armAsm->Movi(rd.V4S(), 0);
	}
	else
	{
		const a64::VRegister fs = cop2GetVF(_Fs_cop2);
		const a64::VRegister ft = cop2GetVF(_Ft_cop2);
		if (cop2RangeChecked())
		{
			cop2RangeToVF(Cop2RangeOp::Sub, fs, ft);
			endMacroOp_arm64(0x110);
			return;
		}
		rd = cop2ResultReg(_Fd_cop2, _XYZW_cop2);
		cop2EmitSub(rd, fs, ft);
		cop2ClampResultReg(rd);
	}
	cop2EmitFlagUpdate(_XYZW_cop2, rd);
	cop2ApplyDestMaskExplicit(_Fd_cop2, _XYZW_cop2, rd);

	endMacroOp_arm64(0x110);
}

void recCOP2_VMUL()
{
	if (_Fd_cop2 == 0 && _XYZW_cop2 == 0) return;
	setupMacroOp_arm64(0x110);

	const a64::VRegister fs = cop2GetVF(_Fs_cop2);
	const a64::VRegister ft = cop2GetVF(_Ft_cop2);
	if (cop2RangeChecked())
	{
		cop2RangeToVF(Cop2RangeOp::Mul, fs, ft);
		endMacroOp_arm64(0x110);
		return;
	}
	// Both multiplicands, at every dest field. Either one at exponent 255 is a
	// NaN to the host multiply, and the result clamp folds that to +FLT_MAX
	// where the VU returns the product of two numbers -- for a zero against it,
	// zero. mVU_MUL's table row is (_XYZW_PS) ? (cFs | cFt) : cFs, and a partial
	// dest field leaving Ft alone is where Jak and Daxter walks off a wild jalr
	// from `0 * q` with a Q of 0x7FFFFFFF at dest 0xE.
	cop2ClampOperandInto(RQSCRATCH, fs);
	cop2ClampOperandInto(RQSCRATCH2, ft);
	const a64::VRegister rd = cop2ResultReg(_Fd_cop2, _XYZW_cop2);
	cop2EmitMul(rd, RQSCRATCH, RQSCRATCH2);
	cop2ClampResultReg(rd);
	cop2EmitFlagUpdate(_XYZW_cop2, rd);
	cop2ApplyDestMaskExplicit(_Fd_cop2, _XYZW_cop2, rd);

	endMacroOp_arm64(0x110);
}

void recCOP2_VMAX()
{
	cop2EmitConditionalSync(false, _vu0FinishMicro);
	if (_Fd_cop2 == 0) return;

	const a64::VRegister fs = cop2GetVF(_Fs_cop2);
	const a64::VRegister ft = cop2GetVF(_Ft_cop2);
	cop2EmitIntegerMax(fs, ft);
	cop2ApplyDestMask(_Fd_cop2);
}

void recCOP2_VMINI()
{
	cop2EmitConditionalSync(false, _vu0FinishMicro);
	if (_Fd_cop2 == 0) return;

	const a64::VRegister fs = cop2GetVF(_Fs_cop2);
	const a64::VRegister ft = cop2GetVF(_Ft_cop2);
	cop2EmitIntegerMin(fs, ft);
	cop2ApplyDestMask(_Fd_cop2);
}

// ========================================================================
//  Broadcast helpers for _BC variants
// ========================================================================

// Load VF[ft] and broadcast lane 'bc' (0=x, 1=y, 2=z, 3=w) to all lanes
static void cop2LoadBroadcast(const a64::VRegister& qreg, int vfReg, int bc)
{
	armAsm->Dup(qreg.V4S(), cop2GetVF(vfReg).V4S(), bc);
}

// ========================================================================
//  ADD_BC / SUB_BC / MUL_BC template
//  Pattern: VF[fd] = VF[fs] OP VF[ft].bc (broadcast one lane)
// ========================================================================

// Helper macro for broadcast binary ops (with input/output clamping + flags).
// mulClamp=true bounds both FMAC operands (MUL family), for the reason
// recCOP2_VMUL gives. ADD passes false because mVU_ADDx's clampType is 0; SUB
// passes false against its table row, for the reason recCOP2_VSUB gives.
#define COP2_BC_OP(name, emitOp, rangeOp, bc, mulClamp) \
	void recCOP2_V##name() \
	{ \
		if (_Fd_cop2 == 0 && _XYZW_cop2 == 0) return; \
		setupMacroOp_arm64(0x110); \
		const a64::VRegister fs = cop2GetVF(_Fs_cop2); \
		cop2LoadBroadcast(RQSCRATCH2, _Ft_cop2, bc); \
		if (cop2RangeChecked()) \
		{ \
			cop2RangeToVF(Cop2RangeOp::rangeOp, fs, RQSCRATCH2); \
			endMacroOp_arm64(0x110); \
			return; \
		} \
		a64::VRegister mulA = fs; \
		if (mulClamp) \
		{ \
			cop2ClampOperandInto(RQSCRATCH, fs); \
			mulA = RQSCRATCH; \
			cop2ClampOperandInto(RQSCRATCH2, RQSCRATCH2); /* in place */ \
		} \
		const a64::VRegister rd = cop2ResultReg(_Fd_cop2, _XYZW_cop2); \
		emitOp(rd, mulA, RQSCRATCH2); \
		cop2ClampResultReg(rd); \
		cop2EmitFlagUpdate(_XYZW_cop2, rd); \
		cop2ApplyDestMaskExplicit(_Fd_cop2, _XYZW_cop2, rd); \
		endMacroOp_arm64(0x110); \
	}

// ADDx/y/z/w
COP2_BC_OP(ADDx, cop2EmitAdd, Add, 0, false)
COP2_BC_OP(ADDy, cop2EmitAdd, Add, 1, false)
COP2_BC_OP(ADDz, cop2EmitAdd, Add, 2, false)
COP2_BC_OP(ADDw, cop2EmitAdd, Add, 3, false)

// SUBx/y/z/w
COP2_BC_OP(SUBx, cop2EmitSub, Sub, 0, false)
COP2_BC_OP(SUBy, cop2EmitSub, Sub, 1, false)
COP2_BC_OP(SUBz, cop2EmitSub, Sub, 2, false)
COP2_BC_OP(SUBw, cop2EmitSub, Sub, 3, false)

// MULx/y/z/w — both operands bounded at every dest mask. mVU_MULx's row bounds
// Ft on a full mask only.
COP2_BC_OP(MULx, cop2EmitMul, Mul, 0, true)
COP2_BC_OP(MULy, cop2EmitMul, Mul, 1, true)
COP2_BC_OP(MULz, cop2EmitMul, Mul, 2, true)
COP2_BC_OP(MULw, cop2EmitMul, Mul, 3, true)

// MAXx/y/z/w — PS2 integer comparison, not IEEE FMAX
#define COP2_BC_MAX(name, bc) \
	void recCOP2_V##name() \
	{ \
		cop2EmitConditionalSync(false, _vu0FinishMicro); \
		if (_Fd_cop2 == 0) return; \
		const a64::VRegister fs = cop2GetVF(_Fs_cop2); \
		cop2LoadBroadcast(RQSCRATCH2, _Ft_cop2, bc); \
		cop2EmitIntegerMax(fs, RQSCRATCH2); \
		cop2ApplyDestMask(_Fd_cop2); \
	}

// MINIx/y/z/w — PS2 integer comparison, not IEEE FMIN
#define COP2_BC_MINI(name, bc) \
	void recCOP2_V##name() \
	{ \
		cop2EmitConditionalSync(false, _vu0FinishMicro); \
		if (_Fd_cop2 == 0) return; \
		const a64::VRegister fs = cop2GetVF(_Fs_cop2); \
		cop2LoadBroadcast(RQSCRATCH2, _Ft_cop2, bc); \
		cop2EmitIntegerMin(fs, RQSCRATCH2); \
		cop2ApplyDestMask(_Fd_cop2); \
	}

COP2_BC_MAX(MAXx, 0)
COP2_BC_MAX(MAXy, 1)
COP2_BC_MAX(MAXz, 2)
COP2_BC_MAX(MAXw, 3)

COP2_BC_MINI(MINIx, 0)
COP2_BC_MINI(MINIy, 1)
COP2_BC_MINI(MINIz, 2)
COP2_BC_MINI(MINIw, 3)

// MAXi/MINIi — broadcast I register, PS2 integer comparison
void recCOP2_VMAXi()
{
	cop2EmitConditionalSync(false, _vu0FinishMicro);
	if (_Fd_cop2 == 0) return;

	const a64::VRegister fs = cop2GetVF(_Fs_cop2);
	armLd1rVU0(RQSCRATCH2.V4S(), &VU0.VI[REG_I]);
	cop2EmitIntegerMax(fs, RQSCRATCH2);
	cop2ApplyDestMask(_Fd_cop2);
}

void recCOP2_VMINIi()
{
	cop2EmitConditionalSync(false, _vu0FinishMicro);
	if (_Fd_cop2 == 0) return;

	const a64::VRegister fs = cop2GetVF(_Fs_cop2);
	armLd1rVU0(RQSCRATCH2.V4S(), &VU0.VI[REG_I]);
	cop2EmitIntegerMin(fs, RQSCRATCH2);
	cop2ApplyDestMask(_Fd_cop2);
}

// ========================================================================
//  ADDq/SUBq/MULq — broadcast Q register
// ========================================================================

#define COP2_Q_OP(name, emitOp, rangeOp, mulClamp) \
	void recCOP2_V##name() \
	{ \
		if (_Fd_cop2 == 0 && _XYZW_cop2 == 0) return; \
		setupMacroOp_arm64(0x111); \
		const a64::VRegister fs = cop2GetVF(_Fs_cop2); \
		armLd1rVU0(RQSCRATCH2.V4S(), &VU0.VI[REG_Q]); \
		if (cop2RangeChecked()) \
		{ \
			cop2RangeToVF(Cop2RangeOp::rangeOp, fs, RQSCRATCH2); \
			endMacroOp_arm64(0x111); \
			return; \
		} \
		a64::VRegister mulA = fs; \
		if (mulClamp) \
		{ \
			cop2ClampOperandInto(RQSCRATCH, fs); \
			mulA = RQSCRATCH; \
			cop2ClampOperandInto(RQSCRATCH2, RQSCRATCH2); /* in place */ \
		} \
		const a64::VRegister rd = cop2ResultReg(_Fd_cop2, _XYZW_cop2); \
		emitOp(rd, mulA, RQSCRATCH2); \
		cop2ClampResultReg(rd); \
		cop2EmitFlagUpdate(_XYZW_cop2, rd); \
		cop2ApplyDestMaskExplicit(_Fd_cop2, _XYZW_cop2, rd); \
		endMacroOp_arm64(0x111); \
	}

COP2_Q_OP(ADDq, cop2EmitAdd, Add, false)
COP2_Q_OP(SUBq, cop2EmitSub, Sub, false)
COP2_Q_OP(MULq, cop2EmitMul, Mul, true)

// ADDi/SUBi/MULi — broadcast I register
#define COP2_I_OP(name, emitOp, rangeOp, mulClamp) \
	void recCOP2_V##name() \
	{ \
		if (_Fd_cop2 == 0 && _XYZW_cop2 == 0) return; \
		setupMacroOp_arm64(0x110); \
		const a64::VRegister fs = cop2GetVF(_Fs_cop2); \
		armLd1rVU0(RQSCRATCH2.V4S(), &VU0.VI[REG_I]); \
		if (cop2RangeChecked()) \
		{ \
			cop2RangeToVF(Cop2RangeOp::rangeOp, fs, RQSCRATCH2); \
			endMacroOp_arm64(0x110); \
			return; \
		} \
		a64::VRegister mulA = fs; \
		if (mulClamp) \
		{ \
			cop2ClampOperandInto(RQSCRATCH, fs); \
			mulA = RQSCRATCH; \
			cop2ClampOperandInto(RQSCRATCH2, RQSCRATCH2); /* in place */ \
		} \
		const a64::VRegister rd = cop2ResultReg(_Fd_cop2, _XYZW_cop2); \
		emitOp(rd, mulA, RQSCRATCH2); \
		cop2ClampResultReg(rd); \
		cop2EmitFlagUpdate(_XYZW_cop2, rd); \
		cop2ApplyDestMaskExplicit(_Fd_cop2, _XYZW_cop2, rd); \
		endMacroOp_arm64(0x110); \
	}

COP2_I_OP(ADDi, cop2EmitAdd, Add, false)
COP2_I_OP(SUBi, cop2EmitSub, Sub, false)
COP2_I_OP(MULi, cop2EmitMul, Mul, true)

// ========================================================================
//  MADD/MSUB variants: VF[fd] = ACC ± VF[fs] * VF[ft]
// ========================================================================

// MADD/MSUB use separate FMUL+FADD/FSUB (not FMLA/FMLS) to match PS2 VU
// intermediate rounding. PS2 rounds the multiply result before adding to ACC.

void recCOP2_VMADD()
{
	if (_Fd_cop2 == 0 && _XYZW_cop2 == 0) return;
	setupMacroOp_arm64(0x110);

	if (cop2RangeChecked())
	{
		const a64::VRegister fs = cop2GetVF(_Fs_cop2);
		cop2RangeToVF(Cop2RangeOp::MAdd, fs, cop2GetVF(_Ft_cop2));
		endMacroOp_arm64(0x110);
		return;
	}
	const a64::VRegister fs = cop2ProductOperand(RQSCRATCH, cop2GetVF(_Fs_cop2));
	const a64::VRegister ft = cop2ProductOperand(RQSCRATCH2, cop2GetVF(_Ft_cop2));
	const a64::VRegister rd = cop2ResultReg(_Fd_cop2, _XYZW_cop2);
	cop2EmitMul(rd, fs, ft);
	const a64::VRegister acc = cop2GetACC();
	cop2EmitAdd(rd, acc, rd);
	cop2ClampResultReg(rd);
	cop2EmitFlagUpdate(_XYZW_cop2, rd);
	cop2ApplyDestMaskExplicit(_Fd_cop2, _XYZW_cop2, rd);

	endMacroOp_arm64(0x110);
}

// mVU_MSUB's clamp set is cFs when isCOP2.
void recCOP2_VMSUB()
{
	if (_Fd_cop2 == 0 && _XYZW_cop2 == 0) return;
	setupMacroOp_arm64(0x110);

	const a64::VRegister fs = cop2GetVF(_Fs_cop2);
	if (cop2RangeChecked())
	{
		cop2RangeToVF(Cop2RangeOp::MSub, fs, cop2GetVF(_Ft_cop2));
		endMacroOp_arm64(0x110);
		return;
	}
	const a64::VRegister ft = cop2ProductOperand(RQSCRATCH, cop2GetVF(_Ft_cop2));
	cop2ClampOperandInto(RQSCRATCH2, fs);
	const a64::VRegister rd = cop2ResultReg(_Fd_cop2, _XYZW_cop2);
	cop2EmitMul(rd, RQSCRATCH2, ft);
	const a64::VRegister acc = cop2GetACC();
	cop2EmitSub(rd, acc, rd);
	cop2ClampResultReg(rd);
	cop2EmitFlagUpdate(_XYZW_cop2, rd);
	cop2ApplyDestMaskExplicit(_Fd_cop2, _XYZW_cop2, rd);

	endMacroOp_arm64(0x110);
}

// MADD/MSUB broadcast variants: separate FMUL + FADD/FSUB.
//
// MADDx/y/z/w pre-clamp Fs before the multiply (clampFs=true, mVU_MADDx's cFs).
// An exponent-255 Fs is a number to the VU, and zero times it is zero; to the
// host it is an Inf or a NaN, and against a zero Ft it gives a NaN that the
// result clamp turns into FLT_MAX. MSUBx/y/z/w leave Fs as it is
// (clampFs=false), as mVU_MSUBx/y/z/w do, and differ from the VU there below
// vuClampMode 2.
// MADDw's set is cACC|cFt|cFs when isCOP2; the extra two ride the scratch pair.
#define COP2_MADD_BC(name, emitOp, rangeOp, bc, clampFs, clampFtAcc) \
	void recCOP2_V##name() \
	{ \
		if (_Fd_cop2 == 0 && _XYZW_cop2 == 0) return; \
		setupMacroOp_arm64(0x110); \
		const a64::VRegister fs = cop2GetVF(_Fs_cop2); \
		if (cop2RangeChecked()) \
		{ \
			cop2LoadBroadcast(RQSCRATCH2, _Ft_cop2, bc); \
			cop2RangeToVF(Cop2RangeOp::rangeOp, fs, RQSCRATCH2); \
			endMacroOp_arm64(0x110); \
			return; \
		} \
		a64::VRegister mulA = fs; \
		if (clampFs || cop2ClampProducts()) \
		{ \
			cop2ClampOperandInto(RQSCRATCH, fs); \
			mulA = RQSCRATCH; \
		} \
		cop2LoadBroadcast(RQSCRATCH2, _Ft_cop2, bc); \
		if (clampFtAcc || cop2ClampProducts()) \
			cop2ClampOperandInto(RQSCRATCH2, RQSCRATCH2); /* in place */ \
		const a64::VRegister rd = cop2ResultReg(_Fd_cop2, _XYZW_cop2); \
		cop2EmitMul(rd, mulA, RQSCRATCH2); \
		const a64::VRegister acc = cop2GetACC(); \
		if (clampFtAcc) \
		{ \
			cop2ClampOperandInto(RQSCRATCH2, acc); \
			emitOp(rd, RQSCRATCH2, rd); \
		} \
		else \
			emitOp(rd, acc, rd); \
		cop2ClampResultReg(rd); \
		cop2EmitFlagUpdate(_XYZW_cop2, rd); \
		cop2ApplyDestMaskExplicit(_Fd_cop2, _XYZW_cop2, rd); \
		endMacroOp_arm64(0x110); \
	}

COP2_MADD_BC(MADDx, cop2EmitAdd, MAdd, 0, true, false)
COP2_MADD_BC(MADDy, cop2EmitAdd, MAdd, 1, true, false)
COP2_MADD_BC(MADDz, cop2EmitAdd, MAdd, 2, true, false)
COP2_MADD_BC(MADDw, cop2EmitAdd, MAdd, 3, true, true)

COP2_MADD_BC(MSUBx, cop2EmitSub, MSub, 0, false, false)
COP2_MADD_BC(MSUBy, cop2EmitSub, MSub, 1, false, false)
COP2_MADD_BC(MSUBz, cop2EmitSub, MSub, 2, false, false)
COP2_MADD_BC(MSUBw, cop2EmitSub, MSub, 3, false, false)

// MADDq/MSUBq — broadcast Q
#define COP2_MADD_Q(name, emitOp, rangeOp) \
	void recCOP2_V##name() \
	{ \
		if (_Fd_cop2 == 0 && _XYZW_cop2 == 0) return; \
		setupMacroOp_arm64(0x111); \
		if (cop2RangeChecked()) \
		{ \
			const a64::VRegister fs = cop2GetVF(_Fs_cop2); \
			armLd1rVU0(RQSCRATCH2.V4S(), &VU0.VI[REG_Q]); \
			cop2RangeToVF(Cop2RangeOp::rangeOp, fs, RQSCRATCH2); \
			endMacroOp_arm64(0x111); \
			return; \
		} \
		const a64::VRegister fs = cop2ProductOperand(RQSCRATCH, cop2GetVF(_Fs_cop2)); \
		armLd1rVU0(RQSCRATCH2.V4S(), &VU0.VI[REG_Q]); \
		const a64::VRegister ft = cop2ProductOperand(RQSCRATCH2, RQSCRATCH2); \
		const a64::VRegister rd = cop2ResultReg(_Fd_cop2, _XYZW_cop2); \
		cop2EmitMul(rd, fs, ft); \
		const a64::VRegister acc = cop2GetACC(); \
		emitOp(rd, acc, rd); \
		cop2ClampResultReg(rd); \
		cop2EmitFlagUpdate(_XYZW_cop2, rd); \
		cop2ApplyDestMaskExplicit(_Fd_cop2, _XYZW_cop2, rd); \
		endMacroOp_arm64(0x111); \
	}

COP2_MADD_Q(MADDq, cop2EmitAdd, MAdd)
COP2_MADD_Q(MSUBq, cop2EmitSub, MSub)

// MADDi/MSUBi — broadcast I
#define COP2_MADD_I(name, emitOp, rangeOp) \
	void recCOP2_V##name() \
	{ \
		if (_Fd_cop2 == 0 && _XYZW_cop2 == 0) return; \
		setupMacroOp_arm64(0x110); \
		if (cop2RangeChecked()) \
		{ \
			const a64::VRegister fs = cop2GetVF(_Fs_cop2); \
			armLd1rVU0(RQSCRATCH2.V4S(), &VU0.VI[REG_I]); \
			cop2RangeToVF(Cop2RangeOp::rangeOp, fs, RQSCRATCH2); \
			endMacroOp_arm64(0x110); \
			return; \
		} \
		const a64::VRegister fs = cop2ProductOperand(RQSCRATCH, cop2GetVF(_Fs_cop2)); \
		armLd1rVU0(RQSCRATCH2.V4S(), &VU0.VI[REG_I]); \
		const a64::VRegister ft = cop2ProductOperand(RQSCRATCH2, RQSCRATCH2); \
		const a64::VRegister rd = cop2ResultReg(_Fd_cop2, _XYZW_cop2); \
		cop2EmitMul(rd, fs, ft); \
		const a64::VRegister acc = cop2GetACC(); \
		emitOp(rd, acc, rd); \
		cop2ClampResultReg(rd); \
		cop2EmitFlagUpdate(_XYZW_cop2, rd); \
		cop2ApplyDestMaskExplicit(_Fd_cop2, _XYZW_cop2, rd); \
		endMacroOp_arm64(0x110); \
	}

COP2_MADD_I(MADDi, cop2EmitAdd, MAdd)
COP2_MADD_I(MSUBi, cop2EmitSub, MSub)

// The OP rotation for vuClampMode 3 and 4, into RQSCRATCH2 and q28 so that q27
// is left for the product. RQSCRATCH is the result, never a source.
static void cop2RangeOpRotate(const a64::VRegister& fs, const a64::VRegister& ft)
{
	cop2EmitOpRotate(fs, ft, RQSCRATCH2, a64::VRegister(28, 128));
}

// OPMSUB: VF[fd].<dest> = ACC - fs.yzxw * ft.zxyI
void recCOP2_VOPMSUB()
{
	if (_Fd_cop2 == 0 && _XYZW_cop2 == 0) return;
	setupMacroOp_arm64(0x110);

	const a64::VRegister fs = cop2GetVF(_Fs_cop2);
	const a64::VRegister ft = cop2GetVF(_Ft_cop2);
	const a64::VRegister acc = cop2GetACC();
	if (cop2RangeChecked())
	{
		cop2RangeOpRotate(fs, ft);
		const Cop2RangeResult r = cop2EmitRangeFmac(Cop2RangeOp::MSub, RQSCRATCH, RQSCRATCH2,
			a64::VRegister(28, 128), acc, _XYZW_cop2, fs, ft);
		cop2EmitRangeFlagUpdate(_XYZW_cop2, r);
		cop2ApplyDestMask(_Fd_cop2);
		endMacroOp_arm64(0x110);
		return;
	}

	const a64::VRegister fsRot = a64::VRegister(28, 128);
	const a64::VRegister ftRot = a64::VRegister(27, 128);
	cop2EmitOpRotate(fs, ft, fsRot, ftRot);
	cop2ProductOperand(fsRot, fsRot);
	cop2ProductOperand(ftRot, ftRot);

	// Separate FMUL+FSUB for PS2 rounding.
	cop2EmitMul(RQSCRATCH, fsRot, ftRot);
	cop2EmitSub(RQSCRATCH, acc, RQSCRATCH);
	cop2ClampResult();
	cop2EmitFlagUpdate(_XYZW_cop2);
	cop2ApplyDestMask(_Fd_cop2);

	endMacroOp_arm64(0x110);
}

// ========================================================================
//  Accumulator write variants (xxxA): result goes to ACC instead of VF[fd]
// ========================================================================

// VADDA/VSUBA/VMULA: ACC = VF[fs] OP VF[ft]
#define COP2_ACCUM_OP(name, emitOp, rangeOp, isMul) \
	void recCOP2_V##name() \
	{ \
		setupMacroOp_arm64(0x110); \
		const a64::VRegister fs = cop2GetVF(_Fs_cop2); \
		const a64::VRegister ft = cop2GetVF(_Ft_cop2); \
		if (cop2RangeChecked()) \
		{ \
			cop2RangeToACC(Cop2RangeOp::rangeOp, fs, ft); \
			endMacroOp_arm64(0x110); \
			return; \
		} \
		const a64::VRegister mulA = isMul ? cop2ProductOperand(RQSCRATCH, fs) : fs; \
		const a64::VRegister mulB = isMul ? cop2ProductOperand(RQSCRATCH2, ft) : ft; \
		const a64::VRegister rdA = cop2ResultRegACC(_XYZW_cop2); \
		emitOp(rdA, mulA, mulB); \
		cop2ClampResultReg(rdA); \
		cop2EmitFlagUpdate(_XYZW_cop2, rdA); \
		cop2ApplyDestMaskACC(rdA); \
		endMacroOp_arm64(0x110); \
	}

COP2_ACCUM_OP(ADDA, cop2EmitAdd, Add, false)
COP2_ACCUM_OP(SUBA, cop2EmitSub, Sub, false)
COP2_ACCUM_OP(MULA, cop2EmitMul, Mul, true)

// Broadcast accumulator variants: ACC = VF[fs] OP VF[ft].bc
// mulClamp=true bounds both FMAC operands, for the reason recCOP2_VMUL gives;
// ADD/SUB pass false (clampType=0).
#define COP2_ACCUM_BC(name, emitOp, rangeOp, bc, mulClamp) \
	void recCOP2_V##name() \
	{ \
		setupMacroOp_arm64(0x110); \
		const a64::VRegister fs = cop2GetVF(_Fs_cop2); \
		cop2LoadBroadcast(RQSCRATCH2, _Ft_cop2, bc); \
		if (cop2RangeChecked()) \
		{ \
			cop2RangeToACC(Cop2RangeOp::rangeOp, fs, RQSCRATCH2); \
			endMacroOp_arm64(0x110); \
			return; \
		} \
		a64::VRegister mulA = fs; \
		if (mulClamp) \
		{ \
			cop2ClampOperandInto(RQSCRATCH, fs); \
			mulA = RQSCRATCH; \
			cop2ClampOperandInto(RQSCRATCH2, RQSCRATCH2); /* in place */ \
		} \
		const a64::VRegister rdA = cop2ResultRegACC(_XYZW_cop2); \
		emitOp(rdA, mulA, RQSCRATCH2); \
		cop2ClampResultReg(rdA); \
		cop2EmitFlagUpdate(_XYZW_cop2, rdA); \
		cop2ApplyDestMaskACC(rdA); \
		endMacroOp_arm64(0x110); \
	}

// ADDAx/y/z/w
COP2_ACCUM_BC(ADDAx, cop2EmitAdd, Add, 0, false)
COP2_ACCUM_BC(ADDAy, cop2EmitAdd, Add, 1, false)
COP2_ACCUM_BC(ADDAz, cop2EmitAdd, Add, 2, false)
COP2_ACCUM_BC(ADDAw, cop2EmitAdd, Add, 3, false)

// SUBAx/y/z/w
COP2_ACCUM_BC(SUBAx, cop2EmitSub, Sub, 0, false)
COP2_ACCUM_BC(SUBAy, cop2EmitSub, Sub, 1, false)
COP2_ACCUM_BC(SUBAz, cop2EmitSub, Sub, 2, false)
COP2_ACCUM_BC(SUBAw, cop2EmitSub, Sub, 3, false)

// MULAx/y/z/w — both operands bounded at every dest mask, as for MULx.
// microVU's rows bound less: mVU_MULAx/y/z Fs only, mVU_MULAw Ft too on a full
// mask.
COP2_ACCUM_BC(MULAx, cop2EmitMul, Mul, 0, true)
COP2_ACCUM_BC(MULAy, cop2EmitMul, Mul, 1, true)
COP2_ACCUM_BC(MULAz, cop2EmitMul, Mul, 2, true)
COP2_ACCUM_BC(MULAw, cop2EmitMul, Mul, 3, true)

// ACCUMq variants
#define COP2_ACCUM_Q(name, emitOp, rangeOp, isMul) \
	void recCOP2_V##name() \
	{ \
		setupMacroOp_arm64(0x111); \
		const a64::VRegister fs = cop2GetVF(_Fs_cop2); \
		armLd1rVU0(RQSCRATCH2.V4S(), &VU0.VI[REG_Q]); \
		if (cop2RangeChecked()) \
		{ \
			cop2RangeToACC(Cop2RangeOp::rangeOp, fs, RQSCRATCH2); \
			endMacroOp_arm64(0x111); \
			return; \
		} \
		const a64::VRegister mulA = isMul ? cop2ProductOperand(RQSCRATCH, fs) : fs; \
		const a64::VRegister mulB = isMul ? cop2ProductOperand(RQSCRATCH2, RQSCRATCH2) : RQSCRATCH2; \
		const a64::VRegister rdA = cop2ResultRegACC(_XYZW_cop2); \
		emitOp(rdA, mulA, mulB); \
		cop2ClampResultReg(rdA); \
		cop2EmitFlagUpdate(_XYZW_cop2, rdA); \
		cop2ApplyDestMaskACC(rdA); \
		endMacroOp_arm64(0x111); \
	}

COP2_ACCUM_Q(ADDAq, cop2EmitAdd, Add, false)
COP2_ACCUM_Q(SUBAq, cop2EmitSub, Sub, false)
COP2_ACCUM_Q(MULAq, cop2EmitMul, Mul, true)

// ACCUMi variants
#define COP2_ACCUM_I(name, emitOp, rangeOp, isMul) \
	void recCOP2_V##name() \
	{ \
		setupMacroOp_arm64(0x110); \
		const a64::VRegister fs = cop2GetVF(_Fs_cop2); \
		armLd1rVU0(RQSCRATCH2.V4S(), &VU0.VI[REG_I]); \
		if (cop2RangeChecked()) \
		{ \
			cop2RangeToACC(Cop2RangeOp::rangeOp, fs, RQSCRATCH2); \
			endMacroOp_arm64(0x110); \
			return; \
		} \
		const a64::VRegister mulA = isMul ? cop2ProductOperand(RQSCRATCH, fs) : fs; \
		const a64::VRegister mulB = isMul ? cop2ProductOperand(RQSCRATCH2, RQSCRATCH2) : RQSCRATCH2; \
		const a64::VRegister rdA = cop2ResultRegACC(_XYZW_cop2); \
		emitOp(rdA, mulA, mulB); \
		cop2ClampResultReg(rdA); \
		cop2EmitFlagUpdate(_XYZW_cop2, rdA); \
		cop2ApplyDestMaskACC(rdA); \
		endMacroOp_arm64(0x110); \
	}

COP2_ACCUM_I(ADDAi, cop2EmitAdd, Add, false)
COP2_ACCUM_I(SUBAi, cop2EmitSub, Sub, false)
COP2_ACCUM_I(MULAi, cop2EmitMul, Mul, true)

// MADDA/MSUBA variants: ACC = ACC ± VF[fs] * VF[ft]
// Separate FMUL+FADD/FSUB for PS2 intermediate rounding.
#define COP2_MADDA_OP(name, emitOp, rangeOp) \
	void recCOP2_V##name() \
	{ \
		setupMacroOp_arm64(0x110); \
		if (cop2RangeChecked()) \
		{ \
			const a64::VRegister fs = cop2GetVF(_Fs_cop2); \
			cop2RangeToACC(Cop2RangeOp::rangeOp, fs, cop2GetVF(_Ft_cop2)); \
			endMacroOp_arm64(0x110); \
			return; \
		} \
		const a64::VRegister fs = cop2ProductOperand(RQSCRATCH, cop2GetVF(_Fs_cop2)); \
		const a64::VRegister ft = cop2ProductOperand(RQSCRATCH2, cop2GetVF(_Ft_cop2)); \
		cop2EmitMul(RQSCRATCH, fs, ft); \
		const a64::VRegister acc = cop2GetACC(); \
		const a64::VRegister rdA = (_XYZW_cop2 == 0xF) ? acc : RQSCRATCH; \
		emitOp(rdA, acc, RQSCRATCH); \
		cop2ClampResultReg(rdA); \
		cop2EmitFlagUpdate(_XYZW_cop2, rdA); \
		cop2ApplyDestMaskACC(rdA); \
		endMacroOp_arm64(0x110); \
	}

COP2_MADDA_OP(MADDA, cop2EmitAdd, MAdd)
COP2_MADDA_OP(MSUBA, cop2EmitSub, MSub)

// MADDA/MSUBA broadcast variants: ACC = ACC ± VF[fs] * VF[ft].bc
//
// MADDAx/y/z/w pre-clamp Fs before the multiply (clampFs=true), matching
// mVU_MADDAx/y/z/w's cFs (microVU_Upper.inl). The PS2 VU has no infinities, so
// an exp-FF Fs is an ordinary large number: against a zero broadcast lane it
// must give clamped(Fs)*0 = 0, not the host's Inf*0 = NaN that the post-op
// result clamp then folds to ±FLT_MAX. MSUBAx/y/z/w pass false because x86
// gives them clampType 0 — that Fs divergence is shared and by design.
#define COP2_MADDA_BC(name, emitOp, rangeOp, bc, clampFs) \
	void recCOP2_V##name() \
	{ \
		setupMacroOp_arm64(0x110); \
		const a64::VRegister fs = cop2GetVF(_Fs_cop2); \
		if (cop2RangeChecked()) \
		{ \
			cop2LoadBroadcast(RQSCRATCH2, _Ft_cop2, bc); \
			cop2RangeToACC(Cop2RangeOp::rangeOp, fs, RQSCRATCH2); \
			endMacroOp_arm64(0x110); \
			return; \
		} \
		a64::VRegister mulA = fs; \
		if (clampFs || cop2ClampProducts()) \
		{ \
			cop2ClampOperandInto(RQSCRATCH, fs); \
			mulA = RQSCRATCH; \
		} \
		cop2LoadBroadcast(RQSCRATCH2, _Ft_cop2, bc); \
		if (cop2ClampProducts()) \
			cop2ClampOperandInto(RQSCRATCH2, RQSCRATCH2); /* in place */ \
		cop2EmitMul(RQSCRATCH, mulA, RQSCRATCH2); \
		const a64::VRegister acc = cop2GetACC(); \
		const a64::VRegister rdA = (_XYZW_cop2 == 0xF) ? acc : RQSCRATCH; \
		emitOp(rdA, acc, RQSCRATCH); \
		cop2ClampResultReg(rdA); \
		cop2EmitFlagUpdate(_XYZW_cop2, rdA); \
		cop2ApplyDestMaskACC(rdA); \
		endMacroOp_arm64(0x110); \
	}

COP2_MADDA_BC(MADDAx, cop2EmitAdd, MAdd, 0, true)
COP2_MADDA_BC(MADDAy, cop2EmitAdd, MAdd, 1, true)
COP2_MADDA_BC(MADDAz, cop2EmitAdd, MAdd, 2, true)
COP2_MADDA_BC(MADDAw, cop2EmitAdd, MAdd, 3, true)

COP2_MADDA_BC(MSUBAx, cop2EmitSub, MSub, 0, false)
COP2_MADDA_BC(MSUBAy, cop2EmitSub, MSub, 1, false)
COP2_MADDA_BC(MSUBAz, cop2EmitSub, MSub, 2, false)
COP2_MADDA_BC(MSUBAw, cop2EmitSub, MSub, 3, false)

// MADDAq/MSUBAq
#define COP2_MADDA_Q(name, emitOp, rangeOp) \
	void recCOP2_V##name() \
	{ \
		setupMacroOp_arm64(0x111); \
		if (cop2RangeChecked()) \
		{ \
			const a64::VRegister fs = cop2GetVF(_Fs_cop2); \
			armLd1rVU0(RQSCRATCH2.V4S(), &VU0.VI[REG_Q]); \
			cop2RangeToACC(Cop2RangeOp::rangeOp, fs, RQSCRATCH2); \
			endMacroOp_arm64(0x111); \
			return; \
		} \
		const a64::VRegister fs = cop2ProductOperand(RQSCRATCH, cop2GetVF(_Fs_cop2)); \
		armLd1rVU0(RQSCRATCH2.V4S(), &VU0.VI[REG_Q]); \
		const a64::VRegister ft = cop2ProductOperand(RQSCRATCH2, RQSCRATCH2); \
		cop2EmitMul(RQSCRATCH, fs, ft); \
		const a64::VRegister acc = cop2GetACC(); \
		const a64::VRegister rdA = (_XYZW_cop2 == 0xF) ? acc : RQSCRATCH; \
		emitOp(rdA, acc, RQSCRATCH); \
		cop2ClampResultReg(rdA); \
		cop2EmitFlagUpdate(_XYZW_cop2, rdA); \
		cop2ApplyDestMaskACC(rdA); \
		endMacroOp_arm64(0x111); \
	}

COP2_MADDA_Q(MADDAq, cop2EmitAdd, MAdd)
COP2_MADDA_Q(MSUBAq, cop2EmitSub, MSub)

// MADDAi/MSUBAi
#define COP2_MADDA_I(name, emitOp, rangeOp) \
	void recCOP2_V##name() \
	{ \
		setupMacroOp_arm64(0x110); \
		if (cop2RangeChecked()) \
		{ \
			const a64::VRegister fs = cop2GetVF(_Fs_cop2); \
			armLd1rVU0(RQSCRATCH2.V4S(), &VU0.VI[REG_I]); \
			cop2RangeToACC(Cop2RangeOp::rangeOp, fs, RQSCRATCH2); \
			endMacroOp_arm64(0x110); \
			return; \
		} \
		const a64::VRegister fs = cop2ProductOperand(RQSCRATCH, cop2GetVF(_Fs_cop2)); \
		armLd1rVU0(RQSCRATCH2.V4S(), &VU0.VI[REG_I]); \
		const a64::VRegister ft = cop2ProductOperand(RQSCRATCH2, RQSCRATCH2); \
		cop2EmitMul(RQSCRATCH, fs, ft); \
		const a64::VRegister acc = cop2GetACC(); \
		const a64::VRegister rdA = (_XYZW_cop2 == 0xF) ? acc : RQSCRATCH; \
		emitOp(rdA, acc, RQSCRATCH); \
		cop2ClampResultReg(rdA); \
		cop2EmitFlagUpdate(_XYZW_cop2, rdA); \
		cop2ApplyDestMaskACC(rdA); \
		endMacroOp_arm64(0x110); \
	}

COP2_MADDA_I(MADDAi, cop2EmitAdd, MAdd)
COP2_MADDA_I(MSUBAi, cop2EmitSub, MSub)

// OPMULA: ACC.<dest> = fs.yzxw * ft.zxyI
void recCOP2_VOPMULA()
{
	setupMacroOp_arm64(0x110);
	const a64::VRegister fs = cop2GetVF(_Fs_cop2);
	const a64::VRegister ft = cop2GetVF(_Ft_cop2);
	if (cop2RangeChecked())
	{
		cop2RangeOpRotate(fs, ft);
		const Cop2RangeResult r = cop2EmitRangeFmac(Cop2RangeOp::Mul, RQSCRATCH, RQSCRATCH2,
			a64::VRegister(28, 128), a64::NoVReg, _XYZW_cop2, fs, ft);
		cop2EmitRangeFlagUpdate(_XYZW_cop2, r);
		cop2ApplyDestMaskACC(r.out);
		endMacroOp_arm64(0x110);
		return;
	}

	const a64::VRegister fsRot = a64::VRegister(28, 128);
	const a64::VRegister ftRot = RQSCRATCH2;
	cop2EmitOpRotate(fs, ft, fsRot, ftRot);
	cop2ProductOperand(fsRot, fsRot);
	cop2ProductOperand(ftRot, ftRot);

	cop2EmitMul(RQSCRATCH, fsRot, ftRot);
	cop2ClampResult();
	cop2EmitFlagUpdate(_XYZW_cop2, RQSCRATCH);

	cop2ApplyDestMaskACC(RQSCRATCH);
	endMacroOp_arm64(0x110);
}

// ========================================================================
//  Conversion ops: ITOF0/4/12/15, FTOI0/4/12/15
// ========================================================================

void recCOP2_VITOF0()
{
	cop2EmitConditionalSync(false, _vu0FinishMicro);
	if (_Ft_cop2 == 0) return;

	const a64::VRegister src = cop2GetVF(_Fs_cop2);
	const a64::VRegister rd = cop2ResultReg(_Ft_cop2, _XYZW_cop2);
	armAsm->Scvtf(rd.V4S(), src.V4S());
	cop2ApplyDestMaskExplicit(_Ft_cop2, _XYZW_cop2, rd);
}

void recCOP2_VITOF4()
{
	cop2EmitConditionalSync(false, _vu0FinishMicro);
	if (_Ft_cop2 == 0) return;

	const a64::VRegister src = cop2GetVF(_Fs_cop2);
	const a64::VRegister rd = cop2ResultReg(_Ft_cop2, _XYZW_cop2);
	armAsm->Scvtf(rd.V4S(), src.V4S(), 4);
	cop2ApplyDestMaskExplicit(_Ft_cop2, _XYZW_cop2, rd);
}

void recCOP2_VITOF12()
{
	cop2EmitConditionalSync(false, _vu0FinishMicro);
	if (_Ft_cop2 == 0) return;

	const a64::VRegister src = cop2GetVF(_Fs_cop2);
	const a64::VRegister rd = cop2ResultReg(_Ft_cop2, _XYZW_cop2);
	armAsm->Scvtf(rd.V4S(), src.V4S(), 12);
	cop2ApplyDestMaskExplicit(_Ft_cop2, _XYZW_cop2, rd);
}

void recCOP2_VITOF15()
{
	cop2EmitConditionalSync(false, _vu0FinishMicro);
	if (_Ft_cop2 == 0) return;

	const a64::VRegister src = cop2GetVF(_Fs_cop2);
	const a64::VRegister rd = cop2ResultReg(_Ft_cop2, _XYZW_cop2);
	armAsm->Scvtf(rd.V4S(), src.V4S(), 15);
	cop2ApplyDestMaskExplicit(_Ft_cop2, _XYZW_cop2, rd);
}

// Float→signed-int convert (Fcvtzs) with NaN saturation, for COP2 macro-mode
// VFTOIx. ARM64 NEON Fcvtzs returns 0 for a NaN input, but the PS2 — like
// mVU_FTOIx (microVU_Upper-arm64.inl) and the interpreter — saturates NaN to a
// sign-based INT_MAX/INT_MIN. Finite overflow and ±Inf already saturate
// correctly in Fcvtzs; only NaN lanes need the fixup. Source lanes are in
// RQSCRATCH and the converted+saturated result is left there; `fbits` is the
// fixed-point fraction (0/4/12/15). Uses RQSCRATCH2/RQSCRATCH3 as temps.
//
// The sign-based BIF here materializes the
// 0x7FFFFFFF constant with MVNI (NOT(0x80<<24)) instead of loading
// mVUglob.absclip, since the COP2 macro path does not set up the mVUglob base
// register.
static void cop2EmitFtoiSaturated(int fbits)
{
	// Build the saturation value and NaN mask from the source float BEFORE the
	// convert clobbers RQSCRATCH.
	armAsm->Sshr(RQSCRATCH2.V4S(), RQSCRATCH.V4S(), 31);    // 0xffffffff if sign set
	armAsm->Mvni(RQSCRATCH3.V4S(), 0x80, a64::LSL, 24);     // 0x7fffffff (INT_MAX) per lane
	armAsm->Eor(RQSCRATCH2.V16B(), RQSCRATCH2.V16B(), RQSCRATCH3.V16B()); // +NaN→0x7fffffff, -NaN→0x80000000
	armAsm->Fcmeq(RQSCRATCH3.V4S(), RQSCRATCH.V4S(), RQSCRATCH.V4S());    // 0xffffffff where NOT NaN

	if (fbits)
		armAsm->Fcvtzs(RQSCRATCH.V4S(), RQSCRATCH.V4S(), fbits);
	else
		armAsm->Fcvtzs(RQSCRATCH.V4S(), RQSCRATCH.V4S());

	// NaN lanes (notNan==0): replace Fcvtzs's 0 with the saturation value.
	// BIF: dst bit <- src bit where mask bit is 0.
	armAsm->Bif(RQSCRATCH.V16B(), RQSCRATCH2.V16B(), RQSCRATCH3.V16B());
}

void recCOP2_VFTOI0()
{
	cop2EmitConditionalSync(false, _vu0FinishMicro);
	if (_Ft_cop2 == 0) return;

	cop2LoadVFViaCache(RQSCRATCH, _Fs_cop2);
	cop2EmitFtoiSaturated(0);
	cop2ApplyDestMask(_Ft_cop2);
}

void recCOP2_VFTOI4()
{
	cop2EmitConditionalSync(false, _vu0FinishMicro);
	if (_Ft_cop2 == 0) return;

	cop2LoadVFViaCache(RQSCRATCH, _Fs_cop2);
	cop2EmitFtoiSaturated(4);
	cop2ApplyDestMask(_Ft_cop2);
}

void recCOP2_VFTOI12()
{
	cop2EmitConditionalSync(false, _vu0FinishMicro);
	if (_Ft_cop2 == 0) return;

	cop2LoadVFViaCache(RQSCRATCH, _Fs_cop2);
	cop2EmitFtoiSaturated(12);
	cop2ApplyDestMask(_Ft_cop2);
}

void recCOP2_VFTOI15()
{
	cop2EmitConditionalSync(false, _vu0FinishMicro);
	if (_Ft_cop2 == 0) return;

	cop2LoadVFViaCache(RQSCRATCH, _Fs_cop2);
	cop2EmitFtoiSaturated(15);
	cop2ApplyDestMask(_Ft_cop2);
}

// ========================================================================
//  Division ops: VDIV, VSQRT, VRSQRT
// ========================================================================
// These are scalar operations on single VF lanes, writing to the Q register.
// In macro mode, the result is immediately available (no pipeline delay).
// After computing Q, sync: copy to VI[REG_Q] and update D/I status flags.
// Complex edge cases (div-by-zero, negative sqrt) are handled with branches.

// Emit SYNCFDIV: copy VU0.q to VU0.VI[REG_Q] and fold the DIV-unit D/I
// results (VU0.statusflag bits 4-5) into the status chain.
//
// The D/I update goes through the DENORMALIZED scratch: denormalize VI,
// RMW, normalize, every time. It clears current I/D only and sets current and
// sticky together, so a clean divide clears the current pair and the stickies
// only grow, as on the console and in the interpreter's SYNCFDIV. Pinned by
// EeVu0Cop2MacroLazyStatus.DivStickyAccumulatesAcrossDivs.
static void cop2EmitSyncFDiv()
{
	// Copy q to VI[REG_Q]
	armAsm->Ldr(RWSCRATCH, armVU0Mem(&VU0.q));
	armAsm->Str(RWSCRATCH, armVU0Mem(&VU0.VI[REG_Q]));

	// Seed the scratch from VI (leaves the value in RWSCRATCH). The flag run
	// was written to VI before this op (cop2FlagRunClosesBefore).
	cop2EmitDenormalizeStatusFlag();

	// scratch = (scratch & ~0xc0000) | (DI << 14) | (DI << 20)
	// DI = statusflag & 0x30 (norm-position current D/I): <<14 lands the
	// current bits at denorm 18-19, <<20 the sticky at denorm 24-25.
	armAsm->And(RWSCRATCH, RWSCRATCH, ~0xc0000u);
	armAsm->Ldr(a64::w1, armVU0Mem(&VU0.statusflag));
	armAsm->And(a64::w1, a64::w1, 0x30);
	armAsm->Orr(RWSCRATCH, RWSCRATCH, a64::Operand(a64::w1, a64::LSL, 14));
	armAsm->Orr(RWSCRATCH, RWSCRATCH, a64::Operand(a64::w1, a64::LSL, 20));
	armAsm->Str(RWSCRATCH, armCpuRegMem(&_cpuRegistersPack.cop2Rec.denormStatusFlag));
	s_cop2DenormInScratch = true;

	// Write VI back (consumes RWSCRATCH via the token, so no reload).
	cop2EmitNormalizeStatusFlag();
}

/*	The div unit has no denormal encoding: an operand whose exponent field is
	zero is a zero, and a quotient below 2^-126 is a signed zero (eeDivide,
	FPU.cpp). FPCR.FZ does all of that in hardware, so the tests below read the
	exponent field rather than comparing against 0.0 -- the same answer whether
	or not FZ is set -- and the value flush is emitted only when the FPCR the
	pipe runs under clears it. For COP2 macro that is FPUFPCR, and a change to
	it clears the execution caches.
*/
static constexpr u32 kEeExpMask = 0x7F800000;

static bool cop2NeedsSoftwareFlush()
{
	return !EmuConfig.Cpu.FPUFPCR.GetDenormalsAreZero();
}

/*	vuClampMode 4 reads the divide unit's own arithmetic -- a digit recurrence
	with no rounding step -- instead of the host's Fdiv and Fsqrt, out of line
	through s_cop2ModelStubs, on the arm each op takes once it has answered
	the zero divisor for itself.

	Two things stop below it: the ±FLT_MAX clamp, the model's range running a
	binade higher to 0x7FFFFFFF, and the denormal fixups, which it does
	itself. */
static bool cop2ExactDivUnit()
{
	return CHECK_VU_EXACT(0);
}

/*	From vuClampMode 3 the FMACs write words in exponent 255
	(cop2RangeChecked), and the host's Fdiv and Fsqrt read those as infinities
	and NaNs. The clamp after them turns a NaN into +FLT_MAX whatever its sign,
	and an infinity in the divisor gives zero: 1/sqrt(2^128) comes out 0 where
	the unit gives 2^-64. So at mode 3, after the host path has stored Q, an
	operand whose exponent field is 255 sends the op to the cold arena, which
	stores the model's word over it, as mode 4 does for every operand. Every
	other operand keeps the host's Q, as at the modes below. The zero-divisor
	arm answers for itself and is not checked.

	`b` is null for VSQRT, whose one operand goes in `a`. Uses w1-w3. */
static void cop2EmitDivUnitRangeCheck(int stub, const u32* a, const u32* b)
{
	// A word shifted left by one is at or above 0xFF000000 when its exponent
	// field is 255, whatever its sign.
	armAsm->Ldr(a64::w1, armVU0Mem(a));
	armAsm->Mov(a64::w3, 0xFF000000u);
	armAsm->Cmp(a64::w3, a64::Operand(a64::w1, a64::LSL, 1));
	if (b)
	{
		armAsm->Ldr(a64::w2, armVU0Mem(b));
		armAsm->Lsl(a64::w2, a64::w2, 1);
		armAsm->Ccmp(a64::w3, a64::w2, a64::ZFlag, a64::hi);
	}
	recEmitColdIslandBranch(a64::ls, [stub, a, b]() {
		armAsm->Ldr(RWARG1, armVU0Mem(a));
		if (b)
			armAsm->Ldr(RWARG2, armVU0Mem(b));
		armEmitCall(s_cop2ModelStubs[stub]);
		armAsm->Str(RWARG1, armVU0Mem(&VU0.q));
	});
}

// VDIV: Q = VF[fs].fsf / VF[ft].ftf
void recCOP2_VDIV()
{
	cop2EmitConditionalSync(false, _vu0FinishMicro);

	const int fsf = _Fsf_cop2;
	const int ftf = _Ftf_cop2;

	// Clear D/I flags
	armAsm->Ldr(RWSCRATCH, armVU0Mem(&VU0.statusflag));
	armAsm->Mov(RWARG1, 0x30); armAsm->Bic(RWSCRATCH, RWSCRATCH, RWARG1); // clear D/I bits
	armAsm->Str(RWSCRATCH, armVU0Mem(&VU0.statusflag));

	// Load fs scalar and ft scalar. Only the host divide reads them -- the
	// model takes its operands as words, and the zero arm builds its own.
	if (!cop2ExactDivUnit())
	{
		armAsm->Ldr(RSSCRATCH, armVU0Mem(&VU0.VF[_Fs_cop2].UL[fsf]));  // s30 = fs[fsf]
		armAsm->Ldr(RSSCRATCH2, armVU0Mem(&VU0.VF[_Ft_cop2].UL[ftf])); // s31 = ft[ftf]
	}

	// Check ft == 0. A second load rather than an Fmov out of s31: this feeds a
	// branch, and the FP-to-GPR move would sit on its critical path.
	a64::Label ftNonZero, done;
	armAsm->Ldr(a64::w2, armVU0Mem(&VU0.VF[_Ft_cop2].UL[ftf]));
	armAsm->Tst(a64::w2, kEeExpMask);
	armAsm->B(a64::ne, &ftNonZero);

	// ft == 0: set D/I flags, Q saturates with the xor of the operand signs
	{
		armAsm->Ldr(a64::w1, armVU0Mem(&VU0.VF[_Fs_cop2].UL[fsf]));

		// The console word goes out only at vuClampMode 4. Mode 3's FMACs could
		// read it, but 0 * 0x7FFFFFFF takes the exact path where 0 * FLT_MAX
		// stays on the host's, and Katamari Damacy does that about 333 times a
		// field for the same zero. Written before the flag temps claim w1 and
		// w2; RWSCRATCH is free until the statusflag load past the Csel.
		armAsm->Eor(a64::w3, a64::w1, a64::w2);
		armAsm->And(a64::w3, a64::w3, 0x80000000);
		if (cop2ExactDivUnit())
		{
			armAsm->Orr(a64::w3, a64::w3, 0x7FFFFFFF);
		}
		else
		{
			armAsm->Mov(RWSCRATCH, 0x7F7FFFFFu);
			armAsm->Orr(a64::w3, a64::w3, RWSCRATCH);
		}
		armAsm->Str(a64::w3, armVU0Mem(&VU0.q));

		// 0/0 is invalid (D flag = 0x10), else divide-by-zero (I flag = 0x20).
		// The Movs between the test and the select do not write the flags.
		armAsm->Tst(a64::w1, kEeExpMask);
		armAsm->Mov(a64::w1, 0x10);
		armAsm->Mov(a64::w2, 0x20);
		armAsm->Csel(a64::w1, a64::w1, a64::w2, a64::eq);

		armAsm->Ldr(RWSCRATCH, armVU0Mem(&VU0.statusflag));
		armAsm->Orr(RWSCRATCH, RWSCRATCH, a64::w1);
		armAsm->Str(RWSCRATCH, armVU0Mem(&VU0.statusflag));
	}
	armAsm->B(&done);

	// ft != 0: Q = fs / ft, then clamp
	armAsm->Bind(&ftNonZero);
	if (cop2ExactDivUnit())
	{
		armAsm->Ldr(RWARG1, armVU0Mem(&VU0.VF[_Fs_cop2].UL[fsf]));
		armAsm->Ldr(RWARG2, armVU0Mem(&VU0.VF[_Ft_cop2].UL[ftf]));
		armEmitCall(s_cop2ModelStubs[kCop2ModelStubDivide]);
		armAsm->Str(RWARG1, armVU0Mem(&VU0.q));
	}
	else
	{
		armAsm->Fdiv(RSSCRATCH, RSSCRATCH, RSSCRATCH2);
		// Clamp result against ±FLT_MAX held in callee-saved s8/s9.
		armAsm->Fminnm(RSSCRATCH, RSSCRATCH, a64::s8);
		armAsm->Fmaxnm(RSSCRATCH, RSSCRATCH, a64::s9);

		if (cop2NeedsSoftwareFlush())
		{
			// A denormal dividend and a quotient below 2^-126 both leave a
			// signed zero, which the host quotient already carries, so one word
			// serves both selects. Neither implies the other.
			armAsm->Ldr(a64::w1, armVU0Mem(&VU0.VF[_Fs_cop2].UL[fsf]));
			armAsm->Fmov(a64::w3, RSSCRATCH);
			armAsm->Eor(RWSCRATCH, a64::w1, a64::w2);
			armAsm->And(RWSCRATCH, RWSCRATCH, 0x80000000);
			armAsm->Tst(a64::w1, kEeExpMask);
			armAsm->Csel(a64::w3, RWSCRATCH, a64::w3, a64::eq);
			armAsm->Tst(a64::w3, kEeExpMask);
			armAsm->Csel(a64::w3, RWSCRATCH, a64::w3, a64::eq);
			armAsm->Str(a64::w3, armVU0Mem(&VU0.q));
		}
		else
		{
			armAsm->Str(RSSCRATCH, armVU0Mem(&VU0.q));
		}

		if (cop2RangeChecked())
		{
			cop2EmitDivUnitRangeCheck(kCop2ModelStubDivide, &VU0.VF[_Fs_cop2].UL[fsf],
				&VU0.VF[_Ft_cop2].UL[ftf]);
		}
	}

	armAsm->Bind(&done);
	cop2EmitSyncFDiv();
}

// VSQRT: Q = sqrt(|VF[ft].ftf|)
void recCOP2_VSQRT()
{
	cop2EmitConditionalSync(false, _vu0FinishMicro);

	const int ftf = _Ftf_cop2;

	// Clear D/I, then take I from the sign bit: a compare against zero misses
	// -0 and reads an unordered result as negative.
	armAsm->Ldr(RWSCRATCH, armVU0Mem(&VU0.statusflag));
	armAsm->Mov(RWARG1, 0x30); armAsm->Bic(RWSCRATCH, RWSCRATCH, RWARG1); // clear D/I bits
	armAsm->Ldr(a64::w1, armVU0Mem(&VU0.VF[_Ft_cop2].UL[ftf]));
	a64::Label ftPositive;
	armAsm->Tbz(a64::w1, 31, &ftPositive);
	armAsm->Orr(RWSCRATCH, RWSCRATCH, 0x10);
	armAsm->Bind(&ftPositive);
	armAsm->Str(RWSCRATCH, armVU0Mem(&VU0.statusflag));

	if (cop2ExactDivUnit())
	{
		// eeSqrtBits never reads the sign bit, so the |ft| the host path needs
		// has no counterpart here.
		armAsm->Ldr(RWARG1, armVU0Mem(&VU0.VF[_Ft_cop2].UL[ftf]));
		armEmitCall(s_cop2ModelStubs[kCop2ModelStubSqrtBits]);
		armAsm->Str(RWARG1, armVU0Mem(&VU0.q));
	}
	else
	{
		// Load ft scalar
		armAsm->Ldr(RSSCRATCH, armVU0Mem(&VU0.VF[_Ft_cop2].UL[ftf]));

		// Q = sqrt(|ft|)
		armAsm->Fabs(RSSCRATCH, RSSCRATCH);
		armAsm->Fsqrt(RSSCRATCH, RSSCRATCH);

		// Clamp against ±FLT_MAX held in callee-saved s8/s9.
		armAsm->Fminnm(RSSCRATCH, RSSCRATCH, a64::s8);
		armAsm->Fmaxnm(RSSCRATCH, RSSCRATCH, a64::s9);

		if (cop2NeedsSoftwareFlush())
		{
			// eeSqrtBits returns a bare +0 for a zero exponent field, dropping
			// the operand's sign with it. Only the operand needs the test: the
			// root of the smallest normal is 2^-63, so no in-range radicand can
			// land the result in the denormal band.
			armAsm->Fmov(a64::w2, RSSCRATCH);
			armAsm->Tst(a64::w1, kEeExpMask);
			armAsm->Csel(a64::w2, a64::wzr, a64::w2, a64::eq);
			armAsm->Str(a64::w2, armVU0Mem(&VU0.q));
		}
		else
		{
			armAsm->Str(RSSCRATCH, armVU0Mem(&VU0.q));
		}

		if (cop2RangeChecked())
			cop2EmitDivUnitRangeCheck(kCop2ModelStubSqrtBits, &VU0.VF[_Ft_cop2].UL[ftf], nullptr);
	}

	cop2EmitSyncFDiv();
}

// VRSQRT: Q = VF[fs].fsf / sqrt(|VF[ft].ftf|)
void recCOP2_VRSQRT()
{
	cop2EmitConditionalSync(false, _vu0FinishMicro);

	const int fsf = _Fsf_cop2;
	const int ftf = _Ftf_cop2;

	// Clear D/I, then take I from the divisor's sign bit, before the zero test
	// below and independently of it. See _vuRSQRT.
	armAsm->Ldr(RWSCRATCH, armVU0Mem(&VU0.statusflag));
	armAsm->Mov(RWARG1, 0x30); armAsm->Bic(RWSCRATCH, RWSCRATCH, RWARG1); // clear D/I bits
	armAsm->Ldr(a64::w1, armVU0Mem(&VU0.VF[_Ft_cop2].UL[ftf]));
	a64::Label ftPositive;
	armAsm->Tbz(a64::w1, 31, &ftPositive);
	armAsm->Orr(RWSCRATCH, RWSCRATCH, 0x10);
	armAsm->Bind(&ftPositive);
	armAsm->Str(RWSCRATCH, armVU0Mem(&VU0.statusflag));

	// Load ft and fs scalars, for the host path alone -- as in VDIV.
	if (!cop2ExactDivUnit())
	{
		armAsm->Ldr(RSSCRATCH2, armVU0Mem(&VU0.VF[_Ft_cop2].UL[ftf])); // s31 = ft[ftf]
		armAsm->Ldr(RSSCRATCH, armVU0Mem(&VU0.VF[_Fs_cop2].UL[fsf]));  // s30 = fs[fsf]
	}

	// Check ft == 0 → div-by-zero. w1 still holds the divisor's word from the
	// sign test above, so the exponent field is already to hand.
	a64::Label ftNonZero, done;
	armAsm->Tst(a64::w1, kEeExpMask);
	armAsm->B(a64::ne, &ftNonZero);

	// ft == 0: 0/0 is invalid, x/0 is a divide by zero, exclusively. Q
	// saturates either way, signed by the dividend -- no xor, unlike VDIV.
	{
		armAsm->Ldr(a64::w1, armVU0Mem(&VU0.VF[_Fs_cop2].UL[fsf]));
		armAsm->And(a64::w2, a64::w1, 0x80000000);
		// w3, not RWSCRATCH: the status word is live across this.
		if (cop2ExactDivUnit())
		{
			armAsm->Orr(a64::w2, a64::w2, 0x7FFFFFFF);
		}
		else
		{
			armAsm->Mov(a64::w3, 0x7F7FFFFFu);
			armAsm->Orr(a64::w2, a64::w2, a64::w3);
		}

		armAsm->Tst(a64::w1, kEeExpMask);
		armAsm->Mov(a64::w1, 0x10);
		armAsm->Mov(a64::w3, 0x20);
		armAsm->Csel(a64::w1, a64::w1, a64::w3, a64::eq);
		armAsm->Orr(RWSCRATCH, RWSCRATCH, a64::w1);

		armAsm->Str(RWSCRATCH, armVU0Mem(&VU0.statusflag));
		armAsm->Str(a64::w2, armVU0Mem(&VU0.q));
	}
	armAsm->B(&done);

	// ft != 0: normal path
	armAsm->Bind(&ftNonZero);
	if (cop2ExactDivUnit())
	{
		// One call rather than two: the root is an ordinary single with nowhere
		// to live across a second, and RecipSqrt is the pair.
		armAsm->Ldr(RWARG1, armVU0Mem(&VU0.VF[_Fs_cop2].UL[fsf]));
		armAsm->Ldr(RWARG2, armVU0Mem(&VU0.VF[_Ft_cop2].UL[ftf]));
		armEmitCall(s_cop2ModelStubs[kCop2ModelStubRecipSqrt]);
		armAsm->Str(RWARG1, armVU0Mem(&VU0.q));
	}
	else
	{
		// Q = fs / sqrt(|ft|)
		armAsm->Fabs(RSSCRATCH2, RSSCRATCH2);
		armAsm->Fsqrt(RSSCRATCH2, RSSCRATCH2);
		armAsm->Fdiv(RSSCRATCH, RSSCRATCH, RSSCRATCH2);

		// Clamp against ±FLT_MAX held in callee-saved s8/s9.
		armAsm->Fminnm(RSSCRATCH, RSSCRATCH, a64::s8);
		armAsm->Fmaxnm(RSSCRATCH, RSSCRATCH, a64::s9);

		if (cop2NeedsSoftwareFlush())
		{
			// As VDIV, with the sign taken from the dividend alone: the divisor
			// is a root, and the model's eeSqrtBits leaves it non-negative.
			armAsm->Ldr(a64::w1, armVU0Mem(&VU0.VF[_Fs_cop2].UL[fsf]));
			armAsm->Fmov(a64::w3, RSSCRATCH);
			armAsm->And(RWSCRATCH, a64::w1, 0x80000000);
			armAsm->Tst(a64::w1, kEeExpMask);
			armAsm->Csel(a64::w3, RWSCRATCH, a64::w3, a64::eq);
			armAsm->Tst(a64::w3, kEeExpMask);
			armAsm->Csel(a64::w3, RWSCRATCH, a64::w3, a64::eq);
			armAsm->Str(a64::w3, armVU0Mem(&VU0.q));
		}
		else
		{
			armAsm->Str(RSSCRATCH, armVU0Mem(&VU0.q));
		}

		if (cop2RangeChecked())
		{
			cop2EmitDivUnitRangeCheck(kCop2ModelStubRecipSqrt, &VU0.VF[_Fs_cop2].UL[fsf],
				&VU0.VF[_Ft_cop2].UL[ftf]);
		}
	}

	armAsm->Bind(&done);
	cop2EmitSyncFDiv();
}

// ========================================================================
//  CLIP: 6-plane frustum clip test
// ========================================================================
// Compares VF[fs].xyz against ±|VF[ft].w| using signed integer comparison.
// Result: 6 bits shifted into clipflag history (24-bit rolling window).
// Bit layout per test: bit0=+x, bit1=-x, bit2=+y, bit3=-y, bit4=+z, bit5=-z

void recCOP2_VCLIP()
{
	cop2EmitConditionalSync(false, _vu0FinishMicro);

	// Load ft.w as integer, compute |ft.w| with denormal handling
	// If denormal (exponent == 0), use 0x007fffff instead
	armAsm->Ldr(RWSCRATCH, armVU0Mem(&VU0.VF[_Ft_cop2].UL[3])); // w lane

	// value = (raw & 0x7f800000) ? (raw & 0x7fffffff) : 0x007fffff
	armAsm->Mov(a64::w1, RWSCRATCH);
	armAsm->And(a64::w2, a64::w1, 0x7F800000); // exponent field
	armAsm->And(a64::w1, a64::w1, 0x7FFFFFFF); // |raw| = clear sign
	armAsm->Mov(a64::w3, 0x007FFFFF);           // denormal replacement
	armAsm->Cmp(a64::w2, 0);
	armAsm->Csel(a64::w1, a64::w1, a64::w3, a64::ne); // w1 = clip value

	// Shift clipflag left by 6. Accumulates in w9 across the NEON stretch
	// below (w9 is reserved scratch; w4 is allocatable and may be live in
	// the surrounding EE block).
	armAsm->Ldr(a64::w9, armVU0Mem(&VU0.clipflag));
	armAsm->Lsl(a64::w9, a64::w9, 6);

	// Load fs = [x,y,z,w] as integers for the lane comparisons.
	armAsm->Ldr(RQSCRATCH, armVU0Mem(&VU0.VF[_Fs_cop2])); // q30 = [x,y,z,w]

	// Vectorized signed-integer clip test (matches the interp's
	// (s32)(fs.lane ^ {0,0x80000000}) > value exactly — Cmgt is SCMGT). The
	// scalar 6× UMOV/CMP/CSET loop collapses to two NEON compares plus a
	// weighted horizontal add.
	//   pos = (s32)fs           > value   → +x,+y,+z lanes
	//   neg = (s32)(fs^signbit) > value   → -x,-y,-z lanes
	armAsm->Dup(RQSCRATCH3.V4S(), a64::w1);                 // q29 = [value × 4]
	armAsm->Movi(RQSCRATCH2.V4S(), 0x80, a64::LSL, 24);    // q31 = [0x80000000 × 4]
	armAsm->Eor(RQSCRATCH2.V16B(), RQSCRATCH.V16B(), RQSCRATCH2.V16B()); // q31 = fs ^ sign
	a64::VRegister posMask = a64::VRegister(28, 128);
	armAsm->Cmgt(posMask.V4S(), RQSCRATCH.V4S(), RQSCRATCH3.V4S());      // pos mask
	armAsm->Cmgt(RQSCRATCH2.V4S(), RQSCRATCH2.V4S(), RQSCRATCH3.V4S());  // neg mask

	// Weight each comparison by its clip bit and fold to a 6-bit field. A Cmgt
	// leaves its lane all ones or all zero, so the low halfword of each carries
	// the answer whole: UZP1 on the halfword view packs all eight comparisons
	// into one register and one weight apiece moves each to its bit.
	a64::VRegister weight = a64::VRegister(27, 128);
	armAsm->Ldr(weight, armCpuRegMem(&_cpuRegistersPack.cop2Rec.clipWeights));
	armAsm->Uzp1(posMask.V8H(), posMask.V8H(), RQSCRATCH2.V8H()); // +xyzw then -xyzw
	armAsm->And(posMask.V16B(), posMask.V16B(), weight.V16B());
	armAsm->Addv(posMask.H(), posMask.V8H());               // sum lanes → scalar
	armAsm->Umov(a64::w2, posMask.V8H(), 0);                // 6-bit clip field

	// Merge into clipflag and mask to 24 bits
	armAsm->Orr(a64::w9, a64::w9, a64::w2);
	armAsm->And(a64::w9, a64::w9, 0xFFFFFF);

	// Store clipflag and sync to VI[REG_CLIP_FLAG]
	armAsm->Str(a64::w9, armVU0Mem(&VU0.clipflag));
	armAsm->Str(a64::w9, armVU0Mem(&VU0.VI[REG_CLIP_FLAG]));

	// Broadcast the new clipflag into all 4 lanes of micro_clipflags. A
	// subsequent VU0 microprogram loads its clip-flag instances directly from
	// the VURegs::micro_clipflags field in the mVU Execute prologue — without
	// this they would be stale (pre-VCLIP). RQSCRATCH is free here (its earlier
	// fs load is consumed).
	armAsm->Dup(RQSCRATCH.V4S(), a64::w9);
	armAsm->Str(RQSCRATCH, armVU0Mem(&VU0.micro_clipflags));
}

} // namespace OpcodeImpl
} // namespace Dynarec
} // namespace R5900

// ========================================================================
//  cop2flags — determines which control flags a COP2 instruction writes.
//  Used by the analysis pass (iR5900Analysis.cpp) for flag optimization.
//  Returns: 0=none, 1=status, 2=MAC, 3=both, 4=clip
//  Architecture-independent — identical to x86 version.
// ========================================================================

int cop2flags(u32 code)
{
	if (code >> 26 != 022)
		return 0; // not COP2
	if ((code >> 25 & 1) == 0)
		return 0; // a branch or transfer instruction

	switch (code >> 2 & 15)
	{
		case 15:
			switch (code >> 6 & 0x1f)
			{
				case 4: // ITOF*
				case 5: // FTOI*
				case 12: // MOVE MR32
				case 13: // LQI SQI LQD SQD
				case 15: // MTIR MFIR ILWR ISWR
				case 16: // RNEXT RGET RINIT RXOR
					return 0;
				case 7: // MULAq, ABS, MULAi, CLIP
					if ((code & 3) == 1) // ABS
						return 0;
					if ((code & 3) == 3) // CLIP
						return 4;
					return 3;
				case 11: // SUBA, MSUBA, OPMULA, NOP
					if ((code & 3) == 3) // NOP
						return 0;
					return 3;
				case 14: // DIV, SQRT, RSQRT, WAITQ
					if ((code & 3) == 3) // WAITQ
						return 0;
					return 1;
				default:
					break;
			}
			break;
		case 4: // MAXbc
		case 5: // MINbc
		case 12: // IADD, ISUB, IADDI
		case 13: // IAND, IOR
		case 14: // VCALLMS, VCALLMSR
			return 0;
		case 7:
			if ((code & 1) == 1) // MAXi, MINIi
				return 0;
			return 3;
		case 10:
			if ((code & 3) == 3) // MAX
				return 0;
			return 3;
		case 11:
			if ((code & 3) == 3) // MINI
				return 0;
			return 3;
		default:
			break;
	}
	return 3;
}

// ========================================================================
//  EP-2b classifier: which ops preserve the VF residency cache
// ========================================================================
// recompileNextInstruction flushes the cache for any op this returns false
// for — the safe default for every emitter that doesn't know about the
// cache. TRUE only for the hand-rolled COP2 macro ops above, whose VF/ACC
// traffic goes through cop2GetVF/cop2ApplyDestMask* (plus the VI-only and
// no-op members of the same dispatch group). Deliberately FALSE: the
// transfers (QMFC2/QMTC2/CFC2/CTC2 — raw VF access / micro kick), BC2
// branches, VCALLMS/VCALLMSR, the mVU-reuse wrappers (LQI/SQI/LQD/SQD/
// MTIR/MFIR/ILWR/ISWR/R* — VF via microVU0.regAlloc), the DIV family and
// VCLIP (raw scalar lane reads), and every unknown-op hole. Table layout:
// recCOP2t / recCOP2SPECIAL1t / recCOP2SPECIAL2t (iR5900Misc-arm64.cpp).
bool cop2OpPreservesVfCache(u32 code)
{
	if ((code >> 26) != 022)
		return false;
	if (!((code >> 21) & 0x10))
		return false; // QMFC2/CFC2/QMTC2/CTC2/BC2/holes

	const u32 funct = code & 0x3F;
	if (funct < 0x3C)
	{
		// SPECIAL1: 0x00-0x2F = FMAC arithmetic incl. VOPMSUB (all
		// cache-aware); 0x30-0x35 = VI-only ALU (no VF traffic) minus the
		// 0x33 hole; 0x38/0x39 = VCALLMS/VCALLMSR (run micro).
		if (funct <= 0x2F)
			return true;
		switch (funct)
		{
			case 0x30: case 0x31: case 0x32: case 0x34: case 0x35:
				return true;
			default:
				return false;
		}
	}

	// SPECIAL2: 0x00-0x33 = A-family FMACs, ITOF/FTOI, VABS, VMULA*,
	// VOPMULA, VNOP, VMOVE, VMR32 — cache-aware — except VCLIP (0x1F, raw
	// lane reads) and the 0x2B/0x32/0x33 holes. Everything above 0x33 is
	// mVU-reuse, DIV-family, or holes.
	const u32 idx = (code & 0x3) | ((code >> 4) & 0x7C);
	if (idx <= 0x33)
		return idx != 0x1F && idx != 0x2B && idx != 0x32 && idx != 0x33;
	return false;
}
