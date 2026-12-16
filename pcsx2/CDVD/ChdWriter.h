// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Pcsx2Types.h"

#include <array>
#include <functional>
#include <string>

// Writes a CHD v5 DVD image (what chdman createdvd makes) from any 2048-byte-sector source.
namespace ChdWriter
{
	enum class Compression : u8
	{
		FastLoading, // zstd
		Smallest,
	};

	enum class Phase : u8
	{
		Compressing,
		Checking,
	};

	using Sha1 = std::array<u8, 20>;

	using ReadFn = std::function<bool(u64 offset, void* dst, u32 len)>;
	using ProgressFn = std::function<bool(Phase phase, u64 done, u64 total)>;

	struct Options
	{
		Compression compression = Compression::FastLoading;
		u32 hunk_bytes = 0; // 0 picks 16 KiB
		u32 threads = 0;
	};

	struct Result
	{
		bool ok = false;
		bool cancelled = false;
		bool out_of_space = false;
		std::string error;
		u64 output_bytes = 0;
		Sha1 raw_sha1 = {};
	};

	// Writes out_path.part, verifies it, and renames it only when every byte matches; never touches the source.
	Result Convert(const std::string& out_path, u64 logical_bytes, const ReadFn& read, const Options& options,
		const ProgressFn& progress);

	// Every hunk CRC, both header SHA-1s, and the raw SHA-1 against expected_raw_sha1.
	bool Verify(const std::string& path, const Sha1& expected_raw_sha1, const ProgressFn& progress, std::string* error);

	u64 EstimateSize(u64 logical_bytes, const ReadFn& read, const Options& options);

	Result ConvertImage(const std::string& source_path, const std::string& out_path, const Options& options,
		const ProgressFn& progress);
	u64 EstimateImage(const std::string& source_path, const Options& options);

	Sha1 ComputeSha1(const void* data, size_t len);
} // namespace ChdWriter
