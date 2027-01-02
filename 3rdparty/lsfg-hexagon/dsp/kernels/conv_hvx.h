// The 3x3 convolution row kernels for the LSFG flow engine on the compute DSP (Hexagon V73, HVX 128 B).
//
// Row functions: one output row from three input row pointers, no state between calls, so the same code serves a
// single-stage op and the streaming chain (ring buffers of rows).
//
// Layout "P4" (activations): a row of a C-channel U8 image is ceil(C / 4) planes, plane g holding channels
// 4g .. 4g + 3 of every pixel as one 32-bit word (byte j = channel 4g + j; channels past C are zero). A plane row has
// MARGIN zero bytes before pixel 0 (128-aligned) and is zero from pixel W to its end; plane g of a row starts at
// row + g * ps (ps = plane_stride_u8(W), a multiple of 128). Rows outside the image are a zero row. So one vector
// holds the same 4 channels of 32 pixels, and vrmpy(Vub, Rb) applies 4 weights of one output channel to them.
// U16 outputs (the motion and delta9 convs) are planar: one plane per channel, U16 per pixel, ps16 = plane_stride_u16.
//
// Arithmetic (twin_conv.py is the bit-exact numpy twin; its sweep proves it against the stock
// graph's emulation over every reachable accumulator): acc = bias + sum x * w (32-bit), or for a high-byte U16 input
// acc = (sum << 8) + bias; out = sat16(round((acc << pre) * M / 2^S)) + offset, saturated to the output type, with the
// rounding done on the high word of the 64-bit product (vmpye / vmpyo) by a rounding shift of S - 32.
#pragma once
#include <stdint.h>
#include <string.h>
#ifdef __hexagon__
#include <hexagon_types.h>
#include <hvx_hexagon_protos.h>
#endif

namespace fc {

// -DFC_HOT_SECTION puts the per-row kernels into one input section (.text.fc_hot) so the
// linker lays them out contiguously, whatever lands between them in the translation unit.
#ifdef FC_HOT_SECTION
#define FC_HOT __attribute__((section(".text.fc_hot")))
#else
#define FC_HOT
#endif
constexpr int MARGIN = 128;
constexpr size_t BETA0_TAB_BYTES = 48 * 128 + 2 * 128;   // fc::Beta0Tab + 128-byte alignment slack
inline int plane_stride_u8(int W) { return MARGIN + ((4 * W + 511) & ~511) + MARGIN; }   // 128-pixel blocks
inline int plane_stride_u16(int W) { return MARGIN + ((2 * W + 255) & ~255) + MARGIN; }

// Parameters of one conv layer, a flat int32 record (the test files and op parameter blobs carry it as is).
struct ConvParams {
  int32_t cin, cout, R, pre, out16, offset, u16in, reserved;   // reserved = 1: 16-bit multiplier (U8 out)
  int32_t w[16 * 9 * 4];   // [o][tap = 3 dy + dx][g]: 4 signed bytes, byte j = weight of input channel 4g + j
  int32_t bias[16];        // the graph's int32 bias (for a U16 input at weight scale x 1/65280: added after << 8)
  int32_t M[16];           // per-output-channel multiplier, < 2^31
};
static_assert(sizeof(ConvParams) == (8 + 576 + 32) * 4, "ConvParams layout");

#ifdef __hexagon__
// Bytes [0, n) of a vector true (n in 0..128).
inline HVX_VectorPred first_bytes(int n) { return n >= 128 ? Q6_Q_vsetq2_R(128) : Q6_Q_vsetq_R(n); }
inline HVX_Vector keep_first(HVX_Vector v, int n) {
  if (n >= 128) return v;
  if (n <= 0) return Q6_V_vzero();
  return Q6_V_vmux_QVV(Q6_Q_vsetq_R(n), v, Q6_V_vzero());
}

// The high word of the exact 64-bit product a * m (a, m signed 32-bit).
inline HVX_Vector mul_hi(HVX_Vector a, HVX_Vector m) {
  HVX_VectorPair p = Q6_W_vmpye_VwVuh(a, m);
  p = Q6_W_vmpyoacc_WVwVh(p, a, m);
  return Q6_V_hi_W(p);
}

// One output row. rin[dy]: group-0 plane at pixel 0 of input row y - 1 + dy (or a zero row); psi: input plane stride.
// out: group-0 plane (U8 P4) or channel-0 plane (U16) of the output row; pso: its plane stride. W: pixels.
// GI: input groups (ceil(cin / 4)), CO: output channels (4 or 8), U16IN: high-byte U16 input given as its U8 codes,
// OUT16: U16 planar output (offset 32768), NB: 32-pixel vectors per block (2 or 4).
// Loop order (measured, conv_probe.cpp): one thread issues at most ~0.9 vrmpy per cycle with everything in registers
// and ~0.65 when every vrmpy pair needs a fresh scalar weight, while four threads reach >3 per cycle in aggregate;
// so each scalar weight feeds NB vrmpys (4 output channels x NB vectors = 16 accumulators), output groups of 4
// channels one after another (the input rows are re-read per group: loads are cheap, weights are not).
// (Round 1 C++ kernel; conv3x3_row below runs the generated asm blocks for every shape they exist for.)
template <int GI, int CO, bool U16IN, bool OUT16, int NB>
FC_HOT inline void conv3x3_row_v1(const uint8_t* const rin[3], int psi, uint8_t* out, int pso, int W, const ConvParams& p) {
  const int R = p.R, pre = p.pre;
  for (int x0 = 0; x0 < W; x0 += 32 * NB) {
#pragma clang loop unroll(full)
    for (int q = 0; q < CO / 4; q++) {
      HVX_Vector acc[4][NB];
#pragma clang loop unroll(full)
      for (int j = 0; j < 4; j++) {
        const HVX_Vector b = U16IN ? Q6_V_vzero() : Q6_V_vsplat_R(p.bias[4 * q + j]);
#pragma clang loop unroll(full)
        for (int k = 0; k < NB; k++) acc[j][k] = b;
      }
#pragma clang loop unroll(full)
      for (int t = 0; t < 9; t++) {
        const int dy = t / 3, dx = t % 3;
#pragma clang loop unroll(full)
        for (int g = 0; g < GI; g++) {
          const uint8_t* s = rin[dy] + g * psi + 4 * (x0 + dx - 1);
          HVX_Vector X[NB];
#pragma clang loop unroll(full)
          for (int k = 0; k < NB; k++) X[k] = *(const HVX_UVector*)(s + 128 * k);
#pragma clang loop unroll(full)
          for (int j = 0; j < 4; j++) {
            const int32_t w = p.w[((4 * q + j) * 9 + t) * 4 + g];
#pragma clang loop unroll(full)
            for (int k = 0; k < NB; k++) acc[j][k] = Q6_Vw_vrmpyacc_VwVubRb(acc[j][k], X[k], w);
          }
        }
      }
      HVX_Vector hi[4][NB];
#pragma clang loop unroll(full)
      for (int j = 0; j < 4; j++) {
        const HVX_Vector m = Q6_V_vsplat_R(p.M[4 * q + j]);
#pragma clang loop unroll(full)
        for (int k = 0; k < NB; k++) {
          HVX_Vector a = acc[j][k];
          if (U16IN) a = Q6_Vw_vadd_VwVw(Q6_Vw_vasl_VwR(a, 8), Q6_V_vsplat_R(p.bias[4 * q + j]));
          if (pre) a = Q6_Vw_vasl_VwR(a, pre);
          hi[j][k] = mul_hi(a, m);
        }
      }
      if (!OUT16) {
#pragma clang loop unroll(full)
        for (int k = 0; k < NB; k++) {
          const HVX_Vector X = Q6_Vh_vasr_VwVwR_rnd_sat(hi[2][k], hi[0][k], R);
          const HVX_Vector Y = Q6_Vh_vasr_VwVwR_rnd_sat(hi[3][k], hi[1][k], R);
          const HVX_Vector B = Q6_Vub_vasr_VhVhR_sat(Y, X, 0);
          const int xb = x0 + 32 * k;
          *(HVX_Vector*)(out + q * pso + 4 * xb) = keep_first(B, 4 * (W - xb));
        }
      } else {
        const HVX_Vector flip = Q6_V_vsplat_R(0x80008000);
#pragma clang loop unroll(full)
        for (int j = 0; j < 4; j++)
#pragma clang loop unroll(full)
          for (int k = 0; k < NB; k += 2) {
            HVX_Vector V = Q6_Vh_vasr_VwVwR_rnd_sat(hi[j][k + 1], hi[j][k], R);   // pixels xb + i, xb + 32 + i interleaved
            V = Q6_V_vxor_VV(Q6_Vh_vdeal_Vh(V), flip);                          // in order, + 32768
            const int xb = x0 + 32 * k;
            *(HVX_Vector*)(out + (4 * q + j) * pso + 2 * xb) = keep_first(V, 2 * (W - xb));
          }
      }
    }
  }
}
#endif   // __hexagon__ (re-opened below)
}  // namespace fc

// the generated inline-asm blocks (kernels/gen_conv_asm.py -> conv_asm_core.h): every output
// channel of 32 NB pixels per block, taps + exact requantisation + stores in one hand-scheduled packet stream. Same
// arithmetic as conv3x3_row_v1 bit for bit (twin_conv.twin_conv). Build with -DFC_CONV_V1 for the round-1 kernels.
#include "conv_asm_core.h"

namespace fc {
#ifdef __hexagon__
typedef void (*ConvBlkFn)(const uint8_t* const*, uint8_t* const*, const int32_t*, const HVX_Vector*, int);
// The row loop around a generated block function F. Per call: the splat table (per pass of 4 channels: the 4 biases,
// then the 4 multipliers, as vectors), the blocks (the last one stored whole), then the part past W cleared (the P4
// and planar layouts need zeros there).
template <int GI, int CO, bool OUT16, int NB, ConvBlkFn F>
FC_HOT inline void conv3x3_row_blk(const uint8_t* const rin[3], int psi, uint8_t* out, int pso, int W, const ConvParams& p) {
  constexpr int NO = OUT16 ? 4 : CO / 4;
  HVX_Vector tab[2 * CO + 1];
#pragma clang loop unroll(full)
  for (int c = 0; c < CO; c++) {
    tab[8 * (c / 4) + c % 4] = Q6_V_vsplat_R(p.bias[c]);
    tab[8 * (c / 4) + 4 + c % 4] = Q6_V_vsplat_R(p.M[c]);
  }
  tab[2 * CO] = Q6_V_vsplat_R(0x80008000);   // the U16 output offset (vector 8 of the one-pass U16 shapes)
  int x0 = 0;
  for (; x0 < W; x0 += 32 * NB) {
    const uint8_t* ptr[3 * GI];
    uint8_t* o[NO];
#pragma clang loop unroll(full)
    for (int dy = 0; dy < 3; dy++)
#pragma clang loop unroll(full)
      for (int g = 0; g < GI; g++) ptr[dy * GI + g] = rin[dy] + g * psi + 4 * x0;
#pragma clang loop unroll(full)
    for (int i = 0; i < NO; i++) o[i] = out + i * pso + (OUT16 ? 2 : 4) * x0;
    F(ptr, o, p.w, tab, p.R);
  }
  const int vpx = OUT16 ? 64 : 32, bpp = OUT16 ? 2 : 4;
  for (int xb = W / vpx * vpx; xb < x0; xb += vpx)
    for (int i = 0; i < NO; i++) {
      HVX_Vector* d = (HVX_Vector*)(out + i * pso + bpp * xb);
      *d = keep_first(*d, bpp * (W - xb));
    }
}

// the motion conv (8 -> 4, high-byte input, U16 planar out) when its channels 2, 3 are the exact negation of
// 0, 1 (chain_plan checks the parameters: Head::negzw): channels 0, 1 computed, 2, 3 written as 65536 - code. Half the
// vrmpy and half the requantisation. Exact for every accumulator without a rounding tie (measured: none is
// reachable for the shipped parameters). W > 64.
inline void conv3x3_row_negzw(const uint8_t* const rin[3], int psi, uint8_t* out, int pso, int W, const ConvParams& p) {
  if (W > 192) conv3x3_row_blk<2, 4, true, 4, conv_blk_g2_p1_nb4_u16_hi_neg>(rin, psi, out, pso, W, p);
  else conv3x3_row_blk<2, 4, true, 2, conv_blk_g2_p1_nb2_u16_hi_neg>(rin, psi, out, pso, W, p);
}

// B's alpha0 and alpha2 taps rows (alpha_hvx.h taps_row, same arithmetic: alpha_twin is the specification)
// as generated asm blocks. Both return false (nothing written) when they do not apply (p.pre != 0, W <= 64): the caller
// then runs taps_row as before.
// alpha0: taps_row<4, 4, NB>(src = {top - 4, top, bot - 4, bot}, p, out, 0, W) -- one P4 output plane. Output channel 1
// is skipped (written 0) when its largest reachable accumulator (bias + 255 x its positive weights) is <= 0: then its
// requantised byte is 0 for every input ( true at every level of the shipped parameters).
FC_HOT inline bool alpha0_row_asm(const uint8_t* top, const uint8_t* bot, const ConvParams& p, uint8_t* out, int W) {
  if (p.pre != 0 || W <= 64) return false;
  int64_t mx = p.bias[1];
  for (int t = 0; t < 4; t++)
    for (int j = 0; j < 4; j++) { const int8_t v = (int8_t)((uint32_t)p.w[(9 + t) * 4] >> (8 * j)); if (v > 0) mx += 255 * v; }
  const bool c1zero = mx <= 0;
  HVX_Vector tab[8];
  for (int c = 0; c < 4; c++) { tab[c] = Q6_V_vsplat_R(p.bias[c]); tab[4 + c] = Q6_V_vsplat_R(p.M[c]); }
  const int NB = W > 192 ? 4 : 2;
  int x0 = 0;
  for (; x0 < W; x0 += 32 * NB) {
    const uint8_t* ptr[2] = {top + 4 * x0, bot + 4 * x0};
    uint8_t* o[1] = {out + 4 * x0};
    if (NB == 4) { if (c1zero) alpha0_blk_c1zero_nb4(ptr, o, p.w, tab, p.R); else alpha0_blk_nb4(ptr, o, p.w, tab, p.R); }
    else { if (c1zero) alpha0_blk_c1zero_nb2(ptr, o, p.w, tab, p.R); else alpha0_blk_nb2(ptr, o, p.w, tab, p.R); }
  }
  for (int xb = W / 32 * 32; xb < x0; xb += 32) { HVX_Vector* d = (HVX_Vector*)(out + 4 * xb); *d = keep_first(*d, 4 * (W - xb)); }
  return true;
}
// alpha2: taps_row<9, 8, NB>(src, p, out, pso, W) with src[3 dy + 0] = r[dy] - 4, src[3 dy + 1] = r[dy] + ps2,
// src[3 dy + 2] = r[dy] (r[dy]: plane 0 = the odd pixels of dealt row 2 i - 1 + dy, plane 1 = the even ones at + ps2).
FC_HOT inline bool alpha2_row_asm(const uint8_t* const r[3], int ps2, const ConvParams& p, uint8_t* out, int pso, int W) {
  if (p.pre != 0 || W <= 64) return false;
  HVX_Vector tab[16];
  for (int c = 0; c < 8; c++) { tab[8 * (c / 4) + c % 4] = Q6_V_vsplat_R(p.bias[c]); tab[8 * (c / 4) + 4 + c % 4] = Q6_V_vsplat_R(p.M[c]); }
  const int NB = W > 192 ? 4 : 2;
  int x0 = 0;
  for (; x0 < W; x0 += 32 * NB) {
    const uint8_t* ptr[6] = {r[0] + 4 * x0, r[0] + ps2 + 4 * x0, r[1] + 4 * x0, r[1] + ps2 + 4 * x0, r[2] + 4 * x0, r[2] + ps2 + 4 * x0};
    uint8_t* o[2] = {out + 4 * x0, out + pso + 4 * x0};
    if (NB == 4) alpha2_blk_nb4(ptr, o, p.w, tab, p.R); else alpha2_blk_nb2(ptr, o, p.w, tab, p.R);
  }
  for (int xb = W / 32 * 32; xb < x0; xb += 32)
    for (int i = 0; i < 2; i++) { HVX_Vector* d = (HVX_Vector*)(out + i * pso + 4 * xb); *d = keep_first(*d, 4 * (W - xb)); }
  return true;
}

// B's beta0 (beta_hvx.h beta0_row<1>; beta_twin.beta0_int is the specification) as the generated block
// beta0_blk, same arithmetic (gen_conv_asm.py build_beta0 says which instructions replace which). Exact on the device
// (FRAME masks and halves equal, a no-fallback build included) but NOT faster: 110 packets against 146, the same 126
// multiplies, and beta0 costs the same 0.31-0.32 ms of the frame either way. Not called by any shipped
// build; kept for a multiply-cutting rework (a local file has the call). Beta0Tab: the splat
// table and the mix weights in [k][c] pairs, built once per band by beta0_asm_prep from BetaParams' fields. The mix
// shift ms goes in two packing steps ma + mb (ma <= 15, mb <= 7; the shipped parameters have ms = 17, sh = 2); ok = 0
// when sh is outside 0..15 or ms outside 0..22: the caller then runs beta0_row as before.
// The vector table may sit in VTCM (vector loads); the mix weights must NOT (the block reads them with scalar loads, and
// a scalar load from VTCM stalls: measured +0.9 ms on the frame with them there): rt points at the caller's 8-byte
// aligned int32_t[72] in cached memory (a stack array of the band).
struct Beta0Tab {
  HVX_Vector t[48];   // [0..7] the mix bias, [8] 8192 halfwords, [12 + 4 k + 2 v] m(v, k), [13 + 4 k + 2 v] C(v, k)
  const int32_t* rt;  // rt[8 k + c] = BetaParams::rt[c][k]
  int32_t sh, ma, mb, ok;
};
static_assert(sizeof(Beta0Tab) + 127 <= BETA0_TAB_BYTES, "BETA0_TAB_BYTES");
inline void beta0_asm_prep(Beta0Tab& T, int32_t* rtk, const int32_t* m, const int32_t* C, int sh, int ms, const int32_t* B,
                           const int32_t (*rt)[9]) {
  for (int c = 0; c < 8; c++) T.t[c] = Q6_V_vsplat_R(B[c]);
  T.t[8] = Q6_Vh_vsplat_R(8192);
  for (int i = 9; i < 12; i++) T.t[i] = Q6_V_vzero();
  for (int k = 0; k < 9; k++)
    for (int v = 0; v < 2; v++) { T.t[12 + 4 * k + 2 * v] = Q6_V_vsplat_R(m[9 * v + k]); T.t[13 + 4 * k + 2 * v] = Q6_V_vsplat_R(C[9 * v + k]); }
  for (int k = 0; k < 9; k++)
    for (int c = 0; c < 8; c++) rtk[8 * k + c] = rt[c][k];
  T.rt = rtk;
  T.sh = sh; T.ma = ms > 15 ? 15 : ms; T.mb = ms - T.ma;
  T.ok = sh >= 0 && sh <= 15 && ms >= 0 && ms <= 22;
}
// Output row y (2 P4 planes at out, out + pso; 128-byte aligned) from the padded planar images cur / n1 / n2 (pass0's
// PadGeom: plane bytes, row bytes rs, margin M pixels). The block reads up to 383 bytes past a row's first tap: inside
// the margin rows below the last row.
FC_HOT inline bool beta0_row_asm(const Beta0Tab& T, const uint8_t* cur, const uint8_t* n1, const uint8_t* n2, int plane, int rs,
                                 int M, int W, int y, uint8_t* out, int pso) {
  if (!T.ok) return false;
  const size_t row = (size_t)(y + M) * rs, crow = (size_t)(y - 1 + M) * rs;
  for (int x0 = 0; x0 < W; x0 += 32) {
    const size_t o = row + (size_t)(x0 + M) * 4;
    beta0_blk(n2 + o, n1 + o, plane, cur + crow + (size_t)(x0 - 1 + M) * 4, rs, T.t, T.rt, T.sh, T.ma, T.mb, out + 4 * x0,
              out + pso + 4 * x0);
  }
  const int xb = (W - 1) / 32 * 32;
  if (W - xb < 32)
    for (int i = 0; i < 2; i++) { HVX_Vector* d = (HVX_Vector*)(out + i * pso + 4 * xb); *d = keep_first(*d, 4 * (W - xb)); }
  return true;
}

// One output row (contract as conv3x3_row_v1): the generated block when there is one for the shape (8 -> 8 and 4 -> 4
// U8, 8 -> 4 and 4 -> 4 high-byte input to U16), else the round-1 kernel. pre must be 0 (every real layer).
template <int GI, int CO, bool U16IN, bool OUT16, int NB>
inline void conv3x3_row(const uint8_t* const rin[3], int psi, uint8_t* out, int pso, int W, const ConvParams& p) {
#ifndef FC_CONV_V1
  if (p.pre == 0 && W > 64) {   // small levels (L3-L6): the round-1 kernel measured faster (per-call table, tail)
    if constexpr (!U16IN && !OUT16 && GI == 2 && CO == 8 && NB == 4) return conv3x3_row_blk<2, 8, false, 4, conv_blk_g2_p2_nb4_u8>(rin, psi, out, pso, W, p);
    if constexpr (!U16IN && !OUT16 && GI == 2 && CO == 8 && NB == 2) return conv3x3_row_blk<2, 8, false, 2, conv_blk_g2_p2_nb2_u8>(rin, psi, out, pso, W, p);
    if constexpr (!U16IN && !OUT16 && GI == 1 && CO == 4 && NB == 4) return conv3x3_row_blk<1, 4, false, 4, conv_blk_g1_p1_nb4_u8>(rin, psi, out, pso, W, p);
    if constexpr (!U16IN && !OUT16 && GI == 1 && CO == 4 && NB == 2) return conv3x3_row_blk<1, 4, false, 2, conv_blk_g1_p1_nb2_u8>(rin, psi, out, pso, W, p);
    if constexpr (U16IN && OUT16 && GI == 2 && CO == 4 && NB == 4) return conv3x3_row_blk<2, 4, true, 4, conv_blk_g2_p1_nb4_u16_hi>(rin, psi, out, pso, W, p);
    if constexpr (U16IN && OUT16 && GI == 2 && CO == 4 && NB == 2) return conv3x3_row_blk<2, 4, true, 2, conv_blk_g2_p1_nb2_u16_hi>(rin, psi, out, pso, W, p);
    if constexpr (U16IN && OUT16 && GI == 1 && CO == 4 && NB == 4) return conv3x3_row_blk<1, 4, true, 4, conv_blk_g1_p1_nb4_u16_hi>(rin, psi, out, pso, W, p);
    if constexpr (U16IN && OUT16 && GI == 1 && CO == 4 && NB == 2) return conv3x3_row_blk<1, 4, true, 2, conv_blk_g1_p1_nb2_u16_hi>(rin, psi, out, pso, W, p);
  }
#endif
#if !defined(FC_CONV_V1) && !defined(FC_ALL_VARIANTS)
  // a shape with generated blocks reaches the round-1 kernel only for W <= 64 (or pre != 0), where
  // the caller picked NB = 2 anyway: the NB = 4 round-1 instances are never needed (NB 2 is correct at any width)
  constexpr bool asm_shape = (!U16IN && !OUT16 && ((GI == 2 && CO == 8) || (GI == 1 && CO == 4))) || (U16IN && OUT16 && CO == 4 && GI <= 2);
  conv3x3_row_v1<GI, CO, U16IN, OUT16, asm_shape ? 2 : NB>(rin, psi, out, pso, W, p);
#else
  conv3x3_row_v1<GI, CO, U16IN, OUT16, NB>(rin, psi, out, pso, W, p);
#endif
}

// ---- layout "P4x3": every plane stored three times, shifted, so that every 3x3 tap is an ALIGNED load
// Plane g of a row occupies three plane strides: copy k (k = 0, 1, 2) at row + (3 g + k) * ps holds, at the aligned
// position of pixel x, pixel x + k - 1 (copy 1 is plain P4). The producer writes each output vector three times (one
// aligned, two unaligned stores); the consumer then needs no valign and loads the weights of 4 output channels with
// two 64-bit loads (the packet limit of 4 instructions was binding: per 128-pixel block of an 8->8 conv the old loop
// issued 576 vrmpy + 156 valign + 102 vector loads + 186 scalar weight loads).
// A 9-channel input (pass0) keeps channels 0..7 as groups 0, 1 and FOLDS channel 8 into group 2, copy 1:
// word x = (c8[x - 1], c8[x], c8[x + 1], 0), so one vrmpy covers the three horizontal taps of c8 (conv1: 21 instead of
// 27 vrmpy per output channel and vector). Copies 0 and 2 of a folded group are unused.

// Kernel-order weights of one layer, prepared once from ConvParams (prepare_conv).
struct alignas(8) ConvPrep {
  int32_t w[4][9][2][4];   // [q][tap][g][j]: 4 signed bytes (input channels 4g .. 4g + 3) for output channel 4q + j
  int32_t wf[4][3][4];     // folded c8: [q][dy][j] = bytes (w(dy, dx 0, c8), w(dy, 1, c8), w(dy, 2, c8), 0)
  int32_t ngroups, fold, reserved[2];
};
inline void prepare_conv(const ConvParams& p, ConvPrep& c) {
  memset(&c, 0, sizeof(c));
  c.fold = p.cin == 9;
  c.ngroups = p.cin >= 8 ? 2 : 1;
  for (int o = 0; o < p.cout; o++)
    for (int t = 0; t < 9; t++)
      for (int g = 0; g < c.ngroups; g++) c.w[o / 4][t][g][o % 4] = p.w[(o * 9 + t) * 4 + g];
  if (c.fold)
    for (int o = 0; o < p.cout; o++)
      for (int dy = 0; dy < 3; dy++) {
        uint32_t v = 0;
        for (int dx = 0; dx < 3; dx++) v |= (uint32_t)(uint8_t)(p.w[(o * 9 + 3 * dy + dx) * 4 + 2] & 0xff) << (8 * dx);
        c.wf[o / 4][dy][o % 4] = (int32_t)v;
      }
}

#ifdef __hexagon__
// Store a P4 vector (pixels xb .. xb + 31 of one plane) as the three shifted copies; plane1 = copy 1 of the plane.
inline void store3(uint8_t* plane1, int ps, int xb, HVX_Vector B) {
  *(HVX_Vector*)(plane1 + 4 * xb) = B;
  *(HVX_UVector*)(plane1 - ps + 4 * (xb + 1)) = B;   // copy 0: pixel x - 1 at x
  *(HVX_UVector*)(plane1 + ps + 4 * (xb - 1)) = B;   // copy 2: pixel x + 1 at x
}

// One output row, input in P4x3. rin[dy]: the input row block (plane 0, copy 0, pixel 0), psi: plane stride;
// out: U8 output row block in P4x3 (OUT16 = false) or U16 planar (plane c at out + c * pso, pixel 0).
template <int NG, bool FOLD, int CO, bool U16IN, bool OUT16, int NB, bool OUT3 = true, bool M16 = false>
FC_HOT inline void conv3x3_row3(const uint8_t* const rin[3], int psi, uint8_t* out, int pso, int W, const ConvParams& p, const ConvPrep& cp) {
  const int R = p.R;
  for (int x0 = 0; x0 < W; x0 += 32 * NB) {
#pragma clang loop unroll(full)
    for (int q = 0; q < CO / 4; q++) {
      HVX_Vector acc[4][NB];
#pragma clang loop unroll(full)
      for (int j = 0; j < 4; j++) {
        const HVX_Vector b = U16IN ? Q6_V_vzero() : Q6_V_vsplat_R(p.bias[4 * q + j]);
#pragma clang loop unroll(full)
        for (int k = 0; k < NB; k++) acc[j][k] = b;
      }
#pragma clang loop unroll(full)
      for (int dy = 0; dy < 3; dy++) {
#pragma clang loop unroll(full)
        for (int g = 0; g < NG; g++)
#pragma clang loop unroll(full)
          for (int dx = 0; dx < 3; dx++) {
            const uint8_t* s = rin[dy] + (3 * g + dx) * psi + 4 * x0;
            HVX_Vector X[NB];
#pragma clang loop unroll(full)
            for (int k = 0; k < NB; k++) X[k] = *(const HVX_Vector*)(s + 128 * k);
            const uint64_t* wp = (const uint64_t*)&cp.w[q][3 * dy + dx][g][0];
            const uint64_t wa = wp[0], wb = wp[1];
            const int32_t w4[4] = {(int32_t)wa, (int32_t)(wa >> 32), (int32_t)wb, (int32_t)(wb >> 32)};
#pragma clang loop unroll(full)
            for (int j = 0; j < 4; j++)
#pragma clang loop unroll(full)
              for (int k = 0; k < NB; k++) acc[j][k] = Q6_Vw_vrmpyacc_VwVubRb(acc[j][k], X[k], w4[j]);
          }
        if (FOLD) {
          const uint8_t* s = rin[dy] + 7 * psi + 4 * x0;   // group 2, copy 1
          HVX_Vector X[NB];
#pragma clang loop unroll(full)
          for (int k = 0; k < NB; k++) X[k] = *(const HVX_Vector*)(s + 128 * k);
          const uint64_t* wp = (const uint64_t*)&cp.wf[q][dy][0];
          const uint64_t wa = wp[0], wb = wp[1];
          const int32_t w4[4] = {(int32_t)wa, (int32_t)(wa >> 32), (int32_t)wb, (int32_t)(wb >> 32)};
#pragma clang loop unroll(full)
          for (int j = 0; j < 4; j++)
#pragma clang loop unroll(full)
            for (int k = 0; k < NB; k++) acc[j][k] = Q6_Vw_vrmpyacc_VwVubRb(acc[j][k], X[k], w4[j]);
        }
      }
      HVX_Vector hi[4][NB];
#pragma clang loop unroll(full)
      for (int j = 0; j < 4; j++) {
        const HVX_Vector m = Q6_V_vsplat_R(p.M[4 * q + j]);
#pragma clang loop unroll(full)
        for (int k = 0; k < NB; k++) {
          HVX_Vector a = acc[j][k];
          if (U16IN) a = Q6_Vw_vadd_VwVw(Q6_Vw_vasl_VwR(a, 8), Q6_V_vsplat_R(p.bias[4 * q + j]));
          if (p.pre) a = Q6_Vw_vasl_VwR(a, p.pre);   // (pre is 0 for every real layer)
          // ConvParams.reserved = 1 (U8 outputs): the 16-bit multiplier, one single-vector vmpye ((a * M) >> 16)
          hi[j][k] = (M16 && !OUT16) ? Q6_Vw_vmpye_VwVuh(a, m) : mul_hi(a, m);   // compile-time: no branch in the loop
        }
      }
      if (!OUT16) {
#pragma clang loop unroll(full)
        for (int k = 0; k < NB; k++) {
          const HVX_Vector X = Q6_Vh_vasr_VwVwR_rnd_sat(hi[2][k], hi[0][k], R);
          const HVX_Vector Y = Q6_Vh_vasr_VwVwR_rnd_sat(hi[3][k], hi[1][k], R);
          const int xb = x0 + 32 * k;
          const HVX_Vector Bv = keep_first(Q6_Vub_vasr_VhVhR_sat(Y, X, 0), 4 * (W - xb));
          if (OUT3) store3(out + (3 * q + 1) * pso, pso, xb, Bv);
          else *(HVX_Vector*)(out + q * pso + 4 * xb) = Bv;   // plain P4 (out = plane 0, pixel 0)
        }
      } else {
        const HVX_Vector flip = Q6_V_vsplat_R(0x80008000);
#pragma clang loop unroll(full)
        for (int j = 0; j < 4; j++)
#pragma clang loop unroll(full)
          for (int k = 0; k < NB; k += 2) {
            HVX_Vector V = Q6_Vh_vasr_VwVwR_rnd_sat(hi[j][k + 1], hi[j][k], R);
            V = Q6_V_vxor_VV(Q6_Vh_vdeal_Vh(V), flip);
            const int xb = x0 + 32 * k;
            *(HVX_Vector*)(out + (4 * q + j) * pso + 2 * xb) = keep_first(V, 2 * (W - xb));
          }
      }
    }
  }
}

// out3: a U8 output in P4x3 (else plain P4, for a consumer that reads single copies)
inline bool conv3x3_row3_any(const uint8_t* const rin[3], int psi, uint8_t* out, int pso, int W, const ConvParams& p, const ConvPrep& cp,
                             bool out3 = true) {
  const bool m16 = p.reserved == 1 && !p.out16;
#define FC_CONV3V(NG, F, C, U, O, NB, O3, M) \
  if (cp.ngroups == NG && (bool)cp.fold == F && p.cout == C && (bool)p.u16in == U && (bool)p.out16 == O && (W > 192) == (NB == 4) && \
      (out3 || O) == O3 && m16 == M) { conv3x3_row3<NG, F, C, U, O, NB, O3, M>(rin, psi, out, pso, W, p, cp); return true; }
#ifdef FC_ALL_VARIANTS   // every P4x3 shape (P4x3 rings, the 16-bit multiplier): 28 kernels
#define FC_CONV3U8(NG, F, C) \
  FC_CONV3V(NG, F, C, false, false, 4, true, false) FC_CONV3V(NG, F, C, false, false, 4, false, false) \
  FC_CONV3V(NG, F, C, false, false, 2, true, false) FC_CONV3V(NG, F, C, false, false, 2, false, false) \
  FC_CONV3V(NG, F, C, false, false, 4, true, true) FC_CONV3V(NG, F, C, false, false, 4, false, true) \
  FC_CONV3V(NG, F, C, false, false, 2, true, true) FC_CONV3V(NG, F, C, false, false, 2, false, true)
  FC_CONV3U8(2, true, 8)
  FC_CONV3U8(2, false, 8)
  FC_CONV3U8(1, false, 4)
  FC_CONV3V(2, false, 4, true, true, 4, true, false) FC_CONV3V(2, false, 4, true, true, 2, true, false)
  FC_CONV3V(1, false, 4, true, true, 4, true, false) FC_CONV3V(1, false, 4, true, true, 2, true, false)
#else   // only what the canonical configuration reaches -- conv1 of a P4x3 source ring (small
        // levels; every level with -DFC_CONV_V1) into plain rings, exact multiplier. Other shapes return false, and
        // chain_band / chain_plan refuse the configurations that would need them (P4x3 rings, M16 blobs).
  FC_CONV3V(2, true, 8, false, false, 4, false, false) FC_CONV3V(2, true, 8, false, false, 2, false, false)
  FC_CONV3V(1, false, 4, false, false, 4, false, false) FC_CONV3V(1, false, 4, false, false, 2, false, false)
  (void)m16;
#endif
#undef FC_CONV3U8
#undef FC_CONV3V
  return false;
}

// A P4 row (copy 1 only; plane g at src + g * pss, pixel 0; zero past W) expanded into P4x3 at dst (plane 0 copy 0,
// pixel 0; plane stride ps): groups 0 .. ng - 1 as three copies, and for a 9-channel row the folded c8 group.
inline void expand3_row(const uint8_t* src, int pss, int ng, bool fold, int W, uint8_t* dst, int ps) {
  for (int g = 0; g < ng; g++)
    for (int x = 0; x < W; x += 32) store3(dst + (3 * g + 1) * ps, ps, x, keep_first(*(const HVX_UVector*)(src + g * pss + 4 * x), 4 * (W - x)));
  if (fold) {
    const uint8_t* c = src + 2 * pss;   // words (c8, x, x, x): only byte 0 is used
    const HVX_Vector lo8 = Q6_V_vsplat_R(0xff);
    HVX_Vector prev = Q6_V_vzero(), cur = Q6_V_vand_VV(keep_first(*(const HVX_UVector*)c, 4 * W), lo8);
    for (int x = 0; x < W; x += 32) {
      const HVX_Vector next = x + 32 < W ? Q6_V_vand_VV(keep_first(*(const HVX_UVector*)(c + 4 * (x + 32)), 4 * (W - x - 32)), lo8) : Q6_V_vzero();
      const HVX_Vector l = Q6_V_vlalign_VVR(cur, prev, 4);     // c8[x - 1]
      const HVX_Vector r = Q6_V_valign_VVR(next, cur, 4);      // c8[x + 1]
      const HVX_Vector f = Q6_V_vor_VV(Q6_V_vor_VV(l, Q6_Vw_vasl_VwR(cur, 8)), Q6_Vw_vasl_VwR(r, 16));
      *(HVX_Vector*)(dst + 7 * ps + 4 * x) = f;
      prev = cur;
      cur = next;
    }
  }
}

// the same row kept plain P4 (planes 0 .. ng - 1 at dst + g * ps) and, for a 9-channel row, the folded c8
// plane at dst + 2 * ps (the generated conv blocks take the taps by valign, so no shifted copies are needed).
FC_HOT inline void expand_p4_row(const uint8_t* src, int pss, int ng, bool fold, int W, uint8_t* dst, int ps) {
  for (int g = 0; g < ng; g++)
    for (int x = 0; x < W; x += 32)
      *(HVX_Vector*)(dst + g * ps + 4 * x) = keep_first(*(const HVX_UVector*)(src + g * pss + 4 * x), 4 * (W - x));
  if (fold) {
    const uint8_t* c = src + 2 * pss;
    const HVX_Vector lo8 = Q6_V_vsplat_R(0xff);
    HVX_Vector prev = Q6_V_vzero(), cur = Q6_V_vand_VV(keep_first(*(const HVX_UVector*)c, 4 * W), lo8);
    for (int x = 0; x < W; x += 32) {
      const HVX_Vector next = x + 32 < W ? Q6_V_vand_VV(keep_first(*(const HVX_UVector*)(c + 4 * (x + 32)), 4 * (W - x - 32)), lo8) : Q6_V_vzero();
      const HVX_Vector l = Q6_V_vlalign_VVR(cur, prev, 4);
      const HVX_Vector r = Q6_V_valign_VVR(next, cur, 4);
      *(HVX_Vector*)(dst + 2 * ps + 4 * x) = Q6_V_vor_VV(Q6_V_vor_VV(l, Q6_Vw_vasl_VwR(cur, 8)), Q6_Vw_vasl_VwR(r, 16));
      prev = cur;
      cur = next;
    }
  }
}

// conv1 of G / Da (9 -> 8, the 9th channel folded) on plain P4 rows from expand_p4_row: rin[dy] = plane 0
// of input row y - 1 + dy (planes 1 and the folded one at + ps, + 2 ps); out: U8 P4 (plane q at out + q * pso).
FC_HOT inline void conv3x3_row_fold(const uint8_t* const rin[3], int ps, uint8_t* out, int pso, int W, const ConvParams& p, const ConvPrep& cp) {
  HVX_Vector tab[16];
#pragma clang loop unroll(full)
  for (int c = 0; c < 8; c++) {
    tab[8 * (c / 4) + c % 4] = Q6_V_vsplat_R(p.bias[c]);
    tab[8 * (c / 4) + 4 + c % 4] = Q6_V_vsplat_R(p.M[c]);
  }
  const int NB = W > 192 ? 4 : 2;
  int x0 = 0;
  for (; x0 < W; x0 += 32 * NB) {
    const uint8_t* ptr[9];
#pragma clang loop unroll(full)
    for (int dy = 0; dy < 3; dy++)
#pragma clang loop unroll(full)
      for (int g = 0; g < 3; g++) ptr[dy * 3 + g] = rin[dy] + g * ps + 4 * x0;
    uint8_t* o[2] = {out + 4 * x0, out + pso + 4 * x0};
    if (NB == 4) conv_blk_g2f_p2_nb4_u8(ptr, o, p.w, &cp.wf[0][0][0], tab, p.R);
    else conv_blk_g2f_p2_nb2_u8(ptr, o, p.w, &cp.wf[0][0][0], tab, p.R);
  }
  for (int xb = W / 32 * 32; xb < x0; xb += 32)
    for (int i = 0; i < 2; i++) {
      HVX_Vector* d = (HVX_Vector*)(out + i * pso + 4 * xb);
      *d = keep_first(*d, 4 * (W - xb));
    }
}
#endif

// Dispatch on the layer's shape. Returns false for an unsupported shape.
inline bool conv3x3_row_any(const uint8_t* const rin[3], int psi, uint8_t* out, int pso, int W, const ConvParams& p) {
  if (p.reserved == 1) return false;   // the 16-bit multiplier form exists only in conv3x3_row3
  const int gi = (p.cin + 3) / 4;
#define FC_CONV(G, C, U, O)                                                           if (gi == G && p.cout == C && (bool)p.u16in == U && (bool)p.out16 == O) {             if (W > 192) conv3x3_row<G, C, U, O, 4>(rin, psi, out, pso, W, p);                 else conv3x3_row<G, C, U, O, 2>(rin, psi, out, pso, W, p);                         return true;                                                                      }
#ifdef FC_ALL_VARIANTS
  FC_CONV(3, 8, false, false)   // (a plain 9-channel input: no chain reaches it; conv1 uses the folded kernels)
#endif
  FC_CONV(2, 8, false, false)
  FC_CONV(1, 4, false, false)
  FC_CONV(2, 4, true, true)
  FC_CONV(1, 4, true, true)
#undef FC_CONV
  return false;
}
#endif

// Scalar conversions between flat NHWC and the row layouts (test harness and op edges; not timed).
inline void nhwc_to_p4_row(const uint8_t* src, int W, int C, uint8_t* dst, int ps) {
  const int G = (C + 3) / 4;
  for (int g = 0; g < G; g++) {
    uint8_t* d = dst + g * ps;
    memset(d - MARGIN, 0, ps);
    for (int x = 0; x < W; x++)
      for (int j = 0; j < 4; j++) {
        const int c = 4 * g + j;
        d[4 * x + j] = c < C ? src[x * C + c] : 0;
      }
  }
}
inline void p4_to_nhwc_row(const uint8_t* src, int ps, int W, int C, uint8_t* dst) {
  for (int x = 0; x < W; x++)
    for (int c = 0; c < C; c++) dst[x * C + c] = src[(c / 4) * ps + 4 * x + (c % 4)];
}
inline void u16p_to_nhwc_row(const uint8_t* src, int ps, int W, int C, uint16_t* dst) {
  for (int x = 0; x < W; x++)
    for (int c = 0; c < C; c++) dst[x * C + c] = ((const uint16_t*)(src + c * ps))[x];
}

}  // namespace fc

// The licence line is at the end, so the line numbers this file's logging passes stay as they were.
// SPDX-License-Identifier: GPL-3.0-or-later
