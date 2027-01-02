// SPDX-License-Identifier: GPL-3.0-or-later
// What the engine uses of the C library (ISO C): https://pubs.opengroup.org/onlinepubs/9799919799/basedefs/string.h.html
#pragma once
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
void *memcpy(void *__restrict to, const void *__restrict from, size_t n);
void *memset(void *p, int value, size_t n);
int memcmp(const void *a, const void *b, size_t n);
#ifdef __cplusplus
}
#endif
