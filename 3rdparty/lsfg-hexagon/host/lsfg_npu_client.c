// SPDX-License-Identifier: GPL-3.0-or-later

// The client of the NPU service (lsfg_npu.h). Plain sockets and shared memory: no Vulkan, no Qualcomm library
#if defined(__ANDROID__) || defined(__linux__)
#include "lsfg_npu.h"
#include <errno.h>
#include <poll.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <unistd.h>

struct lsfg_npu { int fd, mem_fd, ready; uint32_t w, h, seq, offer_w, offer_h; lsfg_npu_msg lay; uint8_t *mem; };

static uint32_t dim(uint32_t v, int l) { v >>= l; return v ? v : 1; }

// One message, with the descriptor that may ride on it; -1 none yet (or the timeout ran out), -2 the connection is gone
static int take(lsfg_npu *n, lsfg_npu_msg *m, int *rfd, int timeout_ms) {
    struct pollfd p = {n->fd, POLLIN, 0};
    int pr = poll(&p, 1, timeout_ms);
    if (pr == 0) return -1;
    if (pr < 0) return errno == EINTR ? -1 : -2;
    char cbuf[CMSG_SPACE(sizeof(int))];
    struct iovec io = {m, sizeof *m};
    struct msghdr h = {.msg_iov = &io, .msg_iovlen = 1, .msg_control = cbuf, .msg_controllen = sizeof cbuf};
    ssize_t r = recvmsg(n->fd, &h, MSG_DONTWAIT | MSG_CMSG_CLOEXEC);
    if (r < 0) return errno == EAGAIN || errno == EINTR ? -1 : -2;
    *rfd = -1;
    for (struct cmsghdr *c = CMSG_FIRSTHDR(&h); c; c = CMSG_NXTHDR(&h, c))
        for (size_t at = 0; c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_RIGHTS && CMSG_LEN(at + sizeof(int)) <= c->cmsg_len; at += sizeof(int)) {
            int fd; memcpy(&fd, CMSG_DATA(c) + at, sizeof fd);
            if (*rfd < 0) *rfd = fd; else close(fd);   // (one is expected; the padding has room for another)
        }
    if (r != (ssize_t)sizeof *m || m->magic != LSFG_NPU_MAGIC || m->version != LSFG_NPU_VERSION) { if (*rfd >= 0) close(*rfd); *rfd = -1; return -2; }
    return 0;
}

// The service is not trusted with the app's memory: every region must lie inside the block and have the shape this side computes
static int region_ok(const lsfg_npu_region *r, uint64_t mem, uint32_t w, uint32_t h, uint32_t ch, uint32_t bytes) {
    return r->w == w && r->h == h && r->ch == ch && r->bytes == bytes && (uint64_t)r->off + (uint64_t)w * h * ch * bytes <= mem;
}
static int layout_ok(const lsfg_npu *n, const lsfg_npu_msg *m) {
    if (m->w != n->w || m->h != n->h || m->mem_size == 0 || m->mem_size > (64u << 20) || m->nmotion > LSFG_NPU_MOTIONS) return 0;
    uint32_t ow0 = 0, oh0 = 0;
    for (int l = 0; l < LSFG_NPU_LEVELS; l++) {
        uint32_t w = dim(n->w, l), h = dim(n->h, l), ow = ((w + 1) / 2 + 1) / 2, oh = ((h + 1) / 2 + 1) / 2;
        if (!l) { ow0 = ow; oh0 = oh; }
        if (!region_ok(&m->mip[l], m->mem_size, w, h, 1, 1)) return 0;
        for (int k = 0; k < 2; k++) if (!region_ok(&m->alpha[l][k], m->mem_size, ow, oh, 4, 1)) return 0;
    }
    for (int k = 0; k < LSFG_NPU_BETAS; k++) if (!region_ok(&m->beta[k], m->mem_size, dim(ow0, k), dim(oh0, k), 1, 1)) return 0;
    for (uint32_t k = 0; k < m->nmotion; k++) {
        const lsfg_npu_region *r = &m->motion[k];
        if ((r->ch != 2 && r->ch != 4) || !region_ok(r, m->mem_size, ow0, oh0, r->ch, 2) || !memchr(r->name, 0, sizeof r->name)) return 0;
    }
    return 1;
}

int lsfg_npu_ready(lsfg_npu *n) {
    if (n->ready) return n->ready;
    lsfg_npu_msg m; int fd = -1;
    int r = take(n, &m, &fd, 0);
    if (r == -1) return 0;
    if (r == 0 && m.type == LSFG_NPU_READY && fd >= 0 && layout_ok(n, &m)) {
        void *p = mmap(NULL, (size_t)m.mem_size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        if (p != MAP_FAILED) { n->mem = p; n->mem_fd = fd; n->lay = m; return n->ready = 1; }
        close(fd);
    } else if (fd >= 0) close(fd);
    if (r == 0 && m.type == LSFG_NPU_FAIL) { n->offer_w = m.w; n->offer_h = m.h; }   // (refused: what it has instead)
    return n->ready = -1;
}
void lsfg_npu_offer(const lsfg_npu *n, uint32_t *w, uint32_t *h) { *w = n->offer_w; *h = n->offer_h; }

const lsfg_npu_msg *lsfg_npu_layout(const lsfg_npu *n) { return &n->lay; }
uint8_t *lsfg_npu_mem(const lsfg_npu *n) { return n->mem; }
int lsfg_npu_mem_fd(const lsfg_npu *n) { return n ? n->mem_fd : -1; }

int lsfg_npu_send(lsfg_npu *n, uint32_t plan, uint32_t frame) {
    if (n->ready != 1) return 0;
    lsfg_npu_msg m = {.magic = LSFG_NPU_MAGIC, .version = LSFG_NPU_VERSION, .type = LSFG_NPU_RUN, .seq = ++n->seq, .plan = plan, .frame = frame};
    return send(n->fd, &m, sizeof m, MSG_NOSIGNAL | MSG_DONTWAIT) == (ssize_t)sizeof m;
}
int lsfg_npu_send_word(lsfg_npu *n, uint32_t plan, uint32_t frame, uint32_t wait_us, uint32_t idle_us) {
    if (n->ready != 1) return 0;
    lsfg_npu_msg m = {.magic = LSFG_NPU_MAGIC, .version = LSFG_NPU_VERSION, .type = LSFG_NPU_RUN, .seq = ++n->seq, .plan = plan, .frame = frame, .exec_us = {1u + wait_us, 1u + idle_us}};
    return send(n->fd, &m, sizeof m, MSG_NOSIGNAL | MSG_DONTWAIT) == (ssize_t)sizeof m;
}
int lsfg_npu_send_ts(lsfg_npu *n, uint32_t plan, uint32_t frame, uint32_t ts, uint32_t wait_us, uint32_t idle_us) {
    // (a timestamp only to a service that offers them: an older one never reads RUN.status and would compute 1/2)
    if (n->ready != 1 || (ts && !((n->lay.plan >> LSFG_NPU_PLAN_AGAIN) & 1u))) return 0;
    lsfg_npu_msg m = {.magic = LSFG_NPU_MAGIC, .version = LSFG_NPU_VERSION, .type = LSFG_NPU_RUN, .seq = ++n->seq, .plan = plan, .frame = frame, .status = ts,
                      .exec_us = {1u + wait_us, 1u + idle_us}};
    return send(n->fd, &m, sizeof m, MSG_NOSIGNAL | MSG_DONTWAIT) == (ssize_t)sizeof m;
}
int lsfg_npu_recv(lsfg_npu *n, int timeout_ms, lsfg_npu_msg *done) {
    if (n->ready != 1) return 0;
    lsfg_npu_msg m; int fd = -1;
    if (take(n, &m, &fd, timeout_ms)) return 0;   // late is failed: the caller closes, so no stale answer is ever read
    if (fd >= 0) close(fd);
    if (m.type != LSFG_NPU_DONE || m.seq != n->seq) return 0;
    if (done) *done = m;
    return 1;
}
int lsfg_npu_run(lsfg_npu *n, uint32_t plan, uint32_t frame, int timeout_ms, lsfg_npu_msg *done) {
    return lsfg_npu_send(n, plan, frame) && lsfg_npu_recv(n, timeout_ms, done);
}

static int send_fd_msg(int sock, const lsfg_npu_msg *m, int pass_fd) {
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
    return sendmsg(sock, &h, MSG_NOSIGNAL | MSG_DONTWAIT) == (ssize_t)sizeof *m;
}

int lsfg_npu_t2_map(lsfg_npu *n, int fd, size_t size, int timeout_ms) {
    if (!n || n->ready != 1 || fd < 0 || size == 0 || !((n->lay.plan >> LSFG_NPU_PLAN_TIER2) & 1u)) return -1;
    lsfg_npu_msg m = {.magic = LSFG_NPU_MAGIC, .version = LSFG_NPU_VERSION, .type = LSFG_NPU_T2_MAP, .seq = ++n->seq, .mem_size = (uint64_t)size};
    if (!send_fd_msg(n->fd, &m, fd)) return -1;
    lsfg_npu_msg r; int rfd = -1;
    if (take(n, &r, &rfd, timeout_ms)) return -1;
    if (rfd >= 0) close(rfd);
    if (r.seq != n->seq) return -1;
    if (r.type == LSFG_NPU_FAIL) return r.status == LSFG_NPU_FAIL_SESSION_GONE ? -2 : 0;
    if (r.type != LSFG_NPU_DONE || r.status < 1u) return -1;
    return (int)r.status;
}

int lsfg_npu_t2_unmap(lsfg_npu *n, int slot, int timeout_ms) {
    if (!n || n->ready != 1 || slot < 1) return 0;
    lsfg_npu_msg m = {.magic = LSFG_NPU_MAGIC, .version = LSFG_NPU_VERSION, .type = LSFG_NPU_T2_UNMAP, .seq = ++n->seq, .status = (uint32_t)slot};
    if (send(n->fd, &m, sizeof m, MSG_NOSIGNAL | MSG_DONTWAIT) != (ssize_t)sizeof m) return 0;
    lsfg_npu_msg r; int rfd = -1;
    if (take(n, &r, &rfd, timeout_ms)) return 0;
    if (rfd >= 0) close(rfd);
    return r.type == LSFG_NPU_DONE && r.seq == n->seq;
}

int lsfg_npu_t2_send(lsfg_npu *n, uint32_t plan, uint32_t frame, uint32_t ts, const int32_t t2[16], uint32_t wait_us, uint32_t idle_us) {
    if (!n || n->ready != 1 || !t2 || !((n->lay.plan >> LSFG_NPU_PLAN_TIER2) & 1u)) return 0;
    if (ts && !((n->lay.plan >> LSFG_NPU_PLAN_AGAIN) & 1u)) return 0;
    lsfg_npu_msg m = {.magic = LSFG_NPU_MAGIC, .version = LSFG_NPU_VERSION, .type = LSFG_NPU_T2_RUN, .seq = ++n->seq, .plan = plan,
                      .frame = frame, .status = ts, .exec_us = {1u + wait_us, 1u + idle_us}};
    memcpy(m.t2, t2, sizeof m.t2);
    return send(n->fd, &m, sizeof m, MSG_NOSIGNAL | MSG_DONTWAIT) == (ssize_t)sizeof m;
}

int lsfg_npu_bac_t1(lsfg_npu *n, uint32_t img_w, uint32_t img_h, int reset, int timeout_ms, lsfg_npu_msg *done) {
    if (!n || n->ready != 1 || !((n->lay.plan >> LSFG_NPU_PLAN_BACTERIA) & 1u)) return 0;
    lsfg_npu_msg m = {.magic = LSFG_NPU_MAGIC, .version = LSFG_NPU_VERSION, .type = LSFG_NPU_BAC_T1, .seq = ++n->seq,
                      .w = img_w, .h = img_h, .status = reset ? 1u : 0u};
    if (send(n->fd, &m, sizeof m, MSG_NOSIGNAL | MSG_DONTWAIT) != (ssize_t)sizeof m) return -1;
    lsfg_npu_msg r; int rfd = -1;
    if (take(n, &r, &rfd, timeout_ms)) return -1;
    if (rfd >= 0) close(rfd);
    if (r.seq != n->seq) return -1;
    if (r.type == LSFG_NPU_FAIL) return 0;
    if (r.type != LSFG_NPU_DONE) return -1;
    if (done) *done = r;
    return 1;
}

void lsfg_npu_close(lsfg_npu *n) {
    if (!n) return;
    if (n->mem) munmap(n->mem, (size_t)n->lay.mem_size);
    if (n->mem_fd >= 0) close(n->mem_fd);
    if (n->fd >= 0) close(n->fd);
    free(n);
}
#endif

#if defined(__ANDROID__) || defined(__linux__)
// Sends HELLO on fd and takes it over: lsfg_npu_close closes it, and so does a failure here (NULL)
lsfg_npu *lsfg_npu_open_fd(int fd, uint32_t w, uint32_t h) {
    if (fd < 0) return NULL;
    lsfg_npu_msg m = {.magic = LSFG_NPU_MAGIC, .version = LSFG_NPU_VERSION, .type = LSFG_NPU_HELLO, .w = w, .h = h};
    lsfg_npu *n = calloc(1, sizeof *n);
    if (!n || send(fd, &m, sizeof m, MSG_NOSIGNAL | MSG_DONTWAIT) != (ssize_t)sizeof m) { close(fd); free(n); return NULL; }
    n->fd = fd; n->mem_fd = -1; n->w = w; n->h = h;
    return n;
}
#endif
