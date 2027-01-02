// SPDX-License-Identifier: GPL-3.0-or-later
// What the engine uses of the C library (ISO C): https://pubs.opengroup.org/onlinepubs/9799919799/basedefs/stdio.h.html
#pragma once
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
int snprintf(char *__restrict to, size_t n, const char *__restrict format, ...);
#ifdef __cplusplus
}
#endif
