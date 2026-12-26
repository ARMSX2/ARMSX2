// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "arm64/AsmHelpers.h"

#include "common/Assertions.h"

namespace a64 = vixl::aarch64;

// ========================================================================
//  The VU FMAC's MAC U and MAC O, as four-lane predicates
// ========================================================================
// All-ones-or-zero lane masks for armEmitPackSignZeroBits. microVU
// (microVU_Upper-arm64.inl) emits all of them. The COP2 macro path
// (iCOP2-arm64.cpp) emits the multiply's exact-zero test and takes MAC O, with
// the saturated word, from the exact model its range check calls.
//
// The VU's largest value is 0x7FFFFFFF, a binade above single precision, so
// overflow cannot be read off a host Inf. Every threshold below is tested on a
// scaled copy instead, the scale an exact exponent shift; under the VU's
// round-toward-zero FPCR the scaled compare decides the unscaled one.
//
// Both predicates read the operands, before any clamp moves an exponent-255 one
// a binade down and before the arithmetic overwrites them.

// dst = all ones per lane where |a * b| is past the VU's largest value, i.e.
//
//     |a| * 2^-96  *  |b| * 2^-96  >=  2^-63
//
// Nothing on that path reaches the host's Inf/NaN range, so an exponent-255
// operand takes part as the number it is. A magnitude the Uqsub saturates was
// below 2^-30 and could not have overflowed against anything the VU can hold.
// The scaled product is at most 2^65, so the threshold is its top three bits.
//
// Clobbers `k` and `tmp`, reads `a` and `b`. Both operands are read before the
// constant is built, so `k` may be the register `b` came in -- VOPMULA's
// rotated pair needs that.
__fi static void armEmitVuMulOverflow(const a64::VRegister& dst, const a64::VRegister& a,
	const a64::VRegister& b, const a64::VRegister& k, const a64::VRegister& tmp)
{
	pxAssert(!tmp.Is(dst) && !k.Is(dst) && !k.Is(tmp) && !b.Is(dst));

	armAsm->Fabs(dst.V4S(), a.V4S());
	armAsm->Fabs(tmp.V4S(), b.V4S());
	armAsm->Movi(k.V4S(), 0x30, a64::LSL, 24); // 96 exponents
	armAsm->Uqsub(dst.V4S(), dst.V4S(), k.V4S());
	armAsm->Uqsub(tmp.V4S(), tmp.V4S(), k.V4S());
	armAsm->Fmul(dst.V4S(), dst.V4S(), tmp.V4S());
	armAsm->Ushr(dst.V4S(), dst.V4S(), 29);
	armAsm->Cmtst(dst.V4S(), dst.V4S(), dst.V4S());
}

// dst = all ones per lane where a zero product is an exact zero rather than a
// flushed underflow. armEmitPackSignZeroBits takes the complement as U.
//
// Under FZ a product of two non-zero operands is zero only when it underflowed,
// and host and console flush it to the same signed zero -- they differ in the
// flag alone. A denormal operand counts as zero, as FCMEQ against 0.0 makes it
// under FZ and as EeFpuModel::Mul makes it on the interpreter.
//
// Add and sub are not this: the console keeps the mantissa bits of a sum that
// underflows where the host flushes them, so their U sits behind a value
// divergence.
//
// `b` is read first because it may be dst (VOPMULA's rotated Ft).
__fi static void armEmitVuMulExactZero(const a64::VRegister& dst, const a64::VRegister& a,
	const a64::VRegister& b, const a64::VRegister& tmp)
{
	pxAssert(!a.Is(dst) && !a.Is(tmp) && !tmp.Is(dst));

	armAsm->Fcmeq(tmp.V4S(), b.V4S(), 0.0);
	armAsm->Fcmeq(dst.V4S(), a.V4S(), 0.0);
	armAsm->Orr(dst.V16B(), dst.V16B(), tmp.V16B());
}

// The word the console leaves in a lane that saturated: 0x7FFFFFFF with the
// result's sign, a binade above the +/-FLT_MAX microVU's result clamp can
// reach. It is substituted from the O predicate rather than computed, so that
// predicate feeds the value and not only the flags -- which is why microVU
// builds it whether or not anything reads MAC or STATUS.
//
// `sign` is the first addend for an add or a sub. ADD overflows only when the
// two signs agree and SUB only when they differ, so either way the magnitudes
// add and the sign they share is `a`'s. Taking it off the result loses it
// wherever the host arithmetic returned a NaN, which is every pair with an
// exponent-255 operand in it. A multiply passes `dst`, whose sign the host
// product already carries. Only bit 31 of a `sign` lane is read, so an operand
// register goes in whole.
//
// Two spellings, so that whichever input is late arrives one instruction from
// the answer: `overflow` is the late one for an add and `dst` for a multiply,
// where the sign is already in place and an all-ones lane shifted right by one
// is 0x7FFFFFFF for free.
//
// `dst` keeps that sign and stays non-zero, so a MAC pack downstream reads the
// same Z and S off it. `k` is scratch and may be neither `overflow` nor `sign`.
__fi static void armEmitVuSaturateAtMax(const a64::VRegister& dst,
	const a64::VRegister& overflow, const a64::VRegister& sign, const a64::VRegister& k)
{
	pxAssert(!k.Is(overflow) && !k.Is(sign));

	if (sign.GetCode() == dst.GetCode())
	{
		pxAssert(!k.Is(dst));
		armAsm->Ushr(k.V4S(), overflow.V4S(), 1);
		armAsm->Orr(dst.V16B(), dst.V16B(), k.V16B());
		return;
	}

	armAsm->Mvni(k.V4S(), 0x80, a64::LSL, 24); // 0x7FFFFFFF
	armAsm->Orr(k.V16B(), sign.V16B(), k.V16B());
	armAsm->Bit(dst.V16B(), k.V16B(), overflow.V16B());
}

// dst = all ones per lane where a +/- b is past the VU's largest value:
//
//     O  <=>  the two addends have the same sign, and (|a| + |b|) / 4 >= 2^127
//
// Opposite signs never overflow, the sum's magnitude being below the larger
// addend; a magnitude test alone gets that half wrong. A quarter is enough of a
// scale: the largest pair the VU can hold sums to twice its maximum, and a
// quarter of that is FLT_MAX exactly, so the scaled add cannot saturate and
// lose the answer.
//
// Adding the scale back turns the >= into the sign bit, so the threshold costs
// no second constant. Both answers then sit in bit 31 -- the sum's carried
// there by the Uqadd, the sign comparison's by the Eor -- so one Cmlt does for
// both.
//
// `t1`, `t2` and `k` are scratch; `t1` and `t2` may be `a` and `b` where the
// caller is done with them, which is why the sign comparison is taken first.
// `dst` must be none of the five.
__fi static void armEmitVuAddSubOverflow(const a64::VRegister& dst, const a64::VRegister& a,
	const a64::VRegister& b, bool issub, const a64::VRegister& t1, const a64::VRegister& t2,
	const a64::VRegister& k)
{
	pxAssert(!dst.Is(a) && !dst.Is(b) && !dst.Is(t1) && !dst.Is(t2) && !dst.Is(k));
	pxAssert(!t1.Is(t2) && !t1.Is(k) && !t2.Is(k));

	armAsm->Eor(dst.V16B(), a.V16B(), b.V16B());
	armAsm->Movi(k.V4S(), 0x01, a64::LSL, 24); // two exponents
	armAsm->Fabs(t1.V4S(), a.V4S());
	armAsm->Fabs(t2.V4S(), b.V4S());
	armAsm->Uqsub(t1.V4S(), t1.V4S(), k.V4S());
	armAsm->Uqsub(t2.V4S(), t2.V4S(), k.V4S());
	armAsm->Fadd(t1.V4S(), t1.V4S(), t2.V4S());
	armAsm->Uqadd(t1.V4S(), t1.V4S(), k.V4S());
	if (issub)
		armAsm->And(dst.V16B(), t1.V16B(), dst.V16B());
	else
		armAsm->Bic(dst.V16B(), t1.V16B(), dst.V16B());
	armAsm->Cmlt(dst.V4S(), dst.V4S(), 0);
}

// ========================================================================
//  The adder's guard bits
// ========================================================================
// The EE adder keeps one guard bit below its 24-bit significand: whichever
// operand the alignment shift moves right loses its low (|diff| - 1) mantissa
// bits, and past 24 it keeps nothing but its sign. fpuGuardMask (FPU.cpp) is
// the same rule for the EE FPU, and the VU's FMAC is that same adder.
//
// fpuEmitGuardedAddSub (iFPU-arm64.cpp) branches on the exponent difference.
// Four lanes can want different arms of it at once, so this one is branchless:
//
//     d    = |expa - expb|
//     keep = 25 > d        // all ones per lane while the mask still has bits
//     mask = ((keep << d) >> 1) | 0x80000000
//
// keep doubles as the shift's ones-source: on the >= 25 arm it is zero, the
// shift yields nothing, and the sign is all the operand has left. Shifting left
// by d and back right by one gives the (d - 1) the rule asks for without a
// second constant. Nothing clamps the shift amount -- USHL reads the low byte
// of each lane as a signed count, so a difference past 127 shifts right rather
// than left -- but keep is already zero past 24, and zero shifts either way to
// zero.
//
// Masking is what makes the sum exact, so under the VU's round-toward-zero FPCR
// one single-precision add of the masked pair is the interpreter's chopped
// exact sum.
//
// `outA` and `outB` receive the masked operands and `tmp` is clobbered. All
// three must be distinct and none may be `a` or `b`, which are read-only; the
// caller's destination may be either operand, both being consumed here before
// it is written.
__fi static void armEmitVuGuardMask(const a64::VRegister& outA, const a64::VRegister& outB,
	const a64::VRegister& a, const a64::VRegister& b, const a64::VRegister& tmp)
{
	pxAssert(!outA.Is(outB) && !outA.Is(tmp) && !outB.Is(tmp));
	for (const a64::VRegister& r : {outA, outB, tmp})
		pxAssert(!r.Is(a) && !r.Is(b));

	armAsm->Shl(tmp.V4S(), a.V4S(), 1); // drop the sign, keep exp + mantissa
	armAsm->Ushr(tmp.V4S(), tmp.V4S(), 24);
	armAsm->Shl(outB.V4S(), b.V4S(), 1);
	armAsm->Ushr(outB.V4S(), outB.V4S(), 24);

	armAsm->Cmhi(outA.V4S(), outB.V4S(), tmp.V4S()); // all ones where a is the smaller
	armAsm->Uabd(tmp.V4S(), tmp.V4S(), outB.V4S());
	armAsm->Movi(outB.V4S(), 25);
	armAsm->Cmhi(outB.V4S(), outB.V4S(), tmp.V4S()); // keep
	armAsm->Ushl(tmp.V4S(), outB.V4S(), tmp.V4S());
	armAsm->Ushr(tmp.V4S(), tmp.V4S(), 1);
	armAsm->Orr(tmp.V4S(), 0x80, 24);

	armAsm->Orr(outB.V16B(), tmp.V16B(), outA.V16B());
	armAsm->And(outB.V16B(), b.V16B(), outB.V16B());
	armAsm->Orn(outA.V16B(), tmp.V16B(), outA.V16B());
	armAsm->And(outA.V16B(), a.V16B(), outA.V16B());
}

// With a pair of consecutive table registers, mask both operands in parallel.
// The low byte of each word holds the exponent. UQSUB saturates to zero on
// the larger operand's side. USHL reads only the low byte of the shift count:
// shifting ones right by 33 - d clears d - 1 low bits with BIC. At d >= 25
// TBL returns zero and BIC drops the entire smaller operand. Its sign cannot
// affect the sum because the larger operand is then nonzero.
__fi static void armEmitVuGuardMask(const a64::VRegister& outA, const a64::VRegister& outB,
	const a64::VRegister& a, const a64::VRegister& b, const a64::VRegister& tmp,
	const a64::VRegister& lo, const a64::VRegister& hi)
{
	pxAssert(lo.GetCode() + 1 == hi.GetCode());
	armAsm->Ushr(outA.V4S(), a.V4S(), 23);
	armAsm->Ushr(outB.V4S(), b.V4S(), 23);
	armAsm->Uqsub(tmp.V16B(), outA.V16B(), outB.V16B());
	armAsm->Uqsub(outA.V16B(), outB.V16B(), outA.V16B());
	armAsm->Tbl(tmp.V16B(), lo.V16B(), hi.V16B(), tmp.V16B());
	armAsm->Tbl(outA.V16B(), lo.V16B(), hi.V16B(), outA.V16B());
	armAsm->Movi(outB.V16B(), 0xff);
	armAsm->Ushl(tmp.V4S(), outB.V4S(), tmp.V4S());
	armAsm->Ushl(outA.V4S(), outB.V4S(), outA.V4S());
	armAsm->Bic(outB.V16B(), b.V16B(), tmp.V16B());
	armAsm->Bic(outA.V16B(), a.V16B(), outA.V16B());
}

// ========================================================================
//  The multiplier's one-ULP deficit
// ========================================================================
// The console's multiply array is not a correctly-rounding multiplier: it comes
// back one step closer to zero on a large fraction of operands, and which ones
// depends on ft alone wherever the exact product is representable in single.
// FPU.cpp's eeMulArray carries the law and the measurement behind it; the VU's
// multiplier is that multiplier, which is why VUops.cpp reaches it through
// EeFpuModel::Mul.
//
// Where the exact product is NOT representable the decision needs fs as well,
// so nothing built out of ft can reach it. iFPUd-arm64.cpp runs the array
// itself there, on a double product it keeps for the purpose. Four singles in a
// Q register have no such product to keep, and a relocated VF would take two
// registers where a relocated FPR takes one. FMLS stands in for it: `t = p;
// FMLS t, fs, ft` leaves the exact error of the rounding, and `t == 0` says the
// product was representable -- what the double product's low 29 bits say there,
// four lanes at a time.
//
// Three conjuncts, ANDed as lane masks and added: an all-ones lane added to the
// raw word is the decrement, and it steps toward zero at either sign.
//
//   * the product is exact, from the FMLS residue;
//   * ft fires the predicate;
//   * the product's exponent field is at least 48.
//
// The last is not eeMulRound's own guard, which is only that the decrement must
// not walk out of the normals. It is wider because the residue cannot be
// trusted below it: under FZ an error smaller than 2^-126 flushes to zero and
// reads as "exact", and the error of a product with exponent e is as small as
// 2^(e-47). 48 is where that stops, so it is the floor of the method, and
// products under 2^-79 keep the word the host gave them.
//
// vuClampMode 4 only, on both emitters. The mask on ft is not a cheaper rung of
// this on its own: the exactness test is what turns a property of ft into a
// property of the product, and a model without it claims 24337908 of the
// 33554432 rows of the four-significand mul.s sweep where the console is low on
// 8299538 -- a worse answer than the plain FMUL it would replace.

// Builds the ft half of the decrement condition into `dst`. The result is a
// bit pattern, not an all-ones lane mask: the caller combines it with the
// exactness mask using Cmtst, which tests for any set bit, so there is no need
// to widen it here.
//
// `tmp` is a second scratch. Neither `dst` nor `tmp` may be `b`.
__fi static void armEmitVuMulDeficitPredicate(const a64::VRegister& dst,
	const a64::VRegister& b, const a64::VRegister& tmp)
{
	pxAssert(!dst.Is(b) && !tmp.Is(b) && !dst.Is(tmp));

	// Bit 11 against a boundary term on bits 12..15. iFPUd-arm64.cpp spells that
	// term b15 & ~(b14 & b13), then ^ b11, which wants an XOR against a shifted
	// operand; NEON has no such form, so the same bit comes out of
	// (b ^ (b << 4)) ^ (b13 & b14 & b15).
	armAsm->Shl(tmp.V4S(), b.V4S(), 1);
	armAsm->And(tmp.V16B(), tmp.V16B(), b.V16B());
	armAsm->Shl(tmp.V4S(), tmp.V4S(), 1);
	armAsm->And(tmp.V16B(), tmp.V16B(), b.V16B()); // bit 15 = b13 & b14 & b15

	armAsm->Shl(dst.V4S(), b.V4S(), 4);
	armAsm->Eor(dst.V16B(), dst.V16B(), b.V16B()); // bit 15 = b15 ^ b11
	armAsm->Eor(tmp.V16B(), tmp.V16B(), dst.V16B());
	armAsm->Shl(tmp.V4S(), tmp.V4S(), 16); // the boundary term, at bit 31

	armAsm->Movi(dst.V4S(), 0x02, a64::LSL, 8);
	armAsm->Orr(dst.V4S(), 0xAA); // mantissa bits 1,3,5,7,9
	armAsm->And(dst.V16B(), dst.V16B(), b.V16B());

	// SRI shifts right and inserts, leaving the top `shift` bits of the
	// destination unchanged. The boundary term is at bit 31, so a shift of 31
	// writes it into bit 0 and leaves the Booth bits at 1..9 alone. That
	// replaces a mask and an OR.
	armAsm->Sri(dst.V4S(), tmp.V4S(), 31);
}

// `dst = a * b`, decremented where the array comes up short. `b` is the recoded
// operand, the one the predicate reads -- the operation is not commutative.
//
// `t` and `u` are clobbered and must be distinct from each other and from all
// three of dst/a/b. ft's half is built first, while both are still free. `dst`
// may be `a` or `b`; the product is then computed twice rather than parked,
// which is the same one instruction either way.
//
// `scalar` is microVU's single-lane form. Only the two multiplies narrow: a
// scalar FMUL zeroes the lanes above it, so the mask the rest of this builds
// comes out zero there and adds nothing.
//
// `floorBlocked` is optional. When a caller passes a register, it is set to a
// non-zero value if any lane satisfied the first two conditions but failed the
// exponent test. Those are the lanes whose FMLS residue flushed to zero, so
// the exactness test could not distinguish an exact product from a rounded
// one. eeMulOneUlpLow recomputes the mantissa product and can, so a caller
// that is able to call it should use this to select those lanes.
__fi static void armEmitVuDefectiveMul(const a64::VRegister& dst, const a64::VRegister& a,
	const a64::VRegister& b, const a64::VRegister& t, const a64::VRegister& u,
	bool scalar = false, const a64::Register* floorBlocked = nullptr)
{
	for (const a64::VRegister& r : {t, u})
		pxAssert(!r.Is(dst) && !r.Is(a) && !r.Is(b));
	pxAssert(!t.Is(u));

	armEmitVuMulDeficitPredicate(u, b, t);

	const auto product = [&](const a64::VRegister& into) {
		if (scalar)
			armAsm->Fmul(into.S(), a.S(), b.S());
		else
			armAsm->Fmul(into.V4S(), a.V4S(), b.V4S());
	};

	const bool aliased = dst.Is(a) || dst.Is(b);
	if (aliased)
	{
		product(t);
	}
	else
	{
		product(dst);
		armAsm->Mov(t.V16B(), dst.V16B());
	}
	armAsm->Fmls(t.V4S(), a.V4S(), b.V4S()); // the rounding's exact error
	armAsm->Fcmeq(t.V4S(), t.V4S(), 0.0);
	armAsm->Cmtst(t.V4S(), t.V4S(), u.V4S()); // ft's half is bits, not a mask

	if (aliased)
		product(dst);

	// The exponent floor, carried inside the mask rather than beside it: a
	// masked-off lane comes out zero, which is below the floor.
	armAsm->And(t.V16B(), t.V16B(), dst.V16B());
	armAsm->Shl(t.V4S(), t.V4S(), 1); // drop the sign
	armAsm->Ushr(t.V4S(), t.V4S(), 24);
	armAsm->Movi(u.V4S(), 48);

	if (!floorBlocked)
	{
		armAsm->Cmhs(t.V4S(), t.V4S(), u.V4S());
		armAsm->Add(dst.V4S(), dst.V4S(), t.V4S());
		return;
	}

	// The comparison writes u rather than t so that t keeps the exponents: at
	// this point t holds the product's biased exponent on lanes that satisfied
	// the first two conditions and zero elsewhere. Clearing the lanes u accepted
	// therefore leaves a non-zero value only where the exponent test was what
	// rejected the lane.
	armAsm->Cmhs(u.V4S(), t.V4S(), u.V4S());
	armAsm->Add(dst.V4S(), dst.V4S(), u.V4S());
	armAsm->Bic(t.V16B(), t.V16B(), u.V16B());
	armAsm->Umaxv(t.S(), t.V4S());
	armAsm->Fmov(*floorBlocked, t.S());
}

// Four lanes under chop with FZ. Subtracting 2^-48 of the product in a
// fused operation removes less than one unit of its 48-bit significand. It
// steps the chopped word down only if the product was exactly representable.
// The signed halfword comparison gives bit 15 & !(bit 14 & bit 13) at bit
// 11 after the shift. BIT keeps the product's own sign, including -0.
//
// The second perturbation reaches at least 0x8000 units. A different result
// means the product may have a short tail. If this perturbation flushed,
// add the product instead: only zero can still compare equal. The caller
// recomputes all lanes on any failure, using the residue test above.
__fi static void armEmitVuDefectiveMul(const a64::VRegister& dst, const a64::VRegister& a,
	const a64::VRegister& b, const a64::VRegister& t, const a64::VRegister& pass,
	const a64::VRegister& bits, const a64::VRegister& scales)
{
	armAsm->Fmul(dst.V4S(), a.V4S(), b.V4S());
	armAsm->Movi(pass.V8H(), 0xe0, a64::LSL, 8);
	armAsm->Cmgt(pass.V8H(), pass.V8H(), b.V8H());
	armAsm->Fmul(t.V4S(), dst.V4S(), scales.S(), 0);
	armAsm->Fmul(scales.V4S(), dst.V4S(), scales.S(), 1);
	armAsm->Shl(pass.V8H(), pass.V8H(), 11);
	armAsm->Eor(pass.V16B(), pass.V16B(), b.V16B());
	armAsm->Movi(bits.V4S(), 0x0a, a64::LSL, 8);
	armAsm->Orr(bits.V4S(), 0xaa);
	armAsm->Cmtst(pass.V4S(), pass.V4S(), bits.V4S());
	armAsm->Fcmeq(bits.V4S(), scales.V4S(), 0.0);
	armAsm->Fmla(t.V4S(), a.V4S(), b.V4S());
	armAsm->Bit(scales.V16B(), dst.V16B(), bits.V16B());
	armAsm->Ushr(pass.V4S(), pass.V4S(), 1);
	armAsm->Fmla(scales.V4S(), a.V4S(), b.V4S());
	armAsm->Bit(dst.V16B(), t.V16B(), pass.V16B());
	armAsm->Fcmeq(pass.V4S(), scales.V4S(), t.V4S());
}

// ========================================================================
//  Pass-throughs of an exponent-255 operand
// ========================================================================
// Sums and products the console forms from an exponent-255 word and an operand
// that leaves it unchanged, where the host has only Inf or NaN for it:
//
//   add/sub  the other operand's exponent is at most 230 -- 25 or more below,
//            where the guard mask keeps nothing of it but its sign; a zero or
//            a denormal included. The answer is the exponent-255 operand,
//            negated where it is a sub's ft.
//   mul      the other operand is +-1.0. The answer is the exponent-255
//            operand with the product's sign, one ULP low where it is ft and
//            fires the deficit predicate (`deficit`).
//
// `dst` receives the answer in those lanes and 0 in the rest; an answer is
// never 0. Both read the operands as they are before any clamp. `t1` and `t2`
// are scratch, and none of dst/t1/t2 may be `a` or `b`.
__fi static void armEmitVuAddPassThrough(const a64::VRegister& dst, const a64::VRegister& a,
	const a64::VRegister& b, bool issub, const a64::VRegister& t1, const a64::VRegister& t2)
{
	for (const a64::VRegister& r : {dst, t1, t2})
		pxAssert(!r.Is(a) && !r.Is(b));
	pxAssert(!dst.Is(t1) && !dst.Is(t2) && !t1.Is(t2));

	armAsm->Shl(t1.V4S(), a.V4S(), 1);
	armAsm->Shl(t2.V4S(), b.V4S(), 1);
	armAsm->Umax(dst.V4S(), t1.V4S(), t2.V4S());
	armAsm->Umin(t1.V4S(), t1.V4S(), t2.V4S());
	armAsm->Movi(t2.V4S(), 0xFF, a64::LSL, 24);
	armAsm->Cmhs(dst.V4S(), dst.V4S(), t2.V4S()); // the larger at exponent 255
	armAsm->Movi(t2.V4S(), 0xE7, a64::LSL, 24);
	armAsm->Cmhi(t1.V4S(), t2.V4S(), t1.V4S());   // the smaller at 230 or below
	armAsm->And(t1.V16B(), t1.V16B(), dst.V16B());

	armAsm->Shl(dst.V4S(), a.V4S(), 1);
	armAsm->Shl(t2.V4S(), b.V4S(), 1);
	armAsm->Cmhi(dst.V4S(), t2.V4S(), dst.V4S()); // b is the larger
	if (issub)
	{
		armAsm->Fneg(t2.V4S(), b.V4S());
		armAsm->Bsl(dst.V16B(), t2.V16B(), a.V16B());
	}
	else
	{
		armAsm->Bsl(dst.V16B(), b.V16B(), a.V16B());
	}
	armAsm->And(dst.V16B(), dst.V16B(), t1.V16B());
}

__fi static void armEmitVuMulPassThrough(const a64::VRegister& dst, const a64::VRegister& a,
	const a64::VRegister& b, bool deficit, const a64::VRegister& t1, const a64::VRegister& t2)
{
	for (const a64::VRegister& r : {dst, t1, t2})
		pxAssert(!r.Is(a) && !r.Is(b));
	pxAssert(!dst.Is(t1) && !dst.Is(t2) && !t1.Is(t2));

	armAsm->Shl(t1.V4S(), a.V4S(), 1);
	armAsm->Shl(t2.V4S(), b.V4S(), 1);
	armAsm->Umax(dst.V4S(), t1.V4S(), t2.V4S());
	armAsm->Umin(t1.V4S(), t1.V4S(), t2.V4S());
	armAsm->Movi(t2.V4S(), 0x7F, a64::LSL, 24);
	armAsm->Cmeq(t1.V4S(), t1.V4S(), t2.V4S());   // the smaller is 1.0
	armAsm->Movi(t2.V4S(), 0xFF, a64::LSL, 24);
	armAsm->Cmhs(t2.V4S(), dst.V4S(), t2.V4S());  // the larger at exponent 255
	armAsm->And(t1.V16B(), t1.V16B(), t2.V16B());
	armAsm->Eor(t2.V16B(), a.V16B(), b.V16B());
	armAsm->Sri(t2.V4S(), dst.V4S(), 1);          // the product's sign, the larger's magnitude
	armAsm->And(dst.V16B(), t2.V16B(), t1.V16B());
	if (!deficit)
		return;

	// ft = 1.0 never fires the predicate, so it needs no test of which side
	// is the exponent-255 one. An all-ones lane added is the decrement.
	armEmitVuMulDeficitPredicate(t1, b, t2);
	armAsm->Cmtst(t1.V4S(), t1.V4S(), t1.V4S());
	armAsm->Cmtst(t2.V4S(), dst.V4S(), dst.V4S());
	armAsm->And(t1.V16B(), t1.V16B(), t2.V16B());
	armAsm->Add(dst.V4S(), dst.V4S(), t1.V4S());
}

// MADD/MSUB and their A-forms: an exponent-255 ACC plus or minus a product at
// exponent 230 or below is ACC. The product's exponent is taken from the
// operand words, e_a + e_b - 127 + carry, which covers an exponent-255
// multiplicand too; a zero or denormal one has exponent 0. The carry comes from
// a host multiply of the two mantissas under exponent 140: s = e_a + e_b + 153
// + carry, and the product is at 230 or below where s < 511.
//
// Same contract as the two above, with `acc` read alongside `a` and `b`.
__fi static void armEmitVuMulAddPassThrough(const a64::VRegister& dst, const a64::VRegister& acc,
	const a64::VRegister& a, const a64::VRegister& b, const a64::VRegister& t1, const a64::VRegister& t2)
{
	for (const a64::VRegister& r : {dst, t1, t2})
		pxAssert(!r.Is(a) && !r.Is(b) && !r.Is(acc));
	pxAssert(!dst.Is(t1) && !dst.Is(t2) && !t1.Is(t2));

	armAsm->Movi(dst.V4S(), 0x46, a64::LSL, 24);
	armAsm->Shl(t1.V4S(), a.V4S(), 9);
	armAsm->Sri(dst.V4S(), t1.V4S(), 9);
	armAsm->Movi(t2.V4S(), 0x46, a64::LSL, 24);
	armAsm->Shl(t1.V4S(), b.V4S(), 9);
	armAsm->Sri(t2.V4S(), t1.V4S(), 9);
	armAsm->Fmul(dst.V4S(), dst.V4S(), t2.V4S());
	armAsm->Ushr(dst.V4S(), dst.V4S(), 23);       // 153 + carry
	armAsm->Shl(t1.V4S(), a.V4S(), 1);
	armAsm->Usra(dst.V4S(), t1.V4S(), 24);
	armAsm->Shl(t1.V4S(), b.V4S(), 1);
	armAsm->Usra(dst.V4S(), t1.V4S(), 24);        // s = e_a + e_b + 153 + carry
	armAsm->Movi(t1.V4S(), 0x01, a64::MSL, 8);    // 511
	armAsm->Cmhi(dst.V4S(), t1.V4S(), dst.V4S()); // the product at 230 or below

	armAsm->Shl(t1.V4S(), acc.V4S(), 1);
	armAsm->Movi(t2.V4S(), 0xFF, a64::LSL, 24);
	armAsm->Cmhs(t1.V4S(), t1.V4S(), t2.V4S());   // ACC at exponent 255
	armAsm->And(dst.V16B(), dst.V16B(), t1.V16B());
	armAsm->And(dst.V16B(), dst.V16B(), acc.V16B());
}

// `dst` takes the pass-through word in the lanes `pass` marks. `t` is scratch.
__fi static void armEmitVuPassThroughSelect(const a64::VRegister& dst, const a64::VRegister& pass,
	const a64::VRegister& t)
{
	pxAssert(!t.Is(dst) && !t.Is(pass));
	armAsm->Cmeq(t.V4S(), pass.V4S(), 0);
	armAsm->Bif(dst.V16B(), pass.V16B(), t.V16B());
}
