// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Fatal Frame, US disc.

#include "GamePanels/FatalFrameFrame.h"
#include "GamePanels/Panel.h"

namespace GamePanels
{
	namespace
	{
		constexpr u32 PLAYER = 0x252a90, BAG = 0x254360, CAMERA = 0x265ce8;

		bool ReadFatalFrame(const Memory& m, Frame& f)
		{
			FatalFrameFrame panel{f};
			// Normal play with the camera. The high bit of the mode word stops play for the pause menu.
			if (m.Read(0x252a70) != 0x600 || m.Read<u8>(BAG + 9) != 1)
				return false;
			panel.health() = m.Read<u16>(PLAYER + 0x14);
			panel.capacity() = 500;
			panel.held() = m.Read<u8>(PLAYER + 0x3a);
			if (!panel.health() || panel.health() > panel.capacity() || panel.held() > 4)
				return false;

			// Film types 14, 37, 74 and 90, spirit stones, the two medicines and the stone mirror.
			for (int i = 0; i < 8; i++)
			{
				panel.item(i) = m.Read<u8>(BAG + 1 + i);
				if (panel.item(i) > (i == 7 ? 1 : 99))
					return false;
			}
			panel.clip() = panel.held() ? panel.item(panel.held() - 1) : 0;
			panel.score() = m.Read<s32>(CAMERA + 0x10);
			panel.record(0) = m.Read<s32>(0x252a7c);
			panel.record(1) = m.Read<s32>(0x252a78);
			if (panel.score() < 0 || panel.score() > 99999999 || panel.record(0) < 0 || panel.record(1) < 0)
				return false;
			for (int i = 0; i < 3; i++)
			{
				panel.upgrade(i) = m.Read<u8>(CAMERA + i);
				if (panel.upgrade(i) > 3)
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

	constexpr Panel FatalFramePanel = {.read = ReadFatalFrame, .memory = PICTURES};
} // namespace GamePanels
