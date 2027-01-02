// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-FileCopyrightText: 2027 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Adapted from the 2wist MPEG-2 slice decoder by Noctil Patchworks.
// This decoder works on complete frame pictures in private storage.

#include "HLE/Movie.h"

#if defined(ARCH_ARM64) && defined(__linux__) && !defined(__ANDROID__)
#include "IPU/IPU_MultiISA.h"

#include <algorithm>
#include <arm_neon.h>
#include <array>
#include <cstring>
#include <vector>

namespace MovieHLE
{
	namespace
	{
		constexpr u32 kMbSize = 384;
		struct Reader
		{
			const u8* data;
			u64 pos; // bits
			u64 end;

			// 57 good bits, at the top.
			__fi u64 Peek64() const
			{
				if (pos >= end) [[unlikely]]
					return 0;
				u64 v = 0;
				const size_t available = (end >> 3) - (pos >> 3);
				if (available >= 8) [[likely]]
					std::memcpy(&v, data + (pos >> 3), 8);
				else
					std::memcpy(&v, data + (pos >> 3), available);
				return __builtin_bswap64(v) << (pos & 7);
			}
			__fi u32 Peek(u32 n) const { return static_cast<u32>(Peek64() >> (64 - n)); }
			__fi void Skip(u32 n) { pos += n; }
			__fi u32 Get(u32 n)
			{
				const u32 v = Peek(n);
				pos += n;
				return v;
			}
			__fi void Align() { pos = (pos + 7) & ~u64{7}; }
		};

		// Index by the first eight bits. Prefixes below four use LongCode and the IPU tables.
		struct Codes
		{
			std::array<u32, 256> b14, b15;
		};
		constexpr u32 Packed(const DCTtab& t) { return t.len | t.run << 8 | t.level << 16; }
		constexpr Codes MakeCodes()
		{
			Codes c = {};
			for (u32 i = 4; i < 256; i++)
			{
				c.b14[i] = Packed(i >= 64 ? DCT.next[(i >> 4) - 4] : DCT.tab0[i - 4]);
				c.b15[i] = Packed(DCT.tab0a[i - 4]);
			}
			return c;
		}
		constexpr Codes kCodes = MakeCodes();

		// Return zero for an invalid long code.
		u32 LongCode(u32 code, bool b15)
		{
			if (code >= 512)
				return Packed(b15 ? DCT.tab1a[(code >> 6) - 8] : DCT.tab1[(code >> 6) - 8]);
			if (code >= 256)
				return Packed(DCT.tab2[(code >> 4) - 16]);
			if (code >= 128)
				return Packed(DCT.tab3[(code >> 3) - 16]);
			if (code >= 64)
				return Packed(DCT.tab4[(code >> 2) - 16]);
			if (code >= 32)
				return Packed(DCT.tab5[(code >> 1) - 16]);
			if (code >= 16)
				return Packed(DCT.tab6[code - 16]);
			return 0;
		}

		// Inverse transform as in IDCT_Block_Neon, skipping zero halves.

		constexpr int W1 = 2841, W2 = 2676, W3 = 2408, W5 = 1609, W6 = 1108, W7 = 565;

		__fi int32x4_t Mul(int32x4_t a, int n) { return vmulq_n_s32(a, n); }

		__fi void Transpose(int16x8_t r[8])
		{
			const int16x8_t t0 = vtrn1q_s16(r[0], r[1]), t1 = vtrn2q_s16(r[0], r[1]);
			const int16x8_t t2 = vtrn1q_s16(r[2], r[3]), t3 = vtrn2q_s16(r[2], r[3]);
			const int16x8_t t4 = vtrn1q_s16(r[4], r[5]), t5 = vtrn2q_s16(r[4], r[5]);
			const int16x8_t t6 = vtrn1q_s16(r[6], r[7]), t7 = vtrn2q_s16(r[6], r[7]);
			const auto s32 = [](int16x8_t v) { return vreinterpretq_s32_s16(v); };
			const auto s64 = [](int32x4_t v) { return vreinterpretq_s64_s32(v); };
			const auto s16 = [](int64x2_t v) { return vreinterpretq_s16_s64(v); };
			const int32x4_t u0 = vtrn1q_s32(s32(t0), s32(t2)), u2 = vtrn2q_s32(s32(t0), s32(t2));
			const int32x4_t u1 = vtrn1q_s32(s32(t1), s32(t3)), u3 = vtrn2q_s32(s32(t1), s32(t3));
			const int32x4_t u4 = vtrn1q_s32(s32(t4), s32(t6)), u6 = vtrn2q_s32(s32(t4), s32(t6));
			const int32x4_t u5 = vtrn1q_s32(s32(t5), s32(t7)), u7 = vtrn2q_s32(s32(t5), s32(t7));
			r[0] = s16(vtrn1q_s64(s64(u0), s64(u4)));
			r[4] = s16(vtrn2q_s64(s64(u0), s64(u4)));
			r[1] = s16(vtrn1q_s64(s64(u1), s64(u5)));
			r[5] = s16(vtrn2q_s64(s64(u1), s64(u5)));
			r[2] = s16(vtrn1q_s64(s64(u2), s64(u6)));
			r[6] = s16(vtrn2q_s64(s64(u2), s64(u6)));
			r[3] = s16(vtrn1q_s64(s64(u3), s64(u7)));
			r[7] = s16(vtrn2q_s64(s64(u3), s64(u7)));
		}

		// Four lanes of a pass.
		template <bool Row>
		__fi void PassHalf(const int16x4_t x[8], int32x4_t out[8])
		{
			const int32x4_t d0 = vaddq_s32(vshll_n_s16(x[0], 11), vdupq_n_s32(Row ? 128 : 65536));
			const int32x4_t d2 = vshll_n_s16(x[2], 11);
			const int32x4_t e0 = vaddq_s32(d0, d2), e1 = vsubq_s32(d0, d2);
			const int32x4_t tmp0 = Mul(vaddl_s16(x[3], x[1]), W6);
			const int32x4_t e2 = vmlal_n_s16(tmp0, x[1], W2 - W6);
			const int32x4_t e3 = vmlsl_n_s16(tmp0, x[3], W2 + W6);
			const int32x4_t a0 = vaddq_s32(e0, e2), a1 = vaddq_s32(e1, e3), a2 = vsubq_s32(e1, e3), a3 = vsubq_s32(e0, e2);

			const int32x4_t tmp1 = Mul(vaddl_s16(x[7], x[4]), W7);
			const int32x4_t t0 = vmlal_n_s16(tmp1, x[4], W1 - W7);
			const int32x4_t t1 = vmlsl_n_s16(tmp1, x[7], W1 + W7);
			const int32x4_t tmp2 = Mul(vaddl_s16(x[5], x[6]), W3);
			const int32x4_t t2 = vmlsl_n_s16(tmp2, x[6], W3 - W5);
			const int32x4_t t3 = vmlsl_n_s16(tmp2, x[5], W5 + W3);
			const int32x4_t b0 = vaddq_s32(t0, t2), b3 = vaddq_s32(t1, t3);
			int32x4_t b1, b2;
			if constexpr (Row)
			{
				const int32x4_t u0 = vsubq_s32(t0, t2), u1 = vsubq_s32(t1, t3);
				b1 = vshrq_n_s32(Mul(vaddq_s32(u0, u1), 181), 8);
				b2 = vshrq_n_s32(Mul(vsubq_s32(u0, u1), 181), 8);
			}
			else
			{
				const int32x4_t u0 = vshrq_n_s32(vsubq_s32(t0, t2), 8), u1 = vshrq_n_s32(vsubq_s32(t1, t3), 8);
				b1 = Mul(vaddq_s32(u0, u1), 181);
				b2 = Mul(vsubq_s32(u0, u1), 181);
			}
			out[0] = vaddq_s32(a0, b0);
			out[1] = vaddq_s32(a1, b1);
			out[2] = vaddq_s32(a2, b2);
			out[3] = vaddq_s32(a3, b3);
			out[4] = vsubq_s32(a3, b3);
			out[5] = vsubq_s32(a2, b2);
			out[6] = vsubq_s32(a1, b1);
			out[7] = vsubq_s32(a0, b0);
		}

		// Each set bit in rows marks a nonzero row.
		__fi void Idct(const s16* block, u32 rows, int16x8_t r[8])
		{
			for (int i = 0; i < 8; i++)
				r[i] = vld1q_s16(block + 8 * i);
			Transpose(r);

			int16x4_t half[8];
			int32x4_t out[2][8];
			if (rows & 0x0f)
			{
				for (int i = 0; i < 8; i++)
					half[i] = vget_low_s16(r[i]);
				PassHalf<true>(half, out[0]);
			}
			if (rows & 0xf0)
			{
				for (int i = 0; i < 8; i++)
					half[i] = vget_high_s16(r[i]);
				PassHalf<true>(half, out[1]);
			}
			for (int i = 0; i < 8; i++)
			{
				const int16x4_t lo = (rows & 0x0f) ? vshrn_n_s32(out[0][i], 8) : vdup_n_s16(0);
				const int16x4_t hi = (rows & 0xf0) ? vshrn_n_s32(out[1][i], 8) : vdup_n_s16(0);
				r[i] = vcombine_s16(lo, hi);
			}
			Transpose(r);

			for (int i = 0; i < 8; i++)
				half[i] = vget_low_s16(r[i]);
			PassHalf<false>(half, out[0]);
			for (int i = 0; i < 8; i++)
				half[i] = vget_high_s16(r[i]);
			PassHalf<false>(half, out[1]);
			// >> 17, then the lower half
			for (int i = 0; i < 8; i++)
				r[i] = vcombine_s16(vshrn_n_s32(vshrq_n_s32(out[0][i], 1), 16), vshrn_n_s32(vshrq_n_s32(out[1][i], 1), 16));
		}

		enum : u32
		{
			INTRA = 1,
			PATTERN = 2,
			BACKWARD = 4,
			FORWARD = 8,
			QUANT = 16,
		};

		// Reference pictures store macroblocks in column order.
		struct Source
		{
			const u8* data = nullptr;
			s32 height = 0;
		};

		struct Picture
		{
			Reader in;
			s32 mb_width, total;

			u32 type;
			bool frame_only;
			s32 bits[2][2]; // of a motion vector's residual, [direction][x, y]

			bool linear_scale, b15;
			u32 dc_shift, dc_start;
			const u8* scan;
			const u8* intra_matrix;
			const u8* other_matrix;

			Source ref[2]; // indexed by prediction direction

			int height;
			u8* out;
			// State within a slice
			s32 pmv[2][2][2]; // [vector][direction][x, y]
			u32 select[2][2]; // [vector][direction]
			s32 dc[3];
			u32 modes, motion;
			u32 quantiser;
			bool dc_reset;

			bool failed;

			alignas(16) s16 block[64];
		};

		__fi s32 Saturate(s32 v) { return static_cast<u32>(v + 2048) > 4095 ? (v >> 31) ^ 2047 : v; }

		// Decode from coefficient i into p.block and return the mask of rows used.
		template <bool Intra>
		u32 Coefficients(Picture& p, u32 i, s32 scale)
		{
			const u8* const scan = p.scan;
			const u8* const matrix = Intra ? p.intra_matrix : p.other_matrix;
			const std::array<u32, 256>& codes = (Intra && p.b15) ? kCodes.b15 : kCodes.b14;
			const bool b15 = Intra && p.b15;
			u32 rows = 0;
			Reader in = p.in;

			if constexpr (!Intra)
			{
				// The first code of a block is never its end, so 1s is short for 0/1.
				const u64 first = in.Peek64();
				if (first >> 63)
				{
					s32 v = (3 * scale * matrix[0]) >> 5;
					if (first >> 62 & 1)
						v = -v;
					p.block[scan[0]] = static_cast<s16>(Saturate(v));
					rows |= 1u << (scan[0] >> 3);
					in.Skip(2);
					i = 1;
				}
			}

			for (;; i++)
			{
				const u64 w = in.Peek64();
				u32 code = codes[w >> 56];
				if (code == 0) [[unlikely]]
				{
					code = LongCode(static_cast<u32>(w >> 48), b15);
					if (code == 0)
					{
						p.failed = true; // the IPU ends the block here without a word
						return rows;
					}
				}
				const u32 length = code & 0xff, run = code >> 8 & 0xff;
				if (run < 64) [[likely]]
				{
					i += run;
					if (i >= 64) [[unlikely]]
					{
						p.failed = true;
						return rows;
					}
					const s32 level = static_cast<s32>(code >> 16);
					s32 v = Intra ? (level * scale * matrix[i]) >> 4 : ((2 * level + 1) * scale * matrix[i]) >> 5;
					const s32 sign = -static_cast<s32>(w >> (63 - length) & 1);
					v = Saturate((v ^ sign) - sign);
					const u32 at = scan[i];
					p.block[at] = static_cast<s16>(v);
					rows |= 1u << (at >> 3);
					in.Skip(length + 1);
				}
				else if (run == 64)
				{
					in.Skip(length);
					break;
				}
				else
				{
					// An escape carries six bits of run followed by the level.
					i += static_cast<u32>(w >> (64 - length - 6)) & 63;
					if (i >= 64) [[unlikely]]
					{
						p.failed = true;
						return rows;
					}
					const u64 rest = w << (length + 6);
					const s32 level = static_cast<s32>(static_cast<s64>(rest) >> 52);
					const s32 v = Intra ? (level * scale * matrix[i]) >> 4 :
					                      ((2 * (level + (level >> 31)) + 1) * scale * matrix[i]) >> 5;
					const u32 at = scan[i];
					p.block[at] = static_cast<s16>(Saturate(v));
					rows |= 1u << (at >> 3);
					in.Skip(length + 6 + 12);
				}
			}
			p.in = in;
			return rows;
		}

		s32 DcDifference(Reader& in, bool luma)
		{
			const u32 code = in.Peek(10);
			const DCtab& t = luma ? (code >> 5 < 31 ? DCtable.lum0[code >> 5] : DCtable.lum1[(code >> 1) - 0x1f0]) :
			                        (code >> 5 < 31 ? DCtable.chrom0[code >> 5] : DCtable.chrom1[code - 0x3e0]);
			in.Skip(t.len);
			if (!t.size)
				return 0;
			s32 d = static_cast<s32>(in.Get(t.size));
			if (!(d & (1 << (t.size - 1))))
				d -= (1 << t.size) - 1;
			return d;
		}

		__fi void ClearBlock(Picture& p)
		{
			const int16x8_t zero = vdupq_n_s16(0);
			for (int i = 0; i < 64; i += 8)
				vst1q_s16(p.block + i, zero);
		}

		// Step is the distance in bytes between lines in a macroblock.
		void IntraBlock(Picture& p, int component, u8* to, u32 step, s32 scale)
		{
			p.dc[component] += DcDifference(p.in, component == 0);
			// the IPU keeps it, and what it makes of it, in 16 bits
			p.dc[component] = static_cast<s16>(p.dc[component]);
			const s16 dc = static_cast<s16>(p.dc[component] << p.dc_shift);
			p.block[0] = dc;
			const u32 rows = Coefficients<true>(p, 1, scale);
			if (!rows)
			{
				p.block[0] = 0;
				const s32 v = static_cast<s16>((static_cast<s16>(static_cast<u16>(dc << 3)) * 2048 + 65536) >> 17);
				const uint8x8_t all = vdup_n_u8(static_cast<u8>(std::clamp(v, 0, 255)));
				for (int i = 0; i < 8; i++, to += step)
					vst1_u8(to, all);
				return;
			}
			int16x8_t r[8];
			Idct(p.block, rows | 1, r);
			ClearBlock(p);
			for (int i = 0; i < 8; i++, to += step)
				vst1_u8(to, vqmovun_s16(r[i]));
		}

		void OtherBlock(Picture& p, u8* to, u32 step, s32 scale)
		{
			const u32 rows = Coefficients<false>(p, 0, scale);
			int16x8_t r[8];
			Idct(p.block, rows, r);
			ClearBlock(p);
			for (int i = 0; i < 8; i++, to += step)
				vst1_u8(to, vqmovun_s16(vaddq_s16(r[i], vreinterpretq_s16_u16(vmovl_u8(vld1_u8(to))))));
		}

		alignas(16) constexpr u8 kCount[16] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};

		// Each line contains 16 luma samples or eight chroma samples.
		template <int N>
		struct Lines
		{
			const u8* base;
			ptrdiff_t next; // the macroblock to the right
			s32 row; // line within the picture
			s32 step;
			uint8x16_t at, at1;
			bool aside, half;

			__fi const u8* Address() const { return base + (row >> (N == 16 ? 4 : 3)) * static_cast<s32>(kMbSize) + (row & (N - 1)) * N; }

			// Pixels, and with `half` the ones to their right.
			__fi void Load(uint8x16_t& a, uint8x16_t& b)
			{
				const u8* const q = Address();
				row += step;
				if constexpr (N == 16)
				{
					if (!aside)
					{
						a = vld1q_u8(q);
						return;
					}
					const uint8x16x2_t two = {vld1q_u8(q), vld1q_u8(q + next)};
					a = vqtbl2q_u8(two, at);
					if (half)
						b = vqtbl2q_u8(two, at1);
				}
				else
				{
					if (!aside)
					{
						a = vcombine_u8(vld1_u8(q), vdup_n_u8(0));
						return;
					}
					const uint8x16_t two = vcombine_u8(vld1_u8(q), vld1_u8(q + next));
					a = vqtbl1q_u8(two, at);
					if (half)
						b = vqtbl1q_u8(two, at1);
				}
			}
		};

		template <int N>
		__fi void Put(u8* to, uint8x16_t v, bool average)
		{
			if constexpr (N == 16)
				vst1q_u8(to, average ? vrhaddq_u8(v, vld1q_u8(to)) : v);
			else
				vst1_u8(to, average ? vrhadd_u8(vget_low_u8(v), vld1_u8(to)) : vget_low_u8(v));
		}

		template <int N>
		void PredictPlane(u8* to, u32 to_step, const u8* source, s32 height, u32 plane, s32 x, s32 y, s32 step, s32 lines, bool half_x,
			bool half_y, bool average)
		{
			constexpr s32 shift = N == 16 ? 4 : 3;
			Lines<N> l;
			l.base = source + static_cast<ptrdiff_t>(x >> shift) * height * static_cast<s32>(kMbSize) + plane;
			l.next = static_cast<ptrdiff_t>(height) * static_cast<s32>(kMbSize);
			l.row = y;
			l.step = step;
			l.at = vaddq_u8(vld1q_u8(kCount), vdupq_n_u8(static_cast<u8>(x & (N - 1))));
			l.at1 = vaddq_u8(l.at, vdupq_n_u8(1));
			l.half = half_x;
			l.aside = half_x || (x & (N - 1));

			uint8x16_t a = vdupq_n_u8(0), b = a;
			if (!half_x && !half_y)
			{
				for (s32 i = 0; i < lines; i++, to += to_step)
				{
					l.Load(a, b);
					Put<N>(to, a, average);
				}
			}
			else if (!half_y)
			{
				for (s32 i = 0; i < lines; i++, to += to_step)
				{
					l.Load(a, b);
					Put<N>(to, vrhaddq_u8(a, b), average);
				}
			}
			else if (!half_x)
			{
				l.Load(a, b);
				for (s32 i = 0; i < lines; i++, to += to_step)
				{
					uint8x16_t c = a;
					l.Load(c, b);
					Put<N>(to, vrhaddq_u8(a, c), average);
					a = c;
				}
			}
			else
			{
				l.Load(a, b);
				uint16x8_t lo = vaddl_u8(vget_low_u8(a), vget_low_u8(b)), hi = vaddl_high_u8(a, b);
				uint16x8_t round = vdupq_n_u16(2);
				const uint16x8_t round_next = vdupq_n_u16((N == 16 && average) ? 1 : 2);
				for (s32 i = 0; i < lines; i++, to += to_step, round = round_next)
				{
					l.Load(a, b);
					const uint16x8_t lo2 = vaddl_u8(vget_low_u8(a), vget_low_u8(b));
					uint8x16_t v;
					if constexpr (N == 16)
					{
						const uint16x8_t hi2 = vaddl_high_u8(a, b);
						v = vshrn_high_n_u16(vshrn_n_u16(vaddq_u16(vaddq_u16(lo, lo2), round), 2), vaddq_u16(vaddq_u16(hi, hi2), round), 2);
						hi = hi2;
					}
					else
					{
						v = vcombine_u8(vshrn_n_u16(vaddq_u16(vaddq_u16(lo, lo2), round), 2), vdup_n_u8(0));
					}
					Put<N>(to, v, average);
					lo = lo2;
				}
			}
		}

		// Field prediction reads and writes alternate lines starting at the requested field parity.
		void Predict(Picture& p, const Source& from, u8* to, s32 bx, s32 by, s32 mvx, s32 mvy, bool fields, s32 from_field, s32 to_field,
			s32 y0, s32 lines, bool average)
		{
			const s32 il = fields ? 1 : 0;
			const s32 x = (mvx >> 1) + bx;
			const s32 y = ((mvy >> 1) << il) + by + y0 + from_field;
			const s32 cx = mvx / 2, cy = mvy / 2;

			const s32 chroma_x = (cx >> 1) + bx / 2;
			const s32 chroma_y = ((cy >> 1) << il) + by / 2 + y0 / 2 + from_field;
			// A half-pixel prediction reads one extra column or line.
			if (!from.data || x < 0 || y < 0 || x + 16 + (mvx & 1) > p.mb_width * 16 ||
				y + ((lines - 1 + (mvy & 1)) << il) >= from.height * 16 ||
				chroma_x < 0 || chroma_y < 0 || chroma_x + 8 + (cx & 1) > p.mb_width * 8 ||
				chroma_y + ((lines / 2 - 1 + (cy & 1)) << il) >= from.height * 8)
			{
				p.failed = true;
				return;
			}
			const u8* source = from.data;
			PredictPlane<16>(to + (to_field + y0) * 16, 16u << il, source, from.height, 0, x, y, 1 << il, lines, mvx & 1, mvy & 1, average);
			u8* const to_chroma = to + 0x100 + (to_field + y0 / 2) * 8;
			PredictPlane<8>(to_chroma, 8u << il, source, from.height, 0x100, chroma_x, chroma_y, 1 << il, lines / 2, cx & 1, cy & 1, average);
			PredictPlane<8>(to_chroma + 0x40, 8u << il, source, from.height, 0x140, chroma_x, chroma_y, 1 << il, lines / 2, cx & 1, cy & 1,
				average);
		}

		void PredictMacroblock(Picture& p, u8* to, s32 mbx, s32 mby)
		{
			const s32 bx = mbx * 16, by = mby * 16;
			const auto& mv = p.pmv;
			bool average = false;
			for (int d = 0; d < 2; d++)
			{
				if (!(p.modes & (d ? BACKWARD : FORWARD)) && (d || p.type != P_TYPE))
					continue;
				if (p.motion == 2)
					Predict(p, p.ref[d], to, bx, by, mv[0][d][0], mv[0][d][1], false, 0, 0, 0, 16, average);
				else if (p.motion == 1)
				{
					for (int f = 0; f < 2; f++)
						Predict(p, p.ref[d], to, bx, by, mv[f][d][0], mv[f][d][1] >> 1, true, p.select[f][d], f, 0, 8, average);
				}
				else
					p.failed = true;
				average = true;
			}
			if (!average)
				p.failed = true;
		}
		void VectorComponent(Picture& p, s32& value, s32 bits)
		{
			s32 code = 0;
			const u32 w = p.in.Peek(10);
			if (w & 0x200)
			{
				p.in.Skip(1);
			}
			else
			{
				const MVtab& t = (w >= 0x40 || w >> 4 == 3) ? MV_4[w >> 6] : MV_10[w];
				if (!t.len)
				{
					p.failed = true;
					return;
				}
				p.in.Skip(t.len);
				code = t.delta + 1;
				if (p.in.Get(1))
					code = -code;
			}
			const s32 residual = (bits != 0 && code != 0) ? static_cast<s32>(p.in.Get(bits)) : 0;
			const s32 limit = 16 << bits;
			s32 v = value;
			if (code > 0)
			{
				v += ((code - 1) << bits) + residual + 1;
				if (v >= limit)
					v -= limit * 2;
			}
			else if (code < 0)
			{
				v -= ((-code - 1) << bits) + residual + 1;
				if (v < -limit)
					v += limit * 2;
			}
			value = v;
		}

		void Vectors(Picture& p, int d)
		{
			const bool fields = p.motion == 1;
			for (int i = 0; i < (fields ? 2 : 1); i++)
			{
				auto& mv = p.pmv[i][d];
				if (fields)
					p.select[i][d] = p.in.Get(1);
				VectorComponent(p, mv[0], p.bits[d][0]);
				if (fields)
					mv[1] >>= 1;
				VectorComponent(p, mv[1], p.bits[d][1]);
				if (fields)
					mv[1] *= 2;
			}
			if (!fields)
				std::memcpy(p.pmv[1][d], p.pmv[0][d], sizeof(p.pmv[0][d]));
		}

		void Residue(Picture& p, u8* to, bool field_dct)
		{
			const s32 scale = p.linear_scale ? static_cast<s32>(p.quantiser * 2) : non_linear_quantizer_scale[p.quantiser];
			const u32 second = field_dct ? 16 : 128;
			const u32 step = field_dct ? 32 : 16;
			if (p.modes & INTRA)
			{
				if (p.dc_reset)
					p.dc[0] = p.dc[1] = p.dc[2] = static_cast<s32>(p.dc_start);

				IntraBlock(p, 0, to, step, scale);
				IntraBlock(p, 0, to + 8, step, scale);
				IntraBlock(p, 0, to + second, step, scale);
				IntraBlock(p, 0, to + second + 8, step, scale);
				IntraBlock(p, 1, to + 0x100, 8, scale);
				IntraBlock(p, 2, to + 0x140, 8, scale);
			}
			else
			{
				if (p.dc_reset)
					p.dc[0] = p.dc[1] = p.dc[2] = static_cast<s32>(p.dc_start);
				const u32 code = p.in.Peek(9);
				const CBPtab& t = code >= 0x40 ? CBP_7[(code >> 2) - 16] : CBP_9[code];
				if (!t.len)
				{
					p.failed = true;
					return;
				}
				p.in.Skip(t.len);

				if (t.cbp & 0x20)
					OtherBlock(p, to, step, scale);
				if (t.cbp & 0x10)
					OtherBlock(p, to + 8, step, scale);
				if (t.cbp & 0x08)
					OtherBlock(p, to + second, step, scale);
				if (t.cbp & 0x04)
					OtherBlock(p, to + second + 8, step, scale);
				if (t.cbp & 0x02)
					OtherBlock(p, to + 0x100, 8, scale);
				if (t.cbp & 0x01)
					OtherBlock(p, to + 0x140, 8, scale);
			}
		}

		// Decode a coded or skipped macroblock.
		void Macroblock(Picture& p, u8* to, s32 mbx, s32 mby, bool skipped)
		{
			if (skipped)
			{
				if (p.type == I_TYPE)
				{
					p.failed = true;
					return;
				}
				p.dc_reset = true;
				if (p.type == P_TYPE)
					p.pmv[0][0][0] = p.pmv[0][0][1] = p.pmv[1][0][0] = p.pmv[1][0][1] = 0;

				p.motion = 2;
				p.modes &= ~static_cast<u32>(INTRA);
				PredictMacroblock(p, to, mbx, mby);
				return;
			}

			const u32 w = p.in.Peek(6);
			const MBtab* t;
			switch (p.type)
			{
				case I_TYPE:
					t = &MB_I[w >> 5];
					if (w < 16)
						p.failed = true;
					break;
				case P_TYPE:
					t = &MB_P[w >> 1];
					if (w < 1)
						p.failed = true;
					break;
				default:
					t = &MB_B[w];
					if (w < 1)
						p.failed = true;
					break;
			}
			if (p.failed)
				return;
			p.in.Skip(t->len);
			u32 modes = t->modes;
			p.modes = modes;

			p.motion = 2;
			if ((modes & (FORWARD | BACKWARD)) && !p.frame_only)
				p.motion = p.in.Get(2);
			if (!p.motion || p.motion > 2)
			{
				p.failed = true;
				return;
			}
			const bool field_dct = !p.frame_only && (modes & (INTRA | PATTERN)) && p.in.Get(1);
			if (modes & QUANT)
				p.quantiser = p.in.Get(5);
			if (modes & FORWARD)
				Vectors(p, 0);
			if (modes & BACKWARD)
				Vectors(p, 1);
			if (!(modes & INTRA))
			{
				if (p.type == P_TYPE && !(modes & FORWARD))
					p.pmv[0][0][0] = p.pmv[0][0][1] = p.pmv[1][0][0] = p.pmv[1][0][1] = 0;
				PredictMacroblock(p, to, mbx, mby);
			}
			if (modes & (INTRA | PATTERN))
				Residue(p, to, field_dct);
			p.dc_reset = !(modes & INTRA);
			if (modes & INTRA)
				std::memset(p.pmv, 0, sizeof(p.pmv));
		}

		// Accumulate escape codes and return zero if the increment is invalid.
		s32 Increment(Picture& p)
		{
			s32 n = 0;
			for (;;)
			{
				const u32 w = p.in.Peek(11);
				if (w >= 24)
				{
					const MBAtab& t = w >= 128 ? MBA.mba5[(w >> 6) - 2] : MBA.mba11[w - 24];
					p.in.Skip(t.len);
					return n + t.mba + 1;
				}
				if (w == 8)
				{
					p.in.Skip(11);
					n += 33;
				}
				else
					return 0;
			}
		}

		// After eight zero bits the IPU aligns to the next start code.
		bool NextCode(Picture& p)
		{
			if (p.in.Peek(8))
				return true;
			p.in.Align();
			while (p.in.pos < p.in.end)
			{
				const u32 w = p.in.Peek(24);
				if (w)
				{
					return w == 1;
				}
				p.in.Skip(8);
			}
			return false;
		}

		bool Decode(Picture& p)
		{
			int made = 0;
			for (;;)
			{
				// The slice's start code
				p.in.Align();
				while (p.in.pos + 32 <= p.in.end && p.in.Peek(24) != 1)
					p.in.Skip(8);
				if (p.in.pos + 32 > p.in.end)
					return false;
				p.in.Skip(24);
				const u32 row = p.in.Get(8);
				if (row < 1 || row > 0xaf)
					return false;
				p.quantiser = p.in.Get(5);
				if (p.in.Get(1))
				{
					p.in.Skip(8);
					while (p.in.Get(1))
					{
						p.in.Skip(8);
						if (p.in.pos >= p.in.end)
							return false;
					}
				}
				s32 count = Increment(p);
				if (!count)
					return false;
				s32 mb = static_cast<s32>(row - 1) * p.mb_width + count - 1;

				if (mb != made || mb >= p.total)
					return false;
				count = 1;
				p.dc_reset = true;
				std::memset(p.pmv, 0, sizeof(p.pmv));

				for (;;)
				{
					if (count == 0)
					{
						if (p.in.Peek(23) == 0)
							break;
						count = Increment(p);
						if (!count)
							return false;
					}
					const s32 mbx = mb % p.mb_width, mby = mb / p.mb_width;
					u8* const to = p.out + static_cast<size_t>(mbx * p.height + mby) * kMbSize;
					const bool skipped = count != 1;
					Macroblock(p, to, mbx, mby, skipped);
					if (p.failed || p.in.pos > p.in.end ||
						(!skipped && (p.modes & (INTRA | PATTERN)) && !NextCode(p)))
						return false;

					count--;
					mb++;
					made++;
					if (mb == p.total)
					{
						p.in.Align();
						while (p.in.pos + 32 < p.in.end && !p.in.Peek(8))
							p.in.Skip(8);
						return !count && p.in.pos + 32 == p.in.end && p.in.Peek(24) == 1;
					}
				}
			}
		}
	} // namespace

	bool DecodeSlices(const SliceFrame& frame, std::span<const u8> slices, std::span<u8> output)
	{
		if (!frame.rows || !frame.columns || frame.columns > 120 || frame.rows > 68 ||
			frame.type < I_TYPE || frame.type > B_TYPE || ipuRegs.ctrl.MP1 || ipuRegs.ctrl.IDP == 3 ||
			slices.size() < 9 || slices.size() > 1024 * 1024 || output.size() != frame.columns * frame.rows * kMbSize)
			return false;

		Picture p{};
		p.mb_width = frame.columns;
		p.height = frame.rows;
		p.total = frame.columns * frame.rows;
		p.type = frame.type;
		p.frame_only = frame.frame_only;
		p.linear_scale = !ipuRegs.ctrl.QST;
		p.b15 = ipuRegs.ctrl.IVF;
		p.dc_shift = 3 - ipuRegs.ctrl.IDP;
		p.dc_start = 128u << ipuRegs.ctrl.IDP;
		p.scan = ipuRegs.ctrl.AS ? mpeg2_scan.alt : mpeg2_scan.norm;
		p.intra_matrix = decoder.iq;
		p.other_matrix = decoder.niq;
		for (u32 d = 0; d < frame.type - 1; d++)
		{
			const auto source = d ? frame.backward : frame.forward;
			if (source.size() != output.size())
				return false;
			p.ref[d] = {source.data(), p.height};
			for (int j = 0; j < 2; j++)
			{
				const u32 code = frame.f_code[d * 2 + j];
				if (!code || code > 15)
					return false;
				p.bits[d][j] = code - 1;
			}
		}

		static std::vector<u8> pixels;
		pixels.resize(output.size());
		p.out = pixels.data();
		p.in = {slices.data(), 0, slices.size() * 8};
		if (!Decode(p))
			return false;
		std::memcpy(output.data(), pixels.data(), output.size());
		return true;
	}
} // namespace MovieHLE
#endif
