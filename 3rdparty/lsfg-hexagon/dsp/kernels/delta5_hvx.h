// delta5_hvx.h -- delta's pass 5 (shader 281, stage Db<L>.delta5) as a ROW FUNCTION vectorised ACROSS PIXELS.
// No HTP or FastRPC types. Bit-exact with delta5_twin.delta5_int (delta5_twin.py), where the
// arithmetic is specified; that twin passes E's rule against out_ideal on every golden delta5 stage.
//
// Per 32 output pixels (one 32-bit lane each):
//   four displacements: the coarse field (gamma's g<L+1>m or delta's d<L+1>o1) sampled bilinear-edge at p + k up(p)
//   (k = ks[v] / 2^15, the timestamp's: 0.5 at T = 1/2)
//   (up = the fine upsampled field, a row input): 4 word vgathers each from a padded planar copy (delta5_coarse_copy),
//   the lerp of x and y together in halfword x word multiplies, rounded to Q8 px
//   four warped feature images W12 (bilinear Q8 x Q8, white outside, x16 rounded): 8 word vgathers each, split into
//   bytes W12 >> 4 and W12 & 15 so that each 4-channel dot product is two vrmpy: S = 16 vrmpy(hi, F) + vrmpy(lo, F),
//   against the 3x3 neighbourhoods of cur / prev (plain vector loads), corr = clamp((((S m_k) >> 16) + C_k) >> 5, 0,
//   8192), packed two per word (vsat), then the
//   36 -> 4 mix acc_c = B_c + sum wq corr (vdmpy), out_c = clamp(acc_c >> 19, 0, 255).
// At the first delta level nothing is warped (coarse fields null): W12 = 16 x the features.
//
// prev/cur: pass0's padded planar layout (pass0_pad_rows / pass0_pad_copy). Coarse fields: delta5_coarse_copy's layout.
// Output: one word per pixel (4 channels U8, C's P4 single-plane layout), words from pixel W to the next multiple of 32
// written as zero.
#pragma once
#include <stdint.h>
#include <string.h>
#include "pass0_hvx.h"
#include "warp_asm.h"

#define DELTA5_GATHER_VECTORS 182   // VTCM per thread, in 128-byte vectors: gather targets, fractions and constant tables (Delta5Band)

struct Delta5Params {
  int W, H;               // level size
  int wc, hc;             // coarse field size (warped levels)
  int32_t rx, ry;         // round(wc * 65536 / W), round(hc * 65536 / H)
  int32_t m[9], C[9];     // per shift k (delta5_twin.int_params)
  int32_t B[4];           // per output channel
  int16_t wq[4][36];      // [c][v * 9 + k]
  // the generated frame's coarse-sampling coefficients of volumes 0..3, Q15 (timestep.py: half(1 - T)
  // for .xy, half(T) for .zw). All 16384 = T 1/2: the original code path (>> 1), compiled as before. Not in the parameter
  // file's TAG_D5 record (its payload is the 400 bytes above): set by the engine per call. (No default initialisers:
  // the struct stays trivial; whoever fills the rest sets ks too.)
  int32_t ks[4];
};
#define DELTA5_PARAMS_FILE_BYTES 400   // the TAG_D5 payload: Delta5Params up to ks

// A coarse field (U16 x 4 per texel: x, y of .xy then x, y of .zw) in VTCM as two planes (.xy words, .zw words), each
// (hc + 2) rows of (wc + 2) words: a one-texel border replicating the edge (the shader's clamp-to-edge sampler). The copy
// holds the codes less 32768 as signed halfwords (xor 0x8000): what the kernel's 16-bit multiplies want.
#define DELTA5_FLIP 0x80008000u
struct CoarseGeom {
  int wc, hc, rsw;        // rsw = (wc + 2) * 4 bytes
  uint32_t plane;         // multiple of 128
};
static inline CoarseGeom coarse_geom(int wc, int hc) {
  CoarseGeom g;
  g.wc = wc; g.hc = hc; g.rsw = (wc + 2) * 4;
  g.plane = (uint32_t)((((size_t)(hc + 2) * g.rsw) + 127) & ~(size_t)127);
  return g;
}
static inline size_t delta5_coarse_bytes(int wc, int hc) { return 2 * (size_t)coarse_geom(wc, hc).plane + 256; }
// rows r0..r1-1 of the padded coarse copy (0 .. hc + 1)
static inline void delta5_coarse_rows(uint8_t* dst, const uint16_t* src, int wc, int hc, int r0, int r1) {
  const CoarseGeom G = coarse_geom(wc, hc);
  for (int r = r0; r < r1; r++) {
    const int sy = r - 1 < 0 ? 0 : (r - 1 >= hc ? hc - 1 : r - 1);
    const uint8_t* s = (const uint8_t*)(src + (size_t)sy * wc * 4);
    uint8_t* d[2] = {dst + (size_t)r * G.rsw, dst + G.plane + (size_t)r * G.rsw};
    int x = 0;
#ifdef __hexagon__
    if (r >= 1 && r < hc) pass0_l2fetch(s + (size_t)wc * 8, (uint32_t)wc * 8, (uint32_t)wc * 8, 1);   // next source row
    for (;; x += 32) {   // the last chunk overlaps the previous one (same values) instead of a scalar tail
      if (x + 32 > wc) { if (wc < 32 || x >= wc) break; x = wc - 32; }
      const HVX_VectorPair p = Q6_W_vdeal_VVR(*(const HVX_UVector*)(s + (size_t)x * 8 + 128), *(const HVX_UVector*)(s + (size_t)x * 8), -4);
      const HVX_Vector flip = Q6_V_vsplat_R((int)DELTA5_FLIP);
      *(HVX_UVector*)(d[0] + (size_t)(x + 1) * 4) = Q6_V_vxor_VV(Q6_V_lo_W(p), flip);
      *(HVX_UVector*)(d[1] + (size_t)(x + 1) * 4) = Q6_V_vxor_VV(Q6_V_hi_W(p), flip);
      if (x + 32 >= wc) { x = wc; break; }
    }
#endif
    const uint32_t* s32 = (const uint32_t*)s;
    for (; x < wc; x++)
      for (int h = 0; h < 2; h++) ((uint32_t*)d[h])[x + 1] = s32[2 * x + h] ^ DELTA5_FLIP;
    for (int h = 0; h < 2; h++) {
      ((uint32_t*)d[h])[0] = s32[h] ^ DELTA5_FLIP;
      ((uint32_t*)d[h])[wc + 1] = s32[2 * (wc - 1) + h] ^ DELTA5_FLIP;
    }
  }
}
static inline void delta5_coarse_copy(uint8_t* dst, const uint16_t* src, int wc, int hc) { delta5_coarse_rows(dst, src, wc, hc, 0, hc + 2); }

// The same rows r0..r1-1 straight from a PLANAR source (no flat copy in between): 4 U16 channel planes per row (x, y of
// .xy, x, y of .zw), channel c of row y at planes + y * row_bytes + c * plane_bytes, each readable for wc rounded up to 64
// texels. Stores stay inside rows r0..r1-1 (row bands may run on several threads). Equal to delta5_coarse_rows on the
// flattened image.
static inline void delta5_coarse_rows_planar(uint8_t* dst, const uint8_t* planes, int row_bytes, int plane_bytes, int wc, int hc,
                                             int r0, int r1) {
  const CoarseGeom G = coarse_geom(wc, hc);
  for (int r = r0; r < r1; r++) {
    const int sy = r - 1 < 0 ? 0 : (r - 1 >= hc ? hc - 1 : r - 1);
    const uint16_t* c[4];
    for (int k = 0; k < 4; k++) c[k] = (const uint16_t*)(planes + (size_t)sy * row_bytes + (size_t)k * plane_bytes);
    uint8_t* d[2] = {dst + (size_t)r * G.rsw, dst + G.plane + (size_t)r * G.rsw};
    int x = 0;
#ifdef __hexagon__
    for (;; x += 64) {   // the last chunk overlaps the previous one (same values); a row under 64 texels is one masked store
      if (x + 64 > wc && wc >= 64) x = wc - 64;
      const int n = wc - x;
      for (int h = 0; h < 2; h++) {
        const HVX_VectorPair p = Q6_W_vshuff_VVR(*(const HVX_UVector*)(c[2 * h + 1] + x), *(const HVX_UVector*)(c[2 * h] + x), -2);
        HVX_UVector* o = (HVX_UVector*)(d[h] + (size_t)(x + 1) * 4);
        const HVX_Vector flip = Q6_V_vsplat_R((int)DELTA5_FLIP);
        const HVX_Vector a = Q6_V_vxor_VV(Q6_V_lo_W(p), flip), b = Q6_V_vxor_VV(Q6_V_hi_W(p), flip);
        if (n >= 64) {
          o[0] = a;
          o[1] = b;
        } else {
          hvx_store_first(o, a, n < 32 ? 4 * n : 128);
          if (n > 32) hvx_store_first(o + 1, b, 4 * (n - 32));
        }
      }
      if (x + 64 >= wc) { x = wc; break; }
    }
#endif
    for (; x < wc; x++)
      for (int h = 0; h < 2; h++) ((uint32_t*)d[h])[x + 1] = ((uint32_t)c[2 * h][x] | (uint32_t)c[2 * h + 1][x] << 16) ^ DELTA5_FLIP;
    for (int h = 0; h < 2; h++) {
      ((uint32_t*)d[h])[0] = ((uint32_t)c[2 * h][0] | (uint32_t)c[2 * h + 1][0] << 16) ^ DELTA5_FLIP;
      ((uint32_t*)d[h])[wc + 1] = ((uint32_t)c[2 * h][wc - 1] | (uint32_t)c[2 * h + 1][wc - 1] << 16) ^ DELTA5_FLIP;
    }
  }
}

#ifdef __hexagon__
// One row band's constants and per-thread scratch. delta5_band() fills it (about 60 vector stores into VTCM and 72 words:
// call it once a band, not once a row); delta5_row() then computes one row. vt: DELTA5_GATHER_VECTORS x 128 bytes of VTCM
// per thread, 128-byte aligned.
struct Delta5Band {
  const Delta5Params* P;
  PadGeom G;
  CoarseGeom CG;
  bool warped, ts;             // ts: a timestamp other than 1/2
  bool spread;                 // how the gathers are issued (gen_warp_asm.py): spread through the arithmetic (the default), or direct
  const uint8_t* img[2];       // prev, cur
  HVX_Vector* vt;              // [0, 32) coarse samples and [32, 96) footprints of two chunks, [96, 112) fractions, then offsets and tables
  uint32_t gb[10];             // gather bases: the coarse field planes of volumes 0..3, prev's and cur's two planes; the two region sizes
  int32_t ks[4];
  alignas(8) int32_t rt[72];   // vdmpy weight pairs (volume j, volume j + 2) of output c: [(9 j + k) 4 + c], read 8 bytes at a time
};
enum { D5_FRAC = 96, D5_OFF = 112, D5_TAB1 = 144, D5_TAB3 = 157 };   // vt: fractions, gather offsets (16 + 16), the tables of stages 1 and 2 (13), of 3 (25)
static_assert(D5_TAB3 + 25 == DELTA5_GATHER_VECTORS, "delta5's VTCM layout");

static inline void delta5_band(Delta5Band& B, const Delta5Params& P, const uint8_t* prev, const uint8_t* cur, const uint8_t* gm, const uint8_t* do1,
                               HVX_Vector* vt) {
  const int M = PASS0_MARGIN;
  B.P = &P;
  B.G = pad_geom(P.W, P.H);
  B.warped = gm != nullptr;
  B.CG = coarse_geom(B.warped ? P.wc : 1, B.warped ? P.hc : 1);
  B.ts = !(P.ks[0] == 16384 && P.ks[1] == 16384 && P.ks[2] == 16384 && P.ks[3] == 16384);
  B.img[0] = prev; B.img[1] = cur;
  B.vt = vt;
  B.spread = true;             // measured on the test device, x4 at a 1080p flow, NOM: 26.95 ms a game frame, direct 28.07; 960x540: 9.36, 9.52
  for (int v = 0; v < 4; v++) {
    B.gb[v] = (uint32_t)(uintptr_t)(v < 2 ? gm : do1) + (v & 1) * B.CG.plane;
    B.gb[4 + v] = (uint32_t)(uintptr_t)(v < 2 ? prev : cur) + (v & 1) * B.G.plane;
    B.ks[v] = (P.ks[v] & 0xFFFF) * 0x10001;
  }
  B.gb[8] = B.G.plane - 1; B.gb[9] = B.CG.plane - 1;
  for (int j = 0; j < 2; j++)
    for (int k = 0; k < 9; k++)
      for (int c = 0; c < 4; c++)
        B.rt[(9 * j + k) * 4 + c] = (int32_t)(((uint32_t)(uint16_t)P.wq[c][j * 9 + k]) | ((uint32_t)(uint16_t)P.wq[c][(j + 2) * 9 + k] << 16));
  auto vs = [](int v) { return Q6_V_vsplat_R(v); };
  alignas(128) int32_t r[32];
  HVX_Vector* t = vt + D5_TAB1;
  t[0] = vs((int)DELTA5_FLIP); t[1] = vs(0x00FF00FF);
  t[2] = vs((P.rx & 0xFFFF) | (P.ry << 16)); t[3] = vs(P.wc | (P.hc << 16));
  t[4] = vs(4); t[5] = vs(B.CG.rsw);
  for (int i = 0; i < 32; i++) r[i] = (int32_t)((uint32_t)i * 256u * (uint32_t)P.rx);
  t[6] = *(const HVX_Vector*)r;
  t[7] = Q6_Vh_vsplat_R(256); t[8] = vs(~3);
  for (int i = 0; i < 32; i++) r[i] = i;
  t[9] = *(const HVX_Vector*)r;
  t[10] = vs((M - 2) * 0x10001); t[11] = vs((P.W + M) | ((P.H + M) << 16)); t[12] = vs(B.G.rsw);
  t = vt + D5_TAB3;
  for (int k = 0; k < 9; k++) { t[k] = vs(P.m[k]); t[9 + k] = vs(P.C[k] * 16); }
  t[18] = vs(0x08080808); t[19] = vs((int)0xF0F0F0F0u); t[20] = Q6_Vh_vsplat_R(8192);
  for (int c = 0; c < 4; c++) t[21 + c] = vs(P.B[c]);
}

// Row y into out (W words, then zeros to the next multiple of 32; 128-byte aligned). up[4]: row y of the fine fields
// (mxy_res, mzw_res, o1xy_gres, o1zw_gres: U16 x2 per pixel, readable to the next multiple of 32 pixels); ignored when
// unwarped. Three generated blocks a chunk (warp_asm.h), the two dependent gather rounds pipelined over the row: the coarse
// samples of chunk c + 2, the feature footprints of chunk c + 1 (from its coarse samples), then chunk c's arithmetic on gathers
// that finished meanwhile.
// The arithmetic is delta5_twin.delta5_int's, in other steps (each exact):
//  - positions in packed halfwords (x low, y high): d = (s K + 2^14) >> 15 of the signed code s; the coarse coordinate
//    ((256 p + 128 + d) r >> 16) + 128 with (256 p + 128) r as a constant less 2^24 times its whole texels, so the sum
//    stays in 32 bits and its high halfword is the result (fraction = the low byte);
//  - the displacement: L' = L & ~3 = 4 (L >> 2), 4 t = 256 L' + (R' - L') fx in 32 bits, m = round(4 t / 2^16) = (t + 8192) >> 14;
//  - W12: V = r0 (255 - w) + r1 w + r0 + 8 vertically, X = Vl + floor((Vr - Vl) fx / 256) (the high half of an unsigned
//    product, less 256 fx where Vr < Vl), W12 = X >> 4: its bytes are Wh = X >> 8 and Wl = X & 0xF0 (16 x the low 4 bits);
//  - S16 = 16 W12 . F = Wl . F + (Wh . F << 8), corr = (((S16 m) >> 16) + 16 C) >> 9 saturated to U16, min 8192;
//  - the output: the sums' high halfwords >> 3 with saturation = clamp(acc >> 19, 0, 255).
static inline void delta5_row(const Delta5Band& B, const uint16_t* const up[4], int y, uint8_t* out) {
  const Delta5Params& P = *B.P;
  const int W = P.W, M = PASS0_MARGIN, nc = (W + 31) >> 5, RS = B.G.rsw;
  HVX_Vector* const vt = B.vt;
  HVX_Vector* const fr = vt + D5_FRAC;
  HVX_Vector* const off = vt + D5_OFF;
  const int64_t by = (int64_t)(256 * y + 128) * P.ry;
  int64_t bx = (int64_t)128 * P.rx;
  for (int c = B.warped ? -2 : 0; c < nc; c++) {
    HVX_Vector* const gc = vt + 16 * (c & 1);               // where chunk c + 2's coarse samples and chunk c + 1's features go
    HVX_Vector* const gf = vt + 32 + 32 * ((c + 1) & 1);
    if (B.warped) {
      if (c + 2 < nc) {
        const int a = c + 2;
        const uint16_t* u[4] = {up[0] + (size_t)a * 64, up[1] + (size_t)a * 64, up[2] + (size_t)a * 64, up[3] + (size_t)a * 64};
        const int lo = (int)(bx & 0xFFFFFF) + (128 << 16), cy = (int)(by & 0xFFFFFF) + (128 << 16);
        const int bb = (int)((bx >> 24) & 0xFFFF) | (int)(by >> 24) << 16, cs4 = 4 | (B.CG.rsw << 16);
        HVX_Vector* const af = fr + 4 * (a & 1);
        if (!B.spread) {
          if (B.ts) warp::d5_coarse_ts_blk(vt + D5_TAB1, u, lo, cy, bb, cs4, af, gc, B.gb, B.ks);
          else warp::d5_coarse_blk(vt + D5_TAB1, u, lo, cy, bb, cs4, af, gc, B.gb);
        } else if (B.ts) {
          warp::d5_coarse_store_ts_blk(vt + D5_TAB1, u, lo, cy, bb, cs4, af, off, B.ks);
        } else {
          warp::d5_coarse_store_blk(vt + D5_TAB1, u, lo, cy, bb, cs4, af, off);
        }
        bx += (int64_t)8192 * P.rx;
      }
      if (c + 1 >= 0 && c + 1 < nc) {
        const int b = c + 1, s = b & 1;
        const int pxy = (32 * b + M) | ((y + M) << 16), rs4 = 4 | (RS << 16);
        if (!B.spread) warp::d5_taps_blk(vt + D5_TAB1, vt + 16 * s, fr + 4 * s, pxy, rs4, fr + 8 + 4 * s, gf, B.gb);
        else warp::d5_taps_store_blk(vt + D5_TAB1, vt + 16 * s, fr + 4 * s, pxy, rs4, fr + 8 + 4 * s, off + 16);
      }
      if (c < 0 && !B.spread) continue;
      if (c < 0) {   // the row's first gathers: nothing to spread them through
        if (c + 2 < nc)
          for (int i = 0; i < 16; i++) Q6_vgather_ARMVw(gc + i, B.gb[i >> 2], B.gb[9], off[i]);
        for (int i = 0; i < 32 && c == -1; i++) Q6_vgather_ARMVw(gf + i, B.gb[4 + 2 * ((i >> 3) & 1) + (i & 1)], B.gb[8], off[16 + (i >> 1)]);
        continue;
      }
    } else {   // nothing warped: the chunk's own texels as the footprint's first taps, fractions 0 (W12 = 16 x the feature)
      HVX_Vector* q = vt + 32 + 32 * (c & 1);
      for (int v = 0; v < 4; v++) {
        const uint8_t* im = B.img[v & 1] + (size_t)(y + M) * RS + (size_t)(32 * c + M) * 4;
        q[8 * v] = *(const HVX_UVector*)im;
        q[8 * v + 1] = *(const HVX_UVector*)(im + B.G.plane);
        fr[8 + 4 * (c & 1) + v] = Q6_V_vzero();
      }
    }
    const size_t fo = (size_t)(y - 1 + M) * RS + (size_t)(32 * c - 1 + M) * 4;   // the 3x3 neighbourhood's first texel:
    const uint32_t n0 = (uint32_t)(uintptr_t)B.img[1] + (uint32_t)fo, n1 = (uint32_t)(uintptr_t)B.img[0] + (uint32_t)fo;
    const uint32_t bp[4] = {n0, n0 + B.G.plane, n1, n1 + B.G.plane};             // volumes 0, 2 against cur; 1, 3 against prev
    const HVX_Vector* q = vt + 32 + 32 * (c & 1);
    if (B.warped && B.spread && c + 1 < nc)   // (at c = nc - 2 the coarse gathers repeat chunk nc - 1's: harmless)
      warp::d5_mix_gather_blk(vt + D5_TAB3, q, fr + 8 + 4 * (c & 1), B.rt, bp, RS, out + (size_t)c * 128, off, B.gb, gc, gf);
    else
      warp::d5_mix_blk(vt + D5_TAB3, q, fr + 8 + 4 * (c & 1), B.rt, bp, RS, out + (size_t)c * 128);
  }
  if (W & 31) {
    HVX_Vector* o = (HVX_Vector*)(out + (size_t)(nc - 1) * 128);
    *o = Q6_V_vmux_QVV(Q6_Q_vsetq_R(4 * (W & 31)), *o, Q6_V_vzero());
  }
}

// Rows y0..y1-1 (the tests and the bench; the engine makes the band once and calls delta5_row): up rows of stride ustride
// halfwords, out: row 0, stride orow bytes.
static inline void delta5_rows(const Delta5Params& P, const uint8_t* prev, const uint8_t* cur, const uint8_t* gm, const uint8_t* do1,
                               const uint16_t* const up[4], int ustride, uint8_t* out, int orow, int y0, int y1, HVX_Vector* vt) {
  Delta5Band B;
  delta5_band(B, P, prev, cur, gm, do1, vt);
  for (int y = y0; y < y1; y++) {
    const uint16_t* u[4] = {nullptr, nullptr, nullptr, nullptr};
    if (B.warped)
      for (int v = 0; v < 4; v++) {
        u[v] = up[v] + (size_t)y * ustride;
        if (y + 1 < y1) pass0_l2fetch(u[v] + ustride, (uint32_t)ustride * 2, (uint32_t)P.W * 4, 1);   // the next row, from DDR
      }
    delta5_row(B, u, y, out + (size_t)y * orow);
  }
}
#endif

// The licence line is at the end, so the line numbers this file's logging passes stay as they were.
// SPDX-License-Identifier: GPL-3.0-or-later
