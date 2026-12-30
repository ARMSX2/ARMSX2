// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Tekken 4, Japanese disc. Arcade and Story Battle.

#include "GamePanels/TekkenFourFrame.h"
#include "GamePanels/Panel.h"

namespace GamePanels
{
	namespace
	{
		bool ShowingGauges(const Memory& m)
		{
			// The battle loop selects the fight, then the display checks the round and pause flags.
			// Even if the fighter records survive, the drawing queue is discarded while its pictures are away.
			const u32 mode = m.Read(0x2a8c70), phase = m.Read(0x3b5f30);
			return (mode == 0 || mode == 2) && m.Read(0x3b6438) == 4 && m.Read(0x3b6444) == 13 &&
				   phase < 31 && phase != 21 && m.Read(0x3b6458) == 1 && m.Read(0x3b648c) == 1 &&
				   m.Read(0x3b61fc) == 2 && !m.Read(0x2af208) && !m.Read(0x2ac910);
		}

		// Each hit keeps the previous bar for 15 frames and fades it for 30. Its texture coordinates
		// run in sixteenths of a pixel, with 238 pixels between empty and full.
		void ReadDamage(const Memory& m, Frame& f)
		{
			TekkenFourFrame panel{f};
			static_assert(CROWD_COUNT >= 128 * 3);
			for (u32 i = 0; i < 128; i++)
			{
				const u32 hit = 0x3ed5f0 + i * 0x80;
				const u32 state = m.Read(hit + 4);
				if (state != 1 && state != 2)
					continue;
				const u32 side = m.Read(hit);
				const float alpha = m.Read<float>(hit + 0x70);
				if (side > 1 || !(alpha > 0 && alpha <= 1))
					continue;
				const u32 edge = m.Read(hit + 0x50 + side * 8);
				constexpr u32 span = 238 * 16;
				if (edge >= span)
					continue;
				const s32 width = static_cast<s32>((span - edge) * 1000 / span);
				if (width <= panel.life(side))
					continue;
				const u32 index = panel.hits()++;
				panel.hitSide(index) = side;
				panel.hitWidth(index) = width;
				panel.hitAlpha(index) = static_cast<s32>(std::lround(alpha * 255));
			}
		}

		bool ReadTekkenFour(const Memory& m, Frame& f)
		{
			TekkenFourFrame panel{f};
			if (!ShowingGauges(m))
				return false;

			const u32 ticks = m.Read(0x3b3b1c), unlimited = m.Read(0x3b3b50), rounds = m.Read(0x3b6474);
			if (ticks > 99 * 60 || unlimited > 1 || rounds < 1 || rounds > 5)
				return false;
			panel.timeLeft() = unlimited ? -1 : static_cast<s32>(ticks / 60);
			panel.rounds() = rounds;

			for (u32 side = 0; side < 2; side++)
			{
				const u32 player = m.Object(0x2a94d0 + side * 4);
				if (player != 0x2a9660 + side * 0xf20)
					return false;

				// The costume selects the fighter. His printed name and his name in the sheet have different orders.
				const u32 costume = m.Read<u16>(player + 0x48);
				if (costume >= 112)
					return false;
				const u32 fighter = m.Read(0x311658 + costume * 32);
				if (fighter >= 24)
					return false;
				const u32 name = m.Read(0x333400 + fighter * 16);
				const u32 life = m.Read(player + 0x6a4), full = m.Read(player + 0x6a8);
				// Wins enter the display when the animation lights the marker.
				const u32 wins = m.Read(0x3ed5b8 + side * 0x1c);
				if (name >= 23 || full < 0x10000 || full > 0x2000000 || life > full || wins > rounds)
					return false;
				panel.portrait(side) = name;
				panel.life(side) = static_cast<s32>(u64{life} * 1000 / full);
				panel.wins(side) = wins;

				const u32 text = m.Object(0x3216d0 + fighter * 4);
				for (u32 i = 0; text && i < 10; i++)
				{
					const u8 letter = m.Read<u8>(text + i);
					if (letter < 'A' || letter > 'Z')
						break;
					panel.name(side)[i / 4] |= letter << (i % 4 * 8);
				}
			}
			ReadDamage(m, f);
			return true;
		}

		std::vector<Switch> TekkenFourSwitches(const Memory& m)
		{
			// The bars share their frame with the clock. Move the sprites up and skip only the life
			// polygons in their own queue. The animations of damage and round wins keep running.
			const u32 keep = ShowingGauges(m) ? 0 : Bit(Item::Other);
			const u32 bars = Bit(Item::Health) | Bit(Item::Clock) | keep;
			const u32 marks = Bit(Item::Score) | keep;
			const Switch words[] = {
				{bars, 0x1f1934, ~0u, 0x2407e000, 0x24070220},
				{bars, 0x1f1960, ~0u, 0x2407e000, 0x24070230},
				{bars, 0x1f1994, ~0u, 0x2407e000, 0x24070230},
				{bars, 0x1f19c4, ~0u, 0x2405e000, 0x24050220},
				{bars, 0x1f19e4, ~0u, 0x2407e000, 0x24070240},
				{bars, 0x1f1a10, ~0u, 0x2407e000, 0x24070240},
				{bars, 0x1f07b4, ~0u, 0x1000005b, 0x1040005b},
				{bars, 0x1f1dc8, ~0u, 0x2407e000, 0x24070390},
				{bars, 0x1f1e0c, ~0u, 0x2407e000, 0x24070390},
				{marks, 0x1f0e00, ~0u, 0x2415fe00, 0x2415003b},
				{marks, 0x1f1394, ~0u, 0x2407e000, 0x00073900},
			};
			return FixedSwitches(m, words);
		}

		// Adjacent name pictures have the same palette. The two rows between them hold the palette and header.
		constexpr u32 NAMES = 0x1bdb8ec, BARS = 0x1bdb8e8;
		constexpr Texture TEXTURES[] = {
			{"names", 128, 458, 4, Layout::Linear, {NAMES, 0x110}, {NAMES, 0x590}, 0xa33635b1, 0xd2bdbe78},
			{"clock", 360, 32, 4, Layout::Linear, {BARS, 0xe0}, {BARS, 0x1760}, 0x7b7e4a34, 0x03f78d24},
			{"life", 256, 21, 8, Layout::Linear, {BARS, 0x4d40}, {BARS, 0x6240}, 0x360eb484, 0x2a34737b},
			{"damage", 256, 21, 4, Layout::Linear, {BARS, 0x4240}, {BARS, 0x4cc0}, 0x6ef72991, 0x6c2f6b7b},
			{"open", 24, 14, 4, Layout::Linear, {BARS, 0x6d20}, {BARS, 0x6dd0}, 0xed330720, 0x58fecc19},
			{"won", 24, 14, 4, Layout::Linear, {BARS, 0x6e50}, {BARS, 0x6f00}, 0x1c05f48f, 0xedb82f8a},
		};
	} // namespace

	constexpr Panel TekkenFourPanel = {.read = ReadTekkenFour, .memory = TEXTURES, .switches = TekkenFourSwitches};
} // namespace GamePanels
