// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// Built with -ffp-contract=off (pcsx2/CMakeLists.txt): microVU rounds the product and the
// sum of a multiply-add separately.

#include "VuAotKernels.h"

#include "VU.h"

#include <algorithm>
#include <arm_neon.h>
#include <cfloat>
#include <type_traits>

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
		StoreXyz(&vu.VF[loop.screen], vmulq_n_f32(clip3, q3));
		StoreXyz(&vu.VF[loop.stq], vmulq_n_f32(uv3, q3));

		const float32x4_t clip2 = m.Transform(acc, LoadPosition(posSrc + step));
		vst1q_f32(&vu.VF[loop.clip[last]].F[0], clip2);
		vst1_f32(&vu.VF[loop.uv[last]].F[0], LoadUv(uvSrc + step));

		StoreXyz(&vu.VF[loop.pos], LoadPosition(posSrc + 2 * step));
		vst1_u32(&vu.VF[loop.rawUv].UL[0], vld1_u32(reinterpret_cast<const u32*>(uvSrc + 2 * step)));

		vst1q_f32(&vu.ACC.F[0], acc);
		*entryQ = Reciprocal(clip2);
		vu.VI[loop.viIn].US[0] = static_cast<u16>(in + passes * stride);
		vu.VI[loop.viOut].US[0] = static_cast<u16>(out + passes * stride);
		vu.VI[loop.viCount].US[0] = static_cast<u16>(visit - passes);
		return passes;
	}
} // namespace vuaot::kernels
