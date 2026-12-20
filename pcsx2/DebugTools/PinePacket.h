// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Pcsx2Types.h"

#include <array>
#include <atomic>
#include <span>
#include <vector>

struct GSVertex;

namespace PinePacket
{
	struct Limits
	{
		u32 stream = 33554432;
		u32 metadata = 33554432;
		u32 events = 250000;
		bool vuMemory = false;
		u32 firstLaunch = 0;
		u32 launchCount = UINT32_MAX;
		bool sources = false;
	};

	struct Result
	{
		std::vector<u8> stream, events;
		u32 fields = 0, seen = 0, retained = 0, lost = 0;
		u32 unjoined = 0, ambiguous = 0, firstGap = 0;
		bool overflow = false, complete = false;
	};

	// The CPU drains MTGS at both ends. A field closes when the GS consumes VSync.
	bool Supported();
	bool SourcesSupported();
	bool Begin(u32 first, u32 count, Limits limits);
	Result End();
	void Cancel();

	namespace Internal
	{
		struct Layout
		{
			std::array<std::span<const u8>, 4> paths; // PATH1, PATH2, PATH3, GIF FIFO
			std::span<const u8> ram, scratch, vu, micro;
		};
		bool Begin(const Layout& layout, u32 first, u32 count, Limits limits);
#ifdef ENABLE_PINE_DEBUGGER
		inline std::atomic<bool> recording{false};
		inline std::atomic<bool> vuRecording{false};
		inline std::atomic<bool> sourceRecording{false};
#endif
	}

#ifdef ENABLE_PINE_DEBUGGER
	inline bool Active() { return Internal::recording.load(std::memory_order_relaxed); }
	inline bool VuActive() { return Internal::vuRecording.load(std::memory_order_relaxed); }
	inline bool Sources() { return Internal::sourceRecording.load(std::memory_order_relaxed); }
#else
	inline constexpr bool Active() { return false; }
	inline constexpr bool VuActive() { return false; }
	inline constexpr bool Sources() { return false; }
#endif

	// Buffer indices are zero based. Positions and sizes are byte counts.
	void Copy(u32 index, u32 pos, const void* source, u32 size);
	void Move(u32 index, u32 from, u32 size);
	void Chain(u32 path, u32 address, int kind, u32 control = 0, u32 reference = 0);
	void TagPayload(const void* copy, const void* source);
	void Direct(u32 command, u32 remainingWords);
	void Upload(const void* source, u32 size, u32 command, u32 dest, u32 part, bool micro);
	void Launch(u32 pc);
	void VuAccess(const void* qword, u32 pc, u32 word, bool write, bool integerLoad = false);
	void Kick(u32 pc, u32 address);
	void Consume(const u8* data, u32 size, bool resumed, u32 index);
	void Tag(const u8* raw);
	void Vertex(u32 slot, const void* raw);
	void MoveVertices(u32 to, u32 from, u32 count);
	void DisableSources();
	void Draw(u64 serial, u32 prim, u64 scissor, u64 xyoffset, u32 count, const u16* indices,
		const GSVertex* vertices, u32 capacity);
	void Field();
}
