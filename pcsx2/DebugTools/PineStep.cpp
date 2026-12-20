// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "DebugTools/PineStep.h"

#include "Config.h"
#include "DebugTools/PineFrames.h"
#include "DebugTools/PineInspect.h"
#include "DebugTools/PinePoint.h"
#include "IopMem.h"
#include "IopThread/IopThreadMode.h"
#include "Memory.h"
#include "R3000A.h"
#include "R5900.h"
#include "R5900IssueModel.h"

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
			u32 link, sp, word, slot;
		};

		enum class SlotState { None, Suspended, Continuing };

		struct State
		{
			Kind kind{};
			Result result{};
			bool first = true;
			u32 slot_word = 0;
			SlotState slot_state = SlotState::None;
			u32 successor = 0;
			u32 branch_offset = 0, slot_offset = 0;
			const void* engine = nullptr;
			bool entered = false;
			bool stopped = false;
			bool branch = false;
			bool fallthrough = false;
			std::array<Frame, 32> frames{};
			u32 depth = 0;
			u32 callee_entry = 0;
			PineRetire::Internal::Thread thread;
			PineRetire::Internal::ThreadTable table;
			u32 manager = 0;
		};

		State s;

		const void* Engine(BreakPointCpu cpu)
		{
			return cpu == BREAKPOINT_EE ? static_cast<const void*>(Cpu) : static_cast<const void*>(psxCpu);
		}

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

		bool ReadWord(u32 pc, u32& word, u32* physical = nullptr)
		{
			if (pc & 3)
				return false;
			const auto offset = PineDebug::TranslateRam(Internal::target, pc, 4);
			const bool iop = Internal::target == BREAKPOINT_IOP;
			if (!offset || (iop && !*offset))
				return false;
			if (physical)
				*physical = *offset;
			std::memcpy(&word, (iop ? iopMem->Main : eeMem->Main) + *offset, 4);
			return true;
		}

		bool Branch(u32 word)
		{
			return Internal::target == BREAKPOINT_EE ? R5900::Issue::IsBranch(word) : IOPHasDelaySlot(word);
		}

		u32 Link(u32 word)
		{
			return PineDebug::Frames::LinkRegister(word);
		}

		bool SamePair()
		{
			const auto& r = s.result;
			u32 word, offset;
			return Engine(Internal::target) == s.engine &&
				ReadWord(r.pc, word, &offset) && offset == s.branch_offset && word == r.word &&
				ReadWord(r.pc + 4, word, &offset) && offset == s.slot_offset && word == s.slot_word;
		}

		bool SafeEESlot(u32 pc, u32 branch, u32 slot)
		{
			// An unaligned scalar access can cancel the interpreter instruction
			// without delivering an exception. The slot sees the new link.
			u32 mask;
			switch (slot >> 26)
			{
				case 0x21: case 0x25: case 0x29: mask = 1; break; // LH, LHU, SH
				case 0x23: case 0x27: case 0x2b: mask = 3; break; // LW, LWU, SW
				case 0x37: case 0x3f: mask = 7; break; // LD, SD
				default: return slot != 0x42000018 && slot != 0x42000039; // ERET, DI
			}
			const u32 rs = (slot >> 21) & 31;
			const u32 base = rs && rs == Link(branch) ? pc + 8 : Register(rs)._u32[0];
			return ((base + static_cast<s16>(slot)) & mask) == 0;
		}

		bool VerifyCaller(u32 entry, u32 pc, u32 sp)
		{
			return PineDebug::Frames::CheckCaller(Internal::target, entry, pc, sp, s.thread.stack + s.thread.size);
		}

		bool Decode(u32 pc)
		{
			auto& r = s.result;
			r = {};
			r.pc = pc;
			Internal::slot = 0;
			if (!ReadWord(pc, r.word, &s.branch_offset))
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
				if (!ReadWord(pc + 4, s.slot_word, &s.slot_offset) || Branch(s.slot_word))
					return false;
				if (s.kind == Kind::Slot && Internal::target == BREAKPOINT_EE &&
					!SafeEESlot(pc, r.word, s.slot_word))
					return false;
				if (Internal::target == BREAKPOINT_IOP && (s.kind == Kind::Slot || (r.word >> 26) == 2) &&
					(s.slot_word >> 16) == 0x2400)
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
			u32 word, slot;
			return ReadWord(frame.link - 8, word) && word == frame.word &&
				ReadWord(frame.link - 4, slot) && slot == frame.slot &&
				(!s.first || s.kind != Kind::Out || VerifyCaller(s.callee_entry, frame.link, frame.sp));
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

	bool Begin(BreakPointCpu cpu, Kind kind, u32 caller_pc, u32 caller_sp, u32 callee_entry)
	{
		if ((cpu != BREAKPOINT_EE && cpu != BREAKPOINT_IOP) ||
			!PinePoint::Serialized() || PineRetire::Active() ||
			(kind == Kind::Slot && IopThread::GetMode() != IopThreadMode::Off) ||
			(cpu == BREAKPOINT_EE && EmuConfig.Gamefixes.GoemonTlbHack))
			return false;
		if (Internal::target)
		{
			const auto& r = s.result;
			if (kind != Kind::Into || !Active(cpu) || s.slot_state != SlotState::Suspended ||
				PC() != r.pc + 4 || Register(r.link_reg) != r.link_after || !SamePair())
				return false;
			s.result.uncertain = false;
			s.slot_state = SlotState::Continuing;
			s.stopped = false;
			s.entered = true;
			return true;
		}
		Internal::target = cpu;
		s.kind = kind;
		if (!Decode(PC()) || (kind == Kind::Slot && !s.branch))
		{
			Reset();
			return false;
		}
		if (kind == Kind::Slot)
		{
			s.engine = Engine(cpu);
			return true;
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
			u32 call, slot;
			if (!VerifyCaller(callee_entry, caller_pc, caller_sp) ||
				!ReadWord(caller_pc - 8, call) || !ReadWord(caller_pc - 4, slot))
			{
				Reset();
				return false;
			}
			s.callee_entry = callee_entry;
			s.frames[s.depth++] = {caller_pc, caller_sp, call, slot};
		}
		return true;
	}

	void Reset()
	{
		s = {};
		Internal::target = {};
		Internal::slot = 0;
	}

	bool Splitting(BreakPointCpu cpu) { return Active(cpu) && s.kind == Kind::Slot && !Pending(cpu) && !s.stopped; }
	bool Pending(BreakPointCpu cpu) { return Active(cpu) && s.slot_state != SlotState::None; }
	bool Continuing(BreakPointCpu cpu) { return Active(cpu) && s.slot_state == SlotState::Continuing; }
	u32 Successor() { return s.successor; }
	u32 SlotWord() { return s.slot_word; }

	void Suspend(BreakPointCpu cpu, u32 successor)
	{
		s.successor = successor;
		s.slot_state = SlotState::Suspended;
		(cpu == BREAKPOINT_EE ? cpuRegs.pc : psxRegs.pc) = s.result.pc + 4;
		Stop();
	}

	void End()
	{
		if (s.slot_state == SlotState::None)
			Reset();
		else
		{
			// Cancellation can arrive after Begin but before dispatch.
			s.slot_state = SlotState::Suspended;
			s.stopped = true;
		}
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
		if (s.kind == Kind::Slot && !SamePair())
		{
			s.stopped = s.result.uncertain = true;
			s.result.after = PC();
			return true;
		}
		if (s.fallthrough || s.slot_state == SlotState::Continuing)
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
			((s.kind == Kind::Out || s.kind == Kind::Over) && !SameFrame()))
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
		if (s.slot_state == SlotState::Continuing)
		{
			s.slot_state = SlotState::None;
			return Stop();
		}
		if (r.exception)
			return Stop();
		if (s.branch && !Internal::slot && PC() == r.pc + 4)
		{
			// An untaken ordinary interpreter branch leaves its slot for
			// the next iteration. An interrupt can intervene before then.
			s.fallthrough = true;
			if (s.kind == Kind::Slot)
				Suspend(Internal::target, r.pc + 8);
			return s.stopped;
		}
		s.entered = s.fallthrough = false;
		if (s.kind == Kind::Into || s.kind == Kind::Slot)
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
			s.frames[s.depth++] = {r.pc + 8, SP(), r.word, s.slot_word};
			return false;
		}
		if (!s.depth || PC() != s.frames[s.depth - 1].link || SP() != s.frames[s.depth - 1].sp)
			return Stop(true);
		--s.depth;
		return s.depth ? false : Stop();
	}
} // namespace PineStep
