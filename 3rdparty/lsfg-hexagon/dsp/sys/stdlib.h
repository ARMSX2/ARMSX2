// SPDX-License-Identifier: GPL-3.0-or-later
// What the engine uses of the C library (ISO C): https://pubs.opengroup.org/onlinepubs/9799919799/basedefs/stdlib.h.html
// and memalign: https://man7.org/linux/man-pages/man3/posix_memalign.3.html
#pragma once
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
void free(void *p);
void *memalign(size_t alignment, size_t n);
void qsort(void *p, size_t n, size_t size, int (*compare)(const void *, const void *));
#ifdef __cplusplus
}
#endif
