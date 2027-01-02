/* SPDX-License-Identifier: GPL-3.0-or-later */

/* lsfg_npu_params: a symbolic evaluator for the SPIR-V compute shaders of the frame-generation passes.
 *
 * Every value becomes a node of a hash-consed expression DAG whose leaves are texture samples, invocation ids,
 * image sizes, uniform fields and constants; constants fold at the node's own precision (half or float). A node can
 * be read back as a Laurent polynomial over leaves, whose coefficients are float64 sums in insertion order. Only
 * the instructions these passes use are accepted; anything else, and any branch that does not fold to a constant,
 * is a refusal. Compile with -ffp-contract=off. */
/* "The reference" in these files' comments is the Python packer whose bytes this code reproduces. */
#include "lsfg_npu_params_int.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Budgets, so that no file can make the evaluator run away (the real modules need about 23 KB, an id bound of 1200,
   2200 nodes and 16000 polynomial terms). */
#define MAX_BYTES (1 << 17)
#define MAX_BOUND (1 << 14)
#define MAX_NODES (1 << 13)
#define MAX_WORK (1 << 24)
#define MAX_DEPTH 6

int lnp_fail(lnp_err* e, int code, const char* fmt, ...) {
    if (e && e->why && e->len) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(e->why, e->len, fmt, ap);
        va_end(ap);
    }
    return code;
}

int lnp_grow(void** p, int* cap, int need, size_t elem) {
    if (need < 0 || need > (1 << 25)) return -1;
    int c = *cap ? *cap : 16;
    while (c < need) c *= 2;
    void* q = realloc(*p, (size_t)c * elem);
    if (!q) return -1;
    *p = q;
    *cap = c;
    return 0;
}

double lnp_f32(double v) { return (double)(float)v; }

/* double to the nearest half (ties to even), as numpy's float16 of a double */
double lnp_half(double v) {
    if (v != v || v == 0.0 || isinf(v)) return v;
    int ex;
    double a = fabs(v);
    frexp(a, &ex);
    int e = ex - 1 < -14 ? -14 : ex - 1;
    double q = ldexp(1.0, e - 10);
    double r = nearbyint(a / q) * q;
    if (r > 65504.0) r = INFINITY;
    return copysign(r, v);
}

static double half_bits(uint32_t h) {
    int e = (h >> 10) & 31, m = h & 1023;
    double v = e == 0 ? ldexp(m, -24) : e == 31 ? (m ? NAN : INFINITY) : ldexp(1024 + m, e - 25);
    return (h & 0x8000) ? -v : v;
}

static float f32_bits(uint32_t w) { float f; memcpy(&f, &w, 4); return f; }

/* ------------------------------------------------------------------------------------------------ the DAG */
static uint64_t mix64(uint64_t h, uint64_t v) {
    h ^= v + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
    return h * 0xff51afd7ed558ccdULL;
}

static uint64_t node_hash(const lnp_node* n) {
    uint64_t h = mix64(n->op, ((uint64_t)n->dt << 8) | n->na);
    for (int k = 0; k < n->na; k++) h = mix64(h, (uint64_t)(uint32_t)n->a[k]);
    if (n->op == OP_CONST && n->dt <= DT_F32) {
        double f = n->fv == 0.0 ? 0.0 : n->fv;     /* 0.0 == -0.0 */
        uint64_t b;
        memcpy(&b, &f, 8);
        return mix64(h, b);
    }
    for (int k = 0; k < 5; k++) h = mix64(h, (uint64_t)n->iv[k]);
    return h;
}

static int node_eq(const lnp_node* x, const lnp_node* y) {
    if (x->op != y->op || x->dt != y->dt || x->na != y->na) return 0;
    for (int k = 0; k < x->na; k++) if (x->a[k] != y->a[k]) return 0;
    if (x->op == OP_CONST && x->dt <= DT_F32) return x->fv == y->fv;   /* NaN never equal */
    for (int k = 0; k < 5; k++) if (x->iv[k] != y->iv[k]) return 0;
    return 1;
}

static int is_commutative(int op) { return op == OP_ADD || op == OP_MUL || op == OP_IADD || op == OP_IMUL || op == OP_EQ || op == OP_NE; }

/* returns the node id, or -1 when out of memory */
static int mk(lnp_spv* s, lnp_node n) {
    if (is_commutative(n.op) && n.na == 2 && n.a[0] > n.a[1]) { int t = n.a[0]; n.a[0] = n.a[1]; n.a[1] = t; }
    if (s->nnode * 2 >= s->hcap) {
        int cap = s->hcap ? s->hcap * 2 : 4096;
        int32_t* h = (int32_t*)calloc((size_t)cap, sizeof *h);
        if (!h) return -1;
        for (int i = 0; i < s->nnode; i++) {
            size_t j = (size_t)node_hash(&s->node[i]) & (size_t)(cap - 1);
            while (h[j]) j = (j + 1) & (size_t)(cap - 1);
            h[j] = i + 1;
        }
        free(s->hash);
        s->hash = h;
        s->hcap = cap;
    }
    size_t j = (size_t)node_hash(&n) & (size_t)(s->hcap - 1);
    while (s->hash[j]) {
        if (node_eq(&s->node[s->hash[j] - 1], &n)) return s->hash[j] - 1;
        j = (j + 1) & (size_t)(s->hcap - 1);
    }
    if (s->nnode >= MAX_NODES || LNP_GROW(s->node, s->cnode, s->nnode + 1)) return -1;
    n.data = n.op == OP_SAMPLE;
    for (int k = 0; k < n.na; k++) n.data |= s->node[n.a[k]].data;
    s->node[s->nnode] = n;
    s->hash[j] = ++s->nnode;
    return s->nnode - 1;
}

static int is_const(const lnp_spv* s, int i) { return s->node[i].op == OP_CONST; }
static int is_float(int dt) { return dt == DT_F16 || dt == DT_F32; }
/* a constant's value as a double (Python's float() of it) */
static double cval(const lnp_spv* s, int i) { return is_float(s->node[i].dt) ? s->node[i].fv : (double)s->node[i].iv[0]; }

/* a constant of type dt from a double or an integer (is_int), normalised as the reference does */
static int mk_const(lnp_spv* s, int dt, double f, int64_t iv, int is_int) {
    lnp_node n;
    memset(&n, 0, sizeof n);
    n.op = OP_CONST;
    n.dt = (uint8_t)dt;
    if (dt == DT_F16) n.fv = lnp_half(is_int ? (double)iv : f);
    else if (dt == DT_F32) n.fv = lnp_f32(is_int ? (double)iv : f);
    else if (dt == DT_B) n.iv[0] = is_int ? iv != 0 : f != 0.0;
    else {
        if (!is_int) {
            if (!(fabs(f) < 9.2e18)) return -2;   /* int() of inf / nan: refused */
            iv = (int64_t)f;                       /* truncation */
        }
        uint32_t u = (uint32_t)(uint64_t)iv;
        n.iv[0] = dt == DT_U32 ? (int64_t)u : (int64_t)(int32_t)u;
    }
    return mk(s, n);
}

static int mk_op(lnp_spv* s, int op, int dt, int na, int x, int y, int z) {
    lnp_node n;
    memset(&n, 0, sizeof n);
    n.op = (uint8_t)op;
    n.dt = (uint8_t)dt;
    n.na = (uint8_t)na;
    n.a[0] = x; n.a[1] = y; n.a[2] = z;
    return mk(s, n);
}

static int un(lnp_spv* s, int op, int x, int dt) {
    if (s->node[x].dt != dt || !is_float(dt)) return -2;
    if (is_const(s, x)) {
        double v = s->node[x].fv, r = op == OP_NEG ? -v : exp(v);
        if (!isinf(r) || isinf(v)) return mk_const(s, dt, r, 0, 0);   /* an overflowing exp is not folded */
    }
    if (op == OP_NEG && s->node[x].op == OP_NEG) return s->node[x].a[0];
    return mk_op(s, op, dt, 1, x, 0, 0);
}

/* -2: operands that are not of the result's type */
static int bin(lnp_spv* s, int op, int x, int y, int dt) {
    if (x < 0 || y < 0) return x < y ? x : y;
    if (s->node[x].dt != dt || s->node[y].dt != dt || is_float(dt) == (op == OP_IADD || op == OP_ISUB || op == OP_IMUL)) return -2;
    int cx = is_const(s, x), cy = is_const(s, y);
    if (cx && cy) {
        if (op == OP_IADD || op == OP_ISUB || op == OP_IMUL) {
            int64_t a = s->node[x].iv[0], b = s->node[y].iv[0];
            uint64_t r = op == OP_IADD ? (uint64_t)a + (uint64_t)b : op == OP_ISUB ? (uint64_t)a - (uint64_t)b : (uint64_t)a * (uint64_t)b;
            if (!is_float(s->node[x].dt) && !is_float(s->node[y].dt)) return mk_const(s, dt, 0, (int64_t)r, 1);
        } else {
            double a = cval(s, x), b = cval(s, y), r = 0;
            if (op == OP_ADD) r = a + b;
            else if (op == OP_SUB) r = a - b;
            else if (op == OP_MUL) r = a * b;
            else if (op == OP_DIV) r = b != 0.0 ? a / b : INFINITY;   /* the reference folds x / 0 to +inf */
            else if (op == OP_STEP) r = b < a ? 0.0 : 1.0;
            else goto nofold;
            int k = mk_const(s, dt, r, 0, 0);
            if (k != -2) return k;
        }
    }
nofold:;
    double vx = cx ? cval(s, x) : NAN, vy = cy ? cval(s, y) : NAN;
    if (op == OP_ADD || op == OP_IADD) {
        if (cx && vx == 0) return y;
        if (cy && vy == 0) return x;
    } else if (op == OP_SUB || op == OP_ISUB) {
        if (cy && vy == 0) return x;
        if (cx && vx == 0 && op == OP_SUB) return un(s, OP_NEG, y, dt);
    } else if (op == OP_MUL || op == OP_IMUL) {
        if (cx && vx == 1) return y;
        if (cy && vy == 1) return x;
        if ((cx && vx == 0) || (cy && vy == 0)) return mk_const(s, dt, 0, 0, 1);
        if (cx && vx == -1 && op == OP_MUL) return un(s, OP_NEG, y, dt);
        if (cy && vy == -1 && op == OP_MUL) return un(s, OP_NEG, x, dt);
    } else if (op == OP_DIV) {
        if (cy && vy == 1) return x;
    }
    return mk_op(s, op, dt, 2, x, y, 0);
}

static int cvt(lnp_spv* s, int x, int dt, int kind) {
    if (!is_float(dt) || is_float(s->node[x].dt) != (kind == OP_CVT) || s->node[x].dt == DT_B) return -2;
    if (s->node[x].dt == dt && kind == OP_CVT) return x;
    if (is_const(s, x)) {
        const lnp_node* n = &s->node[x];
        return is_float(n->dt) ? mk_const(s, dt, n->fv, 0, 0) : mk_const(s, dt, 0, n->iv[0], 1);
    }
    return mk_op(s, kind, dt, 1, x, 0, 0);
}

/* ------------------------------------------------------------------------------------------------ polynomials */
static uint64_t mono_hash(const int32_t* p, int n) {
    uint64_t h = 1469598103934665603ULL;
    for (int k = 0; k < 2 * n; k++) h = mix64(h, (uint64_t)(uint32_t)p[k]);
    return h;
}

/* interns the monomial of n (leaf, power) pairs (sorted by leaf, no zero power); returns its id or -1 */
static int mono_id(lnp_spv* s, const int32_t* p, int n) {
    if (s->nmono * 2 >= s->mhcap) {
        int cap = s->mhcap ? s->mhcap * 2 : 4096;
        int32_t* h = (int32_t*)calloc((size_t)cap, sizeof *h);
        if (!h) return -1;
        for (int i = 0; i < s->nmono; i++) {
            size_t j = (size_t)mono_hash(s->pair + s->moff[i], s->mlen[i]) & (size_t)(cap - 1);
            while (h[j]) j = (j + 1) & (size_t)(cap - 1);
            h[j] = i + 1;
        }
        free(s->mhash);
        s->mhash = h;
        s->mhcap = cap;
    }
    size_t j = (size_t)mono_hash(p, n) & (size_t)(s->mhcap - 1);
    while (s->mhash[j]) {
        int m = s->mhash[j] - 1;
        if (s->mlen[m] == n && (!n || !memcmp(s->pair + s->moff[m], p, (size_t)n * 8))) return m;
        j = (j + 1) & (size_t)(s->mhcap - 1);
    }
    if (LNP_GROW(s->moff, s->cmono, s->nmono + 1) || LNP_GROW(s->mlen, s->cmlen, s->nmono + 1) ||
        LNP_GROW(s->pair, s->cpair, s->npair + 2 * n + 2)) return -1;
    if (n) memcpy(s->pair + s->npair, p, (size_t)n * 8);
    s->moff[s->nmono] = s->npair;
    s->mlen[s->nmono] = n;
    s->npair += 2 * n;
    s->mhash[j] = ++s->nmono;
    return s->nmono - 1;
}

/* the scratch accumulator: an ordered list of (monomial, coefficient) with a lookup table */
static int acc_reset(lnp_spv* s, int max) {
    int need = 16;
    while (need < 2 * max) need *= 2;
    if ((s->work += max) > MAX_WORK || LNP_GROW(s->acc, s->cacc, max)) return -1;
    if (s->atcap < need) {
        free(s->atab);
        s->atab = (int32_t*)malloc((size_t)need * sizeof *s->atab);
        if (!s->atab) { s->atcap = 0; return -1; }
        s->atcap = need;
    }
    memset(s->atab, 0, (size_t)need * sizeof *s->atab);
    s->atn = need;
    return 0;
}

static int acc_find(lnp_spv* s, int mono, size_t* slot) {
    size_t mask = (size_t)s->atn - 1, j = ((size_t)(uint32_t)mono * 2654435761u) & mask;
    while (s->atab[j]) {
        if (s->acc[s->atab[j] - 1].mono == mono) { *slot = j; return s->atab[j] - 1; }
        j = (j + 1) & mask;
    }
    *slot = j;
    return -1;
}

/* r[k] = r.get(k, 0.0) + v, keeping first-insertion order */
static void acc_add(lnp_spv* s, int* n, int mono, double v) {
    size_t slot;
    int k = acc_find(s, mono, &slot);
    if (k >= 0) { s->acc[k].c = s->acc[k].c + v; return; }
    s->acc[*n].mono = mono;
    s->acc[*n].c = 0.0 + v;
    s->atab[slot] = ++*n;
}

/* stores the accumulator (zero coefficients dropped) as node i's polynomial */
static int acc_store(lnp_spv* s, int i, int n) {
    if (LNP_GROW(s->term, s->cterm, s->nterm + n)) return -1;
    int off = s->nterm, m = 0;
    for (int k = 0; k < n; k++) if (s->acc[k].c != 0.0) s->term[off + m++] = s->acc[k];
    s->nterm += m;
    s->poly[i].off = off;
    s->poly[i].n = m;
    return 0;
}

static int leaf_poly(lnp_spv* s, int i) {
    int32_t p[2] = {i, 1};
    int m = mono_id(s, p, 1);
    if (m < 0 || acc_reset(s, 1)) return -1;
    s->acc[0].mono = m;
    s->acc[0].c = 1.0;
    return acc_store(s, i, 1);
}

#define MAX_POWER (1 << 20)   /* far above any shader's; sums and negations of powers stay in range */
/* the product of polynomials p and q into the accumulator; returns its size, -2 if over the reference's caps */
static int pmul(lnp_spv* s, const lnp_term* p, int np, const lnp_term* q, int nq) {
    if ((int64_t)np * nq > 4096) return -2;
    if (acc_reset(s, np * nq > 0 ? np * nq : 1)) return -1;
    int n = 0;
    int32_t buf[2 * 64];
    for (int a = 0; a < np; a++) {
        for (int b = 0; b < nq; b++) {
            const int32_t *x = s->pair + s->moff[p[a].mono], *y = s->pair + s->moff[q[b].mono];
            int nx = s->mlen[p[a].mono], ny = s->mlen[q[b].mono], i = 0, j = 0, k = 0;
            if (nx + ny > 64) return -2;
            while (i < nx || j < ny) {
                int32_t leaf, pw;
                if (j >= ny || (i < nx && x[2 * i] < y[2 * j])) { leaf = x[2 * i]; pw = x[2 * i + 1]; i++; }
                else if (i >= nx || y[2 * j] < x[2 * i]) { leaf = y[2 * j]; pw = y[2 * j + 1]; j++; }
                else { leaf = x[2 * i]; pw = x[2 * i + 1] + y[2 * j + 1]; i++; j++; }
                if (pw > MAX_POWER || pw < -MAX_POWER) return -2;
                if (pw) { buf[2 * k] = leaf; buf[2 * k + 1] = pw; k++; }
            }
            int m = mono_id(s, buf, k);
            if (m < 0) return -1;
            acc_add(s, &n, m, p[a].c * q[b].c);
        }
    }
    return n;   /* entries; zero ones are dropped when stored */
}

static int live_count(const lnp_spv* s, int n) {
    int live = 0;
    for (int k = 0; k < n; k++) live += s->acc[k].c != 0.0;
    return live;
}

/* node i's polynomial from its arguments' (all computed) */
static int poly_node(lnp_spv* s, int i) {
    const lnp_node* nd = &s->node[i];
    int op = nd->op, n;
    if (op == OP_CONST && nd->dt != DT_B) {
        double v = cval(s, i);
        if (acc_reset(s, 1)) return -1;
        n = 0;
        if (v != 0.0) {
            int m = mono_id(s, NULL, 0);
            if (m < 0) return -1;
            s->acc[0].mono = m;
            s->acc[0].c = v;
            n = 1;
        }
        return acc_store(s, i, n);
    }
    if (op == OP_CVT || op == OP_U2F) { s->poly[i] = s->poly[nd->a[0]]; return 0; }
    if (op == OP_ADD || op == OP_IADD || op == OP_SUB || op == OP_ISUB) {
        lnp_poly p = s->poly[nd->a[0]], q = s->poly[nd->a[1]];
        double sg = (op == OP_SUB || op == OP_ISUB) ? -1.0 : 1.0;
        if (acc_reset(s, p.n + q.n + 1)) return -1;
        n = 0;
        for (int k = 0; k < p.n; k++) acc_add(s, &n, s->term[p.off + k].mono, s->term[p.off + k].c);
        for (int k = 0; k < q.n; k++) acc_add(s, &n, s->term[q.off + k].mono, sg * s->term[q.off + k].c);
        return live_count(s, n) > 1024 ? leaf_poly(s, i) : acc_store(s, i, n);
    }
    if (op == OP_NEG) {
        lnp_poly p = s->poly[nd->a[0]];
        if (acc_reset(s, p.n + 1)) return -1;
        for (int k = 0; k < p.n; k++) { s->acc[k].mono = s->term[p.off + k].mono; s->acc[k].c = -s->term[p.off + k].c; }
        return acc_store(s, i, p.n);
    }
    if (op == OP_MUL || op == OP_IMUL || op == OP_DIV) {
        lnp_poly p = s->poly[nd->a[0]], q = s->poly[nd->a[1]];
        lnp_term inv;
        const lnp_term* qt = s->term + q.off;
        int nq = q.n;
        if (op == OP_DIV) {
            if (q.n != 1 || s->term[q.off].c == 0.0) return leaf_poly(s, i);
            int m = s->term[q.off].mono, len = s->mlen[m];
            int32_t buf[2 * 64];
            if (len > 64) return leaf_poly(s, i);
            for (int k = 0; k < len; k++) { buf[2 * k] = s->pair[s->moff[m] + 2 * k]; buf[2 * k + 1] = -s->pair[s->moff[m] + 2 * k + 1]; }
            inv.mono = mono_id(s, buf, len);
            if (inv.mono < 0) return -1;
            inv.c = 1.0 / s->term[q.off].c;
            qt = &inv;
            nq = 1;
        }
        /* p may live in the term pool that pmul's mono_id never moves; the accumulator is separate */
        n = pmul(s, s->term + p.off, p.n, qt, nq);
        if (n == -1) return -1;
        if (n == -2 || live_count(s, n) > 1024) return leaf_poly(s, i);
        return acc_store(s, i, n);
    }
    return leaf_poly(s, i);
}

int lnp_poly_of(lnp_spv* s, int node, lnp_err* e) {
    if (node < 0 || node >= s->nnode) return lnp_fail(e, LSFG_NPU_PARAMS_ESHADER, "polynomial of a missing node");
    if (s->poly[node].n >= 0) return 0;
    uint8_t* mark = (uint8_t*)calloc((size_t)node + 1, 1);
    if (!mark) return lnp_fail(e, LSFG_NPU_PARAMS_ENOMEM, "out of memory");
    lnp_cone(s, &node, 1, mark);
    for (int i = 0; i <= node; i++) {
        if (!mark[i] || s->poly[i].n >= 0) continue;
        if (poly_node(s, i)) { free(mark); return lnp_fail(e, LSFG_NPU_PARAMS_ENOMEM, "out of memory, or a shader too complex"); }
    }
    free(mark);
    return 0;
}

int lnp_cone(const lnp_spv* s, const int32_t* roots, int n, uint8_t* mark) {
    /* arguments are older than their node: one sweep from the newest root down marks the whole cone */
    int top = -1;
    for (int k = 0; k < n; k++) if (roots[k] >= 0 && roots[k] < s->nnode) { mark[roots[k]] = 1; if (roots[k] > top) top = roots[k]; }
    int count = 0;
    for (int i = top; i >= 0; i--) {
        if (!mark[i]) continue;
        count++;
        for (int k = 0; k < s->node[i].na; k++) mark[s->node[i].a[k]] = 1;
    }
    return count;
}

const char* lnp_str(const lnp_spv* s, int64_t id) { return id >= 0 && id < s->nstr ? s->str + id : ""; }

int lnp_image_index(const lnp_spv* s, int64_t var) {
    for (int k = 0; k < s->nimg; k++) if (s->img[k].var == var) return k;
    return -1;
}

int lnp_by_binding(const lnp_spv* s, int storage, int32_t* vars, int max) {
    int n = 0;
    for (int k = 0; k < s->nimg; k++) {
        if (s->img[k].storage != storage || n >= max) continue;
        int j = n++;
        while (j > 0 && s->img[lnp_image_index(s, vars[j - 1])].binding > s->img[k].binding) { vars[j] = vars[j - 1]; j--; }
        vars[j] = s->img[k].var;
    }
    return n;
}

static int intern(lnp_spv* s, const char* t) {
    for (int o = 0; o < s->nstr; o += (int)strlen(s->str + o) + 1) if (!strcmp(s->str + o, t)) return o;
    int len = (int)strlen(t) + 1;
    if (LNP_GROW(s->str, s->cstr, s->nstr + len)) return -1;
    memcpy(s->str + s->nstr, t, (size_t)len);
    s->nstr += len;
    return s->nstr - len;
}

void lnp_spv_free(lnp_spv* s) {
    free(s->node); free(s->hash); free(s->poly); free(s->term); free(s->pair); free(s->moff); free(s->mlen);
    free(s->mhash); free(s->acc); free(s->atab); free(s->str);
    memset(s, 0, sizeof *s);
}

/* ------------------------------------------------------------------------------------------------ the interpreter */
enum { V_NONE, V_NODE, V_COMP, V_VAR, V_CHAIN, V_IMG, V_SMP, V_SI };
typedef struct { uint8_t k; int32_t n, x, y; } sv;

enum { T_NONE, T_VOID, T_BOOL, T_INT, T_FLOAT, T_VEC, T_MAT, T_IMAGE, T_SAMPLER, T_SI, T_ARR, T_STRUCT, T_PTR, T_FUNC };
typedef struct { uint8_t k; int32_t a, b, c; } ty;   /* int: width, signed; float: width; vec/mat: elem, count;
                                                      image: sampled (1 or 2); arr: elem, length id; struct: first
                                                      member in ip, count; ptr: storage class, pointee */

typedef struct {
    lnp_spv* s;
    lnp_err* e;
    const uint32_t* w;
    int nw, bound;
    ty* t;
    sv* val;
    int32_t *cop, *cty, *coff, *ccnt;         /* constants: opcode, type, operand offset in w, count */
    int32_t *gvar_ty, *gvar_sc;               /* globals: pointer type (0: none), storage class */
    int32_t *binding, *builtin;
    int32_t* ip; int nip, cip;                /* int pool: struct members, chain indices, member names */
    sv* vp; int nvp, cvp;                     /* value pool: composite children */
    int32_t *reach, *merge;
    int32_t* edge; int nedge, cedge;          /* (from, to, cond) triples */
    const lnp_set* sets; int nsets;
    int glsl, ubo_var, ubo_ty;
    int32_t* mnames; int nmn, cmn;            /* (struct type, member, name string offset) */
} ctx;

#define FAIL(...) lnp_fail(c->e, LSFG_NPU_PARAMS_ESHADER, __VA_ARGS__)
#define NOMEM() lnp_fail(c->e, LSFG_NPU_PARAMS_ENOMEM, "out of memory, or a shader too complex")

static int sdt(ctx* c, int t, int depth) {
    if (t <= 0 || t >= c->bound || depth > MAX_DEPTH) return -1;
    const ty* y = &c->t[t];
    if (y->k == T_FLOAT) return y->a == 16 ? DT_F16 : y->a == 32 ? DT_F32 : -1;
    if (y->k == T_INT) return y->a != 32 ? -1 : y->b ? DT_I32 : DT_U32;
    if (y->k == T_BOOL) return DT_B;
    if (y->k == T_VEC || y->k == T_MAT || y->k == T_ARR) return sdt(c, y->a, depth + 1);
    return -1;
}

static int vp_alloc(ctx* c, int n) {
    if (LNP_GROW(c->vp, c->cvp, c->nvp + n)) return -1;
    c->nvp += n;
    return c->nvp - n;
}

static sv sv_node(int x) { sv v = {V_NODE, 0, x, 0}; return v; }

static int get(ctx* c, int id, sv* out, int depth);

static int zero_of(ctx* c, int t, sv* out, int depth) {
    if (t <= 0 || t >= c->bound || depth > MAX_DEPTH) return FAIL("constant of an unknown type");
    const ty* y = &c->t[t];
    if (y->k == T_FLOAT || y->k == T_INT || y->k == T_BOOL) {
        int dt = sdt(c, t, 0);
        int k = dt < 0 ? -1 : mk_const(c->s, dt, 0, 0, 1);
        if (k < 0) return dt < 0 ? FAIL("null of an unsupported scalar") : NOMEM();
        *out = sv_node(k);
        return 0;
    }
    if (y->k != T_VEC && y->k != T_MAT) return FAIL("null of an unsupported type");
    int n = y->b, at = vp_alloc(c, n);
    if (at < 0 || n > 16) return n > 16 ? FAIL("a vector too long") : NOMEM();
    for (int k = 0; k < n; k++) {
        sv v = {0};
        int r = zero_of(c, y->a, &v, depth + 1);
        if (r) return r;
        c->vp[at + k] = v;
    }
    out->k = V_COMP; out->n = n; out->x = at; out->y = 0;
    return 0;
}

static int make_const(ctx* c, int id, sv* out, int depth) {
    int op = c->cop[id], t = c->cty[id], dt;
    const uint32_t* a = c->w + c->coff[id];
    int n = c->ccnt[id];
    if ((op == 41 || op == 42) && sdt(c, t, 0) != DT_B) return FAIL("a boolean constant of another type");
    if (op == 41 || op == 42) { int k = mk_const(c->s, DT_B, 0, op == 41, 1); if (k < 0) return NOMEM(); *out = sv_node(k); return 0; }
    if (op == 46) return zero_of(c, t, out, depth);
    if (op == 44) {
        if (n > 16) return FAIL("a constant composite too long");
        int at = vp_alloc(c, n);
        if (at < 0) return NOMEM();
        for (int k = 0; k < n; k++) {
            sv v = {0};
            int r = get(c, (int)a[k], &v, depth + 1);
            if (r) return r;
            c->vp[at + k] = v;
        }
        out->k = V_COMP; out->n = n; out->x = at; out->y = 0;
        return 0;
    }
    if (t <= 0 || t >= c->bound || n < 1 || (dt = sdt(c, t, 0)) < 0 || (c->t[t].k != T_FLOAT && c->t[t].k != T_INT))
        return FAIL("constant %%%d of an unsupported type", id);
    int k = c->t[t].k == T_FLOAT ? mk_const(c->s, dt, dt == DT_F16 ? half_bits(a[0]) : (double)f32_bits(a[0]), 0, 0)
                                 : mk_const(c->s, dt, 0, (int64_t)a[0], 1);
    if (k < 0) return NOMEM();
    *out = sv_node(k);
    return 0;
}

static int get(ctx* c, int id, sv* out, int depth) {
    if (id <= 0 || id >= c->bound) return FAIL("use of id %d outside the module's bound", id);
    if (depth > MAX_DEPTH) return FAIL("constants nested too deeply");
    if (c->val[id].k != V_NONE) { *out = c->val[id]; return 0; }
    if (c->cop[id]) {
        sv v = {0};
        int r = make_const(c, id, &v, depth);
        if (r) return r;
        c->val[id] = v;
        *out = v;
        return 0;
    }
    if (c->gvar_ty[id]) { out->k = V_VAR; out->n = 0; out->x = id; out->y = 0; return 0; }
    return FAIL("use of unknown id %%%d", id);
}

static int get_node(ctx* c, int id, int* node) {
    sv v = {0};
    *node = 0;
    int r = get(c, id, &v, 0);
    if (r) return r;
    if (v.k != V_NODE) return FAIL("%%%d is not a scalar", id);
    *node = v.x;
    return 0;
}

static int set_val(ctx* c, int id, sv v) {
    if (id <= 0 || id >= c->bound || c->cop[id] || c->gvar_ty[id]) return FAIL("result id %d out of place", id);
    c->val[id] = v;
    return 0;
}

static int bad(ctx* c, int node) { return node == -2 ? FAIL("an operand of the wrong type or range") : NOMEM(); }

static int set_nodes(ctx* c, int id, const int* nodes, int n, int vec) {
    if (!vec) { if (nodes[0] < 0) return bad(c, nodes[0]); return set_val(c, id, sv_node(nodes[0])); }
    int at = vp_alloc(c, n);
    if (at < 0) return NOMEM();
    for (int k = 0; k < n; k++) { if (nodes[k] < 0) return bad(c, nodes[k]); c->vp[at + k] = sv_node(nodes[k]); }
    sv v = {V_COMP, n, at, 0};
    return set_val(c, id, v);
}

/* the scalar components of a value: 1 for a scalar node, n for a vector of nodes; -1 otherwise */
static int comps(ctx* c, sv v, int* out, int max) {
    if (v.k == V_NODE) { out[0] = v.x; return 1; }
    if (v.k != V_COMP || v.n > max) return -1;
    for (int k = 0; k < v.n; k++) {
        if (c->vp[v.x + k].k != V_NODE) return -1;
        out[k] = c->vp[v.x + k].x;
    }
    return v.n;
}

/* componentwise binary op with scalar broadcast (the reference's ew) */
static int ew2(ctx* c, int id, int op, int a, int b, int dt) {
    sv va = {0}, vb = {0};
    int r = get(c, a, &va, 0);
    if (r || (r = get(c, b, &vb, 0))) return r;
    int x[16], y[16], out[16];
    int nx = comps(c, va, x, 16), ny = comps(c, vb, y, 16);
    if (nx < 0 || ny < 0) return FAIL("an operand that is not a scalar or a vector");
    int vec = va.k == V_COMP || vb.k == V_COMP;
    int n = va.k == V_COMP ? nx : ny;
    if ((va.k == V_COMP && vb.k == V_COMP && nx != ny)) return FAIL("vectors of different lengths");
    for (int k = 0; k < n; k++) out[k] = bin(c->s, op, x[va.k == V_COMP ? k : 0], y[vb.k == V_COMP ? k : 0], dt);
    return set_nodes(c, id, out, n, vec);
}

static int ufield(ctx* c, const char* name, int dt) {
    for (int k = 0; k < c->nsets; k++) if (!strcmp(c->sets[k].name, name)) return mk_const(c->s, dt, c->sets[k].v, 0, 0);
    int o = intern(c->s, name);
    if (o < 0) return -1;
    lnp_node n;
    memset(&n, 0, sizeof n);
    n.op = OP_UFIELD; n.dt = (uint8_t)dt; n.iv[0] = o;
    return mk(c->s, n);
}

static const char* member_name(ctx* c, int st, int m) {
    for (int k = 0; k < c->nmn; k++) if (c->mnames[3 * k] == st && c->mnames[3 * k + 1] == m) return (const char*)(c->w + c->mnames[3 * k + 2]);
    return NULL;
}

static int load(ctx* c, int id, sv p) {
    if (p.k == V_VAR) {
        int vid = p.x, pt = c->gvar_ty[vid], inner = c->t[pt].k == T_PTR ? c->t[pt].b : 0;
        if (c->builtin[vid] >= 0) {
            int kind = c->builtin[vid] == 26 ? OP_WG : c->builtin[vid] == 27 ? OP_LID : c->builtin[vid] == 28 ? OP_GID : -1;
            if (kind < 0) return FAIL("builtin %d", c->builtin[vid]);
            int nodes[3];
            for (int ax = 0; ax < 3; ax++) {
                lnp_node n;
                memset(&n, 0, sizeof n);
                n.op = (uint8_t)kind; n.dt = DT_U32; n.iv[0] = ax;
                nodes[ax] = mk(c->s, n);
            }
            return set_nodes(c, id, nodes, 3, 1);
        }
        if (inner > 0 && inner < c->bound && c->t[inner].k == T_IMAGE) { sv v = {V_IMG, 0, vid, 0}; return set_val(c, id, v); }
        if (inner > 0 && inner < c->bound && c->t[inner].k == T_SAMPLER) { sv v = {V_SMP, 0, vid, 0}; return set_val(c, id, v); }
        return FAIL("load of a whole variable");
    }
    if (p.k != V_CHAIN || p.n < 1) return FAIL("load through an unsupported pointer");
    int vid = p.x;
    const int32_t* idx = c->ip + p.y;
    if (!is_const(c->s, idx[0])) return FAIL("a pointer with a variable index");
    if (c->builtin[vid] >= 0) return FAIL("an indexed builtin");
    if (vid != c->ubo_var) return FAIL("load from memory other than the uniform block");
    int64_t f = c->s->node[idx[0]].iv[0];
    const ty* st = &c->t[c->ubo_ty];
    if (f < 0 || f >= st->b) return FAIL("uniform field %lld out of range", (long long)f);
    int ft = c->ip[st->a + f], dt = sdt(c, ft, 0);
    const char* nm = member_name(c, c->ubo_ty, (int)f);
    char name[80];
    if (nm) snprintf(name, sizeof name, "%.60s", nm); else snprintf(name, sizeof name, "field%lld", (long long)f);
    if (dt < 0) return FAIL("uniform field of an unsupported type");
    if (c->t[ft].k == T_VEC) {
        int nodes[16], n = c->t[ft].b;
        if (n > 16) return FAIL("a vector too long");
        for (int k = 0; k < n; k++) {
            char nk[96];
            snprintf(nk, sizeof nk, "%s[%d]", name, k);
            nodes[k] = ufield(c, nk, dt);
        }
        if (p.n > 1) {
            if (!is_const(c->s, idx[1])) return FAIL("a pointer with a variable index");
            int64_t k = c->s->node[idx[1]].iv[0];
            if (k < 0 || k >= n) return FAIL("component out of range");
            return set_nodes(c, id, &nodes[k], 1, 0);
        }
        return set_nodes(c, id, nodes, n, 1);
    }
    int k = ufield(c, name, dt);
    return set_nodes(c, id, &k, 1, 0);
}

static int add_edge(ctx* c, int from, int to, int cond) {
    if (cond < 0) return NOMEM();
    if (to <= 0 || to >= c->bound) return FAIL("branch to id %d outside the bound", to);
    if (LNP_GROW(c->edge, c->cedge, 3 * c->nedge + 3)) return NOMEM();
    c->edge[3 * c->nedge] = from; c->edge[3 * c->nedge + 1] = to; c->edge[3 * c->nedge + 2] = cond;
    c->nedge++;
    return 0;
}

static int find_edge(ctx* c, int from, int to) {
    int cond = -1;
    for (int k = 0; k < c->nedge; k++) if (c->edge[3 * k] == from && c->edge[3 * k + 1] == to) cond = c->edge[3 * k + 2];
    return cond;   /* the last assignment wins, as a dict update */
}

static int bool_const(ctx* c, int v) { return mk_const(c->s, DT_B, 0, v, 1); }

/* land / lor of constants only (a branch on anything else is refused) */
static int land2(ctx* c, int x, int y) {
    int xs[2] = {x, y};
    for (int k = 0; k < 2; k++) {
        if (!is_const(c->s, xs[k])) return -3;
        if (!c->s->node[xs[k]].iv[0]) return bool_const(c, 0);
    }
    return bool_const(c, 1);
}

static int interpret(ctx* c, const uint32_t* body, int nbody, int stop_after) {
    lnp_spv* s = c->s;
    int cur = -1, T = bool_const(c, 1);
    if (T < 0) return NOMEM();
    for (int pc = 0; pc < nbody;) {
        uint32_t w0 = body[pc];
        int op = (int)(w0 & 0xFFFF), n = (int)(w0 >> 16);
        if (n == 0 || pc + n > nbody) return FAIL("malformed instruction stream");
        const uint32_t* a = body + pc + 1;
        int na = n - 1, r = 0;
        pc += n;
#define NEED(k) do { if (na < (k)) return FAIL("instruction %d too short", op); } while (0)
        if (op == 56 || op == 253) continue;                               /* FunctionEnd, Return */
        if (op == 248) {                                                   /* Label */
            NEED(1);
            int lab = (int)a[0];
            if (lab <= 0 || lab >= c->bound) return FAIL("label out of bound");
            if (cur < 0) c->reach[lab] = T;
            else if (c->merge[lab] > 0) c->reach[lab] = c->reach[c->merge[lab]];
            else {
                int any = 0, rr = -1;
                for (int k = 0; k < c->nedge; k++) {
                    if (c->edge[3 * k + 1] != lab) continue;
                    int cnd = c->edge[3 * k + 2];
                    if (!is_const(s, cnd)) return FAIL("a branch that does not fold");
                    if (s->node[cnd].iv[0]) { any = 1; break; }
                }
                rr = bool_const(c, any);
                if (rr < 0) return NOMEM();
                c->reach[lab] = rr;
            }
            cur = lab;
            continue;
        }
        if (cur < 0) return FAIL("an instruction before the first label");
        if (op == 247) { NEED(1); if ((int)a[0] <= 0 || (int)a[0] >= c->bound) return FAIL("merge out of bound"); c->merge[a[0]] = cur; continue; }
        if (op == 249) { NEED(1); if ((r = add_edge(c, cur, (int)a[0], c->reach[cur]))) return r; continue; }
        if (op == 250) {                                                   /* BranchConditional */
            NEED(3);
            int cnd;
            if ((r = get_node(c, (int)a[0], &cnd))) return r;
            if (a[1] == a[2]) { if ((r = add_edge(c, cur, (int)a[1], c->reach[cur]))) return r; continue; }
            if (!is_const(s, cnd)) return FAIL("a branch on a value that does not fold");
            int t1 = land2(c, c->reach[cur], cnd);
            if ((r = add_edge(c, cur, (int)a[1], t1))) return r;
            int nc = bool_const(c, !s->node[cnd].iv[0]);
            if (nc < 0) return NOMEM();
            if ((r = add_edge(c, cur, (int)a[2], land2(c, c->reach[cur], nc)))) return r;
            continue;
        }
        if (op == 245) {                                                   /* Phi */
            NEED(4);
            if (na % 2) return FAIL("malformed phi");
            sv pv[16];
            int np = (na - 2) / 2;
            if (np > 16) return FAIL("a phi with too many parents");
            for (int k = 0; k < np; k++) if ((r = get(c, (int)a[2 + 2 * k], &pv[k], 0))) return r;
            sv out = pv[np - 1];
            for (int k = np - 2; k >= 0; k--) {
                int cnd = find_edge(c, (int)a[3 + 2 * k], cur);
                if (cnd < 0) return FAIL("a phi parent without an edge");
                if (!is_const(s, cnd)) return FAIL("a phi that does not fold");
                if (s->node[cnd].iv[0]) out = pv[k];
            }
            if ((r = set_val(c, (int)a[1], out))) return r;
            continue;
        }
        NEED(1);
        int rt = (int)a[0], dt = -1, vecn = 0;
        if (rt > 0 && rt < c->bound) {
            const ty* y = &c->t[rt];
            if (y->k == T_FLOAT || y->k == T_INT || y->k == T_BOOL || y->k == T_VEC || y->k == T_MAT) dt = sdt(c, rt, 0);
            if (y->k == T_VEC) vecn = y->b;
        }
        if (dt < 0 && (op == 12 || op == 112 || op == 115 || (op >= 127 && op <= 148))) return FAIL("an unsupported result type");
        sv x = {0}, y = {0};
        int nodes[16], xs[16], ys[16];
        switch (op) {
        case 61: {                                                         /* Load */
            NEED(3);
            if ((r = get(c, (int)a[2], &x, 0))) return r;
            if ((r = load(c, (int)a[1], x))) return r;
            break;
        }
        case 65: case 66: {                                                /* AccessChain */
            NEED(3);
            if ((r = get(c, (int)a[2], &x, 0))) return r;
            if (x.k != V_VAR && x.k != V_CHAIN) return FAIL("access chain on a non-pointer");
            int base = x.k == V_CHAIN ? x.n : 0, ni = na - 3;
            if (base + ni > 4 || ni < 0) return FAIL("an access chain too long");
            if (LNP_GROW(c->ip, c->cip, c->nip + base + ni)) return NOMEM();
            int at = c->nip;
            for (int k = 0; k < base; k++) c->ip[at + k] = c->ip[x.y + k];
            for (int k = 0; k < ni; k++) { int nd; if ((r = get_node(c, (int)a[3 + k], &nd))) return r; c->ip[at + base + k] = nd; }
            c->nip += base + ni;
            sv v = {V_CHAIN, base + ni, x.x, at};
            if ((r = set_val(c, (int)a[1], v))) return r;
            break;
        }
        case 86: {                                                         /* SampledImage */
            NEED(4);
            if ((r = get(c, (int)a[2], &x, 0)) || (r = get(c, (int)a[3], &y, 0))) return r;
            if (x.k != V_IMG || y.k != V_SMP) return FAIL("sampled image of a non-image");
            sv v = {V_SI, 0, x.x, y.x};
            if ((r = set_val(c, (int)a[1], v))) return r;
            break;
        }
        case 103: case 104: {                                              /* ImageQuerySize(Lod) */
            NEED(3);
            if ((r = get(c, (int)a[2], &x, 0))) return r;
            if (x.k != V_IMG) return FAIL("size query of a non-image");
            if (op == 103) {                                               /* level 0 only: the node has no level */
                int lod;
                NEED(4);
                if ((r = get_node(c, (int)a[3], &lod))) return r;
                if (s->node[lod].op != OP_CONST || cval(s, lod) != 0.0) return FAIL("the size of another mip level");
            }
            int cnt = vecn ? vecn : 1;
            if (cnt > 4) return FAIL("a size query too wide");
            for (int ax = 0; ax < cnt; ax++) {
                lnp_node nd;
                memset(&nd, 0, sizeof nd);
                nd.op = OP_SIZE; nd.dt = DT_U32; nd.iv[0] = x.x; nd.iv[1] = ax;
                nodes[ax] = mk(s, nd);
            }
            if ((r = set_nodes(c, (int)a[1], nodes, cnt, vecn > 0))) return r;
            break;
        }
        case 87: case 88: {                                                /* ImageSample(Explicit|Implicit)Lod */
            NEED(4);
            if ((r = get(c, (int)a[2], &x, 0)) || (r = get(c, (int)a[3], &y, 0))) return r;
            if (x.k != V_SI || comps(c, y, ys, 16) < 2) return FAIL("an unsupported sample");
            uint32_t mask = na > 4 ? a[4] : 0;
            int k = 5, off[2] = {0, 0};
            if (mask & 1) k++;
            if (mask & 2) {
                int lod;
                if (k >= na) return FAIL("sample operand missing");
                if ((r = get_node(c, (int)a[k], &lod))) return r;
                if (!is_const(s, lod) || cval(s, lod) != 0) return FAIL("a sample at a non-zero level of detail");
                k++;
            }
            if (mask & 8) {
                sv o = {0};
                int on[2];
                if (k >= na) return FAIL("sample operand missing");
                if ((r = get(c, (int)a[k], &o, 0))) return r;
                if (comps(c, o, on, 2) != 2 || !is_const(s, on[0]) || !is_const(s, on[1])) return FAIL("a sample offset that is not two constants");
                off[0] = (int)s->node[on[0]].iv[0]; off[1] = (int)s->node[on[1]].iv[0];
                k++;
            }
            if (mask & ~0xBu) return FAIL("image operands %#x", mask);
            for (int ch = 0; ch < 4; ch++) {
                lnp_node nd;
                memset(&nd, 0, sizeof nd);
                nd.op = OP_SAMPLE; nd.dt = DT_F32; nd.na = 2; nd.a[0] = ys[0]; nd.a[1] = ys[1];
                nd.iv[0] = x.x; nd.iv[1] = x.y; nd.iv[2] = ch; nd.iv[3] = off[0]; nd.iv[4] = off[1];
                nodes[ch] = mk(s, nd);
            }
            if ((r = set_nodes(c, (int)a[1], nodes, 4, 1))) return r;
            break;
        }
        case 99: {                                                         /* ImageWrite */
            NEED(3);
            sv im = {0}, co = {0}, v = {0};
            if ((r = get(c, (int)a[0], &im, 0)) || (r = get(c, (int)a[1], &co, 0)) || (r = get(c, (int)a[2], &v, 0))) return r;
            int cn = comps(c, co, xs, 16), vn = comps(c, v, ys, 4);
            if (im.k != V_IMG || cn < 2 || vn < 1) return FAIL("an unsupported image store");
            if (s->nstore >= 8) return FAIL("too many image stores");
            if (!is_const(s, c->reach[cur]) || !s->node[c->reach[cur]].iv[0]) return FAIL("a conditional image store");
            lnp_store* st = &s->store[s->nstore++];
            st->image = im.x; st->x = xs[0]; st->y = xs[1]; st->guard = c->reach[cur]; st->nval = vn;
            for (int k = 0; k < vn; k++) st->val[k] = ys[k];
            if (stop_after && s->nstore >= stop_after) return 0;
            break;
        }
        case 81: {                                                         /* CompositeExtract */
            NEED(3);
            if ((r = get(c, (int)a[2], &x, 0))) return r;
            for (int k = 3; k < na; k++) {
                if (x.k != V_COMP || a[k] >= (uint32_t)x.n) return FAIL("extract out of range");
                x = c->vp[x.x + (int)a[k]];
            }
            if ((r = set_val(c, (int)a[1], x))) return r;
            break;
        }
        case 82: {                                                         /* CompositeInsert (one level) */
            NEED(5);
            if (na != 5) return FAIL("a nested composite insert");
            if ((r = get(c, (int)a[2], &x, 0)) || (r = get(c, (int)a[3], &y, 0))) return r;
            if (y.k != V_COMP || a[4] >= (uint32_t)y.n) return FAIL("insert out of range");
            int at = vp_alloc(c, y.n);
            if (at < 0) return NOMEM();
            for (int k = 0; k < y.n; k++) c->vp[at + k] = k == (int)a[4] ? x : c->vp[y.x + k];
            sv v = {V_COMP, y.n, at, 0};
            if ((r = set_val(c, (int)a[1], v))) return r;
            break;
        }
        case 80: {                                                         /* CompositeConstruct */
            NEED(2);
            sv parts[16];
            int np = na - 2, total = 0;
            if (np > 16) return FAIL("a composite too long");
            for (int k = 0; k < np; k++) {
                if ((r = get(c, (int)a[2 + k], &parts[k], 0))) return r;
                total += vecn && parts[k].k == V_COMP ? parts[k].n : 1;
            }
            if (total > 16) return FAIL("a composite too long");
            int at = vp_alloc(c, total), o = 0;
            if (at < 0) return NOMEM();
            for (int k = 0; k < np; k++) {
                if (vecn && parts[k].k == V_COMP) for (int j = 0; j < parts[k].n; j++) c->vp[at + o++] = c->vp[parts[k].x + j];
                else c->vp[at + o++] = parts[k];
            }
            sv v = {V_COMP, total, at, 0};
            if ((r = set_val(c, (int)a[1], v))) return r;
            break;
        }
        case 79: {                                                         /* VectorShuffle */
            NEED(4);
            if ((r = get(c, (int)a[2], &x, 0)) || (r = get(c, (int)a[3], &y, 0))) return r;
            int nx = comps(c, x, xs, 16), ny = comps(c, y, ys, 16), cnt = na - 4;
            if (nx < 0 || ny < 0 || cnt > 16 || cnt < 1) return FAIL("an unsupported shuffle");
            for (int k = 0; k < cnt; k++) {
                uint32_t j = a[4 + k];
                if (j == 0xFFFFFFFFu) { nodes[k] = mk_op(s, OP_UNDEF, dt < 0 ? DT_F32 : dt, 0, 0, 0, 0); continue; }
                if (j >= (uint32_t)(nx + ny)) return FAIL("shuffle out of range");
                nodes[k] = (int)j < nx ? xs[j] : ys[j - (uint32_t)nx];
            }
            if ((r = set_nodes(c, (int)a[1], nodes, cnt, 1))) return r;
            break;
        }
        case 83:                                                           /* CopyObject */
            NEED(3);
            if ((r = get(c, (int)a[2], &x, 0)) || (r = set_val(c, (int)a[1], x))) return r;
            break;
        case 115: case 112: {                                              /* FConvert, ConvertUToF */
            NEED(3);
            if ((r = get(c, (int)a[2], &x, 0))) return r;
            int cnt = comps(c, x, xs, 16);
            if (cnt < 0 || dt < 0) return FAIL("an unsupported conversion");
            for (int k = 0; k < cnt; k++) nodes[k] = cvt(s, xs[k], dt, op == 115 ? OP_CVT : OP_U2F);
            if ((r = set_nodes(c, (int)a[1], nodes, cnt, x.k == V_COMP))) return r;
            break;
        }
        case 129: case 131: case 133: case 136: case 128: case 130: case 132: {
            NEED(4);
            int o = op == 129 ? OP_ADD : op == 131 ? OP_SUB : op == 133 ? OP_MUL : op == 136 ? OP_DIV : op == 128 ? OP_IADD : op == 130 ? OP_ISUB : OP_IMUL;
            if ((r = ew2(c, (int)a[1], o, (int)a[2], (int)a[3], dt))) return r;
            break;
        }
        case 127: {                                                        /* FNegate */
            NEED(3);
            if ((r = get(c, (int)a[2], &x, 0))) return r;
            int cnt = comps(c, x, xs, 16);
            if (cnt < 0) return FAIL("an unsupported negation");
            for (int k = 0; k < cnt; k++) nodes[k] = un(s, OP_NEG, xs[k], dt);
            if ((r = set_nodes(c, (int)a[1], nodes, cnt, x.k == V_COMP))) return r;
            break;
        }
        case 142: {                                                        /* VectorTimesScalar */
            NEED(4);
            int sc;   /* the scalar first: the reference evaluates it before the vector */
            if ((r = get_node(c, (int)a[3], &sc)) || (r = get(c, (int)a[2], &x, 0))) return r;
            int cnt = comps(c, x, xs, 16);
            if (cnt < 0 || x.k != V_COMP) return FAIL("an unsupported vector times scalar");
            for (int k = 0; k < cnt; k++) nodes[k] = bin(s, OP_MUL, xs[k], sc, dt);
            if ((r = set_nodes(c, (int)a[1], nodes, cnt, 1))) return r;
            break;
        }
        case 145: {                                                        /* MatrixTimesVector */
            NEED(4);
            if ((r = get(c, (int)a[2], &x, 0)) || (r = get(c, (int)a[3], &y, 0))) return r;
            int nv = comps(c, y, ys, 16);
            if (x.k != V_COMP || nv != x.n || nv < 1) return FAIL("an unsupported matrix product");
            int rows = -1, col[16][16];
            for (int k = 0; k < x.n; k++) {
                int m = comps(c, c->vp[x.x + k], col[k], 16);
                if (m < 1 || (rows >= 0 && m != rows) || c->vp[x.x + k].k != V_COMP) return FAIL("an unsupported matrix");
                rows = m;
            }
            for (int rr = 0; rr < rows; rr++) {
                int acc = -1;
                for (int k = 0; k < x.n; k++) {
                    int t = bin(s, OP_MUL, col[k][rr], ys[k], dt);
                    if (t < 0) return bad(c, t);
                    acc = acc < 0 ? t : bin(s, OP_ADD, acc, t, dt);
                    if (acc < 0) return bad(c, acc);
                }
                nodes[rr] = acc;
            }
            if ((r = set_nodes(c, (int)a[1], nodes, rows, 1))) return r;
            break;
        }
        case 148: {                                                        /* Dot */
            NEED(4);
            if ((r = get(c, (int)a[2], &x, 0)) || (r = get(c, (int)a[3], &y, 0))) return r;
            int nx = comps(c, x, xs, 16), ny = comps(c, y, ys, 16), acc = -1;
            if (nx < 1 || nx != ny) return FAIL("an unsupported dot product");
            for (int k = 0; k < nx; k++) {
                int t = bin(s, OP_MUL, xs[k], ys[k], dt);
                if (t < 0) return bad(c, t);
                acc = acc < 0 ? t : bin(s, OP_ADD, acc, t, dt);
                if (acc < 0) return bad(c, acc);
            }
            if ((r = set_nodes(c, (int)a[1], &acc, 1, 0))) return r;
            break;
        }
        case 170: case 171: {                                              /* IEqual, INotEqual */
            NEED(4);
            if ((r = get(c, (int)a[2], &x, 0)) || (r = get(c, (int)a[3], &y, 0))) return r;
            int nx = comps(c, x, xs, 16), ny = comps(c, y, ys, 16);
            if (nx != 1 || ny != 1) return FAIL("a vector comparison");
            int k;
            if (is_const(s, xs[0]) && is_const(s, ys[0])) k = bool_const(c, (cval(s, xs[0]) == cval(s, ys[0])) == (op == 170));
            else k = mk_op(s, op == 170 ? OP_EQ : OP_NE, DT_B, 2, xs[0], ys[0], 0);
            if ((r = set_nodes(c, (int)a[1], &k, 1, 0))) return r;
            break;
        }
        case 168: {                                                        /* LogicalNot */
            NEED(3);
            int v;
            if ((r = get_node(c, (int)a[2], &v))) return r;
            if (!is_const(s, v)) return FAIL("a logical not that does not fold");
            int k = bool_const(c, !s->node[v].iv[0]);
            if ((r = set_nodes(c, (int)a[1], &k, 1, 0))) return r;
            break;
        }
        case 12: {                                                         /* ExtInst GLSL.std.450 */
            NEED(4);
            if ((int)a[2] != c->glsl || c->glsl <= 0) return FAIL("an extended instruction set other than GLSL.std.450");
            int fn = (int)a[3];
            if (fn == 43 || fn == 81) {                                    /* FClamp, NClamp */
                NEED(7);
                sv v3[3];
                int cn[3], cc[3][16];
                for (int k = 0; k < 3; k++) {
                    if ((r = get(c, (int)a[4 + k], &v3[k], 0))) return r;
                    if ((cn[k] = comps(c, v3[k], cc[k], 16)) < 1) return FAIL("an unsupported clamp");
                }
                int vk = v3[0].k == V_COMP ? 0 : v3[1].k == V_COMP ? 1 : v3[2].k == V_COMP ? 2 : -1, cnt = vk < 0 ? 1 : cn[vk];
                for (int k = 0; k < 3; k++) if (v3[k].k == V_COMP && cn[k] != cnt) return FAIL("vectors of different lengths");
                for (int j = 0; j < cnt; j++) {
                    int p0 = cc[0][v3[0].k == V_COMP ? j : 0], p1 = cc[1][v3[1].k == V_COMP ? j : 0], p2 = cc[2][v3[2].k == V_COMP ? j : 0];
                    if (s->node[p0].dt != dt || s->node[p1].dt != dt || s->node[p2].dt != dt) return bad(c, -2);
                    if (is_const(s, p0) && is_const(s, p1) && is_const(s, p2)) {
                        double v = cval(s, p0), lo = cval(s, p1), hi = cval(s, p2);
                        double m = lo > v ? lo : v;                         /* max(v, lo), min(., hi) as Python's */
                        nodes[j] = mk_const(s, dt, hi < m ? hi : m, 0, 0);
                    } else nodes[j] = mk_op(s, OP_CLAMP, dt, 3, p0, p1, p2);
                }
                if ((r = set_nodes(c, (int)a[1], nodes, cnt, vk >= 0))) return r;
            } else if (fn == 27) {                                         /* Exp */
                NEED(5);
                if ((r = get(c, (int)a[4], &x, 0))) return r;
                int cnt = comps(c, x, xs, 16);
                if (cnt < 1) return FAIL("an unsupported exp");
                for (int k = 0; k < cnt; k++) nodes[k] = un(s, OP_EXP, xs[k], dt);
                if ((r = set_nodes(c, (int)a[1], nodes, cnt, x.k == V_COMP))) return r;
            } else if (fn == 48) {                                         /* Step */
                NEED(6);
                if ((r = ew2(c, (int)a[1], OP_STEP, (int)a[4], (int)a[5], dt))) return r;
            } else return FAIL("GLSL.std.450 instruction %d", fn);
            break;
        }
        default:
            return FAIL("opcode %d", op);
        }
    }
    return 0;
}

static int read_string(const uint32_t* a, int na, int first, const char** out) {
    const char* p = (const char*)(a + first);
    size_t max = (size_t)(na - first) * 4;
    if (na <= first || !memchr(p, 0, max)) return -1;
    *out = p;
    return 0;
}

int lnp_spv_analyse(const uint8_t* bytes, size_t nbytes, const lnp_set* sets, int nsets, int stop_after_store,
                    lnp_spv* s, lnp_err* e) {
    memset(s, 0, sizeof *s);
    ctx cc;
    ctx* c = &cc;
    memset(c, 0, sizeof *c);
    c->s = s; c->e = e; c->sets = sets; c->nsets = nsets;
    if (nbytes % 4 || nbytes < 20 || nbytes > MAX_BYTES) return FAIL("not SPIR-V, or over %d bytes", MAX_BYTES);
    uint32_t* w = (uint32_t*)malloc(nbytes);
    if (!w) return NOMEM();
    memcpy(w, bytes, nbytes);           /* aligned copy; SPIR-V is little endian like both targets */
    c->w = w;
    c->nw = (int)(nbytes / 4);
    int rc = 0, fn_start = -1;
    if (w[0] != 0x07230203u || w[3] == 0 || w[3] > MAX_BOUND) { rc = FAIL("not SPIR-V (or an id bound over %d)", MAX_BOUND); goto done; }
    c->bound = (int)w[3];
    size_t B = (size_t)c->bound;
    c->t = (ty*)calloc(B, sizeof *c->t);
    c->val = (sv*)calloc(B, sizeof *c->val);
    c->cop = (int32_t*)calloc(B, 4); c->cty = (int32_t*)calloc(B, 4); c->coff = (int32_t*)calloc(B, 4); c->ccnt = (int32_t*)calloc(B, 4);
    c->gvar_ty = (int32_t*)calloc(B, 4); c->gvar_sc = (int32_t*)calloc(B, 4);
    c->binding = (int32_t*)malloc(B * 4); c->builtin = (int32_t*)malloc(B * 4);
    c->reach = (int32_t*)calloc(B, 4); c->merge = (int32_t*)calloc(B, 4);
    if (!c->t || !c->val || !c->cop || !c->cty || !c->coff || !c->ccnt || !c->gvar_ty || !c->gvar_sc || !c->binding ||
        !c->builtin || !c->reach || !c->merge) { rc = NOMEM(); goto done; }
    for (size_t k = 0; k < B; k++) c->binding[k] = c->builtin[k] = -1;
    /* the module's declarations, then the one function */
    for (int i = 5; i < c->nw;) {
        int op = (int)(w[i] & 0xFFFF), n = (int)(w[i] >> 16);
        if (n == 0 || i + n > c->nw) { rc = FAIL("malformed instruction stream"); goto done; }
        const uint32_t* a = w + i + 1;
        int na = n - 1;
        if (op == 54) { fn_start = i + n; break; }                         /* Function */
        int id = op == 43 || op == 41 || op == 42 || op == 44 || op == 46 || op == 59 ? (na >= 2 ? (int)a[1] : -1)
               : (op >= 19 && op <= 33) || op == 11 ? (na >= 1 ? (int)a[0] : -1) : 0;
        if (id < 0 || id >= c->bound) { rc = FAIL("a declaration outside the id bound"); goto done; }
        if (op == 6 && na >= 3) {                                                          /* MemberName */
            const char* p;
            if (!read_string(a, na, 2, &p)) {
                if (LNP_GROW(c->mnames, c->cmn, 3 * c->nmn + 3)) { rc = NOMEM(); goto done; }
                c->mnames[3 * c->nmn] = (int32_t)a[0]; c->mnames[3 * c->nmn + 1] = (int32_t)a[1]; c->mnames[3 * c->nmn + 2] = (int32_t)(a + 2 - w);
                c->nmn++;
            }
        } else if (op == 11 && na >= 2) {                                                         /* ExtInstImport */
            const char* p;
            if (!read_string(a, na, 1, &p) && !strcmp(p, "GLSL.std.450")) c->glsl = (int)a[0];
        } else if (op == 71 && na >= 3 && (int)a[0] > 0 && (int)a[0] < c->bound) {                /* Decorate */
            if (a[1] == 33) c->binding[a[0]] = (int32_t)a[2];
            if (a[1] == 11) c->builtin[a[0]] = (int32_t)a[2];
        } else if (op >= 19 && op <= 33) {                                                        /* types */
            ty* y = &c->t[id];
            if (y->k) { rc = FAIL("type %d declared twice", id); goto done; }
            switch (op) {
            case 19: y->k = T_VOID; break;
            case 20: y->k = T_BOOL; break;
            case 21: if (na < 3) goto short_; y->k = T_INT; y->a = (int)a[1]; y->b = (int)a[2]; break;
            case 22: if (na < 2) goto short_; y->k = T_FLOAT; y->a = (int)a[1]; break;
            case 23: case 24: if (na < 3) goto short_; y->k = op == 23 ? T_VEC : T_MAT; y->a = (int)a[1]; y->b = (int)a[2]; break;
            case 25: if (na < 8) goto short_; y->k = T_IMAGE; y->a = (int)a[6]; break;
            case 26: y->k = T_SAMPLER; break;
            case 27: y->k = T_SI; break;
            case 28: if (na < 3) goto short_; y->k = T_ARR; y->a = (int)a[1]; y->b = (int)a[2]; break;
            case 30:
                if (LNP_GROW(c->ip, c->cip, c->nip + na)) { rc = NOMEM(); goto done; }
                y->k = T_STRUCT; y->a = c->nip; y->b = na - 1;
                for (int k = 1; k < na; k++) c->ip[c->nip++] = (int32_t)a[k];
                break;
            case 32: if (na < 3) goto short_; y->k = T_PTR; y->a = (int)a[1]; y->b = (int)a[2]; break;
            case 33: y->k = T_FUNC; break;
            default: break;   /* runtime arrays and others: not used by a load */
            }
            if ((y->k == T_VEC || y->k == T_MAT) && (y->b < 1 || y->b > 16)) { rc = FAIL("a vector of %d components", y->b); goto done; }
        } else if (op == 43 || op == 41 || op == 42 || op == 44 || op == 46) {                   /* constants */
            if (c->cop[id]) { rc = FAIL("constant %d declared twice", id); goto done; }
            c->cop[id] = op; c->cty[id] = (int)a[0]; c->coff[id] = (int32_t)(a + 2 - w); c->ccnt[id] = na - 2;
        } else if (op == 59) {                                                                    /* global variable */
            if (na < 3 || a[0] == 0 || a[0] >= (uint32_t)c->bound) goto short_;
            c->gvar_ty[id] = (int)a[0]; c->gvar_sc[id] = (int)a[2];
        }
        i += n;
        continue;
    short_:
        rc = FAIL("a declaration too short (opcode %d)", op);
        goto done;
    }
    if (fn_start < 0) { rc = FAIL("no function"); goto done; }
    /* images, samplers and the uniform block */
    for (int id = 1; id < c->bound; id++) {
        if (!c->gvar_ty[id]) continue;
        const ty* pt = &c->t[c->gvar_ty[id]];
        if (pt->k != T_PTR || pt->b <= 0 || pt->b >= c->bound) { rc = FAIL("a variable that is not a pointer"); goto done; }
        const ty* in = &c->t[pt->b];
        if (in->k == T_IMAGE) {
            if (c->binding[id] < 0 || s->nimg >= LNP_MAX_IMAGES) { rc = FAIL("an image without a binding, or too many"); goto done; }
            lnp_image* im = &s->img[s->nimg++];
            im->var = id; im->binding = c->binding[id]; im->storage = in->a == 2;
        } else if (in->k == T_STRUCT && c->gvar_sc[id] == 2) {
            c->ubo_var = id; c->ubo_ty = pt->b;
        }
    }
    {
        int nbody = 0;
        for (int i = fn_start; i < c->nw;) {
            int op = (int)(w[i] & 0xFFFF), n = (int)(w[i] >> 16);
            if (n == 0 || i + n > c->nw) { rc = FAIL("malformed instruction stream"); goto done; }
            if (op == 54) { rc = FAIL("more than one function"); goto done; }
            i += n;
            nbody = i - fn_start;
        }
        rc = interpret(c, w + fn_start, nbody, stop_after_store);
    }
    if (!rc && !s->nstore) rc = FAIL("no image store");
    if (!rc) {
        s->poly = (lnp_poly*)malloc((size_t)s->nnode * sizeof *s->poly);
        if (!s->poly) rc = NOMEM();
        else for (int i = 0; i < s->nnode; i++) s->poly[i].n = -1;
        s->cpoly = s->nnode;
    }
done:
    free(w); free(c->t); free(c->val); free(c->cop); free(c->cty); free(c->coff); free(c->ccnt); free(c->gvar_ty);
    free(c->gvar_sc); free(c->binding); free(c->builtin); free(c->reach); free(c->merge); free(c->ip);
    free(c->vp); free(c->edge); free(c->mnames);
    if (rc) lnp_spv_free(s);
    return rc;
}
