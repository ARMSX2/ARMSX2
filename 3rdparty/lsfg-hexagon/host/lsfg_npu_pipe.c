// SPDX-License-Identifier: GPL-3.0-or-later

// lsfg_npu_pipe.h: the service's connection as a host keeps it, the overlapped worker, the motion's conversion. The host's
// GPU waits are behind two callbacks, its exchange buffer behind plain pointers.
#include "lsfg_npu_pipe.h"
#include "lsfg_npu_engine.h"
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#if defined(__aarch64__)
#include <arm_neon.h>
#endif

enum { T2_CACHE_CAP = 32, T2_MAX_SLOTS = TF_FD_SLOTS - 1 };
enum { PIPE_JOB_NONE = 0, PIPE_JOB_T1 = 1, PIPE_JOB_T2 = 2 };

typedef struct {
    int in_use;
    int retiring;
    int key_fd;
    int dup_fd;
    size_t size;
    int dsp_slot;
    uint64_t used;
} t2_fd_entry;

typedef struct { int have, ok; lsfg_npu_msg done; const lsfg_npu_xfer *x; double ms[4]; int sets; const uint8_t *stash; size_t set_bytes; int bac_ok; double bac_ms; } pipe_owed;

struct lsfg_npu_pipe {
    lsfg_npu_host host;
    // The service (present thread; the worker reads n and mo while a frame is inside)
    lsfg_npu *n; uint32_t w, h; double retry_at, hello_deadline; int fails, told;
    uint64_t conn_id, next_conn_id;
    int motion_ok; struct { const lsfg_npu_region *r; int img, ch0; } mo[LSFG_NPU_MOTIONS]; int nmo;
    // Since the last log line
    int frames, fallbacks, moved, early, gens; double wait_ms, in_ms, run_ms, exec_ms[2], out_ms, join_ms, mot_ms;
    // The worker. Everything below is under mu
    pthread_mutex_t mu; pthread_cond_t cv; int started;
    int job; uint64_t job_token, job_count; const lsfg_npu_xfer *job_x; int job_wait_ms, job_deadline_ms, job_early, job_ng;
    // Tier 2 job parameters and fd->DSP-slot cache (under mu)
    int job_t2_prev_idx, job_t2_cur_idx;
    uint32_t job_t2_prev_stride, job_t2_cur_stride, job_t2_img_w, job_t2_img_h;
    lsfg_npu_t2_cb t2_cb;
    t2_fd_entry t2_fds[T2_CACHE_CAP];
    uint64_t t2_tick;
    int t2_unmap_pending;
    int t2_draining, t2_closing;
    int t2_conn_broken;
    _Atomic int t2_refused;
    _Atomic int bacteria;
    _Atomic int t2_out_rot;
    uint32_t t2_history;
    int t2_last_cur_slot;
    int t2_res_ready; lsfg_npu_t2_answer t2_res;
    uint64_t posted, put;   // frames posted, and the last one whose inputs are out of x.mip
    int res_ready; lsfg_npu_answer res;
    int mot_free; uint64_t mot_token;
    uint64_t mot_late;   // the worker's own: the GPU was still reading the motion area when its time was up
    // how the engine is reached
    lsfg_npu_connect_fn connect; void *connect_ctx;
};

static double mono_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + (double)t.tv_nsec / 1e9; }
static void say(const lsfg_npu_pipe *p, const char *fmt, ...) {
    if (!p->host.log) return;
    char line[768]; va_list ap; va_start(ap, fmt); vsnprintf(line, sizeof line, fmt, ap); va_end(ap);
    p->host.log(p->host.ctx, line);
}

lsfg_npu_pipe *lsfg_npu_pipe_new(const lsfg_npu_host *host) {
    lsfg_npu_pipe *p = calloc(1, sizeof *p);
    if (!p) return NULL;
    if (host) p->host = *host;
    pthread_mutex_init(&p->mu, NULL); pthread_cond_init(&p->cv, NULL);
    p->mot_free = 1;
    p->t2_last_cur_slot = -1;
    for (int i = 0; i < T2_CACHE_CAP; i++) { p->t2_fds[i].key_fd = -1; p->t2_fds[i].dup_fd = -1; p->t2_fds[i].dsp_slot = -1; }
    return p;
}

static void close_conn(lsfg_npu_pipe *p) {
    lsfg_npu *old = NULL;
    pthread_mutex_lock(&p->mu);
    p->t2_closing = 1;
    while (p->t2_draining) pthread_cond_wait(&p->cv, &p->mu);
    for (int i = 0; i < T2_CACHE_CAP; i++) {
        if (p->t2_fds[i].dup_fd >= 0) close(p->t2_fds[i].dup_fd);
        p->t2_fds[i] = (t2_fd_entry){.in_use = 0, .retiring = 0, .key_fd = -1, .dup_fd = -1, .size = 0, .dsp_slot = -1, .used = 0};
    }
    p->t2_unmap_pending = 0;
    p->t2_history = 0;
    p->t2_last_cur_slot = -1;
    p->t2_conn_broken = 0;
    old = p->n;
    p->n = NULL;
    p->told = 0;
    p->conn_id = 0;
    p->motion_ok = 0;
    p->t2_closing = 0;
    pthread_cond_broadcast(&p->cv);
    pthread_mutex_unlock(&p->mu);
    if (old) lsfg_npu_close(old);
}

// ---------- The service ----------
int lsfg_npu_motion_place(const char *name, uint32_t ch, int *img, int *ch0) {
    static const struct { const char *name; int img, ch0; uint32_t ch; } known[] = {{"g0m_xy", 0, 0, 2}, {"g0m_zw", 0, 2, 2}, {"g0m", 0, 0, 4}, {"d0o1_xy", 1, 0, 2}, {"d0o1_zw", 1, 2, 2}, {"d0o1", 1, 0, 4}, {"d0_o2", 2, 0, 4}};
    for (size_t q = 0; q < sizeof known / sizeof known[0]; q++)
        if (!strcmp(name, known[q].name) && ch == known[q].ch) { *img = known[q].img; *ch0 = known[q].ch0; return 1; }
    return 0;
}
// Which channels of which image each motion region is; 1 when the regions fill all three images
static int motion_map(lsfg_npu_pipe *p, const lsfg_npu_xfer *x) {
    const lsfg_npu_msg *L = lsfg_npu_layout(p->n); unsigned have[LSFG_NPU_IMAGES] = {0};
    p->nmo = 0;
    for (uint32_t i = 0; i < L->nmotion; i++) {
        const lsfg_npu_region *r = &L->motion[i]; int img, ch0;
        if (r->w != x->ow || r->h != x->oh || !lsfg_npu_motion_place(r->name, r->ch, &img, &ch0)) continue;
        p->mo[p->nmo].r = r; p->mo[p->nmo].img = img; p->mo[p->nmo].ch0 = ch0; p->nmo++;
        have[img] |= ((1u << r->ch) - 1u) << ch0;
    }
    return have[0] == 15 && have[1] == 15 && have[2] == 15;
}
void lsfg_npu_pipe_close(lsfg_npu_pipe *p) {
    close_conn(p);
    p->retry_at = 0;
}
void lsfg_npu_pipe_drop(lsfg_npu_pipe *p, const char *why, int only) {
    close_conn(p);
    p->fails++; p->retry_at = mono_s() + (p->fails > 3 && !only ? 60.0 : 3.0);
    say(p, "frame generation: NPU service dropped (%s); %s, next try in %d s", why, only ? "no frame is generated until it answers (NPU mode)" : "the GPU computes everything", p->fails > 3 && !only ? 60 : 3);
}
void lsfg_npu_pipe_set_connect(lsfg_npu_pipe *p, lsfg_npu_connect_fn fn, void *ctx) { p->connect = fn; p->connect_ctx = ctx; }
int lsfg_npu_pipe_service(lsfg_npu_pipe *p, const lsfg_npu_xfer *x, int only, uint32_t *offer_w, uint32_t *offer_h) {
    if (offer_w) *offer_w = 0;
    if (offer_h) *offer_h = 0;
    if (p->n && (p->w != x->w[0] || p->h != x->h[0])) close_conn(p);
    if (!p->n) {
        double t = mono_s();
        if (t < p->retry_at) return 0;
        p->retry_at = t + 2.0;
        lsfg_npu *conn = p->connect ? p->connect(p->connect_ctx, x->w[0], x->h[0]) : NULL;
        if (!conn) return 0;
        pthread_mutex_lock(&p->mu);
        p->n = conn;
        pthread_mutex_unlock(&p->mu);
        p->hello_deadline = t + LSFG_NPU_HELLO_TIMEOUT_MS / 1000.0;
        p->w = x->w[0]; p->h = x->h[0];
        say(p, "frame generation: NPU service found, asked for a %ux%u flow input", p->w, p->h);
    }
    int r = lsfg_npu_ready(p->n);
    if (!r && mono_s() >= p->hello_deadline) {
        lsfg_npu_pipe_drop(p, "the NPU did not finish opening", only);
        return 0;
    }
    if (r < 0) {
        // It has no parameters for this flow size and says which size it has: in the NPU mode the host makes its chain again with that flow, and asks at once
        uint32_t ow = 0, oh = 0; lsfg_npu_offer(p->n, &ow, &oh);
        if (ow && oh && (ow != x->w[0] || oh != x->h[0]) && only && offer_w && offer_h) {
            say(p, "frame generation: the NPU service has no %ux%u flow and offers %ux%u: the chain is made again with that flow", x->w[0], x->h[0], ow, oh);
            *offer_w = ow; *offer_h = oh;
            lsfg_npu_pipe_close(p);
            return 0;
        }
        lsfg_npu_pipe_drop(p, "it refused, or its layout does not fit", only); return 0;
    }
    if (r == 1 && !p->told) {
        const int mok = motion_map(p, x);
        pthread_mutex_lock(&p->mu);
        p->told = 1; p->conn_id = ++p->next_conn_id; p->fails = 0; p->motion_ok = mok;
        atomic_store(&p->t2_refused, 0);   // a map refused in an earlier engine session says nothing about this one
        pthread_mutex_unlock(&p->mu);
        say(p, "frame generation: NPU service ready (%ux%u, %llu bytes shared, plans %#x, %u motion regions%s)", p->w, p->h, (unsigned long long)lsfg_npu_layout(p->n)->mem_size, lsfg_npu_layout(p->n)->plan,
            lsfg_npu_layout(p->n)->nmotion, p->motion_ok ? ": gamma and delta can come from it" : ": not the three images generate reads, so gamma and delta stay on the GPU");
    }
    return r == 1;
}
int lsfg_npu_pipe_connected(const lsfg_npu_pipe *p) { return p->n && p->told; }
int lsfg_npu_pipe_motion_ok(const lsfg_npu_pipe *p) { return p->n && p->told && p->motion_ok; }
int lsfg_npu_pipe_out_f16(const lsfg_npu_pipe *p) { return p && p->n && p->told && ((lsfg_npu_layout(p->n)->plan >> LSFG_NPU_PLAN_F16) & 1u); }
int lsfg_npu_pipe_t2_ok(const lsfg_npu_pipe *p) {
    return p && p->n && p->told && !atomic_load(&p->t2_refused) && ((lsfg_npu_layout(p->n)->plan >> LSFG_NPU_PLAN_TIER2) & 1u);
}
int lsfg_npu_pipe_bac_ok(const lsfg_npu_pipe *p) {
    return p && p->n && p->told && (((lsfg_npu_layout(p->n)->plan >> LSFG_NPU_PLAN_BACTERIA) & 1u) != 0);
}
void lsfg_npu_pipe_set_bacteria(lsfg_npu_pipe *p, int on) { if (p) atomic_store(&p->bacteria, on ? 1 : 0); }
// The host's cooldown after a refused map ran out: the next Tier 2 job maps its buffers afresh (a refused entry keeps no slot)
void lsfg_npu_pipe_t2_clear_refused(lsfg_npu_pipe *p) { if (p) atomic_store(&p->t2_refused, 0); }
int lsfg_npu_pipe_t2_refused(const lsfg_npu_pipe *p) { return p && atomic_load(&p->t2_refused); }

int lsfg_npu_pipe_threads(const lsfg_npu_pipe *p) {
    if (!p || !p->n || !p->told) return 4;
    const int32_t t = lsfg_npu_layout(p->n)->t2[0];
    return t > 0 ? (int)t : 4;
}
uint64_t lsfg_npu_pipe_conn_id(const lsfg_npu_pipe *p) { return p && p->n && p->told ? p->conn_id : 0; }
int lsfg_npu_pipe_mem_fd(const lsfg_npu_pipe *p) { return p && p->n && p->told ? lsfg_npu_mem_fd(p->n) : -1; }
const lsfg_npu_msg *lsfg_npu_pipe_layout(const lsfg_npu_pipe *p) { return p && p->n && p->told ? lsfg_npu_layout(p->n) : NULL; }
// The generated frames a game frame the service can give (lsfg_npu.h, "Other timestamps"): 1 unless its READY offers AGAIN, then the most n for which it offers
// every multiplier 2 .. n + 1, so that any number a pacer asks for up to n has its timestamps
size_t lsfg_npu_pipe_gen_cap(const lsfg_npu_pipe *p) {
    if (!p->n || !p->told) return 1;
    const lsfg_npu_msg *L = lsfg_npu_layout(p->n);
    if (!((L->plan >> LSFG_NPU_PLAN_AGAIN) & 1u)) return 1;
    size_t n = 1;
    while (n < LSFG_NPU_GENS && ((L->status >> (n + 2)) & 1u)) n++;
    return n;
}

// ---------- Half floats (the motion images are RGBA16F) without the compiler's help where there is none ----------
uint16_t lsfg_npu_half_of(float f) {
#if defined(__aarch64__)
    __fp16 h = (__fp16)f; uint16_t u; memcpy(&u, &h, 2); return u;
#else
    uint32_t b; memcpy(&b, &f, 4);
    uint32_t sign = (b >> 16) & 0x8000u; int e = (int)((b >> 23) & 0xff) - 127 + 15; uint32_t mant = b & 0x7fffffu;
    if (e >= 31) return (uint16_t)(sign | 0x7c00u);
    if (e <= 0) { if (e < -10) return (uint16_t)sign; mant = (mant | 0x800000u) >> (1 - e); return (uint16_t)(sign | ((mant + 0x1000u) >> 13)); }
    return (uint16_t)(sign | (((uint32_t)e << 10) + ((mant + 0x1000u) >> 13)));   // (added, not or-ed: a mantissa that rounds up to 2 carries into the exponent.
#endif
}
float lsfg_npu_half_to(uint16_t u) {
#if defined(__aarch64__)
    __fp16 h; memcpy(&h, &u, 2); return (float)h;
#else
    uint32_t sign = (uint32_t)(u & 0x8000u) << 16, e = (u >> 10) & 31u, mant = u & 0x3ffu, b;
    if (!e) { if (!mant) b = sign; else { e = 1; while (!(mant & 0x400u)) { mant <<= 1; e--; } b = sign | ((e + 112u) << 23) | ((mant & 0x3ffu) << 13); } }
    else b = sign | ((e == 31 ? 255u : e + 112u) << 23) | (mant << 13);
    float f; memcpy(&f, &b, 4); return f;
#endif
}
void lsfg_npu_codes_to_half(const uint16_t *src, uint16_t *dst, size_t px, int ch, int ch0, int32_t zero, float scale) {
    size_t i = 0;
#if defined(__aarch64__)
    const float32x4_t s = vdupq_n_f32(scale); const int32x4_t z = vdupq_n_s32(zero);
    if (ch == 4) for (; i + 2 <= px; i += 2) {
        uint16x8_t c = vld1q_u16(src + i * 4);
        float16x4_t lo = vcvt_f16_f32(vmulq_f32(vcvtq_f32_s32(vaddq_s32(vreinterpretq_s32_u32(vmovl_u16(vget_low_u16(c))), z)), s));
        float16x4_t hi = vcvt_f16_f32(vmulq_f32(vcvtq_f32_s32(vaddq_s32(vreinterpretq_s32_u32(vmovl_u16(vget_high_u16(c))), z)), s));
        vst1q_u16(dst + i * 4, vcombine_u16(vreinterpret_u16_f16(lo), vreinterpret_u16_f16(hi)));
    }
    else if (ch == 2) for (; i + 2 <= px; i += 2) {   // two texels: x0 y0 x1 y1 into channels ch0, ch0 + 1 of two RGBA texels
        uint16x4_t c = vld1_u16(src + i * 2);
        uint16_t t[4]; vst1_u16(t, vreinterpret_u16_f16(vcvt_f16_f32(vmulq_f32(vcvtq_f32_s32(vaddq_s32(vreinterpretq_s32_u32(vmovl_u16(c)), z)), s))));
        uint16_t *d = dst + i * 4 + ch0; d[0] = t[0]; d[1] = t[1]; d[4] = t[2]; d[5] = t[3];
    }
#endif
    for (; i < px; i++) for (int c = 0; c < ch; c++) dst[i * 4 + (size_t)ch0 + (size_t)c] = lsfg_npu_half_of((float)((int32_t)src[i * (size_t)ch + (size_t)c] + zero) * scale);
}

// ---------- Between the host's memory and the service's ----------
static void put(const lsfg_npu_pipe *p, const lsfg_npu_xfer *x) {
    if (x->mip_direct) return;
    const lsfg_npu_msg *L = lsfg_npu_layout(p->n); uint8_t *m = lsfg_npu_mem(p->n);
    for (int l = 0; l < LSFG_NPU_LEVELS; l++) {
        const uint32_t w = x->w[l], h = x->h[l], stride = x->mip_stride[l];
        uint8_t *dst = m + L->mip[l].off;
        const uint8_t *src = x->mip[l];
        if (!stride || stride == w) memcpy(dst, src, (size_t)w * h);
        else for (uint32_t y = 0; y < h; y++) memcpy(dst + (size_t)y * w, src + (size_t)y * stride, w);
    }
}
// x3 and x4: every answer of the service rewrites its one set of motion regions, so the worker copies a set's codes out (a plain copy, shorter than the conversion)
// before it asks for the next timestamp, and converts all of a frame's sets at once. A set is the regions' codes back to back, in mo's order
static size_t set_bytes(const lsfg_npu_pipe *p) {
    size_t b = 0;
    for (int i = 0; i < p->nmo; i++) b += (size_t)p->mo[i].r->w * p->mo[i].r->h * p->mo[i].r->ch * 2;
    return b;
}
static void stash_set(const lsfg_npu_pipe *p, uint8_t *dst) {
    const uint8_t *m = lsfg_npu_mem(p->n);
    for (int i = 0; i < p->nmo; i++) { size_t b = (size_t)p->mo[i].r->w * p->mo[i].r->h * p->mo[i].r->ch * 2; memcpy(dst, m + p->mo[i].r->off, b); dst += b; }
}
// Generation g's set into its images: from a copy (stash_set), or from the service's regions themselves (src NULL).
// When the service advertises LSFG_NPU_PLAN_F16, the motion regions are already IEEE FP16: copy without NEON conversion.
static void get_motion_set(const lsfg_npu_pipe *p, const lsfg_npu_xfer *x, int g, const uint8_t *src) {
    const uint8_t *m = lsfg_npu_mem(p->n); size_t px = (size_t)x->ow * x->oh;
    const int is_f16 = (int)((lsfg_npu_layout(p->n)->plan >> LSFG_NPU_PLAN_F16) & 1u);
    for (int i = 0; i < p->nmo; i++) {
        const uint8_t *sp = src ? src : m + p->mo[i].r->off;
        uint16_t *dst = x->mot[g][p->mo[i].img];
        if (dst) {
            if (is_f16) {
                if (p->mo[i].r->ch == 4 && p->mo[i].ch0 == 0) {
                    memcpy(dst, sp, px * 8);
                } else {
                    const uint16_t *s16 = (const uint16_t *)sp;
                    const size_t ch = p->mo[i].r->ch;
                    for (size_t k = 0; k < px; k++)
                        for (size_t c = 0; c < ch; c++) dst[k * 4 + (size_t)p->mo[i].ch0 + c] = s16[k * ch + c];
                }
            } else {
                lsfg_npu_codes_to_half((const uint16_t *)sp, dst, px, (int)p->mo[i].r->ch, p->mo[i].ch0, p->mo[i].r->zero, p->mo[i].r->scale);
            }
        }
        if (src) src += px * p->mo[i].r->ch * 2;
    }
}

// ---------- Tier 2 fd cache (mu held for register; worker owns RPC map/unmap) ----------
static int t2_register_locked(lsfg_npu_pipe *p, int fd, size_t size, int pin0, int pin1) {
    if (fd < 0 || size == 0) return -1;
    for (int i = 0; i < T2_CACHE_CAP; i++) {
        if (p->t2_fds[i].in_use && !p->t2_fds[i].retiring && p->t2_fds[i].key_fd == fd) {
            if (p->t2_fds[i].size == size) { p->t2_fds[i].used = ++p->t2_tick; return i; }
            p->t2_fds[i].key_fd = -1;
            p->t2_fds[i].retiring = 1;
            p->t2_unmap_pending = 1;
            break;
        }
    }
    int active = 0, free_i = -1, lru_i = -1;
    for (int i = 0; i < T2_CACHE_CAP; i++) {
        if (!p->t2_fds[i].in_use) { if (free_i < 0) free_i = i; continue; }
        if (!p->t2_fds[i].retiring) {
            active++;
            if (i != pin0 && i != pin1 && (lru_i < 0 || p->t2_fds[i].used < p->t2_fds[lru_i].used)) lru_i = i;
        }
    }
    if (active >= T2_MAX_SLOTS && lru_i >= 0) {
        p->t2_fds[lru_i].key_fd = -1;
        p->t2_fds[lru_i].retiring = 1;
        p->t2_unmap_pending = 1;
    }
    if (free_i < 0) return -1;
    const int dfd = fcntl(fd, F_DUPFD_CLOEXEC, 0);
    if (dfd < 0) return -1;
    p->t2_fds[free_i] = (t2_fd_entry){.in_use = 1, .retiring = 0, .key_fd = fd, .dup_fd = dfd, .size = size, .dsp_slot = -1, .used = ++p->t2_tick};
    return free_i;
}

static void t2_drain_retiring(lsfg_npu_pipe *p, int timeout_ms) {
    for (;;) {
        int idx = -1, slot = -1, dfd = -1, do_unmap = 0;
        lsfg_npu *conn = NULL;
        pthread_mutex_lock(&p->mu);
        for (int i = 0; i < T2_CACHE_CAP; i++) {
            if (p->t2_fds[i].in_use && p->t2_fds[i].retiring) {
                idx = i; slot = p->t2_fds[i].dsp_slot; dfd = p->t2_fds[i].dup_fd;
                p->t2_fds[i].dsp_slot = -1; p->t2_fds[i].dup_fd = -1;
                if (!p->t2_closing && !p->t2_conn_broken && slot >= 1 && p->n && p->told) {
                    p->t2_draining = 1;
                    conn = p->n;
                    do_unmap = 1;
                }
                break;
            }
        }
        if (idx < 0) { p->t2_unmap_pending = 0; pthread_mutex_unlock(&p->mu); return; }
        if (!do_unmap) {
            p->t2_fds[idx] = (t2_fd_entry){.in_use = 0, .retiring = 0, .key_fd = -1, .dup_fd = -1, .size = 0, .dsp_slot = -1, .used = 0};
            pthread_mutex_unlock(&p->mu);
            if (dfd >= 0) close(dfd);
            continue;
        }
        pthread_mutex_unlock(&p->mu);
        const int unmap_ok = lsfg_npu_t2_unmap(conn, slot, timeout_ms);
        if (dfd >= 0) close(dfd);
        pthread_mutex_lock(&p->mu);
        p->t2_draining = 0;
        if (!unmap_ok) p->t2_conn_broken = 1;
        p->t2_fds[idx] = (t2_fd_entry){.in_use = 0, .retiring = 0, .key_fd = -1, .dup_fd = -1, .size = 0, .dsp_slot = -1, .used = 0};
        pthread_cond_broadcast(&p->cv);
        pthread_mutex_unlock(&p->mu);
    }
}

// Returns >= 1 (mapped slot), 0 (live-engine FAIL refusal; in sync), -2 (session retired/gone), -1 (timeout/transport error).
static int t2_ensure_mapped(lsfg_npu_pipe *p, int idx, int timeout_ms) {
    if (idx < 0 || idx >= T2_CACHE_CAP) return -2;
    pthread_mutex_lock(&p->mu);
    if (p->t2_conn_broken || p->t2_closing || !p->t2_fds[idx].in_use || p->t2_fds[idx].retiring) {
        pthread_mutex_unlock(&p->mu);
        return -2;
    }
    if (p->t2_fds[idx].dsp_slot >= 1) {
        const int s = p->t2_fds[idx].dsp_slot;
        p->t2_fds[idx].used = ++p->t2_tick;
        pthread_mutex_unlock(&p->mu);
        return s;
    }
    const int dfd = p->t2_fds[idx].dup_fd;
    const size_t sz = p->t2_fds[idx].size;
    pthread_mutex_unlock(&p->mu);
    if (dfd < 0 || sz == 0 || !p->n) return -2;
    const int slot = lsfg_npu_t2_map(p->n, dfd, sz, timeout_ms);
    if (slot == 0) return 0;
    if (slot < 0) {
        pthread_mutex_lock(&p->mu);
        p->t2_conn_broken = 1;
        pthread_mutex_unlock(&p->mu);
        return slot;
    }
    pthread_mutex_lock(&p->mu);
    if (p->t2_fds[idx].in_use && !p->t2_fds[idx].retiring) {
        p->t2_fds[idx].dsp_slot = slot;
        p->t2_fds[idx].used = ++p->t2_tick;
        pthread_mutex_unlock(&p->mu);
        return slot;
    }
    p->t2_fds[idx].dsp_slot = slot;
    p->t2_unmap_pending = 1;
    pthread_mutex_unlock(&p->mu);
    return -1;
}

static void pipe_run_t2(lsfg_npu_pipe *p, uint64_t token, uint64_t count, int prev_idx, int cur_idx,
                        uint32_t prev_stride, uint32_t cur_stride, uint32_t img_w, uint32_t img_h,
                        int wait_ms, int deadline_ms, int ng, double idle) {
    t2_drain_retiring(p, deadline_ms);
    double t0 = mono_s();
    const int input_ok = p->host.wait_inputs ? p->host.wait_inputs(p->host.ctx, token, wait_ms) : 1;
    double t1 = mono_s();
    pthread_mutex_lock(&p->mu);
    const int broken = p->t2_conn_broken;
    const lsfg_npu_t2_cb cb = p->t2_cb;
    pthread_mutex_unlock(&p->mu);
    int ok = input_ok && !broken;
    int map_failed = 0, map_timed_out = 0, got = 0;
    const int req_rot = atomic_load(&p->t2_out_rot);
    const int out_rot = (req_rot == 1 || req_rot == 3) ? req_rot : 0;
    const uint32_t disp_w = out_rot ? img_h : img_w;
    const uint32_t disp_h = out_rot ? img_w : img_h;
    lsfg_npu_t2_buf out_bufs[LSFG_NPU_GENS + 1];
    memset(out_bufs, 0, sizeof out_bufs);
    lsfg_npu_t2_buf real_rot_buf;
    memset(&real_rot_buf, 0, sizeof real_rot_buf);
    real_rot_buf.fd = -1;
    real_rot_buf.slot_id = -1;
    lsfg_npu_msg done = {0};
    int cur_slot = -1, prev_slot = -1;
    if (ok) {
        cur_slot = t2_ensure_mapped(p, cur_idx, deadline_ms);
        if (cur_slot == 0) { map_failed = 1; ok = 0; atomic_store(&p->t2_refused, 1); }
        else if (cur_slot < 0) { if (cur_slot == -1) map_timed_out = 1; ok = 0; }
    }
    if (ok && prev_idx >= 0) {
        prev_slot = t2_ensure_mapped(p, prev_idx, deadline_ms);
        if (prev_slot == 0) { map_failed = 1; ok = 0; atomic_store(&p->t2_refused, 1); }
        else if (prev_slot < 0) { if (prev_slot == -1) map_timed_out = 1; ok = 0; }
    }
    int out_slots[LSFG_NPU_GENS + 1] = {-1, -1, -1, -1};
    int real_rot_slot = -1;
    int out_rot_used = 0;
    const int want_gen = (p->t2_history >= 2 && prev_slot >= 1 && ng > 0) ? (ng > LSFG_NPU_GENS ? LSFG_NPU_GENS : ng) : 0;
    const int want_total = want_gen + (out_rot ? 1 : 0);
    if (ok && want_total > 0 && cb.acquire_out) {
        int total_got = cb.acquire_out(cb.ctx, disp_w, disp_h, want_total, out_bufs);
        if (total_got < 0) total_got = 0;
        if (total_got > want_total) total_got = want_total;
        if (total_got > LSFG_NPU_GENS + 1) total_got = LSFG_NPU_GENS + 1;
        for (int g = 0; g < total_got; g++) {
            pthread_mutex_lock(&p->mu);
            const int oi = t2_register_locked(p, out_bufs[g].fd, out_bufs[g].size, prev_idx, cur_idx);
            pthread_mutex_unlock(&p->mu);
            t2_drain_retiring(p, deadline_ms);
            out_slots[g] = t2_ensure_mapped(p, oi, deadline_ms);
            if (out_slots[g] < 1) {
                if (cb.abort_out) cb.abort_out(cb.ctx, out_bufs, total_got);
                total_got = 0; ok = 0;
                if (out_slots[g] == 0) {
                    map_failed = 1;
                    atomic_store(&p->t2_refused, 1);
                } else if (out_slots[g] == -1) {
                    map_timed_out = 1;
                }
                break;
            }
        }
        if (ok && total_got > 0) {
            if (out_rot) {
                /* Reserve last acquired slot for the rotated real frame; preceding slots are generated frames. */
                real_rot_buf = out_bufs[total_got - 1];
                real_rot_slot = out_slots[total_got - 1];
                got = total_got - 1;
                out_rot_used = out_rot;
            } else {
                got = total_got;
            }
        }
    }
    if (ok) {
        int32_t t2[16];
        memset(t2, 0, sizeof t2);
        const int do_gen = got >= 1 && prev_slot >= 1 && out_slots[0] >= 1;
        /* The HUD hold only where READY offered it, the rule t2Supported's budget counts it by: a service that offers Tier 2
         * but not BacterIA (its slot 0 did not map) is never asked for work the budget left out. */
        const int do_bac = do_gen && atomic_load(&p->bacteria) && lsfg_npu_pipe_bac_ok(p) &&
                           ((img_w & 3u) == 0) && ((img_h & 3u) == 0);
        int flags = TFG_DO_MIPMAPS | TFG_CACHE_INV_CUR;
        if (do_gen) {
            flags |= TFG_DO_GENERATE | TFG_CACHE_FLUSH_OUT;
            if (do_bac) flags |= TFG_DO_BACTERIA;
            if (prev_slot != p->t2_last_cur_slot) flags |= TFG_CACHE_INV_PREV;
        }
        t2[TFG_ARG_FLAGS] = flags;
        t2[TFG_ARG_PREV_SLOT] = do_gen ? prev_slot : -1;
        t2[TFG_ARG_PREV_OFF] = 0;
        t2[TFG_ARG_PREV_STRIDE] = (int32_t)prev_stride;
        t2[TFG_ARG_CUR_SLOT] = cur_slot;
        t2[TFG_ARG_CUR_OFF] = 0;
        t2[TFG_ARG_CUR_STRIDE] = (int32_t)cur_stride;
        t2[TFG_ARG_OUT_SLOT] = do_gen ? out_slots[0] : -1;
        t2[TFG_ARG_OUT_OFF] = 0;
        t2[TFG_ARG_OUT_STRIDE] = do_gen ? (int32_t)out_bufs[0].stride : 0;
        t2[TFG_ARG_IMG_W] = (int32_t)img_w;
        t2[TFG_ARG_IMG_H] = (int32_t)img_h;
        float ris = p->w ? (float)img_w / (float)p->w : 0.0f;
        memcpy(&t2[TFG_ARG_RIS_F32], &ris, sizeof ris);
        t2[TFG_ARG_OUT_ROT] = out_rot_used;
        t2[TFG_ARG_REAL_ROT_SLOT] = out_rot_used ? real_rot_slot : -1;
        t2[TFG_ARG_REAL_ROT_STRIDE] = out_rot_used ? (int32_t)real_rot_buf.stride : 0;
        const uint32_t ts1 = (do_gen && got > 1) ? LSFG_NPU_TS(1, got + 1) : 0;
        const uint32_t wus = (uint32_t)((t1 - t0 < 1.0 ? t1 - t0 : 1.0) * 1e6);
        const uint32_t ius = (uint32_t)((idle < 1.0 ? idle : 1.0) * 1e6);
        ok = lsfg_npu_t2_send(p->n, LSFG_NPU_PLAN_MOTION, (uint32_t)count, ts1, t2, wus, ius)
             && lsfg_npu_recv(p->n, deadline_ms, &done);
        if (ok && done.status != ts1) { ok = 0; }
        if (!ok) {
            if (got > 0 && cb.abort_out) cb.abort_out(cb.ctx, out_bufs, got);
            if (real_rot_buf.slot_id >= 0 && cb.abort_out) cb.abort_out(cb.ctx, &real_rot_buf, 1);
            got = 0; real_rot_buf.slot_id = -1; out_rot_used = 0;
        } else if (do_gen && (!done.has_motion || done.history < 3)) {
            if (got > 0 && cb.abort_out) cb.abort_out(cb.ctx, out_bufs, got);
            got = 0;
        } else if (do_gen && got > 1) {
            for (int k = 2; ok && k <= got; k++) {
                const int g = k - 1;
                t2[TFG_ARG_FLAGS] = TFG_DO_GENERATE | TFG_CACHE_FLUSH_OUT | (do_bac ? TFG_DO_BACTERIA : 0);
                t2[TFG_ARG_OUT_SLOT] = out_slots[g];
                t2[TFG_ARG_OUT_STRIDE] = (int32_t)out_bufs[g].stride;
                t2[TFG_ARG_REAL_ROT_SLOT] = -1;
                t2[TFG_ARG_REAL_ROT_STRIDE] = 0;
                const uint32_t ts = LSFG_NPU_TS(k, got + 1);
                lsfg_npu_msg d2 = {0};
                ok = lsfg_npu_t2_send(p->n, LSFG_NPU_PLAN_AGAIN, (uint32_t)count, ts, t2, 0, 0)
                     && lsfg_npu_recv(p->n, deadline_ms, &d2);
                if (ok && (d2.status != ts || !d2.has_motion)) ok = 0;
                if (ok) done.exec_us[1] += d2.exec_us[1];
            }
            if (!ok) {
                if (got > 0 && cb.abort_out) cb.abort_out(cb.ctx, out_bufs, got);
                if (real_rot_buf.slot_id >= 0 && cb.abort_out) cb.abort_out(cb.ctx, &real_rot_buf, 1);
                got = 0; real_rot_buf.slot_id = -1; out_rot_used = 0;
            }
        }
        p->t2_history = ok ? done.history : 0;
        p->t2_last_cur_slot = ok ? cur_slot : -1;
    } else {
        p->t2_history = 0;
        p->t2_last_cur_slot = -1;
    }
    double t2 = mono_s();
    pthread_mutex_lock(&p->mu);
    while (p->t2_res_ready) pthread_cond_wait(&p->cv, &p->mu);
    memset(&p->t2_res, 0, sizeof p->t2_res);
    p->t2_res.w = img_w; p->t2_res.h = img_h;
    p->t2_res.ok = ok; p->t2_res.input_ok = input_ok; p->t2_res.map_failed = map_failed; p->t2_res.map_timed_out = map_timed_out; p->t2_res.ngen = got;
    p->t2_res.out_rot = out_rot_used;
    p->t2_res.real_rot = real_rot_buf;
    for (int g = 0; g < got; g++) p->t2_res.gen[g] = out_bufs[g];
    p->t2_res.done = done;
    p->t2_res.ms[0] = (t1 - t0) * 1e3;
    p->t2_res.ms[1] = (t2 - t1) * 1e3;
    p->t2_res_ready = 1;
    pthread_cond_broadcast(&p->cv);
    pthread_mutex_unlock(&p->mu);
    if (p->host.answered) p->host.answered(p->host.ctx);
}

// ---------- The worker ----------
// What it still owes for the frame the service has answered: the motion into the host's memory, and the answer to the present thread
static void pipe_finish(lsfg_npu_pipe *p, pipe_owed *o, int early) {
    int mot = 0, mot_direct = 0; double mot_ms = 0;
    const int is_f16 = p->n && ((lsfg_npu_layout(p->n)->plan >> LSFG_NPU_PLAN_F16) & 1u);
    if (o->ok && o->done.has_motion && o->done.history >= 3 && o->sets > 0) {
        if (is_f16 && o->sets == 1 && !o->stash && o->x->mot_direct) {
            mot = 1;
            mot_direct = 1;
            o->ms[3] = 0.0;
        } else {
            double tm = mono_s();
            pthread_mutex_lock(&p->mu);
            while (!p->mot_free) pthread_cond_wait(&p->cv, &p->mu);
            uint64_t mt = p->mot_token; p->mot_free = 0;
            pthread_mutex_unlock(&p->mu);
            if (!mt) mt = p->mot_late;
            const int free_now = !mt || !p->host.wait_motion || p->host.wait_motion(p->host.ctx, mt, 500);
            p->mot_late = free_now ? 0 : mt;   // (not free in time: this frame has no motion, and the next one waits for the same read)
            double t = mono_s();
            mot_ms = (t - tm) * 1e3;   // (the generation submitted the frame before still reads the motion area: on a busy GPU this is a wait of its own)
            for (int s = 0; free_now && s < o->sets; s++) get_motion_set(p, o->x, s, o->stash ? o->stash + (size_t)s * o->set_bytes : NULL);
            mot = free_now ? o->sets : 0;
            o->ms[3] = (mono_s() - t) * 1e3;
        }
    }
    pthread_mutex_lock(&p->mu);
    while (p->res_ready) pthread_cond_wait(&p->cv, &p->mu);   // (the answer before this one is always taken first)
    p->res.ok = o->ok; p->res.sets = mot; p->res.done = o->done; memcpy(p->res.ms, o->ms, sizeof p->res.ms);
    p->res.early = early; p->res.mot_ms = mot_ms; p->res.mot_direct = mot_direct;
    p->res.bac_ok = o->bac_ok; p->res.bac_ms = o->bac_ms;
    p->res_ready = 1;
    pthread_cond_broadcast(&p->cv);
    pthread_mutex_unlock(&p->mu);
    if (p->host.answered) p->host.answered(p->host.ctx);
    o->have = 0;
}
static void ts_mismatch(const lsfg_npu_pipe *p, uint32_t asked, uint32_t got) {
    static _Atomic int n;
    if (atomic_fetch_add(&n, 1) < 4) say(p, "frame generation: the NPU service answered the timestamp %u/%u with %u/%u: that frame fails", lsfg_npu_ts_num(asked), lsfg_npu_ts_den(asked), lsfg_npu_ts_num(got), lsfg_npu_ts_den(got));
}
// The service is idle only for the copy in: when the next frame is already waiting as an answer arrives, that frame is copied in and sent first, and the motion of the
// answered frame is converted while the service works (it writes its motion regions at the end of a run, a frame's time later). With no next frame waiting the answer
// is converted and given at once.
// The worker's word to the service, sent with every frame: how long it waited for this frame's inputs with the answer of the frame before in hand, and how long it had
// nothing to do at all before the frame was handed over (the server --corner auto picks its DSP clock by it).
// early: an answer in hand while the next frame's inputs are not there yet is converted before the wait for them, when the worker has lately had more than twice the
// conversion's time to spare. A failed answer has nothing to convert: it is handed over before that wait whatever the time to spare, and it says nothing of
// how long a conversion takes.
// x3 and x4 (ng 2, 3): the frame's own RUN asks for the first timestamp, 1 / (ng + 1), and once it has answered with the motion, one AGAIN RUN for each further
// k / (ng + 1), in order, each sent only after the set before it is copied out. Every answer must name the timestamp it was asked for: anything else fails the frame
static void pipe_give(lsfg_npu_pipe *p, pipe_owed *o, int early, double *conv_ms) {
    pipe_finish(p, o, early);
    if (o->ok) *conv_ms = o->ms[3];
}
static void *pipe_main(void *arg) {
    lsfg_npu_pipe *p = arg;
    pipe_owed owed = {0};
    double spare_ms = 0, conv_ms = 1.0;   // the wait for the inputs with an answer in hand, smoothed; the last conversion
    uint8_t *stash = NULL; size_t stash_cap = 0;
    pthread_mutex_lock(&p->mu);
    for (;;) {
        if (owed.have && !p->job) { pthread_mutex_unlock(&p->mu); pipe_give(p, &owed, 0, &conv_ms); pthread_mutex_lock(&p->mu); }
        double ti = mono_s();
        while (!p->job && !p->t2_unmap_pending) pthread_cond_wait(&p->cv, &p->mu);
        if (!p->job && p->t2_unmap_pending) {
            pthread_mutex_unlock(&p->mu);
            t2_drain_retiring(p, 150);
            pthread_mutex_lock(&p->mu);
            continue;
        }
        double idle = mono_s() - ti;
        const int kind = p->job;
        if (kind == PIPE_JOB_T2) {
            uint64_t token = p->job_token, count = p->job_count;
            int prev_idx = p->job_t2_prev_idx, cur_idx = p->job_t2_cur_idx;
            uint32_t prev_stride = p->job_t2_prev_stride, cur_stride = p->job_t2_cur_stride;
            uint32_t img_w = p->job_t2_img_w, img_h = p->job_t2_img_h;
            int wait_ms = p->job_wait_ms, deadline_ms = p->job_deadline_ms;
            int ng = p->job_ng < 0 ? 0 : p->job_ng > LSFG_NPU_GENS ? LSFG_NPU_GENS : p->job_ng;
            p->job = PIPE_JOB_NONE;
            pthread_mutex_unlock(&p->mu);
            if (owed.have) pipe_give(p, &owed, 0, &conv_ms);
            pipe_run_t2(p, token, count, prev_idx, cur_idx, prev_stride, cur_stride, img_w, img_h, wait_ms, deadline_ms, ng, idle);
            pthread_mutex_lock(&p->mu);
            continue;
        }
        uint64_t token = p->job_token, count = p->job_count, number = p->posted; const lsfg_npu_xfer *x = p->job_x; int wait_ms = p->job_wait_ms, deadline_ms = p->job_deadline_ms, early = p->job_early;
        int ng = p->job_ng < 1 ? 1 : p->job_ng > LSFG_NPU_GENS ? LSFG_NPU_GENS : p->job_ng;
        p->job = PIPE_JOB_NONE;
        pthread_mutex_unlock(&p->mu);
        double t0 = mono_s(), t1, t2, t3; lsfg_npu_msg done = {0};
        int in_hand = owed.have;
        if (in_hand && early && (!owed.ok || spare_ms > 2.0 * conv_ms + 0.5) && p->host.wait_inputs && !p->host.wait_inputs(p->host.ctx, token, 0)) pipe_give(p, &owed, 1, &conv_ms);
        int ok = p->host.wait_inputs ? p->host.wait_inputs(p->host.ctx, token, wait_ms) : 1;
        pthread_mutex_lock(&p->mu);
        if (p->t2_conn_broken) ok = 0;
        pthread_mutex_unlock(&p->mu);
        t1 = mono_s();
        if (in_hand) spare_ms = spare_ms * 0.9 + (t1 - t0) * 1e3 * 0.1;
        if (ok) put(p, x);
        if (ok && owed.have && owed.sets == 1 && !owed.stash) {   // x2: the next run rewrites the regions, and the conversion may have to wait for the motion area
            const size_t b = set_bytes(p);
            if (stash_cap < b) { uint8_t *q = realloc(stash, b); if (q) { stash = q; stash_cap = b; } }
            if (stash_cap >= b) { stash_set(p, stash); owed.stash = stash; owed.set_bytes = b; }
            else pipe_give(p, &owed, 0, &conv_ms);
        }
        t2 = mono_s();
        pthread_mutex_lock(&p->mu); p->put = number; pthread_cond_broadcast(&p->cv); pthread_mutex_unlock(&p->mu);
        uint32_t ts1 = ng > 1 ? LSFG_NPU_TS(1, ng + 1) : 0;   // 0: x2, as always
        if (ok) {   // (only the motion is wanted here: a service that can leave alpha and beta unwritten is asked to)
            uint32_t plan = (lsfg_npu_layout(p->n)->plan >> LSFG_NPU_PLAN_MOTION) & 1 ? LSFG_NPU_PLAN_MOTION : LSFG_NPU_PLAN_FULL;
            uint32_t wus = (uint32_t)((t1 - t0 < 1.0 ? t1 - t0 : 1.0) * 1e6), ius = (uint32_t)((idle < 1.0 ? idle : 1.0) * 1e6);
            ok = ts1 ? lsfg_npu_send_ts(p->n, plan, (uint32_t)count, ts1, wus, ius) : lsfg_npu_send_word(p->n, plan, (uint32_t)count, wus, ius);
        }
        if (owed.have) pipe_give(p, &owed, 0, &conv_ms);   // the frame before, while the service works on this one
        if (ok) ok = lsfg_npu_recv(p->n, deadline_ms, &done);
        if (ok && done.status != ts1) { ts_mismatch(p, ts1, done.status); ok = 0; }
        int sets = ok && done.has_motion && done.history >= 3 ? 1 : 0;
        size_t sb = 0;
        if (sets && ng > 1) {   // the further timestamps, on the same pair
            sb = set_bytes(p);
            size_t need = sb * (size_t)ng;
            if (stash_cap < need) { uint8_t *q = realloc(stash, need); if (q) { stash = q; stash_cap = need; } }
            if (stash_cap < need) ok = 0;
            for (int k = 2; ok && k <= ng; k++) {
                stash_set(p, stash + (size_t)(k - 2) * sb);   // the set of timestamp (k - 1) / (ng + 1), before the next answer rewrites it
                lsfg_npu_msg d2 = {0}; uint32_t ts = LSFG_NPU_TS(k, ng + 1);
                ok = lsfg_npu_send_ts(p->n, LSFG_NPU_PLAN_AGAIN, (uint32_t)count, ts, 0, 0) && lsfg_npu_recv(p->n, deadline_ms, &d2);
                if (ok && (d2.status != ts || !d2.has_motion)) { ts_mismatch(p, ts, d2.status); ok = 0; }
                if (ok) { done.exec_us[1] += d2.exec_us[1]; sets++; }
            }
            if (ok) stash_set(p, stash + (size_t)(ng - 1) * sb);   // and the last set too (the conversion waits for the motion area, the service does not)
            if (!ok) sets = 0;
        }
        int bac_ok = 0; double bac_ms = 0.0;
        if (ok && x->bac_on && x->bac_in && x->bac_out &&
            x->bac_w >= 4 && x->bac_h >= 4 && ((x->bac_w & 3u) == 0) && ((x->bac_h & 3u) == 0)) {
            const lsfg_npu_msg *L = lsfg_npu_layout(p->n);
            const uint32_t qw = x->bac_w >> 2, qh = x->bac_h >> 2;
            const size_t in_b = (size_t)qw * (size_t)qh * 5u;
            const size_t out_b = (size_t)qw * (size_t)qh;
            if (((L->plan >> LSFG_NPU_PLAN_BACTERIA) & 1u) &&
                L->t2[1] > 0 && L->t2[2] > 0 && L->t2[3] > 0 &&
                in_b <= (size_t)L->t2[3] &&
                (size_t)L->t2[1] + in_b <= L->mem_size &&
                (size_t)L->t2[2] + out_b <= L->mem_size) {
                uint8_t *shm = lsfg_npu_mem(p->n);
                const double tb0 = mono_s();
                memcpy(shm + (size_t)L->t2[1], x->bac_in, in_b);
                lsfg_npu_msg bd = {0};
                const int brc = lsfg_npu_bac_t1(p->n, x->bac_w, x->bac_h, x->bac_reset, deadline_ms, &bd);
                if (brc == 1) {
                    memcpy(x->bac_out, shm + (size_t)L->t2[2], out_b);
                    bac_ok = 1;
                    bac_ms = (mono_s() - tb0) * 1e3;
                } else if (brc < 0) {
                    ok = 0;
                    sets = 0;
                }
            }
        }
        t3 = mono_s();
        owed = (pipe_owed){.have = 1, .ok = ok, .done = done, .x = x, .ms = {(t1 - t0) * 1e3, (t2 - t1) * 1e3, (t3 - t2) * 1e3, 0}, .sets = sets, .stash = sets > 1 ? stash : NULL, .set_bytes = sb, .bac_ok = bac_ok, .bac_ms = bac_ms};
        pthread_mutex_lock(&p->mu);
    }
    return NULL;
}
int lsfg_npu_pipe_start(lsfg_npu_pipe *p) {
    if (!p->started) { pthread_t t; p->started = pthread_create(&t, NULL, pipe_main, p) ? -1 : 1; if (p->started > 0) pthread_detach(t); }
    return p->started > 0;
}
void lsfg_npu_pipe_post(lsfg_npu_pipe *p, uint64_t token, uint64_t count, const lsfg_npu_xfer *x, int wait_ms, int deadline_ms, int early, int ng) {
    pthread_mutex_lock(&p->mu);
    p->job_token = token; p->job_count = count; p->job_x = x; p->job_wait_ms = wait_ms; p->job_deadline_ms = deadline_ms; p->job_early = early; p->job_ng = ng; p->posted++; p->job = PIPE_JOB_T1;
    pthread_cond_broadcast(&p->cv);
    pthread_mutex_unlock(&p->mu);
}
int lsfg_npu_pipe_room(lsfg_npu_pipe *p) { pthread_mutex_lock(&p->mu); int r = !p->job; pthread_mutex_unlock(&p->mu); return r; }
int lsfg_npu_pipe_answered(lsfg_npu_pipe *p) { pthread_mutex_lock(&p->mu); int r = p->res_ready; pthread_mutex_unlock(&p->mu); return r; }
void lsfg_npu_pipe_wait_put(lsfg_npu_pipe *p) { pthread_mutex_lock(&p->mu); while (p->put != p->posted) pthread_cond_wait(&p->cv, &p->mu); pthread_mutex_unlock(&p->mu); }
int lsfg_npu_pipe_peek(lsfg_npu_pipe *p, lsfg_npu_answer *a) {
    pthread_mutex_lock(&p->mu);
    if (!p->res_ready) { pthread_mutex_unlock(&p->mu); return 0; }
    if (a) *a = p->res;
    pthread_mutex_unlock(&p->mu);
    return 1;
}
int lsfg_npu_pipe_peek_wait(lsfg_npu_pipe *p, lsfg_npu_answer *a) {
    pthread_mutex_lock(&p->mu);
    while (!p->res_ready) pthread_cond_wait(&p->cv, &p->mu);
    if (a) *a = p->res;
    const int ok = p->res.ok;
    pthread_mutex_unlock(&p->mu);
    return ok;
}
int lsfg_npu_pipe_join(lsfg_npu_pipe *p, lsfg_npu_answer *a) {
    pthread_mutex_lock(&p->mu);
    while (!p->res_ready) pthread_cond_wait(&p->cv, &p->mu);
    *a = p->res; p->res_ready = 0;
    pthread_cond_broadcast(&p->cv);
    pthread_mutex_unlock(&p->mu);
    return a->ok;
}
void lsfg_npu_pipe_mot_release(lsfg_npu_pipe *p, uint64_t token) { pthread_mutex_lock(&p->mu); p->mot_token = token; p->mot_free = 1; pthread_cond_broadcast(&p->cv); pthread_mutex_unlock(&p->mu); }

void lsfg_npu_pipe_t2_set_cb(lsfg_npu_pipe *p, const lsfg_npu_t2_cb *cb) {
    if (!p) return;
    pthread_mutex_lock(&p->mu);
    if (cb) p->t2_cb = *cb; else memset(&p->t2_cb, 0, sizeof p->t2_cb);
    pthread_mutex_unlock(&p->mu);
}
void lsfg_npu_pipe_t2_set_rot(lsfg_npu_pipe *p, int rot) {
    if (!p) return;
    atomic_store(&p->t2_out_rot, (rot == 1 || rot == 3) ? rot : 0);
}
int lsfg_npu_pipe_t2_map(lsfg_npu_pipe *p, int fd, size_t size, int timeout_ms) {
    if (!p || !p->n || !p->told) return -1;
    return lsfg_npu_t2_map(p->n, fd, size, timeout_ms);
}
int lsfg_npu_pipe_t2_unmap(lsfg_npu_pipe *p, int slot, int timeout_ms) {
    if (!p || !p->n || !p->told) return 0;
    return lsfg_npu_t2_unmap(p->n, slot, timeout_ms);
}
int lsfg_npu_pipe_t2_post(lsfg_npu_pipe *p, uint64_t token, uint64_t count, const lsfg_npu_t2_buf *prev,
                          const lsfg_npu_t2_buf *cur, uint32_t img_w, uint32_t img_h, int wait_ms, int deadline_ms, int ng) {
    if (!p || !cur || cur->fd < 0 || cur->size == 0) return 0;
    pthread_mutex_lock(&p->mu);
    const int cur_idx = t2_register_locked(p, cur->fd, cur->size, -1, -1);
    const int prev_idx = (prev && prev->fd >= 0 && prev->size > 0) ? t2_register_locked(p, prev->fd, prev->size, cur_idx, -1) : -1;
    if (cur_idx < 0) { pthread_mutex_unlock(&p->mu); return 0; }
    p->job_token = token; p->job_count = count;
    p->job_t2_prev_idx = prev_idx; p->job_t2_cur_idx = cur_idx;
    p->job_t2_prev_stride = prev ? prev->stride : 0; p->job_t2_cur_stride = cur->stride;
    p->job_t2_img_w = img_w; p->job_t2_img_h = img_h;
    p->job_wait_ms = wait_ms; p->job_deadline_ms = deadline_ms; p->job_ng = ng;
    p->job = PIPE_JOB_T2;
    pthread_cond_broadcast(&p->cv);
    pthread_mutex_unlock(&p->mu);
    return 1;
}
int lsfg_npu_pipe_t2_answered(const lsfg_npu_pipe *p) {
    lsfg_npu_pipe *mp = (lsfg_npu_pipe *)(uintptr_t)p;
    pthread_mutex_lock(&mp->mu);
    const int r = mp->t2_res_ready;
    pthread_mutex_unlock(&mp->mu);
    return r;
}
int lsfg_npu_pipe_t2_join(lsfg_npu_pipe *p, lsfg_npu_t2_answer *a) {
    pthread_mutex_lock(&p->mu);
    while (!p->t2_res_ready) pthread_cond_wait(&p->cv, &p->mu);
    *a = p->t2_res; p->t2_res_ready = 0;
    pthread_cond_broadcast(&p->cv);
    pthread_mutex_unlock(&p->mu);
    return a->ok;
}
void lsfg_npu_pipe_t2_forget_fd(lsfg_npu_pipe *p, int fd) {
    if (!p || fd < 0) return;
    pthread_mutex_lock(&p->mu);
    for (int i = 0; i < T2_CACHE_CAP; i++) {
        if (p->t2_fds[i].in_use && !p->t2_fds[i].retiring && p->t2_fds[i].key_fd == fd) {
            if (p->started <= 0) {
                if (p->t2_fds[i].dup_fd >= 0) close(p->t2_fds[i].dup_fd);
                p->t2_fds[i] = (t2_fd_entry){.in_use = 0, .retiring = 0, .key_fd = -1, .dup_fd = -1, .size = 0, .dsp_slot = -1, .used = 0};
            } else {
                p->t2_fds[i].key_fd = -1;
                p->t2_fds[i].retiring = 1;
                p->t2_unmap_pending = 1;
                pthread_cond_broadcast(&p->cv);
            }
            break;
        }
    }
    pthread_mutex_unlock(&p->mu);
}

// ---------- The figures ----------
void lsfg_npu_pipe_account(lsfg_npu_pipe *p, const lsfg_npu_answer *a, int generated, double join_ms) {
    p->frames++;
    if (!a->ok) { p->fallbacks++; return; }
    p->wait_ms += a->ms[0]; p->in_ms += a->ms[1]; p->run_ms += a->ms[2]; p->out_ms += a->ms[3];
    p->exec_ms[0] += a->done.exec_us[0] / 1e3; p->exec_ms[1] += a->done.exec_us[1] / 1e3;
    p->moved += generated > 0; p->join_ms += join_ms; p->mot_ms += a->mot_ms; p->early += a->early; p->gens += generated;
}
int lsfg_npu_pipe_frames(const lsfg_npu_pipe *p) { return p->frames; }
void lsfg_npu_pipe_log(lsfg_npu_pipe *p, int mode) {
    if (!p->frames) return;
    int g = p->frames - p->fallbacks; double d = g ? g : 1; char late[320] = "";
    if (mode == 6) snprintf(late, sizeof late, "; overlapped, the present waited %.2f ms for the answer of the frame before (the worker %.2f ms of it for the motion area; %d converted early); %d frames generated from the NPU's motion, %.2f a game frame",
                            p->join_ms / d, p->mot_ms / d, p->early, p->gens, (double)p->gens / d);
    say(p, "frame generation: NPU service (mode %d), %d frames (%d without an answer, %d generated from its motion): waited %.2f ms for the GPU, copy in %.2f, service %.2f (alpha and beta %.2f, gamma and delta %.2f), copy out %.2f ms per frame%s",
        mode, p->frames, p->fallbacks, p->moved, p->wait_ms / d, p->in_ms / d, p->run_ms / d, p->exec_ms[0] / d, p->exec_ms[1] / d, p->out_ms / d, late);
    p->frames = p->fallbacks = p->moved = p->early = p->gens = 0;
    p->wait_ms = p->in_ms = p->run_ms = p->exec_ms[0] = p->exec_ms[1] = p->out_ms = p->join_ms = p->mot_ms = 0;
}
