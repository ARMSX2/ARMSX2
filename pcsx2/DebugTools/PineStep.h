// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "DebugTools/DebugInterface.h"
#include "DebugTools/PineRetire.h"

namespace PineStep
{
	enum class Kind
	{
		Into,
		Over,
		Out,
	};

	struct Result
	{
		u32 pc, word;
		u32 slot = UINT32_MAX;
		u32 after, link_reg;
		u128 link_before, link_after;
		u32 cause, epc;
		bool exception, uncertain;
	};

	// CPU owner only. Reset the selected processor's translations on
	// both edges. An intervening breakpoint leaves the step unfinished.
	bool Begin(BreakPointCpu cpu, Kind kind, u32 caller_pc = UINT32_MAX, u32 caller_sp = 0,
		u32 callee_entry = UINT32_MAX);
	void Reset();
	namespace Internal
	{
		extern u32 slot;
		PineRetire::Internal::Thread CurrentIOPThread(u32 sp, u32& manager);
		extern BreakPointCpu target;
	}
#ifdef ENABLE_PINE_DEBUGGER
	inline bool Active(BreakPointCpu cpu) { return Internal::target == cpu; }
	bool Stopped();
#else
	constexpr bool Active(BreakPointCpu) { return false; }
	constexpr bool Stopped() { return false; }
#endif
	const Result& Get();

	bool Enter(u32 pc);
	void Exception(BreakPointCpu cpu);
	bool Finish();
	bool FallthroughSlot();
} // namespace PineStep
