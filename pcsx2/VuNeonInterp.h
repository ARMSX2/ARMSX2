// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "EeFpuModel.h"
#include "R5900OpcodeTables.h"
#include "VU.h"
#include "VUflags.h"
#include "common/FPControl.h"

#include <algorithm>
#include <array>
#include <bit>

#if defined(__aarch64__) || defined(_M_ARM64)
#define VU_NEON_INTERP 1
#include <arm_neon.h>
#else
#define VU_NEON_INTERP 0
#endif

namespace VuNeonInterp
{
#if VU_NEON_INTERP
using Vec = uint32x4_t;
#else
struct alignas(16) Vec
{
	u32 v[4];
};
#endif

// FMAC flags, one word per lane: bit 0 zero, bit 1 underflow, bit 2 overflow, bit 31 sign.
using FlagLanes = Vec;

struct FtParts // from PrepareFt
{
	Vec b;
	Vec whole;
	Vec rest;
	Vec range;
};

struct FmacFlags
{
	FlagLanes mac;
	FlagLanes sticky; // mac, and for MADD and MSUB the product's flags
};

static __fi u32 LaneFlags(const EeFpuModel::Result& r)
{
	const u32 sign = r.bits & 0x80000000u;
	if (r.overflow)
		return sign | 4u;
	if (r.underflow)
		return sign | 3u;
	return sign | ((r.bits & 0x7FFFFFFFu) == 0u ? 1u : 0u);
}

static __fi FlagLanes OrLanes(const FlagLanes& a, const FlagLanes& b)
{
#if VU_NEON_INTERP
	return vorrq_u32(a, b);
#else
	return {{a.v[0] | b.v[0], a.v[1] | b.v[1], a.v[2] | b.v[2], a.v[3] | b.v[3]}};
#endif
}

static __fi FlagLanes AndLanes(const FlagLanes& a, const FlagLanes& b)
{
#if VU_NEON_INTERP
	return vandq_u32(a, b);
#else
	return {{a.v[0] & b.v[0], a.v[1] & b.v[1], a.v[2] & b.v[2], a.v[3] & b.v[3]}};
#endif
}

static __fi FlagLanes MakeLanes(u32 x, u32 yzw)
{
	return std::bit_cast<FlagLanes>(std::array<u32, 4>{x, yzw, yzw, yzw});
}

static __fi Vec SplatLanes(u32 v)
{
	return MakeLanes(v, v);
}

static __fi u32 MacFromLanes(const FlagLanes& lanes)
{
#if VU_NEON_INTERP
	alignas(16) static constexpr s32 place[4] = {3, 2, 1, 0};
	const uint32x4_t zs = vorrq_u32(vandq_u32(lanes, vdupq_n_u32(1u)), vshrq_n_u32(lanes, 27));
	const uint32x4_t u = vshlq_n_u32(vandq_u32(lanes, vdupq_n_u32(2u)), 7);
	const uint32x4_t o = vshlq_n_u32(vandq_u32(lanes, vdupq_n_u32(4u)), 10);
	return vaddvq_u32(vshlq_u32(vorrq_u32(zs, vorrq_u32(u, o)), vld1q_s32(place)));
#else
	u32 mac = 0;
	for (u32 i = 0; i < 4; i++)
		mac |= ((lanes.v[i] & 1u) | ((lanes.v[i] >> 31) << 4) | ((lanes.v[i] & 2u) << 7) | ((lanes.v[i] & 4u) << 10)) << (3 - i);
	return mac;
#endif
}

static __fi FlagLanes LanesFromMac(u32 mac)
{
	std::array<u32, 4> v;
	for (u32 i = 0; i < 4; i++)
	{
		const u32 m = mac >> (3 - i);
		v[i] = (m & 1u) | ((m & 0x10u) << 27) | ((m & 0x100u) >> 7) | ((m & 0x1000u) >> 10);
	}
	return std::bit_cast<FlagLanes>(v);
}

// The Z, S, U and O status bits.
static __fi u32 StatusFromLanes(const FlagLanes& lanes)
{
	const auto v = std::bit_cast<std::array<u64, 2>>(lanes);
	const u64 half = v[0] | v[1];
	const u32 any = static_cast<u32>(half | (half >> 32));
	return (any & 1u) | ((any >> 31) << 1) | ((any & 6u) << 1);
}

static __fi FlagLanes LanesFromStatus(u32 status)
{
	return MakeLanes((status & 1u) | ((status & 2u) << 30) | ((status & 0xCu) >> 1), 0u);
}

namespace detail
{
static __fi u32 ProductStickyScalar(const EeFpuModel::Result& s)
{
	const u32 sign = (s.bits >> 30) & 0x2u;
	if (s.overflow)
		return sign | 0x8u;
	if (s.underflow)
		return sign | 0x5u;
	return sign | ((s.bits & 0x7FFFFFFFu) == 0 ? 0x1u : 0u);
}

// Runs op on each active lane. A multiply-accumulate also hands back its product's flags.
template <typename LaneOp>
static __fi FmacFlags ForLanes(VECTOR* dst, u32 xyzw, LaneOp op)
{
	std::array<u32, 4> mac{}, sticky{};
	for (int lane = 0; lane < 4; ++lane)
	{
		if (((xyzw >> (3 - lane)) & 1u) == 0u)
			continue;
		const EeFpuModel::Result r = op(lane, sticky[lane]);
		if (dst)
			dst->UL[lane] = r.overflow ? (r.bits | 0x7FFFFFFFu) : r.bits;
		mac[lane] = LaneFlags(r);
		sticky[lane] |= mac[lane];
	}
	return {std::bit_cast<FlagLanes>(mac), std::bit_cast<FlagLanes>(sticky)};
}

template <bool HostChop>
static __fi EeFpuModel::Result AddSubLane(u32 a, u32 b, bool issub)
{
	if (HostChop && EeFpuModel::Chop::AddSubOperand(a) && EeFpuModel::Chop::AddSubOperand(b))
		return {EeFpuModel::Chop::AddSub(a, b, issub), false, false};
	return EeFpuModel::AddSub(a, b, issub);
}

template <bool HostChop>
static __fi EeFpuModel::Result MulLane(u32 a, u32 b)
{
	u32 product;
	if (HostChop && EeFpuModel::Chop::Mul(a, b, product))
		return {product, false, false};
	return EeFpuModel::Mul(a, b);
}

template <bool HostChop>
static __noinline FmacFlags AddSubScalar(VECTOR* dst, Vec a, Vec b, u32 xyzw, bool issub)
{
	const auto va = std::bit_cast<std::array<u32, 4>>(a);
	const auto vb = std::bit_cast<std::array<u32, 4>>(b);
	return ForLanes(dst, xyzw, [&](int lane, u32&) { return AddSubLane<HostChop>(va[lane], vb[lane], issub); });
}

template <bool HostChop>
static __noinline FmacFlags MulScalar(VECTOR* dst, Vec a, Vec b, u32 xyzw)
{
	const auto va = std::bit_cast<std::array<u32, 4>>(a);
	const auto vb = std::bit_cast<std::array<u32, 4>>(b);
	return ForLanes(dst, xyzw, [&](int lane, u32&) { return MulLane<HostChop>(va[lane], vb[lane]); });
}

template <bool HostChop>
static __fi EeFpuModel::Result MaddSubLane(u32 acc, u32 a, u32 b, bool issub, u32& productFlags)
{
	EeFpuModel::Result r = MulLane<HostChop>(a, b);
	productFlags = LaneFlags(r);
	if (!r.overflow)
		return AddSubLane<HostChop>(acc, r.bits, issub);
	r.bits ^= issub ? 0x80000000u : 0u; // the accumulator is never read
	return r;
}

template <bool HostChop>
static __noinline FmacFlags MaddSubScalar(VECTOR* dst, Vec acc, Vec a, Vec b, u32 xyzw, bool issub)
{
	const auto vacc = std::bit_cast<std::array<u32, 4>>(acc);
	const auto va = std::bit_cast<std::array<u32, 4>>(a);
	const auto vb = std::bit_cast<std::array<u32, 4>>(b);
	return ForLanes(dst, xyzw, [&](int lane, u32& productFlags) {
		return MaddSubLane<HostChop>(vacc[lane], va[lane], vb[lane], issub, productFlags);
	});
}

static __fi u32 FpMaxScalar(u32 a, u32 b)
{
	return (static_cast<s32>(a) < 0 && static_cast<s32>(b) < 0) ? std::min<s32>(a, b) : std::max<s32>(a, b);
}

static __fi u32 FpMinScalar(u32 a, u32 b)
{
	return (static_cast<s32>(a) < 0 && static_cast<s32>(b) < 0) ? std::max<s32>(a, b) : std::min<s32>(a, b);
}

template <u32 Offset>
static __fi u32 FloatToIntScalar(u32 uvalue)
{
	float fvalue = std::bit_cast<float>(uvalue);
	if constexpr (Offset != 0)
		fvalue *= std::bit_cast<float>(0x3f800000u + (Offset << 23));
	uvalue = std::bit_cast<u32>(fvalue);
	if ((uvalue & 0x7f800000u) >= 0x4f000000u)
		return (uvalue & 0x80000000u) ? 0x80000000u : 0x7fffffffu;
	return static_cast<u32>(static_cast<s32>(fvalue));
}

template <u32 Offset>
static __fi u32 IntToFloatScalar(u32 uvalue)
{
	float fvalue = static_cast<float>(static_cast<s32>(uvalue));
	if constexpr (Offset != 0)
		fvalue *= std::bit_cast<float>(0x3f800000u - (Offset << 23));
	return std::bit_cast<u32>(fvalue);
}

#if VU_NEON_INTERP

alignas(16) inline constexpr u32 kLaneMask[16][4] = {
	{0u, 0u, 0u, 0u},
	{0u, 0u, 0u, ~0u},
	{0u, 0u, ~0u, 0u},
	{0u, 0u, ~0u, ~0u},
	{0u, ~0u, 0u, 0u},
	{0u, ~0u, 0u, ~0u},
	{0u, ~0u, ~0u, 0u},
	{0u, ~0u, ~0u, ~0u},
	{~0u, 0u, 0u, 0u},
	{~0u, 0u, 0u, ~0u},
	{~0u, 0u, ~0u, 0u},
	{~0u, 0u, ~0u, ~0u},
	{~0u, ~0u, 0u, 0u},
	{~0u, ~0u, 0u, ~0u},
	{~0u, ~0u, ~0u, 0u},
	{~0u, ~0u, ~0u, ~0u},
};

inline constexpr auto kLaneFlagMask = [] {
	struct
	{
		alignas(16) u32 v[16][4];
	} t{};
	for (int m = 0; m < 16; m++)
	{
		for (int lane = 0; lane < 4; lane++)
			t.v[m][lane] = kLaneMask[m][lane] & 0x80000001u;
	}
	return t;
}();

alignas(16) inline constexpr u32 kClipWeightPos[4] = {0x01u, 0x04u, 0x10u, 0x00u};
alignas(16) inline constexpr u32 kClipWeightNeg[4] = {0x02u, 0x08u, 0x20u, 0x00u};
alignas(16) inline constexpr u8 kOpRotFs[16] = {4, 5, 6, 7, 8, 9, 10, 11, 0, 1, 2, 3, 12, 13, 14, 15};
alignas(16) inline constexpr u8 kOpRotFt[16] = {8, 9, 10, 11, 0, 1, 2, 3, 4, 5, 6, 7, 255, 255, 255, 255};

static __fi uint32x4_t RotateFs(uint32x4_t fs)
{
	return vreinterpretq_u32_u8(vqtbl1q_u8(vreinterpretq_u8_u32(fs), vld1q_u8(kOpRotFs)));
}

static __fi uint32x4_t RotateFt(uint32x4_t ft)
{
	return vreinterpretq_u32_u8(vqtbl1q_u8(vreinterpretq_u8_u32(ft), vld1q_u8(kOpRotFt)));
}

// The fast kernels need chop, and denormal operands read as zero.
static __fi bool IsFpcrChopZero()
{
	constexpr u64 want = FPControlRegister::RMODE_BITS | FPControlRegister::FZ_BIT;
	return (FPControlRegister::GetCurrent().bitmask & want) == want;
}

static __fi void StoreMasked(u32* dst, uint32x4_t val, u32 xyzw)
{
	if (xyzw == 0xFu) [[likely]]
	{
		vst1q_u32(dst, val);
		return;
	}
	if (xyzw == 0u)
		return;
	const uint32x4_t mask = vld1q_u32(kLaneMask[xyzw]);
	vst1q_u32(dst, vbslq_u32(mask, val, vld1q_u32(dst)));
}

static __fi void CommitMac(VURegs* VU, const FmacFlags& f)
{
	VU->macflag = (VU->macflag & ~0xFFFFu) | MacFromLanes(f.mac);
	VU->statusflag = (VU->statusflag & 0xFC0u) | StatusFromLanes(f.mac) | (StatusFromLanes(f.sticky) << 6);
}

// Without this the compiler rewrites arithmetic on a compare mask into longer bit tricks.
static __fi uint32x4_t Opaque(uint32x4_t v)
{
#if defined(__clang__) || defined(__GNUC__)
	__asm__("" : "+w"(v));
#endif
	return v;
}

// A denormal counts as zero here. In asm because the compiler turns the intrinsic into an integer test, where it does not.
static __fi uint32x4_t IsZero(uint32x4_t v)
{
#if defined(__clang__) || defined(__GNUC__)
	uint32x4_t zero;
	__asm__("fcmeq %0.4s, %1.4s, #0.0" : "=w"(zero) : "w"(v));
	return zero;
#else
	return vceqzq_f32(vreinterpretq_f32_u32(v));
#endif
}

static __fi uint32x4_t Lanes(uint32x4_t v) { return v; }
static __fi uint32x4_t Lanes(u32 v) { return vdupq_n_u32(v); }

// The kernels flag in `undecided` the lanes where EeFpuModel may answer differently; the caller redoes such an op.
// An exact product the PS2 gets one step low loses at most one unit before it is rounded, which changes no other product.
// A tail (what rounding drops) under 2^15 units depends on the multiplier array, so it stays undecided.
constexpr u32 kProductRange = 0xC0000001u;

// range moves the sure products, 2^-63 to 2^126, down to zero, but never a NaN.
static __fi uint32x4_t ProductOutOfRange(uint32x4_t twiceP, uint32x4_t zero, uint32x4_t range)
{
	const uint32x4_t mag = vaddq_u32(vsraq_n_u32(range, Opaque(zero), 2), twiceP);
	return Opaque(vcgtq_u32(mag, vdupq_n_u32(0xBE000000u)));
}

// tailScale is 2^31: below |p| * 2^-31 covers every tail under 2^15 units.
static __fi uint32x4_t ProductUndecided(float32x4_t p, float32x4_t tail, uint32x4_t twiceP, uint32x4_t zero, uint32x4_t range, uint32x4_t tailScale)
{
	const uint32x4_t shortTail = vandq_u32(Opaque(vcagtq_f32(p, vmulq_f32(tail, vreinterpretq_f32_u32(tailScale)))), vreinterpretq_u32_f32(tail));
	return vorrq_u32(shortTail, ProductOutOfRange(twiceP, zero, range));
}

static __fi uint32x4_t MulLanes(uint32x4_t a, uint32x4_t b, uint32x4_t& undecided, uint32x4_t tailScale = vdupq_n_u32(0x4F000000u))
{
	const float32x4_t fa = vreinterpretq_f32_u32(a);
	const float32x4_t fb = vreinterpretq_f32_u32(b);
	const uint32x4_t zero = Opaque(vorrq_u32(IsZero(a), IsZero(b)));
	const uint32x4_t digit7 = vandq_u32(vaddq_u32(b, vdupq_n_u32(0x2000u)), b);
	const uint32x4_t booth = vbslq_u32(vdupq_n_u32(0x8000u), veorq_u32(digit7, vshlq_n_u32(b, 4)), b);
	const uint32x4_t low = Opaque(vbicq_u32(vtstq_u32(booth, vdupq_n_u32(0x82AAu)), zero));
	// 2^-126 against the product's sign, or a zero of its sign.
	const uint32x4_t tiny = veorq_u32(vandq_u32(veorq_u32(a, b), vdupq_n_u32(0x80000000u)), vandq_u32(low, vdupq_n_u32(0x80800000u)));
	const float32x4_t p = vfmaq_f32(vreinterpretq_f32_u32(tiny), fa, fb);
	const uint32x4_t twiceP = Opaque(vshlq_n_u32(vreinterpretq_u32_f32(p), 1));
	undecided = ProductUndecided(p, vfmsq_f32(p, fa, fb), twiceP, zero, vdupq_n_u32(kProductRange), tailScale);
	return vreinterpretq_u32_f32(p);
}

// One ft for all lanes: its part runs on the integer side, a * whole + a * rest with whole + rest just under b.
static __fi uint32x4_t MulLanes(uint32x4_t a, u32 b, uint32x4_t& undecided)
{
	const u32 exp = (b >> 23) & 0xFFu;
	if (exp - 1u < 24u) [[unlikely]]
	{
		undecided = vdupq_n_u32(~0u); // rest would be a denormal
		return a;
	}
	const u32 sign = b & 0x80000000u;
	b = exp ? b : sign;
	const u32 booth = ((((b + 0x2000u) & b) ^ (b << 4)) & 0x8000u) | (b & 0x2AAu);
	const u32 whole = b - (booth ? 1u : 0u);
	const u32 rest = booth ? (b & 0xFF800000u) - 0x0B800001u : sign;

	const float32x4_t fa = vreinterpretq_f32_u32(a);
	const float32x2_t parts = vcreate_f32(whole | (static_cast<u64>(rest) << 32));
	const float32x4_t p = vfmaq_lane_f32(vmulq_lane_f32(fa, parts, 1), fa, parts, 0);
	const float32x4_t tail = vfmsq_f32(p, fa, vreinterpretq_f32_u32(vdupq_n_u32(b)));
	const uint32x4_t twiceP = Opaque(vshlq_n_u32(vreinterpretq_u32_f32(p), 1));
	undecided = ProductUndecided(p, tail, twiceP, IsZero(a), vdupq_n_u32(exp ? kProductRange : 0u), vdupq_n_u32(0x4F000000u));
	return vreinterpretq_u32_f32(p);
}

// Where an exact product comes out one step low, whole + rest lies just under b; elsewhere rest is zero.
// range lets a zero b have a zero product. A b below 2^-95 gets a NaN: always undecided.
static __fi FtParts PrepareFt(uint32x4_t b)
{
	const uint32x4_t digit7 = vandq_u32(vaddq_u32(b, vdupq_n_u32(0x2000u)), b);
	const uint32x4_t booth = Opaque(vbslq_u32(vdupq_n_u32(0x8000u), veorq_u32(digit7, vshlq_n_u32(b, 4)), b));
	const uint32x4_t low = Opaque(vtstq_u32(booth, vdupq_n_u32(0x82AAu)));
	const uint32x4_t exp = vaddq_u32(vshlq_n_u32(b, 1), vdupq_n_u32(0xFF000000u)); // from FF000000 up for a zero
	const uint32x4_t tooSmall = Opaque(vcgtq_u32(vdupq_n_u32(0x1F000000u), exp));
	const uint32x4_t nonzero = Opaque(vcgtq_u32(vdupq_n_u32(0xFF000000u), exp));
	const uint32x4_t power = vandq_u32(b, vdupq_n_u32(0xFF800000u));
	const uint32x4_t rest = vreinterpretq_u32_f32(vmulq_n_f32(vreinterpretq_f32_u32(power), std::bit_cast<float>(0x33FFFFFFu)));
	return {b, vorrq_u32(vaddq_u32(b, low), tooSmall), vandq_u32(rest, vorrq_u32(low, vdupq_n_u32(0x80000000u))),
		vandq_u32(nonzero, vdupq_n_u32(kProductRange))};
}

// b's power of two times 2^-31: times a's, 2^15 units of the product.
static __fi uint32x4_t PrepareShortScale(uint32x4_t b)
{
	const float32x4_t power = vreinterpretq_f32_u32(vandq_u32(b, vdupq_n_u32(0x7F800000u)));
	return vreinterpretq_u32_f32(vmulq_n_f32(power, 0x1p-31f));
}

template <int Lane>
static __fi uint32x4_t MulLanes(uint32x4_t a, const FtParts& ft, uint32x4_t& undecided, uint32x4_t shortScale)
{
	const float32x4_t fa = vreinterpretq_f32_u32(a);
	const float32x4_t p = vfmaq_laneq_f32(vmulq_laneq_f32(fa, vreinterpretq_f32_u32(ft.rest), Lane), fa, vreinterpretq_f32_u32(ft.whole), Lane);
	const float32x4_t tail = vfmsq_laneq_f32(p, fa, vreinterpretq_f32_u32(ft.b), Lane);
	const float32x4_t powerA = vreinterpretq_f32_u32(vandq_u32(a, vdupq_n_u32(0x7F800000u)));
	const float32x4_t limit = vmulq_laneq_f32(powerA, vreinterpretq_f32_u32(shortScale), Lane);
	const uint32x4_t shortTail = vandq_u32(Opaque(vcagtq_f32(limit, tail)), vreinterpretq_u32_f32(tail));
	undecided = vorrq_u32(shortTail, ProductOutOfRange(vshlq_n_u32(vreinterpretq_u32_f32(p), 1), IsZero(a), vdupq_laneq_u32(ft.range, Lane)));
	return vreinterpretq_u32_f32(p);
}

// The adder has one guard bit: the smaller operand loses what lies below it.
static __fi void GuardLanes(uint32x4_t a, uint32x4_t b, float32x4_t& ga, float32x4_t& gb)
{
	const uint32x4_t twiceA = vshlq_n_u32(a, 1);
	const uint32x4_t twiceB = vshlq_n_u32(b, 1);
	const uint32x4_t aSmaller = Opaque(vcgtq_u32(twiceB, twiceA));
	const uint8x16_t bytes = vabdq_u8(vreinterpretq_u8_u32(twiceA), vreinterpretq_u8_u32(twiceB));
	const uint32x4_t diff = vreinterpretq_u32_u8(bytes); // of the exponents, in the top byte
	const int32x4_t diffLess1 = vreinterpretq_s32_u32(vsraq_n_u32(vdupq_n_u32(~0u), diff, 24));
	const uint32x4_t within = Opaque(vcltq_u32(diff, vdupq_n_u32(25u << 24)));
	const uint32x4_t keep = vreinterpretq_u32_s32(vshlq_s32(vreinterpretq_s32_u32(within), diffLess1));
	// keep is the last to be ready, so only one op follows it.
	ga = vreinterpretq_f32_u32(vbslq_u32(Opaque(keep), a, Opaque(vbicq_u32(a, aSmaller))));
	gb = vreinterpretq_f32_u32(vbslq_u32(Opaque(keep), b, Opaque(vandq_u32(b, aSmaller))));
}

// Undecided: a sum of 2^127 or more, and a zero that is not an exact one.
static __fi uint32x4_t AddSubLanes(uint32x4_t a, uint32x4_t b, bool issub, uint32x4_t& undecided)
{
	float32x4_t ga, gb;
	GuardLanes(a, b, ga, gb);
	const float32x4_t sum = issub ? vsubq_f32(ga, gb) : vaddq_f32(ga, gb);
	const uint32x4_t cancels = issub ? vceqq_f32(ga, gb) : vceqq_f32(ga, vnegq_f32(gb));
	const uint32x4_t mag = vsraq_n_u32(vshlq_n_u32(vreinterpretq_u32_f32(sum), 1), Opaque(cancels), 8);
	undecided = vcgtq_u32(vsubq_u32(mag, vdupq_n_u32(0x00FFFFFFu)), vdupq_n_u32(0xFD000000u));
	return vreinterpretq_u32_f32(sum);
}

// A decided product is zero or at least 2^-63, so this sum cannot underflow.
static __fi uint32x4_t AccumulateLanes(uint32x4_t acc, uint32x4_t product, bool issub, uint32x4_t& undecided)
{
	float32x4_t ga, gp;
	GuardLanes(acc, product, ga, gp);
	const float32x4_t sum = issub ? vsubq_f32(ga, gp) : vaddq_f32(ga, gp);
	undecided = vornq_u32(undecided, Opaque(vcagtq_f32(vdupq_n_f32(0x1p127f), sum)));
	return vreinterpretq_u32_f32(sum);
}

static __fi bool AnyLane(uint32x4_t lanes, u32 xyzw)
{
	return vmaxvq_u32(vandq_u32(lanes, vld1q_u32(kLaneMask[xyzw]))) != 0u;
}

// The flags of a result or product that neither overflowed nor underflowed.
static __fi FlagLanes FastLanes(uint32x4_t val, u32 xyzw)
{
	return vandq_u32(vsriq_n_u32(val, vceqzq_u32(vshlq_n_u32(val, 1)), 31), vld1q_u32(kLaneFlagMask.v[xyzw]));
}

template <bool NeedFlags>
static __fi FmacFlags AddSubVecChop(VECTOR* dst, uint32x4_t a, uint32x4_t b, u32 xyzw, bool issub)
{
	uint32x4_t undecided;
	const uint32x4_t res = AddSubLanes(a, b, issub, undecided);
	if (AnyLane(undecided, xyzw)) [[unlikely]]
		return AddSubScalar<true>(dst, a, b, xyzw, issub);
	if (dst)
		StoreMasked(dst->UL, res, xyzw);
	if constexpr (!NeedFlags)
		return {};
	const FlagLanes mac = FastLanes(res, xyzw);
	return {mac, mac};
}

// Ft is four lanes or one value for all of them.
template <bool NeedFlags, typename Ft>
static __fi FmacFlags MulVecChop(VECTOR* dst, uint32x4_t a, Ft b, u32 xyzw)
{
	uint32x4_t undecided;
	const uint32x4_t res = MulLanes(a, b, undecided);
	if (AnyLane(undecided, xyzw)) [[unlikely]]
		return MulScalar<true>(dst, a, Lanes(b), xyzw);
	if (dst)
		StoreMasked(dst->UL, res, xyzw);
	if constexpr (!NeedFlags)
		return {};
	const FlagLanes mac = FastLanes(res, xyzw);
	return {mac, mac};
}

template <bool NeedFlags, typename Ft>
static __fi FmacFlags MaddSubVecChop(VECTOR* dst, uint32x4_t acc, uint32x4_t a, Ft b, u32 xyzw, bool issub)
{
	uint32x4_t undecided;
	const uint32x4_t product = MulLanes(a, b, undecided);
	const uint32x4_t res = AccumulateLanes(acc, product, issub, undecided);
	if (AnyLane(undecided, xyzw)) [[unlikely]]
		return MaddSubScalar<true>(dst, acc, a, Lanes(b), xyzw, issub);
	if (dst)
		StoreMasked(dst->UL, res, xyzw);
	if constexpr (!NeedFlags)
		return {};
	const FlagLanes mac = FastLanes(res, xyzw);
	return {mac, vorrq_u32(mac, FastLanes(product, xyzw))};
}

static __fi void AddSubVec(VURegs* VU, VECTOR* dst, uint32x4_t a, uint32x4_t b, u32 xyzw, bool issub)
{
	CommitMac(VU, IsFpcrChopZero() ? AddSubVecChop<true>(dst, a, b, xyzw, issub) : AddSubScalar<false>(dst, a, b, xyzw, issub));
}

template <typename Ft>
static __fi void MulVec(VURegs* VU, VECTOR* dst, uint32x4_t a, Ft b, u32 xyzw)
{
	CommitMac(VU, IsFpcrChopZero() ? MulVecChop<true>(dst, a, b, xyzw) : MulScalar<false>(dst, a, Lanes(b), xyzw));
}

template <typename Ft>
static __fi void MaddSubVec(VURegs* VU, VECTOR* dst, uint32x4_t acc, uint32x4_t a, Ft b, u32 xyzw, bool issub)
{
	CommitMac(VU, IsFpcrChopZero() ? MaddSubVecChop<true>(dst, acc, a, b, xyzw, issub) :
	                                 MaddSubScalar<false>(dst, acc, a, Lanes(b), xyzw, issub));
}

#endif // VU_NEON_INTERP
} // namespace detail

static __fi void Abs(VECTOR* dst, const VECTOR& fs, u32 xyzw)
{
#if VU_NEON_INTERP
	const uint32x4_t res = vbicq_u32(vld1q_u32(fs.UL), vdupq_n_u32(0x80000000u));
	detail::StoreMasked(dst->UL, res, xyzw);
#else
	if (xyzw & 8u) dst->UL[0] = fs.UL[0] & 0x7FFFFFFFu;
	if (xyzw & 4u) dst->UL[1] = fs.UL[1] & 0x7FFFFFFFu;
	if (xyzw & 2u) dst->UL[2] = fs.UL[2] & 0x7FFFFFFFu;
	if (xyzw & 1u) dst->UL[3] = fs.UL[3] & 0x7FFFFFFFu;
#endif
}

static __fi void Max(VECTOR* dst, const VECTOR& fs, const VECTOR& ft, u32 xyzw)
{
#if VU_NEON_INTERP
	const int32x4_t sa = vld1q_s32(fs.SL);
	const int32x4_t sb = vld1q_s32(ft.SL);
	const uint32x4_t bothNeg = vreinterpretq_u32_s32(vcltzq_s32(vandq_s32(sa, sb)));
	const uint32x4_t res = vreinterpretq_u32_s32(vbslq_s32(bothNeg, vminq_s32(sa, sb), vmaxq_s32(sa, sb)));
	detail::StoreMasked(dst->UL, res, xyzw);
#else
	if (xyzw & 8u) dst->UL[0] = detail::FpMaxScalar(fs.UL[0], ft.UL[0]);
	if (xyzw & 4u) dst->UL[1] = detail::FpMaxScalar(fs.UL[1], ft.UL[1]);
	if (xyzw & 2u) dst->UL[2] = detail::FpMaxScalar(fs.UL[2], ft.UL[2]);
	if (xyzw & 1u) dst->UL[3] = detail::FpMaxScalar(fs.UL[3], ft.UL[3]);
#endif
}

static __fi void MaxBroadcast(VECTOR* dst, const VECTOR& fs, u32 bc, u32 xyzw)
{
#if VU_NEON_INTERP
	const int32x4_t sa = vld1q_s32(fs.SL);
	const int32x4_t sb = vdupq_n_s32(static_cast<s32>(bc));
	const uint32x4_t bothNeg = vreinterpretq_u32_s32(vcltzq_s32(vandq_s32(sa, sb)));
	const uint32x4_t res = vreinterpretq_u32_s32(vbslq_s32(bothNeg, vminq_s32(sa, sb), vmaxq_s32(sa, sb)));
	detail::StoreMasked(dst->UL, res, xyzw);
#else
	if (xyzw & 8u) dst->UL[0] = detail::FpMaxScalar(fs.UL[0], bc);
	if (xyzw & 4u) dst->UL[1] = detail::FpMaxScalar(fs.UL[1], bc);
	if (xyzw & 2u) dst->UL[2] = detail::FpMaxScalar(fs.UL[2], bc);
	if (xyzw & 1u) dst->UL[3] = detail::FpMaxScalar(fs.UL[3], bc);
#endif
}

static __fi void Mini(VECTOR* dst, const VECTOR& fs, const VECTOR& ft, u32 xyzw)
{
#if VU_NEON_INTERP
	const int32x4_t sa = vld1q_s32(fs.SL);
	const int32x4_t sb = vld1q_s32(ft.SL);
	const uint32x4_t bothNeg = vreinterpretq_u32_s32(vcltzq_s32(vandq_s32(sa, sb)));
	const uint32x4_t res = vreinterpretq_u32_s32(vbslq_s32(bothNeg, vmaxq_s32(sa, sb), vminq_s32(sa, sb)));
	detail::StoreMasked(dst->UL, res, xyzw);
#else
	if (xyzw & 8u) dst->UL[0] = detail::FpMinScalar(fs.UL[0], ft.UL[0]);
	if (xyzw & 4u) dst->UL[1] = detail::FpMinScalar(fs.UL[1], ft.UL[1]);
	if (xyzw & 2u) dst->UL[2] = detail::FpMinScalar(fs.UL[2], ft.UL[2]);
	if (xyzw & 1u) dst->UL[3] = detail::FpMinScalar(fs.UL[3], ft.UL[3]);
#endif
}

static __fi void MiniBroadcast(VECTOR* dst, const VECTOR& fs, u32 bc, u32 xyzw)
{
#if VU_NEON_INTERP
	const int32x4_t sa = vld1q_s32(fs.SL);
	const int32x4_t sb = vdupq_n_s32(static_cast<s32>(bc));
	const uint32x4_t bothNeg = vreinterpretq_u32_s32(vcltzq_s32(vandq_s32(sa, sb)));
	const uint32x4_t res = vreinterpretq_u32_s32(vbslq_s32(bothNeg, vmaxq_s32(sa, sb), vminq_s32(sa, sb)));
	detail::StoreMasked(dst->UL, res, xyzw);
#else
	if (xyzw & 8u) dst->UL[0] = detail::FpMinScalar(fs.UL[0], bc);
	if (xyzw & 4u) dst->UL[1] = detail::FpMinScalar(fs.UL[1], bc);
	if (xyzw & 2u) dst->UL[2] = detail::FpMinScalar(fs.UL[2], bc);
	if (xyzw & 1u) dst->UL[3] = detail::FpMinScalar(fs.UL[3], bc);
#endif
}

static __fi void Clip(VURegs* VU, const VECTOR& fs, u32 ftW)
{
#if VU_NEON_INTERP
	const s32 limit = (ftW & 0x7f800000u) ? static_cast<s32>(ftW & 0x7fffffffu) : 0x007fffff;
	const int32x4_t vLim = vdupq_n_s32(limit);
	const uint32x4_t vFs = vld1q_u32(fs.UL);
	const uint32x4_t vFsNeg = veorq_u32(vFs, vdupq_n_u32(0x80000000u));
	const uint32x4_t gtPos = vcgtq_s32(vreinterpretq_s32_u32(vFs), vLim);
	const uint32x4_t gtNeg = vcgtq_s32(vreinterpretq_s32_u32(vFsNeg), vLim);
	const uint32x4_t bits = vorrq_u32(
		vandq_u32(gtPos, vld1q_u32(detail::kClipWeightPos)),
		vandq_u32(gtNeg, vld1q_u32(detail::kClipWeightNeg)));
	VU->clipflag = ((VU->clipflag << 6) | vaddvq_u32(bits)) & 0xFFFFFFu;
#else
	s32 value = static_cast<s32>(ftW);
	value = (value & 0x7f800000) ? (value & 0x7fffffff) : 0x007fffff;
	VU->clipflag <<= 6;
	if (static_cast<s32>(fs.i.x) > value) VU->clipflag |= 0x01u;
	if (static_cast<s32>(fs.i.x ^ 0x80000000u) > value) VU->clipflag |= 0x02u;
	if (static_cast<s32>(fs.i.y) > value) VU->clipflag |= 0x04u;
	if (static_cast<s32>(fs.i.y ^ 0x80000000u) > value) VU->clipflag |= 0x08u;
	if (static_cast<s32>(fs.i.z) > value) VU->clipflag |= 0x10u;
	if (static_cast<s32>(fs.i.z ^ 0x80000000u) > value) VU->clipflag |= 0x20u;
	VU->clipflag &= 0xFFFFFFu;
#endif
}

template <u32 Offset>
static __fi void Ftoi(VECTOR* dst, const VECTOR& fs, u32 xyzw)
{
#if VU_NEON_INTERP
	float32x4_t fv = vld1q_f32(fs.F);
	if constexpr (Offset != 0)
		fv = vmulq_f32(fv, vdupq_n_f32(std::bit_cast<float>(0x3f800000u + (Offset << 23))));
	const uint32x4_t uv = vreinterpretq_u32_f32(fv);
	const uint32x4_t ge = vcgeq_u32(vandq_u32(uv, vdupq_n_u32(0x7f800000u)), vdupq_n_u32(0x4f000000u));
	const uint32x4_t signMask = vreinterpretq_u32_s32(vcltzq_s32(vreinterpretq_s32_u32(uv)));
	const uint32x4_t sat = veorq_u32(vdupq_n_u32(0x7fffffffu), signMask);
	const uint32x4_t cvt = vreinterpretq_u32_s32(vcvtq_s32_f32(fv));
	detail::StoreMasked(dst->UL, vbslq_u32(ge, sat, cvt), xyzw);
#else
	if (xyzw & 8u) dst->UL[0] = detail::FloatToIntScalar<Offset>(fs.UL[0]);
	if (xyzw & 4u) dst->UL[1] = detail::FloatToIntScalar<Offset>(fs.UL[1]);
	if (xyzw & 2u) dst->UL[2] = detail::FloatToIntScalar<Offset>(fs.UL[2]);
	if (xyzw & 1u) dst->UL[3] = detail::FloatToIntScalar<Offset>(fs.UL[3]);
#endif
}

template <u32 Offset>
static __fi void Itof(VECTOR* dst, const VECTOR& fs, u32 xyzw)
{
#if VU_NEON_INTERP
	float32x4_t fv = vcvtq_f32_s32(vld1q_s32(fs.SL));
	if constexpr (Offset != 0)
		fv = vmulq_f32(fv, vdupq_n_f32(std::bit_cast<float>(0x3f800000u - (Offset << 23))));
	detail::StoreMasked(dst->UL, vreinterpretq_u32_f32(fv), xyzw);
#else
	if (xyzw & 8u) dst->UL[0] = detail::IntToFloatScalar<Offset>(fs.UL[0]);
	if (xyzw & 4u) dst->UL[1] = detail::IntToFloatScalar<Offset>(fs.UL[1]);
	if (xyzw & 2u) dst->UL[2] = detail::IntToFloatScalar<Offset>(fs.UL[2]);
	if (xyzw & 1u) dst->UL[3] = detail::IntToFloatScalar<Offset>(fs.UL[3]);
#endif
}

static __fi void Move(VECTOR* dst, const VECTOR& fs, u32 xyzw)
{
#if VU_NEON_INTERP
	detail::StoreMasked(dst->UL, vld1q_u32(fs.UL), xyzw);
#else
	if (xyzw & 8u) dst->UL[0] = fs.UL[0];
	if (xyzw & 4u) dst->UL[1] = fs.UL[1];
	if (xyzw & 2u) dst->UL[2] = fs.UL[2];
	if (xyzw & 1u) dst->UL[3] = fs.UL[3];
#endif
}

static __fi void Mr32(VECTOR* dst, const VECTOR& fs, u32 xyzw)
{
#if VU_NEON_INTERP
	const uint32x4_t v = vld1q_u32(fs.UL);
	detail::StoreMasked(dst->UL, vextq_u32(v, v, 1), xyzw);
#else
	const u32 tx = fs.UL[0];
	if (xyzw & 8u) dst->UL[0] = fs.UL[1];
	if (xyzw & 4u) dst->UL[1] = fs.UL[2];
	if (xyzw & 2u) dst->UL[2] = fs.UL[3];
	if (xyzw & 1u) dst->UL[3] = tx;
#endif
}

static __fi void LoadQuad(VECTOR* dst, const u32* src, u32 xyzw)
{
#if VU_NEON_INTERP
	detail::StoreMasked(dst->UL, vld1q_u32(src), xyzw);
#else
	if (xyzw & 8u) dst->UL[0] = src[0];
	if (xyzw & 4u) dst->UL[1] = src[1];
	if (xyzw & 2u) dst->UL[2] = src[2];
	if (xyzw & 1u) dst->UL[3] = src[3];
#endif
}

static __fi void StoreQuad(u32* dst, const VECTOR& src, u32 xyzw)
{
#if VU_NEON_INTERP
	detail::StoreMasked(dst, vld1q_u32(src.UL), xyzw);
#else
	if (xyzw & 8u) dst[0] = src.UL[0];
	if (xyzw & 4u) dst[1] = src.UL[1];
	if (xyzw & 2u) dst[2] = src.UL[2];
	if (xyzw & 1u) dst[3] = src.UL[3];
#endif
}

static __fi void AddSub(VURegs* VU, VECTOR* dst, const VECTOR& fs, const VECTOR& ft, u32 xyzw, bool issub)
{
#if VU_NEON_INTERP
	detail::AddSubVec(VU, dst, vld1q_u32(fs.UL), vld1q_u32(ft.UL), xyzw, issub);
#else
	if (xyzw & 8u) { const auto r = EeFpuModel::AddSub(fs.i.x, ft.i.x, issub); dst->i.x = VU_MACx_UPDATE(VU, r.bits, r.overflow, r.underflow); } else VU_MACx_CLEAR(VU);
	if (xyzw & 4u) { const auto r = EeFpuModel::AddSub(fs.i.y, ft.i.y, issub); dst->i.y = VU_MACy_UPDATE(VU, r.bits, r.overflow, r.underflow); } else VU_MACy_CLEAR(VU);
	if (xyzw & 2u) { const auto r = EeFpuModel::AddSub(fs.i.z, ft.i.z, issub); dst->i.z = VU_MACz_UPDATE(VU, r.bits, r.overflow, r.underflow); } else VU_MACz_CLEAR(VU);
	if (xyzw & 1u) { const auto r = EeFpuModel::AddSub(fs.i.w, ft.i.w, issub); dst->i.w = VU_MACw_UPDATE(VU, r.bits, r.overflow, r.underflow); } else VU_MACw_CLEAR(VU);
	VU_STAT_UPDATE(VU, 0u);
#endif
}

static __fi void AddSubBroadcast(VURegs* VU, VECTOR* dst, const VECTOR& fs, u32 bc, u32 xyzw, bool issub)
{
#if VU_NEON_INTERP
	detail::AddSubVec(VU, dst, vld1q_u32(fs.UL), vdupq_n_u32(bc), xyzw, issub);
#else
	if (xyzw & 8u) { const auto r = EeFpuModel::AddSub(fs.i.x, bc, issub); dst->i.x = VU_MACx_UPDATE(VU, r.bits, r.overflow, r.underflow); } else VU_MACx_CLEAR(VU);
	if (xyzw & 4u) { const auto r = EeFpuModel::AddSub(fs.i.y, bc, issub); dst->i.y = VU_MACy_UPDATE(VU, r.bits, r.overflow, r.underflow); } else VU_MACy_CLEAR(VU);
	if (xyzw & 2u) { const auto r = EeFpuModel::AddSub(fs.i.z, bc, issub); dst->i.z = VU_MACz_UPDATE(VU, r.bits, r.overflow, r.underflow); } else VU_MACz_CLEAR(VU);
	if (xyzw & 1u) { const auto r = EeFpuModel::AddSub(fs.i.w, bc, issub); dst->i.w = VU_MACw_UPDATE(VU, r.bits, r.overflow, r.underflow); } else VU_MACw_CLEAR(VU);
	VU_STAT_UPDATE(VU, 0u);
#endif
}

static __fi void Mul(VURegs* VU, VECTOR* dst, const VECTOR& fs, const VECTOR& ft, u32 xyzw)
{
#if VU_NEON_INTERP
	detail::MulVec(VU, dst, vld1q_u32(fs.UL), vld1q_u32(ft.UL), xyzw);
#else
	if (xyzw & 8u) { const auto r = EeFpuModel::Mul(fs.i.x, ft.i.x); dst->i.x = VU_MACx_UPDATE(VU, r.bits, r.overflow, r.underflow); } else VU_MACx_CLEAR(VU);
	if (xyzw & 4u) { const auto r = EeFpuModel::Mul(fs.i.y, ft.i.y); dst->i.y = VU_MACy_UPDATE(VU, r.bits, r.overflow, r.underflow); } else VU_MACy_CLEAR(VU);
	if (xyzw & 2u) { const auto r = EeFpuModel::Mul(fs.i.z, ft.i.z); dst->i.z = VU_MACz_UPDATE(VU, r.bits, r.overflow, r.underflow); } else VU_MACz_CLEAR(VU);
	if (xyzw & 1u) { const auto r = EeFpuModel::Mul(fs.i.w, ft.i.w); dst->i.w = VU_MACw_UPDATE(VU, r.bits, r.overflow, r.underflow); } else VU_MACw_CLEAR(VU);
	VU_STAT_UPDATE(VU, 0u);
#endif
}

static __fi void MulBroadcast(VURegs* VU, VECTOR* dst, const VECTOR& fs, u32 bc, u32 xyzw)
{
#if VU_NEON_INTERP
	detail::MulVec(VU, dst, vld1q_u32(fs.UL), bc, xyzw);
#else
	if (xyzw & 8u) { const auto r = EeFpuModel::Mul(fs.i.x, bc); dst->i.x = VU_MACx_UPDATE(VU, r.bits, r.overflow, r.underflow); } else VU_MACx_CLEAR(VU);
	if (xyzw & 4u) { const auto r = EeFpuModel::Mul(fs.i.y, bc); dst->i.y = VU_MACy_UPDATE(VU, r.bits, r.overflow, r.underflow); } else VU_MACy_CLEAR(VU);
	if (xyzw & 2u) { const auto r = EeFpuModel::Mul(fs.i.z, bc); dst->i.z = VU_MACz_UPDATE(VU, r.bits, r.overflow, r.underflow); } else VU_MACz_CLEAR(VU);
	if (xyzw & 1u) { const auto r = EeFpuModel::Mul(fs.i.w, bc); dst->i.w = VU_MACw_UPDATE(VU, r.bits, r.overflow, r.underflow); } else VU_MACw_CLEAR(VU);
	VU_STAT_UPDATE(VU, 0u);
#endif
}

static __fi void MaddSub(VURegs* VU, VECTOR* dst, const VECTOR& acc, const VECTOR& fs, const VECTOR& ft, u32 xyzw, bool issub)
{
#if VU_NEON_INTERP
	detail::MaddSubVec(VU, dst, vld1q_u32(acc.UL), vld1q_u32(fs.UL), vld1q_u32(ft.UL), xyzw, issub);
#else
	u32 sticky = 0u;
	if (xyzw & 8u)
	{
		const auto r = EeFpuModel::MulAccumulate(acc.i.x, fs.i.x, ft.i.x, issub);
		dst->i.x = VU_MACx_UPDATE(VU, r.result.bits, r.result.overflow, r.result.underflow);
		sticky |= detail::ProductStickyScalar(r.product);
	}
	else
		VU_MACx_CLEAR(VU);
	if (xyzw & 4u)
	{
		const auto r = EeFpuModel::MulAccumulate(acc.i.y, fs.i.y, ft.i.y, issub);
		dst->i.y = VU_MACy_UPDATE(VU, r.result.bits, r.result.overflow, r.result.underflow);
		sticky |= detail::ProductStickyScalar(r.product);
	}
	else
		VU_MACy_CLEAR(VU);
	if (xyzw & 2u)
	{
		const auto r = EeFpuModel::MulAccumulate(acc.i.z, fs.i.z, ft.i.z, issub);
		dst->i.z = VU_MACz_UPDATE(VU, r.result.bits, r.result.overflow, r.result.underflow);
		sticky |= detail::ProductStickyScalar(r.product);
	}
	else
		VU_MACz_CLEAR(VU);
	if (xyzw & 1u)
	{
		const auto r = EeFpuModel::MulAccumulate(acc.i.w, fs.i.w, ft.i.w, issub);
		dst->i.w = VU_MACw_UPDATE(VU, r.result.bits, r.result.overflow, r.result.underflow);
		sticky |= detail::ProductStickyScalar(r.product);
	}
	else
		VU_MACw_CLEAR(VU);
	VU_STAT_UPDATE(VU, sticky);
#endif
}

static __fi void MaddSubBroadcast(VURegs* VU, VECTOR* dst, const VECTOR& acc, const VECTOR& fs, u32 bc, u32 xyzw, bool issub)
{
#if VU_NEON_INTERP
	detail::MaddSubVec(VU, dst, vld1q_u32(acc.UL), vld1q_u32(fs.UL), bc, xyzw, issub);
#else
	u32 sticky = 0u;
	if (xyzw & 8u)
	{
		const auto r = EeFpuModel::MulAccumulate(acc.i.x, fs.i.x, bc, issub);
		dst->i.x = VU_MACx_UPDATE(VU, r.result.bits, r.result.overflow, r.result.underflow);
		sticky |= detail::ProductStickyScalar(r.product);
	}
	else
		VU_MACx_CLEAR(VU);
	if (xyzw & 4u)
	{
		const auto r = EeFpuModel::MulAccumulate(acc.i.y, fs.i.y, bc, issub);
		dst->i.y = VU_MACy_UPDATE(VU, r.result.bits, r.result.overflow, r.result.underflow);
		sticky |= detail::ProductStickyScalar(r.product);
	}
	else
		VU_MACy_CLEAR(VU);
	if (xyzw & 2u)
	{
		const auto r = EeFpuModel::MulAccumulate(acc.i.z, fs.i.z, bc, issub);
		dst->i.z = VU_MACz_UPDATE(VU, r.result.bits, r.result.overflow, r.result.underflow);
		sticky |= detail::ProductStickyScalar(r.product);
	}
	else
		VU_MACz_CLEAR(VU);
	if (xyzw & 1u)
	{
		const auto r = EeFpuModel::MulAccumulate(acc.i.w, fs.i.w, bc, issub);
		dst->i.w = VU_MACw_UPDATE(VU, r.result.bits, r.result.overflow, r.result.underflow);
		sticky |= detail::ProductStickyScalar(r.product);
	}
	else
		VU_MACw_CLEAR(VU);
	VU_STAT_UPDATE(VU, sticky);
#endif
}

static __fi void OpMula(VURegs* VU, const VECTOR& fs, const VECTOR& ft, u32 xyzw)
{
#if VU_NEON_INTERP
	const uint32x4_t fsRot = detail::RotateFs(vld1q_u32(fs.UL));
	const uint32x4_t ftRot = vsetq_lane_u32(VU->VI[REG_I].UL, detail::RotateFt(vld1q_u32(ft.UL)), 3);
	detail::MulVec(VU, &VU->ACC, fsRot, ftRot, xyzw);
#else
	VECTOR fsRot, ftRot;
	fsRot.UL[0] = fs.UL[1]; fsRot.UL[1] = fs.UL[2]; fsRot.UL[2] = fs.UL[0]; fsRot.UL[3] = fs.UL[3];
	ftRot.UL[0] = ft.UL[2]; ftRot.UL[1] = ft.UL[0]; ftRot.UL[2] = ft.UL[1]; ftRot.UL[3] = VU->VI[REG_I].UL;
	Mul(VU, &VU->ACC, fsRot, ftRot, xyzw);
#endif
}

static __fi void OpMsub(VURegs* VU, VECTOR* dst, const VECTOR& acc, const VECTOR& fs, const VECTOR& ft, u32 xyzw)
{
#if VU_NEON_INTERP
	const uint32x4_t fsRot = detail::RotateFs(vld1q_u32(fs.UL));
	const uint32x4_t ftRot = vsetq_lane_u32(VU->VI[REG_I].UL, detail::RotateFt(vld1q_u32(ft.UL)), 3);
	detail::MaddSubVec(VU, dst, vld1q_u32(acc.UL), fsRot, ftRot, xyzw, true);
#else
	VECTOR fsRot, ftRot;
	fsRot.UL[0] = fs.UL[1]; fsRot.UL[1] = fs.UL[2]; fsRot.UL[2] = fs.UL[0]; fsRot.UL[3] = fs.UL[3];
	ftRot.UL[0] = ft.UL[2]; ftRot.UL[1] = ft.UL[0]; ftRot.UL[2] = ft.UL[1]; ftRot.UL[3] = VU->VI[REG_I].UL;
	MaddSub(VU, dst, acc, fsRot, ftRot, xyzw, true);
#endif
}

static __fi bool IsHostChopZero()
{
#if VU_NEON_INTERP
	return detail::IsFpcrChopZero();
#else
	return true;
#endif
}

// --- Cached-interpreter helpers (caller guarantees FPCR chop-to-zero on ARM64) ---

static __fi u32 ClipBits(const VECTOR& fs, u32 ftW)
{
#if VU_NEON_INTERP
	const s32 limit = (ftW & 0x7f800000u) ? static_cast<s32>(ftW & 0x7fffffffu) : 0x007fffff;
	const int32x4_t vLim = vdupq_n_s32(limit);
	const uint32x4_t vFs = vld1q_u32(fs.UL);
	const uint32x4_t vFsNeg = veorq_u32(vFs, vdupq_n_u32(0x80000000u));
	const uint32x4_t gtPos = vcgtq_s32(vreinterpretq_s32_u32(vFs), vLim);
	const uint32x4_t gtNeg = vcgtq_s32(vreinterpretq_s32_u32(vFsNeg), vLim);
	const uint32x4_t bits = vorrq_u32(
		vandq_u32(gtPos, vld1q_u32(detail::kClipWeightPos)),
		vandq_u32(gtNeg, vld1q_u32(detail::kClipWeightNeg)));
	return vaddvq_u32(bits);
#else
	s32 value = static_cast<s32>(ftW);
	value = (value & 0x7f800000) ? (value & 0x7fffffff) : 0x007fffff;
	u32 bits = 0u;
	if (static_cast<s32>(fs.i.x) > value) bits |= 0x01u;
	if (static_cast<s32>(fs.i.x ^ 0x80000000u) > value) bits |= 0x02u;
	if (static_cast<s32>(fs.i.y) > value) bits |= 0x04u;
	if (static_cast<s32>(fs.i.y ^ 0x80000000u) > value) bits |= 0x08u;
	if (static_cast<s32>(fs.i.z) > value) bits |= 0x10u;
	if (static_cast<s32>(fs.i.z ^ 0x80000000u) > value) bits |= 0x20u;
	return bits;
#endif
}

} // namespace VuNeonInterp
