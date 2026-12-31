// SPDX-License-Identifier: GPL-3.0-or-later

// Part of the frame generation computed on the Hexagon compute DSP instead of the GPU: the messages between the host's
// worker (lsfg_npu_pipe) and the engine's serving thread (lsfg_npu_local), over a socket pair inside the app's process,
// and one shared memory block (the service makes it and sends its descriptor with READY) holding the seven 8-bit flow inputs and every output.
//   HELLO (w, h of flow level 0)   ->
//                                  <-  READY (layout, + the memory's descriptor) once the networks for that size are prepared (the first time for a size: up to a
//                                      minute; afterwards the service loads what it kept), or FAIL
//   RUN (seq, plan, frame)         ->      the flow inputs of game frame `frame` are in the memory
//                                  <-  DONE (seq, history, has_motion, exec_us) the outputs are in the memory, or FAIL
// Plans. PRE: the frame's alpha feature pyramid (two RGBA8 images per level) and beta's six masks (R8): what the GPU's alpha and beta passes write.
//        FULL: those, and gamma and delta for the one frame generated halfway between the previous game frame and this one: the three images the generate pass reads, as
//        16-bit codes in named regions (value = (code + zero) * scale; "g0m_xy" and "g0m_zw" are gamma's finest motion, "d0o1_xy" and "d0o1_zw" delta's first output,
//        "d0_o2" its second; a region of four channels named "g0m" or "d0o1" is the two halves together).
// The service keeps the features of the frames before itself, so the frames of a run must come in order: DONE.history is the number of consecutive frames behind the
// outputs, this one included (beta is the GPU's from 3 on; gamma and delta run from 2 on, DONE.has_motion says whether they did).
// Nothing here starts the service or the DSP: no service, a late answer or any error is "not available": no frame
// is generated for it, or the GPU's own passes run where the host allows that.
// Other timestamps (x3, x4; the version and the layout are unchanged, an older service is never asked for one). A game frame at multiplier N has N - 1 generated
// frames, at k / N for k = 1 .. N - 1, and one RUN for each, in that order: the frame's own RUN (FULL or MOTION) for k = 1, then an AGAIN RUN for every further k.
// Every answer rewrites the one set of motion regions, so the caller takes a set out before it sends the next RUN. Only to a service whose READY.plan has the AGAIN bit:
//   RUN.status    the timestamp, LSFG_NPU_TS(k, N), not reduced (k == N - 1 is the game frame's last RUN); 0: 1/2, as always
//   DONE.status   the timestamp the motion regions were computed at, as asked (an older service answers 0, which only ever means 1/2)
//   READY.status  with the AGAIN bit: bit N set when multiplier N can be asked for (every k / N has the engine's parameters); bit 2 always
// AGAIN: gamma and delta again on the pair the frame's own RUN generated for (the same frame number, after its DONE with has_motion); only the motion regions are
// written and the history does not change.
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifndef LSFG_NPU_HELLO_TIMEOUT_MS
#define LSFG_NPU_HELLO_TIMEOUT_MS 12000
#endif

#define LSFG_NPU_MAGIC 0x55504e54u        // "TNPU"
#define LSFG_NPU_VERSION 2u
enum { LSFG_NPU_LEVELS = 7, LSFG_NPU_BETAS = 6, LSFG_NPU_MOTIONS = 8 };
enum { LSFG_NPU_HELLO = 1, LSFG_NPU_READY, LSFG_NPU_RUN, LSFG_NPU_DONE, LSFG_NPU_FAIL, LSFG_NPU_T2_MAP = 6, LSFG_NPU_T2_UNMAP = 7, LSFG_NPU_T2_RUN = 8, LSFG_NPU_BAC_T1 = 9 };
enum { LSFG_NPU_PLAN_PRE = 1, LSFG_NPU_PLAN_FULL = 2, LSFG_NPU_PLAN_MOTION = 3 };   // MOTION: as FULL, and the alpha and beta regions may be left unwritten (asked only of a service whose READY.plan has its bit)
enum { LSFG_NPU_PLAN_AGAIN = 4, LSFG_NPU_PLAN_F16 = 5, LSFG_NPU_PLAN_TIER2 = 6, LSFG_NPU_PLAN_BACTERIA = 7 };   // AGAIN: other timestamps; F16: motion regions already IEEE FP16; TIER2: CALL 12 direct linear AHB mipmaps+flow+generate; BACTERIA: V2.1 HVX HUD hold
enum { LSFG_NPU_FAIL_SESSION_GONE = 5 };   // FAIL.status when the DSP session was retired/killed and the client must reconnect
#define LSFG_NPU_TS(k, n) ((uint32_t)(k) << 8 | (uint32_t)(n))   // RUN.status, DONE.status: generated frame k of a multiplier n (0 < k < n <= 8)
static inline uint32_t lsfg_npu_ts_num(uint32_t ts) { return ts ? (ts >> 8) & 255u : 1u; }
static inline uint32_t lsfg_npu_ts_den(uint32_t ts) { return ts ? ts & 255u : 2u; }
typedef struct {
    uint32_t off, w, h, ch, bytes;   // where, and its shape: h rows of w texels of ch values of `bytes` bytes each
    int32_t zero; float scale;       // value = (code + zero) * scale
    char name[12];                   // the tensor's name (motion regions; NUL-terminated)
} lsfg_npu_region;
typedef struct {
    uint32_t magic, version, type, seq;
    uint32_t w, h;          // HELLO, READY: the size of flow level 0 (level l is (w >> l) x (h >> l), at least 1)
                            // FAIL to a HELLO: the flow size the service can prepare instead of the one asked for (0: none)
    uint32_t plan;          // RUN: the plan. READY: the plans the service can run, as bits (1 << plan)
    uint32_t frame;         // RUN: the game frame's number
    uint32_t status;        // FAIL: why (the service's own code). RUN, DONE: the timestamp; READY: the multipliers (other timestamps, above)
    uint32_t history;       // DONE: consecutive frames behind the outputs, this one included
    uint32_t has_motion;    // DONE: 1 when the motion regions were written for this frame
    uint32_t exec_us[2];    // DONE: the time the service spent executing alpha and beta, and gamma and delta
                            // RUN: the sender's word about its room, each 1 + microseconds (0: it says nothing): [0] how long its worker waited
                            // for the frame's flow inputs with the answer of the frame before in hand, [1] how long it had nothing to do at all
    uint32_t nmotion;       // READY: the motion regions in use
    uint64_t mem_size;      // READY: the size of the shared memory
    lsfg_npu_region mip[LSFG_NPU_LEVELS];          // READY: flow input l: bytes, row after row
    lsfg_npu_region alpha[LSFG_NPU_LEVELS][2];     // READY: alpha output l, images a and b: RGBA8
    lsfg_npu_region beta[LSFG_NPU_BETAS];          // READY: beta's masks: R8
    lsfg_npu_region motion[LSFG_NPU_MOTIONS];      // READY: gamma's and delta's outputs for the generate pass: 16-bit codes or FP16
    int32_t t2[16];                                // T2_RUN: TFG_ARGS_N arguments (slots, offsets, strides, img_w/h, ris_f32)
} lsfg_npu_msg;

typedef struct lsfg_npu lsfg_npu;
lsfg_npu *lsfg_npu_open_fd(int fd, uint32_t w, uint32_t h);   // takes over a connected socket (lsfg_npu_local_connect) and asks for the size; NULL: not connected
int lsfg_npu_ready(lsfg_npu *n);                    // 1 ready, 0 still preparing, -1 failed (close it)
void lsfg_npu_offer(const lsfg_npu *n, uint32_t *w, uint32_t *h);   // after -1: the flow size the service offered instead (0: none)
const lsfg_npu_msg *lsfg_npu_layout(const lsfg_npu *n);   // once ready
uint8_t *lsfg_npu_mem(const lsfg_npu *n);                 // once ready
int lsfg_npu_mem_fd(const lsfg_npu *n);                   // once ready: shared rpcmem DMA-BUF fd (-1 if unavailable)
int lsfg_npu_run(lsfg_npu *n, uint32_t plan, uint32_t frame, int timeout_ms, lsfg_npu_msg *done);   // 1: the outputs are in the memory; 0: failed or late (close it)
// The same in two steps, so the caller can use the time the service works: lsfg_npu_send (1: sent), then lsfg_npu_recv for that answer
int lsfg_npu_send(lsfg_npu *n, uint32_t plan, uint32_t frame);
int lsfg_npu_send_word(lsfg_npu *n, uint32_t plan, uint32_t frame, uint32_t wait_us, uint32_t idle_us);   // with the sender's word about its room (RUN's exec_us)
int lsfg_npu_send_ts(lsfg_npu *n, uint32_t plan, uint32_t frame, uint32_t ts, uint32_t wait_us, uint32_t idle_us);   // and a timestamp (RUN's status): only to a service with the AGAIN bit
int lsfg_npu_recv(lsfg_npu *n, int timeout_ms, lsfg_npu_msg *done);
// Tier 2 persistent AHB fd mapping and unified mipmaps+flow+generate run (only when READY.plan has LSFG_NPU_PLAN_TIER2)
int lsfg_npu_t2_map(lsfg_npu *n, int fd, size_t size, int timeout_ms);   // >= 1: DSP slot; 0: live-engine FAIL refusal (in sync); -2: session retired (reconnect); -1: timeout/transport error
int lsfg_npu_t2_unmap(lsfg_npu *n, int slot, int timeout_ms);            // 1: unmapped; 0: failed or timed out
int lsfg_npu_t2_send(lsfg_npu *n, uint32_t plan, uint32_t frame, uint32_t ts, const int32_t t2[16], uint32_t wait_us, uint32_t idle_us);
// Tier 1 BacterIA V2.1 HUD hold (single-RPC w4 via slot 0 rpcmem): 1 ok, 0 clean FAIL refusal, -1 timeout/transport error
int lsfg_npu_bac_t1(lsfg_npu *n, uint32_t img_w, uint32_t img_h, int reset, int timeout_ms, lsfg_npu_msg *done);
void lsfg_npu_close(lsfg_npu *n);
