// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "MemoryTypes.h"
#include "common/Pcsx2Defs.h"

#include <array>

union GPR_reg;
namespace R5900::Issue
{
	struct State;
}

namespace vtlb_private
{
	struct VTLBVirtual;
}

#if defined(__clang__) && (defined(__aarch64__) || defined(_M_ARM64))
#if __has_attribute(preserve_none)
#define EE_TAPE_CC __attribute__((preserve_none))
#else
#define EE_TAPE_CC
#endif
#define EE_TAPE_MUSTTAIL [[clang::musttail]]
#define EE_TAPE_DIRECT_THREADED 1
#else
#define EE_TAPE_CC
#define EE_TAPE_MUSTTAIL
#define EE_TAPE_DIRECT_THREADED 0
#endif

namespace NoJITImprovements
{
	static constexpr u32 BLOCK_INSTRUCTION_CAPACITY = 192;
	static constexpr u32 BLOCK_CACHE_SIZE = 65536;
	static constexpr u32 POOL_CAPACITY = 524288;
	static constexpr u32 kTrackedRamBytes = Ps2MemSize::TotalRam + Ps2MemSize::Scratch;
	static constexpr u32 kTrackedPageCount = kTrackedRamBytes >> 12;
	static constexpr u32 kRomPageSentinel = 0xFFFFFFFFu;
	static constexpr u32 kNoActiveBlock = 0xFFFFFFFEu;

	using EEInterpretFn = void (*)();

	struct EeTapeOp;
	struct EeExecCtx;
	struct EEBlockHeader;

#if EE_TAPE_DIRECT_THREADED
#define EE_ARGS \
	const EeTapeOp *op, GPR_reg *gpr, uptr ram, EeExecCtx *ctx, EEBlockHeader *blk, u64 br, s64 rem, s64 late, u64 v, u64 arg
	using EeTapeFn = void EE_TAPE_CC (*)(EE_ARGS);
#else
#define EE_ARGS \
	const EeTapeOp *op, GPR_reg *gpr, uptr ram, EeExecCtx *ctx, EEBlockHeader *&blk, u64 &br, s64 &rem, s64 &late, u64 &v, u64 arg
	using EeTapeFn = const EeTapeOp* (*)(EE_ARGS);
#endif

	struct EeTapeOp
	{
		EeTapeFn fn = nullptr;
		u8 rd = 0;
		u8 rs = 0;
		u8 rt = 0;
		u8 meta = 0;
		u32 imm = 0;
	};
	static_assert(sizeof(EeTapeOp) == 16);

	enum EEBlockFlags : u8
	{
		BLOCK_FLAG_ENDS_WITH_BRANCH = 1u << 0,
		BLOCK_FLAG_IS_LIKELY_BRANCH = 1u << 1,
		BLOCK_FLAG_HAS_CACHED_DELAY = 1u << 2,
		BLOCK_FLAG_ENDS_ISSUE_PATH = 1u << 3,
		BLOCK_FLAG_MAY_WAITLOOP = 1u << 4,
		BLOCK_FLAG_NO_CHAIN_IN = 1u << 5,
		// Only ALU ops, branches, jumps and loads: a lap of such blocks changes nothing but GPRs and the cycle.
		BLOCK_FLAG_PURE = 1u << 6,
		BLOCK_FLAG_COUNTDOWN = 1u << 7, // addiu r, r, -1 and NOPs, closed by bne r, $zero back to the block's start
	};

	enum BlockState : u8
	{
		BLOCK_NONE,
		BLOCK_STALE, // its page was written: usable again once its words turn out the same
		BLOCK_CURRENT,
	};

	struct alignas(64) EEBlockHeader
	{
		u32 start_pc = 0;
		u32 phys_page = 0;
		const EeTapeOp* tape = nullptr; // where the tape enters the block: at its own ops, or at one that stops
		u32 page_next = 0; // the next block of the page's list, or 0 when this one is in none
		u32 pool_offset = 0;
		u16 taken_cost = 0; // the whole block in cycles
		u16 not_taken_cost = 0; // in a block without a branch: the fall-through's
		u32 hash_next = 0;
		u8 instruction_count = 0;
		u8 flags = 0;
		u8 spin_misses : 7 = 0;
		u8 goes_on : 1 = 0; // stops at the capacity with its issue path open, which fallthrough_link carries on
		u8 skip_mpeg : 1 = 0;
		u8 state : 2 = 0; // BLOCK_NONE, or whether its page was written since it was built
		u16 taken_charge = 0; // the costs at the EE cycle rate, for a path that owes nothing yet
		u16 not_taken_charge = 0;
		EEBlockHeader* taken_link = nullptr;
		EEBlockHeader* fallthrough_link = nullptr;
		u32 taken_pc = 0;
		u32 fallthrough_pc = 0;

		static u32 Eighths(u16 cost) { return cost * 8u; }
	};
	static_assert(sizeof(EEBlockHeader) == 64);

	// Takes the whole cycles out of raw, in eighths, scaled by the EE cycle rate. At least 1.
	static __fi u32 ScaleBlockCycles(u32& raw, s8 cyclerate)
	{
		u32 scale_cycles = 0;

		if (cyclerate == 0 || raw <= 40 || cyclerate < -99 || cyclerate > 3)
			scale_cycles = raw >> 3;

		else if (cyclerate > 1)
			scale_cycles = raw >> (2 + cyclerate);

		else if (cyclerate == 1)
			scale_cycles = (raw >> 3) / 1.3f; // Adds a mild 30% increase in clockspeed for value 1.

		else if (cyclerate == -1) // the mildest value.
			// These values were manually tuned to yield mild speedup with high compatibility
			scale_cycles = (raw <= 80 || raw > 168 ? 5 : 7) * raw / 32;

		else
			scale_cycles = ((5 + (-2 * (cyclerate + 1))) * raw) >> 5;

		raw &= (cyclerate > 1) ? (0x1 << (cyclerate + 2)) - 1 : 0x7;
		return (scale_cycles < 1) ? 1 : scale_cycles;
	}

	struct EeExecCtx
	{
		const vtlb_private::VTLBVirtual* vmap = nullptr;
		const u8* codePages = nullptr;
		u32* cpuBlockCycles = nullptr;
		u32* lastBranchToPtr = nullptr;
		u32 eighths = 0;
		u32 lastBranchTo = 0;
		u8 waitLoopEnabled = 0;
#ifdef PCSX2_RECOMPILER_TESTS
		u32 parkPc = 0xFFFFFFFFu;
		u32 chainBudget = 0xFFFFFFFFu;
		u32 chainedBlocks = 0;
#endif
	};

	struct DeferredIssue
	{
		const EEBlockHeader* block = nullptr;
		u32 count = 0;
		bool delay_ran = false;
		u32 eighths = 0;
	};

	alignas(64) extern u8 g_ee_code_pages[kTrackedPageCount];
	extern u32 g_ee_pool_code[POOL_CAPACITY];
	// The issue model's running total after each word of a block, its cached delay word included.
	extern u16 g_ee_pool_prefix[POOL_CAPACITY];
	extern EEInterpretFn g_ee_pool_fn[POOL_CAPACITY];
	alignas(64) extern EeTapeOp g_ee_pool_tape[POOL_CAPACITY];
	extern u32 g_active_block_phys_page;
	extern bool g_active_block_invalidated;
	extern DeferredIssue g_deferred;
	extern bool g_branch_handled;

	EEBlockHeader* LookupOrBuildEEBlock(u32 pc);
	u32 ExecuteEEBlockTape(
		EEBlockHeader& block, u32* cpu_block_cycles, u32 eighths, u32* last_branch_to
#ifdef PCSX2_RECOMPILER_TESTS
		, u32 park_pc = 0xFFFFFFFFu, u32 chain_budget = 0xFFFFFFFFu
#endif
	);
	void ResetEEBlockCache();
	// Blocks starting at these PCs are entered only from the dispatcher, where the boot hooks run.
	void SetChainBarrierPcs(const std::array<u32, 4>& pcs);
	void OnMapChanged(u32 vaddr, u32 size); // after any change to the page table
	void InvalidateEEBlockCache(u32 address, u32 size_in_words);
	void OnCodePageWritten(u32 phys_page);
	void OnCodeWritten(uptr offset, u32 bytes); // up to the page's end
	void InvalidateHostRange(const void* host_ptr, u32 byte_size);

	bool PathEntryState(const EEBlockHeader& block, R5900::Issue::State& state);
	void SettlePathGoesOn();

	void IntMaterializeIssue();
	bool IntIsPathStart(); // no instruction of an issue path has run
	void IntSetIssueState(const R5900::Issue::State& state);
	void IntIssueEndPathForTarget(u32 target);
	void IntFinishTakenBranch(u32 target);

	static __fi bool IsSceMpegIsEndPattern(u32 w0, u32 w1, u32 w2)
	{
		return w1 == 0x03e00008u && (w0 & 0xffe0ffffu) == 0x8c800040u &&
			   w2 == (0x8c020000u | ((w0 & 0x1f0000u) << 5));
	}

	static __fi void NotifyHostWrite(uptr host_ptr, u32 bytes)
	{
		const uptr offset = host_ptr - reinterpret_cast<uptr>(eeMem);
		if (offset < kTrackedRamBytes) [[likely]]
		{
			const u32 page = static_cast<u32>(offset >> 12);
			if (g_ee_code_pages[page] != 0) [[unlikely]]
				OnCodeWritten(offset, bytes);
		}
	}

	static __fi void NotifyHostWrite128(uptr host_ptr, u32 addr)
	{
		NotifyHostWrite(host_ptr, 16);
		if ((addr & 0xFFFu) > 0xFF0u) [[unlikely]]
			NotifyHostWrite(host_ptr + 15, 1);
	}

	static __fi void BeginActiveBlock(u32 phys_page)
	{
		g_active_block_phys_page = phys_page;
		g_active_block_invalidated = false;
	}

	static __fi void ClearActiveBlock()
	{
		g_active_block_phys_page = kNoActiveBlock;
		g_active_block_invalidated = false;
	}

	static __fi bool ConsumeActiveBlockInvalidated()
	{
		if (!g_active_block_invalidated) [[likely]]
			return false;
		g_active_block_invalidated = false;
		return true;
	}

#ifdef PCSX2_RECOMPILER_TESTS
	void SetStepForTest(bool step); // run the plain interpreter in place of the tape
	bool IsCacheEnabledForTest();
	u64 GetTapeSpecializedOpCountForTest();
	u64 GetTapeChainCountForTest();
	u64 GetTapeFusedOpCountForTest();
	u64 GetTapeMmiOpCountForTest();
	u64 GetTapeCop2MacroOpCountForTest();
	// LQC2, SQC2 and the COP2 transfers built into their own tape ops.
	u64 GetTapeCop2TransferOpCountForTest();
	u64 GetTapeRunOpCountForTest();
	u64 GetTapeFpuOpCountForTest();
	u64 GetBlockBuildCountForTest();
	u64 GetSpinSkipCountForTest();
	// Words of the blocks built (body and cached delay slot), and the issue model's Classify calls made building them.
	u64 GetBuiltWordCountForTest();
	u64 GetBuildClassifyCountForTest();
#endif
}
