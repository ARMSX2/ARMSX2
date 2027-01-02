// SPDX-License-Identifier: GPL-3.0-or-later
// beta_hvx.h -- beta (lsfg_pre's occlusion masks, shaders 298-302) as a streaming row pipeline for the flow engine
// . No HTP or FastRPC types. Bit-exact with beta_twin.py (beta(): beta0_int, then the stock-exact convs).
//
// Inputs: the level-0 features of frames n (cur), n-1, n-2 in pass0's padded planar layout (pass0_hvx.h PadGeom: what
// alpha_band writes; white margin), so cur's shifted neighbourhood (white outside) is a plain vector load.
//   beta0  per 32 pixels: 18 byte dot products (vrmpy: 4 channels each, 2 per correlation) S = X_v . C(p + s_k),
//          corr = clamp((((S m) >> 16) + C) >> sh, 0, 8192), packed two per word (vsat), 8 outputs by vdmpy (mix),
//          out = clamp((B + sum) >> ms, 0, 255) as 2 P4 planes
//   beta1..3  C's fc::conv3x3_row<2, 8> (stock-exact)
//   beta4  one 8 -> 1 accumulator a: logit code by C's exact requantisation, mask = a >= 0 ? SIG[code] : 0
//   masks  beta0 = the mask (U8 rows); beta1..5 = round half up of the 2^i block means (beta_pools, after all bands)
#pragma once
#include <stdint.h>
#include <string.h>
#include "conv_hvx.h"
#include "pass0_hvx.h"
#include "alpha_hvx.h"   // taps_row / conv3_any (the convs, exact or PRE_M16)

#ifndef BETA_EXP
#define BETA_EXP 0   // timing experiments only (wrong output): 1 skips beta0, 2 the three convs, 4 beta4, 8 beta0's mix, 16 beta0's correlations
#endif
#ifndef BETA0_NB
#define BETA0_NB 1    // 32-pixel groups per beta0 step (2 measured slower on the device: 1.41 vs 1.32 ms at 4 threads)
#endif

struct BetaParams {
  int32_t h, w;                 // level-0 feature size
  int32_t m[18], C[18];         // per correlation (t = 9 v + k; v 0: n-2, 1: n-1)
  int32_t sh, ms;               // correlation shift, mix shift
  int32_t B[8];                 // mix bias per output (rounding included)
  int32_t rt[8][9];             // vdmpy weight pairs: wq[o][k] | wq[o][9 + k] << 16
  fc::ConvParams conv[3];       // beta1..3
  fc::ConvParams logit;         // beta4: cin 8, cout 1 (w[0][tap][g], bias[0], M[0], R, pre, offset = the logit code of 0)
  uint8_t sig[256];             // the stock sigmoid of each logit code
};

#define BETA_RING 16   // rows per ring (stage-at-a-time batches of BETA_BATCH mask rows, as alpha)
#define BETA_BATCH 4
static inline size_t beta_scratch_bytes(int w) {
  const size_t p = fc::plane_stride_u8(w);
  return 4 * BETA_RING * 2 * p + 2 * p + 256;   // 4 rings (b0..b3) of BETA_RING rows x 2 planes, a zero row
}

struct BetaBand {
  uint8_t* r[4][BETA_RING];   // rings: [stage b0..b3][slot], pixel 0 of plane 0
  uint8_t* zero;
  int have[4];
};

static inline void beta_band_init(BetaBand& B, uint8_t* scratch, int w, size_t bytes) {
  memset(scratch, 0, bytes);
  const size_t p = fc::plane_stride_u8(w);
  uint8_t* q = scratch;
  for (int s = 0; s < 4; s++)
    for (int i = 0; i < BETA_RING; i++) { B.r[s][i] = q + fc::MARGIN; q += 2 * p; }
  B.zero = q + fc::MARGIN;
  for (int s = 0; s < 4; s++) B.have[s] = -1000000;
}

struct BetaIO {
  const uint8_t *cur, *n1, *n2;   // padded planar images (pass0_pad_bytes(w, h) each)
  uint8_t* mask; int mask_stride; // beta0 rows (U8), h x w
};

#ifdef __hexagon__
namespace beta_detail {
static inline HVX_Vector vs(int v) { return Q6_V_vsplat_R(v); }

// beta0: output row y (2 P4 planes, plane stride pso), NB groups of 32 pixels per step (8 x NB accumulators)
template <int NB>
static inline void beta0_row(const BetaParams& P, const BetaIO& io, int y, uint8_t* out, int pso) {
  const int W = P.w, M = PASS0_MARGIN;
  const PadGeom G = pad_geom(P.w, P.h);
  const int RS = G.rsw;
  const HVX_Vector zero = Q6_V_vzero(), one = Q6_Vh_vsplat_R(8192);
  for (int x0 = 0; x0 < W; x0 += 32 * NB) {
    HVX_Vector X[NB][2][2];
#pragma clang loop unroll(full)
    for (int n = 0; n < NB; n++) {
      const size_t o = (size_t)(y + M) * RS + (size_t)(x0 + 32 * n + M) * 4;
      X[n][0][0] = *(const HVX_UVector*)(io.n2 + o); X[n][0][1] = *(const HVX_UVector*)(io.n2 + G.plane + o);
      X[n][1][0] = *(const HVX_UVector*)(io.n1 + o); X[n][1][1] = *(const HVX_UVector*)(io.n1 + G.plane + o);
    }
    HVX_Vector acc[8][NB];
#pragma clang loop unroll(full)
    for (int c = 0; c < 8; c++)
#pragma clang loop unroll(full)
      for (int n = 0; n < NB; n++) acc[c][n] = vs(P.B[c]);
#pragma clang loop unroll(full)
    for (int k = 0; k < 9; k++) {
      HVX_Vector pk[NB];
#pragma clang loop unroll(full)
      for (int n = 0; n < NB; n++) {
        const size_t ok = (size_t)(y + k / 3 - 1 + M) * RS + (size_t)(x0 + 32 * n + k % 3 - 1 + M) * 4;
        const HVX_Vector C0 = *(const HVX_UVector*)(io.cur + ok), C1 = *(const HVX_UVector*)(io.cur + G.plane + ok);
        HVX_Vector corr[2];
        if (BETA_EXP & 16) { pk[n] = Q6_V_vxor_VV(C0, C1); continue; }
#pragma clang loop unroll(full)
        for (int v = 0; v < 2; v++) {
          const HVX_Vector S = Q6_Vuw_vrmpyacc_VuwVubVub(Q6_Vuw_vrmpy_VubVub(X[n][v][0], C0), X[n][v][1], C1);
          corr[v] = Q6_Vw_vasr_VwR(Q6_Vw_vadd_VwVw(Q6_Vw_vmpye_VwVuh(S, vs(P.m[9 * v + k])), vs(P.C[9 * v + k])), P.sh);
        }
        pk[n] = Q6_Vh_vmin_VhVh(Q6_Vh_vmax_VhVh(Q6_Vh_vsat_VwVw(corr[1], corr[0]), zero), one);
      }
      if (BETA_EXP & 8) { for (int n = 0; n < NB; n++) acc[k & 7][n] = Q6_Vw_vadd_VwVw(acc[k & 7][n], pk[n]); continue; }
#pragma clang loop unroll(full)
      for (int c = 0; c < 8; c++)
#pragma clang loop unroll(full)
        for (int n = 0; n < NB; n++) acc[c][n] = Q6_Vw_vdmpyacc_VwVhRh_sat(acc[c][n], pk[n], P.rt[c][k]);
    }
#pragma clang loop unroll(full)
    for (int n = 0; n < NB; n++) {
      const int xb = x0 + 32 * n;
#pragma clang loop unroll(full)
      for (int q = 0; q < 2; q++) {
        HVX_Vector v = zero;
#pragma clang loop unroll(full)
        for (int j = 0; j < 4; j++)
          v = Q6_V_vor_VV(v, Q6_Vw_vasl_VwR(Q6_Vw_vmin_VwVw(Q6_Vw_vmax_VwVw(Q6_Vw_vasr_VwR(acc[4 * q + j][n], P.ms), zero), vs(255)), 8 * j));
        *(HVX_Vector*)(out + q * pso + 4 * xb) = fc::keep_first(v, 4 * (W - xb));
      }
    }
  }
}
// beta4: the mask row (U8, w pixels, 128-byte aligned, writes whole 128-byte blocks) from beta3 rows y-1..y+1 (P4, 2
// planes). gd: 8 vectors of VTCM gather targets (two blocks in flight: a block's table lookups are read back only after
// the next block's accumulators are done); sig: the 257-word table in VTCM (sig[256] = 0 for dropped pixels).
static inline void beta4_row(const BetaParams& P, const uint8_t* const rin[3], int psi, uint8_t* mask, HVX_Vector* gd, const uint8_t* sig) {
  const fc::ConvParams& p = P.logit;
  const int W = P.w;
  const HVX_Vector m = vs(p.M[0]), zero = Q6_V_vzero();
  int prev = -1;
  for (int x0 = 0; x0 < W; x0 += 128) {
    HVX_Vector* g = gd + 4 * ((x0 >> 7) & 1);
    // the block's four vectors as four independent accumulators, each weight read once,
    // taps resolved at compile time (was: one accumulator through 18 dependent vrmpy, per vector). Exact: integer sums.
    HVX_Vector acc[4];
#pragma clang loop unroll(full)
    for (int k = 0; k < 4; k++) acc[k] = vs(p.bias[0]);
#pragma clang loop unroll(full)
    for (int t = 0; t < 9; t++)
#pragma clang loop unroll(full)
      for (int q = 0; q < 2; q++) {
        const int32_t w = p.w[t * 4 + q];
        const uint8_t* src = rin[t / 3] + q * psi + 4 * (x0 + t % 3 - 1);
#pragma clang loop unroll(full)
        for (int k = 0; k < 4; k++) acc[k] = Q6_Vw_vrmpyacc_VwVubRb(acc[k], *(const HVX_UVector*)(src + 128 * k), w);
      }
#pragma clang loop unroll(full)
    for (int k = 0; k < 4; k++) {
      const HVX_Vector a = acc[k];
      HVX_Vector s = a;
      if (p.pre) s = Q6_Vw_vasl_VwR(s, p.pre);
      HVX_Vector hi = fc::mul_hi(s, m);
      // round, saturate to 16 bits (as C's vasr:rnd:sat), add the code of 0, clamp to 0..255
      hi = Q6_Vw_vasr_VwR(Q6_Vw_vadd_VwVw(hi, vs(1 << (p.R - 1))), p.R);
      hi = Q6_Vw_vmin_VwVw(Q6_Vw_vmax_VwVw(hi, vs(-32768)), vs(32767));
      HVX_Vector code = Q6_Vw_vmin_VwVw(Q6_Vw_vmax_VwVw(Q6_Vw_vadd_VwVw(hi, vs(p.offset)), zero), vs(255));
      code = Q6_V_vmux_QVV(Q6_Q_vcmp_gt_VwVw(zero, a), vs(256), code);   // dropped (a < 0): the table's zero
      Q6_vgather_ARMVw(g + k, (uint32_t)(uintptr_t)sig, 257 * 4 - 1, Q6_Vw_vasl_VwR(code, 2));
    }
    if (prev >= 0) {
      const HVX_Vector* q = gd + 4 * ((prev >> 7) & 1);
      *(HVX_Vector*)(mask + prev) = Q6_Vb_vpacke_VhVh(Q6_Vh_vpacke_VwVw(q[3], q[2]), Q6_Vh_vpacke_VwVw(q[1], q[0]));
    }
    prev = x0;
  }
  if (prev >= 0) {
    const HVX_Vector* q = gd + 4 * ((prev >> 7) & 1);
    *(HVX_Vector*)(mask + prev) = Q6_Vb_vpacke_VhVh(Q6_Vh_vpacke_VwVw(q[3], q[2]), Q6_Vh_vpacke_VwVw(q[1], q[0]));
  }
}
static inline const uint8_t* ring(const BetaBand& B, int s, int row, int h) { return (row < 0 || row >= h) ? B.zero : B.r[s][row & (BETA_RING - 1)]; }

// rows [lo, p] of stage s present: the stage before made present for the whole range first, then this stage's kernel
static inline void ensure(const BetaParams& P, const BetaIO& io, BetaBand& B, int s, int lo, int p) {
  if (p >= P.h) p = P.h - 1;
  int i0 = B.have[s] + 1 > lo ? B.have[s] + 1 : lo;
  if (i0 < 0) i0 = 0;
  if (i0 > p) return;
  const int ps = fc::plane_stride_u8(P.w);
  if (s == 0) {
    if (!(BETA_EXP & 1))
      for (int i = i0; i <= p; i++) beta0_row<BETA0_NB>(P, io, i, B.r[0][i & (BETA_RING - 1)], ps);
  } else {
    ensure(P, io, B, s - 1, i0 - 1, p + 1);
    if (!(BETA_EXP & 2))
      for (int i = i0; i <= p; i++) {
        const uint8_t* r[3] = {ring(B, s - 1, i - 1, P.h), ring(B, s - 1, i, P.h), ring(B, s - 1, i + 1, P.h)};
        alpha_detail::conv3_any<2, 8>(r, ps, B.r[s][i & (BETA_RING - 1)], ps, P.w, P.conv[s - 1]);
      }
  }
  B.have[s] = p;
}}  // namespace beta_detail

// Mask rows [y0, y1). vt: per-band VTCM scratch of beta_vtcm_bytes() (gather targets and the sigmoid table; filled
// here). The mask rows (io.mask, io.mask_stride) must be 128-byte aligned with a stride that is a multiple of 128.
static inline size_t beta_vtcm_bytes() { return 8 * 128 + 1152; }
static inline void beta_band(const BetaParams& P, const BetaIO& io, BetaBand& B, int y0, int y1, uint8_t* vt) {
  using namespace beta_detail;
  const int ps = fc::plane_stride_u8(P.w);
  HVX_Vector* gd = (HVX_Vector*)vt;
  uint32_t* sig = (uint32_t*)(vt + 8 * 128);
  for (int i = 0; i < 256; i++) sig[i] = P.sig[i];
  sig[256] = 0;
  for (int y = y0; y < y1; y++) {
    if ((y - y0) % BETA_BATCH == 0) ensure(P, io, B, 3, y - 1, (y + BETA_BATCH < y1 ? y + BETA_BATCH : y1));
    const uint8_t* r[3] = {ring(B, 3, y - 1, P.h), ring(B, 3, y, P.h), ring(B, 3, y + 1, P.h)};
    if (!(BETA_EXP & 4)) beta4_row(P, r, ps, io.mask + (size_t)y * io.mask_stride, gd, (const uint8_t*)sig);
  }
}
#endif

// beta1 rows [y0, y1) from the mask (h x w, 128-aligned rows of stride ms, a multiple of 128): (s + 2) >> 2 of the 2x2
// sums s, which are also kept (u16, rows of stride s1s halfwords, a multiple of 64) for beta_pools_rest. out1 rows of
// stride o1s (a multiple of 128 bytes), 128-aligned.
#ifdef __hexagon__
static inline void beta_pool1_rows(const uint8_t* mask, int w, int ms, uint8_t* out1, int o1s, uint16_t* s1, int s1s, int y0, int y1) {
  const HVX_Vector two = Q6_Vh_vsplat_R(2);
  const int w1 = w / 2;
  for (int y = y0; y < y1; y++) {
    const uint8_t* a = mask + (size_t)(2 * y) * ms;
    for (int x = 0; x < w1; x += 128) {   // 256 mask bytes -> 128 outputs
      HVX_Vector s[2];
      for (int k = 0; k < 2; k++) {
        const HVX_Vector top = *(const HVX_Vector*)(a + 2 * x + 128 * k), bot = *(const HVX_Vector*)(a + ms + 2 * x + 128 * k);
        s[k] = Q6_Vh_vadd_VhVh(Q6_Vh_vdmpy_VubRb(top, 0x01010101), Q6_Vh_vdmpy_VubRb(bot, 0x01010101));
        *(HVX_Vector*)(s1 + (size_t)y * s1s + x + 64 * k) = s[k];
      }
      const HVX_Vector t0 = Q6_Vh_vasr_VhR(Q6_Vh_vadd_VhVh(s[0], two), 2), t1 = Q6_Vh_vasr_VhR(Q6_Vh_vadd_VhVh(s[1], two), 2);
      *(HVX_Vector*)(out1 + (size_t)y * o1s + x) = Q6_Vb_vpacke_VhVh(t1, t0);
    }
  }
}
#endif

// beta2..beta5 from beta1's 2x2 sums: beta_i is (h >> i) x (w >> i), round half up of the 2^i x 2^i block mean (the
// stock PoolAvg: floor sizes; the block sums built level by level, exact); out[i - 2] rows of stride (w >> i).
// s1: rows of stride s1s halfwords (a multiple of 64), 128-aligned. tmp: 128-aligned scratch of beta_pools_tmp(h, w)
// bytes. Vector work for beta2 and beta3 (sums fit 16 bits), scalar for the tiny beta4 / beta5.
static inline size_t beta_pools_tmp(int h, int w) {
  const size_t s2s = ((size_t)(w / 4) + 63) & ~(size_t)63, s3s = ((size_t)(w / 8) + 63) & ~(size_t)63;
  return 2 * ((size_t)(h / 4) * s2s + (size_t)(h / 8) * s3s) + 4 * (size_t)(h / 16 + 1) * (w / 16 + 1) + 1024;
}
#ifdef __hexagon__
static inline void pool_h16(const uint16_t* in, int is, int ih, int iw, uint16_t* sums, int ss, uint8_t* out, int ow_stride, int sh) {
  // sums[y][x] = in[2y][2x] + in[2y][2x+1] + in[2y+1][2x] + in[2y+1][2x+1] (fits int16); out = (sums + 2^(sh-1)) >> sh
  const int oh = ih / 2, ow = iw / 2;
  const HVX_Vector rnd = Q6_Vh_vsplat_R(1 << (sh - 1));
  alignas(128) uint8_t tmpb[128];
  for (int y = 0; y < oh; y++) {
    const uint16_t* a = in + (size_t)(2 * y) * is;
    for (int x = 0; x < ow; x += 64) {   // 128 input halfwords -> 64 sums
      HVX_Vector w[2];
      for (int k = 0; k < 2; k++) {
        const HVX_Vector t = *(const HVX_Vector*)(a + 2 * x + 64 * k), b = *(const HVX_Vector*)(a + is + 2 * x + 64 * k);
        w[k] = Q6_Vw_vadd_VwVw(Q6_Vw_vdmpy_VhRb(t, 0x01010101), Q6_Vw_vdmpy_VhRb(b, 0x01010101));
      }
      const HVX_Vector s = Q6_Vh_vpacke_VwVw(w[1], w[0]);
      *(HVX_Vector*)(sums + (size_t)y * ss + x) = s;
      *(HVX_Vector*)tmpb = Q6_Vb_vpacke_VhVh(Q6_V_vzero(), Q6_Vh_vasr_VhR(Q6_Vh_vadd_VhVh(s, rnd), sh));
      const int n = ow - x < 64 ? ow - x : 64;
      memcpy(out + (size_t)y * ow_stride + x, tmpb, n);
    }
  }
}
#endif
static inline void beta_pools_rest(const uint16_t* s1, int s1s, int h, int w, uint8_t* const out[4], uint8_t* tmp) {
  const int s2s = ((w / 4) + 63) & ~63, s3s = ((w / 8) + 63) & ~63;
  uint16_t* s2 = (uint16_t*)tmp;
  uint16_t* s3 = s2 + (size_t)(h / 4) * s2s;
  uint32_t* s4 = (uint32_t*)(((uintptr_t)(s3 + (size_t)(h / 8) * s3s) + 127) & ~(uintptr_t)127);
#ifdef __hexagon__
  pool_h16(s1, s1s, h / 2, w / 2, s2, s2s, out[0], w >> 2, 4);
  pool_h16(s2, s2s, h / 4, w / 4, s3, s3s, out[1], w >> 3, 6);
#else
  for (int i = 2; i <= 3; i++) {
    const uint16_t* in = i == 2 ? s1 : s2;
    const int is = i == 2 ? s1s : s2s, os = i == 2 ? s2s : s3s;
    uint16_t* sums = i == 2 ? s2 : s3;
    for (int y = 0; y < (h >> i); y++)
      for (int x = 0; x < (w >> i); x++) {
        const uint16_t* r = in + (size_t)(2 * y) * is + 2 * x;
        const uint32_t s = (uint32_t)r[0] + r[1] + r[is] + r[is + 1];
        sums[(size_t)y * os + x] = (uint16_t)s;
        out[i - 2][(size_t)y * (w >> i) + x] = (uint8_t)((s + (1u << (2 * i - 1))) >> (2 * i));
      }
  }
#endif
  const int w4 = w >> 4, w5 = w >> 5;
  for (int y = 0; y < (h >> 4); y++)
    for (int x = 0; x < w4; x++) {
      const uint16_t* r = s3 + (size_t)(2 * y) * s3s + 2 * x;
      const uint32_t s = (uint32_t)r[0] + r[1] + r[s3s] + r[s3s + 1];
      s4[(size_t)y * w4 + x] = s;
      out[2][(size_t)y * w4 + x] = (uint8_t)((s + 128) >> 8);
    }
  for (int y = 0; y < (h >> 5); y++)
    for (int x = 0; x < w5; x++) {
      const uint32_t* r = s4 + (size_t)(2 * y) * w4 + 2 * x;
      const uint32_t s = r[0] + r[1] + r[w4] + r[w4 + 1];
      out[3][(size_t)y * w5 + x] = (uint8_t)((s + 512) >> 10);
    }
}
