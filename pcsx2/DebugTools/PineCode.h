// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Pcsx2Types.h"

#include <span>

namespace PineCode
{
	constexpr u32 JR_RA = 0x03e00008;

	struct Word
	{
		u32 addr, word; // Physical EE RAM address and approved opcode.
	};

	struct Event
	{
		u32 addr, expected, pc, word, successor;
		u32 returnAddress; // Captured before JR. Both it and its slot retire at this successor.
		u64 cycle;
		u32 visits, translation; // Completed visits. Translation is zero for the interpreter.
		bool compiled, slot, dispatched, completed;
	};

	// One complete, image-covered change. A return and its NOP slot must belong
	// to the same change. The caller separately compares originals before writing.
	bool ValidateEdit(u32 address, std::span<const u8> before, std::span<const u8> after);

	// CPU thread only. Install before instrumenting the edited image. Invalidate
	// translations on plan changes and keep the image guard through execution.
	// One row per requested word, in order, retaining the first execution.
	bool Begin(std::span<const Word> edits);
	std::span<const Event> Events();
	bool Gap();
	const char* Reason();
	void Reset();

	namespace Internal
	{
		extern bool active;
		u32 Match(u32 pc); // Physical word at emission, or UINT32_MAX.
		u32 NewTranslation();
		bool CheckEntry(u32 compiled, u32 actual, u32 size);
		bool Issue(u32 pc, u32 word, bool slot, u32 translation, u32 bound = UINT32_MAX);
		void Finish();
		void Cancel();
	}
#ifdef ENABLE_PINE_DEBUGGER
	inline bool Active() { return Internal::active; }
#else
	constexpr bool Active() { return false; }
#endif
} // namespace PineCode
