// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Fatal Frame, US disc.

#include "GamePanels/Panel.h"

namespace GamePanels
{
	namespace
	{
		constexpr u32 PLAYER = 0x252a90, BAG = 0x254360, CAMERA = 0x265ce8;

		bool ReadFatalFrame(const Memory& m, Frame& f)
		{
			// Normal play with the camera. The high bit of the mode word stops play for the pause menu.
			if (m.Read(0x252a70) != 0x600 || m.Read<u8>(BAG + 9) != 1)
				return false;
			f[Health] = m.Read<u16>(PLAYER + 0x14);
			f[Capacity] = 500;
			f[Held] = m.Read<u8>(PLAYER + 0x3a);
			if (!f[Health] || f[Health] > f[Capacity] || f[Held] > 4)
				return false;

			// Film types 14, 37, 74 and 90, spirit stones, the two medicines and the stone mirror.
			for (int i = 0; i < 8; i++)
			{
				f[Points + i] = m.Read<u8>(BAG + 1 + i);
				if (f[Points + i] > (i == 7 ? 1 : 99))
					return false;
			}
			f[Clip] = f[Held] ? f[Points + f[Held] - 1] : 0;
			f[Score] = m.Read<s32>(CAMERA + 0x10);
			f[Points + 11] = m.Read<s32>(0x252a7c);
			f[Points + 12] = m.Read<s32>(0x252a78);
			if (f[Score] < 0 || f[Score] > 99999999 || f[Points + 11] < 0 || f[Points + 12] < 0)
				return false;
			for (int i = 0; i < 3; i++)
			{
				f[Points + 8 + i] = m.Read<u8>(CAMERA + i);
				if (f[Points + 8 + i] > 3)
					return false;
			}
			return true;
		}

		constexpr Texture PICTURES[] = {
			{"life", 256, 128, 8, Layout::Linear, 0x1d15ef0, 0x1d1def0, 0xbb950a9a, 0x629a0955},
			{"flowers", 256, 256, 8, Layout::Linear, 0x1d26720, 0x1d36720, 0x5288e668, 0xbb674d77},
			{"camera", 128, 64, 8, Layout::Linear, 0x1cfa330, 0x1cfc330, 0xc94180dd, 0x2cc2b807},
			{"dial", 256, 256, 8, Layout::Linear, 0x1d46fa0, 0x1d56fa0, 0x600aafbf, 0xe44f6503},
		};
	} // namespace

	constexpr Panel FATAL_FRAME_PANEL = {.read = ReadFatalFrame, .memory = PICTURES};
} // namespace GamePanels
