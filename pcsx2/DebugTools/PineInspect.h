// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "rapidjson/fwd.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

class DebugInterface;

namespace PineDebug
{
	std::optional<uint64_t> EvaluateCondition(DebugInterface& cpu, std::string_view expression);
	// Live points may use registers and mapped main RAM, never symbols or device reads.
	using PointExpression = std::function<std::optional<uint64_t>(DebugInterface&, uint32_t pc)>;
	PointExpression CompilePoint(DebugInterface& cpu, std::string_view expression);
	std::optional<uint64_t> EvaluatePoint(DebugInterface& cpu, std::string_view expression);
	bool ValidInspect(const rapidjson::Value& request);

	// Called on the CPU thread after checking the stop token.
	std::string InspectExtra(const rapidjson::Value& request);
} // namespace PineDebug
