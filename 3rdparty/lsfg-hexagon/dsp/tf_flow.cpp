// TFE_PIPE_FLOW -- LSFG's gamma and delta passes for one frame pair, levels 6 -> 0, on the engine's worker
// pool, with the row sources (kernels/pass0_hvx.h, delta5_hvx.h) feeding the streaming chains
// (kernels/chain_blob.h, chain_hvx.h). Both are used only through their published APIs (pass0_pad_rows /
// pass0_pad_bytes / pass0_rows, delta5_coarse_rows / delta5_coarse_bytes / delta5_rows, chain_plan / chain_prepare_mask /
// chain_band), so their internal layouts may change under this file.
//
// Per level L (w x h):
//   prep    (one pool dispatch): prev<L> and cur<L> into VTCM (pass0_pad_rows, row bands); the mask of beta<min(L,5)>
//           (chain_prepare_mask: pair image into VTCM, f0 rows, one task); at L <= 1 the coarser gamma motion and delta
//           out1 as delta5's padded coarse copies in VTCM (one task each)
//   chains  (one pool dispatch, row bands, biggest first): G (L >= 3), GDa (L 0-1: G and Da heads on one pass0), G + Da
//           (L 2: Da on its own unwarped pass0), Db (L 0-2: delta5 -> conv6..8 -> delta9)
//   level 0 only: the three outputs, planar U16 -> flat NHWC U16 codes or IEEE halves
// Every level's outputs stay in engine-owned DDR planes (C's layout) as the next finer level's coarse inputs.
// VTCM is acquired at the start of the run and released at its end: a QNN graph in the same process cannot execute
// while this session holds VTCM: the QNN execution never returned).
//
// Deviation from the stock graph: delta5's upsampled coarser out1 (the stock "gres", a GridSample border on
// texel centres) is computed with the Resize of the gamma motion (C's resize2x_rows4 / resize_rows4_odd); at 1920x1080
// the two differ by at most 3 codes (1/256 px) at L0 (85 % equal) and 1 code at L1.
#include "tf_engine.h"
#include "tf_flow.h"
#include "chain_blob.h"
#include "delta5_hvx.h"
#include "pass0_hvx.h"
#include "beta_hvx.h"    // TFE_PIPE_FRAME: alpha (alpha_hvx.h, included by beta_hvx.h) and beta
#include "tf_tstep.h"    // the generated frame's timestamps (TAG_TSTEP, TFR_TS, TFR_GEN_ONLY)
#include "mip_rgba_hvx.h"
#include "gen_hvx.h"
#include "bacteria_hvx_v2.h"
#include "rot_rgba_hvx.h"

namespace {

constexpr int NL = 7, NB = 6, ND = 3;
constexpr int TF_MAX_TASKS = 256;
constexpr int GDST_P0 = PASS0_GATHER_VECTORS, GDST_D5 = DELTA5_GATHER_VECTORS, GDST_MO = 4 + 2 * fc::MOTION_TAB_VECTORS;   // each kernel's own count
constexpr int GDST_SRC = GDST_P0 > GDST_D5 ? GDST_P0 : GDST_D5;   // a band runs one row source (pass0 or delta5): they share the targets
constexpr int GDST_PER_WORKER = GDST_SRC + GDST_MO;
constexpr int VSLACK = 1024;   // bytes between VTCM buffers (vector over-reads and over-writes of the row kernels)

// flow_params.bin records (tf_flow_pack.py)
enum { TAG_PASS0_G = 1, TAG_PASS0_DA = 5, TAG_D5 = 8, TAG_CHAIN = 10 };
enum { CH_G = 0, CH_DA2 = 1, CH_DB = 2 };   // chain kinds of a level: G or GDa, Da2 (L2 only), Db (L <= 2)

enum TaskKind : uint8_t { T_PAD_PREV, T_PAD_CUR, T_MASK, T_COARSE_G, T_COARSE_O1, T_CHAIN, T_OUT };

struct Task { uint8_t kind, level, which, band; int a, b; };   // band: index of a chain band in its chain (frame)

struct Level {
  int w, h, k;                     // size, beta index
  int wm, hm;                      // mask size
  alignas(128) Pass0Params p0g;
  alignas(128) Pass0Params p0da;
  alignas(128) Delta5Params d5;
  fc::ChainPlan* plan[3];          // CH_G, CH_DA2, CH_DB (null when the level has none)
  int ps16;
  uint8_t* outg; uint8_t* outda; uint8_t* outdb;   // planar U16 outputs (+MARGIN): h rows of 4 planes of ps16
  uint8_t* flatg; uint8_t* flatda;  // flat [h][w][4] U16 copies for the next finer level's delta5 (L 1, 2)
  uint8_t* f0;                     // the mask's f0 rows (chain_f0_bytes)
  uint8_t* beta;                   // dense copy of beta<k> with 512 readable bytes past its end
  // VTCM offsets (this level's layout from the run's VTCM base)
  uint32_t v_prev, v_cur, v_ap, v_gm, v_do1, v_end;
  uint8_t* scr[3][TF_POOL_MAX];    // band scratch per chain kind and worker (zeroed at open; one width each)
  const uint8_t* pad_prev; const uint8_t* pad_cur;   // the padded prev / cur images the sources read (VTCM)
  // the sources' resize of the coarser level to this width when it is not 2x (made at open): the column taps, and the
  // 2x +- 1 width's vector table (fc::near2x_table; null otherwise). Before resize_rows ran taps() per pixel
  // here (two 64-bit divisions a pixel and channel, 12 channels a level-0 pixel): 5-7x the frame call at such widths
  fc::Taps* rtx; int32_t* rxw;
};

struct SrcCtx {                    // a row source's per-worker context
  const Level* lv; const Level* coarse;   // coarse: the warping coarser level (null: unwarped)
  const uint8_t* prev; const uint8_t* cur; const uint8_t* gm; const uint8_t* do1;   // VTCM
  uint8_t* scratch;                // per-worker source scratch
  int ps16max, wmax;               // its layout (the engine's widest level)
  const Pass0Band* p0b;            // the band's constants and gather targets of its source: pass0 (G, Da2)
  const Delta5Band* d5b;           // or delta5 (Db)
  // source rows shared between adjacent bands of a chain. This band computes its first
  // rows [pub_y0, pub_y0 + pub_n) straight into the boundary buffer above it and publishes each (flag = y + 1, release);
  // the band above reads them there when it reaches them as its bottom halo (flag checked with acquire), else computes
  // them itself. The source row is a function of y alone, so either way the chain gets the same row.
  uint8_t* pub; volatile int* pub_flag; int pub_y0, pub_n;
  const uint8_t* use; volatile int* use_flag; int use_y0, use_n;
  int rowb;
};

inline const uint8_t* shared_get(const SrcCtx& c, int y) {
  if (!c.use || y < c.use_y0 || y >= c.use_y0 + c.use_n) return nullptr;
  const int k = y - c.use_y0;
  if (__atomic_load_n(&c.use_flag[k], __ATOMIC_ACQUIRE) != y + 1) return nullptr;
  return c.use + (size_t)k * c.rowb + fc::MARGIN;
}
inline uint8_t* shared_dst(const SrcCtx& c, int y, uint8_t* dst) {
  if (!c.pub || y < c.pub_y0 || y >= c.pub_y0 + c.pub_n) return dst;
  return c.pub + (size_t)(y - c.pub_y0) * c.rowb + fc::MARGIN;
}
inline void shared_put(const SrcCtx& c, int y) {
  if (c.pub && y >= c.pub_y0 && y < c.pub_y0 + c.pub_n) __atomic_store_n(&c.pub_flag[y - c.pub_y0], y + 1, __ATOMIC_RELEASE);
}

}  // namespace

struct tf_flow {
  int W, H, threads, out_f16;
  int stop_after;                  // debugging: run only this many phases (L6 prep = 1, L6 chains = 2, L5 prep = 3, ...)
  int debug_bits;                  // debugging: 2 = zero chain sources, 4 = source rows only (no chain), 8 = FARF trace
  Level lv[NL];
  uint8_t* blob;                   // the parameter blob (the chain plans point into it)
  uint8_t* src_scratch[TF_POOL_MAX];
  size_t src_scratch_bytes;
  int ps16max, wmax;               // the source scratch layout (per engine: several engines may be open at once)
  fc::Taps* taps_scr;              // the mask task's column taps (widest level)
  uint32_t vtcm_need;
  // the current run
  const uint8_t* prev_in[NL]; const uint8_t* cur_in[NL]; const uint8_t* beta_in[NB];
  uint8_t* out_img[3];
  uint8_t* vt;                     // the run's VTCM base
  Task tasks[TF_MAX_TASKS]; int ntasks;
  // TFE_PIPE_FRAME: the engine owns the frames' padded feature pyramids (VTCM held from open to close)
  int frame_mode;
  AlphaLevel* al;                  // [NL] alpha's parameters per level (TAG_ALPHA records)
  BetaParams* bp;                  // beta's (TAG_BETA)
  tf_vtcm fv;                      // the VTCM held by the session
  uint32_t l0_slot[3];             // VTCM offsets of level 0's padded images (frames n, n-1, n-2 rotate over them)
  uint32_t hi_slot[2][NL];         // levels 1..6: two pyramids (n, n-1)
  uint32_t v_work;                 // per-worker alpha / beta scratch (overlays the levels' mask / coarse regions)
  uint32_t v_gather;               // the chains' per-worker gather targets
  uint32_t work_bytes;
  int hist, l0_n1, l0_n2, hi_n1;   // frames held before a call (0..2) and where
  uint8_t* mask; int mask_stride;  // beta0 rows (128-aligned rows, stride a multiple of 256)
  uint8_t* pool1; int o1s; uint16_t* s1; int s1s; uint8_t* ptmp;
  uint8_t* bdense[NB];             // beta0..5 dense (the chains' beta inputs)
  const uint8_t* mip[NL]; uint8_t* half[NL][2]; uint8_t* mask_out[NB];
  uint8_t* cur_pad[NL]; const uint8_t* n1_pad0; const uint8_t* n2_pad0;
  // the optional task timeline (TFR_PROF_BASE): set per run when the caller passes the room for it
  int64_t* prof; int prof_cap; volatile int prof_n; int prof_disp; uint64_t prof_t0; tf_task_fn prof_fn;
  // the frame call as ONE dispatch over a dependency graph (dag_loop). Task i completes group
  // dg_grp[i] and may start once every group in dg_dep[i] is complete (grp_done[g] == grp_total[g]).
  int dg_grp[TF_MAX_TASKS], dg_nd[TF_MAX_TASKS], dg_dep[TF_MAX_TASKS][8];
  int grp_total[56];
  volatile int grp_done[56];
  volatile int dg_taken[TF_MAX_TASKS];
  uint64_t dg_s[TF_MAX_TASKS], dg_e[TF_MAX_TASKS];     // each task's start / end ticks (written by the worker that ran it)
  volatile int dag_abort;
  volatile int dag_done;           // tasks finished in this call (the abort guard's progress measure)
  unsigned ncall;                  // frame calls so far (debug: the odd-edge test)
  fc::Taps* taps_w[TF_POOL_MAX];   // the mask task's column taps per worker (masks of several levels run at once)
  // cost-balanced chain bands: per level and chain kind the band edges of the next call (bal_nb bands; 0 = none yet),
  // moved after every generating call toward equal measured band times (rows a multiple of 8, the last edge h)
  int bal_nb[NL][3];
  int bal_e[NL][3][TF_POOL_MAX + 1];
  int vt_scratch;                  // 1: chain bands carve their scratch in the worker's VTCM work area (frame mode)
  // source rows shared between adjacent bands (SrcCtx.pub / use): per level and chain kind, 4 rows per band boundary
  uint8_t* hbuf[NL][3];
  int hrowb[NL][3];
  volatile int hflag[NL][3][4 * (TF_POOL_MAX - 1)];
  int ch_nb[NL][3];                // this call's band count per chain
  // the generated frame's timestamp (frame mode): the file's TAG_TSTEP records, the one in force (-1: the blob's own
  // T = 1/2 values), the blob's MotionParams per level / chain kind / head (to go back to), and whether the last call
  // generated (a TFR_GEN_ONLY call needs the pair it held)
  TsTable* ts;
  int ts_cur;
  const fc::MotionParams* mp_blob[NL][2][2];
  int gen_ready;
  // Tier 2 (mipmaps + generate): contiguous VTCM scratch arena on Page 1 after persistent hi_slot and mask pair images
  uint32_t gen_vtcm_off, gen_vtcm_bytes, flow_vtcm_end;
  uint8_t* mip_buf[NL];
  int mip_buf_ready;
  tf_gen::GenCtx* gen_ctx;
  // BacterIA V2.1 HVX state (lazy-allocated per img_w x img_h)
  tf_bac::BacCtxV2* bac_ctx;
  uint8_t* bac_h[2];
  uint8_t* bac_prev_avg[2];
  int bac_h_idx, bac_avg_idx, bac_w, bac_h_dim;
  int bac_in_dag, bac_w4_valid, bac_was_on;
  // Optional pre-rotation strip staging buffer (L2-hot, lazy-allocated when out_rot != 0)
  uint8_t* rot_strip;
  size_t rot_strip_bytes;
  // 4 MB VTCM support (Snapdragon 8s Gen 3 / SM8635, or capped via TFE_CFG_VTCM_BYTES)
  uint32_t vtcm_cap;               // optional VTCM cap from TFE_CFG_VTCM_BYTES (0 = auto)
  int vtcm_4m;                     // 0: 8 MB layout, 1: 4M-Resident, 2: 4M-Staged (L1..6 vs L0 phase-split)
  int vtcm_co0_ovl;                // 1 (4M-Resident): L0 coarse fields overlay v_ap[1..6] + co1
  uint8_t vtcm_valid;              // bitmask of valid persistent VTCM regions (VTCM_V_*)
  int l0v_n1;                      // 2-slot VTCM L0 rotation index (0 or 1, mirrors hi_n1)
  uint32_t v_bvt, bvt_stride;      // per-worker beta4 VTCM scratch (~2.3 KB/worker)
  uint8_t* work_ddr[TF_POOL_MAX];  // per-worker alpha/beta ring scratch in DDR (4 MB mode)
  uint8_t* l0_ddr[3];              // authoritative 3-slot L0 padded images in DDR (4 MB mode)
  uint8_t* hi_ddr[2][NL];          // authoritative 2-slot L1..6 padded pyramids in DDR (4 MB mode)
  uint8_t* cur_pad_ddr[NL];        // current call's DDR pad targets for alpha_band
  const uint8_t* load_src[4];      // per-call DDR->VTCM reload: [0] L0 prev, [1] L0 cur, [2] L1 prev, [3] L1 cur
  uint8_t* load_dst[4];
  size_t load_bytes[4];
  int load_hi_prev, load_hi_cur;   // hi DDR slot indices (0/1, or -1) to reload for L2..6
  uint8_t* bac_ddr_scr;            // lazy-allocated DDR scratch for split-mode BacterIA V2.1
  size_t bac_ddr_bytes;
  uint8_t* bac_w4_ddr;             // lazy-allocated 128B-aligned DDR w4 mask (survives VTCM reuse across x3/x4)
  size_t bac_w4_ddr_bytes;
  int bac_w4_in_ddr;
};

namespace {



inline int band_edge(int i, int nb, int h) {   // band edges at multiples of 8 rows, the last one h
  if (i >= nb) return h;
  int e = (int)(((long)h * i / nb + 4) & ~7L);
  return e > h ? h : e;
}

// two planar U16 rows (64-pixel blocks readable) -> one interleaved row (x, y per pixel)
inline void interleave2(const uint16_t* p0, const uint16_t* p1, uint16_t* d, int w) {
  for (int x0 = 0; x0 < w; x0 += 64) {
    const HVX_VectorPair s = Q6_W_vshuff_VVR(*(const HVX_Vector*)(p1 + x0), *(const HVX_Vector*)(p0 + x0), -2);
    *(HVX_Vector*)(d + 2 * x0) = Q6_V_lo_W(s);
    *(HVX_Vector*)(d + 2 * x0 + 64) = Q6_V_hi_W(s);
  }
}

// the coarser level's 4 planar channels at its rows of this level's row y, resized to the level (4 planes of ps16o)
#ifndef TF_RESIZE4
#define TF_RESIZE4 1   // C's 4-plane resize2x_rows4 (exact; falls back to 4 x resize2x_row unaligned)
#endif
void resize_rows(const Level& L, const Level& c, const uint8_t* coarse_planes, int y, uint8_t* dst, int ps16o, int32_t* vrow) {
  const int h = L.h, w = L.w;
  const fc::Taps t = fc::taps(y, c.h, h);
  const int crs = 4 * c.ps16;
  const uint16_t* ca[4];
  const uint16_t* cb[4];
  uint16_t* o[4];
  for (int ch = 0; ch < 4; ch++) {
    ca[ch] = (const uint16_t*)(coarse_planes + (size_t)t.i0 * crs + ch * c.ps16);
    cb[ch] = (const uint16_t*)(coarse_planes + (size_t)t.i1 * crs + ch * c.ps16);
    o[ch] = (uint16_t*)(dst + (size_t)ch * ps16o);
  }
  if (w != 2 * c.w) fc::resize_rows4_odd(ca, cb, t.f, c.w, w, L.rxw, L.rtx, vrow, o);   // 2x +- 1: vector, with the level's table
  else if (TF_RESIZE4) fc::resize2x_rows4(ca, cb, t.f, c.w, vrow, o);
  else for (int ch = 0; ch < 4; ch++) fc::resize2x_row(ca[ch], cb[ch], t.f, c.w, vrow, o[ch]);
}

// per-worker source scratch: 4 planar rows (ps16 of the widest level), 4 interleaved rows, vrow
struct SrcBufs { uint8_t* planes; uint16_t* il[4]; int32_t* vrow; };
inline size_t il_bytes(int wmax) { return (((size_t)wmax * 4 + 255) & ~(size_t)127) + 128; }
inline SrcBufs src_bufs(uint8_t* s, int ps16max, int wmax) {
  SrcBufs b;
  b.planes = s + fc::MARGIN;
  uint8_t* p = s + (size_t)4 * ps16max + 256;
  for (int i = 0; i < 4; i++) { b.il[i] = (uint16_t*)p; p += il_bytes(wmax); }
  b.vrow = (int32_t*)(p + 256);
  return b;
}
size_t src_bytes(int ps16max, int wmax, int iwmax) {
  // vrow: resize2x_row's (iwmax + 256) words, or resize2x_rows4's 4 x roundup(iwmax, 64) (+ 64 before index 0)
  const size_t v1 = (size_t)(iwmax + 256) * 4, v4 = (size_t)4 * (((iwmax + 63) & ~63) + 64) * 4;
  return (size_t)4 * ps16max + 256 + 4 * il_bytes(wmax) + 256 + (v1 > v4 ? v1 : v4) + 1024;
}

void coarse_rows(SrcBufs& b, const Level& L, const Level& C, const uint8_t* planes, uint16_t* xy, uint16_t* zw, int y) {
  resize_rows(L, C, planes + fc::MARGIN, y, b.planes, L.ps16, b.vrow);
  const uint16_t* p = (const uint16_t*)b.planes;
  const int s = L.ps16 / 2;
  interleave2(p, p + s, xy, L.w);
  interleave2(p + 2 * s, p + 3 * s, zw, L.w);
}

// RowSource: gamma's (or Da2's) pass0 row y into dst (P4, 3 planes of stride ps)
const uint8_t* src_pass0(void* vctx, int y, uint8_t* dst, int ps) {
  SrcCtx& c = *(SrcCtx*)vctx;
  if (const uint8_t* r = shared_get(c, y)) return r;   // published by the band below
  dst = shared_dst(c, y, dst);
  const Level& L = *c.lv;
  const uint16_t *mxy = nullptr, *mzw = nullptr;
  if (c.coarse) {
    SrcBufs b = src_bufs(c.scratch, c.ps16max, c.wmax);
    coarse_rows(b, L, *c.coarse, c.coarse->outg, b.il[0], b.il[1], y);
    mxy = b.il[0]; mzw = b.il[1];
  }
  pass0_row(*c.p0b, mxy, mzw, y, dst, ps);
  shared_put(c, y);
  return dst;
}

// RowSource: delta5 row y into dst (1 plane, 4 channels per word)
const uint8_t* src_delta5(void* vctx, int y, uint8_t* dst, int ps) {
  (void)ps;
  SrcCtx& c = *(SrcCtx*)vctx;
  if (const uint8_t* r = shared_get(c, y)) return r;   // published by the band below
  dst = shared_dst(c, y, dst);
  const Level& L = *c.lv;
  const uint16_t* up[4] = {nullptr, nullptr, nullptr, nullptr};
  if (c.coarse) {
    SrcBufs b = src_bufs(c.scratch, c.ps16max, c.wmax);
    coarse_rows(b, L, *c.coarse, c.coarse->outg, b.il[0], b.il[1], y);
    coarse_rows(b, L, *c.coarse, c.coarse->outda, b.il[2], b.il[3], y);
    for (int i = 0; i < 4; i++) up[i] = b.il[i];
  }
  delta5_row(*c.d5b, up, y, dst);
  shared_put(c, y);
  return dst;
}

const uint8_t* zero_src(void*, int, uint8_t* dst, int ps) {   // debugging: a zero source row
  memset(dst, 0, (size_t)3 * ps - fc::MARGIN);
  return dst;
}

// planar 4-channel U16 rows -> flat [h][w][4] U16 (DDR)
void flatten_rows(const Level& c, const uint8_t* planes, uint16_t* dst, int r0, int r1) {
  const int w = c.w, s = c.ps16 / 2;
  for (int y = r0; y < r1; y++) {
    const uint16_t* p = (const uint16_t*)(planes + (size_t)y * 4 * c.ps16);
    uint16_t* d = dst + (size_t)y * w * 4;
    int x0 = 0;
    for (; x0 + 64 <= w; x0 += 64) {
      const HVX_VectorPair a = Q6_W_vshuff_VVR(*(const HVX_Vector*)(p + s + x0), *(const HVX_Vector*)(p + x0), -2);
      const HVX_VectorPair b = Q6_W_vshuff_VVR(*(const HVX_Vector*)(p + 3 * s + x0), *(const HVX_Vector*)(p + 2 * s + x0), -2);
      const HVX_VectorPair lo = Q6_W_vshuff_VVR(Q6_V_lo_W(b), Q6_V_lo_W(a), -4);
      const HVX_VectorPair hi = Q6_W_vshuff_VVR(Q6_V_hi_W(b), Q6_V_hi_W(a), -4);
      HVX_UVector* o = (HVX_UVector*)(d + (size_t)x0 * 4);
      o[0] = Q6_V_lo_W(lo); o[1] = Q6_V_hi_W(lo); o[2] = Q6_V_lo_W(hi); o[3] = Q6_V_hi_W(hi);
    }
    for (; x0 < w; x0++)
      for (int ch = 0; ch < 4; ch++) d[(size_t)x0 * 4 + ch] = p[ch * s + x0];
  }
}

// U16 code -> IEEE half of (code - 32768) * 2^-sh, round to nearest even, 64 lanes
inline HVX_Vector code_to_half(HVX_Vector code, int sh) {
  const HVX_Vector flip = Q6_Vh_vsplat_R((int16_t)0x8000), zero = Q6_V_vzero(), one = Q6_Vh_vsplat_R(1);
  const HVX_Vector d = Q6_V_vxor_VV(code, flip);                                     // signed value
  const HVX_VectorPred neg = Q6_Q_vcmp_gt_VhVh(zero, d);
  const HVX_Vector a = Q6_V_vmux_QVV(neg, Q6_Vh_vsub_VhVh(zero, d), d);             // |d| (32768 as 0x8000 unsigned)
  const HVX_Vector p = Q6_Vh_vsub_VhVh(Q6_Vh_vsplat_R(15), Q6_Vuh_vcl0_Vuh(a));     // top bit (-1 for 0)
  const HVX_Vector k = Q6_Vh_vsub_VhVh(p, Q6_Vh_vsplat_R(10));                       // > 0: shift right, else left
  const HVX_VectorPred right = Q6_Q_vcmp_gt_VhVh(k, zero);
  const HVX_Vector kr = Q6_V_vmux_QVV(right, k, zero);
  const HVX_Vector kl = Q6_V_vmux_QVV(right, zero, Q6_Vh_vsub_VhVh(zero, k));
  // round to nearest even: (a + half - 1 + ((a >> kr) & 1)) >> kr, half = 2^(kr - 1)
  const HVX_Vector half = Q6_Vh_vlsr_VhVh(Q6_Vh_vasl_VhVh(one, kr), one);
  const HVX_Vector odd = Q6_V_vand_VV(Q6_Vh_vlsr_VhVh(a, kr), one);
  const HVX_Vector bias = Q6_V_vmux_QVV(right, Q6_Vh_vadd_VhVh(Q6_Vh_vsub_VhVh(half, one), odd), zero);
  const HVX_Vector m = Q6_Vh_vasl_VhVh(Q6_Vh_vlsr_VhVh(Q6_Vh_vadd_VhVh(a, bias), kr), kl);   // 11 bits (2^11 on carry)
  // ((p + 15 - sh - 1) << 10) + m: m's implicit bit completes the exponent, a carry to 2^11 bumps it
  const HVX_Vector e = Q6_Vh_vasl_VhR(Q6_Vh_vadd_VhVh(p, Q6_Vh_vsplat_R((int16_t)(14 - sh))), 10);
  HVX_Vector hv = Q6_Vh_vadd_VhVh(e, m);
  hv = Q6_V_vmux_QVV(Q6_Q_vcmp_eq_VhVh(a, zero), zero, hv);
  return Q6_V_vor_VV(hv, Q6_V_vand_VV(d, flip));
}

void out_rows(const Level& L, const uint8_t* planes, uint16_t* dst, int r0, int r1, int f16, int sh) {
  const int w = L.w, s = L.ps16 / 2;
  alignas(128) uint16_t tmp[4][64];
  for (int y = r0; y < r1; y++) {
    const uint16_t* p = (const uint16_t*)(planes + (size_t)y * 4 * L.ps16);
    uint16_t* d = dst + (size_t)y * w * 4;
    for (int x0 = 0; x0 < w; x0 += 64) {
      HVX_Vector v[4];
      for (int ch = 0; ch < 4; ch++) {
        v[ch] = *(const HVX_Vector*)(p + ch * s + x0);
        if (f16) v[ch] = code_to_half(v[ch], sh);
      }
      const HVX_VectorPair a = Q6_W_vshuff_VVR(v[1], v[0], -2);
      const HVX_VectorPair b = Q6_W_vshuff_VVR(v[3], v[2], -2);
      const HVX_VectorPair lo = Q6_W_vshuff_VVR(Q6_V_lo_W(b), Q6_V_lo_W(a), -4);
      const HVX_VectorPair hi = Q6_W_vshuff_VVR(Q6_V_hi_W(b), Q6_V_hi_W(a), -4);
      if (x0 + 64 <= w) {
        HVX_UVector* o = (HVX_UVector*)(d + (size_t)x0 * 4);
        o[0] = Q6_V_lo_W(lo); o[1] = Q6_V_hi_W(lo); o[2] = Q6_V_lo_W(hi); o[3] = Q6_V_hi_W(hi);
      } else {                                         // tail: only w - x0 pixels may be written
        HVX_Vector* t = (HVX_Vector*)tmp;
        t[0] = Q6_V_lo_W(lo); t[1] = Q6_V_hi_W(lo); t[2] = Q6_V_lo_W(hi); t[3] = Q6_V_hi_W(hi);
        memcpy(d + (size_t)x0 * 4, tmp, (size_t)(w - x0) * 8);
      }
    }
  }
}

// level 0's heads write flat U16 rows directly (fc::Head::flat) unless half floats are wanted or debug bit 64 (old: planar + output pass)
inline bool flat_out0(const tf_flow* f) { return f->out_img[0] && !f->out_f16 && !(f->debug_bits & (16 | 64)); }

void run_chain(tf_flow* f, const Task& t, int worker) {
  const int Lx = t.level, kind = t.which;
  Level& L = f->lv[Lx];
  const Level* C = Lx + 1 < NL ? &f->lv[Lx + 1] : nullptr;
  const fc::ChainPlan& pl = *L.plan[kind];
  HVX_Vector* g = (HVX_Vector*)(f->vt + (f->frame_mode ? f->v_gather + (size_t)f->threads * GDST_PER_WORKER * 128 : f->vtcm_need)
                                - (size_t)(worker + 1) * GDST_PER_WORKER * 128);   // FRAME: next to level 0's pyramids
  SrcCtx sc;
  sc.lv = &L;
  // the warping coarse level: gamma's pass0 at every level but the coarsest (not Da2's); delta5 below L2 only
  sc.coarse = kind == CH_DB ? (Lx < ND - 1 ? C : nullptr) : kind == CH_DA2 ? nullptr : C;
  sc.prev = L.pad_prev; sc.cur = L.pad_cur;   // FLOW: this run's pad copies; FRAME: the engine's pyramids
  sc.gm = f->vt + L.v_gm; sc.do1 = f->vt + L.v_do1;
  sc.scratch = f->src_scratch[worker];
  sc.ps16max = f->ps16max; sc.wmax = f->wmax;
  Pass0Band p0b;
  Delta5Band d5b;
  sc.p0b = &p0b; sc.d5b = &d5b;
  if (kind != CH_DB) {   // (Da2 has its own pass0, unwarped)
    pass0_band(p0b, kind == CH_DA2 ? L.p0da : L.p0g, sc.prev, sc.cur, g);
    if (f->debug_bits & 65536) p0b.spread = !p0b.spread;   // debug 65536 / 1024: the other way of issuing pass0's / delta5's gathers
  } else {
    delta5_band(d5b, L.d5, sc.prev, sc.cur, sc.coarse ? sc.gm : nullptr, sc.coarse ? sc.do1 : nullptr, g);
    if (f->debug_bits & 1024) d5b.spread = !d5b.spread;
  }
  sc.pub = nullptr; sc.use = nullptr; sc.pub_flag = sc.use_flag = nullptr; sc.pub_y0 = sc.use_y0 = sc.pub_n = sc.use_n = 0;
  sc.rowb = f->hrowb[Lx][kind];
  if (f->frame_mode && f->hbuf[Lx][kind] && !(f->debug_bits & 524288)) {   // debug 524288: no shared rows
    const int nb = f->ch_nb[Lx][kind], i = t.band;
    uint8_t* hb = f->hbuf[Lx][kind];
    volatile int* hf = f->hflag[Lx][kind];
    if (i > 0 && i < nb) {        // publish this band's first rows into the boundary above it (i - 1)
      sc.pub = hb + (size_t)(i - 1) * 4 * sc.rowb; sc.pub_flag = hf + 4 * (i - 1);
      sc.pub_y0 = t.a; sc.pub_n = t.b - t.a < 4 ? t.b - t.a : 4;
    }
    if (i + 1 < nb && t.b < L.h) {   // take the band below's first rows (this band's bottom halo) from boundary i
      sc.use = hb + (size_t)i * 4 * sc.rowb; sc.use_flag = hf + 4 * i;
      sc.use_y0 = t.b; sc.use_n = L.h - t.b < 4 ? L.h - t.b : 4;
    }
  }
  fc::ChainLevel cl = pl.L;   // the plan's level (mask pointers set by the prep task), per band
  cl.src = kind == CH_DB ? src_delta5 : src_pass0;
  cl.src_ctx = &sc;
  if (pl.hd.iw) {   // the skip input: the coarser level's gamma motion (G, Da) or out2 (Db)
    const uint8_t* cp = kind == CH_DB ? C->outdb : C->outg;
    cl.coarse = cp + fc::MARGIN; cl.crs = 4 * C->ps16; cl.cps = C->ps16;
  }
  uint8_t* outs[2] = {kind == CH_G ? L.outg : kind == CH_DA2 ? L.outda : L.outdb, L.outda};
  for (int i = 0; i < cl.nheads; i++) { cl.head[i].out = outs[i] + fc::MARGIN; cl.head[i].ors = 4 * L.ps16; cl.head[i].ops = L.ps16; }
  if (flat_out0(f) && Lx == 0) {   // level 0 writes the flat U16 outputs itself (no separate output pass)
    const int o0 = kind == CH_DB ? 2 : 0;
    for (int i = 0; i < cl.nheads; i++) { cl.head[i].flat = f->out_img[o0 + i]; cl.head[i].frs = L.w * 8; }
  }
  if (kind == CH_DA2) {   // the level's mask, prepared on G's plan
    const fc::ChainPlan& pg = *L.plan[CH_G];
    cl.Ap = pg.L.Ap; cl.f0 = pg.L.f0; cl.f0rs = pg.L.f0rs;
  }
  fc::BandScratch bs;
  uint8_t* scr = L.scr[kind][worker];
  // the G / Da rings in this worker's VTCM work area (zeroed per band). Measured
  // slower than the DDR rings in the same binary (see frame_open); Db never (Db0 ~8 % slower with them)
  if (f->frame_mode && f->vt_scratch && kind != CH_DB) {
    scr = f->vt + f->v_work + (size_t)worker * f->work_bytes;
    const size_t n = (fc::chain_scratch_bytes(L.w, pl.hd.iw) + 127) & ~(size_t)127;
    const HVX_Vector z = Q6_V_vzero();
    for (size_t i = 0; i < n; i += 128) *(HVX_Vector*)(scr + i) = z;
  }
  fc::band_scratch(scr, L.w, pl.hd.iw, bs, g + GDST_SRC);
  bs.mtab = f->debug_bits & 128 ? nullptr : g + GDST_SRC + 4;   // the motion pass's tables in VTCM; debug 128: the compiled row instead of the generated block
  if (f->debug_bits & 4) {          // debugging: only the source rows, no chain
    for (int y = t.a; y < t.b; y++) cl.src(cl.src_ctx, y, bs.stage + fc::MARGIN, fc::plane_stride_u8(L.w));
    return;
  }
  if (f->debug_bits & 2) cl.src = zero_src;
  if (f->debug_bits & 8)
    FARF(ALWAYS, "tf_flow: chain L%d kind %d rows %d-%d worker %d heads %d coarse %p", Lx, kind, t.a, t.b, worker, cl.nheads, cl.coarse);
  fc::chain_band(cl, t.a, t.b, bs);
  if (f->debug_bits & 8) FARF(ALWAYS, "tf_flow: chain L%d kind %d rows %d-%d done", Lx, kind, t.a, t.b);
  if (Lx == 0 && f->out_img[0] && (f->debug_bits & 16)) {   // debug 16: this band's output rows right away (measured +0.09 ms)
    if (kind == CH_G) {
      out_rows(L, L.outg + fc::MARGIN, (uint16_t*)f->out_img[0], t.a, t.b, f->out_f16, 8);
      out_rows(L, L.outda + fc::MARGIN, (uint16_t*)f->out_img[1], t.a, t.b, f->out_f16, 8);
    } else if (kind == CH_DB) {
      out_rows(L, L.outdb + fc::MARGIN, (uint16_t*)f->out_img[2], t.a, t.b, f->out_f16, 10);
    }
  }
}

void flow_task(void* arg, int ti, int worker) {
  tf_flow* f = (tf_flow*)arg;
  const Task& t = f->tasks[ti];
  Level& L = f->lv[t.level];
  switch (t.kind) {
    case T_PAD_PREV: pass0_pad_rows(f->vt + L.v_prev, f->prev_in[t.level], L.w, L.h, t.a, t.b); break;
    case T_PAD_CUR: pass0_pad_rows(f->vt + L.v_cur, f->cur_in[t.level], L.w, L.h, t.a, t.b); break;
    case T_MASK:
      memcpy(L.beta, f->beta_in[L.k], (size_t)L.wm * L.hm);
      fc::chain_prepare_mask(*L.plan[CH_G], L.beta, (uint16_t*)(f->vt + L.v_ap), L.f0, 0, L.h, f->taps_w[worker]);
      break;
    case T_COARSE_G: case T_COARSE_O1: {   // the coarser level's gamma motion / out1 for delta5
      const Level& C = f->lv[t.level + 1];
      uint8_t* flat = t.kind == T_COARSE_G ? C.flatg : C.flatda;
      flatten_rows(C, (t.kind == T_COARSE_G ? C.outg : C.outda) + fc::MARGIN, (uint16_t*)flat, 0, C.h);
      delta5_coarse_copy(f->vt + (t.kind == T_COARSE_G ? L.v_gm : L.v_do1), (const uint16_t*)flat, C.w, C.h);
      break;
    }
    case T_CHAIN: run_chain(f, t, worker); break;
    case T_OUT: {
      const uint8_t* src = t.which == 0 ? L.outg : t.which == 1 ? L.outda : L.outdb;
      out_rows(L, src + fc::MARGIN, (uint16_t*)f->out_img[t.which], t.a, t.b, f->out_f16, t.which == 2 ? 10 : 8);
      break;
    }
    default: break;
  }
}

// the task timeline: one record per task (and one per dispatch, from the calling thread)
inline void prof_put(tf_flow* f, uint32_t id, uint64_t a, uint64_t b) {
  const int i = __atomic_fetch_add(&f->prof_n, 1, __ATOMIC_RELAXED);
  if (i >= f->prof_cap) return;
  int64_t* r = f->prof + 1 + 3 * i;
  r[0] = id; r[1] = (int64_t)(a - f->prof_t0); r[2] = (int64_t)(b - f->prof_t0);
}
void prof_task(void* arg, int ti, int worker) {
  tf_flow* f = (tf_flow*)arg;
  const Task t = f->tasks[ti];
  const uint64_t a = tf_ticks();
  f->prof_fn(arg, ti, worker);
  prof_put(f, (uint32_t)f->prof_disp << 24 | (uint32_t)t.kind << 16 | (uint32_t)t.level << 8 | (uint32_t)(t.which & 15) << 4 | (uint32_t)(worker & 15),
           a, tf_ticks());
}
inline int run_pool(tf_flow* f, tf_engine* e, tf_task_fn fn) {
  if (!f->prof) return tf_pool_run(&e->pool, fn, f, f->ntasks);
  f->prof_fn = fn;
  const uint64_t a = tf_ticks();
  const int rc = tf_pool_run(&e->pool, prof_task, f, f->ntasks);
  prof_put(f, (uint32_t)f->prof_disp << 24 | 255u << 16 | 15u, a, tf_ticks());
  f->prof_disp++;
  return rc;
}
inline void prof_begin(tf_flow* f, int64_t* st, int nst) {
  f->prof = nullptr;
  if (nst <= TFR_PROF_BASE + 1) return;
  f->prof = st + TFR_PROF_BASE;
  f->prof_cap = (nst - TFR_PROF_BASE - 1) / 3;
  f->prof_n = 0; f->prof_disp = 0; f->prof_t0 = tf_ticks();
}
inline void prof_end(tf_flow* f) {
  if (!f->prof) return;
  f->prof[0] = f->prof_n < f->prof_cap ? f->prof_n : f->prof_cap;
  f->prof = nullptr;
}

inline void add_task(tf_flow* f, uint8_t kind, int level, int a, int b, uint8_t which = 0) {
  if (f->ntasks >= (int)(sizeof(f->tasks) / sizeof(f->tasks[0]))) return;
  Task& t = f->tasks[f->ntasks++];
  t.kind = kind; t.level = (uint8_t)level; t.which = which; t.band = 0; t.a = a; t.b = b;
}

// ---------------------------------------------------------------- blob parsing
struct Reader { const uint8_t* p; const uint8_t* e; };
inline bool rd_u32(Reader& r, uint32_t& v) { if (r.e - r.p < 4) return false; memcpy(&v, r.p, 4); r.p += 4; return true; }

int parse_blob(tf_flow* f, const uint8_t* blob, int n) {
  Reader r{blob, blob + n};
  if (n < 24 || memcmp(blob, "TFP2", 4)) return TF_ERR_ARGS;
  r.p += 4;
  uint32_t ver, W, H, nl, nrec;
  if (!rd_u32(r, ver) || !rd_u32(r, W) || !rd_u32(r, H) || !rd_u32(r, nl) || !rd_u32(r, nrec)) return TF_ERR_ARGS;
  if (ver != 2 || nl != NL || (int)W != f->W || (int)H != f->H) return TF_ERR_ARGS;
  for (int L = 0; L < NL; L++) {
    uint32_t w, h;
    if (!rd_u32(r, w) || !rd_u32(r, h) || w < 1 || h < 1 || w > 2048 || h > 2048) return TF_ERR_ARGS;
    f->lv[L].w = (int)w; f->lv[L].h = (int)h;
  }
  int bw[NB], bh[NB];
  for (int k = 0; k < NB; k++) {
    uint32_t w, h;
    if (!rd_u32(r, w) || !rd_u32(r, h) || w < 1 || h < 1 || w > 2048 || h > 2048) return TF_ERR_ARGS;
    bw[k] = (int)w; bh[k] = (int)h;
  }
  unsigned seen[NL] = {0};
  for (int L = 0; L < NL; L++) {   // the warp coefficients of T = 1/2 (not in the records; a timestamp's replace them per call)
    Level& lv = f->lv[L];
    lv.p0g.ka = lv.p0g.kb = lv.p0da.ka = lv.p0da.kb = 16384;
    for (int v = 0; v < 4; v++) lv.d5.ks[v] = 16384;
  }
  for (uint32_t i = 0; i < nrec; i++) {
    uint32_t tag, L, bytes, pad;
    if (!rd_u32(r, tag) || !rd_u32(r, L) || !rd_u32(r, bytes) || !rd_u32(r, pad) || L >= NL || (uint32_t)(r.e - r.p) < bytes) return TF_ERR_ARGS;
    Level& lv = f->lv[L];
    const uint8_t* p = r.p;
    switch (tag) {   // (Pass0Params / Delta5Params end in the per-call warp coefficients, which the records do not carry)
      case TAG_PASS0_G: if (bytes != PASS0_PARAMS_FILE_BYTES) return TF_ERR_ARGS; memcpy(&lv.p0g, p, bytes); seen[L] |= 1; break;
      case TAG_PASS0_DA: if (bytes != PASS0_PARAMS_FILE_BYTES) return TF_ERR_ARGS; memcpy(&lv.p0da, p, bytes); seen[L] |= 2; break;
      case TAG_D5: if (bytes != DELTA5_PARAMS_FILE_BYTES) return TF_ERR_ARGS; memcpy(&lv.d5, p, bytes); seen[L] |= 4; break;
      case TAG_CHAIN: {   // u32 chain kind, u32 0, then the chain blob (chain_blob.h); the plan points into f->blob
        if (bytes < 8 + sizeof(fc::BlobHeader)) return TF_ERR_ARGS;
        uint32_t kind;
        memcpy(&kind, p, 4);
        if (kind > CH_DB || lv.plan[kind]) return TF_ERR_ARGS;
        if (((uintptr_t)(p + 8) & 7) != 0) return TF_ERR_ARGS;   // 8-byte aligned (16-byte record headers, 8-padded)
        fc::ChainPlan* pl = (fc::ChainPlan*)tf_alloc(sizeof(fc::ChainPlan));
        if (!pl) return TF_ERR_NOMEM;
        lv.plan[kind] = pl;
        if (!fc::chain_plan(p + 8, bytes - 8, *pl)) return TF_ERR_ARGS;
        // chain_band silently computes nothing when the plan needs more ring copies than the band
        // scratch was carved for; every band here is carved with chain_scratch_bytes / band_scratch's default (3 copies):
        // refuse a parameter file that would need more, rather than return stale outputs
        if (fc::chain_plan_copies(*pl) > 3) return TF_ERR_ARGS;
        if (pl->hd.w != lv.w || pl->hd.h != lv.h) return TF_ERR_ARGS;
        seen[L] |= 8u << kind;
        break;
      }
      default:
        if (tag < 32) return TF_ERR_ARGS;   // tags >= 32: other pipelines' records, skipped here
        break;
    }
    r.p += (bytes + 7) & ~7u;
  }
  for (int L = 0; L < NL; L++) {
    unsigned want = 1 | 8;
    if (L < ND) want |= 4 | (8u << CH_DB);
    if (L == ND - 1) want |= 2 | (8u << CH_DA2);
    if ((seen[L] & want) != want) return TF_ERR_ARGS;
    Level& lv = f->lv[L];
    lv.k = L < NB ? L : NB - 1;
    lv.wm = bw[lv.k]; lv.hm = bh[lv.k];
    const fc::ChainPlan& pg = *lv.plan[CH_G];
    if (pg.hd.kind != 0 || pg.hd.wm != lv.wm || pg.hd.hm != lv.hm || pg.hd.nheads != (L < ND - 1 ? 2 : 1)) return TF_ERR_ARGS;
    if (lv.p0g.W != lv.w || lv.p0g.H != lv.h) return TF_ERR_ARGS;
    if (pg.hd.iw && (L + 1 >= NL || pg.hd.iw != f->lv[L + 1].w || pg.hd.ih != f->lv[L + 1].h)) return TF_ERR_ARGS;
    if (L < ND) {
      const fc::ChainPlan& pb = *lv.plan[CH_DB];
      if (pb.hd.kind != 1 || lv.d5.W != lv.w || lv.d5.H != lv.h) return TF_ERR_ARGS;
      if (L < ND - 1 && (lv.d5.wc != f->lv[L + 1].w || lv.d5.hc != f->lv[L + 1].h)) return TF_ERR_ARGS;
    }
    if (L == ND - 1) {
      const fc::ChainPlan& pd = *lv.plan[CH_DA2];
      if (pd.hd.kind != 0 || pd.hd.iw != 0 || pd.hd.wm != lv.wm || pd.hd.hm != lv.hm || lv.p0da.W != lv.w) return TF_ERR_ARGS;
    }
  }
  return 0;
}

// ---------------------------------------------------------------- TFE_PIPE_FRAME: alpha + beta + gamma/delta
// One call per game frame n: alpha at every level (mip<l> in by pointer; the padded planar pyramid written straight into
// the engine's VTCM, the service halves optionally out), beta (frames n, n-1, n-2 at level 0), its pools into the masks
// the chains read, then gamma / delta (n-1, n) on the engine's own pyramids -- no pad copies, no beta or feature input.
// VTCM (8 MB, two 4 MB pages, held from open to close): page 0 = level 0's three padded images (n, n-1, n-2 rotate);
// page 1 = every level's mask pair image and delta5 coarse fields (the chains' prep), OVERLAID by the per-worker alpha /
// beta scratch (used before the chains in the same call), then levels 1..6's two pyramids, then the gather targets.
enum { TAG_ALPHA = 32, TAG_BETA = 33 };   // frame_params records (tf_flow_pack.py --frame)
enum { FT_ALPHA = 32, FT_BETA, FT_POOL1, FT_POOLREST, FT_COARSE, FT_BAC_POOL, FT_BAC_CNN, FT_LOAD_PAD };   // FT_COARSE: which 0 gamma motion / 1 out1, padded rows
enum { VTCM_V_L0 = 1, VTCM_V_HI = 2, VTCM_V_AP0 = 4, VTCM_V_APHI = 8 };

inline void vcopy(uint8_t* d, const uint8_t* s, int n) {   // any alignment
  int i = 0;
  for (; i + 128 <= n; i += 128) *(HVX_UVector*)(d + i) = *(const HVX_UVector*)(s + i);
  if (i < n) memcpy(d + i, s + i, (size_t)(n - i));
}

inline void vcopy_128_l2(uint8_t* __restrict d, const uint8_t* __restrict s, size_t n) {   // 128B-aligned DDR -> VTCM copy
  size_t i = 0;
  for (; i + 4096 <= n; i += 4096) {
    if (i + 8192 <= n) tf_l2fetch(s + i + 4096, 4096, 4096, 1);
    for (size_t k = 0; k < 4096; k += 512) {
      const HVX_Vector x0 = *(const HVX_Vector*)(s + i + k + 0);
      const HVX_Vector x1 = *(const HVX_Vector*)(s + i + k + 128);
      const HVX_Vector x2 = *(const HVX_Vector*)(s + i + k + 256);
      const HVX_Vector x3 = *(const HVX_Vector*)(s + i + k + 384);
      *(HVX_Vector*)(d + i + k + 0) = x0;
      *(HVX_Vector*)(d + i + k + 128) = x1;
      *(HVX_Vector*)(d + i + k + 256) = x2;
      *(HVX_Vector*)(d + i + k + 384) = x3;
    }
  }
  for (; i + 128 <= n; i += 128) *(HVX_Vector*)(d + i) = *(const HVX_Vector*)(s + i);
  if (i < n) memcpy(d + i, s + i, n - i);
}

int frame_open(tf_flow* f) {
  f->frame_mode = 1;
  f->al = (AlphaLevel*)tf_alloc(sizeof(AlphaLevel) * NL);
  f->bp = (BetaParams*)tf_alloc(sizeof(BetaParams));
  if (!f->al || !f->bp) return TF_ERR_NOMEM;
  // the alpha / beta records (parse_blob skipped them: tags >= 32), and the timestamps' (TAG_TSTEP, tf_tstep.h)
  uint32_t nrec;
  memcpy(&nrec, f->blob + 20, 4);
  const uint8_t* p = f->blob + 24 + 8 * (NL + NB);
  unsigned seen = 0;
  TsShape shape;
  memset(&shape, 0, sizeof shape);
  for (int L = 0; L < NL; L++) {   // the geometry a timestamp's record must match, and the blob's own motion heads
    const fc::ChainPlan* pg = f->lv[L].plan[CH_G];
    const fc::ChainPlan* pd = f->lv[L].plan[CH_DA2];
    shape.nheads[L] = pg->hd.nheads;
    shape.da2[L] = pd ? 1 : 0;
    for (int hh = 0; hh < 2; hh++) shape.mp[L][hh] = hh < pg->hd.nheads ? pg->mp[hh] : nullptr;
    shape.mp[L][2] = pd ? pd->mp[0] : nullptr;
    for (int hh = 0; hh < 2; hh++) { f->mp_blob[L][0][hh] = shape.mp[L][hh]; f->mp_blob[L][1][hh] = hh == 0 ? shape.mp[L][2] : nullptr; }
  }
  f->ts_cur = -1;
  f->gen_ready = 0;
  for (uint32_t i = 0; i < nrec; i++) {
    uint32_t h[4];
    memcpy(h, p, 16);
    const uint32_t tag = h[0], L = h[1], bytes = h[2];
    const uint8_t* q = p + 16;
    if (tag == TAG_TSTEP) {
      if (!f->ts) {
        f->ts = (TsTable*)tf_alloc(sizeof(TsTable));
        if (!f->ts) return TF_ERR_NOMEM;
        memset(f->ts, 0, sizeof(TsTable));
      }
      if (ts_add_record(*f->ts, shape, q, bytes) != 0) return TF_ERR_ARGS;
    } else if (tag == TAG_ALPHA) {
      if (L >= NL || bytes != 8 + 4 * sizeof(fc::ConvParams)) return TF_ERR_ARGS;
      int32_t hw[2];
      memcpy(hw, q, 8);
      AlphaLevel& a = f->al[L];
      memcpy(a.c, q + 8, 4 * sizeof(fc::ConvParams));
      alpha_level_sizes(a, hw[0], hw[1]);
      if (a.h2 != f->lv[L].h || a.w2 != f->lv[L].w || a.h0 != (f->H >> L) || a.w0 != (f->W >> L)) return TF_ERR_ARGS;
      seen |= 1u << L;
    } else if (tag == TAG_BETA) {
      if (bytes != sizeof(BetaParams)) return TF_ERR_ARGS;
      memcpy(f->bp, q, sizeof(BetaParams));
      if (f->bp->h != f->lv[0].h || f->bp->w != f->lv[0].w) return TF_ERR_ARGS;
      seen |= 1u << 8;
    }
    p = q + ((bytes + 7) & ~7u);
  }
  if (seen != ((1u << NL) - 1 | 1u << 8)) return TF_ERR_ARGS;
  for (int k = 0; k < NB; k++)   // the mask sizes the chains expect = the pools' floor sizes
    if (f->lv[k].wm != (f->lv[0].w >> k) || f->lv[k].hm != (f->lv[0].h >> k)) return TF_ERR_ARGS;
  // Choose the layout from the actual lease. The 8 MB layout uses two logical 4 MB halves.
  const uint32_t MB = 1u << 20, PAGE = 4 * MB;
  const int acquire_rc = tf_frame_vtcm_acquire(&f->fv, f->vtcm_cap);
  if (acquire_rc) return acquire_rc;
  const uint32_t TOTAL = f->fv.size;
  f->vt = (uint8_t*)f->fv.ptr;
  f->vtcm_4m = 0;
  f->vtcm_co0_ovl = 0;
  f->vtcm_valid = 0;
  f->l0v_n1 = 0;

  size_t ws = beta_scratch_bytes(f->lv[0].w);
  for (int L = 0; L < NL; L++) { const size_t a = alpha_scratch_bytes(f->al[L].w1, f->al[L].w2); if (a > ws) ws = a; }

  uint32_t o = 0;
  auto take = [&](size_t n) { uint32_t r = o; o += (uint32_t)((n + VSLACK + 127) & ~(size_t)127); return r; };

  if (TOTAL >= 8 * MB) {
    // 8 MB VTCM layout (two 4 MB halves, unchanged)
    for (int k = 0; k < 3; k++) f->l0_slot[k] = take(pass0_pad_bytes(f->lv[0].w, f->lv[0].h));
    if (o > PAGE) return TF_ERR_NOMEM;
    // every region a level-0 chain reads (its pyramids, mask pair image, coarse fields, gather targets) in ONE
    // page when they fit (measured: the level-0 chains are ~3 % slower with the mask / coarse regions in the other page);
    // the alpha / beta work areas no longer overlay anything (alpha and beta may run beside the chains)
    auto level_regions = [&](int L) {
      Level& lv = f->lv[L];
      lv.v_prev = lv.v_cur = 0;   // unused: the pyramids
      lv.v_ap = take(fc::chain_mask_bytes(*lv.plan[CH_G]));
      const bool coarse = L < ND - 1;
      lv.v_gm = take(coarse ? delta5_coarse_bytes(f->lv[L + 1].w, f->lv[L + 1].h) : 0);
      lv.v_do1 = take(coarse ? delta5_coarse_bytes(f->lv[L + 1].w, f->lv[L + 1].h) : 0);
      lv.v_end = o;
    };
    const uint32_t o_l0 = o;
    level_regions(0);
    const bool l0_in_page0 = o <= PAGE && !(f->debug_bits & 4096);   // debug 4096: the old placement (page 1)
    o = PAGE;
    (void)o_l0;
    // Pack persistent Page 1 state first: levels 1..6 pyramids (hi_slot) and mask pair images (v_ap, retained across
    // TFR_GEN_ONLY calls). Everything after gen_vtcm_off is transient per-call scratch and forms a single contiguous
    // VTCM arena (~3.0-3.4 MB) reused by Tier 2 mipmaps and generate without touching any persistent state.
    for (int s = 0; s < 2; s++)
      for (int L = 1; L < NL; L++) f->hi_slot[s][L] = take(pass0_pad_bytes(f->lv[L].w, f->lv[L].h));
    if (!l0_in_page0) {
      f->lv[0].v_prev = f->lv[0].v_cur = 0;
      f->lv[0].v_ap = take(fc::chain_mask_bytes(*f->lv[0].plan[CH_G]));
    }
    for (int L = 1; L < NL; L++) {
      f->lv[L].v_prev = f->lv[L].v_cur = 0;
      f->lv[L].v_ap = take(fc::chain_mask_bytes(*f->lv[L].plan[CH_G]));
      f->lv[L].v_gm = f->lv[L].v_do1 = 0;
      f->lv[L].v_end = o;
    }
    f->gen_vtcm_off = o;
    f->gen_vtcm_bytes = o < TOTAL ? (TOTAL - o) : 0;
    // Transient per-call flow regions (coarse fields, gather targets, per-worker alpha/beta scratch)
    if (!l0_in_page0) {
      f->lv[0].v_gm = take(delta5_coarse_bytes(f->lv[1].w, f->lv[1].h));
      f->lv[0].v_do1 = take(delta5_coarse_bytes(f->lv[1].w, f->lv[1].h));
      f->lv[0].v_end = o;
    }
    for (int L = 1; L < ND - 1; L++) {
      f->lv[L].v_gm = take(delta5_coarse_bytes(f->lv[L + 1].w, f->lv[L + 1].h));
      f->lv[L].v_do1 = take(delta5_coarse_bytes(f->lv[L + 1].w, f->lv[L + 1].h));
      f->lv[L].v_end = o;
    }
    f->work_bytes = (uint32_t)(tf_round128(ws) + tf_round128(beta_vtcm_bytes()) + 128);
    // the same per-worker area also holds a chain band's scratch (rings) while that worker runs a chain (a worker
    // runs one task at a time; alpha / beta keep nothing in it between tasks); grown if a chain needs more
    size_t cs = 0;
    for (int L = 0; L < NL; L++)
      for (int k = 0; k < 3; k++)
        if (f->lv[L].plan[k]) { const size_t b = tf_round128(fc::chain_scratch_bytes(f->lv[L].w, f->lv[L].plan[k]->hd.iw)); if (b > cs) cs = b; }
    // the chains' gather targets and tables (measured in one binary: at the start of page 0, after the slots or in page 1, G0's
    // time does not change; here page 0 keeps the room for level 0's other regions)
    f->v_gather = take((size_t)f->threads * GDST_PER_WORKER * 128);
    f->v_work = o;
    const uint32_t wb_vt = (uint32_t)(cs > f->work_bytes ? tf_round128(cs) + 128 : f->work_bytes);
    // debug 131072: the G / Da rings in VTCM. Off by default: in one binary G0 took 18.78 ms of worker time with VTCM
    // rings against 18.44 with the DDR (L2-cached) ones, and Db0 was slower too
    f->vt_scratch = (f->debug_bits & 131072) && o + (uint32_t)f->threads * wb_vt <= TOTAL;
    if (f->vt_scratch) f->work_bytes = wb_vt;
    o += (uint32_t)f->threads * f->work_bytes;
    if (o > TOTAL) return TF_ERR_NOMEM;
    f->flow_vtcm_end = (o + 127u) & ~127u;
  } else {
    // 4 MB VTCM layout (Snapdragon 8s Gen 3 / SM8635):
    //   - Alpha/beta 16-row rings live in L2-cached DDR (work_ddr); only beta4's 2.3 KB/worker gather/LUT scratch uses VTCM.
    //   - Authoritative padded history (3 L0 slots + 2 hi pyramids) lives in DDR (l0_ddr / hi_ddr); beta0 reads n-2 from DDR.
    //   - Cascade: (1) 4M-Resident disjoint (<= 1600x900), (2) 4M-Resident with co0 overlaid on ap[1..6]+co1 (1920x1080),
    //     (3) 4M-Staged phase-split L1..6 vs L0 (1920x1200, 2400x1080, 2560x1080, 2048x1152).
    f->bvt_stride = (uint32_t)tf_round128(beta_vtcm_bytes());
    f->work_bytes = 0;
    f->v_work = 0;
    f->vt_scratch = 0;
    for (int t = 0; t < f->threads; t++) {
      f->work_ddr[t] = (uint8_t*)tf_alloc(tf_round128(ws));
      if (!f->work_ddr[t]) return TF_ERR_NOMEM;
    }
    for (int k = 0; k < 3; k++) {
      f->l0_ddr[k] = (uint8_t*)tf_alloc(pass0_pad_bytes(f->lv[0].w, f->lv[0].h));
      if (!f->l0_ddr[k]) return TF_ERR_NOMEM;
    }
    for (int s = 0; s < 2; s++)
      for (int L = 1; L < NL; L++) {
        f->hi_ddr[s][L] = (uint8_t*)tf_alloc(pass0_pad_bytes(f->lv[L].w, f->lv[L].h));
        if (!f->hi_ddr[s][L]) return TF_ERR_NOMEM;
      }
    for (int L = 0; L < NL; L++) f->lv[L].v_prev = f->lv[L].v_cur = 0;
    f->l0_slot[2] = 0;

    // Trial 1: 4M-Resident Disjoint
    o = 0;
    for (int k = 0; k < 2; k++) f->l0_slot[k] = take(pass0_pad_bytes(f->lv[0].w, f->lv[0].h));
    for (int s = 0; s < 2; s++)
      for (int L = 1; L < NL; L++) f->hi_slot[s][L] = take(pass0_pad_bytes(f->lv[L].w, f->lv[L].h));
    f->lv[0].v_ap = take(fc::chain_mask_bytes(*f->lv[0].plan[CH_G]));
    const uint32_t o_after_ap0 = o;
    for (int L = 1; L < NL; L++) f->lv[L].v_ap = take(fc::chain_mask_bytes(*f->lv[L].plan[CH_G]));
    const uint32_t o_persist_disj = o;
    f->lv[0].v_gm = take(delta5_coarse_bytes(f->lv[1].w, f->lv[1].h));
    f->lv[0].v_do1 = take(delta5_coarse_bytes(f->lv[1].w, f->lv[1].h));
    f->lv[0].v_end = o;
    for (int L = 1; L < ND - 1; L++) {
      f->lv[L].v_gm = take(delta5_coarse_bytes(f->lv[L + 1].w, f->lv[L + 1].h));
      f->lv[L].v_do1 = take(delta5_coarse_bytes(f->lv[L + 1].w, f->lv[L + 1].h));
      f->lv[L].v_end = o;
    }
    for (int L = ND - 1; L < NL; L++) { f->lv[L].v_gm = f->lv[L].v_do1 = 0; f->lv[L].v_end = o_persist_disj; }
    f->v_gather = take((size_t)f->threads * GDST_PER_WORKER * 128);
    f->v_bvt = take((size_t)f->threads * f->bvt_stride);
    if (o <= TOTAL) {
      f->vtcm_4m = 1;
      f->vtcm_co0_ovl = 0;
      f->gen_vtcm_off = o_persist_disj;
      f->gen_vtcm_bytes = TOTAL - o_persist_disj;
      f->flow_vtcm_end = (o + 127u) & ~127u;
    } else {
      // Trial 2: 4M-Resident Overlaid (co0 overlays v_ap[1..6] + co1; starts after L1 G + Db finish)
      o = o_after_ap0;
      f->v_gather = take((size_t)f->threads * GDST_PER_WORKER * 128);
      f->v_bvt = take((size_t)f->threads * f->bvt_stride);
      const uint32_t o_ovl = o;
      for (int L = 1; L < NL; L++) f->lv[L].v_ap = take(fc::chain_mask_bytes(*f->lv[L].plan[CH_G]));
      for (int L = 1; L < ND - 1; L++) {
        f->lv[L].v_gm = take(delta5_coarse_bytes(f->lv[L + 1].w, f->lv[L + 1].h));
        f->lv[L].v_do1 = take(delta5_coarse_bytes(f->lv[L + 1].w, f->lv[L + 1].h));
        f->lv[L].v_end = o;
      }
      for (int L = ND - 1; L < NL; L++) { f->lv[L].v_gm = f->lv[L].v_do1 = 0; f->lv[L].v_end = o; }
      const uint32_t o_a = o;
      o = o_ovl;
      f->lv[0].v_gm = take(delta5_coarse_bytes(f->lv[1].w, f->lv[1].h));
      f->lv[0].v_do1 = take(delta5_coarse_bytes(f->lv[1].w, f->lv[1].h));
      f->lv[0].v_end = o;
      const uint32_t o_b = o;
      const uint32_t o_peak = o_a > o_b ? o_a : o_b;
      if (o_peak <= TOTAL) {
        f->vtcm_4m = 1;
        f->vtcm_co0_ovl = 1;
        f->gen_vtcm_off = o_after_ap0;
        f->gen_vtcm_bytes = o_after_ap0 < TOTAL ? (TOTAL - o_after_ap0) : 0;
        f->flow_vtcm_end = (o_peak + 127u) & ~127u;
      } else {
        // Trial 3: 4M-Staged (Phase 1 = L1..6, Phase 2 = L0; both share [o_phase .. TOTAL))
        o = 0;
        f->v_gather = take((size_t)f->threads * GDST_PER_WORKER * 128);
        f->v_bvt = take((size_t)f->threads * f->bvt_stride);
        const uint32_t o_phase = o;
        for (int s = 0; s < 2; s++)
          for (int L = 1; L < NL; L++) f->hi_slot[s][L] = take(pass0_pad_bytes(f->lv[L].w, f->lv[L].h));
        for (int L = 1; L < NL; L++) f->lv[L].v_ap = take(fc::chain_mask_bytes(*f->lv[L].plan[CH_G]));
        for (int L = 1; L < ND - 1; L++) {
          f->lv[L].v_gm = take(delta5_coarse_bytes(f->lv[L + 1].w, f->lv[L + 1].h));
          f->lv[L].v_do1 = take(delta5_coarse_bytes(f->lv[L + 1].w, f->lv[L + 1].h));
          f->lv[L].v_end = o;
        }
        for (int L = ND - 1; L < NL; L++) { f->lv[L].v_gm = f->lv[L].v_do1 = 0; f->lv[L].v_end = o; }
        const uint32_t o_p1 = o;
        o = o_phase;
        for (int k = 0; k < 2; k++) f->l0_slot[k] = take(pass0_pad_bytes(f->lv[0].w, f->lv[0].h));
        f->lv[0].v_ap = take(fc::chain_mask_bytes(*f->lv[0].plan[CH_G]));
        f->lv[0].v_gm = take(delta5_coarse_bytes(f->lv[1].w, f->lv[1].h));
        f->lv[0].v_do1 = take(delta5_coarse_bytes(f->lv[1].w, f->lv[1].h));
        f->lv[0].v_end = o;
        const uint32_t o_p2 = o;
        const uint32_t o_stg = o_p1 > o_p2 ? o_p1 : o_p2;
        if (o_stg > TOTAL) return TF_ERR_NOMEM;
        f->vtcm_4m = 2;
        f->vtcm_co0_ovl = 1;
        f->gen_vtcm_off = 0;
        f->gen_vtcm_bytes = TOTAL;
        f->flow_vtcm_end = (o_stg + 127u) & ~127u;
      }
    }
  }
  f->vtcm_need = TOTAL;
  // DDR: beta0 rows, beta1 and the block sums, the dense masks
  const int w = f->lv[0].w, h = f->lv[0].h;
  f->mask_stride = (w + 255) & ~255;
  f->o1s = ((w / 2) + 127) & ~127;
  f->s1s = ((w / 2) + 127) & ~127;
  f->mask = (uint8_t*)tf_alloc((size_t)h * f->mask_stride);
  f->pool1 = (uint8_t*)tf_alloc((size_t)(h / 2 + 1) * f->o1s);
  f->s1 = (uint16_t*)tf_alloc((size_t)(h / 2 + 1) * f->s1s * 2);
  f->ptmp = (uint8_t*)tf_alloc(beta_pools_tmp(h, w));
  if (!f->mask || !f->pool1 || !f->s1 || !f->ptmp) return TF_ERR_NOMEM;
  for (int k = 0; k < NB; k++) {
    f->bdense[k] = (uint8_t*)tf_alloc((size_t)f->lv[k].wm * f->lv[k].hm + 512);
    if (!f->bdense[k]) return TF_ERR_NOMEM;
  }
  // the shared source rows (zeroed: like a band's stage row, the margins around a row's planes read zero)
  for (int L = 0; L < NL; L++)
    for (int k = 0; k < 3; k++) {
      if (!f->lv[L].plan[k] || f->lv[L].h < 32) continue;   // single-band levels have no boundaries
      const int rb = (int)tf_round128((size_t)3 * fc::plane_stride_u8(f->lv[L].w) + 256);
      const size_t n = (size_t)(TF_POOL_MAX - 1) * 4 * rb;
      f->hbuf[L][k] = (uint8_t*)tf_alloc(n);
      if (!f->hbuf[L][k]) return TF_ERR_NOMEM;
      memset(f->hbuf[L][k], 0, n);
      f->hrowb[L][k] = rb;
    }
  f->hist = 0; f->l0_n1 = 0; f->l0_n2 = 1; f->hi_n1 = 0;
  return 0;
}

// The timestamp the next graph computes: idx -1 = the blob's own T = 1/2 values, else TAG_TSTEP record idx. Sets the
// levels' pass0 / delta5 warp coefficients and points the G / Da2 chain plans' motion heads at the record's
// MotionParams (chain bands copy pl.L per band, so this takes effect for the whole next call). Calls on one handle never
// overlap, so nothing reads these while they change.
void ts_apply(tf_flow* f, int idx) {
  if (idx == f->ts_cur) return;
  for (int L = 0; L < NL; L++) {
    Level& lv = f->lv[L];
    const TsLevel* r = idx >= 0 ? &f->ts->lv[idx][L] : nullptr;
    lv.p0g.ka = r ? r->ka : 16384;
    lv.p0g.kb = r ? r->kb : 16384;
    for (int v = 0; v < 4; v++) lv.d5.ks[v] = r && L < ND ? r->ks[v] : 16384;
    fc::ChainPlan* pg = lv.plan[CH_G];
    for (int hh = 0; hh < pg->hd.nheads; hh++) {
      const fc::MotionParams* m = r ? &r->mp[hh] : f->mp_blob[L][0][hh];
      pg->mp[hh] = m; pg->L.head[hh].mp = m;
    }
    if (fc::ChainPlan* pd = lv.plan[CH_DA2]) {
      const fc::MotionParams* m = r ? &r->mp[2] : f->mp_blob[L][1][0];
      pd->mp[0] = m; pd->L.head[0].mp = m;
    }
  }
  f->ts_cur = idx;
}

void frame_task(void* arg, int ti, int worker) {
  tf_flow* f = (tf_flow*)arg;
  const Task& t = f->tasks[ti];
  uint8_t* work = f->vtcm_4m ? f->work_ddr[worker] : (f->vt + f->v_work + (size_t)worker * f->work_bytes);
  const int w = f->lv[0].w, h = f->lv[0].h;
  switch (t.kind) {
    case FT_ALPHA: {
      const AlphaLevel& a = f->al[t.level];
      AlphaBand B;
      alpha_band_init(B, work, a.w1, a.w2, alpha_scratch_bytes(a.w1, a.w2));
      AlphaIO io;
      io.mip = f->mip[t.level]; io.mip_stride = a.w0; io.pad = f->cur_pad[t.level]; io.pad_ddr = f->cur_pad_ddr[t.level];
      io.half[0] = f->half[t.level][0]; io.half[1] = f->half[t.level][1]; io.half_stride = a.w2 * 4;
      alpha_band(a, io, B, t.a, t.b);
      break;
    }
    case FT_BETA: {
      BetaBand B;
      const size_t sb = beta_scratch_bytes(w);
      beta_band_init(B, work, w, sb);
      BetaIO io;
      io.cur = f->cur_pad[0] ? f->cur_pad[0] : f->cur_pad_ddr[0];
      io.n1 = f->n1_pad0; io.n2 = f->n2_pad0; io.mask = f->mask; io.mask_stride = f->mask_stride;
      uint8_t* bvt = f->vtcm_4m ? (f->vt + f->v_bvt + (size_t)worker * f->bvt_stride) : (work + tf_round128(sb));
      beta_band(*f->bp, io, B, t.a, t.b, bvt);
      break;
    }
    case FT_POOL1: {   // beta1 rows [a, b) and the dense copy of beta0's rows [2a, 2b) (the last task: the odd last row)
      beta_pool1_rows(f->mask, w, f->mask_stride, f->pool1, f->o1s, f->s1, f->s1s, t.a, t.b);
      const int r1 = t.b == h / 2 ? h : 2 * t.b;
      for (int y = 2 * t.a; y < r1; y++) vcopy(f->bdense[0] + (size_t)y * w, f->mask + (size_t)y * f->mask_stride, w);
      for (int y = t.a; y < t.b; y++) vcopy(f->bdense[1] + (size_t)y * (w / 2), f->pool1 + (size_t)y * f->o1s, w / 2);
      break;
    }
    case FT_POOLREST: {
      uint8_t* const o4[4] = {f->bdense[2], f->bdense[3], f->bdense[4], f->bdense[5]};
      beta_pools_rest(f->s1, f->s1s, h, w, o4, f->ptmp);
      for (int k = 0; k < NB; k++)
        if (f->mask_out[k]) vcopy(f->mask_out[k], f->bdense[k], f->lv[k].wm * f->lv[k].hm);
      break;
    }
    case FT_COARSE: {   // padded rows [a, b) of level t.level's delta5 coarse field, straight from the coarser planes
      const Level& L = f->lv[t.level];
      const Level& C = f->lv[t.level + 1];
      delta5_coarse_rows_planar(f->vt + (t.which ? L.v_do1 : L.v_gm), (t.which ? C.outda : C.outg) + fc::MARGIN, 4 * C.ps16, C.ps16,
                                C.w, C.h, t.a, t.b);
      break;
    }
    case FT_BAC_POOL: {
      for (int qy = t.a; qy < t.b; qy++) tf_bac::bac_v2_pool_qrow(*f->bac_ctx, qy);
      break;
    }
    case FT_BAC_CNN: {
      tf_bac::bac_v2_cnn_band(*f->bac_ctx, t.a, t.b, worker);
      break;
    }
    case FT_LOAD_PAD: {
      if (t.which < 4) {
        const size_t off = (size_t)t.a * 128u;
        const size_t len = (size_t)(t.b - t.a) * 128u;
        vcopy_128_l2(f->load_dst[t.which] + off, f->load_src[t.which] + off, len);
      } else {
        const int slots[2] = {f->load_hi_prev, f->load_hi_cur};
        for (int k = 0; k < 2; k++) {
          const int s = slots[k];
          if (s < 0) continue;
          for (int L = 2; L < NL; L++)
            vcopy_128_l2(f->vt + f->hi_slot[s][L], f->hi_ddr[s][L], pass0_pad_bytes(f->lv[L].w, f->lv[L].h));
        }
      }
      break;
    }
    default: flow_task(arg, ti, worker); break;   // the chains' own tasks
  }
}

// the frame call's tasks as one dependency graph. Each worker runs this loop once per call: it
// claims the first task in list (priority) order whose prerequisite groups are complete, runs it, and counts it into its
// group; it returns when every task is claimed. Groups are counted with release stores and read with acquire loads, so
// a task sees everything its prerequisites wrote (one cDSP core: the threads share the caches). A worker that finds
// nothing ready for 50 ms (a graph that cannot complete: a bug) aborts the call instead of spinning forever.
enum {
  GR_A = 0,        // + L: alpha of level L (the new frame's padded pyramid level and halves)
  GR_BETA = 7, GR_P1 = 8, GR_PR = 9,
  GR_M = 10,       // + L: the level's mask (pair image in VTCM, f0 rows)
  GR_CH = 17,      // + 3 L + chain kind (CH_G, CH_DA2, CH_DB)
  GR_CO = 38,      // + 2 L + 0 (coarse gamma motion) / 1 (coarse out1): delta5's coarse fields of level L (0, 1)
  GR_BAC_POOL = 42, GR_BAC_CNN = 43,
  GR_LOAD_HI = 44, GR_LOAD_L0 = 45,
  GR_N = 46
};
static_assert(GR_N <= 56, "grp arrays");

void dag_loop(void* arg, int, int worker) {
  tf_flow* f = (tf_flow*)arg;
  const int n = f->ntasks;
  uint64_t idle0 = 0;
  int seen_done = -1;
  for (;;) {
    if (__atomic_load_n(&f->dag_abort, __ATOMIC_RELAXED)) return;
    int pick = -1;
    bool left = false;
    for (int i = 0; i < n; i++) {
      if (__atomic_load_n(&f->dg_taken[i], __ATOMIC_RELAXED)) continue;
      left = true;
      bool ok = true;
      for (int d = 0; d < f->dg_nd[i] && ok; d++) {
        const int g = f->dg_dep[i][d];
        ok = __atomic_load_n(&f->grp_done[g], __ATOMIC_ACQUIRE) >= f->grp_total[g];
      }
      if (ok && __atomic_exchange_n(&f->dg_taken[i], 1, __ATOMIC_ACQ_REL) == 0) { pick = i; break; }
    }
    if (pick < 0) {
      if (!left) return;
      // the guard measures GLOBAL progress: any task finishing anywhere restarts it (a worker may legitimately wait a
      // whole long band at a low corner); 250 ms with no task finishing at all = a graph that cannot complete
      const int done = __atomic_load_n(&f->dag_done, __ATOMIC_RELAXED);
      const uint64_t now = tf_ticks();
      if (!idle0 || done != seen_done) { idle0 = now; seen_done = done; }
      else if (now - idle0 > 19200ull * 250) { __atomic_store_n(&f->dag_abort, 1, __ATOMIC_RELAXED); return; }
      for (volatile int k = 0; k < 32; k++) {}
      continue;
    }
    idle0 = 0;
    const uint64_t a = tf_ticks();
    frame_task(f, pick, worker);
    const uint64_t b = tf_ticks();
    f->dg_s[pick] = a; f->dg_e[pick] = b;
    if (f->prof) {
      const Task& t = f->tasks[pick];
      prof_put(f, (uint32_t)f->prof_disp << 24 | (uint32_t)t.kind << 16 | (uint32_t)t.level << 8 | (uint32_t)(t.which & 15) << 4 |
                  (uint32_t)(worker & 15), a, b);
      prof_put(f, 252u << 16 | (uint32_t)(t.a & 0xffff), a, f->prof_t0 + (uint64_t)t.b);   // its rows: a in the id, b; same start
    }
    __atomic_add_fetch(&f->grp_done[f->dg_grp[pick]], 1, __ATOMIC_RELEASE);
    __atomic_add_fetch(&f->dag_done, 1, __ATOMIC_RELAXED);
  }
}

// one task of the graph: kind / level / rows / which as add_task, its group, up to six prerequisite groups (-1: none)
inline void dag_add(tf_flow* f, uint8_t kind, int level, int a, int b, uint8_t which, int grp, int d0 = -1, int d1 = -1,
                    int d2 = -1, int d3 = -1, int d4 = -1, int d5 = -1) {
  const int i = f->ntasks;
  if (i >= TF_MAX_TASKS) return;
  add_task(f, kind, level, a, b, which);
  f->dg_grp[i] = grp;
  f->grp_total[grp]++;
  const int ds[6] = {d0, d1, d2, d3, d4, d5};
  int nd = 0;
  for (int k = 0; k < 6; k++) if (ds[k] >= 0) f->dg_dep[i][nd++] = ds[k];
  f->dg_nd[i] = nd;
}

// Cost-balanced bands: from the call just run, each multi-band chain's time per row of every band; the next call's edges
// cut the level's cumulative cost into equal parts, moved half way from the current edges (damping), to the nearest row,
// at least 8 rows a band. Only start times and row splits change: chain_band computes any band's rows exactly (its own
// halo from any start; proved on the device with debug 262144's odd edges).
void rebalance(tf_flow* f) {
  for (int L = 0; L < NL; L++)
    for (int kind = 0; kind < 3; kind++) {
      int idx[TF_POOL_MAX], nb = 0;
      for (int i = 0; i < f->ntasks && nb < TF_POOL_MAX; i++)
        if (f->tasks[i].kind == T_CHAIN && f->tasks[i].level == L && f->tasks[i].which == kind) idx[nb++] = i;
      const int h = f->lv[L].h;
      if (nb < 2 || h < 16 * nb || (f->debug_bits & 16384)) continue;
      int e[TF_POOL_MAX + 1];
      double cost[TF_POOL_MAX], total = 0;
      for (int j = 0; j < nb; j++) {   // tasks were added in row order
        const Task& t = f->tasks[idx[j]];
        e[j] = t.a;
        cost[j] = (double)(f->dg_e[idx[j]] - f->dg_s[idx[j]]);
        total += cost[j];
      }
      e[nb] = h;
      if (total <= 0) continue;
      int ne[TF_POOL_MAX + 1];
      ne[0] = 0; ne[nb] = h;
      int j = 0;
      double acc = 0;   // cost of the bands before band j
      for (int k = 1; k < nb; k++) {
        const double target = total * k / nb;
        while (j < nb - 1 && acc + cost[j] < target) { acc += cost[j]; j++; }
        const double frac = cost[j] > 0 ? (target - acc) / cost[j] : 0.5;
        const double cut = e[j] + frac * (e[j + 1] - e[j]);
        const double damped = 0.5 * (cut + e[k]);
        ne[k] = (int)(damped + 0.5);
      }
      for (int k = 1; k < nb; k++) {   // at least 8 rows per band, in order (h >= 16 nb was checked above)
        if (ne[k] < ne[k - 1] + 8) ne[k] = ne[k - 1] + 8;
      }
      for (int k = nb - 1; k >= 1; k--)
        if (ne[k] > ne[k + 1] - 8) ne[k] = ne[k + 1] - 8;
      bool ok = true;
      for (int k = 1; k <= nb; k++) ok = ok && ne[k] > ne[k - 1];
      if (!ok) continue;
      for (int k = 0; k <= nb; k++) f->bal_e[L][kind][k] = ne[k];
      f->bal_nb[L][kind] = nb;
    }
}

// The frame call's graph, in priority order (a free worker takes the FIRST ready task; one not yet ready costs nothing): level
// 0's alpha, beta and the pools, then level by level from the coarsest, each level's alpha and mask before its chains and the G
// chain, which the next level waits for, first. So everything level 1 needs (Da2 and Db2 too) is done before the level-1 bands,
// and everything the two level-0 chains need before either starts: a worker that takes a level-0 band is gone for a quarter of
// the call, and a coarser band left behind it would stall all of Db0.
// Every chain waits for exactly what it reads: its level's mask and new-frame pyramid, and the coarser level's outputs
// (G and Da heads: the coarser G chain; Db: the coarse fields and the coarser Db). Outputs are bit-identical to the
// phased order: every task computes the same rows from the same inputs; only the start times move.
// gen_only (TFR_GEN_ONLY): no alpha, beta or pool tasks; the groups they would complete then have no members and count as
// complete, so every chain and mask task waits only for the chain / coarse-field groups it reads, as in a full call.
int frame_graph(tf_flow* f, tf_engine* e, bool gen, int64_t* st, bool gen_only = false) {
  const int T = f->threads;
  f->ntasks = 0;
  for (int g = 0; g < GR_N; g++) { f->grp_total[g] = 0; f->grp_done[g] = 0; }
  for (int L = 0; L < NL; L++)   // no shared source row is published yet in this call
    for (int k = 0; k < 3; k++) {
      f->ch_nb[L][k] = 0;
      for (int i = 0; i < 4 * (TF_POOL_MAX - 1); i++) f->hflag[L][k][i] = 0;
    }
  const int h0 = f->lv[0].h;
  auto ch = [](int L, int kind) { return GR_CH + 3 * L + kind; };
  auto co = [](int L, int which) { return GR_CO + 2 * L + which; };
  auto mask_dep = [&](int L) { return f->lv[L].k <= 1 ? GR_P1 : GR_PR; };   // beta0 / beta1: pool1; beta2..5: the rest
  // gen_only: what no timestamp moves is held from the call that generated for this pair: the levels' masks (pair image in
  // VTCM, f0 rows; made from beta's masks alone) and Db2 (unwarped, no coarser input: its out2 planes, level 2's outdb)
  auto mask = [&](int L) {
    if (!gen_only) {
      if (L == 0 && f->vtcm_4m == 2) dag_add(f, T_MASK, L, 0, 0, 0, GR_M + L, mask_dep(L), ch(1, CH_G), ch(1, CH_DB));
      else dag_add(f, T_MASK, L, 0, 0, 0, GR_M + L, mask_dep(L));
    } else if (f->vtcm_4m) {
      const bool need = L == 0 ? (f->vtcm_4m == 2 || !(f->vtcm_valid & VTCM_V_AP0))
                               : (f->vtcm_4m == 2 || !(f->vtcm_valid & VTCM_V_APHI));
      if (need) {
        if (L == 0 && f->vtcm_4m == 2) dag_add(f, T_MASK, L, 0, 0, 0, GR_M + L, ch(1, CH_G), ch(1, CH_DB));
        else dag_add(f, T_MASK, L, 0, 0, 0, GR_M + L);
      }
    }
  };
  auto alpha = [&](int L, int nb) {
    if (gen_only) return;   // the pair's pyramids are held: no alpha
    for (int i = 0; i < nb; i++) dag_add(f, FT_ALPHA, L, f->lv[L].h * i / nb, f->lv[L].h * (i + 1) / nb, 0, GR_A + L);
  };
  auto load_pad_chunks = [&](int slot_idx, int grp, int nb, int d0 = -1, int d1 = -1, int d2 = -1) {
    if (!f->load_src[slot_idx] || !f->load_bytes[slot_idx]) return;
    const int nvec = (int)((f->load_bytes[slot_idx] + 127u) >> 7);
    if (nb > nvec) nb = nvec;
    if (nb < 1) nb = 1;
    for (int i = 0; i < nb; i++)
      dag_add(f, FT_LOAD_PAD, 0, nvec * i / nb, nvec * (i + 1) / nb, (uint8_t)slot_idx, grp, d0, d1, d2);
  };
  auto chains = [&](int L, int kind, int d0, int d1, int d2 = -1, int d3 = -1, int d4 = -1, int d5 = -1) {
    const int h = f->lv[L].h;
    int nb = h >= 64 ? T : h >= 32 ? 2 : 1;
    if (gen_only && L >= 2 && kind == CH_G) nb = h >= 32 ? T : h >= 16 ? 2 : 1;   // nothing runs beside the coarse G chains then
    // band counts per level (experiments, debug bits): 20-22 level 0 G, 23-25 level 0 Db, 26-28 level 1 G, 29-31 level 1 Db
    if (L <= 1) {
      const int sh = 20 + 6 * L + 3 * (kind == CH_DB), v = (int)(((unsigned)f->debug_bits >> sh) & 7);
      if (v) nb = v;
    }
    // bands cut at any row (chain_band computes its own halo from any start; the cost per row is near uniform, so the
    // old multiple-of-8 edges left bands of 64 / 72 rows); debug 16384: the old band_edge() edges, never rebalanced
    const bool old = (f->debug_bits & 16384) != 0;
    const bool bal = f->bal_nb[L][kind] == nb && !old;
    // debug 262144: odd edges that change every call (h * i / nb moved by -6..+6 rows): the bit-identity test of the cuts
    auto jit = [&](int i) { return i == 0 || i == nb ? h * i / nb : h * i / nb + (int)((f->ncall * 7u + i * 13u + L * 5u + kind * 3u) % 13u) - 6; };
    const bool odd = (f->debug_bits & 262144) != 0;
    f->ch_nb[L][kind] = nb;
    for (int i = 0; i < nb; i++) {
      int a = bal ? f->bal_e[L][kind][i] : old ? band_edge(i, nb, h) : h * i / nb;
      int b = bal ? f->bal_e[L][kind][i + 1] : old ? band_edge(i + 1, nb, h) : h * (i + 1) / nb;
      if (odd && h >= 16 * nb) { a = jit(i); b = jit(i + 1); }
      dag_add(f, T_CHAIN, L, a, b, (uint8_t)kind, ch(L, kind), d0, d1, d2, d3, d4, d5);
      f->tasks[f->ntasks - 1].band = (uint8_t)i;
    }
  };
  alpha(0, T);
  if (gen) {
    if (f->vtcm_4m) {
      if (f->load_hi_prev >= 0 || f->load_hi_cur >= 0) dag_add(f, FT_LOAD_PAD, 0, 0, 0, 4, GR_LOAD_HI);
      load_pad_chunks(2, GR_LOAD_HI, T);
      load_pad_chunks(3, GR_LOAD_HI, T);
    }
    if (!gen_only) {   // (gen_only: beta's masks of this pair are held in bdense from the call that generated)
      for (int i = 0; i < T; i++) dag_add(f, FT_BETA, 0, h0 * i / T, h0 * (i + 1) / T, 0, GR_BETA, GR_A + 0);
      const int h1 = h0 / 2;
      for (int i = 0; i < T; i++) dag_add(f, FT_POOL1, 0, h1 * i / T, h1 * (i + 1) / T, 0, GR_P1, GR_BETA);
      dag_add(f, FT_POOLREST, 0, 0, 0, 0, GR_PR, GR_P1);
    }
    // delta5's coarse fields of level L straight from level L + 1's planes (FT_COARSE, padded rows in bands)
    auto coarse = [&](int L, int which, int nb, int dep, int dep2 = -1) {
      const int rows = f->lv[L + 1].h + 2;
      for (int i = 0; i < nb; i++) dag_add(f, FT_COARSE, L, rows * i / nb, rows * (i + 1) / nb, (uint8_t)which, co(L, which), dep, dep2);
    };
    const int d_hi = f->vtcm_4m ? GR_LOAD_HI : -1;
    const int d_l0 = f->vtcm_4m ? GR_LOAD_L0 : -1;
    for (int L = NL - 1; L >= 3; L--) {
      alpha(L, 1);
      mask(L);
      chains(L, CH_G, GR_M + L, GR_A + L, L + 1 < NL ? ch(L + 1, CH_G) : -1, d_hi);
    }
    alpha(2, 2);
    mask(2);
    chains(2, CH_G, GR_M + 2, GR_A + 2, ch(3, CH_G), d_hi);
    alpha(1, T);                           // (level 1's pyramid: ready from the start, as long as all of Da2)
    mask(1);
    coarse(1, 0, 1, ch(2, CH_G));
    chains(2, CH_DA2, GR_M + 2, GR_A + 2, d_hi);
    if (!gen_only) chains(2, CH_DB, GR_M + 2, GR_A + 2, d_hi);
    coarse(1, 1, 1, ch(2, CH_DA2));        // level 2's out1 is Da2's
    chains(1, CH_G, GR_M + 1, GR_A + 1, ch(2, CH_G), d_hi);
    chains(1, CH_DB, GR_M + 1, GR_A + 1, co(1, 0), co(1, 1), ch(2, CH_DB), d_hi);   // (the coarse fields imply G2 and Da2)
    if (f->vtcm_4m == 1) {
      load_pad_chunks(0, GR_LOAD_L0, T);
      load_pad_chunks(1, GR_LOAD_L0, T);
    } else if (f->vtcm_4m == 2) {
      load_pad_chunks(0, GR_LOAD_L0, T, ch(1, CH_G), ch(1, CH_DB));
      load_pad_chunks(1, GR_LOAD_L0, T, GR_A + 0, ch(1, CH_G), ch(1, CH_DB));
    }
    const int co0_dep2 = f->vtcm_co0_ovl ? ch(1, CH_DB) : -1;
    coarse(0, 0, T, ch(1, CH_G), co0_dep2);
    coarse(0, 1, T, ch(1, CH_G), co0_dep2);          // level 1's out1 is GDa1's second head
    mask(0);
    chains(0, CH_G, GR_M + 0, GR_A + 0, ch(1, CH_G), d_l0);
    chains(0, CH_DB, GR_M + 0, GR_A + 0, co(0, 0), co(0, 1), ch(1, CH_DB), d_l0);
  } else {
    for (int L = NL - 1; L >= 1; L--) alpha(L, L == 1 ? 2 : 1);
  }
  if (f->bac_in_dag && f->bac_ctx) {
    const int qh = f->bac_ctx->qh;
    const int nb = 8;
    for (int i = 0; i < nb; i++) dag_add(f, FT_BAC_POOL, 0, qh * i / nb, qh * (i + 1) / nb, 0, GR_BAC_POOL);
    for (int i = 0; i < nb; i++) dag_add(f, FT_BAC_CNN,  0, qh * i / nb, qh * (i + 1) / nb, 0, GR_BAC_CNN, GR_BAC_POOL);
  }
  if (f->ntasks >= TF_MAX_TASKS) return TF_ERR_ARGS;
  for (int i = 0; i < f->ntasks; i++) { f->dg_taken[i] = 0; f->dg_s[i] = f->dg_e[i] = 0; }
  f->dag_abort = 0;
  f->dag_done = 0;
  const uint64_t w0 = tf_ticks();
  int rc = tf_pool_run(&e->pool, dag_loop, f, T);   // one loop per worker
  const uint64_t w1 = tf_ticks();
  if (f->prof) { prof_put(f, (uint32_t)f->prof_disp << 24 | 255u << 16 | 15u, w0, w1); f->prof_disp++; }
  if (!rc && f->dag_abort) rc = TF_ERR_STATE;
  for (int i = 0; !rc && i < f->ntasks; i++) if (!f->dg_e[i]) rc = TF_ERR_STATE;   // every task ran
  // the stats: each phase as the span from its first task's start to its last task's end (phases overlap now)
  auto span = [&](auto pred) {
    uint64_t s = ~0ull, en = 0;
    for (int i = 0; i < f->ntasks; i++)
      if (f->dg_e[i] && pred(f->dg_grp[i], f->tasks[i])) { if (f->dg_s[i] < s) s = f->dg_s[i]; if (f->dg_e[i] > en) en = f->dg_e[i]; }
    return en > s ? (int64_t)(en - s) : (int64_t)0;
  };
  st[TFR_ST_ALPHA0] = span([](int g, const Task&) { return g == GR_A; });
  st[TFR_ST_PRE] = span([](int g, const Task&) { return g == GR_BETA || (g > GR_A && g < GR_A + NL); });
  st[TFR_ST_POOLS] = span([](int g, const Task&) { return g == GR_P1 || g == GR_PR; });
  for (int L = 0; L < NL; L++) {
    st[TFF_ST_PREP0 + L] = span([L](int g, const Task& t) { return t.level == L && (g == GR_M + L || g == GR_CO + 2 * L || g == GR_CO + 2 * L + 1); });
    st[TFF_ST_CHAIN0 + L] = span([L](int g, const Task& t) { return t.level == L && g >= GR_CH && g < GR_CO; });
  }
  uint64_t busy = 0;
  for (int i = 0; i < f->ntasks; i++) busy += f->dg_e[i] - f->dg_s[i];
  const uint64_t wall = (w1 - w0) * (uint64_t)T;
  st[TFR_ST_IDLE] = wall > busy ? (int64_t)(wall - busy) : 0;
  if (f->bac_in_dag) {
    st[TFG_ST_BAC_POOL] = span([](int g, const Task&) { return g == GR_BAC_POOL; });
    st[TFG_ST_BAC_CNN]  = span([](int g, const Task&) { return g == GR_BAC_CNN;  });
  }
  st[TFR_ST_TASKS] = f->ntasks;
  if (!rc && gen) rebalance(f);
  f->ncall++;
  return rc;
}

}  // namespace

// ---------------------------------------------------------------- open / run / close
extern "C" int tf_flow_open(tf_flow** out, const int* cfg, const uint8_t* blob, int nblob, int64_t* info, int ninfo) {
  *out = nullptr;
  tf_flow* f = (tf_flow*)tf_alloc(sizeof(tf_flow));
  if (!f) return TF_ERR_NOMEM;
  f->W = cfg[TFE_CFG_W]; f->H = cfg[TFE_CFG_H];
  f->threads = cfg[TFE_CFG_THREADS];
  f->out_f16 = cfg[TFE_CFG_OUT_F16];
  f->stop_after = cfg[TFE_CFG_C] > 0 && cfg[TFE_CFG_C] < 100 ? cfg[TFE_CFG_C] : 0;
  f->debug_bits = cfg[TFE_CFG_BAND_ROWS];
  f->vtcm_cap = cfg[TFE_CFG_VTCM_BYTES] > 0 ? (uint32_t)cfg[TFE_CFG_VTCM_BYTES] : 0u;
  f->blob = (uint8_t*)tf_alloc((size_t)nblob);   // the chain plans point into it: keep a copy (128-aligned)
  if (!f->blob) { tf_flow_close(f); return TF_ERR_NOMEM; }
  memcpy(f->blob, blob, (size_t)nblob);
  int rc = parse_blob(f, f->blob, nblob);
  if (rc) { tf_flow_close(f); return rc; }
  int ps16max = 0, wmax = 0, iwmax = 0;
  uint32_t vneed = 0;
  for (int L = 0; L < NL; L++) {
    Level& lv = f->lv[L];
    const int w = lv.w, h = lv.h;
    lv.ps16 = fc::plane_stride_u16(w);
    if (lv.ps16 > ps16max) ps16max = lv.ps16;
    if (w > wmax) wmax = w;
    const int iw = L + 1 < NL ? f->lv[L + 1].w : 0;
    if (iw > iwmax) iwmax = iw;
    const size_t plane_bytes = (size_t)h * 4 * lv.ps16 + 2 * fc::MARGIN + 512;
    lv.outg = (uint8_t*)tf_alloc(plane_bytes);
    bool ok = lv.outg != nullptr;
    if (L < ND) {
      lv.outda = (uint8_t*)tf_alloc(plane_bytes);
      lv.outdb = (uint8_t*)tf_alloc(plane_bytes);
      ok = ok && lv.outda && lv.outdb;
    }
    if (L >= 1 && L < ND) {   // the coarse fields of the finer level's delta5
      lv.flatg = (uint8_t*)tf_alloc((size_t)w * h * 8 + 256);
      lv.flatda = (uint8_t*)tf_alloc((size_t)w * h * 8 + 256);
      ok = ok && lv.flatg && lv.flatda;
    }
    lv.f0 = (uint8_t*)tf_alloc(fc::chain_f0_bytes(*lv.plan[CH_G]) + 512);
    lv.beta = (uint8_t*)tf_alloc((size_t)lv.wm * lv.hm + 512);
    if (!ok || !lv.f0 || !lv.beta) { tf_flow_close(f); return TF_ERR_NOMEM; }
    if (iw && w != 2 * iw) {   // the sources' resize tables (resize_rows): column taps, and the 2x +- 1 vector table
      lv.rtx = (fc::Taps*)tf_alloc(sizeof(fc::Taps) * (size_t)w);
      lv.rxw = (int32_t*)tf_alloc(sizeof(int32_t) * (size_t)fc::near2x_table_words(w));
      if (!lv.rtx || !lv.rxw) { tf_flow_close(f); return TF_ERR_NOMEM; }
      for (int x = 0; x < w; x++) lv.rtx[x] = fc::taps(x, iw, w);
      if (!fc::near2x_table(iw, w, lv.rxw)) { free(lv.rxw); lv.rxw = nullptr; }
    }
    // VTCM layout of this level: level 0 from 0, every other level after level 0's region (so level 0's pads and mask
    // can be written while level 1's chains still read theirs: overlap0 in tf_flow_run)
    uint32_t o = L == 0 ? 0 : f->lv[0].v_end;
    auto take = [&](size_t n) { uint32_t r = o; o += (uint32_t)((n + VSLACK + 127) & ~(size_t)127); return r; };
    lv.v_prev = take(pass0_pad_bytes(w, h));
    lv.v_cur = take(pass0_pad_bytes(w, h));
    lv.v_ap = take(fc::chain_mask_bytes(*lv.plan[CH_G]));
    const bool coarse = L < ND - 1;
    lv.v_gm = take(coarse ? delta5_coarse_bytes(f->lv[L + 1].w, f->lv[L + 1].h) : 0);
    lv.v_do1 = take(coarse ? delta5_coarse_bytes(f->lv[L + 1].w, f->lv[L + 1].h) : 0);
    lv.v_end = o;
    if (o > vneed) vneed = o;
    // band scratch per chain kind and worker, zeroed: one width each, so never re-zeroed
    for (int k = 0; k < 3; k++)
      if (lv.plan[k]) {
        const size_t sb = fc::chain_scratch_bytes(w, lv.plan[k]->hd.iw);
        for (int t = 0; t < f->threads; t++) {
          lv.scr[k][t] = (uint8_t*)tf_alloc(sb);
          if (!lv.scr[k][t]) { tf_flow_close(f); return TF_ERR_NOMEM; }
        }
      }
  }
  f->ps16max = ps16max; f->wmax = wmax;
  f->taps_scr = (fc::Taps*)tf_alloc(sizeof(fc::Taps) * (size_t)(wmax + 64));
  if (!f->taps_scr) { tf_flow_close(f); return TF_ERR_NOMEM; }
  for (int t = 0; t < f->threads; t++) {   // per worker (masks of several levels may run at once)
    f->taps_w[t] = (fc::Taps*)tf_alloc(sizeof(fc::Taps) * (size_t)(wmax + 64));
    if (!f->taps_w[t]) { tf_flow_close(f); return TF_ERR_NOMEM; }
  }
  f->src_scratch_bytes = src_bytes(ps16max, wmax, iwmax);
  for (int t = 0; t < f->threads; t++) {
    f->src_scratch[t] = (uint8_t*)tf_alloc(f->src_scratch_bytes);
    if (!f->src_scratch[t]) { tf_flow_close(f); return TF_ERR_NOMEM; }
  }
  vneed += (uint32_t)f->threads * GDST_PER_WORKER * 128;   // the gather targets of every worker, at the end
  const uint32_t mb = 1u << 20;
  const bool frame = cfg[TFE_CFG_PIPELINE] == TFE_PIPE_FRAME;
  const uint32_t budget = frame ? 0 : tf_vtcm_budget(f->vtcm_cap);
  if (!frame && !budget) { tf_flow_close(f); return TF_ERR_VTCM; }
  if (!frame && vneed > budget) {
    // If the legacy flow exceeds its budget, reuse the same space for each level (disables overlap0).
    vneed = 0;
    for (int L = 0; L < NL; L++) {
      Level& lv = f->lv[L];
      uint32_t o = 0;
      auto take = [&](size_t n) { uint32_t r = o; o += (uint32_t)((n + VSLACK + 127) & ~(size_t)127); return r; };
      lv.v_prev = take(pass0_pad_bytes(lv.w, lv.h));
      lv.v_cur = take(pass0_pad_bytes(lv.w, lv.h));
      lv.v_ap = take(fc::chain_mask_bytes(*lv.plan[CH_G]));
      const bool coarse = L < ND - 1;
      lv.v_gm = take(coarse ? delta5_coarse_bytes(f->lv[L + 1].w, f->lv[L + 1].h) : 0);
      lv.v_do1 = take(coarse ? delta5_coarse_bytes(f->lv[L + 1].w, f->lv[L + 1].h) : 0);
      lv.v_end = o;
      if (o > vneed) vneed = o;
    }
    vneed += (uint32_t)f->threads * GDST_PER_WORKER * 128;
    if (vneed > budget) { tf_flow_close(f); return TF_ERR_NOMEM; }
  }
  f->vtcm_need = vneed <= 4 * mb ? 4 * mb : 8 * mb;
  if (frame) {   // its own VTCM layout, held from here to close
    const int rf = frame_open(f);
    if (rf) { tf_flow_close(f); return rf; }
    vneed = f->vtcm_need;
  }
  if (ninfo >= 12) { info[8] = f->vtcm_need; info[9] = vneed; info[10] = (int64_t)f->src_scratch_bytes; }
  *out = f;
  return 0;
}

extern "C" uint32_t tf_flow_vtcm_bytes(const tf_flow* f) { return f->vtcm_need; }

extern "C" int tf_flow_run(tf_flow* f, tf_engine* e, const uint8_t* in, int in_len, uint8_t* out, int out_len, const int* offs,
                           int noffs, int part, int64_t* st, int nst) {
  if (noffs < TFF_OFFS_N || nst < TFF_ST_N || part < 0 || part > 2) return TF_ERR_ARGS;
  for (int i = 0; i < nst; i++) st[i] = 0;
  const int Lhi = part == 2 ? 0 : NL - 1, Llo = part == 1 ? 1 : 0;   // the levels this call runs
  for (int L = 0; L < NL; L++) {
    const int64_t n = (int64_t)f->lv[L].w * f->lv[L].h * 8;
    for (int s = 0; s < 2; s++) {
      const int o = offs[s * NL + L];
      if (o < 0 || (int64_t)o + n > in_len) return TF_ERR_ARGS;
      (s ? f->cur_in : f->prev_in)[L] = in + o;
    }
  }
  for (int k = 0; k < NB; k++) {   // beta<k>: the size of level k's mask
    const int64_t n = (int64_t)f->lv[k].wm * f->lv[k].hm;
    const int o = offs[2 * NL + k];
    if (o < 0 || (int64_t)o + n > in_len) return TF_ERR_ARGS;
    f->beta_in[k] = in + o;
  }
  for (int i = 0; i < 3; i++) f->out_img[i] = nullptr;
  for (int i = 0; i < 3 && Llo == 0; i++) {   // part 1 writes no output (its output region may be empty)
    const int64_t n = (int64_t)f->lv[0].w * f->lv[0].h * 8;
    const int o = offs[2 * NL + NB + i];
    if (o < 0 || (int64_t)o + n > out_len) return TF_ERR_ARGS;
    f->out_img[i] = out + o;
  }
  prof_begin(f, st, nst);
  const uint64_t t0 = tf_ticks(), c0 = tf_pcycles();
  tf_vtcm v;
  memset(&v, 0, sizeof(v));
  v.no_clear = 1;   // the manager need not zero-fill our 4 MB at release (it is only this user's feature data)
  // debug 32768: acquire 8 MB (FRAME's size) with the same layout (experiment: does the VTCM size matter?)
  int rc = tf_vtcm_acquire(&v, (f->debug_bits & 32768) ? 8u << 20 : f->vtcm_need, 20000);
  st[TFF_ST_VTCM] = (int64_t)v.acquire_ticks;
  if (rc) { prof_end(f); return TF_ERR_VTCM; }
  f->vt = (uint8_t*)v.ptr;
  for (int L = 0; L < NL; L++) { f->lv[L].pad_prev = f->vt + f->lv[L].v_prev; f->lv[L].pad_cur = f->vt + f->lv[L].v_cur; }
  if (f->debug_bits & 8) FARF(ALWAYS, "tf_flow: run, VTCM %p (%u bytes), threads %d", f->vt, f->vtcm_need, f->threads);
  const int T = f->threads;
  int phase = 0;
  bool stopped = false;
  // level 0's pad copies and mask need nothing from level 1, and level 0's VTCM region is disjoint from the others':
  // when level 1 and level 0 run in the same call they go into level 1's chain dispatch (idle workers at its tail)
  const bool overlap0 = Llo == 0 && Lhi >= 1 && !f->stop_after && !(f->debug_bits & 32) && f->lv[1].v_prev >= f->lv[0].v_end;
  auto add_pads_mask = [&](int L) {
    const Level& lv = f->lv[L];
    add_task(f, T_MASK, L, 0, 0);
    const int prows = lv.h + 2 * PASS0_MARGIN;
    const int np = lv.h >= 64 ? T : 1;
    for (int i = 0; i < np; i++) {
      const int r0 = prows * i / np, r1 = prows * (i + 1) / np;
      add_task(f, T_PAD_PREV, L, r0, r1);
      add_task(f, T_PAD_CUR, L, r0, r1);
    }
  };
  for (int L = Lhi; L >= Llo && !rc; L--) {
    Level& lv = f->lv[L];
    if (f->stop_after && ++phase > f->stop_after) { stopped = true; break; }
    // ---- prep
    uint64_t a0 = tf_ticks();
    f->ntasks = 0;
    if (L < ND - 1) {
      add_task(f, T_COARSE_G, L, 0, 0);
      add_task(f, T_COARSE_O1, L, 0, 0);
    }
    if (!(overlap0 && L == 0)) add_pads_mask(L);
    rc = run_pool(f, e, flow_task);
    st[TFF_ST_PREP0 + L] = (int64_t)(tf_ticks() - a0);
    if (rc) break;
    if (f->stop_after && ++phase > f->stop_after) { stopped = true; break; }
    // ---- chains: the big G / GDa bands first, then Da2 and Db (then, at level 1, level 0's pads and mask)
    a0 = tf_ticks();
    f->ntasks = 0;
    const int nb = lv.h >= 32 * T ? T : lv.h >= 64 ? 2 : 1;
    const int mg = L <= 1 ? (f->debug_bits >> 8) & 3 : 0;   // experiments: G/GDa bands x (1 + mg) at levels 0-1
    for (int k = 0; k < 3; k++)
      if (lv.plan[k]) {
        const int n = k == CH_G ? nb * (1 + mg) : nb;
        for (int i = 0; i < n; i++) add_task(f, T_CHAIN, L, band_edge(i, n, lv.h), band_edge(i + 1, n, lv.h), (uint8_t)k);
      }
    if (overlap0 && L == 1) add_pads_mask(0);
    rc = run_pool(f, e, flow_task);
    st[TFF_ST_CHAIN0 + L] = (int64_t)(tf_ticks() - a0);
  }
  // level 0's outputs: a separate pass (default), or (debug bit 16) written by the chain bands themselves
  if (!rc && !stopped && Llo == 0 && f->out_img[0] && !(f->debug_bits & 16) && !flat_out0(f)) {   // skipped when flat_out0 or null out_img
    const uint64_t a0 = tf_ticks();
    f->ntasks = 0;
    const Level& l0 = f->lv[0];
    for (int which = 0; which < 3; which++)
      for (int i = 0; i < T; i++) add_task(f, T_OUT, 0, l0.h * i / T, l0.h * (i + 1) / T, (uint8_t)which);
    rc = run_pool(f, e, flow_task);
    st[TFF_ST_FINAL] = (int64_t)(tf_ticks() - a0);
  }
  if (rc == TF_ERR_HVX) st[TFF_ST_HVX_FAIL] = 1;
  f->vt = nullptr;
  tf_vtcm_release(&v);
  st[TFF_ST_VTCM] += (int64_t)v.release_ticks;
  st[TFF_ST_PCYCLES] = (int64_t)(tf_pcycles() - c0);
  st[TFF_ST_TOTAL] = (int64_t)(tf_ticks() - t0);
  prof_end(f);
  return rc;
}

extern "C" void tf_flow_close(tf_flow* f) {
  if (!f) return;
  for (int L = 0; L < NL; L++) {
    Level& lv = f->lv[L];
    free(lv.outg); free(lv.outda); free(lv.outdb); free(lv.flatg); free(lv.flatda); free(lv.f0); free(lv.beta);
    free(lv.rtx); free(lv.rxw);
    for (int k = 0; k < 3; k++) {
      free(lv.plan[k]);
      for (int t = 0; t < TF_POOL_MAX; t++) free(lv.scr[k][t]);
    }
  }
  for (int t = 0; t < TF_POOL_MAX; t++) free(f->src_scratch[t]);
  if (f->frame_mode) {
    tf_vtcm_release(&f->fv);
    free(f->al); free(f->bp); free(f->mask); free(f->pool1); free(f->s1); free(f->ptmp);
    for (int k = 0; k < NB; k++) free(f->bdense[k]);
    for (int L = 0; L < NL; L++) {
      free(f->mip_buf[L]);
      for (int k = 0; k < 3; k++) free(f->hbuf[L][k]);
    }
    free(f->gen_ctx); free(f->bac_ctx); free(f->bac_h[0]); free(f->bac_h[1]);
    free(f->bac_prev_avg[0]); free(f->bac_prev_avg[1]);
    free(f->rot_strip);
    for (int t = 0; t < TF_POOL_MAX; t++) free(f->work_ddr[t]);
    for (int k = 0; k < 3; k++) free(f->l0_ddr[k]);
    for (int s = 0; s < 2; s++) for (int L = 1; L < NL; L++) free(f->hi_ddr[s][L]);
    free(f->bac_ddr_scr); free(f->bac_w4_ddr);
  }
  free(f->ts);   // (the plans' motion pointers may point into it: the plans are freed above and never used again)
  free(f->taps_scr);
  for (int t = 0; t < TF_POOL_MAX; t++) free(f->taps_w[t]);
  free(f->blob);
  free(f);
}

namespace {

void mip_stripe_task(void* arg, int ti, int worker) {
  tf_mip::mip_rgba_stripe(*(const tf_mip::MipRgbaPlan*)arg, ti, worker);
}

void gen_worker_task(void* arg, int, int worker) {
  tf_gen::gen_worker_loop((tf_gen::GenCtx*)arg, worker);
}

struct BacBandArgV2 {
  tf_bac::BacCtxV2* ctx;
  const uint8_t* rgbg;
  const uint8_t* maxd;
  const uint8_t* prev_avg;
  uint8_t* next_avg;
  int nthreads;
  volatile int barrier_done;
  uint64_t t_mid;
};

void bac_t1_fused_task(void* arg, int ti, int worker) {
  BacBandArgV2* a = (BacBandArgV2*)arg;
  const int qh = a->ctx->qh, qw = a->ctx->qw;
  const int y0 = (qh * ti) / a->nthreads;
  const int y1 = (qh * (ti + 1)) / a->nthreads;
  for (int qy = y0; qy < y1; qy++) {
    tf_bac::bac_v2_unpack_tier1_split_qrow(
        *a->ctx,
        a->rgbg + (size_t)qy * (size_t)(qw * 4),
        a->maxd + (size_t)qy * (size_t)qw,
        a->prev_avg + (size_t)qy * (size_t)(qw * 4),
        a->next_avg + (size_t)qy * (size_t)(qw * 4), qy);
  }
  if (__atomic_add_fetch(&a->barrier_done, 1, __ATOMIC_ACQ_REL) == a->nthreads) {
    a->t_mid = tf_ticks();
  } else {
    while (__atomic_load_n(&a->barrier_done, __ATOMIC_ACQUIRE) < a->nthreads) {
      for (volatile int k = 0; k < 8; k++) {}
    }
  }
  tf_bac::bac_v2_cnn_band(*a->ctx, y0, y1, worker);
}

void bac_pool_cnn_fused_task(void* arg, int ti, int worker) {
  BacBandArgV2* a = (BacBandArgV2*)arg;
  const int qh = a->ctx->qh;
  const int y0 = (qh * ti) / a->nthreads;
  const int y1 = (qh * (ti + 1)) / a->nthreads;
  for (int qy = y0; qy < y1; qy++) tf_bac::bac_v2_pool_qrow(*a->ctx, qy);
  if (__atomic_add_fetch(&a->barrier_done, 1, __ATOMIC_ACQ_REL) == a->nthreads) {
    a->t_mid = tf_ticks();
  } else {
    while (__atomic_load_n(&a->barrier_done, __ATOMIC_ACQUIRE) < a->nthreads) {
      for (volatile int k = 0; k < 8; k++) {}
    }
  }
  tf_bac::bac_v2_cnn_band(*a->ctx, y0, y1, worker);
}

// Stage 1-2 BacterIA tasks for Tier 2 and Tier 1 are defined below (bac_pool_cnn_fused_task, bac_t1_fused_task).

int bac_ensure_state(tf_flow* f, int img_w, int img_h, bool reset) {
  if ((img_w & 3) || (img_h & 3)) return TF_ERR_ARGS;
  if (!f->bac_ctx) {
    f->bac_ctx = (tf_bac::BacCtxV2*)tf_alloc(sizeof(tf_bac::BacCtxV2));
    if (!f->bac_ctx) return TF_ERR_NOMEM;
  }
  const size_t sb = tf_bac::bac_state_bytes(img_w, img_h);
  const size_t avg_b = (size_t)(img_w >> 2) * (size_t)(img_h >> 2) * 4u + 128u;
  if (f->bac_w != img_w || f->bac_h_dim != img_h) {
    free(f->bac_h[0]); free(f->bac_h[1]);
    free(f->bac_prev_avg[0]); free(f->bac_prev_avg[1]);
    f->bac_h[0] = (uint8_t*)tf_alloc(sb);
    f->bac_h[1] = (uint8_t*)tf_alloc(sb);
    f->bac_prev_avg[0] = (uint8_t*)tf_alloc(avg_b);
    f->bac_prev_avg[1] = (uint8_t*)tf_alloc(avg_b);
    if (!f->bac_h[0] || !f->bac_h[1] || !f->bac_prev_avg[0] || !f->bac_prev_avg[1]) return TF_ERR_NOMEM;
    f->bac_w = img_w; f->bac_h_dim = img_h;
    reset = true;
  }
  if (reset) {
    memset(f->bac_h[0], 128, sb);
    memset(f->bac_h[1], 128, sb);
    memset(f->bac_prev_avg[0], 0, avg_b);
    memset(f->bac_prev_avg[1], 0, avg_b);
    f->bac_h_idx = 0;
    f->bac_avg_idx = 0;
    f->bac_w4_valid = 0;
  }
  return 0;
}

int bac_init_auto(tf_flow* f, int img_w, int img_h, const uint8_t* h_in, uint8_t* h_out,
                  uint8_t* vtcm_ptr, size_t vtcm_bytes, bool force_split) {
  if (!force_split &&
      tf_bac::bac_v2_ctx_init(*f->bac_ctx, &tf_bac::kBacRun4V2, 2, img_w, img_h, f->threads,
                              h_in, h_out, vtcm_ptr, vtcm_bytes)) {
    f->bac_w4_in_ddr = 0;
    return 0;
  }
  const size_t ddr_need = tf_bac::bac_v2_ddr_scratch_bytes(img_w, img_h, f->threads);
  if (f->bac_ddr_bytes < ddr_need) {
    free(f->bac_ddr_scr);
    f->bac_ddr_scr = (uint8_t*)tf_alloc(ddr_need);
    f->bac_ddr_bytes = f->bac_ddr_scr ? ddr_need : 0u;
    if (!f->bac_ddr_scr) return TF_ERR_NOMEM;
  }
  const size_t w4_need = tf_bac::bac_v2_w4_bytes(img_w, img_h);
  const int w4_stride = (int)tf_bac::round128((size_t)(img_w >> 2) + 64u);
  if (f->bac_w4_ddr_bytes < w4_need) {
    free(f->bac_w4_ddr);
    f->bac_w4_ddr = (uint8_t*)tf_alloc(w4_need);
    f->bac_w4_ddr_bytes = f->bac_w4_ddr ? w4_need : 0u;
    if (!f->bac_w4_ddr) return TF_ERR_NOMEM;
  }
  if (!tf_bac::bac_v2_ctx_init_split(*f->bac_ctx, &tf_bac::kBacRun4V2, 2, img_w, img_h, f->threads,
                                     h_in, h_out, vtcm_ptr, vtcm_bytes,
                                     f->bac_ddr_scr, f->bac_ddr_bytes, f->bac_w4_ddr, w4_stride)) {
    return TF_ERR_NOMEM;
  }
  f->bac_w4_in_ddr = 1;
  return 0;
}

size_t gen_ring_vtcm_need(int img_w, int ow, int threads, int R, bool bac, bool rot) {
  const int w_p64 = tf_gen::round64_i(img_w);
  const int ow_p64 = tf_gen::round64_i(ow);
  const int n_xchunks = w_p64 >> 6;
  const size_t shared = 4u * tf_gen::round128((size_t)w_p64 * 2u) + tf_gen::round128((size_t)n_xchunks * 2u) +
                        tf_gen::round128((size_t)n_xchunks) + tf_gen::round128((size_t)n_xchunks * 128u) +
                        32u * 128u + (bac ? 7u * 128u : 0u);
  const size_t vg_plane_b = tf_gen::round128((size_t)ow_p64 * 2u + 128u);
  size_t wo = 8u * vg_plane_b + 109u * 128u;
  if (bac) wo += 4u * tf_gen::round128((size_t)w_p64 + 128u);
  if (rot) wo += 16u * 128u;
  const size_t work_total = (size_t)threads * tf_gen::round128(wo);
  const size_t img_rsw = tf_gen::round128((size_t)(32 + img_w + 2) * 4u);
  const size_t db_rsw = tf_gen::round128((size_t)(ow + 2) * 4u + 128u);
  const size_t rings = 2u * tf_gen::round128((size_t)(R + 1) * img_rsw) +
                       4u * tf_gen::round128((size_t)((R >> 1) + 1) * db_rsw);
  const size_t rot_b = rot ? (size_t)32u * tf_gen::round128((size_t)img_w * 4u) : 0u;
  return 128u + shared + work_total + rings + rot_b + 1024u;
}

void gen_reach_task(void* arg, int task, int) {
  tf_gen::gen_reach_rows(*(tf_gen::GenCtx*)arg, task);
}

int frame_run_core(tf_flow* f, tf_engine* e, int ts_idx, bool gen, bool gen_only, int64_t* st, int nst) {
  const int T = f->threads;
  // debug 2048: return right after the argument checks: the call's FastRPC buffer traffic alone (no
  // work, history untouched; outputs not written)
  if (f->debug_bits & 2048) return 0;
  prof_begin(f, st, nst);
  if (f->prof) {   // the VTCM layout: kind 254 records {region, start, end} in bytes from the VTCM base
    auto lay = [&](int idx, uint32_t a, uint32_t b) { prof_put(f, 254u << 16 | (uint32_t)idx, f->prof_t0 + a, f->prof_t0 + b); };
    const int nl0 = f->vtcm_4m ? 2 : 3;
    for (int k = 0; k < nl0; k++) lay(k, f->l0_slot[k], f->l0_slot[k] + (uint32_t)pass0_pad_bytes(f->lv[0].w, f->lv[0].h));
    lay(3, f->v_gather, f->v_gather + (uint32_t)T * GDST_PER_WORKER * 128);
    for (int L = 0; L < NL; L++) lay(16 + L, f->lv[L].v_ap, f->lv[L].v_end);
    if (f->vtcm_4m) lay(4, f->v_bvt, f->v_bvt + (uint32_t)T * f->bvt_stride);
    else lay(4, f->v_work, f->v_work + (uint32_t)T * f->work_bytes);
    for (int s = 0; s < 2; s++) for (int L = 1; L < NL; L++) lay(32 + 8 * s + L, f->hi_slot[s][L], f->hi_slot[s][L] + (uint32_t)pass0_pad_bytes(f->lv[L].w, f->lv[L].h));
    for (int L = 0; L < NL; L++) prof_put(f, 253u << 16 | (uint32_t)L, f->prof_t0 + (uint32_t)f->lv[L].w, f->prof_t0 + (uint32_t)f->lv[L].h);
  }
  const uint64_t t0 = tf_ticks(), c0 = tf_pcycles();
  uint8_t* vt = f->vt;
  // ---- where frame n goes: level 0 rotates over three images (2 VTCM + 3 DDR in 4 MB mode), levels 1-6 over two
  int c = 0;
  while ((f->hist >= 1 && c == f->l0_n1) || (f->hist >= 2 && c == f->l0_n2)) c++;
  const int l0v_c = f->hist >= 1 ? 1 - f->l0v_n1 : 0;
  const int hc = f->hist >= 1 ? 1 - f->hi_n1 : 0;
  for (int i = 0; i < 4; i++) { f->load_src[i] = nullptr; f->load_dst[i] = nullptr; f->load_bytes[i] = 0; }
  f->load_hi_prev = f->load_hi_cur = -1;
  if (!f->vtcm_4m) {
    f->cur_pad[0] = vt + f->l0_slot[c];
    f->cur_pad_ddr[0] = nullptr;
    for (int L = 1; L < NL; L++) { f->cur_pad[L] = vt + f->hi_slot[hc][L]; f->cur_pad_ddr[L] = nullptr; }
  } else {
    f->cur_pad[0] = f->vtcm_4m == 1 ? (vt + f->l0_slot[l0v_c]) : nullptr;
    f->cur_pad_ddr[0] = f->l0_ddr[c];
    for (int L = 1; L < NL; L++) { f->cur_pad[L] = vt + f->hi_slot[hc][L]; f->cur_pad_ddr[L] = f->hi_ddr[hc][L]; }
  }
  ts_apply(f, ts_idx);
  const size_t l0_bytes = pass0_pad_bytes(f->lv[0].w, f->lv[0].h);
  const size_t l1_bytes = pass0_pad_bytes(f->lv[1].w, f->lv[1].h);
  if (gen_only) {   // the held pair: n = the newest frame (l0_n1, hi_n1), n-1 behind it (l0_n2, the other pyramid)
    if (!f->vtcm_4m) {
      for (int L = 0; L < NL; L++) {
        f->lv[L].pad_cur = vt + (L == 0 ? f->l0_slot[f->l0_n1] : f->hi_slot[f->hi_n1][L]);
        f->lv[L].pad_prev = vt + (L == 0 ? f->l0_slot[f->l0_n2] : f->hi_slot[1 - f->hi_n1][L]);
      }
    } else if (f->vtcm_4m == 1) {
      f->lv[0].pad_cur = vt + f->l0_slot[f->l0v_n1];
      f->lv[0].pad_prev = vt + f->l0_slot[1 - f->l0v_n1];
      for (int L = 1; L < NL; L++) {
        f->lv[L].pad_cur = vt + f->hi_slot[f->hi_n1][L];
        f->lv[L].pad_prev = vt + f->hi_slot[1 - f->hi_n1][L];
      }
      if (!(f->vtcm_valid & VTCM_V_L0)) {
        f->load_src[0] = f->l0_ddr[f->l0_n2]; f->load_dst[0] = vt + f->l0_slot[1 - f->l0v_n1]; f->load_bytes[0] = l0_bytes;
        f->load_src[1] = f->l0_ddr[f->l0_n1]; f->load_dst[1] = vt + f->l0_slot[f->l0v_n1];     f->load_bytes[1] = l0_bytes;
      }
      if (!(f->vtcm_valid & VTCM_V_HI)) {
        f->load_src[2] = f->hi_ddr[1 - f->hi_n1][1]; f->load_dst[2] = vt + f->hi_slot[1 - f->hi_n1][1]; f->load_bytes[2] = l1_bytes;
        f->load_src[3] = f->hi_ddr[f->hi_n1][1];     f->load_dst[3] = vt + f->hi_slot[f->hi_n1][1];     f->load_bytes[3] = l1_bytes;
        f->load_hi_prev = 1 - f->hi_n1; f->load_hi_cur = f->hi_n1;
      }
    } else {   // 4M-Staged: Phase 1 loads hi, Phase 2 loads L0
      f->lv[0].pad_prev = vt + f->l0_slot[0];
      f->lv[0].pad_cur = vt + f->l0_slot[1];
      for (int L = 1; L < NL; L++) {
        f->lv[L].pad_cur = vt + f->hi_slot[f->hi_n1][L];
        f->lv[L].pad_prev = vt + f->hi_slot[1 - f->hi_n1][L];
      }
      f->load_src[2] = f->hi_ddr[1 - f->hi_n1][1]; f->load_dst[2] = vt + f->hi_slot[1 - f->hi_n1][1]; f->load_bytes[2] = l1_bytes;
      f->load_src[3] = f->hi_ddr[f->hi_n1][1];     f->load_dst[3] = vt + f->hi_slot[f->hi_n1][1];     f->load_bytes[3] = l1_bytes;
      f->load_hi_prev = 1 - f->hi_n1; f->load_hi_cur = f->hi_n1;
      f->load_src[0] = f->l0_ddr[f->l0_n2]; f->load_dst[0] = vt + f->l0_slot[0]; f->load_bytes[0] = l0_bytes;
      f->load_src[1] = f->l0_ddr[f->l0_n1]; f->load_dst[1] = vt + f->l0_slot[1]; f->load_bytes[1] = l0_bytes;
    }
    for (int k = 0; k < NB; k++) f->beta_in[k] = f->bdense[k];
  } else if (gen) {
    if (!f->vtcm_4m) {
      f->n1_pad0 = vt + f->l0_slot[f->l0_n1];
      f->n2_pad0 = vt + f->l0_slot[f->hist >= 2 ? f->l0_n2 : f->l0_n1];   // the service's rule: n-2 = n-1 when not held
      for (int L = 0; L < NL; L++) {
        f->lv[L].pad_cur = f->cur_pad[L];
        f->lv[L].pad_prev = L == 0 ? f->n1_pad0 : vt + f->hi_slot[f->hi_n1][L];
      }
    } else if (f->vtcm_4m == 1) {
      f->n1_pad0 = (f->vtcm_valid & VTCM_V_L0) ? (vt + f->l0_slot[f->l0v_n1]) : f->l0_ddr[f->l0_n1];
      f->n2_pad0 = f->l0_ddr[f->hist >= 2 ? f->l0_n2 : f->l0_n1];
      f->lv[0].pad_cur = f->cur_pad[0];
      f->lv[0].pad_prev = vt + f->l0_slot[f->l0v_n1];
      for (int L = 1; L < NL; L++) {
        f->lv[L].pad_cur = f->cur_pad[L];
        f->lv[L].pad_prev = vt + f->hi_slot[f->hi_n1][L];
      }
      if (!(f->vtcm_valid & VTCM_V_L0)) {
        f->load_src[0] = f->l0_ddr[f->l0_n1]; f->load_dst[0] = vt + f->l0_slot[f->l0v_n1]; f->load_bytes[0] = l0_bytes;
      }
      if (!(f->vtcm_valid & VTCM_V_HI)) {
        f->load_src[2] = f->hi_ddr[f->hi_n1][1]; f->load_dst[2] = vt + f->hi_slot[f->hi_n1][1]; f->load_bytes[2] = l1_bytes;
        f->load_hi_prev = f->hi_n1;
      }
    } else {   // 4M-Staged: beta reads DDR; Phase 2 loads prev0 + cur0 from DDR into VTCM
      f->n1_pad0 = f->l0_ddr[f->l0_n1];
      f->n2_pad0 = f->l0_ddr[f->hist >= 2 ? f->l0_n2 : f->l0_n1];
      f->lv[0].pad_prev = vt + f->l0_slot[0];
      f->lv[0].pad_cur = vt + f->l0_slot[1];
      for (int L = 1; L < NL; L++) {
        f->lv[L].pad_cur = f->cur_pad[L];
        f->lv[L].pad_prev = vt + f->hi_slot[f->hi_n1][L];
      }
      if (!(f->vtcm_valid & VTCM_V_HI)) {
        f->load_src[2] = f->hi_ddr[f->hi_n1][1]; f->load_dst[2] = vt + f->hi_slot[f->hi_n1][1]; f->load_bytes[2] = l1_bytes;
        f->load_hi_prev = f->hi_n1;
      }
      f->load_src[0] = f->l0_ddr[f->l0_n1]; f->load_dst[0] = vt + f->l0_slot[0]; f->load_bytes[0] = l0_bytes;
      f->load_src[1] = f->l0_ddr[c];        f->load_dst[1] = vt + f->l0_slot[1]; f->load_bytes[1] = l0_bytes;
    }
    for (int k = 0; k < NB; k++) f->beta_in[k] = f->bdense[k];
  }
  int rc = 0;
  uint64_t a0 = tf_ticks();
  if (f->vtcm_4m || !(f->debug_bits & 8192) || gen_only) {   // one dispatch over the dependency graph (debug 8192: the phases, 8 MB only)
    rc = frame_graph(f, e, gen, st, gen_only);
  } else {
  // ---- alpha, level 0 (beta needs it whole)
  f->ntasks = 0;
  for (int i = 0; i < T; i++) add_task(f, FT_ALPHA, 0, f->lv[0].h * i / T, f->lv[0].h * (i + 1) / T);
  rc = run_pool(f, e, frame_task);
  st[TFR_ST_ALPHA0] = (int64_t)(tf_ticks() - a0);
  // ---- beta bands and alpha levels 1-6, one pool (the biggest pieces first)
  if (!rc) {
    a0 = tf_ticks();
    f->ntasks = 0;
    if (gen) for (int i = 0; i < T; i++) add_task(f, FT_BETA, 0, f->lv[0].h * i / T, f->lv[0].h * (i + 1) / T);
    for (int L = 1; L < NL; L++) {
      const int h = f->lv[L].h, nb = L == 1 ? 2 : 1;
      for (int i = 0; i < nb; i++) add_task(f, FT_ALPHA, L, h * i / nb, h * (i + 1) / nb);
    }
    rc = run_pool(f, e, frame_task);
    st[TFR_ST_PRE] = (int64_t)(tf_ticks() - a0);
  }
  // ---- the pools: beta1 (and the dense beta0 / beta1) by rows, then beta2..5 and the optional mask outputs
  if (!rc && gen) {
    a0 = tf_ticks();
    f->ntasks = 0;
    const int h1 = f->lv[0].h / 2;
    for (int i = 0; i < T; i++) add_task(f, FT_POOL1, 0, h1 * i / T, h1 * (i + 1) / T);
    rc = run_pool(f, e, frame_task);
    if (!rc) {
      f->ntasks = 0;
      add_task(f, FT_POOLREST, 0, 0, 0);
      rc = run_pool(f, e, frame_task);
    }
    st[TFR_ST_POOLS] = (int64_t)(tf_ticks() - a0);
  }
  // ---- gamma / delta (n-1, n): the chains on the engine's pyramids (no pad copies)
  for (int L = NL - 1; L >= 0 && gen && !rc; L--) {
    Level& lv = f->lv[L];
    a0 = tf_ticks();
    f->ntasks = 0;
    if (L < ND - 1) {
      add_task(f, T_COARSE_G, L, 0, 0);
      add_task(f, T_COARSE_O1, L, 0, 0);
    }
    if (L != 0) add_task(f, T_MASK, L, 0, 0);   // level 0's mask goes into level 1's chain dispatch
    rc = run_pool(f, e, frame_task);
    st[TFF_ST_PREP0 + L] = (int64_t)(tf_ticks() - a0);
    if (rc) break;
    a0 = tf_ticks();
    f->ntasks = 0;
    const int nb = lv.h >= 32 * T ? T : lv.h >= 64 ? 2 : 1;
    for (int k = 0; k < 3; k++)
      if (lv.plan[k])
        for (int i = 0; i < nb; i++) add_task(f, T_CHAIN, L, band_edge(i, nb, lv.h), band_edge(i + 1, nb, lv.h), (uint8_t)k);
    if (L == 1) add_task(f, T_MASK, 0, 0, 0);
    rc = run_pool(f, e, frame_task);
    st[TFF_ST_CHAIN0 + L] = (int64_t)(tf_ticks() - a0);
  }
  }   // phases (debug 8192)
  if (!rc && gen && f->out_img[0] && !flat_out0(f)) {   // the outputs as a separate pass (half floats; skipped when out_img is null)
    a0 = tf_ticks();
    f->ntasks = 0;
    const Level& l0 = f->lv[0];
    for (int which = 0; which < 3; which++)
      for (int i = 0; i < T; i++) add_task(f, T_OUT, 0, l0.h * i / T, l0.h * (i + 1) / T, (uint8_t)which);
    rc = run_pool(f, e, frame_task);
    st[TFF_ST_FINAL] = (int64_t)(tf_ticks() - a0);
  }
  if (rc == TF_ERR_HVX) st[TFF_ST_HVX_FAIL] = 1;
  if (!rc && !gen_only) {   // frame n joins the history (a TFR_GEN_ONLY call added no frame)
    f->l0_n2 = f->l0_n1; f->l0_n1 = c; f->l0v_n1 = l0v_c; f->hi_n1 = hc;
    f->hist = f->hist >= 2 ? 2 : f->hist + 1;
  } else if (rc) {
    f->hist = 0;   // a failed call leaves no usable history
    f->vtcm_valid = 0;
  }
  if (!rc && f->vtcm_4m) {
    if (f->vtcm_4m == 1) {
      f->vtcm_valid = gen ? (uint8_t)(VTCM_V_L0 | VTCM_V_HI | VTCM_V_AP0 | (f->vtcm_co0_ovl ? 0 : VTCM_V_APHI))
                          : (uint8_t)(VTCM_V_L0 | VTCM_V_HI);
    } else {
      f->vtcm_valid = gen ? 0 : VTCM_V_HI;
    }
  }
  f->gen_ready = gen && !rc;   // the pair a TFR_GEN_ONLY call may use: the one this call generated for (or held)
  st[TFR_ST_RAN] = gen && !rc;
  st[TFR_ST_HISTORY] = f->hist;
  st[TFR_ST_TSTEP] = gen && !rc ? (int64_t)(ts_idx >= 0 ? (f->ts->num[ts_idx] << 8 | f->ts->den[ts_idx]) : 0x0102) : 0;
  st[TFF_ST_PCYCLES] = (int64_t)(tf_pcycles() - c0);
  st[TFF_ST_TOTAL] = (int64_t)(tf_ticks() - t0);
  prof_end(f);
  return rc;
}

}  // namespace

// ---------------------------------------------------------------- TFE_PIPE_FRAME run
extern "C" int tf_flow_run_frame(tf_flow* f, tf_engine* e, const uint8_t* in, int in_len, uint8_t* out, int out_len,
                                 const int* offs, int noffs, int flags, int64_t* st, int nst) {
  if (!f->frame_mode || noffs < TFR_OFFS_N || nst < TFF_ST_N) return TF_ERR_ARGS;
  for (int i = 0; i < nst; i++) st[i] = 0;
  // ---- the call's images (a TFR_GEN_ONLY call reads no mip: its input region may be anything, as small as the caller likes)
  for (int L = 0; L < NL && !(flags & TFR_GEN_ONLY); L++) {
    const int64_t n = (int64_t)f->al[L].h0 * f->al[L].w0;
    if (offs[L] < 0 || (int64_t)offs[L] + n > in_len) return TF_ERR_ARGS;
    f->mip[L] = in + offs[L];
  }
  // the generated frame's timestamp (TFR_TS) and TFR_GEN_ONLY, both refused before anything changes
  uint32_t ts_num, ts_den;
  ts_from_flags(flags, ts_num, ts_den);
  const int ts_idx = ts_find(f->ts, ts_num, ts_den);
  if (ts_idx == -2) return TF_ERR_ARGS;
  const bool gen_only = (flags & TFR_GEN_ONLY) != 0;
  if (gen_only && (flags & (TFR_RESET | TFR_ALPHA_ONLY))) return TF_ERR_ARGS;
  if (gen_only && (!f->gen_ready || f->hist < 2)) return TF_ERR_STATE;
  if (flags & TFR_RESET) { f->hist = 0; f->vtcm_valid = 0; }
  const bool alpha_only = (flags & TFR_ALPHA_ONLY) != 0;
  const bool gen = gen_only || (!alpha_only && f->hist >= 1);
  for (int i = 0; i < 3; i++) {
    f->out_img[i] = nullptr;
    if (!gen) continue;
    const int64_t n = (int64_t)f->lv[0].w * f->lv[0].h * 8;
    const int o = offs[7 + i];
    if (o < 0 || (int64_t)o + n > out_len) return TF_ERR_ARGS;
    f->out_img[i] = out + o;
  }
  for (int L = 0; L < NL; L++)
    for (int s = 0; s < 2; s++) {
      const int o = offs[10 + 2 * L + s];
      f->half[L][s] = nullptr;
      if (o < 0 || gen_only) continue;   // (gen_only: no alpha, so no halves)
      if ((int64_t)o + (int64_t)f->lv[L].w * f->lv[L].h * 4 > out_len) return TF_ERR_ARGS;
      f->half[L][s] = out + o;
    }
  for (int k = 0; k < NB; k++) {
    const int o = offs[24 + k];
    f->mask_out[k] = nullptr;
    if (o < 0 || !gen || gen_only) continue;   // (gen_only: the pools do not run, so no mask copies)
    if ((int64_t)o + (int64_t)f->lv[k].wm * f->lv[k].hm > out_len) return TF_ERR_ARGS;
    f->mask_out[k] = out + o;
  }
  return frame_run_core(f, e, ts_idx, gen, gen_only, st, nst);
}

struct RotCurArg {
  const uint8_t* src;
  int src_stride;
  uint8_t* dst;
  int dst_stride;
  int img_w, img_h, rot, n_tasks;
  bool flush_rows;
};

static void rot_cur_task(void* arg, int task, int worker) {
  (void)worker;
  const RotCurArg* a = (const RotCurArg*)arg;
  int x0 = 0, x1 = 0;
  tf_rot::rot_x_slab(task, a->n_tasks, a->img_w, x0, x1);
  tf_rot::rot_rgba_full_slab(a->src, a->src_stride, a->img_w, a->img_h,
                             a->dst, a->dst_stride, a->rot, x0, x1, a->flush_rows);
}

// ---------------------------------------------------------------- TFE_PIPE_FRAME Tier 2 run (mipmaps + flow + generate)
extern "C" int tf_flow_run_frame_gen(tf_flow* f, tf_engine* e,
                                     const uint8_t* prev, int prev_stride,
                                     const uint8_t* cur, int cur_stride,
                                     uint8_t* out, int out_stride,
                                     int img_w, int img_h, uint32_t ris_f32,
                                     int flags, int64_t* st, int nst) {
  return tf_flow_run_frame_gen_ex(f, e, prev, prev_stride, cur, cur_stride, out, out_stride,
                                  img_w, img_h, ris_f32, flags, 0, nullptr, 0, st, nst, nullptr);
}

extern "C" int tf_flow_run_frame_gen_ex(tf_flow* f, tf_engine* e,
                                        const uint8_t* prev, int prev_stride,
                                        const uint8_t* cur, int cur_stride,
                                        uint8_t* out, int out_stride,
                                        int img_w, int img_h, uint32_t ris_f32,
                                        int flags, int out_rot,
                                        uint8_t* real_rot, int real_rot_stride,
                                        int64_t* st, int nst, int* out_flushed_mask) {
  if (out_flushed_mask) *out_flushed_mask = 0;
  if (!f->frame_mode || nst < TFF_ST_N) return TF_ERR_ARGS;
  if (img_w < 1 || img_w > 8192 || img_h < 1 || img_h > 8192) return TF_ERR_ARGS;
  if (out_rot != 0 && out_rot != 1 && out_rot != 3) return TF_ERR_ARGS;
  for (int i = 0; i < nst; i++) st[i] = 0;

  const bool do_mip = (flags & TFG_DO_MIPMAPS) != 0;
  const bool do_gen = (flags & TFG_DO_GENERATE) != 0;
  const bool gen_only = (flags & TFR_GEN_ONLY) != 0;
  const bool do_bac = (flags & TFG_DO_BACTERIA) != 0;
  const bool bac_t1 = (flags & TFG_BAC_TIER1_ONLY) != 0;

  if (bac_t1) {
    const uint64_t t_all0 = tf_ticks(), c_all0 = tf_pcycles();
    const bool reset = (flags & TFR_RESET) != 0;
    int rc = bac_ensure_state(f, img_w, img_h, reset);
    if (rc) return rc;
    uint8_t* h_in = f->bac_h[f->bac_h_idx];
    uint8_t* h_out = f->bac_h[f->bac_h_idx ^ 1];
    // On 4 MB VTCM, use transient v_gather (~28-167 KB) + split DDR scratch so persistent flow history stays intact.
    uint8_t* b_vt = f->vtcm_4m ? (f->vt + f->v_gather) : (f->vt + f->gen_vtcm_off);
    const size_t b_vb = f->vtcm_4m ? ((size_t)f->threads * GDST_PER_WORKER * 128u) : (size_t)f->gen_vtcm_bytes;
    rc = bac_init_auto(f, img_w, img_h, h_in, h_out, b_vt, b_vb, f->vtcm_4m != 0);
    if (rc) return rc;
    f->bac_ctx->w4_dst = out;
    f->bac_ctx->w4_stride = out_stride;
    const size_t rgbg_b = (size_t)f->bac_ctx->qw * (size_t)f->bac_ctx->qh * 4u;
    BacBandArgV2 ba = {f->bac_ctx, cur, cur + rgbg_b,
                       f->bac_prev_avg[f->bac_avg_idx], f->bac_prev_avg[f->bac_avg_idx ^ 1],
                       f->threads, 0, 0};
    const uint64_t p0 = tf_ticks();
    rc = tf_pool_run(&e->pool, bac_t1_fused_task, &ba, f->threads);
    const uint64_t p1 = tf_ticks();
    if (!rc && ba.t_mid >= p0) {
      st[TFG_ST_BAC_POOL] = (int64_t)(ba.t_mid - p0);
      st[TFG_ST_BAC_CNN]  = (int64_t)(p1 - ba.t_mid);
    }
    if (!rc) { f->bac_h_idx ^= 1; f->bac_avg_idx ^= 1; f->bac_was_on = 1; }
    st[TFR_ST_RAN] = rc ? 0 : 1;
    st[TFF_ST_PCYCLES] = (int64_t)(tf_pcycles() - c_all0);
    st[TFF_ST_TOTAL] = (int64_t)(tf_ticks() - t_all0);
    return rc;
  }

  if (gen_only && (flags & (TFR_RESET | TFR_ALPHA_ONLY | TFG_DO_MIPMAPS))) return TF_ERR_ARGS;
  if (!gen_only && !do_mip) return TF_ERR_ARGS;
  if (gen_only && (!f->gen_ready || f->hist < 2)) return TF_ERR_STATE;
  if ((do_mip || do_gen) && (!cur || cur_stride < img_w * 4)) return TF_ERR_ARGS;
  const int min_out_stride = out_rot ? (img_h * 4) : (img_w * 4);
  if (do_gen && (!prev || prev_stride < img_w * 4 || !out || out_stride < min_out_stride)) return TF_ERR_ARGS;
  if (out_rot && real_rot && real_rot_stride < img_h * 4) return TF_ERR_ARGS;

  uint32_t ts_num, ts_den;
  ts_from_flags(flags, ts_num, ts_den);
  const int ts_idx = ts_find(f->ts, ts_num, ts_den);
  if (ts_idx == -2) return TF_ERR_ARGS;

  float ris = 0.0f;
  if (ris_f32 == 0) ris = (float)img_w / (float)f->W;
  else memcpy(&ris, &ris_f32, 4);
  if (!(ris > 0.0f && ris < 64.0f)) return TF_ERR_ARGS;

  if (do_mip && !f->mip_buf_ready) {
    for (int L = 0; L < NL; L++) {
      const size_t bytes = (size_t)f->al[L].h0 * (size_t)f->al[L].w0;
      f->mip_buf[L] = (uint8_t*)tf_alloc(bytes > 0 ? bytes : 16);
      if (!f->mip_buf[L]) {
        for (int k = 0; k < L; k++) { free(f->mip_buf[k]); f->mip_buf[k] = nullptr; }
        return TF_ERR_NOMEM;
      }
    }
    f->mip_buf_ready = 1;
  }
  if (do_gen && !f->gen_ctx) {
    f->gen_ctx = (tf_gen::GenCtx*)tf_alloc(sizeof(tf_gen::GenCtx));
    if (!f->gen_ctx) return TF_ERR_NOMEM;
  }

  const uint64_t t_all0 = tf_ticks(), c_all0 = tf_pcycles();
  int rc = 0;

  if (do_mip) {
    f->bac_w4_valid = 0;
    const uint64_t m0 = tf_ticks();
    tf_mip::MipRgbaPlan mp;
    uint8_t* mip_vt = f->vt + f->gen_vtcm_off;
    size_t mip_vb = f->gen_vtcm_bytes;
    if (f->vtcm_4m) {
      const int fast11 = (f->W == img_w && f->H == img_h && ris > 0.99999f && ris < 1.00001f) ? 1 : 0;
      const size_t mip_need = tf_mip::mip_rgba_scratch_bytes(img_w, f->W, fast11, f->threads);
      if (!f->vtcm_valid || f->gen_vtcm_off == 0 || f->gen_vtcm_bytes < mip_need) {
        f->vtcm_valid = 0;
        mip_vt = f->vt;
        mip_vb = f->vtcm_need;
      }
    }
    if (!tf_mip::mip_rgba_plan_init(mp, cur, cur_stride, img_w, img_h, f->W, f->H, ris, f->mip_buf,
                                    mip_vt, mip_vb, f->threads)) {
      return TF_ERR_NOMEM;
    }
    rc = tf_pool_run(&e->pool, mip_stripe_task, &mp, mp.n_stripes);
    if (!rc && out_rot && real_rot) {
      const int max_t = (img_w + 31) >> 5;
      const int n_rt = f->threads < max_t ? f->threads : (max_t > 0 ? max_t : 1);
      const bool flush_real = (out_flushed_mask != nullptr) &&
                              ((real_rot_stride & 63) == 0) && (((uintptr_t)real_rot & 63u) == 0u);
      RotCurArg ra = {cur, cur_stride, real_rot, real_rot_stride, img_w, img_h, out_rot, n_rt, flush_real};
      rc = tf_pool_run(&e->pool, rot_cur_task, &ra, n_rt);
#ifdef __hexagon__
      if (!rc && flush_real && out_flushed_mask) *out_flushed_mask |= 2;
#endif
    }
    st[TFG_ST_MIP_TICKS] = (int64_t)(tf_ticks() - m0);
    if (rc) {
      if (rc == TF_ERR_HVX) st[TFF_ST_HVX_FAIL] = 1;
      st[TFF_ST_PCYCLES] = (int64_t)(tf_pcycles() - c_all0);
      st[TFF_ST_TOTAL] = (int64_t)(tf_ticks() - t_all0);
      return rc;
    }
  }

  if (flags & TFR_RESET) {
    f->hist = 0;
    f->vtcm_valid = 0;
    f->bac_was_on = 0;
    if (do_bac) bac_ensure_state(f, img_w, img_h, true);
  }
  const bool alpha_only = (flags & TFR_ALPHA_ONLY) != 0;
  const bool gen = gen_only || (!alpha_only && f->hist >= 1);
  for (int L = 0; L < NL && !gen_only; L++) f->mip[L] = f->mip_buf[L];
  for (int i = 0; i < 3; i++) f->out_img[i] = nullptr;
  for (int L = 0; L < NL; L++) { f->half[L][0] = nullptr; f->half[L][1] = nullptr; }
  for (int k = 0; k < NB; k++) f->mask_out[k] = nullptr;

  bool bac_ready = false;
  bool bac_need_seq = false;
  f->bac_in_dag = 0;
  if (do_gen && do_bac && gen) {
    if (gen_only && f->bac_w4_valid && f->bac_w == img_w && f->bac_h_dim == img_h) {
      bac_ready = true;
    } else {
      const bool bac_reset = ((flags & TFR_RESET) != 0) || (!gen_only && !f->bac_was_on);
      rc = bac_ensure_state(f, img_w, img_h, bac_reset);
      if (rc) return rc;
      uint8_t* h_in = f->bac_h[f->bac_h_idx];
      uint8_t* h_out = f->bac_h[f->bac_h_idx ^ 1];
      const uint32_t dag_free = f->flow_vtcm_end < f->vtcm_need ? (f->vtcm_need - f->flow_vtcm_end) : 0u;
      if (!f->vtcm_4m && (f->debug_bits & 8192) &&
          tf_bac::bac_v2_ctx_init(*f->bac_ctx, &tf_bac::kBacRun4V2, 2, img_w, img_h, f->threads,
                                  h_in, h_out, f->vt + f->flow_vtcm_end, dag_free)) {
        f->bac_ctx->prev = prev; f->bac_ctx->prev_stride = prev_stride;
        f->bac_ctx->cur  = cur;  f->bac_ctx->cur_stride  = cur_stride;
        f->bac_in_dag = 1;
      } else {
        bac_need_seq = true;
      }
    }
  } else if (!do_bac && !gen_only) {
    f->bac_was_on = 0;
    f->bac_w4_valid = 0;
  }

  const int64_t save_mip = st[TFG_ST_MIP_TICKS];
  const uint64_t f0 = tf_ticks();
  rc = frame_run_core(f, e, ts_idx, gen, gen_only, st, nst);
  const int64_t flow_wall = (int64_t)(tf_ticks() - f0);
  const bool did_bac_dag = (f->bac_in_dag != 0);
  f->bac_in_dag = 0;
  st[TFG_ST_MIP_TICKS] = save_mip;
  st[TFG_ST_FLOW_TICKS] = flow_wall;
  if (rc) {
    st[TFF_ST_PCYCLES] = (int64_t)(tf_pcycles() - c_all0);
    st[TFF_ST_TOTAL] = (int64_t)(tf_ticks() - t_all0);
    return rc;
  }
  if (did_bac_dag) {
    bac_ready = true;
    f->bac_w4_valid = 1;
    f->bac_was_on = 1;
    if (!gen_only) f->bac_h_idx ^= 1;
  } else if (bac_need_seq && st[TFR_ST_RAN]) {
    uint8_t* h_in = f->bac_h[f->bac_h_idx];
    uint8_t* h_out = f->bac_h[f->bac_h_idx ^ 1];
    // On 4 MB VTCM, use transient v_gather (~28-167 KB) + split DDR scratch + DDR w4 so persistent history stays intact
    // and w4 survives TFR_GEN_ONLY even when Stage 3 reclaims the full 4 MB VTCM.
    uint8_t* b_vt = f->vtcm_4m ? (f->vt + f->v_gather) : (f->vt + f->gen_vtcm_off);
    const size_t b_vb = f->vtcm_4m ? ((size_t)f->threads * GDST_PER_WORKER * 128u) : (size_t)f->gen_vtcm_bytes;
    rc = bac_init_auto(f, img_w, img_h, h_in, h_out, b_vt, b_vb, f->vtcm_4m != 0);
    if (rc) return rc;
    f->bac_ctx->prev = prev; f->bac_ctx->prev_stride = prev_stride;
    f->bac_ctx->cur  = cur;  f->bac_ctx->cur_stride  = cur_stride;
    BacBandArgV2 ba = {f->bac_ctx, nullptr, nullptr, nullptr, nullptr, f->threads, 0, 0};
    const uint64_t p0 = tf_ticks();
    rc = tf_pool_run(&e->pool, bac_pool_cnn_fused_task, &ba, f->threads);
    const uint64_t p1 = tf_ticks();
    if (!rc && ba.t_mid >= p0) {
      st[TFG_ST_BAC_POOL] = (int64_t)(ba.t_mid - p0);
      st[TFG_ST_BAC_CNN]  = (int64_t)(p1 - ba.t_mid);
    }
    if (rc) {
      st[TFF_ST_PCYCLES] = (int64_t)(tf_pcycles() - c_all0);
      st[TFF_ST_TOTAL] = (int64_t)(tf_ticks() - t_all0);
      return rc;
    }
    bac_ready = true;
    f->bac_w4_valid = 1;
    f->bac_was_on = 1;
    if (!gen_only) f->bac_h_idx ^= 1;
  } else if (!do_bac) {
    f->bac_w4_valid = 0;
  }

  if (do_gen && st[TFR_ST_RAN]) {
    const uint64_t g0 = tf_ticks();
    const float t = (ts_den == 0) ? 0.5f : ((float)ts_num / (float)ts_den);
    const Level& l0 = f->lv[0];
    const size_t w4_res = bac_ready ? f->bac_ctx->w4_reserve_bytes : 0u;
    uint8_t* gen_vt = f->vt + f->gen_vtcm_off;
    size_t gen_vtcm_avail = (f->gen_vtcm_bytes > w4_res) ? (f->gen_vtcm_bytes - w4_res) : 0u;
    if (f->vtcm_4m) {
      const size_t full_avail = (f->vtcm_need > w4_res) ? (f->vtcm_need - w4_res) : 0u;
      const size_t need_r128 = gen_ring_vtcm_need(img_w, l0.w, f->threads, 128, bac_ready, out_rot != 0);
      const size_t need_r64 = gen_ring_vtcm_need(img_w, l0.w, f->threads, 64, bac_ready, out_rot != 0);
      // Stay in the disjoint tail only if it matches the ring tier (R=128) achievable in the full 4 MB VTCM.
      const size_t tail_need = (full_avail >= need_r128) ? need_r128 : need_r64;
      if (f->vtcm_4m != 1 || f->gen_vtcm_off == 0 || gen_vtcm_avail < tail_need) {
        // Reclaim the full 4 MB VTCM for Stage 3 so 1080p/1440p run at R=128 and 4K at R=64.
        // Next flow call reloads prev (and cur on gen_only) from DDR backing stores.
        f->vtcm_valid = 0;
        gen_vt = f->vt;
        gen_vtcm_avail = full_avail;
      }
    }
    int rot_strip_stride = 0;
    if (out_rot) {
      rot_strip_stride = (int)tf_gen::round128((size_t)img_w * 4u);
      // Worst-case core_h is 128 rows (typically 48 at 720p, 24 at 1080p); allocate conservatively for max strip
      const size_t need_b = (size_t)128u * (size_t)rot_strip_stride;
      if (f->rot_strip_bytes < need_b) {
        free(f->rot_strip);
        f->rot_strip = (uint8_t*)tf_alloc(need_b);
        f->rot_strip_bytes = f->rot_strip ? need_b : 0u;
        if (!f->rot_strip) return TF_ERR_NOMEM;
      }
    }
    // the motion scan for the generate stage's windows (none, or a failed run: the windows stay centred)
    const int n_reach = tf_gen::gen_reach_begin(*f->gen_ctx, l0.outg + fc::MARGIN, l0.outda + fc::MARGIN,
                                                l0.w, l0.h, l0.ps16, t);
    if (n_reach > 0 && tf_pool_run(&e->pool, gen_reach_task, f->gen_ctx, n_reach) == 0) f->gen_ctx->rch.valid = 1;
    if (!tf_gen::gen_ctx_init(*f->gen_ctx, prev, prev_stride, cur, cur_stride, out, out_stride, img_w, img_h,
                              l0.outg + fc::MARGIN, l0.outda + fc::MARGIN, l0.outdb + fc::MARGIN,
                              l0.w, l0.h, l0.ps16, t, ris,
                              gen_vt, gen_vtcm_avail, f->threads,
                              bac_ready ? f->bac_ctx->w4_vtcm : nullptr,
                              bac_ready ? f->bac_ctx->w4_vstride : 0,
                              bac_ready ? tf_bac::kBacRun4V2.exp_lut : nullptr,
                              out_rot, out_rot ? f->rot_strip : nullptr, rot_strip_stride,
                              out_flushed_mask != nullptr ? 1 : 0)) {
      return TF_ERR_NOMEM;
    }
    rc = tf_pool_run(&e->pool, gen_worker_task, f->gen_ctx, f->threads);
    st[TFG_ST_GEN_TICKS] = (int64_t)(tf_ticks() - g0);
    if (rc == TF_ERR_HVX) st[TFF_ST_HVX_FAIL] = 1;
    if (!rc && f->gen_ctx->flush_out && out_flushed_mask) *out_flushed_mask |= 1;
  }

  st[TFF_ST_PCYCLES] = (int64_t)(tf_pcycles() - c_all0);
  st[TFF_ST_TOTAL] = (int64_t)(tf_ticks() - t_all0);
  return rc;
}

// The licence line is at the end, so the line numbers this file's logging passes stay as they were.
// SPDX-License-Identifier: GPL-3.0-or-later
