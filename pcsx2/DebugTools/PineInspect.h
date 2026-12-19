// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "rapidjson/fwd.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

class DebugInterface;

namespace PineDebug
{
	std::optional<uint64_t> EvaluateCondition(DebugInterface& cpu, std::string_view expression);
	bool ValidInspect(const rapidjson::Value& request);

	// Called on the CPU thread after checking the stop token.
	std::string InspectExtra(const rapidjson::Value& request);
} // namespace PineDebug
