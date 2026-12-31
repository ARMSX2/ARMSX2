// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "Common.h"
#include "VuCachedInterp.h"

#include "Config.h"
#include "EeFpuModel.h"
#include "MTVU.h"
#include "VU.h"
#include "VUmicro.h"
#include "VUops.h"
#include "VuEfuModel.h"
#include "VuNeonInterp.h"
#include "arm64/VuPackedAdd.h"
#include "arm64/vuaot/VuAotDecode.h"
#include "arm64/vuaot/VuAotPipe.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <memory>
#include <unordered_map>
#include <utility>
#include <vector>

// Runs VU programs as tapes, without generating code.
//
// The stepping interpreter (VU0microInterp.cpp, VU1microInterp.cpp) decodes a pair of instructions and looks at the pipes
// each time it runs. Here vuaot::PipeAnalyzer, which follows microVU's analysis, settles the stalls and the flag, Q and P
// instances of a whole block once. The block becomes a tape: a list of VuTapeOps, each a pointer to a handler and its
// operands, ending in one that picks the next block. With clang on arm64 every handler jumps to the next one (musttail)
// and keeps the state in registers. Elsewhere a loop in Run() calls them. The VU_* macros below hide the difference.
//
// Flags: as in microVU, status, MAC and clip have four instances each, here in rings in VuExecCtx. An FMAC writes the
// instance the analysis gave it, a flag instruction reads the one that is current at its cycle, and a block's end puts
// them in the order the next block expects. Flags nothing reads are not made (DropUnreadFlags). The sticky flags go from
// handler to handler in a vector; while sticky Z and S are set, blocks run in a version that adds neither (stickySet).
//
// Prepared ft: what the PS2's multiplier loses depends on a few bits of ft. An op of its own works that out (FtParts),
// and the FMACs after it share it until the register is written (PreparedFt).
//
// Fast VU1 Math (vu1FastMath) has its own handlers with the host's rounding. Only the adds that pack an integer into a
// float (VuPackedAdd.h) keep the PS2 adder's guard bit.
//
// Cuts: a run has an exact number of cycles and a block only runs whole. VU0's runs are often shorter than a block, so a
// block that was refused a few times gets tapes of only its first pairs, the cuts (FitBlock).
//
// A write to micro memory sets aside the blocks whose code it touches (Clear). One comes back if its words turn out the
// same, else the block is compiled again. A reset, a loaded state, a changed setting or a full arena drops them all.
//
// What a tape does not do, such as a branch in a delay slot, an M bit (scalarFallback) or a D or T stop that is turned
// on (hasDTBit), it leaves to the stepping interpreter: Execute() returns early and the caller steps on.
//
// The speed profile knows these functions by name and shape: train it again (tools/train-pgo.sh) after changing one.

namespace VuCachedInterp
{
namespace
{
using VuNeonInterp::FlagLanes;
using VuNeonInterp::FtParts;
using VuNeonInterp::Vec;
using vuaot::FmacKind;
using vuaot::LOp;

// What an FMAC handler does with its flags: nothing, OR them into the sticky vector, or also store the instances it writes.
enum : int
{
	kFlagsNone,
	kFlagsSticky,
	kFlagsFull,
	// The last two where sticky Z and S are set already: a fast FMAC raises no other sticky flag.
	kFlagsStickySet,
	kFlagsFullSet,
};

#if defined(__clang__) && (defined(__aarch64__) || defined(_M_ARM64))
#if __has_attribute(preserve_none)
#define VU_TAPE_CC __attribute__((preserve_none))
#else
#define VU_TAPE_CC
#endif
#define VU_TAPE_MUSTTAIL [[clang::musttail]]
#define VU_TAPE_DIRECT_THREADED 1
#else
#define VU_TAPE_CC
#define VU_TAPE_MUSTTAIL
#define VU_TAPE_DIRECT_THREADED 0
#endif

struct VuTapeOp;
struct VuTapeBlock;
struct VuExecCtx;

// What the handlers hand on in vector registers, next to the prepared ft. A stop writes ACC and sticky back.
struct VuVecs
{
	Vec acc;
	FlagLanes sticky; // of the newest status instance
	Vec signZero; // 0x80000001, the flags a fast FMAC can raise
	Vec shortScale; // PrepareShortScale of the prepared ft
};

#if VU_TAPE_DIRECT_THREADED
#define VU_ARGS VuExecCtx *ctx, const VuTapeOp *op, VURegs *vu, u8 *mem, s64 left, u64 taken, VuVecs vec, FtParts parts
using VuTapeFn = void VU_TAPE_CC (*)(VU_ARGS);
#define VU_RET_TYPE void VU_TAPE_CC
#define VU_NEXT() \
	do \
	{ \
		const VuTapeOp* nextOp = op + 1; \
		VU_TAPE_MUSTTAIL return nextOp->fn(ctx, nextOp, vu, mem, left, taken, vec, parts); \
	} while (0)
#define VU_CHAIN(blk) \
	do \
	{ \
		const VuTapeOp* nextOp = (blk)->ops; \
		VU_TAPE_MUSTTAIL return nextOp->fn(ctx, nextOp, vu, mem, left, taken, vec, parts); \
	} while (0)
#define VU_STOP() \
	do \
	{ \
		SaveVecs(ctx, vu, vec); \
		ctx->blockStartCycle = ctx->endCycle - left; \
		return; \
	} while (0)
#define VU_TAIL(fn) VU_TAPE_MUSTTAIL return fn(ctx, op, vu, mem, left, taken, vec, parts)
// A handler whose successor is known when it is built ends in a direct branch.
#define VU_NEXT_TO(Next) \
	do \
	{ \
		if constexpr (Next != nullptr) \
		{ \
			VU_TAPE_MUSTTAIL return Next(ctx, op + 1, vu, mem, left, taken, vec, parts); \
		} \
		else \
		{ \
			VU_NEXT(); \
		} \
	} while (0)
#else
#define VU_ARGS VuExecCtx *ctx, const VuTapeOp *op, VURegs *vu, u8 *&mem, s64 &left, u64 &taken, VuVecs &vec, FtParts &parts
using VuTapeFn = const VuTapeOp* (*)(VU_ARGS);
#define VU_RET_TYPE const VuTapeOp*
#define VU_NEXT() return op + 1
#define VU_CHAIN(blk) return (blk)->ops
#define VU_STOP() \
	do \
	{ \
		SaveVecs(ctx, vu, vec); \
		ctx->blockStartCycle = ctx->endCycle - left; \
		return nullptr; \
	} while (0)
#define VU_TAIL(fn) return fn(ctx, op, vu, mem, left, taken, vec, parts)
#define VU_NEXT_TO(Next) return op + 1
#endif

// Packed flag bits in VuTapeOp::flags for FMAC ops.
constexpr u8 kFlagDoS = 0x40u;
constexpr u8 kFlagDoM = 0x80u;
// Packed flag bits in VuTapeOp::flags for lower ops.
constexpr u8 kFlagBackupVI = 0x04u;
constexpr u8 kFlagMemReadIs = 0x01u;
constexpr u8 kFlagMemReadIt = 0x02u;

struct VuTapeOp
{
	VuTapeFn fn = nullptr;
	u8 fs = 0;
	u8 ft = 0;
	u8 fd = 0;
	u8 mask = 0;
	u8 flags = 0;
	u8 extra = 0;
	union
	{
		u16 pairCyc = 0;
		u16 ftOffset; // FMACs: a broadcast ft, in bytes from VURegs, or kFtQ plus the Q lane
	};
	union
	{
		struct
		{
			u32 imm;
			u32 aux;
		};
		s16 lanes[4] = {}; // FMACs: the mask, -1 for an active lane
		u16 vi[4]; // integer ops: the result, the first operand, the second or an immediate
	};
};
static_assert(sizeof(VuTapeOp) == 24, "VuTapeOp must stay 24 bytes");

constexpr u16 kFtQ = 0xFFFEu;

enum class StopReason : u8
{
	None = 0,
	EBit,
};

// What a block leaves in the FMAC and integer load pipes: entry d - 1 is done d cycles after the block.
struct EndPipes
{
	struct
	{
		u8 reg0, mask0, reg1, mask1;
	} vf[4];
	u16 vi[4];
};

// Lines of micro memory (64 bytes) as they were, in line order.
struct MicroLines
{
	u64 mask[4] = {};
	std::unique_ptr<u8[]> src;

	__fi bool Match(const u8* micro) const
	{
		const u8* at = src.get();
		for (u32 i = 0; i < 4; i++)
		{
			for (u64 bits = mask[i]; bits; bits &= bits - 1u, at += 64)
			{
				if (std::memcmp(at, micro + (i * 64u + static_cast<u32>(std::countr_zero(bits))) * 64u, 64u) != 0)
					return false;
			}
		}
		return true;
	}

	// The lines in which wordMask, a byte for every word, marks one, but for those that other has.
	void Keep(const u8* wordMask, const u8* micro, u32 memSize, const MicroLines* other = nullptr)
	{
		u32 count = 0;
		std::fill_n(mask, 4, 0);
		for (u32 line = 0; line < memSize / 64u; line++)
		{
			u64 words[2];
			std::memcpy(words, wordMask + line * 16u, sizeof(words));
			if ((words[0] | words[1]) && !(other && ((other->mask[line >> 6] >> (line & 63u)) & 1u)))
			{
				mask[line >> 6] |= UINT64_C(1) << (line & 63u);
				count++;
			}
		}
		src = std::make_unique<u8[]>(count * 64u);
		u8* to = src.get();
		for (u32 i = 0; i < 4; i++)
		{
			for (u64 bits = mask[i]; bits; bits &= bits - 1u, to += 64)
				std::memcpy(to, micro + (i * 64u + static_cast<u32>(std::countr_zero(bits))) * 64u, 64u);
		}
	}
};

// What a block end reads comes first, so that it shares one cache line.
struct alignas(64) VuTapeBlock
{
	VuTapeOp* ops = nullptr;
	u32 startPC = 0;
	u32 cycles = 0;
	// The blocks that follow, once known. Only blocks the tape can run are linked; a jump keeps its last two targets.
	VuTapeBlock* takenLink = nullptr;
	VuTapeBlock* fallLink = nullptr;
	u8 qLane = 0;
	u8 pLane = 0;
	u8 remapMask = 0;
	u8 oldFlags = 0; // rings (1 status, 2 MAC, 4 clip) whose entry slots 0 to 2 the block reads
	u8 sOrder[4] = {0, 1, 2, 3};
	u8 mOrder[4] = {0, 1, 2, 3};
	u8 cOrder[4] = {0, 1, 2, 3};
	vuaot::PipeState entry;
	vuaot::PipeState end;
	EndPipes endPipes = {};
	VuTapeBlock* nextInBucket = nullptr;
	u32 takenPC = 0;
	u32 fallPC = 0;
	u32 endTPC = 0;
	MicroLines source; // what it was compiled from: a cleared block comes back only if it matches
	u8 endKind = 0;
	bool stickySet = false; // compiled for sticky Z and S set, in every status instance
	bool endStickySet = false;
	u8 ebitFS = 0;
	u8 ebitFM = 0;
	u8 ebitFC = 0;
	u8 ebitQInst = 0;
	u8 ebitPInst = 0;
	u8 ebitEndQRem = 0;
	u8 ebitEndPRem = 0;
	bool ebitDivFlush = false;
	bool hasDTBit = false;
	bool scalarFallback = false;
	bool invalid = false;
	// VU0: the block's first pairs alone, by length, for a slice too short for all of it. See FitBlock.
	u8 refusals = 0;
	u32 pairs = 0;
	std::vector<VuTapeBlock*> cuts;
	std::vector<u32> packedAdds; // the pairs whose add packs an integer, with vu1FastMath
	u32 sumsAtEnd = 0; // the VF registers that may hold one of the block's sums at its end
	bool packLimitAtEnd = false; // I holds a packing limit there
	bool packsByCodeAfter = false; // whether PacksDependOnCodeAfter held when packedAdds was found
	MicroLines codeAfter; // the code after the block that packedAdds was last found right for
#ifdef PCSX2_RECOMPILER_TESTS
	u32 prepareFtCount = 0;
#endif
};
static_assert(offsetof(VuTapeBlock, cOrder) + 4 <= 64, "the block end fields fit one cache line");

// A status register value. Lane 0 of sticky also holds the bits DIV and FSSET set, at their own places (0xFF0).
// Only whole vectors are stored, so that a load of one never waits on a smaller store.
struct StatusInst
{
	FlagLanes sticky;
	FlagLanes mac;
};

struct alignas(16) VuExecCtx
{
	VECTOR vfBackup;
	FlagLanes sticky; // VuVecs::sticky while the tape is stopped
	FlagLanes lastMac;
	FlagLanes macRing[5]; // the last one takes the MAC flags nothing reads
	StatusInst statusRing[4];
	u32 clipRing[4];
	u32 qPipe[2];
	u32 pPipe[2];
	u32 divFlag;
	u32 jumpTarget;
	u32 nextPC;
	u16 viBackup;
	u8 stopReason;
	u8 vuIndex;
	u8 pad[4];
	u64 blockStartCycle;
	u64 endCycle;
	u32 prevResetGen;
	VuTapeBlock* curBlock;
	VuTapeBlock* prevBlock;
	VuTapeBlock* nextBlock; // what runs at nextPC, if known
	bool prevTaken;
};

// VU0's last run, where the tape stopped. The next slice goes on from here.
static struct
{
	VuExecCtx ctx;
	u32 resetGen;
	bool valid;
	bool owed; // VURegs has yet to get its flags, Q and pipes, see SettleVu0
} s_vu0Run;

static bool g_enabled = true;

// ---------------------------------------------------------------------------
//  Inline helpers
// ---------------------------------------------------------------------------

static __fi u32 StatusValue(const StatusInst& s)
{
	return (std::bit_cast<std::array<u32, 4>>(s.sticky)[0] & 0xFF0u) | VuNeonInterp::StatusFromLanes(s.mac) |
	       (VuNeonInterp::StatusFromLanes(s.sticky) << 6);
}

static __fi StatusInst StatusFromValue(u32 status)
{
	return {VuNeonInterp::MakeLanes(status & 0xFF0u, 0u), VuNeonInterp::LanesFromStatus(status)};
}

static __fi FlagLanes WithDivBits(const FlagLanes& sticky, u32 divFlag)
{
	return VuNeonInterp::OrLanes(VuNeonInterp::AndLanes(sticky, VuNeonInterp::MakeLanes(~0x30u, ~0u)),
		VuNeonInterp::MakeLanes(divFlag & 0xC30u, 0u));
}

static __fi void SaveVecs(VuExecCtx* ctx, VURegs* vu, const VuVecs& vec)
{
	std::memcpy(&vu->ACC, &vec.acc, sizeof(vu->ACC));
	ctx->sticky = vec.sticky;
}

static __fi void CommitFlags(VuExecCtx* ctx, VuVecs& vec, const VuTapeOp* op, const VuNeonInterp::FmacFlags& f)
{
	ctx->lastMac = f.mac;
	ctx->macRing[op->extra] = f.mac;
	if (op->flags & kFlagDoS) [[likely]]
	{
		vec.sticky = VuNeonInterp::OrLanes(vec.sticky, f.sticky);
		ctx->statusRing[op->flags & 3u] = {vec.sticky, f.mac};
	}
}

template <bool IsVU1>
static __fi u32* GetVuMemPtr(u8* mem, u32 addr)
{
	if constexpr (IsVU1)
	{
		return reinterpret_cast<u32*>(mem + (addr & 0x3FFFu));
	}
	else
	{
		if (addr & 0x4000u) [[unlikely]]
		{
			if (THREAD_VU1)
				vu1Thread.WaitVU();
			if (((addr & 0x3FFu) >> 4) == VU0_WINDOW_VU1_STATUS_QWORD)
				vuAotNoteOutsideStatusRead();
			return reinterpret_cast<u32*>(reinterpret_cast<u8*>(vuRegs[1].VF) + (addr & 0x3FFu));
		}
		return reinterpret_cast<u32*>(mem + (addr & 0xFFFu));
	}
}

// Puts the flag rings in the order the next block expects. oldFlags is what that block reads: of a ring whose older
// instances it does not read only the newest, slot 3, has to move.
static __fi void ApplyBlockRemap(VuExecCtx* ctx, const VuTapeBlock* blk, u8 oldFlags)
{
	const u8 all = blk->remapMask & oldFlags;
	const StatusInst s3 = ctx->statusRing[blk->sOrder[3]];
	const FlagLanes m3 = ctx->macRing[blk->mOrder[3]];
	const u32 c3 = ctx->clipRing[blk->cOrder[3]];
	if (all & 1u)
	{
		const StatusInst s0 = ctx->statusRing[blk->sOrder[0]];
		const StatusInst s1 = ctx->statusRing[blk->sOrder[1]];
		const StatusInst s2 = ctx->statusRing[blk->sOrder[2]];
		ctx->statusRing[0] = s0;
		ctx->statusRing[1] = s1;
		ctx->statusRing[2] = s2;
	}
	if (all & 2u)
	{
		const FlagLanes m0 = ctx->macRing[blk->mOrder[0]];
		const FlagLanes m1 = ctx->macRing[blk->mOrder[1]];
		const FlagLanes m2 = ctx->macRing[blk->mOrder[2]];
		ctx->macRing[0] = m0;
		ctx->macRing[1] = m1;
		ctx->macRing[2] = m2;
	}
	if (all & 4u)
	{
		const u32 c0 = ctx->clipRing[blk->cOrder[0]];
		const u32 c1 = ctx->clipRing[blk->cOrder[1]];
		const u32 c2 = ctx->clipRing[blk->cOrder[2]];
		ctx->clipRing[0] = c0;
		ctx->clipRing[1] = c1;
		ctx->clipRing[2] = c2;
	}
	ctx->statusRing[3] = s3;
	ctx->macRing[3] = m3;
	ctx->clipRing[3] = c3;
	if (blk->qLane)
		std::swap(ctx->qPipe[0], ctx->qPipe[1]);
	if (blk->pLane)
		std::swap(ctx->pPipe[0], ctx->pPipe[1]);
}

// ---------------------------------------------------------------------------
//  Upper FMAC / ALU direct-threaded handlers
// ---------------------------------------------------------------------------

// Where an FMAC finds its second operand. The Lane forms read the prepared ft.
enum class FtSource
{
	CrossI = -1, // Cross for an op that writes lane w, which multiplies by I
	Reg,
	Cross, // OPMULA and OPMSUB: both operands rotated
	Broadcast,
	Q,
	One, // MADD and MSUB by vf00.w: the accumulator plus or minus fs
	Lane0,
	Lane1,
	Lane2,
	Lane3,
};

static __fi u32 BroadcastFt(const VuExecCtx* ctx, const VuTapeOp* op, const VURegs* vu)
{
	if (op->ftOffset >= kFtQ)
		return ctx->qPipe[op->ftOffset & 1u];
	u32 value;
	std::memcpy(&value, reinterpret_cast<const u8*>(vu) + op->ftOffset, sizeof(value));
	return value;
}

#if VU_NEON_INTERP
// The sign in bit 31 and the zero flag in bit 0; the bits between are left over.
static __fi uint32x4_t SignZero(uint32x4_t val)
{
	return vsriq_n_u32(val, VuNeonInterp::detail::IsZero(val), 31);
}

static __fi uint32x4_t ActiveLanes(const VuTapeOp* op)
{
	return vreinterpretq_u32_s32(vmovl_s16(vld1_s16(op->lanes)));
}

// Stores the result of an FMAC with the flags of a fast one.
template <bool IsAcc, int Flags, bool Full>
static __fi void CommitFast(VuExecCtx* ctx, const VuTapeOp* op, VURegs* vu, VuVecs& vec, uint32x4_t lanes, uint32x4_t res,
	uint32x4_t product, bool accumulate)
{
	if constexpr (Flags == kFlagsFullSet)
	{
		const uint32x4_t mac = vandq_u32(SignZero(res), Full ? vec.signZero : vandq_u32(vec.signZero, lanes));
		CommitFlags(ctx, vec, op, {mac, vdupq_n_u32(0u)});
	}
	else if constexpr (Flags != kFlagsNone && Flags != kFlagsStickySet)
	{
		const uint32x4_t raised = Full ? vec.signZero : vandq_u32(vec.signZero, lanes);
		const uint32x4_t mac = SignZero(res);
		const uint32x4_t sticky = vandq_u32(accumulate ? vorrq_u32(mac, SignZero(product)) : mac, raised);
		if constexpr (Flags == kFlagsSticky)
			vec.sticky = vorrq_u32(vec.sticky, sticky);
		else
			CommitFlags(ctx, vec, op, {accumulate ? vandq_u32(mac, raised) : sticky, sticky});
	}
	if constexpr (IsAcc)
		vec.acc = Full ? res : vbslq_u32(lanes, res, vec.acc);
	else if constexpr (Full)
		vst1q_u32(vu->VF[op->fd].UL, res);
	else if (Flags == kFlagsNone || op->fd)
		vst1q_u32(vu->VF[op->fd].UL, vbslq_u32(lanes, res, vld1q_u32(vu->VF[op->fd].UL)));
}

// vu1FastMath: host fmul and fadd, rounded and flushed by the FPCR, with operands and results clamped to the largest
// finite value as the JIT's clamping does. Guarded: the sum keeps the PS2's guard bit, see Op_FmacGuarded.
template <FmacKind Kind, FtSource Ft, bool Guarded>
static __fi uint32x4_t HostFmacLanes(uint32x4_t a, uint32x4_t b, const FtParts& parts, uint32x4_t acc, uint32x4_t& product)
{
	constexpr bool isSub = Kind == FmacKind::Sub || Kind == FmacKind::Msub;
	const auto clamp = [](uint32x4_t v) {
		const uint32x4_t big = vcgeq_u32(vandq_u32(v, vdupq_n_u32(0x7F800000u)), vdupq_n_u32(0x7F800000u));
		return vbslq_u32(big, vorrq_u32(vandq_u32(v, vdupq_n_u32(0x80000000u)), vdupq_n_u32(0x7F7FFFFFu)), v);
	};
	const auto addSub = [](uint32x4_t x, uint32x4_t y) {
		float32x4_t fx = vreinterpretq_f32_u32(x), fy = vreinterpretq_f32_u32(y);
		if constexpr (Guarded)
			VuNeonInterp::detail::GuardLanes(x, y, fx, fy);
		return vreinterpretq_u32_f32(isSub ? vsubq_f32(fx, fy) : vaddq_f32(fx, fy));
	};
	if constexpr (Ft >= FtSource::Lane0)
		b = vdupq_laneq_u32(parts.b, static_cast<int>(Ft) - static_cast<int>(FtSource::Lane0));
	a = clamp(a);
	if constexpr (Kind == FmacKind::Add || Kind == FmacKind::Sub)
		return product = clamp(addSub(a, clamp(b)));
	if constexpr (Ft == FtSource::One)
	{
		product = a;
		return clamp(addSub(clamp(acc), a));
	}
	product = clamp(vreinterpretq_u32_f32(vmulq_f32(vreinterpretq_f32_u32(a), vreinterpretq_f32_u32(clamp(b)))));
	if constexpr (Kind == FmacKind::Mul)
		return product;
	return clamp(addSub(clamp(acc), product));
}

static __fi void Prepare(VuVecs& vec, FtParts& parts, uint32x4_t b)
{
	parts = VuNeonInterp::detail::PrepareFt(b);
	vec.shortScale = VuNeonInterp::detail::PrepareShortScale(b);
}

template <FmacKind Kind, FtSource Ft, bool Host, bool Guarded = false>
static __fi uint32x4_t FmacLanes(const VuExecCtx* ctx, const VuTapeOp* op, const VURegs* vu, const VuVecs& vec, const FtParts& parts,
	uint32x4_t& product, uint32x4_t& undecided)
{
	using namespace VuNeonInterp::detail;
	constexpr bool isSub = Kind == FmacKind::Sub || Kind == FmacKind::Msub;
	uint32x4_t a = vld1q_u32(vu->VF[op->fs].UL);
	uint32x4_t b = vdupq_n_u32(0u);
	if constexpr (Ft <= FtSource::Cross)
		b = vld1q_u32(vu->VF[op->ft].UL);
	else if constexpr (Ft == FtSource::Broadcast)
		b = vld1q_dup_u32(reinterpret_cast<const u32*>(reinterpret_cast<const u8*>(vu) + op->ftOffset));
	else if constexpr (Ft == FtSource::Q)
		b = vld1q_dup_u32(&ctx->qPipe[op->ftOffset & 1u]);
	if constexpr (Ft == FtSource::Cross || Ft == FtSource::CrossI)
	{
		a = RotateFs(a);
		b = RotateFt(b);
		if constexpr (Ft == FtSource::CrossI)
			b = vld1q_lane_u32(&vu->VI[REG_I].UL, b, 3);
	}
	if constexpr (Host)
	{
		undecided = vdupq_n_u32(0u);
		return HostFmacLanes<Kind, Ft, Guarded>(a, b, parts, vec.acc, product);
	}

	if constexpr (Kind == FmacKind::Add || Kind == FmacKind::Sub)
		return product = AddSubLanes(a, b, isSub, undecided);
	if constexpr (Ft == FtSource::One)
	{
		product = a;
		return AddSubLanes(vec.acc, a, isSub, undecided);
	}
	if constexpr (Ft >= FtSource::Lane0)
		product = MulLanes<static_cast<int>(Ft) - static_cast<int>(FtSource::Lane0)>(a, parts, undecided, vec.shortScale);
	else
		product = MulLanes(a, b, undecided);
	return Kind == FmacKind::Mul ? product : AccumulateLanes(vec.acc, product, isSub, undecided);
}
#endif

// Puts the lanes the fast path leaves undecided through the model. Without NEON that is every lane.
template <FmacKind Kind, FtSource Ft, bool IsAcc, int Flags>
static __noinline VU_RET_TYPE Op_FmacSlow(VU_ARGS)
{
	using Words = std::array<u32, 4>;
	using namespace VuNeonInterp::detail;
	constexpr bool isSub = Kind == FmacKind::Sub || Kind == FmacKind::Msub;
	constexpr bool accumulate = Kind == FmacKind::Madd || Kind == FmacKind::Msub;
	Words a = std::bit_cast<Words>(vu->VF[op->fs]);
	Words b;
	if constexpr (Ft <= FtSource::Cross)
		b = std::bit_cast<Words>(vu->VF[op->ft]);
	else
		b.fill(BroadcastFt(ctx, op, vu));
	if constexpr (Ft == FtSource::Cross || Ft == FtSource::CrossI)
	{
		a = {a[1], a[2], a[0], a[3]};
		b = {b[2], b[0], b[1], vu->VI[REG_I].UL};
	}

	Words res{};
	Words mac{};
	Words sticky{};
	Words redo = {~0u, ~0u, ~0u, ~0u};
#if VU_NEON_INTERP
	uint32x4_t product;
	uint32x4_t undecided;
	const uint32x4_t fast = FmacLanes<Kind, Ft, false>(ctx, op, vu, vec, parts, product, undecided);
	const uint32x4_t fastMac = vandq_u32(SignZero(fast), vec.signZero);
	res = std::bit_cast<Words>(fast);
	mac = std::bit_cast<Words>(fastMac);
	sticky = std::bit_cast<Words>(accumulate ? vorrq_u32(fastMac, vandq_u32(SignZero(product), vec.signZero)) : fastMac);
	redo = std::bit_cast<Words>(undecided);
#endif

	Words acc = std::bit_cast<Words>(vec.acc);
	for (u32 i = 0; i < 4; i++)
	{
		if (!((op->mask >> (3 - i)) & 1u))
		{
			mac[i] = sticky[i] = 0u;
			continue;
		}
		if (redo[i])
		{
			EeFpuModel::Result r;
			sticky[i] = 0u;
			if constexpr (Kind == FmacKind::Add || Kind == FmacKind::Sub)
				r = AddSubLane<VU_NEON_INTERP>(a[i], b[i], isSub);
			else if constexpr (Kind == FmacKind::Mul)
				r = MulLane<VU_NEON_INTERP>(a[i], b[i]);
			else
				r = MaddSubLane<VU_NEON_INTERP>(acc[i], a[i], b[i], isSub, sticky[i]);
			res[i] = r.overflow ? (r.bits | 0x7FFFFFFFu) : r.bits;
			mac[i] = VuNeonInterp::LaneFlags(r);
			sticky[i] |= mac[i];
		}
		if constexpr (IsAcc)
			acc[i] = res[i];
		else if (Flags == kFlagsNone || op->fd)
			vu->VF[op->fd].UL[i] = res[i];
	}

	vec.acc = std::bit_cast<Vec>(acc);
	if constexpr (Flags == kFlagsSticky)
		vec.sticky = VuNeonInterp::OrLanes(vec.sticky, std::bit_cast<FlagLanes>(sticky));
	else if constexpr (Flags == kFlagsFull)
		CommitFlags(ctx, vec, op, {std::bit_cast<FlagLanes>(mac), std::bit_cast<FlagLanes>(sticky)});
	VU_NEXT();
}

// The slow path can raise O and U, so it works with every sticky flag.
constexpr int SlowFlags(int flags)
{
	return flags == kFlagsStickySet ? kFlagsSticky : flags == kFlagsFullSet ? kFlagsFull : flags;
}

// Full: all four lanes, and not into VF0. Prep 1 or 2 first prepares ft as Op_PrepareFt or Op_PrepareFtQI do. Host:
// vu1FastMath, see HostFmacLanes.
template <FmacKind Kind, FtSource Ft, bool IsAcc, int Flags, bool Full, int Prep = 0, bool Host = false>
static VU_RET_TYPE Op_Fmac(VU_ARGS)
{
#if VU_NEON_INTERP
	if constexpr (Prep == 1)
		Prepare(vec, parts, vld1q_u32(vu->VF[op->ft].UL));
	else if constexpr (Prep == 2)
		Prepare(vec, parts, vdupq_n_u32(BroadcastFt(ctx, op, vu)));
	uint32x4_t product;
	uint32x4_t undecided;
	const uint32x4_t res = FmacLanes<Kind, Ft, Host>(ctx, op, vu, vec, parts, product, undecided);
	const uint32x4_t lanes = Full ? vdupq_n_u32(~0u) : ActiveLanes(op);
	if (vmaxvq_u32(Full ? undecided : vandq_u32(undecided, lanes)) != 0u) [[unlikely]]
		VU_TAIL((Op_FmacSlow<Kind, Ft, IsAcc, SlowFlags(Flags)>));
	CommitFast<IsAcc, Flags, Full>(ctx, op, vu, vec, lanes, res, product, Kind == FmacKind::Madd || Kind == FmacKind::Msub);
	VU_NEXT();
#else
	VU_TAIL((Op_FmacSlow<Kind, Ft, IsAcc, SlowFlags(Flags)>));
#endif
}

// vu1FastMath's form of an add that packs an integer into a float (VuPackedAdd.h).
template <FmacKind Kind, FtSource Ft, int Flags, bool Full>
static VU_RET_TYPE Op_FmacGuarded(VU_ARGS)
{
#if VU_NEON_INTERP
	uint32x4_t product;
	uint32x4_t undecided;
	const uint32x4_t res = FmacLanes<Kind, Ft, true, true>(ctx, op, vu, vec, parts, product, undecided);
	const uint32x4_t lanes = Full ? vdupq_n_u32(~0u) : ActiveLanes(op);
	CommitFast<false, Flags, Full>(ctx, op, vu, vec, lanes, res, product, Kind == FmacKind::Madd || Kind == FmacKind::Msub);
	VU_NEXT();
#else
	VU_TAIL((Op_FmacSlow<Kind, Ft, false, SlowFlags(Flags)>));
#endif
}

// fs plus 0.0, which only turns a denormal or -0 into +0.
template <bool IsAcc, int Flags, bool Full>
static VU_RET_TYPE Op_AddZero(VU_ARGS)
{
#if VU_NEON_INTERP
	const uint32x4_t a = vld1q_u32(vu->VF[op->fs].UL);
	const uint32x4_t res = vbicq_u32(a, VuNeonInterp::detail::IsZero(a));
	const uint32x4_t lanes = Full ? vdupq_n_u32(~0u) : ActiveLanes(op);
	CommitFast<IsAcc, Flags, Full>(ctx, op, vu, vec, lanes, res, res, false);
	VU_NEXT();
#else
	VU_TAIL((Op_FmacSlow<FmacKind::Add, FtSource::Broadcast, IsAcc, SlowFlags(Flags)>));
#endif
}

static VU_RET_TYPE Op_PrepareFt(VU_ARGS)
{
#if VU_NEON_INTERP
	Prepare(vec, parts, vld1q_u32(vu->VF[op->ft].UL));
#endif
	VU_NEXT();
}

// Q or I, for all four lanes.
static VU_RET_TYPE Op_PrepareFtQI(VU_ARGS)
{
#if VU_NEON_INTERP
	Prepare(vec, parts, vdupq_n_u32(BroadcastFt(ctx, op, vu)));
#endif
	VU_NEXT();
}

static VU_RET_TYPE Op_Abs(VU_ARGS)
{
	VuNeonInterp::Abs(&vu->VF[op->ft], vu->VF[op->fs], op->mask);
	VU_NEXT();
}

static VU_RET_TYPE Op_MaxReg(VU_ARGS)
{
	VuNeonInterp::Max(&vu->VF[op->fd], vu->VF[op->fs], vu->VF[op->ft], op->mask);
	VU_NEXT();
}

static VU_RET_TYPE Op_MaxBc(VU_ARGS)
{
	VuNeonInterp::MaxBroadcast(&vu->VF[op->fd], vu->VF[op->fs], vu->VF[op->ft].UL[op->extra], op->mask);
	VU_NEXT();
}

static VU_RET_TYPE Op_MaxI(VU_ARGS)
{
	VuNeonInterp::MaxBroadcast(&vu->VF[op->fd], vu->VF[op->fs], vu->VI[REG_I].UL, op->mask);
	VU_NEXT();
}

static VU_RET_TYPE Op_MiniReg(VU_ARGS)
{
	VuNeonInterp::Mini(&vu->VF[op->fd], vu->VF[op->fs], vu->VF[op->ft], op->mask);
	VU_NEXT();
}

static VU_RET_TYPE Op_MiniBc(VU_ARGS)
{
	VuNeonInterp::MiniBroadcast(&vu->VF[op->fd], vu->VF[op->fs], vu->VF[op->ft].UL[op->extra], op->mask);
	VU_NEXT();
}

static VU_RET_TYPE Op_MiniI(VU_ARGS)
{
	VuNeonInterp::MiniBroadcast(&vu->VF[op->fd], vu->VF[op->fs], vu->VI[REG_I].UL, op->mask);
	VU_NEXT();
}

template <u32 Offset>
static VU_RET_TYPE Op_Ftoi(VU_ARGS)
{
	VuNeonInterp::Ftoi<Offset>(&vu->VF[op->ft], vu->VF[op->fs], op->mask);
	VU_NEXT();
}

template <u32 Offset>
static VU_RET_TYPE Op_Itof(VU_ARGS)
{
	VuNeonInterp::Itof<Offset>(&vu->VF[op->ft], vu->VF[op->fs], op->mask);
	VU_NEXT();
}

template <VuTapeFn Next = nullptr>
static VU_RET_TYPE Op_Clip(VU_ARGS)
{
	const u32 bits = VuNeonInterp::ClipBits(vu->VF[op->fs], vu->VF[op->ft].UL[3]);
	const u32 prev = ctx->clipRing[(op->flags >> 2) & 3u];
	ctx->clipRing[op->flags & 3u] = ((prev << 6) | bits) & 0xFFFFFFu;
	VU_NEXT_TO(Next);
}

static VU_RET_TYPE Op_LoadI(VU_ARGS)
{
	vu->VI[REG_I].UL = op->imm;
	VU_NEXT();
}

static VU_RET_TYPE Op_DivSet(VU_ARGS)
{
	vec.sticky = WithDivBits(vec.sticky, ctx->divFlag);
	ctx->statusRing[op->flags & 3u] = {vec.sticky, ctx->statusRing[op->extra].mac};
	VU_NEXT();
}

static VU_RET_TYPE Op_DivSetImmediate(VU_ARGS)
{
	vec.sticky = WithDivBits(vec.sticky, ctx->divFlag);
	const StatusInst merged = {vec.sticky, ctx->statusRing[op->extra].mac};
	for (StatusInst& s : ctx->statusRing)
	{
		if (op->mask)
			s = merged;
		else
			s.sticky = WithDivBits(s.sticky, ctx->divFlag);
	}
	ctx->statusRing[op->flags & 3u] = merged;
	VU_NEXT();
}

// A divide whose flags land inside a stall: the status instances already out see them from this pair on.
static VU_RET_TYPE Op_DivLand(VU_ARGS)
{
	for (u32 k = 0; k < 4; ++k)
	{
		if (op->mask & (1u << k))
			ctx->statusRing[k].sticky = WithDivBits(ctx->statusRing[k].sticky, ctx->divFlag);
	}
	VU_NEXT();
}

static VU_RET_TYPE Op_BackupVF(VU_ARGS)
{
	ctx->vfBackup = vu->VF[op->fs];
	VU_NEXT();
}

static VU_RET_TYPE Op_SwapBackupVF(VU_ARGS)
{
	const VECTOR tmp = vu->VF[op->fs];
	vu->VF[op->fs] = ctx->vfBackup;
	ctx->vfBackup = tmp;
	VU_NEXT();
}

static VU_RET_TYPE Op_RestoreBackupVF(VU_ARGS)
{
	vu->VF[op->fs] = ctx->vfBackup;
	VU_NEXT();
}

// ---------------------------------------------------------------------------
//  Lower memory / vector / integer / flag / DIV / EFU / XGKICK handlers
// ---------------------------------------------------------------------------

// A quadword address: the VI register at op->vi[0] plus op->vi[1].
static __fi u32 QuadAddr(const VURegs* vu, const VuTapeOp* op)
{
	return static_cast<u16>((*reinterpret_cast<const u16*>(reinterpret_cast<const u8*>(vu) + op->vi[0]) + op->vi[1]) * 16u);
}

template <bool IsVU1, bool Full, VuTapeFn Next = nullptr>
static VU_RET_TYPE Op_LQ(VU_ARGS)
{
	VuNeonInterp::LoadQuad(&vu->VF[op->ft], GetVuMemPtr<IsVU1>(mem, QuadAddr(vu, op)), Full ? 0xFu : op->mask);
	VU_NEXT_TO(Next);
}

// Moves a kick that is under way on before a store. Out of line, so that the stores need no frame.
template <VuTapeFn Store>
static __noinline VU_RET_TYPE Op_StoreDrain(VU_ARGS)
{
	const u64 curCycle = ctx->endCycle - left + op->pairCyc;
	_vuXGKICKTransfer(static_cast<s32>((curCycle - vu->xgkicklastcycle) - 1), false);
	VU_TAIL(Store);
}

template <bool IsVU1>
static VU_RET_TYPE Op_LQI(VU_ARGS)
{
	const u16 cur = vu->VI[op->fs].US[0];
	if (op->flags & kFlagBackupVI)
		ctx->viBackup = cur;
	if (op->ft)
		VuNeonInterp::LoadQuad(&vu->VF[op->ft], GetVuMemPtr<IsVU1>(mem, static_cast<u32>(cur) * 16u), op->mask);
	if (op->fs)
		vu->VI[op->fs].US[0] = static_cast<u16>(cur + 1u);
	VU_NEXT();
}

template <bool IsVU1>
static VU_RET_TYPE Op_LQD(VU_ARGS)
{
	const u16 cur = vu->VI[op->fs].US[0];
	if (op->flags & kFlagBackupVI)
		ctx->viBackup = cur;
	const u16 stepped = static_cast<u16>(cur - 1u);
	if (op->fs)
		vu->VI[op->fs].US[0] = stepped;
	if (op->ft)
		VuNeonInterp::LoadQuad(&vu->VF[op->ft], GetVuMemPtr<IsVU1>(mem, static_cast<u32>(stepped) * 16u), op->mask);
	VU_NEXT();
}

template <bool IsVU1, bool Full, VuTapeFn Next = nullptr, bool MayDrain = IsVU1>
static VU_RET_TYPE Op_SQ(VU_ARGS)
{
	if constexpr (MayDrain)
	{
		if (vu->xgkickenable) [[unlikely]]
			VU_TAIL((Op_StoreDrain<Op_SQ<IsVU1, Full, nullptr, false>>));
	}
	VuNeonInterp::StoreQuad(GetVuMemPtr<IsVU1>(mem, QuadAddr(vu, op)), vu->VF[op->fs], Full ? 0xFu : op->mask);
	VU_NEXT_TO(Next);
}

template <bool IsVU1, bool MayDrain = IsVU1>
static VU_RET_TYPE Op_SQI(VU_ARGS)
{
	if constexpr (MayDrain)
	{
		if (vu->xgkickenable) [[unlikely]]
			VU_TAIL((Op_StoreDrain<Op_SQI<IsVU1, false>>));
	}
	const u16 cur = vu->VI[op->ft].US[0];
	if (op->flags & kFlagBackupVI)
		ctx->viBackup = cur;
	VuNeonInterp::StoreQuad(GetVuMemPtr<IsVU1>(mem, static_cast<u32>(cur) * 16u), vu->VF[op->fs], op->mask);
	if (op->ft)
		vu->VI[op->ft].US[0] = static_cast<u16>(cur + 1u);
	VU_NEXT();
}

template <bool IsVU1, bool MayDrain = IsVU1>
static VU_RET_TYPE Op_SQD(VU_ARGS)
{
	if constexpr (MayDrain)
	{
		if (vu->xgkickenable) [[unlikely]]
			VU_TAIL((Op_StoreDrain<Op_SQD<IsVU1, false>>));
	}
	const u16 cur = vu->VI[op->ft].US[0];
	if (op->flags & kFlagBackupVI)
		ctx->viBackup = cur;
	const u16 stepped = static_cast<u16>(cur - 1u);
	if (op->ft)
		vu->VI[op->ft].US[0] = stepped;
	VuNeonInterp::StoreQuad(GetVuMemPtr<IsVU1>(mem, static_cast<u32>(stepped) * 16u), vu->VF[op->fs], op->mask);
	VU_NEXT();
}

template <bool IsVU1>
static VU_RET_TYPE Op_ILW(VU_ARGS)
{
	if (op->flags & kFlagBackupVI)
		ctx->viBackup = vu->VI[op->ft].US[0];
	const u16 addr = static_cast<u16>((static_cast<s32>(op->imm) + vu->VI[op->fs].SS[0]) * 16);
	const u32* ptr = GetVuMemPtr<IsVU1>(mem, addr);
	vu->VI[op->ft].US[0] = static_cast<u16>(ptr[op->mask]);
	VU_NEXT();
}

template <bool IsVU1>
static VU_RET_TYPE Op_ILWR(VU_ARGS)
{
	if (op->flags & kFlagBackupVI)
		ctx->viBackup = vu->VI[op->ft].US[0];
	const u32 addr = static_cast<u32>(vu->VI[op->fs].US[0]) * 16u;
	const u32* ptr = GetVuMemPtr<IsVU1>(mem, addr);
	vu->VI[op->ft].US[0] = static_cast<u16>(ptr[op->mask]);
	VU_NEXT();
}

template <bool IsVU1, bool MayDrain = IsVU1>
static VU_RET_TYPE Op_ISW(VU_ARGS)
{
	if constexpr (MayDrain)
	{
		if (vu->xgkickenable) [[unlikely]]
			VU_TAIL((Op_StoreDrain<Op_ISW<IsVU1, false>>));
	}
	const u16 addr = static_cast<u16>((static_cast<s32>(op->imm) + vu->VI[op->fs].SS[0]) * 16);
	u32* ptr = GetVuMemPtr<IsVU1>(mem, addr);
	const u32 val = vu->VI[op->ft].US[0];
	if (op->mask & 8u) ptr[0] = val;
	if (op->mask & 4u) ptr[1] = val;
	if (op->mask & 2u) ptr[2] = val;
	if (op->mask & 1u) ptr[3] = val;
	VU_NEXT();
}

template <bool IsVU1, bool MayDrain = IsVU1>
static VU_RET_TYPE Op_ISWR(VU_ARGS)
{
	if constexpr (MayDrain)
	{
		if (vu->xgkickenable) [[unlikely]]
			VU_TAIL((Op_StoreDrain<Op_ISWR<IsVU1, false>>));
	}
	const u32 addr = static_cast<u32>(vu->VI[op->fs].US[0]) * 16u;
	u32* ptr = GetVuMemPtr<IsVU1>(mem, addr);
	const u32 val = vu->VI[op->ft].US[0];
	if (op->mask & 8u) ptr[0] = val;
	if (op->mask & 4u) ptr[1] = val;
	if (op->mask & 2u) ptr[2] = val;
	if (op->mask & 1u) ptr[3] = val;
	VU_NEXT();
}

template <VuTapeFn Next = nullptr>
static VU_RET_TYPE Op_Move(VU_ARGS)
{
	VuNeonInterp::Move(&vu->VF[op->ft], vu->VF[op->fs], op->mask);
	VU_NEXT_TO(Next);
}

template <VuTapeFn Next = nullptr>
static VU_RET_TYPE Op_Mr32(VU_ARGS)
{
	VuNeonInterp::Mr32(&vu->VF[op->ft], vu->VF[op->fs], op->mask);
	VU_NEXT_TO(Next);
}

static VU_RET_TYPE Op_Mfir(VU_ARGS)
{
	const s32 val = static_cast<s32>(vu->VI[op->fs].SS[0]);
	if (op->mask & 8u) vu->VF[op->ft].SL[0] = val;
	if (op->mask & 4u) vu->VF[op->ft].SL[1] = val;
	if (op->mask & 2u) vu->VF[op->ft].SL[2] = val;
	if (op->mask & 1u) vu->VF[op->ft].SL[3] = val;
	VU_NEXT();
}

static VU_RET_TYPE Op_Mtir(VU_ARGS)
{
	if (op->flags & kFlagBackupVI)
		ctx->viBackup = vu->VI[op->ft].US[0];
	vu->VI[op->ft].US[0] = static_cast<u16>(vu->VF[op->fs].UL[op->mask]);
	VU_NEXT();
}

template <LOp Kind, bool Backup, VuTapeFn Next = nullptr>
static VU_RET_TYPE Op_IAlu(VU_ARGS)
{
	const auto reg = [vu](u16 offset) -> u16& { return *reinterpret_cast<u16*>(reinterpret_cast<u8*>(vu) + offset); };
	u16& d = reg(op->vi[0]);
	if constexpr (Backup)
		ctx->viBackup = d;
	const u16 s = reg(op->vi[1]);
	if constexpr (Kind == LOp::IADDIU)
		d = s + op->vi[2];
	else if constexpr (Kind == LOp::IADD)
		d = s + reg(op->vi[2]);
	else if constexpr (Kind == LOp::ISUB)
		d = s - reg(op->vi[2]);
	else if constexpr (Kind == LOp::IAND)
		d = s & reg(op->vi[2]);
	else
		d = s | reg(op->vi[2]);
	VU_NEXT_TO(Next);
}

template <VuTapeFn Next = nullptr>
static VU_RET_TYPE Op_Fcand(VU_ARGS)
{
	vu->VI[1].US[0] = ((ctx->clipRing[op->extra] & 0xFFFFFFu) & op->imm) ? 1u : 0u;
	VU_NEXT_TO(Next);
}

static VU_RET_TYPE Op_Fceq(VU_ARGS)
{
	vu->VI[1].US[0] = ((ctx->clipRing[op->extra] & 0xFFFFFFu) == op->imm) ? 1u : 0u;
	VU_NEXT();
}

static VU_RET_TYPE Op_Fcor(VU_ARGS)
{
	vu->VI[1].US[0] = (((ctx->clipRing[op->extra] & 0xFFFFFFu) | op->imm) == 0xFFFFFFu) ? 1u : 0u;
	VU_NEXT();
}

static VU_RET_TYPE Op_Fcget(VU_ARGS)
{
	if (op->ft)
		vu->VI[op->ft].US[0] = static_cast<u16>(ctx->clipRing[op->extra] & 0x0FFFu);
	VU_NEXT();
}

static VU_RET_TYPE Op_Fcset(VU_ARGS)
{
	ctx->clipRing[op->extra] = op->imm & 0xFFFFFFu;
	VU_NEXT();
}

static VU_RET_TYPE Op_Fmand(VU_ARGS)
{
	vu->VI[op->ft].US[0] = vu->VI[op->fs].US[0] & static_cast<u16>(VuNeonInterp::MacFromLanes(ctx->macRing[op->extra]));
	VU_NEXT();
}

static VU_RET_TYPE Op_Fmeq(VU_ARGS)
{
	vu->VI[op->ft].US[0] = (VuNeonInterp::MacFromLanes(ctx->macRing[op->extra]) == vu->VI[op->fs].US[0]) ? 1u : 0u;
	VU_NEXT();
}

static VU_RET_TYPE Op_Fmor(VU_ARGS)
{
	vu->VI[op->ft].US[0] = static_cast<u16>(VuNeonInterp::MacFromLanes(ctx->macRing[op->extra])) | vu->VI[op->fs].US[0];
	VU_NEXT();
}

static VU_RET_TYPE Op_Fsand(VU_ARGS)
{
	vu->VI[op->ft].US[0] = static_cast<u16>(StatusValue(ctx->statusRing[op->extra]) & op->imm);
	VU_NEXT();
}

static VU_RET_TYPE Op_Fseq(VU_ARGS)
{
	vu->VI[op->ft].US[0] = (StatusValue(ctx->statusRing[op->extra]) == op->imm) ? 1u : 0u;
	VU_NEXT();
}

static VU_RET_TYPE Op_Fsor(VU_ARGS)
{
	vu->VI[op->ft].US[0] = static_cast<u16>(StatusValue(ctx->statusRing[op->extra]) | op->imm);
	VU_NEXT();
}

static VU_RET_TYPE Op_Fsset(VU_ARGS)
{
	vec.sticky = VuNeonInterp::OrLanes(VuNeonInterp::AndLanes(vec.sticky, VuNeonInterp::MakeLanes(0x30u, 0u)),
		VuNeonInterp::MakeLanes(op->imm & 0xFC0u, 0u));
	ctx->statusRing[op->flags & 3u] = {vec.sticky, ctx->statusRing[op->extra].mac};
	VU_NEXT();
}

static __noinline VU_RET_TYPE Op_DivSlow(VU_ARGS)
{
	const u32 fs = vu->VF[op->fs].UL[op->mask & 3u];
	const u32 ft = vu->VF[op->ft].UL[(op->mask >> 2) & 3u];
	u32 cause = 0u;
	u32 q = 0u;
	if ((ft & 0x7F800000u) == 0u)
	{
		cause = ((fs & 0x7F800000u) == 0u) ? 0x10u : 0x20u;
		q = ((fs ^ ft) & 0x80000000u) | 0x7FFFFFFFu;
	}
	else
	{
		q = EeFpuModel::Divide(fs, ft);
	}
	ctx->qPipe[op->extra] = q;
	ctx->divFlag = cause | (cause << 6);
	VU_NEXT();
}

// The host's chopped quotient is the divide unit's or one step under it, where both exponents and its own are ordinary.
static VU_RET_TYPE Op_Div(VU_ARGS)
{
	const u32 fs = vu->VF[op->fs].UL[op->mask & 3u];
	const u32 ft = vu->VF[op->ft].UL[(op->mask >> 2) & 3u];
	const u32 es = (fs >> 23) & 0xFFu;
	const u32 et = (ft >> 23) & 0xFFu;
	if (es - 1u < 254u && et - 1u < 254u && es - et + 125u < 253u) [[likely]]
	{
		const u64 up = EeFpuModel::Kept::DivideUp((fs & 0x7FFFFFu) | 0x800000u, (ft & 0x7FFFFFu) | 0x800000u);
		if (up <= 1u) [[likely]]
		{
			ctx->qPipe[op->extra] = std::bit_cast<u32>(std::bit_cast<float>(fs) / std::bit_cast<float>(ft)) + static_cast<u32>(up);
			ctx->divFlag = 0u;
			VU_NEXT();
		}
	}
	VU_TAIL(Op_DivSlow);
}

static VU_RET_TYPE Op_Sqrt(VU_ARGS)
{
	const u32 ft = vu->VF[op->ft].UL[(op->mask >> 2) & 3u];
	const u32 cause = (ft & 0x80000000u) ? 0x10u : 0u;
	ctx->qPipe[op->extra] = EeFpuModel::SqrtBits(ft);
	ctx->divFlag = cause | (cause << 6);
	VU_NEXT();
}

static VU_RET_TYPE Op_Rsqrt(VU_ARGS)
{
	const u32 fs = vu->VF[op->fs].UL[op->mask & 3u];
	const u32 ft = vu->VF[op->ft].UL[(op->mask >> 2) & 3u];
	u32 cause = (ft & 0x80000000u) ? 0x10u : 0u;
	u32 q = 0u;
	if ((ft & 0x7F800000u) == 0u)
	{
		cause |= ((fs & 0x7F800000u) == 0u) ? 0x10u : 0x20u;
		q = (fs & 0x80000000u) | 0x7FFFFFFFu;
	}
	else
	{
		q = EeFpuModel::RecipSqrt(fs, ft);
	}
	ctx->qPipe[op->extra] = q;
	ctx->divFlag = cause | (cause << 6);
	VU_NEXT();
}

static VU_RET_TYPE Op_Mfp(VU_ARGS)
{
	const u32 p = ctx->pPipe[op->extra];
	if (op->mask & 8u) vu->VF[op->ft].UL[0] = p;
	if (op->mask & 4u) vu->VF[op->ft].UL[1] = p;
	if (op->mask & 2u) vu->VF[op->ft].UL[2] = p;
	if (op->mask & 1u) vu->VF[op->ft].UL[3] = p;
	VU_NEXT();
}

static VU_RET_TYPE Op_Efu(VU_ARGS)
{
	const VECTOR& fs = vu->VF[op->fs];
	const u32 fsf = op->mask & 3u;
	u32 res = 0u;
	switch (static_cast<LOp>(op->imm))
	{
		case LOp::ESADD:   res = VuEfuModel::SquareSum(fs.UL[0], fs.UL[1], fs.UL[2]); break;
		case LOp::ERSADD:  res = VuEfuModel::RecipSquareSum(fs.UL[0], fs.UL[1], fs.UL[2]); break;
		case LOp::ELENG:   res = VuEfuModel::Length(fs.UL[0], fs.UL[1], fs.UL[2]); break;
		case LOp::ERLENG:  res = VuEfuModel::RecipLength(fs.UL[0], fs.UL[1], fs.UL[2]); break;
		case LOp::EATAN:   res = VuEfuModel::Atan(fs.UL[fsf]); break;
		case LOp::EATANxy: res = VuEfuModel::AtanRatio(fs.UL[0], fs.UL[1]); break;
		case LOp::EATANxz: res = VuEfuModel::AtanRatio(fs.UL[0], fs.UL[2]); break;
		case LOp::ESUM:    res = VuEfuModel::Sum(fs.UL[0], fs.UL[1], fs.UL[2], fs.UL[3]); break;
		case LOp::ERCPR:   res = VuEfuModel::Recip(fs.UL[fsf]); break;
		case LOp::ESQRT:   res = VuEfuModel::Sqrt(fs.UL[fsf]); break;
		case LOp::ERSQRT:  res = VuEfuModel::RecipSqrt(fs.UL[fsf]); break;
		case LOp::ESIN:    res = VuEfuModel::Sin(fs.UL[fsf]); break;
		case LOp::EEXP:    res = VuEfuModel::Exp(fs.UL[fsf]); break;
		default: break;
	}
	ctx->pPipe[op->extra] = res;
	VU_NEXT();
}

static VU_RET_TYPE Op_Rinit(VU_ARGS)
{
	vu->VI[REG_R].UL = 0x3F800000u | (vu->VF[op->fs].UL[op->mask] & 0x007FFFFFu);
	VU_NEXT();
}

static VU_RET_TYPE Op_Rxor(VU_ARGS)
{
	vu->VI[REG_R].UL = 0x3F800000u | ((vu->VI[REG_R].UL ^ vu->VF[op->fs].UL[op->mask]) & 0x007FFFFFu);
	VU_NEXT();
}

static VU_RET_TYPE Op_Rget(VU_ARGS)
{
	const u32 r = vu->VI[REG_R].UL;
	if (op->mask & 8u) vu->VF[op->ft].UL[0] = r;
	if (op->mask & 4u) vu->VF[op->ft].UL[1] = r;
	if (op->mask & 2u) vu->VF[op->ft].UL[2] = r;
	if (op->mask & 1u) vu->VF[op->ft].UL[3] = r;
	VU_NEXT();
}

static VU_RET_TYPE Op_Rnext(VU_ARGS)
{
	const u32 rPrev = vu->VI[REG_R].UL;
	const u32 x = (rPrev >> 4) & 1u;
	const u32 y = (rPrev >> 22) & 1u;
	const u32 r = (((rPrev << 1) ^ (x ^ y)) & 0x7FFFFFu) | 0x3F800000u;
	vu->VI[REG_R].UL = r;
	if (op->ft)
	{
		if (op->mask & 8u) vu->VF[op->ft].UL[0] = r;
		if (op->mask & 4u) vu->VF[op->ft].UL[1] = r;
		if (op->mask & 2u) vu->VF[op->ft].UL[2] = r;
		if (op->mask & 1u) vu->VF[op->ft].UL[3] = r;
	}
	VU_NEXT();
}

static VU_RET_TYPE Op_Xtop(VU_ARGS)
{
	if (op->flags & kFlagBackupVI)
		ctx->viBackup = vu->VI[op->ft].US[0];
	vu->VI[op->ft].US[0] = static_cast<u16>((vu == &VU1 && THREAD_VU1) ? vu1Thread.vifRegs.top : vu->GetVifRegs().top);
	VU_NEXT();
}

static VU_RET_TYPE Op_Xitop(VU_ARGS)
{
	if (op->flags & kFlagBackupVI)
		ctx->viBackup = vu->VI[op->ft].US[0];
	const u16 itop = static_cast<u16>((vu == &VU1 && THREAD_VU1) ? vu1Thread.vifRegs.itop : vu->GetVifRegs().itop);
	vu->VI[op->ft].US[0] = itop & ((vu == &VU1) ? 0x3ffu : 0xffu);
	VU_NEXT();
}

static VU_RET_TYPE Op_KickFire(VU_ARGS)
{
	vu1KickFire();
	VU_NEXT();
}

static VU_RET_TYPE Op_XgKick(VU_ARGS)
{
	if (THREAD_VU1 && !CHECK_XGKICKHACK)
	{
		if (vu->xgkickenable) [[unlikely]]
			_vuXGKICKTransfer(0, true);
		vu1KickLatch(vu->VI[op->fs].US[0]);
		VU_NEXT();
	}
	u64 blockStart = ctx->endCycle - left;
	const u64 curCycle = blockStart + op->pairCyc;
	if (vu->xgkickenable) [[unlikely]]
	{
		_vuXGKICKTransfer(static_cast<s32>((curCycle - vu->xgkicklastcycle) - 1), false);
		vu->cycle = curCycle;
		_vuXGKICKTransfer(0, true);
		blockStart += vu->cycle - curCycle;
		left -= static_cast<s64>(vu->cycle - curCycle);
	}
	const u32 addr = (vu->VI[op->fs].US[0] & 0x3FFu) * 16u;
	vu->xgkickenable = true;
	vu->xgkickaddr = addr;
	vu->xgkickdiff = 0x4000u - addr;
	vu->xgkicksizeremaining = 0;
	vu->xgkickendpacket = false;
	vu->xgkicklastcycle = blockStart + op->pairCyc;
	vu->xgkickcyclecount = 1;
	if (!THREAD_VU1)
		VU0.VI[REG_VPU_STAT].UL |= (1u << 12);
	VU_NEXT();
}

// ---------------------------------------------------------------------------
//  Branch condition & link evaluation (runs at branch pair, before delay slot)
// ---------------------------------------------------------------------------

static VU_RET_TYPE Op_Bal(VU_ARGS)
{
	if (op->ft)
	{
		if (op->flags & kFlagBackupVI)
			ctx->viBackup = vu->VI[op->ft].US[0];
		vu->VI[op->ft].US[0] = static_cast<u16>(op->imm);
	}
	VU_NEXT();
}

static VU_RET_TYPE Op_Jr(VU_ARGS)
{
	ctx->jumpTarget = (static_cast<u32>(vu->VI[op->fs].US[0]) * 8u) & op->aux;
	VU_NEXT();
}

static VU_RET_TYPE Op_Jalr(VU_ARGS)
{
	ctx->jumpTarget = (static_cast<u32>(vu->VI[op->fs].US[0]) * 8u) & op->aux;
	if (op->ft)
	{
		if (op->flags & kFlagBackupVI)
			ctx->viBackup = vu->VI[op->ft].US[0];
		vu->VI[op->ft].US[0] = static_cast<u16>(op->imm);
	}
	VU_NEXT();
}

static __fi bool BranchCond(LOp kind, s16 s, s16 t)
{
	switch (kind)
	{
		case LOp::IBEQ:  return s == t;
		case LOp::IBNE:  return s != t;
		case LOp::IBLTZ: return s < 0;
		case LOp::IBGTZ: return s > 0;
		case LOp::IBLEZ: return s <= 0;
		default:         return s >= 0;
	}
}

template <LOp Kind, VuTapeFn Next = nullptr>
static VU_RET_TYPE Op_Ib(VU_ARGS)
{
	const auto reg = [vu](u16 offset) { return *reinterpret_cast<const s16*>(reinterpret_cast<const u8*>(vu) + offset); };
	taken = BranchCond(Kind, reg(op->vi[0]), (Kind == LOp::IBEQ || Kind == LOp::IBNE) ? reg(op->vi[1]) : s16(0));
	VU_NEXT_TO(Next);
}

template <LOp Kind>
static VU_RET_TYPE Op_IbBackup(VU_ARGS)
{
	const s16 s = (op->flags & kFlagMemReadIs) ? static_cast<s16>(ctx->viBackup) : vu->VI[op->fs].SS[0];
	const s16 t = (op->flags & kFlagMemReadIt) ? static_cast<s16>(ctx->viBackup) : vu->VI[op->ft].SS[0];
	taken = BranchCond(Kind, s, t);
	VU_NEXT();
}

template <LOp Kind>
static VuTapeFn PickIb(bool backup)
{
	return backup ? Op_IbBackup<Kind> : Op_Ib<Kind>;
}

// ---------------------------------------------------------------------------
//  Block terminators with direct block-to-block chaining
// ---------------------------------------------------------------------------

static __fi VuTapeBlock* TermBlock(const VuTapeOp* op)
{
	VuTapeBlock* blk;
	std::memcpy(&blk, &op->imm, sizeof(blk));
	return blk;
}

// Ends blk where the tape cannot simply go on with next, or where next reads older flags. Out of line, so that the
// short ends need no frame.
static __noinline VU_RET_TYPE Op_EndBlockSlow(VU_ARGS)
{
	// taken: 0 fall, 1 branch, 2 jump. left already has the block's cycles off.
	VuTapeBlock* blk = TermBlock(op);
	VuTapeBlock* next = (taken == 1) ? blk->takenLink : blk->fallLink;
	if (taken == 2)
	{
		next = blk->takenLink;
		if (!next || next->startPC != ctx->jumpTarget)
		{
			next = blk->fallLink;
			if (next && next->startPC != ctx->jumpTarget)
				next = nullptr;
		}
	}
	const bool chain = next && left >= static_cast<s64>(next->cycles);
	ApplyBlockRemap(ctx, blk, chain ? next->oldFlags : 7u);
	if (chain)
		VU_CHAIN(next);

	ctx->curBlock = blk;
	ctx->prevBlock = blk;
	ctx->nextBlock = next;
	ctx->prevTaken = taken != 0;
	ctx->nextPC = (taken == 2) ? ctx->jumpTarget : (taken ? blk->takenPC : blk->fallPC);
	VU_STOP();
}

// True if the tape can go on with next right away.
template <bool HasRemap>
static __fi bool EndBlock(VuExecCtx* ctx, const VuTapeBlock* blk, const VuTapeBlock* next, s64 left)
{
	if (!next || left < static_cast<s64>(next->cycles)) [[unlikely]]
		return false;
	if constexpr (HasRemap)
	{
		if (blk->remapMask & next->oldFlags)
			return false;
		ApplyBlockRemap(ctx, blk, 0u);
	}
	return true;
}

template <bool HasRemap>
static VU_RET_TYPE Op_Term_Branch(VU_ARGS)
{
	VuTapeBlock* blk = TermBlock(op);
	VuTapeBlock* next = blk->takenLink;
	left -= blk->cycles;
	if (EndBlock<HasRemap>(ctx, blk, next, left)) [[likely]]
		VU_CHAIN(next);
	taken = 1;
	VU_TAIL(Op_EndBlockSlow);
}

template <bool HasRemap>
static VU_RET_TYPE Op_Term_CondBranch(VU_ARGS)
{
	VuTapeBlock* blk = TermBlock(op);
	VuTapeBlock* next = taken ? blk->takenLink : blk->fallLink;
	left -= blk->cycles;
	if (EndBlock<HasRemap>(ctx, blk, next, left)) [[likely]]
		VU_CHAIN(next);
	VU_TAIL(Op_EndBlockSlow);
}

static VU_RET_TYPE Op_Term_Jump(VU_ARGS)
{
	VuTapeBlock* blk = TermBlock(op);
	VuTapeBlock* next = blk->takenLink;
	left -= blk->cycles;
	if (next && next->startPC == ctx->jumpTarget && EndBlock<true>(ctx, blk, next, left)) [[likely]]
		VU_CHAIN(next);
	taken = 2;
	VU_TAIL(Op_EndBlockSlow);
}

static VU_RET_TYPE Op_Term_EBit(VU_ARGS)
{
	VuTapeBlock* blk = TermBlock(op);
	const u32 drainCyc = std::max<u32>(blk->ebitEndQRem, blk->ebitEndPRem);
	left -= static_cast<s64>(blk->cycles) + drainCyc;
	vu->cycle = ctx->endCycle - left;

	u32 finalStatus = StatusValue(ctx->statusRing[blk->ebitFS]);
	if (blk->ebitDivFlush)
		finalStatus = (finalStatus & 0xFCFu) | (ctx->divFlag & 0xC30u);

	vu->VI[REG_STATUS_FLAG].UL = finalStatus;
	vu->statusflag = finalStatus;
	vu->macflag = VuNeonInterp::MacFromLanes(ctx->lastMac);
	vu->VI[REG_MAC_FLAG].UL = vu->macflag;
	vu->VI[REG_CLIP_FLAG].UL = ctx->clipRing[blk->ebitFC];
	vu->clipflag = ctx->clipRing[blk->ebitFC];
	vu->VI[REG_Q].UL = ctx->qPipe[blk->ebitQInst];
	vu->q.UL = vu->VI[REG_Q].UL;
	if (ctx->vuIndex != 0u)
	{
		vu->VI[REG_P].UL = ctx->pPipe[blk->ebitPInst];
		vu->p.UL = vu->VI[REG_P].UL;
	}

	vu->VI[REG_TPC].UL = blk->endTPC;
	vu->VIBackupCycles = 0;
	vu->branch = 0;
	vu->ebit = 0;
	vu->takedelaybranch = false;
	vu->fmacreadpos = vu->fmacwritepos = vu->fmaccount = 0;
	vu->ialureadpos = vu->ialuwritepos = vu->ialucount = 0;
	vu->fdiv.enable = 0;
	vu->efu.enable = 0;

	if (ctx->vuIndex != 0u)
	{
		if (THREAD_VU1)
		{
			vu1KickFire();
			if (VU1.xgkickenable)
				_vuXGKICKTransfer(0, true);
			vu1Thread.CountVU1End();
		}
		else
		{
			VU0.VI[REG_VPU_STAT].UL &= ~0x100u;
			vif1Regs.stat.VEW = false;
			if (VU1.xgkickenable)
				_vuXGKICKTransfer(0, true);
			if (INSTANT_VU1)
				VU1.xgkicklastcycle = cpuRegs.cycle;
		}
	}
	else
	{
		VU0.VI[REG_VPU_STAT].UL &= ~0x1u;
		vif0Regs.stat.VEW = false;
	}

	ctx->stopReason = static_cast<u8>(StopReason::EBit);
	VU_STOP();
}

// ---------------------------------------------------------------------------
//  Tape emitter (converts vuaot::BlockResult -> VuTapeOp[])
// ---------------------------------------------------------------------------

// Set by Compile for the tape it emits: VU1 with vu1FastMath. The setting applies when the tapes are next compiled.
static thread_local bool s_emitHostMath = false;
// Whether VU1's adds that pack an integer (VuPackedAdd.h) are to be found. As in the recompiler not under IbitHack,
// for games that change the limit's constant all the time.
static bool PacksIntegers()
{
	return EmuConfig.Speedhacks.vu1FastMath && !EmuConfig.Gamefixes.IbitHack;
}
// Set by EmitFmac for the op it picks: with s_emitHostMath, one of those adds.
static thread_local bool s_emitGuarded = false;

template <FmacKind Kind, FtSource Ft, int Flags>
static VuTapeFn PickFmac(bool acc, bool full)
{
	if constexpr (Kind != FmacKind::Mul)
	{
		if (s_emitGuarded && !acc)
			return full ? Op_FmacGuarded<Kind, Ft, Flags, true> : Op_FmacGuarded<Kind, Ft, Flags, false>;
	}
	if (s_emitHostMath)
	{
		if (full)
			return acc ? Op_Fmac<Kind, Ft, true, Flags, true, 0, true> : Op_Fmac<Kind, Ft, false, Flags, true, 0, true>;
		return acc ? Op_Fmac<Kind, Ft, true, Flags, false, 0, true> : Op_Fmac<Kind, Ft, false, Flags, false, 0, true>;
	}
	if (full)
		return acc ? Op_Fmac<Kind, Ft, true, Flags, true> : Op_Fmac<Kind, Ft, false, Flags, true>;
	return acc ? Op_Fmac<Kind, Ft, true, Flags, false> : Op_Fmac<Kind, Ft, false, Flags, false>;
}

template <FmacKind Kind, int Flags>
static VuTapeFn PickFmac(FtSource ft, bool acc, bool full)
{
	constexpr bool isMul = Kind != FmacKind::Add && Kind != FmacKind::Sub;
	if (ft == FtSource::Reg)
		return PickFmac<Kind, FtSource::Reg, Flags>(acc, full);
	if constexpr (Kind == FmacKind::Madd || Kind == FmacKind::Msub)
	{
		if (ft == FtSource::One)
			return PickFmac<Kind, FtSource::One, Flags>(acc, full);
	}
	if constexpr (isMul)
	{
		switch (ft)
		{
			case FtSource::CrossI: return PickFmac<Kind, FtSource::CrossI, Flags>(acc, full);
			case FtSource::Cross: return PickFmac<Kind, FtSource::Cross, Flags>(acc, full);
			case FtSource::Broadcast: return PickFmac<Kind, FtSource::Broadcast, Flags>(acc, full);
			case FtSource::Q: return PickFmac<Kind, FtSource::Q, Flags>(acc, full);
			case FtSource::Lane0: return PickFmac<Kind, FtSource::Lane0, Flags>(acc, full);
			case FtSource::Lane1: return PickFmac<Kind, FtSource::Lane1, Flags>(acc, full);
			case FtSource::Lane2: return PickFmac<Kind, FtSource::Lane2, Flags>(acc, full);
			case FtSource::Lane3: return PickFmac<Kind, FtSource::Lane3, Flags>(acc, full);
			default: return nullptr;
		}
	}
	else
	{
		return ft == FtSource::Q ? PickFmac<Kind, FtSource::Q, Flags>(acc, full) : PickFmac<Kind, FtSource::Broadcast, Flags>(acc, full);
	}
}

template <int Flags>
static VuTapeFn PickFmac(FmacKind kind, FtSource ft, bool addsZero, bool acc, bool full)
{
	if (addsZero)
	{
		if (full)
			return acc ? Op_AddZero<true, Flags, true> : Op_AddZero<false, Flags, true>;
		return acc ? Op_AddZero<true, Flags, false> : Op_AddZero<false, Flags, false>;
	}
	switch (kind)
	{
		case FmacKind::Add:  return PickFmac<FmacKind::Add, Flags>(ft, acc, full);
		case FmacKind::Sub:  return PickFmac<FmacKind::Sub, Flags>(ft, acc, full);
		case FmacKind::Mul:  return PickFmac<FmacKind::Mul, Flags>(ft, acc, full);
		case FmacKind::Madd: return PickFmac<FmacKind::Madd, Flags>(ft, acc, full);
		case FmacKind::Msub: return PickFmac<FmacKind::Msub, Flags>(ft, acc, full);
		default:             return nullptr;
	}
}

template <LOp Kind>
static VuTapeFn PickIAlu(bool backup)
{
	return backup ? Op_IAlu<Kind, true> : Op_IAlu<Kind, false>;
}

#if VU_TAPE_DIRECT_THREADED
// Every first handler below gets a copy per second handler that branches to it
// directly. The lists hold the pairs that follow each other most often in real VU1 programs.
#define VU_PAIR_FIRST(X) \
	X(Op_LQ, true, true) \
	X(Op_LQ, true, false) \
	X(Op_SQ, true, true) \
	X(Op_SQ, true, false) \
	X(Op_Ib, LOp::IBNE) \
	X(Op_Ib, LOp::IBEQ) \
	X(Op_IAlu, LOp::IADDIU, false) \
	X(Op_Clip) \
	X(Op_Mr32) \
	X(Op_Fcand) \
	X(Op_Move)

template <VuTapeFn... Second>
struct VuPairTable
{
	struct Row
	{
		VuTapeFn first;
		VuTapeFn fused[sizeof...(Second)];
	};
	static constexpr VuTapeFn second[] = {Second...};
#define VU_PAIR_ROW(name, ...) Row{name<__VA_ARGS__ __VA_OPT__(, ) nullptr>, {name<__VA_ARGS__ __VA_OPT__(, ) Second>...}},
	static constexpr Row rows[] = {VU_PAIR_FIRST(VU_PAIR_ROW)};
#undef VU_PAIR_ROW
};
#undef VU_PAIR_FIRST

using VuPairs = VuPairTable<Op_LQ<true, true>, Op_LQ<true, false>, Op_SQ<true, true>, Op_SQ<true, false>,
	Op_Term_CondBranch<true>, Op_IAlu<LOp::IADDIU, false>, Op_Ib<LOp::IBNE>, Op_Mr32<>, Op_Clip<>, Op_Itof<12>,
	Op_MaxBc, Op_Fcand<>, Op_Move<>, Op_DivSet, Op_IAlu<LOp::IADD, false>, Op_Ftoi<4>,
	Op_MiniI>;

// Entries are only ever entered from the one before or from the block start,
// so fusing i with i + 1 leaves i + 1 in place for its own fields.
static void FusePairs(std::vector<VuTapeOp>& tape)
{
	for (size_t i = 0; i + 1 < tape.size(); i++)
	{
		for (const auto& row : VuPairs::rows)
		{
			if (row.first != tape[i].fn)
				continue;
			for (size_t j = 0; j < std::size(VuPairs::second); j++)
			{
				if (VuPairs::second[j] == tape[i + 1].fn)
				{
					tape[i].fn = row.fused[j];
					i++;
					break;
				}
			}
			break;
		}
	}
}
#endif

template <int Prep, FmacKind Kind, FtSource Ft, int Flags>
static void AddPreparing(std::unordered_map<VuTapeFn, VuTapeFn>& map)
{
	map[Op_Fmac<Kind, Ft, false, Flags, false>] = Op_Fmac<Kind, Ft, false, Flags, false, Prep>;
	map[Op_Fmac<Kind, Ft, false, Flags, true>] = Op_Fmac<Kind, Ft, false, Flags, true, Prep>;
	map[Op_Fmac<Kind, Ft, true, Flags, false>] = Op_Fmac<Kind, Ft, true, Flags, false, Prep>;
	map[Op_Fmac<Kind, Ft, true, Flags, true>] = Op_Fmac<Kind, Ft, true, Flags, true, Prep>;
}

template <int Prep, FmacKind Kind, FtSource Ft>
static void AddPreparing(std::unordered_map<VuTapeFn, VuTapeFn>& map)
{
	AddPreparing<Prep, Kind, Ft, kFlagsNone>(map);
	AddPreparing<Prep, Kind, Ft, kFlagsSticky>(map);
	AddPreparing<Prep, Kind, Ft, kFlagsFull>(map);
	AddPreparing<Prep, Kind, Ft, kFlagsStickySet>(map);
	AddPreparing<Prep, Kind, Ft, kFlagsFullSet>(map);
}

template <int Prep, FmacKind Kind>
static void AddPreparing(std::unordered_map<VuTapeFn, VuTapeFn>& map)
{
	AddPreparing<Prep, Kind, FtSource::Lane0>(map);
	if constexpr (Prep == 1)
	{
		AddPreparing<Prep, Kind, FtSource::Lane1>(map);
		AddPreparing<Prep, Kind, FtSource::Lane2>(map);
		AddPreparing<Prep, Kind, FtSource::Lane3>(map);
	}
}

// For each FMAC that reads the prepared ft, the one that prepares it first. Q and I prepare into lane 0.
template <int Prep>
static const std::unordered_map<VuTapeFn, VuTapeFn>& PreparingFmacs()
{
	static const std::unordered_map<VuTapeFn, VuTapeFn> map = [] {
		std::unordered_map<VuTapeFn, VuTapeFn> m;
		AddPreparing<Prep, FmacKind::Mul>(m);
		AddPreparing<Prep, FmacKind::Madd>(m);
		AddPreparing<Prep, FmacKind::Msub>(m);
		return m;
	}();
	return map;
}

// An Op_PrepareFt or Op_PrepareFtQI and the FMAC right after it become that FMAC, preparing ft itself:
// one dispatch fewer. No op on the tape is reached by its index, so the tape only shrinks.
static void FoldPrepares(std::vector<VuTapeOp>& tape)
{
	size_t out = 0;
	for (size_t i = 0; i < tape.size(); i++)
	{
		const VuTapeFn fn = tape[i].fn;
		if ((fn == Op_PrepareFt || fn == Op_PrepareFtQI) && i + 1 < tape.size())
		{
			const auto& map = (fn == Op_PrepareFt) ? PreparingFmacs<1>() : PreparingFmacs<2>();
			if (const auto it = map.find(tape[i + 1].fn); it != map.end())
			{
				tape[out] = tape[i + 1];
				tape[out++].fn = it->second;
				i++;
				continue;
			}
		}
		tape[out++] = tape[i];
	}
	tape.resize(out);
}

// An FMAC on the tape that computes flags, and the handlers it gets if nothing reads them.
struct FlagFmac
{
	size_t at;
	VuTapeFn sticky;
	VuTapeFn none;
	VuTapeFn stickySet;
	VuTapeFn fullSet;
	bool keep;
};

// What the prepared ft holds at this point of the tape.
class PreparedFt
{
public:
	static constexpr u32 kNone = ~0u;
	static constexpr u32 kI = 32;
	static constexpr u32 kQ = 33; // plus the Q lane

	// False if source, a VF register, kI or kQ, was prepared before and not written since.
	bool Needs(u32 source) { return std::exchange(m_source, source) != source; }
	void Wrote(u32 source) { m_source = (m_source == source) ? kNone : m_source; }

private:
	u32 m_source = kNone;
};

// An FMAC, after the op that prepares its ft if it needs one.
static void EmitFmac(std::vector<VuTapeOp>& tape, std::vector<FlagFmac>& fmacs, PreparedFt& prepared, const vuaot::MvuOp& o,
	const vuaot::UpperInst& u, FmacKind kind, bool isAcc, bool cross, bool needFlags, u8 fmacFlags)
{
	using vuaot::FtForm;

	if (!isAcc && u.fd == 0 && !needFlags)
		return;

	VuTapeOp op{};
	op.fs = u.fs;
	op.ft = u.ft;
	op.fd = u.fd;
	op.mask = u.mask;
	op.flags = fmacFlags;
	op.extra = (fmacFlags & kFlagDoM) ? ((fmacFlags >> 4) & 3u) : 4u;
	for (u32 i = 0; i < 4; i++)
		op.lanes[i] = ((u.mask >> (3 - i)) & 1u) ? -1 : 0;

	const bool isReg = cross || u.form == FtForm::Reg;
	u32 lane = 0;
	u32 source = u.ft;
	if (u.form == FtForm::Q)
	{
		op.ftOffset = static_cast<u16>(kFtQ | (o.readQ & 1));
		source = PreparedFt::kQ + (o.readQ & 1);
	}
	else if (u.form == FtForm::I)
	{
		op.ftOffset = static_cast<u16>(offsetof(VURegs, VI) + REG_I * sizeof(REG_VI));
		source = PreparedFt::kI;
	}
	else if (!isReg)
	{
		lane = u.bc;
		op.ftOffset = static_cast<u16>(u.ft * sizeof(VECTOR) + u.bc * sizeof(u32));
	}

	// vf00 is 0, 0, 0, 1.
	const bool addsZero = kind == FmacKind::Add && u.ft == 0 && (isReg ? !(u.mask & 1u) : (u.form == FtForm::Bc && u.bc != 3));
	FtSource ft = cross ? ((u.mask & 1u) ? FtSource::CrossI : FtSource::Cross) :
				  isReg ? FtSource::Reg :
				  (u.form == FtForm::Q) ? FtSource::Q : FtSource::Broadcast;
	if (!isReg && u.form == FtForm::Bc && u.ft == 0 && u.bc == 3 && (kind == FmacKind::Madd || kind == FmacKind::Msub))
	{
		ft = FtSource::One;
	}
	// Host floats need no prepared ft, so they read it like an add does.
	else if (!isReg && kind != FmacKind::Add && kind != FmacKind::Sub && !s_emitHostMath)
	{
		ft = static_cast<FtSource>(static_cast<u32>(FtSource::Lane0) + lane);
		if (prepared.Needs(source))
		{
			VuTapeOp prepare = op;
			prepare.fn = (u.form == FtForm::Bc) ? Op_PrepareFt : Op_PrepareFtQI;
			tape.push_back(prepare);
		}
	}

	const bool full = u.mask == 0xFu && (isAcc || u.fd);
	s_emitGuarded = s_emitHostMath && o.uOp.packedAdd;
	op.fn = needFlags ? PickFmac<kFlagsFull>(kind, ft, addsZero, isAcc, full) : PickFmac<kFlagsNone>(kind, ft, addsZero, isAcc, full);
	if (needFlags)
	{
		fmacs.push_back({tape.size(), PickFmac<kFlagsSticky>(kind, ft, addsZero, isAcc, full),
			(isAcc || u.fd) ? PickFmac<kFlagsNone>(kind, ft, addsZero, isAcc, full) : nullptr,
			PickFmac<kFlagsStickySet>(kind, ft, addsZero, isAcc, full), PickFmac<kFlagsFullSet>(kind, ft, addsZero, isAcc, full), false});
	}
	tape.push_back(op);
	if (!isAcc)
		prepared.Wrote(u.fd);
}

static void EmitUpper(std::vector<VuTapeOp>& tape, std::vector<FlagFmac>& fmacs, PreparedFt& prepared, const vuaot::MvuOp& o,
	const vuaot::InstPair& p)
{
	using vuaot::UClass;
	using vuaot::UOp;
	const vuaot::UpperInst& u = p.upper;

	const bool needFlags = o.sFlag.doFlag || o.mFlag.doFlag;
	const u8 fmacFlags =
		static_cast<u8>((o.sFlag.write & 3u) |
		                ((o.sFlag.lastWrite & 3u) << 2) |
		                ((o.mFlag.write & 3u) << 4) |
		                (o.sFlag.doFlag ? kFlagDoS : 0u) |
		                (o.mFlag.doFlag ? kFlagDoM : 0u));

	switch (u.cls)
	{
		case UClass::None:
		case UClass::Bad:
			return;
		case UClass::FmacA:
		case UClass::FmacB:
		case UClass::FmacC:
		case UClass::FmacD:
		{
			if (u.kind != FmacKind::Max && u.kind != FmacKind::Mini)
			{
				EmitFmac(tape, fmacs, prepared, o, u, u.kind, u.isAcc, false, needFlags, fmacFlags);
				return;
			}
			if (u.fd == 0)
				return;
			const bool isMax = u.kind == FmacKind::Max;
			VuTapeOp op{};
			op.fn = (u.form == vuaot::FtForm::Reg) ? (isMax ? Op_MaxReg : Op_MiniReg) :
			        (u.form == vuaot::FtForm::Bc)  ? (isMax ? Op_MaxBc : Op_MiniBc) :
			                                         (isMax ? Op_MaxI : Op_MiniI);
			op.fs = u.fs;
			op.ft = u.ft;
			op.fd = u.fd;
			op.mask = u.mask;
			op.extra = u.bc;
			tape.push_back(op);
			prepared.Wrote(u.fd);
			return;
		}
		case UClass::Opmula:
			EmitFmac(tape, fmacs, prepared, o, u, FmacKind::Mul, true, true, needFlags, fmacFlags);
			return;
		case UClass::Opmsub:
			EmitFmac(tape, fmacs, prepared, o, u, FmacKind::Msub, false, true, needFlags, fmacFlags);
			return;
		case UClass::Fmac2:
		{
			if (u.ft == 0)
				return;
			VuTapeOp op{};
			op.fs = u.fs;
			op.ft = u.ft;
			op.mask = u.mask;
			switch (u.op)
			{
				case UOp::ABS:    op.fn = Op_Abs; break;
				case UOp::FTOI0:  op.fn = Op_Ftoi<0>; break;
				case UOp::FTOI4:  op.fn = Op_Ftoi<4>; break;
				case UOp::FTOI12: op.fn = Op_Ftoi<12>; break;
				case UOp::FTOI15: op.fn = Op_Ftoi<15>; break;
				case UOp::ITOF0:  op.fn = Op_Itof<0>; break;
				case UOp::ITOF4:  op.fn = Op_Itof<4>; break;
				case UOp::ITOF12: op.fn = Op_Itof<12>; break;
				case UOp::ITOF15: op.fn = Op_Itof<15>; break;
				default: return;
			}
			tape.push_back(op);
			prepared.Wrote(u.ft);
			return;
		}
		case UClass::Clip:
		{
			if (!o.cFlag.doFlag)
				return;
			VuTapeOp op{};
			op.fn = Op_Clip<>;
			op.fs = u.fs;
			op.ft = u.ft;
			op.flags = static_cast<u8>((o.cFlag.write & 3u) | ((o.cFlag.lastWrite & 3u) << 2));
			tape.push_back(op);
			return;
		}
	}
}

// Tells prepared what the lower op of a pair wrote.
static void NoteLowerWrites(PreparedFt& prepared, const vuaot::MvuOp& o, const vuaot::LowerInst& l)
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
			prepared.Wrote(l.ft);
			return;
		case LOp::DIV:
		case LOp::SQRT:
		case LOp::RSQRT:
			prepared.Wrote(PreparedFt::kQ + (o.writeQ & 1));
			return;
		default:
			return;
	}
}

static void EmitDivSet(std::vector<VuTapeOp>& tape, const vuaot::MvuOp& o)
{
	if (!o.doDivFlag)
		return;
	VuTapeOp op{};
	op.fn = Op_DivSet;
	op.flags = static_cast<u8>(o.sFlag.write & 3u);
	op.extra = static_cast<u8>((o.sFlag.doFlag || o.lOp.isFSSET) ? (o.sFlag.write & 3u) : (o.sFlag.lastWrite & 3u));
	tape.push_back(op);
}

static void EmitLower(std::vector<VuTapeOp>& tape, u32 vuIndex, const vuaot::MvuOp& o,
	const vuaot::InstPair& p, u16 pairCyc)
{
	if (o.lOp.isNOP || o.uOp.iBit)
		return;

	const vuaot::LowerInst& l = p.lower;
	const bool isVU1 = (vuIndex != 0u);
	const u32 progMask = isVU1 ? (VU1_PROGSIZE - 8u) : (VU0_PROGSIZE - 8u);
	const u8 bvi = o.lOp.backupVI ? kFlagBackupVI : 0u;
	const auto viOffset = [](u32 reg) { return static_cast<u16>(offsetof(VURegs, VI) + reg * sizeof(REG_VI)); };

	VuTapeOp op{};
	op.pairCyc = pairCyc;

	switch (l.op)
	{
		case LOp::LQ:
			if (o.lOp.noWriteVF || l.ft == 0)
				return;
			if (l.mask == 0xFu)
				op.fn = isVU1 ? Op_LQ<true, true> : Op_LQ<false, true>;
			else
				op.fn = isVU1 ? Op_LQ<true, false> : Op_LQ<false, false>;
			op.ft = l.ft;
			op.mask = l.mask;
			op.vi[0] = viOffset(l.is);
			op.vi[1] = static_cast<u16>(l.imm11);
			tape.push_back(op);
			return;
		case LOp::LQI:
			op.fn = isVU1 ? Op_LQI<true> : Op_LQI<false>;
			op.fs = l.is;
			op.ft = o.lOp.noWriteVF ? 0u : l.ft;
			op.mask = l.mask;
			op.flags = bvi;
			tape.push_back(op);
			return;
		case LOp::LQD:
			op.fn = isVU1 ? Op_LQD<true> : Op_LQD<false>;
			op.fs = l.is;
			op.ft = o.lOp.noWriteVF ? 0u : l.ft;
			op.mask = l.mask;
			op.flags = bvi;
			tape.push_back(op);
			return;
		case LOp::SQ:
			if (l.mask == 0xFu)
				op.fn = isVU1 ? Op_SQ<true, true> : Op_SQ<false, true>;
			else
				op.fn = isVU1 ? Op_SQ<true, false> : Op_SQ<false, false>;
			op.fs = l.fs;
			op.ft = l.it;
			op.mask = l.mask;
			op.vi[0] = viOffset(l.it);
			op.vi[1] = static_cast<u16>(l.imm11);
			tape.push_back(op);
			return;
		case LOp::SQI:
			op.fn = isVU1 ? Op_SQI<true> : Op_SQI<false>;
			op.fs = l.fs;
			op.ft = l.it;
			op.mask = l.mask;
			op.flags = bvi;
			tape.push_back(op);
			return;
		case LOp::SQD:
			op.fn = isVU1 ? Op_SQD<true> : Op_SQD<false>;
			op.fs = l.fs;
			op.ft = l.it;
			op.mask = l.mask;
			op.flags = bvi;
			tape.push_back(op);
			return;
		case LOp::ILW:
			if (l.it == 0)
				return;
			op.fn = isVU1 ? Op_ILW<true> : Op_ILW<false>;
			op.fs = l.is;
			op.ft = l.it;
			op.mask = static_cast<u8>(VuIlwLaneOffset(l.word) >> 2);
			op.flags = bvi;
			op.imm = static_cast<u32>(l.imm11);
			tape.push_back(op);
			return;
		case LOp::ILWR:
			if (l.it == 0)
				return;
			op.fn = isVU1 ? Op_ILWR<true> : Op_ILWR<false>;
			op.fs = l.is;
			op.ft = l.it;
			op.mask = static_cast<u8>(VuIlwLaneOffset(l.word) >> 2);
			op.flags = bvi;
			tape.push_back(op);
			return;
		case LOp::ISW:
			op.fn = isVU1 ? Op_ISW<true> : Op_ISW<false>;
			op.fs = l.is;
			op.ft = l.it;
			op.mask = l.mask;
			op.imm = static_cast<u32>(l.imm11);
			tape.push_back(op);
			return;
		case LOp::ISWR:
			op.fn = isVU1 ? Op_ISWR<true> : Op_ISWR<false>;
			op.fs = l.is;
			op.ft = l.it;
			op.mask = l.mask;
			tape.push_back(op);
			return;
		case LOp::MOVE:
			if (o.lOp.noWriteVF || l.ft == 0)
				return;
			op.fn = Op_Move<>;
			op.fs = l.fs;
			op.ft = l.ft;
			op.mask = l.mask;
			tape.push_back(op);
			return;
		case LOp::MR32:
			if (o.lOp.noWriteVF || l.ft == 0)
				return;
			op.fn = Op_Mr32<>;
			op.fs = l.fs;
			op.ft = l.ft;
			op.mask = l.mask;
			tape.push_back(op);
			return;
		case LOp::MFIR:
			if (o.lOp.noWriteVF || l.ft == 0)
				return;
			op.fn = Op_Mfir;
			op.fs = l.is;
			op.ft = l.ft;
			op.mask = l.mask;
			tape.push_back(op);
			return;
		case LOp::MTIR:
			if (l.it == 0)
				return;
			op.fn = Op_Mtir;
			op.fs = l.fs;
			op.ft = l.it;
			op.mask = l.fsf;
			op.flags = bvi;
			tape.push_back(op);
			return;
		case LOp::IADD:
		case LOp::ISUB:
		case LOp::IAND:
		case LOp::IOR:
			if (l.id == 0)
				return;
			op.fn = (l.op == LOp::IADD) ? PickIAlu<LOp::IADD>(bvi) : (l.op == LOp::ISUB) ? PickIAlu<LOp::ISUB>(bvi) :
			        (l.op == LOp::IAND) ? PickIAlu<LOp::IAND>(bvi) : PickIAlu<LOp::IOR>(bvi);
			op.vi[0] = viOffset(l.id);
			op.vi[1] = viOffset(l.is);
			op.vi[2] = viOffset(l.it);
			tape.push_back(op);
			return;
		case LOp::IADDI:
		case LOp::IADDIU:
		case LOp::ISUBIU:
			if (l.it == 0)
				return;
			op.fn = PickIAlu<LOp::IADDIU>(bvi);
			op.vi[0] = viOffset(l.it);
			op.vi[1] = viOffset(l.is);
			op.vi[2] = static_cast<u16>((l.op == LOp::IADDI) ? static_cast<s32>(l.imm5) : (l.op == LOp::IADDIU) ? l.imm15 : -static_cast<s32>(l.imm15));
			tape.push_back(op);
			return;
		case LOp::FCAND:
		case LOp::FCEQ:
		case LOp::FCOR:
			op.fn = (l.op == LOp::FCAND) ? Op_Fcand<> : (l.op == LOp::FCEQ) ? Op_Fceq : Op_Fcor;
			op.extra = o.cFlag.read & 3u;
			op.imm = l.imm24;
			tape.push_back(op);
			return;
		case LOp::FCGET:
			if (l.it == 0)
				return;
			op.fn = Op_Fcget;
			op.ft = l.it;
			op.extra = o.cFlag.read & 3u;
			tape.push_back(op);
			return;
		case LOp::FCSET:
			op.fn = Op_Fcset;
			op.extra = o.cFlag.write & 3u;
			op.imm = l.imm24;
			tape.push_back(op);
			return;
		case LOp::FMAND:
		case LOp::FMEQ:
		case LOp::FMOR:
			if (l.it == 0)
				return;
			op.fn = (l.op == LOp::FMAND) ? Op_Fmand : (l.op == LOp::FMEQ) ? Op_Fmeq : Op_Fmor;
			op.fs = l.is;
			op.ft = l.it;
			op.extra = o.mFlag.read & 3u;
			tape.push_back(op);
			return;
		case LOp::FSAND:
		case LOp::FSEQ:
		case LOp::FSOR:
			if (l.it == 0)
				return;
			op.fn = (l.op == LOp::FSAND) ? Op_Fsand : (l.op == LOp::FSEQ) ? Op_Fseq : Op_Fsor;
			op.ft = l.it;
			op.extra = o.sFlag.read & 3u;
			op.imm = l.imm12;
			tape.push_back(op);
			return;
		case LOp::FSSET:
			op.fn = Op_Fsset;
			op.flags = o.sFlag.write & 3u;
			op.extra = static_cast<u8>(o.sFlag.doFlag ? (o.sFlag.write & 3u) : (o.sFlag.lastWrite & 3u));
			op.imm = l.imm12;
			tape.push_back(op);
			return;
		case LOp::DIV:
		case LOp::SQRT:
		case LOp::RSQRT:
			op.fn = (l.op == LOp::DIV) ? Op_Div : (l.op == LOp::SQRT) ? Op_Sqrt : Op_Rsqrt;
			// Op_Div needs a chopped quotient, and vu1FastMath rounds as the game database says.
			if (l.op == LOp::DIV && s_emitHostMath && EmuConfig.Cpu.VU1FPCR.GetRoundMode() != FPRoundMode::ChopZero)
				op.fn = Op_DivSlow;
			op.fs = l.fs;
			op.ft = l.ft;
			op.mask = static_cast<u8>((l.fsf & 3u) | ((l.ftf & 3u) << 2));
			op.extra = static_cast<u8>(o.writeQ & 1);
			tape.push_back(op);
			return;
		case LOp::MFP:
			if (!isVU1 || o.lOp.noWriteVF || l.ft == 0)
				return;
			op.fn = Op_Mfp;
			op.ft = l.ft;
			op.mask = l.mask;
			op.extra = static_cast<u8>(o.readP & 1);
			tape.push_back(op);
			return;
		case LOp::ESADD: case LOp::ERSADD: case LOp::ELENG: case LOp::ERLENG:
		case LOp::EATAN: case LOp::EATANxy: case LOp::EATANxz: case LOp::ESUM:
		case LOp::ERCPR: case LOp::ESQRT: case LOp::ERSQRT: case LOp::ESIN:
		case LOp::EEXP:
			if (!isVU1)
				return;
			op.fn = Op_Efu;
			op.fs = l.fs;
			op.mask = l.fsf;
			op.extra = static_cast<u8>(o.writeP & 1);
			op.imm = static_cast<u32>(l.op);
			tape.push_back(op);
			return;
		case LOp::RINIT:
		case LOp::RXOR:
			op.fn = (l.op == LOp::RINIT) ? Op_Rinit : Op_Rxor;
			op.fs = l.fs;
			op.mask = l.fsf;
			tape.push_back(op);
			return;
		case LOp::RGET:
			if (o.lOp.noWriteVF || l.ft == 0)
				return;
			op.fn = Op_Rget;
			op.ft = l.ft;
			op.mask = l.mask;
			tape.push_back(op);
			return;
		case LOp::RNEXT:
			op.fn = Op_Rnext;
			op.ft = o.lOp.noWriteVF ? 0u : l.ft;
			op.mask = l.mask;
			tape.push_back(op);
			return;
		case LOp::XTOP:
			if (!isVU1 || l.it == 0)
				return;
			op.fn = Op_Xtop;
			op.ft = l.it;
			op.flags = bvi;
			tape.push_back(op);
			return;
		case LOp::XITOP:
			if (l.it == 0)
				return;
			op.fn = Op_Xitop;
			op.ft = l.it;
			op.flags = bvi;
			tape.push_back(op);
			return;
		case LOp::XGKICK:
			if (!isVU1)
				return;
			op.fn = Op_XgKick;
			op.fs = l.is;
			tape.push_back(op);
			return;
		case LOp::WAITQ:
		case LOp::WAITP:
		case LOp::B:
			return;
		case LOp::BAL:
			if (l.it == 0)
				return;
			op.fn = Op_Bal;
			op.ft = l.it;
			op.flags = bvi;
			op.imm = (p.pc + 16u) / 8u;
			tape.push_back(op);
			return;
		case LOp::JR:
			op.fn = Op_Jr;
			op.fs = l.is;
			op.aux = progMask;
			tape.push_back(op);
			return;
		case LOp::JALR:
			op.fn = Op_Jalr;
			op.fs = l.is;
			op.ft = l.it;
			op.flags = bvi;
			op.imm = (p.pc + 16u) / 8u;
			op.aux = progMask;
			tape.push_back(op);
			return;
		case LOp::IBEQ:
		case LOp::IBNE:
		case LOp::IBLTZ:
		case LOp::IBGTZ:
		case LOp::IBLEZ:
		case LOp::IBGEZ:
		{
			op.fs = l.is;
			op.ft = l.it;
			op.flags = (o.lOp.memReadIs ? kFlagMemReadIs : 0u) | (o.lOp.memReadIt ? kFlagMemReadIt : 0u);
			op.vi[0] = viOffset(l.is);
			op.vi[1] = viOffset(l.it);
			const bool two = l.op == LOp::IBEQ || l.op == LOp::IBNE;
			const bool backup = two ? op.flags != 0 : (op.flags & kFlagMemReadIs) != 0;
			switch (l.op)
			{
				case LOp::IBEQ:  op.fn = PickIb<LOp::IBEQ>(backup); break;
				case LOp::IBNE:  op.fn = PickIb<LOp::IBNE>(backup); break;
				case LOp::IBLTZ: op.fn = PickIb<LOp::IBLTZ>(backup); break;
				case LOp::IBGTZ: op.fn = PickIb<LOp::IBGTZ>(backup); break;
				case LOp::IBLEZ: op.fn = PickIb<LOp::IBLEZ>(backup); break;
				default:         op.fn = PickIb<LOp::IBGEZ>(backup); break;
			}
			tape.push_back(op);
			return;
		}
		default:
			return;
	}
}

// Takes the flag work off FMACs whose flags nothing reads; endStatus and endMac are the ring slots read after the block.
// The last status writer and the last FMAC are always read: the next block's newest instance and ctx->lastMac.
static u32 DropUnreadFlags(std::vector<VuTapeOp>& tape, std::vector<FlagFmac>& fmacs, u32 endStatus, u32 endMac, bool stickySet)
{
	if (fmacs.empty())
		return 0;
	FlagFmac* status[4] = {};
	FlagFmac* mac[4] = {};
	FlagFmac* lastStatus = nullptr;
	const auto read = [](FlagFmac* f) {
		if (f)
			f->keep = true;
	};
	for (size_t i = 0, f = 0; i < tape.size(); i++)
	{
		const VuTapeOp& op = tape[i];
		if (f < fmacs.size() && fmacs[f].at == i)
		{
			if (op.flags & kFlagDoS)
				lastStatus = status[op.flags & 3u] = &fmacs[f];
			if (op.flags & kFlagDoM)
				mac[(op.flags >> 4) & 3u] = &fmacs[f];
			f++;
		}
		else if (op.fn == Op_Fmand || op.fn == Op_Fmeq || op.fn == Op_Fmor)
		{
			read(mac[op.extra]);
		}
		else if (op.fn == Op_Fsand || op.fn == Op_Fseq || op.fn == Op_Fsor)
		{
			read(status[op.extra]);
		}
		else if (op.fn == Op_DivSet || op.fn == Op_DivSetImmediate || op.fn == Op_Fsset)
		{
			read(status[op.extra]);
			status[op.flags & 3u] = nullptr;
		}
		else if (op.fn == Op_DivLand)
		{
			for (u32 k = 0; k < 4; ++k)
			{
				if (op.mask & (1u << k))
					read(status[k]);
			}
		}
	}
	for (u32 slot = 0; slot < 4; slot++)
	{
		if (endStatus & (1u << slot))
			read(status[slot]);
		if (endMac & (1u << slot))
			read(mac[slot]);
	}
	read(lastStatus);
	fmacs.back().keep = true;

	u32 sticky = 0;
	for (const FlagFmac& f : fmacs)
	{
		VuTapeOp& op = tape[f.at];
		if (f.keep)
		{
			op.fn = stickySet ? f.fullSet : op.fn;
		}
		else if (op.flags & kFlagDoS)
		{
			op.fn = stickySet ? f.stickySet : f.sticky;
			sticky++;
		}
		else if (f.none)
		{
			op.fn = f.none;
		}
	}
	return sticky;
}

// The rings in which the block reads an entry slot other than the newest, slot 3. endStatus, endMac and endClip are
// the slots read after the block.
static u8 FindOldFlagReads(const std::vector<VuTapeOp>& tape, const std::vector<FlagFmac>& fmacs, u32 endStatus, u32 endMac, u32 endClip)
{
	u32 known[3] = {8u, 8u, 8u};
	u8 old = 0;
	const auto read = [&](u32 ring, u32 slots) {
		if (slots & ~known[ring])
			old |= 1u << ring;
	};
	for (size_t i = 0, f = 0; i < tape.size(); i++)
	{
		const VuTapeOp& op = tape[i];
		if (f < fmacs.size() && fmacs[f].at == i)
		{
			known[0] |= (op.flags & kFlagDoS) ? 1u << (op.flags & 3u) : 0u;
			known[1] |= (op.flags & kFlagDoM) ? 1u << ((op.flags >> 4) & 3u) : 0u;
			f++;
		}
		else if (op.fn == Op_Fsand || op.fn == Op_Fseq || op.fn == Op_Fsor)
		{
			read(0, 1u << op.extra);
		}
		else if (op.fn == Op_DivSet || op.fn == Op_DivSetImmediate || op.fn == Op_Fsset)
		{
			read(0, 1u << op.extra);
			known[0] |= 1u << (op.flags & 3u);
		}
		else if (op.fn == Op_DivLand)
		{
			read(0, op.mask);
		}
		else if (op.fn == Op_Fmand || op.fn == Op_Fmeq || op.fn == Op_Fmor)
		{
			read(1, 1u << op.extra);
		}
		else if (op.fn == Op_Fcand<> || op.fn == Op_Fceq || op.fn == Op_Fcor || op.fn == Op_Fcget)
		{
			read(2, 1u << op.extra);
		}
		else if (op.fn == Op_Fcset)
		{
			known[2] |= 1u << op.extra;
		}
		else if (op.fn == Op_Clip<>)
		{
			read(2, 1u << ((op.flags >> 2) & 3u));
			known[2] |= 1u << (op.flags & 3u);
		}
	}
	read(0, endStatus);
	read(1, endMac);
	read(2, endClip);
	return old;
}

static EndPipes FindEndPipes(const vuaot::PipeState& end)
{
	EndPipes pipes = {};
	for (u32 r = 1; r < 32; ++r)
	{
		for (u32 d = 1; d <= 4; ++d)
		{
			const u32 m = (end.VF[r].x == d ? 8u : 0u) | (end.VF[r].y == d ? 4u : 0u) | (end.VF[r].z == d ? 2u : 0u) |
			              (end.VF[r].w == d ? 1u : 0u);
			auto& e = pipes.vf[d - 1u];
			if (m && !e.reg0)
			{
				e.reg0 = static_cast<u8>(r);
				e.mask0 = static_cast<u8>(m);
			}
			else if (m && !e.reg1)
			{
				e.reg1 = static_cast<u8>(r);
				e.mask1 = static_cast<u8>(m);
			}
		}
	}
	for (u32 r = 1; r < 16; ++r)
	{
		if (end.VI[r] >= 1 && end.VI[r] <= 4)
			pipes.vi[end.VI[r] - 1u] |= 1u << r;
	}
	return pipes;
}

// ---------------------------------------------------------------------------
//  Per-VU block cache & arena
// ---------------------------------------------------------------------------

constexpr u8 kRefusalsBeforeCut = 8;
constexpr s64 kMaxCutPairs = 32;
constexpr size_t kVu1ArenaBytes = 4u * 1024u * 1024u;
constexpr size_t kVu0ArenaBytes = 1u * 1024u * 1024u;
constexpr size_t kMaxCachedBlocks = 8192;

class VuCache
{
public:
	explicit VuCache(u32 vuIndex)
		: m_vuIndex(vuIndex)
		, m_memSize(vuIndex ? VU1_PROGSIZE : VU0_PROGSIZE)
		, m_numSlots(m_memSize / 8u)
		, m_arenaCapacity((vuIndex ? kVu1ArenaBytes : kVu0ArenaBytes) / sizeof(VuTapeOp))
	{
		m_buckets.assign(m_numSlots, nullptr);
		m_retired.assign(m_numSlots, nullptr);
		m_opArena = std::make_unique<VuTapeOp[]>(m_arenaCapacity);
		m_blocks.reserve(512);
		m_live.reserve(512);
	}

	void Reset()
	{
		if (m_vuIndex == 0)
			SettleVu0();
		std::fill(m_buckets.begin(), m_buckets.end(), nullptr);
		std::fill(m_retired.begin(), m_retired.end(), nullptr);
		m_live.clear();
		m_oldBlocks = std::exchange(m_blocks, {}); // a run still looks at the end of its last block
		m_opCursor = 0;
		m_resetGen++;
		m_analyzer.reset();
		m_microChanged = true;
		std::fill_n(m_changedLines, 4, ~UINT64_C(0));
		m_packLimitCarried = false;
	}

	u32 ResetGen() const { return m_resetGen; }

	void Clear(u32 addr, u32 size)
	{
		if (size == 0)
			return;
		m_stats.invalidations++;
		m_microChanged = true;
		if (m_live.empty())
		{
			std::fill_n(m_changedLines, 4, ~UINT64_C(0));
			return;
		}

		addr &= (m_memSize - 1u);
		if (size >= m_memSize)
		{
			Reset();
			return;
		}

		// Fold cleared range into 256-bit (64-byte line) mask matching a block's source.
		u64 clearMask[4] = {};
		const u32 numLines = m_memSize / 64u;
		u32 pos = addr & ~63u;
		u32 rem = size + (addr - pos);
		while (rem > 0)
		{
			const u32 line = (pos / 64u) % numLines;
			clearMask[line >> 6] |= (UINT64_C(1) << (line & 63u));
			const u32 step = std::min<u32>(64u, rem);
			pos = (pos + 64u) & (m_memSize - 1u);
			rem -= step;
		}
		for (u32 i = 0; i < 4; i++)
			m_changedLines[i] |= clearMask[i];

		const bool any = Retire([&](const VuTapeBlock* bp) {
			const u64* const mask = bp->source.mask;
			return ((mask[0] & clearMask[0]) | (mask[1] & clearMask[1]) | (mask[2] & clearMask[2]) | (mask[3] & clearMask[3])) != 0;
		});
		if (any)
			m_analyzer.reset();
	}

	VuTapeBlock* LookupOrCompile(u32 pc, const vuaot::PipeState& entry, bool stickySet, const u8* micro)
	{
		const bool curXgHack = EmuConfig.Gamefixes.XgKickHack;
		if (m_lastXgKickHack != curXgHack)
		{
			m_lastXgKickHack = curXgHack;
			Reset();
		}
		if (m_microChanged)
			MicroChanged(micro);

		const u32 slot = (pc / 8u) & (m_numSlots - 1u);
		for (VuTapeBlock* b = m_buckets[slot]; b; b = b->nextInBucket)
		{
			if (b->entry == entry && b->stickySet == stickySet)
			{
				m_stats.cacheHits++;
				return b;
			}
		}

		m_stats.cacheMisses++;
		for (VuTapeBlock** pp = &m_retired[slot]; *pp; pp = &((*pp)->nextInBucket))
		{
			VuTapeBlock* b = *pp;
			if (!(b->entry == entry) || b->stickySet != stickySet || !b->source.Match(micro) || !PacksAlike(b, micro))
				continue;
			// Blocks it linked to may have been retired or replaced since.
			*pp = b->nextInBucket;
			b->invalid = false;
			b->takenLink = nullptr;
			b->fallLink = nullptr;
			for (VuTapeBlock* cut : b->cuts)
			{
				if (cut)
					cut->takenLink = nullptr;
			}
			b->nextInBucket = m_buckets[slot];
			m_buckets[slot] = b;
			m_live.push_back(b);
			return b;
		}
		return Compile(pc, entry, stickySet, micro);
	}

	// The block itself if it ends within the budget, else its longest cut that does, or null. A cut is only found
	// through its block and lives and dies with that one's source, so it has no place in the buckets.
	VuTapeBlock* FitBlock(VuTapeBlock* blk, s64 budget, const u8* micro)
	{
		if (blk->cycles <= budget)
			return blk;
		if (m_vuIndex != 0 || budget < 1)
			return nullptr;
		if (blk->refusals < kRefusalsBeforeCut)
		{
			blk->refusals++;
			return nullptr;
		}
		if (blk->cuts.empty())
			blk->cuts.resize(kMaxCutPairs);
		for (u32 len = static_cast<u32>(std::min<s64>({budget, blk->pairs - 1, kMaxCutPairs})); len > 0; len--)
		{
			VuTapeBlock*& cut = blk->cuts[len - 1];
			if (!cut)
			{
				const u32 gen = m_resetGen;
				VuTapeBlock* const made = Compile(blk->startPC, blk->entry, blk->stickySet, micro, len);
				if (gen != m_resetGen) // the arena was full, and blk is gone
					return nullptr;
				cut = made;
			}
			if (!cut->scalarFallback && cut->cycles <= budget)
				return cut;
		}
		return nullptr;
	}

	Stats& MutableStats() { return m_stats; }
	const Stats& GetStats() const { return m_stats; }
	size_t CachedBlockCount() const { return m_blocks.size(); }
#ifdef PCSX2_RECOMPILER_TESTS
	size_t BlockPrepareFtCount(u32 startPC) const
	{
		for (auto it = m_live.rbegin(); it != m_live.rend(); ++it)
		{
			if ((*it)->startPC == startPC)
				return (*it)->prepareFtCount;
		}
		return 0;
	}
#endif

private:
	// Moves the live blocks for which gone() holds from their buckets to the retired list at the same slot.
	template <typename F>
	bool Retire(const F& gone)
	{
		bool anyInvalid = false;
		for (size_t i = 0; i < m_live.size();)
		{
			VuTapeBlock* bp = m_live[i];
			if (!gone(bp))
			{
				i++;
				continue;
			}
			bp->invalid = true;
			anyInvalid = true;
			const u32 slot = (bp->startPC / 8u) & (m_numSlots - 1u);
			VuTapeBlock** pp = &m_buckets[slot];
			while (*pp != bp)
				pp = &((*pp)->nextInBucket);
			*pp = bp->nextInBucket;
			bp->nextInBucket = m_retired[slot];
			m_retired[slot] = bp;
			m_live[i] = m_live.back();
			m_live.pop_back();
		}
		if (!anyInvalid)
			return false;

		for (VuTapeBlock* bp : m_live)
		{
			if (bp->takenLink && bp->takenLink->invalid)
				bp->takenLink = nullptr;
			if (bp->fallLink && bp->fallLink->invalid)
				bp->fallLink = nullptr;
			for (VuTapeBlock* cut : bp->cuts)
			{
				if (cut && cut->takenLink && cut->takenLink->invalid)
					cut->takenLink = nullptr;
			}
		}
		return true;
	}

	// Looks through new code for packing limits (exponent 0x96 in I, as VuPackedAdd.h has it) and for what MINIi and
	// MAXi read. Most games load no such limit, and in the others these ops read few registers.
	void MicroChanged(const u8* micro)
	{
		m_microChanged = false;
		if (m_vuIndex == 0)
			return;
		for (u32 i = 0; i < 4; i++)
		{
			for (u64 bits = std::exchange(m_changedLines[i], 0); bits; bits &= bits - 1u)
			{
				const u32 line = i * 64u + static_cast<u32>(std::countr_zero(bits));
				const u32* const words = reinterpret_cast<const u32*>(micro) + line * 16u;
				u32 found = 0;
#ifdef __clang__ // the loop runs only eight times: unrolling it is not worth the code
#pragma clang loop vectorize_width(4) unroll(disable)
#endif
				for (u32 w = 0; w < 16; w += 2)
				{
					const u32 lower = words[w], upper = words[w + 1];
					found |= (static_cast<u32>((upper & 0x3Du) == 0x1Du) << ((upper >> 11) & 31u)) & ~1u;
					found |= static_cast<u32>((lower & 0x7F800000u) == 0x4B000000u) & (upper >> 31);
				}
				m_lineLimits[line] = found;
			}
		}

		u32 all = 0;
		if (PacksIntegers())
		{
			for (const u32 found : m_lineLimits)
				all |= found;
		}
		const bool had = std::exchange(m_packLimits, (all & 1u) != 0);
		m_limited = all & ~1u;
		if (had || m_packLimits || m_packLimitCarried)
			Retire([&](VuTapeBlock* b) { return !PacksAlike(b, micro); });
	}

	bool PacksDependOnCodeAfter(const VuTapeBlock* b) const
	{
		return (m_packLimits && (b->sumsAtEnd & m_limited)) || (b->packLimitAtEnd && m_limited);
	}

	// Leaves the block's adds in m_packs and returns packLimit for its successors. wordMask gets the words after the
	// block that this depends on.
	bool FindPacks(const VuTapeBlock* b, const u8* micro, u8* wordMask)
	{
		m_packs.Reset();
		return m_packs.Find({reinterpret_cast<const u32*>(micro), m_memSize / 8u, b->startPC / 8u, b->pairs,
			b->entry.blockType != 0, b->entry.packLimit != 0, wordMask});
	}

	// Whether packedAdds and end.packLimit are right for the code that is after the block now.
	bool PacksAlike(VuTapeBlock* b, const u8* micro)
	{
		if (!b->packsByCodeAfter && !PacksDependOnCodeAfter(b))
			return true;
		if (b->codeAfter.src && b->codeAfter.Match(micro))
			return true;
		u8 wordMask[4096] = {};
		if (FindPacks(b, micro, wordMask) != (b->end.packLimit != 0) || m_packs.Adds() != b->packedAdds)
			return false;
		b->codeAfter.Keep(wordMask, micro, m_memSize, &b->source);
		return true;
	}

	// Marks the adds of a new block that pack an integer.
	void MarkPacks(VuTapeBlock* b, vuaot::BlockResult& br, const u8* micro)
	{
		bool anyLimit = b->packLimitAtEnd = b->entry.packLimit;
		for (const vuaot::InstPair& p : br.insts)
		{
			const vuaot::UpperInst& u = p.upper;
			if (u.iBit)
				anyLimit |= b->packLimitAtEnd = ((p.lower.word >> 23) & 0xFFu) == 0x96u;
			if (!u.isAcc && (u.kind == FmacKind::Add || u.kind == FmacKind::Sub || u.kind == FmacKind::Madd || u.kind == FmacKind::Msub))
				b->sumsAtEnd |= (1u << u.fd) & ~1u;
		}
		b->packsByCodeAfter = PacksDependOnCodeAfter(b);
		if (!b->packsByCodeAfter && !anyLimit)
			return;
		u8 wordMask[4096] = {};
		b->end.packLimit = FindPacks(b, micro, wordMask);
		b->packedAdds = m_packs.Adds();
		b->codeAfter.Keep(wordMask, micro, m_memSize, &b->source);
		for (const u32 i : b->packedAdds)
			br.ops[i].uOp.packedAdd = true;
		m_packLimitCarried |= b->entry.packLimit != 0;
	}

	// Where a cut may go: a branch looks back over three cycles of VI writes, which the next block would not see.
	static u32 LastCutPoint(const vuaot::BlockResult& br)
	{
		u32 n = br.count;
		for (u32 i = n; i-- > 0 && i + 3u >= n;)
		{
			if (br.ops[i].lOp.VI_write.reg)
				n = i;
		}
		return n;
	}

	// With maxPairs the block is a cut, for FitBlock.
	VuTapeBlock* Compile(u32 startPC, const vuaot::PipeState& entry, bool stickySet, const u8* micro, u32 maxPairs = ~0u)
	{
		if (!m_analyzer || m_analyzerMicro != micro)
		{
			vuaot::PipeConfig cfg;
			cfg.vuIndex = m_vuIndex;
			cfg.flagHack = EmuConfig.Speedhacks.vuFlagHack;
			cfg.xgkickHack = EmuConfig.Gamefixes.XgKickHack;
			cfg.ibitHack = false;
			m_analyzer = std::make_unique<vuaot::PipeAnalyzer>(micro, cfg);
			m_analyzerMicro = micro;
		}

		u8 wordMask[4096] = {};
		vuaot::g_pipeReadMask = wordMask;
		s_emitHostMath = m_vuIndex != 0 && EmuConfig.Speedhacks.vu1FastMath;
		vuaot::BlockResult br = m_analyzer->Analyze(startPC, entry, maxPairs);
		if (br.endKind == vuaot::BlockEnd::Cut)
		{
			u32 n = LastCutPoint(br);
			if (n < 3 && entry.viBackUp)
				n = 0;
			if (n != 0 && n != br.count)
				br = m_analyzer->Analyze(startPC, entry, n);
			else if (n == 0)
				br.count = 0;
		}
		vuaot::g_pipeReadMask = nullptr;

		auto blk = std::make_unique<VuTapeBlock>();
		blk->startPC = startPC;
		blk->stickySet = stickySet;
		blk->cycles = br.cycles;
		blk->pairs = br.count;
		blk->entry = br.entry;
		blk->end = br.end;
		blk->endPipes = FindEndPipes(br.end);
		blk->takenPC = br.takenPC;
		blk->fallPC = br.fallPC;
		blk->endTPC = br.endTPC;
		blk->endKind = static_cast<u8>(br.endKind);
		blk->qLane = static_cast<u8>(br.qLane & 1);
		blk->pLane = static_cast<u8>(br.pLane & 1);
		blk->remapMask = br.end.needExactMatch & 7u;

		blk->source.Keep(wordMask, micro, m_memSize);
		if (m_vuIndex != 0 && PacksIntegers() && br.count != 0)
			MarkPacks(blk.get(), br, micro);

		bool fallback = false;
		bool hasDT = false;
		if (br.count == 0 ||
			br.endKind == vuaot::BlockEnd::EvilJump ||
			br.endKind == vuaot::BlockEnd::MBit ||
			br.eBitOnBranch || br.tBitOnBranch || !br.tBitExits.empty())
		{
			fallback = true;
		}
		for (u32 i = 0; i < br.count; ++i)
		{
			const vuaot::MvuOp& o = br.ops[i];
			const vuaot::InstPair& p = br.insts[i];
			if (o.uOp.dBit || o.uOp.tBit)
				hasDT = true;
			if (o.isBadOp || o.lOp.badBranch || o.lOp.evilBranch)
				fallback = true;
			if (m_vuIndex == 0 && (p.upper.word & 0x20000000u))
				fallback = true;
			if (o.uOp.eBit && o.isBdelay)
				fallback = true;
			if (!o.lOp.isNOP && !o.uOp.iBit && p.lower.op == vuaot::LOp::Unknown)
				fallback = true;
			// When both halves write the same VF, the stepping interpreter skips the lower op, and microVU keeps the
			// side effects of LQI, LQD and RNEXT. Such a pair is left to the stepping interpreter.
			if (!o.lOp.isNOP && !o.uOp.iBit && o.lOp.noWriteVF &&
				o.uOp.VF_write.reg != 0 && o.uOp.VF_write.reg == o.lOp.VF_write.reg)
			{
				fallback = true;
			}
			// The stepping interpreter skips an FCSET next to a CLIP.
			if (p.upper.op == vuaot::UOp::CLIP && !o.lOp.isNOP && !o.uOp.iBit && p.lower.op == vuaot::LOp::FCSET)
				fallback = true;
		}

		blk->hasDTBit = hasDT;
		blk->scalarFallback = fallback;

		if (!fallback)
		{
			// Track exact Q countdown across pairs so stalled FDIV commits
			// (e.g. WAITQ dropping Q from >4 straight to 0) publish immediately.
			u32 qRem = entry.q;
			m_scratchTape.clear();
			m_scratchFmacs.clear();
			PreparedFt prepared;
			u32 cumCyc = 0;
			u32 divLandAt = 0; // the cycle a divide's flags land inside a stall, while that is still ahead
			u8 divLandSkip = 0; // the status instances written since, which land after it
			for (u32 i = 0; i < br.count; ++i)
			{
				const vuaot::MvuOp& o = br.ops[i];
				const vuaot::InstPair& p = br.insts[i];
				const u32 step = 1u + o.stall;
				const u32 qBefore = qRem;
				qRem = (qRem > step) ? (qRem - step) : 0u;
				const bool divCommitImm = o.doDivFlag && (qBefore > 4u) && (qRem == 0u);
				cumCyc += step;
				const u16 pairCyc = static_cast<u16>(cumCyc);
				if (divLandAt && cumCyc >= divLandAt)
				{
					VuTapeOp land{};
					land.fn = Op_DivLand;
					land.mask = static_cast<u8>(~divLandSkip & 0xFu);
					m_scratchTape.push_back(land);
					divLandAt = 0;
				}
				// microVU publishes these flags 4 cycles on, with this pair's status write, the stepping interpreter qRem
				// cycles on.
				const bool divInStall = o.doDivFlag && (qBefore > 4u) && (qRem > 0u) && (qRem < 4u);
				if (divInStall)
				{
					divLandAt = cumCyc + qRem;
					divLandSkip = 0;
				}
				if (divLandAt && (o.sFlag.doFlag || o.lOp.isFSSET || o.doDivFlag))
					divLandSkip |= static_cast<u8>(1u << (o.sFlag.write & 3u));

				if (divCommitImm)
				{
					VuTapeOp di{};
					di.fn = Op_DivSetImmediate;
					di.flags = static_cast<u8>(o.sFlag.write & 3u);
					di.extra = static_cast<u8>(o.sFlag.lastWrite & 3u);
					di.mask = (step >= 4u) ? 1u : 0u;
					m_scratchTape.push_back(di);
				}

				if (o.lOp.isNOP)
				{
					EmitUpper(m_scratchTape, m_scratchFmacs, prepared, o, p);
					if (!divCommitImm)
						EmitDivSet(m_scratchTape, o);
					if (o.uOp.iBit)
					{
						VuTapeOp li{};
						li.fn = Op_LoadI;
						li.imm = p.lower.word;
						m_scratchTape.push_back(li);
						prepared.Wrote(PreparedFt::kI);
					}
				}
				else if (!o.swapOps)
				{
					EmitUpper(m_scratchTape, m_scratchFmacs, prepared, o, p);
					if (!divCommitImm && (!o.lOp.isFSSET || divInStall))
						EmitDivSet(m_scratchTape, o);
					EmitLower(m_scratchTape, m_vuIndex, o, p, pairCyc);
					NoteLowerWrites(prepared, o, p.lower);
					// A divide that lands in the same cycle as an FSSET goes on top of it, one that lands first under it.
					if (!divCommitImm && o.lOp.isFSSET && !divInStall)
						EmitDivSet(m_scratchTape, o);
				}
				else if (o.backupVF)
				{
					const u8 vfReg = o.lOp.VF_write.reg;
					VuTapeOp bk{};
					bk.fn = Op_BackupVF;
					bk.fs = vfReg;
					m_scratchTape.push_back(bk);

					EmitLower(m_scratchTape, m_vuIndex, o, p, pairCyc);
					NoteLowerWrites(prepared, o, p.lower);

					VuTapeOp sw{};
					sw.fn = Op_SwapBackupVF;
					sw.fs = vfReg;
					m_scratchTape.push_back(sw);

					EmitUpper(m_scratchTape, m_scratchFmacs, prepared, o, p);
					if (!divCommitImm)
						EmitDivSet(m_scratchTape, o);

					VuTapeOp rs{};
					rs.fn = Op_RestoreBackupVF;
					rs.fs = vfReg;
					m_scratchTape.push_back(rs);
					prepared.Wrote(vfReg);
				}
				else
				{
					if (divInStall && o.lOp.isFSSET)
						EmitDivSet(m_scratchTape, o);
					EmitLower(m_scratchTape, m_vuIndex, o, p, pairCyc);
					NoteLowerWrites(prepared, o, p.lower);
					EmitUpper(m_scratchTape, m_scratchFmacs, prepared, o, p);
					if (!divCommitImm && !(divInStall && o.lOp.isFSSET))
						EmitDivSet(m_scratchTape, o);
				}

				// The pair after an XGKICK; if it is one too, that sends the first packet.
				if (m_vuIndex && o.doXGKICK && (o.uOp.iBit || p.lower.op != LOp::XGKICK))
				{
					VuTapeOp fire{};
					fire.fn = Op_KickFire;
					m_scratchTape.push_back(fire);
				}

				if (!o.lOp.isNOP && !o.uOp.iBit)
				{
					if (p.lower.op == vuaot::LOp::DIV || p.lower.op == vuaot::LOp::SQRT)
						qRem = 7u;
					else if (p.lower.op == vuaot::LOp::RSQRT)
						qRem = 13u;
				}
			}
			// A block that ends before the flags land leaves no pair to carry them.
			if (divLandAt)
			{
				fallback = true;
				blk->scalarFallback = true;
			}
		}

		if (!fallback)
		{
			// Compute ring remap orders and terminator.
			if (br.endKind == vuaot::BlockEnd::EBit)
			{
				blk->ebitFS = static_cast<u8>(vuaot::GetLastFlagInst(br.entry, br.mFC.xStatus, 0, 1) & 3);
				blk->ebitFM = static_cast<u8>(vuaot::GetLastFlagInst(br.entry, br.mFC.xMac, 1, 1) & 3);
				blk->ebitFC = static_cast<u8>(vuaot::GetLastFlagInst(br.entry, br.mFC.xClip, 2, 1) & 3);
				blk->ebitQInst = static_cast<u8>((br.qLane ^ (br.end.q ? 1 : 0)) & 1);
				blk->ebitPInst = static_cast<u8>((br.pLane ^ (br.end.p ? 1 : 0)) & 1);
				blk->ebitDivFlush = (br.end.q > 4);
				blk->ebitEndQRem = (br.end.q == 0 && br.qLane != br.ops.back().readQ) ? 1u : br.end.q;
				blk->ebitEndPRem = (m_vuIndex && br.end.p == 0 && br.pLane != br.ops.back().readP) ? 1u : br.end.p;

				VuTapeOp term{};
				term.fn = Op_Term_EBit;
				m_scratchTape.push_back(term);
			}
			else
			{
				int order[4];
				if (blk->remapMask & 1u)
				{
					vuaot::SortFlag(br.mFC.xStatus, order, br.mFC.cycles);
					for (int k = 0; k < 4; ++k) blk->sOrder[k] = static_cast<u8>(order[k] & 3);
				}
				if (blk->remapMask & 2u)
				{
					vuaot::SortFlag(br.mFC.xMac, order, br.mFC.cycles);
					for (int k = 0; k < 4; ++k) blk->mOrder[k] = static_cast<u8>(order[k] & 3);
				}
				if (blk->remapMask & 4u)
				{
					vuaot::SortFlag(br.mFC.xClip, order, br.mFC.cycles);
					for (int k = 0; k < 4; ++k) blk->cOrder[k] = static_cast<u8>(order[k] & 3);
				}

				constexpr u8 same[4] = {0, 1, 2, 3};
				if (!std::memcmp(blk->sOrder, same, 4))
					blk->remapMask &= ~1u;
				if (!std::memcmp(blk->mOrder, same, 4))
					blk->remapMask &= ~2u;
				if (!std::memcmp(blk->cOrder, same, 4))
					blk->remapMask &= ~4u;

				const bool hasRemap = (blk->remapMask != 0u) || (blk->qLane != 0u) || (blk->pLane != 0u);
				VuTapeOp term{};
				switch (br.endKind)
				{
					case vuaot::BlockEnd::Branch:
					case vuaot::BlockEnd::Cut:
						term.fn = hasRemap ? Op_Term_Branch<true> : Op_Term_Branch<false>;
						break;
					case vuaot::BlockEnd::CondBranch:
						term.fn = hasRemap ? Op_Term_CondBranch<true> : Op_Term_CondBranch<false>;
						break;
					case vuaot::BlockEnd::Jump:
						term.fn = Op_Term_Jump;
						break;
					default:
						blk->scalarFallback = true;
						break;
				}
				if (!blk->scalarFallback)
					m_scratchTape.push_back(term);
			}

			if (!blk->scalarFallback)
			{
				u32 endStatus = 0;
				u32 endMac = 0;
				u32 endClip = 0;
				if (br.endKind == vuaot::BlockEnd::EBit)
				{
					endStatus = 1u << blk->ebitFS;
					endClip = 1u << blk->ebitFC;
				}
				for (u32 k = 0; k < 4 && br.endKind != vuaot::BlockEnd::EBit; ++k)
				{
					endStatus |= (br.end.needExactMatch & 1u) ? (1u << blk->sOrder[k]) : 0u;
					endMac |= (br.end.needExactMatch & 2u) ? (1u << blk->mOrder[k]) : 0u;
					endClip |= (br.end.needExactMatch & 4u) ? (1u << blk->cOrder[k]) : 0u;
				}
				blk->oldFlags = FindOldFlagReads(m_scratchTape, m_scratchFmacs, endStatus, endMac, endClip);
				// An FSSET that clears Z or S ends it, for the whole block.
				blk->endStickySet = stickySet && std::none_of(m_scratchTape.begin(), m_scratchTape.end(),
					[](const VuTapeOp& op) { return op.fn == Op_Fsset && (op.imm & 0xC0u) != 0xC0u; });
				const VuTapeBlock* self = blk.get();
				std::memcpy(&m_scratchTape.back().imm, &self, sizeof(self));
				m_stats.stickyFmacs += DropUnreadFlags(m_scratchTape, m_scratchFmacs, endStatus, endMac, blk->endStickySet);
				if (m_blocks.size() >= kMaxCachedBlocks || m_opCursor + m_scratchTape.size() > m_arenaCapacity)
				{
					// Arena or block table full: hard reset and re-insert this block cleanly.
					Reset();
				}
#ifdef PCSX2_RECOMPILER_TESTS
				u32 prepCount = 0;
				for (const VuTapeOp& tapOp : m_scratchTape)
				{
					if (tapOp.fn == Op_PrepareFt || tapOp.fn == Op_PrepareFtQI)
						prepCount++;
				}
				blk->prepareFtCount = prepCount;
#endif
				FoldPrepares(m_scratchTape);
#if VU_TAPE_DIRECT_THREADED
				FusePairs(m_scratchTape);
#endif
				blk->ops = m_opArena.get() + m_opCursor;
				std::memcpy(blk->ops, m_scratchTape.data(), m_scratchTape.size() * sizeof(VuTapeOp));
				m_opCursor += m_scratchTape.size();
				m_stats.blockCompiles++;
			}
		}
		if (blk->scalarFallback && m_blocks.size() >= kMaxCachedBlocks)
			Reset();

		VuTapeBlock* raw = blk.get();
		if (maxPairs != ~0u)
		{
			m_blocks.push_back(std::move(blk));
			return raw;
		}
		const u32 slot = (startPC / 8u) & (m_numSlots - 1u);
		raw->nextInBucket = m_buckets[slot];
		m_buckets[slot] = raw;
		m_live.push_back(raw);
		m_blocks.push_back(std::move(blk));
		return raw;
	}

	u32 m_vuIndex;
	u32 m_memSize;
	u32 m_numSlots;
	size_t m_arenaCapacity;
	size_t m_opCursor = 0;
	u32 m_resetGen = 0;
	bool m_lastXgKickHack = false;
	const u8* m_analyzerMicro = nullptr;
	std::unique_ptr<vuaot::PipeAnalyzer> m_analyzer;
	VuPackedAdd::Finder m_packs;
	// For every line of micro memory the VF registers its MINIi and MAXi read, and in bit 0 whether it has a packing limit.
	std::array<u32, VU1_PROGSIZE / 64u> m_lineLimits;
	u64 m_changedLines[4] = {~UINT64_C(0), ~UINT64_C(0), ~UINT64_C(0), ~UINT64_C(0)}; // lines m_lineLimits is old for
	bool m_microChanged = true;
	bool m_packLimits = false; // an I constant somewhere in micro memory is a packing limit
	u32 m_limited = 0; // the VF registers a MINIi or MAXi somewhere in there reads
	bool m_packLimitCarried = false; // a block was made for an I from before it
	std::unique_ptr<VuTapeOp[]> m_opArena;
	std::vector<VuTapeBlock*> m_buckets;
	std::vector<VuTapeBlock*> m_retired; // per slot, chained through nextInBucket
	std::vector<VuTapeBlock*> m_live;
	std::vector<std::unique_ptr<VuTapeBlock>> m_blocks;
	std::vector<std::unique_ptr<VuTapeBlock>> m_oldBlocks;
	std::vector<VuTapeOp> m_scratchTape;
	std::vector<FlagFmac> m_scratchFmacs;
	Stats m_stats{};
};

static __fi VuCache& GetCache(u32 vuIndex)
{
	static VuCache s_vu0(0);
	static VuCache s_vu1(1);
	return vuIndex ? s_vu1 : s_vu0;
}

// ---------------------------------------------------------------------------
//  Entry / Mid-program exit synchronization with VURegs
// ---------------------------------------------------------------------------

static bool IsScalarPipeClean(const VURegs* vu)
{
	return vu->fmaccount == 0 &&
	       vu->ialucount == 0 &&
	       vu->fdiv.enable == 0 &&
	       vu->efu.enable == 0 &&
	       vu->ebit == 0 &&
	       vu->branch == 0 &&
	       vu->VIBackupCycles == 0 &&
	       !vu->takedelaybranch;
}

static void InitCtxFromCleanVuRegs(VuExecCtx& ctx, const VURegs* vu, u32 vuIndex, s64 remaining)
{
	std::memset(&ctx, 0, sizeof(ctx));
	const u32 s = vu->VI[REG_STATUS_FLAG].UL & 0xFFFu;
	const u32 m = vu->VI[REG_MAC_FLAG].UL & 0xFFFFu;
	const u32 c = vu->VI[REG_CLIP_FLAG].UL & 0xFFFFFFu;
	for (int i = 0; i < 4; ++i)
	{
		ctx.statusRing[i] = StatusFromValue(s);
		ctx.macRing[i] = VuNeonInterp::LanesFromMac(m);
		ctx.clipRing[i] = c;
	}
	ctx.sticky = ctx.statusRing[3].sticky;
	ctx.qPipe[0] = ctx.qPipe[1] = vu->VI[REG_Q].UL;
	ctx.pPipe[0] = ctx.pPipe[1] = vu->VI[REG_P].UL;
	ctx.lastMac = ctx.macRing[3];
	ctx.vuIndex = static_cast<u8>(vuIndex);
	ctx.blockStartCycle = vu->cycle;
	ctx.endCycle = vu->cycle + remaining;
	ctx.nextPC = vu->VI[REG_TPC].UL & (vuIndex ? VU1_PROGMASK : VU0_PROGMASK);
}

static void SyncCtxToVuRegs(VURegs* vu, const VuExecCtx& ctx)
{
	const vuaot::PipeState& endState = ctx.curBlock->end;
	const EndPipes& endPipes = ctx.curBlock->endPipes;

	// Sync Q / FDIV pipe.
	vu->VI[REG_Q].UL = ctx.qPipe[0];
	if (endState.q > 0)
	{
		vu->fdiv.enable = 1;
		vu->fdiv.sCycle = ctx.blockStartCycle;
		vu->fdiv.Cycle = endState.q;
		vu->fdiv.reg.UL = ctx.qPipe[1];
		vu->fdiv.statusflag = ctx.divFlag;
		vu->q.UL = ctx.qPipe[1];
	}
	else
	{
		vu->fdiv.enable = 0;
		vu->q.UL = ctx.qPipe[0];
	}

	// Sync P / EFU pipe (VU1 only).
	vu->VI[REG_P].UL = ctx.pPipe[0];
	if (ctx.vuIndex != 0u && endState.p > 0)
	{
		vu->efu.enable = 1;
		vu->efu.sCycle = ctx.blockStartCycle;
		vu->efu.Cycle = endState.p;
		vu->efu.reg.UL = ctx.pPipe[1];
		vu->p.UL = ctx.pPipe[1];
	}
	else
	{
		vu->efu.enable = 0;
		vu->p.UL = ctx.pPipe[0];
	}

	// Sync visible and in-flight flags + FMAC VF stalls.
	const bool exactS = (endState.needExactMatch & 1u) != 0u;
	const bool exactM = (endState.needExactMatch & 2u) != 0u;
	const bool exactC = (endState.needExactMatch & 4u) != 0u;

	u32 statusRing[4];
	u32 macRing[4];
	for (u32 i = 0; i < 4; ++i)
	{
		statusRing[i] = StatusValue(ctx.statusRing[i]);
		macRing[i] = VuNeonInterp::MacFromLanes(ctx.macRing[i]);
	}
	const u32 lastMac = VuNeonInterp::MacFromLanes(ctx.lastMac);

	const u32 sNow = exactS ? statusRing[0] : statusRing[(((endState.flagInfo >> 2) - 1u) & 3u)];
	const u32 mNow = exactM ? macRing[0] : lastMac;
	const u32 cNow = exactC ? ctx.clipRing[0] : ctx.clipRing[(((endState.flagInfo >> 6) - 1u) & 3u)];

	// From 4 cycles before it lands a divide is in the newest status, and an FSSET after it may have cleared its bits.
	if (!exactS && endState.q <= 4)
		vu->fdiv.statusflag = sNow;

	vu->VI[REG_STATUS_FLAG].UL = sNow;
	vu->VI[REG_MAC_FLAG].UL = mNow;
	vu->VI[REG_CLIP_FLAG].UL = cNow;
	vu->statusflag = exactS ? statusRing[3] : sNow;
	vu->macflag = exactM ? macRing[3] : lastMac;
	vu->clipflag = exactC ? ctx.clipRing[3] : cNow;

	vu->fmacreadpos = 0;
	vu->fmacwritepos = 0;
	vu->fmaccount = 0;
	std::memset(vu->fmac, 0, sizeof(vu->fmac));

	for (u32 d = 1; d <= 4; ++d)
	{
		const auto& [reg0, mask0, reg1, mask1] = endPipes.vf[d - 1u];

		// ring[i] is what the op at cycle + 1 + i sees, so the entry done at cycle + d carries ring[d - 1].
		const u32 slot = d - 1u;
		const u32 prevSlot = (d >= 2u) ? d - 2u : 0u;
		const u32 sPrev = exactS ? statusRing[prevSlot] : sNow;
		const u32 sVal = exactS ? statusRing[slot] : sNow;
		const u32 mPrev = exactM ? macRing[prevSlot] : mNow;
		const u32 mVal = exactM ? macRing[slot] : mNow;
		const u32 cPrev = exactC ? ctx.clipRing[prevSlot] : cNow;
		const u32 cVal = exactC ? ctx.clipRing[slot] : cNow;

		const bool flagChanged = (sVal != sPrev) || (mVal != mPrev) || (cVal != cPrev);
		if (reg0 || flagChanged)
		{
			fmacPipe& fp = vu->fmac[vu->fmacwritepos];
			fp.regupper = reg0;
			fp.xyzwupper = mask0;
			fp.reglower = reg1;
			fp.xyzwlower = mask1;
			fp.sCycle = ctx.blockStartCycle;
			fp.Cycle = d;
			fp.macflag = mVal;
			fp.statusflag = sVal;
			fp.clipflag = cVal;
			fp.flagreg = 0;
			if (cVal != cPrev)
				fp.flagreg |= (1 << REG_CLIP_FLAG);
			if (((sPrev ^ sVal) & 0xFC0u) != 0u)
				fp.flagreg |= (1 << REG_STATUS_FLAG);
			vu->fmacwritepos = (vu->fmacwritepos + 1u) & 3u;
			vu->fmaccount++;
		}
	}

	// Sync IALU (ILW/ILWR) stalls.
	vu->ialureadpos = 0;
	vu->ialuwritepos = 0;
	vu->ialucount = 0;
	std::memset(vu->ialu, 0, sizeof(vu->ialu));
	for (u32 d = 1; d <= 4; ++d)
	{
		const u32 regMask = endPipes.vi[d - 1u];
		if (regMask)
		{
			ialuPipe& ip = vu->ialu[vu->ialuwritepos];
			ip.reg = static_cast<int>(regMask);
			ip.sCycle = ctx.blockStartCycle;
			ip.Cycle = d;
			vu->ialuwritepos = (vu->ialuwritepos + 1u) & 3u;
			vu->ialucount++;
		}
	}

	// Sync VI branch backup window.
	if (endState.viBackUp != 0)
	{
		vu->VIBackupCycles = 4;
		vu->VIRegNumber = endState.viBackUp;
		vu->VIOldValue = ctx.viBackup;
		std::memset(vu->VIWrites, 0, sizeof(vu->VIWrites));
		vu->VIWrites[0] = VIWriteRec{ctx.viBackup, endState.viBackUp, static_cast<u8>(ctx.blockStartCycle)};
	}
	else
	{
		vu->VIBackupCycles = 0;
	}

	// Sync XGKICK elapsed cycles on VU1 mid-program exit.
	if (ctx.vuIndex != 0u && vu->xgkickenable && vu->cycle > vu->xgkicklastcycle)
		_vuXGKICKTransfer(static_cast<s32>((vu->cycle - vu->xgkicklastcycle) - 1), false);

	vu->branch = 0;
	vu->ebit = 0;
	vu->takedelaybranch = false;
}

} // namespace

// Most slices that end in the middle of a program are followed by one that goes on from s_vu0Run, so what only VURegs'
// readers need waits for one of them to call this. VF, VI1 to VI15, ACC, the cycle and TPC are always up to date.
void SettleVu0()
{
	if (std::exchange(s_vu0Run.owed, false))
		SyncCtxToVuRegs(&VU0, s_vu0Run.ctx);
}

void Reset(u32 vuIndex)
{
	GetCache(vuIndex).Reset();
}

void Clear(u32 vuIndex, u32 addr, u32 size)
{
	GetCache(vuIndex).Clear(addr, size);
}

static bool InitCtxFromVuRegs(VuExecCtx& ctx, vuaot::PipeState& entryState, const VURegs* vu, u32 vuIndex, s64 remaining)
{
	if (vu->ebit != 0 || vu->branch != 0 || vu->takedelaybranch)
		return false;

	entryState = vuaot::PipeState{};
	// A packing limit loaded into I before the run stopped still holds (exponent 0x96, as VuPackedAdd.h has it).
	entryState.packLimit = vuIndex != 0 && PacksIntegers() && ((vu->VI[REG_I].UL >> 23) & 0xFFu) == 0x96u;
	if (IsScalarPipeClean(vu))
	{
		InitCtxFromCleanVuRegs(ctx, vu, vuIndex, remaining);
		entryState.needExactMatch = 2; // an FM* can read MAC flags older than the run
		return true;
	}

	// Rebuilds the analyser's state from the pipes in VURegs, so that a run that stopped in the middle of a program (a
	// short slice, a loaded state) continues on the tape.
	std::memset(&ctx, 0, sizeof(ctx));
	ctx.vuIndex = static_cast<u8>(vuIndex);
	ctx.blockStartCycle = vu->cycle;
	ctx.endCycle = vu->cycle + remaining;
	ctx.nextPC = vu->VI[REG_TPC].UL & (vuIndex ? VU1_PROGMASK : VU0_PROGMASK);

	// Q: with a divide in its last 4 cycles, when a tape would have its flags in the status ring already, the stepping
	// interpreter goes first.
	ctx.qPipe[0] = vu->VI[REG_Q].UL;
	ctx.qPipe[1] = ctx.qPipe[0];
	if (vu->fdiv.enable)
	{
		const s64 rem = static_cast<s64>(vu->fdiv.sCycle + vu->fdiv.Cycle) - static_cast<s64>(vu->cycle);
		if (rem <= 4 || rem > 15)
			return false;
		entryState.q = static_cast<u8>(rem);
		ctx.qPipe[1] = vu->fdiv.reg.UL;
		ctx.divFlag = vu->fdiv.statusflag;
	}

	// P / EFU pipe (VU1 only): bail if rem <= 1 (optimizePipeState flips p_ on 1).
	ctx.pPipe[0] = vu->VI[REG_P].UL;
	ctx.pPipe[1] = ctx.pPipe[0];
	if (vuIndex != 0u && vu->efu.enable)
	{
		const s64 rem = static_cast<s64>(vu->efu.sCycle + vu->efu.Cycle) - static_cast<s64>(vu->cycle);
		if (rem <= 1 || rem > 60)
			return false;
		entryState.p = static_cast<u8>(rem);
		ctx.pPipe[1] = vu->efu.reg.UL;
	}

	// VI backup window: only a fresh window (4) matches PipeState::viBackUp directly.
	if (vu->VIBackupCycles != 0)
	{
		if (vu->VIBackupCycles != 4 || vu->VIRegNumber == 0 || vu->VIRegNumber >= 16)
			return false;
		entryState.viBackUp = static_cast<u8>(vu->VIRegNumber);
		ctx.viBackup = static_cast<u16>(vu->VIOldValue);
	}

	// The first tape op runs at cycle + 1, so ring[d] holds the flags the stepping interpreter would see at cycle + 1 + d:
	// every FMAC done by then is flushed.
	u32 s = vu->VI[REG_STATUS_FLAG].UL & 0xFFFu;
	u32 m = vu->VI[REG_MAC_FLAG].UL & 0xFFFFu;
	u32 c = vu->VI[REG_CLIP_FLAG].UL & 0xFFFFFFu;
	for (u32 d = 0; d < 4; ++d)
	{
		const u64 target = vu->cycle + 1 + d;
		for (u32 k = 0; k < vu->fmaccount; ++k)
		{
			const fmacPipe& fp = vu->fmac[(vu->fmacreadpos + k) & 3u];
			const u64 done = fp.sCycle + fp.Cycle;
			if (done > vu->cycle + 4)
				return false;
			if (d == 0 ? done <= target : done == target)
			{
				if (fp.flagreg & (1 << REG_CLIP_FLAG))
					c = fp.clipflag & 0xFFFFFFu;
				if (fp.flagreg & (1 << REG_STATUS_FLAG))
					s = (s & 0x30u) | (fp.statusflag & 0xFC0u) | (fp.statusflag & 0xFu);
				else
					s = (s & 0xFF0u) | (fp.statusflag & 0x3C0u) | (fp.statusflag & 0xFu);
				m = fp.macflag & 0xFFFFu;
			}
		}
		ctx.statusRing[d] = StatusFromValue(s);
		ctx.macRing[d] = VuNeonInterp::LanesFromMac(m);
		ctx.clipRing[d] = c;
	}
	ctx.sticky = ctx.statusRing[3].sticky;
	ctx.lastMac = VuNeonInterp::LanesFromMac(vu->macflag);

	for (u32 k = 0; k < vu->fmaccount; ++k)
	{
		const fmacPipe& fp = vu->fmac[(vu->fmacreadpos + k) & 3u];
		const s64 rem = static_cast<s64>(fp.sCycle + fp.Cycle) - static_cast<s64>(vu->cycle);
		if (rem >= 2 && rem <= 4)
		{
			const u8 rv = static_cast<u8>(rem);
			auto apply = [&](u32 reg, u32 xyzw) {
				if (reg == 0 || reg >= 32)
					return;
				if (xyzw & 8u) entryState.VF[reg].x = std::max<u8>(entryState.VF[reg].x, rv);
				if (xyzw & 4u) entryState.VF[reg].y = std::max<u8>(entryState.VF[reg].y, rv);
				if (xyzw & 2u) entryState.VF[reg].z = std::max<u8>(entryState.VF[reg].z, rv);
				if (xyzw & 1u) entryState.VF[reg].w = std::max<u8>(entryState.VF[reg].w, rv);
			};
			apply(fp.regupper, fp.xyzwupper);
			apply(fp.reglower, fp.xyzwlower);
		}
	}

	for (u32 k = 0; k < vu->ialucount; ++k)
	{
		const ialuPipe& ip = vu->ialu[(vu->ialureadpos + k) & 3u];
		const s64 rem = static_cast<s64>(ip.sCycle + ip.Cycle) - static_cast<s64>(vu->cycle);
		if (rem > 4)
			return false;
		if (rem >= 2)
		{
			for (u32 r = 1; r < 16; ++r)
			{
				if (ip.reg & (1 << r))
					entryState.VI[r] = std::max<u8>(entryState.VI[r], static_cast<u8>(rem));
			}
		}
	}

	entryState.needExactMatch = 7;
	return true;
}

// For a change to VU0's flags or Q, or a new program: the next run starts from VURegs.
void ForgetVu0Run()
{
	SettleVu0();
	s_vu0Run.valid = false;
}

template <u32 vuIndex>
static void Run(u32 maxCycles, u64 startCycles, bool* mtvuRunning)
{
	if (!g_enabled)
		return;

	VURegs* vu = &vuRegs[vuIndex];
	const bool mtvu = (vuIndex != 0u) && THREAD_VU1;
	if (mtvu)
	{
		if (mtvuRunning && !*mtvuRunning)
			return;
	}
	else
	{
		const u32 runBit = vuIndex ? 0x100u : 0x1u;
		if (!(VU0.VI[REG_VPU_STAT].UL & runBit))
			return;
	}
	if (vuIndex == 0 && (vu->flags & VUFLAG_MFLAGSET))
		return;
	// vu1FastMath takes the game database's rounding.
	if (!VuNeonInterp::IsHostChopZero() && !(vuIndex != 0 && EmuConfig.Speedhacks.vu1FastMath))
		return;

	const s64 initialBudget = static_cast<s64>(maxCycles) - static_cast<s64>(vu->cycle - startCycles);
	if (initialBudget <= 0)
		return;

	VuCache& cache = GetCache(vuIndex);
	VuExecCtx vu1Ctx;
	VuExecCtx& ctx = vuIndex ? vu1Ctx : s_vu0Run.ctx;
	vuaot::PipeState initState;
	const vuaot::PipeState* curState = &initState;
	bool stickySet;
	if (vuIndex == 0 && s_vu0Run.valid && s_vu0Run.resetGen == cache.ResetGen() && ctx.blockStartCycle == vu->cycle &&
		ctx.nextPC == vu->VI[REG_TPC].UL)
	{
		ctx.endCycle = vu->cycle + initialBudget;
		curState = &ctx.curBlock->end;
		stickySet = ctx.curBlock->endStickySet;
	}
	else
	{
		if (vuIndex == 0)
			ForgetVu0Run();
		if (!InitCtxFromVuRegs(ctx, initState, vu, vuIndex, initialBudget))
			return;
		initState.xgkick = mtvu && vu1Thread.kickAddr >= 0;
		// StatusFromValue keeps the sticky bits in lane 0.
		const auto& ring = ctx.statusRing;
		const FlagLanes sticky = VuNeonInterp::AndLanes(VuNeonInterp::AndLanes(ring[0].sticky, ring[1].sticky),
			VuNeonInterp::AndLanes(ring[2].sticky, ring[3].sticky));
		stickySet = (std::bit_cast<std::array<u32, 4>>(sticky)[0] & 0xC0u) == 0xC0u;
	}

	const u32 dtMask = vuIndex ? 0xC00u : 0xCu;
	bool executedAny = false;

	for (;;)
	{
		VuTapeBlock* blk = ctx.nextBlock;
		if (!blk || blk->invalid)
		{
			const u32 prevGen = ctx.prevResetGen;
			blk = cache.LookupOrCompile(ctx.nextPC, *curState, stickySet, vu->Micro);
			ctx.nextBlock = blk;
			if (ctx.prevBlock && cache.ResetGen() == prevGen && !blk->scalarFallback && !blk->hasDTBit)
			{
				VuTapeBlock* prev = ctx.prevBlock;
				if (prev->endKind == static_cast<u8>(vuaot::BlockEnd::Jump))
					prev->fallLink = std::exchange(prev->takenLink, blk);
				else if (ctx.prevTaken)
					prev->takenLink = blk;
				else
					prev->fallLink = blk;
			}
			ctx.prevBlock = nullptr;
		}

		const u32 fbrst = mtvu ? vu1Thread.vuFBRST : VU0.VI[REG_FBRST].UL;
		if (blk->scalarFallback || (blk->hasDTBit && (fbrst & dtMask)))
		{
			cache.MutableStats().scalarFallbacks++;
			break;
		}

		// Never overshoot the caller's cycle budget (enforces exact VU0 clock & VU1 budget).
		blk = cache.FitBlock(blk, static_cast<s64>(ctx.endCycle - ctx.blockStartCycle), vu->Micro);
		if (!blk)
			break;

		ctx.prevResetGen = cache.ResetGen();
		ctx.stopReason = static_cast<u8>(StopReason::None);
		executedAny = true;
		if (vuIndex == 0)
			s_vu0Run.owed = false;

		VuVecs vec = {std::bit_cast<Vec>(vu->ACC), ctx.sticky, VuNeonInterp::SplatLanes(0x80000001u), VuNeonInterp::SplatLanes(0u)};
		FtParts parts = {};
#if VU_TAPE_DIRECT_THREADED
		blk->ops[0].fn(&ctx, blk->ops, vu, vu->Mem, static_cast<s64>(ctx.endCycle - ctx.blockStartCycle), 0, vec, parts);
#else
		const VuTapeOp* pc = blk->ops;
		u8* mem = vu->Mem;
		s64 left = static_cast<s64>(ctx.endCycle - ctx.blockStartCycle);
		u64 taken = 0;
		while (pc)
			pc = pc->fn(&ctx, pc, vu, mem, left, taken, vec, parts);
#endif

		if (ctx.stopReason == static_cast<u8>(StopReason::EBit))
		{
			if (vuIndex == 0)
				s_vu0Run.valid = false;
			if (mtvu && mtvuRunning)
				*mtvuRunning = false;
			return;
		}

		curState = &ctx.curBlock->end;
		stickySet = ctx.curBlock->endStickySet;
		if (ctx.blockStartCycle >= ctx.endCycle)
			break;
	}

	if (!executedAny)
		return;
	vu->cycle = ctx.blockStartCycle;
	vu->VI[REG_TPC].UL = ctx.nextPC;
	if (vuIndex != 0)
		return SyncCtxToVuRegs(vu, ctx);
	s_vu0Run.resetGen = ctx.prevResetGen;
	s_vu0Run.valid = true;
	s_vu0Run.owed = true;
	if (EmuConfig.Cpu.Recompiler.EnableEE) // its code reads VURegs without asking
		SettleVu0();
}

void Execute(u32 vuIndex, u32 maxCycles, u64 startCycles, bool* mtvuRunning)
{
	vuIndex ? Run<1>(maxCycles, startCycles, mtvuRunning) : Run<0>(maxCycles, startCycles, mtvuRunning);
}

Stats GetStats(u32 vuIndex)
{
	return GetCache(vuIndex).GetStats();
}

void ResetStats(u32 vuIndex)
{
	GetCache(vuIndex).MutableStats() = Stats{};
}

void SetEnabled(bool enabled)
{
	g_enabled = enabled;
}

bool IsEnabled()
{
	return g_enabled;
}

#ifdef PCSX2_RECOMPILER_TESTS
size_t GetCachedBlockCountForTest(u32 vuIndex)
{
	return GetCache(vuIndex).CachedBlockCount();
}

size_t GetBlockPrepareFtCountForTest(u32 vuIndex, u32 startPC)
{
	return GetCache(vuIndex).BlockPrepareFtCount(startPC);
}
#endif

} // namespace VuCachedInterp
