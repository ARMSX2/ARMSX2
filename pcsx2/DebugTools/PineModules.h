// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Pcsx2Types.h"

#include <optional>
#include <string>
#include <vector>

namespace PineDebug::Modules
{
	struct Library
	{
		std::string name;
		u8 major, minor;
		std::vector<u32> functions;
#ifdef ENABLE_PINE_DEBUGGER
		bool padded = true;
#endif
		bool operator==(const Library&) const = default;
	};

	struct Module
	{
		u32 node;
		std::string name;
		u32 version, entry, gp, address, text, data, bss;
		bool operator==(const Module&) const = default;
	};

	// Recover the loadcore list pointer from the running firmware or a save.
	u32 FindList();

	// Stopped VM only. Publish the whole list in firmware order, or an error.
	const char* Firmware(std::vector<Module>& current);

	// One decoder for symbol generation and observation. Only the IOP owner
	// or a stopped VM may follow the guest's export pointers.
	std::optional<Library> ReadLibrary(u32 address, bool functions);

	void Enable();
	void Reset();
#ifdef ENABLE_PINE_DEBUGGER
	u32 Observer();
	// Stopped VM only. Inspect live export tables without starting observation.
	std::string Libraries(u32 offset, u32 limit);
#else
	constexpr u32 Observer() { return 0; }
#endif
	void Observe(u32 observer, u32 address, const std::optional<Library>& library, bool release);
	void IopReset();
	void SymbolsCleared();
	std::string Page(u32 offset, u32 limit, u32 generation = 0);
}
