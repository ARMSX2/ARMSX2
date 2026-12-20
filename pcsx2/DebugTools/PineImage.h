// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Pcsx2Types.h"

#include <array>
#include <atomic>
#include <span>
#include <vector>

namespace PineImage
{
	constexpr u32 MAX_SHOTS = 16;
	constexpr u32 MAX_BYTES = 32 * 1024 * 1024;

	struct Frame
	{
		u32 field = UINT32_MAX; // GS parity, unknown until the vsync packet
		u32 width = 0, height = 0;
		std::array<s32, 4> src{}; // crop in the source texture, right and bottom exclusive
		u64 draw = 0, transfer = 0; // GS serials before the display merge
		u64 pmode = 0, smode2 = 0;
		std::array<u64, 2> dispfb{}, display{};
		bool interlaced = false, newPicture = false, registersChanged = false;
	};

	struct Shot : Frame
	{
		u32 offset = 0; // zero-based vsync packet within this run
		bool deferred = false;
		s32 interlaceMode = -1, interlaceField = -1;
		const char* renderer = "unknown";
		const char* api = "unknown";
		const char* status = "missing";
		std::vector<u8> rgba; // tightly packed RGBA8 from the GS screenshot path
	};

	struct Result
	{
		std::vector<Shot> shots;
		u64 firstDraw = 0, firstTransfer = 0;
		bool complete = false;
	};

	// CPU owner. Drain MTGS before Begin and End.
	bool Supported();
	bool Begin(std::span<const u32> offsets);
	Result End();
	void Cancel();

	namespace Internal
	{
		using Readback = bool (*)(u32* width, u32* height, std::vector<u32>* pixels);
		bool Begin(std::span<const u32> offsets, u32 bytes);
		void Capture(const Frame& frame, bool merged, bool skipped, Readback read);
#ifdef ENABLE_PINE_DEBUGGER
		inline std::atomic<bool> active{false}, pending{false};
#endif
	}

	// GS owner. Only the first composition for a requested packet can supply pixels.
#ifdef ENABLE_PINE_DEBUGGER
	inline bool Active() { return Internal::active.load(std::memory_order_relaxed); }
	inline bool Pending() { return Internal::pending.load(std::memory_order_relaxed); }
#else
	inline constexpr bool Active() { return false; }
	inline constexpr bool Pending() { return false; }
#endif
	void Field(u32 field, bool deferred);
	void Interlace(s32 mode, s32 field);
	void Reject();
	void Capture(const Frame& frame, bool merged, bool skipped);
}
