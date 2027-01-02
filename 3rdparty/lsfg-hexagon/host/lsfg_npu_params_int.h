/* SPDX-License-Identifier: GPL-3.0-or-later */

/* Internal declarations of lsfg_npu_params (not part of the API). Compile with -ffp-contract=off. */
#ifndef LSFG_NPU_PARAMS_INT_H
#define LSFG_NPU_PARAMS_INT_H

#include "lsfg_npu_params.h"

#include <stddef.h>
#include <stdint.h>

#if defined(__clang__)
#pragma STDC FP_CONTRACT OFF
#endif

/* ---- errors and growable arrays */
typedef struct { char* why; size_t len; } lnp_err;
int lnp_fail(lnp_err* e, int code, const char* fmt, ...);
int lnp_grow(void** p, int* cap, int need, size_t elem);
#define LNP_GROW(arr, cap, need) ((need) <= (cap) ? 0 : lnp_grow((void**)&(arr), &(cap), (need), sizeof *(arr)))

/* ---- the expression DAG of one shader (hash-consed, arguments always older than the node) */
enum {
    OP_CONST, OP_GID, OP_LID, OP_WG, OP_UFIELD, OP_SIZE, OP_SAMPLE, OP_UNDEF,     /* leaves */
    OP_ADD, OP_SUB, OP_MUL, OP_DIV, OP_IADD, OP_ISUB, OP_IMUL, OP_NEG, OP_EXP, OP_STEP, OP_CLAMP,
    OP_CVT, OP_U2F, OP_EQ, OP_NE, OP_NOPS
};
enum { DT_F16, DT_F32, DT_U32, DT_I32, DT_B };

typedef struct {
    uint8_t op, dt, na, data;   /* data: depends on a texture sample */
    int32_t a[3];
    int64_t iv[5];              /* sample: image, sampler, channel, dx, dy; size: image, axis; gid/lid/wg: axis;
                                   ufield: interned name; integer or bool constant: iv[0] */
    double fv;                  /* float constant */
} lnp_node;

typedef struct { int32_t mono; double c; } lnp_term;
typedef struct { int32_t n, off; } lnp_poly;       /* n < 0: not computed yet */
typedef struct { int32_t image, x, y, guard, nval, val[4]; } lnp_store;
typedef struct { int32_t var, binding, storage; } lnp_image;

#define LNP_MAX_IMAGES 16

typedef struct lnp_spv {
    lnp_node* node; int nnode, cnode;
    int32_t* hash; int hcap;                        /* node table, open addressing, id + 1 */
    lnp_poly* poly; int cpoly;
    lnp_term* term; int nterm, cterm;
    int32_t* pair; int npair, cpair;                /* monomials: (leaf, power) pairs */
    int32_t* moff; int32_t* mlen; int nmono, cmono, cmlen;
    int32_t* mhash; int mhcap;
    lnp_term* acc; int cacc; int32_t* atab; int atcap, atn, work; /* scratch of one polynomial operation */
    lnp_store store[8]; int nstore;
    lnp_image img[LNP_MAX_IMAGES]; int nimg;
    char* str; int nstr, cstr;                      /* interned names */
} lnp_spv;

typedef struct { const char* name; double v; } lnp_set;

/* Evaluates one module. sets fold uniform fields to constants; stop_after_store: stop after that many image
   stores (0: the whole function). */
int lnp_spv_analyse(const uint8_t* bytes, size_t n, const lnp_set* sets, int nsets, int stop_after_store,
                    lnp_spv* s, lnp_err* e);
void lnp_spv_free(lnp_spv* s);
int lnp_poly_of(lnp_spv* s, int node, lnp_err* e);   /* fills s->poly[node] */
int lnp_cone(const lnp_spv* s, const int32_t* roots, int n, uint8_t* mark);
const char* lnp_str(const lnp_spv* s, int64_t id);
int lnp_image_index(const lnp_spv* s, int64_t var);  /* index into s->img, or -1 */
int lnp_by_binding(const lnp_spv* s, int storage, int32_t* vars, int max);

/* ---- the decoded model */
#define LNP_CONV_BYTES 2464                          /* fc::ConvParams */
#define LNP_MOTION_BYTES 64                          /* fc::MotionParams */
#define LNP_D5_INT_BYTES (22 * 4 + 288)              /* Delta5Params after W, H, wc, hc, rx, ry */
#define LNP_BETA_BYTES (10592 - 8)                   /* BetaParams after h, w */

typedef struct { double w[3][3][16][16]; double b[16]; int cin, cout; } lnp_conv;   /* real units */

struct lsfg_npu_model {                              /* plain data: saved and loaded as it is */
    uint64_t key;                                    /* of the DLL, the flags and this code's version */
    int32_t p0_m[9], p0_c[9];                        /* Pass0Params of every level's pass0 and of Da2's */
    uint8_t g[4][LNP_CONV_BYTES];                    /* gamma1..3 and gamma4's convolution */
    uint8_t d[4][LNP_CONV_BYTES];                    /* delta1..3 and delta4's convolution */
    uint8_t db[4][LNP_CONV_BYTES];                   /* delta6..8 and delta9's convolution */
    uint8_t d5[LNP_D5_INT_BYTES];
    uint8_t alpha[4 * LNP_CONV_BYTES];               /* AlphaLevel, the same at every level */
    uint8_t beta[LNP_BETA_BYTES];
};

/* ---- alpha's 8-bit layers: weights [tap * cin + c][o], biases, one float32 scale per output */
typedef struct { int64_t wq[9 * 8 * 8], bq[8]; double ws[8]; } lnp_q8;
/* chooses the rounding directions of q (nearest on entry) on npics W x H pictures, every step-th window */
int lnp_fit_alpha(const lnp_conv cv[4], lnp_q8 q[4], uint8_t* const* pics, int npics, int W, int H, int step, lnp_err* e);
void lnp_fit_picture(uint8_t* img, int W, int H, uint32_t seed);

/* ---- shared integer helpers */
typedef struct { int64_t M[16]; int n, S, pre, offset, exact; } lnp_rq;
int lnp_requant(const double* mult, int n, int out_offset, int acc_bits, lnp_rq* rq, lnp_err* e);
int lnp_conv_params(uint8_t out[LNP_CONV_BYTES], const int64_t* wq, int cin, int cout, const int64_t* bias,
                    const lnp_rq* rq, int qmax16, int u16_in, lnp_err* e);
double lnp_f32(double v);
double lnp_half(double v);
void lnp_wr16(uint8_t* p, int64_t v);
void lnp_wr32(uint8_t* p, int64_t v);

#endif
