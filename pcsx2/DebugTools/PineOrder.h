// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Pcsx2Types.h"

namespace PineOrder
{
	struct Evidence
	{
		u32 addr, value, pageSize;
		u32 pc, loaded;
		u64 cycle;
		bool armed, observed, clean, gap;
		const char* reason = "";
		u32 faultOffset = UINT32_MAX; // Physical RAM fault address, not necessarily the start of a store.
		bool fastmem = false;
		u32 aliases = 0; // Additional coalesced host mappings of the protected page.
		u64 producer = 0;
		bool edited = false;
	};

	// CPU owner only. BeginStore binds the retired occurrence to one stopped
	// edit. Arm alone observes a word without making a producer claim.
	bool Supported();
	bool Arm(u32 addr, u32 value);
	bool BeginStore(u32 addr, u32 value, u64 occurrence);
	bool Edit(u32 addr, u32 before, u32 after, u64 occurrence);
	void OnLoad(u32 addr, u32 pc, u32 value, u64 cycle);
	Evidence Result();
	void Reset();

	namespace Internal
	{
		// The vTLB owns physical page protection and handles the first write fault.
		bool MappingsSupported();
		u32 AliasCount();
		bool Protect(u32 addr);
		bool WriteGuarded(u32 addr, u32 before, u32 after);
#ifdef ENABLE_PINE_DEBUGGER
		uptr GuardedBase(); // Canonical host page for compiled store checks, zero if inactive.
#else
		constexpr uptr GuardedBase() { return 0; }
#endif
		bool Protected();
		u32 FaultOffset();
		bool Release();
	} // namespace Internal
} // namespace PineOrder
