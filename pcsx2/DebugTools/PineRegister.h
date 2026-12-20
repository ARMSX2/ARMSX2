// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "DebugTools/DebugInterface.h"

#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace PineRegister
{
	struct Info
	{
		const char* name;
		u32 bits;
		const char* reason; // Non-null for registers outside setRegister.
		u128 mask;
	};

	// Metadata is immutable. Category zero keeps the original GPR IDs.
	std::optional<u32> Id(BreakPointCpu cpu, std::string_view category, u32 index);
	Info Describe(BreakPointCpu cpu, u32 id);
	// Effective edit policy at the current stop, on the CPU owner only.
	Info Policy(BreakPointCpu cpu, u32 id);
	std::string Hex(u128 value, u32 bits);

	// Paused CPU owner only. Raw bytes are little-endian and must span
	// the entire register. Validate and match both directions of an edit.
	bool Read(BreakPointCpu cpu, u32 id, u128& value);
	const char* Validate(BreakPointCpu cpu, u32 id, std::span<const u8> before,
		std::span<const u8> after, bool pc = false);
	bool Matches(BreakPointCpu cpu, u32 id, std::span<const u8> bytes);
	bool Store(BreakPointCpu cpu, u32 id, std::span<const u8> bytes, bool pc = false);
} // namespace PineRegister
