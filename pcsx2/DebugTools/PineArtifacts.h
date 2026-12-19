// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "rapidjson/fwd.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace PineDebug::Artifacts
{
	class Job;
	struct File;

	// Reserve under the session lock, before running. The manifest has a separate allowance.
	std::unique_ptr<Job> Reserve(std::string_view owner, size_t attachment_bytes);

	class Job
	{
	public:
		~Job();
		Job(const Job&) = delete;
		Job& operator=(const Job&) = delete;

		// One producer per job. A failed Add invalidates the job.
		bool Add(std::string_view role, uint32_t ordinal, std::string_view kind, std::vector<uint8_t> bytes);

		// Takes a copy of metadata, appends files and publishes once. Returns an empty ID on
		// failure. Late jobs publish an incomplete manifest with reason "timeout".
		std::string Publish(const rapidjson::Value& metadata,
			std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::time_point::max(),
			bool* timed_out = nullptr);

	private:
		friend std::unique_ptr<Job> Reserve(std::string_view owner, size_t attachment_bytes);
		Job(std::string_view owner, uint64_t serial, size_t attachment_bytes);

		std::string m_owner;
		uint64_t m_serial;
		size_t m_reserved;
		size_t m_remaining;
		std::vector<File> m_files;
		bool m_failed = false;
	};

	// Session authenticates each stat/get and supplies the reply ID. Purge fences pending
	// publications and drops all published bytes, including manifests.
	std::string Serve(std::string_view owner, const rapidjson::Value& request);
	void Purge(std::string_view owner);
} // namespace PineDebug::Artifacts
