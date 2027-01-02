// SPDX-License-Identifier: GPL-3.0-or-later
// The engine's call ABI shared by the DSP library and its Android callers (eopen cfg ints, erun stats).
#pragma once

// eopen cfg (ints)
enum {
  TFE_CFG_VERSION = 0,      // 1
  TFE_CFG_PIPELINE,         // which pipeline (TFE_PIPE_*)
  TFE_CFG_W, TFE_CFG_H, TFE_CFG_C,   // input plane width, height, plane count
  TFE_CFG_THREADS,          // workers (1..8)
  TFE_CFG_HOLD_HVX,         // 1: workers hold HVX for the engine's lifetime, 0: per run
  TFE_CFG_VTCM_BYTES,       // FLOW / FRAME: VTCM cap in bytes (0 = auto). UPSAMPLE2X: bytes to acquire (0 = none).
  TFE_CFG_BAND_ROWS,        // rows per task (0 = automatic)
  TFE_CFG_POWER,            // power mode to vote at open (0 none, 1 service setup)
  TFE_CFG_VTCM_PER_RUN,     // 1: acquire VTCM at the start of every run and release it at the end
  TFE_CFG_OUT_F16,          // TFE_PIPE_FLOW: 0 = outputs as U16 codes, 1 = as IEEE half floats (px, logits)
  TFE_CFG_N
};

enum {
  TFE_PIPE_UPSAMPLE2X = 1,  // example: bilinear x2 upsample (half-pixel, clamped), planar U8, C planes
  TFE_PIPE_FLOW = 2,        // LSFG gamma + delta for one frame pair (tf_flow.cpp); blob = flow_params.bin
  TFE_PIPE_FRAME = 3,       // one GAME frame: alpha (7 levels) + beta + gamma/delta (n-1, n) in one call, the
                            // engine owning the frame history; blob = frame_params.bin (flow_params + alpha/beta records)
};

// TFE_PIPE_FRAME run: thorflow_frun(inp, outp, offs, flags, stats) with offs (int32 bytes, TFR_OFFS_N):
//   [0..6]   mip<l> of the new frame n (U8, 1 channel, (H >> l) rows of (W >> l) bytes), relative to inp
//   [7..9]   gamma motion, delta out1, delta out2 of level 0 (flat NHWC, 4 channels x 2 bytes), relative to outp
//   [10..23] optional: the alpha halves feat<l>a, feat<l>b (l = 0..6, a then b per level: NHWC 4 channels), or -1
//   [24..29] optional: beta0..5 (U8, the mask sizes of the parameter file), or -1
// flags (frun's `part`): TFR_RESET = the frame does not follow the previous call's (the history is dropped); TFR_ALPHA_ONLY
// = pre-roll: alpha only (no beta, no gamma/delta, no motion written). gamma/delta run (and the motion images are written)
// when the engine holds frame n-1: stats[TFR_ST_RAN] = 1. Beta uses n-2 = n-1 when n-2 is not held (as the service did).
// [timestamps, x3 / x4] TFR_GEN_ONLY = gamma/delta again on the pair the previous call generated for (frames n-1, n),
// at another timestamp: no alpha, no beta, no history change, no mip read (inp and offs[0..6] are not looked at; until
// they had to be the frame's mips), halves and masks not written. Valid only right after a call that generated
// (stats[TFR_ST_RAN] = 1) or after another TFR_GEN_ONLY call; else TF_ERR_STATE. TFR_TS(num, den) = its timestamp num / den
// (0 < num < den < 256, matched by value against the parameter file's TAG_TSTEP records; den 0 = the file's own T = 1/2);
// a timestamp the file has no record for is refused (TF_ERR_ARGS) before anything runs. Shape of a game frame at x3:
//   flags = TFR_TS(1, 3) (the frame call: alpha, beta, gamma/delta at 1/3), then TFR_GEN_ONLY | TFR_TS(2, 3).
#define TFR_OFFS_N 30
enum { TFR_RESET = 1, TFR_ALPHA_ONLY = 2, TFR_GEN_ONLY = 4 };
#define TFR_TS(num, den) ((int)(((unsigned)(num) & 255u) << 8 | ((unsigned)(den) & 255u) << 16))
enum {   // TFE_PIPE_FRAME stats beyond the TFF_ST_* ones (TFF_ST_TOTAL, _VTCM (0 here: held), _FINAL, _PREP0.., _CHAIN0..)
  TFR_ST_ALPHA0 = 24,       // alpha level 0 (all workers)
  TFR_ST_PRE,               // beta + alpha levels 1..6 (one task pool)
  TFR_ST_POOLS,             // beta1..5 and the masks' copies
  TFR_ST_RAN,               // 1: gamma/delta ran and the motion images were written
  TFR_ST_HISTORY,           // frames held after the call (0..3)
  TFR_ST_IDLE,              // 29: worker time not spent in tasks (workers x the graph's wall - task time)
  TFR_ST_TASKS,             // 30: tasks in the call's graph
  TFR_ST_TSTEP,             // [timestamps] 31: num << 8 | den of the timestamp the call computed (0x0102 = 1/2), 0 if none ran
};
// the frame call runs as ONE dependency graph: alpha, beta, pools and the levels' chains overlap. TFR_ST_ALPHA0,
// _PRE, _POOLS, TFF_ST_PREP0 + L and TFF_ST_CHAIN0 + L are then each phase's span (first task start to last task end),
// so they overlap and no longer add up to TFF_ST_TOTAL.

// optional task timeline (TFE_PIPE_FRAME and TFE_PIPE_FLOW): a caller that passes MORE than TFF_ST_N stats gets,
// from index TFR_PROF_BASE, the number of records n, then n records of 3 int64 each: {id, start, end}, start / end in
// 19.2 MHz ticks from the start of the run. id = dispatch << 24 | kind << 16 | level << 8 | which << 4 | worker
// (worker 15 = the calling thread's own record of a whole dispatch, kind 255). Records past the stats' end are dropped.
// TFF_ST_N-sized callers (the server) are unaffected.
#define TFR_PROF_BASE 32
#define TFR_PROF_N 1024           // stats a profiling caller passes (thorflow_client: tfc_frame_n)

// TFE_PIPE_FLOW run: thorflow_frun(inp, outp, offs, stats). offs (int32, bytes): [0..6] prev pyramid levels 0-6,
// [7..13] cur levels 0-6 (flat NHWC U8, 8 channels, w*8 bytes per row), [14..19] beta 0-5 (U8, wm bytes per row), all
// relative to inp; [20..22] gamma motion, delta out1, delta out2 of level 0 (flat NHWC, 4 channels x 2 bytes) relative
// to outp. Every image must lie inside its buffer; no alignment is required.
#define TFF_OFFS_N 23

// TFE_PIPE_FLOW stats (int64, 19.2 MHz ticks unless noted)
enum {
  TFF_ST_TOTAL = 0,         // the whole run on the DSP
  TFF_ST_VTCM,              // VTCM acquire + release
  TFF_ST_FINAL,             // level 0's outputs: planar -> flat (or f16)
  TFF_ST_HVX_FAIL,
  TFF_ST_PCYCLES,
  TFG_ST_CACHE_TICKS = 5,   // Tier 1/2 fd cache invalidate + flush ticks
  TFG_ST_MIP_TICKS   = 6,   // Tier 2 HVX mipmaps ticks
  TFG_ST_GEN_TICKS   = 7,   // Tier 2 HVX generate ticks
  TFF_ST_PREP0 = 8,         // per level L: + L. Pad copies of prev/cur into VTCM, mask, coarse fields
  TFF_ST_CHAIN0 = 16,       // per level L: + L. The chains (G / GDa / Da2 / Db bands)
  TFF_ST_N = 32
};

// Tier 2 unified mipmaps + flow + generate (thorflow_frame_gen_fd) args and flags
enum {
  TFG_ARG_FLAGS = 0,       // TFR_RESET|TFR_ALPHA_ONLY|TFR_GEN_ONLY|TFR_TS(n,d) | TFG_DO_* | TFG_CACHE_*
  TFG_ARG_PREV_SLOT = 1,   // fd slot for Frame A (prev) linear RGBA8, or -1 if !TFG_DO_GENERATE
  TFG_ARG_PREV_OFF = 2,    // byte offset inside prev slot
  TFG_ARG_PREV_STRIDE = 3, // row stride in bytes of prev (>= img_w * 4)
  TFG_ARG_CUR_SLOT = 4,    // fd slot for Frame B (cur) linear RGBA8, or -1 if TFR_GEN_ONLY && !TFG_DO_GENERATE
  TFG_ARG_CUR_OFF = 5,     // byte offset inside cur slot
  TFG_ARG_CUR_STRIDE = 6,  // row stride in bytes of cur (>= img_w * 4)
  TFG_ARG_OUT_SLOT = 7,    // fd slot for Output linear RGBA8, or -1 if !TFG_DO_GENERATE
  TFG_ARG_OUT_OFF = 8,     // byte offset inside out slot
  TFG_ARG_OUT_STRIDE = 9,  // row stride in bytes of out (>= img_w * 4)
  TFG_ARG_IMG_W = 10,      // pixel width of prev, cur, out
  TFG_ARG_IMG_H = 11,      // pixel height of prev, cur, out
  TFG_ARG_RIS_F32 = 12,        // IEEE-754 float bits of resolution_inv_scale (0 => (float)img_w / (float)flow_w)
  TFG_ARG_OUT_ROT = 13,        // 0 = normal (W x H), 1 = 90 CW portrait (H x W), 3 = 270 CW portrait (H x W)
  TFG_ARG_REAL_ROT_SLOT = 14,  // optional fd slot for rotated copy of `cur` when OUT_ROT != 0 & do_mip, or -1
  TFG_ARG_REAL_ROT_STRIDE = 15,// byte stride of REAL_ROT output (>= img_h * 4)
  TFG_ARGS_N = 16
};

enum {
  TFG_DO_MIPMAPS      = (1 << 24),
  TFG_DO_GENERATE     = (1 << 25),
  TFG_CACHE_INV_CUR   = (1 << 26),
  TFG_CACHE_INV_PREV  = (1 << 27),
  TFG_CACHE_FLUSH_OUT = (1 << 28),   // accepted, no longer needed: a call with TFG_DO_GENERATE always writes out back
  TFG_DO_BACTERIA     = (1 << 29),   // Stage 4 (Tier 2): HVX BacterIA HUD hold fused into Stage 3 generate
  TFG_BAC_TIER1_ONLY  = (1 << 30),   // Tier 1 (M-free): packed quarter-res cur -> w4 U8 in out
};
enum { TFG_ST_FLOW_TICKS = 1, TFG_ST_BAC_POOL = 15, TFG_ST_BAC_CNN = 23 };

// eopen info (int64): [rc, in_stride, out_stride, in_bytes, out_bytes, vtcm acquire ticks, vtcm held, pool init
// ticks, vtcm bytes, vtcm bytes per worker]

// erun stats (int64)
enum {
  TFE_ST_TOTAL_TICKS = 0,   // whole erun body on the DSP (19.2 MHz ticks)
  TFE_ST_KERNEL_TICKS,      // the stages' tf_engine_rows calls
  TFE_ST_VTCM_TICKS,        // VTCM acquire+release inside the run (TFE_CFG_VTCM_PER_RUN)
  TFE_ST_CACHE_TICKS,       // cache maintenance (fd path)
  TFE_ST_PCYCLES,           // pcycles of the whole body
  TFE_ST_HVX_FAIL,
  TFE_ST_N = 8
};
