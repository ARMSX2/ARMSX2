// SPDX-License-Identifier: GPL-3.0-or-later

// lsfg_npu_rpc.h: the FastRPC seam of the in-process frame-generation engine. Nothing of the vendor's SDK is included or
// linked: the few declarations the engine needs are written out here, and the functions are found at run time.
//
// The numbers below (the argument union, the scalars word, the control request ids and their structures, the rpcmem heap
// and flags, the error codes) are those of the public BSD-3-Clause FastRPC project, github.com/quic/fastrpc: inc/remote.h,
// inc/rpcmem.h and inc/AEEStdErr.h. They are part of the ABI of every vendor build of libcdsprpc.so.
//
// The remote interface is "thorflow" (its methods are the engine's: bench 5, eopen 6, eclose 9, frun 10). The four calls
// the frame pipeline makes are marshalled here by hand, exactly as the interface compiler marshals them, and the
// marshalling is a pure function so that it can be checked without a device.
#pragma once
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

// ---- the FastRPC ABI (LP64)
typedef union {
    struct { void *pv; size_t nLen; } buf;       // a buffer argument (in or out)
    uint32_t h;                                   // a 32-bit remote handle
    uint64_t h64;                                 // a 64-bit remote handle
    struct { int32_t fd; uint32_t offset; } dma;  // a DMA handle
} lsfg_npu_rpc_arg;

// The scalars word of an invocation: attributes, method id, in buffers, out buffers, in handles, out handles
#define LSFG_NPU_RPC_SCALARS(attr, method, in, out, hin, hout) \
    ((((uint32_t)(attr) & 0x7u) << 29) | (((uint32_t)(method) & 0x1fu) << 24) | (((uint32_t)(in) & 0xffu) << 16) | \
     (((uint32_t)(out) & 0xffu) << 8) | (((uint32_t)(hin) & 0x0fu) << 4) | ((uint32_t)(hout) & 0x0fu))

enum { LSFG_NPU_RPC_CDSP = 3 };                         // the compute DSP's domain id
enum { LSFG_NPU_RPC_HANDLE_LATENCY = 1 };               // handle control request: the RPC latency vote
enum { LSFG_NPU_RPC_SESSION_UNSIGNED_MODULE = 2 };      // session control request: run unsigned modules (before the first open)
enum { LSFG_NPU_RPC_SESSION_PROCESS_KILL = 6 };         // session control request: end this process's session on a DSP
typedef struct { int domain; } lsfg_npu_rpc_process_kill;   // (after a call that does not return; every handle must then be closed before a new open)
enum { LSFG_NPU_RPC_PM_QOS = 1, LSFG_NPU_RPC_ADAPTIVE_QOS = 2, LSFG_NPU_RPC_POLL_QOS = 3 };   // latency vote modes
typedef struct { uint32_t enable, latency; } lsfg_npu_rpc_latency;   // enable: a mode above; latency: microseconds
typedef struct { int domain, enable; } lsfg_npu_rpc_unsigned;

enum { LSFG_NPU_RPCMEM_HEAP_SYSTEM = 25 };
#define LSFG_NPU_RPCMEM_DEFAULT_FLAGS 1u
#define LSFG_NPU_RPCMEM_TRY_MAP_STATIC 0x04000000u
enum { LSFG_NPU_FASTRPC_MAP_FD = 2, LSFG_NPU_FASTRPC_MAP_FD_NOMAP = 16 };

// Error codes as the CPU side returns them; a code the DSP returns has LSFG_NPU_AEE_DSP_OFFSET added
enum {
    LSFG_NPU_AEE_EFAILED = 0x01, LSFG_NPU_AEE_ENOMEMORY = 0x02, LSFG_NPU_AEE_EUNABLETOLOAD = 0x06, LSFG_NPU_AEE_EBADPARM = 0x0e,
    LSFG_NPU_AEE_EUNSUPPORTED = 0x14, LSFG_NPU_AEE_ERESOURCENOTFOUND = 0x16, LSFG_NPU_AEE_EINVALIDDEVICE = 0x3b,
    LSFG_NPU_AEE_ENOSUCHMOD = 0x3e, LSFG_NPU_AEE_ENOSUCHDEVICE = 0x43, LSFG_NPU_AEE_ENOSUCHFILE = 0x45,
    LSFG_NPU_AEE_ENOTINITIALIZED = 0x6b, LSFG_NPU_AEE_ECONNREFUSED = 0x72,
};
#define LSFG_NPU_AEE_DSP_OFFSET 0x80000400u
enum { LSFG_NPU_AEE_DEFAULT_PROCESS = 0x180 };   // the default (unsigned) process in the guest OS is not present

// ---- a provider: where the functions come from
typedef struct {
    const char *name;
    int (*session_control)(uint32_t req, void *data, uint32_t len);
    int (*handle_open)(const char *uri, uint64_t *h);
    int (*handle_invoke)(uint64_t h, uint32_t scalars, lsfg_npu_rpc_arg *args);
    int (*handle_close)(uint64_t h);
    int (*handle_control)(uint64_t h, uint32_t req, void *data, uint32_t len);
    void *(*mem_alloc)(int heap, uint32_t flags, int size);
    void (*mem_free)(void *p);
    int (*mem_to_fd)(void *p);
    int (*fastrpc_mmap)(int domain, int fd, void *addr, int offset, size_t length, int flags);
    int (*fastrpc_munmap)(int domain, int fd, void *addr, size_t length);
} lsfg_npu_rpc;

// The provider this process can use, loaded once (thread-safe), or NULL with the reason in why (n bytes, may be NULL).
// Today that is the vendor's library through the app's own linker namespace (dlopen "libcdsprpc.so"; from target SDK 31 the
// manifest must name it: <uses-native-library android:name="libcdsprpc.so" android:required="false"/>).
const lsfg_npu_rpc *lsfg_npu_rpc_get(char *why, size_t n);

// ---- the remote interface
#define LSFG_NPU_THORFLOW_URI "file:///libthorflow_skel.so?thorflow_skel_handle_invoke&_modver=1.0"
#define LSFG_NPU_THORFLOW_URI_CDSP LSFG_NPU_THORFLOW_URI "&_dom=cdsp"
enum {
    LSFG_NPU_MID_FDOP = 4, LSFG_NPU_MID_BENCH = 5, LSFG_NPU_MID_EOPEN = 6, LSFG_NPU_MID_ECLOSE = 9,
    LSFG_NPU_MID_FRUN = 10, LSFG_NPU_MID_FRUN_FD = 11, LSFG_NPU_MID_FRAME_GEN_FD = 12
};

// One marshalled call: prim holds the scalar inputs (lengths and plain ints), arg the argument array (arg[0] points at
// prim, so a call must not be copied or moved between packing and invoking), scalars the word to invoke it with.
typedef struct {
    uint32_t scalars;
    int nargs;                 // 0: the invocation gets no argument array (NULL)
    uint32_t prim[10];
    lsfg_npu_rpc_arg arg[5];
} lsfg_npu_rpc_call;

// The marshalling (pure: nothing is called). 0, or LSFG_NPU_AEE_EBADPARM for a negative length or a NULL buffer with a
// non-zero length.
int lsfg_npu_rpc_pack_fdop(lsfg_npu_rpc_call *c, int op, int slot, int fd, int len, int arg, int64_t *res, int resLen);
int lsfg_npu_rpc_pack_bench(lsfg_npu_rpc_call *c, int id, const int *args, int argsLen, int64_t *res, int resLen);
int lsfg_npu_rpc_pack_eopen(lsfg_npu_rpc_call *c, const int *cfg, int cfgLen, const unsigned char *blob, int blobLen, int64_t *info, int infoLen);
int lsfg_npu_rpc_pack_eclose(lsfg_npu_rpc_call *c);
int lsfg_npu_rpc_pack_frun(lsfg_npu_rpc_call *c, const unsigned char *inp, int inpLen, unsigned char *outp, int outpLen, const int *offs, int offsLen,
                           int part, int64_t *stats, int statsLen);
int lsfg_npu_rpc_pack_frun_fd(lsfg_npu_rpc_call *c, int in_slot, int in_off, int in_len, int out_slot, int out_off, int out_len,
                              const int *offs, int offsLen, int part, int64_t *stats, int statsLen);
int lsfg_npu_rpc_pack_frame_gen_fd(lsfg_npu_rpc_call *c, const int *args, int argsLen, int64_t *stats, int statsLen);
int lsfg_npu_rpc_invoke(const lsfg_npu_rpc *p, uint64_t h, lsfg_npu_rpc_call *c);

// The calls themselves
int lsfg_npu_thorflow_open(const lsfg_npu_rpc *p, const char *uri, uint64_t *h);
int lsfg_npu_thorflow_close(const lsfg_npu_rpc *p, uint64_t h);
int lsfg_npu_thorflow_fdop(const lsfg_npu_rpc *p, uint64_t h, int op, int slot, int fd, int len, int arg, int64_t *res, int resLen);
int lsfg_npu_thorflow_bench(const lsfg_npu_rpc *p, uint64_t h, int id, const int *args, int argsLen, int64_t *res, int resLen);
int lsfg_npu_thorflow_eopen(const lsfg_npu_rpc *p, uint64_t h, const int *cfg, int cfgLen, const unsigned char *blob, int blobLen, int64_t *info, int infoLen);
int lsfg_npu_thorflow_eclose(const lsfg_npu_rpc *p, uint64_t h);
int lsfg_npu_thorflow_frun(const lsfg_npu_rpc *p, uint64_t h, const unsigned char *inp, int inpLen, unsigned char *outp, int outpLen, const int *offs,
                           int offsLen, int part, int64_t *stats, int statsLen);
int lsfg_npu_thorflow_frun_fd(const lsfg_npu_rpc *p, uint64_t h, int in_slot, int in_off, int in_len, int out_slot, int out_off, int out_len,
                              const int *offs, int offsLen, int part, int64_t *stats, int statsLen);
int lsfg_npu_thorflow_frame_gen_fd(const lsfg_npu_rpc *p, uint64_t h, const int *args, int argsLen, int64_t *stats, int statsLen);

#ifdef __cplusplus
}
#endif
