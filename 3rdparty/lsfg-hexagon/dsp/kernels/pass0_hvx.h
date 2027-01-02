// pass0_hvx.h -- gamma's correlation pass (shader 280, "pass0") as a ROW FUNCTION vectorised ACROSS PIXELS.
// No HTP or FastRPC types: pointers, strides, sizes and a params struct, so it runs inside an HTP op, a FastRPC library or
// a test main(). Bit-exact with pass0_twin.py (the arithmetic is specified there).
//
// Per 32 output pixels (one 32-bit lane each):
//   motion (U16, 2 ch per pixel, 1/256 px, offset -32768) -> Q8 sample positions, one fraction per pixel
//   40 word vgathers from VTCM (4x4 texels of cur for the nine B taps, 2x2 of prev for A, 4 channels per gather)
//   lerps in 16 bit (vertical, exact) and 32 bit (horizontal), products, per-tap sums, requantisation, P4 output.
//
// Inputs live in VTCM as "padded planar halves" (PadGeom): two planes (channels 0-3, 4-7), each (H + 2M) rows of
// (W + 2M) 32-bit words (4 channels U8 per texel), a margin of PASS0_MARGIN texels of white (255) on every side. So
// neighbouring pixels' texels are 4 bytes apart (vgathers stay bank-friendly: measured: HWC8 word gathers at 2x
// the cost of contiguous ones) and a row of 32 texels of one half is one vector load. pass0_pad_rows() / pass0_pad_copy()
// make it from a plain NHWC 8-channel image (once per frame and level; rows can be split across workers). Treat the
// buffer as opaque: pass0_pad_bytes() bytes in VTCM, 128-byte aligned.
// Output rows are C's P4 layout: three planes per row (channels 0-3, 4-7, 8+zeros), one 32-bit word per pixel, the
// caller's row/plane strides; words from pixel W to the next multiple of 32 are written as zero.
#pragma once
#include <stdint.h>
#include <string.h>
#ifdef __hexagon__
#include <hexagon_types.h>
#include <hvx_hexagon_protos.h>
#endif
#include "warp_asm.h"

#define PASS0_MARGIN 5
#define PASS0_GATHER_VECTORS 133   // VTCM per thread, in 128-byte vectors: gather targets, fractions and constant tables (Pass0Band)

struct Pass0Params {
  int W, H;                 // level size
  int32_t m[9], c[9];       // per tap: o = clamp((((S * m) >> 16) + c + 2^15) >> 16, 0, 255)   (pass0_twin.pass0_params)
  // the generated frame's warp coefficients, Q15 (timestep.py): A = prev at p + ka/2^15 mxy, B = cur
  // at p + kb/2^15 mzw. 16384 / 16384 = T 1/2: the original code path (X8 = (512 x + q - 32767) >> 1), compiled as before.
  // Not in the parameter file's TAG_PASS0 records (their payload is the 80 bytes above): set by the engine per call.
  // (No default member initialisers: the struct stays trivial, as static objects in a DSP library need. Whoever fills
  // m / c sets ka / kb too: 0 would warp nothing.)
  int32_t ka, kb;
};
#define PASS0_PARAMS_FILE_BYTES 80   // the TAG_PASS0_G / TAG_PASS0_DA payload: Pass0Params up to ka

struct PadGeom {
  int W, H, Wp;             // Wp = W + 2 M
  int rsw;                  // row stride of a plane, bytes (Wp * 4)
  uint32_t plane;           // plane size, bytes (multiple of 128); plane g of texel (x, y): g * plane + (y + M) rsw + (x + M) 4
};
static inline PadGeom pad_geom(int W, int H) {
  PadGeom g;
  g.W = W; g.H = H; g.Wp = W + 2 * PASS0_MARGIN; g.rsw = g.Wp * 4;
  g.plane = (uint32_t)((((size_t)(H + 2 * PASS0_MARGIN) * g.rsw) + 127) & ~(size_t)127);
  return g;
}
// VTCM bytes for one padded image (2 planes + 256 bytes of slack for whole-vector over-reads past the last row).
static inline size_t pass0_pad_bytes(int W, int H) { return 2 * (size_t)pad_geom(W, H).plane + 256; }

// Padded rows r0..r1-1 (0 .. H + 2M - 1, margins included) of the padded image dst from a plain NHWC 8-channel U8 image.
// Writes stay inside those rows (so workers may fill disjoint row ranges concurrently).
static inline void pass0_pad_rows(uint8_t* dst, const uint8_t* src, int W, int H, int r0, int r1) {
  const int M = PASS0_MARGIN;
  const PadGeom G = pad_geom(W, H);
  for (int r = r0; r < r1; r++) {
    uint8_t* d[2] = {dst + (size_t)r * G.rsw, dst + G.plane + (size_t)r * G.rsw};
    if (r < M || r >= H + M) {
      for (int g = 0; g < 2; g++) memset(d[g], 255, (size_t)G.rsw);
      continue;
    }
    const uint8_t* s = src + (size_t)(r - M) * W * 8;
    for (int g = 0; g < 2; g++)
      for (int i = 0; i < M; i++) ((uint32_t*)d[g])[i] = ((uint32_t*)d[g])[M + W + i] = 0xFFFFFFFFu;
    int x = 0;
#ifdef __hexagon__
    if (r + 1 < H + M) {   // prefetch the next source row into L2
      const uint64_t ctl = ((uint64_t)(W * 8) << 32) | ((uint64_t)(W * 8) << 16) | 1u;
      __asm__ __volatile__("l2fetch(%0,%1)" : : "r"(s + (size_t)W * 8), "r"(ctl) : "memory");
    }
    for (;; x += 32) {   // the last chunk overlaps the previous one (same values) instead of a scalar tail
      if (x + 32 > W) { if (W < 32 || x >= W) break; x = W - 32; }
      const HVX_VectorPair p = Q6_W_vdeal_VVR(*(const HVX_UVector*)(s + (size_t)x * 8 + 128), *(const HVX_UVector*)(s + (size_t)x * 8), -4);
      *(HVX_UVector*)(d[0] + (size_t)(M + x) * 4) = Q6_V_lo_W(p);
      *(HVX_UVector*)(d[1] + (size_t)(M + x) * 4) = Q6_V_hi_W(p);
      if (x + 32 >= W) { x = W; break; }
    }
#endif
    const uint32_t* s32 = (const uint32_t*)s;   // NHWC8 rows are 8-byte aligned when the image is
    for (; x < W; x++) {
      ((uint32_t*)d[0])[M + x] = s32[2 * x];
      ((uint32_t*)d[1])[M + x] = s32[2 * x + 1];
    }
  }
}
static inline void pass0_pad_copy(uint8_t* dst, const uint8_t* src, int W, int H) { pass0_pad_rows(dst, src, W, H, 0, H + 2 * PASS0_MARGIN); }

#ifdef __hexagon__
// the first n bytes (0 < n <= 128) of v at any address, nothing past them (the tails of rows in VTCM)
static inline void hvx_store_first(void* p, HVX_Vector v, int n) {
  const int a = (int)((uintptr_t)p & 127), e = a + n;
  v = Q6_V_vlalign_VVR(v, v, a);
  HVX_VectorPred last = Q6_Q_vsetq2_R(e > 128 ? e - 128 : e);
  if (e > 128) {
    Q6_vmem_QRIV(last, (HVX_Vector*)((uintptr_t)p & ~(uintptr_t)127) + 1, v);
    last = Q6_Q_vcmp_eq_VbVb(v, v);
  }
  Q6_vmem_QnRIV(Q6_Q_or_QQn(Q6_Q_vsetq_R(a), last), (HVX_Vector*)((uintptr_t)p & ~(uintptr_t)127), v);
}
// prefetch rows of bytes into L2 (row inputs that live in DDR: one call per row, issued a row ahead)
static inline void pass0_l2fetch(const void* p, uint32_t stride, uint32_t width, uint32_t rows) {
  if (!p || !width || !rows) return;
  const uint64_t ctl = ((uint64_t)stride << 32) | ((uint64_t)(width > 65535 ? 65535 : width) << 16) | rows;
  __asm__ __volatile__("l2fetch(%0,%1)" : : "r"(p), "r"(ctl) : "memory");
}
#endif

#ifdef __hexagon__
// One row band's constants and per-thread scratch. pass0_band() fills it (about 30 vector stores into VTCM: call it once a
// band, not once a row); pass0_row() then computes one row. vt: PASS0_GATHER_VECTORS x 128 bytes of VTCM per thread,
// 128-byte aligned.
struct Pass0Band {
  const Pass0Params* P;
  PadGeom G;
  bool ts;                 // a timestamp other than 1/2
  bool spread;             // how the gathers are issued (gen_warp_asm.py): spread through the arithmetic (the default), or direct
  HVX_Vector* vt;          // [0, 40) and [40, 80) the gathered texels of two chunks, [80, 84) their fractions, then offsets and tables
  uint32_t gb[5];          // gather bases: prev's two planes, cur's two; the region size
  int32_t ks[2];
};
enum { P0_FRAC = 80, P0_OFF = 84, P0_TAB1 = 104, P0_TAB2 = 115 };   // vt: fractions, gather offsets (20), the positions' table (11), the correlations' (18)
static_assert(P0_TAB2 + 18 == PASS0_GATHER_VECTORS, "pass0's VTCM layout");

static inline void pass0_band(Pass0Band& B, const Pass0Params& P, const uint8_t* prev, const uint8_t* cur, HVX_Vector* vt) {
  const int M = PASS0_MARGIN, W = P.W, H = P.H;
  B.P = &P;
  B.G = pad_geom(W, H);
  B.ts = !(P.ka == 16384 && P.kb == 16384);
  B.vt = vt;
  B.spread = true;
  for (int v = 0; v < 4; v++) B.gb[v] = (uint32_t)(uintptr_t)(v < 2 ? prev : cur) + (v & 1) * B.G.plane;
  B.gb[4] = B.G.plane - 1;
  B.ks[0] = (P.ka & 0xFFFF) * 0x10001; B.ks[1] = (P.kb & 0xFFFF) * 0x10001;
  auto vs = [](int v) { return Q6_V_vsplat_R(v); };
  alignas(128) int32_t r[32];
  for (int i = 0; i < 32; i++) r[i] = i;
  HVX_Vector* t = vt + P0_TAB1;
  t[0] = vs((int)0x80008000u); t[1] = vs(0x00FF00FF); t[2] = *(const HVX_Vector*)r;
  t[3] = vs((M - 2) * 0x10001); t[4] = vs((W + M) | ((H + M) << 16));                // A: corner in [-2, W] x [-2, H] (+ M)
  t[5] = vs((M - 5) * 0x10001); t[6] = vs((W + M + 1) | ((H + M + 1) << 16));        // B: [-4, W + 2] x [-4, H + 2] (+ M - 1)
  t[7] = vs(4); t[8] = vs(B.G.rsw); t[9] = vs(-1);
  t[10] = vs((int)0x80008000u);   // a row of no motion (the unwarped pass)
  t = vt + P0_TAB2;
  for (int k = 0; k < 9; k++) { t[k] = vs(P.m[k] & 0xFFFF); t[9 + k] = vs(P.c[k] + 32768); }
}

// Row y (P4: 3 planes of oplane bytes, 128-byte aligned; words from pixel W to the next multiple of 32 are zero). mxy / mzw:
// the row's motion (U16 x2 per pixel, readable to the next multiple of 32 pixels), or null: no motion. Two generated blocks
// a chunk (warp_asm.h): the next chunk's positions, then this chunk's arithmetic, which issues the next chunk's 40 gathers
// between its own instructions. The same integers as pass0_twin.pass0; positions in packed halfwords (x
// low, y high) as in delta5_hvx.h.
static inline void pass0_row(const Pass0Band& B, const uint16_t* mxy, const uint16_t* mzw, int y, uint8_t* out, int oplane) {
  const int W = B.P->W, M = PASS0_MARGIN, nc = (W + 31) >> 5, RS = B.G.rsw;
  HVX_Vector* const vt = B.vt;
  HVX_Vector* const off = vt + P0_OFF;
  for (int c = -1; c < nc; c++) {
    const int a = c + 1, s = a & 1;
    if (a < nc) {
      const void* u0 = mxy ? (const void*)(mxy + (size_t)a * 64) : (const void*)(vt + P0_TAB1 + 10);
      const void* u1 = mzw ? (const void*)(mzw + (size_t)a * 64) : (const void*)(vt + P0_TAB1 + 10);
      const int pxy = (32 * a + M) | ((y + M) << 16), rs4 = 4 | (RS << 16);
      HVX_Vector* const af = vt + P0_FRAC + 2 * s;
      if (!B.spread) {
        if (B.ts) warp::p0_taps_ts_blk(vt + P0_TAB1, u0, u1, pxy, rs4, af, vt + 40 * s, B.gb, B.ks);
        else warp::p0_taps_blk(vt + P0_TAB1, u0, u1, pxy, rs4, af, vt + 40 * s, B.gb);
      } else if (B.ts) {
        warp::p0_taps_store_ts_blk(vt + P0_TAB1, u0, u1, pxy, rs4, af, off, B.ks);
      } else {
        warp::p0_taps_store_blk(vt + P0_TAB1, u0, u1, pxy, rs4, af, off);
      }
    }
    const HVX_Vector* q = vt + 40 * (s ^ 1);
    const HVX_Vector* f = vt + P0_FRAC + 2 * (s ^ 1);
    if (c < 0) {   // the row's first gathers: nothing to spread them through
      for (int i = 0; i < 40 && B.spread; i++) Q6_vgather_ARMVw(vt + 40 * s + i, B.gb[(i < 32 ? 2 : 0) + (i & 1)], B.gb[4], off[i >> 1]);
    } else if (a < nc && B.spread) {
      warp::p0_corr_gather_blk(vt + P0_TAB2, q, f, out + (size_t)c * 128, oplane, off, B.gb, vt + 40 * s);
    } else {
      warp::p0_corr_blk(vt + P0_TAB2, q, f, out + (size_t)c * 128, oplane);
    }
  }
  if (W & 31)
    for (int k = 0; k < 3; k++) {
      HVX_Vector* o = (HVX_Vector*)(out + (size_t)k * oplane + (size_t)(nc - 1) * 128);
      *o = Q6_V_vmux_QVV(Q6_Q_vsetq_R(4 * (W & 31)), *o, Q6_V_vzero());
    }
}

// Rows y0..y1-1 of one level (the tests and the benches; the engine makes the band once and calls pass0_row). prev/cur: padded
// VTCM images (pointer to the padded buffer's first byte); mxy/mzw: motion rows (U16 x2 per pixel) with stride mstride
// halfwords, or null for the unwarped pass (zero motion); out: row 0's plane 0, orow/oplane strides in bytes.
static inline void pass0_rows(const Pass0Params& P, const uint8_t* prev, const uint8_t* cur, const uint16_t* mxy, const uint16_t* mzw,
                              int mstride, uint8_t* out, int orow, int oplane, int y0, int y1, HVX_Vector* vt) {
  Pass0Band B;
  pass0_band(B, P, prev, cur, vt);
  for (int y = y0; y < y1; y++) {
    const uint16_t* u[2] = {mxy ? mxy + (size_t)y * mstride : nullptr, mzw ? mzw + (size_t)y * mstride : nullptr};
    for (int k = 0; k < 2 && y + 1 < y1; k++)
      if (u[k]) pass0_l2fetch(u[k] + mstride, (uint32_t)mstride * 2, (uint32_t)P.W * 4, 1);   // the next row, from DDR
    pass0_row(B, u[0], u[1], y, out + (size_t)y * orow, oplane);
  }
}
#endif

// The licence line is at the end, so the line numbers this file's logging passes stay as they were.
// SPDX-License-Identifier: GPL-3.0-or-later
