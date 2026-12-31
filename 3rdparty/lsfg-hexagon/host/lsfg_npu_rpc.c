// SPDX-License-Identifier: GPL-3.0-or-later

// lsfg_npu_rpc.c: the FastRPC seam (lsfg_npu_rpc.h). The provider is looked up once per process; the four remote calls are
// marshalled by hand as the interface compiler does for the "thorflow" interface:
//   bench   prim {id, argsLen, resLen}                      args: prim, args (4 x argsLen), res (8 x resLen)        2 in, 1 out
//   eopen   prim {cfgLen, blobLen, infoLen}                 args: prim, cfg (4 x), blob (1 x), info (8 x)           3 in, 1 out
//   eclose  no prim, no arguments                                                                                   0 in, 0 out
//   frun    prim {inpLen, outpLen, offsLen, part, statsLen} args: prim, inp (1 x), offs (4 x), outp (1 x), stats (8 x)  3 in, 2 out
// The scalar block is always the first input buffer; the input buffers come before the output buffers.
#include "lsfg_npu_rpc.h"
#include <stdio.h>
#include <string.h>

#if defined(__ANDROID__) || defined(__linux__)
#define LSFG_NPU_RPC_DLOPEN 1
#include <dlfcn.h>
#include <pthread.h>
#endif

static void reason(char *why, size_t n, const char *text) {
    if (why && n) snprintf(why, n, "%s", text);
}

// ---------- Providers ----------
#if LSFG_NPU_RPC_DLOPEN
// Provider 1: the vendor's library through this process's linker namespace
static pthread_once_t vendor_once = PTHREAD_ONCE_INIT;
static lsfg_npu_rpc vendor;
static int vendor_ok;
static char vendor_error[256];

static void vendor_load(void) {
    void *lib = dlopen("libcdsprpc.so", RTLD_NOW);
    if (!lib) {
        const char *e = dlerror();
        snprintf(vendor_error, sizeof vendor_error, "libcdsprpc.so: %s", e ? e : "not loaded");
        return;
    }
    lsfg_npu_rpc v;
    memset(&v, 0, sizeof v);
    v.name = "libcdsprpc.so";
    // (an object pointer converted to a function pointer: POSIX guarantees it for dlsym)
    v.session_control = (__typeof__(v.session_control))dlsym(lib, "remote_session_control");
    v.handle_open = (__typeof__(v.handle_open))dlsym(lib, "remote_handle64_open");
    v.handle_invoke = (__typeof__(v.handle_invoke))dlsym(lib, "remote_handle64_invoke");
    v.handle_close = (__typeof__(v.handle_close))dlsym(lib, "remote_handle64_close");
    v.handle_control = (__typeof__(v.handle_control))dlsym(lib, "remote_handle64_control");
    v.mem_alloc = (__typeof__(v.mem_alloc))dlsym(lib, "rpcmem_alloc");
    v.mem_free = (__typeof__(v.mem_free))dlsym(lib, "rpcmem_free");
    v.mem_to_fd = (__typeof__(v.mem_to_fd))dlsym(lib, "rpcmem_to_fd");
    v.fastrpc_mmap = (__typeof__(v.fastrpc_mmap))dlsym(lib, "fastrpc_mmap");
    v.fastrpc_munmap = (__typeof__(v.fastrpc_munmap))dlsym(lib, "fastrpc_munmap");
    const char *missing = !v.session_control ? "remote_session_control" : !v.handle_open ? "remote_handle64_open" : !v.handle_invoke ? "remote_handle64_invoke"
                          : !v.handle_close ? "remote_handle64_close" : !v.handle_control ? "remote_handle64_control" : !v.mem_alloc ? "rpcmem_alloc"
                          : !v.mem_free ? "rpcmem_free" : !v.mem_to_fd ? "rpcmem_to_fd" : NULL;
    if (missing) {
        snprintf(vendor_error, sizeof vendor_error, "libcdsprpc.so has no %s", missing);
        dlclose(lib);
        return;
    }
    vendor = v;   // (the library stays loaded for the life of the process)
    vendor_ok = 1;
}

// Provider 2 (a place, not implemented): a descriptor of the DSP device brokered by the vendor's DSP service, for a
// process that the linker namespace does not let load the vendor's library. It would fill the same table with its own
// session, handle and shared-memory functions and be tried here, after provider 1, under its own once-guard.
#endif

const lsfg_npu_rpc *lsfg_npu_rpc_get(char *why, size_t n) {
#if LSFG_NPU_RPC_DLOPEN
    pthread_once(&vendor_once, vendor_load);
    if (vendor_ok) return &vendor;
    reason(why, n, vendor_error);
    return NULL;
#else
    reason(why, n, "FastRPC is not available on this platform");
    return NULL;
#endif
}

// ---------- The marshalling ----------
static void put_buf(lsfg_npu_rpc_arg *a, const void *p, size_t bytes) {
    memset(a, 0, sizeof *a);
    a->buf.pv = (void *)(uintptr_t)p;
    a->buf.nLen = bytes;
}
// A sequence of len elements of `elem` bytes: a negative length, or none at all where there are elements, is refused
static int seq_ok(const void *p, int len) { return len >= 0 && (p || len == 0); }

static void begin(lsfg_npu_rpc_call *c, int method, int in, int out, int nprim, int nargs) {
    memset(c, 0, sizeof *c);
    c->scalars = LSFG_NPU_RPC_SCALARS(0, method, in, out, 0, 0);
    c->nargs = nargs;
    if (nargs) put_buf(&c->arg[0], c->prim, (size_t)nprim * sizeof(uint32_t));
}

int lsfg_npu_rpc_pack_fdop(lsfg_npu_rpc_call *c, int op, int slot, int fd, int len, int arg, int64_t *res, int resLen) {
    if (!c || !seq_ok(res, resLen)) return LSFG_NPU_AEE_EBADPARM;
    begin(c, LSFG_NPU_MID_FDOP, 1, 1, 6, 2);
    c->prim[0] = (uint32_t)op; c->prim[1] = (uint32_t)slot; c->prim[2] = (uint32_t)fd;
    c->prim[3] = (uint32_t)len; c->prim[4] = (uint32_t)arg; c->prim[5] = (uint32_t)resLen;
    put_buf(&c->arg[1], res, 8 * (size_t)resLen);
    return 0;
}

int lsfg_npu_rpc_pack_bench(lsfg_npu_rpc_call *c, int id, const int *args, int argsLen, int64_t *res, int resLen) {
    if (!c || !seq_ok(args, argsLen) || !seq_ok(res, resLen)) return LSFG_NPU_AEE_EBADPARM;
    begin(c, LSFG_NPU_MID_BENCH, 2, 1, 3, 3);
    c->prim[0] = (uint32_t)id; c->prim[1] = (uint32_t)argsLen; c->prim[2] = (uint32_t)resLen;
    put_buf(&c->arg[1], args, 4 * (size_t)argsLen);
    put_buf(&c->arg[2], res, 8 * (size_t)resLen);
    return 0;
}

int lsfg_npu_rpc_pack_eopen(lsfg_npu_rpc_call *c, const int *cfg, int cfgLen, const unsigned char *blob, int blobLen, int64_t *info, int infoLen) {
    if (!c || !seq_ok(cfg, cfgLen) || !seq_ok(blob, blobLen) || !seq_ok(info, infoLen)) return LSFG_NPU_AEE_EBADPARM;
    begin(c, LSFG_NPU_MID_EOPEN, 3, 1, 3, 4);
    c->prim[0] = (uint32_t)cfgLen; c->prim[1] = (uint32_t)blobLen; c->prim[2] = (uint32_t)infoLen;
    put_buf(&c->arg[1], cfg, 4 * (size_t)cfgLen);
    put_buf(&c->arg[2], blob, (size_t)blobLen);
    put_buf(&c->arg[3], info, 8 * (size_t)infoLen);
    return 0;
}

int lsfg_npu_rpc_pack_eclose(lsfg_npu_rpc_call *c) {
    if (!c) return LSFG_NPU_AEE_EBADPARM;
    begin(c, LSFG_NPU_MID_ECLOSE, 0, 0, 0, 0);
    return 0;
}

int lsfg_npu_rpc_pack_frun(lsfg_npu_rpc_call *c, const unsigned char *inp, int inpLen, unsigned char *outp, int outpLen, const int *offs, int offsLen,
                           int part, int64_t *stats, int statsLen) {
    if (!c || !seq_ok(inp, inpLen) || !seq_ok(outp, outpLen) || !seq_ok(offs, offsLen) || !seq_ok(stats, statsLen)) return LSFG_NPU_AEE_EBADPARM;
    begin(c, LSFG_NPU_MID_FRUN, 3, 2, 5, 5);
    c->prim[0] = (uint32_t)inpLen; c->prim[1] = (uint32_t)outpLen; c->prim[2] = (uint32_t)offsLen; c->prim[3] = (uint32_t)part; c->prim[4] = (uint32_t)statsLen;
    put_buf(&c->arg[1], inp, (size_t)inpLen);
    put_buf(&c->arg[2], offs, 4 * (size_t)offsLen);
    put_buf(&c->arg[3], outp, (size_t)outpLen);
    put_buf(&c->arg[4], stats, 8 * (size_t)statsLen);
    return 0;
}

int lsfg_npu_rpc_pack_frun_fd(lsfg_npu_rpc_call *c, int in_slot, int in_off, int in_len, int out_slot, int out_off, int out_len,
                              const int *offs, int offsLen, int part, int64_t *stats, int statsLen) {
    if (!c || !seq_ok(offs, offsLen) || !seq_ok(stats, statsLen)) return LSFG_NPU_AEE_EBADPARM;
    begin(c, LSFG_NPU_MID_FRUN_FD, 2, 1, 9, 3);
    c->prim[0] = (uint32_t)in_slot; c->prim[1] = (uint32_t)in_off; c->prim[2] = (uint32_t)in_len;
    c->prim[3] = (uint32_t)out_slot; c->prim[4] = (uint32_t)out_off; c->prim[5] = (uint32_t)out_len;
    c->prim[6] = (uint32_t)offsLen; c->prim[7] = (uint32_t)part; c->prim[8] = (uint32_t)statsLen;
    put_buf(&c->arg[1], offs, 4 * (size_t)offsLen);
    put_buf(&c->arg[2], stats, 8 * (size_t)statsLen);
    return 0;
}

int lsfg_npu_rpc_pack_frame_gen_fd(lsfg_npu_rpc_call *c, const int *args, int argsLen, int64_t *stats, int statsLen) {
    if (!c || !seq_ok(args, argsLen) || !seq_ok(stats, statsLen)) return LSFG_NPU_AEE_EBADPARM;
    begin(c, LSFG_NPU_MID_FRAME_GEN_FD, 2, 1, 2, 3);
    c->prim[0] = (uint32_t)argsLen; c->prim[1] = (uint32_t)statsLen;
    put_buf(&c->arg[1], args, 4 * (size_t)argsLen);
    put_buf(&c->arg[2], stats, 8 * (size_t)statsLen);
    return 0;
}

int lsfg_npu_rpc_invoke(const lsfg_npu_rpc *p, uint64_t h, lsfg_npu_rpc_call *c) {
    if (!p || !p->handle_invoke || !c) return LSFG_NPU_AEE_EBADPARM;
    return p->handle_invoke(h, c->scalars, c->nargs ? c->arg : NULL);
}

// ---------- The calls ----------
int lsfg_npu_thorflow_open(const lsfg_npu_rpc *p, const char *uri, uint64_t *h) {
    if (!p || !p->handle_open || !uri || !h) return LSFG_NPU_AEE_EBADPARM;
    return p->handle_open(uri, h);
}
int lsfg_npu_thorflow_close(const lsfg_npu_rpc *p, uint64_t h) {
    if (!p || !p->handle_close) return LSFG_NPU_AEE_EBADPARM;
    return p->handle_close(h);
}
int lsfg_npu_thorflow_fdop(const lsfg_npu_rpc *p, uint64_t h, int op, int slot, int fd, int len, int arg, int64_t *res, int resLen) {
    lsfg_npu_rpc_call c;
    int rc = lsfg_npu_rpc_pack_fdop(&c, op, slot, fd, len, arg, res, resLen);
    return rc ? rc : lsfg_npu_rpc_invoke(p, h, &c);
}
int lsfg_npu_thorflow_bench(const lsfg_npu_rpc *p, uint64_t h, int id, const int *args, int argsLen, int64_t *res, int resLen) {
    lsfg_npu_rpc_call c;
    int rc = lsfg_npu_rpc_pack_bench(&c, id, args, argsLen, res, resLen);
    return rc ? rc : lsfg_npu_rpc_invoke(p, h, &c);
}
int lsfg_npu_thorflow_eopen(const lsfg_npu_rpc *p, uint64_t h, const int *cfg, int cfgLen, const unsigned char *blob, int blobLen, int64_t *info, int infoLen) {
    lsfg_npu_rpc_call c;
    int rc = lsfg_npu_rpc_pack_eopen(&c, cfg, cfgLen, blob, blobLen, info, infoLen);
    return rc ? rc : lsfg_npu_rpc_invoke(p, h, &c);
}
int lsfg_npu_thorflow_eclose(const lsfg_npu_rpc *p, uint64_t h) {
    lsfg_npu_rpc_call c;
    int rc = lsfg_npu_rpc_pack_eclose(&c);
    return rc ? rc : lsfg_npu_rpc_invoke(p, h, &c);
}
int lsfg_npu_thorflow_frun(const lsfg_npu_rpc *p, uint64_t h, const unsigned char *inp, int inpLen, unsigned char *outp, int outpLen, const int *offs,
                           int offsLen, int part, int64_t *stats, int statsLen) {
    lsfg_npu_rpc_call c;
    int rc = lsfg_npu_rpc_pack_frun(&c, inp, inpLen, outp, outpLen, offs, offsLen, part, stats, statsLen);
    return rc ? rc : lsfg_npu_rpc_invoke(p, h, &c);
}
int lsfg_npu_thorflow_frun_fd(const lsfg_npu_rpc *p, uint64_t h, int in_slot, int in_off, int in_len, int out_slot, int out_off, int out_len,
                              const int *offs, int offsLen, int part, int64_t *stats, int statsLen) {
    lsfg_npu_rpc_call c;
    int rc = lsfg_npu_rpc_pack_frun_fd(&c, in_slot, in_off, in_len, out_slot, out_off, out_len, offs, offsLen, part, stats, statsLen);
    return rc ? rc : lsfg_npu_rpc_invoke(p, h, &c);
}
int lsfg_npu_thorflow_frame_gen_fd(const lsfg_npu_rpc *p, uint64_t h, const int *args, int argsLen, int64_t *stats, int statsLen) {
    lsfg_npu_rpc_call c;
    int rc = lsfg_npu_rpc_pack_frame_gen_fd(&c, args, argsLen, stats, statsLen);
    return rc ? rc : lsfg_npu_rpc_invoke(p, h, &c);
}
