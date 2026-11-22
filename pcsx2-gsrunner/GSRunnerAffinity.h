// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/StringUtil.h"

#include <optional>
#include <string_view>

// Parsing for pcsx2-gsrunner's -affinity flag. Lives in its own header rather than in
// Main.cpp so a test can call it; there is nothing else in here.
//
// The argument named one of the thread-placement modes that the placement plan replaced
// (0 unpinned, 1-6 per-core orders, 7 Performance Cores). It is still parsed and written to
// the stats JSON, and has no effect. Out-of-range and malformed values are rejected.
namespace GSRunnerAffinity
{
	inline constexpr int MODE_MIN = 0;
	inline constexpr int MODE_MAX = 7;

	inline std::optional<int> ParseMode(const std::string_view arg)
	{
		// Reject before parsing what from_chars would otherwise accept: a leading '+', and
		// surrounding whitespace, both of which would let two different spellings of the same
		// round appear in two different artifacts.
		if (arg.empty() || arg != StringUtil::StripWhitespace(arg))
			return std::nullopt;

		std::string_view rest;
		const std::optional<int> value = StringUtil::FromChars<int>(arg, 10, &rest);
		if (!value.has_value() || !rest.empty())
			return std::nullopt;

		if (value.value() < MODE_MIN || value.value() > MODE_MAX)
			return std::nullopt;

		return value;
	}
} // namespace GSRunnerAffinity
