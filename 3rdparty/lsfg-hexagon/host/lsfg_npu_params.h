/* SPDX-License-Identifier: GPL-3.0-or-later */

/* lsfg_npu_params: the flow engine's parameter blob ("TFP2", one per flow size) made from the user's own
 * Lossless.dll, on the device, in C11 with libc and libm only.
 *
 * It reads the frame-generation shader modules out of the DLL's RCDATA resources (the FP16 twins, resource id + 49),
 * evaluates each pass symbolically into weights, biases and warp coefficients, rounds them to the 8-bit layers and
 * integer parameters the engine's kernels take, and writes the records the engine reads: PASS0 (1, 5), D5 (8),
 * CHAIN (10), ALPHA (32), BETA (33), TSTEP (34). A shader that does not have the expected form is refused with a
 * reason, never guessed at.
 *
 * BUILD WITH -ffp-contract=off (and never -ffast-math): the result is defined bit for bit by IEEE float and double
 * arithmetic in source order, in the default rounding mode, and a fused multiply-add can change it.
 *
 * No global state; every read of the DLL is checked. Decoding needs under 256 KB of stack, and about 37 MB of heap
 * while alpha's rounding is fitted. */
#ifndef LSFG_NPU_PARAMS_H
#define LSFG_NPU_PARAMS_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    LSFG_NPU_PARAMS_OK = 0,
    LSFG_NPU_PARAMS_EARG = 1,        /* a bad argument: a size, a timestamp, a null pointer */
    LSFG_NPU_PARAMS_ENOMEM = 2,      /* out of memory, or a shader too complex */
    LSFG_NPU_PARAMS_EFORMAT = 3,     /* not a PE image with the resources, or not a saved model of this DLL */
    LSFG_NPU_PARAMS_ESHADER = 4,     /* a shader module without the expected form */
    LSFG_NPU_PARAMS_ERANGE = 5       /* a parameter that does not fit the engine's kernels */
};

#define LSFG_NPU_PARAMS_MAX_TS 8

/* Flags. NEAREST: alpha's weights rounded to the nearest step. Without it their rounding directions are fitted on
 * synthetic pictures: a few seconds once per DLL, the same result everywhere, nothing at run time. */
#define LSFG_NPU_PARAMS_NEAREST 1u

typedef struct lsfg_npu_model lsfg_npu_model;

/* Builds the engine's parameter blob for a w x h flow input from the user's own Lossless.dll.
 * ts: n_ts generated-frame timestamps as numerator, denominator pairs, e.g. {1,3, 2,3, 1,4, 3,4}. Each is reduced and
 * must lie in (0, 1) with a denominator below 256 and be exact in the engine's 16-bit steps (1/255 is not); duplicates are dropped and at most 8 may remain. 1/2 needs none (the
 * blob's own parameters are 1/2's), but gets its record when asked for.
 * Sizes: every level and mask of the pyramid must be 1 to 2048 texels, so w and h from 125 to 8192.
 * Returns 0 and a malloc'ed blob, or an error code and a one-line reason in why (which may be NULL). Every call decodes
 * the DLL and fits alpha's rounding again: for more than one size take the two steps below. */
int lsfg_npu_params_build(const void* dll, size_t dll_len, int w, int h, const int* ts, int n_ts,
                          uint8_t** out, size_t* out_len, char* why, size_t why_len);

/* The same in two steps: the DLL decoded once, then each flow size packed (well under a millisecond each). from_dll is
 * decode with no flags. A model may be packed from several threads at once. */
int lsfg_npu_model_from_dll(const void* dll, size_t dll_len, lsfg_npu_model** out, char* why, size_t why_len);
int lsfg_npu_model_decode(const void* dll, size_t dll_len, unsigned flags, lsfg_npu_model** out, char* why, size_t why_len);
int lsfg_npu_model_pack(const lsfg_npu_model* m, int w, int h, const int* ts, int n_ts,
                        uint8_t** out, size_t* out_len, char* why, size_t why_len);
void lsfg_npu_model_free(lsfg_npu_model* m);

/* A decoded model as an opaque blob, to skip the decode at the next start. It derives from the user's DLL: keep it in the
 * app's private files and nowhere else. load refuses one that is damaged, or that another DLL, other flags or another
 * version of this code made. */
int lsfg_npu_model_save(const lsfg_npu_model* m, uint8_t** out, size_t* out_len);
int lsfg_npu_model_load(const void* saved, size_t len, const void* dll, size_t dll_len, unsigned flags,
                        lsfg_npu_model** out, char* why, size_t why_len);

#ifdef __cplusplus
}
#endif

#endif
