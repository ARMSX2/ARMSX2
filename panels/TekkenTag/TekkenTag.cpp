// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Tekken Tag Tournament, the US, European and Japanese discs.

#include "GamePanels/TekkenTagFrame.h"
#include "GamePanels/Panel.h"

namespace GamePanels
{
	namespace
	{
		struct Program
		{
			u32 gp, mode, no_gauges, teams, fighters;
			u32 costumes, names, draw, hz, palette;
		};

		constexpr Program US = {
			0x5fd0f0, 0x43b7f8, 0x8bf006, 0x440940, 0x879640, 0x415840, 0x5206b8, 0x3c3034, 60, 0x3f4000};
		constexpr Program EUROPE = {
			0x600ff0, 0x43fb50, 0x8c2f06, 0x444ca0, 0x87d540, 0x4169c0, 0x5245e8, 0x3c4184, 50, 0x3f4000};
		constexpr Program JAPAN = {
			0x5ecff0, 0x43a478, 0x7e2d06, 0x43f518, 0x79d340, 0x4140c0, 0x5105d8, 0x3c163c, 60, 0x18e700};

		template <const Program& P>
		bool ShowingGauges(const Memory& m)
		{
			// The teams can already be those of the next fight while the last picture of this one is still on screen.
			// Mode 2 counts teams differently, 7 has its own health values and 9 draws another display.
			const u32 mode = m.Read<u8>(P.mode);
			return m.Read<u16>(P.gp - 0x74ce) == 8 && m.Read<u16>(P.gp - 0x747c) == 1 &&
				   !m.Read<u16>(P.no_gauges) && mode < 9 && mode != 2 && mode != 7;
		}

		// The name depends on the costume as well as the fighter. The names are in three columns of thirteen,
		// with the palette taking the second number in the game's list of pictures.
		template <const Program& P>
		s32 Name(const Memory& m, u32 fighter, s32* letters)
		{
			const u32 who = m.Read(fighter), costume = m.Read(fighter + 4);
			if (who >= 34 || costume >= 8)
				return -1;
			const u32 entry = m.Object(P.costumes + (who * 8 + costume) * 4);
			if (!entry)
				return -1;
			const u32 name = m.Read<u8>(entry + 4);
			if (name >= 39)
				return -1;
			// Until the sheet has loaded the same record has the name as text.
			const u32 text = m.Object(entry);
			for (u32 i = 0; text && i < 10; i++)
			{
				const u8 c = m.Read<u8>(text + i);
				if (c < ' ' || c > 126)
					break;
				letters[i / 4] |= c << (i % 4 * 8);
			}
			const u32 picture = m.Read(P.names + name * 8);
			if (picture == 75)
				return 0;
			return picture >= 77 && picture <= 114 ? static_cast<s32>(picture - 76) : -1;
		}

		template <const Program& P>
		bool ReadTekkenTag(const Memory& m, Frame& f)
		{
			TekkenTagFrame panel{f};
			if (!ShowingGauges<P>(m))
				return false;

			// The display converts seven ticks to six frames, then subtracts one before the division into seconds.
			const u32 ticks = m.Read(P.gp - 0x74c0);
			const bool unlimited = m.Read<u8>(P.mode + 0xb) == 5 && m.Read<u16>(P.gp - 0x74d0) != 5;
			if (ticks > 100 * P.hz * 7 / 6)
				return false;
			panel.timeLeft() = unlimited ? -1 : (static_cast<s32>(ticks * 6 / 7) - 1) / static_cast<s32>(P.hz);

			const u32 rounds = m.Read<u16>(P.gp - 0x7480);
			if (rounds < 1 || rounds > 5)
				return false;
			panel.rounds() = rounds;
			for (u32 side = 0; side < 2; side++)
			{
				const u32 player = P.fighters + side * 0xb8a0;
				const u32 active = m.Read<u16>(player), wins = m.Read<u16>(player + 0x5a);
				if (active > 1 || wins > rounds)
					return false;
				panel.wins(side) = wins;

				for (u32 reserve = 0; reserve < 2; reserve++)
				{
					const u32 fighter = P.teams + (side * 2 + (active ^ reserve)) * 0x30;
					const u32 member = side * 2 + reserve;
					const u32 present = m.Read(fighter + 8);
					if (!present && reserve)
					{
						// In a solo fight the rest of the reserve record can still belong to an earlier team.
						panel.portrait(member) = -1;
						continue;
					}

					const s32 name = Name<P>(m, fighter, panel.name(member));
					const u32 life = m.Read(fighter + 0xc), limit = m.Read(fighter + 0x10), full = m.Read(fighter + 0x14);
					if (present != 1 || name < 0 || full < 100 || full > 0x400000 || life > limit || limit > full)
						return false;
					// The bar divides both values by 100 first. Red is how far a resting fighter can recover.
					panel.portrait(member) = name;
					panel.life(member) = (life / 100) * 1000 / (full / 100);
					panel.limit(member) = life ? (limit / 100) * 1000 / (full / 100) : 0;
				}
			}
			return true;
		}

		template <const Program& P>
		std::vector<Switch> TekkenTagSwitches(const Memory& m)
		{
			// Move only the vertical positions above the picture. The drawing also advances the tag animation
			// and updates the red damage trail. Keep those calls running.
			const u32 keep = ShowingGauges<P>(m) ? 0 : Bit(Item::Other);
			const Switch words[] = {
				{Bit(Item::Health) | keep, P.draw - 0x890, ~0u, 0x2403fe00, 0x2403001e}, // both bars and names
				{Bit(Item::Score) | keep, P.draw - 0xe8c, ~0u, 0x2405fe00, 0x2405003c}, // round markers on the left
				{Bit(Item::Score) | keep, P.draw - 0xe70, ~0u, 0x2403fe00, 0x2403003c}, // and on the right
				{Bit(Item::Clock) | keep, P.draw + 0xd0, ~0u, 0x2407fe00, 0x24070006},
			};
			return FixedSwitches(m, words);
		}

		// Each part uses its own palette on the same sheet, in the high four bits of the frame buffer.
		template <const Program& P>
		constexpr Texture TEXTURES[] = {
			{"names", 640, 256, 4, Layout::HighTopLocal, 0, P.palette + 0x3000, 0x21e7fc3c, 0x1f15493f},
			{"clock", 640, 256, 4, Layout::HighTopLocal, 0, P.palette, 0x21e7fc3c, 0x9dc9d5d7},
			{"won", 640, 64, 4, Layout::HighTopLocal, 0, P.palette + 0x2d00, 0xc54831d9, 0xd42f05e1},
			{"open", 640, 64, 4, Layout::HighTopLocal, 0, P.palette + 0x2e00, 0xc54831d9, 0x4ccb956f},
			{"life", 640, 32, 4, Layout::HighTopLocal, 0, P.palette + 0x2100, 0xb61bd5e9, 0x478cedf6},
			{"recover", 640, 32, 4, Layout::HighTopLocal, 0, P.palette + 0x2600, 0xb61bd5e9, 0xf4510d77},
			{"empty", 640, 32, 4, Layout::HighTopLocal, 0, P.palette + 0x2300, 0xb61bd5e9, 0xfffd77ea},
			{"trim", 640, 32, 4, Layout::HighTopLocal, 0, P.palette + 0x2400, 0xb61bd5e9, 0x2be68703},
		};

		template <const Program& P>
		constexpr Panel PANEL = {.read = ReadTekkenTag<P>, .memory = TEXTURES<P>, .switches = TekkenTagSwitches<P>};
	} // namespace

	constexpr Panel TekkenTagPanel = PANEL<US>;
	constexpr Panel TekkenTagEuropePanel = PANEL<EUROPE>;
	constexpr Panel TekkenTagJapanPanel = PANEL<JAPAN>;
} // namespace GamePanels
