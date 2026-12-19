// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Pcsx2Types.h"

#include <array>

namespace PineGS
{
	struct Snapshot
	{
		std::array<u128, 19> values{};
		const char* unavailable = nullptr;
	};

	// At a checked PINE stop, copy the EE's privileged GS registers in debugger order.
	// Only the low 64 bits of each slot are exposed. Ignore values on failure.
	[[nodiscard]] Snapshot Capture();
} // namespace PineGS
