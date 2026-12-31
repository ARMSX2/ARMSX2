// The stable API for hosting the flow chains (kernels/chain_hvx.h) from a parameter blob: what an engine
// needs to build one level's chain, size its buffers and prepare the level's mask. No HTP types.
//
// Blob of one chain at one level (twin_conv.py op_params_blob / chain_blobs; little endian):
//   int32 header[16] = {0x31434646 "FFC1", kind (0: G / Da heads on pass0, 1: Db on delta5), w, h, iw, ih (coarser
//                       level, 0 0 without), nheads (1 or 2: G and Da on one pass0 at L1 / L0), wm, hm (mask size; 0
//                       for Db), C (source channels: 9 pass0, 4 delta5), y0, rows (a band; an engine may ignore them),
//                       0, 0, 0, 0}
//   per head: 4 x fc::ConvParams (conv1, conv2, conv3, the last conv to U16), then (kind 0) fc::MotionParams
//   (kind 0) int16 bx[roundup(w, 64)] (base grid codes less 32768 per column), int16 by[h] (per row)
// Usage per frame and level:
//   ChainPlan pl; chain_plan(blob, n, pl);                       // once per flow size (pure parsing + weight prep)
//   pl.L.src / src_ctx = the source hook
//   pl.L.coarse ...   = the coarser level's output, U16 planes (chain_set_coarse)
//   pl.L.head[i].out  = this level's output planes (chain_set_out), or convert per band afterwards
//   kind 0: chain_mask_bytes(pl) bytes of VTCM (pair image) + chain_f0_bytes(pl) of DDR, then chain_prepare_mask() on one
//           thread (or rows split), before the bands; the VTCM may be released when the level's bands are done.
//   per band (one HVX context each): BandScratch from chain_scratch_bytes(w, iw, copies) bytes (copies = 3 if the blob
//           has 16-bit-multiplier convs, else 1: chain_plan_copies), ZEROED WHENEVER THE WIDTH
//           CHANGES (i.e. before each level; it may be reused across frames for the same level: the rings rely on
//           never-written positions staying zero, and band_scratch carves by the level's plane stride), 512 bytes of
//           VTCM for the gather targets (or null: scalar fetch, ~1.5x slower motion pass), then
//           chain_band(pl.L, y0, y1, scratch).
#pragma once
#include <stdint.h>
#include <string.h>
#include "chain_hvx.h"
#include "chain_mask.h"

namespace fc {

struct BlobHeader { int32_t magic, kind, w, h, iw, ih, nheads, wm, hm, C, y0, rows, r0, r1, r2, r3; };
static_assert(sizeof(BlobHeader) == 64, "BlobHeader layout");

struct ChainPlan {
  BlobHeader hd;
  ChainLevel L;                    // filled except the source hook, coarse planes, outputs, mask buffers
  ConvPrep prep[2][4];
  const ConvParams* conv[2][4];
  const MotionParams* mp[2];
  const int16_t* bx; const int16_t* by;
  Taps rty[2048], rtx[2048];       // the coarse-resize taps of this level (rows; columns when the width is not 2x)
  Taps mty[2048], mtx[2048];       // the mask resize's taps (kind 0 when the mask is not at the level's size)
  bool mtab;
  alignas(128) int32_t rxw[2048];  // a 2x +- 1 width's column table for the vector resize (near2x_table; L.rxw)
};

// Parses the blob (which must outlive the plan: the plan points into it). Returns false on a malformed blob.
inline bool chain_plan(const uint8_t* blob, size_t n, ChainPlan& pl) {
  if (n < sizeof(BlobHeader)) return false;
  memset(&pl, 0, sizeof(pl));
  memcpy(&pl.hd, blob, sizeof(BlobHeader));
  const BlobHeader& h = pl.hd;
  if (h.magic != 0x31434646 || h.nheads < 1 || h.nheads > 2 || h.w < 1 || h.h < 1 || (h.C != 9 && h.C != 4) || (h.kind != 0 && h.kind != 1))
    return false;
  size_t off = sizeof(BlobHeader);
  for (int i = 0; i < h.nheads; i++) {
    for (int k = 0; k < 4; k++) {
      if (off + sizeof(ConvParams) > n) return false;
      pl.conv[i][k] = (const ConvParams*)(blob + off);
      off += sizeof(ConvParams);
      const ConvParams& c = *pl.conv[i][k];
      // only the shapes the kernels implement (a conv the dispatcher does not know would silently write nothing)
      const bool u8_8 = !c.u16in && !c.out16 && c.cout == 8 && (c.cin == 9 || c.cin == 8) && k < 3;
      const bool u8_4 = !c.u16in && !c.out16 && c.cout == 4 && c.cin == 4 && k < 3;
      const bool last = c.u16in && c.out16 && c.cout == 4 && (c.cin == 8 || c.cin == 4) && k == 3;
      if (!(u8_8 || u8_4 || last) || c.R < 1 || c.R > 15 || c.pre != 0  /* the P4x3 kernels assume it */ || (c.reserved == 1 && c.out16)) return false;
#ifndef FC_ALL_VARIANTS
      if (c.reserved == 1) return false;   // the 16-bit-multiplier kernels are not built (FC_ALL_VARIANTS)
#endif
      prepare_conv(c, pl.prep[i][k]);
    }
    if (h.kind == 0) {
      if (off + sizeof(MotionParams) > n) return false;
      pl.mp[i] = (const MotionParams*)(blob + off);
      off += sizeof(MotionParams);
      const MotionParams& m = *pl.mp[i];
      if (m.w != h.w || m.h != h.h || m.wm != h.wm || m.hm != h.hm || m.Rg < 1 || m.Rg > 15 || m.Rs < 1 || m.Rs > 15 || m.gpre < 0 || m.gpre > 14) return false;
    }
  }
  if (h.kind == 0) {
    const size_t wpad = (size_t)((h.w + 63) & ~63);
    if (off + (wpad + h.h) * 2 > n) return false;
    pl.bx = (const int16_t*)(blob + off);
    pl.by = pl.bx + wpad;
  }
  ChainLevel& L = pl.L;
  L.w = h.w; L.h = h.h; L.nheads = h.nheads; L.src_groups = (h.C + 3) / 4;
  L.iw = h.iw; L.ih = h.ih;
  L.bx = pl.bx; L.by = pl.by;
  for (int i = 0; i < h.nheads; i++) {
    for (int k = 0; k < 4; k++) { L.head[i].conv[k] = pl.conv[i][k]; L.head[i].prep[k] = &pl.prep[i][k]; }
    L.head[i].mp = pl.mp[i];
#ifndef FC_CONV_V1
    // in every shipped motion conv (8 -> 4, high-byte input, U16 out) the int8 weights and
    // int32 bias of output channels 2, 3 are the negation of channels 0, 1 and the multipliers are equal, and over every
    // reachable accumulator code(-a) = 65536 - code(a) (no rounding tie, far from saturation): compute 0, 1 only.
    // Taken only when the parameters show the symmetry exactly.
    if (h.kind == 0) {
      const ConvParams& c = *pl.conv[i][3];
      bool neg = c.cout == 4 && c.u16in && c.out16 && c.M[2] == c.M[0] && c.M[3] == c.M[1] &&
                 c.bias[2] == -c.bias[0] && c.bias[3] == -c.bias[1];
      for (int o = 0; o < 2 && neg; o++)
        for (int t = 0; t < 9 && neg; t++)
          for (int g = 0; g < 4 && neg; g++) {
            const uint32_t a = (uint32_t)c.w[(o * 9 + t) * 4 + g], b = (uint32_t)c.w[((o + 2) * 9 + t) * 4 + g];
            for (int j = 0; j < 4; j++) {
              const int8_t x = (int8_t)(a >> (8 * j)), y = (int8_t)(b >> (8 * j));
              if (x == -128 || y != (int8_t)(-x)) neg = false;
            }
          }
      L.head[i].negzw = neg;
    }
#endif
  }
  if (h.ih > 0 && h.iw > 0) {      // the coarse resize's taps once per level (no division per pixel or row in the bands)
    if (h.h > 2048 || h.w > 2048) return false;
    for (int y = 0; y < h.h; y++) pl.rty[y] = taps(y, h.ih, h.h);
    L.rty = pl.rty;
    if (h.w != 2 * h.iw) {
      for (int x = 0; x < h.w; x++) pl.rtx[x] = taps(x, h.iw, h.w);
      L.rtx = pl.rtx;
      if (near2x_table_words(h.w) <= 2048 && near2x_table(h.iw, h.w, pl.rxw)) L.rxw = pl.rxw;   // else the scalar resize
    }
  }
  if (h.kind == 0 && (h.hm != h.h || h.wm != h.w)) {   // the mask's resize taps once per level as well
    if (h.h > 2048 || h.w > 2048 || h.hm < 1 || h.wm < 1) return false;
    for (int y = 0; y < h.h; y++) pl.mty[y] = taps(y, h.hm, h.h);
    for (int x = 0; x < h.w; x++) pl.mtx[x] = taps(x, h.wm, h.w);
    pl.mtab = true;
  }
  L.aps = mask_stride(h.wm);
  L.region = h.kind == 0 ? mask_region(L.aps, h.hm) : 0;
  return true;
}

// The coarser level's output as U16 planes (4 per row; pixel 0 of row 0 of channel 0; row and plane strides in bytes:
// plane_stride_u16(iw) for the plane stride as chain_band's own outputs use).
inline void chain_set_coarse(ChainPlan& pl, const uint8_t* planes, int row_stride, int plane_stride) {
  pl.L.coarse = planes; pl.L.crs = row_stride; pl.L.cps = plane_stride;
}
// Head i's output planes (pixel 0 of row 0 of channel 0; strides in bytes).
inline void chain_set_out(ChainPlan& pl, int i, uint8_t* planes, int row_stride, int plane_stride) {
  pl.L.head[i].out = planes; pl.L.head[i].ors = row_stride; pl.L.head[i].ops = plane_stride; pl.L.head[i].flat = nullptr;
}
// Or head i's output as flat NHWC U16 rows (4 channels, 8 bytes per pixel; row 0 at rows, row stride in bytes): the
// chain converts each finished row itself (no separate output pass).
inline void chain_set_out_flat(ChainPlan& pl, int i, uint8_t* rows, int row_stride) {
  pl.L.head[i].flat = rows; pl.L.head[i].frs = row_stride; pl.L.head[i].out = nullptr;
}
// VTCM for the pair image (kind 0), DDR for the f0 rows (h rows of plane_stride_u16(w) bytes).
// The conv-ring copies chain_band will use for this plan (3 when any conv has the 16-bit multiplier, else
// plan.L.conv_copies, default 1): carve the band scratch with it.
inline int chain_plan_copies(const ChainPlan& pl) {
  for (int i = 0; i < pl.hd.nheads; i++)
    for (int k = 0; k < 4; k++)
      if (pl.conv[i][k]->reserved == 1) return 3;
  return pl.L.conv_copies == 3 ? 3 : 1;
}
inline size_t chain_mask_bytes(const ChainPlan& pl) { return pl.hd.kind == 0 ? mask_storage_bytes(pl.L.region) : 0; }
inline size_t chain_f0_bytes(const ChainPlan& pl) { return pl.hd.kind == 0 ? (size_t)pl.hd.h * plane_stride_u16(pl.hd.w) : 0; }

#ifdef __hexagon__
// The level's mask: beta U8 [hm][wm] at its NATIVE size (beta<min(L, 5)>; no resize by the caller), rows bstride bytes
// apart (0: dense, wm), every row readable to 256 bytes past its wm-th byte (a dense image: 256 bytes past its end;
// copy it if not), contents of the padding irrelevant (it is never used). Ap the pair image (VTCM, chain_mask_bytes),
// f0 rows [y0, y1) (DDR, chain_f0_bytes). Taps scratch tx: w entries (small levels; unused when the plan has its own).
// Shared by both heads and by G and Da at a level. Needs an HVX context.
inline void chain_prepare_mask(ChainPlan& pl, const uint8_t* beta, uint16_t* Ap, uint8_t* f0, int y0, int y1, Taps* tx, int bstride = 0) {
  const int hm = pl.hd.hm, wm = pl.hd.wm, w = pl.hd.w, h = pl.hd.h, ps16 = plane_stride_u16(w);
  const int bs = bstride > 0 ? bstride : wm;
  for (int y = 0; y < hm; y++) mask_pair_row_hvx(beta + (size_t)y * bs, wm, Ap + (size_t)y * pl.L.aps);
  if (hm == h && wm == w) {
    for (int y = y0; y < y1; y++) mask_f0_row_hvx(beta + (size_t)y * bs, w, (uint16_t*)(f0 + (size_t)y * ps16));
  } else if (pl.mtab) {
    mask_f0_image_tab(beta, hm, wm, h, w, f0, ps16, pl.mtx, pl.mty, bs);   // small levels: all rows
  } else {
    for (int x = 0; x < w; x++) tx[x] = taps(x, wm, w);
    mask_f0_image_tab(beta, hm, wm, h, w, f0, ps16, tx, nullptr, bs);
  }
  pl.L.Ap = Ap; pl.L.f0 = f0; pl.L.f0rs = ps16;
}
#endif

}  // namespace fc

// The licence line is at the end, so the line numbers this file's logging passes stay as they were.
// SPDX-License-Identifier: GPL-3.0-or-later
