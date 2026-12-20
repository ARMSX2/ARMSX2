// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "DebugTools/PineMachine.h"
#include "DebugTools/PineModules.h"
#include "DebugTools/PineFrames.h"
#include "DebugTools/PineSession.h"
#include "DebugTools/PineRetire.h"
#include "DebugTools/PineRun.h"
#include "DebugTools/PineStep.h"
#include "DebugTools/PinePoint.h"
#include "DebugTools/PineRegister.h"
#include "DebugTools/PineGS.h"
#include "DebugTools/PineDraw.h"
#include "DebugTools/PineTrace.h"
#include "DebugTools/PineArtifacts.h"
#include "DebugTools/PineCheckpoint.h"
#include "DebugTools/PineEntry.h"
#include "DebugTools/PineOrder.h"
#include "DebugTools/PinePacket.h"
#include "DebugTools/PineImage.h"
#include "SIO/Pad/PadScript.h"
#include "common/Error.h"
#include "common/SHA256.h"
#include "DebugTools/PineInspect.h"

#include <atomic>

#include "Achievements.h"
#include "Catalog/Json.h"
#include "Counters.h"
#include "DebugTools/Breakpoints.h"
#include "DebugTools/Debug.h"
#include "DebugTools/MIPSAnalyst.h"
#include "IopThread/IopThreadVm.h"
#include "MTVU.h"
#include "R3000A.h"
#include "R5900.h"
#include "VMManager.h"
#include "vtlb.h"

#include "common/StringUtil.h"
#include "fmt/format.h"

#include <algorithm>
#include <bit>
#include <charconv>
#include <cstring>
#include <map>
#include <optional>

namespace PineDebug
{
	namespace
	{
		std::optional<IopThread::VmHold> s_batch;

		bool Stopped()
		{
			return VMManager::GetState() == VMState::Paused;
		}

		void InvalidateCode(BreakPointCpu cpu, u32 address, u32 size)
		{
			const u32 words = ((address & 3) + size + 3) / 4;
			if (cpu == BREAKPOINT_EE)
				Cpu->Clear(address & ~3u, words);
			else
				psxCpu->Clear(address & ~3u, words);
		}
	} // namespace

	bool BeginMemoryBatch()
	{
		if (s_batch || (!Stopped() && VMManager::GetState() != VMState::Running) ||
			Achievements::IsHardcoreModeActive() || !vtlb_private::vtlbdata.vmap)
			return false;
		s_batch.emplace();
		if (THREAD_VU1)
			vu1Thread.WaitVU();
		return true;
	}

	bool LegacyMemory(uint32_t address, uint32_t width, bool write, uint64_t& value)
	{
		if (!s_batch || (width != 1 && width != 2 && width != 4 && width != 8) || address > UINT32_MAX - (width - 1))
			return false;
		uint64_t old = 0;
		if (!vtlb_memSafeReadBytes(address, &old, width))
			return false;
		if (!write)
		{
			value = old;
			return true;
		}
		if (!vtlb_memSafeWriteBytes(address, &value, width))
			return false;
		// A scalar can straddle two non-contiguous VTLB pages.
		while (width)
		{
			const auto page = vtlb_private::vtlbdata.vmap[address >> vtlb_private::VTLB_PAGE_BITS];
			const uptr pointer = page.assumePtr(address);
			const u32 size = std::min(width, vtlb_private::VTLB_PAGE_SIZE - (address & vtlb_private::VTLB_PAGE_MASK));
			const uptr ee = pointer - reinterpret_cast<uptr>(eeMem);
			const uptr iop = pointer - reinterpret_cast<uptr>(iopMem);
			if (ee < Ps2MemSize::ExposedRam && Cpu)
				InvalidateCode(BREAKPOINT_EE, static_cast<u32>(ee), size);
			if (iop < Ps2MemSize::ExposedIopRam && psxCpu)
				InvalidateCode(BREAKPOINT_IOP, static_cast<u32>(iop), size);
			address += size;
			width -= size;
		}
		return true;
	}

	void EndMemoryBatch()
	{
		s_batch.reset();
	}

#ifdef ENABLE_PINE_DEBUGGER
	namespace
	{
		using rapidjson::Document;
		using rapidjson::Value;
		using Text = std::string_view;

		Text String(const Value& value)
		{
			return value.IsString() ? Text(value.GetString(), value.GetStringLength()) : Text();
		}

		bool Hex(const Value& value, size_t digits)
		{
			const Text text = String(value);
			return text.size() == digits && text.find_first_not_of("0123456789abcdef") == Text::npos;
		}

		u32 Address(const Value& value)
		{
			const Text text = String(value);
			u32 result = 0;
			std::from_chars(text.data(), text.data() + text.size(), result, 16);
			return result;
		}

		bool Count(const Value& value, u32 limit)
		{
			return value.IsUint() && value.GetUint() && value.GetUint() <= limit;
		}

		bool Range(const Value& range, u32 limit)
		{
			return range.IsArray() && range.Size() == 3 && (range[0] == "ee.ram" || range[0] == "iop.ram") &&
			       Hex(range[1], 8) && Count(range[2], limit) && Address(range[1]) <= UINT32_MAX - (range[2].GetUint() - 1);
		}

		bool ValidSpans(const Value& spans, bool write)
		{
			if (!spans.IsArray() || spans.Empty() || spans.Size() > (write ? 16u : 32u))
				return false;
			u32 remaining = write ? 256 : 4096;
			for (const auto& item : spans.GetArray())
			{
				if (write && (!item.IsArray() || item.Size() != 3))
					return false;
				const auto& range = write ? item[0] : item;
				if (!Range(range, remaining))
					return false;
				const u32 length = range[2].GetUint();
				if (write && (!Hex(item[1], length * 2) || !Hex(item[2], length * 2)))
					return false;
				remaining -= length;
			}
			return true;
		}
	} // namespace

	static std::optional<u32> RegisterID(const Value& request)
	{
		const auto cpu = request["cpu"] == "iop" ? BREAKPOINT_IOP : BREAKPOINT_EE;
		const auto group = request.HasMember("group") ? String(request["group"]) : Text("GPR");
		return PineRegister::Id(cpu, group, request["index"].GetUint());
	}

	static bool ValidPointPolicy(const Value& r, bool watch, size_t& options)
	{
		if (r.HasMember("change"))
		{
			if (!watch || !r.HasMember("access") || r["access"] != "write" || !r["change"].IsBool())
				return false;
			++options;
		}
		if (r.HasMember("afterAccess"))
		{
			if (!watch || !r["afterAccess"].IsBool() ||
				(r["afterAccess"].GetBool() && r.HasMember("change") && r["change"].GetBool()))
				return false;
			++options;
		}
		for (const char* key : {"enabled", "log", "continue"})
		{
			if (!r.HasMember(key))
				continue;
			if (!r[key].IsBool())
				return false;
			++options;
		}
		for (const char* key : {"format", "description"})
		{
			if (!r.HasMember(key))
				continue;
			const auto value = String(r[key]);
			if (!r[key].IsString() || value.size() > 256 ||
				!std::all_of(value.begin(), value.end(), [](char c) { return c >= ' ' && c <= '~'; }))
				return false;
			++options;
		}
		if (r.HasMember("format") && (!r.HasMember("log") || !r["log"].GetBool()))
			return false;
		if (r.HasMember("condition"))
		{
			const auto condition = String(r["condition"]);
			if (condition.empty() || condition.size() > 256 ||
				!std::all_of(condition.begin(), condition.end(), [](char c) { return c >= ' ' && c <= '~'; }))
				return false;
			++options;
		}
		if (r.HasMember("maxHits"))
		{
			if (!r["maxHits"].IsUint())
				return false;
			++options;
		}
		if (!watch && r.HasMember("temporary"))
		{
			if (!r["temporary"].IsBool() || (r["temporary"].GetBool() &&
				((r.HasMember("maxHits") && r["maxHits"].GetUint()) ||
				 (r.HasMember("continue") && r["continue"].GetBool()))))
				return false;
			++options;
		}
		return true;
	}

	static bool ValidProfile(const Value& r)
	{
		if (!r["serial"].IsString() || String(r["serial"]).size() > 128 ||
			!Hex(r["crc"], 8) || !Hex(r["elfSha256"], 64) || !Hex(r["guard"], 64) ||
			String(r["guard"]).find_first_not_of('0') == Text::npos)
			return false;
		const auto& points = r["points"];
		if (!points.IsArray() || points.Empty() || points.Size() > 16)
			return false;
		u32 remaining = 256 * 1024;
		for (const auto& p : points.GetArray())
		{
			if (!p.IsObject() || !p.HasMember("sha256") || !Hex(p["sha256"], 64))
				return false;
			const bool watch = p.HasMember("range");
			size_t fields = watch ? 3 : 2;
			if (!ValidPointPolicy(p, watch, fields) || fields != p.MemberCount() ||
				(p.HasMember("continue") && p["continue"].GetBool() && (!p.HasMember("log") || !p["log"].GetBool())))
				return false;
			if (watch)
			{
				if (!p.HasMember("access") || !Range(p["range"], std::min(remaining, 65536u)) ||
					(p["range"][0] == "ee.ram") != (r["cpu"] == "ee") ||
					(p["access"] != "read" && p["access"] != "write" && p["access"] != "both"))
					return false;
				remaining -= p["range"][2].GetUint();
			}
			else
			{
				if (!p.HasMember("addr") || !Hex(p["addr"], 8) || (Address(p["addr"]) & 3) || remaining < 4)
					return false;
				remaining -= 4;
			}
		}
		return true;
	}

	static bool ParsePadState(Text text, PadScript::PadFrame* state)
	{
		// Script files allow comments and numeric prefixes. A request must consume every byte.
		std::string error;
		if (text.size() > 1024 || text.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789:+- \t\r") != Text::npos ||
			!PadScript::ParseState(text, state, &error))
			return false;

		text.remove_prefix(text.find_first_not_of(" \t\r"));
		const size_t end = text.find_first_of(" \t\r");
		if (end != Text::npos && text.find_first_not_of("0123456789 \t\r", end) != Text::npos)
			return false;
		const Text buttons = text.substr(0, end);
		if (buttons == "-")
			return true;
		if (std::count(buttons.begin(), buttons.end(), '+') + 1 != std::popcount(state->pressed))
			return false;
		for (size_t pos = buttons.find(':'); pos != Text::npos; pos = buttons.find(':', pos + 1))
		{
			if (buttons.find_first_not_of("0123456789", pos + 1) != buttons.find('+', pos + 1))
				return false;
		}
		return true;
	}

	bool ValidRequest(const Value& r)
	{
		if (!r.IsObject() || !r.HasMember("op"))
			return false;
		const Text op = String(r["op"]);
		auto fields = [&](std::initializer_list<const char*> keys, size_t options = 0) {
			if (r.MemberCount() != keys.size() + options + 1 + r.HasMember("i") + r.HasMember("n"))
				return false;
			return std::all_of(keys.begin(), keys.end(), [&](const char* key) { return r.HasMember(key); });
		};
		if (op == "pause" || op == "close" || op == "sample" || op == "info")
			return fields({});
		if (op == "samplePoints")
		{
			const bool continued = r.HasMember("publication");
			return fields({"cpu", "offset", "limit"}, continued) && (r["cpu"] == "ee" || r["cpu"] == "iop") &&
			       r["offset"].IsUint() && r["offset"].GetUint() < 256 && Count(r["limit"], 24) &&
			       (continued ? r["offset"].GetUint() && Count(r["publication"], UINT32_MAX) : !r["offset"].GetUint());
		}
		if (!r.HasMember("at") || String(r["at"]).empty() || String(r["at"]).size() > 21)
			return false;
		if (ValidInspect(r))
			return true;
		if (op == "load")
		{
			if (!fields({"at", "input", "image", "pad"}) || !Hex(r["input"], 64) ||
				!r["image"].IsArray() || r["image"].Size() > 16 || !r["pad"].IsArray() || r["pad"].Size() > 256)
				return false;
			u32 remaining = 16 * 1024 * 1024;
			for (const auto& span : r["image"].GetArray())
			{
				if (!Range(span, remaining) || span[0] != "ee.ram" || (Address(span[1]) & 3) ||
					(span[2].GetUint() & 3) || Address(span[1]) > Ps2MemSize::MainRam - span[2].GetUint())
					return false;
				remaining -= span[2].GetUint();
			}
			u32 previous = 0;
			for (const auto& row : r["pad"].GetArray())
			{
				if (!row.IsArray() || row.Size() != 3 || !row[0].IsUint() || row[0].GetUint() > 1800 ||
					!Count(row[1], PadScript::MAX_PADS))
					return false;
				const auto key = row[0].GetUint() * PadScript::MAX_PADS + row[1].GetUint();
				PadScript::PadFrame state;
				if (key <= previous || !ParsePadState(String(row[2]), &state))
					return false;
				previous = key;
			}
			return true;
		}
		if (op == "edit")
		{
			if (!fields({"at", "image", "writes"}, 1) || !Hex(r["image"], 64) || !ValidSpans(r["writes"], true))
				return false;
			for (const auto& item : r["writes"].GetArray())
			{
				const auto& range = item[0];
				if (range[0] != "ee.ram" || (Address(range[1]) & 3) || (range[2].GetUint() & 3))
					return false;
			}
			if (r.HasMember("code"))
				return r["code"].IsBool() && r["code"].GetBool();
			return r.HasMember("event") && Count(r["event"], UINT32_MAX) && r["writes"].Size() == 1 &&
			       r["writes"][0][0][2].GetUint() == 4;
		}
		if (op == "run")
		{
			if (!fields({"at", "frames", "ms"}, r.HasMember("snap") + r.HasMember("watch") + r.HasMember("reads") + r.HasMember("calls") + r.HasMember("packets") + r.HasMember("vuMemory") + r.HasMember("vuLaunch") + r.HasMember("shots") +
					r.HasMember("channels") + r.HasMember("traceLimit") + r.HasMember("draw") + r.HasMember("sources") + r.HasMember("omitDraw") + r.HasMember("omitGroup") +
					r.HasMember("series") + r.HasMember("traceSites")) ||
				!Count(r["frames"], 600) || !Count(r["ms"], 120000))
				return false;
			if (r.HasMember("snap"))
			{
				const auto& snap = r["snap"];
				if (!snap.IsArray() || snap.Empty() || snap.Size() > 4)
					return false;
				u32 minimum = 0;
				for (const auto& offset : snap.GetArray())
				{
					if (!offset.IsUint() || offset.GetUint() < minimum || offset.GetUint() > r["frames"].GetUint())
						return false;
					minimum = offset.GetUint() + 1;
				}
			}
			if (r.HasMember("draw"))
			{
				const auto& window = r["draw"];
				if (!window.IsArray() || window.Size() != 5 || !window[0].IsUint() || !window[1].IsUint() ||
					!window[2].IsUint() || !window[3].IsUint() ||
					u64(window[2].GetUint()) + window[3].GetUint() > r["frames"].GetUint() ||
					!window[4].IsArray() || window[4].Size() > PineDraw::MAX_PRODUCTS)
					return false;
				std::vector<Text> products;
				for (const auto& item : window[4].GetArray())
					products.push_back(String(item));
				if (!PineDraw::Valid(window[0].GetUint(), window[1].GetUint(), window[2].GetUint(), window[3].GetUint(), products))
					return false;
			}
			if (r.HasMember("traceLimit") && (!r.HasMember("channels") || !Count(r["traceLimit"], 16384)))
				return false;
			if (r.HasMember("channels"))
			{
				const auto& names = r["channels"];
				if (!names.IsArray() || names.Empty() || names.Size() > PineTrace::ChannelCount())
					return false;
				for (u32 i = 0; i < names.Size(); ++i)
				{
					const Text name = String(names[i]);
					if (name.empty() || name.size() > 32 || name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.") != Text::npos)
						return false;
					for (u32 j = 0; j < i; ++j)
						if (name == String(names[j]))
							return false;
				}
			}
			if (r.HasMember("traceSites"))
			{
				const auto& sites = r["traceSites"];
				if (!r.HasMember("channels") || !sites.IsArray() || sites.Empty() || sites.Size() > 64)
					return false;
				bool ee = false;
				for (const auto& name : r["channels"].GetArray())
					ee |= name == "ee.r5900" || name == "ee.cop1";
				if (!ee)
					return false;
				u32 next = 0;
				for (const auto& site : sites.GetArray())
				{
					if (!site.IsUint() || (site.GetUint() & 3) || site.GetUint() < next || site.GetUint() >= 0x2000000)
						return false;
					next = site.GetUint() + 4;
				}
			}
			if (r.HasMember("shots"))
			{
				const auto& shots = r["shots"];
				if (!shots.IsArray() || shots.Empty() || shots.Size() > PineImage::MAX_SHOTS)
					return false;
				u32 minimum = 0;
				for (const auto& offset : shots.GetArray())
				{
					if (!offset.IsUint() || offset.GetUint() < minimum || offset.GetUint() >= r["frames"].GetUint())
						return false;
					minimum = offset.GetUint() + 1;
				}
			}
			if (r.HasMember("vuMemory") && (!r.HasMember("packets") || !r["vuMemory"].IsBool()))
				return false;
			if (r.HasMember("vuLaunch"))
			{
				const auto& interval = r["vuLaunch"];
				if (!r.HasMember("vuMemory") || !r["vuMemory"].GetBool() || !interval.IsArray() ||
					interval.Size() != 2 || !interval[0].IsUint() || !Count(interval[1], 250000) ||
					interval[0].GetUint() > 250000 - interval[1].GetUint())
					return false;
			}
			if (r.HasMember("packets"))
			{
				const auto& plan = r["packets"];
				if (!plan.IsArray() || plan.Size() != 2 || !plan[0].IsUint() || !Count(plan[1], 600) ||
					plan[1].GetUint() > r["frames"].GetUint() || plan[0].GetUint() > r["frames"].GetUint() - plan[1].GetUint())
					return false;
			}
			if (r.HasMember("sources") && (!r["sources"].IsTrue() || !r.HasMember("packets") ||
				r["packets"][0].GetUint() != 0))
				return false;
			if (r.HasMember("series"))
			{
				const bool omit = r.HasMember("omitGroup");
				if (!fields({"at", "frames", "ms", "packets", "sources", "shots", "draw", "series"}, omit) ||
					(omit && !r["omitGroup"].IsTrue()) || !r["series"].IsArray())
					return false;
				const auto& w = r["draw"];
				const u32 frames = r["frames"].GetUint(), detail = r["packets"][1].GetUint();
				const u32 start = w[2].GetUint(), count = w[1].GetUint();
				if (start >= detail || detail > 4 || frames < start + 2 || count < 2 ||
					w[3].GetUint() != 1 || w[4].Size() != 1 || w[4][0] != "state" ||
					r["shots"].Size() < detail || (frames <= PineImage::MAX_SHOTS && r["shots"].Size() != frames))
					return false;
				for (u32 i = 0; i < detail; ++i)
					if (r["shots"][i].GetUint() != i)
						return false;
				if (!omit)
					return r["series"].Empty();
				u32 field = 0;
				u64 next = 1;
				for (const auto& block : r["series"].GetArray())
				{
					if (!block.IsArray() || field >= frames || block.Size() != std::min(128u, frames - field))
						return false;
					for (const auto& item : block.GetArray())
					{
						if (!item.IsUint())
							return false;
						const u64 first = item.GetUint();
						if ((field < start && first) || (field == start && first != u64(w[0].GetUint()) + 1) ||
							(first && (first < next || first + count - 1 > UINT32_MAX)))
							return false;
						if (first)
							next = first + count;
						++field;
					}
				}
				return field == frames;
			}
			if (r.HasMember("omitGroup"))
			{
				if (!fields({"at", "frames", "ms", "packets", "sources", "shots", "draw", "omitGroup"}) ||
					!r["omitGroup"].IsTrue() || r["frames"].GetUint() < 2 || r["frames"].GetUint() > 4 ||
					r["packets"][1].GetUint() != r["frames"].GetUint() || r["shots"].Size() != r["frames"].GetUint())
					return false;
				const auto& window = r["draw"];
				return window[1].GetUint() >= 2 && window[2].GetUint() == 0 && window[3].GetUint() == 1 &&
					window[4].Size() == 1 && window[4][0] == "state";
			}
			if (r.HasMember("omitDraw"))
			{
				if (!fields({"at", "frames", "ms", "packets", "sources", "shots", "draw", "omitDraw"}) ||
					!r["omitDraw"].IsTrue() || r["frames"].GetUint() > 2 ||
					r["packets"][1].GetUint() != r["frames"].GetUint() || r["shots"].Size() != 1 ||
					r["shots"][0].GetUint() != r["frames"].GetUint() - 1)
					return false;
				const auto& window = r["draw"];
				return window[1].GetUint() == 1 && window[2].GetUint() == 0 && window[3].GetUint() == 1 &&
					window[4].Size() == 1 && window[4][0] == "state";
			}
			if (!r.HasMember("watch"))
				return !r.HasMember("reads") && !r.HasMember("calls");
			const auto& watch = r["watch"];
			if (!watch.IsArray() || watch.Size() != 2 || (watch[1] != "log" && watch[1] != "stop") ||
				!watch[0].IsArray() || watch[0].Empty() || watch[0].Size() > 16 ||
				(r.HasMember("calls") && !r["calls"].IsBool()) || (r.HasMember("reads") && !r["reads"].IsBool()))
				return false;
			u32 remaining = 65536;
			for (const auto& range : watch[0].GetArray())
			{
				if (!Range(range, remaining) || range[0] != "ee.ram" || (Address(range[1]) & 3) ||
					(range[2].GetUint() & 3) || Address(range[1]) > Ps2MemSize::MainRam - range[2].GetUint())
					return false;
				remaining -= range[2].GetUint();
			}
			return true;
		}
		if (op == "resume")
			return fields({"at"});
		if (op == "read")
		{
			const bool sequence = r.HasMember("sequence");
			return fields({"at", "ranges"}, sequence) && ValidSpans(r["ranges"], false) &&
			       (!sequence || (Range(r["sequence"], 4) && r["sequence"][2].GetUint() == 4 &&
			                      !(Address(r["sequence"][1]) & 3)));
		}
		if (op == "write")
			return fields({"at", "writes"}) && ValidSpans(r["writes"], true);
		if (op == "undo")
			return fields({"at", "edit"}) && Count(r["edit"], UINT32_MAX);
		if (op == "search")
			return fields({"at", "range", "bytes", "limit"}) && Range(r["range"], 4 * 1024 * 1024) &&
			       Count(r["limit"], 256) &&
			       !String(r["bytes"]).empty() && String(r["bytes"]).size() <= 512 &&
			       Hex(r["bytes"], (String(r["bytes"]).size() / 2) * 2);
		if (op == "pointLog")
			return fields({"at", "offset", "limit"}) && r["offset"].IsUint() && r["offset"].GetUint() <= 64 && Count(r["limit"], 16);
		if (!r.HasMember("cpu") || (r["cpu"] != "ee" && r["cpu"] != "iop"))
			return false;
		if (op == "libraries")
			return r["cpu"] == "iop" && fields({"at", "cpu", "offset", "limit"}) && r["offset"].IsUint() &&
			       r["offset"].GetUint() <= 256 && Count(r["limit"], 32);
		if (op == "moduleHistory")
		{
			const bool continued = r.HasMember("generation");
			return r["cpu"] == "iop" && fields({"at", "cpu", "offset", "limit"}, continued) && r["offset"].IsUint() &&
			       Count(r["limit"], 32) && (continued ? r["offset"].GetUint() && Count(r["generation"], UINT32_MAX) :
			                                          !r["offset"].GetUint());
		}
		if (op == "armProfile")
			return fields({"at", "cpu", "serial", "crc", "elfSha256", "guard", "points"}) && ValidProfile(r);
		if (op == "breakpoints" && r.HasMember("limit"))
			return fields({"at", "cpu", "offset", "limit"}) && r["offset"].IsUint() &&
			       r["offset"].GetUint() <= 256 && Count(r["limit"], 24);
		if (op == "stack")
			return fields({"at", "cpu"}, r.HasMember("tid") + r.HasMember("limit")) &&
			       (!r.HasMember("tid") || r["tid"].IsUint()) && (!r.HasMember("limit") || Count(r["limit"], 64));
		if (op == "registers" || op == "threads" || op == "breakpoints")
			return fields({"at", "cpu"});
		if (op == "translate")
			return fields({"at", "cpu", "addr", "size"}) && Hex(r["addr"], 8) && Count(r["size"], 4 * 1024 * 1024) &&
			       u64(Address(r["addr"])) + r["size"].GetUint() <= (u64(1) << 32);
		if (op == "disasm")
			return fields({"at", "cpu", "addr", "count"}) && Hex(r["addr"], 8) &&
			       (Address(r["addr"]) % 4 == 0) && Count(r["count"], 128);
		if (op == "symbols")
			return fields({"at", "cpu", "query", "limit"}) && r["query"].IsString() &&
			       String(r["query"]).size() <= 128 && Count(r["limit"], 64);
		if (op == "setRegister")
		{
			if (!fields({"at", "cpu", "index", "expected", "value"}, r.HasMember("group")) || !r["index"].IsUint())
				return false;
			const auto id = RegisterID(r);
			if (!id || !*id || *id == 32)
				return false;
			const auto cpu = r["cpu"] == "iop" ? BREAKPOINT_IOP : BREAKPOINT_EE;
			const auto digits = PineRegister::Describe(cpu, *id).bits / 4;
			return digits && Hex(r["expected"], digits) && Hex(r["value"], digits);
		}
		if (op == "setPC")
			return fields({"at", "cpu", "expected", "value"}) && Hex(r["expected"], 8) && Hex(r["value"], 8) &&
			       Address(r["expected"]) % 4 == 0 && Address(r["value"]) % 4 == 0;
		if (op == "runTo" || op == "step")
		{
			if ((r.HasMember("ms") && !Count(r["ms"], 120000)) ||
				(r.HasMember("frames") && !Count(r["frames"], 600)))
				return false;
			const size_t options = r.HasMember("ms") + r.HasMember("frames");
			if (op == "runTo")
				return fields({"at", "cpu", "addr"}, options) && Hex(r["addr"], 8) && Address(r["addr"]) % 4 == 0;
			return fields({"at", "cpu", "kind"}, options) &&
			       (r["kind"] == "into" || r["kind"] == "over" || r["kind"] == "out" || r["kind"] == "slot");
		}
		if (!r.HasMember("action") || (r["action"] != "add" && r["action"] != "replace" && r["action"] != "remove"))
			return false;
		size_t options = 0;
		if (r["action"] == "replace")
		{
			if (!r.HasMember("previous"))
				return false;
			const auto& previous = r["previous"];
			if (op == "breakpoint" ? !Hex(previous, 8) || (Address(previous) & 3) :
				!Range(previous, 65536) || (previous[0] == "ee.ram") != (r["cpu"] == "ee"))
				return false;
			++options;
		}
		if (r["action"] != "remove" && !ValidPointPolicy(r, op == "watchpoint", options))
			return false;
		if (op == "breakpoint")
			return fields({"at", "cpu", "addr", "action"}, options) && Hex(r["addr"], 8) && Address(r["addr"]) % 4 == 0;
		if (op == "watchpoint")
			return fields({"at", "cpu", "range", "action", "access"}, options) && Range(r["range"], 65536) &&
			       ((r["range"][0] == "ee.ram") == (r["cpu"] == "ee")) &&
			       (r["access"] == "read" || r["access"] == "write" || r["access"] == "both");
		return false;
	}

	namespace
	{
		using Bytes = std::vector<u8>;

		struct Change
		{
			BreakPointCpu cpu;
			u32 address;
			Bytes before;
			Bytes after;
		};

		struct Edit
		{
			u32 id;
			bool is_register;
			std::vector<Change> changes;
			bool already_dirty = false;
		};

		struct Point
		{
			BreakPointCpu cpu;
			u32 start;
			u32 end;
			MemCheckCondition access;
			bool temporary;
		};

		struct Trigger
		{
			BreakPointCpu cpu;
			u32 pc;
			MemCheckCondition access;
			u32 address;
			bool predicate_fault;
		};

		struct Region
		{
			u32 base;
			Bytes expected;
		};

		struct StoreHit
		{
			u32 id, pc, word, addr, value;
		};

		struct Motion
		{
			BreakPointCpu cpu;
			u32 frames;
			bool step;
			u32 destination;
			bool persistent;
			bool resume;
		};

		struct PointList
		{
			BreakPointCpu cpu;
			std::vector<BreakPoint> points;
			std::vector<MemCheck> watches;
		};

		struct PointSample
		{
			u32 epoch, publication, frame;
			u64 cycle;
			PointList list;
		};

		struct Machine
		{
			u32 stop = 0;
			u32 publication = 0;
			std::optional<PointSample> point_sample;
			bool owned = false;
			bool changing_pause = false;
			bool trial = false;
			bool reload_required = false;
			bool data_edit = false;
			bool undo_expired = false;
			bool failed = false;
			u32 crc = 0;
			std::vector<Region> image;
			std::string base, post, load_ref, witness_ref, edit_ref, code_ref, executable;
			std::vector<PineCode::Word> code;
			std::optional<StoreHit> witness;
			std::map<u32, u32> executed;
			bool ran_edited = false;
			bool reset_ee = false;
			bool reset_iop = false;
			std::optional<Trigger> hit;
			std::optional<Motion> motion;
			std::optional<PineStep::Result> step;
			BreakPointCpu stepped_cpu = BREAKPOINT_EE;
			std::optional<Edit> edit;
			std::vector<Point> points;
		};

		Machine s_machine;
		bool (*s_pause_handoff)() = nullptr;
		std::atomic_bool s_suppress_persistence{false};
		u32 s_epoch = 1;
		void Advance()
		{
			if (s_machine.stop == UINT32_MAX)
				s_epoch = 0;
			else
				++s_machine.stop;
		}

		std::string Token()
		{
			return fmt::format("{}.{}", s_epoch, s_machine.stop);
		}

		std::string Word(u32 address)
		{
			return fmt::format("{:08x}", address);
		}

		BreakPointCpu Space(const Value& range)
		{
			return range[0] == "ee.ram" ? BREAKPOINT_EE : BREAKPOINT_IOP;
		}

		const char* CpuName(BreakPointCpu cpu)
		{
			return cpu == BREAKPOINT_EE ? "ee" : "iop";
		}

		u8* Ram(BreakPointCpu cpu, u32 address, u32 size)
		{
			const bool ee = cpu == BREAKPOINT_EE;
			const u32 capacity = ee ? Ps2MemSize::ExposedRam : Ps2MemSize::ExposedIopRam;
			if (address >= capacity || size > capacity - address || (ee ? !eeMem : !iopMem))
				return nullptr;
			return (ee ? eeMem->Main : iopMem->Main) + address;
		}

		u8* Ram(const Value& range)
		{
			return Ram(Space(range), Address(range[1]), range[2].GetUint());
		}

		const u8* VirtualWord(BreakPointCpu cpu, u32 address)
		{
			if (address % 4)
				return nullptr;
			const auto offset = TranslateRam(cpu, address, 4);
			return offset ? Ram(cpu, *offset, 4) : nullptr;
		}

		bool Traps(BreakPointCpu cpu)
		{
#ifdef ARCH_ARM64
			if (cpu == BREAKPOINT_EE && Cpu == &recCpu)
				return true;
			if (cpu == BREAKPOINT_IOP && psxCpu == &psxRec && PinePoint::Serialized())
				return true;
#endif
#ifdef PCSX2_DEVBUILD
			return cpu == BREAKPOINT_EE ? Cpu == &intCpu :
			                              psxCpu == &psxInt && PinePoint::Serialized();
#else
			return false;
#endif
		}

		class Reply : public Document
		{
		public:
			Reply() { SetObject(); }

			Value Str(Text text)
			{
				return Value(text.data(), static_cast<rapidjson::SizeType>(text.size()), GetAllocator());
			}

			void Put(const char* key, Text text)
			{
				AddMember(rapidjson::StringRef(key), Str(text), GetAllocator());
			}

			void Access(Value& item, const PinePoint::Row& row)
			{
				auto& alloc = GetAllocator();
				item.AddMember("size", row.size, alloc);
				item.AddMember("va", Str(Word(row.va)), alloc);
				item.AddMember("phase", Str(row.accessFault ? "accessFault" : row.committed ? "afterAccess" : "beforeAccess"), alloc);
				if (!row.committed && !row.accessFault)
					return;
				item.AddMember("word", Str(Word(row.word)), alloc);
				item.AddMember("nextPc", Str(Word(row.successor)), alloc);
				item.AddMember("change", row.change, alloc);
				if (row.committed)
				{
					item.AddMember("old", Str(StringUtil::EncodeHex(row.before.data(), row.size)), alloc);
					item.AddMember("new", Str(StringUtil::EncodeHex(row.after.data(), row.size)), alloc);
					if (row.registerSize)
						item.AddMember("registerBytes", Str(StringUtil::EncodeHex(row.registerBytes.data(), row.registerSize)), alloc);
				}
			}

			void State()
			{
				Put("state", Stopped() ? "stopped" : "running");
				if (Stopped())
				{
					Put("at", Token());
					if (const auto* entry = Entry::Get())
					{
						Put("reason", "entry");
						Put("cpu", "ee");
						Put("pc", Word(entry->pc));
						Put("word", Word(entry->word));
						Put("entryCrc", Word(entry->crc));
						if (entry->boot)
						{
							Put("bootBefore", Word(entry->boot->before));
							Put("bootAfter", Word(entry->boot->after));
						}
						Put("cycle", std::to_string(entry->cycle));
						Put("engine", entry->compiled ? "arm64" : "interpreter");
					}
					else if (s_machine.step)
					{
						const auto& step = *s_machine.step;
						if (PineStep::Pending(s_machine.stepped_cpu))
						{
							Put("reason", "pendingSlot");
							Put("slotWord", Word(PineStep::SlotWord()));
							Put("successor", Word(PineStep::Successor()));
						}
						else
							Put("reason", step.exception ? "exception" : step.uncertain ? "uncertain" : "step");
						Put("cpu", CpuName(s_machine.stepped_cpu));
						Put("pc", Word(step.after));
						Put("from", Word(step.pc));
						Put("word", Word(step.word));
						Put("slot", step.slot == UINT32_MAX ? "none" : Word(step.slot));
						Put("after", Word(step.after));
						const int bits = s_machine.stepped_cpu == BREAKPOINT_EE ? 128 : 32;
						AddMember("linkRegister", step.link_reg, GetAllocator());
						Put("linkBefore", PineRegister::Hex(step.link_before, bits));
						Put("linkAfter", PineRegister::Hex(step.link_after, bits));
						if (step.exception)
						{
							Put("cause", Word(step.cause));
							Put("epc", Word(step.epc));
						}
					}
					else if (s_machine.hit)
					{
						const auto& hit = *s_machine.hit;
						const bool watch = hit.access != MEMCHECK_INVALID;
						const auto* row = watch ? PinePoint::Trigger() : nullptr;
						Put("reason", row && row->accessFault ? "accessFault" :
						              hit.predicate_fault ? "predicateFault" : watch ? "watchpoint" : "breakpoint");
						Put("cpu", CpuName(hit.cpu));
						Put("pc", Word(hit.pc));
						if (watch)
						{
							Put("access", hit.access == MEMCHECK_READ ? "read" : "write");
							Put("addr", Word(hit.address));
							if (row)
							{
								Put("instruction", Word(row->pc));
								Access(*this, *row);
							}
							else
								Put("phase", "beforeAccess");
						}
					}
					else
						Put("reason", s_machine.owned ? "pause" : "external");
				}
			}

			std::string Finish()
			{
				AddMember("ok", true, GetAllocator());
				return Catalog::JsonToString(*this);
			}
		};

		std::string ErrorReply(const char* error)
		{
			Reply reply;
			reply.AddMember("ok", false, reply.GetAllocator());
			reply.Put("error", error);
			reply.Put("effect", "none");
			if (Stopped() && s_machine.stop)
				reply.Put("at", Token());
			return Catalog::JsonToString(reply);
		}

		void ResetBlocks()
		{
#ifdef ARCH_ARM64
			if (s_machine.reset_ee && Cpu == &recCpu)
				Cpu->Reset();
			if (s_machine.reset_iop && psxCpu == &psxRec)
				psxCpu->Reset();
#endif
			s_machine.reset_ee = false;
			s_machine.reset_iop = false;
		}

		void RemovePoints(bool temporary_only)
		{
			std::erase_if(s_machine.points, [temporary_only](const Point& point) {
				if (temporary_only && !point.temporary)
					return false;
				s_machine.reset_ee |= point.cpu == BREAKPOINT_EE;
				s_machine.reset_iop |= point.cpu == BREAKPOINT_IOP;
				CBreakPoints::RemovePinePoint(point.cpu, point.start, point.end, point.temporary);
				return true;
			});
		}

		void Pause(bool paused)
		{
			s_machine.changing_pause = true;
			VMManager::SetPaused(paused);
			s_machine.changing_pause = false;
		}

		void ReleasePause()
		{
			if (s_pause_handoff && !Dirty() && s_pause_handoff())
				OnPauseChanged(true);
			else
				Pause(false);
		}

		void DescribeState(Reply& reply, bool disposable)
		{
			reply.State();
			reply.Put("mode", disposable ? "debugger" : "live");
			const auto mode = IopThread::GetMode();
			reply.Put("iopThread", mode == IopThreadMode::Off ? "off" : mode == IopThreadMode::Lockstep ? "lockstep" : "threaded");
			auto& alloc = reply.GetAllocator();
			Value caps(rapidjson::kArrayType);
			for (const auto op : InspectionOperations)
			{
				if (op != "samplePoints" || disposable)
					caps.PushBack(reply.Str(op), alloc);
			}
			for (const char* cap : {"pause", "resume", "close", "read.sequence", "cycles64"})
				caps.PushBack(reply.Str(cap), alloc);
			if (Entry::Get())
				caps.PushBack("entry", alloc);
			if (disposable)
			{
				for (const char* cap : {"write", "undo", "setRegister", "setPC", "register.mask"})
					caps.PushBack(reply.Str(cap), alloc);
				if (Run::Supported())
				{
					if (!Checkpoint::Input().empty())
					{
						caps.PushBack("load", alloc);
						if (IopThread::GetMode() == IopThreadMode::Off)
							caps.PushBack("padReceipt", alloc);
						if (Run::CanWatch())
						{
							caps.PushBack("edit", alloc);
							caps.PushBack("edit32", alloc);
							if (PineOrder::Supported())
								caps.PushBack("cleanPage", alloc);
							caps.PushBack("code.immediate", alloc);
							caps.PushBack("code.alu", alloc);
							caps.PushBack("code.stub", alloc);
							caps.PushBack("code.execution", alloc);
						}
					}
					if (Entry::Internal::IsRunner() && IopThread::GetMode() == IopThreadMode::Off)
					{
						Value channels(rapidjson::kArrayType);
						bool available = false;
						for (const auto& channel : PineTrace::Channels())
						{
							Value row(rapidjson::kObjectType);
							row.AddMember("name", reply.Str(channel.name), alloc);
							row.AddMember("coverage", reply.Str(channel.coverage), alloc);
							if (channel.reason)
								row.AddMember("unavailable", reply.Str(channel.reason), alloc);
							else
								available = true;
							channels.PushBack(row, alloc);
						}
						reply.AddMember("channels", channels, alloc);
						if (available)
							caps.PushBack("trace", alloc).PushBack("traceSites", alloc);
					}
					if (PineDraw::Supported())
						caps.PushBack("draw", alloc);
					if (PineImage::Supported())
						caps.PushBack("shots", alloc);
					if (PinePacket::Supported())
					{
						caps.PushBack("packets", alloc);
						caps.PushBack("vuMemory", alloc);
						if (PinePacket::SourcesSupported())
						{
							caps.PushBack("sources", alloc);
							if (PineDraw::CanOmit() && PineImage::Supported() && !Checkpoint::Input().empty())
								caps.PushBack("omitDraw", alloc).PushBack("omitGroup", alloc).PushBack("series", alloc);
						}
					}
					for (const char* cap : {"run", "scan", "stat", "get"})
						caps.PushBack(reply.Str(cap), alloc);
					if (Run::CanWatch())
					{
						caps.PushBack("store32", alloc);
						caps.PushBack("reads32", alloc);
						caps.PushBack("calls", alloc);
					}
				}
				if (Traps(BREAKPOINT_EE) || Traps(BREAKPOINT_IOP))
				{
					for (const char* cap : {"breakpoint", "watchpoint", "runTo", "breakpoint.condition",
							 "breakpoint.maxHits", "breakpoint.temporary", "watchpoint.condition", "watchpoint.maxHits",
							 "pointLog", "point.replace", "point.continue", "armProfile"})
						caps.PushBack(reply.Str(cap), alloc);
					if (PinePoint::Serialized())
						caps.PushBack("step", alloc);
					if (Entry::Internal::IsRunner() && IopThread::GetMode() == IopThreadMode::Off && IsolatedStorage())
						caps.PushBack("step.slot", alloc);
					for (auto cpu : DEBUG_CPUS)
					{
						if (Traps(cpu))
						{
							caps.PushBack(reply.Str(fmt::format("{}.traps", CpuName(cpu))), alloc);
							if (PinePoint::SupportsChange(cpu))
							{
								caps.PushBack(reply.Str(fmt::format("{}.change", CpuName(cpu))), alloc);
								caps.PushBack(reply.Str(fmt::format("{}.afterAccess", CpuName(cpu))), alloc);
							}
						}
					}
				}
			}
			reply.AddMember("caps", caps, alloc);
		}

		bool Registers(Reply& reply, DebugInterface& debug, bool disposable)
		{
			const auto cpu = debug.getCpuType();
			auto& alloc = reply.GetAllocator();
			Value groups(rapidjson::kArrayType);
			for (int cat = 0; cat < debug.getRegisterCategoryCount(); ++cat)
			{
				const auto gs = cat == EECAT_GSPRIV ? PineGS::Capture() : PineGS::Snapshot{};
				Value group(rapidjson::kObjectType);
				group.AddMember("name", reply.Str(debug.getRegisterCategoryName(cat)), alloc);
				Value registers(rapidjson::kArrayType);
				if (gs.unavailable)
					group.AddMember("unavailable", reply.Str(gs.unavailable), alloc);
				for (int i = 0; !gs.unavailable && i < debug.getRegisterCount(cat); ++i)
				{
					Value reg(rapidjson::kObjectType);
					const u32 id = (cat << 8) | i;
					const auto info = disposable ? PineRegister::Policy(cpu, id) : PineRegister::Describe(cpu, id);
					u128 value;
					if (cat == EECAT_GSPRIV)
						value = gs.values[i];
					else if (!info.bits || !PineRegister::Read(cpu, id, value))
						return false;
					reg.AddMember("name", reply.Str(info.name), alloc);
					reg.AddMember("value", reply.Str(PineRegister::Hex(value, info.bits)), alloc);
					if (info.reason)
						reg.AddMember("readOnly", reply.Str(info.reason), alloc);
					else
						reg.AddMember("mask", reply.Str(PineRegister::Hex(info.mask, info.bits)), alloc);
					registers.PushBack(reg, alloc);
				}
				group.AddMember("registers", registers, alloc);
				groups.PushBack(group, alloc);
			}
			reply.AddMember("groups", groups, alloc);
			reply.Put("pc", Word(debug.getPC()));
			reply.Put("cycles", std::to_string(debug.getCycles()));
			reply.AddMember("cycleEpoch", s_epoch, alloc);
			return true;
		}

		void PointLog(Reply& reply, u32 offset, u32 limit)
		{
			auto& alloc = reply.GetAllocator();
			const auto rows = PinePoint::Rows();
			Value page(rapidjson::kArrayType);
			for (u32 i = offset; i < rows.size() && i < offset + limit; ++i)
			{
				const auto& row = rows[i];
				Value item(rapidjson::kObjectType), values(rapidjson::kArrayType);
				item.AddMember("seq", row.seq, alloc);
				item.AddMember("cpu", reply.Str(CpuName(row.cpu)), alloc);
				item.AddMember("cycle", reply.Str(std::to_string(row.cycle)), alloc);
				item.AddMember("pc", reply.Str(Word(row.pc)), alloc);
				item.AddMember("start", reply.Str(Word(row.start)), alloc);
				item.AddMember("total", row.total, alloc);
				item.AddMember("predicateFault", row.predicateFault, alloc);
				item.AddMember("format", reply.Str(row.format), alloc);
				if (row.end)
				{
					item.AddMember("end", reply.Str(Word(row.end)), alloc);
					item.AddMember("addr", reply.Str(Word(row.address)), alloc);
					item.AddMember("access", reply.Str(row.access == MEMCHECK_READ ? "read" : "write"), alloc);
					reply.Access(item, row);
				}
				Value kinds(rapidjson::kArrayType);
				for (size_t field = 0; field < row.values.size(); ++field)
				{
					const auto& value = row.values[field];
					values.PushBack(value ? reply.Str(fmt::format("{:016x}", *value)) : reply.Str("unavailable"), alloc);
					kinds.PushBack(reply.Str(!value ? "unavailable" : (row.floating & (1u << field)) ? "f64" : "u64"), alloc);
				}
				item.AddMember("kinds", kinds, alloc);
				item.AddMember("values", values, alloc);
				page.PushBack(item, alloc);
			}
			reply.AddMember("rows", page, alloc);
			reply.AddMember("offset", offset, alloc);
			reply.AddMember("total", static_cast<u32>(rows.size()), alloc);
			reply.AddMember("dropped", PinePoint::Dropped(), alloc);
		}

		std::optional<PointList> CapturePoints(BreakPointCpu cpu)
		{
			if (CBreakPoints::GetNumBreakpoints() + CBreakPoints::GetNumMemchecks() > 256)
				return {};
			PointList list{cpu, CBreakPoints::GetBreakpoints(cpu, true), CBreakPoints::GetMemChecks(cpu)};
			// GetNumBreakpoints excludes temporary points.
			std::erase_if(list.points, [cpu](const BreakPoint& bp) { return bp.cpu != cpu; });
			if (list.points.size() + list.watches.size() > 256)
				return {};
			return list;
		}

		void ListPoints(Reply& reply, const PointList& list, u32 offset, u32 limit)
		{
			auto& alloc = reply.GetAllocator();
			u32 index = 0;
			SHA256Digest revision;
			auto append = [&](Value& page, Value& item) {
				// Every page covers the complete set, including counters and off-page edits.
				revision.Update(Catalog::JsonToString(item));
				if (index++ - offset < limit)
					page.PushBack(item, alloc);
			};
			Value points(rapidjson::kArrayType), watches(rapidjson::kArrayType);
			auto details = [&](Value& item, const auto& point) {
				item.AddMember("owned", point.pine, alloc);
				item.AddMember("hits", point.totalHits, alloc);
				item.AddMember("sinceEnabled", point.hitsSinceEnabled, alloc);
				if (point.pine)
				{
					item.AddMember("log", point.instrumentationEnabled, alloc);
					item.AddMember("continue", point.continueOnHit, alloc);
					item.AddMember("format", reply.Str(point.logFormat), alloc);
					item.AddMember("description", reply.Str(point.description), alloc);
				}
				item.AddMember("maxHits", point.maxHits, alloc);
				item.AddMember("conditional", point.hasCond, alloc);
				if (point.pine && point.hasCond)
					item.AddMember("condition", reply.Str(point.cond.expressionString), alloc);
			};
			for (const auto& bp : list.points)
			{
				Value item(rapidjson::kObjectType);
				item.AddMember("addr", reply.Str(Word(bp.addr)), alloc);
				item.AddMember("enabled", bp.enabled, alloc);
				details(item, bp);
				item.AddMember("temporary", bp.temporary, alloc);
				append(points, item);
			}
			for (const auto& watch : list.watches)
			{
				Value item(rapidjson::kObjectType);
				item.AddMember("addr", reply.Str(Word(watch.start)), alloc);
				item.AddMember("size", watch.end - watch.start, alloc);
				item.AddMember("change", watch.pineChange, alloc);
				item.AddMember("afterAccess", watch.pineAfterAccess, alloc);
				details(item, watch);
				item.AddMember("enabled", (watch.result & MEMCHECK_BREAK) != 0, alloc);
				item.AddMember("access", reply.Str(watch.memCond == MEMCHECK_WRITE ? "write" : watch.memCond == MEMCHECK_READ ? "read" :
																																"both"),
					alloc);
				append(watches, item);
			}
			reply.AddMember("total", index, alloc);
			reply.AddMember("offset", offset, alloc);
			reply.Put("revision", revision.FinalHex());
			reply.AddMember("more", index > offset + limit, alloc);
			reply.AddMember("points", points, alloc);
			reply.AddMember("watches", watches, alloc);
		}

		std::string SamplePoints(const Value& request)
		{
			if (ExecutionActive())
				return ErrorReply("busy");
			const auto cpu = request["cpu"] == "iop" ? BREAKPOINT_IOP : BREAKPOINT_EE;
			const u32 offset = request["offset"].GetUint();
			auto& sample = s_machine.point_sample;
			if (!offset)
			{
				sample.reset();
				if (s_machine.publication == UINT32_MAX)
					return ErrorReply("quota");
				IopThread::VmHold hold;
				auto list = CapturePoints(cpu);
				if (!list)
					return ErrorReply("quota");
				sample.emplace(PointSample{s_epoch, ++s_machine.publication,
					s_machine.trial ? Run::Frame() : g_FrameCount, cpu == BREAKPOINT_EE ? cpuRegs.cycle : psxRegs.cycle,
					std::move(*list)});
			}
			else if (!sample || sample->epoch != s_epoch || sample->list.cpu != cpu ||
				sample->publication != request["publication"].GetUint() ||
				offset > sample->list.points.size() + sample->list.watches.size())
				return ErrorReply("stale");

			Reply reply;
			auto& alloc = reply.GetAllocator();
			reply.Put("cpu", CpuName(cpu));
			reply.AddMember("epoch", sample->epoch, alloc);
			reply.AddMember("publication", sample->publication, alloc);
			reply.AddMember("frame", sample->frame, alloc);
			reply.Put("cycle", std::to_string(sample->cycle));
			ListPoints(reply, sample->list, offset, request["limit"].GetUint());
			return reply.Finish();
		}

		void Symbols(Reply& reply, DebugInterface& debug, Text query, u32 limit)
		{
			auto& alloc = reply.GetAllocator();
			Value symbols(rapidjson::kArrayType);
			bool more = false;
			debug.GetSymbolGuardian().Read([&](const ccc::SymbolDatabase& db) {
				auto collect = [&](const auto& list, const char* kind) {
					for (const auto& symbol : list)
					{
						if (!symbol.address().valid() || symbol.name().find(query) == std::string::npos)
							continue;
						if (symbols.Size() == limit)
						{
							more = true;
							return;
						}
						Value item(rapidjson::kObjectType);
						item.AddMember("addr", reply.Str(Word(symbol.address().value)), alloc);
						item.AddMember("size", symbol.size(), alloc);
						item.AddMember("kind", reply.Str(kind), alloc);
						item.AddMember("name", reply.Str(symbol.name()), alloc);
						symbols.PushBack(item, alloc);
					}
				};
				collect(db.functions, "function");
				collect(db.global_variables, "global");
				collect(db.labels, "label");
			});
			reply.AddMember("symbols", symbols, alloc);
			reply.AddMember("more", more, alloc);
		}

		bool Threads(Reply& reply, DebugInterface& debug)
		{
			auto& alloc = reply.GetAllocator();
			Value threads(rapidjson::kArrayType);
			const auto list = debug.GetThreadList();
			if (list.empty() || list.size() > 256)
				return false;
			for (const auto& thread : list)
			{
				Value item(rapidjson::kObjectType);
				item.AddMember("id", thread->TID(), alloc);
				item.AddMember("pc", reply.Str(Word(thread->Status() == ThreadStatus::THS_RUN ? debug.getPC() : thread->PC())), alloc);
				item.AddMember("entry", reply.Str(Word(thread->EntryPoint())), alloc);
				item.AddMember("status", static_cast<u32>(thread->Status()), alloc);
				item.AddMember("priority", thread->Priority(), alloc);
				item.AddMember("wait", static_cast<u32>(thread->Wait()), alloc);
				item.AddMember("waitId", thread->WaitId(), alloc);
				threads.PushBack(item, alloc);
			}
			reply.AddMember("threads", threads, alloc);
			return true;
		}

		std::string Inspect(const Value& request, Text op, BreakPointCpu cpu, bool disposable)
		{
			auto& debug = DebugInterface::get(cpu);
			Reply reply;
			auto& alloc = reply.GetAllocator();
			if (op == "libraries")
				return Modules::Libraries(request["offset"].GetUint(), request["limit"].GetUint());
			if (op == "moduleHistory")
			{
				Modules::Enable();
				return Modules::Page(request["offset"].GetUint(), request["limit"].GetUint(),
					request.HasMember("generation") ? request["generation"].GetUint() : 0);
			}
			if (op == "read")
			{
				// A stopped guest can be partway through appending a record.
				// Only producers using an odd/even publication counter support this check.
				const u8* marker = nullptr;
				u32 sequence = 0;
				if (request.HasMember("sequence"))
				{
					marker = Ram(request["sequence"]);
					if (!marker)
						return ErrorReply("unmapped");
					std::memcpy(&sequence, marker, 4);
					if (sequence & 1)
						return ErrorReply("incomplete");
					reply.AddMember("sequence", sequence, alloc);
				}
				Value bytes(rapidjson::kArrayType);
				for (const auto& range : request["ranges"].GetArray())
				{
					const auto* data = Ram(range);
					if (!data)
						return ErrorReply("unmapped");
					bytes.PushBack(reply.Str(StringUtil::EncodeHex(data, range[2].GetUint())), alloc);
				}
				if (marker && std::memcmp(marker, &sequence, 4))
					return ErrorReply("incomplete");
				reply.AddMember("bytes", bytes, alloc);
			}
			else if (op == "search")
			{
				const auto& range = request["range"];
				const u8* data = Ram(range);
				if (!data)
					return ErrorReply("unmapped");
				const Text haystack(reinterpret_cast<const char*>(data), range[2].GetUint());
				const Bytes bytes = *StringUtil::DecodeHex(String(request["bytes"]));
				const Text needle(reinterpret_cast<const char*>(bytes.data()), bytes.size());
				Value matches(rapidjson::kArrayType);
				size_t pos = haystack.find(needle);
				while (pos != Text::npos && matches.Size() < request["limit"].GetUint())
				{
					matches.PushBack(reply.Str(Word(Address(range[1]) + static_cast<u32>(pos))), alloc);
					pos = haystack.find(needle, pos + 1);
				}
				reply.AddMember("matches", matches, alloc);
				reply.AddMember("more", pos != Text::npos, alloc);
			}
			else if (op == "translate")
			{
				const u32 size = request["size"].GetUint();
				const auto offset = TranslateRam(cpu, Address(request["addr"]), size);
				if (!offset)
					return ErrorReply("unmapped");
				reply.Put("space", cpu == BREAKPOINT_EE ? "ee.ram" : "iop.ram");
				reply.Put("addr", Word(*offset));
				reply.AddMember("size", size, alloc);
			}
			else if (op == "disasm")
			{
				const u32 address = Address(request["addr"]);
				const u32 count = request["count"].GetUint();
				const u8* data = Ram(cpu, address, count * 4);
				if (!data)
					return ErrorReply("unmapped");
				Value instructions(rapidjson::kArrayType);
				for (u32 i = 0; i < count; ++i)
				{
					u32 word;
					std::memcpy(&word, data + i * 4, sizeof(word));
					const u32 pc = address + i * 4;
					std::string text;
					if (cpu == BREAKPOINT_EE)
						R5900::disR5900Fasm(text, word, pc);
					else
						text = R3000A::disR3000AF(word, pc);
					Value item(rapidjson::kObjectType);
					item.AddMember("addr", reply.Str(Word(pc)), alloc);
					item.AddMember("word", reply.Str(Word(word)), alloc);
					item.AddMember("text", reply.Str(text), alloc);
					instructions.PushBack(item, alloc);
				}
				reply.AddMember("instructions", instructions, alloc);
			}
			else if (op == "registers")
			{
				if (!Registers(reply, debug, disposable))
					return ErrorReply("unavailable");
			}
			else if (op == "symbols")
				Symbols(reply, debug, String(request["query"]), request["limit"].GetUint());
			else if (op == "pointLog")
				PointLog(reply, request["offset"].GetUint(), request["limit"].GetUint());
			else if (op == "breakpoints")
			{
				const auto list = CapturePoints(cpu);
				if (!list)
					return ErrorReply("quota");
				ListPoints(reply, *list, request.HasMember("offset") ? request["offset"].GetUint() : 0,
					request.HasMember("limit") ? request["limit"].GetUint() : 24);
			}
			else if (op == "threads")
			{
				if (!Threads(reply, debug))
					return ErrorReply("unavailable");
			}
			else if (op == "stack")
				return Frames::Inspect(cpu, request.HasMember("tid") ? std::optional<u32>(request["tid"].GetUint()) : std::nullopt,
					request.HasMember("limit") ? request["limit"].GetUint() : 64);
			else
				return ErrorReply("unsupported");
			return reply.Finish();
		}

		bool Matches(const Change& change, bool is_register, const Bytes& bytes)
		{
			if (is_register)
				return PineRegister::Matches(change.cpu, change.address, bytes);
			const auto* data = Ram(change.cpu, change.address, static_cast<u32>(bytes.size()));
			return data && std::memcmp(data, bytes.data(), bytes.size()) == 0;
		}

		bool Store(const Change& change, bool is_register, const Bytes& bytes)
		{
			if (is_register)
				return PineRegister::Store(change.cpu, change.address, bytes, change.address == 32);
			const u32 size = static_cast<u32>(bytes.size());
			std::memcpy(Ram(change.cpu, change.address, size), bytes.data(), size);
			InvalidateCode(change.cpu, change.address, size);
			return true;
		}

		void ResetGuards()
		{
			PineOrder::Reset();
			PineRetire::GuardCode(nullptr);
			PineRetire::GuardFetch(UINT32_MAX);
			s_machine.reset_ee = true;
			ResetBlocks();
		}

		std::string Discard(const char* error)
		{
			s_machine.failed = true;
			s_suppress_persistence.store(true, std::memory_order_release);
			return fmt::format(R"({{"ok":false,"error":"{}","effect":"discarded"}})", error);
		}

		bool SameMapping(u32 address, u32 size)
		{
			if (!Ram(BREAKPOINT_EE, address, size))
				return false;
			for (u32 p = address; p < address + size; p = (p & ~4095u) + 4096)
			{
				if (VirtualWord(BREAKPOINT_EE, p) != eeMem->Main + p)
					return false;
			}
			return true;
		}

		bool GuardedImage()
		{
			if (s_machine.crc != VMManager::GetCurrentCRC() || s_machine.executable != VMManager::GetCurrentELFDigest())
				return false;
			for (const auto& span : s_machine.image)
			{
				if (!SameMapping(span.base, static_cast<u32>(span.expected.size())) ||
					std::memcmp(eeMem->Main + span.base, span.expected.data(), span.expected.size()))
					return false;
			}
			return true;
		}

		std::string ImageDigest()
		{
			SHA256Digest hash;
			for (const auto& span : s_machine.image)
				hash.Update(eeMem->Main + span.base, span.expected.size());
			return hash.FinalHex();
		}

		std::string PublishTrial(Artifacts::Job& job, const Value& request, Text owner, const Edit* edit = nullptr)
		{
			Reply meta;
			auto& a = meta.GetAllocator();
			meta.AddMember("schema", 1u, a);
			meta.AddMember("v", 1u, a);
			meta.AddMember("n", request["n"].GetUint(), a);
			meta.Put("op", String(request["op"]));
			meta.Put("reason", "done");
			if (edit)
			{
				const bool undo = request["op"] == "undo";
				meta.Put("before", undo ? s_machine.post : s_machine.base);
				meta.Put("after", undo ? s_machine.base : s_machine.post);
				meta.Put("disposition", undo ? "restored" : "applied");
				meta.AddMember("verified", true, a);
				Value writes(rapidjson::kArrayType);
				for (const auto& change : edit->changes)
				{
					Value range(rapidjson::kArrayType);
					range.PushBack("ee.ram", a).PushBack(meta.Str(Word(change.address)), a)
						.PushBack(static_cast<u32>(change.before.size()), a);
					const auto& from = undo ? change.after : change.before;
					const auto& to = undo ? change.before : change.after;
					Value write(rapidjson::kArrayType);
					write.PushBack(range, a).PushBack(meta.Str(StringUtil::EncodeHex(from.data(), from.size())), a)
						.PushBack(meta.Str(StringUtil::EncodeHex(to.data(), to.size())), a);
					writes.PushBack(write, a);
				}
				meta.AddMember("writes", writes, a);
			}
			meta.Put("instance", owner);
			meta.Put("kind", String(request["op"]));
			meta.Put("input", Run::Input());
			meta.Put("serial", VMManager::GetDiscSerial());
			meta.Put("crc", Word(s_machine.crc));
			meta.Put("image", s_machine.base);
			meta.Put("digest", ImageDigest());
			meta.Put("at", Token());
			meta.Put("executable", VMManager::GetCurrentELF());
			meta.Put("entry", Word(VMManager::Internal::GetCurrentELFEntryPoint()));
			meta.Put("overlays", "unknown");
			meta.AddMember("epoch", s_epoch, a);
			meta.AddMember("complete", true, a);
			meta.AddMember("frame", Run::Frame(), a);
			meta.AddMember("request", Value(request, a), a);
			if (!s_machine.load_ref.empty())
				meta.Put("load", s_machine.load_ref);
			if (request.HasMember("event"))
				meta.Put("run", s_machine.witness_ref);
			const auto [address, size] = Checkpoint::TextRange();
			Value module(rapidjson::kArrayType);
			if (size)
				module.PushBack("ee.ram", a).PushBack(meta.Str(Word(address)), a).PushBack(size, a);
			meta.AddMember("text", module, a);
			Run::DescribeConfig(meta);
			Value valid(rapidjson::kArrayType);
			Value range(rapidjson::kArrayType);
			range.PushBack("ee.ram", a).PushBack("00000000", a).PushBack(Ps2MemSize::MainRam, a);
			valid.PushBack(range, a);
			meta.AddMember("valid", valid, a);
			if (!Run::AddInputReceipt(meta))
				return {};
			return job.Publish(meta);
		}

		std::string LoadTrial(const Value& request, Text owner)
		{
			const auto input = Checkpoint::Input();
			if (input.empty() || input != String(request["input"]))
				return ErrorReply("wrongImage");
			if (s_epoch == UINT32_MAX || !Run::Supported())
				return ErrorReply("unavailable");
			std::vector<Region> image;
			for (const auto& item : request["image"].GetArray())
			{
				const u32 start = Address(item[1]);
				const u32 size = item[2].GetUint();
				for (const auto& other : image)
				{
					if (start < other.base + other.expected.size() && other.base < start + size)
						return ErrorReply("conflict");
				}
				image.push_back({start, Bytes(size)});
			}

			std::vector<PadScript::Event> events;
			for (u8 pad = 0; pad < PadScript::MAX_PADS; ++pad)
				events.push_back({0, PadScript::EventKind::Set, pad, {}});
			for (const auto& row : request["pad"].GetArray())
			{
				PadScript::PadFrame state;
				if (!ParsePadState(String(row[2]), &state))
					return ErrorReply("invalid");
				events.push_back({row[0].GetUint(), PadScript::EventKind::Set, static_cast<u8>(row[1].GetUint() - 1), state});
			}
			events.push_back({1801, PadScript::EventKind::End, 0, {}});
			auto job = ReserveEvidence(owner, 0);
			if (!job)
				return ErrorReply("quota");

			// A retired store identifies its own instruction even when the disc
			// executable only contains the loader. Compare the new bytes after thaw.
			auto executed = std::move(s_machine.executed);
			if (Run::Input() != input)
				executed.clear();
			Reset(ResetScope::Session);
			s_machine.executed = std::move(executed);
			PadScript::StartDebuggerScript(std::move(events));
			Error error;
			if (!Checkpoint::Reload(&error) || !Stopped() || !Run::Supported() || !IsolatedStorage())
				return Discard("loadFailed");
			AdoptPausedVM();
			Run::SetInput(std::string(input));
			s_machine.trial = true;
			s_machine.crc = VMManager::GetCurrentCRC();
			s_machine.executable = VMManager::GetCurrentELFDigest();
			for (auto& span : image)
			{
				const u32 size = static_cast<u32>(span.expected.size());
				if (!SameMapping(span.base, size))
					return Discard("unmapped");
				std::memcpy(span.expected.data(), eeMem->Main + span.base, size);
				if (Checkpoint::IsOriginalCode(span.base, size))
					continue;
				for (u32 offset = 0; offset < size; offset += 4)
				{
					const auto prior = s_machine.executed.find(span.base + offset);
					if (prior == s_machine.executed.end() ||
						std::memcmp(span.expected.data() + offset, &prior->second, 4))
						return Discard("wrongImage");
				}
			}
			s_machine.image = std::move(image);
			s_machine.base = ImageDigest();
			s_machine.load_ref = PublishTrial(*job, request, owner);
			if (s_machine.load_ref.empty())
				return Discard("fault");
			Reply reply;
			reply.Put("at", Token());
			reply.Put("serial", VMManager::GetDiscSerial());
			reply.Put("crc", Word(s_machine.crc));
			reply.Put("image", s_machine.base);
			reply.Put("ref", s_machine.load_ref);
			return reply.Finish();
		}

		const char* ValidateTrial(const Value& request, const Edit& edit, bool undo)
		{
			if (s_machine.image.empty() || !Run::CanWatch() || PineRetire::GuardTripped())
				return "unsafe";
			if (!undo && String(request["image"]) != s_machine.base)
				return "wrongImage";
			if (!GuardedImage() || ImageDigest() != (undo ? s_machine.post : s_machine.base))
				return "wrongImage";
			if (undo)
				return s_machine.undo_expired ? "conflict" : nullptr;
			if (request.HasMember("event"))
			{
				const auto& event = s_machine.witness;
				const auto& change = edit.changes.front();
				if (!event || request["event"].GetUint() != event->id || event->addr != change.address ||
					std::memcmp(&event->value, change.before.data(), 4))
					return "mismatch";
				for (const auto& span : s_machine.image)
				{
					if (change.address - span.base < span.expected.size())
						return "unsafe";
				}
				const auto [start, size] = Checkpoint::TextRange();
				if (change.address - start < size || event->pc == change.address)
					return "unsafe";
				return nullptr;
			}

			for (const auto& change : edit.changes)
			{
				const u32 size = static_cast<u32>(change.before.size());
				const bool covered = std::any_of(s_machine.image.begin(), s_machine.image.end(), [&](const Region& span) {
					return size <= span.expected.size() && change.address - span.base <= span.expected.size() - size;
				});
				if (!covered)
					return "unsafe";
				if (!PineCode::ValidateEdit(change.address, change.before, change.after))
					return "unsafe";
			}
			return nullptr;
		}

		void UpdateImage(const Edit& edit, bool undo)
		{
			for (const auto& change : edit.changes)
			{
				const auto& bytes = undo ? change.before : change.after;
				for (auto& span : s_machine.image)
				{
					const u32 offset = change.address - span.base;
					if (offset < span.expected.size() && bytes.size() <= span.expected.size() - offset)
						std::memcpy(span.expected.data() + offset, bytes.data(), bytes.size());
				}
			}
		}

		std::string ApplyEdit(const Value& request, Text op, BreakPointCpu cpu, Text owner)
		{
			const bool undo = op == "undo";
			if (undo ? !s_machine.edit || s_machine.edit->id != request["edit"].GetUint() : s_machine.edit.has_value())
				return ErrorReply("conflict");
			Edit edit{request["n"].GetUint(), op == "setRegister" || op == "setPC", {}};
			if (undo)
				edit = *s_machine.edit;
			else if (edit.is_register)
			{
				auto decode = [](const Value& input) {
					Bytes bytes = *StringUtil::DecodeHex(String(input));
					std::reverse(bytes.begin(), bytes.end());
					return bytes;
				};
				const u32 index = op == "setPC" ? 32 : *RegisterID(request);
				edit.changes.push_back({cpu, index, decode(request["expected"]), decode(request["value"])});
			}
			else
			{
				for (const auto& item : request["writes"].GetArray())
				{
					const auto& range = item[0];
					if (!Ram(range))
						return ErrorReply("unmapped");
					const auto target = Space(range);
					const u32 address = Address(range[1]);
					for (const auto& previous : edit.changes)
					{
						if (target == previous.cpu && address < previous.address + previous.before.size() &&
							previous.address < address + range[2].GetUint())
							return ErrorReply("conflict");
					}
					edit.changes.push_back({target, address, *StringUtil::DecodeHex(String(item[1])), *StringUtil::DecodeHex(String(item[2]))});
				}
			}

			std::unique_ptr<Artifacts::Job> job;
			if (s_machine.trial)
			{
				if (const auto error = ValidateTrial(request, edit, undo))
					return ErrorReply(error);
				job = ReserveEvidence(owner, 0);
				if (!job)
					return ErrorReply("quota");
			}

			// Check the complete set before changing the first byte. The paused VM
			// holds the IOP and no ranges point at handlers or translated pages.
			for (const auto& change : edit.changes)
			{
				if (edit.is_register)
				{
					const auto& from = undo ? change.after : change.before;
					const auto& to = undo ? change.before : change.after;
					if (const auto error = PineRegister::Validate(change.cpu, change.address, from, to, change.address == 32))
						return ErrorReply(error);
					if (change.address == 32)
					{
						u32 address;
						std::memcpy(&address, to.data(), sizeof(address));
						if (!VirtualWord(change.cpu, address))
							return ErrorReply("unmapped");
					}
				}
				if (!edit.is_register && (change.cpu == BREAKPOINT_EE ? !Cpu || !Cpu->Clear : !psxCpu || !psxCpu->Clear))
					return ErrorReply("unavailable");
				if (!Matches(change, edit.is_register, undo ? change.after : change.before))
					return ErrorReply(undo ? "conflict" : "mismatch");
			}
			// A failed guard must never fall back to an ordinary write.
			const bool guarded = job && request.HasMember("event") && !undo &&
				(PineOrder::Result().armed || PineOrder::Supported());
			if (guarded)
			{
				const auto proof = PineOrder::Result();
				if (!proof.armed || proof.gap || proof.edited || proof.producer != request["event"].GetUint())
					return ErrorReply("unsafe");
			}
			else if (job)
			{
				ResetGuards();
				mmap_ResetBlockTracking();
			}
			Entry::Clear();
			// Undo may release only the suppression acquired by this edit.
			if (!undo)
				edit.already_dirty = s_suppress_persistence.exchange(true, std::memory_order_acq_rel);
			for (const auto& change : edit.changes)
			{
				if (edit.is_register && change.address == 32)
					PinePoint::Redirect(change.cpu);
				if (guarded)
				{
					u32 value;
					std::memcpy(&value, change.after.data(), sizeof(value));
					const auto& producer = *s_machine.witness;
					if (!PineOrder::Edit(change.address, producer.value, value, producer.id))
						return Discard("fault");
					InvalidateCode(BREAKPOINT_EE, change.address, sizeof(value));
				}
				else if (!Store(change, edit.is_register, undo ? change.before : change.after))
					return Discard("fault");
			}
			for (const auto& change : edit.changes)
			{
				if (!Matches(change, edit.is_register, undo ? change.before : change.after))
				{
					if (guarded)
						return Discard("fault");
					for (const auto& rollback : edit.changes)
					{
						if (!Store(rollback, edit.is_register, undo ? rollback.after : rollback.before))
							return Discard("fault");
					}
					if (job)
						return Discard("fault");
					s_machine.ran_edited = true;
					Advance();
					return R"({"ok":false,"error":"fault","effect":"unknown"})";
				}
			}
			Reply reply;
			if (job)
			{
				UpdateImage(edit, undo);
				if (!GuardedImage() || (undo && ImageDigest() != s_machine.base))
					return Discard("fault");
				if (!undo)
				{
					s_machine.post = ImageDigest();
					s_machine.data_edit = request.HasMember("event");
					s_machine.undo_expired = false;
					if (s_machine.data_edit)
						PineRetire::GuardFetch(edit.changes.front().address);
				}
				s_machine.witness.reset();
			}
			if (undo)
			{
				s_machine.edit.reset();
				s_suppress_persistence.store(edit.already_dirty || s_machine.ran_edited, std::memory_order_release);
			}
			else
			{
				reply.AddMember("edit", edit.id, reply.GetAllocator());
				s_machine.edit.emplace(std::move(edit));
			}
			Advance();
			reply.Put("at", Token());
			if (job)
			{
				const auto ref = PublishTrial(*job, request, owner, undo ? &edit : &*s_machine.edit);
				if (ref.empty())
					return Discard("fault");
				s_machine.edit_ref = undo ? std::string() : ref;
				s_machine.code.clear();
				s_machine.code_ref.clear();
				if (!s_machine.data_edit)
				{
					const auto& patch = undo ? edit : *s_machine.edit;
					for (const auto& change : patch.changes)
					{
						const auto& bytes = undo ? change.before : change.after;
						for (u32 i = 0; i < bytes.size(); i += 4)
						{
							u32 opcode;
							std::memcpy(&opcode, bytes.data() + i, sizeof(opcode));
							s_machine.code.push_back({change.address + i, opcode});
						}
					}
					s_machine.code_ref = ref;
					PineRetire::GuardCode(GuardedImage);
				}
				reply.Put("ref", ref);
			}
			return reply.Finish();
		}

		void EndMotion()
		{
			if (!s_machine.motion)
				return;
			if (s_machine.motion->step)
			{
				PineStep::End();
				s_machine.reset_ee |= s_machine.motion->cpu == BREAKPOINT_EE;
				s_machine.reset_iop |= s_machine.motion->cpu == BREAKPOINT_IOP;
			}
			s_machine.motion.reset();
		}

		std::string StartMotion(const Value& request, BreakPointCpu cpu, bool step, bool persistent = false)
		{
			const bool resume = request["op"] == "resume";
			if (step)
			{
				const Text kind = resume ? Text("into") : String(request["kind"]);
				if (kind == "slot" && (!Entry::Internal::IsRunner() || !IsolatedStorage() ||
					s_machine.trial || s_machine.edit || !s_machine.points.empty()))
					return ErrorReply("conflict");
				const auto mode = kind == "over" ? PineStep::Kind::Over :
					kind == "out" ? PineStep::Kind::Out :
					kind == "slot" ? PineStep::Kind::Slot : PineStep::Kind::Into;
				u32 caller = UINT32_MAX, sp = 0, entry = UINT32_MAX;
				if (mode == PineStep::Kind::Out && !Frames::Caller(cpu, entry, caller, sp))
					return ErrorReply("unavailable");
				if (!PineStep::Begin(cpu, mode, caller, sp, entry))
					return ErrorReply("unavailable");
				if (mode == PineStep::Kind::Slot)
					s_suppress_persistence.store(true, std::memory_order_release);
				s_machine.reset_ee |= cpu == BREAKPOINT_EE;
				s_machine.reset_iop |= cpu == BREAKPOINT_IOP;
			}
			s_machine.motion = Motion{cpu, request.HasMember("frames") ? request["frames"].GetUint() : 600,
				step, step ? 0 : Address(request["addr"]), persistent, resume};
			ResetBlocks();
			Pause(false);
			return {};
		}

		PinePoint::Definition PointDefinition(const Value& request, bool watch, bool temporary)
		{
			PinePoint::Definition point;
			point.temporary = temporary;
			if (watch)
			{
				const auto& range = request["range"];
				point.start = Address(range[1]);
				point.end = point.start + range[2].GetUint();
				point.access = request["access"] == "write" ? MEMCHECK_WRITE :
				               request["access"] == "read"  ? MEMCHECK_READ : MEMCHECK_READWRITE;
			}
			else
				point.start = Address(request["addr"]);

			if (request.HasMember("condition"))
				point.condition = String(request["condition"]);
			if (request.HasMember("maxHits"))
				point.maxHits = request["maxHits"].GetUint();
			auto& options = point.options;
			options.enabled = !request.HasMember("enabled") || request["enabled"].GetBool();
			options.change = request.HasMember("change") && request["change"].GetBool();
			options.afterAccess = request.HasMember("afterAccess") && request["afterAccess"].GetBool();
			options.log = request.HasMember("log") && request["log"].GetBool();
			options.resume = request.HasMember("continue") && request["continue"].GetBool();
			if (request.HasMember("format"))
				options.format = String(request["format"]);
			if (request.HasMember("description"))
				options.description = String(request["description"]);
			return point;
		}

		std::string ArmProfile(const Value& request, BreakPointCpu cpu)
		{
			if (!Traps(cpu))
				return ErrorReply("unsupported");
			if (!s_machine.points.empty())
				return ErrorReply("conflict");
			if (!VMManager::Internal::HasBootedELF() || VMManager::GetDiscSerial() != String(request["serial"]) ||
				VMManager::GetCurrentCRC() != Address(request["crc"]) || VMManager::GetCurrentELFDigest() != String(request["elfSha256"]))
				return ErrorReply("wrongImage");

			std::vector<PinePoint::Definition> definitions;
			std::vector<Point> owned;
			for (const auto& row : request["points"].GetArray())
			{
				const bool watch = row.HasMember("range");
				const auto point = PointDefinition(row, watch, row.HasMember("temporary") && row["temporary"].GetBool());
				if ((point.options.change || point.options.afterAccess) && !PinePoint::SupportsChange(cpu))
					return ErrorReply("unsupported");
				const u32 size = watch ? row["range"][2].GetUint() : 4;
				const u8* memory = Ram(cpu, point.start, size);
				// A saved instruction names the physical bytes of the capture.
				// Reject a virtual address that now fetches a different page.
				if (!memory || (!watch && VirtualWord(cpu, point.start) != memory))
					return ErrorReply("unmapped");
				SHA256Digest hash;
				hash.Update(memory, size);
				if (hash.FinalHex() != String(row["sha256"]))
					return ErrorReply("wrongImage");
				definitions.push_back(point);
				owned.push_back({cpu, point.start, point.end, point.access, point.temporary});
			}

			if (!CBreakPoints::ArmPinePoints(cpu, definitions))
				return ErrorReply("conflict");
			s_machine.points.swap(owned);
			s_machine.reset_ee |= cpu == BREAKPOINT_EE;
			s_machine.reset_iop |= cpu == BREAKPOINT_IOP;
			ResetBlocks();
			Reply reply;
			reply.Put("at", Token());
			reply.Put("guard", String(request["guard"]));
			reply.AddMember("armed", request["points"].Size(), reply.GetAllocator());
			return reply.Finish();
		}

		std::string ChangePoint(const Value& request, Text op, BreakPointCpu cpu)
		{
			const bool run = op == "step" || op == "runTo";
			const bool replace = !run && request["action"] == "replace";
			const bool add = run || request["action"] != "remove";
			if (add && !Traps(cpu))
				return ErrorReply("unsupported");
			if (op == "step")
				return StartMotion(request, cpu, true);
			bool persistent = false;
			if (add && !replace && s_machine.points.size() >= 64)
				return ErrorReply("quota");
			const bool temporary = run || (request.HasMember("temporary") && request["temporary"].GetBool());
			const auto definition = PointDefinition(request, op == "watchpoint", temporary);
			const Point point{cpu, definition.start, definition.end, definition.access, temporary};
			if (op == "watchpoint")
			{
				if (!Ram(request["range"]))
					return ErrorReply("unmapped");
			}
			else if (run)
			{
				if (!s_machine.owned)
					return ErrorReply("denied");
				const u32 pc = DebugInterface::get(cpu).getPC();
				if (!VirtualWord(cpu, point.start) || point.start == pc ||
					(cpu == BREAKPOINT_EE && standardizeBreakpointAddress(pc) == standardizeBreakpointAddress(point.start)))
					return ErrorReply("unavailable");
			}
			else if (add && !VirtualWord(cpu, point.start))
				return ErrorReply("unmapped");

			Reply reply;
			if (add)
			{
				const auto& options = definition.options;
				const auto condition = definition.condition;
				if ((options.change || options.afterAccess) && !PinePoint::SupportsChange(cpu))
					return ErrorReply("unsupported");
				auto pos = s_machine.points.end();
				PinePoint::Target previous{};
				if (replace)
				{
					const auto& old = request["previous"];
					previous.start = old.IsArray() ? Address(old[1]) : Address(old);
					if (old.IsArray())
						previous.end = previous.start + old[2].GetUint();
					pos = std::find_if(s_machine.points.begin(), s_machine.points.end(), [&](const Point& other) {
						return other.cpu == cpu && other.start == previous.start && other.end == previous.end;
					});
					if (pos == s_machine.points.end())
						return ErrorReply("conflict");
					previous.temporary = pos->temporary;
				}
				if (!CBreakPoints::AddPinePoint(cpu, point.start, point.end, point.access, temporary,
						condition, definition.maxHits, options, replace ? &previous : nullptr))
				{
					auto& debug = DebugInterface::get(cpu);
					if ((!condition.empty() && !CompilePoint(debug, condition)) ||
						(options.log && !PinePoint::ValidFormat(debug, options.format)))
						return ErrorReply("invalid");
					if (!run || !CBreakPoints::IsPineBreakpoint(cpu, point.start))
						return ErrorReply("conflict");
					const auto existing = CBreakPoints::GetBreakpoints(cpu, true);
					const auto found = std::find_if(existing.begin(), existing.end(), [&](const auto& bp) {
						return bp.pine && bp.cpu == cpu && bp.addr == point.start && bp.enabled && !bp.hasCond && !bp.continueOnHit;
					});
					if (found == existing.end())
						return ErrorReply("conflict");
					persistent = !found->temporary;
				}
				else if (replace)
					*pos = point;
				else
					s_machine.points.push_back(point);
			}
			else
			{
				auto pos = std::find_if(s_machine.points.begin(), s_machine.points.end(), [&](const Point& other) {
					return other.cpu == cpu && other.start == point.start && other.end == point.end &&
					       other.access == point.access;
				});
				if (pos == s_machine.points.end())
					return ErrorReply("conflict");
				CBreakPoints::RemovePinePoint(cpu, point.start, point.end, pos->temporary);
				s_machine.points.erase(pos);
			}
			s_machine.reset_ee |= cpu == BREAKPOINT_EE;
			s_machine.reset_iop |= cpu == BREAKPOINT_IOP;
			if (run)
				return StartMotion(request, cpu, false, persistent);
			ResetBlocks();
			reply.Put("at", Token());
			return reply.Finish();
		}
	} // namespace

	bool ExecutionActive()
	{
		return Run::Active() || s_machine.motion.has_value();
	}

	void OnVSync()
	{
		const bool limit = s_machine.motion && s_machine.motion->frames && --s_machine.motion->frames == 0;
		if ((Run::OnVSync() || limit) && !Stopped())
			Pause(true);
	}

	std::string FinishRun(const char* failure)
	{
		if (!Stopped())
			Pause(true);
		if (!Stopped())
		{
			Run::Reset();
			EndMotion();
			return R"({"ok":false,"error":"fault","effect":"unknown"})";
		}
		if (s_machine.motion)
		{
			const auto motion = *s_machine.motion;
			EndMotion();
			ResetBlocks();
			if (motion.resume && !failure && s_machine.step && !s_machine.step->exception &&
				!s_machine.step->uncertain && !PineStep::Pending(motion.cpu))
			{
				ReleasePause();
				Reply resumed;
				resumed.State();
				return resumed.Finish();
			}
			Reply reply;
			reply.State();
			if (!motion.step)
			{
				const auto& hit = s_machine.hit;
				const bool reached = hit && hit->cpu == motion.cpu && hit->access == MEMCHECK_INVALID &&
					(hit->pc == motion.destination || (motion.cpu == BREAKPOINT_EE &&
						standardizeBreakpointAddress(hit->pc) == standardizeBreakpointAddress(motion.destination)));
				reply.Put("runTo", Word(motion.destination));
				reply.AddMember("reached", reached, reply.GetAllocator());
				reply.AddMember("persistent", reached && motion.persistent, reply.GetAllocator());
			}
			if (!failure && !s_machine.step && !s_machine.hit)
				failure = motion.frames ? "incomplete" : "timeout";
			if (!failure && s_machine.step && s_machine.step->uncertain)
				failure = "incomplete";
			if (failure)
			{
				reply.AddMember("ok", false, reply.GetAllocator());
				reply.Put("error", failure);
				reply.Put("effect", "advanced");
				return Catalog::JsonToString(reply);
			}
			reply.Put("target", Word(DebugInterface::get(motion.cpu).getPC()));
			return reply.Finish();
		}
		if (PineRetire::GuardTripped())
			failure = "unsafe";
		const auto result = Run::Seal(Token(), failure ? failure : (s_machine.owned ? nullptr : "incomplete"));
		if (result.empty())
			Pause(false);
		else
		{
			Document doc;
			if (Catalog::ParseJson(result, &doc) && doc.HasMember("hit"))
			{
				const auto& h = doc["hit"];
				StoreHit event{h["id"].GetUint(), Address(h["pc"]), Address(h["word"]), Address(h["addr"]), 0};
				auto value = StringUtil::DecodeHex(String(h["new"]));
				std::memcpy(&event.value, value->data(), 4);
				s_machine.witness = event;
				if (!s_machine.ran_edited && SameMapping(event.pc, 4) &&
					!std::memcmp(eeMem->Main + event.pc, &event.word, 4))
				{
					s_machine.executed.emplace(event.pc, event.word);
					if (doc.HasMember("prior") && event.pc >= 4 && SameMapping(event.pc - 4, 4))
					{
						const u32 word = Address(doc["prior"]);
						if (!std::memcmp(eeMem->Main + event.pc - 4, &word, 4))
							s_machine.executed.emplace(event.pc - 4, word);
					}
				}
				s_machine.witness_ref = String(doc["ref"]);
			}
		}
		return result;
	}

	void OnPauseChanged(bool paused)
	{
		if (!paused)
		{
			Entry::Clear();
			// Once execution resumes the same bytes may belong to a new guest write.
			s_machine.witness.reset();
			if (s_machine.edit)
			{
				s_machine.ran_edited = true;
				if (!s_machine.trial)
					s_machine.edit.reset();
				else if (s_machine.data_edit)
					s_machine.undo_expired = true;
			}
			s_machine.owned = false;
			s_machine.hit.reset();
			s_machine.step.reset();
			PublishState();
			return;
		}
		Advance();
		s_machine.owned = s_machine.changing_pause || (Run::Active() && PineRetire::Stopped());
		s_machine.hit.reset();
		if (CBreakPoints::GetPineTriggered() && !s_machine.points.empty())
		{
			const auto cpu = CBreakPoints::GetBreakpointTriggeredCpu();
			if (cpu == BREAKPOINT_EE || cpu == BREAKPOINT_IOP)
			{
				s_machine.hit = Trigger{cpu, DebugInterface::get(cpu).getPC(), CBreakPoints::GetTriggeredAccess(),
					CBreakPoints::GetTriggeredAddress(), PinePoint::PredicateFault()};
				s_machine.owned = true;
				CBreakPoints::DisableExpiredPinePoints();
				CBreakPoints::SetBreakpointTriggered(false);
			}
		}
		if (!s_machine.hit && s_machine.motion && s_machine.motion->step &&
			(PineStep::Stopped() || PineStep::Pending(s_machine.motion->cpu)))
		{
			s_machine.step = PineStep::Get();
			s_machine.stepped_cpu = s_machine.motion->cpu;
			s_machine.owned = true;
		}
		RemovePoints(true);
		PublishState();
	}

	bool OwnsPause()
	{
		return Stopped() && s_machine.owned;
	}

	void SetPauseHandoff(bool (*claim)())
	{
		s_pause_handoff = claim;
	}

	void AdoptPausedVM()
	{
		if (Stopped())
		{
			Advance();
			s_machine.owned = true;
		}
	}

	bool OwnsScript()
	{
		return s_machine.trial;
	}

	bool Dirty()
	{
		return Entry::Internal::Requested() || s_suppress_persistence.load(std::memory_order_acquire);
	}

	bool SuppressFirmwareWrites()
	{
		// Checkpoint runners load firmware before a controller connects.
		return Entry::Internal::IsRunner() || s_suppress_persistence.load(std::memory_order_acquire);
	}

	void Cleanup()
	{
		s_machine.point_sample.reset();
		if (!Checkpoint::Input().empty())
			s_suppress_persistence.store(true, std::memory_order_release);
		if (s_machine.trial)
			PadScript::StopScript();
		if (PineRetire::Guarded())
			ResetGuards();
		Run::Reset();
		EndMotion();
		PinePoint::Reset();
		Modules::Reset();
		if (Dirty() && VMManager::GetState() == VMState::Running)
			Pause(true);
		if (!s_machine.points.empty())
		{
			IopThread::VmHold hold;
			RemovePoints(false);
		}
		ResetBlocks();
		if (Stopped() && s_machine.owned && !Dirty())
			ReleasePause();
		s_machine.owned = false;
		s_machine.hit.reset();
		s_machine.step.reset();
		Advance();
	}

	void Reset(ResetScope scope)
	{
		Entry::Clear();
		if (s_machine.trial)
			PadScript::StopScript();
		if (PineRetire::Guarded())
			ResetGuards();
		Run::Reset();
		EndMotion();
		PinePoint::Reset();
		Modules::Reset();
		if (!s_machine.points.empty())
		{
			IopThread::VmHold hold;
			RemovePoints(false);
		}
		PineStep::Reset();
		// A continuation carries only the publication number, so never recycle it across epochs.
		const u32 publication = s_machine.publication;
		s_machine = {};
		s_machine.publication = publication;
		// The IOP can still flush firmware after the controller is revoked.
		if (scope == ResetScope::Machine)
			s_suppress_persistence.store(false, std::memory_order_release);
		if (s_epoch)
			++s_epoch;
	}

	std::string Describe(bool disposable)
	{
		if (!s_epoch || (!Stopped() && VMManager::GetState() != VMState::Running))
			return {};
		if (Stopped() && !s_machine.stop)
			Advance();
		Reply reply;
		DescribeState(reply, disposable);
		return Catalog::JsonToString(reply);
	}

	std::string Execute(std::string_view request, bool disposable, std::string_view owner, Run::Clock::time_point deadline)
	{
		ResetBlocks();
		Document r;
		if (!Catalog::ParseJson(request, &r) || !ValidRequest(r))
			return ErrorReply("invalid");
		const Text op = String(r["op"]);
		Reply reply;
		auto& alloc = reply.GetAllocator();
		if (op == "close")
		{
			Cleanup();
			reply.Put("state", "closed");
			return reply.Finish();
		}
		if (!s_epoch || (!Stopped() && VMManager::GetState() != VMState::Running))
			return ErrorReply("unavailable");
		if (op == "samplePoints")
			return disposable ? SamplePoints(r) : ErrorReply("denied");
		if (op == "sample" || op == "info")
		{
			reply.AddMember("epoch", s_epoch, alloc);
			reply.AddMember("frame", s_machine.trial ? Run::Frame() : g_FrameCount, alloc);
			if (op == "sample")
			{
				if (s_machine.publication == UINT32_MAX)
					return ErrorReply("quota");
				reply.AddMember("publication", ++s_machine.publication, alloc);
				reply.AddMember("ageMs", 0u, alloc);
			}
			else
			{
				DescribeState(reply, disposable);
				Run::DescribeConfig(reply);
				reply.Put("serial", VMManager::GetDiscSerial());
				reply.Put("crc", Word(VMManager::GetCurrentCRC()));
				if (VMManager::Internal::HasBootedELF() && !VMManager::GetCurrentELFDigest().empty())
					reply.Put("elfSha256", VMManager::GetCurrentELFDigest());
				if (disposable && !Checkpoint::Input().empty())
					reply.Put("input", Checkpoint::Input());
				if (s_machine.trial)
				{
					reply.Put("ref", s_machine.load_ref);
					reply.Put("image", s_machine.base);
				}
			}
			return reply.Finish();
		}
		if (op == "pause")
		{
			if (Stopped())
				return ErrorReply("busy");
			Pause(true);
			reply.State();
			return reply.Finish();
		}
		if (!Stopped() || !s_machine.stop || String(r["at"]) != Token())
			return ErrorReply("stale");
		if (s_machine.failed)
			return ErrorReply("fault");
		if (const auto pending = PineStep::Internal::target; PineStep::Pending(pending))
		{
			if (op == "resume")
			{
				if (!disposable || !s_machine.owned || !r.HasMember("n") || !Traps(pending) || s_machine.stop == UINT32_MAX)
					return ErrorReply("denied");
				return StartMotion(r, pending, true);
			}
			if (r.HasMember("n") && !(op == "step" && r["kind"] == "into" && r["cpu"] == CpuName(pending)))
				return ErrorReply("conflict");
		}
		if (op == "load")
		{
			if (!disposable || !s_machine.owned || !r.HasMember("n"))
				return ErrorReply("denied");
			return LoadTrial(r, owner);
		}
		if (s_machine.reload_required && r.HasMember("n"))
			return ErrorReply("unsafe");
		if (s_machine.trial && r.HasMember("n") && op != "run" && op != "edit" && op != "undo")
			return ErrorReply("denied");
		if (op == "edit" && !s_machine.trial)
			return ErrorReply("unavailable");
		if (op == "run")
		{
			if (s_machine.trial && (PineRetire::GuardTripped() || !GuardedImage() ||
				ImageDigest() != (s_machine.edit ? s_machine.post : s_machine.base)))
				return ErrorReply("wrongImage");
			if (!disposable || !s_machine.owned || !r.HasMember("n"))
				return ErrorReply("denied");
			if (!s_machine.points.empty())
				return ErrorReply("conflict");
			if (const char* error = Run::Begin(r, owner, s_epoch, deadline,
				{s_machine.load_ref, s_machine.base, s_machine.edit ? s_machine.post : s_machine.base, s_machine.edit_ref,
					s_machine.code_ref, s_machine.code}))
				return ErrorReply(error);
			if (r.HasMember("omitDraw") || r.HasMember("omitGroup"))
			{
				s_machine.reload_required = true;
				s_suppress_persistence.store(true, std::memory_order_release);
			}
			Pause(false);
			return {};
		}
		if (op == "resume")
		{
			if (s_machine.owned)
				ReleasePause();
			reply.State();
			return reply.Finish();
		}

		const auto cpu = r.HasMember("cpu") && r["cpu"] == "iop" ? BREAKPOINT_IOP : BREAKPOINT_EE;
		const bool edit = op == "edit" || op == "write" || op == "undo" || op == "setRegister" || op == "setPC";
		const bool trap = op == "step" || op == "runTo" || op == "breakpoint" || op == "watchpoint" || op == "armProfile";
		if (!edit && !trap)
			return ValidInspect(r) ? InspectExtra(r) : Inspect(r, op, cpu, disposable);
		if (!disposable || (!s_machine.owned && op != "undo" && !(r.HasMember("action") && r["action"] == "remove")))
			return ErrorReply("denied");
		if (!r.HasMember("n") || !Count(r["n"], UINT32_MAX))
			return ErrorReply("invalid");
		if (s_machine.stop == UINT32_MAX)
			return ErrorReply("quota");
		if (op == "armProfile")
			return ArmProfile(r, cpu);
		if (trap)
			return ChangePoint(r, op, cpu);
		return ApplyEdit(r, op, cpu, owner);
	}
#endif
} // namespace PineDebug
