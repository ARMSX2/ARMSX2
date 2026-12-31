// SPDX-License-Identifier: GPL-3.0-or-later
// The flow engine skeleton inside the thorflow FastRPC library (DSP side).
//
// WHERE KERNELS GO: a kernel is a plain row function
//
//     void my_rows(const void* params, int y0, int y1, const tf_ctx* ctx);
//
// that computes output rows [y0, y1) of one stage. params is the kernel's own struct (pointers, strides, widths,
// constants; no HTP types); ctx gives the worker index and that worker's scratch in main memory and in VTCM.
// The engine calls it from its worker threads, each holding an HVX context, over row bands:
//
//     tf_engine_rows(eng, my_rows, &params, rows, band_rows);
//
// To add a stage: write the row function and its params struct in a tf_k_*.cpp file (picked up by build_f.sh),
// then add a stage to tf_engine_run() in tf_engine.cpp that fills the params from the engine's buffers and calls
// tf_engine_rows(). Images live in rpcmem buffers owned by the Android side (passed per run, or mapped once as fds);
// intermediate planes live in engine-owned buffers (main memory or VTCM, see tf_engine_alloc / tf_engine_vtcm).
//
// Image convention of this skeleton: planar U8, each plane H rows of `stride` bytes, stride a multiple of 128, base
// 128-byte aligned, planes back to back. Kernels may assume aligned rows and may read and write up to the end of the
// row's stride (never past it).
#pragma once
#include "tf_common.h"
#include "tf_pool.h"

typedef struct tf_ctx {
  int worker;               // 0..threads-1
  uint8_t* scratch;         // per-worker main-memory scratch, 128-byte aligned
  uint32_t scratch_bytes;
  uint8_t* vtcm;            // per-worker VTCM scratch slice (NULL when the engine holds no VTCM)
  uint32_t vtcm_bytes;
} tf_ctx;

typedef void (*tf_rows_fn)(const void* params, int y0, int y1, const tf_ctx* ctx);

#include "tf_engine_abi.h"   // eopen cfg (TFE_CFG_*), pipelines (TFE_PIPE_*), erun stats (TFE_ST_*)

typedef struct tf_engine {
  int cfg[TFE_CFG_N];
  tf_pool pool;
  tf_vtcm vtcm;
  uint32_t vtcm_slice;      // bytes per worker
  uint8_t* scratch[TF_POOL_MAX];
  uint32_t scratch_bytes;
  int in_bytes, out_bytes;  // expected image sizes
  int in_stride, out_stride;
  // engine-owned intermediate buffers (tf_engine_alloc), freed at close
  uint8_t* bufs[32];
  int nbufs;
  struct tf_flow* flow;     // TFE_PIPE_FLOW
  // the current dispatch
  tf_rows_fn fn;
  const void* params;
  int rows, band;
} tf_engine;

#ifdef __cplusplus
extern "C" {
#endif
int tf_engine_open(tf_engine** out, const int* cfg, int ncfg, const uint8_t* blob, int nblob, int64_t* info, int ninfo);
int tf_engine_run(tf_engine* e, const uint8_t* in, int in_len, uint8_t* out, int out_len, int64_t* st, int nst);
void tf_engine_close(tf_engine* e);
// for stages: run fn over output rows [0, rows) in bands of band_rows (0 = engine default) on the worker pool
int tf_engine_rows(tf_engine* e, tf_rows_fn fn, const void* params, int rows, int band_rows);
// an engine-owned main-memory buffer (128-byte aligned, zeroed, +256 bytes of over-read slack), freed at close;
// call it from tf_engine_open's pipeline setup, not per run. NULL when out of memory or slots.
uint8_t* tf_engine_alloc(tf_engine* e, size_t bytes);
// the engine's VTCM at a byte offset (NULL if no VTCM is held or the range does not fit before the per-worker
// slices at its end). With TFE_CFG_VTCM_PER_RUN the address is only valid inside the run that acquired it.
uint8_t* tf_engine_vtcm(tf_engine* e, size_t offset, size_t bytes);
#ifdef __cplusplus
}
#endif
