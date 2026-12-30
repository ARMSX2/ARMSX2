// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Guitar Hero III: Legends of Rock, US.

#include "GamePanels/GuitarHeroFrame.h"
#include "GamePanels/Panel.h"

namespace GamePanels
{
	namespace
	{
		constexpr u32 SCORE_TEXT = 0x3acb30;
		constexpr u32 HIDDEN = 0x400000, PAUSED = 0x20000;

		u32 ScoreBoard(const Memory& m, u32 text)
		{
			if (!text || m.Read(text + 8) != 0x33ae18 || m.Read(text + 0x2c) != 0xa180e1ec)
				return 0;
			const u32 board = m.Object(text + 0x6c);
			return board && m.Read(board + 8) == 0x33ab98 && m.Read(board + 0x2c) == 0xb8e1f6de ? board : 0;
		}

		bool ReadGuitarHero(const Memory& m, Frame& f)
		{
			GuitarHeroFrame panel{f};
			// Only the solo layout. In co-op both players can write the same score text.
			const u32 text = m.Object(SCORE_TEXT);
			const u32 board = ScoreBoard(m, text);
			if (!board || !m.Object(0x371fe8) || m.Read(0x371fec) || m.Read(SCORE_TEXT + 12))
				return false;

			// The text inherits visibility through its parents. Pause hides the whole HUD above the board.
			const u32 hud = m.Object(board + 0x6c);
			const u32 root = hud ? m.Object(hud + 0x6c) : 0;
			if (!root || m.Read(hud + 0x2c) != 0x512d1fa6 || m.Read(root + 0x2c) != 0x56a1eae3 ||
				((m.Read(text + 12) | m.Read(hud + 12) | m.Read(root + 12)) & (HIDDEN | PAUSED)))
				return false;
			const float alpha = m.Read<float>(text + 0x190), y = m.Read<float>(text + 0x1bc);
			if (!(alpha >= 0.0001f && alpha <= 1 && y >= -200 && y <= 728))
				return false;

			const u32 digits = m.Object(text + 0x240);
			const s32 score = m.Read<s32>(0x373168);
			if (!digits || score < 0 || !m.Text(digits, std::to_string(score)))
				return false;

			// The display caches the streak and its multiplier. Star Power doubles the multiplier.
			const u32 streak = m.Read(0x373180), factor = m.Read(0x373188);
			const u32 base = streak < 10 ? 1 : streak < 20 ? 2 : streak < 30 ? 3 : 4;
			if (streak > 9999 || (factor != base && factor != 2 * base))
				return false;
			panel.score() = score;
			panel.factor() = factor;
			panel.shown() = factor != base;
			// Five lamps, two notes each. The tenth note lights the last half before the first lamp starts over.
			panel.progress() = streak > 30 ? 10 : streak > 20 ? streak - 20 : streak > 10 ? streak - 10 : streak;
			return true;
		}

		std::vector<Switch> GuitarHeroSwitches(const Memory& m)
		{
			// Only the left group. The streak counter and the rock meter have separate parents.
			const u32 board = ScoreBoard(m, m.Object(SCORE_TEXT));
			if (!board || (m.Read(board + 12) & ~HIDDEN) != 0x14000)
				return {};
			return {{Bit(Item::Score), board + 12, HIDDEN, HIDDEN, 0, false, board + 0x2c}};
		}

		constexpr Texture Sprite(const char* name, int size, u32 address, u32 pixels, u32 palette)
		{
			return {name, size, size, 8, Layout::Linear, address + 0x520, address + 0xc0, pixels, palette};
		}

		constexpr Texture TEXTURES[] = {
			{"digits", 256, 32, 8, Layout::Linear, 0x1d36430, 0x1d38490, 0xf54f351f, 0x6d607266},
			Sprite("board", 128, 0x1605190, 0x4fad61e8, 0xc68c71da),
			Sprite("amber0", 16, 0x160abd0, 0x8f0fedbb, 0xf93b6c76),
			Sprite("amber1", 16, 0x160b1f0, 0x5d5701d1, 0xeef93686),
			Sprite("amber2", 16, 0x160b810, 0xae8084aa, 0x04a2cac7),
			Sprite("blue0", 16, 0x160be30, 0x2132a341, 0x5da0538c),
			Sprite("blue1", 16, 0x160c450, 0x99be650c, 0x383519cc),
			Sprite("blue2", 16, 0x160ca70, 0xe0ecf99d, 0xbf703e29),
			Sprite("green0", 16, 0x160d090, 0x4a049292, 0x1bb66552),
			Sprite("green1", 16, 0x160d6b0, 0x3b406365, 0x5152114c),
			Sprite("green2", 16, 0x160dcd0, 0x4c78d5f2, 0xcfd4c8be),
			Sprite("violet0", 16, 0x160e2f0, 0xed1a2bbb, 0xc6bd8f17),
			Sprite("violet1", 16, 0x160e910, 0xfb5b5f4f, 0x6a7380c0),
			Sprite("violet2", 16, 0x160ef30, 0x54b39ae1, 0xf1223955),
			Sprite("x1", 64, 0x160f550, 0x9f607b33, 0x9f110c56),
			Sprite("x2", 64, 0x1610a70, 0x9f7259fb, 0x74ca62a5),
			Sprite("star2", 64, 0x1611f90, 0x268ae120, 0x01942967),
			Sprite("x3", 64, 0x16134b0, 0x1c3114f2, 0x92a26623),
			Sprite("x4", 64, 0x16149d0, 0x11e21c3f, 0x7fc863c1),
			Sprite("star4", 64, 0x1615ef0, 0xe39211ea, 0xb48af98a),
			Sprite("star6", 64, 0x1617410, 0xe7fc1dea, 0x05d76d11),
			Sprite("star8", 64, 0x1618930, 0xb1ba562c, 0x9cf3ee7b),
		};
	} // namespace

	constexpr Panel GuitarHeroPanel = {.read = ReadGuitarHero, .memory = TEXTURES, .switches = GuitarHeroSwitches};
} // namespace GamePanels
