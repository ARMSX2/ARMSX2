// SPDX-FileCopyrightText: 2026 yaps2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "Config.h"
#include "common/FileSystem.h"
#include "common/Path.h"
#include "vuaot/VuAotMvuTrace.h"


//------------------------------------------------------------------
// Messages Called at Execution Time
//------------------------------------------------------------------

static inline void mVUbadOp0  (u32 prog, u32 pc) { Console.Error("microVU0 Warning: Bad opcode [%04x] [%03d]", pc, prog); }
static inline void mVUbadOp1  (u32 prog, u32 pc) { Console.Error("microVU1 Warning: Bad opcode [%04x] [%03d]", pc, prog); }

//------------------------------------------------------------------
// Program Range Checking
//------------------------------------------------------------------

__fi void mVUcheckIsSame(mV)
{
	if (mVU.prog.isSame == -1)
		mVU.prog.isSame = !memcmp((u8*)mVUcurProg.data, mVU.regs().Micro, mVU.microMemSize);
	if (mVU.prog.isSame == 0)
	{
		mVUcacheProg(mVU, *mVU.prog.cur);
		mVU.prog.isSame = 1;
	}
}

void mVUsetupRange(microVU& mVU, s32 pc, bool isStartPC)
{
	std::deque<microRange>*& ranges = mVUcurProg.ranges;
	if (pc > (s64)mVU.microMemSize)
	{
		Console.Error("microVU%d: PC outside of VU memory PC=0x%04x", mVU.index, pc);
		pxFail("microVU: PC out of VU memory");
	}

	const s32 cur_pc = (!isStartPC && mVUrange.start > pc && pc == 0) ? mVU.microMemSize : pc;
	if (mVU.chunk.recording)
		mVU.chunk.ranges.push_back({cur_pc, isStartPC});

	if (isStartPC)
	{
		for (auto it = ranges->begin(); it != ranges->end(); ++it)
		{
			if ((cur_pc >= it->start) && (cur_pc <= it->end))
			{
				if (it->start != it->end)
				{
					microRange mRange = {it->start, it->end};
					ranges->erase(it);
					ranges->push_front(mRange);
					return;
				}
			}
		}
	}
	else if (mVUrange.end >= cur_pc)
		return;

	if (doWholeProgCompare)
		mVUcheckIsSame(mVU);

	if (isStartPC)
	{
		microRange mRange = {cur_pc, -1};
		ranges->push_front(mRange);
		return;
	}

	if (mVUrange.start <= cur_pc)
	{
		mVUrange.end = cur_pc;
		s32 rStart = mVUrange.start;
		s32 rEnd = mVUrange.end;
		for (auto it = ranges->begin() + 1; it != ranges->end();)
		{
			if (((it->start >= rStart) && (it->start <= rEnd)) ||
				((it->end >= rStart) && (it->end <= rEnd)))
			{
				mVUrange.start = rStart = std::min(it->start, rStart);
				mVUrange.end = rEnd = std::max(it->end, rEnd);
				it = ranges->erase(it);
			}
			else
				it++;
		}
	}
	else
	{
		mVUrange.end = mVU.microMemSize;
		microRange mRange = {0, cur_pc};
		ranges->push_front(mRange);
	}

	if (!doWholeProgCompare)
		mVUcacheProg(mVU, *mVU.prog.cur);
}

// Records a word of the program's ranges that mVUcmpProg compares through
// `kept`, in the program's list sorted by address.
static void mVUaddKeptBits(microVU& mVU, u32 addr, u32 kept)
{
	if (doWholeProgCompare)
		return;
	if (mVU.chunk.recording)
		mVU.chunk.keptBits.push_back({addr, kept});
	std::vector<microKeptBits>*& words = mVUcurProg.keptBits;
	if (!words)
		words = new std::vector<microKeptBits>();
	const auto it = std::lower_bound(words->begin(), words->end(), addr,
		[](const microKeptBits& w, u32 a) { return w.addr < a; });
	if (it == words->end() || it->addr != addr)
		words->insert(it, {addr, kept});
}

//------------------------------------------------------------------
// Pipeline State Helpers (platform-independent)
//------------------------------------------------------------------

__fi u8 optimizeReg(u8 rState) { return (rState == 1) ? 0 : rState; }
__fi u8 calcCycles(u8 reg, u8 x) { return ((reg > x) ? (reg - x) : 0); }
__fi u8 tCycles(u8 dest, u8 src) { return std::max(dest, src); }
__fi void incP(mV) { mVU.p ^= 1; }
__fi void incQ(mV) { mVU.q ^= 1; }

// Optimizes the end pipeline state — collapses cycles-remaining==1 to 0, since
// mVU's block loop auto-decrements at entry so 1 is equivalent to 0. Without
// this, pipeline-state-hashed blocks get distinct variants for every cycle
// delta, exploding the block cache. Ported verbatim from x86 microVU_Compile.inl.
void mVUoptimizePipeState(mV)
{
	for (int i = 0; i < 32; i++)
	{
		mVUregs.VF[i].x = optimizeReg(mVUregs.VF[i].x);
		mVUregs.VF[i].y = optimizeReg(mVUregs.VF[i].y);
		mVUregs.VF[i].z = optimizeReg(mVUregs.VF[i].z);
		mVUregs.VF[i].w = optimizeReg(mVUregs.VF[i].w);
	}
	for (int i = 0; i < 16; i++)
	{
		mVUregs.VI[i] = optimizeReg(mVUregs.VI[i]);
	}
	if (mVUregs.q) { mVUregs.q = optimizeReg(mVUregs.q); if (!mVUregs.q) { incQ(mVU); } }
	if (mVUregs.p) { mVUregs.p = optimizeReg(mVUregs.p); if (!mVUregs.p) { incP(mVU); } }
	mVUregs.r = 0; // No stalls on R-reg — safe to discard.
}

// Advance pipeline cycles by x instructions. Ported verbatim from x86.
void mVUincCycles(mV, int x)
{
	mVUcycles += x;
	// VF[0] is a constant (0,0,0,1) — skip.
	for (int z = 31; z > 0; z--)
	{
		mVUregs.VF[z].x = calcCycles(mVUregs.VF[z].x, x);
		mVUregs.VF[z].y = calcCycles(mVUregs.VF[z].y, x);
		mVUregs.VF[z].z = calcCycles(mVUregs.VF[z].z, x);
		mVUregs.VF[z].w = calcCycles(mVUregs.VF[z].w, x);
	}
	// VI[0] is constant (0) — skip.
	for (int z = 15; z > 0; z--)
	{
		mVUregs.VI[z] = calcCycles(mVUregs.VI[z], x);
	}
	if (mVUregs.q)
	{
		if (mVUregs.q > 4)
		{
			mVUregs.q = calcCycles(mVUregs.q, x);
			if (mVUregs.q <= 4)
				mVUinfo.doDivFlag = 1;
		}
		else
		{
			mVUregs.q = calcCycles(mVUregs.q, x);
		}
		if (!mVUregs.q)
			incQ(mVU);
	}
	if (mVUregs.p)
	{
		mVUregs.p = calcCycles(mVUregs.p, x);
		if (!mVUregs.p || mVUregsTemp.p)
			incP(mVU);
	}
	if (mVUregs.xgkick)
	{
		mVUregs.xgkick = calcCycles(mVUregs.xgkick, x);
		if (!mVUregs.xgkick)
		{
			mVUinfo.doXGKICK = 1;
			mVUinfo.XGKICKPC = xPC;
		}
	}
	mVUregs.r = calcCycles(mVUregs.r, x);
}

// Helper: set xVar to 1 if VFreg1 and VFreg2 reference the same VF reg and
// any of the X/Y/Z/W components are touched by both. Ported from x86.
static __fi void cmpVFregs(microVFreg& VFreg1, microVFreg& VFreg2, bool& xVar)
{
	if (VFreg1.reg == VFreg2.reg)
	{
		if ((VFreg1.x && VFreg2.x) || (VFreg1.y && VFreg2.y)
		 || (VFreg1.z && VFreg2.z) || (VFreg1.w && VFreg2.w))
		{
			xVar = 1;
		}
	}
}

void mVUsetCycles(mV)
{
	mVUincCycles(mVU, mVUstall);

	// If upper Op && lower Op write to same VF reg: either make Lower skip its
	// VF write (noWriteVF) or mark it a NOP entirely when Lower has no other
	// side effects.
	if ((mVUregsTemp.VFreg[0] == mVUregsTemp.VFreg[1]) && mVUregsTemp.VFreg[0])
	{
		if (mVUregsTemp.r || mVUregsTemp.VI)
			mVUlow.noWriteVF = true;
		else
			mVUlow.isNOP = true;
	}

	// If Lower reads a VF reg that Upper writes, Upper's semantic output must
	// be visible to Lower → run Lower first (swapOps).
	if ((mVUlow.VF_read[0].reg || mVUlow.VF_read[1].reg) && mVUup.VF_write.reg)
	{
		cmpVFregs(mVUup.VF_write, mVUlow.VF_read[0], mVUinfo.swapOps);
		cmpVFregs(mVUup.VF_write, mVUlow.VF_read[1], mVUinfo.swapOps);
	}

	// If swapOps is set AND Upper also reads a VF reg that Lower writes,
	// snapshot the VF reg before Lower runs so Upper sees pre-Lower
	// state (backupVF).
	if (mVUinfo.swapOps && ((mVUup.VF_read[0].reg || mVUup.VF_read[1].reg) && mVUlow.VF_write.reg))
	{
		cmpVFregs(mVUlow.VF_write, mVUup.VF_read[0], mVUinfo.backupVF);
		cmpVFregs(mVUlow.VF_write, mVUup.VF_read[1], mVUinfo.backupVF);
	}

	mVUregs.VF[mVUregsTemp.VFreg[0]].x = tCycles(mVUregs.VF[mVUregsTemp.VFreg[0]].x, mVUregsTemp.VF[0].x);
	mVUregs.VF[mVUregsTemp.VFreg[0]].y = tCycles(mVUregs.VF[mVUregsTemp.VFreg[0]].y, mVUregsTemp.VF[0].y);
	mVUregs.VF[mVUregsTemp.VFreg[0]].z = tCycles(mVUregs.VF[mVUregsTemp.VFreg[0]].z, mVUregsTemp.VF[0].z);
	mVUregs.VF[mVUregsTemp.VFreg[0]].w = tCycles(mVUregs.VF[mVUregsTemp.VFreg[0]].w, mVUregsTemp.VF[0].w);

	mVUregs.VF[mVUregsTemp.VFreg[1]].x = tCycles(mVUregs.VF[mVUregsTemp.VFreg[1]].x, mVUregsTemp.VF[1].x);
	mVUregs.VF[mVUregsTemp.VFreg[1]].y = tCycles(mVUregs.VF[mVUregsTemp.VFreg[1]].y, mVUregsTemp.VF[1].y);
	mVUregs.VF[mVUregsTemp.VFreg[1]].z = tCycles(mVUregs.VF[mVUregsTemp.VFreg[1]].z, mVUregsTemp.VF[1].z);
	mVUregs.VF[mVUregsTemp.VFreg[1]].w = tCycles(mVUregs.VF[mVUregsTemp.VFreg[1]].w, mVUregsTemp.VF[1].w);

	mVUregs.VI[mVUregsTemp.VIreg]      = tCycles(mVUregs.VI[mVUregsTemp.VIreg], mVUregsTemp.VI);

	mVUregs.q      = tCycles(mVUregs.q,      mVUregsTemp.q);
	mVUregs.p      = tCycles(mVUregs.p,      mVUregsTemp.p);
	mVUregs.r      = tCycles(mVUregs.r,      mVUregsTemp.r);
	mVUregs.xgkick = tCycles(mVUregs.xgkick, mVUregsTemp.xgkick);
	memset(&mVUregsTemp, 0, sizeof(mVUregsTemp));
}

//------------------------------------------------------------------
// Flag-Pass Analysis (ported from x86 microVU_Flags.inl)
//------------------------------------------------------------------
// Scans forward through instructions to determine which pipeline flags
// (sFlag/mFlag/cFlag) the next block reads in its first ~4 instructions.
// Sets mVUregs.needExactMatch bits (1/2/4) so block lookup can require
// an exact pipeline-state match for correctness.

#define shortBranchPass() \
	{ \
		if ((branch == 3) || (branch == 4)) /* Branches */ \
		{ \
			_mVUflagPass(mVU, aBranchAddr, sCount + found, found, v); \
			if (branch == 3) /* Non-conditional Branch */ \
				break; \
			branch = 0; \
		} \
		else if (branch == 5) /* JR/JARL */ \
		{ \
			if (sCount + found < 4) \
				mVUregs.needExactMatch |= 7; \
			break; \
		} \
		else /* E-Bit End */ \
		{ \
			/* The successor ends the program, and mVUendProgram finalises the */ \
			/* flags into VI[REG_*_FLAG]. Without this the lookahead reports */ \
			/* "successor reads no flags" and this block elides the very FMAC */ \
			/* flag writes the E-bit will store, so the finalisation reads a */ \
			/* never-written ring instance (findFlagInst's all-(-1) -> slot 0). */ \
			/* eBitPass1 applies the same rule for an E-bit in the block being */ \
			/* compiled; the lookahead just never carried it across the edge. */ \
			mVU.needFlagFinalize = true; \
			break; \
		} \
	}

// Scan instructions at startPC and check if they read any pipeline flags.
// Uses pass4 (recPass=3) on each Upper/Lower op to accumulate needExactMatch bits.
void _mVUflagPass(mV, u32 startPC, u32 sCount, u32 found, std::vector<u32>& v)
{
	for (u32 i = 0; i < v.size(); i++)
	{
		if (v[i] == startPC)
			return; // Prevent infinite recursion
	}
	v.push_back(startPC);

	int oldPC = iPC;
	int oldBranch = mVUbranch;
	int aBranchAddr = 0;
	iPC = startPC / 4;
	mVUbranch = 0;
	u32 lastPC = iPC;
	for (int branch = 0; sCount < 4; sCount += found)
	{
		mVUregs.needExactMatch &= 7;
		incPC(1);
		// Going on to the next pair went round the end of micro memory.
		if (iPC < lastPC)
			mVU.chunk.wrapped = true;
		lastPC = iPC;
		mVUmarkRead(mVU);
		mVUopU(mVU, 3);
		found |= (mVUregs.needExactMatch & 8) >> 3;
		mVUregs.needExactMatch &= 7;
		if (curI & _Ebit_)
		{
			branch = 1;
		}
		if (curI & _Tbit_)
		{
			branch = 6;
		}
		if ((curI & _Dbit_) && doDBitHandling)
		{
			branch = 6;
		}
		if (!(curI & _Ibit_))
		{
			incPC(-1);
			mVUmarkRead(mVU);
			mVUopL(mVU, 3);
			incPC(1);
		}

		if (branch >= 2)
		{
			shortBranchPass();
		}
		else if (branch == 1)
		{
			branch = 2;
		}
		if (mVUbranch)
		{
			branch = ((mVUbranch > 8) ? (5) : ((mVUbranch < 3) ? 3 : 4));
			incPC(-1);
			aBranchAddr = branchAddr(mVU);
			incPC(1);
			mVUbranch = 0;
		}
		incPC(1);
		if ((mVUregs.needExactMatch & 7) == 7)
			break;
	}
	iPC = oldPC;
	mVUbranch = oldBranch;
	mVUregs.needExactMatch &= 7;
	setCode();
}

void mVUflagPass(mV, u32 startPC, u32 sCount = 0, u32 found = 0)
{
	std::vector<u32> v;
	_mVUflagPass(mVU, startPC, sCount, found, v);
}

// Checks if the first ~4 instructions of the successor block(s) read flags,
// and sets needExactMatch bits accordingly so block lookup requires exact state.
void mVUsetFlagInfo(mV)
{
	if (noFlagOpts)
	{
		mVUregs.needExactMatch = 0x7;
		mVUregs.flagInfo = 0x0;
		return;
	}
	if (mVUbranch <= 2) // B/BAL
	{
		incPC(-1);
		mVUflagPass(mVU, branchAddr(mVU));
		incPC(1);

		mVUregs.needExactMatch &= 0x7;
	}
	else if (mVUbranch <= 8) // Conditional Branch
	{
		incPC(-1); // Branch Taken
		mVUflagPass(mVU, branchAddr(mVU));
		int backupFlagInfo = mVUregs.needExactMatch;
		mVUregs.needExactMatch = 0;

		incPC(4); // Branch Not Taken
		mVUchunkNoteFallThrough(mVU, xPC);
		mVUflagPass(mVU, xPC);
		incPC(-3);

		mVUregs.needExactMatch |= backupFlagInfo;
		mVUregs.needExactMatch &= 0x7;
	}
	else // JR/JALR
	{
		if (!doConstProp || !mVUlow.constJump.isValid)
		{
			mVUregs.needExactMatch |= 0x7;
		}
		else
		{
			mVUflagPass(mVU, (mVUlow.constJump.regValue * 8) & (mVU.microMemSize - 8));
		}
		mVUregs.needExactMatch &= 0x7;
	}
}

//------------------------------------------------------------------
// VU0 spin-wait fast-forward
//------------------------------------------------------------------

// EE-handshake busy-wait loops — a conditional VI branch whose entire loop
// body is architectural NOPs — dominate VU0 execution in macro-handshake
// titles (UYA gameplay: 89% of all VU0 micro cycles are three such loops).
// While the spin condition holds, every iteration is bit-identical AND
// nothing can change the condition mid-grant (the EE thread is stalled
// inside Execute; only CTC2/interp writes the VI), so the whole remaining
// cycle grant can be consumed in one step: zero mVU.cycles and let
// mVUtestCycles' budget-exhaust path bank VU0.cycle += grant and park the
// VE-07 resume at this very block. The next grant re-enters the 3-insn
// condition check directly.
//
// Two recognized shapes (all non-branch slots must be exact NOP encodings,
// so no flags/Q/P/regs/XGKICK/E/M/D/T/I side effects exist by construction):
//   4-pair: {IBEQ/IBNE viA,viB,+N | NOP; NOP|NOP; B ->head |NOP; NOP|NOP}
//           (spins on fallthrough; branch-taken = loop exit)
//   2-pair: {IBEQ/IBNE viA,viB,->self | NOP; NOP|NOP}
//           (spins while taken; fallthrough = loop exit)
struct mVUSpinLoop
{
	bool found;
	bool exitOnEq; // loop-exit condition: VI[viA] == VI[viB] (else !=)
	u32 viA, viB;
};

static mVUSpinLoop mVUdetectSpinLoop(mV, u32 startPC)
{
	mVUSpinLoop r = {};
	if (!isVU0 || startPC + 32 > mVU.microMemSize)
		return r;
	const u32* mem = (const u32*)(mVU.regs().Micro + startPC);
	constexpr u32 upNOP = 0x000002FF, loNOP = 0x8000033C;
	if (mem[1] != upNOP || mem[2] != loNOP || mem[3] != upNOP)
		return r; // branch upper + delay-slot pair must be exact NOPs
	const u32 lo0 = mem[0];
	const u32 op = lo0 >> 25;
	const bool ibeq = (op == 0x28), ibne = (op == 0x29);
	if (!ibeq && !ibne)
		return r;
	r.viA = (lo0 >> 16) & 0x1F;
	r.viB = (lo0 >> 11) & 0x1F;
	const s32 imm11 = (s32)(lo0 << 21) >> 21;
	if (startPC + 8 + imm11 * 8 == (s32)startPC)
	{
		// 2-pair self-loop: spins while taken; exit on the opposite sense.
		r.found = true;
		r.exitOnEq = ibne;
		return r;
	}
	// 4-pair shape: fallthrough pair2 must be `B ->head` with NOP upper,
	// pair3 (its delay slot) all-NOP.
	const u32 lo2 = mem[4];
	if (mem[5] != upNOP || mem[6] != loNOP || mem[7] != upNOP)
		return r;
	if ((lo2 >> 25) != 0x20) // B
		return r;
	const s32 imm2 = (s32)(lo2 << 21) >> 21;
	if (startPC + 16 + 8 + imm2 * 8 != (s32)startPC)
		return r;
	r.found = true;
	r.exitOnEq = ibeq; // spins on fallthrough; taken (the branch sense) exits
	return r;
}

// Emitted at the very top of a spin block, ahead of mVUtestCycles: if the
// spin condition still holds, zero the cycle budget so mVUtestCycles takes
// its existing budget-exhaust exit (grant fully consumed, resume parked).
static void mVUemitSpinFF(mV, const mVUSpinLoop& spin)
{
	a64::Label noSpin;
	armAsm->Ldrh(a64::w9, mVUstateMem(offsetof(VURegs, VI) + spin.viA * sizeof(REG_VI)));
	if (spin.viB == 0)
		armAsm->Cmp(a64::w9, 0);
	else
	{
		armAsm->Ldrh(a64::w10, mVUstateMem(offsetof(VURegs, VI) + spin.viB * sizeof(REG_VI)));
		armAsm->Cmp(a64::w9, a64::w10);
	}
	armAsm->B(&noSpin, spin.exitOnEq ? a64::eq : a64::ne);
	armAsm->Str(a64::wzr, mVUfieldMem(mVU, &mVU.cycles));
	armAsm->Bind(&noSpin);
}

//------------------------------------------------------------------
// Cycle Test (emits code to check remaining cycles)
//------------------------------------------------------------------

// Test remaining cycles; if insufficient, hand the block to mVU.cycleBreak,
// which saves its state and exits to the dispatcher. Otherwise deduct cycles
// and continue into the block. Ported from x86 microVU_Compile.inl:449.
// Saving the pipeline state on the early exit is required so that a
// cycle-timeout block has one; without it, the block manager would see stale
// pState on re-entry and create a new variant.
//
// `blockSlot` is the placement slot that holds this block (VU1).
static void mVUtestCycles(mV, microFlagCycles& mFC, u32 blockSlot)
{
	iPC = mVUstartPC;

	const s8 mVUeeCycleRate = EECycleRate::GetEffective();
	if (isVU0 && mVUeeCycleRate != 0 && (!EmuConfig.Gamefixes.VUSyncHack || mVUeeCycleRate < 0))
	{
		switch (std::min(static_cast<int>(mVUeeCycleRate), static_cast<int>(mVUcycles)))
		{
			case -3: mVUcycles *= 2.0f;       break;
			case -2: mVUcycles *= 1.6666667f; break;
			case -1: mVUcycles *= 1.3333333f; break;
			case  1: mVUcycles /= 1.3f;       break;
			case  2: mVUcycles /= 1.8f;       break;
			case  3: mVUcycles /= 3.0f;       break;
			default: break;
		}
	}

	armAsm->Ldr(a64::w9, mVUfieldMem(mVU, &mVU.cycles));
	if (EmuConfig.Gamefixes.VUSyncHack)
		armAsm->Subs(a64::w9, a64::w9, mVUcycles);
	else
		armAsm->Subs(a64::w9, a64::w9, 1);

	// If (cycles - check) is non-negative, there is budget — skip the early exit.
	a64::Label skip;
	armAsm->B(&skip, a64::pl); // pl = N clear = non-negative

	// Early exit path: mVU.cycleBreak saves the pipeline state and exits.
	// It parks this block's hostEntry in mVU.resumeEntry — a budget break
	// resumes at this very block, the state saved there being this block's
	// entry state — so the next dispatch can skip mVUlookupProg (VE-07).
	//
	// What the stub cannot know stays here: the block pointer, the resume
	// PC, and the three flag operands, still picked by the getLastFlagInst
	// mVUendProgram's own exits use. mVUendProgram's compile-time work
	// comes with them — its mVUregs backup and restore bracket nothing at
	// isEbit 0, but the condition carry and the register flush do. Flushing
	// in front of the jump rather than behind the state copy also keeps a
	// live q0-q5 out of the stub's way, which the call ahead of it never did.
	mVUclearBranchCondCarry(mVU);
	mVU.regAlloc->flushAll();
	if (EmuConfig.Gamefixes.VUSyncHack || EmuConfig.Gamefixes.FullVU0SyncHack)
	{
		armAsm->Mov(a64::w9, mVUcycles);
		armAsm->Str(a64::w9, mVUstateMem(offsetof(VURegs, nextBlockCycles)));
	}
	// The block the break parks is the running placement's own: its entry
	// stub is what a resume has to go through.
	if (mVUrootRelative(mVU))
		mVUemitLoadSlot(mVU, a64::x0, a64::x9, blockSlot);
	else
		armMoveAddressToReg(a64::x0, &mVUpBlock->pState);
	mVUallocMFLAGa(mVU, gprT1, getLastFlagInst(mVUpBlock->pState, mFC.xMac, 1, 0));
	mVUallocCFLAGa(mVU, gprT2, getLastFlagInst(mVUpBlock->pState, mFC.xClip, 2, 0));
	armAsm->Mov(gprT3, getFlagReg(getLastFlagInst(mVUpBlock->pState, mFC.xStatus, 0, 0)));
	mVUemitPC(mVU, a64::w1, xPC);
	armEmitJmp(mVU.cycleBreak);

	armAsm->Bind(&skip);

	// Budget remains — deduct block cycles from mVU.cycles and fall through
	// into the block body. w9 still holds the Subs result from the test
	// above (the early-exit path never reaches here), so the deducted value
	// is derivable without reloading: under VUSyncHack it IS cycles -
	// mVUcycles; otherwise it's cycles - 1, one short of the full deduction.
	if (!EmuConfig.Gamefixes.VUSyncHack && mVUcycles != 1)
		armAsm->Sub(a64::w9, a64::w9, mVUcycles - 1);
	armAsm->Str(a64::w9, mVUfieldMem(mVU, &mVU.cycles));
}

//------------------------------------------------------------------
// Execute VU Instruction (Upper + Lower)
//------------------------------------------------------------------

#ifdef PCSX2_RECOMPILER_TESTS
u32 g_mvuPreloadPairCount = 0;
#endif

// Pre-populate NEON/GPR caches with VF/VI registers the next few ops will
// read. Ported from pcsx2/x86/microVU_Compile.inl:603-690. Runs once at
// the start of pass 2; iterates forward through mVUinfo until caches are
// nearly full, or an XGKICK / branch is encountered. Purely an
// optimization — skips pre-loaded regs on allocReg so subsequent ops
// reuse the cached data instead of re-loading from memory.
static void mvuPreloadRegisters(microVU& mVU, u32 endCount)
{
	static constexpr const int REQUIRED_FREE_NEON = 3;
	static constexpr const int REQUIRED_FREE_GPRS = 1;

	u32 vfs_loaded = 0;
	u32 vis_loaded = 0;

	for (int reg = 0; reg < mVU.regAlloc->getNeonCount(); reg++)
	{
		const int vf = mVU.regAlloc->getRegVF(reg);
		if (vf >= 0)
			vfs_loaded |= (1u << vf);
	}
	for (int reg = 0; reg < mVU.regAlloc->getGPRCount(); reg++)
	{
		const int vi = mVU.regAlloc->getRegVI(reg);
		if (vi >= 0)
			vis_loaded |= (1u << vi);
	}

	const u32 orig_pc = iPC;
	const u32 orig_code = mVU.code;
	int free_regs = mVU.regAlloc->getFreeNeonCount();
	int free_gprs = mVU.regAlloc->getFreeGPRCount();

	// The VF preloads are queued rather than emitted here so the loop below
	// can see two of them at once: VF[n] sits at 16n in the state block, so
	// a pair one register apart is a single Ldp. A queue entry per VF is
	// enough because vfs_loaded admits each at most once.
	u8 vfQueue[32];
	u32 vfQueued = 0;

	auto preloadVF = [&vfs_loaded, &free_regs, &vfQueue, &vfQueued](u8 reg)
	{
		if (free_regs <= REQUIRED_FREE_NEON || reg == 0 || (vfs_loaded & (1u << reg)) != 0)
			return;
		vfQueue[vfQueued++] = reg;
		vfs_loaded |= (1u << reg);
		free_regs--;
	};

	auto preloadVI = [&mVU, &vis_loaded, &free_gprs](u8 reg)
	{
		if (free_gprs <= REQUIRED_FREE_GPRS || reg == 0 || (vis_loaded & (1u << reg)) != 0)
			return;
		mVU.regAlloc->clearNeeded(mVU.regAlloc->allocGPR(reg));
		vis_loaded |= (1u << reg);
		free_gprs--;
	};

	auto canPreload = [&free_regs, &free_gprs]() {
		return (free_regs >= REQUIRED_FREE_NEON || free_gprs >= REQUIRED_FREE_GPRS);
	};

	for (u32 x = 0; x < endCount && canPreload(); x++)
	{
		incPC(1);

		const microOp* info = &mVUinfo;
		if (info->doXGKICK)
			break;

		for (u32 i = 0; i < 2; i++)
		{
			preloadVF(info->uOp.VF_read[i].reg);
			preloadVF(info->lOp.VF_read[i].reg);
			if (info->lOp.VI_read[i].used)
				preloadVI(info->lOp.VI_read[i].reg);
		}

		const microVFreg& uvfr = info->uOp.VF_write;
		if (uvfr.reg != 0 && (!uvfr.x || !uvfr.y || !uvfr.z || !uvfr.w))
			preloadVF(uvfr.reg);

		const microVFreg& lvfr = info->lOp.VF_write;
		if (lvfr.reg != 0 && (!lvfr.x || !lvfr.y || !lvfr.z || !lvfr.w))
			preloadVF(lvfr.reg);

		if (info->lOp.branch)
			break;

		// Stop at the block's true end. endCount is the whole micro-memory size
		// (microMemSize/8), not the block length — the analysis loop above only
		// clears + populates IRinfo.info[] for the block's own instructions and
		// breaks at isEOB. Without the matching isEOB break here, an E-bit-
		// terminated block (no lOp.branch) walks the preload past its own end
		// into info[] entries left over from a PRIOR compile, preloading VF/VI
		// the program never touches. Harmless at runtime (an unused reg load),
		// but it makes the emitted shape depend on compile history — non-
		// deterministic codegen that the persisted-JIT ABI digest must not see.
		// In a cold cache those stale entries read zero (reg 0 → skipped), so
		// this only suppresses the spurious warm-state preloads; the cold shape
		// (what the digest pins) is unchanged. Diverges from x86, which has the
		// same latent over-read but no on-disk cache that needs deterministic
		// emit. Mirrors the flagInfo "clear each compile" fix in mVUinitFirstPass.
		if (info->isEOB)
			break;
	}

	// Emitting the queue after the walk also moves the VF loads past the VI
	// ones the walk interleaves between them, which joins runs that were
	// split. Neither order is load-bearing: every one of these is a read of
	// block-entry state into a fresh slot, and the VI writebacks that can
	// land among them touch VURegs::VI, not VF.
	for (u32 i = 0; i < vfQueued; i++)
	{
		const int a = vfQueue[i];
		if (i + 1 < vfQueued)
		{
			const int b = vfQueue[i + 1];
			if (a - b == 1 || b - a == 1)
			{
				mVU.regAlloc->allocRegPair(a, b);
#ifdef PCSX2_RECOMPILER_TESTS
				g_mvuPreloadPairCount++;
#endif
				i++;
				continue;
			}
		}
		mVU.regAlloc->clearNeeded(mVU.regAlloc->allocReg(a));
	}

	iPC = orig_pc;
	mVU.code = orig_code;
}

__ri void doUpperOp(mV) { mVUopU(mVU, 1); mVUdivSet(mVU); }
__ri void doLowerOp(mV) { incPC(-1); mVUopL(mVU, 1); incPC(1); }
__ri void flushRegs(mV) { if (!doRegAlloc) mVU.regAlloc->flushAll(); }

void doIbit(mV)
{
	if (mVUup.iBit)
	{
		incPC(-1);
		if (EmuConfig.Gamefixes.IbitHack)
		{
			// mVUsetupRange leaves this word out of the range the program
			// compare covers, and mVUclear is range-aware, so a game that
			// rewrites the I immediate in place keeps running the block already
			// compiled for the old one. Read the constant from micro memory at
			// run time instead of baking it in. Left unclamped, like x86 — the
			// operand clamp at the use site covers it.
			mVUemitLoadCurI(mVU, gprT1, 0xFFFFFFFFu);
			armAsm->Str(gprT1, mVUstateMem(offsetof(VURegs, VI) + REG_I * sizeof(REG_VI)));
		}
		else
		{
			// Baking the immediate in clamped puts an exponent-255 one
			// permanently out of reach of the exact MAC U and O models, which
			// read the operand before the clamp. Every FMAC that consumes I
			// re-clamps it at the use site anyway (setupFtReg's slot is bound to
			// VF0, which checkVFClamp does not exempt), so at those models' mode
			// the constant goes in whole. VMAXi and VMINIi compare the raw bits,
			// as the interpreter does with the unclamped immediate.
			u32 tempI = curI;
			if (CHECK_VU_OVERFLOW(mVU.index) && !CHECK_VU_SIGN_OVERFLOW(mVU.index)
				&& ((curI & 0x7fffffff) >= 0x7f800000))
				tempI = (0x80000000 & curI) | 0x7f7fffff;

			armAsm->Mov(gprT1, tempI);
			armAsm->Str(gprT1, mVUstateMem(offsetof(VURegs, VI) + REG_I * sizeof(REG_VI)));
		}
		incPC(1);
	}
}

// Ported from x86 microVU_Compile.inl:doSwapOp — runs Lower before Upper, and
// when Upper reads a VF reg Lower writes, snapshots the pre-Lower VF value via
// an XOR-swap so Upper observes the original value.
static void doSwapOp(mV)
{
	if (mVUinfo.backupVF && !mVUlow.noWriteVF)
	{
		DevCon.WriteLn(Color_Green, "microVU%d: Backing Up VF Reg [%04x]", getIndex, xPC);

		// Alloc t1 = current value of Lower's VF_write reg (pre-Lower).
		const a64::VRegister t1 = mVU.regAlloc->allocReg(mVUlow.VF_write.reg);
		const a64::VRegister t2 = mVU.regAlloc->allocReg();
		armAsm->Mov(t2.V16B(), t1.V16B()); // t2 = pre-Lower value
		mVU.regAlloc->clearNeeded(t1);

		mVUopL(mVU, 1); // Lower writes new value to VF_write

		// XOR-swap: t2 gets new value, VF_write reg (via t3) gets old value,
		// so Upper sees the pre-Lower state.
		const a64::VRegister t3 = mVU.regAlloc->allocReg(mVUlow.VF_write.reg, mVUlow.VF_write.reg, 0xf, false);
		armAsm->Eor(t2.V16B(), t2.V16B(), t3.V16B());
		armAsm->Eor(t3.V16B(), t3.V16B(), t2.V16B());
		armAsm->Eor(t2.V16B(), t2.V16B(), t3.V16B());
		mVU.regAlloc->clearNeeded(t3);

		incPC(1);
		doUpperOp(mVU); // Upper reads VF_write reg with old value

		// Write the new value (held in t2) back to VF_write reg.
		const a64::VRegister t4 = mVU.regAlloc->allocReg(-1, mVUlow.VF_write.reg, 0xf);
		armAsm->Mov(t4.V16B(), t2.V16B());
		mVU.regAlloc->clearNeeded(t4);
		mVU.regAlloc->clearNeeded(t2);
	}
	else
	{
		mVUopL(mVU, 1);
		incPC(1);
		flushRegs(mVU);
		doUpperOp(mVU);
	}
}

// Runtime D-bit handler: if VU0/VU1 FBRST has the D-interrupt bit set, raise
// VPU_STAT and INTCINTERRUPT flags, end the program, otherwise fall through.
// Mirrors x86 microVU_Compile.inl:560-576.
static void mVUDoDBit(microVU& mVU, microFlagCycles* mFC)
{
	// Flush regalloc before the conditional skip — mVUDTendProgram's internal
	// flushAll emits the stores INSIDE the branch, so the silent path would
	// otherwise drop dirty regs (the lower op of the D-bit pair). Same pattern
	// as the branch-side D-bit handler in microVU_Branch-arm64.inl:540.
	mVU.regAlloc->flushAll(false);

	a64::Label noDBit;
	armMoveAddressToReg(a64::x8, (mVU.index && THREAD_VU1)
		? (void*)&vu1Thread.vuFBRST : (void*)&VU0.VI[REG_FBRST].UL);
	armAsm->Ldr(a64::w9, a64::MemOperand(a64::x8));
	armAsm->Tst(a64::w9, isVU1 ? 0x400 : 0x4);
	armAsm->B(&noDBit, a64::eq);

	if (!isVU1 || !THREAD_VU1)
	{
		armMoveAddressToReg(a64::x8, &VU0.VI[REG_VPU_STAT].UL);
		armAsm->Ldr(a64::w9, a64::MemOperand(a64::x8));
		armAsm->Orr(a64::w9, a64::w9, isVU1 ? 0x200 : 0x2);
		armAsm->Str(a64::w9, a64::MemOperand(a64::x8));

		armAsm->Ldr(a64::w9, mVUstateMem(offsetof(VURegs, flags)));
		armAsm->Orr(a64::w9, a64::w9, VUFLAG_INTCINTERRUPT);
		armAsm->Str(a64::w9, mVUstateMem(offsetof(VURegs, flags)));
	}

	incPC(1);
	mVUDTendProgram(mVU, mFC, 1);
	incPC(-1);

	armAsm->Bind(&noDBit);
}

// Runtime T-bit handler. Same pattern as mVUDoDBit but tests the T bit.
// Mirrors x86 microVU_Compile.inl:578-595.
static void mVUDoTBit(microVU& mVU, microFlagCycles* mFC)
{
	// Flush regalloc before the conditional skip — mVUDTendProgram's internal
	// flushAll emits the stores INSIDE the branch, so the silent path would
	// otherwise drop dirty regs (the lower op of the T-bit pair). Same pattern
	// as the branch-side T-bit handler in microVU_Branch-arm64.inl:569.
	mVU.regAlloc->flushAll(false);

	a64::Label noTBit;
	armMoveAddressToReg(a64::x8, (mVU.index && THREAD_VU1)
		? (void*)&vu1Thread.vuFBRST : (void*)&VU0.VI[REG_FBRST].UL);
	armAsm->Ldr(a64::w9, a64::MemOperand(a64::x8));
	armAsm->Tst(a64::w9, isVU1 ? 0x800 : 0x8);
	armAsm->B(&noTBit, a64::eq);

	if (!isVU1 || !THREAD_VU1)
	{
		armMoveAddressToReg(a64::x8, &VU0.VI[REG_VPU_STAT].UL);
		armAsm->Ldr(a64::w9, a64::MemOperand(a64::x8));
		armAsm->Orr(a64::w9, a64::w9, isVU1 ? 0x400 : 0x4);
		armAsm->Str(a64::w9, a64::MemOperand(a64::x8));

		armAsm->Ldr(a64::w9, mVUstateMem(offsetof(VURegs, flags)));
		armAsm->Orr(a64::w9, a64::w9, VUFLAG_INTCINTERRUPT);
		armAsm->Str(a64::w9, mVUstateMem(offsetof(VURegs, flags)));
	}

	incPC(1);
	mVUDTendProgram(mVU, mFC, 1);
	incPC(-1);

	armAsm->Bind(&noTBit);
}

void mVUexecuteInstruction(mV)
{
	if (mVUlow.isNOP)
	{
		incPC(1);
		doUpperOp(mVU);
		flushRegs(mVU);
		doIbit(mVU);
	}
	else if (!mVUinfo.swapOps)
	{
		incPC(1);
		doUpperOp(mVU);
		flushRegs(mVU);
		doLowerOp(mVU);
	}
	else
	{
		doSwapOp(mVU);
	}
	flushRegs(mVU);
}

//------------------------------------------------------------------
// Init helpers
//------------------------------------------------------------------

__fi void startLoop(mV)
{
	memset(&mVUinfo, 0, sizeof(mVUinfo));
	memset(&mVUregsTemp, 0, sizeof(mVUregsTemp));
}

__fi void mVUinitConstValues(microVU& mVU)
{
	for (int i = 0; i < 16; i++)
	{
		mVUconstReg[i].isValid  = 0;
		mVUconstReg[i].regValue = 0;
	}
	mVUconstReg[15].isValid = mVUregs.vi15v;
	mVUconstReg[15].regValue = mVUregs.vi15v ? mVUregs.vi15 : 0;
}

__fi void mVUinitFirstPass(mV, uptr pState, u8* thisPtr)
{
	mVUstartPC = iPC;
	mVUbranch  = 0;
	mVUcount   = 0;
	mVUcycles  = 0;
	mVU.p      = 0;
	mVU.q      = 0;

	if ((uptr)&mVUregs != pState)
		memcpy((u8*)&mVUregs, (u8*)pState, sizeof(microRegInfo));
	if ((uptr)&mVU.prog.lpState != pState)
		memcpy((u8*)&mVU.prog.lpState, (u8*)pState, sizeof(microRegInfo));

	mVUblock.x86ptrStart = thisPtr;
	// hostEntry mirrors x86ptrStart: the JIT stores its code-cache slot in both.
	// The indirection is kept so an alternate code source can repoint hostEntry
	// at a prepared block without disturbing the code-cache slot tracking.
	mVUblock.hostEntry = thisPtr;
	mVUblock.extent = 0; // set by mVUcompile when the block's code is done

	// Create block manager if needed, then add this block. Both conditions are
	// invariant violations — the caller (mVUcompile) unconditionally proceeds
	// into the first-pass loop and dereferences mVUpBlock, so a bare return
	// here would just defer a NULL/stale deref into UB. Fail fast instead.
	pxAssertRel(mVU.prog.cur, "microVU: mVUinitFirstPass with NULL mVU.prog.cur");
	blockCreate(mVUstartPC / 2);
	mVUpBlock = mVUblocks[mVUstartPC / 2]->add(mVU, &mVUblock);
	pxAssertRel(mVUpBlock, "microVU: mVUpBlock NULL after blockManager::add");
	// Register this block (manager copy + host entry) with the VU program-cache
	// recorder so the emitted code can be persisted and reloaded across runs.
	mVUPersist::OnBlockCompiled(mVU, mVUpBlock, thisPtr, mVUstartPC * 4);
	mVUregs.needExactMatch = (mVUpBlock->pState.blockType) ? 7 : 0;
	mVU.needFlagFinalize = false; // compile-scoped; see microVU-arm64.h
	mVUregs.blockType = 0;
	mVUregs.viBackUp  = 0;
	mVUregs.flagInfo  = 0; // Must be cleared each compile: mVUsetFlags OR-updates
	                       // flagInfo at end of compile, so stale bits accumulate
	                       // across blocks, making every compile hash to a new
	                       // pipeline state and create a new variant.
	mVUsFlagHack = CHECK_VU_FLAGHACK;

	mVUinitConstValues(mVU);
}

__fi void mVUcheckBadOp(mV)
{
	if (mVUinfo.isBadOp && mVU.code != 0x8000033c)
	{
		mVUinfo.isEOB = true;
		DevCon.Warning("microVU Warning: Block contains an illegal opcode...");
	}
}

__fi void eBitPass1(mV, int& branch)
{
	if (mVUregs.blockType != 1)
	{
		branch = 1;
		mVUup.eBit = true;
	}
}

__fi void branchWarning(mV)
{
	incPC(-2);
	if (mVUup.eBit && mVUbranch)
	{
		incPC(2);
		mVUlow.isNOP = true;
	}
	else
		incPC(2);

	if (mVUinfo.isBdelay && !mVUlow.evilBranch)
	{
		if (mVUlow.VI_write.reg && mVUlow.VI_write.used && !mVUlow.readFlags)
		{
			mVUlow.backupVI = true;
			mVUregs.viBackUp = mVUlow.VI_write.reg;
		}
	}
}

__ri void eBitWarning(mV)
{
	incPC(2);
	if (curI & _Ebit_)
		mVUregs.blockType = 1;
	incPC(-2);
}

// Whether the block compiler gives packed adds the PS2's adder. At clamp mode
// 4 every add has it. Under IbitHack the limit's constant is read from micro
// memory when the block runs, so it cannot decide what is compiled.
static __fi bool mVUwantPackedAdds(mV)
{
	return !CHECK_VU_EXACT(mVU.index) && !EmuConfig.Gamefixes.IbitHack;
}

// Marks the block's packed adds and sets packLimit for its successors
// (VuPackedAdd.h).
static void mVUfindPackedAdds(mV, u32 startPC, u32 pairs)
{
	mVUregs.packLimit = 0;
	if (!mVUwantPackedAdds(mVU))
		return;
	const u32 memPairs = mVU.microMemSize / 8;
	mVUregs.packLimit = mVU.packedAdds.Find({reinterpret_cast<const u32*>(mVU.regs().Micro), memPairs, startPC / 8, pairs,
		mVUpBlock->pState.blockType != 0, mVUpBlock->pState.packLimit != 0, mVU.chunk.readMark});
	for (const u32 i : mVU.packedAdds.Adds())
		mVU.prog.IRinfo.info[(startPC / 8 + i) & (memPairs - 1)].uOp.packedAdd = true;
}

void mVUdebugPrintBlocks(mV, bool isEndPC) {}

// Hands this block's first-pass decisions to vu-aot: its validator (pcsx2-vurunner
// --vuaot-ir, vu-aot unit tests) and the tiers that compile the block in
// microVU's place. Called once per compile, after mVUsetFlags and
// mVUoptimizePipeState, before the second pass can overwrite IRinfo by
// compiling a successor. Emits nothing; only built when a hook wants it.
static void mVUbuildBlockTrace(microVU& mVU, u32 startPC, vuaot::MvuBlockTrace& t)
{
	t.vuIndex = mVU.index;
	t.startPC = startPC;
	std::memcpy(t.entryState, &mVUpBlock->pState, sizeof(t.entryState));
	std::memcpy(t.endState, &mVUregs, sizeof(t.endState));
	t.count = mVUcount;
	t.cycles = mVUcycles;
	t.flagHack = mVUsFlagHack ? 1 : 0;
	t.needFlagFinalize = mVU.needFlagFinalize ? 1 : 0;
	const auto vf = [](const microVFreg& r) {
		vuaot::MvuVFRegTrace o;
		o.reg = r.reg; o.x = r.x; o.y = r.y; o.z = r.z; o.w = r.w;
		return o;
	};
	u32 w = mVUstartPC;
	for (u32 i = 0; i < mVUcount; i++)
	{
		const microOp& o = mVU.prog.IRinfo.info[w / 2];
		vuaot::MvuOpTrace x;
		x.pc = (w / 2) * 8;
		x.stall = o.stall;
		x.isBadOp = o.isBadOp; x.isEOB = o.isEOB; x.isBdelay = o.isBdelay;
		x.swapOps = o.swapOps; x.backupVF = o.backupVF;
		x.doXGKICK = o.doXGKICK; x.doDivFlag = o.doDivFlag; x.XGKICKPC = o.XGKICKPC;
		x.readQ = o.readQ; x.writeQ = o.writeQ; x.readP = o.readP; x.writeP = o.writeP;
		x.sFlag = {o.sFlag.doFlag, o.sFlag.doNonSticky, o.sFlag.write, o.sFlag.lastWrite, o.sFlag.read};
		x.mFlag = {o.mFlag.doFlag, o.mFlag.doNonSticky, o.mFlag.write, o.mFlag.lastWrite, o.mFlag.read};
		x.cFlag = {o.cFlag.doFlag, o.cFlag.doNonSticky, o.cFlag.write, o.cFlag.lastWrite, o.cFlag.read};
		x.eBit = o.uOp.eBit; x.iBit = o.uOp.iBit; x.mBit = o.uOp.mBit; x.tBit = o.uOp.tBit; x.dBit = o.uOp.dBit;
		x.packedAdd = o.uOp.packedAdd;
		x.uVFwrite = vf(o.uOp.VF_write); x.uVFread0 = vf(o.uOp.VF_read[0]); x.uVFread1 = vf(o.uOp.VF_read[1]);
		x.lVFwrite = vf(o.lOp.VF_write); x.lVFread0 = vf(o.lOp.VF_read[0]); x.lVFread1 = vf(o.lOp.VF_read[1]);
		x.VIwriteReg = o.lOp.VI_write.reg; x.VIwriteUsed = o.lOp.VI_write.used;
		x.VIread0Reg = o.lOp.VI_read[0].reg; x.VIread0Used = o.lOp.VI_read[0].used;
		x.VIread1Reg = o.lOp.VI_read[1].reg; x.VIread1Used = o.lOp.VI_read[1].used;
		x.constJumpValid = o.lOp.constJump.isValid; x.constJumpValue = o.lOp.constJump.regValue;
		x.branch = o.lOp.branch; x.kickcycles = o.lOp.kickcycles;
		x.badBranch = o.lOp.badBranch; x.evilBranch = o.lOp.evilBranch; x.isNOP = o.lOp.isNOP;
		x.isFSSET = o.lOp.isFSSET; x.noWriteVF = o.lOp.noWriteVF; x.backupVI = o.lOp.backupVI;
		x.memReadIs = o.lOp.memReadIs; x.memReadIt = o.lOp.memReadIt; x.readFlags = o.lOp.readFlags;
		x.isMemWrite = o.lOp.isMemWrite; x.isKick = o.lOp.isKick;
		t.ops.push_back(x);
		w = (w + 2) & mVU.progMemMask;
	}
}

// vu-aot region callbacks: microVU's block manager and compile entry, for a
// region that registers its nodes as microVU blocks and leaves through
// microVU blocks.
static microVU& mVUbyIndex(u32 vu) { return vu ? microVU1 : microVU0; }

static void* vuAotSearchBlock(u32 vu, u32 pc, const u8* key)
{
	microVU& mVU = mVUbyIndex(vu);
	pc &= mVU.microMemSize - 8;
	if (!mVUblocks[pc / 8])
		return nullptr;
	alignas(16) microRegInfo k;
	std::memcpy(&k, key, sizeof(k));
	return mVUblocks[pc / 8]->search(mVU, &k);
}

static void* vuAotAddBlock(u32 vu, u32 pc, const u8* key)
{
	microVU& mVU = mVUbyIndex(vu);
	pc &= mVU.microMemSize - 8;
	alignas(16) microBlock b;
	std::memset(&b, 0, sizeof(b));
	std::memcpy(&b.pState, key, sizeof(b.pState));
	blockCreate(pc / 8);
	return mVUblocks[pc / 8]->add(mVU, &b);
}

static void vuAotSetBlockEntry(void* block, void* entry)
{
	microBlock* b = static_cast<microBlock*>(block);
	b->x86ptrStart = static_cast<u8*>(entry);
	b->extent = 0; // vu-aot's code; its size is not recorded
	b->hostEntry = entry;
}

static void* vuAotBlockEntry(void* block) { return static_cast<microBlock*>(block)->hostEntry; }

static void* vuAotFetchBlock(u32 vu, u32 pc, const u8* key)
{
	microVU& mVU = mVUbyIndex(vu);
	alignas(16) microRegInfo k;
	std::memcpy(&k, key, sizeof(k));
	return mVUblockFetch(mVU, pc & (mVU.microMemSize - 8), reinterpret_cast<uptr>(&k));
}

static void vuAotAddRange(u32 vu, u32 startPC, u32 lastPC)
{
	microVU& mVU = mVUbyIndex(vu);
	// mVUcompile's own calls for a block: the start, a wrap past the end of
	// micro memory, the end after the last pair.
	mVUsetupRange(mVU, startPC, true);
	for (u32 pc = startPC; pc != lastPC; pc = (pc + 8) & (mVU.microMemSize - 8))
	{
		if (pc + 8 == mVU.microMemSize)
		{
			mVUsetupRange(mVU, mVU.microMemSize, false);
			mVUsetupRange(mVU, 0, true);
		}
	}
	mVUsetupRange(mVU, (lastPC + 8) & (mVU.microMemSize - 8), false);
}

// normJumpCompile from after its mVUsetupBranch, for a vu-aot region's block:
// the region has already left microVU's boundary state in place and the
// target in mVU.branch. Mirrors normJumpCompile's non-evil, non-E-bit path.
static void vuAotEmitJumpTail(u32 vu, void* block, const u8* endKey)
{
	microVU& mVU = mVUbyIndex(vu);
	microBlock* blk = static_cast<microBlock*>(block);
	std::memcpy(&blk->pStateEnd, endKey, sizeof(microRegInfo));
	if (!blk->jumpCache)
		blk->jumpCache = mVUnewJumpTable(mVU);

	mVUldrField(mVU, RWARG1, &mVU.branch);
	// The node's block of the placement now running, from its slot.
	if (mVUrootRelative(mVU))
	{
		mVUemitLoadSlot(mVU, RXARG2, a64::x8, mVUchunkBlockSlot(mVU, blk));
		if (!doJumpCaching)
			armAsm->Add(RXARG2, RXARG2, offsetof(microBlock, pStateEnd));
	}
	else if (doJumpCaching)
		armMoveAddressToReg(RXARG2, blk);
	else
		armMoveAddressToReg(RXARG2, &blk->pStateEnd);

	if (doJumpCaching && !doJumpAsSameProgram)
	{
		a64::Label slowPath;
		armAsm->Str(RWARG1, mVUstateMem(offsetof(VURegs, start_pc)));
		armAsm->Ldr(a64::x8, a64::MemOperand(RXARG2, offsetof(microBlock, jumpCache)));
		armAsm->Add(a64::x9, a64::x0, a64::Operand(a64::x0, a64::LSL, 1));
		armAsm->Add(a64::x8, a64::x8, a64::x9);
		armAsm->Ldr(a64::x10, a64::MemOperand(a64::x8, offsetof(microJumpCache, prog)));
		armMoveAddressToReg(a64::x11, &mVU.prog.quick[0].prog);
		armAsm->Lsl(a64::x12, a64::x0, 1);
		armAsm->Ldr(a64::x11, a64::MemOperand(a64::x11, a64::x12));
		armAsm->Cmp(a64::x10, a64::x11);
		armAsm->B(&slowPath, a64::ne);
		armAsm->Ldr(a64::x10, a64::MemOperand(a64::x8, offsetof(microJumpCache, hostEntry)));
		armAsm->Cbz(a64::x10, &slowPath);
		armAsm->Br(a64::x10);
		armAsm->Bind(&slowPath);
	}

	mVUbackupRegs(mVU);
	if (!mVU.index)
		armEmitCall((void*)(void (*)())mVUcompileJIT<0>);
	else
		armEmitCall((void*)(void (*)())mVUcompileJIT<1>);
	mVUrestoreRegs(mVU);

	a64::Label validBlock;
	armAsm->Cbnz(a64::x0, &validBlock);
	mVUcompileFailedFlagBackup(mVU);
	armEmitJmp(mVU.exitFunct);
	armAsm->Bind(&validBlock);
	armAsm->Br(a64::x0);
}

// A region node's two placement slots: its block object, then microVU's own
// code for the block (0 until a bail compiles it).
static u32 vuAotAddNodeSlots(u32 vu, void* block)
{
	microVU& mVU = mVUbyIndex(vu);
	const u32 n = mVUchunkAddSlot(mVU, static_cast<microBlock*>(block), nullptr, 0, nullptr);
	mVUchunkAddDataSlot(mVU, mVUslotZero);
	return n;
}

static u32 vuAotAddProgramSlot(u32 vu)
{
	return mVUchunkAddDataSlot(mVUbyIndex(vu), mVUslotProgram);
}

// microVU's own code for a block a vu-aot region holds, in the copy of the
// routine that is running. The block manager keeps the region's entry;
// mVUcompile finds that block and compiles into it without replacing the
// entry. The node's second slot caches the code for the next bail.
static void* vuAotBailTarget(u32 vu, u64* pair, u32 pairOff, void* program)
{
	microVU& mVU = mVUbyIndex(vu);
	if (pair[1])
		return reinterpret_cast<void*>(pair[1]);
	microBlock* const blk = reinterpret_cast<microBlock*>(pair[0]);
	const u32 pc = (((mVU.place & 0x7ff) + pairOff) & 0x7ff) * 8;
	mVUvuAotOnBail();
	alignas(16) microRegInfo k;
	std::memcpy(&k, &blk->pState, sizeof(k));
	// The region's code can be running under a program that is not
	// mVU.prog.cur (a jump cache hit enters another program's blocks without
	// updating it), and mVUcompile files the block, its range and its
	// successors under mVU.prog.cur.
	microProgram* const savedCur = mVU.prog.cur;
	mVU.prog.cur = static_cast<microProgram*>(program);
	mVUopenCodeCache(mVU);
	vuaot::g_vuAotShadowCompile = true;
	void* v = mVUcompile(mVU, pc & (mVU.microMemSize - 8), reinterpret_cast<uptr>(&k));
	vuaot::g_vuAotShadowCompile = false;
	pair[1] = reinterpret_cast<u64>(v);
	mVUcloseCodeCache(mVU);
	mVU.prog.cur = savedCur;
	return v;
}

//------------------------------------------------------------------
// Hand-written loops (vuaot/VuAotKernels.h)
//------------------------------------------------------------------

// Whether the block at `startPC` starts a loop that has a routine. The words
// that decide it are on both sides of the block, and join the program's ranges
// and the chunk's read set.
static bool mVUfindLoop(microVU& mVU, u32 startPC, u32 guestPairs, vuaot::kernels::LoopEntry& loop)
{
	if (!isVU1 || !mVUvuAotLoopsOn())
		return false;
	vuaot::kernels::PairRange read;
	const bool found = vuaot::kernels::FindLoop(reinterpret_cast<const u32*>(mVU.regs().Micro), mVU.microMemSize / 8,
		startPC / 8, guestPairs, loop, read);
	if (read.end)
	{
		vuAotAddRange(1, read.first * 8, (read.end - 1) * 8);
		std::fill(mVU.chunk.readMark + read.first * 2, mVU.chunk.readMark + read.end * 2, u8{1});
	}
	return found;
}

// What has to be left of the cycle budget when the loop is done: enough that
// no pass, compiled or skipped, is where the program stops.
static s32 mVUloopReserve(const vuaot::kernels::LoopEntry& loop, u32 blockCycles)
{
	return static_cast<s32>(std::max(blockCycles, loop.passCycles)) + 1;
}

// Called by generated code: takes the loop further in VU1's boundary state. The
// caller has saved qmmPQ in its place in neonBackup and loads it again after.
static void mVUrunLoop(u32 argument, s32 reserve)
{
	microVU& mVU = microVU1;
	mVU.cycles -= vuaot::kernels::Run(argument, mVU.regs(), mVU.cycles - reserve,
		reinterpret_cast<float*>(&mVU.neonBackup[qmmPQ.GetCode()][0]));
}

// Emits the call of a loop's routine, in front of the cycle test of the block
// that starts the loop. All state is in memory there but qmmPQ, and the block
// loads the clamp bounds itself. A short visit pays the first three
// instructions.
static void mVUemitLoopCall(microVU& mVU, const vuaot::kernels::LoopEntry& loop, u32 argument)
{
	a64::Label skip;
	armAsm->Ldrh(a64::w9, mVUstateMem(offsetof(VURegs, VI) + loop.viCount * sizeof(REG_VI)));
	armAsm->Cmp(a64::w9, loop.minPasses);
	armAsm->B(&skip, a64::lo);
	armAsm->Str(qmmPQ, mVUneonBackupMem(qmmPQ.GetCode()));
	armAsm->Mov(a64::w0, argument);
	armAsm->Mov(a64::w1, mVUloopReserve(loop, mVUcycles));
	armEmitCall(reinterpret_cast<const void*>(&mVUrunLoop));
	armAsm->Ldr(qmmPQ, mVUneonBackupMem(qmmPQ.GetCode()));
	armAsm->Bind(&skip);

	mVU.chunk.droppedSticky = true;
	mVUvuAotOnBodyPlaced(mVU, true);
}

static vuaot::MvuEmitEnv mVUbuildEmitEnv(microVU& mVU)
{
	vuaot::MvuEmitEnv e;
	const u8* base = reinterpret_cast<const u8*>(&mVU.macFlag[0]);
	e.vuIndex = mVU.index;
	e.offDivFlag = static_cast<s32>(reinterpret_cast<const u8*>(&mVU.divFlag) - base);
	e.offVIbackup = static_cast<s32>(reinterpret_cast<const u8*>(&mVU.VIbackup) - base);
	e.offVIxgkick = static_cast<s32>(reinterpret_cast<const u8*>(&mVU.VIxgkick) - base);
	e.offBranch = static_cast<s32>(reinterpret_cast<const u8*>(&mVU.branch) - base);
	e.offNeonBackup = static_cast<s32>(reinterpret_cast<const u8*>(&mVU.neonBackup[0][0]) - base);
	e.xgkickFn = reinterpret_cast<const void*>(&mVU_XGKICK_);
	e.vifTop = &mVU.getVifRegs().top;
	e.vifItop = &mVU.getVifRegs().itop;
	e.clampOverflow = CHECK_VU_OVERFLOW(mVU.index);
	e.clampExtra = CHECK_VU_EXTRA_OVERFLOW(mVU.index);
	e.clampSign = CHECK_VU_SIGN_OVERFLOW(mVU.index);
	e.clampExact = CHECK_VU_EXACT(mVU.index);
	e.softwareFlush = mVUneedsSoftwareFlush(mVU);
	e.xgkickHack = CHECK_XGKICKHACK;
	e.ibitHack = EmuConfig.Gamefixes.IbitHack;
	e.packedAdds = mVUwantPackedAdds(mVU);
	e.overflowHack = CHECK_VUOVERFLOWHACK;
	e.addSubHack = CHECK_VUADDSUBHACK;
	e.flagHack = mVUsFlagHack;
	e.vuSyncHack = EmuConfig.Gamefixes.VUSyncHack || EmuConfig.Gamefixes.FullVU0SyncHack;
	e.offCycles = static_cast<s32>(reinterpret_cast<const u8*>(&mVU.cycles) - base);
	e.cycleBreak = mVU.cycleBreak;
	e.rootBlock = mVUpBlock;
	e.rootPC = mVU.compileRoot;
	e.offPlace = static_cast<s32>(reinterpret_cast<const u8*>(&mVU.place) - base);
	e.offPlaceSlots = static_cast<s32>(reinterpret_cast<const u8*>(&mVU.placeSlots) - base);
	e.offBails = static_cast<s32>(reinterpret_cast<const u8*>(&mVU.vuAotBails[0]) - base);
	e.placeWord = mVUplaceWord(mVU.compileRoot, mVU.chunk.slotBase);
	e.addNodeSlots = &vuAotAddNodeSlots;
	e.addProgramSlot = &vuAotAddProgramSlot;
	e.searchBlock = &vuAotSearchBlock;
	e.addBlock = &vuAotAddBlock;
	e.setBlockEntry = &vuAotSetBlockEntry;
	e.blockEntry = &vuAotBlockEntry;
	e.fetchBlock = &vuAotFetchBlock;
	e.addRange = &vuAotAddRange;
	e.clearLpState = mVU.index ? reinterpret_cast<const void*>(&mVU1clearlpStateJIT) : reinterpret_cast<const void*>(&mVU0clearlpStateJIT);
	e.endFlagsB = mVU.endProgramFlagsB;
	e.exitEBit = mVUexitEBit(mVU);
	e.vpuStat = &VU0.VI[REG_VPU_STAT].UL;
	e.threadVU1 = THREAD_VU1;
	e.emitJumpTail = &vuAotEmitJumpTail;
	e.bailTarget = &vuAotBailTarget;
	e.vuMemPinned = !mVU.cop2;
	e.runLoop = (isVU1 && mVUvuAotLoopsOn()) ? &mVUrunLoop : nullptr;
	return e;
}

//------------------------------------------------------------------
// Main Compile Function
//------------------------------------------------------------------

// Marks a compile of VU1 code for the vu-aot live tier, which drops its
// per-compile analysis state when the outermost one returns. Inert (two
// branches at compile time, nothing emitted) with the tier off.
struct mVUvuAotCompileScope
{
	microVU& mVU;
	explicit mVUvuAotCompileScope(microVU& m) : mVU(m) { mVUvuAotCompileBegin(mVU); }
	~mVUvuAotCompileScope() { mVUvuAotCompileEnd(mVU); }
};

// Records how far the block's compile moved the code cursor (microBlock::extent).
// Compile-time only. Skipped when the block manager kept an older block for this
// state, or vu-aot pointed the block at code of its own.
static void mVUrecordExtent(microBlock* block, u8* thisPtr, u32 guestPairs)
{
	if (block && block->x86ptrStart == thisPtr)
		block->extent = mVUBlockExtent::Make(static_cast<size_t>(armGetCurrentCodePointer() - thisPtr), guestPairs);
}

// One mVUcompile call. The outermost one opens a chunk: its start
// address is the root every block compiled inside it measures from, and its
// slots are the next free ones.
struct mVUchunkScope
{
	microVU& mVU;
	mVUchunkScope(microVU& m, u32 startPC)
		: mVU(m)
	{
		if (mVU.compileDepth++ == 0)
		{
			mVU.compileRoot = startPC;
			mVU.packedAdds.Reset();
			mVU.chunk.blocks.clear();
			mVU.chunk.slots.clear();
			mVU.chunk.slotBase = mVU.placeSlotsUsed;
			if (mVUrootRelative(mVU))
				mVUchunkBegin(mVU);
		}
	}
	~mVUchunkScope()
	{
		if (--mVU.compileDepth == 0 && mVUrootRelative(mVU))
		{
			mVUchunkEnd(mVU);
		}
	}
};

static microOpenBlock& mVUopenBlock(microVU& mVU)
{
	if (mVU.openCount == mVU.openBlocks.size())
		mVU.openBlocks.push_back(std::make_unique<microOpenBlock>());
	microOpenBlock& open = *mVU.openBlocks[mVU.openCount++];
	open.block = nullptr;
	open.follows = false;
	open.taken = false;
	open.takenDone = false;
	return open;
}

// Emits one block and leaves it open, the last in mVU.openBlocks, with the
// blocks its branch leads to that are still to be compiled. fallsThrough: the
// code in front of it runs straight into it, is already in the chunk, and goes
// around the entry stub.
static u8* mVUcompileBlock(microVU& mVU, u32 startPC, uptr pState, bool fallsThrough)
{
	microOpenBlock& open = mVUopenBlock(mVU);
	microFlagCycles mFC;
	a64::Label body;
	if (fallsThrough && mVUrootRelative(mVU))
		armAsm->B(&body);
	u8* thisPtr = armGetCurrentCodePointer();

	const u32 endCount = (((microRegInfo*)pState)->blockType) ? 1 : (mVU.microMemSize / 8);

	// === First Pass (Analysis) ===
	iPC = startPC / 4;
	mVUsetupRange(mVU, startPC, 1);
	mVU.regAlloc->reset(false);
	mVUclearBranchCondCarry(mVU);
	mVUinitFirstPass(mVU, pState, thisPtr);
	// mVUpBlock is IR state, and a compile nested in this one (an exit of a
	// vu-aot region) points it at its own block, so keep this one's.
	microBlock* const compiledBlock = mVUpBlock;
	mVUbranch = 0;

	for (int branch = 0; mVUcount < endCount;)
	{
		incPC(1);
		startLoop(mVU);
		mVUincCycles(mVU, 1);
		mVUmarkRead(mVU);
		mVUopU(mVU, 0); // Upper analysis
		mVUcheckBadOp(mVU);

		if (curI & _Ebit_)
		{
			eBitPass1(mVU, branch);
			// End-of-program flags must be valid: mVUendProgram finalises them into
			// VI[REG_*_FLAG], so an FMAC in this block whose flag write got elided
			// would be finalised from a stale ring instance. Upstream gates this on
			// isVU0 (COP2 reads VU0's flags back - State of Emergency 2, Driving
			// Emotion Type-S; x86 microVU_Compile.inl:711-717), but VU1 needs it
			// too: mVUdispatcherA reloads the ring from VI[REG_*_FLAG] at program
			// entry, so a stale instance survives into the next VU1 program.
			mVU.needFlagFinalize = true;
		}

		// M-bit: VU0 sync point with EE. If the previous instruction was also
		// M-bit, skip — no need to re-sync. Mirrors x86 microVU_Compile.inl:720-735.
		if ((curI & _Mbit_) && isVU0)
		{
			if (xPC > 0)
			{
				incPC(-2);
				if (!(curI & _Mbit_))
				{
					incPC(2);
					mVUup.mBit = true;
				}
				else
				{
					incPC(2);
				}
			}
			else
			{
				mVUup.mBit = true;
			}
		}

		if (curI & _Ibit_)
		{
			mVUlow.isNOP = true;
			mVUup.iBit = true;
			if (EmuConfig.Gamefixes.IbitHack)
			{
				mVUsetupRange(mVU, xPC, false);
				if (branch < 2)
					mVUsetupRange(mVU, xPC + 4, true);
			}
		}
		else
		{
			incPC(-1);
			if (EmuConfig.Gamefixes.IbitHack)
			{
				// The immediates of IADDI/IADDIU/ISUBIU/ILW/ISW/LQ/SQ are read
				// from micro memory at run time under IbitHack, so only the
				// word's other bits are compared. The word stays in the range.
				if (const u32 kept = mVUibitHackKeptBits(mVU.code))
					mVUaddKeptBits(mVU, xPC, kept);
			}
			mVUmarkRead(mVU);
			mVUopL(mVU, 0);
			incPC(1);
		}

		if (curI & _Dbit_) { mVUup.dBit = true; }
		if (curI & _Tbit_) { mVUup.tBit = true; }
		mVUsetCycles(mVU);

		if (!mVUlow.isKick)
		{
			mVUregs.xgkickcycles += 1 + mVUstall;
			if (mVUlow.isMemWrite) { mVUlow.kickcycles = mVUregs.xgkickcycles; mVUregs.xgkickcycles = 0; }
		}
		else
		{
			mVUregs.xgkickcycles = 1;
			mVUlow.kickcycles = 0;
		}

		mVUinfo.readQ = mVU.q;
		mVUinfo.writeQ = !mVU.q;
		mVUinfo.readP = mVU.p && isVU1;
		mVUinfo.writeP = !mVU.p && isVU1;
		mVUcount++;

		if (branch >= 2)
		{
			mVUinfo.isEOB = true;
			if (branch == 3)
				mVUinfo.isBdelay = true;
			branchWarning(mVU);
			if (mVUregs.xgkickcycles)
			{
				mVUlow.kickcycles = mVUregs.xgkickcycles;
				mVUregs.xgkickcycles = 0;
			}
			break;
		}
		else if (branch == 1)
		{
			branch = 2;
		}

		if (mVUbranch) { mVUsetFlagInfo(mVU); eBitWarning(mVU); branch = 3; mVUbranch = 0; }

		if (mVUup.mBit && !branch && !mVUup.eBit)
		{
			mVUregs.needExactMatch |= 7;
			if (mVUregs.xgkickcycles)
			{
				mVUlow.kickcycles = mVUregs.xgkickcycles;
				mVUregs.xgkickcycles = 0;
			}
			break;
		}

		if (mVUinfo.isEOB)
		{
			if (mVUregs.xgkickcycles)
			{
				mVUlow.kickcycles = mVUregs.xgkickcycles;
				mVUregs.xgkickcycles = 0;
			}
			break;
		}

		incPC(1);
	}
	const u32 guestPairs = mVUcount;
	if (startPC + guestPairs * 8 > mVU.microMemSize)
		mVU.chunk.wrapped = true;

	mVUfindPackedAdds(mVU, startPC, guestPairs);
	mVUregs.vi15 = 0;
	mVUregs.vi15v = 0;
	mVUsetFlags(mVU, mFC);
	mVUoptimizePipeState(mVU);
	// vu-aot: a test or a runner installs its hooks through the vuaot::
	// globals; otherwise the live tier hands out its region hook while it
	// builds a routine's tiered body (VU1 only). With neither, nothing below
	// runs and microVU compiles the block unchanged.
	vuaot::VuAotRegionHook vuAotRegionHook = vuaot::g_vuAotRegionHook;
	void* vuAotRegionUser = vuaot::g_vuAotRegionHookUser;
	vuaot::VuAotBodyHook vuAotBodyHook = vuaot::g_vuAotBodyHook;
	void* vuAotBodyUser = vuaot::g_vuAotBodyHookUser;
	if (!vuAotRegionHook && !vuAotBodyHook)
		mVUvuAotLiveHooks(mVU, vuAotRegionHook, vuAotRegionUser);
	vuaot::MvuBlockTrace vuAotTrace;
	// A region's bail target is microVU's own code for the block.
	const bool vuAotShadow = vuaot::g_vuAotShadowCompile;
	vuaot::g_vuAotShadowCompile = false;
#ifdef PCSX2_RECOMPILER_TESTS
	const bool vuAotTraceWanted = vuaot::g_mvuBlockHook || vuAotRegionHook || vuAotBodyHook;
#else
	const bool vuAotTraceWanted = vuAotRegionHook || vuAotBodyHook;
#endif
	if (vuAotTraceWanted)
		mVUbuildBlockTrace(mVU, startPC, vuAotTrace);
#ifdef PCSX2_RECOMPILER_TESTS
	if (vuaot::g_mvuBlockHook)
		vuaot::g_mvuBlockHook(vuAotTrace, vuaot::g_mvuBlockHookUser);
#endif
	// vu-aot: a hook may compile a whole region rooted at this block in its
	// place; microVU then emits nothing for it.
	if (vuAotRegionHook && !vuAotShadow && vuAotRegionHook(vuAotTrace, mVUbuildEmitEnv(mVU), vuAotRegionUser))
	{
		// The region's code starts at thisPtr with the root node's entry stub.
		// Code that runs straight into the block is already in the placement.
		if (body.IsLinked())
			armAsm->BindToOffset(&body, thisPtr + mVUrootStubBytes - armAsmPtr);
		return thisPtr; // the region's code is vu-aot's: extent stays 0
	}
	u32 blockSlot = 0;
	if (mVUrootRelative(mVU))
	{
		mVUemitRootStub(mVU);
		u8* const afterStub = armGetCurrentCodePointer();
		if (vuaot::kernels::LoopEntry loop; mVUfindLoop(mVU, startPC, guestPairs, loop))
		{
			const microRegInfo& key = compiledBlock->pState;
			const s32 argument = vuaot::kernels::RunArgument(loop,
				{key.q, key.p, key.xgkick, key.packLimit || !mVU.packedAdds.Adds().empty()});
			if (argument >= 0)
				mVUemitLoopCall(mVU, loop, static_cast<u32>(argument));
		}
		if (compiledBlock->hostEntry == thisPtr)
			mVU.chunk.blocks.push_back({compiledBlock, thisPtr, startPC, afterStub, armGetCurrentCodePointer()});
		else
			mVU.chunk.unstorable = true; // the block keeps an entry that is not this code
		blockSlot = mVUchunkAddSlot(mVU, compiledBlock, nullptr, 0, nullptr);
		armAsm->Bind(&body);
	}
	{
		const mVUSpinLoop spin = mVUdetectSpinLoop(mVU, startPC);
		if (spin.found)
			mVUemitSpinFF(mVU, spin);
	}
	mVUtestCycles(mVU, mFC, blockSlot);

	// === Second Pass (Codegen) ===
	iPC = mVUstartPC;
	setCode();
	mVUbranch = 0;
	u32 x = 0;

	mVUemitClampConsts(mVU);
	// vu-aot: a hook may emit this block's whole body from vu-aot's IR;
	// microVU then emits only its framing below.
	const bool vuAotBody = vuAotBodyHook && !vuAotShadow &&
		vuAotBodyHook(vuAotTrace, mVUbuildEmitEnv(mVU), vuAotBodyUser);
	if (!vuAotBody)
		mvuPreloadRegisters(mVU, endCount);

	for (; x < endCount; x++)
	{
		if (mVUinfo.isEOB) { x = 0xffff; }

		if (vuAotBody)
		{
			// The body is already emitted; keep the walk's PC in step with
			// mVUexecuteInstruction, which leaves iPC on the upper word.
			incPC(1);
			goto vuAotAfterBody;
		}

		// M-bit: signal the EE-visible M-flag so VU0 micro-mode can break/sync
		// to the EE (VU0.cpp gates the M-bit Break on VURegs.flags & MFLAGSET).
		// Mirrors x86 microVU_Compile.inl:890-893; VURegs.flags is always
		// memory-resident, so no regalloc flush is needed (same as x86's
		// direct memory xOR). Matches the VUFLAG_INTCINTERRUPT D/T-bit pattern.
		if (mVUup.mBit)
		{
			armAsm->Ldr(a64::w9, mVUstateMem(offsetof(VURegs, flags)));
			armAsm->Orr(a64::w9, a64::w9, VUFLAG_MFLAGSET);
			armAsm->Str(a64::w9, mVUstateMem(offsetof(VURegs, flags)));
		}

		if (isVU1 && mVUlow.kickcycles && CHECK_XGKICKHACK)
			mVU_XGKICK_SYNC(mVU, false);

		mVUexecuteInstruction(mVU);

#ifdef PCSX2_RECOMPILER_TESTS
		// Per-op state-snapshot hook (test builds only). When enabled, flush all
		// dirty allocator state to vuRegs[N] memory and emit a brk whose imm16
		// encodes the op index; a test harness's SIGTRAP handler captures
		// vuRegs[N] for that index and skips the brk. Release builds emit no
		// per-op probe into the block.
		if (mvu_divtrace::g_enabled.load(std::memory_order_relaxed))
		{
			// The brk hands control to the divtrace SIGTRAP handler — don't
			// trust pool temps across it.
			mVUclearBranchCondCarry(mVU);

			mvu_divtrace::OpMeta meta{};
			meta.op_idx     = static_cast<u16>(mvu_divtrace::g_meta.size());
			meta.microvu_pc = xPC;
			// Raw 64-bit microvu instruction (lower word + upper word) at xPC.
			std::memcpy(&meta.opcode, &mVU.regs().Micro[xPC], sizeof(u32));
			meta.host_lo = armGetCurrentCodePointer();
			meta.alloc   = mVU.regAlloc->snapshotMaps();

			mVU.regAlloc->flushAll(true);

			// Flush qmmPQ (host-resident Q/P pipeline) to vuRegs.VI[REG_Q]/[REG_P]
			// + pending_q/pending_p so vi22/vi23 are meaningful at the brk.
			// The current lane is not known at codegen-of-op-N (mVU.q is
			// the post-analyze final value, not the per-op value), so dump both:
			// VI[REG_Q] := qmmPQ[0], pending_q := qmmPQ[1]. The driver compares
			// JIT and interp Q as a multiset {VI[Q], pending_q} to tolerate the
			// JIT/interp lane-index disagreement.
			armAsm->Add(a64::x8, gprVUState, offsetof(VURegs, VI) + REG_Q * sizeof(REG_VI));
			armAsm->St1(qmmPQ.V4S(), 0, a64::MemOperand(a64::x8));
			armAsm->Add(a64::x8, gprVUState, offsetof(VURegs, pending_q));
			armAsm->St1(qmmPQ.V4S(), 1, a64::MemOperand(a64::x8));
			if (isVU1)
			{
				armAsm->Add(a64::x8, gprVUState, offsetof(VURegs, VI) + REG_P * sizeof(REG_VI));
				armAsm->St1(qmmPQ.V4S(), 2, a64::MemOperand(a64::x8));
				armAsm->Add(a64::x8, gprVUState, offsetof(VURegs, pending_p));
				armAsm->St1(qmmPQ.V4S(), 3, a64::MemOperand(a64::x8));
			}

			armAsm->Brk(meta.op_idx);
			meta.host_hi = armGetCurrentCodePointer();
			mvu_divtrace::g_meta.push_back(meta);
		}
#endif

	vuAotAfterBody:
		// T/D/M-bit per-instruction handling (excluding branch delay slots;
		// those are handled after the branch itself emits). Mirrors x86
		// microVU_Compile.inl:901-923.
		if (!mVUinfo.isBdelay && !mVUlow.branch)
		{
			if (mVUup.tBit)
			{
				mVUDoTBit(mVU, &mFC);
			}
			else if (mVUup.dBit && doDBitHandling)
			{
				mVUDoDBit(mVU, &mFC);
			}
			else if (mVUup.mBit && !mVUup.eBit && !mVUinfo.isEOB)
			{
				// Flags must be exact: Gungrave does FCAND/FMAND with M-bit
				// back-to-back. setupBranch sorts flag instances.
				mVUsetupBranch(mVU, mFC);
				// Emit a runtime snapshot of the current pipeline state into
				// mVU.prog.lpState. Matches x86's xMOV(ptr32[lpS], cpS[0])
				// loop: the values are compile-time constants (from mVUregs)
				// baked into the emitted store instructions.
				{
					const u32* cpS = reinterpret_cast<const u32*>(&mVUregs);
					const size_t nWords = (sizeof(microRegInfo) - 4) / 4;
					armMoveAddressToReg(a64::x8, &mVU.prog.lpState);
					for (size_t i = 0; i < nWords; i++)
					{
						armAsm->Mov(a64::w9, cpS[i]);
						armAsm->Str(a64::w9, a64::MemOperand(a64::x8, static_cast<s32>(i * 4)));
					}
				}
				incPC(2);
				mVUsetupRange(mVU, xPC, false);
				// VUSyncHack: clear nextBlockCycles (mVUendProgram only emits
				// this for the E-bit/isEbit!=0 paths, so the M-bit case must
				// store it explicitly). Mirrors x86 microVU_Compile.inl:926-927.
				if (EmuConfig.Gamefixes.VUSyncHack || EmuConfig.Gamefixes.FullVU0SyncHack)
					armAsm->Str(a64::wzr, mVUstateMem(offsetof(VURegs, nextBlockCycles)));
				// endProgram + normBranchCompile run at iPC+2 so the saved TPC is
				// the continuation PC (not the already-executed M-bit instruction)
				// and the continuation block is compiled/linked into the cache.
				// incPC(-2) is deferred until after, matching x86:928-930.
				mVUendProgram(mVU, &mFC, 0);
				normBranchCompile(mVU, xPC);
				incPC(-2);
				goto perf_and_return;
			}
		}

		if (mVUinfo.doXGKICK && !vuAotBody)
			mVU_XGKICK_DELAY(mVU);

		if (isEvilBlock)
		{
			mVUsetupRange(mVU, xPC + 8, false);
			normJumpCompile(mVU, mFC, true);
			goto perf_and_return;
		}
		else if (!mVUinfo.isBdelay)
		{
			if ((xPC + 8) == mVU.microMemSize)
			{
				mVUsetupRange(mVU, xPC + 8, false);
				mVUsetupRange(mVU, 0, 1);
			}
			incPC(1);
		}
		else
		{
			incPC(1);
			mVUsetupRange(mVU, xPC, false);
			incPC(-4); // Go back to branch opcode

			switch (mVUlow.branch)
			{
				case 1: case 2: // B/BAL
					normBranch(mVU, mFC);
					goto perf_and_return;
				case 9: case 10: // JR/JALR
					normJump(mVU, mFC);
					goto perf_and_return;
				case 3: // IBEQ
					condBranch(mVU, mFC, a64::eq);
					goto perf_and_return;
				case 4: // IBGEZ
					condBranch(mVU, mFC, a64::ge);
					goto perf_and_return;
				case 5: // IBGTZ
					condBranch(mVU, mFC, a64::gt);
					goto perf_and_return;
				case 6: // IBLEQ
					condBranch(mVU, mFC, a64::le);
					goto perf_and_return;
				case 7: // IBLTZ
					condBranch(mVU, mFC, a64::lt);
					goto perf_and_return;
				case 8: // IBNE
					condBranch(mVU, mFC, a64::ne);
					goto perf_and_return;
			}
		}
	}

	// E-bit end
	mVUsetupRange(mVU, xPC, false);
	mVUendProgram(mVU, &mFC, 1);

perf_and_return:
	open.block = compiledBlock;
	open.entry = thisPtr;
	open.startPC = startPC;
	open.guestPairs = guestPairs;
	return thisPtr;
}

// The block's code is complete, with that of every block it leads to.
static void mVUcloseBlock(microVU& mVU, const microOpenBlock& open)
{
	if (!open.block)
		return;
	mVUrecordExtent(open.block, open.entry, open.guestPairs);
	// Register the program-entry compile only, not every continuation block
	// compiled at a mid-program PC (start_pc stays the program entry for
	// branch-target sub-blocks; it's only re-pointed on the dispatch/indirect-
	// jump path). Mirrors x86 microVU_Compile.inl (a5ed24ca8) — one clean
	// jitdump symbol per VU program rather than a symbol per linked sub-block.
	if (mVU.regs().start_pc == open.startPC)
	{
		u8* endPtr = armGetCurrentCodePointer();
		if (mVU.index)
			Perf::vu1.RegisterPC(open.entry, static_cast<u32>(endPtr - open.entry), open.startPC);
		else
			Perf::vu0.RegisterPC(open.entry, static_cast<u32>(endPtr - open.entry), open.startPC);
	}
}

// Compiles the block at startPC and every block it leads to that is not
// compiled yet. The order is depth first, the not-taken path of a branch
// before the taken one, so a path runs on through consecutive code.
//
// vu-aot's region hook compiles a region's exits through here while a block is
// being emitted; such a nested call deals with the blocks it opened itself.
void* mVUcompile(microVU& mVU, u32 startPC, uptr pState)
{
	// armAsm is managed by mVUexecute/mVUcompileJIT — must be active here.
	pxAssert(armAsm);
	const mVUvuAotCompileScope vuAotScope(mVU);
	const mVUchunkScope chunkScope(mVU, startPC);
	// VU1: a chunk compiled before from the same words is installed here
	// instead of compiled again.
	if (mVU.compileDepth == 1 && mVUrootRelative(mVU))
	{
		if (void* const placed = mVUchunkLookup(mVU, startPC, pState))
			return placed;
	}

	const size_t outer = mVU.openCount;
	u8* const entry = mVUcompileBlock(mVU, startPC, pState, false);
	while (mVU.openCount > outer)
	{
		microOpenBlock& open = mVU.lastOpenBlock();
		if (std::exchange(open.follows, false))
		{
			mVUcompileBlock(mVU, open.followPC, (uptr)&mVUregs, true);
			continue;
		}
		if (open.taken)
		{
			if (!std::exchange(open.takenDone, true))
			{
				blockCreate(open.takenPC / 8);
				if (microBlock* const known = mVUblocks[open.takenPC / 8]->search(mVU, &open.takenState))
				{
					open.takenEntry = known->hostEntry;
				}
				else
				{
					open.takenEntry = mVUcompileBlock(mVU, open.takenPC, (uptr)&open.takenState, false);
					continue;
				}
			}
			mVUlinkTaken(mVU, open);
		}
		mVUcloseBlock(mVU, open);
		mVU.openCount--;
	}
	return entry;
}
