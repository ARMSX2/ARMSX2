// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Katamari Damacy, the US disc.

#include "GamePanels/KatamariFrame.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <bit>
#include <cmath>

namespace GamePanels
{
	namespace
	{
		constexpr u32 LEVEL = 0x54ea9c; // a pointer to the level's description, which has sizes in centimetres

		/// The size to reach in this level, in hundredths of a millimetre, or 0 when it has none.
		s32 GoalOf(const Memory& m)
		{
			const u32 level = m.Object(LEVEL);
			const float goal = level ? m.Read<float>(level + 0x3c) : 0;
			return goal > 0 && goal < 1000000 ? std::lround(goal * 1000) : 0;
		}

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
			const u32 level = m.Object(LEVEL);
			const float start = level ? m.Read<float>(level + 0x38) : 0;
			const float x = m.Read<float>(0x988de0), y = m.Read<float>(0x988de4), z = m.Read<float>(0x988de8);
			// The size is stored three times, in two units.
			if (!(mm >= 1 && mm < 10000000 && size > 0 && std::abs(mm - size * 10) < 1 && m.Read(0x9889cc) == u32(mm)) ||
				!(start > 0 && start < 1000000) ||
				!(std::abs(x) < 1e8f && std::abs(y) < 1e8f && std::abs(z) < 1e8f))
				return false;
			KatamariFrame data{f};
			data.setDiameter(std::lround(mm * 100));
			data.setStartDiameter(std::lround(start * 1000));
			data.setGoalDiameter(GoalOf(m));
			const u32 objects = m.Read<u16>(0x4c2ee6);
			// The camera's direction to the right, along the ground.
			const float right_x = m.Read<float>(0x54eac0), right_z = m.Read<float>(0x54eae0);
			if (objects > 2048 || !(std::abs(right_x * right_x + right_z * right_z - 1) < 0.02f))
				return true;

			// The nearest loose objects at about the ball's height, nearest first, in hundredths of its diameter. They are
			// turned so that what the camera looks at is up.
			constexpr u32 most = KatamariFrame::OBJECTS;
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
					data.setRight(at, data.right(at - 1));
					data.setDown(at, data.down(at - 1));
				}
				distances[at] = d;
				data.setRight(at, std::lround((dx * right_x + dz * right_z) * 100 / size));
				data.setDown(at, std::lround((dx * right_z - dz * right_x) * 100 / size));
				used = std::min(most, used + 1);
				if (used == most)
					farthest = distances.back();
			}
			data.setNearby(used);
			return true;
		}

		/// Where the game draws the size, across. Only its drawing goes by these places, and so far to the right nothing shows.
		constexpr Switch Place(Item item, u32 address, float x)
		{
			return {Bit(item), address, ~0u, std::bit_cast<u32>(1000.0f), std::bit_cast<u32>(x)};
		}

		std::vector<Switch> KatamariSwitches(const Memory& m)
		{
			// For the letters of the size, in both of its forms. Each has the place down after it, and -1 is not in use.
			constexpr u32 letters = 0x268518;
			constexpr s16 across[] = {-1, 56, 47, 66, 94, 104, 75, 85, 108, 118, -1, -1, 38, -1, 29, 48, 19, 38, 57, 69, 83, 79, 93,
				88, 102, 116, 126, 135, 57, 67, 76, 97, 107, 116, 126, 136, 145};
			std::vector<Switch> words = {Place(Item::Size, 0x268658, 19)}; // the ball
			for (u32 i = 0; i < std::size(across); i++)
			{
				if (across[i] >= 0)
					words.push_back(Place(Item::Size, letters + i * 8, across[i]));
			}
			// The arrow around the ball is in two halves, and its label is a picture for each of the possible sizes.
			words.push_back(Place(Item::Goal, 0x268bf8, 0));
			words.push_back(Place(Item::Goal, 0x268c30, 75));
			for (u32 i = 0; i < 11; i++)
				words.push_back({Bit(Item::Goal), 0x2688d8 + i * 16, ~0u, 0, 32 << 16 | 64}); // its height and its width
			// Whatever the game shows there in a level without a size to reach, the panel does not have it.
			for (Switch& s : words)
				s.items |= s.items == Bit(Item::Goal) && !GoalOf(m) ? Bit(Item::Other) : 0;
			return FixedSwitches(m, words);
		}

		constexpr Texture KATAMARI_TEXTURES[] = {
			{"letters", 256, 128, 4, Layout::Local, 0x3d8000, 0x3f0000, 0x5ff8b8cf, 0xb99ed6c0},
		};
	} // namespace

	constexpr Panel KatamariPanel = {.read = ReadKatamari, .memory = KATAMARI_TEXTURES, .switches = KatamariSwitches};
} // namespace GamePanels
