// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Pcsx2Types.h"

#include <span>

namespace PineRetire
{
	struct Range
	{
		u32 addr, size;
	};

	enum class Kind : u8
	{
		Access,
		Call,
		Return,
		Gap,
	};

	struct Event
	{
		u32 pc, word, va, addr, before, after, successor;
		u32 id; // One-based store occurrence before range filtering. Zero for loads.
		u32 thread; // UINT32_MAX when no generation-qualified thread is known.
		u64 cycle;
		// One-based index in Events() of the enclosing call, zero for
		// an unknown prefix. For a return, parent identifies its call.
		u32 parent, caller;
		u32 prior_word; // Verified immediately preceding ADDIU or zero.
		u32 context; // Thread continuity generation within this window.
		u32 target, link, sp;
		// Access evidence when calls are enabled. A scheduled thread is
		// distinct from a verified user context, e.g. in an interrupt.
		u32 status, cause, epc;
		u32 observed, stack, size; // Sole THS_RUN or UINT32_MAX and zero bounds.
		u32 invalid; // First malformed record, UINT32_MAX if none found.
		const char* reason;
		Kind kind;
		bool load, slot;
	};

	struct Counts
	{
		u32 seen, filtered, retained, lost, first_gap;
		bool overflow;
	};

	// CPU thread only. Reset compiled EE blocks outside execution when
	// enabling or disabling capture. End retains the records until Begin or Reset.
	bool Begin(std::span<const Range> ranges, bool stop, bool reads, bool calls = false, bool guard_store = false);
	void End();
	void Reset();
	namespace Internal
	{
		struct ThreadTable
		{
			u32 instruction = UINT32_MAX;
			u32 address = 0;
		};

		struct Thread
		{
			u32 id = UINT32_MAX;
			u32 entry = 0, stack = 0, size = 0, root = 0;
			bool operator==(const Thread&) const = default;
		};

		struct ThreadObservation
		{
			Thread scheduled;
			u32 invalid = UINT32_MAX;
			const char* reason = nullptr;
		};

		ThreadTable LocateTable();
		ThreadObservation ObserveThread(ThreadTable table, u32 sp);
		inline Thread CurrentThread(ThreadTable table, u32 sp)
		{
			const auto result = ObserveThread(table, sp);
			return result.reason ? Thread{} : result.scheduled;
		}
		extern bool recording;
	}
	inline bool Active() { return Internal::recording; }
	bool Stopped();
	std::span<const Event> Events();
	Counts GetCounts();

	// Independent of recording. Change guards and reset compiled EE blocks
	// only outside execution. A rejected dispatch stays latched until the
	// guard configuration changes.
	void GuardFetch(u32 physical); // UINT32_MAX disables.
	void GuardCode(bool (*verify)()); // nullptr disables.
	bool GuardTripped();
	bool Guarded();
	bool CheckDispatch(u32 pc, u32 bytes);

	// Prepare before the access. Commit only after success and after any
	// enclosing branch has selected the next PC. Neither path allocates.
	bool Calls();
	void FinishInterpreterInstruction(u32 pc, u32 word);
	bool ObservesTransfer(u32 word);
	void Transfer(u32 pc, u32 word);
	bool Observes(u32 word);
	bool Prepare(u32 pc, u32 word, u32 va, bool slot, u32 prior = 0);
	void Cancel();
	bool Commit(u32 successor, u32 loaded);
} // namespace PineRetire
