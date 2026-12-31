// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// What the shared files need of common/, for WebAssembly.
#pragma once
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
using u8 = uint8_t; using s8 = int8_t; using u16 = uint16_t; using s16 = int16_t;
using u32 = uint32_t; using s32 = int32_t; using u64 = uint64_t; using s64 = int64_t; using uptr = uintptr_t;
#define __fi __attribute__((always_inline, unused)) inline
#define __ri __fi
#define __noinline __attribute__((noinline))
