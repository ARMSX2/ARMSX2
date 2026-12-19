// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "DebugTools/PineMachine.h"
#include "DebugTools/PineSession.h"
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
#include <charconv>
#include <cstring>
#include <optional>

namespace PineDebug
{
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
		if (!r.HasMember("at") || String(r["at"]).empty() || String(r["at"]).size() > 21)
			return false;
		if (ValidInspect(r))
			return true;
		if (op == "resume")
			return fields({"at"});
		if (op == "read")
			return fields({"at", "ranges"}) && ValidSpans(r["ranges"], false);
		if (op == "write")
			return fields({"at", "writes"}) && ValidSpans(r["writes"], true);
		if (op == "undo")
			return fields({"at", "edit"}) && Count(r["edit"], UINT32_MAX);
		if (op == "search")
			return fields({"at", "range", "bytes", "limit"}) && Range(r["range"], 4 * 1024 * 1024) &&
			       Count(r["limit"], 256) &&
			       !String(r["bytes"]).empty() && String(r["bytes"]).size() <= 512 &&
			       Hex(r["bytes"], (String(r["bytes"]).size() / 2) * 2);
		if (!r.HasMember("cpu") || (r["cpu"] != "ee" && r["cpu"] != "iop"))
			return false;
		if (op == "registers" || op == "stack" || op == "threads" || op == "breakpoints")
			return fields({"at", "cpu"});
		if (op == "disasm")
			return fields({"at", "cpu", "addr", "count"}) && Hex(r["addr"], 8) &&
			       (Address(r["addr"]) % 4 == 0) && Count(r["count"], 128);
		if (op == "symbols")
			return fields({"at", "cpu", "query", "limit"}) && r["query"].IsString() &&
			       String(r["query"]).size() <= 128 && Count(r["limit"], 64);
		if (op == "setRegister")
		{
			const size_t digits = r["cpu"] == "ee" ? 32 : 8;
			return fields({"at", "cpu", "index", "expected", "value"}) && Count(r["index"], 31) &&
			       Hex(r["expected"], digits) && Hex(r["value"], digits);
		}
		if (op == "setPC")
			return fields({"at", "cpu", "expected", "value"}) && Hex(r["expected"], 8) && Hex(r["value"], 8) &&
			       Address(r["expected"]) % 4 == 0 && Address(r["value"]) % 4 == 0;
		if (op == "runTo")
			return fields({"at", "cpu", "addr"}) && Hex(r["addr"], 8) && Address(r["addr"]) % 4 == 0;
		if (op == "step")
			return fields({"at", "cpu", "kind"}) && (r["kind"] == "into" || r["kind"] == "over" || r["kind"] == "out");
		if (!r.HasMember("action") || (r["action"] != "add" && r["action"] != "remove"))
			return false;
		size_t options = 0;
		if (r["action"] == "add")
		{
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
			if (op == "breakpoint" && r.HasMember("temporary"))
			{
				if (!r["temporary"].IsBool() || (r["temporary"].GetBool() && r.HasMember("maxHits") && r["maxHits"].GetUint()))
					return false;
				++options;
			}
		}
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
		};

		struct Machine
		{
			u32 stop = 0;
			u32 publication = 0;
			bool owned = false;
			bool changing_pause = false;
			bool ran_edited = false;
			bool reset_ee = false;
			bool reset_iop = false;
			std::optional<Trigger> hit;
			std::optional<Edit> edit;
			std::vector<Point> points;
		};

		Machine s_machine;
		std::atomic_bool s_suppress_persistence{false};
		u32 s_epoch = 1;
		std::optional<IopThread::VmHold> s_batch;

		bool Stopped()
		{
			return VMManager::GetState() == VMState::Paused;
		}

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

		// The stack walker also follows guest return addresses and saved stack pointers.
		const u8* VirtualWord(BreakPointCpu cpu, u32 address)
		{
			if (address % 4)
				return nullptr;
			if (cpu == BREAKPOINT_IOP)
			{
				if (address >= 0x80000000 && address < 0xc0000000)
					address &= 0x1fffffff;
				return Ram(cpu, address, 4);
			}
			if (!eeMem || !vtlb_private::vtlbdata.vmap)
				return nullptr;
			const auto page = vtlb_private::vtlbdata.vmap[address >> vtlb_private::VTLB_PAGE_BITS];
			if (page.isHandler(address))
				return nullptr;
			const uptr offset = page.assumePtr(address) - reinterpret_cast<uptr>(eeMem->Main);
			return offset < Ps2MemSize::ExposedRam ? Ram(cpu, static_cast<u32>(offset), 4) : nullptr;
		}

		template <typename Interface>
		class StackReader final : public Interface
		{
		public:
			bool isValidAddress(u32 address) override
			{
				return m_remaining && VirtualWord(this->getCpuType(), address);
			}

			u32 Read32(u32 address, bool* valid = nullptr) override
			{
				u32 result = 0;
				const u8* data = m_remaining ? VirtualWord(this->getCpuType(), address) : nullptr;
				if (valid)
					*valid = data != nullptr;
				if (data)
				{
					--m_remaining;
					std::memcpy(&result, data, sizeof(result));
				}
				return result;
			}

		private:
			u32 m_remaining = 65536;
		};

		std::vector<MipsStackWalk::StackFrame> Stack(BreakPointCpu cpu)
		{
			if (cpu == BREAKPOINT_EE)
				return StackReader<R5900DebugInterface>().StackTrace(nullptr);
			return StackReader<R3000DebugInterface>().StackTrace(nullptr);
		}

		bool Traps(BreakPointCpu cpu)
		{
#ifdef ARCH_ARM64
			if (cpu == BREAKPOINT_EE && Cpu == &recCpu)
				return true;
			if (cpu == BREAKPOINT_IOP && psxCpu == &psxRec && IopThread::GetMode() == IopThreadMode::Off)
				return true;
#endif
#ifdef PCSX2_DEVBUILD
			return cpu == BREAKPOINT_EE ? Cpu == &intCpu :
			                              psxCpu == &psxInt && IopThread::GetMode() == IopThreadMode::Off;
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

			void State()
			{
				Put("state", Stopped() ? "stopped" : "running");
				if (Stopped())
				{
					Put("at", Token());
					if (s_machine.hit)
					{
						const auto& hit = *s_machine.hit;
						const bool watch = hit.access != MEMCHECK_INVALID;
						Put("reason", watch ? "watchpoint" : "breakpoint");
						Put("cpu", CpuName(hit.cpu));
						Put("pc", Word(hit.pc));
						if (watch)
						{
							Put("access", hit.access == MEMCHECK_READ ? "read" : "write");
							Put("addr", Word(hit.address));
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

		void Resume()
		{
			if (s_machine.hit)
			{
				const auto& hit = *s_machine.hit;
				bool active = false;
				if (hit.access == MEMCHECK_INVALID)
				{
					active = CBreakPoints::IsPineBreakpoint(hit.cpu, hit.pc) ||
					         CBreakPoints::IsPineBreakpoint(hit.cpu, hit.pc + 4);
				}
				else
				{
					for (const auto& check : CBreakPoints::GetMemChecks(hit.cpu))
					{
						if (check.pine && check.result && (hit.access & check.memCond))
							active = true;
					}
				}
				if (active && DebugInterface::get(hit.cpu).getPC() == hit.pc)
					CBreakPoints::SetSkipFirst(hit.cpu, hit.pc);
			}
			Pause(false);
		}

		void DescribeState(Reply& reply, bool disposable)
		{
			reply.State();
			reply.Put("mode", disposable ? "debugger" : "live");
			auto& alloc = reply.GetAllocator();
			Value caps(rapidjson::kArrayType);
			for (const char* cap : {"info", "sample", "read", "registers", "disasm", "search", "symbols", "stack",
					 "threads", "breakpoints", "pause", "resume", "close", "assemble", "evaluate", "modules", "variables",
					 "function", "readLocal"})
				caps.PushBack(reply.Str(cap), alloc);
			if (disposable)
			{
				for (const char* cap : {"write", "undo", "setRegister", "setPC"})
					caps.PushBack(reply.Str(cap), alloc);
				if (Traps(BREAKPOINT_EE) || Traps(BREAKPOINT_IOP))
				{
					for (const char* cap : {"breakpoint", "watchpoint", "step", "runTo", "breakpoint.condition",
							 "breakpoint.maxHits", "breakpoint.temporary", "watchpoint.condition", "watchpoint.maxHits"})
						caps.PushBack(reply.Str(cap), alloc);
					for (auto cpu : DEBUG_CPUS)
					{
						if (Traps(cpu))
							caps.PushBack(reply.Str(fmt::format("{}.traps", CpuName(cpu))), alloc);
					}
				}
			}
			reply.AddMember("caps", caps, alloc);
		}

		std::string RegisterHex(u128 value, int bits)
		{
			if (bits == 128)
				return fmt::format("{:016x}{:016x}", value._u64[1], value._u64[0]);
			return Word(value._u32[0]);
		}

		void Registers(Reply& reply, DebugInterface& debug)
		{
			auto& alloc = reply.GetAllocator();
			Value groups(rapidjson::kArrayType);
			for (int cat = 0; cat < debug.getRegisterCategoryCount(); ++cat)
			{
				if (cat == EECAT_GSPRIV)
					continue;
				Value group(rapidjson::kObjectType);
				group.AddMember("name", reply.Str(debug.getRegisterCategoryName(cat)), alloc);
				Value registers(rapidjson::kArrayType);
				for (int i = 0; i < debug.getRegisterCount(cat); ++i)
				{
					Value reg(rapidjson::kObjectType);
					reg.AddMember("name", reply.Str(debug.getRegisterName(cat, i)), alloc);
					const int bits = cat == EECAT_GPR && i == 32 ? 32 : debug.getRegisterSize(cat);
					reg.AddMember("value", reply.Str(RegisterHex(debug.getRegister(cat, i), bits)), alloc);
					registers.PushBack(reg, alloc);
				}
				group.AddMember("registers", registers, alloc);
				groups.PushBack(group, alloc);
			}
			reply.AddMember("groups", groups, alloc);
			reply.Put("pc", Word(debug.getPC()));
			reply.Put("cycles", std::to_string(debug.getCycles()));
		}

		void ListPoints(Reply& reply, BreakPointCpu cpu)
		{
			auto& alloc = reply.GetAllocator();
			Value points(rapidjson::kArrayType), watches(rapidjson::kArrayType);
			auto details = [&](Value& item, const auto& point) {
				item.AddMember("owned", point.pine, alloc);
				item.AddMember("hits", point.totalHits, alloc);
				item.AddMember("maxHits", point.maxHits, alloc);
				item.AddMember("conditional", point.hasCond, alloc);
				if (point.pine && point.hasCond)
					item.AddMember("condition", reply.Str(point.cond.expressionString), alloc);
			};
			for (const auto& bp : CBreakPoints::GetBreakpoints(cpu, true))
			{
				if (bp.cpu != cpu)
					continue;
				Value item(rapidjson::kObjectType);
				item.AddMember("addr", reply.Str(Word(bp.addr)), alloc);
				item.AddMember("enabled", bp.enabled, alloc);
				details(item, bp);
				item.AddMember("temporary", bp.temporary, alloc);
				points.PushBack(item, alloc);
			}
			for (const auto& watch : CBreakPoints::GetMemChecks(cpu))
			{
				Value item(rapidjson::kObjectType);
				item.AddMember("addr", reply.Str(Word(watch.start)), alloc);
				item.AddMember("size", watch.end - watch.start, alloc);
				details(item, watch);
				item.AddMember("enabled", (watch.result & MEMCHECK_BREAK) != 0, alloc);
				item.AddMember("access", reply.Str(watch.memCond == MEMCHECK_WRITE ? "write" : watch.memCond == MEMCHECK_READ ? "read" :
																																"both"),
					alloc);
				watches.PushBack(item, alloc);
			}
			reply.AddMember("points", points, alloc);
			reply.AddMember("watches", watches, alloc);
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

		std::string Inspect(const Value& request, Text op, BreakPointCpu cpu)
		{
			auto& debug = DebugInterface::get(cpu);
			Reply reply;
			auto& alloc = reply.GetAllocator();
			if (op == "read")
			{
				Value bytes(rapidjson::kArrayType);
				for (const auto& range : request["ranges"].GetArray())
				{
					const auto* data = Ram(range);
					if (!data)
						return ErrorReply("unmapped");
					bytes.PushBack(reply.Str(StringUtil::EncodeHex(data, range[2].GetUint())), alloc);
				}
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
				Registers(reply, debug);
			else if (op == "symbols")
				Symbols(reply, debug, String(request["query"]), request["limit"].GetUint());
			else if (op == "breakpoints")
			{
				if (CBreakPoints::GetNumBreakpoints() + CBreakPoints::GetNumMemchecks() > 256)
					return ErrorReply("quota");
				ListPoints(reply, cpu);
			}
			else if (op == "threads")
			{
				if (!Threads(reply, debug))
					return ErrorReply("unavailable");
			}
			else if (op == "stack")
			{
				Value frames(rapidjson::kArrayType);
				for (const auto& frame : Stack(cpu))
				{
					if (frames.Size() == 64 || frame.pc == UINT32_MAX)
						break;
					Value item(rapidjson::kObjectType);
					item.AddMember("pc", reply.Str(Word(frame.pc)), alloc);
					item.AddMember("entry", reply.Str(Word(frame.entry)), alloc);
					item.AddMember("sp", reply.Str(Word(frame.sp)), alloc);
					item.AddMember("size", static_cast<u32>(frame.stackSize), alloc);
					frames.PushBack(item, alloc);
				}
				reply.AddMember("frames", frames, alloc);
				reply.AddMember("estimated", true, alloc);
			}
			else
				return ErrorReply("unsupported");
			return reply.Finish();
		}

		void InvalidateCode(BreakPointCpu cpu, u32 address, u32 size)
		{
			const u32 words = ((address & 3) + size + 3) / 4;
			if (cpu == BREAKPOINT_EE)
				Cpu->Clear(address & ~3u, words);
			else
				psxCpu->Clear(address & ~3u, words);
		}

		bool Matches(const Change& change, bool is_register, const Bytes& bytes)
		{
			if (is_register)
			{
				const u128 current = DebugInterface::get(change.cpu).getRegister(0, change.address);
				return std::memcmp(&current, bytes.data(), bytes.size()) == 0;
			}
			const auto* data = Ram(change.cpu, change.address, static_cast<u32>(bytes.size()));
			return data && std::memcmp(data, bytes.data(), bytes.size()) == 0;
		}

		void Store(const Change& change, bool is_register, const Bytes& bytes)
		{
			if (is_register)
			{
				u128 value = {};
				std::memcpy(&value, bytes.data(), bytes.size());
				DebugInterface::get(change.cpu).setRegister(0, change.address, value);
			}
			else
			{
				const u32 size = static_cast<u32>(bytes.size());
				std::memcpy(Ram(change.cpu, change.address, size), bytes.data(), size);
				InvalidateCode(change.cpu, change.address, size);
			}
		}

		std::string ApplyEdit(const Value& request, Text op, BreakPointCpu cpu)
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
				if (op == "setPC")
				{
					if (cpu == BREAKPOINT_EE ? cpuRegs.branch || cpuRegs.IsDelaySlot : iopIsDelaySlot)
						return ErrorReply("unsafe");
					if (!VirtualWord(cpu, Address(request["value"])))
						return ErrorReply("unmapped");
				}
				// Both debug interfaces expose the PC as GPR category index 32.
				const u32 index = op == "setPC" ? 32 : request["index"].GetUint();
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

			// Check the complete set before changing the first byte. The paused VM
			// holds the IOP and no ranges point at handlers or translated pages.
			for (const auto& change : edit.changes)
			{
				if (!edit.is_register && (change.cpu == BREAKPOINT_EE ? !Cpu || !Cpu->Clear : !psxCpu || !psxCpu->Clear))
					return ErrorReply("unavailable");
				if (!Matches(change, edit.is_register, undo ? change.after : change.before))
					return ErrorReply(undo ? "conflict" : "mismatch");
			}
			s_suppress_persistence.store(true, std::memory_order_release);
			for (const auto& change : edit.changes)
				Store(change, edit.is_register, undo ? change.before : change.after);
			for (const auto& change : edit.changes)
			{
				if (!Matches(change, edit.is_register, undo ? change.before : change.after))
				{
					for (const auto& rollback : edit.changes)
						Store(rollback, edit.is_register, undo ? rollback.after : rollback.before);
					s_machine.ran_edited = true;
					Advance();
					return R"({"ok":false,"error":"fault","effect":"unknown"})";
				}
			}
			Reply reply;
			if (undo)
			{
				s_machine.edit.reset();
				s_suppress_persistence.store(s_machine.ran_edited, std::memory_order_release);
			}
			else
			{
				reply.AddMember("edit", edit.id, reply.GetAllocator());
				s_machine.edit.emplace(std::move(edit));
			}
			Advance();
			reply.Put("at", Token());
			return reply.Finish();
		}

		std::optional<u32> StepTarget(BreakPointCpu cpu, Text kind)
		{
			auto& debug = DebugInterface::get(cpu);
			u32 pc = debug.getPC();
			if (!VirtualWord(cpu, pc))
				return {};
			if (kind == "out")
			{
				const auto stack = Stack(cpu);
				if (stack.size() < 2)
					return {};
				return stack[1].pc;
			}
#ifdef ARCH_ARM64
			if (cpu == BREAKPOINT_EE && Cpu == &recCpu)
			{
				while (memRead32(pc) == 0x42000039)
				{
					pc += 4;
					if (!VirtualWord(cpu, pc))
						return {};
				}
			}
#endif
			StackReader<R5900DebugInterface> ee;
			StackReader<R3000DebugInterface> iop;
			const auto opcode = cpu == BREAKPOINT_EE ? MIPSAnalyst::GetOpcodeInfo(&ee, pc) :
			                                           MIPSAnalyst::GetOpcodeInfo(&iop, pc);
			if (opcode.isSyscall)
				return {};
			if (!opcode.isBranch)
				return pc + 4;
			// MIPSAnalyst folds branches comparing a register with itself into
			// unconditional branches. BNE and BNEL in that case never take the jump.
			const u32 op = opcode.encodedOpcode;
			const bool never = ((op >> 26) == 5 || (op >> 26) == 21) && MIPS_GET_RS(op) == MIPS_GET_RT(op);
			if (never || (kind == "over" && opcode.isLinkedBranch) || (opcode.isConditional && !opcode.conditionMet))
				return pc + 8;
			return opcode.branchTarget;
		}

		std::string ChangePoint(const Value& request, Text op, BreakPointCpu cpu)
		{
			const bool run = op == "step" || op == "runTo";
			const bool add = run || request["action"] == "add";
			if (add && !Traps(cpu))
				return ErrorReply("unsupported");
			if (add && s_machine.points.size() >= 64)
				return ErrorReply("quota");
			const bool temporary = run || (request.HasMember("temporary") && request["temporary"].GetBool());
			Point point{cpu, 0, 0, MEMCHECK_INVALID, temporary};
			if (op == "watchpoint")
			{
				const auto& range = request["range"];
				if (!Ram(range))
					return ErrorReply("unmapped");
				point.start = Address(range[1]);
				point.end = point.start + range[2].GetUint();
				if (add)
				{
					for (const auto& check : CBreakPoints::GetMemChecks(cpu))
					{
						const u32 start = cpu == BREAKPOINT_EE ? standardizeBreakpointAddress(check.start) : check.start;
						const u32 end = cpu == BREAKPOINT_EE ? standardizeBreakpointAddress(check.end) : check.end;
						if (point.start < end && start < point.end)
							return ErrorReply("conflict");
					}
				}
				point.access = request["access"] == "write" ? MEMCHECK_WRITE :
				               request["access"] == "read"  ? MEMCHECK_READ :
				                                              MEMCHECK_READWRITE;
			}
			else if (run)
			{
				if (!s_machine.owned)
					return ErrorReply("denied");
				const auto target = op == "step" ? StepTarget(cpu, String(request["kind"])) :
				                                   std::optional<u32>(Address(request["addr"]));
				const u32 pc = DebugInterface::get(cpu).getPC();
				if (!target || *target == pc || !VirtualWord(cpu, *target) ||
					(cpu == BREAKPOINT_EE && standardizeBreakpointAddress(pc) == standardizeBreakpointAddress(*target)))
					return ErrorReply("unavailable");
				point.start = *target;
			}
			else
			{
				point.start = Address(request["addr"]);
				if (add && !VirtualWord(cpu, point.start))
					return ErrorReply("unmapped");
			}

			Reply reply;
			if (add)
			{
				const Text condition = request.HasMember("condition") ? String(request["condition"]) : Text();
				const u32 max_hits = request.HasMember("maxHits") ? request["maxHits"].GetUint() : 0;
				if (!condition.empty() && !EvaluateCondition(DebugInterface::get(cpu), condition))
					return ErrorReply("invalid");
				if (!CBreakPoints::AddPinePoint(cpu, point.start, point.end, point.access, temporary, condition, max_hits))
					return ErrorReply("conflict");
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
			ResetBlocks();
			if (run)
			{
				Resume();
				reply.Put("target", Word(point.start));
				reply.State();
			}
			else
				reply.Put("at", Token());
			return reply.Finish();
		}
	} // namespace

	void OnPauseChanged(bool paused)
	{
		if (!paused)
		{
			// Once execution resumes the same bytes may belong to a new guest write.
			if (s_machine.edit)
			{
				s_machine.ran_edited = true;
				s_machine.edit.reset();
			}
			s_machine.owned = false;
			s_machine.hit.reset();
			PublishState();
			return;
		}
		Advance();
		s_machine.owned = s_machine.changing_pause;
		s_machine.hit.reset();
		if (CBreakPoints::GetPineTriggered() && !s_machine.points.empty())
		{
			const auto cpu = CBreakPoints::GetBreakpointTriggeredCpu();
			if (cpu == BREAKPOINT_EE || cpu == BREAKPOINT_IOP)
			{
				s_machine.hit = Trigger{cpu, DebugInterface::get(cpu).getPC(), CBreakPoints::GetTriggeredAccess(),
					CBreakPoints::GetTriggeredAddress()};
				s_machine.owned = true;
				CBreakPoints::DisableExpiredPinePoints();
				CBreakPoints::SetBreakpointTriggered(false);
			}
		}
		RemovePoints(true);
		PublishState();
	}

	bool OwnsPause()
	{
		return Stopped() && s_machine.owned;
	}

	void AdoptPausedVM()
	{
		if (Stopped())
		{
			Advance();
			s_machine.owned = true;
		}
	}

	bool Dirty()
	{
		return s_suppress_persistence.load(std::memory_order_acquire);
	}

	void Cleanup()
	{
		if (Dirty() && VMManager::GetState() == VMState::Running)
			Pause(true);
		if (!s_machine.points.empty())
		{
			IopThread::VmHold hold;
			RemovePoints(false);
		}
		ResetBlocks();
		if (Stopped() && s_machine.owned && !Dirty())
			Resume();
		s_machine.owned = false;
		s_machine.hit.reset();
		Advance();
	}

	void Reset()
	{
		if (!s_machine.points.empty())
		{
			IopThread::VmHold hold;
			RemovePoints(false);
		}
		s_machine = {};
		s_suppress_persistence.store(false, std::memory_order_release);
		if (s_epoch)
			++s_epoch;
	}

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

	std::string Execute(std::string_view request, bool disposable)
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
		if (op == "sample" || op == "info")
		{
			reply.AddMember("epoch", s_epoch, alloc);
			reply.AddMember("frame", g_FrameCount, alloc);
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
				reply.Put("serial", VMManager::GetDiscSerial());
				reply.Put("crc", Word(VMManager::GetCurrentCRC()));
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
		if (op == "resume")
		{
			if (s_machine.owned)
				Resume();
			reply.State();
			return reply.Finish();
		}

		const auto cpu = r.HasMember("cpu") && r["cpu"] == "iop" ? BREAKPOINT_IOP : BREAKPOINT_EE;
		const bool edit = op == "write" || op == "undo" || op == "setRegister" || op == "setPC";
		const bool trap = op == "step" || op == "runTo" || op == "breakpoint" || op == "watchpoint";
		if (!edit && !trap)
			return ValidInspect(r) ? InspectExtra(r) : Inspect(r, op, cpu);
		if (!disposable || (!s_machine.owned && op != "undo" && !(r.HasMember("action") && r["action"] == "remove")))
			return ErrorReply("denied");
		if (!r.HasMember("n") || !Count(r["n"], UINT32_MAX))
			return ErrorReply("invalid");
		if (s_machine.stop == UINT32_MAX)
			return ErrorReply("quota");
		if (trap)
			return ChangePoint(r, op, cpu);
		return ApplyEdit(r, op, cpu);
	}
} // namespace PineDebug
