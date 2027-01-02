// The motion-pass kernels for the LSFG flow engine (gamma4 / delta4), Hexagon V73 HVX 128 B: row functions.
//
// Per pixel and half (xy = channels 0, 1; zw = 2, 3), all codes (twin_conv.py twin_motion is the
// bit-exact numpy twin; against the stock v2c emulation it is 100 % equal at levels 0, 1, 5, 6, >= 99.2 % (max 1)
// at 2-4 where the mask is resized):
//   dm  = sat16((R - 32768) + sat16(2 (S - 32768)))   R: the motion conv (U16 planar), S: the coarser motion resized
//   g   = sat16(round(dm * Kg) + base)               grid codes less 32768 (x: per column table, y: per row)
//   f1  = bilinear(A, g) with border clamp, two roundings, A = 65280 - 256 beta (the mask image's own size)
//   out = round(round(dm * f0 * s) * f1 * s), s = float32(1/65280) (M = its mantissa << 7), f0 = A at the level size
// Planes are the conv's U16 planar layout (conv_hvx.h): one plane per channel, 128 zero bytes before pixel 0,
// stride a multiple of 256 bytes, readable to the next 64-pixel boundary.
//
// The mask lookup at a data-dependent position is a gather from the "pair image" Ap: Ap[y][x + 1] holds
// (A[y][clip(x)] >> 8) | (A[y][clip(x + 1)] >> 8) << 8 for x = -1 .. wm - 1, so one 16-bit fetch gives both
// horizontal taps with the border clamp built in; rows are clamped before the fetch.
#pragma once
#include <stdint.h>
#include <string.h>
#ifdef __hexagon__
#include <hexagon_types.h>
#include <hvx_hexagon_protos.h>
#endif
#include "conv_hvx.h"
#ifdef __hexagon__
#include "warp_asm.h"
#endif

namespace fc {

struct MotionParams {
  int32_t w, h, wm, hm, skip, Rg, Rs, Ms;
  int32_t Mg[4];           // signed grid multipliers: x(xy), y(xy), x(zw), y(zw); rounding shift Rg
  int32_t gpre;            // the grid product's accumulator pre-shift (dm << gpre before the multiply)
  int32_t reserved[3];
};
static_assert(sizeof(MotionParams) == 16 * 4, "MotionParams layout");
constexpr int MOTION_TAB_VECTORS = 16;   // a head's constants for the generated block (motion_tab)

// ---- per-level preparation from the mask (scalar; the mask is shared by G and Da at a level)
// beta: U8 [hm][wm]; Ap: (hm) rows of (wm + 1) u16, stride aps (entries). f0: level-size u16 planes? no: one plane
// per row, stride f0s (entries), the stock Resize of A (Q8 weights, two roundings) or A itself when the sizes agree.
inline void mask_pair_image(const uint8_t* beta, int hm, int wm, uint16_t* Ap, int aps) {
  for (int y = 0; y < hm; y++) {
    const uint8_t* b = beta + (size_t)y * wm;
    uint16_t* d = Ap + (size_t)y * aps;
    for (int x = -1; x < wm; x++) {
      const int xa = x < 0 ? 0 : x, xb = x + 1 > wm - 1 ? wm - 1 : x + 1;
      d[x + 1] = (uint16_t)((255 - b[xa]) | (255 - b[xb]) << 8);
    }
  }
}
#ifdef __hexagon__
// One pair-image row with HVX: b points at the beta row (wm bytes, readable to the next 128-byte boundary + 128),
// d at entry 0 (x = -1) of the pair-image row (2-byte aligned is enough).
inline void mask_pair_row_hvx(const uint8_t* b, int wm, uint16_t* d) {
  for (int x = 0; x < wm; x += 128) {
    const HVX_Vector a0 = Q6_V_vnot_V(*(const HVX_UVector*)(b + x));        // 255 - b[x]
    const HVX_Vector a1 = Q6_V_vnot_V(*(const HVX_UVector*)(b + x + 1));    // 255 - b[x + 1]
    const HVX_VectorPair pr = Q6_W_vshuff_VVR(a1, a0, -1);                         // (a0[i], a1[i]) halfwords
    *(HVX_UVector*)(d + 1 + x) = Q6_V_lo_W(pr);
    *(HVX_UVector*)(d + 1 + x + 64) = Q6_V_hi_W(pr);
  }
  d[0] = (uint16_t)((255 - b[0]) * 0x101);
  d[wm] = (uint16_t)((255 - b[wm - 1]) * 0x101);
}
// f0 = 65280 - 256 beta when the mask has the level's size (b readable to the next 128-byte boundary)
inline void mask_f0_row_hvx(const uint8_t* b, int w, uint16_t* f0) {
  for (int x = 0; x < w; x += 128) {
    const HVX_Vector a = Q6_V_vnot_V(*(const HVX_UVector*)(b + x));         // 255 - b, as the high byte
    const HVX_VectorPair pr = Q6_W_vshuff_VVR(a, Q6_V_vzero(), -1);                // (0, a) = 256 a
    *(HVX_UVector*)(f0 + x) = Q6_V_lo_W(pr);
    *(HVX_UVector*)(f0 + x + 64) = Q6_V_hi_W(pr);
  }
}
#endif
struct Taps { int i0, i1, f; };   // half-pixel source taps and the Q14 weight of i1 (the stock Resize, clamped)
inline Taps taps(int i, int n_in, int n_out) {
  // s = (i + 0.5) n_in / n_out - 0.5, clamped to [0, n_in - 1]; f = round((s - floor(s)) * 16384), exact in integers:
  // s * 2 n_out = (2i + 1) n_in - n_out
  long num = (long)(2 * i + 1) * n_in - n_out, den = 2L * n_out;
  if (num < 0) num = 0;
  if (num > (long)(n_in - 1) * den) num = (long)(n_in - 1) * den;
  Taps t;
  t.i0 = (int)(num / den);
  t.i1 = t.i0 + 1 < n_in ? t.i0 + 1 : n_in - 1;
  const long rem = num - (long)t.i0 * den;      // fraction = rem / den
  t.f = (int)((rem * 32768 + den) / (2 * den));   // round half up of rem * 16384 / den
  return t;
}
inline void mask_f0_row(const uint8_t* beta, int hm, int wm, int y, int h, int w, uint16_t* f0) {
  if (hm == h && wm == w) {
    for (int x = 0; x < w; x++) f0[x] = (uint16_t)(65280 - 256 * beta[(size_t)y * wm + x]);
    return;
  }
  const Taps ty = taps(y, hm, h);
  for (int x = 0; x < w; x++) {
    const Taps tx = taps(x, wm, w);
    auto A = [&](int yy, int xx) { return (long long)(65280 - 256 * beta[(size_t)yy * wm + xx]); };
    const long long v0 = (A(ty.i0, tx.i0) * (16384 - ty.f) + A(ty.i1, tx.i0) * ty.f + 2) >> 2;
    const long long v1 = (A(ty.i0, tx.i1) * (16384 - ty.f) + A(ty.i1, tx.i1) * ty.f + 2) >> 2;
    f0[x] = (uint16_t)((v0 * (16384 - tx.f) + v1 * tx.f + (1LL << 25)) >> 26);
  }
}

#ifdef __hexagon__
// The f0 image of a mask as wide as the level or one column narrower (every flow size's levels 1..5), 64 columns a step, the same
// integers as mask_f0_image_tab's loop: with a = 255 - beta and P = a0 (16384 - fy) + a1 fy (< 2^22) that is
// (P[i0] (16384 - f) + P[i1] f + 2^19) >> 20, and i0 = x - 1, i1 = x at such widths (f = 0 at both ends). In 32 bits, D = P[x] - P[x - 1]:
// (64 P[x - 1] + 2048 + (D >> 8) f + ((D & 255) f >> 8)) >> 12. False (nothing written): another width, or the taps are not those.
constexpr int MASK_NEAR_MAX_W = 512;
FC_HOT inline bool mask_f0_image_near(const uint8_t* beta, int hm, int wm, int h, int w, uint8_t* f0, int rs, const Taps* tx, const Taps* tyt, int bs) {
  const bool same = w == wm;
  if ((!same && w != wm + 1) || w > MASK_NEAR_MAX_W || ((uintptr_t)f0 & 127) || (rs & 127)) return false;
  alignas(128) int32_t tf[MASK_NEAR_MAX_W + 64];   // the columns' weights: per 64, the even ones, then the odd ones
  if (!same)
    for (int x = 0; x < ((w + 63) & ~63); x++) {
      if (x < w && (tx[x].i0 != (x ? x - 1 : 0) || tx[x].i1 != (x && x < wm ? x : x ? wm - 1 : 1 < wm ? 1 : wm - 1) || ((x == 0 || x == wm) && tx[x].f))) return false;
      tf[(x & ~63) + 32 * (x & 1) + ((x & 63) >> 1)] = x < w ? tx[x].f : 0;
    }
  const HVX_Vector c32 = Q6_V_vsplat_R(32), c2048 = Q6_V_vsplat_R(2048), m255 = Q6_V_vsplat_R(255);
  for (int y = 0; y < h; y++) {
    const Taps ty = tyt ? tyt[y] : taps(y, hm, h);
    const int wt = ((16384 - ty.f) & 0xFFFF) | ty.f << 16;
    const uint8_t* b0 = beta + (size_t)ty.i0 * bs;
    const uint8_t* b1 = beta + (size_t)ty.i1 * bs;
    HVX_Vector* d = (HVX_Vector*)(f0 + (size_t)y * rs);
    HVX_Vector po = Q6_V_vzero();
    HVX_VectorPair w0 = Q6_W_vcombine_VV(po, po), w1 = w0;
    for (int x = 0; x < w; x += 64) {
      const bool second = x & 64;
      if (!second) {   // (a row is read to the next 128 bytes past its start at most, like mask_pair_row_hvx; column wm has f = 0)
        w0 = Q6_Wuh_vunpack_Vub(x < wm ? Q6_V_vnot_V(*(const HVX_UVector*)(b0 + x)) : Q6_V_vzero());
        w1 = Q6_Wuh_vunpack_Vub(x < wm ? Q6_V_vnot_V(*(const HVX_UVector*)(b1 + x)) : Q6_V_vzero());
      }
      const HVX_Vector a0 = second ? Q6_V_hi_W(w0) : Q6_V_lo_W(w0), a1 = second ? Q6_V_hi_W(w1) : Q6_V_lo_W(w1);
      const HVX_Vector E = Q6_Vw_vdmpy_VhRh_sat(Q6_Vh_vshuffe_VhVh(a1, a0), wt), O = Q6_Vw_vdmpy_VhRh_sat(Q6_Vh_vshuffo_VhVh(a1, a0), wt);
      if (same) {
        *d++ = Q6_Vuh_vasr_VwVwR_sat(Q6_Vw_vadd_VwVw(O, c32), Q6_Vw_vadd_VwVw(E, c32), 6);
        continue;
      }
      if (x == 0) po = Q6_V_valign_VVR(E, E, 4);   // P[-1] = P[0]
      const HVX_Vector prev[2] = {Q6_V_vlalign_VVR(O, po, 4), E}, cur[2] = {E, O};
      HVX_Vector X[2];
#pragma clang loop unroll(full)
      for (int k = 0; k < 2; k++) {
        const HVX_Vector f = *(const HVX_Vector*)(tf + x + 32 * k), D = Q6_Vw_vsub_VwVw(cur[k], prev[k]);
        const HVX_Vector lo = Q6_Vuw_vlsr_VuwR(Q6_Vw_vmpyie_VwVuh(Q6_V_vand_VV(D, m255), f), 8);
        X[k] = Q6_Vw_vadd_VwVw(Q6_Vw_vadd_VwVw(Q6_Vw_vasl_VwR(prev[k], 6), c2048), Q6_Vw_vadd_VwVw(Q6_Vw_vmpyie_VwVuh(Q6_Vw_vasr_VwR(D, 8), f), lo));
      }
      *d++ = Q6_Vuh_vasr_VwVwR_sat(X[1], X[0], 12);
      po = O;
    }
  }
  return true;
}
#endif

// The whole f0 image (rows of stride rs bytes) when the mask is not at the level's size: the column taps once.
// tx: the column taps taps(x, wm, w) (w entries), ty: the row taps taps(y, hm, h) (h entries) or null; bs: beta's row
// stride in bytes (0: wm, dense).
inline void mask_f0_image_tab(const uint8_t* beta, int hm, int wm, int h, int w, uint8_t* f0, int rs, const Taps* tx, const Taps* tyt,
                              int bs = 0) {
  if (bs <= 0) bs = wm;
#ifdef __hexagon__
  if (mask_f0_image_near(beta, hm, wm, h, w, f0, rs, tx, tyt, bs)) return;
#endif
  for (int y = 0; y < h; y++) {
    const Taps ty = tyt ? tyt[y] : taps(y, hm, h);
    const uint8_t* b0 = beta + (size_t)ty.i0 * bs;
    const uint8_t* b1 = beta + (size_t)ty.i1 * bs;
    uint16_t* d = (uint16_t*)(f0 + (size_t)y * rs);
    for (int x = 0; x < w; x++) {
      const Taps& t = tx[x];
      // the vertical sums fit int32 (<= 65280 * 16384 + 2 < 2^31): only the last product needs 64 bits
      const int32_t v0 = ((65280 - 256 * b0[t.i0]) * (16384 - ty.f) + (65280 - 256 * b1[t.i0]) * ty.f + 2) >> 2;
      const int32_t v1 = ((65280 - 256 * b0[t.i1]) * (16384 - ty.f) + (65280 - 256 * b1[t.i1]) * ty.f + 2) >> 2;
      d[x] = (uint16_t)(((long long)v0 * (16384 - t.f) + (long long)v1 * t.f + (1LL << 25)) >> 26);
    }
  }
}
inline void mask_f0_image(const uint8_t* beta, int hm, int wm, int h, int w, uint8_t* f0, int rs, Taps* tx /* w entries */) {
  for (int x = 0; x < w; x++) tx[x] = taps(x, wm, w);
  mask_f0_image_tab(beta, hm, wm, h, w, f0, rs, tx, nullptr);
}

// ---- the coarser motion resized to the level (one channel, one output row)
// ca, cb: coarse rows (U16 biased planes) of the taps of this row, fy their Q8 weight (of cb); vrow: scratch of at least
// iw + 64 int32 with 32 words of margin before index 0 (vrow points at index 0). out: the U16 plane row (ow pixels).
// tab: the horizontal taps of every output column (taps(x, iw, ow), made once per level: chain_plan), or null.
inline void resize_row_scalar(const uint16_t* ca, const uint16_t* cb, int fy, int iw, uint16_t* out, int ow, const Taps* tab = nullptr) {
  for (int x = 0; x < ow; x++) {
    const Taps tx = tab ? tab[x] : taps(x, iw, ow);
    // |vertical sum| <= 2^29 + 2: int32 (arithmetic shifts as before); only the last product needs 64 bits
    const int32_t v0 = (((int)ca[tx.i0] - 32768) * (16384 - fy) + ((int)cb[tx.i0] - 32768) * fy + 2) >> 2;
    const int32_t v1 = (((int)ca[tx.i1] - 32768) * (16384 - fy) + ((int)cb[tx.i1] - 32768) * fy + 2) >> 2;
    long long r = ((long long)v0 * (16384 - tx.f) + (long long)v1 * tx.f + (1LL << 25)) >> 26;
    r += 32768;
    out[x] = (uint16_t)(r < 0 ? 0 : r > 65535 ? 65535 : r);
  }
}

// ---- widths of 2x +- 1 (ow == 2 iw - 1 or 2 iw + 1): every level of a flow whose width is not 2 below a multiple of 32
// has one (the level sizes are ceil(ceil((W >> L) / 2) / 2)). resize_row_scalar there cost ~200 thread cycles a pixel and
// channel (with taps() per pixel: two 64-bit divisions), 5-7x the whole frame call when it hit level 0.
// At these widths every output column x reads coarse column i0(x) = (x >> 1) - 1 + b(x) with b(x) in {0, 1} (checked for
// every iw up to 2049 by tests/test_thor_npu_oddsize.py, and per level by near2x_table, which refuses otherwise) and
// i1 = i0 + 1, or i0 at the right edge (where f = 0 and the repeated last coarse value stands in). So the 2x kernel's
// three neighbour vectors V[j - 1], V[j], V[j + 1] (j = x >> 1) carry every tap: a per-column select and per-column Q14
// weights, from a table made once per level. The table: f | b << 16 per column, in resize_near2x_rows4's lane order
// (block k of 64 columns = its 32 even columns x = 64 k + 2 i, then its 32 odd ones), 0 at columns >= ow.
// Every width takes the vector kernel (one 64-column step costs less than ~45 cycles a column and plane of the scalar
// resize even at 3 columns; the smallest flows' level 1 is 60-64 wide, where the scalar resize alone added ~45 %).
constexpr int NEAR2X_MIN_OW = 1;
inline int near2x_table_words(int ow) { return (ow + 63) & ~63; }
inline bool near2x_width(int iw, int ow) { return iw >= 1 && (ow == 2 * iw - 1 || ow == 2 * iw + 1); }
// resize_near2x_rows4's words of vrow per plane (4 planes): V[0, iw) and the last value repeated up to here. At most
// iw + 64, so it fits both callers' vrow (chain_scratch_bytes: 4 (iw + 64) + 64 words; tf_flow: 4 (roundup(iw, 64) + 64)).
inline int near2x_vrow_plane(int iw) { return ((iw + 32) & ~31) + 32; }
// The table of (iw, ow) into tw (near2x_table_words(ow) entries); false (tw unspecified) when the width is not 2x +- 1
// or a column breaks the rule above.
inline bool near2x_table(int iw, int ow, int32_t* tw) {
  if (!near2x_width(iw, ow)) return false;
  const int n = near2x_table_words(ow);
  for (int x = 0; x < n; x++) {
    int32_t v = 0;
    if (x < ow) {
      const Taps t = taps(x, iw, ow);
      const int b = t.i0 - ((x >> 1) - 1);
      if (b < 0 || b > 1 || t.f < 0 || t.f > 16384 || !(t.i1 == t.i0 + 1 || (t.i1 == t.i0 && t.i0 == iw - 1))) return false;
      v = t.f | b << 16;
    }
    tw[64 * (x >> 6) + 32 * (x & 1) + ((x & 63) >> 1)] = v;
  }
  return true;
}
// Whether resize_near2x_rows4 takes a row of these pointers (else resize_row_scalar with the column taps).
inline bool near2x_vector_ok(int ow, const int32_t* tw, const void* const p[], int np) {
  if (!tw || ow < NEAR2X_MIN_OW) return false;
  uintptr_t al = (uintptr_t)tw;
  for (int i = 0; i < np; i++) al |= (uintptr_t)p[i];
  return (al & 127) == 0;
}
// The lane arithmetic of resize_near2x_rows4 for one plane in portable C (the host tests run it against the twin):
// V = round((a (16384 - fy) + b fy) / 4) per coarse column (Q12, |V| <= 2^27), the coarse row's ends repeated; per
// column v0 = V[i0], v1 = V[i0 + 1] by the select, and round((v0 (16384 - f) + v1 f) / 2^26) (41-bit products) in 32-bit
// pieces: v = 2^16 h + l (h = v >> 16, 0 <= l < 2^16), A = h0 (16384 - f) + h1 f (|A| <= 2^25), B = l0 (16384 - f) + l1 f
// (0 <= B < 2^30): (2^16 A + B + 2^25) >> 26 = (A + ((B + 2^25) >> 16)) >> 10, exactly; + 32768, saturated to U16.
inline void resize_near2x_row_model(const uint16_t* ca, const uint16_t* cb, int fy, int iw, int ow, const int32_t* tw, uint16_t* out) {
  auto V = [&](int j) {
    j = j < 0 ? 0 : j > iw - 1 ? iw - 1 : j;
    return (((int)ca[j] - 32768) * (16384 - fy) + ((int)cb[j] - 32768) * fy + 2) >> 2;
  };
  for (int x = 0; x < ow; x++) {
    const int32_t t = tw[64 * (x >> 6) + 32 * (x & 1) + ((x & 63) >> 1)];
    const int j = x >> 1, f = t & 0xffff;
    const bool b = t > 0xffff;
    const int32_t v0 = b ? V(j) : V(j - 1), v1 = b ? V(j + 1) : V(j);
    const int32_t A = (v0 >> 16) * (16384 - f) + (v1 >> 16) * f;
    const int32_t B = (v0 & 0xffff) * (16384 - f) + (v1 & 0xffff) * f;
    const int32_t X = (A + ((B + (1 << 25)) >> 16) + (1 << 25)) >> 10;
    out[x] = (uint16_t)(X < 0 ? 0 : X > 65535 ? 65535 : X);
  }
}

#ifdef __hexagon__
// 2x horizontal (ow == 2 iw): V = round((a (16384 - fy) + b fy) / 4) per coarse pixel (Q12, int32), then
// out[2j] = round((V[j-1] + 3 V[j]) / 2^14), out[2j+1] = round((3 V[j] + V[j+1]) / 2^14), V replicated past both ends.
inline void resize2x_row_v1(const uint16_t* ca, const uint16_t* cb, int fy, int iw, int32_t* vrow, uint16_t* out);

// The per-plane entry point (B's tf_flow resize_rows calls it) stays the round-1 code; the chain uses resize2x_rows4.
inline void resize2x_row(const uint16_t* ca, const uint16_t* cb, int fy, int iw, int32_t* vrow, uint16_t* out) {
  resize2x_row_v1(ca, cb, fy, iw, vrow, out);
}

// The 4 planes of a row at exactly 2x (ow == 2 iw), 128 output columns a step. With V the coarse row after the vertical
// taps (Q12, replicated past both ends), out[2j] = round((V[j-1] + 3 V[j]) / 2^14) and out[2j+1] = round((3 V[j] + V[j+1]) / 2^14).
// Two things make it short: the products are taken per pair of rows (a (16384 - fy) + b fy is one vdmpy a pair of
// halfwords), which leaves the even coarse columns in one vector (E) and the odd ones in another (O), each other's neighbours;
// and V = (x + 2) >> 2 stays as 4 V = (x + 2) & ~3, so the output is the rounded high halfword of 4 V[j-1] + 3 (4 V[j]): no
// shift at all. (|4 V| <= 2^29, the sum <= 2^31 - 2^16 + 2^15: no overflow.)
FC_HOT inline void resize2x_rows4(const uint16_t* const ca[4], const uint16_t* const cb[4], int fy, int iw, int32_t* vrow, uint16_t* const out[4]) {
  uintptr_t al = 0;
  for (int c = 0; c < 4; c++) al |= (uintptr_t)ca[c] | (uintptr_t)cb[c] | (uintptr_t)out[c];
  if (al & 127) {
    for (int c = 0; c < 4; c++) resize2x_row(ca[c], cb[c], fy, iw, vrow, out[c]);
    return;
  }
  const HVX_Vector flip = Q6_V_vsplat_R(0x80008000), two = Q6_V_vsplat_R(2), m4 = Q6_V_vsplat_R(~3);
  const int w = ((16384 - fy) & 0xFFFF) | fy << 16;
  const int nb = (iw + 63) >> 6, tail = iw & 63;
  struct EO { HVX_Vector e, o; };
  auto taps = [&](HVX_Vector a, HVX_Vector b) {
    const HVX_Vector sa = Q6_V_vxor_VV(a, flip), sb = Q6_V_vxor_VV(b, flip);
    EO r;
    r.e = Q6_V_vand_VV(Q6_Vw_vadd_VwVw(Q6_Vw_vdmpy_VhRh_sat(Q6_Vh_vshuffe_VhVh(sb, sa), w), two), m4);
    r.o = Q6_V_vand_VV(Q6_Vw_vadd_VwVw(Q6_Vw_vdmpy_VhRh_sat(Q6_Vh_vshuffo_VhVh(sb, sa), w), two), m4);
    return r;
  };
  auto load = [&](int c, int k) {   // block k's inputs; past column iw - 1 the last one repeated
    HVX_Vector a = *(const HVX_Vector*)(ca[c] + 64 * k), b = *(const HVX_Vector*)(cb[c] + 64 * k);
    if (tail && k == nb - 1) {
      const HVX_VectorPred q = Q6_Q_vsetq_R(2 * tail);
      a = Q6_V_vmux_QVV(q, a, Q6_Vh_vsplat_R(ca[c][iw - 1]));
      b = Q6_V_vmux_QVV(q, b, Q6_Vh_vsplat_R(cb[c][iw - 1]));
    }
    return taps(a, b);
  };
  EO cur[4];
  HVX_Vector po[4];   // the block before's odd columns
#pragma clang loop unroll(full)
  for (int c = 0; c < 4; c++) { cur[c] = load(c, 0); po[c] = Q6_V_valign_VVR(cur[c].e, cur[c].e, 4); }   // V[-1] = V[0]
  for (int k = 0; k < nb; k++) {
    EO nx[4];
    if (k + 1 < nb) {
      if (k + 2 < nb || !tail) {
        HVX_Vector a[4], b[4];
#pragma clang loop unroll(full)
        for (int c = 0; c < 4; c++) { a[c] = *(const HVX_Vector*)(ca[c] + 64 * (k + 1)); b[c] = *(const HVX_Vector*)(cb[c] + 64 * (k + 1)); }
#pragma clang loop unroll(full)
        for (int c = 0; c < 4; c++) nx[c] = taps(a[c], b[c]);
      } else {
#pragma clang loop unroll(full)
        for (int c = 0; c < 4; c++) nx[c] = load(c, k + 1);
      }
    } else {
#pragma clang loop unroll(full)
      for (int c = 0; c < 4; c++) nx[c].e = nx[c].o = Q6_V_vlalign_VVR(cur[c].o, cur[c].o, 4);   // V[iw] = V[iw - 1]
    }
#pragma clang loop unroll(full)
    for (int c = 0; c < 4; c++) {
      const HVX_Vector E = cur[c].e, O = cur[c].o;
      const HVX_Vector E3 = Q6_Vw_vadd_VwVw(Q6_Vw_vadd_VwVw(E, E), E), O3 = Q6_Vw_vadd_VwVw(Q6_Vw_vadd_VwVw(O, O), O);
      const HVX_Vector om = Q6_V_vlalign_VVR(O, po[c], 4), ep = Q6_V_valign_VVR(nx[c].e, E, 4);
      const HVX_Vector r01 = Q6_Vh_vround_VwVw_sat(Q6_Vw_vadd_VwVw(E3, O), Q6_Vw_vadd_VwVw(om, E3));   // columns 4 i, 4 i + 1
      const HVX_Vector r23 = Q6_Vh_vround_VwVw_sat(Q6_Vw_vadd_VwVw(O3, ep), Q6_Vw_vadd_VwVw(E, O3));   // columns 4 i + 2, 4 i + 3
      const HVX_VectorPair z = Q6_W_vshuff_VVR(r23, r01, -4);
      *(HVX_Vector*)(out[c] + 128 * k) = Q6_V_vxor_VV(Q6_V_lo_W(z), flip);
      if (128 * k + 64 < 2 * iw) *(HVX_Vector*)(out[c] + 128 * k + 64) = Q6_V_vxor_VV(Q6_V_hi_W(z), flip);
      po[c] = O;
      cur[c] = nx[c];
    }
  }
}

// The 4 planes of a row at a 2x +- 1 width (ow == 2 iw +- 1; tw: near2x_table(iw, ow)): resize_near2x_row_model's
// arithmetic, 64 columns a step. ca, cb, out, tw and vrow 128-byte aligned (near2x_vector_ok); vrow: 4 *
// near2x_vrow_plane(iw) words; out written to the next 64-column boundary (the columns past ow hold V values).
FC_HOT inline void resize_near2x_rows4(const uint16_t* const ca[4], const uint16_t* const cb[4], int fy, int iw, int ow,
                                       const int32_t* tw, int32_t* vrow, uint16_t* const out[4]) {
  const HVX_Vector flip = Q6_V_vsplat_R(0x80008000);
  const int wa = (16384 - fy) | (16384 - fy) << 16, wb = fy | fy << 16;
  const HVX_Vector two = Q6_V_vsplat_R(2);
  const int vs = near2x_vrow_plane(iw);
  for (int j = 0; j < iw; j += 64) {   // pass 1 (resize2x_rows4's): the vertical taps, Q12 words
    HVX_Vector a[4], b[4];
#pragma clang loop unroll(full)
    for (int c = 0; c < 4; c++) { a[c] = *(const HVX_Vector*)(ca[c] + j); b[c] = *(const HVX_Vector*)(cb[c] + j); }
#pragma clang loop unroll(full)
    for (int c = 0; c < 4; c++) {
      const HVX_VectorPair A = Q6_Ww_vunpack_Vh(Q6_V_vxor_VV(a[c], flip)), B = Q6_Ww_vunpack_Vh(Q6_V_vxor_VV(b[c], flip));
      const HVX_Vector v0 = Q6_Vw_vmpyiacc_VwVwRh(Q6_Vw_vmpyi_VwRh(Q6_V_lo_W(A), wa), Q6_V_lo_W(B), wb);
      const HVX_Vector v1 = Q6_Vw_vmpyiacc_VwVwRh(Q6_Vw_vmpyi_VwRh(Q6_V_hi_W(A), wa), Q6_V_hi_W(B), wb);
      *(HVX_Vector*)(vrow + c * vs + j) = Q6_Vw_vasr_VwR(Q6_Vw_vadd_VwVw(v0, two), 2);
      *(HVX_Vector*)(vrow + c * vs + j + 32) = Q6_Vw_vasr_VwR(Q6_Vw_vadd_VwVw(v1, two), 2);
    }
  }
  const int b0 = iw & ~31;   // the last value repeated from column iw to the plane's end (V[i0 + 1] at the right edge)
  for (int c = 0; c < 4; c++) {
    int32_t* vr = vrow + c * vs;
    const HVX_Vector last = Q6_V_vsplat_R(vr[iw - 1]);
    *(HVX_Vector*)(vr + b0) = Q6_V_vmux_QVV(first_bytes(4 * (iw - b0)), *(const HVX_Vector*)(vr + b0), last);
    for (int i = b0 + 32; i < vs; i += 32) *(HVX_Vector*)(vr + i) = last;
  }
  const HVX_Vector k16 = Q6_V_vsplat_R(16384), lo16 = Q6_V_vsplat_R(0xffff), r25 = Q6_V_vsplat_R(1 << 25);
  const int nko = (ow + 63) >> 6;
  for (int c = 0; c < 4; c++) {
    const int32_t* vr = vrow + c * vs;
    HVX_Vector cur = *(const HVX_Vector*)vr;
    HVX_Vector prev = Q6_V_valign_VVR(cur, cur, 4);   // its last word is V[0]: V[-1] = V[0]
    for (int k = 0; k < nko; k++) {
      const HVX_Vector next = *(const HVX_Vector*)(vr + 32 * (k + 1));   // (32 (nko + 1) <= vs)
      const HVX_Vector vm = Q6_V_vlalign_VVR(cur, prev, 4), vp = Q6_V_valign_VVR(next, cur, 4);   // V[j - 1], V[j + 1]
      HVX_Vector X[2];
#pragma clang loop unroll(full)
      for (int hh = 0; hh < 2; hh++) {   // even columns, then odd ones
        const HVX_Vector t = *(const HVX_Vector*)(tw + 64 * k + 32 * hh);
        const HVX_VectorPred sel = Q6_Q_vcmp_gt_VwVw(t, lo16);                    // b = 1: i0 = j
        const HVX_Vector v0 = Q6_V_vmux_QVV(sel, cur, vm), v1 = Q6_V_vmux_QVV(sel, vp, cur);
        const HVX_Vector wl = Q6_Vw_vsub_VwVw(k16, t);                            // low halfword: 16384 - f
        const HVX_Vector A = Q6_Vw_vmpyieacc_VwVwVuh(Q6_Vw_vmpyie_VwVuh(Q6_Vw_vasr_VwR(v0, 16), wl), Q6_Vw_vasr_VwR(v1, 16), t);
        const HVX_Vector B = Q6_Vw_vmpyieacc_VwVwVuh(Q6_Vw_vmpyie_VwVuh(Q6_V_vand_VV(v0, lo16), wl), Q6_V_vand_VV(v1, lo16), t);
        X[hh] = Q6_Vw_vadd_VwVw(Q6_Vw_vadd_VwVw(A, Q6_Vw_vasr_VwR(Q6_Vw_vadd_VwVw(B, r25), 16)), r25);
      }
      *(HVX_Vector*)(out[c] + 64 * k) = Q6_Vuh_vasr_VwVwR_sat(X[1], X[0], 10);   // even columns from X[0]
      prev = cur;
      cur = next;
    }
  }
}

// A coarse row's 4 planes resized to a width that is NOT exactly 2x: resize_near2x_rows4 when the width is 2x +- 1 (tw:
// its near2x_table, else null) and near2x_vector_ok, else resize_row_scalar with the column taps rtx (null: taps() per
// column). Both callers (chain_band's skip input, tf_flow's pass0 / delta5 sources) go through here.
inline void resize_rows4_odd(const uint16_t* const ca[4], const uint16_t* const cb[4], int fy, int iw, int ow, const int32_t* tw,
                             const Taps* rtx, int32_t* vrow, uint16_t* const out[4]) {
  const void* const p[13] = {vrow, ca[0], ca[1], ca[2], ca[3], cb[0], cb[1], cb[2], cb[3], out[0], out[1], out[2], out[3]};
  if (near2x_vector_ok(ow, tw, p, 13)) {
    resize_near2x_rows4(ca, cb, fy, iw, ow, tw, vrow, out);
    return;
  }
  for (int c = 0; c < 4; c++) resize_row_scalar(ca[c], cb[c], fy, iw, out[c], ow, rtx);
}

inline void resize2x_row_v1(const uint16_t* ca, const uint16_t* cb, int fy, int iw, int32_t* vrow, uint16_t* out) {
  const HVX_Vector flip = Q6_V_vsplat_R(0x80008000);
  const int wa = (16384 - fy) | (16384 - fy) << 16, wb = fy | fy << 16;
  const HVX_Vector two = Q6_V_vsplat_R(2);
  for (int j = 0; j < iw; j += 64) {
    const HVX_Vector a = Q6_V_vxor_VV(*(const HVX_UVector*)(ca + j), flip);
    const HVX_Vector b = Q6_V_vxor_VV(*(const HVX_UVector*)(cb + j), flip);
    const HVX_VectorPair A = Q6_Ww_vunpack_Vh(a), B = Q6_Ww_vunpack_Vh(b);
    HVX_Vector v0 = Q6_Vw_vmpyiacc_VwVwRh(Q6_Vw_vmpyi_VwRh(Q6_V_lo_W(A), wa), Q6_V_lo_W(B), wb);
    HVX_Vector v1 = Q6_Vw_vmpyiacc_VwVwRh(Q6_Vw_vmpyi_VwRh(Q6_V_hi_W(A), wa), Q6_V_hi_W(B), wb);
    v0 = Q6_Vw_vasr_VwR(Q6_Vw_vadd_VwVw(v0, two), 2);   // Q14 -> Q12, rounded
    v1 = Q6_Vw_vasr_VwR(Q6_Vw_vadd_VwVw(v1, two), 2);
    *(HVX_UVector*)(vrow + j) = v0;
    *(HVX_UVector*)(vrow + j + 32) = v1;
  }
  vrow[-1] = vrow[0];
  vrow[iw] = vrow[iw - 1];
  for (int j = 0; j < iw; j += 32) {
    const HVX_Vector vm = *(const HVX_UVector*)(vrow + j - 1), vc = *(const HVX_UVector*)(vrow + j), vp = *(const HVX_UVector*)(vrow + j + 1);
    const HVX_Vector E = Q6_Vw_vmpyiacc_VwVwRh(vm, vc, 0x00030003);
    const HVX_Vector O = Q6_Vw_vmpyiacc_VwVwRh(vp, vc, 0x00030003);
    const HVX_Vector r = Q6_V_vxor_VV(Q6_Vh_vasr_VwVwR_rnd_sat(O, E, 14), flip);   // out[2j + 2i] = E[i], out[2j + 2i + 1] = O[i]
    *(HVX_UVector*)(out + 2 * j) = r;
  }
}

inline HVX_Vector mul_round16(HVX_VectorPair n, HVX_Vector m, int R) {   // even/odd words -> natural int16, round(n * M / 2^S)
  return Q6_Vh_vasr_VwVwR_rnd_sat(mul_hi(Q6_V_hi_W(n), m), mul_hi(Q6_V_lo_W(n), m), R);
}

// One output row of the motion pass. R[c], S[c] (S may be null without a coarser level), f0: level row; bx: int16 base
// codes less 32768 per column (>= ceil(w / 64) * 64 entries); by: this row's; Ap, aps: the pair image; out[c]: planes.
// scratch: 256 words (vector aligned).
FC_HOT inline void motion_row(const uint16_t* const R[4], const uint16_t* const S[4], const uint16_t* f0, const int16_t* bx, int by,
                       const uint16_t* Ap, int aps, uint16_t* const out[4], const MotionParams& p, uint32_t* scratch,
                       HVX_Vector* gdst = nullptr, uint32_t region = 0) {
  // gdst: two vectors (256 bytes; 512 reserved) in VTCM, and Ap in VTCM (region bytes): the mask fetch is a vgather; else scalar
  const HVX_Vector flip = Q6_V_vsplat_R(0x80008000);
  const HVX_Vector one = Q6_V_vsplat_R(0x00010001);
  const HVX_Vector Ms = Q6_V_vsplat_R(p.Ms);
  const HVX_Vector byv = Q6_Vh_vsplat_R(by);
  const int wm = p.wm, hm = p.hm;
  const int gmul = (1 << p.gpre) * 0x10001;
  const HVX_Vector xoff = Q6_V_vsplat_R(16384 * wm - 16384), yoff = Q6_V_vsplat_R(16384 * hm - 16384);
  const HVX_Vector m7fff = Q6_V_vsplat_R(0x7fff), c32768 = Q6_V_vsplat_R(32768);
  const HVX_Vector xlo = Q6_V_vsplat_R(-1), xhi = Q6_V_vsplat_R(wm - 1), zero = Q6_V_vzero(), yhi = Q6_V_vsplat_R(hm - 1);
  const HVX_Vector c64 = Q6_V_vsplat_R(64), c16k = Q6_V_vsplat_R(1 << 14), ff = Q6_V_vsplat_R(0xff), onew = Q6_V_vsplat_R(1);
  uint32_t* offs = scratch;                    // [0, 64): top-row offsets (even pixels, then odd), [64, 128): bottom
  uint16_t* res = (uint16_t*)(scratch + 128);  // [0, 64): top fetches, [64, 128): bottom
  for (int x0 = 0; x0 < p.w; x0 += 64) {
    HVX_Vector dm[4];
#pragma clang loop unroll(full)
    for (int c = 0; c < 4; c++) {
      HVX_Vector r = Q6_V_vxor_VV(*(const HVX_Vector*)(R[c] + x0), flip);
      if (p.skip) {
        HVX_Vector s = Q6_V_vxor_VV(*(const HVX_Vector*)(S[c] + x0), flip);
        r = Q6_Vh_vadd_VhVh_sat(r, Q6_Vh_vadd_VhVh_sat(s, s));
      }
      dm[c] = r;
    }
    const HVX_Vector f0v = *(const HVX_Vector*)(f0 + x0);
    const HVX_Vector bxv = *(const HVX_UVector*)(bx + x0);
#pragma clang loop unroll(full)
    for (int hh = 0; hh < 2; hh++) {
      // (measured: keeping the offsets in registers, or batching both halves' four gathers, made this pass SLOWER on
      // the device: 0.57 vs 0.475 ms at L0 on 4 threads; this is the first, faster form)
      const HVX_Vector gx = Q6_Vh_vadd_VhVh_sat(mul_round16(Q6_Ww_vmpy_VhRh(dm[2 * hh], gmul), Q6_V_vsplat_R(p.Mg[2 * hh]), p.Rg), bxv);
      const HVX_Vector gy = Q6_Vh_vadd_VhVh_sat(mul_round16(Q6_Ww_vmpy_VhRh(dm[2 * hh + 1], gmul), Q6_V_vsplat_R(p.Mg[2 * hh + 1]), p.Rg), byv);
      const HVX_VectorPair X = Q6_Ww_vmpy_VhRh(gx, wm | wm << 16), Y = Q6_Ww_vmpy_VhRh(gy, hm | hm << 16);
      HVX_Vector fxw[2], fyw[2];
#pragma clang loop unroll(full)
      for (int k = 0; k < 2; k++) {   // k = 0: even pixels, 1: odd pixels
        const HVX_Vector xf = Q6_Vw_vadd_VwVw(k ? Q6_V_hi_W(X) : Q6_V_lo_W(X), xoff);
        const HVX_Vector yf = Q6_Vw_vadd_VwVw(k ? Q6_V_hi_W(Y) : Q6_V_lo_W(Y), yoff);
        fxw[k] = Q6_V_vand_VV(xf, m7fff);
        fyw[k] = Q6_V_vand_VV(yf, m7fff);
        HVX_Vector xi = Q6_Vw_vasr_VwR(xf, 15), yi = Q6_Vw_vasr_VwR(yf, 15);
        xi = Q6_Vw_vadd_VwVw(Q6_Vw_vmin_VwVw(Q6_Vw_vmax_VwVw(xi, xlo), xhi), onew);
        const HVX_Vector yt = Q6_Vw_vmin_VwVw(Q6_Vw_vmax_VwVw(yi, zero), yhi);
        const HVX_Vector yb = Q6_Vw_vmin_VwVw(Q6_Vw_vmax_VwVw(Q6_Vw_vadd_VwVw(yi, onew), zero), yhi);
        *(HVX_Vector*)(offs + 32 * k) = Q6_Vw_vadd_VwVw(Q6_Vw_vmpyi_VwRh(yt, aps | aps << 16), xi);
        *(HVX_Vector*)(offs + 64 + 32 * k) = Q6_Vw_vadd_VwVw(Q6_Vw_vmpyi_VwRh(yb, aps | aps << 16), xi);
      }
      HVX_Vector Tv, Bv;
      if (gdst) {   // byte offsets, even pixels then odd; the word-offset gather fills halfword 2i from the pair's low
                    // vector, 2i + 1 from its high one: natural pixel order, split back into even / odd words below
        const HVX_Vector* o = (const HVX_Vector*)offs;
        Q6_vgather_ARMWw(gdst, (uint32_t)Ap, region - 1, Q6_W_vcombine_VV(Q6_Vw_vadd_VwVw(o[1], o[1]), Q6_Vw_vadd_VwVw(o[0], o[0])));
        Q6_vgather_ARMWw(gdst + 1, (uint32_t)Ap, region - 1, Q6_W_vcombine_VV(Q6_Vw_vadd_VwVw(o[3], o[3]), Q6_Vw_vadd_VwVw(o[2], o[2])));
        Tv = gdst[0];
        Bv = gdst[1];
      } else {
        for (int i = 0; i < 128; i++) res[i] = Ap[offs[i]];
        Tv = *(const HVX_Vector*)res;
        Bv = *(const HVX_Vector*)(res + 64);
      }
      const HVX_VectorPair T = gdst ? Q6_Wuw_vzxt_Vuh(Tv) : Q6_Wuw_vunpack_Vuh(Tv);
      const HVX_VectorPair B = gdst ? Q6_Wuw_vzxt_Vuh(Bv) : Q6_Wuw_vunpack_Vuh(Bv);
      HVX_Vector f1w[2];
#pragma clang loop unroll(full)
      for (int k = 0; k < 2; k++) {
        const HVX_Vector t = k ? Q6_V_hi_W(T) : Q6_V_lo_W(T), b = k ? Q6_V_hi_W(B) : Q6_V_lo_W(B);
        const HVX_Vector iwy = Q6_Vw_vsub_VwVw(c32768, fyw[k]), iwx = Q6_Vw_vsub_VwVw(c32768, fxw[k]);
        HVX_Vector v0 = Q6_Vw_vmpyieacc_VwVwVuh(Q6_Vw_vmpyie_VwVuh(Q6_V_vand_VV(t, ff), iwy), Q6_V_vand_VV(b, ff), fyw[k]);
        HVX_Vector v1 = Q6_Vw_vmpyieacc_VwVwVuh(Q6_Vw_vmpyie_VwVuh(Q6_Vw_vasr_VwR(t, 8), iwy), Q6_Vw_vasr_VwR(b, 8), fyw[k]);
        v0 = Q6_Vw_vasr_VwR(Q6_Vw_vadd_VwVw(v0, c64), 7);
        v1 = Q6_Vw_vasr_VwR(Q6_Vw_vadd_VwVw(v1, c64), 7);
        const HVX_Vector f = Q6_Vw_vmpyieacc_VwVwVuh(Q6_Vw_vmpyie_VwVuh(v0, iwx), v1, fxw[k]);
        f1w[k] = Q6_Vw_vasr_VwR(Q6_Vw_vadd_VwVw(f, c16k), 15);
      }
      const HVX_Vector f1 = Q6_Vh_vshuffe_VhVh(f1w[1], f1w[0]);   // natural order u16
#pragma clang loop unroll(full)
      for (int c = 2 * hh; c < 2 * hh + 2; c++) {
        const HVX_Vector y = mul_round16(Q6_Ww_vmpy_VhVuh(dm[c], f0v), Ms, p.Rs);
        const HVX_Vector o = Q6_V_vxor_VV(mul_round16(Q6_Ww_vmpy_VhVuh(y, f1), Ms, p.Rs), flip);
        *(HVX_Vector*)(out[c] + x0) = keep_first(o, 2 * (p.w - x0));
      }
    }
  }
  (void)one;
}

// The same row on the generated block (warp_asm.h mo_row: a third of the packets). motion_tab makes a head's constants once
// per band in t (MOTION_TAB_VECTORS vectors, VTCM), k and returns whether the block covers these parameters: a mask up to
// 16383 x 8191 at the pair image's stride, and 8 <= 16 - gpre + Rg <= 22 (every parameter set of every flow size so far).
inline bool motion_tab(HVX_Vector* t, int32_t k[7], const MotionParams& p, int aps, uint32_t region) {
  const int sh = 16 - p.gpre + p.Rg - 7;
  if (p.gpre < 0 || p.gpre > 14 || p.Rg < 1 || sh < 1 || sh > 15 || p.Rs < 0 || p.Rs > 15 || p.wm > 16383 || p.hm > 8191 || aps > 16383) return false;
  t[0] = Q6_V_vsplat_R(0x80008000);
  t[1] = Q6_V_vsplat_R(p.Ms);
  for (int c = 0; c < 4; c++) {
    t[2 + c] = Q6_Vh_vsplat_R(p.Mg[c] >> 16);
    t[6 + c] = Q6_Vh_vsplat_R(p.Mg[c] & 0xFFFF);
  }
  t[10] = Q6_V_vsplat_R(32768 * p.wm + 32768);
  t[11] = Q6_V_vsplat_R(32768 * p.hm - 32768);
  t[12] = Q6_V_vsplat_R(p.wm | (p.hm - 1) << 16);
  t[13] = Q6_V_vsplat_R(1 << 16);
  t[14] = Q6_V_vsplat_R(64);
  t[15] = Q6_V_vzero();
  k[0] = 2 * p.wm * 0x10001;
  k[1] = 2 * p.hm * 0x10001;
  k[2] = 2 | (2 * aps) << 16;
  k[3] = sh;
  k[4] = p.Rs;
  k[5] = (int32_t)region - 1;
  k[6] = (p.w + 63) >> 6;
  return true;
}
FC_HOT inline void motion_row_asm(HVX_Vector* t, const int32_t k[7], const uint16_t* const R[4], const uint16_t* const S[4], const uint16_t* f0,
                                  const int16_t* bx, int by, const uint16_t* Ap, uint16_t* const out[4], const MotionParams& p, HVX_Vector* gdst) {
  t[15] = Q6_Vh_vsplat_R(by);
  if (p.skip) warp::mo_row_skip(t, R, S, f0, (const uint16_t*)bx, out, k, Ap, gdst);
  else warp::mo_row(t, R, f0, (const uint16_t*)bx, out, k, Ap, gdst);
  if (p.w & 63) {   // zero past the row's end
    const HVX_VectorPred q = first_bytes(2 * (p.w & 63));
    for (int c = 0; c < 4; c++) {
      HVX_Vector* d = (HVX_Vector*)(out[c] + (p.w & ~63));
      *d = Q6_V_vand_QV(q, *d);
    }
  }
}
#endif

}  // namespace fc

// The licence line is at the end, so the line numbers this file's logging passes stay as they were.
// SPDX-License-Identifier: GPL-3.0-or-later
