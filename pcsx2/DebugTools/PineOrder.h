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
	};

	// CPU owner only. Arm immediately after verifying the changed word and report
	// every committed ordinary EE LW until the first matching load or Reset.
	bool Supported();
	bool Arm(u32 addr, u32 value);
	void OnLoad(u32 addr, u32 pc, u32 value, u64 cycle);
	Evidence Result();
	void Reset();

	namespace Internal
	{
		// The vTLB owns physical page protection and handles the first write fault.
		bool HasAliases();
		bool Protect(u32 addr);
		bool Protected();
		bool Release();
	} // namespace Internal
} // namespace PineOrder
