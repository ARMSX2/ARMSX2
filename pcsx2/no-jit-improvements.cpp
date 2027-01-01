// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// The EE interpreter that runs decoded blocks, for when there is no recompiler.
//
// The step loop (execI in Interpreter.cpp) fetches, decodes and charges one instruction at a time. This file decodes
// a block of them once and runs the result. Registers and cycles must come out as the step loop leaves them. The step
// loop takes over wherever a block can't be used: with breakpoints or EE cache emulation, and for code outside RAM,
// scratchpad and ROM.
//
// Block: up to BLOCK_INSTRUCTION_CAPACITY instructions from one 4 KB page. It ends with a branch and its delay slot,
//   at SYSCALL, ERET and the like, at the end of the page, or when it is full. BuildBlock makes one.
// Tape: the block as an array of EeTapeOp, each a handler (Op_...) with its operands. A handler ends in a tail call
//   to the next one, so the state stays in the argument registers (EE_ARGS). Handlers starting with Slow_ are the
//   rare cases. Without musttail a loop calls the handlers one by one.
// Path: what the issue model (R5900IssueModel.h) charges as one piece, from where control arrives to the end of the
//   next branch. BuildBlock adds up its cost, so the tape counts no cycles per instruction and the exit charges them
//   all. The path of a block that was full goes on in the next block.
// Link: the block an exit leads to, entered without a lookup. It starts out as s_unlinked, whose handler finds the
//   block and fills the link in. A block that may not be entered now has s_stop_tape, which goes back to intRun.
// Lap: one trip round a loop that only waits. If a lap leaves the registers as they were, the laps after it do the
//   same until an event, so SkipSpinLaps skips all that end before the next one.
//
// What the handlers pass along, besides pointers:
//   late: the clock minus the cycle of the next event. An event is due once it is 0 or more.
//   rem: cycles not charged yet, in eighths. Mostly the fraction of a cycle the last path left.
//   br: the target of the block's branch and whether it is taken.
//   v: the GPR value written last, so that the next handler need not load it. PassValues picks the forms that use it.
//   arg: the operands of the op that runs.
// Debt: code called from the middle of a block may need the right clock. The cycles of the words that have run are
//   then charged before the call. The exit still adds the cost of the whole path, so the same cycles are taken off rem
//   here, which can make it negative until then.
//
// cpuRegs.pc, the clock and the issue model are out of date while a tape runs. A handler that calls out writes them
// first (SyncFaultState); g_deferred says how far the block is, so IntMaterializeIssue can catch the model up.
//
// Loads and stores expect RAM in one piece at address 0. Their Far forms look the page up instead. Neighbouring ones
// are fused into pairs and runs, and JoinChains puts the sequences of no-jit-chains.inl into one function each.
//
// A write to the 64 byte lines of a page that hold code makes the page's blocks stale. They are used again if their
// words turn out the same, else rebuilt. A TLB change drops the blocks at the addresses it maps, and a changed setting
// or a full pool drops them all.
//
// An instruction without a handler of its own runs the interpreter's function (Op_Generic). To give it one, add a case
// to DecodeBodyOp, and a row to VForm so that it uses v.
// The speed profile knows these functions by name and shape: train it again (tools/train-pgo.sh) after changing one.

#include "no-jit-improvements.h"

#include "Common.h"
#include "COP0.h"
#include "Config.h"
#include "DebugTools/Breakpoints.h"
#include "EECycleRate.h"
#include "EeFpuModel.h"
#include "IopThread/IopThreadMode.h"
#include "R5900IssueModel.h"
#include "R5900OpcodeTables.h"
#include "VU.h"
#include "VUmicro.h"
#include "VuNeonInterp.h"
#include "ee_divtrace.h"
#include "vtlb.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstring>
#include <limits>
#include <utility>
#include <type_traits>
#include <unordered_map>
#include <vector>

#if defined(__aarch64__) || defined(_M_ARM64)
#include <arm_neon.h>
#endif

#ifdef PCSX2_RECOMPILER_TESTS
extern void (*g_cop2ReadHook)(u32 ee_pc, u32 op, u32 fs, const u32* lanes);
#endif

namespace NoJITImprovements
{
	static_assert(offsetof(EEVM_MemoryAllocMess, Main) == 0);
	static_assert(offsetof(EEVM_MemoryAllocMess, Scratch) == Ps2MemSize::TotalRam);
	static_assert(offsetof(EEVM_MemoryAllocMess, ROM) == Ps2MemSize::TotalRam + Ps2MemSize::Scratch);
	static_assert(offsetof(EEVM_MemoryAllocMess, ROM1) ==
				  Ps2MemSize::TotalRam + Ps2MemSize::Scratch + Ps2MemSize::Rom);
	static_assert(offsetof(EEVM_MemoryAllocMess, ROM2) ==
				  Ps2MemSize::TotalRam + Ps2MemSize::Scratch + Ps2MemSize::Rom + Ps2MemSize::Rom1);

	alignas(64) u8 g_ee_code_pages[kTrackedPageCount]{};
	u32 g_ee_pool_code[POOL_CAPACITY]{};
	u16 g_ee_pool_prefix[POOL_CAPACITY]{};
	EEInterpretFn g_ee_pool_fn[POOL_CAPACITY]{};
	alignas(64) EeTapeOp g_ee_pool_tape[POOL_CAPACITY]{};
	u32 g_active_block_phys_page = kNoActiveBlock;
	bool g_active_block_invalidated = false;
	DeferredIssue g_deferred{};
	bool g_branch_handled = false;

	namespace
	{
		static constexpr u32 kRomBytes = Ps2MemSize::Rom + Ps2MemSize::Rom1 + Ps2MemSize::Rom2;
		static constexpr u32 kMaxBlockPoolSlots = BLOCK_INSTRUCTION_CAPACITY + 3;

		// Headers in build order, so the hot ones share cache lines and no two pcs fight for one. 0 is no block.
		static std::array<EEBlockHeader, BLOCK_CACHE_SIZE> s_ee_blocks{};
		static std::array<u32, BLOCK_CACHE_SIZE> s_block_index{}; // the first header of each hash chain
		static u32 s_header_cursor = 1;
		static std::array<u64, kTrackedPageCount> s_code_lines{}; // the lines of each watched page that hold its blocks
		static std::array<u32, kTrackedPageCount> s_page_blocks{}; // the current blocks of each page, the last with a next of kLastOfPage
		static constexpr u32 kLastOfPage = ~0u;
		// A write of this many pages or words drops every block instead of looking for the ones it hit.
		static constexpr u32 kResetPages = 4096;
		static constexpr u32 kResetWords = 4096;
		static std::array<u32, 4> s_chain_barriers{~0u, ~0u, ~0u, ~0u};
		static u32 s_pool_cursor = 0;
		static bool s_last_skip_mpeg = false;
		static u32 s_cost_mode = 0; // see CostMode
		static std::array<u8, POOL_CAPACITY> s_spin_words; // of a pure block: its words but for NOPs, then 0xFF
		static bool s_last_fprs_relocated = false;
#if VU_NEON_INTERP
		static bool s_fpcr_chops = false; // the COP2 kernels need chop, and denormal operands read as zero
#endif
		// For a header that carries on another block's issue path, that block's header; 0 for one that starts a path.
		// Those headers are not in the hash chains: only the block before them links to them.
		static std::array<u16, BLOCK_CACHE_SIZE> s_path_prev{};
		// A tape stopped where this block's path goes on into its fall-through.
		static EEBlockHeader* s_goes_on = nullptr;

#ifdef PCSX2_RECOMPILER_TESTS
		// The core tests' counters. What these blocks add below only counts, or steers the tape for a test.
		static u64 s_tape_specialized_ops = 0;
		static u64 s_tape_chain_count = 0;
		static u64 s_tape_fused_ops = 0;
		static u64 s_tape_mmi_ops = 0;
		static u64 s_tape_cop2_ops = 0;
		static u64 s_tape_cop2_transfer_ops = 0;
		static u64 s_tape_run_ops = 0;
		static u64 s_tape_fpu_ops = 0;
		static u64 s_block_builds = 0;
		static u64 s_built_words = 0;
		static u64 s_build_classifies = 0;
		static u64 s_spin_skips = 0;
#endif

		// An op's operands in one word, which each op loads for the next one along with its handler: one load for both.
		static __fi u64 ArgOf(const EeTapeOp* op)
		{
			u64 arg;
			std::memcpy(&arg, &op->rd, sizeof(arg));
			return arg;
		}
		static __fi u8 Rd(u64 arg) { return static_cast<u8>(arg); }
		static __fi u8 Rs(u64 arg) { return static_cast<u8>(arg >> 8); }
		static __fi u8 Rt(u64 arg) { return static_cast<u8>(arg >> 16); }
		static __fi u8 Meta(u64 arg) { return static_cast<u8>(arg >> 24); }
		static __fi u32 Imm(u64 arg) { return static_cast<u32>(arg >> 32); }

#if EE_TAPE_DIRECT_THREADED
#define EE_RET_TYPE void EE_TAPE_CC
#define EE_TAPE_COLD [[gnu::cold, gnu::noinline]]
#define EE_NEXT() \
	do \
	{ \
		const EeTapeOp* const nextOp = op + 1; \
		EE_TAPE_MUSTTAIL return nextOp->fn(nextOp, gpr, ram, ctx, blk, br, rem, late, v, ArgOf(nextOp)); \
	} while (0)
#define EE_TAIL(...) \
	do \
	{ \
		EE_TAPE_MUSTTAIL return (__VA_ARGS__)(op, gpr, ram, ctx, blk, br, rem, late, v, arg); \
	} while (0)
#define EE_CHAIN_TO(next_blk) \
	do \
	{ \
		EEBlockHeader* const _next = (next_blk); \
		const EeTapeOp* const _nextOp = EntryOf(_next, ctx); \
		EE_TAPE_MUSTTAIL return _nextOp->fn(_nextOp, gpr, ram, ctx, _next, br, rem, late, reinterpret_cast<uptr>(blk), ArgOf(_nextOp)); \
	} while (0)
#define EE_STOP() \
	do \
	{ \
		SetClock(late); \
		return; \
	} while (0)
#else
#define EE_RET_TYPE const EeTapeOp*
#define EE_TAPE_COLD __noinline
#define EE_NEXT() return op + 1
#define EE_TAIL(...) return (__VA_ARGS__)(op, gpr, ram, ctx, blk, br, rem, late, v, arg)
#define EE_CHAIN_TO(next_blk) \
	do \
	{ \
		EEBlockHeader* const _next = (next_blk); \
		v = reinterpret_cast<uptr>(blk); \
		blk = _next; \
		return EntryOf(_next, ctx); \
	} while (0)
#define EE_STOP() \
	do \
	{ \
		SetClock(late); \
		return nullptr; \
	} while (0)
#endif

		// The handlers hand on the running block, its branch, the cycles not charged yet in eighths (rem) and how far the
		// clock is past the next event (late), so negative until one is due.
		// br: the target under these bits. kTestEvent: the clock or the next event may have moved since the block was entered.
		static constexpr u64 kTaken = 1ull << 32;
		static constexpr u64 kTestEvent = 1ull << 33;

		static EE_RET_TYPE Op_StopAt(EE_ARGS);
		static EE_RET_TYPE Op_NOP(EE_ARGS);
		template <bool Taken>
		static EE_RET_TYPE Op_Unlinked(EE_ARGS);

		// The tapes of a block that may not be entered now, and of the two that stand in for a link not made yet.
		static const EeTapeOp s_stop_tape[1] = {EeTapeOp{Op_StopAt}};
		static const EeTapeOp s_unlinked_tape[2] = {EeTapeOp{Op_Unlinked<false>}, EeTapeOp{Op_Unlinked<true>}};
		static EEBlockHeader s_unlinked[2] = {
			{.start_pc = ~0u, .tape = &s_unlinked_tape[0]}, {.start_pc = ~0u, .tape = &s_unlinked_tape[1]}};

		// v carries the block the tape comes from.
		static __fi const EeTapeOp* EntryOf(EEBlockHeader* next, EeExecCtx* ctx)
		{
#ifdef PCSX2_RECOMPILER_TESTS
			if (next->start_pc == ~0u || next->tape == s_stop_tape)
				return next->tape;
			if (next->start_pc == ctx->parkPc || ctx->chainedBlocks >= ctx->chainBudget)
				return s_stop_tape;
			++ctx->chainedBlocks;
			++s_tape_chain_count;
#endif
			return next->tape;
		}

		// The tape holds a GPR's number doubled, so that a load of its low half scales it in the address.
		static __fi u8 G(u32 reg)
		{
			return static_cast<u8>(reg * 2);
		}

		static __fi GPR_reg& Gpr(GPR_reg* gpr, u8 g)
		{
			return *reinterpret_cast<GPR_reg*>(reinterpret_cast<u64*>(gpr) + g);
		}

		// The other registers, relative to the GPRs. The tape holds an FPR's number as if the FPRs came after the GPRs.
		static_assert(offsetof(cpuRegistersPack, cpuRegs.GPR) == 0);

		static __fi cpuRegisters& Ee(GPR_reg* gpr)
		{
			return reinterpret_cast<cpuRegistersPack*>(gpr)->cpuRegs;
		}

		static __fi fpuRegisters& Fpu(GPR_reg* gpr)
		{
			return reinterpret_cast<cpuRegistersPack*>(gpr)->fpuRegs;
		}

		static __fi u8 F(u32 reg)
		{
			static_assert(sizeof(FPRreg) == sizeof(u64) && offsetof(cpuRegistersPack, fpuRegs.fpr) / sizeof(u64) + 31 <= 0xFF);
			return static_cast<u8>(offsetof(cpuRegistersPack, fpuRegs.fpr) / sizeof(u64) + reg);
		}

		static __fi u32 Fpr(GPR_reg* gpr, u8 f)
		{
			return static_cast<u32>(reinterpret_cast<FPRreg*>(gpr)[f].UD);
		}

		static __fi void SetFpr(GPR_reg* gpr, u8 f, u32 word)
		{
			reinterpret_cast<FPRreg*>(gpr)[f].UD = word;
		}

		// The low half of a GPR, from v if the block build saw that the handlers before this one left it there.
		template <u8 InV>
		static __fi u64 Read(GPR_reg* gpr, u8 g, u64 v)
		{
			return InV ? v : Gpr(gpr, g).UD[0];
		}

		static __fi u32 GetCacheIndex(u32 pc)
		{
			return ((pc >> 2) ^ (pc >> 18)) & (BLOCK_CACHE_SIZE - 1);
		}

		static __fi EEBlockHeader* FindBlock(u32 pc)
		{
			u32 id = s_block_index[GetCacheIndex(pc)];
			while (id != 0 && s_ee_blocks[id].start_pc != pc)
				id = s_ee_blocks[id].hash_next;
			return id != 0 ? &s_ee_blocks[id] : nullptr;
		}

		static __fi bool IsChainable(const EEBlockHeader* next, u32 expected_pc, const EeExecCtx* ctx)
		{
			if (next->start_pc != expected_pc || next->tape == s_stop_tape)
				return false;
#ifdef PCSX2_RECOMPILER_TESTS
			if (expected_pc == ctx->parkPc || ctx->chainedBlocks >= ctx->chainBudget)
				return false;
#endif
			return true;
		}

		static __fi s64 LateBy()
		{
			return static_cast<s64>(cpuRegs.cycle - cpuRegs.nextEventCycle);
		}

		static __fi void SetClock(s64 late)
		{
			cpuRegs.cycle = cpuRegs.nextEventCycle + late;
		}

		// The cycles not charged yet, as rem. At another EE cycle rate they have to be scaled with the block's: kRemScaled
		// makes rem one no plain exit takes, and so does kSlotSlow: an exception or a sync in the delay slot ended the
		// issue path. From rate 2 up a block can leave whole cycles, so there every exit is one of those.
		// Bit 32 takes the carry when a debt is paid back.
		static constexpr s64 kRemScaled = 1ll << 33;
		static constexpr s64 kSlotSlow = 1ll << 34;

		static __fi s8 CostRate()
		{
			return static_cast<s8>(s_cost_mode >> 8);
		}

		static __fi s64 OwedCycles(u32 raw)
		{
			return raw | (((s_cost_mode >> 2) & 3u) + (raw != 0) > 1u ? kRemScaled : 0);
		}

		// A plain exit only adds the block's cost, which leaves a fraction of a cycle as it is.
		static __fi bool IsOddExit(s64 rem)
		{
			return static_cast<u64>(rem) > 7;
		}

		// While the tape runs, g_deferred, the active page, cpuBlockCycles, cpuRegs.cycle and cpuRegs.branch are stale.
		// Whatever calls out to code that can read them, throw or stop the tape writes them first.
		static __fi void PublishBlock(const EeExecCtx* ctx, const EEBlockHeader* blk, s64 rem, s64 late)
		{
			g_deferred.block = blk;
			BeginActiveBlock(blk->phys_page);
			*ctx->cpuBlockCycles = static_cast<u32>(rem);
			SetClock(late);
		}

		static __fi void SyncFaultState(const EeTapeOp* op, const EeExecCtx* ctx, const EEBlockHeader* blk, u64 br, s64 rem, s64 late)
		{
			PublishBlock(ctx, blk, rem, late);
			const u32 idx = op->meta;
			cpuRegs.pc = blk->start_pc + ((idx + 1u) << 2);
			cpuRegs.code = g_ee_pool_code[blk->pool_offset + idx];
			if (idx < blk->instruction_count)
			{
				g_deferred.count = idx + 1u;
				g_deferred.delay_ran = false;
			}
			else
			{
				g_deferred.count = blk->instruction_count;
				g_deferred.delay_ran = true;
				if (br & kTaken)
					cpuRegs.branch = 1;
			}
			*ctx->lastBranchToPtr = ctx->lastBranchTo;
		}

		// After a call-out from `op`: false if the tape has to stop. Otherwise picks up the cycles the call left and, in
		// a delay slot, what it did to the branch.
		static __fi bool ResumeAfterCall(const EeTapeOp* op, const EeExecCtx* ctx, const EEBlockHeader* blk, u64& br, s64& rem, s64& late)
		{
			late = LateBy();
			br |= kTestEvent;
			if (op->meta < blk->instruction_count)
			{
				if (!g_deferred.block) [[unlikely]]
					return false;
				if (ConsumeActiveBlockInvalidated()) [[unlikely]]
				{
					IntMaterializeIssue();
					return false;
				}
			}
			else if (!g_deferred.block || ((br & kTaken) != 0 && cpuRegs.branch == 0)) [[unlikely]]
			{
				rem = OwedCycles(*ctx->cpuBlockCycles) | kSlotSlow;
				return true;
			}
			else if (br & kTaken)
			{
				cpuRegs.branch = 0;
			}
			rem = OwedCycles(*ctx->cpuBlockCycles);
			return true;
		}

		// Cold slowpaths (all EE_TAPE_CC + noinline so hot handlers stay frameless).
		template <bool IsStore>
		EE_TAPE_COLD static EE_RET_TYPE Slow_AddrErr(EE_ARGS)
		{
			SyncFaultState(op, ctx, blk, br, rem, late);
			const u32 addr = static_cast<u32>(Gpr(gpr, op->rs).UD[0]) + op->imm;
			Console.Error("Address Error, addr=0x%x [%s]", addr, IsStore ? "store" : "load");
			Cpu->CancelInstruction();
			late = LateBy();
			EE_STOP();
		}

		template <bool IsStore>
		EE_TAPE_COLD static EE_RET_TYPE Slow_Lwc1Swc1Unaligned(EE_ARGS)
		{
			Console.Error(IsStore ? "FPU (SWC1 Opcode): Invalid Unaligned Memory Address" :
									"FPU (LWC1 Opcode): Invalid Unaligned Memory Address");
			EE_NEXT();
		}

		template <typename T, bool Signed, bool WriteDest, bool TimerSync>
		EE_TAPE_COLD static EE_RET_TYPE Slow_Read(EE_ARGS)
		{
			SyncFaultState(op, ctx, blk, br, rem, late);
			const u32 addr = static_cast<u32>(Gpr(gpr, op->rs).UD[0]) + op->imm;
			const T val = vtlb_memRead<T>(addr);
			if constexpr (WriteDest)
			{
				if constexpr (Signed)
					Gpr(gpr, op->rd).UD[0] = v = static_cast<u64>(static_cast<s64>(static_cast<std::make_signed_t<T>>(val)));
				else
					Gpr(gpr, op->rd).UD[0] = v = static_cast<u64>(val);

				if constexpr (TimerSync)
				{
					if ((addr & 0xFFFFE000u) == 0x10000000u)
					{
						intUpdateCPUCycles();
						intEventTest();
					}
				}
			}
			if (!ResumeAfterCall(op, ctx, blk, br, rem, late)) [[unlikely]]
				EE_STOP();
			EE_NEXT();
		}

		template <bool WriteDest>
		EE_TAPE_COLD static EE_RET_TYPE Slow_LQ(EE_ARGS)
		{
			SyncFaultState(op, ctx, blk, br, rem, late);
			const u32 addr = (static_cast<u32>(Gpr(gpr, op->rs).UD[0]) + op->imm) & ~0xFu;
			const r128 val = vtlb_memRead128(addr);
			if constexpr (WriteDest)
				r128_store(&Gpr(gpr, op->rd).UQ, val);
			if (!ResumeAfterCall(op, ctx, blk, br, rem, late)) [[unlikely]]
				EE_STOP();
			EE_NEXT();
		}

		EE_TAPE_COLD static EE_RET_TYPE Slow_LWC1(EE_ARGS)
		{
			SyncFaultState(op, ctx, blk, br, rem, late);
			const u32 addr = static_cast<u32>(Gpr(gpr, op->rs).UD[0]) + op->imm;
			SetFpr(gpr, op->rd, vtlb_memRead<u32>(addr));
			if (!ResumeAfterCall(op, ctx, blk, br, rem, late)) [[unlikely]]
				EE_STOP();
			EE_NEXT();
		}

		template <typename T>
		EE_TAPE_COLD static EE_RET_TYPE Slow_Write(EE_ARGS)
		{
			SyncFaultState(op, ctx, blk, br, rem, late);
			const u32 addr = static_cast<u32>(Gpr(gpr, op->rs).UD[0]) + op->imm;
			if constexpr (sizeof(T) == 1)
				vtlb_memWrite<u8>(addr, static_cast<u8>(Gpr(gpr, op->rt).UD[0]));
			else if constexpr (sizeof(T) == 2)
				vtlb_memWrite<u16>(addr, static_cast<u16>(Gpr(gpr, op->rt).UD[0]));
			else if constexpr (sizeof(T) == 4)
				vtlb_memWrite<u32>(addr, static_cast<u32>(Gpr(gpr, op->rt).UD[0]));
			else
				vtlb_memWrite<u64>(addr, Gpr(gpr, op->rt).UD[0]);
			if (!ResumeAfterCall(op, ctx, blk, br, rem, late)) [[unlikely]]
				EE_STOP();
			EE_NEXT();
		}

		EE_TAPE_COLD static EE_RET_TYPE Slow_SQ(EE_ARGS)
		{
			SyncFaultState(op, ctx, blk, br, rem, late);
			const u32 addr = (static_cast<u32>(Gpr(gpr, op->rs).UD[0]) + op->imm) & ~0xFu;
			vtlb_memWrite128(addr, r128_load(&Gpr(gpr, op->rt).UQ));
			if (!ResumeAfterCall(op, ctx, blk, br, rem, late)) [[unlikely]]
				EE_STOP();
			EE_NEXT();
		}

		EE_TAPE_COLD static EE_RET_TYPE Slow_SWC1(EE_ARGS)
		{
			SyncFaultState(op, ctx, blk, br, rem, late);
			const u32 addr = static_cast<u32>(Gpr(gpr, op->rs).UD[0]) + op->imm;
			vtlb_memWrite<u32>(addr, Fpr(gpr, op->rt));
			if (!ResumeAfterCall(op, ctx, blk, br, rem, late)) [[unlikely]]
				EE_STOP();
			EE_NEXT();
		}

		// The 64 byte lines of a page that a range from `offset` touches, up to the page's end.
		static __fi u64 LinesOf(u32 offset, u32 bytes)
		{
			const u32 first = offset >> 6;
			const u32 last = std::min(offset + bytes - 1u, 0xFFFu) >> 6;
			return (~0ull << first) & (~0ull >> (63u - last));
		}

		// After a store of `Bytes` to a page that holds code.
		template <u32 Bytes>
		EE_TAPE_COLD static EE_RET_TYPE Slow_SmcWrite(EE_ARGS)
		{
			const u32 addr = static_cast<u32>(Gpr(gpr, op->rs).UD[0]) + op->imm;
			const uptr p = vtlb_private::vtlbdata.vmap[addr >> 12].assumePtr(addr);
			const uptr offset = p - ram;
			// SQ stores to the address below an unaligned one, SQC2 to that itself.
			const u32 bytes = Bytes == 16 && (addr & 15u) != 0 ? 31u : Bytes;
			if ((s_code_lines[offset >> 12] & LinesOf(static_cast<u32>(offset & (Bytes == 16 ? 0xFF0u : 0xFFFu)), bytes)) == 0) [[likely]]
				EE_NEXT();

			BeginActiveBlock(blk->phys_page);
			OnCodePageWritten(static_cast<u32>(offset >> 12));
			if (op->meta < blk->instruction_count && ConsumeActiveBlockInvalidated()) [[unlikely]]
			{
				SyncFaultState(op, ctx, blk, br, rem, late);
				IntMaterializeIssue();
				late = LateBy();
				EE_STOP();
			}
			EE_NEXT();
		}

		// Steps a pair's two instructions, or a run's op->rd, through the pool.
		template <u32 Steps = 2, bool SetV = false>
		EE_TAPE_COLD static EE_RET_TYPE Slow_PairFallback(EE_ARGS)
		{
			PublishBlock(ctx, blk, rem, late);
			const u32 base_idx = op->meta;
			const u32 steps = Steps ? Steps : op->rd;
			for (u32 step = 0; step < steps; ++step)
			{
				const u32 idx = base_idx + step;
				const u32 next_pc = blk->start_pc + ((idx + 1u) << 2);
				cpuRegs.pc = next_pc;
				cpuRegs.code = g_ee_pool_code[blk->pool_offset + idx];
				g_deferred.count = idx + 1u;
				g_deferred.delay_ran = false;
				g_ee_pool_fn[blk->pool_offset + idx]();

				if (!ResumeAfterCall(op, ctx, blk, br, rem, late)) [[unlikely]]
					EE_STOP();
				if (cpuRegs.pc != next_pc) [[unlikely]]
				{
					IntMaterializeIssue();
					late = LateBy();
					EE_STOP();
				}
			}
			if constexpr (SetV)
				v = Gpr(gpr, op->rd).UD[0];
			EE_NEXT();
		}

		EE_TAPE_COLD static EE_RET_TYPE Slow_BeqBneNotTaken(EE_ARGS)
		{
			SyncFaultState(op, ctx, blk, br, rem, late);
			intEventTest();
			if (!ResumeAfterCall(op, ctx, blk, br, rem, late)) [[unlikely]]
				EE_STOP();
			if ((cpuRegs.pc & 0xFFFu) == 0) [[unlikely]] // the event may have written the delay slot, see Op_DelayOnNextPage
			{
				IntMaterializeIssue();
				late = LateBy();
				EE_STOP();
			}
			br = 0;
			EE_NEXT();
		}

		static constexpr u32 kProfileRuns = 64;
		struct EeProfile
		{
			u32 target; // of a register branch, the likely one
			u8 runs[2]; // elsewhere, and to `target`
		};
		static std::array<EeProfile, BLOCK_CACHE_SIZE> s_profile{};

		// A register branch goes its first runs without a link, to find its likely target. True once it can have one.
		static bool CountTarget(const EEBlockHeader* blk, u32 pc)
		{
			EeProfile& p = s_profile[blk - s_ee_blocks.data()];
			if (p.runs[0] + p.runs[1] >= kProfileRuns)
				return true;
			if (p.target != pc && p.runs[0] >= p.runs[1])
				p = {.target = pc};
			++p.runs[p.target == pc];
			return false;
		}

		// taken_link of a register branch leads to its likely target, fallthrough_link to the last of the others.
		static void SetLink(EEBlockHeader* blk, bool taken, EEBlockHeader* next)
		{
			if (taken && blk->taken_pc == 0)
			{
				const u32 target = s_profile[blk - s_ee_blocks.data()].target;
				EEBlockHeader* const likely = blk->taken_link->start_pc == target ? blk->taken_link : FindBlock(target);
				if (likely && likely != next)
				{
					blk->taken_link = likely;
					taken = false;
				}
			}
			(taken ? blk->taken_link : blk->fallthrough_link) = next;
		}

		// No link leads to the next block yet, or a register branch goes elsewhere: look it up, or leave the tape.
		template <bool Taken>
		EE_TAPE_COLD static EE_RET_TYPE Slow_Chain(EE_ARGS)
		{
			const u32 pc = Taken ? static_cast<u32>(br) : blk->fallthrough_pc;
			if (EEBlockHeader* const next = FindBlock(pc))
			{
				if (!Taken || blk->taken_pc != 0 || CountTarget(blk, pc))
					SetLink(blk, Taken, next);
				EE_CHAIN_TO(next);
			}
			cpuRegs.pc = pc;
			g_deferred.block = nullptr;
			*ctx->cpuBlockCycles = static_cast<u32>(rem);
			EE_STOP();
		}

		template <bool Taken>
		static EE_RET_TYPE Op_Unlinked(EE_ARGS)
		{
			blk = reinterpret_cast<EEBlockHeader*>(static_cast<uptr>(v));
			EE_TAIL(Slow_Chain<Taken>);
		}

		static EE_RET_TYPE Op_StopAt(EE_ARGS)
		{
			cpuRegs.pc = blk->start_pc;
			g_deferred.block = nullptr;
			*ctx->cpuBlockCycles = static_cast<u32>(rem);
			EE_STOP();
		}

		static bool IsCacheEnabled();
		static bool IsCacheOutdated();
		static bool IsCurrent(EEBlockHeader& hdr, u32 pc);

		// The block has ended and left cpuRegs as the run loop needs it. Does what that would, on the tape if it can.
		// Only an event can change the settings.
		template <bool kAfterEvent = false>
		EE_TAPE_COLD static EE_RET_TYPE Slow_GoOn(EE_ARGS)
		{
			late = LateBy();
			if (cpuRegs.branch == 0 && IntIsPathStart() && IsCacheEnabled() && !(kAfterEvent && IsCacheOutdated()))
			{
				EEBlockHeader* const next = FindBlock(cpuRegs.pc);
				if (next && IsCurrent(*next, cpuRegs.pc) && next->tape != s_stop_tape)
				{
					rem = OwedCycles(*ctx->cpuBlockCycles);
					br = kTestEvent;
					EE_CHAIN_TO(next);
				}
			}
			EE_STOP();
		}

		EE_TAPE_COLD static EE_RET_TYPE Slow_NotTakenEvent(EE_ARGS)
		{
			cpuRegs.pc = blk->fallthrough_pc;
			SetClock(late);
			g_deferred.block = nullptr;
			*ctx->cpuBlockCycles = static_cast<u32>(rem);
			*ctx->lastBranchToPtr = ctx->lastBranchTo;
			intEventTest();
			EE_TAIL(Slow_GoOn<true>);
		}

		EE_TAPE_COLD static EE_RET_TYPE Slow_TakenBranchExit(EE_ARGS)
		{
			SetClock(late);
			const u32 tar = static_cast<u32>(br);
			if (rem & kSlotSlow)
			{
				if (cpuRegs.branch == 0)
				{
					// An exception: the branch is not taken, but it still settles the clock, as doBranch does.
					*ctx->lastBranchToPtr = ctx->lastBranchTo;
					intUpdateCPUCycles();
					if (static_cast<s64>(cpuRegs.cycle - cpuRegs.nextEventCycle) >= 0)
						intEventTest();
					late = LateBy();
					EE_STOP();
				}
				IntIssueEndPathForTarget(tar);
			}
			else
			{
				*ctx->cpuBlockCycles = static_cast<u32>(rem) + EEBlockHeader::Eighths(blk->taken_cost);
				g_deferred.block = nullptr;
			}
			cpuRegs.pc = blk->fallthrough_pc;
			*ctx->lastBranchToPtr = ctx->lastBranchTo;
			IntFinishTakenBranch(tar);
			ctx->lastBranchTo = tar;
			EE_TAIL(Slow_GoOn<true>);
		}

		EE_TAPE_COLD static EE_RET_TYPE Slow_TakenEventExit(EE_ARGS)
		{
			cpuRegs.pc = static_cast<u32>(br);
			SetClock(late);
			g_deferred.block = nullptr;
			*ctx->cpuBlockCycles = static_cast<u32>(rem);
			*ctx->lastBranchToPtr = ctx->lastBranchTo;
			intEventTest();
			EE_TAIL(Slow_GoOn<true>);
		}

		// A register branch to another block than the last time.
		EE_TAPE_COLD static EE_RET_TYPE Slow_TakenElsewhere(EE_ARGS)
		{
			if (late >= 0)
				EE_TAIL(Slow_TakenEventExit);
			if (blk->fallthrough_link->start_pc == static_cast<u32>(br))
				EE_CHAIN_TO(blk->fallthrough_link);
			// With the likely target linked, only the other link changes.
			EEBlockHeader* const next = blk->taken_link != &s_unlinked[1] ? FindBlock(static_cast<u32>(br)) : nullptr;
			if (!next)
				EE_TAIL(Slow_Chain<true>);
			blk->fallthrough_link = next;
			EE_CHAIN_TO(next);
		}

		// Charges a block as intUpdateCPUCycles does.
		static __fi void ChargeOdd(EeExecCtx* ctx, s64& rem, s64& late, u16 cost)
		{
			u32 raw = static_cast<u32>(rem) + EEBlockHeader::Eighths(cost);
#ifdef PCSX2_RECOMPILER_TESTS
			if (R5900::Issue::g_testExtraPer1024 != 0)
			{
				SetClock(late);
				g_deferred.block = nullptr;
				*ctx->cpuBlockCycles = raw;
				intUpdateCPUCycles();
				rem = OwedCycles(*ctx->cpuBlockCycles);
				late = LateBy();
				return;
			}
#endif
			late += ScaleBlockCycles(raw, CostRate());
			rem = OwedCycles(raw);
		}

		// How a branch goes on. OnTape: the delay slot and an Op_Term_BranchExit follow it. The others leave the block:
		// Spin offers each back edge of a pure block to SkipSpinLaps, WaitLoop may be a loop intCheckWaitLoop skips.
		enum class Exit : u8
		{
			OnTape,
			Plain,
			WaitLoop,
			Spin,
		};

		template <Exit kExit>
		[[gnu::always_inline]] static EE_RET_TYPE BranchExit(EE_ARGS);

		template <Exit kExit>
		static EE_RET_TYPE Op_Term_BranchExit(EE_ARGS);

		EE_TAPE_COLD static EE_RET_TYPE Slow_SpinBackEdge(EE_ARGS);

		// The exits of a block that owes more than a fraction of a cycle, or has to scale it.
		static EE_RET_TYPE OddExit(EE_ARGS)
		{
			if (rem & kSlotSlow) [[unlikely]]
				EE_TAIL(Slow_TakenBranchExit);
			const u32 tar = static_cast<u32>(br);
			ctx->lastBranchTo = tar;
			cpuRegs.branch = 0;
			ChargeOdd(ctx, rem, late, blk->taken_cost);
			if (late >= 0) [[unlikely]]
				EE_TAIL(Slow_TakenEventExit);
			if (op->fn == Op_Term_BranchExit<Exit::Spin>)
				EE_TAIL(Slow_SpinBackEdge);
			if (blk->taken_link->start_pc == tar) [[likely]]
				EE_CHAIN_TO(blk->taken_link);
			EE_TAIL(Slow_Chain<true>);
		}

		static EE_RET_TYPE OddNotTaken(EE_ARGS)
		{
			if (rem & kSlotSlow) [[unlikely]]
				EE_STOP();
			ChargeOdd(ctx, rem, late, blk->not_taken_cost);
			if (late >= 0) [[unlikely]]
				EE_TAIL(Slow_NotTakenEvent);
			EE_CHAIN_TO(blk->fallthrough_link);
		}

		// A branch not taken ends the block as a taken one does, as in the JIT: the clock moves on and events get
		// their turn. Otherwise a DMA the block started waits for the next taken branch, behind the next one started.
		[[gnu::always_inline]] static EE_RET_TYPE NotTakenExit(EE_ARGS)
		{
			if (IsOddExit(rem)) [[unlikely]]
				EE_TAIL(OddNotTaken);
			late += blk->not_taken_charge;
			if (late >= 0) [[unlikely]]
				EE_TAIL(Slow_NotTakenEvent);
			EE_CHAIN_TO(blk->fallthrough_link);
		}

		// kSucc is the handler of the next op on the tape, when the block build put it there: a direct jump instead
		// of a dispatch. The exit of a branch whose delay slot this op is runs in place.
#define EE_NEXT_OR_SUCC() \
	do \
	{ \
		if constexpr (kSucc == nullptr) \
			EE_NEXT(); \
		else \
		{ \
			++op; \
			if constexpr (kSucc == &Op_Term_BranchExit<Exit::Plain>) \
				EE_TAIL(BranchExit<Exit::Plain>); \
			else if constexpr (kSucc == &Op_Term_BranchExit<Exit::WaitLoop>) \
				EE_TAIL(BranchExit<Exit::WaitLoop>); \
			else \
			{ \
				arg = ArgOf(op); \
				EE_TAIL(kSucc); \
			} \
		} \
	} while (0)

		// Hot ALU / immediate handlers.
		static EE_RET_TYPE Op_NOP(EE_ARGS)
		{
			EE_NEXT();
		}

		template <u8 kV = 0, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_ADDIU(EE_ARGS)
		{
			Gpr(gpr, Rd(arg)).UD[0] = v = static_cast<u64>(static_cast<s64>(static_cast<s32>(static_cast<u32>(Read<kV & 1>(gpr, Rs(arg), v)) + Imm(arg))));
			EE_NEXT_OR_SUCC();
		}

		template <u8 kV = 0, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_DADDIU(EE_ARGS)
		{
			Gpr(gpr, Rd(arg)).UD[0] = v = static_cast<u64>(static_cast<s64>(Read<kV & 1>(gpr, Rs(arg), v) + static_cast<u64>(static_cast<s64>(static_cast<s32>(Imm(arg))))));
			EE_NEXT_OR_SUCC();
		}

		template <u8 kV = 0, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_ANDI(EE_ARGS)
		{
			Gpr(gpr, Rd(arg)).UD[0] = v = static_cast<u64>(static_cast<s64>(Read<kV & 1>(gpr, Rs(arg), v) & static_cast<u64>(Imm(arg))));
			EE_NEXT_OR_SUCC();
		}

		template <u8 kV = 0, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_ORI(EE_ARGS)
		{
			Gpr(gpr, Rd(arg)).UD[0] = v = static_cast<u64>(static_cast<s64>(Read<kV & 1>(gpr, Rs(arg), v) | static_cast<u64>(Imm(arg))));
			EE_NEXT_OR_SUCC();
		}

		template <u8 kV = 0, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_XORI(EE_ARGS)
		{
			Gpr(gpr, Rd(arg)).UD[0] = v = static_cast<u64>(static_cast<s64>(Read<kV & 1>(gpr, Rs(arg), v) ^ static_cast<u64>(Imm(arg))));
			EE_NEXT_OR_SUCC();
		}

		template <EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_LUI(EE_ARGS)
		{
			Gpr(gpr, Rd(arg)).UD[0] = v = static_cast<u64>(static_cast<s64>(static_cast<s32>(Imm(arg))));
			EE_NEXT_OR_SUCC();
		}

		template <u8 kV = 0, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_SLTI(EE_ARGS)
		{
			Gpr(gpr, Rd(arg)).UD[0] = v = static_cast<u64>(static_cast<s64>((static_cast<s64>(Read<kV & 1>(gpr, Rs(arg), v)) < static_cast<s64>(static_cast<s32>(Imm(arg)))) ? 1u : 0u));
			EE_NEXT_OR_SUCC();
		}

		template <u8 kV = 0, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_SLTIU(EE_ARGS)
		{
			Gpr(gpr, Rd(arg)).UD[0] = v =
				(Read<kV & 1>(gpr, Rs(arg), v) < static_cast<u64>(static_cast<s64>(static_cast<s32>(Imm(arg))))) ? 1u : 0u;
			EE_NEXT_OR_SUCC();
		}

		template <u8 kV = 0, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_ADDU(EE_ARGS)
		{
			Gpr(gpr, Rd(arg)).UD[0] = v = static_cast<u64>(static_cast<s64>(static_cast<s32>(static_cast<u32>(Read<kV & 1>(gpr, Rs(arg), v)) + static_cast<u32>(Read<kV & 2>(gpr, Rt(arg), v)))));
			EE_NEXT_OR_SUCC();
		}

		template <u8 kV = 0, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_SUBU(EE_ARGS)
		{
			Gpr(gpr, Rd(arg)).UD[0] = v = static_cast<u64>(static_cast<s64>(static_cast<s32>(static_cast<u32>(Read<kV & 1>(gpr, Rs(arg), v)) - static_cast<u32>(Read<kV & 2>(gpr, Rt(arg), v)))));
			EE_NEXT_OR_SUCC();
		}

		template <u8 kV = 0, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_DADDU(EE_ARGS)
		{
			Gpr(gpr, Rd(arg)).UD[0] = v = static_cast<u64>(static_cast<s64>(Read<kV & 1>(gpr, Rs(arg), v) + Read<kV & 2>(gpr, Rt(arg), v)));
			EE_NEXT_OR_SUCC();
		}

		template <u8 kV = 0, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_DSUBU(EE_ARGS)
		{
			Gpr(gpr, Rd(arg)).UD[0] = v = static_cast<u64>(static_cast<s64>(Read<kV & 1>(gpr, Rs(arg), v) - Read<kV & 2>(gpr, Rt(arg), v)));
			EE_NEXT_OR_SUCC();
		}

		// Half 1 is MULT1 and MULTU1, which use the upper words of HI and LO.
		template <bool Unsigned, int Half, bool WriteRd, u8 kV = 0, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_Mult(EE_ARGS)
		{
			const s64 res = Unsigned ? static_cast<s64>(static_cast<u64>(static_cast<u32>(Read<kV & 1>(gpr, Rs(arg), v))) * static_cast<u32>(Read<kV & 2>(gpr, Rt(arg), v))) :
									   static_cast<s64>(static_cast<s32>(Read<kV & 1>(gpr, Rs(arg), v))) * static_cast<s32>(Read<kV & 2>(gpr, Rt(arg), v));
			Ee(gpr).LO.SD[Half] = static_cast<s32>(res);
			Ee(gpr).HI.SD[Half] = static_cast<s32>(res >> 32);
			if constexpr (WriteRd)
				Gpr(gpr, Rd(arg)).UD[0] = v = static_cast<u64>(static_cast<s64>(Ee(gpr).LO.UD[Half]));
			EE_NEXT_OR_SUCC();
		}

		// Half 1 is DIV1 and DIVU1.
		template <bool Unsigned, int Half>
		static EE_RET_TYPE Op_Div(EE_ARGS)
		{
			const u32 a = static_cast<u32>(Gpr(gpr, Rs(arg)).UD[0]);
			const u32 b = static_cast<u32>(Gpr(gpr, Rt(arg)).UD[0]);
			u32 quotient, remainder;
			if (b == 0) [[unlikely]]
			{
				quotient = (!Unsigned && static_cast<s32>(a) < 0) ? 1u : ~0u;
				remainder = a;
			}
			else
			{
				if (!Unsigned && b == ~0u) [[unlikely]] // INT_MIN / -1 wraps
					quotient = 0u - a;
				else
					quotient = Unsigned ? a / b : static_cast<u32>(static_cast<s32>(a) / static_cast<s32>(b));
				remainder = a - quotient * b;
			}
			Ee(gpr).LO.SD[Half] = static_cast<s32>(quotient);
			Ee(gpr).HI.SD[Half] = static_cast<s32>(remainder);
			EE_NEXT();
		}

		template <bool Hi, int Half, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_MFHiLo(EE_ARGS)
		{
			Gpr(gpr, Rd(arg)).UD[0] = v = static_cast<u64>(static_cast<s64>((Hi ? Ee(gpr).HI : Ee(gpr).LO).UD[Half]));
			EE_NEXT_OR_SUCC();
		}

		template <bool Hi, int Half, u8 kV = 0, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_MTHiLo(EE_ARGS)
		{
			(Hi ? Ee(gpr).HI : Ee(gpr).LO).UD[Half] = Read<kV & 1>(gpr, Rs(arg), v);
			EE_NEXT_OR_SUCC();
		}

		static EE_RET_TYPE Op_PLZCW(EE_ARGS)
		{
			const s32 lo = static_cast<s32>(Gpr(gpr, Rs(arg)).UD[0]);
			const s32 hi = Gpr(gpr, Rs(arg)).SL[1];
			Gpr(gpr, Rd(arg)).UL[0] = Common::CountLeadingSignBits(lo) - 1;
			Gpr(gpr, Rd(arg)).UL[1] = Common::CountLeadingSignBits(hi) - 1;
			EE_NEXT();
		}

		template <u8 kV = 0, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_AND(EE_ARGS)
		{
			Gpr(gpr, Rd(arg)).UD[0] = v = static_cast<u64>(static_cast<s64>(Read<kV & 1>(gpr, Rs(arg), v) & Read<kV & 2>(gpr, Rt(arg), v)));
			EE_NEXT_OR_SUCC();
		}

		template <u8 kV = 0, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_OR(EE_ARGS)
		{
			Gpr(gpr, Rd(arg)).UD[0] = v = static_cast<u64>(static_cast<s64>(Read<kV & 1>(gpr, Rs(arg), v) | Read<kV & 2>(gpr, Rt(arg), v)));
			EE_NEXT_OR_SUCC();
		}

		template <u8 kV = 0, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_XOR(EE_ARGS)
		{
			Gpr(gpr, Rd(arg)).UD[0] = v = static_cast<u64>(static_cast<s64>(Read<kV & 1>(gpr, Rs(arg), v) ^ Read<kV & 2>(gpr, Rt(arg), v)));
			EE_NEXT_OR_SUCC();
		}

		template <u8 kV = 0, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_NOR(EE_ARGS)
		{
			Gpr(gpr, Rd(arg)).UD[0] = v = static_cast<u64>(static_cast<s64>(~(Read<kV & 1>(gpr, Rs(arg), v) | Read<kV & 2>(gpr, Rt(arg), v))));
			EE_NEXT_OR_SUCC();
		}

		template <u8 kV = 0, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_SLT(EE_ARGS)
		{
			Gpr(gpr, Rd(arg)).UD[0] = v = static_cast<u64>(static_cast<s64>((static_cast<s64>(Read<kV & 1>(gpr, Rs(arg), v)) < static_cast<s64>(Read<kV & 2>(gpr, Rt(arg), v))) ? 1u : 0u));
			EE_NEXT_OR_SUCC();
		}

		template <u8 kV = 0, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_SLTU(EE_ARGS)
		{
			Gpr(gpr, Rd(arg)).UD[0] = v = static_cast<u64>(static_cast<s64>((Read<kV & 1>(gpr, Rs(arg), v) < Read<kV & 2>(gpr, Rt(arg), v)) ? 1u : 0u));
			EE_NEXT_OR_SUCC();
		}

		template <u8 kV = 0, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_MOVZ(EE_ARGS)
		{
			if (Read<kV & 2>(gpr, Rt(arg), v) == 0)
				Gpr(gpr, Rd(arg)).UD[0] = Read<kV & 1>(gpr, Rs(arg), v);
			EE_NEXT_OR_SUCC();
		}

		template <u8 kV = 0, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_MOVN(EE_ARGS)
		{
			if (Read<kV & 2>(gpr, Rt(arg), v) != 0)
				Gpr(gpr, Rd(arg)).UD[0] = Read<kV & 1>(gpr, Rs(arg), v);
			EE_NEXT_OR_SUCC();
		}

		// Hot COP0 / COP1 register transfers.
		template <u8 kV = 0, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_MTC1(EE_ARGS)
		{
			SetFpr(gpr, Rd(arg), static_cast<u32>(Read<kV & 2>(gpr, Rt(arg), v)));
			EE_NEXT_OR_SUCC();
		}

		template <EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_MFC1(EE_ARGS)
		{
			Gpr(gpr, Rd(arg)).UD[0] = v = static_cast<u64>(static_cast<s64>(static_cast<s32>(Fpr(gpr, Rs(arg)))));
			EE_NEXT_OR_SUCC();
		}

		/*	COP1 .S ops: fd in rd, fs in rs, ft in rt. The adder and multiplier
			run EeFpuModel::Chop in any host round mode; anything it declines goes to
			the interpreter's own op, which runs the full model. */
		static constexpr u32 kFcrOU = 0x00008000u | 0x00004000u;
		static constexpr u32 kFcrC = 0x00800000u;

		EE_TAPE_COLD static EE_RET_TYPE Slow_Cop1(EE_ARGS)
		{
			const u32 slot = blk->pool_offset + op->meta;
			cpuRegs.code = g_ee_pool_code[slot];
			g_ee_pool_fn[slot]();
			EE_NEXT();
		}

		template <bool IsSub, bool ToAcc, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_AddSubS(EE_ARGS)
		{
			const u32 fs = Fpr(gpr, Rs(arg));
			const u32 ft = Fpr(gpr, Rt(arg));
			if (!EeFpuModel::Chop::AddSubOperand(fs) || !EeFpuModel::Chop::AddSubOperand(ft)) [[unlikely]]
				EE_TAIL(Slow_Cop1);
			const u32 r = EeFpuModel::Chop::AddSub(fs, ft, IsSub);
			if constexpr (ToAcc)
				Fpu(gpr).ACC.UD = r;
			else
				SetFpr(gpr, Rd(arg), r);
			Fpu(gpr).fprc[31] &= ~kFcrOU;
			EE_NEXT_OR_SUCC();
		}

		template <bool ToAcc, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_MulS(EE_ARGS)
		{
			u32 r;
			if (!EeFpuModel::Chop::Mul(Fpr(gpr, Rs(arg)), Fpr(gpr, Rt(arg)), r)) [[unlikely]]
				EE_TAIL(Slow_Cop1);
			if constexpr (ToAcc)
				Fpu(gpr).ACC.UD = r;
			else
				SetFpr(gpr, Rd(arg), r);
			Fpu(gpr).fprc[31] &= ~kFcrOU;
			EE_NEXT_OR_SUCC();
		}

		template <bool IsSub, bool ToAcc>
		static EE_RET_TYPE Op_MaddSubS(EE_ARGS)
		{
			u32 r;
			if (!EeFpuModel::Chop::MulAdd(static_cast<u32>(Fpu(gpr).ACC.UD), Fpr(gpr, Rs(arg)),
					Fpr(gpr, Rt(arg)), IsSub, r)) [[unlikely]]
				EE_TAIL(Slow_Cop1);
			if constexpr (ToAcc)
				Fpu(gpr).ACC.UD = r;
			else
				SetFpr(gpr, Rd(arg), r);
			Fpu(gpr).fprc[31] &= ~kFcrOU;
			EE_NEXT();
		}

		static EE_RET_TYPE Op_ABS_S(EE_ARGS)
		{
			SetFpr(gpr, Rd(arg), Fpr(gpr, Rs(arg)) & 0x7FFFFFFFu);
			Fpu(gpr).fprc[31] &= ~kFcrOU;
			EE_NEXT();
		}

		static EE_RET_TYPE Op_NEG_S(EE_ARGS)
		{
			SetFpr(gpr, Rd(arg), Fpr(gpr, Rs(arg)) ^ 0x80000000u);
			Fpu(gpr).fprc[31] &= ~kFcrOU;
			EE_NEXT();
		}

		template <EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_MOV_S(EE_ARGS)
		{
			SetFpr(gpr, Rd(arg), Fpr(gpr, Rs(arg)));
			EE_NEXT_OR_SUCC();
		}

		template <bool IsMax>
		static EE_RET_TYPE Op_MaxMinS(EE_ARGS)
		{
			const s32 a = static_cast<s32>(Fpr(gpr, Rs(arg)));
			const s32 b = static_cast<s32>(Fpr(gpr, Rt(arg)));
			// fp_max/fp_min: two negatives order backwards as integers.
			const bool pick_max = IsMax != (a < 0 && b < 0);
			SetFpr(gpr, Rd(arg), static_cast<u32>(pick_max ? std::max(a, b) : std::min(a, b)));
			Fpu(gpr).fprc[31] &= ~kFcrOU;
			EE_NEXT();
		}

		static EE_RET_TYPE Op_CVT_W_S(EE_ARGS)
		{
			const u32 fs = Fpr(gpr, Rs(arg));
			u32 r;
			if ((fs & 0x7F800000u) <= 0x4E800000u)
				r = static_cast<u32>(static_cast<s32>(std::bit_cast<float>(fs)));
			else
				r = (fs & 0x80000000u) ? 0x80000000u : 0x7FFFFFFFu;
			SetFpr(gpr, Rd(arg), r);
			EE_NEXT();
		}

		template <EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_CVT_S_W(EE_ARGS)
		{
			const s32 w = static_cast<s32>(Fpr(gpr, Rs(arg)));
			SetFpr(gpr, Rd(arg), std::bit_cast<u32>(static_cast<float>(w)));
			EE_NEXT_OR_SUCC();
		}

		// C_cond_S on eeToDouble's values: a zero exponent field is zero, and the
		// rest order as sign-magnitude integers.
		static __fi s32 Cop1CompareKey(u32 w)
		{
			const s32 mag = static_cast<s32>(w & 0x7FFFFFFFu);
			return (w & 0x7F800000u) == 0 ? 0 : (w & 0x80000000u) ? -mag : mag;
		}

		template <u32 Cond> // 0 F, 1 EQ, 2 LT, 3 LE
		static EE_RET_TYPE Op_CmpS(EE_ARGS)
		{
			bool c = false;
			if constexpr (Cond != 0)
			{
				const s32 a = Cop1CompareKey(Fpr(gpr, Rs(arg)));
				const s32 b = Cop1CompareKey(Fpr(gpr, Rt(arg)));
				c = Cond == 1 ? a == b : Cond == 2 ? a < b : a <= b;
			}
			Fpu(gpr).fprc[31] = c ? (Fpu(gpr).fprc[31] | kFcrC) : (Fpu(gpr).fprc[31] & ~kFcrC);
			EE_NEXT();
		}

		static EE_RET_TYPE Op_MFC0_Status(EE_ARGS)
		{
			Gpr(gpr, Rd(arg)).SD[0] = static_cast<s32>(cpuRegs.CP0.r[12] & 0xF0C79C1Fu);
			EE_NEXT();
		}

		static EE_RET_TYPE Op_MFC0_Simple(EE_ARGS)
		{
			Gpr(gpr, Rd(arg)).SD[0] = static_cast<s32>(cpuRegs.CP0.r[Rs(arg)]);
			EE_NEXT();
		}

		template <u8 kV = 0, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_MTC0_Simple(EE_ARGS)
		{
			cpuRegs.CP0.r[Rd(arg)] = static_cast<u32>(Read<kV & 2>(gpr, Rt(arg), v));
			EE_NEXT_OR_SUCC();
		}

		template <EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_MFSA(EE_ARGS)
		{
			Gpr(gpr, Rd(arg)).UD[0] = v = Ee(gpr).sa;
			EE_NEXT_OR_SUCC();
		}

		template <u8 kV = 0, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_MTSA(EE_ARGS)
		{
			Ee(gpr).sa = static_cast<u32>(Read<kV & 1>(gpr, Rs(arg), v)) & 0xFu;
			EE_NEXT_OR_SUCC();
		}

		template <EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_CFC1_31(EE_ARGS)
		{
			const u32 val = (Fpu(gpr).fprc[31] & 0x0083c078u) | 0x01000001u;
			Gpr(gpr, Rd(arg)).UD[0] = v = static_cast<u64>(static_cast<s64>(static_cast<s32>(val)));
			EE_NEXT_OR_SUCC();
		}

		template <u8 kV = 0, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_CTC1_31(EE_ARGS)
		{
			Fpu(gpr).fprc[31] = static_cast<u32>(Read<kV & 2>(gpr, Rt(arg), v));
			EE_NEXT_OR_SUCC();
		}

		// Hot shift handlers (const shifts hold value reg in op->rs, amount in op->rt).
		template <u8 kV = 0, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_SLL(EE_ARGS)
		{
			Gpr(gpr, Rd(arg)).UD[0] = v = static_cast<u64>(static_cast<s64>(static_cast<s32>(static_cast<u32>(Read<kV & 1>(gpr, Rs(arg), v)) << Rt(arg))));
			EE_NEXT_OR_SUCC();
		}

		template <u8 kV = 0, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_SRL(EE_ARGS)
		{
			Gpr(gpr, Rd(arg)).UD[0] = v = static_cast<u64>(static_cast<s64>(static_cast<s32>(static_cast<u32>(Read<kV & 1>(gpr, Rs(arg), v)) >> Rt(arg))));
			EE_NEXT_OR_SUCC();
		}

		template <u8 kV = 0, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_SRA(EE_ARGS)
		{
			Gpr(gpr, Rd(arg)).UD[0] = v = static_cast<u64>(static_cast<s64>(static_cast<s32>(static_cast<s32>(Read<kV & 1>(gpr, Rs(arg), v)) >> Rt(arg))));
			EE_NEXT_OR_SUCC();
		}

		template <u8 kV = 0, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_DSLL(EE_ARGS)
		{
			Gpr(gpr, Rd(arg)).UD[0] = v = static_cast<u64>(static_cast<s64>(Read<kV & 1>(gpr, Rs(arg), v) << Rt(arg)));
			EE_NEXT_OR_SUCC();
		}

		template <u8 kV = 0, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_DSRL(EE_ARGS)
		{
			Gpr(gpr, Rd(arg)).UD[0] = v = static_cast<u64>(static_cast<s64>(Read<kV & 1>(gpr, Rs(arg), v) >> Rt(arg)));
			EE_NEXT_OR_SUCC();
		}

		template <u8 kV = 0, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_DSRA(EE_ARGS)
		{
			Gpr(gpr, Rd(arg)).UD[0] = v = static_cast<u64>(static_cast<s64>(static_cast<s64>(Read<kV & 1>(gpr, Rs(arg), v)) >> Rt(arg)));
			EE_NEXT_OR_SUCC();
		}

		static EE_RET_TYPE Op_SLLV(EE_ARGS)
		{
			Gpr(gpr, Rd(arg)).SD[0] = static_cast<s32>(static_cast<u32>(Gpr(gpr, Rt(arg)).UD[0]) << (static_cast<u32>(Gpr(gpr, Rs(arg)).UD[0]) & 0x1Fu));
			EE_NEXT();
		}

		static EE_RET_TYPE Op_SRLV(EE_ARGS)
		{
			Gpr(gpr, Rd(arg)).SD[0] = static_cast<s32>(static_cast<u32>(Gpr(gpr, Rt(arg)).UD[0]) >> (static_cast<u32>(Gpr(gpr, Rs(arg)).UD[0]) & 0x1Fu));
			EE_NEXT();
		}

		static EE_RET_TYPE Op_SRAV(EE_ARGS)
		{
			Gpr(gpr, Rd(arg)).SD[0] = static_cast<s32>(static_cast<s32>(Gpr(gpr, Rt(arg)).UD[0]) >> (static_cast<u32>(Gpr(gpr, Rs(arg)).UD[0]) & 0x1Fu));
			EE_NEXT();
		}

		static EE_RET_TYPE Op_DSLLV(EE_ARGS)
		{
			Gpr(gpr, Rd(arg)).UD[0] = Gpr(gpr, Rt(arg)).UD[0] << (static_cast<u32>(Gpr(gpr, Rs(arg)).UD[0]) & 0x3Fu);
			EE_NEXT();
		}

		static EE_RET_TYPE Op_DSRLV(EE_ARGS)
		{
			Gpr(gpr, Rd(arg)).UD[0] = Gpr(gpr, Rt(arg)).UD[0] >> (static_cast<u32>(Gpr(gpr, Rs(arg)).UD[0]) & 0x3Fu);
			EE_NEXT();
		}

		static EE_RET_TYPE Op_DSRAV(EE_ARGS)
		{
			Gpr(gpr, Rd(arg)).SD[0] = Gpr(gpr, Rt(arg)).SD[0] >> (static_cast<u32>(Gpr(gpr, Rs(arg)).UD[0]) & 0x3Fu);
			EE_NEXT();
		}

		// RAM is one piece from address 0 as long as s_ram_linear holds. An address outside it, or a misaligned one, goes
		// to the handler's Far form, which looks the page up.
		static constexpr u32 kNotRam = ~(Ps2MemSize::MainRam - 1u);
		static bool s_ram_linear = false;

		static bool IsRamLinear()
		{
			if (!vtlb_private::vtlbdata.vmap)
				return false;
			for (u32 addr = 0; addr < Ps2MemSize::MainRam; addr += 0x1000u)
			{
				if (vtlb_private::vtlbdata.vmap[addr >> 12].raw() + addr != reinterpret_cast<uptr>(eeMem->Main) + addr)
					return false;
			}
			return true;
		}

		template <bool Far>
		static __fi uptr PtrOf(const EeExecCtx* ctx, uptr ram, u32 addr)
		{
			return Far ? ctx->vmap[addr >> 12].raw() + addr : ram + addr;
		}

		// Whether the page a store goes to holds code. With Bytes, whether the lines it writes there do.
		template <bool Far, u32 Bytes = 0>
		static __fi bool HasCode(const EeExecCtx* ctx, uptr ram, uptr p)
		{
			const uptr off = p - ram;
			if ((Far && off >= kTrackedRamBytes) || ctx->codePages[off >> 12] == 0) [[likely]]
				return false;
			return Bytes == 0 || (s_code_lines[off >> 12] & LinesOf(static_cast<u32>(off & 0xFFFu), Bytes)) != 0;
		}

		// Hot load / store handlers (straight to RAM).
		template <typename T, bool Signed, u32 AlignMask, bool WriteDest, bool TimerSync, u8 kV = 0, EeTapeFn kSucc = nullptr, bool Far = false>
		static EE_RET_TYPE Op_Load(EE_ARGS)
		{
			const u32 addr = static_cast<u32>(Read<kV & 1>(gpr, Rs(arg), v)) + Imm(arg);
			if (!Far && (addr & (kNotRam | AlignMask)) != 0) [[unlikely]]
				EE_TAIL(Op_Load<T, Signed, AlignMask, WriteDest, TimerSync, 0, nullptr, true>);
			if constexpr (AlignMask != 0)
			{
				if (Far && (addr & AlignMask) != 0) [[unlikely]]
					EE_TAIL(Slow_AddrErr<false>);
			}
			const uptr p = PtrOf<Far>(ctx, ram, addr);
			if (Far && static_cast<sptr>(p) < 0) [[unlikely]]
				EE_TAIL(Slow_Read<T, Signed, WriteDest, TimerSync>);
			if constexpr (WriteDest)
			{
				if constexpr (Signed)
					Gpr(gpr, Rd(arg)).UD[0] = v = static_cast<u64>(static_cast<s64>(*reinterpret_cast<const std::make_signed_t<T>*>(p)));
				else
					Gpr(gpr, Rd(arg)).UD[0] = v = static_cast<u64>(static_cast<s64>(static_cast<u64>(*reinterpret_cast<const T*>(p))));
			}
			EE_NEXT_OR_SUCC();
		}

		template <bool WriteDest, u8 kV = 0, EeTapeFn kSucc = nullptr, bool Far = false>
		static EE_RET_TYPE Op_LQ(EE_ARGS)
		{
			const u32 addr = (static_cast<u32>(Read<kV & 1>(gpr, Rs(arg), v)) + Imm(arg)) & ~0xFu;
			if (!Far && (addr & kNotRam) != 0) [[unlikely]]
				EE_TAIL(Op_LQ<WriteDest, 0, nullptr, true>);
			const uptr p = PtrOf<Far>(ctx, ram, addr);
			if (Far && static_cast<sptr>(p) < 0) [[unlikely]]
				EE_TAIL(Slow_LQ<WriteDest>);
			if constexpr (WriteDest)
				r128_store(&Gpr(gpr, Rd(arg)).UQ, r128_load(reinterpret_cast<const void*>(p)));
			EE_NEXT_OR_SUCC();
		}

		template <u8 kV = 0, EeTapeFn kSucc = nullptr, bool Far = false>
		static EE_RET_TYPE Op_LWC1(EE_ARGS)
		{
			const u32 addr = static_cast<u32>(Read<kV & 1>(gpr, Rs(arg), v)) + Imm(arg);
			if (!Far && (addr & (kNotRam | 3u)) != 0) [[unlikely]]
				EE_TAIL(Op_LWC1<0, nullptr, true>);
			if (Far && (addr & 3u) != 0) [[unlikely]]
				EE_TAIL(Slow_Lwc1Swc1Unaligned<false>);
			const uptr p = PtrOf<Far>(ctx, ram, addr);
			if (Far && static_cast<sptr>(p) < 0) [[unlikely]]
				EE_TAIL(Slow_LWC1);
			SetFpr(gpr, Rd(arg), *reinterpret_cast<const u32*>(p));
			EE_NEXT_OR_SUCC();
		}

		template <typename T, u32 AlignMask, u8 kV = 0, EeTapeFn kSucc = nullptr, bool Far = false>
		static EE_RET_TYPE Op_Store(EE_ARGS)
		{
			const u32 addr = static_cast<u32>(Read<kV & 1>(gpr, Rs(arg), v)) + Imm(arg);
			if (!Far && (addr & (kNotRam | AlignMask)) != 0) [[unlikely]]
				EE_TAIL(Op_Store<T, AlignMask, 0, nullptr, true>);
			if constexpr (AlignMask != 0)
			{
				if (Far && (addr & AlignMask) != 0) [[unlikely]]
					EE_TAIL(Slow_AddrErr<true>);
			}
			const uptr p = PtrOf<Far>(ctx, ram, addr);
			if (Far && static_cast<sptr>(p) < 0) [[unlikely]]
				EE_TAIL(Slow_Write<T>);
			if constexpr (sizeof(T) == 1)
				*reinterpret_cast<u8*>(p) = static_cast<u8>(Read<kV & 2>(gpr, Rt(arg), v));
			else if constexpr (sizeof(T) == 2)
				*reinterpret_cast<u16*>(p) = static_cast<u16>(Read<kV & 2>(gpr, Rt(arg), v));
			else if constexpr (sizeof(T) == 4)
				*reinterpret_cast<u32*>(p) = static_cast<u32>(Read<kV & 2>(gpr, Rt(arg), v));
			else
				*reinterpret_cast<u64*>(p) = Read<kV & 2>(gpr, Rt(arg), v);
			if (HasCode<Far>(ctx, ram, p)) [[unlikely]]
				EE_TAIL(Slow_SmcWrite<sizeof(T)>);
			EE_NEXT_OR_SUCC();
		}

		template <u8 kV = 0, EeTapeFn kSucc = nullptr, bool Far = false>
		static EE_RET_TYPE Op_SQ(EE_ARGS)
		{
			const u32 addr = (static_cast<u32>(Read<kV & 1>(gpr, Rs(arg), v)) + Imm(arg)) & ~0xFu;
			if (!Far && (addr & kNotRam) != 0) [[unlikely]]
				EE_TAIL(Op_SQ<0, nullptr, true>);
			const uptr p = PtrOf<Far>(ctx, ram, addr);
			if (Far && static_cast<sptr>(p) < 0) [[unlikely]]
				EE_TAIL(Slow_SQ);
			r128_store(reinterpret_cast<void*>(p), r128_load(&Gpr(gpr, Rt(arg)).UQ));
			if (HasCode<Far>(ctx, ram, p)) [[unlikely]]
				EE_TAIL(Slow_SmcWrite<16>);
			EE_NEXT_OR_SUCC();
		}

		template <u8 kV = 0, EeTapeFn kSucc = nullptr, bool Far = false>
		static EE_RET_TYPE Op_SWC1(EE_ARGS)
		{
			const u32 addr = static_cast<u32>(Read<kV & 1>(gpr, Rs(arg), v)) + Imm(arg);
			if (!Far && (addr & (kNotRam | 3u)) != 0) [[unlikely]]
				EE_TAIL(Op_SWC1<0, nullptr, true>);
			if (Far && (addr & 3u) != 0) [[unlikely]]
				EE_TAIL(Slow_Lwc1Swc1Unaligned<true>);
			const uptr p = PtrOf<Far>(ctx, ram, addr);
			if (Far && static_cast<sptr>(p) < 0) [[unlikely]]
				EE_TAIL(Slow_SWC1);
			*reinterpret_cast<u32*>(p) = Fpr(gpr, Rt(arg));
			if (HasCode<Far>(ctx, ram, p)) [[unlikely]]
				EE_TAIL(Slow_SmcWrite<4>);
			EE_NEXT_OR_SUCC();
		}

		// Fused contiguous load/store pair handlers (1 VTLB lookup, pre-store SMC guard).
		template <u8 kV = 0, EeTapeFn kSucc = nullptr, bool Far = false>
		static EE_RET_TYPE Op_SQ2(EE_ARGS)
		{
			const u32 addr = (static_cast<u32>(Read<kV & 1>(gpr, Rs(arg), v)) + Imm(arg)) & ~0xFu;
			if (!Far && (addr & kNotRam) != 0) [[unlikely]]
				EE_TAIL(Op_SQ2<0, nullptr, true>);
			if ((addr & 0xFFFu) > 0xFE0u) [[unlikely]]
				EE_TAIL(Slow_PairFallback);
			const uptr p = PtrOf<Far>(ctx, ram, addr);
			if (Far && static_cast<sptr>(p) < 0) [[unlikely]]
				EE_TAIL(Slow_PairFallback);
			if (HasCode<Far, 32>(ctx, ram, p)) [[unlikely]]
				EE_TAIL(Slow_PairFallback);
			r128_store(reinterpret_cast<void*>(p), r128_load(&Gpr(gpr, Rt(arg)).UQ));
			r128_store(reinterpret_cast<void*>(p + 16), r128_load(&Gpr(gpr, Rd(arg)).UQ));
			EE_NEXT_OR_SUCC();
		}

		template <u8 kV = 0, EeTapeFn kSucc = nullptr, bool Far = false>
		static EE_RET_TYPE Op_LQ2(EE_ARGS)
		{
			const u32 addr = (static_cast<u32>(Read<kV & 1>(gpr, Rs(arg), v)) + Imm(arg)) & ~0xFu;
			if (!Far && (addr & kNotRam) != 0) [[unlikely]]
				EE_TAIL(Op_LQ2<0, nullptr, true>);
			if ((addr & 0xFFFu) > 0xFE0u) [[unlikely]]
				EE_TAIL(Slow_PairFallback);
			const uptr p = PtrOf<Far>(ctx, ram, addr);
			if (Far && static_cast<sptr>(p) < 0) [[unlikely]]
				EE_TAIL(Slow_PairFallback);
			r128_store(&Gpr(gpr, Rd(arg)).UQ, r128_load(reinterpret_cast<const void*>(p)));
			r128_store(&Gpr(gpr, Rt(arg)).UQ, r128_load(reinterpret_cast<const void*>(p + 16)));
			EE_NEXT_OR_SUCC();
		}

		template <u8 kV = 0, EeTapeFn kSucc = nullptr, bool Far = false>
		static EE_RET_TYPE Op_SD2(EE_ARGS)
		{
			const u32 addr = static_cast<u32>(Read<kV & 1>(gpr, Rs(arg), v)) + Imm(arg);
			if (!Far && (addr & (kNotRam | 7u)) != 0) [[unlikely]]
				EE_TAIL(Op_SD2<0, nullptr, true>);
			if ((Far && (addr & 7u) != 0) || (addr & 0xFFFu) > 0xFF0u) [[unlikely]]
				EE_TAIL(Slow_PairFallback);
			const uptr p = PtrOf<Far>(ctx, ram, addr);
			if (Far && static_cast<sptr>(p) < 0) [[unlikely]]
				EE_TAIL(Slow_PairFallback);
			if (HasCode<Far, 16>(ctx, ram, p)) [[unlikely]]
				EE_TAIL(Slow_PairFallback);
			*reinterpret_cast<u64*>(p) = Read<kV & 2>(gpr, Rt(arg), v);
			*reinterpret_cast<u64*>(p + 8) = Gpr(gpr, Rd(arg)).UD[0];
			EE_NEXT_OR_SUCC();
		}

		template <u8 kV = 0, EeTapeFn kSucc = nullptr, bool Far = false>
		static EE_RET_TYPE Op_LD2(EE_ARGS)
		{
			const u32 addr = static_cast<u32>(Read<kV & 1>(gpr, Rs(arg), v)) + Imm(arg);
			if (!Far && (addr & (kNotRam | 7u)) != 0) [[unlikely]]
				EE_TAIL(Op_LD2<0, nullptr, true>);
			if ((Far && (addr & 7u) != 0) || (addr & 0xFFFu) > 0xFF0u) [[unlikely]]
				EE_TAIL(Slow_PairFallback);
			const uptr p = PtrOf<Far>(ctx, ram, addr);
			if (Far && static_cast<sptr>(p) < 0) [[unlikely]]
				EE_TAIL(Slow_PairFallback);
			Gpr(gpr, Rd(arg)).UD[0] = *reinterpret_cast<const u64*>(p);
			Gpr(gpr, Rt(arg)).UD[0] = *reinterpret_cast<const u64*>(p + 8);
			EE_NEXT_OR_SUCC();
		}

		template <u8 kV = 0, EeTapeFn kSucc = nullptr, bool Far = false>
		static EE_RET_TYPE Op_SWC1_2(EE_ARGS)
		{
			const u32 addr = static_cast<u32>(Read<kV & 1>(gpr, Rs(arg), v)) + Imm(arg);
			if (!Far && (addr & (kNotRam | 3u)) != 0) [[unlikely]]
				EE_TAIL(Op_SWC1_2<0, nullptr, true>);
			if ((Far && (addr & 3u) != 0) || (addr & 0xFFFu) > 0xFF8u) [[unlikely]]
				EE_TAIL(Slow_PairFallback);
			const uptr p = PtrOf<Far>(ctx, ram, addr);
			if (Far && static_cast<sptr>(p) < 0) [[unlikely]]
				EE_TAIL(Slow_PairFallback);
			if (HasCode<Far, 8>(ctx, ram, p)) [[unlikely]]
				EE_TAIL(Slow_PairFallback);
			*reinterpret_cast<u32*>(p) = Fpr(gpr, Rt(arg));
			*reinterpret_cast<u32*>(p + 4) = Fpr(gpr, Rd(arg));
			EE_NEXT_OR_SUCC();
		}

		template <u8 kV = 0, EeTapeFn kSucc = nullptr, bool Far = false>
		static EE_RET_TYPE Op_LWC1_2(EE_ARGS)
		{
			const u32 addr = static_cast<u32>(Read<kV & 1>(gpr, Rs(arg), v)) + Imm(arg);
			if (!Far && (addr & (kNotRam | 3u)) != 0) [[unlikely]]
				EE_TAIL(Op_LWC1_2<0, nullptr, true>);
			if ((Far && (addr & 3u) != 0) || (addr & 0xFFFu) > 0xFF8u) [[unlikely]]
				EE_TAIL(Slow_PairFallback);
			const uptr p = PtrOf<Far>(ctx, ram, addr);
			if (Far && static_cast<sptr>(p) < 0) [[unlikely]]
				EE_TAIL(Slow_PairFallback);
			SetFpr(gpr, Rd(arg), *reinterpret_cast<const u32*>(p));
			SetFpr(gpr, Rt(arg), *reinterpret_cast<const u32*>(p + 4));
			EE_NEXT_OR_SUCC();
		}

		// A run of N loads or stores on one base with offsets one after another: one address check and one code page
		// check for all of it. The tape's next slot is an Op_NOP that holds the N registers from the lowest address up.
		enum class Run : u8
		{
			Word,
			Dword,
			Quad,
			FprWord,
			VfQuad,
		};
		static constexpr u32 RunSize(Run kind)
		{
			return kind == Run::Dword ? 8 : (kind == Run::Quad || kind == Run::VfQuad) ? 16 : 4;
		}

		template <Run Kind, bool Store, u32 N, u8 kV = 0, EeTapeFn kSucc = nullptr, bool Far = false>
		static EE_RET_TYPE Op_TransferRun(EE_ARGS)
		{
			constexpr u32 Size = RunSize(Kind);
			constexpr bool kQuad = Size == 16;
			using T = std::conditional_t<kQuad, r128, std::conditional_t<Kind == Run::Word && !Store, s64, u64>>;
			u32 addr = static_cast<u32>(Read<kV & 1>(gpr, Rs(arg), v)) + Imm(arg);
			if constexpr (Kind == Run::Quad)
				addr &= ~0xFu;
			if (!Far && (addr & (kNotRam | (kQuad ? 0u : Size - 1u))) != 0) [[unlikely]]
				EE_TAIL(Op_TransferRun<Kind, Store, N, 0, nullptr, true>);
			if (Far && !kQuad && (addr & (Size - 1u)) != 0) [[unlikely]]
				EE_TAIL(Slow_PairFallback<0>);
			if ((addr & 0xFFFu) > 0x1000u - N * Size) [[unlikely]]
				EE_TAIL(Slow_PairFallback<0>);
			if (Kind == Run::VfQuad && (VU0.VI[REG_VPU_STAT].UL & 1) != 0) [[unlikely]]
				EE_TAIL(Slow_PairFallback<0>);
			const uptr p = PtrOf<Far>(ctx, ram, addr);
			if (Far && static_cast<sptr>(p) < 0) [[unlikely]]
				EE_TAIL(Slow_PairFallback<0>);
			if (Store && HasCode<Far, N * Size>(ctx, ram, p)) [[unlikely]]
				EE_TAIL(Slow_PairFallback<0>);
			++op;
			const u64 regs = ArgOf(op);
			const auto reg = [gpr, regs](u32 i) -> void* {
				const u8 n = static_cast<u8>(regs >> (i * 8u));
				if constexpr (Kind == Run::VfQuad)
					return &VU0.VF[n];
				else if constexpr (Kind == Run::FprWord)
					return &reinterpret_cast<FPRreg*>(gpr)[n];
				else
					return &Gpr(gpr, n);
			};
			T val[N];
			for (u32 i = 0; i < N; ++i)
			{
				const void* const from = Store ? reg(i) : reinterpret_cast<const void*>(p + i * Size);
				if constexpr (kQuad)
					val[i] = r128_load_unaligned(from);
				else if constexpr (Size == 4 && !Store)
					val[i] = Kind == Run::Word ? static_cast<T>(*static_cast<const s32*>(from)) : static_cast<T>(*static_cast<const u32*>(from));
				else
					val[i] = *static_cast<const T*>(from);
			}
			for (u32 i = 0; i < N; ++i)
			{
				void* const to = Store ? reinterpret_cast<void*>(p + i * Size) : reg(i);
				if constexpr (kQuad)
					r128_store_unaligned(to, val[i]);
				else if constexpr (Size == 4 && Store)
					*static_cast<u32*>(to) = static_cast<u32>(val[i]);
				else
					*static_cast<T*>(to) = val[i];
			}
			EE_NEXT_OR_SUCC();
		}

		// LDL and LDR, LWL and LWR, or their stores, that together move one unaligned value.
		template <typename T, bool Store, u8 kV = 0, EeTapeFn kSucc = nullptr, bool Far = false>
		static EE_RET_TYPE Op_Unaligned(EE_ARGS)
		{
			const u32 addr = static_cast<u32>(Read<kV & 1>(gpr, Rs(arg), v)) + Imm(arg);
			if (!Far && (addr & kNotRam) != 0) [[unlikely]]
				EE_TAIL(Op_Unaligned<T, Store, 0, nullptr, true>);
			const uptr p = PtrOf<Far>(ctx, ram, addr);
			if ((addr & 0xFFFu) > 0x1000u - sizeof(T) || (Far && static_cast<sptr>(p) < 0)) [[unlikely]]
				EE_TAIL(Slow_PairFallback<2, !Store>);
			if constexpr (Store)
			{
				if (HasCode<Far, sizeof(T)>(ctx, ram, p)) [[unlikely]]
					EE_TAIL(Slow_PairFallback);
				const T val = static_cast<T>(Read<kV & 2>(gpr, Rt(arg), v));
				std::memcpy(reinterpret_cast<void*>(p), &val, sizeof(T));
			}
			else
			{
				T val;
				std::memcpy(&val, reinterpret_cast<const void*>(p), sizeof(T));
				Gpr(gpr, Rd(arg)).UD[0] = v = static_cast<u64>(static_cast<s64>(val));
			}
			EE_NEXT_OR_SUCC();
		}

		// Hot 128-bit packed MMI handlers (ARM64 NEON, frameless direct-threaded).
#if defined(__aarch64__) || defined(_M_ARM64)
#define EE_MMI_BIN(Name, LoadFn, Field, StoreFn, Expr) \
		static EE_RET_TYPE Op_##Name(EE_ARGS) \
		{ \
			const auto rs = LoadFn(Gpr(gpr, op->rs).Field); \
			const auto rt = LoadFn(Gpr(gpr, op->rt).Field); \
			StoreFn(Gpr(gpr, op->rd).Field, (Expr)); \
			EE_NEXT(); \
		}

		EE_MMI_BIN(PADDW, vld1q_u32, UL, vst1q_u32, vaddq_u32(rs, rt))
		EE_MMI_BIN(PSUBW, vld1q_u32, UL, vst1q_u32, vsubq_u32(rs, rt))
		EE_MMI_BIN(PADDH, vld1q_u16, US, vst1q_u16, vaddq_u16(rs, rt))
		EE_MMI_BIN(PSUBH, vld1q_u16, US, vst1q_u16, vsubq_u16(rs, rt))
		EE_MMI_BIN(PADDB, vld1q_u8, UC, vst1q_u8, vaddq_u8(rs, rt))
		EE_MMI_BIN(PSUBB, vld1q_u8, UC, vst1q_u8, vsubq_u8(rs, rt))
		EE_MMI_BIN(PADDSW, vld1q_s32, SL, vst1q_s32, vqaddq_s32(rs, rt))
		EE_MMI_BIN(PSUBSW, vld1q_s32, SL, vst1q_s32, vqsubq_s32(rs, rt))
		EE_MMI_BIN(PADDSH, vld1q_s16, SS, vst1q_s16, vqaddq_s16(rs, rt))
		EE_MMI_BIN(PSUBSH, vld1q_s16, SS, vst1q_s16, vqsubq_s16(rs, rt))
		EE_MMI_BIN(PADDSB, vld1q_s8, SC, vst1q_s8, vqaddq_s8(rs, rt))
		EE_MMI_BIN(PSUBSB, vld1q_s8, SC, vst1q_s8, vqsubq_s8(rs, rt))
		EE_MMI_BIN(PADDUW, vld1q_u32, UL, vst1q_u32, vqaddq_u32(rs, rt))
		EE_MMI_BIN(PSUBUW, vld1q_u32, UL, vst1q_u32, vqsubq_u32(rs, rt))
		EE_MMI_BIN(PADDUH, vld1q_u16, US, vst1q_u16, vqaddq_u16(rs, rt))
		EE_MMI_BIN(PSUBUH, vld1q_u16, US, vst1q_u16, vqsubq_u16(rs, rt))
		EE_MMI_BIN(PADDUB, vld1q_u8, UC, vst1q_u8, vqaddq_u8(rs, rt))
		EE_MMI_BIN(PSUBUB, vld1q_u8, UC, vst1q_u8, vqsubq_u8(rs, rt))
		EE_MMI_BIN(PADSBH, vld1q_u16, US, vst1q_u16,
			vcombine_u16(vsub_u16(vget_low_u16(rs), vget_low_u16(rt)),
				vadd_u16(vget_high_u16(rs), vget_high_u16(rt))))

		EE_MMI_BIN(PMAXW, vld1q_s32, SL, vst1q_s32, vmaxq_s32(rs, rt))
		EE_MMI_BIN(PMINW, vld1q_s32, SL, vst1q_s32, vminq_s32(rs, rt))
		EE_MMI_BIN(PMAXH, vld1q_s16, SS, vst1q_s16, vmaxq_s16(rs, rt))
		EE_MMI_BIN(PMINH, vld1q_s16, SS, vst1q_s16, vminq_s16(rs, rt))
		EE_MMI_BIN(PCGTW, vld1q_s32, SL, vst1q_s32, vreinterpretq_s32_u32(vcgtq_s32(rs, rt)))
		EE_MMI_BIN(PCGTH, vld1q_s16, SS, vst1q_s16, vreinterpretq_s16_u16(vcgtq_s16(rs, rt)))
		EE_MMI_BIN(PCGTB, vld1q_s8, SC, vst1q_s8, vreinterpretq_s8_u8(vcgtq_s8(rs, rt)))
		EE_MMI_BIN(PCEQW, vld1q_u32, UL, vst1q_u32, vceqq_u32(rs, rt))
		EE_MMI_BIN(PCEQH, vld1q_u16, US, vst1q_u16, vceqq_u16(rs, rt))
		EE_MMI_BIN(PCEQB, vld1q_u8, UC, vst1q_u8, vceqq_u8(rs, rt))

		EE_MMI_BIN(PAND, vld1q_u32, UL, vst1q_u32, vandq_u32(rs, rt))
		EE_MMI_BIN(POR, vld1q_u32, UL, vst1q_u32, vorrq_u32(rs, rt))
		EE_MMI_BIN(PXOR, vld1q_u32, UL, vst1q_u32, veorq_u32(rs, rt))
		EE_MMI_BIN(PNOR, vld1q_u32, UL, vst1q_u32, vmvnq_u32(vorrq_u32(rs, rt)))

		EE_MMI_BIN(PEXTLW, vld1q_u32, UL, vst1q_u32, vzip1q_u32(rt, rs))
		EE_MMI_BIN(PEXTUW, vld1q_u32, UL, vst1q_u32, vzip2q_u32(rt, rs))
		EE_MMI_BIN(PEXTLH, vld1q_u16, US, vst1q_u16, vzip1q_u16(rt, rs))
		EE_MMI_BIN(PEXTUH, vld1q_u16, US, vst1q_u16, vzip2q_u16(rt, rs))
		EE_MMI_BIN(PEXTLB, vld1q_u8, UC, vst1q_u8, vzip1q_u8(rt, rs))
		EE_MMI_BIN(PEXTUB, vld1q_u8, UC, vst1q_u8, vzip2q_u8(rt, rs))
		EE_MMI_BIN(PPACW, vld1q_u32, UL, vst1q_u32, vuzp1q_u32(rt, rs))
		EE_MMI_BIN(PPACH, vld1q_u16, US, vst1q_u16, vuzp1q_u16(rt, rs))
		EE_MMI_BIN(PPACB, vld1q_u8, UC, vst1q_u8, vuzp1q_u8(rt, rs))
		EE_MMI_BIN(PCPYLD, vld1q_u64, UD, vst1q_u64, vzip1q_u64(rt, rs))
		EE_MMI_BIN(PCPYUD, vld1q_u64, UD, vst1q_u64, vzip2q_u64(rs, rt))
		EE_MMI_BIN(PINTH, vld1q_u16, US, vst1q_u16, vzip1q_u16(rt, vextq_u16(rs, rs, 4)))
		EE_MMI_BIN(PINTEH, vld1q_u16, US, vst1q_u16, vtrn1q_u16(rt, rs))
#undef EE_MMI_BIN

		static EE_RET_TYPE Op_PABSW(EE_ARGS)
		{
			vst1q_s32(Gpr(gpr, Rd(arg)).SL, vqabsq_s32(vld1q_s32(Gpr(gpr, Rt(arg)).SL)));
			EE_NEXT();
		}

		static EE_RET_TYPE Op_PABSH(EE_ARGS)
		{
			vst1q_s16(Gpr(gpr, Rd(arg)).SS, vqabsq_s16(vld1q_s16(Gpr(gpr, Rt(arg)).SS)));
			EE_NEXT();
		}

		static EE_RET_TYPE Op_PREVH(EE_ARGS)
		{
			vst1q_u16(Gpr(gpr, Rd(arg)).US, vrev64q_u16(vld1q_u16(Gpr(gpr, Rt(arg)).US)));
			EE_NEXT();
		}

		static EE_RET_TYPE Op_PCPYH(EE_ARGS)
		{
			static constexpr u8 kIdx[16] = {0, 1, 0, 1, 0, 1, 0, 1, 8, 9, 8, 9, 8, 9, 8, 9};
			vst1q_u8(Gpr(gpr, Rd(arg)).UC, vqtbl1q_u8(vld1q_u8(Gpr(gpr, Rt(arg)).UC), vld1q_u8(kIdx)));
			EE_NEXT();
		}

		static EE_RET_TYPE Op_PEXCH(EE_ARGS)
		{
			static constexpr u8 kIdx[16] = {0, 1, 4, 5, 2, 3, 6, 7, 8, 9, 12, 13, 10, 11, 14, 15};
			vst1q_u8(Gpr(gpr, Rd(arg)).UC, vqtbl1q_u8(vld1q_u8(Gpr(gpr, Rt(arg)).UC), vld1q_u8(kIdx)));
			EE_NEXT();
		}

		static EE_RET_TYPE Op_PEXEH(EE_ARGS)
		{
			static constexpr u8 kIdx[16] = {4, 5, 2, 3, 0, 1, 6, 7, 12, 13, 10, 11, 8, 9, 14, 15};
			vst1q_u8(Gpr(gpr, Rd(arg)).UC, vqtbl1q_u8(vld1q_u8(Gpr(gpr, Rt(arg)).UC), vld1q_u8(kIdx)));
			EE_NEXT();
		}

		static EE_RET_TYPE Op_PEXCW(EE_ARGS)
		{
			static constexpr u8 kIdx[16] = {0, 1, 2, 3, 8, 9, 10, 11, 4, 5, 6, 7, 12, 13, 14, 15};
			vst1q_u8(Gpr(gpr, Rd(arg)).UC, vqtbl1q_u8(vld1q_u8(Gpr(gpr, Rt(arg)).UC), vld1q_u8(kIdx)));
			EE_NEXT();
		}

		static EE_RET_TYPE Op_PEXEW(EE_ARGS)
		{
			static constexpr u8 kIdx[16] = {8, 9, 10, 11, 4, 5, 6, 7, 0, 1, 2, 3, 12, 13, 14, 15};
			vst1q_u8(Gpr(gpr, Rd(arg)).UC, vqtbl1q_u8(vld1q_u8(Gpr(gpr, Rt(arg)).UC), vld1q_u8(kIdx)));
			EE_NEXT();
		}

		static EE_RET_TYPE Op_PROT3W(EE_ARGS)
		{
			static constexpr u8 kIdx[16] = {4, 5, 6, 7, 8, 9, 10, 11, 0, 1, 2, 3, 12, 13, 14, 15};
			vst1q_u8(Gpr(gpr, Rd(arg)).UC, vqtbl1q_u8(vld1q_u8(Gpr(gpr, Rt(arg)).UC), vld1q_u8(kIdx)));
			EE_NEXT();
		}

		static EE_RET_TYPE Op_PEXT5(EE_ARGS)
		{
			const uint32x4_t src = vld1q_u32(Gpr(gpr, Rt(arg)).UL);
			const uint32x4_t r = vshlq_n_u32(vandq_u32(src, vdupq_n_u32(0x0000001Fu)), 3);
			const uint32x4_t g = vshlq_n_u32(vandq_u32(src, vdupq_n_u32(0x000003E0u)), 6);
			const uint32x4_t b = vshlq_n_u32(vandq_u32(src, vdupq_n_u32(0x00007C00u)), 9);
			const uint32x4_t a = vshlq_n_u32(vandq_u32(src, vdupq_n_u32(0x00008000u)), 16);
			vst1q_u32(Gpr(gpr, Rd(arg)).UL, vorrq_u32(vorrq_u32(r, g), vorrq_u32(b, a)));
			EE_NEXT();
		}

		static EE_RET_TYPE Op_PPAC5(EE_ARGS)
		{
			const uint32x4_t src = vld1q_u32(Gpr(gpr, Rt(arg)).UL);
			const uint32x4_t r = vandq_u32(vshrq_n_u32(src, 3), vdupq_n_u32(0x0000001Fu));
			const uint32x4_t g = vandq_u32(vshrq_n_u32(src, 6), vdupq_n_u32(0x000003E0u));
			const uint32x4_t b = vandq_u32(vshrq_n_u32(src, 9), vdupq_n_u32(0x00007C00u));
			const uint32x4_t a = vandq_u32(vshrq_n_u32(src, 16), vdupq_n_u32(0x00008000u));
			vst1q_u32(Gpr(gpr, Rd(arg)).UL, vorrq_u32(vorrq_u32(r, g), vorrq_u32(b, a)));
			EE_NEXT();
		}

		static EE_RET_TYPE Op_PSLLH(EE_ARGS)
		{
			vst1q_u16(Gpr(gpr, Rd(arg)).US, vshlq_u16(vld1q_u16(Gpr(gpr, Rs(arg)).US), vdupq_n_s16(static_cast<s16>(Rt(arg)))));
			EE_NEXT();
		}

		static EE_RET_TYPE Op_PSRLH(EE_ARGS)
		{
			vst1q_u16(Gpr(gpr, Rd(arg)).US, vshlq_u16(vld1q_u16(Gpr(gpr, Rs(arg)).US), vdupq_n_s16(-static_cast<s16>(Rt(arg)))));
			EE_NEXT();
		}

		static EE_RET_TYPE Op_PSRAH(EE_ARGS)
		{
			vst1q_s16(Gpr(gpr, Rd(arg)).SS, vshlq_s16(vld1q_s16(Gpr(gpr, Rs(arg)).SS), vdupq_n_s16(-static_cast<s16>(Rt(arg)))));
			EE_NEXT();
		}

		static EE_RET_TYPE Op_PSLLW(EE_ARGS)
		{
			vst1q_u32(Gpr(gpr, Rd(arg)).UL, vshlq_u32(vld1q_u32(Gpr(gpr, Rs(arg)).UL), vdupq_n_s32(static_cast<s32>(Rt(arg)))));
			EE_NEXT();
		}

		static EE_RET_TYPE Op_PSRLW(EE_ARGS)
		{
			vst1q_u32(Gpr(gpr, Rd(arg)).UL, vshlq_u32(vld1q_u32(Gpr(gpr, Rs(arg)).UL), vdupq_n_s32(-static_cast<s32>(Rt(arg)))));
			EE_NEXT();
		}

		static EE_RET_TYPE Op_PSRAW(EE_ARGS)
		{
			vst1q_s32(Gpr(gpr, Rd(arg)).SL, vshlq_s32(vld1q_s32(Gpr(gpr, Rs(arg)).SL), vdupq_n_s32(-static_cast<s32>(Rt(arg)))));
			EE_NEXT();
		}

		static EE_RET_TYPE Op_PSLLVW(EE_ARGS)
		{
			Gpr(gpr, Rd(arg)).SD[0] = static_cast<s64>(static_cast<s32>(static_cast<u32>(Gpr(gpr, Rt(arg)).UD[0]) << (static_cast<u32>(Gpr(gpr, Rs(arg)).UD[0]) & 0x1Fu)));
			Gpr(gpr, Rd(arg)).SD[1] = static_cast<s64>(static_cast<s32>(Gpr(gpr, Rt(arg)).UL[2] << (Gpr(gpr, Rs(arg)).UL[2] & 0x1Fu)));
			EE_NEXT();
		}

		static EE_RET_TYPE Op_PSRLVW(EE_ARGS)
		{
			Gpr(gpr, Rd(arg)).SD[0] = static_cast<s64>(static_cast<s32>(static_cast<u32>(Gpr(gpr, Rt(arg)).UD[0]) >> (static_cast<u32>(Gpr(gpr, Rs(arg)).UD[0]) & 0x1Fu)));
			Gpr(gpr, Rd(arg)).SD[1] = static_cast<s64>(static_cast<s32>(Gpr(gpr, Rt(arg)).UL[2] >> (Gpr(gpr, Rs(arg)).UL[2] & 0x1Fu)));
			EE_NEXT();
		}

		static EE_RET_TYPE Op_PSRAVW(EE_ARGS)
		{
			Gpr(gpr, Rd(arg)).SD[0] = static_cast<s64>(static_cast<s32>(Gpr(gpr, Rt(arg)).UD[0]) >> (static_cast<u32>(Gpr(gpr, Rs(arg)).UD[0]) & 0x1Fu));
			Gpr(gpr, Rd(arg)).SD[1] = static_cast<s64>(Gpr(gpr, Rt(arg)).SL[2] >> (Gpr(gpr, Rs(arg)).UL[2] & 0x1Fu));
			EE_NEXT();
		}

		static EE_RET_TYPE Op_PMFHI(EE_ARGS)
		{
			vst1q_u64(Gpr(gpr, Rd(arg)).UD, vld1q_u64(Ee(gpr).HI.UD));
			EE_NEXT();
		}

		static EE_RET_TYPE Op_PMFLO(EE_ARGS)
		{
			vst1q_u64(Gpr(gpr, Rd(arg)).UD, vld1q_u64(Ee(gpr).LO.UD));
			EE_NEXT();
		}

		static EE_RET_TYPE Op_PMTHI(EE_ARGS)
		{
			vst1q_u64(Ee(gpr).HI.UD, vld1q_u64(Gpr(gpr, Rs(arg)).UD));
			EE_NEXT();
		}

		static EE_RET_TYPE Op_PMTLO(EE_ARGS)
		{
			vst1q_u64(Ee(gpr).LO.UD, vld1q_u64(Gpr(gpr, Rs(arg)).UD));
			EE_NEXT();
		}

		template <bool WriteRd>
		static EE_RET_TYPE Op_PMULTH(EE_ARGS)
		{
			const int16x8_t rs = vld1q_s16(Gpr(gpr, Rs(arg)).SS);
			const int16x8_t rt = vld1q_s16(Gpr(gpr, Rt(arg)).SS);
			const int32x4_t p_lo = vmull_s16(vget_low_s16(rs), vget_low_s16(rt));
			const int32x4_t p_hi = vmull_high_s16(rs, rt);
			const int32x4_t lo = vcombine_s32(vget_low_s32(p_lo), vget_low_s32(p_hi));
			const int32x4_t hi = vcombine_s32(vget_high_s32(p_lo), vget_high_s32(p_hi));
			vst1q_s32(Ee(gpr).LO.SL, lo);
			vst1q_s32(Ee(gpr).HI.SL, hi);
			if constexpr (WriteRd)
				vst1q_s32(Gpr(gpr, Rd(arg)).SL, vtrn1q_s32(lo, hi));
			EE_NEXT();
		}

		template <bool WriteRd, bool Sub>
		static EE_RET_TYPE Op_PMADDH_Sub(EE_ARGS)
		{
			const int16x8_t rs = vld1q_s16(Gpr(gpr, Rs(arg)).SS);
			const int16x8_t rt = vld1q_s16(Gpr(gpr, Rt(arg)).SS);
			const int32x4_t p_lo = vmull_s16(vget_low_s16(rs), vget_low_s16(rt));
			const int32x4_t p_hi = vmull_high_s16(rs, rt);
			const int32x4_t lo_p = vcombine_s32(vget_low_s32(p_lo), vget_low_s32(p_hi));
			const int32x4_t hi_p = vcombine_s32(vget_high_s32(p_lo), vget_high_s32(p_hi));
			const int32x4_t lo = Sub ? vsubq_s32(vld1q_s32(Ee(gpr).LO.SL), lo_p) : vaddq_s32(vld1q_s32(Ee(gpr).LO.SL), lo_p);
			const int32x4_t hi = Sub ? vsubq_s32(vld1q_s32(Ee(gpr).HI.SL), hi_p) : vaddq_s32(vld1q_s32(Ee(gpr).HI.SL), hi_p);
			vst1q_s32(Ee(gpr).LO.SL, lo);
			vst1q_s32(Ee(gpr).HI.SL, hi);
			if constexpr (WriteRd)
				vst1q_s32(Gpr(gpr, Rd(arg)).SL, vtrn1q_s32(lo, hi));
			EE_NEXT();
		}

		template <bool WriteRd, bool Sub>
		static EE_RET_TYPE Op_PHMADH_Sub(EE_ARGS)
		{
			const int16x8_t rs = vld1q_s16(Gpr(gpr, Rs(arg)).SS);
			const int16x8_t rt = vld1q_s16(Gpr(gpr, Rt(arg)).SS);
			const int32x4_t p_lo = vmull_s16(vget_low_s16(rs), vget_low_s16(rt));
			const int32x4_t p_hi = vmull_high_s16(rs, rt);
			const int32x4_t lo_p = vcombine_s32(vget_low_s32(p_lo), vget_low_s32(p_hi));
			const int32x4_t hi_p = vcombine_s32(vget_high_s32(p_lo), vget_high_s32(p_hi));
			const int32x4_t even = vuzp1q_s32(lo_p, hi_p);
			const int32x4_t odd = vuzp2q_s32(lo_p, hi_p);
			const int32x4_t acc = Sub ? vsubq_s32(odd, even) : vaddq_s32(odd, even);
			const int32x4_t odd_out = Sub ? vmvnq_s32(odd) : odd;
			const int32x4_t lo = vzip1q_s32(acc, odd_out);
			const int32x4_t hi = vzip2q_s32(acc, odd_out);
			vst1q_s32(Ee(gpr).LO.SL, lo);
			vst1q_s32(Ee(gpr).HI.SL, hi);
			if constexpr (WriteRd)
				vst1q_s32(Gpr(gpr, Rd(arg)).SL, vtrn1q_s32(lo, hi));
			EE_NEXT();
		}
#endif

		template <Exit kExit>
		[[gnu::always_inline]] static EE_RET_TYPE TakenExit(EE_ARGS)
		{
			const u32 tar = static_cast<u32>(br);
			if constexpr (kExit == Exit::WaitLoop)
			{
				if (tar == ctx->lastBranchTo && ctx->waitLoopEnabled) [[unlikely]]
					EE_TAIL(Slow_TakenBranchExit);
			}
			if (IsOddExit(rem)) [[unlikely]]
				EE_TAIL(OddExit);

			ctx->lastBranchTo = tar;
			late += blk->taken_charge;

			// Only a WaitLoop exit can be a register branch's, whose target changes.
			if constexpr (kExit == Exit::WaitLoop)
			{
				if (blk->taken_link->start_pc != tar) [[unlikely]]
					EE_TAIL(Slow_TakenElsewhere);
			}
			if (late >= 0) [[unlikely]]
				EE_TAIL(Slow_TakenEventExit);

			if constexpr (kExit == Exit::Spin)
				EE_TAIL(Slow_SpinBackEdge);
			EE_CHAIN_TO(blk->taken_link);
		}

		template <Exit kExit>
		[[gnu::always_inline]] static EE_RET_TYPE BranchExit(EE_ARGS)
		{
			if (br & kTaken)
				EE_TAIL(TakenExit<kExit>);
			EE_TAIL(NotTakenExit);
		}

		static EE_RET_TYPE Op_SkipMpeg(EE_ARGS)
		{
			gpr[2].UD[0] = 1;
			br = gpr[31].UL[0];
			if (blk->taken_link->start_pc != gpr[31].UL[0])
				blk->taken_link = &s_unlinked[1];
			EE_TAIL(TakenExit<Exit::Plain>);
		}

#define EE_BRANCH(target) \
	do \
	{ \
		br = (target); \
		if constexpr (kNext != Exit::OnTape) \
			EE_TAIL(TakenExit<kNext>); \
		br |= kTaken; \
		EE_NEXT_OR_SUCC(); \
	} while (0)
#define EE_NO_BRANCH() \
	do \
	{ \
		br = 0; \
		if constexpr (kNext != Exit::OnTape) \
			EE_TAIL(NotTakenExit); \
		EE_NEXT_OR_SUCC(); \
	} while (0)

		// Hot branch / jump handlers (used when BLOCK_FLAG_HAS_CACHED_DELAY is set).
		template <Exit kNext, u8 kV = 0, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_BEQ(EE_ARGS)
		{
			if (static_cast<s64>(Read<kV & 1>(gpr, Rs(arg), v)) == static_cast<s64>(Read<kV & 2>(gpr, Rt(arg), v)))
				EE_BRANCH(Imm(arg));
			if ((br & kTestEvent) != 0 && late >= 0) [[unlikely]]
				EE_TAIL(Slow_BeqBneNotTaken);
			EE_NO_BRANCH();
		}

		template <Exit kNext, u8 kV = 0, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_BNE(EE_ARGS)
		{
			if (static_cast<s64>(Read<kV & 1>(gpr, Rs(arg), v)) != static_cast<s64>(Read<kV & 2>(gpr, Rt(arg), v)))
				EE_BRANCH(Imm(arg));
			if ((br & kTestEvent) != 0 && late >= 0) [[unlikely]]
				EE_TAIL(Slow_BeqBneNotTaken);
			EE_NO_BRANCH();
		}

		template <Exit kNext, u8 kV = 0, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_BLEZ(EE_ARGS)
		{
			if (static_cast<s64>(Read<kV & 1>(gpr, Rs(arg), v)) <= 0)
				EE_BRANCH(Imm(arg));
			EE_NO_BRANCH();
		}

		template <Exit kNext, u8 kV = 0, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_BGTZ(EE_ARGS)
		{
			if (static_cast<s64>(Read<kV & 1>(gpr, Rs(arg), v)) > 0)
				EE_BRANCH(Imm(arg));
			EE_NO_BRANCH();
		}

		template <Exit kNext, u8 kV = 0, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_BLTZ(EE_ARGS)
		{
			if (static_cast<s64>(Read<kV & 1>(gpr, Rs(arg), v)) < 0)
				EE_BRANCH(Imm(arg));
			EE_NO_BRANCH();
		}

		template <Exit kNext, u8 kV = 0, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_BGEZ(EE_ARGS)
		{
			if (static_cast<s64>(Read<kV & 1>(gpr, Rs(arg), v)) >= 0)
				EE_BRANCH(Imm(arg));
			EE_NO_BRANCH();
		}

		template <Exit kNext, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_BLTZAL(EE_ARGS)
		{
			gpr[31].UD[0] = blk->fallthrough_pc;
			if (Gpr(gpr, Rs(arg)).SD[0] < 0)
				EE_BRANCH(Imm(arg));
			EE_NO_BRANCH();
		}

		template <Exit kNext, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_BGEZAL(EE_ARGS)
		{
			gpr[31].UD[0] = blk->fallthrough_pc;
			if (Gpr(gpr, Rs(arg)).SD[0] >= 0)
				EE_BRANCH(Imm(arg));
			EE_NO_BRANCH();
		}

		template <Exit kNext, u8 kV = 0, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_BEQL(EE_ARGS)
		{
			if (static_cast<s64>(Read<kV & 1>(gpr, Rs(arg), v)) == static_cast<s64>(Read<kV & 2>(gpr, Rt(arg), v)))
				EE_BRANCH(Imm(arg));
			EE_TAIL(NotTakenExit);
		}

		template <Exit kNext, u8 kV = 0, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_BNEL(EE_ARGS)
		{
			if (static_cast<s64>(Read<kV & 1>(gpr, Rs(arg), v)) != static_cast<s64>(Read<kV & 2>(gpr, Rt(arg), v)))
				EE_BRANCH(Imm(arg));
			EE_TAIL(NotTakenExit);
		}

		template <Exit kNext, u8 kV = 0, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_BLEZL(EE_ARGS)
		{
			if (static_cast<s64>(Read<kV & 1>(gpr, Rs(arg), v)) <= 0)
				EE_BRANCH(Imm(arg));
			EE_TAIL(NotTakenExit);
		}

		template <Exit kNext, u8 kV = 0, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_BGTZL(EE_ARGS)
		{
			if (static_cast<s64>(Read<kV & 1>(gpr, Rs(arg), v)) > 0)
				EE_BRANCH(Imm(arg));
			EE_TAIL(NotTakenExit);
		}

		template <Exit kNext, u8 kV = 0, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_BLTZL(EE_ARGS)
		{
			if (static_cast<s64>(Read<kV & 1>(gpr, Rs(arg), v)) < 0)
				EE_BRANCH(Imm(arg));
			EE_TAIL(NotTakenExit);
		}

		template <Exit kNext, u8 kV = 0, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_BGEZL(EE_ARGS)
		{
			if (static_cast<s64>(Read<kV & 1>(gpr, Rs(arg), v)) >= 0)
				EE_BRANCH(Imm(arg));
			EE_TAIL(NotTakenExit);
		}

		// BC1F, BC1T, BC1FL and BC1TL. Unlike BEQ and BNE, a BC1F or BC1T not taken tests for events only after its delay slot.
		template <bool IfSet, bool Likely, Exit kNext, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_BC1(EE_ARGS)
		{
			if (((Fpu(gpr).fprc[31] & kFcrC) != 0) == IfSet)
				EE_BRANCH(Imm(arg));
			if constexpr (Likely)
				EE_TAIL(NotTakenExit);
			EE_NO_BRANCH();
		}

		// COP0's condition: the DMA channels D_PCR names are done.
		static __fi bool DmaCondition()
		{
			return ((dmacRegs.stat.CIS | ~dmacRegs.pcr.CPC) & 0x3FFu) == 0x3FFu;
		}

		// BC0F, BC0T, BC0FL and BC0TL.
		template <bool IfSet, bool Likely, Exit kNext, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_BC0(EE_ARGS)
		{
			if (DmaCondition() == IfSet)
				EE_BRANCH(Imm(arg));
			if constexpr (Likely)
				EE_TAIL(NotTakenExit);
			EE_NO_BRANCH();
		}

		template <Exit kNext, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_J(EE_ARGS)
		{
			EE_BRANCH(Imm(arg));
		}

		template <Exit kNext, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_JAL(EE_ARGS)
		{
			gpr[31].UD[0] = v = blk->fallthrough_pc;
			EE_BRANCH(Imm(arg));
		}

		template <Exit kNext, u8 kV = 0, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_JR(EE_ARGS)
		{
			EE_BRANCH(static_cast<u32>(Read<kV & 1>(gpr, Rs(arg), v)));
		}

		template <bool WriteLink, Exit kNext, u8 kV = 0, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_JALR(EE_ARGS)
		{
			const u32 tar = static_cast<u32>(Read<kV & 1>(gpr, Rs(arg), v));
			if constexpr (WriteLink)
				Gpr(gpr, Rd(arg)).UD[0] = v = blk->fallthrough_pc;
			EE_BRANCH(tar);
		}

		// Cold fallbacks and hot chaining block terminators.
		EE_TAPE_COLD static EE_RET_TYPE Op_Generic(EE_ARGS)
		{
			SyncFaultState(op, ctx, blk, br, rem, late);
			const u64 was_br = br;
			const s64 was_late = late;
			const u64 was_event = Ee(gpr).nextEventCycle;
			const s64 was_rem = rem;
			const u32 idx = Meta(arg);
			const u32 next_pc = cpuRegs.pc;
			g_ee_pool_fn[blk->pool_offset + idx]();

			if (!ResumeAfterCall(op, ctx, blk, br, rem, late)) [[unlikely]]
				EE_TAIL(Slow_GoOn<>);
			if (cpuRegs.pc != next_pc && idx < blk->instruction_count) [[unlikely]]
			{
				const u32 body_end =
					(blk->flags & BLOCK_FLAG_ENDS_WITH_BRANCH) ? (blk->instruction_count - 1u) :
																 blk->instruction_count;
				if ((idx + 1u) < body_end)
				{
					IntMaterializeIssue();
				}
				else if ((blk->flags & BLOCK_FLAG_ENDS_WITH_BRANCH) == 0)
				{
					*ctx->cpuBlockCycles += EEBlockHeader::Eighths(blk->not_taken_cost);
					g_deferred.block = nullptr;
					EE_TAIL(Slow_GoOn<>);
				}
				EE_STOP();
			}
			if (late == was_late && Ee(gpr).nextEventCycle == was_event && rem == was_rem)
				br = was_br;
			EE_NEXT();
		}

		// The interpreter's own function, for one that reads and writes registers and the clock's registers only.
		template <void (*Fn)()>
		static EE_RET_TYPE Op_Call(EE_ARGS)
		{
			cpuRegs.code = Imm(arg);
			SetClock(late);
			Fn();
			EE_NEXT();
		}

		// The same for one that may bring the next event closer.
		template <void (*Fn)()>
		static EE_RET_TYPE Op_CallEvent(EE_ARGS)
		{
			const u64 was_event = Ee(gpr).nextEventCycle;
			cpuRegs.code = Imm(arg);
			SetClock(late);
			Fn();
			if (Ee(gpr).nextEventCycle != was_event) [[unlikely]]
			{
				late += was_event - Ee(gpr).nextEventCycle;
				br |= kTestEvent;
			}
			EE_NEXT();
		}

		// Ends its block like SYSCALL, with the exits' work for a path that ends here.
		static EE_RET_TYPE Op_ERET(EE_ARGS)
		{
			if (Meta(arg) + 1u != blk->instruction_count || (blk->flags & BLOCK_FLAG_ENDS_WITH_BRANCH) != 0) [[unlikely]]
				EE_TAIL(Op_Generic);
			cpuRegs.code = Imm(arg);
			SetClock(late);
			R5900::Interpreter::OpcodeImpl::COP0::ERET();
			*ctx->lastBranchToPtr = ctx->lastBranchTo;
			*ctx->cpuBlockCycles = static_cast<u32>(rem) + EEBlockHeader::Eighths(blk->not_taken_cost);
			g_deferred.block = nullptr;
			EE_TAIL(Slow_GoOn<>);
		}

		// ADD, SUB and ADDI. A result that overflows is left to the interpreter, which traps.
		template <bool IsImm, bool Sub>
		static EE_RET_TYPE Op_AddTrap(EE_ARGS)
		{
			const s32 rs = static_cast<s32>(Gpr(gpr, Rs(arg)).UD[0]);
			const s32 rt = static_cast<s32>(IsImm ? Imm(arg) : static_cast<u32>(Gpr(gpr, Rt(arg)).UD[0]));
			s32 sum;
			if (Sub ? __builtin_sub_overflow(rs, rt, &sum) : __builtin_add_overflow(rs, rt, &sum)) [[unlikely]]
				EE_TAIL(Op_Generic);
			Gpr(gpr, Rd(arg)).SD[0] = sum;
			EE_NEXT();
		}

		// With VU0 idle, COP2_SPECIAL's _vu0FinishMicro returns at once, so the
		// op is its table entry alone. rs picks SPECIAL2 over SPECIAL1, rd the slot.
		template <EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_Cop2Macro(EE_ARGS)
		{
			if (VU0.VI[REG_VPU_STAT].UL & 1) [[unlikely]]
				EE_TAIL(Op_Generic);
			cpuRegs.code = Imm(arg);
			(Rs(arg) ? Int_COP2SPECIAL2PrintTable : Int_COP2SPECIAL1PrintTable)[Rd(arg)]();
			EE_NEXT_OR_SUCC();
		}

#if VU_NEON_INTERP
		// The op's own function, for a lane the kernel leaves undecided.
		EE_TAPE_COLD static EE_RET_TYPE Slow_Cop2Fmac(EE_ARGS)
		{
			cpuRegs.code = op->imm;
			Int_COP2SPECIAL1PrintTable[op->imm & 0x3Fu]();
			EE_NEXT();
		}

		enum class Fmac : u8
		{
			Add,
			Sub,
			Mul,
			Madd,
			Msub,
		};

		enum class Ft : u8
		{
			Lane, // rt counts words from vf0, so it can be Q or I too
			Whole,
			Cross, // OPMULA and OPMSUB
		};

		static constexpr u32 kAccIndex = offsetof(VURegs, ACC) / sizeof(VECTOR);
		static_assert(offsetof(VURegs, VF) == 0 && offsetof(VURegs, VI) == 32 * sizeof(VECTOR));

		static __fi u32* Vu0Vector(u8 index)
		{
			return reinterpret_cast<VECTOR*>(&VU0)[index].UL;
		}

		static __fi bool Vu0Runs()
		{
			return (VU0.VI[REG_VPU_STAT].UL & 1) != 0;
		}

		// The Z and S bits of a MAC flag, for values that neither overflowed nor underflowed.
		static __fi u32 MacOf(uint32x4_t val, u32 xyzw)
		{
			alignas(16) static constexpr u32 zero[4] = {8, 4, 2, 1};
			alignas(16) static constexpr u32 sign[4] = {0x80, 0x40, 0x20, 0x10};
			const uint32x4_t negative = vreinterpretq_u32_s32(vcltzq_s32(vreinterpretq_s32_u32(val)));
			const uint32x4_t bits = vorrq_u32(vandq_u32(VuNeonInterp::detail::IsZero(val), vld1q_u32(zero)),
				vandq_u32(VuNeonInterp::detail::Opaque(negative), vld1q_u32(sign)));
			return vaddvq_u32(bits) & (xyzw * 0x11u);
		}

		static __fi u32 StatusOf(u32 mac)
		{
			return ((mac & 0x0Fu) ? 1u : 0u) | ((mac & 0xF0u) ? 2u : 0u);
		}

		// Once a game has seen a zero and a negative result, both sticky bits are set until it clears them.
		static __fi bool StickyIsFull()
		{
			return (VU0.statusflag & 0xC0u) == 0xC0u;
		}

		static __fi void CommitFlags(uint32x4_t res, u32 xyzw)
		{
			const u32 mac = MacOf(res, xyzw);
			const u32 status = StatusOf(mac);
			const u32 all = (VU0.statusflag & 0xFC0u) | status | (status << 6);
			VU0.statusflag = all;
			VU0.VI[REG_STATUS_FLAG].UL = (VU0.VI[REG_STATUS_FLAG].UL & 0xFF0u) | (all & 0xFCFu);
			VU0.macflag = (VU0.macflag & ~0xFFFFu) | mac;
			VU0.VI[REG_MAC_FLAG].UL = VU0.macflag;
		}

		template <bool Full>
		static __fi void StoreLanes(u32* dst, uint32x4_t val, u32 xyzw)
		{
			using VuNeonInterp::detail::kLaneMask;
			vst1q_u32(dst, Full ? val : vbslq_u32(vld1q_u32(kLaneMask[xyzw]), val, vld1q_u32(dst)));
		}

		// rd, rs and rt are the vectors to write, fs and ft. Without WriteFlags a later FMAC of the block writes the
		// flags, so only the sticky ones are left to do. Idle: an op before this one waited for VU0 already.
		template <Fmac Kind, Ft kFt, bool WriteFlags, bool Full, bool Idle, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_Cop2Fmac(EE_ARGS)
		{
			using namespace VuNeonInterp::detail;
			if (!Idle && Vu0Runs()) [[unlikely]]
				EE_TAIL(Op_Generic);
			const u32 xyzw = Full ? 0xFu : (Imm(arg) >> 21) & 0xFu;
			uint32x4_t fs = vld1q_u32(Vu0Vector(Rs(arg)));
			uint32x4_t ft;
			if constexpr (kFt != Ft::Lane)
				ft = vld1q_u32(Vu0Vector(Rt(arg)));
			if constexpr (kFt == Ft::Cross)
			{
				fs = RotateFs(fs);
				ft = vld1q_lane_u32(&VU0.VI[REG_I].UL, RotateFt(ft), 3);
			}
			const u32* const lane = reinterpret_cast<const u32*>(&VU0) + Rt(arg);
			uint32x4_t undecided, res, product;
			if constexpr (Kind == Fmac::Add || Kind == Fmac::Sub)
			{
				if constexpr (kFt == Ft::Lane)
					ft = vld1q_dup_u32(lane);
				res = AddSubLanes(fs, ft, Kind == Fmac::Sub, undecided);
				product = res;
			}
			else
			{
				if constexpr (kFt == Ft::Lane)
					product = MulLanes(fs, *lane, undecided);
				else
					product = MulLanes(fs, ft, undecided);
				res = Kind == Fmac::Mul ? product : AccumulateLanes(vld1q_u32(VU0.ACC.UL), product, Kind == Fmac::Msub, undecided);
			}
			if (Full ? vmaxvq_u32(undecided) != 0u : AnyLane(undecided, xyzw)) [[unlikely]]
				EE_TAIL(Slow_Cop2Fmac);

			StoreLanes<Full>(Vu0Vector(Rd(arg)), res, xyzw);
			if constexpr (!WriteFlags || Kind == Fmac::Madd || Kind == Fmac::Msub)
			{
				if (!StickyIsFull()) [[unlikely]]
				{
					VU0.statusflag |= StatusOf(MacOf(res, xyzw)) << 6;
					if constexpr (Kind == Fmac::Madd || Kind == Fmac::Msub)
						VU0.statusflag |= StatusOf(MacOf(product, xyzw)) << 6;
				}
			}
			if constexpr (WriteFlags)
				CommitFlags(res, xyzw);
			EE_NEXT_OR_SUCC();
		}

		template <u32 Rows>
		EE_TAPE_COLD static EE_RET_TYPE Slow_Cop2Transform(EE_ARGS)
		{
			const u32* const words = &g_ee_pool_code[blk->pool_offset + op->meta];
			for (u32 i = 0; i < Rows; ++i)
			{
				cpuRegs.code = words[i];
				Int_COP2SPECIAL1PrintTable[words[i] & 0x3Fu]();
			}
			EE_NEXT();
		}

		// A vector times a matrix: MULA, or MADDA to add to ACC, then MADDA with ft's next lanes, the last one MADDA or MADD.
		// rd is the vector that one writes, rs ft and rt xyzw; imm has the fs.
		template <u32 Rows, bool Accumulate, bool WriteFlags, bool Full, bool Idle, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_Cop2Transform(EE_ARGS)
		{
			using namespace VuNeonInterp::detail;
			if (!Idle && Vu0Runs()) [[unlikely]]
				EE_TAIL((Slow_PairFallback<Rows, false>));
			const u32 xyzw = Full ? 0xFu : Rt(arg);
			const u32 fs = Imm(arg);
			const uint32x4_t b = vld1q_u32(Vu0Vector(Rs(arg)));
			const VuNeonInterp::FtParts ft = PrepareFt(b);
			const uint32x4_t scale = PrepareShortScale(b);
			uint32x4_t undecided, undecided1, undecided2, undecided3;
			const uint32x4_t p0 = MulLanes<0>(vld1q_u32(Vu0Vector(static_cast<u8>(fs))), ft, undecided, scale);
			const uint32x4_t p1 = MulLanes<1>(vld1q_u32(Vu0Vector(static_cast<u8>(fs >> 8))), ft, undecided1, scale);
			const uint32x4_t p2 = MulLanes<2>(vld1q_u32(Vu0Vector(static_cast<u8>(fs >> 16))), ft, undecided2, scale);
			uint32x4_t s0 = p0;
			if constexpr (Accumulate)
				s0 = AccumulateLanes(vld1q_u32(VU0.ACC.UL), p0, false, undecided);
			const uint32x4_t s1 = AccumulateLanes(s0, p1, false, undecided1);
			const uint32x4_t s2 = AccumulateLanes(s1, p2, false, undecided2);
			undecided = vorrq_u32(undecided, vorrq_u32(undecided1, undecided2));
			uint32x4_t p3, res = s2;
			if constexpr (Rows == 4)
			{
				p3 = MulLanes<3>(vld1q_u32(Vu0Vector(static_cast<u8>(fs >> 24))), ft, undecided3, scale);
				res = AccumulateLanes(s2, p3, false, undecided3);
				undecided = vorrq_u32(undecided, undecided3);
			}
			if (Full ? vmaxvq_u32(undecided) != 0u : AnyLane(undecided, xyzw)) [[unlikely]]
				EE_TAIL(Slow_Cop2Transform<Rows>);

			StoreLanes<Full>(VU0.ACC.UL, Rows == 4 ? s2 : s1, xyzw);
			StoreLanes<Full>(Vu0Vector(Rd(arg)), res, xyzw);
			if (!StickyIsFull()) [[unlikely]]
			{
				u32 mac = MacOf(p0, xyzw) | MacOf(s0, xyzw) | MacOf(p1, xyzw) | MacOf(p2, xyzw) | MacOf(s1, xyzw) | MacOf(s2, xyzw);
				if constexpr (Rows == 4)
					mac |= MacOf(p3, xyzw) | MacOf(res, xyzw);
				VU0.statusflag |= StatusOf(mac) << 6;
			}
			if constexpr (WriteFlags)
				CommitFlags(res, xyzw);
			EE_NEXT_OR_SUCC();
		}

		// The ops that leave the flags alone. rd is the vector to write, rs fs and rt ft, as a lane where the op takes one.
		enum class Cop2 : u8
		{
			Max,
			MaxLane,
			Mini,
			MiniLane,
			Itof0,
			Itof4,
			Itof12,
			Itof15,
			Ftoi0,
			Ftoi4,
			Ftoi12,
			Ftoi15,
			Abs,
			Move,
			Mr32,
			Clip,
		};

		template <Cop2 Kind, bool Full, bool Idle, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_Cop2Move(EE_ARGS)
		{
			if (!Idle && Vu0Runs()) [[unlikely]]
				EE_TAIL(Op_Generic);
			const u32 xyzw = Full ? 0xFu : (Imm(arg) >> 21) & 0xFu;
			VECTOR* const vectors = reinterpret_cast<VECTOR*>(&VU0);
			VECTOR* const dst = &vectors[Rd(arg)];
			const VECTOR& fs = vectors[Rs(arg)];
			const u32 lane = reinterpret_cast<const u32*>(&VU0)[Rt(arg)];
			if constexpr (Kind == Cop2::Max)
				VuNeonInterp::Max(dst, fs, vectors[Rt(arg)], xyzw);
			else if constexpr (Kind == Cop2::MaxLane)
				VuNeonInterp::MaxBroadcast(dst, fs, lane, xyzw);
			else if constexpr (Kind == Cop2::Mini)
				VuNeonInterp::Mini(dst, fs, vectors[Rt(arg)], xyzw);
			else if constexpr (Kind == Cop2::MiniLane)
				VuNeonInterp::MiniBroadcast(dst, fs, lane, xyzw);
			else if constexpr (Kind == Cop2::Itof0)
				VuNeonInterp::Itof<0>(dst, fs, xyzw);
			else if constexpr (Kind == Cop2::Itof4)
				VuNeonInterp::Itof<4>(dst, fs, xyzw);
			else if constexpr (Kind == Cop2::Itof12)
				VuNeonInterp::Itof<12>(dst, fs, xyzw);
			else if constexpr (Kind == Cop2::Itof15)
				VuNeonInterp::Itof<15>(dst, fs, xyzw);
			else if constexpr (Kind == Cop2::Ftoi0)
				VuNeonInterp::Ftoi<0>(dst, fs, xyzw);
			else if constexpr (Kind == Cop2::Ftoi4)
				VuNeonInterp::Ftoi<4>(dst, fs, xyzw);
			else if constexpr (Kind == Cop2::Ftoi12)
				VuNeonInterp::Ftoi<12>(dst, fs, xyzw);
			else if constexpr (Kind == Cop2::Ftoi15)
				VuNeonInterp::Ftoi<15>(dst, fs, xyzw);
			else if constexpr (Kind == Cop2::Abs)
				VuNeonInterp::Abs(dst, fs, xyzw);
			else if constexpr (Kind == Cop2::Move)
				VuNeonInterp::Move(dst, fs, xyzw);
			else if constexpr (Kind == Cop2::Mr32)
				VuNeonInterp::Mr32(dst, fs, xyzw);
			else
			{
				VuNeonInterp::Clip(&VU0, fs, lane);
				VU0.VI[REG_CLIP_FLAG].UL = VU0.clipflag;
			}
			EE_NEXT_OR_SUCC();
		}

		// NOP and WAITQ, where VU0 may still run.
		static EE_RET_TYPE Op_Cop2Wait(EE_ARGS)
		{
			if (Vu0Runs()) [[unlikely]]
				EE_TAIL(Op_Generic);
			EE_NEXT();
		}

		static __fi u32 Cop2Special2Slot(u32 code)
		{
			return (code & 3u) | ((code >> 4) & 0x7Cu);
		}

		template <Fmac Kind, Ft kFt, bool WriteFlags, bool Full>
		static EeTapeFn Cop2FmacOf(bool idle)
		{
			return idle ? Op_Cop2Fmac<Kind, kFt, WriteFlags, Full, true> : Op_Cop2Fmac<Kind, kFt, WriteFlags, Full, false>;
		}

		template <Fmac Kind, Ft kFt>
		static EeTapeFn Cop2FmacOf(bool write_flags, bool full, bool idle)
		{
			if (write_flags)
				return full ? Cop2FmacOf<Kind, kFt, true, true>(idle) : Cop2FmacOf<Kind, kFt, true, false>(idle);
			return full ? Cop2FmacOf<Kind, kFt, false, true>(idle) : Cop2FmacOf<Kind, kFt, false, false>(idle);
		}

		template <Cop2 Kind>
		static EeTapeFn Cop2MoveOf(bool full, bool idle)
		{
			if (full)
				return idle ? Op_Cop2Move<Kind, true, true> : Op_Cop2Move<Kind, true, false>;
			return idle ? Op_Cop2Move<Kind, false, true> : Op_Cop2Move<Kind, false, false>;
		}

		template <u32 Rows, bool Accumulate, bool WriteFlags>
		static EeTapeFn Cop2TransformOf(bool full, bool idle)
		{
			if (full)
				return idle ? Op_Cop2Transform<Rows, Accumulate, WriteFlags, true, true> : Op_Cop2Transform<Rows, Accumulate, WriteFlags, true, false>;
			return idle ? Op_Cop2Transform<Rows, Accumulate, WriteFlags, false, true> : Op_Cop2Transform<Rows, Accumulate, WriteFlags, false, false>;
		}

		static EeTapeFn Cop2TransformOf(u32 rows, bool accumulate, bool write_flags, bool full, bool idle)
		{
			static constexpr EeTapeFn (*of[2][2][2])(bool, bool) = {
				{{Cop2TransformOf<3, false, false>, Cop2TransformOf<3, false, true>}, {Cop2TransformOf<3, true, false>, Cop2TransformOf<3, true, true>}},
				{{Cop2TransformOf<4, false, false>, Cop2TransformOf<4, false, true>}, {Cop2TransformOf<4, true, false>, Cop2TransformOf<4, true, true>}}};
			return of[rows - 3u][accumulate][write_flags](full, idle);
		}

		struct Cop2Op
		{
			enum : u8
			{
				None,
				Fmac_,
				Move,
				Wait,
			} type = None;
			Fmac kind{};
			Ft ft = Ft::Lane;
			Cop2 move{};
			u8 rd = 0;
			u8 rt = 0;
		};

		static Cop2Op ParseCop2(u32 code)
		{
			Cop2Op r;
			if ((code >> 25) != 0x25u)
				return r;
			const u32 funct = code & 0x3Fu;
			const bool special2 = funct >= 0x3Cu;
			const u32 slot = special2 ? Cop2Special2Slot(code) : funct;
			const u8 ft = (code >> 16) & 0x1Fu;
			const u8 fd = (code >> 6) & 0x1Fu;
			constexpr u8 q = 4 * (32 + REG_Q);
			constexpr u8 i = 4 * (32 + REG_I);
			r.rd = special2 ? static_cast<u8>(kAccIndex) : fd;
			r.rt = static_cast<u8>(ft * 4u + (slot & 3u));

			const auto fmac = [&](Fmac kind, Ft how, u8 rt) {
				r.type = (r.rd != 0) ? Cop2Op::Fmac_ : Cop2Op::None;
				r.kind = kind;
				r.ft = how;
				r.rt = rt;
				return r;
			};
			const auto move = [&](Cop2 kind, u8 rd, u8 rt) {
				r.type = (rd != 0 || kind == Cop2::Clip) ? Cop2Op::Move : Cop2Op::Wait;
				r.move = kind;
				r.rd = rd;
				r.rt = rt;
				return r;
			};

			static constexpr Fmac kinds[4] = {Fmac::Add, Fmac::Sub, Fmac::Madd, Fmac::Msub};
			if (slot < 0x10u)
				return fmac(kinds[slot >> 2], Ft::Lane, r.rt);
			if (slot >= 0x20u && slot <= 0x27u) // q and i, by twos
				return fmac(kinds[((slot & 4u) >> 2) | ((slot & 1u) << 1)], Ft::Lane, (slot & 2u) ? i : q);
			if (slot >= 0x28u && slot <= 0x2Du && slot != 0x2Bu)
			{
				static constexpr Fmac whole[6] = {Fmac::Add, Fmac::Madd, Fmac::Mul, Fmac::Mul, Fmac::Sub, Fmac::Msub};
				return fmac(whole[slot - 0x28u], Ft::Whole, ft);
			}
			if (slot == 0x2Eu)
				return fmac(special2 ? Fmac::Mul : Fmac::Msub, Ft::Cross, ft);
			if ((slot >> 2) == 6)
				return fmac(Fmac::Mul, Ft::Lane, r.rt);
			if (slot == 0x1Cu)
				return fmac(Fmac::Mul, Ft::Lane, q);
			if (slot == 0x1Eu)
				return fmac(Fmac::Mul, Ft::Lane, i);
			if (!special2)
			{
				switch (slot)
				{
					case 0x10: case 0x11: case 0x12: case 0x13: return move(Cop2::MaxLane, fd, r.rt);
					case 0x14: case 0x15: case 0x16: case 0x17: return move(Cop2::MiniLane, fd, r.rt);
					case 0x1D: return move(Cop2::MaxLane, fd, i);
					case 0x1F: return move(Cop2::MiniLane, fd, i);
					case 0x2B: return move(Cop2::Max, fd, ft);
					case 0x2F: return move(Cop2::Mini, fd, ft);
					default: return r;
				}
			}
			switch (slot)
			{
				case 0x10: return move(Cop2::Itof0, ft, 0);
				case 0x11: return move(Cop2::Itof4, ft, 0);
				case 0x12: return move(Cop2::Itof12, ft, 0);
				case 0x13: return move(Cop2::Itof15, ft, 0);
				case 0x14: return move(Cop2::Ftoi0, ft, 0);
				case 0x15: return move(Cop2::Ftoi4, ft, 0);
				case 0x16: return move(Cop2::Ftoi12, ft, 0);
				case 0x17: return move(Cop2::Ftoi15, ft, 0);
				case 0x1D: return move(Cop2::Abs, ft, 0);
				case 0x1F: return move(Cop2::Clip, 0, static_cast<u8>(ft * 4u + 3u));
				case 0x30: return move(Cop2::Move, ft, 0);
				case 0x31: return move(Cop2::Mr32, ft, 0);
				case 0x2F: case 0x3B: r.type = Cop2Op::Wait; return r; // NOP, WAITQ
				default: return r;
			}
		}
#endif

		// The COP2 transfers below: with VU0 idle, vu0Sync returns at once, so each is its move alone. While VU0 runs,
		// that holds if the sync can be put off. This charges the same cycles as intUpdateCPUCycles.
		static __fi bool Cop2SkipsSync(const EeTapeOp* op, const EeExecCtx* ctx, const EEBlockHeader* blk, u64& br, s64& rem, s64& late, u32 reg, bool ee_writes)
		{
			if (!(VU0.VI[REG_VPU_STAT].UL & 1)) [[likely]]
				return true;
			// A transfer with the .I bit waits for VU0.
			const u32 code = g_ee_pool_code[blk->pool_offset + op->meta];
			if ((code >> 26) == 0x12u && (code & 1u) != 0)
				return false;
#ifdef PCSX2_RECOMPILER_TESTS
			if (R5900::Issue::g_testExtraPer1024 != 0)
				return false;
#endif
			const u32 prefix = g_ee_pool_prefix[blk->pool_offset + op->meta] * ctx->eighths;
			u32 charge = static_cast<u32>(rem) + prefix;
			const u32 cycles = ScaleBlockCycles(charge, CostRate());
			const u64 nextCycle = cpuRegs.nextEventCycle + late + cycles;
			// A VF register may still be in VU0's pipe, and then a read has to wait.
			if (!ee_writes && reg < 32 && nextCycle - VU0.cycle < 4)
				return false;
			if (!vu0OweSync(nextCycle, 1ull << reg, ee_writes))
				return false;
			late += cycles;
			rem = OwedCycles(charge - prefix);
			br |= kTestEvent;
			return true;
		}

		// A read with the harness's read hook set goes to the interpreter, which calls it.
		static __fi bool Cop2ReadIsHooked()
		{
#ifdef PCSX2_RECOMPILER_TESTS
			return g_cop2ReadHook != nullptr;
#else
			return false;
#endif
		}

		template <EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_QMFC2(EE_ARGS)
		{
			if (Cop2ReadIsHooked() || !Cop2SkipsSync(op, ctx, blk, br, rem, late, Rd(arg), false)) [[unlikely]]
				EE_TAIL(Op_Generic);
			if (Rt(arg))
				r128_store(&Gpr(gpr, Rt(arg)).UQ, r128_load(&VU0.VF[Rd(arg)].UQ));
			EE_NEXT_OR_SUCC();
		}

		template <bool IsVi, EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_CFC2(EE_ARGS)
		{
			if (Cop2ReadIsHooked() || (IsVi ? !Cop2SkipsSync(op, ctx, blk, br, rem, late, 32u + Rd(arg), false) :
											  (VU0.VI[REG_VPU_STAT].UL & 1) != 0)) [[unlikely]]
				EE_TAIL(Op_Generic);
			if (Rt(arg))
			{
				if (Rd(arg) == REG_R)
					Gpr(gpr, Rt(arg)).UL[0] = VU0.VI[REG_R].UL & 0x7FFFFFu;
				else
					Gpr(gpr, Rt(arg)).SD[0] = static_cast<s32>(VU0.VI[Rd(arg)].UL);
			}
			EE_NEXT_OR_SUCC();
		}

		template <EeTapeFn kSucc = nullptr>
		static EE_RET_TYPE Op_QMTC2(EE_ARGS)
		{
			if (!Cop2SkipsSync(op, ctx, blk, br, rem, late, Rd(arg), true)) [[unlikely]]
				EE_TAIL(Op_Generic);
			if (Rd(arg))
				r128_store(&VU0.VF[Rd(arg)].UQ, r128_load(&Gpr(gpr, Rt(arg)).UQ));
			EE_NEXT_OR_SUCC();
		}

		// VI0 to VI15 only: the control registers have side effects.
		static EE_RET_TYPE Op_CTC2Vi(EE_ARGS)
		{
			if (!Cop2SkipsSync(op, ctx, blk, br, rem, late, 32u + Rd(arg), true)) [[unlikely]]
				EE_TAIL(Op_Generic);
			if (Rd(arg))
				VU0.VI[Rd(arg)].US[0] = static_cast<u16>(Gpr(gpr, Rt(arg)).UD[0]);
			EE_NEXT();
		}

		// Like the interpreter, LQC2 and SQC2 keep the address's low four bits.
		template <u8 kV = 0, EeTapeFn kSucc = nullptr, bool Far = false>
		static EE_RET_TYPE Op_LQC2(EE_ARGS)
		{
			const u32 addr = static_cast<u32>(Read<kV & 1>(gpr, Rs(arg), v)) + Imm(arg);
			if (!Far && (addr & kNotRam) != 0) [[unlikely]]
				EE_TAIL(Op_LQC2<0, nullptr, true>);
			const uptr p = PtrOf<Far>(ctx, ram, addr);
			if ((Far && static_cast<sptr>(p) < 0) || (addr & 0xFFFu) > 0xFF0u ||
				!Cop2SkipsSync(op, ctx, blk, br, rem, late, Rt(arg), true)) [[unlikely]]
				EE_TAIL(Op_Generic);
			if (Rt(arg))
				r128_store(&VU0.VF[Rt(arg)].UQ, r128_load_unaligned(reinterpret_cast<const void*>(p)));
			EE_NEXT_OR_SUCC();
		}

		template <u8 kV = 0, EeTapeFn kSucc = nullptr, bool Far = false>
		static EE_RET_TYPE Op_SQC2(EE_ARGS)
		{
			const u32 addr = static_cast<u32>(Read<kV & 1>(gpr, Rs(arg), v)) + Imm(arg);
			if (!Far && (addr & kNotRam) != 0) [[unlikely]]
				EE_TAIL(Op_SQC2<0, nullptr, true>);
			const uptr p = PtrOf<Far>(ctx, ram, addr);
			if ((Far && static_cast<sptr>(p) < 0) || (addr & 0xFFFu) > 0xFF0u ||
				!Cop2SkipsSync(op, ctx, blk, br, rem, late, Rt(arg), false)) [[unlikely]]
				EE_TAIL(Op_Generic);
			r128_store_unaligned(reinterpret_cast<void*>(p), r128_load(&VU0.VF[Rt(arg)].UQ));
			if (HasCode<Far>(ctx, ram, p)) [[unlikely]]
				EE_TAIL(Slow_SmcWrite<16>);
			EE_NEXT_OR_SUCC();
		}

		EE_TAPE_COLD static EE_RET_TYPE Op_BranchGeneric(EE_ARGS)
		{
			SyncFaultState(op, ctx, blk, br, rem, late);
			g_branch_handled = false;
			g_ee_pool_fn[blk->pool_offset + Meta(arg)]();
			late = LateBy();
			ctx->lastBranchTo = *ctx->lastBranchToPtr;
			if (g_branch_handled || !g_deferred.block)
				EE_STOP();
			rem = OwedCycles(*ctx->cpuBlockCycles);
			br = 0;
			EE_NEXT();
		}

		EE_TAPE_COLD static EE_RET_TYPE Op_BranchUncached(EE_ARGS)
		{
			SyncFaultState(op, ctx, blk, br, rem, late);
			g_branch_handled = false;
			g_ee_pool_fn[blk->pool_offset + Meta(arg)]();
			late = LateBy();
			ctx->lastBranchTo = *ctx->lastBranchToPtr;
			if (g_branch_handled || !g_deferred.block)
				EE_STOP();
			IntMaterializeIssue();
			late = LateBy();
			EE_STOP();
		}

		EE_TAPE_COLD static EE_RET_TYPE Slow_Continue(EE_ARGS)
		{
			cpuRegs.pc = blk->fallthrough_pc;
			g_deferred.block = nullptr;
			*ctx->cpuBlockCycles = static_cast<u32>(rem);
			s_goes_on = blk;
			EE_STOP();
		}

		// The path goes on past the capacity: no end cost, and only the block built to carry it on may follow.
		static EE_RET_TYPE Op_Term_EndContinue(EE_ARGS)
		{
			rem += EEBlockHeader::Eighths(blk->taken_cost);
			if (IsChainable(blk->fallthrough_link, blk->fallthrough_pc, ctx)) [[likely]]
				EE_CHAIN_TO(blk->fallthrough_link);
			EE_TAIL(Slow_Continue);
		}

		static EE_RET_TYPE Op_Term_EndNone(EE_ARGS)
		{
			rem += EEBlockHeader::Eighths(blk->not_taken_cost);
			EE_CHAIN_TO(blk->fallthrough_link);
		}

		// A game often waits in a lap of pure blocks that only reads RAM. If a lap comes back with the same registers
		// and cycle remainder, it repeats until an event handler changes what it reads. So every lap that ends before
		// the next event can be skipped, and the lap after them fires that event where it would.
		static bool IsSpinLoad(u32 code)
		{
			switch (code >> 26)
			{
				case 0x20: case 0x21: case 0x23: case 0x24: case 0x25: case 0x27: case 0x37:
					return true;
				default:
					return false;
			}
		}

		// A JAL or BAL links a fixed return a lap may not come back through; JR and JALR go where a register says.
		static bool IsSpinPureOp(u32 code)
		{
			switch (code >> 26)
			{
				case 0x00:
					switch (code & 0x3Fu)
					{
						case 0x08:
							return true;
						case 0x09:
						case 0x00: case 0x02: case 0x03: case 0x04: case 0x06: case 0x07: case 0x0A: case 0x0B:
						case 0x14: case 0x16: case 0x17: case 0x21: case 0x23: case 0x24: case 0x25: case 0x26:
						case 0x27: case 0x2A: case 0x2B: case 0x2D: case 0x2F: case 0x38: case 0x3A: case 0x3B:
						case 0x3C: case 0x3E: case 0x3F:
							return true;
						default:
							return false;
					}
				case 0x01:
					return ((code >> 16) & 0x1Fu) <= 0x03u;
				case 0x10: // BC0
					return ((code >> 21) & 0x1Fu) == 0x08u && ((code >> 16) & 0x1Fu) <= 0x03u;
				case 0x02: case 0x04: case 0x05: case 0x06: case 0x07: case 0x14: case 0x15: case 0x16: case 0x17:
					return true;
				case 0x09: case 0x0A: case 0x0B: case 0x0C: case 0x0D: case 0x0E: case 0x0F: case 0x19:
					return true;
				default:
					return IsSpinLoad(code);
			}
		}

		// Whether a pure block's closing jump or branch is taken (BuildBlock never puts one in a body slot).
		static bool SpinBranchTaken(u32 code, const GPR_reg* gpr)
		{
			const s64 rs = gpr[(code >> 21) & 0x1Fu].SD[0];
			const s64 rt = gpr[(code >> 16) & 0x1Fu].SD[0];
			switch (code >> 26)
			{
				case 0x01: return ((code >> 16) & 1u) ? rs >= 0 : rs < 0;
				case 0x10: return DmaCondition() == (((code >> 16) & 1u) != 0);
				case 0x04: case 0x14: return rs == rt;
				case 0x05: case 0x15: return rs != rt;
				case 0x06: case 0x16: return rs <= 0;
				case 0x07: case 0x17: return rs > 0;
				default: return true;
			}
		}

		// A likely branch whose delay slot is not on the tape, as the break of a division check: fine unless it is taken.
		static EE_RET_TYPE Op_LikelyUncached(EE_ARGS)
		{
			if (SpinBranchTaken(Imm(arg), gpr))
				EE_TAIL(Op_BranchUncached);
			EE_TAIL(NotTakenExit);
		}

		// Before a branch at the end of its page. A write to its delay slot's page does not reach the block, so it looks
		// whether the word is still the one on the tape. If not, the step loop goes on at the branch.
		static EE_RET_TYPE Op_DelayOnNextPage(EE_ARGS)
		{
			const u32 addr = blk->fallthrough_pc - 4u;
			const uptr p = PtrOf<true>(ctx, ram, addr);
			if (static_cast<sptr>(p) >= 0 && *reinterpret_cast<const u32*>(p) == Imm(arg)) [[likely]]
				EE_NEXT();

			PublishBlock(ctx, blk, rem, late);
			cpuRegs.pc = addr - 4u;
			g_deferred.count = op->meta;
			g_deferred.delay_ran = false;
			*ctx->lastBranchToPtr = ctx->lastBranchTo;
			IntMaterializeIssue();
			blk->state = BLOCK_NONE;
			blk->tape = s_stop_tape;
			late = LateBy();
			EE_STOP();
		}

		// One load, read as Op_Load reads it, when it is aligned and its address is EE RAM or the scratchpad.
		static bool SpinLoad(u32 code, GPR_reg* gpr, const vtlb_private::VTLBVirtual* vmap, const EeExecCtx* ctx)
		{
			const u32 rt = (code >> 16) & 0x1Fu;
			const u32 addr = gpr[(code >> 21) & 0x1Fu].UL[0] + static_cast<u32>(static_cast<s32>(static_cast<s16>(code)));
			const u32 size_mask = (code >> 26) == 0x37u ? 7u : ((code >> 26) & 3u) == 3u ? 3u : ((code >> 26) & 1u);
			const uptr p = vmap[addr >> 12].raw() + addr;
			if ((addr & size_mask) != 0 || static_cast<sptr>(p) < 0 || p - reinterpret_cast<uptr>(eeMem->Main) >= kTrackedRamBytes)
				return false;
			if (rt == 0)
				return true;
			switch (code >> 26)
			{
				case 0x20: gpr[rt].SD[0] = *reinterpret_cast<const s8*>(p); break;
				case 0x21: gpr[rt].SD[0] = *reinterpret_cast<const s16*>(p); break;
				case 0x23: gpr[rt].SD[0] = *reinterpret_cast<const s32*>(p); break;
				case 0x24: gpr[rt].UD[0] = *reinterpret_cast<const u8*>(p); break;
				case 0x25: gpr[rt].UD[0] = *reinterpret_cast<const u16*>(p); break;
				case 0x27: gpr[rt].UD[0] = *reinterpret_cast<const u32*>(p); break;
				default: gpr[rt].UD[0] = *reinterpret_cast<const u64*>(p); break;
			}
			return true;
		}

		// One body or delay word of a pure block: a load as above, anything else through its interpreter function.
		static bool SpinRunWord(const EEBlockHeader* b, u32 w, GPR_reg* gpr, const vtlb_private::VTLBVirtual* vmap,
			const EeExecCtx* ctx)
		{
			const u32 code = g_ee_pool_code[b->pool_offset + w];
			if (code == 0)
				return true;
			if (IsSpinLoad(code))
				return SpinLoad(code, gpr, vmap, ctx);
			cpuRegs.code = code;
			g_ee_pool_fn[b->pool_offset + w]();
			return true;
		}

		static EEBlockHeader* SpinNextBlock(EEBlockHeader* link, u32 pc, const EeExecCtx* ctx)
		{
			if (IsChainable(link, pc, ctx))
				return link;
			EEBlockHeader* const next = FindBlock(pc);
			return (next && IsChainable(next, pc, ctx)) ? next : nullptr;
		}

		constexpr u32 kSpinMaxBlocks = 8;
		constexpr u8 kSpinMissLimit = 4;

		// A taken or fallen-through branch with its delay slot on the tape.
		template <Exit kExit>
		static EE_RET_TYPE Op_Term_BranchExit(EE_ARGS)
		{
			EE_TAIL(BranchExit<kExit>);
		}

		// What a handler does to v: sets it to the GPR it writes, keeps it, or writes a GPR some other way.
		enum class VEffect : u8
		{
			kSet,
			kSet31,
			kKeep,
			kLose,
		};
		struct EeVForm
		{
			EeTapeFn fn[4]; // by which of rs (1) and rt (2) it takes from v
			u8 reads;
			VEffect effect;
		};
		struct EeRunForm
		{
			EeVForm v;
			EeTapeFn far;
		};
		template <Run Kind, bool Store, u32 N>
		static constexpr EeRunForm kRunForm = {
			{{Op_TransferRun<Kind, Store, N>, Op_TransferRun<Kind, Store, N, 1>, Op_TransferRun<Kind, Store, N>, Op_TransferRun<Kind, Store, N, 1>},
				1, (Store || Kind >= Run::FprWord) ? VEffect::kKeep : VEffect::kLose},
			Op_TransferRun<Kind, Store, N, 0, nullptr, true>};
		template <Run Kind, bool Store>
		static constexpr std::array<const EeRunForm*, 7> kRunForms = {&kRunForm<Kind, Store, 2>, &kRunForm<Kind, Store, 3>, &kRunForm<Kind, Store, 4>,
			&kRunForm<Kind, Store, 5>, &kRunForm<Kind, Store, 6>, &kRunForm<Kind, Store, 7>, &kRunForm<Kind, Store, 8>};
		static constexpr std::array<const EeRunForm*, 7> kAllRunForms[5][2] = {
			{kRunForms<Run::Word, false>, kRunForms<Run::Word, true>},
			{kRunForms<Run::Dword, false>, kRunForms<Run::Dword, true>},
			{kRunForms<Run::Quad, false>, kRunForms<Run::Quad, true>},
			{kRunForms<Run::FprWord, false>, kRunForms<Run::FprWord, true>},
			{kRunForms<Run::VfQuad, false>, kRunForms<Run::VfQuad, true>},
		};

		static const EeVForm* VForm(EeTapeFn fn)
		{
			static constexpr EeVForm forms[] = {
				{{Op_ADDIU<>, Op_ADDIU<1>, Op_ADDIU<>, Op_ADDIU<1>}, 1, VEffect::kSet},
				{{Op_DADDIU<>, Op_DADDIU<1>, Op_DADDIU<>, Op_DADDIU<1>}, 1, VEffect::kSet},
				{{Op_ANDI<>, Op_ANDI<1>, Op_ANDI<>, Op_ANDI<1>}, 1, VEffect::kSet},
				{{Op_ORI<>, Op_ORI<1>, Op_ORI<>, Op_ORI<1>}, 1, VEffect::kSet},
				{{Op_XORI<>, Op_XORI<1>, Op_XORI<>, Op_XORI<1>}, 1, VEffect::kSet},
				{{Op_SLTI<>, Op_SLTI<1>, Op_SLTI<>, Op_SLTI<1>}, 1, VEffect::kSet},
				{{Op_SLTIU<>, Op_SLTIU<1>, Op_SLTIU<>, Op_SLTIU<1>}, 1, VEffect::kSet},
				{{Op_SLL<>, Op_SLL<1>, Op_SLL<>, Op_SLL<1>}, 1, VEffect::kSet},
				{{Op_SRL<>, Op_SRL<1>, Op_SRL<>, Op_SRL<1>}, 1, VEffect::kSet},
				{{Op_SRA<>, Op_SRA<1>, Op_SRA<>, Op_SRA<1>}, 1, VEffect::kSet},
				{{Op_DSLL<>, Op_DSLL<1>, Op_DSLL<>, Op_DSLL<1>}, 1, VEffect::kSet},
				{{Op_DSRL<>, Op_DSRL<1>, Op_DSRL<>, Op_DSRL<1>}, 1, VEffect::kSet},
				{{Op_DSRA<>, Op_DSRA<1>, Op_DSRA<>, Op_DSRA<1>}, 1, VEffect::kSet},
				{{Op_ADDU<>, Op_ADDU<1>, Op_ADDU<2>, Op_ADDU<3>}, 3, VEffect::kSet},
				{{Op_SUBU<>, Op_SUBU<1>, Op_SUBU<2>, Op_SUBU<3>}, 3, VEffect::kSet},
				{{Op_DADDU<>, Op_DADDU<1>, Op_DADDU<2>, Op_DADDU<3>}, 3, VEffect::kSet},
				{{Op_DSUBU<>, Op_DSUBU<1>, Op_DSUBU<2>, Op_DSUBU<3>}, 3, VEffect::kSet},
				{{Op_AND<>, Op_AND<1>, Op_AND<2>, Op_AND<3>}, 3, VEffect::kSet},
				{{Op_OR<>, Op_OR<1>, Op_OR<2>, Op_OR<3>}, 3, VEffect::kSet},
				{{Op_XOR<>, Op_XOR<1>, Op_XOR<2>, Op_XOR<3>}, 3, VEffect::kSet},
				{{Op_NOR<>, Op_NOR<1>, Op_NOR<2>, Op_NOR<3>}, 3, VEffect::kSet},
				{{Op_SLT<>, Op_SLT<1>, Op_SLT<2>, Op_SLT<3>}, 3, VEffect::kSet},
				{{Op_SLTU<>, Op_SLTU<1>, Op_SLTU<2>, Op_SLTU<3>}, 3, VEffect::kSet},
				{{Op_LUI<>, Op_LUI<>, Op_LUI<>, Op_LUI<>}, 0, VEffect::kSet},
				{{Op_MFC1<>, Op_MFC1<>, Op_MFC1<>, Op_MFC1<>}, 0, VEffect::kSet},
				{{Op_Mult<false, 0, true>, Op_Mult<false, 0, true, 1>, Op_Mult<false, 0, true, 2>, Op_Mult<false, 0, true, 3>}, 3, VEffect::kSet},
				{{Op_Mult<true, 0, true>, Op_Mult<true, 0, true, 1>, Op_Mult<true, 0, true, 2>, Op_Mult<true, 0, true, 3>}, 3, VEffect::kSet},
				{{Op_Mult<false, 1, true>, Op_Mult<false, 1, true, 1>, Op_Mult<false, 1, true, 2>, Op_Mult<false, 1, true, 3>}, 3, VEffect::kSet},
				{{Op_Mult<true, 1, true>, Op_Mult<true, 1, true, 1>, Op_Mult<true, 1, true, 2>, Op_Mult<true, 1, true, 3>}, 3, VEffect::kSet},
				{{Op_Mult<false, 0, false>, Op_Mult<false, 0, false, 1>, Op_Mult<false, 0, false, 2>, Op_Mult<false, 0, false, 3>}, 3, VEffect::kKeep},
				{{Op_Mult<true, 0, false>, Op_Mult<true, 0, false, 1>, Op_Mult<true, 0, false, 2>, Op_Mult<true, 0, false, 3>}, 3, VEffect::kKeep},
				{{Op_Mult<false, 1, false>, Op_Mult<false, 1, false, 1>, Op_Mult<false, 1, false, 2>, Op_Mult<false, 1, false, 3>}, 3, VEffect::kKeep},
				{{Op_Mult<true, 1, false>, Op_Mult<true, 1, false, 1>, Op_Mult<true, 1, false, 2>, Op_Mult<true, 1, false, 3>}, 3, VEffect::kKeep},
				{{Op_MFHiLo<true, 0>, Op_MFHiLo<true, 0>, Op_MFHiLo<true, 0>, Op_MFHiLo<true, 0>}, 0, VEffect::kSet},
				{{Op_MTHiLo<true, 0>, Op_MTHiLo<true, 0, 1>, Op_MTHiLo<true, 0>, Op_MTHiLo<true, 0, 1>}, 1, VEffect::kKeep},
				{{Op_MFHiLo<true, 1>, Op_MFHiLo<true, 1>, Op_MFHiLo<true, 1>, Op_MFHiLo<true, 1>}, 0, VEffect::kSet},
				{{Op_MTHiLo<true, 1>, Op_MTHiLo<true, 1, 1>, Op_MTHiLo<true, 1>, Op_MTHiLo<true, 1, 1>}, 1, VEffect::kKeep},
				{{Op_MFHiLo<false, 0>, Op_MFHiLo<false, 0>, Op_MFHiLo<false, 0>, Op_MFHiLo<false, 0>}, 0, VEffect::kSet},
				{{Op_MTHiLo<false, 0>, Op_MTHiLo<false, 0, 1>, Op_MTHiLo<false, 0>, Op_MTHiLo<false, 0, 1>}, 1, VEffect::kKeep},
				{{Op_MFHiLo<false, 1>, Op_MFHiLo<false, 1>, Op_MFHiLo<false, 1>, Op_MFHiLo<false, 1>}, 0, VEffect::kSet},
				{{Op_MTHiLo<false, 1>, Op_MTHiLo<false, 1, 1>, Op_MTHiLo<false, 1>, Op_MTHiLo<false, 1, 1>}, 1, VEffect::kKeep},
				{{Op_MOVZ<>, Op_MOVZ<1>, Op_MOVZ<2>, Op_MOVZ<3>}, 3, VEffect::kLose},
				{{Op_MOVN<>, Op_MOVN<1>, Op_MOVN<2>, Op_MOVN<3>}, 3, VEffect::kLose},
				{{Op_MTC1<>, Op_MTC1<>, Op_MTC1<2>, Op_MTC1<2>}, 2, VEffect::kKeep},
				{{Op_Load<u8, true, 0, true, true>, Op_Load<u8, true, 0, true, true, 1>, Op_Load<u8, true, 0, true, true>, Op_Load<u8, true, 0, true, true, 1>}, 1, VEffect::kSet},
				{{Op_Load<u16, true, 1, true, true>, Op_Load<u16, true, 1, true, true, 1>, Op_Load<u16, true, 1, true, true>, Op_Load<u16, true, 1, true, true, 1>}, 1, VEffect::kSet},
				{{Op_Load<u32, true, 3, true, true>, Op_Load<u32, true, 3, true, true, 1>, Op_Load<u32, true, 3, true, true>, Op_Load<u32, true, 3, true, true, 1>}, 1, VEffect::kSet},
				{{Op_Load<u8, false, 0, true, true>, Op_Load<u8, false, 0, true, true, 1>, Op_Load<u8, false, 0, true, true>, Op_Load<u8, false, 0, true, true, 1>}, 1, VEffect::kSet},
				{{Op_Load<u16, false, 1, true, true>, Op_Load<u16, false, 1, true, true, 1>, Op_Load<u16, false, 1, true, true>, Op_Load<u16, false, 1, true, true, 1>}, 1, VEffect::kSet},
				{{Op_Load<u32, false, 3, true, false>, Op_Load<u32, false, 3, true, false, 1>, Op_Load<u32, false, 3, true, false>, Op_Load<u32, false, 3, true, false, 1>}, 1, VEffect::kSet},
				{{Op_Load<u64, false, 7, true, false>, Op_Load<u64, false, 7, true, false, 1>, Op_Load<u64, false, 7, true, false>, Op_Load<u64, false, 7, true, false, 1>}, 1, VEffect::kSet},
				{{Op_Store<u8, 0>, Op_Store<u8, 0, 1>, Op_Store<u8, 0, 2>, Op_Store<u8, 0, 3>}, 3, VEffect::kKeep},
				{{Op_Store<u16, 1>, Op_Store<u16, 1, 1>, Op_Store<u16, 1, 2>, Op_Store<u16, 1, 3>}, 3, VEffect::kKeep},
				{{Op_Store<u32, 3>, Op_Store<u32, 3, 1>, Op_Store<u32, 3, 2>, Op_Store<u32, 3, 3>}, 3, VEffect::kKeep},
				{{Op_Store<u64, 7>, Op_Store<u64, 7, 1>, Op_Store<u64, 7, 2>, Op_Store<u64, 7, 3>}, 3, VEffect::kKeep},
				{{Op_LQ<true>, Op_LQ<true, 1>, Op_LQ<true>, Op_LQ<true, 1>}, 1, VEffect::kLose},
				{{Op_LWC1<>, Op_LWC1<1>, Op_LWC1<>, Op_LWC1<1>}, 1, VEffect::kKeep},
				{{Op_SQ<>, Op_SQ<1>, Op_SQ<>, Op_SQ<1>}, 1, VEffect::kKeep},
				{{Op_SWC1<>, Op_SWC1<1>, Op_SWC1<>, Op_SWC1<1>}, 1, VEffect::kKeep},
				{{Op_SQ2<>, Op_SQ2<1>, Op_SQ2<>, Op_SQ2<1>}, 1, VEffect::kKeep},
				{{Op_LQ2<>, Op_LQ2<1>, Op_LQ2<>, Op_LQ2<1>}, 1, VEffect::kLose},
				{{Op_SD2<>, Op_SD2<1>, Op_SD2<2>, Op_SD2<3>}, 3, VEffect::kKeep},
				{{Op_LD2<>, Op_LD2<1>, Op_LD2<>, Op_LD2<1>}, 1, VEffect::kLose},
				{{Op_SWC1_2<>, Op_SWC1_2<1>, Op_SWC1_2<>, Op_SWC1_2<1>}, 1, VEffect::kKeep},
				{{Op_LWC1_2<>, Op_LWC1_2<1>, Op_LWC1_2<>, Op_LWC1_2<1>}, 1, VEffect::kKeep},
				{{Op_LQC2<>, Op_LQC2<1>, Op_LQC2<>, Op_LQC2<1>}, 1, VEffect::kKeep},
				{{Op_SQC2<>, Op_SQC2<1>, Op_SQC2<>, Op_SQC2<1>}, 1, VEffect::kKeep},
				{{Op_BEQ<Exit::OnTape>, Op_BEQ<Exit::OnTape, 1>, Op_BEQ<Exit::OnTape, 2>, Op_BEQ<Exit::OnTape, 3>}, 3, VEffect::kKeep},
				{{Op_BNE<Exit::OnTape>, Op_BNE<Exit::OnTape, 1>, Op_BNE<Exit::OnTape, 2>, Op_BNE<Exit::OnTape, 3>}, 3, VEffect::kKeep},
				{{Op_BEQL<Exit::OnTape>, Op_BEQL<Exit::OnTape, 1>, Op_BEQL<Exit::OnTape, 2>, Op_BEQL<Exit::OnTape, 3>}, 3, VEffect::kKeep},
				{{Op_BNEL<Exit::OnTape>, Op_BNEL<Exit::OnTape, 1>, Op_BNEL<Exit::OnTape, 2>, Op_BNEL<Exit::OnTape, 3>}, 3, VEffect::kKeep},
				{{Op_BLEZ<Exit::OnTape>, Op_BLEZ<Exit::OnTape, 1>, Op_BLEZ<Exit::OnTape>, Op_BLEZ<Exit::OnTape, 1>}, 1, VEffect::kKeep},
				{{Op_BGTZ<Exit::OnTape>, Op_BGTZ<Exit::OnTape, 1>, Op_BGTZ<Exit::OnTape>, Op_BGTZ<Exit::OnTape, 1>}, 1, VEffect::kKeep},
				{{Op_BLTZ<Exit::OnTape>, Op_BLTZ<Exit::OnTape, 1>, Op_BLTZ<Exit::OnTape>, Op_BLTZ<Exit::OnTape, 1>}, 1, VEffect::kKeep},
				{{Op_BGEZ<Exit::OnTape>, Op_BGEZ<Exit::OnTape, 1>, Op_BGEZ<Exit::OnTape>, Op_BGEZ<Exit::OnTape, 1>}, 1, VEffect::kKeep},
				{{Op_BLEZL<Exit::OnTape>, Op_BLEZL<Exit::OnTape, 1>, Op_BLEZL<Exit::OnTape>, Op_BLEZL<Exit::OnTape, 1>}, 1, VEffect::kKeep},
				{{Op_BGTZL<Exit::OnTape>, Op_BGTZL<Exit::OnTape, 1>, Op_BGTZL<Exit::OnTape>, Op_BGTZL<Exit::OnTape, 1>}, 1, VEffect::kKeep},
				{{Op_BLTZL<Exit::OnTape>, Op_BLTZL<Exit::OnTape, 1>, Op_BLTZL<Exit::OnTape>, Op_BLTZL<Exit::OnTape, 1>}, 1, VEffect::kKeep},
				{{Op_BGEZL<Exit::OnTape>, Op_BGEZL<Exit::OnTape, 1>, Op_BGEZL<Exit::OnTape>, Op_BGEZL<Exit::OnTape, 1>}, 1, VEffect::kKeep},
				{{Op_JR<Exit::OnTape>, Op_JR<Exit::OnTape, 1>, Op_JR<Exit::OnTape>, Op_JR<Exit::OnTape, 1>}, 1, VEffect::kKeep},
				{{Op_JALR<true, Exit::OnTape>, Op_JALR<true, Exit::OnTape, 1>, Op_JALR<true, Exit::OnTape>, Op_JALR<true, Exit::OnTape, 1>}, 1, VEffect::kSet},
				{{Op_JALR<false, Exit::OnTape>, Op_JALR<false, Exit::OnTape, 1>, Op_JALR<false, Exit::OnTape>, Op_JALR<false, Exit::OnTape, 1>}, 1, VEffect::kKeep},
				{{Op_JAL<Exit::OnTape>, Op_JAL<Exit::OnTape>, Op_JAL<Exit::OnTape>, Op_JAL<Exit::OnTape>}, 0, VEffect::kSet31},
				{{Op_J<Exit::OnTape>, Op_J<Exit::OnTape>, Op_J<Exit::OnTape>, Op_J<Exit::OnTape>}, 0, VEffect::kKeep},
				{{Op_BC1<true, true, Exit::OnTape>, Op_BC1<true, true, Exit::OnTape>, Op_BC1<true, true, Exit::OnTape>, Op_BC1<true, true, Exit::OnTape>}, 0, VEffect::kKeep},
				{{Op_BC1<true, false, Exit::OnTape>, Op_BC1<true, false, Exit::OnTape>, Op_BC1<true, false, Exit::OnTape>, Op_BC1<true, false, Exit::OnTape>}, 0, VEffect::kKeep},
				{{Op_BC1<false, true, Exit::OnTape>, Op_BC1<false, true, Exit::OnTape>, Op_BC1<false, true, Exit::OnTape>, Op_BC1<false, true, Exit::OnTape>}, 0, VEffect::kKeep},
				{{Op_BC1<false, false, Exit::OnTape>, Op_BC1<false, false, Exit::OnTape>, Op_BC1<false, false, Exit::OnTape>, Op_BC1<false, false, Exit::OnTape>}, 0, VEffect::kKeep},
				{{Op_BC0<true, true, Exit::OnTape>, Op_BC0<true, true, Exit::OnTape>, Op_BC0<true, true, Exit::OnTape>, Op_BC0<true, true, Exit::OnTape>}, 0, VEffect::kKeep},
				{{Op_BC0<true, false, Exit::OnTape>, Op_BC0<true, false, Exit::OnTape>, Op_BC0<true, false, Exit::OnTape>, Op_BC0<true, false, Exit::OnTape>}, 0, VEffect::kKeep},
				{{Op_BC0<false, true, Exit::OnTape>, Op_BC0<false, true, Exit::OnTape>, Op_BC0<false, true, Exit::OnTape>, Op_BC0<false, true, Exit::OnTape>}, 0, VEffect::kKeep},
				{{Op_BC0<false, false, Exit::OnTape>, Op_BC0<false, false, Exit::OnTape>, Op_BC0<false, false, Exit::OnTape>, Op_BC0<false, false, Exit::OnTape>}, 0, VEffect::kKeep},
				{{Op_BEQ<Exit::Plain>, Op_BEQ<Exit::Plain, 1>, Op_BEQ<Exit::Plain, 2>, Op_BEQ<Exit::Plain, 3>}, 3, VEffect::kKeep},
				{{Op_BNE<Exit::Plain>, Op_BNE<Exit::Plain, 1>, Op_BNE<Exit::Plain, 2>, Op_BNE<Exit::Plain, 3>}, 3, VEffect::kKeep},
				{{Op_BEQL<Exit::Plain>, Op_BEQL<Exit::Plain, 1>, Op_BEQL<Exit::Plain, 2>, Op_BEQL<Exit::Plain, 3>}, 3, VEffect::kKeep},
				{{Op_BNEL<Exit::Plain>, Op_BNEL<Exit::Plain, 1>, Op_BNEL<Exit::Plain, 2>, Op_BNEL<Exit::Plain, 3>}, 3, VEffect::kKeep},
				{{Op_BLEZ<Exit::Plain>, Op_BLEZ<Exit::Plain, 1>, Op_BLEZ<Exit::Plain>, Op_BLEZ<Exit::Plain, 1>}, 1, VEffect::kKeep},
				{{Op_BGTZ<Exit::Plain>, Op_BGTZ<Exit::Plain, 1>, Op_BGTZ<Exit::Plain>, Op_BGTZ<Exit::Plain, 1>}, 1, VEffect::kKeep},
				{{Op_BLTZ<Exit::Plain>, Op_BLTZ<Exit::Plain, 1>, Op_BLTZ<Exit::Plain>, Op_BLTZ<Exit::Plain, 1>}, 1, VEffect::kKeep},
				{{Op_BGEZ<Exit::Plain>, Op_BGEZ<Exit::Plain, 1>, Op_BGEZ<Exit::Plain>, Op_BGEZ<Exit::Plain, 1>}, 1, VEffect::kKeep},
				{{Op_BLEZL<Exit::Plain>, Op_BLEZL<Exit::Plain, 1>, Op_BLEZL<Exit::Plain>, Op_BLEZL<Exit::Plain, 1>}, 1, VEffect::kKeep},
				{{Op_BGTZL<Exit::Plain>, Op_BGTZL<Exit::Plain, 1>, Op_BGTZL<Exit::Plain>, Op_BGTZL<Exit::Plain, 1>}, 1, VEffect::kKeep},
				{{Op_BLTZL<Exit::Plain>, Op_BLTZL<Exit::Plain, 1>, Op_BLTZL<Exit::Plain>, Op_BLTZL<Exit::Plain, 1>}, 1, VEffect::kKeep},
				{{Op_BGEZL<Exit::Plain>, Op_BGEZL<Exit::Plain, 1>, Op_BGEZL<Exit::Plain>, Op_BGEZL<Exit::Plain, 1>}, 1, VEffect::kKeep},
				{{Op_JR<Exit::Plain>, Op_JR<Exit::Plain, 1>, Op_JR<Exit::Plain>, Op_JR<Exit::Plain, 1>}, 1, VEffect::kKeep},
				{{Op_JALR<true, Exit::Plain>, Op_JALR<true, Exit::Plain, 1>, Op_JALR<true, Exit::Plain>, Op_JALR<true, Exit::Plain, 1>}, 1, VEffect::kSet},
				{{Op_JALR<false, Exit::Plain>, Op_JALR<false, Exit::Plain, 1>, Op_JALR<false, Exit::Plain>, Op_JALR<false, Exit::Plain, 1>}, 1, VEffect::kKeep},
				{{Op_JAL<Exit::Plain>, Op_JAL<Exit::Plain>, Op_JAL<Exit::Plain>, Op_JAL<Exit::Plain>}, 0, VEffect::kSet31},
				{{Op_J<Exit::Plain>, Op_J<Exit::Plain>, Op_J<Exit::Plain>, Op_J<Exit::Plain>}, 0, VEffect::kKeep},
				{{Op_BC1<true, true, Exit::Plain>, Op_BC1<true, true, Exit::Plain>, Op_BC1<true, true, Exit::Plain>, Op_BC1<true, true, Exit::Plain>}, 0, VEffect::kKeep},
				{{Op_BC1<true, false, Exit::Plain>, Op_BC1<true, false, Exit::Plain>, Op_BC1<true, false, Exit::Plain>, Op_BC1<true, false, Exit::Plain>}, 0, VEffect::kKeep},
				{{Op_BC1<false, true, Exit::Plain>, Op_BC1<false, true, Exit::Plain>, Op_BC1<false, true, Exit::Plain>, Op_BC1<false, true, Exit::Plain>}, 0, VEffect::kKeep},
				{{Op_BC1<false, false, Exit::Plain>, Op_BC1<false, false, Exit::Plain>, Op_BC1<false, false, Exit::Plain>, Op_BC1<false, false, Exit::Plain>}, 0, VEffect::kKeep},
				{{Op_BC0<true, true, Exit::Plain>, Op_BC0<true, true, Exit::Plain>, Op_BC0<true, true, Exit::Plain>, Op_BC0<true, true, Exit::Plain>}, 0, VEffect::kKeep},
				{{Op_BC0<true, false, Exit::Plain>, Op_BC0<true, false, Exit::Plain>, Op_BC0<true, false, Exit::Plain>, Op_BC0<true, false, Exit::Plain>}, 0, VEffect::kKeep},
				{{Op_BC0<false, true, Exit::Plain>, Op_BC0<false, true, Exit::Plain>, Op_BC0<false, true, Exit::Plain>, Op_BC0<false, true, Exit::Plain>}, 0, VEffect::kKeep},
				{{Op_BC0<false, false, Exit::Plain>, Op_BC0<false, false, Exit::Plain>, Op_BC0<false, false, Exit::Plain>, Op_BC0<false, false, Exit::Plain>}, 0, VEffect::kKeep},
				{{Op_BEQ<Exit::WaitLoop>, Op_BEQ<Exit::WaitLoop, 1>, Op_BEQ<Exit::WaitLoop, 2>, Op_BEQ<Exit::WaitLoop, 3>}, 3, VEffect::kKeep},
				{{Op_BNE<Exit::WaitLoop>, Op_BNE<Exit::WaitLoop, 1>, Op_BNE<Exit::WaitLoop, 2>, Op_BNE<Exit::WaitLoop, 3>}, 3, VEffect::kKeep},
				{{Op_BEQL<Exit::WaitLoop>, Op_BEQL<Exit::WaitLoop, 1>, Op_BEQL<Exit::WaitLoop, 2>, Op_BEQL<Exit::WaitLoop, 3>}, 3, VEffect::kKeep},
				{{Op_BNEL<Exit::WaitLoop>, Op_BNEL<Exit::WaitLoop, 1>, Op_BNEL<Exit::WaitLoop, 2>, Op_BNEL<Exit::WaitLoop, 3>}, 3, VEffect::kKeep},
				{{Op_BLEZ<Exit::WaitLoop>, Op_BLEZ<Exit::WaitLoop, 1>, Op_BLEZ<Exit::WaitLoop>, Op_BLEZ<Exit::WaitLoop, 1>}, 1, VEffect::kKeep},
				{{Op_BGTZ<Exit::WaitLoop>, Op_BGTZ<Exit::WaitLoop, 1>, Op_BGTZ<Exit::WaitLoop>, Op_BGTZ<Exit::WaitLoop, 1>}, 1, VEffect::kKeep},
				{{Op_BLTZ<Exit::WaitLoop>, Op_BLTZ<Exit::WaitLoop, 1>, Op_BLTZ<Exit::WaitLoop>, Op_BLTZ<Exit::WaitLoop, 1>}, 1, VEffect::kKeep},
				{{Op_BGEZ<Exit::WaitLoop>, Op_BGEZ<Exit::WaitLoop, 1>, Op_BGEZ<Exit::WaitLoop>, Op_BGEZ<Exit::WaitLoop, 1>}, 1, VEffect::kKeep},
				{{Op_BLEZL<Exit::WaitLoop>, Op_BLEZL<Exit::WaitLoop, 1>, Op_BLEZL<Exit::WaitLoop>, Op_BLEZL<Exit::WaitLoop, 1>}, 1, VEffect::kKeep},
				{{Op_BGTZL<Exit::WaitLoop>, Op_BGTZL<Exit::WaitLoop, 1>, Op_BGTZL<Exit::WaitLoop>, Op_BGTZL<Exit::WaitLoop, 1>}, 1, VEffect::kKeep},
				{{Op_BLTZL<Exit::WaitLoop>, Op_BLTZL<Exit::WaitLoop, 1>, Op_BLTZL<Exit::WaitLoop>, Op_BLTZL<Exit::WaitLoop, 1>}, 1, VEffect::kKeep},
				{{Op_BGEZL<Exit::WaitLoop>, Op_BGEZL<Exit::WaitLoop, 1>, Op_BGEZL<Exit::WaitLoop>, Op_BGEZL<Exit::WaitLoop, 1>}, 1, VEffect::kKeep},
				{{Op_JR<Exit::WaitLoop>, Op_JR<Exit::WaitLoop, 1>, Op_JR<Exit::WaitLoop>, Op_JR<Exit::WaitLoop, 1>}, 1, VEffect::kKeep},
				{{Op_JALR<true, Exit::WaitLoop>, Op_JALR<true, Exit::WaitLoop, 1>, Op_JALR<true, Exit::WaitLoop>, Op_JALR<true, Exit::WaitLoop, 1>}, 1, VEffect::kSet},
				{{Op_JALR<false, Exit::WaitLoop>, Op_JALR<false, Exit::WaitLoop, 1>, Op_JALR<false, Exit::WaitLoop>, Op_JALR<false, Exit::WaitLoop, 1>}, 1, VEffect::kKeep},
				{{Op_JAL<Exit::WaitLoop>, Op_JAL<Exit::WaitLoop>, Op_JAL<Exit::WaitLoop>, Op_JAL<Exit::WaitLoop>}, 0, VEffect::kSet31},
				{{Op_J<Exit::WaitLoop>, Op_J<Exit::WaitLoop>, Op_J<Exit::WaitLoop>, Op_J<Exit::WaitLoop>}, 0, VEffect::kKeep},
				{{Op_BC1<true, true, Exit::WaitLoop>, Op_BC1<true, true, Exit::WaitLoop>, Op_BC1<true, true, Exit::WaitLoop>, Op_BC1<true, true, Exit::WaitLoop>}, 0, VEffect::kKeep},
				{{Op_BC1<true, false, Exit::WaitLoop>, Op_BC1<true, false, Exit::WaitLoop>, Op_BC1<true, false, Exit::WaitLoop>, Op_BC1<true, false, Exit::WaitLoop>}, 0, VEffect::kKeep},
				{{Op_BC1<false, true, Exit::WaitLoop>, Op_BC1<false, true, Exit::WaitLoop>, Op_BC1<false, true, Exit::WaitLoop>, Op_BC1<false, true, Exit::WaitLoop>}, 0, VEffect::kKeep},
				{{Op_BC1<false, false, Exit::WaitLoop>, Op_BC1<false, false, Exit::WaitLoop>, Op_BC1<false, false, Exit::WaitLoop>, Op_BC1<false, false, Exit::WaitLoop>}, 0, VEffect::kKeep},
				{{Op_BC0<true, true, Exit::WaitLoop>, Op_BC0<true, true, Exit::WaitLoop>, Op_BC0<true, true, Exit::WaitLoop>, Op_BC0<true, true, Exit::WaitLoop>}, 0, VEffect::kKeep},
				{{Op_BC0<true, false, Exit::WaitLoop>, Op_BC0<true, false, Exit::WaitLoop>, Op_BC0<true, false, Exit::WaitLoop>, Op_BC0<true, false, Exit::WaitLoop>}, 0, VEffect::kKeep},
				{{Op_BC0<false, true, Exit::WaitLoop>, Op_BC0<false, true, Exit::WaitLoop>, Op_BC0<false, true, Exit::WaitLoop>, Op_BC0<false, true, Exit::WaitLoop>}, 0, VEffect::kKeep},
				{{Op_BC0<false, false, Exit::WaitLoop>, Op_BC0<false, false, Exit::WaitLoop>, Op_BC0<false, false, Exit::WaitLoop>, Op_BC0<false, false, Exit::WaitLoop>}, 0, VEffect::kKeep},
				{{Op_AddSubS<false, false>, Op_AddSubS<false, false>, Op_AddSubS<false, false>, Op_AddSubS<false, false>}, 0, VEffect::kKeep},
				{{Op_MaddSubS<false, false>, Op_MaddSubS<false, false>, Op_MaddSubS<false, false>, Op_MaddSubS<false, false>}, 0, VEffect::kKeep},
				{{Op_AddSubS<false, true>, Op_AddSubS<false, true>, Op_AddSubS<false, true>, Op_AddSubS<false, true>}, 0, VEffect::kKeep},
				{{Op_MaddSubS<false, true>, Op_MaddSubS<false, true>, Op_MaddSubS<false, true>, Op_MaddSubS<false, true>}, 0, VEffect::kKeep},
				{{Op_MulS<false>, Op_MulS<false>, Op_MulS<false>, Op_MulS<false>}, 0, VEffect::kKeep},
				{{Op_MaxMinS<false>, Op_MaxMinS<false>, Op_MaxMinS<false>, Op_MaxMinS<false>}, 0, VEffect::kKeep},
				{{Op_AddSubS<true, false>, Op_AddSubS<true, false>, Op_AddSubS<true, false>, Op_AddSubS<true, false>}, 0, VEffect::kKeep},
				{{Op_MaddSubS<true, false>, Op_MaddSubS<true, false>, Op_MaddSubS<true, false>, Op_MaddSubS<true, false>}, 0, VEffect::kKeep},
				{{Op_AddSubS<true, true>, Op_AddSubS<true, true>, Op_AddSubS<true, true>, Op_AddSubS<true, true>}, 0, VEffect::kKeep},
				{{Op_MaddSubS<true, true>, Op_MaddSubS<true, true>, Op_MaddSubS<true, true>, Op_MaddSubS<true, true>}, 0, VEffect::kKeep},
				{{Op_MulS<true>, Op_MulS<true>, Op_MulS<true>, Op_MulS<true>}, 0, VEffect::kKeep},
				{{Op_MaxMinS<true>, Op_MaxMinS<true>, Op_MaxMinS<true>, Op_MaxMinS<true>}, 0, VEffect::kKeep},
				{{Op_ABS_S, Op_ABS_S, Op_ABS_S, Op_ABS_S}, 0, VEffect::kKeep},
				{{Op_NEG_S, Op_NEG_S, Op_NEG_S, Op_NEG_S}, 0, VEffect::kKeep},
				{{Op_CVT_W_S, Op_CVT_W_S, Op_CVT_W_S, Op_CVT_W_S}, 0, VEffect::kKeep},
				{{Op_MOV_S<>, Op_MOV_S<>, Op_MOV_S<>, Op_MOV_S<>}, 0, VEffect::kKeep},
				{{Op_CVT_S_W<>, Op_CVT_S_W<>, Op_CVT_S_W<>, Op_CVT_S_W<>}, 0, VEffect::kKeep},
				{{Op_CmpS<0>, Op_CmpS<0>, Op_CmpS<0>, Op_CmpS<0>}, 0, VEffect::kKeep},
				{{Op_CmpS<1>, Op_CmpS<1>, Op_CmpS<1>, Op_CmpS<1>}, 0, VEffect::kKeep},
				{{Op_CmpS<2>, Op_CmpS<2>, Op_CmpS<2>, Op_CmpS<2>}, 0, VEffect::kKeep},
				{{Op_CmpS<3>, Op_CmpS<3>, Op_CmpS<3>, Op_CmpS<3>}, 0, VEffect::kKeep},
				{{Op_Cop2Macro<>, Op_Cop2Macro<>, Op_Cop2Macro<>, Op_Cop2Macro<>}, 0, VEffect::kKeep},
				{{Op_QMTC2<>, Op_QMTC2<>, Op_QMTC2<>, Op_QMTC2<>}, 0, VEffect::kKeep},
				{{Op_CTC2Vi, Op_CTC2Vi, Op_CTC2Vi, Op_CTC2Vi}, 0, VEffect::kKeep},
				{{Op_NOP, Op_NOP, Op_NOP, Op_NOP}, 0, VEffect::kKeep},
				{{Op_Unaligned<u64, false>, Op_Unaligned<u64, false, 1>, Op_Unaligned<u64, false>, Op_Unaligned<u64, false, 1>}, 1, VEffect::kSet},
				{{Op_Unaligned<s32, false>, Op_Unaligned<s32, false, 1>, Op_Unaligned<s32, false>, Op_Unaligned<s32, false, 1>}, 1, VEffect::kSet},
				{{Op_Unaligned<u64, true>, Op_Unaligned<u64, true, 1>, Op_Unaligned<u64, true, 2>, Op_Unaligned<u64, true, 3>}, 3, VEffect::kKeep},
				{{Op_Unaligned<u32, true>, Op_Unaligned<u32, true, 1>, Op_Unaligned<u32, true, 2>, Op_Unaligned<u32, true, 3>}, 3, VEffect::kKeep},
				{{Op_MTC0_Simple<>, Op_MTC0_Simple<>, Op_MTC0_Simple<2>, Op_MTC0_Simple<2>}, 2, VEffect::kKeep},
				{{Op_MFSA<>, Op_MFSA<>, Op_MFSA<>, Op_MFSA<>}, 0, VEffect::kSet},
				{{Op_MTSA<>, Op_MTSA<1>, Op_MTSA<>, Op_MTSA<1>}, 1, VEffect::kKeep},
				{{Op_CFC1_31<>, Op_CFC1_31<>, Op_CFC1_31<>, Op_CFC1_31<>}, 0, VEffect::kSet},
				{{Op_CTC1_31<>, Op_CTC1_31<>, Op_CTC1_31<2>, Op_CTC1_31<2>}, 2, VEffect::kKeep},
			};
			static const std::unordered_map<EeTapeFn, const EeVForm*> map = [] {
				std::unordered_map<EeTapeFn, const EeVForm*> m;
				for (const EeVForm& f : forms)
					m[f.fn[0]] = &f;
				for (const auto& kind : kAllRunForms)
					for (const auto& runs : kind)
						for (const EeRunForm* f : runs)
							m[f->v.fn[0]] = &f->v;
				return m;
			}();
			const auto it = map.find(fn);
			return it != map.end() ? it->second : nullptr;
		}

		// While RAM is not one piece every access looks its page up.
		static EeTapeFn FarForm(EeTapeFn fn)
		{
			static constexpr EeTapeFn forms[][2] = {
				{Op_Load<u8, true, 0, true, true>, Op_Load<u8, true, 0, true, true, 0, nullptr, true>},
				{Op_Load<u8, true, 0, false, true>, Op_Load<u8, true, 0, false, true, 0, nullptr, true>},
				{Op_Load<u16, true, 1, true, true>, Op_Load<u16, true, 1, true, true, 0, nullptr, true>},
				{Op_Load<u16, true, 1, false, true>, Op_Load<u16, true, 1, false, true, 0, nullptr, true>},
				{Op_Load<u32, true, 3, true, true>, Op_Load<u32, true, 3, true, true, 0, nullptr, true>},
				{Op_Load<u32, true, 3, false, true>, Op_Load<u32, true, 3, false, true, 0, nullptr, true>},
				{Op_Load<u8, false, 0, true, true>, Op_Load<u8, false, 0, true, true, 0, nullptr, true>},
				{Op_Load<u8, false, 0, false, true>, Op_Load<u8, false, 0, false, true, 0, nullptr, true>},
				{Op_Load<u16, false, 1, true, true>, Op_Load<u16, false, 1, true, true, 0, nullptr, true>},
				{Op_Load<u16, false, 1, false, true>, Op_Load<u16, false, 1, false, true, 0, nullptr, true>},
				{Op_Load<u32, false, 3, true, false>, Op_Load<u32, false, 3, true, false, 0, nullptr, true>},
				{Op_Load<u32, false, 3, false, false>, Op_Load<u32, false, 3, false, false, 0, nullptr, true>},
				{Op_Load<u64, false, 7, true, false>, Op_Load<u64, false, 7, true, false, 0, nullptr, true>},
				{Op_Load<u64, false, 7, false, false>, Op_Load<u64, false, 7, false, false, 0, nullptr, true>},
				{Op_Store<u8, 0>, Op_Store<u8, 0, 0, nullptr, true>},
				{Op_Store<u16, 1>, Op_Store<u16, 1, 0, nullptr, true>},
				{Op_Store<u32, 3>, Op_Store<u32, 3, 0, nullptr, true>},
				{Op_Store<u64, 7>, Op_Store<u64, 7, 0, nullptr, true>},
				{Op_LQ<true>, Op_LQ<true, 0, nullptr, true>},
				{Op_LQ<false>, Op_LQ<false, 0, nullptr, true>},
				{Op_LWC1<>, Op_LWC1<0, nullptr, true>},
				{Op_SQ<>, Op_SQ<0, nullptr, true>},
				{Op_SWC1<>, Op_SWC1<0, nullptr, true>},
				{Op_SQ2<>, Op_SQ2<0, nullptr, true>},
				{Op_LQ2<>, Op_LQ2<0, nullptr, true>},
				{Op_SD2<>, Op_SD2<0, nullptr, true>},
				{Op_LD2<>, Op_LD2<0, nullptr, true>},
				{Op_SWC1_2<>, Op_SWC1_2<0, nullptr, true>},
				{Op_LWC1_2<>, Op_LWC1_2<0, nullptr, true>},
				{Op_LQC2<>, Op_LQC2<0, nullptr, true>},
				{Op_SQC2<>, Op_SQC2<0, nullptr, true>},
			};
			for (const auto& f : forms)
			{
				if (f[0] == fn)
					return f[1];
			}
			for (const auto& kind : kAllRunForms)
				for (const auto& runs : kind)
					for (const EeRunForm* f : runs)
						if (f->v.fn[0] == fn)
							return f->far;
			return fn;
		}

		// An op whose base register points past plain RAM as the block is built, to the scratchpad mostly, looks the
		// page up at once. Only a guess: both forms take any address.
		static void GuessFar(EeTapeOp* tape, u32 len, const u32* code)
		{
			std::array<u32, 32> val;
			for (u32 i = 0; i < 32; ++i)
				val[i] = cpuRegs.GPR.r[i].UL[0];
			u32 w = 0;
			for (EeTapeOp* op = tape; op != tape + len; ++op)
			{
				if (op->fn == Op_NOP) // also the registers of a run
					continue;
				for (; w < op->meta; ++w)
				{
					const u32 c = code[w], rs = (c >> 21) & 31, rt = (c >> 16) & 31;
					if ((c >> 26) == 0x0F) // LUI
						val[rt] = c << 16;
					else if ((c >> 26) == 0x09) // ADDIU
						val[rt] = val[rs] + static_cast<s16>(c);
					else if ((c >> 26) == 0 && ((c & 0x3F) == 0x21 || (c & 0x3F) == 0x2D)) // ADDU, DADDU
						val[(c >> 11) & 31] = val[rs] + val[rt];
				}
				if (((val[(code[w] >> 21) & 31] + static_cast<s16>(code[w])) & kNotRam) != 0)
					op->fn = FarForm(op->fn);
			}
		}

		// in_v: the doubled number of the GPR v holds, 0 for none.
		static u32 PassValues(EeTapeOp* tape, u32 len, const u32* code, u32 in_v = 0)
		{
			for (u32 i = 0; i < len; ++i)
			{
				EeTapeOp& op = tape[i];
				const EeVForm* const f = VForm(op.fn);
				if (!f)
				{
					if ((code[op.meta] >> 25) != 0x25u) // a VU0 op writes no GPR
						in_v = 0;
					continue;
				}
				if (in_v != 0)
					op.fn = f->fn[((op.rs == in_v ? 1u : 0u) | (op.rt == in_v ? 2u : 0u)) & f->reads];
				if (f->effect == VEffect::kSet)
					in_v = op.rd;
				else if (f->effect == VEffect::kSet31)
					in_v = G(31);
				else if (f->effect == VEffect::kLose)
					in_v = 0;
			}
			return in_v;
		}

		struct EeChainNode
		{
			std::unordered_map<EeTapeFn, u32> next;
			EeTapeFn joined = nullptr;
		};
		static std::vector<EeChainNode> s_chain_nodes(1);
		static u32 ChainNode(u32 n, EeTapeFn fn)
		{
			const auto [it, fresh] = s_chain_nodes[n].next.try_emplace(fn, static_cast<u32>(s_chain_nodes.size()));
			const u32 id = it->second;
			if (fresh)
				s_chain_nodes.emplace_back();
			return id;
		}
		static void AddChain(EeTapeFn joined, std::initializer_list<EeTapeFn> fns)
		{
			u32 n = 0;
			for (EeTapeFn fn : fns)
				n = ChainNode(n, fn);
			s_chain_nodes[n].joined = joined;
		}
		static void FillChains();
		static void JoinChains(EeTapeOp* tape, u32 len)
		{
			if (s_chain_nodes.size() == 1)
				FillChains();
			std::vector<u16> cost(len + 1u);
			std::vector<u8> size(len + 1u);
			std::vector<EeTapeFn> best(len + 1u);
			cost[len] = 0;
			for (u32 i = len; i-- > 0;)
			{
				cost[i] = 1 + cost[i + 1];
				size[i] = 1;
				best[i] = tape[i].fn;
				u32 n = 0;
				for (u32 j = i; j < len; ++j)
				{
					const auto it = s_chain_nodes[n].next.find(tape[j].fn);
					if (it == s_chain_nodes[n].next.end())
						break;
					n = it->second;
					if (s_chain_nodes[n].joined && 1 + cost[j + 1] < cost[i])
					{
						cost[i] = 1 + cost[j + 1];
						size[i] = j + 1 - i;
						best[i] = s_chain_nodes[n].joined;
					}
				}
			}
			for (u32 i = 0; i < len; i += size[i])
				tape[i].fn = best[i];
		}
#if VU_NEON_INTERP
#include "no-jit-chains.inl"
#else
		static void FillChains() {}
#endif

		// After kSpinMissLimit failed checks in a row the block gets the plain exit back until it is rebuilt.
		static void MissSpin(EEBlockHeader* blk)
		{
			if (++blk->spin_misses < kSpinMissLimit)
				return;
			EeTapeOp* op = &g_ee_pool_tape[blk->pool_offset];
			while (op->fn != Op_Term_BranchExit<Exit::Spin>)
				++op;
			op->fn = Op_Term_BranchExit<Exit::Plain>;
		}

		// Runs one lap from tar on the registers as they are, with the block words and charges the tape would use,
		// and puts the registers back. Returns the lap's cycles if it ends at tar in the state it started from.
		static u64 SpinLapCycles(EeExecCtx* ctx, EEBlockHeader* blk, GPR_reg* gpr,
			const vtlb_private::VTLBVirtual* vmap, u32 tar)
		{
			GPR_reg start[32];
			std::memcpy(start, gpr, sizeof(start));
			const u32 saved_code = cpuRegs.code;
			const u32 rem = *ctx->cpuBlockCycles;
			u32 lap_rem = rem;
			u64 lap_cycles = 0;
			u32 last_tar = tar;
			bool closed = false;
			bool goes_on = false;
			u32 pc = tar;
			EEBlockHeader* link = blk->taken_link;
			for (u32 n = 0; n < kSpinMaxBlocks && !closed; ++n)
			{
				EEBlockHeader* const b = goes_on ? (IsChainable(link, pc, ctx) ? link : nullptr) : SpinNextBlock(link, pc, ctx);
				if (!b || (b->flags & BLOCK_FLAG_PURE) == 0)
					break;
				goes_on = b->goes_on;
				const bool ends_branch = (b->flags & BLOCK_FLAG_ENDS_WITH_BRANCH) != 0;
				const u32 body = b->instruction_count - (ends_branch ? 1u : 0u);
				bool ran = true;
				for (const u8* w = &s_spin_words[b->pool_offset]; ran && *w < body; ++w)
					ran = SpinRunWord(b, *w, gpr, vmap, ctx);
				if (!ran)
					break;
				bool taken = false;
				u32 to = b->taken_pc;
				if (ends_branch)
				{
					const u32 code = g_ee_pool_code[b->pool_offset + body];
					taken = SpinBranchTaken(code, gpr);
					if ((code >> 26) == 0)
					{
						to = gpr[(code >> 21) & 0x1Fu].UL[0];
						if ((code & 0x3Fu) == 0x09 && ((code >> 11) & 0x1Fu) != 0)
							gpr[(code >> 11) & 0x1Fu].UD[0] = static_cast<u32>(b->start_pc + ((body + 2u) << 2));
					}
					const bool likely = (b->flags & BLOCK_FLAG_IS_LIKELY_BRANCH) != 0;
					if ((taken || !likely) && !SpinRunWord(b, b->instruction_count, gpr, vmap, ctx))
						break;
				}
				// The same target twice in a row sends a WaitLoop exit to intCheckWaitLoop.
				if (taken && (b->flags & BLOCK_FLAG_MAY_WAITLOOP) != 0 && to == last_tar)
					break;
				if (taken)
				{
					last_tar = to;
					u32 bc = lap_rem + EEBlockHeader::Eighths(b->taken_cost);
					lap_cycles += ScaleBlockCycles(bc, CostRate());
					lap_rem = bc;
					pc = to;
					link = b->taken_link;
				}
				else if (ends_branch)
				{
					u32 bc = lap_rem + EEBlockHeader::Eighths(b->not_taken_cost);
					lap_cycles += ScaleBlockCycles(bc, CostRate());
					lap_rem = bc;
					pc = b->fallthrough_pc;
					link = b->fallthrough_link;
				}
				else
				{
					lap_rem += EEBlockHeader::Eighths(b->goes_on ? b->taken_cost : b->not_taken_cost);
					pc = b->fallthrough_pc;
					link = b->fallthrough_link;
				}
				closed = (pc == tar);
			}
			const bool fixed = closed && lap_cycles != 0 && lap_rem == rem && std::memcmp(start, gpr, sizeof(start)) == 0;
			std::memcpy(gpr, start, sizeof(start));
			cpuRegs.code = saved_code;
			return fixed ? lap_cycles : 0;
		}

		static u64 CountdownLapCycles(const EeExecCtx* ctx, const EEBlockHeader* blk)
		{
			u32 raw = *ctx->cpuBlockCycles + EEBlockHeader::Eighths(blk->taken_cost);
			const u32 cycles = ScaleBlockCycles(raw, CostRate());
			return raw == *ctx->cpuBlockCycles ? cycles : 0;
		}

		// Every lap of a countdown costs the same whole number of cycles and takes one off the counter. Returns how
		// many more laps branch back, and takes `most` of them at most.
		static u64 TakeCountdownLaps(const EEBlockHeader* blk, GPR_reg* gpr, u64 most)
		{
			const u32 slot = blk->pool_offset + blk->instruction_count;
			GPR_reg& counter = gpr[(g_ee_pool_code[slot - 1u] >> 21) & 0x1Fu];
			// The branch reads the counter after a step in the body, before a step in the delay slot.
			const u64 left = counter.UL[0] - (g_ee_pool_code[slot] == 0 ? 1u : 0u);
			const u64 laps = std::min(left, most);
			counter.SD[0] = static_cast<s32>(counter.UL[0] - static_cast<u32>(laps));
			return laps;
		}

		[[gnu::cold, gnu::noinline]] static void SkipSpinLaps(
			EeExecCtx* ctx, EEBlockHeader* blk, GPR_reg* gpr, const vtlb_private::VTLBVirtual* vmap, u32 tar)
		{
			const bool countdown = (blk->flags & BLOCK_FLAG_COUNTDOWN) != 0;
			// Another IOP thread mode lets the IOP write EE memory while the lap runs.
			u64 lap_cycles = (IopThread::GetMode() != IopThreadMode::Off) ? 0 :
								   countdown ? CountdownLapCycles(ctx, blk) :
											   SpinLapCycles(ctx, blk, gpr, vmap, tar);
#ifdef PCSX2_RECOMPILER_TESTS
			if (R5900::Issue::g_testExtraPer1024 != 0)
				lap_cycles = 0;
#endif
			if (lap_cycles == 0)
			{
				MissSpin(blk);
				return;
			}
			blk->spin_misses = 0;
			u64 laps = (cpuRegs.nextEventCycle - cpuRegs.cycle - 1u) / lap_cycles;
			if (countdown)
				laps = TakeCountdownLaps(blk, gpr, laps);
			cpuRegs.cycle += laps * lap_cycles;
#ifdef PCSX2_RECOMPILER_TESTS
			s_spin_skips += (laps != 0) ? 1u : 0u;
#endif
		}

		EE_TAPE_COLD static EE_RET_TYPE Slow_SpinBackEdge(EE_ARGS)
		{
			const u32 tar = static_cast<u32>(br);
			*ctx->cpuBlockCycles = static_cast<u32>(rem);
			SetClock(late);
			SkipSpinLaps(ctx, blk, gpr, vtlb_private::vtlbdata.vmap, tar);
			late = LateBy();
			EE_CHAIN_TO(blk->taken_link);
		}

		// Pre-decode one non-branch body or cached delay-slot instruction.
		static bool DecodeBodyOp(EeTapeOp& out, u32 code, u8 meta)
		{
			out = {};
			out.meta = meta;
			const u32 opcode = code >> 26;
			const u8 rs = static_cast<u8>((code >> 21) & 0x1Fu);
			const u8 rt = static_cast<u8>((code >> 16) & 0x1Fu);
			const u8 rd = static_cast<u8>((code >> 11) & 0x1Fu);
			const u8 sa = static_cast<u8>((code >> 6) & 0x1Fu);
			const u32 sext16 = static_cast<u32>(static_cast<s32>(static_cast<s16>(code)));

			switch (opcode)
			{
				case 0x00: // SPECIAL
				{
					const u32 funct = code & 0x3Fu;
					switch (funct)
					{
						case 0x00: out.fn = rd ? Op_SLL<> : Op_NOP; out.rd = G(rd); out.rs = G(rt); out.rt = sa; return true;
						case 0x02: out.fn = rd ? Op_SRL<> : Op_NOP; out.rd = G(rd); out.rs = G(rt); out.rt = sa; return true;
						case 0x03: out.fn = rd ? Op_SRA<> : Op_NOP; out.rd = G(rd); out.rs = G(rt); out.rt = sa; return true;
						case 0x04: out.fn = rd ? Op_SLLV : Op_NOP; out.rd = G(rd); out.rs = G(rs); out.rt = G(rt); return true;
						case 0x06: out.fn = rd ? Op_SRLV : Op_NOP; out.rd = G(rd); out.rs = G(rs); out.rt = G(rt); return true;
						case 0x07: out.fn = rd ? Op_SRAV : Op_NOP; out.rd = G(rd); out.rs = G(rs); out.rt = G(rt); return true;
						case 0x0A: out.fn = rd ? Op_MOVZ<> : Op_NOP; out.rd = G(rd); out.rs = G(rs); out.rt = G(rt); return true;
						case 0x0B: out.fn = rd ? Op_MOVN<> : Op_NOP; out.rd = G(rd); out.rs = G(rs); out.rt = G(rt); return true;
						case 0x0F: out.fn = Op_NOP; return true; // SYNC
						case 0x10: out.fn = rd ? Op_MFHiLo<true, 0> : Op_NOP; out.rd = G(rd); return true;
						case 0x11: out.fn = Op_MTHiLo<true, 0>; out.rs = G(rs); return true;
						case 0x12: out.fn = rd ? Op_MFHiLo<false, 0> : Op_NOP; out.rd = G(rd); return true;
						case 0x13: out.fn = Op_MTHiLo<false, 0>; out.rs = G(rs); return true;
						case 0x18: out.fn = rd ? Op_Mult<false, 0, true> : Op_Mult<false, 0, false>; out.rd = G(rd); out.rs = G(rs); out.rt = G(rt); return true;
						case 0x19: out.fn = rd ? Op_Mult<true, 0, true> : Op_Mult<true, 0, false>; out.rd = G(rd); out.rs = G(rs); out.rt = G(rt); return true;
						case 0x1A: out.fn = Op_Div<false, 0>; out.rs = G(rs); out.rt = G(rt); return true;
						case 0x1B: out.fn = Op_Div<true, 0>; out.rs = G(rs); out.rt = G(rt); return true;
						case 0x14: out.fn = rd ? Op_DSLLV : Op_NOP; out.rd = G(rd); out.rs = G(rs); out.rt = G(rt); return true;
						case 0x16: out.fn = rd ? Op_DSRLV : Op_NOP; out.rd = G(rd); out.rs = G(rs); out.rt = G(rt); return true;
						case 0x17: out.fn = rd ? Op_DSRAV : Op_NOP; out.rd = G(rd); out.rs = G(rs); out.rt = G(rt); return true;
						// Into $zero they can still overflow, so that stays generic.
						case 0x20:
						case 0x22:
							if (!rd)
								break;
							out.fn = funct == 0x20 ? Op_AddTrap<false, false> : Op_AddTrap<false, true>;
							out.rd = G(rd);
							out.rs = G(rs);
							out.rt = G(rt);
							return true;
						case 0x21: out.fn = rd ? Op_ADDU<> : Op_NOP; out.rd = G(rd); out.rs = G(rs); out.rt = G(rt); return true;
						case 0x23: out.fn = rd ? Op_SUBU<> : Op_NOP; out.rd = G(rd); out.rs = G(rs); out.rt = G(rt); return true;
						case 0x24: out.fn = rd ? Op_AND<> : Op_NOP; out.rd = G(rd); out.rs = G(rs); out.rt = G(rt); return true;
						case 0x25: out.fn = rd ? Op_OR<> : Op_NOP; out.rd = G(rd); out.rs = G(rs); out.rt = G(rt); return true;
						case 0x26: out.fn = rd ? Op_XOR<> : Op_NOP; out.rd = G(rd); out.rs = G(rs); out.rt = G(rt); return true;
						case 0x27: out.fn = rd ? Op_NOR<> : Op_NOP; out.rd = G(rd); out.rs = G(rs); out.rt = G(rt); return true;
						case 0x2A: out.fn = rd ? Op_SLT<> : Op_NOP; out.rd = G(rd); out.rs = G(rs); out.rt = G(rt); return true;
						case 0x2B: out.fn = rd ? Op_SLTU<> : Op_NOP; out.rd = G(rd); out.rs = G(rs); out.rt = G(rt); return true;
						case 0x28: out.fn = rd ? Op_MFSA<> : Op_NOP; out.rd = G(rd); return true;
						case 0x29: out.fn = Op_MTSA<>; out.rs = G(rs); return true;
						case 0x2D: out.fn = rd ? Op_DADDU<> : Op_NOP; out.rd = G(rd); out.rs = G(rs); out.rt = G(rt); return true;
						case 0x2F: out.fn = rd ? Op_DSUBU<> : Op_NOP; out.rd = G(rd); out.rs = G(rs); out.rt = G(rt); return true;
						case 0x38: out.fn = rd ? Op_DSLL<> : Op_NOP; out.rd = G(rd); out.rs = G(rt); out.rt = sa; return true;
						case 0x3A: out.fn = rd ? Op_DSRL<> : Op_NOP; out.rd = G(rd); out.rs = G(rt); out.rt = sa; return true;
						case 0x3B: out.fn = rd ? Op_DSRA<> : Op_NOP; out.rd = G(rd); out.rs = G(rt); out.rt = sa; return true;
						case 0x3C: out.fn = rd ? Op_DSLL<> : Op_NOP; out.rd = G(rd); out.rs = G(rt); out.rt = sa + 32; return true;
						case 0x3E: out.fn = rd ? Op_DSRL<> : Op_NOP; out.rd = G(rd); out.rs = G(rt); out.rt = sa + 32; return true;
						case 0x3F: out.fn = rd ? Op_DSRA<> : Op_NOP; out.rd = G(rd); out.rs = G(rt); out.rt = sa + 32; return true;
						default: break;
					}
					break;
				}
				case 0x08:
					if (!rt)
						break;
					out.fn = Op_AddTrap<true, false>;
					out.rd = G(rt);
					out.rs = G(rs);
					out.imm = sext16;
					return true;
				case 0x09: out.fn = rt ? Op_ADDIU<> : Op_NOP; out.rd = G(rt); out.rs = G(rs); out.imm = sext16; return true;
				case 0x0A: out.fn = rt ? Op_SLTI<> : Op_NOP; out.rd = G(rt); out.rs = G(rs); out.imm = sext16; return true;
				case 0x0B: out.fn = rt ? Op_SLTIU<> : Op_NOP; out.rd = G(rt); out.rs = G(rs); out.imm = sext16; return true;
				case 0x0C: out.fn = rt ? Op_ANDI<> : Op_NOP; out.rd = G(rt); out.rs = G(rs); out.imm = code & 0xFFFFu; return true;
				case 0x0D: out.fn = rt ? Op_ORI<> : Op_NOP; out.rd = G(rt); out.rs = G(rs); out.imm = code & 0xFFFFu; return true;
				case 0x0E: out.fn = rt ? Op_XORI<> : Op_NOP; out.rd = G(rt); out.rs = G(rs); out.imm = code & 0xFFFFu; return true;
				case 0x0F: out.fn = rt ? Op_LUI<> : Op_NOP; out.rd = G(rt); out.imm = code << 16; return true;
				case 0x10: // COP0
				{
					if (rs == 0 && (code & 0x7FFu) == 0)
					{
						if (rd == 12)
						{
							out.fn = rt ? Op_MFC0_Status : Op_NOP;
							out.rd = G(rt);
							return true;
						}
						if (rd != 9 && rd != 24 && rd != 25)
						{
							out.fn = rt ? Op_MFC0_Simple : Op_NOP;
							out.rd = G(rt);
							out.rs = rd;
							return true;
						}
					}
					// The clock, Status, Config, breakpoint and counter registers have side effects.
					if (rs == 4 && rd != 9 && rd != 12 && rd != 16 && rd != 24 && rd != 25)
					{
						out.fn = Op_MTC0_Simple<>;
						out.rd = rd;
						out.rt = G(rt);
						return true;
					}
					namespace Cop0 = R5900::Interpreter::OpcodeImpl::COP0;
					out.imm = code;
					if (rs == 0)
						out.fn = Op_Call<Cop0::MFC0>;
					else if (rs == 4 && rd == 12)
						out.fn = Op_CallEvent<Cop0::MTC0>;
					else if (rs == 4 && rd != 16)
						out.fn = Op_Call<Cop0::MTC0>;
					else if (code == 0x42000038u)
						out.fn = Op_CallEvent<Cop0::EI>;
					else if (code == 0x42000039u)
						out.fn = Op_Call<Cop0::DI>;
					else if (code == 0x42000018u)
						out.fn = Op_ERET;
					else
						break;
					return true;
				}
				case 0x11: // COP1
				{
					if ((rs == 2 && rd >= 16) || (rs == 6 && rd == 31))
					{
						out.fn = rs == 6 ? Op_CTC1_31<> : rt ? Op_CFC1_31<> : Op_NOP;
						out.rd = G(rt);
						out.rt = G(rt);
						return true;
					}
					if (g_eeFprSlotsRelocated)
						break;
					if (rs == 0)
					{
						out.fn = rt ? Op_MFC1<> : Op_NOP;
						out.rd = G(rt);
						out.rs = F(rd);
						return true;
					}
					if (rs == 4)
					{
						out.fn = Op_MTC1<>;
						out.rd = F(rd);
						out.rt = G(rt);
						return true;
					}
					EeTapeFn fn = nullptr;
					if (rs == 0x10) // .S
					{
						switch (code & 0x3Fu)
						{
							case 0x00: fn = Op_AddSubS<false, false>; break;
							case 0x01: fn = Op_AddSubS<true, false>; break;
							case 0x02: fn = Op_MulS<false>; break;
							case 0x03: fn = Op_Call<R5900::Interpreter::OpcodeImpl::COP1::DIV_S>; out.imm = code; break;
							case 0x04: fn = Op_Call<R5900::Interpreter::OpcodeImpl::COP1::SQRT_S>; out.imm = code; break;
							case 0x05: fn = Op_ABS_S; break;
							case 0x16: fn = Op_Call<R5900::Interpreter::OpcodeImpl::COP1::RSQRT_S>; out.imm = code; break;
							case 0x06: fn = Op_MOV_S<>; break;
							case 0x07: fn = Op_NEG_S; break;
							case 0x18: fn = Op_AddSubS<false, true>; break;
							case 0x19: fn = Op_AddSubS<true, true>; break;
							case 0x1A: fn = Op_MulS<true>; break;
							case 0x1C: fn = Op_MaddSubS<false, false>; break;
							case 0x1D: fn = Op_MaddSubS<true, false>; break;
							case 0x1E: fn = Op_MaddSubS<false, true>; break;
							case 0x1F: fn = Op_MaddSubS<true, true>; break;
							case 0x24: fn = Op_CVT_W_S; break;
							case 0x28: fn = Op_MaxMinS<true>; break;
							case 0x29: fn = Op_MaxMinS<false>; break;
							case 0x30: fn = Op_CmpS<0>; break;
							case 0x32: fn = Op_CmpS<1>; break;
							case 0x34: fn = Op_CmpS<2>; break;
							case 0x36: fn = Op_CmpS<3>; break;
							default: break;
						}
					}
					else if (rs == 0x14 && (code & 0x3Fu) == 0x20) // CVT.S.W
					{
						fn = Op_CVT_S_W<>;
					}
					if (fn)
					{
						out.fn = fn;
						out.rd = F(sa);
						out.rs = F(rd);
						out.rt = F(rt);
#ifdef PCSX2_RECOMPILER_TESTS
						++s_tape_fpu_ops;
#endif
						return true;
					}
					break;
				}
				case 0x12: // COP2 macro ops; VCALLMS and VCALLMSR start VU0, so they stay generic
				{
					const u32 funct = code & 0x3Fu;
					if (rs < 0x10)
					{
						if (rs == 0x01u)
							out.fn = Op_QMFC2<>;
						else if (rs == 0x02u)
							out.fn = rd < REG_STATUS_FLAG ? Op_CFC2<true> : Op_CFC2<false>;
						else if (rs == 0x05u)
							out.fn = Op_QMTC2<>;
						else if (rs == 0x06u && rd < REG_STATUS_FLAG)
							out.fn = Op_CTC2Vi;
						else
							break;
						out.rd = rd;
						out.rt = G(rt);
#ifdef PCSX2_RECOMPILER_TESTS
						++s_tape_cop2_transfer_ops;
#endif
						return true;
					}
					if (funct == 0x38u || funct == 0x39u)
						break;
					out.imm = code;
#ifdef PCSX2_RECOMPILER_TESTS
					++s_tape_cop2_ops;
#endif
					const bool special2 = funct >= 0x3Cu;
					out.fn = Op_Cop2Macro<>;
					out.rs = special2;
					out.rd = static_cast<u8>(special2 ? ((code & 3u) | ((code >> 4) & 0x7Cu)) : funct);
					return true;
				}
				case 0x19: out.fn = rt ? Op_DADDIU<> : Op_NOP; out.rd = G(rt); out.rs = G(rs); out.imm = sext16; return true;
				case 0x1C: // MMI
				{
					const u32 funct = code & 0x3Fu;
					EeTapeFn fn = nullptr;
					u8 m_rs = G(rs);
					u8 m_rt = G(rt);
					bool elide_zero = true;
					switch (funct)
					{
						case 0x04: fn = Op_PLZCW; break;
						case 0x10: fn = Op_MFHiLo<true, 1>; break;
						case 0x11: fn = Op_MTHiLo<true, 1>; elide_zero = false; break;
						case 0x12: fn = Op_MFHiLo<false, 1>; break;
						case 0x13: fn = Op_MTHiLo<false, 1>; elide_zero = false; break;
						case 0x18: fn = rd ? Op_Mult<false, 1, true> : Op_Mult<false, 1, false>; elide_zero = false; break;
						case 0x19: fn = rd ? Op_Mult<true, 1, true> : Op_Mult<true, 1, false>; elide_zero = false; break;
						case 0x1A: fn = Op_Div<false, 1>; elide_zero = false; break;
						case 0x1B: fn = Op_Div<true, 1>; elide_zero = false; break;
#if defined(__aarch64__) || defined(_M_ARM64)
						case 0x08: // MMI0
							switch (sa)
							{
								case 0x00: fn = Op_PADDW; break;
								case 0x01: fn = Op_PSUBW; break;
								case 0x02: fn = Op_PCGTW; break;
								case 0x03: fn = Op_PMAXW; break;
								case 0x04: fn = Op_PADDH; break;
								case 0x05: fn = Op_PSUBH; break;
								case 0x06: fn = Op_PCGTH; break;
								case 0x07: fn = Op_PMAXH; break;
								case 0x08: fn = Op_PADDB; break;
								case 0x09: fn = Op_PSUBB; break;
								case 0x0A: fn = Op_PCGTB; break;
								case 0x10: fn = Op_PADDSW; break;
								case 0x11: fn = Op_PSUBSW; break;
								case 0x12: fn = Op_PEXTLW; break;
								case 0x13: fn = Op_PPACW; break;
								case 0x14: fn = Op_PADDSH; break;
								case 0x15: fn = Op_PSUBSH; break;
								case 0x16: fn = Op_PEXTLH; break;
								case 0x17: fn = Op_PPACH; break;
								case 0x18: fn = Op_PADDSB; break;
								case 0x19: fn = Op_PSUBSB; break;
								case 0x1A: fn = Op_PEXTLB; break;
								case 0x1B: fn = Op_PPACB; break;
								case 0x1E: fn = Op_PEXT5; break;
								case 0x1F: fn = Op_PPAC5; break;
								default: break;
							}
							break;
						case 0x09: // MMI2
							switch (sa)
							{
								case 0x02: fn = Op_PSLLVW; break;
								case 0x03: fn = Op_PSRLVW; break;
								case 0x08: fn = Op_PMFHI; break;
								case 0x09: fn = Op_PMFLO; break;
								case 0x0A: fn = Op_PINTH; break;
								case 0x0E: fn = Op_PCPYLD; break;
								case 0x10: fn = rd ? Op_PMADDH_Sub<true, false> : Op_PMADDH_Sub<false, false>; elide_zero = false; break;
								case 0x11: fn = rd ? Op_PHMADH_Sub<true, false> : Op_PHMADH_Sub<false, false>; elide_zero = false; break;
								case 0x12: fn = Op_PAND; break;
								case 0x13: fn = Op_PXOR; break;
								case 0x14: fn = rd ? Op_PMADDH_Sub<true, true> : Op_PMADDH_Sub<false, true>; elide_zero = false; break;
								case 0x15: fn = rd ? Op_PHMADH_Sub<true, true> : Op_PHMADH_Sub<false, true>; elide_zero = false; break;
								case 0x1A: fn = Op_PEXEH; break;
								case 0x1B: fn = Op_PREVH; break;
								case 0x1C: fn = rd ? Op_PMULTH<true> : Op_PMULTH<false>; elide_zero = false; break;
								case 0x1E: fn = Op_PEXEW; break;
								case 0x1F: fn = Op_PROT3W; break;
								default: break;
							}
							break;
						case 0x28: // MMI1
							switch (sa)
							{
								case 0x01: fn = Op_PABSW; break;
								case 0x02: fn = Op_PCEQW; break;
								case 0x03: fn = Op_PMINW; break;
								case 0x04: fn = Op_PADSBH; break;
								case 0x05: fn = Op_PABSH; break;
								case 0x06: fn = Op_PCEQH; break;
								case 0x07: fn = Op_PMINH; break;
								case 0x0A: fn = Op_PCEQB; break;
								case 0x10: fn = Op_PADDUW; break;
								case 0x11: fn = Op_PSUBUW; break;
								case 0x12: fn = Op_PEXTUW; break;
								case 0x14: fn = Op_PADDUH; break;
								case 0x15: fn = Op_PSUBUH; break;
								case 0x16: fn = Op_PEXTUH; break;
								case 0x18: fn = Op_PADDUB; break;
								case 0x19: fn = Op_PSUBUB; break;
								case 0x1A: fn = Op_PEXTUB; break;
								default: break;
							}
							break;
						case 0x29: // MMI3
							switch (sa)
							{
								case 0x03: fn = Op_PSRAVW; break;
								case 0x08: fn = Op_PMTHI; elide_zero = false; break;
								case 0x09: fn = Op_PMTLO; elide_zero = false; break;
								case 0x0A: fn = Op_PINTEH; break;
								case 0x0E: fn = Op_PCPYUD; break;
								case 0x12: fn = Op_POR; break;
								case 0x13: fn = Op_PNOR; break;
								case 0x1A: fn = Op_PEXCH; break;
								case 0x1B: fn = Op_PCPYH; break;
								case 0x1E: fn = Op_PEXCW; break;
								default: break;
							}
							break;
						case 0x34: fn = Op_PSLLH; m_rs = G(rt); m_rt = sa & 0xFu; break;
						case 0x36: fn = Op_PSRLH; m_rs = G(rt); m_rt = sa & 0xFu; break;
						case 0x37: fn = Op_PSRAH; m_rs = G(rt); m_rt = sa & 0xFu; break;
						case 0x3C: fn = Op_PSLLW; m_rs = G(rt); m_rt = sa; break;
						case 0x3E: fn = Op_PSRLW; m_rs = G(rt); m_rt = sa; break;
						case 0x3F: fn = Op_PSRAW; m_rs = G(rt); m_rt = sa; break;
#endif
						default: break;
					}
					if (fn)
					{
						out.fn = (elide_zero && rd == 0) ? Op_NOP : fn;
						out.rd = G(rd);
						out.rs = m_rs;
						out.rt = m_rt;
#ifdef PCSX2_RECOMPILER_TESTS
						++s_tape_mmi_ops;
#endif
						return true;
					}
					break;
				}
				case 0x1E: out.fn = rt ? Op_LQ<true> : Op_LQ<false>; out.rd = G(rt); out.rs = G(rs); out.imm = sext16; return true;
				case 0x1F: out.fn = Op_SQ<>; out.rs = G(rs); out.rt = G(rt); out.imm = sext16; return true;
				case 0x20: out.fn = rt ? Op_Load<u8, true, 0, true, true> : Op_Load<u8, true, 0, false, true>; out.rd = G(rt); out.rs = G(rs); out.imm = sext16; return true;
				case 0x21: out.fn = rt ? Op_Load<u16, true, 1, true, true> : Op_Load<u16, true, 1, false, true>; out.rd = G(rt); out.rs = G(rs); out.imm = sext16; return true;
				case 0x23: out.fn = rt ? Op_Load<u32, true, 3, true, true> : Op_Load<u32, true, 3, false, true>; out.rd = G(rt); out.rs = G(rs); out.imm = sext16; return true;
				case 0x24: out.fn = rt ? Op_Load<u8, false, 0, true, true> : Op_Load<u8, false, 0, false, true>; out.rd = G(rt); out.rs = G(rs); out.imm = sext16; return true;
				case 0x25: out.fn = rt ? Op_Load<u16, false, 1, true, true> : Op_Load<u16, false, 1, false, true>; out.rd = G(rt); out.rs = G(rs); out.imm = sext16; return true;
				case 0x27: out.fn = rt ? Op_Load<u32, false, 3, true, false> : Op_Load<u32, false, 3, false, false>; out.rd = G(rt); out.rs = G(rs); out.imm = sext16; return true;
				case 0x28: out.fn = Op_Store<u8, 0>; out.rs = G(rs); out.rt = G(rt); out.imm = sext16; return true;
				case 0x29: out.fn = Op_Store<u16, 1>; out.rs = G(rs); out.rt = G(rt); out.imm = sext16; return true;
				case 0x2B: out.fn = Op_Store<u32, 3>; out.rs = G(rs); out.rt = G(rt); out.imm = sext16; return true;
				case 0x31: if (g_eeFprSlotsRelocated) break; out.fn = Op_LWC1<>; out.rd = F(rt); out.rs = G(rs); out.imm = sext16; return true;
				case 0x2F: out.fn = Op_Call<R5900::Interpreter::OpcodeImpl::CACHE>; out.imm = code; return true;
				case 0x33: out.fn = Op_NOP; return true; // PREF
				case 0x36:
				case 0x3E:
					out.fn = opcode == 0x36 ? Op_LQC2<> : Op_SQC2<>;
					out.rt = rt;
					out.rs = G(rs);
					out.imm = sext16;
#ifdef PCSX2_RECOMPILER_TESTS
					++s_tape_cop2_transfer_ops;
#endif
					return true;
				case 0x37: out.fn = rt ? Op_Load<u64, false, 7, true, false> : Op_Load<u64, false, 7, false, false>; out.rd = G(rt); out.rs = G(rs); out.imm = sext16; return true;
				case 0x39: if (g_eeFprSlotsRelocated) break; out.fn = Op_SWC1<>; out.rs = G(rs); out.rt = F(rt); out.imm = sext16; return true;
				case 0x3F: out.fn = Op_Store<u64, 7>; out.rs = G(rs); out.rt = G(rt); out.imm = sext16; return true;
				default: break;
			}

			out.fn = Op_Generic;
			return false;
		}

		// Runs of two or more, but three or more upwards where a pair op covers two. The offsets go up or down.
		// A load into the base ends the run; a load into $zero or into the same register again is left out of it.
		// Fills two slots of the tape.
		static u32 TryTransferRun(EeTapeOp* out, const u32* code, u32 i, u32 end)
		{
			const u32 first = code[i];
			Run kind;
			bool store;
			switch (first >> 26)
			{
				case 0x23u: kind = Run::Word; store = false; break;
				case 0x2Bu: kind = Run::Word; store = true; break;
				case 0x37u: kind = Run::Dword; store = false; break;
				case 0x3Fu: kind = Run::Dword; store = true; break;
				case 0x1Eu: kind = Run::Quad; store = false; break;
				case 0x1Fu: kind = Run::Quad; store = true; break;
				case 0x31u: kind = Run::FprWord; store = false; break;
				case 0x39u: kind = Run::FprWord; store = true; break;
				case 0x36u: kind = Run::VfQuad; store = false; break;
				case 0x3Eu: kind = Run::VfQuad; store = true; break;
				default: return 0;
			}
			if (i + 1u >= end)
				return 0;
			const bool gprs = kind < Run::FprWord;
			const u32 base = (first >> 21) & 0x1Fu;
			const s32 imm = static_cast<s16>(first);
			const bool down = static_cast<s16>(code[i + 1u]) < imm;
			const s32 step = static_cast<s32>(RunSize(kind)) * (down ? -1 : 1);
			u8 regs[8]{};
			u32 loaded = kind == Run::FprWord ? 0u : 1u;
			u32 len = 0;
			while (i + len < end && len < std::size(regs))
			{
				const u32 w = code[i + len];
				const u32 rt = (w >> 16) & 0x1Fu;
				if ((w >> 21) != (first >> 21) || static_cast<s16>(w) != imm + static_cast<s32>(len) * step || (!store && (loaded >> rt & 1u) != 0))
					break;
				loaded |= 1u << rt;
				regs[len++] = gprs ? G(rt) : kind == Run::FprWord ? F(rt) : static_cast<u8>(rt);
				if (!store && gprs && rt == base)
					break;
			}
			if (len < ((down || kind == Run::Word || kind == Run::VfQuad) ? 2u : 3u))
				return 0;
			if (down)
				std::reverse(regs, regs + len);
			const u32 lowest = static_cast<u32>(down ? imm + static_cast<s32>(len - 1u) * step : imm);
			out[0] = EeTapeOp{kAllRunForms[static_cast<u32>(kind)][store][len - 2u]->v.fn[0], static_cast<u8>(len), G(base), 0, static_cast<u8>(i), lowest};
			out[1].fn = Op_NOP;
			std::memcpy(&out[1].rd, regs, sizeof(regs));
			return len;
		}

		static bool TryFusePair(EeTapeOp& out, u32 code1, u32 code2, u8 meta)
		{
			const u32 op1 = code1 >> 26;
			const u32 op2 = code2 >> 26;
			const u8 rs1 = static_cast<u8>((code1 >> 21) & 0x1Fu);
			const u8 rs2 = static_cast<u8>((code2 >> 21) & 0x1Fu);
			const u8 rt1 = static_cast<u8>((code1 >> 16) & 0x1Fu);
			const u8 rt2 = static_cast<u8>((code2 >> 16) & 0x1Fu);

			// LUI rt, hi + ORI/ADDIU rt, rt, lo -> single Op_LUI with combined imm32.
			if (op1 == 0x0Fu && rt1 != 0 && rs2 == rt1 && rt2 == rt1)
			{
				if (op2 == 0x0Du)
				{
					out = EeTapeOp{Op_LUI<>, G(rt1), 0, 0, meta, (code1 << 16) | (code2 & 0xFFFFu)};
					return true;
				}
				if (op2 == 0x09u)
				{
					const u32 imm32 = (code1 << 16) + static_cast<u32>(static_cast<s32>(static_cast<s16>(code2)));
					out = EeTapeOp{Op_LUI<>, G(rt1), 0, 0, meta, imm32};
					return true;
				}
			}

			if (rs1 != rs2)
				return false;

			const s32 imm1 = static_cast<s32>(static_cast<s16>(code1));
			const s32 imm2 = static_cast<s32>(static_cast<s16>(code2));
			if (op1 != op2)
			{
				// The left half has the value's last byte, the right half its first.
				const auto pair = [&](u32 left, u32 right, s32 size) {
					return rt1 == rt2 && ((op1 == left && op2 == right && imm1 == imm2 + size - 1) ||
											 (op1 == right && op2 == left && imm2 == imm1 + size - 1));
				};
				EeTapeFn fn = nullptr;
				if (rt1 != 0 && rt1 != rs1)
					fn = pair(0x1Au, 0x1Bu, 8) ? Op_Unaligned<u64, false> : pair(0x22u, 0x26u, 4) ? Op_Unaligned<s32, false> : nullptr;
				if (!fn)
					fn = pair(0x2Cu, 0x2Du, 8) ? Op_Unaligned<u64, true> : pair(0x2Au, 0x2Eu, 4) ? Op_Unaligned<u32, true> : nullptr;
				if (!fn || !s_ram_linear)
					return false;
				out = EeTapeOp{fn, G(rt1), G(rs1), G(rt1), meta, static_cast<u32>(std::min(imm1, imm2))};
				return true;
			}
			switch (op1)
			{
				case 0x1Fu: // SQ + SQ (+16)
					if (imm2 == imm1 + 16)
					{
						out = EeTapeOp{Op_SQ2<>, G(rt2), G(rs1), G(rt1), meta, static_cast<u32>(imm1)};
						return true;
					}
					break;
				case 0x1Eu: // LQ + LQ (+16)
					if (imm2 == imm1 + 16 && rt1 != 0 && rt2 != 0 && rt1 != rs1)
					{
						out = EeTapeOp{Op_LQ2<>, G(rt1), G(rs1), G(rt2), meta, static_cast<u32>(imm1)};
						return true;
					}
					break;
				case 0x3Fu: // SD + SD (+8)
					if (imm2 == imm1 + 8)
					{
						out = EeTapeOp{Op_SD2<>, G(rt2), G(rs1), G(rt1), meta, static_cast<u32>(imm1)};
						return true;
					}
					break;
				case 0x37u: // LD + LD (+8)
					if (imm2 == imm1 + 8 && rt1 != 0 && rt2 != 0 && rt1 != rs1)
					{
						out = EeTapeOp{Op_LD2<>, G(rt1), G(rs1), G(rt2), meta, static_cast<u32>(imm1)};
						return true;
					}
					break;
				case 0x39u: // SWC1 + SWC1 (+4)
					if (imm2 == imm1 + 4 && !g_eeFprSlotsRelocated)
					{
						out = EeTapeOp{Op_SWC1_2<>, F(rt2), G(rs1), F(rt1), meta, static_cast<u32>(imm1)};
						return true;
					}
					break;
				case 0x31u: // LWC1 + LWC1 (+4)
					if (imm2 == imm1 + 4 && !g_eeFprSlotsRelocated)
					{
						out = EeTapeOp{Op_LWC1_2<>, F(rt1), G(rs1), F(rt2), meta, static_cast<u32>(imm1)};
						return true;
					}
					break;
				default:
					break;
			}
			return false;
		}

		// Pre-decode a branch with a cached delay slot; returns true if specialized.
		template <Exit kNext>
		static bool DecodeBranchOp(EeTapeOp& out, u32 code, u32 branch_pc, u8 meta, u32& out_static_target)
		{
			out = {};
			out.meta = meta;
			out_static_target = 0;
			const u32 opcode = code >> 26;
			const u8 rs = static_cast<u8>((code >> 21) & 0x1Fu);
			const u8 rt = static_cast<u8>((code >> 16) & 0x1Fu);
			const u8 rd = static_cast<u8>((code >> 11) & 0x1Fu);
			const u32 rel_target =
				branch_pc + 4u + (static_cast<u32>(static_cast<s32>(static_cast<s16>(code))) << 2);
			const u32 jump_target = ((branch_pc + 4u) & 0xF0000000u) | ((code & 0x03FFFFFFu) << 2);

			switch (opcode)
			{
				case 0x00:
				{
					const u32 funct = code & 0x3Fu;
					if (funct == 0x08 && !EmuConfig.Gamefixes.GoemonTlbHack)
					{
						out.fn = Op_JR<kNext>;
						out.rs = G(rs);
						return true;
					}
					if (funct == 0x09)
					{
						out.fn = rd ? Op_JALR<true, kNext> : Op_JALR<false, kNext>;
						out.rd = G(rd);
						out.rs = G(rs);
						return true;
					}
					break;
				}
				case 0x01:
				{
					out.rs = G(rs);
					out.imm = rel_target;
					switch (rt)
					{
						case 0x00: out.fn = Op_BLTZ<kNext>; out_static_target = rel_target; return true;
						case 0x01: out.fn = Op_BGEZ<kNext>; out_static_target = rel_target; return true;
						case 0x02: out.fn = Op_BLTZL<kNext>; out_static_target = rel_target; return true;
						case 0x03: out.fn = Op_BGEZL<kNext>; out_static_target = rel_target; return true;
						case 0x10: out.fn = Op_BLTZAL<kNext>; out_static_target = rel_target; return true;
						case 0x11: out.fn = Op_BGEZAL<kNext>; out_static_target = rel_target; return true;
						default: break;
					}
					break;
				}
				case 0x02: out.fn = Op_J<kNext>; out.imm = jump_target; out_static_target = jump_target; return true;
				case 0x03:
					if (!EmuConfig.Gamefixes.GoemonTlbHack || jump_target != 0x3563b8u)
					{
						out.fn = Op_JAL<kNext>;
						out.imm = jump_target;
						out_static_target = jump_target;
						return true;
					}
					break;
				case 0x04: out.fn = Op_BEQ<kNext>; out.rs = G(rs); out.rt = G(rt); out.imm = rel_target; out_static_target = rel_target; return true;
				case 0x05: out.fn = Op_BNE<kNext>; out.rs = G(rs); out.rt = G(rt); out.imm = rel_target; out_static_target = rel_target; return true;
				case 0x06: out.fn = Op_BLEZ<kNext>; out.rs = G(rs); out.imm = rel_target; out_static_target = rel_target; return true;
				case 0x07: out.fn = Op_BGTZ<kNext>; out.rs = G(rs); out.imm = rel_target; out_static_target = rel_target; return true;
				case 0x10:
				{
					static constexpr EeTapeFn fns[4] = {Op_BC0<false, false, kNext>, Op_BC0<true, false, kNext>,
						Op_BC0<false, true, kNext>, Op_BC0<true, true, kNext>};
					if (rs != 0x08 || rt > 0x03)
						break;
					out.fn = fns[rt];
					out.imm = rel_target;
					out_static_target = rel_target;
					return true;
				}
				case 0x11:
				{
					static constexpr EeTapeFn fns[4] = {Op_BC1<false, false, kNext>, Op_BC1<true, false, kNext>,
						Op_BC1<false, true, kNext>, Op_BC1<true, true, kNext>};
					if (rs != 0x08 || rt > 0x03)
						break;
					out.fn = fns[rt];
					out.imm = rel_target;
					out_static_target = rel_target;
					return true;
				}
				case 0x14: out.fn = Op_BEQL<kNext>; out.rs = G(rs); out.rt = G(rt); out.imm = rel_target; out_static_target = rel_target; return true;
				case 0x15: out.fn = Op_BNEL<kNext>; out.rs = G(rs); out.rt = G(rt); out.imm = rel_target; out_static_target = rel_target; return true;
				case 0x16: out.fn = Op_BLEZL<kNext>; out.rs = G(rs); out.imm = rel_target; out_static_target = rel_target; return true;
				case 0x17: out.fn = Op_BGTZL<kNext>; out.rs = G(rs); out.imm = rel_target; out_static_target = rel_target; return true;
				default: break;
			}

			out.fn = Op_BranchGeneric;
			return false;
		}

		static __fi bool IsMtc0Config(u32 code)
		{
			return (code >> 26) == 0x10u && ((code >> 21) & 0x1Fu) == 0x04u && ((code >> 11) & 0x1Fu) == 16u;
		}

		static bool IsCountdown(const u32* words, u32 branch)
		{
			const u32 r = (words[branch] >> 21) & 0x1Fu;
			if ((words[branch] & 0xFC1F0000u) != 0x14000000u || r == 0)
				return false;
			const u32 step = 0x2400FFFFu | (r << 21) | (r << 16);
			u32 steps = 0;
			for (u32 w = 0; w <= branch + 1u; ++w)
			{
				if (words[w] == step)
					++steps;
				else if (words[w] != 0 && w != branch)
					return false;
			}
			return steps == 1;
		}

#if VU_NEON_INTERP
		// Whether another FMAC writes the flags of words[i] over before anything can read them or stop the tape.
		static bool Cop2FmacFlagsDead(const u32* words, u32 i, u32 body_end)
		{
			while (++i < body_end)
			{
				const u32 w = words[i];
				const u32 opcode = w >> 26;
				if (opcode == 0x12u)
				{
					const u32 rs = (w >> 21) & 0x1Fu;
					if (ParseCop2(w).type == Cop2Op::Fmac_)
						return true;
					// VCALLMS and VCALLMSR start VU0, and the other transfers can see the flags.
					if (rs >= 0x10u ? (w & 0x3Eu) == 0x38u : rs != 1 && rs != 5 && ((rs != 2 && rs != 6) || ((w >> 11) & 0x1Fu) >= REG_STATUS_FLAG))
						return false;
					continue;
				}
				if ((opcode != 0 && (opcode < 0x09u || opcode > 0x0Fu) && opcode != 0x19u) || !IsSpinPureOp(w) ||
					(opcode == 0 && (w & 0x3Eu) == 0x08u))
					return false;
			}
			return false;
		}

		// Whether VU0 surely still stands still after w, if it did before it.
		static bool KeepsVu0Idle(u32 w)
		{
			const u32 opcode = w >> 26;
			if (opcode == 0x12u)
			{
				const u32 rs = (w >> 21) & 0x1Fu;
				return rs >= 0x10u ? (w & 0x3Eu) != 0x38u : rs != 6 && rs != 8;
			}
			if (opcode == 0x36u)
				return true;
			return (opcode == 0 || (opcode >= 0x09u && opcode <= 0x0Fu) || opcode == 0x19u) && IsSpinPureOp(w) &&
				   !(opcode == 0 && (w & 0x3Eu) == 0x08u);
		}

		// The words from i on that one COP2 handler takes, or 0. idle: VU0 surely stands still.
		static u32 TryCop2(EeTapeOp& out, const u32* code, u32 i, u32 end, bool idle)
		{
			const u32 w = code[i];
			const Cop2Op c = ParseCop2(w);
			if (c.type == Cop2Op::None || !s_fpcr_chops)
				return 0;
			const u32 xyzw = (w >> 21) & 0xFu;
			const bool full = xyzw == 0xFu;
			out.rd = c.rd;
			out.rs = (w >> 11) & 0x1Fu;
			out.rt = c.rt;
			out.meta = static_cast<u8>(i);
			out.imm = w;
			if (c.type == Cop2Op::Wait)
			{
				out.fn = idle ? Op_NOP : Op_Cop2Wait;
				return 1;
			}
			if (c.type == Cop2Op::Move)
			{
				static constexpr EeTapeFn (*of[])(bool, bool) = {Cop2MoveOf<Cop2::Max>, Cop2MoveOf<Cop2::MaxLane>, Cop2MoveOf<Cop2::Mini>,
					Cop2MoveOf<Cop2::MiniLane>, Cop2MoveOf<Cop2::Itof0>, Cop2MoveOf<Cop2::Itof4>, Cop2MoveOf<Cop2::Itof12>, Cop2MoveOf<Cop2::Itof15>,
					Cop2MoveOf<Cop2::Ftoi0>, Cop2MoveOf<Cop2::Ftoi4>, Cop2MoveOf<Cop2::Ftoi12>, Cop2MoveOf<Cop2::Ftoi15>, Cop2MoveOf<Cop2::Abs>,
					Cop2MoveOf<Cop2::Move>, Cop2MoveOf<Cop2::Mr32>, Cop2MoveOf<Cop2::Clip>};
				out.fn = of[static_cast<u8>(c.move)](full, idle);
				return 1;
			}

			const u32 ft = (w >> 16) & 0x1Fu;
			if ((c.kind == Fmac::Mul || c.kind == Fmac::Madd) && c.ft == Ft::Lane && c.rd == kAccIndex && c.rt == ft * 4u)
			{
				u32 rows = 1;
				u32 fs = out.rs;
				u8 rd = kAccIndex;
				while (rd == kAccIndex && rows < 4 && i + rows < end)
				{
					const u32 next = code[i + rows];
					const Cop2Op n = ParseCop2(next);
					if (n.type != Cop2Op::Fmac_ || n.kind != Fmac::Madd || n.ft != Ft::Lane || n.rt != ft * 4u + rows || ((next ^ w) >> 21) != 0)
						break;
					fs |= ((next >> 11) & 0x1Fu) << (rows * 8u);
					rd = n.rd;
					++rows;
				}
				if (rows >= 3)
				{
					const bool flags = !Cop2FmacFlagsDead(code, i + rows - 1u, end);
					out.fn = Cop2TransformOf(rows, c.kind == Fmac::Madd, flags, full, idle);
					out.rd = rd;
					out.rs = static_cast<u8>(ft);
					out.rt = static_cast<u8>(xyzw);
					out.imm = fs;
					return rows;
				}
			}

			const bool flags = !Cop2FmacFlagsDead(code, i, end);
			switch (c.kind)
			{
				case Fmac::Add: out.fn = c.ft == Ft::Lane ? Cop2FmacOf<Fmac::Add, Ft::Lane>(flags, full, idle) : Cop2FmacOf<Fmac::Add, Ft::Whole>(flags, full, idle); break;
				case Fmac::Sub: out.fn = c.ft == Ft::Lane ? Cop2FmacOf<Fmac::Sub, Ft::Lane>(flags, full, idle) : Cop2FmacOf<Fmac::Sub, Ft::Whole>(flags, full, idle); break;
				case Fmac::Madd: out.fn = c.ft == Ft::Lane ? Cop2FmacOf<Fmac::Madd, Ft::Lane>(flags, full, idle) : Cop2FmacOf<Fmac::Madd, Ft::Whole>(flags, full, idle); break;
				case Fmac::Mul:
					out.fn = c.ft == Ft::Lane ? Cop2FmacOf<Fmac::Mul, Ft::Lane>(flags, full, idle) :
							 c.ft == Ft::Cross ? Cop2FmacOf<Fmac::Mul, Ft::Cross>(flags, full, idle) : Cop2FmacOf<Fmac::Mul, Ft::Whole>(flags, full, idle);
					break;
				case Fmac::Msub:
					out.fn = c.ft == Ft::Lane ? Cop2FmacOf<Fmac::Msub, Ft::Lane>(flags, full, idle) :
							 c.ft == Ft::Cross ? Cop2FmacOf<Fmac::Msub, Ft::Cross>(flags, full, idle) : Cop2FmacOf<Fmac::Msub, Ft::Whole>(flags, full, idle);
					break;
			}
			return 1;
		}
#endif

		// The tape enters a block only where a path starts, and runs it only if the path ends in it or goes on.
		static void SetEntry(EEBlockHeader& hdr)
		{
			const bool chains = hdr.state == BLOCK_CURRENT && (hdr.flags & BLOCK_FLAG_NO_CHAIN_IN) == 0 &&
								((hdr.flags & BLOCK_FLAG_ENDS_ISSUE_PATH) != 0 || hdr.goes_on);
			hdr.tape = chains ? &g_ee_pool_tape[hdr.pool_offset] : s_stop_tape;
		}

		// What the blocks' costs were built for: the cycles of an instruction, whether an exit has to scale (1: when
		// something is owed, 2: always) and the EE cycle rate.
		static u32 CostMode()
		{
			const s8 rate = EECycleRate::GetEffective();
			u32 scales = rate > 1 ? 2 : rate != 0;
#ifdef PCSX2_RECOMPILER_TESTS
			if (R5900::Issue::g_testExtraPer1024 != 0)
				scales = 2;
#endif
			return (2u - ((cpuRegs.CP0.n.Config >> 18) & 1u)) | scales << 2 | static_cast<u32>(static_cast<u8>(rate)) << 8;
		}

		static void SetCosts(EEBlockHeader& hdr, u32 taken, u32 not_taken)
		{
			hdr.taken_cost = static_cast<u16>(taken * (s_cost_mode & 3u));
			hdr.not_taken_cost = static_cast<u16>(not_taken * (s_cost_mode & 3u));
			u32 raw = EEBlockHeader::Eighths(hdr.taken_cost);
			hdr.taken_charge = static_cast<u16>(ScaleBlockCycles(raw, CostRate()));
			raw = EEBlockHeader::Eighths(hdr.not_taken_cost);
			hdr.not_taken_charge = static_cast<u16>(ScaleBlockCycles(raw, CostRate()));
		}

		static void Drop(EEBlockHeader& hdr)
		{
			hdr.state = BLOCK_NONE;
			hdr.tape = s_stop_tape;
		}

		static void MakeCurrent(EEBlockHeader& hdr)
		{
			hdr.state = BLOCK_CURRENT;
			SetEntry(hdr);
			if (hdr.phys_page == kRomPageSentinel)
				return;
			g_ee_code_pages[hdr.phys_page] = 1;
			// The word behind the block may have ended it.
			const u32 start = hdr.start_pc & 0xFFFu;
			s_code_lines[hdr.phys_page] |= LinesOf(start, (hdr.instruction_count + 2u) << 2);
			if (hdr.page_next == 0)
			{
				u32& first = s_page_blocks[hdr.phys_page];
				hdr.page_next = first ? first : kLastOfPage;
				first = static_cast<u32>(&hdr - s_ee_blocks.data());
			}
		}

		// Before a block is built again from another page.
		static void LeavePage(EEBlockHeader& hdr, u32 phys_page)
		{
			if (hdr.page_next == 0 || hdr.phys_page == phys_page)
				return;
			const u32 id = static_cast<u32>(&hdr - s_ee_blocks.data());
			u32* link = &s_page_blocks[hdr.phys_page];
			while (*link != id)
				link = &s_ee_blocks[*link].page_next;
			*link = std::exchange(hdr.page_next, 0u);
			if (s_page_blocks[hdr.phys_page] == kLastOfPage)
				s_page_blocks[hdr.phys_page] = 0;
		}

		// The handlers of a block's words up to its branch.
		static u32 EmitBody(EeTapeOp* dst_tape, const u32* dst_code, u32 body_end)
		{
			u32 tape_len = 0;
#if VU_NEON_INTERP
			bool vu0_idle = false;
#endif
			for (u32 i = 0; i < body_end;)
			{
				EeTapeOp op{};
				if (const u32 run = TryTransferRun(&dst_tape[tape_len], dst_code, i, body_end))
				{
					tape_len += 2;
#ifdef PCSX2_RECOMPILER_TESTS
					++s_tape_specialized_ops;
					++s_tape_run_ops;
					if (((dst_code[i] >> 26) & 0x37u) == 0x36u) // LQC2, SQC2
						s_tape_cop2_transfer_ops += run;
#endif
#if VU_NEON_INTERP
					vu0_idle = vu0_idle && KeepsVu0Idle(dst_code[i]);
#endif
					i += run;
					continue;
				}
				if (i + 1u < body_end && TryFusePair(op, dst_code[i], dst_code[i + 1u], static_cast<u8>(i)))
				{
					dst_tape[tape_len++] = op;
#ifdef PCSX2_RECOMPILER_TESTS
					++s_tape_specialized_ops;
					++s_tape_fused_ops;
#endif
#if VU_NEON_INTERP
					vu0_idle = false;
#endif
					i += 2u;
					continue;
				}
#if VU_NEON_INTERP
				const u32 cop2_words = TryCop2(op, dst_code, i, body_end, vu0_idle);
				vu0_idle = (vu0_idle || (dst_code[i] >> 25) == 0x25u) && KeepsVu0Idle(dst_code[i]);
				const bool specialized = cop2_words != 0 || DecodeBodyOp(op, dst_code[i], static_cast<u8>(i));
#ifdef PCSX2_RECOMPILER_TESTS
				s_tape_cop2_ops += cop2_words;
#endif
#else
				const bool specialized = DecodeBodyOp(op, dst_code[i], static_cast<u8>(i));
#endif
				if (op.fn == Op_NOP)
				{
#ifdef PCSX2_RECOMPILER_TESTS
					++s_tape_specialized_ops;
					++s_tape_fused_ops;
#endif
				}
				else
				{
					dst_tape[tape_len++] = op;
#ifdef PCSX2_RECOMPILER_TESTS
					if (specialized)
						++s_tape_specialized_ops;
#else
					(void)specialized;
#endif
				}
#if VU_NEON_INTERP
				i += std::max(cop2_words, 1u);
#else
				++i;
#endif
			}
			return tape_len;
		}

		// entry: the state of the issue path the block carries on, or null for a block that starts one.
		static bool BuildBlock(EEBlockHeader& hdr, u32 pc, const R5900::Issue::State* entry = nullptr)
		{
			if ((pc & 3u) != 0 || !eeMem)
				return false;

			const auto vmv = vtlb_private::vtlbdata.vmap[pc >> vtlb_private::VTLB_PAGE_BITS];
			if (vmv.isHandler(pc))
			{
				if (hdr.start_pc == pc)
					Drop(hdr);
				return false;
			}

			const uptr host_start = vmv.assumePtr(pc);
			const uptr ram_offset = host_start - reinterpret_cast<uptr>(eeMem->Main);
			u32 phys_page = kRomPageSentinel;
			if (ram_offset < kTrackedRamBytes)
			{
				phys_page = static_cast<u32>(ram_offset >> 12);
			}
			else if ((ram_offset - kTrackedRamBytes) >= kRomBytes)
			{
				if (hdr.start_pc == pc)
					Drop(hdr);
				return false;
			}

			const u32 pool_offset = s_pool_cursor;
			u32* const dst_code = &g_ee_pool_code[pool_offset];
			EEInterpretFn* const dst_fn = &g_ee_pool_fn[pool_offset];
			EeTapeOp* const dst_tape = &g_ee_pool_tape[pool_offset];

			const u32* const host_words = reinterpret_cast<const u32*>(host_start);
			const u32 words_to_page_edge = (0x1000u - (pc & 0xFFFu)) >> 2;
			const u32 max_body = std::min(BLOCK_INSTRUCTION_CAPACITY, words_to_page_edge);

			if (CHECK_SKIPMPEGHACK && words_to_page_edge >= 3 &&
				IsSceMpegIsEndPattern(host_words[0], host_words[1], host_words[2])) [[unlikely]]
			{
				if (entry)
					return false;
				for (u32 i = 0; i < 3; ++i)
				{
					dst_code[i] = host_words[i];
					dst_fn[i] = R5900::GetInstruction(dst_code[i]).interpret;
					g_ee_pool_prefix[pool_offset + i] = 0;
				}
				dst_tape[0] = EeTapeOp{Op_SkipMpeg};
				s_pool_cursor = pool_offset + 3;

				u8 flags = BLOCK_FLAG_ENDS_ISSUE_PATH;
				if (std::find(s_chain_barriers.begin(), s_chain_barriers.end(), pc) != s_chain_barriers.end())
					flags |= BLOCK_FLAG_NO_CHAIN_IN;

				hdr.start_pc = pc;
				LeavePage(hdr, phys_page);
				hdr.phys_page = phys_page;
				hdr.pool_offset = pool_offset;
				SetCosts(hdr, 1, 1);
				hdr.instruction_count = 3;
				hdr.flags = flags;
				hdr.spin_misses = 0;
				hdr.goes_on = 0;
				hdr.skip_mpeg = 1;
				hdr.taken_link = &s_unlinked[1];
				hdr.fallthrough_link = &s_unlinked[0];
				hdr.taken_pc = 0;
				hdr.fallthrough_pc = pc + 12u;
				MakeCurrent(hdr);
#ifdef PCSX2_RECOMPILER_TESTS
				++s_block_builds;
#endif
				return true;
			}

			R5900::Issue::State sim;
			if (entry)
				sim = *entry;
			else
				R5900::Issue::Reset(sim);
			u32 total_cycles = 0;

			u32 count = 0;
			u32 instruction_pc = pc;
			bool last_is_branch = false;
			bool last_ends_path = false;
			bool last_is_mtc0_config = false;

			for (; count < max_body; instruction_pc += sizeof(u32))
			{
				const u32 code = host_words[count];
				const R5900::OPCODE& opcode = R5900::GetInstruction(code);
				dst_code[count] = code;
				dst_fn[count] = opcode.interpret;
				++count;

				total_cycles += R5900::Issue::Step(sim, instruction_pc, code);
				g_ee_pool_prefix[pool_offset + count - 1u] = static_cast<u16>(total_cycles);

				last_is_branch = sim.branch_pending;
				last_ends_path = R5900::Issue::EndsPath(code);
				last_is_mtc0_config = IsMtc0Config(code);

				if (last_is_branch || last_ends_path || last_is_mtc0_config)
					break;
			}

			const u32 body_end = last_is_branch ? (count - 1u) : count;
			u32 tape_len = EmitBody(dst_tape, dst_code, body_end);

			const bool hit_page_edge = (count == words_to_page_edge);
			u8 flags = 0;
			u16 taken_total = 0;
			u16 not_taken_total = 0;
			bool goes_on = false;
			u32 taken_pc = 0;
			u32 has_cached_delay = 0;
			u32 skips_delay = 0;

			if (last_is_branch)
			{
				flags |= BLOCK_FLAG_ENDS_WITH_BRANCH | BLOCK_FLAG_ENDS_ISSUE_PATH;
				const u32 branch_pc = pc + ((count - 1u) * sizeof(u32));
				const bool is_likely =
					(R5900::Issue::ExitFor(sim, branch_pc + 8) == R5900::Issue::Exit::LikelyNotTaken);
				if (is_likely)
				{
					flags |= BLOCK_FLAG_IS_LIKELY_BRANCH;
					not_taken_total = static_cast<u16>(
						total_cycles + R5900::Issue::EndCost(sim, R5900::Issue::Exit::LikelyNotTaken));
				}

				const u32 delay_pc = branch_pc + sizeof(u32);
				const auto delay_vmv = vtlb_private::vtlbdata.vmap[delay_pc >> vtlb_private::VTLB_PAGE_BITS];
				if (!delay_vmv.isHandler(delay_pc))
				{
					const u32 delay_code = *reinterpret_cast<const u32*>(delay_vmv.assumePtr(delay_pc));
					if (!R5900::Issue::IsBranch(delay_code) &&
						!R5900::Issue::EndsPath(delay_code) &&
						((delay_code >> 26) != 0x10 || (delay_code & 0xFFE0F800u) == 0x4080C800u)) // MTC0 to the counters
					{
						dst_code[count] = delay_code;
						dst_fn[count] = R5900::GetInstruction(delay_code).interpret;
						flags |= BLOCK_FLAG_HAS_CACHED_DELAY;
						has_cached_delay = 1u;
						if (count == words_to_page_edge)
							dst_tape[tape_len++] = EeTapeOp{Op_DelayOnNextPage, 0, 0, 0, static_cast<u8>(count - 1u), delay_code};

						const bool br_spec = DecodeBranchOp<Exit::OnTape>(
							dst_tape[tape_len++], dst_code[count - 1u], branch_pc,
							static_cast<u8>(count - 1u), taken_pc);
						EeTapeOp delay_op{};
#if VU_NEON_INTERP
						const bool ds_spec = TryCop2(delay_op, dst_code, count, count + 1u, false) != 0 ||
											 DecodeBodyOp(delay_op, delay_code, static_cast<u8>(count));
#else
						const bool ds_spec = DecodeBodyOp(delay_op, delay_code, static_cast<u8>(count));
#endif
						if (delay_op.fn == Op_NOP)
						{
#ifdef PCSX2_RECOMPILER_TESTS
							++s_tape_specialized_ops;
							++s_tape_fused_ops;
#endif
						}
						else
						{
							dst_tape[tape_len++] = delay_op;
#ifdef PCSX2_RECOMPILER_TESTS
							if (ds_spec)
								++s_tape_specialized_ops;
#else
							(void)ds_spec;
#endif
						}
#ifdef PCSX2_RECOMPILER_TESTS
						if (br_spec)
							++s_tape_specialized_ops;
#else
						(void)br_spec;
#endif
						dst_tape[tape_len++] = EeTapeOp{Op_Term_BranchExit<Exit::Plain>};

						const u32 with_delay =
							total_cycles + R5900::Issue::Step(sim, delay_pc, delay_code);
						g_ee_pool_prefix[pool_offset + count] = static_cast<u16>(with_delay);
						taken_total = static_cast<u16>(
							with_delay + R5900::Issue::EndCost(sim, R5900::Issue::TakenExit(sim)));
						if (!is_likely)
						{
							not_taken_total = static_cast<u16>(
								with_delay + R5900::Issue::EndCost(
												 sim, R5900::Issue::ExitFor(sim, branch_pc + 8)));
						}
					}
				}

				if (has_cached_delay == 0)
				{
					// BLTZALL and BGEZALL link when they are not taken too.
					skips_delay = is_likely && (dst_code[count - 1u] & 0xFC100000u) != 0x04100000u;
					dst_tape[tape_len++] = EeTapeOp{skips_delay ? Op_LikelyUncached : Op_BranchUncached, 0, 0, 0,
						static_cast<u8>(count - 1u), dst_code[count - 1u]};
				}
			}
			else
			{
				not_taken_total = static_cast<u16>(total_cycles + R5900::Issue::EndCost(sim, R5900::Issue::Exit::None));
				if (last_ends_path || (hit_page_edge && !last_is_mtc0_config))
					flags |= BLOCK_FLAG_ENDS_ISSUE_PATH;
				// At the capacity the path goes on into the next block, which a path that ends here would not.
				goes_on = !last_ends_path && !hit_page_edge && !last_is_mtc0_config;
				if (goes_on)
					taken_total = static_cast<u16>(total_cycles);
				dst_tape[tape_len++] = EeTapeOp{goes_on ? Op_Term_EndContinue : Op_Term_EndNone};
			}

			const u32 pool_used = std::max(count + 1u, tape_len); // s_spin_words needs one more than the words
			s_pool_cursor = pool_offset + pool_used;
			const u32 fallthrough_pc = pc + ((count + (has_cached_delay | skips_delay)) << 2);
			if (has_cached_delay != 0 &&
				(phys_page == kRomPageSentinel || taken_pc == 0 || taken_pc == EENULL_START ||
				 (fallthrough_pc - taken_pc) <= 4u || (taken_pc & 3u) != 0))
				flags |= BLOCK_FLAG_MAY_WAITLOOP;

			if (std::find(s_chain_barriers.begin(), s_chain_barriers.end(), pc) != s_chain_barriers.end())
				flags |= BLOCK_FLAG_NO_CHAIN_IN;

			// intCheckWaitLoop owns MAY_WAITLOOP blocks, and a branch with its delay slot left out stops the tape.
			bool pure = phys_page != kRomPageSentinel && !(last_is_branch && count == words_to_page_edge) &&
						(flags & (BLOCK_FLAG_ENDS_WITH_BRANCH | BLOCK_FLAG_HAS_CACHED_DELAY)) != BLOCK_FLAG_ENDS_WITH_BRANCH;
			for (u32 w = 0; pure && w < count + has_cached_delay; ++w)
				pure = IsSpinPureOp(dst_code[w]);
			const bool wait = (flags & BLOCK_FLAG_MAY_WAITLOOP) != 0;
			if (pure)
			{
				flags |= BLOCK_FLAG_PURE;
				u8* next = &s_spin_words[pool_offset];
				for (u32 w = 0; w < count; ++w)
				{
					if (dst_code[w] != 0)
						*next++ = static_cast<u8>(w);
				}
				*next = 0xFF;
			}
			if (pure && !wait && has_cached_delay != 0 && taken_pc == pc && IsCountdown(dst_code, count - 1u))
				flags |= BLOCK_FLAG_COUNTDOWN;
			if (has_cached_delay != 0)
			{
				const bool spin = pure && !wait && taken_pc <= pc;
				dst_tape[tape_len - 1u].fn = spin ? Op_Term_BranchExit<Exit::Spin> :
											 wait ? Op_Term_BranchExit<Exit::WaitLoop> :
													Op_Term_BranchExit<Exit::Plain>;
				// With its delay slot elided the branch leaves the block itself. MissSpin needs a spin's exit on the tape.
				EeTapeOp& last = dst_tape[tape_len - 2u];
				if (!spin && last.meta == count - 1u)
				{
					(wait ? DecodeBranchOp<Exit::WaitLoop> : DecodeBranchOp<Exit::Plain>)(
						last, dst_code[count - 1u], fallthrough_pc - 8u, last.meta, taken_pc);
				}
			}
			if (!s_ram_linear) [[unlikely]]
			{
				for (u32 i = 0; i < tape_len; ++i)
					dst_tape[i].fn = FarForm(dst_tape[i].fn);
			}
			else
			{
				GuessFar(dst_tape, tape_len, dst_code);
			}
			PassValues(dst_tape, tape_len, dst_code);
			JoinChains(dst_tape, tape_len);

			hdr.start_pc = pc;
			LeavePage(hdr, phys_page);
			hdr.phys_page = phys_page;
			hdr.pool_offset = pool_offset;
			SetCosts(hdr, taken_total, not_taken_total);
			hdr.instruction_count = static_cast<u8>(count);
			hdr.flags = flags;
			hdr.spin_misses = 0;
			hdr.goes_on = goes_on;
			hdr.taken_link = &s_unlinked[1];
			hdr.fallthrough_link = &s_unlinked[0];
			hdr.taken_pc = taken_pc;
			hdr.fallthrough_pc = fallthrough_pc;

			MakeCurrent(hdr);
#ifdef PCSX2_RECOMPILER_TESTS
			++s_block_builds;
#endif
			return true;
		}

		// A store to the block's page made it stale, but if its words are the ones it was built from it is still the
		// right block: make it current and watch its lines again. A branch whose delay slot was read but not kept
		// depended on a word the block lacks, so it is rebuilt.
		static bool RevalidateBlock(EEBlockHeader& hdr, u32 pc)
		{
			const u32 end_in_page = (pc & 0xFFFu) + (static_cast<u32>(hdr.instruction_count) << 2);
			if ((hdr.flags & (BLOCK_FLAG_ENDS_WITH_BRANCH | BLOCK_FLAG_HAS_CACHED_DELAY)) == BLOCK_FLAG_ENDS_WITH_BRANCH &&
				end_in_page < 0x1000u)
				return false;

			const auto vmv = vtlb_private::vtlbdata.vmap[pc >> vtlb_private::VTLB_PAGE_BITS];
			if (vmv.isHandler(pc))
				return false;
			const uptr host = vmv.assumePtr(pc);
			const uptr ram_offset = host - reinterpret_cast<uptr>(eeMem->Main);
			if (ram_offset >= kTrackedRamBytes || (ram_offset >> 12) != hdr.phys_page)
				return false;

			const u32 words = hdr.instruction_count + ((hdr.flags & BLOCK_FLAG_HAS_CACHED_DELAY) ? 1u : 0u);
			if (std::memcmp(reinterpret_cast<const void*>(host), &g_ee_pool_code[hdr.pool_offset], words * sizeof(u32)) != 0)
				return false;

			MakeCurrent(hdr);
			return true;
		}

		static bool IsCurrent(EEBlockHeader& hdr, u32 pc)
		{
			return hdr.state == BLOCK_CURRENT || (hdr.state == BLOCK_STALE && RevalidateBlock(hdr, pc));
		}

#ifdef PCSX2_RECOMPILER_TESTS
		static bool s_step_for_test = false;
#endif

		// Whether a setting the tapes were built for has changed.
		static bool IsCacheOutdated()
		{
#if VU_NEON_INTERP
			if (VuNeonInterp::IsHostChopZero() != s_fpcr_chops)
				return true;
#endif
			return CHECK_SKIPMPEGHACK != s_last_skip_mpeg || g_eeFprSlotsRelocated != s_last_fprs_relocated || CostMode() != s_cost_mode;
		}

		static bool IsCacheEnabled()
		{
#if defined(PCSX2_RECOMPILER_TESTS)
			if (s_step_for_test || ee_divtrace::g_enabled.load(std::memory_order_relaxed))
				return false;
#endif
#if defined(EXTRA_DEBUG) || defined(PCSX2_DEVBUILD)
			if (CBreakPoints::HasAnyBreakpointsOrMemchecks())
				return false;
#endif
			// EE cache emulation can intentionally expose instruction bytes
			// differing from RAM, so RAM dirty tracking cannot be used with it.
			return !CHECK_EEREC && !CHECK_CACHE;
		}
	}

	namespace
	{
		static u16 HeaderId(const EEBlockHeader& hdr)
		{
			return static_cast<u16>(&hdr - s_ee_blocks.data());
		}

		// The issue state where the path through `last` leaves it: the path's blocks stepped from where it starts.
		static void PathStateAfter(const EEBlockHeader& last, R5900::Issue::State& state)
		{
			// A path stays in one page, so it has at most a page's words of capacity-long blocks.
			std::array<const EEBlockHeader*, 1024 / BLOCK_INSTRUCTION_CAPACITY + 1> blocks;
			u32 n = 0;
			for (const EEBlockHeader* b = &last;; b = &s_ee_blocks[s_path_prev[HeaderId(*b)]])
			{
				blocks[n++] = b;
				if (s_path_prev[HeaderId(*b)] == 0)
					break;
			}
			R5900::Issue::Reset(state);
			while (n != 0)
			{
				const EEBlockHeader* const b = blocks[--n];
				for (u32 w = 0; w < b->instruction_count; ++w)
					R5900::Issue::Step(state, b->start_pc + (w << 2), g_ee_pool_code[b->pool_offset + w]);
			}
		}

		// The block that carries on `prev`'s path at pc: the one built for it, or a new one. Null when there is none,
		// after the issue state is put where the path is, so the step loop carries the path on.
		static EEBlockHeader* ContinuePath(EEBlockHeader& prev, u32 pc)
		{
			EEBlockHeader* const link = prev.fallthrough_link;
			if (pc == prev.fallthrough_pc && link != &s_unlinked[0] && s_path_prev[HeaderId(*link)] == HeaderId(prev) &&
				IsCurrent(*link, pc))
				return link;

			R5900::Issue::State entry;
			PathStateAfter(prev, entry);
			if (pc == prev.fallthrough_pc && s_pool_cursor + kMaxBlockPoolSlots <= POOL_CAPACITY &&
				s_header_cursor != BLOCK_CACHE_SIZE &&
				std::find(s_chain_barriers.begin(), s_chain_barriers.end(), pc) == s_chain_barriers.end())
			{
				EEBlockHeader* const hdr = &s_ee_blocks[s_header_cursor];
				*hdr = {.start_pc = pc, .tape = s_stop_tape};
				s_path_prev[s_header_cursor++] = HeaderId(prev);
				if (BuildBlock(*hdr, pc, &entry) && ((hdr->flags & BLOCK_FLAG_ENDS_ISSUE_PATH) != 0 || hdr->goes_on))
				{
					prev.fallthrough_link = hdr;
					return hdr;
				}
				Drop(*hdr);
			}
			IntSetIssueState(entry);
			return nullptr;
		}
	}

	bool PathEntryState(const EEBlockHeader& block, R5900::Issue::State& state)
	{
		const u16 prev = s_path_prev[HeaderId(block)];
		if (prev == 0)
			return false;
		PathStateAfter(s_ee_blocks[prev], state);
		return true;
	}

	void SettlePathGoesOn()
	{
		if (EEBlockHeader* const prev = std::exchange(s_goes_on, nullptr)) [[unlikely]]
		{
			R5900::Issue::State state;
			PathStateAfter(*prev, state);
			IntSetIssueState(state);
		}
	}

	EEBlockHeader* LookupOrBuildEEBlock(u32 pc)
	{
		if (!IsCacheEnabled())
		{
			SettlePathGoesOn();
			return nullptr;
		}

		if (EEBlockHeader* const prev = s_goes_on) [[unlikely]]
		{
			s_goes_on = nullptr;
			if (EEBlockHeader* const next = ContinuePath(*prev, pc))
				return next;
		}

		if (IsCacheOutdated()) [[unlikely]]
			ResetEEBlockCache();

		EEBlockHeader* hdr = FindBlock(pc);
		if (hdr && IsCurrent(*hdr, pc)) [[likely]]
			return hdr;

		if (s_pool_cursor + kMaxBlockPoolSlots > POOL_CAPACITY || s_header_cursor == BLOCK_CACHE_SIZE) [[unlikely]]
		{
			ResetEEBlockCache();
			hdr = nullptr;
		}
		if (!hdr)
		{
			u32& first = s_block_index[GetCacheIndex(pc)];
			hdr = &s_ee_blocks[s_header_cursor];
			*hdr = {.start_pc = pc, .tape = s_stop_tape, .hash_next = first};
			s_path_prev[s_header_cursor] = 0;
			first = s_header_cursor++;
		}

#ifdef PCSX2_RECOMPILER_TESTS
		const u64 classifies = R5900::Issue::ClassifyCountForTest();
#endif
		if (!BuildBlock(*hdr, pc))
			return nullptr;
#ifdef PCSX2_RECOMPILER_TESTS
		s_build_classifies += R5900::Issue::ClassifyCountForTest() - classifies;
		s_built_words += hdr->instruction_count + ((hdr->flags & BLOCK_FLAG_HAS_CACHED_DELAY) ? 1u : 0u);
#endif

		return hdr;
	}

	u32 ExecuteEEBlockTape(
		EEBlockHeader& block, u32* cpu_block_cycles, u32 eighths, u32* last_branch_to
#ifdef PCSX2_RECOMPILER_TESTS
		, u32 park_pc, u32 chain_budget
#endif
	)
	{
		EeExecCtx ctx{};
		ctx.vmap = vtlb_private::vtlbdata.vmap;
		ctx.codePages = g_ee_code_pages;
		ctx.cpuBlockCycles = cpu_block_cycles;
		ctx.lastBranchToPtr = last_branch_to;
		ctx.eighths = eighths;
		ctx.lastBranchTo = *last_branch_to;
		ctx.waitLoopEnabled = (Cpu == &intCpu && EmuConfig.Speedhacks.WaitLoop) ? 1u : 0u;
#ifdef PCSX2_RECOMPILER_TESTS
		ctx.parkPc = park_pc;
		ctx.chainBudget = chain_budget;
		ctx.chainedBlocks = 0;
#endif

		const EeTapeOp* op = &g_ee_pool_tape[block.pool_offset];
		u64 br = kTestEvent;
		s64 rem = OwedCycles(*ctx.cpuBlockCycles);
		GPR_reg* const gpr = cpuRegs.GPR.r;
		const uptr ram = reinterpret_cast<uptr>(eeMem->Main);
#if EE_TAPE_DIRECT_THREADED
		op->fn(op, gpr, ram, &ctx, &block, br, rem, LateBy(), 0, ArgOf(op));
#else
		EEBlockHeader* blk = &block;
		s64 late = LateBy();
		u64 v = 0;
		while (op)
			op = op->fn(op, gpr, ram, &ctx, blk, br, rem, late, v, ArgOf(op));
#endif
		*last_branch_to = ctx.lastBranchTo;
#ifdef PCSX2_RECOMPILER_TESTS
		return 1u + ctx.chainedBlocks;
#else
		return 1u;
#endif
	}

	void ResetEEBlockCache()
	{
		SettlePathGoesOn();
		s_last_skip_mpeg = CHECK_SKIPMPEGHACK;
		s_cost_mode = CostMode();
		s_last_fprs_relocated = g_eeFprSlotsRelocated;
#if VU_NEON_INTERP
		s_fpcr_chops = VuNeonInterp::IsHostChopZero();
#endif
		s_ram_linear = IsRamLinear();
		s_profile.fill({});
		for (u32 id = 1; id < s_header_cursor; ++id)
			Drop(s_ee_blocks[id]);
		s_page_blocks.fill(0);
		s_pool_cursor = 0;
		s_header_cursor = 1;
		s_block_index.fill(0);
		std::memset(g_ee_code_pages, 0, sizeof(g_ee_code_pages));
		s_code_lines.fill(0);
		g_active_block_invalidated = true;
#ifdef PCSX2_RECOMPILER_TESTS
		s_tape_specialized_ops = 0;
		s_tape_chain_count = 0;
		s_tape_fused_ops = 0;
		s_tape_mmi_ops = 0;
		s_tape_cop2_ops = 0;
		s_tape_cop2_transfer_ops = 0;
		s_tape_run_ops = 0;
		s_tape_fpu_ops = 0;
#endif
	}

	void SetChainBarrierPcs(const std::array<u32, 4>& pcs)
	{
		if (pcs == s_chain_barriers)
			return;
		for (const u32 pc : s_chain_barriers)
		{
			if (EEBlockHeader* const hdr = FindBlock(pc))
			{
				hdr->flags &= ~BLOCK_FLAG_NO_CHAIN_IN;
				SetEntry(*hdr);
			}
		}
		s_chain_barriers = pcs;
		for (const u32 pc : pcs)
		{
			if (EEBlockHeader* const hdr = FindBlock(pc))
			{
				hdr->flags |= BLOCK_FLAG_NO_CHAIN_IN;
				SetEntry(*hdr);
			}
		}
		// FindBlock does not see the blocks that carry a path on.
		for (u32 id = 1; id < s_header_cursor; ++id)
		{
			EEBlockHeader& hdr = s_ee_blocks[id];
			if (s_path_prev[id] != 0 && std::find(pcs.begin(), pcs.end(), hdr.start_pc) != pcs.end())
				Drop(hdr);
		}
	}

	__noinline void OnCodePageWritten(u32 phys_page)
	{
		for (u32 id = std::exchange(s_page_blocks[phys_page], 0u); id != 0 && id != kLastOfPage;)
		{
			EEBlockHeader& hdr = s_ee_blocks[id];
			if (hdr.state == BLOCK_CURRENT)
				hdr.state = BLOCK_STALE;
			hdr.tape = s_stop_tape;
			id = std::exchange(hdr.page_next, 0u);
		}

		g_ee_code_pages[phys_page] = 0;
		s_code_lines[phys_page] = 0;
		if (g_active_block_phys_page == phys_page) [[unlikely]]
			g_active_block_invalidated = true;
	}

	void OnCodeWritten(uptr offset, u32 bytes)
	{
		const u32 page = static_cast<u32>(offset >> 12);
		if ((s_code_lines[page] & LinesOf(static_cast<u32>(offset & 0xFFFu), bytes)) != 0)
			OnCodePageWritten(page);
	}

	void InvalidateHostRange(const void* host_ptr, u32 byte_size)
	{
		if (!host_ptr || byte_size == 0 || !eeMem)
			return;

		const uptr base = reinterpret_cast<uptr>(eeMem->Main);
		const uptr ptr = reinterpret_cast<uptr>(host_ptr);
		const uptr start_off = ptr - base;
		if (start_off >= kTrackedRamBytes)
			return;

		const uptr clamped_bytes = std::min<uptr>(byte_size, kTrackedRamBytes - start_off);
		const u32 first_page = static_cast<u32>(start_off >> 12);
		const u32 last_page = static_cast<u32>((start_off + clamped_bytes - 1) >> 12);

		if ((last_page - first_page) >= kResetPages)
		{
			ResetEEBlockCache();
			return;
		}

		for (u32 page = first_page; page <= last_page; ++page)
		{
			if (g_ee_code_pages[page] == 0)
				continue;
			const uptr from = std::max<uptr>(start_off, static_cast<uptr>(page) << 12);
			OnCodeWritten(from, static_cast<u32>(std::min<uptr>(start_off + clamped_bytes - from, 0x1000u)));
		}
	}

	void OnMapChanged(u32 vaddr, u32 size)
	{
		if (vaddr < Ps2MemSize::MainRam && IsRamLinear() != s_ram_linear)
			ResetEEBlockCache();
		else
			InvalidateEEBlockCache(vaddr, size >> 2);
	}

	void InvalidateEEBlockCache(u32 address, u32 size_in_words)
	{
		if (size_in_words == 0)
			return;

		if (size_in_words >= kResetWords)
		{
			ResetEEBlockCache();
			return;
		}

		const u64 clear_start = address;
		const u64 clear_end = clear_start + (static_cast<u64>(size_in_words) * sizeof(u32));
		if (clear_end > (static_cast<u64>(std::numeric_limits<u32>::max()) + 1))
		{
			ResetEEBlockCache();
			return;
		}

		// A block that carries a path on is reached from where the path starts, earlier in the same page.
		const u64 lookbehind = BLOCK_INSTRUCTION_CAPACITY * sizeof(u32);
		const u64 candidate_start = std::min<u64>((clear_start > lookbehind) ? (clear_start - lookbehind) : 0, clear_start & ~0xFFFull);
		for (u64 candidate_pc = candidate_start & ~static_cast<u64>(3);
			 candidate_pc < clear_end; candidate_pc += sizeof(u32))
		{
			EEBlockHeader* const found = FindBlock(static_cast<u32>(candidate_pc));
			if (!found || found->state == BLOCK_NONE)
				continue;

			EEBlockHeader& hdr = *found;
			const u64 word_count =
				static_cast<u64>(hdr.instruction_count) +
				((hdr.flags & BLOCK_FLAG_HAS_CACHED_DELAY) ? 1u : 0u);
			const u64 block_start = hdr.start_pc;
			const u64 block_end = block_start + (word_count * sizeof(u32));
			if (clear_start < block_end && block_start < clear_end)
			{
				Drop(hdr);
				if (hdr.phys_page == g_active_block_phys_page && g_active_block_phys_page != kNoActiveBlock)
					g_active_block_invalidated = true;
			}
			for (EEBlockHeader* b = &hdr; b->goes_on;)
			{
				EEBlockHeader* const next = b->fallthrough_link;
				if (next == &s_unlinked[0] || s_path_prev[HeaderId(*next)] != HeaderId(*b))
					break;
				const u64 next_end = static_cast<u64>(next->start_pc) +
									 ((next->instruction_count + ((next->flags & BLOCK_FLAG_HAS_CACHED_DELAY) ? 1u : 0u)) * sizeof(u32));
				if (clear_start < next_end && next->start_pc < clear_end)
				{
					Drop(*next);
					if (next->phys_page == g_active_block_phys_page && g_active_block_phys_page != kNoActiveBlock)
						g_active_block_invalidated = true;
				}
				b = next;
			}
		}
	}

#ifdef PCSX2_RECOMPILER_TESTS
	void SetStepForTest(bool step)
	{
		s_step_for_test = step;
	}

	bool IsCacheEnabledForTest()
	{
		return IsCacheEnabled();
	}

	u64 GetTapeSpecializedOpCountForTest()
	{
		return s_tape_specialized_ops;
	}

	u64 GetTapeChainCountForTest()
	{
		return s_tape_chain_count;
	}

	u64 GetTapeFusedOpCountForTest()
	{
		return s_tape_fused_ops;
	}

	u64 GetTapeMmiOpCountForTest()
	{
		return s_tape_mmi_ops;
	}

	u64 GetTapeCop2MacroOpCountForTest()
	{
		return s_tape_cop2_ops;
	}

	u64 GetTapeCop2TransferOpCountForTest()
	{
		return s_tape_cop2_transfer_ops;
	}

	u64 GetTapeRunOpCountForTest()
	{
		return s_tape_run_ops;
	}

	u64 GetTapeFpuOpCountForTest()
	{
		return s_tape_fpu_ops;
	}

	u64 GetBlockBuildCountForTest()
	{
		return s_block_builds;
	}

	u64 GetBuiltWordCountForTest()
	{
		return s_built_words;
	}

	u64 GetBuildClassifyCountForTest()
	{
		return s_build_classifies;
	}

	u64 GetSpinSkipCountForTest()
	{
		return s_spin_skips;
	}
#endif
}
