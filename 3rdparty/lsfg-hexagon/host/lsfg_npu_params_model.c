/* SPDX-License-Identifier: GPL-3.0-or-later */

/* lsfg_npu_params: the DLL's shader modules into the size-independent half of the parameter blob.
 *
 * The PE resource reader, the analyses that read each pass's weights, correlation gains and warp coefficients out of
 * its expression DAG (each refuses any form it does not expect), nearest 8-bit rounding, the integer requantisation,
 * and the kernel parameter structs that do not depend on the flow size. Compile with -ffp-contract=off. */
#include "lsfg_npu_params_int.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ERR_FMT LSFG_NPU_PARAMS_EFORMAT
#define ERR_SH LSFG_NPU_PARAMS_ESHADER
#define ERR_RANGE LSFG_NPU_PARAMS_ERANGE
#define STEP (1.0 / 255.0)
#define EW_SCALE (1.0 / 65280.0)
#define LOGIT_SCALE (6.30 / 254.0)

void lnp_wr16(uint8_t* p, int64_t v) { p[0] = (uint8_t)(uint64_t)v; p[1] = (uint8_t)((uint64_t)v >> 8); }
void lnp_wr32(uint8_t* p, int64_t v) {
    uint32_t u = (uint32_t)v;
    p[0] = (uint8_t)u; p[1] = (uint8_t)(u >> 8); p[2] = (uint8_t)(u >> 16); p[3] = (uint8_t)(u >> 24);
}

/* ------------------------------------------------------------------------------------------------ PE resources */
static int rd16(const uint8_t* d, size_t n, size_t o, uint32_t* v) { if (o > n || n - o < 2) return -1; *v = (uint32_t)d[o] | (uint32_t)d[o + 1] << 8; return 0; }
static int rd32(const uint8_t* d, size_t n, size_t o, uint32_t* v) {
    if (o > n || n - o < 4) return -1;
    *v = (uint32_t)d[o] | (uint32_t)d[o + 1] << 8 | (uint32_t)d[o + 2] << 16 | (uint32_t)d[o + 3] << 24;
    return 0;
}

/* the first language's data of RCDATA resource id, as the reference reader finds it */
static int pe_resource(const uint8_t* d, size_t n, uint32_t id, const uint8_t** out, size_t* len, lnp_err* e) {
    uint32_t pe, nsec, optsize, magic, rrva, sig;
    if (n < 64 || d[0] != 'M' || d[1] != 'Z' || rd32(d, n, 0x3C, &pe) || rd32(d, n, pe, &sig) || sig != 0x4550u ||
        rd16(d, n, (size_t)pe + 6, &nsec) || rd16(d, n, (size_t)pe + 20, &optsize) || rd16(d, n, (size_t)pe + 24, &magic))
        return lnp_fail(e, ERR_FMT, "not a PE image");
    size_t opt = (size_t)pe + 24, dd = opt + (magic == 0x10B ? 96 : 112);
    if (rd32(d, n, dd + 16, &rrva)) return lnp_fail(e, ERR_FMT, "PE optional header truncated");
    uint32_t sec[96][3];
    if (nsec > 96) return lnp_fail(e, ERR_FMT, "PE image with %u sections", nsec);
    for (uint32_t i = 0; i < nsec; i++) {
        uint32_t vs, va, rs, raw;
        size_t o = opt + optsize + (size_t)i * 40;
        if (rd32(d, n, o + 8, &vs) || rd32(d, n, o + 12, &va) || rd32(d, n, o + 16, &rs) || rd32(d, n, o + 20, &raw))
            return lnp_fail(e, ERR_FMT, "PE section table truncated");
        sec[i][0] = va; sec[i][1] = vs > rs ? vs : rs; sec[i][2] = raw;
    }
#define OFF(rva, res) do { int f_ = 0; for (uint32_t i_ = 0; i_ < nsec; i_++) if (sec[i_][0] <= (rva) && (rva) - sec[i_][0] < sec[i_][1]) { (res) = (size_t)sec[i_][2] + ((rva) - sec[i_][0]); f_ = 1; break; } \
                          if (!f_) return lnp_fail(e, ERR_FMT, "resource address outside every section"); } while (0)
    size_t base;
    OFF(rrva, base);
    uint32_t nn, ni;
    if (rd16(d, n, base + 12, &nn) || rd16(d, n, base + 14, &ni)) return lnp_fail(e, ERR_FMT, "resource directory truncated");
    for (uint32_t t = 0; t < nn + ni; t++) {
        uint32_t tid, toff;
        if (rd32(d, n, base + 16 + (size_t)t * 8, &tid) || rd32(d, n, base + 20 + (size_t)t * 8, &toff)) return lnp_fail(e, ERR_FMT, "resource directory truncated");
        if (tid != 10 || !(toff & 0x80000000u)) continue;
        size_t d1 = base + (toff & 0x7FFFFFFFu);
        uint32_t n1, i1;
        if (rd16(d, n, d1 + 12, &n1) || rd16(d, n, d1 + 14, &i1)) return lnp_fail(e, ERR_FMT, "resource directory truncated");
        for (uint32_t k = 0; k < n1 + i1; k++) {
            uint32_t nid, noff, n2, i2;
            if (rd32(d, n, d1 + 16 + (size_t)k * 8, &nid) || rd32(d, n, d1 + 20 + (size_t)k * 8, &noff)) return lnp_fail(e, ERR_FMT, "resource directory truncated");
            if ((nid & 0x80000000u) || !(noff & 0x80000000u) || nid != id) continue;
            size_t d2 = base + (noff & 0x7FFFFFFFu);
            if (rd16(d, n, d2 + 12, &n2) || rd16(d, n, d2 + 14, &i2)) return lnp_fail(e, ERR_FMT, "resource directory truncated");
            for (uint32_t l = 0; l < n2 + i2; l++) {
                uint32_t lid, loff, rva, size;
                if (rd32(d, n, d2 + 16 + (size_t)l * 8, &lid) || rd32(d, n, d2 + 20 + (size_t)l * 8, &loff)) return lnp_fail(e, ERR_FMT, "resource directory truncated");
                if (loff & 0x80000000u) continue;
                size_t de = base + loff, at;
                if (rd32(d, n, de, &rva) || rd32(d, n, de + 4, &size)) return lnp_fail(e, ERR_FMT, "resource entry truncated");
                OFF(rva, at);
                if (at > n || n - at < size) return lnp_fail(e, ERR_FMT, "resource %u outside the file", id);
                *out = d + at;
                *len = size;
                return 0;
            }
        }
    }
#undef OFF
    return lnp_fail(e, ERR_FMT, "no RCDATA resource %u", id);
}

/* ------------------------------------------------------------------------------------------------ DAG queries */
typedef struct { const lnp_term* t; int n; } P;
static int poly(lnp_spv* s, int node, P* p, lnp_err* e) {
    int rc = lnp_poly_of(s, node, e);
    if (rc) return rc;
    p->t = s->term + s->poly[node].off;
    p->n = s->poly[node].n;
    return 0;
}
static int mlen(const lnp_spv* s, int m) { return s->mlen[m]; }
static int mleaf(const lnp_spv* s, int m, int k) { return s->pair[s->moff[m] + 2 * k]; }
static int mpow(const lnp_spv* s, int m, int k) { return s->pair[s->moff[m] + 2 * k + 1]; }
static int is_sample(const lnp_spv* s, int i) { return s->node[i].op == OP_SAMPLE; }
static int64_t simg(const lnp_spv* s, int i) { return s->node[i].iv[0]; }
static int sch(const lnp_spv* s, int i) { return (int)s->node[i].iv[2]; }
static int sdx(const lnp_spv* s, int i) { return (int)s->node[i].iv[3]; }
static int sdy(const lnp_spv* s, int i) { return (int)s->node[i].iv[4]; }
static int shift_index(int dy, int dx) { return dy < -1 || dy > 1 || dx < -1 || dx > 1 ? -1 : 3 * (dy + 1) + dx + 1; }
static int index_of(const int32_t* v, int n, int64_t x) { for (int k = 0; k < n; k++) if (v[k] == x) return k; return -1; }
static int is_const_v(const lnp_spv* s, int i, double v) {
    const lnp_node* n = &s->node[i];
    return n->op == OP_CONST && (n->dt <= DT_F32 ? n->fv : (double)n->iv[0]) == v;
}
static const lnp_store* store_of(const lnp_spv* s, int32_t image) {
    const lnp_store* st = NULL;
    for (int k = 0; k < s->nstore; k++) if (s->store[k].image == image) st = &s->store[k];
    return st;
}

/* a single sample to the power one, or -1 */
static int single_sample(const lnp_spv* s, int m) { return mlen(s, m) == 1 && mpow(s, m, 0) == 1 && is_sample(s, mleaf(s, m, 0)) ? mleaf(s, m, 0) : -1; }

/* a warped sample: its coordinate depends on another sample */
static int moving(const lnp_spv* s, int i) { return s->node[s->node[i].a[0]].data || s->node[s->node[i].a[1]].data; }
/* a sample's tap of a 3x3 window, (dy + 1) * 3 + dx + 1, or -1 */
static int tap(const lnp_spv* s, int i) { return moving(s, i) ? -1 : shift_index(sdy(s, i), sdx(s, i)); }

/* a 3x3 convolution pass in real units (inputs and outputs RGBA images in binding order); keep: input channels kept */
static int affine_conv(lnp_spv* s, int keep, lnp_conv* cv, lnp_err* e) {
    int32_t ins[LNP_MAX_IMAGES], outs[LNP_MAX_IMAGES];
    int ni = lnp_by_binding(s, 0, ins, LNP_MAX_IMAGES), no = lnp_by_binding(s, 1, outs, LNP_MAX_IMAGES);
    memset(cv, 0, sizeof *cv);
    cv->cin = 4 * ni;
    cv->cout = 4 * no;
    if (keep && keep < cv->cin) cv->cin = keep;
    if (cv->cin > 16 || cv->cout > 16 || !ni || !no) return lnp_fail(e, ERR_SH, "a convolution of %d -> %d channels", 4 * ni, 4 * no);
    for (int a = 0; a < s->nstore; a++)
        for (int b = 0; b < a; b++) if (s->store[a].image == s->store[b].image) return lnp_fail(e, ERR_SH, "two stores to one image");
    for (int k = 0; k < s->nstore; k++) {
        const lnp_store* st = &s->store[k];
        int oi = index_of(outs, no, st->image);
        if (oi < 0) return lnp_fail(e, ERR_SH, "a store to an input");
        for (int c = 0; c < st->nval; c++) {
            P p;
            int rc = poly(s, st->val[c], &p, e), o = 4 * oi + c;
            if (rc) return rc;
            double bias = 0.0;
            for (int t = 0; t < p.n; t++) {
                if (!mlen(s, p.t[t].mono)) { bias += p.t[t].c; continue; }
                int smp = single_sample(s, p.t[t].mono), at = smp < 0 ? -1 : tap(s, smp), src = smp < 0 ? -1 : index_of(ins, ni, simg(s, smp));
                if (at < 0 || src < 0) return lnp_fail(e, ERR_SH, "not a plain 3x3 convolution");
                int ch = 4 * src + sch(s, smp);
                if (ch < cv->cin) cv->w[at / 3][at % 3][ch][o] += p.t[t].c;
            }
            cv->b[o] = bias;
        }
    }
    return 0;
}

/* the sorted pair of a product of two samples (the one in set "second" last), or -1 */
static int sample_pair(const lnp_spv* s, int m, const int32_t* second, int nsecond, int* a, int* b) {
    if (mlen(s, m) != 2 || mpow(s, m, 0) != 1 || mpow(s, m, 1) != 1) return -1;
    int x = mleaf(s, m, 0), y = mleaf(s, m, 1);
    if (!is_sample(s, x) || !is_sample(s, y)) return -1;
    int xin = index_of(second, nsecond, simg(s, x)) >= 0, yin = index_of(second, nsecond, simg(s, y)) >= 0;
    if (xin && !yin) { int t = x; x = y; y = t; }
    *a = x; *b = y;
    return 0;
}

/* eight products with one gain (relative: to the largest, where it is over 1) */
static int one_gain(const double* g, int n, int relative) {
    if (n != 8) return 0;
    double lo = g[0], hi = g[0];
    for (int k = 1; k < 8; k++) { if (g[k] < lo) lo = g[k]; if (g[k] > hi) hi = g[k]; }
    return hi - lo <= 1e-9 * (relative && fabs(hi) > 1 ? fabs(hi) : 1);
}

/* gamma0 / delta0 unwarped: corr_d = gain_d * sum_c A_c B_c(p + d) + const_d */
static int corr_volume(lnp_spv* s, double gain[9], double cst[9], lnp_err* e) {
    int32_t ins[LNP_MAX_IMAGES], outs[LNP_MAX_IMAGES];
    int ni = lnp_by_binding(s, 0, ins, LNP_MAX_IMAGES), no = lnp_by_binding(s, 1, outs, LNP_MAX_IMAGES), seen = 0;
    if (ni < 4) return lnp_fail(e, ERR_SH, "too few inputs");
    for (int oi = 0; oi < no; oi++) {
        const lnp_store* st = store_of(s, outs[oi]);
        if (!st) return lnp_fail(e, ERR_SH, "an output never stored");
        for (int k = 0; k < st->nval; k++) {
            P p;
            int rc = poly(s, st->val[k], &p, e), d = -1, ng = 0, any = 0;
            double gains[8] = {0}, k0 = 0.0;
            if (rc) return rc;
            for (int t = 0; t < p.n; t++) any |= mlen(s, p.t[t].mono) > 0;
            if (!any) continue;
            for (int t = 0; t < p.n; t++) {
                int a, b;
                if (!mlen(s, p.t[t].mono)) { k0 += p.t[t].c; continue; }
                if (sample_pair(s, p.t[t].mono, ins + 2, 2, &a, &b)) return lnp_fail(e, ERR_SH, "an unexpected product");
                int ia = index_of(ins, 2, simg(s, a)), ib = index_of(ins + 2, 2, simg(s, b));
                if (ia < 0 || ib < 0 || 4 * ia + sch(s, a) != 4 * ib + sch(s, b) || sdx(s, a) || sdy(s, a)) return lnp_fail(e, ERR_SH, "an unexpected product");
                int dd = shift_index(sdy(s, b), sdx(s, b));
                if (dd < 0 || (d >= 0 && d != dd)) return lnp_fail(e, ERR_SH, "one output mixes displacements");
                d = dd;
                if (ng >= 8) return lnp_fail(e, ERR_SH, "a correlation without one gain");
                gains[ng++] = p.t[t].c;
            }
            if (!one_gain(gains, ng, 0)) return lnp_fail(e, ERR_SH, "a correlation without one gain");
            if (4 * oi + k != d) return lnp_fail(e, ERR_SH, "outputs are not in displacement order");
            gain[d] = gains[0];
            cst[d] = k0;
            seen |= 1 << d;
        }
    }
    return seen == 511 ? 0 : lnp_fail(e, ERR_SH, "not nine displacements");
}

/* for the first sample of an image in set, the summed coefficients (per driver channel, in first-seen order) of the
   driver image's samples in its x and y coordinates */
typedef struct { double v[4]; int order[4], n; } chsum;
static int warp_coefs(lnp_spv* s, const int32_t* set, int nset, int64_t driver, chsum out[2], lnp_err* e) {
    for (int i = 0; i < s->nnode; i++) {
        if (!is_sample(s, i) || index_of(set, nset, simg(s, i)) < 0) continue;
        memset(out, 0, 2 * sizeof *out);
        for (int ax = 0; ax < 2; ax++) {
            P p;
            int rc = poly(s, s->node[i].a[ax], &p, e);
            if (rc) return rc;
            for (int t = 0; t < p.n; t++)
                for (int j = 0; j < mlen(s, p.t[t].mono); j++) {
                    int l = mleaf(s, p.t[t].mono, j);
                    if (!is_sample(s, l) || simg(s, l) != driver) continue;
                    int ch = sch(s, l), k;
                    for (k = 0; k < out[ax].n && out[ax].order[k] != ch; k++) {}
                    if (k == out[ax].n) { out[ax].order[out[ax].n++] = ch; out[ax].v[ch] = 0.0; }
                    out[ax].v[ch] = out[ax].v[ch] + p.t[t].c;
                }
        }
        if (out[0].n || out[1].n) return 0;
    }
    return lnp_fail(e, ERR_SH, "no warped sample");
}

/* exactly one driver channel, with coefficient v */
static int only(const chsum* c, int ch, double v) { return c->n == 1 && c->order[0] == ch && c->v[ch] == v; }

static int is_aff(lnp_spv* s, int i, lnp_err* e, int* yes) {
    *yes = 0;
    if (s->node[i].op <= OP_UNDEF || (s->node[i].dt != DT_F16 && s->node[i].dt != DT_F32)) return 0;
    P p = {NULL, 0};
    int rc = poly(s, i, &p, e), n = 0;
    if (rc) return rc;
    for (int t = 0; t < p.n; t++) {
        if (!mlen(s, p.t[t].mono)) continue;
        if (single_sample(s, p.t[t].mono) < 0) return 0;
        n++;
    }
    *yes = n >= 2;
    return 0;
}

/* gamma4 / delta4: m_c = conv_c(feat) + skip_c * coarser_c + b_c, masked at p + k m (mask lookup coefficients) */
static int motion_pass(lnp_spv* s, lnp_conv* cv, double skip[4], double* kxy, double* kzw, lnp_err* e) {
    int32_t ins[LNP_MAX_IMAGES];
    int ni = lnp_by_binding(s, 0, ins, LNP_MAX_IMAGES), rc, aff[4];
    if (ni < 4 || s->nstore < 1 || s->store[0].nval != 4) return lnp_fail(e, ERR_SH, "unexpected images or stores");
    const lnp_store* st = &s->store[0];
    memset(cv, 0, sizeof *cv);
    cv->cin = 8; cv->cout = 4;
    uint8_t* cones = (uint8_t*)calloc((size_t)s->nnode * 4, 1);
    if (!cones) return lnp_fail(e, LSFG_NPU_PARAMS_ENOMEM, "out of memory");
    for (int c = 0; c < 4; c++) {
        uint8_t* cone = cones + (size_t)c * s->nnode;
        int best = -1, bestn = 0;
        P p;
        lnp_cone(s, &st->val[c], 1, cone);
        if ((rc = poly(s, st->val[c], &p, e))) goto out;
        for (int i = 0; i < s->nnode; i++) {
            int yes, hit = 0;
            if (!cone[i]) continue;
            if ((rc = is_aff(s, i, e, &yes))) goto out;
            if (!yes) continue;
            if ((rc = poly(s, i, &p, e))) goto out;
            for (int t = 0; t < p.n && !hit; t++)
                for (int j = 0; j < mlen(s, p.t[t].mono); j++) {
                    int l = mleaf(s, p.t[t].mono, j);
                    if (is_sample(s, l) && simg(s, l) == ins[2] && sch(s, l) == c) hit = 1;
                }
            if (hit && (best < 0 || p.n > bestn)) { best = i; bestn = p.n; }
        }
        if (best < 0) { rc = lnp_fail(e, ERR_SH, "no affine motion term in channel %d", c); goto out; }
        aff[c] = best;
        if ((rc = poly(s, best, &p, e))) goto out;
        for (int t = 0; t < p.n; t++) {
            if (!mlen(s, p.t[t].mono)) { cv->b[c] += p.t[t].c; continue; }
            int smp = mleaf(s, p.t[t].mono, 0), f = index_of(ins, 2, simg(s, smp)), at = tap(s, smp);
            if (f >= 0 && at >= 0) cv->w[at / 3][at % 3][4 * f + sch(s, smp)][c] += p.t[t].c;
            else if (simg(s, smp) == ins[2] && sch(s, smp) == c && at == 4) skip[c] += p.t[t].c;
            else { rc = lnp_fail(e, ERR_SH, "an unexpected motion term"); goto out; }
        }
    }
    /* the mask lookups: the half a lookup scales comes from the stored values that use it */
    double found[4] = {0, 0, 0, 0};
    int have = 0, looked = 0;
    for (int i = 0; i < s->nnode; i++) {
        if (!is_sample(s, i) || simg(s, i) != ins[3] || !moving(s, i)) continue;
        int users[4], nu = 0;
        for (int c = 0; c < 4; c++) if (cones[(size_t)c * s->nnode + i]) users[nu++] = c;
        if (!nu) continue;
        if (++looked > 16 || nu != 2 || !((users[0] == 0 && users[1] == 1) || (users[0] == 2 && users[1] == 3))) { rc = lnp_fail(e, ERR_SH, "a mask lookup that scales no one half"); goto out; }
        for (int ax = 0; ax < 2; ax++) {
            P p, q;
            int cc = users[ax], ns = 0, smp[128];
            double co[128], ratios[128], lo = 0, hi = 0, sum = 0;
            int nr = 0;
            if ((rc = poly(s, s->node[i].a[ax], &p, e)) || (rc = poly(s, aff[cc], &q, e))) goto out;
            for (int t = 0; t < p.n; t++) {
                int one = -1, cnt = 0;
                for (int j = 0; j < mlen(s, p.t[t].mono); j++) {
                    int l = mleaf(s, p.t[t].mono, j);
                    if (is_sample(s, l) && index_of(ins, 2, simg(s, l)) >= 0) { one = l; cnt++; }
                }
                if (cnt != 1) continue;
                int k;
                for (k = 0; k < ns && smp[k] != one; k++) {}
                if (k == ns) { if (ns >= 128) { rc = lnp_fail(e, ERR_SH, "too many lookup terms"); goto out; } smp[ns] = one; co[ns++] = 0.0; }
                co[k] = co[k] + p.t[t].c;
            }
            for (int k = 0; k < ns; k++) {
                double pc = 0.0;
                for (int t = 0; t < q.n; t++) {
                    int has = 0, others = 1;
                    for (int j = 0; j < mlen(s, q.t[t].mono); j++) {
                        int l = mleaf(s, q.t[t].mono, j);
                        if (l == smp[k]) has = 1; else if (s->node[l].op != OP_SIZE) others = 0;
                    }
                    if (has && others) pc += q.t[t].c;
                }
                if (fabs(pc) > 1e-6) ratios[nr++] = co[k] / pc;
            }
            for (int k = 0; k < nr; k++) { sum += ratios[k]; if (!k || ratios[k] < lo) lo = ratios[k]; if (!k || ratios[k] > hi) hi = ratios[k]; }
            double mean = nr ? sum / nr : 0;
            if (!(nr > 8 && hi - lo < 1e-6 * (fabs(mean) > 1 ? fabs(mean) : 1))) { rc = lnp_fail(e, ERR_SH, "a mask lookup not driven by one channel"); goto out; }
            found[cc] = mean;
            have |= 1 << cc;
        }
    }
    if (have != 15 || fabs(found[0] - found[1]) > 1e-9 || fabs(found[2] - found[3]) > 1e-9) { rc = lnp_fail(e, ERR_SH, "mask lookups not driven by all four channels"); goto out; }
    *kxy = found[0];
    *kzw = found[2];
    rc = 0;
out:
    free(cones);
    return rc;
}

/* a clamp(gain * sum of 8 products + const, 0, 1) between a warped and a fixed image; returns its (volume, shift) */
typedef struct { const int32_t* a; const int32_t* b; const int32_t* drv; int beta; } corr_roles;
static int clamp_corr(lnp_spv* s, int node, const corr_roles* R, double* gain, double* cst, int* vd, lnp_err* e) {
    const lnp_node* n = &s->node[node];
    if (n->op != OP_CLAMP || !is_const_v(s, n->a[1], 0.0) || !is_const_v(s, n->a[2], 1.0)) return lnp_fail(e, ERR_SH, "a clamp that is not to 0..1");
    P p = {NULL, 0};
    int rc = poly(s, n->a[0], &p, e), v = -1, d = -1, ng = 0;
    double gains[8] = {0}, k0 = 0.0;
    if (rc) return rc;
    for (int t = 0; t < p.n; t++) {
        int a, b, vv, base_a, base_b;
        if (!mlen(s, p.t[t].mono)) { k0 += p.t[t].c; continue; }
        if (R->beta) {   /* beta0: frame n-2 / n-1 against the newest frame */
            if (sample_pair(s, p.t[t].mono, R->b, 2, &a, &b)) return lnp_fail(e, ERR_SH, "a term that is not a product of two samples");
            int ia = index_of(R->a, 4, simg(s, a)), ib = index_of(R->b, 2, simg(s, b));
            if (ia < 0 || ib < 0 || sdx(s, a) || sdy(s, a)) return lnp_fail(e, ERR_SH, "an unexpected pairing of images");
            vv = ia / 2; base_a = 4 * (ia % 2); base_b = 4 * ib;
        } else {         /* delta5: one warped sample, one fixed */
            if (sample_pair(s, p.t[t].mono, NULL, 0, &a, &b)) return lnp_fail(e, ERR_SH, "a product that is not warped x fixed");
            int wb = moving(s, b);
            if (moving(s, a) == wb) return lnp_fail(e, ERR_SH, "a product that is not warped x fixed");
            if (wb) { int t2 = a; a = b; b = t2; }
            int side = index_of(R->a, 2, simg(s, a)) >= 0 ? 0 : 1, drv = -1;
            int ia = index_of(side ? R->b : R->a, 2, simg(s, a)), ib = index_of(side ? R->a : R->b, 2, simg(s, b));
            uint8_t* mark = (uint8_t*)calloc((size_t)s->nnode, 1);
            if (!mark) return lnp_fail(e, LSFG_NPU_PARAMS_ENOMEM, "out of memory");
            for (int ax = 0; ax < 2 && drv < 0; ax++) {
                memset(mark, 0, (size_t)s->nnode);
                lnp_cone(s, &s->node[a].a[ax], 1, mark);
                for (int i = 0; i < s->nnode && drv < 0; i++) if (mark[i] && is_sample(s, i)) drv = index_of(R->drv, 2, simg(s, i));
            }
            free(mark);
            if (drv < 0 || ia < 0 || ib < 0) return lnp_fail(e, ERR_SH, "an unexpected pairing");
            vv = 2 * drv + side; base_a = 4 * ia; base_b = 4 * ib;
        }
        if (base_a + sch(s, a) != base_b + sch(s, b)) return lnp_fail(e, ERR_SH, "a product of different channels");
        int k = shift_index(sdy(s, b), sdx(s, b));
        if (k < 0 || (v >= 0 && (v != vv || d != k))) return lnp_fail(e, ERR_SH, "one clamp mixes volumes");
        v = vv; d = k;
        if (ng >= 8) return lnp_fail(e, ERR_SH, "a correlation without one gain");
        gains[ng++] = p.t[t].c;
    }
    if (!one_gain(gains, ng, R->beta)) return lnp_fail(e, ERR_SH, "a correlation without one gain over eight channels");
    const int at = v * 9 + d;
    if (gain[at] != 0.0 && (gain[at] != gains[0] || cst[at] != k0)) return lnp_fail(e, ERR_SH, "two clamps of one correlation");
    gain[at] = gains[0];
    cst[at] = k0;
    *vd = at;
    return 0;
}

/* the mix: out_c = mix_b_c + sum mix_w[c][v][k] corr(v, k), clamped by the store; nvol volumes of 9 */
static int corr_mix(lnp_spv* s, const lnp_store* const* st, int nst, const corr_roles* R, int nvol, double* gain,
                    double* cst, double* mix_w, double* mix_b, lnp_err* e) {
    int memo_n = 0, memo[64][2];
    uint64_t seen = 0;
    for (int si = 0; si < nst; si++)
        for (int c = 0; c < st[si]->nval; c++) {
            P p;
            int rc = poly(s, st[si]->val[c], &p, e), o = 4 * si + c;
            if (rc) return rc;
            for (int t = 0; t < p.n; t++) {
                int m = p.t[t].mono, vd = -1;
                if (!mlen(s, m)) { mix_b[o] += p.t[t].c; continue; }
                if (mlen(s, m) != 1 || mpow(s, m, 0) != 1 || s->node[mleaf(s, m, 0)].op != OP_CLAMP) return lnp_fail(e, ERR_SH, "the mix is not affine in the clamped correlations");
                int cl = mleaf(s, m, 0);
                for (int k = 0; k < memo_n; k++) if (memo[k][0] == cl) vd = memo[k][1];
                if (vd < 0) {
                    if ((rc = clamp_corr(s, cl, R, gain, cst, &vd, e))) return rc;
                    if (memo_n >= 64) return lnp_fail(e, ERR_SH, "too many correlations");
                    memo[memo_n][0] = cl; memo[memo_n++][1] = vd;
                    seen |= 1ULL << vd;
                }
                mix_w[o * nvol * 9 + vd] += p.t[t].c;
            }
        }
    int cnt = 0;
    for (int k = 0; k < 64; k++) cnt += (int)((seen >> k) & 1);
    return cnt == nvol * 9 ? 0 : lnp_fail(e, ERR_SH, "%d correlations, expected %d", cnt, nvol * 9);
}

/* ------------------------------------------------------------------------------------------------ rounding */
static double ra(double v) { return v > 0 ? floor(v + 0.5) : v < 0 ? -floor(-v + 0.5) : v; }        /* half away */
static double np_max(double a, double b) { return a != a || b != b ? NAN : a > b ? a : b; }
static int fits(double v, double lim) { return v == v && fabs(v) < lim; }

int lnp_requant(const double* mult, int n, int out_offset, int acc_bits, lnp_rq* rq, lnp_err* e) {
    double lo = INFINITY;
    for (int o = 0; o < n; o++) {
        if (!(mult[o] > 0) || isinf(mult[o])) return lnp_fail(e, ERR_RANGE, "a non-positive multiplier");
        double f = floor(log2(2147483647.0 / mult[o]));
        if (f < lo) lo = f;
    }
    if (!(lo > -200 && lo < 1200)) return lnp_fail(e, ERR_RANGE, "a multiplier out of range");
    int S = (int)lo;
    for (;;) {
        int over = 0;
        for (int o = 0; o < n; o++) over |= nearbyint(mult[o] * ldexp(1.0, S)) >= 2147483648.0;
        if (!over) break;
        S--;
    }
    rq->n = n;
    rq->exact = 1;
    for (int o = 0; o < n; o++) {
        double v = mult[o] * ldexp(1.0, S);
        rq->M[o] = (int64_t)nearbyint(v);
        rq->exact &= (double)rq->M[o] == v;
    }
    rq->pre = S < 33 ? 33 - S : 0;
    if (acc_bits + rq->pre > 31) return lnp_fail(e, ERR_RANGE, "accumulator would overflow: %d bits << %d", acc_bits, rq->pre);
    rq->S = S + rq->pre;
    rq->offset = out_offset;
    return 0;
}

int lnp_conv_params(uint8_t out[LNP_CONV_BYTES], const int64_t* wq, int cin, int cout, const int64_t* bias,
                    const lnp_rq* rq, int qmax16, int u16_in, lnp_err* e) {
    int R = rq->S - 32;
    if (cin > 16 || cout > 16) return lnp_fail(e, ERR_RANGE, "too many channels");
    if (R < 1 || R > 15 || rq->pre < 0 || rq->pre > 8) return lnp_fail(e, ERR_RANGE, "shift %d / pre %d outside the kernel's range", R, rq->pre);
    int64_t hdr[8] = {cin, cout, R, rq->pre, qmax16, rq->offset, u16_in, 0};
    memset(out, 0, LNP_CONV_BYTES);
    for (int k = 0; k < 8; k++) lnp_wr32(out + 4 * k, hdr[k]);
    for (int o = 0; o < cout; o++) {
        for (int t = 0; t < 9; t++)
            for (int c = 0; c < cin; c++) out[32 + ((o * 9 + t) * 4 + c / 4) * 4 + c % 4] = (uint8_t)(int8_t)wq[(t * cin + c) * cout + o];
        lnp_wr32(out + 32 + 2304 + 4 * o, bias[o]);
        lnp_wr32(out + 32 + 2304 + 64 + 4 * o, rq->M[o]);
    }
    return 0;
}

/* nearest 8-bit weights, one float32 scale per output, an int32 bias at weight scale x input step (float64 path) */
static int qconv(const lnp_conv* cv, double in_scale, int64_t* wq, int64_t* bq, double* ws, lnp_err* e) {
    for (int o = 0; o < cv->cout; o++) {
        double mx = -INFINITY;
        for (int t = 0; t < 9; t++) for (int c = 0; c < cv->cin; c++) mx = np_max(mx, fabs(cv->w[t / 3][t % 3][c][o]));
        mx = np_max(mx, 1e-9);
        ws[o] = lnp_f32(np_max(mx / 127.0, fabs(cv->b[o]) / (in_scale * 2.0e9)));
        double bs = (double)((float)ws[o] * (float)in_scale), b = ra(cv->b[o] / bs);
        if (!fits(b, 2147483648.0)) return lnp_fail(e, ERR_RANGE, "a bias out of range");
        bq[o] = (int64_t)b;
        for (int t = 0; t < 9; t++)
            for (int c = 0; c < cv->cin; c++) {
                double q = ra(cv->w[t / 3][t % 3][c][o] / ws[o]);
                if (q != q) return lnp_fail(e, ERR_RANGE, "a weight that is not a number");
                wq[(t * cv->cin + c) * cv->cout + o] = q > 127 ? 127 : q < -127 ? -127 : (int64_t)q;
            }
    }
    return 0;
}

/* the reference's multiplier: weight scale x input scale / output scale, from float32 scales */
static void emu_mult(const double* ws, int n, double in_scale, double out_scale, double* mult) {
    for (int o = 0; o < n; o++) mult[o] = lnp_f32(in_scale) == lnp_f32(out_scale) ? ws[o] : ws[o] * lnp_f32(in_scale) / lnp_f32(out_scale);
}

/* a whole layer: quantised weights to ConvParams. offset/qmax/acc: the output encoding's; u16: high-byte input */
static int layer(const lnp_conv* cv, double in_scale, double out_scale, int offset, int qmax16, int u16, uint8_t* out, lnp_err* e) {
    int64_t wq[9 * 16 * 16], bq[16];
    double ws[16], mult[16];
    lnp_rq rq;
    int rc = qconv(cv, in_scale, wq, bq, ws, e);
    if (rc) return rc;
    emu_mult(ws, cv->cout, u16 ? EW_SCALE : STEP, out_scale, mult);
    if ((rc = lnp_requant(mult, cv->cout, offset, u16 ? 30 : 24, &rq, e))) return rc;
    return lnp_conv_params(out, wq, cv->cin, cv->cout, bq, &rq, qmax16, u16, e);
}

/* ------------------------------------------------------------------------------------------------ the decode */
typedef struct { const uint8_t* dll; size_t n; lnp_err* e; lsfg_npu_model* m; unsigned flags; int mid; } dec;

/* Every sample that is not warped reads one coordinate, the texel centre (stride gid + 0.5) / size, and every store
   writes at gid: the positions the kernels assume (stride 2 in alpha0 and alpha2 only). */
static int check_grid(lnp_spv* s, int stride, lnp_err* e) {
    int cx = -1, cy = -1;
    for (int i = 0; i < s->nnode; i++) {
        if (!is_sample(s, i) || moving(s, i)) continue;
        if (cx >= 0 && (cx != s->node[i].a[0] || cy != s->node[i].a[1])) return lnp_fail(e, ERR_SH, "samples at more than one coordinate");
        cx = s->node[i].a[0];
        cy = s->node[i].a[1];
    }
    for (int ax = 0; ax < 2 && cx >= 0; ax++) {
        P p;
        int rc = poly(s, ax ? cy : cx, &p, e), seen = 0;
        if (rc) return rc;
        for (int t = 0; t < p.n; t++) {
            int m = p.t[t].mono, size = 0, gid = 0, other = 0;
            for (int j = 0; j < mlen(s, m); j++) {
                const lnp_node* l = &s->node[mleaf(s, m, j)];
                if (l->op == OP_SIZE && l->iv[1] == ax && mpow(s, m, j) == -1) size++;
                else if (l->op == OP_GID && l->iv[0] == ax && mpow(s, m, j) == 1) gid++;
                else other++;
            }
            if (size == 1 && gid == 1 && !other && p.t[t].c == stride) seen |= 1;
            else if (size == 1 && !gid && !other && p.t[t].c == 0.5) seen |= 2;
            else seen |= 4;
        }
        if (seen != 3) return lnp_fail(e, ERR_SH, "samples off the texel centres of stride %d", stride);
    }
    for (int k = 0; k < s->nstore; k++) {
        const int at[2] = {s->store[k].x, s->store[k].y};
        for (int ax = 0; ax < 2; ax++)
            if (s->node[at[ax]].op != OP_GID || s->node[at[ax]].iv[0] != ax) return lnp_fail(e, ERR_SH, "a store away from its invocation");
    }
    return 0;
}

/* One module at timestamp T (first: the FirstIter branch, or -1 for a module without uniforms), its sampling grid
   checked. Only the first store of 302 is read: the rest builds the mask's mip levels through workgroup memory. */
static int analyse(dec* d, int mid, double T, int first, lnp_spv* s) {
    const lnp_set sets[3] = {{"Timestamp", T}, {"FirstIter", first}, {"FirstIterS", 0}};
    const uint8_t* p = NULL;
    size_t len = 0;
    d->mid = mid;   /* (the reason of a refusal names it) */
    int rc = pe_resource(d->dll, d->n, (uint32_t)mid + 49, &p, &len, d->e);   /* the native-FP16 twin */
    if (rc) return rc;
    rc = lnp_spv_analyse(p, len, sets, first < 0 ? 0 : 3, mid == 302, s, d->e);
    if (!rc && (rc = check_grid(s, mid == 290 || mid == 292 ? 2 : 1, d->e))) lnp_spv_free(s);
    return rc;
}

/* a plain convolution pass of the expected shape */
static int conv_module(dec* d, int mid, int keep, int cin, int cout, lnp_conv* cv) {
    lnp_spv s;
    int rc = analyse(d, mid, 0.5, -1, &s), used = 0;
    if (rc) return rc;
    rc = affine_conv(&s, keep, cv, d->e);
    lnp_spv_free(&s);
    if (rc) return rc;
    for (int c = 0; c < cv->cin; c++)
        for (int t = 0; t < 9; t++)
            for (int o = 0; o < cv->cout; o++) if (cv->w[t / 3][t % 3][c][o] != 0.0) used = c + 1;
    if (used != cin || cv->cout != cout) return lnp_fail(d->e, ERR_SH, "%d -> %d channels, expected %d -> %d", used, cv->cout, cin, cout);
    cv->cin = cin;
    return 0;
}

static int gen_convs(dec* d) {
    for (int k = 0; k < 9; k++) {   /* gamma1..3 (282..284), delta1..3 (286..288), delta6..8 (294..296) */
        int g = k / 3, i = k % 3, n = g == 2 ? 4 : 8;
        lnp_conv cv;
        int rc = conv_module(d, (g == 0 ? 282 : g == 1 ? 286 : 294) + i, g < 2 && !i ? 9 : 0, g < 2 && !i ? 9 : n, n, &cv);
        if (rc || (rc = layer(&cv, STEP, STEP, 0, 0, 0, g == 0 ? d->m->g[i] : g == 1 ? d->m->d[i] : d->m->db[i], d->e))) return rc;
    }
    return 0;
}

static int pass0(dec* d) {
    lnp_spv s;
    double gain[9], cst[9];
    int rc = analyse(d, 280, 0.5, 1, &s);
    if (rc) return rc;
    rc = corr_volume(&s, gain, cst, d->e);
    lnp_spv_free(&s);
    if (rc) return rc;
    for (int o = 0; o < 9; o++) {   /* the 72 -> 9 reduction as an 8-bit layer, then Pass0Params' m and c */
        if (!(gain[o] >= 0)) return lnp_fail(d->e, ERR_RANGE, "a negative correlation gain");
        double ws = lnp_f32(np_max(gain[o], 1e-9) / 127.0), bs = (double)((float)ws * (float)STEP), b = ra(cst[o] / bs);
        double m = nearbyint(255.0 * (127.0 * ws) / 16646400.0 * 4294967296.0), c = nearbyint(255.0 * (b * bs) * 65536.0);
        if (!(m > 0 && m < 65536) || !fits(b, 2147483648.0) || !fits(c, 2147483648.0)) return lnp_fail(d->e, ERR_RANGE, "parameters out of range");
        d->m->p0_m[o] = (int32_t)m;
        d->m->p0_c[o] = (int32_t)c;
    }
    for (int k = 0; k < 2; k++) {   /* the warps the kernels assume: prev at p + T m.xy, cur at p + (1 - T) m.zw */
        double T = k ? 0.25 : 0.5;
        int32_t ins[LNP_MAX_IMAGES];
        chsum a[2], b[2];
        if ((rc = analyse(d, 280, T, 0, &s))) return rc;
        if (lnp_by_binding(&s, 0, ins, LNP_MAX_IMAGES) < 5) rc = lnp_fail(d->e, ERR_SH, "too few inputs");
        if (!rc) rc = warp_coefs(&s, ins, 2, ins[4], a, d->e);
        if (!rc) rc = warp_coefs(&s, ins + 2, 2, ins[4], b, d->e);
        lnp_spv_free(&s);
        if (rc) return rc;
        if (!only(&a[0], 0, T) || !only(&a[1], 1, T) || !only(&b[0], 2, 1 - T) || !only(&b[1], 3, 1 - T))
            return lnp_fail(d->e, ERR_SH, "unexpected warp coefficients");
    }
    return 0;
}

static int motion(dec* d) {
    for (int g = 0; g < 2; g++) {   /* gamma4 (285), delta4 (289): the weights do not move with T, the mask lookups do */
        lnp_conv cv[2];
        for (int k = 0; k < 2; k++) {
            lnp_spv s;
            double T = k ? 0.25 : 0.5, skip[4] = {0, 0, 0, 0}, kxy = 0, kzw = 0;
            int rc = analyse(d, g ? 289 : 285, T, 0, &s);
            if (rc) return rc;
            rc = motion_pass(&s, &cv[k], skip, &kxy, &kzw, d->e);
            lnp_spv_free(&s);
            if (rc) return rc;
            for (int c = 0; c < 4; c++) if (skip[c] != 2.0) return lnp_fail(d->e, ERR_SH, "a skip factor other than 2");
            if (!(fabs(kxy - T / 2) < 1e-12) || !(fabs(kzw - (1 - T) / 2) < 1e-12)) return lnp_fail(d->e, ERR_SH, "unexpected mask lookup coefficients");
        }
        if (memcmp(&cv[0], &cv[1], sizeof cv[0])) return lnp_fail(d->e, ERR_SH, "weights that move with the timestamp");
        int rc = layer(&cv[0], EW_SCALE, 1.0 / 256.0, 32768, 1, 1, g ? d->m->d[3] : d->m->g[3], d->e);
        if (rc) return rc;
    }
    return 0;
}

/* delta9 (297): out = conv + the coarser out2 */
static int delta9(dec* d) {
    lnp_spv s;
    lnp_conv cv;
    int32_t ins[LNP_MAX_IMAGES];
    int rc = analyse(d, 297, 0.5, 0, &s);
    if (rc) return rc;
    memset(&cv, 0, sizeof cv);
    cv.cin = cv.cout = 4;
    if (lnp_by_binding(&s, 0, ins, LNP_MAX_IMAGES) < 2 || s.store[0].nval != 4) rc = lnp_fail(d->e, ERR_SH, "unexpected images");
    for (int c = 0; c < 4 && !rc; c++) {
        P p;
        double skip = 0.0;
        if ((rc = poly(&s, s.store[0].val[c], &p, d->e))) break;
        for (int t = 0; t < p.n && !rc; t++) {
            if (!mlen(&s, p.t[t].mono)) { cv.b[c] += p.t[t].c; continue; }
            int smp = single_sample(&s, p.t[t].mono), at = smp < 0 ? -1 : tap(&s, smp);
            if (at >= 0 && simg(&s, smp) == ins[0]) cv.w[at / 3][at % 3][sch(&s, smp)][c] += p.t[t].c;
            else if (at == 4 && simg(&s, smp) == ins[1] && sch(&s, smp) == c) skip += p.t[t].c;
            else rc = lnp_fail(d->e, ERR_SH, "an unexpected term");
        }
        if (!rc && skip != 1.0) rc = lnp_fail(d->e, ERR_SH, "a skip factor other than 1");
    }
    lnp_spv_free(&s);
    return rc ? rc : layer(&cv, EW_SCALE, 1.0 / 1024.0, 32768, 1, 1, d->m->db[3], d->e);
}

typedef struct { double gain[36], cst[36], mix_w[144], mix_b[4]; } d5_def;

/* delta5 (281) at timestamp T, and the sampling the kernels assume: the coarse fields at p + k up(p), k = 1 - T for
   the xy halves and T for zw; the features warped by 1 x that sample */
static int delta5_at(dec* d, double T, d5_def* o) {
    lnp_spv s;
    int32_t ins[LNP_MAX_IMAGES];
    unsigned keys = 0;
    int rc = analyse(d, 281, T, 0, &s);
    if (rc) return rc;
    memset(o, 0, sizeof *o);
    if (lnp_by_binding(&s, 0, ins, LNP_MAX_IMAGES) < 6 || s.store[0].nval != 4) { lnp_spv_free(&s); return lnp_fail(d->e, ERR_SH, "unexpected images"); }
    const lnp_store* st = &s.store[0];
    corr_roles R = {ins, ins + 2, ins + 4, 0};
    rc = corr_mix(&s, &st, 1, &R, 4, o->gain, o->cst, o->mix_w, o->mix_b, d->e);
    for (int i = 0; i < s.nnode && !rc; i++) {
        if (!is_sample(&s, i) || index_of(ins + 4, 2, simg(&s, i)) < 0 || !moving(&s, i)) continue;
        for (int ax = 0; ax < 2 && !rc; ax++) {
            P p;
            if ((rc = poly(&s, s.node[i].a[ax], &p, d->e))) break;
            for (int t = 0; t < p.n; t++)
                for (int j = 0; j < mlen(&s, p.t[t].mono); j++) {
                    int l = mleaf(&s, p.t[t].mono, j), ch = sch(&s, l);
                    if (!is_sample(&s, l) || simg(&s, l) != simg(&s, i) || moving(&s, l)) continue;
                    if (ch % 2 != ax || p.t[t].c != (ch < 2 ? 1 - T : T)) rc = lnp_fail(d->e, ERR_SH, "unexpected sampling coefficients");
                    keys |= 1u << (4 * index_of(ins + 4, 2, simg(&s, i)) + ch);
                }
        }
    }
    if (!rc && keys != 0xFFu) rc = lnp_fail(d->e, ERR_SH, "unexpected motion sampling");
    for (int k = 0; k < 4 && !rc; k++) {
        chsum c[2];
        int side = k % 2;
        rc = warp_coefs(&s, ins + 2 * side, 2, ins[4 + k / 2], c, d->e);
        if (!rc && (!only(&c[0], 2 * side, 1.0) || !only(&c[1], 2 * side + 1, 1.0))) rc = lnp_fail(d->e, ERR_SH, "a feature warp coefficient other than 1");
    }
    lnp_spv_free(&s);
    return rc;
}

static int delta5(dec* d) {
    d5_def D, D2;
    int rc = delta5_at(d, 0.5, &D);
    if (rc || (rc = delta5_at(d, 0.25, &D2))) return rc;
    if (memcmp(&D, &D2, sizeof D)) return lnp_fail(d->e, ERR_SH, "weights that move with the timestamp");
    /* Delta5Params' integers: m_k (u16), C_k, B_c, wq (int16) [c][v][k] */
    uint8_t* o = d->m->d5;
    for (int k = 0; k < 9; k++) {
        for (int v = 1; v < 4; v++)
            if (!(fabs(D.gain[v * 9 + k] - D.gain[k]) <= 1e-8 + 1e-5 * fabs(D.gain[k])) || !(fabs(D.cst[v * 9 + k] - D.cst[k]) <= 1e-8 + 1e-5 * fabs(D.cst[k])))
                return lnp_fail(d->e, ERR_SH, "volumes with different gains");
        double m = nearbyint(D.gain[k] * 8192 * 32 * 65536.0 / (4080.0 * 255.0)), c = nearbyint(D.cst[k] * 8192 * 32);
        if (!(m > 0 && m < 65536) || !fits(c, 1e9)) return lnp_fail(d->e, ERR_RANGE, "gains out of range");
        lnp_wr32(o + 4 * k, (int64_t)m);
        lnp_wr32(o + 36 + 4 * k, (int64_t)c + 16);
    }
    for (int c = 0; c < 4; c++) {
        double B = nearbyint(D.mix_b[c] * 255.0 * 524288.0);
        int64_t pos = 0, neg = 0;
        for (int t = 0; t < 36; t++) {
            double q = nearbyint(D.mix_w[c * 36 + t] * 255.0 * 524288.0 / 8192);
            if (!fits(q, 32768)) return lnp_fail(d->e, ERR_RANGE, "a mix weight out of range");
            lnp_wr16(o + 88 + 2 * (c * 36 + t), (int64_t)q);
            if (q > 0) pos += (int64_t)q * 8192; else neg += (int64_t)q * 8192;
        }
        if (!fits(B, 1e12) || (int64_t)B + 262144 + pos >= 2147483648LL || (int64_t)B + 262144 + neg < -2147483648LL) return lnp_fail(d->e, ERR_RANGE, "the mix does not fit");
        lnp_wr32(o + 72 + 4 * c, (int64_t)B + 262144);
    }
    return 0;
}

/* alpha0..3's nearest 8-bit weights: in float32, as the reference does for these four */
static int quantise_alpha(const lnp_conv* cv, lnp_q8* q, lnp_err* e) {
    const float step = 1.0f / 255.0f;
    int D = 9 * cv->cin;
    for (int o = 0; o < cv->cout; o++) {
        float mx = 1e-9f, b = (float)cv->b[o];
#define W(d) ((float)cv->w[(d) / cv->cin / 3][(d) / cv->cin % 3][(d) % cv->cin][o])
        for (int d = 0; d < D; d++) if (fabsf(W(d)) > mx) mx = fabsf(W(d));
        float ws = mx / 127.0f, least = fabsf(b) / (step * 2.0e9f);
        if (least > ws) ws = least;
        float bs = ws * step;
        double bq = ra((double)b / (double)bs);
        if (!fits(bq, 2147483648.0)) return lnp_fail(e, ERR_RANGE, "a bias out of range");
        q->bq[o] = (int64_t)bq;
        q->ws[o] = (double)ws;
        for (int d = 0; d < D; d++) {
            float v = W(d) / ws;
            v = v > 0 ? floorf(v + 0.5f) : -floorf(-v + 0.5f);
            if (!fits(v, 128)) return lnp_fail(e, ERR_RANGE, "a weight out of range");
            q->wq[d * cv->cout + o] = (int64_t)v;
        }
#undef W
    }
    return 0;
}

/* alpha0..3 (290..293) */
#define PIC_W 1920
#define PIC_H 1080
#define PICS 3
static int alpha(dec* d) {
    static const int cin[4] = {1, 4, 4, 8}, cout[4] = {4, 4, 8, 8};
    lnp_conv cv[4];
    lnp_q8 q[4];
    int rc = 0;
    for (int a = 0; a < 4 && !rc; a++) {
        rc = conv_module(d, 290 + a, 0, cin[a], cout[a], &cv[a]);
        if (!rc) rc = quantise_alpha(&cv[a], &q[a], d->e);
    }
    if (!rc && !(d->flags & LSFG_NPU_PARAMS_NEAREST)) {
        uint8_t *img = (uint8_t*)malloc((size_t)PICS * PIC_W * PIC_H), *pics[PICS];
        if (!img) return lnp_fail(d->e, LSFG_NPU_PARAMS_ENOMEM, "out of memory");
        for (int k = 0; k < PICS; k++) lnp_fit_picture(pics[k] = img + (size_t)k * PIC_W * PIC_H, PIC_W, PIC_H, (uint32_t)k + 1);
        rc = lnp_fit_alpha(cv, q, pics, PICS, PIC_W, PIC_H, 3, d->e);
        free(img);
    }
    for (int a = 0; a < 4 && !rc; a++) {
        lnp_rq rq;
        uint8_t* out = d->m->alpha + a * LNP_CONV_BYTES;
        if ((rc = lnp_requant(q[a].ws, cout[a], 0, 24, &rq, d->e))) break;
        if (!rq.exact) return lnp_fail(d->e, ERR_RANGE, "an inexact requantisation");
        if ((rc = lnp_conv_params(out, q[a].wq, cin[a], cout[a], q[a].bq, &rq, 0, 0, d->e)) || a) continue;
        memset(out + 32, 0, 2304);   /* alpha0 reads space-to-depth words: tap (ky, kx) goes to byte at[ky * 3 + kx] */
        static const uint8_t at[9] = {3, 18, 19, 33, 48, 49, 35, 50, 51};
        for (int o = 0; o < 4; o++) for (int t = 0; t < 9; t++) out[32 + 144 * o + at[t]] = (uint8_t)(int8_t)q[a].wq[t * 4 + o];
    }
    return rc;
}

/* beta0 (298) as BetaParams' integers: corr13 = clamp((((S m) >> 16) + C) >> sh), out = (B + sum wq corr13) >> ms */
static int beta0(dec* d, uint8_t* o) {
    lnp_spv s;
    int32_t ins[LNP_MAX_IMAGES], outs[LNP_MAX_IMAGES];
    double gain[18] = {0}, cst[18] = {0}, mix_w[144] = {0}, mix_b[8] = {0}, gmax = 0;
    int rc = analyse(d, 298, 0.5, -1, &s);
    if (rc) return rc;
    if (lnp_by_binding(&s, 0, ins, LNP_MAX_IMAGES) != 6 || lnp_by_binding(&s, 1, outs, LNP_MAX_IMAGES) != 2) rc = lnp_fail(d->e, ERR_SH, "expected six inputs and two outputs");
    if (!rc) {
        const lnp_store* st[2] = {store_of(&s, outs[0]), store_of(&s, outs[1])};
        corr_roles R = {ins, ins + 4, NULL, 1};
        rc = st[0] && st[1] ? corr_mix(&s, st, 2, &R, 2, gain, cst, mix_w, mix_b, d->e) : lnp_fail(d->e, ERR_SH, "an output never stored");
    }
    lnp_spv_free(&s);
    if (rc) return rc;
    for (int k = 0; k < 18; k++) { if (!(gain[k] > 0)) return lnp_fail(d->e, ERR_RANGE, "a gain that is not positive"); if (gain[k] > gmax) gmax = gain[k]; }
    double shf = floor(log2(65535.0 * 65025.0 / (8192 * 65536.0 * gmax)));
    if (!(shf >= 1 && shf <= 15)) return lnp_fail(d->e, ERR_RANGE, "correlation shift out of range");
    int sh = (int)shf, ms;
    for (int k = 0; k < 18; k++) {
        double m = nearbyint(gain[k] * 8192 * (1 << sh) * 65536.0 / 65025.0), c = nearbyint(cst[k] * 8192 * (1 << sh));
        if (!(m > 0 && m < 65536) || !fits(c, 1e9)) return lnp_fail(d->e, ERR_RANGE, "gains out of range");
        lnp_wr32(o + 4 * k, (int64_t)m);
        lnp_wr32(o + 72 + 4 * k, (int64_t)c + (1 << (sh - 1)));
    }
    int64_t wq[8][18], B[8];
    for (ms = 19; ms > 8; ms--) {   /* the finest mix scale whose weights fit int16 and whose sums fit int32 */
        int ok = 1;
        for (int c = 0; c < 8; c++) {
            double b = nearbyint(mix_b[c] * 255.0 * (1 << ms));
            int64_t pos = 0, neg = 0;
            for (int t = 0; t < 18; t++) {
                double q = nearbyint(mix_w[c * 18 + t] * 255.0 * (1 << ms) / 8192);
                ok &= fits(q, 32768);
                wq[c][t] = fits(q, 32768) ? (int64_t)q : 0;
                if (q > 0) pos += wq[c][t] * 8192; else neg += wq[c][t] * 8192;
            }
            ok &= fits(b, 2147483648.0);
            B[c] = (fits(b, 2147483648.0) ? (int64_t)b : 0) + (1 << (ms - 1));
            ok &= B[c] > -1073741824LL && B[c] < 1073741824LL && B[c] + pos < 2147483648LL && B[c] + neg >= -2147483648LL;
        }
        if (ok) break;
    }
    if (ms == 8) return lnp_fail(d->e, ERR_RANGE, "the mix does not fit");
    lnp_wr32(o + 144, sh);
    lnp_wr32(o + 148, ms);
    for (int c = 0; c < 8; c++) {
        lnp_wr32(o + 152 + 4 * c, B[c]);
        for (int k = 0; k < 9; k++) { lnp_wr16(o + 184 + 4 * (c * 9 + k), wq[c][k]); lnp_wr16(o + 186 + 4 * (c * 9 + k), wq[c][9 + k]); }
    }
    return 0;
}

static int plain(const lnp_spv* s, int i) { while (s->node[i].op == OP_CVT) i = s->node[i].a[0]; return i; }
static int is_one(const lnp_spv* s, int i) { return s->node[i].op == OP_CONST && s->node[i].fv == 1.0; }
/* node i is s step(UiThreshold, s) with s = 1 / (exp + 1), and nothing else */
static int thresholded_sigmoid(const lnp_spv* s, int i, int ex) {
    const lnp_node* m = &s->node[plain(s, i)];
    for (int k = 0; m->op == OP_MUL && k < 2; k++) {
        const int sig = m->a[k];
        const lnp_node *q = &s->node[sig], *st = &s->node[m->a[1 - k]];
        if (q->op != OP_DIV || st->op != OP_STEP || st->a[1] != sig || !is_one(s, q->a[0])) continue;
        const lnp_node *under = &s->node[q->a[1]], *edge = &s->node[plain(s, st->a[0])];
        if (under->op != OP_ADD || edge->op != OP_UFIELD || strcmp(lnp_str(s, edge->iv[0]), "UiThreshold")) continue;
        return (under->a[0] == ex && is_one(s, under->a[1])) || (under->a[1] == ex && is_one(s, under->a[0]));
    }
    return 0;
}

/* beta4 (302): the logit L of its first store, m = s step(UiThreshold, s) with s = 1 / (exp(-L) + 1) */
static int beta4(dec* d, uint8_t* o) {
    lnp_spv s;
    lnp_conv cv;
    P p = {NULL, 0};
    int32_t ins[LNP_MAX_IMAGES], outs[LNP_MAX_IMAGES];
    int rc = analyse(d, 302, 0.5, -1, &s), nexp = 0, ex = -1;
    if (rc) return rc;
    memset(&cv, 0, sizeof cv);
    cv.cin = 8; cv.cout = 1;
    uint8_t* mark = (uint8_t*)calloc((size_t)s.nnode, 1);
    if (!mark) rc = lnp_fail(d->e, LSFG_NPU_PARAMS_ENOMEM, "out of memory");
    else if (lnp_by_binding(&s, 0, ins, LNP_MAX_IMAGES) != 2 || lnp_by_binding(&s, 1, outs, LNP_MAX_IMAGES) < 1 || s.store[0].image != outs[0]) rc = lnp_fail(d->e, ERR_SH, "unexpected images");
    else {
        lnp_cone(&s, s.store[0].val, s.store[0].nval, mark);
        for (int i = 0; i < s.nnode; i++) if (mark[i] && s.node[i].op == OP_EXP) { nexp++; ex = i; }
        int form = nexp == 1 && s.store[0].nval > 0;
        for (int k = 0; form && k < s.store[0].nval; k++) form = thresholded_sigmoid(&s, s.store[0].val[k], ex);
        rc = form ? poly(&s, s.node[ex].a[0], &p, d->e) : lnp_fail(d->e, ERR_SH, "not the sigmoid-and-threshold form");
    }
    for (int t = 0; !rc && t < p.n; t++) {
        if (!mlen(&s, p.t[t].mono)) { cv.b[0] -= p.t[t].c; continue; }
        int smp = single_sample(&s, p.t[t].mono), at = smp < 0 ? -1 : tap(&s, smp), im = smp < 0 ? -1 : index_of(ins, 2, simg(&s, smp));
        if (at < 0 || im < 0) rc = lnp_fail(d->e, ERR_SH, "the logit is not affine in samples");
        else cv.w[at / 3][at % 3][4 * im + sch(&s, smp)][0] -= p.t[t].c;
    }
    free(mark);
    lnp_spv_free(&s);
    if (rc || (rc = layer(&cv, STEP, LOGIT_SCALE, 1, 0, 0, o, d->e))) return rc;
    for (int q = 0; q < 256; q++) {   /* the 8-bit sigmoid of each logit code */
        double v = floor(1.0 / (1.0 + exp(-(lnp_f32(LOGIT_SCALE) * (q - 1)))) / lnp_f32(STEP) + 0.5);
        o[LNP_CONV_BYTES + q] = (uint8_t)(v > 255 ? 255 : v);
    }
    return 0;
}

static int beta(dec* d) {
    uint8_t* o = d->m->beta;
    int rc = beta0(d, o);
    for (int k = 0; k < 3 && !rc; k++) {   /* beta1..3 (299..301) */
        lnp_conv cv;
        rc = conv_module(d, 299 + k, 0, 8, 8, &cv);
        if (!rc) rc = layer(&cv, STEP, STEP, 0, 0, 0, o + 472 + k * LNP_CONV_BYTES, d->e);
    }
    return rc ? rc : beta4(d, o + 472 + 3 * LNP_CONV_BYTES);
}

/* A 64-bit hash, to recognise a file and to notice a damaged one (not a cryptographic one). */
static uint64_t hash64(const void* data, size_t n, uint64_t h) {
    const uint8_t* p = (const uint8_t*)data;
    for (; n; ) {
        uint64_t w = 0;
        size_t k = n < 8 ? n : 8;
        memcpy(&w, p, k);
        h = (h ^ w) * 0x9FB21C651E98DF25ULL;
        h ^= h >> 32;
        p += k; n -= k;
    }
    return h;
}
#define MODEL_VERSION 2   /* raise it when the decoded model's layout or values change */
static uint64_t model_key(const void* dll, size_t n, unsigned flags) { return hash64(dll, n, (uint64_t)n * 256 + MODEL_VERSION * 16 + flags); }

int lsfg_npu_model_save(const lsfg_npu_model* m, uint8_t** out, size_t* out_len) {
    if (!m || !out || !out_len) return LSFG_NPU_PARAMS_EARG;
    uint8_t* p = (uint8_t*)malloc(sizeof *m + 8);
    if (!p) return LSFG_NPU_PARAMS_ENOMEM;
    uint64_t sum = hash64(m, sizeof *m, 1);
    memcpy(p, m, sizeof *m);
    memcpy(p + sizeof *m, &sum, 8);
    *out = p;
    *out_len = sizeof *m + 8;
    return 0;
}

int lsfg_npu_model_load(const void* saved, size_t len, const void* dll, size_t dll_len, unsigned flags, lsfg_npu_model** out, char* why, size_t why_len) {
    lnp_err e = {why, why_len};
    uint64_t sum;
    if (why && why_len) why[0] = 0;
    if (!saved || !dll || !out) return lnp_fail(&e, LSFG_NPU_PARAMS_EARG, "null argument");
    *out = NULL;
    if (len != sizeof **out + 8) return lnp_fail(&e, LSFG_NPU_PARAMS_EFORMAT, "not a saved model of this version");
    lsfg_npu_model* m = (lsfg_npu_model*)malloc(sizeof *m);
    if (!m) return lnp_fail(&e, LSFG_NPU_PARAMS_ENOMEM, "out of memory");
    memcpy(m, saved, sizeof *m);
    memcpy(&sum, (const uint8_t*)saved + sizeof *m, 8);
    const char* bad = sum != hash64(m, sizeof *m, 1) ? "the saved model is damaged" : m->key != model_key(dll, dll_len, flags) ? "the saved model is another DLL's, or another version's" : NULL;
    if (bad) { free(m); return lnp_fail(&e, LSFG_NPU_PARAMS_EFORMAT, "%s", bad); }
    *out = m;
    return 0;
}

int lsfg_npu_model_decode(const void* dll, size_t dll_len, unsigned flags, lsfg_npu_model** out, char* why, size_t why_len) {
    lnp_err e = {why, why_len};
    if (why && why_len) why[0] = 0;
    if (!dll || !out) return lnp_fail(&e, LSFG_NPU_PARAMS_EARG, "null argument");
    *out = NULL;
    lsfg_npu_model* m = (lsfg_npu_model*)calloc(1, sizeof *m);
    if (!m) return lnp_fail(&e, LSFG_NPU_PARAMS_ENOMEM, "out of memory");
    char reason[160] = "";
    lnp_err in = {reason, sizeof reason};
    dec d = {(const uint8_t*)dll, dll_len, &in, m, flags, 0};
    static int (*const step[])(dec*) = {pass0, gen_convs, motion, delta9, delta5, alpha, beta};
    for (size_t k = 0; k < sizeof step / sizeof *step; k++) {
        int rc = step[k](&d);
        if (rc) { free(m); return lnp_fail(&e, rc, "module %d: %s", d.mid, reason); }
    }
    m->key = model_key(dll, dll_len, flags);
    *out = m;
    return 0;
}

int lsfg_npu_model_from_dll(const void* dll, size_t dll_len, lsfg_npu_model** out, char* why, size_t why_len) {
    return lsfg_npu_model_decode(dll, dll_len, 0, out, why, why_len);
}

void lsfg_npu_model_free(lsfg_npu_model* m) { free(m); }
