// SPDX-License-Identifier: GPL-3.0-or-later
// rot_rgba_hvx.h -- High-speed bit-exact 90° CW (rot=1) and 270° CW (rot=3) RGBA8 rotation for Hexagon V73 HVX 128B.
//
// Eliminates Qualcomm SDM HWC Inline Writeback Engine (IWE) 1-VSYNC stalls on native-portrait 120 Hz panels
// (such as AYN Thor 1080x1920 @ ROT_90): by writing linear RGBA8 display buffers pre-rotated into physical
// portrait coordinates (H x W) and pairing with the inverse ASurfaceTransaction bufferTransform, HWC sees
// transform=0/0/0 and scans out directly on a single SDE Pipe-1 at full 120 Hz with zero IWE / zero Rot-inl.
//
// V2.2 silicon-speed optimizations (100% bit-exact):
//   1. 5-stage 32x32 HVX butterfly transpose (-4, -8, -16, -32, -64): writes 32 FULL 128-byte aligned HVX
//      vectors directly to L2/DRAM (zero scalar stores, zero L1D write-allocate, zero DRAM read-for-ownership!).
//   2. Predicated 64-byte HVX vector stores (Q6_vmem_QRIV / Q6_vmem_QnRIV) for 16x32 remainder bands
//      (e.g. rows 0..15 of 720p -> px 704..719 at 2816B, 128B aligned).
//   3. Cache-oblivious x-outer / r0-inner full-frame rotator (`rot_rgba_full_slab`) with l2fetch lookahead
//      and immediate per-32-row streaming L2 cache flush (96 KB working set per worker, fits inside L2!).
//
// Mapping from landscape (x in [0..img_w), y in [0..img_h)) to portrait (px in [0..img_h), py in [0..img_w)):
//   rot == 1 (90° CW, cancels display ROT_90):  px = (img_h - 1) - y,  py = x
//   rot == 3 (270° CW, cancels display ROT_270): px = y,               py = (img_w - 1) - x
//
// Thread safety: workers partition x into disjoint intervals [x0, x1), which map to completely disjoint output
// rows py (zero cache-line overlap or false sharing for any img_w, img_h, strip height, or dst_stride).
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#ifdef __hexagon__
#include <hexagon_types.h>
#include <hvx_hexagon_protos.h>
#include <qurt.h>
#endif

namespace tf_rot {

static inline void copy64_bytes(uint8_t* dst, const uint8_t* src) {
  if (((uintptr_t)dst & 7u) == 0) {
    uint64_t* d = (uint64_t*)dst;
    const uint64_t* s = (const uint64_t*)src;
    d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; d[3] = s[3];
    d[4] = s[4]; d[5] = s[5]; d[6] = s[6]; d[7] = s[7];
  } else {
    memcpy(dst, src, 64);
  }
}

#ifdef __hexagon__
static inline void rot_l2fetch(const void* p, uint32_t stride, uint32_t width, uint32_t rows) {
  if (!p || !width || !rows) return;
  const uint64_t ctl = ((uint64_t)stride << 32) | ((uint64_t)(width > 65535u ? 65535u : width) << 16) | rows;
  __asm__ __volatile__("l2fetch(%0,%1)" : : "r"(p), "r"(ctl) : "memory");
}

static inline void rot_cache_flush(void* p, size_t n) {
  if (p && n) qurt_mem_cache_clean((qurt_addr_t)p, (qurt_size_t)n, QURT_MEM_CACHE_FLUSH, QURT_MEM_DCACHE);
}

// 4-stage HVX butterfly helper: transposes 16 rows x 32 uint32_t pixels into 16 vectors `out16[0..15]`,
// where out16[2*e+0] = [col 4e+0 (16 px) | col 4e+1 (16 px)], out16[2*e+1] = [col 4e+2 (16 px) | col 4e+3 (16 px)].
static inline void butterfly_16x32_to_buf(const uint8_t* const rows[16], HVX_Vector out16[16]) {
  HVX_Vector s1_lo[8], s1_hi[8];
  for (int k = 0; k < 8; k++) {
    const HVX_Vector a = *(const HVX_UVector*)rows[2 * k + 0];
    const HVX_Vector b = *(const HVX_UVector*)rows[2 * k + 1];
    const HVX_VectorPair p = Q6_W_vshuff_VVR(b, a, -4);
    s1_lo[k] = Q6_V_lo_W(p);
    s1_hi[k] = Q6_V_hi_W(p);
  }
  HVX_Vector s2[4][4];
  for (int g = 0; g < 4; g++) {
    const HVX_VectorPair p0 = Q6_W_vshuff_VVR(s1_lo[2 * g + 1], s1_lo[2 * g + 0], -8);
    s2[0][g] = Q6_V_lo_W(p0);
    s2[1][g] = Q6_V_hi_W(p0);
    const HVX_VectorPair p1 = Q6_W_vshuff_VVR(s1_hi[2 * g + 1], s1_hi[2 * g + 0], -8);
    s2[2][g] = Q6_V_lo_W(p1);
    s2[3][g] = Q6_V_hi_W(p1);
  }
  HVX_Vector s3[8][2];
  for (int q = 0; q < 4; q++) {
    const HVX_VectorPair p0 = Q6_W_vshuff_VVR(s2[q][1], s2[q][0], -16);
    s3[2 * q + 0][0] = Q6_V_lo_W(p0);
    s3[2 * q + 1][0] = Q6_V_hi_W(p0);
    const HVX_VectorPair p1 = Q6_W_vshuff_VVR(s2[q][3], s2[q][2], -16);
    s3[2 * q + 0][1] = Q6_V_lo_W(p1);
    s3[2 * q + 1][1] = Q6_V_hi_W(p1);
  }
  for (int e = 0; e < 8; e++) {
    const HVX_VectorPair p = Q6_W_vshuff_VVR(s3[e][1], s3[e][0], -32);
    out16[2 * e + 0] = Q6_V_lo_W(p);
    out16[2 * e + 1] = Q6_V_hi_W(p);
  }
}

// 5-stage 32x32 HVX transpose (1024 RGBA8 pixels = 4096 bytes -> 32 full 128-byte HVX vector stores!).
// `rows[0..31]` point to 32 source rows (each 128 bytes = 32 RGBA8 pixels at column x0).
// `a_buf` is a 128B-aligned 16-vector scratch (prefer per-worker VTCM scratch; stack otherwise).
static inline void transpose_32x32_hvx(const uint8_t* const rows[32], uint8_t* dst_base, int dst_stride,
                                       int px0, int x0, int img_w, int rot, HVX_Vector a_buf[16]) {
  // First 16 rows -> a_buf[0..15]
  butterfly_16x32_to_buf(rows, a_buf);

  // Second 16 rows -> stages 1..3 in registers, then fuse stage 4 (-32) + stage 5 (-64) directly into 128B stores!
  HVX_Vector s1_lo[8], s1_hi[8];
  for (int k = 0; k < 8; k++) {
    const HVX_Vector a = *(const HVX_UVector*)rows[16 + 2 * k + 0];
    const HVX_Vector b = *(const HVX_UVector*)rows[16 + 2 * k + 1];
    const HVX_VectorPair p = Q6_W_vshuff_VVR(b, a, -4);
    s1_lo[k] = Q6_V_lo_W(p);
    s1_hi[k] = Q6_V_hi_W(p);
  }
  HVX_Vector s2[4][4];
  for (int g = 0; g < 4; g++) {
    const HVX_VectorPair p0 = Q6_W_vshuff_VVR(s1_lo[2 * g + 1], s1_lo[2 * g + 0], -8);
    s2[0][g] = Q6_V_lo_W(p0);
    s2[1][g] = Q6_V_hi_W(p0);
    const HVX_VectorPair p1 = Q6_W_vshuff_VVR(s1_hi[2 * g + 1], s1_hi[2 * g + 0], -8);
    s2[2][g] = Q6_V_lo_W(p1);
    s2[3][g] = Q6_V_hi_W(p1);
  }
  HVX_Vector s3[8][2];
  for (int q = 0; q < 4; q++) {
    const HVX_VectorPair p0 = Q6_W_vshuff_VVR(s2[q][1], s2[q][0], -16);
    s3[2 * q + 0][0] = Q6_V_lo_W(p0);
    s3[2 * q + 1][0] = Q6_V_hi_W(p0);
    const HVX_VectorPair p1 = Q6_W_vshuff_VVR(s2[q][3], s2[q][2], -16);
    s3[2 * q + 0][1] = Q6_V_lo_W(p1);
    s3[2 * q + 1][1] = Q6_V_hi_W(p1);
  }

  const size_t px_off = (size_t)px0 * 4u;
  uint8_t* d = (rot == 1)
      ? (dst_base + (size_t)x0 * (size_t)dst_stride + px_off)
      : (dst_base + (size_t)(img_w - 1 - x0) * (size_t)dst_stride + px_off);
  const ptrdiff_t step = (rot == 1) ? (ptrdiff_t)dst_stride : -(ptrdiff_t)dst_stride;
  const bool aligned = (((uintptr_t)d & 127u) == 0u) && ((dst_stride & 127) == 0);

  if (aligned) {
    for (int e = 0; e < 8; e++) {
      const HVX_VectorPair pb = Q6_W_vshuff_VVR(s3[e][1], s3[e][0], -32);
      const HVX_VectorPair c01 = Q6_W_vshuff_VVR(Q6_V_lo_W(pb), a_buf[2 * e + 0], -64);
      const HVX_VectorPair c23 = Q6_W_vshuff_VVR(Q6_V_hi_W(pb), a_buf[2 * e + 1], -64);
      *(HVX_Vector*)(d + 0 * step) = Q6_V_lo_W(c01);
      *(HVX_Vector*)(d + 1 * step) = Q6_V_hi_W(c01);
      *(HVX_Vector*)(d + 2 * step) = Q6_V_lo_W(c23);
      *(HVX_Vector*)(d + 3 * step) = Q6_V_hi_W(c23);
      d += 4 * step;
    }
  } else {
    for (int e = 0; e < 8; e++) {
      const HVX_VectorPair pb = Q6_W_vshuff_VVR(s3[e][1], s3[e][0], -32);
      const HVX_VectorPair c01 = Q6_W_vshuff_VVR(Q6_V_lo_W(pb), a_buf[2 * e + 0], -64);
      const HVX_VectorPair c23 = Q6_W_vshuff_VVR(Q6_V_hi_W(pb), a_buf[2 * e + 1], -64);
      *(HVX_UVector*)(d + 0 * step) = Q6_V_lo_W(c01);
      *(HVX_UVector*)(d + 1 * step) = Q6_V_hi_W(c01);
      *(HVX_UVector*)(d + 2 * step) = Q6_V_lo_W(c23);
      *(HVX_UVector*)(d + 3 * step) = Q6_V_hi_W(c23);
      d += 4 * step;
    }
  }
}

// 4-stage HVX butterfly transpose of 16 rows x 32 uint32_t pixels (512 pixels = 2048 bytes).
// Uses predicated 64B HVX vector stores when 64B-aligned on 128B-aligned stride (zero L1D pollution!).
static inline void transpose_16x32_hvx(const uint8_t* const rows[16], uint8_t* dst_base, int dst_stride,
                                       int px0, int x0, int img_w, int rot) {
  HVX_Vector s1_lo[8], s1_hi[8];
  for (int k = 0; k < 8; k++) {
    const HVX_Vector a = *(const HVX_UVector*)rows[2 * k + 0];
    const HVX_Vector b = *(const HVX_UVector*)rows[2 * k + 1];
    const HVX_VectorPair p = Q6_W_vshuff_VVR(b, a, -4);
    s1_lo[k] = Q6_V_lo_W(p);
    s1_hi[k] = Q6_V_hi_W(p);
  }
  HVX_Vector s2[4][4];
  for (int g = 0; g < 4; g++) {
    const HVX_VectorPair p0 = Q6_W_vshuff_VVR(s1_lo[2 * g + 1], s1_lo[2 * g + 0], -8);
    s2[0][g] = Q6_V_lo_W(p0);
    s2[1][g] = Q6_V_hi_W(p0);
    const HVX_VectorPair p1 = Q6_W_vshuff_VVR(s1_hi[2 * g + 1], s1_hi[2 * g + 0], -8);
    s2[2][g] = Q6_V_lo_W(p1);
    s2[3][g] = Q6_V_hi_W(p1);
  }
  HVX_Vector s3[8][2];
  for (int q = 0; q < 4; q++) {
    const HVX_VectorPair p0 = Q6_W_vshuff_VVR(s2[q][1], s2[q][0], -16);
    s3[2 * q + 0][0] = Q6_V_lo_W(p0);
    s3[2 * q + 1][0] = Q6_V_hi_W(p0);
    const HVX_VectorPair p1 = Q6_W_vshuff_VVR(s2[q][3], s2[q][2], -16);
    s3[2 * q + 0][1] = Q6_V_lo_W(p1);
    s3[2 * q + 1][1] = Q6_V_hi_W(p1);
  }

  const size_t px_off = (size_t)px0 * 4u;
  uint8_t* d = (rot == 1)
      ? (dst_base + (size_t)x0 * (size_t)dst_stride + px_off)
      : (dst_base + (size_t)(img_w - 1 - x0) * (size_t)dst_stride + px_off);
  const ptrdiff_t step = (rot == 1) ? (ptrdiff_t)dst_stride : -(ptrdiff_t)dst_stride;
  const uintptr_t mod128 = (uintptr_t)d & 127u;

  if ((dst_stride & 127) == 0 && mod128 == 0u) {
    const HVX_VectorPred q64 = Q6_Q_vsetq_R(64);
    for (int e = 0; e < 8; e++) {
      const HVX_VectorPair p = Q6_W_vshuff_VVR(s3[e][1], s3[e][0], -32);
      const HVX_Vector v0 = Q6_V_lo_W(p);
      const HVX_Vector v1 = Q6_V_hi_W(p);
      Q6_vmem_QRIV(q64, (HVX_Vector*)(d + 0 * step), v0);
      Q6_vmem_QRIV(q64, (HVX_Vector*)(d + 1 * step), Q6_V_vror_VR(v0, 64));
      Q6_vmem_QRIV(q64, (HVX_Vector*)(d + 2 * step), v1);
      Q6_vmem_QRIV(q64, (HVX_Vector*)(d + 3 * step), Q6_V_vror_VR(v1, 64));
      d += 4 * step;
    }
  } else if ((dst_stride & 127) == 0 && mod128 == 64u) {
    const HVX_VectorPred q64 = Q6_Q_vsetq_R(64);
    uint8_t* da = d - 64;
    for (int e = 0; e < 8; e++) {
      const HVX_VectorPair p = Q6_W_vshuff_VVR(s3[e][1], s3[e][0], -32);
      const HVX_Vector v0 = Q6_V_lo_W(p);
      const HVX_Vector v1 = Q6_V_hi_W(p);
      Q6_vmem_QnRIV(q64, (HVX_Vector*)(da + 0 * step), Q6_V_vror_VR(v0, 64));
      Q6_vmem_QnRIV(q64, (HVX_Vector*)(da + 1 * step), v0);
      Q6_vmem_QnRIV(q64, (HVX_Vector*)(da + 2 * step), Q6_V_vror_VR(v1, 64));
      Q6_vmem_QnRIV(q64, (HVX_Vector*)(da + 3 * step), v1);
      da += 4 * step;
    }
  } else {
    alignas(128) HVX_Vector tmp[2];
    const uint8_t* const tb0 = (const uint8_t*)&tmp[0];
    const uint8_t* const tb1 = (const uint8_t*)&tmp[1];
    for (int e = 0; e < 8; e++) {
      const HVX_VectorPair p = Q6_W_vshuff_VVR(s3[e][1], s3[e][0], -32);
      tmp[0] = Q6_V_lo_W(p);
      tmp[1] = Q6_V_hi_W(p);
      copy64_bytes(d + 0 * step, tb0);
      copy64_bytes(d + 1 * step, tb0 + 64);
      copy64_bytes(d + 2 * step, tb1);
      copy64_bytes(d + 3 * step, tb1 + 64);
      d += 4 * step;
    }
  }
}

static inline void rot_tile_32x32(const uint8_t* src, int src_stride, int r0, int y0_global,
                                  int img_w, int img_h, uint8_t* dst, int dst_stride,
                                  int rot, int x, HVX_Vector a_buf[16]) {
  const uint8_t* rptrs[32];
  const int px0 = (rot == 1) ? (img_h - (y0_global + r0 + 32)) : (y0_global + r0);
  if (rot == 1) {
    for (int k = 0; k < 32; k++)
      rptrs[k] = src + (size_t)(r0 + 31 - k) * (size_t)src_stride + (size_t)x * 4u;
  } else {
    for (int k = 0; k < 32; k++)
      rptrs[k] = src + (size_t)(r0 + k) * (size_t)src_stride + (size_t)x * 4u;
  }
  transpose_32x32_hvx(rptrs, dst, dst_stride, px0, x, img_w, rot, a_buf);
}

static inline void rot_tile_16x32(const uint8_t* src, int src_stride, int r0, int y0_global,
                                  int img_w, int img_h, uint8_t* dst, int dst_stride,
                                  int rot, int x) {
  const uint8_t* rptrs[16];
  const int px0 = (rot == 1) ? (img_h - (y0_global + r0 + 16)) : (y0_global + r0);
  if (rot == 1) {
    for (int k = 0; k < 16; k++)
      rptrs[k] = src + (size_t)(r0 + 15 - k) * (size_t)src_stride + (size_t)x * 4u;
  } else {
    for (int k = 0; k < 16; k++)
      rptrs[k] = src + (size_t)(r0 + k) * (size_t)src_stride + (size_t)x * 4u;
  }
  transpose_16x32_hvx(rptrs, dst, dst_stride, px0, x, img_w, rot);
}
#endif

static inline void rot_scalar_rect(const uint8_t* src, int src_stride, int r_lo, int r_hi, int y0_global,
                                   int img_w, int img_h, uint8_t* dst, int dst_stride,
                                   int rot, int x_lo, int x_hi) {
  for (int r = r_lo; r < r_hi; r++) {
    const int y = y0_global + r;
    const uint32_t* sr = (const uint32_t*)(src + (size_t)r * (size_t)src_stride);
    const int px = (rot == 1) ? (img_h - 1 - y) : y;
    for (int x = x_lo; x < x_hi; x++) {
      const int py = (rot == 1) ? x : (img_w - 1 - x);
      *(uint32_t*)(dst + (size_t)py * (size_t)dst_stride + (size_t)px * 4u) = sr[x];
    }
  }
}

// Rotate rows [0, src_h) of a landscape strip (whose row 0 corresponds to global y = y0_global)
// for columns x in [x0, x1) into portrait buffer `dst` (img_h x img_w, stride dst_stride).
// `scratch16`: optional 128B-aligned 16-vector scratch (2048 B, e.g. per-worker VTCM).
static inline void rot_rgba_band(const uint8_t* src, int src_stride, int src_h, int y0_global,
                                 int img_w, int img_h, uint8_t* dst, int dst_stride,
                                 int rot, int x0, int x1, void* scratch16 = nullptr) {
  if (x0 < 0) x0 = 0;
  if (x1 > img_w) x1 = img_w;
  if (x0 >= x1 || src_h <= 0 || (rot != 1 && rot != 3)) return;

#ifdef __hexagon__
  alignas(128) HVX_Vector local_a[16];
  HVX_Vector* const a_buf = scratch16 ? (HVX_Vector*)scratch16 : local_a;
  const int x_vec_end = x0 + ((x1 - x0) & ~31);
  if (x_vec_end > x0) {
    int r0 = 0;
    for (; r0 + 32 <= src_h; r0 += 32) {
      for (int x = x0; x < x_vec_end; x += 32) {
        rot_tile_32x32(src, src_stride, r0, y0_global, img_w, img_h, dst, dst_stride, rot, x, a_buf);
      }
    }
    for (; r0 + 16 <= src_h; r0 += 16) {
      for (int x = x0; x < x_vec_end; x += 32) {
        rot_tile_16x32(src, src_stride, r0, y0_global, img_w, img_h, dst, dst_stride, rot, x);
      }
    }
    if (r0 < src_h) {
      rot_scalar_rect(src, src_stride, r0, src_h, y0_global, img_w, img_h, dst, dst_stride, rot, x0, x_vec_end);
    }
    if (x_vec_end < x1) {
      rot_scalar_rect(src, src_stride, 0, src_h, y0_global, img_w, img_h, dst, dst_stride, rot, x_vec_end, x1);
    }
    return;
  }
#else
  (void)scratch16;
#endif
  rot_scalar_rect(src, src_stride, 0, src_h, y0_global, img_w, img_h, dst, dst_stride, rot, x0, x1);
}

// Cache-oblivious full-frame slab rotator (`y0_global == 0, src_h == img_h`) for `real_rot` (`rot_cur_task`):
// Outer loop over x in 32-column chunks -> 32 contiguous portrait output rows (~96 KB at 720p, 100% L2-hot!).
// Inner loop aligns every 32x32 block to `px % 32 == 0` (128B aligned for EVERY resolution!) with l2fetch
// lookahead on `src`, then optionally flushes each finished 32-row output block immediately while hot in L2!
static inline void rot_rgba_full_slab(const uint8_t* src, int src_stride, int img_w, int img_h,
                                      uint8_t* dst, int dst_stride, int rot, int x0, int x1,
                                      bool flush_dst_rows) {
  if (x0 < 0) x0 = 0;
  if (x1 > img_w) x1 = img_w;
  if (x0 >= x1 || img_h <= 0 || (rot != 1 && rot != 3)) return;

#ifdef __hexagon__
  alignas(128) HVX_Vector a_buf[16];
  const int x_vec_end = x0 + ((x1 - x0) & ~31);
  const int rem_top = (rot == 1) ? (img_h & 31) : 0;
  const int r_vec_start = (rot == 1) ? rem_top : 0;
  const int r_vec_end = (rot == 1) ? img_h : (img_h & ~31);
  const int rem_bot = (rot == 3) ? (img_h & 31) : 0;

  for (int x = x0; x < x_vec_end; x += 32) {
    // Prime L2 with the first 32 rows of this 32-column strip
    if (r_vec_start < r_vec_end) {
      rot_l2fetch(src + (size_t)r_vec_start * (size_t)src_stride + (size_t)x * 4u,
                  (uint32_t)src_stride, 128u, 32u);
    }
    // Top remainder for rot == 1 (maps to px = [img_h - rem_top .. img_h - 1])
    if (rem_top > 0) {
      const int r_scalar_end = rem_top & 15;
      if (r_scalar_end > 0) {
        rot_scalar_rect(src, src_stride, 0, r_scalar_end, 0, img_w, img_h, dst, dst_stride, rot, x, x + 32);
      }
      if (rem_top >= 16) {
        // Maps to px0 = img_h - rem_top (ALWAYS a multiple of 32 -> 128B aligned!)
        rot_tile_16x32(src, src_stride, r_scalar_end, 0, img_w, img_h, dst, dst_stride, rot, x);
      }
    }
    // Main aligned 32x32 blocks (ALL have px0 % 32 == 0 -> 100% 128-byte aligned HVX stores!)
    for (int r0 = r_vec_start; r0 < r_vec_end; r0 += 32) {
      if (r0 + 32 < r_vec_end) {
        rot_l2fetch(src + (size_t)(r0 + 32) * (size_t)src_stride + (size_t)x * 4u,
                    (uint32_t)src_stride, 128u, 32u);
      }
      rot_tile_32x32(src, src_stride, r0, 0, img_w, img_h, dst, dst_stride, rot, x, a_buf);
    }
    // Bottom remainder for rot == 3 (maps to px = [r_vec_end .. img_h - 1])
    if (rem_bot > 0) {
      int r = r_vec_end;
      if (rem_bot >= 16) {
        // px0 = r_vec_end (ALWAYS a multiple of 32 -> 128B aligned!)
        rot_tile_16x32(src, src_stride, r, 0, img_w, img_h, dst, dst_stride, rot, x);
        r += 16;
      }
      if (r < img_h) {
        rot_scalar_rect(src, src_stride, r, img_h, 0, img_w, img_h, dst, dst_stride, rot, x, x + 32);
      }
    }
    // Streaming flush of these 32 finished portrait rows (~96 KB at 720p) while 100% hot in L2!
    if (flush_dst_rows) {
      const int py_lo = (rot == 1) ? x : (img_w - x - 32);
      rot_cache_flush(dst + (size_t)py_lo * (size_t)dst_stride, (size_t)32u * (size_t)dst_stride);
    }
  }
  if (x_vec_end < x1) {
    rot_scalar_rect(src, src_stride, 0, img_h, 0, img_w, img_h, dst, dst_stride, rot, x_vec_end, x1);
    if (flush_dst_rows) {
      const int n_rows = x1 - x_vec_end;
      const int py_lo = (rot == 1) ? x_vec_end : (img_w - x1);
      rot_cache_flush(dst + (size_t)py_lo * (size_t)dst_stride, (size_t)n_rows * (size_t)dst_stride);
    }
  }
#else
  (void)flush_dst_rows;
  rot_scalar_rect(src, src_stride, 0, img_h, 0, img_w, img_h, dst, dst_stride, rot, x0, x1);
#endif
}

// Partition columns [0, img_w) across `n_tasks` disjoint slabs, aligned to 32 columns when possible.
static inline void rot_x_slab(int task, int n_tasks, int img_w, int& x0, int& x1) {
  const int blocks = (img_w + 31) >> 5;
  const int b0 = (blocks * task) / n_tasks;
  const int b1 = (blocks * (task + 1)) / n_tasks;
  x0 = b0 << 5;
  x1 = b1 << 5;
  if (x0 > img_w) x0 = img_w;
  if (x1 > img_w) x1 = img_w;
}

}  // namespace tf_rot
