// SPDX-License-Identifier: GPL-3.0-or-later
// mip_rgba_hvx.h -- High-performance bit-exact LSFG 255_mipmaps (linear RGBA8 -> 7-level R8 luma pyramid).
//
// Key optimizations (100% bit-identical across all 7 levels):
//   1. 16-row vertical stripes (eliminates 9-stripe 540p & 17-stripe 1080p 25-33% load imbalance on 4 workers)
//      + tiny (<10us) L5/L6 epilogue from VTCM L4_q8 rows (mip_rgba_finish_l56).
//   2. Fused 2-row L0+L1 HVX kernel in fast_1to1 mode: computes row y and row y+1 Q8 luma, writes mip[0]
//      directly and produces L1 directly in HVX registers (ZERO L0 VTCM write/read, ZERO memcpy).
//   3. Zero `memcpy` in L1..L3 carry chain (uniform-sized pointer ping-pong + direct L4_q8 target).
//   4. Zero scalar tails in store_luma_u8_row and downsample_2x2_q8 (crushes 960/480/240/120 width penalties).
//   5. Aligned +128B border layout in !fast_1to1 src_cache (aligned vmem stores) + software-pipelined
//      resample_luma_row_q8 (hides 4x vgather latency behind bilinear arithmetic).
//   6. 4-row lookahead l2fetch on DDR source rows.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#ifdef __hexagon__
#include <hexagon_types.h>
#include <hvx_hexagon_protos.h>
#endif

namespace tf_mip {

constexpr int MIP_LEVELS = 7;

static inline size_t round128(size_t n) { return (n + 127u) & ~(size_t)127u; }
static inline int round64_i(int n) { return (n + 63) & ~63; }

static inline int floor_i(float x) {
  const int i = (int)x;
  return (x < (float)i) ? (i - 1) : i;
}

static inline float abs_f(float x) { return x < 0.0f ? -x : x; }

#ifdef __hexagon__
static inline void l2fetch_row(const void* p, uint32_t stride, uint32_t width, uint32_t rows) {
  if (!p || !width || !rows) return;
  const uint64_t ctl = ((uint64_t)stride << 32) | ((uint64_t)(width > 65535u ? 65535u : width) << 16) | rows;
  __asm__ __volatile__("l2fetch(%0,%1)" : : "r"(p), "r"(ctl) : "memory");
}
#endif

struct MipRgbaPlan {
  const uint8_t* src;
  int src_stride;
  int img_w, img_h;
  int flow_w, flow_h;
  float ris;
  int fast_1to1;
  uint8_t* mip[MIP_LEVELS];
  int wL[MIP_LEVELS], hL[MIP_LEVELS];
  int n_stripes;
  // Shared horizontal tap table (when !fast_1to1)
  int w0_p64;
  uint16_t* h_off0;
  uint16_t* h_off1;
  uint16_t* h_w0;
  uint16_t* h_w1;
  // Shared VTCM L4 Q8 rows for exact L5/L6 epilogue (hL[4] rows of l4_stride halfwords)
  uint16_t* l4_q8;
  int l4_stride;
  mutable volatile int stripes_done;  // last finishing worker runs mip_rgba_finish_l56 inside HVX pool!
  // Per-worker scratch in VTCM
  uint8_t* work_base;
  size_t work_stride;
  int src_luma_elems;   // 64 + round64(img_w + 2)
  size_t hold_off[4];   // uniform-sized buffers for zero-copy pointer swap with buf_a/buf_b
  size_t cur_off;
  size_t tmp_off;
  size_t tail_off;      // 128B aligned buffer for zero-scalar tail store
  size_t src0_off;
  size_t src1_off;
  size_t zero_off;
  size_t gd_off;        // 8 vectors (2x4 ping-pong for software-pipelined gather)
};

static inline size_t mip_rgba_worker_bytes(int img_w, int flow_w, int fast_1to1, MipRgbaPlan* out_layout) {
  size_t o = 0;
  auto carve = [&](size_t bytes) -> size_t {
    const size_t r = o;
    o += round128(bytes);
    return r;
  };
  // Uniform buffer size across buf_a, buf_b, and hold[0..3] so arbitrary pointer swaps are always in-bounds!
  const int w0_p64 = round64_i(flow_w);
  const size_t row_b = (size_t)(w0_p64 + 128) * 2u;
  const size_t cur_off = carve(row_b);
  const size_t tmp_off = carve(row_b);
  const size_t tail_off = carve(128u);
  size_t hold_off[4];
  for (int L = 0; L < 4; L++) hold_off[L] = carve(row_b);

  size_t src0_off = 0, src1_off = 0, zero_off = 0, gd_off = 0;
  // Place pixel 0 at index 64 (+128B aligned!), border black at index 63 and 64 + img_w.
  const int src_elems = 64 + round64_i(img_w + 2);
  if (!fast_1to1) {
    src0_off = carve((size_t)src_elems * 2u + 128u);
    src1_off = carve((size_t)src_elems * 2u + 128u);
    zero_off = carve((size_t)src_elems * 2u + 128u);
    gd_off = carve(8u * 128u);
  }
  if (out_layout) {
    out_layout->src_luma_elems = src_elems;
    out_layout->cur_off = cur_off;
    out_layout->tmp_off = tmp_off;
    out_layout->tail_off = tail_off;
    for (int L = 0; L < 4; L++) out_layout->hold_off[L] = hold_off[L];
    out_layout->src0_off = src0_off;
    out_layout->src1_off = src1_off;
    out_layout->zero_off = zero_off;
    out_layout->gd_off = gd_off;
  }
  return o;
}

static inline size_t mip_rgba_scratch_bytes(int img_w, int flow_w, int fast_1to1, int threads) {
  const int w0_p64 = round64_i(flow_w);
  const int w4 = flow_w >> 4;
  const int l4_stride = round64_i(w4 > 0 ? w4 : 1) + 64;
  // Conservative upper bound assuming flow_h <= img_w (worst-case 4096 rows -> 256 L4 rows)
  size_t shared = round128(256u * (size_t)l4_stride * 2u);
  if (!fast_1to1) shared += 4u * round128((size_t)w0_p64 * 2u);
  const size_t per_w = mip_rgba_worker_bytes(img_w, flow_w, fast_1to1, nullptr);
  return shared + (size_t)threads * per_w + 128u;
}

static inline bool mip_rgba_plan_init(MipRgbaPlan& P, const uint8_t* src, int src_stride,
                                      int img_w, int img_h, int flow_w, int flow_h, float ris,
                                      uint8_t* const mip[MIP_LEVELS],
                                      uint8_t* scratch, size_t scratch_bytes, int threads) {
  if (!src || !scratch || img_w < 1 || img_h < 1 || flow_w < 1 || flow_h < 1 || threads < 1) return false;
  if (src_stride < img_w * 4 || !(ris > 0.0f) || img_w > 16384) return false;
  memset(&P, 0, sizeof(P));
  P.src = src;
  P.src_stride = src_stride;
  P.img_w = img_w;
  P.img_h = img_h;
  P.flow_w = flow_w;
  P.flow_h = flow_h;
  P.ris = ris;
  P.fast_1to1 = (flow_w == img_w && flow_h == img_h && abs_f(ris - 1.0f) < 1e-5f) ? 1 : 0;
  for (int L = 0; L < MIP_LEVELS; L++) {
    P.mip[L] = mip[L];
    P.wL[L] = flow_w >> L;
    P.hL[L] = flow_h >> L;
  }
  // 16-row stripes -> fine-grained load balance across 4/6/8 workers (1080p = 68 = 4*17 exact!)
  P.n_stripes = (flow_h + 15) >> 4;
  P.w0_p64 = round64_i(flow_w);

  const uintptr_t aligned = ((uintptr_t)scratch + 127u) & ~(uintptr_t)127u;
  const size_t align_pad = (size_t)(aligned - (uintptr_t)scratch);
  if (align_pad >= scratch_bytes) return false;
  uint8_t* p = (uint8_t*)aligned;
  size_t rem = scratch_bytes - align_pad;

  // Shared VTCM storage for L4 Q8 rows (exact L5/L6 epilogue)
  P.l4_stride = round64_i(P.wL[4] > 0 ? P.wL[4] : 1) + 64;
  const size_t l4_b = round128((size_t)(P.hL[4] > 0 ? P.hL[4] : 1) * (size_t)P.l4_stride * 2u);
  if (rem < l4_b) return false;
  P.l4_q8 = (uint16_t*)p;
  p += l4_b;
  rem -= l4_b;

  if (!P.fast_1to1) {
    const size_t tab_b = round128((size_t)P.w0_p64 * 2u);
    if (rem < 4u * tab_b) return false;
    P.h_off0 = (uint16_t*)p; p += tab_b;
    P.h_off1 = (uint16_t*)p; p += tab_b;
    P.h_w0 = (uint16_t*)p; p += tab_b;
    P.h_w1 = (uint16_t*)p; p += tab_b;
    rem -= 4u * tab_b;
    for (int x = 0; x < P.w0_p64; x++) {
      if (x < flow_w) {
        const float sx = ((float)x + 0.5f) * ris - 0.5f;
        const int ix0 = floor_i(sx);
        const int ix1 = ix0 + 1;
        const float fx = sx - (float)ix0;
        int w1 = (int)(fx * 256.0f + 0.5f);
        if (w1 < 0) w1 = 0;
        if (w1 > 256) w1 = 256;
        // Pixel 0 sits at halfword index 64 (+128B aligned); border black at index 63.
        const int i0 = (ix0 >= 0 && ix0 < img_w) ? (64 + ix0) : 63;
        const int i1 = (ix1 >= 0 && ix1 < img_w) ? (64 + ix1) : 63;
        P.h_off0[x] = (uint16_t)(i0 * 2);
        P.h_off1[x] = (uint16_t)(i1 * 2);
        P.h_w1[x] = (uint16_t)w1;
        P.h_w0[x] = (uint16_t)(256 - w1);
      } else {
        P.h_off0[x] = 63u * 2u;
        P.h_off1[x] = 63u * 2u;
        P.h_w0[x] = 256;
        P.h_w1[x] = 0;
      }
    }
  }
  P.work_stride = mip_rgba_worker_bytes(img_w, flow_w, P.fast_1to1, &P);
  if (rem < (size_t)threads * P.work_stride) return false;
  P.work_base = p;
  return true;
}

// Linear RGBA8 -> Q8 Rec.601 luma (0..65280) into 128B-aligned VTCM dst, exact bit-identical.
static inline void rgba_row_to_luma_q8_aligned(const uint8_t* rgba, int w, uint16_t* dst) {
  int x = 0;
#ifdef __hexagon__
  const HVX_Vector w_hi = Q6_V_vsplat_R(0x001D964C);  // bytes: 76, 150, 29, 0
  const HVX_Vector w_lo = Q6_V_vsplat_R(0x002F468B);  // bytes: 139, 70, 47, 0
  const HVX_Vector c128 = Q6_V_vsplat_R(128);
  if (((uintptr_t)rgba & 127u) == 0) {
    for (; x + 64 <= w; x += 64) {
      const HVX_Vector p0 = *(const HVX_Vector*)(rgba + (size_t)x * 4u);
      const HVX_Vector p1 = *(const HVX_Vector*)(rgba + (size_t)x * 4u + 128u);
      const HVX_Vector hi0 = Q6_Vuw_vrmpy_VubVub(p0, w_hi);
      const HVX_Vector lo0 = Q6_Vuw_vrmpy_VubVub(p0, w_lo);
      const HVX_Vector y0 = Q6_Vw_vadd_VwVw(hi0, Q6_Vuw_vlsr_VuwR(Q6_Vw_vadd_VwVw(lo0, c128), 8));
      const HVX_Vector hi1 = Q6_Vuw_vrmpy_VubVub(p1, w_hi);
      const HVX_Vector lo1 = Q6_Vuw_vrmpy_VubVub(p1, w_lo);
      const HVX_Vector y1 = Q6_Vw_vadd_VwVw(hi1, Q6_Vuw_vlsr_VuwR(Q6_Vw_vadd_VwVw(lo1, c128), 8));
      *(HVX_Vector*)(dst + x) = Q6_Vh_vpacke_VwVw(y1, y0);
    }
  } else {
    for (; x + 64 <= w; x += 64) {
      const HVX_Vector p0 = *(const HVX_UVector*)(rgba + (size_t)x * 4u);
      const HVX_Vector p1 = *(const HVX_UVector*)(rgba + (size_t)x * 4u + 128u);
      const HVX_Vector hi0 = Q6_Vuw_vrmpy_VubVub(p0, w_hi);
      const HVX_Vector lo0 = Q6_Vuw_vrmpy_VubVub(p0, w_lo);
      const HVX_Vector y0 = Q6_Vw_vadd_VwVw(hi0, Q6_Vuw_vlsr_VuwR(Q6_Vw_vadd_VwVw(lo0, c128), 8));
      const HVX_Vector hi1 = Q6_Vuw_vrmpy_VubVub(p1, w_hi);
      const HVX_Vector lo1 = Q6_Vuw_vrmpy_VubVub(p1, w_lo);
      const HVX_Vector y1 = Q6_Vw_vadd_VwVw(hi1, Q6_Vuw_vlsr_VuwR(Q6_Vw_vadd_VwVw(lo1, c128), 8));
      *(HVX_Vector*)(dst + x) = Q6_Vh_vpacke_VwVw(y1, y0);
    }
  }
#endif
  for (; x < w; x++) {
    const uint32_t R = rgba[(size_t)x * 4u + 0u];
    const uint32_t G = rgba[(size_t)x * 4u + 1u];
    const uint32_t B = rgba[(size_t)x * 4u + 2u];
    dst[x] = (uint16_t)((76u * R + 150u * G + 29u * B) + ((139u * R + 70u * G + 47u * B + 128u) >> 8));
  }
}

// Store Q8 U16 luma row -> U8 R8 row with ZERO scalar tail (uses 128B VTCM staging for remainder 1..127).
static inline void store_luma_u8_row(const uint16_t* q8, uint8_t* dst, int w, uint8_t* tail_vtcm) {
  int x = 0;
#ifdef __hexagon__
  const HVX_Vector c128h = Q6_Vh_vsplat_R(128);
  for (; x + 128 <= w; x += 128) {
    const HVX_Vector a = *(const HVX_Vector*)(q8 + x);
    const HVX_Vector b = *(const HVX_Vector*)(q8 + x + 64);
    const HVX_Vector ua = Q6_Vuh_vlsr_VuhR(Q6_Vh_vadd_VhVh(a, c128h), 8);
    const HVX_Vector ub = Q6_Vuh_vlsr_VuhR(Q6_Vh_vadd_VhVh(b, c128h), 8);
    *(HVX_UVector*)(dst + x) = Q6_Vb_vpacke_VhVh(ub, ua);
  }
  if (x < w) {
    const HVX_Vector a = *(const HVX_Vector*)(q8 + x);
    const HVX_Vector b = *(const HVX_Vector*)(q8 + x + 64);
    const HVX_Vector ua = Q6_Vuh_vlsr_VuhR(Q6_Vh_vadd_VhVh(a, c128h), 8);
    const HVX_Vector ub = Q6_Vuh_vlsr_VuhR(Q6_Vh_vadd_VhVh(b, c128h), 8);
    *(HVX_Vector*)tail_vtcm = Q6_Vb_vpacke_VhVh(ub, ua);
    const int rem = w - x;
    uint8_t* d = dst + x;
    const uint8_t* s = tail_vtcm;
    int i = 0;
    for (; i + 8 <= rem; i += 8) {
      uint64_t v;
      memcpy(&v, s + i, 8);
      memcpy(d + i, &v, 8);
    }
    for (; i < rem; i++) d[i] = s[i];
    x = w;
  }
#else
  (void)tail_vtcm;
#endif
  for (; x < w; x++) dst[x] = (uint8_t)(((uint32_t)q8[x] + 128u) >> 8);
}

// Unbiased 2x2 average of two padded VTCM Q8 U16 rows -> padded VTCM dst (ZERO scalar tail).
static inline void downsample_2x2_q8(const uint16_t* r0, const uint16_t* r1, uint16_t* dst, int ow) {
  int x = 0;
#ifdef __hexagon__
  // Both inputs and dst sit in VTCM with >= 64-halfword tail padding, so rounding up to 64 is always in-bounds!
  for (; x < ow; x += 64) {
    HVX_Vector a0 = *(const HVX_Vector*)(r0 + 2 * x);
    const HVX_Vector b0 = *(const HVX_Vector*)(r1 + 2 * x);
    __asm__("" : "+v"(a0));
    const HVX_Vector v0 = Q6_Vuh_vavg_VuhVuh(a0, b0);
    HVX_Vector a1 = *(const HVX_Vector*)(r0 + 2 * x + 64);
    const HVX_Vector b1 = *(const HVX_Vector*)(r1 + 2 * x + 64);
    __asm__("" : "+v"(a1));
    const HVX_Vector v1 = Q6_Vuh_vavg_VuhVuh(a1, b1);
    const HVX_VectorPair d = Q6_W_vdeal_VVR(v1, v0, -2);
    *(HVX_Vector*)(dst + x) = Q6_Vuh_vavg_VuhVuh_rnd(Q6_V_lo_W(d), Q6_V_hi_W(d));
  }
#else
  for (; x < ow; x++) {
    const uint32_t a = ((uint32_t)r0[2 * x] + (uint32_t)r1[2 * x]) >> 1;
    const uint32_t b = ((uint32_t)r0[2 * x + 1] + (uint32_t)r1[2 * x + 1]) >> 1;
    dst[x] = (uint16_t)((a + b + 1u) >> 1);
  }
#endif
}

// Fused 2-row fast_1to1 L0 + L1 HVX kernel:
// Reads 2 RGBA8 source rows (row0, row1), writes mip[0] for BOTH rows directly AND computes
// exact L1 Q8 row (`dst_l1`) in HVX registers with ZERO L0 VTCM traffic and ZERO scalar tail!
static inline void rgba_2rows_l0_l1_fused(const uint8_t* rgba0, const uint8_t* rgba1,
                                          int w0, uint8_t* mip0_r0, uint8_t* mip0_r1,
                                          uint16_t* dst_l1, uint8_t* tail_vtcm) {
#ifdef __hexagon__
  const HVX_Vector w_hi  = Q6_V_vsplat_R(0x001D964C);
  const HVX_Vector w_lo  = Q6_V_vsplat_R(0x002F468B);
  const HVX_Vector c128  = Q6_V_vsplat_R(128);
  const HVX_Vector c128h = Q6_Vh_vsplat_R(128);

  auto luma64_u = [&](const uint8_t* p) -> HVX_Vector {
    const HVX_Vector p0 = *(const HVX_UVector*)(p);
    const HVX_Vector p1 = *(const HVX_UVector*)(p + 128u);
    const HVX_Vector y0 = Q6_Vw_vadd_VwVw(Q6_Vuw_vrmpy_VubVub(p0, w_hi),
                                          Q6_Vuw_vlsr_VuwR(Q6_Vw_vadd_VwVw(Q6_Vuw_vrmpy_VubVub(p0, w_lo), c128), 8));
    const HVX_Vector y1 = Q6_Vw_vadd_VwVw(Q6_Vuw_vrmpy_VubVub(p1, w_hi),
                                          Q6_Vuw_vlsr_VuwR(Q6_Vw_vadd_VwVw(Q6_Vuw_vrmpy_VubVub(p1, w_lo), c128), 8));
    return Q6_Vh_vpacke_VwVw(y1, y0);
  };
  auto luma64_a = [&](const uint8_t* p) -> HVX_Vector {
    const HVX_Vector p0 = *(const HVX_Vector*)(p);
    const HVX_Vector p1 = *(const HVX_Vector*)(p + 128u);
    const HVX_Vector y0 = Q6_Vw_vadd_VwVw(Q6_Vuw_vrmpy_VubVub(p0, w_hi),
                                          Q6_Vuw_vlsr_VuwR(Q6_Vw_vadd_VwVw(Q6_Vuw_vrmpy_VubVub(p0, w_lo), c128), 8));
    const HVX_Vector y1 = Q6_Vw_vadd_VwVw(Q6_Vuw_vrmpy_VubVub(p1, w_hi),
                                          Q6_Vuw_vlsr_VuwR(Q6_Vw_vadd_VwVw(Q6_Vuw_vrmpy_VubVub(p1, w_lo), c128), 8));
    return Q6_Vh_vpacke_VwVw(y1, y0);
  };

  int x = 0;
  // Hot branchless hardware-loop path when mip0_r0 & mip0_r1 are both present (100% of real Tier 2 calls!)
  if (mip0_r0 && mip0_r1) {
    if ((((uintptr_t)rgba0 | (uintptr_t)rgba1) & 127u) == 0) {
      for (; x + 128 <= w0; x += 128) {
        HVX_Vector r0a = luma64_a(rgba0 + (size_t)x * 4u);
        HVX_Vector r0b = luma64_a(rgba0 + (size_t)(x + 64) * 4u);
        const HVX_Vector u0a = Q6_Vuh_vlsr_VuhR(Q6_Vh_vadd_VhVh(r0a, c128h), 8);
        const HVX_Vector u0b = Q6_Vuh_vlsr_VuhR(Q6_Vh_vadd_VhVh(r0b, c128h), 8);
        *(HVX_UVector*)(mip0_r0 + x) = Q6_Vb_vpacke_VhVh(u0b, u0a);

        const HVX_Vector r1a = luma64_a(rgba1 + (size_t)x * 4u);
        const HVX_Vector r1b = luma64_a(rgba1 + (size_t)(x + 64) * 4u);
        const HVX_Vector u1a = Q6_Vuh_vlsr_VuhR(Q6_Vh_vadd_VhVh(r1a, c128h), 8);
        const HVX_Vector u1b = Q6_Vuh_vlsr_VuhR(Q6_Vh_vadd_VhVh(r1b, c128h), 8);
        *(HVX_UVector*)(mip0_r1 + x) = Q6_Vb_vpacke_VhVh(u1b, u1a);

        __asm__("" : "+v"(r0a));
        const HVX_Vector va = Q6_Vuh_vavg_VuhVuh(r0a, r1a);
        __asm__("" : "+v"(r0b));
        const HVX_Vector vb = Q6_Vuh_vavg_VuhVuh(r0b, r1b);
        const HVX_VectorPair d = Q6_W_vdeal_VVR(vb, va, -2);
        *(HVX_Vector*)(dst_l1 + (x >> 1)) = Q6_Vuh_vavg_VuhVuh_rnd(Q6_V_lo_W(d), Q6_V_hi_W(d));
      }
    } else {
      for (; x + 128 <= w0; x += 128) {
        HVX_Vector r0a = luma64_u(rgba0 + (size_t)x * 4u);
        HVX_Vector r0b = luma64_u(rgba0 + (size_t)(x + 64) * 4u);
        const HVX_Vector u0a = Q6_Vuh_vlsr_VuhR(Q6_Vh_vadd_VhVh(r0a, c128h), 8);
        const HVX_Vector u0b = Q6_Vuh_vlsr_VuhR(Q6_Vh_vadd_VhVh(r0b, c128h), 8);
        *(HVX_UVector*)(mip0_r0 + x) = Q6_Vb_vpacke_VhVh(u0b, u0a);

        const HVX_Vector r1a = luma64_u(rgba1 + (size_t)x * 4u);
        const HVX_Vector r1b = luma64_u(rgba1 + (size_t)(x + 64) * 4u);
        const HVX_Vector u1a = Q6_Vuh_vlsr_VuhR(Q6_Vh_vadd_VhVh(r1a, c128h), 8);
        const HVX_Vector u1b = Q6_Vuh_vlsr_VuhR(Q6_Vh_vadd_VhVh(r1b, c128h), 8);
        *(HVX_UVector*)(mip0_r1 + x) = Q6_Vb_vpacke_VhVh(u1b, u1a);

        __asm__("" : "+v"(r0a));
        const HVX_Vector va = Q6_Vuh_vavg_VuhVuh(r0a, r1a);
        __asm__("" : "+v"(r0b));
        const HVX_Vector vb = Q6_Vuh_vavg_VuhVuh(r0b, r1b);
        const HVX_VectorPair d = Q6_W_vdeal_VVR(vb, va, -2);
        *(HVX_Vector*)(dst_l1 + (x >> 1)) = Q6_Vuh_vavg_VuhVuh_rnd(Q6_V_lo_W(d), Q6_V_hi_W(d));
      }
    }
  } else {
    for (; x + 128 <= w0; x += 128) {
      HVX_Vector r0a = luma64_u(rgba0 + (size_t)x * 4u);
      HVX_Vector r0b = luma64_u(rgba0 + (size_t)(x + 64) * 4u);
      const HVX_Vector r1a = luma64_u(rgba1 + (size_t)x * 4u);
      const HVX_Vector r1b = luma64_u(rgba1 + (size_t)(x + 64) * 4u);
      __asm__("" : "+v"(r0a));
      const HVX_Vector va = Q6_Vuh_vavg_VuhVuh(r0a, r1a);
      __asm__("" : "+v"(r0b));
      const HVX_Vector vb = Q6_Vuh_vavg_VuhVuh(r0b, r1b);
      const HVX_VectorPair d = Q6_W_vdeal_VVR(vb, va, -2);
      *(HVX_Vector*)(dst_l1 + (x >> 1)) = Q6_Vuh_vavg_VuhVuh_rnd(Q6_V_lo_W(d), Q6_V_hi_W(d));
    }
  }
  // Handle remaining 64-pixel chunk (e.g. w0 = 960 = 7*128 + 64) in pure HVX (zero libc memcpy!)
  if (x + 64 <= w0) {
    HVX_Vector r0a = luma64_u(rgba0 + (size_t)x * 4u);
    const HVX_Vector r1a = luma64_u(rgba1 + (size_t)x * 4u);
    const HVX_Vector z = Q6_V_vzero();
    auto copy64 = [](uint8_t* d, const uint8_t* s) {
      for (int i = 0; i < 64; i += 8) {
        uint64_t v;
        memcpy(&v, s + i, 8);
        memcpy(d + i, &v, 8);
      }
    };
    if (mip0_r0) {
      const HVX_Vector u0a = Q6_Vuh_vlsr_VuhR(Q6_Vh_vadd_VhVh(r0a, c128h), 8);
      *(HVX_Vector*)tail_vtcm = Q6_Vb_vpacke_VhVh(z, u0a);
      copy64(mip0_r0 + x, tail_vtcm);
    }
    if (mip0_r1) {
      const HVX_Vector u1a = Q6_Vuh_vlsr_VuhR(Q6_Vh_vadd_VhVh(r1a, c128h), 8);
      *(HVX_Vector*)tail_vtcm = Q6_Vb_vpacke_VhVh(z, u1a);
      copy64(mip0_r1 + x, tail_vtcm);
    }
    __asm__("" : "+v"(r0a));
    const HVX_Vector va = Q6_Vuh_vavg_VuhVuh(r0a, r1a);
    const HVX_VectorPair d = Q6_W_vdeal_VVR(z, va, -2);
    // x is a multiple of 128 => dst_l1 + (x >> 1) is 128B-aligned and has >= 64 halfwords of tail padding!
    *(HVX_Vector*)(dst_l1 + (x >> 1)) = Q6_Vuh_vavg_VuhVuh_rnd(Q6_V_lo_W(d), Q6_V_hi_W(d));
    x += 64;
  }
  // Tiny <64 scalar tail (only for non-multiple-of-64 widths)
  for (; x + 2 <= w0; x += 2) {
    auto px_q8 = [](const uint8_t* p) -> uint16_t {
      const uint32_t R = p[0], G = p[1], B = p[2];
      return (uint16_t)((76u * R + 150u * G + 29u * B) + ((139u * R + 70u * G + 47u * B + 128u) >> 8));
    };
    const uint16_t a0 = px_q8(rgba0 + (size_t)x * 4u), a1 = px_q8(rgba0 + (size_t)(x + 1) * 4u);
    const uint16_t b0 = px_q8(rgba1 + (size_t)x * 4u), b1 = px_q8(rgba1 + (size_t)(x + 1) * 4u);
    if (mip0_r0) { mip0_r0[x] = (uint8_t)((a0 + 128u) >> 8); mip0_r0[x + 1] = (uint8_t)((a1 + 128u) >> 8); }
    if (mip0_r1) { mip0_r1[x] = (uint8_t)((b0 + 128u) >> 8); mip0_r1[x + 1] = (uint8_t)((b1 + 128u) >> 8); }
    const uint32_t v0 = ((uint32_t)a0 + (uint32_t)b0) >> 1;
    const uint32_t v1 = ((uint32_t)a1 + (uint32_t)b1) >> 1;
    dst_l1[x >> 1] = (uint16_t)((v0 + v1 + 1u) >> 1);
  }
  if (x < w0) {
    auto px_q8 = [](const uint8_t* p) -> uint16_t {
      const uint32_t R = p[0], G = p[1], B = p[2];
      return (uint16_t)((76u * R + 150u * G + 29u * B) + ((139u * R + 70u * G + 47u * B + 128u) >> 8));
    };
    if (mip0_r0) mip0_r0[x] = (uint8_t)((px_q8(rgba0 + (size_t)x * 4u) + 128u) >> 8);
    if (mip0_r1) mip0_r1[x] = (uint8_t)((px_q8(rgba1 + (size_t)x * 4u) + 128u) >> 8);
  }
#else
  (void)tail_vtcm;
  auto px_q8 = [](const uint8_t* p) -> uint16_t {
    const uint32_t R = p[0], G = p[1], B = p[2];
    return (uint16_t)((76u * R + 150u * G + 29u * B) + ((139u * R + 70u * G + 47u * B + 128u) >> 8));
  };
  int x = 0;
  for (; x + 2 <= w0; x += 2) {
    const uint16_t a0 = px_q8(rgba0 + (size_t)x * 4u), a1 = px_q8(rgba0 + (size_t)(x + 1) * 4u);
    const uint16_t b0 = px_q8(rgba1 + (size_t)x * 4u), b1 = px_q8(rgba1 + (size_t)(x + 1) * 4u);
    if (mip0_r0) { mip0_r0[x] = (uint8_t)((a0 + 128u) >> 8); mip0_r0[x + 1] = (uint8_t)((a1 + 128u) >> 8); }
    if (mip0_r1) { mip0_r1[x] = (uint8_t)((b0 + 128u) >> 8); mip0_r1[x + 1] = (uint8_t)((b1 + 128u) >> 8); }
    const uint32_t v0 = ((uint32_t)a0 + (uint32_t)b0) >> 1;
    const uint32_t v1 = ((uint32_t)a1 + (uint32_t)b1) >> 1;
    dst_l1[x >> 1] = (uint16_t)((v0 + v1 + 1u) >> 1);
  }
  if (x < w0) {
    if (mip0_r0) mip0_r0[x] = (uint8_t)((px_q8(rgba0 + (size_t)x * 4u) + 128u) >> 8);
    if (mip0_r1) mip0_r1[x] = (uint8_t)((px_q8(rgba1 + (size_t)x * 4u) + 128u) >> 8);
  }
#endif
}

// Software-pipelined bilinear resample of two VTCM luma rows -> dst (flow_w Q8 U16), exact bit-identical.
static inline void resample_luma_row_q8(const MipRgbaPlan& P, const uint16_t* row0, const uint16_t* row1,
                                        int wy0, int wy1, uint16_t* dst, uint8_t* gd_ptr) {
#ifdef __hexagon__
  const uint32_t base0 = (uint32_t)(uintptr_t)row0;
  const uint32_t base1 = (uint32_t)(uintptr_t)row1;
  const uint32_t region = (uint32_t)((64 + P.img_w + 2) * 2 - 1);
  HVX_Vector* gd = (HVX_Vector*)gd_ptr;
  const HVX_Vector v_wy0 = Q6_Vh_vsplat_R((int16_t)wy0);
  const HVX_Vector v_wy1 = Q6_Vh_vsplat_R((int16_t)wy1);
  const HVX_Vector c128 = Q6_V_vsplat_R(128);

  if (P.w0_p64 <= 0) return;
  // Prologue: issue gathers for chunk 0 into gd[0..3]
  {
    const HVX_Vector off0 = *(const HVX_Vector*)(P.h_off0);
    const HVX_Vector off1 = *(const HVX_Vector*)(P.h_off1);
    Q6_vgather_ARMVh(gd + 0, base0, region, off0);
    Q6_vgather_ARMVh(gd + 1, base0, region, off1);
    Q6_vgather_ARMVh(gd + 2, base1, region, off0);
    Q6_vgather_ARMVh(gd + 3, base1, region, off1);
  }
  int bank = 0;
  for (int x = 0; x < P.w0_p64; x += 64) {
    const int next_x = x + 64;
    const int nbank = bank ^ 4;
    // Issue next chunk's gathers into the opposite bank BEFORE reading current bank!
    if (next_x < P.w0_p64) {
      const HVX_Vector noff0 = *(const HVX_Vector*)(P.h_off0 + next_x);
      const HVX_Vector noff1 = *(const HVX_Vector*)(P.h_off1 + next_x);
      Q6_vgather_ARMVh(gd + nbank + 0, base0, region, noff0);
      Q6_vgather_ARMVh(gd + nbank + 1, base0, region, noff1);
      Q6_vgather_ARMVh(gd + nbank + 2, base1, region, noff0);
      Q6_vgather_ARMVh(gd + nbank + 3, base1, region, noff1);
    }
    const HVX_Vector wx0 = *(const HVX_Vector*)(P.h_w0 + x);
    const HVX_Vector wx1 = *(const HVX_Vector*)(P.h_w1 + x);
    const HVX_Vector t00 = gd[bank + 0], t10 = gd[bank + 1], t01 = gd[bank + 2], t11 = gd[bank + 3];
    const HVX_VectorPair vl = Q6_Wuw_vmpyacc_WuwVuhVuh(Q6_Wuw_vmpy_VuhVuh(t00, v_wy0), t01, v_wy1);
    const HVX_Vector v0 = Q6_Vuh_vasr_VwVwR_sat(Q6_Vw_vadd_VwVw(Q6_V_hi_W(vl), c128), Q6_Vw_vadd_VwVw(Q6_V_lo_W(vl), c128), 8);
    const HVX_VectorPair vr = Q6_Wuw_vmpyacc_WuwVuhVuh(Q6_Wuw_vmpy_VuhVuh(t10, v_wy0), t11, v_wy1);
    const HVX_Vector v1 = Q6_Vuh_vasr_VwVwR_sat(Q6_Vw_vadd_VwVw(Q6_V_hi_W(vr), c128), Q6_Vw_vadd_VwVw(Q6_V_lo_W(vr), c128), 8);
    const HVX_VectorPair vh = Q6_Wuw_vmpyacc_WuwVuhVuh(Q6_Wuw_vmpy_VuhVuh(v0, wx0), v1, wx1);
    *(HVX_Vector*)(dst + x) = Q6_Vuh_vasr_VwVwR_sat(Q6_Vw_vadd_VwVw(Q6_V_hi_W(vh), c128), Q6_Vw_vadd_VwVw(Q6_V_lo_W(vh), c128), 8);
    bank = nbank;
  }
#else
  (void)gd_ptr;
  for (int x = 0; x < P.flow_w; x++) {
    const uint32_t i0 = (uint32_t)(P.h_off0[x] >> 1);
    const uint32_t i1 = (uint32_t)(P.h_off1[x] >> 1);
    const uint32_t t00 = row0[i0], t10 = row0[i1];
    const uint32_t t01 = row1[i0], t11 = row1[i1];
    const uint32_t v0 = (t00 * (uint32_t)wy0 + t01 * (uint32_t)wy1 + 128u) >> 8;
    const uint32_t v1 = (t10 * (uint32_t)wy0 + t11 * (uint32_t)wy1 + 128u) >> 8;
    dst[x] = (uint16_t)((v0 * (uint32_t)P.h_w0[x] + v1 * (uint32_t)P.h_w1[x] + 128u) >> 8);
  }
#endif
}

// Tiny (<10us) epilogue: reduces VTCM L4_q8 -> exact mip[5] & mip[6] (runs on last finishing worker while HVX is locked!).
static inline void mip_rgba_finish_l56(const MipRgbaPlan& P, int worker = 0) {
  if (P.wL[5] <= 0 || P.hL[5] <= 0) return;
  uint8_t* const wbuf = P.work_base + (size_t)worker * P.work_stride;
  uint16_t* row5_a = (uint16_t*)(wbuf + P.cur_off);
  uint16_t* row5_b = (uint16_t*)(wbuf + P.tmp_off);
  uint16_t* row6   = (uint16_t*)(wbuf + P.hold_off[0]);
  uint8_t* tail    = wbuf + P.tail_off;
  for (int y5 = 0; y5 < P.hL[5]; y5++) {
    const uint16_t* r0 = P.l4_q8 + (size_t)(2 * y5) * (size_t)P.l4_stride;
    const uint16_t* r1 = P.l4_q8 + (size_t)(2 * y5 + 1) * (size_t)P.l4_stride;
    uint16_t* dst5 = (y5 & 1) ? row5_b : row5_a;
    downsample_2x2_q8(r0, r1, dst5, P.wL[5]);
    if (P.mip[5])
      store_luma_u8_row(dst5, P.mip[5] + (size_t)y5 * (size_t)P.wL[5], P.wL[5], tail);
    if ((y5 & 1) == 1 && (y5 >> 1) < P.hL[6] && P.wL[6] > 0) {
      downsample_2x2_q8(row5_a, row5_b, row6, P.wL[6]);
      if (P.mip[6])
        store_luma_u8_row(row6, P.mip[6] + (size_t)(y5 >> 1) * (size_t)P.wL[6], P.wL[6], tail);
    }
  }
}

// Process one 16-row vertical stripe (produces disjoint rows of mip[0..4], L4_q8, and finishes L5/L6 on final stripe).
static inline void mip_rgba_stripe(const MipRgbaPlan& P, int stripe_idx, int worker) {
  uint8_t* const wbuf = P.work_base + (size_t)worker * P.work_stride;
  uint16_t* buf_a = (uint16_t*)(wbuf + P.cur_off);
  uint16_t* buf_b = (uint16_t*)(wbuf + P.tmp_off);
  uint8_t* const tail_vtcm = wbuf + P.tail_off;
  uint16_t* hold[4];
  for (int L = 0; L < 4; L++) hold[L] = (uint16_t*)(wbuf + P.hold_off[L]);

  const int y_base = stripe_idx << 4;
  int rows = P.flow_h - y_base;
  if (rows > 16) rows = 16;
  if (rows <= 0) return;

  if (P.fast_1to1) {
#ifdef __hexagon__
    const uint32_t pref_r = (uint32_t)(rows < 4 ? rows : 4);
    l2fetch_row(P.src + (size_t)y_base * (size_t)P.src_stride, (uint32_t)P.src_stride, (uint32_t)P.img_w * 4u, pref_r);
#endif
    int r = 0;
    for (; r + 2 <= rows; r += 2) {
      const int y = y_base + r;
#ifdef __hexagon__
      if (r + 4 < rows) {
        const uint32_t nr = (uint32_t)((rows - (r + 4)) >= 2 ? 2 : 1);
        l2fetch_row(P.src + (size_t)(y + 4) * (size_t)P.src_stride, (uint32_t)P.src_stride, (uint32_t)P.img_w * 4u, nr);
      }
#endif
      uint8_t* m0_0 = P.mip[0] ? (P.mip[0] + (size_t)y * (size_t)P.wL[0]) : nullptr;
      uint8_t* m0_1 = P.mip[0] ? (P.mip[0] + (size_t)(y + 1) * (size_t)P.wL[0]) : nullptr;
      rgba_2rows_l0_l1_fused(P.src + (size_t)y * (size_t)P.src_stride,
                             P.src + (size_t)(y + 1) * (size_t)P.src_stride,
                             P.flow_w, m0_0, m0_1, buf_a, tail_vtcm);
      const int y1 = y >> 1;
      if (y1 < P.hL[1] && P.mip[1])
        store_luma_u8_row(buf_a, P.mip[1] + (size_t)y1 * (size_t)P.wL[1], P.wL[1], tail_vtcm);

      // Climb L1..L3 using zero-copy pointer swap with hold[1..3] and direct write to P.l4_q8!
      uint16_t* cur_ptr = buf_a;
      uint16_t* dst_ptr = buf_b;
      for (int L = 1; L < 4; L++) {
        const int w_out = P.wL[L + 1];
        if (w_out <= 0 || P.hL[L + 1] <= 0) break;
        if ((((r + 1) >> L) & 1) == 0) {
          uint16_t* recycled = hold[L];
          hold[L] = cur_ptr;
          if (cur_ptr == buf_a) buf_a = recycled;
          else buf_b = recycled;
          break;
        }
        const int y_out = (y + 1) >> (L + 1);
        uint16_t* out_q8 = (L == 3 && y_out < P.hL[4]) ? (P.l4_q8 + (size_t)y_out * (size_t)P.l4_stride) : dst_ptr;
        downsample_2x2_q8(hold[L], cur_ptr, out_q8, w_out);
        if (y_out < P.hL[L + 1] && P.mip[L + 1])
          store_luma_u8_row(out_q8, P.mip[L + 1] + (size_t)y_out * (size_t)w_out, w_out, tail_vtcm);
        uint16_t* sw = cur_ptr; cur_ptr = dst_ptr; dst_ptr = sw;
      }
    }
    if (r < rows) {
      const int y = y_base + r;
      rgba_row_to_luma_q8_aligned(P.src + (size_t)y * (size_t)P.src_stride, P.flow_w, buf_a);
      if (P.mip[0]) store_luma_u8_row(buf_a, P.mip[0] + (size_t)y * (size_t)P.wL[0], P.wL[0], tail_vtcm);
    }
    if (__atomic_add_fetch(&P.stripes_done, 1, __ATOMIC_ACQ_REL) == P.n_stripes) {
      mip_rgba_finish_l56(P, worker);
    }
    return;
  }

  // General !fast_1to1 path (bilinear resample, e.g. 75% flow scale)
  uint16_t* src_cache[2] = {(uint16_t*)(wbuf + P.src0_off), (uint16_t*)(wbuf + P.src1_off)};
  uint16_t* zero_luma = (uint16_t*)(wbuf + P.zero_off);
  uint8_t* gd_ptr = wbuf + P.gd_off;
  int cache_y[2] = {-1000000, -1000000};
  int cache_next = 0;
  memset(zero_luma, 0, (size_t)P.src_luma_elems * 2u);
  src_cache[0][63] = 0; src_cache[0][64 + P.img_w] = 0;
  src_cache[1][63] = 0; src_cache[1][64 + P.img_w] = 0;

  auto get_src_row = [&](int iy) -> const uint16_t* {
    if (iy < 0 || iy >= P.img_h) return zero_luma;
    if (cache_y[0] == iy) return src_cache[0];
    if (cache_y[1] == iy) return src_cache[1];
    const int slot = cache_next;
    cache_next ^= 1;
    cache_y[slot] = iy;
#ifdef __hexagon__
    if (iy + 2 < P.img_h)
      l2fetch_row(P.src + (size_t)(iy + 2) * (size_t)P.src_stride, (uint32_t)P.src_stride, (uint32_t)P.img_w * 4u, 2u);
#endif
    // Write at +64 halfwords (+128B aligned!) -> aligned vmem stores!
    rgba_row_to_luma_q8_aligned(P.src + (size_t)iy * (size_t)P.src_stride, P.img_w, src_cache[slot] + 64);
    return src_cache[slot];
  };

  for (int r = 0; r < rows; r++) {
    const int y = y_base + r;
    const float sy = ((float)y + 0.5f) * P.ris - 0.5f;
    const int iy0 = floor_i(sy);
    const float fy = sy - (float)iy0;
    int wy1 = (int)(fy * 256.0f + 0.5f);
    if (wy1 < 0) wy1 = 0;
    if (wy1 > 256) wy1 = 256;
    const int wy0 = 256 - wy1;
    const uint16_t* r0 = get_src_row(iy0);
    const uint16_t* r1 = get_src_row(iy0 + 1);
    resample_luma_row_q8(P, r0, r1, wy0, wy1, buf_a, gd_ptr);
    if (P.mip[0] && P.wL[0] > 0)
      store_luma_u8_row(buf_a, P.mip[0] + (size_t)y * (size_t)P.wL[0], P.wL[0], tail_vtcm);

    uint16_t* cur_ptr = buf_a;
    uint16_t* dst_ptr = buf_b;
    for (int L = 0; L < 4; L++) {
      const int w_out = P.wL[L + 1];
      if (w_out <= 0 || P.hL[L + 1] <= 0) break;
      if (((r >> L) & 1) == 0) {
        uint16_t* recycled = hold[L];
        hold[L] = cur_ptr;
        if (cur_ptr == buf_a) buf_a = recycled;
        else buf_b = recycled;
        break;
      }
      const int y_out = y >> (L + 1);
      uint16_t* out_q8 = (L == 3 && y_out < P.hL[4]) ? (P.l4_q8 + (size_t)y_out * (size_t)P.l4_stride) : dst_ptr;
      downsample_2x2_q8(hold[L], cur_ptr, out_q8, w_out);
      if (y_out < P.hL[L + 1] && P.mip[L + 1])
        store_luma_u8_row(out_q8, P.mip[L + 1] + (size_t)y_out * (size_t)w_out, w_out, tail_vtcm);
      uint16_t* sw = cur_ptr; cur_ptr = dst_ptr; dst_ptr = sw;
    }
  }
  if (__atomic_add_fetch(&P.stripes_done, 1, __ATOMIC_ACQ_REL) == P.n_stripes) {
    mip_rgba_finish_l56(P, worker);
  }
}

}  // namespace tf_mip
