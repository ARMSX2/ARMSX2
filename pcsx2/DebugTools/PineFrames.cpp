// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "DebugTools/PineFrames.h"

#include "Catalog/Json.h"
#include "DebugTools/BiosDebugData.h"
#include "DebugTools/PineInspect.h"
#include "DebugTools/SymbolGuardian.h"
#include "IopMem.h"
#include "MemoryTypes.h"
#include "R3000A.h"
#include "R5900.h"
#include "R5900IssueModel.h"
#include "VMManager.h"

#include "fmt/format.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <vector>

namespace PineDebug::Frames
{
	u32 LinkRegister(u32 word)
	{
		const u32 op = word >> 26;
		if (!op && (word & 63) == 9)
			return (word >> 11) & 31;
		return op == 3 || (op == 1 && ((word >> 16) & 28) == 16) ? 31 : 0;
	}

	namespace
	{
		constexpr u32 max_distance = 128 * 1024;

		struct Reader
		{
			BreakPointCpu cpu;
			u32 remaining = 65536;

			std::optional<u32> Word(u32 address, bool stack = false)
			{
				if (!remaining || address % 4)
					return {};
				--remaining;
				const auto offset = TranslateRam(cpu, address, 4);
				if (!offset || (stack && *offset != address) || (cpu == BREAKPOINT_IOP && !*offset))
					return {};
				u32 word;
				std::memcpy(&word, (cpu == BREAKPOINT_EE ? eeMem->Main : iopMem->Main) + *offset, 4);
				return word;
			}

			bool Branch(u32 word) const
			{
				return cpu == BREAKPOINT_EE ? R5900::Issue::IsBranch(word) : IOPHasDelaySlot(word);
			}

			int Adjustment(u32 word) const
			{
				const u32 op = word >> 26;
				if (((word >> 16) & 1023) == (29 << 5 | 29) &&
					(op == 8 || op == 9 || (cpu == BREAKPOINT_EE && (op == 24 || op == 25))))
					return static_cast<s16>(word);
				return 0;
			}
		};

		struct Frame
		{
			u32 pc, sp;
			std::optional<u32> word, entry, size, caller_sp, save, link, call, call_word, slot_word, target;
			std::string label;
			const char* phase = "unknown";
			const char* evidence = "unknown";
		};

		struct Trace
		{
			std::optional<u32> thread, context;
			u32 status = 0, base = 0, size = 0, root = 0, ra = 0;
			std::vector<Frame> frames;
			const char* reason = nullptr;
			bool more = false;
		};

		Frame Live(BreakPointCpu cpu, u32& ra)
		{
			if (cpu == BREAKPOINT_EE)
			{
				ra = cpuRegs.GPR.n.ra.UL[0];
				return {cpuRegs.pc, cpuRegs.GPR.n.sp.UL[0]};
			}
			ra = psxRegs.GPR.n.ra;
			return {psxRegs.pc, psxRegs.GPR.n.sp};
		}

		bool Select(Reader& reader, std::optional<u32> tid, Trace& trace)
		{
			if (VMManager::GetState() != VMState::Paused)
				return false;
			const bool ee = reader.cpu == BREAKPOINT_EE;
			const auto list = ee ? getEEThreads() : getIOPThreads();
			Frame& top = trace.frames.emplace_back(Live(reader.cpu, trace.ra));
			for (const auto& thread : list)
			{
				const bool running = thread->Status() == ThreadStatus::THS_RUN;
				if (tid ? *tid != thread->TID() : !running)
					continue;
				if (thread->Status() == ThreadStatus::THS_DORMANT || (ee && !thread->TID()))
					return !tid;
				const u32 base = thread->StackBase();
				const u32 size = thread->StackSize();
				if (!running)
				{
					const u32 ctx = thread->RegCtx();
					const u32 bytes = ee ? sizeof(EEInternalCtx) : 0x90;
					if (!ctx || bytes > size || ctx - base > size - bytes ||
						TranslateRam(reader.cpu, ctx, bytes) != ctx)
						return false;
					const u32 regs = offsetof(EEInternalCtx, gpr);
					const auto sp = reader.Word(ctx + (ee ? regs + 28 * 16 : 0x74), true);
					const auto ra = reader.Word(ctx + (ee ? regs + 30 * 16 : 0x7c), true);
					if (!sp || !ra || (!ee && reader.Word(ctx + 0x8c, true) != thread->PC()))
						return false;
					trace.context = ctx;
					top.pc = thread->PC();
					top.sp = *sp;
					trace.ra = *ra;
				}
				if (!size || top.sp % 4 || top.sp - base > size)
					return !tid;
				trace.thread = thread->TID();
				trace.status = static_cast<u32>(thread->Status());
				trace.base = base;
				trace.size = size;
				trace.root = thread->EntryPoint();
				return true;
			}
			return !tid;
		}

		std::optional<u32> FindEntry(Reader& reader, Frame& frame, u32 root)
		{
			const auto function = DebugInterface::get(reader.cpu).GetSymbolGuardian().FunctionOverlappingAddress(frame.pc);
			const u32 symbol = function.address.valid() ? function.address.value : UINT32_MAX;
			if (symbol <= frame.pc)
			{
				const size_t slash = function.name.find_last_of("/\\");
				frame.label = function.name.substr(slash == std::string::npos ? 0 : slash + 1, 96);
				for (char& c : frame.label)
					if (c < 32 || c > 126)
						c = '?';
			}
			if (symbol == frame.pc || root == frame.pc || reader.Adjustment(*frame.word) < 0)
				return frame.pc;
			for (u32 pc = frame.pc; pc >= 4 && frame.pc - pc < max_distance;)
			{
				pc -= 4;
				const auto word = reader.Word(pc);
				if (!word)
					break;
				if (*word == 0x03e00008) // JR ra and its delay slot precede a possible leaf.
				{
					if (frame.pc - pc < 8)
						break;
					const auto slot = reader.Word(pc + 4);
					if (!slot || reader.Branch(*slot))
						break;
					return pc + 8;
				}
				if (pc == root || pc == symbol || reader.Adjustment(*word) < 0)
					return pc;
			}
			return {};
		}

		const char* Call(Reader& reader, Frame& frame)
		{
			if (!frame.link || *frame.link < 8 || !reader.Word(*frame.link))
				return "returnUnavailable";
			frame.call = *frame.link - 8;
			frame.call_word = reader.Word(*frame.call);
			frame.slot_word = reader.Word(*frame.call + 4);
			if (!frame.call_word || !frame.slot_word)
				return "unmappedCall";
			const u32 call = *frame.call_word;
			if (LinkRegister(call) != 31 || !reader.Branch(call))
				return "notCall";
			if (reader.Branch(*frame.slot_word))
				return "branchInSlot";
			const u32 base = *frame.link - 4;
			const u32 op = call >> 26;
			if (op == 3)
				frame.target = (base & 0xf0000000) | ((call & 0x03ffffff) << 2);
			else if (op == 1)
				frame.target = base + static_cast<s16>(call) * 4;
			else if (!(call & 0x03e00000) || (call & 0x001f07c0))
				return "notCall";
			if (frame.target && frame.target != frame.entry)
				return "targetMismatch";
			// A JALR source may have changed in the delay slot. Its old value is unknown.
			frame.evidence = frame.target ? "direct" : "indirect";
			return nullptr;
		}

		// A computed or loaded SP invalidates offsets measured from a fixed allocation.
		bool MayWriteSp(u32 word)
		{
			const u32 op = word >> 26;
			if (op == 0 || op == 28)
				return ((word >> 11) & 31) == 29;
			if (((word >> 16) & 31) != 29)
				return false;
			return (op >= 8 && op <= 15) || (op >= 16 && op <= 19 && ((word >> 21) & 31) <= 2) ||
				(op >= 24 && op <= 27) || op == 30 || (op >= 32 && op <= 39) || op == 55;
		}

		const char* Analyze(Reader& reader, Frame& frame, std::optional<u32> ra, u32 end)
		{
			if (!frame.entry || !*frame.entry || *frame.entry > frame.pc || frame.pc - *frame.entry > max_distance)
				return "missingPrologue";
			const auto first = reader.Word(*frame.entry);
			if (!first || frame.sp > end || frame.sp % 4)
				return "stackBounds";
			const bool before = *frame.entry == frame.pc && reader.Adjustment(*first) < 0;
			u32 size = 0;
			bool nested = false, restored = false;
			std::optional<u32> offset;
			for (u32 pc = *frame.entry; pc < frame.pc; pc += 4)
			{
				const auto word = reader.Word(pc);
				if (!word)
					return "unmappedFrame";
				const int adjustment = reader.Adjustment(*word);
				if (adjustment < 0 && pc == *frame.entry && adjustment % 4 == 0)
					size = static_cast<u32>(-adjustment);
				else if (adjustment && adjustment == static_cast<int>(size))
				{
					size = 0;
					offset.reset();
					restored = true;
				}
				else if (adjustment || MayWriteSp(*word))
					return "stackAdjustment";
				if (LinkRegister(*word) == 31 && ra == pc + 8)
					nested = true;
				if (((*word >> 16) & 1023) != (29 << 5 | 31))
					continue;
				const bool ee = reader.cpu == BREAKPOINT_EE;
				const u32 op = *word >> 26;
				const u32 width = op == 43 ? 4 : ee && op == 63 ? 8 : ee && op == 31 ? 16 : 0;
				if (!width)
					continue;
				const u32 relative = *word & 0xffff;
				if (relative + width > size || ((frame.sp + relative) & (width - 1)) ||
					(offset && *offset != relative))
					return "invalidSave";
				offset = relative;
			}
			if (size > end - frame.sp)
				return "stackBounds";
			frame.size = size;
			frame.phase = before ? "before" : restored ? "restored" : size ? "allocated" : "leaf";
			frame.caller_sp = frame.sp + size;
			if (offset)
			{
				frame.save = frame.sp + *offset;
				frame.link = reader.Word(*frame.save, true);
				if (!frame.link)
					return "unmappedSave";
				if (ra && ra != frame.link && !nested)
					return "returnMismatch";
			}
			else
				frame.link = ra;
			return Call(reader, frame);
		}

		bool Capture(BreakPointCpu cpu, std::optional<u32> tid, u32 limit, Trace& trace)
		{
			Reader reader{cpu};
			if (!Select(reader, tid, trace))
				return false;
			for (;;)
			{
				Frame& frame = trace.frames.back();
				frame.word = reader.Word(frame.pc);
				if (!frame.word)
					trace.reason = "unmappedPc";
				else if (!trace.thread)
					trace.reason = "unverifiedThread";
				else
				{
					frame.entry = FindEntry(reader, frame, trace.root);
					const std::optional<u32> ra = trace.frames.size() == 1 ? std::optional(trace.ra) : std::nullopt;
					trace.reason = Analyze(reader, frame, ra, trace.base + trace.size);
				}
				if (!reader.remaining)
					trace.reason = "budget";
				if (trace.reason)
					return true;
				const u32 pc = *frame.link;
				const u32 sp = *frame.caller_sp;
				if (std::any_of(trace.frames.begin(), trace.frames.end(), [&](const Frame& f) { return f.pc == pc && f.sp == sp; }))
				{
					trace.reason = "cycle";
					return true;
				}
				if (trace.frames.size() == limit)
				{
					trace.reason = "limit";
					trace.more = true;
					return true;
				}
				trace.frames.push_back({pc, sp});
			}
		}
	} // namespace

	bool CheckCaller(BreakPointCpu cpu, u32 entry, u32 return_pc, u32 caller_sp, u32 stack_end)
	{
		Reader reader{cpu};
		u32 ra;
		auto frame = Live(cpu, ra);
		frame.entry = entry;
		return !Analyze(reader, frame, ra, stack_end) && frame.link == return_pc && frame.caller_sp == caller_sp;
	}

	bool Caller(BreakPointCpu cpu, u32& entry, u32& return_pc, u32& caller_sp)
	{
		Trace trace;
		if (!Capture(cpu, {}, 1, trace) || !trace.more)
			return false;
		const Frame& frame = trace.frames.front();
		entry = *frame.entry;
		return_pc = *frame.link;
		caller_sp = *frame.caller_sp;
		return true;
	}

	std::string Inspect(BreakPointCpu cpu, std::optional<u32> tid, u32 limit)
	{
		Trace trace;
		if (!limit || limit > 64 || (cpu != BREAKPOINT_EE && cpu != BREAKPOINT_IOP) || !Capture(cpu, tid, limit, trace))
			return R"({"ok":false,"error":"unavailable","effect":"none"})";
		rapidjson::Document out(rapidjson::kObjectType);
		auto& alloc = out.GetAllocator();
		auto put = [&](rapidjson::Value& object, const char* key, std::optional<u32> value) {
			if (value)
				object.AddMember(rapidjson::StringRef(key), rapidjson::Value(fmt::format("{:08x}", *value).c_str(), alloc), alloc);
		};
		out.AddMember("ok", true, alloc);
		out.AddMember("estimated", true, alloc);
		out.AddMember("source", rapidjson::StringRef(trace.context ? "saved" : "live"), alloc);
		out.AddMember("reason", rapidjson::StringRef(trace.reason), alloc);
		out.AddMember("more", trace.more, alloc);
		if (trace.thread)
		{
			out.AddMember("thread", *trace.thread, alloc);
			out.AddMember("status", trace.status, alloc);
			put(out, "stackBase", trace.base);
			out.AddMember("stackSize", trace.size, alloc);
			put(out, "context", trace.context);
		}
		put(out, "ra", trace.ra);
		rapidjson::Value frames(rapidjson::kArrayType);
		for (const Frame& frame : trace.frames)
		{
			rapidjson::Value row(rapidjson::kObjectType);
			put(row, "pc", frame.pc);
			put(row, "sp", frame.sp);
			put(row, "word", frame.word);
			put(row, "entry", frame.entry);
			if (!frame.label.empty())
				row.AddMember("label", rapidjson::Value(frame.label.c_str(), alloc), alloc);
			if (frame.size)
				row.AddMember("size", *frame.size, alloc);
			put(row, "callerSp", frame.caller_sp);
			put(row, "save", frame.save);
			put(row, "link", frame.link);
			put(row, "call", frame.call);
			put(row, "callWord", frame.call_word);
			put(row, "slotWord", frame.slot_word);
			put(row, "target", frame.target);
			row.AddMember("phase", rapidjson::StringRef(frame.phase), alloc);
			row.AddMember("evidence", rapidjson::StringRef(frame.evidence), alloc);
			frames.PushBack(row, alloc);
		}
		out.AddMember("frames", frames, alloc);
		return Catalog::JsonToString(out);
	}
} // namespace PineDebug::Frames
