// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Burnout 3: Takedown, the US disc.

#include "GamePanels/Panel.h"

#include <cmath>

namespace GamePanels
{
	namespace
	{
		bool ReadBurnout3(const Memory& m, Frame& f)
		{
			const u32 count = m.Read(0x64d384);
			const u32 player = m.Object(0x64d388);
			if (player != 0x64d3b0 || !count || count > 6 || count > m.Read(0x64d380))
				return false;
			const float x = m.Read<float>(player + 0x30), z = m.Read<float>(player + 0x38);
			const float dx = m.Read<float>(player + 0x20), dz = m.Read<float>(player + 0x28);
			const float speed = m.Read<float>(player + 0x54);
			const float length = std::sqrt(dx * dx + dz * dz);
			// The speed is checked against the copy the game's own gauge uses.
			if (!(std::abs(x) < 100000 && std::abs(z) < 100000 && length > 0.25f && length < 1.01f) ||
				!(speed >= 0 && speed < 250 && std::abs(speed - m.Read<float>(0x57bbac)) < 3))
				return false;
			f[Speed] = std::lround(speed * 100);

			// The other cars in decimetres, turned so that the player drives up the screen.
			for (u32 i = 1; i < count; i++)
			{
				const u32 car = m.Object(0x64d388 + i * 4);
				if (car != 0x652350 + (i - 1) * 0x2460)
					continue;
				const float rx = m.Read<float>(car + 0x30) - x, rz = m.Read<float>(car + 0x38) - z;
				if (rx * rx + rz * rz < 3000 * 3000)
				{
					f[Points + f[Nearby]++] =
						Point((rz * dx - rx * dz) * 10 / length, -(rx * dx + rz * dz) * 10 / length);
				}
			}
			return true;
		}

		/// The speedometer is a group of pictures with a word that says whether it is drawn.
		std::vector<Switch> Burnout3Switches(const Memory& m)
		{
			constexpr u32 gauge = 0x66ae10, groups = 0x66a410;
			constexpr u32 hidden = 1, panels_own = 0x100; // the game looks at the first bit only
			const u32 group = m.Object(groups) + 16 * m.Read<s16>(gauge + 0x10);
			if (m.Read(gauge) != 0x4ddea0 || m.Read(gauge + 4) != 0x66a3d0 || m.Read<s16>(gauge + 0x12) != 1 ||
				m.Read(group + 4) != 0x66a3fc)
				return {};
			// How the game wants it: it fades the speedometer in and out, and turns the bit at the end of that.
			const bool shown = m.Read<float>(0x6683ec) > 0;
			return {{Bit(Item::Speed) | (shown ? 0 : Bit(Item::Other)), group, hidden | panels_own, hidden | panels_own,
				shown ? 0 : hidden, (m.Read(group) & panels_own) != 0, group + 4}};
		}

		// These move about in GS memory during a race, so they are read as the game keeps them for the transfer.
		constexpr Texture BURNOUT_3_TEXTURES[] = {
			{"speedo", 64, 32, 8, Layout::Upload, 0x742690, 0x742ee0, 0xb3b21645},
			{"tread", 64, 64, 4, Layout::Upload, 0x691790, 0x693810, 0x41e61cc7},
		};
	} // namespace

	constexpr Panel BURNOUT_3_PANEL = {.read = ReadBurnout3, .memory = BURNOUT_3_TEXTURES, .switches = Burnout3Switches};
} // namespace GamePanels
