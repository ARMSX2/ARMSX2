// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "DebugTools/PineImage.h"

#include "Config.h"
#include "GS/GS.h"
#include "GS/Renderers/Common/GSRenderer.h"
#include "MTGS.h"

#include <algorithm>
#include <cstring>
#include <memory>
#include <mutex>

namespace PineImage
{
	namespace
	{
		struct State
		{
			Result result;
			u32 offset = 0, next = 0, remaining = 0;
			bool rejected = false;
			bool origin = false;
		};

		std::mutex s_lock;
		std::shared_ptr<State> s_state;

		const char* DeviceName(RenderAPI api)
		{
			switch (api)
			{
				case RenderAPI::Vulkan: return "vulkan";
				case RenderAPI::OpenGL: return "opengl";
				case RenderAPI::D3D11: return "d3d11";
				case RenderAPI::D3D12: return "d3d12";
				case RenderAPI::Metal: return "metal";
				default: return "unknown";
			}
		}

		const char* Read(Shot& shot, u32 remaining, Internal::Readback read)
		{
			const auto& r = shot.src;
			if (!shot.width || !shot.height || r[0] < 0 || r[1] < 0 || r[2] <= r[0] || r[3] <= r[1] ||
				static_cast<u32>(r[2]) > shot.width || static_cast<u32>(r[3]) > shot.height)
				return "failed";
			if (shot.width > remaining / 4 || shot.height > remaining / (4 * shot.width))
				return "quota";

			u32 width = 0, height = 0;
			std::vector<u32> pixels;
			if (!read(&width, &height, &pixels) || width != shot.width || height != shot.height ||
				pixels.size() != width * height)
				return "failed";

			shot.rgba.resize(pixels.size() * sizeof(u32));
			std::memcpy(shot.rgba.data(), pixels.data(), shot.rgba.size());
			return "ok";
		}
	}

	bool Supported()
	{
		const auto renderer = GSGetCurrentRenderer();
		return MTGS::IsOpen() && GSGetCurrentRenderAPI() != RenderAPI::None && !GSConfig.BackThreadResolved &&
			renderer != GSRendererType::Null && renderer != GSRendererType::NullHW;
	}

	bool Begin(std::span<const u32> offsets)
	{
		if (!Supported() || !Internal::Begin(offsets, MAX_BYTES))
			return false;
		// The renderer keeps these counters across checkpoint loads. Read
		// both on its owning thread before the first packet of this run.
		MTGS::RunOnGSThread([] {
			std::lock_guard lock(s_lock);
			if (s_state && g_gs_renderer)
			{
				s_state->result.firstDraw = g_gs_renderer->s_n;
				s_state->result.firstTransfer = g_gs_renderer->s_transfer_n;
				s_state->origin = true;
			}
		});
		MTGS::WaitGS(false);
		{
			std::lock_guard lock(s_lock);
			if (s_state && s_state->origin)
				return true;
		}
		Cancel();
		return false;
	}

	bool Internal::Begin(std::span<const u32> offsets, u32 bytes)
	{
		if (offsets.empty() || offsets.size() > MAX_SHOTS || !bytes || bytes > MAX_BYTES)
			return false;
		auto state = std::make_shared<State>();
		state->remaining = bytes;
		auto& shots = state->result.shots;
		shots.reserve(offsets.size());
		for (u32 offset : offsets)
		{
			if (offset >= 600 || (!shots.empty() && offset <= shots.back().offset))
				return false;
			shots.emplace_back().offset = offset;
		}

		std::lock_guard lock(s_lock);
		if (s_state)
			return false;
		s_state = std::move(state);
		active.store(true, std::memory_order_relaxed);
		return true;
	}

	void Field(u32 field, bool deferred)
	{
		std::lock_guard lock(s_lock);
		if (!s_state)
			return;
		// GSFinishField runs before the next vsync. If the previous shot was
		// never produced, leave it missing instead of attaching this field to it.
		Internal::pending.store(false, std::memory_order_relaxed);
		auto& s = *s_state;
		auto& shots = s.result.shots;
		const u32 offset = s.offset++;
		if (s.next == shots.size() || shots[s.next].offset != offset)
			return;
		Shot& shot = shots[s.next++];
		shot.field = field;
		shot.deferred = deferred;
		shot.api = DeviceName(GSGetCurrentRenderAPI());
		shot.renderer = GSPresenterOffsetsFramebufferRead() ? "software" : "hardware";
		s.rejected = false;
		Internal::pending.store(true, std::memory_order_relaxed);
	}

	void Interlace(s32 mode, s32 field)
	{
		std::lock_guard lock(s_lock);
		if (s_state && Pending() && mode >= 0)
		{
			Shot& shot = s_state->result.shots[s_state->next - 1];
			shot.interlaceMode = mode;
			shot.interlaceField = field;
		}
	}

	void Reject()
	{
		std::lock_guard lock(s_lock);
		if (s_state && Pending())
			s_state->rejected = true;
	}

	void Capture(const Frame& frame, bool merged, bool skipped)
	{
		Internal::Capture(frame, merged, skipped, [](u32* width, u32* height, std::vector<u32>* pixels) {
			return GSSaveSnapshotToMemory(0, 0, false, false, width, height, pixels);
		});
	}

	void Internal::Capture(const Frame& frame, bool merged, bool skipped, Readback read)
	{
		std::shared_ptr<State> owner;
		Shot shot;
		u32 index;
		bool rejected;
		{
			std::lock_guard lock(s_lock);
			if (!s_state || !pending.exchange(false, std::memory_order_relaxed))
				return;
			owner = s_state;
			index = owner->next - 1;
			shot = owner->result.shots[index];
			rejected = owner->rejected || frame.field != shot.field || frame.field > 1;
		}

		// Saving the composite flushes and maps the download on the GS thread.
		// Cancellation may detach the request during the wait.
		const u32 field = shot.field;
		static_cast<Frame&>(shot) = frame;
		shot.field = field;
		if (rejected)
			shot.status = "failed";
		else if (skipped)
			shot.status = "skipped";
		else if (!merged)
			shot.status = "empty";
		else
			shot.status = Read(shot, owner->remaining, read);

		std::lock_guard lock(s_lock);
		if (owner == s_state)
		{
			owner->remaining -= static_cast<u32>(shot.rgba.size());
			owner->result.shots[index] = std::move(shot);
			if (owner->next == owner->result.shots.size())
				active.store(false, std::memory_order_relaxed);
		}
	}

	Result End()
	{
		std::lock_guard lock(s_lock);
		Internal::active.store(false, std::memory_order_relaxed);
		Internal::pending.store(false, std::memory_order_relaxed);
		if (!s_state)
			return {};
		Result result = std::move(s_state->result);
		s_state.reset();
		result.complete = std::all_of(result.shots.begin(), result.shots.end(),
			[](const Shot& shot) { return !shot.rgba.empty(); });
		return result;
	}

	void Cancel()
	{
		End();
	}
}
