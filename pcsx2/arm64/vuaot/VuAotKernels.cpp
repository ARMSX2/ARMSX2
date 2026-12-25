// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// Built with -ffp-contract=off (pcsx2/CMakeLists.txt): microVU rounds the product and the
// sum of a multiply-add separately.

#include "VuAotKernels.h"

#include "VU.h"

#ifndef XXH_versionNumber
#define XXH_STATIC_LINKING_ONLY 1
#define XXH_INLINE_ALL 1
#include "xxhash.h"
#endif

#include <algorithm>
#include <arm_neon.h>
#include <cfloat>
#include <type_traits>
#include <vector>

namespace vuaot::kernels
{
	namespace
	{
		constexpr u32 kMemQwords = 0x400;

		// The clamp microVU puts on an operand at clamp mode 1 (mVUclamp1).
		__fi float32x4_t Clamp(float32x4_t v)
		{
			return vmaxnmq_f32(vminnmq_f32(v, vdupq_n_f32(FLT_MAX)), vdupq_n_f32(-FLT_MAX));
		}

		__fi float32x4_t Load(const VECTOR& v) { return vld1q_f32(&v.F[0]); }

		// Writes x, y and z, or x and y, of a register in one store. The code that comes next loads the whole
		// register, and a load of what several stores wrote waits until they have all reached the cache.
		__fi void SetXyz(VECTOR& reg, float32x4_t v) { vst1q_f32(&reg.F[0], vcopyq_laneq_f32(v, 3, Load(reg), 3)); }
		__fi void SetXy(VECTOR& reg, float32x2_t v) { vst1q_f32(&reg.F[0], vcombine_f32(v, vget_high_f32(Load(reg)))); }

		// Stores x, y and z and keeps the w there is. A whole store with w put back afterwards takes one
		// vector operation, where a store of two lanes and one of the third take two or three, and the
		// vector pipes are what limits the loop on a Cortex-A77.
		__fi void StoreXyz(void* dst, uint32x4_t v)
		{
			u32* const words = static_cast<u32*>(dst);
			const u32 w = words[3];
			vst1q_u32(words, v);
			words[3] = w;
		}
		__fi void StoreXyz(void* dst, float32x4_t v) { StoreXyz(dst, vreinterpretq_u32_f32(v)); }

		// FTOI4 of any word, those with an exponent of 255 included (mVU_FTOIx).
		__fi uint32x4_t ToFixed4(float32x4_t v)
		{
			const int32x4_t top = vminq_s32(vreinterpretq_s32_f32(v), vdupq_n_s32(0x7F7FFFFF));
			const uint32x4_t both = vminq_u32(vreinterpretq_u32_s32(top), vdupq_n_u32(0xFF7FFFFF));
			return vreinterpretq_u32_s32(vcvtq_n_s32_f32(vreinterpretq_f32_u32(both), 4));
		}

		// FTOI4 of finite numbers.
		__fi uint32x4_t FiniteToFixed4(float32x4_t v) { return vreinterpretq_u32_s32(vcvtq_n_s32_f32(v, 4)); }

		__fi float32x4_t LoadPosition(const u8* src) { return vcvtq_n_f32_s32(vld1q_s32(reinterpret_cast<const s32*>(src)), 4); }
		__fi float32x2_t LoadUv(const u8* src) { return vcvt_n_f32_s32(vld1_s32(reinterpret_cast<const s32*>(src)), 12); }

		// VF0.w / clip.w for a finite w. A zero divisor gives an infinity here and the largest float with
		// that sign after the clamp, as microVU does.
		__fi float Reciprocal(float32x4_t clip)
		{
			const float q = 1.0f / vgetq_lane_f32(clip, 3);
			return vgetq_lane_f32(Clamp(vsetq_lane_f32(q, clip, 0)), 0);
		}

		// The words' exponents and mantissas, in the upper 31 bits.
		__fi uint32x4_t Magnitude(float32x4_t v) { return vshlq_n_u32(vreinterpretq_u32_f32(v), 1); }

		struct Matrix
		{
			float32x4_t x, y, z;

			__fi float32x4_t Transform(float32x4_t acc, float32x4_t pos) const
			{
				acc = vaddq_f32(acc, vmulq_laneq_f32(x, pos, 0));
				acc = vaddq_f32(acc, vmulq_laneq_f32(y, pos, 1));
				return vaddq_f32(vmulq_laneq_f32(z, pos, 2), acc);
			}
		};
	} // namespace

	u32 FastForwardVertexLoop(VURegs& vu, const VertexLoop& loop, u32 half, s32 cycles, float* entryQ)
	{
		const u32 visit = vu.VI[loop.viCount].US[0];
		const u32 stride = vu.VI[loop.viStride].US[0];
		const u32 in = vu.VI[loop.viIn].US[0];
		const u32 out = vu.VI[loop.viOut].US[0];
		if (visit < kVertexLoopMinPasses || static_cast<s32>(visit * loop.passCycles) > cycles)
			return 0;

		// The visit reads the `length` quadwords from in + 1 on and writes those from out + 1 on.
		const u32 length = visit * stride;
		const u32 inFirst = (in + 1) % kMemQwords, outFirst = (out + 1) % kMemQwords;
		if (stride < 2 || stride >= 0x8000 || std::max(inFirst, outFirst) + length > kMemQwords)
			return 0;
		// Before it loads vertex k the loop has made the stores of passes up to k - 1, and the code below
		// those up to k + 2: it stores a vertex, which the loop does three passes after loading it, before
		// it loads the next. So the stores of three passes come earlier than the loop makes them. With the
		// output at least three vertices behind the input, as when a loop works in place, all of them land on
		// input that has been read. Output in front of the input has to be clear of all of it.
		if (outFirst > inFirst ? outFirst - inFirst < length : inFirst - outFirst < 3 * stride)
			return 0;

		const u32 passes = (visit - kVertexLoopTail) & ~1u;

		// The matrix is clamped, a loaded vertex is converted from integers, and rounding toward zero
		// stops an overflow at the largest float. So if what the sums start from is finite too,
		// every sum, product and fixed point conversion below is of finite numbers. microVU's
		// clamps of those change nothing, and the order of an add's operands does not matter.
		// (The position's w is not used and can hold anything.)
		const float32x4_t translate = Load(vu.VF[loop.translate]);
		const float32x4_t firstAcc = Load(vu.ACC);
		const float32x4_t firstPos = vsetq_lane_f32(0.0f, Load(vu.VF[loop.pos]), 3);
		if (vmaxvq_u32(vmaxq_u32(vmaxq_u32(Magnitude(translate), Magnitude(firstAcc)), Magnitude(firstPos))) >= 0xFF000000)
			return 0;

		const float32x4_t acc = vaddq_f32(translate, vdupq_n_f32(0.0f));
		const Matrix m = {Clamp(Load(vu.VF[loop.matrix[0]])), Clamp(Load(vu.VF[loop.matrix[1]])),
			Clamp(Load(vu.VF[loop.matrix[2]]))};
		// uv.z by the half that converts the vertex.
		const float32x4_t uvClamped[2] = {Clamp(Load(vu.VF[loop.uv[0]])), Clamp(Load(vu.VF[loop.uv[1]]))};

		const size_t step = stride * 16;
		const u8* uvSrc = vu.Mem + inFirst * 16;
		const u8* posSrc = uvSrc + step - 16;
		u8* stqDst = vu.Mem + outFirst * 16;
		u8* posDst = stqDst + step - 16;

		// The three vertices already in the loop. The results they have so far, and Q, can be any words.
		{
			StoreXyz(stqDst, Load(vu.VF[loop.stq]));
			StoreXyz(posDst, ToFixed4(Load(vu.VF[loop.screen])));
			stqDst += step, posDst += step;

			const float q2 = *entryQ;
			StoreXyz(stqDst, vmulq_n_f32(uvClamped[half ^ 1], q2));
			StoreXyz(posDst, ToFixed4(vmulq_n_f32(Clamp(Load(vu.VF[loop.clip[half ^ 1]])), q2)));
			stqDst += step, posDst += step;

			const float32x4_t clip = m.Transform(firstAcc, firstPos);
			const float q1 = Reciprocal(clip);
			const int32x2_t rawUv = vld1_s32(&vu.VF[loop.rawUv].SL[0]);
			const float32x4_t uv = vcombine_f32(vcvt_n_f32_s32(rawUv, 12), vget_high_f32(uvClamped[half]));
			StoreXyz(stqDst, vmulq_n_f32(uv, q1));
			StoreXyz(posDst, FiniteToFixed4(vmulq_n_f32(clip, q1)));
			stqDst += step, posDst += step;
		}

		// uv.z of the next vertex and of the one after it.
		float32x2_t uvZ = {vgetq_lane_f32(uvClamped[half ^ 1], 2), vgetq_lane_f32(uvClamped[half], 2)};
		u32 left = passes - 3;

		// Four vertices at a time, so that one divide serves four and no operation waits for the
		// one before it.
		const float32x4_t one = vdupq_n_f32(1.0f);
		for (; left >= 4; left -= 4)
		{
			float32x4_t clip[4], uv[4];
			for (u32 n = 0; n < 4; n++)
			{
				clip[n] = m.Transform(acc, LoadPosition(posSrc + n * step));
				uv[n] = vcombine_f32(LoadUv(uvSrc + n * step), (n & 1) ? vrev64_f32(uvZ) : uvZ);
			}
			posSrc += 4 * step, uvSrc += 4 * step;
			const float32x4_t zw01 = vzip2q_f32(clip[0], clip[1]), zw23 = vzip2q_f32(clip[2], clip[3]);
			const float32x4_t w = vcombine_f32(vget_high_f32(zw01), vget_high_f32(zw23));
			const float32x4_t q = Clamp(vdivq_f32(one, w));
			const auto store = [&]<int n>() {
				StoreXyz(stqDst + n * step, vmulq_laneq_f32(uv[n], q, n));
				StoreXyz(posDst + n * step, FiniteToFixed4(vmulq_laneq_f32(clip[n], q, n)));
			};
			store.template operator()<0>();
			store.template operator()<1>();
			store.template operator()<2>();
			store.template operator()<3>();
			stqDst += 4 * step, posDst += 4 * step;
		}

		for (; left; left--)
		{
			const float32x4_t clip = m.Transform(acc, LoadPosition(posSrc));
			const float32x4_t uv = vcombine_f32(LoadUv(uvSrc), uvZ);
			uvZ = vrev64_f32(uvZ);
			posSrc += step, uvSrc += step;
			const float q = Reciprocal(clip);
			StoreXyz(stqDst, vmulq_n_f32(uv, q));
			StoreXyz(posDst, FiniteToFixed4(vmulq_n_f32(clip, q)));
			stqDst += step, posDst += step;
		}

		// The last three vertices stay in the loop, each a pass behind the next. The last pass was the
		// other half's, which converted uv and clip of the middle one.
		const u32 last = half ^ 1;
		const float32x4_t clip3 = m.Transform(acc, LoadPosition(posSrc));
		const float q3 = Reciprocal(clip3);
		const float32x4_t uv3 = vcombine_f32(LoadUv(uvSrc), uvZ);
		SetXyz(vu.VF[loop.screen], vmulq_n_f32(clip3, q3));
		SetXyz(vu.VF[loop.stq], vmulq_n_f32(uv3, q3));

		const float32x4_t clip2 = m.Transform(acc, LoadPosition(posSrc + step));
		vst1q_f32(&vu.VF[loop.clip[last]].F[0], clip2);
		SetXy(vu.VF[loop.uv[last]], LoadUv(uvSrc + step));

		SetXyz(vu.VF[loop.pos], LoadPosition(posSrc + 2 * step));
		SetXy(vu.VF[loop.rawUv], vreinterpret_f32_u32(vld1_u32(reinterpret_cast<const u32*>(uvSrc + 2 * step))));

		vst1q_f32(&vu.ACC.F[0], acc);
		*entryQ = Reciprocal(clip2);
		vu.VI[loop.viIn].US[0] = static_cast<u16>(in + passes * stride);
		vu.VI[loop.viOut].US[0] = static_cast<u16>(out + passes * stride);
		vu.VI[loop.viCount].US[0] = static_cast<u16>(visit - passes);
		return passes;
	}

	namespace
	{
		// Moves when a routine changes what it does with the state or the parameters saved code hands it.
		constexpr u32 kRoutinesRevision = 1;

		struct Loop;
		using Routine = u32 (*)(VURegs& vu, const Loop& loop, u32 start, s32 cycles, float* q);

		struct Loop
		{
			// XXH3-128 of the loop's instruction words, from the first start to the end of the code its last
			// block exits to. That code counts because it decides which adds of a block take the PS2's adder.
			// These words have to be ones of which none does while I holds no packing limit at the entry.
			XXH128_hash_t words;
			u32 pairs;
			struct Start
			{
				u32 pair;  // from the loop's first
				u64 block; // XXH3 of the words of the block there
			} starts[2];
			u32 blockPairs; // the length of those blocks
			u32 minPasses;
			Routine run;
			VertexLoop vertex;
		};

		u32 RunVertexLoop(VURegs& vu, const Loop& loop, u32 start, s32 cycles, float* q)
		{
			return FastForwardVertexLoop(vu, loop.vertex, start, cycles, q);
		}

		constexpr Loop kLoops[] = {
			{{0xeb25cbf650567080, 0xefe764d0b12be362}, 22, {{0, 0xdcfa782982c79b7d}, {11, 0x25019dd655299e8e}}, 9, kVertexLoopMinPasses, &RunVertexLoop,
				{.matrix = {20, 21, 22}, .translate = 23, .pos = 2, .clip = {4, 3}, .rawUv = 7, .uv = {9, 8}, .screen = 5, .stq = 10,
					.viIn = 2, .viOut = 3, .viStride = 4, .viCount = 5, .passCycles = 9}},
		};

#ifdef PCSX2_RECOMPILER_TESTS
		std::vector<Loop> s_table(std::begin(kLoops), std::end(kLoops));
#else
		constexpr const Loop (&s_table)[std::size(kLoops)] = kLoops;
#endif

		Stats s_stats;

		// Run's argument: the loop, the start and the lane of the Q pair.
		constexpr u32 kStartShift = 16, kLaneShift = 17;
	} // namespace

	bool FindLoop(const u32* micro, u32 memPairs, u32 pair, u32 pairs, LoopEntry& out, PairRange& read)
	{
		read = {};
		for (u32 n = 0; n < std::size(s_table); n++)
		{
			const Loop& loop = s_table[n];
			if (loop.blockPairs != pairs || pair + pairs > memPairs)
				continue;
			const u64 block = XXH3_64bits(micro + pair * 2, pairs * 8);
			for (u32 start = 0; start < 2; start++)
			{
				if (loop.starts[start].block != block || pair < loop.starts[start].pair)
					continue;
				const u32 first = pair - loop.starts[start].pair;
				const u32 end = first + loop.pairs;
				if (end > memPairs)
					continue;
				read = read.end ? PairRange{std::min(read.first, first), std::max(read.end, end)} : PairRange{first, end};
				if (!XXH128_isEqual(XXH3_128bits(micro + first * 2, loop.pairs * 8), loop.words))
					continue;
				read = {first, end};
				out = {n, start, loop.vertex.viCount, loop.minPasses, loop.vertex.passCycles};
				return true;
			}
		}
		return false;
	}

	s32 RunArgument(const LoopEntry& entry, const BlockState& block)
	{
		// A divide that is in flight for up to seven more cycles lands before the block's first multiply by Q,
		// which then reads the pending lane.
		if (block.q > 7 || block.p || block.xgkick || block.packedAdds)
			return -1;
		return static_cast<s32>(entry.loop | (entry.start << kStartShift) | ((block.q ? 1u : 0u) << kLaneShift));
	}

	s32 Run(u32 argument, VURegs& vu, s32 cycles, float* q)
	{
		const Loop& loop = s_table[argument & ((1u << kStartShift) - 1)];
		const u32 lane = argument >> kLaneShift;
		float value = q[lane];
		const u32 passes = loop.run(vu, loop, (argument >> kStartShift) & 1, cycles, &value);
		if (passes)
		{
			// (in one store, as in SetXyz)
			const float32x4_t pair = vld1q_f32(q);
			vst1q_f32(q, lane ? vsetq_lane_f32(value, pair, 1) : vsetq_lane_f32(value, pair, 0));
		}
		(passes ? s_stats.runs : s_stats.refused)++;
		s_stats.passes += passes;
		return static_cast<s32>(passes * loop.vertex.passCycles);
	}

	u64 TableStamp()
	{
		u64 stamp = kRoutinesRevision;
		for (const Loop& l : s_table)
		{
			const u32 parts[] = {l.pairs, l.starts[0].pair, l.starts[1].pair, l.blockPairs, l.minPasses};
			stamp = XXH3_64bits_withSeed(&l.words, sizeof(l.words), stamp);
			stamp = XXH3_64bits_withSeed(parts, sizeof(parts), stamp);
			stamp = XXH3_64bits_withSeed(&l.vertex, sizeof(l.vertex), stamp);
		}
		return stamp;
	}

	const char* CompiledAt() { return __DATE__ " " __TIME__; }

	Stats GetStats() { return s_stats; }

#ifdef PCSX2_RECOMPILER_TESTS
	void TestAddVertexLoop(const u32* words, u32 pairs, const u32 (&starts)[2], u32 blockPairs, const VertexLoop& loop)
	{
		s_table.push_back({XXH3_128bits(words, pairs * 8), pairs,
			{{starts[0], XXH3_64bits(words + starts[0] * 2, blockPairs * 8)}, {starts[1], XXH3_64bits(words + starts[1] * 2, blockPairs * 8)}}, blockPairs,
			kVertexLoopMinPasses, &RunVertexLoop, loop});
	}

	void TestResetTable(bool shipped)
	{
		s_table.assign(std::begin(kLoops), shipped ? std::end(kLoops) : std::begin(kLoops));
	}
#endif
} // namespace vuaot::kernels
