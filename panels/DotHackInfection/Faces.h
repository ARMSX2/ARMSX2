// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/Panel.h"

namespace GamePanels::DotHack
{
	// US XWIN_F00.CCS. menuFaceCcsList follows texture order, including
	// the pre-bracelet Kite at 18. See Toyz/piney_apples, docs/formats/ccs.md.
	inline bool Faces(Bytes decompressed, const Publish& publish)
	{
		constexpr u32 count = 19, stride = 0x4440, first = 0x7d0, raster = 0x424;
		constexpr u32 length = 333964;
		static_assert(first + (count - 1) * stride + raster + 128 * 128 <= length);
		if (!publish || decompressed.size() != length ||
			std::memcmp(decompressed.data() + 8, "CCSFxwin_f00", 13) != 0)
			return false;

		// Check all 256-colour palettes and 128x128 PSMT8 textures before publishing.
		for (u32 i = 0; i < count; i++)
		{
			const u8* clut = decompressed.data() + first + i * stride;
			const u8* tex = clut + raster;
			if (Word(clut - 28) != 0xcccc0400 || Word(clut - 20) != 2 * i + 1 || Word(clut - 4) != 256 ||
				Word(tex - 36) != 0xcccc0300 || Word(tex - 28) != 2 * i + 2 || Word(tex - 24) != 2 * i + 1 ||
				tex[-15] != 0x13 || tex[-14] != 0 || tex[-12] != 7 || tex[-11] != 7 || Word(tex - 4) != 4096)
				return false;
		}

		std::vector<u32> pixels(96 * 96);
		for (u32 i = 0; i < count; i++)
		{
			const u8* clut = decompressed.data() + first + i * stride;
			const u8* tex = clut + raster;
			std::array<u32, 256> colours;
			for (u32 j = 0; j < colours.size(); j++)
			{
				const u8* rgba = clut + j * 4;
				const u32 alpha = rgba[3] >= 128 ? 255 : (rgba[3] * 255 + 64) / 128;
				colours[j] = (alpha << 24) | (rgba[0] << 16) | (rgba[1] << 8) | rgba[2];
			}
			// FacePanelDisp samples the top left. CCS rows start at the bottom.
			for (u32 y = 0; y < 96; y++)
				for (u32 x = 0; x < 96; x++)
					pixels[y * 96 + x] = colours[tex[(127 - y) * 128 + x]];

			const std::string name = "dh-face-" + std::to_string(i);
			if (!publish(name.c_str(), 96, 96, -1, pixels))
				return false;
		}
		return true;
	}
}
