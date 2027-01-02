// SPDX-License-Identifier: GPL-3.0-or-later
// Parameter structs and row functions of the engine's kernels. add yours here (one struct
// and one tf_rows_fn per kernel, implementation in tf_k_<name>.cpp). Row functions see only plain pointers.
#pragma once
#include <stdint.h>
#include "tf_engine.h"

// Example: bilinear x2 upsample, planar U8 (tf_k_upsample.cpp). Rows are output rows (0..2H-1).
typedef struct tf_up2_params {
  const uint8_t* src; int src_stride; int src_plane;   // src_stride: multiple of 128 and >= W
  uint8_t* dst; int dst_stride; int dst_plane;         // dst_stride: >= 2 * round128(W)
  int W, H, planes;
} tf_up2_params;

#ifdef __cplusplus
extern "C" {
#endif
void tf_k_upsample2x_rows(const void* params, int y0, int y1, const tf_ctx* ctx);
#ifdef __cplusplus
}
#endif
