// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "DebugTools/Breakpoints.h"

#include <optional>
#include <span>

namespace PinePoint
{
	struct Row
	{
		u32 seq, start, end, pc, address, size, total;
		u64 cycle;
		BreakPointCpu cpu;
		MemCheckCondition access;
		bool predicateFault;
		std::string format;
		std::vector<std::optional<u64>> values;
	};

	// CPU owner only. Retain the first 64 records until session teardown.
	std::span<const Row> Rows();
	u32 Dropped();
	void Reset();
	bool PredicateFault();
	bool ValidFormat(DebugInterface& cpu, std::string_view format);
} // namespace PinePoint
