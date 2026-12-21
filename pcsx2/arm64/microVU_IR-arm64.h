// SPDX-FileCopyrightText: 2026 yaps2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "microVU_Divtrace.h"

//#define MVURALOG(...) fprintf(stderr, __VA_ARGS__)
#define MVURALOG(...)

//------------------------------------------------------------------
// ARM64 NEON/GPR Register Maps
//------------------------------------------------------------------

struct microMapNEON
{
	int  VFreg;    // VF Reg Number Stored (-1=Temp, 0=VF0, 1-31=VF, 32=ACC, 33=I reg)
	int  xyzw;     // xyzw to write back (0 = clean/fully cached, nonzero = dirty partial)
	int  count;    // LRU counter
	bool isNeeded; // Locked for current instruction
	bool isZero;   // Loaded from VF0, no clamping needed
	bool natural;  // Single-lane write held in its own lane, not rotated to lane 0
};

struct microMapGPR
{
	int  VIreg;     // VI reg number (-1=unused, 0-15=VI regs)
	int  count;     // LRU counter
	bool isNeeded;  // Locked for current instruction
	bool dirty;     // Modified, needs writeback
	bool isZeroExtended; // 16-bit value zero-extended to 32-bit
	bool usable;    // Available for allocation (not reserved)
};

//------------------------------------------------------------------
// ARM64 Register Pools
//------------------------------------------------------------------

// NEON allocatable: Q0-Q27 less Q25/Q26 (26 registers). Q25/Q26 carry the
// clamp bounds, Q28=PQ, Q29-Q31=scratch.
static const int neonAllocTotal = 28;

// GPR allocatable for VI: x14-x15 (2) + x26-x28 (3) = 5.
// x0-x7=args/scratch, x8=RXSCRATCH, x9-x13=scratch, x16-x17=vixl,
// x18=platform, x19=gprVUState, x20-x23=gprF0-F3, x24=gprMVUFlag,
// x25=gprMVUglob, x29=gprVUMem in micro mode (also the EE JIT's REEPIN_V0
// $v0 pin — must stay out of this pool: COP2 macro-mode runs mVU emitters
// inside EE blocks where x29 holds a live guest value; micro-mode is covered
// by the dispatcher's x29/x30 Stp/Ldp), x30=lr, sp=stack.
static const int gprAllocCount = 32; // Total GPR IDs (unusable ones are marked in the map)

// Fold count for vu_merge_fold_tests, so a test cannot pass on a build
// where the reversal never fires.
#ifdef PCSX2_RECOMPILER_TESTS
inline u32 g_mvuMergeFoldCount = 0;
#endif

//------------------------------------------------------------------
// ARM64 microRegAlloc
//------------------------------------------------------------------

class microRegAlloc
{
public:
	// How many clone-write copies in a row the fold can reach back over. Four
	// is one more than the widest operand list any FMAC body clamps.
	static constexpr int kCloneRunMax = 4;

protected:
	std::array<microMapNEON, neonAllocTotal> neonMap;
	std::array<microMapGPR, gprAllocCount>   gprMap;

	int counter;
	int neonWatermark; // see getNeonWatermark()
	int index; // VU0 or VU1

	// The run of clone-write copies allocReg emitted at the end of the buffer,
	// while they are still its final words: dst holds nothing but a copy of
	// src, so an emitter that reads dst and writes dst can read src instead and
	// the copy goes away. takeCloneSource() is the consumer; see
	// mVUclampOperands.
	//
	// A body that clamps two operands makes two of these back to back, so the
	// run is a stack: only the last is foldable, and folding it rewinds to the
	// end of the one below, which is then foldable in turn. Anything else
	// emitted in between ends the run, because rewinding over it would take
	// that instruction with it.
	struct CloneNote
	{
		int dst;
		int src;
		ptrdiff_t end;
	};
	CloneNote clones[kCloneRunMax];
	int cloneCount = 0;

	// The VI twin: allocGPR's clone-write copy of a cached VI, while it is still
	// the last instruction emitted. takeGPRCloneSource() consumes it (see the VI
	// arithmetic in microVU_Lower-arm64.inl). One deep, because no VI op makes two.
	CloneNote gprClone = {-1, -1, -1};

	VURegs& regs() const { return ::vuRegs[index]; }

	// Load I register (immediate) into NEON reg
	__ri void loadIreg(const a64::VRegister& reg, int xyzw)
	{
		// If REG_I is cached in a VI GPR slot, transfer via GPR→NEON to
		// pick up any pending writes that haven't been flushed. Matches
		// x86 loadIreg.
		for (int i = 0; i < gprAllocCount; i++)
		{
			if (gprMap[i].usable && gprMap[i].VIreg == REG_I)
			{
				// MOV into lane 0, zero upper 96 bits (equivalent to
				// x86 xMOVDZX — 32-bit reg into xmm with zero-extension).
				armAsm->Fmov(a64::SRegister(reg.GetCode()), armWRegister(i));
				if (!_XYZWss(xyzw))
					armAsm->Dup(reg.V4S(), reg.V4S(), 0);
				return;
			}
		}

		armAsm->Ldr(a64::VRegister(reg.GetCode(), 32),
			mVUstateMem(offsetof(VURegs, VI) + REG_I * sizeof(REG_VI)));
		if (!_XYZWss(xyzw))
			armAsm->Dup(reg.V4S(), reg.V4S(), 0); // Broadcast to all lanes
	}

	// NEON pool gate: q25/q26 hold the clamp bounds in either mode — micro
	// mode's own qmmClampMax/qmmClampMin, macro mode the EE's SL-13
	// broadcasts, which are the same two values.
	__ri bool neonUsable(int i) const
	{
		return (i != 25 && i != 26);
	}

	// Find least-recently-used NEON reg (recursive, for eviction)
	int findFreeNeonRec(int startIdx)
	{
		for (int i = startIdx; i < neonAllocTotal; i++)
		{
			if (!neonUsable(i))
				continue;
			if (!neonMap[i].isNeeded)
			{
				int x = findFreeNeonRec(i + 1);
				if (x == -1)
					return i;
				return (neonMap[i].count < neonMap[x].count) ? i : x;
			}
		}
		return -1;
	}

	int findFreeNeon(int vfreg)
	{
		// Prefer unoccupied temp regs
		for (int i = 0; i < neonAllocTotal; i++)
		{
			if (!neonUsable(i))
				continue;
			if (!neonMap[i].isNeeded && neonMap[i].VFreg < 0)
			{
				neonWatermark = std::max(neonWatermark, i + 1);
				return i;
			}
		}
		// Evict LRU
		int x = findFreeNeonRec(0);
		pxAssertMsg(x >= 0, "microVU NEON register allocation failure!");
		neonWatermark = std::max(neonWatermark, x + 1);
		return x;
	}

	int findFreeGPRRec(int startIdx)
	{
		for (int i = startIdx; i < gprAllocCount; i++)
		{
			if (gprMap[i].usable && !gprMap[i].isNeeded)
			{
				int x = findFreeGPRRec(i + 1);
				if (x == -1)
					return i;
				return (gprMap[i].count < gprMap[x].count) ? i : x;
			}
		}
		return -1;
	}

	int findFreeGPR(int vireg)
	{
		for (int i = 0; i < gprAllocCount; i++)
		{
			if (gprMap[i].usable && !gprMap[i].isNeeded && gprMap[i].VIreg < 0)
				return i;
		}
		int x = findFreeGPRRec(0);
		pxAssertMsg(x >= 0, "microVU GPR register allocation failure!");
		return x;
	}

	// Write back a dirty NEON reg to VF memory.
	//
	// Matches x86 writeBackReg semantics:
	//   - Full-vector writes (xyzw == 0xF): cache is still valid after the
	//     store, mark clean (xyzw=0). Later reads reuse the reg.
	//   - Partial writes (xyzw in {0x1..0xE}): the register may be SS-shuffled
	//     (single-lane case from allocReg's SS path put Y/Z/W in lane 0), or
	//     have natural layout but stale lanes. Either way the register's
	//     contents no longer reliably match memory, so invalidate the cache
	//     entry entirely after the store. Subsequent reads will re-load from
	//     the fresh memory values.
	//
	// Pass modXYZW=true to mVUsaveReg so it writes lane 0 (the SS-shuffled
	// value) for single-lane partial writes, matching x86 writeBackReg.
	void writeBackNeon(int regIdx, bool clearEntry = false)
	{
		microMapNEON& entry = neonMap[regIdx];
		if (entry.VFreg > 0 && entry.xyzw != 0) // VFreg 0 is read-only
		{
			const a64::VRegister qreg = armQRegister(regIdx);
			const int64_t off = (entry.VFreg == 32) ? offsetof(VURegs, ACC) :
			                    (entry.VFreg == 33) ? offsetof(VURegs, VI) + REG_I * sizeof(REG_VI) :
			                                          offsetof(VURegs, VF) + entry.VFreg * sizeof(VECTOR);
			if (entry.xyzw == 0xF)
			{
				armAsm->Str(qreg, mVUstateMem(off));
				if (clearEntry)
					clearNeon(regIdx);
				else
					entry.xyzw = 0; // Cache still valid, memory matches.
				return;
			}
			// Partial write — must invalidate after store regardless of
			// clearEntry, otherwise later cached reads pick up a reg with
			// stale / shuffled lanes and skip the re-load.
			mVUsaveReg(qreg, gprVUState, off, entry.xyzw, !entry.natural);
			clearNeon(regIdx);
			return;
		}
		if (clearEntry)
			clearNeon(regIdx);
	}

	// Write back a dirty GPR to VI memory
	void writeBackGPR(int regIdx, bool clearEntry = false)
	{
		microMapGPR& entry = gprMap[regIdx];
		if (entry.VIreg > 0 && entry.dirty)
		{
			// Store 16-bit value (VI regs are 16-bit in memory)
			const a64::Register wreg = armWRegister(regIdx);
			armAsm->Strh(wreg, mVUstateMem(offsetof(VURegs, VI) + entry.VIreg * sizeof(REG_VI)));
			entry.dirty = false;
		}
		if (clearEntry)
			clearGPR(regIdx);
	}

	void clearNeon(int regIdx)
	{
		neonMap[regIdx].VFreg = -1;
		neonMap[regIdx].xyzw = 0;
		neonMap[regIdx].count = 0;
		neonMap[regIdx].isNeeded = false;
		neonMap[regIdx].isZero = false;
		neonMap[regIdx].natural = false;
	}

	void clearGPR(int regIdx)
	{
		gprMap[regIdx].VIreg = -1;
		gprMap[regIdx].count = 0;
		gprMap[regIdx].isNeeded = false;
		gprMap[regIdx].dirty = false;
		gprMap[regIdx].isZeroExtended = false;
	}

public:
	// Load I into one lane of a NEON reg, leaving the other lanes alone.
	__ri void loadIregLane(const a64::VRegister& reg, int lane)
	{
		for (int i = 0; i < gprAllocCount; i++)
		{
			if (gprMap[i].usable && gprMap[i].VIreg == REG_I)
			{
				armAsm->Ins(reg.V4S(), lane, armWRegister(i));
				return;
			}
		}
		// LD1 (single lane) takes no immediate offset.
		armAsm->Add(gprT1q, gprVUState, offsetof(VURegs, VI) + REG_I * sizeof(REG_VI));
		armAsm->Ld1(reg.V4S(), lane, a64::MemOperand(gprT1q));
	}

	microRegAlloc(int _index)
	{
		index = _index;

		// Mark usable GPRs for VI allocation.
		// CRITICAL: gprT1(w9), gprT2(w10), gprT3(w11) are scratch registers
		// used by codegen (address computation, temps). They MUST NOT be in
		// the VI allocation pool or they'll be clobbered.
		// Also exclude w12-w13 which are used as scratch in flag extraction.
		gprMap.fill({-1, 0, false, false, false, false});
		for (int i = 14; i <= 15; i++)
			gprMap[i].usable = true;   // x14-x15: caller-saved, safe for VI
		for (int i = 26; i <= 28; i++)
			gprMap[i].usable = true;   // x26-x28: callee-saved, VI cache
			                           // (x26/x27 micro-mode only — see reset)
		// x24 = gprMVUFlag (pinned to &mVU.macFlag[0]),
		// x25 = gprMVUglob (pinned to &mVUglob).
		// Both pinned by mVUdispatcherAB; excluded from VI allocation.

		reset(false);
	}

	// cop2mode gates the x26/x27 pool slots (EE-SRA 3 Arm C): they host the
	// REEPIN_V1/REEPIN_A0 EE pin mirrors, and macro-mode COP2 lower ops emit
	// INLINE in EE blocks with no dispatcher save around them — a VI
	// allocation landing there would corrupt a live EE pin. Micro mode keeps
	// all five slots (the mVU dispatcher prologue saves x19-x28). Pinned by
	// EeVu0Cop2Macro.MacroModeVIPoolExcludesEEPinHosts. (x86's cop2mode
	// meaning — fastmem-base/text-pointer usability — doesn't apply here;
	// those bases are pinned outside the allocatable set.)
	//
	// SL-13: q25/q26 are out of the NEON pool in both modes (see
	// neonUsable). In EE-block context they hold the COP2 clamp-constant
	// broadcasts (NEON_RESERVED_COP2_CLAMPMAX/MIN, iCore-arm64.h) and the
	// clamp validity flag deliberately rides through the mVU-reuse macro
	// wrappers, so an mVU allocation landing there would silently corrupt the
	// constants for every later clamp site in the block; in micro mode they
	// hold the same two values for mVUclamp1. Pinned by
	// EeVu0Cop2ClampResidency.NeonPoolExcludesClampRegsInBothModes.
	void reset(bool cop2mode = false)
	{
		// Clear x26/x27 unconditionally so no VI binding survives a
		// usability flip (the usable-gated loop below skips them when
		// cop2mode disables them).
		clearGPR(26);
		clearGPR(27);
		gprMap[26].usable = !cop2mode;
		gprMap[27].usable = !cop2mode;
		for (int i = 0; i < neonAllocTotal; i++)
			clearNeon(i);
		for (int i = 0; i < gprAllocCount; i++)
		{
			if (gprMap[i].usable)
				clearGPR(i);
		}
		counter = 0;
		neonWatermark = 0;
		cloneCount = 0;
		gprClone = {-1, -1, -1};
	}

	// Highest NEON slot index + 1 handed out since the last reset(). The COP2
	// macro adapter uses this to assert its narrowed EE-cache eviction
	// covered every slot the emit could have dirtied (see
	// mVUmacroEmitPrologue in microVU-arm64.cpp).
	int getNeonWatermark() const { return neonWatermark; }

	//------------------------------------------------------------------
	// VF Register Allocation (NEON Q registers)
	//------------------------------------------------------------------

	// Record a whole-register copy as foldable. Single-lane copies (the
	// emitSSShuffle rotations) are not: their consumer is the single-lane
	// clamp, which leaves lanes 1-3 of dst alone and so still needs them
	// filled in.
	__fi void noteClone(int dst, int src)
	{
		const ptrdiff_t end = armAsm->GetCursorOffset();
		if (cloneCount == kCloneRunMax || cloneCount == 0
			|| clones[cloneCount - 1].end != end - 4)
			cloneCount = 0;
		clones[cloneCount++] = {dst, src, end};
	}

	// The register `dst` was copied from, or -1 when there is no such copy to
	// fold. On a hit the copy is dropped from the buffer, and the caller owes
	// dst a write that reads the returned register in its place. Only the top
	// of the run is foldable, and only while it is the last word emitted: that
	// is what says nothing has read dst, and that no label was bound over it.
	int takeCloneSource(int dst)
	{
		if (cloneCount == 0)
			return -1;
		const CloneNote& top = clones[cloneCount - 1];
		if (top.dst != dst || top.end != armAsm->GetCursorOffset() || top.end < 4)
			return -1;

		// MOV Vd.16B, Vn.16B is ORR Vd.16B, Vn.16B, Vn.16B.
		const u32 expect = 0x4EA01C00u | (top.src << 16) | (top.src << 5) | top.dst;
		const u32* word = armAsm->GetBuffer()->GetOffsetAddress<const u32*>(top.end - 4);
		if (*word != expect)
		{
			pxFailRel("mVU clone fold: unexpected word");
			return -1;
		}

		armAsm->GetBuffer()->Rewind(top.end - 4);
		cloneCount--;
		return top.src;
	}

	// The register the VI in `dst` was copied from, or -1. On a hit the copy
	// is dropped from the buffer and the caller owes dst a write that reads
	// the returned register in its place -- the same contract as
	// takeCloneSource, for allocGPR's clone-write Mov.
	int takeGPRCloneSource(const a64::Register& dst)
	{
		const CloneNote note = gprClone;
		gprClone = {-1, -1, -1};
		if (note.dst != static_cast<int>(dst.GetCode()) || note.end != armAsm->GetCursorOffset() || note.end < 4)
			return -1;

		// MOV Wd, Wn is ORR Wd, WZR, Wn.
		const u32 expect = 0x2A0003E0u | (note.src << 16) | note.dst;
		const u32* word = armAsm->GetBuffer()->GetOffsetAddress<const u32*>(note.end - 4);
		if (*word != expect)
		{
			pxFailRel("mVU VI clone fold: unexpected word");
			return -1;
		}

		armAsm->GetBuffer()->Rewind(note.end - 4);
		return note.src;
	}

	// Emit the NEON equivalent of x86's PSHUF.D(dst, src, imm) used in the
	// clone-write path for single-scalar VF ops. Moves src's lane `srcLane`
	// into dst's lane 0. Other dst lanes are don't-care (SS ops only read
	// lane 0). dst and src may alias.
	__fi void emitSSShuffle(const a64::VRegister& dst, const a64::VRegister& src, int srcLane)
	{
		// Compare physical register numbers, not the parameter-reference
		// addresses: dst/src bind to distinct caller locals even when they name
		// the same NEON register (the clone path), so &dst != &src would emit a
		// redundant self-Mov. GetCode() detects the true self-alias.
		if (srcLane == 0)
		{
			if (dst.GetCode() != src.GetCode())
				armAsm->Mov(dst.V16B(), src.V16B());
			return;
		}
		// EXT reads both halves from src, so no copy is needed ahead of the rotation.
		armAsm->Ext(dst.V16B(), src.V16B(), src.V16B(), srcLane * 4);
	}

	// Rebinds `reg`, a full-width clone-write temp (allocReg(vf, 0, 0xf)) that
	// already holds the whole new value of `vfreg`, as that VF's written slot, as
	// if it had come from allocReg(-1, vfreg, 0xf). clearNeeded then treats it as
	// a full write and drops every other cached copy of `vfreg`.
	void rebindFullWrite(const a64::VRegister& reg, int vfreg)
	{
		microMapNEON& m = neonMap[reg.GetCode()];
		pxAssert(m.isNeeded && m.VFreg == 0 && m.xyzw == 0xF);
		m.VFreg  = vfreg;
		m.isZero = false;
		m.natural = false;
		m.count  = counter;
	}

	// Allocate a NEON register for VF access. Ported from x86 allocReg —
	// preserves cache-validity and clone-write SS-shuffle semantics.
	//
	// vfLoadReg: VF to load from (-1=temp, 0-31=VF, 32=ACC, 33=I)
	// vfWriteReg: VF to write to (-1=none/read-only, 0-31, 32=ACC, 33=I)
	// xyzw: components touched (mask: X=8, Y=4, Z=2, W=1; 0=full-read;
	//       0xF=full-write). For SS writes a single bit is set. With a
	//       vfWriteReg, 0 is an empty field and the slot is a temp.
	// cloneWrite: if true, clone cached reg so caller's write doesn't
	//             stomp the cached value.
	// natural: a single-lane write keeps every lane where it is (a whole-
	//          register clone or load) instead of rotating the written lane
	//          to lane 0; the slot is marked so its writeback and merge take
	//          that lane from its own place. For emitters that compute the
	//          lane in place, full width.
	const a64::VRegister allocReg(int vfLoadReg = -1, int vfWriteReg = -1, int xyzw = 0, bool cloneWrite = true,
		bool natural = false)
	{
		counter++;
		natural = natural && (xyzw == 8 || xyzw == 4 || xyzw == 2 || xyzw == 1);
		const int ssXyzw = natural ? 0 : xyzw; // the rotation's view of the mask

		// A slot with xyzw == 0 is recorded as an unmodified copy of its
		// register. A write with an empty field passes the same value, so the
		// slot holding its result would pass for a clean copy of vfWriteReg
		// (VF0, for the writes that use it as the drop-it register), and a
		// later read or partial write of that register would take the result
		// for it. So such a write leaves a temp.
		const int slotReg = xyzw ? vfWriteReg : -1;

		// Search for cached copy.
		if (vfLoadReg >= 0)
		{
			for (int i = 0; i < neonAllocTotal; i++)
			{
				microMapNEON& mapI = neonMap[i];
				// Cache is only valid when:
				//   - Reg was not modified (xyzw == 0), OR
				//   - Reg had ALL vectors modified (xyzw == 0xF) and it's not VF0.
				// Partial-dirty caches are NOT reused; the partial writes live
				// in-register but memory still reflects the pre-partial value.
				if (mapI.VFreg == vfLoadReg
					&& (!mapI.xyzw
					    || (mapI.VFreg != 0 && mapI.xyzw == 0xF)))
				{
					int z = i;
					if (vfWriteReg >= 0)
					{
						const a64::VRegister qmmI = armQRegister(i);
						if (cloneWrite)
						{
							z = findFreeNeon(vfWriteReg);
							const a64::VRegister qmmZ = armQRegister(z);
							writeBackNeon(z);

							if (ssXyzw == 4)
								emitSSShuffle(qmmZ, qmmI, 1); // Y to lane 0
							else if (ssXyzw == 2)
								emitSSShuffle(qmmZ, qmmI, 2); // Z to lane 0
							else if (ssXyzw == 1)
								emitSSShuffle(qmmZ, qmmI, 3); // W to lane 0
							else if (z != i)
							{
								armAsm->Mov(qmmZ.V16B(), qmmI.V16B());
								noteClone(z, i);
							}

							mapI.count = counter; // Reg i was used, so update counter.
						}
						else
						{
							if ((vfLoadReg != vfWriteReg) || (xyzw != 0xF))
								writeBackNeon(i);

							if (ssXyzw == 4)
								emitSSShuffle(qmmI, qmmI, 1);
							else if (ssXyzw == 2)
								emitSSShuffle(qmmI, qmmI, 2);
							else if (ssXyzw == 1)
								emitSSShuffle(qmmI, qmmI, 3);
						}
						neonMap[z].VFreg = slotReg;
						neonMap[z].xyzw  = xyzw;
						neonMap[z].isZero = (vfLoadReg == 0);
						neonMap[z].natural = natural;
					}
					neonMap[z].count = counter;
					neonMap[z].isNeeded = true;
					return armQRegister(z);
				}
			}
		}

		// Not cached — allocate a fresh slot.
		int x = findFreeNeon(vfWriteReg >= 0 ? vfWriteReg : vfLoadReg);
		const a64::VRegister qmmX = armQRegister(x);
		writeBackNeon(x);

		if (vfWriteReg >= 0) // Reg will be modified (partial reg loading allowed)
		{
			if ((vfLoadReg == 0) && !(xyzw & 1))
			{
				// Writing to a partial fresh slot based on VF0 with X masked out.
				// x86 issues PXOR to zero the reg; lane 0 won't be read by the op.
				armAsm->Eor(qmmX.V16B(), qmmX.V16B(), qmmX.V16B());
			}
			else if (vfLoadReg == 33) // I register
			{
				loadIreg(qmmX, natural ? 0xF : xyzw);
			}
			else if (vfLoadReg == 32)
			{
				mVUloadReg(qmmX, gprVUState, offsetof(VURegs, ACC), natural ? 0xF : xyzw);
			}
			else if (vfLoadReg >= 0)
			{
				mVUloadReg(qmmX, gprVUState, offsetof(VURegs, VF) + vfLoadReg * sizeof(VECTOR), natural ? 0xF : xyzw);
			}

			neonMap[x].VFreg = slotReg;
			neonMap[x].xyzw  = xyzw;
			neonMap[x].natural = natural;
		}
		else // Reg will not be modified (always load the full reg so it can be cached)
		{
			if (vfLoadReg == 33)
			{
				loadIreg(qmmX, 0xF);
			}
			else if (vfLoadReg == 32)
			{
				armAsm->Ldr(qmmX, mVUstateMem(offsetof(VURegs, ACC)));
			}
			else if (vfLoadReg >= 0)
			{
				armAsm->Ldr(qmmX, mVUstateMem(offsetof(VURegs, VF) + vfLoadReg * sizeof(VECTOR)));
			}

			neonMap[x].VFreg = vfLoadReg;
			neonMap[x].xyzw  = 0;
			neonMap[x].natural = false;
		}
		neonMap[x].isZero    = (vfLoadReg == 0);
		neonMap[x].count     = counter;
		neonMap[x].isNeeded  = true;
		return qmmX;
	}

	// Two read-only VF loads as one Ldp, for state-block slots 16 bytes
	// apart. mvuPreloadRegisters is the only caller and the preconditions
	// are its own: it preloads a register only when no slot already holds
	// one, so both allocations reach the fresh-slot path allocReg takes
	// after its cache search fails, and its four-free-slot gate means
	// findFreeNeon returns an unoccupied slot, so neither writeBack stores
	// anything between the two.
	void allocRegPair(int vfLoadA, int vfLoadB)
	{
		counter++;
		const int x = findFreeNeon(vfLoadA);
		writeBackNeon(x);
		neonMap[x].VFreg = vfLoadA;
		neonMap[x].xyzw = 0;
		neonMap[x].isZero = (vfLoadA == 0);
		neonMap[x].natural = false;
		neonMap[x].count = counter;
		neonMap[x].isNeeded = true; // hold the slot while the second is chosen

		counter++;
		const int y = findFreeNeon(vfLoadB);
		pxAssertMsg(y != x, "microVU preload pair took one slot twice!");
		writeBackNeon(y);
		neonMap[y].VFreg = vfLoadB;
		neonMap[y].xyzw = 0;
		neonMap[y].isZero = (vfLoadB == 0);
		neonMap[y].natural = false;
		neonMap[y].count = counter;

		// Ldp's first register takes the lower address, so a descending pair
		// loads into the two slots the other way round.
		const int64_t offA = offsetof(VURegs, VF) + vfLoadA * sizeof(VECTOR);
		const int64_t offB = offsetof(VURegs, VF) + vfLoadB * sizeof(VECTOR);
		if (offA < offB)
			armAsm->Ldp(armQRegister(x), armQRegister(y), mVUstateMem(offA));
		else
			armAsm->Ldp(armQRegister(y), armQRegister(x), mVUstateMem(offB));

		// Both slots end cached and unheld — what clearNeeded leaves behind
		// for a read-only slot, which is what the preloader does with the
		// register allocReg hands it.
		neonMap[x].isNeeded = false;
		neonMap[y].isNeeded = false;
	}

	//------------------------------------------------------------------
	// VI Register Allocation (ARM64 W registers)
	//------------------------------------------------------------------

	// Flush and un-cache any existing GPR slot that claims VIreg == targetVI.
	// Ported from the x86 allocGPR duplicate-flush path. If the slot is still
	// in use by an active allocGPR, unbind it (clear VIreg/dirty/isZeroExtended) while
	// leaving isNeeded intact so findFreeGPR won't hand the physical reg to
	// another allocation. Otherwise fully clear the slot.
	void unbindAnyVIAllocations(int targetVI, bool& backup)
	{
		if (targetVI < 0)
			return;
		for (int i = 0; i < gprAllocCount; i++)
		{
			microMapGPR& mapI = gprMap[i];
			if (!mapI.usable || mapI.VIreg != targetVI)
				continue;

			if (backup)
			{
				writeVIBackup(armWRegister(i));
				backup = false;
			}

			if (mapI.isNeeded)
			{
				// Still held by a live allocation — flush to memory but keep
				// the physical reg bound to its caller.
				writeBackGPR(i, false);
				mapI.VIreg = -1;
				mapI.dirty = false;
				mapI.isZeroExtended = false;
			}
			else
			{
				// No one is using this slot — fully release it.
				writeBackGPR(i, false);
				clearGPR(i);
			}

			// Invariant: only one slot can be bound to a given VIreg.
			for (int j = i + 1; j < gprAllocCount; j++)
				pxAssert(gprMap[j].VIreg != targetVI);
			break;
		}
	}

	const a64::Register allocGPR(int viLoadReg = -1, int viWriteReg = -1, bool backup = false, bool zext_if_dirty = false)
	{
		counter++;
		// A note left by an earlier allocation is never this one's to fold: the
		// register it names may be the very slot this call hands out again.
		gprClone = {-1, -1, -1};

		// Writing zero? Return a zeroed register
		if (viWriteReg == 0)
		{
			int idx = findFreeGPR(0);
			writeBackGPR(idx);
			clearGPR(idx);
			armAsm->Mov(armWRegister(idx), 0);
			gprMap[idx].VIreg = 0;
			gprMap[idx].isNeeded = true;
			gprMap[idx].isZeroExtended = true;
			return armWRegister(idx);
		}

		// Search for cached copy
		if (viLoadReg >= 0)
		{
			for (int i = 0; i < gprAllocCount; i++)
			{
				if (!gprMap[i].usable)
					continue;
				if (gprMap[i].VIreg == viLoadReg)
				{
					// Bump count on the Is cache slot before anything can
					// steal it via findFreeGPR (matches x86 ordering).
					gprMap[i].count = counter;

					if (viWriteReg >= 0)
					{
						if (viLoadReg != viWriteReg)
						{
							// Clone-write: allocate a NEW slot for viWriteReg,
							// copy the Is value into it, leave the Is cache
							// entry untouched. Matches x86 allocGPR.
							unbindAnyVIAllocations(viWriteReg, backup);
							int x = findFreeGPR(viWriteReg);
							writeBackGPR(x);

							if (backup && gprMap[x].VIreg != viWriteReg)
							{
								armAsm->Ldrh(armWRegister(x),
									mVUstateMem(offsetof(VURegs, VI) + viWriteReg * sizeof(REG_VI)));
								writeVIBackup(armWRegister(x));
								backup = false;
							}

							armAsm->Mov(armWRegister(x).W(), armWRegister(i).W());
							gprClone = {x, i, armAsm->GetCursorOffset()};

							gprMap[x].isZeroExtended = zext_if_dirty;
							// Swap so `i` names the new slot — matches x86's
							// std::swap(x, i) trick. The Is slot (now named x)
							// intentionally does NOT get isNeeded=true; only
							// the write slot the caller will clearNeeded.
							std::swap(x, i);
						}
						else
						{
							// In-place read-modify-write: no longer zext.
							gprMap[i].isZeroExtended = false;
						}

						gprMap[i].VIreg = viWriteReg;
						gprMap[i].dirty = true;
					}
					else if (zext_if_dirty && !gprMap[i].isZeroExtended)
					{
						// Mirror x86 allocGPR's zero-extend path. Caller (e.g. mVU_ISW)
						// needs 32-bit-clean storage of a 16-bit VI value. If the
						// cached slot was last written by IADDIU/IADD/IOR/etc., its
						// top 16 bits are dirty and an unmasked Str(W) would push
						// garbage into the GIFtag's PRIM/NREG bits.
						armAsm->Uxth(armWRegister(i), armWRegister(i));
						gprMap[i].isZeroExtended = true;
					}

					gprMap[i].isNeeded = true;

					if (backup)
						writeVIBackup(armWRegister(i));
					return armWRegister(i);
				}
			}
		}

		// Not cached — allocate new. Flush any duplicate binding of viWriteReg first.
		if (viWriteReg >= 0)
			unbindAnyVIAllocations(viWriteReg, backup);

		int idx = findFreeGPR(viWriteReg >= 0 ? viWriteReg : viLoadReg);
		writeBackGPR(idx);

		gprMap[idx].count = counter;
		gprMap[idx].isNeeded = true;

		// Back up viWriteReg's pre-write value BEFORE loading the clone source
		// into idx (matches x86 allocGPR order). The freshly-allocated idx does
		// not yet hold viWriteReg's old value, and the viLoadReg load below would
		// overwrite it — so write-only (viLoadReg < 0) and clone-write (viLoadReg
		// != viWriteReg) allocs must back up viWriteReg from memory here, then
		// re-load idx with the clone source. The same-reg RMW case is handled
		// after the load, where idx already holds viWriteReg's pre-write value.
		// Upstream 265afcec7 ("Fix incorrect VI being backed up when uncached",
		// fixes a Gitaroo Man hang) — the clone-write case previously backed up
		// viLoadReg's value instead of viWriteReg's.
		if (backup && viWriteReg > 0 && viLoadReg != viWriteReg)
		{
			armAsm->Ldrh(armWRegister(idx),
				mVUstateMem(offsetof(VURegs, VI) + viWriteReg * sizeof(REG_VI)));
			writeVIBackup(armWRegister(idx));
			backup = false;
		}

		if (viLoadReg >= 0 && viLoadReg != 0)
		{
			// Load VI from memory (16-bit zero-extended)
			armAsm->Ldrh(armWRegister(idx),
				mVUstateMem(offsetof(VURegs, VI) + viLoadReg * sizeof(REG_VI)));
		}
		else if (viLoadReg == 0)
		{
			armAsm->Mov(armWRegister(idx), 0);
		}

		// Pin isZeroExtended unconditionally (x86 microVU_IR.h:1091, ARMSX2
		// aVU_IR.h:966): the freshly-allocated slot is clean after a 16-bit Ldrh /
		// zero move. A pure-write alloc (viLoadReg < 0, e.g. IADDIU/IADD/MTIR dest)
		// runs NEITHER load branch, so leaving the flag unset makes it inherit the
		// physical register's previous VI occupant — a later
		// `zext_if_dirty && !isZeroExtended` (mVU_ISW) then wrongly skips the Uxth
		// and Str(W)s dirty upper bits into VU memory. x86/ARMSX2 set true here then
		// clear it for a write (microVU_IR.h:1096, aVU_IR.h:971).
		gprMap[idx].isZeroExtended = true;
		gprMap[idx].VIreg = (viWriteReg >= 0) ? viWriteReg : ((viLoadReg >= 0) ? viLoadReg : -1);
		gprMap[idx].dirty = (viWriteReg >= 0);
		if (viWriteReg >= 0)
			gprMap[idx].isZeroExtended = false;

		// Same-reg RMW (viLoadReg == viWriteReg): idx holds the loaded pre-write
		// value, so back it up directly.
		if (backup)
			writeVIBackup(armWRegister(idx));

		return armWRegister(idx);
	}

	//------------------------------------------------------------------
	// Clear / Flush
	//------------------------------------------------------------------

	// Lane holding the one component a three-lane write left alone, indexed by
	// the mask of components not written (X=8 is lane 0). -1 for every mask
	// that leaves more or fewer than one component behind.
	static constexpr int kMergeLane[16] = {
		-1, 3, 2, -1, 1, -1, -1, -1, 0, -1, -1, -1, -1, -1, -1, -1};

	// Mark a NEON slot as no-longer-needed after the op that allocated it is
	// done. Matches x86 clearNeeded: when the cleared
	// slot was written to (xyzw != 0), we must either merge the partial
	// write into another cached copy of the same VFreg, or flush it to
	// memory — otherwise the partial write is stuck in a cache slot that
	// subsequent cache searches will skip (xyzw mismatch in the cache-
	// validity check in allocReg), causing fresh-loads to read stale memory
	// and lose the write entirely.
	//
	// Full writes (xyzw == 0xF) invalidate other cached copies (they hold
	// the complete current state).
	// Partial writes (xyzw in {0x1..0xE}) try to merge into another copy;
	// if no other copy exists, writeback flushes to memory.
	void clearNeeded(const a64::VRegister& reg)
	{
		const int idx = reg.GetCode();
		if (idx >= neonAllocTotal)
			return;

		microMapNEON& clear = neonMap[idx];
		clear.isNeeded = false;

		if (!clear.xyzw) // Read-only slot, nothing to do.
			return;

		if (clear.VFreg <= 0) // Temp or VF0: just drop the slot.
		{
			clearNeon(idx);
			return;
		}

		// Modified VFreg: handle merge / invalidate of other cached copies.
		int mergeState = 0; // 0: this slot holds the whole register, invalidate others
		                    // 1: partial-write, haven't merged yet
		                    // 2: partial-write, merged into another slot
		if (clear.xyzw < 0xF)
			mergeState = 1;

		for (int i = 0; i < neonAllocTotal; i++)
		{
			if (i == idx)
				continue;
			microMapNEON& mapI = neonMap[i];
			if (mapI.VFreg != clear.VFreg)
				continue;

			if (mergeState == 1)
			{
				// Both directions read the other copy's natural lanes, which a
				// partial write does not leave behind — allocReg's single-lane
				// path puts the value in lane 0. A partial slot never gets past
				// its own clearNeeded, so reaching one here would mean two live
				// partial writes to the same register.
				pxAssertMsg(mapI.xyzw == 0 || mapI.xyzw == 0xF,
					"microVU merge found a partially-written cached copy!");

				// A three-lane write goes the other way round: take the one
				// lane we did not write from the other copy, one Ins where
				// mVUmergeRegs needs two, and our slot is the whole register.
				// It is the other copy that gets dropped, and no microVU
				// emitter allocates a NEON register after a clearNeeded, so a
				// copy still marked needed cannot be taken from its holder.
				const int missing = (~clear.xyzw) & 0xF;
				const int lane = kMergeLane[missing];
				if (lane >= 0)
				{
					armAsm->Ins(reg.V4S(), lane, armQRegister(i).V4S(), lane);
#ifdef PCSX2_RECOMPILER_TESTS
					g_mvuMergeFoldCount++;
#endif
					clear.xyzw   = 0xF;
					clear.count  = counter;
					clear.isZero = mapI.isZero;
					clearNeon(i);
					mergeState = 0; // holding the whole register is the full-write state
					continue;
				}

				// First other cached copy found — merge our partial write
				// into it. The merged reg now holds the complete state, so
				// mark it as fully valid (xyzw=0xF). We'll invalidate our
				// own slot below.
				mVUmergeRegs(armQRegister(i), reg, clear.xyzw, !clear.natural);
				mapI.xyzw  = 0xF;
				mapI.count = counter;
				mergeState = 2;
			}
			else
			{
				// Full-write path OR we already merged into another slot:
				// invalidate this copy (our slot, or the merged copy, now
				// holds the authoritative state).
				clearNeon(i);
			}
		}

		if (mergeState == 2)
		{
			// Partial write was merged into another slot — this slot is no longer needed.
			clearNeon(idx);
		}
		else if (mergeState == 1)
		{
			// No other cached copy to merge into — flush to memory. The
			// writeBack invalidates the cache entry for partial writes.
			writeBackNeon(idx);
		}
		// else mergeState == 0 (full write): cache is still valid after
		//      other copies were invalidated. Keep it cached; writeback
		//      to memory happens at eviction or flushAll time.
	}

	void clearNeeded(const a64::Register& reg)
	{
		const int idx = reg.GetCode();
		if (idx < gprAllocCount && gprMap[idx].usable)
			gprMap[idx].isNeeded = false;
	}

	void writeBackReg(const a64::VRegister& reg, bool invalidate = true)
	{
		const int idx = reg.GetCode();
		if (idx < neonAllocTotal)
			writeBackNeon(idx, invalidate);
	}

	void writeBackReg(const a64::Register& reg, bool clearDirty = true)
	{
		const int idx = reg.GetCode();
		if (idx < gprAllocCount && gprMap[idx].usable)
			writeBackGPR(idx, clearDirty);
	}

	void flushAll(bool clearState = true)
	{
		for (int i = 0; i < neonAllocTotal; i++)
		{
			writeBackNeon(i, clearState);
		}
		for (int i = 0; i < gprAllocCount; i++)
		{
			if (gprMap[i].usable)
				writeBackGPR(i, clearState);
		}
	}

	// Snapshot allocator state for vudivtrace meta records. Captured at JIT
	// compile time, BEFORE the divtrace flushAll, so the report shows what
	// the allocator was holding at the moment of each microvu instruction.
	mvu_divtrace::AllocSnapshot snapshotMaps() const
	{
		mvu_divtrace::AllocSnapshot s{};
		static_assert(neonAllocTotal == mvu_divtrace::kNeonSlots,
			"divtrace neon slot count mismatch");
		static_assert(gprAllocCount == mvu_divtrace::kGprSlots,
			"divtrace gpr slot count mismatch");
		for (int i = 0; i < neonAllocTotal; i++)
		{
			s.neon[i] = {neonMap[i].VFreg, neonMap[i].xyzw, neonMap[i].count,
				neonMap[i].isNeeded, neonMap[i].isZero};
		}
		for (int i = 0; i < gprAllocCount; i++)
		{
			s.gpr[i] = {gprMap[i].VIreg, gprMap[i].count, gprMap[i].isNeeded,
				gprMap[i].dirty, gprMap[i].isZeroExtended, gprMap[i].usable};
		}
		return s;
	}

	void flushCallerSavedRegisters(bool clearNeededFlag = false)
	{
		// Flush NEON caller-saved: Q0-Q7, Q16-Q27
		for (int i = 0; i < 8; i++)
			writeBackNeon(i, true);
		for (int i = 16; i < neonAllocTotal; i++)
			writeBackNeon(i, true);

		// Flush GPR caller-saved: x9-x15
		for (int i = 9; i <= 15; i++)
		{
			if (gprMap[i].usable)
				writeBackGPR(i, true);
		}
	}

	void flushPartialForCOP2()
	{
		// For COP2 transition: write back dirty regs, keep clean caches
		for (int i = 0; i < neonAllocTotal; i++)
		{
			if (neonMap[i].VFreg < 0) // Temp
				clearNeon(i);
			else if (neonMap[i].xyzw != 0 && neonMap[i].xyzw != 0xF) // Partial dirty
				writeBackNeon(i, true);
		}
	}

	//------------------------------------------------------------------
	// Query
	//------------------------------------------------------------------

	bool checkCachedReg(int regId) const
	{
		return (regId < neonAllocTotal && neonMap[regId].VFreg >= 0);
	}

	bool checkCachedGPR(int regId) const
	{
		return (regId < gprAllocCount && gprMap[regId].usable &&
		        (gprMap[regId].VIreg >= 0 || gprMap[regId].isNeeded));
	}

	// Whether allocReg would find `vfreg` cached whole (clean, or dirty in
	// every lane) -- the copy a single-lane write can be inserted into in
	// place. VF0 never qualifies.
	bool isCachedWhole(int vfreg) const
	{
		for (int i = 0; i < neonAllocTotal; i++)
		{
			const microMapNEON& m = neonMap[i];
			if (m.VFreg == vfreg && vfreg != 0 && (m.xyzw == 0 || m.xyzw == 0xF))
				return true;
		}
		return false;
	}

	bool hasRegVF(int vfreg) const
	{
		for (int i = 0; i < neonAllocTotal; i++)
			if (neonMap[i].VFreg == vfreg) return true;
		return false;
	}

	bool hasRegVI(int vireg) const
	{
		for (int i = 0; i < gprAllocCount; i++)
			if (gprMap[i].usable && gprMap[i].VIreg == vireg) return true;
		return false;
	}

	// Helpers used by mvuPreloadRegisters. Match the x86 register-count
	// accessors.
	int getNeonCount() const { return neonAllocTotal + 1; }

	int getFreeNeonCount() const
	{
		int count = 0;
		for (int i = 0; i < neonAllocTotal; i++)
		{
			if (neonUsable(i) && !neonMap[i].isNeeded && neonMap[i].VFreg < 0)
				count++;
		}
		return count;
	}

	int getRegVF(int i) const
	{
		return (i < neonAllocTotal) ? neonMap[i].VFreg : -1;
	}

	int getGPRCount() const { return gprAllocCount; }

	int getFreeGPRCount() const
	{
		int count = 0;
		for (int i = 0; i < gprAllocCount; i++)
		{
			if (gprMap[i].usable && !gprMap[i].isNeeded && gprMap[i].VIreg < 0)
				count++;
		}
		return count;
	}

	int getRegVI(int i) const
	{
		return (i < gprAllocCount && gprMap[i].usable) ? gprMap[i].VIreg : -1;
	}

	// Is host GPR i in the VI allocation pool under the CURRENT mode (set by
	// the last reset(cop2mode))? Test probe surface for the EE-pin/VI-pool
	// isolation invariant — see mVUTestProbe_VIPoolUsable.
	bool isUsableGPR(int i) const
	{
		return i >= 0 && i < gprAllocCount && gprMap[i].usable;
	}

	// NEON twin of isUsableGPR (SL-13 q25/q26 clamp-const isolation) — see
	// mVUTestProbe_NeonPoolUsable.
	bool isUsableNeon(int i) const
	{
		return i >= 0 && i < neonAllocTotal && neonUsable(i);
	}

	// The register holding VI `vi` for a read: its cached slot, or `dst` after
	// the same 16-bit load moveVIToGPR makes. For a reader that takes only
	// some low bits of the value, so needs no copy of its own.
	a64::Register viReadGPR(const a64::Register& dst, int vi)
	{
		for (int i = 0; i < gprAllocCount; i++)
		{
			if (gprMap[i].usable && gprMap[i].VIreg == vi)
				return armWRegister(i);
		}
		armAsm->Ldrh(dst.W(), mVUstateMem(offsetof(VURegs, VI) + vi * sizeof(REG_VI)));
		return dst.W();
	}

	// Move VI value into a specific GPR (for address computation etc.)
	void moveVIToGPR(const a64::Register& dstReg, int vi, bool signext = false)
	{
		// Check if cached
		for (int i = 0; i < gprAllocCount; i++)
		{
			if (gprMap[i].usable && gprMap[i].VIreg == vi)
			{
				if (signext)
					armAsm->Sxth(dstReg.W(), armWRegister(i));
				else if (static_cast<int>(dstReg.GetCode()) != i)
					armAsm->Mov(dstReg.W(), armWRegister(i));
				return;
			}
		}

		// Not cached — load from memory
		const a64::MemOperand src = mVUstateMem(offsetof(VURegs, VI) + vi * sizeof(REG_VI));
		if (signext)
			armAsm->Ldrsh(dstReg.W(), src);
		else
			armAsm->Ldrh(dstReg.W(), src);
	}

	// Defined out-of-line after microVU struct is complete
	void writeVIBackup(const a64::Register& reg);

	// Check if a VF register needs clamping (skip VF0 and I-reg)
	bool checkVFClamp(int regId) const
	{
		if (regId >= neonAllocTotal)
			return true;
		if ((neonMap[regId].VFreg == 33 && !EmuConfig.Gamefixes.IbitHack) || neonMap[regId].isZero)
			return false;
		return true;
	}

	// COP2 stubs
	void clearRegCOP2(int hostreg) {}
	void clearGPRCOP2(int hostreg) {}
};
