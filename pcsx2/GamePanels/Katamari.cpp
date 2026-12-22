// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Katamari Damacy, the US disc.

#include "GamePanels/Panel.h"

#include <algorithm>
#include <cmath>

namespace GamePanels
{
	namespace
	{
		bool ReadKatamari(const Memory& m, Frame& f)
		{
			// What the game is doing: 0 while a level is played, 9 on the title, 4 in the King's introduction to a level, 2
			// from the results to the choice of the next level, where the second one is 2 as well. Then whether the level
			// has ended, which is set during the scenes that follow the first steps, and the frames it has been played.
			if (m.Read<u8>(0x54ea86) != 0 || m.Read<u8>(0x54ea87) != 0 || m.Read<u8>(0x561192) != 0 ||
				m.Read(0x54eab4) == 0)
				return false;
			const float mm = m.Read<float>(0x4c2f00);
			const float size = m.Read<float>(0x9889c8);
			// The level's description has the size the ball starts with, in centimetres.
			const u32 level = m.Object(0x54ea9c);
			const float start = level ? m.Read<float>(level + 0x38) : 0;
			const float x = m.Read<float>(0x988de0), y = m.Read<float>(0x988de4), z = m.Read<float>(0x988de8);
			// The size is stored three times, in two units.
			if (!(mm >= 1 && mm < 10000000 && size > 0 && std::abs(mm - size * 10) < 1 && m.Read(0x9889cc) == u32(mm)) ||
				!(start > 0 && start < 1000000) ||
				!(std::abs(x) < 1e8f && std::abs(y) < 1e8f && std::abs(z) < 1e8f))
				return false;
			f[Diameter] = std::lround(mm * 100);
			f[StartDiameter] = std::lround(start * 1000);
			const u32 objects = m.Read<u16>(0x4c2ee6);
			// The camera's direction to the right, along the ground.
			const float right_x = m.Read<float>(0x54eac0), right_z = m.Read<float>(0x54eae0);
			if (objects > 2048 || !(std::abs(right_x * right_x + right_z * right_z - 1) < 0.02f))
				return true;

			// The nearest loose objects at about the ball's height, nearest first, in hundredths of its diameter. They are
			// turned so that what the camera looks at is up.
			constexpr u32 most = 32;
			std::array<float, most> distances;
			float farthest = 400 * size * size;
			u32 used = 0;
			for (u32 i = 0; i < objects; i++)
			{
				const u32 object = m.Object(0x4c2f04 + i * 16);
				if (!object || (m.Read<u8>(object + 5) & 2))
					continue;
				const float dx = m.Read<float>(object + 0x80) - x, dz = m.Read<float>(object + 0x88) - z;
				const float d = dx * dx + dz * dz;
				if (!(d < farthest && std::abs(m.Read<float>(object + 0x84) - y) < 2 * size &&
						m.Read<float>(object + 0x8c) == 1))
					continue;
				u32 at = std::min(used, most - 1);
				for (; at && distances[at - 1] > d; at--)
				{
					distances[at] = distances[at - 1];
					f[Points + at] = f[Points + at - 1];
				}
				distances[at] = d;
				f[Points + at] = Point((dx * right_x + dz * right_z) * 100 / size, (dx * right_z - dz * right_x) * 100 / size);
				used = std::min(most, used + 1);
				if (used == most)
					farthest = distances.back();
			}
			f[Nearby] = used;
			return true;
		}

		constexpr Texture KATAMARI_TEXTURES[] = {
			{"letters", 256, 128, 4, Layout::Local, 0x3d8000, 0x3f0000, 0x5ff8b8cf, 0xb99ed6c0},
		};
	} // namespace

	constexpr Panel KATAMARI_PANEL = {ReadKatamari, KATAMARI_TEXTURES};
} // namespace GamePanels
