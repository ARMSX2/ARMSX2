// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "DebugTools/PinePacket.h"

#include "Common.h"
#include "DebugTools/PineRetire.h"
#include "DebugTools/PineTrace.h"
#include "Gif_Unit.h"
#include "GS/GS.h"
#include "GS/Renderers/Common/GSVertex.h"
#include "IopThread/IopThreadMode.h"
#include "Memory.h"
#include "MTGS.h"
#include "VMManager.h"
#include "VU.h"

#include "common/SHA256.h"
#include "fmt/format.h"

#include <algorithm>
#include <cstring>
#include <memory>
#include <mutex>
#include <string_view>

namespace PinePacket
{
	namespace
	{
		using Layout = Internal::Layout;
		using Bytes = std::span<const u8>;
		constexpr u32 MiB = 1024 * 1024;
		constexpr u32 UNKNOWN = 0x80000000;

		void StopRecording()
		{
			Internal::recording.store(false, std::memory_order_relaxed);
			Internal::vuRecording.store(false, std::memory_order_relaxed);
			Internal::sourceRecording.store(false, std::memory_order_relaxed);
		}
		enum Source : u32
		{
			EE, VU, GS
		};

		bool Offset(Bytes region, const void* source, u32 size, u32& pos)
		{
			const uptr offset = reinterpret_cast<uptr>(source) - reinterpret_cast<uptr>(region.data());
			if (offset >= region.size() || size > region.size() - offset)
				return false;
			pos = static_cast<u32>(offset);
			return true;
		}

		template <size_t N>
		std::array<char, 2 * N + 1> Hex(const u8* data)
		{
			constexpr char alphabet[] = "0123456789abcdef";
			std::array<char, 2 * N + 1> result{};
			for (size_t i = 0; i < N; i++)
			{
				result[i * 2] = alphabet[data[i] >> 4];
				result[i * 2 + 1] = alphabet[data[i] & 15];
			}
			return result;
		}

		struct Parser
		{
			u64 registers = 0;
			u32 tag = 0;
			u32 remaining = 0;
			u32 reg = 0;
			u32 nreg = 0;
			u32 format = 0;
		};

		struct Parents
		{
			// At most four independently copied words can cover one GIF tag.
			u32 ids[4]{};
			Parents(u32 first) { ids[0] = first; }
		};

		struct VertexSources
		{
			struct Origin
			{
				u32 offset = 0; // A recorded coordinate always follows a tag.
				u16 x = 0, y = 0;
			};
			std::array<Origin, UINT16_MAX + 1> slots{};

			// Only payloads indexed by Vertices in this tag fragment are eligible.
			// Zero denotes a different register. The other values locate Y within the payload.
			std::vector<u8> y_offset;
			u32 first = 0, stride = 0;

			bool Matches(u32 count, const u16* indices, const GSVertex* vertices, u32 capacity) const
			{
				for (u32 i = 0; i < count; i++)
				{
					const u32 idx = indices[i];
					const auto& source = slots[idx];
					if (!source.offset || idx >= capacity || source.x != vertices[idx].XYZ.X || source.y != vertices[idx].XYZ.Y)
						return false;
				}
				return count != 0;
			}
		};

		struct State
		{
			Layout layout;
			Limits limit;
			Result result;
			u32 skip = 0, count = 0;
			u32 sequences[3] = {};
			u32 chains[4] = {};
			Bytes tagPayload;
			const u8* tagSource = nullptr;
			u32 direct = 0, part = 0;
			u32 launch = 0, kick = 0, launches = 0;
			std::array<u8, 0x4000> previousMicro{};
			// DIRECT can arrive in four-byte pieces. Each slot holds its latest
			// copy/move event and a flag for bytes with no known source address.
			std::array<std::vector<u32>, 4> words;
			std::vector<u32> positions;
			Parser parser;
			std::unique_ptr<VertexSources> sources;
			Bytes current;
			u32 begin = 0, packet = 0;
			u32 currentSpan = 0, lastSpan = 0;
			bool gap = false;

			bool Open() const
			{
				return !skip && result.fields < count && !result.overflow;
			}

			void Fail()
			{
				if (!result.overflow)
				{
					result.overflow = true;
					result.firstGap = result.seen = result.retained + 1;
					result.lost = 1;
					StopRecording();
				}
			}

			// Formatting, provenance and byte storage have fixed ceilings. On
			// failure keep a prefix of complete rows, never a truncated line.
			template <typename... Args>
			u32 Emit(Source source, const char* kind, Parents parents, fmt::format_string<Args...> format, Args&&... args)
			{
				if (result.retained == limit.events || result.overflow)
				{
					Fail();
					return 0;
				}
				constexpr const char* names[] = {"ee", "vu1", "gs"};
				char line[4096];
				char link[48]{};
				char* next = link;
				for (u32 parent : parents.ids)
				{
					if (!parent)
						break;
					next = fmt::format_to(next, "{}{}", next != link ? "," : "", parent);
				}
				const u32 id = result.retained + 1;
				char* end = fmt::format_to(line,
					R"({{"id":{},"source":"{}","seq":{},"field":{},"parents":[{}],"kind":"{}",)",
					id, names[source], ++sequences[source], result.fields, link, kind);
				// Only this thread can compare a producer observation with the
				// retired prefix. Sealing can truncate it, so consumers must also
				// check the final access counts before relying on the ordering.
				if (source == EE && VMManager::Internal::IsOnCPUThread() && IopThread::GetMode() == IopThreadMode::Off &&
					PineRetire::Active() && !PineRetire::Stopped())
				{
					const auto counts = PineRetire::GetCounts();
					if (!counts.lost && !counts.overflow && !counts.first_gap)
						end = fmt::format_to(end, R"("accessThrough":{},)", counts.retained);
				}
				const auto formatted = fmt::format_to_n(end, sizeof(line) - (end - line) - 2, format,
					std::forward<Args>(args)...);
				const size_t bytes = end - line + formatted.size + 2;
				if (bytes > sizeof(line) || bytes > limit.metadata - result.events.size())
				{
					Fail();
					return 0;
				}
				line[bytes - 2] = '}';
				line[bytes - 1] = '\n';
				result.events.insert(result.events.end(), line, line + bytes);
				result.seen = result.retained = id;
				return id;
			}

			void Gap(const char* reason)
			{
				gap = true;
				Emit(GS, "gap", 0, R"("reason":"{}","offset":{})", reason, begin);
			}

			void DisableSources()
			{
				sources.reset();
				Internal::sourceRecording.store(false, std::memory_order_relaxed);
			}

			const char* Backing(const void* data, u32 size, u32& pos) const
			{
				u32 offset;
				if (Offset(tagPayload, data, size, offset))
					data = tagSource + offset;
				if (Offset(layout.ram, data, size, pos))
					return "ee.ram";
				if (Offset(layout.scratch, data, size, pos))
					return "ee.spr";
				if (Offset(layout.vu, data, size, pos))
					return "vu1";
				return "unknown";
			}

			bool Valid(u32 index, u32 pos, u32 size)
			{
				if (index >= 4 || ((pos | size) & 3) || pos > layout.paths[index].size() ||
					size > layout.paths[index].size() - pos)
				{
					Fail();
					return false;
				}
				return true;
			}

			void Mark(u32 index, u32 pos, u32 size, u32 id, bool known)
			{
				if (!id)
					return;
				positions[id] = pos;
				std::fill_n(words[index].begin() + pos / 4, size / 4, known ? id : id | UNKNOWN);
			}

			// A single transfer can cross many writes. A realignment shifts
			// towards zero, so advancing from the low end preserves the source.
			void Segments(u32 src, u32 from, u32 size, u32 dst, u32 dest, bool consume)
			{
				if (!Valid(src, from, size) || (!consume && !Valid(dst, dest, size)))
					return;
				const auto& map = words[src];
				for (u32 offset = 0; offset < size && !result.overflow;)
				{
					const u32 pos = from + offset;
					const u32 slot = map[pos / 4];
					const u32 parent = slot & ~UNKNOWN;
					const u32 delta = parent ? pos - positions[parent] : 0;
					const bool known = parent && !(slot & UNKNOWN);
					u32 length = 4;
					while (length < size - offset && map[(pos + length) / 4] == slot)
						length += 4;
					if (consume)
					{
						if (!Emit(GS, "span", parent,
								R"("packet":{},"offset":{},"path":{},"pos":{},"size":{},"delta":{},"joined":{})",
								packet, begin + offset, src + 1, pos, length, delta, known))
							return;
						if (!known)
							result.unjoined += length;
						positions[result.retained] = begin + offset + length;
						result.stream.insert(result.stream.end(), current.data() + offset, current.data() + offset + length);
					}
					else
					{
						const u32 id = Emit(EE, "move", parent,
							R"("fromPath":{},"from":{},"path":{},"pos":{},"size":{},"delta":{})",
							src + 1, pos, dst + 1, dest + offset, length, delta);
						Mark(dst, dest + offset, length, id, known);
					}
					offset += length;
				}
			}

			// Index all coordinate writes, including suppressed kicks and
			// repeated coordinates. Only a real kick can assign one to a slot.
			void Vertices(u32 offset)
			{
				Parser& p = parser;
				const u32 stride = p.format == 1 ? 8 : 16;
				const u32 entries = std::min(p.remaining, (static_cast<u32>(result.stream.size()) - offset) / stride);
				p.remaining -= entries;
				if (p.format >= 2)
					return;
				if (sources)
				{
					sources->first = offset;
					sources->stride = stride;
					sources->y_offset.assign(entries, 0);
				}

				char list[2048];
				char* end = list;
				u32 n = 0;
				auto flush = [&]() {
					if (n)
						Emit(GS, "vertices", p.tag, R"("xyz":[{}])", std::string_view(list, end - list));
					end = list;
					n = 0;
				};
				for (u32 i = 0; i < entries && !result.overflow; ++i, offset += stride)
				{
					const u8* item = result.stream.data() + offset;
					u32 reg = (p.registers >> (4 * p.reg)) & 15;
					p.reg = p.reg + 1 == p.nreg ? 0 : p.reg + 1;
					const bool ad = p.format == 0 && reg == 14;
					if (ad)
						reg = item[8] & 127;
					if (reg != 4 && reg != 5 && reg != 12 && reg != 13)
						continue;
					const u8 y_offset = ad || p.format == 1 ? 2 : 4;
					if (sources)
						sources->y_offset[i] = y_offset;
					u16 x, y;
					std::memcpy(&x, item, sizeof(x));
					std::memcpy(&y, item + y_offset, sizeof(y));
					end = fmt::format_to(end, "{}[{},{},{}]", n ? "," : "", offset, x, y);
					if (++n == 64)
						flush();
				}
				flush();
			}
		};

		std::mutex s_lock;
		std::unique_ptr<State> s_state;

		template <typename F>
		void Record(F&& fn)
		{
			std::lock_guard lock(s_lock);
			if (s_state && s_state->Open())
				fn(*s_state);
		}
	}

	bool Internal::Begin(const Layout& layout, u32 first, u32 count, Limits limits)
	{
#ifdef __ANDROID__
		constexpr Limits max{};
#else
		constexpr Limits max{64 * MiB, 96 * MiB, 1000000};
#endif
		std::lock_guard lock(s_lock);
		const bool selectLaunches = limits.firstLaunch != 0 || limits.launchCount != UINT32_MAX;
		if (!limits.launchCount || (selectLaunches && !limits.vuMemory) || (limits.sources && first))
			return false;
		if (s_state || !count || first >= 600 || count > 600 - first || !limits.stream || !limits.metadata ||
			!limits.events || limits.events > max.events || limits.metadata > max.metadata || limits.stream > max.stream)
			return false;

		auto state = std::make_unique<State>();
		state->layout = layout;
		state->skip = first;
		state->count = count;
		state->limit = limits;
		for (u32 i = 0; i < layout.paths.size(); ++i)
		{
			const size_t size = layout.paths[i].size();
			if (!size || size > 32 * MiB || size % 4)
				return false;
			state->words[i].resize(size / 4);
		}
		state->positions.resize(limits.events + 1);
		if (limits.sources)
		{
			state->sources = std::make_unique<VertexSources>();
			state->sources->y_offset.reserve(std::min(limits.stream / 8, 0x7fffu * 16));
		}
		state->result.stream.reserve(limits.stream);
		state->result.events.reserve(limits.metadata);
		s_state = std::move(state);
		sourceRecording.store(limits.sources, std::memory_order_relaxed);
		recording.store(true, std::memory_order_relaxed);
		// A VU already running at the window boundary has no launch ordinal.
		vuRecording.store(limits.vuMemory && !selectLaunches, std::memory_order_relaxed);
		return true;
	}

	bool Supported()
	{
		return MTGS::IsOpen() && GSGetCurrentRenderer() != GSRendererType::Null && !GSConfig.BackThreadResolved &&
			!REC_VU1 && !THREAD_VU1 && eeMem && VU1.Mem && VU1.Micro;
	}

	bool SourcesSupported()
	{
		return Supported() && !GSConfig.UserHacks_DrawBuffering;
	}

	bool Begin(u32 first, u32 count, Limits limits)
	{
		if (!(limits.sources ? SourcesSupported() : Supported()))
			return false;
		Layout layout;
		for (u32 i = 0; i < 3; ++i)
		{
			const Gif_Path& path = gifUnit.gifPath[i];
			if (!path.buffer)
				return false;
			layout.paths[i] = Bytes(path.buffer, path.buffSize);
		}
		layout.paths[3] = Bytes(reinterpret_cast<const u8*>(gif_fifo.data), sizeof(gif_fifo.data));
		layout.ram = Bytes(eeMem->Main, Ps2MemSize::MainRam);
		layout.scratch = Bytes(eeMem->Scratch, Ps2MemSize::Scratch);
		layout.vu = Bytes(VU1.Mem, 0x4000);
		layout.micro = Bytes(VU1.Micro, 0x4000);
		return Internal::Begin(layout, first, count, limits);
	}

	Result End()
	{
		std::lock_guard lock(s_lock);
		StopRecording();
		auto state = std::move(s_state);
		if (!state)
			return {};
		Result& result = state->result;
		result.complete = !result.overflow && !state->gap && result.fields == state->count;
		return std::move(result);
	}

	void Cancel()
	{
		End();
	}

	void Copy(u32 index, u32 pos, const void* source, u32 size)
	{
		if (!size)
			return;
		Record([&](State& s) {
			if (!s.Valid(index, pos, size))
				return;
			u32 addr = 0;
			if (index == 2 && Offset(s.layout.paths[3], source, size, addr))
			{
				s.Segments(3, addr, size, index, pos, false);
				return;
			}
			const char* backing = s.Backing(source, size, addr);
			if (index == 1 && s.direct)
			{
				const u32 id = s.Emit(EE, "copy", 0,
					R"("path":2,"pos":{},"size":{},"backing":"{}","addr":"{:08x}","chain":{},"cmd":"{:08x}","part":{})",
					pos, size, backing, addr, s.chains[1], s.direct, s.part);
				s.Mark(index, pos, size, id, std::string_view(backing) != "unknown");
				s.direct = 0;
				return;
			}
			const bool vu = index == 0 && std::string_view(backing) == "vu1";
			const u32 id = s.Emit(vu ? VU : EE, "copy", vu ? s.kick : 0,
				R"("path":{},"pos":{},"size":{},"backing":"{}","addr":"{:08x}","chain":{})",
				index + 1, pos, size, backing, addr, s.chains[index == 3 ? 2 : index]);
			s.Mark(index, pos, size, id, std::string_view(backing) != "unknown");
		});
	}

	void Move(u32 index, u32 from, u32 size)
	{
		if (size && from)
			Record([&](State& s) { s.Segments(index, from, size, index, 0, false); });
	}

	void Chain(u32 path, u32 address, int kind, u32 control, u32 reference)
	{
		if (path == 2 || path == 3)
		{
			Record([&](State& s) {
				s.chains[path - 1] = kind < 0 ? 0 : s.Emit(EE, "chain", 0,
					R"("path":{},"addr":"{:08x}","type":{},"control":"{:08x}","reference":"{:08x}")",
					path, address, kind, control, reference);
			});
		}
	}

	void TagPayload(const void* copy, const void* source)
	{
		// VIF1 transfers the high half of a DMA tag through a static buffer.
		// Its low half is synthesized and has no guest origin.
		Record([&](State& s) {
			s.tagPayload = Bytes(static_cast<const u8*>(copy), 8);
			s.tagSource = static_cast<const u8*>(source);
		});
	}

	void Direct(u32 command, u32 remainingWords)
	{
		Record([&](State& s) {
			const u32 qwc = command & 0xffff;
			const u32 words = (qwc ? qwc : 65536) * 4;
			s.direct = remainingWords <= words ? command : 0;
			s.part = (words - remainingWords) * 4;
		});
	}

	void Upload(const void* source, u32 size, u32 command, u32 dest, u32 part, bool micro)
	{
		if (!size)
			return;
		Record([&](State& s) {
			u32 addr = 0;
			const char* backing = s.Backing(source, size, addr);
			if (std::string_view(backing) == "ee.ram" && VMManager::Internal::IsOnCPUThread() &&
				IopThread::GetMode() == IopThreadMode::Off && addr <= s.layout.ram.size() && size <= s.layout.ram.size() - addr)
			{
				const u32 through = PineTrace::IssueThrough();
				if (through != UINT32_MAX)
				{
					s.Emit(EE, "upload", 0,
						R"("micro":{},"backing":"{}","addr":"{:08x}","size":{},"dest":{},"part":{},"cmd":"{:08x}","chain":{},"issueThrough":{},"sourceSha":"{}")",
						micro, backing, addr, size, dest, part, command, s.chains[1], through, SHA256Digest::HashHex(source, size));
					return;
				}
			}
			s.Emit(EE, "upload", 0,
				R"("micro":{},"backing":"{}","addr":"{:08x}","size":{},"dest":{},"part":{},"cmd":"{:08x}","chain":{})",
				micro, backing, addr, size, dest, part, command, s.chains[1]);
		});
	}

	void Launch(u32 pc)
	{
		Record([&](State& s) {
			const auto& micro = s.layout.micro;
			if (micro.size() != s.previousMicro.size())
			{
				s.Fail();
				return;
			}
			const bool first = !s.launch;
			const auto hash = SHA256Digest::Hash(micro.data(), micro.size());
			s.launch = s.Emit(VU, "launch", 0, R"("pc":"{:08x}","sha":"{}")", pc & 0x3ff8, Hex<32>(hash.data()).data());
			// The first launch contains all program bytes. Subsequent launches
			// replace only changed chunks. Every digest covers the full image.
			constexpr u32 chunk = 512;
			for (u32 pos = 0; pos < micro.size() && !s.result.overflow; pos += chunk)
			{
				u8* previous = s.previousMicro.data() + pos;
				if (first || std::memcmp(previous, micro.data() + pos, chunk))
				{
					std::memcpy(previous, micro.data() + pos, chunk);
					s.Emit(VU, "micro", s.launch, R"("offset":{},"bytes":"{}")", pos, Hex<chunk>(previous).data());
				}
			}
			const u32 ordinal = s.launches++;
			const bool selected = ordinal >= s.limit.firstLaunch && ordinal - s.limit.firstLaunch < s.limit.launchCount;
			Internal::vuRecording.store(!s.result.overflow && s.limit.vuMemory && selected, std::memory_order_relaxed);
		});
	}

	void VuAccess(const void* qword, u32 pc, u32 word, bool write, bool integerLoad)
	{
		// The instruction orders its mask XYZW from the high bit. The event
		// orders bytes from the lowest address. Integer loads read one halfword.
		u32 mask = 0;
		if (integerLoad)
			mask = 3u << VuIlwLaneOffset(word);
		else
		{
			for (u32 lane = 0; lane < 4; ++lane)
			{
				if (word & (1u << (24 - lane)))
					mask |= 15u << (4 * lane);
			}
		}
		if (!mask)
			return;
		Record([&](State& s) {
			if (!VuActive())
				return;
			u32 addr;
			if (!Offset(s.layout.vu, qword, 16, addr) || (addr & 15))
			{
				s.Fail();
				return;
			}
			u8 value[16]{};
			for (u32 i = 0; i < 16; ++i)
			{
				if (mask & (1u << i))
					value[i] = static_cast<const u8*>(qword)[i];
			}
			s.Emit(VU, write ? "vuStore" : "vuLoad", s.launch,
				R"("pc":"{:08x}","word":"{:08x}","addr":"{:08x}","mask":"{:04x}","value":"{}")",
				pc, word, addr, mask, Hex<16>(value).data());
		});
	}

	void Kick(u32 pc, u32 address)
	{
		Record([&](State& s) {
			s.kick = s.Emit(VU, "kick", s.launch, R"("pc":"{:08x}","addr":"{:08x}")", pc, address);
		});
	}

	void Consume(const u8* data, u32 size, bool resumed, u32 index)
	{
		if (!size)
			return;
		Record([&](State& s) {
			s.begin = static_cast<u32>(s.result.stream.size());
			if (size % 16 || size > s.limit.stream - s.begin)
			{
				s.Fail();
				return;
			}
			s.current = Bytes(data, size);
			++s.packet;
			s.currentSpan = s.result.retained + 1;
			u32 pos = 0;
			u32 path = 0;
			while (path < 3 && !Offset(s.layout.paths[path], data, size, pos))
				++path;
			if (path < 3 && index == 3)
				s.Segments(path, pos, size, 0, 0, true);
			else
			{
				s.Gap("unmappedTransfer");
				s.currentSpan = s.result.retained + 1;
				if (s.Emit(GS, "span", 0,
						R"("packet":{},"offset":{},"path":0,"pos":0,"size":{},"delta":0,"joined":false)",
						s.packet, s.begin, size))
				{
					s.result.unjoined += size;
					s.positions[s.result.retained] = s.begin + size;
					s.result.stream.insert(s.result.stream.end(), data, data + size);
				}
			}
			s.lastSpan = s.result.retained;
			if (s.result.overflow)
				return;
			if (resumed && s.parser.remaining)
				s.Vertices(s.begin);
			else if (resumed)
				s.Gap("missingHeader");
			else if (s.parser.remaining)
			{
				s.Gap("abandonedTag");
				s.parser = {};
			}
		});
	}

	void Tag(const u8* raw)
	{
		Record([&](State& s) {
			u32 offset = 0;
			if (!Offset(s.current, raw, 16, offset) || (offset & 15))
			{
				s.Gap("invalidTagOffset");
				return;
			}
			offset += s.begin;
			auto& p = s.parser;
			if (p.remaining)
				s.Gap("partialTag");
			p = {};
			// The spans of one transfer are consecutive. Their positions store
			// exclusive stream ends. A tag can straddle several physical writes.
			while (s.currentSpan <= s.lastSpan && s.positions[s.currentSpan] <= offset)
				++s.currentSpan;
			Parents spans(0);
			for (u32 i = 0; i < 4 && s.currentSpan + i <= s.lastSpan; ++i)
			{
				spans.ids[i] = s.currentSpan + i;
				if (s.positions[s.currentSpan + i] >= offset + 16)
					break;
			}
			p.tag = s.Emit(GS, "tag", spans, R"("offset":{},"raw":"{}")", offset, Hex<16>(raw).data());
			u64 header;
			std::memcpy(&header, raw, 8);
			std::memcpy(&p.registers, raw + 8, 8);
			p.format = (header >> 58) & 3;
			p.nreg = header >> 60;
			if (!p.nreg)
				p.nreg = 16;
			p.remaining = (header & 0x7fff) * (p.format >= 2 ? 1 : p.nreg);
			s.Vertices(offset + 16);
		});
	}

	void DisableSources()
	{
		Record([](State& s) { s.DisableSources(); });
	}

	void Vertex(u32 slot, const void* raw)
	{
		Record([&](State& s) {
			if (!s.sources || s.gap)
				return;
			auto& map = *s.sources;
			if (slot >= map.slots.size())
				return s.DisableSources();
			auto& source = map.slots[slot];
			source = {};
			u32 pos;
			if (!Offset(s.current, raw, 8, pos) || !map.stride)
				return;
			const u32 offset = s.begin + pos;
			const u32 delta = offset - map.first;
			const u32 entry = delta / map.stride;
			if (delta % map.stride || entry >= map.y_offset.size() || !map.y_offset[entry])
				return;
			const u8* item = s.result.stream.data() + offset;
			source.offset = offset;
			std::memcpy(&source.x, item, sizeof(source.x));
			std::memcpy(&source.y, item + map.y_offset[entry], sizeof(source.y));
		});
	}

	void MoveVertices(u32 to, u32 from, u32 count)
	{
		Record([&](State& s) {
			if (!s.sources)
				return;
			auto& slots = s.sources->slots;
			if (count > slots.size() || std::max(to, from) > slots.size() - count)
				return s.DisableSources();
			std::memmove(slots.data() + to, slots.data() + from, count * sizeof(slots[0]));
		});
	}

	void Draw(u64 serial, u32 prim, u64 scissor, u64 xyoffset, u32 count, const u16* indices,
		const GSVertex* vertices, u32 capacity)
	{
		Record([&](State& s) {
			const bool submitted = s.sources && !s.gap && s.sources->Matches(count, indices, vertices, capacity);
			const u32 draw = s.Emit(GS, "draw", 0,
				R"("draw":"{}","prim":{},"scissor":"{:016x}","xyoffset":"{:016x}","count":{},"end":{},"ancestry":"{}")",
				serial, prim, scissor, xyoffset, count, s.result.stream.size(), submitted ? "submitted" : "candidates");
			if (!draw)
				return;
			if (!submitted)
				s.result.ambiguous++;
			for (u32 first = 0; first < count && !s.result.overflow;)
			{
				char list[2048];
				char* end = list;
				const u32 n = std::min(count - first, 48u);
				for (u32 i = 0; i < n; ++i)
				{
					const u32 idx = indices[first + i];
					if (idx >= capacity)
					{
						s.Gap("invalidVertexIndex");
						return;
					}
					const auto& xyz = vertices[idx].XYZ;
					end = fmt::format_to(end, "{}[{},{},{},{}", i ? "," : "", idx,
						static_cast<u32>(xyz.X), static_cast<u32>(xyz.Y), static_cast<u32>(xyz.Z));
					if (submitted)
						end = fmt::format_to(end, ",{}", s.sources->slots[idx].offset);
					*end++ = ']';
				}
				s.Emit(GS, "indices", draw, R"("first":{},"vertices":[{}])",
					first, std::string_view(list, end - list));
				first += n;
			}
		});
	}

	void Field()
	{
		std::lock_guard lock(s_lock);
		if (!s_state)
			return;
		State& s = *s_state;
		if (s.skip)
		{
			--s.skip;
			return;
		}
		if (s.Open() && s.Emit(GS, "field", 0, R"("offset":{})", s.result.stream.size()))
		{
			if (++s.result.fields == s.count)
				StopRecording();
		}
	}
}
