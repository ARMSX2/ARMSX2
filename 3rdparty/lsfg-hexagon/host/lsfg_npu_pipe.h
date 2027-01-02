// SPDX-License-Identifier: GPL-3.0-or-later

// The host's side of frame generation on the NPU, without the host: the service's connection (lsfg_npu.h), the worker thread that overlaps the service's call with the
// game's next frame, and the conversion of the service's motion codes into the three RGBA16F images LSFG's generate pass reads. No Vulkan and no host types: a host
// gives plain memory (where a frame's seven flow inputs can be read, where the motion is to be written) and two optional waits for its GPU.
//
// One frame is with the worker at a time. Per game frame n the host's present thread:
//   lsfg_npu_pipe_post(n)   once frame n's flow inputs are (or will be) readable in x.mip: the worker copies them into the service's memory, sends RUN (and one AGAIN
//                           RUN for each further timestamp of x3, x4), converts the answer into x.mot and holds it
//   lsfg_npu_pipe_join()    blocks until the answer of the frame posted before is there (every wait of the worker has its own limit, so it returns): the motion
//                           sets in x.mot[0 .. sets - 1] are for the frames generated between the two game frames before n
//   lsfg_npu_pipe_mot_release()  once the GPU work that uploads from x.mot is submitted (or done): the worker may write x.mot again
// The present thread drops, closes or reopens the service only when no frame is with the worker (after a join).
#pragma once
#include "lsfg_npu.h"
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

enum { LSFG_NPU_GENS = 3, LSFG_NPU_IMAGES = 3 };   // generated frames a game frame at most (x4); the images generate reads: gamma's finest motion, delta's two outputs

typedef struct {
    uint32_t w[LSFG_NPU_LEVELS], h[LSFG_NPU_LEVELS];   // flow level l: (w[0] >> l) x (h[0] >> l), at least 1
    uint32_t ow, oh;                                    // the motion images: ((w[0] + 1) / 2 + 1) / 2 and the same of h[0]
    const uint8_t *mip[LSFG_NPU_LEVELS];               // level l as the GPU's mipmaps pass wrote it: h[l] rows of w[l] bytes
    uint16_t *mot[LSFG_NPU_GENS][LSFG_NPU_IMAGES];     // generation g's three images: oh rows of ow RGBA16F texels
    uint32_t mip_stride[LSFG_NPU_LEVELS];              // optional row stride in bytes of mip[l] (0: tightly packed w[l])
    int mip_direct;                                     // 1: GPU already placed flow inputs in rpcmem (skip CPU copy in)
    int mot_direct;                                     // 1: host reads FP16 motion directly from rpcmem when sets == 1
    // BacterIA V2.1 Tier 1 (optional): 5 B/qpx split-planar [cur_RGB, max_g] + [max_d] -> quarter-res w4 U8
    const uint8_t *bac_in;
    uint8_t *bac_out;
    uint32_t bac_w, bac_h;
    int bac_on, bac_reset;
} lsfg_npu_xfer;

typedef struct {
    void *ctx;
    void (*log)(void *ctx, const char *line);                         // one line, no newline
    int (*wait_inputs)(void *ctx, uint64_t token, int timeout_ms);    // 1: the posted frame's flow inputs are readable; 0: not within the time (0 ms: a poll).
                                                                      // NULL: they are readable when the frame is posted
    int (*wait_motion)(void *ctx, uint64_t token, int timeout_ms);    // the same for the GPU's last read of x.mot (the token of lsfg_npu_pipe_mot_release; never
                                                                      // called with token 0). NULL: free when released
    void (*answered)(void *ctx);                                      // an answer is there to be joined (called by the worker; may be NULL)
} lsfg_npu_host;

typedef struct lsfg_npu_pipe lsfg_npu_pipe;
lsfg_npu_pipe *lsfg_npu_pipe_new(const lsfg_npu_host *host);   // lives as long as the process (its worker thread is never joined)

// The service, from the present thread with no frame inside. `only`: the NPU mode proper (nothing is generated without the service, so it is asked again every few
// seconds however often it failed; the other modes back off to a minute).
// 1: connected and prepared for x's flow size (lsfg_npu_pipe_motion_ok: its motion can be used). 0: not (yet). When it refused the size and offers another
// (lsfg_npu.h, FAIL to a HELLO), *offer_w and *offer_h are that size and the connection is closed: the host makes its chain again with that flow and asks again
int lsfg_npu_pipe_service(lsfg_npu_pipe *p, const lsfg_npu_xfer *x, int only, uint32_t *offer_w, uint32_t *offer_h);
int lsfg_npu_pipe_connected(const lsfg_npu_pipe *p);    // a service is connected and has said READY
int lsfg_npu_pipe_motion_ok(const lsfg_npu_pipe *p);
int lsfg_npu_pipe_out_f16(const lsfg_npu_pipe *p);      // 1 when READY.plan advertises LSFG_NPU_PLAN_F16
int lsfg_npu_pipe_t2_ok(const lsfg_npu_pipe *p);        // 1 when READY.plan advertises LSFG_NPU_PLAN_TIER2 and not refused
int lsfg_npu_pipe_bac_ok(const lsfg_npu_pipe *p);       // 1 when READY.plan advertises LSFG_NPU_PLAN_BACTERIA
void lsfg_npu_pipe_set_bacteria(lsfg_npu_pipe *p, int on); // enable/disable BacterIA HUD hold (Tier 2 flag)
void lsfg_npu_pipe_t2_set_rot(lsfg_npu_pipe *p, int rot);  // 0=landscape, 1=90 CW portrait, 3=270 CW portrait
void lsfg_npu_pipe_t2_clear_refused(lsfg_npu_pipe *p);  // forget a refused map (a new READY does this too)
int lsfg_npu_pipe_t2_refused(const lsfg_npu_pipe *p);   // 1 after a refused map, until cleared
int lsfg_npu_pipe_threads(const lsfg_npu_pipe *p);      // active HVX worker threads advertised in READY (default 4)
uint64_t lsfg_npu_pipe_conn_id(const lsfg_npu_pipe *p); // monotonic ID of the active READY connection (0 when disconnected)
int lsfg_npu_pipe_mem_fd(const lsfg_npu_pipe *p);       // shared rpcmem DMA-BUF fd (-1 if unavailable)
const lsfg_npu_msg *lsfg_npu_pipe_layout(const lsfg_npu_pipe *p);   // READY layout when connected, else NULL
size_t lsfg_npu_pipe_gen_cap(const lsfg_npu_pipe *p);   // generated frames a game frame it can give: 1, or more with a service that offers the timestamps (AGAIN)
void lsfg_npu_pipe_drop(lsfg_npu_pipe *p, const char *why, int only);   // after a late or failed answer: closed, asked again later
void lsfg_npu_pipe_close(lsfg_npu_pipe *p);                             // quietly (the chain goes away, the mode is switched off): asked again at once
// How the engine is reached: fn(ctx, w, h) gives a connected client (lsfg_npu_local_open), or NULL: not now. Set from the present thread before the first
// lsfg_npu_pipe_service; without it no engine is ever found.
typedef lsfg_npu *(*lsfg_npu_connect_fn)(void *ctx, uint32_t w, uint32_t h);
void lsfg_npu_pipe_set_connect(lsfg_npu_pipe *p, lsfg_npu_connect_fn fn, void *ctx);

// The worker
int lsfg_npu_pipe_start(lsfg_npu_pipe *p);   // 1: the worker thread runs
// ng: the generated frames asked of the service for this frame (1: x2's one at 1/2; 2, 3: x3, x4 at k / (ng + 1)). token: for wait_inputs
void lsfg_npu_pipe_post(lsfg_npu_pipe *p, uint64_t token, uint64_t count, const lsfg_npu_xfer *x, int wait_ms, int deadline_ms, int early, int ng);
int lsfg_npu_pipe_room(lsfg_npu_pipe *p);        // 1: a further frame can be posted now (the one posted last is in the worker's hands, not only handed over)
int lsfg_npu_pipe_answered(lsfg_npu_pipe *p);    // 1: an answer is there: join returns at once
void lsfg_npu_pipe_wait_put(lsfg_npu_pipe *p);   // the posted frame's flow inputs are out of x.mip (the next frame's may be read back into it)
typedef struct {
    int ok, sets;                // the service answered; the motion sets converted into x.mot (0: none: it had no motion yet, or the answer failed)
    lsfg_npu_msg done;           // the frame's own DONE (exec_us[1] summed over its AGAIN calls)
    double ms[4];                // the wait for the inputs, copy in, the service, copy out (the conversion)
    int early; double mot_ms;    // converted before the wait for the next frame's inputs; the worker's wait for the motion area
    int mot_direct;              // 1: FP16 motion remained in rpcmem (no CPU copy out; host reads rpcmem directly)
    int bac_ok;                  // 1: Tier 1 BacterIA w4 written into x.bac_out
    double bac_ms;               // Tier 1 BacterIA RPC wall time in ms
} lsfg_npu_answer;
int lsfg_npu_pipe_peek(lsfg_npu_pipe *p, lsfg_npu_answer *a);        // 1 if an answer is ready (copied into *a without consuming it)
int lsfg_npu_pipe_peek_wait(lsfg_npu_pipe *p, lsfg_npu_answer *a);   // blocks until an answer is ready and copies it without consuming it
int lsfg_npu_pipe_join(lsfg_npu_pipe *p, lsfg_npu_answer *a);   // 1: the service answered
void lsfg_npu_pipe_mot_release(lsfg_npu_pipe *p, uint64_t token);

// Tier 2: unified DSP mipmaps + flow + generate on linear RGBA8 DMA-BUF fds (runs on the same worker thread).
typedef struct {
    int fd;
    uint32_t stride;
    uint32_t size;
    int32_t slot_id;
    void *handle;
} lsfg_npu_t2_buf;

typedef struct {
    void *ctx;
    int (*acquire_out)(void *ctx, uint32_t w, uint32_t h, int want, lsfg_npu_t2_buf *out);
    void (*abort_out)(void *ctx, const lsfg_npu_t2_buf *out, int n);
} lsfg_npu_t2_cb;

typedef struct {
    uint32_t w, h;
    int ok;
    int input_ok;
    int map_failed;
    int map_timed_out;
    int ngen;
    int out_rot;
    lsfg_npu_t2_buf gen[LSFG_NPU_GENS];
    lsfg_npu_t2_buf real_rot;
    lsfg_npu_msg done;
    double ms[3];
} lsfg_npu_t2_answer;

void lsfg_npu_pipe_t2_set_cb(lsfg_npu_pipe *p, const lsfg_npu_t2_cb *cb);
int lsfg_npu_pipe_t2_map(lsfg_npu_pipe *p, int fd, size_t size, int timeout_ms);
int lsfg_npu_pipe_t2_unmap(lsfg_npu_pipe *p, int slot, int timeout_ms);
int lsfg_npu_pipe_t2_post(lsfg_npu_pipe *p, uint64_t token, uint64_t count, const lsfg_npu_t2_buf *prev,
                          const lsfg_npu_t2_buf *cur, uint32_t img_w, uint32_t img_h, int wait_ms, int deadline_ms, int ng);
int lsfg_npu_pipe_t2_answered(const lsfg_npu_pipe *p);
int lsfg_npu_pipe_t2_join(lsfg_npu_pipe *p, lsfg_npu_t2_answer *a);
void lsfg_npu_pipe_t2_forget_fd(lsfg_npu_pipe *p, int fd);

// Since the last line: one game frame's figures in, and the line Peanuts' host logs every 120 frames (the same words, so the same scripts read both hosts)
void lsfg_npu_pipe_account(lsfg_npu_pipe *p, const lsfg_npu_answer *a, int generated, double join_ms);
int lsfg_npu_pipe_frames(const lsfg_npu_pipe *p);
void lsfg_npu_pipe_log(lsfg_npu_pipe *p, int mode);

// Half floats and the conversion, as the worker uses them (for a host's own compare, and the tests)
uint16_t lsfg_npu_half_of(float f);
float lsfg_npu_half_to(uint16_t u);
// One motion region (16-bit codes, value = (code + zero) * scale, ch channels a texel) into channels ch0.. of an RGBA16F image of px texels
void lsfg_npu_codes_to_half(const uint16_t *src, uint16_t *dst, size_t px, int ch, int ch0, int32_t zero, float scale);
// Which image and first channel a motion region of this name and channel count is: 1 and *img, *ch0; 0: not one of the three images
int lsfg_npu_motion_place(const char *name, uint32_t ch, int *img, int *ch0);

#ifdef __cplusplus
}
#endif
