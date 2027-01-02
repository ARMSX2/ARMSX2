// SPDX-License-Identifier: GPL-3.0-or-later
// Per-handle state of the thorflow library (one per thorflow_open on the DSP).
#pragma once
#include "tf_common.h"
#include "tf_pool.h"

#define TF_FD_SLOTS 24

struct tf_engine;

typedef struct tf_fdslot {
  int fd;
  void* va;
  uint32_t len;
} tf_fdslot;

typedef struct tf_session {
  uint32_t magic;
  int power_mode;
  tf_vtcm vtcm;              // VTCM held by the benchmarks (TFB_VTCM_ACQUIRE)
  tf_fdslot fds[TF_FD_SLOTS];
  struct tf_engine* eng;
} tf_session;

#define TF_SESSION_MAGIC 0x74666c77u  // "tflw"

#ifdef __cplusplus
extern "C" {
#endif
int tf_bench_run(tf_session* s, int id, const int* args, int nargs, int64_t* res, int nres);
#ifdef __cplusplus
}
#endif
