// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Pcsx2Types.h"

#include <span>
#include <string>
#include <string_view>
#include <utility>

class Error;

namespace PineDebug::Checkpoint
{
	// The runner registers one local file before starting PINE. Only its digest is public.
	bool Register(const std::string& path, Error* error);
#ifdef ENABLE_PINE_DEBUGGER
	std::string_view Input();
#else
	constexpr std::string_view Input() { return {}; }
#endif

	// CPU thread at a stopped boundary. A failed reload may have partially replaced the VM.
	bool Reload(Error* error);
	std::pair<u32, u32> TextRange();
	bool IsOriginalCode(u32 address, u32 size);

	namespace Internal
	{
		struct Executable
		{
			std::string path;
			std::string digest;
			u32 crc;
			u32 entry;
			std::pair<u32, u32> text;
		};

#ifdef ENABLE_PINE_DEBUGGER
		const Executable* ApprovedExecutable();
		std::span<const u8> Bytes();
#else
		constexpr const Executable* ApprovedExecutable() { return nullptr; }
		constexpr std::span<const u8> Bytes() { return {}; }
#endif
		bool DiscPath(std::string_view path);
	} // namespace Internal
} // namespace PineDebug::Checkpoint
