// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Pcsx2Types.h"

#include <atomic>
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
	// Optional EE issue filter. Set after Begin, before resetting translations.
	bool SetSites(std::span<const u32> sites);
	u32 IssueThrough();
	bool Active();
	void End();
	// Read after End. Event.channel and Counts use the Channels index.
	std::span<const Event> Events();
	std::span<const Count> Counts();
	void Reset();

#if defined(PCSX2_DEVBUILD) && defined(ENABLE_PINE_DEBUGGER)
	// Additional numeric diagnostics do not enable the application's log sink.
	template <typename Log, size_t N, typename... T>
	inline void Probe(const Log& log, const char (&format)[N], T... args)
	{
		if (const u32 ticket = log.capture.load(std::memory_order_acquire)) [[unlikely]]
		{
			const typename Log::Field fields[] = {Log::Argument(args)..., {}};
			log.Record(ticket, format, fields, sizeof...(args));
		}
	}

	// CPU owner only. Reset compiled translations when changing the selection.
	inline u8 ee_mask = 0;
	inline bool EEInstructions() { return ee_mask != 0; }
	bool EEUnfiltered();
	bool HasEESites(u32 start, u32 end);
	bool ObserveEE(u32 pc, u32 word);
	void EEIssue(u32 pc, u32 word);

	enum class DiscCommand
	{
		CD,
		Audio,
		DVD
	};

	void ConsoleByte(bool iop, u8 value);
	void DiscRead(DiscCommand command, u32 sector, u32 blocks, u32 size, u32 speed, bool cav);
#else
	inline constexpr bool EEInstructions() { return false; }
	inline constexpr bool EEUnfiltered() { return false; }
	inline constexpr bool HasEESites(u32, u32) { return false; }
#endif
} // namespace PineTrace
