// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "rapidjson/fwd.h"

#include <string>

namespace PineDebug
{
	bool ValidInspect(const rapidjson::Value& request);

	// Called on the CPU thread after checking the stop token.
	std::string InspectExtra(const rapidjson::Value& request);
} // namespace PineDebug
