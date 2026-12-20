// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "rapidjson/fwd.h"

#include <chrono>
#include <cstdint>
#include <string>
#include <string_view>

namespace PineDebug
{
#ifdef ENABLE_PINE_DEBUGGER
	inline constexpr std::string_view InspectionOperations[] = {
		"info", "sample", "samplePoints", "read", "translate", "registers", "disasm", "search", "symbols", "stack",
		"threads", "breakpoints", "assemble", "evaluate", "modules", "variables", "function", "readLocal", "moduleHistory", "libraries"};

	// Admission may run on a socket thread. The session checks i and n.
	bool ValidRequest(const rapidjson::Value& request);

	// CPU thread only, outside guest execution except for the pause notification.
	std::string Describe(bool disposable);
	std::string Execute(std::string_view request, bool disposable, std::string_view owner = {},
		std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::time_point::max());
	void OnVSync();
	bool ExecutionActive();
	std::string FinishRun(const char* failure);
	void OnPauseChanged(bool paused);
	void AdoptPausedVM();
	// The frontend can claim an existing pause without briefly waking any workers.
	void SetPauseHandoff(bool (*claim)());
	bool OwnsPause();
	bool OwnsScript();
	void Cleanup();
	bool Dirty();
	bool SuppressFirmwareWrites();
	enum class ResetScope { Session, Machine };
	void Reset(ResetScope scope = ResetScope::Machine);
#else
	constexpr bool OwnsPause() { return false; }
	constexpr bool Dirty() { return false; }
#endif

	bool BeginMemoryBatch();
	bool LegacyMemory(uint32_t address, uint32_t width, bool write, uint64_t& value);
	void EndMemoryBatch();
} // namespace PineDebug
