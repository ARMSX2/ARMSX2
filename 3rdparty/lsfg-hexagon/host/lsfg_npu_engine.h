// SPDX-License-Identifier: GPL-3.0-or-later

// lsfg_npu_engine.h: the client of the flow engine's per-frame pipeline on the compute DSP (the remote interface
// "thorflow", its DSP side libthorflow_skel.so). One call per game frame runs LSFG's alpha, beta, gamma and delta; the
// engine keeps frame history in VTCM with an 8 MB lease and backs it with DDR with a 4 MB lease.
//
// Memory: every image is in shared memory from the provider's mem_alloc. The seven flow inputs are mapped as one input
// region, [lowest mip byte, end of the highest), and the outputs as one output region; the two must not overlap. The
// engine reads no byte outside the mips and writes no byte outside the outputs given.
// Thread safety: one engine per thread; calls on one engine must not overlap.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "lsfg_npu_rpc.h"
#ifdef __cplusplus
extern "C" {
#endif

// ---- the engine's call ABI (as its DSP side defines it)
#define TFR_OFFS_N 30
enum { TF_FD_SLOTS = 24 };
enum { TF_FDOP_MAP = 0, TF_FDOP_UNMAP = 1, TF_FDOP_UNMAP_ALL = 4 };
enum { TFR_RESET = 1, TFR_ALPHA_ONLY = 2, TFR_GEN_ONLY = 4 };
#define TFR_TS(num, den) ((int)(((unsigned)(num) & 255u) << 8 | ((unsigned)(den) & 255u) << 16))
enum { TFF_ST_TOTAL = 0, TFF_ST_N = 32 };
enum { TFR_ST_ALPHA0 = 24, TFR_ST_PRE, TFR_ST_POOLS, TFR_ST_RAN, TFR_ST_HISTORY, TFR_ST_IDLE, TFR_ST_TASKS, TFR_ST_TSTEP };
enum { TFB_INFO = 0, TFB_ENGINE_POWER = 12 };   // bench ids used here
enum {
    TFG_ARG_FLAGS = 0,
    TFG_ARG_PREV_SLOT = 1,
    TFG_ARG_PREV_OFF = 2,
    TFG_ARG_PREV_STRIDE = 3,
    TFG_ARG_CUR_SLOT = 4,
    TFG_ARG_CUR_OFF = 5,
    TFG_ARG_CUR_STRIDE = 6,
    TFG_ARG_OUT_SLOT = 7,
    TFG_ARG_OUT_OFF = 8,
    TFG_ARG_OUT_STRIDE = 9,
    TFG_ARG_IMG_W = 10,
    TFG_ARG_IMG_H = 11,
    TFG_ARG_RIS_F32 = 12,
    TFG_ARG_OUT_ROT = 13,
    TFG_ARG_REAL_ROT_SLOT = 14,
    TFG_ARG_REAL_ROT_STRIDE = 15,
    TFG_ARGS_N = 16
};
enum {
    TFG_DO_MIPMAPS = (1 << 24),
    TFG_DO_GENERATE = (1 << 25),
    TFG_CACHE_INV_CUR = (1 << 26),
    TFG_CACHE_INV_PREV = (1 << 27),
    TFG_CACHE_FLUSH_OUT = (1 << 28),
    TFG_DO_BACTERIA = (1 << 29),
    TFG_BAC_TIER1_ONLY = (1 << 30)
};
enum {
    TFG_ST_CACHE_TICKS = 5,
    TFG_ST_MIP_TICKS = 6,
    TFG_ST_GEN_TICKS = 7
};

typedef struct lsfg_npu_engine lsfg_npu_engine;

typedef struct {
    int threads;         // worker threads on the DSP (1..8). Default 4
    int out_f16;         // 0 (default): outputs as 16-bit codes
    int hold_hvx;        // 0 (default): workers take their HVX contexts per run
    int qos;             // 0: no latency vote, 1: PM QoS (default), 2: polling with poll_us, 3: adaptive
    int poll_us;         // the polling window for qos 2. Default 10000
    int split;           // (not used by the per-frame pipeline) Default 1
    int debug_phases;    // 0
    int debug_bits;      // 0
    int corner;          // DSP voltage corner: 0 MAX (default), 1 TURBO, 2 NOM_PLUS, 3 NOM, 4 SVS_PLUS, 5 TURBO_PLUS, 6 SVS
    int allow_sleep;     // 0 (default): the DSP is held awake between calls
    int bus_max;         // 0 (default): the bus votes the core's corner; 1: the bus at MAX
    int sleep_latency;   // 0: 40 us (default), 1: 1000 us. 2 (65535 us) is refused: the engine's history does not survive it
    int duty_active_ms;  // > 0 with duty_period_ms: duty-cycle clock mode, active ms per period. 0 (default): off
    int duty_period_ms;
    int vtcm_bytes;      // 0 (default): auto (8 MB when available, else 4 MB); > 0: cap VTCM budget (e.g. 4 << 20)
} lsfg_npu_engine_options;

void lsfg_npu_engine_default_options(lsfg_npu_engine_options *o);
int lsfg_npu_engine_power_bits(int corner, int allow_sleep, int bus_max);
int lsfg_npu_engine_power_bits_opt(const lsfg_npu_engine_options *o);

// The session: unsigned process domain on the compute DSP, then the remote interface's handle (the DSP loads the library
// then). err (may be NULL) receives a message on failure. Returns 0 or the provider's code.
int lsfg_npu_engine_session_open(const lsfg_npu_rpc *p, uint64_t *h, char *err, size_t errlen);

// What the DSP library says of the DSP it runs on (bench TFB_INFO). raw[]: as the library returns it (-1: not filled).
typedef struct {
    int64_t raw[16];
    int64_t hvx_units;      // raw[0]: the HVX units word (128-byte contexts in bits 8..15, 64-byte ones in bits 0..7)
    int64_t hvx_mode;       // raw[1]
    int64_t vtcm_bytes;     // raw[2]: VTCM in total
    int64_t vtcm_free;      // raw[3]: VTCM free at the time of the call
    int hvx128;             // 128-byte HVX contexts (from hvx_units; 0 when unknown)
} lsfg_npu_dsp_info;
int lsfg_npu_engine_query_dsp(const lsfg_npu_rpc *p, uint64_t h, lsfg_npu_dsp_info *info);
int lsfg_npu_engine_dsp_info(const lsfg_npu_engine *f, lsfg_npu_dsp_info *info);
enum { LSFG_NPU_ENGINE_VTCM_NEED = 4 << 20 };   // minimum VTCM the per-frame pipeline holds from open to close

// Opens the session and the per-frame pipeline for a W x H flow with the parameters in params_path
// (frame_params_<W>x<H>.bin). Returns 0 or an error code; err (may be NULL) receives a message.
int lsfg_npu_engine_open_frame(const lsfg_npu_rpc *p, lsfg_npu_engine **out, int flow_w, int flow_h, const char *params_path,
                               const lsfg_npu_engine_options *opt, char *err, size_t errlen);
// The same, with gate (when not NULL) called at two points: LSFG_NPU_ENGINE_GATE_SESSION once the parameter file has been
// read and checked, before the session's first call, and LSFG_NPU_ENGINE_GATE_OPEN once the unsigned process domain has
// been granted, before the handle's open. An answer other than 0 leaves the handle unopened and is returned.
enum { LSFG_NPU_ENGINE_GATE_SESSION = 0, LSFG_NPU_ENGINE_GATE_OPEN = 1 };
int lsfg_npu_engine_open_frame_gated(const lsfg_npu_rpc *p, lsfg_npu_engine **out, int flow_w, int flow_h, const char *params_path,
                                     const lsfg_npu_engine_options *opt, int (*gate)(void *ctx, int at), void *ctx, char *err,
                                     size_t errlen);
// Frame n: mips[0..6] its flow inputs (U8, (H >> l) x (W >> l)); outs[3]: level 0's gamma motion, delta out1, delta out2
// (written when the engine holds frame n-1: stats[TFR_ST_RAN] = 1); halves[14] and masks[6] optional (NULL array or
// entries). flags: TFR_RESET when the frame does not follow the previous call's, TFR_ALPHA_ONLY for a pre-roll.
// stats: TFF_ST_N int64 (19.2 MHz ticks), may be NULL.
int lsfg_npu_engine_frame(lsfg_npu_engine *f, const uint8_t *const mips[7], uint8_t *const outs[3], uint8_t *const halves[14], uint8_t *const masks[6],
                          int flags, int64_t *stats);
int lsfg_npu_engine_frame_n(lsfg_npu_engine *f, const uint8_t *const mips[7], uint8_t *const outs[3], uint8_t *const halves[14], uint8_t *const masks[6],
                            int flags, int64_t *stats, int nst);
// The same at the timestamp ts_num / ts_den (0 < num < den < 256; the parameter file must hold a record for it)
int lsfg_npu_engine_frame_t(lsfg_npu_engine *f, const uint8_t *const mips[7], uint8_t *const outs[3], uint8_t *const halves[14], uint8_t *const masks[6],
                            int flags, int ts_num, int ts_den, int64_t *stats);
// Gamma and delta again on the pair the previous call generated for, at ts_num / ts_den: nothing but outs is written
int lsfg_npu_engine_generate(lsfg_npu_engine *f, const uint8_t *const mips[7], uint8_t *const outs[3], int ts_num, int ts_den, int64_t *stats);
// The timestamps the parameter file has records for (at most 8): their count, num[] / den[] filled (each may be NULL)
int lsfg_npu_engine_timesteps(const lsfg_npu_engine *f, int num[8], int den[8]);
// Level sizes the engine expects: w[7], h[7] of the motion pyramid, bw[6], bh[6] of beta's masks
void lsfg_npu_engine_sizes(const lsfg_npu_engine *f, int w[7], int h[7], int bw[6], int bh[6]);
// Re-vote the open engine's power between calls (applies to the next call). rcs (may be NULL): [HVX vote, DCVS vote,
// duty-cycle helper, duty asked]
int lsfg_npu_engine_set_power(lsfg_npu_engine *f, int corner, int allow_sleep);
int lsfg_npu_engine_set_power_ex(lsfg_npu_engine *f, int corner, int allow_sleep, int bus_max);
int lsfg_npu_engine_set_power_opt(lsfg_npu_engine *f, const lsfg_npu_engine_options *o, int64_t rcs[4]);

// Persistent DMA-BUF fd slot mapping into the DSP session (slots 0..TF_FD_SLOTS-1).
int lsfg_npu_engine_fd_map(lsfg_npu_engine *f, int slot, int fd, void *addr, size_t len, void **used_va, int *used_mmap);
int lsfg_npu_engine_fd_unmap(lsfg_npu_engine *f, int slot);
int lsfg_npu_engine_fd_unmap_all(lsfg_npu_engine *f);

// Tier 1 persistent-FD frame run (CALL 11) and Tier 2 unified mipmaps+flow+generate (CALL 12).
// Both detect AEE_EUNSUPPORTED transparently so callers can fall back to older libthorflow_skel.so builds.
int lsfg_npu_engine_frame_fd(lsfg_npu_engine *f, int in_slot, int in_off, int in_len, int out_slot, int out_off, int out_len,
                             const int *offs, int flags, int64_t *stats, int nst);
int lsfg_npu_engine_frame_gen_fd(lsfg_npu_engine *f, const int args[TFG_ARGS_N], int64_t *stats, int nst);
int lsfg_npu_engine_probe_tier2(lsfg_npu_engine *f);

int lsfg_npu_engine_out_f16(const lsfg_npu_engine *f);
int lsfg_npu_engine_supports_fd(const lsfg_npu_engine *f);
int lsfg_npu_engine_threads(const lsfg_npu_engine *f);
uint32_t lsfg_npu_engine_vtcm_bytes(const lsfg_npu_engine *f);

int lsfg_npu_engine_close(lsfg_npu_engine *f);

#ifdef __cplusplus
}
#endif
