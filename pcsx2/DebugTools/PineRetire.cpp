// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "DebugTools/PineRetire.h"
#include "DebugTools/PineOrder.h"

#include "Config.h"
#include "IopThread/IopThreadMode.h"
#include "Memory.h"
#include "R5900.h"
#include "vtlb.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <memory>
#include <new>

namespace PineRetire
{
	namespace
	{
		constexpr u32 capacity = 250000;

		struct Window
		{
			std::unique_ptr<Event[]> events;
			std::array<Range, 16> ranges;
			u32 num_ranges = 0;
			u32 stores = 0;
			Counts counts{};
			Event access{};
			Internal::ThreadTable table;
			Internal::Thread thread;
			Internal::Thread prior_thread;
			u32 top = 0, depth = 0, context = 0;
			u32 addiu_pc = 0, addiu = 0;
			bool calls = false;
			bool gap = false;
			bool reads = false;
			bool stop = false;
			bool guard_store = false;
			bool stopped = false;
			bool pending = false;
			bool matched = false;
		};

		u32 reserved = UINT32_MAX;
		bool (*verify_code)() = nullptr;
		bool tripped = false;

		Window s;

		void Increment(u32& count)
		{
			if (count == UINT32_MAX)
				s.counts.overflow = true;
			else
				++count;
		}

		bool Matches(u32 addr)
		{
			for (u32 i = 0; i < s.num_ranges; i++)
			{
				const Range range = s.ranges[i];
				if (addr - range.addr < range.size)
					return true;
			}
			return false;
		}

		// Append-only. References remain valid until the window is released.
		u32 Record(Event& e)
		{
			auto& counts = s.counts;
			Increment(counts.seen);
			if (counts.retained == capacity)
			{
				if (!counts.first_gap)
					counts.first_gap = counts.retained + 1;
				Increment(counts.lost);
				s.top = s.depth = 0;
				return 0;
			}

			e.cycle = cpuRegs.cycle;
			e.parent = s.top;
			e.caller = s.top ? s.events[s.top - 1].pc : UINT32_MAX;
			e.context = s.thread.id == UINT32_MAX ? 0 : s.context;
			e.thread = s.thread.id;
			s.events[counts.retained++] = e;
			return counts.retained;
		}

		void Gap(const char* reason)
		{
			s.top = s.depth = s.addiu = 0;
			if (!s.gap)
			{
				Event gap{};
				gap.kind = Kind::Gap;
				gap.reason = reason;
				Record(gap);
				s.gap = true;
			}
			s.thread = {};
		}

		bool InUserMode(u32 pc)
		{
			const auto status = cpuRegs.CP0.n.Status.b;
			return status.KSU == 2 && !status.EXL && !status.ERL && !(pc & 0x80000000u);
		}

		bool Context(u32 pc, Event* access = nullptr)
		{
			const bool user = InUserMode(pc);
			const u32 sp = cpuRegs.GPR.n.sp.UL[0];
			const auto observation = (user || access) ? Internal::ObserveThread(s.table, sp) : Internal::ThreadObservation{};
			const auto& thread = observation.scheduled;
			const auto status = cpuRegs.CP0.n.Status;
			const char* reason = observation.reason;
			if (!user)
				reason = status.b.ERL ? "error-handler" : status.b.EXL ? "exception-handler" : "kernel";

			// Gap coalesces repeated failures. Keep the current evidence on
			// each access even if the reason has changed since the first gap.
			if (access)
			{
				access->sp = sp;
				access->status = status.val;
				access->cause = cpuRegs.CP0.n.Cause;
				access->epc = cpuRegs.CP0.n.EPC;
				access->observed = thread.id;
				access->stack = thread.stack;
				access->size = thread.size;
				access->invalid = observation.invalid;
				access->reason = reason;
			}
			if (reason)
			{
				Gap(reason);
				return false;
			}
			if (thread != s.thread)
			{
				if (s.thread.id != UINT32_MAX)
					Gap("thread-change");
				Increment(s.context);
				s.thread = thread;
			}
			s.gap = false;
			return true;
		}
	} // namespace

	bool Begin(std::span<const Range> ranges, bool stop, bool reads, bool calls, bool guard_store)
	{
		if (Active() || ranges.empty() || ranges.size() > s.ranges.size() || !eeMem ||
			!vtlb_private::vtlbdata.vmap || CHECK_CACHE || IopThread::GetMode() != IopThreadMode::Off)
			return false;

		u32 left = 65536;
		for (const Range range : ranges)
		{
			if (!range.size || range.size > left || ((range.addr | range.size) & 3) ||
				range.addr > Ps2MemSize::ExposedRam - range.size)
				return false;
			left -= range.size;
		}

		auto events = std::unique_ptr<Event[]>(new (std::nothrow) Event[capacity]);
		if (!events)
			return false;

		s = {};
		s.events = std::move(events);
		std::copy(ranges.begin(), ranges.end(), s.ranges.begin());
		s.num_ranges = static_cast<u32>(ranges.size());
		s.calls = calls;
		if (calls)
			s.table = Internal::LocateTable();
		s.reads = reads;
		s.stop = stop;
		s.guard_store = guard_store;
		Internal::recording = true;
		return true;
	}

	void End()
	{
		Internal::recording = false;
		s.pending = false;
	}

	bool Internal::recording = false;

	void Reset()
	{
		End();
		s = {};
	}

	bool Stopped()
	{
		return s.stopped;
	}

	std::span<const Event> Events()
	{
		return {s.events.get(), s.counts.retained};
	}

	Counts GetCounts()
	{
		return s.counts;
	}

	void GuardFetch(u32 physical)
	{
		reserved = physical;
		tripped = false;
	}

	void GuardCode(bool (*verify)())
	{
		verify_code = verify;
		tripped = false;
	}

	bool GuardTripped()
	{
		return tripped;
	}

	bool Guarded()
	{
		return reserved != UINT32_MAX || verify_code;
	}

	static bool ReservedWord(u32 pc)
	{
		// KSEG0 and KSEG1 share compiled blocks with the low segment.
		// Also check the current mapping, which can change after compilation.
		if (pc == reserved || ((pc & 0xc0000000u) == 0x80000000u && (pc & 0x1fffffffu) == reserved))
			return true;
		const auto page = vtlb_private::vtlbdata.vmap[pc >> vtlb_private::VTLB_PAGE_BITS];
		return !page.isHandler(pc) && page.assumePtr(pc) == reinterpret_cast<uptr>(eeMem->Main + reserved);
	}

	bool CheckDispatch(u32 pc, u32 bytes)
	{
		if (tripped)
			return false;
		if (reserved != UINT32_MAX)
		{
			tripped = !eeMem || !vtlb_private::vtlbdata.vmap || (reserved & 3) || reserved >= Ps2MemSize::ExposedRam;
			for (u32 offset = 0; !tripped && offset < bytes; offset += 4)
				tripped = ReservedWord(pc + offset);
		}
		if (!tripped && verify_code)
			tripped = !verify_code();
		return !tripped;
	}

	bool Calls()
	{
		return Active() && s.calls;
	}

	void FinishInterpreterInstruction(u32 pc, u32 word)
	{
		// The interpreter may return to its owner between instructions.
		// Preserve the thread at ADDIU retirement as well as the word.
		s.addiu = Calls() && (word >> 26) == 9 && cpuRegs.pc == pc + 4 && InUserMode(pc) ? word : 0;
		if (s.addiu)
		{
			s.addiu_pc = pc;
			s.prior_thread = Internal::CurrentThread(s.table, cpuRegs.GPR.n.sp.UL[0]);
		}
	}

	bool ObservesTransfer(u32 word)
	{
		if (!Calls())
			return false;
		const u32 op = word >> 26;
		return op == 2 || op == 3 || (op == 0 && (word & 62) == 8) ||
			(op == 1 && ((word >> 16) & 28) == 16);
	}

	void Transfer(u32 pc, u32 word)
	{
		// Arrive after the slot. The live successor is the target latched
		// before JALR wrote its link, even when rd and rs are the same.
		if (s.stopped || !Context(pc))
			return;
		Event e{};
		e.pc = pc;
		e.word = word;
		e.sp = cpuRegs.GPR.n.sp.UL[0];
		e.target = cpuRegs.pc;
		const u32 op = word >> 26;
		const u32 rd = op == 3 ? 31 : (word >> 11) & 31;
		if (op == 3 || (op == 0 && (word & 63) == 9 && rd))
		{
			e.kind = Kind::Call;
			e.link = cpuRegs.GPR.r[rd].UL[0];
			if (e.link != pc + 8 || e.link == e.target || (e.target & 3))
			{
				Gap("invalid-link");
				return;
			}
			if (s.depth == 32)
			{
				Gap("depth");
				return;
			}
			s.top = Record(e);
			if (s.top)
				++s.depth;
			return;
		}

		if (!s.top)
			return;
		const Event& call = s.events[s.top - 1];
		// A jump out of the current frame, a changed stack or a return
		// past the innermost call loses the observed chain.
		if (op != 0 || call.link != e.target || call.sp != e.sp)
		{
			Gap("unmatched-jump");
			return;
		}
		e.kind = Kind::Return;
		e.link = call.link;
		if (Record(e))
		{
			s.top = call.parent;
			--s.depth;
		}
	}

	bool Observes(u32 word)
	{
		return Active() && ((word >> 26) == 0x2b || (s.reads && (word >> 26) == 0x23));
	}

	bool Prepare(u32 pc, u32 word, u32 va, bool slot, u32 prior)
	{
		s.pending = false;
		if (!Observes(word) || s.stopped || (va & 3))
			return false;

		// Resolve the current virtual mapping, including aliases. Never read
		// from a handler to sample a value or infer a completed transfer.
		const auto page = vtlb_private::vtlbdata.vmap[va >> vtlb_private::VTLB_PAGE_BITS];
		if (page.isHandler(va))
			return false;
		const uptr offset = page.assumePtr(va) - reinterpret_cast<uptr>(eeMem->Main);
		if (offset > Ps2MemSize::ExposedRam - 4)
			return false;

		auto& e = s.access;
		e.pc = pc;
		e.word = word;
		e.va = va;
		e.addr = static_cast<u32>(offset);
		e.slot = slot;
		e.load = (word >> 26) == 0x23;
		s.matched = Matches(e.addr);
		e.prior_word = 0;
		if (s.matched && s.calls && !e.load && !slot && InUserMode(pc))
		{
			if (Cpu == &intCpu && s.addiu_pc + 4 == pc)
				e.prior_word = s.addiu;
			else if (prior)
			{
				// A compiled pair reaches this point directly from ADDIU.
				s.prior_thread = Internal::CurrentThread(s.table, cpuRegs.GPR.n.sp.UL[0]);
				e.prior_word = prior;
			}
		}
		if (s.matched && !e.load)
			std::memcpy(&e.before, eeMem->Main + e.addr, 4);
		s.pending = true;
		return true;
	}

	void Cancel()
	{
		if (Calls())
			Gap("exception");
		s.pending = false;
	}

	bool Commit(u32 successor, u32 loaded)
	{
		if (!s.pending)
			return false;
		s.pending = false;
		auto& e = s.access;
		auto& counts = s.counts;
		if (!e.load)
			Increment(s.stores);
		if (e.load)
			PineOrder::OnLoad(e.addr, e.pc, loaded, cpuRegs.cycle);
		if (!s.matched)
		{
			Increment(counts.seen);
			Increment(counts.filtered);
			return false;
		}

		e.successor = successor;
		if (s.calls && (!Context(e.pc, &e) || s.thread != s.prior_thread))
			e.prior_word = 0;
		e.id = e.load ? 0 : s.stores;
		if (e.load)
			e.before = e.after = loaded;
		else
			std::memcpy(&e.after, eeMem->Main + e.addr, 4);

		s.stopped = s.stop && !e.load;
		if (s.stopped && s.guard_store)
			PineOrder::BeginStore(e.addr, e.after, e.id);
		Record(e);
		return s.stopped;
	}
} // namespace PineRetire
