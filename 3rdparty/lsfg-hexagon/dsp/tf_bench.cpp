// SPDX-License-Identifier: GPL-3.0-or-later
// Microbenchmarks of the thorflow library (DSP side). Ids and arguments: tf_bench.h.
#include <math.h>

#include "tf_bench.h"
#include "tf_engine.h"   // TFB_ENGINE_POWER
#include "tf_session.h"

namespace {

inline int A(const int* a, int n, int i, int def) { return i < n ? a[i] : def; }

struct Lcg {
  uint32_t s;
  explicit Lcg(uint32_t seed) : s(seed * 2654435761u + 12345u) {}
  uint32_t next() { s = s * 1664525u + 1013904223u; return s ^ (s >> 16); }
};

int cmp_u64(const void* a, const void* b) {
  const uint64_t x = *(const uint64_t*)a, y = *(const uint64_t*)b;
  return x < y ? -1 : x > y;
}

uint32_t vreduce(HVX_Vector v) {
  uint32_t tmp[32] __attribute__((aligned(128)));
  *(HVX_Vector*)tmp = v;
  uint32_t s = 0;
  for (int i = 0; i < 32; i++) s += tmp[i] * (2 * i + 1);
  return s;
}

// ---------------------------------------------------------------- clock
int bench_clock(const int* a, int na, int64_t* r) {
  const uint32_t n = (uint32_t)A(a, na, 0, 10000000);
  if (n < 1) return TF_ERR_ARGS;
  uint32_t x = 0;
  const uint64_t t0 = tf_ticks(), c0 = tf_pcycles();
  __asm__ __volatile__(
      "loop0(1f, %1)\n"
      "1: { %0 = add(%0, #1) }:endloop0\n"
      : "+r"(x)
      : "r"(n)
      : "lc0", "sa0", "usr");
  const uint64_t c1 = tf_pcycles(), t1 = tf_ticks();
  r[0] = (int64_t)(t1 - t0); r[1] = (int64_t)(c1 - c0); r[2] = n; r[3] = x;
  return 0;
}

// ---------------------------------------------------------------- HVX op rate
int bench_hvx(const int* a, int na, int64_t* r) {
  const int dep = A(a, na, 0, 0);
  const int n = A(a, na, 1, 1000000);
  const HVX_Vector inc = Q6_V_vsplat_R(1);
  HVX_Vector v0 = Q6_V_vsplat_R(0), v1 = Q6_V_vsplat_R(1), v2 = Q6_V_vsplat_R(2), v3 = Q6_V_vsplat_R(3);
  HVX_Vector v4 = Q6_V_vsplat_R(4), v5 = Q6_V_vsplat_R(5), v6 = Q6_V_vsplat_R(6), v7 = Q6_V_vsplat_R(7);
  uint64_t t0, t1, c0, c1;
  if (!dep) {
    t0 = tf_ticks(); c0 = tf_pcycles();
    for (int i = 0; i < n; i++) {
      v0 = Q6_Vw_vadd_VwVw(v0, inc); v1 = Q6_Vw_vadd_VwVw(v1, inc);
      v2 = Q6_Vw_vadd_VwVw(v2, inc); v3 = Q6_Vw_vadd_VwVw(v3, inc);
      v4 = Q6_Vw_vadd_VwVw(v4, inc); v5 = Q6_Vw_vadd_VwVw(v5, inc);
      v6 = Q6_Vw_vadd_VwVw(v6, inc); v7 = Q6_Vw_vadd_VwVw(v7, inc);
    }
    c1 = tf_pcycles(); t1 = tf_ticks();
  } else {
    t0 = tf_ticks(); c0 = tf_pcycles();
    for (int i = 0; i < n; i++) {
      v0 = Q6_Vw_vadd_VwVw(v0, inc); v0 = Q6_Vw_vadd_VwVw(v0, v1);
      v0 = Q6_Vw_vadd_VwVw(v0, inc); v0 = Q6_Vw_vadd_VwVw(v0, v2);
      v0 = Q6_Vw_vadd_VwVw(v0, inc); v0 = Q6_Vw_vadd_VwVw(v0, v3);
      v0 = Q6_Vw_vadd_VwVw(v0, inc); v0 = Q6_Vw_vadd_VwVw(v0, v4);
    }
    c1 = tf_pcycles(); t1 = tf_ticks();
  }
  HVX_Vector s = Q6_V_vxor_VV(Q6_V_vxor_VV(Q6_V_vxor_VV(v0, v1), Q6_V_vxor_VV(v2, v3)),
                              Q6_V_vxor_VV(Q6_V_vxor_VV(v4, v5), Q6_V_vxor_VV(v6, v7)));
  r[0] = (int64_t)(t1 - t0); r[1] = (int64_t)(c1 - c0); r[2] = (int64_t)n * 8; r[3] = vreduce(s);
  return 0;
}

// ---------------------------------------------------------------- scattered loads
int bench_loads(tf_session* s, const int* a, int na, int64_t* r) {
  const int mode = A(a, na, 0, 0);
  const int n = A(a, na, 1, 4096) & ~7;
  const int bytes = A(a, na, 2, 1 << 20);
  const int cold = A(a, na, 3, 1);
  const int where = A(a, na, 4, 0);
  if (n < 8 || n > (1 << 24) || bytes < 4096 || bytes > (8 << 20)) return TF_ERR_ARGS;
  uint8_t* img;
  uint8_t* own = nullptr;
  if (where == 1) {
    if (!s->vtcm.ptr || s->vtcm.size < (unsigned)bytes + 256) return TF_ERR_VTCM;
    img = (uint8_t*)s->vtcm.ptr;
  } else {
    own = (uint8_t*)tf_alloc(bytes);
    if (!own) return TF_ERR_NOMEM;
    img = own;
  }
  for (int i = 0; i < bytes; i += 4) *(uint32_t*)(img + i) = (uint32_t)i * 2654435761u;
  const int T = 4096;
  uint32_t* off = (uint32_t*)tf_alloc(T * 4);
  if (!off) { free(own); return TF_ERR_NOMEM; }
  Lcg g(7);
  for (int i = 0; i < T; i++) {
    uint32_t o;
    if (mode == 2) o = (uint32_t)((i * 128 + 3) % (bytes - 256));
    else o = g.next() % (uint32_t)(bytes - 256);
    if (mode == 1) o &= ~127u;
    off[i] = o;
  }
  if (cold && where == 0) { tf_cache_flush(img, bytes); tf_cache_invalidate(img, bytes); }
  HVX_Vector a0 = Q6_V_vzero(), a1 = Q6_V_vzero(), a2 = Q6_V_vzero(), a3 = Q6_V_vzero();
  uint64_t t0, t1, c0, c1;
  if (mode == 1) {
    t0 = tf_ticks(); c0 = tf_pcycles();
    for (int i = 0; i < n; i += 4) {
      const uint32_t* o = off + (i & (T - 1));
      a0 = Q6_V_vxor_VV(a0, *(const HVX_Vector*)(img + o[0]));
      a1 = Q6_V_vxor_VV(a1, *(const HVX_Vector*)(img + o[1]));
      a2 = Q6_V_vxor_VV(a2, *(const HVX_Vector*)(img + o[2]));
      a3 = Q6_V_vxor_VV(a3, *(const HVX_Vector*)(img + o[3]));
    }
    c1 = tf_pcycles(); t1 = tf_ticks();
  } else {
    t0 = tf_ticks(); c0 = tf_pcycles();
    for (int i = 0; i < n; i += 4) {
      const uint32_t* o = off + (i & (T - 1));
      a0 = Q6_V_vxor_VV(a0, *(const HVX_UVector*)(img + o[0]));
      a1 = Q6_V_vxor_VV(a1, *(const HVX_UVector*)(img + o[1]));
      a2 = Q6_V_vxor_VV(a2, *(const HVX_UVector*)(img + o[2]));
      a3 = Q6_V_vxor_VV(a3, *(const HVX_UVector*)(img + o[3]));
    }
    c1 = tf_pcycles(); t1 = tf_ticks();
  }
  r[0] = (int64_t)(t1 - t0); r[1] = (int64_t)(c1 - c0); r[2] = n;
  r[3] = vreduce(Q6_V_vxor_VV(Q6_V_vxor_VV(a0, a1), Q6_V_vxor_VV(a2, a3)));
  free(off);
  free(own);
  return 0;
}

// ---------------------------------------------------------------- copies
void hvx_copy(uint8_t* __restrict d, const uint8_t* __restrict src, int bytes, bool pf) {
  HVX_Vector* dv = (HVX_Vector*)d;
  const HVX_Vector* sv = (const HVX_Vector*)src;
  const int nv = bytes / 128;
  for (int i = 0; i < nv; i += 32) {          // 4 KB per step
    if (pf && (i + 64) * 128 < bytes) tf_l2fetch(src + (i + 64) * 128, 4096, 4096, 1);   // 8 KB ahead
    for (int k = 0; k < 32; k += 4) {
      HVX_Vector x0 = sv[i + k], x1 = sv[i + k + 1], x2 = sv[i + k + 2], x3 = sv[i + k + 3];
      dv[i + k] = x0; dv[i + k + 1] = x1; dv[i + k + 2] = x2; dv[i + k + 3] = x3;
    }
  }
}

int bench_copy(tf_session* s, const int* a, int na, int64_t* r) {
  const int bytes = A(a, na, 0, 1 << 20) & ~4095;
  const int reps = A(a, na, 1, 5);
  const int method = A(a, na, 2, 0);
  const int to_vtcm = A(a, na, 3, 0);
  const int cold = A(a, na, 4, 1);
  if (bytes < 4096 || bytes > (16 << 20) || reps < 1 || reps > 64) return TF_ERR_ARGS;
  uint8_t* src = (uint8_t*)tf_alloc(bytes);
  uint8_t* own = nullptr;
  uint8_t* dst;
  if (to_vtcm) {
    if (!s->vtcm.ptr || s->vtcm.size < (unsigned)bytes) { free(src); return TF_ERR_VTCM; }
    dst = (uint8_t*)s->vtcm.ptr;
  } else {
    own = (uint8_t*)tf_alloc(bytes);
    dst = own;
  }
  if (!src || !dst) { free(src); free(own); return TF_ERR_NOMEM; }
  for (int i = 0; i < bytes; i += 4) *(uint32_t*)(src + i) = (uint32_t)i * 2246822519u;
  uint64_t dt[64], dc[64];
  for (int k = 0; k < reps; k++) {
    if (cold) {
      tf_cache_flush(src, bytes); tf_cache_invalidate(src, bytes);
      if (!to_vtcm) { tf_cache_flush(dst, bytes); tf_cache_invalidate(dst, bytes); }
    }
    const uint64_t t0 = tf_ticks(), c0 = tf_pcycles();
    if (method == 0) memcpy(dst, src, bytes);
    else hvx_copy(dst, src, bytes, method == 2);
    dc[k] = tf_pcycles() - c0; dt[k] = tf_ticks() - t0;
  }
  int bad = memcmp(dst, src, bytes) != 0;
  uint64_t st[64];
  memcpy(st, dt, sizeof(uint64_t) * reps);
  qsort(st, reps, sizeof(uint64_t), cmp_u64);
  int best = 0;
  for (int k = 1; k < reps; k++) if (dt[k] < dt[best]) best = k;
  r[0] = (int64_t)dt[best]; r[1] = (int64_t)dc[best]; r[2] = (int64_t)st[reps / 2]; r[3] = bytes; r[4] = bad;
  free(src); free(own);
  return 0;
}

// ---------------------------------------------------------------- VTCM
int bench_vtcm_acquire(tf_session* s, const int* a, int na, int64_t* r) {
  const int bytes = A(a, na, 0, 4 << 20);
  const int timeout = A(a, na, 1, 10000);
  if (bytes == 0) { r[0] = 0; return 0; }
  int rc = tf_vtcm_acquire(&s->vtcm, (unsigned)bytes, (unsigned)timeout);
  r[0] = rc; r[1] = (int64_t)s->vtcm.acquire_ticks; r[2] = s->vtcm.size; r[3] = s->vtcm.ptr != nullptr;
  r[4] = (int64_t)(uintptr_t)s->vtcm.ptr;
  return 0;
}

int bench_vtcm_release(tf_session* s, int64_t* r) {
  int rc = tf_vtcm_release(&s->vtcm);
  r[0] = rc; r[1] = (int64_t)s->vtcm.release_ticks;
  return 0;
}

int bench_info(int64_t* r, int nres) {
  for (int i = 0; i < nres; i++) r[i] = -1;
  r[0] = qurt_hvx_get_units();
  r[1] = qurt_hvx_get_mode();
  unsigned int total = 0, avail = 0;
  compute_res_vtcm_page_t tl, al;
  memset(&tl, 0, sizeof(tl)); memset(&al, 0, sizeof(al));
  int rc = HAP_compute_res_query_VTCM(0, &total, &tl, &avail, &al);
  r[2] = total; r[3] = avail;
  unsigned int caps = 0;
  r[4] = HAP_compute_res_query_capability(HAP_COMPUTE_RES_PREEMPTION_CAPABILITY, &caps) == 0 ? (int64_t)caps : -2;
  r[5] = rc;
  if (nres >= 14) {
    r[6] = tl.page_list[0].page_size; r[7] = tl.page_list[0].num_pages;
    r[8] = tl.page_list[1].page_size; r[9] = tl.page_list[1].num_pages;
    r[10] = al.page_list[0].page_size; r[11] = al.page_list[0].num_pages;
    r[12] = al.page_list[1].page_size; r[13] = al.page_list[1].num_pages;
  }
  return 0;
}

}  // namespace

// ---------------------------------------------------------------- gather / scatter / threads: tf_bench_gather.cpp
extern "C" int tf_bench_gather(tf_session* s, const int* a, int na, int64_t* r, int nres);
extern "C" int tf_bench_scatter(tf_session* s, const int* a, int na, int64_t* r, int nres);
extern "C" int tf_bench_threads(tf_session* s, const int* a, int na, int64_t* r, int nres);
extern "C" int tf_bench_hvxlock(const int* a, int na, int64_t* r, int nres);

// TFB_ACCORDER: do three-vector-source accumulates stall unless their accumulator came from the
// packet just before? 64 vrmpy(Vu.ub, Vv.ub) accumulates per iteration in explicit packets:
//   mode 0 (A)  one per packet, accumulators v0..v7 round robin (every packet a different accumulator)
//   mode 1 (B)  one per packet, each accumulator in 4 consecutive packets, then the next
//   mode 2 (A2) two per packet (both multiply units), pairs (v0,v1) (v2,v3) .. round robin
//   mode 3 (B2) two per packet, each pair in 4 consecutive packets
// res: [pcycles, ticks, vrmpy issued]
#define ACC1(a) "{ v" #a ".uw += vrmpy(v8.ub,v9.ub) }\n"
#define ACC2(a, b) "{ v" #a ".uw += vrmpy(v8.ub,v9.ub)\n v" #b ".uw += vrmpy(v10.ub,v11.ub) }\n"
#define RR8 ACC1(0) ACC1(1) ACC1(2) ACC1(3) ACC1(4) ACC1(5) ACC1(6) ACC1(7)
#define CO8 ACC1(0) ACC1(0) ACC1(0) ACC1(0) ACC1(1) ACC1(1) ACC1(1) ACC1(1)
#define CO8b ACC1(2) ACC1(2) ACC1(2) ACC1(2) ACC1(3) ACC1(3) ACC1(3) ACC1(3)
#define CO8c ACC1(4) ACC1(4) ACC1(4) ACC1(4) ACC1(5) ACC1(5) ACC1(5) ACC1(5)
#define CO8d ACC1(6) ACC1(6) ACC1(6) ACC1(6) ACC1(7) ACC1(7) ACC1(7) ACC1(7)
#define RR2 ACC2(0, 1) ACC2(2, 3) ACC2(4, 5) ACC2(6, 7)
#define CO2 ACC2(0, 1) ACC2(0, 1) ACC2(0, 1) ACC2(0, 1) ACC2(2, 3) ACC2(2, 3) ACC2(2, 3) ACC2(2, 3) \
            ACC2(4, 5) ACC2(4, 5) ACC2(4, 5) ACC2(4, 5) ACC2(6, 7) ACC2(6, 7) ACC2(6, 7) ACC2(6, 7)
#define VCLOB "v0", "v1", "v2", "v3", "v4", "v5", "v6", "v7"
static int bench_accorder(const int* a, int na, int64_t* r) {
  const int mode = A(a, na, 0, 0), iters = A(a, na, 1, 20000);
  __asm__ __volatile__("v8 = vsplat(%0)\n v9 = vsplat(%0)\n v10 = vsplat(%0)\n v11 = vsplat(%0)\n" : : "r"(0x01010101) : "v8", "v9", "v10", "v11");
  const uint64_t t0 = tf_ticks(), c0 = tf_pcycles();
  for (int i = 0; i < iters; i++) {
    switch (mode) {   // 64 vrmpy each
      case 0: __asm__ __volatile__(RR8 RR8 RR8 RR8 RR8 RR8 RR8 RR8 : : : VCLOB); break;
      case 1: __asm__ __volatile__(CO8 CO8b CO8c CO8d CO8 CO8b CO8c CO8d : : : VCLOB); break;
      case 2: __asm__ __volatile__(RR2 RR2 RR2 RR2 RR2 RR2 RR2 RR2 : : : VCLOB); break;
      default: __asm__ __volatile__(CO2 CO2 : : : VCLOB); break;
    }
  }
  r[0] = (int64_t)(tf_pcycles() - c0); r[1] = (int64_t)(tf_ticks() - t0); r[2] = (int64_t)iters * 64;
  return 0;
}
extern "C" int tf_bench_run_hvx(tf_session* s, int id, const int* args, int nargs, int64_t* res, int nres);

extern "C" int tf_bench_run(tf_session* s, int id, const int* args, int nargs, int64_t* res, int nres) {
  if (nres < 16) return TF_ERR_ARGS;
  for (int i = 0; i < nres; i++) res[i] = 0;
  // Benchmarks that run HVX on the calling (FastRPC) thread hold an HVX context for their duration.
  const bool hvx = id == TFB_HVX || id == TFB_LOADS || id == TFB_COPY || id == TFB_GATHER || id == TFB_SCATTER || id == TFB_ACCORDER;
  if (hvx) {
    if (qurt_hvx_lock(QURT_HVX_MODE_128B) != QURT_EOK) return TF_ERR_HVX;
    int rc = tf_bench_run_hvx(s, id, args, nargs, res, nres);
    qurt_hvx_unlock();
    return rc;
  }
  return tf_bench_run_hvx(s, id, args, nargs, res, nres);
}

extern "C" int tf_bench_run_hvx(tf_session* s, int id, const int* args, int nargs, int64_t* res, int nres) {
  switch (id) {
    case TFB_INFO: return bench_info(res, nres);
    case TFB_POWER: {
      const int mode = A(args, nargs, 0, 1);
      int rc = tf_power(s, mode, res);
      s->power_mode = mode;
      return rc ? 0 : 0;   // the rcs are in res
    }
    case TFB_CLOCK: return bench_clock(args, nargs, res);
    case TFB_HVX: return bench_hvx(args, nargs, res);
    case TFB_LOADS: return bench_loads(s, args, nargs, res);
    case TFB_COPY: return bench_copy(s, args, nargs, res);
    case TFB_VTCM_ACQUIRE: return bench_vtcm_acquire(s, args, nargs, res);
    case TFB_VTCM_RELEASE: return bench_vtcm_release(s, res);
    case TFB_GATHER: return tf_bench_gather(s, args, nargs, res, nres);
    case TFB_SCATTER: return tf_bench_scatter(s, args, nargs, res, nres);
    case TFB_THREADS: return tf_bench_threads(s, args, nargs, res, nres);
    case TFB_HVXLOCK: return tf_bench_hvxlock(args, nargs, res, nres);
    case TFB_ACCORDER: return bench_accorder(args, nargs, res);
    case TFB_ENGINE_POWER: {   // re-vote the open engine's power under its own client context (tf_engine_open's)
      if (!s->eng) return TF_ERR_STATE;
      const int mode = A(args, nargs, 0, 1);
      if ((mode & 15) < 1 || (mode & 15) > 2) return TF_ERR_ARGS;
      const uint64_t t0 = tf_ticks();
      tf_power(s->eng, mode, res);
      res[2] = (int64_t)(tf_ticks() - t0);
      s->eng->cfg[TFE_CFG_POWER] = mode;   // still dropped at close (mode > 0)
      return 0;   // the rcs are in res[0..1]
    }
    default: return TF_ERR_ARGS;
  }
}
