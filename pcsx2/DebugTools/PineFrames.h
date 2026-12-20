// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "DebugTools/DebugInterface.h"

#include <optional>
#include <string>

namespace PineDebug::Frames
{
	// Stopped VM only. The default selects the live registers.
	std::string Inspect(BreakPointCpu cpu, std::optional<u32> tid, u32 limit);
	bool Caller(BreakPointCpu cpu, u32& entry, u32& return_pc, u32& caller_sp);

	// The processor owner rechecks the original frame before first dispatch.
	bool CheckCaller(BreakPointCpu cpu, u32 entry, u32 return_pc, u32 caller_sp, u32 stack_end);
	u32 LinkRegister(u32 word);
}
