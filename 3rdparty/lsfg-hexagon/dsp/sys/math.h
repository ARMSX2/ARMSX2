// SPDX-License-Identifier: GPL-3.0-or-later
// What the engine uses of the C library (ISO C): https://pubs.opengroup.org/onlinepubs/9799919799/basedefs/math.h.html
#pragma once
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
float sinf(float x);
float cosf(float x);
float floorf(float x);
#ifdef __cplusplus
}
#endif
