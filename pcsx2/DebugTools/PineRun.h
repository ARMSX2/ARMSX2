// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "DebugTools/PineCode.h"
#include "rapidjson/fwd.h"

#include <chrono>
#include <cstdint>
#include <string>
#include <string_view>

namespace PineDebug::Run
{
	using Clock = std::chrono::steady_clock;
	struct Origin
	{
		std::string_view load, image, digest, edit;
		std::string_view code_ref{};
		std::span<const PineCode::Word> code{};
	};

	void DescribeConfig(rapidjson::Document& doc);
	bool AddInputReceipt(rapidjson::Document& doc);
	bool Supported();
	bool CanWatch();
	bool Active();
	void Reset();
	void SetInput(std::string digest);
	std::string_view Input();
	uint32_t Frame();
	bool OnVSync();
	const char* Begin(const rapidjson::Value& request, std::string_view owner, uint32_t epoch, Clock::time_point deadline, Origin origin = {});
	std::string Seal(std::string_view token, const char* failure);
} // namespace PineDebug::Run
