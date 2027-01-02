// SPDX-License-Identifier: MIT
#pragma once

namespace tf_bac {

// The blend uses a bilinear mask in [0,255]. Keep the weak fringe and every
// changing RGB pixel untouched. Saturation bounds the extra hold at 15/255.
static inline int hold_weight(int w, int max_delta) {
  if (max_delta) return w;
  const int raised = w + (w >> 4);
  return raised < 255 ? raised : 255;
}

}  // namespace tf_bac
