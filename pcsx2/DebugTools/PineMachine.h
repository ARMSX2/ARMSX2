// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "rapidjson/fwd.h"

#include <cstdint>
#include <string>
#include <string_view>

namespace PineDebug
{
	// Admission may run on a socket thread. The session checks i and n.
	bool ValidRequest(const rapidjson::Value& request);

	// CPU thread only, outside guest execution except for the pause notification.
	std::string Describe(bool disposable);
	std::string Execute(std::string_view request, bool disposable);
	void OnPauseChanged(bool paused);
	void AdoptPausedVM();
	bool OwnsPause();
	void Cleanup();
	bool Dirty();
	void Reset();

	bool BeginMemoryBatch();
	bool LegacyMemory(uint32_t address, uint32_t width, bool write, uint64_t& value);
	void EndMemoryBatch();
} // namespace PineDebug
