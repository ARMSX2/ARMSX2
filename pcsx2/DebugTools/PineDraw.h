// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Pcsx2Types.h"

#include <atomic>
#include <span>
#include <string_view>
#include <vector>

class GSDrawingContext;
class GSLocalMemory;
class GSTexture;
class GSState;
struct GSVertex;
struct GSHWDrawConfig;

namespace PineDraw
{
	constexpr u32 MAX_BYTES = 32 * 1024 * 1024;
	constexpr u32 MAX_PRODUCTS = 32;

	struct Product
	{
		const char* name;
		const char* format = "none";
		const char* status = "missing";
		u64 draw = UINT64_MAX, frame = UINT64_MAX, transfer = UINT64_MAX;
		u32 offset = 0, width = 0, height = 0;
		u32 psm = UINT32_MAX;
		std::vector<u8> bytes;
	};

	struct Result
	{
		const char* renderer = "unknown";
		const char* effects = "none";
		u64 firstDraw = 0, firstFrame = 0, firstTransfer = 0;
		bool complete = false;
		u64 omitted = UINT64_MAX;
		std::vector<Product> products;
		std::vector<u8> series;
	};

	// CPU thread. Drain MTGS before Begin and End. Offset zero denotes the
	// next draw or vsync packet. A frame filter also applies to draw products.
	bool Supported();
	bool CanOmit();
	bool Valid(u32 drawStart, u32 drawCount, u32 frameStart, u32 frameCount, std::span<const std::string_view> names);
	bool Begin(u32 drawStart, u32 drawCount, u32 frameStart, u32 frameCount, std::span<const std::string_view> names, bool omit = false);
	// Initial state products identify the submitted group. Each nonzero schedule
	// entry is a one-based draw serial relative to the load, indexed by field.
	bool BeginSeries(u32 fields, std::span<const u32> schedule);
	Result End();
	void Cancel();

	namespace Internal
	{
#ifdef ENABLE_PINE_DEBUGGER
		inline std::atomic<bool> active{false}, selected{false};
#endif
		struct Window
		{
			u32 drawStart, drawCount, frameStart, frameCount;
			bool omit = false;
		};

		bool Begin(Window window, std::span<const std::string_view> names, u32 bytes, u64 draw, u64 frame, u64 transfer, bool hardware);
		using Read = bool (*)(void* source, u8* dest, u32 pitch);
		void Image(std::string_view name, u32 width, u32 height, const char* format, u32 psm, Read read, void* source);
	}

	// GS owner only.
#ifdef ENABLE_PINE_DEBUGGER
	inline bool Active() { return Internal::active.load(std::memory_order_relaxed); }
	inline bool Selected() { return Internal::selected.load(std::memory_order_relaxed); }
#else
	inline constexpr bool Active() { return false; }
	inline constexpr bool Selected() { return false; }
#endif
	bool Wants(std::string_view name);
	void Draw(u64 draw, u64 frame, u64 transfer, u32 prim, u32 indices, const GSDrawingContext* context,
		const u16* order = nullptr, const GSVertex* vertices = nullptr, u32 capacity = 0);
	void Stream(u32 path, const void* bytes, u32 size);
	bool OmitSubmission(u64 serial, bool culled = false);
	void FinishDraw();
	void Field(u64 draw, u64 frame, u64 transfer, u32 field = 0);
	void Frame(GSTexture* texture, u32 field = 0);
	void RejectFrame();
	void Local(std::string_view name, const GSLocalMemory& mem, u32 bp, u32 bw, u32 psm,
		int w, int h, int x = 0, int y = 0);
	void Transfer(GSState& gs);
	void Texture(std::string_view name, GSTexture* texture);
	void Config(const GSHWDrawConfig& config);
} // namespace PineDraw
