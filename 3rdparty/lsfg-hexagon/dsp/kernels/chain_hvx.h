// SPDX-License-Identifier: GPL-3.0-or-later
// The streaming chains for the LSFG flow engine: one call computes output rows [y0, y1) of a whole chain at one
// level, every intermediate row kept in a ring of 3 rows per stage (a few KB, cache resident), so nothing but the
// chain's inputs and its output touch DDR. No HTP types: plain pointers and strides, callable from an HTP op (one
// node per row band), a FastRPC library or the run_main harness (one qurt thread per band).
//
//   G  (and Da):  pass0 rows (9 ch) -> conv1 9->8 -> conv2 8->8 -> conv3 8->8 -> motion conv 8->4 (U16) -> motion pass
//                 At levels 1 and 0 Da's conv1 reads gamma's pass0: a chain may carry two heads on one pass0 ring.
//   Db:           delta5 rows (4 ch) -> conv6, conv7, conv8 4->4 -> delta9 conv 4->4 (U16) + coarser out2 resized
// Halo: a band computes pass0 rows [y0 - 4, y1 + 4), conv1 [y0 - 3, y1 + 3), ..., the last conv and the motion pass
// [y0, y1), clipped to the image; rows outside the image are the stage input's zero padding (a zero row).
// The pass0 / delta5 source is a row callback; the harness serves rows of a
// precomputed P4 image through it.
#pragma once
#include <stdint.h>
#include <string.h>
#include "conv_hvx.h"
#include "motion_hvx.h"

namespace fc {

// Source row y (0 <= y < h) in P4 layout with plane stride ps: written at dst (group-0 plane, pixel 0) and dst returned,
// or a pointer to the row where it already is (a precomputed image with the same plane stride).
typedef const uint8_t* (*RowSource)(void* ctx, int y, uint8_t* dst, int ps);

struct Head {                    // conv1..3 + the motion conv + the motion pass (G or Da), or conv6..8 + delta9 (Db)
  const ConvParams* conv[4];
  const ConvPrep* prep[4];        // prepare_conv() of each (kernel-order weights, the folded 9th channel)
  const MotionParams* mp;        // null: the Db head (delta9: conv + resized coarser out2, saturating add)
  uint8_t* out; int ors, ops;    // output: 4 U16 planes per row (row stride ors, plane stride ops), pixel 0 of row 0
  uint8_t* flat; int frs;        // or (flat != null): flat NHWC U16, 4 channels per pixel, row stride frs bytes, row 0
  bool negzw;                    // the motion conv's channels 2, 3 are the exact negation of 0, 1
};
struct ChainLevel {
  int w, h;
  RowSource src; void* src_ctx; int src_groups;    // pass0 (3 groups: 9 ch) or delta5 (1 group)
  int nheads; Head head[2];
  // the coarser level (G, Da: the coarser gamma motion; Db: the coarser out2), U16 planes, 4 per row; null: none
  const uint8_t* coarse; int crs, cps, iw, ih;
  // the level's mask (G, Da): f0 rows (stride f0rs bytes), the pair image (VTCM when gdst is given), base tables
  const uint8_t* f0; int f0rs;
  const uint16_t* Ap; int aps; uint32_t region;
  const int16_t* bx; const int16_t* by;
  int conv_copies;               // 1 (or 0, default): plain P4 conv rings (valign kernels for conv2, 3, last); 3: P4x3
  const Taps* rty;               // coarse-resize taps per output row (taps(y, ih, h)) or null; made once per level
  const Taps* rtx;               // per output column for a non-2x width (taps(x, iw, w)) or null
  const int32_t* rxw;            // a 2x +- 1 width's column table (near2x_table, 128-aligned) or null: the vector resize
};

// Scratch of one band (one thread): rings and row buffers; sizes from chain_scratch_bytes().
struct BandScratch {
  uint8_t* ring[5];              // stage 0 (source) .. 3 (conv3), 3 rows each in P4x3, per head for stages 1..3
  uint8_t* stage;                // the source row as the hook delivers it (P4, copy 1 only)
  uint8_t* zero;                 // a zero row block (9 planes)
  uint8_t* R;                    // the motion / delta9 conv row: 4 U16 planes
  uint8_t* S;                    // the resized coarser row: 4 U16 planes
  uint8_t* T;                    // a head's output row before the flat conversion: 4 U16 planes
  uint8_t* F;                    // the mask row f0 and the base grid bx copied into VTCM (2 U16 planes)
  int32_t* vrow;                 // resize scratch (4 planes of roundup(iw, 64) words, 64 before index 0, 128-aligned)
  uint32_t* gscr;                // 256 words
  void* mtab;                    // the heads' motion tables (motion_tab): 2 x MOTION_TAB_VECTORS vectors; null: the compiled row
  void* gdst;                    // 4 vectors (512 bytes) in VTCM, or null (scalar mask fetch)
  int copies;                    // the conv-ring copies this scratch was carved for (1 or 3)
  unsigned long long* prof;      // FC_CHAIN_PROF builds only: 8 per-stage cycle counters (null: none)
};

// copies: 1 (default) plain P4 conv rings, 3 P4x3 conv rings (needed by a blob with 16-bit-multiplier convs).
inline size_t chain_scratch_bytes(int w, int iw, int copies = 3) {
  const int ps = plane_stride_u8(w), ps16 = plane_stride_u16(w), cc = copies == 1 ? 1 : 3;
  return (size_t)3 * 9 * ps            // source ring (3 groups x 3 copies)
         + (size_t)3 * ps               // source staging row
         + (size_t)3 * 2 * 3 * 2 * cc * ps  // conv1..3 rings, two heads, 2 groups x copies
         + (size_t)9 * ps               // zero row
         + (size_t)3 * 4 * ps16 + 2 * ps16   // R, S, T, F
         + (size_t)(4 * (iw + 64) + 128) * 4 + 1024 + 2 * MOTION_TAB_VECTORS * 128 + 8 * 256;
}

inline uint8_t* carve(uint8_t*& p, size_t n) { uint8_t* r = p; p += (n + 127) & ~(size_t)127; return r; }

// Lays out a band's scratch in buf (128-aligned, chain_scratch_bytes(w, iw) bytes, zeroed by the caller before the
// first band of each level: positions never written must read zero, and the carving depends on w).
inline void band_scratch(uint8_t* buf, int w, int iw, BandScratch& s, void* gdst, int copies = 3) {
  const int ps = plane_stride_u8(w), ps16 = plane_stride_u16(w), cc = copies == 1 ? 1 : 3;
  uint8_t* p = buf;
  s.ring[0] = carve(p, (size_t)3 * 9 * ps);
  s.stage = carve(p, (size_t)3 * ps);
  s.ring[1] = carve(p, (size_t)2 * 3 * 2 * cc * ps);
  s.ring[2] = carve(p, (size_t)2 * 3 * 2 * cc * ps);
  s.ring[3] = carve(p, (size_t)2 * 3 * 2 * cc * ps);
  s.ring[4] = nullptr;
  s.zero = carve(p, (size_t)9 * ps);
  s.R = carve(p, (size_t)4 * ps16);
  s.S = carve(p, (size_t)4 * ps16);
  s.T = carve(p, (size_t)4 * ps16);
  s.F = carve(p, (size_t)2 * ps16);
  s.vrow = (int32_t*)carve(p, (size_t)(4 * (iw + 64) + 128) * 4) + 64;
  s.gscr = (uint32_t*)carve(p, 1024);
  s.mtab = carve(p, 2 * MOTION_TAB_VECTORS * 128);
  s.gdst = gdst;
  s.copies = cc;
  s.prof = nullptr;
}

#ifdef __hexagon__
// 4 U16 planes (plane stride ps16, pixel 0) -> one flat row of 4-channel pixels (8 bytes each): vshuff by halfwords
// (channels 0/1 and 2/3), then by words. 64-pixel blocks by vectors (unaligned stores); the last block ends at the row's
// end and overlaps the one before it (the same values: no byte past the row is written).
FC_HOT inline void planes_to_flat4(const uint8_t* rb, int ps16, int w, uint16_t* orow) {
  int x0 = 0;
  for (; x0 < w; x0 += 64) {
    if (x0 + 64 > w) {
      if (w < 64) break;
      x0 = w - 64;
    }
    const HVX_Vector P0 = *(const HVX_UVector*)(rb + 2 * x0), P1 = *(const HVX_UVector*)(rb + ps16 + 2 * x0);
    const HVX_Vector P2 = *(const HVX_UVector*)(rb + 2 * ps16 + 2 * x0), P3 = *(const HVX_UVector*)(rb + 3 * ps16 + 2 * x0);
    const HVX_VectorPair A = Q6_W_vshuff_VVR(P1, P0, -2), B = Q6_W_vshuff_VVR(P3, P2, -2);
    const HVX_VectorPair Lo = Q6_W_vshuff_VVR(Q6_V_lo_W(B), Q6_V_lo_W(A), -4), Hi = Q6_W_vshuff_VVR(Q6_V_hi_W(B), Q6_V_hi_W(A), -4);
    HVX_UVector* d = (HVX_UVector*)(orow + (size_t)x0 * 4);
    d[0] = Q6_V_lo_W(Lo); d[1] = Q6_V_hi_W(Lo); d[2] = Q6_V_lo_W(Hi); d[3] = Q6_V_hi_W(Hi);
  }
  for (int x = x0; x < w; x++)
    for (int c = 0; c < 4; c++) orow[(size_t)x * 4 + c] = ((const uint16_t*)(rb + (size_t)c * ps16))[x];
}

// Output rows [y0, y1) of every head of the chain at this level.
FC_HOT inline void chain_band(const ChainLevel& L, int y0, int y1, BandScratch& s) {
  const int w = L.w, h = L.h, ps = plane_stride_u8(w), ps16 = plane_stride_u16(w);
  const int sg = L.src_groups;
  const bool db = L.head[0].mp == nullptr;
  // ring row blocks (P4x3: plane g copy c at + (3 g + c) * ps), stage k (0 = source: 9 planes), head hd, row r mod 3
  auto srow = [&](int r) -> uint8_t* { return s.ring[0] + (size_t)(r % 3) * 9 * ps + MARGIN; };
  // default plain P4 rings (P4x3 rings measured no faster with the exact requantisation: GDa0 2.72 vs 2.68 ms); a
  // 16-bit-multiplier conv (ConvParams.reserved = 1) exists only in the P4x3 kernels, so it forces P4x3
  bool m16 = false;
  for (int hd = 0; hd < L.nheads; hd++)
    for (int k = 0; k < 4; k++) m16 = m16 || L.head[hd].conv[k]->reserved == 1;
  const int cc = (L.conv_copies == 3 || m16) ? 3 : 1;
  if (cc > s.copies) return;   // scratch carved for plain P4 rings: refuse rather than overrun (see chain_scratch_bytes)
#ifndef FC_ALL_VARIANTS
  if (cc == 3) return;           // the P4x3-ring kernels are not built (FC_ALL_VARIANTS); chain_plan refuses M16 blobs
#endif
  auto crow = [&](int k, int hd, int r) -> uint8_t* { return s.ring[k] + ((size_t)hd * 3 + (r % 3)) * 2 * cc * ps + MARGIN; };
  const bool fold = sg == 3;
  // the source ring in plain P4 (+ the folded plane) for the generated conv1 blocks; P4x3 for the round-1
  // kernels (FC_CONV_V1) and for P4x3 conv rings
#ifdef FC_CONV_V1
  const bool p4src = false;
#else
  const bool p4src = cc == 1 && w > 64;   // (small levels: the round-1 path measured faster)
#endif
  const uint8_t* zero = s.zero + MARGIN;
  auto in_rows = [&](int k, int hd, int r, const uint8_t* rin[3]) {   // input rows r - 1 .. r + 1 of stage k (k = 1: source)
    for (int d = 0; d < 3; d++) {
      const int yy = r - 1 + d;
      rin[d] = (yy < 0 || yy >= h) ? zero : (k == 1 ? srow(yy) : crow(k - 1, hd, yy));
    }
  };
  const int lo = y0 - 4 < 0 ? 0 : y0 - 4;
  [[maybe_unused]] bool bx_copied = false;
  int32_t mk[2][7];
  bool masm[2] = {false, false};   // the motion pass of head hd on the generated block
#ifndef FC_CONV_V1
  for (int hd = 0; !db && s.gdst && s.mtab && hd < L.nheads; hd++) masm[hd] = motion_tab((HVX_Vector*)s.mtab + MOTION_TAB_VECTORS * hd, mk[hd], *L.head[hd].mp, L.aps, L.region);
#endif
#ifdef FC_CHAIN_PROF   // per-stage cycles of this band into s.prof[0..7]: source, conv1..3, last conv, resize, motion/delta9, flat
  unsigned long long pc_ = qurt_get_core_pcycles();
#define FC_PROF(i) do { const unsigned long long n_ = qurt_get_core_pcycles(); if (s.prof) s.prof[i] += n_ - pc_; pc_ = n_; } while (0)
#else
#define FC_PROF(i) do { } while (0)
#endif
  for (int st = lo; st < y1 + 4; st++) {
    // source row st
    if (st < h) {
      const uint8_t* r1 = L.src(L.src_ctx, st, s.stage + MARGIN, ps);
      if (p4src) expand_p4_row(r1, ps, fold ? 2 : sg, fold, w, srow(st), ps);
      else expand3_row(r1, ps, fold ? 2 : sg, fold, w, srow(st), ps);
    }
    FC_PROF(0);
    for (int hd = 0; hd < L.nheads; hd++) {
      const Head& H = L.head[hd];
      for (int k = 1; k <= 3; k++) {   // conv k row st - k, needed for rows [y0 - 4 + k, y1 + 4 - k)
        const int r = st - k;
        if (r < 0 || r >= h || r < y0 - 4 + k || r >= y1 + 4 - k) continue;
        const uint8_t* rin[3];
        in_rows(k, hd, r, rin);
        if (k == 1 && p4src && fold) conv3x3_row_fold(rin, ps, crow(k, hd, r), ps, w, *H.conv[0], *H.prep[0]);
        else if ((k == 1 && !p4src) || cc == 3) conv3x3_row3_any(rin, ps, crow(k, hd, r), ps, w, *H.conv[k - 1], *H.prep[k - 1], cc == 3);
        else conv3x3_row_any(rin, ps, crow(k, hd, r), ps, w, *H.conv[k - 1]);
        FC_PROF(k);
      }
      const int r = st - 4;            // the last conv and the motion pass / delta9 for row st - 4
      if (r < y0 || r >= y1 || r >= h) continue;
      const uint8_t* rin[3];
      in_rows(4, hd, r, rin);
      if (cc == 3) conv3x3_row3_any(rin, ps, s.R + MARGIN, ps16, w, *H.conv[3], *H.prep[3]);
      else if (H.negzw && w > 64) conv3x3_row_negzw(rin, ps, s.R + MARGIN, ps16, w, *H.conv[3]);
      else conv3x3_row_any(rin, ps, s.R + MARGIN, ps16, w, *H.conv[3]);
      FC_PROF(4);
      const uint16_t* R[4]; const uint16_t* S[4]; uint16_t* O[4];
      for (int c = 0; c < 4; c++) {
        R[c] = (const uint16_t*)(s.R + MARGIN + c * ps16);
        S[c] = (const uint16_t*)(s.S + MARGIN + c * ps16);
        O[c] = H.flat ? (uint16_t*)(s.T + MARGIN + c * ps16) : (uint16_t*)(H.out + (size_t)r * H.ors + c * H.ops);
      }
      const bool skip = L.coarse != nullptr;
      if (skip && (hd == 0 || db)) {   // the resized coarser row is shared by both heads (G and Da use gamma's motion)
        const Taps t = L.rty ? L.rty[r] : taps(r, L.ih, h);
#ifndef FC_CONV_V1
        if (t.i1 + 1 < L.ih) {   // the next coarse row (4 planes) into L2 ahead of use (the coarse image is in DDR)
          const uint64_t ctl = ((uint64_t)(uint32_t)L.crs << 32) | ((uint64_t)(uint32_t)L.crs << 16) | 1u;
          __asm__ __volatile__("l2fetch(%0,%1)" : : "r"(L.coarse + (size_t)(t.i1 + 1) * L.crs - MARGIN), "r"(ctl) : "memory");
        }
#endif
        const uint16_t* ca[4]; const uint16_t* cb[4];
        for (int c = 0; c < 4; c++) {
          ca[c] = (const uint16_t*)(L.coarse + (size_t)t.i0 * L.crs + c * L.cps);
          cb[c] = (const uint16_t*)(L.coarse + (size_t)t.i1 * L.crs + c * L.cps);
        }
        if (w == 2 * L.iw) {
          uint16_t* const so[4] = {(uint16_t*)S[0], (uint16_t*)S[1], (uint16_t*)S[2], (uint16_t*)S[3]};
          resize2x_rows4(ca, cb, t.f, L.iw, s.vrow, so);
        } else {   // 2x +- 1 (every flow width not 2 below a multiple of 32 has such levels): vector with L.rxw
          uint16_t* const so[4] = {(uint16_t*)S[0], (uint16_t*)S[1], (uint16_t*)S[2], (uint16_t*)S[3]};
          resize_rows4_odd(ca, cb, t.f, L.iw, w, L.rxw, L.rtx, s.vrow, so);
        }
      }
      FC_PROF(5);
      if (!db) {
#ifndef FC_CONV_V1
        if (hd == 0 && r + 2 < h) {   // the mask row f0 two rows ahead into L2 (f0 is in DDR)
          const uint64_t ctl = ((uint64_t)(uint32_t)L.f0rs << 32) | ((uint64_t)(uint32_t)L.f0rs << 16) | 1u;
          __asm__ __volatile__("l2fetch(%0,%1)" : : "r"(L.f0 + (size_t)(r + 2) * L.f0rs), "r"(ctl) : "memory");
        }
#endif
#ifndef FC_CONV_V1
        // the motion pass reads f0 and bx per 64 pixels right before using them: from DDR (L2) that exposed the load
        // latency in every step; copied into VTCM first (bx once per band, f0 once per row)
        uint16_t* f0v = (uint16_t*)(s.F + MARGIN);
        int16_t* bxv = (int16_t*)(s.F + ps16 + MARGIN);
        if (!bx_copied) {
          for (int x0 = 0; x0 < w; x0 += 64) *(HVX_Vector*)(bxv + x0) = *(const HVX_UVector*)(L.bx + x0);
          bx_copied = true;
        }
        if (hd == 0)
          for (int x0 = 0; x0 < w; x0 += 64) *(HVX_Vector*)(f0v + x0) = *(const HVX_UVector*)(L.f0 + (size_t)r * L.f0rs + 2 * x0);
        if (masm[hd]) motion_row_asm((HVX_Vector*)s.mtab + MOTION_TAB_VECTORS * hd, mk[hd], R, S, f0v, bxv, L.by[r], L.Ap, O, *H.mp, (HVX_Vector*)s.gdst);
        else motion_row(R, S, f0v, bxv, L.by[r], L.Ap, L.aps, O, *H.mp, s.gscr, (HVX_Vector*)s.gdst, L.region);
#else
        motion_row(R, S, (const uint16_t*)(L.f0 + (size_t)r * L.f0rs), L.bx, L.by[r], L.Ap, L.aps, O, *H.mp, s.gscr, (HVX_Vector*)s.gdst, L.region);
#endif
      } else {   // delta9: out = sat16(conv + resized coarser out2), in the shared U16 encoding
        const HVX_Vector flip = Q6_V_vsplat_R(0x80008000);
        for (int c = 0; c < 4; c++)
          for (int x0 = 0; x0 < w; x0 += 64) {
            HVX_Vector v = *(const HVX_Vector*)(R[c] + x0);
            if (skip) v = Q6_V_vxor_VV(Q6_Vh_vadd_VhVh_sat(Q6_V_vxor_VV(v, flip), Q6_V_vxor_VV(*(const HVX_Vector*)(S[c] + x0), flip)), flip);
            *(HVX_Vector*)(O[c] + x0) = keep_first(v, 2 * (w - x0));
          }
      }
      FC_PROF(6);
      if (H.flat) planes_to_flat4(s.T + MARGIN, ps16, w, (uint16_t*)(H.flat + (size_t)r * H.frs));
      FC_PROF(7);
    }
  }
#undef FC_PROF
}
#endif

}  // namespace fc
