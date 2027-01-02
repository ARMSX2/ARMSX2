// SPDX-License-Identifier: GPL-3.0-or-later
// The DSP's log. Declared from https://github.com/qualcomm/fastrpc/blob/development/inc/HAP_debug.h (BSD-3-Clause).
#pragma once
#ifdef __cplusplus
extern "C" {
#endif
__attribute__((weak)) void HAP_debug_v2(int level, const char *file, int line, const char *format, ...);
#ifdef __cplusplus
}
#endif
#define TF_SYS_LOG_ALWAYS 2   // (the level of a line that is always written)
#define FARF(level, ...) do { if (HAP_debug_v2) HAP_debug_v2(TF_SYS_LOG_##level, __FILE_NAME__, __LINE__, __VA_ARGS__); } while (0)
