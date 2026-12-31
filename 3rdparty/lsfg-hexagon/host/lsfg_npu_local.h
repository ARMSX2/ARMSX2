// SPDX-License-Identifier: GPL-3.0-or-later

// lsfg_npu_local.h: the NPU frame-generation service (protocol: lsfg_npu.h) as a thread of the app's own process.
// lsfg_npu_local_connect makes a socket pair, serves one end on a detached thread exactly as the external service does in
// its per-frame mode, and returns the other end to the unchanged client (lsfg_npu_open_fd). Nothing here is privileged:
// the app needs the vendor's FastRPC library in its namespace (see lsfg_npu_rpc.h) and the engine's DSP library and
// parameter files in folders it can read.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "lsfg_npu.h"
#include "lsfg_npu_engine.h"
#include "lsfg_npu_rpc.h"
#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *dsp_dir;      // the folder of libthorflow_skel.so. The first session of the process sets ADSP_LIBRARY_PATH and
                              // DSP_LIBRARY_PATH to "<dsp_dir>;/vendor/dsp/cdsp;/vendor/lib/rfsa/adsp;/dsp" (once per process:
                              // a later, different folder is not taken). NULL: the environment is left as it is
    const char *params_dir;   // the folder of frame_params_<W>x<H>.bin
    const char *dll_path;     // NULL (default): only the files in params_dir. Else the user's own frame-generation DLL: a flow size without a
                              // file gets one made from it, on the serving thread, into params_dir (made if it is not there; it must be
                              // private to the app). The first one takes seconds, the next ones use the decoded model kept beside them. Each
                              // DLL has a folder of its own in params_dir, so an updated DLL gets its own files
    int corner;               // the DSP's voltage corner: -1 (default) auto-adapted, or 0 (MAX) .. 6 pinned
    int map_static;           // 1 (default): the shared block is mapped into the DSP session once, not at every call
    int allow_sleep;          // 0 (default): the DSP is held awake between calls
    const lsfg_npu_rpc *rpc;  // NULL (default): lsfg_npu_rpc_get()
    // One line, no newline, from any thread (the serving thread among them). It and log_ctx must stay valid as long as a
    // serving thread may run: its last line ("client gone ...") comes after the client has closed its end.
    void (*log)(void *ctx, const char *line);
    void *log_ctx;
} lsfg_npu_local_config;

void lsfg_npu_local_config_init(lsfg_npu_local_config *c);

// A connected descriptor whose other end is served by a new detached thread (the config is copied), or -1 with errno set.
// The thread prepares the engine when the client's HELLO asks for a size, and ends, with the engine closed and its
// shared memory freed, when the client closes its end. A DSP call that has not returned some seconds after the client
// left is ended by killing this process's DSP session (lsfg_npu_local.c: "A DSP call that does not return"). At most two
// serving threads run at a time (EBUSY). One engine at a time per device: the engine holds the DSP's VTCM from its open
// to its close, so a second one (in this process or another) cannot open until the first is closed.
int lsfg_npu_local_connect(const lsfg_npu_local_config *cfg);

// The client side of a descriptor the caller connected (defined in lsfg_npu_client.c): sends HELLO, takes the
// descriptor over (closed by lsfg_npu_close, or here when NULL is returned).
lsfg_npu *lsfg_npu_open_fd(int fd, uint32_t w, uint32_t h);
// lsfg_npu_local_connect, then lsfg_npu_open_fd: the connector a worker takes (ctx: a const lsfg_npu_local_config *,
// valid for as long as the worker may connect)
lsfg_npu *lsfg_npu_local_open(void *ctx, uint32_t w, uint32_t h);

// Can this process run the engine now, and if not, why. It does the real thing the cheapest way: the transport library,
// an unsigned session on the compute DSP, the engine's handle (the DSP loads its library), the library's word on the DSP
// (HVX, VTCM), close. The caller stops waiting at a deadline while a worker owns cleanup. It normally takes about 100 ms (the DSP
// process may be started): never call it on a UI thread. Neither parameter files nor the DLL are looked at.
typedef enum {
    LSFG_NPU_LOCAL_OK = 0,
    LSFG_NPU_LOCAL_NO_TRANSPORT,    // no FastRPC library in this process (or it lacks a function)
    LSFG_NPU_LOCAL_NO_DSP,          // no compute DSP session (no such DSP, or unsigned sessions refused)
    LSFG_NPU_LOCAL_NO_DSP_LIBRARY,  // the DSP did not find or could not load the engine's library
    LSFG_NPU_LOCAL_DSP_UNSUITABLE,  // the DSP reports no HVX, or less VTCM than the engine holds
    LSFG_NPU_LOCAL_FAILED,          // another failure (rc)
} lsfg_npu_local_state;
typedef struct {
    lsfg_npu_local_state state;
    int rc;                  // the failing step's code (0 when none)
    int have_dsp;            // dsp holds the library's answer
    lsfg_npu_dsp_info dsp;
    char reason[192];        // one line of plain English, for a settings screen
} lsfg_npu_local_status;
int lsfg_npu_local_probe(const lsfg_npu_local_config *cfg, lsfg_npu_local_status *out);   // returns out->state

// Can parameters be made from cfg->dll_path? 1: yes, and the decoded model is kept in params_dir, so that the first game does not
// wait for it. 0: no, with the reason in why (n bytes, may be NULL). No DSP is needed. Seconds the first time, then milliseconds:
// never call it on a UI thread.
int lsfg_npu_local_check_dll(const lsfg_npu_local_config *cfg, char *why, size_t n);

// The service's frame-mode self-test through this module: frames of a moving pattern, plan 1 PRE, 2 FULL or 3 MOTION,
// multiplier 2, 3 or 4 (3 and 4 need the parameter file's timestamp records). The last line is
// "self-test <W>x<H>: ok|FAILED; ...; sums <alpha> <motion>", the same sums as the external service's for the same
// engine and parameter file. report (n bytes, may be NULL) receives every line. 0: ok.
int lsfg_npu_local_selftest(const lsfg_npu_local_config *cfg, uint32_t w, uint32_t h, int runs, int plan, int mult, char *report, size_t n);

#ifdef __cplusplus
}
#endif
