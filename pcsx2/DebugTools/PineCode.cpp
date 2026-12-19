// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "DebugTools/PineCode.h"

#include "Config.h"
#include "IopThread/IopThreadMode.h"
#include "Memory.h"
#include "R5900.h"
#include "vtlb.h"

#include <array>
#include <cstring>

namespace PineCode
{
	namespace
	{
		std::array<Event, 64> s_events;
		u32 s_count = 0;
		u32 s_translation = 0;
		u32 s_next = UINT32_MAX;
		Event* s_pending = nullptr;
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

		bool Fail(const char* reason)
		{
			if (!s_gap)
				s_gap = reason;
			s_pending = nullptr;
			return false;
		}
	} // namespace

	bool Internal::active = false;

	bool Begin(std::span<const Word> edits)
	{
		if (Active() || edits.empty() || edits.size() > s_events.size() || CHECK_CACHE ||
			IopThread::GetMode() != IopThreadMode::Off)
			return false;

		for (const auto& edit : edits)
		{
			const u32 op = edit.word >> 26;
			if ((edit.word && op != 9 && (op < 12 || op > 15)) || edit.addr >= Ps2MemSize::ExposedRam ||
				Physical(edit.addr) != edit.addr || Find(edit.addr) ||
				std::memcmp(eeMem->Main + edit.addr, &edit.word, 4))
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
		if (Gap())
			return Fail("incomplete");
		Event* const e = Find(pc);
		if (!e && !translation)
			return true;
		if (!e || (translation && e->addr != bound) || Physical(e->addr) != e->addr)
			return Fail("mapping");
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
		e->dispatched = true;
		s_next = slot ? UINT32_MAX : pc + 4;
		s_pending = e;
		return true;
	}

	void Internal::Finish()
	{
		if (!s_pending)
			return;
		Event& e = *s_pending;
		s_pending = nullptr;
		if ((cpuRegs.pc & 3) || (s_next != UINT32_MAX && cpuRegs.pc != s_next))
		{
			Fail("successor");
			return;
		}
		if (!e.visits)
		{
			e.successor = cpuRegs.pc;
			e.cycle = cpuRegs.cycle;
			e.completed = true;
		}
		++e.visits;
	}

	void Internal::Cancel()
	{
		if (s_pending)
			Fail("exception");
	}
} // namespace PineCode
