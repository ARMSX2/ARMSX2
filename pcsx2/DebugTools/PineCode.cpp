// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "DebugTools/PineCode.h"

#include "Config.h"
#include "IopThread/IopThreadMode.h"
#include "Memory.h"
#include "R5900.h"
#include "R5900IssueModel.h"
#include "vtlb.h"

#include <array>
#include <cstring>

namespace PineCode
{
	namespace
	{
		// Only canonical encodings with a single general register destination.
		// In particular, exclude overflow traps, HI/LO, memory and coprocessors.
		constexpr bool Alu(u32 word)
		{
			const u32 op = word >> 26;
			if (op)
			{
				if (op == 0x0f) // LUI has no source register.
					return !(word & 0x03e00000);
				return (op >= 9 && op <= 14) || op == 0x19; // ADDIU, SLTI/U, ANDI–XORI, DADDIU
			}
			switch (word & 63)
			{
				case 0x00: case 0x02: case 0x03: // SLL (including NOP), SRL, SRA
				case 0x38: case 0x3a: case 0x3b: // DSLL, DSRL, DSRA
				case 0x3c: case 0x3e: case 0x3f: // DSLL32, DSRL32, DSRA32
					return !(word & 0x03e00000);
				case 0x04: case 0x06: case 0x07: // Variable shifts
				case 0x14: case 0x16: case 0x17:
				case 0x0a: case 0x0b: // MOVZ, MOVN
				case 0x21: case 0x23: case 0x2d: case 0x2f: // ADDU, SUBU, DADDU, DSUBU
				case 0x24: case 0x25: case 0x26: case 0x27: // AND, OR, XOR, NOR
				case 0x2a: case 0x2b: // SLT, SLTU
					return !(word & 0x7c0);
				default:
					return false;
			}
		}

		u32 ReadWord(const u8* data)
		{
			u32 word;
			std::memcpy(&word, data, sizeof(word));
			return word;
		}

		std::array<Event, 64> s_events;
		u32 s_count = 0;
		u32 s_translation = 0;
		u32 s_next = UINT32_MAX;
		Event* s_pending = nullptr;
		u32 s_slot_pc = 0;
		bool s_slot_issued = false;
		const char* s_gap = nullptr;

		u32 Physical(u32 pc)
		{
			using namespace vtlb_private;
			if (!eeMem || !vtlbdata.vmap || (pc & 3))
				return UINT32_MAX;
			const auto page = vtlbdata.vmap[pc >> VTLB_PAGE_BITS];
			if (page.isHandler(pc))
				return UINT32_MAX;
			const uptr addr = page.assumePtr(pc) - reinterpret_cast<uptr>(eeMem->Main);
			return addr <= Ps2MemSize::ExposedRam - 4 ? static_cast<u32>(addr) : UINT32_MAX;
		}

		bool StubEntry(u32 address)
		{
			if (address < 4 || Physical(address - 4) != address - 4 || EmuConfig.Gamefixes.GoemonTlbHack)
				return false;
			const u32 prior = ReadWord(eeMem->Main + address - 4);
			// The EE compiler emits the successor of DI inside the same block.
			return prior != 0x42000039 && !R5900::Issue::IsBranch(prior);
		}

		Event* Find(u32 pc)
		{
			const u32 addr = Physical(pc);
			for (u32 i = 0; i < s_count; ++i)
			{
				if (s_events[i].addr == addr)
					return &s_events[i];
			}
			return nullptr;
		}

		bool StubSlot(const Event* e)
		{
			return e != s_events.data() && (e - 1)->expected == JR_RA;
		}

		bool Fail(const char* reason)
		{
			if (!s_gap)
				s_gap = reason;
			s_pending = nullptr;
			return false;
		}
	} // namespace

	bool Internal::active = false;

	bool ValidateEdit(u32 address, std::span<const u8> before, std::span<const u8> after)
	{
		if (before.empty() || before.size() != after.size() || (address & 3) || (before.size() & 3) ||
			before.size() > s_events.size() * 4 || address > Ps2MemSize::ExposedRam - before.size() || CHECK_CACHE ||
			IopThread::GetMode() != IopThreadMode::Off)
			return false;
		const bool stub = ReadWord(after.data()) == JR_RA;
		if (stub && (after.size() != 8 || ReadWord(after.data() + 4) != 0 || !StubEntry(address)))
			return false;
		for (u32 i = 0; i < before.size(); i += 4)
		{
			if (Physical(address + i) != address + i || !Alu(ReadWord(before.data() + i)) ||
				(!stub && !Alu(ReadWord(after.data() + i))))
				return false;
		}
		return true;
	}

	bool Begin(std::span<const Word> edits)
	{
		if (Active() || edits.empty() || edits.size() > s_events.size() || CHECK_CACHE ||
			IopThread::GetMode() != IopThreadMode::Off)
			return false;

		for (const auto& edit : edits)
		{
			const bool stub = edit.word == JR_RA;
			if ((!stub && !Alu(edit.word)) || edit.addr >= Ps2MemSize::ExposedRam ||
				Physical(edit.addr) != edit.addr || Find(edit.addr) || ReadWord(eeMem->Main + edit.addr) != edit.word ||
				(stub && (s_count + 1 >= edits.size() || edits[s_count + 1].addr != edit.addr + 4 ||
					edits[s_count + 1].word != 0 || !StubEntry(edit.addr))))
			{
				Reset();
				return false;
			}
			Event& e = s_events[s_count++];
			e = {};
			e.addr = edit.addr;
			e.expected = edit.word;
		}
		Internal::active = true;
		return true;
	}

	std::span<const Event> Events()
	{
		return {s_events.data(), s_count};
	}

	bool Gap()
	{
		return s_gap || s_pending;
	}

	const char* Reason()
	{
		return s_gap ? s_gap : s_pending ? "incomplete" : "";
	}

	void Reset()
	{
		Internal::active = false;
		s_count = 0;
		s_pending = nullptr;
		s_slot_issued = false;
		s_gap = nullptr;
	}

	u32 Internal::Match(u32 pc)
	{
		const Event* const e = Find(pc);
		return e ? e->addr : UINT32_MAX;
	}

	u32 Internal::NewTranslation()
	{
		// Persist across windows so a reused block retains its site identity.
		if (s_translation == UINT32_MAX)
		{
			Fail("translation-overflow");
			return 0;
		}
		return ++s_translation;
	}

	bool Internal::CheckEntry(u32 compiled, u32 actual, u32 size)
	{
		// Several segments share compiled blocks. A static PC alone cannot
		// identify which alias entered the block.
		if (compiled != actual)
		{
			for (u32 i = 0; i < size; i += 4)
			{
				if (Find(compiled + i) || Find(actual + i))
					return Fail("alias");
			}
		}
		return !s_gap;
	}

	bool Internal::Issue(u32 pc, u32 word, bool slot, u32 translation, u32 bound)
	{
		if (!Active())
			return true;
		if (s_gap)
			return false;
		if (s_pending && (s_pending->expected != JR_RA || s_slot_issued || !slot || pc != s_slot_pc))
			return Fail("incomplete");
		Event* const e = Find(pc);
		if (!e && !translation && !s_pending)
			return true;
		if (!e || (translation && e->addr != bound) || Physical(e->addr) != e->addr)
			return Fail("mapping");
		if (s_pending && e != s_pending + 1)
			return Fail("mapping");
		if (!s_pending && StubSlot(e))
			return Fail("slot-entry");
		if (!e->visits)
		{
			e->cycle = cpuRegs.cycle;
			e->pc = pc;
			e->word = word;
			e->translation = translation;
			e->compiled = translation != 0;
			e->slot = slot;
		}
		// The instruction about to run and the current backing must both
		// match the approved bytes, including on a cached second visit.
		if (word != e->expected || std::memcmp(eeMem->Main + e->addr, &word, 4))
			return Fail("word");
		if (e->visits == UINT32_MAX)
			return Fail("visit-overflow");
		if (s_pending)
		{
			// The slot is dispatched here, but both rows remain incomplete until
			// the normal branch tail installs the actual successor.
			e->dispatched = true;
			s_slot_issued = true;
			return true;
		}
		if (word == JR_RA)
		{
			if (slot || !StubEntry(e->addr))
				return Fail("stub-entry");
			if (Physical(pc + 4) != e->addr + 4 || ReadWord(eeMem->Main + e->addr + 4))
				return Fail("slot-word");
			// Both engines expose the architectural register here. The ARM64
			// issue hook has already flushed the pinned return address.
			s_next = cpuRegs.GPR.n.ra.UL[0];
			const u32 destination = Physical(s_next);
			if (destination == UINT32_MAX || destination == e->addr || destination == e->addr + 4)
				return Fail("return-address");
			if (!e->visits)
				e->returnAddress = s_next;
			s_slot_pc = pc + 4;
			s_slot_issued = false;
		}
		else
			s_next = slot ? UINT32_MAX : pc + 4;
		e->dispatched = true;
		s_pending = e;
		return true;
	}

	void Internal::Finish()
	{
		if (!s_pending)
			return;
		Event* const first = s_pending;
		s_pending = nullptr;
		const bool stub = first->expected == JR_RA;
		if (stub && !s_slot_issued)
		{
			Fail("incomplete");
			return;
		}
		if ((cpuRegs.pc & 3) || (s_next != UINT32_MAX && cpuRegs.pc != s_next) ||
			(stub && cpuRegs.GPR.n.ra.UL[0] != s_next))
		{
			Fail("successor");
			return;
		}
		for (Event& e : std::span(first, stub ? 2u : 1u))
		{
			if (!e.visits)
			{
				e.successor = cpuRegs.pc;
				e.cycle = cpuRegs.cycle;
				e.completed = true;
			}
			++e.visits;
		}
	}

	void Internal::Cancel()
	{
		if (s_pending)
			Fail("exception");
	}
} // namespace PineCode
