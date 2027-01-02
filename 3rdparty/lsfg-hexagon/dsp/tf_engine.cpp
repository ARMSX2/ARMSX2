// SPDX-License-Identifier: GPL-3.0-or-later
// The engine skeleton (see tf_engine.h): open (sizes, worker pool, VTCM, power), run (stages over row
// bands on the pool), close. Pipeline TFE_PIPE_UPSAMPLE2X is the end-to-end example.
#include "tf_engine.h"
#include "tf_flow.h"
#include "tf_kernels.h"

namespace {

void engine_task(void* arg, int task, int worker) {
  tf_engine* e = (tf_engine*)arg;
  const int y0 = task * e->band;
  int y1 = y0 + e->band;
  if (y1 > e->rows) y1 = e->rows;
  if (y0 >= y1) return;
  tf_ctx c;
  c.worker = worker;
  c.scratch = e->scratch[worker];
  c.scratch_bytes = e->scratch_bytes;
  if (e->vtcm.ptr && e->vtcm_slice) {
    c.vtcm = (uint8_t*)e->vtcm.ptr + e->vtcm.size - (size_t)(worker + 1) * e->vtcm_slice;
    c.vtcm_bytes = e->vtcm_slice;
  } else {
    c.vtcm = nullptr;
    c.vtcm_bytes = 0;
  }
  e->fn(e->params, y0, y1, &c);
}

int acquire_vtcm(tf_engine* e) {
  const int bytes = e->cfg[TFE_CFG_VTCM_BYTES];
  if (bytes <= 0) return 0;
  int rc = tf_vtcm_acquire(&e->vtcm, (unsigned)bytes, 10000);
  if (rc) return rc;
  e->vtcm_slice = (uint32_t)((bytes / 4) / e->cfg[TFE_CFG_THREADS]) & ~127u;   // a quarter of it, split per worker
  return 0;
}

}  // namespace

extern "C" int tf_engine_rows(tf_engine* e, tf_rows_fn fn, const void* params, int rows, int band_rows) {
  if (rows <= 0) return 0;
  int band = band_rows > 0 ? band_rows : e->cfg[TFE_CFG_BAND_ROWS];
  if (band <= 0) {   // about 8 tasks per worker for load balance
    band = rows / (e->cfg[TFE_CFG_THREADS] * 8);
    if (band < 1) band = 1;
  }
  e->fn = fn; e->params = params; e->rows = rows; e->band = band;
  return tf_pool_run(&e->pool, engine_task, e, (rows + band - 1) / band);
}

extern "C" uint8_t* tf_engine_alloc(tf_engine* e, size_t bytes) {
  if (e->nbufs >= (int)(sizeof(e->bufs) / sizeof(e->bufs[0]))) return nullptr;
  uint8_t* p = (uint8_t*)tf_alloc(bytes);
  if (p) e->bufs[e->nbufs++] = p;
  return p;
}

extern "C" uint8_t* tf_engine_vtcm(tf_engine* e, size_t offset, size_t bytes) {
  if (!e->vtcm.ptr) return nullptr;
  const size_t usable = e->vtcm.size - (size_t)e->vtcm_slice * e->cfg[TFE_CFG_THREADS];
  if (offset + bytes > usable) return nullptr;
  return (uint8_t*)e->vtcm.ptr + offset;
}

extern "C" int tf_engine_open(tf_engine** out, const int* cfg, int ncfg, const uint8_t* blob, int nblob, int64_t* info,
                              int ninfo) {
  *out = nullptr;
  if (ncfg < TFE_CFG_N || ninfo < 12) return TF_ERR_ARGS;
  for (int i = 0; i < ninfo; i++) info[i] = 0;
  const int pipe = cfg[TFE_CFG_PIPELINE];
  if (cfg[TFE_CFG_VERSION] != 1 || (pipe != TFE_PIPE_UPSAMPLE2X && pipe != TFE_PIPE_FLOW && pipe != TFE_PIPE_FRAME)) return TF_ERR_ARGS;
  const int W = cfg[TFE_CFG_W], H = cfg[TFE_CFG_H], C = cfg[TFE_CFG_C], T = cfg[TFE_CFG_THREADS];
  if (W < 1 || W > 8192 || H < 1 || H > 8192 || T < 1 || T > TF_POOL_MAX) return TF_ERR_ARGS;
  if (pipe == TFE_PIPE_UPSAMPLE2X && (W > 4096 || H > 4096 || C < 1 || C > 64)) return TF_ERR_ARGS;
  tf_engine* e = (tf_engine*)tf_alloc(sizeof(tf_engine));
  if (!e) return TF_ERR_NOMEM;
  memcpy(e->cfg, cfg, sizeof(int) * TFE_CFG_N);
  if (pipe == TFE_PIPE_FLOW || pipe == TFE_PIPE_FRAME) {   // FRAME: tf_flow in frame mode (tf_flow.cpp)
    int rc = tf_flow_open(&e->flow, cfg, blob, nblob, info, ninfo);
    if (rc) { tf_engine_close(e); return rc; }
    if (cfg[TFE_CFG_POWER] > 0) tf_power(e, cfg[TFE_CFG_POWER], nullptr);
    const uint64_t t0 = tf_ticks();
    rc = tf_pool_init(&e->pool, T, cfg[TFE_CFG_HOLD_HVX], 0);
    info[7] = (int64_t)(tf_ticks() - t0);
    if (rc) { tf_engine_close(e); return rc; }
    *out = e;
    return 0;
  }
  e->in_stride = (int)tf_round128(W);
  e->out_stride = 2 * e->in_stride;
  e->in_bytes = e->in_stride * H * C;
  e->out_bytes = e->out_stride * 2 * H * C;
  e->scratch_bytes = 64 * 1024;
  for (int k = 0; k < T; k++) {
    e->scratch[k] = (uint8_t*)tf_alloc(e->scratch_bytes);
    if (!e->scratch[k]) { tf_engine_close(e); return TF_ERR_NOMEM; }
  }
  int rc = 0;
  if (cfg[TFE_CFG_POWER] > 0) tf_power(e, cfg[TFE_CFG_POWER], nullptr);
  if (!cfg[TFE_CFG_VTCM_PER_RUN]) {
    rc = acquire_vtcm(e);
    if (rc) { tf_engine_close(e); return rc; }
  }
  const uint64_t t0 = tf_ticks();
  rc = tf_pool_init(&e->pool, T, cfg[TFE_CFG_HOLD_HVX], 0);
  const uint64_t t1 = tf_ticks();
  if (rc) { tf_engine_close(e); return rc; }
  info[0] = 0; info[1] = e->in_stride; info[2] = e->out_stride; info[3] = e->in_bytes; info[4] = e->out_bytes;
  info[5] = (int64_t)e->vtcm.acquire_ticks; info[6] = e->vtcm.ptr != nullptr; info[7] = (int64_t)(t1 - t0);
  info[8] = e->vtcm.size; info[9] = e->vtcm_slice;
  *out = e;
  return 0;
}

extern "C" int tf_engine_run(tf_engine* e, const uint8_t* in, int in_len, uint8_t* out, int out_len, int64_t* st,
                             int nst) {
  if (nst < TFE_ST_N) return TF_ERR_ARGS;
  for (int i = 0; i < nst; i++) st[i] = 0;
  if (e->flow) return TF_ERR_STATE;   // TFE_PIPE_FLOW runs through thorflow_frun
  if (in_len < e->in_bytes || out_len < e->out_bytes) return TF_ERR_ARGS;
  if (((uintptr_t)in & 127) || ((uintptr_t)out & 127)) return TF_ERR_ARGS;
  const uint64_t t0 = tf_ticks(), c0 = tf_pcycles();
  int rc = 0;
  if (e->cfg[TFE_CFG_VTCM_PER_RUN]) {
    const uint64_t v0 = tf_ticks();
    rc = acquire_vtcm(e);
    st[TFE_ST_VTCM_TICKS] += (int64_t)(tf_ticks() - v0);
    if (rc) return rc;
  }
  const uint64_t k0 = tf_ticks();
  // ---- stages of the pipeline (B and C: insert yours here, each one a tf_engine_rows call) ----
  tf_up2_params p;
  p.src = in; p.src_stride = e->in_stride; p.src_plane = e->in_stride * e->cfg[TFE_CFG_H];
  p.dst = out; p.dst_stride = e->out_stride; p.dst_plane = e->out_stride * 2 * e->cfg[TFE_CFG_H];
  p.W = e->cfg[TFE_CFG_W]; p.H = e->cfg[TFE_CFG_H]; p.planes = e->cfg[TFE_CFG_C];
  rc = tf_engine_rows(e, tf_k_upsample2x_rows, &p, 2 * p.H, 0);
  // ---- end of stages ----
  st[TFE_ST_KERNEL_TICKS] = (int64_t)(tf_ticks() - k0);
  if (rc == TF_ERR_HVX) st[TFE_ST_HVX_FAIL] = 1;
  if (e->cfg[TFE_CFG_VTCM_PER_RUN]) {
    const uint64_t v0 = tf_ticks();
    tf_vtcm_release(&e->vtcm);
    st[TFE_ST_VTCM_TICKS] += (int64_t)(tf_ticks() - v0);
  }
  st[TFE_ST_PCYCLES] = (int64_t)(tf_pcycles() - c0);
  st[TFE_ST_TOTAL_TICKS] = (int64_t)(tf_ticks() - t0);
  return rc;
}

extern "C" void tf_engine_close(tf_engine* e) {
  if (!e) return;
  if (e->pool.n) tf_pool_destroy(&e->pool);
  if (e->flow) tf_flow_close(e->flow);
  tf_vtcm_release(&e->vtcm);
  if (e->cfg[TFE_CFG_POWER] > 0) tf_power(e, 0, nullptr);
  for (int k = 0; k < TF_POOL_MAX; k++) if (e->scratch[k]) free(e->scratch[k]);
  for (int k = 0; k < e->nbufs; k++) free(e->bufs[k]);
  free(e);
}
