// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once
#include "common/Pcsx2Types.h"

#include <atomic>
#include <bit>

/*	The recompilers call this mid-block, where a plain AAPCS call would cost
	them their register allocators. preserve_all moves the cost into the callee,
	which saves the general registers its digit loop uses and no vector
	register, so a site spills q0-q7 and x2-x8 and nothing else.

	Without the attribute the convention is plain AAPCS;
	EEFPU_MODEL_CALL_SPARES_MOST is what the emitters read to widen the spill to
	the whole caller-saved set.

	clang-cl answers __has_attribute(preserve_all), but the Microsoft C++
	mangler has no encoding for the convention and rejects every declaration
	that reaches codegen carrying it, so the arm64 Windows build takes the wide
	spill. C linkage would carry the attribute past the mangler, at the price of
	one flat scope for both namespaces, where EeFpuModel::RecipSqrt and
	VuEfuModel::RecipSqrt share a name.  */
#if defined(__has_attribute) && __has_attribute(preserve_all) && !defined(_MSC_VER) && !defined(__wasm__)
#define EEFPU_MODEL_CALL __attribute__((preserve_all))
#define EEFPU_MODEL_CALL_SPARES_MOST 1
#else
#define EEFPU_MODEL_CALL
#define EEFPU_MODEL_CALL_SPARES_MOST 0
#endif

/*	The EE FPU's arithmetic in bits: a range that runs to 0x7FFFFFFF rather than
	to FLT_MAX, an adder with no guard bits, a multiplier array whose low columns
	are truncated, denormals flushed on the way in and out, and chop. FPU.cpp
	states the model and carries the console rows behind each part of it.

	The VU FMAC is the same unit and reads it from here.

	The flag registers are not modelled: the EE writes FCR31 and the VU writes a
	per-lane MAC nibble beside a sticky STATUS field, so each caller spells its
	own out of a Result.
*/
namespace EeFpuModel
{
	// What one rounding step produced.
	struct Result
	{
		u32 bits;       // the EE single the unit wrote
		bool overflow;  // past 0x7FFFFFFF once rounded, so saturated to it
		bool underflow; // nonzero below 2^-126, so flushed to a signed zero
	};

	EEFPU_MODEL_CALL Result AddSub(u32 a, u32 b, bool issub);
	EEFPU_MODEL_CALL Result Mul(u32 fs, u32 ft);

	struct Accumulate
	{
		Result product;
		Result result;
	};

	// An overflowing product ends the instruction where it is: `result` is then
	// the saturated product and the accumulator is never read, so an addend of
	// -0x7FFFFFFF does not cancel it.
	EEFPU_MODEL_CALL Accumulate MulAccumulate(u32 acc, u32 fs, u32 ft, bool issub);

	// The divide unit: integer digit recurrences with no rounding step, which
	// no host rounding mode reproduces. A zero divisor must be answered by the
	// caller -- what it raises and what sign it saturates with differ between
	// DIV and RSQRT.
	EEFPU_MODEL_CALL u32 Divide(u32 a, u32 b);
	EEFPU_MODEL_CALL u32 SqrtBits(u32 t);

	// The composition silicon performs, as one call: the root has nowhere to
	// live across a second.
	EEFPU_MODEL_CALL u32 RecipSqrt(u32 a, u32 t);

	// The divide unit's kept answers: what it adds to the truncated 24-bit quotient, 0 or 1.
	namespace Kept
	{
		// 1.0 / x is most VU DIVs and the divisor alone decides, so every divisor has 2 bits: 0 not run yet, 1 T, 2 T+1.
		// Any thread may write them; an entry only goes from 0 to its value.
		extern std::atomic<u8> g_recip[1u << 21];

		// The latest answers for other dividends. An entry is one word, operands and answer together, so threads can
		// share them: another thread's entry either matches in full or is a miss.
		inline constexpr u32 BITS = 10;
		extern std::atomic<u64> g_divide[1u << BITS];

		inline u32 Slot(u64 key)
		{
			return static_cast<u32>((key * 0x9E3779B97F4A7C15ull) >> (64 - BITS));
		}

		inline u64 DivideKey(u32 sma, u32 smb)
		{
			return (static_cast<u64>(sma) << 25) | (static_cast<u64>(smb) << 1);
		}

		// Takes the significands with their hidden bits. More than 1: not kept.
		inline u64 DivideUp(u32 sma, u32 smb)
		{
			if (sma == 0x800000u)
			{
				const u32 i = smb & 0x7FFFFFu;
				return ((g_recip[i >> 2].load(std::memory_order_relaxed) >> ((i & 3u) * 2u)) & 3u) - 1u;
			}
			const u64 key = DivideKey(sma, smb);
			return g_divide[Slot(key)].load(std::memory_order_relaxed) ^ key;
		}

		// One bit per square root the cap leaves open, indexed by the significand and the exponent's parity: 1 is T+1.
		// Written only before g_roots_ready is set.
		extern u64 g_root_up[1u << 18];
		extern std::atomic<bool> g_roots_ready;

		// Works out every root first, then every reciprocal on a background thread; stopping does not wait for it.
		void StartFill();
		void StopFill();
	} // namespace Kept

#ifdef PCSX2_RECOMPILER_TESTS
	/*	The divide unit's digit recurrence on the two 24-bit significands, hidden
		bit in, cap shortcut included, in the form Divide normalises: 25 bits when
		ma >= mb, 24 when not. DivideSignificand is what Divide runs;
		DivideSignificandPortable is the reference loop. */
	namespace Internal
	{
		u32 DivideSignificand(u32 ma, u32 mb);
		u32 DivideSignificandPortable(u32 ma, u32 mb);
		// How many times Divide and SqrtBits have fallen through to the digits.
		u64 DivideRecurrenceRuns();
		// The whole of what StartFill does, on this thread.
		void FillReciprocals();
		void FillRoots();
		// The root's 24-bit significand from the digits, cap shortcut included, without the table.
		u32 SqrtSignificand(u32 m);
	} // namespace Internal
#endif

	/*	The same unit against a register file in EeFpuFormat.h's relocated form.
		The recompiler holds every FPR as a double there, so reaching the word
		form above costs it a narrow at each operand and a widen at the result,
		re-emitted at every call site for a conversion that is the same at all
		of them and can be done here instead.  */
	namespace Slot
	{
		EEFPU_MODEL_CALL u64 Divide(u64 fs, u64 ft);
		EEFPU_MODEL_CALL u64 Sqrt(u64 ft);
		EEFPU_MODEL_CALL u64 RecipSqrt(u64 fs, u64 ft);

		// `product` decremented by the one EE ULP the multiply array loses on
		// the rows its truncated columns decide, and returned unchanged on the
		// rest.
		EEFPU_MODEL_CALL u64 MulDeficit(u64 fs, u64 ft, u64 product);
	} // namespace Slot

	EEFPU_MODEL_CALL bool MulOneUlpLow(u32 fs, u32 ft);

	// The host's own singles, in whatever mode it rounds, inside the VU FMAC's bounds (VuNeonInterp.h). Nothing here
	// raises O or U; callers clear both, and run the full model wherever AddSubOperand or Mul says no.
	namespace Chop
	{
		// Zero or a field in [25, 253]: a nonzero sum stays in 2^-125 to 2^128, where the masked host add is eeRoundToSingle().
		inline bool AddSubOperand(u32 w)
		{
			const u32 mag = w & 0x7FFFFFFFu;
			return mag == 0 || (mag >> 23) - 25u <= 253u - 25u;
		}

		inline u32 AddSub(u32 a, u32 b, bool issub)
		{
			const u32 ea = (a >> 23) & 0xFFu;
			const u32 eb = (b >> 23) & 0xFFu;
			const u32 diff = ea > eb ? ea - eb : eb - ea;
			const u32 keep = (diff < 25u ? (~0u << diff) >> 1 : 0u) | 0x80000000u;
			if (ea > eb)
				b &= keep;
			else
				a &= keep;
			b ^= issub ? 0x80000000u : 0u;
			return std::bit_cast<u32>(std::bit_cast<float>(a) + std::bit_cast<float>(b));
		}

		// A zero field is a signed zero. Fields in [1, 254] summing to [175, 378]
		// keep the product in [2^-79, 2^126) and any tail above 2^-126.
		inline bool Mul(u32 fs, u32 ft, u32& out)
		{
			const u32 es = (fs >> 23) & 0xFFu;
			const u32 et = (ft >> 23) & 0xFFu;
			if (es == 0 || et == 0)
			{
				out = (fs ^ ft) & 0x80000000u;
				return true;
			}
			if (es == 255 || et == 255 || es + et - 175u > 378u - 175u)
				return false;

			u32 w = std::bit_cast<u32>(std::bit_cast<float>(fs) * std::bit_cast<float>(ft));
			const u64 prod = static_cast<u64>(0x800000u | (fs & 0x7FFFFFu)) * (0x800000u | (ft & 0x7FFFFFu));
			const u64 tail = prod & ((u64{1} << (23 + (prod >> 47))) - 1u);
			if (tail == 0)
			{
				// A negative Booth digit among digits 0..4, or bit 11 against bits 13..15.
				const u32 run = (((ft << 1) & ft) << 1) & ft;
				w -= ((ft & 0x2AAu) | (((run ^ (ft << 4) ^ ft) >> 15) & 1u)) != 0;
			}
			else if (tail < 0x8000u && MulOneUlpLow(fs, ft))
			{
				w -= 1;
			}
			out = w;
			return true;
		}

		inline bool MulAdd(u32 acc, u32 fs, u32 ft, bool issub, u32& out)
		{
			u32 product;
			if (!AddSubOperand(acc) || !Mul(fs, ft, product))
				return false;
			out = AddSub(acc, product, issub);
			return true;
		}
	} // namespace Chop
} // namespace EeFpuModel
