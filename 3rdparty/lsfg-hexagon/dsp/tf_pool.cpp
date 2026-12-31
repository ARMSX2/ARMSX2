// SPDX-License-Identifier: GPL-3.0-or-later
// Worker pool (see tf_pool.h).
#include "tf_pool.h"
#include "tf_common.h"

namespace {

struct WorkerArg { tf_pool* p; int k; };
WorkerArg g_args[TF_POOL_MAX * 4];   // pools are few (one per session); indexed by a rotating slot
int g_next_slot;

void worker_main(void* a) {
  WorkerArg* wa = (WorkerArg*)a;
  tf_pool* p = wa->p;
  const int k = wa->k;
  bool locked = false;
  if (p->hold_hvx) {
    locked = qurt_hvx_lock(QURT_HVX_MODE_128B) == QURT_EOK;
    p->hvx_fail[k] = locked ? 0 : 1;
  }
  for (;;) {
    qurt_sem_down(&p->go[k]);
    if (p->quit) break;
    if (!p->hold_hvx) {
      const uint64_t t0 = tf_ticks();
      locked = qurt_hvx_lock(QURT_HVX_MODE_128B) == QURT_EOK;
      p->lock_ticks[k] = tf_ticks() - t0;
      p->hvx_fail[k] = locked ? 0 : 1;
    }
    const uint64_t b0 = tf_ticks();
    int done = 0;
    if (locked) {
      for (;;) {
        const int t = __atomic_fetch_add(&p->next, 1, __ATOMIC_RELAXED);
        if (t >= p->n_tasks) break;
        p->fn(p->arg, t, k);
        done++;
      }
    }
    p->busy_ticks[k] = tf_ticks() - b0;
    p->tasks_done[k] = done;
    if (!p->hold_hvx && locked) { qurt_hvx_unlock(); locked = false; }
    if (__atomic_sub_fetch(&p->remaining, 1, __ATOMIC_ACQ_REL) == 0) qurt_sem_up(&p->done);
  }
  if (locked) qurt_hvx_unlock();
  qurt_thread_exit(0);
}

}  // namespace

extern "C" int tf_pool_init(tf_pool* p, int n, int hold_hvx, uint32_t scratch_bytes) {
  memset(p, 0, sizeof(*p));
  if (n < 1 || n > TF_POOL_MAX) return TF_ERR_ARGS;
  p->hold_hvx = hold_hvx;
  p->scratch_bytes = scratch_bytes;
  qurt_sem_init_val(&p->done, 0);
  const int prio = qurt_thread_get_priority(qurt_thread_get_id());
  for (int k = 0; k < n; k++) {
    qurt_sem_init_val(&p->go[k], 0);
    if (scratch_bytes) {
      p->scratch[k] = (uint8_t*)tf_alloc(scratch_bytes);
      if (!p->scratch[k]) { p->n = k; tf_pool_destroy(p); return TF_ERR_NOMEM; }
    }
    const int stack = 256 * 1024;   // the inlined chains + row sources need well over 64 KB of HVX spill space
    p->stacks[k] = tf_alloc(stack);
    if (!p->stacks[k]) { free(p->scratch[k]); p->scratch[k] = nullptr; p->n = k; tf_pool_destroy(p); return TF_ERR_NOMEM; }
    qurt_thread_attr_t attr;
    qurt_thread_attr_init(&attr);
    char name[16];
    snprintf(name, sizeof(name), "tfw%d", k);
    qurt_thread_attr_set_name(&attr, name);
    qurt_thread_attr_set_stack_addr(&attr, p->stacks[k]);
    qurt_thread_attr_set_stack_size(&attr, stack);
    qurt_thread_attr_set_priority(&attr, prio > 1 ? prio - 1 : prio);
    WorkerArg* wa = &g_args[__atomic_fetch_add(&g_next_slot, 1, __ATOMIC_RELAXED) % (TF_POOL_MAX * 4)];
    wa->p = p; wa->k = k;
    if (qurt_thread_create(&p->tid[k], &attr, worker_main, wa) != QURT_EOK) {
      free(p->stacks[k]); p->stacks[k] = nullptr; free(p->scratch[k]); p->scratch[k] = nullptr;
      p->n = k; tf_pool_destroy(p); return TF_ERR_THREAD;
    }
    p->n = k + 1;
  }
  return 0;
}

extern "C" int tf_pool_run(tf_pool* p, tf_task_fn fn, void* arg, int n_tasks) {
  if (p->n < 1) return TF_ERR_STATE;
  p->fn = fn; p->arg = arg; p->n_tasks = n_tasks;
  __atomic_store_n(&p->next, 0, __ATOMIC_RELAXED);
  __atomic_store_n(&p->remaining, p->n, __ATOMIC_RELEASE);
  for (int k = 0; k < p->n; k++) qurt_sem_up(&p->go[k]);
  qurt_sem_down(&p->done);
  for (int k = 0; k < p->n; k++) if (p->hvx_fail[k]) return TF_ERR_HVX;
  return 0;
}

extern "C" void tf_pool_destroy(tf_pool* p) {
  const int n = p->n;
  p->quit = 1;
  for (int k = 0; k < n; k++) qurt_sem_up(&p->go[k]);
  for (int k = 0; k < n; k++) { int st; qurt_thread_join(p->tid[k], &st); }
  for (int k = 0; k < TF_POOL_MAX; k++) {
    if (p->stacks[k]) free(p->stacks[k]);
    if (p->scratch[k]) free(p->scratch[k]);
    p->stacks[k] = nullptr; p->scratch[k] = nullptr;
  }
  if (n) {
    for (int k = 0; k < n; k++) qurt_sem_destroy(&p->go[k]);
    qurt_sem_destroy(&p->done);
  }
  p->n = 0;
}
