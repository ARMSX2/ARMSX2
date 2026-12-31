// SPDX-License-Identifier: GPL-3.0-or-later
// Pair-image geometry shared by the DSP chain planner and the host layout tests.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace fc {
inline int mask_stride(int width) { return (width + 1 + 63) & ~63; }
inline uint32_t mask_region(int stride, int height) { return (uint32_t)height * stride * 2u; }
// Only the image belongs to the gather region. The trailing space is part of the allocation.
inline size_t mask_storage_bytes(uint32_t region) { return (size_t)region + 512u; }
}  // namespace fc
