// SPDX-License-Identifier: GPL-3.0-or-later
// alpha_hvx.h -- the alpha pyramid (lsfg_pre's feature extractor, shaders 290-293) as a streaming row pipeline for
// the flow engine. No HTP or FastRPC types. Bit-exact with alpha_twin.py, which is bit-exact with the stock
// graph's emulation (C's exact requantisation).
//
// Per level: mip (U8, 1 channel, h0 x w0, any row stride, DDR or VTCM)
//   s2d     mip rows 2j, 2j+1 as one "space-to-depth" row: word x = (r[2x], r[2x+1], r'[2x], r'[2x+1])
//   alpha0  1 -> 4, stride 2 = a 2 x 2 conv on the s2d rows j - 1 (only its second mip row has weights) and j: 4 vrmpy
//           per output channel
//   alpha1  4 -> 4: C's fc::conv3x3_row<1, 4>, then DEALT (vdeal) into odd / even pixel planes
//   alpha2  4 -> 8, stride 2 = taps (odd plane at x - 1, even plane at x, odd plane at x) per input row: 9 vrmpy per
//           output channel
//   alpha3  8 -> 8: C's fc::conv3x3_row<2, 8>, then copied into pass0's padded planar layout (the engine's feature
//           image, white margin) and/or the service's two 4-channel halves (plain NHWC rows, U8 x 4)
// alpha0 and alpha2 run C's loop order (4 output channels x NB vectors = 16 accumulators per scalar weight).
// Intermediate rows live in 4-row rings in C's P4 layout (fc::plane_stride_u8; MARGIN zero bytes before pixel 0, zero
// past the width). A band of output rows [y0, y1) recomputes the few rows above it it needs (no state between bands).
#pragma once
#include <stdint.h>
#include <string.h>
#include "conv_hvx.h"
#include "pass0_hvx.h"

#ifndef PRE_M16
#define PRE_M16 0     // 1: 16-bit requantisation multiplier (one vmpye per 32 values; ConvParams.reserved = 1 blobs)
#endif
#ifndef PRE_OWN_CONV
#define PRE_OWN_CONV 0   // bit GI: the 3x3 convs with GI input groups through taps_row instead of C's conv3x3_row (measured
                         // no faster); PRE_M16 = 1 measured 35-50 % SLOWER on the device
#endif
#ifndef ALPHA_EXP
#define ALPHA_EXP 0   // timing experiments only (wrong output): bit s skips the arithmetic of stage s (1 a0, 2 a1, 4 a2, 8 a3)
#endif

struct AlphaLevel {
  int h0, w0;            // mip
  int h1, w1;            // alpha0 / alpha1 output
  int h2, w2;            // alpha2 / alpha3 output (the level's features)
  fc::ConvParams c[4];   // c[0]: alpha0 with its 4 space-to-depth taps in w[(o * 9 + t) * 4], t = 0..3 (alpha_pack.py)
};

static inline void alpha_level_sizes(AlphaLevel& L, int h0, int w0) {
  L.h0 = h0; L.w0 = w0;
  L.h1 = (h0 + 1) / 2; L.w1 = (w0 + 1) / 2;
  L.h2 = (L.h1 + 1) / 2; L.w2 = (L.w1 + 1) / 2;
}

// Scratch per band (bytes; 128-byte aligned; zeroed by alpha_band_init): rings of 4 rows for s2d and alpha0 (1 plane at
// w1), dealt alpha1 and alpha2 (2 planes at w2), alpha1's undealt row and the output row, a zero row.
#define ALPHA_RING 16      // rows per ring (s2d, alpha0, dealt alpha1); alpha2 uses ALPHA_RING / 2
#define ALPHA_BATCH 4      // feature rows per batch: each stage runs over the batch before the next (L0 1.00 vs 1.13 ms
                           // row by row with 4-row rings, 4 threads; costs ~250 KB of VTCM per band at L0)
static inline size_t alpha_scratch_bytes(int w1, int w2) {
  const size_t p1 = fc::plane_stride_u8(w1), p2 = fc::plane_stride_u8(w2);
  return 2 * ALPHA_RING * p1 + ALPHA_RING * 2 * p2 + (ALPHA_RING / 2) * 2 * p2 + p1 + 2 * p2 + 2 * (p1 > 2 * p2 ? p1 : 2 * p2) + 256;
}

struct AlphaBand {
  uint8_t *s2d[ALPHA_RING], *a0[ALPHA_RING], *a1[ALPHA_RING], *a2[ALPHA_RING / 2], *a1t, *out, *zero;   // pixel 0 of plane 0
  int have[4];   // highest row computed per ring: s2d, a0, a1, a2 (rows < 0 / >= h read the zero row)
};

static inline void alpha_band_init(AlphaBand& B, uint8_t* scratch, int w1, int w2, size_t bytes) {
  memset(scratch, 0, bytes);
  const size_t p1 = fc::plane_stride_u8(w1), p2 = fc::plane_stride_u8(w2);
  uint8_t* p = scratch;
  for (int i = 0; i < ALPHA_RING; i++) { B.s2d[i] = p + fc::MARGIN; p += p1; }
  for (int i = 0; i < ALPHA_RING; i++) { B.a0[i] = p + fc::MARGIN; p += p1; }
  for (int i = 0; i < ALPHA_RING; i++) { B.a1[i] = p + fc::MARGIN; p += 2 * p2; }
  for (int i = 0; i < ALPHA_RING / 2; i++) { B.a2[i] = p + fc::MARGIN; p += 2 * p2; }
  B.a1t = p + fc::MARGIN; p += p1;
  B.out = p + fc::MARGIN; p += 2 * p2;
  B.zero = p + fc::MARGIN;
  for (int s = 0; s < 4; s++) B.have[s] = -1000000;
}

#ifdef __hexagon__
namespace alpha_detail {
// requantise 4 output channels x NB vectors of 32 pixels and store them as one P4 plane: C's exact form (64-bit
// product, M < 2^31) or, M16, the 16-bit form (vmpye: (acc M) >> 16, M < 2^16; C's twin_conv.requant16)
template <int NB, bool M16 = false>
static inline void store_q4(HVX_Vector acc[4][NB], const fc::ConvParams& p, int q, uint8_t* out, int pso, int x0, int W) {
  HVX_Vector hi[4][NB];
#pragma clang loop unroll(full)
  for (int j = 0; j < 4; j++) {
    const HVX_Vector m = Q6_V_vsplat_R(p.M[4 * q + j]);
#pragma clang loop unroll(full)
    for (int k = 0; k < NB; k++) {
      HVX_Vector a = acc[j][k];
      if constexpr (M16) { hi[j][k] = Q6_Vw_vmpye_VwVuh(a, m); continue; }
      if (p.pre) a = Q6_Vw_vasl_VwR(a, p.pre);
      hi[j][k] = fc::mul_hi(a, m);
    }
  }
#pragma clang loop unroll(full)
  for (int k = 0; k < NB; k++) {
    const HVX_Vector X = Q6_Vh_vasr_VwVwR_rnd_sat(hi[2][k], hi[0][k], p.R);
    const HVX_Vector Y = Q6_Vh_vasr_VwVwR_rnd_sat(hi[3][k], hi[1][k], p.R);
    const HVX_Vector B = Q6_Vub_vasr_VhVhR_sat(Y, X, 0);
    const int xb = x0 + 32 * k;
    *(HVX_Vector*)(out + q * pso + 4 * xb) = fc::keep_first(B, 4 * (W - xb));
  }
}

// One output row of a conv given as NT taps, each a P4 source plane already offset by its pixel shift (src[t] + 4 x
// is the tap's word for output pixel x); tap t is kernel tap t / GI of input group t % GI: weight p.w[(o * 9 + t / GI)
// * 4 + t % GI]; CO = 4 or 8 output channels (P4 planes at pso).
template <int NT, int CO, int NB, int GI = 1, bool M16 = (PRE_M16 != 0)>
static inline void taps_row(const uint8_t* const src[NT], const fc::ConvParams& p, uint8_t* out, int pso, int W) {
  for (int x0 = 0; x0 < W; x0 += 32 * NB) {
#pragma clang loop unroll(full)
    for (int q = 0; q < CO / 4; q++) {
      HVX_Vector acc[4][NB];
#pragma clang loop unroll(full)
      for (int j = 0; j < 4; j++) {
        const HVX_Vector b = Q6_V_vsplat_R(p.bias[4 * q + j]);
#pragma clang loop unroll(full)
        for (int k = 0; k < NB; k++) acc[j][k] = b;
      }
#pragma clang loop unroll(full)
      for (int t = 0; t < NT; t++) {
        HVX_Vector X[NB];
#pragma clang loop unroll(full)
        for (int k = 0; k < NB; k++) X[k] = *(const HVX_UVector*)(src[t] + 4 * x0 + 128 * k);
#pragma clang loop unroll(full)
        for (int j = 0; j < 4; j++) {
          const int32_t w = p.w[((4 * q + j) * 9 + t / GI) * 4 + t % GI];
#pragma clang loop unroll(full)
          for (int k = 0; k < NB; k++) acc[j][k] = Q6_Vw_vrmpyacc_VwVubRb(acc[j][k], X[k], w);
        }
      }
      store_q4<NB, M16>(acc, p, q, out, pso, x0, W);
    }
  }
}

// A plain 3x3 conv row (P4 in, GI input groups at plane stride psi; rin[dy] = input row y - 1 + dy) through taps_row.
template <int GI, int CO, int NB>
static inline void conv3_row(const uint8_t* const rin[3], int psi, uint8_t* out, int pso, int W, const fc::ConvParams& p) {
  const uint8_t* src[9 * GI];
#pragma clang loop unroll(full)
  for (int t = 0; t < 9; t++)
#pragma clang loop unroll(full)
    for (int g = 0; g < GI; g++) src[t * GI + g] = rin[t / 3] + g * psi + 4 * (t % 3 - 1);
  taps_row<9 * GI, CO, NB, GI>(src, p, out, pso, W);
}
template <int GI, int CO>
static inline void conv3_any(const uint8_t* const rin[3], int psi, uint8_t* out, int pso, int W, const fc::ConvParams& p) {
  if constexpr (((PRE_OWN_CONV & GI) != 0) || PRE_M16 != 0) {   // compile-time: only one kernel is instantiated (code size)
    if (W > 192) conv3_row<GI, CO, 4>(rin, psi, out, pso, W, p);
    else conv3_row<GI, CO, 2>(rin, psi, out, pso, W, p);
  } else {
    if (W > 192) fc::conv3x3_row<GI, CO, false, false, 4>(rin, psi, out, pso, W, p);
    else fc::conv3x3_row<GI, CO, false, false, 2>(rin, psi, out, pso, W, p);
  }
}
}  // namespace alpha_detail

// The first n bytes at p as a vector, the rest 0 (== keep_first(*(UVector*)p, n)), WITHOUT reading past p[n - 1] when
// n < 128: the mips are the call's input buffer and a vector load past a row's end can leave the mapped region (the
// last mip's last row ended 2 bytes short of a page under the server's layout: the PD faulted.
static inline HVX_Vector load_first(const uint8_t* p, int n) {
  if (n >= 128) return *(const HVX_UVector*)p;
  if (n <= 0) return Q6_V_vzero();
  alignas(128) uint8_t t[128];
  *(HVX_Vector*)t = Q6_V_vzero();
  memcpy(t, p, (size_t)n);
  return *(const HVX_Vector*)t;
}

// The s2d row of mip rows a (2j) and b (2j + 1) (the zero row when outside): w1 words; mip bytes at x >= w0 read as 0.
// Reads no byte past a row's w0-th (the engine's input contract, thorflow_client.h).
static inline void s2d_row(const uint8_t* a, const uint8_t* b, int w0, uint8_t* out, int w1) {
  for (int x0 = 0; x0 < w1; x0 += 64) {
    const int n = w0 - 2 * x0;
    const HVX_VectorPair P = Q6_W_vshuff_VVR(load_first(b + 2 * x0, n), load_first(a + 2 * x0, n), -2);
    *(HVX_Vector*)(out + 4 * x0) = fc::keep_first(Q6_V_lo_W(P), 4 * (w1 - x0));
    *(HVX_Vector*)(out + 4 * x0 + 128) = fc::keep_first(Q6_V_hi_W(P), 4 * (w1 - x0 - 32));
  }
}

// a P4 row of w1 pixels (1 plane) dealt into two planes of w2 = ceil(w1 / 2) pixels: plane 0 the odd pixels (2x + 1),
// plane 1 the even ones (2x).
static inline void deal_row(const uint8_t* src, int w1, uint8_t* out, int pso, int w2) {
  for (int x = 0; x < w2; x += 32) {
    const HVX_VectorPair d = Q6_W_vdeal_VVR(*(const HVX_Vector*)(src + 8 * x + 128), *(const HVX_Vector*)(src + 8 * x), -4);
    *(HVX_Vector*)(out + 4 * x) = fc::keep_first(Q6_V_hi_W(d), 4 * (w2 - x));
    *(HVX_Vector*)(out + pso + 4 * x) = fc::keep_first(Q6_V_lo_W(d), 4 * (w2 - x));
  }
  (void)w1;
}

// ---- the band driver
struct AlphaIO {
  const uint8_t* mip; int mip_stride;       // mip rows (bytes)
  uint8_t* pad;                             // pass0's padded planar image of the level (VTCM) or null
  uint8_t* pad_ddr;                         // optional DDR mirror of pad (4 MB VTCM mode; null on 8 MB)
  uint8_t* half[2]; int half_stride;        // the service's 4-channel NHWC rows (feat<l>a, feat<l>b) or null
};

namespace alpha_detail {
template <int N>
static inline const uint8_t* ring(uint8_t* const (&r)[N], int row, int h, const uint8_t* zero) {
  return (row < 0 || row >= h) ? zero : r[row & (N - 1)];
}
static inline const uint8_t* mip_row(const AlphaLevel& L, const AlphaIO& io, int row, const uint8_t* zero) {
  return (row < 0 || row >= L.h0) ? zero : io.mip + (size_t)row * io.mip_stride;
}
// rows to compute so that rows up to p are present: from max(have + 1, lo) (lo: the oldest row still needed), >= 0
static inline int first_new(int have, int lo) {
  int i = have + 1 > lo ? have + 1 : lo;
  return i < 0 ? 0 : i;
}
// Each ensure_* makes rows [lo, p] of its stage present (rows computed earlier are kept), first making the rows of the
// stage before it present for the whole range, then running its own kernel over the range (one kernel at a time). With
// batches of ALPHA_BATCH feature rows the widest range is 2 ALPHA_BATCH + 7 rows: within the 16-row rings.
static inline void ensure_s2d(const AlphaLevel& L, const AlphaIO& io, AlphaBand& B, int lo, int p) {
  if (p >= L.h1) p = L.h1 - 1;
  for (int i = first_new(B.have[0], lo); i <= p; i++) {
    if (2 * i + 3 < L.h0) pass0_l2fetch(io.mip + (size_t)(2 * i + 2) * io.mip_stride, (uint32_t)io.mip_stride, (uint32_t)L.w0, 2);
    s2d_row(mip_row(L, io, 2 * i, B.zero), mip_row(L, io, 2 * i + 1, B.zero), L.w0, B.s2d[i & (ALPHA_RING - 1)], L.w1);
  }
  if (p > B.have[0]) B.have[0] = p;
}
static inline void ensure_a0(const AlphaLevel& L, const AlphaIO& io, AlphaBand& B, int lo, int p) {
  if (p >= L.h1) p = L.h1 - 1;
  const int i0 = first_new(B.have[1], lo);
  if (i0 > p) return;
  ensure_s2d(L, io, B, i0 - 1, p);
  if (!(ALPHA_EXP & 1))
    for (int i = i0; i <= p; i++) {
      const uint8_t* top = ring(B.s2d, i - 1, L.h1, B.zero);
      const uint8_t* bot = B.s2d[i & (ALPHA_RING - 1)];
      const uint8_t* src[4] = {top - 4, top, bot - 4, bot};
      if (fc::alpha0_row_asm(top, bot, L.c[0], B.a0[i & (ALPHA_RING - 1)], L.w1)) continue;
      if (L.w1 > 192) taps_row<4, 4, 4>(src, L.c[0], B.a0[i & (ALPHA_RING - 1)], 0, L.w1);
      else taps_row<4, 4, 2>(src, L.c[0], B.a0[i & (ALPHA_RING - 1)], 0, L.w1);
    }
  B.have[1] = p;
}
static inline void ensure_a1(const AlphaLevel& L, const AlphaIO& io, AlphaBand& B, int lo, int p) {
  if (p >= L.h1) p = L.h1 - 1;
  const int i0 = first_new(B.have[2], lo);
  if (i0 > p) return;
  ensure_a0(L, io, B, i0 - 1, p + 1);
  const int ps1 = fc::plane_stride_u8(L.w1), ps2 = fc::plane_stride_u8(L.w2);
  if (!(ALPHA_EXP & 2))
    for (int i = i0; i <= p; i++) {
      const uint8_t* r[3] = {ring(B.a0, i - 1, L.h1, B.zero), ring(B.a0, i, L.h1, B.zero), ring(B.a0, i + 1, L.h1, B.zero)};
      conv3_any<1, 4>(r, ps1, B.a1t, ps1, L.w1, L.c[1]);
      deal_row(B.a1t, L.w1, B.a1[i & (ALPHA_RING - 1)], ps2, L.w2);
    }
  B.have[2] = p;
}
static inline void ensure_a2(const AlphaLevel& L, const AlphaIO& io, AlphaBand& B, int lo, int p) {
  if (p >= L.h2) p = L.h2 - 1;
  const int i0 = first_new(B.have[3], lo);
  if (i0 > p) return;
  ensure_a1(L, io, B, 2 * i0 - 1, 2 * p + 1);
  const int ps2 = fc::plane_stride_u8(L.w2);
  if (!(ALPHA_EXP & 4))
    for (int i = i0; i <= p; i++) {
      const uint8_t* src[9];
      const uint8_t* rr[3];
      for (int dy = 0; dy < 3; dy++) {
        const uint8_t* r = ring(B.a1, 2 * i - 1 + dy, L.h1, B.zero);   // plane 0: odd pixels, plane 1: even
        src[3 * dy + 0] = r - 4; src[3 * dy + 1] = r + ps2; src[3 * dy + 2] = r;
        rr[dy] = r;
      }
      if (fc::alpha2_row_asm(rr, ps2, L.c[2], B.a2[i & (ALPHA_RING / 2 - 1)], ps2, L.w2)) continue;
      if (L.w2 > 192) taps_row<9, 8, 4>(src, L.c[2], B.a2[i & (ALPHA_RING / 2 - 1)], ps2, L.w2);
      else taps_row<9, 8, 2>(src, L.c[2], B.a2[i & (ALPHA_RING / 2 - 1)], ps2, L.w2);
    }
  B.have[3] = p;
}}  // namespace alpha_detail

// One padded row (PASS0_MARGIN white words, the w words at s, as many white ones) into VTCM, inside its own bytes. Whole
// vectors where the row has 32 pixels: a scalar store to VTCM is uncached and stalls its thread for tens of cycles.
static inline void pad_row(uint32_t* d, const uint8_t* s, int w) {
  const int M = PASS0_MARGIN;
  if (w >= 32) {
    const HVX_Vector ones = Q6_V_vsplat_R(-1);
    *(HVX_UVector*)d = ones;                          // the margins first; the pixels overwrite what is theirs
    *(HVX_UVector*)(d + w + 2 * M - 32) = ones;
    for (int x = 0; x + 32 <= w; x += 32) *(HVX_UVector*)(d + M + x) = *(const HVX_Vector*)(s + 4 * x);
    if (w & 31) *(HVX_UVector*)(d + M + w - 32) = *(const HVX_UVector*)(s + 4 * (w - 32));
    return;
  }
  for (int i = 0; i < M; i++) d[i] = d[M + w + i] = 0xFFFFFFFFu;
  for (int x = 0; x < w; x++) d[M + x] = ((const uint32_t*)s)[x];
}

// Feature rows [y0, y1) of one level. Writes the padded planar image rows (and their white margins: pass0_pad_rows'
// layout; the band whose y0 is 0 / y1 is h2 also writes the top / bottom margin rows) and the two halves.
static inline void alpha_band(const AlphaLevel& L, const AlphaIO& io, AlphaBand& B, int y0, int y1) {
  using namespace alpha_detail;
  const int ps2 = fc::plane_stride_u8(L.w2), M = PASS0_MARGIN;
  const PadGeom G = pad_geom(L.w2, L.h2);
  if (io.pad) {
    if (y0 == 0) for (int r = 0; r < M; r++) for (int g = 0; g < 2; g++) memset(io.pad + g * G.plane + (size_t)r * G.rsw, 255, G.rsw);
    if (y1 == L.h2) for (int r = L.h2 + M; r < L.h2 + 2 * M; r++) for (int g = 0; g < 2; g++) memset(io.pad + g * G.plane + (size_t)r * G.rsw, 255, G.rsw);
  }
  if (io.pad_ddr) {
    if (y0 == 0) for (int r = 0; r < M; r++) for (int g = 0; g < 2; g++) memset(io.pad_ddr + g * G.plane + (size_t)r * G.rsw, 255, G.rsw);
    if (y1 == L.h2) for (int r = L.h2 + M; r < L.h2 + 2 * M; r++) for (int g = 0; g < 2; g++) memset(io.pad_ddr + g * G.plane + (size_t)r * G.rsw, 255, G.rsw);
  }
  for (int y = y0; y < y1; y++) {
    if (y == y0 || (y - y0) % ALPHA_BATCH == 0) {
      const int yb = y + ALPHA_BATCH < y1 ? y + ALPHA_BATCH : y1;
      ensure_a2(L, io, B, y - 1, yb);
    }
    const uint8_t* r[3] = {ring(B.a2, y - 1, L.h2, B.zero), ring(B.a2, y, L.h2, B.zero), ring(B.a2, y + 1, L.h2, B.zero)};
    if (!(ALPHA_EXP & 8)) {
      conv3_any<2, 8>(r, ps2, B.out, ps2, L.w2, L.c[3]);
    }
    for (int g = 0; g < 2; g++) {
      const uint8_t* s = B.out + g * ps2;
      if (io.pad) {
        pad_row((uint32_t*)(io.pad + g * G.plane + (size_t)(y + M) * G.rsw), s, L.w2);
      }
      if (io.pad_ddr) {
        pad_row((uint32_t*)(io.pad_ddr + g * G.plane + (size_t)(y + M) * G.rsw), s, L.w2);
      }
      if (io.half[g]) {
        uint8_t* d = io.half[g] + (size_t)y * io.half_stride;
        int x = 0;
        for (; x + 32 <= L.w2; x += 32) *(HVX_UVector*)(d + 4 * x) = *(const HVX_Vector*)(s + 4 * x);
        if (x < L.w2) memcpy(d + 4 * x, s + 4 * x, (size_t)(L.w2 - x) * 4);
      }
    }
  }
}
#endif
