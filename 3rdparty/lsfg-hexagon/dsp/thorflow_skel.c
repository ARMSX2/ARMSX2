// The DSP's end of thorflow.idl, written by hand (host/lsfg_npu_rpc.c is the app's end). The system calls
// thorflow_skel_handle_invoke for every call made on the interface, with the arguments as an array: first the buffers that
// come in, then the ones that go out, then handles. A call's plain numbers and the lengths of its sequences, in the order
// of the interface's arguments, are in the first buffer.
//
// The argument array, the scalars word (method, number of buffers and handles) and the calls that open (method 0) and close
// (method 1) an interface are those of https://github.com/qualcomm/fastrpc (BSD-3-Clause): inc/remote.h, src/mod_table.c.
//
// Nothing is read or written before its length has been checked: a fault here ends the whole DSP process of the app.
#include "thorflow.h"
#include "AEEStdErr.h"
#include <stddef.h>
#include <string.h>

typedef union {
    struct { void *pv; size_t nLen; } buf;
    uint64_t h64;
} remote_arg;
_Static_assert(sizeof(remote_arg) == 2 * sizeof(void *), "an argument is two words");

#define CALL(method, in, out, hin, hout) ((uint32_t)(method) << 24 | (in) << 16 | (out) << 8 | (hin) << 4 | (hout))

// The n numbers of a call's first buffer
static int numbers(const remote_arg *a, int32_t *v, uint32_t n) {
    if (!a->buf.pv || a->buf.nLen < 4 * n) return 0;
    memcpy(v, a->buf.pv, 4 * n);
    return 1;
}
// Does the buffer hold a sequence of n elements of this size?
static int holds(const remote_arg *a, int32_t n, uint32_t size) {
    return n >= 0 && (n == 0 || a->buf.pv) && (uint64_t)n * size <= a->buf.nLen;
}

__attribute__((visibility("default"))) int thorflow_skel_handle_invoke(remote_handle64 h, uint32_t scalars, remote_arg *a) {
    int32_t v[10];
    const uint32_t call = scalars & 0x1fffffffu;   // (without the attributes)
    if (!a && call != CALL(9, 0, 0, 0, 0)) return AEE_EBADPARM;
    switch (call) {
        case CALL(0, 2, 0, 0, 1): {   // open: the length of the name, the name; a handle goes out
            if (!numbers(a, v, 1) || v[0] < 1 || !holds(&a[1], v[0], 1) || ((const char *)a[1].buf.pv)[v[0] - 1]) return AEE_EBADPARM;
            remote_handle64 made = 0;
            const int rc = thorflow_open((const char *)a[1].buf.pv, &made);
            a[2].h64 = made;
            return rc;
        }
        case CALL(1, 0, 0, 1, 0): return thorflow_close(a[0].h64);
        case CALL(2, 1, 1, 0, 0): {   // ping: x -> y
            int y = 0;
            if (!numbers(a, v, 1) || !holds(&a[1], 1, 4)) return AEE_EBADPARM;
            const int rc = thorflow_ping(h, v[0], &y);
            memcpy(a[1].buf.pv, &y, 4);
            return rc;
        }
        case CALL(3, 2, 2, 0, 0):     // bufs: aLen, bLen, touch, resLen | a -> b, res
            if (!numbers(a, v, 4) || !holds(&a[1], v[0], 1) || !holds(&a[2], v[1], 1) || !holds(&a[3], v[3], 8)) return AEE_EBADPARM;
            return thorflow_bufs(h, a[1].buf.pv, v[0], a[2].buf.pv, v[1], v[2], a[3].buf.pv, v[3]);
        case CALL(4, 1, 1, 0, 0):     // fdop: op, slot, fd, len, arg, resLen -> res
            if (!numbers(a, v, 6) || !holds(&a[1], v[5], 8)) return AEE_EBADPARM;
            return thorflow_fdop(h, v[0], v[1], v[2], v[3], v[4], a[1].buf.pv, v[5]);
        case CALL(5, 2, 1, 0, 0):     // bench: id, argsLen, resLen | args -> res
            if (!numbers(a, v, 3) || !holds(&a[1], v[1], 4) || !holds(&a[2], v[2], 8)) return AEE_EBADPARM;
            return thorflow_bench(h, v[0], a[1].buf.pv, v[1], a[2].buf.pv, v[2]);
        case CALL(6, 3, 1, 0, 0):     // eopen: cfgLen, blobLen, infoLen | cfg, blob -> info
            if (!numbers(a, v, 3) || !holds(&a[1], v[0], 4) || !holds(&a[2], v[1], 1) || !holds(&a[3], v[2], 8)) return AEE_EBADPARM;
            return thorflow_eopen(h, a[1].buf.pv, v[0], a[2].buf.pv, v[1], a[3].buf.pv, v[2]);
        case CALL(7, 2, 2, 0, 0):     // erun: inpLen, outpLen, statsLen | inp -> outp, stats
            if (!numbers(a, v, 3) || !holds(&a[1], v[0], 1) || !holds(&a[2], v[1], 1) || !holds(&a[3], v[2], 8)) return AEE_EBADPARM;
            return thorflow_erun(h, a[1].buf.pv, v[0], a[2].buf.pv, v[1], a[3].buf.pv, v[2]);
        case CALL(8, 1, 1, 0, 0):     // erun_fd: in_slot, out_slot, statsLen -> stats
            if (!numbers(a, v, 3) || !holds(&a[1], v[2], 8)) return AEE_EBADPARM;
            return thorflow_erun_fd(h, v[0], v[1], a[1].buf.pv, v[2]);
        case CALL(9, 0, 0, 0, 0): return thorflow_eclose(h);
        case CALL(10, 3, 2, 0, 0):    // frun: inpLen, outpLen, offsLen, part, statsLen | inp, offs -> outp, stats
            if (!numbers(a, v, 5) || !holds(&a[1], v[0], 1) || !holds(&a[2], v[2], 4) || !holds(&a[3], v[1], 1) || !holds(&a[4], v[4], 8)) return AEE_EBADPARM;
            return thorflow_frun(h, a[1].buf.pv, v[0], a[3].buf.pv, v[1], a[2].buf.pv, v[2], v[3], a[4].buf.pv, v[4]);
        case CALL(11, 2, 1, 0, 0):    // frun_fd: in_slot, in_off, in_len, out_slot, out_off, out_len, offsLen, part, statsLen | offs -> stats
            if (!numbers(a, v, 9) || !holds(&a[1], v[6], 4) || !holds(&a[2], v[8], 8)) return AEE_EBADPARM;
            return thorflow_frun_fd(h, v[0], v[1], v[2], v[3], v[4], v[5], a[1].buf.pv, v[6], v[7], a[2].buf.pv, v[8]);
        case CALL(12, 2, 1, 0, 0):    // frame_gen_fd: argsLen, statsLen | args -> stats
            if (!numbers(a, v, 2) || !holds(&a[1], v[0], 4) || !holds(&a[2], v[1], 8)) return AEE_EBADPARM;
            return thorflow_frame_gen_fd(h, a[1].buf.pv, v[0], a[2].buf.pv, v[1]);
    }
    return AEE_EUNSUPPORTED;
}

// The licence line is at the end, so the line numbers this file's logging passes stay as they were.
// SPDX-License-Identifier: GPL-3.0-or-later
