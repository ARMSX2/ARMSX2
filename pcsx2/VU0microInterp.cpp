// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "Common.h"

#include "EECycleRate.h"
#include "VUmicro.h"
#include "VuCachedInterp.h"
#include "microVU_Divtrace.h"
#include "vu_capture.h"

#include <atomic>
#include <cfenv>
#include <cstring>
#include <optional>

extern void _vuFlushAll(VURegs* VU);

// One bit per instruction pair at which the tape refused a retry from the stepping loop. A pair it refuses once
// it almost always refuses again, so no retry is made there until VU0's micro memory changes.
static u64 s_retry_refused[VU0_PROGSIZE / 8 / 64];

#ifdef PCSX2_RECOMPILER_TESTS
static u64 s_tape_reentries = 0;
u64 InterpVU0TapeReentriesForTest() { return s_tape_reentries; }
#endif

// --------------------------------------------------------------------------------------
//  Deferred syncs
// --------------------------------------------------------------------------------------
// A COP2 transfer first runs VU0 up to the EE's clock. A game that streams registers through a running program
// does that every cycle or two. When no pair VU0 would run touches the register, the transfer goes first and the
// run is owed. Only EE instructions that stay in registers and plain memory may go by while it is.
//
// Example: VU0 is six cycles behind, and none of its next six pairs writes VF5. A QMFC2 of VF5 reads the same value
// before and after them, so it reads it now and VU0 owes the six cycles (vu0OweSync). The next instruction that could
// see the difference has VU0 run them first, which pays the debt (vu0CatchUp).

bool g_vu0MemUsesHandler = false;
Vu0Ahead g_vu0Ahead;

constexpr u32 VU0_PAIR_MASK = VU0_PROGSIZE / 8 - 1;

namespace
{
	enum class Flow : u8
	{
		Next,
		Stop,
		B,
		Ibeq,
		Ibne,
		Ibltz,
		Ibgtz,
		Iblez,
		Ibgez,
	};

	struct PairInfo
	{
		Vu0Touched regs;
		u32 target;
		Flow flow;
		u8 is, it;
	};

	// Pairs that always run one after the other: up to a conditional branch and its delay slot, or as many as fit.
	struct Segment
	{
		Vu0Touched regs[32]; // entry i is for the first i + 1 pairs
		u32 gen; // s_segment_gen when found
		u32 pairs;
		u32 next; // the pair after it
		bool stops; // what follows cannot be told
		PairInfo branch; // the conditional branch, if that is the end
		u64 written_before_branch;
	};
} // namespace

static Segment s_segments[VU0_PROGSIZE / 8];
static u32 s_segment_gen = 1;
static const Segment* s_ahead; // the one g_vu0Ahead is in, or null

static PairInfo DecodePair(u32 pc)
{
	const u32* const ptr = reinterpret_cast<const u32*>(&VU0.Micro[pc * 8]);
	const u32 saved_code = VU0.code;
	_VURegsNum upper = {}, lower = {};
	VU0.code = ptr[1];
	VU0regs_UPPER_OPCODE[ptr[1] & 0x3f](&upper);
	PairInfo p = {};
	if (!(ptr[1] & 0x80000000)) // without the I bit the lower word is an instruction
	{
		VU0.code = ptr[0];
		VU0regs_LOWER_OPCODE[ptr[0] >> 25](&lower);
		p.is = (ptr[0] >> 11) & 0xF;
		p.it = (ptr[0] >> 16) & 0xF;
		p.target = (pc + 1 + ptr[0]) & VU0_PAIR_MASK;
		switch (ptr[0] >> 25)
		{
			case 0x20: // B
			case 0x21: // BAL
				p.flow = Flow::B;
				break;
			case 0x24: // JR
			case 0x25: // JALR
				p.flow = Flow::Stop;
				break;
			case 0x28: p.flow = Flow::Ibeq; break;
			case 0x29: p.flow = Flow::Ibne; break;
			case 0x2C: p.flow = Flow::Ibltz; break;
			case 0x2D: p.flow = Flow::Ibgtz; break;
			case 0x2E: p.flow = Flow::Iblez; break;
			case 0x2F: p.flow = Flow::Ibgez; break;
			default: break;
		}
	}
	VU0.code = saved_code;
	if (ptr[1] & 0x78000000) // E, M, D or T
		p.flow = Flow::Stop;
	p.regs.read = (1ull << upper.VFread0) | (1ull << upper.VFread1) | (1ull << lower.VFread0) | (1ull << lower.VFread1) |
	              (static_cast<u64>(lower.VIread & 0xFFFF) << 32);
	p.regs.write = (1ull << upper.VFwrite) | (1ull << lower.VFwrite) | (static_cast<u64>(lower.VIwrite & 0xFFFF) << 32);
	// VF00 and VI00 never change.
	p.regs.read &= ~0x100000001ull;
	p.regs.write &= ~0x100000001ull;
	return p;
}

static const Segment& FindSegment(u32 pc)
{
	Segment& s = s_segments[pc];
	if (s.gen == s_segment_gen)
		return s;
	s.gen = s_segment_gen;
	s.pairs = 0;
	s.stops = false;
	s.branch = {};
	Vu0Touched sum = {};
	const auto add = [&s, &sum](const PairInfo& p) {
		sum = sum | p.regs;
		s.regs[s.pairs++] = sum;
	};
	while (s.pairs + 2 <= std::size(s.regs))
	{
		const PairInfo p = DecodePair(pc);
		if (p.flow == Flow::Next)
		{
			add(p);
			pc = (pc + 1) & VU0_PAIR_MASK;
			continue;
		}
		const PairInfo slot = DecodePair((pc + 1) & VU0_PAIR_MASK);
		if (p.flow == Flow::Stop || slot.flow != Flow::Next)
		{
			s.stops = true;
			break;
		}
		s.written_before_branch = sum.write;
		add(p);
		add(slot);
		if (p.flow != Flow::B)
		{
			s.branch = p;
			pc = (pc + 2) & VU0_PAIR_MASK;
			break;
		}
		pc = p.target;
	}
	s.next = pc;
	return s;
}

static bool IsTaken(const PairInfo& branch)
{
	const s16 s = VU0.VI[branch.is].SS[0];
	const s16 t = VU0.VI[branch.it].SS[0];
	switch (branch.flow)
	{
		case Flow::Ibeq: return t == s;
		case Flow::Ibne: return t != s;
		case Flow::Ibltz: return s < 0;
		case Flow::Ibgtz: return s > 0;
		case Flow::Iblez: return s <= 0;
		case Flow::Ibgez: return s >= 0;
		default: return false;
	}
}

static void EnterSegment(const Segment& s)
{
	s_ahead = &s;
	g_vu0Ahead.regs = s.regs;
	g_vu0Ahead.pairs = s.pairs;
	g_vu0Ahead.index_mask = ~0ull;
}

static void ForgetAhead()
{
	s_ahead = nullptr;
	g_vu0Ahead.pairs = 0;
}

static void ForgetSegments()
{
	s_segment_gen++;
	ForgetAhead();
}

// pc is the pair VU0 is at. Does nothing in a state the lookahead does not follow.
static void StartAhead(u32 pc)
{
	VuCachedInterp::SettleVu0();
	if (VU0.ebit || VU0.takedelaybranch || VU0.branch)
		return;
	// A branch may still see the old value of this one.
	g_vu0Ahead.before = {0, VU0.VIBackupCycles ? (1ull << 32) << (VU0.VIRegNumber & 0xF) : 0};
	g_vu0Ahead.from = VU0.cycle + 1;
	EnterSegment(FindSegment(pc & VU0_PAIR_MASK));
}

// False if the pairs after this segment cannot be told. An EE write to a register the branch reads would have been a
// clash, so it still holds what the branch sees.
static bool NextSegment()
{
	Vu0Ahead& a = g_vu0Ahead;
	const Segment& s = *s_ahead;
	if (s.stops || ((a.before.write | s.written_before_branch) & s.branch.regs.read) >> 32)
		return false;
	const Segment& next = FindSegment(IsTaken(s.branch) ? s.branch.target : s.next);
	const Vu0Touched sum = a.before | s.regs[s.pairs - 1];
	// A loop on VI registers it does not write runs on until the EE changes one, and that is a clash.
	const bool endless = &next == &s && sum == a.before;
	a.before = sum;
	a.from += s.pairs;
	EnterSegment(next);
	if (endless)
	{
		a.pairs = ~0ull;
		a.index_mask = 0;
	}
	return true;
}

// vu0OweSync, with as many segments as it takes.
static bool OweSync(u32 pc, u64 cycle, u64 reg, bool ee_writes)
{
	if (!s_ahead)
		StartAhead(pc);
	while (s_ahead && !vu0OweSync(cycle, reg, ee_writes))
	{
		if (cycle - g_vu0Ahead.from < g_vu0Ahead.pairs || !NextSegment())
			return false;
	}
	return s_ahead != nullptr;
}

static void SyncForTransfer(u64 reg, bool ee_writes)
{
	const s64 run = static_cast<s64>(cpuRegs.cycle - VU0.cycle);
	if (run < 0)
		return;
	if (run == 0 || !g_vu0MemUsesHandler || CpuVU0 != &CpuIntVU0 || EmuConfig.Gamefixes.VUSyncHack ||
		EECycleRate::GetEffective() != 0)
	{
		vu0SyncThin();
		return;
	}
	if (OweSync(VU0.VI[REG_TPC].UL, cpuRegs.cycle, reg, ee_writes))
		return;

	g_vu0Ahead.owed = false;
	CpuIntVU0.ExecuteForTransfer(static_cast<u32>(run), reg, ee_writes);
	if (!g_vu0Ahead.owed && (VU0.flags & VUFLAG_MFLAGSET) && (VU0.VI[REG_VPU_STAT].UL & 1) &&
		static_cast<s64>(cpuRegs.cycle - VU0.cycle) > 0)
	{
		vu0SyncThin();
	}
	if (!s_ahead)
		StartAhead(VU0.VI[REG_TPC].UL);
}

// A VF result leaves the pipe some cycles after its pair, and an EE that reads the register waits for it. No
// console test is behind this, only Ratchet & Clank: it times its next VU0 input from the cycle it sees the last result.
static void WaitForVfResult(u32 vf)
{
	if (CpuVU0 != &CpuIntVU0 || EECycleRate::GetEffective() != 0)
		return;
	VuCachedInterp::SettleVu0();
	for (u32 i = 0; i < VU0.fmaccount; i++)
	{
		const fmacPipe& pipe = VU0.fmac[(VU0.fmacreadpos + i) & 3];
		const u64 ready = pipe.sCycle + pipe.Cycle;
		if ((pipe.regupper == vf || pipe.reglower == vf) && static_cast<s64>(ready - cpuRegs.cycle) > 0)
			cpuRegs.cycle = ready;
	}
}

void vu0SyncForTransfer(u32 reg, bool ee_writes)
{
	const u64 mask = 1ull << reg;
	SyncForTransfer(mask, ee_writes);
	if (!ee_writes && reg > 0 && reg < 32)
	{
		const u64 before = cpuRegs.cycle;
		WaitForVfResult(reg);
		if (cpuRegs.cycle != before)
			SyncForTransfer(mask, ee_writes);
	}
}

void vu0PayOwedSync()
{
	g_vu0Ahead.owed = false;
	CpuVU0->Execute(static_cast<u32>(g_vu0Ahead.owed_until - VU0.cycle));
}

static void _vu0ExecUpper(VURegs* VU, u32* ptr)
{
	VU->code = ptr[1];
	IdebugUPPER(VU0);
	VU0_UPPER_OPCODE[VU->code & 0x3f]();
}

static void _vu0ExecLower(VURegs* VU, u32* ptr)
{
	VU->code = ptr[0];
	IdebugLOWER(VU0);
	VU0_LOWER_OPCODE[VU->code >> 25]();
}

int vu0branch = 0;
static void _vu0Exec(VURegs* VU)
{
	_VURegsNum lregs;
	_VURegsNum uregs;
	u32* ptr;
	bool stopbit = false;

	ptr = (u32*)&VU->Micro[VU->VI[REG_TPC].UL];
	VU->VI[REG_TPC].UL += 8;

	if (ptr[1] & 0x40000000) // E flag
	{
		VU->ebit = 2;
	}
	if (ptr[1] & 0x20000000 && VU == &VU0) // M flag
	{
		VU->flags |= VUFLAG_MFLAGSET;
		//		Console.WriteLn("fixme: M flag set");
	}
	if (ptr[1] & 0x10000000) // D flag
	{
		if (VU0.VI[REG_FBRST].UL & 0x4)
		{
			VU0.VI[REG_VPU_STAT].UL |= 0x2;
			hwIntcIrq(INTC_VU0);
			stopbit = true;
		}
	}
	if (ptr[1] & 0x08000000) // T flag
	{
		if (VU0.VI[REG_FBRST].UL & 0x8)
		{
			VU0.VI[REG_VPU_STAT].UL |= 0x4;
			hwIntcIrq(INTC_VU0);
			stopbit = true;
		}
	}

	VU->code = ptr[1];
	VU0regs_UPPER_OPCODE[VU->code & 0x3f](&uregs);

	u64 cyclesBeforeOp = VU0.cycle - 1;

	_vuTestUpperStalls(VU, &uregs);

	/* check upper flags */
	if (ptr[1] & 0x80000000) // I flag
	{
		_vuTestPipes(VU);

		if (VU->VIBackupCycles > 0)
			VU->VIBackupCycles -= std::min((u8)(VU0.cycle - cyclesBeforeOp), VU->VIBackupCycles);

		_vu0ExecUpper(VU, ptr);

		VU->VI[REG_I].UL = ptr[0];
		memset(&lregs, 0, sizeof(lregs));
	}
	else
	{
		VECTOR _VF;
		VECTOR _VFc;
		REG_VI _VI;
		REG_VI _VIc;
		int vfreg = 0;
		int vireg = 0;
		int discard = 0;

		VU->code = ptr[0];
		lregs.cycles = 0;
		VU0regs_LOWER_OPCODE[VU->code >> 25](&lregs);
		_vuTestLowerStalls(VU, &lregs);

		_vuTestPipes(VU);
		if (VU->VIBackupCycles > 0)
			VU->VIBackupCycles -= std::min((u8)(VU0.cycle - cyclesBeforeOp), VU->VIBackupCycles);
		vu0branch = lregs.pipe == VUPIPE_BRANCH;

		if (uregs.VFwrite)
		{
			if (lregs.VFwrite == uregs.VFwrite)
			{
				//				Console.Warning("*PCSX2*: Warning, VF write to the same reg in both lower/upper cycle");
				discard = 1;
			}
			if (lregs.VFread0 == uregs.VFwrite ||
				lregs.VFread1 == uregs.VFwrite)
			{
				//				Console.WriteLn("saving reg %d at pc=%x", i, VU->VI[REG_TPC].UL);
				_VF = VU->VF[uregs.VFwrite];
				vfreg = uregs.VFwrite;
			}
		}
		if (uregs.VIread & (1 << REG_CLIP_FLAG))
		{
			if (lregs.VIwrite & (1 << REG_CLIP_FLAG))
			{
				//Console.Warning("*PCSX2*: Warning, VI write to the same reg in both lower/upper cycle");
				discard = 1;
			}
			if (lregs.VIread & (1 << REG_CLIP_FLAG))
			{
				_VI = VU0.VI[REG_CLIP_FLAG];
				vireg = REG_CLIP_FLAG;
			}
		}

		_vu0ExecUpper(VU, ptr);

		if (discard == 0)
		{
			if (vfreg)
			{
				_VFc = VU->VF[vfreg];
				VU->VF[vfreg] = _VF;
			}
			if (vireg)
			{
				_VIc = VU->VI[vireg];
				VU->VI[vireg] = _VI;
			}

			_vu0ExecLower(VU, ptr);

			if (vfreg)
			{
				VU->VF[vfreg] = _VFc;
			}
			if (vireg)
			{
				VU->VI[vireg] = _VIc;
			}
		}
	}

	if (uregs.pipe == VUPIPE_FMAC || lregs.pipe == VUPIPE_FMAC)
		_vuClearFMAC(VU);

	_vuAddUpperStalls(VU, &uregs);
	_vuAddLowerStalls(VU, &lregs);

	// A D- or T-bit stop cannot land between a branch and its delay slot, so
	// on a branch the countdown gets the extra pair the E bit gets. One
	// already running keeps its own schedule.
	if (stopbit)
		VU->ebit = (VU->ebit == 0 && lregs.pipe == VUPIPE_BRANCH) ? 2 : 1;

	if (VU->branch > 0)
	{
		if (VU->branch-- == 1)
		{
			VU->VI[REG_TPC].UL = VU->branchpc;

			if (VU->takedelaybranch)
			{
				DevCon.Warning("VU0 - Branch/Jump in Delay Slot");
				VU->branch = 1;
				VU->branchpc = VU->delaybranchpc;
				VU->takedelaybranch = false;
			}
		}
	}

	if (VU->ebit > 0)
	{
		if (VU->ebit-- == 1)
		{
			VU->VIBackupCycles = 0;
			_vuFlushAll(VU);
			VU0.VI[REG_VPU_STAT].UL &= ~0x1; /* E flag */
			vif0Regs.stat.VEW = false;
		}
	}

	// Progress the write position of the FMAC pipeline by one place
	if (uregs.pipe == VUPIPE_FMAC || lregs.pipe == VUPIPE_FMAC)
		VU->fmacwritepos = (VU->fmacwritepos + 1) & 3;
}

void vu0Exec(VURegs* VU)
{
	VuCachedInterp::SettleVu0();
	VU0.VI[REG_TPC].UL &= VU0_PROGMASK;
	VU->cycle++;
	_vu0Exec(VU);

	if (VU->VI[0].UL != 0)
		DbgCon.Error("VI[0] != 0!!!!\n");
	if (VU->VF[0].f.x != 0.0f)
		DbgCon.Error("VF[0].x != 0.0!!!!\n");
	if (VU->VF[0].f.y != 0.0f)
		DbgCon.Error("VF[0].y != 0.0!!!!\n");
	if (VU->VF[0].f.z != 0.0f)
		DbgCon.Error("VF[0].z != 0.0!!!!\n");
	if (VU->VF[0].f.w != 1.0f)
		DbgCon.Error("VF[0].w != 1.0!!!!\n");
}

// --------------------------------------------------------------------------------------
//  VU0microInterpreter
// --------------------------------------------------------------------------------------

InterpVU0 CpuIntVU0;

InterpVU0::InterpVU0()
{
	m_Idx = 0;
	IsInterpreter = true;
}

void InterpVU0::Reset()
{
	DevCon.Warning("VU0 Int Reset");
	VuCachedInterp::ForgetVu0Run();
	VU0.fmacwritepos = 0;
	VU0.fmacreadpos = 0;
	VU0.fmaccount = 0;
	VU0.ialuwritepos = 0;
	VU0.ialureadpos = 0;
	VU0.ialucount = 0;
	VuCachedInterp::Reset(0);
	std::memset(s_retry_refused, 0, sizeof(s_retry_refused));
	ForgetSegments();
	g_vu0Ahead.owed = false;
}

void InterpVU0::Clear(u32 addr, u32 size)
{
	VuCachedInterp::Clear(0, addr, size);
	std::memset(s_retry_refused, 0, sizeof(s_retry_refused));
	ForgetSegments();
}

void InterpVU0::ClearCachedStateForLoad()
{
	std::memset(s_retry_refused, 0, sizeof(s_retry_refused));
	ForgetSegments();
	g_vu0Ahead.owed = false;
	VuCachedInterp::ForgetVu0Run();
}

void InterpVU0::SetStartPC(u32 startPC)
{
	VU0.start_pc = startPC;
	VuCachedInterp::ForgetVu0Run();
}

void InterpVU0::Step()
{
	vu0Exec(&VU0);
}

void InterpVU0::Execute(u32 cycles)
{
	ExecuteForTransfer(cycles, 0, false);
}

// With a register, the slice may end once no pair left in it touches that one. The rest is then owed.
void InterpVU0::ExecuteForTransfer(u32 cycles, u64 reg, bool ee_writes)
{
	// The VU rounds toward zero. The round modes in the game database are for the recompilers.
	const FPControlRegister fpcr = FPControlRegister(EmuConfig.Cpu.VU0FPCR).SetRoundMode(FPRoundMode::ChopZero);
	// Each FPCR change stalls the core, and the EE's mode is most often the same.
	std::optional<FPControlRegisterBackup> fpcr_backup;
	if (FPControlRegister::GetCurrent() != fpcr)
		fpcr_backup.emplace(fpcr);

	ForgetAhead();
	VU0.VI[REG_TPC].UL <<= 3;
	VU0.flags &= ~VUFLAG_MFLAGSET;

#ifdef PCSX2_RECOMPILER_TESTS
	// Live-game capture probe — mirror of the mVU JIT-side probe in mVUexecute
	// (microVU-arm64.cpp) and the VU1 interp probe. Micro-mode VU0 programs
	// only; COP2 macro-mode single ops don't route through here (same as JIT
	// side). No-op unless PCSX2_VU_CAPTURE_DIR / PCSX2_VU_RANK_OUT is set.
	vu_capture::MaybeCapture(0, VU0.VI[REG_TPC].UL & 0xff8, cycles,
		(const u8*)VU0.Micro, VU0_PROGSIZE,
		(const u8*)VU0.Mem, VU0_MEMSIZE, VU0);
#endif

	u64 startcycles = VU0.cycle;

#ifdef PCSX2_RECOMPILER_TESTS
	if (!mvu_divtrace::g_enabled.load(std::memory_order_relaxed))
#endif
		VuCachedInterp::Execute(0, cycles, startcycles);

	while ((VU0.cycle - startcycles) < cycles)
	{
		if (!(VU0.VI[REG_VPU_STAT].UL & 0x1))
		{
			// Branches advance the PC to the new location if there was a branch in the E-Bit delay slot
			if (VU0.branch)
			{
				VU0.VI[REG_TPC].UL = VU0.branchpc;
				VU0.branch = 0;
			}
			break;
		}
		if (VU0.flags & VUFLAG_MFLAGSET)
			break;
		// A short tail the tape left can wait for the next slice.
		if (reg && startcycles + cycles - VU0.cycle < 8 &&
			OweSync(VU0.VI[REG_TPC].UL >> 3, startcycles + cycles, reg, ee_writes))
		{
			break;
		}
		ForgetAhead();

#ifdef PCSX2_RECOMPILER_TESTS
		// REG_TPC was shifted to byte-PC at function entry; already a byte addr.
		const u32 dt_pre_xPC = VU0.VI[REG_TPC].UL;
#endif
		vu0Exec(&VU0);

#ifdef PCSX2_RECOMPILER_TESTS
		// vudivtrace: snapshot VU0 architectural state after each interp op.
		// Test-hook-only; release builds drop the per-op probe entirely.
		if (mvu_divtrace::g_enabled.load(std::memory_order_relaxed)
			&& mvu_divtrace::g_vu_index == 0
			&& mvu_divtrace::g_interp_op_idx < mvu_divtrace::g_interp_fps.size())
		{
			const u32 idx = mvu_divtrace::g_interp_op_idx;
			mvu_divtrace::g_interp_fps[idx] = mvu_divtrace::FingerprintRegs(vuRegs[0]);
			mvu_divtrace::g_interp_xpc[idx] = dt_pre_xPC;
			if (idx >= mvu_divtrace::g_full_lo && idx < mvu_divtrace::g_full_hi)
			{
				auto& snap = mvu_divtrace::g_interp_snaps[idx - mvu_divtrace::g_full_lo];
				std::memcpy(&snap.regs, &vuRegs[0], sizeof(VURegs));
				snap.meta_idx = 0xFFFF;
				snap.pre_xPC  = dt_pre_xPC;
			}
			++mvu_divtrace::g_interp_op_idx;
		}
#endif
		// Once the state that turned the tape down has cleared, the rest of the slice goes back to it.
		const u32 pair = (VU0.VI[REG_TPC].UL & VU0_PROGMASK) >> 3;
		const u64 pair_bit = 1ull << (pair & 63);
		if (!VU0.branch && !VU0.ebit && !VU0.takedelaybranch && (VU0.VIBackupCycles == 0 || VU0.VIBackupCycles == 4) &&
			(VU0.cycle - startcycles) < cycles && !(s_retry_refused[pair >> 6] & pair_bit)
#ifdef PCSX2_RECOMPILER_TESTS
			&& !mvu_divtrace::g_enabled.load(std::memory_order_relaxed)
#endif
		)
		{
			const u64 before = VU0.cycle;
			VuCachedInterp::Execute(0, cycles, startcycles);
			if (VU0.cycle == before)
				s_retry_refused[pair >> 6] |= pair_bit;
#ifdef PCSX2_RECOMPILER_TESTS
			else
				++s_tape_reentries;
#endif
		}
	}
	VU0.VI[REG_TPC].UL >>= 3;

	const s8 ee_cycle_rate = EECycleRate::GetEffective();
	if (ee_cycle_rate != 0 && (!EmuConfig.Gamefixes.VUSyncHack || ee_cycle_rate < 0))
	{
		u64 cycle_change = VU0.cycle - startcycles;
		VU0.cycle -= cycle_change;
		switch (std::min(static_cast<int>(ee_cycle_rate), static_cast<int>(cycle_change)))
		{
			case -3: // 50%
				cycle_change *= 2.0f;
				break;
			case -2: // 60%
				cycle_change *= 1.6666667f;
				break;
			case -1: // 75%
				cycle_change *= 1.3333333f;
				break;
			case 1: // 130%
				cycle_change /= 1.3f;
				break;
			case 2: // 180%
				cycle_change /= 1.8f;
				break;
			case 3: // 300%
				cycle_change /= 3.0f;
				break;
			default:
				break;
		}
		VU0.cycle += cycle_change;
	}

	VU0.nextBlockCycles = (VU0.cycle - cpuRegs.cycle) + 1;
}
