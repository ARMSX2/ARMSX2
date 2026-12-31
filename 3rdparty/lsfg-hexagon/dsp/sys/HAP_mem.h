// SPDX-License-Identifier: GPL-3.0-or-later
// Buffers mapped by the app, found again by their file descriptor. Declared from
// https://github.com/qualcomm/QcNode/blob/main/tests/unit_test/Library/FadasIfaceCore/Mock/HAP_mem.h (BSD-3-Clause-Clear).
#pragma once
#ifdef __cplusplus
extern "C" {
#endif
int HAP_mmap_get(int fd, void **address, void *physical);   // (physical: 8 bytes)
int HAP_mmap_put(int fd);
#ifdef __cplusplus
}
#endif
