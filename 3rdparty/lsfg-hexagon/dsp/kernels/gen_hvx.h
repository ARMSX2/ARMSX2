// SPDX-License-Identifier: GPL-3.0-or-later
// gen_hvx_v2.h -- High-performance LSFG 256_generate (warped 4-tap softmax RGBA8 synthesis) + optional fused
//                 zero-DDR-traffic sparse BacterIA HUD hold blend for Hexagon V73 HVX 128B and host C++.
//
// Fundamental optimizations vs gen_hvx.h:
//   1. Hand-scheduled zero-spill V73 HVX assembly (`gen_asm.h`, generated via kernels/gen/gen_tier2_asm.py):
//        - gen_addr_fast14_blk (91 pkts) / gen_addr_general_blk (99 pkts):
//            pre-scaled displacements (0 m2 for sx/sy), unsigned-range OOB check, vdmpy address math (m1),
//            exact algebraic fast14 logit coordinates (0 m2), packed fxy fractions.
//        - gen_synth_{half,ts}_gather_blk (97 pkts):
//            24 gathers for chunk j+1 software-pipelined & spread (spread=3) behind chunk j arithmetic,
//            vmpa RGBA8 bilinear, packed-Vh logit bilinear, packed-Vh Q14 exp2, 32-entry vlut16 + 1-step NR
//            normalization (PSNR ~65 dB, <= 1 U8 LSB vs stock), streaming 4-tap Q6 blend.
//        - Total: 188 pkts/32px (fast14) / 196 pkts/32px (general) vs stock's 543 pkts/32px + 20 DDR stack spills!
//   2. Row-level OOB check (1 vextract per row instead of 60 per 1080p row!).
//   3. Aligned +128B border layout in prev_ring / cur_ring: zero vmemu stores in copy_rgba_row_to_vtcm,
//      2-pixel black borders on both sides so cx1 == cx0 + 1 unconditionally.
//   4. 4-row micro-band compute dispatch + larger core_h (48 @ R=128) cutting strip barriers & atomic contention.
//   5. Optional fused sparse BacterIA HUD blend directly before the single DDR out_row store:
//        skips moving background chunks via 32-px nz flags, reads prev/cur directly from aligned VTCM ring
//        (eliminating 33.2 MB/frame DDR read-modify-write and 1 full pool dispatch at 1080p!).
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#ifdef __hexagon__
#include <hexagon_types.h>
#include <hvx_hexagon_protos.h>
#include "gen_asm.h"
#include "bac_blend_asm.h"
#endif
#include "rot_rgba_hvx.h"
#include "bac_hold.h"

namespace tf_gen {

constexpr int GEN_MAX_STRIPS = 512;
constexpr int GEN_MAX_PHASES = GEN_MAX_STRIPS * 3 + 1;
constexpr int GEN_MAX_REACH_ROWS = 2048;   // taller flows keep the centred windows

static inline size_t round128(size_t n) { return (n + 127u) & ~(size_t)127u; }
static inline int round64_i(int n) { return (n + 63) & ~63; }

static inline int floor_i(float x) {
  const int i = (int)x;
  return (x < (float)i) ? (i - 1) : i;
}

static inline int clamp_i(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

#ifdef __hexagon__
static inline void l2fetch_row(const void* p, uint32_t stride, uint32_t width, uint32_t rows) {
  if (!p || !width || !rows) return;
  const uint64_t ctl = ((uint64_t)stride << 32) | ((uint64_t)(width > 65535u ? 65535u : width) << 16) | rows;
  __asm__ __volatile__("l2fetch(%0,%1)" : : "r"(p), "r"(ctl) : "memory");
}
#endif

// Exact scalar Q15 exp(dx) for DDR OOB fallback (identical to stock gen_hvx.h).
static inline int32_t exp_neg_q15_scalar(int32_t dx_q10) {
  if (dx_q10 > 0) dx_q10 = 0;
  if (dx_q10 < -16384) dx_q10 = -16384;
  const int32_t sum = (dx_q10 << 16) + dx_q10 * 29012;
  const int32_t z_q16 = sum >> 10;
  const int32_t n = z_q16 >> 16;
  int32_t k = -n;
  if (k > 31) k = 31;
  const int32_t u = (z_q16 & 0xFFFF) >> 1;
  int32_t p = ((356 * u) >> 15) + 1829;
  p = ((p * u) >> 15) + 7869;
  p = ((p * u) >> 15) + 22713;
  p = ((p * u) >> 15) + 32768;
  return p >> k;
}

static inline void norm_weights_q13_scalar(const int32_t wt[4], int32_t a[4]) {
  const int32_t denom = wt[0] + wt[1] + wt[2] + wt[3];
  if (denom <= 0) {
    a[0] = a[1] = a[2] = a[3] = 0;
    return;
  }
  const uint32_t du = (uint32_t)denom;
  int lz = 0;
  for (uint32_t b = 0x80000000u; b && !(du & b); b >>= 1) lz++;
  const int s = lz - 1;
  const int32_t x_q31 = (int32_t)(du << s);
  int32_t y = (int32_t)0x5D413CCDu - (x_q31 >> 1);
  for (int it = 0; it < 2; it++) {
    const int32_t xy = (int32_t)(((int64_t)x_q31 * (int64_t)y) >> 32);
    const int32_t err = 0x20000000 - xy;
    y = (int32_t)(((int64_t)y * (int64_t)err) >> 32) << 4;
  }
  const int shift = 30 - s;
  const int32_t half = (shift > 0) ? (1 << (shift - 1)) : 0;
  for (int k = 0; k < 4; k++) {
    const int32_t p = (int32_t)(((int64_t)(wt[k] << 15) * (int64_t)y) >> 32);
    int32_t ak = (p + half) >> shift;
    if (ak > 8192) ak = 8192;
    if (ak < 0) ak = 0;
    a[k] = ak;
  }
}

// A strip's rows and its windows: the image rows (win_*) and flow rows (db_*) its samples may read from the VTCM rings,
// and the rows each phase-0 task loads first. The previous image (samples k = 0, 2: its ring, db rings 0 and 2) has the
// first four pairs, the current image (k = 1, 3: its ring, db rings 1 and 3) the next four, the same unless
// gen_ctx_init moved one image's window; split: the two images load different rows (each load task serves one).
struct GenStrip {
  int sy0, sy1;
  int win_y0, win_y1;
  int load_y0, load_y1;
  int db_y0, db_y1;
  int db_load0, db_load1;
  int win_b0, win_b1;
  int load_b0, load_b1;
  int dbb_y0, dbb_y1;
  int dbb_load0, dbb_load1;
  int split;
};

// Phase-0 tasks of a strip besides strip 0's clearing one: 4 image rows a task, one flow row of the db rings a task
static inline int gen_load_tasks(const GenStrip& st) {
  if (!st.split) return ((st.load_y1 - st.load_y0 + 3) >> 2) + (st.db_load1 - st.db_load0);
  return ((st.load_y1 - st.load_y0 + 3) >> 2) + ((st.load_b1 - st.load_b0 + 3) >> 2)
         + (st.db_load1 - st.db_load0) + (st.dbb_load1 - st.dbb_load0);
}

struct GenPhase {
  volatile int next;
  volatile int done;
  int total;
};

struct GenCtx {
  // Inputs & outputs
  const uint8_t* prev;
  const uint8_t* cur;
  uint8_t* out;
  int prev_stride, cur_stride, out_stride;
  int img_w, img_h;
  const uint8_t* outg;
  const uint8_t* outda;
  const uint8_t* outdb;
  int ow, oh, ps16;
  int threads;
  // Motion & timestamp constants
  int32_t scale_a_q, scale_b_q;
  int sh_a, sh_b;
  int fast_scale_a, fast_scale_b;
  int fast14;             // 1 if ow * 4 == img_w && oh * 4 == img_h
  int t_half;             // 1 if |t - 0.5| < 1e-5
  int t_extreme;          // 1 if t <= 0.001 || t >= 0.999 (falls back to exact scalar path)
  int32_t rx_q28, ry_q28;
  uint16_t rx_q16, ry_q16;
  int32_t t1_q15, t2_q15;
  // Optional fused sparse BacterIA blend inputs (NULL => disabled)
  const uint8_t* bac_w4;        // quarter-res w4 in VTCM (qw x qh, stride bac_w4_stride)
  int bac_qw, bac_qh, bac_w4_stride;
  const uint8_t* bac_exp_lut8;  // 256-entry U8 exp_lut (for scalar OOB path)
  uint8_t* bac_tab_vtcm;        // 7-vector constant + vlut16 exp_lut[0..95] table in VTCM (0 gathers!)
  // VTCM layout
  uint8_t* prev_ring;
  uint8_t* cur_ring;
  uint8_t* db_ring[4];
  int R, R_db;
  int img_rsw, db_rsw;
  int32_t irsw4, dbrsw4;        // 4 | (rsw << 16) for vdmpy
  uint32_t img_region, db_region;
  uint32_t gb[8];               // [prev, cur, db0, db1, db2, db3, img_region, db_region]
  int core_h, halo;
  int n_strips;
  // Shared constant vector tables in VTCM (16 + 16 vectors)
  uint8_t* ta_vtcm;             // 16 vectors for gen_addr_*_blk
  uint8_t* ts_vtcm;             // 16 vectors for gen_synth_*_blk
  uint16_t lut32[32];           // host mirror of 32-entry reciprocal LUT (Q15 unsigned)
  // Shared horizontal upsample tables for g/d in VTCM
  int w_p64, ow_p64;
  int n_xchunks;
  uint16_t* gx_off0;
  uint16_t* gx_off1;
  uint16_t* gx_w0;
  uint16_t* gx_w1;
  uint16_t* gx_base;
  uint8_t* gx_span;
  uint8_t* gx_lut_idx;
  // Per-worker VTCM scratch
  uint8_t* work_base;
  size_t work_stride;
  size_t vg_off, vd_off, gdh_off, gd_off, fr_off, go_off, stv_off, out_off;
  size_t bac_wup_off;           // 4 rows x round128(w_p64 + 128) uint8_t pre-upsampled w_up per micro-band
  size_t bac_wup_row_b;
  // Optional output pre-rotation (0 = landscape img_w x img_h, 1 = 90 CW img_h x img_w, 3 = 270 CW img_h x img_w)
  int out_rot;
  uint8_t* rot_strip;           // VTCM (preferred) or L2 core_h x rot_strip_stride staging buffer (128B aligned)
  int rot_strip_stride;
  int n_rot_tasks;
  size_t rot_a_off;             // per-worker VTCM scratch (16 vectors = 2048B) for 32x32 HVX transpose
  int flush_out;                // 1: final phase runs 4-thread parallel cache flush of C.out
  // The motion scan (gen_reach_begin / gen_reach_rows, run before gen_ctx_init): per flow row, the extremes of the y
  // components of g and d, channel 1 (the previous image's samples, scale_a) then channel 3 (the current image's,
  // scale_b), and the flow it was taken from; valid once every row is scanned, used by the next gen_ctx_init only.
  struct {
    int16_t rows[GEN_MAX_REACH_ROWS][4];
    const uint8_t* outg;
    const uint8_t* outda;
    int ow, oh, ps16, n_tasks;
    int valid;
  } rch;
  int n_shifted;   // the windows gen_ctx_init moved
  uint32_t cover_hist[GEN_MAX_REACH_ROWS / 4];   // gen_side_cover's histogram (here, not on the caller's stack)
#ifndef __hexagon__
  mutable uint32_t host_ddr_px;   // host only: pixels the scalar path repaired from DDR (tests; atomic adds)
  // host only: where the twin's HUD-hold blend reads the two images (GEN_HOST_BAC_*). gen_ctx_init leaves 0, the
  // DSP's own reads; a test sets another after it, before the workers run. And the weighted pixels that blend
  // read, [image][0 the ring, 1 DDR] (atomic adds).
  int host_bac_src;
  mutable uint32_t host_bac_px[2][2];
#endif
  // Strip schedule and lock-free phase machine
  GenStrip strips[GEN_MAX_STRIPS];
  GenPhase phases[GEN_MAX_PHASES];
  int n_phases;
  volatile int cur_phase;
};

static inline void compute_scale_q(float val, int32_t& q_out, int& sh_out) {
  int sh = 14;
  while (sh > 2 && val * (float)(1 << sh) > 32767.0f) sh--;
  int32_t q = (int32_t)(val * (float)(1 << sh) + 0.5f);
  if (q > 32767) q = 32767;
  if (q < 0) q = 0;
  q_out = q;
  sh_out = sh;
}

static inline void fill_v32(uint8_t* base, int slot, int32_t val) {
  int32_t* p = (int32_t*)(base + (size_t)slot * 128u);
  for (int i = 0; i < 32; i++) p[i] = val;
}
static inline void fill_v16(uint8_t* base, int slot, uint16_t val) {
  uint16_t* p = (uint16_t*)(base + (size_t)slot * 128u);
  for (int i = 0; i < 64; i++) p[i] = val;
}
static inline void fill_v16_pair(uint8_t* base, int slot, uint16_t even_v, uint16_t odd_v) {
  uint16_t* p = (uint16_t*)(base + (size_t)slot * 128u);
  for (int i = 0; i < 32; i++) { p[2 * i] = even_v; p[2 * i + 1] = odd_v; }
}

// The motion scan, before gen_ctx_init: the extremes of the y components of g and d in every flow row (channel 1,
// then channel 3). A pixel's g and d are bilinear in two flow rows and two columns (weights summing to one, rounded),
// so each lies between the extremes of the rows it reads; scaled by the timestamp they bound the image rows its
// samples land on. gen_reach_begin returns the number of tasks for gen_reach_rows (8 flow rows a task; 0: no scan,
// the windows stay centred); the caller runs them (the worker pool, with HVX), then sets C.rch.valid = 1.
static inline int gen_reach_begin(GenCtx& C, const uint8_t* outg, const uint8_t* outda, int ow, int oh, int ps16,
                                  float t) {
  C.rch.valid = 0;
  C.rch.outg = outg; C.rch.outda = outda;
  C.rch.ow = ow; C.rch.oh = oh; C.rch.ps16 = ps16;
  const bool want = ow >= 1 && oh >= 1 && oh <= GEN_MAX_REACH_ROWS && t > 0.001f && t < 0.999f;
  C.rch.n_tasks = want ? (oh + 7) >> 3 : 0;
  return C.rch.n_tasks;
}

static inline void gen_reach_rows(GenCtx& C, int task) {
  const size_t row_b = 4u * (size_t)C.rch.ps16;
  const int ow = C.rch.ow;
  const int r1 = (task + 1) * 8 < C.rch.oh ? (task + 1) * 8 : C.rch.oh;
  for (int r = task * 8; r < r1; r++) {
    for (int k = 0; k < 2; k++) {
      int lo = 32767, hi = -32768;
      for (int src = 0; src < 2; src++) {
        const uint16_t* p = (const uint16_t*)((src ? C.rch.outda : C.rch.outg) + (size_t)r * row_b +
                                              (size_t)(1 + 2 * k) * (size_t)C.rch.ps16);
#ifdef __hexagon__
        if (ow >= 64) {   // 64 at a time (the last vector overlaps the one before it), then across the lanes
          const HVX_Vector flip = Q6_Vh_vsplat_R((int16_t)0x8000);
          HVX_Vector vlo = Q6_Vh_vsplat_R(32767), vhi = Q6_Vh_vsplat_R(-32768);
          for (int x = 0; x < ow; x += 64) {
            const int xs = x + 64 <= ow ? x : ow - 64;
            const HVX_Vector v = Q6_V_vxor_VV(*(const HVX_UVector*)(p + xs), flip);
            vlo = Q6_Vh_vmin_VhVh(vlo, v);
            vhi = Q6_Vh_vmax_VhVh(vhi, v);
          }
          for (int s = 64; s >= 2; s >>= 1) {
            vlo = Q6_Vh_vmin_VhVh(vlo, Q6_V_vror_VR(vlo, s));
            vhi = Q6_Vh_vmax_VhVh(vhi, Q6_V_vror_VR(vhi, s));
          }
          const int l = (int16_t)(uint16_t)(Q6_R_vextract_VR(vlo, 0) & 0xffff);
          const int h = (int16_t)(uint16_t)(Q6_R_vextract_VR(vhi, 0) & 0xffff);
          if (l < lo) lo = l;
          if (h > hi) hi = h;
          continue;
        }
#endif
        for (int x = 0; x < ow; x++) {
          const int v = (int16_t)(p[x] ^ 0x8000u);
          if (v < lo) lo = v;
          if (v > hi) hi = v;
        }
      }
      C.rch.rows[r][2 * k] = (int16_t)lo;
      C.rch.rows[r][2 * k + 1] = (int16_t)hi;
    }
  }
}

// The window of R rows (its first row in w0) that holds the most of one image's samples (side 0: previous, 1: current)
// in rows [sy0, sy1): a histogram, in 4-row bins, of the rows those samples land on (from every other column of the
// flow rows the strip interpolates), each counted as held when the strip's rows around it fit too. True when that
// window holds clearly more than [c0, c1), the window the strip has.
static inline bool gen_side_cover(GenCtx& C, int side, int sy0, int sy1, int c0, int c1, int& w0) {
  constexpr int NB = GEN_MAX_REACH_ROWS / 4;
  const int nb = (C.img_h + 3) >> 2;
  if (nb > NB) return false;
  uint32_t* const hist = C.cover_hist;
  for (int b = 0; b < nb; b++) hist[b] = 0;
  auto flow_row = [&](int y) {
    float gy = ((float)y + 0.5f) * ((float)C.oh / (float)C.img_h) - 0.5f;
    if (gy < 0.0f) gy = 0.0f;
    if (gy > (float)(C.oh - 1)) gy = (float)(C.oh - 1);
    return clamp_i(floor_i(gy), 0, C.oh - 1);
  };
  const int r0 = clamp_i(flow_row(sy0) - 1, 0, C.oh - 1);
  const int r1 = clamp_i(flow_row(sy1 - 1) + 2, 0, C.oh - 1);
  const int32_t q = side ? C.scale_b_q : C.scale_a_q;
  const int sh = side ? C.sh_b : C.sh_a;
  const int32_t half = 1 << (sh - 1);
  const int mid = (sy0 + sy1) >> 1;
  const size_t row_b = 4u * (size_t)C.ps16;
  int total = 0;
  for (int r = r0; r <= r1; r++) {
    for (int src = 0; src < 2; src++) {
      const uint16_t* p = (const uint16_t*)((src ? C.outda : C.outg) + (size_t)r * row_b +
                                            (size_t)(1 + 2 * side) * (size_t)C.ps16);
      for (int x = 0; x < C.ow; x += 2) {
        const int32_t v = (int16_t)(p[x] ^ 0x8000u);
        const int tr = mid + (((v * q + half) >> sh) >> 8);
        if ((unsigned)tr >= (unsigned)C.img_h) continue;   // outside the image: read as zero, held by any window
        hist[tr >> 2]++;
        total++;
      }
    }
  }
  if (total == 0) return false;
  // a sample landing on row tr is held, for every row of the strip, by windows [w, w + R) with w <= tr - hh and
  // tr + hh + 1 < w + R (hh: half the strip's height): a run of (R - 2 hh - 2) / 4 bins from the window's first
  const int hh = (sy1 - sy0 + 1) >> 1;
  const int run = (C.R - 2 * hh - 2) >> 2;
  if (run < 1) return false;
  auto held = [&](int a0, int a1) {   // samples landing on rows [a0, a1), whole bins only
    int n = 0;
    for (int b = (a0 > 0 ? a0 + 3 : 0) >> 2; b < nb && 4 * b + 4 <= a1; b++) n += (int)hist[b];
    return n;
  };
  int best = -1, best_b = 0, cnt = 0;   // the run of bins [b, b + run) holding the most
  const int last = nb - run > 0 ? nb - run : 0;
  for (int b = 0; b < run && b < nb; b++) cnt += (int)hist[b];
  for (int b = 0;; b++) {
    if (cnt > best) { best = cnt; best_b = b; }
    if (b >= last) break;
    cnt += (int)hist[b + run] - (int)hist[b];
  }
  const int now = held(c0 + hh, c1 - hh - 1);
  if (best <= now + (total >> 4) + 16) return false;
  w0 = clamp_i(best_b * 4 - hh, 0, C.img_h - C.R > 0 ? C.img_h - C.R : 0);
  return true;
}

// The image rows [need0, need1) that one image's samples (side 0: previous, 1: current) of rows [sy0, sy1) read
// (rows iy0 and iy0 + 1 of each bilinear sample), from the reach of the flow rows those rows interpolate (one more on
// each side), clipped to the image.
static inline void gen_side_need(const GenCtx& C, int side, int sy0, int sy1, int& need0, int& need1) {
  auto flow_row = [&](int y) {   // gen_compute_row's gy0
    float gy = ((float)y + 0.5f) * ((float)C.oh / (float)C.img_h) - 0.5f;
    if (gy < 0.0f) gy = 0.0f;
    if (gy > (float)(C.oh - 1)) gy = (float)(C.oh - 1);
    return clamp_i(floor_i(gy), 0, C.oh - 1);
  };
  const int r0 = clamp_i(flow_row(sy0) - 1, 0, C.oh - 1);
  const int r1 = clamp_i(flow_row(sy1 - 1) + 2, 0, C.oh - 1);
  int mn = 32767, mx = -32768;
  for (int r = r0; r <= r1; r++) {
    if (C.rch.rows[r][2 * side] < mn) mn = C.rch.rows[r][2 * side];
    if (C.rch.rows[r][2 * side + 1] > mx) mx = C.rch.rows[r][2 * side + 1];
  }
  const int32_t q = side ? C.scale_b_q : C.scale_a_q;
  const int sh = side ? C.sh_b : C.sh_a;
  const int32_t half = 1 << (sh - 1);
  const int32_t lo = (mn * q + half) >> sh, hi = (mx * q + half) >> sh;   // Q8 rows
  need0 = sy0 + (lo >> 8);
  need1 = sy1 - 1 + (hi >> 8) + 2;
  if (need0 < 0) need0 = 0;
  if (need1 > C.img_h) need1 = C.img_h;
  if (need1 < need0) need1 = need0;
}

// A window [w0, w1) (at most R rows) against the rows a ring holds, [held0, held1) (row r in slot r & (R - 1)): the
// rows to load, [load0, load1), and what the ring holds after. Rows past the held ones load on top of them (evicting
// only rows below w1 - R); a window elsewhere loads whole.
static inline void gen_ring_take(int& held0, int& held1, int w0, int w1, int R, int& load0, int& load1) {
  if (w0 >= held0 && w0 <= held1) {
    load0 = held1;
    load1 = w1 > held1 ? w1 : held1;
    if (w1 > held1) {
      held1 = w1;
      if (held0 < held1 - R) held0 = held1 - R;
    }
  } else {
    load0 = w0;
    load1 = w1;
    held0 = w0;
    held1 = w1;
  }
}

static inline bool gen_ctx_init(GenCtx& C,
                                const uint8_t* prev, int prev_stride,
                                const uint8_t* cur, int cur_stride,
                                uint8_t* out, int out_stride,
                                int img_w, int img_h,
                                const uint8_t* outg, const uint8_t* outda, const uint8_t* outdb,
                                int ow, int oh, int ps16,
                                float t, float ris,
                                uint8_t* vtcm, size_t vtcm_bytes, int threads,
                                const uint8_t* bac_w4 = nullptr, int bac_w4_stride = 0,
                                const uint8_t* bac_exp_lut8 = nullptr,
                                int out_rot = 0, uint8_t* rot_strip = nullptr, int rot_strip_stride = 0,
                                int flush_out = 0) {
  if (!prev || !cur || !out || !outg || !outda || !outdb || !vtcm) return false;
  if (img_w < 1 || img_h < 1 || ow < 1 || oh < 1 || threads < 1) return false;
  if (img_w > 8192 || img_h > 8192 || ow > img_w * 7 || oh > img_h * 7) return false;
  if (out_rot != 0 && out_rot != 1 && out_rot != 3) return false;
  if (out_rot != 0 && (!rot_strip || rot_strip_stride < img_w * 4)) return false;
  const int min_out_stride = out_rot ? (img_h * 4) : (img_w * 4);
  if (prev_stride < img_w * 4 || cur_stride < img_w * 4 || out_stride < min_out_stride) return false;
  if (!(ris > 0.0f) || !(t >= 0.0f && t <= 1.0f)) return false;

  // The motion scan (run before this call) is kept; everything else is cleared. It is used for this flow only, once.
  const bool reach_ok = C.rch.valid && C.rch.outg == outg && C.rch.outda == outda && C.rch.ow == ow &&
                        C.rch.oh == oh && C.rch.ps16 == ps16 && t > 0.001f && t < 0.999f;
  {
    uint8_t* const c0 = (uint8_t*)&C;
    uint8_t* const k0 = (uint8_t*)&C.rch;
    uint8_t* const k1 = k0 + sizeof(C.rch);
    memset(c0, 0, (size_t)(k0 - c0));
    memset(k1, 0, (size_t)(c0 + sizeof(C) - k1));
    C.rch.valid = 0;
  }
  C.prev = prev; C.cur = cur; C.out = out;
  C.prev_stride = prev_stride; C.cur_stride = cur_stride; C.out_stride = out_stride;
  C.img_w = img_w; C.img_h = img_h;
  C.outg = outg; C.outda = outda; C.outdb = outdb;
  C.ow = ow; C.oh = oh; C.ps16 = ps16;
  C.threads = threads;
  C.out_rot = out_rot;
  C.rot_strip = rot_strip;
  C.rot_strip_stride = rot_strip_stride;

  compute_scale_q(ris * 2.0f * t, C.scale_a_q, C.sh_a);
  compute_scale_q(ris * 2.0f * (1.0f - t), C.scale_b_q, C.sh_b);
  C.fast_scale_a = (C.scale_a_q == (1 << C.sh_a)) ? 1 : 0;
  C.fast_scale_b = (C.scale_b_q == (1 << C.sh_b)) ? 1 : 0;
  C.fast14 = (ow * 4 == img_w && oh * 4 == img_h) ? 1 : 0;
  const float dt = t - 0.5f;
  C.t_half = (dt > -1e-5f && dt < 1e-5f) ? 1 : 0;
  C.t_extreme = (t <= 0.001f || t >= 0.999f) ? 1 : 0;

  C.rx_q28 = (int32_t)(((double)ow * 268435456.0) / (double)img_w + 0.5);
  C.ry_q28 = (int32_t)(((double)oh * 268435456.0) / (double)img_h + 0.5);
  const int rx16 = clamp_i((int)(((double)ow * 65536.0) / (double)img_w + 0.5), 0, 65535);
  const int ry16 = clamp_i((int)(((double)oh * 65536.0) / (double)img_h + 0.5), 0, 65535);
  C.rx_q16 = (uint16_t)rx16;
  C.ry_q16 = (uint16_t)ry16;
  C.t1_q15 = clamp_i((int)((1.0f - t) * 32768.0f + 0.5f), 0, 32768);
  C.t2_q15 = 32768 - C.t1_q15;

  if (bac_w4 && bac_exp_lut8 && bac_w4_stride > 0 && (img_w >= 4) && (img_h >= 4)) {
    C.bac_w4 = bac_w4;
    C.bac_qw = img_w >> 2;
    C.bac_qh = img_h >> 2;
    C.bac_w4_stride = bac_w4_stride;
    C.bac_exp_lut8 = bac_exp_lut8;
  }

  C.w_p64 = round64_i(img_w);
  C.ow_p64 = round64_i(ow);
  C.n_xchunks = C.w_p64 >> 6;

  const uintptr_t aligned = ((uintptr_t)vtcm + 127u) & ~(uintptr_t)127u;
  const size_t align_pad = (size_t)(aligned - (uintptr_t)vtcm);
  if (align_pad >= vtcm_bytes) return false;
  uint8_t* p = (uint8_t*)aligned;
  size_t rem = vtcm_bytes - align_pad;

  // 1. Shared horizontal upsample tables for g/d + constant tables (ta, ts) + optional bac vlut16 table
  const size_t gx_b = round128((size_t)C.w_p64 * 2u);
  const size_t gx_meta_b = round128((size_t)C.n_xchunks * 2u);
  const size_t gx_span_b = round128((size_t)C.n_xchunks);
  const size_t gx_lut_b = round128((size_t)C.n_xchunks * 128u);
  const size_t const_b = 32u * 128u;
  const size_t bac_tab_b = C.bac_w4 ? (7u * 128u) : 0u;
  if (rem < 4u * gx_b + gx_meta_b + gx_span_b + gx_lut_b + const_b + bac_tab_b) return false;
  C.gx_off0 = (uint16_t*)p; p += gx_b;
  C.gx_off1 = (uint16_t*)p; p += gx_b;
  C.gx_w0 = (uint16_t*)p; p += gx_b;
  C.gx_w1 = (uint16_t*)p; p += gx_b;
  C.gx_base = (uint16_t*)p; p += gx_meta_b;
  C.gx_span = p; p += gx_span_b;
  C.gx_lut_idx = p; p += gx_lut_b;
  C.ta_vtcm = p; p += 16u * 128u;
  C.ts_vtcm = p; p += 16u * 128u;
  if (C.bac_w4) {
    C.bac_tab_vtcm = p;
    fill_v32(C.bac_tab_vtcm, 0, 0x00FFFFFF);
    fill_v32(C.bac_tab_vtcm, 1, (int32_t)0xFF000000u);
    memset(C.bac_tab_vtcm + 2u * 128u, 96, 128u);
    fill_v16(C.bac_tab_vtcm, 3, 128u);
    for (int t = 0; t < 3; t++) {
      uint16_t* dst = (uint16_t*)(C.bac_tab_vtcm + (size_t)(4 + t) * 128u);
      for (int i = 0; i < 32; i++) {
        const uint16_t v = (uint16_t)C.bac_exp_lut8[t * 32 + i];
        dst[2 * i + 0] = v;
        dst[2 * i + 1] = v;
      }
    }
    p += bac_tab_b;
  }
  rem -= 4u * gx_b + gx_meta_b + gx_span_b + gx_lut_b + const_b + bac_tab_b;

  const float ow_over_w = (float)ow / (float)img_w;
  for (int x = 0; x < C.w_p64; x++) {
    if (x < img_w) {
      float gx = ((float)x + 0.5f) * ow_over_w - 0.5f;
      if (gx < 0.0f) gx = 0.0f;
      if (gx > (float)(ow - 1)) gx = (float)(ow - 1);
      const int i0 = clamp_i(floor_i(gx), 0, ow - 1);
      const int i1 = i0 + 1 < ow ? i0 + 1 : ow - 1;
      int w1 = clamp_i((int)((gx - (float)i0) * 16384.0f + 0.5f), 0, 16384);
      C.gx_off0[x] = (uint16_t)(i0 * 2);
      C.gx_off1[x] = (uint16_t)(i1 * 2);
      C.gx_w1[x] = (uint16_t)w1;
      C.gx_w0[x] = (uint16_t)(16384 - w1);
    } else {
      const int last = ow - 1;
      C.gx_off0[x] = (uint16_t)(last * 2); C.gx_off1[x] = (uint16_t)(last * 2);
      C.gx_w0[x] = 16384; C.gx_w1[x] = 0;
    }
  }
  for (int c = 0; c < C.n_xchunks; c++) {
    const int x0 = c << 6;
    int mn = ow - 1, mx = 0;
    for (int k = 0; k < 64; k++) {
      const int i0 = C.gx_off0[x0 + k] >> 1;
      const int i1 = C.gx_off1[x0 + k] >> 1;
      if (i0 < mn) mn = i0;
      if (i1 < mn) mn = i1;
      if (i0 > mx) mx = i0;
      if (i1 > mx) mx = i1;
    }
    const int span = mx - mn + 1;
    C.gx_base[c] = (uint16_t)mn;
    C.gx_span[c] = (uint8_t)(span <= 64 ? span : 255);
    uint8_t* dst = C.gx_lut_idx + (size_t)c * 128u;
    if (span <= 64) {
      for (int k = 0; k < 64; k++) {
        dst[2 * k + 0] = (uint8_t)((C.gx_off0[x0 + k] >> 1) - mn);
        dst[2 * k + 1] = (uint8_t)((C.gx_off1[x0 + k] >> 1) - mn);
      }
    } else {
      memset(dst, 0, 128u);
    }
  }

  // 2. Per-worker VTCM scratch
  const size_t vg_plane_b = round128((size_t)C.ow_p64 * 2u + 128u);
  size_t wo = 0;
  C.vg_off  = wo; wo += 4u * vg_plane_b;
  C.vd_off  = wo; wo += 4u * vg_plane_b;
  C.gdh_off = wo; wo += 16u * 128u;
  C.gd_off  = wo; wo += 48u * 128u;   // double-buffered 2x24 gathered vectors!
  C.fr_off  = wo; wo += 16u * 128u;   // double-buffered 2x8 fraction vectors!
  C.go_off  = wo; wo += 16u * 128u;   // 16 stored gather offsets
  C.stv_off = wo; wo += 12u * 128u;   // [0..11] row/strip constant vectors
  C.out_off = wo; wo += 128u;         // 1 vector staging output
  if (C.bac_w4) {
    C.bac_wup_row_b = round128((size_t)C.w_p64 + 128u);
    C.bac_wup_off = wo;
    wo += 4u * C.bac_wup_row_b;
  }
  if (C.out_rot) {
    C.rot_a_off = wo;
    wo += 16u * 128u;
  }
  C.work_stride = round128(wo);
  const size_t work_total = (size_t)threads * C.work_stride;
  if (rem < work_total + 1024u) return false;
  C.work_base = p;
  p += work_total;
  rem -= work_total;

  // 3. Aligned +128B border rolling ring layout (cols 30,31 = black; cols 32..32+img_w-1 = pixels;
  //    cols 32+img_w, 32+img_w+1 = black). Guarantees aligned vmem stores AND cx1 == cx0 + 1!
  C.img_rsw = (int)round128((size_t)(32 + img_w + 2) * 4u);
  C.db_rsw  = (int)round128((size_t)(ow + 2) * 4u + 128u);
  if (C.img_rsw > 32767 || C.db_rsw > 32767) return false;  // vdmpy uses signed int16 stride!
  C.irsw4  = 4 | (C.img_rsw << 16);
  C.dbrsw4 = 4 | (C.db_rsw << 16);

  int best_R = 0, best_Rdb = 0;
  const int R_cand[] = {128, 64, 32, 16, 8};
  const int Rdb_cand[] = {64, 32, 16, 8};
  for (int i = 0; i < 5 && !best_R; i++) {
    const int Rc = R_cand[i];
    const int want_db = (Rc * oh + img_h - 1) / img_h + 4;
    for (int j = 3; j >= 0; j--) {
      const int Rdbc = Rdb_cand[j];
      if (Rdbc < want_db && j > 0) continue;
      const size_t img_bytes = round128((size_t)(Rc + 1) * (size_t)C.img_rsw);
      const size_t db_bytes = round128((size_t)(Rdbc + 1) * (size_t)C.db_rsw);
      if (2u * img_bytes + 4u * db_bytes <= rem) { best_R = Rc; best_Rdb = Rdbc; break; }
    }
    if (!best_R) {
      const int Rdbc = 8;
      const size_t img_bytes = round128((size_t)(Rc + 1) * (size_t)C.img_rsw);
      const size_t db_bytes = round128((size_t)(Rdbc + 1) * (size_t)C.db_rsw);
      if (2u * img_bytes + 4u * db_bytes <= rem) { best_R = Rc; best_Rdb = Rdbc; }
    }
  }
  if (!best_R) return false;

  C.R = best_R;
  C.R_db = best_Rdb;
  const size_t img_bytes = round128((size_t)(C.R + 1) * (size_t)C.img_rsw);
  const size_t db_bytes = round128((size_t)(C.R_db + 1) * (size_t)C.db_rsw);
  C.prev_ring = p; p += img_bytes;
  C.cur_ring  = p; p += img_bytes;
  for (int k = 0; k < 4; k++) { C.db_ring[k] = p; p += db_bytes; }
  size_t rem_after = rem - (2u * img_bytes + 4u * db_bytes);
  C.img_region = (uint32_t)((size_t)(C.R + 1) * (size_t)C.img_rsw - 1u);
  C.db_region  = (uint32_t)((size_t)(C.R_db + 1) * (size_t)C.db_rsw - 1u);

  C.gb[0] = (uint32_t)(uintptr_t)C.prev_ring;
  C.gb[1] = (uint32_t)(uintptr_t)C.cur_ring;
  for (int k = 0; k < 4; k++) C.gb[2 + k] = (uint32_t)(uintptr_t)C.db_ring[k];
  C.gb[6] = C.img_region;
  C.gb[7] = C.db_region;

  // Populate constant vector tables ta_vtcm[0..15] and ts_vtcm[0..15]
  fill_v32(C.ta_vtcm, 0, 0x00FF00FF);
  fill_v32(C.ta_vtcm, 1, C.fast14 ? 1023 : 4095);
  fill_v32(C.ta_vtcm, 2, 32);
  fill_v32(C.ta_vtcm, 3, 30);
  fill_v32(C.ta_vtcm, 4, 32 + img_w);
  fill_v32(C.ta_vtcm, 5, img_h);
  fill_v32(C.ta_vtcm, 6, C.R);
  fill_v32(C.ta_vtcm, 7, C.R - 1);
  fill_v32(C.ta_vtcm, 8, ow + 1);
  fill_v32(C.ta_vtcm, 9, oh);
  fill_v32(C.ta_vtcm, 10, C.R_db);
  fill_v32(C.ta_vtcm, 11, C.R_db - 1);
  fill_v32(C.ta_vtcm, 12, 1);
  fill_v32(C.ta_vtcm, 13, C.fast14 ? 384 : 128);
  fill_v32(C.ta_vtcm, 14, 2048);
  fill_v32(C.ta_vtcm, 15, C.rx_q28);

  memset(C.ts_vtcm + 0 * 128u, 2, 128u);               // [0] c2_b (bytes 2)
  fill_v16(C.ts_vtcm, 1, (uint16_t)(int16_t)-10640);   // [1] -10640
  fill_v16(C.ts_vtcm, 2, 29012);                       // [2] 29012
  fill_v16(C.ts_vtcm, 3, 2047);                        // [3] 2047
  fill_v16(C.ts_vtcm, 4, 178);                         // [4] c4
  fill_v16(C.ts_vtcm, 5, 915);                         // [5] c3
  fill_v16(C.ts_vtcm, 6, 3934);                        // [6] c2
  fill_v16(C.ts_vtcm, 7, 11357);                       // [7] c1
  fill_v16(C.ts_vtcm, 8, 16380);                       // [8] c0
  fill_v16(C.ts_vtcm, 9, 0x8000u);                     // [9] 0x8000
  fill_v16_pair(C.ts_vtcm, 10,
                (uint16_t)(C.t1_q15 > 32767 ? 32767 : C.t1_q15),
                (uint16_t)(C.t2_q15 > 32767 ? 32767 : C.t2_q15));
  // [11] pre-shuffled 32-entry Q15 unsigned reciprocal table for vlut16: t01[2*i] = t01[2*i+1] = lut32[i]
  uint16_t* lut_shuf = (uint16_t*)(C.ts_vtcm + 11u * 128u);
  for (int i = 0; i < 32; i++) {
    const double x_mid = 0.5 + ((double)i + 0.5) / 64.0;
    int v = (int)(32768.0 / x_mid + 0.5);
    if (v > 65535) v = 65535;
    C.lut32[i] = (uint16_t)v;
    lut_shuf[2 * i + 0] = (uint16_t)v;
    lut_shuf[2 * i + 1] = (uint16_t)v;
  }
  fill_v32(C.ts_vtcm, 12, 4);                          // [12] 4 (Vw) for o00+4 / o01+4 gathers
  fill_v32(C.ts_vtcm, 13, 32 << 8);                    // [13] 32<<8 (Vw) for base_x step (zero stack spill!)

  // Choose strip height:
  //   - Landscape (out_rot == 0): 48 @ R=128 (halo=40), 24 @ R=64 (halo=20).
  //   - Pre-rotated (out_rot != 0): 32 @ R>=64 (halo=48 @ R=128, aligns 100% of 32x32 HVX output blocks
  //     to 128-byte boundaries and fits rot_strip directly inside leftover VTCM!).
  // Keep core_h a multiple of 4 so 4-row micro-bands align cleanly with quarter-res BacterIA qy rows!
  int core_h = C.out_rot ? ((C.R >= 64) ? 32 : (C.R / 4))
                         : ((C.R >= 128) ? 48 : (C.R >= 64 ? 24 : (C.R / 4)));
  if (core_h < 4) core_h = 4;
  core_h &= ~3;
  if (core_h < 4) core_h = 4;
  const int min_core = ((img_h + GEN_MAX_STRIPS - 1) / GEN_MAX_STRIPS + 3) & ~3;
  if (core_h < min_core) core_h = min_core;
  if (core_h > C.R) core_h = C.R;
  C.core_h = core_h;
  C.halo = (C.R - core_h) / 2;

  // Prefer placing rot_strip directly in leftover VTCM (zero L2 traffic during gen + 1-cycle VTCM reads!).
  if (C.out_rot) {
    const int vtcm_rot_stride = (int)round128((size_t)img_w * 4u);
    const size_t vtcm_rot_bytes = (size_t)core_h * (size_t)vtcm_rot_stride;
    if (vtcm_rot_bytes <= rem_after) {
      C.rot_strip = p;
      C.rot_strip_stride = vtcm_rot_stride;
      p += vtcm_rot_bytes;
      rem_after -= vtcm_rot_bytes;
    }
  }

  // For rot == 1 (px = img_h - 1 - y), align strip 0 height to (img_h & 31) when a multiple of 4
  // (e.g. 16 at 720p, 24 at 1080p) so EVERY subsequent 32-row strip lands on exact px % 32 == 0 (128B aligned!).
  const int rem_top = (C.out_rot == 1 && core_h >= 32) ? (img_h & 31) : 0;
  const int first_h = (rem_top > 0 && (rem_top & 3) == 0 && rem_top < img_h) ? rem_top : core_h;

  int loaded_img = 0;
  int loaded_db = 0;
  // A sample outside its strip's window takes the repair from DDR, about 1.6 us of worker time a pixel; a frame with
  // large vertical motion sent up to half of its pixels there (Tier 2 calls of 100-240 ms). In such motion the two
  // images' samples go opposite ways (the previous image's by t, the current's by 1 - t), so one window cannot hold
  // both, but each image's alone often fits R rows. So each image's window moves to where its samples land when they
  // leave the centred window and fit; those pixels then take the HVX path (<= 1 LSB from the repair, as for any pixel).
  // Until an image's window first moves, its ring loads exactly as before; a frame with no move keeps the schedule.
  // An image whose samples spread wider than R rows takes the window that holds most of them (gen_side_cover).
  const bool use_reach = reach_ok;
  C.n_shifted = 0;
  bool moved[2] = {false, false};
  int held[2][2] = {{0, 0}, {0, 0}};    // image rows each image's ring holds
  int dheld[2][2] = {{0, 0}, {0, 0}};   // flow rows each image's db rings hold
  const float oh_over_h = (float)oh / (float)img_h;
  int s = 0;
  int y_cur = 0;
  while (y_cur < img_h && s < GEN_MAX_STRIPS) {
    const int sh = (s == 0) ? first_h : core_h;
    GenStrip& st = C.strips[s];
    st.sy0 = y_cur;
    st.sy1 = y_cur + sh < img_h ? y_cur + sh : img_h;
    y_cur = st.sy1;
    st.win_y0 = st.sy0 - C.halo > 0 ? st.sy0 - C.halo : 0;
    st.win_y1 = st.sy1 + C.halo < img_h ? st.sy1 + C.halo : img_h;
    if (st.win_y1 - st.win_y0 > C.R) st.win_y0 = st.win_y1 - C.R;
    st.load_y0 = loaded_img;
    st.load_y1 = st.win_y1;
    if (st.load_y1 > loaded_img) loaded_img = st.load_y1;

    int ly0 = floor_i(((float)st.win_y0 + 0.5f) * oh_over_h - 0.5f) - 1;
    int ly1 = floor_i(((float)(st.win_y1 - 1) + 0.5f) * oh_over_h - 0.5f) + 2;
    if (ly0 < 0) ly0 = 0;
    if (ly1 > oh) ly1 = oh;
    if (ly1 - ly0 > C.R_db) {
      const int mid = (ly0 + ly1) >> 1;
      ly0 = clamp_i(mid - (C.R_db >> 1), 0, oh - C.R_db > 0 ? oh - C.R_db : 0);
      ly1 = ly0 + C.R_db < oh ? ly0 + C.R_db : oh;
    }
    if (ly1 < loaded_db) ly1 = loaded_db;
    if (ly1 - ly0 > C.R_db) ly0 = ly1 - C.R_db;
    st.db_y0 = ly0;
    st.db_y1 = ly1;
    st.db_load0 = loaded_db;
    st.db_load1 = ly1;
    if (st.db_load1 > loaded_db) loaded_db = st.db_load1;

    // The current image's window, load and db rows: the same as the previous image's (the centred schedule) ...
    st.win_b0 = st.win_y0; st.win_b1 = st.win_y1;
    st.load_b0 = st.load_y0; st.load_b1 = st.load_y1;
    st.dbb_y0 = st.db_y0; st.dbb_y1 = st.db_y1;
    st.dbb_load0 = st.db_load0; st.dbb_load1 = st.db_load1;
    // ... unless that image's samples leave the centred window: then its window holds them when they fit R rows, or
    // most of them (gen_side_cover), and from that strip on its rings load what each window adds to the rows they hold
    if (use_reach) {
      for (int side = 0; side < 2; side++) {
        int* const win = side ? &st.win_b0 : &st.win_y0;       // [0] w0, [1] w1
        int* const load = side ? &st.load_b0 : &st.load_y0;
        int* const dbw = side ? &st.dbb_y0 : &st.db_y0;
        int* const dbl = side ? &st.dbb_load0 : &st.db_load0;
        int need0 = 0, need1 = 0;
        gen_side_need(C, side, st.sy0, st.sy1, need0, need1);
        const bool out = need0 < win[0] || need1 > win[1];
        int cw0 = 0;
        if (out && need1 - need0 <= C.R) {
          const int w0 = clamp_i(need0 - (C.R - (need1 - need0)) / 2, 0, img_h - C.R > 0 ? img_h - C.R : 0);
          win[0] = w0;
          win[1] = w0 + C.R < img_h ? w0 + C.R : img_h;
          moved[side] = true;
          C.n_shifted++;
        } else if (out && gen_side_cover(C, side, st.sy0, st.sy1, win[0], win[1], cw0)) {
          win[0] = cw0;
          win[1] = cw0 + C.R < img_h ? cw0 + C.R : img_h;
          moved[side] = true;
          C.n_shifted++;
        }
        if (!moved[side]) {   // the centred schedule: the ring holds the last R rows loaded
          held[side][1] = loaded_img;
          held[side][0] = loaded_img - C.R > 0 ? loaded_img - C.R : 0;
          dheld[side][1] = loaded_db;
          dheld[side][0] = loaded_db - C.R_db > 0 ? loaded_db - C.R_db : 0;
          continue;
        }
        int dy0 = floor_i(((float)win[0] + 0.5f) * oh_over_h - 0.5f) - 1;
        int dy1 = floor_i(((float)(win[1] - 1) + 0.5f) * oh_over_h - 0.5f) + 2;
        if (dy0 < 0) dy0 = 0;
        if (dy1 > oh) dy1 = oh;
        if (dy1 - dy0 > C.R_db) {
          const int mid = (dy0 + dy1) >> 1;
          dy0 = clamp_i(mid - (C.R_db >> 1), 0, oh - C.R_db > 0 ? oh - C.R_db : 0);
          dy1 = dy0 + C.R_db < oh ? dy0 + C.R_db : oh;
        }
        gen_ring_take(held[side][0], held[side][1], win[0], win[1], C.R, load[0], load[1]);
        gen_ring_take(dheld[side][0], dheld[side][1], dy0, dy1, C.R_db, dbl[0], dbl[1]);
        win[0] = held[side][0]; win[1] = held[side][1];       // every row the ring holds is valid to read
        dbw[0] = dheld[side][0]; dbw[1] = dheld[side][1];
      }
    }
    st.split = st.load_b0 != st.load_y0 || st.load_b1 != st.load_y1 || st.dbb_load0 != st.db_load0 ||
               st.dbb_load1 != st.db_load1;

    const int n_comp_rows = st.sy1 - st.sy0;
    const int pps = C.out_rot ? 3 : 2;
    const int base = s * pps;
    C.phases[base + 0].next = 0;
    C.phases[base + 0].done = 0;
    C.phases[base + 0].total = (s == 0 ? 1 : 0) + gen_load_tasks(st);

    // 4-row micro-band compute subtasks (cuts atomic contention 4x & shares w4 upsample across 4 rows!)
    C.phases[base + 1].next = 0;
    C.phases[base + 1].done = 0;
    C.phases[base + 1].total = (n_comp_rows + 3) >> 2;

    if (C.out_rot) {
      const int max_t = (img_w + 31) >> 5;
      C.n_rot_tasks = threads < max_t ? threads : (max_t > 0 ? max_t : 1);
      C.phases[base + 2].next = 0;
      C.phases[base + 2].done = 0;
      C.phases[base + 2].total = C.n_rot_tasks;
    }
    s++;
  }
  C.n_strips = s;
  C.n_phases = C.n_strips * (C.out_rot ? 3 : 2);
#ifdef __hexagon__
  if (flush_out && (C.out_stride & 63) == 0 && (((uintptr_t)C.out & 63u) == 0u)) {
    C.flush_out = 1;
    C.phases[C.n_phases].next = 0;
    C.phases[C.n_phases].done = 0;
    C.phases[C.n_phases].total = threads;
    C.n_phases++;
  }
#else
  (void)flush_out;
#endif
  C.cur_phase = 0;
  return true;
}

// Aligned +128B border copy into VTCM ring (ZERO vmemu stores!).
static inline void copy_rgba_row_to_vtcm(uint8_t* dst_row, const uint8_t* src_row, int img_w) {
  uint32_t* w32 = (uint32_t*)dst_row;
  w32[30] = 0u;
  w32[31] = 0u;
  uint8_t* d = dst_row + 128u;
  int x = 0;
#ifdef __hexagon__
  if (((uintptr_t)src_row & 127u) == 0) {
    for (; x + 32 <= img_w; x += 32)
      *(HVX_Vector*)(d + (size_t)x * 4u) = *(const HVX_Vector*)(src_row + (size_t)x * 4u);
  } else {
    for (; x + 32 <= img_w; x += 32)
      *(HVX_Vector*)(d + (size_t)x * 4u) = *(const HVX_UVector*)(src_row + (size_t)x * 4u);
  }
#endif
  if (x < img_w) memcpy(d + (size_t)x * 4u, src_row + (size_t)x * 4u, (size_t)(img_w - x) * 4u);
  w32[32 + img_w + 0] = 0u;
  w32[32 + img_w + 1] = 0u;
}

static inline void copy_outdb_row_to_vtcm(uint32_t* dst_row, const uint16_t* src_row, int ow) {
  dst_row[0] = (uint32_t)(uint16_t)(src_row[0] ^ 0x8000u) << 16;
  int x = 0;
#ifdef __hexagon__
  const HVX_Vector flip = Q6_Vh_vsplat_R((int16_t)0x8000);
  for (; x + 64 <= ow - 1; x += 64) {
    const HVX_Vector a = Q6_V_vxor_VV(*(const HVX_UVector*)(src_row + x), flip);
    const HVX_Vector b = Q6_V_vxor_VV(*(const HVX_UVector*)(src_row + x + 1), flip);
    const HVX_VectorPair pr = Q6_W_vshuff_VVR(b, a, -2);
    *(HVX_UVector*)(dst_row + x + 1)  = Q6_V_lo_W(pr);
    *(HVX_UVector*)(dst_row + x + 33) = Q6_V_hi_W(pr);
  }
#endif
  for (; x < ow - 1; x++) {
    const uint16_t a = (uint16_t)(src_row[x] ^ 0x8000u);
    const uint16_t b = (uint16_t)(src_row[x + 1] ^ 0x8000u);
    dst_row[x + 1] = (uint32_t)a | ((uint32_t)b << 16);
  }
  dst_row[ow] = (uint32_t)(uint16_t)(src_row[ow - 1] ^ 0x8000u);
  dst_row[ow + 1] = 0u;
}

static inline void vinterp_flow4(const uint8_t* planar, int ps16, int ow, int gy0, int gy1, int wy0, int wy1,
                                 uint8_t* dst_base, size_t plane_b) {
  const int row_b = 4 * ps16;
  for (int ch = 0; ch < 4; ch++) {
    const uint16_t* r0 = (const uint16_t*)(planar + (size_t)gy0 * (size_t)row_b + (size_t)ch * (size_t)ps16);
    const uint16_t* r1 = (const uint16_t*)(planar + (size_t)gy1 * (size_t)row_b + (size_t)ch * (size_t)ps16);
    int16_t* d = (int16_t*)(dst_base + (size_t)ch * plane_b);
    int x = 0;
#ifdef __hexagon__
    const HVX_Vector flip = Q6_Vh_vsplat_R((int16_t)0x8000);
    const HVX_Vector v_wy0 = Q6_Vh_vsplat_R((int16_t)wy0);
    const HVX_Vector v_wy1 = Q6_Vh_vsplat_R((int16_t)wy1);
    for (; x < ow; x += 64) {
      const HVX_Vector s0 = Q6_V_vxor_VV(*(const HVX_Vector*)(r0 + x), flip);
      const HVX_Vector s1 = Q6_V_vxor_VV(*(const HVX_Vector*)(r1 + x), flip);
      const HVX_VectorPair w = Q6_Ww_vmpyacc_WwVhVh(Q6_Ww_vmpy_VhVh(s0, v_wy0), s1, v_wy1);
      *(HVX_Vector*)(d + x) = Q6_Vh_vasr_VwVwR_rnd_sat(Q6_V_hi_W(w), Q6_V_lo_W(w), 14);
    }
#else
    for (; x < ow; x++) {
      const int32_t s0 = (int32_t)(int16_t)(r0[x] ^ 0x8000u);
      const int32_t s1 = (int32_t)(int16_t)(r1[x] ^ 0x8000u);
      const int32_t v = (s0 * wy0 + s1 * wy1 + 8192) >> 14;
      d[x] = (int16_t)clamp_i(v, -32768, 32767);
    }
#endif
  }
}

// -----------------------------------------------------------------------------
// Fused sparse BacterIA helpers (100% bit-identical to bacteria_hvx_v2.h!)
// -----------------------------------------------------------------------------
// HVX-vectorized 2D 4x bilinear upsample of 3 quarter-res rows (u, c, d) directly into
// 4 full-res uint8_t w_up rows (dy = 0..3) in VTCM with ZERO intermediate horizontal buffer!
static inline void bac_upsample_w4_4rows_hvx(const uint8_t* w4_u, const uint8_t* w4_c, const uint8_t* w4_d,
                                             int qw, uint8_t* wup_rows[4]) {
#ifdef __hexagon__
  const HVX_Vector c32 = Q6_Vh_vsplat_R(32);
  HVX_Vector prev_u = Q6_Vb_vsplat_R((int8_t)w4_u[0]);
  HVX_Vector prev_c = Q6_Vb_vsplat_R((int8_t)w4_c[0]);
  HVX_Vector prev_d = Q6_Vb_vsplat_R((int8_t)w4_d[0]);

  auto load_lcr = [&](const uint8_t* row, int q0, HVX_Vector& prev_v,
                      HVX_Vector& l_out, HVX_Vector& c_out, HVX_Vector& r_out) {
    const HVX_Vector cur_v = *(const HVX_Vector*)(row + q0);
    l_out = Q6_V_valign_VVR(cur_v, prev_v, 127);
    c_out = cur_v;
    const int rem = qw - q0;
    if (rem > 128) {
      const HVX_Vector nxt_v = *(const HVX_Vector*)(row + q0 + 128);
      r_out = Q6_V_valign_VVR(nxt_v, cur_v, 1);
    } else {
      const HVX_Vector fill_last = Q6_Vb_vsplat_R((int8_t)row[qw - 1]);
      const HVX_Vector cur_cl = (rem < 128) ? Q6_V_vmux_QVV(Q6_Q_vsetq_R(rem), cur_v, fill_last) : cur_v;
      r_out = Q6_V_valign_VVR(fill_last, cur_cl, 1);
    }
    prev_v = cur_v;
  };

  auto horiz_up64 = [&](HVX_Vector l_h, HVX_Vector c_h, HVX_Vector r_h, HVX_Vector out4[4]) {
    const HVX_Vector c5 = Q6_Vh_vadd_VhVh(Q6_Vh_vasl_VhR(c_h, 2), c_h);
    const HVX_Vector c7 = Q6_Vh_vsub_VhVh(Q6_Vh_vasl_VhR(c_h, 3), c_h);
    const HVX_Vector l3 = Q6_Vh_vadd_VhVh(Q6_Vh_vasl_VhR(l_h, 1), l_h);
    const HVX_Vector r3 = Q6_Vh_vadd_VhVh(Q6_Vh_vasl_VhR(r_h, 1), r_h);
    const HVX_Vector t0 = Q6_Vh_vadd_VhVh(c5, l3);
    const HVX_Vector t1 = Q6_Vh_vadd_VhVh(c7, l_h);
    const HVX_Vector t2 = Q6_Vh_vadd_VhVh(c7, r_h);
    const HVX_Vector t3 = Q6_Vh_vadd_VhVh(c5, r3);
    const HVX_VectorPair p01 = Q6_W_vshuff_VVR(t1, t0, -2);
    const HVX_VectorPair p23 = Q6_W_vshuff_VVR(t3, t2, -2);
    const HVX_VectorPair q01 = Q6_W_vshuff_VVR(Q6_V_lo_W(p23), Q6_V_lo_W(p01), -4);
    const HVX_VectorPair q23 = Q6_W_vshuff_VVR(Q6_V_hi_W(p23), Q6_V_hi_W(p01), -4);
    out4[0] = Q6_V_lo_W(q01);
    out4[1] = Q6_V_hi_W(q01);
    out4[2] = Q6_V_lo_W(q23);
    out4[3] = Q6_V_hi_W(q23);
  };

  auto vblend128 = [&](HVX_Vector a0, HVX_Vector a1, HVX_Vector b0, HVX_Vector b1, bool w53) -> HVX_Vector {
    HVX_Vector r0, r1;
    if (w53) {
      r0 = Q6_Vuh_vlsr_VuhR(Q6_Vh_vadd_VhVh(Q6_Vh_vadd_VhVh(Q6_Vh_vadd_VhVh(Q6_Vh_vasl_VhR(a0, 2), a0),
                                                             Q6_Vh_vadd_VhVh(Q6_Vh_vasl_VhR(b0, 1), b0)), c32), 6);
      r1 = Q6_Vuh_vlsr_VuhR(Q6_Vh_vadd_VhVh(Q6_Vh_vadd_VhVh(Q6_Vh_vadd_VhVh(Q6_Vh_vasl_VhR(a1, 2), a1),
                                                             Q6_Vh_vadd_VhVh(Q6_Vh_vasl_VhR(b1, 1), b1)), c32), 6);
    } else {
      r0 = Q6_Vuh_vlsr_VuhR(Q6_Vh_vadd_VhVh(Q6_Vh_vadd_VhVh(Q6_Vh_vsub_VhVh(Q6_Vh_vasl_VhR(a0, 3), a0), b0), c32), 6);
      r1 = Q6_Vuh_vlsr_VuhR(Q6_Vh_vadd_VhVh(Q6_Vh_vadd_VhVh(Q6_Vh_vsub_VhVh(Q6_Vh_vasl_VhR(a1, 3), a1), b1), c32), 6);
    }
    return Q6_Vb_vpacke_VhVh(r1, r0);
  };

  const int W = qw << 2;
  for (int q0 = 0; q0 < qw; q0 += 128) {
    HVX_Vector lu, cu, ru, lc, cc, rc, ld, cd, rd;
    load_lcr(w4_u, q0, prev_u, lu, cu, ru);
    load_lcr(w4_c, q0, prev_c, lc, cc, rc);
    load_lcr(w4_d, q0, prev_d, ld, cd, rd);

    const HVX_VectorPair lu16 = Q6_Wuh_vunpack_Vub(lu), cu16 = Q6_Wuh_vunpack_Vub(cu), ru16 = Q6_Wuh_vunpack_Vub(ru);
    const HVX_VectorPair lc16 = Q6_Wuh_vunpack_Vub(lc), cc16 = Q6_Wuh_vunpack_Vub(cc), rc16 = Q6_Wuh_vunpack_Vub(rc);
    const HVX_VectorPair ld16 = Q6_Wuh_vunpack_Vub(ld), cd16 = Q6_Wuh_vunpack_Vub(cd), rd16 = Q6_Wuh_vunpack_Vub(rd);

    for (int h = 0; h < 2; h++) {
      const int x0 = (q0 + (h << 6)) << 2;
      if (x0 >= W) break;
      HVX_Vector wu[4], wc[4], wd[4];
      horiz_up64(h ? Q6_V_hi_W(lu16) : Q6_V_lo_W(lu16),
                 h ? Q6_V_hi_W(cu16) : Q6_V_lo_W(cu16),
                 h ? Q6_V_hi_W(ru16) : Q6_V_lo_W(ru16), wu);
      horiz_up64(h ? Q6_V_hi_W(lc16) : Q6_V_lo_W(lc16),
                 h ? Q6_V_hi_W(cc16) : Q6_V_lo_W(cc16),
                 h ? Q6_V_hi_W(rc16) : Q6_V_lo_W(rc16), wc);
      horiz_up64(h ? Q6_V_hi_W(ld16) : Q6_V_lo_W(ld16),
                 h ? Q6_V_hi_W(cd16) : Q6_V_lo_W(cd16),
                 h ? Q6_V_hi_W(rd16) : Q6_V_lo_W(rd16), wd);
      *(HVX_Vector*)(wup_rows[0] + x0) = vblend128(wc[0], wc[1], wu[0], wu[1], true);
      *(HVX_Vector*)(wup_rows[1] + x0) = vblend128(wc[0], wc[1], wu[0], wu[1], false);
      *(HVX_Vector*)(wup_rows[2] + x0) = vblend128(wc[0], wc[1], wd[0], wd[1], false);
      *(HVX_Vector*)(wup_rows[3] + x0) = vblend128(wc[0], wc[1], wd[0], wd[1], true);
      if (x0 + 128 < W) {
        *(HVX_Vector*)(wup_rows[0] + x0 + 128) = vblend128(wc[2], wc[3], wu[2], wu[3], true);
        *(HVX_Vector*)(wup_rows[1] + x0 + 128) = vblend128(wc[2], wc[3], wu[2], wu[3], false);
        *(HVX_Vector*)(wup_rows[2] + x0 + 128) = vblend128(wc[2], wc[3], wd[2], wd[3], false);
        *(HVX_Vector*)(wup_rows[3] + x0 + 128) = vblend128(wc[2], wc[3], wd[2], wd[3], true);
      }
    }
  }
  // Zero trailing bytes in [W .. round32(W)) so 64-bit chunk skip check never sees stale padding
  const int W_p32 = (W + 31) & ~31;
  if (W_p32 > W) {
    for (int dy = 0; dy < 4; dy++) memset(wup_rows[dy] + W, 0, (size_t)(W_p32 - W));
  }
#else
  auto hrow = [qw](const uint8_t* src, int q, int s) -> int {
    const int c = (int)src[q];
    const int l = (int)src[q > 0 ? q - 1 : 0];
    const int r = (int)src[q + 1 < qw ? q + 1 : qw - 1];
    if (s == 0) return 5 * c + 3 * l;
    if (s == 1) return 7 * c + 1 * l;
    if (s == 2) return 7 * c + 1 * r;
    return 5 * c + 3 * r;
  };
  for (int q = 0; q < qw; q++) {
    for (int s = 0; s < 4; s++) {
      const int x = (q << 2) + s;
      const int hu = hrow(w4_u, q, s);
      const int hc = hrow(w4_c, q, s);
      const int hd = hrow(w4_d, q, s);
      wup_rows[0][x] = (uint8_t)((5 * hc + 3 * hu + 32) >> 6);
      wup_rows[1][x] = (uint8_t)((7 * hc + 1 * hu + 32) >> 6);
      wup_rows[2][x] = (uint8_t)((7 * hc + 1 * hd + 32) >> 6);
      wup_rows[3][x] = (uint8_t)((5 * hc + 3 * hd + 32) >> 6);
    }
  }
  const int W = qw << 2;
  const int W_p32 = (W + 31) & ~31;
  if (W_p32 > W) {
    for (int dy = 0; dy < 4; dy++) memset(wup_rows[dy] + W, 0, (size_t)(W_p32 - W));
  }
#endif
}

static inline void bac_blend_scalar_px(const GenCtx& C, int x, int y, const uint8_t* wup_row, uint8_t px[4]) {
  const int w_up = (int)wup_row[x];
  if (!w_up) return;
  const uint8_t* ap = C.prev + (size_t)y * (size_t)C.prev_stride + (size_t)x * 4u;
  const uint8_t* bp = C.cur  + (size_t)y * (size_t)C.cur_stride  + (size_t)x * 4u;
  int dr = (int)ap[0] - (int)bp[0]; if (dr < 0) dr = -dr;
  int dg = (int)ap[1] - (int)bp[1]; if (dg < 0) dg = -dg;
  int db = (int)ap[2] - (int)bp[2]; if (db < 0) db = -db;
  const int dm = dr > dg ? (dr > db ? dr : db) : (dg > db ? dg : db);
  const int gate = (int)C.bac_exp_lut8[dm];
  const int w_eff = (tf_bac::hold_weight(w_up, dm) * gate * 257 + 32768) >> 16;
  if (!w_eff) return;
  const int iw = 255 - w_eff;
  const int avgR = ((int)ap[0] + (int)bp[0] + 1) >> 1;
  const int avgG = ((int)ap[1] + (int)bp[1] + 1) >> 1;
  const int avgB = ((int)ap[2] + (int)bp[2] + 1) >> 1;
  px[0] = (uint8_t)(((iw * (int)px[0] + w_eff * avgR) * 257 + 32768) >> 16);
  px[1] = (uint8_t)(((iw * (int)px[1] + w_eff * avgG) * 257 + 32768) >> 16);
  px[2] = (uint8_t)(((iw * (int)px[2] + w_eff * avgB) * 257 + 32768) >> 16);
}

#ifndef __hexagon__
// Host only: the HUD-hold blend of a pixel the HVX path computes, read as the DSP reads it. There a ring holds row y
// of an image, in slot y & (R - 1), while y lies inside that image's window, and the chunk comes from DDR otherwise
// (gen_compute_row). The twin's rings hold what the DSP's hold, so a wrong rule shows here as a wrong pixel.
//   GEN_HOST_BAC_AS_DSP  that rule (the twin's default)
//   GEN_HOST_BAC_DDR     both images from DDR: the reference
//   GEN_HOST_BAC_RING    the slot whatever the window (the read before the rule): a test's negative control
//   GEN_HOST_BAC_WIDE    the slot one row past each end of the window too: the second control
enum { GEN_HOST_BAC_AS_DSP = 0, GEN_HOST_BAC_DDR = 1, GEN_HOST_BAC_RING = 2, GEN_HOST_BAC_WIDE = 3 };

static inline void bac_blend_host_px(const GenCtx& C, const GenStrip& st, int x, int y, const uint8_t* wup_row,
                                     uint8_t px[4]) {
  const int w_up = (int)wup_row[x];
  if (!w_up) return;
  const int src = C.host_bac_src;
  const int wide = src == GEN_HOST_BAC_WIDE ? 1 : 0;
  const bool pr = src != GEN_HOST_BAC_DDR &&
                  (src == GEN_HOST_BAC_RING || (y >= st.win_y0 - wide && y < st.win_y1 + wide));
  const bool cr = src != GEN_HOST_BAC_DDR &&
                  (src == GEN_HOST_BAC_RING || (y >= st.win_b0 - wide && y < st.win_b1 + wide));
  const size_t slot = (size_t)(y & (C.R - 1)) * (size_t)C.img_rsw + 128u + (size_t)x * 4u;
  const uint8_t* ap = pr ? C.prev_ring + slot : C.prev + (size_t)y * (size_t)C.prev_stride + (size_t)x * 4u;
  const uint8_t* bp = cr ? C.cur_ring + slot : C.cur + (size_t)y * (size_t)C.cur_stride + (size_t)x * 4u;
  __atomic_fetch_add(&C.host_bac_px[0][pr ? 0 : 1], 1u, __ATOMIC_RELAXED);
  __atomic_fetch_add(&C.host_bac_px[1][cr ? 0 : 1], 1u, __ATOMIC_RELAXED);
  // (bac_blend_scalar_px's arithmetic, on the bytes read above)
  int dr = (int)ap[0] - (int)bp[0]; if (dr < 0) dr = -dr;
  int dg = (int)ap[1] - (int)bp[1]; if (dg < 0) dg = -dg;
  int db = (int)ap[2] - (int)bp[2]; if (db < 0) db = -db;
  const int dm = dr > dg ? (dr > db ? dr : db) : (dg > db ? dg : db);
  const int gate = (int)C.bac_exp_lut8[dm];
  const int w_eff = (tf_bac::hold_weight(w_up, dm) * gate * 257 + 32768) >> 16;
  if (!w_eff) return;
  const int iw = 255 - w_eff;
  const int avgR = ((int)ap[0] + (int)bp[0] + 1) >> 1;
  const int avgG = ((int)ap[1] + (int)bp[1] + 1) >> 1;
  const int avgB = ((int)ap[2] + (int)bp[2] + 1) >> 1;
  px[0] = (uint8_t)(((iw * (int)px[0] + w_eff * avgR) * 257 + 32768) >> 16);
  px[1] = (uint8_t)(((iw * (int)px[1] + w_eff * avgG) * 257 + 32768) >> 16);
  px[2] = (uint8_t)(((iw * (int)px[2] + w_eff * avgB) * 257 + 32768) >> 16);
}
#endif

#ifdef __hexagon__
__attribute__((noinline))
static void bac_blend32_call(HVX_Vector* out_v, const uint8_t* prev_vtcm_px, const uint8_t* cur_vtcm_px,
                             const uint8_t* wup_128, int rot_bytes, const HVX_Vector* bt) {
  tf_bac_asm::bac_blend32_vtcm_blk(out_v, (const HVX_Vector*)prev_vtcm_px, (const HVX_Vector*)cur_vtcm_px,
                                   (const HVX_Vector*)wup_128, rot_bytes, bt);
}
#endif

// -----------------------------------------------------------------------------
// Exact scalar DDR fallback (used on rare >halo motion rows AND t_extreme)
// -----------------------------------------------------------------------------
static inline void sample_rgba_q6_ddr(const uint8_t* img, int stride, int w, int h,
                                      int32_t sx_q8, int32_t sy_q8, int16_t out_q6[4]) {
  const int ix0 = sx_q8 >> 8, fx = sx_q8 & 255;
  const int iy0 = sy_q8 >> 8, fy = sy_q8 & 255;
  const int ix1 = ix0 + 1, iy1 = iy0 + 1;
  auto px = [&](int ix, int iy, int ch) -> int32_t {
    if ((unsigned)ix >= (unsigned)w || (unsigned)iy >= (unsigned)h) return 0;
    return img[(size_t)iy * (size_t)stride + (size_t)ix * 4u + (size_t)ch];
  };
  const int32_t ifx = 256 - fx;
  const int32_t fy_q15 = fy << 7;
  for (int ch = 0; ch < 4; ch++) {
    const int32_t p00 = px(ix0, iy0, ch), p10 = px(ix1, iy0, ch);
    const int32_t p01 = px(ix0, iy1, ch), p11 = px(ix1, iy1, ch);
    const int32_t top = (p00 * ifx + p10 * fx + 2) >> 2;
    const int32_t bot = (p01 * ifx + p11 * fx + 2) >> 2;
    const int32_t diff = bot - top;
    const int32_t delta = (diff * fy_q15 + 16384) >> 15;
    out_q6[ch] = (int16_t)(top + delta);
  }
}

static inline int32_t sample_logit_q10_ddr(const uint8_t* outdb, int ps16, int ow, int oh, int ch,
                                           int32_t lx_q12, int32_t ly_q12) {
  const int ix0 = lx_q12 >> 12, fx = lx_q12 & 4095;
  const int iy0 = ly_q12 >> 12, fy = ly_q12 & 4095;
  const int ix1 = ix0 + 1, iy1 = iy0 + 1;
  const int row_b = 4 * ps16;
  auto rd = [&](int ix, int iy) -> int32_t {
    if ((unsigned)ix >= (unsigned)ow || (unsigned)iy >= (unsigned)oh) return 0;
    const uint16_t* r = (const uint16_t*)(outdb + (size_t)iy * (size_t)row_b + (size_t)ch * (size_t)ps16);
    return (int32_t)(int16_t)(r[ix] ^ 0x8000u);
  };
  const int32_t t00 = rd(ix0, iy0), t10 = rd(ix1, iy0);
  const int32_t t01 = rd(ix0, iy1), t11 = rd(ix1, iy1);
  const int32_t v0 = ((t00 << 12) + (t10 - t00) * fx + 2048) >> 12;
  const int32_t v1 = ((t01 << 12) + (t11 - t01) * fx + 2048) >> 12;
  return ((v0 << 12) + (v1 - v0) * fy + 2048) >> 12;
}

static inline void gen_pixel_ddr_from_gd(const GenCtx& C, int x, int y,
                                         const int32_t g[4], const int32_t d[4], uint8_t out_px[4]) {
  const int32_t half_a = 1 << (C.sh_a - 1);
  const int32_t half_b = 1 << (C.sh_b - 1);
  const int32_t sx[4] = {
    (x << 8) + ((g[0] * C.scale_a_q + half_a) >> C.sh_a),
    (x << 8) + ((g[2] * C.scale_b_q + half_b) >> C.sh_b),
    (x << 8) + ((d[0] * C.scale_a_q + half_a) >> C.sh_a),
    (x << 8) + ((d[2] * C.scale_b_q + half_b) >> C.sh_b),
  };
  const int32_t sy[4] = {
    (y << 8) + ((g[1] * C.scale_a_q + half_a) >> C.sh_a),
    (y << 8) + ((g[3] * C.scale_b_q + half_b) >> C.sh_b),
    (y << 8) + ((d[1] * C.scale_a_q + half_a) >> C.sh_a),
    (y << 8) + ((d[3] * C.scale_b_q + half_b) >> C.sh_b),
  };

  int16_t col[4][4];
  sample_rgba_q6_ddr(C.prev, C.prev_stride, C.img_w, C.img_h, sx[0], sy[0], col[0]);
  sample_rgba_q6_ddr(C.cur,  C.cur_stride,  C.img_w, C.img_h, sx[1], sy[1], col[1]);
  sample_rgba_q6_ddr(C.prev, C.prev_stride, C.img_w, C.img_h, sx[2], sy[2], col[2]);
  sample_rgba_q6_ddr(C.cur,  C.cur_stride,  C.img_w, C.img_h, sx[3], sy[3], col[3]);

  int32_t l[4];
  for (int k = 0; k < 4; k++) {
    const int32_t lx_q12 = (int32_t)(((int64_t)((sx[k] + 128) << 8) * (int64_t)C.rx_q28) >> 32) - 2048;
    const int32_t ly_q12 = (int32_t)(((int64_t)((sy[k] + 128) << 8) * (int64_t)C.ry_q28) >> 32) - 2048;
    l[k] = sample_logit_q10_ddr(C.outdb, C.ps16, C.ow, C.oh, k, lx_q12, ly_q12);
  }
  int32_t m = l[0];
  if (l[1] > m) m = l[1];
  if (l[2] > m) m = l[2];
  if (l[3] > m) m = l[3];

  int32_t wt[4];
  for (int k = 0; k < 4; k++) {
    const int32_t wk = exp_neg_q15_scalar(l[k] - m);
    const int32_t tk = (k & 1) ? C.t2_q15 : C.t1_q15;
    wt[k] = (wk * tk + 16384) >> 15;
  }
  int32_t a[4];
  norm_weights_q13_scalar(wt, a);
  for (int ch = 0; ch < 4; ch++) {
    int32_t acc = 0;
    for (int k = 0; k < 4; k++) {
      acc += ((int32_t)col[k][ch] * (a[k] << 1) + 16384) >> 15;
    }
    const int32_t v = (acc + 16) >> 5;
    out_px[ch] = (uint8_t)clamp_i(v, 0, 255);
  }
}

#ifdef __hexagon__
static inline int hvx_or_reduce_nonzero(HVX_Vector v) {
  v = Q6_V_vor_VV(v, Q6_V_vror_VR(v, 64));
  v = Q6_V_vor_VV(v, Q6_V_vror_VR(v, 32));
  v = Q6_V_vor_VV(v, Q6_V_vror_VR(v, 16));
  v = Q6_V_vor_VV(v, Q6_V_vror_VR(v, 8));
  v = Q6_V_vor_VV(v, Q6_V_vror_VR(v, 4));
  return Q6_R_vextract_VR(v, 0);
}

static inline HVX_VectorPair vlut16_pair_hvx(const int16_t* src_base, HVX_Vector idx_pair, int span) {
  const HVX_Vector s = *(const HVX_UVector*)src_base;
  const HVX_VectorPair sh = Q6_W_vshuff_VVR(s, s, -2);
  const HVX_Vector t01 = Q6_V_lo_W(sh);
  HVX_VectorPair vp = Q6_Wh_vlut16_VbVhI(idx_pair, t01, 0);
  if (span > 16) vp = Q6_Wh_vlut16or_WhVbVhI(vp, idx_pair, t01, 1);
  if (span > 32) {
    const HVX_Vector t23 = Q6_V_hi_W(sh);
    vp = Q6_Wh_vlut16or_WhVbVhI(vp, idx_pair, t23, 2);
    if (span > 48) vp = Q6_Wh_vlut16or_WhVbVhI(vp, idx_pair, t23, 3);
  }
  return vp;
}

// Compute 64 pixels of pre-scaled Q8 displacements g[0..3] & d[0..3] into gdh[0..7] (chunk 2c) & gdh[8..15] (chunk 2c+1).
static inline void upsample_gd_pair64(const GenCtx& C, int c, const uint8_t* vg_base, const uint8_t* vd_base,
                                      size_t vg_plane_b, HVX_Vector* gdh, HVX_Vector* tmp_gd) {
  const int x0 = c << 6;
  const HVX_Vector wx0 = *(const HVX_Vector*)(C.gx_w0 + x0);
  const HVX_Vector wx1 = *(const HVX_Vector*)(C.gx_w1 + x0);
  const int span = C.gx_span[c];
  const HVX_Vector v_sca = Q6_Vh_vsplat_R((int16_t)C.scale_a_q);
  const HVX_Vector v_scb = Q6_Vh_vsplat_R((int16_t)C.scale_b_q);
  const HVX_Vector v_hfa = Q6_V_vsplat_R(1 << (C.sh_a - 1));
  const HVX_Vector v_hfb = Q6_V_vsplat_R(1 << (C.sh_b - 1));

  auto scale_and_store = [&](HVX_Vector vh, int ch, int dst_off) {
    const bool is_b = (ch >= 2);
    const int fast = is_b ? C.fast_scale_b : C.fast_scale_a;
    if (fast) {
      const HVX_VectorPair up = Q6_Ww_vunpack_Vh(vh);
      gdh[dst_off]     = Q6_V_lo_W(up);
      gdh[8 + dst_off] = Q6_V_hi_W(up);
    } else {
      const HVX_VectorPair pr = Q6_Ww_vmpy_VhVh(vh, is_b ? v_scb : v_sca);
      const HVX_VectorPair sq = Q6_W_vshuff_VVR(Q6_V_hi_W(pr), Q6_V_lo_W(pr), -4);
      const HVX_Vector hf = is_b ? v_hfb : v_hfa;
      const int sh = is_b ? C.sh_b : C.sh_a;
      gdh[dst_off]     = Q6_Vw_vasr_VwR(Q6_Vw_vadd_VwVw(Q6_V_lo_W(sq), hf), sh);
      gdh[8 + dst_off] = Q6_Vw_vasr_VwR(Q6_Vw_vadd_VwVw(Q6_V_hi_W(sq), hf), sh);
    }
  };

  if (span <= 64) {
    const int bi = C.gx_base[c];
    const HVX_Vector idx_pair = *(const HVX_Vector*)(C.gx_lut_idx + (size_t)c * 128u);
    for (int ch = 0; ch < 4; ch++) {
      const int16_t* pg = (const int16_t*)(vg_base + (size_t)ch * vg_plane_b) + bi;
      const HVX_VectorPair vg = vlut16_pair_hvx(pg, idx_pair, span);
      const HVX_VectorPair wg = Q6_Ww_vmpyacc_WwVhVh(Q6_Ww_vmpy_VhVh(Q6_V_lo_W(vg), wx0), Q6_V_hi_W(vg), wx1);
      scale_and_store(Q6_Vh_vasr_VwVwR_rnd_sat(Q6_V_hi_W(wg), Q6_V_lo_W(wg), 14), ch, ch);

      const int16_t* pd = (const int16_t*)(vd_base + (size_t)ch * vg_plane_b) + bi;
      const HVX_VectorPair vd = vlut16_pair_hvx(pd, idx_pair, span);
      const HVX_VectorPair wd = Q6_Ww_vmpyacc_WwVhVh(Q6_Ww_vmpy_VhVh(Q6_V_lo_W(vd), wx0), Q6_V_hi_W(vd), wx1);
      scale_and_store(Q6_Vh_vasr_VwVwR_rnd_sat(Q6_V_hi_W(wd), Q6_V_lo_W(wd), 14), ch, 4 + ch);
    }
  } else {
    const uint32_t vreg = (uint32_t)((size_t)C.ow_p64 * 2u - 1u);
    const HVX_Vector off0 = *(const HVX_Vector*)(C.gx_off0 + x0);
    const HVX_Vector off1 = *(const HVX_Vector*)(C.gx_off1 + x0);
    for (int ch = 0; ch < 4; ch++) {
      const uint32_t bg = (uint32_t)(uintptr_t)(vg_base + (size_t)ch * vg_plane_b);
      const uint32_t bd = (uint32_t)(uintptr_t)(vd_base + (size_t)ch * vg_plane_b);
      Q6_vgather_ARMVh(tmp_gd + 0, bg, vreg, off0);
      Q6_vgather_ARMVh(tmp_gd + 1, bg, vreg, off1);
      Q6_vgather_ARMVh(tmp_gd + 2, bd, vreg, off0);
      Q6_vgather_ARMVh(tmp_gd + 3, bd, vreg, off1);
      const HVX_VectorPair wg = Q6_Ww_vmpyacc_WwVhVh(Q6_Ww_vmpy_VhVh(tmp_gd[0], wx0), tmp_gd[1], wx1);
      scale_and_store(Q6_Vh_vasr_VwVwR_rnd_sat(Q6_V_hi_W(wg), Q6_V_lo_W(wg), 14), ch, ch);
      const HVX_VectorPair wd = Q6_Ww_vmpyacc_WwVhVh(Q6_Ww_vmpy_VhVh(tmp_gd[2], wx0), tmp_gd[3], wx1);
      scale_and_store(Q6_Vh_vasr_VwVwR_rnd_sat(Q6_V_hi_W(wd), Q6_V_lo_W(wd), 14), ch, 4 + ch);
    }
  }
}
#endif

static inline uint8_t* gen_out_row_ptr(const GenCtx& C, const GenStrip& st, int y) {
  return C.out_rot
      ? (C.rot_strip + (size_t)(y - st.sy0) * (size_t)C.rot_strip_stride)
      : (C.out + (size_t)y * (size_t)C.out_stride);
}

// The scalar g / d of pixel x of the current row (its flow row interpolated in vg_base / vd_base).
static inline void gen_gd_scalar(const GenCtx& C, int x, const uint8_t* vg_base, const uint8_t* vd_base,
                                 size_t vg_plane_b, int32_t g[4], int32_t d[4]) {
  const int i0 = C.gx_off0[x] >> 1;
  const int i1 = C.gx_off1[x] >> 1;
  const int wx0 = C.gx_w0[x], wx1 = C.gx_w1[x];
  for (int ch = 0; ch < 4; ch++) {
    const int16_t* pg = (const int16_t*)(vg_base + (size_t)ch * vg_plane_b);
    const int16_t* pd = (const int16_t*)(vd_base + (size_t)ch * vg_plane_b);
    g[ch] = clamp_i(((int32_t)pg[i0] * wx0 + (int32_t)pg[i1] * wx1 + 8192) >> 14, -32768, 32767);
    d[ch] = clamp_i(((int32_t)pd[i0] * wx0 + (int32_t)pd[i1] * wx1 + 8192) >> 14, -32768, 32767);
  }
}

// Scalar row repair: every pixel of the row from DDR (t_extreme == 1; the rings are loaded then too, and not read).
// Rows with a sample outside the window repair only their flagged pixels (gen_compute_row).
static inline void gen_repair_oob_row(const GenCtx& C, const GenStrip& st, int y,
                                      const uint8_t* vg_base, const uint8_t* vd_base, size_t vg_plane_b,
                                      const uint8_t* bac_wup_row, bool force_all) {
  uint8_t* const out_row = gen_out_row_ptr(C, st, y);
  const int32_t half_a = 1 << (C.sh_a - 1);
  const int32_t half_b = 1 << (C.sh_b - 1);
  for (int x = 0; x < C.img_w; x++) {
    int32_t g[4], d[4];
    gen_gd_scalar(C, x, vg_base, vd_base, vg_plane_b, g, d);
    bool need = force_all;
    if (!need) {
      const int32_t sy[4] = {
        (y << 8) + ((g[1] * C.scale_a_q + half_a) >> C.sh_a),
        (y << 8) + ((g[3] * C.scale_b_q + half_b) >> C.sh_b),
        (y << 8) + ((d[1] * C.scale_a_q + half_a) >> C.sh_a),
        (y << 8) + ((d[3] * C.scale_b_q + half_b) >> C.sh_b),
      };
      auto oob_check = [](int iy, int h, int w0, int w1) -> bool {
        return ((unsigned)iy < (unsigned)h) && !((unsigned)(iy - w0) < (unsigned)(w1 - w0));
      };
      for (int k = 0; k < 4 && !need; k++) {
        const int iy0 = sy[k] >> 8;
        const int w0 = (k & 1) ? st.win_b0 : st.win_y0, w1 = (k & 1) ? st.win_b1 : st.win_y1;
        if (oob_check(iy0, C.img_h, w0, w1) || oob_check(iy0 + 1, C.img_h, w0, w1)) {
          need = true; break;
        }
        const int32_t ly_q12 = C.fast14
            ? ((sy[k] - 384) << 2)
            : ((int32_t)(((int64_t)((sy[k] + 128) << 8) * (int64_t)C.ry_q28) >> 32) - 2048);
        const int liy0 = ly_q12 >> 12;
        const int d0 = (k & 1) ? st.dbb_y0 : st.db_y0, d1 = (k & 1) ? st.dbb_y1 : st.db_y1;
        if (oob_check(liy0, C.oh, d0, d1) || oob_check(liy0 + 1, C.oh, d0, d1)) {
          need = true; break;
        }
      }
    }
    if (need) {
      uint8_t* px = out_row + (size_t)x * 4u;
      gen_pixel_ddr_from_gd(C, x, y, g, d, px);
      if (bac_wup_row) bac_blend_scalar_px(C, x, y, bac_wup_row, px);
    }
  }
}

// Compute one output row y inside strip `st` on worker `worker` (with optional pre-upsampled BacterIA row).
static inline void gen_compute_row(const GenCtx& C, const GenStrip& st, int y, int worker,
                                   const uint8_t* bac_wup_row) {
  uint8_t* const wbuf = C.work_base + (size_t)worker * C.work_stride;
  uint8_t* const vg_base = wbuf + C.vg_off;
  uint8_t* const vd_base = wbuf + C.vd_off;
  const size_t vg_plane_b = round128((size_t)C.ow_p64 * 2u + 128u);
  uint8_t* const out_row = gen_out_row_ptr(C, st, y);

  float gy = ((float)y + 0.5f) * ((float)C.oh / (float)C.img_h) - 0.5f;
  if (gy < 0.0f) gy = 0.0f;
  if (gy > (float)(C.oh - 1)) gy = (float)(C.oh - 1);
  const int gy0 = clamp_i(floor_i(gy), 0, C.oh - 1);
  const int gy1 = gy0 + 1 < C.oh ? gy0 + 1 : C.oh - 1;
  const int wy1 = clamp_i((int)((gy - (float)gy0) * 16384.0f + 0.5f), 0, 16384);
  const int wy0 = 16384 - wy1;

  vinterp_flow4(C.outg, C.ps16, C.ow, gy0, gy1, wy0, wy1, vg_base, vg_plane_b);
  vinterp_flow4(C.outda, C.ps16, C.ow, gy0, gy1, wy0, wy1, vd_base, vg_plane_b);

  if (C.t_extreme) {
    gen_repair_oob_row(C, st, y, vg_base, vd_base, vg_plane_b, bac_wup_row, true);
    return;
  }

#ifdef __hexagon__
  HVX_Vector* const gdh   = (HVX_Vector*)(wbuf + C.gdh_off);
  HVX_Vector* const gd_b0 = (HVX_Vector*)(wbuf + C.gd_off);
  HVX_Vector* const gd_b1 = gd_b0 + 24;
  HVX_Vector* const fr_b0 = (HVX_Vector*)(wbuf + C.fr_off);
  HVX_Vector* const fr_b1 = fr_b0 + 8;
  HVX_Vector* const go    = (HVX_Vector*)(wbuf + C.go_off);
  HVX_Vector* const stv   = (HVX_Vector*)(wbuf + C.stv_off);
  HVX_Vector* const out_v = (HVX_Vector*)(wbuf + C.out_off);
  const HVX_Vector* const ta = (const HVX_Vector*)C.ta_vtcm;
  const HVX_Vector* const ts = (const HVX_Vector*)C.ts_vtcm;
  const HVX_Vector* const bt = (const HVX_Vector*)C.bac_tab_vtcm;

  alignas(128) static const int32_t kRamp0[32] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15,
    16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31
  };
  stv[0] = Q6_V_vsplat_R(y << 8);
  stv[1] = Q6_V_vsplat_R(st.win_y0);
  stv[2] = Q6_V_vsplat_R(st.win_y1 - st.win_y0);
  stv[3] = Q6_V_vsplat_R(st.db_y0);
  stv[4] = Q6_V_vsplat_R(st.db_y1 - st.db_y0);
  stv[5] = Q6_V_vzero();  // row_oob
  stv[6] = Q6_Vw_vasl_VwR(*(const HVX_Vector*)kRamp0, 8);
  stv[7] = Q6_V_vsplat_R(C.ry_q28);
  stv[8] = Q6_V_vsplat_R(st.win_b0);
  stv[9] = Q6_V_vsplat_R(st.win_b1 - st.win_b0);
  stv[10] = Q6_V_vsplat_R(st.dbb_y0);
  stv[11] = Q6_V_vsplat_R(st.dbb_y1 - st.dbb_y0);

  const int ring_slot = y & (C.R - 1);
  const uint8_t* const prev_vtcm_row = C.prev_ring + (size_t)ring_slot * (size_t)C.img_rsw + 128u;
  const uint8_t* const cur_vtcm_row  = C.cur_ring  + (size_t)ring_slot * (size_t)C.img_rsw + 128u;

  const int n_chunks = (C.img_w + 31) >> 5;
  const bool fast14 = (C.fast14 != 0);
  const bool t_half = (C.t_half != 0);
  const bool do_bac = (bac_wup_row != nullptr);
  const bool out_aligned = (((uintptr_t)out_row & 127u) == 0);

  auto call_addr = [&](const HVX_Vector* gdh_p, HVX_Vector* fr_p, int n_valid) {
    if (n_valid < 32) {
      const HVX_Vector prev_oob = stv[5];
      stv[5] = Q6_V_vzero();
      if (fast14) tf_gen_asm::gen_addr_fast14_blk(gdh_p, stv, ta, go, fr_p, C.irsw4, C.dbrsw4);
      else        tf_gen_asm::gen_addr_general_blk(gdh_p, stv, ta, go, fr_p, C.irsw4, C.dbrsw4);
      stv[5] = Q6_V_vor_VV(prev_oob, Q6_V_vmux_QVV(Q6_Q_vsetq_R(n_valid * 4), stv[5], Q6_V_vzero()));
    } else {
      if (fast14) tf_gen_asm::gen_addr_fast14_blk(gdh_p, stv, ta, go, fr_p, C.irsw4, C.dbrsw4);
      else        tf_gen_asm::gen_addr_general_blk(gdh_p, stv, ta, go, fr_p, C.irsw4, C.dbrsw4);
    }
  };

  // The HUD-hold blend reads row y of both images. A ring holds it, in slot y & (R - 1), while y lies inside that
  // image's window, which is always so for a centred window. A window that gen_ctx_init moved to follow the motion
  // may not hold the strip's own rows: the slot then holds another row, and the chunk is copied from DDR instead (the
  // same bytes a ring row would hold; the repair blends from DDR too, and the host twin reads by this same rule).
  const bool bac_prev_ring = (unsigned)(y - st.win_y0) < (unsigned)(st.win_y1 - st.win_y0);
  const bool bac_cur_ring  = (unsigned)(y - st.win_b0) < (unsigned)(st.win_b1 - st.win_b0);
  HVX_Vector bac_ddr[2];
  auto maybe_bac_blend = [&](int x0) {
    if (!do_bac) return;
    const uint64_t* wp64 = (const uint64_t*)(bac_wup_row + x0);
    if ((wp64[0] | wp64[1] | wp64[2] | wp64[3]) != 0u) {
      const uint8_t* pp = prev_vtcm_row + (size_t)x0 * 4u;
      const uint8_t* cp = cur_vtcm_row + (size_t)x0 * 4u;
      if (!bac_prev_ring || !bac_cur_ring) {   // (lanes past the image's width have no weight and are not stored)
        const size_t nb = (size_t)(C.img_w - x0 < 32 ? C.img_w - x0 : 32) * 4u;
        if (!bac_prev_ring) {
          memcpy(&bac_ddr[0], C.prev + (size_t)y * (size_t)C.prev_stride + (size_t)x0 * 4u, nb);
          pp = (const uint8_t*)&bac_ddr[0];
        }
        if (!bac_cur_ring) {
          memcpy(&bac_ddr[1], C.cur + (size_t)y * (size_t)C.cur_stride + (size_t)x0 * 4u, nb);
          cp = (const uint8_t*)&bac_ddr[1];
        }
      }
      bac_blend32_call(out_v, pp, cp, bac_wup_row + (x0 & ~127), x0 & 127, bt);
    }
  };

  // Prologue: chunk 0 address + gather into bank 0
  upsample_gd_pair64(C, 0, vg_base, vd_base, vg_plane_b, gdh, gd_b1);
  const int n0 = C.img_w < 32 ? C.img_w : 32;
  call_addr(gdh, fr_b0, n0);
  tf_gen_asm::gen_gather_only_blk(ts, go, C.gb, gd_b0);
  stv[6] = Q6_Vw_vadd_VwVw(stv[6], ts[13]);

  int cur = 0;
  for (int j = 0; j < n_chunks - 1; j++) {
    const int nxt = cur ^ 1;
    HVX_Vector* const gd_cur = cur ? gd_b1 : gd_b0;
    HVX_Vector* const gd_nxt = nxt ? gd_b1 : gd_b0;
    HVX_Vector* const fr_cur = cur ? fr_b1 : fr_b0;
    HVX_Vector* const fr_nxt = nxt ? fr_b1 : fr_b0;

    // 1. Address for chunk j + 1 (chunk j's gathers already completed in bank `cur`!)
    const int jn = j + 1;
    if ((jn & 1) == 0) upsample_gd_pair64(C, jn >> 1, vg_base, vd_base, vg_plane_b, gdh, gd_nxt);
    const HVX_Vector* gdh_nxt = (jn & 1) ? (gdh + 8) : gdh;
    const int nn = C.img_w - (jn << 5);
    call_addr(gdh_nxt, fr_nxt, nn < 32 ? nn : 32);
    stv[6] = Q6_Vw_vadd_VwVw(stv[6], ts[13]);

    // 2. Synthesize chunk j AND issue chunk j + 1's 24 spread gathers into `gd_nxt`!
    if (t_half) tf_gen_asm::gen_synth_half_gather_blk(ts, gd_cur, fr_cur, out_v, go, C.gb, gd_nxt);
    else        tf_gen_asm::gen_synth_ts_gather_blk(ts, gd_cur, fr_cur, out_v, go, C.gb, gd_nxt);

    // 3. Optional zero-gather fused sparse BacterIA blend (0 extra DDR reads, 0 gather stalls!)
    const int x0 = j << 5;
    maybe_bac_blend(x0);
    if (out_aligned) *(HVX_Vector*)(out_row + (size_t)x0 * 4u) = *out_v;
    else             *(HVX_UVector*)(out_row + (size_t)x0 * 4u) = *out_v;
    cur = nxt;
  }

  // Epilogue: synthesize final chunk (n_chunks - 1)
  {
    const int j = n_chunks - 1;
    HVX_Vector* const gd_cur = cur ? gd_b1 : gd_b0;
    HVX_Vector* const fr_cur = cur ? fr_b1 : fr_b0;
    if (t_half) tf_gen_asm::gen_synth_half_blk(ts, gd_cur, fr_cur, out_v);
    else        tf_gen_asm::gen_synth_ts_blk(ts, gd_cur, fr_cur, out_v);
    const int x0 = j << 5;
    const int n_last = C.img_w - x0;
    maybe_bac_blend(x0);
    if (n_last == 32) {
      if (out_aligned) *(HVX_Vector*)(out_row + (size_t)x0 * 4u) = *out_v;
      else             *(HVX_UVector*)(out_row + (size_t)x0 * 4u) = *out_v;
    } else {
      memcpy(out_row + (size_t)x0 * 4u, out_v, (size_t)n_last * 4u);
    }
  }

  // Single vextract per row. A row with a sample outside the window repairs only the pixels the address pass flagged
  // (an outside sample read the zero row), from DDR, as the host twin below does. Scanning the whole row in scalar
  // code instead cost about 1 us of worker time a pixel, flagged or not, so a frame with large vertical motion spent
  // 100-240 ms on its rows. The flags come from running the address pass again for the row (a few microseconds):
  // every chunk's lanes, kept apart this time.
  if (hvx_or_reduce_nonzero(stv[5]) != 0) {
    stv[6] = Q6_Vw_vasl_VwR(*(const HVX_Vector*)kRamp0, 8);
    for (int j = 0; j < n_chunks; j++) {
      if ((j & 1) == 0) upsample_gd_pair64(C, j >> 1, vg_base, vd_base, vg_plane_b, gdh, gd_b1);
      const int x0 = j << 5;
      const int nj = C.img_w - x0 < 32 ? C.img_w - x0 : 32;
      stv[5] = Q6_V_vzero();
      call_addr((j & 1) ? (gdh + 8) : gdh, fr_b0, nj);
      stv[6] = Q6_Vw_vadd_VwVw(stv[6], ts[13]);
      if (hvx_or_reduce_nonzero(stv[5]) == 0) continue;
      int32_t lane[32];
      const HVX_Vector flags = stv[5];
      memcpy(lane, &flags, sizeof(lane));
      for (int i = 0; i < nj; i++) {
        if (!lane[i]) continue;
        int32_t gq[4], dq[4];
        gen_gd_scalar(C, x0 + i, vg_base, vd_base, vg_plane_b, gq, dq);
        uint8_t* const px = out_row + (size_t)(x0 + i) * 4u;
        gen_pixel_ddr_from_gd(C, x0 + i, y, gq, dq, px);
        if (bac_wup_row) bac_blend_scalar_px(C, x0 + i, y, bac_wup_row, px);
      }
    }
  }
#else
  // Host x86-64: exact bit-for-bit twin of gen_asm.h (aligned +128B ring, packed-Vh logit bilinear,
  // packed-Vh exp_neg_q14, 32-entry LUT + 1-step NR, OOB fallback, and optional fused BacterIA blend!).
  const int32_t half_a = 1 << (C.sh_a - 1);
  const int32_t half_b = 1 << (C.sh_b - 1);
  auto vmpy_s1_rnd_sat = [](int32_t a, int32_t b) -> int16_t {
    const int32_t v = (int32_t)(((int64_t)a * (int64_t)b + 16384) >> 15);
    return (int16_t)clamp_i(v, -32768, 32767);
  };
  auto subs_h = [](int32_t a, int32_t b) -> int16_t {
    return (int16_t)clamp_i(a - b, -32768, 32767);
  };

  for (int x = 0; x < C.img_w; x++) {
    const int i0 = C.gx_off0[x] >> 1;
    const int i1 = C.gx_off1[x] >> 1;
    const int wx0 = C.gx_w0[x], wx1 = C.gx_w1[x];
    int32_t g[4], d[4];
    for (int ch = 0; ch < 4; ch++) {
      const int16_t* pg = (const int16_t*)(vg_base + (size_t)ch * vg_plane_b);
      const int16_t* pd = (const int16_t*)(vd_base + (size_t)ch * vg_plane_b);
      g[ch] = clamp_i(((int32_t)pg[i0] * wx0 + (int32_t)pg[i1] * wx1 + 8192) >> 14, -32768, 32767);
      d[ch] = clamp_i(((int32_t)pd[i0] * wx0 + (int32_t)pd[i1] * wx1 + 8192) >> 14, -32768, 32767);
    }
    const int32_t sx[4] = {
      (x << 8) + ((g[0] * C.scale_a_q + half_a) >> C.sh_a),
      (x << 8) + ((g[2] * C.scale_b_q + half_b) >> C.sh_b),
      (x << 8) + ((d[0] * C.scale_a_q + half_a) >> C.sh_a),
      (x << 8) + ((d[2] * C.scale_b_q + half_b) >> C.sh_b),
    };
    const int32_t sy[4] = {
      (y << 8) + ((g[1] * C.scale_a_q + half_a) >> C.sh_a),
      (y << 8) + ((g[3] * C.scale_b_q + half_b) >> C.sh_b),
      (y << 8) + ((d[1] * C.scale_a_q + half_a) >> C.sh_a),
      (y << 8) + ((d[3] * C.scale_b_q + half_b) >> C.sh_b),
    };

    bool oob = false;
    auto check_slot = [&](int iy, int h, int w0, int w1, int R) -> int {
      const bool in_img = ((unsigned)iy < (unsigned)h);
      const bool in_win = ((unsigned)(iy - w0) < (unsigned)(w1 - w0));
      if (in_img && !in_win) oob = true;
      return in_win ? (iy & (R - 1)) : R;
    };

    int16_t col[4][4];
    int16_t l[4];
    for (int k = 0; k < 4; k++) {
      const int ix0 = sx[k] >> 8, fx = sx[k] & 255;
      const int iy0 = sy[k] >> 8, fy = sy[k] & 255;
      const int cx0 = clamp_i(ix0 + 32, 30, 32 + C.img_w);
      const int iw0 = (k & 1) ? st.win_b0 : st.win_y0, iw1 = (k & 1) ? st.win_b1 : st.win_y1;
      const int r0 = check_slot(iy0, C.img_h, iw0, iw1, C.R);
      const int r1 = check_slot(iy0 + 1, C.img_h, iw0, iw1, C.R);
      const uint8_t* ring = (k & 1) ? C.cur_ring : C.prev_ring;
      const uint8_t* p00 = ring + (size_t)r0 * (size_t)C.img_rsw + (size_t)cx0 * 4u;
      const uint8_t* p10 = p00 + 4;
      const uint8_t* p01 = ring + (size_t)r1 * (size_t)C.img_rsw + (size_t)cx0 * 4u;
      const uint8_t* p11 = p01 + 4;
      const int32_t ifx = 256 - fx, fy_q15 = fy << 7;
      for (int ch = 0; ch < 4; ch++) {
        const int32_t top = ((int32_t)p00[ch] * ifx + (int32_t)p10[ch] * fx + 2) >> 2;
        const int32_t bot = ((int32_t)p01[ch] * ifx + (int32_t)p11[ch] * fx + 2) >> 2;
        col[k][ch] = (int16_t)(top + vmpy_s1_rnd_sat(bot - top, fy_q15));
      }

      int lix0, liy0, fx15, fy15;
      if (C.fast14) {
        const int32_t lx = sx[k] - 384;
        const int32_t ly = sy[k] - 384;
        lix0 = lx >> 10; liy0 = ly >> 10;
        fx15 = (lx & 1023) << 5; fy15 = (ly & 1023) << 5;
      } else {
        const int32_t lx = (int32_t)(((int64_t)((sx[k] + 128) << 8) * (int64_t)C.rx_q28) >> 32) - 2048;
        const int32_t ly = (int32_t)(((int64_t)((sy[k] + 128) << 8) * (int64_t)C.ry_q28) >> 32) - 2048;
        lix0 = lx >> 12; liy0 = ly >> 12;
        fx15 = (lx & 4095) << 3; fy15 = (ly & 4095) << 3;
      }
      const int lc = ((unsigned)(lix0 + 1) < (unsigned)(C.ow + 1)) ? (lix0 + 1) : (C.ow + 1);
      const int d0 = (k & 1) ? st.dbb_y0 : st.db_y0, d1 = (k & 1) ? st.dbb_y1 : st.db_y1;
      const int lr0 = check_slot(liy0, C.oh, d0, d1, C.R_db);
      const int lr1 = check_slot(liy0 + 1, C.oh, d0, d1, C.R_db);
      const uint32_t w0 = *(const uint32_t*)(C.db_ring[k] + (size_t)lr0 * (size_t)C.db_rsw + (size_t)lc * 4u);
      const uint32_t w1 = *(const uint32_t*)(C.db_ring[k] + (size_t)lr1 * (size_t)C.db_rsw + (size_t)lc * 4u);
      const int16_t t00 = (int16_t)(w0 & 0xFFFFu), t10 = (int16_t)(w0 >> 16);
      const int16_t t01 = (int16_t)(w1 & 0xFFFFu), t11 = (int16_t)(w1 >> 16);
      const int16_t v0 = (int16_t)(t00 + vmpy_s1_rnd_sat(subs_h(t10, t00), fx15));
      const int16_t v1 = (int16_t)(t01 + vmpy_s1_rnd_sat(subs_h(t11, t01), fx15));
      l[k] = (int16_t)(v0 + vmpy_s1_rnd_sat(subs_h(v1, v0), fy15));
    }

    uint8_t* px = out_row + (size_t)x * 4u;
    if (oob) {
      gen_pixel_ddr_from_gd(C, x, y, g, d, px);
      __atomic_fetch_add(&C.host_ddr_px, 1u, __ATOMIC_RELAXED);
    } else {
      int16_t m = l[0];
      if (l[1] > m) m = l[1];
      if (l[2] > m) m = l[2];
      if (l[3] > m) m = l[3];
      uint16_t wt[4];
      const int16_t t1c = (int16_t)(C.t1_q15 > 32767 ? 32767 : C.t1_q15);
      const int16_t t2c = (int16_t)(C.t2_q15 > 32767 ? 32767 : C.t2_q15);
      for (int k = 0; k < 4; k++) {
        int16_t dx = subs_h(l[k], m);
        if (dx < -10640) dx = -10640;
        const int16_t z = (int16_t)((dx + dx) + vmpy_s1_rnd_sat(dx, 29012));
        const int k_sh = -(z >> 11);
        const int16_t u = (int16_t)((z & 2047) << 4);
        int16_t p = (int16_t)(vmpy_s1_rnd_sat(178, u) + 915);
        p = (int16_t)(vmpy_s1_rnd_sat(p, u) + 3934);
        p = (int16_t)(vmpy_s1_rnd_sat(p, u) + 11357);
        p = (int16_t)(vmpy_s1_rnd_sat(p, u) + 16380);
        int16_t w = (int16_t)(p >> (k_sh & 15));
        if (!C.t_half) w = vmpy_s1_rnd_sat(w, (k & 1) ? t2c : t1c);
        wt[k] = (uint16_t)w;
      }
      const uint16_t denom = (uint16_t)(wt[0] + wt[1] + wt[2] + wt[3]);
      uint16_t a[4] = {0, 0, 0, 0};
      if (denom > 0) {
        int lz = 0;
        for (uint16_t b = 0x8000u; b && !(denom & b); b >>= 1) lz++;
        const uint16_t x_u16 = (uint16_t)(denom << lz);
        const uint16_t y0 = C.lut32[(x_u16 ^ 0x8000u) >> 10];
        const uint16_t xy = (uint16_t)(((uint32_t)x_u16 * (uint32_t)y0) >> 16);
        const uint16_t err = (uint16_t)(0u - xy);
        const uint16_t y1 = (uint16_t)(((uint32_t)y0 * (uint32_t)err) >> 16);
        for (int k = 0; k < 4; k++) {
          const uint16_t wsh = (uint16_t)(wt[k] << lz);
          a[k] = (uint16_t)(((uint32_t)wsh * (uint32_t)y1) >> 16);
        }
      }
      for (int ch = 0; ch < 4; ch++) {
        int16_t acc = 0;
        for (int k = 0; k < 4; k++) acc = (int16_t)(acc + vmpy_s1_rnd_sat(col[k][ch], (int16_t)a[k]));
        px[ch] = (uint8_t)clamp_i(((int32_t)acc + 16) >> 5, 0, 255);
      }
    }
    if (bac_wup_row && bac_wup_row[x]) {
      if (oob) bac_blend_scalar_px(C, x, y, bac_wup_row, px);   // the per-lane repair's blend
      else bac_blend_host_px(C, st, x, y, bac_wup_row, px);
    }
  }
#endif
}

static inline void gen_run_subtask(GenCtx& C, int phase, int sub, int worker) {
  if (C.flush_out && phase == C.n_phases - 1) {
#ifdef __hexagon__
    const int out_rows = C.out_rot ? C.img_w : C.img_h;
    const int r0 = (out_rows * sub) / C.threads;
    const int r1 = (out_rows * (sub + 1)) / C.threads;
    if (r1 > r0) {
      tf_rot::rot_cache_flush(C.out + (size_t)r0 * (size_t)C.out_stride,
                              (size_t)(r1 - r0) * (size_t)C.out_stride);
    }
#endif
    return;
  }
  const int pps = C.out_rot ? 3 : 2;
  const int s = phase / pps;
  const int kind = phase - s * pps;
  const GenStrip& st = C.strips[s];
  if (kind == 0) {
    int idx = sub;
    if (s == 0) {
      if (idx == 0) {
        memset(C.prev_ring + (size_t)C.R * (size_t)C.img_rsw, 0, (size_t)C.img_rsw);
        memset(C.cur_ring  + (size_t)C.R * (size_t)C.img_rsw, 0, (size_t)C.img_rsw);
        for (int k = 0; k < 4; k++)
          memset(C.db_ring[k] + (size_t)C.R_db * (size_t)C.db_rsw, 0, (size_t)C.db_rsw);
        return;
      }
      idx--;
    }
    if (st.split) {   // a moved window: each task loads one image's rows (4 image rows, or one flow row of 2 db rings)
      const int na = (st.load_y1 - st.load_y0 + 3) >> 2, nb = (st.load_b1 - st.load_b0 + 3) >> 2;
      const int nda = st.db_load1 - st.db_load0;
      const int side = idx < na ? 0 : (idx < na + nb ? 1 : (idx < na + nb + nda ? 0 : 1));
      const bool img = idx < na + nb;
      if (img) {
        const int l0 = side ? st.load_b0 : st.load_y0, l1 = side ? st.load_b1 : st.load_y1;
        const int r0 = l0 + (side ? idx - na : idx) * 4;
        const int r1 = r0 + 4 < l1 ? r0 + 4 : l1;
        const uint8_t* const src = side ? C.cur : C.prev;
        const int stride = side ? C.cur_stride : C.prev_stride;
        uint8_t* const ring = side ? C.cur_ring : C.prev_ring;
#ifdef __hexagon__
        l2fetch_row(src + (size_t)r0 * (size_t)stride, (uint32_t)stride, (uint32_t)C.img_w * 4u, (uint32_t)(r1 - r0));
#endif
        for (int r = r0; r < r1; r++)
          copy_rgba_row_to_vtcm(ring + (size_t)(r & (C.R - 1)) * (size_t)C.img_rsw, src + (size_t)r * (size_t)stride, C.img_w);
      } else {
        const int dr = side ? st.dbb_load0 + (idx - na - nb - nda) : st.db_load0 + (idx - na - nb);
        const int slot = dr & (C.R_db - 1);
        const int row_b = 4 * C.ps16;
        for (int k = side; k < 4; k += 2) {
          const uint16_t* sr = (const uint16_t*)(C.outdb + (size_t)dr * (size_t)row_b + (size_t)k * (size_t)C.ps16);
          copy_outdb_row_to_vtcm((uint32_t*)(C.db_ring[k] + (size_t)slot * (size_t)C.db_rsw), sr, C.ow);
        }
      }
      return;
    }
    const int n_img_rows = st.load_y1 - st.load_y0;
    const int n_img_tasks = (n_img_rows + 3) >> 2;
    if (idx < n_img_tasks) {
      const int r0 = st.load_y0 + idx * 4;
      const int r1 = r0 + 4 < st.load_y1 ? r0 + 4 : st.load_y1;
#ifdef __hexagon__
      l2fetch_row(C.prev + (size_t)r0 * (size_t)C.prev_stride, (uint32_t)C.prev_stride,
                  (uint32_t)C.img_w * 4u, (uint32_t)(r1 - r0));
      l2fetch_row(C.cur  + (size_t)r0 * (size_t)C.cur_stride,  (uint32_t)C.cur_stride,
                  (uint32_t)C.img_w * 4u, (uint32_t)(r1 - r0));
#endif
      for (int r = r0; r < r1; r++) {
        const int slot = r & (C.R - 1);
        copy_rgba_row_to_vtcm(C.prev_ring + (size_t)slot * (size_t)C.img_rsw,
                              C.prev + (size_t)r * (size_t)C.prev_stride, C.img_w);
        copy_rgba_row_to_vtcm(C.cur_ring  + (size_t)slot * (size_t)C.img_rsw,
                              C.cur  + (size_t)r * (size_t)C.cur_stride,  C.img_w);
      }
    } else {
      const int dr = st.db_load0 + (idx - n_img_tasks);
      const int slot = dr & (C.R_db - 1);
      const int row_b = 4 * C.ps16;
      for (int k = 0; k < 4; k++) {
        const uint16_t* sr = (const uint16_t*)(C.outdb + (size_t)dr * (size_t)row_b + (size_t)k * (size_t)C.ps16);
        copy_outdb_row_to_vtcm((uint32_t*)(C.db_ring[k] + (size_t)slot * (size_t)C.db_rsw), sr, C.ow);
      }
    }
    } else if (kind == 1) {
      // 4-row micro-band compute: shares HVX BacterIA 2D w4 upsample across all 4 rows of qy!
      const int y0 = st.sy0 + sub * 4;
      const int y1 = y0 + 4 < st.sy1 ? y0 + 4 : st.sy1;
      if (!C.bac_w4) {
        for (int y = y0; y < y1; y++) {
          gen_compute_row(C, st, y, worker, nullptr);
        }
      } else {
        uint8_t* const wbuf = C.work_base + (size_t)worker * C.work_stride;
        uint8_t* wup_rows[4] = {
          wbuf + C.bac_wup_off + 0u * C.bac_wup_row_b,
          wbuf + C.bac_wup_off + 1u * C.bac_wup_row_b,
          wbuf + C.bac_wup_off + 2u * C.bac_wup_row_b,
          wbuf + C.bac_wup_off + 3u * C.bac_wup_row_b,
        };
        auto w4_row = [&](int r) -> const uint8_t* {
          int cr = r < 0 ? 0 : (r >= C.bac_qh ? C.bac_qh - 1 : r);
          return C.bac_w4 + (size_t)cr * (size_t)C.bac_w4_stride;
        };
        // Since core_h is a multiple of 4, y0 is always aligned to 4*qy!
        const int qy = y0 >> 2;
        bac_upsample_w4_4rows_hvx(w4_row(qy - 1), w4_row(qy), w4_row(qy + 1), C.bac_qw, wup_rows);
        for (int y = y0; y < y1; y++) {
          gen_compute_row(C, st, y, worker, wup_rows[y & 3]);
        }
      }
    } else {
      // kind == 2: transpose VTCM/L2-hot rot_strip [st.sy0, st.sy1) into portrait C.out across disjoint x slabs
      int x0 = 0, x1 = 0;
      tf_rot::rot_x_slab(sub, C.n_rot_tasks, C.img_w, x0, x1);
      void* const scratch16 = C.work_base + (size_t)worker * C.work_stride + C.rot_a_off;
      tf_rot::rot_rgba_band(C.rot_strip, C.rot_strip_stride, st.sy1 - st.sy0, st.sy0,
                            C.img_w, C.img_h, C.out, C.out_stride, C.out_rot, x0, x1, scratch16);
    }
}

static inline void gen_worker_loop(GenCtx* C, int worker) {
  for (;;) {
    const int p = __atomic_load_n(&C->cur_phase, __ATOMIC_ACQUIRE);
    if (p >= C->n_phases) return;
    const int total = C->phases[p].total;
    if (total == 0) {
      int exp = p;
      __atomic_compare_exchange_n(&C->cur_phase, &exp, p + 1, false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED);
      continue;
    }
    const int sub = __atomic_fetch_add(&C->phases[p].next, 1, __ATOMIC_RELAXED);
    if (sub < total) {
      gen_run_subtask(*C, p, sub, worker);
      if (__atomic_add_fetch(&C->phases[p].done, 1, __ATOMIC_ACQ_REL) == total) {
        __atomic_store_n(&C->cur_phase, p + 1, __ATOMIC_RELEASE);
      }
    } else {
      for (volatile int k = 0; k < 16; k++) {}
    }
  }
}

}  // namespace tf_gen
