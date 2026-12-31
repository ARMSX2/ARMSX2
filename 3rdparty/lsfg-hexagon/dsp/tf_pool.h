// SPDX-License-Identifier: GPL-3.0-or-later
// A pool of qurt worker threads, each owning an HVX context, that runs a C function over task indices
// (row bands). The calling (FastRPC) thread only dispatches and waits; it never needs HVX itself.
//
//   tf_pool p; tf_pool_init(&p, n_threads, hold_hvx, scratch_bytes);
//   tf_pool_run(&p, fn, arg, n_tasks);       // fn(arg, task, worker) for task = 0..n_tasks-1, any order, in parallel
//   tf_pool_destroy(&p);
//
// hold_hvx = 1: each worker locks its HVX context once at start and keeps it until destroy (lowest dispatch cost,
// but the contexts stay unavailable to anything else in the process domain, QNN's HTP threads included).
// hold_hvx = 0: each worker locks HVX at the start of every dispatch and unlocks at the end.
#pragma once
#include <stdint.h>
#include "qurt.h"

#define TF_POOL_MAX 8

typedef void (*tf_task_fn)(void* arg, int task, int worker);

typedef struct tf_pool {
  int n;
  int hold_hvx;
  volatile int quit;
  qurt_thread_t tid[TF_POOL_MAX];
  void* stacks[TF_POOL_MAX];
  uint8_t* scratch[TF_POOL_MAX];    // per-worker scratch in main memory (128-byte aligned)
  uint32_t scratch_bytes;
  qurt_sem_t go[TF_POOL_MAX];
  qurt_sem_t done;
  // the current dispatch
  tf_task_fn fn;
  void* arg;
  int n_tasks;
  volatile int next;                // next task index (atomic)
  volatile int remaining;           // workers still running this dispatch (atomic)
  int hvx_fail[TF_POOL_MAX];        // 1 = qurt_hvx_lock failed in this worker
  uint64_t lock_ticks[TF_POOL_MAX]; // last HVX lock wait per worker (hold_hvx = 0)
  uint64_t busy_ticks[TF_POOL_MAX]; // ticks spent in tasks during the last dispatch
  int tasks_done[TF_POOL_MAX];      // tasks run during the last dispatch
} tf_pool;

#ifdef __cplusplus
extern "C" {
#endif
int tf_pool_init(tf_pool* p, int n, int hold_hvx, uint32_t scratch_bytes);
int tf_pool_run(tf_pool* p, tf_task_fn fn, void* arg, int n_tasks);
void tf_pool_destroy(tf_pool* p);
#ifdef __cplusplus
}
#endif
