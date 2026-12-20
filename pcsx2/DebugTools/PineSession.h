// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

namespace PineDebug
{
	// Set before Startup on hosts whose settings are outside private storage.
	void SetPrivateDirectory(std::string path);

	// CPU thread. Shutdown must precede joining listener workers.
	void Startup();
	void Shutdown();
	void Invalidate();
	void PublishState();
	bool IsolatedStorage();
	void OnExecutionExit();
	namespace Artifacts { class Job; }
	std::unique_ptr<Artifacts::Job> ReserveEvidence(std::string_view owner, size_t bytes);

	// Qt edits registers and memory directly. Keep the two writers mutually exclusive.
	bool OpenLocalDebugger();
	void CloseLocalDebugger();

	// Fence access under the settings lock, clean up after dropping it.
	void RevokeForPolicy();
	void CheckPolicy();

	// One request at a time per connection. An empty reply means PINE failure.
	inline constexpr unsigned StandardConnections = 6;
	inline constexpr unsigned ControlConnections = 2;
	bool CanAuthenticate();
	bool Authenticated(uint64_t peer);
	std::string Request(uint64_t peer, std::string_view json);
	void Disconnect(uint64_t peer);
	void Tick(std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());

	// Recheck the generation on the CPU thread before executing a queued batch.
	uint64_t Generation();
	bool BeginLegacy(bool mutating = false);
	void EndLegacy();
	bool BeginDeferred();
	void EndDeferred();
} // namespace PineDebug
