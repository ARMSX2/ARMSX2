// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "DebugTools/DebugInterface.h"
#include "rapidjson/fwd.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace PineDebug
{
	std::optional<uint32_t> TranslateRam(BreakPointCpu cpu, uint32_t address, uint32_t size);
	std::optional<uint64_t> EvaluateCondition(DebugInterface& cpu, std::string_view expression);

	// Memory hits supply the observed virtual address. Execution hits decode the instruction at pc.
	struct PointAccess
	{
		uint32_t address = 0;
		bool load = false;
		bool store = false;
	};

	struct PointExpression
	{
		std::function<std::optional<uint64_t>(DebugInterface&, uint32_t, PointAccess, bool&)> run;

		explicit operator bool() const { return static_cast<bool>(run); }
		std::optional<uint64_t> operator()(DebugInterface& cpu, uint32_t pc, PointAccess access = {}) const
		{
			bool floating = false;
			return run(cpu, pc, access, floating);
		}
	};

	// Live points may use registers and mapped main RAM, never symbols or device reads.
	PointExpression CompilePoint(DebugInterface& cpu, std::string_view expression);
	std::optional<uint64_t> EvaluatePoint(DebugInterface& cpu, std::string_view expression);
	bool ValidInspect(const rapidjson::Value& request);

	// Called on the CPU thread after checking the stop token.
	std::string InspectExtra(const rapidjson::Value& request);
} // namespace PineDebug
