/* SPDX-License-Identifier: GPL-3.0-or-later */

/* lsfg_npu_params: the rounding directions of alpha's 8-bit weights, chosen on synthetic pictures.
 *
 * A weight rounded to the nearest of 255 steps is off by up to half a step, and over 36 or 72 correlated taps those
 * errors add up. For each output channel this picks, weight by weight, the step below or above so that the layer's
 * output error has the least variance over the windows it sees (coordinate descent on r'Cr + 2r'g: C the covariance of
 * the windows, g their covariance with the error the earlier layers already made), and moves the bias to cancel the
 * mean. Layers go in order, each on the output of the fitted layers before it.
 *
 * The pictures are the caller's and one nearly black one: most of a fade to black is exactly 0, and without such a picture
 * the features of a black frame come out a code or two off.
 *
 * Every picture is integer arithmetic, every moment an exact integer or a double sum in a fixed order: the result is
 * the same on every platform. Compile with -ffp-contract=off. */
#include "lsfg_npu_params_int.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define FIT_LEVELS 4
#define BLOCK 4096
#define MAX_D 72

/* one activation: planar 8-bit channels with a border of one zero texel */
typedef struct { int w, h, ch; uint8_t* p; } plane;
static uint8_t* at(const plane* a, int c, int y) { return a->p + ((size_t)c * (size_t)(a->h + 2) + (size_t)(y + 1)) * (size_t)(a->w + 2) + 1; }
static int plane_new(plane* a, int w, int h, int ch) {
    a->w = w; a->h = h; a->ch = ch;
    a->p = (uint8_t*)calloc((size_t)(w + 2) * (size_t)(h + 2), (size_t)ch);
    return a->p ? 0 : -1;
}

/* the moments of one output channel's live windows */
typedef struct { uint64_t c[MAX_D][MAX_D], s[MAX_D]; double g[MAX_D], cs; int64_t n; } moments;

static uint32_t dot_u8(const uint8_t* a, const uint8_t* b, int n) {
    uint32_t t = 0;
    for (int k = 0; k < n; k++) t += (uint32_t)a[k] * b[k];
    return t;
}
static double dot_ud(const uint8_t* a, const double* c, int n) {   /* eight lanes, added in order */
    double r[8] = {0}, t = 0;
    int k = 0;
    for (; k + 8 <= n; k += 8) for (int j = 0; j < 8; j++) r[j] += a[k + j] * c[k + j];
    for (int j = 0; j < 8; j++) t += r[j];
    for (; k < n; k++) t += a[k] * c[k];
    return t;
}

typedef struct { uint8_t r[MAX_D][BLOCK], q[MAX_D][BLOCK], live[MAX_D][BLOCK]; double t[BLOCK], c[BLOCK]; int n; } block;

/* a block of windows (reference and fitted inputs) into the moments of every output channel */
static void flush(block* b, const lnp_conv* cv, moments* m) {
    int D = 9 * cv->cin, n = b->n;
    b->n = 0;
    for (int o = 0; o < cv->cout && n; o++) {
        int idx[BLOCK], nl = 0;
        for (int k = 0; k < n; k++) b->t[k] = b->c[k] = 0;
        for (int d = 0; d < D; d++) {
            double w = cv->w[d / cv->cin / 3][d / cv->cin % 3][d % cv->cin][o];
            for (int k = 0; k < n; k++) { b->t[k] += w * b->r[d][k]; b->c[k] += w * (b->q[d][k] - b->r[d][k]); }
        }
        for (int k = 0; k < n; k++) {   /* a saturated output does not care */
            double t = b->t[k] / 255.0 + cv->b[o];
            if (t > -0.02 && t < 1.02) { b->c[nl] = b->c[k]; idx[nl++] = k; }
        }
        for (int d = 0; d < D; d++) for (int k = 0; k < nl; k++) b->live[d][k] = b->q[d][idx[k]];
        for (int d = 0; d < D; d++) {
            uint64_t s = 0;
            for (int k = 0; k < nl; k++) s += b->live[d][k];
            m[o].s[d] += s;
            m[o].g[d] += dot_ud(b->live[d], b->c, nl);
            for (int j = 0; j <= d; j++) m[o].c[d][j] += dot_u8(b->live[d], b->live[j], nl);
        }
        for (int k = 0; k < nl; k++) m[o].cs += b->c[k];
        m[o].n += nl;
    }
}

/* every step-th window of one image, in raster order */
static void windows(const plane* r, const plane* q, const lnp_conv* cv, int stride, int step, block* b, moments* m) {
    int oh = (r->h + stride - 1) / stride, ow = (r->w + stride - 1) / stride;
    for (int i = 0; i < oh * ow; i += step) {
        int y = i / ow * stride, x = i % ow * stride, d = 0;
        for (int ky = -1; ky <= 1; ky++)
            for (int kx = -1; kx <= 1; kx++)
                for (int c = 0; c < cv->cin; c++, d++) { b->r[d][b->n] = at(r, c, y + ky)[x + kx]; b->q[d][b->n] = at(q, c, y + ky)[x + kx]; }
        if (++b->n == BLOCK) flush(b, cv, m);
    }
}

static double round_away(double v) { return v > 0 ? floor(v + 0.5) : v < 0 ? -floor(-v + 0.5) : v; }

/* one output channel's rounding directions and bias from its moments */
static int fit_channel(const lnp_conv* cv, int o, const moments* m, lnp_q8* q) {
    int D = 9 * cv->cin;
    if (m->n < 200) return 0;   /* a channel that is always saturated keeps the nearest rounding */
    double w[MAX_D], lo[MAX_D], r[MAX_D], g[MAX_D], mean[MAX_D], scale = q->ws[o], n = (double)m->n, err = m->cs / n / 255.0;
    int up[MAX_D];
    for (int d = 0; d < D; d++) {
        w[d] = cv->w[d / cv->cin / 3][d / cv->cin % 3][d % cv->cin][o];
        lo[d] = floor(w[d] / scale);
        up[d] = nearbyint(w[d] / scale) > lo[d];
        r[d] = (lo[d] + up[d]) * scale - w[d];
        mean[d] = (double)m->s[d] / n;
        g[d] = (m->g[d] / n - mean[d] * (m->cs / n)) / 65025.0;
    }
#define COV(i, j) (((double)((i) >= (j) ? m->c[i][j] : m->c[j][i]) / n - mean[i] * mean[j]) / 65025.0)
    for (int pass = 0, changed = 1; pass < 60 && changed; pass++) {
        changed = 0;
        for (int i = 0; i < D; i++) {
            double grad = g[i], delta = up[i] ? -scale : scale;
            for (int j = 0; j < D; j++) grad += COV(i, j) * r[j];
            if (2 * delta * grad + delta * delta * COV(i, i) < -1e-15 && fabs(lo[i] + (1 - up[i])) <= 127) {
                up[i] = !up[i];
                r[i] = (lo[i] + up[i]) * scale - w[i];
                changed = 1;
            }
        }
    }
#undef COV
    double shift = 0;
    for (int d = 0; d < D; d++) { q->wq[d * cv->cout + o] = (int64_t)lo[d] + up[d]; shift += mean[d] / 255.0 * r[d]; }
    double b = round_away((cv->b[o] - (shift + err)) / (scale / 255.0));
    if (!(fabs(b) < 2147483648.0)) return -1;
    q->bq[o] = (int64_t)b;
    return 0;
}

/* the layer on an activation: with the real weights (q NULL: what the shader stores) or the fixed-point ones */
static int apply(const plane* x, const lnp_conv* cv, const lnp_q8* q, int stride, plane* out) {
    int oh = (x->h + stride - 1) / stride, ow = (x->w + stride - 1) / stride;
    double* acc = (double*)malloc((size_t)ow * sizeof *acc);
    if (!acc || plane_new(out, ow, oh, cv->cout)) { free(acc); return -1; }
    for (int o = 0; o < cv->cout; o++)
        for (int y = 0; y < oh; y++) {
            for (int i = 0; i < ow; i++) acc[i] = q ? (double)q->bq[o] : 0;
            for (int d = 0; d < 9 * cv->cin; d++) {
                int t = d / cv->cin, c = d % cv->cin;
                double w = q ? (double)q->wq[d * cv->cout + o] : cv->w[t / 3][t % 3][c][o];
                const uint8_t* s = at(x, c, y * stride + t / 3 - 1) + t % 3 - 1;
                if (stride == 2) for (int i = 0; i < ow; i++) acc[i] += w * s[2 * i];
                else for (int i = 0; i < ow; i++) acc[i] += w * s[i];
            }
            uint8_t* dst = at(out, o, y);
            for (int i = 0; i < ow; i++) {
                double v = q ? acc[i] * q->ws[o] : acc[i] + cv->b[o] * 255.0;
                v = floor(v + 0.5);
                dst[i] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
            }
        }
    free(acc);
    return 0;
}

/* the fit on exactly these pictures */
static int fit_pictures(const lnp_conv cv[4], lnp_q8 q[4], uint8_t* const* pics, int npics, int W, int H, int step, lnp_err* e) {
    int n = npics * FIT_LEVELS, bad = 0, range = 0;
    plane* r = (plane*)calloc((size_t)n, sizeof *r);   /* the shaders' activations, and the fitted chain's */
    plane* f = (plane*)calloc((size_t)n, sizeof *f);
    block* b = (block*)malloc(sizeof *b);
    moments* m = (moments*)malloc(8 * sizeof *m);
    bad = !r || !f || !b || !m;
    for (int k = 0; k < n && !bad; k++) {   /* the flow input's pyramid: 2x2 box means */
        int l = k % FIT_LEVELS, w = W >> l, h = H >> l;
        if ((bad = plane_new(&r[k], w, h, 1) || plane_new(&f[k], w, h, 1))) break;
        for (int y = 0; y < h; y++) {
            uint8_t* dst = at(&r[k], 0, y);
            for (int x = 0; x < w; x++)
                dst[x] = l ? (uint8_t)((at(&r[k - 1], 0, 2 * y)[2 * x] + at(&r[k - 1], 0, 2 * y)[2 * x + 1] + at(&r[k - 1], 0, 2 * y + 1)[2 * x] + at(&r[k - 1], 0, 2 * y + 1)[2 * x + 1] + 2) / 4)
                           : pics[k / FIT_LEVELS][(size_t)y * (size_t)W + (size_t)x];
            memcpy(at(&f[k], 0, y), dst, (size_t)w);
        }
    }
    for (int a = 0; a < 4 && !bad; a++) {
        int stride = a % 2 ? 1 : 2;
        memset(m, 0, 8 * sizeof *m);
        b->n = 0;
        for (int k = 0; k < n; k++) windows(&r[k], &f[k], &cv[a], stride, step, b, m);
        flush(b, &cv[a], m);
        for (int o = 0; o < cv[a].cout; o++) range |= fit_channel(&cv[a], o, &m[o], &q[a]);
        if (range) break;
        for (int k = 0; k < n && a < 3 && !bad; k++) {
            plane nr = {0}, nf = {0};
            bad = apply(&r[k], &cv[a], NULL, stride, &nr) || apply(&f[k], &cv[a], &q[a], stride, &nf);
            free(r[k].p); free(f[k].p);
            r[k] = nr; f[k] = nf;
        }
    }
    for (int k = 0; k < n; k++) { if (r) free(r[k].p); if (f) free(f[k].p); }
    free(r); free(f); free(b); free(m);
    if (range) return lnp_fail(e, LSFG_NPU_PARAMS_ERANGE, "a fitted bias out of range");
    return bad ? lnp_fail(e, LSFG_NPU_PARAMS_ENOMEM, "out of memory (the rounding fit)") : 0;
}

/* one period of a smooth wave, -1024..1024, from a 32-bit phase (a parabola per half period) */
static int wave(uint32_t phase) {
    int32_t x = (int32_t)(phase >> 16) - 32768;
    return (int)((int64_t)x * (32768 - (x < 0 ? -x : x)) / 262144);
}

/* dark: black for the top three quarters, then fading in to 1/16 of the brightness at the bottom */
static void picture(uint8_t* img, int W, int H, uint32_t seed, int dark) {
    const uint32_t rad = 683565276u;   /* one radian of phase */
    uint32_t s = seed * 2654435769u;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            s ^= s << 13; s ^= s >> 17; s ^= s << 5;
            int noise = (int)((s & 255) + (s >> 8 & 255) + (s >> 16 & 255) + (s >> 24)) - 510;   /* a standard deviation of 148 */
            int v = 128 * 1024 + 60 * wave((uint32_t)x * (rad / (23 + seed))) * wave((uint32_t)y * (rad / 17)) / 1024
                  + 30 * wave((uint32_t)(x + y) * (rad / (5 + seed))) + 42 * noise;
            if ((x / 64 + y / 48 + (int)seed) % 5 == 0) v = v * 90 / 256;   /* dark blocks: hard edges */
            if (dark) v = 4 * y < 3 * H ? 0 : (int)((int64_t)v * (4 * y - 3 * H) / (16 * H));
            img[(size_t)y * (size_t)W + (size_t)x] = (uint8_t)(v < 0 ? 0 : v / 1024 > 255 ? 255 : v / 1024);
        }
}

void lnp_fit_picture(uint8_t* img, int W, int H, uint32_t seed) { picture(img, W, H, seed, 0); }

int lnp_fit_alpha(const lnp_conv cv[4], lnp_q8 q[4], uint8_t* const* pics, int npics, int W, int H, int step, lnp_err* e) {
    uint8_t* all[8];
    if (npics < 0 || npics > 7) return lnp_fail(e, LSFG_NPU_PARAMS_EARG, "too many pictures");
    for (int k = 0; k < npics; k++) all[k] = pics[k];
    if (!(all[npics] = (uint8_t*)malloc((size_t)W * (size_t)H))) return lnp_fail(e, LSFG_NPU_PARAMS_ENOMEM, "out of memory (the rounding fit)");
    picture(all[npics], W, H, (uint32_t)npics + 1, 1);
    int rc = fit_pictures(cv, q, all, npics + 1, W, H, step, e);
    free(all[npics]);
    return rc;
}
