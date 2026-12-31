// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// The exact VU FMAC on WebAssembly SIMD, four lanes at a time. wasmgen.cpp writes out the same steps.
// Sums and products are made in f64, where both are exact, and cut to 24 bits. Lanes flagged `bad` may differ from
// the model.
#pragma once
#include "common/Pcsx2Defs.h"
#include <wasm_simd128.h>

namespace fs
{
using V = v128_t;
struct Pair { V lo, hi; }; // four lanes as doubles

static constexpr u32 kHi2p128 = (1023u + 128u) << 20;
static constexpr u32 kHi2pm62 = (1023u - 62u) << 20;
static constexpr u32 kHi2pm100 = (1023u - 100u) << 20;
static constexpr u64 kChop = ~0x1FFFFFFFull;

static __fi Pair Promote(V a)
{
	return {wasm_f64x2_promote_low_f32x4(a), wasm_f64x2_promote_low_f32x4(wasm_i64x2_shuffle(a, a, 1, 1))};
}
static __fi V Demote(Pair r)
{
	return wasm_i64x2_shuffle(wasm_f32x4_demote_f64x2_zero(r.lo), wasm_f32x4_demote_f64x2_zero(r.hi), 0, 2);
}
static __fi V Hi(Pair p) { return wasm_i32x4_shuffle(p.lo, p.hi, 1, 3, 5, 7); }
static __fi V Lo(Pair p) { return wasm_i32x4_shuffle(p.lo, p.hi, 0, 2, 4, 6); }
static __fi Pair Chop(Pair p)
{
	const V m = wasm_i64x2_splat(static_cast<s64>(kChop));
	return {wasm_v128_and(p.lo, m), wasm_v128_and(p.hi, m)};
}

// ft of a product: 16 steps of a double lower where the PS2's multiplier loses its lowest unit, which no product with
// a longer tail notices. A NaN for a denormal and from 2^64 up, so that every such product is flagged.
static __fi Pair PrepareFt(V b)
{
	const V digit7 = wasm_v128_and(wasm_i32x4_add(b, wasm_i32x4_splat(0x2000)), b);
	const V bit15 = wasm_v128_and(wasm_v128_xor(digit7, wasm_i32x4_shl(b, 4)), wasm_i32x4_splat(0x8000));
	const V low = wasm_i32x4_ne(wasm_v128_or(bit15, wasm_v128_and(b, wasm_i32x4_splat(0x2AA))), wasm_i32x4_splat(0));
	const V twice = wasm_i32x4_shl(b, 1);
	const V odd = wasm_v128_or(wasm_u32x4_lt(wasm_i32x4_sub(twice, wasm_i32x4_splat(1)), wasm_i32x4_splat(0x00FFFFFF)),
		wasm_u32x4_ge(twice, wasm_i32x4_splat(static_cast<s32>((127u + 64u) << 24))));
	const Pair p = Promote(wasm_v128_or(b, odd));
	const V s = wasm_v128_and(low, wasm_i32x4_splat(16));
	return {wasm_i64x2_sub(p.lo, wasm_u64x2_extend_low_u32x4(s)), wasm_i64x2_sub(p.hi, wasm_u64x2_extend_high_u32x4(s))};
}

static __fi V Outside(V hi, u32 low) // nonzero and not in [low, 2^128)
{
	const V mag = wasm_v128_and(hi, wasm_i32x4_splat(0x7FFFFFFF));
	return wasm_v128_or(wasm_u32x4_lt(wasm_i32x4_sub(mag, wasm_i32x4_splat(1)), wasm_i32x4_splat(static_cast<s32>(low - 1u))),
		wasm_i32x4_ge(mag, wasm_i32x4_splat(static_cast<s32>(kHi2p128))));
}

static __fi Pair Mul(Pair a, Pair b, V& bad)
{
	const Pair p = {wasm_f64x2_mul(a.lo, b.lo), wasm_f64x2_mul(a.hi, b.hi)};
	// A tail under 2^15 units of the product: which way the multiplier goes takes its whole array.
	const V tail = wasm_v128_and(Lo(p), wasm_i32x4_splat(0x1FFFFFFF));
	bad = wasm_v128_or(wasm_u32x4_lt(wasm_i32x4_sub(tail, wasm_i32x4_splat(1)), wasm_i32x4_splat(0x200000)), Outside(Hi(p), kHi2pm62));
	return Chop(p);
}

// The adder keeps one guard bit of the smaller operand. Only a subtraction shows it: there, the sum goes up to the next
// guard step first. In steps of the sum's own double that is 2^28 where the sum has the larger operand's exponent, else 2^29.
static __fi Pair AddSub(Pair a, Pair b, bool sub)
{
	const V ha = Hi(a), hb = Hi(b);
	const Pair s = sub ? Pair{wasm_f64x2_sub(a.lo, b.lo), wasm_f64x2_sub(a.hi, b.hi)} : Pair{wasm_f64x2_add(a.lo, b.lo), wasm_f64x2_add(a.hi, b.hi)};
	const V expo = wasm_i32x4_splat(0x7FF00000);
	const V larger = wasm_i32x4_max(wasm_v128_and(ha, expo), wasm_v128_and(hb, expo));
	const V lower = wasm_i32x4_gt(larger, wasm_v128_and(Hi(s), wasm_i32x4_splat(0x7FFFFFFF)));
	const V step = wasm_i32x4_sub(wasm_i32x4_splat(0x0FFFFFFF), wasm_i32x4_shl(lower, 28));
	const V differ = wasm_i32x4_shr(wasm_v128_xor(ha, hb), 31);
	const V k = sub ? wasm_v128_andnot(step, differ) : wasm_v128_and(step, differ);
	return Chop({wasm_i64x2_add(s.lo, wasm_u64x2_extend_low_u32x4(k)), wasm_i64x2_add(s.hi, wasm_u64x2_extend_high_u32x4(k))});
}

// The accumulator as doubles: every PS2 exponent, denormals as zero.
static __fi Pair WidenAcc(V a)
{
	const V sign = wasm_i32x4_splat(static_cast<s32>(0x80000000u));
	const V isNumber = wasm_u32x4_ge(wasm_i32x4_shl(a, 1), wasm_i32x4_splat(0x01000000));
	const V mag = wasm_v128_andnot(a, sign);
	const V hi = wasm_v128_or(wasm_v128_and(wasm_i32x4_add(wasm_u32x4_shr(mag, 3), wasm_i32x4_splat(896 << 20)), isNumber), wasm_v128_and(a, sign));
	const V lo = wasm_v128_and(wasm_i32x4_shl(a, 29), isNumber);
	return {wasm_i32x4_shuffle(lo, hi, 0, 4, 1, 5), wasm_i32x4_shuffle(lo, hi, 2, 6, 3, 7)};
}
static __fi V NarrowAcc(Pair p)
{
	const V sign = wasm_i32x4_splat(static_cast<s32>(0x80000000u));
	const V h = Hi(p), l = Lo(p);
	const V mag = wasm_v128_andnot(h, sign);
	const V bits = wasm_v128_or(wasm_i32x4_shl(wasm_i32x4_sub(mag, wasm_i32x4_splat(896 << 20)), 3), wasm_u32x4_shr(l, 29));
	return wasm_v128_or(wasm_v128_and(bits, wasm_i32x4_ne(mag, wasm_i32x4_splat(0))), wasm_v128_and(h, sign));
}

// eeMulArray()'s decision for four lanes: where the multiplier's truncated columns cost the product 2^15 units. The
// arguments are significands with their hidden bits.
static inline V ArrayLow(V a, V b)
{
	const V one = wasm_i32x4_splat(-1), zero = wasm_i32x4_splat(0);
	V p[8], fix[8];
	for (int i = 0; i < 8; i++)
	{
		const V w = wasm_v128_and(i ? wasm_u32x4_shr(b, i * 2 - 1) : wasm_i32x4_shl(b, 1), wasm_i32x4_splat(7));
		const V twice = wasm_v128_or(wasm_i32x4_eq(w, wasm_i32x4_splat(3)), wasm_i32x4_eq(w, wasm_i32x4_splat(4)));
		const V minus = wasm_v128_and(wasm_i32x4_gt(w, wasm_i32x4_splat(3)), wasm_i32x4_lt(w, wasm_i32x4_splat(7)));
		const V used = wasm_v128_and(wasm_i32x4_gt(w, zero), wasm_i32x4_lt(w, wasm_i32x4_splat(7)));
		V x = wasm_i32x4_shl(a, i * 2);
		x = wasm_i32x4_add(x, wasm_v128_and(x, twice));
		x = wasm_v128_xor(x, wasm_v128_and(minus, wasm_i32x4_splat(static_cast<s32>(0u - (1u << (i * 2))))));
		p[i] = wasm_v128_and(x, used);
		fix[i] = wasm_v128_and(minus, wasm_i32x4_splat(1 << (i * 2)));
	}
	const auto csa = [](V x, V y, V z, V& carry) {
		const V u = wasm_v128_xor(x, y);
		carry = wasm_i32x4_shl(wasm_v128_or(wasm_v128_and(u, z), wasm_v128_and(x, y)), 1);
		return wasm_v128_xor(u, z);
	};
	V c0, c1, c2, c3, c4, c5;
	const V s0 = csa(p[1], p[2], p[3], c0);
	const V s1 = csa(wasm_v128_and(p[4], wasm_i32x4_splat(~0x7FF)), wasm_v128_and(p[5], wasm_i32x4_splat(~0xFFF)), p[6], c1);
	const V hi1 = wasm_v128_or(wasm_v128_or(c1, fix[6]), wasm_v128_and(p[5], wasm_i32x4_splat(0x800)));
	const V row7 = wasm_v128_or(p[7], wasm_i32x4_add(wasm_v128_and(p[5], wasm_i32x4_splat(0x400)), fix[5]));
	const V s2 = csa(p[0], s0, c0, c2);
	const V s3 = csa(row7, s1, hi1, c3);
	const V s4 = csa(c2, s3, c3, c4);
	const V s5 = csa(s2, s4, c4, c5);
	const V cut = wasm_i32x4_splat(~0x7FFF);
	const V sum = wasm_i32x4_add(wasm_v128_and(s5, cut), wasm_v128_and(wasm_i32x4_add(c5, fix[7]), cut));
	const V off = wasm_v128_and(wasm_v128_xor(sum, wasm_i32x4_mul(a, b)), wasm_i32x4_splat(0x8000));
	return wasm_v128_xor(wasm_i32x4_eq(off, zero), one);
}

// The product of any operands, chopped, with the multiplier's loss. bad: out of the range of normal numbers.
static inline Pair MulAny(V a, V b, V& bad)
{
	const V expo = wasm_i32x4_splat(0x7F800000), sign = wasm_i32x4_splat(static_cast<s32>(0x80000000u)), zero = wasm_i32x4_splat(0);
	const auto flush = [&](V v) { return wasm_v128_and(v, wasm_v128_or(sign, wasm_i32x4_ne(wasm_v128_and(v, expo), zero))); };
	a = flush(a);
	b = flush(b);
	const Pair pa = Promote(a), pb = Promote(b);
	Pair p = {wasm_f64x2_mul(pa.lo, pb.lo), wasm_f64x2_mul(pa.hi, pb.hi)};
	bad = Outside(Hi(p), (1023u - 125u) << 20);
	const V small = wasm_u32x4_lt(wasm_v128_and(Lo(p), wasm_i32x4_splat(0x1FFFFFFF)), wasm_i32x4_splat(0x200000));
	p = Chop(p);
	const V some = wasm_v128_and(small, wasm_i32x4_ne(wasm_i32x4_shl(Hi(p), 1), zero));
	if (wasm_v128_any_true(some))
	{
		const V hidden = wasm_i32x4_splat(0x800000), mant = wasm_i32x4_splat(0x7FFFFF);
		const V low = wasm_v128_and(some, ArrayLow(wasm_v128_or(wasm_v128_and(a, mant), hidden), wasm_v128_or(wasm_v128_and(b, mant), hidden)));
		const V unit = wasm_v128_and(low, wasm_i32x4_splat(0x20000000));
		p.lo = wasm_i64x2_sub(p.lo, wasm_u64x2_extend_low_u32x4(unit));
		p.hi = wasm_i64x2_sub(p.hi, wasm_u64x2_extend_high_u32x4(unit));
	}
	return p;
}

static __fi V SignZero(V hi) // bit 31 sign, bit 0 zero
{
	return wasm_v128_or(wasm_v128_and(hi, wasm_i32x4_splat(static_cast<s32>(0x80000000u))),
		wasm_u32x4_shr(wasm_i32x4_eq(wasm_i32x4_shl(hi, 1), wasm_i32x4_splat(0)), 31));
}

// Any operands at all, as the model does them. A product that overflows ends the instruction: the accumulator is never
// read. mac and product: bit 31 sign, 1 a zero, 3 an underflow, 4 an overflow.
struct Full { V bits, mac, product; };
static __fi Pair Settle(Pair p, V& over, V& flags) // out of range to zero or the largest
{
	const V h = Hi(p), sign = wasm_v128_and(h, wasm_i32x4_splat(static_cast<s32>(0x80000000u))), mag = wasm_v128_xor(h, sign);
	const V zero = wasm_i32x4_eq(mag, wasm_i32x4_splat(0));
	const V low = wasm_i32x4_lt(mag, wasm_i32x4_splat(static_cast<s32>((1023u - 126u) << 20)));
	over = wasm_i32x4_ge(mag, wasm_i32x4_splat(static_cast<s32>((1023u + 129u) << 20)));
	flags = wasm_v128_or(sign, wasm_v128_or(wasm_v128_and(low, wasm_v128_bitselect(wasm_i32x4_splat(1), wasm_i32x4_splat(3), zero)), wasm_v128_and(over, wasm_i32x4_splat(4))));
	const V all = wasm_v128_not(low), keep = wasm_v128_or(all, wasm_i32x4_splat(static_cast<s32>(0x80000000u)));
	return {wasm_v128_and(p.lo, wasm_i32x4_shuffle(all, keep, 0, 4, 1, 5)), wasm_v128_and(p.hi, wasm_i32x4_shuffle(all, keep, 2, 6, 3, 7))};
}
static inline Pair MulFull(V a, V b)
{
	const Pair pa = WidenAcc(a), pb = WidenAcc(b);
	Pair p = {wasm_f64x2_mul(pa.lo, pb.lo), wasm_f64x2_mul(pa.hi, pb.hi)};
	const V some = wasm_v128_and(wasm_u32x4_lt(wasm_v128_and(Lo(p), wasm_i32x4_splat(0x1FFFFFFF)), wasm_i32x4_splat(0x200000)),
		wasm_i32x4_ne(wasm_i32x4_shl(Hi(p), 1), wasm_i32x4_splat(0)));
	if (wasm_v128_any_true(some))
	{
		const V hidden = wasm_i32x4_splat(0x800000), mant = wasm_i32x4_splat(0x7FFFFF), expo = wasm_i32x4_splat(0x7FF00000);
		const V low = ArrayLow(wasm_v128_or(wasm_v128_and(a, mant), hidden), wasm_v128_or(wasm_v128_and(b, mant), hidden));
		// 2^15 units of a product from 2 up are 2^20 steps of its double, of one below 2 they are 2^21.
		const V below2 = wasm_i32x4_eq(wasm_i32x4_add(wasm_v128_and(Hi(p), expo), wasm_i32x4_splat(1023 << 20)), wasm_i32x4_add(wasm_v128_and(Hi(pa), expo), wasm_v128_and(Hi(pb), expo)));
		const V unit = wasm_v128_and(wasm_v128_and(some, low), wasm_v128_bitselect(wasm_i32x4_splat(1 << 21), wasm_i32x4_splat(1 << 20), below2));
		p.lo = wasm_i64x2_sub(p.lo, wasm_u64x2_extend_low_u32x4(unit));
		p.hi = wasm_i64x2_sub(p.hi, wasm_u64x2_extend_high_u32x4(unit));
	}
	p = Chop(p);
	return p;
}
static __fi Full Finish(Pair r, bool sum, V product, V lost, V lostSign) // lost: the product overflowed
{
	V over, mac;
	const V sign = wasm_i32x4_splat(static_cast<s32>(0x80000000u)), h = Hi(r), mag = wasm_v128_andnot(h, sign);
	Settle(r, over, mac);
	// The adder's underflow leaves the significand.
	const V low = wasm_i32x4_lt(mag, wasm_i32x4_splat(static_cast<s32>((1023u - 126u) << 20)));
	V bits = wasm_v128_or(wasm_i32x4_shl(wasm_i32x4_sub(mag, wasm_i32x4_splat(896 << 20)), 3), wasm_u32x4_shr(Lo(r), 29));
	bits = wasm_v128_and(bits, wasm_v128_bitselect(wasm_i32x4_splat(sum ? 0x7FFFFF : 0), wasm_i32x4_splat(0x7FFFFFFF), low));
	bits = wasm_v128_and(bits, wasm_i32x4_ne(mag, wasm_i32x4_splat(0)));
	bits = wasm_v128_or(wasm_v128_or(bits, wasm_v128_andnot(over, sign)), wasm_v128_and(h, sign));
	bits = wasm_v128_bitselect(wasm_v128_or(lostSign, wasm_i32x4_splat(0x7FFFFFFF)), bits, lost);
	mac = wasm_v128_bitselect(wasm_v128_or(lostSign, wasm_i32x4_splat(4)), mac, lost);
	return {bits, mac, product};
}
static inline Full FmacFull(V a, V b, Pair acc, bool mul, bool accumulate, bool sub)
{
	const V none = wasm_i32x4_splat(0);
	if (!mul)
		return Finish(AddSub(WidenAcc(a), WidenAcc(b), sub), true, none, none, none);
	const Pair p = MulFull(a, b);
	if (!accumulate)
		return Finish(p, false, none, none, none);
	V over, flags;
	const Pair q = Settle(p, over, flags);
	const V sign = wasm_v128_and(wasm_v128_xor(flags, wasm_i32x4_splat(sub ? static_cast<s32>(0x80000000u) : 0)), wasm_i32x4_splat(static_cast<s32>(0x80000000u)));
	return Finish(AddSub(acc, q, sub), true, flags, over, sign);
}
} // namespace fs
