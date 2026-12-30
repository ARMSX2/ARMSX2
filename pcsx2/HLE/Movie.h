// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Pcsx2Defs.h"

// Movies through a hardware MPEG-2 decoder. Sony's libmpeg decodes a picture in one EE function, with the IPU doing the
// variable length codes and the inverse DCT macroblock by macroblock. Here that function is recognized by its code, the
// picture's bitstream is taken from the IPU's input and given to the hardware, and the finished picture is written where
// the library's color conversion would have put it.
//
// Meant for Linux handhelds whose CPU is too slow for the IPU. HLE/MovieDecoder.h is the decoder's side. Without one, or
// for a stream it cannot do, the game's own code runs as before.
namespace MovieHLE
{
#ifdef ARCH_ARM64
	/// At block compile time: the host function to call when the block at pc is entered, or null.
	using Hook = void (*)();
	Hook FindHook(u32 pc);

	/// Set by the hook: 1 = the guest function was done here and cpuRegs.pc is where to go on; 0 = run it.
	extern u32 g_handled;

	/// The IPU took a quadword from its input FIFO / is about to drop its input and start at this bit of the next one.
	void NoteInput(const void* qword);
	void NoteClear(u32 bit_offset);

	void Reset();
	/// The IPU's registers come from a save state now.
	void StateLoaded();

	/// One macroblock from planes to RGBA, `stride` bytes per line in both; chroma is interleaved. Same result as the IPU's.
	void MacroblockToRGB(const u8* luma, const u8* chroma, int stride, u8* out);
#else
	static inline void NoteInput(const void*) {}
	static inline void NoteClear(u32) {}
	static inline void Reset() {}
	static inline void StateLoaded() {}
#endif
} // namespace MovieHLE
