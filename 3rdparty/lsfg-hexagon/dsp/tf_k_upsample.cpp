// SPDX-License-Identifier: GPL-3.0-or-later
// Example engine kernel -- bilinear x2 upsample of planar U8 planes, half-pixel centres, edges clamped
// (the Resize "half_pixel" mode). Output (2H x 2W) pixel (2j+v, 2i+u) =
//   (wy0*wx0*I[j][i] + ...) / 16 with weights 3 (own row/column) and 1 (the neighbour row/column on the side of the
//   output sample: j-1 / i-1 for even v / u, j+1 / i+1 for odd), neighbours clamped, rounded half up:
//   out = (9*I + 3*Ih + 3*Iv + Id + 8) >> 4.
// numpy twin: tf_drive.py (upsample2x_ref).
#include "tf_engine.h"
#include "tf_kernels.h"

extern "C" void tf_k_upsample2x_rows(const void* params, int y0, int y1, const tf_ctx* ctx) {
  const tf_up2_params& p = *(const tf_up2_params*)params;
  const int W = p.W, H = p.H;
  const HVX_Vector zero = Q6_V_vzero();
  (void)ctx; (void)zero;
  for (int pl = 0; pl < p.planes; pl++) {
    const uint8_t* src = p.src + (size_t)pl * p.src_plane;
    uint8_t* dst = p.dst + (size_t)pl * p.dst_plane;
    for (int y = y0; y < y1; y++) {
      const int j = y >> 1;
      const int jn = (y & 1) ? (j + 1 < H ? j + 1 : H - 1) : (j > 0 ? j - 1 : 0);
      const uint8_t* ra = src + (size_t)j * p.src_stride;    // weight 3
      const uint8_t* rb = src + (size_t)jn * p.src_stride;   // weight 1
      uint8_t* out = dst + (size_t)y * p.dst_stride;
      HVX_Vector aP = Q6_Vb_vsplat_R(ra[0]), bP = Q6_Vb_vsplat_R(rb[0]);
      HVX_Vector a = *(const HVX_Vector*)ra, b = *(const HVX_Vector*)rb;
      for (int x0 = 0; x0 < W; x0 += 128) {
        const bool last = x0 + 128 >= W;
        HVX_Vector aN, bN;
        if (!last) { aN = *(const HVX_Vector*)(ra + x0 + 128); bN = *(const HVX_Vector*)(rb + x0 + 128); }
        else { aN = a; bN = b; }
        const HVX_Vector aL = Q6_V_vlalign_VVR(a, aP, 1), bL = Q6_V_vlalign_VVR(b, bP, 1);
        HVX_Vector aR = Q6_V_valign_VVR(aN, a, 1), bR = Q6_V_valign_VVR(bN, b, 1);
        if (last) {
          const int k = W - 1 - x0;                       // lane of the last valid pixel
          const HVX_VectorPred q = Q6_Q_vsetq_R(k);       // lanes < k keep their right neighbour
          aR = Q6_V_vmux_QVV(q, aR, Q6_Vb_vsplat_R(ra[W - 1]));
          bR = Q6_V_vmux_QVV(q, bR, Q6_Vb_vsplat_R(rb[W - 1]));
        }
        // vertical: 3a + b, in halfwords (even/odd lane split by vmpy; every operand gets the same split)
        HVX_VectorPair V = Q6_Wh_vmpyacc_WhVubRb(Q6_Wh_vmpy_VubRb(a, 0x03030303), b, 0x01010101);
        HVX_VectorPair VL = Q6_Wh_vmpyacc_WhVubRb(Q6_Wh_vmpy_VubRb(aL, 0x03030303), bL, 0x01010101);
        HVX_VectorPair VR = Q6_Wh_vmpyacc_WhVubRb(Q6_Wh_vmpy_VubRb(aR, 0x03030303), bR, 0x01010101);
        // horizontal: even outputs 3V + VL, odd outputs 3V + VR
        const HVX_Vector Elo = Q6_Vh_vmpyiacc_VhVhRb(Q6_V_lo_W(VL), Q6_V_lo_W(V), 0x03030303);
        const HVX_Vector Ehi = Q6_Vh_vmpyiacc_VhVhRb(Q6_V_hi_W(VL), Q6_V_hi_W(V), 0x03030303);
        const HVX_Vector Olo = Q6_Vh_vmpyiacc_VhVhRb(Q6_V_lo_W(VR), Q6_V_lo_W(V), 0x03030303);
        const HVX_Vector Ohi = Q6_Vh_vmpyiacc_VhVhRb(Q6_V_hi_W(VR), Q6_V_hi_W(V), 0x03030303);
        const HVX_Vector e8 = Q6_Vub_vasr_VhVhR_rnd_sat(Ehi, Elo, 4);   // back to pixel order, (x + 8) >> 4
        const HVX_Vector o8 = Q6_Vub_vasr_VhVhR_rnd_sat(Ohi, Olo, 4);
        const HVX_VectorPair eo = Q6_W_vshuff_VVR(o8, e8, -1);         // e0 o0 e1 o1 ...
        *(HVX_Vector*)(out + 2 * x0) = Q6_V_lo_W(eo);
        *(HVX_Vector*)(out + 2 * x0 + 128) = Q6_V_hi_W(eo);
        aP = a; bP = b; a = aN; b = bN;
      }
    }
  }
}
