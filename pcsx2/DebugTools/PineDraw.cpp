// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "DebugTools/PineDraw.h"

#include "Config.h"
#include "common/SHA256.h"
#include "GS/Renderers/Common/GSVertex.h"
#include "DebugTools/PineEntry.h"
#include "DebugTools/PineSession.h"
#include "GS/GS.h"
#include "GS/GSPerfMon.h"
#include "GS/GSUtil.h"
#include "GS/Renderers/Common/GSDevice.h"
#include "GS/Renderers/Common/GSRenderer.h"
#include "MTGS.h"
#include "VMManager.h"

#include <fmt/format.h>

#include <algorithm>
#include <cstring>
#include <memory>
#include <mutex>

namespace PineDraw
{
	namespace
	{
		constexpr std::string_view names[] = {"target", "texture", "depth", "alpha", "state", "drawStats",
			"hwConfig", "transfer", "frame", "frameStats"};

		bool PerFrame(std::string_view name)
		{
			return name == "frame" || name == "frameStats";
		}

		struct Series
		{
			struct Pattern
			{
				u32 prim, count, format;
				bool operator==(const Pattern&) const = default;
			};
			std::vector<Pattern> pattern;
			std::vector<u32> schedule;
			SHA256Digest order;
			u64 bytes = 0;
			u32 fields = 0, resolved = 0;
			bool failed = false, checking = false, pending = false;
		};

		struct State
		{
			Result result;
			std::unique_ptr<Series> series;

			void Record(std::string_view line)
			{
				if (line.size() > remaining)
				{
					series->failed = true;
					return;
				}
				remaining -= static_cast<u32>(line.size());
				result.series.insert(result.series.end(), line.begin(), line.end());
			}

			// Hash all transfers and every indexed draw. Retain explicit geometry for
			// compatible candidates only. A pattern match never schedules an omission.
			bool Candidate(u64 serial, u32 prim, u32 count, const GSDrawingContext* context,
				const u16* indices, const GSVertex* vertices, u32 capacity)
			{
				Series& track = *series;
				if (nextField >= track.fields || track.failed)
					return false;
				if (!indices || !vertices || !context || serial > UINT32_MAX || track.checking)
				{
					track.failed = true;
					return false;
				}
				const auto& c = *context;
				const u64 state[] = {UINT64_MAX, serial, prim, count, c.FRAME.U64, c.ZBUF.U64,
					c.TEX0.U64, c.TEST.U64, c.ALPHA.U64, c.SCISSOR.U64, c.XYOFFSET.U64, c.CLAMP.U64};
				track.order.Update(state, sizeof(state));
				const Series::Pattern key{prim, count, static_cast<u32>((c.TEX0.U64 >> 20) & 0x3fff)};
				const bool seed = nextField == window.frameStart && serial > window.drawStart &&
					serial - window.drawStart <= window.drawCount;
				if (seed)
					track.pattern.push_back(key);
				const bool candidate = seed || (nextField > window.frameStart &&
					std::find(track.pattern.begin(), track.pattern.end(), key) != track.pattern.end());
				const u32 first = track.schedule.empty() ? 0 : track.schedule[nextField];
				const bool selected = first && serial >= first && serial - first < window.drawCount;
				if ((candidate && count > 192) || (selected && (!candidate || serial != u64(first) + track.resolved ||
					serial - first >= track.pattern.size() || key != track.pattern[serial - first])))
				{
					track.failed = true;
					return false;
				}
				std::string row;
				if (candidate)
					row = fmt::format(R"(["draw",{},{},{},{},"{:016x}","{:016x}","{:016x}",[)",
						nextField, serial, prim, count, c.TEX0.U64, c.XYOFFSET.U64, c.SCISSOR.U64);
				for (u32 n = 0; n < count; ++n)
				{
					const u32 i = indices[n];
					if (i >= capacity)
					{
						track.failed = true;
						return false;
					}
					const auto& pos = vertices[i].XYZ;
					const u32 vertex[] = {i, pos.X | (u32(pos.Y) << 16), pos.Z};
					track.order.Update(vertex, sizeof(vertex));
					if (candidate)
						row += fmt::format("{}{}", n ? "," : "", vertex[1]);
				}
				if (candidate)
					Record(row + "]]\n");
				track.pending = selected;
				track.checking = candidate && !track.failed;
				return track.checking;
			}

			Internal::Window window;
			u32 remaining = 0, field = 0;
			bool hardware = false, origin = false;
			u64 drawOffset = UINT64_MAX, fieldOffset = UINT64_MAX, nextField = 0;
			u64 lastDraw = 0, lastTransfer = 0, lastPrims = 0, lastWaits = 0;
			u64 calls = 0, readbacks = 0, barriers = 0, waits = 0;
			u32 indices = 0, submissions = 0;

			void SetOrigin(u64 draw, u64 frame, u64 transfer)
			{
				result.firstDraw = lastDraw = draw;
				result.firstFrame = frame;
				result.firstTransfer = lastTransfer = transfer;
				lastPrims = g_perfmon.PrimsTotal();
				lastWaits = g_perfmon.GpuWaitsTotal();
				origin = true;
			}
		};

		std::mutex s_lock;
		std::shared_ptr<State> s_state;

		// Callers hold s_lock. A slot can be populated at most once even
		// when a draw emits several hardware passes or a deferred field.
		Product* Pending(std::string_view name)
		{
			if (!s_state)
				return nullptr;
			const u64 offset = PerFrame(name) ? s_state->fieldOffset : s_state->drawOffset;
			for (Product& p : s_state->result.products)
			{
				if (p.offset == offset && p.name == name && std::string_view(p.status) == "unavailable")
					return &p;
			}
			return nullptr;
		}

		void Json(Product& p, const std::string& text)
		{
			if (text.size() > s_state->remaining)
			{
				p.status = "quota";
				return;
			}
			s_state->remaining -= static_cast<u32>(text.size());
			p.bytes.assign(text.begin(), text.end());
			p.format = "json";
			p.status = "ok";
		}

		void Unsupported(std::string_view name)
		{
			std::lock_guard lock(s_lock);
			if (Product* p = Pending(name))
				p->status = "unsupported";
		}
	} // namespace

	bool Supported()
	{
		const auto renderer = GSGetCurrentRenderer();
		return PineDebug::Entry::Internal::IsRunner() && PineDebug::IsolatedStorage() &&
			MTGS::IsOpen() && GSGetCurrentRenderAPI() != RenderAPI::None && !GSConfig.BackThreadResolved &&
			!GSConfig.DumpGSData && renderer != GSRendererType::Null && renderer != GSRendererType::NullHW;
	}

	bool Valid(u32 drawStart, u32 drawCount, u32 frameStart, u32 frameCount, std::span<const std::string_view> requested)
	{
		if (requested.empty() || requested.size() > std::size(names) || !frameCount ||
			u64(drawStart) + drawCount > (1ull << 32) || u64(frameStart) + frameCount > (1ull << 32))
			return false;
		u32 seen = 0;
		u64 count = 0;
		for (const auto name : requested)
		{
			const auto it = std::find(std::begin(names), std::end(names), name);
			if (it == std::end(names) || (!PerFrame(name) && !drawCount))
				return false;
			const u32 bit = 1u << (it - std::begin(names));
			if (seen & bit)
				return false;
			seen |= bit;
			count += PerFrame(name) ? frameCount : drawCount;
		}
		return count <= MAX_PRODUCTS;
	}

	bool CanOmit()
	{
		return Supported() && GSGetCurrentRenderer() == GSRendererType::SW && GSConfig.SWExtraThreads == 0;
	}

	bool Begin(u32 drawStart, u32 drawCount, u32 frameStart, u32 frameCount, std::span<const std::string_view> requested, bool omit)
	{
		if (!Supported() || (omit && !CanOmit()) || VMManager::GetState() != VMState::Paused ||
			!Internal::Begin({drawStart, drawCount, frameStart, frameCount, omit}, requested, MAX_BYTES, 0, 0, 0, GSIsHardwareRenderer()))
			return false;
		{
			std::lock_guard lock(s_lock);
			if (!s_state)
				return false;
			s_state->origin = false;
		}
		// These counts survive checkpoint loads. Sample the actual owner
		// after the previous packets have drained.
		MTGS::RunOnGSThread([] {
			std::lock_guard lock(s_lock);
			if (s_state && g_gs_renderer)
				s_state->SetOrigin(g_gs_renderer->s_n, g_perfmon.GetFrame(), g_gs_renderer->s_transfer_n);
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

	bool Internal::Begin(Window window, std::span<const std::string_view> requested, u32 bytes, u64 draw, u64 frame, u64 transfer, bool hardware)
	{
		if (!bytes || bytes > MAX_BYTES || !Valid(window.drawStart, window.drawCount, window.frameStart, window.frameCount, requested))
			return false;
		if (window.omit && (hardware || (window.frameStart && window.drawCount == 1) || window.frameCount != 1 ||
			requested.size() != 1 || requested.front() != "state"))
			return false;
		auto state = std::make_shared<State>();
		state->window = window;
		state->remaining = bytes;
		state->hardware = hardware;
		state->SetOrigin(draw, frame, transfer);
		state->result.renderer = hardware ? "hardware" : "software";
		state->result.effects = hardware ? "GPU readback can flush deferred draws and wait for completion" :
		                                  "Software rasterizer sync before and after image capture";
		for (const auto name : requested)
		{
			const char* key = std::find(std::begin(names), std::end(names), name)->data();
			const bool field = PerFrame(name);
			const u32 count = field ? window.frameCount : window.drawCount;
			for (u32 i = 0; i < count; ++i)
			{
				Product& p = state->result.products.emplace_back();
				p.name = key;
				p.offset = (field ? window.frameStart : window.drawStart) + i;
			}
		}
		std::lock_guard lock(s_lock);
		if (s_state)
			return false;
		s_state = std::move(state);
		active.store(true, std::memory_order_relaxed);
		return true;
	}

	bool BeginSeries(u32 fields, std::span<const u32> schedule)
	{
		std::lock_guard lock(s_lock);
		if (!s_state || s_state->series || fields < 2 || fields > 600 || s_state->hardware ||
			s_state->nextField || s_state->window.frameStart >= fields - 1 ||
			s_state->window.drawCount < 2 || s_state->window.omit != !schedule.empty() ||
			(!schedule.empty() && schedule.size() != fields))
			return false;
		auto track = std::make_unique<Series>();
		track->fields = fields;
		track->schedule.assign(schedule.begin(), schedule.end());
		s_state->series = std::move(track);
		return true;
	}

	void Stream(u32 path, const void* bytes, u32 size)
	{
		std::lock_guard lock(s_lock);
		if (!s_state || !s_state->series || s_state->nextField >= s_state->series->fields)
			return;
		auto& track = *s_state->series;
		const u32 header[] = {path, size};
		track.order.Update(header, sizeof(header));
		track.order.Update(bytes, size);
		track.bytes += size;
	}

	Result End()
	{
		std::lock_guard lock(s_lock);
		Internal::active.store(false, std::memory_order_relaxed);
		Internal::selected.store(false, std::memory_order_relaxed);
		if (!s_state)
			return {};
		Result result = std::move(s_state->result);
		const auto& track = s_state->series;
		const bool covered = !track || (!track->failed && !track->checking && s_state->nextField == track->fields &&
			track->pattern.size() == result.products.size());
		const bool submitted = covered && (!s_state->window.omit || (s_state->submissions == result.products.size() &&
			result.omitted != UINT64_MAX && result.products.front().draw == result.omitted));
		if (!submitted)
			result.omitted = UINT64_MAX;
		s_state.reset();
		result.complete = submitted && std::all_of(result.products.begin(), result.products.end(),
			[](const Product& p) { return std::string_view(p.status) == "ok"; });
		return result;
	}

	void Cancel()
	{
		End();
	}

	bool Wants(std::string_view name)
	{
		std::lock_guard lock(s_lock);
		return Pending(name) != nullptr;
	}

	void Draw(u64 draw, u64 frame, u64 transfer, u32 prim, u32 indices, const GSDrawingContext* context,
		const u16* order, const GSVertex* vertices, u32 capacity)
	{
		std::lock_guard lock(s_lock);
		if (!s_state || draw <= s_state->result.firstDraw)
			return;
		State& s = *s_state;
		const auto& w = s.window;
		const u64 offset = draw - s.result.firstDraw - 1;
		const bool repeat = s.series && s.Candidate(offset + 1, prim, indices, context, order, vertices, capacity);
		if (offset < w.drawStart || offset >= u64(w.drawStart) + w.drawCount)
		{
			if (repeat)
			{
				s.drawOffset = offset;
				Internal::selected.store(true, std::memory_order_relaxed);
			}
			return;
		}
		const bool inFrame = s.nextField >= w.frameStart && s.nextField < u64(w.frameStart) + w.frameCount;
		bool selected = false;
		for (Product& p : s.result.products)
		{
			const std::string_view name = p.name;
			if (PerFrame(name) || p.offset != offset || p.draw != UINT64_MAX)
				continue;
			p.draw = draw;
			p.frame = frame;
			p.transfer = transfer;
			if (!inFrame)
			{
				p.status = "outsideFrame";
				continue;
			}

			selected = true;
			p.status = "unavailable";
			if (name == "texture" && !(prim & (1u << 4)))
				p.status = "notTextured";
			else if (name == "hwConfig" && !s.hardware)
				p.status = "software";
			else if (name == "transfer" && transfer <= s.result.firstTransfer)
				p.status = "noTransfer";
			else if (name == "state" && context)
			{
				Json(p, fmt::format(R"({{"prim":{},"frame":{},"zbuf":{},"tex0":{},"test":{},"alpha":{},"scissor":{},"xyoffset":{},"clamp":{}}})",
					prim, context->FRAME.U64, context->ZBUF.U64, context->TEX0.U64, context->TEST.U64,
					context->ALPHA.U64, context->SCISSOR.U64, context->XYOFFSET.U64, context->CLAMP.U64));
			}
		}
		if (!selected)
			return;
		s.drawOffset = offset;
		if (Pending("drawStats"))
		{
			s.indices = indices;
			s.calls = static_cast<u64>(g_perfmon.GetCounter(GSPerfMon::DrawCalls));
			s.readbacks = static_cast<u64>(g_perfmon.GetCounter(GSPerfMon::Readbacks));
			s.barriers = static_cast<u64>(g_perfmon.GetCounter(GSPerfMon::Barriers));
			s.waits = g_perfmon.GpuWaitsTotal();
		}
		Internal::selected.store(true, std::memory_order_relaxed);
	}

	bool OmitSubmission(u64 serial, bool culled)
	{
		std::lock_guard lock(s_lock);
		if (!s_state || !Selected())
			return false;
		auto& s = *s_state;
		if (s.series)
		{
			if (!s.series->checking || s.series->failed || serial != s.result.firstDraw + s.drawOffset + 1)
			{
				s.series->failed = true;
				return false;
			}
			s.series->checking = false;
			if (culled)
			{
				// No scanline data. Count this member as inspected, never as omitted.
				s.Record(fmt::format("[\"cull\",{},{}]\n", s.nextField, s.drawOffset + 1));
				if (s.series->pending && s.nextField != s.window.frameStart)
					++s.series->resolved;
				return false;
			}
			if (!s.series->pending)
				return false;
			++s.series->resolved;
			s.Record(fmt::format("[\"omit\",{},{}]\n", s.nextField, s.drawOffset + 1));
			if (s.nextField != s.window.frameStart)
				return true;
		}
		if (culled || !s.window.omit)
			return false;
		if (s.submissions >= s.result.products.size() || s.result.products[s.submissions].draw != serial ||
			s.result.products[s.submissions].offset != s.drawOffset)
		{
			s.submissions = UINT32_MAX;
			return false;
		}
		if (s.submissions++ == 0)
			s.result.omitted = serial;
		return true;
	}

	void FinishDraw()
	{
		std::lock_guard lock(s_lock);
		Internal::selected.store(false, std::memory_order_relaxed);
		if (!s_state)
			return;
		State& s = *s_state;
		if (Product* p = Pending("drawStats"))
		{
			Json(*p, fmt::format(R"({{"indices":{},"drawCalls":{},"readbacks":{},"barriers":{},"gpuWaits":{}}})",
				s.indices, static_cast<u64>(g_perfmon.GetCounter(GSPerfMon::DrawCalls)) - s.calls,
				static_cast<u64>(g_perfmon.GetCounter(GSPerfMon::Readbacks)) - s.readbacks,
				static_cast<u64>(g_perfmon.GetCounter(GSPerfMon::Barriers)) - s.barriers,
				g_perfmon.GpuWaitsTotal() - s.waits));
		}
		if (Product* p = Pending("transfer"))
			p->status = "noTransfer";
		for (const char* key : {"target", "texture", "depth", "alpha"})
			if (Product* p = Pending(key))
				p->status = "noSurface";
		s.drawOffset = UINT64_MAX;
	}

	void Field(u64 draw, u64 frame, u64 transfer, u32 field)
	{
		std::lock_guard lock(s_lock);
		if (!s_state)
			return;
		State& s = *s_state;
		// Count vsync packets, including skipped presents. A field with no
		// ShowField call must never inherit a later field's pixels.
		if (s.series)
		{
			auto& track = *s.series;
			if (s.nextField >= track.fields || track.checking || track.resolved !=
				(!track.schedule.empty() && track.schedule[s.nextField] ? s.window.drawCount : 0))
				track.failed = true;
			s.Record(fmt::format("[\"field\",{},{},{},{},\"{}\"]\n", s.nextField,
				draw - s.result.firstDraw, transfer - s.result.firstTransfer, track.bytes, track.order.FinalHex()));
			track.order.Reset();
			track.resolved = 0;
			track.bytes = 0;
		}
		s.fieldOffset = s.nextField++;
		s.field = field;
		const u64 prims = g_perfmon.PrimsTotal();
		const u64 waits = g_perfmon.GpuWaitsTotal();
		for (Product& p : s.result.products)
		{
			const std::string_view name = p.name;
			if (!PerFrame(name) || p.offset != s.fieldOffset)
				continue;
			p.draw = draw;
			p.frame = frame;
			p.transfer = transfer;
			p.status = "unavailable";
			if (name == "frameStats" && draw >= s.lastDraw && transfer >= s.lastTransfer &&
				prims >= s.lastPrims && waits >= s.lastWaits)
			{
				Json(p, fmt::format(R"({{"draws":{},"transfers":{},"primitives":{},"gpuWaits":{}}})",
					draw - s.lastDraw, transfer - s.lastTransfer, prims - s.lastPrims, waits - s.lastWaits));
			}
		}
		s.lastDraw = draw;
		s.lastTransfer = transfer;
		s.lastPrims = prims;
		s.lastWaits = waits;
	}

	void RejectFrame()
	{
		std::lock_guard lock(s_lock);
		if (Product* p = Pending("frame"))
			p->status = "readFailed";
	}

	void Frame(GSTexture* texture, u32 field)
	{
		{
			std::lock_guard lock(s_lock);
			Product* p = Pending("frame");
			if (!p)
				return;
			if (field != s_state->field || field > 1)
				p->status = "readFailed";
			else if (!texture)
				p->status = "noSurface";
		}
		Texture("frame", texture);
	}

	void Config(const GSHWDrawConfig& config)
	{
		std::lock_guard lock(s_lock);
		if (Product* p = Pending("hwConfig"))
		{
			const GSVector4i& area = config.drawarea;
			Json(*p, fmt::format(R"({{"vertices":{},"indices":{},"topology":{},"x0":{},"y0":{},"x1":{},"y1":{},"destinationAlpha":{}}})",
				config.nverts, config.nindices, static_cast<u32>(config.topology), area.x, area.y, area.z, area.w,
				static_cast<u32>(config.destination_alpha)));
		}
	}

	void Internal::Image(std::string_view name, u32 width, u32 height, const char* format, u32 psm, Read read, void* source)
	{
		std::unique_lock lock(s_lock);
		Product* p = Pending(name);
		if (!p)
			return;
		const u32 bpp = std::string_view(format) == "r8" ? 1 : 4;
		if (!width || !height || !read)
		{
			p->status = "unsupported";
			return;
		}
		if (width > s_state->remaining / bpp || height > s_state->remaining / (width * bpp))
		{
			p->status = "quota";
			return;
		}
		const u32 pitch = width * bpp;
		const u32 size = pitch * height;
		// A GPU wait must not hold up cancellation. Reserve the slot and
		// bytes now, then verify ownership before publishing the copy.
		const auto owner = s_state;
		owner->remaining -= size;
		p->status = "readFailed";
		lock.unlock();
		std::vector<u8> bytes(size);
		const bool copied = read(source, bytes.data(), pitch);
		lock.lock();
		if (s_state != owner)
			return;
		if (!copied)
		{
			owner->remaining += size;
			return;
		}
		p->width = width;
		p->height = height;
		p->psm = psm;
		p->format = format;
		p->bytes = std::move(bytes);
		p->status = "ok";
	}

	void Local(std::string_view name, GSLocalMemory& mem, u32 bp, u32 bw, u32 psm, int w, int h, int x, int y)
	{
		if (!Wants(name))
			return;
		const bool alpha = name == "alpha";
		if (w <= 0 || h <= 0 || w > 2048 || h > 2048 || x < 0 || y < 0 || x > 2048 - w || y > 2048 - h ||
			bp >= 0x4000 || bw >= 64 || psm >= 64 || !GSUtil::IsValidPSM(psm) || psm == PSGPU24 ||
			!GSLocalMemory::m_psm[psm].rp ||
			(alpha && psm != PSMCT32 && psm != PSMCT16 && psm != PSMCT16S))
		{
			Unsupported(name);
			return;
		}
		mem.BeforeAccess(bp, bw, psm, GSVector4i(x, y, x + w, y + h));
		// Same raw texel reader as GSLocalMemory::SaveBMP. Preserve indices,
		// 16-bit values and depth as one little-endian word per sample.
		struct Source
		{
			const GSLocalMemory& mem;
			u32 bp, bw, psm;
			int x, y, w, h;
			bool alpha;
		} source{mem, bp, bw, psm, x, y, w, h, alpha};
		Internal::Image(name, w, h, alpha ? "r8" : "u32le", psm, [](void* ptr, u8* dest, u32 pitch) {
			const auto& s = *static_cast<Source*>(ptr);
			const auto read = GSLocalMemory::m_psm[s.psm].rp;
			for (int j = 0; j < s.h; ++j, dest += pitch)
			{
				for (int i = 0; i < s.w; ++i)
				{
					const u32 value = (s.mem.*read)(s.x + i, s.y + j, s.bp, s.bw);
					if (s.alpha)
						dest[i] = s.psm == PSMCT32 ? (value >> 24) : ((value >> 8) & 0x80);
					else
						std::memcpy(dest + 4 * i, &value, sizeof(value));
				}
			}
			return true;
		}, &source);
	}

	void Transfer(GSState& gs)
	{
		// Uploads to the same base pointer can merge. Read the destination
		// as it stands immediately before the draw, even if the draw is skipped.
		if (!Wants("transfer"))
			return;
		for (auto it = gs.m_draw_transfers.rbegin(); it != gs.m_draw_transfers.rend(); ++it)
		{
			if (it->draw != gs.s_n - 1)
				break;
			if (it->transfer_type != GSState::EE_to_GS)
				continue;
			if (!GSIsHardwareRenderer())
			{
				// The software renderer may still be writing these pages.
				GIFRegBITBLTBUF read{};
				read.SBP = it->blit.DBP;
				read.SBW = it->blit.DBW;
				read.SPSM = it->blit.DPSM;
				if (it->rect.x < 0 || it->rect.y < 0 || it->rect.z > 2048 || it->rect.w > 2048 ||
					it->rect.rempty() || !GSUtil::IsValidPSM(read.SPSM) || !gs.InvalidateLocalMem(read, it->rect))
				{
					Unsupported("transfer");
					return;
				}
			}
			Local("transfer", gs.m_mem, it->blit.DBP, it->blit.DBW, it->blit.DPSM,
				it->rect.width(), it->rect.height(), it->rect.x, it->rect.y);
			return;
		}
	}

	namespace
	{
		struct Download
		{
			GSTexture* texture;
			bool alpha;

			static bool Read(void* ptr, u8* dest, u32 pitch)
			{
				const auto& source = *static_cast<Download*>(ptr);
				GSTexture* texture = source.texture;
				const int w = texture->GetWidth(), h = texture->GetHeight();
				g_gs_device->FlushBeforeReadback();
				if (texture->GetState() == GSTexture::State::Invalidated)
					return false;
				const GSVector4i rect(0, 0, w, h);
				const auto format = texture->GetFormat();
				const bool convert = format == GSTexture::Format::DepthStencil || format == GSTexture::Format::DepthColor;
				std::unique_ptr<GSDownloadTexture> dl(g_gs_device->CreateDownloadTexture(
					w, h, convert ? GSTexture::Format::Color : format));
				if (!dl)
					return false;
				if (convert)
				{
					// GSTexture::Save uses this conversion for packed depth.
					GSTexture* temp = g_gs_device->CreateRenderTarget(w, h, GSTexture::Format::Color, false);
					if (!temp)
						return false;
					g_gs_device->StretchRectAuto(texture, temp, Nearest);
					dl->CopyFromTexture(rect, temp, rect, 0);
					g_gs_device->Recycle(temp);
				}
				else
				{
					dl->CopyFromTexture(rect, texture, rect, 0);
				}
				if (!source.alpha)
					return dl->ReadTexels(rect, dest, pitch);
				dl->Flush();
				if (!dl->Map(rect))
					return false;
				const u8* row = dl->GetMapPointer();
				for (int j = 0; j < h; ++j, dest += pitch, row += dl->GetMapPitch())
					for (int i = 0; i < w; ++i)
						dest[i] = row[4 * i + 3];
				return true;
			}
		};
	} // namespace

	void Texture(std::string_view name, GSTexture* texture)
	{
		if (!texture || !Wants(name))
			return;
		const auto format = texture->GetFormat();
		const bool alpha = name == "alpha";
		const bool indexed = format == GSTexture::Format::UNorm8;
		const bool depth = format == GSTexture::Format::DepthStencil || format == GSTexture::Format::DepthColor;
		if (!g_gs_device || (format != GSTexture::Format::Color && !((name == "texture" && indexed) ||
				((name == "texture" || name == "depth") && depth))))
		{
			Unsupported(name);
			return;
		}
		const int w = texture->GetWidth(), h = texture->GetHeight();
		// Alpha-only products still require a four-channel staging copy.
		if (alpha && u64(w) * h > MAX_BYTES / 4)
		{
			std::lock_guard lock(s_lock);
			if (Product* p = Pending(name))
				p->status = "quota";
			return;
		}
		Download source{texture, alpha};
		Internal::Image(name, w, h, (alpha || indexed) ? "r8" : "rgba8", UINT32_MAX, Download::Read, &source);
	}
} // namespace PineDraw
