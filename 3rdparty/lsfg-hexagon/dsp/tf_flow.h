// SPDX-License-Identifier: GPL-3.0-or-later
// TFE_PIPE_FLOW (tf_flow.cpp), LSFG's gamma + delta passes for one frame pair, inside the thorflow engine.
#pragma once
#include <stdint.h>
#include "tf_engine_abi.h"

struct tf_flow;
struct tf_engine;

#ifdef __cplusplus
extern "C" {
#endif
// cfg: the engine's TFE_CFG_* (W, H = flow size, THREADS, OUT_F16); blob: flow_params.bin (tf_flow_pack.py).
// info[8] = VTCM bytes acquired per run, info[9] = bytes used, info[10] = source scratch per worker.
int tf_flow_open(struct tf_flow** out, const int* cfg, const uint8_t* blob, int nblob, int64_t* info, int ninfo);
// part: 0 = everything, 1 = levels 6..1, 2 = level 0 + the outputs (after part 1 on the same inputs)
int tf_flow_run(struct tf_flow* f, struct tf_engine* e, const uint8_t* in, int in_len, uint8_t* out, int out_len,
                const int* offs, int noffs, int part, int64_t* st, int nst);
// TFE_PIPE_FRAME (cfg pipeline at open): one game frame (offs: TFR_OFFS_N, flags TFR_*, stats TFF_ST_N)
int tf_flow_run_frame(struct tf_flow* f, struct tf_engine* e, const uint8_t* in, int in_len, uint8_t* out, int out_len,
                      const int* offs, int noffs, int flags, int64_t* st, int nst);
// TFE_PIPE_FRAME Tier 2: mipmaps (RGBA8 -> 7-level R8) + flow + generate (RGBA8)
int tf_flow_run_frame_gen(struct tf_flow* f, struct tf_engine* e,
                          const uint8_t* prev, int prev_stride,
                          const uint8_t* cur, int cur_stride,
                          uint8_t* out, int out_stride,
                          int img_w, int img_h, uint32_t ris_f32,
                          int flags, int64_t* st, int nst);
// Extended Tier 2 with optional pre-rotated portrait output (out_rot: 0=none, 1=90 CW, 3=270 CW)
// and optional rotated real-frame copy (`cur` -> `real_rot` when do_mip && out_rot != 0).
// If `out_flushed_mask` is non-null, bit 0 is set when `out` was flushed in parallel and bit 1 when `real_rot` was.
int tf_flow_run_frame_gen_ex(struct tf_flow* f, struct tf_engine* e,
                             const uint8_t* prev, int prev_stride,
                             const uint8_t* cur, int cur_stride,
                             uint8_t* out, int out_stride,
                             int img_w, int img_h, uint32_t ris_f32,
                             int flags, int out_rot,
                             uint8_t* real_rot, int real_rot_stride,
                             int64_t* st, int nst, int* out_flushed_mask);
void tf_flow_close(struct tf_flow* f);
uint32_t tf_flow_vtcm_bytes(const struct tf_flow* f);
#ifdef __cplusplus
}
#endif
