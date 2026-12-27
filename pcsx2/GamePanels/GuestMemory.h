// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// What the readers of the game panels share.

#pragma once

#include "common/Pcsx2Defs.h"

#include <cmath>
#include <cstring>
#include <span>
#include <string_view>

namespace GamePanels
{
	inline constexpr u32 MEMORY_SIZE = 0x2000000;

	struct Memory
	{
		std::span<const u8> bytes;

		template <typename T = u32>
		T Read(u32 addr) const
		{
			T value{};
			if (addr <= bytes.size() && bytes.size() - addr >= sizeof(T))
				std::memcpy(&value, bytes.data() + addr, sizeof(value));
			return value;
		}

		/// The pointer at addr, or 0 when it cannot be one. The structures read through it fit in the 4 KiB kept
		/// free at the end of memory.
		u32 Object(u32 addr) const
		{
			const u32 p = Read(addr);
			return p >= 0x100000 && p <= MEMORY_SIZE - 0x1000 && !(p & 3) ? p : 0;
		}

		/// Whether this text and the zero after it are at addr.
		bool Text(u32 addr, std::string_view text) const
		{
			return addr <= bytes.size() && bytes.size() - addr > text.size() &&
				   !std::memcmp(bytes.data() + addr, text.data(), text.size()) && !bytes[addr + text.size()];
		}
	};

	/// Two signed offsets in screen order, x to the right and y down.
	inline s32 Point(float x, float y)
	{
		return static_cast<s32>((u32(u16(std::lround(x))) << 16) | u16(std::lround(y)));
	}
} // namespace GamePanels
