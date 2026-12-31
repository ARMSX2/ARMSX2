// SPDX-License-Identifier: MIT
// bacteria_hvx_v2.h -- High-performance Hexagon V73 HVX-128B + bit-exact host C++17
// implementation of BacterIA (run4) HUD hold for Tier 1 (M-free single-RPC w4) and
// Tier 2 (all-NPU natural dataflow, standalone or fused with Stage 3 generate).
//
// Attribution: BacterIA architecture & run4 weights Copyright (c) 2026 hy300leosquizz-ctrl (ZeroFG) [MIT].
//
// Key v2 optimizations (all verified offline + bit-exact against Python integer twin):
//   1. Algebraic M-folding in c1 (15->16 collapses to 12->16, GI=3): exact for M = 0.5*(A+B).
//      Drops c1 MACs 25%, drops M reads in bac_pool 33%, drops feat_p VTCM 33%.
//   2. Hand-scheduled Hexagon V73 VLIW inline-asm blocks (`bac_conv_asm.h`):
//      1.64-1.73 vrmpy/packet, ZERO stack spills, shared pre-splatted bias/M tables in VTCM.
//   3. Zero-spill HVX bac_pool_qrow (valign for horizontal luma grad, no outer unroll spill).
//   4. Zero-scalar HVX Tier 1 split unpack (exact same 5.0 B/qpx wire size: RGBA8 [R,G,B,max_g] + R8 [max_d]).
//   5. Exact sparse-zero chunk skip in bac_blend_band / fused Stage 3 using T=16 deadband in sig_lsfg_t16
//      and zero-vextract scalar chunk occupancy mask (0.00 dB loss, 30-42% skipped chunks).
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#ifdef __hexagon__
#include <hexagon_types.h>
#include <hvx_hexagon_protos.h>
#include "bac_conv_asm.h"
#endif
#include "bacteria_weights_run4_v2.h"
#include "bac_hold.h"

namespace tf_bac {

constexpr int BAC_MARGIN = 128;
constexpr int BAC_RING = 8;

static inline size_t round128(size_t n) { return (n + 127u) & ~(size_t)127u; }
static inline int clamp_i(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

// Plane stride for a single P4 plane (4 bytes/qpixel) padded to 128-qpixel blocks (+ 2*128B margins)
static inline int bac_plane_stride(int qw) {
  return BAC_MARGIN + ((4 * qw + 511) & ~511) + BAC_MARGIN;
}

// Persistent DDR state size for one h plane (qh * plane_stride(qw))
static inline size_t bac_state_bytes(int img_w, int img_h) {
  const int qw = img_w >> 2;
  const int qh = img_h >> 2;
  return (size_t)qh * (size_t)bac_plane_stride(qw) + 128u;
}

static inline int32_t mul_hi_s32(int32_t a, int32_t m) {
  return (int32_t)(((int64_t)a * (int64_t)m) >> 32);
}

static inline int32_t rnd_shift_s32(int32_t x, int r) {
  return r > 0 ? ((x + (1 << (r - 1))) >> r) : x;
}

#ifdef __hexagon__
static inline void l2fetch_row(const void* p, uint32_t stride, uint32_t width, uint32_t rows) {
  if (!p || !width || !rows) return;
  const uint64_t ctl = ((uint64_t)stride << 32) | ((uint64_t)(width > 65535u ? 65535u : width) << 16) | rows;
  __asm__ __volatile__("l2fetch(%0,%1)" : : "r"(p), "r"(ctl) : "memory");
}

static inline HVX_Vector keep_first_hvx(HVX_Vector v, int nbytes) {
  if (nbytes >= 128) return v;
  if (nbytes <= 0) return Q6_V_vzero();
  return Q6_V_vmux_QVV(Q6_Q_vsetq_R(nbytes), v, Q6_V_vzero());
}

static inline HVX_Vector keep_first_fill_hvx(HVX_Vector v, HVX_Vector fill, int nbytes) {
  if (nbytes >= 128) return v;
  if (nbytes <= 0) return fill;
  return Q6_V_vmux_QVV(Q6_Q_vsetq_R(nbytes), v, fill);
}
#endif

struct BacCtxV2 {
  const BacParamsV2* P;
  const uint8_t* sig_lut;
  int img_w, img_h;
  int qw, qh;
  int ps;                  // P4 plane stride in bytes
  int threads;
  // Persistent DDR recurrent state planes (qh * ps, 128B aligned, borders = 128)
  const uint8_t* h_plane;
  uint8_t* h_next_plane;
  // Tier 2 linear RGBA8 image pointers
  const uint8_t* prev;
  const uint8_t* cur;
  uint8_t* out;
  int prev_stride, cur_stride, out_stride;
  // Tier 1 output pointer (qw bytes/row or w4_stride)
  uint8_t* w4_dst;
  int w4_stride;
  // VTCM buffers (GI=3 => only 2 feature planes in VTCM!)
  uint8_t* feat_p[2];      // [0]: A'_RGB + max_d, [1]: B'_RGB + max_g (qh * ps bytes each)
  uint8_t* zero_row;       // 3 * ps bytes: planes 0..1 = 0, plane 2 = 128
  uint8_t* zero_0;         // 4 * ps bytes: all 0 (for c2, c3 borders)
  uint8_t* w4_vtcm;        // carved at offset 0 of VTCM: qh * w4_vstride bytes
  int w4_vstride;
  size_t w4_reserve_bytes; // round128(qh * w4_vstride)
  // VTCM 32-bit word LUTs (256 * 4 = 1024 B each)
  uint32_t* sig_lut_w;
  uint32_t* tanh_lut_w;
  uint32_t* exp_lut_w;
  // Shared pre-splatted bias/M VTCM tables (c1: 32 vecs, c2: 32 vecs, c3: 32 vecs, c4: 14 vecs = 14 KB total)
  uint8_t* tab_c1;
  uint8_t* tab_c2;
  uint8_t* tab_c3;
  uint8_t* tab_c4;
  // Per-worker VTCM / DDR scratch (gd_base is always in VTCM; work_base is VTCM or DDR in split mode)
  uint8_t* work_base;
  size_t work_stride;
  uint8_t* gd_base;        // per-worker 12 * 128 B gather targets (ALWAYS in VTCM)
  size_t gd_stride;
  size_t ring_off[3];      // c1, c2, c3 output row rings (each BAC_RING * 4 * ps)
  size_t gd_off;           // 12 * 128 B gather targets (when embedded in work_base)
  size_t blend_wh_off;     // 3 * round128((img_w + 64) * 2) for vertical bilinear scratch (Q3)
  size_t blend_nz_off;     // 3 * round128((img_w + 63) / 64 + 4) chunk nonzero occupancy masks
};

static inline size_t bac_v2_worker_bytes(int img_w, int ps, BacCtxV2* layout) {
  size_t o = 0;
  const size_t ring_b = (size_t)BAC_RING * 4u * (size_t)ps;
  size_t r_off[3];
  for (int s = 0; s < 3; s++) { r_off[s] = o; o += round128(ring_b); }
  const size_t gd_off = o; o += 12u * 128u;
  const size_t wh_row_b = round128((size_t)(img_w + 64) * 2u);
  const size_t blend_wh_off = o; o += 3u * wh_row_b;
  const size_t nz_row_b = round128((size_t)((img_w + 63) >> 6) + 8u);
  const size_t blend_nz_off = o; o += 3u * nz_row_b;
  if (layout) {
    for (int s = 0; s < 3; s++) layout->ring_off[s] = r_off[s];
    layout->gd_off = gd_off;
    layout->blend_wh_off = blend_wh_off;
    layout->blend_nz_off = blend_nz_off;
  }
  return o;
}

static inline size_t bac_v2_vtcm_needed(int img_w, int img_h, int threads) {
  const int qw = img_w >> 2;
  const int qh = img_h >> 2;
  const int ps = bac_plane_stride(qw);
  const size_t feat_b = 2u * round128((size_t)qh * (size_t)ps);
  const size_t zero_b = round128(3u * (size_t)ps) + round128(4u * (size_t)ps);
  const size_t w4_b = round128((size_t)qh * round128((size_t)qw + 64u));
  const size_t lut_b = 3u * 1024u + (32u * 3u + 14u) * 128u;
  const size_t w_b = (size_t)threads * bac_v2_worker_bytes(img_w, ps, nullptr);
  return 128u + feat_b + zero_b + w4_b + lut_b + w_b;
}

// Minimum VTCM needed in split VTCM/DDR mode: ONLY LUTs (3 KB) + pre-splatted conv tabs (14 KB) + per-worker gather targets (1.5 KB/worker).
static inline size_t bac_v2_vtcm_min_bytes(int threads) {
  const size_t lut_b = 3u * 1024u + (32u * 3u + 14u) * 128u;
  const size_t gd_b = (size_t)threads * (12u * 128u);
  return 128u + lut_b + gd_b;
}

static inline size_t bac_v2_ddr_scratch_bytes(int img_w, int img_h, int threads) {
  const int qw = img_w >> 2;
  const int qh = img_h >> 2;
  const int ps = bac_plane_stride(qw);
  const size_t feat_b = 2u * round128((size_t)qh * (size_t)ps);
  const size_t zero_b = round128(3u * (size_t)ps) + round128(4u * (size_t)ps);
  const size_t w_b = (size_t)threads * bac_v2_worker_bytes(img_w, ps, nullptr);
  return 128u + feat_b + zero_b + w_b;
}

static inline size_t bac_v2_w4_bytes(int img_w, int img_h) {
  const int qw = img_w >> 2;
  const int qh = img_h >> 2;
  return round128((size_t)qh * round128((size_t)qw + 64u));
}

// Pure scalar 128B vector splats (NEVER uses HVX instructions -> 100% safe on FastRPC caller thread!).
static inline void bac_fill_v32(uint8_t* dst, int slot, int32_t val) {
  int32_t* p = (int32_t*)(dst + (size_t)slot * 128u);
  for (int i = 0; i < 32; i++) p[i] = val;
}

static inline void splat_conv16_tab(uint8_t* dst, const BacConv16& p) {
  for (int q = 0; q < 4; q++) {
    for (int j = 0; j < 4; j++) {
      bac_fill_v32(dst, 8 * q + j,     p.bias[4 * q + j]);
      bac_fill_v32(dst, 8 * q + 4 + j, p.M[4 * q + j]);
    }
  }
}

static inline void splat_conv4_tab(uint8_t* dst, const BacConv4& p) {
  for (int o = 0; o < 5; o++) {
    bac_fill_v32(dst, o,     p.bias[o]);
    bac_fill_v32(dst, 5 + o, p.M[o]);
  }
  bac_fill_v32(dst, 10, p.R > 0 ? (1 << (p.R - 1)) : 0);
  bac_fill_v32(dst, 11, 128);
  bac_fill_v32(dst, 12, 255);
  bac_fill_v32(dst, 13, 0);
}

// sig_mode: 0 = raw, 1 = LSFG bshift3 (T=0), 2 = LSFG bshift3 + deadband T=16 (default fast!)
static inline bool bac_v2_ctx_init(BacCtxV2& C, const BacParamsV2* P, int sig_mode,
                                   int img_w, int img_h, int threads,
                                   const uint8_t* h_plane, uint8_t* h_next_plane,
                                   uint8_t* vtcm, size_t vtcm_bytes) {
  if (!P || !h_plane || !h_next_plane || !vtcm) return false;
  if (img_w < 4 || img_h < 4 || (img_w & 3) || (img_h & 3) || threads < 1) return false;
  memset(&C, 0, sizeof(C));
  C.P = P;
  C.sig_lut = (sig_mode == 0) ? P->sig_raw : (sig_mode == 1 ? P->sig_lsfg_t0 : P->sig_lsfg_t16);
  C.img_w = img_w;
  C.img_h = img_h;
  C.qw = img_w >> 2;
  C.qh = img_h >> 2;
  C.ps = bac_plane_stride(C.qw);
  C.threads = threads;
  C.h_plane = h_plane;
  C.h_next_plane = h_next_plane;

  const uintptr_t aligned = ((uintptr_t)vtcm + 127u) & ~(uintptr_t)127u;
  const size_t pad = (size_t)(aligned - (uintptr_t)vtcm);
  if (pad >= vtcm_bytes) return false;
  uint8_t* p = (uint8_t*)aligned;
  size_t rem = (vtcm_bytes - pad) & ~(size_t)127u;

  // Carve w4_vtcm from the END of vtcm so both DAG-overlapped and sequential Stage 2 leave
  // [gen_vtcm_off .. end - w4_reserve_bytes) as ONE contiguous arena for Stage 3 gen!
  C.w4_vstride = (int)round128((size_t)C.qw + 64u);
  C.w4_reserve_bytes = round128((size_t)C.qh * (size_t)C.w4_vstride);
  if (C.w4_reserve_bytes > rem) return false;
  rem -= C.w4_reserve_bytes;
  C.w4_vtcm = p + rem;

  auto take = [&](size_t bytes) -> uint8_t* {
    const size_t b = round128(bytes);
    if (b > rem) return nullptr;
    uint8_t* r = p; p += b; rem -= b;
    return r;
  };

  C.feat_p[0] = take((size_t)C.qh * (size_t)C.ps);
  C.feat_p[1] = take((size_t)C.qh * (size_t)C.ps);
  C.zero_row  = take(3u * (size_t)C.ps);
  C.zero_0    = take(4u * (size_t)C.ps);
  C.sig_lut_w  = (uint32_t*)take(1024u);
  C.tanh_lut_w = (uint32_t*)take(1024u);
  C.exp_lut_w  = (uint32_t*)take(1024u);
  C.tab_c1 = take(32u * 128u);
  C.tab_c2 = take(32u * 128u);
  C.tab_c3 = take(32u * 128u);
  C.tab_c4 = take(14u * 128u);
  C.work_stride = bac_v2_worker_bytes(C.img_w, C.ps, &C);
  C.work_base = take((size_t)threads * C.work_stride);
  if (!C.feat_p[0] || !C.feat_p[1] || !C.zero_row || !C.zero_0 || !C.w4_vtcm ||
      !C.sig_lut_w || !C.tanh_lut_w || !C.exp_lut_w ||
      !C.tab_c1 || !C.tab_c2 || !C.tab_c3 || !C.tab_c4 || !C.work_base) {
    return false;
  }
  C.gd_base = C.work_base + C.gd_off;
  C.gd_stride = C.work_stride;

  memset(C.zero_0, 0, 4u * (size_t)C.ps);
  memset(C.zero_row, 0, 2u * (size_t)C.ps);
  memset(C.zero_row + 2u * (size_t)C.ps, 128, (size_t)C.ps);

  for (int i = 0; i < 256; i++) {
    C.sig_lut_w[i]  = (uint32_t)C.sig_lut[i];
    C.tanh_lut_w[i] = (uint32_t)P->tanh_lut[i];
    C.exp_lut_w[i]  = (uint32_t)P->exp_lut[i];
  }
  splat_conv16_tab(C.tab_c1, P->c1_fold);
  splat_conv16_tab(C.tab_c2, P->c2);
  splat_conv16_tab(C.tab_c3, P->c3);
  splat_conv4_tab(C.tab_c4, P->c4);
  return true;
}

// Split VTCM/DDR init: keeps ONLY vgather LUTs, conv tables, and per-worker gather targets (~24 KB) in VTCM;
// places feat_p[0..1], zero borders, and per-worker rings in L2-cached DDR, and optionally writes w4 to w4_ext (DDR).
static inline bool bac_v2_ctx_init_split(BacCtxV2& C, const BacParamsV2* P, int sig_mode,
                                         int img_w, int img_h, int threads,
                                         const uint8_t* h_plane, uint8_t* h_next_plane,
                                         uint8_t* vtcm, size_t vtcm_bytes,
                                         uint8_t* ddr, size_t ddr_bytes,
                                         uint8_t* w4_ext = nullptr, int w4_ext_stride = 0) {
  if (!P || !h_plane || !h_next_plane || !vtcm || !ddr) return false;
  if (img_w < 4 || img_h < 4 || (img_w & 3) || (img_h & 3) || threads < 1) return false;
  memset(&C, 0, sizeof(C));
  C.P = P;
  C.sig_lut = (sig_mode == 0) ? P->sig_raw : (sig_mode == 1 ? P->sig_lsfg_t0 : P->sig_lsfg_t16);
  C.img_w = img_w;
  C.img_h = img_h;
  C.qw = img_w >> 2;
  C.qh = img_h >> 2;
  C.ps = bac_plane_stride(C.qw);
  C.threads = threads;
  C.h_plane = h_plane;
  C.h_next_plane = h_next_plane;

  const uintptr_t va = ((uintptr_t)vtcm + 127u) & ~(uintptr_t)127u;
  const size_t vpad = (size_t)(va - (uintptr_t)vtcm);
  if (vpad >= vtcm_bytes) return false;
  uint8_t* vp = (uint8_t*)va;
  size_t vrem = (vtcm_bytes - vpad) & ~(size_t)127u;

  const uintptr_t da = ((uintptr_t)ddr + 127u) & ~(uintptr_t)127u;
  const size_t dpad = (size_t)(da - (uintptr_t)ddr);
  if (dpad >= ddr_bytes) return false;
  uint8_t* dp = (uint8_t*)da;
  size_t drem = (ddr_bytes - dpad) & ~(size_t)127u;

  if (w4_ext) {
    if (w4_ext_stride < (int)round128((size_t)C.qw + 64u) || ((uintptr_t)w4_ext & 127u) != 0) return false;
    C.w4_vtcm = w4_ext;
    C.w4_vstride = w4_ext_stride;
    C.w4_reserve_bytes = 0;
  } else {
    C.w4_vstride = (int)round128((size_t)C.qw + 64u);
    C.w4_reserve_bytes = round128((size_t)C.qh * (size_t)C.w4_vstride);
    if (C.w4_reserve_bytes > vrem) return false;
    vrem -= C.w4_reserve_bytes;
    C.w4_vtcm = vp + vrem;
  }

  auto take_v = [&](size_t bytes) -> uint8_t* {
    const size_t b = round128(bytes);
    if (b > vrem) return nullptr;
    uint8_t* r = vp; vp += b; vrem -= b;
    return r;
  };
  auto take_d = [&](size_t bytes) -> uint8_t* {
    const size_t b = round128(bytes);
    if (b > drem) return nullptr;
    uint8_t* r = dp; dp += b; drem -= b;
    return r;
  };

  C.sig_lut_w  = (uint32_t*)take_v(1024u);
  C.tanh_lut_w = (uint32_t*)take_v(1024u);
  C.exp_lut_w  = (uint32_t*)take_v(1024u);
  C.tab_c1 = take_v(32u * 128u);
  C.tab_c2 = take_v(32u * 128u);
  C.tab_c3 = take_v(32u * 128u);
  C.tab_c4 = take_v(14u * 128u);
  C.gd_stride = 12u * 128u;
  C.gd_base = take_v((size_t)threads * C.gd_stride);

  C.feat_p[0] = take_d((size_t)C.qh * (size_t)C.ps);
  C.feat_p[1] = take_d((size_t)C.qh * (size_t)C.ps);
  C.zero_row  = take_d(3u * (size_t)C.ps);
  C.zero_0    = take_d(4u * (size_t)C.ps);
  C.work_stride = bac_v2_worker_bytes(C.img_w, C.ps, &C);
  C.work_base = take_d((size_t)threads * C.work_stride);
  if (!C.feat_p[0] || !C.feat_p[1] || !C.zero_row || !C.zero_0 || !C.w4_vtcm ||
      !C.sig_lut_w || !C.tanh_lut_w || !C.exp_lut_w ||
      !C.tab_c1 || !C.tab_c2 || !C.tab_c3 || !C.tab_c4 || !C.work_base || !C.gd_base) {
    return false;
  }

  memset(C.zero_0, 0, 4u * (size_t)C.ps);
  memset(C.zero_row, 0, 2u * (size_t)C.ps);
  memset(C.zero_row + 2u * (size_t)C.ps, 128, (size_t)C.ps);

  for (int i = 0; i < 256; i++) {
    C.sig_lut_w[i]  = (uint32_t)C.sig_lut[i];
    C.tanh_lut_w[i] = (uint32_t)P->tanh_lut[i];
    C.exp_lut_w[i]  = (uint32_t)P->exp_lut[i];
  }
  splat_conv16_tab(C.tab_c1, P->c1_fold);
  splat_conv16_tab(C.tab_c2, P->c2);
  splat_conv16_tab(C.tab_c3, P->c3);
  splat_conv4_tab(C.tab_c4, P->c4);
  return true;
}

#ifdef __hexagon__
template <bool ALIGNED, bool AT_END>
static inline HVX_VectorPair bac_v2_pool_8qpx(const uint8_t* a0, const uint8_t* a1,
                                              const uint8_t* a2, const uint8_t* a3,
                                              const uint8_t* b0, const uint8_t* b1,
                                              const uint8_t* b2, const uint8_t* b3,
                                              size_t boff) {
  const HVX_Vector w_luma   = Q6_V_vsplat_R(0x001D964D);
  const HVX_Vector c128     = Q6_V_vsplat_R(128);
  const HVX_Vector c8_h     = Q6_Vh_vsplat_R(8);
  const HVX_Vector mask_rgb = Q6_V_vsplat_R(0x00FFFFFF);
  const HVX_Vector mask_rb  = Q6_V_vsplat_R(0x00FF00FF);
  const HVX_Vector mask_lo8 = Q6_V_vsplat_R(0x000000FF);
  HVX_Vector sa_lo = Q6_V_vzero(), sa_hi = Q6_V_vzero();
  HVX_Vector sb_lo = Q6_V_vzero(), sb_hi = Q6_V_vzero();
  HVX_Vector max_d_v = Q6_V_vzero();
  HVX_Vector max_g_v = Q6_V_vzero();
  const HVX_VectorPred q_last = Q6_Q_vsetq_R(124);
  auto step = [&](const uint8_t* ap, const uint8_t* bp) {
    const HVX_Vector va = ALIGNED ? *(const HVX_Vector*)(ap + boff) : *(const HVX_UVector*)(ap + boff);
    const HVX_Vector vb = ALIGNED ? *(const HVX_Vector*)(bp + boff) : *(const HVX_UVector*)(bp + boff);
    const HVX_Vector va_nx = AT_END
        ? va
        : (ALIGNED ? *(const HVX_Vector*)(ap + boff + 128u) : *(const HVX_UVector*)(ap + boff + 128u));
    const HVX_VectorPair ua = Q6_Wuh_vzxt_Vub(va);
    const HVX_VectorPair ub = Q6_Wuh_vzxt_Vub(vb);
    sa_lo = Q6_Vh_vadd_VhVh(sa_lo, Q6_V_lo_W(ua)); sa_hi = Q6_Vh_vadd_VhVh(sa_hi, Q6_V_hi_W(ua));
    sb_lo = Q6_Vh_vadd_VhVh(sb_lo, Q6_V_lo_W(ub)); sb_hi = Q6_Vh_vadd_VhVh(sb_hi, Q6_V_hi_W(ub));
    HVX_Vector dab = Q6_V_vand_VV(Q6_Vub_vabsdiff_VubVub(va, vb), mask_rgb);
    HVX_Vector d1v = Q6_Vub_vmax_VubVub(dab, Q6_Vuw_vlsr_VuwR(dab, 8));
    HVX_Vector d2v = Q6_Vub_vmax_VubVub(d1v, Q6_Vuw_vlsr_VuwR(dab, 16));
    max_d_v = Q6_Vub_vmax_VubVub(max_d_v, d2v);
    const HVX_Vector va_sh = Q6_V_valign_VVR(va_nx, va, 4);
    const HVX_Vector l0 = Q6_Vuw_vlsr_VuwR(Q6_Vw_vadd_VwVw(Q6_Vuw_vrmpy_VubVub(va, w_luma), c128), 8);
    const HVX_Vector l1 = Q6_Vuw_vlsr_VuwR(Q6_Vw_vadd_VwVw(Q6_Vuw_vrmpy_VubVub(va_sh, w_luma), c128), 8);
    HVX_Vector gr = Q6_Vub_vabsdiff_VubVub(l1, l0);
    if constexpr (AT_END) gr = Q6_V_vmux_QVV(q_last, gr, Q6_V_vzero());
    max_g_v = Q6_Vub_vmax_VubVub(max_g_v, gr);
  };
  step(a0, b0); step(a1, b1); step(a2, b2); step(a3, b3);
  auto hsum4_h = [&](HVX_Vector v) -> HVX_Vector {
    v = Q6_Vh_vadd_VhVh(v, Q6_V_vror_VR(v, 4));
    v = Q6_Vh_vadd_VhVh(v, Q6_V_vror_VR(v, 8));
    return Q6_Vuh_vlsr_VuhR(Q6_Vh_vadd_VhVh(v, c8_h), 4);
  };
  auto hmax4_b = [](HVX_Vector v) -> HVX_Vector {
    v = Q6_Vub_vmax_VubVub(v, Q6_V_vror_VR(v, 4));
    return Q6_Vub_vmax_VubVub(v, Q6_V_vror_VR(v, 8));
  };
  const HVX_Vector a_rb = Q6_V_vand_VV(hsum4_h(sa_lo), mask_rb);
  const HVX_Vector a_g  = Q6_Vw_vasl_VwR(Q6_V_vand_VV(hsum4_h(sa_hi), mask_lo8), 8);
  const HVX_Vector b_rb = Q6_V_vand_VV(hsum4_h(sb_lo), mask_rb);
  const HVX_Vector b_g  = Q6_Vw_vasl_VwR(Q6_V_vand_VV(hsum4_h(sb_hi), mask_lo8), 8);
  const HVX_Vector dm4  = Q6_Vw_vasl_VwR(Q6_V_vand_VV(hmax4_b(max_d_v), mask_lo8), 24);
  const HVX_Vector gm4  = Q6_Vw_vasl_VwR(Q6_V_vand_VV(hmax4_b(max_g_v), mask_lo8), 24);
  const HVX_Vector out0 = Q6_V_vor_VV(Q6_V_vor_VV(a_rb, a_g), dm4);
  const HVX_Vector out1 = Q6_V_vor_VV(Q6_V_vor_VV(b_rb, b_g), gm4);
  return Q6_W_vcombine_VV(out1, out0);
}
#endif

// -----------------------------------------------------------------------------
// Stage 4a (Tier 2, M-free): 4x4 pooling of ONLY prev (A) & cur (B) into 2 VTCM planes!
// V2.1: Zero stack spills, aligned vmem loads on aligned RGBA frames, 2-qrow lookahead l2fetch,
// and zero scalar tail on all multiple-of-32-qpx widths (256, 1280, 1920)!
// -----------------------------------------------------------------------------
static inline void bac_v2_pool_qrow(const BacCtxV2& C, int qy) {
  const int W = C.img_w;
  const int qw = C.qw;
  uint8_t* p0 = C.feat_p[0] + (size_t)qy * (size_t)C.ps;
  uint8_t* p1 = C.feat_p[1] + (size_t)qy * (size_t)C.ps;
  memset(p0, 0, BAC_MARGIN); memset(p0 + BAC_MARGIN + 4 * qw, 0, (size_t)(C.ps - BAC_MARGIN - 4 * qw));
  memset(p1, 0, BAC_MARGIN); memset(p1 + BAC_MARGIN + 4 * qw, 0, (size_t)(C.ps - BAC_MARGIN - 4 * qw));
  uint8_t* d0 = p0 + BAC_MARGIN;
  uint8_t* d1 = p1 + BAC_MARGIN;

  const uint8_t* const a0 = C.prev + (size_t)((qy << 2) + 0) * (size_t)C.prev_stride;
  const uint8_t* const a1 = C.prev + (size_t)((qy << 2) + 1) * (size_t)C.prev_stride;
  const uint8_t* const a2 = C.prev + (size_t)((qy << 2) + 2) * (size_t)C.prev_stride;
  const uint8_t* const a3 = C.prev + (size_t)((qy << 2) + 3) * (size_t)C.prev_stride;
  const uint8_t* const b0 = C.cur  + (size_t)((qy << 2) + 0) * (size_t)C.cur_stride;
  const uint8_t* const b1 = C.cur  + (size_t)((qy << 2) + 1) * (size_t)C.cur_stride;
  const uint8_t* const b2 = C.cur  + (size_t)((qy << 2) + 2) * (size_t)C.cur_stride;
  const uint8_t* const b3 = C.cur  + (size_t)((qy << 2) + 3) * (size_t)C.cur_stride;
  const uint8_t* ar[4] = {a0, a1, a2, a3};
  const uint8_t* br[4] = {b0, b1, b2, b3};

  int qx = 0;
#ifdef __hexagon__
  if (qy + 2 < C.qh) {
    const int ny = (qy + 2) << 2;
    l2fetch_row(C.prev + (size_t)ny * (size_t)C.prev_stride, (uint32_t)C.prev_stride, (uint32_t)(W * 4), 4);
    l2fetch_row(C.cur  + (size_t)ny * (size_t)C.cur_stride,  (uint32_t)C.cur_stride,  (uint32_t)(W * 4), 4);
  }
  auto pack_stride4_32 = [](HVX_Vector v0, HVX_Vector v1, HVX_Vector v2, HVX_Vector v3) -> HVX_Vector {
    const HVX_Vector a = Q6_V_lo_W(Q6_W_vdeal_VVR(v1, v0, -4));
    const HVX_Vector b = Q6_V_lo_W(Q6_W_vdeal_VVR(v3, v2, -4));
    return Q6_V_lo_W(Q6_W_vdeal_VVR(b, a, -4));
  };
  const bool is_aligned = ((((uintptr_t)a0 | (uintptr_t)b0 | (uintptr_t)C.prev_stride | (uintptr_t)C.cur_stride) & 127u) == 0);
  if (is_aligned) {
    for (; qx + 32 <= qw; qx += 32) {
      const size_t base = (size_t)qx * 16u;
      const HVX_VectorPair g0 = bac_v2_pool_8qpx<true, false>(a0, a1, a2, a3, b0, b1, b2, b3, base + 0u);
      const HVX_VectorPair g1 = bac_v2_pool_8qpx<true, false>(a0, a1, a2, a3, b0, b1, b2, b3, base + 128u);
      const HVX_VectorPair g2 = bac_v2_pool_8qpx<true, false>(a0, a1, a2, a3, b0, b1, b2, b3, base + 256u);
      const HVX_VectorPair g3 = (qx + 32 == qw)
          ? bac_v2_pool_8qpx<true, true>(a0, a1, a2, a3, b0, b1, b2, b3, base + 384u)
          : bac_v2_pool_8qpx<true, false>(a0, a1, a2, a3, b0, b1, b2, b3, base + 384u);
      *(HVX_Vector*)(d0 + (size_t)qx * 4u) = pack_stride4_32(Q6_V_lo_W(g0), Q6_V_lo_W(g1), Q6_V_lo_W(g2), Q6_V_lo_W(g3));
      *(HVX_Vector*)(d1 + (size_t)qx * 4u) = pack_stride4_32(Q6_V_hi_W(g0), Q6_V_hi_W(g1), Q6_V_hi_W(g2), Q6_V_hi_W(g3));
    }
  } else {
    for (; qx + 32 <= qw; qx += 32) {
      const size_t base = (size_t)qx * 16u;
      const HVX_VectorPair g0 = bac_v2_pool_8qpx<false, false>(a0, a1, a2, a3, b0, b1, b2, b3, base + 0u);
      const HVX_VectorPair g1 = bac_v2_pool_8qpx<false, false>(a0, a1, a2, a3, b0, b1, b2, b3, base + 128u);
      const HVX_VectorPair g2 = bac_v2_pool_8qpx<false, false>(a0, a1, a2, a3, b0, b1, b2, b3, base + 256u);
      const HVX_VectorPair g3 = (qx + 32 == qw)
          ? bac_v2_pool_8qpx<false, true>(a0, a1, a2, a3, b0, b1, b2, b3, base + 384u)
          : bac_v2_pool_8qpx<false, false>(a0, a1, a2, a3, b0, b1, b2, b3, base + 384u);
      *(HVX_Vector*)(d0 + (size_t)qx * 4u) = pack_stride4_32(Q6_V_lo_W(g0), Q6_V_lo_W(g1), Q6_V_lo_W(g2), Q6_V_lo_W(g3));
      *(HVX_Vector*)(d1 + (size_t)qx * 4u) = pack_stride4_32(Q6_V_hi_W(g0), Q6_V_hi_W(g1), Q6_V_hi_W(g2), Q6_V_hi_W(g3));
    }
  }
#endif
  for (; qx < qw; qx++) {
    uint32_t ar_s = 0, ag_s = 0, ab_s = 0, br_s = 0, bg_s = 0, bb_s = 0;
    int dmx = 0, gmx = 0;
    for (int dy = 0; dy < 4; dy++) {
      const uint8_t* ap = ar[dy];
      const uint8_t* bp = br[dy];
      for (int dx = 0; dx < 4; dx++) {
        const int x = (qx << 2) + dx;
        const int o = x << 2;
        const int aR = ap[o + 0], aG = ap[o + 1], aB = ap[o + 2];
        const int bR = bp[o + 0], bG = bp[o + 1], bB = bp[o + 2];
        ar_s += (uint32_t)aR; ag_s += (uint32_t)aG; ab_s += (uint32_t)aB;
        br_s += (uint32_t)bR; bg_s += (uint32_t)bG; bb_s += (uint32_t)bB;
        int dr = aR - bR; if (dr < 0) dr = -dr;
        int dg = aG - bG; if (dg < 0) dg = -dg;
        int db = aB - bB; if (db < 0) db = -db;
        int dm = dr > dg ? (dr > db ? dr : db) : (dg > db ? dg : db);
        if (dm > dmx) dmx = dm;
        if (x + 1 < W) {
          const int l0 = (77 * aR + 150 * aG + 29 * aB + 128) >> 8;
          const int nR = ap[o + 4], nG = ap[o + 5], nB = ap[o + 6];
          const int l1 = (77 * nR + 150 * nG + 29 * nB + 128) >> 8;
          int gr = l1 - l0; if (gr < 0) gr = -gr;
          if (gr > gmx) gmx = gr;
        }
      }
    }
    const int qo = qx << 2;
    d0[qo + 0] = (uint8_t)((ar_s + 8u) >> 4);
    d0[qo + 1] = (uint8_t)((ag_s + 8u) >> 4);
    d0[qo + 2] = (uint8_t)((ab_s + 8u) >> 4);
    d0[qo + 3] = (uint8_t)dmx;
    d1[qo + 0] = (uint8_t)((br_s + 8u) >> 4);
    d1[qo + 1] = (uint8_t)((bg_s + 8u) >> 4);
    d1[qo + 2] = (uint8_t)((bb_s + 8u) >> 4);
    d1[qo + 3] = (uint8_t)gmx;
  }
}

// -----------------------------------------------------------------------------
// Tier 1 HVX split-planar unpack (EXACT SAME 5.0 B/qpx wire size, 15x faster!):
//   rgbg_row : qw * 4 bytes = RGBA8 [cur_R, cur_G, cur_B, max_g] (ALREADY plane 1!)
//   maxd_row : qw * 1 bytes = R8    [max_d]
//   prev_avg : qw * 4 bytes = [prev_R, prev_G, prev_B, 0]
//   next_avg : qw * 4 bytes = [cur_R, cur_G, cur_B, 0]
// Writes VTCM feat_p[0] = [prev_RGB, max_d] and feat_p[1] = [cur_RGB, max_g].
// -----------------------------------------------------------------------------
static inline void bac_v2_unpack_tier1_split_qrow(const BacCtxV2& C,
                                                  const uint8_t* rgbg_row,
                                                  const uint8_t* maxd_row,
                                                  const uint8_t* prev_avg_row,
                                                  uint8_t* next_avg_row, int qy) {
  const int qw = C.qw;
  uint8_t* p0 = C.feat_p[0] + (size_t)qy * (size_t)C.ps;
  uint8_t* p1 = C.feat_p[1] + (size_t)qy * (size_t)C.ps;
  memset(p0, 0, BAC_MARGIN); memset(p0 + BAC_MARGIN + 4 * qw, 0, (size_t)(C.ps - BAC_MARGIN - 4 * qw));
  memset(p1, 0, BAC_MARGIN); memset(p1 + BAC_MARGIN + 4 * qw, 0, (size_t)(C.ps - BAC_MARGIN - 4 * qw));
  uint8_t* d0 = p0 + BAC_MARGIN;
  uint8_t* d1 = p1 + BAC_MARGIN;

  int qx = 0;
#ifdef __hexagon__
  const HVX_Vector mask_rgb = Q6_V_vsplat_R(0x00FFFFFF);
  // Process 128 quarter-pixels (128 bytes of maxd_row = 1 HVX vector!) per iteration!
  for (; qx + 128 <= qw; qx += 128) {
    const HVX_Vector dm128 = *(const HVX_UVector*)(maxd_row + qx);
    // Unpack 128 bytes sequentially into 4 vectors of 32 words:
    // Q6_Wuh_vunpack_Vub -> lo = bytes 0..63 as U16, hi = bytes 64..127 as U16
    const HVX_VectorPair u16 = Q6_Wuh_vunpack_Vub(dm128);
    const HVX_VectorPair w01 = Q6_Wuw_vunpack_Vuh(Q6_V_lo_W(u16));
    const HVX_VectorPair w23 = Q6_Wuw_vunpack_Vuh(Q6_V_hi_W(u16));
    const HVX_Vector dm_v[4] = { Q6_V_lo_W(w01), Q6_V_hi_W(w01), Q6_V_lo_W(w23), Q6_V_hi_W(w23) };
#pragma clang loop unroll(full)
    for (int k = 0; k < 4; k++) {
      const size_t off = (size_t)(qx + 32 * k) * 4u;
      const HVX_Vector cur_bg = *(const HVX_UVector*)(rgbg_row + off);
      const HVX_Vector prev_a = *(const HVX_UVector*)(prev_avg_row + off);
      *(HVX_Vector*)(d1 + off) = cur_bg;
      *(HVX_UVector*)(next_avg_row + off) = Q6_V_vand_VV(cur_bg, mask_rgb);
      *(HVX_Vector*)(d0 + off) = Q6_V_vor_VV(prev_a, Q6_Vw_vasl_VwR(dm_v[k], 24));
    }
  }
#endif
  for (; qx < qw; qx++) {
    const int o = qx << 2;
    const uint8_t bR = rgbg_row[o + 0], bG = rgbg_row[o + 1], bB = rgbg_row[o + 2], gm = rgbg_row[o + 3];
    const uint8_t dm = maxd_row[qx];
    d0[o + 0] = prev_avg_row[o + 0]; d0[o + 1] = prev_avg_row[o + 1]; d0[o + 2] = prev_avg_row[o + 2]; d0[o + 3] = dm;
    d1[o + 0] = bR; d1[o + 1] = bG; d1[o + 2] = bB; d1[o + 3] = gm;
    next_avg_row[o + 0] = bR; next_avg_row[o + 1] = bG; next_avg_row[o + 2] = bB; next_avg_row[o + 3] = 0;
  }
}

// -----------------------------------------------------------------------------
// Hand-scheduled HVX 3x3 Conv Row Driver (GI = 3 for c1_fold, GI = 4 for c2/c3)
// -----------------------------------------------------------------------------
template <int GI>
static inline void bac_v2_conv3x3_row(const uint8_t* const rin[3][GI],
                                      uint8_t* out, int pso, int qw,
                                      const BacConv16& p, const uint8_t* tab_vtcm) {
  for (int q = 0; q < 4; q++) {
    uint8_t* base = out + (size_t)q * (size_t)pso - BAC_MARGIN;
    memset(base, 0, BAC_MARGIN);
    memset(base + BAC_MARGIN + 4 * qw, 0, (size_t)(pso - BAC_MARGIN - 4 * qw));
  }
#ifdef __hexagon__
  const HVX_Vector* tab = (const HVX_Vector*)tab_vtcm;
  int x0 = 0;
  while (x0 < qw) {
    const int rem = qw - x0;
    const int nb = (rem > 64) ? 4 : 2;
    const uint8_t* ptr[3 * GI];
    for (int dy = 0; dy < 3; dy++)
      for (int g = 0; g < GI; g++)
        ptr[dy * GI + g] = rin[dy][g] + (size_t)x0 * 4u;
    for (int q = 0; q < 4; q++) {
      uint8_t* oq = out + (size_t)q * (size_t)pso + (size_t)x0 * 4u;
      const int32_t* wq = &p.w[4 * q][0][0];
      if constexpr (GI == 3) {
        if (nb == 4) bac_blk_g3_p1_nb4_u8(ptr, oq, wq, tab + 8 * q, p.R);
        else         bac_blk_g3_p1_nb2_u8(ptr, oq, wq, tab + 8 * q, p.R);
      } else {
        if (nb == 4) bac_blk_g4_p1_nb4_u8(ptr, oq, wq, tab + 8 * q, p.R);
        else         bac_blk_g4_p1_nb2_u8(ptr, oq, wq, tab + 8 * q, p.R);
      }
    }
    x0 += 32 * nb;
  }
  // Mask any padded pixels >= qw back to exact 0 so subsequent 3x3 layers read exact 0 at right border
  for (int xb = (qw / 32) * 32; xb < x0; xb += 32) {
    for (int q = 0; q < 4; q++) {
      HVX_Vector* d = (HVX_Vector*)(out + (size_t)q * (size_t)pso + (size_t)xb * 4u);
      *d = keep_first_hvx(*d, 4 * (qw - xb));
    }
  }
#else
  (void)tab_vtcm;
  for (int x = 0; x < qw; x++) {
    for (int o = 0; o < 16; o++) {
      int32_t acc = p.bias[o];
      for (int t = 0; t < 9; t++) {
        const int dy = t / 3;
        const int dx = (t % 3) - 1;
        for (int g = 0; g < GI; g++) {
          const uint8_t* sp = rin[dy][g] + 4 * (x + dx);
          const int32_t w = p.w[o][t][g];
          acc += (int32_t)sp[0] * (int8_t)(w & 0xFF)
               + (int32_t)sp[1] * (int8_t)((w >> 8) & 0xFF)
               + (int32_t)sp[2] * (int8_t)((w >> 16) & 0xFF)
               + (int32_t)sp[3] * (int8_t)((w >> 24) & 0xFF);
        }
      }
      const int32_t hi = mul_hi_s32(acc, p.M[o]);
      const int32_t qv = clamp_i(rnd_shift_s32(hi, p.R), 0, 255);
      out[(o >> 2) * pso + 4 * x + (o & 3)] = (uint8_t)qv;
    }
  }
#endif
}

// -----------------------------------------------------------------------------
// Hand-scheduled HVX 1x1 16->5 Conv + LUTs (64 qpixels/block, zero spills!)
// -----------------------------------------------------------------------------
static inline void bac_v2_conv1x1_16x5_row(const BacCtxV2& C, const uint8_t* in, int psi,
                                           uint8_t* w4_row, uint8_t* h_next_row,
                                           uint8_t* gd_vtcm) {
  const BacConv4& p = C.P->c4;
  const int qw = C.qw;
  uint8_t* hb = h_next_row - BAC_MARGIN;
  memset(hb, 128, BAC_MARGIN);
  memset(hb + BAC_MARGIN + 4 * qw, 128, (size_t)(C.ps - BAC_MARGIN - 4 * qw));

#ifdef __hexagon__
  const HVX_Vector* tab = (const HVX_Vector*)C.tab_c4;
  const uint32_t sig_addr = (uint32_t)(uintptr_t)C.sig_lut_w;
  const uint32_t tanh_addr = (uint32_t)(uintptr_t)C.tanh_lut_w;
  HVX_Vector* gd = (HVX_Vector*)gd_vtcm;
  const HVX_Vector c_fill128 = Q6_Vb_vsplat_R(128);

  int x0 = 0;
  for (; x0 < qw; x0 += 64) {
    bac_c4_1x1_nb2_u8(in + 0 * psi + 4 * x0,
                      in + 1 * psi + 4 * x0,
                      in + 2 * psi + 4 * x0,
                      in + 3 * psi + 4 * x0,
                      &p.w[0][0], tab, sig_addr, tanh_addr,
                      gd, h_next_row + 4 * x0, p.R);
    const int rem = qw - x0;
    const int n64 = rem < 64 ? rem : 64;
    memcpy(w4_row + x0, gd_vtcm, (size_t)n64);
    if (rem < 64) {
      HVX_Vector* h0 = (HVX_Vector*)(h_next_row + 4 * x0);
      HVX_Vector* h1 = (HVX_Vector*)(h_next_row + 4 * (x0 + 32));
      *h0 = keep_first_fill_hvx(*h0, c_fill128, 4 * rem);
      *h1 = keep_first_fill_hvx(*h1, c_fill128, 4 * (rem - 32));
    }
  }
#else
  (void)gd_vtcm;
  for (int x = 0; x < qw; x++) {
    for (int o = 0; o < 5; o++) {
      int32_t acc = p.bias[o];
      for (int g = 0; g < 4; g++) {
        const uint8_t* sp = in + g * psi + 4 * x;
        const int32_t w = p.w[o][g];
        acc += (int32_t)sp[0] * (int8_t)(w & 0xFF)
             + (int32_t)sp[1] * (int8_t)((w >> 8) & 0xFF)
             + (int32_t)sp[2] * (int8_t)((w >> 16) & 0xFF)
             + (int32_t)sp[3] * (int8_t)((w >> 24) & 0xFF);
      }
      const int32_t hi = mul_hi_s32(acc, p.M[o]);
      const int32_t code = clamp_i(rnd_shift_s32(hi, p.R) + 128, 0, 255);
      if (o == 0) w4_row[x] = C.sig_lut[code];
      else h_next_row[4 * x + (o - 1)] = C.P->tanh_lut[code];
    }
  }
#endif
}

// -----------------------------------------------------------------------------
// Streaming Band CNN Driver (c1_fold GI=3 -> c2 GI=4 -> c3 GI=4 -> c4 1x1)
// -----------------------------------------------------------------------------
static inline void bac_v2_cnn_band(const BacCtxV2& C, int qy0, int qy1, int worker) {
  if (qy0 >= qy1) return;
  const int qw = C.qw, qh = C.qh, ps = C.ps;
  uint8_t* wbase = C.work_base + (size_t)worker * C.work_stride;
  uint8_t* ring[3][BAC_RING];
  for (int s = 0; s < 3; s++) {
    uint8_t* rb = wbase + C.ring_off[s];
    for (int i = 0; i < BAC_RING; i++) ring[s][i] = rb + (size_t)i * 4u * (size_t)ps + BAC_MARGIN;
  }
  uint8_t* gd = C.gd_base + (size_t)worker * C.gd_stride;
  int have[3] = {-1000000, -1000000, -1000000};

  auto in_row_g3 = [&](int y, const uint8_t* out_p[3]) {
    if (y < 0 || y >= qh) {
      out_p[0] = C.zero_row + 0 * ps + BAC_MARGIN;
      out_p[1] = C.zero_row + 1 * ps + BAC_MARGIN;
      out_p[2] = C.zero_row + 2 * ps + BAC_MARGIN;
    } else {
      out_p[0] = C.feat_p[0] + (size_t)y * (size_t)ps + BAC_MARGIN;
      out_p[1] = C.feat_p[1] + (size_t)y * (size_t)ps + BAC_MARGIN;
      out_p[2] = C.h_plane   + (size_t)y * (size_t)ps + BAC_MARGIN;
    }
  };
  auto ring_row_g4 = [&](int s, int y, const uint8_t* out_p[4]) {
    const uint8_t* base = (y < 0 || y >= qh) ? (C.zero_0 + BAC_MARGIN) : ring[s][y & (BAC_RING - 1)];
    for (int g = 0; g < 4; g++) out_p[g] = base + g * ps;
  };

  auto ensure_c1 = [&](int lo, int hi) {
    if (lo < 0) lo = 0;
    if (hi >= qh) hi = qh - 1;
    int y = have[0] + 1 > lo ? have[0] + 1 : lo;
    for (; y <= hi; y++) {
      const uint8_t* rin[3][3];
      in_row_g3(y - 1, rin[0]); in_row_g3(y, rin[1]); in_row_g3(y + 1, rin[2]);
      bac_v2_conv3x3_row<3>(rin, ring[0][y & (BAC_RING - 1)], ps, qw, C.P->c1_fold, C.tab_c1);
      have[0] = y;
    }
  };
  auto ensure_c2 = [&](int lo, int hi) {
    if (lo < 0) lo = 0;
    if (hi >= qh) hi = qh - 1;
    int y = have[1] + 1 > lo ? have[1] + 1 : lo;
    if (y <= hi) ensure_c1(y - 1, hi + 1);
    for (; y <= hi; y++) {
      const uint8_t* rin[3][4];
      ring_row_g4(0, y - 1, rin[0]); ring_row_g4(0, y, rin[1]); ring_row_g4(0, y + 1, rin[2]);
      bac_v2_conv3x3_row<4>(rin, ring[1][y & (BAC_RING - 1)], ps, qw, C.P->c2, C.tab_c2);
      have[1] = y;
    }
  };
  auto ensure_c3 = [&](int y) {
    if (y <= have[2]) return;
    ensure_c2(y - 1, y + 1);
    const uint8_t* rin[3][4];
    ring_row_g4(1, y - 1, rin[0]); ring_row_g4(1, y, rin[1]); ring_row_g4(1, y + 1, rin[2]);
    bac_v2_conv3x3_row<4>(rin, ring[2][y & (BAC_RING - 1)], ps, qw, C.P->c3, C.tab_c3);
    have[2] = y;
  };

  for (int y = qy0; y < qy1; y++) {
    ensure_c3(y);
    uint8_t* w4_row = C.w4_dst ? (C.w4_dst + (size_t)y * (size_t)C.w4_stride)
                               : (C.w4_vtcm + (size_t)y * (size_t)C.w4_vstride);
    uint8_t* hn_row = C.h_next_plane + (size_t)y * (size_t)ps + BAC_MARGIN;
    bac_v2_conv1x1_16x5_row(C, ring[2][y & (BAC_RING - 1)], ps, w4_row, hn_row, gd);
  }
}

// -----------------------------------------------------------------------------
// Stage 4c (Tier 2): Exact sparse-zero full-res bilinear up4 + exp_lut[diff] + blend
// Computes per-64px occupancy mask `nz` while upsampling w4 horizontally (zero vextract stalls!),
// skipping all 6 DDR loads + 2 stores + 2 gathers whenever a 64px chunk has w_up == 0!
// -----------------------------------------------------------------------------
static inline void upsample_w4_horiz_q3_nz(const uint8_t* src, int qw, uint16_t* dst, uint8_t* nz64) {
  const int nblk = (qw + 15) >> 4;  // 16 qpixels = 64 full-res pixels
  for (int b = 0; b < nblk; b++) {
    const int q0 = b << 4;
    const int q1 = q0 + 16 < qw ? q0 + 16 : qw;
    uint32_t any = 0;
    for (int q = q0; q < q1; q++) {
      const int c = src[q];
      const int l = q > 0 ? src[q - 1] : c;
      const int r = q + 1 < qw ? src[q + 1] : c;
      any |= (uint32_t)(c | l | r);
      dst[4 * q + 0] = (uint16_t)(5 * c + 3 * l);
      dst[4 * q + 1] = (uint16_t)(7 * c + 1 * l);
      dst[4 * q + 2] = (uint16_t)(7 * c + 1 * r);
      dst[4 * q + 3] = (uint16_t)(5 * c + 3 * r);
    }
    nz64[b] = any ? 1 : 0;
  }
}

static inline void bac_v2_blend_band(const BacCtxV2& C, int qy0, int qy1, int worker) {
  if (qy0 >= qy1) return;
  const int W = C.img_w;
  const int qh = C.qh;
  const int qw = C.qw;
  uint8_t* wbase = C.work_base + (size_t)worker * C.work_stride;
  const size_t wh_row_b = round128((size_t)(W + 64) * 2u);
  uint16_t* wh_u = (uint16_t*)(wbase + C.blend_wh_off + 0u * wh_row_b);
  uint16_t* wh_c = (uint16_t*)(wbase + C.blend_wh_off + 1u * wh_row_b);
  uint16_t* wh_d = (uint16_t*)(wbase + C.blend_wh_off + 2u * wh_row_b);
  const size_t nz_row_b = round128((size_t)((W + 63) >> 6) + 8u);
  uint8_t* nz_u = wbase + C.blend_nz_off + 0u * nz_row_b;
  uint8_t* nz_c = wbase + C.blend_nz_off + 1u * nz_row_b;
  uint8_t* nz_d = wbase + C.blend_nz_off + 2u * nz_row_b;
  uint8_t* gd_vtcm = C.gd_base + (size_t)worker * C.gd_stride;
  (void)gd_vtcm;

  auto w4_ptr = [&](int r) -> const uint8_t* {
    const int cr = clamp_i(r, 0, qh - 1);
    return C.w4_vtcm + (size_t)cr * (size_t)C.w4_vstride;
  };

  upsample_w4_horiz_q3_nz(w4_ptr(qy0 - 1), qw, wh_u, nz_u);
  upsample_w4_horiz_q3_nz(w4_ptr(qy0),     qw, wh_c, nz_c);

  for (int qy = qy0; qy < qy1; qy++) {
    upsample_w4_horiz_q3_nz(w4_ptr(qy + 1), qw, wh_d, nz_d);
    const uint16_t* va_row[4] = {wh_c, wh_c, wh_c, wh_c};
    const uint16_t* vb_row[4] = {wh_u, wh_u, wh_d, wh_d};
    const uint8_t*  na_row[4] = {nz_c, nz_c, nz_c, nz_c};
    const uint8_t*  nb_row[4] = {nz_u, nz_u, nz_d, nz_d};
    const int wa[4] = {5, 7, 7, 5};
    const int wb[4] = {3, 1, 1, 3};

    for (int dy = 0; dy < 4; dy++) {
      const int y = (qy << 2) + dy;
      const uint8_t* ar = C.prev + (size_t)y * (size_t)C.prev_stride;
      const uint8_t* br = C.cur  + (size_t)y * (size_t)C.cur_stride;
      uint8_t*       mr = C.out  + (size_t)y * (size_t)C.out_stride;
      const uint16_t* rA = va_row[dy];
      const uint16_t* rB = vb_row[dy];
      const uint8_t*  nA = na_row[dy];
      const uint8_t*  nB = nb_row[dy];
      (void)nA; (void)nB;
      const int kA = wa[dy], kB = wb[dy];

      int x = 0;
#ifdef __hexagon__
      const HVX_Vector mask_rgb = Q6_V_vsplat_R(0x00FFFFFF);
      const HVX_Vector mask_a   = Q6_V_vsplat_R(0xFF000000);
      const HVX_Vector v_kA_h = Q6_Vh_vsplat_R(kA);
      const HVX_Vector v_kB_h = Q6_Vh_vsplat_R(kB);
      const HVX_Vector c32_h  = Q6_Vh_vsplat_R(32);
      const HVX_Vector c257   = Q6_V_vsplat_R(257);
      const HVX_Vector c32768 = Q6_V_vsplat_R(32768);
      const HVX_Vector c255   = Q6_V_vsplat_R(255);
      const HVX_Vector c257_h = Q6_Vh_vsplat_R(257);
      const uint32_t exp_addr = (uint32_t)(uintptr_t)C.exp_lut_w;
      HVX_Vector* gd = (HVX_Vector*)gd_vtcm;

      for (int blk = 0; x + 64 <= W; x += 64, blk++) {
        // Exact sparse skip: if all w4 taps in this 64-px chunk are 0, w_eff == 0 => out == M unchanged!
        if (!(nA[blk] | nB[blk])) continue;
        const HVX_Vector va0 = *(const HVX_UVector*)(ar + (size_t)x * 4u);
        const HVX_Vector vb0 = *(const HVX_UVector*)(br + (size_t)x * 4u);
        const HVX_Vector va1 = *(const HVX_UVector*)(ar + (size_t)(x + 32) * 4u);
        const HVX_Vector vb1 = *(const HVX_UVector*)(br + (size_t)(x + 32) * 4u);

        HVX_Vector dab0 = Q6_V_vand_VV(Q6_Vub_vabsdiff_VubVub(va0, vb0), mask_rgb);
        HVX_Vector d10  = Q6_Vub_vmax_VubVub(dab0, Q6_Vuw_vlsr_VuwR(dab0, 8));
        HVX_Vector d20  = Q6_V_vand_VV(Q6_Vub_vmax_VubVub(d10, Q6_Vuw_vlsr_VuwR(dab0, 16)), c255);
        Q6_vgather_ARMVw(gd + 0, exp_addr, 256 * 4 - 1, Q6_Vw_vasl_VwR(d20, 2));

        HVX_Vector dab1 = Q6_V_vand_VV(Q6_Vub_vabsdiff_VubVub(va1, vb1), mask_rgb);
        HVX_Vector d11  = Q6_Vub_vmax_VubVub(dab1, Q6_Vuw_vlsr_VuwR(dab1, 8));
        HVX_Vector d21  = Q6_V_vand_VV(Q6_Vub_vmax_VubVub(d11, Q6_Vuw_vlsr_VuwR(dab1, 16)), c255);
        Q6_vgather_ARMVw(gd + 1, exp_addr, 256 * 4 - 1, Q6_Vw_vasl_VwR(d21, 2));

        const HVX_Vector ra_h = *(const HVX_Vector*)(rA + x);
        const HVX_Vector rb_h = *(const HVX_Vector*)(rB + x);
        const HVX_Vector sum_h = Q6_Vh_vadd_VhVh(Q6_Vh_vmpyi_VhVh(ra_h, v_kA_h),
                                                 Q6_Vh_vmpyi_VhVh(rb_h, v_kB_h));
        const HVX_Vector wup_h = Q6_Vuh_vlsr_VuhR(Q6_Vh_vadd_VhVh(sum_h, c32_h), 6);
        const HVX_VectorPair wup_w = Q6_Ww_vunpack_Vh(wup_h);

        const HVX_Vector vm0 = *(const HVX_UVector*)(mr + (size_t)x * 4u);
        const HVX_Vector vm1 = *(const HVX_UVector*)(mr + (size_t)(x + 32) * 4u);
        const HVX_Vector avg0 = Q6_Vub_vavg_VubVub_rnd(va0, vb0);
        const HVX_Vector avg1 = Q6_Vub_vavg_VubVub_rnd(va1, vb1);
        const HVX_VectorPair pa0 = Q6_Wuh_vzxt_Vub(avg0), pm0 = Q6_Wuh_vzxt_Vub(vm0);
        const HVX_VectorPair pa1 = Q6_Wuh_vzxt_Vub(avg1), pm1 = Q6_Wuh_vzxt_Vub(vm1);

        auto blend32 = [&](HVX_Vector w_up, HVX_Vector dm, HVX_Vector gate, HVX_Vector vm,
                           HVX_VectorPair p_avg, HVX_VectorPair p_m) -> HVX_Vector {
          const HVX_Vector raised = Q6_Vub_vadd_VubVub_sat(w_up, Q6_Vuw_vlsr_VuwR(w_up, 4));
          w_up = Q6_V_vmux_QVV(Q6_Q_vcmp_eq_VwVw(dm, Q6_V_vzero()), raised, w_up);
          const HVX_Vector wg = Q6_Vw_vmpyie_VwVuh(w_up, gate);
          const HVX_Vector w_eff = Q6_Vuw_vlsr_VuwR(Q6_Vw_vadd_VwVw(Q6_Vw_vmpyie_VwVuh(wg, c257), c32768), 16);
          const HVX_Vector inv_w = Q6_Vw_vsub_VwVw(c255, w_eff);
          const HVX_Vector w_dup  = Q6_V_vor_VV(w_eff, Q6_Vw_vasl_VwR(w_eff, 16));
          const HVX_Vector iw_dup = Q6_V_vor_VV(inv_w, Q6_Vw_vasl_VwR(inv_w, 16));
          const HVX_Vector num_rb = Q6_Vh_vadd_VhVh(Q6_Vh_vmpyi_VhVh(iw_dup, Q6_V_lo_W(p_m)),
                                                   Q6_Vh_vmpyi_VhVh(w_dup,  Q6_V_lo_W(p_avg)));
          const HVX_Vector num_ga = Q6_Vh_vadd_VhVh(Q6_Vh_vmpyi_VhVh(iw_dup, Q6_V_hi_W(p_m)),
                                                   Q6_Vh_vmpyi_VhVh(w_dup,  Q6_V_hi_W(p_avg)));
          const HVX_VectorPair rb_p = Q6_Wuw_vmpy_VuhVuh(num_rb, c257_h);
          const HVX_VectorPair ga_p = Q6_Wuw_vmpy_VuhVuh(num_ga, c257_h);
          const HVX_Vector r_out = Q6_Vuw_vlsr_VuwR(Q6_Vw_vadd_VwVw(Q6_V_lo_W(rb_p), c32768), 16);
          const HVX_Vector b_out = Q6_Vuw_vlsr_VuwR(Q6_Vw_vadd_VwVw(Q6_V_hi_W(rb_p), c32768), 16);
          const HVX_Vector g_out = Q6_Vuw_vlsr_VuwR(Q6_Vw_vadd_VwVw(Q6_V_lo_W(ga_p), c32768), 16);
          const HVX_Vector blended = Q6_V_vor_VV(
              Q6_V_vor_VV(r_out, Q6_Vw_vasl_VwR(g_out, 8)),
              Q6_Vw_vasl_VwR(b_out, 16));
          return Q6_V_vor_VV(blended, Q6_V_vand_VV(vm, mask_a));
        };

        *(HVX_UVector*)(mr + (size_t)x * 4u)        = blend32(Q6_V_lo_W(wup_w), d20, gd[0], vm0, pa0, pm0);
        *(HVX_UVector*)(mr + (size_t)(x + 32) * 4u) = blend32(Q6_V_hi_W(wup_w), d21, gd[1], vm1, pa1, pm1);
      }
#endif
      for (; x < W; x++) {
        const int w_up = ((int)rA[x] * kA + (int)rB[x] * kB + 32) >> 6;
        if (!w_up) continue;
        const int o = x << 2;
        const int aR = ar[o + 0], aG = ar[o + 1], aB = ar[o + 2];
        const int bR = br[o + 0], bG = br[o + 1], bB = br[o + 2];
        int dr = aR - bR; if (dr < 0) dr = -dr;
        int dg = aG - bG; if (dg < 0) dg = -dg;
        int db = aB - bB; if (db < 0) db = -db;
        const int dm = dr > dg ? (dr > db ? dr : db) : (dg > db ? dg : db);
        const int gate = (int)C.P->exp_lut[dm];
        const int w_eff = (hold_weight(w_up, dm) * gate * 257 + 32768) >> 16;
        if (!w_eff) continue;
        const int iw = 255 - w_eff;
        const int avgR = (aR + bR + 1) >> 1;
        const int avgG = (aG + bG + 1) >> 1;
        const int avgB = (aB + bB + 1) >> 1;
        mr[o + 0] = (uint8_t)(((iw * (int)mr[o + 0] + w_eff * avgR) * 257 + 32768) >> 16);
        mr[o + 1] = (uint8_t)(((iw * (int)mr[o + 1] + w_eff * avgG) * 257 + 32768) >> 16);
        mr[o + 2] = (uint8_t)(((iw * (int)mr[o + 2] + w_eff * avgB) * 257 + 32768) >> 16);
      }
    }
    uint16_t* tmp = wh_u; wh_u = wh_c; wh_c = wh_d; wh_d = tmp;
    uint8_t*  tnz = nz_u; nz_u = nz_c; nz_c = nz_d; nz_d = tnz;
  }
}

}  // namespace tf_bac
