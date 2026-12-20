// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "DebugTools/PineRun.h"

#include "Catalog/Json.h"
#include "BuildVersion.h"
#include "DebugTools/PineEntry.h"
#include "GS/GS.h"
#include "ps2/BiosTools.h"
#include "Config.h"
#include "DebugTools/PineArtifacts.h"
#include "DebugTools/PineRetire.h"
#include "DebugTools/PineSession.h"
#include "DebugTools/PineOrder.h"
#include "DebugTools/PinePacket.h"
#include "DebugTools/PineImage.h"
#include "DebugTools/PineDraw.h"
#include "DebugTools/PineTrace.h"
#include "MTGS.h"
#include "IopThread/IopThreadVm.h"
#include "R3000A.h"
#include "R5900.h"
#include "SIO/Pad/PadScript.h"
#include "VMManager.h"
#include "vtlb.h"

#include "fmt/format.h"

#include <algorithm>
#include <charconv>
#include <cstring>
#include <memory>
#include <vector>

namespace PineDebug::Run
{
	namespace
	{
		using rapidjson::Value;
		using rapidjson::Document;
		constexpr u32 EVENT_BYTES = 32 * 1024 * 1024;
		constexpr size_t TRACE_BYTES = 24 + 224;
		struct Interval
		{
			std::unique_ptr<Artifacts::Job> evidence;
			Document manifest;
			Clock::time_point deadline;
			u32 first;
			u32 frames;
			u32 next = 0;
			bool watch;
			bool packets;
			bool shots;
			bool draw;
			bool trace;
			bool trace_ee = false;
			bool code;
			std::vector<std::vector<u8>> buffers;
		};

		std::unique_ptr<Interval> s_interval;
		u32 s_frame = 0;
		std::string s_input = "unknown";
		Document s_plan;

		Value Text(Document& doc, std::string_view s)
		{
			return Value(s.data(), static_cast<rapidjson::SizeType>(s.size()), doc.GetAllocator());
		}

		void ResetTranslations()
		{
#ifdef ARCH_ARM64
			if (Cpu == &recCpu)
				Cpu->Reset();
#endif
		}

		bool SealTrace(Interval& job)
		{
			PineTrace::End();
			auto& doc = job.manifest;
			auto& a = doc.GetAllocator();
			Value summary(rapidjson::kArrayType);
			const auto channels = PineTrace::Channels();
			const auto counts = PineTrace::Counts();
			bool complete = true;
			for (u32 i = 0; i < counts.size(); ++i)
			{
				const auto& count = counts[i];
				if (!count.selected)
					continue;
				Value item(rapidjson::kObjectType);
				item.AddMember("index", i, a);
				item.AddMember("name", Text(doc, channels[i].name), a);
				item.AddMember("coverage", Text(doc, channels[i].coverage), a);
				item.AddMember("seen", count.seen, a);
				item.AddMember("dropped", count.dropped, a);
				item.AddMember("truncated", count.truncated, a);
				item.AddMember("redacted", count.redacted, a);
				summary.PushBack(item, a);
				if (count.dropped || count.truncated || count.redacted)
					complete = false;
			}
			doc.AddMember("trace", summary, a);

			// Little-endian fixed records, independent of host struct layout.
			const auto events = PineTrace::Events();
			std::vector<u8> bytes(events.size() * TRACE_BYTES);
			u8* pos = bytes.data();
			for (const auto& e : events)
			{
				const u32 flags = e.cpu_thread | (e.has_context << 1) | (e.iop << 2);
				const u32 words[] = {e.sequence, e.channel, flags, e.pc};
				static_assert(TRACE_BYTES == sizeof(words) + sizeof(e.cycle) + sizeof(e.text));
				std::memcpy(pos, words, sizeof(words));
				std::memcpy(pos + 16, &e.cycle, sizeof(e.cycle));
				std::memcpy(pos + 24, e.text, sizeof(e.text));
				pos += TRACE_BYTES;
			}
			PineTrace::Reset();
			return job.evidence->Add("trace", 0, "events", std::move(bytes)) && complete;
		}

		bool SealProducts(Interval& job)
		{
			auto capture = PineDraw::End();
			auto& doc = job.manifest;
			auto& a = doc.GetAllocator();
			const auto serial = [&](u64 n) { return Text(doc, std::to_string(n)); };
			Value draw(rapidjson::kObjectType), origin(rapidjson::kArrayType), products(rapidjson::kArrayType);
			origin.PushBack(serial(capture.firstDraw), a).PushBack(serial(capture.firstFrame), a)
				.PushBack(serial(capture.firstTransfer), a);
			draw.AddMember("origin", origin, a);
			draw.AddMember("renderer", Text(doc, capture.renderer), a);
			draw.AddMember("effects", Text(doc, capture.effects), a);
			draw.AddMember("complete", capture.complete, a);
			if (doc["request"].HasMember("omitDraw"))
				draw.AddMember("omitted", capture.omitted == UINT64_MAX ? Text(doc, "none") : serial(capture.omitted), a);
			if (doc["request"].HasMember("omitGroup"))
			{
				Value omitted(rapidjson::kArrayType);
				if (capture.omitted != UINT64_MAX)
				{
					for (const auto& p : capture.products)
						omitted.PushBack(serial(p.draw), a);
				}
				draw.AddMember("omittedSet", omitted, a);
			}
			for (auto& p : capture.products)
			{
				Value row(rapidjson::kObjectType);
				row.AddMember("name", Text(doc, p.name), a);
				row.AddMember("format", Text(doc, p.format), a);
				row.AddMember("status", Text(doc, p.status), a);
				row.AddMember("draw", serial(p.draw), a);
				row.AddMember("frame", serial(p.frame), a);
				row.AddMember("transfer", serial(p.transfer), a);
				row.AddMember("offset", p.offset, a);
				row.AddMember("width", p.width, a);
				row.AddMember("height", p.height, a);
				row.AddMember("psm", p.psm, a);
				const char* kind = std::string_view(p.format) == "json" ? "json" : "image";
				if (!p.bytes.empty() && !job.evidence->Add("product", products.Size(), kind, std::move(p.bytes)))
					return false;
				products.PushBack(row, a);
			}
			draw.AddMember("products", products, a);
			doc.AddMember("draw", draw, a);
			if (doc["request"].HasMember("series") &&
				!job.evidence->Add("series", 0, "events", std::move(capture.series)))
				return false;
			return capture.complete;
		}

		bool SealShots(Interval& job)
		{
			auto& doc = job.manifest;
			auto& a = doc.GetAllocator();
			auto capture = PineImage::End();
			Value origin(rapidjson::kArrayType);
			origin.PushBack(Text(doc, std::to_string(capture.firstDraw)), a);
			origin.PushBack(Text(doc, std::to_string(capture.firstTransfer)), a);
			doc.AddMember("shotOrigin", origin, a);
			Value shots(rapidjson::kArrayType);
			auto reg = [&](u64 value) { return Text(doc, fmt::format("{:016x}", value)); };
			auto pair = [&](const std::array<u64, 2>& values) {
				Value result(rapidjson::kArrayType);
				for (const auto value : values)
					result.PushBack(reg(value), a);
				return result;
			};
			for (auto& shot : capture.shots)
			{
				Value row(rapidjson::kObjectType);
				row.AddMember("offset", shot.offset, a);
				row.AddMember("field", shot.field, a);
				row.AddMember("draw", Text(doc, std::to_string(shot.draw)), a);
				row.AddMember("transfer", Text(doc, std::to_string(shot.transfer)), a);
				row.AddMember("renderer", Text(doc, shot.renderer), a);
				row.AddMember("api", Text(doc, shot.api), a);
				row.AddMember("status", Text(doc, shot.status), a);
				row.AddMember("width", shot.width, a);
				row.AddMember("height", shot.height, a);
				Value src(rapidjson::kArrayType);
				for (const auto edge : shot.src)
					src.PushBack(edge, a);
				row.AddMember("src", src, a);
				row.AddMember("pmode", reg(shot.pmode), a);
				row.AddMember("smode2", reg(shot.smode2), a);
				row.AddMember("dispfb", pair(shot.dispfb), a);
				row.AddMember("display", pair(shot.display), a);
				row.AddMember("interlaced", shot.interlaced, a);
				row.AddMember("newPicture", shot.newPicture, a);
				row.AddMember("registersChanged", shot.registersChanged, a);
				row.AddMember("deferred", shot.deferred, a);
				row.AddMember("interlaceMode", shot.interlaceMode, a);
				row.AddMember("interlaceField", shot.interlaceField, a);
				shots.PushBack(row, a);
				if (!shot.rgba.empty() && !job.evidence->Add("shot", shot.offset, "image", std::move(shot.rgba)))
					return false;
			}
			doc.AddMember("shots", shots, a);
			return capture.complete;
		}

		bool SealCode(Document& doc)
		{
			auto& a = doc.GetAllocator();
			Value events(rapidjson::kArrayType);
			bool all = !PineCode::Events().empty();
			const auto hex = [&](u32 value) { return Text(doc, fmt::format("{:08x}", value)); };
			for (const auto& ev : PineCode::Events())
			{
				Value row(rapidjson::kObjectType);
				row.AddMember("addr", hex(ev.addr), a);
				row.AddMember("expected", hex(ev.expected), a);
				row.AddMember("dispatched", ev.dispatched, a);
				row.AddMember("completed", ev.completed, a);
				row.AddMember("visits", ev.visits, a);
				if (ev.dispatched)
				{
					row.AddMember("pc", hex(ev.pc), a);
					row.AddMember("word", hex(ev.word), a);
					row.AddMember("cycle", Text(doc, std::to_string(ev.cycle)), a);
					row.AddMember("compiled", ev.compiled, a);
					row.AddMember("translation", ev.translation, a);
					row.AddMember("slot", ev.slot, a);
					if (ev.expected == PineCode::JR_RA)
						row.AddMember("returnAddress", hex(ev.returnAddress), a);
					if (ev.completed)
						row.AddMember("successor", hex(ev.successor), a);
				}
				all &= ev.completed && ev.word == ev.expected && ev.visits > 0;
				events.PushBack(row, a);
			}
			const bool guard = PineRetire::GuardTripped();
			const bool gap = guard || PineCode::Gap();
			doc.AddMember("execution", events, a);
			doc.AddMember("codeGap", Text(doc, guard ? "image" : PineCode::Reason()), a);
			doc.AddMember("executedAll", all && !gap, a);
			PineCode::Reset();
			return !gap;
		}

		bool Snapshot(Interval& job)
		{
			const u32 offset = s_frame - job.first;
			auto& snaps = job.manifest["snap"];
			if (job.next >= snaps.Size() || snaps[job.next].GetUint() != offset)
				return true;
			if (!eeMem || Ps2MemSize::ExposedRam != Ps2MemSize::MainRam)
				return false;
			auto& bytes = job.buffers[job.next++];
			std::memcpy(bytes.data(), eeMem->Main, bytes.size());
			const auto validity = fmt::format(R"({{"range":["ee.ram","00000000",{}],"backing":"ee-main","offset":0,"generation":{}}})" "\n",
				bytes.size(), job.manifest["epoch"].GetUint());
			return job.evidence->Add("snapshot", offset, "ram", std::move(bytes)) &&
			       job.evidence->Add("validity", offset, "mapping", {validity.begin(), validity.end()});
		}

		std::string Bytes(u32 value)
		{
			return fmt::format("{:02x}{:02x}{:02x}{:02x}", value & 255, (value >> 8) & 255, (value >> 16) & 255, value >> 24);
		}

		std::string Hit(const PineRetire::Event& event, std::string_view call)
		{
			return fmt::format(R"({{"id":{},"pc":"{:08x}","word":"{:08x}","addr":"{:08x}","old":"{}","new":"{}","call":"{}"}})",
				event.id, event.pc, event.word, event.addr, Bytes(event.before), Bytes(event.after), call);
		}

		std::string Caller(const PineRetire::Event& event)
		{
			return event.parent && event.caller != UINT32_MAX ? fmt::format("{:08x}", event.caller) : "unknown";
		}

		std::string Event(const PineRetire::Event& e, u32 id, u32 epoch)
		{
			using PineRetire::Kind;
			auto parents = id == 1 ? std::string() : std::to_string(id - 1);
			if (e.parent && e.parent < id - 1)
				parents += "," + std::to_string(e.parent);
			const auto thread = e.thread == UINT32_MAX ? "unknown" : fmt::format("T{}.{}", e.thread, e.context);
			auto line = fmt::format(R"({{"id":{},"source":"ee","seq":{},"parents":[{}],"thread":"{}","cycle":"{}",)",
				id, id, parents, thread, e.cycle);
			if (e.kind == Kind::Gap)
				return line + fmt::format(R"("kind":"gap","reason":"{}"}})" "\n", e.reason);
			if (e.kind == Kind::Call || e.kind == Kind::Return)
				return line + fmt::format(R"("kind":"{}","pc":"{:08x}","word":"{:08x}","target":"{:08x}","link":"{:08x}","sp":"{:08x}"}})" "\n",
					e.kind == Kind::Call ? "call" : "return", e.pc, e.word, e.target, e.link, e.sp);

			std::string stack;
			auto events = PineRetire::Events();
			for (u32 parent = e.parent; parent && parent < id; parent = events[parent - 1].parent)
				stack = std::to_string(parent) + (stack.empty() ? "" : ",") + stack;
			line += fmt::format(R"("kind":"{}","va":"{:08x}","after":"{:08x}","generation":{},"mask":"ffffffff","stack":[{}],"continuous":{},"branch":"{}","slot":{},)",
				e.load ? "load" : "store", e.va, e.successor, epoch, stack, !stack.empty(),
				e.slot ? fmt::format("{:08x}", e.pc - 4) : "none", e.slot);
			if (e.reason || e.thread != UINT32_MAX)
			{
				line += fmt::format(R"("context":{{"sp":"{:08x}","status":"{:08x}","cause":"{:08x}","epc":"{:08x}",{}"stack":"{:08x}","size":{},{}"reason":"{}"}},)",
					e.sp, e.status, e.cause, e.epc, e.observed == UINT32_MAX ? "" : fmt::format(R"("scheduled":{},)", e.observed),
					e.stack, e.size, e.invalid == UINT32_MAX ? "" : fmt::format(R"("invalid":{},)", e.invalid), e.reason ? e.reason : "user");
			}
			if (e.prior_word)
				line += fmt::format(R"("prior":"{:08x}",)", e.prior_word);
			if (e.load)
				line += fmt::format(R"("pc":"{:08x}","word":"{:08x}","addr":"{:08x}","value":"{}","occurrence":0,"call":"{}"}})",
					e.pc, e.word, e.addr, Bytes(e.after), Caller(e));
			else
				line += fmt::format(R"("hit":{}}})", Hit(e, Caller(e)));
			line.push_back('\n');
			return line;
		}
	} // namespace

	void DescribeConfig(Document& doc)
	{
		auto& a = doc.GetAllocator();
		Value config(rapidjson::kObjectType);
		config.AddMember("ee", Text(doc, Cpu == &intCpu ? "interpreter" : "arm64"), a);
		config.AddMember("iop", Text(doc, psxCpu == &psxInt ? "interpreter" : "arm64"), a);
		doc.AddMember("config", config, a);
		if (!Entry::Internal::IsRunner())
			return;
		const auto renderer = GSGetCurrentRenderer();
		const auto mode = IopThread::GetMode();
		Value runtime(rapidjson::kObjectType);
		runtime.AddMember("binary", Text(doc, Entry::Binary()), a);
		runtime.AddMember("source", Text(doc, BuildVersion::GitHash), a);
		runtime.AddMember("bios", Text(doc, fmt::format("{:08x}", BiosChecksum)), a);
		runtime.AddMember("fastmem", bool(CHECK_FASTMEM), a);
		runtime.AddMember("cache", bool(CHECK_CACHE), a);
		runtime.AddMember("vu0", bool(EmuConfig.Cpu.Recompiler.EnableVU0), a);
		runtime.AddMember("vu1", bool(REC_VU1), a);
		runtime.AddMember("mtvu", bool(THREAD_VU1), a);
		runtime.AddMember("iopThread", Text(doc, mode == IopThreadMode::Off ? "off" :
			mode == IopThreadMode::Lockstep ? "lockstep" : "threaded"), a);
		runtime.AddMember("gsSplit", bool(GSConfig.BackThreadResolved), a);
		runtime.AddMember("renderer", Text(doc, renderer == GSRendererType::Null ? "null" :
			renderer == GSRendererType::NullHW ? "nullhw" : renderer == GSRendererType::SW ? "software" : "hardware"), a);
		runtime.AddMember("api", static_cast<u32>(GSGetCurrentRenderAPI()), a);
		runtime.AddMember("cycleRate", Text(doc, std::to_string(EmuConfig.Speedhacks.EECycleRate)), a);
		runtime.AddMember("cycleSkip", u32(EmuConfig.Speedhacks.EECycleSkip), a);
		runtime.AddMember("dynamicRate", bool(EmuConfig.Speedhacks.DynamicEECycleRate), a);
		doc.AddMember("runtime", runtime, a);
	}

	bool AddInputReceipt(Document& doc)
	{
		auto& a = doc.GetAllocator();
		if (doc["kind"] == "load")
			s_plan.CopyFrom(doc["request"]["pad"], s_plan.GetAllocator());
		if (!s_plan.IsArray())
			return false;
		doc.AddMember("padPlan", Value(s_plan, a), a);
		const auto pad = PadScript::GetDebuggerReceipt();
		Value result(rapidjson::kObjectType);
		result.AddMember("supported", pad.supported, a);
		if (pad.supported)
		{
			result.AddMember("frame", pad.frame, a);
			result.AddMember("loadSeq", pad.load_seq, a);
			result.AddMember("controlled", pad.controlled, a);
			result.AddMember("interrupted", pad.interrupted, a);
			result.AddMember("overflow", pad.overflow, a);
			Value latches(rapidjson::kArrayType);
			for (const auto& latch : pad.latches)
			{
				Value row(rapidjson::kObjectType);
				row.AddMember("frame", latch.frame, a);
				row.AddMember("seq", latch.seq, a);
				row.AddMember("pad", latch.pad + 1u, a);
				row.AddMember("cycle", Text(doc, std::to_string(latch.cycle)), a);
				row.AddMember("state", Text(doc, PadScript::FormatState(latch.state)), a);
				row.AddMember("active", latch.active, a);
				row.AddMember("polls", latch.polls, a);
				if (latch.polls)
				{
					row.AddMember("firstPollFrame", latch.first_poll_frame, a);
					row.AddMember("firstPollCycle", Text(doc, std::to_string(latch.first_poll_cycle)), a);
				}
				latches.PushBack(row, a);
			}
			result.AddMember("latches", latches, a);
			result.AddMember("droppedPolls", pad.dropped_polls, a);
			Value polls(rapidjson::kArrayType);
			polls.Reserve(static_cast<rapidjson::SizeType>(pad.polls.size()), a);
			for (const auto& poll : pad.polls)
			{
				constexpr char hex[] = "0123456789abcdef";
				char reply[2 * sizeof(poll.reply)];
				for (u8 i = 0; i < poll.size; i++)
				{
					reply[2 * i] = hex[poll.reply[i] >> 4];
					reply[2 * i + 1] = hex[poll.reply[i] & 15];
				}
				Value row(rapidjson::kArrayType);
				row.Reserve(4, a);
				row.PushBack(poll.latch, a);
				row.PushBack(poll.frame, a);
				row.PushBack(Text(doc, std::to_string(poll.cycle)), a);
				row.PushBack(Text(doc, std::string_view(reply, 2 * poll.size)), a);
				polls.PushBack(row, a);
			}
			result.AddMember("polls", polls, a);
		}
		doc.AddMember("padReceipt", result, a);
		const auto& digest = VMManager::GetCurrentELFDigest();
		if (!digest.empty())
			doc.AddMember("elfSha256", Text(doc, digest), a);
		return !pad.supported || (!pad.interrupted && !pad.overflow && pad.frame == s_frame);
	}

	bool Supported()
	{
		return Cpu && psxCpu && eeMem && Ps2MemSize::ExposedRam == Ps2MemSize::MainRam;
	}

	bool CanWatch()
	{
		if (!Supported() || CHECK_CACHE || IopThread::GetMode() != IopThreadMode::Off)
			return false;
#ifdef ARCH_ARM64
		if (Cpu == &recCpu)
			return true;
#endif
		return Cpu == &intCpu;
	}

	bool Active()
	{
		return s_interval != nullptr;
	}

	void Reset()
	{
		if (s_interval && s_interval->trace)
			PineTrace::Reset();
		if (s_interval && s_interval->packets)
			PinePacket::Cancel();
		if (s_interval && s_interval->draw)
			PineDraw::Cancel();
		if (s_interval && s_interval->shots)
			PineImage::Cancel();
		if (s_interval && s_interval->code)
			PineCode::Reset();
		if (s_interval && s_interval->watch)
			PineRetire::Reset();
		if (s_interval && (s_interval->watch || s_interval->code || s_interval->trace_ee))
			ResetTranslations();
		s_interval.reset();
		s_frame = 0;
		s_input = "unknown";
		s_plan = Document();
	}

	void SetInput(std::string digest)
	{
		s_input = std::move(digest);
	}

	std::string_view Input()
	{
		return s_input;
	}

	u32 Frame()
	{
		return s_frame;
	}

	bool OnVSync()
	{
		if (s_frame < UINT32_MAX)
			s_frame++;
		if (!s_interval)
			return false;
		auto& job = *s_interval;
		const u32 offset = s_frame - job.first;
		const auto& snaps = job.manifest["snap"];
		return offset >= job.frames || (job.next < snaps.Size() && snaps[job.next].GetUint() == offset);
	}

	const char* Begin(const Value& request, std::string_view owner, u32 epoch, Clock::time_point deadline, Origin origin)
	{
		if (Active() || owner.empty() || !Supported())
			return "unavailable";
		const bool watch = request.HasMember("watch");
		if (watch && !CanWatch())
			return "unsupported";
		const u32 frames = request["frames"].GetUint();
		if (s_frame > UINT32_MAX - frames || (s_input != "unknown" && s_frame + frames > 1800))
			return "quota";
		auto job = std::make_unique<Interval>();
		job->first = s_frame;
		job->deadline = deadline;
		job->frames = frames;
		job->watch = watch;
		job->packets = request.HasMember("packets");
		job->shots = request.HasMember("shots");
		job->draw = request.HasMember("draw");
		if (job->draw && !PineDraw::Supported())
			return "unsupported";
		job->trace = request.HasMember("channels");
		const u32 trace_limit = request.HasMember("traceLimit") ? request["traceLimit"].GetUint() : 16384;
		std::vector<std::string_view> channels;
		if (job->trace)
		{
			const auto catalog = PineTrace::Channels();
			for (const auto& name : request["channels"].GetArray())
			{
				const std::string_view key(name.GetString(), name.GetStringLength());
				if (std::none_of(catalog.begin(), catalog.end(), [key](const auto& c) { return !c.reason && key == c.name; }))
					return "unsupported";
				channels.push_back(key);
			}
		}
		job->code = !origin.code.empty();
		if ((job->shots && !PineImage::Supported()) || (job->code && !CanWatch()))
			return "unsupported";
		if (job->packets && !PinePacket::Supported())
			return "unsupported";
		const bool omit = request.HasMember("omitDraw") || request.HasMember("omitGroup");
		if ((omit || request.HasMember("series")) && (!PineDraw::CanOmit() || origin.load.empty() || !origin.edit.empty() || s_frame != 0))
			return "unsupported";
		PinePacket::Limits packet_limits{};
		packet_limits.sources = request.HasMember("sources");
		if (packet_limits.sources && !PinePacket::SourcesSupported())
			return "unsupported";
		packet_limits.vuMemory = request.HasMember("vuMemory") && request["vuMemory"].GetBool();
		const size_t packet_bytes = job->packets ? packet_limits.stream + packet_limits.metadata : 0;
		const u32 samples = request.HasMember("snap") ? request["snap"].Size() : 0;
		job->evidence = ReserveEvidence(owner, (job->shots ? PineImage::MAX_BYTES : 0) +
			(job->draw ? PineDraw::MAX_BYTES : 0) + packet_bytes +
			samples * (Ps2MemSize::MainRam + 256) + (watch ? EVENT_BYTES : 0) + (job->trace ? trace_limit * TRACE_BYTES : 0));
		if (!job->evidence)
			return "quota";
		auto& doc = job->manifest;
		doc.SetObject();
		auto& a = doc.GetAllocator();
		doc.AddMember("schema", 1u, a);
		doc.AddMember("v", 1u, a);
		doc.AddMember("op", "run", a);
		doc.AddMember("request", Value(request, a), a);
		doc.AddMember("n", request["n"].GetUint(), a);
		doc.AddMember("kind", "run", a);
		doc.AddMember("instance", Text(doc, owner), a);
		doc.AddMember("epoch", epoch, a);
		doc.AddMember("input", Text(doc, s_input), a);
		if (!origin.load.empty())
		{
			doc.AddMember("load", Text(doc, origin.load), a);
			doc.AddMember("image", Text(doc, origin.image), a);
			doc.AddMember("digest", Text(doc, origin.digest), a);
			if (!origin.edit.empty())
				doc.AddMember("edit", Text(doc, origin.edit), a);
		}
		DescribeConfig(doc);
		doc.AddMember("start", Value(request["at"], a), a);
		doc.AddMember("first", s_frame, a);
		doc.AddMember("frames", frames, a);
		doc.AddMember("snap", samples ? Value(request["snap"], a) : Value(rapidjson::kArrayType), a);
		Value valid(rapidjson::kArrayType);
		Value range(rapidjson::kArrayType);
		range.PushBack("ee.ram", a).PushBack("00000000", a).PushBack(Ps2MemSize::MainRam, a);
		valid.PushBack(range, a);
		doc.AddMember("valid", valid, a);
		const bool reads = request.HasMember("reads") && request["reads"].GetBool();
		doc.AddMember("reads", reads, a);
		const bool calls = request.HasMember("calls") && request["calls"].GetBool();
		doc.AddMember("calls", calls, a);
		Value coverage(rapidjson::kArrayType);
		if (samples)
			coverage.PushBack("scan", a);
		if (watch)
			coverage.PushBack("store32", a);
		if (reads)
			coverage.PushBack("reads32", a);
		if (calls)
			coverage.PushBack("calls", a);
		if (job->packets)
		{
			coverage.PushBack("packets", a);
			if (packet_limits.vuMemory)
				coverage.PushBack("vuMemory", a);
			doc.AddMember("vuMemory", packet_limits.vuMemory, a);
			if (request.HasMember("vuLaunch"))
			{
				const auto& interval = request["vuLaunch"];
				packet_limits.firstLaunch = interval[0].GetUint();
				packet_limits.launchCount = interval[1].GetUint();
				doc.AddMember("vuLaunch", Value(interval, a), a);
			}
			doc.AddMember("packets", Value(request["packets"], a), a);
		}
		if (job->shots)
			coverage.PushBack("shots", a);
		if (job->draw)
			coverage.PushBack("draw", a);
		if (job->trace)
			coverage.PushBack("trace", a);
		if (job->code)
		{
			coverage.PushBack("code.execution", a);
			doc.AddMember("codeRef", Text(doc, origin.code_ref), a);
		}
		doc.AddMember("coverage", coverage, a);
		const auto started = deadline - std::chrono::milliseconds(request["ms"].GetUint());
		doc.AddMember("startNs", Text(doc, std::to_string(std::chrono::duration_cast<std::chrono::nanoseconds>(started.time_since_epoch()).count())), a);
		for (u32 i = 0; i < samples; ++i)
			job->buffers.emplace_back(Ps2MemSize::MainRam);
		if (!Snapshot(*job))
			return "quota";
		if (Clock::now() >= deadline)
			return "timeout";
		if (watch)
		{
			const auto& plan = request["watch"];
			doc.AddMember("watch", Value(plan, a), a);
			std::vector<PineRetire::Range> ranges;
			for (const auto& item : plan[0].GetArray())
			{
				u32 addr;
				std::from_chars(item[1].GetString(), item[1].GetString() + 8, addr, 16);
				ranges.push_back({addr, item[2].GetUint()});
			}
			if (!PineRetire::Begin(ranges, plan[1] == "stop", reads, calls,
					!origin.load.empty() && origin.edit.empty() && PineOrder::Supported()))
				return "unsupported";
		}
		if (job->code && !PineCode::Begin(origin.code))
		{
			if (watch)
				PineRetire::Reset();
			return "unsupported";
		}
		if (job->packets || job->shots || job->draw)
			MTGS::WaitGS(false);
		const auto arm = [&] {
			if (job->shots)
			{
				std::vector<u32> offsets;
				for (const auto& offset : request["shots"].GetArray())
					offsets.push_back(offset.GetUint());
				if (!PineImage::Begin(offsets))
					return false;
			}
			if (job->draw)
			{
				const auto& window = request["draw"];
				std::vector<std::string_view> names;
				for (const auto& item : window[4].GetArray())
					names.emplace_back(item.GetString(), item.GetStringLength());
				if (!PineDraw::Begin(window[0].GetUint(), window[1].GetUint(), window[2].GetUint(), window[3].GetUint(), names, omit))
					return false;
			}
			if (job->packets && !PinePacket::Begin(request["packets"][0].GetUint(), request["packets"][1].GetUint(), packet_limits))
				return false;
			if (request.HasMember("series"))
			{
				std::vector<u32> schedule;
				for (const auto& block : request["series"].GetArray())
					for (const auto& item : block.GetArray())
						schedule.push_back(item.GetUint());
				if (!PineDraw::BeginSeries(frames, schedule))
					return false;
			}
			if (job->trace && !PineTrace::Begin(channels, trace_limit))
				return false;
			if (request.HasMember("traceSites"))
			{
				std::vector<u32> sites;
				for (const auto& site : request["traceSites"].GetArray())
					sites.push_back(site.GetUint());
				if (!PineTrace::SetSites(sites))
				{
					PineTrace::Reset();
					return false;
				}
			}
			return true;
		};
		if (!arm())
		{
			if (job->packets)
				PinePacket::Cancel();
			if (job->shots)
				PineImage::Cancel();
			if (job->draw)
				PineDraw::Cancel();
			if (job->code)
				PineCode::Reset();
			if (watch)
				PineRetire::Reset();
			return "unavailable";
		}
		job->trace_ee = job->trace && PineTrace::EEInstructions();
		if (watch || job->code || job->trace_ee)
			ResetTranslations();
		if (const auto proof = PineOrder::Result(); proof.armed)
		{
			bool monitored = false;
			if (reads)
			{
				for (const auto& item : request["watch"][0].GetArray())
				{
					u32 base = 0;
					std::from_chars(item[1].GetString(), item[1].GetString() + 8, base, 16);
					monitored |= proof.addr - base < item[2].GetUint();
				}
			}
			if (!monitored || !proof.edited)
				PineOrder::Reset();
		}
		s_interval = std::move(job);
		return nullptr;
	}

	std::string Seal(std::string_view token, const char* failure)
	{
		auto& job = *s_interval;
		auto& doc = job.manifest;
		auto& a = doc.GetAllocator();
		const bool store = job.watch && PineRetire::Stopped();
		const bool at_end = s_frame - job.first == job.frames;
		if (!failure && !store && !at_end && job.next < job.manifest["snap"].Size() &&
			job.manifest["snap"][job.next].GetUint() == s_frame - job.first && Snapshot(job))
		{
			if (Clock::now() < job.deadline)
				return {};
			failure = "timeout";
		}
		if (!failure && !store && (!at_end || !Snapshot(job)))
			failure = "incomplete";

		if (job.packets || job.shots || job.draw)
			MTGS::WaitGS(false);
		if (job.draw && !SealProducts(job) && !failure)
			failure = "incomplete";
		if (job.trace && !SealTrace(job) && !failure)
			failure = "incomplete";
		if (job.shots && !SealShots(job) && !failure)
			failure = "incomplete";
		if (job.code && !SealCode(doc) && !failure)
			failure = "incomplete";
		if (job.packets)
		{
			auto packet = PinePacket::End();
			Value summary(rapidjson::kObjectType);
			summary.AddMember("fields", packet.fields, a);
			summary.AddMember("seen", packet.seen, a);
			summary.AddMember("retained", packet.retained, a);
			summary.AddMember("lost", packet.lost, a);
			summary.AddMember("unjoined", packet.unjoined, a);
			summary.AddMember("ambiguous", packet.ambiguous, a);
			summary.AddMember("firstGap", packet.firstGap, a);
			summary.AddMember("overflow", packet.overflow, a);
			summary.AddMember("complete", packet.complete, a);
			doc.AddMember("graphics", summary, a);
			if ((!job.evidence->Add("stream", 0, "stream", std::move(packet.stream)) ||
					!job.evidence->Add("packet", 0, "events", std::move(packet.events)) || !packet.complete) && !failure)
				failure = "incomplete";
		}

		PineRetire::Counts counts{};
		std::string hit;
		if (job.watch)
		{
			PineRetire::End();
			ResetTranslations();
			counts = PineRetire::GetCounts();
			auto events = PineRetire::Events();
			std::vector<u8> bytes;
			bytes.reserve(std::min<size_t>(EVENT_BYTES, events.size() * 400));
			u32 n = 0;
			for (const auto& event : events)
			{
				const auto line = Event(event, n + 1, doc["epoch"].GetUint());
				if (line.size() > EVENT_BYTES - bytes.size())
					break;
				bytes.insert(bytes.end(), line.begin(), line.end());
				n++;
			}
			if (n < counts.retained)
				counts.first_gap = n + 1;
			counts.lost += counts.retained - n;
			counts.retained = n;
			if (store && !counts.lost && n > 0 && n == events.size() &&
				events.back().kind == PineRetire::Kind::Access && !events.back().load)
			{
				const auto& event = events.back();
				hit = ",\"hit\":" + Hit(event, Caller(event));
				if (event.prior_word)
					hit += fmt::format(R"(,"prior":"{:08x}")", event.prior_word);
			}
			if ((!job.evidence->Add("events", 0, "events", std::move(bytes)) ||
					counts.lost || counts.overflow || (store && hit.empty())) && !failure)
				failure = "incomplete";
			PineRetire::Reset();
		}
		else if (job.code || job.trace_ee)
			ResetTranslations();
		// A producer guard stays installed while the controller inspects the stop.
		// Only the later run carrying its single authorized edit publishes the proof.
		if (const auto proof = PineOrder::Result(); proof.armed && proof.edited)
		{
			Value order(rapidjson::kObjectType);
			order.AddMember("producer", proof.producer, a);
			order.AddMember("edited", proof.edited, a);
			order.AddMember("addr", Text(doc, fmt::format("{:08x}", proof.addr)), a);
			order.AddMember("value", Text(doc, Bytes(proof.value)), a);
			order.AddMember("pageSize", proof.pageSize, a);
			const char* method = Cpu == &intCpu ? "interpreter" : proof.fastmem ? "arm64.fastmem" : "arm64.softmem";
			order.AddMember("method", Text(doc, method), a);
			if (proof.fastmem)
				order.AddMember("aliases", proof.aliases, a);
			order.AddMember("observed", proof.observed, a);
			order.AddMember("gap", proof.gap, a);
			if (proof.gap)
			{
				order.AddMember("reason", Text(doc, proof.reason), a);
				if (proof.faultOffset != UINT32_MAX)
					order.AddMember("faultOffset", Text(doc, fmt::format("{:08x}", proof.faultOffset)), a);
			}
			order.AddMember("clean", proof.clean && !failure, a);
			if (proof.observed)
			{
				order.AddMember("pc", Text(doc, fmt::format("{:08x}", proof.pc)), a);
				order.AddMember("loaded", Text(doc, Bytes(proof.loaded)), a);
				order.AddMember("cycle", Text(doc, std::to_string(proof.cycle)), a);
			}
			doc.AddMember("page", order, a);
			PineOrder::Reset();
		}
		Value totals(rapidjson::kObjectType);
		totals.AddMember("seen", counts.seen, a);
		totals.AddMember("filtered", counts.filtered, a);
		totals.AddMember("retained", counts.retained, a);
		totals.AddMember("lost", counts.lost, a);
		totals.AddMember("firstGap", counts.first_gap, a);
		totals.AddMember("overflow", counts.overflow, a);
		totals.AddMember("unjoined", 0u, a);
		totals.AddMember("ambiguous", 0u, a);
		doc.AddMember("counts", totals, a);
		doc.AddMember("at", Text(doc, token), a);
		doc.AddMember("frame", s_frame, a);
		if (doc.HasMember("load") && !AddInputReceipt(doc) && !failure)
			failure = "incomplete";
		Value bounds(rapidjson::kArrayType);
		bounds.PushBack(job.first, a).PushBack(s_frame + (!at_end ? 1u : 0u), a);
		doc.AddMember("bounds", bounds, a);
		if (counts.first_gap)
		{
			Value gap(rapidjson::kObjectType);
			gap.AddMember("source", "ee", a);
			gap.AddMember("seq", counts.first_gap, a);
			gap.AddMember("reason", "capacity", a);
			doc.AddMember("firstGap", gap, a);
		}
		doc.AddMember("endNs", Text(doc, std::to_string(std::chrono::duration_cast<std::chrono::nanoseconds>(
			Clock::now().time_since_epoch()).count())), a);
		const char* reason = store ? "store" : "frames";
		doc.AddMember("complete", !failure && job.next == doc["snap"].Size(), a);
		doc.AddMember("reason", Text(doc, failure ? failure : reason), a);
		bool timed_out = false;
		const auto ref = job.evidence->Publish(doc, failure ? Clock::time_point::max() : job.deadline, &timed_out);
		s_interval.reset();
		if (timed_out)
			failure = "timeout";
		if (ref.empty())
			failure = "incomplete";
		if (failure)
			return fmt::format(R"({{"ok":false,"error":"{}","effect":"advanced","at":"{}"{}}})", failure, token,
				ref.empty() ? "" : fmt::format(R"(,"ref":"{}")", ref));
		return fmt::format(R"({{"ok":true,"at":"{}","frame":{},"reason":"{}","ref":"{}"{}}})",
			token, s_frame, reason, ref, hit);
	}
} // namespace PineDebug::Run
