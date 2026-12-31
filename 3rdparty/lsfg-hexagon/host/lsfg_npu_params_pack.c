/* SPDX-License-Identifier: GPL-3.0-or-later */

/* lsfg_npu_params: the size-dependent half of the parameter blob and the record writer.
 *
 * Per flow size: the pyramid's level sizes, the motion passes' pixels-to-grid factors and requantisation, the base
 * grid tables, the chain headers, delta5's coarse-to-fine ratios, and one record per generated-frame timestamp.
 * Compile with -ffp-contract=off. */
#include "lsfg_npu_params_int.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define LEVELS 7
#define TS_LEVEL_BYTES (8 + 16 + 8 + 3 * 64)

typedef struct { uint8_t* p; size_t n, cap; int oom; } buf;

static void put(buf* b, const void* src, size_t n) {
    if (b->oom || !n) return;
    if (b->n + n > b->cap) {
        size_t cap = b->cap ? b->cap : 4096;
        while (cap < b->n + n) cap *= 2;
        uint8_t* q = (uint8_t*)realloc(b->p, cap);
        if (!q) { b->oom = 1; return; }
        b->p = q;
        b->cap = cap;
    }
    if (src) memcpy(b->p + b->n, src, n); else memset(b->p + b->n, 0, n);
    b->n += n;
}
static void put32(buf* b, int64_t v) { uint8_t t[4]; lnp_wr32(t, v); put(b, t, 4); }
static void put16(buf* b, int64_t v) { uint8_t t[2]; lnp_wr16(t, v); put(b, t, 2); }

/* the size class "feat" (a quarter of the level's flow image, rounded up), shifted */
static void feat_size(int W, int H, int level, int shift, int* w, int* h) {
    int hh = H >> level > 1 ? H >> level : 1, ww = W >> level > 1 ? W >> level : 1;
    *h = (((hh + 1) / 2 + 1) / 2) >> shift;
    *w = (((ww + 1) / 2 + 1) / 2) >> shift;
}

/* a grid code of the texel centres x = (2 j + 1) / n - 1, less 32768 */
static int64_t grid_code(int j, int n) {
    double g = (2.0 * ((double)j + 0.0 + 0) + 1.0) / (double)n - 1.0, q = floor(g / lnp_f32(1.0 / 16384.0) + 0.5) + 32768;
    return (int64_t)(q < 0 ? 0 : q > 65535 ? 65535 : q) - 32768;
}

/* fc::MotionParams of a motion pass at level L: k the mask lookup coefficients (xy, zw) as float32 values */
static int motion_params(uint8_t out[LNP_MOTION_BYTES], int W, int H, int L, int skip, const double k[2], lnp_err* e) {
    int w, h, wm, hm;
    feat_size(W, H, L, 0, &w, &h);
    feat_size(W, H, 0, L < 5 ? L : 5, &wm, &hm);
    double K[4], mult[4];
    for (int half = 0; half < 2; half++) {   /* the gplane: k * 2 / size, coded at the larger magnitude / 16384 */
        double v[2] = {k[half] * 2.0 / w, k[half] * 2.0 / h};
        double mx = fabs(v[0]) > fabs(v[1]) ? fabs(v[0]) : fabs(v[1]);
        double scale = lnp_f32((mx > 1e-12 ? mx : 1e-12) / 16384.0);
        for (int c = 0; c < 2; c++) {
            double q = floor(v[c] / scale + 0.5) + 32768;
            q = q < 0 ? 0 : q > 65535 ? 65535 : q;
            K[2 * half + c] = scale * (q - 32768) * 64.0;
        }
    }
    K[0] = fabs(K[0]);   /* the shader's sign of the xy lookup */
    K[1] = fabs(K[1]);
    for (int c = 0; c < 4; c++) mult[c] = fabs(K[c]) > 0 ? fabs(K[c]) : 1e-30;
    lnp_rq g, s;
    double one = lnp_f32(1.0 / 65280.0);
    int rc = lnp_requant(mult, 4, 32768, 17, &g, e);
    if (rc || (rc = lnp_requant(&one, 1, 32768, 31, &s, e))) return rc;
    if (g.pre < 0 || g.pre > 14 || s.pre || g.S - 32 < 1 || g.S - 32 > 15 || s.S - 32 < 1 || s.S - 32 > 15)
        return lnp_fail(e, LSFG_NPU_PARAMS_ERANGE, "motion level %d: shifts outside the kernel's range", L);
    int64_t vals[16] = {w, h, wm, hm, skip, g.S - 32, s.S - 32, s.M[0], 0, 0, 0, 0, g.pre, 0, 0, 0};
    for (int c = 0; c < 4; c++) vals[8 + c] = K[c] > 0 ? g.M[c] : K[c] < 0 ? -g.M[c] : 0;
    for (int c = 0; c < 16; c++) lnp_wr32(out + 4 * c, vals[c]);
    return 0;
}

/* the mask lookup coefficients T / 2 and (1 - T) / 2 of the blob's own timestamp, 1/2 */
static const double HALF[2] = {0.25, 0.25};
typedef struct { int num, den, ka, kb, ks[4]; double k[2]; } tstamp;

/* a chain's parameter blob (header, per head four ConvParams and the MotionParams, the base tables) */
static int chain(buf* b, const lsfg_npu_model* m, int W, int H, int L, int kind, lnp_err* e) {
    int w, h, wm, hm, iw = 0, ih = 0, heads = kind == 2 ? 2 : 1, db = kind == 3, skip;
    feat_size(W, H, L, 0, &w, &h);
    feat_size(W, H, 0, L < 5 ? L : 5, &wm, &hm);
    skip = db ? L < 2 : kind == 1 ? 0 : L < LEVELS - 1;   /* kinds: 0 G, 1 Da (level 2), 2 GDa, 3 Db */
    if (skip) feat_size(W, H, L + 1, 0, &iw, &ih);
    int64_t hd[16] = {0x31434646, db, w, h, iw, ih, heads, db ? 0 : wm, db ? 0 : hm, db ? 4 : 9, 0, h, 0, 0, 0, 0};
    put32(b, kind == 1 ? 1 : db ? 2 : 0);
    put32(b, 0);
    for (int k = 0; k < 16; k++) put32(b, hd[k]);
    for (int hh = 0; hh < heads; hh++) {
        int delta = kind == 1 || hh == 1;
        const uint8_t(*cv)[LNP_CONV_BYTES] = db ? m->db : delta ? m->d : m->g;
        for (int k = 0; k < 4; k++) put(b, cv[k], LNP_CONV_BYTES);
        if (db) continue;
        uint8_t mp[LNP_MOTION_BYTES];
        int rc = motion_params(mp, W, H, L, delta ? L < 2 : L < LEVELS - 1, HALF, e);
        if (rc) return rc;
        put(b, mp, sizeof mp);
    }
    if (!db) {
        int wpad = (w + 63) / 64 * 64;
        for (int j = 0; j < wpad; j++) put16(b, j < w ? grid_code(j, w) : 0);
        for (int j = 0; j < h; j++) put16(b, grid_code(j, h));
    }
    return 0;
}

static int tstep(buf* b, int W, int H, const tstamp* t, lnp_err* e) {
    static const uint8_t zero[LNP_MOTION_BYTES];
    put32(b, t->num); put32(b, t->den); put32(b, LEVELS); put32(b, 0);
    for (int L = 0; L < LEVELS; L++) {
        int nheads = L < 2 ? 2 : 1, da2 = L == 2;
        put32(b, t->ka); put32(b, t->kb);
        for (int v = 0; v < 4; v++) put32(b, L < 3 ? t->ks[v] : 0);
        put32(b, nheads); put32(b, da2);
        uint8_t mp[LNP_MOTION_BYTES];
        int rc = motion_params(mp, W, H, L, L < LEVELS - 1, t->k, e);
        if (rc) return rc;
        put(b, mp, sizeof mp);
        for (int slot = 0; slot < 2; slot++) {
            if ((slot == 0 && nheads == 2) || (slot == 1 && da2)) {
                if ((rc = motion_params(mp, W, H, L, L < 2, t->k, e))) return rc;
                put(b, mp, sizeof mp);
            } else put(b, zero, sizeof zero);
        }
    }
    return 0;
}

/* a timestamp's coefficients: kA = half(T), kB = half(1 - T), delta5's (1 - T, T, 1 - T, T), the masks' T / 2 */
static int q15(double k, int* out) {
    double K = nearbyint(k * 32768);
    if (!(K > 0 && K < 32768) || K != k * 32768) return -1;
    *out = (int)K;
    return 0;
}

static int parse_ts(const int* ts, int n_ts, tstamp* out, int* n, lnp_err* e) {
    *n = 0;
    if (n_ts < 0 || (n_ts && !ts)) return lnp_fail(e, LSFG_NPU_PARAMS_EARG, "bad timestamp list");
    for (int i = 0; i < n_ts; i++) {
        long long a = ts[2 * i], c = ts[2 * i + 1];
        if (c < 0) { a = -a; c = -c; }
        if (!c || a <= 0 || a >= c) return lnp_fail(e, LSFG_NPU_PARAMS_EARG, "timestamp %d/%d is not in (0, 1)", ts[2 * i], ts[2 * i + 1]);
        long long x = a, y = c;
        while (y) { long long r = x % y; x = y; y = r; }
        a /= x; c /= x;
        if (c > 255) return lnp_fail(e, LSFG_NPU_PARAMS_EARG, "timestamp %lld/%lld: denominator over 255", a, c);
        int dup = 0;
        for (int k = 0; k < *n; k++) dup |= out[k].num == a && out[k].den == c;
        if (dup) continue;
        if (*n >= LSFG_NPU_PARAMS_MAX_TS) return lnp_fail(e, LSFG_NPU_PARAMS_EARG, "at most %d timestamps", LSFG_NPU_PARAMS_MAX_TS);
        tstamp* t = &out[(*n)++];
        float T = (float)a / (float)c, omt = 1.0f - T;   /* the float32 the host puts in the uniform block */
        t->num = (int)a; t->den = (int)c;
        if (q15(lnp_half(T), &t->ka) || q15(lnp_half(omt), &t->kb) || q15(lnp_half(omt), &t->ks[0]) || q15(lnp_half(T), &t->ks[1]))
            return lnp_fail(e, LSFG_NPU_PARAMS_EARG, "timestamp %lld/%lld: a coefficient not exact in Q15", a, c);
        t->ks[2] = t->ks[0];
        t->ks[3] = t->ks[1];
        t->k[0] = (double)(T * 0.5f);
        t->k[1] = (double)(omt * 0.5f);
    }
    return 0;
}

static void record(buf* b, int tag, int level, const buf* payload) {
    put32(b, tag); put32(b, level); put32(b, (int64_t)payload->n); put32(b, 0);
    put(b, payload->p, payload->n);
    put(b, NULL, (8 - payload->n % 8) % 8);
}

int lsfg_npu_model_pack(const lsfg_npu_model* m, int W, int H, const int* ts, int n_ts, uint8_t** out, size_t* out_len,
                        char* why, size_t why_len) {
    lnp_err e = {why, why_len};
    if (why && why_len) why[0] = 0;
    if (!m || !out || !out_len) return lnp_fail(&e, LSFG_NPU_PARAMS_EARG, "null argument");
    *out = NULL;
    *out_len = 0;
    for (int k = 0; k < LEVELS + 6; k++) {   /* what the engine accepts: every level and mask 1..2048 texels */
        int w = 0, h = 0;
        if (W > 0 && H > 0 && W <= 8192 && H <= 8192) feat_size(W, H, k < LEVELS ? k : 0, k < LEVELS ? 0 : k - LEVELS, &w, &h);
        if (w < 1 || h < 1 || w > 2048 || h > 2048) return lnp_fail(&e, LSFG_NPU_PARAMS_EARG, "a flow size of %dx%d is out of range", W, H);
    }
    tstamp tsv[LSFG_NPU_PARAMS_MAX_TS];
    int nts, rc = parse_ts(ts, n_ts, tsv, &nts, &e);
    if (rc) return rc;
    buf r = {0}, p = {0};
    int nrec = 0;
#define REC(tag, level) do { if (rc) goto fail; record(&r, tag, level, &p); p.n = 0; nrec++; } while (0)
    for (int L = 0; L < LEVELS && !rc; L++) {
        int w, h;
        feat_size(W, H, L, 0, &w, &h);
        put32(&p, w); put32(&p, h);
        for (int k = 0; k < 9; k++) put32(&p, m->p0_m[k]);
        for (int k = 0; k < 9; k++) put32(&p, m->p0_c[k]);
        REC(1, L);
        rc = chain(&p, m, W, H, L, L < 2 ? 2 : 0, &e);
        REC(10, L);
        if (L < 3) {
            if (L == 2) {
                put32(&p, w); put32(&p, h);
                for (int k = 0; k < 9; k++) put32(&p, m->p0_m[k]);
                for (int k = 0; k < 9; k++) put32(&p, m->p0_c[k]);
                REC(5, L);
                rc = chain(&p, m, W, H, L, 1, &e);
                REC(10, L);
            }
            int wc = 0, hc = 0;
            if (L < 2) feat_size(W, H, L + 1, 0, &wc, &hc);
            put32(&p, w); put32(&p, h); put32(&p, wc); put32(&p, hc);
            put32(&p, wc ? (int64_t)nearbyint((double)wc * 65536 / w) : 0);
            put32(&p, wc ? (int64_t)nearbyint((double)hc * 65536 / h) : 0);
            put(&p, m->d5, LNP_D5_INT_BYTES);
            REC(8, L);
            rc = chain(&p, m, W, H, L, 3, &e);
            REC(10, L);
        }
    }
    for (int L = 0; L < LEVELS; L++) {
        put32(&p, H >> L); put32(&p, W >> L);
        put(&p, m->alpha, sizeof m->alpha);
        REC(32, L);
    }
    {
        int w0, h0;
        feat_size(W, H, 0, 0, &w0, &h0);
        put32(&p, h0); put32(&p, w0);
        put(&p, m->beta, sizeof m->beta);
        REC(33, 0);
    }
    for (int k = 0; k < nts; k++) {
        rc = tstep(&p, W, H, &tsv[k], &e);
        REC(34, 0);
    }
    if (r.oom || p.oom) { rc = lnp_fail(&e, LSFG_NPU_PARAMS_ENOMEM, "out of memory"); goto fail; }
    {
        buf hdr = {0};
        put(&hdr, "TFP2", 4); put32(&hdr, 2); put32(&hdr, W); put32(&hdr, H); put32(&hdr, LEVELS); put32(&hdr, nrec);
        for (int L = 0; L < LEVELS; L++) { int w, h; feat_size(W, H, L, 0, &w, &h); put32(&hdr, w); put32(&hdr, h); }
        for (int k = 0; k < 6; k++) { int w, h; feat_size(W, H, 0, k, &w, &h); put32(&hdr, w); put32(&hdr, h); }
        put(&hdr, r.p, r.n);
        free(r.p);
        r = hdr;
    }
    if (r.oom || p.oom) { rc = lnp_fail(&e, LSFG_NPU_PARAMS_ENOMEM, "out of memory"); goto fail; }
    free(p.p);
    *out = r.p;
    *out_len = r.n;
    return 0;
#undef REC
fail:
    free(r.p);
    free(p.p);
    return rc ? rc : lnp_fail(&e, LSFG_NPU_PARAMS_ENOMEM, "out of memory");
}

int lsfg_npu_params_build(const void* dll, size_t dll_len, int w, int h, const int* ts, int n_ts, uint8_t** out,
                          size_t* out_len, char* why, size_t why_len) {
    lsfg_npu_model* m = NULL;
    int rc = lsfg_npu_model_from_dll(dll, dll_len, &m, why, why_len);
    if (!rc) rc = lsfg_npu_model_pack(m, w, h, ts, n_ts, out, out_len, why, why_len);
    lsfg_npu_model_free(m);
    return rc;
}
