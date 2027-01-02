// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Pcsx2Defs.h"

namespace MovieHLE
{
#if defined(ARCH_ARM64) && defined(__linux__) && !defined(__ANDROID__)
	bool IsPictureDecoder(u32 pc);
	u32 DecodePicture(u32 pc);
	void NoteInput(const void* qword);
	void NoteClear(u32 bit_offset);
	void Reset();
#else
	static inline void NoteInput(const void*) {}
	static inline void NoteClear(u32) {}
	static inline void Reset() {}
#endif
} // namespace MovieHLE
