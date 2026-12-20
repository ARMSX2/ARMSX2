// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Pcsx2Types.h"

#include <span>
#include <string_view>

namespace PineTrace
{
	struct Channel
	{
		const char* name;
		const char* reason;
		const char* coverage;
	};

	struct Event
	{
		u64 cycle;
		u32 sequence, channel, pc;
		bool cpu_thread, has_context, iop;
		char text[224];
	};

	struct Count
	{
		bool selected;
		u64 seen, dropped, truncated, redacted;
	};

	size_t ChannelCount();

	// CPU thread. A null reason means the current engine has a producer.
	std::span<const Channel> Channels();
	bool Begin(std::span<const std::string_view> names, u32 limit = 16384);
	bool Active();
	void End();
	// Read after End. Event.channel and Counts use the Channels index.
	std::span<const Event> Events();
	std::span<const Count> Counts();
	void Reset();

#ifdef PCSX2_DEVBUILD
	enum class DiscCommand
	{
		CD,
		Audio,
		DVD
	};

	void ConsoleByte(bool iop, u8 value);
	void DiscRead(DiscCommand command, u32 sector, u32 blocks, u32 size, u32 speed, bool cav);
#endif
} // namespace PineTrace
