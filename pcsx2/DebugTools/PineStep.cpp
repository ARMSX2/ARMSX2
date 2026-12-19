// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "DebugTools/PineStep.h"

#include "Config.h"
#include "IopMem.h"
#include "IopThread/IopThreadMode.h"
#include "Memory.h"
#include "R3000A.h"
#include "R5900.h"
#include "R5900IssueModel.h"
#include "vtlb.h"

#include <array>
#include <cstring>

namespace PineStep
{
	BreakPointCpu Internal::target{};
	u32 Internal::slot = 0;

	namespace
	{
		struct Frame
		{
			u32 link, sp, word;
		};

		struct State
		{
			Kind kind{};
			Result result{};
			bool first = true;
			u32 slot_word = 0;
			bool entered = false;
			bool stopped = false;
			bool branch = false;
			bool fallthrough = false;
			std::array<Frame, 32> frames{};
			u32 depth = 0;
			PineRetire::Internal::Thread thread;
			PineRetire::Internal::ThreadTable table;
			u32 manager = 0;
		};

		State s;

		u32 PC()
		{
			return Internal::target == BREAKPOINT_EE ? cpuRegs.pc : psxRegs.pc;
		}

		u128 Register(u32 index)
		{
			return Internal::target == BREAKPOINT_EE ? cpuRegs.GPR.r[index].UQ : u128::From32(psxRegs.GPR.r[index]);
		}

		u32 SP()
		{
			return Register(29)._u32[0];
		}

		PineRetire::Internal::Thread CurrentThread()
		{
			if (Internal::target == BREAKPOINT_IOP)
				return Internal::CurrentIOPThread(SP(), s.manager);
			const auto status = cpuRegs.CP0.n.Status.b;
			if (status.KSU != 2 || status.ERL || status.EXL || (cpuRegs.pc >> 31))
				return {};
			return PineRetire::Internal::CurrentThread(s.table, SP());
		}

		bool ReadWord(u32 pc, u32& word)
		{
			if (pc & 3)
				return false;
			if (Internal::target == BREAKPOINT_IOP)
			{
				if (pc >= 0x80000000 && pc < 0xc0000000)
					pc &= 0x1fffffff;
				if (!pc || !iopMem || pc >= Ps2MemSize::ExposedIopRam)
					return false;
				std::memcpy(&word, iopMem->Main + pc, 4);
				return true;
			}

			if (!eeMem || !vtlb_private::vtlbdata.vmap)
				return false;
			const auto page = vtlb_private::vtlbdata.vmap[pc >> vtlb_private::VTLB_PAGE_BITS];
			if (page.isHandler(pc))
				return false;
			const uptr offset = page.assumePtr(pc) - reinterpret_cast<uptr>(eeMem->Main);
			if (offset > Ps2MemSize::ExposedRam - 4)
				return false;
			std::memcpy(&word, eeMem->Main + offset, 4);
			return true;
		}

		bool Branch(u32 word)
		{
			return Internal::target == BREAKPOINT_EE ? R5900::Issue::IsBranch(word) : IOPHasDelaySlot(word);
		}

		u32 Link(u32 word)
		{
			const u32 op = word >> 26;
			if (!op && (word & 63) == 9)
				return (word >> 11) & 31;
			return op == 3 || (op == 1 && ((word >> 16) & 28) == 16) ? 31 : 0;
		}

		bool Decode(u32 pc)
		{
			auto& r = s.result;
			r = {};
			r.pc = pc;
			Internal::slot = 0;
			if (!ReadWord(pc, r.word))
				return false;

			// The recompiler delays DI until after its successor. It has no
			// resumable boundary between those two instructions.
			if (Internal::target == BREAKPOINT_EE && Cpu != &intCpu && r.word == 0x42000039)
				return false;
			// The recompilers report unaligned dispatch as a fatal CPU
			// error. Refuse it before a register link or slot can execute.
			if (Internal::target == BREAKPOINT_EE && r.word == 0x42000018)
			{
				const auto& cp0 = cpuRegs.CP0.n;
				if ((cp0.Status.b.ERL ? cp0.ErrorEPC : cp0.EPC) & 3)
					return false;
			}
			s.branch = Branch(r.word);
			if (s.branch)
			{
				if ((r.word >> 26) == 0 && (Register((r.word >> 21) & 31)._u32[0] & 3))
					return false;
				if (!ReadWord(pc + 4, s.slot_word) || Branch(s.slot_word))
					return false;
				if (Internal::target == BREAKPOINT_IOP && (r.word >> 26) == 2 && (s.slot_word >> 16) == 0x2400)
					return false; // IRX import interception can replace the pair.
			}

			const u32 link = Link(r.word);
			r.link_reg = link ? link : 31;
			r.link_before = Register(r.link_reg);
			return true;
		}

		bool SameFrame()
		{
			if (CurrentThread() != s.thread)
				return false;
			if (!s.depth)
				return true;
			const auto& frame = s.frames[s.depth - 1];
			u32 word;
			return ReadWord(frame.link - 8, word) && word == frame.word;
		}

		bool Stop(bool uncertain = false)
		{
			auto& r = s.result;
			r.uncertain = uncertain;
			r.after = PC();
			r.link_after = Register(r.link_reg);
			if (Internal::slot)
				r.slot = r.pc + 4;
			s.stopped = true;
			return true;
		}
	} // namespace

	bool Begin(BreakPointCpu cpu, Kind kind, u32 caller_pc, u32 caller_sp)
	{
		if (Internal::target || (cpu != BREAKPOINT_EE && cpu != BREAKPOINT_IOP) ||
			IopThread::GetMode() != IopThreadMode::Off || PineRetire::Active() ||
			(cpu == BREAKPOINT_EE && EmuConfig.Gamefixes.GoemonTlbHack))
			return false;
		Internal::target = cpu;
		s.kind = kind;
		if (!Decode(PC()))
		{
			Reset();
			return false;
		}
		if (kind == Kind::Over && !Link(s.result.word))
			s.kind = Kind::Into;
		if (s.kind == Kind::Into)
			return true;

		if (cpu == BREAKPOINT_EE)
			s.table = PineRetire::Internal::LocateTable();
		s.thread = CurrentThread();
		if (s.thread.id == UINT32_MAX)
		{
			Reset();
			return false;
		}
		if (kind == Kind::Out)
		{
			u32 call;
			if (caller_pc < 8 || !ReadWord(caller_pc - 8, call) || Link(call) != 31 ||
				caller_sp < SP() || caller_sp - s.thread.stack > s.thread.size)
			{
				Reset();
				return false;
			}
			s.frames[s.depth++] = {caller_pc, caller_sp, call};
		}
		return true;
	}

	void Reset()
	{
		s = {};
		Internal::target = {};
		Internal::slot = 0;
	}

	bool Stopped() { return s.stopped; }
	const Result& Get() { return s.result; }
	bool FallthroughSlot() { return s.fallthrough; }

	bool Enter(u32 pc)
	{
		if (s.stopped)
			return true;
		if (s.result.exception)
			return Stop();
		if (s.fallthrough)
		{
			u32 word;
			if (pc != s.result.pc + 4 || !ReadWord(pc, word) || word != s.slot_word)
				return Stop(true);
			Internal::slot = 1;
			return false;
		}
		// The IOP in particular can wait for an EE slice between arming
		// the request and the first dispatch. Check the whole armed pair.
		const u32 armed_pc = s.result.pc;
		const u32 armed_word = s.result.word;
		const u32 armed_slot = s.slot_word;
		if (!Decode(pc) || (s.first && (pc != armed_pc || s.result.word != armed_word || s.slot_word != armed_slot)) ||
			(s.kind != Kind::Into && !SameFrame()))
			return Stop(true);
		s.first = false;
		s.entered = true;
		return false;
	}

	void Exception(BreakPointCpu cpu)
	{
		if (!Active(cpu) || s.stopped)
			return;
		auto& r = s.result;
		r.exception = true;
		r.cause = cpu == BREAKPOINT_EE ? cpuRegs.CP0.n.Cause : psxRegs.CP0.n.Cause;
		r.epc = cpu == BREAKPOINT_EE ? cpuRegs.CP0.n.EPC : psxRegs.CP0.n.EPC;
	}

	bool Finish()
	{
		if (s.stopped || !s.entered)
			return s.stopped;
		const auto& r = s.result;
		if (r.exception)
			return Stop();
		if (s.branch && !Internal::slot && PC() == r.pc + 4)
		{
			// An untaken ordinary interpreter branch leaves its slot for
			// the next iteration. An interrupt can intervene before then.
			s.fallthrough = true;
			return false;
		}
		s.entered = s.fallthrough = false;
		if (s.kind == Kind::Into)
			return Stop();

		const u32 link = Link(r.word);
		const bool jump = (r.word >> 26) == 0 && (r.word & 62) == 8;
		if (!link && !jump)
			return false;
		if (!SameFrame())
			return Stop(true);
		if (link)
		{
			if (PC() == r.pc + 8)
				return s.depth ? false : Stop();
			if (s.depth == s.frames.size() || Register(link)._u32[0] != r.pc + 8)
				return Stop(true);
			s.frames[s.depth++] = {r.pc + 8, SP(), r.word};
			return false;
		}
		if (!s.depth || PC() != s.frames[s.depth - 1].link || SP() != s.frames[s.depth - 1].sp)
			return Stop(true);
		--s.depth;
		return s.depth ? false : Stop();
	}
} // namespace PineStep
