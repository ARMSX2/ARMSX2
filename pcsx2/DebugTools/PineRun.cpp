// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "DebugTools/PineRun.h"

#include "Catalog/Json.h"
#include "Config.h"
#include "DebugTools/PineArtifacts.h"
#include "DebugTools/PineRetire.h"
#include "DebugTools/PineSession.h"
#include "DebugTools/PineOrder.h"
#include "DebugTools/PinePacket.h"
#include "MTGS.h"
#include "IopThread/IopThreadVm.h"
#include "R3000A.h"
#include "R5900.h"
#include "VMManager.h"
#include "vtlb.h"

#include "fmt/format.h"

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
			std::vector<std::vector<u8>> buffers;
		};

		std::unique_ptr<Interval> s_interval;
		u32 s_frame = 0;
		std::string s_input = "unknown";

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
		if (s_interval && s_interval->packets)
			PinePacket::Cancel();
		if (s_interval && s_interval->watch)
		{
			PineRetire::Reset();
			ResetTranslations();
		}
		s_interval.reset();
		s_frame = 0;
		s_input = "unknown";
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
		if (job->packets && !PinePacket::Supported())
			return "unsupported";
		PinePacket::Limits packet_limits{};
		packet_limits.vuMemory = request.HasMember("vuMemory") && request["vuMemory"].GetBool();
		const size_t packet_bytes = job->packets ? packet_limits.stream + packet_limits.metadata : 0;
		const u32 samples = request.HasMember("snap") ? request["snap"].Size() : 0;
		job->evidence = ReserveEvidence(owner, packet_bytes + samples * (Ps2MemSize::MainRam + 256) + (watch ? EVENT_BYTES : 0));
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
		Value config(rapidjson::kObjectType);
		config.AddMember("ee", Text(doc, Cpu == &intCpu ? "interpreter" : "arm64"), a);
		config.AddMember("iop", Text(doc, psxCpu == &psxInt ? "interpreter" : "arm64"), a);
		doc.AddMember("config", config, a);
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
			if (!PineRetire::Begin(ranges, plan[1] == "stop", reads, calls))
				return "unsupported";
			ResetTranslations();
		}
		if (job->packets)
		{
			MTGS::WaitGS(false);
			const auto& plan = request["packets"];
			if (!PinePacket::Begin(plan[0].GetUint(), plan[1].GetUint(), packet_limits))
			{
				if (watch)
				{
					PineRetire::Reset();
					ResetTranslations();
				}
				return "unavailable";
			}
		}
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
			if (!monitored)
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

		if (job.packets)
		{
			MTGS::WaitGS(false);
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
		if (const auto proof = PineOrder::Result(); proof.armed)
		{
			Value order(rapidjson::kObjectType);
			order.AddMember("addr", Text(doc, fmt::format("{:08x}", proof.addr)), a);
			order.AddMember("value", Text(doc, Bytes(proof.value)), a);
			order.AddMember("pageSize", proof.pageSize, a);
			order.AddMember("method", Text(doc, Cpu == &intCpu ? "interpreter" : "arm64.softmem"), a);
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
