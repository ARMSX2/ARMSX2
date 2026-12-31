// SPDX-License-Identifier: GPL-3.0-or-later

// lsfg_npu_local.c: the service's per-frame mode on a thread of the app (lsfg_npu_local.h). Per client, as the external
// service serves it:
//   HELLO (w, h)   the engine is prepared for that flow size: the shared block (rpcmem; the seven flow inputs from offset 0 in
//                  128-byte slots, then on their own page the three motion images, the fourteen alpha halves and beta's six
//                  masks), the engine opened with the size's parameter file. READY carries the layout and, as SCM_RIGHTS, the
//                  block's descriptor. A size without a parameter file is refused (FAIL 2) with the offer of another
//                  (w, h of the FAIL): of the files in the folder with the asked size's shape (to 1 %), the largest that is no
//                  larger, else the smallest. With a DLL in the configuration the missing file is made from it first. A size outside 256..LSFG_NPU_LOCAL_FLOW_MAX is refused (FAIL 1).
//   RUN            plan PRE, FULL or MOTION: one engine call for the game frame (MOTION leaves alpha and beta unwritten);
//                  with RUN.status a timestamp (x3, x4) when READY offered plan AGAIN. AGAIN: gamma and delta again on the
//                  frame's pair. DONE (history, has_motion, exec_us, status = the timestamp) or FAIL 3.
// The history counts consecutive frames: a frame number that does not follow the last one starts it again (and resets the
// engine's). Any failed call drops it.
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "lsfg_npu_local.h"
#include "lsfg_npu_params.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/eventfd.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

enum { LSFG_NPU_LOCAL_FLOW_MIN = 256 };
enum { LSFG_NPU_LOCAL_FLOW_MAX = 4096 };      // the largest flow size served (a size, not a page)
#define LSFG_NPU_LOCAL_MEM_MAX ((size_t)64 << 20)   // the client refuses a larger block
#define LSFG_NPU_LOCAL_SLOT 128                     // every image starts on a 128-byte boundary
#define LSFG_NPU_LOCAL_ROOM 512                     // bytes past the last input before the page ends (the engine's vector loads)

// ---------- Timestamps: which multipliers a parameter file serves, and what a RUN asks for ----------
enum { TS_MAX_MULT = 8 };
static int ts_valid(uint32_t ts) {
    if (!ts) return 1;
    const uint32_t k = (ts >> 8) & 255u, n = ts & 255u;
    return ts <= 0xffffu && k > 0 && k < n && n <= TS_MAX_MULT;
}
static int ts_half(uint32_t ts) { return 2 * lsfg_npu_ts_num(ts) == lsfg_npu_ts_den(ts); }
// READY.status: bit m when every k / m is 1/2 or has a record; 0 when no multiplier above 2 is served
static uint32_t mult_bits_of(int nts, const int *num, const int *den) {
    uint32_t bits = 0;
    for (uint32_t m = 3; m <= TS_MAX_MULT; m++) {
        int all = 1;
        for (uint32_t k = 1; k < m && all; k++) {
            if (2 * k == m) continue;
            int found = 0;
            for (int i = 0; i < nts && !found; i++) found = den[i] > 0 && num[i] > 0 && (uint64_t)k * (uint32_t)den[i] == (uint64_t)(uint32_t)num[i] * m;
            all = found;
        }
        if (all) bits |= 1u << m;
    }
    return bits ? bits | 1u << 2 : 0;
}
enum run_kind { RUN_REFUSE = 0, RUN_FRAME, RUN_FRAME_TS, RUN_AGAIN_HALF, RUN_AGAIN_TS };
typedef struct { int engine; uint32_t mult_bits; int gen_ready; uint32_t last_frame; } run_state;
static int ts_offered(uint32_t ts, uint32_t mult_bits) {
    if (!ts_valid(ts)) return 0;
    if (!ts || ts_half(ts)) return 1;
    return mult_bits && ((mult_bits >> lsfg_npu_ts_den(ts)) & 1u);
}
static enum run_kind run_kind_of(uint32_t plan, uint32_t frame, uint32_t ts, const run_state *s) {
    if (!ts_valid(ts)) return RUN_REFUSE;
    switch (plan) {
    case LSFG_NPU_PLAN_PRE: return ts ? RUN_REFUSE : RUN_FRAME;
    case LSFG_NPU_PLAN_FULL:
    case LSFG_NPU_PLAN_MOTION:
        if (!ts) return RUN_FRAME;
        if (!s->engine || !s->mult_bits || !ts_offered(ts, s->mult_bits)) return RUN_REFUSE;
        return ts_half(ts) ? RUN_FRAME : RUN_FRAME_TS;
    case LSFG_NPU_PLAN_AGAIN:
        if (!ts || !s->engine || !s->mult_bits || !ts_offered(ts, s->mult_bits)) return RUN_REFUSE;
        if (!s->gen_ready || frame != s->last_frame) return RUN_REFUSE;   // only on the pair the frame call generated for
        return ts_half(ts) ? RUN_AGAIN_HALF : RUN_AGAIN_TS;
    default: return RUN_REFUSE;
    }
}
static void after_frame(run_state *s, uint32_t frame, int ok, int ran) { s->last_frame = frame; s->gen_ready = ok && ran; }
static void after_again(run_state *s, int ok) { if (!ok) s->gen_ready = 0; }

// ---------- The once-set environment ----------
static pthread_mutex_t env_mu = PTHREAD_MUTEX_INITIALIZER;
static int env_done;
static void env_once(const char *dsp_dir) {
    if (!dsp_dir || !*dsp_dir) return;
    pthread_mutex_lock(&env_mu);
    if (!env_done) {
        static const char rest[] = ";/vendor/dsp/cdsp;/vendor/lib/rfsa/adsp;/dsp";
        const size_t n = strlen(dsp_dir) + sizeof rest;
        char *path = malloc(n);
        if (path) {
            snprintf(path, n, "%s%s", dsp_dir, rest);
            if (!setenv("ADSP_LIBRARY_PATH", path, 1) && !setenv("DSP_LIBRARY_PATH", path, 1)) env_done = 1;
            free(path);
        }
    }
    pthread_mutex_unlock(&env_mu);
}

// ---------- One server ----------
typedef struct { size_t off, bytes; uint32_t h, w, ch, bpv; float scale; int32_t zero; char name[12]; } region_t;
typedef struct {
    // the configuration (own copies)
    char *dsp_dir, *params_dir, *dll_path; int corner, map_static, allow_sleep; const lsfg_npu_rpc *rpc;
    lsfg_npu_rpc rpc_copy;                      // optional injected transport; survives worker timeout
    void (*log)(void *ctx, const char *line); void *log_ctx;
    char *report; size_t report_n, report_len;   // the self-test also gathers its lines here
    int sock;                                    // the served end (-1: none)
    char dll_bad[200];                           // why the DLL was refused: not asked again on this connection
    int no_params;                               // the last net_make failed for want of parameters (another size may be offered)
    int keyed;                                   // params_dir is the DLL's own folder inside the one given (dll_dir)
    size_t page;
    // the prepared size
    lsfg_npu_engine *eng; uint8_t *mem; size_t mem_size; int fd;
    int cur_corner, corner_cool, corner_t2_active;
    int slot0_mapped, frun_fd_ok, t2_ok;
    size_t bac_in_off, bac_out_off, bac_in_cap, bac_out_cap;
    int t2_fds[TF_FD_SLOTS];
    region_t mip[LSFG_NPU_LEVELS], alpha[LSFG_NPU_LEVELS][2], beta[LSFG_NPU_BETAS], motion[3]; uint32_t nmotion;
    lsfg_npu_msg lay; uint32_t w, h; int made;
    int counted; unsigned gen;                   // this server's DSP handle is counted (handle_begin), opened after the gen-th kill
    int opening;                                 // its open is the one under way (open_begin to open_done)
    _Atomic long long hello_until;               // HELLO deadline; -1 once the watcher has cancelled this connection
    _Atomic long long busy_ms;                   // when the DSP call under way began (now_ms; 0: none)
    int wake; _Atomic int done;                  // the watchdog's stop signal (an eventfd; -1: no watchdog) and its flag
    int killed, put_off;                         // the watchdog asked for the kill; it put the kill off for an open (its thread only)
    uint32_t history, last_frame;
    uint32_t mult_bits; run_state rs;
    // since the last statistics line
    uint64_t pre_runs; double pre_s, pre_max;
    uint64_t flow_runs; double flow_s, flow_max, flow_dsp_s, frame_s, frame_max;
    uint64_t again_runs; double again_s, again_max;
    double word_wait_ms, word_idle_ms; uint64_t word_n; double word_wait_s, word_idle_s, word_least_ms;
} server;

static double now_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + (double)t.tv_nsec / 1e9; }
static long long now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000 + 1; }   // (never 0)
static void sleep_us(long us) { struct timespec t = {us / 1000000, (us % 1000000) * 1000}; while (nanosleep(&t, &t) && errno == EINTR) {} }

// ---------- A DSP call that does not return ----------
// FastRPC sets no time limit on a call. When one has run LSFG_NPU_LOCAL_STUCK_MS and its client has gone, the serving
// thread's watchdog kills this process's session on the compute DSP (session control PROCESS_KILL, as remote.h of the
// FastRPC project prescribes for "a remote invocation [that] does not return"). Every handle the process holds there is
// dead then, and all of them must be closed before a new one is opened: each server closes its own when it next runs,
// and opens wait for that (LSFG_NPU_LOCAL_REOPEN_WAIT_MS, then they fail). Just before the open itself (the engine has
// read its parameter file by then), under the same lock, a handle counted before a kill is turned away and the open is
// marked as the one under way. Opens go one at a time, and a kill waits for the one under way to return, so that no
// open runs across it. An open that has run LSFG_NPU_LOCAL_OPEN_STUCK_MS is taken for one that does not return: the
// kill goes ahead. If it was held in the unsigned-domain request, its handle is not opened after that (checked again
// under the lock, where the open's clock also starts again for the handle's open); if in the handle's open itself, that
// handle is dead too. A thread suspended for LSFG_NPU_LOCAL_OPEN_STUCK_MS between that last check and the provider's
// open (nothing runs there but the call) cannot be told from an open stuck inside it and is taken the same way: its
// handle may then be opened while the killed session's handles are still being closed. Only holding the kill's lock
// across the provider's open would close that, and a stuck open would then hold every kill off for good. Until such an
// open returns or is killed, other opens fail after their wait. A kill that is refused changes nothing.
#ifndef LSFG_NPU_LOCAL_STUCK_MS
#define LSFG_NPU_LOCAL_STUCK_MS 5000          // a frame call takes milliseconds and the engine's open well under a second
#endif
#ifndef LSFG_NPU_LOCAL_OPEN_STUCK_MS
#define LSFG_NPU_LOCAL_OPEN_STUCK_MS LSFG_NPU_LOCAL_STUCK_MS
#endif
#define LSFG_NPU_LOCAL_REOPEN_WAIT_MS 2000
#define LSFG_NPU_LOCAL_WATCH_MS 200
static pthread_mutex_t kill_mu = PTHREAD_MUTEX_INITIALIZER;
static unsigned kills;          // sessions killed in this process
static int handles;             // compute-DSP handles counted open (from before their open to after their close)
static int stale;               // of those, the ones open at the last kill and not closed yet
static long long open_ms;       // when the open under way began (now_ms; 0: none)
// Counts a handle about to be opened, or 0 when handles from before a kill are still open after the wait
static int handle_begin(unsigned *gen) {
    for (int waited = 0;; waited += 50) {
        pthread_mutex_lock(&kill_mu);
        const int ok = !stale;
        if (ok) { handles++; *gen = kills; }
        pthread_mutex_unlock(&kill_mu);
        if (ok) return 1;
        if (waited >= LSFG_NPU_LOCAL_REOPEN_WAIT_MS) return 0;
        sleep_us(50000);
    }
}
// Called just before the open of the handle counted after the gen-th kill: marks it as the open under way (*opening,
// until open_done). 0: a kill has come since the handle was counted, and the open must not be made; -1: another open
// was still under way after the wait
#ifdef LSFG_NPU_LOCAL_OPEN_WAIT_HOOK
// (a test build names a function here: an open calls it once when it begins to wait for the one under way)
void LSFG_NPU_LOCAL_OPEN_WAIT_HOOK(void);
#endif
static int open_begin(unsigned gen, int *opening) {
    for (int waited = 0;; waited += 50) {
        pthread_mutex_lock(&kill_mu);
        const int r = gen != kills ? 0 : open_ms ? -1 : 1;
        if (r == 1) { open_ms = now_ms(); *opening = 1; }
        pthread_mutex_unlock(&kill_mu);
        if (r != -1 || waited >= LSFG_NPU_LOCAL_REOPEN_WAIT_MS) return r;
#ifdef LSFG_NPU_LOCAL_OPEN_WAIT_HOOK
        if (!waited) LSFG_NPU_LOCAL_OPEN_WAIT_HOOK();
#endif
        sleep_us(50000);
    }
}
// The open marked by open_begin, just before the handle's open: 0 when a kill has come since the handle was counted;
// otherwise its clock starts again, so that a kill falls due only once the handle's open itself has run its limit
static int open_recheck(unsigned gen) {
    pthread_mutex_lock(&kill_mu);
    const int ok = gen == kills;
    if (ok) open_ms = now_ms();
    pthread_mutex_unlock(&kill_mu);
    return ok;
}
// The open marked by open_begin has returned (its handle stays counted until handle_end)
static void open_done(int *opening) {
    pthread_mutex_lock(&kill_mu);
    if (*opening) { open_ms = 0; *opening = 0; }
    pthread_mutex_unlock(&kill_mu);
}
// The handle counted by handle_begin is closed (or was never opened)
static void handle_end(unsigned gen, int *opening) {
    pthread_mutex_lock(&kill_mu);
    if (*opening) { open_ms = 0; *opening = 0; }
    handles--;
    if (gen != kills && stale > 0) stale--;
    pthread_mutex_unlock(&kill_mu);
}
static int handle_dead(unsigned gen) {
    pthread_mutex_lock(&kill_mu);
    const int dead = gen != kills;
    pthread_mutex_unlock(&kill_mu);
    return dead;
}

__attribute__((format(printf, 2, 3))) static void say(server *s, const char *fmt, ...) {
    char line[768];
    va_list ap; va_start(ap, fmt); vsnprintf(line, sizeof line, fmt, ap); va_end(ap);
    if (s->log) s->log(s->log_ctx, line);
    if (s->report && s->report_n) {
        const size_t len = strlen(line);
        if (s->report_len + len + 2 <= s->report_n) {
            memcpy(s->report + s->report_len, line, len);
            s->report_len += len;
            s->report[s->report_len++] = '\n';
            s->report[s->report_len] = 0;
        }
    }
}

static char *dup_or_null(const char *t) { return t ? strdup(t) : NULL; }
// A server with the configuration copied in, or NULL (errno set)
static server *server_new(const lsfg_npu_local_config *c) {
    if (!c || c->corner < -1 || c->corner > 6) { errno = EINVAL; return NULL; }
    const long pg = sysconf(_SC_PAGESIZE);
    if (pg <= 0 || (pg & (pg - 1))) { errno = EINVAL; return NULL; }
    server *s = calloc(1, sizeof *s);
    if (!s) { errno = ENOMEM; return NULL; }
    s->dsp_dir = dup_or_null(c->dsp_dir); s->params_dir = dup_or_null(c->params_dir ? c->params_dir : ".");
    s->dll_path = dup_or_null(c->dll_path);
    if ((c->dsp_dir && !s->dsp_dir) || !s->params_dir || (c->dll_path && !s->dll_path)) { free(s->dsp_dir); free(s->params_dir); free(s->dll_path); free(s); errno = ENOMEM; return NULL; }
    s->corner = c->corner; s->map_static = c->map_static; s->allow_sleep = c->allow_sleep;
    if (c->rpc) { s->rpc_copy = *c->rpc; s->rpc = &s->rpc_copy; }
    s->log = c->log; s->log_ctx = c->log_ctx;
    s->sock = -1; s->fd = -1; s->wake = -1; s->page = (size_t)pg;
    for (int i = 0; i < TF_FD_SLOTS; i++) s->t2_fds[i] = -1;
    s->word_wait_ms = s->word_idle_ms = -1; s->word_least_ms = 1e9;
    return s;
}
// The provider; NULL with a line said when there is none
static const lsfg_npu_rpc *provider(server *s) {
    if (s->rpc) return s->rpc;
    char why[256] = "";
    s->rpc = lsfg_npu_rpc_get(why, sizeof why);
    if (!s->rpc) say(s, "no FastRPC transport in this process: %s", why);
    return s->rpc;
}

static void stats_reset(server *s) {
    s->pre_runs = s->flow_runs = s->again_runs = 0;
    s->pre_s = s->pre_max = s->flow_s = s->flow_max = s->flow_dsp_s = s->frame_s = s->frame_max = s->again_s = s->again_max = 0;
}
// A DSP call under way (the watchdog's clock)
static void call_begin(server *s) { atomic_store(&s->busy_ms, now_ms()); }
static void call_end(server *s) { atomic_store(&s->busy_ms, 0); }
// The prepared size let go: the engine closed, the block freed
static void net_free(server *s) {
    if (s->eng) { call_begin(s); lsfg_npu_engine_close(s->eng); call_end(s); s->eng = NULL; }
    for (int i = 1; i < TF_FD_SLOTS; i++) {
        if (s->t2_fds[i] >= 0) { close(s->t2_fds[i]); s->t2_fds[i] = -1; }
    }
    if (s->mem) s->rpc->mem_free(s->mem);   // (the descriptor is the block's own: freed with it)
    if (s->counted) { handle_end(s->gen, &s->opening); s->counted = 0; }
    s->mem = NULL; s->mem_size = 0; s->fd = -1;
    s->slot0_mapped = s->frun_fd_ok = s->t2_ok = 0;
    s->cur_corner = 0; s->corner_cool = 0; s->corner_t2_active = 0;
    memset(s->mip, 0, sizeof s->mip); memset(s->alpha, 0, sizeof s->alpha); memset(s->beta, 0, sizeof s->beta); memset(s->motion, 0, sizeof s->motion);
    s->nmotion = 0; memset(&s->lay, 0, sizeof s->lay); s->w = s->h = 0; s->made = 0;
    s->history = s->last_frame = 0; s->mult_bits = 0; memset(&s->rs, 0, sizeof s->rs);
    stats_reset(s);
    s->word_wait_ms = s->word_idle_ms = -1; s->word_n = 0; s->word_wait_s = s->word_idle_s = 0; s->word_least_ms = 1e9;
}

static uint32_t lvl(uint32_t v, int l) { v >>= l; return v ? v : 1; }
static size_t round_up(size_t v, size_t a) { return (v + a - 1) / a * a; }
static void shape(region_t *b, const char *name, uint32_t h, uint32_t w, uint32_t ch, uint32_t bpv, float scale, int32_t zero) {
    snprintf(b->name, sizeof b->name, "%s", name);
    b->h = h; b->w = w; b->ch = ch; b->bpv = bpv; b->scale = scale; b->zero = zero;
    b->bytes = (size_t)h * w * ch * bpv;
}
static int region(const region_t *b, lsfg_npu_region *r, uint32_t want_ch, uint32_t want_bytes) {
    memset(r, 0, sizeof *r);
    r->off = (uint32_t)b->off; r->h = b->h; r->w = b->w; r->ch = b->ch; r->bytes = b->bpv; r->scale = b->scale; r->zero = b->zero;
    snprintf(r->name, sizeof r->name, "%s", b->name);
    return (!want_ch || r->ch == want_ch) && r->bytes == want_bytes;
}

// ---------- Parameter files from the user's DLL ----------
#define LSFG_NPU_LOCAL_FILE_MAX ((off_t)64 << 20)
// A whole regular file, or NULL (errno set)
static unsigned char *read_file(const char *path, size_t *len) {
    const int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0) return NULL;
    struct stat st;
    unsigned char *p = NULL;
    if (fstat(fd, &st)) { const int e = errno; close(fd); errno = e; return NULL; }
    if (!S_ISREG(st.st_mode) || st.st_size <= 0 || st.st_size > LSFG_NPU_LOCAL_FILE_MAX) { close(fd); errno = EINVAL; return NULL; }
    const size_t n = (size_t)st.st_size;
    size_t got = 0;
    if ((p = malloc(n)))
        while (got < n) {
            const ssize_t r = read(fd, p + got, n - got);
            if (r < 0 && errno == EINTR) continue;
            if (r <= 0) { if (!r) errno = EIO; break; }
            got += (size_t)r;
        }
    const int e = errno;
    close(fd);
    if (p && got == n) { *len = n; return p; }
    free(p);
    errno = e;
    return NULL;
}
// dir/name written whole or not at all: a temporary file renamed into place. 0 (errno set): not written
static int write_file(const char *dir, const char *name, const void *data, size_t n) {
    char tmp[PATH_MAX], to[PATH_MAX];
    if (snprintf(tmp, sizeof tmp, "%s/new_XXXXXX", dir) >= (int)sizeof tmp || snprintf(to, sizeof to, "%s/%s", dir, name) >= (int)sizeof to) { errno = ENAMETOOLONG; return 0; }
    const int fd = mkostemp(tmp, O_CLOEXEC);
    if (fd < 0) return 0;
    size_t put = 0;
    while (put < n) {
        const ssize_t r = write(fd, (const char *)data + put, n - put);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) break;
        put += (size_t)r;
    }
    int ok = put == n && !fsync(fd);
    int e = errno;
    if (close(fd) && ok) { ok = 0; e = errno; }
    if (ok && rename(tmp, to)) { ok = 0; e = errno; }
    if (!ok) { unlink(tmp); errno = e; }
    return ok;
}
static uint64_t dll_hash(const unsigned char *p, size_t n) {   // FNV-1a
    uint64_t h = 14695981039346656037ull;
    for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 1099511628211ull;
    return h;
}
// A folder per DLL inside base, named by the DLL's contents: what was made from one DLL is never used with another. 0: the reason in why
static int dll_dir(const char *dll_path, const char *base, char *out, size_t n, char *why, size_t wn) {
    size_t len = 0;
    unsigned char *dll = read_file(dll_path, &len);
    if (!dll) { snprintf(why, wn, "the DLL cannot be read (%s)", strerror(errno)); return 0; }
    const uint64_t h = dll_hash(dll, len);
    free(dll);
    if (mkdir(base, 0700) && errno != EEXIST) { snprintf(why, wn, "the parameter folder cannot be made (%s)", strerror(errno)); return 0; }
    if (snprintf(out, n, "%s/%016llx", base, (unsigned long long)h) >= (int)n) { snprintf(why, wn, "the parameter folder's path is too long"); return 0; }
    return 1;
}
// The DLL's decoded model: the one kept in the folder when it is this DLL's, else decoded and kept. NULL with the reason
static lsfg_npu_model *dll_model(const char *dll_path, const char *dir, int *kept, char *why, size_t n) {
    static const char name[] = "lsfg_npu_model.bin";
    lsfg_npu_model *m = NULL;
    *kept = 0;
    // (the folder first: seconds of decoding are not spent on what cannot be written)
    if ((mkdir(dir, 0700) && errno != EEXIST) || access(dir, W_OK | X_OK)) { snprintf(why, n, "the parameter folder cannot be written (%s)", strerror(errno)); return NULL; }
    size_t dll_len = 0, len = 0;
    unsigned char *dll = read_file(dll_path, &dll_len);
    if (!dll) { snprintf(why, n, "the DLL cannot be read (%s)", strerror(errno)); return NULL; }
    // (the folder was named before: what is made from another DLL must not go into it)
    char key[20];
    snprintf(key, sizeof key, "/%016llx", (unsigned long long)dll_hash(dll, dll_len));
    const char *last = strrchr(dir, '/');
    if (!last || strcmp(last, key)) { free(dll); snprintf(why, n, "the DLL was replaced while it was read"); return NULL; }
    char path[PATH_MAX];
    unsigned char *saved = snprintf(path, sizeof path, "%s/%s", dir, name) < (int)sizeof path ? read_file(path, &len) : NULL;
    if (saved && !lsfg_npu_model_load(saved, len, dll, dll_len, 0, &m, why, n)) *kept = 1;
    free(saved);
    if (!m) {
        // the quick decode first: a DLL that is refused is refused in milliseconds, before alpha's rounding is fitted
        lsfg_npu_model *quick = NULL;
        if (!lsfg_npu_model_decode(dll, dll_len, LSFG_NPU_PARAMS_NEAREST, &quick, why, n) && !lsfg_npu_model_decode(dll, dll_len, 0, &m, why, n)) {
            uint8_t *blob = NULL;
            if (!lsfg_npu_model_save(m, &blob, &len)) write_file(dir, name, blob, len);   // (not kept: decoded again next time)
            free(blob);
        }
        lsfg_npu_model_free(quick);
    }
    free(dll);
    return m;
}
// frame_params_<w>x<h>.bin made from the DLL
static int make_params(server *s, uint32_t w, uint32_t h) {
    static const int ts[] = {1, 3, 2, 3, 1, 4, 3, 4};   // x3 and x4
    const double t0 = now_s();
    char why[200] = "";
    int kept = 0, ok = 0;
    if (s->dll_bad[0]) { say(s, "no parameters for a %ux%u flow: %s", w, h, s->dll_bad); return 0; }
    lsfg_npu_model *m = dll_model(s->dll_path, s->params_dir, &kept, why, sizeof why);
    if (!m) {
        if (!why[0]) snprintf(why, sizeof why, "the DLL was refused");
        memcpy(s->dll_bad, why, sizeof s->dll_bad);
    }
    else {
        uint8_t *blob = NULL; size_t len = 0; char name[64];
        snprintf(name, sizeof name, "frame_params_%ux%u.bin", w, h);
        if (!lsfg_npu_model_pack(m, (int)w, (int)h, ts, 4, &blob, &len, why, sizeof why)) {
            ok = write_file(s->params_dir, name, blob, len);
            if (!ok) snprintf(why, sizeof why, "%s cannot be written (%s)", name, strerror(errno));
        }
        free(blob);
        lsfg_npu_model_free(m);
    }
    if (ok) say(s, "parameters for a %ux%u flow made from the DLL in %.0f ms (%s)", w, h, (now_s() - t0) * 1e3, kept ? "its kept model" : "decoded");
    else say(s, "no parameters for a %ux%u flow: %s", w, h, why);
    return ok;
}
int lsfg_npu_local_check_dll(const lsfg_npu_local_config *cfg, char *why, size_t n) {
    char text[200] = "";
    int kept = 0;
    lsfg_npu_model *m = NULL;
    char dir[PATH_MAX];
    if (cfg && cfg->dll_path && cfg->params_dir) { if (dll_dir(cfg->dll_path, cfg->params_dir, dir, sizeof dir, text, sizeof text)) m = dll_model(cfg->dll_path, dir, &kept, text, sizeof text); }
    else snprintf(text, sizeof text, "no DLL or no parameter folder was given");
    const int ok = m != NULL;
    if (why && n) snprintf(why, n, "%s", ok ? "" : text);
    lsfg_npu_model_free(m);
    return ok;
}

// The engine's open, once its parameter file is read and just before its session: admitted (open_begin) and timed from
// there; and once the unsigned process domain is granted, no handle's open if a kill went ahead meanwhile
typedef struct { server *s; int entered, killed; } open_gate;   // entered: open_begin's answer (2: the gate was not reached)
static int net_open_gate(void *ctx, int at) {
    open_gate *g = ctx;
    if (at == LSFG_NPU_ENGINE_GATE_OPEN) {
        g->killed = !open_recheck(g->s->gen);
        return g->killed ? LSFG_NPU_AEE_EFAILED : 0;
    }
    g->entered = open_begin(g->s->gen, &g->s->opening);
    if (g->entered != 1) return LSFG_NPU_AEE_EFAILED;
    call_begin(g->s);
    return 0;
}

// Prepares w x h: the block, the engine, READY's layout
static int net_make(server *s, uint32_t w, uint32_t h) {
    const double t0 = now_s();
    s->w = w; s->h = h; s->no_params = 0;
    if (s->dll_path && !s->keyed) {   // (once per connection: the DLL may have been replaced since the last one)
        char dir[PATH_MAX], why[200] = "";
        char *d = s->dll_bad[0] ? NULL : dll_dir(s->dll_path, s->params_dir, dir, sizeof dir, why, sizeof why) ? strdup(dir) : NULL;
        if (!d) { if (why[0]) snprintf(s->dll_bad, sizeof s->dll_bad, "%s", why); say(s, "no parameters for a %ux%u flow: %s", w, h, s->dll_bad[0] ? s->dll_bad : "out of memory"); s->no_params = 1; return 0; }
        free(s->params_dir); s->params_dir = d; s->keyed = 1;
    }
    char params[PATH_MAX];
    if (snprintf(params, sizeof params, "%s/frame_params_%ux%u.bin", s->params_dir, w, h) >= (int)sizeof params) { say(s, "the parameter folder's path is too long"); return 0; }
    const int have = !access(params, R_OK);
    if (!have && !s->dll_path) { say(s, "no %s: there is nothing for a %ux%u flow", params, w, h); s->no_params = 1; return 0; }
    env_once(s->dsp_dir);   // (before the transport library is loaded: a library may read the path then)
    if (!provider(s)) return 0;
    if (!have) {
        if (!make_params(s, w, h)) { s->no_params = 1; return 0; }
        // (seconds may have passed: a client that left meanwhile must not have the DSP's memory taken for it)
        char b;
        if (s->sock >= 0 && recv(s->sock, &b, 1, MSG_PEEK | MSG_DONTWAIT) == 0) { say(s, "the client left while its parameters were made"); return 0; }
    }
    region_t *all[LSFG_NPU_LEVELS + 3 + 2 * LSFG_NPU_LEVELS + LSFG_NPU_BETAS];
    size_t nall = 0;
    uint32_t ow[LSFG_NPU_LEVELS], oh[LSFG_NPU_LEVELS];
    char nm[12];
    for (int l = 0; l < LSFG_NPU_LEVELS; l++) {
        const uint32_t mw = lvl(w, l), mh = lvl(h, l);
        ow[l] = ((mw + 1) / 2 + 1) / 2; oh[l] = ((mh + 1) / 2 + 1) / 2;
        snprintf(nm, sizeof nm, "mip%d", l);
        shape(&s->mip[l], nm, mh, mw, 1, 1, 1.0f / 255.0f, 0); all[nall++] = &s->mip[l];
    }
    size_t off = 0;
    for (size_t i = 0; i < nall; i++) { all[i]->off = off; off += round_up(all[i]->bytes, LSFG_NPU_LOCAL_SLOT); }
    // The outputs start on their own page (the two regions are mapped separately for every call), and the page the inputs
    // end in has room behind them: the engine's vector loads read up to two vectors past a row's end.
    if (round_up(off, s->page) - off < LSFG_NPU_LOCAL_ROOM) off += s->page;
    off = round_up(off, s->page);
    const size_t first_out = nall;
    static const struct { const char *name; float scale; } outs[3] = {{"g0m", 1.0f / 256.0f}, {"d0o1", 1.0f / 256.0f}, {"d0_o2", 1.0f / 1024.0f}};
    s->nmotion = 0;
    for (int i = 0; i < 3; i++) { shape(&s->motion[s->nmotion], outs[i].name, oh[0], ow[0], 4, 2, outs[i].scale, -32768); all[nall++] = &s->motion[s->nmotion++]; }
    for (int l = 0; l < LSFG_NPU_LEVELS; l++)
        for (int k = 0; k < 2; k++) { snprintf(nm, sizeof nm, "feat%d%s", l, k ? "b" : "a"); shape(&s->alpha[l][k], nm, oh[l], ow[l], 4, 1, 1.0f / 255.0f, 0); all[nall++] = &s->alpha[l][k]; }
    for (int k = 0; k < LSFG_NPU_BETAS; k++) { snprintf(nm, sizeof nm, "beta%d", k); shape(&s->beta[k], nm, lvl(oh[0], k), lvl(ow[0], k), 1, 1, 1.0f / 255.0f, 0); all[nall++] = &s->beta[k]; }
    for (size_t i = first_out; i < nall; i++) { all[i]->off = off; off += round_up(all[i]->bytes, LSFG_NPU_LOCAL_SLOT); }
    // Reserve dedicated page-aligned BacterIA Tier 1 scratch inside slot 0 (1.5 MB input + 0.5 MB w4 output, covers up to 2560x1440).
    off = round_up(off + s->page, s->page);
    s->bac_in_off = off;
    s->bac_in_cap = (size_t)1536 * 1024;
    off += s->bac_in_cap;
    s->bac_out_off = off;
    s->bac_out_cap = (size_t)512 * 1024;
    off += s->bac_out_cap;
    s->mem_size = round_up(off + s->page, s->page);   // (a page past the last output: the engine's vector stores may run past a row's end)
    if (s->mem_size > LSFG_NPU_LOCAL_MEM_MAX) { say(s, "%ux%u needs %zu bytes of shared memory: too much", w, h, s->mem_size); s->mem_size = 0; return 0; }
    if (!handle_begin(&s->gen)) { say(s, "the DSP session killed after a call that did not return still has handles open: %ux%u not prepared", w, h); return 0; }
    s->counted = 1;
    // Omit TRY_MAP_STATIC when fastrpc_mmap is available: persistent slot 0 maps the fd once for the session
    // directly via fastrpc_mmap + HAP_mmap_get (TRY_MAP_STATIC causes fastrpc_mmap to return AEE_EFAILED).
    const int use_static = s->map_static && !(s->rpc->fastrpc_mmap && s->rpc->fastrpc_munmap);
    s->mem = s->rpc->mem_alloc(LSFG_NPU_RPCMEM_HEAP_SYSTEM,
                               LSFG_NPU_RPCMEM_DEFAULT_FLAGS | (use_static ? LSFG_NPU_RPCMEM_TRY_MAP_STATIC : 0u),
                               (int)s->mem_size);
    s->fd = s->mem ? s->rpc->mem_to_fd(s->mem) : -1;
    if (!s->mem || s->fd < 0) { say(s, "rpcmem refused %zu bytes", s->mem_size); if (s->mem) s->rpc->mem_free(s->mem); s->mem = NULL; s->fd = -1; return 0; }
    memset(s->mem, 0, s->mem_size);
    lsfg_npu_engine_options fo;
    lsfg_npu_engine_default_options(&fo);
    fo.threads = 0;      // auto-scale from TFB_INFO hvx128 (up to 6 HVX threads)
    fo.out_f16 = 1;      // convert motion outputs to IEEE FP16 directly on HVX
    s->cur_corner = s->corner >= 0 ? s->corner : 2;   // auto starts at NOM_PLUS (2)
    s->corner_cool = 0; s->corner_t2_active = 0;
    fo.corner = s->cur_corner; fo.allow_sleep = s->allow_sleep;
    fo.sleep_latency = 0; fo.duty_active_ms = 0; fo.duty_period_ms = 0;
    char err[200] = {0};
    open_gate g = {s, 2, 0};
    int rc = lsfg_npu_engine_open_frame_gated(s->rpc, &s->eng, (int)w, (int)h, params, &fo, net_open_gate, &g, err, sizeof err);
    if (g.entered == 1) { call_end(s); open_done(&s->opening); }
    if (g.entered == 0 || g.entered == -1) {
        say(s, g.entered ? "another DSP open is still under way: %ux%u not prepared" : "the DSP session was killed while %ux%u was being prepared: not opened", w, h);
        return 0;
    }
    if (g.killed || (g.entered == 1 && handle_dead(s->gen))) { say(s, "the DSP session was killed while %ux%u was being opened: not opened", w, h); return 0; }
    if (rc) { say(s, "the engine's frame pipeline did not open for %ux%u (%d: %s)", w, h, rc, err); s->eng = NULL; return 0; }
    int fw[7], fh[7], bw[6], bh[6];
    lsfg_npu_engine_sizes(s->eng, fw, fh, bw, bh);
    int fits = 1;
    for (int l = 0; l < LSFG_NPU_LEVELS; l++) fits = fits && (uint32_t)fw[l] == ow[l] && (uint32_t)fh[l] == oh[l];
    for (int k = 0; k < LSFG_NPU_BETAS; k++) fits = fits && (uint32_t)bw[k] == s->beta[k].w && (uint32_t)bh[k] == s->beta[k].h;
    if (!fits) { say(s, "the engine's level sizes for %ux%u are not the protocol's", w, h); return 0; }
    // Persistent rpcmem DMA-BUF slot 0 (only when map_static is enabled) and Tier 2 capability probe.
    s->slot0_mapped = 0; s->frun_fd_ok = 0; s->t2_ok = 0;
    if (lsfg_npu_engine_supports_fd(s->eng)) {
        if (s->map_static) {
            call_begin(s);
            const int mrc = lsfg_npu_engine_fd_map(s->eng, 0, s->fd, s->mem, s->mem_size, NULL, NULL);
            call_end(s);
            if (mrc == 0) { s->slot0_mapped = 1; s->frun_fd_ok = 1; }
        }
        call_begin(s);
        s->t2_ok = lsfg_npu_engine_probe_tier2(s->eng);
        call_end(s);
    }
    lsfg_npu_msg *L = &s->lay;
    memset(L, 0, sizeof *L);
    L->magic = LSFG_NPU_MAGIC; L->version = LSFG_NPU_VERSION; L->type = LSFG_NPU_READY; L->w = w; L->h = h; L->mem_size = s->mem_size;
    L->plan = (1u << LSFG_NPU_PLAN_PRE) | (1u << LSFG_NPU_PLAN_FULL) | (1u << LSFG_NPU_PLAN_MOTION);
    if (lsfg_npu_engine_out_f16(s->eng)) L->plan |= 1u << LSFG_NPU_PLAN_F16;
    if (s->t2_ok) L->plan |= 1u << LSFG_NPU_PLAN_TIER2;
    L->t2[0] = lsfg_npu_engine_threads(s->eng);
    if (s->t2_ok && s->slot0_mapped) {
        L->plan |= 1u << LSFG_NPU_PLAN_BACTERIA;
        L->t2[1] = (int32_t)s->bac_in_off;
        L->t2[2] = (int32_t)s->bac_out_off;
        L->t2[3] = (int32_t)s->bac_in_cap;
    }
    // the other timestamps: offered only when the parameter file has every timestamp of a multiplier above 2
    { int tn[8], td[8]; const int nts = lsfg_npu_engine_timesteps(s->eng, tn, td); s->mult_bits = mult_bits_of(nts, tn, td); }
    if (s->mult_bits) { L->plan |= 1u << LSFG_NPU_PLAN_AGAIN; L->status = s->mult_bits; }
    memset(&s->rs, 0, sizeof s->rs); s->rs.engine = 1; s->rs.mult_bits = s->mult_bits;
    for (int l = 0; l < LSFG_NPU_LEVELS; l++)
        if (!region(&s->mip[l], &L->mip[l], 1, 1) || !region(&s->alpha[l][0], &L->alpha[l][0], 4, 1) || !region(&s->alpha[l][1], &L->alpha[l][1], 4, 1)) return 0;
    for (int k = 0; k < LSFG_NPU_BETAS; k++) if (!region(&s->beta[k], &L->beta[k], 1, 1)) return 0;
    L->nmotion = s->nmotion;
    for (uint32_t m = 0; m < s->nmotion; m++) if (!region(&s->motion[m], &L->motion[m], 0, 2)) return 0;
    if (s->mult_bits)
        say(s, "the parameter file has the timestamps of%s%s%s: a game frame there is the frame call and one more call for each further generated frame",
            (s->mult_bits >> 3) & 1 ? " x3" : "", (s->mult_bits >> 4) & 1 ? " x4" : "", s->mult_bits >> 5 ? " (and higher)" : "");
    say(s, "prepared %ux%u in %.0f ms: %d HVX threads, %u MB VTCM, out_f16 %d, fd_slot0 %d, tier2 %d, %zu bytes shared (rpcmem, mapped %s); corner %d%s, sleep between calls %s",
        w, h, (now_s() - t0) * 1e3, lsfg_npu_engine_threads(s->eng), (unsigned)(lsfg_npu_engine_vtcm_bytes(s->eng) >> 20),
        lsfg_npu_engine_out_f16(s->eng), s->slot0_mapped, s->t2_ok,
        s->mem_size, s->map_static ? "once for the session if FastRPC can" : "by the call", s->cur_corner, s->corner < 0 ? " (auto)" : "",
        s->allow_sleep ? "allowed" : "off");
    s->made = 1;
    return 1;
}

static void adapt_corner(server *s, int is_t2, double frame_ms) {
    if (s->corner >= 0 || !s->eng) return;   // explicit pinned corner
    int want = s->cur_corner;
    if (is_t2 && !s->corner_t2_active) {
        s->corner_t2_active = 1;
        if (want > 1) want = 1;   // Tier 2 starts at TURBO (1)
    }
    if (s->word_wait_ms >= 0 && s->word_idle_ms >= 0) {
        const double left = s->word_wait_ms + s->word_idle_ms;
        if (left < 2.0) {
            s->corner_cool = 0;
            if (want > 0) want = want > 1 ? 1 : 0;   // step up toward TURBO (1) then MAX (0)
        } else if (left > 6.0) {
            s->corner_cool++;
            const int floor_c = s->corner_t2_active ? 1 : 3;
            if (s->corner_cool >= 120 && want < floor_c) { want++; s->corner_cool = 0; }
        } else {
            s->corner_cool = 0;
        }
    } else if (is_t2 && frame_ms > 10.0 && want > 0) {
        s->corner_cool = 0;
        want = 0;
    }
    if (want != s->cur_corner) {
        call_begin(s);
        const int rc = lsfg_npu_engine_set_power(s->eng, want, s->allow_sleep);
        call_end(s);
        if (!rc) { say(s, "DSP corner %d -> %d (auto)", s->cur_corner, want); s->cur_corner = want; }
    }
}

static void span_off(size_t *lo, size_t *hi, int *have, size_t off, size_t bytes) {
    if (!*have || off < *lo) *lo = off;
    if (!*have || off + bytes > *hi) *hi = off + bytes;
    *have = 1;
}

static int run_frame_fd(server *s, int lean, int flags, int gen_only, int64_t *st) {
    size_t ilo = 0, ihi = 0, lo = 0, hi = 0;
    int ihave = 0, ohave = 0;
    int offs[TFR_OFFS_N];
    for (int i = 0; i < TFR_OFFS_N; i++) offs[i] = -1;
    if (!gen_only) {
        for (int l = 0; l < LSFG_NPU_LEVELS; l++) span_off(&ilo, &ihi, &ihave, s->mip[l].off, s->mip[l].bytes);
        for (int l = 0; l < LSFG_NPU_LEVELS; l++) offs[l] = (int)(s->mip[l].off - ilo);
    }
    for (int i = 0; i < 3; i++) span_off(&lo, &hi, &ohave, s->motion[i].off, s->motion[i].bytes);
    if (!lean && !gen_only) {
        for (int l = 0; l < LSFG_NPU_LEVELS; l++) {
            span_off(&lo, &hi, &ohave, s->alpha[l][0].off, s->alpha[l][0].bytes);
            span_off(&lo, &hi, &ohave, s->alpha[l][1].off, s->alpha[l][1].bytes);
        }
        for (int k = 0; k < LSFG_NPU_BETAS; k++) span_off(&lo, &hi, &ohave, s->beta[k].off, s->beta[k].bytes);
    }
    for (int i = 0; i < 3; i++) offs[7 + i] = (int)(s->motion[i].off - lo);
    if (!lean && !gen_only) {
        for (int l = 0; l < LSFG_NPU_LEVELS; l++) {
            offs[10 + 2 * l] = (int)(s->alpha[l][0].off - lo);
            offs[10 + 2 * l + 1] = (int)(s->alpha[l][1].off - lo);
        }
        for (int k = 0; k < LSFG_NPU_BETAS; k++) offs[24 + k] = (int)(s->beta[k].off - lo);
    }
    const int in_slot = gen_only ? -1 : 0;
    const int in_off = gen_only ? 0 : (int)ilo;
    const int in_len = gen_only ? 0 : (int)(ihi - ilo);
    const int out_slot = ohave ? 0 : -1;
    const int out_off = ohave ? (int)lo : 0;
    const int out_len = ohave ? (int)(hi - lo) : 0;
    return lsfg_npu_engine_frame_fd(s->eng, in_slot, in_off, in_len, out_slot, out_off, out_len, offs, flags, st, TFF_ST_N);
}

// One game frame (its flow inputs are in the block); ts: the generated frame's timestamp (0 or 1/2: the plain call)
static int net_run_frame(server *s, uint32_t plan, uint32_t frame, lsfg_npu_msg *d, uint32_t ts) {
    s->history = s->history && frame == s->last_frame + 1 ? (s->history < 1000000 ? s->history + 1 : s->history) : 1;
    s->last_frame = frame;
    const uint8_t *mips[LSFG_NPU_LEVELS]; uint8_t *outs[3]; uint8_t *halves[2 * LSFG_NPU_LEVELS]; uint8_t *masks[LSFG_NPU_BETAS];
    for (int l = 0; l < LSFG_NPU_LEVELS; l++) { mips[l] = s->mem + s->mip[l].off; halves[2 * l] = s->mem + s->alpha[l][0].off; halves[2 * l + 1] = s->mem + s->alpha[l][1].off; }
    for (int i = 0; i < 3; i++) outs[i] = s->mem + s->motion[i].off;
    for (int k = 0; k < LSFG_NPU_BETAS; k++) masks[k] = s->mem + s->beta[k].off;
    const int lean = plan == LSFG_NPU_PLAN_MOTION;
    const int flags = (s->history == 1 ? TFR_RESET : 0) | (plan == LSFG_NPU_PLAN_PRE ? TFR_ALPHA_ONLY : 0);
    int64_t st[TFF_ST_N];
    memset(st, 0, sizeof st);
    const double t0 = now_s();
    call_begin(s);
    int rc = LSFG_NPU_AEE_EUNSUPPORTED;
    if (s->slot0_mapped && s->frun_fd_ok) {
        const int fd_flags = flags | (ts_half(ts) ? 0 : TFR_TS((int)lsfg_npu_ts_num(ts), (int)lsfg_npu_ts_den(ts)));
        rc = run_frame_fd(s, lean, fd_flags, 0, st);
        if (rc == LSFG_NPU_AEE_EUNSUPPORTED) s->frun_fd_ok = 0;
    }
    if (!s->slot0_mapped || !s->frun_fd_ok) {
        rc = ts_half(ts) ? lsfg_npu_engine_frame(s->eng, mips, outs, lean ? NULL : halves, lean ? NULL : masks, flags, st)
                         : lsfg_npu_engine_frame_t(s->eng, mips, outs, lean ? NULL : halves, lean ? NULL : masks, flags, (int)lsfg_npu_ts_num(ts), (int)lsfg_npu_ts_den(ts), st);
    }
    call_end(s);
    const double dt = now_s() - t0;
    after_frame(&s->rs, frame, rc == 0, rc == 0 && st[TFR_ST_RAN]);
    if (rc) { say(s, "the engine's frame pipeline failed (%d)", rc); s->history = 0; return 0; }
    d->status = ts;   // (the timestamp the motion was computed at, as asked: 0 for 1/2)
    // the call's time split as the DSP's own phases split: alpha and beta, then the rest
    const double pre_t = (double)(st[TFR_ST_ALPHA0] + st[TFR_ST_PRE] + st[TFR_ST_POOLS]), tot = (double)st[TFF_ST_TOTAL];
    const double a = tot > 0 && st[TFR_ST_RAN] ? dt * pre_t / tot : dt;
    d->exec_us[0] = a > 0 ? (uint32_t)(a * 1e6) : 0; d->exec_us[1] = dt - a > 0 ? (uint32_t)((dt - a) * 1e6) : 0;
    s->pre_runs++; s->pre_s += a; if (a > s->pre_max) s->pre_max = a;
    if (st[TFR_ST_RAN]) {
        s->flow_runs++; s->flow_s += dt - a; if (dt - a > s->flow_max) s->flow_max = dt - a;
        s->flow_dsp_s += tot / 19.2e6; if (dt > s->frame_max) s->frame_max = dt; s->frame_s += dt;
    }
    d->has_motion = st[TFR_ST_RAN] ? 1 : 0;
    d->history = s->history;
    if (st[TFR_ST_RAN] && s->word_wait_ms >= 0 && s->word_idle_ms >= 0) {
        const double left = s->word_wait_ms + s->word_idle_ms;
        s->word_n++; s->word_wait_s += s->word_wait_ms; s->word_idle_s += s->word_idle_ms; if (left < s->word_least_ms) s->word_least_ms = left;
    }
    if (st[TFR_ST_RAN]) adapt_corner(s, 0, dt * 1e3);
    return 1;
}
// An AGAIN RUN (run_kind_of has checked it): gamma and delta again on the frame call's pair at ts. At 1/2 without a
// timestamp: the parameter file's own values, as every x2 frame
static int net_run_again(server *s, uint32_t ts, lsfg_npu_msg *d) {
    const uint8_t *mips[LSFG_NPU_LEVELS]; uint8_t *outs[3];
    for (int l = 0; l < LSFG_NPU_LEVELS; l++) mips[l] = s->mem + s->mip[l].off;
    for (int i = 0; i < 3; i++) outs[i] = s->mem + s->motion[i].off;
    int64_t st[TFF_ST_N];
    memset(st, 0, sizeof st);
    const double t0 = now_s();
    call_begin(s);
    int rc = LSFG_NPU_AEE_EUNSUPPORTED;
    if (s->slot0_mapped && s->frun_fd_ok) {
        const int fd_flags = TFR_GEN_ONLY | (ts_half(ts) ? 0 : TFR_TS((int)lsfg_npu_ts_num(ts), (int)lsfg_npu_ts_den(ts)));
        rc = run_frame_fd(s, 1, fd_flags, 1, st);
        if (rc == LSFG_NPU_AEE_EUNSUPPORTED) s->frun_fd_ok = 0;
    }
    if (!s->slot0_mapped || !s->frun_fd_ok) {
        rc = ts_half(ts) ? lsfg_npu_engine_frame_n(s->eng, mips, outs, NULL, NULL, TFR_GEN_ONLY, st, TFF_ST_N)
                         : lsfg_npu_engine_generate(s->eng, mips, outs, (int)lsfg_npu_ts_num(ts), (int)lsfg_npu_ts_den(ts), st);
    }
    call_end(s);
    const double dt = now_s() - t0;
    after_again(&s->rs, rc == 0);
    if (rc) { say(s, "the engine's call at timestamp %u/%u failed (%d)", lsfg_npu_ts_num(ts), lsfg_npu_ts_den(ts), rc); s->history = 0; return 0; }
    d->exec_us[0] = 0; d->exec_us[1] = (uint32_t)(dt * 1e6);
    d->has_motion = 1; d->history = s->history; d->status = ts;
    s->again_runs++; s->again_s += dt; if (dt > s->again_max) s->again_max = dt;
    return 1;
}

static int t2_slot_ok(const server *s, int slot) {
    return slot >= 1 && slot < TF_FD_SLOTS && s->t2_fds[slot] >= 0;
}

static int net_run_t2(server *s, const lsfg_npu_msg *m, lsfg_npu_msg *d) {
    if (!s->made || !s->t2_ok || !s->eng) return 0;
    const uint32_t ts = m->status;
    const int again = m->plan == LSFG_NPU_PLAN_AGAIN;
    const enum run_kind kind = run_kind_of(m->plan, m->frame, ts, &s->rs);
    if (kind == RUN_REFUSE) return 0;
    int args[TFG_ARGS_N];
    for (int i = 0; i < TFG_ARGS_N; i++) args[i] = (int)m->t2[i];
    const int prev_slot = args[TFG_ARG_PREV_SLOT];
    const int cur_slot = args[TFG_ARG_CUR_SLOT];
    const int out_slot = args[TFG_ARG_OUT_SLOT];
    const int out_rot = args[TFG_ARG_OUT_ROT];
    const int real_rot_slot = out_rot ? args[TFG_ARG_REAL_ROT_SLOT] : -1;
    if (out_rot != 0 && out_rot != 1 && out_rot != 3) return 0;
    if (prev_slot != -1 && !t2_slot_ok(s, prev_slot)) return 0;
    if (cur_slot != -1 && !t2_slot_ok(s, cur_slot)) return 0;
    if (out_slot != -1 && !t2_slot_ok(s, out_slot)) return 0;
    if (real_rot_slot != -1 && !t2_slot_ok(s, real_rot_slot)) return 0;
    const int req_bits = args[TFG_ARG_FLAGS] & (TFG_DO_MIPMAPS | TFG_DO_GENERATE | TFG_CACHE_INV_CUR | TFG_CACHE_INV_PREV | TFG_CACHE_FLUSH_OUT | TFG_DO_BACTERIA);
    int flags = req_bits;
    if (!again) {
        s->history = s->history && m->frame == s->last_frame + 1 ? (s->history < 1000000 ? s->history + 1 : s->history) : 1;
        s->last_frame = m->frame;
        if (s->history == 1) flags |= TFR_RESET;
        if (s->history < 3 || prev_slot < 0 || out_slot < 0) {
            flags &= ~(TFG_DO_GENERATE | TFG_CACHE_INV_PREV | TFG_CACHE_FLUSH_OUT | TFG_DO_BACTERIA);
            args[TFG_ARG_PREV_SLOT] = -1;
            args[TFG_ARG_OUT_SLOT] = -1;
        }
        if (cur_slot < 0) return 0;
    } else {
        if (prev_slot < 0 || cur_slot < 0 || out_slot < 0) return 0;
        flags = (flags & (TFG_DO_GENERATE | TFG_CACHE_FLUSH_OUT | TFG_DO_BACTERIA)) | TFR_GEN_ONLY | TFG_DO_GENERATE;
        args[TFG_ARG_REAL_ROT_SLOT] = -1;
        args[TFG_ARG_REAL_ROT_STRIDE] = 0;
    }
    if (ts && !ts_half(ts)) flags |= TFR_TS((int)lsfg_npu_ts_num(ts), (int)lsfg_npu_ts_den(ts));
    args[TFG_ARG_FLAGS] = flags;
    int64_t st[TFF_ST_N];
    memset(st, 0, sizeof st);
    const double t0 = now_s();
    call_begin(s);
    const int rc = lsfg_npu_engine_frame_gen_fd(s->eng, args, st, TFF_ST_N);
    call_end(s);
    const double dt = now_s() - t0;
    if (!again) after_frame(&s->rs, m->frame, rc == 0, rc == 0 && st[TFR_ST_RAN]);
    else after_again(&s->rs, rc == 0);
    if (rc) {
        say(s, "the engine's Tier 2 pipeline failed (%d)", rc);
        s->history = 0;
        return 0;
    }
    const double mip_pre = (double)(st[TFG_ST_MIP_TICKS] + st[TFR_ST_ALPHA0] + st[TFR_ST_PRE] + st[TFR_ST_POOLS]);
    const double tot = (double)st[TFF_ST_TOTAL];
    const double a = !again ? (tot > 0 && st[TFR_ST_RAN] ? dt * mip_pre / tot : dt) : 0.0;
    d->exec_us[0] = a > 0 ? (uint32_t)(a * 1e6) : 0;
    d->exec_us[1] = dt - a > 0 ? (uint32_t)((dt - a) * 1e6) : 0;
    d->status = ts;
    d->history = s->history;
    d->has_motion = (st[TFR_ST_RAN] && (flags & TFG_DO_GENERATE)) ? 1 : 0;
    if (!again) {
        s->pre_runs++; s->pre_s += a; if (a > s->pre_max) s->pre_max = a;
        if (st[TFR_ST_RAN]) {
            s->flow_runs++; s->flow_s += dt - a; if (dt - a > s->flow_max) s->flow_max = dt - a;
            s->flow_dsp_s += tot / 19.2e6; if (dt > s->frame_max) s->frame_max = dt; s->frame_s += dt;
            if (s->word_wait_ms >= 0 && s->word_idle_ms >= 0) {
                const double left = s->word_wait_ms + s->word_idle_ms;
                s->word_n++; s->word_wait_s += s->word_wait_ms; s->word_idle_s += s->word_idle_ms;
                if (left < s->word_least_ms) s->word_least_ms = left;
            }
            adapt_corner(s, 1, dt * 1e3);
        }
    } else {
        s->again_runs++; s->again_s += dt; if (dt > s->again_max) s->again_max = dt;
    }
    return 1;
}
static void stats(server *s, const char *what) {
    if (!s->pre_runs) { say(s, "%s", what); return; }
    char eng[256] = "";
    if (s->flow_runs) {
        char word[128] = "";   // the host's word since the last line: its worker's wait for the GPU with the answer in hand, and its idle time
        if (s->word_n)
            snprintf(word, sizeof word, "; the host's worker waited %.2f ms for the GPU and was idle %.2f, %.2f at least together", s->word_wait_s / (double)s->word_n,
                     s->word_idle_s / (double)s->word_n, s->word_least_ms);
        s->word_n = 0; s->word_wait_s = s->word_idle_s = 0; s->word_least_ms = 1e9;
        snprintf(eng, sizeof eng, " (one engine call a frame: mean %.2f ms, worst %.2f, %.2f on the DSP%s)", s->frame_s / (double)s->flow_runs * 1e3, s->frame_max * 1e3,
                 s->flow_dsp_s / (double)s->flow_runs * 1e3, word);
    }
    say(s, "%s after %llu frames: alpha and beta mean %.2f ms, worst %.2f ms; gamma and delta%s %llu times, mean %.2f ms, worst %.2f ms", what, (unsigned long long)s->pre_runs,
        s->pre_s / (double)s->pre_runs * 1e3, s->pre_max * 1e3, eng, (unsigned long long)s->flow_runs, s->flow_runs ? s->flow_s / (double)s->flow_runs * 1e3 : 0.0, s->flow_max * 1e3);
    if (s->again_runs)
        say(s, "%s: and %llu calls at the further timestamps of x3 and x4 (gamma and delta again), mean %.2f ms, worst %.2f ms", what, (unsigned long long)s->again_runs,
            s->again_s / (double)s->again_runs * 1e3, s->again_max * 1e3);
}

// ---------- The socket ----------
static int send_msg(int fd, const lsfg_npu_msg *m, int pass_fd) {
    union { char buf[CMSG_SPACE(sizeof(int))]; struct cmsghdr align; } cbuf;
    memset(&cbuf, 0, sizeof cbuf);
    struct iovec io = {(void *)(uintptr_t)m, sizeof *m};
    struct msghdr h;
    memset(&h, 0, sizeof h);
    h.msg_iov = &io; h.msg_iovlen = 1;
    if (pass_fd >= 0) {
        h.msg_control = cbuf.buf; h.msg_controllen = sizeof cbuf.buf;
        struct cmsghdr *c = CMSG_FIRSTHDR(&h);
        c->cmsg_level = SOL_SOCKET; c->cmsg_type = SCM_RIGHTS; c->cmsg_len = CMSG_LEN(sizeof(int));
        memcpy(CMSG_DATA(c), &pass_fd, sizeof(int));
    }
    return sendmsg(fd, &h, MSG_NOSIGNAL) == (ssize_t)sizeof *m;
}
// ow x oh: with the refusal of a HELLO, the flow size that can be prepared instead (0: none)
static void fail(int fd, uint32_t seq, uint32_t status, uint32_t ow, uint32_t oh) {
    lsfg_npu_msg m;
    memset(&m, 0, sizeof m);
    m.magic = LSFG_NPU_MAGIC; m.version = LSFG_NPU_VERSION; m.type = LSFG_NPU_FAIL; m.seq = seq; m.status = status; m.w = ow; m.h = oh;
    send_msg(fd, &m, -1);
}
// The flow size to offer a client that asked for one there are no parameters for: of the sizes in the folder with the
// asked size's shape (to a hundredth), the largest that is no larger than the one asked for, else the smallest
static void frame_offer(const server *s, uint32_t w, uint32_t h, uint32_t *ow, uint32_t *oh) {
    *ow = *oh = 0;
    if (!w || !h) return;
    DIR *d = opendir(s->params_dir);
    if (!d) return;
    uint64_t best = 0; int best_fits = 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        unsigned fw = 0, fh = 0; char tail[8] = {0};
        if (sscanf(e->d_name, "frame_params_%ux%u.%7s", &fw, &fh, tail) != 3 || strcmp(tail, "bin")) continue;
        if (fw < LSFG_NPU_LOCAL_FLOW_MIN || fh < LSFG_NPU_LOCAL_FLOW_MIN || fw > LSFG_NPU_LOCAL_FLOW_MAX || fh > LSFG_NPU_LOCAL_FLOW_MAX) continue;
        const double sh = ((double)fw * h) / ((double)fh * w);
        if (sh < 0.99 || sh > 1.01) continue;
        const uint64_t area = (uint64_t)fw * fh; const int fits = fw <= w && fh <= h;
        if (!best || (fits && (!best_fits || area > best)) || (!fits && !best_fits && area < best)) { best = area; best_fits = fits; *ow = fw; *oh = fh; }
    }
    closedir(d);
}

static void server_free(server *s) {
    net_free(s);
    if (s->sock >= 0) close(s->sock);
    free(s->dsp_dir); free(s->params_dir); free(s->dll_path); free(s);
}

// The kill (see "A DSP call that does not return") for the call that began at b, in the order remote.h asks for: no
// handle is opened between the kill and the count of those that must be closed first, and none is being opened at the
// kill unless that open has run LSFG_NPU_LOCAL_OPEN_STUCK_MS. Whether that call is still under way is read again under
// the lock (a call that began later has a later time). 1: the kill was asked for (granted or refused); 0: not now, for
// an open under way or because the call has returned. A generation already closed needs no second kill.
static int kill_session(server *s, long long b) {
    lsfg_npu_rpc_process_kill k = {LSFG_NPU_RPC_CDSP};
    pthread_mutex_lock(&kill_mu);
    const long long ms = now_ms() - b;
    if (atomic_load(&s->busy_ms) != b) { pthread_mutex_unlock(&kill_mu); return 0; }
    if (s->gen != kills) { pthread_mutex_unlock(&kill_mu); return 1; }
    if (open_ms && now_ms() - open_ms < LSFG_NPU_LOCAL_OPEN_STUCK_MS) {
        pthread_mutex_unlock(&kill_mu);
        if (!s->put_off) say(s, "a DSP call has not returned in %lld ms and its client has gone: the kill waits for a DSP open under way", ms);
        s->put_off = 1;
        return 0;
    }
    const int rc = s->rpc->session_control(LSFG_NPU_RPC_SESSION_PROCESS_KILL, &k, (uint32_t)sizeof k);
    if (!rc) { kills++; stale = handles; }
    const int n = handles;
    pthread_mutex_unlock(&kill_mu);
    if (rc) say(s, "a DSP call has not returned in %lld ms and its client has gone; the DSP session was not killed (0x%x), so the call keeps its thread", ms, (unsigned)rc);
    else say(s, "a DSP call had not returned in %lld ms and its client had gone: this app's DSP session is killed, %d handle%s to close before the next open", ms, n, n == 1 ? "" : "s");
    return 1;
}
// A serving thread's watchdog: the kill when the call under way is LSFG_NPU_LOCAL_STUCK_MS old and the client has gone
static void *watch(void *arg) {
    server *s = arg;
    int gone = 0;
    while (!atomic_load(&s->done)) {
        struct pollfd p[2] = {{s->wake, POLLIN, 0}, {s->sock, POLLRDHUP, 0}};
        const int r = poll(p, gone ? 1 : 2, LSFG_NPU_LOCAL_WATCH_MS);
        if (r < 0 && errno != EINTR) break;
        if (r > 0 && p[0].revents) break;   // the serving thread is finishing
        if (r > 0 && !gone && (p[1].revents & (POLLRDHUP | POLLHUP | POLLERR))) gone = 1;
        long long until = atomic_load(&s->hello_until);
        if (!gone && until > 0 && now_ms() >= until &&
            atomic_compare_exchange_strong(&s->hello_until, &until, -1)) {
            shutdown(s->sock, SHUT_RDWR);
            gone = 1;
        }
        const long long b = atomic_load(&s->busy_ms), ms = b ? now_ms() - b : 0;
        if (gone && b && !s->killed && ms >= LSFG_NPU_LOCAL_STUCK_MS && kill_session(s, b)) s->killed = 1;
    }
    return NULL;
}

// Serving threads. A DSP call that does not return keeps its thread, its block and the DSP's memory until the watchdog's
// kill, or until the process ends when the kill is refused. So only two are let in, one of which may still be closing
static _Atomic int serving;

static ssize_t recv_msg(int fd, lsfg_npu_msg *m, int *got_fd) {
    union { char buf[CMSG_SPACE(sizeof(int))]; struct cmsghdr align; } cbuf;
    memset(&cbuf, 0, sizeof cbuf);
    struct iovec io = {m, sizeof *m};
    struct msghdr h;
    memset(&h, 0, sizeof h);
    h.msg_iov = &io; h.msg_iovlen = 1;
    h.msg_control = cbuf.buf; h.msg_controllen = sizeof cbuf.buf;
    *got_fd = -1;
    const ssize_t r = recvmsg(fd, &h, MSG_CMSG_CLOEXEC);
    if (r <= 0) return r;
    for (struct cmsghdr *c = CMSG_FIRSTHDR(&h); c; c = CMSG_NXTHDR(&h, c))
        for (size_t at = 0; c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_RIGHTS && CMSG_LEN(at + sizeof(int)) <= c->cmsg_len; at += sizeof(int)) {
            int pfd = -1;
            memcpy(&pfd, CMSG_DATA(c) + at, sizeof pfd);
            if (*got_fd < 0) *got_fd = pfd; else close(pfd);
        }
    return r;
}

static void *serve(void *arg) {
    server *s = arg;
    const int fd = s->sock;
    say(s, "client connected");
    pthread_t w;
    s->wake = eventfd(0, EFD_CLOEXEC);
    const int we = s->wake < 0 ? errno : pthread_create(&w, NULL, watch, s);
    if (we) { say(s, "no watchdog for this client's DSP calls (%s)", strerror(we)); if (s->wake >= 0) close(s->wake); s->wake = -1; }
    for (;;) {
        lsfg_npu_msg m;
        memset(&m, 0, sizeof m);
        int in_fd = -1;
        const ssize_t r = recv_msg(fd, &m, &in_fd);
        if (r < 0 && errno == EINTR) { if (in_fd >= 0) close(in_fd); continue; }
        if (r != (ssize_t)sizeof m || m.magic != LSFG_NPU_MAGIC || m.version != LSFG_NPU_VERSION) {
            if (in_fd >= 0) close(in_fd);
            if (r > 0) say(s, "a message of %zd bytes, version %u: not this protocol (%u)", r, r >= 8 ? m.version : 0, LSFG_NPU_VERSION);
            stats(s, "client gone");
            break;
        }
        if (m.type != LSFG_NPU_T2_MAP && in_fd >= 0) { close(in_fd); in_fd = -1; }
        if (m.type == LSFG_NPU_HELLO) {
            if (m.w < LSFG_NPU_LOCAL_FLOW_MIN || m.h < LSFG_NPU_LOCAL_FLOW_MIN || m.w > LSFG_NPU_LOCAL_FLOW_MAX || m.h > LSFG_NPU_LOCAL_FLOW_MAX) { fail(fd, 0, 1, 0, 0); continue; }
            atomic_store(&s->hello_until, now_ms() + LSFG_NPU_HELLO_TIMEOUT_MS);
            if (s->made && (s->w != m.w || s->h != m.h || (s->counted && handle_dead(s->gen)))) net_free(s);
            if (!s->made && !net_make(s, m.w, m.h)) {
                net_free(s);
                uint32_t ow = 0, oh = 0;
                if (s->no_params) frame_offer(s, m.w, m.h, &ow, &oh);
                if (ow && (ow != m.w || oh != m.h)) say(s, "offered a %ux%u flow instead of %ux%u", ow, oh, m.w, m.h); else ow = oh = 0;
                if (atomic_exchange(&s->hello_until, 0) < 0) break;
                fail(fd, 0, 2, ow, oh);
                continue;
            }
            if (s->counted && handle_dead(s->gen)) {
                net_free(s);
                if (atomic_exchange(&s->hello_until, 0) < 0) break;
                fail(fd, 0, 2, 0, 0);
                continue;
            }
            if (atomic_exchange(&s->hello_until, 0) < 0) break;
            s->history = 0; s->rs.gen_ready = 0;
            if (!send_msg(fd, &s->lay, s->fd)) say(s, "READY not sent: %s", strerror(errno));
        } else if (m.type == LSFG_NPU_RUN) {
            lsfg_npu_msg d;
            memset(&d, 0, sizeof d);
            d.magic = LSFG_NPU_MAGIC; d.version = LSFG_NPU_VERSION; d.type = LSFG_NPU_DONE; d.seq = m.seq;
            // (RUN's exec_us: the client's word about its room, 1 + microseconds each, 0: none. An AGAIN says nothing)
            const int again = m.plan == LSFG_NPU_PLAN_AGAIN;
            if (!again) { s->word_wait_ms = m.exec_us[0] ? (m.exec_us[0] - 1) / 1e3 : -1; s->word_idle_ms = m.exec_us[1] ? (m.exec_us[1] - 1) / 1e3 : -1; }
            // an engine from before a kill is dead: closed now (FAIL 3), and opened again by the next HELLO
            if (s->made && s->counted && handle_dead(s->gen)) { say(s, "the DSP session was killed: the engine is closed until the next HELLO"); net_free(s); }
            // what it asks for, decided before anything changes: a timestamp not offered, an AGAIN on another pair, an unknown plan are refused
            const enum run_kind kind = s->made ? run_kind_of(m.plan, m.frame, m.status, &s->rs) : RUN_REFUSE;
            int ran = 0;
            if (kind == RUN_FRAME || kind == RUN_FRAME_TS) ran = net_run_frame(s, m.plan, m.frame, &d, m.status);
            else if (kind == RUN_AGAIN_HALF || kind == RUN_AGAIN_TS) ran = net_run_again(s, m.status, &d);
            if (!ran) { fail(fd, m.seq, 3, 0, 0); continue; }
            send_msg(fd, &d, -1);
            if (!again && s->pre_runs % 600 == 0) stats(s, "running");
        } else if (m.type == LSFG_NPU_T2_MAP) {
            if (s->made && s->counted && handle_dead(s->gen)) { say(s, "the DSP session was killed: the engine is closed until the next HELLO"); net_free(s); }
            if (!s->made || !s->eng) {
                if (in_fd >= 0) close(in_fd);
                fail(fd, m.seq, LSFG_NPU_FAIL_SESSION_GONE, 0, 0);
                continue;
            }
            int slot = -1;
            if (s->t2_ok && in_fd >= 0 && m.mem_size > 0 && m.mem_size <= ((uint64_t)256 << 20)) {
                for (int i = 1; i < TF_FD_SLOTS; i++) if (s->t2_fds[i] < 0) { slot = i; break; }
            }
            if (slot < 0) {
                if (in_fd >= 0) close(in_fd);
                fail(fd, m.seq, 4, 0, 0);
                continue;
            }
            call_begin(s);
            const int mrc = lsfg_npu_engine_fd_map(s->eng, slot, in_fd, NULL, (size_t)m.mem_size, NULL, NULL);
            call_end(s);
            if (mrc != 0) {
                close(in_fd);
                if (s->counted && handle_dead(s->gen)) {
                    say(s, "the DSP session was killed during Tier 2 fd_map: retiring session");
                    net_free(s);
                    fail(fd, m.seq, LSFG_NPU_FAIL_SESSION_GONE, 0, 0);
                } else {
                    say(s, "Tier 2 fd_map slot %d (%llu bytes) refused (0x%x)", slot, (unsigned long long)m.mem_size, (unsigned)mrc);
                    fail(fd, m.seq, 4, 0, 0);
                }
                continue;
            }
            s->t2_fds[slot] = in_fd;
            lsfg_npu_msg d;
            memset(&d, 0, sizeof d);
            d.magic = LSFG_NPU_MAGIC; d.version = LSFG_NPU_VERSION; d.type = LSFG_NPU_DONE; d.seq = m.seq; d.status = (uint32_t)slot;
            send_msg(fd, &d, -1);
        } else if (m.type == LSFG_NPU_T2_UNMAP) {
            if (s->made && s->counted && handle_dead(s->gen)) { say(s, "the DSP session was killed: the engine is closed until the next HELLO"); net_free(s); }
            const int slot = (int)m.status;
            if (!s->made || !s->eng || slot < 1 || slot >= TF_FD_SLOTS) { fail(fd, m.seq, 4, 0, 0); continue; }
            if (s->t2_fds[slot] >= 0) {
                call_begin(s);
                const int urc = lsfg_npu_engine_fd_unmap(s->eng, slot);
                call_end(s);
                close(s->t2_fds[slot]);
                s->t2_fds[slot] = -1;
                if (urc != 0) {
                    say(s, "Tier 2 fd_unmap slot %d failed (0x%x): retiring session", slot, (unsigned)urc);
                    net_free(s);
                    fail(fd, m.seq, (uint32_t)urc, 0, 0);
                    continue;
                }
            }
            lsfg_npu_msg d;
            memset(&d, 0, sizeof d);
            d.magic = LSFG_NPU_MAGIC; d.version = LSFG_NPU_VERSION; d.type = LSFG_NPU_DONE; d.seq = m.seq;
            send_msg(fd, &d, -1);
        } else if (m.type == LSFG_NPU_T2_RUN) {
            lsfg_npu_msg d;
            memset(&d, 0, sizeof d);
            d.magic = LSFG_NPU_MAGIC; d.version = LSFG_NPU_VERSION; d.type = LSFG_NPU_DONE; d.seq = m.seq;
            const int again = m.plan == LSFG_NPU_PLAN_AGAIN;
            if (!again) { s->word_wait_ms = m.exec_us[0] ? (m.exec_us[0] - 1) / 1e3 : -1; s->word_idle_ms = m.exec_us[1] ? (m.exec_us[1] - 1) / 1e3 : -1; }
            if (s->made && s->counted && handle_dead(s->gen)) { say(s, "the DSP session was killed: the engine is closed until the next HELLO"); net_free(s); }
            if (!net_run_t2(s, &m, &d)) { fail(fd, m.seq, 3, 0, 0); continue; }
            send_msg(fd, &d, -1);
            if (!again && s->pre_runs % 600 == 0) stats(s, "running (Tier 2)");
        } else if (m.type == LSFG_NPU_BAC_T1) {
            if (s->made && s->counted && handle_dead(s->gen)) { say(s, "the DSP session was killed: the engine is closed until the next HELLO"); net_free(s); }
            const uint32_t iw = m.w, ih = m.h;
            const uint32_t qw = iw >> 2, qh = ih >> 2;
            const size_t in_b = (size_t)qw * (size_t)qh * 5u;
            const size_t out_b = (size_t)qw * (size_t)qh;
            if (!s->made || !s->eng || !s->t2_ok || !s->slot0_mapped ||
                iw < 4 || ih < 4 || iw > 8192 || ih > 8192 || (iw & 3u) || (ih & 3u) ||
                in_b > s->bac_in_cap || out_b > s->bac_out_cap) {
                fail(fd, m.seq, 4, 0, 0);
                continue;
            }
            int args[TFG_ARGS_N];
            memset(args, 0, sizeof args);
            args[TFG_ARG_FLAGS] = TFG_BAC_TIER1_ONLY | TFG_CACHE_INV_CUR | (m.status ? TFR_RESET : 0);
            args[TFG_ARG_PREV_SLOT] = -1;
            args[TFG_ARG_CUR_SLOT] = 0;
            args[TFG_ARG_CUR_OFF] = (int)s->bac_in_off;
            args[TFG_ARG_CUR_STRIDE] = (int)(qw * 5u);
            args[TFG_ARG_OUT_SLOT] = 0;
            args[TFG_ARG_OUT_OFF] = (int)s->bac_out_off;
            args[TFG_ARG_OUT_STRIDE] = (int)qw;
            args[TFG_ARG_IMG_W] = (int)iw;
            args[TFG_ARG_IMG_H] = (int)ih;
            int64_t st[TFF_ST_N];
            memset(st, 0, sizeof st);
            const double t0 = now_s();
            call_begin(s);
            const int rc = lsfg_npu_engine_frame_gen_fd(s->eng, args, st, TFF_ST_N);
            call_end(s);
            const double dt = now_s() - t0;
            if (rc) {
                say(s, "BacterIA Tier 1 failed (%d)", rc);
                fail(fd, m.seq, 4, 0, 0);
                continue;
            }
            lsfg_npu_msg d;
            memset(&d, 0, sizeof d);
            d.magic = LSFG_NPU_MAGIC; d.version = LSFG_NPU_VERSION; d.type = LSFG_NPU_DONE; d.seq = m.seq;
            d.exec_us[0] = (uint32_t)(dt * 1e6);
            d.exec_us[1] = (uint32_t)((double)st[TFF_ST_TOTAL] / 19.2);
            send_msg(fd, &d, -1);
        }
    }
    const int had_engine = s->eng != NULL;
    shutdown(s->sock, SHUT_RDWR);   // (closed after the watchdog, which watches it, and which still watches the engine's close)
    net_free(s);
    if (s->wake >= 0) {
        const uint64_t one = 1;
        atomic_store(&s->done, 1);
        (void)!write(s->wake, &one, sizeof one);   // (at once; else at its next look)
        pthread_join(w, NULL);
        close(s->wake); s->wake = -1;
    }
    close(s->sock); s->sock = -1;
    if (had_engine) say(s, "no client: the engine is closed and its power vote dropped until the next one");
    server_free(s);
    atomic_fetch_sub(&serving, 1);
    return NULL;
}

void lsfg_npu_local_config_init(lsfg_npu_local_config *c) {
    memset(c, 0, sizeof *c);
    c->corner = -1; c->map_static = 1; c->allow_sleep = 0;
}

int lsfg_npu_local_connect(const lsfg_npu_local_config *cfg) {
    server *s = server_new(cfg);
    if (!s) return -1;
    int sv[2];
    if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sv)) { const int e = errno; server_free(s); errno = e; return -1; }
    // the client's end does not block, as a connection to the external service does not
    const int fl = fcntl(sv[0], F_GETFL);
    if (fl < 0 || fcntl(sv[0], F_SETFL, fl | O_NONBLOCK)) { const int e = errno; close(sv[0]); close(sv[1]); server_free(s); errno = e; return -1; }
    s->sock = sv[1];
    if (atomic_fetch_add(&serving, 1) >= 2) { atomic_fetch_sub(&serving, 1); close(sv[0]); server_free(s); errno = EBUSY; return -1; }
    pthread_attr_t at;
    pthread_t t;
    int e = pthread_attr_init(&at);
    if (!e) {
        e = pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
        if (!e) e = pthread_create(&t, &at, serve, s);
        pthread_attr_destroy(&at);
    }
    if (e) { atomic_fetch_sub(&serving, 1); close(sv[0]); server_free(s); errno = e; return -1; }
    return sv[0];
}

lsfg_npu *lsfg_npu_local_open(void *ctx, uint32_t w, uint32_t h) {
    const int fd = lsfg_npu_local_connect((const lsfg_npu_local_config *)ctx);
    return fd < 0 ? NULL : lsfg_npu_open_fd(fd, w, h);
}

// ---------- The probe ----------
static int code_of(int rc, int *dsp) {
    const uint32_t u = (uint32_t)rc;
    *dsp = u >= LSFG_NPU_AEE_DSP_OFFSET && u < LSFG_NPU_AEE_DSP_OFFSET + 0x400u;
    return *dsp ? (int)(u - LSFG_NPU_AEE_DSP_OFFSET) : rc;
}
static lsfg_npu_local_state settle(lsfg_npu_local_status *out, lsfg_npu_local_state st, int rc, const char *fmt, ...) __attribute__((format(printf, 4, 5)));
static lsfg_npu_local_state settle(lsfg_npu_local_status *out, lsfg_npu_local_state st, int rc, const char *fmt, ...) {
    out->state = st; out->rc = rc;
    va_list ap; va_start(ap, fmt); vsnprintf(out->reason, sizeof out->reason, fmt, ap); va_end(ap);
    return st;
}

static int probe_once(server *s, lsfg_npu_local_status *out) {
    env_once(s->dsp_dir);   // (before the transport library is loaded: a library may read the path then)
    char why[256] = "";
    const lsfg_npu_rpc *p = s->rpc ? s->rpc : lsfg_npu_rpc_get(why, sizeof why);
    if (!p) return settle(out, LSFG_NPU_LOCAL_NO_TRANSPORT, 0, "No DSP transport in this app (%s).", why);
    // the engine's library where this app keeps it (the DSP reads it from there)
    int lib_here = -1;   // -1: no folder was given
    if (s->dsp_dir && *s->dsp_dir) {
        char path[PATH_MAX];
        lib_here = snprintf(path, sizeof path, "%s/libthorflow_skel.so", s->dsp_dir) < (int)sizeof path && access(path, R_OK) == 0;
        if (!lib_here) return settle(out, LSFG_NPU_LOCAL_NO_DSP_LIBRARY, 0, "The engine's DSP library is not installed.");
    }
    s->rpc = p;
    int opening = 0;
    if (!handle_begin(&s->gen)) return settle(out, LSFG_NPU_LOCAL_FAILED, 0, "The DSP session is still being closed after a call that did not return.");
    const unsigned gen = s->gen;
    const int entered = open_begin(gen, &opening);
    if (entered != 1) {
        handle_end(gen, &opening);
        return settle(out, LSFG_NPU_LOCAL_FAILED, 0, entered ? "Another DSP open is still under way." : "The DSP session is still being closed after a call that did not return.");
    }
    lsfg_npu_rpc_unsigned u = {LSFG_NPU_RPC_CDSP, 1};
    call_begin(s);
    int rc = p->session_control(LSFG_NPU_RPC_SESSION_UNSIGNED_MODULE, &u, (uint32_t)sizeof u);
    call_end(s);
    if (rc) { handle_end(gen, &opening); return settle(out, LSFG_NPU_LOCAL_NO_DSP, rc, "The compute DSP refused an app session (0x%x).", (unsigned)rc); }
    if (!open_recheck(gen)) { handle_end(gen, &opening); return settle(out, LSFG_NPU_LOCAL_FAILED, 0, "The DSP session was killed while it was being opened."); }
    uint64_t h = 0;
    call_begin(s);
    rc = lsfg_npu_thorflow_open(p, LSFG_NPU_THORFLOW_URI_CDSP, &h);
    call_end(s);
    open_done(&opening);
    if (rc) handle_end(gen, &opening);
    if (rc) {
        // Which code means what is read from the published codes, not from every device: the raw code is always in the text.
        // Seen on a device: 0x80000580 (0x180 past the DSP offset: the unsigned process image could not be started for
        // this app, as under an enforcing SELinux policy that keeps apps from reading it) after the session control
        // succeeded. A capability query can still succeed then: only the open shows whether a session is possible.
        int dsp = 0;
        const int c = code_of(rc, &dsp);
        if (dsp && c == LSFG_NPU_AEE_DEFAULT_PROCESS)
            return settle(out, LSFG_NPU_LOCAL_NO_DSP, rc, "This device does not let apps start a DSP session (0x%x).", (unsigned)rc);
        if (c == LSFG_NPU_AEE_EUNABLETOLOAD || c == LSFG_NPU_AEE_ENOSUCHMOD || c == LSFG_NPU_AEE_ENOSUCHFILE || c == LSFG_NPU_AEE_ERESOURCENOTFOUND)
            return settle(out, LSFG_NPU_LOCAL_NO_DSP_LIBRARY, rc, "The DSP library was not found or could not be loaded (0x%x).", (unsigned)rc);
        if (!dsp && (c == LSFG_NPU_AEE_EINVALIDDEVICE || c == LSFG_NPU_AEE_ENOSUCHDEVICE || c == LSFG_NPU_AEE_ECONNREFUSED || c == LSFG_NPU_AEE_ENOTINITIALIZED || c == LSFG_NPU_AEE_EUNSUPPORTED))
            return settle(out, LSFG_NPU_LOCAL_NO_DSP, rc, "No compute DSP answered (0x%x).", (unsigned)rc);
        return settle(out, LSFG_NPU_LOCAL_FAILED, rc, "The DSP refused the session (0x%x).", (unsigned)rc);
    }
    const int invalidated = handle_dead(gen);
    if (!invalidated) {
        call_begin(s);
        rc = lsfg_npu_engine_query_dsp(p, h, &out->dsp);
        call_end(s);
    }
    call_begin(s);
    lsfg_npu_thorflow_close(p, h);
    call_end(s);
    const int dead = handle_dead(gen);
    handle_end(gen, &opening);
    if (invalidated || dead) return settle(out, LSFG_NPU_LOCAL_FAILED, 0, "The DSP session closed during the settings check.");
    if (rc) return settle(out, LSFG_NPU_LOCAL_FAILED, rc, "The engine's DSP library did not answer (0x%x).", (unsigned)rc);
    out->have_dsp = 1;
    // (only "no HVX at all" is refused here: the layout of the units word is known from one DSP, and the engine's open decides the rest)
    if (out->dsp.hvx_units <= 0)
        return settle(out, LSFG_NPU_LOCAL_DSP_UNSUITABLE, 0, "The compute DSP has no vector unit (HVX %lld).", (long long)out->dsp.hvx_units);
    if (out->dsp.vtcm_bytes < LSFG_NPU_ENGINE_VTCM_NEED)
        return settle(out, LSFG_NPU_LOCAL_DSP_UNSUITABLE, 0, "The compute DSP has %lld KB of VTCM; the engine needs %d KB.", (long long)(out->dsp.vtcm_bytes > 0 ? out->dsp.vtcm_bytes / 1024 : 0),
                      LSFG_NPU_ENGINE_VTCM_NEED / 1024);
    return settle(out, LSFG_NPU_LOCAL_OK, 0, "Ready: HVX 0x%llx, %lld MB of VTCM.", (unsigned long long)out->dsp.hvx_units, (long long)(out->dsp.vtcm_bytes >> 20));
}

#ifndef LSFG_NPU_LOCAL_PROBE_TIMEOUT_MS
#define LSFG_NPU_LOCAL_PROBE_TIMEOUT_MS 7000
#endif

static _Atomic int probe_running;

static void *probe_service(void *arg) {
    server *s = arg;
    lsfg_npu_local_status status = {0};
    pthread_t watchdog;
    s->wake = eventfd(0, EFD_CLOEXEC);
    const int error = s->wake < 0 ? errno : pthread_create(&watchdog, NULL, watch, s);
    if (error) {
        settle(&status, LSFG_NPU_LOCAL_FAILED, error, "Could not start the DSP watchdog.");
    } else {
        probe_once(s, &status);
        const uint64_t one = 1;
        atomic_store(&s->done, 1);
        (void)!write(s->wake, &one, sizeof one);
        pthread_join(watchdog, NULL);
    }
    if (s->wake >= 0) close(s->wake);
    const int fd = s->sock;
    s->sock = -1;
    server_free(s);
    atomic_store(&probe_running, 0);
    (void)!send(fd, &status, sizeof status, MSG_NOSIGNAL);
    close(fd);
    return NULL;
}

int lsfg_npu_local_probe(const lsfg_npu_local_config *cfg, lsfg_npu_local_status *out) {
    lsfg_npu_local_status dummy;
    if (!out) out = &dummy;
    memset(out, 0, sizeof *out);
    if (!cfg) return settle(out, LSFG_NPU_LOCAL_FAILED, LSFG_NPU_AEE_EBADPARM, "No configuration was given.");
    if (atomic_exchange(&probe_running, 1))
        return settle(out, LSFG_NPU_LOCAL_FAILED, EBUSY, "The previous DSP settings check is still being closed.");

    lsfg_npu_local_config copy = *cfg;
    copy.log = NULL;
    copy.log_ctx = NULL;
    server *s = server_new(&copy);
    int sv[2];
    if (!s || socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sv)) {
        const int e = errno;
        if (s) server_free(s);
        atomic_store(&probe_running, 0);
        return settle(out, LSFG_NPU_LOCAL_FAILED, e, "Could not start the DSP settings check.");
    }
    s->sock = sv[1];
    pthread_attr_t attr;
    pthread_t worker;
    int error = pthread_attr_init(&attr);
    if (!error) {
        error = pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
        if (!error) error = pthread_create(&worker, &attr, probe_service, s);
        pthread_attr_destroy(&attr);
    }
    if (error) {
        close(sv[0]); server_free(s);
        atomic_store(&probe_running, 0);
        return settle(out, LSFG_NPU_LOCAL_FAILED, error, "Could not start the DSP settings check.");
    }

    const long long deadline = now_ms() + LSFG_NPU_LOCAL_PROBE_TIMEOUT_MS;
    struct pollfd result = {sv[0], POLLIN, 0};
    for (;;) {
        const long long left = deadline - now_ms();
        if (left <= 0) break;
        const int ready = poll(&result, 1, (int)left);
        if (ready < 0 && errno == EINTR) continue;
        if (ready > 0 && (result.revents & POLLIN) && recv(sv[0], out, sizeof *out, MSG_DONTWAIT) == (ssize_t)sizeof *out) {
            close(sv[0]);
            return out->state;
        }
        break;
    }
    close(sv[0]);
    memset(out, 0, sizeof *out);
    return settle(out, LSFG_NPU_LOCAL_FAILED, ETIMEDOUT, "The DSP settings check timed out.");
}

// ---------- The self-test ----------
static void pattern(server *s, uint32_t frame) {   // a textured picture that moves 3 texels a frame at level 0
    for (int l = 0; l < LSFG_NPU_LEVELS; l++) {
        const lsfg_npu_region *r = &s->lay.mip[l];
        uint8_t *p = s->mem + r->off;
        const int shift = (int)(frame * 3) >> l;
        for (uint32_t y = 0; y < r->h; y++)
            for (uint32_t x = 0; x < r->w; x++) {
                const uint32_t u = (x + (uint32_t)shift) << l, v = y << l;
                p[y * r->w + x] = (uint8_t)(((u * 7) ^ (v * 13)) + (u >> 3) * (v >> 4));
            }
    }
}
static uint32_t sum_of(const server *s, const region_t *b) {
    uint32_t v = 0;
    for (size_t i = 0; i < b->bytes; i++) v = v * 31 + s->mem[b->off + i];
    return v;
}

int lsfg_npu_local_selftest(const lsfg_npu_local_config *cfg, uint32_t w, uint32_t h, int runs, int plan, int mult, char *report, size_t n) {
    if (report && n) report[0] = 0;
    server *s = server_new(cfg);
    if (!s) {
        if (report && n) snprintf(report, n, "self-test: the configuration is not usable (%s)\n", strerror(errno));
        return 2;
    }
    s->report = report; s->report_n = report ? n : 0;
    if (w < LSFG_NPU_LOCAL_FLOW_MIN || h < LSFG_NPU_LOCAL_FLOW_MIN || w > LSFG_NPU_LOCAL_FLOW_MAX || h > LSFG_NPU_LOCAL_FLOW_MAX) { say(s, "%ux%u is not a flow size this service takes", w, h); server_free(s); return 2; }
    if (plan != LSFG_NPU_PLAN_FULL && plan != LSFG_NPU_PLAN_MOTION && plan != LSFG_NPU_PLAN_PRE) { say(s, "the plan is 1, 2 or 3"); server_free(s); return 2; }
    if (mult < 2 || mult > 4 || (mult > 2 && plan == LSFG_NPU_PLAN_PRE) || runs < 0) { say(s, "the multiplier is 2, 3 or 4 (3 and 4 with a plan that generates), the runs 0 or more"); server_free(s); return 2; }
    if (!net_make(s, w, h)) { server_free(s); return 1; }
    if (mult != 2 && !((s->mult_bits >> mult) & 1)) {
        say(s, "x%d: the parameter file for %ux%u has not the timestamps of x%d", mult, w, h, mult);
        server_free(s);
        return 1;
    }
    const uint32_t ts1 = mult > 2 ? LSFG_NPU_TS(1, mult) : 0;
    uint32_t tsums[4]; int ntsums = 0;   // the last frame's gamma motion sum after each timestamp
    int ok = 1; double best[2] = {1e9, 1e9}, sum[2] = {0, 0}; int cnt[2] = {0, 0};
    for (int i = 0; i < runs && ok; i++) {
        pattern(s, (uint32_t)i);
        lsfg_npu_msg d;
        memset(&d, 0, sizeof d);
        ok = net_run_frame(s, (uint32_t)plan, (uint32_t)i, &d, ts1);
        if (ok && mult > 2) {
            ntsums = 0;
            if (d.has_motion) {
                tsums[ntsums++] = s->nmotion ? sum_of(s, &s->motion[0]) : 0;
                for (int k = 2; k < mult && ok; k++) {
                    lsfg_npu_msg a;
                    memset(&a, 0, sizeof a);
                    ok = net_run_again(s, LSFG_NPU_TS(k, mult), &a);
                    if (ok) { d.exec_us[1] += a.exec_us[1]; tsums[ntsums++] = s->nmotion ? sum_of(s, &s->motion[0]) : 0; }
                }
            }
        }
        if (i >= 10)
            for (int k = 0; k < 2; k++)
                if (k == 0 || d.has_motion) { sum[k] += d.exec_us[k]; cnt[k]++; if (d.exec_us[k] < best[k]) best[k] = d.exec_us[k]; }
        sleep_us(2000);   // the gap a game leaves before the next frame
    }
    if (mult > 2) {
        char line[64] = "", b[16];
        for (int k = 0; k < ntsums; k++) { snprintf(b, sizeof b, " %08x", tsums[k]); strncat(line, b, sizeof line - strlen(line) - 1); }
        if (ntsums != mult - 1) ok = 0;
        say(s, "x%d: %llu calls at the further timestamps, mean %.2f ms, worst %.2f ms; the last frame's gamma motion sums, one a timestamp:%s%s", mult,
            (unsigned long long)s->again_runs, s->again_runs ? s->again_s / (double)s->again_runs * 1e3 : 0.0, s->again_max * 1e3, line, ntsums == mult - 1 ? "" : " (NOT one a timestamp)");
    }
    const uint32_t sa = sum_of(s, &s->alpha[0][0]), sm = s->nmotion ? sum_of(s, &s->motion[0]) : 0;
    if (s->frame_s > 0)
        say(s, "frame pipeline (plan %d): the whole frame in one call, mean %.2f ms, worst %.2f ms over %llu frames (%.2f ms of it on the DSP)", plan, s->frame_s / (double)s->flow_runs * 1e3,
            s->frame_max * 1e3, (unsigned long long)s->flow_runs, s->flow_dsp_s / (double)s->flow_runs * 1e3);
    say(s, "self-test %ux%u: %s; alpha and beta mean %.2f ms, best %.2f, worst %.2f over %d frames; gamma and delta mean %.2f ms, best %.2f, worst %.2f over %d; sums %08x %08x", w, h,
        ok ? "ok" : "FAILED", cnt[0] ? sum[0] / cnt[0] / 1e3 : 0.0, best[0] / 1e3, s->pre_max * 1e3, cnt[0], cnt[1] ? sum[1] / cnt[1] / 1e3 : 0.0, cnt[1] ? best[1] / 1e3 : 0.0,
        s->flow_max * 1e3, cnt[1], sa, sm);
    server_free(s);
    return ok ? 0 : 1;
}
