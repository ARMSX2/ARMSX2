// SPDX-License-Identifier: GPL-3.0-or-later
// VTCM gather/scatter, thread-scaling and HVX-lock benchmarks of the thorflow library (DSP side).
// Gather semantics (V73 HVX PRM 80-N2040-54 sections 3.3, 3.9.8, 6.5): region [Rt, Rt+Mu] in one VTCM page, byte
// offsets (halfword offsets reach 64 KB), element addresses need not be aligned, offsets outside the region are
// dropped, the destination is an aligned vector in VTCM. Peak per the manual: one gather per 2 packets conflict-free,
// one per 6 random; latency 24 / 48 packets; address bits [10:3] decide bank conflicts.
#include <math.h>

#include "tf_bench.h"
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

constexpr int IW = 480, IH = 270, ROWB = IW * 8, PLANE = IW * IH;
constexpr int T = 1024;          // distinct gathers in the offset table
constexpr int RING = 64;         // destination slots

inline int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

// Absolute byte offset (from the image start) of element e of gather g.
uint32_t gen_offset(int pattern, int esize, int E, int g, int e, uint32_t img_bytes, Lcg& rng, uint32_t vh_rand_base) {
  switch (pattern) {
    case TFG_SEQ:
      return (uint32_t)(((uint64_t)g * E * esize + (uint64_t)e * esize) % (img_bytes - 256));
    case TFG_WARP_HWC8:
    case TFG_WARP_PLANAR: {
      const bool planar = pattern == TFG_WARP_PLANAR;
      const int groups = planar ? 8 : 8 / esize;   // HWC8: channel groups of esize bytes; planar: channels
      const int F = planar ? 16 : 4 * groups;
      const int t = g / F, f = g % F;
      const int tpr = (IW + E - 1) / E;
      const int y = (t / tpr) % IH;
      const int x = clampi((t % tpr) * E + e, 0, IW - 1);
      const float dx = 37.0f * sinf(6.2831853f * x / 480.0f * 1.3f + y / 50.0f);
      const float dy = 12.0f * cosf(6.2831853f * y / 270.0f * 1.7f + x / 90.0f);
      const int tx = clampi(x + (int)floorf(dx), 0, IW - 2), ty = clampi(y + (int)floorf(dy), 0, IH - 2);
      uint32_t o;
      if (planar) {
        const int r = f >> 3, ch = f & 7;
        o = (uint32_t)(ch * PLANE + (ty + r) * IW + tx);
      } else {
        const int c = f / groups, grp = f % groups;
        o = (uint32_t)(((ty + (c >> 1)) * IW + tx + (c & 1)) * 8 + grp * esize);
      }
      return o % (img_bytes - 256);
    }
    case TFG_SHIFT_HWC8: {   // the HWC8 fetch order with a pure translation per tile: no duplicate texels in a gather
      const int groups = 8 / esize, F = 4 * groups;
      const int t = g / F, f = g % F;
      const int tpr = (IW + E - 1) / E;
      const int y = (t / tpr) % IH;
      const int x = clampi((t % tpr) * E + e, 0, IW - 1);
      const int tx = clampi(x + 17, 0, IW - 2), ty = clampi(y + 5, 0, IH - 2);
      const int c = f / groups, grp = f % groups;
      return (uint32_t)(((ty + (c >> 1)) * IW + tx + (c & 1)) * 8 + grp * esize) % (img_bytes - 256);
    }
    case TFG_WARP_PAIRS: {   // planar "pair image": 2 bytes per pixel = (I[x], I[x+1]), 4 channels in the 1 MB image;
                             // element = the horizontal texel pair at even offsets; same displacement as TFG_WARP_*
      const int F = 8;   // 2 rows x 4 channels
      const int t = g / F, f = g % F;
      const int tpr = (IW + E - 1) / E;
      const int y = (t / tpr) % IH;
      const int x = clampi((t % tpr) * E + e, 0, IW - 1);
      const float dx = 37.0f * sinf(6.2831853f * x / 480.0f * 1.3f + y / 50.0f);
      const float dy = 12.0f * cosf(6.2831853f * y / 270.0f * 1.7f + x / 90.0f);
      const int tx = clampi(x + (int)floorf(dx), 0, IW - 2), ty = clampi(y + (int)floorf(dy), 0, IH - 2);
      const int r = f >> 2, ch = f & 3;
      return (uint32_t)((ch * PLANE + (ty + r) * IW + tx) * 2) % (img_bytes - 256);
    }
    case TFG_RANDOM:
      if (vh_rand_base != 0xffffffffu) return (vh_rand_base + rng.next() % 65530u) & ~(uint32_t)(esize - 1);
      return (rng.next() % (img_bytes - 256)) & ~(uint32_t)(esize - 1);
    case TFG_COLUMN: {
      const int rows = vh_rand_base != 0xffffffffu ? 17 : IH;
      return (uint32_t)((((g / 8) + e % rows) % IH) * ROWB + (g * 8) % ROWB) % (img_bytes - 256);
    }
    case TFG_SAME:
    default:
      return (uint32_t)((g * 128) % (img_bytes - 256));
  }
}

struct GatherSetup {
  uint8_t* img;        // VTCM
  uint32_t img_bytes;
  HVX_Vector* ring;    // VTCM, RING slots (+ per-worker rings for the thread benchmark)
  HVX_Vector* check;   // VTCM, 64 slots
  HVX_Vector* tab;     // VTCM, offset table (T vectors, or 2T for Ww)
  uint32_t* base;      // DDR, per-gather base offset (vh)
  int form, E, esize;
  int clamped;
  int dups;            // elements whose address repeats an earlier element of the same gather (all T gathers)
};

// Lay out the session's VTCM and generate the image and the offset table.
int gather_setup(tf_session* s, GatherSetup& G, int form, int pattern, uint32_t img_bytes, uint32_t seed, int rings) {
  memset(&G, 0, sizeof(G));
  G.form = form;
  G.E = form == 1 ? 32 : 64;
  G.esize = form == 1 ? 4 : 2;
  const uint32_t ib = (uint32_t)tf_round128(img_bytes);
  const uint32_t tab_bytes = (uint32_t)(form == 2 ? 2 * T * 128 : T * 128);
  const uint32_t need = ib + (uint32_t)rings * RING * 128 + 64 * 128 + tab_bytes;
  if (!s->vtcm.ptr || s->vtcm.size < need) return TF_ERR_VTCM;
  if (img_bytes < 65536 + 256) return TF_ERR_ARGS;
  uint8_t* v = (uint8_t*)s->vtcm.ptr;
  G.img = v; G.img_bytes = img_bytes;
  G.ring = (HVX_Vector*)(v + ib);
  G.check = (HVX_Vector*)(v + ib + rings * RING * 128);
  G.tab = (HVX_Vector*)(v + ib + rings * RING * 128 + 64 * 128);
  G.base = (uint32_t*)tf_alloc(T * 4);
  if (!G.base) return TF_ERR_NOMEM;
  for (uint32_t i = 0; i < img_bytes; i += 4) *(uint32_t*)(v + i) = i * 2654435761u + (i >> 7);
  Lcg rng(seed);
  uint32_t offs[64];
  for (int g = 0; g < T; g++) {
    const uint32_t rb = form == 0 ? (rng.next() % (img_bytes - 65536 - 256)) : 0xffffffffu;
    uint32_t mn = 0xffffffffu;
    for (int e = 0; e < G.E; e++) {
      offs[e] = gen_offset(pattern, G.esize, G.E, g, e, img_bytes, rng, rb);
      if (offs[e] < mn) mn = offs[e];
    }
    for (int e = 1; e < G.E; e++)
      for (int k = 0; k < e; k++) if (offs[k] == offs[e]) { G.dups++; break; }
    if (form == 0) {   // halfword offsets relative to a per-gather base
      G.base[g] = mn;
      uint16_t* t16 = (uint16_t*)&G.tab[g];
      for (int e = 0; e < 64; e++) {
        uint32_t rel = offs[e] - mn;
        if (rel > 65534) { rel = 0; G.clamped++; }
        t16[e] = (uint16_t)rel;
      }
    } else if (form == 1) {
      uint32_t* t32 = (uint32_t*)&G.tab[g];
      for (int e = 0; e < 32; e++) t32[e] = offs[e];
    } else {           // Ww: 64 word offsets in a vector pair, element e in vector e / 32, lane e % 32
      uint32_t* t32 = (uint32_t*)&G.tab[2 * g];
      for (int e = 0; e < 64; e++) t32[e] = offs[e];
    }
  }
  return 0;
}

inline void do_gather_tab(const GatherSetup& G, const HVX_Vector* tab, HVX_Vector* dst, int t) {
  const uint32_t mu_full = G.img_bytes - 1;
  if (G.form == 0) {
    Q6_vgather_ARMVh(dst, (uint32_t)(uintptr_t)(G.img + G.base[t]), 65535u, tab[t]);
  } else if (G.form == 1) {
    Q6_vgather_ARMVw(dst, (uint32_t)(uintptr_t)G.img, mu_full, tab[t]);
  } else {
    HVX_VectorPair p = Q6_W_vcombine_VV(tab[2 * t + 1], tab[2 * t]);
    Q6_vgather_ARMWw(dst, (uint32_t)(uintptr_t)G.img, mu_full, p);
  }
}
inline void do_gather(const GatherSetup& G, HVX_Vector* dst, int t) { do_gather_tab(G, G.tab, dst, t); }

uint32_t vsum(HVX_Vector v) {
  uint32_t tmp[32] __attribute__((aligned(128)));
  *(HVX_Vector*)tmp = v;
  uint32_t s = 0;
  for (int i = 0; i < 32; i++) s += tmp[i] * (2 * i + 1);
  return s;
}

// n gathers (multiple of 4), 4 per iteration, offsets from tab (VTCM or DDR) starting at table index t_off; with
// lag > 0 (multiple of 4) the 4 results of the gathers `lag` earlier are loaded and folded into the checksum.
template <int FORM>
HVX_Vector gather_run(const GatherSetup& G, const HVX_Vector* tab, HVX_Vector* ring, int n, int lag, int t_off) {
  const uint32_t img = (uint32_t)(uintptr_t)G.img;
  const uint32_t mu = FORM == 0 ? 65535u : G.img_bytes - 1;
  const uint32_t* base = G.base;
  HVX_Vector acc = Q6_V_vzero();
  for (int i = 0; i < n; i += 4) {
    const int t = (i + t_off) & (T - 1);
    HVX_Vector* d = ring + (i & (RING - 1));
    if (FORM == 0) {
      Q6_vgather_ARMVh(d + 0, img + base[t + 0], mu, tab[t + 0]);
      Q6_vgather_ARMVh(d + 1, img + base[t + 1], mu, tab[t + 1]);
      Q6_vgather_ARMVh(d + 2, img + base[t + 2], mu, tab[t + 2]);
      Q6_vgather_ARMVh(d + 3, img + base[t + 3], mu, tab[t + 3]);
    } else if (FORM == 1) {
      Q6_vgather_ARMVw(d + 0, img, mu, tab[t + 0]);
      Q6_vgather_ARMVw(d + 1, img, mu, tab[t + 1]);
      Q6_vgather_ARMVw(d + 2, img, mu, tab[t + 2]);
      Q6_vgather_ARMVw(d + 3, img, mu, tab[t + 3]);
    } else {
      Q6_vgather_ARMWw(d + 0, img, mu, Q6_W_vcombine_VV(tab[2 * t + 1], tab[2 * t + 0]));
      Q6_vgather_ARMWw(d + 1, img, mu, Q6_W_vcombine_VV(tab[2 * t + 3], tab[2 * t + 2]));
      Q6_vgather_ARMWw(d + 2, img, mu, Q6_W_vcombine_VV(tab[2 * t + 5], tab[2 * t + 4]));
      Q6_vgather_ARMWw(d + 3, img, mu, Q6_W_vcombine_VV(tab[2 * t + 7], tab[2 * t + 6]));
    }
    if (lag > 0 && i >= lag) {
      const HVX_Vector* rb = ring + ((i - lag) & (RING - 1));
      acc = Q6_V_vxor_VV(acc, Q6_V_vxor_VV(Q6_V_vxor_VV(rb[0], rb[1]), Q6_V_vxor_VV(rb[2], rb[3])));
    }
  }
  return acc;
}

// The same with the word form and offsets kept in registers (the table's first 4 entries plus a step per round).
HVX_Vector gather_regs(const GatherSetup& G, HVX_Vector* ring, int n, int lag) {
  const uint32_t img = (uint32_t)(uintptr_t)G.img;
  const uint32_t mu = G.img_bytes - 1;
  HVX_Vector o0 = G.tab[0], o1 = G.tab[1], o2 = G.tab[2], o3 = G.tab[3];
  const HVX_Vector step = Q6_V_vsplat_R(8), mask = Q6_V_vsplat_R(0x7ffff);
  HVX_Vector acc = Q6_V_vzero();
  for (int i = 0; i < n; i += 4) {
    HVX_Vector* d = ring + (i & (RING - 1));
    Q6_vgather_ARMVw(d + 0, img, mu, o0);
    Q6_vgather_ARMVw(d + 1, img, mu, o1);
    Q6_vgather_ARMVw(d + 2, img, mu, o2);
    Q6_vgather_ARMVw(d + 3, img, mu, o3);
    o0 = Q6_V_vand_VV(Q6_Vw_vadd_VwVw(o0, step), mask); o1 = Q6_V_vand_VV(Q6_Vw_vadd_VwVw(o1, step), mask);
    o2 = Q6_V_vand_VV(Q6_Vw_vadd_VwVw(o2, step), mask); o3 = Q6_V_vand_VV(Q6_Vw_vadd_VwVw(o3, step), mask);
    if (lag > 0 && i >= lag) {
      const HVX_Vector* rb = ring + ((i - lag) & (RING - 1));
      acc = Q6_V_vxor_VV(acc, Q6_V_vxor_VV(Q6_V_vxor_VV(rb[0], rb[1]), Q6_V_vxor_VV(rb[2], rb[3])));
    }
  }
  return acc;
}

}  // namespace

extern "C" int tf_bench_gather(tf_session* s, const int* a, int na, int64_t* r, int nres) {
  const int form = A(a, na, 0, 1);
  const int pattern = A(a, na, 1, TFG_WARP_HWC8);
  const int n = A(a, na, 2, 100000);
  const int lag = A(a, na, 3, 16);
  const uint32_t img_bytes = (uint32_t)A(a, na, 4, IW * IH * 8);
  const uint32_t seed = (uint32_t)A(a, na, 5, 1);
  const int src = A(a, na, 6, 0);   // offsets: 0 = table in VTCM, 1 = table in DDR (L2), 2 = in registers (no loads)
  if (form < 0 || form > 2 || n < 64 || n > (1 << 26) || lag < 0 || lag >= RING || src < 0 || src > 2) return TF_ERR_ARGS;
  GatherSetup G;
  int rc = gather_setup(s, G, form, pattern, img_bytes, seed, 1);
  if (rc) return rc;
  // correctness of the first 64 gathers against scalar reads
  for (int g = 0; g < 64; g++) do_gather(G, &G.check[g], g);
  int64_t bad = 0, bad_alt = 0, bad_but_aligned_down = 0;
  for (int g = 0; g < 64; g++) {
    const volatile uint8_t* got = (const volatile uint8_t*)&G.check[g];
    for (int e = 0; e < G.E; e++) {
      uint32_t off;
      if (form == 0) off = G.base[g] + ((const uint16_t*)&G.tab[g])[e];
      else if (form == 1) off = ((const uint32_t*)&G.tab[g])[e];
      else off = ((const uint32_t*)&G.tab[2 * g])[e];
      uint32_t want = 0, have = 0;
      for (int b = 0; b < G.esize; b++) { want |= (uint32_t)G.img[off + b] << (8 * b); have |= (uint32_t)got[e * G.esize + b] << (8 * b); }
      if (want != have) {
        bad++;
        const uint32_t od = off & ~(uint32_t)(G.esize - 1);
        uint32_t wd = 0;
        for (int b = 0; b < G.esize; b++) wd |= (uint32_t)G.img[od + b] << (8 * b);
        if (wd == have) bad_but_aligned_down++;
      }
      if (form == 2) {  // alternative pair layout: element e from vector e & 1, lane e >> 1
        const uint32_t off2 = ((const uint32_t*)&G.tab[2 * g + (e & 1)])[e >> 1];
        uint32_t want2 = 0;
        for (int b = 0; b < 2; b++) want2 |= (uint32_t)G.img[off2 + b] << (8 * b);
        if (want2 != have) bad_alt++;
      }
    }
  }
  HVX_Vector acc = Q6_V_vzero();
  HVX_Vector* ddr_tab = nullptr;
  const HVX_Vector* tab = G.tab;
  const int tab_vecs = form == 2 ? 2 * T : T;
  if (src == 1) {
    ddr_tab = (HVX_Vector*)tf_alloc((size_t)tab_vecs * 128);
    if (!ddr_tab) { free(G.base); return TF_ERR_NOMEM; }
    memcpy(ddr_tab, G.tab, (size_t)tab_vecs * 128);
    tab = ddr_tab;
  }
  const int n4 = n & ~3, lag4 = lag & ~3;
  uint64_t t0 = tf_ticks(), c0 = tf_pcycles();
  if (src == 2) acc = gather_regs(G, G.ring, n4, lag4);
  else if (form == 0) acc = gather_run<0>(G, tab, G.ring, n4, lag4, 0);
  else if (form == 1) acc = gather_run<1>(G, tab, G.ring, n4, lag4, 0);
  else acc = gather_run<2>(G, tab, G.ring, n4, lag4, 0);
  const int drain = lag4 > 0 ? lag4 : RING;
  for (int i = n4 - drain; i < n4; i++) acc = Q6_V_vxor_VV(acc, G.ring[i & (RING - 1)]);
  const uint64_t c1 = tf_pcycles(), t1 = tf_ticks();
  r[0] = (int64_t)(t1 - t0); r[1] = (int64_t)(c1 - c0); r[2] = n4; r[3] = (int64_t)n4 * G.E; r[4] = vsum(acc);
  r[5] = bad; r[6] = bad_alt; r[7] = G.clamped; r[8] = bad_but_aligned_down; r[9] = G.dups;
  free(ddr_tab);
  free(G.base);
  (void)nres;
  return 0;
}

extern "C" int tf_bench_scatter(tf_session* s, const int* a, int na, int64_t* r, int nres) {
  const int form = A(a, na, 0, 1);
  const int pattern = A(a, na, 1, TFG_WARP_HWC8);
  const int n = A(a, na, 2, 100000);
  const uint32_t img_bytes = (uint32_t)A(a, na, 3, IW * IH * 8);
  const uint32_t seed = (uint32_t)A(a, na, 4, 1);
  if (form < 0 || form > 1 || n < 64 || n > (1 << 26)) return TF_ERR_ARGS;
  GatherSetup G;
  int rc = gather_setup(s, G, form, pattern, img_bytes, seed, 1);
  if (rc) return rc;
  const HVX_Vector data = Q6_V_vsplat_R(0x01020304);
  const uint32_t img = (uint32_t)(uintptr_t)G.img, mu = G.img_bytes - 1;
  const HVX_Vector* tab = G.tab;
  const uint32_t* base = G.base;
  const uint64_t t0 = tf_ticks(), c0 = tf_pcycles();
  if (form == 0) {
    for (int i = 0; i < (n & ~3); i += 4) {
      const int t = i & (T - 1);
      Q6_vscatter_RMVhV(img + base[t], 65535u, tab[t], data);
      Q6_vscatter_RMVhV(img + base[t + 1], 65535u, tab[t + 1], data);
      Q6_vscatter_RMVhV(img + base[t + 2], 65535u, tab[t + 2], data);
      Q6_vscatter_RMVhV(img + base[t + 3], 65535u, tab[t + 3], data);
    }
  } else {
    for (int i = 0; i < (n & ~3); i += 4) {
      const int t = i & (T - 1);
      Q6_vscatter_RMVwV(img, mu, tab[t], data);
      Q6_vscatter_RMVwV(img, mu, tab[t + 1], data);
      Q6_vscatter_RMVwV(img, mu, tab[t + 2], data);
      Q6_vscatter_RMVwV(img, mu, tab[t + 3], data);
    }
  }
  // order: a scatter release on the region, then a load waits for every outstanding scatter
  __asm__ __volatile__("vmem(%0+#0):scatter_release\n" : : "r"(G.img) : "memory");
  HVX_Vector x = *(volatile HVX_Vector*)G.img;
  const uint64_t c1 = tf_pcycles(), t1 = tf_ticks();
  r[0] = (int64_t)(t1 - t0); r[1] = (int64_t)(c1 - c0); r[2] = n; r[3] = (int64_t)n * G.E; r[4] = vsum(x);
  r[7] = G.clamped;
  free(G.base);
  (void)nres;
  return 0;
}

// ---------------------------------------------------------------- thread scaling
namespace {

struct ThreadJob {
  int kind;
  int work;            // kind 0: iterations per task; kind 2: gathers per task
  // kind 1
  const uint8_t* a; const uint8_t* b; uint8_t* c; int rows_per_task;
  // kind 2
  GatherSetup* G;
  uint32_t sink[TF_POOL_MAX * 32];
};

void task_fn(void* arg, int task, int worker) {
  ThreadJob* j = (ThreadJob*)arg;
  if (j->kind == 0) {
    const HVX_Vector inc = Q6_V_vsplat_R(1);
    HVX_Vector v0 = Q6_V_vsplat_R(task), v1 = v0, v2 = v0, v3 = v0, v4 = v0, v5 = v0, v6 = v0, v7 = v0;
    for (int i = 0; i < j->work; i++) {
      v0 = Q6_Vw_vadd_VwVw(v0, inc); v1 = Q6_Vw_vadd_VwVw(v1, inc);
      v2 = Q6_Vw_vadd_VwVw(v2, inc); v3 = Q6_Vw_vadd_VwVw(v3, inc);
      v4 = Q6_Vw_vadd_VwVw(v4, inc); v5 = Q6_Vw_vadd_VwVw(v5, inc);
      v6 = Q6_Vw_vadd_VwVw(v6, inc); v7 = Q6_Vw_vadd_VwVw(v7, inc);
    }
    HVX_Vector sv = Q6_V_vxor_VV(Q6_V_vxor_VV(Q6_V_vxor_VV(v0, v1), Q6_V_vxor_VV(v2, v3)),
                                 Q6_V_vxor_VV(Q6_V_vxor_VV(v4, v5), Q6_V_vxor_VV(v6, v7)));
    j->sink[worker * 32] ^= vsum(sv);
  } else if (j->kind == 1) {
    const int y0 = task * j->rows_per_task, y1 = y0 + j->rows_per_task > IH ? IH : y0 + j->rows_per_task;
    for (int y = y0; y < y1; y++) {
      const HVX_Vector* pa = (const HVX_Vector*)(j->a + (size_t)y * ROWB);
      const HVX_Vector* pb = (const HVX_Vector*)(j->b + (size_t)y * ROWB);
      HVX_Vector* pc = (HVX_Vector*)(j->c + (size_t)y * ROWB);
      for (int i = 0; i < ROWB / 128; i++) pc[i] = Q6_Vub_vavg_VubVub(pa[i], pb[i]);
    }
  } else if (j->kind == 2) {
    const GatherSetup& G = *j->G;
    HVX_Vector* ring = G.ring + worker * RING;
    const int n = j->work & ~3;
    const int t_off = (task * n) & (T - 1);
    HVX_Vector acc = G.form == 0 ? gather_run<0>(G, G.tab, ring, n, 16, t_off)
                   : G.form == 1 ? gather_run<1>(G, G.tab, ring, n, 16, t_off) : gather_run<2>(G, G.tab, ring, n, 16, t_off);
    for (int i = n - 16; i < n; i++) if (i >= 0) acc = Q6_V_vxor_VV(acc, ring[i & (RING - 1)]);
    j->sink[worker * 32] ^= vsum(acc);
  }
  // kind 3: nothing
}

}  // namespace

extern "C" int tf_bench_threads(tf_session* s, const int* a, int na, int64_t* r, int nres) {
  const int threads = A(a, na, 0, 4);
  const int kind = A(a, na, 1, 0);
  const int hold = A(a, na, 2, 1);
  const int reps = A(a, na, 3, 9);
  const int work = A(a, na, 4, kind == 0 ? 20000 : 1024);
  const int tasks_arg = A(a, na, 5, 0);
  if (threads < 1 || threads > TF_POOL_MAX || reps < 1 || reps > 64 || kind < 0 || kind > 3) return TF_ERR_ARGS;
  static ThreadJob j;
  memset(&j, 0, sizeof(j));
  j.kind = kind; j.work = work;
  uint8_t* mem = nullptr;
  GatherSetup G;
  int tasks = tasks_arg > 0 ? tasks_arg : 64;
  if (kind == 1) {
    mem = (uint8_t*)tf_alloc((size_t)ROWB * IH * 3);
    if (!mem) return TF_ERR_NOMEM;
    j.a = mem; j.b = mem + (size_t)ROWB * IH; j.c = mem + (size_t)2 * ROWB * IH;
    for (int i = 0; i < ROWB * IH * 2; i += 4) *(uint32_t*)(mem + i) = (uint32_t)i * 2654435761u;
    j.rows_per_task = tasks_arg > 0 ? (IH + tasks_arg - 1) / tasks_arg : 6;
    tasks = (IH + j.rows_per_task - 1) / j.rows_per_task;
  } else if (kind == 2) {
    int rc = gather_setup(s, G, A(a, na, 7, 1), A(a, na, 6, TFG_WARP_HWC8), IW * IH * 8, 1, TF_POOL_MAX);
    if (rc) return rc;
    j.G = &G;
  } else if (kind == 3) {
    tasks = tasks_arg > 0 ? tasks_arg : threads;
  }
  tf_pool p;
  const uint64_t i0 = tf_ticks();
  int rc = tf_pool_init(&p, threads, hold, 0);
  const uint64_t i1 = tf_ticks();
  if (rc) { free(mem); if (kind == 2) free(G.base); return rc; }
  uint64_t dt[64], busy[64];
  int fail = 0;
  uint64_t lock_sum = 0;
  for (int k = 0; k < reps; k++) {
    if (kind == 1) {  // cold DDR for every rep
      tf_cache_flush(mem, (size_t)ROWB * IH * 3);
      tf_cache_invalidate(mem, (size_t)ROWB * IH * 3);
    }
    const uint64_t t0 = tf_ticks();
    if (tf_pool_run(&p, task_fn, &j, tasks) != 0) fail++;
    dt[k] = tf_ticks() - t0;
    busy[k] = 0;
    for (int w = 0; w < threads; w++) { busy[k] += p.busy_ticks[w]; lock_sum += p.lock_ticks[w]; }
  }
  const uint64_t d0 = tf_ticks();
  tf_pool_destroy(&p);
  const uint64_t d1 = tf_ticks();
  uint64_t st[64];
  memcpy(st, dt, sizeof(uint64_t) * reps);
  qsort(st, reps, sizeof(uint64_t), cmp_u64);
  int med = 0;
  for (int k = 0; k < reps; k++) if (dt[k] == st[reps / 2]) { med = k; break; }
  r[0] = (int64_t)st[reps / 2]; r[1] = (int64_t)st[0]; r[2] = threads; r[3] = fail;
  r[4] = (int64_t)(lock_sum / ((uint64_t)reps * threads)); r[5] = (int64_t)busy[med];
  r[6] = (int64_t)(i1 - i0); r[7] = (int64_t)(d1 - d0); r[8] = tasks;
  uint32_t sink = 0;
  for (int i = 0; i < TF_POOL_MAX * 32; i++) sink ^= j.sink[i];
  r[9] = sink;
  free(mem);
  if (kind == 2) free(G.base);
  (void)nres;
  return 0;
}

extern "C" int tf_bench_hvxlock(const int* a, int na, int64_t* r, int nres) {
  const int n = A(a, na, 0, 100);
  if (n < 1 || n > 100000) return TF_ERR_ARGS;
  int fails = 0;
  const uint64_t t0 = tf_ticks();
  for (int i = 0; i < n; i++) {
    if (qurt_hvx_lock(QURT_HVX_MODE_128B) != QURT_EOK) fails++;
    else qurt_hvx_unlock();
  }
  const uint64_t t1 = tf_ticks();
  const int trc = qurt_hvx_try_lock(QURT_HVX_MODE_128B);
  if (trc == QURT_EOK) qurt_hvx_unlock();
  r[0] = (int64_t)(t1 - t0); r[1] = n; r[2] = fails; r[3] = trc; r[4] = qurt_hvx_get_units();
  (void)nres;
  return 0;
}
